#include "engine.hpp"

#include <enaga/dsp.h>
#include <enaga/string.h>

namespace nichoir {

// One step of a block, in the order the audio context runs them.
struct Step {
    enum Kind : uint8_t { from_source, modulate, run_unit };
    Kind kind;
    uint8_t which;                            // source: the Source; param: the parameter's index
    Unit *unit;
    int16_t in, out;                          // signal slots
    int16_t p[kMaxParams];                    // unit: each parameter's slot, or -1 for its bias alone
};

// Slot 0 is silence. Every other slot is written by exactly one step.
struct RunList {
    Step *steps = nullptr;
    int step_count = 0;
    Signal *signals = nullptr;
    float (*buffers)[kFrames] = nullptr;
    int slot_count = 0;
    int out = 0;
    Unit *garbage = nullptr;                  // units to free once audio has let go of this list
};

namespace {

const char *const kSourceTokens[kSourceCount] = {"NONE", "IN-L", "IN-R", "PITCH", "GATE", "PRESSURE", "LOCAL"};
const char *const kSourceLabels[kSourceCount] = {"NONE", "INPUT LEFT", "INPUT RIGHT", "NOTE PITCH", "NOTE GATE",
                                                 "NOTE PRESSURE", "LOCAL"};

// Walks a chain in run order. With `list` null it only counts, so the same walk sizes the list and then fills it.
struct Flatten {
    RunList *list;
    int steps = 0, slots = 1;

