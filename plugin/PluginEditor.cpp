#include "PluginEditor.h"

namespace
{
constexpr int margin = 8;
constexpr int gap = 6;
constexpr int titleBarHeight = 20;
constexpr int topBarBottom = 52;
constexpr int row1Y = 58, row1H = 150;
constexpr int rowH = 90;
constexpr int rowY[6] { 214, 310, 406, 502, 626, 722 };
constexpr int drawerY = 598;
constexpr int arpWidth = 300;
const char* const productTitle = "SQRT MACHINE";
} // namespace

template <typename T, typename... Args>
T& GranaEditor::make (Args&&... args)
{
    auto component = std::make_unique<T> (std::forward<Args> (args)...);
    T& ref = *component;
    content.addAndMakeVisible (ref);
    owned.push_back (std::move (component));
    return ref;
}

juce::RangedAudioParameter& GranaEditor::param (const char* id)
{
    auto* p = proc.state.getParameter (id);
    jassert (p != nullptr);
    return *p;
}

ValueBox& GranaEditor::knob (const char* id, const char* label) { return make<ValueBox> (param (id), label); }
ChoiceBox& GranaEditor::choice (const char* id, const char* label) { return make<ChoiceBox> (param (id), label); }
Panel& GranaEditor::panel (const char* title, bool inverted) { return make<Panel> (title, inverted); }

GranaEditor::GranaEditor (GranaProcessor& p) : AudioProcessorEditor (p), proc (p)
{
    setLookAndFeel (&lookAndFeel);
    addAndMakeVisible (content);
    content.setBounds (0, 0, designWidth, closedHeight);

    buildRows();

    tooltips = std::make_unique<juce::TooltipWindow> (&content, 700);

    setResizable (true, true);
    drawerOpen = ! proc.effectsOpen.load();   // force the first update
    setDrawerOpen (proc.effectsOpen.load());

    timerCallback();   // first paint already shows the real state
    startTimerHz (30);
}

GranaEditor::~GranaEditor()
{
    stopTimer();
    tooltips.reset();
    setLookAndFeel (nullptr);
}

void GranaEditor::paint (juce::Graphics& g)
{
    g.fillAll (retro::paper);
}

void GranaEditor::setDrawerOpen (bool open)
{
    const bool changed = open != drawerOpen;
    drawerOpen = open;
    proc.effectsOpen = open;
    drawerBar->setOpen (open);
    for (int r = 4; r < numRows; ++r)
        for (auto& pr : rows[r])
        {
            pr.panel->setVisible (open);
            for (auto& item : pr.items)
                for (auto* c : { item.first, item.second })
                    if (c != nullptr)
                        c->setVisible (open);
        }
    if (! changed)
        return;

    // the window grows or shrinks at the bottom, at the same scale
    const int h = open ? openHeight : closedHeight;
    const float scale = getWidth() > 0 ? (float) getWidth() / (float) designWidth : 1.0f;
    content.setSize (designWidth, h);
    setResizeLimits (designWidth * 6 / 10, h * 6 / 10, designWidth * 2, h * 2);
    if (auto* c = getConstrainer())
        c->setFixedAspectRatio ((double) designWidth / (double) h);
    setSize (juce::roundToInt (scale * (float) designWidth), juce::roundToInt (scale * (float) h));
}

juce::String GranaEditor::effectsSummary()
{
    auto on = [this] (const char* id) { return param (id).getValue() > 0.0f; };
    juce::StringArray used;
    if (on ("st_chance")) used.add ("STUTTER");
    if (on ("cr_mix")) used.add ("CRUSH");
    if (on ("ph_mix")) used.add ("PHASER");
    if (on ("fl_mix")) used.add ("FLANGER");
    if (on ("chr_mix")) used.add ("CHORUS");
    if (on ("dly_mix")) used.add ("DELAY");
    if (on ("rvb_mix")) used.add ("REVERB");
    return used.isEmpty() ? juce::String ("all off") : "on: " + used.joinIntoString ("  ");
}

void GranaEditor::resized()
{
    const float scale = (float) getWidth() / (float) designWidth;
    content.setTransform (juce::AffineTransform::scale (scale));
}

