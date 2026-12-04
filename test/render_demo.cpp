/* Offline checks: artifacts identity, drawn table, reverb decay, NaN/peak, CPU cost, and a 28 s demo WAV. */

#include "../src/engine.h"
#include "../src/grana_util.h"

#include <chrono>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define SR 48000
#define BLOCK 256

static int write_wav(const char *path, const float *l, const float *r, int frames)
{
    FILE *f = fopen(path, "wb");
    int data_bytes = frames * 4;
    int value;
    short fmt[8] = {1, 2, 0, 0, 0, 0, 4, 16};

    if (!f)
        return -1;

    fwrite("RIFF", 1, 4, f);
    value = 36 + data_bytes; fwrite(&value, 4, 1, f);
    fwrite("WAVEfmt ", 1, 8, f);
    value = 16; fwrite(&value, 4, 1, f);
    fwrite(fmt, 2, 2, f);                       /* PCM, 2 channels */
    value = SR; fwrite(&value, 4, 1, f);
    value = SR * 4; fwrite(&value, 4, 1, f);
    fwrite(fmt + 6, 2, 2, f);                   /* block align 4, 16 bit */
    fwrite("data", 1, 4, f);
    fwrite(&data_bytes, 4, 1, f);

    for (int i = 0; i < frames; i++) {
        short s[2] = {(short)lrintf(clampf(l[i], -1.0f, 1.0f) * 32767.0f),
                      (short)lrintf(clampf(r[i], -1.0f, 1.0f) * 32767.0f)};
        fwrite(s, 2, 2, f);
    }
    fclose(f);
    return 0;
}

/* amount = 1 with every artifact off must give back the input, delayed by the latency */
static int test_artifacts_identity(void)
{
    struct artifacts a;
    struct artifacts_params p;
    int frames = SR;
    float *l = (float *)malloc(frames * sizeof(float));
    float *r = (float *)malloc(frames * sizeof(float));
    float *ref = (float *)malloc(frames * sizeof(float));
    float max_err = 0.0f;
    int latency, ok = 0;

    if (!l || !r || !ref || artifacts_init(&a, SR) != 0)
        goto cleanup;

    memset(&p, 0, sizeof p);
    p.amount = 1.0f;
    p.order = 10;

    for (int i = 0; i < frames; i++) {
        ref[i] = 0.5f * sinf(GRANA_TWO_PI * 440.0f * i / SR) + 0.2f * sinf(GRANA_TWO_PI * 3123.0f * i / SR);
        l[i] = r[i] = ref[i];
    }
    for (int i = 0; i < frames; i += BLOCK) {
        int len = frames - i < BLOCK ? frames - i : BLOCK;
        artifacts_process(&a, &p, 120.0, l + i, r + i, len);
    }

    latency = artifacts_latency(&a);
    for (int i = latency + 4096; i < frames; i++) {
        float err = fabsf(l[i] - ref[i - latency]);
        if (err > max_err)
            max_err = err;
    }
    printf("artifacts identity: latency %d samples, max error %.2e\n", latency, max_err);
    ok = max_err < 1e-4f;
    artifacts_free(&a);

cleanup:
    free(l);
    free(r);
    free(ref);
    return ok;
}

/* the drawn table is what plays: a sine table sounds only partial 1, a new table replaces it */
static int test_table(void)
{
    struct engine *e = engine_create(48000.0f);
    struct engine_params p;
    struct spectrum_table t;
    static float l[256], r[256];
    float gains[SPECTRUM_PARTIALS], peak = 0.0f;
    int ok = 1;

    engine_params_default(&p);
    engine_set_params(e, &p);
    spectrum_table_init_sine(&t);
    engine_publish_table(e, &t);
    engine_note_on(e, 60, 0.8f);
    for (int i = 0; i < 40; i++) {
        engine_process(e, l, r, 256);
        for (int j = 0; j < 256; j++)
            peak = fmaxf(peak, fabsf(l[j]));
    }
    engine_read_partials(e, gains);
    ok &= peak > 0.01f && gains[0] > 0.0f && gains[1] == 0.0f;
    spectrum_table_init_saw(&t);
    engine_publish_table(e, &t);
    engine_process(e, l, r, 256);
    engine_read_partials(e, gains);
    ok &= gains[1] > 0.0f && gains[31] > 0.0f;
    engine_destroy(e);
    printf("table: %s\n", ok ? "ok" : "FAILED");
    return ok;
}

