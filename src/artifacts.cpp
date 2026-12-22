#include "artifacts.h"
#include "grana_util.h"

#include <assert.h>
#include <stdlib.h>
#include <string.h>

#define ARTIFACTS_FIFO_ARRAYS 5
#define ARTIFACTS_BIN_ARRAYS 13
#define ARTIFACTS_RING_ARRAYS 2
#define ARTIFACTS_DEFAULT_ORDER 10
#define ARTIFACTS_POOL_FLOATS \
    (2 * ((size_t)ARTIFACTS_FIFO_ARRAYS * ARTIFACTS_MAX_SIZE + (size_t)ARTIFACTS_BIN_ARRAYS * ARTIFACTS_MAX_BINS \
          + (size_t)ARTIFACTS_RING_ARRAYS * ARTIFACTS_RING_FLOATS) + ARTIFACTS_MAX_SIZE + ARTIFACTS_MAX_BINS)

#define BLOOM_TIME_PER_BEAT 12.0f  /* BLOOM rings for 12 RATE periods (to -60 dB) */
#define BLOOM_DRIFT 0.12f          /* radians of random phase drift per frame on a ringing bin: it breathes */
#define ECHO_FEEDBACK 0.5f         /* share of the delayed spectrum written back: steady input stays at unity */
#define ECHO_GAIN 1.4f             /* first echo about 3 dB under the input */
#define REWIND_FADE 3.0f           /* frames of fade at each end of a REWIND window */
#define SHUFFLE_REACH 3            /* a band moves at most this many bands away */
#define WHISPER_GAIN 1.95f         /* random phases lose the window's coherent overlap: measured in render_demo */
#define ROBOT_GAIN 1.0f           /* phase-locked frames are spiky: matched by peak, not by RMS */
#define SHUFFLE_GAIN 1.4f          /* moved bands lose the phase coherence of their window lobes */
#define REWIND_GAIN 1.15f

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

/* mode state that does not survive a change of mode or size; cheap, no big clears */
static void artifacts_reset_mode(struct artifacts *a, int mode)
{
    int bins = a->size / 2 + 1;

    a->mode = mode;
    a->clock_counter = 0.0;
    a->tick = 1;
    a->ring_pos = 0;
    a->ring_filled = 0;
    a->rewind_length = 0;
    a->rewind_pos = 0;
    a->rewind_ready = 0;
    for (int b = 0; b < ARTIFACTS_SHUFFLE_BANDS; b++)
        a->shuffle_map[b] = b;
    for (int c = 0; c < 2; c++) {
        struct artifacts_channel *ch = &a->channel[c];

        memset(ch->mode_mag, 0, (size_t)bins * sizeof(float));
        memset(ch->mode_freq, 0, (size_t)bins * sizeof(float));
        memset(ch->mode_phase, 0, (size_t)bins * sizeof(float));
        ch->bloom_energy = 0.0f;
    }
}

static void artifacts_reset(struct artifacts *a, int order)
{
    int bins;
    uint32_t rng = 0x51ed270bu;
    float lo, hi, prev, next;

    memset(a->pool, 0, ARTIFACTS_POOL_FLOATS * sizeof(float));
    a->order = order;
    a->size = 1 << order;
    a->hop = a->size / 4;
    a->rover = a->size - a->hop;
    a->hold_counter = 0.0;
    a->has_held = 0;
    bins = a->size / 2 + 1;
    a->ring_frames = ARTIFACTS_RING_FLOATS / bins;

    for (int k = 0; k < a->size; k++)
        a->window[k] = 0.5f - 0.5f * cosf(GRANA_TWO_PI * (float)k / (float)a->size);

    /* SHUFFLE bands: log spaced from about 90 Hz (bin 2 at FFT 1024 / 48 kHz) to the top, at least one bin each */
    lo = log2f(2.0f);
    hi = log2f((float)(bins - 1));
    a->band_start[0] = 2;
    for (int b = 1; b <= ARTIFACTS_SHUFFLE_BANDS; b++) {
        int s = (int)lroundf(exp2f(lo + (hi - lo) * (float)b / (float)ARTIFACTS_SHUFFLE_BANDS));

        if (s <= a->band_start[b - 1])
            s = a->band_start[b - 1] + 1;
        a->band_start[b] = s < bins ? s : bins;
    }

    /* ECHO delays: a smooth random curve across the spectrum, so neighbouring bins echo together */
    prev = rng_unit(&rng);
    next = rng_unit(&rng);
    for (int k = 0; k < bins; k++) {
        float u;

        if (k % 12 == 0 && k > 0) {
            prev = next;
            next = rng_unit(&rng);
        }
        u = (float)(k % 12) / 12.0f;
        u = u * u * (3.0f - 2.0f * u);
        a->echo_delay[k] = prev + (next - prev) * u;
    }

    artifacts_reset_mode(a, a->mode);
}

