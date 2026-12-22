/* Renders one scenario per arpeggiator mode and per artifacts mode to 32-bit float WAVs for listening and analysis. */

#include "../src/engine.h"
#include "../src/grana_util.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <string>
#include <vector>
#include <filesystem>

#define SR 48000
#define BLOCK 256

static void write_wav(const std::string &path, const std::vector<float> &l, const std::vector<float> &r)
{
    FILE *f = fopen(path.c_str(), "wb");
    int frames = (int)l.size(), data = frames * 8, v;
    short fmt[2] = {3, 2};
    short align[2] = {8, 32};

    fwrite("RIFF", 1, 4, f);
    v = 36 + data; fwrite(&v, 4, 1, f);
    fwrite("WAVEfmt ", 1, 8, f);
    v = 16; fwrite(&v, 4, 1, f);
    fwrite(fmt, 2, 2, f);
    v = SR; fwrite(&v, 4, 1, f);
    v = SR * 8; fwrite(&v, 4, 1, f);
    fwrite(align, 2, 2, f);
    fwrite("data", 1, 4, f);
    fwrite(&data, 4, 1, f);
    for (int i = 0; i < frames; i++) {
        fwrite(&l[i], 4, 1, f);
        fwrite(&r[i], 4, 1, f);
    }
    fclose(f);
}

struct ev { float t; int note; };

/* change parameters while playing: called every block with the time in seconds */
typedef void (*automation)(engine_params *p, float t);

static void render(const char *name, const engine_params &p0, const spectrum_table *table,
                   const std::vector<ev> &events, float seconds, double bpm = 100.0, automation automate = NULL)
{
    engine_params p = p0;
    struct engine *e = engine_create(SR);
    int frames = (int)(seconds * SR);
    std::vector<float> l(frames), r(frames);
    size_t next = 0;
    float peak = 0.0f;
    double sum = 0.0;

    engine_set_tempo(e, bpm);
    engine_set_params(e, &p);
    if (table)
        engine_publish_table(e, table);
    for (int i = 0; i < frames; i += BLOCK) {
        int len = frames - i < BLOCK ? frames - i : BLOCK;
        float t = (float)i / SR;

        if (automate) {
            automate(&p, t);
            engine_set_params(e, &p);
        }
        while (next < events.size() && events[next].t <= t) {
            if (events[next].note > 0)
                engine_note_on(e, events[next].note, 0.8f);
            else
                engine_note_off(e, -events[next].note);
            next++;
        }
        engine_process(e, &l[i], &r[i], len);
    }
    for (int i = 0; i < frames; i++) {
        peak = fmaxf(peak, fmaxf(fabsf(l[i]), fabsf(r[i])));
        sum += 0.5 * ((double)l[i] * l[i] + (double)r[i] * r[i]);
        if (!isfinite(l[i]) || !isfinite(r[i])) {
            printf("%s: NON-FINITE at %d\n", name, i);
            break;
        }
    }
    printf("%-28s peak %6.1f dBFS  rms %6.1f dBFS\n", name, 20.0 * log10(peak + 1e-12),
           10.0 * log10(sum / frames + 1e-20));
    write_wav(std::string("out/") + name + ".wav", l, r);
    engine_destroy(e);
}

int main(void)
{
    std::filesystem::create_directories("out");
    static const char *arp_names[] = {"off", "up", "down", "updown", "random", "strum", "strike", "rain", "sweep"};
    static const char *art_names[] = {"hold", "bloom", "shuffle", "echo", "rewind", "whisper", "robot"};
    std::vector<ev> chord = {{0.0f, 48}, {0.0f, 55}, {0.0f, 64}, {8.0f, -48}, {8.0f, -55}, {8.0f, -64}};
    std::vector<ev> single = {{0.0f, 48}, {8.0f, -48}};
    std::vector<ev> phrase = {{0.0f, 50}, {0.0f, 57}, {2.0f, -50}, {2.0f, -57}, {2.4f, 53}, {2.4f, 60}, {4.0f, -53},
                              {4.0f, -60}, {4.2f, 45}, {4.2f, 64}, {6.5f, -45}, {6.5f, -64}};
    engine_params base;

    engine_params_default(&base);
    base.amp_attack_ms = 30.0f;
    base.amp_release_ms = 1500.0f;
    base.fx.reverb_mix = 0.0f;
    base.cutoff_hz = 20000.0f;

    for (int m = 0; m < ENGINE_ARP_COUNT; m++) {
        engine_params p = base;
        char name[64];

        p.arp.mode = m;
        p.arp.step_beats = 0.25f;
        p.arp.decay_ms = 600.0f;
        p.arp.width = m == ENGINE_ARP_SWEEP ? 2.0f : (m == ENGINE_ARP_RAIN ? 3.0f : 1.0f);
        snprintf(name, sizeof name, "arp_%s_single", arp_names[m]);
        render(name, p, NULL, single, 10.0f);
        snprintf(name, sizeof name, "arp_%s_chord", arp_names[m]);
        render(name, p, NULL, chord, 10.0f);
    }
    {
        engine_params p = base;
        p.arp.mode = ENGINE_ARP_UP;
        p.arp.bed = 0.3f;
        p.arp.human = 0.6f;
        p.arp.width = 2.0f;
        render("arp_up_bed_human", p, NULL, chord, 10.0f);
    }

    for (int m = 0; m < ARTIFACTS_MODE_COUNT; m++) {
        engine_params p = base;
        char name[64];

        p.amp_attack_ms = 300.0f;
        p.artifacts.mode = m;
        p.artifacts.amount = 1.0f;
        p.artifacts.hold_beats = 0.5f;
        p.artifacts.smooth = 0.0f;
        snprintf(name, sizeof name, "art_%s", art_names[m]);
        render(name, p, NULL, phrase, 10.0f);
    }
    {
        engine_params p = base;
        p.amp_attack_ms = 300.0f;
        render("art_dry", p, NULL, phrase, 10.0f);
    }
    {
        engine_params p = base;
        p.lfo[1].to_cutoff_oct = 2.0f;
        p.lfo[1].rate_hz = 2.0f;
        p.cutoff_hz = 1500.0f;
        p.lfo[0].to_pitch_semi = 0.3f;
        p.lfo[0].rate_hz = 5.0f;
        render("lfo2_cutoff", p, NULL, single, 6.0f);
    }
    {
        engine_params p = base;
        p.arp.decay_ms = 900.0f;
        render("switch_arp", p, NULL, single, 10.0f, 100.0, [](engine_params *q, float t) {
            q->arp.mode = ((int)(t / 0.7f)) % ENGINE_ARP_COUNT;
            q->arp.bed = ((int)(t / 1.1f)) % 2 ? 0.3f : 0.0f;
        });
        render("switch_art", p, NULL, single, 10.0f, 100.0, [](engine_params *q, float t) {
            q->artifacts.amount = 0.8f;
            q->artifacts.mode = ((int)(t / 0.9f)) % ARTIFACTS_MODE_COUNT;
            q->artifacts.hold_beats = ((int)(t / 1.7f)) % 2 ? 0.5f : 1.0f;
        });
        render("switch_arp_toggle", p, NULL, single, 10.0f, 100.0, [](engine_params *q, float t) {
            q->arp.mode = ((int)(t / 0.5f)) % 2 ? ENGINE_ARP_STRIKE : ENGINE_ARP_OFF;
        });
    }
    return 0;
}
