#include "fx.h"
#include "grana_util.h"

#include <assert.h>
#include <stdlib.h>
#include <string.h>

#define FX_STUTTER_SECONDS 4.0f
#define FX_CHORUS_SECONDS 0.05f
#define FX_FLANGER_SECONDS 0.06f
#define FX_DELAY_SECONDS 4.5f
#define FX_REVERB_MOD_MS 0.25f
#define FX_REVERB_AP_GAIN 0.6f
#define FX_REVERB_INJECT 0.5f
#define FX_REVERB_OUT 0.35f

/* longest line lengths in ms; size scales them down to 35% */
static const float reverb_line_ms[FX_REVERB_LINES] = {47.1f, 56.3f, 63.7f, 71.9f, 79.3f, 88.7f, 97.1f, 107.3f};
static const float reverb_mod_hz[FX_REVERB_LINES] = {0.07f, 0.11f, 0.13f, 0.17f, 0.23f, 0.29f, 0.37f, 0.43f};
static const float reverb_ap_ms[FX_REVERB_DIFFUSERS] = {4.7f, 3.6f, 12.7f, 9.3f};

static int next_pow2(int x)
{
    int p = 1;

    while (p < x)
        p <<= 1;
    return p;
}

void fx_params_default(struct fx_params *p)
{
    memset(p, 0, sizeof *p);
    p->stutter_beats = 0.25f;
    p->crush_bits = 16.0f;
    p->crush_down = 1.0f;
    p->phaser_stages = 6;
    p->phaser_rate_hz = 0.3f;
    p->phaser_depth = 0.6f;
    p->phaser_freq = 700.0f;
    p->phaser_res = 0.4f;
    p->flanger_ms = 2.5f;
    p->flanger_rate_hz = 0.15f;
    p->flanger_depth = 0.5f;
    p->flanger_feedback = 0.5f;
    p->chorus_mix = 0.0f;
    p->chorus_rate_hz = 0.35f;
    p->delay_beats = 0.75f;
    p->delay_feedback = 0.35f;
    p->delay_tone = 0.5f;
    p->reverb_size = 0.6f;
    p->reverb_damp = 0.4f;
    p->reverb_mix = 0.29f;
    p->width = 1.0f;
}

int fx_init(struct fx *f, float sample_rate)
{
    int st = next_pow2((int)(FX_STUTTER_SECONDS * sample_rate));
    int ch = next_pow2((int)(FX_CHORUS_SECONDS * sample_rate));
    int dl = next_pow2((int)(FX_DELAY_SECONDS * sample_rate));
    int fl = next_pow2((int)(FX_FLANGER_SECONDS * sample_rate));
    int mod = (int)(FX_REVERB_MOD_MS * 0.001f * sample_rate) * 2 + 4;
    int rv[FX_REVERB_LINES], ap[FX_REVERB_DIFFUSERS];
    size_t total = 2 * ((size_t)st + ch + dl + fl);
    float *p;

    memset(f, 0, sizeof *f);
    for (int i = 0; i < FX_REVERB_LINES; i++) {
        f->rv_base[i] = reverb_line_ms[i] * 0.001f * sample_rate;
        rv[i] = next_pow2((int)f->rv_base[i] + mod);
        total += (size_t)rv[i];
    }
    for (int i = 0; i < FX_REVERB_DIFFUSERS; i++) {
        f->rv_ap_len[i] = (int)(reverb_ap_ms[i] * 0.001f * sample_rate);
        ap[i] = next_pow2(f->rv_ap_len[i] + 1);
        total += (size_t)ap[i];
    }

    f->pool = (float *)calloc(total, sizeof(float));
    if (!f->pool)
        return -1;

    p = f->pool;
    for (int c = 0; c < 2; c++) {
        f->st_buf[c] = p; p += st;
        f->ch_buf[c] = p; p += ch;
        f->dl_buf[c] = p; p += dl;
        f->fl_buf[c] = p; p += fl;
    }
    for (int i = 0; i < FX_REVERB_LINES; i++) {
        f->rv_line[i] = p; p += rv[i];
        f->rv_mask[i] = rv[i] - 1;
        f->rv_mod_phase[i] = 0.125f * (float)i;
    }
    for (int i = 0; i < FX_REVERB_DIFFUSERS; i++) {
        f->rv_ap[i] = p; p += ap[i];
        f->rv_ap_mask[i] = ap[i] - 1;
    }
    assert(p == f->pool + total);

    f->sample_rate = sample_rate;
    f->st_mask = st - 1;
    f->st_slice = -1;
    f->ch_mask = ch - 1;
    f->dl_mask = dl - 1;
    f->fl_mask = fl - 1;
    f->fl_time = -1.0f;
    f->dl_time = -1.0f;
    f->rv_scale = -1.0f;
    f->rng = 0x51ed270bu;
    return 0;
}