int artifacts_init(struct artifacts *a, float sample_rate)
{
    size_t n = ARTIFACTS_MAX_SIZE;
    size_t b = ARTIFACTS_MAX_BINS;
    float *p;

    memset(a, 0, sizeof *a);
    a->pool = (float *)calloc(ARTIFACTS_POOL_FLOATS, sizeof(float));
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
        ch->mode_mag = p;    p += b;
        ch->mode_freq = p;   p += b;
        ch->mode_phase = p;  p += b;
        ch->ring_mag = p;    p += ARTIFACTS_RING_FLOATS;
        ch->ring_freq = p;   p += ARTIFACTS_RING_FLOATS;
        ch->rng = c == 0 ? 0x9e3779b9u : 0x7f4a7c15u;
    }
    a->window = p;
    p += n;
    a->echo_delay = p;
    p += b;
    assert(p == a->pool + ARTIFACTS_POOL_FLOATS);

    a->sample_rate = sample_rate;
    a->rng = 0x2f6b3c1du;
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

/* the mode's clock in frames: RATE, or one beat when RATE is off */
static double artifacts_period_frames(const struct artifacts *a, const struct artifacts_params *p, double bpm)
{
    double beats = p->hold_beats > 0.0f ? (double)p->hold_beats : 1.0;

    return beats * 60.0 / fmax(bpm, 20.0) * (double)a->sample_rate / (double)a->hop;
}

/* Decides, once per frame for both channels, whether the held spectrum is refreshed. */
static int artifacts_should_capture(struct artifacts *a, const struct artifacts_params *p, double bpm)
{
    int holding = p->freeze || (a->mode == ARTIFACTS_HOLD && p->hold_beats > 0.0f);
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

/* Fills mag, freq and out_phase: analysis, hold and smoothing. */
static void artifacts_analyse(struct artifacts *a, struct artifacts_channel *ch,
                              const struct artifacts_params *p, int capture)
{
    int bins = a->size / 2 + 1;
    float bin_advance = GRANA_TWO_PI * (float)a->hop / (float)a->size;
    float s = 0.995f * clampf(p->smooth, 0.0f, 1.0f);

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
    }
}

/* BLOOM: a bin that falls keeps ringing from its peak, so every note blooms into a slowly fading wash */
static void mode_bloom(struct artifacts *a, struct artifacts_channel *ch, float period_frames)
{
    int bins = a->size / 2 + 1;
    float frame_s = (float)a->hop / a->sample_rate;
    float t60 = clampf(BLOOM_TIME_PER_BEAT * period_frames * frame_s, 0.5f, 40.0f);
    float decay = expf(-6.9078f * frame_s / t60);
    float in_energy = 0.0f, out_energy = 0.0f, gain = 1.0f;

    for (int k = 0; k < bins; k++) {
        float ring = ch->mode_mag[k] * decay;

        in_energy += ch->mag[k] * ch->mag[k];

        if (ch->mag[k] >= ring) {
            /* the input leads: play it as it is, with its own phase */
            ch->mode_mag[k] = ch->mag[k];
            ch->mode_freq[k] = ch->freq[k];
            ch->mode_phase[k] = ch->out_phase[k];
        } else {
            ch->mode_mag[k] = ring;
            ch->mode_phase[k] = wrap_phase(ch->mode_phase[k] + ch->mode_freq[k] + BLOOM_DRIFT * rng_bipolar(&ch->rng));
        }
        ch->mag[k] = ch->mode_mag[k];
        ch->freq[k] = ch->mode_freq[k];
        ch->out_phase[k] = ch->mode_phase[k];
        out_energy += ch->mag[k] * ch->mag[k];
    }

    /*
     * Moving notes (vibrato, chord changes) leave many bins ringing at once. The wash never gets louder
     * than the loudest recent input frame, which fades with the same ring time.
     */
    ch->bloom_energy = fmaxf(in_energy, ch->bloom_energy * decay * decay);
    if (out_energy > ch->bloom_energy && out_energy > 0.0f)
        gain = sqrtf(ch->bloom_energy / out_energy);
    if (gain < 1.0f) {
        for (int k = 0; k < bins; k++)
            ch->mag[k] *= gain;
    }
}

