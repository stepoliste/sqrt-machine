#include "Widgets.h"
#include "PluginProcessor.h"

#include "BinaryData.h"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace retro
{
juce::Typeface::Ptr typeface()
{
    static juce::Typeface::Ptr face =
        juce::Typeface::createSystemTypefaceFor (BinaryData::ChicagoFLF_ttf, BinaryData::ChicagoFLF_ttfSize);
    return face;
}

juce::Font font (float height)
{
    return juce::Font (juce::FontOptions (typeface()).withHeight (height));
}

void stripes (juce::Graphics& g, juce::Rectangle<int> area)
{
    g.setColour (ink);
    for (int y = area.getY(); y < area.getBottom(); y += 2)
        g.fillRect (area.getX(), y, area.getWidth(), 1);
}

void shadowBox (juce::Graphics& g, juce::Rectangle<int> box, bool thickBorder)
{
    g.setColour (ink);
    g.fillRect (box.translated (2, 2));
    g.setColour (paper);
    g.fillRect (box);
    g.setColour (ink);
    g.drawRect (box, thickBorder ? 2 : 1);
}

void dottedLine (juce::Graphics& g, float x0, float y0, float x1, float y1)
{
    // one dot every 4 px, sent as a single rectangle list (dashed paths are slow on CoreGraphics)
    const bool horizontal = std::abs (y0 - y1) < 0.01f;
    if (! horizontal && std::abs (x0 - x1) >= 0.01f)
    {
        const float dash[] { 1.0f, 3.0f };
        g.drawDashedLine ({ x0, y0, x1, y1 }, dash, 2, 1.0f);
        return;
    }
    juce::RectangleList<float> dots;
    const float from = horizontal ? juce::jmin (x0, x1) : juce::jmin (y0, y1);
    const float to = horizontal ? juce::jmax (x0, x1) : juce::jmax (y0, y1);
    dots.ensureStorageAllocated ((int) ((to - from) / 4.0f) + 2);
    for (float t = from; t <= to; t += 4.0f)
        dots.addWithoutMerging (horizontal ? juce::Rectangle<float> (std::floor (t), std::floor (y0), 1.0f, 1.0f)
                                           : juce::Rectangle<float> (std::floor (x0), std::floor (t), 1.0f, 1.0f));
    g.fillRectList (dots);
}

LookAndFeel::LookAndFeel()
{
    setColour (juce::PopupMenu::backgroundColourId, paper);
    setColour (juce::PopupMenu::textColourId, ink);
    setColour (juce::PopupMenu::highlightedBackgroundColourId, ink);
    setColour (juce::PopupMenu::highlightedTextColourId, paper);
    setColour (juce::TooltipWindow::backgroundColourId, paper);
    setColour (juce::TooltipWindow::textColourId, ink);
    setColour (juce::TooltipWindow::outlineColourId, ink);
}

juce::Typeface::Ptr LookAndFeel::getTypefaceForFont (const juce::Font&)
{
    return typeface();
}

void LookAndFeel::drawPopupMenuBackground (juce::Graphics& g, int width, int height)
{
    g.fillAll (paper);
    g.setColour (ink);
    g.drawRect (0, 0, width, height, 1);
}

void LookAndFeel::drawPopupMenuItem (juce::Graphics& g, const juce::Rectangle<int>& area, bool isSeparator,
                                     bool isActive, bool isHighlighted, bool isTicked, bool,
                                     const juce::String& text, const juce::String&, const juce::Drawable*,
                                     const juce::Colour*)
{
    if (isSeparator)
    {
        retro::dottedLine (g, (float) area.getX() + 4, (float) area.getCentreY(), (float) area.getRight() - 4,
                           (float) area.getCentreY());
        return;
    }

    if (isHighlighted && isActive)
    {
        g.setColour (ink);
        g.fillRect (area.reduced (1, 0));
    }
    g.setColour (isHighlighted && isActive ? paper : (isActive ? ink : faint));
    g.setFont (font (12.0f));
    if (isTicked)
        g.drawText (juce::String (juce::CharPointer_UTF8 ("\xe2\x9c\x93")), area.withWidth (18), juce::Justification::centred);
    g.drawText (text, area.withTrimmedLeft (20).withTrimmedRight (8), juce::Justification::centredLeft, true);
}

void LookAndFeel::drawPopupMenuSectionHeader (juce::Graphics& g, const juce::Rectangle<int>& area,
                                              const juce::String& sectionName)
{
    // a small inverted label, like a System 7 group title
    g.setFont (font (10.0f));
    const int w = juce::GlyphArrangement::getStringWidthInt (font (10.0f), sectionName) + 10;
    auto box = juce::Rectangle<int> (area.getX() + 6, area.getCentreY() - 6, w, 13);
    g.setColour (ink);
    g.fillRect (area.getX() + 4, area.getCentreY(), area.getWidth() - 8, 1);
    g.fillRect (box);
    g.setColour (paper);
    g.drawText (sectionName, box, juce::Justification::centred, false);
}

juce::Rectangle<int> LookAndFeel::getTooltipBounds (const juce::String& text, juce::Point<int> screenPos,
                                                    juce::Rectangle<int> parentArea)
{
    const int w = juce::GlyphArrangement::getStringWidthInt (font (12.0f), text) + 14;
    const int h = 20;
    return juce::Rectangle<int> (screenPos.x > parentArea.getCentreX() ? screenPos.x - (w + 12) : screenPos.x + 16,
                                 screenPos.y > parentArea.getCentreY() ? screenPos.y - (h + 6) : screenPos.y + 8, w, h)
        .constrainedWithin (parentArea);
}

void LookAndFeel::drawTooltip (juce::Graphics& g, const juce::String& text, int width, int height)
{
    g.fillAll (paper);
    g.setColour (ink);
    g.drawRect (0, 0, width, height, 1);
    g.setFont (font (12.0f));
    g.drawText (text, 7, 0, width - 14, height, juce::Justification::centredLeft, true);
}
} // namespace retro

