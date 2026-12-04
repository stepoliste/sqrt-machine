// Headless check of the plugin: presets, audio, state round trip, and a PNG of the editor.
#include <juce_audio_processors/juce_audio_processors.h>
#include <juce_gui_basics/juce_gui_basics.h>

#include "../plugin/PluginProcessor.h"

#include <cmath>
#include <cstdio>

juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter();

static float render (juce::AudioProcessor& p, double seconds, bool notes)
{
    const int block = 512;
    juce::AudioBuffer<float> buffer (2, block);
    juce::MidiBuffer midi;
    float peak = 0.0f;
    const int blocks = (int) (seconds * 48000.0 / block);
    for (int b = 0; b < blocks; ++b)
    {
        midi.clear();
        if (notes && b == 0)
            for (int n : { 48, 55, 60, 63, 67 })
                midi.addEvent (juce::MidiMessage::noteOn (1, n, (juce::uint8) 100), 10);
        if (notes && b == blocks / 2)
            for (int n : { 48, 55, 60, 63, 67 })
                midi.addEvent (juce::MidiMessage::noteOff (1, n), 0);
        buffer.clear();
        p.processBlock (buffer, midi);
        for (int c = 0; c < 2; ++c)
            for (int i = 0; i < block; ++i)
            {
                const float v = buffer.getSample (c, i);
                if (! std::isfinite (v))
                    return -1.0f;
                peak = std::max (peak, std::abs (v));
            }
    }
    return peak;
}

int main (int argc, char** argv)
{
    juce::ScopedJuceInitialiser_GUI gui;
    std::unique_ptr<juce::AudioProcessor> proc (createPluginFilter());
    proc->setPlayConfigDetails (0, 2, 48000.0, 512);
    proc->prepareToPlay (48000.0, 512);
    int failures = 0;

    for (int i = 0; i < proc->getNumPrograms(); ++i)
    {
        proc->setCurrentProgram (i);
        proc->prepareToPlay (48000.0, 512);
        const auto t0 = juce::Time::getMillisecondCounterHiRes();
        const float peak = render (*proc, 6.0, true);
        const double ms = juce::Time::getMillisecondCounterHiRes() - t0;
        std::printf ("program %d %-14s peak %.3f  cpu %.1f%%\n", i + 1, proc->getProgramName (i).toRawUTF8(), peak,
                     ms / 60.0);
        if (peak <= 0.001f || peak > 4.0f)
            ++failures;
    }

    // state round trip
    proc->setCurrentProgram (2);
    juce::MemoryBlock saved;
    proc->getStateInformation (saved);
    proc->setCurrentProgram (7);
    proc->setStateInformation (saved.getData(), (int) saved.getSize());
    auto* g = dynamic_cast<GranaProcessor*> (proc.get());
    const bool restored = g->getCurrentProgram() == 2 && g->state.getParameter ("grn_level")->getValue() > 0.0f
                          && std::abs (g->getTable().ratio[1] - std::exp2 (4.0f / 12.0f)) < 0.01f;   // Maj7 table
    std::printf ("state round trip: %s (%d bytes)\n", restored ? "ok" : "FAILED", (int) saved.getSize());
    failures += restored ? 0 : 1;

    // a project saved before the scenes were removed: the first scene becomes the table
    {
        auto xml = juce::AudioProcessor::getXmlFromBinary (saved.getData(), (int) saved.getSize());
        auto tree = juce::ValueTree::fromXml (*xml);
        juce::ValueTree scenes ("SCENES");
        scenes.setProperty ("s0", tree.getProperty ("table"), nullptr);
        scenes.setProperty ("s1", "garbage", nullptr);
        tree.removeProperty ("table", nullptr);
        tree.appendChild (scenes, nullptr);
        tree.setProperty ("editScene", 1, nullptr);
        juce::MemoryBlock old;
        juce::AudioProcessor::copyXmlToBinary (*tree.createXml(), old);
        proc->setCurrentProgram (7);
        proc->setStateInformation (old.getData(), (int) old.getSize());
        const bool imported = std::abs (g->getTable().ratio[1] - std::exp2 (4.0f / 12.0f)) < 0.01f;
        std::printf ("old project import: %s\n", imported ? "ok" : "FAILED");
        failures += imported ? 0 : 1;
    }

    // editor snapshot
    proc->setCurrentProgram (argc > 3 ? std::atoi (argv[3]) : 0);
    render (*proc, 3.0, true);
    std::unique_ptr<juce::AudioProcessorEditor> editor (proc->createEditor());
    editor->setSize (editor->getWidth(), editor->getHeight());
    const float scale = argc > 2 ? (float) std::atof (argv[2]) : 1.0f;
    auto image = editor->createComponentSnapshot (editor->getLocalBounds(), true, scale);
    juce::File out (argc > 1 ? juce::String (argv[1]) : juce::String ("editor.png"));
    out.deleteFile();
    juce::FileOutputStream stream (out);
    juce::PNGImageFormat().writeImageToStream (image, stream);
    std::printf ("editor %dx%d -> %s\n", editor->getWidth(), editor->getHeight(), out.getFullPathName().toRawUTF8());

    editor.reset();
    proc->releaseResources();
    std::printf (failures == 0 ? "ALL OK\n" : "FAILURES: %d\n", failures);
    return failures == 0 ? 0 : 1;
}
