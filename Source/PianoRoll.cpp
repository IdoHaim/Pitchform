#include "PianoRoll.h"

using namespace juce;

static constexpr int rulerH = 20, keysW = 46, scrollH = 12;

static bool isBlackKey (int m) { const int pc = ((m % 12) + 12) % 12; return pc == 1 || pc == 3 || pc == 6 || pc == 8 || pc == 10; }

PianoRoll::PianoRoll (PitchformProcessor& p) : processor (p), session (p.session)
{
    setWantsKeyboardFocus (true);
    addAndMakeVisible (hScroll);
    hScroll.addListener (this);
    hScroll.setAutoHide (false);
    hScroll.setColour (ScrollBar::thumbColourId, Theme::controlBorder);
    hScroll.setColour (ScrollBar::trackColourId, Theme::well);
    updateCursor();
}

Rectangle<int> PianoRoll::gridArea() const
{
    return getLocalBounds().withTrimmedLeft (keysW).withTrimmedTop (rulerH).withTrimmedBottom (scrollH);
}

float PianoRoll::xOfSample (double s) const   { return (float) gridArea().getX() + (float) ((s - viewStart) / samplesPerPixel); }
double PianoRoll::sampleOfX (float x) const   { return viewStart + (double) (x - (float) gridArea().getX()) * samplesPerPixel; }
float PianoRoll::yOfPitch (float p) const     { return (float) gridArea().getY() + (topPitch - p) * pxPerSemi; }
float PianoRoll::pitchOfY (float y) const     { return topPitch - (y - (float) gridArea().getY()) / pxPerSemi; }

void PianoRoll::resized()
{
    hScroll.setBounds (getLocalBounds().removeFromBottom (scrollH).withTrimmedLeft (keysW));
    updateScrollBar();
}

void PianoRoll::updateScrollBar()
{
    const auto& src = session.getSource();
    const double width = gridArea().getWidth() * samplesPerPixel;
    double lo = 0, hi = width;
    if (src.valid())
    {
        lo = std::min<double> (viewStart, (double) src.start - processor.getHostSampleRate() * 2);
        hi = std::max<double> (viewStart + width, (double) (src.start + (int64_t) src.audio->size()) + processor.getHostSampleRate() * 2);
    }
    else
    {
        lo = std::min (viewStart, 0.0);
        hi = std::max (viewStart + width, (double) processor.playheadSample.load() + width * 0.5);
    }
    hScroll.setRangeLimits (lo, hi, dontSendNotification);
    hScroll.setCurrentRange (viewStart, width, dontSendNotification);
}

void PianoRoll::scrollBarMoved (ScrollBar*, double newStart)
{
    viewStart = newStart;
    repaint();
}

void PianoRoll::fitToContent()
{
    const auto& src = session.getSource();
    const auto& notes = session.getNotes();
    const auto g = gridArea();
    if (! src.valid() || g.getWidth() <= 0) return;

    const double sr = src.sampleRate;
    double s0 = (double) src.start, s1 = (double) (src.start + (int64_t) src.audio->size());
    if (! notes.empty())
    {
        s0 = (double) session.frameToSample (notes.front().start) - sr * 0.5;
        s1 = (double) session.frameToSample (notes.back().end) + sr * 0.5;
    }
    // show at most ~20 seconds at first
    s1 = std::min (s1, s0 + sr * 20.0);
    samplesPerPixel = std::max (20.0, (s1 - s0) / g.getWidth());
    viewStart = s0;

    float lo = 1000, hi = -1000;
    for (auto& n : notes) { lo = std::min (lo, n.displayPitch()); hi = std::max (hi, n.displayPitch()); }
    if (notes.empty()) { lo = 55; hi = 72; }
    const float span = std::max (14.0f, hi - lo + 6.0f);
    pxPerSemi = jlimit (6.0f, 28.0f, (float) g.getHeight() / span);
    topPitch = (hi + lo) * 0.5f + (float) g.getHeight() / pxPerSemi * 0.5f;
    updateScrollBar();
    repaint();
}

