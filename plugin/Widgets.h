#pragma once

#include <juce_gui_basics/juce_gui_basics.h>
#include <juce_audio_processors/juce_audio_processors.h>

#include "spectrum.h"
#include "engine.h"

#include <functional>
#include <vector>

// One-bit "classic Mac" look: black ink on white paper, Chicago everywhere.
namespace retro
{
inline const juce::Colour ink { 0xff000000 };
inline const juce::Colour paper { 0xffffffff };
inline const juce::Colour faint { 0xff9a9a9a };

juce::Typeface::Ptr typeface();
juce::Font font (float height);

void stripes (juce::Graphics& g, juce::Rectangle<int> area);
void shadowBox (juce::Graphics& g, juce::Rectangle<int> box, bool thickBorder = false);
void dottedLine (juce::Graphics& g, float x0, float y0, float x1, float y1);

class LookAndFeel : public juce::LookAndFeel_V4
{
public:
    LookAndFeel();
    juce::Typeface::Ptr getTypefaceForFont (const juce::Font&) override;
    juce::Font getPopupMenuFont() override { return font (12.0f); }
    void drawPopupMenuBackground (juce::Graphics&, int width, int height) override;
    void drawPopupMenuItem (juce::Graphics&, const juce::Rectangle<int>& area, bool isSeparator, bool isActive,
                            bool isHighlighted, bool isTicked, bool hasSubMenu, const juce::String& text,
                            const juce::String& shortcutKeyText, const juce::Drawable* icon,
                            const juce::Colour* textColour) override;
    int getPopupMenuBorderSize() override { return 2; }
    void drawPopupMenuSectionHeader (juce::Graphics&, const juce::Rectangle<int>& area,
                                     const juce::String& sectionName) override;
    juce::Rectangle<int> getTooltipBounds (const juce::String& text, juce::Point<int> screenPos,
                                           juce::Rectangle<int> parentArea) override;
    void drawTooltip (juce::Graphics&, const juce::String& text, int width, int height) override;
};
} // namespace retro

// Bordered box with a pinstriped title bar, like a System 7 window.
class Panel : public juce::Component
{
public:
    Panel (juce::String title, bool invertedTitle = false);
    void paint (juce::Graphics&) override;
    juce::Rectangle<int> content() const { return getLocalBounds().withTrimmedTop (headerHeight + 2).reduced (6, 2); }
    juce::Rectangle<int> headerSpace() const;   // free header area right of the title

    static constexpr int headerHeight = 16;

private:
    juce::String title;
    bool inverted;
};

// Label, number box, value bar. Drag up/down (shift = fine), double-click = default, wheel = nudge.
class ValueBox : public juce::Component, public juce::SettableTooltipClient
{
public:
    ValueBox (juce::RangedAudioParameter& param, juce::String label);
    void paint (juce::Graphics&) override;
    void mouseEnter (const juce::MouseEvent&) override { hover = true; repaint(); }
    void mouseExit (const juce::MouseEvent&) override { hover = false; repaint(); }
    void mouseDown (const juce::MouseEvent&) override;
    void mouseDrag (const juce::MouseEvent&) override;
    void mouseUp (const juce::MouseEvent&) override;
    void mouseDoubleClick (const juce::MouseEvent&) override;
    void mouseWheelMove (const juce::MouseEvent&, const juce::MouseWheelDetails&) override;

    static constexpr int preferredHeight = 44;

private:
    void setNormalised (float norm, bool asGesture);

    juce::RangedAudioParameter& param;
    juce::String label;
    juce::ParameterAttachment attachment;
    float value = 0.0f;
    float dragStartNorm = 0.0f, dragNorm = 0.0f;
    int lastDragY = 0;
    bool hover = false, dragging = false;
};

// Drop-down with a classic shadow. Either bound to a choice parameter or fires an action.
class ChoiceBox : public juce::Component, public juce::SettableTooltipClient
{
public:
    ChoiceBox (juce::RangedAudioParameter& param, juce::String label);   // bound
    ChoiceBox (juce::String label, juce::String placeholder, juce::StringArray items,
               std::function<void (int)> onPick);                       // action menu
    void paint (juce::Graphics&) override;
    void mouseDown (const juce::MouseEvent&) override;

    // optional grouping of a long menu: a header (or a separator) before item `first`
    struct Section
    {
        int first;
        juce::String title;
        bool newColumn;
    };
    void setSections (std::vector<Section> s) { sections = std::move (s); }
    juce::PopupMenu buildMenu() const;

    static constexpr int preferredHeight = 34;

private:
    std::vector<Section> sections;
    juce::RangedAudioParameter* param = nullptr;
    std::unique_ptr<juce::ParameterAttachment> attachment;
    juce::String label, placeholder;
    juce::StringArray items;
    std::function<void (int)> onPick;
    int index = 0;
};

// Square-cornered push button; toggles draw inverted when on.
class RetroButton : public juce::Button
{
public:
    explicit RetroButton (juce::String buttonText, bool thickBorder = false);
    void paintButton (juce::Graphics&, bool highlighted, bool down) override;
    void bindToggle (juce::RangedAudioParameter& param);   // follows a bool parameter
    bool dim = false;                                      // drawn with a dotted border

private:
    bool thick;
    std::unique_ptr<juce::ParameterAttachment> attachment;
};

class GranaProcessor;

// The drawn partials, on an octave ruler from -1 to +6.
class PartialEditor : public juce::Component, public juce::SettableTooltipClient
{
public:
    explicit PartialEditor (GranaProcessor& p);
    void reload();   // pull the table from the processor
    void paint (juce::Graphics&) override;
    void mouseMove (const juce::MouseEvent&) override;
    void mouseExit (const juce::MouseEvent&) override;
    void mouseDown (const juce::MouseEvent&) override;
    void mouseDrag (const juce::MouseEvent&) override;
    void mouseUp (const juce::MouseEvent&) override;
    void mouseDoubleClick (const juce::MouseEvent&) override;

private:
    juce::Rectangle<float> plot() const;
    float log2Ratio (int k) const;
    float xOf (float lr) const;
    float ampOf (float y) const;
    int partialNear (float x, float maxDistance) const;
    void drawTo (float x, float y);
    void commit();

    GranaProcessor& processor;
    spectrum_table table {};
    int hovered = -1, grabbed = -1;
    bool pitchDrag = false;
    float lastX = 0.0f, lastY = 0.0f, grabCents = 0.0f;
    float savedAmp[SPECTRUM_PARTIALS] {};
};

// The arpeggiator's little screen: one bar per drawn partial, low to high, lit as it is struck.
class ArpScreen : public juce::Component, public juce::SettableTooltipClient
{
public:
    ArpScreen (GranaProcessor& p, juce::RangedAudioParameter& modeParam);
    void reload();    // the drawn partials changed: new order
    void refresh();   // poll the engine; repaints only when a bar moves
    void paint (juce::Graphics&) override;

private:
    GranaProcessor& processor;
    juce::RangedAudioParameter& mode;
    spectrum_table table {};
    int order[SPECTRUM_PARTIALS] {};
    int count = 0;
    int shownHeight[SPECTRUM_PARTIALS] {};
    bool shownOn = false;
};
