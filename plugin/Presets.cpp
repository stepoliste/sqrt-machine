#include "Presets.h"

#include <cmath>
#include <initializer_list>
#include <utility>
#include <vector>

namespace sources
{
// Menu order. Presets use these names; saved states keep the drawn tables, not the index.
enum Source
{
    // waves
    softSaw, saw, square, triangle, pulse25, sine, sub,
    // organs and voices
    organ, hollow, vowelAh, vowelOo, vowelEe, air,
    // metal and glass
    bell, glass, marimba, metalBar, gong, churchBell,
    // spectral
    octaves, stackedFifths, primes, golden, swarm,
    // chords
    chordMajor, chordMinor, chordMaj7, chordMin9, chordMin11, chordDom9, chordAdd9, chordSus, quartal, fifths, cluster,
    clear,
    numSources
};

const juce::StringArray& names()
{
    static const juce::StringArray list {
        "Soft Saw", "Saw", "Square", "Triangle", "Pulse 25%", "Sine", "Sub",
        "Organ", "Hollow", "Vowel Ah", "Vowel Oo", "Vowel Ee", "Air",
        "Bell", "Glass", "Marimba", "Metal Bar", "Gong", "Church Bell",
        "Octaves", "Stacked 5ths", "Primes", "Golden", "Swarm",
        "Major", "Minor", "Maj7", "Min9", "Min11", "Dom9", "Add9", "Sus4", "Quartal", "Fifths", "Cluster",
        "Clear"
    };
    jassert (list.size() == numSources);
    return list;
}

const std::vector<Section>& sections()
{
    static const std::vector<Section> list {
        { softSaw, "Waves", false },     { organ, "Organs & voices", false },
        { bell, "Metal & glass", true }, { octaves, "Spectral", false },
        { chordMajor, "Chords", true },  { clear, "", false },
    };
    return list;
}

static void chord (spectrum_table& t, std::initializer_list<float> semitones)
{
    std::vector<float> notes (semitones);
    spectrum_table_init_chord (&t, notes.data(), (int) notes.size());
}

// A sawtooth seen through three vocal formants (Hz, as sung around C3).
static void vowel (spectrum_table& t, float f1, float f2, float f3)
{
    const float root = 130.81f;
    for (int k = 0; k < SPECTRUM_PARTIALS; ++k)
    {
        const float f = root * (float) (k + 1);
        auto peak = [f] (float centre, float width) { const float d = std::log2 (f / centre) / width; return std::exp (-d * d); };
        const float shape = peak (f1, 0.35f) + 0.7f * peak (f2, 0.3f) + 0.35f * peak (f3, 0.25f);
        t.amp[k] = juce::jlimit (0.0f, 1.0f, (0.15f + shape) / std::sqrt ((float) (k + 1)));
    }
}

// Where a silent partial waits to be drawn: between the harmonics, on the ruler.
static float emptySlot (int k) { return (float) k + 1.5f; }

// Partials at the given ratios and levels, the rest silent.
static void modes (spectrum_table& t, std::initializer_list<float> ratios, std::initializer_list<float> levels)
{
    for (int k = 0; k < SPECTRUM_PARTIALS; ++k)
        t.amp[k] = 0.0f;
    int k = 0;
    auto level = levels.begin();
    for (float r : ratios)
    {
        if (k >= SPECTRUM_PARTIALS || level == levels.end())
            break;
        t.ratio[k] = r;
        t.amp[k] = *level++;
        ++k;
    }
    for (int j = k; j < SPECTRUM_PARTIALS; ++j)
        t.ratio[j] = emptySlot (j);
}

void build (int index, spectrum_table& t)
{
    spectrum_table_init_sine (&t);   // clean slate: harmonic ratios, no detune

    switch (index)
    {
        case softSaw:
            spectrum_table_init_saw (&t);
            for (int k = 0; k < SPECTRUM_PARTIALS; ++k)
                t.amp[k] /= std::sqrt ((float) (k + 1));
            break;
        case saw:    spectrum_table_init_saw (&t); break;
        case square: spectrum_table_init_square (&t); break;
        case triangle:
            for (int k = 0; k < SPECTRUM_PARTIALS; ++k)
                t.amp[k] = (k % 2 == 0) ? 1.0f / (float) ((k + 1) * (k + 1)) : 0.0f;
            break;
        case pulse25:
            for (int k = 0; k < SPECTRUM_PARTIALS; ++k)
            {
                const float n = (float) (k + 1);
                t.amp[k] = std::abs (std::sin (juce::MathConstants<float>::pi * n * 0.25f)) / n / 0.7071f;
                if (t.amp[k] < 1e-4f)
                    t.amp[k] = 0.0f;
            }
            break;
        case sine: break;
        case sub:
            t.ratio[0] = 0.5f;
            t.amp[0] = 1.0f;
            t.amp[1] = 0.7f;   // ratio 2: the octave above the played note
            t.amp[2] = 0.25f;
            t.amp[3] = 0.3f;
            break;

        case organ:
        {
            const int harmonics[] { 1, 2, 3, 4, 6, 8, 10, 12, 16 };
            const float levels[] { 1.0f, 0.8f, 0.5f, 0.6f, 0.35f, 0.4f, 0.15f, 0.2f, 0.12f };
            t.amp[0] = 0.0f;
            for (int i = 0; i < 9; ++i)
                t.amp[harmonics[i] - 1] = levels[i];
            break;
        }
        case hollow:   // clarinet-like: strong odd harmonics, a hint of the even ones up high
            for (int k = 0; k < SPECTRUM_PARTIALS; ++k)
                t.amp[k] = (k % 2 == 0) ? 1.0f / std::pow ((float) (k + 1), 0.75f) : (k > 6 ? 0.06f : 0.0f);
            break;
        case vowelAh: vowel (t, 750.0f, 1200.0f, 2600.0f); break;
        case vowelOo: vowel (t, 320.0f, 800.0f, 2300.0f); break;
        case vowelEe: vowel (t, 280.0f, 2250.0f, 3000.0f); break;
        case air:      // a soft fundamental and a breath of high partials, slightly detuned
            t.amp[0] = 0.6f;
            t.amp[1] = 0.15f;
            for (int k = 7; k < SPECTRUM_PARTIALS; ++k)
            {
                t.amp[k] = 0.22f * (0.6f + 0.4f * std::sin ((float) k * 1.7f));
                t.cents[k] = (k % 2 == 0 ? 1.0f : -1.0f) * (6.0f + (float) (k % 5) * 3.0f);
            }
            break;

        case bell:  spectrum_table_init_bell (&t); break;
        case glass:
            spectrum_table_init_bell (&t);
            for (int k = 0; k < SPECTRUM_PARTIALS; ++k)
            {
                t.ratio[k] = std::pow ((float) (k + 1), 1.55f);
                t.amp[k] = (k % 4 == 0 || k == 1) ? 0.9f / std::sqrt ((float) (k + 1)) : 0.0f;
            }
            break;
        case marimba:   // tuned bar: 1, 4, 10 plus the faint free modes
            modes (t, { 1.0f, 3.99f, 9.14f, 10.0f, 15.8f, 23.5f }, { 1.0f, 0.55f, 0.12f, 0.25f, 0.08f, 0.04f });
            break;
        case metalBar:  // free-free bar modes
            modes (t, { 1.0f, 2.756f, 5.404f, 8.933f, 13.34f, 18.64f, 24.81f, 31.87f },
                      { 1.0f, 0.75f, 0.55f, 0.42f, 0.3f, 0.2f, 0.12f, 0.07f });
            break;
        case gong:      // many close inharmonic modes, the low-middle ones strongest
            for (int k = 0; k < SPECTRUM_PARTIALS; ++k)
            {
                const float x = (float) k;
                t.ratio[k] = std::pow (x + 1.0f, 1.18f) * (1.0f + 0.035f * std::sin (x * 2.31f));
                t.amp[k] = (0.35f + 0.65f * std::exp (-std::pow ((x - 5.0f) / 5.0f, 2.0f)))
                         * (0.7f + 0.3f * std::sin (x * 1.37f + 0.4f)) / std::pow (x + 1.0f, 0.35f);
            }
            break;
        case churchBell:   // hum, prime, minor-third tierce, quint, nominal and up
            modes (t, { 0.5f, 1.0f, 1.19f, 1.5f, 2.0f, 2.51f, 2.66f, 3.01f, 4.0f, 5.33f, 6.0f, 8.0f },
                      { 0.55f, 0.75f, 0.7f, 0.35f, 1.0f, 0.4f, 0.3f, 0.45f, 0.3f, 0.18f, 0.12f, 0.08f });
            break;

        case octaves:
            for (int k = 0; k < SPECTRUM_PARTIALS; ++k)
                t.amp[k] = 0.0f;
            for (int n = 1, i = 0; n <= SPECTRUM_PARTIALS; n *= 2, ++i)
                t.amp[n - 1] = 1.0f / std::pow (1.6f, (float) i);
            break;
        case stackedFifths:
        {
            std::vector<float> ratios, levels;
            for (int i = 0; i < 12; ++i)
            {
                ratios.push_back (std::pow (1.5f, (float) i));
                levels.push_back (1.0f / std::pow ((float) (i + 1), 0.6f));
            }
            for (int k = 0; k < SPECTRUM_PARTIALS; ++k)
            {
                t.ratio[k] = k < 12 ? ratios[(size_t) k] : emptySlot (k);
                t.amp[k] = k < 12 ? levels[(size_t) k] : 0.0f;
            }
            break;
        }
        case primes:
        {
            const int list[] { 1, 2, 3, 5, 7, 11, 13, 17, 19, 23, 29, 31 };
            for (int k = 0; k < SPECTRUM_PARTIALS; ++k)
                t.amp[k] = 0.0f;
            for (int n : list)
                t.amp[n - 1] = 1.0f / std::sqrt ((float) n);
            break;
        }
        case golden:    // ratios in powers of the square root of phi: self-similar, never quite harmonic
            for (int k = 0; k < SPECTRUM_PARTIALS; ++k)
            {
                t.ratio[k] = k < 16 ? std::pow (1.6180340f, 0.5f * (float) k) : emptySlot (k);
                t.amp[k] = k < 16 ? 1.0f / std::pow ((float) (k + 1), 0.6f) : 0.0f;
            }
            break;
        case swarm:     // harmonics 1..16 doubled, the twins pulled apart by up to 40 cents
            for (int k = 0; k < SPECTRUM_PARTIALS; ++k)
            {
                const int h = k / 2 + 1;
                t.ratio[k] = (float) h;
                t.cents[k] = (k % 2 == 0 ? -1.0f : 1.0f) * (8.0f + 32.0f * (float) ((h * 7) % 5) / 4.0f);
                t.amp[k] = 0.8f / std::pow ((float) h, 0.8f);
            }
            break;

        case chordMajor: chord (t, { 0.0f, 4.0f, 7.0f }); break;
        case chordMinor: chord (t, { 0.0f, 3.0f, 7.0f }); break;
        case chordMaj7:  chord (t, { 0.0f, 4.0f, 7.0f, 11.0f }); break;
        case chordMin9:  chord (t, { 0.0f, 3.0f, 7.0f, 14.0f }); break;
        case chordMin11: chord (t, { 0.0f, 3.0f, 7.0f, 10.0f, 14.0f, 17.0f }); break;
        case chordDom9:  chord (t, { 0.0f, 4.0f, 7.0f, 10.0f, 14.0f }); break;
        case chordAdd9:  chord (t, { 0.0f, 4.0f, 7.0f, 14.0f }); break;
        case chordSus:   chord (t, { 0.0f, 5.0f, 7.0f, 12.0f }); break;
        case quartal:    chord (t, { 0.0f, 5.0f, 10.0f, 15.0f }); break;
        case fifths:     chord (t, { 0.0f, 7.0f, 12.0f, 19.0f }); break;
        case cluster:    chord (t, { 0.0f, 1.0f, 3.0f, 4.0f }); break;

        case clear:
            t.amp[0] = 0.0f;
            break;
        default: break;
    }
}
} // namespace sources

