// Streaming pitch detector (from Pitchpan), used for the live view while transferring
#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <string>
#include <vector>

namespace pp
{
constexpr double kPi = 3.14159265358979323846;

//==============================================================================
// Note helpers. Naming follows Ableton Live: MIDI 60 (middle C, 261.6 Hz) = "C3".
inline std::string noteName (int midi)
{
    static const char* names[] = { "C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B" };
    if (midi < 0) return "--";
    return std::string (names[midi % 12]) + std::to_string (midi / 12 - 2);
}

inline double noteToHz (double midi)   { return 440.0 * std::pow (2.0, (midi - 69.0) / 12.0); }
inline double hzToNote (double hz)     { return 69.0 + 12.0 * std::log2 (hz / 440.0); }

//==============================================================================
// Maps a note to a pan position in [-1, 1].
//   center : note that sits exactly in the middle
//   span   : semitones from the center needed to reach the maximum pan
//   width  : maximum pan amount, 0.01 .. 1.0
//   loop   : when past the edge, bounce back towards the other side
//   invert : swap left and right
inline float mapNoteToPan (int note, int center, float span, float width, bool loop, bool invert)
{
    span = std::max (span, 0.001f);
    double x = (double) (note - center) / (double) span;

    if (! loop)
    {
        x = std::clamp (x, -1.0, 1.0);
    }
    else
    {
        // triangle wave: ... -1 -> 1 -> -1 ...  (period 4)
        double y = std::fmod (x + 1.0, 4.0);
        if (y < 0.0) y += 4.0;
        x = (y <= 2.0) ? (y - 1.0) : (3.0 - y);
    }

    auto p = (float) x * width;
    return invert ? -p : p;
}

//==============================================================================
// Pan law. Gains are normalised so the centre position is unity gain
// (inserting the plugin does not change the level of a centred sound).
enum class PanLaw { minus3dB = 0, minus4_5dB, minus6dB, zero_dB };

inline double panLawCurve (double x, PanLaw law) // x: 0 = silent side, 1 = full side
{
    switch (law)
    {
        case PanLaw::minus3dB:   return std::sin (x * kPi * 0.5);
        case PanLaw::minus4_5dB: return std::sqrt (std::sin (x * kPi * 0.5) * x);
        case PanLaw::minus6dB:   return x;
        case PanLaw::zero_dB:    return std::min (1.0, 2.0 * x);
    }
    return x;
}

inline void panGains (float pan, PanLaw law, float& gainL, float& gainR)
{
    const double xr = (std::clamp ((double) pan, -1.0, 1.0) + 1.0) * 0.5;
    const double c  = panLawCurve (0.5, law);
    gainL = (float) (panLawCurve (1.0 - xr, law) / c);
    gainR = (float) (panLawCurve (xr, law) / c);
}

//==============================================================================
struct Biquad
{
    double b0 = 1, b1 = 0, b2 = 0, a1 = 0, a2 = 0, z1 = 0, z2 = 0;

    void setLowpass (double sampleRate, double freq, double q = 0.7071)
    {
        freq = std::min (freq, sampleRate * 0.45);
        const double w0 = 2.0 * kPi * freq / sampleRate;
        const double cw = std::cos (w0), alpha = std::sin (w0) / (2.0 * q);
        const double a0 = 1.0 + alpha;
        b0 = (1.0 - cw) * 0.5 / a0;
        b1 = (1.0 - cw) / a0;
        b2 = b0;
        a1 = -2.0 * cw / a0;
        a2 = (1.0 - alpha) / a0;
    }

    void reset() { z1 = z2 = 0; }

    double process (double x)
    {
        const double y = b0 * x + z1;
        z1 = b1 * x - a1 * y + z2;
        z2 = b2 * x - a2 * y;
        return y;
    }
};

//==============================================================================
// Monophonic pitch detector (YIN algorithm) running on a decimated signal.
// All memory is allocated in prepare(), so process() is real-time safe.
class PitchDetector
{
public:
    struct Result
    {
        bool   voiced     = false;
        double frequency  = 0.0;   // Hz
        double confidence = 0.0;   // 0..1
        double levelDb    = -120.0;
    };

    void prepare (double newSampleRate)
    {
        sampleRate = newSampleRate;
        // worst case sizes (see configure)
        const int maxSize = 4096;
        ring.assign ((size_t) maxSize * 2, 0.0f);
        frame.assign ((size_t) maxSize * 2, 0.0f);
        diff.assign ((size_t) maxSize + 2, 0.0f);
        configured = false;
        setRange (lowHz, highHz);
    }

    // Frequency range in which to look for the fundamental
    void setRange (double newLowHz, double newHighHz)
    {
        if (newHighHz < newLowHz) std::swap (newLowHz, newHighHz);
        newHighHz = std::max (newHighHz, newLowHz * 1.2);

        if (configured && std::abs (newLowHz - lowHz) < 1.0e-6 && std::abs (newHighHz - highHz) < 1.0e-6)
            return;

        lowHz = newLowHz;
        highHz = newHighHz;
        configure();
    }

