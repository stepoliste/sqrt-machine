#include "PluginProcessor.h"
#include "PluginEditor.h"

GranaProcessor::GranaProcessor()
    : AudioProcessor (BusesProperties().withOutput ("Output", juce::AudioChannelSet::stereo(), true)),
      state (*this, nullptr, "GRANA", params::createLayout()),
      reader (state)
{
    presets::apply (0, state, table);
}

GranaProcessor::~GranaProcessor()
{
    const juce::SpinLock::ScopedLockType lock (engineLock);
    engine_destroy (synth);
    synth = nullptr;
}

bool GranaProcessor::isBusesLayoutSupported (const BusesLayout& layouts) const
{
    const auto out = layouts.getMainOutputChannelSet();
    return out == juce::AudioChannelSet::stereo() || out == juce::AudioChannelSet::mono();
}

void GranaProcessor::prepareToPlay (double sampleRate, int samplesPerBlock)
{
    engine* fresh = engine_create ((float) sampleRate);

    monoScratch.assign ((size_t) juce::jmax (8192, 2 * samplesPerBlock), 0.0f);

    {
        const juce::SpinLock::ScopedLockType lock (engineLock);
        engine_destroy (synth);
        synth = fresh;
    }

    publishTable();
    sustainDown = false;
    heldKeys.fill (false);
    sustainedKeys.fill (false);
    setLatencySamples (synth != nullptr ? engine_latency (synth) : 0);
}

void GranaProcessor::publishTable()
{
    const juce::ScopedLock lock (tableLock);
    if (synth != nullptr)
        engine_publish_table (synth, &table);
}

void GranaProcessor::processBlock (juce::AudioBuffer<float>& buffer, juce::MidiBuffer& midi)
{
    juce::ScopedNoDenormals noDenormals;
    const int numSamples = buffer.getNumSamples();

    if (synth == nullptr || buffer.getNumChannels() == 0)
    {
        buffer.clear();
        return;
    }

    reader.fill (engineParams);
    engine_set_params (synth, &engineParams);

    if (auto* head = getPlayHead())
    {
        if (auto pos = head->getPosition())
        {
            const double bpm = pos->getBpm().orFallback (120.0);
            const double ppq = pos->getPpqPosition().orFallback (0.0);
            engine_set_transport (synth, bpm, ppq, pos->getIsPlaying() ? 1 : 0);
        }
    }

    const bool mono = buffer.getNumChannels() == 1;
    if (mono && (size_t) numSamples > monoScratch.size())
    {
        buffer.clear();   // a mono host sending blocks bigger than announced: never seen in practice
        return;
    }
    float* left = buffer.getWritePointer (0);
    float* right = mono ? monoScratch.data() : buffer.getWritePointer (1);

    auto render = [&] (int from, int to)
    {
        if (to > from)
            engine_process (synth, left + from, right + from, to - from);
    };

    int done = 0;
    for (const auto meta : midi)
    {
        const int at = juce::jlimit (0, numSamples, meta.samplePosition);
        render (done, at);
        done = juce::jmax (done, at);

        const auto m = meta.getMessage();
        if (m.isNoteOn())
        {
            const int note = m.getNoteNumber();
            heldKeys[(size_t) note] = true;
            sustainedKeys[(size_t) note] = false;
            engine_note_on (synth, note, m.getFloatVelocity());
            lastNote.store (note);
        }
        else if (m.isNoteOff())
        {
            const int note = m.getNoteNumber();
            heldKeys[(size_t) note] = false;
            if (sustainDown)
                sustainedKeys[(size_t) note] = true;
            else
                engine_note_off (synth, note);
        }
        else if (m.isSustainPedalOn())
        {
            sustainDown = true;
        }
        else if (m.isSustainPedalOff())
        {
            sustainDown = false;
            for (int n = 0; n < 128; ++n)
                if (sustainedKeys[(size_t) n])
                {
                    sustainedKeys[(size_t) n] = false;
                    if (! heldKeys[(size_t) n])
                        engine_note_off (synth, n);
                }
        }
        else if (m.isPitchWheel())
        {
            engine_pitch_bend (synth, (float) (m.getPitchWheelValue() - 8192) / 8192.0f);
        }
        else if (m.isAllNotesOff() || m.isAllSoundOff())
        {
            heldKeys.fill (false);
            sustainedKeys.fill (false);
            engine_all_notes_off (synth);
        }
    }
    render (done, numSamples);

    if (mono)
    {
        juce::FloatVectorOperations::add (left, right, numSamples);
        juce::FloatVectorOperations::multiply (left, 0.5f, numSamples);
    }
    for (int ch = 2; ch < buffer.getNumChannels(); ++ch)
        buffer.clear (ch, 0, numSamples);
}

// ---- the drawn table ------------------------------------------------------

spectrum_table GranaProcessor::getTable() const
{
    const juce::ScopedLock lock (tableLock);
    return table;
}

