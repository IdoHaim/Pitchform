#include "PluginProcessor.h"
#include "PluginEditor.h"

PitchformProcessor::PitchformProcessor()
    : AudioProcessor (BusesProperties()
                          .withInput  ("Input",  juce::AudioChannelSet::stereo(), true)
                          .withOutput ("Output", juce::AudioChannelSet::stereo(), true))
{
    addParameter (bypassParam = new juce::AudioParameterBool (juce::ParameterID { "bypass", 1 }, "Bypass", false));

    session.onRendered = [this] (std::unique_ptr<RenderedAudio> r) { installRender (std::move (r)); };
    startTimerHz (20);
}

PitchformProcessor::~PitchformProcessor()
{
    stopTimer();
    session.onRendered = nullptr;
    session.onChanged = nullptr;
}

bool PitchformProcessor::isBusesLayoutSupported (const BusesLayout& layouts) const
{
    const auto out = layouts.getMainOutputChannelSet();
    const auto in = layouts.getMainInputChannelSet();
    if (out != juce::AudioChannelSet::stereo() && out != juce::AudioChannelSet::mono()) return false;
    return in == juce::AudioChannelSet::mono() || in == juce::AudioChannelSet::stereo();
}

void PitchformProcessor::prepareToPlay (double sampleRate, int samplesPerBlock)
{
    currentSampleRate = sampleRate;
    monoSize = juce::jmax (samplesPerBlock, 4096);
    mono.allocate ((size_t) monoSize, true);
    liveDetector.prepare (sampleRate);
    liveDetector.setRange (65.0, 1100.0);
}

bool PitchformProcessor::sampleRateMismatch() const
{
    const auto& s = session.getSource();
    return s.valid() && std::abs (s.sampleRate - currentSampleRate) > 0.5;
}

//==============================================================================
void PitchformProcessor::processBlock (juce::AudioBuffer<float>& buffer, juce::MidiBuffer&)
{
    juce::ScopedNoDenormals noDenormals;
    const int n = buffer.getNumSamples();
    const int numIn = getTotalNumInputChannels();
    const int numOut = getTotalNumOutputChannels();

    if (numIn == 1 && numOut > 1)
        buffer.copyFrom (1, 0, buffer, 0, 0, n);

    // host transport
    int64_t t = 0;
    bool playing = false;
    if (auto* ph = getPlayHead())
    {
        if (auto pos = ph->getPosition())
        {
            playing = pos->getIsPlaying();
            if (auto ts = pos->getTimeInSamples()) t = *ts;
            if (auto bpm = pos->getBpm()) hostBpm.store (*bpm);
            if (auto sig = pos->getTimeSignature()) { tsNumerator.store (sig->numerator); tsDenominator.store (sig->denominator); }
        }
    }
    hostPlaying.store (playing);
    if (playing) playheadSample.store (t);

    if (n > monoSize || n <= 0)
        return;

    // ---- transfer: record and let the input through -------------------------
    if (transferArmed.load())
    {
        if (playing)
        {
            auto* L = buffer.getReadPointer (0);
            auto* R = buffer.getReadPointer (juce::jmin (1, buffer.getNumChannels() - 1));
            for (int i = 0; i < n; ++i) mono[i] = 0.5f * (L[i] + R[i]);

            const juce::SpinLock::ScopedTryLockType lock (recordLock);
            if (lock.isLocked())
            {
                recording.write (t, mono.get(), n);
                playedDuringTransfer.store (true);

                int64_t cur = writtenStart.load();
                if (cur < 0 || t < cur) writtenStart.store (t);
                if (t + n > writtenEnd.load()) writtenEnd.store (t + n);
            }

            for (int i = 0; i < n; ++i)
                if (liveDetector.process (mono[i]))
                {
                    const auto& r = liveDetector.getResult();
                    if (r.voiced && r.levelDb > -50.0)
                    {
                        int s1, n1, s2, n2;
                        liveFifo.prepareToWrite (1, s1, n1, s2, n2);
                        if (n1 > 0)
                        {
                            liveBuffer[(size_t) s1] = { t + i, (float) pp::hzToNote (r.frequency) };
                            liveFifo.finishedWrite (1);
                        }
                    }
                }
        }
        return;
    }

    // ---- playback of the edited vocal --------------------------------------
    if (! playing || bypassParam->get())
        return;

    const juce::SpinLock::ScopedTryLockType lock (renderLock);
    if (! lock.isLocked() || render == nullptr || std::abs (render->sampleRate - currentSampleRate) > 0.5)
        return;

    const int64_t rs = render->start, re = render->start + (int64_t) render->data.size();
    if (t + n <= rs || t >= re)
        return;

    for (int i = 0; i < n; ++i)
    {
        const int64_t ts = t + i;
        if (ts < rs || ts >= re) continue;
        const float v = render->data[(size_t) (ts - rs)];
        for (int ch = 0; ch < buffer.getNumChannels(); ++ch)
            buffer.setSample (ch, i, v);
    }
}

