#include "MidiTextEditor.h"
#include "HardwareLookAndFeel.h"

namespace dmt
{

class MidiTextEditor::CrtTextEditor final : public juce::TextEditor
{
public:
    explicit CrtTextEditor (bool& blinkFlag)
        : blinkOn (blinkFlag)
    {
        setMultiLine (true, /*shouldWordWrap=*/ false);
        setReturnKeyStartsNewLine (true);
        setScrollbarsShown (true);
        setCaretVisible (false); // We draw our own glowing CRT underscore '_'
        setPopupMenuEnabled (true);
        setTabKeyUsedAsCharacter (false);
        setIndents (6, 4);
        setLineSpacing (1.35f);

        setFont (HardwareLookAndFeel::makeLcdFont (17.0f, false));
        setColour (juce::TextEditor::backgroundColourId, juce::Colours::transparentBlack);
        setColour (juce::TextEditor::outlineColourId, juce::Colours::transparentBlack);
        setColour (juce::TextEditor::focusedOutlineColourId, juce::Colours::transparentBlack);
        setColour (juce::TextEditor::textColourId, juce::Colour (0xffd8f7ec));
        setColour (juce::TextEditor::highlightColourId, juce::Colour (0x553de0cc));
        setColour (juce::TextEditor::highlightedTextColourId, juce::Colour (0xffffffff));
    }