    Step *add(Step::Kind kind) {
        Step *s = list ? &list->steps[steps] : nullptr;
        if (s) { *s = {}; s->kind = kind; s->out = int16_t(slots); }
        steps++;
        slots++;
        return s;
    }
    // Returns the slot holding the chain's output. `local` is the slot entering the unit the chain belongs to.
    int chain(const Chain &c, int local) {
        int cur = 0;
        if (c.source == kSourceLocal) cur = local;
        else if (c.source != kSourceNone) {
            cur = slots;
            if (Step *s = add(Step::from_source)) s->which = c.source;
        }
        for (int i = 0; i < c.count; i++) {
            Unit *u = c.units[i];
            int16_t p[kMaxParams];
            for (int k = 0; k < kMaxParams; k++) {
                p[k] = -1;
                if (k >= u->type->param_count || !u->sub[k].used()) continue;
                int from = chain(u->sub[k], cur);
                p[k] = int16_t(slots);
                if (Step *s = add(Step::modulate)) { s->unit = u; s->which = uint8_t(k); s->in = int16_t(from); }
            }
            int out = slots;
            if (Step *s = add(Step::run_unit)) {
                s->unit = u;
                s->in = int16_t(cur);
                for (int k = 0; k < kMaxParams; k++) s->p[k] = p[k];
            }
            cur = out;
        }
        return cur;
    }
};

// The samples of a signal: a constant one is written out into its own buffer first.
const float *samples(Signal &s) {
    if (s.constant) for (int i = 0; i < kFrames; i++) s.data[i] = s.value;
    return s.data;
}

const char *const kSourceAbout[kSourceCount] = {"SILENCE", "THE LEFT AUDIO INPUT", "THE RIGHT AUDIO INPUT",
                                                "THE NOTE: 1 PER OCTAVE", "1 WHILE A NOTE HOLDS",
                                                "HOW HARD YOU PRESS", "WHAT ENTERS THIS UNIT"};

}  // namespace

const char *source_token(int source) { return kSourceTokens[source]; }
const char *source_label(int source) { return kSourceLabels[source]; }
const char *source_about(int source) { return kSourceAbout[source]; }

const UnitType *find_type(const char *name) {
    for (int i = 0; i < kUnitTypeCount; i++) if (strcmp(kUnitTypes[i]->name, name) == 0) return kUnitTypes[i];
    return nullptr;
}

Engine::~Engine() {
    RunList *list;
    while (to_audio_.pop(list)) free_list(list);
    while (to_main_.pop(list)) free_list(list);
    if (current_) free_list(current_);
    while (garbage_) { Unit *u = garbage_; garbage_ = u->next_free; free_unit(u); }
    for (int i = 0; i < root_.count; i++) free_unit(root_.units[i]);
}

Unit *Engine::insert(Chain &chain, int at, const UnitType *type) {
    if (chain.count >= kMaxUnits || at < 0 || at > chain.count) return nullptr;
    Unit *u = new Unit;
    u->type = type;
    u->chain = &chain;
    u->state = new uint32_t[(type->state_bytes + 3) / 4]();
    type->init(u->state);
    for (int k = 0; k < type->param_count; k++) {
        u->bias[k] = type->params[k].initial;
        u->gain[k] = type->params[k].gain;
        u->sub[k].owner = u;
        u->sub[k].owner_param = k;
        u->sub[k].source = type->params[k].source;
    }
    for (int i = chain.count; i > at; i--) chain.units[i] = chain.units[i - 1];
    chain.units[at] = u;
    chain.count++;
    unit_count_++;
    dirty_ = true;
    return u;
}

void Engine::remove(Chain &chain, int at) {
    if (at < 0 || at >= chain.count) return;
    Unit *u = chain.units[at];
    for (int i = at; i < chain.count - 1; i++) chain.units[i] = chain.units[i + 1];
    chain.units[--chain.count] = nullptr;
    drop_pins(u);
    if (tap_ == u) tap_ = nullptr;
    u->next_free = garbage_;                  // audio may still be running it: freed when its run list comes back
    garbage_ = u;
    dirty_ = true;
}

void Engine::swap(Chain &chain, int a, int b) {
    if (a < 0 || b < 0 || a >= chain.count || b >= chain.count) return;
    Unit *u = chain.units[a];
    chain.units[a] = chain.units[b];
    chain.units[b] = u;
    dirty_ = true;
}

void Engine::set_source(Chain &chain, int source) {
    chain.source = uint8_t(source);
    dirty_ = true;
}

void Engine::clear() {
    while (root_.count) remove(root_, root_.count - 1);
    root_.source = kSourceNone;
    dirty_ = true;
}

// A pin goes when its unit does, or any unit that one sits under.
void Engine::drop_pins(const Unit *removed) {
    for (Pin &pin : pins_) {
        for (const Unit *u = pin.unit; u; u = u->chain->owner) {
            if (u == removed) { pin = {}; break; }
        }
    }
}

int Engine::pin_of(const Unit *unit, int param) const {
    for (int i = 0; i < kPins; i++) if (pins_[i].unit == unit && pins_[i].param == param) return i;
    return -1;
}

void Engine::commit() {
    Flatten count{nullptr};
    count.chain(root_, 0);
    RunList *list = new RunList;
    list->steps = new Step[count.steps + 1];
    list->step_count = count.steps;
    list->slot_count = count.slots;
    list->signals = new Signal[count.slots];
    list->buffers = new float[count.slots][kFrames]();
    for (int i = 0; i < count.slots; i++) list->signals[i] = {list->buffers[i], 0.0f, i == 0};
    Flatten fill{list};
    list->out = fill.chain(root_, 0);
    if (!to_audio_.push(list)) {              // audio has not taken the last ones yet: collect() tries again
        free_list(list);
        dirty_ = true;
        return;
    }
    // What was removed since the last commit is still in the list audio runs now: it goes with that list.
    if (live_) live_->garbage = garbage_;
    else while (garbage_) { Unit *u = garbage_; garbage_ = u->next_free; free_unit(u); }
    garbage_ = nullptr;
    live_ = list;
    dirty_ = false;
}

void Engine::collect() {
    RunList *old;
    while (to_main_.pop(old)) free_list(old);
    if (dirty_) commit();
}

void Engine::free_unit(Unit *unit) {
    for (int k = 0; k < unit->type->param_count; k++) {
        Chain &c = unit->sub[k];
        for (int i = 0; i < c.count; i++) free_unit(c.units[i]);
    }
    unit_count_--;
    delete[] static_cast<uint32_t *>(unit->state);
    delete unit;
}

void Engine::free_list(RunList *list) {
    while (list->garbage) { Unit *u = list->garbage; list->garbage = u->next_free; free_unit(u); }
    delete[] list->steps;
    delete[] list->signals;
    delete[] list->buffers;
    delete list;
}

void Engine::scope(float *out) const {
    uint32_t at = scope_at_;
    for (int i = 0; i < kScope; i++) out[i] = scope_[(at + uint32_t(i)) % kScope];
}

void Engine::render(const float *in_l, const float *in_r, float *out) {
    RunList *next;
    while (to_audio_.pop(next)) {
        if (current_) to_main_.push(current_);
        current_ = next;
    }
    if (!current_) {                          // nothing committed yet
        enaga_clear(out, kFrames);
        return;
    }
    RunList &list = *current_;
    const Unit *tap = tap_;
    const float *tapped = nullptr;
    for (int i = 0; i < list.step_count; i++) {
        const Step &s = list.steps[i];
        Signal &o = list.signals[s.out];
        switch (s.kind) {
        case Step::from_source:
            if (s.which == kSourceInL || s.which == kSourceInR) {
                const float *in = s.which == kSourceInL ? in_l : in_r;
                o.constant = in == nullptr;
                o.value = in ? in[0] : 0.0f;
                if (in) memcpy(o.data, in, sizeof(float) * kFrames);
            } else {
                o.constant = true;
                o.value = s.which == kSourcePitch ? pitch_ : s.which == kSourceGate ? gate_ : pressure_;
            }
            break;
        case Step::modulate: {
            const Signal &in = list.signals[s.in];
            const float bias = s.unit->bias[s.which], gain = s.unit->gain[s.which];
            o.constant = in.constant;
            o.value = bias + gain * in.value;
            s.unit->heard[s.which] = o.value;
            if (!in.constant) for (int k = 0; k < kFrames; k++) o.data[k] = bias + gain * in.data[k];
            break;
        }
        case Step::run_unit: {
            Unit *u = s.unit;
            Signal p[kMaxParams];
            for (int k = 0; k < u->type->param_count; k++) {
                if (s.p[k] < 0) p[k] = {nullptr, u->bias[k], true};
                else p[k] = list.signals[s.p[k]];
            }
            o.constant = false;
            u->type->process(u->state, samples(list.signals[s.in]), p, &o);
            if (!o.constant) o.value = o.data[0];
            if (u == tap) tapped = samples(o);
            break;
        }
        }
    }
    memcpy(out, samples(list.signals[list.out]), sizeof(float) * kFrames);
    if (!tapped) tapped = out;
    uint32_t at = scope_at_;
    memcpy(&scope_[at], tapped, sizeof(float) * kFrames);     // kScope is a multiple of kFrames
    scope_at_ = (at + kFrames) % kScope;
}

}  // namespace nichoir