// ---- Panel -----------------------------------------------------------------

Panel::Panel (juce::String t, bool invertedTitle) : title (std::move (t)), inverted (invertedTitle)
{
    setInterceptsMouseClicks (false, true);
}

juce::Rectangle<int> Panel::headerSpace() const
{
    const int titleW = juce::GlyphArrangement::getStringWidthInt (retro::font (12.0f), title) + 12;
    return { 18 + titleW + 8, 1, getWidth() - (18 + titleW + 8) - 4, headerHeight };
}

void Panel::paint (juce::Graphics& g)
{
    using namespace retro;
    auto r = getLocalBounds();

    g.setColour (paper);
    g.fillRect (r);
    g.setColour (ink);
    g.drawRect (r, 1);

    // title bar: pinstripes, a small grip box, the title in a box
    auto header = r.removeFromTop (headerHeight + 1).reduced (1, 1);
    stripes (g, header.reduced (2, 2).withTrimmedTop (1));
    g.fillRect (r.getX(), header.getBottom(), r.getWidth(), 1);

    auto grip = juce::Rectangle<int> (header.getX() + 3, header.getY() + 1, 9, header.getHeight() - 2);
    g.setColour (paper);
    g.fillRect (grip.expanded (2, 0));
    g.setColour (ink);
    g.drawRect (grip, 1);
    for (int y = grip.getY() + 2; y < grip.getBottom() - 1; y += 2)
        g.fillRect (grip.getX() + 2, y, grip.getWidth() - 4, 1);

    const int titleW = juce::GlyphArrangement::getStringWidthInt (font (12.0f), title) + 12;
    auto titleBox = juce::Rectangle<int> (grip.getRight() + 3, header.getY(), titleW, header.getHeight());
    g.setColour (inverted ? ink : paper);
    g.fillRect (titleBox);
    g.setColour (inverted ? paper : ink);
    g.setFont (font (12.0f));
    g.drawText (title, titleBox, juce::Justification::centred, false);
}

// ---- ValueBox --------------------------------------------------------------

ValueBox::ValueBox (juce::RangedAudioParameter& p, juce::String l)
    : param (p), label (std::move (l)),
      attachment (p, [this] (float v) { value = v; repaint(); }, nullptr)
{
    attachment.sendInitialUpdate();
    setTooltip (p.getName (64));
    setOpaque (true);
}