    void paintOverChildren (juce::Graphics& g) override
    {
        juce::TextEditor::paintOverChildren (g);

        // Subtle CRT prompt when empty
        if (isEmpty())
        {
            g.setFont (HardwareLookAndFeel::makeLcdFont (14.5f, false));
            g.setColour (juce::Colour (0xff4d7b7a).withAlpha (0.72f));
            g.drawText ("TYPE ONE PHRASE PER LINE, THEN PLAY MIDI KEYBOARD OR DAW TRACK...",
                        getLocalBounds().reduced (22, 6).withHeight (26),
                        juce::Justification::centredLeft, false);
        }

        // Blinking phosphor underscore cursor '_'
        if (blinkOn)
        {
            const bool focused = hasKeyboardFocus (true);
            auto cr = getCaretRectangleForCharIndex (getCaretPosition()).toFloat();
            const float x = cr.getX() + 1.0f;
            const float y = cr.getBottom() - 3.5f;
            const float w = 10.5f;
            const float h = 2.6f;

            if (focused)
            {
                g.setColour (juce::Colour (0xff49f0df).withAlpha (0.32f));
                g.fillRoundedRectangle (x - 2.0f, y - 2.0f, w + 4.0f, h + 4.0f, 2.0f);
                g.setColour (juce::Colour (0xff7effec));
                g.fillRect (x, y, w, h);
            }
            else
            {
                g.setColour (juce::Colour (0xff49f0df).withAlpha (0.38f));
                g.fillRect (x, y, w, h);
            }
        }
    }

private:
    bool& blinkOn;
};

MidiTextEditor::MidiTextEditor (DeeemteeProcessor& processorToUse)
    : processor (processorToUse)
{
    editor = std::make_unique<CrtTextEditor> (cursorBlinkOn);
    editor->addListener (this);
    addAndMakeVisible (*editor);

    syncFromProcessor();
    startTimerHz (24);
}

MidiTextEditor::~MidiTextEditor()
{
    stopTimer();
    if (editor != nullptr)
        editor->removeListener (this);
}

void MidiTextEditor::syncFromProcessor()
{
    const auto text = processor.getMidiScriptText();
    if (editor != nullptr && editor->getText() != text)
    {
        suppressTextCallback = true;
        editor->setText (text, false);
        suppressTextCallback = false;
        rebuildLineStarts();
        repaint();
    }
    else
    {
        rebuildLineStarts();
    }
}

void MidiTextEditor::focusEditor()
{
    if (editor != nullptr && isShowing())
    {
        cursorBlinkOn = true;
        blinkTick = 0;
        editor->grabKeyboardFocus();
        editor->repaint();
    }
}

bool MidiTextEditor::isEditorFocused() const noexcept
{
    return editor != nullptr && editor->hasKeyboardFocus (true);
}

void MidiTextEditor::rebuildLineStarts()
{
    lineStartChars.clear();
    lineHasText.clear();

    const auto text = editor != nullptr ? editor->getText() : juce::String();
    lineStartChars.push_back (0);

    int lineBegin = 0;
    const int len = text.length();
    for (int i = 0; i < len; ++i)
    {
        if (text[i] == '\n')
        {
            lineHasText.push_back (text.substring (lineBegin, i).trim().isNotEmpty());
            lineBegin = i + 1;
            lineStartChars.push_back (lineBegin);
        }
    }
    lineHasText.push_back (text.substring (lineBegin).trim().isNotEmpty());
}

void MidiTextEditor::textEditorTextChanged (juce::TextEditor&)
{
    if (suppressTextCallback)
        return;

    cursorBlinkOn = true;
    blinkTick = 0;
    rebuildLineStarts();
    processor.setMidiScriptText (editor->getText());
    repaint();
}

void MidiTextEditor::timerCallback()
{
    // Toggle underscore blink roughly every ~450 ms (every 11 ticks at 24 Hz)
    if (++blinkTick >= 11)
    {
        blinkTick = 0;
        cursorBlinkOn = ! cursorBlinkOn;
        if (editor != nullptr)
            editor->repaint();
    }

    const int nextLine = processor.getMidiScriptNextEditorLine();
    const int activeLine = processor.getMidiScriptActiveEditorLine();
    const auto* plan = processor.renderer.getPlan();
    const juce::uint64 gen = plan != nullptr ? plan->generation : 0;

    if (nextLine != lastNextLine || activeLine != lastActiveLine || gen != lastPlanGen)
    {
        lastNextLine = nextLine;
        lastActiveLine = activeLine;
        lastPlanGen = gen;
        repaint();
    }
}

void MidiTextEditor::resized()
{
    auto area = getLocalBounds();
    area.removeFromTop (kHeaderHeight);
    area.removeFromLeft (kGutterWidth);
    if (editor != nullptr)
        editor->setBounds (area.reduced (4, 4));
}

void MidiTextEditor::mouseDown (const juce::MouseEvent& e)
{
    const auto pos = e.getPosition();

    // Clicking the header "RESET" badge jumps cursor back to line 1
    if (pos.y < kHeaderHeight && pos.x >= getWidth() - 96)
    {
        processor.resetMidiScriptCursor();
        repaint();
        focusEditor();
        return;
    }

    // Clicking a line number in the left gutter selects that line as NEXT
    if (pos.x < kGutterWidth && pos.y >= kHeaderHeight && editor != nullptr)
    {
        const int editorTop = editor->getY();
        for (int i = 0; i < (int) lineStartChars.size(); ++i)
        {
            const auto cr = editor->getCaretRectangleForCharIndex (lineStartChars[(size_t) i]);
            const int y0 = editorTop + cr.getY() - 2;
            const int y1 = editorTop + cr.getBottom() + 4;
            if (pos.y >= y0 && pos.y <= y1)
            {
                processor.setMidiScriptCursorToEditorLine (i);
                repaint();
                focusEditor();
                return;
            }
        }
    }

    focusEditor();
}

void MidiTextEditor::paint (juce::Graphics& g)
{
    const auto bounds = getLocalBounds().toFloat();

    // Deep recessed phosphor CRT background
    juce::ColourGradient bgGrad (juce::Colour (0xff0c131a), bounds.getX(), bounds.getY(),
                                 juce::Colour (0xff070c11), bounds.getX(), bounds.getBottom(), false);
    g.setGradientFill (bgGrad);
    g.fillRect (bounds);

    // Subtle CRT horizontal scanlines
    g.setColour (juce::Colours::black.withAlpha (0.14f));
    for (int y = kHeaderHeight; y < getHeight(); y += 3)
        g.fillRect (0, y, getWidth(), 1);

    // Top CRT terminal status bar
    auto header = getLocalBounds().removeFromTop (kHeaderHeight).toFloat();
    g.setColour (juce::Colour (0xff101c24));
    g.fillRect (header);
    g.setColour (juce::Colour (0xff23454a));
    g.fillRect (header.getX(), header.getBottom() - 1.0f, header.getWidth(), 1.0f);

    g.setFont (HardwareLookAndFeel::makeLcdFont (12.0f, true));
    g.setColour (juce::Colour (0xff58e2d2));
    g.drawText ("MIDI SCRIPT MODE  //  1 LINE = 1 NOTE OR CHORD",
                header.reduced (10.0f, 0.0f).withTrimmedRight (100.0f),
                juce::Justification::centredLeft, false);

    // Clickable RESET button badge on right of header
    auto resetBadge = header.removeFromRight (84.0f).reduced (6.0f, 4.0f);
    g.setColour (juce::Colour (0xff192c33));
    g.fillRoundedRectangle (resetBadge, 3.0f);
    g.setColour (juce::Colour (0xff3a6e74));
    g.drawRoundedRectangle (resetBadge, 3.0f, 1.0f);
    g.setColour (juce::Colour (0xffc9ece4));
    g.setFont (HardwareLookAndFeel::makeLcdFont (11.0f, true));
    g.drawText ("RESET 01", resetBadge, juce::Justification::centred, false);

    // Left line-number gutter
    auto gutter = juce::Rectangle<float> (0.0f, (float) kHeaderHeight,
                                          (float) kGutterWidth, bounds.getHeight() - (float) kHeaderHeight);
    g.setColour (juce::Colour (0xff091017));
    g.fillRect (gutter);
    g.setColour (juce::Colour (0xff1d383d));
    g.fillRect (gutter.getRight() - 1.0f, gutter.getY(), 1.0f, gutter.getHeight());

    if (editor == nullptr)
        return;

    const int nextLine = processor.getMidiScriptNextEditorLine();
    const int activeLine = processor.getMidiScriptActiveEditorLine();
    const auto* plan = processor.renderer.getPlan();

    const int editorTop = editor->getY();
    const int editorBottom = editor->getBottom();

    g.saveState();
    g.reduceClipRegion (0, kHeaderHeight, getWidth(), getHeight() - kHeaderHeight);

    const auto numFont = HardwareLookAndFeel::makeLcdFont (12.5f, false);
    const auto arrowFont = HardwareLookAndFeel::makeLcdFont (13.0f, true);

    for (int i = 0; i < (int) lineStartChars.size(); ++i)
    {
        const auto cr = editor->getCaretRectangleForCharIndex (lineStartChars[(size_t) i]);
        const int y0 = editorTop + cr.getY();
        const int rowH = juce::jmax (18, cr.getHeight());
        if (y0 + rowH < kHeaderHeight || y0 > editorBottom + 6)
            continue;

        const bool hasText = i < (int) lineHasText.size() && lineHasText[(size_t) i];
        const bool isActive = (i == activeLine && hasText);
        const bool isNext = (i == nextLine && hasText);

        // Highlight band across full CRT width for active / next line
        if (isActive)
        {
            g.setColour (juce::Colour (0x2e49f0df));
            g.fillRect (0, y0 - 1, getWidth(), rowH + 2);
            g.setColour (juce::Colour (0xff49f0df));
            g.fillRect (0, y0 - 1, 3, rowH + 2);
        }
        else if (isNext)
        {
            g.setColour (juce::Colour (0x1aff9b3d));
            g.fillRect (0, y0 - 1, getWidth(), rowH + 2);
            g.setColour (juce::Colour (0xffff9b3d));
            g.fillRect (0, y0 - 1, 3, rowH + 2);
        }

        // Line number (1-based, zero-padded)
        const auto numStr = juce::String (i + 1).paddedLeft ('0', 2);
        g.setFont (numFont);
        g.setColour (isActive ? juce::Colour (0xff7effec)
                              : (isNext ? juce::Colour (0xffffb866)
                                        : (hasText ? juce::Colour (0xff5c8a8c) : juce::Colour (0xff2e494b))));
        g.drawText (numStr, 18, y0, 24, rowH, juce::Justification::centredRight, false);

        // Next/Active chevron in left margin
        if (isActive || isNext)
        {
            g.setFont (arrowFont);
            g.setColour (isActive ? juce::Colour (0xff7effec) : juce::Colour (0xffff9b3d));
            g.drawText (">", 5, y0, 12, rowH, juce::Justification::centredLeft, false);
        }

        // Prerender readiness LED dot for non-empty lines
        if (hasText)
        {
            bool ready = false;
            if (plan != nullptr)
            {
                for (const auto& sl : plan->scriptLines)
                {
                    if (sl.lineIndex == i)
                    {
                        ready = (sl.clip != nullptr);
                        break;
                    }
                }
            }

            const float dotX = (float) kGutterWidth - 13.0f;
            const float dotY = (float) y0 + (float) rowH * 0.5f - 2.5f;
            g.setColour (ready ? juce::Colour (0xff42e8a7) : juce::Colour (0xffe89f38));
            g.fillEllipse (dotX, dotY, 5.0f, 5.0f);
        }
    }

    g.restoreState();
}

void MidiTextEditor::paintOverChildren (juce::Graphics& g)
{
    // Subtle recessed CRT inner top shadow
    juce::ColourGradient topSh (juce::Colours::black.withAlpha (0.35f), 0.0f, (float) kHeaderHeight,
                                juce::Colours::transparentBlack, 0.0f, (float) (kHeaderHeight + 10), false);
    g.setGradientFill (topSh);
    g.fillRect (0, kHeaderHeight, getWidth(), 10);
}

} // namespace dmt