void fx_free(struct fx *f)
{
    free(f->pool);
    f->pool = NULL;
}

static inline float read_frac(const float *buf, int mask, int write, float delay)
{
    int d = (int)delay;
    float frac = delay - (float)d;
    float a = buf[(write - d) & mask];
    float b = buf[(write - d - 1) & mask];

    return a + frac * (b - a);
}

/* ---- ST ---------------------------------------------------------------- */

static void fx_stutter(struct fx *f, const struct fx_params *p, double bpm, double beat,
                       float *left, float *right, int n)
{
    double beats_per_sample = bpm / 60.0 / (double)f->sample_rate;
    double slice_beats = fmax((double)p->stutter_beats, 1.0 / 64.0);
    int len = (int)(slice_beats / beats_per_sample);
    float chance = clampf(p->stutter_chance, 0.0f, 1.0f);
    float fade = 1.0f / (0.003f * f->sample_rate);

    len = len < 64 ? 64 : (len > (f->st_mask + 1) / 2 - 64 ? (f->st_mask + 1) / 2 - 64 : len);

    for (int i = 0; i < n; i++) {
        int64_t slice = (int64_t)floor((beat + (double)i * beats_per_sample) / slice_beats);
        float in_l = left[i], in_r = right[i];

        if (slice != f->st_slice) {
            int was_active = f->st_active;

            f->st_slice = slice;
            f->st_active = chance > 0.0f && rng_unit(&f->rng) < chance;
            if (f->st_active && !was_active) {
                /* repeat the slice that just played; further repeats keep the same one */
                f->st_start = f->st_write - len;
                f->st_len = len;
                f->st_reverse = rng_unit(&f->rng) < p->stutter_reverse;
            }
            f->st_pos = 0;
        }

        f->st_buf[0][f->st_write & f->st_mask] = in_l;
        f->st_buf[1][f->st_write & f->st_mask] = in_r;
        f->st_write++;

        f->st_mix += ((f->st_active ? 1.0f : 0.0f) - f->st_mix) * fade;
        if (f->st_mix > 1e-4f) {
            int pos = f->st_reverse ? f->st_len - 1 - f->st_pos : f->st_pos;
            int64_t at = (f->st_start + pos) & f->st_mask;
            float ramp = 64.0f;
            float w = fminf(1.0f, fminf((float)f->st_pos / ramp, (float)(f->st_len - 1 - f->st_pos) / ramp));

            left[i] = in_l + f->st_mix * (w * f->st_buf[0][at] - in_l);
            right[i] = in_r + f->st_mix * (w * f->st_buf[1][at] - in_r);
        }
        if (++f->st_pos >= f->st_len)
            f->st_pos = 0;
    }
}

/* ---- CR ---------------------------------------------------------------- */

static void fx_crush(struct fx *f, const struct fx_params *p, float *left, float *right, int n)
{
    float mix = clampf(p->crush_mix, 0.0f, 1.0f);
    float steps = exp2f(clampf(p->crush_bits, 1.0f, 16.0f) - 1.0f);
    float inv_steps = 1.0f / steps;
    float rate = 1.0f / clampf(p->crush_down, 1.0f, 64.0f);

    for (int i = 0; i < n; i++) {
        f->cr_phase += rate;
        if (f->cr_phase >= 1.0f) {
            f->cr_phase -= 1.0f;
            f->cr_hold[0] = floorf(left[i] * steps + 0.5f) * inv_steps;
            f->cr_hold[1] = floorf(right[i] * steps + 0.5f) * inv_steps;
        }
        left[i] += mix * (f->cr_hold[0] - left[i]);
        right[i] += mix * (f->cr_hold[1] - right[i]);
    }
}

/* gentle saturation, x for small signals, about +-1.5 at most */
static inline float soft_sat(float x)
{
    x = clampf(x, -3.0f, 3.0f);
    return x * (27.0f + x * x) / (27.0f + 9.0f * x * x);
}

/* ---- PHASER ------------------------------------------------------------- */

#define FX_PHASER_UPDATE 16   /* samples between coefficient updates (the sweep is slow) */

