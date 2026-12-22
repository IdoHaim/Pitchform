#include "PitchformUI.h"

using namespace juce;

//==============================================================================
Font Fonts::ui (float h, bool bold)
{
    return Font (FontOptions (h, bold ? Font::bold : Font::plain));
}

Font Fonts::mono (float h, bool bold)
{
    return Font (FontOptions (Font::getDefaultMonospacedFontName(), h, bold ? Font::bold : Font::plain));
}

Font Fonts::caps (float h)
{
    return Font (FontOptions (h, Font::plain)).withExtraKerningFactor (0.08f);
}

void drawModule (Graphics& g, Rectangle<float> r)
{
    g.setColour (Theme::module);
    g.fillRoundedRectangle (r, 10.0f);
    g.setColour (Theme::moduleBorder);
    g.drawRoundedRectangle (r.reduced (0.5f), 10.0f, 1.0f);
}

void drawCapsLabel (Graphics& g, const String& text, Rectangle<int> r, Justification j)
{
    g.setColour (Theme::textMuted);
    g.setFont (Fonts::caps (11.0f));
    g.drawText (text.toUpperCase(), r, j, false);
}

static Path chevron (Rectangle<float> r, bool pointsLeft)
{
    Path p;
    const auto c = r.getCentre();
    const float s = jmin (r.getWidth(), r.getHeight()) * 0.22f;
    if (pointsLeft)
    {
        p.startNewSubPath (c.x + s * 0.5f, c.y - s);
        p.lineTo (c.x - s * 0.5f, c.y);
        p.lineTo (c.x + s * 0.5f, c.y + s);
    }
    else
    {
        p.startNewSubPath (c.x - s * 0.5f, c.y - s);
        p.lineTo (c.x + s * 0.5f, c.y);
        p.lineTo (c.x - s * 0.5f, c.y + s);
    }
    return p;
}

//==============================================================================
PitchformLookAndFeel::PitchformLookAndFeel()
{
    setColour (ResizableWindow::backgroundColourId, Theme::body);

    setColour (Slider::textBoxTextColourId, Theme::text);
    setColour (Slider::textBoxOutlineColourId, Theme::body.withAlpha (0.0f));
    setColour (Slider::textBoxBackgroundColourId, Theme::body.withAlpha (0.0f));
    setColour (Slider::textBoxHighlightColourId, Theme::accent.withAlpha (0.4f));
    setColour (Slider::rotarySliderFillColourId, Theme::accent);

    setColour (ComboBox::backgroundColourId, Theme::well);
    setColour (ComboBox::textColourId, Theme::text);
    setColour (ComboBox::outlineColourId, Theme::controlBorder);
    setColour (ComboBox::arrowColourId, Theme::textMuted);

    setColour (PopupMenu::backgroundColourId, Theme::module);
    setColour (PopupMenu::textColourId, Theme::text);
    setColour (PopupMenu::highlightedBackgroundColourId, Theme::accentDim);
    setColour (PopupMenu::highlightedTextColourId, Theme::accentText);

    setColour (AlertWindow::backgroundColourId, Theme::module);
    setColour (AlertWindow::textColourId, Theme::text);
    setColour (AlertWindow::outlineColourId, Theme::moduleBorder);
    setColour (TextEditor::backgroundColourId, Theme::well);
    setColour (TextEditor::textColourId, Theme::text);
    setColour (TextEditor::outlineColourId, Theme::controlBorder);
    setColour (TextEditor::focusedOutlineColourId, Theme::accent);
    setColour (TextButton::buttonColourId, Theme::control);
    setColour (TextButton::textColourOffId, Theme::buttonText);
    setColour (TextButton::textColourOnId, Theme::accentText);

    setColour (TooltipWindow::backgroundColourId, Theme::module);
    setColour (TooltipWindow::textColourId, Theme::text);
    setColour (TooltipWindow::outlineColourId, Theme::moduleBorder);
}

