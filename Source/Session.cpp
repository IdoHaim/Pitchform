#include "Session.h"

Session::Session (Recording& r) : juce::Thread ("Pitchform worker"), recording (r)
{
    startThread (juce::Thread::Priority::low);
}

Session::~Session()
{
    stopTimer();
    cancelPendingUpdate();
    signalThreadShouldExit();
    wake.signal();
    stopThread (10000);
}

int64_t Session::frameToSample (double frame) const
{
    if (! source.valid()) return 0;
    return source.start + (int64_t) std::llround (frame * source.analysis->hop);
}

double Session::sampleToFrame (int64_t sample) const
{
    if (! source.valid()) return 0;
    return (double) (sample - source.start) / source.analysis->hop;
}

//==============================================================================
void Session::analyseRecording (double sampleRate, int64_t writtenStart, int64_t writtenEnd)
{
    if (recording.isEmpty()) return;

    // small margin so notes at the edges are complete
    const int64_t start = std::max<int64_t> (0, recording.getStart() - (int64_t) (sampleRate * 0.05));
    const int64_t end = recording.getEnd() + (int64_t) (sampleRate * 0.05);

    AnalyseJob job;
    job.audio = std::make_shared<const std::vector<float>> (recording.copyRange (start, end));
    job.start = start;
    job.sampleRate = sampleRate;
    job.writtenStart = writtenStart;
    job.writtenEnd = writtenEnd;
    job.previousNotes = notes;
    job.previousSource = source;

    {
        const juce::ScopedLock sl (jobLock);
        pendingAnalyse = std::move (job);
    }
    analysing = true;
    wake.signal();
    if (onChanged) onChanged();
}

void Session::restore (std::vector<float> audio, int64_t start, double sampleRate, std::vector<pf::Note> savedNotes)
{
    AnalyseJob job;
    job.audio = std::make_shared<const std::vector<float>> (std::move (audio));
    job.start = start;
    job.sampleRate = sampleRate;
    job.keepNotes = std::move (savedNotes);
    job.writtenStart = job.writtenEnd = 0;
    {
        const juce::ScopedLock sl (jobLock);
        pendingAnalyse = std::move (job);
    }
    analysing = true;
    wake.signal();
}

void Session::clear()
{
    {
        const juce::ScopedLock sl (jobLock);
        pendingAnalyse.reset();
        pendingRenderJob.reset();
    }
    ++generation;
    source = {};
    notes.clear();
    curves = {};
    undoStack.clear();
    redoStack.clear();
    analysing = renderPending = false;
    if (onRendered) onRendered (nullptr);
    if (onChanged) onChanged();
}

//==============================================================================
void Session::run()
{
    while (! threadShouldExit())
    {
        wake.wait (200);
        if (threadShouldExit()) break;

        std::optional<AnalyseJob> aj;
        std::optional<RenderJob> rj;
        {
            const juce::ScopedLock sl (jobLock);
            if (pendingAnalyse) { aj = std::move (pendingAnalyse); pendingAnalyse.reset(); }
            else if (pendingRenderJob) { rj = std::move (pendingRenderJob); pendingRenderJob.reset(); }
        }

        if (aj)
        {
            auto an = std::make_shared<const pf::Analysis> (
                pf::analyse (aj->audio->data(), (int64_t) aj->audio->size(), aj->sampleRate));
            {
                const juce::ScopedLock sl (jobLock);
                doneAnalyse = AnalyseResult { std::move (*aj), std::move (an) };
            }
            triggerAsyncUpdate();
            wake.signal(); // there may be more work
        }
        else if (rj)
        {
            rendering = true;
            auto out = std::make_unique<RenderedAudio>();
            out->start = rj->src.start;
            out->sampleRate = rj->src.sampleRate;
            out->data = pf::render (rj->src.audio->data(), (int64_t) rj->src.audio->size(), *rj->src.analysis, rj->curves);
            {
                const juce::ScopedLock sl (jobLock);
                doneRender = std::move (out);
                doneRenderGeneration = rj->generation;
            }
            rendering = false;
            triggerAsyncUpdate();
        }
    }
}

