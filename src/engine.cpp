#include "engine.h"
#include "grana_util.h"

#include <assert.h>
#include <atomic>
#include <new>
#include <stdlib.h>
#include <string.h>
#include <thread>

#define ENGINE_SAMPLE_SLOTS 3
#define ENGINE_SUB_GAIN 0.3f          /* sine amplitude per channel at SUB 1: about the level of the partials */
#define ENGINE_SHIMMER_MAX_HZ 25.0f
#define ARP_ATTACK_S 0.004f           /* a struck partial rises in 4 ms: soft enough to never click */
#define ARP_KEEP 0.33f                /* a struck partial keeps a third of its drawn level difference, in dB */
#define ARP_MIX_S 0.02f               /* switching the arpeggio on or off crossfades in about 20 ms */
#define P SPECTRUM_PARTIALS
#define P4 (SPECTRUM_PARTIALS / 4)

/*
 * 4-wide float vector for the oscillator bank: NEON on Apple Silicon, SSE on
 * Intel, through the compiler's vector extension. Plain struct elsewhere.
 */
#if defined(__GNUC__) || defined(__clang__)
typedef float f4 __attribute__((vector_size(16)));
static inline float f4_sum(f4 v) { return (v[0] + v[1]) + (v[2] + v[3]); }
#else
struct f4 {
    float v[4];
    float &operator[](int i) { return v[i]; }
    float operator[](int i) const { return v[i]; }
};
static inline f4 operator+(f4 a, f4 b) { for (int i = 0; i < 4; i++) a.v[i] += b.v[i]; return a; }
static inline f4 operator-(f4 a, f4 b) { for (int i = 0; i < 4; i++) a.v[i] -= b.v[i]; return a; }
static inline f4 operator*(f4 a, f4 b) { for (int i = 0; i < 4; i++) a.v[i] *= b.v[i]; return a; }
static inline f4 &operator+=(f4 &a, f4 b) { return a = a + b; }
static inline float f4_sum(f4 v) { return (v[0] + v[1]) + (v[2] + v[3]); }
#endif

static_assert(SPECTRUM_PARTIALS % 4 == 0, "partials are processed four at a time");

/* shimmer per partial: upper partials glint deeper (weight) and faster (rate) */
static float shimmer_weight[P], shimmer_rate_scale[P];
static const int shimmer_tables_ready = [] {
    for (int k = 0; k < P; k++) {
        shimmer_weight[k] = 0.35f + 0.65f * fminf(1.0f, (float)k / 7.0f);
        shimmer_rate_scale[k] = sqrtf(1.0f + 0.5f * (float)k);
    }
    return 1;
}();

struct block_coefs {
    struct adsr_coefs amp, filter;
};

/* the two LFOs summed per destination, once per control block */
struct modulation {
    float cutoff_oct, position, pitch_semi, stretch, artifacts;
};

/* what the arpeggiator needs from the engine for one control block */
struct arp_block {
    const struct engine_arp_params *p;
    int tick;            /* a step starts in this block */
    double beats;        /* transport position */
    float step_s;        /* one step in seconds */
    float block_s;
    float step_frac;     /* steps per control block */
};

/* UI writes under a spin lock; the audio thread only ever try-locks. */
struct spectrum_mailbox {
    std::atomic<int> lock;
    int dirty;
    struct spectrum_table table;
};

struct sample_slot {
    float *data;
    int64_t length;
    float sample_rate;
    int root_note;
};

struct voice {
    int active;
    int gate;
    int note;
    uint64_t age;
    float velocity;
    float freq;            /* note frequency, glided */

    float osc_c[P], osc_s[P];   /* oscillator state: cos and sin of the phase */
    float amp[P];
    float damping[P];
    float detune[P];
    float beat[P];
    float pan[P];
    uint32_t shimmer_phase[P];   /* fixed point: wraps for free */
    float shimmer_speed[P];
    float sub_c, sub_s, sub_amp;   /* SUB oscillator: phasor and current amplitude */

    /* harmonic arpeggiator */
    float arp_level[P];       /* strike envelope 0..1 */
    float arp_accent[P];      /* level of the current strike (HUMAN) */
    float arp_wait[P];        /* seconds until a scheduled strike, < 0 = none */
    float arp_wait_accent[P];
    uint8_t arp_rising[P];
    int arp_pos;              /* steps taken since the note started */
    int arp_fire;             /* strike on the next block (note on) */
    double arp_start_beats;
    float arp_sweep;          /* SWEEP position in steps */
    float arp_mix;            /* 0 = plain partials, 1 = arpeggio */
    float arp_free[P];        /* 1 = outside the region: the arpeggio leaves the partial alone (crossfaded) */

    struct adsr amp_env, filter_env;
    struct svf filter_l, filter_r, filter_l2, filter_r2;
    struct granular_voice granular;
    uint32_t rng;
};

struct engine {
    float sample_rate;
    double bpm;
    double host_ppq;       /* song position in beats, advanced between host updates */
    int host_playing;
    double free_beats;     /* never resets: stutter grid when the host is stopped */
    float bend;
    float last_freq;
    int held[16];          /* mono modes: keys held, oldest first */
    int held_count;
    float volume;
    uint64_t note_counter;

    struct engine_params params;

    struct spectrum_table table;
    struct spectrum_mailbox mailbox;
    /* the table rendered once per control block, shared by all voices, only when it or the shaping changed */
    float table_lr[P];
    float table_gain[P];
    int table_dirty;
    struct spectrum_params table_last_sp;

    struct voice voices[ENGINE_VOICES];
    struct lfo lfo[ENGINE_LFOS];

    /* arpeggiator: the audible partials from low to high, and how much a strike may lift each one */
    int arp_order[P];
    int arp_count;
    uint8_t arp_in[P];        /* partial lies inside the drawn region */
    float arp_boost[P];
    int64_t arp_step_index;
    struct artifacts artifacts;
    struct fx fx;
    float *live_pool;

    /* triple buffer: the UI always writes the slot that is neither published nor in use */
    struct sample_slot sample[ENGINE_SAMPLE_SLOTS];
    std::atomic<int> sample_published;
    std::atomic<int> sample_in_use;

    std::atomic<float> partial_view[P];
    std::atomic<float> arp_view[P];
};