void ValueBox::paint (juce::Graphics& g)
{
    using namespace retro;
    const int w = getWidth();
    const int boxW = juce::jmin (w - 2, 52);
    const int x0 = (w - boxW) / 2;
    const bool invert = hover || dragging;

    g.fillAll (paper);
    g.setColour (ink);
    g.setFont (font (10.0f));
    g.drawText (label, 0, 0, w, 12, juce::Justification::centred, false);

    auto box = juce::Rectangle<int> (x0, 14, boxW, 18);
    g.setColour (invert ? ink : paper);
    g.fillRect (box);
    g.setColour (ink);
    g.drawRect (box, 1);
    g.setColour (invert ? paper : ink);
    g.setFont (font (12.0f));
    g.drawText (param.getCurrentValueAsText(), box.reduced (2, 0), juce::Justification::centred, false);

    // value bar: filled from the left, or from zero for bipolar ranges
    auto bar = juce::Rectangle<int> (x0, 36, boxW, 6);
    g.setColour (ink);
    g.drawRect (bar, 1);
    const auto range = param.getNormalisableRange();
    const float norm = param.convertTo0to1 (value);
    const auto inner = bar.reduced (1);
    if (range.start < 0.0f && range.end > 0.0f)
    {
        const float zero = range.convertTo0to1 (0.0f);
        const int zx = inner.getX() + juce::roundToInt (zero * (float) inner.getWidth());
        const int vx = inner.getX() + juce::roundToInt (norm * (float) inner.getWidth());
        g.fillRect (zx, bar.getY() - 1, 1, bar.getHeight() + 2);
        g.fillRect (juce::jmin (zx, vx), inner.getY(), juce::jmax (1, std::abs (vx - zx)), inner.getHeight());
    }
    else
    {
        g.fillRect (inner.withWidth (juce::roundToInt (norm * (float) inner.getWidth())));
    }
}

void ValueBox::setNormalised (float norm, bool asGesture)
{
    const float v = param.convertFrom0to1 (juce::jlimit (0.0f, 1.0f, norm));
    if (asGesture)
        attachment.setValueAsPartOfGesture (v);
    else
        attachment.setValueAsCompleteGesture (v);
}

void ValueBox::mouseDown (const juce::MouseEvent& e)
{
    dragging = true;
    dragNorm = dragStartNorm = param.convertTo0to1 (value);
    lastDragY = e.y;
    attachment.beginGesture();
    repaint();
}

void ValueBox::mouseDrag (const juce::MouseEvent& e)
{
    const float pixelsForFullRange = e.mods.isShiftDown() ? 1200.0f : 200.0f;
    dragNorm = juce::jlimit (0.0f, 1.0f, dragNorm + (float) (lastDragY - e.y) / pixelsForFullRange);
    lastDragY = e.y;
    setNormalised (dragNorm, true);
}

void ValueBox::mouseUp (const juce::MouseEvent&)
{
    attachment.endGesture();
    dragging = false;
    repaint();
}

void ValueBox::mouseDoubleClick (const juce::MouseEvent&)
{
    setNormalised (param.getDefaultValue(), false);
}

void ValueBox::mouseWheelMove (const juce::MouseEvent& e, const juce::MouseWheelDetails& wheel)
{
    const float steps = (float) param.getNumSteps();
    float delta = wheel.deltaY * (e.mods.isShiftDown() ? 0.02f : 0.1f);
    if (steps > 1.0f && steps < 200.0f)
        delta = (wheel.deltaY > 0 ? 1.0f : -1.0f) / (steps - 1.0f);
    setNormalised (param.convertTo0to1 (value) + delta, false);
}

// ---- ChoiceBox -------------------------------------------------------------

ChoiceBox::ChoiceBox (juce::RangedAudioParameter& p, juce::String l)
    : param (&p), label (std::move (l))
{
    if (auto* choice = dynamic_cast<juce::AudioParameterChoice*> (&p))
        items = choice->choices;
    attachment = std::make_unique<juce::ParameterAttachment> (
        p, [this] (float v) { index = juce::roundToInt (v); repaint(); }, nullptr);
    attachment->sendInitialUpdate();
    setTooltip (p.getName (64));
}

ChoiceBox::ChoiceBox (juce::String l, juce::String ph, juce::StringArray list, std::function<void (int)> pick)
    : label (std::move (l)), placeholder (std::move (ph)), items (std::move (list)), onPick (std::move (pick))
{
}

void ChoiceBox::paint (juce::Graphics& g)
{
    using namespace retro;
    int y = 0;
    if (label.isNotEmpty())
    {
        g.setColour (ink);
        g.setFont (font (10.0f));
        g.drawText (label, 0, 0, getWidth(), 12, juce::Justification::centredLeft, false);
        y = 13;
    }
    auto box = juce::Rectangle<int> (0, y, getWidth() - 3, getHeight() - y - 3);
    shadowBox (g, box);
    g.setFont (font (12.0f));
    const juce::String text = param != nullptr ? items[index] : placeholder;
    g.drawText (text, box.reduced (8, 0), juce::Justification::centredLeft, true);
}

