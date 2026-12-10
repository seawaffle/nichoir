// Nichoir's engine: a patch as a tree of chains, flattened into a run list that the audio context walks once a
// block. No screen, no controls: the editor (ui.cpp) and the tests (tests/) both drive it through this header.
//
// Two contexts (Enaga's docs/api.md, "The two contexts"). The main context owns the tree and edits it; the audio
// context sees only run lists, which point at units. An edit builds a new run list and queues it; audio() switches
// at a block boundary and hands the old one back, and only then are the units that edit removed freed.
#pragma once

#include <enaga/abi.h>
#include <enaga/queue.hpp>

#include <stddef.h>
#include <stdint.h>

namespace nichoir {

constexpr int kFrames = ENAGA_BLOCK_FRAMES;
constexpr int kMaxParams = 8;                 // per unit
constexpr int kMaxUnits = 16;                 // per chain: one per STEP key
constexpr int kPins = 4;                      // one performance page

// A signal for one block: kFrames samples, or one value when `constant` (data's contents are then undefined).
// `value` is always set: the first sample of a signal that is not constant.
struct Signal {
    float *data;
    float value;
    bool constant;
};

enum class Scale : uint8_t {
    linear,                                   // the value as it is, with `unit`
    hertz,                                    // base x 2^value Hz
    time,                                     // base x 2^value seconds
    choice,                                   // an index into `choices`; no sub-chain
};

struct ParamInfo {
    const char *name;                         // five characters at most: a column of the editor
    const char *full;                         // on the editor's top line
    Scale scale;
    float min, max, initial;
    float step;                               // one detent of a knob
    float gain;                               // the initial modulation gain: value = bias + gain x sub-chain
    float base;                               // hertz and time: the value at 0
    uint8_t decimals;                         // linear: digits shown after the point
    const char *unit;                         // linear: "ST", "%" or nullptr
    const char *const *choices;               // choice: max + 1 names
    uint8_t source;                           // the sub-chain's source in a new unit (Source)
};

struct UnitType {
    const char *name;                         // six characters at most
    const char *brief;                        // five at most: in a column, and in the path on the top line
    const char *about;                        // a line for the unit picker
    const ParamInfo *params;
    int param_count;
    uint32_t state_bytes;
    void (*init)(void *state);
    // Audio context. `in` is kFrames samples; p has the unit's parameters; writes out->data, or sets out->constant
    // and out->value.
    void (*process)(void *state, const float *in, const Signal *p, Signal *out);
};

extern const UnitType *const kUnitTypes[];
extern const int kUnitTypeCount;
const UnitType *find_type(const char *name);

enum Source : uint8_t {
    kSourceNone,                              // silence
    kSourceInL, kSourceInR,                   // the audio input
    kSourcePitch,                             // the note played, 1.0 an octave, 0 at middle C
    kSourceGate,                              // 1 while a note is held
    kSourcePressure,                          // the pad's pressure, 0-1
    kSourceLocal,                             // the signal entering the unit this sub-chain belongs to
    kSourceCount
};
const char *source_token(int source);         // in patch files: "NONE", "IN-L" ...
const char *source_label(int source);         // on the screen: "NOTE PITCH" ...
const char *source_about(int source);         // a line saying what it is

struct Unit;

struct Chain {
    uint8_t source = kSourceNone;
    int count = 0;
    Unit *units[kMaxUnits] = {};
    Unit *owner = nullptr;                    // the unit whose parameter this chain modulates; nullptr at the top
    int owner_param = -1;
    bool used() const { return source != kSourceNone || count > 0; }
};

struct Unit {
    const UnitType *type = nullptr;
    void *state = nullptr;
    volatile float bias[kMaxParams] = {};     // written by the main context, read by audio
    volatile float gain[kMaxParams] = {};
    volatile float heard[kMaxParams] = {};    // written by audio: a modulated parameter's value, for the screen
    Chain sub[kMaxParams];
    Chain *chain = nullptr;                   // the chain it sits in
    Unit *next_free = nullptr;
};

struct Pin {
    Unit *unit = nullptr;
    int param = 0;
};

struct RunList;

class Engine {
public:
    ~Engine();                                // main context, with audio stopped (tests: Enaga never destroys an app)

    // ---- main context ----

    Chain &root() { return root_; }
    // A new unit of `type` at position `at` (0..chain.count) of a chain, or nullptr when the chain is full.
    Unit *insert(Chain &chain, int at, const UnitType *type);
    void remove(Chain &chain, int at);
    void swap(Chain &chain, int a, int b);    // two units change places
    void set_source(Chain &chain, int source);
    void clear();                             // an empty patch
    // After edits: builds the run list and hands it to the audio context. Parameter changes (bias, gain) need none.
    void commit();
    // Frees what the audio context has let go of. Call it every update().
    void collect();

    Pin &pin(int slot) { return pins_[slot]; }
    int pin_of(const Unit *unit, int param) const;      // the slot, or -1

    // The note the patch's NOTE sources give: pitch in octaves from middle C, gate, pressure 0-1.
    void note(float pitch, bool gate) { pitch_ = pitch; gate_ = gate ? 1.0f : 0.0f; }
    void pressure(float p) { pressure_ = p; }

    // The patch as text, and back. save returns the bytes written (no terminator), 0 if `size` is too small.
    // load replaces the patch and commits; false (an empty patch) when the text is not a patch.
    uint32_t save(char *out, uint32_t size) const;
    bool load(const char *text, uint32_t bytes);

    // The scope: the last kScope samples of `unit`'s output (nullptr: the patch's), oldest first.
    static constexpr int kScope = 512;
    void tap(const Unit *unit) { tap_ = unit; }
    void scope(float *out) const;

    int unit_count() const { return unit_count_; }

    // ---- audio context ----

    // One block: kFrames samples of each input (nullptr: silence) to kFrames of mono output.
    void render(const float *in_l, const float *in_r, float *out);

private:
    void free_unit(Unit *unit);
    void free_list(RunList *list);
    void drop_pins(const Unit *removed);

    Chain root_;
    Pin pins_[kPins];
    int unit_count_ = 0;
    bool dirty_ = true;                       // the first collect() commits the empty patch
    RunList *live_ = nullptr;                 // the newest list handed to audio
    Unit *garbage_ = nullptr;                 // removed since then

    enaga::Queue<RunList *, 16> to_audio_, to_main_;
    volatile float pitch_ = 0.0f, gate_ = 0.0f, pressure_ = 0.0f;
    const Unit *volatile tap_ = nullptr;

    // audio context only
    RunList *current_ = nullptr;
    float scope_[kScope] = {};
    volatile uint32_t scope_at_ = 0;
};

}  // namespace nichoir
