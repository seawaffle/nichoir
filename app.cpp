// Nichoir: a modular synthesizer for Enaga, patched on the unit as chains of units with a sub-chain behind every
// parameter. This file joins Enaga's callbacks to the engine (engine.hpp) and the screens (screens.hpp).
//
// The pads and MIDI notes play the patch's NOTE sources; the patch is kept in PATCH.TXT in the app's data folder.
#include <enaga/app.hpp>
#include <enaga/files.hpp>

#include "engine.hpp"
#include "screens.hpp"

namespace {

constexpr int kFirstNote = 48;                  // pad 1 plays C3, then up in semitones
constexpr uint32_t kTextMax = 32768;            // a patch file

// The patch a unit with no PATCH.TXT starts with: a sawtooth through a filter that pressure opens and a VCA with
// an envelope, the filter and the envelope's times on the performance page.
const char kFirstPatch[] =
    "NICHOIR 1\n"
    "UNIT OSC\n"
    " PARAM PITCH 0.0000 12.0000\n"
    "  SOURCE PITCH\n"
    "UNIT FILTER\n"
    " PARAM CUT 5.0000 3.0000\n"
    "  PIN 0\n"
    "  SOURCE PRESSURE\n"
    " PARAM RESO 0.3000 0.5000\n"
    "  PIN 1\n"
    "UNIT VCA\n"
    " PARAM LEVEL 0.0000 0.8000\n"
    "  UNIT ENV\n"
    "   PARAM GATE 0.0000 1.0000\n"
    "    SOURCE GATE\n"
    "   PARAM ATK 1.0000 2.0000\n"
    "    PIN 2\n"
    "   PARAM REL 8.0000 2.0000\n"
    "    PIN 3\n";

}  // namespace

class Nichoir : public enaga::App {
public:
    bool init() override {
        text_ = new char[kTextMax];
        int n = 0;
        for (const char *s = enaga::files::data_folder(); *s && n < 100; s++) path_[n++] = *s;
        for (const char *s = "/PATCH.TXT"; *s; s++) path_[n++] = *s;
        path_[n] = 0;
        int32_t bytes = enaga::files::read_all(path_, text_, kTextMax);
        if (bytes <= 0 || !engine_.load(text_, uint32_t(bytes))) engine_.load(kFirstPatch, sizeof kFirstPatch - 1);
        screens_.reset();
        return true;
    }

    void update(uint32_t) override {
        engine_.collect();
        if (screens_.take_save()) save();
    }

    void stop() override { save(); }

    void on_key(int key, bool down) override {
        if (key == ENAGA_KEY_OCTAVE_LEFT || key == ENAGA_KEY_OCTAVE_RIGHT) {
            if (down) {
                int octave = octave_ + (key == ENAGA_KEY_OCTAVE_LEFT ? -1 : 1);
                if (octave >= -3 && octave <= 3) octave_ = octave;
            }
            return;
        }
        screens_.key(key, down);
    }
    void on_encoder(int encoder, int delta) override { screens_.encoder(encoder, delta); }

    void on_pad_press(int pad, int) override {
        pad_ = pad;
        note_on(kFirstNote + 12 * octave_ + pad);
    }
    void on_pad_release(int pad) override {
        if (pad != pad_) return;
        pad_ = -1;
        note_off(note_);
    }
    void on_pad_pressure(int pad, int pressure) override {
        if (pad == pad_) engine_.pressure(float(pressure) * (1.0f / 127.0f));
    }
    void on_midi(const enaga::MidiMessage &m) override {
        if (m.type() == enaga::MidiMessage::note_on) note_on(m.note());
        else if (m.type() == enaga::MidiMessage::note_off) note_off(m.note());
        else if (m.type() == enaga::MidiMessage::channel_pressure) engine_.pressure(float(m.pressure()) * (1.0f / 127.0f));
    }

    void draw(enaga::Canvas &canvas) override { screens_.draw(canvas); }

    // ---- audio context ----

    void audio(const float *in, float *out, uint32_t) override {   // always kFrames frames
        float left[nichoir::kFrames], right[nichoir::kFrames], mono[nichoir::kFrames];
        for (int i = 0; i < nichoir::kFrames; i++) {
            left[i] = in[2 * i];
            right[i] = in[2 * i + 1];
        }
        engine_.render(left, right, mono);
        for (int i = 0; i < nichoir::kFrames; i++) out[2 * i] = out[2 * i + 1] = mono[i];
    }

private:
    void note_on(int note) {
        note_ = note;
        engine_.note(float(note - 60) * (1.0f / 12.0f), true);
    }
    void note_off(int note) {
        if (note != note_) return;              // an older note let go: the newer one keeps sounding
        note_ = -1;
        engine_.note(float(note - 60) * (1.0f / 12.0f), false);
        engine_.pressure(0.0f);
    }
    void save() {
        uint32_t bytes = engine_.save(text_, kTextMax);
        if (bytes == 0 || enaga::files::save(path_, text_, bytes) < 0) screens_.notice("PATCH NOT SAVED");
    }

    nichoir::Engine engine_;
    nichoir::Screens screens_{engine_};
    char *text_ = nullptr;
    char path_[128] = {};
    int note_ = -1, pad_ = -1, octave_ = 0;
};

ENAGA_APP(Nichoir)