void engine_params_default(struct engine_params *p)
{
    memset(p, 0, sizeof *p);

    p->spectrum.count = (float)SPECTRUM_PARTIALS;
    p->spectrum.sieve = 1;
    p->spectrum.shimmer_rate = 1.0f;
    p->spectrum.spread = 0.5f;
    p->spectrum.detune_cents = 3.0f;
    p->spectrum_level = 0.8f;
    p->sub_octave = 1;

    p->granular.source = GRANULAR_SOURCE_LIVE;
    p->granular.position = 0.1f;
    p->granular.scan = 1.0f;
    p->granular.size_ms = 220.0f;
    p->granular.density = 22.0f;
    p->granular.spray = 0.1f;
    p->granular.jitter = 0.2f;
    p->granular.width = 0.5f;

    p->filter_type = ENGINE_FILTER_LOW;
    p->cutoff_hz = 20000.0f;
    p->resonance = 0.1f;

    p->bend_range_semi = 2.0f;

    /* pad-friendly defaults, from the prototype */
    p->amp_attack_ms = 250.0f;
    p->amp_decay_ms = 1000.0f;
    p->amp_sustain = 1.0f;
    p->amp_release_ms = 2200.0f;
    p->velocity_amount = 0.4f;
    p->filter_attack_ms = 300.0f;
    p->filter_decay_ms = 1500.0f;
    p->filter_sustain = 0.4f;
    p->filter_release_ms = 1500.0f;

    for (int i = 0; i < ENGINE_LFOS; i++) {
        p->lfo[i].shape = LFO_SINE;
        p->lfo[i].rate_hz = 0.3f;
    }

    p->arp.mode = ENGINE_ARP_OFF;
    p->arp.step_beats = 0.25f;
    p->arp.decay_ms = 600.0f;
    p->arp.width = 1.0f;
    p->arp.low_oct = ENGINE_ARP_LOW_OPEN;
    p->arp.high_oct = ENGINE_ARP_HIGH_OPEN;

    p->artifacts.order = 10;
    p->artifacts.hold_beats = 0.25f;
    p->artifacts.smooth = 0.5f;

    fx_params_default(&p->fx);
    p->volume_db = -1.5f;
}

void engine_destroy(struct engine *e)
{
    if (!e)
        return;

    free(e->live_pool);
    for (int s = 0; s < ENGINE_SAMPLE_SLOTS; s++)
        free(e->sample[s].data);
    artifacts_free(&e->artifacts);
    fx_free(&e->fx);
    delete e;
}

static void engine_default_table(struct engine *e)
{
    /* soft saw */
    spectrum_table_init_saw(&e->table);
    for (int k = 0; k < P; k++)
        e->table.amp[k] /= sqrtf((float)(k + 1));
}

struct engine *engine_create(float sample_rate)
{
    struct engine *e = new (std::nothrow) engine();   /* value-initialised: all zero */

    if (!e)
        return NULL;

    sine_table_init();
    e->sample_rate = sample_rate;
    e->bpm = 120.0;
    e->volume = 0.0f;
    engine_params_default(&e->params);
    for (int k = 0; k < P; k++)
        e->arp_in[k] = 1;
    engine_default_table(e);
    e->table_dirty = 1;

    e->live_pool = (float *)calloc((size_t)ENGINE_VOICES * GRANULAR_LIVE_SIZE, sizeof(float));
    if (!e->live_pool)
        goto fail;

    for (int s = 0; s < ENGINE_SAMPLE_SLOTS; s++) {
        e->sample[s].data = (float *)calloc(ENGINE_SAMPLE_MAX, sizeof(float));
        if (!e->sample[s].data)
            goto fail;
        e->sample[s].root_note = 60;
    }

    if (artifacts_init(&e->artifacts, sample_rate) != 0)
        goto fail;
    if (fx_init(&e->fx, sample_rate) != 0)
        goto fail;

    for (int v = 0; v < ENGINE_VOICES; v++) {
        e->voices[v].granular.live = e->live_pool + (size_t)v * GRANULAR_LIVE_SIZE;
        e->voices[v].rng = 0x2545f491u + 7919u * (uint32_t)v;
    }
    e->lfo[0].rng = 0x6d2b79f5u;
    e->lfo[1].rng = 0x1b873593u;
    e->arp_step_index = INT64_MIN;
    return e;

fail:
    engine_destroy(e);
    return NULL;
}

void engine_set_params(struct engine *e, const struct engine_params *p)
{
    e->params = *p;
}

void engine_set_transport(struct engine *e, double bpm, double ppq_position, int playing)
{
    if (bpm > 1.0)
        e->bpm = bpm;
    e->host_ppq = ppq_position;
    e->host_playing = playing;
}

void engine_set_tempo(struct engine *e, double bpm)
{
    if (bpm > 1.0)
        e->bpm = bpm;
}

void engine_pitch_bend(struct engine *e, float bend)
{
    e->bend = clampf(bend, -1.0f, 1.0f);
}

int engine_latency(const struct engine *e)
{
    return artifacts_latency(&e->artifacts);
}

static float engine_note_freq(int note)
{
    return 440.0f * exp2f(((float)note - 69.0f) / 12.0f);
}

/* free voice first, then the oldest released one, then the oldest held one */
static struct voice *engine_pick_voice(struct engine *e)
{
    struct voice *best = NULL;

    for (int i = 0; i < ENGINE_VOICES; i++) {
        if (!e->voices[i].active)
            return &e->voices[i];
    }
    for (int i = 0; i < ENGINE_VOICES; i++) {
        struct voice *v = &e->voices[i];

        if (!best || v->gate < best->gate || (v->gate == best->gate && v->age < best->age))
            best = v;
    }
    return best;
}

static void held_remove(struct engine *e, int note)
{
    int j = 0;

    for (int i = 0; i < e->held_count; i++)
        if (e->held[i] != note)
            e->held[j++] = e->held[i];
    e->held_count = j;
}

static struct voice *engine_newest_voice(struct engine *e)
{
    struct voice *best = NULL;

    for (int i = 0; i < ENGINE_VOICES; i++) {
        struct voice *v = &e->voices[i];

        if (v->active && (!best || v->age > best->age))
            best = v;
    }
    return best;
}

