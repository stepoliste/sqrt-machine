// Headless check of the plugin: presets, audio, state round trip, and a PNG of the editor.
#include <juce_audio_formats/juce_audio_formats.h>
#include <juce_audio_processors/juce_audio_processors.h>
#include <juce_gui_basics/juce_gui_basics.h>

#include "../plugin/PluginProcessor.h"

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <vector>

juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter();

static std::vector<float> recorded;   // interleaved stereo of the last render, when recording

static float render (juce::AudioProcessor& p, double seconds, bool notes, bool record = false)
{
    const int block = 512;
    recorded.clear();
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
        if (record)
            for (int i = 0; i < block; ++i)
                for (int c = 0; c < 2; ++c)
                    recorded.push_back (buffer.getSample (c, i));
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
        const char* wavDir = std::getenv ("PRESET_WAV_DIR");
        const float peak = render (*proc, 6.0, true, wavDir != nullptr);
        if (wavDir != nullptr)
        {
            juce::File f = juce::File (wavDir).getChildFile (juce::String (i + 1).paddedLeft ('0', 2) + " "
                                                             + proc->getProgramName (i) + ".wav");
            f.deleteFile();
            juce::WavAudioFormat wav;
            std::unique_ptr<juce::AudioFormatWriter> writer (wav.createWriterFor (new juce::FileOutputStream (f), 48000.0,
                                                                                    2, 32, {}, 0));
            juce::AudioBuffer<float> b (2, (int) recorded.size() / 2);
            for (int n = 0; n < b.getNumSamples(); ++n)
                for (int c = 0; c < 2; ++c)
                    b.setSample (c, n, recorded[(size_t) (2 * n + c)]);
            writer->writeFromAudioSampleBuffer (b, 0, b.getNumSamples());
        }
        // every LFO amount starts at 0
        for (auto id : { "lfo_cutoff", "lfo_pos", "lfo_pitch", "lfo_stretch", "lfo_fft", "lfo2_cutoff", "lfo2_pos",
                         "lfo2_pitch", "lfo2_stretch", "lfo2_fft" })
        {
            auto* lp = dynamic_cast<GranaProcessor*> (proc.get())->state.getParameter (id);
            if (std::abs (lp->convertFrom0to1 (lp->getValue())) > 1e-6f)
            {
                std::printf ("  LFO amount %s is not 0\n", id);
                ++failures;
            }
        }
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

        // a project from before LFO 2, ARP and the artifacts modes: those start from their defaults,
        // whatever the plugin was playing before
        for (auto id : { "arp_mode", "arp_rate", "arp_decay", "art_mode", "lfo2_shape", "lfo2_cutoff" })
            tree.removeChild (tree.getChildWithProperty ("id", id), nullptr);
        juce::MemoryBlock older;
        juce::AudioProcessor::copyXmlToBinary (*tree.createXml(), older);
        for (int i = 0; i < proc->getNumPrograms(); ++i)
            if (proc->getProgramName (i) == "Echo Prism")
                proc->setCurrentProgram (i);
        g->state.getParameter ("lfo2_cutoff")->setValueNotifyingHost (1.0f);
        proc->setStateInformation (older.getData(), (int) older.getSize());
        const bool defaults = g->state.getParameter ("arp_mode")->getValue() == 0.0f
                              && g->state.getParameter ("art_mode")->getValue() == 0.0f
                              && std::abs (g->state.getParameter ("lfo2_cutoff")->convertFrom0to1 (
                                     g->state.getParameter ("lfo2_cutoff")->getValue())) < 1e-6f;
        std::printf ("pre-arp project import: %s\n", defaults ? "ok" : "FAILED");
        failures += defaults ? 0 : 1;
    }

    {
        const int unknown = presets::unknownIds (g->state);
        std::printf ("preset ids: %s\n", unknown == 0 ? "ok" : "UNKNOWN IDS");
        failures += unknown;
    }

    // every SOURCE: something to hear (Clear excepted), finite, the name kept by the project
    {
        int bad = 0;
        for (int i = 0; i < sources::names().size(); ++i)
        {
            spectrum_table t;
            sources::build (i, t);
            float sum = 0.0f;
            bool finite = true;
            for (int k = 0; k < SPECTRUM_PARTIALS; ++k)
            {
                finite = finite && std::isfinite (t.amp[k]) && std::isfinite (t.ratio[k]) && std::isfinite (t.cents[k])
                         && t.ratio[k] > 0.0f;
                sum += t.amp[k];
            }
            const bool clear = sources::names()[i] == "Clear";
            if (! finite || (sum <= 0.0f) != clear)
            {
                std::printf ("source %s: BAD\n", sources::names()[i].toRawUTF8());
                ++bad;
            }
        }
        g->loadSource (sources::names().indexOf ("Singing Bowl"));
        juce::MemoryBlock withSource;
        proc->getStateInformation (withSource);
        proc->setCurrentProgram (3);
        proc->setStateInformation (withSource.getData(), (int) withSource.getSize());
        const bool kept = g->getSourceIndex() == sources::names().indexOf ("Singing Bowl") && ! g->isSourceEdited();
        std::printf ("sources: %d, %s, name kept by the project: %s\n", sources::names().size(),
                     bad == 0 ? "all ok" : "SOME BAD", kept ? "ok" : "FAILED");
        failures += bad + (kept ? 0 : 1);
    }

    // editor snapshot
    proc->setCurrentProgram (argc > 3 ? std::atoi (argv[3]) : 0);
    if (std::getenv ("PC_FX_OPEN") != nullptr)
        g->effectsOpen = true;
    if (const char* region = std::getenv ("PC_ARP_REGION"))   // "low,high" in octaves
    {
        auto parts = juce::StringArray::fromTokens (region, ",", "");
        for (auto [id, i] : { std::pair { "arp_low", 0 }, std::pair { "arp_high", 1 } })
        {
            auto* prm = g->state.getParameter (id);
            prm->setValueNotifyingHost (prm->convertTo0to1 (parts[i].getFloatValue()));
        }
    }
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