static int test_reverb(void)
{
    struct fx f;
    struct fx_params p;
    float l[BLOCK], r[BLOCK];
    double early = 0.0, late = 0.0;
    int ok;

    if (fx_init(&f, SR) != 0)
        return 0;
    fx_params_default(&p);
    p.reverb_mix = 1.0f;
    p.reverb_size = 0.3f;
    for (int b = 0; b < 30 * SR / BLOCK; b++) {
        memset(l, 0, sizeof l);
        memset(r, 0, sizeof r);
        if (b == 0)
            l[0] = r[0] = 1.0f;
        fx_process(&f, &p, 120.0, 0.0, l, r, BLOCK);
        for (int i = 0; i < BLOCK; i++) {
            double e2 = (double)l[i] * l[i] + (double)r[i] * r[i];
            if (b * BLOCK < SR)
                early += e2;
            else if (b * BLOCK > 25 * SR)
                late += e2;
        }
    }
    ok = isfinite(early) && early > 1e-4 && late < early * 1e-6;
    printf("reverb: early energy %.3g, late %.3g: %s\n", early, late, ok ? "ok" : "FAILED");
    fx_free(&f);
    return ok;
}

struct note_event {
    float time;
    int note;    /* negative = note off */
};

static void play_segment(struct engine *e, const struct engine_params *p, float *l, float *r,
                         int start, int frames, const struct note_event *events, int count)
{
    int next = 0;

    engine_set_params(e, p);
    for (int i = 0; i < frames; i += BLOCK) {
        float t = (float)i / SR;
        int len = frames - i < BLOCK ? frames - i : BLOCK;

        while (next < count && events[next].time <= t) {
            if (events[next].note >= 0)
                engine_note_on(e, events[next].note, 0.8f);
            else
                engine_note_off(e, -events[next].note);
            next++;
        }
        engine_process(e, l + start + i, r + start + i, len);
    }
}

static double benchmark(int heavy)
{
    struct engine *e = engine_create(SR);
    struct engine_params p;
    float l[BLOCK], r[BLOCK];
    int frames = 10 * SR;
    double seconds;

    if (!e)
        return -1.0;

    engine_params_default(&p);
    p.spectrum.shimmer = 0.5f;
    p.fx.chorus_mix = 0.4f;
    p.fx.delay_mix = 0.3f;
    p.fx.reverb_mix = 0.4f;
    if (heavy) {
        /* worst case: every voice, dense granular, biggest FFT with every artifact, every effect */
        p.granular.level = 0.7f;
        p.granular.density = 60.0f;
        p.granular.size_ms = 300.0f;
        p.artifacts.amount = 1.0f;
        p.artifacts.order = 12;
        p.artifacts.octave = 1.0f;
        p.artifacts.crush = 0.3f;
        p.artifacts.scramble = 0.3f;
        p.artifacts.lossy = 0.3f;
        p.fx.stutter_chance = 0.5f;
        p.fx.crush_mix = 0.5f;
    }
    engine_set_params(e, &p);
    for (int v = 0; v < ENGINE_VOICES; v++)
        engine_note_on(e, 48 + 3 * v, 0.8f);

    auto t0 = std::chrono::steady_clock::now();
    for (int i = 0; i < frames; i += BLOCK)
        engine_process(e, l, r, BLOCK);
    auto t1 = std::chrono::steady_clock::now();
    seconds = std::chrono::duration<double>(t1 - t0).count();

    engine_destroy(e);
    return seconds / 10.0;
}