void GranaProcessor::setTable (const spectrum_table& t)
{
    {
        const juce::ScopedLock lock (tableLock);
        table = t;
    }
    sourceEdited = true;
    const juce::SpinLock::ScopedLockType lock (engineLock);
    if (synth != nullptr)
        engine_publish_table (synth, &t);
}

void GranaProcessor::readArp (float* levels)
{
    const juce::SpinLock::ScopedLockType lock (engineLock);
    if (synth != nullptr)
        engine_read_arp (synth, levels);
    else
        std::fill (levels, levels + SPECTRUM_PARTIALS, 0.0f);
}

void GranaProcessor::mutateTable()
{
    auto t = getTable();
    spectrum_table_mutate (&t, 0.35f, (uint32_t) juce::Random::getSystemRandom().nextInt() | 1u);
    setTable (t);
}

void GranaProcessor::loadSource (int index)
{
    spectrum_table t;
    sources::build (index, t);
    setTable (t);
    sourceIndex = index;
    sourceEdited = false;
}

// ---- programs and state ---------------------------------------------------

void GranaProcessor::setCurrentProgram (int index)
{
    if (! juce::isPositiveAndBelow (index, presets::count()))
        return;

    currentProgram = index;
    sourceIndex = presets::source (index);
    sourceEdited = false;
    spectrum_table fresh;
    presets::apply (index, state, fresh);
    {
        const juce::ScopedLock lock (tableLock);
        table = fresh;
    }
    {
        const juce::SpinLock::ScopedLockType lock (engineLock);
        publishTable();
    }
    ++tableVersion;
}

static juce::String encodeTable (const spectrum_table& t)
{
    juce::MemoryBlock block (&t, sizeof t);
    return block.toBase64Encoding();
}

static bool decodeTable (const juce::String& text, spectrum_table& t)
{
    juce::MemoryBlock block;
    if (! block.fromBase64Encoding (text) || block.getSize() != sizeof t)
        return false;
    std::memcpy (&t, block.getData(), sizeof t);
    return true;
}

void GranaProcessor::getStateInformation (juce::MemoryBlock& destData)
{
    auto tree = state.copyState();
    {
        const juce::ScopedLock lock (tableLock);
        tree.setProperty ("table", encodeTable (table), nullptr);
    }
    tree.setProperty ("program", currentProgram, nullptr);
    // by name: the menu order may change between versions
    tree.setProperty ("source", sources::names()[sourceIndex.load()], nullptr);
    tree.setProperty ("sourceEdited", sourceEdited.load(), nullptr);
    tree.setProperty ("effectsOpen", effectsOpen.load(), nullptr);

    if (auto xml = tree.createXml())
        copyXmlToBinary (*xml, destData);
}

void GranaProcessor::setStateInformation (const void* data, int sizeInBytes)
{
    auto xml = getXmlFromBinary (data, sizeInBytes);
    if (xml == nullptr || ! xml->hasTagName (state.state.getType()))
        return;

    auto tree = juce::ValueTree::fromXml (*xml);
    // projects saved with the old four scenes keep the first one
    auto oldScenes = tree.getChildWithName ("SCENES");
    const juce::String text = tree.hasProperty ("table") ? tree.getProperty ("table").toString()
                                                         : oldScenes.getProperty ("s0").toString();
    currentProgram = tree.getProperty ("program", 0);
    sourceIndex = sources::names().indexOf (tree.getProperty ("source").toString());   // -1: older projects
    sourceEdited = (bool) tree.getProperty ("sourceEdited", false);
    tree.removeProperty ("source", nullptr);
    tree.removeProperty ("sourceEdited", nullptr);
    effectsOpen = (bool) tree.getProperty ("effectsOpen", false);
    tree.removeProperty ("effectsOpen", nullptr);
    tree.removeChild (oldScenes, nullptr);
    tree.removeProperty ("table", nullptr);
    tree.removeProperty ("editScene", nullptr);
    // parameters the project does not know yet (LFO 2, ARP, artifacts mode) start from their defaults
    std::vector<juce::RangedAudioParameter*> unknown;
    for (auto* p : getParameters())
        if (auto* ranged = dynamic_cast<juce::RangedAudioParameter*> (p))
            if (! tree.getChildWithProperty ("id", ranged->paramID).isValid())
                unknown.push_back (ranged);

    state.replaceState (tree);
    for (auto* p : unknown)
        p->setValueNotifyingHost (p->getDefaultValue());

    {
        const juce::ScopedLock lock (tableLock);
        decodeTable (text, table);
    }
    {
        const juce::SpinLock::ScopedLockType lock (engineLock);
        publishTable();
    }
    ++tableVersion;
}

juce::AudioProcessorEditor* GranaProcessor::createEditor()
{
    return new GranaEditor (*this);
}

juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new GranaProcessor();
}
