#include "artifacts.h"
#include "grana_util.h"

#include <assert.h>
#include <stdlib.h>
#include <string.h>

#define ARTIFACTS_FIFO_ARRAYS 5
#define ARTIFACTS_BIN_ARRAYS 10
#define ARTIFACTS_DEFAULT_ORDER 10

static float wrap_phase(float x)
{
    return x - GRANA_TWO_PI * floorf((x + GRANA_PI) * (1.0f / GRANA_TWO_PI));
}

/* atan2 with a minimax polynomial, max error about 1e-5 rad: several times cheaper than atan2f */
static inline float fast_atan2(float y, float x)
{
    float ax = fabsf(x), ay = fabsf(y);
    float mx = fmaxf(ax, ay), mn = fminf(ax, ay);
    float a, s, r;

    if (mx == 0.0f)
        return 0.0f;
    a = mn / mx;
    s = a * a;
    r = ((((-0.0117212f * s + 0.05265332f) * s - 0.11643287f) * s + 0.19354346f) * s - 0.33262347f) * s + 0.99997726f;
    r *= a;
    if (ay > ax)
        r = 1.57079637f - r;
    if (x < 0.0f)
        r = GRANA_PI - r;
    return y < 0.0f ? -r : r;
}

/* cos and sin of an angle in radians, from the shared sine table */
static inline void fast_cos_sin(float angle, float *c, float *s)
{
    float cycles = angle * (1.0f / GRANA_TWO_PI);

    *s = sine_lookup(cycles);
    *c = sine_lookup(cycles + 0.25f);
}

static void artifacts_reset(struct artifacts *a, int order)
{
    size_t total = 2 * (ARTIFACTS_FIFO_ARRAYS * ARTIFACTS_MAX_SIZE + ARTIFACTS_BIN_ARRAYS * ARTIFACTS_MAX_BINS)
                 + ARTIFACTS_MAX_SIZE;

    memset(a->pool, 0, total * sizeof(float));
    a->order = order;
    a->size = 1 << order;
    a->hop = a->size / 4;
    a->rover = a->size - a->hop;
    a->hold_counter = 0.0;
    a->has_held = 0;

    for (int k = 0; k < a->size; k++)
        a->window[k] = 0.5f - 0.5f * cosf(GRANA_TWO_PI * (float)k / (float)a->size);
}

int artifacts_init(struct artifacts *a, float sample_rate)
{
    size_t n = ARTIFACTS_MAX_SIZE;
    size_t b = ARTIFACTS_MAX_BINS;
    size_t total = 2 * (ARTIFACTS_FIFO_ARRAYS * n + ARTIFACTS_BIN_ARRAYS * b) + n;
    float *p;

    memset(a, 0, sizeof *a);
    a->pool = (float *)calloc(total, sizeof(float));
    if (!a->pool)
        goto fail;
    if (fft_init(&a->fft, ARTIFACTS_MAX_ORDER) != 0)
        goto fail;

    p = a->pool;
    for (int c = 0; c < 2; c++) {
        struct artifacts_channel *ch = &a->channel[c];

        ch->in_fifo = p;     p += n;
        ch->out_fifo = p;    p += n;
        ch->accum = p;       p += n;
        ch->re = p;          p += n;
        ch->im = p;          p += n;
        ch->prev_phase = p;  p += b;
        ch->held_mag = p;    p += b;
        ch->held_freq = p;   p += b;
        ch->acc_phase = p;   p += b;
        ch->smooth_mag = p;  p += b;
        ch->shift_phase = p; p += b;
        ch->mag = p;         p += b;
        ch->freq = p;        p += b;
        ch->out_mag = p;     p += b;
        ch->out_phase = p;   p += b;
        ch->rng = c == 0 ? 0x9e3779b9u : 0x7f4a7c15u;
    }
    a->window = p;
    p += n;
    assert(p == a->pool + total);

    a->sample_rate = sample_rate;
    artifacts_reset(a, ARTIFACTS_DEFAULT_ORDER);
    return 0;

fail:
    artifacts_free(a);
    return -1;
}

