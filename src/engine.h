#pragma once

#include "artifacts.h"
#include "fx.h"
#include "granular.h"
#include "spectrum.h"

#include <stdint.h>

/*
 * CPU budget: 8 voices x 32 partials = 256 sine oscillators at most, plus
 * 8 x 16 grains. Partials with zero gain, voices that are idle and effects
 * whose mix is 0 cost nothing.
 */
#define ENGINE_VOICES 8
#define ENGINE_CONTROL_BLOCK 32
#define ENGINE_SAMPLE_MAX (1 << 20)

enum engine_filter_type {
    ENGINE_FILTER_LOW,      /* 12 dB/oct */
    ENGINE_FILTER_LOW24,    /* 24 dB/oct, two cascaded stages */
    ENGINE_FILTER_BAND,
    ENGINE_FILTER_HIGH,
    ENGINE_FILTER_NOTCH,
    ENGINE_FILTER_COUNT
};

/* Grouped like the prototype's panels. Everything here is meant for the APVTS. */
struct engine_params {
    /* SPECTRUM + COLOUR */
    struct spectrum_params spectrum;
    float spectrum_level;
    float sub_level;        /* 0..1, sine under the note; follows STRETCH and SHIFT like a partial would */
    int   sub_octave;       /* 1 or 2 octaves down */

    /* GRN */
    struct granular_params granular;

    /* FILTER */
    int   filter_type;
    float cutoff_hz;
    float resonance;        /* 0..1 */
    float filter_env_oct;   /* filter envelope depth in octaves */
    float key_track;        /* 0..1 */
    float drive;            /* 0..1, soft saturation before the filter */

    /* PITCH */
    float coarse_semi;
    float fine_cents;
    float glide_ms;
    float bend_range_semi;

    /* AMP ENV, FILTER ENV */
    float amp_attack_ms, amp_decay_ms, amp_sustain, amp_release_ms;
    float velocity_amount;  /* 0..1 */
    float filter_attack_ms, filter_decay_ms, filter_sustain, filter_release_ms;

    /* LFO */
    int   lfo_shape;
    float lfo_rate_hz;
    float lfo_sync_beats;   /* > 0 overrides rate: one cycle every n beats */
    float lfo_to_cutoff_oct;
    float lfo_to_position;
    float lfo_to_pitch_semi;
    float lfo_to_stretch;
    float lfo_to_artifacts;

    /* FFT // ARTIFACTS */
    struct artifacts_params artifacts;

    /* ST, CR, CHR, DLY, RVB, OUT */
    struct fx_params fx;
    float volume_db;
};


struct engine;

void engine_params_default(struct engine_params *p);
struct engine *engine_create(float sample_rate);
void engine_destroy(struct engine *e);

/* audio thread */
void engine_set_params(struct engine *e, const struct engine_params *p);
void engine_set_transport(struct engine *e, double bpm, double ppq_position, int playing);
void engine_set_tempo(struct engine *e, double bpm);   /* tempo only, no song position */
void engine_note_on(struct engine *e, int note, float velocity);
void engine_note_off(struct engine *e, int note);
void engine_all_notes_off(struct engine *e);
void engine_pitch_bend(struct engine *e, float bend);   /* -1..1 */
void engine_process(struct engine *e, float *left, float *right, int n);
int  engine_latency(const struct engine *e);

/* message thread */
void    engine_publish_table(struct engine *e, const struct spectrum_table *t);   /* the drawn partials */
int64_t engine_publish_sample(struct engine *e, const float *mono, int64_t length, float sample_rate, int root_note);
void    engine_read_partials(struct engine *e, float *gain_out);   /* SPECTRUM_PARTIALS values, what plays now */

