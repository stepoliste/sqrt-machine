#include "spectrum.h"
#include "grana_util.h"

#include <stdlib.h>

#define SPECTRUM_OUTPUT_RMS 0.25f

static void spectrum_table_clear(struct spectrum_table *t)
{
    for (int k = 0; k < SPECTRUM_PARTIALS; k++) {
        t->amp[k] = 0.0f;
        t->ratio[k] = (float)(k + 1);
        t->cents[k] = 0.0f;
    }
}

void spectrum_table_init_sine(struct spectrum_table *t)
{
    spectrum_table_clear(t);
    t->amp[0] = 1.0f;
}

void spectrum_table_init_saw(struct spectrum_table *t)
{
    spectrum_table_clear(t);
    for (int k = 0; k < SPECTRUM_PARTIALS; k++)
        t->amp[k] = 1.0f / (float)(k + 1);
}

void spectrum_table_init_square(struct spectrum_table *t)
{
    spectrum_table_clear(t);
    for (int k = 0; k < SPECTRUM_PARTIALS; k += 2)
        t->amp[k] = 1.0f / (float)(k + 1);
}

void spectrum_table_init_bell(struct spectrum_table *t)
{
    spectrum_table_clear(t);
    for (int k = 0; k < SPECTRUM_PARTIALS; k++) {
        t->ratio[k] = powf((float)(k + 1), 1.35f);
        t->amp[k] = (k % 3 == 1) ? 0.0f : 1.0f / powf((float)(k + 1), 0.8f);
    }
}

struct chord_partial {
    float ratio;
    float amp;
};

static int chord_partial_compare(const void *a, const void *b)
{
    float ra = ((const struct chord_partial *)a)->ratio;
    float rb = ((const struct chord_partial *)b)->ratio;

    return (ra > rb) - (ra < rb);
}

/* Harmonic series of every chord tone, merged and sorted, lowest SPECTRUM_PARTIALS kept. */
int spectrum_table_init_chord(struct spectrum_table *t, const float *semitones, int note_count)
{
    struct chord_partial all[SPECTRUM_MAX_CHORD * SPECTRUM_PARTIALS];
    int total = 0;
    int unique = 0;

    if (note_count < 1 || note_count > SPECTRUM_MAX_CHORD)
        return -1;

    for (int n = 0; n < note_count; n++) {
        float base = exp2f(semitones[n] / 12.0f);

        for (int h = 1; h <= SPECTRUM_PARTIALS; h++) {
            all[total].ratio = base * (float)h;
            all[total].amp = 1.0f / (float)h;
            total++;
        }
    }
    qsort(all, (size_t)total, sizeof all[0], chord_partial_compare);

    /* coinciding partials (octaves, fifths) would beat against each other */
    for (int i = 0; i < total; i++) {
        if (unique > 0 && fabsf(all[i].ratio / all[unique - 1].ratio - 1.0f) < 1e-4f) {
            all[unique - 1].amp += all[i].amp;
            continue;
        }
        all[unique++] = all[i];
    }

    for (int k = 0; k < SPECTRUM_PARTIALS; k++) {
        t->ratio[k] = all[k].ratio;
        t->amp[k] = all[k].amp;
        t->cents[k] = 0.0f;
    }
    return 0;
}

static void spectrum_draw_line(float *values, float x0, float v0, float x1, float v1, float lo, float hi)
{
    int k_begin, k_end;
    float span;

    if (x0 > x1) {
        float tx = x0, tv = v0;
        x0 = x1; v0 = v1;
        x1 = tx; v1 = tv;
    }

    k_begin = (int)ceilf(x0);
    k_end = (int)floorf(x1);

    /* a click, or a short stroke between two partials: touch the nearest one */
    if (k_begin > k_end) {
        int k = (int)lroundf(0.5f * (x0 + x1));

        if (k >= 0 && k < SPECTRUM_PARTIALS)
            values[k] = clampf(0.5f * (v0 + v1), lo, hi);
        return;
    }

    if (k_begin < 0)
        k_begin = 0;
    if (k_end > SPECTRUM_PARTIALS - 1)
        k_end = SPECTRUM_PARTIALS - 1;

    span = x1 - x0;
    for (int k = k_begin; k <= k_end; k++) {
        float t = span > 0.0f ? ((float)k - x0) / span : 0.0f;
        values[k] = clampf(v0 + t * (v1 - v0), lo, hi);
    }
}

void spectrum_table_draw_amp(struct spectrum_table *t, float x0, float a0, float x1, float a1)
{
    spectrum_draw_line(t->amp, x0, a0, x1, a1, 0.0f, 1.0f);
}

void spectrum_table_draw_cents(struct spectrum_table *t, float x0, float c0, float x1, float c1)
{
    spectrum_draw_line(t->cents, x0, c0, x1, c1, -1200.0f, 1200.0f);
}

void spectrum_table_mutate(struct spectrum_table *t, float amount, uint32_t seed)
{
    uint32_t rng = seed ? seed : 0x1234567u;
    float a = clampf(amount, 0.0f, 1.0f);

    for (int k = 0; k < SPECTRUM_PARTIALS; k++) {
        /* silent partials sometimes wake up, loud ones sometimes drop out */
        if (t->amp[k] < 0.01f && rng_unit(&rng) < 0.15f * a)
            t->amp[k] = 0.3f * rng_unit(&rng);
        else
            t->amp[k] = clampf(t->amp[k] * (1.0f + a * rng_bipolar(&rng)), 0.0f, 1.0f);
        t->cents[k] = clampf(t->cents[k] + 30.0f * a * rng_bipolar(&rng), -1200.0f, 1200.0f);
    }
}

float spectrum_render(const struct spectrum_table *t, const struct spectrum_params *p,
                      float *log2_ratio_out, float *gain_out)
{
    float stretch_exp = 1.0f + 0.25f * clampf(p->stretch, -1.0f, 1.0f);
    float tilt_exp = p->tilt_db / 6.0206f;   /* r^(dB/6.02) = +dB per doubling */
    float odd_cut = clampf(p->odd_even, 0.0f, 1.0f);
    float even_cut = clampf(-p->odd_even, 0.0f, 1.0f);
    int sieve = p->sieve < 1 ? 1 : p->sieve;
    float energy = 0.0f;
    float norm;

    for (int k = 0; k < SPECTRUM_PARTIALS; k++) {
        int slot = k + 1;
        /* log2(ratio * 2^(cents/1200)) ^ stretch, all in the log domain: no pow */
        float lr = (log2f(fmaxf(t->ratio[k], 1e-3f)) + t->cents[k] / 1200.0f) * stretch_exp;
        float gain = t->amp[k];

        if (gain > 0.0f && tilt_exp != 0.0f)
            gain *= exp2f(lr * tilt_exp);
        if (slot > 1)
            gain *= (slot & 1) ? 1.0f - odd_cut : 1.0f - even_cut;
        if ((slot - 1) % sieve != 0)
            gain = 0.0f;
        gain *= clampf(p->count - (float)k, 0.0f, 1.0f);

        log2_ratio_out[k] = lr;
        gain_out[k] = gain;
        energy += gain * gain;
    }

    if (energy < 1e-12f)
        return 0.0f;

    /* sum of sines has RMS sqrt(sum a^2 / 2) */
    norm = SPECTRUM_OUTPUT_RMS / sqrtf(0.5f * energy);
    for (int k = 0; k < SPECTRUM_PARTIALS; k++)
        gain_out[k] *= norm;
    return energy * norm * norm;
}
