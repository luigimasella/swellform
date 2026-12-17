#include "PluginEditor.h"

namespace
{
    juce::RangedAudioParameter& param (juce::AudioProcessorValueTreeState& s, const char* id)
    {
        auto* p = s.getParameter (id);
        jassert (p != nullptr);
        return *p;
    }

    juce::RangedAudioParameter* findPolyParameter (juce::AudioProcessorValueTreeState& s)
    {
        if (auto* p = s.getParameter ("poly"))
            return p;
        return s.getParameter ("mode");
    }

    void drawScrew (juce::Graphics& g, juce::Point<float> c)
    {
        const auto r = juce::Rectangle<float> (9.0f, 9.0f).withCentre (c);
        g.setGradientFill (juce::ColourGradient (juce::Colour (0xff6c727c), r.getX(), r.getY(),
                                                 juce::Colour (0xff262a30), r.getRight(), r.getBottom(), false));
        g.fillEllipse (r);
        g.setColour (juce::Colours::black.withAlpha (0.55f));
        g.drawLine (r.getX() + 2.0f, r.getCentreY(), r.getRight() - 2.0f, r.getCentreY(), 1.2f);
    }

    void drawSectionLabel (juce::Graphics& g, const juce::String& text, juce::Rectangle<int> area, float alpha = 1.0f)
    {
        g.setFont (ui::labelFont (10.0f));
        g.setColour (ui::colours::textDim.withMultipliedAlpha (alpha));
        g.drawText (text, area, juce::Justification::centredLeft);
    }
}

//==============================================================================
SwellformPanel::SwellformPanel (SwellformProcessor& p)
    : processor (p),
      apvts (p.apvts),
      volume (param (apvts, ParamIDs::volume), "VOL", true),
      blend (param (apvts, ParamIDs::blend), "BLEND", true),
      attack (param (apvts, ParamIDs::attack), "ATTACK", true),
      decay (param (apvts, ParamIDs::decay), "DECAY", true),
      sens (param (apvts, ParamIDs::sensitivity), "SENS", false),
      curve (param (apvts, ParamIDs::curve)),
      continuousAttachment (param (apvts, ParamIDs::continuous), continuous),
      compressorAttachment (param (apvts, ParamIDs::compressor), compressor)
{
    for (juce::Component* c : { (juce::Component*) &volume, (juce::Component*) &blend, (juce::Component*) &attack,
                                (juce::Component*) &decay, (juce::Component*) &sens, (juce::Component*) &harmonix,
                                (juce::Component*) &tone, (juce::Component*) &harmonixVol, (juce::Component*) &curve,
                                (juce::Component*) &continuous, (juce::Component*) &compressor,
                                (juce::Component*) &preset1, (juce::Component*) &preset2, (juce::Component*) &preset3,
                                (juce::Component*) &triggerSwitch, (juce::Component*) &harmonixSwitch,
                                (juce::Component*) &pluckLed, (juce::Component*) &scope })
        addAndMakeVisible (c);

    continuous.setTooltip ("Continuous envelope: restarts the attack when the decay ends (tremolo)");
    compressor.setTooltip ("Input compressor on the wet path");
    pluckLed.setTooltip ("Flashes on every trigger: detected pluck, MIDI note or footswitch");
    triggerSwitch.setTooltip ("Fire the envelope by hand (MIDI notes fire it too)");
    triggerSwitch.onPress = [this] { processor.requestTrigger(); };

    if (auto* polyParam = findPolyParameter (apvts))
    {
        poly = std::make_unique<ui::LedToggle> ("POLY");
        poly->setClickingTogglesState (false);
        poly->setTooltip ("Poly: one envelope per note");
        auto* button = poly.get();
        polyAttachment = std::make_unique<juce::ParameterAttachment> (
            *polyParam, [button] (float v) { button->setToggleState (v >= 0.5f, juce::dontSendNotification); });
        poly->onClick = [this, button] { polyAttachment->setValueAsCompleteGesture (button->getToggleState() ? 0.0f : 1.0f); };
        polyAttachment->sendInitialUpdate();
        addAndMakeVisible (*poly);
    }
    else
    {
        addAndMakeVisible (polyPlaceholder);
    }

    setSize (kWidth, kHeight);
}

