#include "PluginEditor.h"

using namespace juce;

namespace
{
const char* scaleNames[] = { "Major", "Minor", "Harmonic minor", "Pentatonic major", "Pentatonic minor", "Chromatic" };
const int scaleMasks[] = {
    (1<<0)|(1<<2)|(1<<4)|(1<<5)|(1<<7)|(1<<9)|(1<<11),
    (1<<0)|(1<<2)|(1<<3)|(1<<5)|(1<<7)|(1<<8)|(1<<10),
    (1<<0)|(1<<2)|(1<<3)|(1<<5)|(1<<7)|(1<<8)|(1<<11),
    (1<<0)|(1<<2)|(1<<4)|(1<<7)|(1<<9),
    (1<<0)|(1<<3)|(1<<5)|(1<<7)|(1<<10),
    0xfff };
const char* keyNames[] = { "C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B" };

constexpr int headerH = 50, bottomH = 118, margin = 14;
}

PitchformEditor::PitchformEditor (PitchformProcessor& p)
    : AudioProcessorEditor (p), processor (p), session (p.session), roll (p),
      center  ("Pitch center", 0, 100, 0,   [] (double v) { return String (roundToInt (v)) + "%"; }),
      drift   ("Drift",        0, 100, 0,   [] (double v) { return String (roundToInt (v)) + "%"; }),
      vibrato ("Vibrato",      0, 200, 100, [] (double v) { return String (roundToInt (v)) + "%"; }),
      formant ("Formant",    -12,  12, 0,   [] (double v) { const int i = roundToInt (v); return (i > 0 ? "+" : "") + String (i) + " st"; })
{
    setLookAndFeel (&lnf);

    for (auto* c : std::initializer_list<Component*> { &transfer, &pitchTool, &splitTool, &undoButton, &redoButton,
                                                       &keyBox, &scaleBox, &snap, &settings, &bypass, &roll,
                                                       &center, &drift, &vibrato, &formant })
        addAndMakeVisible (c);

    transfer.setTooltip ("Record the vocal: press, then play the song in Ableton");
    transfer.drawIcon = [] (Graphics& g, Rectangle<float> r, Colour c)
    {
        g.setColour (c);
        g.drawEllipse (r.reduced (2.0f), 1.5f);
        g.fillEllipse (r.reduced (5.5f));
    };
    transfer.onClick = [this]
    {
        if (processor.isTransferring()) processor.stopTransfer();
        else processor.startTransfer();
    };

    pitchTool.setClickingTogglesState (false);
    pitchTool.onClick = [this] { roll.setTool (PianoRoll::Tool::pitch); };
    splitTool.onClick = [this] { roll.setTool (PianoRoll::Tool::split); };
    undoButton.onClick = [this] { if (session.undo()) roll.notesReplaced(); };
    redoButton.onClick = [this] { if (session.redo()) roll.notesReplaced(); };

    for (int i = 0; i < 12; ++i) keyBox.addItem (keyNames[i], i + 1);
    for (int i = 0; i < 6; ++i) scaleBox.addItem (scaleNames[i], i + 1);
    keyBox.setSelectedId (1, dontSendNotification);
    scaleBox.setSelectedId (1, dontSendNotification);
    keyBox.setTooltip ("Key for Snap");
    scaleBox.setTooltip ("Scale for Snap");

    snap.setTooltip ("Move notes to the nearest note of the scale and center them (selected notes, or all)");
    snap.drawIcon = [] (Graphics& g, Rectangle<float> r, Colour c)
    {
        g.setColour (c);
        g.drawEllipse (r.reduced (2.0f), 1.3f);
        g.drawEllipse (r.reduced (5.0f), 1.3f);
        g.fillEllipse (r.reduced (7.0f));
    };
    snap.onClick = [this] { session.snapToScale (roll.getSelection(), keyBox.getSelectedId() - 1, scaleMask()); selectionChanged(); };

    settings.onClick = [this] { showMenu(); };

    bypass.setClickingTogglesState (true);
    bypassAttachment = std::make_unique<ButtonParameterAttachment> (*processor.bypassParam, bypass);

    // knobs -> notes
    auto hook = [this] (MacroKnob& k, Session::Macro m, double scale)
    {
        k.slider.onDragStart = [this] { session.pushUndo(); };
        k.slider.onValueChange = [this, &k, m, scale]
        {
            if (! updatingKnobs) session.setMacro (roll.getSelection(), m, (float) (k.slider.getValue() / scale));
            updateInfo();
        };
    };
    hook (center,  Session::Macro::center,  100.0);
    hook (drift,   Session::Macro::drift,   100.0);
    hook (vibrato, Session::Macro::vibrato, 100.0);
    hook (formant, Session::Macro::formant, 1.0);
    formant.slider.setColour (Slider::rotarySliderFillColourId, Theme::amber);

    roll.onSelectionChanged = [this] { selectionChanged(); };
    session.onChanged = [this] { updateInfo(); };

    sendLookAndFeelChange();
    for (auto* k : { &center, &drift, &vibrato, &formant }) k->slider.updateText();
    setResizable (true, true);
    setResizeLimits (760, 460, 2400, 1500);
    setSize (980, 600);
    startTimerHz (30);
    selectionChanged();
}