void PitchformLookAndFeel::drawRotarySlider (Graphics& g, int x, int y, int w, int h, float pos,
                                            float startAngle, float endAngle, Slider& slider)
{
    const auto bounds = Rectangle<int> (x, y, w, h).toFloat();
    const float radius = jmin (bounds.getWidth(), bounds.getHeight()) * 0.5f - 3.0f;
    const auto c = bounds.getCentre();
    const float angle = startAngle + pos * (endAngle - startAngle);
    const PathStrokeType stroke (4.0f, PathStrokeType::curved, PathStrokeType::rounded);

    Path trackArc;
    trackArc.addCentredArc (c.x, c.y, radius, radius, 0.0f, startAngle, endAngle, true);
    g.setColour (Theme::track);
    g.strokePath (trackArc, stroke);

    const bool bipolar = slider.getProperties()["bipolar"];
    const float from = bipolar ? (startAngle + endAngle) * 0.5f : startAngle;
    if (std::abs (angle - from) > 0.01f)
    {
        Path valueArc;
        valueArc.addCentredArc (c.x, c.y, radius, radius, 0.0f, std::min (from, angle), std::max (from, angle), true);
        g.setColour (slider.findColour (Slider::rotarySliderFillColourId));
        g.strokePath (valueArc, stroke);
    }

    const float bodyR = radius * 0.73f;
    g.setColour (Theme::knobBody);
    g.fillEllipse (c.x - bodyR, c.y - bodyR, bodyR * 2.0f, bodyR * 2.0f);
    g.setColour (Theme::knobRim);
    g.drawEllipse (c.x - bodyR, c.y - bodyR, bodyR * 2.0f, bodyR * 2.0f, 1.0f);

    const float len = radius * 0.58f;
    g.setColour (Theme::text);
    g.drawLine (c.x, c.y, c.x + len * std::sin (angle), c.y - len * std::cos (angle), 2.5f);
}

Label* PitchformLookAndFeel::createSliderTextBox (Slider& s)
{
    auto* l = LookAndFeel_V4::createSliderTextBox (s);
    l->setFont (Fonts::mono (12.5f));
    l->setJustificationType (Justification::centred);
    return l;
}

void PitchformLookAndFeel::drawToggleButton (Graphics& g, ToggleButton& b, bool highlighted, bool)
{
    const auto r = b.getLocalBounds().toFloat().reduced (0.5f);
    const bool on = b.getToggleState();

    g.setColour (on ? Theme::accentDim : (highlighted ? Theme::control.brighter (0.06f) : Theme::control));
    g.fillRoundedRectangle (r, 8.0f);
    g.setColour (on ? Theme::accent : Theme::controlBorder);
    g.drawRoundedRectangle (r, 8.0f, 1.0f);

    g.setFont (Fonts::ui (13.0f));
    const auto textW = GlyphArrangement::getStringWidth (g.getCurrentFont(), b.getButtonText());
    const float total = 7.0f + 7.0f + textW;
    const float sx = r.getCentreX() - total * 0.5f;

    g.setColour (on ? Theme::accent : Theme::controlBorder);
    g.fillEllipse (sx, r.getCentreY() - 3.5f, 7.0f, 7.0f);

    g.setColour (on ? Theme::accentText : Theme::buttonText);
    g.drawText (b.getButtonText(), Rectangle<float> (sx + 14.0f, r.getY(), textW + 4.0f, r.getHeight()),
                Justification::centredLeft, false);
}

void PitchformLookAndFeel::drawComboBox (Graphics& g, int w, int h, bool, int, int, int, int, ComboBox& box)
{
    const auto r = Rectangle<float> (0, 0, (float) w, (float) h).reduced (0.5f);
    g.setColour (Theme::well);
    g.fillRoundedRectangle (r, 6.0f);
    g.setColour (box.hasKeyboardFocus (false) ? Theme::accent : Theme::controlBorder);
    g.drawRoundedRectangle (r, 6.0f, 1.0f);

    Path arrow;
    const float ax = (float) w - 12.0f, ay = (float) h * 0.5f;
    arrow.startNewSubPath (ax - 3.5f, ay - 1.5f);
    arrow.lineTo (ax, ay + 2.0f);
    arrow.lineTo (ax + 3.5f, ay - 1.5f);
    g.setColour (Theme::textMuted);
    g.strokePath (arrow, PathStrokeType (1.4f, PathStrokeType::curved, PathStrokeType::rounded));
}

Font PitchformLookAndFeel::getComboBoxFont (ComboBox&)      { return Fonts::mono (12.0f); }
Font PitchformLookAndFeel::getPopupMenuFont()               { return Fonts::ui (14.0f); }

void PitchformLookAndFeel::positionComboBoxText (ComboBox& box, Label& label)
{
    label.setBounds (4, 0, box.getWidth() - 20, box.getHeight());
    label.setFont (getComboBoxFont (box));
    label.setJustificationType (Justification::centredLeft);
}

void PitchformLookAndFeel::drawCallOutBoxBackground (CallOutBox&, Graphics& g, const Path& path, Image&)
{
    g.setColour (Theme::module);
    g.fillPath (path);
    g.setColour (Theme::controlBorder);
    g.strokePath (path, PathStrokeType (1.0f));
}

//==============================================================================
IconButton::IconButton (Icon i, const String& tooltipText, bool isFramed)
    : Button (tooltipText), icon (i), framed (isFramed)
{
    setTooltip (tooltipText);
    setMouseCursor (MouseCursor::PointingHandCursor);
}