namespace presets
{
namespace
{
using Values = std::vector<std::pair<const char*, float>>;

struct Preset
{
    const char* name;
    int source;   // sources::Source
    Values values;
};

// Choice parameters take the item index.
// flt_type 0 Low 1 Low24 2 Band 3 High 4 Notch; lfo_shape 0 Sine 1 Tri 2 Saw 3 Square 4 Random;
// lfo_sync 0 Free 1 4 bars 2 2 bars 3 1 bar 4 1/2 5 1/4 6 1/8 7 1/16; art_rate 0 Off 1 1/32 2 1/16 3 1/8 4 1/4 5 1/2 6 1 bar 7 2 bars;
// art_mode 0 Hold 1 Bloom 2 Shuffle 3 Echo 4 Rewind 5 Whisper 6 Robot;
// arp_mode 0 Off 1 Up 2 Down 3 Up/Down 4 Random 5 Strum 6 Strike 7 Rain 8 Sweep;
// arp_rate 0 1/64 1 1/32 2 1/16T 3 1/16 4 1/8T 5 1/8 6 1/4T 7 1/4 8 1/2 9 1 bar 10 2 bars;
// Every LFO amount is 0 in the presets: the LFOs wait to be dialled in.
// st_size 0 1/64 .. 5 1/2; dly_time 0 1/32 1 1/16 2 3/32 3 1/8 4 3/16 5 1/4 6 3/8 7 1/2 8 3/4 9 1 bar; spec_suboct 0 = -1, 1 = -2.
const Preset list[] {
    // ---- pads
    { "Deep Glass", sources::softSaw,
      { { "amp_attack", 1200 }, { "amp_release", 4000 }, { "flt_cutoff", 8000 }, { "col_detune", 5 },
        { "col_spread", 0.8f }, { "col_shimmer", 0.2f }, { "chr_mix", 0.3f }, { "rvb_size", 0.7f }, { "rvb_mix", 0.35f } } },

    { "Slow Tide", sources::fifths,
      { { "col_shimmer", 0.25f }, { "col_shmrate", 0.5f }, { "col_detune", 6 }, { "amp_attack", 3000 },
        { "amp_release", 6000 }, { "flt_cutoff", 5000 },
        { "dly_mix", 0.15f }, { "rvb_size", 0.85f }, { "rvb_mix", 0.45f }, { "out_volume", -3.5f } } },

    { "Dust Choir", sources::chordMaj7,
      { { "grn_level", 0.6f }, { "grn_size", 300 }, { "grn_density", 18 }, { "grn_spray", 0.4f },
        { "grn_jitter", 0.4f }, { "grn_position", 0.3f }, { "spec_level", 0.5f }, { "chr_mix", 0.5f },
        { "amp_attack", 900 }, { "amp_release", 3500 }, { "rvb_mix", 0.4f } } },

    { "Vowel Cloud", sources::vowelAh,
      { { "col_detune", 12 }, { "col_spread", 0.9f }, { "col_shimmer", 0.15f }, { "chr_mix", 0.45f },
        { "amp_attack", 1500 }, { "amp_release", 5000 }, { "flt_type", 2 }, { "flt_cutoff", 1200 },
        { "flt_res", 0.35f }, { "rvb_size", 0.8f },
        { "rvb_mix", 0.45f } } },

    { "Golden Hour", sources::golden,
      { { "col_shimmer", 0.35f }, { "col_shmrate", 0.6f }, { "col_spread", 0.9f }, { "spec_tilt", -3 },
        { "amp_attack", 2500 }, { "amp_release", 7000 }, { "dly_time", 6 }, { "dly_mix", 0.2f },
        { "dly_feedback", 0.5f }, { "rvb_size", 0.9f }, { "rvb_mix", 0.5f }, { "out_volume", -3.0f } } },

    { "Air Hall", sources::air,
      { { "col_shimmer", 0.5f }, { "col_shmrate", 1.5f }, { "col_spread", 1.0f }, { "amp_attack", 2000 },
        { "amp_release", 6000 }, { "flt_type", 3 }, { "flt_cutoff", 300 }, { "rvb_size", 0.95f },
        { "rvb_damp", 0.2f }, { "rvb_mix", 0.6f }, { "out_width", 1.6f }, { "out_volume", -4.5f } } },

    { "Minor Swell", sources::chordMin11,
      { { "col_detune", 8 }, { "amp_attack", 4000 }, { "amp_release", 5000 }, { "flt_cutoff", 900 },
        { "flt_env", 3 }, { "fen_attack", 5000 }, { "fen_sustain", 0.8f }, { "chr_mix", 0.35f },
        { "rvb_size", 0.8f }, { "rvb_mix", 0.4f }, { "out_volume", -3.0f } } },

    { "Tape Choir", sources::vowelOo,
      { { "col_detune", 10 },
        { "cr_bits", 10 }, { "cr_down", 2 }, { "cr_mix", 0.25f }, { "flt_cutoff", 3500 },
        { "amp_attack", 800 }, { "amp_release", 3000 }, { "chr_mix", 0.6f }, { "rvb_mix", 0.35f } } },

    // ---- drones and bass
    { "Sub Drone", sources::sub,
      { { "flt_type", 1 }, { "flt_cutoff", 900 }, { "flt_res", 0.3f }, { "flt_drive", 0.3f }, { "flt_env", 2 },
        { "out_volume", -8.0f }, { "spec_sub", 0.35f }, { "spec_suboct", 1 },
        { "amp_attack", 2000 }, { "amp_release", 5000 },
        { "rvb_mix", 0.25f } } },

    { "Organ Drone", sources::organ,
      { { "spec_sub", 0.3f }, { "col_beat", 0.8f }, { "flt_cutoff", 2500 }, { "flt_drive", 0.2f },
        { "amp_attack", 1500 }, { "amp_release", 4000 }, { "chr_mix", 0.4f }, { "chr_rate", 0.15f },
        { "rvb_size", 0.75f }, { "rvb_mix", 0.35f }, { "out_volume", -4.0f } } },

    { "Stacked Fifths", sources::stackedFifths,
      { { "spec_stretch", -0.1f }, { "col_shimmer", 0.2f },
        { "amp_attack", 3000 }, { "amp_release", 6000 }, { "flt_cutoff", 4000 }, { "rvb_size", 0.85f },
        { "rvb_mix", 0.45f }, { "out_volume", -3.0f } } },

    { "Prime Hum", sources::primes,
      { { "spec_sub", 0.4f }, { "spec_suboct", 1 }, { "col_beat", 1.5f }, { "flt_type", 1 },
        { "flt_cutoff", 1500 }, { "flt_res", 0.4f }, { "amp_attack", 1000 }, { "amp_release", 4000 }, { "rvb_mix", 0.3f }, { "out_volume", -5.0f } } },

    { "Swarm", sources::swarm,
      { { "col_beat", 2.0f }, { "col_spread", 1.0f }, { "spec_tilt", -2 }, { "amp_attack", 2500 },
        { "amp_release", 4000 }, { "flt_cutoff", 3000 }, { "rvb_mix", 0.4f }, { "out_volume", -3.0f } } },

    // ---- metal and bells
    { "Frozen Bell", sources::bell,
      { { "art_amount", 0.5f }, { "art_rate", 3 }, { "art_smooth", 0.8f }, { "amp_pluck", 4 }, { "amp_attack", 20 },
        { "amp_release", 8000 }, { "rvb_size", 1.0f }, { "rvb_mix", 0.5f }, { "rvb_damp", 0.6f } } },

    { "Church Ring", sources::churchBell,
      { { "amp_attack", 5 }, { "amp_decay", 6000 }, { "amp_sustain", 0.0f }, { "amp_release", 6000 },
        { "amp_pluck", 3 }, { "col_detune", 4 }, { "rvb_size", 0.9f }, { "rvb_mix", 0.45f } } },

    { "Marimba Mist", sources::marimba,
      { { "amp_attack", 2 }, { "amp_decay", 1500 }, { "amp_sustain", 0.0f }, { "amp_release", 1500 },
        { "amp_pluck", 6 }, { "dly_time", 4 }, { "dly_mix", 0.3f }, { "dly_feedback", 0.55f },
        { "rvb_mix", 0.4f } } },

    { "Gong Bath", sources::gong,
      { { "amp_attack", 400 }, { "amp_release", 9000 }, { "col_shimmer", 0.3f }, { "col_shmrate", 0.3f },
        { "spec_sub", 0.25f }, { "rvb_size", 1.0f },
        { "rvb_mix", 0.55f }, { "out_volume", -4.0f } } },

    { "Metal Glass", sources::metalBar,
      { { "spec_stretch", 0.2f }, { "art_amount", 0.4f }, { "art_octave", 1 }, { "art_rate", 4 },
        { "amp_attack", 30 }, { "amp_release", 5000 }, { "amp_pluck", 2 }, { "dly_mix", 0.25f },
        { "rvb_size", 0.85f }, { "rvb_mix", 0.45f } } },

    // ---- glitch
    { "Broken Signal", sources::saw,
      { { "st_chance", 0.35f }, { "st_reverse", 0.4f }, { "cr_bits", 6 }, { "cr_down", 4 }, { "cr_mix", 0.5f },
        { "art_amount", 0.6f }, { "art_crush", 0.3f }, { "amp_attack", 5 }, { "amp_release", 400 },
        { "grn_level", 0.3f }, { "grn_octjump", 0.4f }, { "grn_reverse", 0.5f }, { "rvb_mix", 0.2f } } },

    { "Spectral Rain", sources::glass,
      { { "art_amount", 0.8f }, { "art_rate", 1 }, { "art_lossy", 0.4f }, { "col_shimmer", 0.6f },
        { "col_shmrate", 4 }, { "dly_mix", 0.3f }, { "dly_feedback", 0.6f }, { "rvb_mix", 0.4f },
        { "amp_attack", 600 }, { "amp_release", 3000 } } },

    { "Pulse Grid", sources::pulse25,
      { { "arp_mode", 6 }, { "arp_rate", 5 }, { "arp_decay", 260 }, { "arp_bed", 0.08f },
        { "st_chance", 0.5f }, { "st_size", 1 }, { "flt_cutoff", 1200 }, { "flt_res", 0.5f }, { "amp_attack", 5 }, { "amp_release", 300 },
        { "dly_time", 2 }, { "dly_mix", 0.25f }, { "rvb_mix", 0.15f }, { "out_volume", -3.0f } } },

    { "Lossy Dream", sources::chordMin9,
      { { "art_amount", 0.7f }, { "art_lossy", 0.6f }, { "art_smooth", 0.9f }, { "art_rate", 5 },
        { "amp_attack", 1500 }, { "amp_release", 5000 },
        { "chr_mix", 0.3f }, { "rvb_size", 0.8f }, { "rvb_mix", 0.45f } } },

    { "Grain Storm", sources::cluster,
      { { "grn_level", 0.8f }, { "spec_level", 0.3f }, { "grn_size", 60 }, { "grn_density", 45 },
        { "grn_spray", 0.8f }, { "grn_jitter", 0.7f }, { "grn_reverse", 0.5f }, { "grn_octjump", 0.3f },
        { "grn_scan", -0.5f }, { "amp_attack", 300 }, { "amp_release", 2500 }, { "rvb_mix", 0.35f },
        { "out_volume", -3.0f } } },

    // ---- arpeggios and spectral modes
    { "Harmonic Stairs", sources::softSaw,
      { { "arp_mode", 1 }, { "arp_rate", 3 }, { "arp_decay", 900 }, { "arp_bed", 0.06f }, { "col_detune", 4 },
        { "col_spread", 0.8f }, { "amp_attack", 20 }, { "amp_release", 3000 }, { "dly_time", 4 },
        { "dly_mix", 0.22f }, { "dly_feedback", 0.45f }, { "rvb_size", 0.8f }, { "rvb_mix", 0.4f } } },

    { "Glass Rain", sources::glass,
      { { "arp_mode", 7 }, { "arp_rate", 5 }, { "arp_decay", 2200 }, { "arp_width", 3 }, { "arp_human", 0.5f },
        { "col_shimmer", 0.3f }, { "col_spread", 1.0f }, { "amp_attack", 400 }, { "amp_release", 6000 },
        { "rvb_size", 0.9f }, { "rvb_mix", 0.5f }, { "out_volume", -2.5f } } },

    { "Strum Fields", sources::chordMaj7,
      { { "arp_mode", 5 }, { "arp_rate", 9 }, { "arp_decay", 2800 }, { "arp_width", 6 }, { "arp_bed", 0.12f },
        { "arp_human", 0.3f }, { "col_detune", 6 }, { "chr_mix", 0.35f }, { "amp_attack", 30 },
        { "amp_release", 5000 }, { "rvb_size", 0.85f }, { "rvb_mix", 0.45f } } },

    { "Spotlight Drone", sources::organ,
      { { "arp_mode", 8 }, { "arp_rate", 5 }, { "arp_width", 3 }, { "arp_bed", 0.15f }, { "spec_sub", 0.3f },
        { "col_beat", 0.6f }, { "amp_attack", 1500 }, { "amp_release", 5000 }, { "chr_mix", 0.3f },
        { "rvb_size", 0.8f }, { "rvb_mix", 0.4f }, { "out_volume", -3.0f } } },

    { "Bloom Choir", sources::vowelAh,
      { { "art_mode", 1 }, { "art_amount", 0.65f }, { "art_rate", 4 }, { "art_smooth", 0.3f }, { "col_detune", 9 },
        { "chr_mix", 0.4f }, { "amp_attack", 700 }, { "amp_release", 3500 }, { "flt_cutoff", 5000 },
        { "rvb_size", 0.8f }, { "rvb_mix", 0.35f }, { "out_volume", -2.5f } } },

    { "Echo Prism", sources::metalBar,
      { { "art_mode", 3 }, { "art_amount", 0.6f }, { "art_rate", 5 }, { "art_smooth", 0.2f }, { "arp_mode", 4 },
        { "arp_rate", 5 }, { "arp_decay", 1200 }, { "arp_width", 2 }, { "arp_human", 0.4f }, { "amp_attack", 10 },
        { "amp_release", 4000 }, { "rvb_size", 0.85f }, { "rvb_mix", 0.4f } } },

    { "Rewind Tide", sources::fifths,
      { { "art_mode", 4 }, { "art_amount", 0.7f }, { "art_rate", 6 }, { "art_smooth", 0.4f }, { "col_shimmer", 0.25f },
        { "col_detune", 6 }, { "amp_attack", 1200 }, { "amp_release", 5000 }, { "flt_cutoff", 6000 },
        { "rvb_size", 0.85f }, { "rvb_mix", 0.45f }, { "out_volume", -2.5f } } },

    { "Whisper Field", sources::air,
      { { "art_mode", 5 }, { "art_amount", 0.55f }, { "art_smooth", 0.6f }, { "col_shimmer", 0.4f },
        { "col_spread", 1.0f }, { "amp_attack", 2000 }, { "amp_release", 6000 }, { "flt_type", 3 },
        { "flt_cutoff", 200 }, { "rvb_size", 0.9f }, { "rvb_mix", 0.5f }, { "out_volume", -3.0f } } },

    { "Shuffle Circuit", sources::saw,
      { { "art_mode", 2 }, { "art_amount", 0.85f }, { "art_rate", 2 }, { "art_smooth", 0.0f }, { "arp_mode", 3 },
        { "arp_rate", 3 }, { "arp_decay", 400 }, { "arp_width", 2 }, { "arp_bed", 0.25f }, { "st_chance", 0.25f },
        { "amp_attack", 5 }, { "amp_release", 800 }, { "dly_time", 2 }, { "dly_mix", 0.2f }, { "rvb_mix", 0.25f },
        { "out_volume", -3.0f } } },

    { "Robot Hymn", sources::chordMin9,
      { { "art_mode", 6 }, { "art_amount", 0.45f }, { "art_smooth", 0.5f }, { "col_detune", 5 }, { "chr_mix", 0.3f },
        { "amp_attack", 400 }, { "amp_release", 3000 }, { "flt_cutoff", 4000 }, { "rvb_size", 0.75f },
        { "rvb_mix", 0.4f }, { "out_volume", -3.0f } } },

    { "Init", sources::softSaw, {} },
};
} // namespace

int count()
{
    return (int) (sizeof (list) / sizeof (list[0]));
}

juce::String name (int index)
{
    return juce::isPositiveAndBelow (index, count()) ? juce::String (list[index].name) : juce::String();
}

void apply (int index, juce::AudioProcessorValueTreeState& state, spectrum_table& table)
{
    if (! juce::isPositiveAndBelow (index, count()))
        return;

    const Preset& preset = list[index];

    for (auto* p : state.processor.getParameters())
        if (auto* ranged = dynamic_cast<juce::RangedAudioParameter*> (p))
            ranged->setValueNotifyingHost (ranged->getDefaultValue());

    for (const auto& [id, value] : preset.values)
    {
        auto* p = state.getParameter (id);
        jassert (p != nullptr);   // a typo in a preset id
        if (p != nullptr)
            p->setValueNotifyingHost (p->convertTo0to1 (value));
    }

    sources::build (preset.source, table);
}
} // namespace presets