static void fx_phaser(struct fx *f, const struct fx_params *p, float *left, float *right, int n)
{
    float mix = clampf(p->phaser_mix, 0.0f, 1.0f);
    float dry = 1.0f - 0.5f * mix, wet = 0.5f * mix;
    float res = 0.9f * clampf(p->phaser_res, 0.0f, 1.0f);
    float makeup = 1.0f + 0.2f * mix * (1.0f - res);   /* the notches take a little level, resonance gives it back */
    float depth = 3.0f * clampf(p->phaser_depth, 0.0f, 1.0f);
    float centre = clampf(p->phaser_freq, 40.0f, 8000.0f);
    float inc = clampf(p->phaser_rate_hz, 0.0f, 20.0f) / f->sample_rate;
    float nyq = 0.45f * f->sample_rate;
    int stages = p->phaser_stages <= 4 ? 4 : p->phaser_stages >= 12 ? 12 : p->phaser_stages >= 8 ? 8 : 6;
    float *io[2] = {left, right};
    float target[2];
    float *step = f->ph_step;

    if (!f->ph_on) {
        /* switched on: start from silence, no stale ringing */
        memset(f->ph_z, 0, sizeof f->ph_z);
        f->ph_fb[0] = f->ph_fb[1] = 0.0f;
        f->ph_count = 0;
        f->ph_on = 1;
    }
    for (int i = 0; i < n; i++) {
        if (f->ph_count <= 0) {
            /* next coefficients, reached linearly over the next FX_PHASER_UPDATE samples */
            for (int c = 0; c < 2; c++) {
                float lfo = sine_lookup(f->ph_phase + 0.25f * (float)c);
                float freq = clampf(centre * exp2f(depth * lfo), 20.0f, nyq);
                float t = tanf(GRANA_PI * freq / f->sample_rate);

                target[c] = (t - 1.0f) / (t + 1.0f);
                if (f->ph_a[c] == 0.0f)
                    f->ph_a[c] = target[c];
                step[c] = (target[c] - f->ph_a[c]) / (float)FX_PHASER_UPDATE;
            }
            f->ph_count = FX_PHASER_UPDATE;
        }
        f->ph_count--;
        for (int c = 0; c < 2; c++) {
            float in = io[c][i];
            float x = in + res * f->ph_fb[c];
            float a = (f->ph_a[c] += step[c]);
            float *z = f->ph_z[c];

            for (int s = 0; s < stages; s++) {
                float y = a * x + z[s];

                z[s] = x - a * y;
                x = y;
            }
            f->ph_fb[c] = soft_sat(x);
            io[c][i] = (dry * in + wet * x) * makeup;
        }
        f->ph_phase += inc;
        if (f->ph_phase >= 1.0f)
            f->ph_phase -= 1.0f;
    }
}

/* ---- FLANGER ------------------------------------------------------------ */

static void fx_flanger(struct fx *f, const struct fx_params *p, float *left, float *right, int n)
{
    float mix = clampf(p->flanger_mix, 0.0f, 1.0f);
    float dry = 1.0f - 0.5f * mix, wet = 0.5f * mix;
    float fb = clampf(p->flanger_feedback, -0.95f, 0.95f);
    float depth = 1.5f * clampf(p->flanger_depth, 0.0f, 1.0f);
    float target = clampf(p->flanger_ms, 0.3f, 12.0f) * 0.001f * f->sample_rate;
    float inc = clampf(p->flanger_rate_hz, 0.0f, 20.0f) / f->sample_rate;
    float lp = 1.0f - expf(-GRANA_TWO_PI * 7000.0f / f->sample_rate);   /* the dark top of a bucket brigade */
    float longest = (float)(f->fl_mask - 4);
    float *io[2] = {left, right};

    if (!f->fl_on) {
        memset(f->fl_buf[0], 0, sizeof(float) * (size_t)(f->fl_mask + 1));
        memset(f->fl_buf[1], 0, sizeof(float) * (size_t)(f->fl_mask + 1));
        f->fl_lp[0] = f->fl_lp[1] = f->fl_fb[0] = f->fl_fb[1] = 0.0f;
        f->fl_on = 1;
    }
    if (f->fl_time < 0.0f)
        f->fl_time = target;

    for (int i = 0; i < n; i++) {
        f->fl_time += (target - f->fl_time) * 0.0005f;
        for (int c = 0; c < 2; c++) {
            float lfo = sine_lookup(f->fl_phase + 0.25f * (float)c);
            float d = clampf(f->fl_time * exp2f(depth * lfo), 1.0f, longest);
            float out = read_frac(f->fl_buf[c], f->fl_mask, f->fl_write, d);
            float in = io[c][i];

            f->fl_lp[c] += lp * (out - f->fl_lp[c]);
            f->fl_buf[c][f->fl_write & f->fl_mask] = in + soft_sat(fb * f->fl_lp[c]);
            io[c][i] = (dry * in + wet * out) * (1.0f + 0.2f * mix);
        }
        f->fl_write++;
        f->fl_phase += inc;
        if (f->fl_phase >= 1.0f)
            f->fl_phase -= 1.0f;
    }
}