void GranaEditor::buildRows()
{
    using Row = std::vector<PanelRow>;

    // ---- top bar
    prevButton = &make<RetroButton> ("<");
    nextButton = &make<RetroButton> (">");
    mutateButton = &make<RetroButton> ("MUTATE", true);
    freezeButton = &make<RetroButton> ("FREEZE");
    prevButton->onClick = [this] { stepProgram (-1); };
    nextButton->onClick = [this] { stepProgram (+1); };
    mutateButton->onClick = [this]
    {
        proc.mutateTable();
        partialEditor->reload();
    };
    mutateButton->setTooltip ("Randomly nudge the drawn partials");
    freezeButton->bindToggle (param ("freeze"));
    freezeButton->setTooltip ("Freeze the grain buffer and the spectrum of the artifacts");

    // ---- row 1: partials
    partialsPanel = &panel ("PARTIALS");
    partialEditor = &make<PartialEditor> (proc);
    partialEditor->setTooltip ("Draw to set levels. Alt-drag a partial to retune it. Double-click mutes. Right-click for more.");

    // ---- row 1, right: the harmonic arpeggiator
    arpPanel = &panel ("Harmonic Arp", true);
    arpMode = &choice ("arp_mode", "MODE");
    arpMode->setTooltip ("Patterns that strike the drawn partials: Up, Down, Up/Down, Random, Strum (harp sweep), "
                         "Strike (all at once, mallet), Rain (random drops), Sweep (a gliding spotlight)");
    arpRate = &choice ("arp_rate", "RATE");
    arpRate->setTooltip ("One step, in time with the song");
    arpScreen = &make<ArpScreen> (proc, param ("arp_mode"), param ("arp_low"), param ("arp_high"));
    arpScreen->setTooltip ("The drawn partials by pitch, lit as they are struck. Drag across to draw the region "
                           "the arpeggio plays (the others keep sounding as drawn), drag an edge to move it, "
                           "double-click for all");
    arpKnobs[0] = &knob ("arp_decay", "DECAY");
    arpKnobs[0]->setTooltip ("How long a struck partial rings (Strike: the high ones ring shorter)");
    arpKnobs[1] = &knob ("arp_bed", "BED");
    arpKnobs[1]->setTooltip ("Level of the partials between strikes: 0 = pure arpeggio, 1 = the full sound");
    arpKnobs[2] = &knob ("arp_width", "WIDTH");
    arpKnobs[2]->setTooltip ("Up/Down/Random: partials per step. Strum: how slow the sweep. Rain: drops per step. "
                             "Sweep: width of the spotlight");
    arpKnobs[3] = &knob ("arp_human", "HUMAN");
    arpKnobs[3]->setTooltip ("Random accents and a little late timing");

    // ---- row 2: Spectrum, Colour, FFT // Artifacts
    {
        auto& source = make<ChoiceBox> ("SOURCE", "Drawn", sources::names(), [this] (int i)
        {
            proc.loadSource (i);
            partialEditor->reload();
            showSource();
        });
        sourceBox = &source;
        source.enableArrows (sources::names().size() - 1);   // the arrows skip the last item, Clear
        source.setTooltip ("The spectrum the drawn partials start from (* = redrawn since). "
                           "< > load the previous or next one, click the name for the list");
        {
            std::vector<ChoiceBox::Section> groups;
            for (const auto& section : sources::sections())
                groups.push_back ({ section.first, section.title, section.newColumn });
            source.setSections (std::move (groups));
        }

        auto& sub = knob ("spec_sub", "SUB");
        sub.setTooltip ("Sine under the note. It follows STRETCH and SHIFT, so it stays in tune with the partials");
        auto& subOct = knob ("spec_suboct", "SUB OCT");
        subOct.setTooltip ("SUB one or two octaves down");
        auto& shimmer = knob ("col_shimmer", "SHIMMER");
        shimmer.setTooltip ("Partials glint and drift in the stereo field, the high ones most");
        auto& shimmerRate = knob ("col_shmrate", "SHM RATE");
        shimmerRate.setTooltip ("Glint speed of the fundamental; higher partials glint faster");
        auto& artMode = choice ("art_mode", "MODE");
        artMode.setTooltip ("Hold: spectral sample & hold. Bloom: notes keep ringing into a wash. Shuffle: bands trade "
                            "places. Echo: every frequency echoes on its own delay. Rewind: plays the last RATE backwards. "
                            "Whisper: turns into breath. Robot: metallic buzz");


        Row row {
            { &panel ("Spectrum"), { { &source, nullptr, 2.4f, true }, { &knob ("spec_level", "LEVEL") },
                                     { &knob ("spec_partials", "PARTIALS") }, { &knob ("spec_stretch", "STRETCH") },
                                     { &knob ("spec_shift", "SHIFT") }, { &knob ("spec_tilt", "TILT") },
                                     { &sub }, { &subOct } } },
            { &panel ("Colour"), { { &knob ("col_oddeven", "ODD/EVN") }, { &knob ("col_sieve", "SIEVE") },
                                   { &knob ("col_detune", "DETUNE") }, { &knob ("col_beat", "BEAT") },
                                   { &shimmer }, { &shimmerRate },
                                   { &knob ("col_spread", "SPREAD") } } },
            { &panel ("FFT//Artifacts", true), { { &artMode, &choice ("art_rate", "RATE"), 1.9f, true },
                                                 { &knob ("art_amount", "AMOUNT") }, { &knob ("art_octave", "OCTAVE") },
                                                 { &knob ("art_smooth", "SMOOTH") }, { &knob ("art_crush", "CRUSH") },
                                                 { &knob ("art_lossy", "LOSSY") } } },
        };
        rows[0] = std::move (row);
    }

    // ---- row 3: GRN, Filter
    rows[1] = Row {
        { &panel ("GRN"), { { &knob ("grn_level", "LEVEL") }, { &knob ("grn_position", "POSITION") },
                            { &knob ("grn_scan", "SCAN") }, { &knob ("grn_size", "SIZE") },
                            { &knob ("grn_density", "DENSITY") }, { &knob ("grn_spray", "SPRAY") },
                            { &knob ("grn_jitter", "JITTER") }, { &knob ("grn_reverse", "REVERSE") },
                            { &knob ("grn_octjump", "OCT JUMP") } } },
        { &panel ("Filter"), { { &choice ("flt_type", "TYPE"), nullptr, 1.9f, true }, { &knob ("flt_cutoff", "CUTOFF") },
                               { &knob ("flt_res", "RES") }, { &knob ("flt_env", "ENV") }, { &knob ("flt_key", "KEY") },
                               { &knob ("flt_drive", "DRIVE") } } },
    };

    // ---- row 4: Amp Env, Filter Env, Pitch
    auto& voiceMode = choice ("pit_mode", "VOICES");
    voiceMode.setTooltip ("Poly: 8 voices. Mono: one voice, every note attacks. Legato: one voice, overlapping notes "
                          "slide without a new attack. Releasing a key goes back to the one still held");
    auto& glide = knob ("pit_glide", "GLIDE");
    glide.setTooltip ("Time to slide from the last note to the new one (ms). Mono and Legato glide like a "
                      "monosynth; Poly glides each new voice from the last note");
    rows[2] = Row {
        { &panel ("Amp Env"), { { &knob ("amp_attack", "ATTACK") }, { &knob ("amp_decay", "DECAY") },
                                { &knob ("amp_sustain", "SUSTAIN") }, { &knob ("amp_release", "RELEASE") },
                                { &knob ("amp_velo", "VELO") }, { &knob ("amp_pluck", "PLUCK") } } },
        { &panel ("Filter Env"), { { &knob ("fen_attack", "ATTACK") }, { &knob ("fen_decay", "DECAY") },
                                   { &knob ("fen_sustain", "SUSTAIN") }, { &knob ("fen_release", "RELEASE") } } },
        { &panel ("Pitch"), { { &voiceMode, nullptr, 1.9f, true }, { &knob ("pit_coarse", "COARSE") },
                              { &knob ("pit_fine", "FINE") }, { &glide }, { &knob ("pit_bend", "BEND") } } },
    };

    // ---- row 5: LFO 1, LFO 2 (same destinations; the two add up)
    {
        auto lfoPanel = [this] (const char* title, const juce::String& prefix) -> PanelRow
        {
            const juce::StringArray ids { prefix + "shape", prefix + "sync", prefix + "rate", prefix + "cutoff",
                                    prefix + "pos", prefix + "pitch", prefix + "stretch", prefix + "fft" };
            return { &panel (title), { { &choice (ids[0].toRawUTF8(), "SHAPE"), &choice (ids[1].toRawUTF8(), "SYNC"), 1.9f, true },
                                       { &knob (ids[2].toRawUTF8(), "RATE") },
                                       { &knob (ids[3].toRawUTF8(), "> CUTOFF") }, { &knob (ids[4].toRawUTF8(), "> POS") },
                                       { &knob (ids[5].toRawUTF8(), "> PITCH") }, { &knob (ids[6].toRawUTF8(), "> STRETCH") },
                                       { &knob (ids[7].toRawUTF8(), "> FFT") } } };
        };
        rows[3] = Row { lfoPanel ("LFO 1", "lfo_"), lfoPanel ("LFO 2", "lfo2_") };
    }

    // ---- effects drawer: a bar that folds two rows of effects in and out
    drawerBar = &make<DrawerBar> ("EFFECTS");
    drawerBar->setTooltip ("Click to fold the effects out or in");
    drawerBar->onToggle = [this] { setDrawerOpen (! drawerOpen); };
    {
        auto& stages = choice ("ph_stages", "STAGES");
        stages.setTooltip ("All-pass stages: 4 and 6 soft and vocal, 8 and 12 deep and swirling");
        auto& phRes = knob ("ph_res", "RES");
        phRes.setTooltip ("Feedback: sharper, singing notches");
        auto& phFreq = knob ("ph_freq", "FREQ");
        phFreq.setTooltip ("Centre of the sweep");
        auto& flFb = knob ("fl_feedback", "FEEDBK");
        flFb.setTooltip ("Positive: metallic and ringing. Negative: hollow");
        auto& flTime = knob ("fl_time", "TIME");
        flTime.setTooltip ("Delay in ms: short = jet flanging, long = chorus and slapback");
        rows[4] = Row {
            { &panel ("Phaser", true), { { &stages, nullptr, 1.9f, true }, { &knob ("ph_rate", "RATE") },
                                         { &knob ("ph_depth", "SWEEP") }, { &phFreq }, { &phRes },
                                         { &knob ("ph_mix", "MIX") } } },
            { &panel ("Flanger", true), { { &flTime }, { &knob ("fl_rate", "RATE") }, { &knob ("fl_depth", "SWEEP") },
                                          { &flFb }, { &knob ("fl_mix", "MIX") } } },
            { &panel ("CHR"), { { &knob ("chr_mix", "CHORUS") }, { &knob ("chr_rate", "RATE") } } },
        };
    }
    rows[5] = Row {
        { &panel ("ST", true), { { &choice ("st_size", "SIZE"), nullptr, 1.9f, true }, { &knob ("st_chance", "CHANCE") },
                                 { &knob ("st_reverse", "REVERSE") } } },
        { &panel ("CR"), { { &knob ("cr_bits", "BITS") }, { &knob ("cr_down", "DOWN") }, { &knob ("cr_mix", "MIX") } } },
        { &panel ("DLY"), { { &choice ("dly_time", "TIME"), nullptr, 1.9f, true }, { &knob ("dly_feedback", "FEEDBK") },
                            { &knob ("dly_tone", "TONE") }, { &knob ("dly_mix", "MIX") } } },
        { &panel ("RVB"), { { &knob ("rvb_size", "SIZE") }, { &knob ("rvb_damp", "DAMP") }, { &knob ("rvb_mix", "MIX") } } },
        { &panel ("OUT"), { { &knob ("out_width", "WIDTH") }, { &knob ("out_volume", "VOLUME") } } },
    };

    // panels sit behind their controls
    for (auto& component : owned)
        if (dynamic_cast<Panel*> (component.get()) != nullptr)
            component->toBack();

    layoutTop();
    drawerBar->setBounds (margin, drawerY, designWidth - 2 * margin, DrawerBar::height);
    for (int r = 0; r < numRows; ++r)
        layoutRow (rows[r], rowY[r], rowH);
}