static void voice_start(struct engine *e, struct voice *v, int note, float velocity);

void engine_note_on(struct engine *e, int note, float velocity)
{
    int mode = e->params.voice_mode;

    if (mode == ENGINE_VOICE_MONO || mode == ENGINE_VOICE_LEGATO) {
        struct voice *v = engine_newest_voice(e);

        held_remove(e, note);
        if (e->held_count == (int)(sizeof e->held / sizeof e->held[0]))
            held_remove(e, e->held[0]);
        e->held[e->held_count++] = note;

        /* one voice: the others (left over from poly) are released */
        for (int i = 0; i < ENGINE_VOICES; i++) {
            struct voice *o = &e->voices[i];

            if (o != v && o->gate) {
                o->gate = 0;
                adsr_gate_off(&o->amp_env);
                adsr_gate_off(&o->filter_env);
            }
        }
        if (v && v->gate && mode == ENGINE_VOICE_LEGATO) {
            /* legato: only the pitch moves, from where it is */
            v->note = note;
            e->last_freq = engine_note_freq(note);
            return;
        }
        voice_start(e, v ? v : engine_pick_voice(e), note, velocity);
        return;
    }
    e->held_count = 0;
    voice_start(e, engine_pick_voice(e), note, velocity);
}

static void voice_start(struct engine *e, struct voice *v, int note, float velocity)
{
    int was_active;
    float freq = engine_note_freq(note);

    was_active = v->active;
    v->note = note;
    v->velocity = clampf(velocity, 0.0f, 1.0f);
    v->gate = 1;
    v->active = 1;
    v->age = ++e->note_counter;
    v->arp_pos = 0;
    v->arp_fire = 1;
    v->arp_sweep = 0.0f;
    v->arp_start_beats = e->host_playing ? e->host_ppq : e->free_beats;
    if (e->params.glide_ms > 0.0f && was_active && e->params.voice_mode != ENGINE_VOICE_POLY)
        ;   /* the mono voice glides on from wherever its pitch is now */
    else
        v->freq = e->params.glide_ms > 0.0f && e->last_freq > 0.0f ? e->last_freq : freq;
    e->last_freq = freq;

    for (int k = 0; k < P; k++) {
        /* a stolen voice keeps phase and amplitude, so the new note ramps in without a click */
        if (!was_active) {
            float phase = rng_unit(&v->rng);

            v->osc_c[k] = sine_lookup(phase + 0.25f);
            v->osc_s[k] = sine_lookup(phase);
            v->amp[k] = 0.0f;
        }
        v->damping[k] = 1.0f;
        v->detune[k] = rng_bipolar(&v->rng);
        v->beat[k] = rng_bipolar(&v->rng);
        v->pan[k] = rng_bipolar(&v->rng);
        v->shimmer_phase[k] = rng_next(&v->rng);
        v->shimmer_speed[k] = 0.5f + rng_unit(&v->rng);
    }

    if (!was_active) {
        v->sub_c = 1.0f;   /* starts at a zero crossing */
        v->sub_s = 0.0f;
        v->sub_amp = 0.0f;
        v->arp_mix = e->params.arp.mode != ENGINE_ARP_OFF ? 1.0f : 0.0f;
        for (int k = 0; k < P; k++) {
            v->arp_level[k] = 0.0f;
            v->arp_accent[k] = 0.0f;
            v->arp_wait[k] = -1.0f;
            v->arp_rising[k] = 0;
            v->arp_free[k] = e->arp_in[k] ? 0.0f : 1.0f;
        }
        v->amp_env = adsr{};
        v->filter_env = adsr{};
        v->filter_l = svf{};
        v->filter_r = svf{};
        v->filter_l2 = svf{};
        v->filter_r2 = svf{};
    }
    adsr_gate_on(&v->amp_env);
    adsr_gate_on(&v->filter_env);
    granular_voice_note_on(&v->granular, rng_next(&v->rng) | 1u);
}

void engine_note_off(struct engine *e, int note)
{
    if (e->params.voice_mode == ENGINE_VOICE_MONO || e->params.voice_mode == ENGINE_VOICE_LEGATO) {
        held_remove(e, note);
        if (e->held_count > 0) {
            /* back to the last key still held, without a new attack */
            for (int i = 0; i < ENGINE_VOICES; i++) {
                struct voice *v = &e->voices[i];

                if (v->active && v->gate && v->note == note) {
                    v->note = e->held[e->held_count - 1];
                    e->last_freq = engine_note_freq(v->note);
                }
            }
            return;
        }
    }
    for (int i = 0; i < ENGINE_VOICES; i++) {
        struct voice *v = &e->voices[i];

        if (!v->active || !v->gate || v->note != note)
            continue;
        v->gate = 0;
        adsr_gate_off(&v->amp_env);
        adsr_gate_off(&v->filter_env);
    }
}

void engine_all_notes_off(struct engine *e)
{
    e->held_count = 0;
    for (int i = 0; i < ENGINE_VOICES; i++) {
        struct voice *v = &e->voices[i];

        v->gate = 0;
        adsr_gate_off(&v->amp_env);
        adsr_gate_off(&v->filter_env);
    }
}

void engine_publish_table(struct engine *e, const struct spectrum_table *t)
{
    struct spectrum_mailbox *m = &e->mailbox;

    while (m->lock.exchange(1, std::memory_order_acquire))
        std::this_thread::yield();
    m->table = *t;
    m->dirty = 1;
    m->lock.store(0, std::memory_order_release);
}

int64_t engine_publish_sample(struct engine *e, const float *mono, int64_t length, float sample_rate, int root_note)
{
    int published = e->sample_published.load(std::memory_order_acquire);
    int in_use = e->sample_in_use.load(std::memory_order_acquire);
    int target = 0;
    struct sample_slot *s;

    /* the audio thread only ever moves in_use to published, so this slot stays untouched */
    while (target == published || target == in_use)
        target++;
    assert(target < ENGINE_SAMPLE_SLOTS);

    if (length > ENGINE_SAMPLE_MAX)
        length = ENGINE_SAMPLE_MAX;
    if (length < 0)
        length = 0;

    s = &e->sample[target];
    memcpy(s->data, mono, (size_t)length * sizeof(float));
    s->length = length;
    s->sample_rate = sample_rate;
    s->root_note = root_note;
    e->sample_published.store(target, std::memory_order_release);
    return length;
}

