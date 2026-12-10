// Nichoir's units: each a state struct, a table of parameters and a process function over Enaga's DSP library.
//
// A parameter that changes within a block (its Signal is not constant) is read every kSegment samples where the
// library function takes one value a call (an oscillator's pitch, a filter's cutoff): 3 kHz, not audio rate.
#include "engine.hpp"

#include <enaga/dsp.h>
#include <enaga/dsp/modulation.hpp>
#include <enaga/string.h>

namespace nichoir {
namespace {

constexpr int kSegment = 16;
constexpr int kSegments = kFrames / kSegment;
constexpr float kRate = float(ENAGA_SAMPLE_RATE);

// out = samples x level, for a level that may change within the block.
void apply_level(float *buf, const Signal &level) {
    if (level.constant) enaga_scale(buf, kFrames, level.value);
    else enaga_multiply(buf, level.data, kFrames);
}

// ---- OSC: a band-limited oscillator added to its input ----

const char *const kOscWaves[] = {"SAW", "PULSE", "TRI", "SINE"};
const ParamInfo kOscParams[] = {
    {"PITCH", "PITCH", Scale::linear, -48, 48, 0, 1, 12, 0, 0, "ST", nullptr, kSourceNone},
    {"WAVE", "WAVE", Scale::choice, 0, 3, 0, 1, 0, 0, 0, nullptr, kOscWaves, kSourceNone},
    {"WIDTH", "PULSE WIDTH", Scale::linear, 0.05f, 0.95f, 0.5f, 0.01f, 0.4f, 0, 2, nullptr, nullptr, kSourceNone},
    {"LEVEL", "LEVEL", Scale::linear, 0, 1, 1, 0.01f, 1, 0, 2, nullptr, nullptr, kSourceNone},
};

float osc_dt(float semitones) {               // cycles a sample; 0 semitones is middle C
    return enaga_clamp(261.6256f / kRate * enaga_semitones(semitones), 1e-7f, 0.49f);
}

void osc_init(void *state) { *static_cast<enaga_oscillator *>(state) = {}; }

void osc_process(void *state, const float *in, const Signal *p, Signal *out) {
    enaga_oscillator *o = static_cast<enaga_oscillator *>(state);
    const int wave = int(p[1].value + 0.5f);
    const float width = enaga_clamp(p[2].value, 0.05f, 0.95f);
    float wave_out[kFrames];
    enaga_clear(wave_out, kFrames);
    if (p[0].constant) {
        float dt = osc_dt(p[0].value);
        enaga_oscillator_add(o, wave_out, kFrames, wave, dt, enaga_reciprocal(dt), 1.0f, width);
    } else {
        for (int s = 0; s < kSegments; s++) {
            float dt = osc_dt(p[0].data[s * kSegment]);
            enaga_oscillator_add(o, wave_out + s * kSegment, kSegment, wave, dt, enaga_reciprocal(dt), 1.0f, width);
        }
    }
    apply_level(wave_out, p[3]);
    memcpy(out->data, in, sizeof(float) * kFrames);
    enaga_add(out->data, wave_out, kFrames);
}

const UnitType kOsc = {"OSC", "OSC", "A PITCHED WAVE", kOscParams, 4, sizeof(enaga_oscillator), osc_init, osc_process};

// ---- FILTER: a state-variable filter ----

const char *const kFilterModes[] = {"LOW", "BAND", "HIGH"};
const ParamInfo kFilterParams[] = {
    {"CUT", "CUTOFF", Scale::hertz, 0, 10, 6, 1.0f / 12, 2, 20, 0, nullptr, nullptr, kSourceNone},
    {"RESO", "RESONANCE", Scale::linear, 0, 1, 0.2f, 0.01f, 0.5f, 0, 2, nullptr, nullptr, kSourceNone},
    {"MODE", "MODE", Scale::choice, 0, 2, 0, 1, 0, 0, 0, nullptr, kFilterModes, kSourceNone},
};

enaga_svf_coefficients filter_coefficients(float octaves, float resonance) {
    float g = enaga_tan_pi(enaga_clamp(20.0f / kRate * enaga_exp2(octaves), 0.0001f, 0.45f));
    float k = 1.41421356f - 1.38f * enaga_clamp(resonance, 0.0f, 1.0f);   // Q from 0.71 (flat) to 30
    float a1 = enaga_reciprocal(1.0f + g * (g + k));
    return {a1, g * a1, g * g * a1, k};
}

void filter_init(void *state) { *static_cast<enaga_svf *>(state) = {}; }

void filter_process(void *state, const float *in, const Signal *p, Signal *out) {
    enaga_svf *f = static_cast<enaga_svf *>(state);
    const int mode = int(p[2].value + 0.5f);
    if (p[0].constant && p[1].constant) {
        enaga_svf_coefficients c = filter_coefficients(p[0].value, p[1].value);
        enaga_svf_process(f, &c, mode, in, out->data, kFrames);
        return;
    }
    for (int s = 0; s < kSegments; s++) {
        const int at = s * kSegment;
        enaga_svf_coefficients c = filter_coefficients(p[0].constant ? p[0].value : p[0].data[at],
                                                       p[1].constant ? p[1].value : p[1].data[at]);
        enaga_svf_process(f, &c, mode, in + at, out->data + at, kSegment);
    }
}

const UnitType kFilter = {"FILTER", "FILT", "CUTS HIGHS OR LOWS", kFilterParams, 3, sizeof(enaga_svf), filter_init, filter_process};

// ---- VCA: its input times a level ----

const ParamInfo kVcaParams[] = {
    {"LEVEL", "LEVEL", Scale::linear, 0, 2, 1, 0.01f, 1, 0, 2, nullptr, nullptr, kSourceNone},
};

struct Vca { float last; };                   // the level at the end of the last block; below 0: none yet

void vca_init(void *state) { static_cast<Vca *>(state)->last = -1.0f; }

void vca_process(void *state, const float *in, const Signal *p, Signal *out) {
    Vca *v = static_cast<Vca *>(state);
    if (!p[0].constant) {
        for (int i = 0; i < kFrames; i++) out->data[i] = in[i] * p[0].data[i];
        v->last = p[0].data[kFrames - 1];
        return;
    }
    // A knob's step would click: the level glides to its new value across the block.
    float level = v->last < 0.0f ? p[0].value : v->last;
    const float step = (p[0].value - level) * (1.0f / kFrames);
    for (int i = 0; i < kFrames; i++) {
        level += step;
        out->data[i] = in[i] * level;
    }
    v->last = p[0].value;
}

const UnitType kVca = {"VCA", "VCA", "A LEVEL: LOUD OR SOFT", kVcaParams, 1, sizeof(Vca), vca_init, vca_process};

// ---- ENV: an ADSR envelope, started by its GATE parameter; ignores its input ----

const ParamInfo kEnvParams[] = {
    {"GATE", "GATE", Scale::linear, 0, 1, 0, 1, 1, 0, 0, nullptr, nullptr, kSourceGate},
    {"ATK", "ATTACK", Scale::time, 0, 13, 1, 0.25f, 2, 0.001f, 0, nullptr, nullptr, kSourceNone},
    {"DEC", "DECAY", Scale::time, 0, 13, 8, 0.25f, 2, 0.001f, 0, nullptr, nullptr, kSourceNone},
    {"SUS", "SUSTAIN", Scale::linear, 0, 1, 0.7f, 0.01f, 0.5f, 0, 2, nullptr, nullptr, kSourceNone},
    {"REL", "RELEASE", Scale::time, 0, 13, 8, 0.25f, 2, 0.001f, 0, nullptr, nullptr, kSourceNone},
};

struct Env {
    enaga_envelope envelope;
    enaga_envelope_shape shape;
    float times[4];                           // the parameter values the shape was made from
    float last_gate;                          // the gate signal's last sample
    bool gate;
};

void env_init(void *state) {
    Env *e = static_cast<Env *>(state);
    *e = {};
    e->times[0] = -1.0f;                      // no shape yet
}

void env_process(void *state, const float *, const Signal *p, Signal *out) {
    Env *e = static_cast<Env *>(state);
    if (p[1].value != e->times[0] || p[2].value != e->times[1] || p[3].value != e->times[2] ||
        p[4].value != e->times[3]) {
        for (int i = 0; i < 4; i++) e->times[i] = p[1 + i].value;
        e->shape = enaga::dsp::EnvelopeShape::make(0.001f * enaga_exp2(p[1].value), 0.001f * enaga_exp2(p[2].value),
                                                   p[3].value, 0.001f * enaga_exp2(p[4].value), kRate);
    }
    // The gate is followed a block at a time; a pulse shorter than a block still starts the envelope.
    bool on = p[0].value > 0.5f, pulse = false;
    if (!p[0].constant) {
        float before = e->last_gate;
        for (int i = 0; i < kFrames; i++) {
            if (p[0].data[i] > 0.5f && before <= 0.5f) pulse = true;
            before = p[0].data[i];
        }
        e->last_gate = before;
        on = before > 0.5f;
    } else {
        e->last_gate = p[0].value;
    }
    if ((on && !e->gate) || pulse) e->envelope.stage = ENAGA_ENV_ATTACK;
    else if (!on && e->gate && e->envelope.stage != ENAGA_ENV_IDLE) e->envelope.stage = ENAGA_ENV_RELEASE;
    e->gate = on || pulse;                    // after a pulse that has ended, the next block releases
    if (e->envelope.stage == ENAGA_ENV_IDLE) {
        out->constant = true;
        out->value = 0.0f;
        return;
    }
    enaga_envelope_render(&e->envelope, &e->shape, out->data, kFrames);
}

const UnitType kEnv = {"ENV", "ENV", "SHAPES EACH NOTE", kEnvParams, 5, sizeof(Env), env_init, env_process};

// ---- LFO: a slow oscillator, -1 to 1; ignores its input ----

const char *const kLfoWaves[] = {"SINE", "TRI", "SAW", "SQR"};
const int kLfoWaveIds[] = {ENAGA_WAVE_SINE, ENAGA_WAVE_TRIANGLE, ENAGA_WAVE_SAW, ENAGA_WAVE_SQUARE};
const ParamInfo kLfoParams[] = {
    {"RATE", "RATE", Scale::hertz, 0, 12, 4, 0.125f, 2, 0.0625f, 0, nullptr, nullptr, kSourceNone},
    {"WAVE", "WAVE", Scale::choice, 0, 3, 0, 1, 0, 0, 0, nullptr, kLfoWaves, kSourceNone},
    {"LEVEL", "LEVEL", Scale::linear, 0, 1, 1, 0.01f, 1, 0, 2, nullptr, nullptr, kSourceNone},
};

void lfo_process(void *state, const float *, const Signal *p, Signal *out) {
    enaga_oscillator *o = static_cast<enaga_oscillator *>(state);
    float dt = enaga_clamp(0.0625f / kRate * enaga_exp2(p[0].value), 1e-7f, 0.49f);
    enaga_clear(out->data, kFrames);
    enaga_oscillator_add(o, out->data, kFrames, kLfoWaveIds[int(p[1].value + 0.5f)], dt, enaga_reciprocal(dt), 1.0f,
                         0.5f);
    apply_level(out->data, p[2]);
}

const UnitType kLfo = {"LFO", "LFO", "A SLOW REPEATING WAVE", kLfoParams, 3, sizeof(enaga_oscillator), osc_init, lfo_process};

}  // namespace

const UnitType *const kUnitTypes[] = {&kOsc, &kFilter, &kVca, &kEnv, &kLfo};
const int kUnitTypeCount = 5;

}  // namespace nichoir
