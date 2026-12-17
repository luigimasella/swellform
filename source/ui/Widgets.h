#pragma once

#include "Theme.h"

#include <juce_audio_processors/juce_audio_processors.h>

#include <array>
#include <functional>

namespace ui
{

//==============================================================================
/** Rotary knob bound to a parameter, with a name and a live value readout. */
class Knob final : public juce::Component
{
public:
    Knob (juce::RangedAudioParameter& param, juce::String nameToShow, bool isBigKnob)
        : name (std::move (nameToShow)), big (isBigKnob), attachment (param, slider)
    {
        slider.setSliderStyle (juce::Slider::RotaryHorizontalVerticalDrag);
        slider.setTextBoxStyle (juce::Slider::NoTextBox, false, 0, 0);
        slider.setRotaryParameters (kRotaryStart, kRotaryEnd, true);
        slider.setMouseDragSensitivity (big ? 260 : 200);
        slider.setTooltip (param.getName (64) + " (double-click to reset)");
        slider.onValueChange = [this] { repaint (valueArea); };
        addAndMakeVisible (slider);
    }

    void resized() override
    {
        auto r = getLocalBounds();
        const int textHeight = big ? 40 : 32;
        auto text = r.removeFromBottom (textHeight);
        nameArea = text.removeFromTop (text.getHeight() / 2);
        valueArea = text;
        slider.setBounds (r);
    }

    void paint (juce::Graphics& g) override
    {
        g.setFont (labelFont (big ? 13.0f : 11.0f));
        g.setColour (colours::textDim);
        g.drawText (name, nameArea, juce::Justification::centred);

        g.setFont (font (big ? 15.0f : 12.5f));
        g.setColour (colours::text);
        g.drawText (slider.getTextFromValue (slider.getValue()), valueArea, juce::Justification::centredTop);
    }

private:
    juce::String name;
    bool big;
    juce::Slider slider;
    juce::SliderParameterAttachment attachment;
    juce::Rectangle<int> nameArea, valueArea;
};

//==============================================================================
/** A knob drawn for layout only: the feature behind it is not built yet. */
class PlaceholderKnob final : public juce::Component, public juce::SettableTooltipClient
{
public:
    explicit PlaceholderKnob (juce::String nameToShow) : name (std::move (nameToShow))
    {
        setTooltip (name + ": " + kComingSoonTip);
    }

    void paint (juce::Graphics& g) override
    {
        auto r = getLocalBounds();
        auto text = r.removeFromBottom (32);
        drawKnob (g, r.toFloat().reduced (2.0f), 0.5f, kComingSoonAlpha);
        g.setFont (labelFont (11.0f));
        g.setColour (colours::textDim.withMultipliedAlpha (kComingSoonAlpha + 0.15f));
        g.drawText (name, text.removeFromTop (16), juce::Justification::centred);
    }

private:
    juce::String name;
};

//==============================================================================
/** Pill-shaped latching button with an LED, bound to a bool parameter. */
class LedToggle final : public juce::Button
{
public:
    explicit LedToggle (juce::String text) : juce::Button (text) { setClickingTogglesState (true); }

    void paintButton (juce::Graphics& g, bool over, bool down) override
    {
        auto r = getLocalBounds().toFloat().reduced (1.0f);
        const float corner = r.getHeight() * 0.5f;
        const bool on = getToggleState();

        g.setGradientFill (juce::ColourGradient (colours::panelTop.brighter (over ? 0.15f : 0.05f), r.getX(), r.getY(),
                                                 colours::panelBottom.darker (down ? 0.3f : 0.1f), r.getX(), r.getBottom(), false));
        g.fillRoundedRectangle (r, corner);
        g.setColour (on ? colours::accent.withAlpha (0.55f) : colours::panelEdge);
        g.drawRoundedRectangle (r, corner, 1.2f);

        auto led = juce::Rectangle<float> (9.0f, 9.0f).withCentre ({ r.getX() + corner + 2.0f, r.getCentreY() });
        drawLed (g, led, on ? 1.0f : 0.0f);

        g.setFont (labelFont (11.5f));
        g.setColour (on ? colours::text : colours::textDim);
        g.drawText (getButtonText(), r.withTrimmedLeft (corner * 2.0f + 4.0f).withTrimmedRight (8.0f),
                    juce::Justification::centredLeft);
    }