void GranaEditor::layoutTop()
{
    // top bar
    programBox = { 116, 26, 36, 20 };
    prevButton->setBounds (90, 26, 22, 20);
    nextButton->setBounds (156, 26, 22, 20);
    mutateButton->setBounds (200, 25, 104, 22);
    freezeButton->setBounds (316, 25, 104, 22);
    infoArea = { 440, 22, designWidth - 440 - margin - 4, 28 };

    // row 1: the partials, and the arpeggiator on the right
    partialsPanel->setBounds (margin, row1Y, designWidth - 2 * margin - gap - arpWidth, row1H);
    partialEditor->setBounds (partialsPanel->getBounds().withTrimmedTop (Panel::headerHeight + 2).reduced (4, 3));

    arpPanel->setBounds (designWidth - margin - arpWidth, row1Y, arpWidth, row1H);
    auto inner = arpPanel->getBounds().withTrimmedTop (Panel::headerHeight + 2).reduced (7, 3);
    auto top = inner.removeFromTop (ChoiceBox::preferredHeight);
    arpMode->setBounds (top.removeFromLeft (top.getWidth() * 11 / 20).withTrimmedRight (8));
    arpRate->setBounds (top.withTrimmedRight (3));
    auto knobs = inner.removeFromBottom (ValueBox::preferredHeight);
    arpScreen->setBounds (inner.reduced (0, 4).withTrimmedRight (3));
    const int kw = knobs.getWidth() / 4;
    for (int i = 0; i < 4; ++i)
        arpKnobs[i]->setBounds (knobs.getX() + i * kw, knobs.getY(), kw, ValueBox::preferredHeight);
}