void engine_read_partials(struct engine *e, float *gain_out)
{
    for (int k = 0; k < P; k++)
        gain_out[k] = e->partial_view[k].load(std::memory_order_relaxed);
}

void engine_read_arp(struct engine *e, float *level_out)
{
    for (int k = 0; k < P; k++)
        level_out[k] = e->arp_view[k].load(std::memory_order_relaxed);
}

static void engine_poll_messages(struct engine *e)
{
    int published;

    {
        struct spectrum_mailbox *m = &e->mailbox;

        if (!m->lock.exchange(1, std::memory_order_acquire)) {
            if (m->dirty) {
                e->table = m->table;
                e->table_dirty = 1;
                m->dirty = 0;
            }
            m->lock.store(0, std::memory_order_release);
        }
    }

    published = e->sample_published.load(std::memory_order_acquire);
    if (published != e->sample_in_use.load(std::memory_order_relaxed)) {
        e->sample_in_use.store(published, std::memory_order_release);
        for (int v = 0; v < ENGINE_VOICES; v++)
            granular_voice_kill_grains(&e->voices[v].granular);
    }
}

static struct granular_sample engine_current_sample(struct engine *e, int note)
{
    const struct sample_slot *s = &e->sample[e->sample_in_use.load(std::memory_order_relaxed)];
    struct granular_sample out;

    out.data = s->length > 1 ? s->data : NULL;
    out.length = s->length;
    out.rate_ratio = s->sample_rate > 0.0f ? s->sample_rate / e->sample_rate : 1.0f;
    out.pitch_ratio = exp2f((float)(note - s->root_note) / 12.0f);
    return out;
}

/* the drawn table as this voice plays it: silent partials that finished fading are skipped */
static void voice_table(struct engine *e, const struct voice *v, float *ratio_out, float *gain_out)
{
    for (int k = 0; k < P; k++) {
        float g = e->table_gain[k];

        gain_out[k] = g;
        ratio_out[k] = g > 0.0f || v->amp[k] > 0.0f ? exp2f(e->table_lr[k]) : 1.0f;
    }
}

/*
 * Oscillator bank. Each partial is a rotating phasor (cos, sin) multiplied by a
 * per-block rotation: 4 multiplies and 2 adds per sample, no table lookups, and
 * four partials at a time in SIMD. Only audible partials are packed and run.
 */
static void voice_render_partials(struct engine *e, struct voice *v, const float *ratio, const float *gain,
                                  float f0, float *out_l, float *out_r, int n)
{
    const struct spectrum_params *sp = &e->params.spectrum;
    float sr = e->sample_rate;
    float inv_sr = 1.0f / sr;
    float inv_n = 1.0f / (float)n;
    float block_s = (float)n * inv_sr;
    float aa_hi = 0.45f * sr, aa_lo = 0.40f * sr;
    float spread = clampf(sp->spread, 0.0f, 1.0f);
    /* square root: the first half of the knob already glints clearly */
    float shimmer = sqrtf(clampf(sp->shimmer, 0.0f, 1.0f));
    float detune = sp->detune_cents * (1.0f / 1200.0f);
    f4 C[P4], S[P4], RC[P4], RS[P4], AL[P4], AR[P4], DL[P4], DR[P4];
    f4 acc_l[ENGINE_CONTROL_BLOCK], acc_r[ENGINE_CONTROL_BLOCK];
    int index[P];
    int m = 0, groups;

    for (int k = 0; k < P; k++) {
        float amp, target, freq, angle, gl, gr, c, s, norm, cycles, pan;
        int g, lane;

        /* silent partial, already faded out: nothing to compute */
        if (gain[k] == 0.0f && v->amp[k] == 0.0f)
            continue;

        freq = f0 * ratio[k] + sp->shift_hz + sp->beat_hz * v->beat[k];
        if (detune != 0.0f)
            freq *= exp2f(detune * v->detune[k]);
        target = gain[k] * clampf((aa_hi - fabsf(freq)) / (aa_hi - aa_lo), 0.0f, 1.0f);

        /* damping: partial at ratio r fades in damping_s / (r - 1), the fundamental never */
        if (sp->damping_s > 0.0f && ratio[k] > 1.0f)
            v->damping[k] *= expf(-block_s * (ratio[k] - 1.0f) / sp->damping_s);
        target *= v->damping[k];

        /*
         * Shimmer: every partial glints on its own clock. A glint is s^3 of a slow sine, scaled to a
         * mean square of 1, so the average power stays put while the peaks reach +6 dB. The upper
         * partials glint deeper and faster than the low ones (light on water), and each glint also
         * swings the partial across the stereo field.
         */
        pan = spread * v->pan[k];
        if (shimmer > 0.0f) {
            float depth = shimmer * shimmer_weight[k];
            float rate = fminf(sp->shimmer_rate * v->shimmer_speed[k] * shimmer_rate_scale[k], ENGINE_SHIMMER_MAX_HZ);
            float glint;

            v->shimmer_phase[k] += phase_increment(rate * block_s);
            glint = 0.5f * (1.0f + sine_lookup_fixed(v->shimmer_phase[k]));
            glint = glint * glint * glint * 2.105f;   /* 1 / sqrt(E[s^6]) = 1 / 0.475 */
            target *= 1.0f + depth * (glint - 1.0f);
            pan = clampf(pan + 0.6f * depth * sine_lookup_fixed(v->shimmer_phase[k] + 0x40000000u), -1.0f, 1.0f);
        }

        amp = v->amp[k];
        v->amp[k] = target < 1e-6f ? 0.0f : target;

        angle = (pan + 1.0f) * 0.125f;
        gl = sine_lookup(angle + 0.25f);
        gr = sine_lookup(angle);

        /* keep the phasor on the unit circle: one Newton step per block is plenty */
        c = v->osc_c[k];
        s = v->osc_s[k];
        norm = 1.5f - 0.5f * (c * c + s * s);
        cycles = freq * inv_sr;

        g = m >> 2;
        lane = m & 3;
        C[g][lane] = c * norm;
        S[g][lane] = s * norm;
        RC[g][lane] = sine_lookup(cycles + 0.25f);
        RS[g][lane] = sine_lookup(cycles);
        AL[g][lane] = amp * gl;
        AR[g][lane] = amp * gr;
        DL[g][lane] = (target - amp) * gl * inv_n;
        DR[g][lane] = (target - amp) * gr * inv_n;
        index[m++] = k;
    }
    if (m == 0)
        return;

    groups = (m + 3) >> 2;
    for (int j = m; j < groups * 4; j++) {
        int g = j >> 2, lane = j & 3;

        C[g][lane] = 1.0f;
        S[g][lane] = RS[g][lane] = AL[g][lane] = AR[g][lane] = DL[g][lane] = DR[g][lane] = 0.0f;
        RC[g][lane] = 1.0f;
    }

    for (int i = 0; i < n; i++) {
        acc_l[i] = AL[0] - AL[0];   /* zero, without needing a splat constructor */
        acc_r[i] = acc_l[i];
    }

    for (int g = 0; g < groups; g++) {
        f4 c = C[g], s = S[g], rc = RC[g], rs = RS[g];
        f4 al = AL[g], ar = AR[g], dl = DL[g], dr = DR[g];

        for (int i = 0; i < n; i++) {
            f4 nc = c * rc - s * rs;

            acc_l[i] += al * s;
            acc_r[i] += ar * s;
            s = c * rs + s * rc;
            c = nc;
            al += dl;
            ar += dr;
        }
        C[g] = c;
        S[g] = s;
    }

    for (int i = 0; i < n; i++) {
        out_l[i] += f4_sum(acc_l[i]);
        out_r[i] += f4_sum(acc_r[i]);
    }
    for (int j = 0; j < m; j++) {
        v->osc_c[index[j]] = C[j >> 2][j & 3];
        v->osc_s[index[j]] = S[j >> 2][j & 3];
    }
}


