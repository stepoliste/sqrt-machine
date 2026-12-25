#pragma once

#include <juce_audio_processors/juce_audio_processors.h>

#include "spectrum.h"

#include <array>
#include <vector>

namespace sources
{
// Starting points for the drawn partials, offered by the SOURCE menu.
struct Section
{
    int first;                 // index of the first source in the section
    const char* title;         // empty: no header
    bool newColumn;            // the menu starts a new column here
};
const juce::StringArray& names();
const std::vector<Section>& sections();
void build (int index, spectrum_table& t);
} // namespace sources

namespace presets
{
int count();
juce::String name (int index);
int source (int index);   // the SOURCE a preset starts from
std::vector<std::pair<int, juce::String>> sections();   // first preset of each type, and its title
int unknownIds (const juce::AudioProcessorValueTreeState& state);   // developer check: typos in preset ids

// Sets every parameter (defaults first, then the preset's values) and fills the drawn table.
void apply (int index, juce::AudioProcessorValueTreeState& state, spectrum_table& table);
} // namespace presets