/* ---- CHR --------------------------------------------------------------- */

static void fx_chorus(struct fx *f, const struct fx_params *p, float *left, float *right, int n)
{
    float mix = clampf(p->chorus_mix, 0.0f, 1.0f);
    float ms = 0.001f * f->sample_rate;
    float base = 12.0f * ms;
    float depth = (1.0f + 4.0f * mix) * ms;
    float inc = p->chorus_rate_hz / f->sample_rate;
    float wet = 0.6f * mix;

    for (int i = 0; i < n; i++) {
        float ph = f->ch_phase;
        float l, r;

        f->ch_buf[0][f->ch_write & f->ch_mask] = left[i];
        f->ch_buf[1][f->ch_write & f->ch_mask] = right[i];

        /* two taps per side, four phases: a small ensemble */
        l = read_frac(f->ch_buf[0], f->ch_mask, f->ch_write, base + depth * (1.0f + sine_lookup(ph)))
          + read_frac(f->ch_buf[0], f->ch_mask, f->ch_write, base + depth * (1.0f + sine_lookup(ph + 0.5f)));
        r = read_frac(f->ch_buf[1], f->ch_mask, f->ch_write, base + depth * (1.0f + sine_lookup(ph + 0.25f)))
          + read_frac(f->ch_buf[1], f->ch_mask, f->ch_write, base + depth * (1.0f + sine_lookup(ph + 0.75f)));

        left[i] += wet * (0.5f * l - left[i]);
        right[i] += wet * (0.5f * r - right[i]);

        f->ch_write++;
        f->ch_phase += inc;
        if (f->ch_phase >= 1.0f)
            f->ch_phase -= 1.0f;
    }
}

/* ---- DLY --------------------------------------------------------------- */

static void fx_delay(struct fx *f, const struct fx_params *p, double bpm, float *left, float *right, int n)
{
    float mix = clampf(p->delay_mix, 0.0f, 1.0f);
    float dry = sine_lookup(0.25f + 0.25f * mix), wet = sine_lookup(0.25f * mix);
    float fb = clampf(p->delay_feedback, 0.0f, 0.95f);
    float fc = 400.0f * exp2f(5.5f * clampf(p->delay_tone, 0.0f, 1.0f));
    float tc = 1.0f - expf(-GRANA_TWO_PI * fc / f->sample_rate);
    float target = (float)(p->delay_beats * 60.0 / fmax(bpm, 20.0)) * f->sample_rate;

    target = clampf(target, 1.0f, (float)(f->dl_mask - 4));
    if (f->dl_time < 0.0f)
        f->dl_time = target;

    for (int i = 0; i < n; i++) {
        float out_l, out_r;

        /* time changes glide like tape */
        f->dl_time += (target - f->dl_time) * 0.0002f;
        out_l = read_frac(f->dl_buf[0], f->dl_mask, f->dl_write, f->dl_time);
        out_r = read_frac(f->dl_buf[1], f->dl_mask, f->dl_write, f->dl_time);

        /* ping-pong: input enters left, each echo crosses over */
        f->dl_lp[0] += tc * (out_r - f->dl_lp[0]);
        f->dl_lp[1] += tc * (out_l - f->dl_lp[1]);
        f->dl_buf[0][f->dl_write & f->dl_mask] = 0.5f * (left[i] + right[i]) + fb * f->dl_lp[0];
        f->dl_buf[1][f->dl_write & f->dl_mask] = fb * f->dl_lp[1];
        f->dl_write++;

        left[i] = dry * left[i] + wet * out_l;
        right[i] = dry * right[i] + wet * out_r;
    }
}

/* ---- RVB --------------------------------------------------------------- */

static inline void hadamard8(float *x)
{
    for (int h = 1; h < 8; h <<= 1) {
        for (int i = 0; i < 8; i += h << 1) {
            for (int j = i; j < i + h; j++) {
                float a = x[j], b = x[j + h];

                x[j] = a + b;
                x[j + h] = a - b;
            }
        }
    }
    for (int i = 0; i < 8; i++)
        x[i] *= 0.35355339f;   /* 1 / sqrt(8): energy preserving */
}

