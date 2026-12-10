#include "screens.hpp"

#include <enaga/dsp/math.h>
#include <enaga/string.h>

namespace nichoir {
namespace {

using enaga::Canvas;
using enaga::ui::Line;

constexpr int kColumn = 32;                   // a parameter's column: five characters
constexpr int kChainY = 12, kNameY = 26, kValueY = 37, kModY = 48;
constexpr int kLowerY = 60, kLowerH = 54;     // the scope, or a picker
constexpr int kStatusY = 120;
constexpr uint32_t kTouchedMs = 1200, kClrMs = 2000;

int rounded(float v) { return int(v < 0 ? v - 0.5f : v + 0.5f); }

// A parameter's value in five characters or fewer.
void format(Line &out, const ParamInfo &info, float v) {
    switch (info.scale) {
    case Scale::choice:
        out.add(info.choices[rounded(v)]);
        break;
    case Scale::linear:
        if (info.decimals == 0) out.number(rounded(v));
        else out.fixed(rounded(v * (info.decimals == 1 ? 10.0f : 100.0f)), info.decimals);
        break;
    case Scale::hertz: {
        float hz = info.base * enaga_exp2(v);
        if (hz < 10.0f) out.fixed(rounded(hz * 100.0f), 2);
        else if (hz < 1000.0f) out.number(rounded(hz));
        else if (hz < 10000.0f) out.fixed(rounded(hz * 0.01f), 1).add('K');
        else out.number(rounded(hz * 0.001f)).add('K');
        break;
    }
    case Scale::time: {
        float ms = 1000.0f * info.base * enaga_exp2(v);
        if (ms < 1000.0f) out.number(rounded(ms)).add("MS");
        else out.fixed(rounded(ms * 0.01f), 1).add('S');
        break;
    }
    }
}

// What follows the value on the top line: "HZ", the parameter's own unit, or nothing.
const char *unit_of(const ParamInfo &info) {
    if (info.scale == Scale::hertz) return " HZ";
    return info.scale == Scale::linear && info.unit ? info.unit : "";
}

// Text in a box of the brightest grey, for the item in focus.
void inverse(Canvas &canvas, int x, int y, const char *text) {
    canvas.rect(x - 1, y - 1, enaga::ui::detail::length(text) * enaga::ui::char_width + 1, 9, 15);
    canvas.text(x, y, text, 0);
}

}  // namespace

void Screens::reset() {
    performing_ = true;
    picker_ = Picker::none;
    touched_unit_ = nullptr;
    go(&engine_.root(), 0);
}

void Screens::go(Chain *chain, int focus, int page) {
    chain_ = chain;
    focus_ = chain->count ? (focus < 0 ? 0 : focus >= chain->count ? chain->count - 1 : focus) : -1;
    page_ = page;
    clr_armed_ = false;
    engine_.tap(performing_ ? nullptr : focused());   // the scope: the unit in focus, or the patch's output
}

void Screens::touched(const Unit *unit, int param) {
    touched_unit_ = unit;
    touched_param_ = param;
    touched_ms_ = enaga::ms();
}

void Screens::turn_param(Unit *unit, int param, int delta, bool gain) {
    const ParamInfo &info = unit->type->params[param];
    if (gain) {
        if (info.scale == Scale::choice) return;
        const float span = info.max - info.min;
        float g = unit->gain[param] + float(delta) * info.step;
        unit->gain[param] = g < -span ? -span : g > span ? span : g;
    } else {
        float v = unit->bias[param] + float(delta) * info.step;
        unit->bias[param] = v < info.min ? info.min : v > info.max ? info.max : v;
    }
    touched(unit, param);
}

void Screens::toggle_pin(Unit *unit, int param) {
    int slot = engine_.pin_of(unit, param);
    if (slot >= 0) {
        engine_.pin(slot) = {};
        notice_.show("UNPINNED");
    } else {
        for (slot = 0; slot < kPins && engine_.pin(slot).unit; slot++) {}
        if (slot == kPins) { notice_.show("ALL FOUR PINS IN USE"); return; }
        engine_.pin(slot) = {unit, param};
        notice_.show(Line("PINNED TO KNOB ").add(char('A' + slot)));
    }
    save_ = true;
}

void Screens::encoder(int encoder, int delta) {
    if (performing_) {
        if (encoder < kPins && engine_.pin(encoder).unit) {
            turn_param(engine_.pin(encoder).unit, engine_.pin(encoder).param, delta, false);
        }
        return;
    }
    if (picker_ != Picker::none) {
        if (encoder == 4) {
            const int count = picker_ == Picker::unit ? kUnitTypeCount : int(kSourceCount);
            cursor_ = cursor_ + delta < 0 ? 0 : cursor_ + delta >= count ? count - 1 : cursor_ + delta;
        }
        return;
    }
    if (encoder == 4) {
        go(chain_, focus_ + delta);
    } else if (Unit *u = focused()) {
        int param = page_ * 4 + encoder;
        if (param < u->type->param_count) turn_param(u, param, delta, f1_);
    }
}

void Screens::key(int key, bool down) {
    if (key == ENAGA_KEY_F1) { f1_ = down; return; }
    if (!down) return;
    if (key == ENAGA_KEY_F8) {
        performing_ = !performing_;
        picker_ = Picker::none;
        engine_.tap(performing_ ? nullptr : focused());
        save_ = true;
        return;
    }
    if (performing_) return;
    if (picker_ != Picker::none) picker_key(key);
    else edit_key(key);
}

void Screens::picker_key(int key) {
    const int count = picker_ == Picker::unit ? kUnitTypeCount : int(kSourceCount);
    if (key == ENAGA_KEY_UP && cursor_ > 0) cursor_--;
    else if (key == ENAGA_KEY_DOWN && cursor_ < count - 1) cursor_++;
    else if (key == ENAGA_KEY_OK || key == ENAGA_KEY_PUSH_VALUE) choose();
    else if (key == ENAGA_KEY_CLR) picker_ = Picker::none;
}

void Screens::choose() {
    if (picker_ == Picker::unit) {
        if (engine_.insert(*chain_, focus_ + 1, kUnitTypes[cursor_])) {
            engine_.commit();
            go(chain_, focus_ + 1);
            save_ = true;
        } else {
            notice_.show("THE CHAIN IS FULL");
        }
    } else {
        engine_.set_source(*chain_, cursor_);
        engine_.commit();
        save_ = true;
    }
    picker_ = Picker::none;
}

void Screens::edit_key(int key) {
    Unit *u = focused();
    if (key != ENAGA_KEY_CLR) clr_armed_ = false;
    if (key >= ENAGA_KEY_PUSH_A && key <= ENAGA_KEY_PUSH_D) {
        int param = page_ * 4 + key - ENAGA_KEY_PUSH_A;
        if (!u || param >= u->type->param_count) return;
        if (f1_) toggle_pin(u, param);
        else if (u->type->params[param].scale == Scale::choice) notice_.show("NO CHAIN: A CHOICE");
        else go(&u->sub[param], 0);
    } else if (key == ENAGA_KEY_PUSH_VALUE) {
        picker_ = Picker::unit;
        cursor_ = 0;
    } else if (key == ENAGA_KEY_F2) {
        picker_ = Picker::source;
        cursor_ = chain_->source;
    } else if (key == ENAGA_KEY_UP) {
        if (Unit *owner = chain_->owner) {
            int at = 0;
            while (owner->chain->units[at] != owner) at++;
            go(owner->chain, at, chain_->owner_param / 4);
        }
    } else if (key == ENAGA_KEY_F4) {
        go(&engine_.root(), 0);
    } else if (key == ENAGA_KEY_LEFT) {
        if (page_ > 0) page_--;
    } else if (key == ENAGA_KEY_RIGHT) {
        if (u && (page_ + 1) * 4 < u->type->param_count) page_++;
    } else if (key == ENAGA_KEY_CLR) {
        if (!u) return;
        if (clr_armed_ && enaga::ms() - clr_ms_ < kClrMs) {
            touched_unit_ = nullptr;          // it may be this unit's, or one under it
            notice_.clear();
            engine_.remove(*chain_, focus_);
            engine_.commit();
            go(chain_, focus_);
            save_ = true;
        } else {
            clr_armed_ = true;
            clr_ms_ = enaga::ms();
            notice_.show("CLR AGAIN: DELETE", kClrMs);
        }
    } else if (key >= ENAGA_KEY_STEP1 && key < ENAGA_KEY_STEP1 + 16) {
        if (key - ENAGA_KEY_STEP1 < chain_->count) go(chain_, key - ENAGA_KEY_STEP1);
    }
}

// ---- drawing ----

void Screens::draw(Canvas &canvas) {
    canvas.clear();
    if (performing_) draw_perform(canvas);
    else draw_edit(canvas);
    notice_.draw(canvas);
}

void Screens::draw_load(Canvas &canvas) {
    Line load;
    load.number(int(enaga::audio_load_average() + 5) / 10).add('%');
    canvas.text(0, kStatusY, load, 6);
}

void Screens::draw_scope(Canvas &canvas) {
    static float trace[Engine::kScope];       // too large for the stack beside the rest of a draw
    engine_.scope(trace);
    enaga::ui::scope(canvas, 0, kLowerY, enaga::ui::screen_width, kLowerH, trace, Engine::kScope);
}

void Screens::draw_edit(Canvas &canvas) {
    Unit *u = focused();

    // The top line: the parameter being turned, in full, or where this chain is in the tree.
    Line top;
    if (touched_unit_ && enaga::ms() - touched_ms_ < kTouchedMs) {
        const ParamInfo &info = touched_unit_->type->params[touched_param_];
        top.add(info.full).add(f1_ ? " GAIN " : " ");
        if (f1_) top.fixed(rounded(touched_unit_->gain[touched_param_] * 100.0f), 2);
        else { format(top, info, touched_unit_->bias[touched_param_]); top.add(unit_of(info)); }
    } else {
        // Built from this chain upwards, then shown from the end if it is too long for the line.
        const char *parts[32];
        int n = 0;
        for (const Chain *c = chain_; c->owner && n < 30; c = c->owner->chain) {
            parts[n++] = c->owner->type->params[c->owner_param].name;
            parts[n++] = c->owner->type->name;
        }
        char path[32 * 7 + 8];
        int len = 0;
        for (const char *s = "OUT"; *s; s++) path[len++] = *s;
        while (n) {
            path[len++] = '/';
            for (const char *s = parts[--n]; *s; s++) path[len++] = *s;
        }
        path[len] = 0;
        if (len > Line::capacity) top.add('<').add(path + len - (Line::capacity - 1));
        else top.add(path);
    }
    canvas.text(0, 0, top, 15);
    canvas.rect(0, 9, enaga::ui::screen_width, 1, 3);

    // The chain: its source, then its units, scrolled so that the one in focus shows.
    int first = -1;                            // -1 is the source
    for (;;) {
        int width = 0;
        for (int i = first; i <= focus_; i++) {
            const char *name = i < 0 ? source_token(chain_->source) : chain_->units[i]->type->name;
            width += (enaga::ui::detail::length(name) + 1) * enaga::ui::char_width;
        }
        if (width <= enaga::ui::screen_width + enaga::ui::char_width || first >= focus_) break;
        first++;
    }
    int x = 1;
    for (int i = first; i < chain_->count && x < enaga::ui::screen_width; i++) {
        const char *name = i < 0 ? source_token(chain_->source) : chain_->units[i]->type->name;
        if (i >= 0 && i == focus_) inverse(canvas, x, kChainY, name);
        else canvas.text(x, kChainY, name, i < 0 ? 6 : 10);
        x += (enaga::ui::detail::length(name) + 1) * enaga::ui::char_width;
    }
    canvas.rect(0, kChainY + 10, enaga::ui::screen_width, 1, 3);

    // The focused unit's parameters, one column a knob.
    if (!u) {
        canvas.text(0, kNameY, "EMPTY CHAIN", 9);
        canvas.text(0, kValueY, "PUSH VALUE: ADD", 6);
        canvas.text(0, kModY, "F2: SOURCE", 6);
    } else {
        for (int k = 0; k < 4; k++) {
            int param = page_ * 4 + k, cx = k * kColumn + 1;
            if (param >= u->type->param_count) continue;
            const ParamInfo &info = u->type->params[param];
            if (engine_.pin_of(u, param) >= 0) canvas.rect(cx, kNameY - 3, kColumn - 4, 1, 12);
            canvas.text(cx, kNameY, info.name, 8);
            Line value;
            format(value, info, u->bias[param]);
            canvas.text(cx, kValueY, value, f1_ ? 8 : 15);
            if (u->sub[param].used()) {
                Line gain;
                gain.add('*').fixed(rounded(u->gain[param] * 10.0f), 1);
                canvas.text(cx, kModY, gain, f1_ ? 15 : 8);
            }
        }
    }
    canvas.rect(0, kLowerY - 3, enaga::ui::screen_width, 1, 3);

    if (picker_ != Picker::none) draw_picker(canvas);
    else draw_scope(canvas);

    draw_load(canvas);
    canvas.text(52, kStatusY, f1_ ? "GAIN" : "EDIT", 6);
    if (u && u->type->param_count > 4) {
        Line pages;
        pages.number(page_ + 1).add('/').number((u->type->param_count + 3) / 4);
        enaga::ui::text_right(canvas, kStatusY, pages, 6);
    }
}

void Screens::draw_picker(Canvas &canvas) {
    const bool units = picker_ == Picker::unit;
    const int count = units ? kUnitTypeCount : int(kSourceCount), rows = 5;
    canvas.text(0, kLowerY, units ? "ADD A UNIT" : "THE CHAIN'S SOURCE", 8);
    int first = cursor_ - rows / 2;
    if (first > count - rows) first = count - rows;
    if (first < 0) first = 0;
    for (int r = 0; r < rows && first + r < count; r++) {
        int i = first + r, y = kLowerY + 11 + 9 * r;
        const char *name = units ? kUnitTypes[i]->name : source_label(i);
        if (i == cursor_) inverse(canvas, 7, y, name);
        else canvas.text(7, y, name, 10);
    }
}

void Screens::draw_perform(Canvas &canvas) {
    enaga::ui::status_line(canvas, "NICHOIR", "PERFORM");
    bool any = false;
    for (int k = 0; k < kPins; k++) {
        const Pin &pin = engine_.pin(k);
        int cx = k * kColumn + 1;
        if (!pin.unit) { canvas.text(cx, kValueY, "-", 4); continue; }
        any = true;
        const ParamInfo &info = pin.unit->type->params[pin.param];
        Line unit;
        unit.shown(pin.unit->type->name, 5);
        canvas.text(cx, kNameY - 11, unit, 6);
        canvas.text(cx, kNameY, info.name, 9);
        Line value;
        format(value, info, pin.unit->bias[pin.param]);
        canvas.text(cx, kValueY, value, 15);
    }
    if (!any) canvas.text(0, kModY, "NO PINS: F8, F1+PUSH", 6);
    canvas.rect(0, kLowerY - 3, enaga::ui::screen_width, 1, 3);
    draw_scope(canvas);
    draw_load(canvas);
    enaga::ui::text_right(canvas, kStatusY, "F8: EDIT", 6);
}

}  // namespace nichoir