    static void drawLed (juce::Graphics& g, juce::Rectangle<float> led, float brightness)
    {
        if (brightness > 0.01f)
        {
            const auto glow = led.expanded (led.getWidth() * 0.9f);
            g.setGradientFill (juce::ColourGradient (colours::accent.withAlpha (0.55f * brightness), glow.getCentre(),
                                                     colours::accent.withAlpha (0.0f), glow.getTopLeft().withY (glow.getCentreY()), true));
            g.fillEllipse (glow);
        }
        g.setColour (colours::ledOff.interpolatedWith (colours::accent, brightness));
        g.fillEllipse (led);
        g.setColour (juce::Colours::white.withAlpha (0.25f + 0.5f * brightness));
        g.fillEllipse (led.reduced (led.getWidth() * 0.32f).translated (-led.getWidth() * 0.12f, -led.getHeight() * 0.12f));
    }
};

//==============================================================================
/** Small rounded button drawn for layout only (feature not built yet). */
class PlaceholderButton final : public juce::Component, public juce::SettableTooltipClient
{
public:
    explicit PlaceholderButton (juce::String text) : label (std::move (text)) { setTooltip (label + ": " + kComingSoonTip); }

    void paint (juce::Graphics& g) override
    {
        auto r = getLocalBounds().toFloat().reduced (1.0f);
        g.setColour (colours::panelBottom.withMultipliedAlpha (0.8f));
        g.fillRoundedRectangle (r, 6.0f);
        g.setColour (colours::panelEdge.withMultipliedAlpha (kComingSoonAlpha + 0.2f));
        g.drawRoundedRectangle (r, 6.0f, 1.0f);
        g.setFont (labelFont (11.0f));
        g.setColour (colours::textDim.withMultipliedAlpha (kComingSoonAlpha + 0.15f));
        g.drawText (label, r, juce::Justification::centred);
    }

private:
    juce::String label;
};

//==============================================================================
/** Segmented switch for the envelope curve, drawing each curve as an icon. */
class CurveSelector final : public juce::Component, public juce::SettableTooltipClient
{
public:
    explicit CurveSelector (juce::RangedAudioParameter& p)
        : attachment (p, [this] (float v) { index = juce::jlimit (0, 2, juce::roundToInt (v)); repaint(); })
    {
        attachment.sendInitialUpdate();
        setTooltip ("Envelope curve: linear, parabolic or S-curve");
    }

    void mouseDown (const juce::MouseEvent& e) override
    {
        const int i = juce::jlimit (0, 2, (int) (e.position.x / ((float) getWidth() / 3.0f)));
        attachment.setValueAsCompleteGesture ((float) i);
    }