PitchformEditor::~PitchformEditor()
{
    stopTimer();
    session.onChanged = nullptr;
    setLookAndFeel (nullptr);
}

int PitchformEditor::scaleMask() const
{
    return scaleMasks[jlimit (0, 5, scaleBox.getSelectedId() - 1)];
}

//==============================================================================
void PitchformEditor::paint (Graphics& g)
{
    g.fillAll (Theme::body);

    // logo
    const Rectangle<float> logo ((float) margin, 14.0f, 22.0f, 22.0f);
    g.setColour (Theme::accent);
    g.drawEllipse (logo.reduced (1.0f), 1.5f);
    g.fillRoundedRectangle (logo.getX() + 5, logo.getY() + 8, 5, 3, 1.5f);
    g.fillRoundedRectangle (logo.getX() + 11, logo.getY() + 12, 6, 3, 1.5f);

    g.setFont (Fonts::ui (18.0f, true));
    const float w = GlyphArrangement::getStringWidth (g.getCurrentFont(), "Pitch");
    g.setColour (Theme::text);
    g.drawText ("Pitch", Rectangle<float> (logo.getRight() + 8, 11, w + 2, 28), Justification::centredLeft, false);
    g.setColour (Theme::accent);
    g.drawText ("form", Rectangle<float> (logo.getRight() + 8 + w, 11, 60, 28), Justification::centredLeft, false);

    // tool highlight
    const auto toolBox = (roll.getTool() == PianoRoll::Tool::pitch ? pitchTool : splitTool).getBounds().toFloat();
    g.setColour (Theme::accent);
    g.drawRoundedRectangle (toolBox.reduced (0.5f), 7.0f, 1.5f);

    // roll frame
    const auto rb = roll.getBounds().toFloat().expanded (6.0f);
    drawModule (g, rb);

    // selection info box
    auto info = getLocalBounds().removeFromBottom (bottomH).reduced (margin, 12).removeFromRight (190).toFloat();
    drawModule (g, info);
    auto r = info.reduced (12, 10).toNearestInt();
    drawCapsLabel (g, "Selected", r.removeFromTop (16), Justification::centredLeft);

    const auto sel = roll.getSelection();
    const auto& notes = session.getNotes();
    String big = "--", line1 = "No notes selected", line2 = "Knobs edit all notes";
    if (sel.size() == 1 && sel[0] < (int) notes.size())
    {
        const auto& n = notes[(size_t) sel[0]];
        const int cents = roundToInt (n.offset() * (1.0f - n.centerAmt) * 100.0f);
        big = pf::noteName (n.semi);
        line1 = (n.semi != n.origSemi ? "was " + String (pf::noteName (n.origSemi)) + "  " : String()) + (cents > 0 ? "+" : "") + String (cents) + " ct";
        line2 = "Knobs edit this note";
    }
    else if (sel.size() > 1)
    {
        big = String ((int) sel.size()) + " notes";
        line1 = "selected";
        line2 = "Knobs edit these notes";
    }
    g.setColour (Theme::text);
    g.setFont (Fonts::mono (22.0f, true));
    g.drawText (big, r.removeFromTop (32), Justification::centredLeft, false);
    g.setColour (Theme::textMuted);
    g.setFont (Fonts::mono (12.0f));
    g.drawText (line1, r.removeFromTop (18), Justification::centredLeft, false);
    g.setColour (Theme::textDim);
    g.drawText (line2, r.removeFromTop (18), Justification::centredLeft, false);

    // status
    String status;
    if (processor.isTransferring()) status = processor.hostPlaying.load() ? "Recording..." : "Transfer armed";
    else if (session.isAnalysing()) status = "Analysing...";
    else if (session.isRendering()) status = "Rendering...";
    if (status.isNotEmpty())
    {
        g.setColour (processor.isTransferring() ? Colour (0xfff09595) : Theme::textMuted);
        g.setFont (Fonts::mono (11.5f));
        g.drawText (status, Rectangle<int> (redoButton.getRight() + 16, redoButton.getY(), 130, redoButton.getHeight()),
                    Justification::centredLeft, false);
    }
}

