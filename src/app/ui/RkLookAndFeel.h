// RK-1200 — Copyright (C) 2026 voyagersquare. Licensed under the GNU AGPL v3 (see LICENSE).
#pragma once

#include <juce_gui_basics/juce_gui_basics.h>

namespace rk
{
/** Application-wide look: dark panel colours and large, readable text in menus, dialogs,
    the step editor and the audio settings. */
class RkLookAndFeel : public juce::LookAndFeel_V4
{
public:
    static constexpr float kTextScale = 2.0f;   ///< relative to JUCE's default sizes
    static constexpr int kMenuBarHeight = 44;
    static constexpr int kItemHeight = 44;      ///< rows in dialogs and the settings panel

    RkLookAndFeel()
    {
        setColourScheme (LookAndFeel_V4::getDarkColourScheme());
        setColour (juce::ResizableWindow::backgroundColourId, juce::Colour (0xff2a2d30));
        setColour (juce::PopupMenu::backgroundColourId, juce::Colour (0xff2a2d30));
        setColour (juce::PopupMenu::highlightedBackgroundColourId, juce::Colour (0xff3f78c4));
    }

    static juce::Font font (float height, bool bold = false)
    {
        return juce::Font (juce::FontOptions (height, bold ? juce::Font::bold : juce::Font::plain));
    }

    juce::Font getPopupMenuFont() override { return font (15.0f * kTextScale * 0.9f * 0.8f); }

    juce::Font getMenuBarFont (juce::MenuBarComponent& bar, int, const juce::String&) override
    {
        return font ((float) bar.getHeight() * 0.62f);
    }

    juce::Font getAlertWindowTitleFont() override { return font (17.0f * kTextScale, true); }
    juce::Font getAlertWindowMessageFont() override { return font (14.0f * kTextScale); }
    juce::Font getAlertWindowFont() override { return font (13.0f * kTextScale); }

    juce::Font getTextButtonFont (juce::TextButton&, int buttonHeight) override
    {
        return font (juce::jmin (15.0f * kTextScale, (float) buttonHeight * 0.6f));
    }

    juce::Font getLabelFont (juce::Label& label) override
    {
        auto f = label.getFont();
        return f.getHeight() < 15.0f * kTextScale ? f.withHeight (juce::jmax (f.getHeight(), 14.0f * kTextScale)) : f;
    }

    juce::Font getComboBoxFont (juce::ComboBox& box) override
    {
        return font (juce::jmin (15.0f * kTextScale, (float) box.getHeight() * 0.7f));
    }

    juce::Font getSliderPopupFont (juce::Slider&) override { return font (14.0f * kTextScale); }

    void drawToggleButton (juce::Graphics& g, juce::ToggleButton& button, bool highlighted, bool down) override
    {
        const float fontSize = juce::jmin (14.0f * kTextScale, (float) button.getHeight() * 0.6f);
        const float tick = fontSize * 1.1f;
        drawTickBox (g, button, 4.0f, ((float) button.getHeight() - tick) * 0.5f, tick, tick,
                     button.getToggleState(), button.isEnabled(), highlighted, down);
        g.setColour (button.findColour (juce::ToggleButton::textColourId));
        g.setFont (font (fontSize));
        if (! button.isEnabled())
            g.setOpacity (0.5f);
        g.drawFittedText (button.getButtonText(),
                          button.getLocalBounds().withTrimmedLeft (juce::roundToInt (tick) + 12).withTrimmedRight (2),
                          juce::Justification::centredLeft, 1);
    }

    void getIdealPopupMenuItemSize (const juce::String& text, bool isSeparator, int standardHeight,
                                    int& idealWidth, int& idealHeight) override
    {
        LookAndFeel_V4::getIdealPopupMenuItemSize (text, isSeparator, standardHeight, idealWidth, idealHeight);
        if (! isSeparator)
            idealHeight = juce::jmax (idealHeight, (int) (getPopupMenuFont().getHeight() * 1.5f));
    }
};

} // namespace rk
