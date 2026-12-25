#include "Params.h"

namespace params
{

const juce::StringArray artRateNames { "Off", "1/32", "1/16", "1/8", "1/4", "1/2", "1 bar", "2 bars" };
const float artRateBeats[] { 0.0f, 0.125f, 0.25f, 0.5f, 1.0f, 2.0f, 4.0f, 8.0f };

const juce::StringArray stutterNames { "1/64", "1/32", "1/16", "1/8", "1/4", "1/2" };
const float stutterBeats[] { 0.0625f, 0.125f, 0.25f, 0.5f, 1.0f, 2.0f };

const juce::StringArray delayNames { "1/32", "1/16", "3/32", "1/8", "3/16", "1/4", "3/8", "1/2", "3/4", "1 bar" };
const float delayBeats[] { 0.125f, 0.25f, 0.375f, 0.5f, 0.75f, 1.0f, 1.5f, 2.0f, 3.0f, 4.0f };

const juce::StringArray lfoSyncNames { "Free", "4 bars", "2 bars", "1 bar", "1/2", "1/4", "1/8", "1/16" };
const float lfoSyncBeats[] { 0.0f, 16.0f, 8.0f, 4.0f, 2.0f, 1.0f, 0.5f, 0.25f };

const juce::StringArray phaserStageNames { "4", "6", "8", "12" };
const int phaserStages[] { 4, 6, 8, 12 };

const juce::StringArray artModeNames { "Hold", "Bloom", "Shuffle", "Echo", "Rewind", "Whisper", "Robot" };

const juce::StringArray arpModeNames { "Off", "Up", "Down", "Up/Down", "Random", "Strum", "Strike", "Rain", "Sweep" };
const juce::StringArray arpRateNames { "1/64", "1/32", "1/16T", "1/16", "1/8T", "1/8", "1/4T", "1/4", "1/2", "1 bar", "2 bars" };
const float arpRateBeats[] { 0.0625f, 0.125f, 1.0f / 6.0f, 0.25f, 1.0f / 3.0f, 0.5f, 2.0f / 3.0f, 1.0f, 2.0f, 4.0f, 8.0f };

namespace
{
// Every parameter the engine reads, in one list: the enum gives Reader its indices.
#define GRANA_PARAMS(X) \
    X (spec_level) X (spec_partials) X (spec_stretch) X (spec_shift) X (spec_tilt) X (spec_sub) X (spec_suboct) \
    X (col_oddeven) X (col_sieve) X (col_detune) X (col_beat) X (col_shimmer) X (col_shmrate) X (col_spread) \
    X (art_mode) X (art_rate) X (art_amount) X (art_octave) X (art_smooth) X (art_crush) X (art_lossy) \
    X (grn_level) X (grn_position) X (grn_scan) X (grn_size) X (grn_density) X (grn_spray) X (grn_jitter) \
    X (grn_reverse) X (grn_octjump) \
    X (flt_type) X (flt_cutoff) X (flt_res) X (flt_env) X (flt_key) X (flt_drive) \
    X (pit_coarse) X (pit_fine) X (pit_glide) X (pit_bend) X (pit_mode) \
    X (amp_attack) X (amp_decay) X (amp_sustain) X (amp_release) X (amp_velo) X (amp_pluck) \
    X (fen_attack) X (fen_decay) X (fen_sustain) X (fen_release) \
    X (lfo_shape) X (lfo_sync) X (lfo_rate) X (lfo_cutoff) X (lfo_pos) X (lfo_pitch) X (lfo_stretch) X (lfo_fft) \
    X (lfo2_shape) X (lfo2_sync) X (lfo2_rate) X (lfo2_cutoff) X (lfo2_pos) X (lfo2_pitch) X (lfo2_stretch) X (lfo2_fft) \
    X (arp_mode) X (arp_rate) X (arp_decay) X (arp_bed) X (arp_width) X (arp_human) X (arp_low) X (arp_high) \
    X (st_size) X (st_chance) X (st_reverse) \
    X (cr_bits) X (cr_down) X (cr_mix) \
    X (ph_stages) X (ph_rate) X (ph_depth) X (ph_freq) X (ph_res) X (ph_mix) \
    X (fl_time) X (fl_rate) X (fl_depth) X (fl_feedback) X (fl_mix) \
    X (chr_mix) X (chr_rate) \
    X (dly_time) X (dly_feedback) X (dly_tone) X (dly_mix) \
    X (rvb_size) X (rvb_damp) X (rvb_mix) \
    X (out_width) X (out_volume) \
    X (freeze)

#define GRANA_ENUM(name) name,
enum Index { GRANA_PARAMS (GRANA_ENUM) numParams };
#undef GRANA_ENUM

#define GRANA_ID(name) #name,
const char* const ids[] { GRANA_PARAMS (GRANA_ID) };
#undef GRANA_ID

enum class Fmt { two, one, integer, hz, ms, db, semi, cents, octave, percent };

juce::String format (float v, Fmt f)
{
    switch (f)
    {
        case Fmt::one:     return juce::String (v, 1);
        case Fmt::integer: return juce::String (juce::roundToInt (v));
        case Fmt::hz:      return v >= 1000.0f ? juce::String (juce::roundToInt (v)) : juce::String (v, v < 10.0f ? 2 : 1);
        case Fmt::ms:      return juce::String (juce::roundToInt (v));
        case Fmt::db:      return juce::String (v, 2);
        case Fmt::semi:    return juce::String (juce::roundToInt (v));
        case Fmt::cents:   return juce::String (v, 1);
        case Fmt::octave:  return juce::String (v, 2);
        case Fmt::percent: return juce::String (juce::roundToInt (v * 100.0f));
        case Fmt::two:
        default:           return juce::String (v, 2);
    }
}

using Layout = juce::AudioProcessorValueTreeState::ParameterLayout;

void addFloat (Layout& layout, Index index, const char* name, float lo, float hi, float def,
               Fmt fmt = Fmt::two, float skewCentre = 0.0f, float step = 0.0f)
{
    juce::NormalisableRange<float> range (lo, hi, step);
    if (skewCentre > 0.0f)
        range.setSkewForCentre (skewCentre);

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { ids[index], 1 }, name, range, def,
        juce::AudioParameterFloatAttributes().withStringFromValueFunction (
            [fmt] (float v, int) { return format (v, fmt); })));
}

