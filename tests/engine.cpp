// The engine on a PC: enaga test .
// Each check builds a patch, renders it as audio() would and measures what came out.
#include <enaga/testing.hpp>

#include <cstring>

#include "../engine.hpp"

using namespace enaga::testing;
using namespace nichoir;

namespace {

const char kVoice[] =
    "NICHOIR 1\n"
    "UNIT OSC\n"
    " PARAM PITCH 0.0000 12.0000\n"
    "  SOURCE PITCH\n"
    " PARAM WAVE 3.0000 0.0000\n"
    "UNIT FILTER\n"
    " PARAM CUT 10.0000 2.0000\n"
    "  PIN 1\n"
    "UNIT VCA\n"
    " PARAM LEVEL 0.0000 1.0000\n"
    "  UNIT ENV\n"
    "   PARAM GATE 0.0000 1.0000\n"
    "    SOURCE GATE\n"
    "   PARAM ATK 0.0000 2.0000\n"
    "   PARAM SUS 1.0000 0.5000\n"
    "   PARAM REL 3.0000 2.0000\n";

Buffer run(Engine &engine, double seconds, const Buffer *in = nullptr) {
    size_t at = 0;
    return channel(render(frames(seconds), [&](float *left, float *right, int n) {
        engine.collect();
        engine.render(in ? in->data() + at : nullptr, nullptr, left);
        std::memcpy(right, left, sizeof(float) * size_t(n));
        at += size_t(n);
    }), 0);
}

Unit *add(Engine &engine, Chain &chain, const char *type) { return engine.insert(chain, chain.count, find_type(type)); }

}  // namespace

int main() {
    Checks t;

    // An empty patch is silent, and so is an engine nobody has committed to.
    {
        Engine engine;
        float out[kFrames];
        engine.render(nullptr, nullptr, out);
        t.check("silent before the first commit", out[0] == 0.0f && out[kFrames - 1] == 0.0f);
        t.near("an empty patch is silent", peak(run(engine, 0.1)), 0, 1e-9);
    }

    // One oscillator: middle C at pitch 0, an octave up at 12 semitones, and a knob turn needs no commit.
    {
        Engine engine;
        Unit *osc = add(engine, engine.root(), "OSC");
        osc->bias[1] = 3;                                         // sine
        Buffer out = run(engine, 0.5);
        t.near("OSC at 0 semitones: middle C", frequency(slice(out, 1000, 20000)), 261.63, 0.3);
        t.near("at full level", peak(out), 1.0, 0.02);
        osc->bias[0] = 12;
        t.near("12 semitones up", frequency(slice(run(engine, 0.5), 1000, 20000)), 523.25, 0.6);
        osc->bias[3] = 0.25f;
        t.near("LEVEL 0.25", peak(run(engine, 0.2)), 0.25, 0.01);
    }

    // A sub-chain modulates its parameter: bias + gain x the chain's output.
    {
        Engine engine;
        Unit *osc = add(engine, engine.root(), "OSC");
        osc->bias[1] = 3;
        engine.set_source(osc->sub[0], kSourcePitch);             // gain 12: an octave for 1.0
        engine.note(1.0f, true);
        t.near("NOTE PITCH 1.0 is an octave", frequency(slice(run(engine, 0.5), 1000, 20000)), 523.25, 0.6);
        // An LFO in the level's sub-chain: tremolo, so the level swings between 0 and 1.
        osc->bias[3] = 0.5f;
        osc->gain[3] = 0.5f;
        Unit *lfo = add(engine, osc->sub[3], "LFO");
        lfo->bias[0] = 8;                                         // 16 Hz
        Buffer out = run(engine, 0.5);
        t.near("an LFO on LEVEL: peaks near 1", peak(out), 1.0, 0.05);
        double quietest = 1;
        for (size_t at = 0; at + 100 <= out.size(); at += 100) quietest = std::min(quietest, peak(slice(out, at, at + 100)));
        t.below("and dips near 0", quietest, 0.1);
        engine.remove(osc->sub[3], 0);                            // while it plays
        t.near("the LFO removed: LEVEL is its bias", peak(slice(run(engine, 0.3), 2000, 14000)), 0.5, 0.01);
        t.check("and it was freed", engine.unit_count() == 1);
    }

    // The voice from text: silent until a note, sounding while it is held, silent after its release.
    {
        Engine engine;
        t.check("the patch loads", engine.load(kVoice, sizeof kVoice - 1));
        t.check("with four units", engine.unit_count() == 4);
        t.near("silent with no note", peak(run(engine, 0.2)), 0, 1e-6);
        engine.note(0.0f, true);
        Buffer out = run(engine, 0.5);
        t.near("a note sounds at middle C", frequency(slice(out, 2000, 20000)), 261.63, 0.3);
        t.near("at the sustain level", peak(slice(out, 12000, 24000)), 1.0, 0.03);
        engine.note(0.0f, false);
        out = run(engine, 0.5);
        t.near("silent after the release", peak(slice(out, 12000, 24000)), 0, 1e-4);

        t.check("CUT is pinned to knob B", engine.pin(1).unit == engine.root().units[1] && engine.pin(1).param == 0);
        // Saved and loaded again, the text is the same.
        std::vector<char> a(8192), b(8192);
        uint32_t na = engine.save(a.data(), 8192);
        Engine second;
        t.check("its own text loads", na > 0 && second.load(a.data(), na));
        uint32_t nb = second.save(b.data(), 8192);
        t.check("and saves the same", na == nb && std::memcmp(a.data(), b.data(), na) == 0);
        t.check("too small a buffer saves nothing", engine.save(a.data(), 20) == 0);

        // Removing a unit takes its sub-chains and its pins with it.
        engine.remove(engine.root(), 1);
        t.check("removing FILTER drops its pin", engine.pin(1).unit == nullptr);
        engine.remove(engine.root(), 1);                          // the VCA, and the ENV under it
        run(engine, 0.05);
        t.check("removing VCA frees ENV too", engine.unit_count() == 1);
    }

    // The filter: a low-pass at 320 Hz passes 100 Hz and cuts 5 kHz; the input source feeds the chain.
    {
        Engine engine;
        engine.set_source(engine.root(), kSourceInL);
        Unit *filter = add(engine, engine.root(), "FILTER");
        filter->bias[0] = 4;                                      // 20 x 2^4 = 320 Hz
        filter->bias[1] = 0;
        Buffer low = sine(100, frames(0.5), 0.5f), high = sine(5000, frames(0.5), 0.5f);
        t.near("low-pass passes 100 Hz", peak(slice(run(engine, 0.5, &low), 4800, 24000)), 0.5, 0.03);
        t.below("and cuts 5 kHz by 40 dB", peak(slice(run(engine, 0.5, &high), 4800, 24000)), 0.005);
        filter->bias[2] = 2;                                      // high-pass
        t.near("high-pass passes 5 kHz", peak(slice(run(engine, 0.5, &high), 4800, 24000)), 0.5, 0.03);
    }

    // Text that is not a patch, and a patch from a later version.
    {
        Engine engine;
        t.check("other text does not load", !engine.load("HELLO\n", 6));
        const char later[] = "NICHOIR 1\nUNIT WARP\n PARAM X 1.0 1.0\n  UNIT OSC\nUNIT OSC\n PARAM SHINE 1.0 1.0\n PARAM WAVE 3.0 0.0\n";
        t.check("an unknown unit is left out", engine.load(later, sizeof later - 1) && engine.unit_count() == 1);
        t.check("an unknown parameter too", engine.root().units[0]->bias[1] == 3.0f);
    }

    return t.finish();
}
