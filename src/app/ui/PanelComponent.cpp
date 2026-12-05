// RK-1200 — Copyright (C) 2026 voyagersquare. Licensed under the GNU AGPL v3 (see LICENSE).
#include "PanelComponent.h"

#include "LcdFont.h"

namespace rk
{
namespace
{
const juce::Colour kBackdrop (0xff1c1e20);
const juce::Colour kLcdInk (0xfff2f4f5); // white dots on the black display

bool isAudioFile (const juce::String& path)
{
    return juce::File (path).hasFileExtension ("wav;aif;aiff;flac;ogg");
}

bool isProjectFile (const juce::String& path)
{
    return juce::File (path).hasFileExtension (ProjectIO::kFileExtension);
}

/** Computer keyboard → panel control. */
juce::String buttonForKey (const juce::KeyPress& key)
{
    const auto code = key.getKeyCode();
    const auto c = juce::CharacterFunctions::toLowerCase (key.getTextCharacter());

    static const juce::String padKeys = "asdfghjk";
    if (const int i = padKeys.indexOfChar (c); i >= 0 && ! key.getModifiers().isCommandDown())
        return "pad" + juce::String (i + 1);

    if (c >= '0' && c <= '9')
        return "key" + juce::String::charToString (c);
    if (code >= juce::KeyPress::numberPad0 && code <= juce::KeyPress::numberPad9)
        return "key" + juce::String (code - juce::KeyPress::numberPad0);

    // The numeric keypad with Num Lock off sends navigation keys: map them back to digits
    // (4 and 6 then arrive as ◀ ▶, which is what those keys do anyway).
    if (code == juce::KeyPress::insertKey)     return "key0";
    if (code == juce::KeyPress::endKey)        return "key1";
    if (code == juce::KeyPress::downKey)       return "key2";
    if (code == juce::KeyPress::pageDownKey)   return "key3";
    if (code == juce::KeyPress::homeKey)       return "key7";
    if (code == juce::KeyPress::upKey)         return "key8";
    if (code == juce::KeyPress::pageUpKey)     return "key9";
    if (code == juce::KeyPress::numberPadAdd || c == '+')      return "right";
    if (code == juce::KeyPress::numberPadSubtract || c == '-') return "left";

    if (code == juce::KeyPress::spaceKey)      return "runStop";
    if (code == juce::KeyPress::returnKey)     return "enter";
    if (code == juce::KeyPress::leftKey)       return "left";
    if (code == juce::KeyPress::rightKey)      return "right";
    if (c == 'z') return "record";
    if (c == 'x') return "tapRepeat";
    if (c == 'b') return "bank";
    if (c == 't') return "tempo";
    if (c == 'v') return "perfMode";
    if (c == 'm') return "mixer";
    return {};
}
} // namespace

PanelComponent::PanelComponent (Controller& controller)
    : ctl (controller), layout (PanelLayout::loadEmbedded())
{
    setOpaque (true);
    setWantsKeyboardFocus (true);
    startTimerHz (60);
}

PanelComponent::~PanelComponent() = default;

// ---------------------------------------------------------------------------
// Geometry
// ---------------------------------------------------------------------------

juce::Rectangle<float> PanelComponent::panelArea() const
{
    const auto bounds = getLocalBounds().toFloat();
    const float aspect = aspectRatio();
    auto w = bounds.getWidth(), h = bounds.getHeight();
    if (w / h > aspect)
        w = h * aspect;
    else
        h = w / aspect;
    return juce::Rectangle<float> (w, h).withCentre (bounds.getCentre());
}

float PanelComponent::scale() const
{
    return panelArea().getWidth() / layout.width;
}

juce::Point<float> PanelComponent::toDesign (juce::Point<float> screen) const
{
    const auto area = panelArea();
    return (screen - area.getTopLeft()) / scale();
}

juce::Rectangle<float> PanelComponent::toScreen (juce::Rectangle<float> design) const
{
    const auto area = panelArea();
    const float s = scale();
    return { area.getX() + design.getX() * s, area.getY() + design.getY() * s,
             design.getWidth() * s, design.getHeight() * s };
}

PanelComponent::Hit PanelComponent::hitTestDesign (juce::Point<float> p) const
{
    for (const auto& k : layout.knobs)
        if (p.getDistanceFrom (k.centre) <= k.size * 0.6f)
            return { Hit::Kind::Knob, k.id, -1 };

    for (int i = 0; i < layout.faderX.size(); ++i)
    {
        const auto r = juce::Rectangle<float>::leftTopRightBottom (layout.faderX[i] - layout.capWidth * 0.55f,
                                                                    layout.faderTop - layout.capHeight,
                                                                    layout.faderX[i] + layout.capWidth * 0.55f,
                                                                    layout.faderBottom + layout.capHeight);
        if (r.contains (p))
            return { Hit::Kind::Fader, {}, i };
    }

    for (const auto& b : layout.buttons)
        if (b.bounds().expanded (b.size * 0.12f).contains (p))
            return { Hit::Kind::Button, b.id, -1 };

    return {};
}

int PanelComponent::padIndexFromId (const juce::String& id) const
{
    return id.startsWith ("pad") ? id.getTrailingIntValue() - 1 : -1;
}

float PanelComponent::faderValueAt (float designY) const
{
    return juce::jlimit (0.0f, 1.0f, (layout.faderBottom - designY) / (layout.faderBottom - layout.faderTop));
}

// ---------------------------------------------------------------------------
// Painting
// ---------------------------------------------------------------------------

void PanelComponent::drawLayerRegion (juce::Graphics& g, const juce::Image& img, juce::Rectangle<float> design) const
{
    if (! img.isValid())
        return;
    const float ppu = (float) img.getWidth() / layout.width;
    const auto src = (design * ppu).getSmallestIntegerContainer().getIntersection (img.getBounds());
    const auto dst = toScreen (src.toFloat() / ppu);
    g.drawImage (img, (int) std::round (dst.getX()), (int) std::round (dst.getY()),
                 (int) std::round (dst.getWidth()), (int) std::round (dst.getHeight()),
                 src.getX(), src.getY(), src.getWidth(), src.getHeight());
}

void PanelComponent::paint (juce::Graphics& g)
{
    g.fillAll (kBackdrop);
    g.setImageResamplingQuality (juce::Graphics::highResamplingQuality);

    const auto area = panelArea();
    if (! layout.base.isValid())
    {
        g.setColour (juce::Colours::white);
        g.drawText ("Panel images missing", area, juce::Justification::centred);
        return;
    }

    g.drawImage (layout.base, area.getX(), area.getY(), area.getWidth(), area.getHeight(),
                 0, 0, layout.base.getWidth(), layout.base.getHeight());

    // Pushed-in buttons and pads come from the "pressed" render.
    std::set<juce::String> held (mouseHeld);
    for (const auto& [code, id] : keysHeld)
        held.insert (id);
    for (const auto& id : held)
    {
        if (const auto* b = layout.findButton (id))
        {
            juce::Graphics::ScopedSaveState saved (g); // keep the shading fill from leaking into later images
            drawLayerRegion (g, layout.pressed, b->bounds().expanded (b->size * 0.2f));

            // A sunken cap is shaded by the rim of its well. Seen from straight above that is
            // the only cue, so strengthen it a little (most visible on the black pads).
            const auto cap = toScreen (b->bounds());
            const float edge = cap.getWidth() * 0.16f;
            const juce::Colour shade = juce::Colours::black.withAlpha (b->style == "pad" ? 0.55f : 0.3f);
            g.setGradientFill ({ shade, cap.getX(), cap.getY(), shade.withAlpha (0.0f), cap.getX() + edge, cap.getY() + edge, false });
            g.fillRect (cap);
            g.setColour (juce::Colours::black.withAlpha (b->style == "pad" ? 0.18f : 0.08f));
            g.fillRect (cap.reduced (cap.getWidth() * 0.04f));
        }
    }

    g.setOpacity (1.0f);

    // Lit LEDs come from the "LEDs on" render.
    for (const auto& led : layout.leds)
        if (ctl.isLedOn (led.id))
            drawLayerRegion (g, layout.lit, juce::Rectangle<float> (18.0f, 18.0f).withCentre (led.centre));

    // Flash: far brighter than a lit LED, a red bloom with a hot centre.
    for (const auto& led : layout.leds)
        if (const float f = ctl.ledFlash (led.id); f > 0.0f)
        {
            juce::Graphics::ScopedSaveState saved (g);
            const auto c = toScreen (juce::Rectangle<float> (1.0f, 1.0f).withCentre (led.centre)).getCentre();
            const float r = 46.0f * scale();
            g.setGradientFill (juce::ColourGradient (juce::Colour (0xffff2a12).withAlpha (f), c.x, c.y,
                                                     juce::Colour (0xffff1a00).withAlpha (0.0f), c.x + r, c.y, true));
            g.fillEllipse (juce::Rectangle<float> (r * 2.0f, r * 2.0f).withCentre (c));
            const float core = 8.5f * scale();
            g.setGradientFill (juce::ColourGradient (juce::Colour (0xffffe6d8).withAlpha (f), c.x, c.y,
                                                     juce::Colour (0xffff3a20).withAlpha (0.9f * f), c.x + core, c.y, true));
            g.fillEllipse (juce::Rectangle<float> (core * 2.0f, core * 2.0f).withCentre (c));
        }

    // File drop target highlight.
    if (dropPad >= 0)
        if (const auto* b = layout.findButton ("pad" + juce::String (dropPad + 1)))
        {
            g.setColour (juce::Colour (0xff46bff7).withAlpha (0.8f));
            g.drawRoundedRectangle (toScreen (b->bounds().expanded (6.0f)), 4.0f * scale(), 2.5f);
        }

    // Fader caps.
    if (layout.faderCap.isValid())
    {
        for (int i = 0; i < layout.faderX.size(); ++i)
        {
            const float v = ctl.faderValue (i);
            const float y = layout.faderBottom - v * (layout.faderBottom - layout.faderTop);
            const auto dst = toScreen (juce::Rectangle<float> (layout.capSpriteW, layout.capSpriteH)
                                           .withCentre ({ layout.faderX[i], y }));
            g.drawImage (layout.faderCap, dst.getX(), dst.getY(), dst.getWidth(), dst.getHeight(),
                         0, 0, layout.faderCap.getWidth(), layout.faderCap.getHeight());
        }
    }

    // Knobs from their film strips.
    for (const auto& k : layout.knobs)
    {
        if (! k.strip.isValid())
            continue;
        const int frame = juce::jlimit (0, k.frames - 1, juce::roundToInt (ctl.knobValue (k.id) * (float) (k.frames - 1)));
        const int tile = k.strip.getHeight() / k.frames;
        const auto dst = toScreen (juce::Rectangle<float> (k.spriteSize, k.spriteSize).withCentre (k.centre));
        g.drawImage (k.strip, dst.getX(), dst.getY(), dst.getWidth(), dst.getHeight(),
                     0, frame * tile, k.strip.getWidth(), tile);
    }

    drawLcd (g);
}

void PanelComponent::drawLcd (juce::Graphics& g) const
{
    const auto screen = toScreen (layout.lcdScreen).reduced (layout.lcdScreen.getWidth() * scale() * 0.035f,
                                                             layout.lcdScreen.getHeight() * scale() * 0.12f);
    const int cols = Controller::kLcdColumns;
    const float cellW = screen.getWidth() / (float) cols;
    const float cellH = screen.getHeight() / 2.0f;

    // A character LCD: each cell is a 5 × 8 grid of dots (7 rows of glyph plus a cursor row),
    // with one dot of spacing between cells. Glyphs come from a built-in 5×7 font, so the
    // display looks the same on every system.
    const float pitch = juce::jmin (cellW / 6.0f, cellH / 9.0f);
    const float dot = pitch * 0.82f;
    const juce::Colour lit = kLcdInk.withAlpha (0.95f), unlit = kLcdInk.withAlpha (0.045f);

    for (int line = 0; line < 2; ++line)
    {
        const auto text = ctl.lcdLine (line);
        for (int c = 0; c < cols; ++c)
        {
            const float x0 = screen.getX() + c * cellW + (cellW - pitch * 5.0f) * 0.5f;
            const float y0 = screen.getY() + line * cellH + (cellH - pitch * 8.0f) * 0.5f;
            const auto ch = (int) text[c];
            uint8_t glyph[5];
            lcdColumns (ch, glyph);
            // Lower-case letters with descenders drop into the eighth row, as on a real LCD.
            const int drop = (ch == 'g' || ch == 'j' || ch == 'p' || ch == 'q' || ch == 'y') ? 1 : 0;

            for (int col = 0; col < 5; ++col)
                for (int row = 0; row < 8; ++row)
                {
                    const int src = row - drop;
                    const bool on = src >= 0 && src < 7 && ((glyph[col] >> src) & 1) != 0;
                    g.setColour (on ? lit : unlit);
                    g.fillRect (x0 + col * pitch, y0 + row * pitch, dot, dot);
                }
        }
    }
}

juce::String PanelComponent::stateSignature() const
{
    juce::String s;
    s << ctl.lcdLine (0) << ctl.lcdLine (1) << '|';
    for (const auto& led : layout.leds)
        s << (ctl.isLedOn (led.id) ? '1' : '0') << juce::roundToInt (ctl.ledFlash (led.id) * 20.0f);
    for (int i = 0; i < layout.faderX.size(); ++i)
        s << '|' << juce::roundToInt (ctl.faderValue (i) * 1000.0f);
    for (const auto& k : layout.knobs)
        s << '|' << juce::roundToInt (ctl.knobValue (k.id) * 1000.0f);
    s << '|' << (int) mouseHeld.size() << (int) keysHeld.size() << dropPad;
    return s;
}

void PanelComponent::timerCallback()
{
    auto sig = stateSignature();
    if (sig != lastSignature)
    {
        lastSignature = std::move (sig);
        repaint();
    }
}

// ---------------------------------------------------------------------------
// Mouse
// ---------------------------------------------------------------------------

void PanelComponent::press (const juce::String& id, int velocity)
{
    if (const int pad = padIndexFromId (id); pad >= 0)
        ctl.padDown (pad, velocity);
    else
        ctl.buttonDown (id);
    repaint();
}

void PanelComponent::release (const juce::String& id)
{
    if (const int pad = padIndexFromId (id); pad >= 0)
        ctl.padUp (pad);
    else
        ctl.buttonUp (id);
    repaint();
}

void PanelComponent::mouseDown (const juce::MouseEvent& e)
{
    grabKeyboardFocus();
    const auto p = toDesign (e.position);
    const auto hit = hitTestDesign (p);

    switch (hit.kind)
    {
        case Hit::Kind::Button:
        {
            const int pad = padIndexFromId (hit.id);
            if (pad >= 0 && e.mods.isPopupMenu())
            {
                ctl.selectPad (ctl.currentBank() * kPadsPerBank + pad);
                showPadMenu (pad);
                return;
            }

            int velocity = 127;
            if (const auto* b = layout.findButton (hit.id))
            {
                // Pads respond to where they are struck: top edge loudest.
                const float rel = (p.y - (b->centre.y - b->size * 0.5f)) / b->size;
                velocity = juce::jlimit (1, 127, juce::roundToInt (127.0f - juce::jlimit (0.0f, 1.0f, rel) * 96.0f));
            }
            mouseHeld.insert (hit.id);
            press (hit.id, velocity);
            break;
        }

        case Hit::Kind::Fader:
            draggingFader = hit.index;
            ctl.setFader (hit.index, faderValueAt (p.y));
            break;

        case Hit::Kind::Knob:
            draggingKnob = hit.id;
            dragStartValue = ctl.knobValue (hit.id);
            dragStartY = e.position.y;
            break;

        case Hit::Kind::None:
            break;
    }
}

void PanelComponent::mouseDrag (const juce::MouseEvent& e)
{
    if (draggingFader >= 0)
    {
        ctl.setFader (draggingFader, faderValueAt (toDesign (e.position).y));
    }
    else if (draggingKnob.isNotEmpty())
    {
        const float sensitivity = e.mods.isShiftDown() ? 800.0f : 200.0f;
        ctl.setKnob (draggingKnob, dragStartValue + (dragStartY - e.position.y) / sensitivity);
    }
}

void PanelComponent::mouseUp (const juce::MouseEvent&)
{
    for (const auto& id : mouseHeld)
        release (id);
    mouseHeld.clear();
    draggingFader = -1;
    draggingKnob.clear();
}

void PanelComponent::mouseMove (const juce::MouseEvent& e)
{
    const auto hit = hitTestDesign (toDesign (e.position));
    setMouseCursor (hit.kind == Hit::Kind::None ? juce::MouseCursor::NormalCursor
                    : hit.kind == Hit::Kind::Fader ? juce::MouseCursor::UpDownResizeCursor
                    : juce::MouseCursor::PointingHandCursor);
}

void PanelComponent::mouseDoubleClick (const juce::MouseEvent& e)
{
    const auto hit = hitTestDesign (toDesign (e.position));
    if (hit.kind == Hit::Kind::Knob)
        ctl.setKnob (hit.id, hit.id == "mixVolume" ? 0.8f : 0.5f);
}

void PanelComponent::mouseWheelMove (const juce::MouseEvent& e, const juce::MouseWheelDetails& w)
{
    const auto hit = hitTestDesign (toDesign (e.position));
    const float delta = w.deltaY * (w.isReversed ? -1.0f : 1.0f) * 0.1f;
    if (hit.kind == Hit::Kind::Fader)
        ctl.setFader (hit.index, ctl.faderValue (hit.index) + delta);
    else if (hit.kind == Hit::Kind::Knob)
        ctl.setKnob (hit.id, ctl.knobValue (hit.id) + delta);
}

void PanelComponent::showPadMenu (int padInBank)
{
    const int pad = ctl.currentBank() * kPadsPerBank + padInBank;
    const bool hasSound = ctl.project().pads[(size_t) pad].sample != nullptr;

    juce::PopupMenu m;
    m.addSectionHeader ("Pad " + juce::String::charToString ((juce::juce_wchar) ('A' + padBank (pad))) + juce::String (padInBank + 1));
    m.addItem (1, "Load sound...");
    m.addItem (2, "Export sound as WAV...", hasSound);
    m.addSeparator();
    m.addItem (3, "Clear pad", hasSound);

    m.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (this).withMousePosition(),
                     [this, pad] (int result) {
                         if (result == 1) ctl.chooseSoundForPad (pad);
                         if (result == 2) ctl.exportPadSound (pad);
                         if (result == 3) ctl.clearPad (pad);
                         repaint();
                     });
}

