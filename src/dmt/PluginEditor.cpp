#include "PluginEditor.h"

namespace dmt
{

namespace
{
    const juce::Colour kPanel { 0xff151922 };
    const juce::Colour kPanelEdge { 0xff262d3b };
    const juce::Colour kText { 0xffd9dee8 };
    const juce::Colour kMuted { 0xff7f8ba4 };
    const juce::Colour kAccent { 0xff44e0cf };
}

DeeemteeEditor::DeeemteeEditor (DeeemteeProcessor& p)
    : juce::AudioProcessorEditor (&p),
      processor (p),
      pianoRoll (p)
{
    applyTheme();
    setLookAndFeel (&lookAndFeel);

    title.setText ("DEEEMTEE", juce::dontSendNotification);
    title.setFont (juce::Font (juce::FontOptions (20.0f).withStyle ("Bold")));
    title.setColour (juce::Label::textColourId, kAccent);
    addAndMakeVisible (title);

    subtitle.setText ("speech piano roll", juce::dontSendNotification);
    subtitle.setFont (juce::Font (juce::FontOptions (11.0f)));
    subtitle.setColour (juce::Label::textColourId, kMuted);
    addAndMakeVisible (subtitle);

    voiceBox.setTextWhenNothingSelected ("voice");
    voiceBox.onChange = [this]
    {
        const auto index = voiceBox.getSelectedItemIndex();
        const auto voices = processor.getVoices();
        if (juce::isPositiveAndBelow (index, (int) voices.size()))
            processor.setVoiceId (voices[(size_t) index].id);
    };
    addAndMakeVisible (voiceBox);

    modeBox.addItemList ({ "Speech", "Fit" }, 1);
    addAndMakeVisible (modeBox);
    modeAttachment = std::make_unique<juce::AudioProcessorValueTreeState::ComboBoxAttachment> (
        processor.apvts, "mode", modeBox);

    tuneBox.addItemList ({ "Natural melody", "Force note" }, 1);
    tuneBox.setTooltip ("Force note: the phrase is resynthesised on the note pitch");
    addAndMakeVisible (tuneBox);
    tuneAttachment = std::make_unique<juce::AudioProcessorValueTreeState::ComboBoxAttachment> (
        processor.apvts, "tune", tuneBox);

    rateSlider.setSliderStyle (juce::Slider::LinearHorizontal);
    rateSlider.setTextBoxStyle (juce::Slider::TextBoxRight, false, 54, 18);
    rateSlider.setTooltip ("Speaking rate");
    addAndMakeVisible (rateSlider);
    rateAttachment = std::make_unique<juce::AudioProcessorValueTreeState::SliderAttachment> (
        processor.apvts, "rate", rateSlider);

    rateLabel.setText ("Rate", juce::dontSendNotification);
    rateLabel.setFont (juce::Font (juce::FontOptions (10.0f)));
    rateLabel.setColour (juce::Label::textColourId, kMuted);
    addAndMakeVisible (rateLabel);

    gainSlider.setSliderStyle (juce::Slider::LinearHorizontal);
    gainSlider.setTextBoxStyle (juce::Slider::TextBoxRight, false, 54, 18);
    gainSlider.setTooltip ("Output gain");
    addAndMakeVisible (gainSlider);
    gainAttachment = std::make_unique<juce::AudioProcessorValueTreeState::SliderAttachment> (
        processor.apvts, "gain", gainSlider);

    gainLabel.setText ("Gain dB", juce::dontSendNotification);
    gainLabel.setFont (juce::Font (juce::FontOptions (10.0f)));
    gainLabel.setColour (juce::Label::textColourId, kMuted);
    addAndMakeVisible (gainLabel);

    demoButton.onClick = [this] { processor.loadDemoPart(); pianoRoll.repaint(); };
    addAndMakeVisible (demoButton);

    clearButton.onClick = [this] { processor.part.beginTransaction(); processor.part.clear(); processor.part.endTransaction(); };
    addAndMakeVisible (clearButton);

    statusLabel.setFont (juce::Font (juce::FontOptions (11.0f)));
    statusLabel.setColour (juce::Label::textColourId, kMuted);
    statusLabel.setJustificationType (juce::Justification::centredLeft);
    addAndMakeVisible (statusLabel);

    addAndMakeVisible (pianoRoll);

    refreshVoices();

    if (processor.wrapperType == juce::AudioProcessor::wrapperType_Standalone
        && processor.part.getNotes().empty())
        processor.loadDemoPart();

    setResizable (true, true);
    setResizeLimits (820, 460, 2600, 1600);

    int width = 1040, height = 680;
    if (auto* display = juce::Desktop::getInstance().getDisplays().getPrimaryDisplay())
    {
        width = juce::jmax (820, juce::jmin (width, (int) display->userBounds.getWidth() - 24));
        height = juce::jmax (460, juce::jmin (height, (int) display->userBounds.getHeight() - 110));
    }
    setSize (width, height);

    startTimerHz (5);
}

DeeemteeEditor::~DeeemteeEditor()
{
    stopTimer();
    setLookAndFeel (nullptr);
}

void DeeemteeEditor::applyTheme()
{
    lookAndFeel.setColourScheme (juce::LookAndFeel_V4::getDarkColourScheme());
    lookAndFeel.setColour (juce::ResizableWindow::backgroundColourId, juce::Colour (0xff0e1117));
    lookAndFeel.setColour (juce::ComboBox::backgroundColourId, kPanel);
    lookAndFeel.setColour (juce::ComboBox::textColourId, kText);
    lookAndFeel.setColour (juce::ComboBox::outlineColourId, kPanelEdge);
    lookAndFeel.setColour (juce::ComboBox::arrowColourId, kMuted);
    lookAndFeel.setColour (juce::PopupMenu::backgroundColourId, kPanel);
    lookAndFeel.setColour (juce::PopupMenu::textColourId, kText);
    lookAndFeel.setColour (juce::PopupMenu::highlightedBackgroundColourId, juce::Colour (0xff233042));
    lookAndFeel.setColour (juce::Slider::thumbColourId, kAccent);
    lookAndFeel.setColour (juce::Slider::trackColourId, juce::Colour (0xff2c5361));
    lookAndFeel.setColour (juce::Slider::backgroundColourId, juce::Colour (0xff1b2230));
    lookAndFeel.setColour (juce::Slider::textBoxTextColourId, kText);
    lookAndFeel.setColour (juce::Slider::textBoxOutlineColourId, juce::Colours::transparentBlack);
    lookAndFeel.setColour (juce::TextButton::buttonColourId, kPanel);
    lookAndFeel.setColour (juce::TextButton::buttonOnColourId, juce::Colour (0xff233042));
    lookAndFeel.setColour (juce::TextButton::textColourOffId, kText);
    lookAndFeel.setColour (juce::TextButton::textColourOnId, juce::Colours::white);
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

void DeeemteeEditor::paint (juce::Graphics& g)
{
    g.fillAll (juce::Colour (0xff0e1117));

    auto header = getLocalBounds().reduced (12).removeFromTop (52);
    g.setColour (kPanel);
    g.fillRoundedRectangle (header.toFloat(), 6.0f);
    g.setColour (kPanelEdge);
    g.drawRoundedRectangle (header.toFloat().reduced (0.5f), 6.0f, 1.0f);
}

void DeeemteeEditor::parentHierarchyChanged()
{
    // The standalone wrapper can create its window before the display scale is
    // known, which leaves the editor larger than the window. Ask for the right
    // size once the window is on screen. Hosts size the editor themselves.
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
    auto area = getLocalBounds().reduced (12);
    auto header = area.removeFromTop (52);
    auto footer = area.removeFromBottom (18);
    area.removeFromTop (6);

    const int titleW = juce::jlimit (96, 150, header.getWidth() / 6);
    auto titleArea = header.removeFromLeft (titleW).reduced (10, 6);
    title.setBounds (titleArea.removeFromTop (22));
    subtitle.setBounds (titleArea);

    header.removeFromLeft (4);

    const int modeW = 84, tuneW = 118, rateW = 112, gainW = 104, demoW = 86, clearW = 54;
    const int fixed = modeW + tuneW + rateW + gainW + 4 + demoW + clearW;
    const int voiceW = juce::jlimit (110, 300, header.getWidth() - fixed);

    voiceBox.setBounds (header.removeFromLeft (voiceW).reduced (4, 14));
    modeBox.setBounds (header.removeFromLeft (modeW).reduced (4, 14));
    tuneBox.setBounds (header.removeFromLeft (tuneW).reduced (4, 14));

    auto rateArea = header.removeFromLeft (rateW).reduced (4, 4);
    rateLabel.setBounds (rateArea.removeFromTop (12));
    rateSlider.setBounds (rateArea);

    auto gainArea = header.removeFromLeft (gainW).reduced (4, 4);
    gainLabel.setBounds (gainArea.removeFromTop (12));
    gainSlider.setBounds (gainArea);

    header.removeFromLeft (4);
    demoButton.setBounds (header.removeFromLeft (demoW).reduced (4, 14));
    clearButton.setBounds (header.removeFromLeft (clearW).reduced (4, 14));

    statusLabel.setBounds (footer.reduced (6, 0));

    pianoRoll.setBounds (area);
}

void DeeemteeEditor::timerCallback()
{
    auto status = processor.getStatusText();

    if (processor.getEngineName().containsIgnoreCase ("tone"))
        status = "No SAPI voice installed - using the test tone. " + status;

    if (status != lastStatus)
    {
        lastStatus = status;
        statusLabel.setText (status, juce::dontSendNotification);
    }
}

bool DeeemteeEditor::keyPressed (const juce::KeyPress& key)
{
    if (key.getModifiers().isCommandDown() && key.getKeyCode() == 'Z')
    {
        if (key.getModifiers().isShiftDown())
            processor.part.redo();
        else
            processor.part.undo();
        pianoRoll.repaint();
        return true;
    }

    return false;
}

} // namespace dmt