/* a new deal for SHUFFLE: every band swaps with one at most SHUFFLE_REACH bands away */
static void shuffle_deal(struct artifacts *a)
{
    for (int b = 0; b < ARTIFACTS_SHUFFLE_BANDS; b++)
        a->shuffle_map[b] = b;
    for (int b = 0; b < ARTIFACTS_SHUFFLE_BANDS; b++) {
        int c = b + (int)(rng_next(&a->rng) % (2 * SHUFFLE_REACH + 1)) - SHUFFLE_REACH;
        int t;

        if (c < 0 || c >= ARTIFACTS_SHUFFLE_BANDS || c == b)
            continue;
        t = a->shuffle_map[b];
        a->shuffle_map[b] = a->shuffle_map[c];
        a->shuffle_map[c] = t;
    }
}

/* SHUFFLE: each band plays the content of another, stretched to fit and retuned to where it lands */
static void mode_shuffle(struct artifacts *a, struct artifacts_channel *ch)
{
    float *mag = ch->out_mag, *freq = ch->mode_freq;   /* scratch */
    int lo = a->band_start[0], hi = a->band_start[ARTIFACTS_SHUFFLE_BANDS];

    for (int t = 0; t < ARTIFACTS_SHUFFLE_BANDS; t++) {
        int s = a->shuffle_map[t];
        int t0 = a->band_start[t], tl = a->band_start[t + 1] - t0;
        int s0 = a->band_start[s], sl = a->band_start[s + 1] - s0;
        float gain = SHUFFLE_GAIN * sqrtf((float)sl / (float)tl);

        for (int j = t0; j < t0 + tl; j++) {
            int k = s0 + (int)((float)(j - t0) * (float)sl / (float)tl);

            mag[j] = ch->mag[k] * (s == t ? 1.0f : gain);
            freq[j] = ch->freq[k] * (float)j / (float)k;
            if (s == t)
                ch->mode_phase[j] = ch->out_phase[j];   /* untouched band: keep the true phase */
            else
                ch->mode_phase[j] = wrap_phase(ch->mode_phase[j] + freq[j]);
        }
    }
    for (int j = lo; j < hi; j++) {
        ch->mag[j] = mag[j];
        ch->freq[j] = freq[j];
        ch->out_phase[j] = ch->mode_phase[j];
    }
}

/* ECHO: every bin has its own delay (a smooth curve over the spectrum, scaled to RATE) and feedback */
static void mode_echo(struct artifacts *a, struct artifacts_channel *ch, float period_frames)
{
    int bins = a->size / 2 + 1;
    int frames = a->ring_frames;
    float longest = clampf(period_frames, 2.0f, (float)(frames - 1));
    float *wm = ch->ring_mag + (size_t)a->ring_pos * bins;
    float *wf = ch->ring_freq + (size_t)a->ring_pos * bins;

    for (int k = 0; k < bins; k++) {
        int d = 1 + (int)(a->echo_delay[k] * (longest - 1.0f));
        float dm = 0.0f, df = ch->freq[k];

        if (d <= a->ring_filled) {
            size_t at = (size_t)((a->ring_pos - d + frames) % frames) * bins + k;
            dm = ch->ring_mag[at];
            df = ch->ring_freq[at];
        }
        wm[k] = (1.0f - ECHO_FEEDBACK) * ch->mag[k] + ECHO_FEEDBACK * dm;
        wf[k] = ch->mag[k] >= dm ? ch->freq[k] : df;

        ch->mode_phase[k] = wrap_phase(ch->mode_phase[k] + df);
        ch->mag[k] = ECHO_GAIN * dm;
        ch->freq[k] = df;
        ch->out_phase[k] = ch->mode_phase[k];
    }
}