void GranaEditor::layoutRow (std::vector<PanelRow>& row, int y, int height)
{
    constexpr int pad = 7;
    float totalUnits = 0.0f;
    for (auto& pr : row)
        for (auto& item : pr.items)
            totalUnits += item.units;

    const int panels = (int) row.size();
    const float unit = (float) (designWidth - 2 * margin - gap * (panels - 1) - 2 * pad * panels) / totalUnits;

    float x = (float) margin;
    for (int i = 0; i < panels; ++i)
    {
        auto& pr = row[(size_t) i];
        float units = 0.0f;
        for (auto& item : pr.items)
            units += item.units;

        int w = juce::roundToInt (units * unit) + 2 * pad;
        if (i == panels - 1)
            w = designWidth - margin - juce::roundToInt (x);
        pr.panel->setBounds (juce::roundToInt (x), y, w, height);

        const int top = y + Panel::headerHeight + 2;
        const int inner = height - Panel::headerHeight - 2 - 4;
        float cx = x + (float) pad;
        for (auto& item : pr.items)
        {
            const int iw = juce::roundToInt (item.units * unit);
            const int ix = juce::roundToInt (cx);
            if (! item.choice)
            {
                item.first->setBounds (ix, top + (inner - ValueBox::preferredHeight) / 2, iw, ValueBox::preferredHeight);
            }
            else if (item.second == nullptr)
            {
                item.first->setBounds (ix + 2, top + (inner - ChoiceBox::preferredHeight) / 2, iw - 6, ChoiceBox::preferredHeight);
            }
            else
            {
                const int h = inner / 2;
                item.first->setBounds (ix + 2, top + 1, iw - 6, h);
                item.second->setBounds (ix + 2, top + 1 + h, iw - 6, h);
            }
            cx += (float) iw;
        }
        x += (float) w + (float) gap;
    }
}

