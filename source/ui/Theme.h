#pragma once

#include <juce_gui_basics/juce_gui_basics.h>

namespace ui
{

namespace colours
{
    inline const juce::Colour backgroundTop    { 0xff2b2f36 };
    inline const juce::Colour backgroundBottom { 0xff15171b };
    inline const juce::Colour panelTop         { 0xff30343c };
    inline const juce::Colour panelBottom      { 0xff1f2227 };
    inline const juce::Colour panelEdge        { 0xff464b55 };
    inline const juce::Colour well             { 0xff121417 };
    inline const juce::Colour text             { 0xffeef0f3 };
    inline const juce::Colour textDim          { 0xffa3abb6 };
    inline const juce::Colour accent           { 0xffffb547 };   // warm amber
    inline const juce::Colour knobTop          { 0xff454a54 };
    inline const juce::Colour knobBottom       { 0xff24272d };
    inline const juce::Colour ledOff           { 0xff3a2c18 };
}

/** Alpha used for features that are laid out but not built yet. */
inline constexpr float kComingSoonAlpha = 0.32f;
inline const juce::String kComingSoonTip = "Coming in a later update";

inline constexpr float kRotaryStart = juce::MathConstants<float>::pi * 1.25f;
inline constexpr float kRotaryEnd   = juce::MathConstants<float>::pi * 2.75f;

inline juce::String fontName()
{
   #if JUCE_WINDOWS
    return "Segoe UI";
   #elif JUCE_MAC
    return "Helvetica Neue";
   #else
    return juce::Font::getDefaultSansSerifFontName();
   #endif
}

inline juce::Font font (float height, bool bold = false)
{
    return juce::Font (juce::FontOptions (fontName(), height, bold ? juce::Font::bold : juce::Font::plain));
}

/** Small-caps style label: letter-spaced, upper case. */
inline juce::Font labelFont (float height, bool bold = true)
{
    return font (height, bold).withExtraKerningFactor (0.12f);
}

/** Vector knob: arc value ring around a shaded cap with a pointer. */
inline void drawKnob (juce::Graphics& g, juce::Rectangle<float> bounds, float proportion, float alpha)
{
    using namespace juce;

    const float size = jmin (bounds.getWidth(), bounds.getHeight());
    const auto area = bounds.withSizeKeepingCentre (size, size);
    const auto centre = area.getCentre();
    const float radius = size * 0.5f;
    const float ring = jmax (3.0f, radius * 0.09f);
    const float ringRadius = radius - ring * 0.5f - 1.0f;
    const float angle = kRotaryStart + proportion * (kRotaryEnd - kRotaryStart);

    // Ring track and value arc
    Path track;
    track.addCentredArc (centre.x, centre.y, ringRadius, ringRadius, 0.0f, kRotaryStart, kRotaryEnd, true);
    g.setColour (colours::well.withMultipliedAlpha (alpha));
    g.strokePath (track, PathStrokeType (ring, PathStrokeType::curved, PathStrokeType::rounded));

    if (proportion > 0.001f)
    {
        Path value;
        value.addCentredArc (centre.x, centre.y, ringRadius, ringRadius, 0.0f, kRotaryStart, angle, true);
        g.setColour (colours::accent.withAlpha (0.25f * alpha));
        g.strokePath (value, PathStrokeType (ring * 2.2f, PathStrokeType::curved, PathStrokeType::rounded));
        g.setColour (colours::accent.withMultipliedAlpha (alpha));
        g.strokePath (value, PathStrokeType (ring, PathStrokeType::curved, PathStrokeType::rounded));
    }

    // Cap
    const float capRadius = ringRadius - ring * 0.5f - radius * 0.13f;
    const auto cap = Rectangle<float> (capRadius * 2.0f, capRadius * 2.0f).withCentre (centre);
    Path capPath;
    capPath.addEllipse (cap);
    DropShadow (Colours::black.withAlpha (0.55f * alpha), roundToInt (radius * 0.22f),
                { 0, roundToInt (radius * 0.08f) }).drawForPath (g, capPath);

    g.setGradientFill (ColourGradient (colours::knobTop.withMultipliedAlpha (alpha), cap.getX(), cap.getY(),
                                       colours::knobBottom.withMultipliedAlpha (alpha), cap.getX(), cap.getBottom(), false));
    g.fillEllipse (cap);

    g.setColour (Colours::white.withAlpha (0.10f * alpha));
    g.drawEllipse (cap.reduced (0.75f), 1.2f);

    // Pointer
    const auto p1 = centre.getPointOnCircumference (capRadius * 0.30f, angle);
    const auto p2 = centre.getPointOnCircumference (capRadius * 0.82f, angle);
    g.setColour (colours::text.withMultipliedAlpha (alpha));
    g.drawLine ({ p1, p2 }, jmax (2.0f, radius * 0.075f));
}

class LookAndFeel final : public juce::LookAndFeel_V4
{
public:
    LookAndFeel()
    {
        setColour (juce::TooltipWindow::backgroundColourId, colours::panelTop);
        setColour (juce::TooltipWindow::textColourId, colours::text);
        setColour (juce::TooltipWindow::outlineColourId, colours::panelEdge);
    }

    void drawRotarySlider (juce::Graphics& g, int x, int y, int w, int h, float pos, float, float, juce::Slider& s) override
    {
        drawKnob (g, juce::Rectangle<int> (x, y, w, h).toFloat().reduced (2.0f), pos, s.isEnabled() ? 1.0f : 0.4f);
    }

    juce::Font getPopupMenuFont() override { return font (14.0f); }
};

} // namespace ui
