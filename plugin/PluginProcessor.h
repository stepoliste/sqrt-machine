#pragma once

#include <juce_audio_processors/juce_audio_processors.h>

#include "Params.h"
#include "Presets.h"

#include <array>
#include <atomic>

class GranaProcessor : public juce::AudioProcessor
{
public:
    GranaProcessor();
    ~GranaProcessor() override;

    void prepareToPlay (double sampleRate, int samplesPerBlock) override;
    void releaseResources() override {}
    bool isBusesLayoutSupported (const BusesLayout& layouts) const override;
    void processBlock (juce::AudioBuffer<float>&, juce::MidiBuffer&) override;
    using AudioProcessor::processBlock;

    juce::AudioProcessorEditor* createEditor() override;
    bool hasEditor() const override { return true; }

    const juce::String getName() const override { return JucePlugin_Name; }
    bool acceptsMidi() const override { return true; }
    bool producesMidi() const override { return false; }
    bool isMidiEffect() const override { return false; }
    double getTailLengthSeconds() const override { return 10.0; }

    int getNumPrograms() override { return presets::count(); }
    int getCurrentProgram() override { return currentProgram; }
    void setCurrentProgram (int index) override;
    const juce::String getProgramName (int index) override { return presets::name (index); }
    void changeProgramName (int, const juce::String&) override {}

    void getStateInformation (juce::MemoryBlock& destData) override;
    void setStateInformation (const void* data, int sizeInBytes) override;

    // ---- editor side (message thread) ----
    juce::AudioProcessorValueTreeState state;

    spectrum_table getTable() const;
    void setTable (const spectrum_table& table);   // stores and sends to the engine; marks the source as edited
    void mutateTable();
    void loadSource (int sourceIndex);

    // the SOURCE the drawn table started from (-1: unknown, e.g. an old project), and whether it was redrawn since
    int getSourceIndex() const { return sourceIndex.load(); }
    bool isSourceEdited() const { return sourceEdited.load(); }

    // bumps whenever the table changes from outside the editor (preset, state load)
    int getTableVersion() const { return tableVersion.load(); }

    int getLastNote() const { return lastNote.load(); }

    // the editor's effects drawer, kept with the project
    std::atomic<bool> effectsOpen { false };

    // strike levels of the arpeggiator on the newest voice, SPECTRUM_PARTIALS values
    void readArp (float* levels);

private:
    void publishTable();

    params::Reader reader;
    engine* synth = nullptr;
    juce::SpinLock engineLock;   // guards synth against re-creation while the editor reads from it
    engine_params engineParams {};
    std::vector<float> monoScratch;

    mutable juce::CriticalSection tableLock;
    spectrum_table table {};
    std::atomic<int> tableVersion { 0 };
    std::atomic<int> sourceIndex { 0 };
    std::atomic<bool> sourceEdited { false };

    std::atomic<int> lastNote { -1 };
    int currentProgram = 0;

    // sustain pedal
    bool sustainDown = false;
    std::array<bool, 128> heldKeys {};
    std::array<bool, 128> sustainedKeys {};

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (GranaProcessor)
};