    void paint (juce::Graphics& g) override
    {
        static const char* names[] = { "LIN", "PARA", "S" };
        auto r = getLocalBounds().toFloat().reduced (1.0f);
        g.setColour (colours::well);
        g.fillRoundedRectangle (r, 8.0f);
        g.setColour (colours::panelEdge);
        g.drawRoundedRectangle (r, 8.0f, 1.0f);

        const float w = r.getWidth() / 3.0f;
        for (int i = 0; i < 3; ++i)
        {
            auto seg = juce::Rectangle<float> (r.getX() + w * (float) i, r.getY(), w, r.getHeight()).reduced (3.0f);
            const bool selected = (i == index);
            if (selected)
            {
                g.setGradientFill (juce::ColourGradient (colours::knobTop, seg.getX(), seg.getY(),
                                                         colours::knobBottom, seg.getX(), seg.getBottom(), false));
                g.fillRoundedRectangle (seg, 6.0f);
                g.setColour (colours::accent.withAlpha (0.6f));
                g.drawRoundedRectangle (seg, 6.0f, 1.0f);
            }

            auto icon = seg.reduced (seg.getWidth() * 0.22f, 0.0f).withTrimmedTop (6.0f).withTrimmedBottom (16.0f);
            juce::Path p;
            for (int k = 0; k <= 24; ++k)
            {
                const float t = (float) k / 24.0f;
                float y = t;
                if (i == 1) y = t * t;
                if (i == 2) y = t * t * (3.0f - 2.0f * t);
                const juce::Point<float> pt (icon.getX() + t * icon.getWidth(), icon.getBottom() - y * icon.getHeight());
                if (k == 0) p.startNewSubPath (pt); else p.lineTo (pt);
            }
            g.setColour (selected ? colours::accent : colours::textDim);
            g.strokePath (p, juce::PathStrokeType (2.0f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));

            g.setFont (labelFont (9.5f));
            g.drawText (names[i], seg.removeFromBottom (15.0f), juce::Justification::centred);
        }
    }

private:
    juce::ParameterAttachment attachment;
    int index = 1;
};

//==============================================================================
/** Momentary footswitch pad. */
class Footswitch final : public juce::Component, public juce::SettableTooltipClient
{
public:
    Footswitch (juce::String text, bool isPlaceholder) : label (std::move (text)), placeholder (isPlaceholder)
    {
        if (placeholder)
            setTooltip (label + ": " + kComingSoonTip);
    }

    std::function<void()> onPress;

    void mouseDown (const juce::MouseEvent&) override
    {
        if (placeholder)
            return;
        pressed = true;
        repaint();
        if (onPress)
            onPress();
    }

    void mouseUp (const juce::MouseEvent&) override
    {
        pressed = false;
        repaint();
    }

    void paint (juce::Graphics& g) override
    {
        const float alpha = placeholder ? kComingSoonAlpha : 1.0f;
        auto r = getLocalBounds().toFloat();
        auto text = r.removeFromBottom (18.0f);
        const float d = juce::jmin (r.getWidth(), r.getHeight()) - 4.0f;
        auto outer = juce::Rectangle<float> (d, d).withCentre (r.getCentre());

        // Nut
        juce::Path nut;
        nut.addEllipse (outer);
        juce::DropShadow (juce::Colours::black.withAlpha (0.6f * alpha), 10, { 0, 4 }).drawForPath (g, nut);
        g.setGradientFill (juce::ColourGradient (juce::Colour (0xff8a9099).withMultipliedAlpha (alpha), outer.getX(), outer.getY(),
                                                 juce::Colour (0xff3a3e45).withMultipliedAlpha (alpha), outer.getRight(), outer.getBottom(), false));
        g.fillEllipse (outer);

        // Cap
        auto cap = outer.reduced (d * 0.17f).translated (0.0f, pressed ? 1.5f : 0.0f);
        g.setGradientFill (juce::ColourGradient (juce::Colour (pressed ? 0xff9aa1aa : 0xffc9ced5).withMultipliedAlpha (alpha), cap.getX(), cap.getY(),
                                                 juce::Colour (0xff5d636c).withMultipliedAlpha (alpha), cap.getX(), cap.getBottom(), false));
        g.fillEllipse (cap);
        g.setColour (juce::Colours::black.withAlpha (0.35f * alpha));
        g.drawEllipse (cap, 1.0f);

        if (pressed)
        {
            g.setColour (colours::accent.withAlpha (0.8f));
            g.drawEllipse (outer.expanded (2.0f), 2.0f);
        }

        g.setFont (labelFont (11.5f));
        g.setColour (colours::textDim.withMultipliedAlpha (placeholder ? kComingSoonAlpha + 0.15f : 1.0f));
        g.drawText (label, text, juce::Justification::centred);
    }

private:
    juce::String label;
    bool placeholder;
    bool pressed = false;
};

//==============================================================================
/** Status LED that flashes and fades. */
class StatusLed final : public juce::Component, public juce::SettableTooltipClient
{
public:
    explicit StatusLed (juce::String text) : label (std::move (text)) {}

