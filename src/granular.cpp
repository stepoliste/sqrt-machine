#include "granular.h"
#include "grana_util.h"

#include <assert.h>
#include <string.h>

#define GRANULAR_LIVE_MASK (GRANULAR_LIVE_SIZE - 1)
#define GRANULAR_LIVE_SPAN_S 2.0
#define GRANULAR_SPRAY_S 0.25f
#define GRANULAR_MARGIN 4.0
#define GRANULAR_MIN_LENGTH 16

void granular_voice_note_on(struct granular_voice *g, uint32_t seed)
{
    assert(seed != 0);

    /* grains still playing are kept, they fade out on their own */
    g->rng = seed;
    g->filled = 0;
    g->head = 0.0;
    g->live_delay = 0.0;
    g->countdown = 0.0f;
}

void granular_voice_kill_grains(struct granular_voice *g)
{
    for (int i = 0; i < GRANULAR_MAX_GRAINS; i++)
        g->grains[i].active = 0;
}

void granular_voice_capture(struct granular_voice *g, const float *mono, int n, int freeze)
{
    if (freeze)
        return;

    for (int i = 0; i < n; i++) {
        g->live[g->write_pos & GRANULAR_LIVE_MASK] = mono[i];
        g->write_pos++;
    }
    g->filled += n;
    if (g->filled > GRANULAR_LIVE_SIZE)
        g->filled = GRANULAR_LIVE_SIZE;
}

static float granular_read_sample(const struct granular_sample *s, double pos)
{
    double fl = floor(pos);
    int64_t i = (int64_t)fl % s->length;
    int64_t j;
    float frac = (float)(pos - fl);

    if (i < 0)
        i += s->length;
    j = i + 1 == s->length ? 0 : i + 1;
    return s->data[i] + frac * (s->data[j] - s->data[i]);
}

static double granular_live_span(float sample_rate)
{
    return fmin(GRANULAR_LIVE_SPAN_S * (double)sample_rate, (double)GRANULAR_LIVE_SIZE - 1.0);
}

/*
 * Live source: the grain's delay d behind the write head must keep the whole
 * read inside recorded audio while the write head keeps moving (advance = 1)
 * or stands still (frozen, advance = 0). Returns 0 if no delay fits.
 */
static int granular_live_start(const struct granular_voice *g, double wanted_delay, float speed,
                               int reverse, int length, int frozen, double *start)
{
    double valid = (double)g->filled;
    double advance = frozen ? 0.0 : 1.0;
    double travel = (double)length;
    double rel = ((double)speed - advance) * travel;
    double d_min, d_max;

    if (!reverse) {
        d_min = fmax(0.0, rel) + GRANULAR_MARGIN;
        d_max = valid - GRANULAR_MARGIN + fmin(0.0, rel);
    } else {
        d_min = GRANULAR_MARGIN;
        d_max = valid - ((double)speed + advance) * travel - GRANULAR_MARGIN;
    }
    if (d_max < d_min)
        return 0;

    *start = (double)g->write_pos - fmin(fmax(wanted_delay, d_min), d_max);
    return 1;
}

static void granular_spawn(struct granular_voice *g, const struct granular_params *p,
                           const struct granular_sample *sample, float sample_rate,
                           double head, double live_delay, int offset)
{
    struct grain *gr = NULL;
    int length, reverse;
    float semi, speed, spray, overlap, norm, angle;
    double start;

    for (int i = 0; i < GRANULAR_MAX_GRAINS; i++) {
        if (!g->grains[i].active) {
            gr = &g->grains[i];
            break;
        }
    }
    if (!gr)
        return;

    length = (int)(p->size_ms * 0.001f * sample_rate);
    if (length < GRANULAR_MIN_LENGTH)
        length = GRANULAR_MIN_LENGTH;

    semi = p->pitch_semi + p->pitch_random * rng_bipolar(&g->rng);
    if (rng_unit(&g->rng) < p->octave_jump)
        semi += rng_unit(&g->rng) < 0.5f ? 12.0f : -12.0f;
    speed = exp2f(semi / 12.0f);
    reverse = rng_unit(&g->rng) < p->reverse;
    spray = p->spray * GRANULAR_SPRAY_S * sample_rate * rng_bipolar(&g->rng);

    if (p->source == GRANULAR_SOURCE_SAMPLE) {
        speed *= sample->rate_ratio * sample->pitch_ratio;
        start = head + (double)p->position * (double)sample->length + (double)spray;
    } else {
        double delay = live_delay + (double)p->position * granular_live_span(sample_rate) - (double)spray;

        if (!granular_live_start(g, delay, speed, reverse, length, p->freeze, &start))
            return;
    }

    /* keep loudness steady as grains overlap */
    overlap = p->density * (float)length / sample_rate;
    norm = 1.0f / sqrtf(fmaxf(1.0f, overlap));
    angle = (clampf(p->width, 0.0f, 1.0f) * rng_bipolar(&g->rng) + 1.0f) * 0.125f;

    gr->active = 1;
    gr->length = length;
    gr->age = 0;
    gr->offset = offset;
    gr->window_phase = 0;
    gr->window_inc = (uint32_t)(4294967296.0 / (double)length);
    gr->pos = start;
    gr->rate = reverse ? -speed : speed;
    gr->gain_l = norm * sine_lookup(angle + 0.25f);
    gr->gain_r = norm * sine_lookup(angle);
}