int main(void)
{
    static const struct note_event pad[] = {
        {0.0f, 45}, {0.0f, 52}, {0.0f, 57}, {0.0f, 60}, {0.0f, 64},
        {15.0f, -45}, {15.0f, -52}, {15.0f, -57}, {15.0f, -60}, {15.0f, -64},
    };
    static const struct note_event glitch[] = {
        {0.0f, 41}, {0.0f, 48}, {0.0f, 55}, {0.0f, 57},
        {7.0f, -41}, {7.0f, -48}, {7.0f, -55}, {7.0f, -57},
    };
    const int seg1 = 18 * SR, seg2 = 10 * SR;
    const int frames = seg1 + seg2;
    float *l = (float *)calloc(frames, sizeof(float));
    float *r = (float *)calloc(frames, sizeof(float));
    struct engine *e = engine_create(SR);
    struct engine_params p;
    float peak = 0.0f;
    int nan_count = 0;
    double cost_typical, cost_heavy;
    int status = 1;

    if (!l || !r || !e)
        goto cleanup;

    if (!test_artifacts_identity() || !test_table() || !test_reverb())
        goto cleanup;

    /* default table (soft saw), 120 BPM */
    engine_set_transport(e, 120.0, 0.0, 0);

    /* 1: pad with shimmer, chorus and a long reverb */
    engine_params_default(&p);
    p.spectrum.shimmer = 0.3f;
    p.spectrum.shimmer_rate = 2.0f;
    p.spectrum.spread = 0.8f;
    p.spectrum.detune_cents = 5.0f;
    p.amp_attack_ms = 1500.0f;
    p.amp_release_ms = 3000.0f;
    p.cutoff_hz = 6000.0f;
    p.fx.chorus_mix = 0.4f;
    p.fx.delay_mix = 0.15f;
    p.fx.reverb_size = 0.75f;
    p.fx.reverb_mix = 0.4f;
    play_segment(e, &p, l, r, 0, seg1, pad, (int)(sizeof pad / sizeof pad[0]));

    /* 2: glitch on a bell table: stutter, bitcrush, spectral hold */
    {
        struct spectrum_table bell;

        spectrum_table_init_bell(&bell);
        engine_publish_table(e, &bell);
    }
    p.amp_attack_ms = 20.0f;
    p.amp_release_ms = 800.0f;
    p.granular.level = 0.5f;
    p.granular.reverse = 0.4f;
    p.granular.octave_jump = 0.3f;
    p.artifacts.amount = 0.7f;
    p.artifacts.hold_beats = 0.25f;
    p.artifacts.crush = 0.3f;
    p.fx.stutter_beats = 0.125f;
    p.fx.stutter_chance = 0.35f;
    p.fx.stutter_reverse = 0.5f;
    p.fx.crush_bits = 6.0f;
    p.fx.crush_down = 4.0f;
    p.fx.crush_mix = 0.6f;
    p.fx.reverb_mix = 0.25f;
    play_segment(e, &p, l, r, seg1, seg2, glitch, (int)(sizeof glitch / sizeof glitch[0]));

    for (int i = 0; i < frames; i++) {
        if (!isfinite(l[i]) || !isfinite(r[i]))
            nan_count++;
        peak = fmaxf(peak, fmaxf(fabsf(l[i]), fabsf(r[i])));
    }
    printf("demo: %d frames, peak %.3f (%.1f dBFS), non-finite samples %d\n",
           frames, peak, 20.0f * log10f(peak), nan_count);
    if (nan_count > 0 || peak <= 0.0f)
        goto cleanup;

    /* normalise the demo to -1 dBFS for listening */
    for (int i = 0; i < frames; i++) {
        l[i] *= 0.89f / peak;
        r[i] *= 0.89f / peak;
    }
    if (write_wav("grana_demo.wav", l, r, frames) != 0)
        goto cleanup;

    cost_typical = benchmark(0);
    cost_heavy = benchmark(1);
    printf("CPU, 8 voices x 32 partials + shimmer + chorus/delay/reverb: %.1f%% of one core\n", cost_typical * 100.0);
    printf("CPU, worst case (also granular, FFT 4096 artifacts, stutter, crush): %.1f%% of one core\n",
           cost_heavy * 100.0);
    status = 0;

cleanup:
    engine_destroy(e);
    free(l);
    free(r);
    return status;
}
