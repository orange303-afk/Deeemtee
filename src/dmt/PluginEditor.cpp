#include "PluginEditor.h"
#include "BinaryData.h"

namespace dmt
{

namespace
{
    const juce::Colour kKnobBlue   { 0xff3679ad };
    const juce::Colour kKnobSilver { 0xffc8c3b2 };
    const juce::Colour kKnobRed    { 0xffc9382e };
    const juce::Colour kMutedText  { 0xff9b9c92 };

    /** Clickable CRT-styled hyperlink label for the About overlay. */
    class CrtLinkButton final : public juce::Button
    {
    public:
        CrtLinkButton (const juce::String& labelText, const juce::String& targetUrl,
                       juce::Colour normalCol, juce::Colour hoverCol)
            : juce::Button (labelText), url (targetUrl), colourNormal (normalCol), colourHover (hoverCol)
        {
            setMouseCursor (juce::MouseCursor::PointingHandCursor);
            setWantsKeyboardFocus (false);
            onClick = [this] { juce::URL (url).launchInDefaultBrowser(); };
        }

        void paintButton (juce::Graphics& g, bool highlighted, bool down) override
        {
            auto r = getLocalBounds().toFloat();
            if (down)
                r = r.translated (0.0f, 0.7f);

            const auto col = highlighted ? colourHover : colourNormal;
            auto font = HardwareLookAndFeel::makeLcdFont (13.5f, false);
            g.setFont (font);
            g.setColour (col);
            g.drawText (getButtonText(), r, juce::Justification::centred, false);

            if (highlighted)
            {
                const float tw = juce::jmin (r.getWidth(), juce::GlyphArrangement::getStringWidth (font, getButtonText()));
                const float x0 = r.getCentreX() - tw * 0.5f;
                g.setColour (col.withAlpha (0.75f));
                g.fillRect (x0, r.getBottom() - 2.5f, tw, 1.0f);
            }
        }

    private:
        juce::String url;
        juce::Colour colourNormal, colourHover;
    };
}

class DeeemteeEditor::AboutOverlay final : public juce::Component
{
public:
    explicit AboutOverlay (std::function<void()> onDismissCallback)
        : onDismiss (std::move (onDismissCallback))
    {
        setWantsKeyboardFocus (true);

        const juce::Colour linkCyan      { 0xff6ee2d5 };
        const juce::Colour linkCyanHover { 0xffb8fff6 };
        const juce::Colour linkAmber     { 0xffffb75c };
        const juce::Colour linkAmbHover  { 0xffffdfa8 };

        addLink ("ilyaorange.gumroad.com",       "https://ilyaorange.gumroad.com",  linkCyan,  linkCyanHover);
        addLink ("ilyaorange.bandcamp.com",      "https://ilyaorange.bandcamp.com", linkCyan,  linkCyanHover);
        addLink ("naukograd.bandcamp.com",       "https://naukograd.bandcamp.com",  linkCyan,  linkCyanHover);
        addLink ("https://ko-fi.com/ilyaorange", "https://ko-fi.com/ilyaorange",    linkAmber, linkAmbHover);
        addLink ("https://boosty.to/ilyaorange", "https://boosty.to/ilyaorange",    linkAmber, linkAmbHover);

        closeButton.setWantsKeyboardFocus (false);
        closeButton.onClick = [this] { dismiss(); };
        addAndMakeVisible (closeButton);
    }

    void paint (juce::Graphics& g) override
    {
        // Dimmed backdrop covering full plugin window
        g.fillAll (juce::Colour (0xb8070a0e));

        const auto card = cardBounds.toFloat();

        // Deep drop shadow under hardware card
        g.setColour (juce::Colours::black.withAlpha (0.65f));
        g.fillRoundedRectangle (card.translated (3.0f, 5.0f).expanded (2.0f), 7.0f);

        // Weathered olive-steel outer chassis frame matching plugin housing
        juce::ColourGradient frameGrad (juce::Colour (0xff494d42), card.getX(), card.getY(),
                                        juce::Colour (0xff292c25), card.getX(), card.getBottom(), false);
        g.setGradientFill (frameGrad);
        g.fillRoundedRectangle (card, 6.0f);

        g.setColour (juce::Colours::white.withAlpha (0.14f));
        g.drawRoundedRectangle (card.reduced (0.8f), 5.5f, 1.0f);
        g.setColour (juce::Colour (0xff141612));
        g.drawRoundedRectangle (card, 6.0f, 1.5f);

        // Four subtle vintage corner rivets
        const float rv = 3.6f;
        for (const auto pt : { juce::Point<float> (card.getX() + 8.5f,     card.getY() + 8.5f),
                               juce::Point<float> (card.getRight() - 8.5f, card.getY() + 8.5f),
                               juce::Point<float> (card.getX() + 8.5f,     card.getBottom() - 8.5f),
                               juce::Point<float> (card.getRight() - 8.5f, card.getBottom() - 8.5f) })
        {
            g.setColour (juce::Colour (0xff181a15));
            g.fillEllipse (pt.x - rv * 0.5f, pt.y - rv * 0.5f, rv, rv);
            g.setColour (juce::Colour (0xff8a8d7e).withAlpha (0.55f));
            g.fillEllipse (pt.x - rv * 0.35f, pt.y - rv * 0.35f, rv * 0.55f, rv * 0.55f);
        }

        // Recessed dark CRT display panel inside the steel bezel
        const auto screen = screenBounds.toFloat();
        juce::ColourGradient screenGrad (juce::Colour (0xff0e141c), screen.getX(), screen.getY(),
                                         juce::Colour (0xff0a0f16), screen.getX(), screen.getBottom(), false);
        g.setGradientFill (screenGrad);
        g.fillRoundedRectangle (screen, 4.0f);

        g.setColour (juce::Colour (0xff27484f));
        g.drawRoundedRectangle (screen, 4.0f, 1.0f);

        // Subtle CRT top inner shadow
        juce::ColourGradient topSh (juce::Colours::black.withAlpha (0.45f), screen.getX(), screen.getY(),
                                    juce::Colours::transparentBlack, screen.getX(), screen.getY() + 10.0f, false);
        g.setGradientFill (topSh);
        g.fillRoundedRectangle (screen.withHeight (12.0f), 4.0f);

        // Header: Dymo badge + CRT title
        const auto titleRect = juce::Rectangle<float> (screen.getX() + 14.0f, screen.getY() + 14.0f,
                                                       screen.getWidth() - 28.0f, 26.0f);
        g.setFont (HardwareLookAndFeel::makeLcdFont (17.5f, true));
        g.setColour (juce::Colour (0xff49f0df).withAlpha (0.22f));
        g.drawText ("DEEEMTEE by Ilya Orange", titleRect.translated (0.0f, 1.0f), juce::Justification::centred, false);
        g.setColour (juce::Colour (0xffebe5d0));
        g.drawText ("DEEEMTEE by Ilya Orange", titleRect, juce::Justification::centred, false);

        // Thin phosphor divider below title
        g.setColour (juce::Colour (0xff2c585e).withAlpha (0.7f));
        g.fillRect (screen.getX() + 28.0f, titleRect.getBottom() + 4.0f, screen.getWidth() - 56.0f, 1.0f);

        // "Support:" subheading
        g.setFont (HardwareLookAndFeel::makeLcdFont (13.5f, true));
        g.setColour (juce::Colour (0xffff8d3a));
        g.drawText ("Support:", supportHeaderRect.toFloat(), juce::Justification::centred, false);
    }

