#pragma once

#include "PluginProcessor.h"
#include "PitchformUI.h"
#include <set>

class PianoRoll final : public juce::Component,
                        private juce::ScrollBar::Listener
{
public:
    enum class Tool { pitch, split };

    explicit PianoRoll (PitchformProcessor&);

    void paint (juce::Graphics&) override;
    void resized() override;
    void mouseDown (const juce::MouseEvent&) override;
    void mouseDrag (const juce::MouseEvent&) override;
    void mouseUp (const juce::MouseEvent&) override;
    void mouseMove (const juce::MouseEvent&) override;
    void mouseDoubleClick (const juce::MouseEvent&) override;
    void mouseWheelMove (const juce::MouseEvent&, const juce::MouseWheelDetails&) override;
    bool keyPressed (const juce::KeyPress&) override;

    void tick();                         // called ~30x per second by the editor
    void fitToContent();
    void setTool (Tool t)                { tool = t; updateCursor(); }
    Tool getTool() const                 { return tool; }

    std::vector<int> getSelection() const { return { selected.begin(), selected.end() }; }
    void selectAll();
    void setSelection (const std::vector<int>& indices)  { setSelected ({ indices.begin(), indices.end() }); }
    void clearSelection();
    void moveSelection (int semis);
    void notesReplaced();                 // undo/redo/analysis: indices may be invalid

    std::function<void()> onSelectionChanged;

private:
    void scrollBarMoved (juce::ScrollBar*, double) override;

    juce::Rectangle<int> gridArea() const;
    float xOfSample (double s) const;
    double sampleOfX (float x) const;
    float yOfPitch (float p) const;
    float pitchOfY (float y) const;
    int hitNote (juce::Point<float>) const;
    void updateScrollBar();
    void updateCursor();
    void setSelected (std::set<int>);
    void drawNotes (juce::Graphics&, juce::Rectangle<int> area);
    void drawRuler (juce::Graphics&, juce::Rectangle<int> area);
    void drawKeyboard (juce::Graphics&, juce::Rectangle<int> area);

    PitchformProcessor& processor;
    Session& session;
    juce::ScrollBar hScroll { false };

    double viewStart = 0.0;           // timeline samples at the left edge
    double samplesPerPixel = 400.0;
    float topPitch = 72.5f;           // pitch at the top edge
    float pxPerSemi = 14.0f;

    Tool tool = Tool::pitch;
    std::set<int> selected;
    std::vector<int> dragStartSemis;
    int dragDelta = 0;
    bool draggingNotes = false, rubberBand = false;
    juce::Point<float> downPos, curPos;
    int hoverNote = -1;
    bool hadSource = false;

    std::vector<PitchformProcessor::LivePoint> live;
};
