#pragma once

#include <math.h>
#include <stdint.h>

#define GRANA_PI 3.14159265358979f
#define GRANA_TWO_PI 6.28318530717959f

#define SINE_TABLE_BITS 12
#define SINE_TABLE_SIZE (1 << SINE_TABLE_BITS)

extern float sine_table[SINE_TABLE_SIZE + 1];

void sine_table_init(void);

static inline float clampf(float x, float lo, float hi)
{
    return x < lo ? lo : (x > hi ? hi : x);
}

/* phase in cycles, any real value */
static inline float sine_lookup(float phase)
{
    float x = (phase - floorf(phase)) * (float)SINE_TABLE_SIZE;
    int i = (int)x;
    float frac = x - (float)i;

    /* phase - floor(phase) can round up to exactly 1.0 */
    i &= SINE_TABLE_SIZE - 1;
    return sine_table[i] + frac * (sine_table[i + 1] - sine_table[i]);
}

/* phase as unsigned 32-bit fraction of a cycle: wraps for free, no floor */
#define SINE_FRAC_BITS (32 - SINE_TABLE_BITS)

static inline float sine_lookup_fixed(uint32_t phase)
{
    uint32_t i = phase >> SINE_FRAC_BITS;
    float frac = (float)(phase & ((1u << SINE_FRAC_BITS) - 1)) * (1.0f / (float)(1u << SINE_FRAC_BITS));

    return sine_table[i] + frac * (sine_table[i + 1] - sine_table[i]);
}

/* cycles per sample (may be negative) to a fixed-point increment */
static inline uint32_t phase_increment(float cycles)
{
    return (uint32_t)(int64_t)llrintf(cycles * 4294967296.0f);
}

/* xorshift32, state must be non-zero */
static inline uint32_t rng_next(uint32_t *state)
{
    uint32_t x = *state;

    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    *state = x;
    return x;
}

static inline float rng_unit(uint32_t *state)
{
    return (float)(rng_next(state) >> 8) * (1.0f / 16777216.0f);
}

static inline float rng_bipolar(uint32_t *state)
{
    return 2.0f * rng_unit(state) - 1.0f;
}

/* ADSR: linear attack, exponential decay and release */

enum adsr_stage { ADSR_IDLE, ADSR_ATTACK, ADSR_DECAY, ADSR_RELEASE };

struct adsr {
    int stage;
    float level;
};

struct adsr_coefs {
    float attack_step;
    float decay_coef;
    float sustain;
    float release_coef;
};

/* coefficient that reaches -60 dB after ms */
static inline float adsr_time_coef(float ms, float sample_rate)
{
    float samples = fmaxf(ms, 0.1f) * 0.001f * sample_rate;
    return expf(-6.9078f / samples);
}

static inline struct adsr_coefs adsr_make_coefs(float attack_ms, float decay_ms, float sustain,
                                                float release_ms, float sample_rate)
{
    struct adsr_coefs c;

    c.attack_step = 1.0f / (fmaxf(attack_ms, 0.1f) * 0.001f * sample_rate);
    c.decay_coef = adsr_time_coef(decay_ms, sample_rate);
    c.sustain = clampf(sustain, 0.0f, 1.0f);
    c.release_coef = adsr_time_coef(release_ms, sample_rate);
    return c;
}

static inline void adsr_gate_on(struct adsr *env)
{
    env->stage = ADSR_ATTACK;
}

static inline void adsr_gate_off(struct adsr *env)
{
    if (env->stage != ADSR_IDLE)
        env->stage = ADSR_RELEASE;
}

static inline float adsr_next(struct adsr *env, const struct adsr_coefs *c)
{
    switch (env->stage) {
    case ADSR_ATTACK:
        env->level += c->attack_step;
        if (env->level >= 1.0f) {
            env->level = 1.0f;
            env->stage = ADSR_DECAY;
        }
        break;
    case ADSR_DECAY:
        /* decay and sustain are one stage, so sustain can move while held */
        env->level = c->sustain + (env->level - c->sustain) * c->decay_coef;
        break;
    case ADSR_RELEASE:
        env->level *= c->release_coef;
        if (env->level < 1e-5f) {
            env->level = 0.0f;
            env->stage = ADSR_IDLE;
        }
        break;
    default:
        break;
    }
    return env->level;
}

/* State variable filter, Simper TPT form */

enum svf_mode { SVF_LOW, SVF_BAND, SVF_HIGH, SVF_NOTCH };

struct svf {
    float ic1, ic2;
};

struct svf_coefs {
    float a1, a2, a3, k;
    int mode;
};

static inline struct svf_coefs svf_make_coefs(float cutoff_hz, float resonance, int mode, float sample_rate)
{
    struct svf_coefs c;
    float fc = clampf(cutoff_hz, 20.0f, 0.49f * sample_rate);
    float g = tanf(GRANA_PI * fc / sample_rate);

    c.k = 2.0f - 1.96f * clampf(resonance, 0.0f, 1.0f);
    c.a1 = 1.0f / (1.0f + g * (g + c.k));
    c.a2 = g * c.a1;
    c.a3 = g * c.a2;
    c.mode = mode;
    return c;
}

static inline float svf_process(struct svf *s, const struct svf_coefs *c, float x)
{
    float v3 = x - s->ic2;
    float v1 = c->a1 * s->ic1 + c->a2 * v3;
    float v2 = s->ic2 + c->a2 * s->ic1 + c->a3 * v3;

    s->ic1 = 2.0f * v1 - s->ic1;
    s->ic2 = 2.0f * v2 - s->ic2;

    switch (c->mode) {
    case SVF_BAND:
        return v1;
    case SVF_HIGH:
        return x - c->k * v1 - v2;
    case SVF_NOTCH:
        return x - c->k * v1;
    default:
        return v2;
    }
}

/* Soft clipper, rational tanh approximation: smooth, odd, saturates at +-1 for |x| >= 3. */
static inline float soft_clip(float x)
{
    x = clampf(x, -3.0f, 3.0f);
    return x * (27.0f + x * x) / (27.0f + 9.0f * x * x);
}

/* LFO, advanced at control rate */

enum lfo_shape { LFO_SINE, LFO_TRIANGLE, LFO_SAW, LFO_SQUARE, LFO_RANDOM };

struct lfo {
    float phase;
    float held;
    uint32_t rng;
};

/* returns the value at the current phase in -1..1, then advances by inc cycles */
static inline float lfo_advance(struct lfo *l, int shape, float inc)
{
    float p = l->phase;
    float v;

    switch (shape) {
    case LFO_TRIANGLE:
        v = 1.0f - 4.0f * fabsf(p - 0.5f);
        break;
    case LFO_SAW:
        v = 2.0f * p - 1.0f;
        break;
    case LFO_SQUARE:
        v = p < 0.5f ? 1.0f : -1.0f;
        break;
    case LFO_RANDOM:
        v = l->held;
        break;
    default:
        v = sine_lookup(p);
        break;
    }

    l->phase += inc;
    if (l->phase >= 1.0f) {
        l->phase -= floorf(l->phase);
        l->held = rng_bipolar(&l->rng);
    }
    return v;
}
