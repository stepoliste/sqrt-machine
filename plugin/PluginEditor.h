#pragma once

#include "PluginProcessor.h"
#include "Widgets.h"

#include <array>
#include <memory>
#include <vector>

class GranaEditor : public juce::AudioProcessorEditor, private juce::Timer
{
public:
    explicit GranaEditor (GranaProcessor&);
    ~GranaEditor() override;

    void paint (juce::Graphics&) override;
    void resized() override;

    static constexpr int designWidth = 1280;
    static constexpr int closedHeight = 626;   // effects drawer folded
    static constexpr int openHeight = 822;     // effects drawer open

private:
    // Everything is laid out at design size inside this component, then scaled as a whole.
    struct Content : public juce::Component
    {
        explicit Content (GranaEditor& e) : owner (e) {}
        void paint (juce::Graphics&) override;
        void mouseDown (const juce::MouseEvent&) override;
        GranaEditor& owner;
    };

    struct Item
    {
        juce::Component* first = nullptr;
        juce::Component* second = nullptr;   // stacked choice
        float units = 1.0f;
        bool choice = false;
    };
    struct PanelRow
    {
        Panel* panel;
        std::vector<Item> items;
    };

    void timerCallback() override;
    void buildRows();
    void layoutRow (std::vector<PanelRow>& row, int y, int height);
    void layoutTop();
    void stepProgram (int delta);
    void showProgramMenu();

    template <typename T, typename... Args>
    T& make (Args&&... args);
    ValueBox& knob (const char* id, const char* label);
    ChoiceBox& choice (const char* id, const char* label);
    Panel& panel (const char* title, bool inverted = false);
    juce::RangedAudioParameter& param (const char* id);

    GranaProcessor& proc;
    retro::LookAndFeel lookAndFeel;
    Content content { *this };
    std::vector<std::unique_ptr<juce::Component>> owned;

    Panel* partialsPanel = nullptr;
    PartialEditor* partialEditor = nullptr;
    Panel* arpPanel = nullptr;
    ArpScreen* arpScreen = nullptr;
    ChoiceBox* arpMode = nullptr;
    ChoiceBox* sourceBox = nullptr;
    void showSource();
    ChoiceBox* arpRate = nullptr;
    ValueBox* arpKnobs[4] {};
    RetroButton* prevButton = nullptr;
    RetroButton* nextButton = nullptr;
    RetroButton* mutateButton = nullptr;
    RetroButton* freezeButton = nullptr;
    static constexpr int numRows = 6;   // rows 4 and 5 live in the effects drawer
    DrawerBar* drawerBar = nullptr;
    bool drawerOpen = false;
    void setDrawerOpen (bool open);
    juce::String effectsSummary();
    std::vector<PanelRow> rows[numRows];

    juce::Rectangle<int> programBox, infoArea;
    int shownTableVersion = -1, shownProgram = -1, shownNote = -2;

    std::unique_ptr<juce::TooltipWindow> tooltips;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (GranaEditor)
};
