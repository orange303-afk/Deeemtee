#pragma once

#include <juce_audio_processors/juce_audio_processors.h>
#include <juce_gui_basics/juce_gui_basics.h>

#include "PianoRoll.h"
#include "PluginProcessor.h"

namespace dmt
{

class DeeemteeEditor final : public juce::AudioProcessorEditor,
                             private juce::Timer
{
public:
    explicit DeeemteeEditor (DeeemteeProcessor&);
    ~DeeemteeEditor() override;

    void paint (juce::Graphics&) override;
    void resized() override;
    void parentHierarchyChanged() override;
    bool keyPressed (const juce::KeyPress&) override;

private:
    void timerCallback() override;
    void refreshVoices();
    void applyTheme();

    DeeemteeProcessor& processor;

    juce::LookAndFeel_V4 lookAndFeel;

    PianoRoll pianoRoll;

    juce::Label title, subtitle;
    juce::ComboBox voiceBox, modeBox, tuneBox;
    juce::Slider rateSlider, gainSlider;
    juce::Label rateLabel, gainLabel;
    juce::TextButton demoButton { "Demo part" };
    juce::TextButton clearButton { "Clear" };
    juce::Label statusLabel;

    std::unique_ptr<juce::AudioProcessorValueTreeState::ComboBoxAttachment> modeAttachment, tuneAttachment;
    std::unique_ptr<juce::AudioProcessorValueTreeState::SliderAttachment> rateAttachment, gainAttachment;

    juce::String lastStatus;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (DeeemteeEditor)
};

} // namespace dmt