//==============================================================================
void PianoRoll::tick()
{
    // collect live points from the transfer
    int s1, n1, s2, n2;
    auto& fifo = processor.liveFifo;
    const int ready = fifo.getNumReady();
    if (ready > 0)
    {
        fifo.prepareToRead (ready, s1, n1, s2, n2);
        for (int i = 0; i < n1; ++i) live.push_back (processor.liveBuffer[(size_t) (s1 + i)]);
        for (int i = 0; i < n2; ++i) live.push_back (processor.liveBuffer[(size_t) (s2 + i)]);
        fifo.finishedRead (n1 + n2);
        if (live.size() > 200000) live.erase (live.begin(), live.begin() + 50000);
    }
    if (! processor.isTransferring() && session.getSource().valid() && ! live.empty() && ! session.isAnalysing())
        live.clear();

    const bool has = session.getSource().valid();
    if (has && ! hadSource) fitToContent();
    hadSource = has;

    // follow the playhead while playing
    if (processor.hostPlaying.load())
    {
        const double ph = (double) processor.playheadSample.load();
        const double width = gridArea().getWidth() * samplesPerPixel;
        if (ph > viewStart + width * 0.95 || ph < viewStart)
        {
            viewStart = ph - width * 0.05;
            updateScrollBar();
        }
    }
    repaint();
}

//==============================================================================
void PianoRoll::paint (Graphics& g)
{
    g.fillAll (Theme::display);
    const auto grid = gridArea();

    // rows
    {
        Graphics::ScopedSaveState ss (g);
        g.reduceClipRegion (grid);
        const int top = (int) std::ceil (topPitch), bottom = (int) std::floor (pitchOfY ((float) grid.getBottom()));
        for (int m = top; m >= bottom - 1; --m)
        {
            const float y0 = yOfPitch ((float) m + 0.5f);
            g.setColour (isBlackKey (m) ? Colour (0xff17181c) : Colour (0xff1c1d22));
            g.fillRect ((float) grid.getX(), y0, (float) grid.getWidth(), pxPerSemi);
            if (((m % 12) + 12) % 12 == 0)
            {
                g.setColour (Colour (0xff2a2c32));
                g.fillRect ((float) grid.getX(), y0 + pxPerSemi - 1.0f, (float) grid.getWidth(), 1.0f);
            }
        }

        // bar lines
        const double sr = processor.getHostSampleRate();
        const double bpm = std::max (20.0, processor.hostBpm.load());
        const int num = std::max (1, processor.tsNumerator.load()), den = std::max (1, processor.tsDenominator.load());
        const double beat = sr * 60.0 / bpm * 4.0 / den;
        const double bar = beat * num;
        const bool showBeats = beat / samplesPerPixel > 14.0;
        int barStep = 1; while (bar * barStep / samplesPerPixel < 48.0) barStep *= 2;
        const double step = showBeats ? beat : bar * barStep;
        for (double s = std::floor (viewStart / step) * step; s < sampleOfX ((float) grid.getRight()); s += step)
        {
            const bool isBar = std::fmod (s + 0.5, bar) < 1.0;
            g.setColour (isBar ? Theme::controlBorder : Colour (0xff26282e));
            g.fillRect (xOfSample (s), (float) grid.getY(), 1.0f, (float) grid.getHeight());
        }

        drawNotes (g, grid);

        // live trace while transferring
        if (! live.empty())
        {
            g.setColour (Colour (0xfff09595));
            for (auto& p : live)
            {
                const float x = xOfSample ((double) p.sample);
                if (x < grid.getX() - 2 || x > grid.getRight() + 2) continue;
                g.fillRect (x - 1.0f, yOfPitch (p.midi) - 1.0f, 2.0f, 2.0f);
            }
        }

        // rubber band
        if (rubberBand)
        {
            const auto r = Rectangle<float> (downPos, curPos);
            g.setColour (Theme::accent.withAlpha (0.12f));
            g.fillRect (r);
            g.setColour (Theme::accent.withAlpha (0.6f));
            g.drawRect (r, 1.0f);
        }

        // playhead
        const float px = xOfSample ((double) processor.playheadSample.load());
        g.setColour (processor.isTransferring() ? Colour (0xffe24b4a) : Theme::text.withAlpha (0.8f));
        g.fillRect (px, (float) grid.getY(), 1.5f, (float) grid.getHeight());
    }

    drawRuler (g, getLocalBounds().withHeight (rulerH).withTrimmedLeft (keysW));
    drawKeyboard (g, Rectangle<int> (0, grid.getY(), keysW, grid.getHeight()));
    g.setColour (Theme::module);
    g.fillRect (0, 0, keysW, rulerH);
    g.fillRect (0, getHeight() - scrollH, keysW, scrollH);

    // overlays
    auto msg = [&] (const String& title, const String& sub)
    {
        auto box = grid.withSizeKeepingCentre (jmin (420, grid.getWidth() - 20), 74);
        g.setColour (Theme::module.withAlpha (0.92f));
        g.fillRoundedRectangle (box.toFloat(), 10.0f);
        g.setColour (Theme::moduleBorder);
        g.drawRoundedRectangle (box.toFloat().reduced (0.5f), 10.0f, 1.0f);
        g.setColour (Theme::text);
        g.setFont (Fonts::ui (16.0f, true));
        g.drawText (title, box.removeFromTop (40).withTrimmedTop (8), Justification::centred, false);
        g.setColour (Theme::textMuted);
        g.setFont (Fonts::ui (13.0f));
        g.drawText (sub, box.withTrimmedBottom (8), Justification::centred, false);
    };

    if (processor.isTransferring())
    {
        if (live.empty() && ! processor.hostPlaying.load())
            msg ("Ready to record", "Press play in Ableton to transfer the vocal");
    }
    else if (session.isAnalysing())
        msg ("Analysing...", "Finding the notes in your recording");
    else if (! session.getSource().valid())
        msg ("Press Transfer, then play", "Pitchform records the vocal while Ableton plays it");
    else if (processor.sampleRateMismatch())
        msg ("Sample rate changed", "This recording was made at another sample rate. Transfer it again.");
}