    void resized() override
    {
        const int cw = juce::jmin (420, getWidth() - 40);
        const int ch = juce::jmin (288, getHeight() - 40);
        cardBounds = getLocalBounds().withSizeKeepingCentre (cw, ch);

        auto inner = cardBounds.reduced (14, 14);
        auto btnArea = inner.removeFromBottom (34);
        closeButton.setBounds (btnArea.withSizeKeepingCentre (98, 28));

        inner.removeFromBottom (8);
        screenBounds = inner;

        auto content = screenBounds.reduced (16, 12);
        content.removeFromTop (40); // space for "DEEEMTEE by Ilya Orange" + divider

        const int linkH = 22;
        for (int i = 0; i < 3; ++i)
            links[(size_t) i]->setBounds (content.removeFromTop (linkH));

        content.removeFromTop (10);
        supportHeaderRect = content.removeFromTop (20);
        content.removeFromTop (2);

        for (int i = 3; i < 5; ++i)
            links[(size_t) i]->setBounds (content.removeFromTop (linkH));
    }

    void mouseUp (const juce::MouseEvent& e) override
    {
        if (! cardBounds.contains (e.getPosition()))
            dismiss();
    }

    bool keyPressed (const juce::KeyPress& key) override
    {
        if (key == juce::KeyPress::escapeKey)
        {
            dismiss();
            return true;
        }
        return false;
    }

private:
    void addLink (const juce::String& text, const juce::String& url,
                  juce::Colour normalCol, juce::Colour hoverCol)
    {
        auto btn = std::make_unique<CrtLinkButton> (text, url, normalCol, hoverCol);
        addAndMakeVisible (*btn);
        links.push_back (std::move (btn));
    }

    void dismiss()
    {
        setVisible (false);
        if (onDismiss != nullptr)
            onDismiss();
    }

