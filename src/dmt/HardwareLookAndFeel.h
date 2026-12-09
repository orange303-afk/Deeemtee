#pragma once

#include <juce_gui_basics/juce_gui_basics.h>

namespace dmt
{

/**
    Weathered vintage hardware LookAndFeel:
      - Clean knurled metallic rotary knobs with colored caps (no outer radial ticks)
      - Embedded retro LCD dot-matrix typeface for screen, ComboBoxes & PopupMenus
      - True vector 7-segment orange-red LED digital readouts
      - Matte-black Dymo tape labels & tactile illuminated hardware buttons
      - Live analog VU meter dial + needle renderer
*/
class HardwareLookAndFeel final : public juce::LookAndFeel_V4
{
public:
    HardwareLookAndFeel();
    ~HardwareLookAndFeel() override;

    /** Returns the embedded LCD dot-matrix font at the requested height. */
    static juce::Font makeLcdFont (float height, bool bold = false);

    void drawRotarySlider (juce::Graphics& g, int x, int y, int width, int height,
                           float sliderPosProportional, float rotaryStartAngle,
                           float rotaryEndAngle, juce::Slider& slider) override;

    void drawButtonBackground (juce::Graphics& g, juce::Button& button,
                               const juce::Colour& backgroundColour,
                               bool shouldDrawButtonAsHighlighted,
                               bool shouldDrawButtonAsDown) override;

    void drawButtonText (juce::Graphics& g, juce::TextButton& button,
                         bool shouldDrawButtonAsHighlighted,
                         bool shouldDrawButtonAsDown) override;

    void drawComboBox (juce::Graphics& g, int width, int height, bool isButtonDown,
                       int buttonX, int buttonY, int buttonW, int buttonH,
                       juce::ComboBox& box) override;

    void positionComboBoxText (juce::ComboBox& box, juce::Label& label) override;
    juce::Font getComboBoxFont (juce::ComboBox& box) override;
    void drawComboBoxTextWhenNothingSelected (juce::Graphics& g, juce::ComboBox& box,
                                              juce::Label& label) override;

    juce::Font getPopupMenuFont() override;
    void drawPopupMenuBackground (juce::Graphics& g, int width, int height) override;
    void drawPopupMenuBackgroundWithOptions (juce::Graphics& g, int width, int height,
                                             const juce::PopupMenu::Options& options) override;
    void drawPopupMenuItemWithOptions (juce::Graphics& g, const juce::Rectangle<int>& area,
                                       bool isHighlighted, const juce::PopupMenu::Item& item,
                                       const juce::PopupMenu::Options& options) override;

    // ---- Custom vintage hardware graphic helpers ----

    /** Draws a matte-black Dymo embossed label tape strip (optional subtle angle in radians). */
    static void drawDymoLabel (juce::Graphics& g, juce::Rectangle<float> bounds,
                               const juce::String& text, float angleRadians = 0.0f,
                               float fontSize = 11.0f);

    /** Draws a recessed dark window with true vector 7-segment orange-red LED digits. */
    static void drawLedReadout (juce::Graphics& g, juce::Rectangle<float> bounds,
                                const juce::String& text, float fontSize = 13.5f);

    /** Draws the vintage VU scale arc, "VU" legend, and live animated needle inside `dialBounds`. */
    static void drawAnalogVuMeter (juce::Graphics& g, juce::Rectangle<float> dialBounds,
                                   float normalizedLevel);

private:
    const juce::Image& getBtnSprite (const juce::String& name) const noexcept;

    // Non-static member sprites: destroyed cleanly in ~DeeemteeEditor(), NEVER during DLL_PROCESS_DETACH!
    juce::Image knobStrip;
    juce::Image btnAmberOff;
    juce::Image btnAmberOn;
    juce::Image btnCreamOff;
    juce::Image btnMetalOff;
    juce::Image btnMetalOn;
};

} // namespace dmt