// ---------------------------------------------------------------------------
// Keyboard
// ---------------------------------------------------------------------------

bool PanelComponent::keyPressed (const juce::KeyPress& key)
{
    const auto id = buttonForKey (key);
    if (id.isEmpty())
        return false;

    const int code = key.getKeyCode();
    if (keysHeld.count (code) != 0)
        return true; // auto-repeat

    keysHeld[code] = id;
    press (id, 127);
    return true;
}

bool PanelComponent::keyStateChanged (bool)
{
    bool changed = false;
    for (auto it = keysHeld.begin(); it != keysHeld.end();)
    {
        if (! juce::KeyPress::isKeyCurrentlyDown (it->first))
        {
            release (it->second);
            it = keysHeld.erase (it);
            changed = true;
        }
        else
        {
            ++it;
        }
    }
    return changed;
}

// ---------------------------------------------------------------------------
// File drops
// ---------------------------------------------------------------------------

bool PanelComponent::isInterestedInFileDrag (const juce::StringArray& files)
{
    for (const auto& f : files)
        if (isAudioFile (f) || isProjectFile (f))
            return true;
    return false;
}

void PanelComponent::fileDragMove (const juce::StringArray&, int x, int y)
{
    const auto hit = hitTestDesign (toDesign ({ (float) x, (float) y }));
    const int pad = hit.kind == Hit::Kind::Button ? padIndexFromId (hit.id) : -1;
    if (pad != dropPad)
    {
        dropPad = pad;
        repaint();
    }
}

void PanelComponent::fileDragExit (const juce::StringArray&)
{
    dropPad = -1;
    repaint();
}

void PanelComponent::filesDropped (const juce::StringArray& files, int x, int y)
{
    dropPad = -1;

    for (const auto& f : files)
        if (isProjectFile (f))
        {
            ctl.openProject (juce::File (f));
            return;
        }

    const auto hit = hitTestDesign (toDesign ({ (float) x, (float) y }));
    const int padInBank = hit.kind == Hit::Kind::Button ? padIndexFromId (hit.id) : -1;
    int pad = padInBank >= 0 ? ctl.currentBank() * kPadsPerBank + padInBank : ctl.selectedPad();

    // Several files fill consecutive pads.
    for (const auto& f : files)
    {
        if (! isAudioFile (f) || pad >= kNumPads)
            continue;
        ctl.importSound (pad++, juce::File (f));
    }
    repaint();
}

} // namespace rk