void PianoRoll::drawRuler (Graphics& g, Rectangle<int> area)
{
    g.setColour (Theme::module);
    g.fillRect (area);
    g.setColour (Theme::moduleBorder);
    g.fillRect (area.getX(), area.getBottom() - 1, area.getWidth(), 1);

    const double sr = processor.getHostSampleRate();
    const double bpm = std::max (20.0, processor.hostBpm.load());
    const int num = std::max (1, processor.tsNumerator.load()), den = std::max (1, processor.tsDenominator.load());
    const double bar = sr * 60.0 / bpm * 4.0 / den * num;
    int barStep = 1; while (bar * barStep / samplesPerPixel < 48.0) barStep *= 2;

    Graphics::ScopedSaveState ss (g);
    g.reduceClipRegion (area);
    g.setFont (Fonts::mono (11.0f));
    const int first = (int) std::floor (viewStart / bar);
    for (int b = (first / barStep) * barStep; ; b += barStep)
    {
        const float x = xOfSample (b * bar);
        if (x > area.getRight()) break;
        if (b < 0) continue;
        g.setColour (Theme::textDim);
        g.fillRect (x, (float) area.getBottom() - 6.0f, 1.0f, 6.0f);
        g.setColour (Theme::textMuted);
        g.drawText (String (b + 1), Rectangle<float> (x + 4.0f, (float) area.getY(), 40.0f, (float) area.getHeight() - 2.0f),
                    Justification::centredLeft, false);
    }
}