void SwellformPanel::paint (juce::Graphics& g)
{
    using namespace ui;
    auto bounds = getLocalBounds().toFloat();

    g.setGradientFill (juce::ColourGradient (colours::backgroundTop, 0.0f, 0.0f,
                                             colours::backgroundBottom, 0.0f, bounds.getBottom(), false));
    g.fillAll();

    // Enclosure
    auto enclosure = bounds.reduced (10.0f);
    juce::Path enc;
    enc.addRoundedRectangle (enclosure, 16.0f);
    juce::DropShadow (juce::Colours::black.withAlpha (0.6f), 18, { 0, 6 }).drawForPath (g, enc);
    g.setGradientFill (juce::ColourGradient (colours::panelTop, 0.0f, enclosure.getY(),
                                             colours::panelBottom, 0.0f, enclosure.getBottom(), false));
    g.fillPath (enc);
    g.setColour (juce::Colours::white.withAlpha (0.07f));
    g.drawRoundedRectangle (enclosure.reduced (0.5f), 16.0f, 1.0f);

    for (auto c : { enclosure.getTopLeft().translated (14.0f, 14.0f), enclosure.getTopRight().translated (-14.0f, 14.0f),
                    enclosure.getBottomLeft().translated (14.0f, -14.0f), enclosure.getBottomRight().translated (-14.0f, -14.0f) })
        drawScrew (g, c);

    // Header
    g.setFont (labelFont (22.0f).withExtraKerningFactor (0.22f));
    g.setColour (colours::text);
    g.drawText ("SWELLFORM", 40, 20, 260, 28, juce::Justification::centredLeft);
    g.setFont (labelFont (10.0f, false));
    g.setColour (colours::textDim);
    g.drawText ("ENVELOPE SWELL GENERATOR", 42, 44, 260, 14, juce::Justification::centredLeft);

    g.setColour (colours::accent);
    g.fillRoundedRectangle (40.0f, 64.0f, 34.0f, 2.0f, 1.0f);
    g.setColour (juce::Colours::white.withAlpha (0.06f));
    g.fillRect (78.0f, 64.5f, enclosure.getRight() - 78.0f - 30.0f, 1.0f);

    // Separators and group labels
    g.setColour (juce::Colours::white.withAlpha (0.06f));
    g.fillRect (30.0f, 228.0f, 660.0f, 1.0f);
    g.fillRect (30.0f, 386.0f, 660.0f, 1.0f);

    g.setColour (juce::Colours::white.withAlpha (0.04f));
    g.fillRoundedRectangle (fuzzGroupArea.toFloat(), 10.0f);
    drawSectionLabel (g, "HARMONIX", fuzzGroupArea.withHeight (18).translated (10, 2), kComingSoonAlpha + 0.2f);
    drawSectionLabel (g, "PRESET", presetLabelArea, kComingSoonAlpha + 0.2f);
}

void SwellformPanel::resized()
{
    // Row 1: big knobs, as on the hardware: VOL, BLEND, ATTACK, DECAY
    {
        const int top = 74, w = 150, h = 150, left = 60;
        juce::Component* knobs[] = { &volume, &blend, &attack, &decay };
        for (int i = 0; i < 4; ++i)
            knobs[i]->setBounds (left + i * w, top, w, h);
    }

    // Row 2: small knobs + envelope display
    {
        const int top = 238, w = 76, h = 106;
        sens.setBounds (34, top, w, h);
        fuzzGroupArea = { 118, top - 4, 3 * w + 12, h + 8 };
        harmonix.setBounds (124, top + 12, w, h - 12);
        tone.setBounds (124 + w, top + 12, w, h - 12);
        harmonixVol.setBounds (124 + 2 * w, top + 12, w, h - 12);
        scope.setBounds (372, top, 318, h);
    }

    // Row 3: curve, toggles, poly, presets
    {
        const int top = 346, h = 34;
        curve.setBounds (34, top - 2, 150, h + 4);
        continuous.setBounds (196, top, 116, h);
        compressor.setBounds (320, top, 86, h);

        auto polyBounds = juce::Rectangle<int> (418, top, 82, h);
        if (poly != nullptr) poly->setBounds (polyBounds);
        polyPlaceholder.setBounds (polyBounds);

        presetLabelArea = { 514, top, 52, h };
        preset1.setBounds (566, top, 36, h);
        preset2.setBounds (606, top, 36, h);
        preset3.setBounds (646, top, 36, h);
    }

    // Row 4: footswitches + pluck LED
    {
        const int top = 394, h = 74;
        triggerSwitch.setBounds (170, top, 120, h);
        harmonixSwitch.setBounds (430, top, 120, h);
        pluckLed.setBounds (600, 26, 80, 24);
    }
}

//==============================================================================
SwellformEditor::SwellformEditor (SwellformProcessor& p)
    : AudioProcessorEditor (p), swellProcessor (p), panel (p)
{
    setLookAndFeel (&lookAndFeel);
    addAndMakeVisible (panel);

    lastTriggerCount = swellProcessor.getTriggerCount();

    const double ratio = (double) SwellformPanel::kWidth / (double) SwellformPanel::kHeight;
    setResizable (true, true);
    setResizeLimits (SwellformPanel::kWidth * 3 / 4, SwellformPanel::kHeight * 3 / 4,
                     SwellformPanel::kWidth * 2, SwellformPanel::kHeight * 2);
    if (auto* c = getConstrainer())
        c->setFixedAspectRatio (ratio);
    setSize (SwellformPanel::kWidth, SwellformPanel::kHeight);

    startTimerHz (30);
}

SwellformEditor::~SwellformEditor()
{
    stopTimer();
    setLookAndFeel (nullptr);
}

void SwellformEditor::paint (juce::Graphics& g)
{
    g.fillAll (ui::colours::backgroundBottom);
}

void SwellformEditor::resized()
{
    const float scale = (float) getWidth() / (float) SwellformPanel::kWidth;
    panel.setBounds (0, 0, SwellformPanel::kWidth, SwellformPanel::kHeight);
    panel.setTransform (juce::AffineTransform::scale (scale));
}

void SwellformEditor::timerCallback()
{
    const int count = swellProcessor.getTriggerCount();
    if (count != lastTriggerCount)
    {
        lastTriggerCount = count;
        panel.pluckLed.flash();
    }
    panel.pluckLed.tick();
    panel.scope.push (swellProcessor.popEnvelopeDisplayLevel());

    const auto attackText = swellProcessor.apvts.getParameter (ParamIDs::attack)->getCurrentValueAsText();
    const auto decayText = swellProcessor.apvts.getParameter (ParamIDs::decay)->getCurrentValueAsText();
    panel.scope.setCaption ("A " + attackText + "   |   D " + decayText);
}