void addChoice (Layout& layout, Index index, const char* name, const juce::StringArray& items, int def)
{
    layout.add (std::make_unique<juce::AudioParameterChoice> (juce::ParameterID { ids[index], 1 }, name, items, def));
}

void addBool (Layout& layout, Index index, const char* name, bool def)
{
    layout.add (std::make_unique<juce::AudioParameterBool> (juce::ParameterID { ids[index], 1 }, name, def));
}
} // namespace

juce::AudioProcessorValueTreeState::ParameterLayout createLayout()
{
    Layout l;

    // SPECTRUM
    addFloat (l, spec_level, "Level", 0.0f, 1.0f, 0.8f);
    addFloat (l, spec_partials, "Partials", 1.0f, (float) SPECTRUM_PARTIALS, (float) SPECTRUM_PARTIALS, Fmt::one);
    addFloat (l, spec_stretch, "Stretch", -1.0f, 1.0f, 0.0f);
    addFloat (l, spec_shift, "Shift", -500.0f, 500.0f, 0.0f, Fmt::one);
    addFloat (l, spec_tilt, "Tilt", -12.0f, 12.0f, 0.0f);
    addFloat (l, spec_sub, "Sub", 0.0f, 1.0f, 0.0f);
    addChoice (l, spec_suboct, "Sub Octave", { "-1", "-2" }, 0);

    // COLOUR
    addFloat (l, col_oddeven, "Odd/Even", -1.0f, 1.0f, 0.0f);
    addFloat (l, col_sieve, "Sieve", 1.0f, 8.0f, 1.0f, Fmt::integer, 0.0f, 1.0f);
    addFloat (l, col_detune, "Detune", 0.0f, 50.0f, 3.0f, Fmt::two, 10.0f);
    addFloat (l, col_beat, "Beat", 0.0f, 5.0f, 0.25f, Fmt::two, 1.0f);
    addFloat (l, col_shimmer, "Shimmer", 0.0f, 1.0f, 0.0f);
    addFloat (l, col_shmrate, "Shimmer Rate", 0.05f, 10.0f, 1.0f, Fmt::two, 1.0f);
    addFloat (l, col_spread, "Spread", 0.0f, 1.0f, 0.5f);

    // FFT // ARTIFACTS
    addChoice (l, art_mode, "Artifacts Mode", artModeNames, 0);
    addChoice (l, art_rate, "Artifacts Rate", artRateNames, 2);
    addFloat (l, art_amount, "Artifacts Amount", 0.0f, 1.0f, 0.0f);
    addFloat (l, art_octave, "Artifacts Octave", -4.0f, 4.0f, 0.0f);
    addFloat (l, art_smooth, "Artifacts Smooth", 0.0f, 1.0f, 0.5f);
    addFloat (l, art_crush, "Artifacts Crush", 0.0f, 1.0f, 0.0f);
    addFloat (l, art_lossy, "Artifacts Lossy", 0.0f, 1.0f, 0.0f);

    // GRN
    addFloat (l, grn_level, "Grain Level", 0.0f, 1.0f, 0.0f);
    addFloat (l, grn_position, "Grain Position", 0.0f, 1.0f, 0.0f);
    addFloat (l, grn_scan, "Grain Scan", -2.0f, 2.0f, 1.0f);
    addFloat (l, grn_size, "Grain Size", 10.0f, 1000.0f, 220.0f, Fmt::ms, 150.0f);
    addFloat (l, grn_density, "Grain Density", 1.0f, 60.0f, 22.0f, Fmt::one, 15.0f);
    addFloat (l, grn_spray, "Grain Spray", 0.0f, 1.0f, 0.0f);
    addFloat (l, grn_jitter, "Grain Jitter", 0.0f, 1.0f, 0.0f);
    addFloat (l, grn_reverse, "Grain Reverse", 0.0f, 1.0f, 0.0f);
    addFloat (l, grn_octjump, "Grain Octave Jump", 0.0f, 1.0f, 0.0f);

    // FILTER
    addChoice (l, flt_type, "Filter Type", { "Low", "Low 24", "Band", "High", "Notch" }, 0);
    addFloat (l, flt_cutoff, "Cutoff", 20.0f, 20000.0f, 20000.0f, Fmt::hz, 1000.0f);
    addFloat (l, flt_res, "Resonance", 0.0f, 1.0f, 0.1f);
    addFloat (l, flt_env, "Filter Env", -6.0f, 6.0f, 0.0f, Fmt::octave);
    addFloat (l, flt_key, "Key Track", 0.0f, 1.0f, 0.0f);
    addFloat (l, flt_drive, "Drive", 0.0f, 1.0f, 0.0f);

    // PITCH
    addFloat (l, pit_coarse, "Coarse", -24.0f, 24.0f, 0.0f, Fmt::two, 0.0f, 1.0f);
    addFloat (l, pit_fine, "Fine", -100.0f, 100.0f, 0.0f, Fmt::cents);
    addFloat (l, pit_glide, "Glide", 0.0f, 2000.0f, 0.0f, Fmt::ms, 200.0f);
    addChoice (l, pit_mode, "Voice Mode", { "Poly", "Mono", "Legato" }, 0);
    addFloat (l, pit_bend, "Bend Range", 0.0f, 24.0f, 2.0f, Fmt::two, 0.0f, 1.0f);

    // AMP ENV
    addFloat (l, amp_attack, "Attack", 1.0f, 20000.0f, 250.0f, Fmt::ms, 1000.0f);
    addFloat (l, amp_decay, "Decay", 1.0f, 20000.0f, 1000.0f, Fmt::ms, 1000.0f);
    addFloat (l, amp_sustain, "Sustain", 0.0f, 1.0f, 1.0f);
    addFloat (l, amp_release, "Release", 1.0f, 30000.0f, 2200.0f, Fmt::ms, 1500.0f);
    addFloat (l, amp_velo, "Velocity", 0.0f, 1.0f, 0.4f);
    addFloat (l, amp_pluck, "Pluck", 0.0f, 10.0f, 0.0f, Fmt::two, 2.0f);

    // FILTER ENV
    addFloat (l, fen_attack, "Filter Attack", 1.0f, 20000.0f, 300.0f, Fmt::ms, 1000.0f);
    addFloat (l, fen_decay, "Filter Decay", 1.0f, 20000.0f, 1500.0f, Fmt::ms, 1000.0f);
    addFloat (l, fen_sustain, "Filter Sustain", 0.0f, 1.0f, 0.4f);
    addFloat (l, fen_release, "Filter Release", 1.0f, 30000.0f, 1500.0f, Fmt::ms, 1500.0f);

    // LFO 1 (ids kept from the single-LFO version, so old projects load) and LFO 2; every amount starts at 0
    const juce::StringArray lfoShapes { "Sine", "Triangle", "Saw", "Square", "Random" };
    addChoice (l, lfo_shape, "LFO 1 Shape", lfoShapes, 0);
    addChoice (l, lfo_sync, "LFO 1 Sync", lfoSyncNames, 0);
    addFloat (l, lfo_rate, "LFO 1 Rate", 0.01f, 20.0f, 0.3f, Fmt::two, 1.0f);
    addFloat (l, lfo_cutoff, "LFO 1 > Cutoff", -4.0f, 4.0f, 0.0f);
    addFloat (l, lfo_pos, "LFO 1 > Position", -1.0f, 1.0f, 0.0f);
    addFloat (l, lfo_pitch, "LFO 1 > Pitch", -12.0f, 12.0f, 0.0f);
    addFloat (l, lfo_stretch, "LFO 1 > Stretch", -1.0f, 1.0f, 0.0f);
    addFloat (l, lfo_fft, "LFO 1 > Artifacts", -1.0f, 1.0f, 0.0f);
    addChoice (l, lfo2_shape, "LFO 2 Shape", lfoShapes, 1);
    addChoice (l, lfo2_sync, "LFO 2 Sync", lfoSyncNames, 0);
    addFloat (l, lfo2_rate, "LFO 2 Rate", 0.01f, 20.0f, 0.1f, Fmt::two, 1.0f);
    addFloat (l, lfo2_cutoff, "LFO 2 > Cutoff", -4.0f, 4.0f, 0.0f);
    addFloat (l, lfo2_pos, "LFO 2 > Position", -1.0f, 1.0f, 0.0f);
    addFloat (l, lfo2_pitch, "LFO 2 > Pitch", -12.0f, 12.0f, 0.0f);
    addFloat (l, lfo2_stretch, "LFO 2 > Stretch", -1.0f, 1.0f, 0.0f);
    addFloat (l, lfo2_fft, "LFO 2 > Artifacts", -1.0f, 1.0f, 0.0f);

    // ARP (harmonic arpeggiator on the drawn partials)
    addChoice (l, arp_mode, "Arp Mode", arpModeNames, 0);
    addChoice (l, arp_rate, "Arp Rate", arpRateNames, 3);
    addFloat (l, arp_decay, "Arp Decay", 10.0f, 8000.0f, 600.0f, Fmt::ms, 600.0f);
    addFloat (l, arp_bed, "Arp Bed", 0.0f, 1.0f, 0.0f);
    addFloat (l, arp_width, "Arp Width", 1.0f, 8.0f, 1.0f, Fmt::integer, 0.0f, 1.0f);
    addFloat (l, arp_human, "Arp Human", 0.0f, 1.0f, 0.0f);
    addFloat (l, arp_low, "Arp Region Low", ENGINE_ARP_LOW_OPEN, ENGINE_ARP_HIGH_OPEN, ENGINE_ARP_LOW_OPEN, Fmt::octave);
    addFloat (l, arp_high, "Arp Region High", ENGINE_ARP_LOW_OPEN, ENGINE_ARP_HIGH_OPEN, ENGINE_ARP_HIGH_OPEN, Fmt::octave);

    // ST
    addChoice (l, st_size, "Stutter Size", stutterNames, 2);
    addFloat (l, st_chance, "Stutter Chance", 0.0f, 1.0f, 0.0f);
    addFloat (l, st_reverse, "Stutter Reverse", 0.0f, 1.0f, 0.0f);

    // CR
    addFloat (l, cr_bits, "Crush Bits", 1.0f, 16.0f, 16.0f, Fmt::one);
    addFloat (l, cr_down, "Crush Down", 1.0f, 64.0f, 1.0f, Fmt::two, 8.0f);
    addFloat (l, cr_mix, "Crush Mix", 0.0f, 1.0f, 0.0f);

    // CHR
    // PHASER, FLANGER
    addChoice (l, ph_stages, "Phaser Stages", phaserStageNames, 1);
    addFloat (l, ph_rate, "Phaser Rate", 0.02f, 10.0f, 0.3f, Fmt::hz, 0.5f);
    addFloat (l, ph_depth, "Phaser Sweep", 0.0f, 1.0f, 0.6f);
    addFloat (l, ph_freq, "Phaser Freq", 60.0f, 6000.0f, 700.0f, Fmt::hz, 700.0f);
    addFloat (l, ph_res, "Phaser Resonance", 0.0f, 1.0f, 0.4f);
    addFloat (l, ph_mix, "Phaser Mix", 0.0f, 1.0f, 0.0f);
    addFloat (l, fl_time, "Flanger Time", 0.3f, 12.0f, 2.5f, Fmt::two, 2.5f);
    addFloat (l, fl_rate, "Flanger Rate", 0.02f, 10.0f, 0.15f, Fmt::hz, 0.5f);
    addFloat (l, fl_depth, "Flanger Sweep", 0.0f, 1.0f, 0.5f);
    addFloat (l, fl_feedback, "Flanger Feedback", -0.95f, 0.95f, 0.5f);
    addFloat (l, fl_mix, "Flanger Mix", 0.0f, 1.0f, 0.0f);

    addFloat (l, chr_mix, "Chorus", 0.0f, 1.0f, 0.0f);
    addFloat (l, chr_rate, "Chorus Rate", 0.05f, 5.0f, 0.35f, Fmt::two, 0.7f);

    // DLY
    addChoice (l, dly_time, "Delay Time", delayNames, 4);
    addFloat (l, dly_feedback, "Delay Feedback", 0.0f, 0.95f, 0.35f);
    addFloat (l, dly_tone, "Delay Tone", 0.0f, 1.0f, 0.5f);
    addFloat (l, dly_mix, "Delay Mix", 0.0f, 1.0f, 0.0f);

    // RVB
    addFloat (l, rvb_size, "Reverb Size", 0.0f, 1.0f, 0.6f);
    addFloat (l, rvb_damp, "Reverb Damp", 0.0f, 1.0f, 0.4f);
    addFloat (l, rvb_mix, "Reverb Mix", 0.0f, 1.0f, 0.29f);

    // OUT
    addFloat (l, out_width, "Width", 0.0f, 2.0f, 1.0f);
    addFloat (l, out_volume, "Volume", -36.0f, 6.0f, -1.5f, Fmt::db);

    addBool (l, freeze, "Freeze", false);
    return l;
}