    std::function<void()> onDismiss;
    juce::Rectangle<int> cardBounds, screenBounds, supportHeaderRect;
    std::vector<std::unique_ptr<CrtLinkButton>> links;
    juce::TextButton closeButton { "CLOSE" };
};

DeeemteeEditor::DeeemteeEditor (DeeemteeProcessor& p)
    : juce::AudioProcessorEditor (&p),
      processor (p),
      pianoRoll (p),
      midiTextEditor (p)
{
    setLookAndFeel (&lookAndFeel);

    // Load embedded clean chassis layers from BinaryData
    chassisTopImage  = juce::ImageCache::getFromMemory (dmt_assets::chassis_top_png,  dmt_assets::chassis_top_pngSize);
    bezelLeftImage   = juce::ImageCache::getFromMemory (dmt_assets::bezel_left_png,   dmt_assets::bezel_left_pngSize);
    bezelRightImage  = juce::ImageCache::getFromMemory (dmt_assets::bezel_right_png,  dmt_assets::bezel_right_pngSize);
    bezelBottomImage = juce::ImageCache::getFromMemory (dmt_assets::bezel_bottom_png, dmt_assets::bezel_bottom_pngSize);

    // ---- Rotary hardware knobs (65-frame black bakelite filmstrip with fixed top-left lighting) ----
    configureRotaryKnob (rateSlider, kKnobBlue, 0.0, "%", "Speaking rate (-50..+50%)");
    rateAttachment = std::make_unique<juce::AudioProcessorValueTreeState::SliderAttachment> (
        processor.apvts, "rate", rateSlider);

    configureRotaryKnob (formantSlider, kKnobSilver, 0.0, " st", "Formant shift (-12..+12 semitones)");
    formantAttachment = std::make_unique<juce::AudioProcessorValueTreeState::SliderAttachment> (
        processor.apvts, "formant", formantSlider);

    configureRotaryKnob (formantLinkSlider, kKnobSilver, 0.0, "%", "Formant-to-pitch link (100% = classic sampler chipmunk)");
    formantLinkAttachment = std::make_unique<juce::AudioProcessorValueTreeState::SliderAttachment> (
        processor.apvts, "formantLink", formantLinkSlider);

    configureRotaryKnob (vibratoSlider, kKnobBlue, 10.0, " ct", "Delayed vocal vibrato depth (cents)");
    vibratoAttachment = std::make_unique<juce::AudioProcessorValueTreeState::SliderAttachment> (
        processor.apvts, "vibrato", vibratoSlider);

    configureRotaryKnob (robotSlider, kKnobSilver, 15.0, "%", "Tighten voicing for synthetic precision");
    robotAttachment = std::make_unique<juce::AudioProcessorValueTreeState::SliderAttachment> (
        processor.apvts, "robot", robotSlider);

    configureRotaryKnob (widthSlider, kKnobSilver, 15.0, "%", "Stereo doubler / chorus width");
    widthAttachment = std::make_unique<juce::AudioProcessorValueTreeState::SliderAttachment> (
        processor.apvts, "width", widthSlider);

    configureRotaryKnob (gainSlider, kKnobRed, 0.0, " dB", "Master output gain (dB)");
    gainAttachment = std::make_unique<juce::AudioProcessorValueTreeState::SliderAttachment> (
        processor.apvts, "gain", gainSlider);

    // ---- Tactile hardware selector keycaps ----
    engineBox.setWantsKeyboardFocus (false);
    engineBox.getProperties().set ("style", "amber");
    engineBox.addItemList ({ "AUTO", "WORLD", "POLY", "SMPL" }, 1);
    engineBox.setTooltip ("Synthesis engine: AUTO picks WORLD for vocals, Signalsmith Stretch for poly/FX");
    addAndMakeVisible (engineBox);
    engineAttachment = std::make_unique<juce::AudioProcessorValueTreeState::ComboBoxAttachment> (
        processor.apvts, "engine", engineBox);

    modeBox.setWantsKeyboardFocus (false);
    modeBox.getProperties().set ("style", "keycap");
    modeBox.addItemList ({ "SPEECH", "FIT", "CHOP" }, 1);
    modeBox.setTooltip ("SPEECH: natural length | FIT: vowel-aware stretch | CHOP: gate to note");
    addAndMakeVisible (modeBox);
    modeAttachment = std::make_unique<juce::AudioProcessorValueTreeState::ComboBoxAttachment> (
        processor.apvts, "mode", modeBox);

    tuneBox.setWantsKeyboardFocus (false);
    tuneBox.getProperties().set ("style", "keycap");
    tuneBox.addItemList ({ "NATURAL", "FORCE NOTE" }, 1);
    tuneBox.setTooltip ("FORCE NOTE: resynthesize voice strictly onto MIDI note pitch");
    addAndMakeVisible (tuneBox);
    tuneAttachment = std::make_unique<juce::AudioProcessorValueTreeState::ComboBoxAttachment> (
        processor.apvts, "tune", tuneBox);

    playModeBox.setWantsKeyboardFocus (false);
    playModeBox.getProperties().set ("style", "keycap");
    playModeBox.addItemList ({ "POLY", "MONO", "LEGATO" }, 1);
    playModeBox.setTooltip ("Polyphonic, Monophonic cut, or Legato pitch glide");
    addAndMakeVisible (playModeBox);
    playModeAttachment = std::make_unique<juce::AudioProcessorValueTreeState::ComboBoxAttachment> (
        processor.apvts, "playMode", playModeBox);

    snapBox.setWantsKeyboardFocus (false);
    snapBox.getProperties().set ("style", "keycap");
    snapBox.addItemList ({ "1/4", "1/8", "1/16", "1/32", "1/8T", "OFF" }, 1);
    snapBox.setSelectedId (3, juce::dontSendNotification);
    snapBox.setTooltip ("Piano roll grid snap (hold Shift while dragging to bypass)");
    snapBox.onChange = [this]
    {
        static const double snaps[] = { 1.0, 0.5, 0.25, 0.125, 1.0 / 3.0, 0.0 };
        const int idx = snapBox.getSelectedItemIndex();
        if (idx >= 0 && idx < 6)
            pianoRoll.setSnapBeats (snaps[idx]);
        pianoRoll.grabKeyboardFocus();
    };
    addAndMakeVisible (snapBox);

    // ---- Right bay: Voice, MIDI, Rec MIDI, Clear, Save/Load & Presets ----
    voiceBox.setWantsKeyboardFocus (false);
    voiceBox.getProperties().set ("style", "paper");
    voiceBox.setTextWhenNothingSelected ("VOICE");
    voiceBox.setTooltip ("Global MacinTalk / SAPI5 voice (right-click note to override per note)");
    voiceBox.onChange = [this]
    {
        const auto index = voiceBox.getSelectedItemIndex();
        const auto voices = processor.getVoices();
        if (juce::isPositiveAndBelow (index, (int) voices.size()))
            processor.setVoiceId (voices[(size_t) index].id);
        pianoRoll.grabKeyboardFocus();
    };
    addAndMakeVisible (voiceBox);

    presetBox.setWantsKeyboardFocus (false);
    presetBox.getProperties().set ("style", "paper");
    presetBox.setTextWhenNothingSelected ("DEFAULT");
    presetBox.setTooltip ("Select a saved preset from Documents/Deeemtee/Presets");
    presetBox.onChange = [this]
    {
        const int idx = presetBox.getSelectedItemIndex();
        if (juce::isPositiveAndBelow (idx, (int) presetFiles.size()))
        {
            juce::String err;
            if (processor.loadPresetFromFile (presetFiles[(size_t) idx], err))
            {
                refreshVoices();
                pianoRoll.repaint();
                repaint();
            }
            else if (err.isNotEmpty())
            {
                statusLabel.setText (err, juce::dontSendNotification);
            }
        }
        pianoRoll.grabKeyboardFocus();
    };
    addAndMakeVisible (presetBox);

    importMidiButton.setWantsKeyboardFocus (false);
    importMidiButton.setClickingTogglesState (true);
    importMidiButton.setToggleState (processor.isMidiScriptMode(), juce::dontSendNotification);
    importMidiButton.setTooltip ("Toggle MIDI Script mode (1 line = 1 MIDI note/chord). Drag-and-drop .mid files anywhere to import.");
    importMidiButton.onClick = [this]
    {
        processor.setMidiScriptMode (importMidiButton.getToggleState());
        updateInputModeUi (true);
    };
    addAndMakeVisible (importMidiButton);

    recMidiButton.setWantsKeyboardFocus (false);
    recMidiButton.setClickingTogglesState (true);
    recMidiButton.setToggleState (processor.isMidiCaptureEnabled(), juce::dontSendNotification);
    recMidiButton.setTooltip ("Record incoming MIDI notes directly from DAW track onto Piano Roll");
    recMidiButton.onClick = [this]
    {
        processor.setMidiCaptureEnabled (recMidiButton.getToggleState());
        pianoRoll.grabKeyboardFocus();
    };
    addAndMakeVisible (recMidiButton);

    clearButton.setWantsKeyboardFocus (false);
    clearButton.setTooltip ("Clear all notes (Piano Roll) or clear script text (MIDI mode)");
    clearButton.onClick = [this]
    {
        if (processor.isMidiScriptMode())
        {
            processor.setMidiScriptText ({});
            processor.resetMidiScriptCursor();
            midiTextEditor.syncFromProcessor();
            midiTextEditor.focusEditor();
        }
        else
        {
            processor.part.beginTransaction();
            processor.part.clear();
            processor.part.endTransaction();
            pianoRoll.grabKeyboardFocus();
        }
    };
    addAndMakeVisible (clearButton);

    savePresetButton.setWantsKeyboardFocus (false);
    savePresetButton.getProperties().set ("style", "dark");
    savePresetButton.setTooltip ("Save current voice, vocal settings, and notes as .dmtpreset");
    savePresetButton.onClick = [this]
    {
        const auto dir = DeeemteeProcessor::getPresetsDirectory();
        const auto defaultName = processor.getCurrentPresetName().isNotEmpty()
                                     ? processor.getCurrentPresetName() + ".dmtpreset"
                                     : juce::String ("New Preset.dmtpreset");

        juce::Component::SafePointer<DeeemteeEditor> safeThis (this);
        fileChooser = std::make_unique<juce::FileChooser> (
            "Save Deeemtee Preset", dir.getChildFile (defaultName), "*.dmtpreset");
        fileChooser->launchAsync (juce::FileBrowserComponent::saveMode | juce::FileBrowserComponent::canSelectFiles
                                      | juce::FileBrowserComponent::warnAboutOverwriting,
                                  [safeThis] (const juce::FileChooser& fc)
        {
            if (safeThis == nullptr)
                return;
            const auto f = fc.getResult();
            if (f != juce::File())
            {
                juce::String err;
                if (safeThis->processor.savePresetToFile (f, err))
                    safeThis->refreshPresets();
                else if (err.isNotEmpty())
                    safeThis->statusLabel.setText (err, juce::dontSendNotification);
            }
            safeThis->pianoRoll.grabKeyboardFocus();
        });
    };
    addAndMakeVisible (savePresetButton);

    loadPresetButton.setWantsKeyboardFocus (false);
    loadPresetButton.getProperties().set ("style", "dark");
    loadPresetButton.setTooltip ("Load a .dmtpreset file from disk");
    loadPresetButton.onClick = [this]
    {
        juce::Component::SafePointer<DeeemteeEditor> safeThis (this);
        const auto dir = DeeemteeProcessor::getPresetsDirectory();
        fileChooser = std::make_unique<juce::FileChooser> (
            "Load Deeemtee Preset", dir, "*.dmtpreset");
        fileChooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles,
                                  [safeThis] (const juce::FileChooser& fc)
        {
            if (safeThis == nullptr)
                return;
            const auto f = fc.getResult();
            if (f.existsAsFile())
            {
                juce::String err;
                if (safeThis->processor.loadPresetFromFile (f, err))
                {
                    safeThis->refreshVoices();
                    safeThis->refreshPresets();
                    safeThis->pianoRoll.repaint();
                    safeThis->repaint();
                }
                else if (err.isNotEmpty())
                {
                    safeThis->statusLabel.setText (err, juce::dontSendNotification);
                }
            }
            safeThis->pianoRoll.grabKeyboardFocus();
        });
    };
    addAndMakeVisible (loadPresetButton);

