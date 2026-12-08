#pragma once

#include <juce_gui_basics/juce_gui_basics.h>

#include "PluginProcessor.h"

namespace dmt
{

/**
    The main view: a piano roll where every note carries a phrase.

    Interactions
      * click on empty space      create a note (and type its phrase)
      * drag note body            move in time and pitch
      * drag right edge           change length
      * double click              edit the phrase
      * alt-click / right click   delete
      * wheel                     scroll, shift+wheel horizontally, ctrl+wheel zoom
      * Delete / Backspace        delete the selected note
*/
class PianoRoll final : public juce::Component,
                        private juce::Timer
{
public:
    explicit PianoRoll (DeeemteeProcessor&);
    ~PianoRoll() override;

    void paint (juce::Graphics&) override;
    void resized() override;

    void mouseDown (const juce::MouseEvent&) override;
    void mouseDrag (const juce::MouseEvent&) override;
    void mouseUp (const juce::MouseEvent&) override;
    void mouseDoubleClick (const juce::MouseEvent&) override;
    void mouseWheelMove (const juce::MouseEvent&, const juce::MouseWheelDetails&) override;
    bool keyPressed (const juce::KeyPress&) override;

    void selectNote (juce::int64 id);
    juce::int64 getSelectedNote() const noexcept { return selectedId; }
    void deleteSelected();

private:
    void timerCallback() override;

    float beatToX (double beat) const noexcept { return keyWidth + (float) ((beat - scrollBeat) * pixelsPerBeat); }
    double xToBeat (float x) const noexcept { return scrollBeat + (x - keyWidth) / pixelsPerBeat; }
    float noteToY (int midi) const noexcept { return rulerHeight + (float) ((topNote - midi) * rowHeight); }
    int yToNote (float y) const noexcept { return topNote - (int) std::floor ((y - rulerHeight) / rowHeight); }

    const PhraseNote* findNoteAt (juce::Point<float> pos) const;
    double snap (double beat) const;
    void openTextEditor (juce::int64 noteId);
    void closeTextEditor (bool commit);

    DeeemteeProcessor& processor;

    juce::int64 selectedId = 0;

    double scrollBeat = 0.0;
    double pixelsPerBeat = 64.0;
    float rowHeight = 13.0f;
    int topNote = 84;
    int beatsPerBar = 4;

    static constexpr float keyWidth = 56.0f;
    static constexpr float rulerHeight = 24.0f;

    // drag state
    enum class DragMode { none, move, resize };
    DragMode dragMode = DragMode::none;
    juce::int64 dragNoteId = 0;
    double dragStartBeat = 0.0;
    double dragStartLength = 0.0;
    int dragStartNote = 60;
    juce::Point<float> dragStartPoint;

    juce::TextEditor textEditor;
    juce::int64 editingNoteId = 0;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (PianoRoll)
};

} // namespace dmt