void artifacts_free(struct artifacts *a)
{
    free(a->pool);
    a->pool = NULL;
    fft_free(&a->fft);
}

/* a frame closes when its last sample arrives and its first hop leaves one hop later */
int artifacts_latency(const struct artifacts *a)
{
    return a->size;
}

/* Decides, once per frame for both channels, whether the held spectrum is refreshed. */
static int artifacts_should_capture(struct artifacts *a, const struct artifacts_params *p, double bpm)
{
    int holding = p->freeze || p->hold_beats > 0.0f;
    double period;

    if (!holding || !a->has_held) {
        a->has_held = holding;
        a->hold_counter = 0.0;
        return 1;
    }
    if (p->freeze)
        return 0;

    period = (double)p->hold_beats * 60.0 / fmax(bpm, 20.0) * (double)a->sample_rate;
    a->hold_counter += (double)a->hop;
    if (a->hold_counter < period)
        return 0;
    a->hold_counter = fmod(a->hold_counter, period);
    return 1;
}

/* Fills mag, freq and out_phase: analysis, hold and smoothing. Returns the frame peak. */
static float artifacts_analyse(struct artifacts *a, struct artifacts_channel *ch,
                               const struct artifacts_params *p, int capture)
{
    int bins = a->size / 2 + 1;
    float bin_advance = GRANA_TWO_PI * (float)a->hop / (float)a->size;
    float s = 0.995f * clampf(p->smooth, 0.0f, 1.0f);
    float peak = 0.0f;

    for (int k = 0; k < bins; k++) {
        float mag = sqrtf(ch->re[k] * ch->re[k] + ch->im[k] * ch->im[k]);
        float phase = fast_atan2(ch->im[k], ch->re[k]);
        float expected = bin_advance * (float)k;
        float freq = expected + wrap_phase(phase - ch->prev_phase[k] - expected);

        ch->prev_phase[k] = phase;

        if (capture) {
            ch->held_mag[k] = mag;
            ch->held_freq[k] = freq;
            ch->acc_phase[k] = phase;
        } else {
            mag = ch->held_mag[k];
            freq = ch->held_freq[k];
            ch->acc_phase[k] = wrap_phase(ch->acc_phase[k] + freq);
        }

        ch->smooth_mag[k] = s * ch->smooth_mag[k] + (1.0f - s) * mag;
        ch->mag[k] = ch->smooth_mag[k];
        ch->freq[k] = freq;
        ch->out_phase[k] = ch->acc_phase[k];
        if (ch->mag[k] > peak)
            peak = ch->mag[k];
    }
    return peak;
}

static void artifacts_mangle(struct artifacts *a, struct artifacts_channel *ch,
                             const struct artifacts_params *p, float peak)
{
    int bins = a->size / 2 + 1;
    int step = 1 + (int)(p->crush * p->crush * 31.0f);

    /* crush: groups of bins share the magnitude of their first bin */
    if (step > 1) {
        for (int k = 0; k < bins; k++)
            ch->mag[k] = ch->mag[k - k % step];
    }

    if (p->lossy > 0.0f) {
        float threshold = peak * powf(10.0f, (-80.0f + 74.0f * clampf(p->lossy, 0.0f, 1.0f)) / 20.0f);

        for (int k = 0; k < bins; k++) {
            if (ch->mag[k] < threshold)
                ch->mag[k] = 0.0f;
        }
    }

    if (fabsf(p->octave) < 0.001f) {
        memcpy(ch->out_mag, ch->mag, (size_t)bins * sizeof(float));
        return;
    }

    /* octave: move bins, scale their true frequency, keep a phase per target bin */
    {
        float ratio = exp2f(clampf(p->octave, -4.0f, 4.0f));

        memset(ch->out_mag, 0, (size_t)bins * sizeof(float));
        for (int k = 0; k < bins; k++) {
            int j = (int)lroundf((float)k * ratio);

            if (j >= bins)
                break;
            if (ch->out_mag[j] == 0.0f) {
                ch->shift_phase[j] = wrap_phase(ch->shift_phase[j] + ch->freq[k] * ratio);
                ch->out_phase[j] = ch->shift_phase[j];
            }
            ch->out_mag[j] += ch->mag[k];
        }
    }
}

