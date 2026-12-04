#include "PluginEditor.h"

namespace
{
constexpr int margin = 8;
constexpr int gap = 6;
constexpr int titleBarHeight = 20;
constexpr int topBarBottom = 52;
constexpr int row1Y = 58, row1H = 150;
constexpr int rowH = 90;
constexpr int rowY[4] { 214, 310, 406, 502 };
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
    content.setBounds (0, 0, designWidth, designHeight);

    buildRows();

    tooltips = std::make_unique<juce::TooltipWindow> (&content, 700);

    setResizable (true, true);
    setResizeLimits (designWidth * 6 / 10, designHeight * 6 / 10, designWidth * 2, designHeight * 2);
    if (auto* c = getConstrainer())
        c->setFixedAspectRatio ((double) designWidth / (double) designHeight);
    setSize (designWidth, designHeight);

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

    // ---- row 2: Spectrum, Colour, FFT // Artifacts
    {
        auto& source = make<ChoiceBox> ("SOURCE", "Load...", sources::names(), [this] (int i)
        {
            proc.loadSource (i);
            partialEditor->reload();
        });
        source.setTooltip ("Replace the drawn partials with a starting spectrum");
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


        Row row {
            { &panel ("Spectrum"), { { &source, nullptr, 1.9f, true }, { &knob ("spec_level", "LEVEL") },
                                     { &knob ("spec_partials", "PARTIALS") }, { &knob ("spec_stretch", "STRETCH") },
                                     { &knob ("spec_shift", "SHIFT") }, { &knob ("spec_tilt", "TILT") },
                                     { &sub }, { &subOct } } },
            { &panel ("Colour"), { { &knob ("col_oddeven", "ODD/EVN") }, { &knob ("col_sieve", "SIEVE") },
                                   { &knob ("col_detune", "DETUNE") }, { &knob ("col_beat", "BEAT") },
                                   { &shimmer }, { &shimmerRate },
                                   { &knob ("col_spread", "SPREAD") } } },
            { &panel ("FFT//Artifacts", true), { { &choice ("art_rate", "RATE"), nullptr, 1.9f, true },
                                                 { &knob ("art_amount", "AMOUNT") }, { &knob ("art_octave", "OCTAVE") },
                                                 { &knob ("art_smooth", "SMOOTH") }, { &knob ("art_crush", "CRUSH") },
                                                 { &knob ("art_lossy", "LOSSY") } } },
        };
        rows[0] = std::move (row);
    }

    // ---- row 3: GRN, Filter, Pitch
    rows[1] = Row {
        { &panel ("GRN"), { { &knob ("grn_level", "LEVEL") }, { &knob ("grn_position", "POSITION") },
                            { &knob ("grn_scan", "SCAN") }, { &knob ("grn_size", "SIZE") },
                            { &knob ("grn_density", "DENSITY") }, { &knob ("grn_spray", "SPRAY") },
                            { &knob ("grn_jitter", "JITTER") }, { &knob ("grn_reverse", "REVERSE") },
                            { &knob ("grn_octjump", "OCT JUMP") } } },
        { &panel ("Filter"), { { &choice ("flt_type", "TYPE"), nullptr, 1.9f, true }, { &knob ("flt_cutoff", "CUTOFF") },
                               { &knob ("flt_res", "RES") }, { &knob ("flt_env", "ENV") }, { &knob ("flt_key", "KEY") },
                               { &knob ("flt_drive", "DRIVE") } } },
        { &panel ("Pitch"), { { &knob ("pit_coarse", "COARSE") }, { &knob ("pit_fine", "FINE") },
                              { &knob ("pit_glide", "GLIDE") }, { &knob ("pit_bend", "BEND") } } },
    };

    // ---- row 4: Amp Env, Filter Env, LFO
    rows[2] = Row {
        { &panel ("Amp Env"), { { &knob ("amp_attack", "ATTACK") }, { &knob ("amp_decay", "DECAY") },
                                { &knob ("amp_sustain", "SUSTAIN") }, { &knob ("amp_release", "RELEASE") },
                                { &knob ("amp_velo", "VELO") }, { &knob ("amp_pluck", "PLUCK") } } },
        { &panel ("Filter Env"), { { &knob ("fen_attack", "ATTACK") }, { &knob ("fen_decay", "DECAY") },
                                   { &knob ("fen_sustain", "SUSTAIN") }, { &knob ("fen_release", "RELEASE") } } },
        { &panel ("LFO"), { { &choice ("lfo_shape", "SHAPE"), &choice ("lfo_sync", "SYNC"), 1.9f, true },
                            { &knob ("lfo_rate", "RATE") },
                            { &knob ("lfo_cutoff", "> CUTOFF") }, { &knob ("lfo_pos", "> POS") },
                            { &knob ("lfo_pitch", "> PITCH") }, { &knob ("lfo_stretch", "> STRETCH") },
                            { &knob ("lfo_fft", "> FFT") } } },
    };

    // ---- row 5: ST, CR, CHR, DLY, RVB, OUT
    rows[3] = Row {
        { &panel ("ST", true), { { &choice ("st_size", "SIZE"), nullptr, 1.9f, true }, { &knob ("st_chance", "CHANCE") },
                                 { &knob ("st_reverse", "REVERSE") } } },
        { &panel ("CR"), { { &knob ("cr_bits", "BITS") }, { &knob ("cr_down", "DOWN") }, { &knob ("cr_mix", "MIX") } } },
        { &panel ("CHR"), { { &knob ("chr_mix", "CHORUS") }, { &knob ("chr_rate", "RATE") } } },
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
    for (int r = 0; r < 4; ++r)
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

    // row 1: the partials over the whole width
    partialsPanel->setBounds (margin, row1Y, designWidth - 2 * margin, row1H);
    partialEditor->setBounds (partialsPanel->getBounds().withTrimmedTop (Panel::headerHeight + 2).reduced (4, 3));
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
    for (int i = 0; i < proc.getNumPrograms(); ++i)
        menu.addItem (i + 1, juce::String (i + 1).paddedLeft ('0', 2) + "  " + proc.getProgramName (i), true,
                      i == proc.getCurrentProgram());
    juce::Component::SafePointer<GranaEditor> safe (this);
    menu.showMenuAsync (juce::PopupMenu::Options().withTargetScreenArea (content.localAreaToGlobal (programBox)),
                        [safe] (int result)
                        {
                            if (safe != nullptr && result > 0)
                                safe->proc.setCurrentProgram (result - 1);
                        });
}

void GranaEditor::timerCallback()
{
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