/* ---- harmonic arpeggiator --------------------------------------------------------------------- */

/*
 * The audible partials sorted from low to high, and how loud a strike makes each one. A struck partial
 * keeps a third of its drawn level difference in dB (so the drawing still shapes the arpeggio, but quiet
 * partials are heard) and the strikes are scaled so the loudest moment of a step is about as loud as the full sound:
 * one partial alone at the level of the whole spectrum, WIDTH partials sharing it, and STRUM / STRIKE /
 * SWEEP with all the partials they light at once summing to it.
 */
static void engine_arp_prepare(struct engine *e, const struct engine_arp_params *ap, float step_s)
{
    float energy = 0.0f, gmax = 0.0f, flat_energy = 0.0f, scale, lift;
    float ring_s = ARP_ATTACK_S / 3.0f + fmaxf(ap->decay_ms, 1.0f) * 0.001f / 13.8f;   /* mean square of a strike */
    float width = clampf(ap->width, 1.0f, 8.0f);
    int n = 0;

    /* off: voices that still fade out keep the order and lifts they were struck with */
    if (ap->mode <= ENGINE_ARP_OFF || ap->mode >= ENGINE_ARP_COUNT)
        return;

    for (int k = 0; k < P; k++) {
        float g = e->table_gain[k];
        float lr = e->table_lr[k];

        /* only the region is arpeggiated, and only the region sets the level of the strikes */
        e->arp_in[k] = (ap->low_oct <= ENGINE_ARP_LOW_OPEN || lr >= ap->low_oct - 1e-4f)
                    && (ap->high_oct >= ENGINE_ARP_HIGH_OPEN || lr <= ap->high_oct + 1e-4f);
        if (g <= 0.0f || !e->arp_in[k])
            continue;
        energy += g * g;
        gmax = fmaxf(gmax, g);
        /* insertion by pitch */
        int j = n++;
        while (j > 0 && e->table_lr[e->arp_order[j - 1]] > e->table_lr[k]) {
            e->arp_order[j] = e->arp_order[j - 1];
            j--;
        }
        e->arp_order[j] = k;
    }
    e->arp_count = n;
    if (n == 0)
        return;

    for (int k = 0; k < P; k++)
        if (e->table_gain[k] > 0.0f && e->arp_in[k])
            flat_energy += powf(e->table_gain[k] / gmax, 2.0f * ARP_KEEP);

    /*
     * Short strikes of a few partials on a slow grid leave gaps: lift them a little (up to +6 dB), so their
     * peaks meet the peaks of the full sound. Long rings overlap: no lift.
     */
    lift = 1.0f / sqrtf(fmaxf(ring_s / step_s, 1e-4f));
    switch (ap->mode) {
    case ENGINE_ARP_STRUM:
    case ENGINE_ARP_STRIKE:
        scale = sqrtf(energy / flat_energy);
        break;
    case ENGINE_ARP_SWEEP:
        scale = sqrtf(energy);   /* evened out as the spotlight moves, see voice_arp */
        break;
    default:
        scale = sqrtf(energy / width) * clampf(lift, 1.0f, 2.0f);
        break;
    }
    for (int k = 0; k < P; k++) {
        float g = e->table_gain[k];

        e->arp_boost[k] = g > 0.0f && e->arp_in[k] ? scale * powf(g / gmax, ARP_KEEP) / g : 0.0f;
    }
}

/*
 * Schedule a strike of partial k after delay seconds (HUMAN adds a little lateness and a random accent).
 * The strike keeps the lift it was struck with, so changing the mode never jolts a partial that still rings.
 */
static void arp_strike(struct engine *e, struct voice *v, const struct arp_block *ab, int k, float delay,
                       int humanise_time)
{
    float human = clampf(ab->p->human, 0.0f, 1.0f);
    float accent = (1.0f - 0.6f * human * rng_unit(&v->rng)) * e->arp_boost[k];

    if (humanise_time)
        delay += human * rng_unit(&v->rng) * fminf(0.25f * ab->step_s, 0.04f);
    if (delay <= 0.0f) {
        v->arp_rising[k] = 1;
        v->arp_accent[k] = accent;
        v->arp_wait[k] = -1.0f;
    } else {
        v->arp_wait[k] = delay;
        v->arp_wait_accent[k] = accent;
    }
}

