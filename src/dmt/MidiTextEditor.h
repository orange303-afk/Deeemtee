#pragma once

#include <juce_gui_basics/juce_gui_basics.h>
#include "PluginProcessor.h"

namespace dmt
{

/**
    Retro CRT terminal text editor for MIDI Script Mode:
    one line = one phrase triggered in sequence by incoming MIDI notes/chords.
    Features a blinking phosphor underscore cursor '_', clickable line-number gutter
    to set the next playable line, live playback highlight, and per-line prerender LEDs.
*/
class MidiTextEditor final : public juce::Component,
                             private juce::TextEditor::Listener,
                             private juce::Timer
{
public:
    explicit MidiTextEditor (DeeemteeProcessor& processorToUse);
    ~MidiTextEditor() override;

    void paint (juce::Graphics& g) override;
    void paintOverChildren (juce::Graphics& g) override;
    void resized() override;
    void mouseDown (const juce::MouseEvent& e) override;

    void syncFromProcessor();
    void focusEditor();
    bool isEditorFocused() const noexcept;

private:
    class CrtTextEditor;

    void textEditorTextChanged (juce::TextEditor&) override;
    void timerCallback() override;
    void rebuildLineStarts();

    DeeemteeProcessor& processor;
    std::unique_ptr<CrtTextEditor> editor;

    static constexpr int kHeaderHeight = 24;
    static constexpr int kGutterWidth = 62;

    std::vector<int> lineStartChars;
    std::vector<bool> lineHasText;

    bool suppressTextCallback = false;
    bool cursorBlinkOn = true;
    int blinkTick = 0;
    int lastNextLine = -1;
    int lastActiveLine = -1;
    juce::uint64 lastPlanGen = 0;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MidiTextEditor)
};

} // namespace dmt
