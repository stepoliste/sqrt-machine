#pragma once

#include "fft.h"

#include <stdint.h>

#define ARTIFACTS_MIN_ORDER 8
#define ARTIFACTS_MAX_ORDER 12
#define ARTIFACTS_MAX_SIZE (1 << ARTIFACTS_MAX_ORDER)
#define ARTIFACTS_MAX_BINS (ARTIFACTS_MAX_SIZE / 2 + 1)
/* frame history for ECHO and REWIND: 1024 frames at FFT 1024 (about 5.4 s at 48 kHz), fewer at bigger sizes */
#define ARTIFACTS_RING_FLOATS (1024 * 513)
#define ARTIFACTS_SHUFFLE_BANDS 20

/* What the spectral processor does to the spectrum, before CRUSH, LOSSY and OCTAVE. */
enum artifacts_mode {
    ARTIFACTS_HOLD,     /* spectral sample & hold at RATE (the original mode) */
    ARTIFACTS_BLOOM,    /* every bin keeps ringing after its peak: notes bloom into a frozen wash */
    ARTIFACTS_SHUFFLE,  /* neighbouring frequency bands trade places, a new deal at every RATE step */
    ARTIFACTS_ECHO,     /* each bin echoes on its own delay (up to RATE), with feedback: spectral delay */
    ARTIFACTS_REWIND,   /* records RATE worth of spectrum and plays it backwards */
    ARTIFACTS_WHISPER,  /* random phases: the spectrum turns into breath */
    ARTIFACTS_ROBOT,    /* phases locked every frame: a metallic monotone buzz */
    ARTIFACTS_MODE_COUNT
};

/* STFT processor on the stereo sum. Every control is a deliberate spectral artifact. */
struct artifacts_params {
    int   mode;        /* enum artifacts_mode */
    float amount;      /* 0..1, wet mix in the spectral domain */
    float hold_beats;  /* the mode's clock in beats (0.25 = 1/16); 0 = off in HOLD, one beat in the other modes */
    int   freeze;      /* hold the current input spectrum forever (every mode keeps working on it) */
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
    float *mode_mag, *mode_freq, *mode_phase;   /* per-mode state: bloom levels, synthesis phases */
    float *ring_mag, *ring_freq;                /* frame history (ECHO, REWIND) */
    float bloom_energy;                         /* BLOOM: the loudest recent input frame, decaying */
    uint32_t rng;
};

struct artifacts {
    struct artifacts_channel channel[2];
    struct fft fft;
    float *window;
    float *pool;        /* one allocation backs every array above */
    float *echo_delay;  /* ECHO: delay of each bin, 0..1 of the longest */
    float sample_rate;
    int order, size, hop, rover;
    double hold_counter;
    int has_held;

    /* mode state, shared by both channels */
    int mode;
    double clock_counter;    /* hops since the last tick of the mode's clock */
    int tick;                /* the clock ticked on this frame */
    int ring_frames;         /* frames the ring holds at the current size */
    int ring_pos;            /* frame written next */
    int ring_filled;         /* frames written since the last reset */
    int rewind_length;       /* frames per REWIND window */
    int rewind_pos;          /* frame inside the current window */
    int rewind_ready;        /* a full window was recorded */
    int shuffle_map[ARTIFACTS_SHUFFLE_BANDS];   /* band each band takes its content from */
    int band_start[ARTIFACTS_SHUFFLE_BANDS + 1];
    uint32_t rng;
};

int  artifacts_init(struct artifacts *a, float sample_rate);
void artifacts_free(struct artifacts *a);
void artifacts_process(struct artifacts *a, const struct artifacts_params *p, double bpm,
                       float *left, float *right, int n);
int  artifacts_latency(const struct artifacts *a);