/* one step of the pattern */
static void arp_step(struct engine *e, struct voice *v, const struct arp_block *ab)
{
    const int *order = e->arp_order;
    int n = e->arp_count;
    int width = (int)lroundf(clampf(ab->p->width, 1.0f, 8.0f));
    int pos = v->arp_pos++;

    switch (ab->p->mode) {
    case ENGINE_ARP_UP:
        for (int w = 0; w < width && w < n; w++)
            arp_strike(e, v, ab, order[(pos + w) % n], 0.0f, 1);
        break;
    case ENGINE_ARP_DOWN:
        for (int w = 0; w < width && w < n; w++)
            arp_strike(e, v, ab, order[n - 1 - (pos + w) % n], 0.0f, 1);
        break;
    case ENGINE_ARP_UPDOWN: {
        int period = n > 1 ? 2 * (n - 1) : 1;
        int q = pos % period;
        int rank = q < n ? q : period - q;
        int dir = q < n - 1 ? 1 : -1;

        for (int w = 0; w < width && w < n; w++) {
            int r = rank + dir * w;

            if (r < 0 || r >= n)
                break;
            arp_strike(e, v, ab, order[r], 0.0f, 1);
        }
        break;
    }
    case ENGINE_ARP_RANDOM:
        for (int w = 0; w < width && w < n; w++)
            arp_strike(e, v, ab, order[rng_next(&v->rng) % (uint32_t)n], 0.0f, 1);
        break;
    case ENGINE_ARP_STRUM: {
        /* WIDTH 1 = a quick strum (1/8 of the step), 8 = spread over the whole step; down, then up */
        float span = ab->step_s * (float)width / 8.0f;
        int up = (pos & 1) == 0;

        for (int i = 0; i < n; i++)
            arp_strike(e, v, ab, order[up ? i : n - 1 - i], span * (float)i / (float)n, 1);
        break;
    }
    case ENGINE_ARP_STRIKE:
        for (int i = 0; i < n; i++)
            arp_strike(e, v, ab, order[i], 0.0f, 1);
        break;
    case ENGINE_ARP_RAIN: {
        float chance = fminf(1.0f, (float)width / (float)n);

        for (int i = 0; i < n; i++) {
            if (rng_unit(&v->rng) < chance)
                arp_strike(e, v, ab, order[i], rng_unit(&v->rng) * ab->step_s, 0);
        }
        break;
    }
    default:
        break;
    }
}

/* the arpeggiator's gain on every partial of this voice, for one control block; 0 = leave the gains alone */
static int voice_arp(struct engine *e, struct voice *v, const struct arp_block *ab, float *factor)
{
    const struct engine_arp_params *ap = ab->p;
    int on = ap->mode > ENGINE_ARP_OFF && ap->mode < ENGINE_ARP_COUNT;
    float mix_step = ab->block_s / ARP_MIX_S;
    float bed = clampf(ap->bed, 0.0f, 1.0f);
    float rise = ab->block_s / ARP_ATTACK_S;
    float decay_s = fmaxf(ap->decay_ms, 1.0f) * 0.001f;
    int n = e->arp_count;

    if (on && v->arp_mix <= 0.0f) {
        /* switched on while the note plays: strike now, no gap until the next step */
        v->arp_fire = 1;
        v->arp_start_beats = ab->beats;
    }
    v->arp_mix = on ? fminf(1.0f, v->arp_mix + mix_step) : fmaxf(0.0f, v->arp_mix - mix_step);
    if (v->arp_mix <= 0.0f) {
        /* fully off: forget the strikes, the next switch-on starts clean */
        for (int k = 0; k < P; k++) {
            v->arp_level[k] = 0.0f;
            v->arp_wait[k] = -1.0f;
            v->arp_rising[k] = 0;
            v->arp_free[k] = e->arp_in[k] ? 0.0f : 1.0f;
        }
        v->arp_fire = 0;
        return 0;
    }

    if (on) {
        int fire = v->arp_fire;

        /* a grid step right after the note started would double its first strike */
        if (ab->tick && !fire && ab->beats - v->arp_start_beats >= 0.25 * ap->step_beats)
            fire = 1;
        v->arp_fire = 0;
        if (fire)
            arp_step(e, v, ab);
    }

    if (ap->mode == ENGINE_ARP_SWEEP) {
        /* a gaussian spotlight, one partial per step, back and forth */
        float sigma = 0.5f * clampf(ap->width, 1.0f, 8.0f);
        float span = (float)(n > 1 ? n - 1 : 1);
        float q, centre;

        v->arp_sweep = fmodf(v->arp_sweep + ab->step_frac, 2.0f * span);
        q = v->arp_sweep;
        centre = q <= span ? q : 2.0f * span - q;
        float lit = 0.0f, even;

        for (int i = 0; i < n; i++) {
            float d = ((float)i - centre) / sigma;
            int k = e->arp_order[i];
            float a = e->table_gain[k] * e->arp_boost[k];

            v->arp_level[k] = expf(-0.5f * d * d);
            v->arp_rising[k] = 0;
            v->arp_wait[k] = -1.0f;
            lit += a * a * v->arp_level[k] * v->arp_level[k];
        }
        /* keep the loudness of the full sound wherever the spotlight is, minus a third of the difference */
        {
            float energy = 0.0f;

            for (int i = 0; i < n; i++)
                energy += e->table_gain[e->arp_order[i]] * e->table_gain[e->arp_order[i]];
            even = clampf(powf(energy / fmaxf(lit, 1e-12f), 0.33f), 0.25f, 4.0f);
        }
        for (int i = 0; i < n; i++)
            v->arp_accent[e->arp_order[i]] = even * e->arp_boost[e->arp_order[i]];
    } else {
        for (int k = 0; k < P; k++) {
            float t60 = decay_s;

            if (v->arp_wait[k] >= 0.0f) {
                v->arp_wait[k] -= ab->block_s;
                if (v->arp_wait[k] < 0.0f) {
                    v->arp_rising[k] = 1;
                    v->arp_accent[k] = v->arp_wait_accent[k];
                }
            }
            if (v->arp_rising[k]) {
                v->arp_level[k] += rise;
                if (v->arp_level[k] >= 1.0f) {
                    v->arp_level[k] = 1.0f;
                    v->arp_rising[k] = 0;
                }
                continue;
            }
            /* STRIKE: upper partials ring shorter, like a struck bar */
            if (ap->mode == ENGINE_ARP_STRIKE)
                t60 /= sqrtf(fmaxf(1.0f, exp2f(e->table_lr[k])));
            v->arp_level[k] *= expf(-6.9078f * ab->block_s / t60);
            if (v->arp_level[k] < 1e-5f)
                v->arp_level[k] = 0.0f;
        }
    }

    for (int k = 0; k < P; k++) {
        float f = bed + (1.0f - bed) * v->arp_accent[k] * v->arp_level[k];
        float free = v->arp_free[k];

        /* a partial that leaves or enters the region crossfades in about 20 ms */
        v->arp_free[k] = e->arp_in[k] ? fmaxf(0.0f, free - mix_step) : fminf(1.0f, free + mix_step);
        f = free + (1.0f - free) * f;
        factor[k] = 1.0f + v->arp_mix * (f - 1.0f);
    }
    return 1;
}