    statusLabel.setFont (HardwareLookAndFeel::makeLcdFont (12.0f));
    statusLabel.setColour (juce::Label::textColourId, juce::Colour (0xff7da4a6));
    statusLabel.setJustificationType (juce::Justification::centredLeft);
    addAndMakeVisible (statusLabel);

    aboutButton.setWantsKeyboardFocus (false);
    aboutButton.getProperties().set ("style", "crt_mini");
    aboutButton.setTooltip ("About DEEEMTEE");
    aboutButton.onClick = [this]
    {
        if (aboutOverlay != nullptr)
        {
            aboutOverlay->setBounds (getLocalBounds());
            aboutOverlay->setVisible (true);
            aboutOverlay->toFront (true);
            aboutOverlay->grabKeyboardFocus();
        }
    };
    addAndMakeVisible (aboutButton);

    addAndMakeVisible (pianoRoll);
    addChildComponent (midiTextEditor);

    aboutOverlay = std::make_unique<AboutOverlay> ([this]
    {
        if (processor.isMidiScriptMode())
            midiTextEditor.focusEditor();
        else
            pianoRoll.grabKeyboardFocus();
    });
    aboutOverlay->setVisible (false);
    addChildComponent (*aboutOverlay);

    setWantsKeyboardFocus (true);
    addKeyListener (this);
    pianoRoll.addKeyListener (this);