void PitchformEditor::resized()
{
    auto area = getLocalBounds();
    auto header = area.removeFromTop (headerH).reduced (margin, 10);

    header.removeFromLeft (130);
    transfer.setBounds (header.removeFromLeft (110));
    header.removeFromLeft (14);
    pitchTool.setBounds (header.removeFromLeft (30)); header.removeFromLeft (4);
    splitTool.setBounds (header.removeFromLeft (30)); header.removeFromLeft (14);
    undoButton.setBounds (header.removeFromLeft (30)); header.removeFromLeft (4);
    redoButton.setBounds (header.removeFromLeft (30));

    bypass.setBounds (header.removeFromRight (30)); header.removeFromRight (4);
    settings.setBounds (header.removeFromRight (30)); header.removeFromRight (14);
    snap.setBounds (header.removeFromRight (84)); header.removeFromRight (6);
    scaleBox.setBounds (header.removeFromRight (150).reduced (0, 1)); header.removeFromRight (4);
    keyBox.setBounds (header.removeFromRight (62).reduced (0, 1));

    auto bottom = area.removeFromBottom (bottomH).reduced (margin, 12);
    bottom.removeFromRight (190 + 10);
    const int kw = (bottom.getWidth() - 3 * 10) / 4;
    center.setBounds  (bottom.removeFromLeft (kw)); bottom.removeFromLeft (10);
    drift.setBounds   (bottom.removeFromLeft (kw)); bottom.removeFromLeft (10);
    vibrato.setBounds (bottom.removeFromLeft (kw)); bottom.removeFromLeft (10);
    formant.setBounds (bottom.removeFromLeft (kw));

    roll.setBounds (area.reduced (margin + 6, 6));
}

//==============================================================================
void PitchformEditor::timerCallback()
{
    transfer.setToggleState (processor.isTransferring(), dontSendNotification);
    transfer.setButtonText (processor.isTransferring() ? "Stop" : "Transfer");
    undoButton.setEnabled (session.canUndo());
    redoButton.setEnabled (session.canRedo());
    roll.tick();
    repaint (getLocalBounds().removeFromTop (headerH));
}

void PitchformEditor::selectionChanged()
{
    const auto sel = roll.getSelection();
    const auto& notes = session.getNotes();
    const pf::Note* src = nullptr;
    if (! sel.empty() && sel[0] < (int) notes.size()) src = &notes[(size_t) sel[0]];
    else if (! notes.empty()) src = &notes.front();

    updatingKnobs = true;
    pf::Note def;
    const auto& n = src ? *src : def;
    center.slider.setValue (n.centerAmt * 100.0, dontSendNotification);
    drift.slider.setValue (n.driftAmt * 100.0, dontSendNotification);
    vibrato.slider.setValue (n.vibrato * 100.0, dontSendNotification);
    formant.slider.setValue (n.formant, dontSendNotification);
    updatingKnobs = false;
    updateInfo();
}

void PitchformEditor::updateInfo()
{
    repaint();
}

bool PitchformEditor::keyPressed (const KeyPress& k)
{
    const auto mods = k.getModifiers();
    if (k.getKeyCode() == 'Z' || k.getKeyCode() == 'z')
    {
        if (mods.isCommandDown() && mods.isShiftDown()) { if (session.redo()) roll.notesReplaced(); return true; }
        if (mods.isCommandDown()) { if (session.undo()) roll.notesReplaced(); return true; }
    }
    if ((k.getKeyCode() == 'Y' || k.getKeyCode() == 'y') && mods.isCommandDown()) { if (session.redo()) roll.notesReplaced(); return true; }
    return roll.keyPressed (k);
}

void PitchformEditor::showMenu()
{
    PopupMenu m;
    m.setLookAndFeel (&lnf);
    m.addItem (1, "Select all notes");
    m.addItem (2, "Fit view to notes");
    m.addSeparator();
    m.addItem (3, "Clear the recording", session.getSource().valid() || processor.isTransferring());
    m.addSeparator();
    m.addItem (4, "Pitchform v" + String (JucePlugin_VersionString), false, false);

    SafePointer<PitchformEditor> safe (this);
    m.showMenuAsync (PopupMenu::Options().withTargetComponent (&settings), [safe] (int r)
    {
        if (safe == nullptr) return;
        if (r == 1) safe->roll.selectAll();
        if (r == 2) safe->roll.fitToContent();
        if (r == 3) { safe->processor.clearRecording(); safe->roll.clearSelection(); }
    });
}
