#pragma once

#include <juce_audio_processors/juce_audio_processors.h>
#include <juce_gui_basics/juce_gui_basics.h>

#include "HardwareLookAndFeel.h"
#include "MidiTextEditor.h"
#include "PianoRoll.h"
#include "PluginProcessor.h"

#include <vector>

namespace dmt
{

class DeeemteeEditor final : public juce::AudioProcessorEditor,
                             public juce::FileDragAndDropTarget,
                             public juce::KeyListener,
                             private juce::Timer
{
public:
    explicit DeeemteeEditor (DeeemteeProcessor&);
    ~DeeemteeEditor() override;

    void paint (juce::Graphics&) override;
    void resized() override;
    void parentHierarchyChanged() override;
    bool keyPressed (const juce::KeyPress&) override;
    bool keyPressed (const juce::KeyPress&, juce::Component* originatingComponent) override;

    bool isInterestedInFileDrag (const juce::StringArray& files) override;
    void filesDropped (const juce::StringArray& files, int x, int y) override;

private:
    void timerCallback() override;
    void refreshVoices();
    void refreshPresets();
    void updateInputModeUi (bool grabFocus = false);
    void configureRotaryKnob (juce::Slider& slider, juce::Colour capColour,
                              double defaultVal, const juce::String& suffix,
                              const juce::String& tooltip);

    DeeemteeProcessor& processor;

    HardwareLookAndFeel lookAndFeel;
    PianoRoll pianoRoll;
    MidiTextEditor midiTextEditor;

    // Embedded clean NanoBanana chassis layers
    juce::Image chassisTopImage, bezelLeftImage, bezelRightImage, bezelBottomImage;

    // Rotary hardware knobs
    juce::Slider rateSlider, formantSlider, formantLinkSlider;
    juce::Slider vibratoSlider, robotSlider, widthSlider, gainSlider;

    // Tactile hardware selector keycaps & cream paper dropdowns
    juce::ComboBox engineBox, modeBox, tuneBox, playModeBox, snapBox;
    juce::ComboBox voiceBox, presetBox;

    // Hardware push-buttons
    juce::TextButton importMidiButton { "MIDI" };
    juce::TextButton recMidiButton { "REC MIDI" };
    juce::TextButton clearButton { "CLEAR" };
    juce::TextButton savePresetButton { "SAVE" };
    juce::TextButton loadPresetButton { "LOAD" };
    juce::TextButton aboutButton { "ABOUT" };

    juce::Label statusLabel;

    class AboutOverlay;
    std::unique_ptr<AboutOverlay> aboutOverlay;

    // Cached layout rectangles for chassis, Dymo labels, LED readouts, VU & tubes
    juce::Rectangle<int> chassisTopRect, roofRect, faceplateRect, rightBayRect;
    juce::Rectangle<int> bezelLeftRect, bezelRightRect, bezelBottomRect;
    juce::Rectangle<float> rateLabelRect, formantLabelRect, fLinkLabelRect;
    juce::Rectangle<float> vibratoLabelRect, robotLabelRect, widthLabelRect, gainLabelRect;
    juce::Rectangle<float> voiceLabelRect, presetsLabelRect;
    juce::Rectangle<float> rateLedRect, formantLedRect, fLinkLedRect, gainLedRect;

    float displayVuLevel = 0.0f;

    std::unique_ptr<juce::AudioProcessorValueTreeState::ComboBoxAttachment>
        modeAttachment, engineAttachment, tuneAttachment, playModeAttachment;
    std::unique_ptr<juce::AudioProcessorValueTreeState::SliderAttachment>
        rateAttachment, formantAttachment, formantLinkAttachment, vibratoAttachment, robotAttachment,
        widthAttachment, gainAttachment;

    std::vector<juce::File> presetFiles;
    std::unique_ptr<juce::FileChooser> fileChooser;
    juce::String lastStatus;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (DeeemteeEditor)
};

} // namespace dmt