/* one grain over its part of the block: tight loop, state in registers */
static void granular_render_grain(struct grain *gr, const float *live, const struct granular_sample *sample,
                                  int sample_mode, float *out_l, float *out_r, int n)
{
    int i0 = gr->offset;
    int count = n - i0 < gr->length - gr->age ? n - i0 : gr->length - gr->age;
    uint32_t wp = gr->window_phase, wi = gr->window_inc;
    double pos = gr->pos, rate = (double)gr->rate;
    float gain_l = gr->gain_l, gain_r = gr->gain_r;

    if (sample_mode) {
        for (int i = i0; i < i0 + count; i++) {
            float w = 0.5f - 0.5f * sine_lookup_fixed(wp + 0x40000000u);
            float s = w * granular_read_sample(sample, pos);

            out_l[i] += s * gain_l;
            out_r[i] += s * gain_r;
            wp += wi;
            pos += rate;
        }
    } else {
        for (int i = i0; i < i0 + count; i++) {
            /* live positions are always positive: truncation is floor */
            int64_t k = (int64_t)pos;
            float frac = (float)(pos - (double)k);
            float a = live[k & GRANULAR_LIVE_MASK], b = live[(k + 1) & GRANULAR_LIVE_MASK];
            float w = 0.5f - 0.5f * sine_lookup_fixed(wp + 0x40000000u);
            float s = w * (a + frac * (b - a));

            out_l[i] += s * gain_l;
            out_r[i] += s * gain_r;
            wp += wi;
            pos += rate;
        }
    }

    gr->window_phase = wp;
    gr->pos = pos;
    gr->offset = 0;
    gr->age += count;
    if (gr->age >= gr->length)
        gr->active = 0;
}

void granular_voice_render(struct granular_voice *g, const struct granular_params *p,
                           const struct granular_sample *sample, float sample_rate,
                           float *out_l, float *out_r, int n)
{
    int sample_mode = p->source == GRANULAR_SOURCE_SAMPLE;
    float interval = sample_rate / fmaxf(p->density, 0.1f);
    double span = granular_live_span(sample_rate);
    double head = g->head, live_delay = g->live_delay;

    if (p->source != g->last_source) {
        granular_voice_kill_grains(g);
        g->last_source = p->source;
    }
    if (sample_mode && (!sample->data || sample->length < 2))
        return;

    /* 1: schedule this block's grains, with the read head where it is at each spawn */
    for (int i = 0; i < n; i++) {
        g->countdown -= 1.0f;
        while (g->countdown <= 0.0f) {
            granular_spawn(g, p, sample, sample_rate, head, live_delay, i);
            g->countdown += fmaxf(1.0f, interval * (1.0f + p->jitter * rng_bipolar(&g->rng)));
        }

        if (sample_mode) {
            head += (double)(p->scan * sample->rate_ratio);
        } else if (p->freeze) {
            /* head moves forward through the frozen buffer, i.e. its delay shrinks */
            live_delay -= (double)p->scan;
            if (live_delay < 0.0)
                live_delay += span;
            else if (live_delay >= span)
                live_delay -= span;
        } else {
            live_delay = 0.0;
        }
    }
    g->head = head;
    g->live_delay = live_delay;

    /* 2: render grain by grain */
    for (int k = 0; k < GRANULAR_MAX_GRAINS; k++) {
        if (g->grains[k].active)
            granular_render_grain(&g->grains[k], g->live, sample, sample_mode, out_l, out_r, n);
    }
}
