#pragma once

#include <stdint.h>

/*
 * Master effects, in this order (same as the prototype's bottom row):
 *   ST (stutter) -> CR (bitcrush) -> PHASER -> FLANGER -> CHR (chorus) -> DLY (delay) -> RVB (reverb) -> OUT (width)
 * Each stage is skipped entirely when its mix/chance is 0.
 */
struct fx_params {
    /* ST: tempo-synced beat repeat */
    float stutter_beats;    /* slice length in beats, 0.25 = 1/16 */
    float stutter_chance;   /* 0..1, probability that a slice repeats the previous one */
    float stutter_reverse;  /* 0..1, probability that a repeat plays backwards */

    /* CR */
    float crush_bits;       /* 1..16, fractional allowed */
    float crush_down;       /* 1..64, sample rate divider */
    float crush_mix;        /* 0..1 */

    /* PHASER: analog-style sweeping all-pass stages with resonance (after the classic pedal phasers) */
    int   phaser_stages;    /* 4, 6, 8 or 12 */
    float phaser_rate_hz;
    float phaser_depth;     /* 0..1, sweep of +-3 octaves at 1 */
    float phaser_freq;      /* centre of the sweep, Hz */
    float phaser_res;       /* 0..1 feedback */
    float phaser_mix;       /* 0..1, 1 = deepest notches */

    /* FLANGER: a short modulated bucket-brigade style delay with +- feedback */
    float flanger_ms;       /* centre delay, 0.3..12 ms */
    float flanger_rate_hz;
    float flanger_depth;    /* 0..1, sweep of +-1.5 octaves of delay at 1 */
    float flanger_feedback; /* -0.95..0.95 */
    float flanger_mix;      /* 0..1 */

    /* CHR */
    float chorus_mix;       /* 0..1, the one knob: deeper and wetter */
    float chorus_rate_hz;

    /* DLY: ping-pong */
    float delay_beats;      /* 0.75 = 3/16 */
    float delay_feedback;   /* 0..0.95 */
    float delay_tone;       /* 0 dark .. 1 bright */
    float delay_mix;

    /* RVB: 8-line feedback delay network */
    float reverb_size;      /* 0..1, decay from 0.3 s to ~40 s */
    float reverb_damp;      /* 0..1 */
    float reverb_mix;

    /* OUT */
    float width;            /* 0 mono, 1 as is, 2 extra wide */
};

#define FX_REVERB_LINES 8
#define FX_REVERB_DIFFUSERS 4

struct fx {
    float sample_rate;
    float *pool;
    uint32_t rng;

    /* stutter */
    float *st_buf[2];
    int st_mask;
    int64_t st_write, st_slice, st_start;
    int st_len, st_pos, st_active, st_reverse;
    float st_mix;

    /* crush */
    float cr_phase, cr_hold[2];

    /* phaser */
    float ph_z[2][12], ph_fb[2], ph_a[2], ph_step[2], ph_phase;
    int ph_count;           /* samples left until the next coefficient */
    int ph_on;

    /* flanger */
    float *fl_buf[2];
    int fl_mask, fl_write, fl_on;
    float fl_phase, fl_time, fl_lp[2], fl_fb[2];

    /* chorus */
    float *ch_buf[2];
    int ch_mask, ch_write;
    float ch_phase;

    /* delay */
    float *dl_buf[2];
    int dl_mask, dl_write;
    float dl_time, dl_lp[2];

    /* reverb */
    float *rv_line[FX_REVERB_LINES];
    int rv_mask[FX_REVERB_LINES];
    float rv_base[FX_REVERB_LINES];   /* longest length in samples */
    float rv_lp[FX_REVERB_LINES];
    float rv_mod_phase[FX_REVERB_LINES];
    float *rv_ap[FX_REVERB_DIFFUSERS];
    int rv_ap_mask[FX_REVERB_DIFFUSERS], rv_ap_len[FX_REVERB_DIFFUSERS];
    uint32_t rv_write;
    float rv_scale;
};

void fx_params_default(struct fx_params *p);
int  fx_init(struct fx *f, float sample_rate);
void fx_free(struct fx *f);

/* beat: musical position (in quarter notes) of the first sample, used to place stutter slices */
void fx_process(struct fx *f, const struct fx_params *p, double bpm, double beat,
                float *left, float *right, int n);
