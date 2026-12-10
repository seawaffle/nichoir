#include "screens.hpp"

#include <enaga/dsp/math.h>
#include <enaga/string.h>

namespace nichoir {
namespace {

using enaga::Canvas;
using enaga::ui::Line;
using enaga::ui::char_width;
using enaga::ui::screen_width;

constexpr int kColumn = 32;                   // a parameter's column: five characters
constexpr int kChainY = 13, kTileW = 17, kTileH = 13, kSourceW = 13, kPitch = 25;   // the chain's row of tiles
constexpr int kHeadY = 30;                    // the focused unit's name, or what the cursor is on
constexpr int kNameY = 41, kValueY = 51, kFaderY = 61, kModY = 67;
constexpr int kScopeY = 78, kScopeH = 38;
constexpr int kHintY = 120;
constexpr uint32_t kTouchedMs = 1200, kHintMs = 3000;

int rounded(float v) { return int(v < 0 ? v - 0.5f : v + 0.5f); }

// ---- Small drawings ----

// A picture as rows of text, '#' a lit pixel.
void picture(Canvas &canvas, int x, int y, const char *const *rows, int count, uint8_t grey) {
    for (int j = 0; j < count; j++) {
        for (int i = 0; rows[j][i]; i++) if (rows[j][i] == '#') canvas.pixel(x + i, y + j, grey);
    }
}

const char *const kIconOsc[] = {"....#.....#", "...##....##", "..#.#...#.#", ".#..#..#..#", "#...#.#...#",
                                "....##....#", "....#.....#"};
const char *const kIconFilter[] = {"######.....", "......#....", ".......#...", ".......#...", "........#..",
                                   "........#..", ".........##"};
const char *const kIconVca[] = {"#..........", "###........", "#..###.....", "#.....###..", "#..###.....",
                                "###........", "#.........."};
const char *const kIconEnv[] = {"..#........", ".#.#.......", ".#..####...", "#.......#..", "#.......#..",
                                "#........#.", "#.........#"};
const char *const kIconLfo[] = {"..##.......", ".#..#......", "#....#.....", "#....#....#", ".....#....#",
                                "......#..#.", ".......##.."};
const char *const kIconUnknown[] = {"...#####...", "..#.....#..", "......##...", ".....#.....", ".....#.....",
                                    "...........", ".....#....."};
const char *const kIconJack[] = {"..###..", ".#...#.", "#..#..#", "#.###.#", "#..#..#", ".#...#.", "..###.."};
const char *const kIconSilent[] = {"..###..", ".#...#.", "#.....#", "#.....#", "#.....#", ".#...#.", "..###.."};
const char *const kIconWave[] = {".#...", "#.#.#", "...#."};
const char *const kIconHouse[] = {"...#...", "..###..", ".#####.", "#######", ".##.##.", ".#####.", ".#####."};

const char *const *icon_of(const UnitType *type) {
    static const struct { const char *name; const char *const *icon; } icons[] = {
        {"OSC", kIconOsc}, {"FILTER", kIconFilter}, {"VCA", kIconVca}, {"ENV", kIconEnv}, {"LFO", kIconLfo}};
    for (const auto &i : icons) if (strcmp(i.name, type->name) == 0) return i.icon;
    return kIconUnknown;
}

// A box with its corners left off.
void frame(Canvas &canvas, int x, int y, int w, int h, uint8_t grey) {
    canvas.rect(x + 1, y, w - 2, 1, grey);
    canvas.rect(x + 1, y + h - 1, w - 2, 1, grey);
    canvas.rect(x, y + 1, 1, h - 2, grey);
    canvas.rect(x + w - 1, y + 1, 1, h - 2, grey);
}
void filled(Canvas &canvas, int x, int y, int w, int h, uint8_t grey) {
    canvas.rect(x + 1, y, w - 2, h, grey);
    canvas.rect(x, y + 1, w, h - 2, grey);
}
void load_at_right(Canvas &canvas) {
    Line load;
    load.number(int(enaga::audio_load_average() + 5) / 10).add('%');
    enaga::ui::text_right(canvas, 1, load, 9, screen_width - 1);
}

// The top line's band, with the load at its right.
void band(Canvas &canvas, const char *text) {
    canvas.rect(0, 0, screen_width, 10, 3);
    canvas.text(2, 1, text, 15);
    load_at_right(canvas);
}

// ---- Values ----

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

// Where a value sits in its parameter's range, 0-1.
float place(const ParamInfo &info, float v) {
    float t = (v - info.min) / (info.max - info.min);
    return t < 0.0f ? 0.0f : t > 1.0f ? 1.0f : t;
}

// The value as it sounds now: with its chain's modulation, if it has one.
float live(const Unit *unit, int param) {
    return unit->sub[param].used() ? unit->heard[param] : unit->bias[param];
}

// What a parameter's chain holds, in four characters: its last unit, or its source.
const char *chain_word(const Chain &chain) {
    static const char *const sources[kSourceCount] = {"-", "IN L", "IN R", "NOTE", "GATE", "PRES", "LOC"};
    return chain.count ? chain.units[chain.count - 1]->type->brief : sources[chain.source];
}

// A dial: a dim arc open at the bottom, lit up to the value as it sounds, with a pointer at the knob's own value.
void dial(Canvas &canvas, int cx, int cy, int r, float set, float sounding, bool lit) {
    for (int i = 0; i <= 40; i++) {
        float t = float(i) * (1.0f / 40.0f), turns = 0.375f + 0.75f * t;
        canvas.pixel(cx + rounded(float(r) * enaga_cos_turns(turns)), cy + rounded(float(r) * enaga_sin_turns(turns)),
                     lit && t <= sounding ? 13 : 4);
    }
    if (!lit) return;
    float turns = 0.375f + 0.75f * set;
    for (int i = 2; i <= r - 2; i++) {
        canvas.pixel(cx + rounded(float(i) * enaga_cos_turns(turns)), cy + rounded(float(i) * enaga_sin_turns(turns)), 15);
    }
}

}  // namespace

// ---- State ----

void Screens::reset() {
    performing_ = true;
    help_ = false;
    list_ = List::none;
    touched_unit_ = nullptr;
    go(&engine_.root(), engine_.root().count ? 2 : 1);
}

void Screens::go(Chain *chain, int at, int page) {
    chain_ = chain;
    const int last = 2 * chain->count + 1;
    at_ = at < 0 ? 0 : at > last ? last : at;
    page_ = page;
    // The scope shows the signal at the cursor: the unit in focus, or the one before a gap.
    const Unit *tap = focused();
    if (!tap && on_gap() && gap() > 0) tap = chain->units[gap() - 1];
    engine_.tap(performing_ ? nullptr : tap);
}

void Screens::open(List list, int cursor) {
    list_ = list;
    cursor_ = cursor;
}

int Screens::list_count() const {
    return list_ == List::unit ? kUnitTypeCount : list_ == List::source ? int(kSourceCount) : 3;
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
    touched_unit_ = unit;
    touched_param_ = param;
    touched_ms_ = enaga::ms();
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

// ---- Controls ----

void Screens::encoder(int encoder, int delta) {
    if (help_) return;
    if (performing_) {
        if (encoder < kPins && engine_.pin(encoder).unit) {
            turn_param(engine_.pin(encoder).unit, engine_.pin(encoder).param, delta, false);
        }
        return;
    }
    if (list_ != List::none) {
        if (encoder == 4) {
            const int count = list_count();
            cursor_ = cursor_ + delta < 0 ? 0 : cursor_ + delta >= count ? count - 1 : cursor_ + delta;
        }
        return;
    }
    if (encoder == 4) {
        go(chain_, at_ + delta);
    } else if (Unit *u = focused()) {
        int param = page_ * 4 + encoder;
        if (param < u->type->param_count) turn_param(u, param, delta, f1_);
    }
}

void Screens::key(int key, bool down) {
    if (key == ENAGA_KEY_F1) { f1_ = down; return; }
    if (!down) return;
    if (help_ || key == ENAGA_KEY_F3) { help_ = !help_; return; }
    if (key == ENAGA_KEY_F8) {
        performing_ = !performing_;
        list_ = List::none;
        go(chain_, at_, page_);
        save_ = true;
        return;
    }
    if (performing_) return;
    if (list_ != List::none) list_key(key);
    else edit_key(key);
}

void Screens::list_key(int key) {
    if (key == ENAGA_KEY_UP && cursor_ > 0) cursor_--;
    else if (key == ENAGA_KEY_DOWN && cursor_ < list_count() - 1) cursor_++;
    else if (key == ENAGA_KEY_OK || key == ENAGA_KEY_PUSH_VALUE) choose();
    else if (key == ENAGA_KEY_CLR) list_ = List::none;
}

void Screens::choose() {
    const List list = list_;
    list_ = List::none;
    if (list == List::unit) {
        const int at = gap();
        if (!engine_.insert(*chain_, at, kUnitTypes[cursor_])) { notice_.show("THE CHAIN IS FULL"); return; }
        go(chain_, 2 * at + 2);
    } else if (list == List::source) {
        engine_.set_source(*chain_, cursor_);
    } else {
        const int unit = at_ / 2 - 1;
        if (cursor_ == 2) {
            touched_unit_ = nullptr;          // it may be this unit's, or one under it
            engine_.remove(*chain_, unit);
            go(chain_, at_ - 1);
        } else {
            const int other = cursor_ == 0 ? unit - 1 : unit + 1;
            if (other < 0 || other >= chain_->count) {
                notice_.show(cursor_ == 0 ? "ALREADY FIRST" : "ALREADY LAST");
                return;
            }
            engine_.swap(*chain_, unit, other);
            go(chain_, 2 * other + 2, page_);
        }
    }
    engine_.commit();
    save_ = true;
}

void Screens::edit_key(int key) {
    Unit *u = focused();
    if (key >= ENAGA_KEY_PUSH_A && key <= ENAGA_KEY_PUSH_D) {
        int param = page_ * 4 + key - ENAGA_KEY_PUSH_A;
        if (!u || param >= u->type->param_count) return;
        if (f1_) toggle_pin(u, param);
        else if (u->type->params[param].scale == Scale::choice) notice_.show("A CHOICE: NO CHAIN");
        else go(&u->sub[param], u->sub[param].count ? 2 : 1);
    } else if (key == ENAGA_KEY_PUSH_VALUE || key == ENAGA_KEY_OK) {
        if (on_source()) open(List::source, chain_->source);
        else if (on_gap()) open(List::unit, 0);
        else open(List::menu, 0);
    } else if (key == ENAGA_KEY_CLR) {
        if (u) open(List::menu, 2);
    } else if (key == ENAGA_KEY_F2) {
        open(List::source, chain_->source);
    } else if (key == ENAGA_KEY_UP) {
        if (Unit *owner = chain_->owner) {
            int at = 0;
            while (owner->chain->units[at] != owner) at++;
            go(owner->chain, 2 * at + 2, chain_->owner_param / 4);
        }
    } else if (key == ENAGA_KEY_F4) {
        go(&engine_.root(), engine_.root().count ? 2 : 1);
    } else if (key == ENAGA_KEY_LEFT) {
        if (page_ > 0) page_--;
    } else if (key == ENAGA_KEY_RIGHT) {
        if (u && (page_ + 1) * 4 < u->type->param_count) page_++;
    } else if (key >= ENAGA_KEY_STEP1 && key < ENAGA_KEY_STEP1 + 16) {
        if (key - ENAGA_KEY_STEP1 < chain_->count) go(chain_, 2 * (key - ENAGA_KEY_STEP1) + 2);
    }
}

// ---- Drawing ----

void Screens::draw(Canvas &canvas) {
    canvas.clear();
    if (help_) draw_help(canvas);
    else if (performing_) draw_perform(canvas);
    else draw_edit(canvas);
    notice_.draw(canvas);
}

void Screens::draw_help(Canvas &canvas) {
    static const char *const lines[] = {
        "SOUND RUNS LEFT TO",  "RIGHT ALONG A CHAIN",   "OF UNITS.",           "",
        "EVERY KNOB HAS A",    "CHAIN OF ITS OWN:",     "PUSH THE KNOB TO GO", "IN, UP TO COME BACK.",
        "WHAT THAT CHAIN",     "PLAYS MOVES THE KNOB.", "",
    };
    band(canvas, "HOW IT WORKS");
    int y = 14;
    for (const char *line : lines) {
        canvas.text(2, y, line, 12);
        y += *line ? 9 : 4;
    }
    canvas.text(2, kHintY, "ANY KEY: CLOSE", 7);
}

void Screens::draw_scope(Canvas &canvas, int y, int h, const char *label) {
    static float trace[Engine::kScope];       // too large for the stack beside the rest of a draw
    engine_.scope(trace);
    canvas.rect(0, y, 1, h, 3);
    canvas.rect(screen_width - 1, y, 1, h, 3);
    enaga::ui::scope(canvas, 1, y, screen_width - 2, h, trace, Engine::kScope, 13);
    canvas.text(3, y, label, 5);
}

// One of the hints, a new one every few seconds.
void Screens::draw_hint(Canvas &canvas, const char *const *hints, int count) {
    canvas.text(2, kHintY, hints[(enaga::ms() / kHintMs) % uint32_t(count)], 7);
}

// The chain as a row: its source, then a tile a unit on a wire, the cursor on one of them or on the wire between.
void Screens::draw_chain(Canvas &canvas) {
    const int count = chain_->count, mid = kChainY + kTileH / 2;
    const int cursor_x = on_source() ? kSourceW / 2 : on_gap() ? kSourceW + gap() * kPitch + 4
                                                               : kSourceW + (at_ / 2 - 1) * kPitch + 8 + kTileW / 2;
    const int scroll = cursor_x > 100 ? cursor_x - 100 : 0;
    const int end = kSourceW + count * kPitch + 8 - scroll;

    canvas.rect(kSourceW - scroll, mid, end - (kSourceW - scroll), 1, 6);
    canvas.pixel(end - 2, mid - 2, 6);        // an arrowhead: the chain's output
    canvas.pixel(end - 1, mid - 1, 6);
    canvas.pixel(end - 1, mid + 1, 6);
    canvas.pixel(end - 2, mid + 2, 6);

    const char *const *jack = chain_->source == kSourceNone ? kIconSilent : kIconJack;
    if (on_source()) {
        filled(canvas, -scroll, kChainY, kSourceW, kTileH, 15);
        picture(canvas, 3 - scroll, kChainY + 3, jack, 7, 0);
    } else {
        frame(canvas, -scroll, kChainY, kSourceW, kTileH, 6);
        picture(canvas, 3 - scroll, kChainY + 3, jack, 7, 10);
    }
    for (int i = 0; i < count; i++) {
        const int x = kSourceW + i * kPitch + 8 - scroll;
        const bool focus = at_ == 2 * i + 2;
        canvas.rect(x, kChainY, kTileW, kTileH, 0);
        if (focus) filled(canvas, x, kChainY, kTileW, kTileH, 15);
        else frame(canvas, x, kChainY, kTileW, kTileH, 7);
        picture(canvas, x + 3, kChainY + 3, icon_of(chain_->units[i]->type), 7, focus ? 0 : 11);
    }
    if (on_gap()) {                           // a plus on the wire: a unit can go here
        const int x = kSourceW + gap() * kPitch + 4 - scroll;
        const uint8_t grey = (enaga::ms() / 300) & 1 ? 15 : 9;
        canvas.rect(x - 4, mid - 4, 9, 9, 0);
        canvas.rect(x - 3, mid, 7, 1, grey);
        canvas.rect(x, mid - 3, 1, 7, grey);
    }
}

void Screens::draw_unit(Canvas &canvas, Unit *u) {
    canvas.text(2, kHeadY, u->type->name, 15);
    const int pages = (u->type->param_count + 3) / 4;
    for (int p = 0; p < pages && pages > 1; p++) {       // a dot a page
        canvas.rect(screen_width - 6 * (pages - p), kHeadY + 2, 4, 4, p == page_ ? 15 : 5);
    }
    for (int k = 0; k < 4; k++) {
        const int param = page_ * 4 + k, x = k * kColumn + 2;
        if (param >= u->type->param_count) continue;
        const ParamInfo &info = u->type->params[param];
        canvas.text(x, kNameY, info.name, 9);
        if (engine_.pin_of(u, param) >= 0) {             // pinned: underlined
            canvas.rect(x, kNameY + 8, enaga::ui::detail::length(info.name) * char_width - 1, 1, 15);
        }
        Line value;
        format(value, info, u->bias[param]);
        canvas.text(x, kValueY, value, f1_ ? 8 : 15);
        if (info.scale == Scale::choice) continue;
        // A fader: lit up to the value as it sounds, with a mark at the knob's own value.
        const int w = kColumn - 5;
        canvas.rect(x, kFaderY + 1, w, 1, 4);
        canvas.rect(x, kFaderY, rounded(place(info, live(u, param)) * float(w - 1)) + 1, 3, 10);
        canvas.rect(x + rounded(place(info, u->bias[param]) * float(w - 1)), kFaderY - 1, 1, 5, 15);
        if (f1_) {
            Line gain;
            gain.add('*').fixed(rounded(u->gain[param] * 10.0f), 1);
            canvas.text(x, kModY, gain, 15);
        } else if (u->sub[param].used()) {
            picture(canvas, x, kModY + 2, kIconWave, 3, 13);
            Line word;
            word.shown(chain_word(u->sub[param]), 4);
            canvas.text(x + 7, kModY, word, 9);
        }
    }
}

void Screens::draw_edit(Canvas &canvas) {
    Unit *u = focused();

    // The top line: the parameter being turned, in full, or where this chain is in the tree.
    Line top;
    if (touched_unit_ && enaga::ms() - touched_ms_ < kTouchedMs) {
        const ParamInfo &info = touched_unit_->type->params[touched_param_];
        top.add(info.full).add(f1_ ? " DEPTH " : " ");
        if (f1_) top.fixed(rounded(touched_unit_->gain[touched_param_] * 100.0f), 2);
        else { format(top, info, touched_unit_->bias[touched_param_]); top.add(unit_of(info)); }
    } else {
        // Built from this chain upwards, then shown from the end if it is too long for the line.
        const char *parts[32];
        int n = 0;
        for (const Chain *c = chain_; c->owner && n < 30; c = c->owner->chain) {
            parts[n++] = c->owner->type->params[c->owner_param].name;
            parts[n++] = c->owner->type->brief;
        }
        char path[32 * 6 + 8];
        int len = 0;
        for (const char *s = "OUT"; *s; s++) path[len++] = *s;
        while (n) {
            path[len++] = '/';
            for (const char *s = parts[--n]; *s; s++) path[len++] = *s;
        }
        path[len] = 0;
        const int room = Line::capacity - 5;  // the load is at the right
        if (len > room) top.add('<').add(path + len - (room - 1));
        else top.add(path);
    }
    band(canvas, top);
    draw_chain(canvas);

    if (list_ != List::none) {
        draw_list(canvas);
        return;
    }

    const char *hints[8];
    int n = 0;
    if (f1_) {
        hints[n++] = "TURN: DEPTH PUSH: PIN";
    } else {
        if (u) {
            hints[n++] = "TURN A-D: CHANGE";
            hints[n++] = "PUSH A-D: MODULATE IT";
            if (u->type->param_count > 4) hints[n++] = "LEFT/RIGHT: MORE";
            hints[n++] = "PUSH VALUE: MOVE, DEL";
            hints[n++] = "HOLD F1: DEPTH, PIN";
        } else {
            hints[n++] = on_source() ? "PUSH VALUE: CHOOSE" : "PUSH VALUE: ADD HERE";
        }
        hints[n++] = "TURN VALUE: ALONG";
        if (chain_->owner) hints[n++] = "UP: BACK OUT";
        hints[n++] = "F8: PLAY   F3: HELP";
    }

    const Unit *before = on_gap() && gap() > 0 ? chain_->units[gap() - 1] : nullptr;
    Line label;
    if (u || before) label.add((u ? u : before)->type->name).add(" OUT");
    else label.add("PATCH OUT");

    if (u) {
        draw_unit(canvas, u);
    } else if (on_source()) {
        canvas.text(2, kHeadY, "SOURCE", 15);
        canvas.text(2, kNameY, "THE CHAIN STARTS WITH", 9);
        canvas.text(2, kValueY, source_label(chain_->source), 15);
        canvas.text(2, kModY - 4, source_about(chain_->source), 9);
    } else {
        canvas.text(2, kHeadY, chain_->count ? "A PLACE FOR A UNIT" : "AN EMPTY CHAIN", 15);
        canvas.text(2, kNameY + 4, "PUSH VALUE TO ADD", 9);
        canvas.text(2, kValueY + 4, "A UNIT HERE", 9);
    }
    draw_scope(canvas, kScopeY, kScopeH, label);
    draw_hint(canvas, hints, n);
}

// A list over everything below the chain: the units to add, the sources, or what to do with a unit.
void Screens::draw_list(Canvas &canvas) {
    static const char *const menu[] = {"MOVE LEFT", "MOVE RIGHT", "DELETE"};
    const int count = list_count(), rows = 6;
    Line title;
    if (list_ == List::unit) title.add("ADD A UNIT");
    else if (list_ == List::source) title.add("START THE CHAIN WITH");
    else title.add(focused()->type->name);
    canvas.text(2, kHeadY, title, 15);
    int first = cursor_ - rows / 2;
    if (first > count - rows) first = count - rows;
    if (first < 0) first = 0;
    for (int r = 0; r < rows && first + r < count; r++) {
        const int i = first + r, y = kHeadY + 11 + 10 * r;
        const bool here = i == cursor_;
        if (here) filled(canvas, 0, y - 1, screen_width, 10, 15);
        const uint8_t grey = here ? 0 : 11;
        if (list_ == List::unit) {
            picture(canvas, 4, y, icon_of(kUnitTypes[i]), 7, grey);
            canvas.text(20, y, kUnitTypes[i]->name, grey);
        } else if (list_ == List::source) {
            picture(canvas, 6, y, i == kSourceNone ? kIconSilent : kIconJack, 7, grey);
            canvas.text(20, y, source_label(i), grey);
        } else {
            canvas.text(8, y, menu[i], grey);
        }
    }
    const char *about = list_ == List::unit ? kUnitTypes[cursor_]->about
                        : list_ == List::source ? source_about(cursor_) : "";
    canvas.text(2, kHintY - 12, about, 9);
    canvas.text(2, kHintY, "OK: CHOOSE  CLR: BACK", 7);
}

void Screens::draw_perform(Canvas &canvas) {
    canvas.rect(0, 0, screen_width, 10, 3);
    picture(canvas, 2, 1, kIconHouse, 7, 15);
    canvas.text(12, 1, "NICHOIR", 15);
    load_at_right(canvas);

    bool any = false;
    for (int k = 0; k < kPins; k++) {
        const Pin &pin = engine_.pin(k);
        const int x = k * kColumn + 2, cx = k * kColumn + kColumn / 2;
        if (!pin.unit) { dial(canvas, cx, 34, 9, 0, 0, false); continue; }
        any = true;
        const ParamInfo &info = pin.unit->type->params[pin.param];
        const float set = place(info, pin.unit->bias[pin.param]);
        canvas.text(x, 13, pin.unit->type->brief, 6);
        dial(canvas, cx, 34, 9, set, info.scale == Scale::choice ? set : place(info, live(pin.unit, pin.param)), true);
        canvas.text(x, 47, info.name, 9);
        Line value;
        format(value, info, pin.unit->bias[pin.param]);
        canvas.text(x, 57, value, 15);
    }
    if (!any) canvas.text(2, 57, "NO KNOBS PINNED YET", 9);
    draw_scope(canvas, 70, 46, "OUT");
    static const char *const hints[] = {"PADS: PLAY", "KNOBS A-D: THE DIALS", "F8: EDIT THE PATCH", "F3: HELP"};
    draw_hint(canvas, hints, 4);
}

}  // namespace nichoir