    juce::Component::SafePointer<DeeemteeEditor> safeEditor (this);
    processor.onPartImported = [safeEditor]
    {
        if (safeEditor != nullptr)
        {
            safeEditor->refreshVoices();
            safeEditor->pianoRoll.frameNotesInView();
        }
    };
    processor.onMidiScriptChanged = [safeEditor]
    {
        if (safeEditor != nullptr)
        {
            safeEditor->midiTextEditor.syncFromProcessor();
            safeEditor->updateInputModeUi (false);
        }
    };

    refreshVoices();
    refreshPresets();
    updateInputModeUi (false);

    setResizable (true, false);
    setResizeLimits (1040, 580, 2400, 1500);

    int width = 1220, height = 748;
    if (auto* display = juce::Desktop::getInstance().getDisplays().getPrimaryDisplay())
    {
        width = juce::jmax (1040, juce::jmin (width, (int) display->userBounds.getWidth() - 24));
        height = juce::jmax (580, juce::jmin (height, (int) display->userBounds.getHeight() - 90));
    }
    setSize (width, height);
    pianoRoll.frameNotesInView();

    startTimerHz (30);
}

DeeemteeEditor::~DeeemteeEditor()
{
    stopTimer();
    fileChooser.reset();
    processor.onPartImported = nullptr;
    processor.onMidiScriptChanged = nullptr;
    pianoRoll.removeKeyListener (this);
    removeKeyListener (this);
    setLookAndFeel (nullptr);
}

void DeeemteeEditor::updateInputModeUi (bool grabFocus)
{
    const bool isMidiMode = processor.isMidiScriptMode();
    if (importMidiButton.getToggleState() != isMidiMode)
        importMidiButton.setToggleState (isMidiMode, juce::dontSendNotification);

    pianoRoll.setVisible (! isMidiMode);
    midiTextEditor.setVisible (isMidiMode);
    recMidiButton.setEnabled (! isMidiMode);
    snapBox.setEnabled (! isMidiMode);

    if (isMidiMode)
    {
        midiTextEditor.syncFromProcessor();
        if (grabFocus)
            midiTextEditor.focusEditor();
    }
    else if (grabFocus)
    {
        pianoRoll.grabKeyboardFocus();
    }
}

void DeeemteeEditor::configureRotaryKnob (juce::Slider& slider, juce::Colour capColour,
                                          double defaultVal, const juce::String& suffix,
                                          const juce::String& tooltip)
{
    slider.setWantsKeyboardFocus (false);
    slider.setSliderStyle (juce::Slider::RotaryHorizontalVerticalDrag);
    slider.setTextBoxStyle (juce::Slider::NoTextBox, false, 0, 0);
    slider.setColour (juce::Slider::thumbColourId, capColour);
    slider.setDoubleClickReturnValue (true, defaultVal);
    slider.setTextValueSuffix (suffix);
    slider.setPopupDisplayEnabled (true, true, this);
    slider.setTooltip (tooltip);
    slider.onValueChange = [this] { repaint (faceplateRect); };
    addAndMakeVisible (slider);
}

void DeeemteeEditor::refreshVoices()
{
    voiceBox.clear (juce::dontSendNotification);

    const auto voices = processor.getVoices();
    for (int i = 0; i < (int) voices.size(); ++i)
        voiceBox.addItem (voices[(size_t) i].name, i + 1);

    const auto current = processor.getVoiceId();
    for (int i = 0; i < (int) voices.size(); ++i)
    {
        if (voices[(size_t) i].id == current)
        {
            voiceBox.setSelectedItemIndex (i, juce::dontSendNotification);
            break;
        }
    }

    if (voiceBox.getSelectedItemIndex() < 0 && ! voices.empty())
        voiceBox.setSelectedItemIndex (0, juce::dontSendNotification);
}

void DeeemteeEditor::refreshPresets()
{
    presetBox.clear (juce::dontSendNotification);
    presetFiles = DeeemteeProcessor::listPresetFiles();

    const auto current = processor.getCurrentPresetName();
    int matchIdx = -1;

    for (int i = 0; i < (int) presetFiles.size(); ++i)
    {
        const auto name = presetFiles[(size_t) i].getFileNameWithoutExtension();
        presetBox.addItem (name, i + 1);
        if (name == current)
            matchIdx = i;
    }

    if (matchIdx >= 0)
        presetBox.setSelectedItemIndex (matchIdx, juce::dontSendNotification);
    else if (current.isNotEmpty())
        presetBox.setText (current, juce::dontSendNotification);
}

