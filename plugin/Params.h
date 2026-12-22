#pragma once

#include <juce_audio_processors/juce_audio_processors.h>

#include "engine.h"

namespace params
{
// Tempo-synced choice lists and the values (in beats) behind them.
extern const juce::StringArray artRateNames;
extern const float artRateBeats[];
extern const juce::StringArray stutterNames;
extern const float stutterBeats[];
extern const juce::StringArray delayNames;
extern const float delayBeats[];
extern const juce::StringArray lfoSyncNames;
extern const float lfoSyncBeats[];
extern const juce::StringArray artModeNames;
extern const juce::StringArray arpModeNames;
extern const juce::StringArray arpRateNames;
extern const float arpRateBeats[];

juce::AudioProcessorValueTreeState::ParameterLayout createLayout();

// Raw parameter pointers, read once per block on the audio thread (atomics, no locks).
class Reader
{
public:
    explicit Reader (juce::AudioProcessorValueTreeState& state);
    void fill (engine_params& p) const;

private:
    float get (int index) const { return ptrs[(size_t) index]->load (std::memory_order_relaxed); }
    std::vector<std::atomic<float>*> ptrs;
};
} // namespace params
