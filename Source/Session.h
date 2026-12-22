#pragma once

#include <juce_audio_basics/juce_audio_basics.h>
#include <juce_events/juce_events.h>
#include <functional>
#include <memory>
#include <optional>
#include "PitchformDSP.h"
#include "Recording.h"

struct RenderedAudio
{
    int64_t start = 0;            // timeline sample of data[0]
    double sampleRate = 48000.0;
    std::vector<float> data;
};

// The edit model (message thread) plus a worker thread for analysis and rendering.
class Session final : private juce::Thread,
                      private juce::AsyncUpdater,
                      private juce::Timer
{
public:
    explicit Session (Recording& r);
    ~Session() override;

    // ---- what the editor reads (message thread) ------------------------------
    struct Source
    {
        std::shared_ptr<const std::vector<float>> audio;
        std::shared_ptr<const pf::Analysis> analysis;
        int64_t start = 0;            // timeline sample of audio[0]
        double sampleRate = 48000.0;
        bool valid() const { return audio != nullptr && analysis != nullptr; }
    };

    const Source& getSource() const                 { return source; }
    const std::vector<pf::Note>& getNotes() const   { return notes; }
    const pf::EditCurves& getCurves() const         { return curves; }
    bool isAnalysing() const                        { return analysing; }
    bool isRendering() const                        { return renderPending || rendering.load(); }
    float getPeakDb() const                         { return peakDb; }

    // timeline <-> frames
    int64_t frameToSample (double frame) const;
    double sampleToFrame (int64_t sample) const;

    // ---- requests (message thread) ------------------------------------------
    void analyseRecording (double sampleRate, int64_t writtenStart, int64_t writtenEnd);
    void restore (std::vector<float> audio, int64_t start, double sampleRate, std::vector<pf::Note> savedNotes);
    void clear();

    // ---- editing (message thread) --------------------------------------------
    void pushUndo();
    bool undo();
    bool redo();
    bool canUndo() const { return ! undoStack.empty(); }
    bool canRedo() const { return ! redoStack.empty(); }

    std::vector<pf::Note>& editNotes() { return notes; } // call notesEdited() afterwards
    void notesEdited();

    int splitNote (int index, int frame);             // returns index of the right half or -1
    void snapToScale (const std::vector<int>& indices, int key, int scaleMask);

    enum class Macro { center, drift, vibrato, formant };
    void setMacro (const std::vector<int>& indices, Macro m, float value);
    static float getMacro (const pf::Note& n, Macro m);

    std::function<void()> onChanged;                                   // repaint etc.
    std::function<void (std::unique_ptr<RenderedAudio>)> onRendered;    // install for playback

private:
    void run() override;
    void handleAsyncUpdate() override;
    void timerCallback() override;
    void requestRender();

    Recording& recording;
    Source source;
    std::vector<pf::Note> notes;
    pf::EditCurves curves;
    std::vector<std::vector<pf::Note>> undoStack, redoStack;
    float peakDb = -20.0f;
    bool analysing = false, renderPending = false;

    // worker jobs
    struct AnalyseJob
    {
        std::shared_ptr<const std::vector<float>> audio;
        int64_t start; double sampleRate;
        std::optional<std::vector<pf::Note>> keepNotes;     // restore: use these notes
        int64_t writtenStart, writtenEnd;                   // transfer: region that was (re)recorded
        std::vector<pf::Note> previousNotes; Source previousSource;
    };
    struct AnalyseResult { AnalyseJob job; std::shared_ptr<const pf::Analysis> analysis; };
    struct RenderJob { Source src; pf::EditCurves curves; int generation; };

    juce::CriticalSection jobLock;
    std::optional<AnalyseJob> pendingAnalyse;
    std::optional<RenderJob> pendingRenderJob;
    std::optional<AnalyseResult> doneAnalyse;
    std::unique_ptr<RenderedAudio> doneRender;
    int doneRenderGeneration = -1;
    std::atomic<bool> rendering { false };
    int generation = 0;
    juce::WaitableEvent wake;
};