void DeeemteeEditor::paint (juce::Graphics& g)
{
    g.fillAll (juce::Colour (0xff0b0f15));

    // ---- 1. Complete clean weathered hardware chassis (roof + faceplate + top riveted bezel) ----
    if (chassisTopImage.isValid() && ! chassisTopRect.isEmpty())
    {
        g.setOpacity (1.0f);
        g.setImageResamplingQuality (juce::Graphics::highResamplingQuality);
        g.drawImage (chassisTopImage, chassisTopRect.toFloat(), juce::RectanglePlacement::stretchToFit);

        const float rx = (float) chassisTopRect.getX();
        const float ry = (float) chassisTopRect.getY();
        const float rw = (float) chassisTopRect.getWidth();
        const float th = (float) chassisTopRect.getHeight();

        // Subtle warm orange vacuum-tube glow pulsing gently with output audio RMS
        const float glowAlpha = 0.06f + juce::jlimit (0.0f, 0.34f, displayVuLevel * 0.36f);
        for (const float normX : { 478.0f / 1024.0f, 544.0f / 1024.0f })
        {
            const float cx = rx + normX * rw;
            const float cy = ry + (45.0f / 225.0f) * th;
            const float gr = (28.0f / 225.0f) * th;
            juce::ColourGradient tubeGlow (juce::Colour (0xffffa23a).withAlpha (glowAlpha), cx, cy,
                                           juce::Colours::transparentBlack, cx + gr, cy, true);
            g.setGradientFill (tubeGlow);
            g.fillEllipse (cx - gr, cy - gr, gr * 2.0f, gr * 2.0f);
        }

        // Live animated analog VU meter dial & needle inside bezel
        const juce::Rectangle<float> vuDial (
            rx + (673.0f / 1024.0f) * rw,
            ry + (37.0f / 225.0f) * th,
            (65.0f / 1024.0f) * rw,
            (18.0f / 225.0f) * th);
        HardwareLookAndFeel::drawAnalogVuMeter (g, vuDial, displayVuLevel);

        // Subtle etched right control bay frame
        g.setColour (juce::Colour (0xff262922).withAlpha (0.72f));
        g.drawRoundedRectangle (rightBayRect.toFloat(), 4.0f, 1.2f);
        g.setColour (juce::Colours::white.withAlpha (0.12f));
        g.drawRoundedRectangle (rightBayRect.toFloat().expanded (1.0f), 4.0f, 0.8f);

        // ---- Embossed matte-black Dymo labels ----
        HardwareLookAndFeel::drawDymoLabel (g, rateLabelRect,    "RATE",    -0.025f, 10.5f);
        HardwareLookAndFeel::drawDymoLabel (g, formantLabelRect, "FORMANT", -0.018f, 10.5f);
        HardwareLookAndFeel::drawDymoLabel (g, fLinkLabelRect,   "F-LINK",  -0.022f, 10.0f);
        HardwareLookAndFeel::drawDymoLabel (g, vibratoLabelRect, "VIBRATO", -0.018f, 10.5f);
        HardwareLookAndFeel::drawDymoLabel (g, robotLabelRect,   "ROBOT",   -0.012f, 10.5f);
        HardwareLookAndFeel::drawDymoLabel (g, widthLabelRect,   "WIDTH",   -0.020f, 10.5f);
        HardwareLookAndFeel::drawDymoLabel (g, gainLabelRect,    "GAIN dB", -0.025f, 10.5f);
        HardwareLookAndFeel::drawDymoLabel (g, voiceLabelRect,   "VOICE",   -0.015f, 10.0f);
        HardwareLookAndFeel::drawDymoLabel (g, presetsLabelRect, "PRESETS",  0.000f, 10.0f);

        // ---- Live 7-segment orange-red LED readouts ----
        const int rateVal = juce::roundToInt (rateSlider.getValue());
        HardwareLookAndFeel::drawLedReadout (g, rateLedRect, juce::String (rateVal), 13.0f);

        const float formVal = (float) formantSlider.getValue();
        HardwareLookAndFeel::drawLedReadout (g, formantLedRect, juce::String (formVal, 2), 12.5f);

        const int fLinkVal = juce::roundToInt (formantLinkSlider.getValue());
        HardwareLookAndFeel::drawLedReadout (g, fLinkLedRect, juce::String (fLinkVal) + "%", 11.5f);

        const float gainVal = (float) gainSlider.getValue();
        HardwareLookAndFeel::drawLedReadout (g, gainLedRect, juce::String (gainVal, 1), 13.0f);
    }

    // ---- 2. Authentic weathered steel screen bezels framing the recessed CRT Piano Roll ----
    g.setOpacity (1.0f);
    if (bezelLeftImage.isValid() && ! bezelLeftRect.isEmpty())
        g.drawImage (bezelLeftImage, bezelLeftRect.toFloat(), juce::RectanglePlacement::stretchToFit);
    if (bezelRightImage.isValid() && ! bezelRightRect.isEmpty())
        g.drawImage (bezelRightImage, bezelRightRect.toFloat(), juce::RectanglePlacement::stretchToFit);
    if (bezelBottomImage.isValid() && ! bezelBottomRect.isEmpty())
        g.drawImage (bezelBottomImage, bezelBottomRect.toFloat(), juce::RectanglePlacement::stretchToFit);
}

void DeeemteeEditor::parentHierarchyChanged()
{
    if (processor.wrapperType != juce::AudioProcessor::wrapperType_Standalone)
        return;

    juce::Component::SafePointer<DeeemteeEditor> safeThis (this);

    juce::MessageManager::callAsync ([safeThis]
    {
        if (safeThis == nullptr)
            return;

        auto* top = safeThis->getTopLevelComponent();
        if (top == nullptr || top == safeThis.getComponent())
            return;

        const int wantW = safeThis->getWidth();
        const int wantH = safeThis->getHeight();

        if (top->getWidth() < wantW || top->getHeight() < wantH)
            top->setSize (juce::jmax (top->getWidth(), wantW),
                          juce::jmax (top->getHeight(), wantH));
    });
}

