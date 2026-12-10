// Nichoir's screens over an Engine: the editor (one chain, a cursor that stops on the chain's source, on each unit
// and between units, and the focused unit's parameters on knobs A-D) and the performance page (the pinned
// parameters on the knobs). Main context only.
#pragma once

#include <enaga/app.hpp>
#include <enaga/ui.hpp>

#include "engine.hpp"

namespace nichoir {

class Screens {
public:
    explicit Screens(Engine &engine) : engine_(engine) {}

    void reset();                             // after a patch is loaded: the top of the tree, performance mode
    void key(int key, bool down);
    void encoder(int encoder, int delta);
    void draw(enaga::Canvas &canvas);

    bool performing() const { return performing_; }
    // True once after each change of the patch's structure or a switch between the modes: time to save.
    bool take_save() { bool s = save_; save_ = false; return s; }
    void notice(const char *text) { notice_.show(text); }

private:
    enum class List : uint8_t { none, unit, source, menu };

    // The cursor's stops along a chain of n units: 0 the source, 1 the gap before unit 0, 2 unit 0, 3 the gap
    // after it ... 2n + 1 the gap at the end.
    bool on_source() const { return at_ == 0; }
    bool on_gap() const { return at_ & 1; }
    int gap() const { return (at_ - 1) / 2; }                  // the index a unit added here gets
    Unit *focused() const { return at_ >= 2 && !(at_ & 1) ? chain_->units[at_ / 2 - 1] : nullptr; }

    void go(Chain *chain, int at, int page = 0);
    void open(List list, int cursor);
    int list_count() const;
    void edit_key(int key);
    void list_key(int key);
    void choose();
    void turn_param(Unit *unit, int param, int delta, bool gain);
    void toggle_pin(Unit *unit, int param);

    void draw_help(enaga::Canvas &canvas);
    void draw_edit(enaga::Canvas &canvas);
    void draw_chain(enaga::Canvas &canvas);
    void draw_unit(enaga::Canvas &canvas, Unit *unit);
    void draw_list(enaga::Canvas &canvas);
    void draw_perform(enaga::Canvas &canvas);
    void draw_scope(enaga::Canvas &canvas, int y, int h, const char *label);
    void draw_hint(enaga::Canvas &canvas, const char *const *hints, int count);

    Engine &engine_;
    Chain *chain_ = nullptr;                  // the chain shown; set by reset()
    int at_ = 0;                              // the cursor's stop
    int page_ = 0;                            // of the focused unit's parameters, four a page
    bool performing_ = true;
    bool help_ = false;
    bool f1_ = false;
    bool save_ = false;
    List list_ = List::none;
    int cursor_ = 0;
    const Unit *touched_unit_ = nullptr;      // the parameter last turned, named in full on the top line
    int touched_param_ = 0;
    uint32_t touched_ms_ = 0;
    enaga::ui::Notice notice_;
};

}  // namespace nichoir