/*
 * SUB: a sine one or two octaves under the note. It sits exactly where a partial of ratio 1/2 or
 * 1/4 would sit, so it bends with STRETCH (and the LFO on it) and moves with SHIFT, and it follows
 * pitch, glide and bend through f0. Nothing below 12 Hz: no DC, no woofer pumping.
 * Returns 0 when silent (out untouched).
 */
static int voice_render_sub(struct engine *e, struct voice *v, float f0, const struct modulation *mod, float *out, int n)
{
    const struct engine_params *p = &e->params;
    float sr = e->sample_rate;
    float stretch = clampf(p->spectrum.stretch + mod->stretch, -1.0f, 1.0f);
    float octaves = p->sub_octave >= 2 ? 2.0f : 1.0f;
    float freq = f0 * exp2f(-octaves * (1.0f + 0.25f * stretch)) + p->spectrum.shift_hz;
    float af = fabsf(freq);
    float target = clampf(p->sub_level, 0.0f, 1.0f) * ENGINE_SUB_GAIN;
    float amp = v->sub_amp, step, c, s, rc, rs, norm, cycles;

    target *= clampf((af - 12.0f) * (1.0f / 12.0f), 0.0f, 1.0f);
    target *= clampf((0.45f * sr - af) / (0.05f * sr), 0.0f, 1.0f);
    if (target < 1e-6f)
        target = 0.0f;
    if (target == 0.0f && amp == 0.0f)
        return 0;

    cycles = freq / sr;
    rc = sine_lookup(cycles + 0.25f);
    rs = sine_lookup(cycles);
    norm = 1.5f - 0.5f * (v->sub_c * v->sub_c + v->sub_s * v->sub_s);
    c = v->sub_c * norm;
    s = v->sub_s * norm;
    step = (target - amp) / (float)n;
    for (int i = 0; i < n; i++) {
        float nc = c * rc - s * rs;

        out[i] = amp * s;
        s = c * rs + s * rc;
        c = nc;
        amp += step;
    }
    v->sub_c = c;
    v->sub_s = s;
    v->sub_amp = target;
    return 1;
}

static void voice_render(struct engine *e, struct voice *v, const struct granular_params *gp,
                         const struct block_coefs *bc, const struct modulation *mod, const struct arp_block *ab,
                         float *view, float *arp_view, float *out_l, float *out_r, int n)
{
    const struct engine_params *p = &e->params;
    float sr = e->sample_rate;
    float ratio[P], gain[P], arp[P];
    float add_l[ENGINE_CONTROL_BLOCK] = {0}, add_r[ENGINE_CONTROL_BLOCK] = {0};
    float grain_l[ENGINE_CONTROL_BLOCK] = {0}, grain_r[ENGINE_CONTROL_BLOCK] = {0};
    float sub[ENGINE_CONTROL_BLOCK] = {0};
    float mono[ENGINE_CONTROL_BLOCK];
    float note_freq = engine_note_freq(v->note);
    float offset_semi, f0, fenv = 0.0f, cutoff, vel_gain;
    float drive_gain = 1.0f + 15.0f * p->drive * p->drive;
    float drive_comp = 1.0f / sqrtf(drive_gain);
    int low24 = p->filter_type == ENGINE_FILTER_LOW24;
    int svf_mode;
    struct svf_coefs svf_coefs;

    voice_table(e, v, ratio, gain);
    if (voice_arp(e, v, ab, arp)) {
        for (int k = 0; k < P; k++)
            gain[k] *= arp[k];
    }
    if (view)
        memcpy(view, gain, sizeof gain);
    if (arp_view) {
        for (int k = 0; k < P; k++)
            arp_view[k] = e->table_gain[k] > 0.0f ? v->arp_mix * v->arp_level[k] : 0.0f;
    }

    if (p->glide_ms > 0.0f) {
        float coef = expf(-(float)n / (p->glide_ms * 0.001f * sr));
        v->freq = note_freq * powf(v->freq / note_freq, coef);
    } else {
        v->freq = note_freq;
    }
    offset_semi = p->coarse_semi + p->fine_cents / 100.0f + e->bend * p->bend_range_semi
                + mod->pitch_semi;
    f0 = v->freq * exp2f(offset_semi / 12.0f);

    voice_render_partials(e, v, ratio, gain, f0, add_l, add_r, n);
    voice_render_sub(e, v, f0, mod, sub, n);   /* kept out of the grain capture below */

    /* the live grain buffer only records while the granular layer is audible */
    if (gp->level > 0.0f) {
        struct granular_sample sample = engine_current_sample(e, v->note);

        for (int i = 0; i < n; i++)
            mono[i] = 0.5f * (add_l[i] + add_r[i]);
        granular_voice_capture(&v->granular, mono, n, gp->source == GRANULAR_SOURCE_LIVE && gp->freeze);
        granular_voice_render(&v->granular, gp, &sample, sr, grain_l, grain_r, n);
    }

    /* filter coefficients once per control block */
    for (int i = 0; i < n; i++)
        fenv = adsr_next(&v->filter_env, &bc->filter);
    cutoff = p->cutoff_hz * exp2f(fenv * p->filter_env_oct + mod->cutoff_oct
                                  + p->key_track * ((float)v->note - 60.0f) / 12.0f);
    switch (p->filter_type) {
    case ENGINE_FILTER_BAND:  svf_mode = SVF_BAND; break;
    case ENGINE_FILTER_HIGH:  svf_mode = SVF_HIGH; break;
    case ENGINE_FILTER_NOTCH: svf_mode = SVF_NOTCH; break;
    default:                  svf_mode = SVF_LOW; break;
    }
    svf_coefs = svf_make_coefs(cutoff, p->resonance, svf_mode, sr);

    vel_gain = 1.0f - p->velocity_amount + p->velocity_amount * v->velocity;

    for (int i = 0; i < n; i++) {
        float l = add_l[i] * p->spectrum_level + sub[i] + grain_l[i] * gp->level;
        float r = add_r[i] * p->spectrum_level + sub[i] + grain_r[i] * gp->level;
        float a = adsr_next(&v->amp_env, &bc->amp) * vel_gain;

        if (p->drive > 0.0f) {
            l = soft_clip(l * drive_gain) * drive_comp;
            r = soft_clip(r * drive_gain) * drive_comp;
        }
        l = svf_process(&v->filter_l, &svf_coefs, l);
        r = svf_process(&v->filter_r, &svf_coefs, r);
        if (low24) {
            l = svf_process(&v->filter_l2, &svf_coefs, l);
            r = svf_process(&v->filter_r2, &svf_coefs, r);
        }
        out_l[i] += l * a;
        out_r[i] += r * a;
    }

    if (v->amp_env.stage == ADSR_IDLE)
        v->active = 0;
}