void DeeemteeEditor::resized()
{
    const int w = getWidth();
    const int h = getHeight();

    // Keep exact 1024x225 aspect proportions of the clean top chassis image!
    const int topH = juce::jlimit (224, 286, (int) std::lround ((double) w * 225.0 / 1024.0));
    const int roofH = (int) std::lround ((double) topH * (80.0 / 225.0));
    const int faceH = (int) std::lround ((double) topH * (130.0 / 225.0));

    chassisTopRect = { 0, 0, w, topH };
    roofRect = { 0, 0, w, roofH };
    faceplateRect = { 0, roofH, w, faceH };

    const int fy = faceplateRect.getY();
    const float fx = (float) faceplateRect.getX();
    const float fw = (float) faceplateRect.getWidth();
    const float scaleY = (float) faceH / 136.0f;

    auto colRect = [fx, fw, fy] (float normX0, float normX1, int yOff, int height) -> juce::Rectangle<int>
    {
        const int x0 = (int) std::lround (fx + normX0 * fw);
        const int x1 = (int) std::lround (fx + normX1 * fw);
        return { x0, fy + yOff, juce::jmax (12, x1 - x0), height };
    };

    const int lblY = (int) std::lround (6.0f * scaleY);
    const int knobY = (int) std::lround (26.0f * scaleY);
    const int ledY = (int) std::lround (103.0f * scaleY);
    const int ledH = juce::jmax (21, (int) std::lround (23.0f * scaleY));

    // ---- Left knob bank: RATE | FORMANT | F-LINK ----
    auto placeKnobColumn = [&] (float nx0, float nx1, juce::Slider& knob,
                                juce::Rectangle<float>& lblRect, juce::Rectangle<float>& ledRect,
                                int knobDiam, int ledW)
    {
        const auto col = colRect (nx0, nx1, 0, faceH);
        const float cx = (float) col.getCentreX();
        const float lw = (float) juce::jmin (col.getWidth() - 6, 68);
        lblRect = { cx - lw * 0.5f, (float) (fy + lblY), lw, 17.0f };
        const int kd = (int) std::lround ((float) knobDiam * scaleY);
        knob.setBounds ((int) cx - kd / 2, fy + knobY + ((int) (72.0f * scaleY) - kd) / 2, kd, kd);
        ledRect = { cx - (float) ledW * 0.5f, (float) (fy + ledY), (float) ledW, (float) ledH };
    };

    placeKnobColumn (0.042f, 0.128f, rateSlider,        rateLabelRect,    rateLedRect,    68, 56);
    placeKnobColumn (0.128f, 0.214f, formantSlider,     formantLabelRect, formantLedRect, 64, 58);
    placeKnobColumn (0.214f, 0.286f, formantLinkSlider, fLinkLabelRect,   fLinkLedRect,   54, 52);

    // (0.286 .. 0.422 is the real 1943 Bicycle Day stamp + mushrooms baked into chassis_top.png!)

    // ---- Center-right knobs: VIBRATO | ROBOT | WIDTH | GAIN dB ----
    auto placeTopKnob = [&] (float nx0, float nx1, juce::Slider& knob,
                             juce::Rectangle<float>& lblRect, int knobDiam)
    {
        const auto col = colRect (nx0, nx1, 0, faceH);
        const float cx = (float) col.getCentreX();
        const float lw = (float) juce::jmin (col.getWidth() - 6, 70);
        lblRect = { cx - lw * 0.5f, (float) (fy + lblY), lw, 17.0f };
        const int kd = (int) std::lround ((float) knobDiam * scaleY);
        knob.setBounds ((int) cx - kd / 2, fy + knobY, kd, kd);
    };

    placeTopKnob (0.432f, 0.510f, vibratoSlider, vibratoLabelRect, 60);
    placeTopKnob (0.510f, 0.588f, robotSlider,   robotLabelRect,   60);
    placeTopKnob (0.588f, 0.666f, widthSlider,   widthLabelRect,   60);
    placeKnobColumn (0.668f, 0.748f, gainSlider, gainLabelRect, gainLedRect, 66, 56);

    // ---- Tactile hardware selector row under VIBRATO / ROBOT / WIDTH ----
    {
        auto strip = colRect (0.424f, 0.668f, (int) std::lround (98.0f * scaleY),
                              juce::jmax (26, (int) std::lround (29.0f * scaleY)));
        const int gap = 4;
        const int totalW = strip.getWidth() - gap * 4;
        const int wEng  = (int) (totalW * 0.18f);
        const int wMode = (int) (totalW * 0.17f);
        const int wTune = (int) (totalW * 0.28f);
        const int wPlay = (int) (totalW * 0.20f);
        const int wSnap = totalW - wEng - wMode - wTune - wPlay;

        engineBox.setBounds (strip.removeFromLeft (wEng).reduced (0, 1));
        strip.removeFromLeft (gap);
        modeBox.setBounds (strip.removeFromLeft (wMode).reduced (0, 1));
        strip.removeFromLeft (gap);
        tuneBox.setBounds (strip.removeFromLeft (wTune).reduced (0, 1));
        strip.removeFromLeft (gap);
        playModeBox.setBounds (strip.removeFromLeft (wPlay).reduced (0, 1));
        strip.removeFromLeft (gap);
        snapBox.setBounds (strip.removeFromLeft (wSnap).reduced (0, 1));
    }

    // ---- Right bay: MIDI / REC MIDI / CLEAR + VOICE + SAVE/LOAD / PRESETS ----
    rightBayRect = colRect (0.754f, 0.954f, (int) std::lround (5.0f * scaleY),
                            faceH - (int) std::lround (10.0f * scaleY));
    auto bay = rightBayRect.reduced (6, 5);

    {
        const int rowAH = juce::jmax (24, (int) std::lround (26.0f * scaleY));
        auto topRow = bay.removeFromTop (rowAH);
        const int gap = 5;
        const int bw = (topRow.getWidth() - gap * 2) / 3;
        importMidiButton.setBounds (topRow.removeFromLeft (bw));
        topRow.removeFromLeft (gap);
        recMidiButton.setBounds (topRow.removeFromLeft (bw + 4));
        topRow.removeFromLeft (gap);
        clearButton.setBounds (topRow);
    }

    bay.removeFromTop (6);

    {
        const int rowBH = juce::jmax (24, (int) std::lround (26.0f * scaleY));
        auto midRow = bay.removeFromTop (rowBH);
        voiceLabelRect = midRow.removeFromLeft (54).reduced (0, 3).toFloat();
        midRow.removeFromLeft (6);
        voiceBox.setBounds (midRow);
    }

    bay.removeFromTop (6);

    {
        auto botRow = bay;
        auto slCol = botRow.removeFromLeft (54);
        const int halfH = (slCol.getHeight() - 3) / 2;
        savePresetButton.setBounds (slCol.removeFromTop (halfH));
        slCol.removeFromTop (3);
        loadPresetButton.setBounds (slCol);

        botRow.removeFromLeft (6);
        presetsLabelRect = botRow.removeFromTop (16).withWidth (juce::jmin (82, botRow.getWidth())).toFloat();
        botRow.removeFromTop (4);
        const int presetH = juce::jmin (botRow.getHeight(), juce::jmax (24, (int) std::lround (26.0f * scaleY)));
        presetBox.setBounds (botRow.removeFromTop (presetH));
    }

    // ---- Bottom recessed CRT screen framed by exact clean chassis steel bezels ----
    const int sideW = juce::jmax (8, (int) std::lround ((double) w * 9.0 / 1024.0));
    const int botH = juce::jmax (10, (int) std::lround ((double) w * 10.0 / 1024.0));
    const int screenH = juce::jmax (120, h - topH - botH);

    bezelLeftRect   = { 0, topH, sideW, screenH };
    bezelRightRect  = { w - sideW, topH, sideW, screenH };
    bezelBottomRect = { 0, h - botH, w, botH };

    auto screenInner = juce::Rectangle<int> (sideW, topH, w - sideW * 2, screenH);
    const int footerH = 19;
    auto footer = screenInner.removeFromBottom (footerH);
    auto aboutArea = footer.removeFromRight (58).reduced (4, 1);
    aboutButton.setBounds (aboutArea);
    statusLabel.setBounds (footer.reduced (6, 0));
    pianoRoll.setBounds (screenInner);
    midiTextEditor.setBounds (screenInner);

    if (aboutOverlay != nullptr)
        aboutOverlay->setBounds (getLocalBounds());
}