Reader::Reader (juce::AudioProcessorValueTreeState& state)
{
    ptrs.resize (numParams);
    for (int i = 0; i < numParams; ++i)
    {
        ptrs[(size_t) i] = state.getRawParameterValue (ids[i]);
        jassert (ptrs[(size_t) i] != nullptr);
    }
}

static int choiceIndex (float v, int count)
{
    return juce::jlimit (0, count - 1, juce::roundToInt (v));
}

void Reader::fill (engine_params& p) const
{
    engine_params_default (&p);

    // SPECTRUM + COLOUR
    p.spectrum_level = get (spec_level);
    p.spectrum.count = get (spec_partials);
    p.spectrum.stretch = get (spec_stretch);
    p.spectrum.shift_hz = get (spec_shift);
    p.spectrum.tilt_db = get (spec_tilt);
    p.sub_level = get (spec_sub);
    p.sub_octave = choiceIndex (get (spec_suboct), 2) + 1;
    p.spectrum.odd_even = get (col_oddeven);
    p.spectrum.sieve = juce::roundToInt (get (col_sieve));
    p.spectrum.detune_cents = get (col_detune);
    p.spectrum.beat_hz = get (col_beat);
    p.spectrum.shimmer = get (col_shimmer);
    p.spectrum.shimmer_rate = get (col_shmrate);
    p.spectrum.spread = get (col_spread);
    p.spectrum.damping_s = get (amp_pluck) > 0.0f ? 10.5f - get (amp_pluck) : 0.0f;

    const bool frozen = get (freeze) > 0.5f;

    // FFT // ARTIFACTS
    p.artifacts.mode = choiceIndex (get (art_mode), artModeNames.size());
    p.artifacts.hold_beats = artRateBeats[choiceIndex (get (art_rate), artRateNames.size())];
    p.artifacts.amount = get (art_amount);
    p.artifacts.octave = get (art_octave);
    p.artifacts.smooth = get (art_smooth);
    p.artifacts.crush = get (art_crush);
    p.artifacts.lossy = get (art_lossy);
    p.artifacts.freeze = frozen;
    p.artifacts.order = 10;

    // GRN
    p.granular.level = get (grn_level);
    p.granular.source = GRANULAR_SOURCE_LIVE;
    p.granular.freeze = frozen;
    p.granular.position = get (grn_position);
    p.granular.scan = get (grn_scan);
    p.granular.size_ms = get (grn_size);
    p.granular.density = get (grn_density);
    p.granular.spray = get (grn_spray);
    p.granular.jitter = get (grn_jitter);
    p.granular.reverse = get (grn_reverse);
    p.granular.octave_jump = get (grn_octjump);
    p.granular.width = 0.6f;

    // FILTER
    p.filter_type = choiceIndex (get (flt_type), ENGINE_FILTER_COUNT);
    p.cutoff_hz = get (flt_cutoff);
    p.resonance = get (flt_res);
    p.filter_env_oct = get (flt_env);
    p.key_track = get (flt_key);
    p.drive = get (flt_drive);

    // PITCH
    p.coarse_semi = get (pit_coarse);
    p.fine_cents = get (pit_fine);
    p.glide_ms = get (pit_glide);
    p.voice_mode = choiceIndex (get (pit_mode), 3);
    p.bend_range_semi = get (pit_bend);

    // ENVELOPES
    p.amp_attack_ms = get (amp_attack);
    p.amp_decay_ms = get (amp_decay);
    p.amp_sustain = get (amp_sustain);
    p.amp_release_ms = get (amp_release);
    p.velocity_amount = get (amp_velo);
    p.filter_attack_ms = get (fen_attack);
    p.filter_decay_ms = get (fen_decay);
    p.filter_sustain = get (fen_sustain);
    p.filter_release_ms = get (fen_release);

    // LFO 1, LFO 2
    const Index lfoIds[ENGINE_LFOS][8] {
        { lfo_shape, lfo_sync, lfo_rate, lfo_cutoff, lfo_pos, lfo_pitch, lfo_stretch, lfo_fft },
        { lfo2_shape, lfo2_sync, lfo2_rate, lfo2_cutoff, lfo2_pos, lfo2_pitch, lfo2_stretch, lfo2_fft },
    };
    for (int i = 0; i < ENGINE_LFOS; ++i)
    {
        const Index* id = lfoIds[i];
        auto& lfo = p.lfo[i];
        lfo.shape = choiceIndex (get (id[0]), 5);
        lfo.sync_beats = lfoSyncBeats[choiceIndex (get (id[1]), lfoSyncNames.size())];
        lfo.rate_hz = get (id[2]);
        lfo.to_cutoff_oct = get (id[3]);
        lfo.to_position = get (id[4]);
        lfo.to_pitch_semi = get (id[5]);
        lfo.to_stretch = get (id[6]);
        lfo.to_artifacts = get (id[7]);
    }

    // ARP
    p.arp.mode = choiceIndex (get (arp_mode), arpModeNames.size());
    p.arp.step_beats = arpRateBeats[choiceIndex (get (arp_rate), arpRateNames.size())];
    p.arp.decay_ms = get (arp_decay);
    p.arp.bed = get (arp_bed);
    p.arp.width = get (arp_width);
    p.arp.human = get (arp_human);
    p.arp.low_oct = get (arp_low);
    p.arp.high_oct = get (arp_high);

    // FX
    p.fx.stutter_beats = stutterBeats[choiceIndex (get (st_size), stutterNames.size())];
    p.fx.stutter_chance = get (st_chance);
    p.fx.stutter_reverse = get (st_reverse);
    p.fx.crush_bits = get (cr_bits);
    p.fx.crush_down = get (cr_down);
    p.fx.crush_mix = get (cr_mix);
    p.fx.phaser_stages = phaserStages[choiceIndex (get (ph_stages), phaserStageNames.size())];
    p.fx.phaser_rate_hz = get (ph_rate);
    p.fx.phaser_depth = get (ph_depth);
    p.fx.phaser_freq = get (ph_freq);
    p.fx.phaser_res = get (ph_res);
    p.fx.phaser_mix = get (ph_mix);
    p.fx.flanger_ms = get (fl_time);
    p.fx.flanger_rate_hz = get (fl_rate);
    p.fx.flanger_depth = get (fl_depth);
    p.fx.flanger_feedback = get (fl_feedback);
    p.fx.flanger_mix = get (fl_mix);
    p.fx.chorus_mix = get (chr_mix);
    p.fx.chorus_rate_hz = get (chr_rate);
    p.fx.delay_beats = delayBeats[choiceIndex (get (dly_time), delayNames.size())];
    p.fx.delay_feedback = get (dly_feedback);
    p.fx.delay_tone = get (dly_tone);
    p.fx.delay_mix = get (dly_mix);
    p.fx.reverb_size = get (rvb_size);
    p.fx.reverb_damp = get (rvb_damp);
    p.fx.reverb_mix = get (rvb_mix);
    p.fx.width = get (out_width);
    p.volume_db = get (out_volume);
}
} // namespace params