void GranaEditor::stepProgram (int delta)
{
    const int count = proc.getNumPrograms();
    proc.setCurrentProgram ((proc.getCurrentProgram() + delta + count) % count);
}

void GranaEditor::showProgramMenu()
{
    juce::PopupMenu menu;
    const auto sections = presets::sections();
    for (int i = 0; i < proc.getNumPrograms(); ++i)
    {
        for (const auto& [first, title] : sections)
            if (first == i)
            {
                if (i > 0 && title.isNotEmpty() && (title == "Impacts" || title == "Bells & metal"))
                    menu.addColumnBreak();
                if (title.isNotEmpty())
                    menu.addSectionHeader (title);
                else if (i > 0)
                    menu.addSeparator();
            }
        menu.addItem (i + 1, juce::String (i + 1).paddedLeft ('0', 2) + "  " + proc.getProgramName (i), true,
                      i == proc.getCurrentProgram());
    }
    juce::Component::SafePointer<GranaEditor> safe (this);
    menu.showMenuAsync (juce::PopupMenu::Options().withTargetScreenArea (content.localAreaToGlobal (programBox)),
                        [safe] (int result)
                        {
                            if (safe != nullptr && result > 0)
                                safe->proc.setCurrentProgram (result - 1);
                        });
}

void GranaEditor::showSource()
{
    sourceBox->setCurrent (proc.getSourceIndex(), proc.isSourceEdited() ? " *" : "");
}