void PianoRoll::drawKeyboard (Graphics& g, Rectangle<int> area)
{
    Graphics::ScopedSaveState ss (g);
    g.reduceClipRegion (area);
    g.setColour (Theme::module);
    g.fillRect (area);
    const int top = (int) std::ceil (topPitch), bottom = (int) std::floor (pitchOfY ((float) area.getBottom()));
    for (int m = top; m >= bottom - 1; --m)
    {
        const float y0 = yOfPitch ((float) m + 0.5f);
        const bool black = isBlackKey (m);
        g.setColour (black ? Colour (0xff2a2c32) : Colour (0xffd9d9d6));
        g.fillRect ((float) area.getX(), y0 + 0.5f, (float) area.getWidth() - 4.0f, pxPerSemi - 1.0f);
        if (((m % 12) + 12) % 12 == 0 && pxPerSemi >= 8.0f)
        {
            g.setColour (Theme::knobBody);
            g.setFont (Fonts::mono (jmin (11.0f, pxPerSemi - 1.0f)));
            g.drawText (pf::noteName (m), Rectangle<float> ((float) area.getX() + 3.0f, y0, (float) area.getWidth() - 8.0f, pxPerSemi),
                        Justification::centredLeft, false);
        }
    }
}

void PianoRoll::drawNotes (Graphics& g, Rectangle<int> grid)
{
    const auto& src = session.getSource();
    if (! src.valid()) return;
    const auto& an = *src.analysis;
    const auto& notes = session.getNotes();
    const auto& curves = session.getCurves();
    const float peak = session.getPeakDb();
    const int nf = (int) an.frames.size();

    for (int i = 0; i < (int) notes.size(); ++i)
    {
        const auto& n = notes[(size_t) i];
        const float x0 = xOfSample ((double) session.frameToSample (n.start));
        const float x1 = xOfSample ((double) session.frameToSample (n.end));
        if (x1 < grid.getX() || x0 > grid.getRight()) continue;
        const bool sel = selected.count (i) > 0;
        const bool hov = i == hoverNote;

        // ghost of the original position
        if (n.semi != n.origSemi)
        {
            const float gy = yOfPitch (n.center);
            Path ghost;
            ghost.addRoundedRectangle (x0, gy - pxPerSemi * 0.3f, x1 - x0, pxPerSemi * 0.6f, 3.0f);
            PathStrokeType st (1.0f);
            const float dash[] = { 3.0f, 3.0f };
            Path dashed;
            st.createDashedStroke (dashed, ghost, dash, 2);
            g.setColour (Theme::textMuted.withAlpha (0.6f));
            g.fillPath (dashed);
        }

        // blob: thickness follows loudness
        const float cy = yOfPitch (n.displayPitch());
        const int step = std::max (1, (int) (samplesPerPixel * 2 / an.hop));
        Path blob;
        std::vector<Point<float>> top, bottom;
        for (int k = n.start; k <= n.end; k += step)
        {
            const int kk = std::min (k, n.end - 1);
            const float a = jlimit (0.0f, 1.0f, (an.frames[(size_t) kk].rmsDb - (peak - 36.0f)) / 36.0f);
            const float edge = std::min ({ 1.0f, (float) (k - n.start) / 3.0f, (float) (n.end - k) / 3.0f });
            const float h = (1.5f + a * pxPerSemi * 0.42f) * std::max (0.3f, edge);
            const float x = xOfSample ((double) session.frameToSample (k));
            top.push_back ({ x, cy - h });
            bottom.push_back ({ x, cy + h });
        }
        if (top.size() < 2) continue;
        blob.startNewSubPath (top.front());
        for (size_t j = 1; j < top.size(); ++j) blob.lineTo (top[j]);
        for (size_t j = bottom.size(); j-- > 0;) blob.lineTo (bottom[j]);
        blob.closeSubPath();

        g.setColour (sel ? Theme::accentText.withAlpha (0.9f) : Theme::accent.withAlpha (hov ? 0.7f : 0.55f));
        g.fillPath (blob);
        g.setColour (sel ? Theme::text : Theme::accent);
        g.strokePath (blob, PathStrokeType (sel ? 1.5f : 1.0f));

        // pitch line (what will be heard)
        Path line;
        bool started = false;
        const int lstep = std::max (1, (int) (samplesPerPixel / an.hop));
        for (int k = n.start; k < n.end && k < nf; k += lstep)
        {
            const auto& f = an.frames[(size_t) k];
            if (! f.voiced) { started = false; continue; }
            const float p = f.midi + (k < (int) curves.delta.size() ? curves.delta[(size_t) k] : 0.0f);
            const Point<float> pt (xOfSample ((double) session.frameToSample (k)), yOfPitch (p));
            if (! started) { line.startNewSubPath (pt); started = true; }
            else line.lineTo (pt);
        }
        g.setColour (sel ? Theme::body : Theme::text.withAlpha (0.9f));
        g.strokePath (line, PathStrokeType (1.2f));
    }
}