juce::PopupMenu ChoiceBox::buildMenu() const
{
    juce::PopupMenu menu;
    for (int i = 0; i < items.size(); ++i)
    {
        for (const auto& section : sections)
        {
            if (section.first != i)
                continue;
            if (section.newColumn && i > 0)
                menu.addColumnBreak();
            if (section.title.isNotEmpty())
                menu.addSectionHeader (section.title);
            else if (i > 0)
                menu.addSeparator();
        }
        menu.addItem (i + 1, items[i], true, param != nullptr && i == index);
    }
    return menu;
}

void ChoiceBox::mouseDown (const juce::MouseEvent&)
{
    auto menu = buildMenu();

    juce::Component::SafePointer<ChoiceBox> safe (this);
    menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (this).withMinimumWidth (getWidth()),
                        [safe] (int result)
                        {
                            if (safe == nullptr || result <= 0)
                                return;
                            if (safe->attachment != nullptr)
                                safe->attachment->setValueAsCompleteGesture ((float) (result - 1));
                            else if (safe->onPick)
                                safe->onPick (result - 1);
                        });
}

// ---- RetroButton -----------------------------------------------------------

RetroButton::RetroButton (juce::String buttonText, bool thickBorder) : juce::Button (buttonText), thick (thickBorder)
{
    setOpaque (true);
}

void RetroButton::bindToggle (juce::RangedAudioParameter& p)
{
    setClickingTogglesState (true);
    attachment = std::make_unique<juce::ParameterAttachment> (
        p, [this] (float v) { setToggleState (v > 0.5f, juce::dontSendNotification); }, nullptr);
    attachment->sendInitialUpdate();
    onClick = [this] { attachment->setValueAsCompleteGesture (getToggleState() ? 1.0f : 0.0f); };
}

void RetroButton::paintButton (juce::Graphics& g, bool highlighted, bool down)
{
    using namespace retro;
    auto r = getLocalBounds();
    const bool on = getToggleState() || down;

    g.setColour (on ? ink : paper);
    g.fillRect (r);
    g.setColour (ink);
    if (dim && ! on)
    {
        const float x0 = 0.5f, y0 = 0.5f, x1 = (float) r.getWidth() - 0.5f, y1 = (float) r.getHeight() - 0.5f;
        dottedLine (g, x0, y0, x1, y0);
        dottedLine (g, x0, y1, x1, y1);
        dottedLine (g, x0, y0, x0, y1);
        dottedLine (g, x1, y0, x1, y1);
    }
    else
    {
        g.drawRect (r, thick ? 2 : 1);
    }
    if (highlighted && ! on)
        g.drawRect (r.reduced (thick ? 3 : 2), 1);

    g.setColour (on ? paper : ink);
    g.setFont (font (12.0f));
    g.drawText (getButtonText(), r, juce::Justification::centred, false);
}

// ---- PartialEditor ---------------------------------------------------------

static constexpr float octaveLo = -1.0f, octaveHi = 6.5f;

PartialEditor::PartialEditor (GranaProcessor& p) : processor (p)
{
    setOpaque (true);
    reload();
}

void PartialEditor::reload()
{
    table = processor.getTable();
    repaint();
}

juce::Rectangle<float> PartialEditor::plot() const
{
    return getLocalBounds().toFloat().reduced (4.0f, 0.0f).withTrimmedTop (4.0f).withTrimmedBottom (13.0f);
}

float PartialEditor::log2Ratio (int k) const
{
    return std::log2 (juce::jmax (1e-3f, table.ratio[k])) + table.cents[k] / 1200.0f;
}

float PartialEditor::xOf (float lr) const
{
    const auto p = plot();
    return p.getX() + (lr - octaveLo) / (octaveHi - octaveLo) * p.getWidth();
}

float PartialEditor::ampOf (float y) const
{
    const auto p = plot();
    return juce::jlimit (0.0f, 1.0f, (p.getBottom() - y) / p.getHeight());
}

int PartialEditor::partialNear (float x, float maxDistance) const
{
    int best = -1;
    float bestD = maxDistance;
    for (int k = 0; k < SPECTRUM_PARTIALS; ++k)
    {
        const float d = std::abs (xOf (log2Ratio (k)) - x);
        if (d < bestD)
        {
            bestD = d;
            best = k;
        }
    }
    return best;
}

