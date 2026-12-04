#pragma once

#include <stdint.h>

/* 32 partials: 8 voices x 32 = 256 oscillators at most. */
#define SPECTRUM_PARTIALS 32
#define SPECTRUM_MAX_CHORD 8

/* What the user draws. */
struct spectrum_table {
    float amp[SPECTRUM_PARTIALS];    /* 0..1 */
    float ratio[SPECTRUM_PARTIALS];  /* frequency ratio to the played note */
    float cents[SPECTRUM_PARTIALS];  /* drawn detune on top of ratio */
};

/* Global shaping of the drawn table. */
struct spectrum_params {
    float count;         /* active partials 1..32, the fractional part fades the last one */
    float stretch;       /* -1..1 inharmonicity */
    float tilt_db;       /* dB per octave */
    float odd_even;      /* -1 removes even slots, +1 removes odd slots, slot 1 always kept */
    int   sieve;         /* keep every n-th partial */
    float shift_hz;      /* added to every partial frequency */
    float detune_cents;  /* depth of random per-partial detune */
    float beat_hz;       /* depth of random per-partial frequency offset */
    float shimmer;       /* 0..1 glints: partials flash and drift in the stereo field, the upper ones most */
    float shimmer_rate;  /* Hz, for the fundamental; upper partials glint faster */
    float damping_s;     /* upper partials decay towards the fundamental, 0 = off */
    float spread;        /* 0..1 stereo scatter of partials */
};

void spectrum_table_init_sine(struct spectrum_table *t);
void spectrum_table_init_saw(struct spectrum_table *t);
void spectrum_table_init_square(struct spectrum_table *t);
void spectrum_table_init_bell(struct spectrum_table *t);   /* inharmonic, stretched ratios */
int  spectrum_table_init_chord(struct spectrum_table *t, const float *semitones, int note_count);

/* Mouse strokes: x is the partial index (0..31, fractional allowed). */
void spectrum_table_draw_amp(struct spectrum_table *t, float x0, float a0, float x1, float a1);
void spectrum_table_draw_cents(struct spectrum_table *t, float x0, float c0, float x1, float c1);

/* "MUTATE" button: random nudge of amplitudes and cents, amount 0..1. UI thread. */
void spectrum_table_mutate(struct spectrum_table *t, float amount, uint32_t seed);

/*
 * Static shape of the table. Writes log2 of each partial's ratio and RMS-normalised gains. Returns the energy
 * (sum of gain^2) after normalisation, 0 for a silent table.
 */
float spectrum_render(const struct spectrum_table *t, const struct spectrum_params *p,
                      float *log2_ratio_out, float *gain_out);