static void artifacts_frame(struct artifacts *a, struct artifacts_channel *ch,
                            const struct artifacts_params *p, int capture)
{
    int n = a->size, hop = a->hop, bins = n / 2 + 1;
    float wet = clampf(p->amount, 0.0f, 1.0f);

    for (int k = 0; k < n; k++) {
        ch->re[k] = ch->in_fifo[k] * a->window[k];
        ch->im[k] = 0.0f;
    }

    if (wet < 0.0001f) {
        /* dry: Hann^2 at 75% overlap sums to 1.5, no transform needed */
        for (int k = 0; k < n; k++)
            ch->accum[k] += ch->re[k] * a->window[k] * (1.0f / 1.5f);
    } else {
        float dry = 1.0f - wet;
        float scramble = clampf(p->scramble, 0.0f, 1.0f) * GRANA_PI;
        float norm = 1.0f / (1.5f * (float)n);
        float peak;

        fft_transform(&a->fft, ch->re, ch->im, a->order, 0);
        peak = artifacts_analyse(a, ch, p, capture);
        artifacts_mangle(a, ch, p, peak);

        for (int k = 0; k < bins; k++) {
            float ph = ch->out_phase[k];
            float m = ch->out_mag[k];
            float c, sn;

            if (scramble > 0.0f)
                ph += scramble * rng_bipolar(&ch->rng);
            fast_cos_sin(ph, &c, &sn);
            ch->re[k] = dry * ch->re[k] + wet * m * c;
            ch->im[k] = dry * ch->im[k] + wet * m * sn;
        }
        ch->im[0] = 0.0f;
        ch->im[bins - 1] = 0.0f;
        for (int k = 1; k < n / 2; k++) {
            ch->re[n - k] = ch->re[k];
            ch->im[n - k] = -ch->im[k];
        }

        fft_transform(&a->fft, ch->re, ch->im, a->order, 1);
        for (int k = 0; k < n; k++)
            ch->accum[k] += ch->re[k] * a->window[k] * norm;
    }

    memcpy(ch->out_fifo, ch->accum, (size_t)hop * sizeof(float));
    memmove(ch->accum, ch->accum + hop, (size_t)(n - hop) * sizeof(float));
    memset(ch->accum + n - hop, 0, (size_t)hop * sizeof(float));
    memmove(ch->in_fifo, ch->in_fifo + hop, (size_t)(n - hop) * sizeof(float));
}

void artifacts_process(struct artifacts *a, const struct artifacts_params *p, double bpm,
                       float *left, float *right, int n)
{
    int order = p->order < ARTIFACTS_MIN_ORDER ? ARTIFACTS_MIN_ORDER
              : (p->order > ARTIFACTS_MAX_ORDER ? ARTIFACTS_MAX_ORDER : p->order);
    int fill_start;

    if (order != a->order)
        artifacts_reset(a, order);
    fill_start = a->size - a->hop;

    for (int i = 0; i < n; i++) {
        int capture;

        a->channel[0].in_fifo[a->rover] = left[i];
        a->channel[1].in_fifo[a->rover] = right[i];
        left[i] = a->channel[0].out_fifo[a->rover - fill_start];
        right[i] = a->channel[1].out_fifo[a->rover - fill_start];

        if (++a->rover < a->size)
            continue;
        a->rover = fill_start;

        capture = artifacts_should_capture(a, p, bpm);
        artifacts_frame(a, &a->channel[0], p, capture);
        artifacts_frame(a, &a->channel[1], p, capture);
    }
}