// carry edits from the previous take over to notes that weren't re-recorded
static void mergeEdits (std::vector<pf::Note>& fresh, const pf::Analysis& an, int64_t freshStart,
                        const std::vector<pf::Note>& old, const Session::Source& oldSrc,
                        int64_t writtenStart, int64_t writtenEnd)
{
    if (! oldSrc.valid()) return;
    const int oh = oldSrc.analysis->hop;
    for (auto& n : fresh)
    {
        const int64_t ns = freshStart + (int64_t) n.start * an.hop, ne = freshStart + (int64_t) n.end * an.hop;
        if (ns < writtenEnd && ne > writtenStart) continue;   // re-recorded: keep fresh

        const pf::Note* best = nullptr; int64_t bestOv = 0;
        for (auto& o : old)
        {
            const int64_t os = oldSrc.start + (int64_t) o.start * oh, oe = oldSrc.start + (int64_t) o.end * oh;
            const int64_t ov = std::min (ne, oe) - std::max (ns, os);
            if (ov > bestOv) { bestOv = ov; best = &o; }
        }
        if (best != nullptr && bestOv * 2 >= std::min (ne - ns, (int64_t) (best->end - best->start) * oh))
        {
            n.semi = n.origSemi + (best->semi - best->origSemi);
            n.centerAmt = best->centerAmt;
            n.driftAmt = best->driftAmt;
            n.vibrato = best->vibrato;
            n.formant = best->formant;
        }
    }
}

void Session::handleAsyncUpdate()
{
    std::optional<AnalyseResult> ar;
    std::unique_ptr<RenderedAudio> rr;
    int rrGen = -1;
    bool stillPending = false;
    {
        const juce::ScopedLock sl (jobLock);
        if (doneAnalyse) { ar = std::move (doneAnalyse); doneAnalyse.reset(); }
        if (doneRender) { rr = std::move (doneRender); rrGen = doneRenderGeneration; }
        stillPending = pendingAnalyse.has_value();
    }

    if (ar)
    {
        ++generation;
        Source s;
        s.audio = ar->job.audio;
        s.analysis = ar->analysis;
        s.start = ar->job.start;
        s.sampleRate = ar->job.sampleRate;

        if (ar->job.keepNotes)
        {
            notes = std::move (*ar->job.keepNotes);
            const int nf = (int) s.analysis->frames.size();
            notes.erase (std::remove_if (notes.begin(), notes.end(),
                                         [nf] (const pf::Note& n) { return n.start < 0 || n.end > nf || n.end <= n.start; }),
                         notes.end());
        }
        else
        {
            auto fresh = pf::segment (*s.analysis);
            mergeEdits (fresh, *s.analysis, s.start, ar->job.previousNotes, ar->job.previousSource,
                        ar->job.writtenStart, ar->job.writtenEnd);
            const bool sameOrigin = source.valid() && source.start == s.start && source.analysis->hop == s.analysis->hop;
            if (sameOrigin && ! notes.empty()) pushUndo();
            else { undoStack.clear(); redoStack.clear(); }   // old steps would no longer line up
            notes = std::move (fresh);
        }
        source = std::move (s);

        peakDb = -120.0f;
        for (auto& f : source.analysis->frames) peakDb = std::max (peakDb, f.rmsDb);

        analysing = stillPending;
        curves = pf::buildEditCurves (*source.analysis, notes);
        requestRender();
        if (onChanged) onChanged();
    }

    if (rr != nullptr && rrGen == generation)
    {
        renderPending = false;
        if (onRendered) onRendered (std::move (rr));
        if (onChanged) onChanged();
    }
}

//==============================================================================
void Session::requestRender()
{
    renderPending = true;
    startTimer (120); // debounce while dragging
}

