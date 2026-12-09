#pragma once

#include <juce_gui_basics/juce_gui_basics.h>

#include "PluginProcessor.h"

#include <set>
#include <vector>

namespace dmt
{

/**
    Vocal piano roll editor where every note carries a phrase or hyphen-linked syllable.

    Interactions
      * click empty space            create a note and type its phrase
      * drag empty space             marquee multi-select notes
      * click note (Shift+click)     select (toggle multi-select)
      * drag note body               move note(s) in time & pitch (Shift bypasses snap)
      * Alt + drag note(s)           duplicate note(s) and drag copies
      * drag left or right edge      resize start or end of note
      * double click note            edit the phrase
      * right click note             context menu (Edit / Duplicate / Per-note Voice / Delete)
      * drag in bottom lane          edit note velocity
      * click/drag top ruler         move playhead (standalone)
      * drop .mid file               import MIDI melody
      * wheel                        vertical scroll, Shift+wheel horiz, Ctrl+wheel X-zoom, Alt+wheel Y-zoom
      * Ctrl+A / Ctrl+D / Del / Space / Ctrl+Z / Ctrl+Shift+Z
*/
class PianoRoll final : public juce::Component,
                        public juce::FileDragAndDropTarget,
                        private juce::Timer
{
public:
    explicit PianoRoll (DeeemteeProcessor&);
    ~PianoRoll() override;

    void paint (juce::Graphics&) override;
    void paintOverChildren (juce::Graphics&) override;
    void resized() override;

    void mouseMove (const juce::MouseEvent&) override;
    void mouseDown (const juce::MouseEvent&) override;
    void mouseDrag (const juce::MouseEvent&) override;
    void mouseUp (const juce::MouseEvent&) override;
    void mouseDoubleClick (const juce::MouseEvent&) override;
    void mouseWheelMove (const juce::MouseEvent&, const juce::MouseWheelDetails&) override;
    void mouseMagnify (const juce::MouseEvent&, float scaleFactor) override;
    bool keyPressed (const juce::KeyPress&) override;

    // FileDragAndDropTarget (drag .mid / DAW clip onto piano roll)
    bool isInterestedInFileDrag (const juce::StringArray& files) override;
    void fileDragEnter (const juce::StringArray& files, int x, int y) override;
    void fileDragExit (const juce::StringArray& files) override;
    void filesDropped (const juce::StringArray& files, int x, int y) override;

    void setSnapBeats (double beats) noexcept { snapBeats = beats; repaint(); }
    double getSnapBeats() const noexcept { return snapBeats; }

    bool isEditingText() const noexcept { return textEditor.isVisible(); }
    void frameNotesInView();

    void selectSingleNote (juce::int64 id);
    void selectAll();
    void deleteSelected();
    void duplicateSelected();
    void transposeSelected (int semitones);

private:
    void timerCallback() override;

    float gridBottomY() const noexcept { return (float) getHeight() - velocityHeight; }
    float beatToX (double beat) const noexcept { return keyWidth + (float) ((beat - scrollBeat) * pixelsPerBeat); }
    double xToBeat (float x) const noexcept { return scrollBeat + (x - keyWidth) / pixelsPerBeat; }
    float noteToY (int midi) const noexcept { return rulerHeight + (float) ((topNote - midi) * rowHeight); }
    int yToNote (float y) const noexcept { return topNote - (int) std::floor ((y - rulerHeight) / rowHeight); }

    const PhraseNote* findNoteAt (juce::Point<float> pos) const;
    const PhraseNote* findVelocityNoteAt (juce::Point<float> pos) const;
    double snap (double beat, bool bypassSnap = false) const;
    void openTextEditor (juce::int64 noteId);
    void closeTextEditor (bool commit);
    void showNoteContextMenu (juce::int64 noteId);
    juce::String shortVoiceName (const juce::String& voiceId) const;
    juce::Colour voiceOverrideColour (const juce::String& voiceId) const;

    DeeemteeProcessor& processor;

    std::set<juce::int64> selectedIds;

    double scrollBeat = 0.0;
    double pixelsPerBeat = 72.0;
    float rowHeight = 18.0f;
    int topNote = 79;
    int beatsPerBar = 4;
    double snapBeats = 0.25;

    static constexpr float keyWidth = 56.0f;
    static constexpr float rulerHeight = 24.0f;
    static constexpr float velocityHeight = 48.0f;

    enum class DragMode
    {
        none,
        move,
        resizeLeft,
        resizeRight,
        marquee,
        emptyClickCandidate,
        velocity,
        pan
    };

    struct InitialNotePos
    {
        juce::int64 id = 0;
        double startBeat = 0.0;
        double lengthBeats = 1.0;
        int midiNote = 60;
    };

    DragMode dragMode = DragMode::none;
    juce::int64 dragPrimaryId = 0;
    std::vector<InitialNotePos> dragInitials;
    juce::Point<float> dragStartPoint;
    juce::Rectangle<float> marqueeRect;
    bool marqueeAdditive = false;
    bool altCopyPerformed = false;
    int dragLastAuditionMidi = -1;
    bool isMidiDragOver = false;
    double panStartScrollBeat = 0.0;
    int panStartTopNote = 79;
    float wheelScrollAccumY = 0.0f;

    juce::Image screenGlassImage;
    juce::TextEditor textEditor;
    juce::int64 editingNoteId = 0;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (PianoRoll)
};

} // namespace dmt
