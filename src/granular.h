#pragma once

#include <stdint.h>

#define GRANULAR_MAX_GRAINS 16   /* was 32: 8 voices x 16 = 128 grains max */
#define GRANULAR_LIVE_BITS 17
#define GRANULAR_LIVE_SIZE (1 << GRANULAR_LIVE_BITS)

enum granular_source { GRANULAR_SOURCE_LIVE, GRANULAR_SOURCE_SAMPLE };

struct granular_params {
    float level;
    int   source;        /* live = the voice's own additive output, sample = loaded file */
    int   freeze;        /* live source: stop recording */
    float position;      /* 0..1, live: how far back (up to 2 s), sample: where in the file */
    float scan;          /* head speed, 1 = real time; moves the sample head or the frozen live buffer */
    float size_ms;
    float density;       /* grains per second */
    float spray;         /* 0..1, random start offset up to +-250 ms */
    float jitter;        /* 0..1, random spawn timing */
    float reverse;       /* probability */
    float octave_jump;   /* probability of +-12 semitones */
    float pitch_semi;
    float pitch_random;  /* semitones */
    float width;         /* 0..1 stereo scatter */
};

struct grain {
    int active;
    int length;
    int age;
    int offset;              /* first sample inside the current block (spawned mid-block) */
    uint32_t window_phase;   /* Hann window read from the sine table, no division per sample */
    uint32_t window_inc;
    double pos;
    float rate;
    float gain_l, gain_r;
};

/* read-only view of the loaded sample, owned by the engine */
struct granular_sample {
    const float *data;
    int64_t length;
    float rate_ratio;    /* file sample rate / engine sample rate */
    float pitch_ratio;   /* played note relative to the sample root */
};

struct granular_voice {
    struct grain grains[GRANULAR_MAX_GRAINS];
    float *live;         /* GRANULAR_LIVE_SIZE samples, allocated by the engine */
    int64_t write_pos;   /* absolute, never wraps */
    int64_t filled;      /* samples recorded since note on */
    double head;         /* sample source: absolute position in the file */
    double live_delay;   /* live source: head distance behind write_pos */
    float countdown;
    int last_source;
    uint32_t rng;
};

void granular_voice_note_on(struct granular_voice *g, uint32_t seed);
void granular_voice_kill_grains(struct granular_voice *g);
void granular_voice_capture(struct granular_voice *g, const float *mono, int n, int freeze);
void granular_voice_render(struct granular_voice *g, const struct granular_params *p,
                           const struct granular_sample *sample, float sample_rate,
                           float *out_l, float *out_r, int n);
