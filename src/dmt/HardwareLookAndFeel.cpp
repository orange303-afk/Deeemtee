#include "HardwareLookAndFeel.h"
#include "BinaryData.h"

#include <cmath>

namespace dmt
{

namespace
{
    juce::Image loadSprite (const char* data, int size)
    {
        return juce::ImageCache::getFromMemory (data, size);
    }

    /** Owns the embedded DirectWrite/FreeType typeface and releases it cleanly during
        juce::shutdownJuce_GUI() via DeletedAtShutdown — NEVER during DLL_PROCESS_DETACH! */
    class LcdTypefaceHolder final : private juce::DeletedAtShutdown
    {
    public:
        static juce::Typeface::Ptr get()
        {
            const juce::ScopedLock sl (holderLock);
            if (instance == nullptr)
                instance = new LcdTypefaceHolder();
            return instance->typeface;
        }

    private:
        LcdTypefaceHolder()
            : typeface (juce::Typeface::createSystemTypefaceFor (
                  dmt_assets::lcd_font_ttf, dmt_assets::lcd_font_ttfSize))
        {
        }

        ~LcdTypefaceHolder() override
        {
            const juce::ScopedLock sl (holderLock);
            typeface = nullptr;
            if (instance == this)
                instance = nullptr;
        }

        juce::Typeface::Ptr typeface;
        static inline juce::CriticalSection holderLock;
        static inline LcdTypefaceHolder* instance = nullptr;
    };

    struct PopupTheme
    {
        juce::Colour bgTop;
        juce::Colour bgBot;
        juce::Colour border;
        juce::Colour text;
        juce::Colour highlightBg;
        juce::Colour highlightText;
        juce::Colour separator;
        float fontHeight = 13.5f;
        bool fontBold = true;
    };

    PopupTheme resolvePopupTheme (const juce::PopupMenu::Options& options)
    {
        if (auto* target = options.getTargetComponent())
        {
            const auto style = target->getProperties()["style"].toString();
            if (style == "amber")
                return { juce::Colour (0xfff2ba5c), juce::Colour (0xffd88d2c), juce::Colour (0xff3a220c),
                         juce::Colour (0xff1a130b), juce::Colour (0xff2b1c0e), juce::Colour (0xffffe5a6),
                         juce::Colour (0x443a220c), 12.5f, true };

            if (style == "keycap")
                return { juce::Colour (0xffddd6be), juce::Colour (0xffc6bea4), juce::Colour (0xff25251e),
                         juce::Colour (0xff1a1612), juce::Colour (0xff2a2922), juce::Colour (0xfff0ead6),
                         juce::Colour (0x4425251e), 12.5f, true };

            if (style == "paper")
                return { juce::Colour (0xffd5ceb8), juce::Colour (0xffbcb49c), juce::Colour (0xff1f211c),
                         juce::Colour (0xff1a1612), juce::Colour (0xff262822), juce::Colour (0xffebe5d0),
                         juce::Colour (0x44242620), 14.0f, true };
        }

        // Default (PianoRoll CRT right-click menu)
        return { juce::Colour (0xff141c26), juce::Colour (0xff0e141c), juce::Colour (0xff315e62),
                 juce::Colour (0xff9cf2e6), juce::Colour (0xff235254), juce::Colours::white,
                 juce::Colour (0x55315e62), 13.5f, false };
    }

    juce::Typeface::Ptr getEmbeddedLcdTypeface()
    {
        return LcdTypefaceHolder::get();
    }

    // 7-segment bitmask: bit0=A(top), bit1=B(TR), bit2=C(BR), bit3=D(bot), bit4=E(BL), bit5=F(TL), bit6=G(mid)
    uint8_t sevenSegMask (juce::juce_wchar ch) noexcept
    {
        switch (ch)
        {
            case '0': return 0b0111111;
            case '1': return 0b0000110;
            case '2': return 0b1011011;
            case '3': return 0b1001111;
            case '4': return 0b1100110;
            case '5': return 0b1101101;
            case '6': return 0b1111101;
            case '7': return 0b0000111;
            case '8': return 0b1111111;
            case '9': return 0b1101111;
            case '-': return 0b1000000;
            case '+': return 0b1000000; // handled specially if needed
            default:  return 0;
        }
    }