//==============================================================================
void PitchformProcessor::installRender (std::unique_ptr<RenderedAudio> r)
{
    {
        const juce::SpinLock::ScopedLockType lock (renderLock);
        std::swap (render, r);
    }
    // the old render is freed here, outside the lock
}

void PitchformProcessor::startTransfer()
{
    if (transferArmed.load()) return;
    if (! session.getSource().valid() || recordingSampleRate <= 0.0 || std::abs (recordingSampleRate - currentSampleRate) > 0.5)
    {
        // a new recording (or a sample-rate change): start fresh
        {
            const juce::SpinLock::ScopedLockType lock (recordLock);
            recording.clear();
        }
        if (session.getSource().valid()) session.clear();
        recordingSampleRate = currentSampleRate;
    }
    recording.refillPool();
    {
        int s1, n1, s2, n2;                       // drop old live-view points
        liveFifo.prepareToRead (liveFifo.getNumReady(), s1, n1, s2, n2);
        liveFifo.finishedRead (n1 + n2);
    }
    writtenStart.store (-1);
    writtenEnd.store (-1);
    playedDuringTransfer.store (false);
    transferArmed.store (true);
}

void PitchformProcessor::stopTransfer()
{
    if (! transferArmed.load()) return;
    transferArmed.store (false);
    {
        const juce::SpinLock::ScopedLockType lock (recordLock); // wait for the audio thread to finish writing
    }
    if (writtenStart.load() >= 0)
        session.analyseRecording (recordingSampleRate, writtenStart.load(), writtenEnd.load());
}

void PitchformProcessor::clearRecording()
{
    transferArmed.store (false);
    {
        const juce::SpinLock::ScopedLockType lock (recordLock);
        recording.clear();
    }
    session.clear();
    installRender (nullptr);
}

void PitchformProcessor::timerCallback()
{
    if (transferArmed.load())
    {
        recording.refillPool();
        // transport stopped after recording something: finish the transfer
        if (playedDuringTransfer.load() && ! hostPlaying.load())
            stopTransfer();
    }
}

