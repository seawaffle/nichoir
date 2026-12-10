// Nichoir's two screens over an Engine: the editor (one chain, one unit in focus, its parameters on knobs A-D) and
// the performance page (the pinned parameters on the knobs). Main context only.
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
    enum class Picker : uint8_t { none, unit, source };

    Unit *focused() const { return focus_ >= 0 && focus_ < chain_->count ? chain_->units[focus_] : nullptr; }
    void go(Chain *chain, int focus, int page = 0);
    void edit_key(int key);
    void picker_key(int key);
    void choose();
    void turn_param(Unit *unit, int param, int delta, bool gain);
    void toggle_pin(Unit *unit, int param);
    void touched(const Unit *unit, int param);

    void draw_edit(enaga::Canvas &canvas);
    void draw_perform(enaga::Canvas &canvas);
    void draw_picker(enaga::Canvas &canvas);
    void draw_scope(enaga::Canvas &canvas);
    void draw_load(enaga::Canvas &canvas);

    Engine &engine_;
    Chain *chain_ = nullptr;                  // the chain shown; set by reset()
    int focus_ = -1;                          // the unit in focus, -1 in an empty chain
    int page_ = 0;                            // of the focused unit's parameters, four a page
    bool performing_ = true;
    bool f1_ = false;
    bool save_ = false;
    Picker picker_ = Picker::none;
    int cursor_ = 0;
    uint32_t clr_ms_ = 0;                     // when CLR was last pressed on a unit: a second press deletes it
    bool clr_armed_ = false;
    const Unit *touched_unit_ = nullptr;      // the parameter last turned, named in full on the top line
    int touched_param_ = 0;
    uint32_t touched_ms_ = 0;
    enaga::ui::Notice notice_;
};

}  // namespace nichoir
