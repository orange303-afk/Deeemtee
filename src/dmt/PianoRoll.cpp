#include "PianoRoll.h"
#include "BinaryData.h"
#include "HardwareLookAndFeel.h"

#include <cmath>
#include <unordered_map>

namespace dmt
{

namespace
{
    bool isBlackKey (int midi) noexcept
    {
        const int n = ((midi % 12) + 12) % 12;
        return n == 1 || n == 3 || n == 6 || n == 8 || n == 10;
    }

    juce::String noteName (int midi)
    {
        static const char* names[] = { "C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B" };
        const int idx = ((midi % 12) + 12) % 12;
        return juce::String (names[idx]) + juce::String (midi / 12 - 1);
    }

    const juce::Colour kBackground { 0xff0d121a };
    const juce::Colour kRowBlack { 0xff0a0e16 };
    const juce::Colour kRowWhite { 0xff131924 };
    const juce::Colour kGridSub { 0xff1a2230 };
    const juce::Colour kGridBeat { 0xff263144 };
    const juce::Colour kGridBar { 0xff3b4a64 };
    const juce::Colour kNoteFill { 0xff199e95 };
    const juce::Colour kNoteVoiceOverride { 0xff7756c4 };
    const juce::Colour kNoteSelected { 0xff49f0df };
    const juce::Colour kNotePending { 0xff2b5959 };
    const juce::Colour kPlayhead { 0xffe8437f };
    const juce::Colour kVelBg { 0xff0a0e15 };
}

PianoRoll::PianoRoll (DeeemteeProcessor& p)
    : processor (p)
{
    setWantsKeyboardFocus (true);
    setMouseClickGrabsKeyboardFocus (true);

    screenGlassImage = juce::ImageCache::getFromMemory (dmt_assets::screen_glass_png, dmt_assets::screen_glass_pngSize);

    textEditor.setMultiLine (false);
    textEditor.setReturnKeyStartsNewLine (false);
    textEditor.setFont (HardwareLookAndFeel::makeLcdFont (16.5f));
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
    if (pos.y < rulerHeight || pos.y > gridBottomY())
        return nullptr;

    const auto& notes = processor.part.getNotes();

    for (int i = (int) notes.size() - 1; i >= 0; --i)
    {
        const auto& n = notes[(size_t) i];
        const float x = beatToX (n.startBeat);
        const float w = juce::jmax (8.0f, (float) (n.lengthBeats * pixelsPerBeat));
        const float y = noteToY (n.midiNote);
        const juce::Rectangle<float> r (x, y + 1.0f, w, rowHeight - 2.0f);
        if (r.contains (pos))
            return &n;
    }
    return nullptr;
}

const PhraseNote* PianoRoll::findVelocityNoteAt (juce::Point<float> pos) const
{
    const auto& notes = processor.part.getNotes();
    const PhraseNote* best = nullptr;
    float bestDist = 14.0f;

    for (const auto& n : notes)
    {
        const float x = beatToX (n.startBeat) + 4.0f;
        const float d = std::abs (pos.x - x);
        if (d < bestDist)
        {
            bestDist = d;
            best = &n;
        }
    }
    return best;
}

double PianoRoll::snap (double beat, bool bypassSnap) const
{
    if (bypassSnap || snapBeats <= 1.0e-6)
        return juce::jmax (0.0, beat);
    return juce::jmax (0.0, std::round (beat / snapBeats) * snapBeats);
}

juce::String PianoRoll::shortVoiceName (const juce::String& voiceId) const
{
    if (voiceId.isEmpty())
        return {};
    for (const auto& v : processor.getVoices())
        if (v.id == voiceId)
            return v.name;
    return voiceId.fromLastOccurrenceOf ("\\", false, false);
}

juce::Colour PianoRoll::voiceOverrideColour (const juce::String& voiceId) const
{
    // Distinct high-contrast retro-CRT phosphor hues (none collide with default cyan-teal)
    static const juce::Colour palette[] =
    {
        juce::Colour (0xffd97a26), // warm amber orange
        juce::Colour (0xff8b5cf6), // vivid violet
        juce::Colour (0xffd9468f), // rose magenta
        juce::Colour (0xff7ab832), // acid lime
        juce::Colour (0xffdc4c4c), // coral crimson
        juce::Colour (0xffcfa328), // solar gold
        juce::Colour (0xff3d7de0), // electric cobalt
        juce::Colour (0xffb55cd6)  // orchid purple
    };
    constexpr int kCount = (int) (sizeof (palette) / sizeof (palette[0]));

    const auto voices = processor.getVoices();
    for (int i = 0; i < (int) voices.size(); ++i)
    {
        if (voices[(size_t) i].id == voiceId)
            return palette[i % kCount];
    }

    const auto h = (size_t) voiceId.hashCode();
    return palette[h % (size_t) kCount];
}

void PianoRoll::paint (juce::Graphics& g)
{
    g.fillAll (kBackground);

    const auto width = (float) getWidth();
    const auto height = (float) getHeight();
    const auto gridRight = width;
    const auto gridTop = rulerHeight;
    const auto gridBottom = gridBottomY();

    const int rows = (int) std::ceil ((gridBottom - gridTop) / rowHeight) + 1;
    const int lowest = topNote - rows;

    // Ruler background
    g.setColour (juce::Colour (0xff0d1016));
    g.fillRect (0.0f, 0.0f, width, rulerHeight);
    g.setColour (kGridBar);
    g.fillRect (0.0f, rulerHeight - 1.0f, width, 1.0f);

    // Clip grid drawing strictly above the velocity lane.
    {
        juce::Graphics::ScopedSaveState clipState (g);
        g.reduceClipRegion (juce::Rectangle<int> (0, (int) gridTop, getWidth(), (int) (gridBottom - gridTop)));

        // Pitch rows
        for (int midi = lowest; midi <= topNote; ++midi)
        {
            const float y = noteToY (midi);
            g.setColour (isBlackKey (midi) ? kRowBlack : kRowWhite);
            g.fillRect (keyWidth, y, gridRight - keyWidth, rowHeight);

            if (((midi % 12) + 12) % 12 == 0)
            {
                g.setColour (juce::Colour (0xff1d2433));
                g.fillRect (keyWidth, y + rowHeight - 1.0f, gridRight - keyWidth, 1.0f);
            }
        }

        // Vertical grid lines
        const double step = (snapBeats > 0.05 && snapBeats <= 1.0) ? snapBeats : 0.25;
        const double firstBeat = std::floor (scrollBeat);
        for (double beat = firstBeat; ; beat += step)
        {
            const float x = beatToX (beat);
            if (x > gridRight) break;
            if (x < keyWidth) continue;

            const double barRem = std::fmod (beat + 1.0e-6, (double) beatsPerBar);
            const double beatRem = std::fmod (beat + 1.0e-6, 1.0);
            const bool isBar = barRem < 1.0e-4;
            const bool isBeat = beatRem < 1.0e-4;

            g.setColour (isBar ? kGridBar : (isBeat ? kGridBeat : kGridSub));
            g.fillRect (x, gridTop, isBar ? 1.5f : 1.0f, gridBottom - gridTop);
        }

        // Keyboard strip (3D shaded vintage ivory & ebony keys)
        g.setColour (juce::Colour (0xff090c11));
        g.fillRect (0.0f, gridTop, keyWidth, gridBottom - gridTop);

        for (int midi = lowest; midi <= topNote; ++midi)
        {
            const float y = noteToY (midi);
            const bool black = isBlackKey (midi);
            const float inset = black ? keyWidth * 0.32f : 2.0f;
            const juce::Rectangle<float> key (inset, y + 0.5f, keyWidth - inset - 1.0f, rowHeight - 1.0f);

            if (black)
            {
                juce::ColourGradient kg (juce::Colour (0xff2c303a), key.getX(), key.getY(),
                                         juce::Colour (0xff12151c), key.getRight(), key.getBottom(), false);
                g.setGradientFill (kg);
                g.fillRoundedRectangle (key, 1.5f);
                g.setColour (juce::Colours::white.withAlpha (0.08f));
                g.drawLine (key.getX() + 1.0f, key.getY() + 1.0f, key.getRight() - 1.0f, key.getY() + 1.0f, 0.8f);
            }
            else
            {
                juce::ColourGradient kg (juce::Colour (0xffe0dcd0), key.getX(), key.getY(),
                                         juce::Colour (0xffb7b2a4), key.getRight(), key.getBottom(), false);
                g.setGradientFill (kg);
                g.fillRect (key);
                g.setColour (juce::Colours::black.withAlpha (0.28f));
                g.drawLine (key.getX(), key.getBottom() - 0.5f, key.getRight(), key.getBottom() - 0.5f, 0.8f);
            }

            if (((midi % 12) + 12) % 12 == 0)
            {
                g.setColour (juce::Colour (0xff3c424e));
                g.setFont (HardwareLookAndFeel::makeLcdFont (juce::jmin (11.5f, rowHeight - 2.5f), true));
                g.drawText (noteName (midi), key.reduced (3.0f, 0.0f),
                            juce::Justification::centredRight, false);
            }
        }

        // Lock-free lookup of rendered clips from current atomic PlaybackPlan (ZERO mutexes!).
        std::unordered_map<juce::int64, const Clip*> clipById;
        if (const auto* plan = processor.renderer.getPlan())
        {
            clipById.reserve (plan->notes.size());
            for (const auto& pn : plan->notes)
                if (pn.clip != nullptr)
                    clipById[pn.id] = pn.clip.get();
        }

        const double bpm = juce::jmax (20.0, processor.getHostTempo());
        const double spb = 60.0 / bpm * juce::jmax (8000.0, processor.getSampleRate());
        const auto globalVoiceId = processor.getVoiceId();

        // Notes
        const auto& notes = processor.part.getNotes();
        for (const auto& n : notes)
        {
            const float x = beatToX (n.startBeat);
            const float w = juce::jmax (8.0f, (float) (n.lengthBeats * pixelsPerBeat));
            const float y = noteToY (n.midiNote);

            if (x + w < keyWidth || x > gridRight || y + rowHeight < gridTop || y > gridBottom)
                continue;

            const auto clipIt = clipById.find (n.id);
            const Clip* clip = (clipIt != clipById.end()) ? clipIt->second : nullptr;
            const bool selected = selectedIds.count (n.id) > 0;
            const bool ready = n.text.trim().isNotEmpty() && clip != nullptr;
            const bool hasCustomVoice = n.voiceId.isNotEmpty() && n.voiceId != globalVoiceId;
            const auto baseCol = hasCustomVoice ? voiceOverrideColour (n.voiceId) : kNoteFill;

            // In Speech mode, show faint ghost extension if rendered audio is longer than note box.
            if (clip != nullptr && spb > 0.0)
            {
                const double clipBeats = (double) clip->buffer.getNumSamples() / spb;
                const float clipW = (float) (clipBeats * pixelsPerBeat);
                if (clipW > w + 4.0f)
                {
                    g.setColour (baseCol.withAlpha (0.22f));
                    g.fillRoundedRectangle (x + w, y + 3.0f, clipW - w, rowHeight - 6.0f, 2.0f);
                }
            }

            const juce::Rectangle<float> r (x, y + 1.0f, w, rowHeight - 2.0f);
            const auto pendingCol = hasCustomVoice ? baseCol.darker (0.42f).withMultipliedSaturation (0.65f) : kNotePending;
            const auto selectedCol = hasCustomVoice ? baseCol.brighter (0.45f) : kNoteSelected;
            const auto fillCol = selected ? selectedCol : (ready ? baseCol : pendingCol);

            // Subtle CRT phosphor cyan glow behind ready/selected note pills
            if (ready || selected)
            {
                g.setColour (fillCol.withAlpha (selected ? 0.28f : 0.16f));
                g.fillRoundedRectangle (r.expanded (1.8f), 4.5f);
            }

            juce::ColourGradient noteGrad (fillCol.brighter (0.16f), r.getX(), r.getY(),
                                           fillCol.darker (0.18f), r.getX(), r.getBottom(), false);
            g.setGradientFill (noteGrad);
            g.fillRoundedRectangle (r, 3.0f);

            // Mini-waveform overlay inside ready note
            if (clip != nullptr && w > 24.0f)
            {
                g.setColour ((selected ? juce::Colour (0xff04231f) : juce::Colours::white).withAlpha (0.18f));
                const float cy = r.getCentreY();
                const float maxHalf = (r.getHeight() - 3.0f) * 0.45f;
                const float binW = r.getWidth() / 64.0f;
                for (int b = 0; b < 64; ++b)
                {
                    const float h = clip->waveform[(size_t) b] * maxHalf;
                    if (h > 0.5f)
                        g.fillRect (r.getX() + (float) b * binW, cy - h, juce::jmax (1.0f, binW - 0.3f), h * 2.0f);
                }
            }

            if (selected)
            {
                g.setColour (juce::Colours::white.withAlpha (0.9f));
                g.drawRoundedRectangle (r.reduced (0.5f), 3.0f, 1.2f);
            }
            else
            {
                g.setColour (juce::Colours::black.withAlpha (0.35f));
                g.drawRoundedRectangle (r.reduced (0.5f), 3.0f, 0.8f);
            }

            // Phrase text (plus compact voice tag when overridden)
            const auto textArea = r.reduced (5.0f, 0.0f);
            if (textArea.getWidth() > 12.0f)
            {
                juce::String label = n.text.isNotEmpty() ? n.text : juce::String ("...");
                if (n.voiceId.isNotEmpty() && textArea.getWidth() > 70.0f)
                    label << " [" << shortVoiceName (n.voiceId) << "]";

                g.setColour (selected ? juce::Colour (0xff04231f) : juce::Colours::white.withAlpha (0.95f));
                g.setFont (HardwareLookAndFeel::makeLcdFont (juce::jlimit (11.5f, 15.0f, rowHeight - 3.5f)));
                g.drawText (label, textArea, juce::Justification::centredLeft, true);
            }

            // Pending render indicator dot
            if (n.text.trim().isNotEmpty() && ! ready && w > 18.0f)
            {
                g.setColour (juce::Colour (0xffffc857));
                g.fillEllipse (r.getRight() - 8.0f, r.getCentreY() - 2.5f, 5.0f, 5.0f);
            }
        }

        // Marquee selection rectangle
        if (dragMode == DragMode::marquee && ! marqueeRect.isEmpty())
        {
            g.setColour (kNoteSelected.withAlpha (0.14f));
            g.fillRect (marqueeRect);
            g.setColour (kNoteSelected.withAlpha (0.8f));
            g.drawRect (marqueeRect, 1.0f);
        }

        // Visual drop-zone highlight when dragging a MIDI clip over the piano roll
        if (isMidiDragOver)
        {
            const juce::Rectangle<float> dropArea (keyWidth + 6.0f, gridTop + 6.0f,
                                                   gridRight - keyWidth - 12.0f, gridBottom - gridTop - 12.0f);
            g.setColour (kNoteSelected.withAlpha (0.12f));
            g.fillRoundedRectangle (dropArea, 8.0f);
            g.setColour (kNoteSelected.withAlpha (0.9f));
            g.drawRoundedRectangle (dropArea, 8.0f, 2.0f);
            g.setFont (HardwareLookAndFeel::makeLcdFont (20.0f, true));
            g.drawText ("Drop MIDI clip to import onto Piano Roll", dropArea,
                        juce::Justification::centred, false);
        }
    }

    // Ruler bar numbers
    {
        const double firstBar = std::floor (scrollBeat / (double) beatsPerBar) * (double) beatsPerBar;
        for (double beat = firstBar; ; beat += (double) beatsPerBar)
        {
            const float x = beatToX (beat);
            if (x > gridRight) break;
            if (x < keyWidth - 20.0f) continue;

            g.setColour (juce::Colour (0xff8291b0));
            g.setFont (HardwareLookAndFeel::makeLcdFont (12.5f));
            g.drawText (juce::String ((int) std::lround (beat / (double) beatsPerBar) + 1),
                        juce::Rectangle<float> (x + 4.0f, 2.0f, 40.0f, rulerHeight - 4.0f),
                        juce::Justification::centredLeft, false);
        }
    }

    // Velocity lane at bottom
    {
        g.setColour (kVelBg);
        g.fillRect (0.0f, gridBottom, width, velocityHeight);
        g.setColour (kGridBar);
        g.fillRect (0.0f, gridBottom, width, 1.0f);

        g.setColour (juce::Colour (0xff6d7b99));
        g.setFont (HardwareLookAndFeel::makeLcdFont (11.5f));
        g.drawText ("VEL", juce::Rectangle<float> (4.0f, gridBottom + 4.0f, keyWidth - 8.0f, 16.0f),
                    juce::Justification::centredLeft, false);

        const auto& notes = processor.part.getNotes();
        const auto globalVoiceId = processor.getVoiceId();
        const float laneH = velocityHeight - 8.0f;

        for (const auto& n : notes)
        {
            const float x = beatToX (n.startBeat);
            if (x < keyWidth || x > gridRight)
                continue;

            const bool sel = selectedIds.count (n.id) > 0;
            const bool hasCustomVoice = n.voiceId.isNotEmpty() && n.voiceId != globalVoiceId;
            const float barH = juce::jlimit (2.0f, laneH, n.velocity * laneH);
            const float by = gridBottom + velocityHeight - 3.0f - barH;
            const auto baseBarCol = hasCustomVoice ? voiceOverrideColour (n.voiceId) : juce::Colour (0xff2ad6c6);
            const auto col = sel ? (hasCustomVoice ? baseBarCol.brighter (0.45f) : kNoteSelected) : baseBarCol;

            g.setColour (col.withAlpha (0.22f));
            g.fillRoundedRectangle (x - 1.5f, by - 1.5f, 10.0f, barH + 3.0f, 3.0f);
            g.setColour (col);
            g.fillRoundedRectangle (x, by, 7.0f, barH, 2.0f);
        }
    }

    // Playhead (magenta line with top inverted triangle marker matching hardware CRT concept)
    {
        const float x = beatToX (processor.getPlayheadBeat());
        if (x >= keyWidth && x <= gridRight)
        {
            const auto col = processor.isHostPlaying() ? kPlayhead : kPlayhead.withAlpha (0.65f);
            g.setColour (col.withAlpha (0.25f));
            g.fillRect (x - 2.5f, rulerHeight, 5.0f, height - rulerHeight);
            g.setColour (col);
            g.fillRect (x - 0.9f, 0.0f, 1.8f, height);

            juce::Path tri;
            tri.addTriangle (x - 5.5f, 1.0f, x + 5.5f, 1.0f, x, 9.5f);
            g.fillPath (tri);
        }
    }

    // Borders
    g.setColour (juce::Colour (0xff232b38));
    g.fillRect (keyWidth - 1.0f, gridTop, 1.0f, height - gridTop);
    g.fillRect (0.0f, rulerHeight - 1.0f, width, 1.0f);
}

void PianoRoll::paintOverChildren (juce::Graphics& g)
{
    const auto w = (float) getWidth();
    const auto h = (float) getHeight();

    // Authentic CRT glass glare & corner hairline cracks extracted from the clean chassis
    if (screenGlassImage.isValid())
    {
        g.setOpacity (0.88f);
        g.setImageResamplingQuality (juce::Graphics::highResamplingQuality);
        g.drawImage (screenGlassImage, getLocalBounds().toFloat(), juce::RectanglePlacement::stretchToFit);
        g.setOpacity (1.0f);
    }

    // Recessed inner CRT shadow bezel around top & bottom edges
    juce::ColourGradient topShadow (juce::Colours::black.withAlpha (0.45f), 0.0f, 0.0f,
                                    juce::Colours::transparentBlack, 0.0f, 11.0f, false);
    g.setGradientFill (topShadow);
    g.fillRect (0.0f, 0.0f, w, 11.0f);

    juce::ColourGradient botShadow (juce::Colours::black.withAlpha (0.40f), 0.0f, h,
                                    juce::Colours::transparentBlack, 0.0f, h - 9.0f, false);
    g.setGradientFill (botShadow);
    g.fillRect (0.0f, h - 9.0f, w, 9.0f);

    g.setColour (juce::Colours::black.withAlpha (0.65f));
    g.drawRect (getLocalBounds().toFloat().reduced (0.5f), 1.2f);
}

void PianoRoll::resized()
{
    if (textEditor.isVisible())
        closeTextEditor (true);
}

void PianoRoll::selectSingleNote (juce::int64 id)
{
    selectedIds.clear();
    if (id != 0)
        selectedIds.insert (id);
    repaint();
}

void PianoRoll::selectAll()
{
    selectedIds.clear();
    for (const auto& n : processor.part.getNotes())
        selectedIds.insert (n.id);
    repaint();
}

void PianoRoll::mouseMove (const juce::MouseEvent& e)
{
    const auto pos = e.position;

    if (pos.y >= gridBottomY() && pos.x >= keyWidth)
    {
        setMouseCursor (juce::MouseCursor::UpDownResizeCursor);
        return;
    }

    if (auto* note = findNoteAt (pos))
    {
        const float x = beatToX (note->startBeat);
        const float w = juce::jmax (8.0f, (float) (note->lengthBeats * pixelsPerBeat));
        const bool onLeft = (pos.x - x) <= 7.0f && w > 18.0f;
        const bool onRight = (x + w - pos.x) <= 7.0f;

        if (onLeft || onRight)
        {
            setMouseCursor (juce::MouseCursor::LeftRightResizeCursor);
            return;
        }
        setMouseCursor (e.mods.isAltDown() ? juce::MouseCursor::CopyingCursor : juce::MouseCursor::DraggingHandCursor);
        return;
    }

    setMouseCursor (juce::MouseCursor::NormalCursor);
}

void PianoRoll::mouseDown (const juce::MouseEvent& e)
{
    grabKeyboardFocus();
    if (textEditor.isVisible())
        closeTextEditor (true);

    const auto pos = e.position;
    if (dragMode == DragMode::pan)
        setMouseCursor (juce::MouseCursor::NormalCursor);

    dragMode = DragMode::none;
    dragPrimaryId = 0;
    dragInitials.clear();
    altCopyPerformed = false;

    // 0. Middle mouse button drag -> pan horizontally & vertically across the piano roll
    if (e.mods.isMiddleButtonDown())
    {
        dragMode = DragMode::pan;
        dragStartPoint = pos;
        panStartScrollBeat = scrollBeat;
        panStartTopNote = topNote;
        setMouseCursor (juce::MouseCursor::DraggingHandCursor);
        return;
    }

    if (pos.y < rulerHeight)
        return;

    // 1. Velocity lane drag
    if (pos.y >= gridBottomY() && pos.x >= keyWidth)
    {
        if (auto* note = findVelocityNoteAt (pos))
        {
            if (selectedIds.count (note->id) == 0)
                selectSingleNote (note->id);

            dragMode = DragMode::velocity;
            dragPrimaryId = note->id;
            processor.part.beginTransaction();

            const float rel = 1.0f - (pos.y - (gridBottomY() + 5.0f)) / (velocityHeight - 8.0f);
            processor.part.setVelocity (note->id, juce::jlimit (0.08f, 1.0f, rel));
            repaint();
        }
        return;
    }

    if (pos.x < keyWidth)
        return;

    // 3. Click on an existing note
    if (auto* note = findNoteAt (pos))
    {
        if (e.mods.isRightButtonDown())
        {
            if (selectedIds.count (note->id) == 0)
                selectSingleNote (note->id);
            showNoteContextMenu (note->id);
            return;
        }

        if (e.mods.isShiftDown())
        {
            if (selectedIds.count (note->id) > 0)
                selectedIds.erase (note->id);
            else
                selectedIds.insert (note->id);
            repaint();
            return;
        }

        if (selectedIds.count (note->id) == 0)
            selectSingleNote (note->id);

        const float x = beatToX (note->startBeat);
        const float w = juce::jmax (8.0f, (float) (note->lengthBeats * pixelsPerBeat));
        const bool onLeft = (pos.x - x) <= 7.0f && w > 18.0f && ! e.mods.isAltDown();
        const bool onRight = (x + w - pos.x) <= 7.0f && ! e.mods.isAltDown();

        dragPrimaryId = note->id;
        dragStartPoint = pos;
        dragLastAuditionMidi = note->midiNote;

        if (onLeft)
            dragMode = DragMode::resizeLeft;
        else if (onRight)
            dragMode = DragMode::resizeRight;
        else
            dragMode = DragMode::move;

        // Snapshot initial state of all selected notes before drag.
        for (const auto& n : processor.part.getNotes())
        {
            if (selectedIds.count (n.id) > 0)
                dragInitials.push_back ({ n.id, n.startBeat, n.lengthBeats, n.midiNote });
        }

        processor.part.beginTransaction();
        processor.requestAudition (note->id);
        return;
    }

    // 4. Click on empty space: either single-click (create note) or drag (marquee select).
    if (e.mods.isRightButtonDown())
        return;

    dragMode = DragMode::emptyClickCandidate;
    dragStartPoint = pos;
    marqueeAdditive = e.mods.isShiftDown();
    marqueeRect = {};
}

void PianoRoll::mouseDrag (const juce::MouseEvent& e)
{
    const auto pos = e.position;

    if (dragMode == DragMode::pan)
    {
        const double deltaBeats = (pos.x - dragStartPoint.x) / pixelsPerBeat;
        const int deltaRows = juce::roundToInt ((pos.y - dragStartPoint.y) / rowHeight);
        scrollBeat = juce::jmax (0.0, panStartScrollBeat - deltaBeats);
        topNote = juce::jlimit (36, 108, panStartTopNote + deltaRows);
        repaint();
        return;
    }

    if (dragMode == DragMode::velocity && dragPrimaryId != 0)
    {
        const float rel = 1.0f - (pos.y - (gridBottomY() + 5.0f)) / (velocityHeight - 8.0f);
        processor.part.setVelocity (dragPrimaryId, juce::jlimit (0.08f, 1.0f, rel));
        repaint();
        return;
    }

    if (dragMode == DragMode::emptyClickCandidate)
    {
        if (pos.getDistanceFrom (dragStartPoint) > 5.0f)
            dragMode = DragMode::marquee;
        else
            return;
    }

    if (dragMode == DragMode::marquee)
    {
        marqueeRect = juce::Rectangle<float>::leftTopRightBottom (
            juce::jmin (dragStartPoint.x, pos.x),
            juce::jmin (dragStartPoint.y, pos.y),
            juce::jmax (dragStartPoint.x, pos.x),
            juce::jmax (dragStartPoint.y, pos.y));

        if (! marqueeAdditive)
            selectedIds.clear();

        for (const auto& n : processor.part.getNotes())
        {
            const float x = beatToX (n.startBeat);
            const float w = juce::jmax (8.0f, (float) (n.lengthBeats * pixelsPerBeat));
            const float y = noteToY (n.midiNote);
            const juce::Rectangle<float> r (x, y + 1.0f, w, rowHeight - 2.0f);
            if (r.intersects (marqueeRect))
                selectedIds.insert (n.id);
        }
        repaint();
        return;
    }

    if (dragMode == DragMode::none || dragInitials.empty())
        return;

    const bool bypassSnap = e.mods.isShiftDown();

    if (dragMode == DragMode::move)
    {
        // Alt + drag duplicates the selection once movement begins, then drags the copies!
        if (e.mods.isAltDown() && ! altCopyPerformed && pos.getDistanceFrom (dragStartPoint) > 3.0f)
        {
            altCopyPerformed = true;
            const auto newIds = processor.part.duplicateNotes (selectedIds, 0.0, 0);
            selectedIds.clear();
            dragInitials.clear();
            for (const auto nid : newIds)
            {
                selectedIds.insert (nid);
                if (auto* copy = processor.part.getSnapshot()->find (nid))
                    dragInitials.push_back ({ copy->id, copy->startBeat, copy->lengthBeats, copy->midiNote });
            }
            if (! newIds.empty())
                dragPrimaryId = newIds.front();
        }

        const double rawDeltaBeats = (pos.x - dragStartPoint.x) / pixelsPerBeat;
        const int deltaNotes = juce::roundToInt (-(pos.y - dragStartPoint.y) / rowHeight);

        // Snap relative to primary note so multi-note timing stays locked.
        double primaryStart = dragInitials.front().startBeat;
        int primaryOrigMidi = dragInitials.front().midiNote;
        for (const auto& init : dragInitials)
        {
            if (init.id == dragPrimaryId)
            {
                primaryStart = init.startBeat;
                primaryOrigMidi = init.midiNote;
            }
        }

        const double snappedPrimary = snap (primaryStart + rawDeltaBeats, bypassSnap);
        const double appliedDelta = snappedPrimary - primaryStart;
        const int newPrimaryMidi = juce::jlimit (24, 108, primaryOrigMidi + deltaNotes);

        std::vector<PartModel::NoteMoveTarget> targets;
        targets.reserve (dragInitials.size());
        for (const auto& init : dragInitials)
            targets.push_back ({ init.id, juce::jmax (0.0, init.startBeat + appliedDelta),
                                 juce::jlimit (24, 108, init.midiNote + deltaNotes) });

        processor.part.setPositions (targets);

        // Live pitch audition WHILE holding & dragging across notes!
        if (newPrimaryMidi != dragLastAuditionMidi)
        {
            dragLastAuditionMidi = newPrimaryMidi;
            processor.requestAudition (dragPrimaryId);
        }

        repaint();
    }
    else if (dragMode == DragMode::resizeRight)
    {
        const InitialNotePos* primary = &dragInitials.front();
        for (const auto& init : dragInitials)
            if (init.id == dragPrimaryId)
                primary = &init;

        const double minLen = (snapBeats > 0.05 && ! bypassSnap) ? snapBeats : 0.125;
        const double origPrimaryEnd = primary->startBeat + primary->lengthBeats;
        const double snappedPrimaryEnd = snap (xToBeat (pos.x), bypassSnap);
        const double deltaLen = snappedPrimaryEnd - origPrimaryEnd;

        std::vector<PartModel::NoteSpanTarget> targets;
        targets.reserve (dragInitials.size());
        for (const auto& init : dragInitials)
            targets.push_back ({ init.id, init.startBeat, juce::jmax (minLen, init.lengthBeats + deltaLen) });

        processor.part.setSpans (targets);
        repaint();
    }
    else if (dragMode == DragMode::resizeLeft)
    {
        const InitialNotePos* primary = &dragInitials.front();
        for (const auto& init : dragInitials)
            if (init.id == dragPrimaryId)
                primary = &init;

        const double minLen = (snapBeats > 0.05 && ! bypassSnap) ? snapBeats : 0.125;
        const double snappedPrimaryStart = snap (xToBeat (pos.x), bypassSnap);
        const double deltaStart = snappedPrimaryStart - primary->startBeat;

        std::vector<PartModel::NoteSpanTarget> targets;
        targets.reserve (dragInitials.size());
        for (const auto& init : dragInitials)
        {
            const double origEnd = init.startBeat + init.lengthBeats;
            const double newStart = juce::jlimit (0.0, origEnd - minLen, init.startBeat + deltaStart);
            targets.push_back ({ init.id, newStart, origEnd - newStart });
        }

        processor.part.setSpans (targets);
        repaint();
    }
}

void PianoRoll::mouseUp (const juce::MouseEvent& e)
{
    if (dragMode == DragMode::emptyClickCandidate)
    {
        // Single click on empty grid -> create a new note and open text editor.
        const double beat = snap (xToBeat (dragStartPoint.x), e.mods.isShiftDown());
        const int midi = juce::jlimit (24, 108, yToNote (dragStartPoint.y));
        const double defaultLen = juce::jmax (0.5, snapBeats > 0.0 ? snapBeats * 2.0 : 1.0);

        const auto newId = processor.part.addNote (beat, defaultLen, midi, "");
        selectSingleNote (newId);
        openTextEditor (newId);
    }
    else if (dragMode == DragMode::move || dragMode == DragMode::resizeLeft
             || dragMode == DragMode::resizeRight || dragMode == DragMode::velocity)
    {
        processor.part.endTransaction();
        if (dragPrimaryId != 0 && (dragMode == DragMode::resizeLeft || dragMode == DragMode::resizeRight))
            processor.requestAudition (dragPrimaryId);
        processor.renderer.setPriorityNote (0);
    }

    if (dragMode == DragMode::pan)
        setMouseCursor (juce::MouseCursor::NormalCursor);

    dragMode = DragMode::none;
    dragPrimaryId = 0;
    dragLastAuditionMidi = -1;
    dragInitials.clear();
    marqueeRect = {};
    altCopyPerformed = false;
    repaint();
}

void PianoRoll::mouseDoubleClick (const juce::MouseEvent& e)
{
    if (e.position.x < keyWidth || e.position.y < rulerHeight || e.position.y >= gridBottomY())
        return;

    if (auto* note = findNoteAt (e.position))
    {
        selectSingleNote (note->id);
        openTextEditor (note->id);
    }
}

void PianoRoll::mouseWheelMove (const juce::MouseEvent& e, const juce::MouseWheelDetails& wheel)
{
    if (e.mods.isAltDown())
    {
        const float delta = wheel.isSmooth ? (wheel.deltaY * 18.0f) : (wheel.deltaY > 0.0f ? 1.5f : -1.5f);
        rowHeight = juce::jlimit (12.0f, 36.0f, rowHeight + delta);
    }
    else if (e.mods.isCtrlDown() || e.mods.isCommandDown())
    {
        const double anchorBeat = xToBeat (e.position.x);
        const double factor = wheel.isSmooth
            ? std::pow (2.0, (double) wheel.deltaY * 1.4)
            : (wheel.deltaY > 0.0f ? 1.14 : 1.0 / 1.14);
        pixelsPerBeat = juce::jlimit (18.0, 360.0, pixelsPerBeat * factor);
        scrollBeat = juce::jmax (0.0, anchorBeat - (e.position.x - keyWidth) / pixelsPerBeat);
    }
    else if (wheel.isSmooth)
    {
        // macOS / precision trackpad: smooth simultaneous 2D scrolling with fractional vertical accumulator
        // so small per-frame trackpad deltaY events never round down to 0!
        if (std::abs (wheel.deltaX) > 1.0e-5f)
            scrollBeat = juce::jmax (0.0, scrollBeat - (double) wheel.deltaX * 12.0);

        if (std::abs (wheel.deltaY) > 1.0e-5f)
        {
            wheelScrollAccumY += wheel.deltaY * 22.0f;
            const int step = (int) std::trunc (wheelScrollAccumY);
            if (step != 0)
            {
                wheelScrollAccumY -= (float) step;
                topNote = juce::jlimit (36, 108, topNote + step);
            }
        }
    }
    else if (e.mods.isShiftDown() || (std::abs (wheel.deltaX) > std::abs (wheel.deltaY)))
    {
        scrollBeat = juce::jmax (0.0, scrollBeat - (double) (wheel.deltaX != 0.0f ? wheel.deltaX : wheel.deltaY) * 6.0);
    }
    else if (std::abs (wheel.deltaY) > 1.0e-5f)
    {
        const int rowsStep = wheel.deltaY > 0.0f ? juce::jmax (1, juce::roundToInt (wheel.deltaY * 3.0f))
                                               : juce::jmin (-1, juce::roundToInt (wheel.deltaY * 3.0f));
        topNote = juce::jlimit (36, 108, topNote + rowsStep);
    }

    repaint();
}

void PianoRoll::mouseMagnify (const juce::MouseEvent& e, float scaleFactor)
{
    if (scaleFactor <= 0.0f || ! std::isfinite (scaleFactor))
        return;

    if (e.mods.isAltDown())
    {
        rowHeight = juce::jlimit (12.0f, 36.0f, rowHeight * scaleFactor);
    }
    else
    {
        const double anchorBeat = xToBeat (e.position.x);
        pixelsPerBeat = juce::jlimit (18.0, 360.0, pixelsPerBeat * (double) scaleFactor);
        scrollBeat = juce::jmax (0.0, anchorBeat - (e.position.x - keyWidth) / pixelsPerBeat);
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

    if (key.getModifiers().isCommandDown())
    {
        const int code = key.getKeyCode();
        if (code == 'Z' || code == 'z')
        {
            if (key.getModifiers().isShiftDown())
                processor.part.redo();
            else
                processor.part.undo();
            repaint();
            return true;
        }
        if (code == 'A' || code == 'a')
        {
            selectAll();
            return true;
        }
        if (code == 'D' || code == 'd')
        {
            duplicateSelected();
            return true;
        }
    }

    if (key.getKeyCode() == juce::KeyPress::upKey)
    {
        transposeSelected (key.getModifiers().isShiftDown() ? 12 : 1);
        return true;
    }

    if (key.getKeyCode() == juce::KeyPress::downKey)
    {
        transposeSelected (key.getModifiers().isShiftDown() ? -12 : -1);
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

bool PianoRoll::isInterestedInFileDrag (const juce::StringArray& files)
{
    for (const auto& f : files)
        if (DeeemteeProcessor::isMidiFile (juce::File (f)))
            return true;
    return false;
}

void PianoRoll::fileDragEnter (const juce::StringArray&, int, int)
{
    isMidiDragOver = true;
    repaint();
}

void PianoRoll::fileDragExit (const juce::StringArray&)
{
    isMidiDragOver = false;
    repaint();
}

void PianoRoll::filesDropped (const juce::StringArray& files, int, int)
{
    isMidiDragOver = false;
    for (const auto& f : files)
    {
        const juce::File file (f);
        if (DeeemteeProcessor::isMidiFile (file))
        {
            juce::String err;
            if (processor.importMidiFile (file, err))
            {
                selectedIds.clear();
                frameNotesInView();
            }
            repaint();
            break;
        }
    }
}

void PianoRoll::frameNotesInView()
{
    const auto& notes = processor.part.getNotes();
    if (notes.empty())
        return;

    double minBeat = notes.front().startBeat;
    int minMidi = notes.front().midiNote;
    int maxMidi = notes.front().midiNote;

    for (const auto& n : notes)
    {
        minBeat = juce::jmin (minBeat, n.startBeat);
        minMidi = juce::jmin (minMidi, n.midiNote);
        maxMidi = juce::jmax (maxMidi, n.midiNote);
    }

    scrollBeat = juce::jmax (0.0, std::floor (minBeat / (double) beatsPerBar) * (double) beatsPerBar);
    const int visibleRows = juce::jmax (8, (int) ((gridBottomY() - rulerHeight) / rowHeight));
    const int midMidi = (minMidi + maxMidi) / 2;
    topNote = juce::jlimit (36, 108, midMidi + visibleRows / 2);
    repaint();
}

void PianoRoll::deleteSelected()
{
    if (selectedIds.empty())
        return;

    processor.part.beginTransaction();
    processor.part.removeNotes (selectedIds);
    processor.part.endTransaction();
    selectedIds.clear();
    repaint();
}

void PianoRoll::transposeSelected (int semitones)
{
    if (selectedIds.empty() || semitones == 0)
        return;

    std::vector<PartModel::NoteMoveTarget> targets;
    targets.reserve (selectedIds.size());
    juce::int64 auditionId = 0;

    for (const auto& n : processor.part.getNotes())
    {
        if (selectedIds.count (n.id) > 0)
        {
            const int nextMidi = juce::jlimit (24, 108, n.midiNote + semitones);
            targets.push_back ({ n.id, n.startBeat, nextMidi });
            if (auditionId == 0)
                auditionId = n.id;
        }
    }

    if (targets.empty())
        return;

    processor.part.beginTransaction();
    processor.part.setPositions (targets);
    processor.part.endTransaction();

    if (auditionId != 0)
        processor.requestAudition (auditionId);

    repaint();
}

void PianoRoll::duplicateSelected()
{
    if (selectedIds.empty())
        return;

    double minStart = 1.0e9, maxEnd = 0.0;
    for (const auto& n : processor.part.getNotes())
    {
        if (selectedIds.count (n.id) > 0)
        {
            minStart = juce::jmin (minStart, n.startBeat);
            maxEnd = juce::jmax (maxEnd, n.endBeat());
        }
    }

    const double span = juce::jmax (0.25, maxEnd - minStart);
    processor.part.beginTransaction();
    const auto created = processor.part.duplicateNotes (selectedIds, span, 0);
    processor.part.endTransaction();

    selectedIds.clear();
    for (auto id : created)
        selectedIds.insert (id);
    repaint();
}

void PianoRoll::showNoteContextMenu (juce::int64 noteId)
{
    juce::PopupMenu menu;
    menu.addItem (1, "Edit phrase");
    menu.addItem (2, "Duplicate");

    juce::PopupMenu voiceMenu;
    const auto voices = processor.getVoices();
    const auto* note = processor.part.getSnapshot()->find (noteId);
    const auto curOverride = note != nullptr ? note->voiceId : juce::String();

    voiceMenu.addItem (100, "Track default", true, curOverride.isEmpty());
    voiceMenu.addSeparator();
    for (int i = 0; i < (int) voices.size(); ++i)
        voiceMenu.addItem (101 + i, voices[(size_t) i].name, true, curOverride == voices[(size_t) i].id);

    menu.addSubMenu ("Voice for selected", voiceMenu);
    menu.addSeparator();
    menu.addItem (3, "Delete");

    juce::Component::SafePointer<PianoRoll> safeThis (this);
    menu.showMenuAsync (juce::PopupMenu::Options(), [safeThis, noteId, voices] (int result)
    {
        if (safeThis == nullptr || result == 0)
            return;

        if (result == 1)
        {
            safeThis->openTextEditor (noteId);
        }
        else if (result == 2)
        {
            safeThis->duplicateSelected();
        }
        else if (result == 3)
        {
            safeThis->deleteSelected();
        }
        else if (result == 100)
        {
            safeThis->processor.part.beginTransaction();
            for (auto id : safeThis->selectedIds)
                safeThis->processor.part.setNoteVoice (id, {});
            safeThis->processor.part.endTransaction();
            safeThis->repaint();
        }
        else if (result >= 101 && result < 101 + (int) voices.size())
        {
            const auto& chosen = voices[(size_t) (result - 101)].id;
            safeThis->processor.part.beginTransaction();
            for (auto id : safeThis->selectedIds)
                safeThis->processor.part.setNoteVoice (id, chosen);
            safeThis->processor.part.endTransaction();
            safeThis->repaint();
        }
    });
}

void PianoRoll::openTextEditor (juce::int64 noteId)
{
    const auto* note = processor.part.getSnapshot()->find (noteId);
    if (note == nullptr)
        return;

    editingNoteId = noteId;

    const float x = juce::jmax (keyWidth + 2.0f, beatToX (note->startBeat));
    const float w = juce::jmax (110.0f, (float) (note->lengthBeats * pixelsPerBeat));
    const float y = noteToY (note->midiNote);

    textEditor.setBounds (juce::Rectangle<float> (
        x, y - 4.0f, juce::jmin (w, (float) getWidth() - x - 4.0f), rowHeight + 8.0f).toNearestInt());
    textEditor.setText (note->text, false);
    textEditor.setVisible (true);
    textEditor.grabKeyboardFocus();
    textEditor.selectAll();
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
        const auto* note = processor.part.getSnapshot()->find (id);
        const bool hadText = note != nullptr && note->text.trim().isNotEmpty();

        if (text.isEmpty() && ! hadText)
        {
            processor.part.beginTransaction();
            processor.part.removeNote (id);
            processor.part.endTransaction();
            selectedIds.erase (id);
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