static void fx_reverb(struct fx *f, const struct fx_params *p, float *left, float *right, int n)
{
    float sr = f->sample_rate;
    float size = clampf(p->reverb_size, 0.0f, 1.0f);
    float mix = clampf(p->reverb_mix, 0.0f, 1.0f);
    float dry = sine_lookup(0.25f + 0.25f * mix), wet = sine_lookup(0.25f * mix);
    float t60 = 0.3f * powf(133.0f, size);
    float damp = 1.0f - 0.9f * clampf(p->reverb_damp, 0.0f, 1.0f);
    float scale_target = 0.35f + 0.65f * size;
    float mod_depth = FX_REVERB_MOD_MS * 0.001f * sr;
    float gain[FX_REVERB_LINES], mod_inc[FX_REVERB_LINES];

    if (f->rv_scale < 0.0f)
        f->rv_scale = scale_target;
    /* size moves the line lengths slowly, so turning it bends the tail instead of clicking */
    f->rv_scale += (scale_target - f->rv_scale) * fminf(1.0f, (float)n / (0.3f * sr));

    for (int k = 0; k < FX_REVERB_LINES; k++) {
        float len = f->rv_base[k] * f->rv_scale;

        gain[k] = powf(10.0f, -3.0f * len / (t60 * sr));
        mod_inc[k] = reverb_mod_hz[k] / sr;
    }

    for (int i = 0; i < n; i++) {
        uint32_t w = f->rv_write;
        float in = 0.5f * (left[i] + right[i]);
        float o[FX_REVERB_LINES], v[FX_REVERB_LINES];
        float wl, wr;

        for (int d = 0; d < FX_REVERB_DIFFUSERS; d++) {
            float *buf = f->rv_ap[d];
            int m = f->rv_ap_mask[d];
            float del = buf[(w - (uint32_t)f->rv_ap_len[d]) & (uint32_t)m];
            float y = del - FX_REVERB_AP_GAIN * in;

            buf[w & (uint32_t)m] = in + FX_REVERB_AP_GAIN * y;
            in = y;
        }

        for (int k = 0; k < FX_REVERB_LINES; k++) {
            float delay = f->rv_base[k] * f->rv_scale + mod_depth * (1.0f + sine_lookup(f->rv_mod_phase[k]));

            o[k] = read_frac(f->rv_line[k], f->rv_mask[k], (int)w, delay);
            f->rv_mod_phase[k] += mod_inc[k];
            if (f->rv_mod_phase[k] >= 1.0f)
                f->rv_mod_phase[k] -= 1.0f;
            f->rv_lp[k] += damp * (o[k] - f->rv_lp[k]);
            v[k] = f->rv_lp[k] * gain[k];
        }

        wl = FX_REVERB_OUT * (o[0] - o[2] + o[4] - o[6]);
        wr = FX_REVERB_OUT * (o[1] - o[3] + o[5] - o[7]);

        hadamard8(v);
        for (int k = 0; k < FX_REVERB_LINES; k++)
            f->rv_line[k][w & (uint32_t)f->rv_mask[k]] = v[k] + ((k & 1) ? -FX_REVERB_INJECT : FX_REVERB_INJECT) * in;
        f->rv_write = w + 1;

        left[i] = dry * left[i] + wet * wl;
        right[i] = dry * right[i] + wet * wr;
    }
}

/* ---- chain ------------------------------------------------------------- */

void fx_process(struct fx *f, const struct fx_params *p, double bpm, double beat,
                float *left, float *right, int n)
{
    float width = clampf(p->width, 0.0f, 2.0f);

    /* the stutter always records, so a repeat can start the moment chance goes up */
    fx_stutter(f, p, bpm, beat, left, right, n);
    if (p->crush_mix > 0.0f)
        fx_crush(f, p, left, right, n);
    if (p->phaser_mix > 0.0f)
        fx_phaser(f, p, left, right, n);
    else
        f->ph_on = 0;
    if (p->flanger_mix > 0.0f)
        fx_flanger(f, p, left, right, n);
    else
        f->fl_on = 0;
    if (p->chorus_mix > 0.0f)
        fx_chorus(f, p, left, right, n);
    if (p->delay_mix > 0.0f)
        fx_delay(f, p, bpm, left, right, n);
    if (p->reverb_mix > 0.0f)
        fx_reverb(f, p, left, right, n);

    if (width != 1.0f) {
        for (int i = 0; i < n; i++) {
            float mid = 0.5f * (left[i] + right[i]);
            float side = 0.5f * (left[i] - right[i]) * width;

            left[i] = mid + side;
            right[i] = mid - side;
        }
    }
}