void DeeemteeEditor::timerCallback()
{
    // Smooth analog VU needle ballistics (fast attack, vintage ~250 ms release)
    const float targetLevel = processor.getOutputMeterLevel();
    const float prevLevel = displayVuLevel;
    if (targetLevel > displayVuLevel)
        displayVuLevel += (targetLevel - displayVuLevel) * 0.45f;
    else
        displayVuLevel *= 0.86f;

    if (displayVuLevel < 0.002f)
        displayVuLevel = 0.0f;

    if (std::abs (displayVuLevel - prevLevel) > 0.003f)
        repaint (roofRect);

    const bool recArmed = processor.isMidiCaptureEnabled();
    if (recMidiButton.getToggleState() != recArmed)
        recMidiButton.setToggleState (recArmed, juce::dontSendNotification);

    const bool isMidiMode = processor.isMidiScriptMode();
    if (importMidiButton.getToggleState() != isMidiMode || midiTextEditor.isVisible() != isMidiMode)
        updateInputModeUi (false);

    auto status = processor.getStatusText();
    if (status.isEmpty())
    {
        if (isMidiMode)
            status = "MIDI Mode: 1 line = 1 note/chord | Click line # to set next | CHOP: gate | FIT: sustain vowel | SPEECH: one-shot";
        else
            status = "Mid-drag: pan | Alt+drag: copy | Up/Down (Shift+12): transpose | Ctrl+A: all | Drop .mid or Rec MIDI";
    }

    if (processor.getEngineName().containsIgnoreCase ("tone"))
        status = "No SAPI voice installed (test tone). " + status;

    if (status != lastStatus)
    {
        lastStatus = status;
        statusLabel.setText (status, juce::dontSendNotification);
    }
}

bool DeeemteeEditor::keyPressed (const juce::KeyPress& key)
{
    return keyPressed (key, this);
}

bool DeeemteeEditor::keyPressed (const juce::KeyPress& key, juce::Component*)
{
    if (aboutOverlay != nullptr && aboutOverlay->isVisible())
    {
        if (key == juce::KeyPress::escapeKey)
        {
            aboutOverlay->setVisible (false);
            pianoRoll.grabKeyboardFocus();
        }
        return true;
    }

    if (processor.isMidiScriptMode())
        return false;

    if (pianoRoll.isEditingText())
        return false;

    if (key.getKeyCode() == juce::KeyPress::upKey)
    {
        pianoRoll.transposeSelected (key.getModifiers().isShiftDown() ? 12 : 1);
        return true;
    }

    if (key.getKeyCode() == juce::KeyPress::downKey)
    {
        pianoRoll.transposeSelected (key.getModifiers().isShiftDown() ? -12 : -1);
        return true;
    }

    if (key == juce::KeyPress::deleteKey || key == juce::KeyPress::backspaceKey)
    {
        pianoRoll.deleteSelected();
        return true;
    }

    if (key.getModifiers().isCommandDown())
    {
        const int code = key.getKeyCode();
        if (code == 'A' || code == 'a')
        {
            pianoRoll.selectAll();
            return true;
        }
        if (code == 'D' || code == 'd')
        {
            pianoRoll.duplicateSelected();
            return true;
        }
        if (code == 'Z' || code == 'z')
        {
            if (key.getModifiers().isShiftDown())
                processor.part.redo();
            else
                processor.part.undo();
            pianoRoll.repaint();
            return true;
        }
    }

    // Space and all other DAW hotkeys pass through untouched to the host DAW.
    return false;
}

bool DeeemteeEditor::isInterestedInFileDrag (const juce::StringArray& files)
{
    return pianoRoll.isInterestedInFileDrag (files);
}

void DeeemteeEditor::filesDropped (const juce::StringArray& files, int x, int y)
{
    if (processor.isMidiScriptMode())
    {
        processor.setMidiScriptMode (false);
        updateInputModeUi (false);
    }
    pianoRoll.filesDropped (files, x, y);
}

} // namespace dmt