void Session::timerCallback()
{
    stopTimer();
    if (! source.valid()) { renderPending = false; return; }

    bool anyEdit = false;
    for (auto& n : notes) if (n.isEdited()) { anyEdit = true; break; }

    if (! anyEdit)
    {
        // nothing to change: play the recording as it is
        ++generation;
        renderPending = false;
        auto out = std::make_unique<RenderedAudio>();
        out->start = source.start;
        out->sampleRate = source.sampleRate;
        out->data = *source.audio;
        if (onRendered) onRendered (std::move (out));
        if (onChanged) onChanged();
        return;
    }

    {
        const juce::ScopedLock sl (jobLock);
        pendingRenderJob = RenderJob { source, curves, ++generation };
    }
    wake.signal();
}

void Session::notesEdited()
{
    if (! source.valid()) return;
    curves = pf::buildEditCurves (*source.analysis, notes);
    requestRender();
    if (onChanged) onChanged();
}

//==============================================================================
void Session::pushUndo()
{
    undoStack.push_back (notes);
    if (undoStack.size() > 100) undoStack.erase (undoStack.begin());
    redoStack.clear();
}

bool Session::undo()
{
    if (undoStack.empty()) return false;
    redoStack.push_back (notes);
    notes = std::move (undoStack.back());
    undoStack.pop_back();
    notesEdited();
    return true;
}

bool Session::redo()
{
    if (redoStack.empty()) return false;
    undoStack.push_back (notes);
    notes = std::move (redoStack.back());
    redoStack.pop_back();
    notesEdited();
    return true;
}

int Session::splitNote (int index, int frame)
{
    if (! juce::isPositiveAndBelow (index, (int) notes.size()) || ! source.valid()) return -1;
    auto& n = notes[(size_t) index];
    if (frame - n.start < 6 || n.end - frame < 6) return -1;

    pushUndo();
    pf::Note right = n;
    right.start = frame;
    n.end = frame;
    const int semiShift = n.semi - n.origSemi;
    pf::computeNoteStats (*source.analysis, n);
    pf::computeNoteStats (*source.analysis, right);
    n.semi = n.origSemi + semiShift;
    right.semi = right.origSemi + semiShift;
    notes.insert (notes.begin() + index + 1, right);
    notesEdited();
    return index + 1;
}

void Session::snapToScale (const std::vector<int>& indices, int key, int scaleMask)
{
    pushUndo();
    auto inScale = [&] (int m) { return (scaleMask >> (((m - key) % 12 + 12) % 12)) & 1; };
    auto apply = [&] (pf::Note& n)
    {
        const float p = (float) n.semi + n.offset();
        int best = n.semi; float bd = 1e9f;
        for (int c = (int) std::floor (p) - 3; c <= (int) std::ceil (p) + 3; ++c)
            if (inScale (c) && std::abs ((float) c - p) < bd) { bd = std::abs ((float) c - p); best = c; }
        n.semi = best;
        n.centerAmt = 1.0f;
    };
    if (indices.empty()) for (auto& n : notes) apply (n);
    else for (int i : indices) if (juce::isPositiveAndBelow (i, (int) notes.size())) apply (notes[(size_t) i]);
    notesEdited();
}

float Session::getMacro (const pf::Note& n, Macro m)
{
    switch (m)
    {
        case Macro::center:  return n.centerAmt;
        case Macro::drift:   return n.driftAmt;
        case Macro::vibrato: return n.vibrato;
        case Macro::formant: return n.formant;
    }
    return 0.0f;
}

void Session::setMacro (const std::vector<int>& indices, Macro m, float value)
{
    auto apply = [&] (pf::Note& n)
    {
        switch (m)
        {
            case Macro::center:  n.centerAmt = value; break;
            case Macro::drift:   n.driftAmt = value;  break;
            case Macro::vibrato: n.vibrato = value;   break;
            case Macro::formant: n.formant = value;   break;
        }
    };
    if (indices.empty()) for (auto& n : notes) apply (n);
    else for (int i : indices) if (juce::isPositiveAndBelow (i, (int) notes.size())) apply (notes[(size_t) i]);
    notesEdited();
}