void PartialEditor::paint (juce::Graphics& g)
{
    using namespace retro;
    const auto p = plot();

    g.fillAll (paper);

    // octave ruler
    g.setFont (font (10.0f));
    for (int oct = (int) octaveLo; oct <= (int) octaveHi; ++oct)
    {
        const float x = std::round (xOf ((float) oct)) + 0.5f;
        g.setColour (ink);
        dottedLine (g, x, p.getY(), x, p.getBottom());
        g.drawText (juce::String (oct), (int) x + 3, (int) p.getBottom() + 1, 24, 11, juce::Justification::centredLeft, false);
    }
    g.fillRect (p.getX(), p.getBottom(), p.getWidth(), 1.0f);

    // partials: a stem and a cap; silent ones are a small hollow square on the baseline
    for (int k = 0; k < SPECTRUM_PARTIALS; ++k)
    {
        const float x = std::round (xOf (log2Ratio (k)));
        if (x < p.getX() - 2 || x > p.getRight() + 2)
            continue;
        const float a = table.amp[k];
        const bool hot = k == hovered || k == grabbed;
        g.setColour (ink);
        if (a <= 0.0f)
        {
            g.drawRect (x - 2.0f, p.getBottom() - 4.0f, 5.0f, 4.0f, 1.0f);
            continue;
        }
        const float top = std::round (p.getBottom() - a * p.getHeight());
        g.fillRect (x - 1.0f, top, hot ? 4.0f : 3.0f, p.getBottom() - top);
        g.fillRect (x - 3.0f, top, 8.0f, 2.0f);
        if (hot)
            g.drawRect (x - 5.0f, top - 3.0f, 12.0f, 7.0f, 1.0f);
    }

    // readout of the partial under the mouse
    const int k = grabbed >= 0 ? grabbed : hovered;
    if (k >= 0)
    {
        const float ratio = table.ratio[k] * std::exp2 (table.cents[k] / 1200.0f);
        const juce::String text = "#" + juce::String (k + 1) + "  x" + juce::String (ratio, 3) + "  "
                                + juce::String (table.amp[k], 2)
                                + (std::abs (table.cents[k]) >= 0.5f ? "  " + juce::String (table.cents[k], 0) + "c" : "");
        const int w = juce::GlyphArrangement::getStringWidthInt (font (12.0f), text) + 10;
        auto box = juce::Rectangle<int> ((int) p.getRight() - w - 2, (int) p.getY() + 2, w, 16);
        g.setColour (paper);
        g.fillRect (box);
        g.setColour (ink);
        g.drawRect (box, 1);
        g.setFont (font (12.0f));
        g.drawText (text, box, juce::Justification::centred, false);
    }
}

void PartialEditor::mouseMove (const juce::MouseEvent& e)
{
    const int k = partialNear ((float) e.x, 5.0f);
    if (k != hovered)
    {
        hovered = k;
        repaint();
    }
}

void PartialEditor::mouseExit (const juce::MouseEvent&)
{
    hovered = -1;
    repaint();
}

void PartialEditor::mouseDown (const juce::MouseEvent& e)
{
    if (e.mods.isPopupMenu())
    {
        juce::PopupMenu menu;
        menu.addItem (1, "Reset all pitches to harmonics");
        menu.addItem (2, "Reset detune (cents)");
        menu.addItem (3, "Clear all");
        juce::Component::SafePointer<PartialEditor> safe (this);
        menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (this), [safe] (int r)
        {
            if (safe == nullptr || r == 0)
                return;
            for (int k = 0; k < SPECTRUM_PARTIALS; ++k)
            {
                if (r == 1) { safe->table.ratio[k] = (float) (k + 1); safe->table.cents[k] = 0.0f; }
                if (r == 2) safe->table.cents[k] = 0.0f;
                if (r == 3) safe->table.amp[k] = 0.0f;
            }
            safe->commit();
        });
        return;
    }

    lastX = (float) e.x;
    lastY = (float) e.y;
    grabbed = partialNear ((float) e.x, 6.0f);
    pitchDrag = (e.mods.isAltDown() || e.mods.isCommandDown()) && grabbed >= 0;
    if (pitchDrag)
    {
        grabCents = table.cents[grabbed];
        return;
    }
    drawTo ((float) e.x, (float) e.y);
}

void PartialEditor::mouseDrag (const juce::MouseEvent& e)
{
    if (pitchDrag)
    {
        // one octave of the ruler = 1200 cents; shift = fine
        const float pxPerOctave = plot().getWidth() / (octaveHi - octaveLo);
        const float scale = e.mods.isShiftDown() ? 0.1f : 1.0f;
        table.cents[grabbed] = juce::jlimit (-1200.0f, 1200.0f,
                                             grabCents + scale * 1200.0f * (float) e.getDistanceFromDragStartX() / pxPerOctave);
        commit();
        return;
    }
    drawTo ((float) e.x, (float) e.y);
}