//==============================================================================
// State: notes + the recorded audio (FLAC, 24-bit) so a project is self-contained
void PitchformProcessor::getStateInformation (juce::MemoryBlock& dest)
{
    juce::ValueTree state ("Pitchform");
    state.setProperty ("version", 1, nullptr);
    state.setProperty ("bypass", bypassParam->get(), nullptr);

    const auto& src = session.getSource();
    if (src.valid())
    {
        state.setProperty ("sampleRate", src.sampleRate, nullptr);
        state.setProperty ("start", juce::String ((juce::int64) src.start), nullptr);
        state.setProperty ("hop", src.analysis->hop, nullptr);

        if (flacCacheSource != src.audio)
        {
            flacCache.reset();
            std::unique_ptr<juce::OutputStream> os = std::make_unique<juce::MemoryOutputStream> (flacCache, false);
            juce::FlacAudioFormat format;
            auto writer = format.createWriterFor (os, juce::AudioFormatWriterOptions{}
                                                          .withSampleRate (src.sampleRate)
                                                          .withNumChannels (1)
                                                          .withBitsPerSample (24)
                                                          .withQualityOptionIndex (5));
            if (writer != nullptr)
            {
                const int block = 65536;
                for (size_t pos = 0; pos < src.audio->size(); pos += block)
                {
                    const int num = (int) std::min<size_t> (block, src.audio->size() - pos);
                    const float* p[] = { src.audio->data() + pos };
                    writer->writeFromFloatArrays (p, 1, num);
                }
                writer.reset(); // flush
                flacCacheSource = src.audio;
            }
        }
        const auto& flac = flacCache;
        state.setProperty ("audio", flac, nullptr);
        state.setProperty ("length", juce::String ((juce::int64) src.audio->size()), nullptr);

        juce::ValueTree notesTree ("Notes");
        for (const auto& n : session.getNotes())
        {
            juce::ValueTree t ("N");
            t.setProperty ("s", n.start, nullptr);
            t.setProperty ("e", n.end, nullptr);
            t.setProperty ("o", n.origSemi, nullptr);
            t.setProperty ("c", n.center, nullptr);
            t.setProperty ("p", n.semi, nullptr);
            t.setProperty ("ca", n.centerAmt, nullptr);
            t.setProperty ("da", n.driftAmt, nullptr);
            t.setProperty ("v", n.vibrato, nullptr);
            t.setProperty ("f", n.formant, nullptr);
            notesTree.appendChild (t, nullptr);
        }
        state.appendChild (notesTree, nullptr);
    }

    juce::MemoryOutputStream mos (dest, false);
    state.writeToStream (mos);
}

void PitchformProcessor::setStateInformation (const void* data, int size)
{
    auto state = juce::ValueTree::readFromData (data, (size_t) size);
    if (! state.hasType ("Pitchform")) return;

    bypassParam->setValueNotifyingHost (state.getProperty ("bypass", false) ? 1.0f : 0.0f);

    const auto* flac = state.getProperty ("audio").getBinaryData();
    if (flac == nullptr || flac->getSize() == 0) return;

    const double sr = state.getProperty ("sampleRate", 48000.0);
    const int64_t start = state.getProperty ("start", "0").toString().getLargeIntValue();
    const int64_t length = state.getProperty ("length", "0").toString().getLargeIntValue();

    std::vector<float> audio;
    {
        juce::FlacAudioFormat format;
        std::unique_ptr<juce::AudioFormatReader> reader (
            format.createReaderFor (new juce::MemoryInputStream (*flac, false), true));
        if (reader == nullptr) return;
        const int64_t len = length > 0 ? juce::jmin (length, (int64_t) reader->lengthInSamples) : (int64_t) reader->lengthInSamples;
        audio.assign ((size_t) len, 0.0f);
        float* dest[] = { audio.data() };
        reader->read (dest, 1, 0, (int) len);
    }

    std::vector<pf::Note> notes;
    for (auto t : state.getChildWithName ("Notes"))
    {
        pf::Note n;
        n.start = t.getProperty ("s");
        n.end = t.getProperty ("e");
        n.origSemi = t.getProperty ("o");
        n.center = (float) (double) t.getProperty ("c");
        n.semi = t.getProperty ("p");
        n.centerAmt = (float) (double) t.getProperty ("ca");
        n.driftAmt = (float) (double) t.getProperty ("da");
        n.vibrato = (float) (double) t.getProperty ("v", 1.0);
        n.formant = (float) (double) t.getProperty ("f");
        notes.push_back (n);
    }

    transferArmed.store (false);
    {
        const juce::SpinLock::ScopedLockType lock (recordLock);
        recording.clear();
        recording.setFrom (start, audio.data(), (int64_t) audio.size());
    }
    recordingSampleRate = sr;

    auto restore = [this, a = std::move (audio), start, sr, nn = std::move (notes)]() mutable
    {
        session.restore (std::move (a), start, sr, std::move (nn));
    };
    if (juce::MessageManager::getInstance()->isThisTheMessageThread())
        restore();
    else
        juce::MessageManager::callAsync (std::move (restore));
}

//==============================================================================
juce::AudioProcessorEditor* PitchformProcessor::createEditor()
{
    return new PitchformEditor (*this);
}

juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new PitchformProcessor();
}