void GranaEditor::timerCallback()
{
    arpScreen->refresh();
    showSource();
    drawerBar->setSummary (drawerOpen ? juce::String() : effectsSummary());
    if (proc.getTableVersion() != shownTableVersion)
    {
        shownTableVersion = proc.getTableVersion();
        partialEditor->reload();
    }
    if (proc.getCurrentProgram() != shownProgram || proc.getLastNote() != shownNote)
    {
        shownProgram = proc.getCurrentProgram();
        shownNote = proc.getLastNote();
        content.repaint (0, titleBarHeight, designWidth, topBarBottom - titleBarHeight);
    }
}

// ---- static chrome: window title, top bar, help line -----------------------

void GranaEditor::Content::paint (juce::Graphics& g)
{
    using namespace retro;
    auto& e = owner;
    const auto all = getLocalBounds();

    g.fillAll (paper);
    g.setColour (ink);
    g.drawRect (all, 1);

    // window title bar
    auto title = all.withHeight (titleBarHeight);
    stripes (g, title.reduced (3, 4).withTrimmedTop (1));
    g.fillRect (0, titleBarHeight, all.getWidth(), 1);
    g.setFont (font (12.0f));
    const int tw = juce::GlyphArrangement::getStringWidthInt (font (12.0f), productTitle) + 20;
    auto titleBox = juce::Rectangle<int> (tw, titleBarHeight - 2).withCentre ({ all.getCentreX(), titleBarHeight / 2 });
    g.setColour (paper);
    g.fillRect (titleBox);
    g.setColour (ink);
    g.drawText (productTitle, titleBox, juce::Justification::centred, false);

    // top bar
    g.fillRect (0, topBarBottom, all.getWidth(), 1);
    g.setFont (font (12.0f));
    g.drawText ("Program:", 12, 22, 74, 28, juce::Justification::centredLeft, false);
    g.fillRect (e.programBox);
    g.setColour (paper);
    g.drawText (juce::String (e.proc.getCurrentProgram() + 1).paddedLeft ('0', 2), e.programBox,
                juce::Justification::centred, false);

    g.setColour (ink);
    const int note = e.proc.getLastNote();
    const juce::String root = note >= 0 ? juce::MidiMessage::getMidiNoteName (note, true, true, 3) : "--";
    const juce::String info = "Root: " + root + "    Voices: " + juce::String (ENGINE_VOICES) + "    Partials: "
                            + juce::String (SPECTRUM_PARTIALS) + "    Grains: " + juce::String (GRANULAR_MAX_GRAINS) + "/voice";
    g.drawText (info, e.infoArea, juce::Justification::centredLeft, false);
    g.drawText (e.proc.getProgramName (e.proc.getCurrentProgram()), e.infoArea, juce::Justification::centredRight, false);
}

void GranaEditor::Content::mouseDown (const juce::MouseEvent& event)
{
    if (owner.programBox.contains (event.getPosition()))
        owner.showProgramMenu();
}
