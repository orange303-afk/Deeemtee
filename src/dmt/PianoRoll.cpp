#include "PianoRoll.h"

#include <cmath>

namespace dmt
{

namespace
{
    bool isBlackKey (int midi) noexcept
    {
        const int n = midi % 12;
        return n == 1 || n == 3 || n == 6 || n == 8 || n == 10;
    }

    juce::String noteName (int midi)
    {
        static const char* names[] = { "C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B" };
        return juce::String (names[midi % 12]) + juce::String (midi / 12 - 1);
    }

    const juce::Colour kBackground { 0xff11141b };
    const juce::Colour kRowBlack { 0xff0c0e14 };
    const juce::Colour kRowWhite { 0xff151922 };
    const juce::Colour kGridQuarter { 0xff1e2430 };
    const juce::Colour kGridBeat { 0xff2a3140 };
    const juce::Colour kGridBar { 0xff3c465c };
    const juce::Colour kNoteFill { 0xff1f9e93 };
    const juce::Colour kNoteSelected { 0xff44e0cf };
    const juce::Colour kNotePending { 0xff39726e };
    const juce::Colour kPlayhead { 0xffff4d8d };
}

PianoRoll::PianoRoll (DeeemteeProcessor& p)
    : processor (p)
{
    setWantsKeyboardFocus (true);
    setMouseClickGrabsKeyboardFocus (true);

    textEditor.setMultiLine (false);
    textEditor.setReturnKeyStartsNewLine (false);
    textEditor.setFont (juce::Font (juce::FontOptions (16.0f)));
    textEditor.setColour (juce::TextEditor::backgroundColourId, juce::Colour (0xff1b2230));
    textEditor.setColour (juce::TextEditor::textColourId, juce::Colours::white);
    textEditor.setColour (juce::TextEditor::outlineColourId, kNoteSelected);
    textEditor.setVisible (false);
    textEditor.onReturnKey = [this] { closeTextEditor (true); };
    textEditor.onEscapeKey = [this] { closeTextEditor (false); };
    textEditor.onFocusLost = [this] { closeTextEditor (true); };
    addChildComponent (textEditor);

    startTimerHz (30);
}

PianoRoll::~PianoRoll()
{
    stopTimer();
}

void PianoRoll::timerCallback()
{
    repaint();
}

const PhraseNote* PianoRoll::findNoteAt (juce::Point<float> pos) const
{
    const auto& notes = processor.part.getNotes();

    for (int i = (int) notes.size() - 1; i >= 0; --i)
    {
        const auto& n = notes[(size_t) i];
        const float x = beatToX (n.startBeat);
        const float w = juce::jmax (6.0f, (float) (n.lengthBeats * pixelsPerBeat));
        const float y = noteToY (n.midiNote);
        const juce::Rectangle<float> r (x, y + 1.0f, w, rowHeight - 2.0f);
        if (r.contains (pos))
            return &n;
    }
    return nullptr;
}

double PianoRoll::snap (double beat) const
{
    constexpr double grid = 0.25;
    return std::round (beat / grid) * grid;
}

void PianoRoll::paint (juce::Graphics& g)
{
    g.fillAll (kBackground);

    const auto width = (float) getWidth();
    const auto height = (float) getHeight();
    const auto gridRight = width;
    const auto gridTop = rulerHeight;
    const auto gridBottom = height;

    const int rows = (int) std::ceil ((gridBottom - gridTop) / rowHeight);
    const int lowest = topNote - rows;

    // Ruler background goes down first so the bar numbers stay on top of it.
    g.setColour (juce::Colour (0xff0d1016));
    g.fillRect (0.0f, 0.0f, width, rulerHeight);
    g.setColour (kGridBar);
    g.fillRect (0.0f, rulerHeight - 1.0f, width, 1.0f);

    // Rows
    for (int midi = lowest; midi <= topNote; ++midi)
    {
        const float y = noteToY (midi);
        g.setColour (isBlackKey (midi) ? kRowBlack : kRowWhite);
        g.fillRect (keyWidth, y, gridRight - keyWidth, rowHeight);

        if (midi % 12 == 0)
        {
            g.setColour (juce::Colour (0xff1b202b));
            g.fillRect (keyWidth, y + rowHeight - 1.0f, gridRight - keyWidth, 1.0f);
        }
    }

    // Vertical grid
    const double firstBeat = std::floor (scrollBeat);
    for (double beat = firstBeat; ; beat += 0.25)
    {
        const float x = beatToX (beat);
        if (x > gridRight) break;
        if (x < keyWidth) continue;

        const bool isBar = std::fmod (beat, (double) beatsPerBar) < 1.0e-6;
        const bool isBeat = std::fmod (beat, 1.0) < 1.0e-6;

        g.setColour (isBar ? kGridBar : (isBeat ? kGridBeat : kGridQuarter));
        g.fillRect (x, gridTop, isBar ? 1.6f : 1.0f, gridBottom - gridTop);

        if (isBar)
        {
            g.setColour (juce::Colour (0xff6d7b99));
            g.setFont (juce::Font (juce::FontOptions (11.0f)));
            g.drawText (juce::String ((int) (beat / beatsPerBar) + 1),
                        juce::Rectangle<float> (x + 4.0f, 2.0f, 40.0f, rulerHeight - 4.0f),
                        juce::Justification::centredLeft, false);
        }
    }

    // Keyboard strip
    g.setColour (juce::Colour (0xff0a0c11));
    g.fillRect (0.0f, gridTop, keyWidth, gridBottom - gridTop);

    for (int midi = lowest; midi <= topNote; ++midi)
    {
        const float y = noteToY (midi);
        const bool black = isBlackKey (midi);
        const float inset = black ? keyWidth * 0.35f : 2.0f;
        const juce::Rectangle<float> key (inset, y + 0.5f, keyWidth - inset, rowHeight - 1.0f);

        g.setColour (black ? juce::Colour (0xff181c26) : juce::Colour (0xffd9dee8));
        g.fillRect (key);

        if (midi % 12 == 0)
        {
            g.setColour (juce::Colour (0xff8b95ab));
            g.setFont (juce::Font (juce::FontOptions (9.0f)));
            g.drawText (noteName (midi), key.reduced (2.0f, 0.0f),
                        juce::Justification::centredRight, false);
        }
    }

    // Notes
    const auto& notes = processor.part.getNotes();
    for (const auto& n : notes)
    {
        const float x = beatToX (n.startBeat);
        const float w = juce::jmax (6.0f, (float) (n.lengthBeats * pixelsPerBeat));
        const float y = noteToY (n.midiNote);

        if (x + w < keyWidth || x > gridRight || y + rowHeight < gridTop || y > gridBottom)
            continue;

        juce::Rectangle<float> r (x, y + 1.0f, w, rowHeight - 2.0f);
        const bool selected = n.id == selectedId;
        const bool ready = n.text.trim().isNotEmpty() && processor.renderer.hasClipFor (n);

        g.setColour (selected ? kNoteSelected : (ready ? kNoteFill : kNotePending));
        g.fillRoundedRectangle (r, 2.5f);

        if (selected)
        {
            g.setColour (juce::Colours::white.withAlpha (0.8f));
            g.drawRoundedRectangle (r.reduced (0.5f), 2.5f, 1.0f);
        }

        // Phrase text
        const auto textArea = r.reduced (4.0f, 0.0f);
        if (textArea.getWidth() > 12.0f)
        {
            g.setColour (selected ? juce::Colour (0xff04231f) : juce::Colours::white.withAlpha (0.92f));
            g.setFont (juce::Font (juce::FontOptions (juce::jmin (12.0f, rowHeight - 2.0f))));
            g.drawText (n.text.isNotEmpty() ? n.text : juce::String ("..."),
                        textArea, juce::Justification::centredLeft, false);
        }

        // Render state dot
        if (n.text.trim().isNotEmpty() && ! ready && w > 20.0f)
        {
            g.setColour (juce::Colour (0xffffc857));
            g.fillEllipse (r.getRight() - 7.0f, r.getCentreY() - 2.0f, 4.0f, 4.0f);
        }
    }

    // Ruler edge
    g.setColour (juce::Colour (0xff252b38));
    g.fillRect (0.0f, rulerHeight - 1.0f, width, 1.0f);

    // Playhead
    if (processor.isHostPlaying())
    {
        const float x = beatToX (processor.getPlayheadBeat());
        if (x >= keyWidth && x <= gridRight)
        {
            g.setColour (kPlayhead);
            g.fillRect (x - 1.0f, 0.0f, 2.0f, gridBottom);
            g.fillEllipse (x - 4.0f, 0.0f, 8.0f, 8.0f);
        }
    }

    // Left/right edges
    g.setColour (juce::Colour (0xff252b38));
    g.fillRect (keyWidth - 1.0f, gridTop, 1.0f, gridBottom - gridTop);
}

void PianoRoll::resized()
{
    if (textEditor.isVisible())
        closeTextEditor (true);
}

void PianoRoll::selectNote (juce::int64 id)
{
    if (selectedId == id)
        return;
    selectedId = id;
    repaint();
}

void PianoRoll::mouseDown (const juce::MouseEvent& e)
{
    grabKeyboardFocus();

    const auto pos = e.position;

    if (pos.x < keyWidth)
        return;

    if (auto* note = findNoteAt (pos))
    {
        selectNote (note->id);

        if (e.mods.isRightButtonDown() || e.mods.isAltDown())
        {
            processor.part.beginTransaction();
            processor.part.removeNote (note->id);
            processor.part.endTransaction();
            selectedId = 0;
            return;
        }

        const float x = beatToX (note->startBeat);
        const float w = juce::jmax (6.0f, (float) (note->lengthBeats * pixelsPerBeat));
        const bool onEdge = (x + w - pos.x) <= 8.0f;

        dragMode = onEdge ? DragMode::resize : DragMode::move;
        dragNoteId = note->id;
        dragStartBeat = note->startBeat;
        dragStartLength = note->lengthBeats;
        dragStartNote = note->midiNote;
        dragStartPoint = pos;

        processor.part.beginTransaction();
        return;
    }

    // Empty space: create a note and ask for its phrase right away.
    const double beat = juce::jmax (0.0, snap (xToBeat (pos.x)));
    const int midi = juce::jlimit (24, 108, yToNote (pos.y));

    selectedId = processor.part.addNote (beat, 1.0, midi, "");
    openTextEditor (selectedId);
}

void PianoRoll::mouseDrag (const juce::MouseEvent& e)
{
    if (dragMode == DragMode::none || dragNoteId == 0)
        return;

    const auto pos = e.position;

    if (dragMode == DragMode::move)
    {
        const double deltaBeats = (pos.x - dragStartPoint.x) / pixelsPerBeat;
        const int deltaNotes = juce::roundToInt (-(pos.y - dragStartPoint.y) / rowHeight);

        processor.part.setPosition (dragNoteId,
                                    juce::jmax (0.0, snap (dragStartBeat + deltaBeats)),
                                    juce::jlimit (24, 108, dragStartNote + deltaNotes));
    }
    else
    {
        const double newLength = snap (xToBeat (pos.x) - dragStartBeat);
        processor.part.setLength (dragNoteId, juce::jmax (0.25, newLength));
    }
}

void PianoRoll::mouseUp (const juce::MouseEvent&)
{
    if (dragMode != DragMode::none)
        processor.part.endTransaction();

    dragMode = DragMode::none;
    dragNoteId = 0;
}

void PianoRoll::mouseDoubleClick (const juce::MouseEvent& e)
{
    if (e.position.x < keyWidth)
        return;

    if (auto* note = findNoteAt (e.position))
    {
        selectNote (note->id);
        openTextEditor (note->id);
    }
}

void PianoRoll::mouseWheelMove (const juce::MouseEvent& e, const juce::MouseWheelDetails& wheel)
{
    if (e.mods.isCtrlDown() || e.mods.isCommandDown())
    {
        const double anchorBeat = xToBeat (e.position.x);
        pixelsPerBeat = juce::jlimit (16.0, 320.0, pixelsPerBeat * (wheel.deltaY > 0 ? 1.12 : 1.0 / 1.12));
        scrollBeat = juce::jmax (0.0, anchorBeat - (e.position.x - keyWidth) / pixelsPerBeat);
    }
    else if (e.mods.isShiftDown() || std::abs (wheel.deltaX) > std::abs (wheel.deltaY))
    {
        scrollBeat = juce::jmax (0.0, scrollBeat - (wheel.deltaX != 0.0f ? wheel.deltaX : wheel.deltaY) * 8.0);
    }
    else
    {
        const int rowsStep = juce::roundToInt (wheel.deltaY * 3.0f);
        topNote = juce::jlimit (60, 108, topNote + rowsStep);
    }

    repaint();
}

bool PianoRoll::keyPressed (const juce::KeyPress& key)
{
    if (key == juce::KeyPress::deleteKey || key == juce::KeyPress::backspaceKey)
    {
        deleteSelected();
        return true;
    }

    if (key.getModifiers().isCommandDown() && key.getKeyCode() == 'Z')
    {
        if (key.getModifiers().isShiftDown())
            processor.part.redo();
        else
            processor.part.undo();
        return true;
    }

    if (key.getKeyCode() == juce::KeyPress::leftKey)
    {
        scrollBeat = juce::jmax (0.0, scrollBeat - 1.0);
        repaint();
        return true;
    }

    if (key.getKeyCode() == juce::KeyPress::rightKey)
    {
        scrollBeat += 1.0;
        repaint();
        return true;
    }

    return false;
}

void PianoRoll::deleteSelected()
{
    if (selectedId == 0)
        return;

    processor.part.beginTransaction();
    processor.part.removeNote (selectedId);
    processor.part.endTransaction();
    selectedId = 0;
    repaint();
}

void PianoRoll::openTextEditor (juce::int64 noteId)
{
    const PhraseNote* note = nullptr;
    for (auto& n : processor.part.getNotes())
        if (n.id == noteId)
            note = &n;

    if (note == nullptr)
        return;

    editingNoteId = noteId;

    const float x = beatToX (note->startBeat);
    const float w = juce::jmax (80.0f, (float) (note->lengthBeats * pixelsPerBeat));
    const float y = noteToY (note->midiNote);

    textEditor.setBounds (juce::Rectangle<float> (x, y - 6.0f, juce::jmin (w, (float) getWidth() - x - 4.0f), rowHeight + 12.0f).toNearestInt());
    textEditor.setText (note->text, false);
    textEditor.setVisible (true);
    textEditor.grabKeyboardFocus();
    textEditor.selectAll();

    processor.requestAudition (noteId);
}

void PianoRoll::closeTextEditor (bool commit)
{
    if (! textEditor.isVisible())
        return;

    const auto id = editingNoteId;
    const auto text = textEditor.getText().trim();

    textEditor.setVisible (false);
    editingNoteId = 0;

    if (id != 0)
    {
        const PhraseNote* note = nullptr;
        for (auto& n : processor.part.getNotes())
            if (n.id == id)
                note = &n;

        const bool hadText = note != nullptr && note->text.trim().isNotEmpty();

        if (text.isEmpty() && ! hadText)
        {
            // A note created by a click and then abandoned leaves nothing behind.
            processor.part.beginTransaction();
            processor.part.removeNote (id);
            processor.part.endTransaction();
            selectedId = 0;
        }
        else if (commit)
        {
            processor.part.beginTransaction();
            processor.part.setText (id, text);
            processor.part.endTransaction();
            processor.requestAudition (id);
        }
    }

    grabKeyboardFocus();
    repaint();
}

} // namespace dmt