void PartialEditor::mouseUp (const juce::MouseEvent&)
{
    grabbed = -1;
    pitchDrag = false;
    repaint();
}

void PartialEditor::mouseDoubleClick (const juce::MouseEvent& e)
{
    // double-click a partial: mute it, or bring it back
    const int k = partialNear ((float) e.x, 6.0f);
    if (k < 0)
        return;
    if (table.amp[k] > 0.0f)
    {
        savedAmp[k] = table.amp[k];
        table.amp[k] = 0.0f;
    }
    else
    {
        table.amp[k] = savedAmp[k] > 0.0f ? savedAmp[k] : 0.5f;
    }
    commit();
}

// Freehand: every partial whose x was crossed since the last event follows the stroke.
void PartialEditor::drawTo (float x, float y)
{
    const float x0 = juce::jmin (lastX, x), x1 = juce::jmax (lastX, x);
    bool changed = false;

    for (int k = 0; k < SPECTRUM_PARTIALS; ++k)
    {
        const float px = xOf (log2Ratio (k));
        if (px < x0 - 0.5f || px > x1 + 0.5f)
            continue;
        const float t = x1 > x0 ? (px - lastX) / (x - lastX) : 1.0f;
        table.amp[k] = ampOf (lastY + juce::jlimit (0.0f, 1.0f, t) * (y - lastY));
        changed = true;
    }
    if (grabbed >= 0)
    {
        table.amp[grabbed] = ampOf (y);
        changed = true;
    }

    lastX = x;
    lastY = y;
    if (changed)
        commit();
}

void PartialEditor::commit()
{
    processor.setTable (table);
    repaint();
}

// ---- ArpScreen ----------------------------------------------------------------

ArpScreen::ArpScreen (GranaProcessor& p, juce::RangedAudioParameter& modeParam) : processor (p), mode (modeParam)
{
    setOpaque (true);
    reload();
}

void ArpScreen::reload()
{
    table = processor.getTable();
    count = 0;
    for (int k = 0; k < SPECTRUM_PARTIALS; ++k)
        if (table.amp[k] > 0.0f)
            order[count++] = k;
    auto pitch = [this] (int k) { return std::log2 (juce::jmax (1e-3f, table.ratio[k])) + table.cents[k] / 1200.0f; };
    std::stable_sort (order, order + count, [&pitch] (int a, int b) { return pitch (a) < pitch (b); });
    repaint();
}

void ArpScreen::refresh()
{
    // the drawn partials change from the editor too: follow them
    const auto now = processor.getTable();
    if (std::memcmp (&now, &table, sizeof table) != 0)
        reload();

    const bool on = mode.getValue() > 0.0f;
    float levels[SPECTRUM_PARTIALS];
    processor.readArp (levels);

    const int maxHeight = getHeight() - 7;
    bool changed = on != shownOn;
    for (int k = 0; k < SPECTRUM_PARTIALS; ++k)
    {
        const int h = on ? juce::roundToInt (juce::jlimit (0.0f, 1.0f, levels[k]) * (float) maxHeight) : 0;
        changed = changed || h != shownHeight[k];
        shownHeight[k] = h;
    }
    shownOn = on;
    if (changed)
        repaint();
}

void ArpScreen::paint (juce::Graphics& g)
{
    using namespace retro;
    const auto r = getLocalBounds();
    g.fillAll (paper);
    g.setColour (ink);
    g.drawRect (r, 1);

    const int base = r.getBottom() - 3;
    if (count == 0)
        return;
    if (! shownOn)
    {
        g.setFont (font (10.0f));
        g.drawText ("ARP OFF", r, juce::Justification::centred, false);
        return;
    }

    // one slot per audible partial, low to high; a dot on the baseline when silent
    const float slot = (float) (r.getWidth() - 8) / (float) count;
    const int barW = juce::jlimit (1, 6, (int) slot - 2);
    for (int i = 0; i < count; ++i)
    {
        const int x = r.getX() + 4 + (int) ((float) i * slot + 0.5f * (slot - (float) barW));
        const int h = shownHeight[order[i]];
        if (h > 0)
            g.fillRect (x, base - h + 1, barW, h);
        else
            g.fillRect (x + barW / 2, base, 1, 1);
    }
}
