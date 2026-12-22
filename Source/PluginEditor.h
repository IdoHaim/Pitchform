#pragma once

#include "PluginProcessor.h"
#include "PianoRoll.h"

class PitchformEditor final : public juce::AudioProcessorEditor,
                              private juce::Timer
{
public:
    explicit PitchformEditor (PitchformProcessor&);
    ~PitchformEditor() override;

    void paint (juce::Graphics&) override;
    void resized() override;
    bool keyPressed (const juce::KeyPress&) override;

private:
    void timerCallback() override;
    void selectionChanged();
    void updateInfo();
    void showMenu();
    int scaleMask() const;

    PitchformProcessor& processor;
    Session& session;
    PitchformLookAndFeel lnf;
    juce::TooltipWindow tooltips { this, 600 };

    PillButton transfer { "Transfer", PillButton::Style::record };
    IconButton pitchTool { IconButton::Icon::pitchTool, "Pitch tool: drag notes up and down" };
    IconButton splitTool { IconButton::Icon::scissors,  "Split tool: click a note to cut it" };
    IconButton undoButton { IconButton::Icon::undo, "Undo" };
    IconButton redoButton { IconButton::Icon::redo, "Redo" };
    juce::ComboBox keyBox, scaleBox;
    PillButton snap { "Snap" };
    IconButton settings { IconButton::Icon::gear, "Menu" };
    IconButton bypass { IconButton::Icon::power, "Bypass" };

    PianoRoll roll;

    MacroKnob center, drift, vibrato, formant;
    std::unique_ptr<juce::ButtonParameterAttachment> bypassAttachment;
    bool updatingKnobs = false;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (PitchformEditor)
};
