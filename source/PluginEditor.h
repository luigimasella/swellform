#pragma once

#include "PluginProcessor.h"
#include "ui/Theme.h"
#include "ui/Widgets.h"

#include <memory>

/** All controls, laid out in a fixed 720 x 480 design space; the editor scales it. */
class SwellformPanel final : public juce::Component
{
public:
    static constexpr int kWidth = 720;
    static constexpr int kHeight = 480;

    explicit SwellformPanel (SwellformProcessor&);

    void paint (juce::Graphics&) override;
    void resized() override;

    ui::StatusLed pluckLed { "PLUCK" };
    ui::EnvelopeScope scope;

private:
    SwellformProcessor& processor;
    juce::AudioProcessorValueTreeState& apvts;

    ui::Knob volume, blend, attack, decay, sens;
    ui::PlaceholderKnob harmonix { "HARMONIX" }, tone { "TONE" }, harmonixVol { "H.VOL" };

    ui::CurveSelector curve;
    ui::LedToggle continuous { "CONT. ENV" }, compressor { "COMP" };
    juce::ButtonParameterAttachment continuousAttachment, compressorAttachment;

    // POLY: attaches to a "poly"/"mode" parameter if the processor has one, else a placeholder.
    std::unique_ptr<ui::LedToggle> poly;
    std::unique_ptr<juce::ParameterAttachment> polyAttachment;
    ui::PlaceholderButton polyPlaceholder { "POLY" };
    ui::PlaceholderButton preset1 { "1" }, preset2 { "2" }, preset3 { "3" };

    ui::Footswitch triggerSwitch { "TRIGGER", false }, harmonixSwitch { "HARMONIX", true };

    juce::Rectangle<int> fuzzGroupArea, presetLabelArea;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (SwellformPanel)
};

class SwellformEditor final : public juce::AudioProcessorEditor, private juce::Timer
{
public:
    explicit SwellformEditor (SwellformProcessor&);
    ~SwellformEditor() override;

    void paint (juce::Graphics&) override;
    void resized() override;

private:
    void timerCallback() override;

    SwellformProcessor& swellProcessor;
    ui::LookAndFeel lookAndFeel;
    SwellformPanel panel;
    juce::TooltipWindow tooltips { this, 600 };
    int lastTriggerCount = 0;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (SwellformEditor)
};
