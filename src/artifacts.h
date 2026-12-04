#pragma once

#include "fft.h"

#include <stdint.h>

#define ARTIFACTS_MIN_ORDER 8
#define ARTIFACTS_MAX_ORDER 12
#define ARTIFACTS_MAX_SIZE (1 << ARTIFACTS_MAX_ORDER)
#define ARTIFACTS_MAX_BINS (ARTIFACTS_MAX_SIZE / 2 + 1)

/* STFT processor on the stereo sum. Every control is a deliberate spectral artifact. */
struct artifacts_params {
    float amount;      /* 0..1, wet mix in the spectral domain */
    float hold_beats;  /* spectral sample & hold period in beats (0.25 = 1/16), 0 = off */
    int   freeze;      /* hold the current spectrum forever */
    float octave;      /* -4..4, bin-remapping pitch shift */
    float smooth;      /* 0..1, magnitude smear across frames */
    float crush;       /* 0..1, bin decimation (frequency resolution crusher) */
    float scramble;    /* 0..1, phase randomisation */
    float lossy;       /* 0..1, spectral gate relative to the frame peak (codec sound) */
    int   order;       /* FFT size 2^order, 8..12; smaller = smeared and grainy */
};

struct artifacts_channel {
    float *in_fifo, *out_fifo, *accum, *re, *im;
    float *prev_phase, *held_mag, *held_freq, *acc_phase, *smooth_mag, *shift_phase;
    float *mag, *freq, *out_mag, *out_phase;
    uint32_t rng;
};

struct artifacts {
    struct artifacts_channel channel[2];
    struct fft fft;
    float *window;
    float *pool;        /* one allocation backs every array above */
    float sample_rate;
    int order, size, hop, rover;
    double hold_counter;
    int has_held;
};

int  artifacts_init(struct artifacts *a, float sample_rate);
void artifacts_free(struct artifacts *a);
void artifacts_process(struct artifacts *a, const struct artifacts_params *p, double bpm,
                       float *left, float *right, int n);
int  artifacts_latency(const struct artifacts *a);