void IconButton::paintButton (Graphics& g, bool highlighted, bool down)
{
    auto r = getLocalBounds().toFloat().reduced (0.5f);
    const bool powerOn = icon == Icon::power && ! getToggleState(); // toggle state = bypassed

    if (framed)
    {
        g.setColour (highlighted ? Theme::control : Theme::module);
        g.fillRoundedRectangle (r, 7.0f);
        g.setColour (powerOn ? Theme::accent : Theme::moduleBorder);
        g.drawRoundedRectangle (r, 7.0f, 1.0f);
    }

    Colour ink = highlighted ? Theme::text : (framed ? Theme::buttonText : Theme::textMuted);
    if (icon == Icon::power)
        ink = powerOn ? Theme::accent : Theme::textMuted;
    if (down)
        ink = ink.darker (0.2f);

    g.setColour (ink);
    const PathStrokeType stroke (1.6f, PathStrokeType::curved, PathStrokeType::rounded);
    const auto c = r.getCentre();
    const float s = jmin (r.getWidth(), r.getHeight());

    switch (icon)
    {
        case Icon::left:  g.strokePath (chevron (r, true), stroke);  break;
        case Icon::right: g.strokePath (chevron (r, false), stroke); break;

        case Icon::save:
        {
            const auto b = Rectangle<float> (s * 0.42f, s * 0.42f).withCentre (c);
            Path p;
            p.startNewSubPath (b.getX(), b.getY());
            p.lineTo (b.getRight() - b.getWidth() * 0.25f, b.getY());
            p.lineTo (b.getRight(), b.getY() + b.getHeight() * 0.25f);
            p.lineTo (b.getRight(), b.getBottom());
            p.lineTo (b.getX(), b.getBottom());
            p.closeSubPath();
            p.addRectangle (b.getX() + b.getWidth() * 0.25f, b.getY(), b.getWidth() * 0.4f, b.getHeight() * 0.28f);
            p.addEllipse (Rectangle<float> (b.getWidth() * 0.28f, b.getWidth() * 0.28f).withCentre ({ c.x, b.getY() + b.getHeight() * 0.65f }));
            g.strokePath (p, PathStrokeType (1.4f, PathStrokeType::curved, PathStrokeType::rounded));
            break;
        }

        case Icon::gear:
        {
            const float outer = s * 0.24f, inner = s * 0.17f;
            Path p;
            for (int i = 0; i < 16; ++i)
            {
                const float a = MathConstants<float>::twoPi * (float) i / 16.0f;
                const float rad = (i % 2 == 0) ? outer : inner;
                const auto pt = c.getPointOnCircumference (rad, a);
                if (i == 0) p.startNewSubPath (pt); else p.lineTo (pt);
            }
            p.closeSubPath();
            p.addEllipse (Rectangle<float> (s * 0.14f, s * 0.14f).withCentre (c));
            g.strokePath (p, PathStrokeType (1.4f, PathStrokeType::curved, PathStrokeType::rounded));
            break;
        }

        case Icon::undo:
        case Icon::redo:
        {
            const bool isUndo = icon == Icon::undo;
            const float rad = s * 0.17f;
            Path p;
            p.addCentredArc (c.x, c.y + rad * 0.2f, rad, rad, 0.0f,
                             isUndo ? -MathConstants<float>::halfPi : MathConstants<float>::halfPi,
                             isUndo ? MathConstants<float>::halfPi * 0.9f : -MathConstants<float>::halfPi * 0.9f, true);
            const float ax = isUndo ? c.x - rad * 0.1f : c.x + rad * 0.1f, ay = c.y + rad * 0.2f - rad;
            const float dir = isUndo ? -1.0f : 1.0f;
            p.startNewSubPath (ax + dir * rad * 0.55f, ay - rad * 0.5f);
            p.lineTo (ax - dir * rad * 0.05f, ay);
            p.lineTo (ax + dir * rad * 0.55f, ay + rad * 0.5f);
            g.strokePath (p, stroke);
            break;
        }

        case Icon::pitchTool:
        {
            const float h = s * 0.22f;
            Path p;
            p.startNewSubPath (c.x, c.y - h); p.lineTo (c.x, c.y + h);
            p.startNewSubPath (c.x - h * 0.45f, c.y - h * 0.55f); p.lineTo (c.x, c.y - h); p.lineTo (c.x + h * 0.45f, c.y - h * 0.55f);
            p.startNewSubPath (c.x - h * 0.45f, c.y + h * 0.55f); p.lineTo (c.x, c.y + h); p.lineTo (c.x + h * 0.45f, c.y + h * 0.55f);
            g.strokePath (p, stroke);
            break;
        }

        case Icon::scissors:
        {
            const float r0 = s * 0.075f;
            Path p;
            p.addEllipse (c.x - s * 0.15f - r0, c.y + s * 0.11f - r0, r0 * 2, r0 * 2);
            p.addEllipse (c.x + s * 0.15f - r0, c.y + s * 0.11f - r0, r0 * 2, r0 * 2);
            p.startNewSubPath (c.x - s * 0.1f, c.y + s * 0.05f); p.lineTo (c.x + s * 0.12f, c.y - s * 0.22f);
            p.startNewSubPath (c.x + s * 0.1f, c.y + s * 0.05f); p.lineTo (c.x - s * 0.12f, c.y - s * 0.22f);
            g.strokePath (p, PathStrokeType (1.4f, PathStrokeType::curved, PathStrokeType::rounded));
            break;
        }

        case Icon::power:
        {
            const float rad = s * 0.2f;
            Path p;
            p.addCentredArc (c.x, c.y, rad, rad, 0.0f, 0.65f, MathConstants<float>::twoPi - 0.65f, true);
            p.startNewSubPath (c.x, c.y - rad * 1.25f);
            p.lineTo (c.x, c.y - rad * 0.2f);
            g.strokePath (p, stroke);
            break;
        }
    }
}