//==============================================================================
int PianoRoll::hitNote (Point<float> p) const
{
    const auto& notes = session.getNotes();
    if (! session.getSource().valid()) return -1;
    const float tol = std::max (6.0f, pxPerSemi * 0.7f);
    for (int i = (int) notes.size() - 1; i >= 0; --i)
    {
        const auto& n = notes[(size_t) i];
        const float x0 = xOfSample ((double) session.frameToSample (n.start));
        const float x1 = xOfSample ((double) session.frameToSample (n.end));
        if (p.x >= x0 - 1 && p.x <= x1 + 1 && std::abs (p.y - yOfPitch (n.displayPitch())) < tol)
            return i;
    }
    return -1;
}

void PianoRoll::setSelected (std::set<int> s)
{
    selected = std::move (s);
    if (onSelectionChanged) onSelectionChanged();
    repaint();
}

void PianoRoll::selectAll()
{
    std::set<int> s;
    for (int i = 0; i < (int) session.getNotes().size(); ++i) s.insert (i);
    setSelected (std::move (s));
}

void PianoRoll::clearSelection()   { setSelected ({}); }

void PianoRoll::notesReplaced()
{
    std::set<int> s;
    for (int i : selected) if (i < (int) session.getNotes().size()) s.insert (i);
    setSelected (std::move (s));
}

void PianoRoll::moveSelection (int semis)
{
    if (selected.empty()) return;
    session.pushUndo();
    for (int i : selected) session.editNotes()[(size_t) i].semi += semis;
    session.notesEdited();
}

void PianoRoll::updateCursor()
{
    if (tool == Tool::split) setMouseCursor (MouseCursor::CrosshairCursor);
    else setMouseCursor (hoverNote >= 0 ? MouseCursor::UpDownResizeCursor : MouseCursor::NormalCursor);
}

void PianoRoll::mouseMove (const MouseEvent& e)
{
    const int h = hitNote (e.position);
    if (h != hoverNote) { hoverNote = h; updateCursor(); repaint(); }
}

void PianoRoll::mouseDown (const MouseEvent& e)
{
    grabKeyboardFocus();
    if (! gridArea().contains (e.getPosition()) || processor.isTransferring()) return;
    downPos = curPos = e.position;
    const int hit = hitNote (e.position);

    if (tool == Tool::split)
    {
        if (hit >= 0)
        {
            const int frame = (int) std::lround (session.sampleToFrame ((int64_t) sampleOfX (e.position.x)));
            const int right = session.splitNote (hit, frame);
            if (right >= 0) setSelected ({ right });
        }
        return;
    }

    if (hit < 0)
    {
        if (! e.mods.isShiftDown()) clearSelection();
        rubberBand = true;
        return;
    }

    auto s = selected;
    if (e.mods.isShiftDown() || e.mods.isCommandDown())
    {
        if (s.count (hit)) s.erase (hit); else s.insert (hit);
        setSelected (s);
        return;
    }
    if (! s.count (hit)) setSelected ({ hit });

    draggingNotes = true;
    dragDelta = 0;
    dragStartSemis.clear();
    for (int i : selected) dragStartSemis.push_back (session.getNotes()[(size_t) i].semi);
}