static void engine_render_block(struct engine *e, float *left, float *right, int n)
{
    const struct engine_params *p = &e->params;
    struct spectrum_params sp = p->spectrum;
    struct granular_params gp = p->granular;
    struct artifacts_params ap = p->artifacts;
    struct voice *newest = NULL;
    struct block_coefs bc;
    struct modulation mod = {0.0f, 0.0f, 0.0f, 0.0f, 0.0f};
    struct arp_block ab;
    float view[P], arp_view[P];
    float volume_target;
    double block_beats = (double)n * e->bpm / 60.0 / (double)e->sample_rate;
    double transport_beats = e->host_playing ? e->host_ppq : e->free_beats;

    for (int i = 0; i < ENGINE_LFOS; i++) {
        const struct engine_lfo_params *lp = &p->lfo[i];
        float rate = lp->sync_beats > 0.0f ? (float)(e->bpm / 60.0) / lp->sync_beats : lp->rate_hz;
        float value = lfo_advance(&e->lfo[i], lp->shape, rate * (float)n / e->sample_rate);

        mod.cutoff_oct += value * lp->to_cutoff_oct;
        mod.position += value * lp->to_position;
        mod.pitch_semi += value * lp->to_pitch_semi;
        mod.stretch += value * lp->to_stretch;
        mod.artifacts += value * lp->to_artifacts;
    }

    /* the table: rendered once here for all voices, and only when it or the shaping changed */
    sp.stretch = clampf(sp.stretch + mod.stretch, -1.0f, 1.0f);
    if (e->table_dirty || memcmp(&sp, &e->table_last_sp, sizeof sp) != 0) {
        spectrum_render(&e->table, &sp, e->table_lr, e->table_gain);
        e->table_dirty = 0;
        e->table_last_sp = sp;
    }

    /* arpeggiator: the step grid follows the song position (or a free clock when the host is stopped) */
    ab.p = &p->arp;
    ab.beats = transport_beats;
    ab.block_s = (float)n / e->sample_rate;
    {
        double step_beats = fmax((double)p->arp.step_beats, 1.0 / 64.0);
        int64_t index = (int64_t)floor(transport_beats / step_beats);

        ab.tick = index != e->arp_step_index;
        e->arp_step_index = index;
        ab.step_s = (float)(step_beats * 60.0 / e->bpm);
        ab.step_frac = (float)(block_beats / step_beats);
    }
    engine_arp_prepare(e, &p->arp, ab.step_s);

    /* envelope coefficients: once per block for every voice */
    bc.amp = adsr_make_coefs(p->amp_attack_ms, p->amp_decay_ms, p->amp_sustain, p->amp_release_ms, e->sample_rate);
    bc.filter = adsr_make_coefs(p->filter_attack_ms, p->filter_decay_ms, p->filter_sustain,
                                p->filter_release_ms, e->sample_rate);

    gp.position = clampf(gp.position + mod.position, 0.0f, 1.0f);

    for (int i = 0; i < ENGINE_VOICES; i++) {
        struct voice *v = &e->voices[i];

        if (v->active && (!newest || v->age > newest->age))
            newest = v;
    }

    memset(left, 0, (size_t)n * sizeof(float));
    memset(right, 0, (size_t)n * sizeof(float));
    for (int i = 0; i < ENGINE_VOICES; i++) {
        struct voice *v = &e->voices[i];

        if (v->active)
            voice_render(e, v, &gp, &bc, &mod, &ab, v == newest ? view : NULL, v == newest ? arp_view : NULL,
                         left, right, n);
    }
    if (newest) {
        for (int k = 0; k < P; k++) {
            e->partial_view[k].store(view[k], std::memory_order_relaxed);
            e->arp_view[k].store(arp_view[k], std::memory_order_relaxed);
        }
    }
    e->free_beats += block_beats;
    if (e->host_playing)
        e->host_ppq += block_beats;

    ap.amount = clampf(ap.amount + mod.artifacts, 0.0f, 1.0f);
    artifacts_process(&e->artifacts, &ap, e->bpm, left, right, n);

    fx_process(&e->fx, &p->fx, e->bpm, transport_beats, left, right, n);

    volume_target = powf(10.0f, p->volume_db / 20.0f);
    for (int i = 0; i < n; i++) {
        e->volume += (volume_target - e->volume) * 0.002f;
        left[i] *= e->volume;
        right[i] *= e->volume;
    }
}

void engine_process(struct engine *e, float *left, float *right, int n)
{
    engine_poll_messages(e);

    for (int done = 0; done < n;) {
        int len = n - done < ENGINE_CONTROL_BLOCK ? n - done : ENGINE_CONTROL_BLOCK;

        engine_render_block(e, left + done, right + done, len);
        done += len;
    }
}