//==============================================================================
PillButton::PillButton (const String& label, Style s) : Button (label), style (s)
{
    setMouseCursor (MouseCursor::PointingHandCursor);
}

void PillButton::paintButton (Graphics& g, bool highlighted, bool down)
{
    const auto r = getLocalBounds().toFloat().reduced (0.5f);
    const bool on = getToggleState();
    const Colour red { 0xffe24b4a }, redDim { 0xff3a1f1f }, redText { 0xfff7c1c1 }, redIdle { 0xfff09595 };

    Colour bg = highlighted ? Theme::control : Theme::module;
    Colour border = Theme::moduleBorder, ink = Theme::buttonText;
    if (style == Style::record)
    {
        border = on ? red : Colour (0xff5a2a2a);
        bg = on ? redDim : bg;
        ink = on ? redText : redIdle;
    }
    else if (on)
    {
        bg = Theme::accentDim; border = Theme::accent; ink = Theme::accentText;
    }
    if (down) bg = bg.brighter (0.05f);

    g.setColour (bg);
    g.fillRoundedRectangle (r, 7.0f);
    g.setColour (border);
    g.drawRoundedRectangle (r, 7.0f, 1.0f);

    g.setFont (Fonts::ui (13.0f));
    const auto label = getButtonText();
    const float textW = label.isEmpty() ? 0.0f : GlyphArrangement::getStringWidth (g.getCurrentFont(), label);
    const float iconW = drawIcon ? 16.0f : 0.0f;
    const float gap = (iconW > 0 && textW > 0) ? 6.0f : 0.0f;
    float x = r.getCentreX() - (iconW + gap + textW) * 0.5f;

    if (drawIcon)
    {
        drawIcon (g, Rectangle<float> (x, r.getCentreY() - 8.0f, 16.0f, 16.0f), ink);
        x += iconW + gap;
    }
    g.setColour (ink);
    g.drawText (label, Rectangle<float> (x, r.getY(), textW + 2.0f, r.getHeight()), Justification::centredLeft, false);
}

//==============================================================================
MacroKnob::MacroKnob (const String& t, double min, double max, double def, std::function<String (double)> format)
    : title (t)
{
    slider.setSliderStyle (Slider::RotaryVerticalDrag);
    slider.setRotaryParameters (MathConstants<float>::pi * 1.25f, MathConstants<float>::pi * 2.75f, true);
    slider.setRange (min, max, 0.0);
    slider.setValue (def, dontSendNotification);
    slider.setDoubleClickReturnValue (true, def);
    slider.setTextBoxStyle (Slider::TextBoxBelow, true, 80, 18);
    slider.textFromValueFunction = std::move (format);
    slider.setMouseDragSensitivity (180);
    slider.setMouseCursor (MouseCursor::UpDownResizeCursor);
    if (min < 0.0) slider.getProperties().set ("bipolar", true);
    slider.updateText();
    addAndMakeVisible (slider);
}

void MacroKnob::paint (Graphics& g)
{
    drawModule (g, getLocalBounds().toFloat());
    drawCapsLabel (g, title, getLocalBounds().reduced (6, 8).removeFromTop (14));
}

void MacroKnob::resized()
{
    auto r = getLocalBounds().reduced (4, 6);
    r.removeFromTop (18);
    slider.setBounds (r);
}