void PianoRoll::mouseDrag (const MouseEvent& e)
{
    curPos = e.position;
    if (draggingNotes)
    {
        const int d = (int) std::lround ((downPos.y - e.position.y) / pxPerSemi);
        if (d != dragDelta)
        {
            if (dragDelta == 0) session.pushUndo();
            dragDelta = d;
            int j = 0;
            for (int i : selected) session.editNotes()[(size_t) i].semi = dragStartSemis[(size_t) j++] + d;
            session.notesEdited();
        }
    }
    else if (rubberBand)
    {
        const auto r = Rectangle<float> (downPos, curPos);
        std::set<int> s = e.mods.isShiftDown() ? selected : std::set<int>{};
        const auto& notes = session.getNotes();
        for (int i = 0; i < (int) notes.size(); ++i)
        {
            const auto& n = notes[(size_t) i];
            const Rectangle<float> nr (Point<float> (xOfSample ((double) session.frameToSample (n.start)), yOfPitch (n.displayPitch()) - 3),
                                       Point<float> (xOfSample ((double) session.frameToSample (n.end)), yOfPitch (n.displayPitch()) + 3));
            if (r.intersects (nr)) s.insert (i);
        }
        selected = s;
        repaint();
    }
}

void PianoRoll::mouseUp (const MouseEvent&)
{
    if (rubberBand && onSelectionChanged) onSelectionChanged();
    draggingNotes = rubberBand = false;
    repaint();
}

void PianoRoll::mouseDoubleClick (const MouseEvent& e)
{
    const int hit = hitNote (e.position);
    if (hit < 0 || tool != Tool::pitch) return;
    session.pushUndo();
    session.editNotes()[(size_t) hit].centerAmt = 1.0f;   // quick "put it right on the note"
    session.notesEdited();
    if (onSelectionChanged) onSelectionChanged();
}

void PianoRoll::mouseWheelMove (const MouseEvent& e, const MouseWheelDetails& w)
{
    const auto grid = gridArea();
    if (e.mods.isCommandDown())                    // zoom time around the mouse
    {
        const double anchor = sampleOfX (e.position.x);
        samplesPerPixel = jlimit (4.0, 20000.0, samplesPerPixel * std::pow (0.85, w.deltaY * 8.0));
        viewStart = anchor - (e.position.x - grid.getX()) * samplesPerPixel;
    }
    else if (e.mods.isAltDown())                   // zoom pitch
    {
        const float anchor = pitchOfY (e.position.y);
        pxPerSemi = jlimit (5.0f, 40.0f, pxPerSemi * (float) std::pow (1.15, w.deltaY * 8.0));
        topPitch = anchor + (e.position.y - grid.getY()) / pxPerSemi;
    }
    else if (e.mods.isShiftDown() || std::abs (w.deltaX) > std::abs (w.deltaY))
    {
        const float dx = std::abs (w.deltaX) > 0 ? w.deltaX : w.deltaY;
        viewStart -= dx * 300.0 * samplesPerPixel;
    }
    else                                           // scroll pitch
    {
        topPitch = jlimit (30.0f, 110.0f, topPitch + w.deltaY * 12.0f);
    }
    updateScrollBar();
    repaint();
}

bool PianoRoll::keyPressed (const KeyPress& k)
{
    if (k == KeyPress::upKey)   { moveSelection (k.getModifiers().isShiftDown() ? 12 : 1); return true; }
    if (k == KeyPress::downKey) { moveSelection (k.getModifiers().isShiftDown() ? -12 : -1); return true; }
    if (k == KeyPress::escapeKey) { clearSelection(); return true; }
    if (k == KeyPress ('a', ModifierKeys::commandModifier, 0)) { selectAll(); return true; }
    return false;
}