    void flash() { brightness = 1.0f; repaint(); }

    void tick()
    {
        if (brightness > 0.0f)
        {
            brightness = brightness < 0.02f ? 0.0f : brightness * 0.78f;
            repaint();
        }
    }

    void paint (juce::Graphics& g) override
    {
        auto r = getLocalBounds().toFloat();
        auto led = juce::Rectangle<float> (12.0f, 12.0f).withCentre ({ r.getX() + 10.0f, r.getCentreY() });
        LedToggle::drawLed (g, led, brightness);
        g.setFont (labelFont (11.0f));
        g.setColour (colours::textDim);
        g.drawText (label, r.withTrimmedLeft (22.0f), juce::Justification::centredLeft);
    }

private:
    juce::String label;
    float brightness = 0.0f;
};

//==============================================================================
/** Scrolling display of the envelope gain over the last ~2 s. */
class EnvelopeScope final : public juce::Component
{
public:
    static constexpr int kPoints = 64; // 30 Hz polling -> ~2.1 s

    void push (float value)
    {
        values[(size_t) writeIndex] = juce::jlimit (0.0f, 1.0f, value);
        writeIndex = (writeIndex + 1) % kPoints;
        repaint();
    }

    void setCaption (const juce::String& c)
    {
        if (c != caption) { caption = c; repaint(); }
    }

    void paint (juce::Graphics& g) override
    {
        auto r = getLocalBounds().toFloat().reduced (1.0f);
        g.setColour (colours::well);
        g.fillRoundedRectangle (r, 10.0f);
        g.setColour (colours::panelEdge);
        g.drawRoundedRectangle (r, 10.0f, 1.0f);

        auto header = r.removeFromTop (22.0f).reduced (12.0f, 0.0f);
        g.setFont (labelFont (10.5f));
        g.setColour (colours::textDim);
        g.drawText ("ENVELOPE", header, juce::Justification::bottomLeft);
        g.setFont (font (11.0f));
        g.drawText (caption, header, juce::Justification::bottomRight);

        auto plot = r.reduced (12.0f, 10.0f);

        g.setColour (juce::Colours::white.withAlpha (0.05f));
        for (int i = 1; i < 4; ++i)
        {
            const float y = plot.getY() + plot.getHeight() * (float) i / 4.0f;
            g.drawHorizontalLine (juce::roundToInt (y), plot.getX(), plot.getRight());
        }

        juce::Path line;
        for (int i = 0; i < kPoints; ++i)
        {
            const float v = values[(size_t) ((writeIndex + i) % kPoints)];
            const juce::Point<float> pt (plot.getX() + plot.getWidth() * (float) i / (float) (kPoints - 1),
                                         plot.getBottom() - v * plot.getHeight());
            if (i == 0) line.startNewSubPath (pt); else line.lineTo (pt);
        }

        juce::Path fill (line);
        fill.lineTo (plot.getBottomRight());
        fill.lineTo (plot.getBottomLeft());
        fill.closeSubPath();
        g.setGradientFill (juce::ColourGradient (colours::accent.withAlpha (0.35f), plot.getX(), plot.getY(),
                                                 colours::accent.withAlpha (0.0f), plot.getX(), plot.getBottom(), false));
        g.fillPath (fill);

        g.setColour (colours::accent);
        g.strokePath (line, juce::PathStrokeType (2.0f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
    }

private:
    std::array<float, kPoints> values {};
    int writeIndex = 0;
    juce::String caption;
};

} // namespace ui