    // Feed one input sample. Returns true when a new analysis result is ready.
    bool process (float input)
    {
        auto x = lp2.process (lp1.process (input));

        if (++decimCounter < decimation)
            return false;

        decimCounter = 0;
        ring[(size_t) writePos] = (float) x;
        writePos = (writePos + 1) % frameSize;
        if (filled < frameSize) ++filled;

        if (++hopCounter < hopSize || filled < frameSize)
            return false;

        hopCounter = 0;
        analyse();
        return true;
    }

    const Result& getResult() const     { return result; }
    double getDecimatedRate() const     { return decimRate; }
    int getLatencySamples() const       { return frameSize * decimation; }

    float threshold = 0.15f;

private:
    void configure()
    {
        // decimated rate: enough headroom above the highest fundamental, capped for CPU
        const double target = std::clamp (highHz * 6.0, 6000.0, 16000.0);
        decimation = std::max (1, (int) std::floor (sampleRate / target));
        decimRate  = sampleRate / decimation;

        minTau = std::max (2, (int) std::floor (decimRate / (highHz * 1.06)));
        maxTau = std::min (2048, (int) std::ceil (decimRate / (lowHz * 0.94)));
        window = std::max (maxTau, 64);
        frameSize = window + maxTau + 2;
        hopSize = std::max (32, window / 4);

        lp1.setLowpass (sampleRate, decimRate * 0.4);
        lp2.setLowpass (sampleRate, decimRate * 0.4);
        lp1.reset(); lp2.reset();
        std::fill (ring.begin(), ring.end(), 0.0f);
        writePos = filled = decimCounter = hopCounter = 0;
        result = {};
        configured = true;
    }

    void analyse()
    {
        // unroll ring buffer into a linear frame (oldest sample first)
        for (int i = 0; i < frameSize; ++i)
            frame[(size_t) i] = ring[(size_t) ((writePos + i) % frameSize)];

        const float* x = frame.data();

        double energy = 0.0;
        for (int i = 0; i < window; ++i) energy += (double) x[i] * x[i];
        const double rms = std::sqrt (energy / window);
        result.levelDb = rms > 1.0e-6 ? 20.0 * std::log10 (rms) : -120.0;

        // difference function
        for (int tau = 1; tau <= maxTau; ++tau)
        {
            const float* y = x + tau;
            float sum = 0.0f;
            for (int j = 0; j < window; ++j)
            {
                const float d = x[j] - y[j];
                sum += d * d;
            }
            diff[(size_t) tau] = sum;
        }

        // cumulative mean normalised difference
        diff[0] = 1.0f;
        double running = 0.0;
        for (int tau = 1; tau <= maxTau; ++tau)
        {
            running += diff[(size_t) tau];
            diff[(size_t) tau] = running > 0.0 ? (float) (diff[(size_t) tau] * tau / running) : 1.0f;
        }

        // absolute threshold: first dip below threshold, then walk to its local minimum
        int best = -1;
        for (int tau = minTau; tau <= maxTau; ++tau)
        {
            if (diff[(size_t) tau] < threshold)
            {
                while (tau + 1 <= maxTau && diff[(size_t) tau + 1] < diff[(size_t) tau])
                    ++tau;
                best = tau;
                break;
            }
        }

        if (best < 0)
        {
            result.voiced = false;
            result.confidence = 0.0;
            return;
        }

        // parabolic interpolation for sub-sample accuracy
        double refined = best;
        if (best > 1 && best < maxTau)
        {
            const double s0 = diff[(size_t) best - 1], s1 = diff[(size_t) best], s2 = diff[(size_t) best + 1];
            const double denom = s0 - 2.0 * s1 + s2;
            if (std::abs (denom) > 1.0e-12)
                refined = best + 0.5 * (s0 - s2) / denom;
        }

        result.voiced = true;
        result.frequency = decimRate / refined;
        result.confidence = std::clamp (1.0 - (double) diff[(size_t) best], 0.0, 1.0);
    }

    double sampleRate = 48000.0, decimRate = 8000.0;
    double lowHz = 41.2, highHz = 1046.5;
    bool configured = false;
    int decimation = 1, minTau = 2, maxTau = 200, window = 200, frameSize = 402, hopSize = 50;
    int writePos = 0, filled = 0, decimCounter = 0, hopCounter = 0;
    Biquad lp1, lp2;
    std::vector<float> ring, frame, diff;
    Result result;
};

//==============================================================================
// Turns a stream of detected pitches into a stable note number
// (avoids flicker between neighbouring notes and vibrato jitter).
class NoteTracker
{
public:
    // Returns the current stable note (-1 if none yet)
    int update (double midiFloat)
    {
        const int candidate = (int) std::lround (midiFloat);

        if (current >= 0 && std::abs (midiFloat - current) < 0.65)
        {
            pending = -1;
            pendingCount = 0;
            return current;
        }

        if (candidate == pending)
            ++pendingCount;
        else
        {
            pending = candidate;
            pendingCount = 1;
        }

        if (pendingCount >= confirmCount)
        {
            current = candidate;
            pending = -1;
            pendingCount = 0;
        }
        return current;
    }

    void clearPending()     { pending = -1; pendingCount = 0; }
    void reset()            { current = -1; clearPending(); }
    int getCurrent() const  { return current; }

    int confirmCount = 2;

private:
    int current = -1, pending = -1, pendingCount = 0;
};

} // namespace pp