/* REWIND: two windows of RATE length in the ring; one records while the other plays backwards */
static void mode_rewind(struct artifacts *a, struct artifacts_channel *ch)
{
    int bins = a->size / 2 + 1;
    int length = a->rewind_length;
    int write = a->ring_pos + a->rewind_pos;
    int read = (a->ring_pos == 0 ? length : 0) + (length - 1 - a->rewind_pos);
    float fade = fminf(1.0f, fminf((float)(a->rewind_pos + 1), (float)(length - a->rewind_pos)) / REWIND_FADE);
    float *wm = ch->ring_mag + (size_t)write * bins, *wf = ch->ring_freq + (size_t)write * bins;
    const float *rm = ch->ring_mag + (size_t)read * bins, *rf = ch->ring_freq + (size_t)read * bins;

    if (!a->rewind_ready)
        fade = 0.0f;
    for (int k = 0; k < bins; k++) {
        wm[k] = ch->mag[k];
        wf[k] = ch->freq[k];
        ch->mode_phase[k] = wrap_phase(ch->mode_phase[k] + rf[k]);
        ch->mag[k] = REWIND_GAIN * rm[k] * fade;
        ch->freq[k] = rf[k];
        ch->out_phase[k] = ch->mode_phase[k];
    }
}

static void artifacts_mangle(struct artifacts *a, struct artifacts_channel *ch,
                             const struct artifacts_params *p, float period_frames)
{
    int bins = a->size / 2 + 1;
    int step = 1 + (int)(p->crush * p->crush * 31.0f);
    float peak = 0.0f;

    switch (a->mode) {
    case ARTIFACTS_BLOOM:   mode_bloom(a, ch, period_frames); break;
    case ARTIFACTS_SHUFFLE: mode_shuffle(a, ch); break;
    case ARTIFACTS_ECHO:    mode_echo(a, ch, period_frames); break;
    case ARTIFACTS_REWIND:  mode_rewind(a, ch); break;
    default: break;
    }

    /* crush: groups of bins share the magnitude of their first bin */
    if (step > 1) {
        for (int k = 0; k < bins; k++)
            ch->mag[k] = ch->mag[k - k % step];
    }

    if (p->lossy > 0.0f) {
        float threshold;

        for (int k = 0; k < bins; k++)
            peak = fmaxf(peak, ch->mag[k]);
        threshold = peak * powf(10.0f, (-80.0f + 74.0f * clampf(p->lossy, 0.0f, 1.0f)) / 20.0f);
        for (int k = 0; k < bins; k++) {
            if (ch->mag[k] < threshold)
                ch->mag[k] = 0.0f;
        }
    }

    if (fabsf(p->octave) < 0.001f) {
        memcpy(ch->out_mag, ch->mag, (size_t)bins * sizeof(float));
    } else {
        /* octave: move bins, scale their true frequency, keep a phase per target bin */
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

    /* the phase modes come last, so they also colour the octave shift */
    if (a->mode == ARTIFACTS_WHISPER) {
        for (int k = 0; k < bins; k++) {
            ch->out_phase[k] = GRANA_PI * rng_bipolar(&ch->rng);
            ch->out_mag[k] *= WHISPER_GAIN;
        }
    } else if (a->mode == ARTIFACTS_ROBOT) {
        /* zero phase around the middle of the frame: every frame is one pulse, the hop sets the pitch */
        for (int k = 0; k < bins; k++) {
            ch->out_phase[k] = (k & 1) ? GRANA_PI : 0.0f;
            ch->out_mag[k] *= ROBOT_GAIN;
        }
    }
}

static void artifacts_frame(struct artifacts *a, struct artifacts_channel *ch,
                            const struct artifacts_params *p, int capture, float period_frames)
{
    int n = a->size, hop = a->hop, bins = n / 2 + 1;
    float wet = clampf(p->amount, 0.0f, 1.0f);
    /* the modes with memory keep listening while dry, so turning AMOUNT up finds them already warm */
    int remembers = a->mode == ARTIFACTS_BLOOM || a->mode == ARTIFACTS_ECHO || a->mode == ARTIFACTS_REWIND;

    for (int k = 0; k < n; k++) {
        ch->re[k] = ch->in_fifo[k] * a->window[k];
        ch->im[k] = 0.0f;
    }

    if (wet < 0.0001f && !remembers) {
        /* dry: Hann^2 at 75% overlap sums to 1.5, no transform needed */
        for (int k = 0; k < n; k++)
            ch->accum[k] += ch->re[k] * a->window[k] * (1.0f / 1.5f);
    } else {
        float dry = 1.0f - wet;
        float scramble = clampf(p->scramble, 0.0f, 1.0f) * GRANA_PI;
        float norm = 1.0f / (1.5f * (float)n);

        fft_transform(&a->fft, ch->re, ch->im, a->order, 0);
        artifacts_analyse(a, ch, p, capture);
        artifacts_mangle(a, ch, p, period_frames);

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

/* Shared per-frame bookkeeping of the modes, before both channels run. */
static void artifacts_begin_frame(struct artifacts *a, const struct artifacts_params *p, float period_frames)
{
    a->clock_counter += 1.0;
    if (a->clock_counter >= (double)period_frames) {
        a->clock_counter = fmod(a->clock_counter, fmax((double)period_frames, 1.0));
        a->tick = 1;
    }
    if (a->mode == ARTIFACTS_SHUFFLE && a->tick && !p->freeze)
        shuffle_deal(a);
    a->tick = 0;

    if (a->mode == ARTIFACTS_REWIND) {
        int length = (int)lroundf(clampf(period_frames, 4.0f, (float)(a->ring_frames / 2)));

        if (length != a->rewind_length) {
            a->rewind_length = length;
            a->rewind_pos = 0;
            a->rewind_ready = 0;
            a->ring_pos = 0;
        }
    }
}

/* and after both channels */
static void artifacts_end_frame(struct artifacts *a)
{
    if (a->mode == ARTIFACTS_ECHO) {
        a->ring_pos = (a->ring_pos + 1) % a->ring_frames;
        if (a->ring_filled < a->ring_frames)
            a->ring_filled++;
    } else if (a->mode == ARTIFACTS_REWIND) {
        if (++a->rewind_pos >= a->rewind_length) {
            a->rewind_pos = 0;
            a->ring_pos = a->ring_pos == 0 ? a->rewind_length : 0;
            a->rewind_ready = 1;
        }
    }
}

void artifacts_process(struct artifacts *a, const struct artifacts_params *p, double bpm,
                       float *left, float *right, int n)
{
    int order = p->order < ARTIFACTS_MIN_ORDER ? ARTIFACTS_MIN_ORDER
              : (p->order > ARTIFACTS_MAX_ORDER ? ARTIFACTS_MAX_ORDER : p->order);
    int mode = p->mode >= 0 && p->mode < ARTIFACTS_MODE_COUNT ? p->mode : ARTIFACTS_HOLD;
    float period_frames;
    int fill_start;

    if (order != a->order)
        artifacts_reset(a, order);
    if (mode != a->mode)
        artifacts_reset_mode(a, mode);
    fill_start = a->size - a->hop;
    period_frames = (float)artifacts_period_frames(a, p, bpm);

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
        artifacts_begin_frame(a, p, period_frames);
        artifacts_frame(a, &a->channel[0], p, capture, period_frames);
        artifacts_frame(a, &a->channel[1], p, capture, period_frames);
        artifacts_end_frame(a);
    }
}