    void drawSevenSegDigit (juce::Graphics& g, juce::Rectangle<float> r, uint8_t mask,
                            juce::Colour litCol, juce::Colour dimCol)
    {
        const float x = r.getX();
        const float y = r.getY();
        const float w = r.getWidth();
        const float h = r.getHeight();
        const float t = juce::jmax (1.4f, juce::jmin (w * 0.20f, h * 0.12f));
        const float midY = y + h * 0.5f;

        auto drawH = [&] (float yy, bool on)
        {
            juce::Path p;
            const float x0 = x + t * 0.6f, x1 = x + w - t * 0.6f;
            const float ht = t * 0.5f;
            p.startNewSubPath (x0, yy);
            p.lineTo (x0 + ht, yy - ht);
            p.lineTo (x1 - ht, yy - ht);
            p.lineTo (x1, yy);
            p.lineTo (x1 - ht, yy + ht);
            p.lineTo (x0 + ht, yy + ht);
            p.closeSubPath();
            if (on)
            {
                g.setColour (litCol.withAlpha (0.30f));
                g.strokePath (p, juce::PathStrokeType (1.8f));
                g.setColour (litCol);
            }
            else
            {
                g.setColour (dimCol);
            }
            g.fillPath (p);
        };

        auto drawV = [&] (float xx, float y0, float y1, bool on)
        {
            juce::Path p;
            const float ht = t * 0.5f;
            const float ya = y0 + t * 0.45f, yb = y1 - t * 0.45f;
            p.startNewSubPath (xx, ya);
            p.lineTo (xx + ht, ya + ht);
            p.lineTo (xx + ht, yb - ht);
            p.lineTo (xx, yb);
            p.lineTo (xx - ht, yb - ht);
            p.lineTo (xx - ht, ya + ht);
            p.closeSubPath();
            if (on)
            {
                g.setColour (litCol.withAlpha (0.30f));
                g.strokePath (p, juce::PathStrokeType (1.8f));
                g.setColour (litCol);
            }
            else
            {
                g.setColour (dimCol);
            }
            g.fillPath (p);
        };

        drawH (y + t * 0.5f,          (mask & 0b0000001) != 0); // A
        drawV (x + w - t * 0.5f, y, midY, (mask & 0b0000010) != 0); // B
        drawV (x + w - t * 0.5f, midY, y + h, (mask & 0b0000100) != 0); // C
        drawH (y + h - t * 0.5f,      (mask & 0b0001000) != 0); // D
        drawV (x + t * 0.5f, midY, y + h, (mask & 0b0010000) != 0); // E
        drawV (x + t * 0.5f, y, midY,     (mask & 0b0100000) != 0); // F
        drawH (midY,                  (mask & 0b1000000) != 0); // G
    }
}

juce::Font HardwareLookAndFeel::makeLcdFont (float height, bool bold)
{
    auto tf = getEmbeddedLcdTypeface();
    if (tf != nullptr)
        return juce::Font (juce::FontOptions (tf).withHeight (height));

    return juce::Font (juce::FontOptions (juce::Font::getDefaultMonospacedFontName(),
                                          height, bold ? juce::Font::bold : juce::Font::plain));
}

HardwareLookAndFeel::HardwareLookAndFeel()
{
    setColourScheme (juce::LookAndFeel_V4::getDarkColourScheme());

    knobStrip   = loadSprite (dmt_assets::knob_black_strip_png, dmt_assets::knob_black_strip_pngSize);
    btnAmberOff = loadSprite (dmt_assets::btn_amber_off_png,    dmt_assets::btn_amber_off_pngSize);
    btnAmberOn  = loadSprite (dmt_assets::btn_amber_on_png,     dmt_assets::btn_amber_on_pngSize);
    btnCreamOff = loadSprite (dmt_assets::btn_cream_off_png,    dmt_assets::btn_cream_off_pngSize);
    btnMetalOff = loadSprite (dmt_assets::btn_metal_off_png,    dmt_assets::btn_metal_off_pngSize);
    btnMetalOn  = loadSprite (dmt_assets::btn_metal_on_png,     dmt_assets::btn_metal_on_pngSize);

    setColour (juce::ResizableWindow::backgroundColourId, juce::Colour (0xff1a1c19));
    setColour (juce::PopupMenu::backgroundColourId, juce::Colour (0xff14191e));
    setColour (juce::PopupMenu::textColourId, juce::Colour (0xff9cf2e6));
    setColour (juce::PopupMenu::highlightedBackgroundColourId, juce::Colour (0xff235254));
    setColour (juce::PopupMenu::highlightedTextColourId, juce::Colours::white);

    setColour (juce::ComboBox::backgroundColourId, juce::Colour (0xffcdc6b0));
    setColour (juce::ComboBox::textColourId, juce::Colour (0xff1d1e19));
    setColour (juce::ComboBox::outlineColourId, juce::Colour (0xff242620));
    setColour (juce::ComboBox::arrowColourId, juce::Colour (0xff3a3b33));

    setColour (juce::TextButton::buttonColourId, juce::Colour (0xffc9c5b8));
    setColour (juce::TextButton::buttonOnColourId, juce::Colour (0xfff05b38));
    setColour (juce::TextButton::textColourOffId, juce::Colour (0xff1b1c18));
    setColour (juce::TextButton::textColourOnId, juce::Colours::white);
}

HardwareLookAndFeel::~HardwareLookAndFeel() = default;

const juce::Image& HardwareLookAndFeel::getBtnSprite (const juce::String& name) const noexcept
{
    if (name == "amber_on")  return btnAmberOn;
    if (name == "amber_off") return btnAmberOff;
    if (name == "cream")     return btnCreamOff;
    if (name == "metal_on")  return btnMetalOn;
    return btnMetalOff;
}

void HardwareLookAndFeel::drawRotarySlider (juce::Graphics& g, int x, int y, int width, int height,
                                            float sliderPos, float, float, juce::Slider&)
{
    const auto bounds = juce::Rectangle<float> ((float) x, (float) y, (float) width, (float) height).reduced (1.0f);
    const float diam = juce::jmin (bounds.getWidth(), bounds.getHeight());
    const float cx = bounds.getCentreX();
    const float cy = bounds.getCentreY();

    // Fixed bottom-right contact shadow matching the fixed top-left specular highlight on the filmstrip
    const float shadowR = diam * 0.46f;
    g.setColour (juce::Colours::black.withAlpha (0.50f));
    g.fillEllipse (cx - shadowR + 2.0f, cy - shadowR + 3.4f, shadowR * 2.0f, shadowR * 2.0f);

    if (knobStrip.isValid() && knobStrip.getWidth() > 0)
    {
        const int frameSize = knobStrip.getWidth();
        const int numFrames = juce::jmax (1, knobStrip.getHeight() / frameSize);
        const int frameIdx = juce::jlimit (0, numFrames - 1,
                                           (int) std::lround (juce::jlimit (0.0f, 1.0f, sliderPos) * (float) (numFrames - 1)));

        const auto dst = juce::Rectangle<float> (diam, diam).withCentre ({ cx, cy });
        g.setOpacity (1.0f);
        g.setImageResamplingQuality (juce::Graphics::highResamplingQuality);
        g.drawImage (knobStrip,
                     (int) std::lround (dst.getX()), (int) std::lround (dst.getY()),
                     (int) std::lround (dst.getWidth()), (int) std::lround (dst.getHeight()),
                     0, frameIdx * frameSize, frameSize, frameSize);
    }
}

void drawNineSliceImage (juce::Graphics& g, const juce::Image& img,
                         juce::Rectangle<float> dst, float srcBorderFrac = 0.22f)
{
    if (! img.isValid() || dst.isEmpty())
        return;

    const int iw = img.getWidth();
    const int ih = img.getHeight();
    const int sb = juce::jmax (4, (int) std::lround (juce::jmin (iw, ih) * srcBorderFrac));
    const float db = juce::jmin (dst.getWidth() * 0.30f, dst.getHeight() * 0.30f, (float) sb * 0.45f);

    const int sx[4] = { 0, sb, iw - sb, iw };
    const int sy[4] = { 0, sb, ih - sb, ih };
    const float dx[4] = { dst.getX(), dst.getX() + db, dst.getRight() - db, dst.getRight() };
    const float dy[4] = { dst.getY(), dst.getY() + db, dst.getBottom() - db, dst.getBottom() };

    g.setOpacity (1.0f);
    g.setImageResamplingQuality (juce::Graphics::highResamplingQuality);

    for (int row = 0; row < 3; ++row)
    {
        for (int col = 0; col < 3; ++col)
        {
            const int sw = sx[col + 1] - sx[col];
            const int sh = sy[row + 1] - sy[row];
            const float dw = dx[col + 1] - dx[col];
            const float dh = dy[row + 1] - dy[row];
            if (sw > 0 && sh > 0 && dw > 0.25f && dh > 0.25f)
            {
                g.drawImage (img,
                             (int) std::floor (dx[col]), (int) std::floor (dy[row]),
                             (int) std::ceil (dx[col + 1]) - (int) std::floor (dx[col]),
                             (int) std::ceil (dy[row + 1]) - (int) std::floor (dy[row]),
                             sx[col], sy[row], sw, sh);
            }
        }
    }
}

void HardwareLookAndFeel::drawButtonBackground (juce::Graphics& g, juce::Button& button,
                                                const juce::Colour&,
                                                bool highlighted, bool down)
{
    auto r = button.getLocalBounds().toFloat();
    if (down)
        r = r.translated (0.0f, 0.8f);

    if (button.getProperties()["style"].toString() == "crt_mini")
    {
        auto b = r.reduced (0.5f);
        g.setColour (highlighted ? juce::Colour (0xff1c2b35) : juce::Colour (0xff121922));
        g.fillRoundedRectangle (b, 2.5f);
        g.setColour (highlighted ? juce::Colour (0xff49c9bd) : juce::Colour (0xff2c454e));
        g.drawRoundedRectangle (b, 2.5f, 1.0f);
        return;
    }

    const bool isOn = button.getToggleState();
    const auto& img = getBtnSprite (isOn ? "metal_on" : "metal_off");

    if (img.isValid())
    {
        drawNineSliceImage (g, img, r, 0.22f);

        if (highlighted && ! isOn)
        {
            g.setColour (juce::Colours::white.withAlpha (0.09f));
            g.fillRoundedRectangle (r.reduced (3.0f), 2.5f);
        }
    }
}

void HardwareLookAndFeel::drawButtonText (juce::Graphics& g, juce::TextButton& button,
                                          bool highlighted, bool down)
{
    if (button.getProperties()["style"].toString() == "crt_mini")
    {
        g.setFont (makeLcdFont (10.5f, true));
        auto r = button.getLocalBounds().reduced (2, 0);
        if (down) r.translate (0, 1);
        g.setColour (highlighted ? juce::Colour (0xff9cf2e6) : juce::Colour (0xff7da4a6));
        g.drawText (button.getButtonText(), r, juce::Justification::centred, false);
        return;
    }

    const bool isOn = button.getToggleState();
    g.setFont (makeLcdFont (juce::jlimit (10.0f, 12.5f, (float) button.getHeight() * 0.50f), true));
    auto r = button.getLocalBounds().reduced (6, 2);
    if (down) r.translate (0, 1);

    // Subtle text drop shadow for crisp legibility over the metallic/glowing keycap
    g.setColour (juce::Colours::black.withAlpha (0.65f));
    g.drawText (button.getButtonText(), r.translated (0, 1), juce::Justification::centred, false);
    g.setColour (isOn ? juce::Colours::white : juce::Colour (0xffebe6d6));
    g.drawText (button.getButtonText(), r, juce::Justification::centred, false);
}

void HardwareLookAndFeel::drawComboBox (juce::Graphics& g, int width, int height, bool isButtonDown,
                                        int, int, int, int, juce::ComboBox& box)
{
    auto r = juce::Rectangle<float> (0.0f, 0.0f, (float) width, (float) height);
    if (isButtonDown)
        r = r.translated (0.0f, 0.5f);

    const auto style = box.getProperties()["style"].toString();

    if (style == "amber" || style == "keycap")
    {
        const auto& img = getBtnSprite (style == "amber" ? "amber_on" : "cream");
        if (img.isValid())
            drawNineSliceImage (g, img, r, 0.22f);
        return;
    }

    // Aged LCD / paper display window for VOICE & PRESETS
    g.setColour (juce::Colour (0xff171915));
    g.fillRoundedRectangle (r, 3.0f);
    auto inner = r.reduced (1.5f);

    juce::ColourGradient grad (juce::Colour (0xffd5ceb8), inner.getX(), inner.getY(),
                               juce::Colour (0xffbcb49c), inner.getX(), inner.getBottom(), false);
    g.setGradientFill (grad);
    g.fillRoundedRectangle (inner, 2.0f);

    g.setColour (juce::Colours::black.withAlpha (0.28f));
    g.fillRect (inner.getX(), inner.getY(), inner.getWidth(), 2.2f);

    const float aw = 6.0f, ah = 3.5f;
    const float ax = inner.getRight() - 9.0f;
    const float ay = inner.getCentreY() - ah * 0.5f;
    juce::Path p;
    p.addTriangle (ax, ay, ax + aw, ay, ax + aw * 0.5f, ay + ah);
    g.setColour (juce::Colour (0xff262822).withAlpha (0.75f));
    g.fillPath (p);
}

juce::Font HardwareLookAndFeel::getComboBoxFont (juce::ComboBox& box)
{
    const auto style = box.getProperties()["style"].toString();
    const bool compactKey = (style == "amber" || style == "keycap");
    const float fs = compactKey ? juce::jlimit (9.5f, 11.2f, (float) box.getHeight() * 0.42f)
                                : juce::jlimit (12.5f, 14.5f, (float) box.getHeight() * 0.56f);
    return makeLcdFont (fs, true);
}

void HardwareLookAndFeel::positionComboBoxText (juce::ComboBox& box, juce::Label& label)
{
    const auto style = box.getProperties()["style"].toString();
    const bool compactKey = (style == "amber" || style == "keycap");
    if (compactKey)
    {
        label.setBounds (5, 1, box.getWidth() - 10, box.getHeight() - 2);
        label.setJustificationType (juce::Justification::centred);
        label.setBorderSize (juce::BorderSize<int> (0, 1, 0, 1));
    }
    else
    {
        label.setBounds (6, 1, box.getWidth() - 18, box.getHeight() - 2);
        label.setJustificationType (juce::Justification::centredLeft);
        label.setBorderSize (juce::BorderSize<int> (0, 2, 0, 2));
    }
    label.setFont (getComboBoxFont (box));
    label.setColour (juce::Label::textColourId, juce::Colour (0xff1a1612));
}

void HardwareLookAndFeel::drawComboBoxTextWhenNothingSelected (juce::Graphics& g, juce::ComboBox& box,
                                                                juce::Label& label)
{
    g.setColour (juce::Colour (0xff1a1612).withAlpha (0.68f));
    g.setFont (getComboBoxFont (box));
    auto textArea = label.getBorderSize().subtractedFrom (label.getBounds());
    g.drawFittedText (box.getTextWhenNothingSelected(), textArea,
                      label.getJustificationType(), 1, 0.85f);
}

juce::Font HardwareLookAndFeel::getPopupMenuFont()
{
    return makeLcdFont (13.5f, true);
}

void HardwareLookAndFeel::drawPopupMenuBackground (juce::Graphics& g, int width, int height)
{
    g.fillAll (juce::Colour (0xff121820));
    g.setColour (juce::Colour (0xff315e62));
    g.drawRect (0, 0, width, height, 1);
}

void HardwareLookAndFeel::drawPopupMenuBackgroundWithOptions (juce::Graphics& g, int width, int height,
                                                              const juce::PopupMenu::Options& options)
{
    const auto theme = resolvePopupTheme (options);
    juce::ColourGradient grad (theme.bgTop, 0.0f, 0.0f, theme.bgBot, 0.0f, (float) height, false);
    g.setGradientFill (grad);
    g.fillRect (0, 0, width, height);

    g.setColour (theme.border);
    g.drawRect (0, 0, width, height, 1);
}

void HardwareLookAndFeel::drawPopupMenuItemWithOptions (juce::Graphics& g, const juce::Rectangle<int>& area,
                                                        bool isHighlighted, const juce::PopupMenu::Item& item,
                                                        const juce::PopupMenu::Options& options)
{
    const auto theme = resolvePopupTheme (options);

    if (item.isSeparator)
    {
        auto r = area.reduced (6, 0).removeFromTop (area.getHeight() / 2);
        g.setColour (theme.separator);
        g.fillRect (r.removeFromBottom (1));
        return;
    }

    auto r = area.reduced (2, 1);
    const bool active = item.isEnabled;

    if (isHighlighted && active)
    {
        g.setColour (theme.highlightBg);
        g.fillRoundedRectangle (r.toFloat(), 2.0f);
        g.setColour (theme.highlightText);
    }
    else
    {
        g.setColour (active ? theme.text : theme.text.withAlpha (0.45f));
    }

    auto font = makeLcdFont (theme.fontHeight, theme.fontBold);
    if (auto* cb = dynamic_cast<juce::ComboBox*> (options.getTargetComponent()))
        font = getComboBoxFont (*cb);
    g.setFont (font);

    auto textArea = r.reduced (6, 0);

    // Subtle checkmark dot for currently selected item
    const int tickW = 12;
    auto tickArea = textArea.removeFromLeft (tickW);
    if (item.isTicked)
    {
        const float dot = 4.5f;
        g.fillEllipse ((float) tickArea.getCentreX() - dot * 0.5f,
                       (float) tickArea.getCentreY() - dot * 0.5f, dot, dot);
    }

    if (item.subMenu != nullptr)
    {
        auto arrowZone = textArea.removeFromRight (12).toFloat();
        juce::Path p;
        p.addTriangle (arrowZone.getX() + 3.0f, arrowZone.getCentreY() - 3.5f,
                       arrowZone.getX() + 3.0f, arrowZone.getCentreY() + 3.5f,
                       arrowZone.getRight() - 2.0f, arrowZone.getCentreY());
        g.fillPath (p);
    }

    g.drawFittedText (item.text, textArea, juce::Justification::centredLeft, 1, 0.85f);
}

void HardwareLookAndFeel::drawDymoLabel (juce::Graphics& g, juce::Rectangle<float> bounds,
                                         const juce::String& text, float angleRadians,
                                         float fontSize)
{
    juce::Graphics::ScopedSaveState ss (g);
    if (std::abs (angleRadians) > 1.0e-4f)
        g.addTransform (juce::AffineTransform::rotation (angleRadians, bounds.getCentreX(), bounds.getCentreY()));

    g.setColour (juce::Colours::black.withAlpha (0.45f));
    g.fillRoundedRectangle (bounds.translated (1.0f, 1.5f), 1.5f);

    juce::ColourGradient tapeGrad (juce::Colour (0xff262825), bounds.getX(), bounds.getY(),
                                   juce::Colour (0xff141513), bounds.getX(), bounds.getBottom(), false);
    g.setGradientFill (tapeGrad);
    g.fillRoundedRectangle (bounds, 1.5f);

    g.setColour (juce::Colours::white.withAlpha (0.14f));
    g.drawLine (bounds.getX() + 1.5f, bounds.getY() + 0.7f, bounds.getRight() - 1.5f, bounds.getY() + 0.7f, 0.8f);

    g.setFont (juce::Font (juce::FontOptions (fontSize).withStyle ("Bold")));
    g.setColour (juce::Colours::black.withAlpha (0.7f));
    g.drawText (text, bounds.translated (0.0f, 0.7f), juce::Justification::centred, false);
    g.setColour (juce::Colour (0xffe8e4d4));
    g.drawText (text, bounds, juce::Justification::centred, false);
}

void HardwareLookAndFeel::drawLedReadout (juce::Graphics& g, juce::Rectangle<float> bounds,
                                          const juce::String& text, float)
{
    // Metallic cutout frame
    g.setColour (juce::Colour (0xff363930));
    g.fillRoundedRectangle (bounds.expanded (1.0f), 2.5f);

    // Dark red-tinted acrylic LED window
    juce::ColourGradient bg (juce::Colour (0xff120705), bounds.getX(), bounds.getY(),
                             juce::Colour (0xff230e09), bounds.getX(), bounds.getBottom(), false);
    g.setGradientFill (bg);
    g.fillRoundedRectangle (bounds, 2.0f);

    g.setColour (juce::Colour (0xffff4818).withAlpha (0.10f));
    g.fillRoundedRectangle (bounds.reduced (1.5f), 1.5f);

    // True vector 7-segment LCD/LED rendering!
    const auto litCol = juce::Colour (0xffff7b3d);
    const auto dimCol = juce::Colour (0xff3f150c).withAlpha (0.55f);

    // Count visible character cells (decimal '.' shares spacing with previous digit)
    std::vector<std::pair<juce::juce_wchar, bool>> cells;
    for (int i = 0; i < text.length(); ++i)
    {
        const auto ch = text[i];
        if (ch == '.' && ! cells.empty())
            cells.back().second = true;
        else if (ch != '+') // omit leading '+' on 7-seg (show '-' for negatives)
            cells.push_back ({ ch, false });
    }

    const int numCells = juce::jmax (1, (int) cells.size());
    const auto inner = bounds.reduced (5.0f, 4.0f);
    const float cellH = inner.getHeight();
    const float maxCellW = cellH * 0.56f;
    const float gap = 3.0f;
    const float cellW = juce::jmin (maxCellW, (inner.getWidth() - gap * (float) (numCells - 1)) / (float) numCells);
    const float totalW = cellW * (float) numCells + gap * (float) (numCells - 1);
    float curX = inner.getCentreX() - totalW * 0.5f;

    for (const auto& cell : cells)
    {
        const juce::Rectangle<float> cr (curX, inner.getY(), cellW, cellH);
        const auto ch = cell.first;
        if (ch == '%')
        {
            g.setFont (makeLcdFont (cellH * 0.92f, true));
            g.setColour (litCol);
            g.drawText ("%", cr, juce::Justification::centred, false);
        }
        else
        {
            drawSevenSegDigit (g, cr, sevenSegMask (ch), litCol, dimCol);
        }

        if (cell.second)
        {
            const float dotR = 1.6f;
            const float dx = cr.getRight() + gap * 0.45f;
            const float dy = cr.getBottom() - dotR;
            g.setColour (litCol.withAlpha (0.4f));
            g.fillEllipse (dx - dotR * 1.6f, dy - dotR * 1.6f, dotR * 3.2f, dotR * 3.2f);
            g.setColour (litCol);
            g.fillEllipse (dx - dotR, dy - dotR, dotR * 2.0f, dotR * 2.0f);
        }

        curX += cellW + gap;
    }

    // Subtle top acrylic glass glint
    g.setColour (juce::Colours::white.withAlpha (0.10f));
    g.fillRect (bounds.getX() + 1.0f, bounds.getY() + 1.0f, bounds.getWidth() - 2.0f, 2.0f);
}

void HardwareLookAndFeel::drawAnalogVuMeter (juce::Graphics& g, juce::Rectangle<float> dialBounds,
                                             float normalizedLevel)
{
    juce::Graphics::ScopedSaveState ss (g);
    g.reduceClipRegion (dialBounds.toNearestInt());

    const float cx = dialBounds.getCentreX();
    const float pivotY = dialBounds.getBottom() + dialBounds.getHeight() * 0.72f;
    const float arcR = dialBounds.getHeight() * 1.42f;

    const float minAng = -0.68f;
    const float maxAng = +0.68f;
    const float zeroAng = +0.26f;

    juce::Path blackArc;
    blackArc.addCentredArc (cx, pivotY, arcR, arcR, 0.0f, minAng, zeroAng, true);
    g.setColour (juce::Colour (0xff2c2922));
    g.strokePath (blackArc, juce::PathStrokeType (1.0f));

    juce::Path redArc;
    redArc.addCentredArc (cx, pivotY, arcR, arcR, 0.0f, zeroAng, maxAng, true);
    g.setColour (juce::Colour (0xffbd2e22));
    g.strokePath (redArc, juce::PathStrokeType (1.5f));

    for (int i = 0; i <= 10; ++i)
    {
        const float f = (float) i / 10.0f;
        const float a = minAng + f * (maxAng - minAng) - juce::MathConstants<float>::halfPi;
        const float r0 = arcR - 2.5f;
        const float r1 = arcR + ((i % 2 == 0) ? 2.5f : 1.2f);
        g.setColour (f > 0.68f ? juce::Colour (0xffbd2e22) : juce::Colour (0xff2b2821));
        g.drawLine (cx + std::cos (a) * r0, pivotY + std::sin (a) * r0,
                    cx + std::cos (a) * r1, pivotY + std::sin (a) * r1, 0.85f);
    }

    g.setColour (juce::Colour (0xff3a352b));
    g.setFont (juce::Font (juce::FontOptions (7.5f).withStyle ("Bold")));
    g.drawText ("VU", dialBounds.withTop (dialBounds.getCentreY() - 1.0f), juce::Justification::centred, false);

    const float clamped = juce::jlimit (0.0f, 1.0f, normalizedLevel);
    const float needleAng = minAng + clamped * (maxAng - minAng) - juce::MathConstants<float>::halfPi;
    const float nx = cx + std::cos (needleAng) * (arcR + 3.0f);
    const float ny = pivotY + std::sin (needleAng) * (arcR + 3.0f);

    g.setColour (juce::Colours::black.withAlpha (0.28f));
    g.drawLine (cx + 1.0f, pivotY, nx + 1.0f, ny + 1.0f, 1.3f);
    g.setColour (juce::Colour (0xff1a1614));
    g.drawLine (cx, pivotY, nx, ny, 1.15f);

    juce::ColourGradient sheen (juce::Colours::white.withAlpha (0.22f), dialBounds.getX(), dialBounds.getY(),
                                juce::Colours::transparentWhite, dialBounds.getRight(), dialBounds.getBottom(), false);
    g.setGradientFill (sheen);
    g.fillRect (dialBounds);
}

} // namespace dmt
