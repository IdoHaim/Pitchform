#pragma once

#include <juce_audio_utils/juce_audio_utils.h>
#include "Session.h"
#include "LivePitch.h"

class PitchformProcessor final : public juce::AudioProcessor,
                                 private juce::Timer
{
public:
    PitchformProcessor();
    ~PitchformProcessor() override;

    void prepareToPlay (double sampleRate, int samplesPerBlock) override;
    void releaseResources() override {}
    bool isBusesLayoutSupported (const BusesLayout&) const override;
    void processBlock (juce::AudioBuffer<float>&, juce::MidiBuffer&) override;
    using juce::AudioProcessor::processBlock;

    juce::AudioProcessorEditor* createEditor() override;
    bool hasEditor() const override                     { return true; }
    const juce::String getName() const override         { return "Pitchform"; }
    bool acceptsMidi() const override                   { return false; }
    bool producesMidi() const override                  { return false; }
    bool isMidiEffect() const override                  { return false; }
    double getTailLengthSeconds() const override        { return 0.0; }
    int getNumPrograms() override                       { return 1; }
    int getCurrentProgram() override                    { return 0; }
    void setCurrentProgram (int) override               {}
    const juce::String getProgramName (int) override    { return {}; }
    void changeProgramName (int, const juce::String&) override {}

    void getStateInformation (juce::MemoryBlock&) override;
    void setStateInformation (const void*, int) override;
    juce::AudioProcessorParameter* getBypassParameter() const override { return bypassParam; }

    // ---- transfer (message thread) -------------------------------------------
    void startTransfer();
    void stopTransfer();
    bool isTransferring() const     { return transferArmed.load(); }
    void clearRecording();

    // ---- shared with the editor ----------------------------------------------
    Session session { recording };
    juce::AudioParameterBool* bypassParam = nullptr;

    std::atomic<int64_t> playheadSample { 0 };
    std::atomic<bool> hostPlaying { false };
    std::atomic<double> hostBpm { 120.0 };
    std::atomic<int> tsNumerator { 4 }, tsDenominator { 4 };
    double getHostSampleRate() const { return currentSampleRate; }
    bool sampleRateMismatch() const;

    struct LivePoint { int64_t sample; float midi; };
    juce::AbstractFifo liveFifo { 8192 };
    std::array<LivePoint, 8192> liveBuffer;

private:
    void timerCallback() override;
    void installRender (std::unique_ptr<RenderedAudio>);

    Recording recording;
    juce::SpinLock recordLock, renderLock;
    std::unique_ptr<RenderedAudio> render;

    std::atomic<bool> transferArmed { false }, playedDuringTransfer { false };
    std::atomic<int64_t> writtenStart { -1 }, writtenEnd { -1 };
    double currentSampleRate = 48000.0;
    double recordingSampleRate = 0.0;

    // compressed audio for the saved state, reused until the recording changes
    std::shared_ptr<const std::vector<float>> flacCacheSource;
    juce::MemoryBlock flacCache;

    juce::HeapBlock<float> mono;
    int monoSize = 0;
    pp::PitchDetector liveDetector;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (PitchformProcessor)
};
