// Pitchform - DSP core (no JUCE dependency, unit-testable)
//   analyse()  : offline pitch tracking (YIN) of a mono recording
//   segment()  : turns the pitch track into notes
//   buildEditCurves(): per-frame pitch change (semitones) + formant shift from note edits
//   render()   : TD-PSOLA pitch shifting (keeps formants), with optional formant shift
#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <string>
#include <vector>

namespace pf
{
constexpr double kPi = 3.14159265358979323846;

inline std::string noteName (int midi)   // Ableton naming: 60 = C3
{
    static const char* names[] = { "C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B" };
    const int pc = ((midi % 12) + 12) % 12;
    const int oct = (int) std::floor (midi / 12.0) - 2;
    return std::string (names[pc]) + std::to_string (oct);
}

inline double hzToMidi (double hz) { return 69.0 + 12.0 * std::log2 (hz / 440.0); }
inline double midiToHz (double m)  { return 440.0 * std::pow (2.0, (m - 69.0) / 12.0); }

//==============================================================================
struct Frame
{
    float midi    = 0.0f;   // detected pitch (valid when voiced)
    float rmsDb   = -120.0f;
    bool  voiced  = false;
};

struct Analysis
{
    double sampleRate = 48000.0;
    int hop = 256;                 // samples between frames
    std::vector<Frame> frames;     // frame k is centred on sample k * hop

    int frameOfSample (int64_t s) const { return (int) std::lround ((double) s / hop); }
};

struct Note
{
    int start = 0, end = 0;        // frames [start, end)
    int   origSemi = 60;           // detected note (rounded)
    float center = 60.0f;          // detected centre pitch (float)
    // edits
    int   semi = 60;               // note it should sit on
    float centerAmt = 0.0f;        // 0..1  remove the centre offset
    float driftAmt  = 0.0f;        // 0..1  flatten slow pitch drift
    float vibrato   = 1.0f;        // 0..2  vibrato scale
    float formant   = 0.0f;        // semitones

    float offset() const { return center - (float) origSemi; }
    float displayPitch() const { return (float) semi + offset() * (1.0f - centerAmt); }
    bool isEdited() const
    {
        return semi != origSemi || centerAmt > 0.0005f || driftAmt > 0.0005f
            || std::abs (vibrato - 1.0f) > 0.0005f || std::abs (formant) > 0.0005f;
    }
};

//==============================================================================
namespace detail
{
struct Biquad
{
    double b0 = 1, b1 = 0, b2 = 0, a1 = 0, a2 = 0, z1 = 0, z2 = 0;
    void lowpass (double sr, double f, double q = 0.7071)
    {
        f = std::min (f, sr * 0.45);
        const double w = 2 * kPi * f / sr, c = std::cos (w), al = std::sin (w) / (2 * q), a0 = 1 + al;
        b0 = (1 - c) * 0.5 / a0; b1 = (1 - c) / a0; b2 = b0; a1 = -2 * c / a0; a2 = (1 - al) / a0;
    }
    double run (double x) { const double y = b0 * x + z1; z1 = b1 * x - a1 * y + z2; z2 = b2 * x - a2 * y; return y; }
};

inline float median (std::vector<float> v)
{
    if (v.empty()) return 0.0f;
    std::nth_element (v.begin(), v.begin() + (long) v.size() / 2, v.end());
    return v[v.size() / 2];
}
}

//==============================================================================
inline Analysis analyse (const float* x, int64_t n, double sr, double lowHz = 65.0, double highHz = 1100.0)
{
    Analysis a;
    a.sampleRate = sr;
    a.hop = std::max (64, (int) std::lround (sr * 0.005));   // 5 ms
    const int numFrames = (int) (n / a.hop) + 1;
    a.frames.assign ((size_t) numFrames, Frame{});
    if (n <= 0) return a;

    // decimate to ~11 kHz for the pitch search
    const int D = std::max (1, (int) std::floor (sr / 11025.0));
    const double dsr = sr / D;
    detail::Biquad l1, l2;
    l1.lowpass (sr, dsr * 0.4); l2.lowpass (sr, dsr * 0.4);
    std::vector<float> y ((size_t) (n / D + 1));
    for (int64_t i = 0, j = 0; i < n; ++i)
    {
        const double v = l2.run (l1.run (x[i]));
        if (i % D == 0) y[(size_t) j++] = (float) v;
    }

    const int minTau = std::max (2, (int) std::floor (dsr / highHz));
    const int maxTau = (int) std::ceil (dsr / lowHz);
    const int W = maxTau;
    std::vector<float> d ((size_t) maxTau + 2), frame ((size_t) (W + maxTau + 2));
    const int64_t ny = (int64_t) y.size();

    // level
    double peakDb = -120.0;
    const int rmsHalf = a.hop;
    for (int k = 0; k < numFrames; ++k)
    {
        const int64_t c = (int64_t) k * a.hop;
        double e = 0; int cnt = 0;
        for (int64_t i = std::max<int64_t> (0, c - rmsHalf); i < std::min<int64_t> (n, c + rmsHalf); ++i) { e += (double) x[i] * x[i]; ++cnt; }
        const double rms = cnt ? std::sqrt (e / cnt) : 0.0;
        a.frames[(size_t) k].rmsDb = rms > 1e-7 ? (float) (20 * std::log10 (rms)) : -140.0f;
        peakDb = std::max (peakDb, (double) a.frames[(size_t) k].rmsDb);
    }
    const float gate = (float) std::max (-60.0, peakDb - 42.0);

    for (int k = 0; k < numFrames; ++k)
    {
        auto& f = a.frames[(size_t) k];
        if (f.rmsDb < gate) continue;

        const int64_t c = (int64_t) k * a.hop / D;
        const int64_t s0 = c - (W + maxTau) / 2;
        for (int i = 0; i < W + maxTau + 1; ++i)
        {
            const int64_t idx = s0 + i;
            frame[(size_t) i] = (idx >= 0 && idx < ny) ? y[(size_t) idx] : 0.0f;
        }
        const float* p = frame.data();
        for (int tau = 1; tau <= maxTau; ++tau)
        {
            float s = 0;
            for (int j = 0; j < W; ++j) { const float t = p[j] - p[j + tau]; s += t * t; }
            d[(size_t) tau] = s;
        }
        double run = 0;
        for (int tau = 1; tau <= maxTau; ++tau)
        {
            run += d[(size_t) tau];
            d[(size_t) tau] = run > 0 ? (float) (d[(size_t) tau] * tau / run) : 1.0f;
        }
        // global minimum, then the shortest period whose dip is nearly as deep
        // (avoids both octave-up errors from strong 2nd harmonics and octave-down errors)
        int gmin = minTau;
        for (int tau = minTau; tau <= maxTau; ++tau) if (d[(size_t) tau] < d[(size_t) gmin]) gmin = tau;
        if (d[(size_t) gmin] > 0.35f) continue;
        int best = gmin;
        const float accept = std::min (0.1f, d[(size_t) gmin] + 0.04f);
        for (int tau = minTau; tau < gmin; ++tau)
            if (d[(size_t) tau] < accept)
            {
                while (tau + 1 <= maxTau && d[(size_t) tau + 1] < d[(size_t) tau]) ++tau;
                best = tau; break;
            }

        double t = best;
        if (best > 1 && best < maxTau)
        {
            const double s0v = d[(size_t) best - 1], s1 = d[(size_t) best], s2 = d[(size_t) best + 1];
            const double den = s0v - 2 * s1 + s2;
            if (std::abs (den) > 1e-12) t = best + 0.5 * (s0v - s2) / den;
        }
        f.midi = (float) hzToMidi (dsr / t);
        f.voiced = true;
    }

    auto& F = a.frames;
    // octave-jump repair: short runs ~12 st away from both neighbours
    for (int k = 1; k + 1 < numFrames; ++k)
    {
        if (! F[(size_t) k].voiced) continue;
        const float prev = F[(size_t) k - 1].voiced ? F[(size_t) k - 1].midi : F[(size_t) k].midi;
        for (float oct : { 12.0f, -12.0f })
            if (std::abs (F[(size_t) k].midi - (prev + oct)) < 1.0f)
                F[(size_t) k].midi -= oct;
    }
    // median filter (5)
    std::vector<float> med ((size_t) numFrames);
    for (int k = 0; k < numFrames; ++k)
    {
        if (! F[(size_t) k].voiced) { med[(size_t) k] = 0; continue; }
        std::vector<float> w;
        for (int j = k - 2; j <= k + 2; ++j)
            if (j >= 0 && j < numFrames && F[(size_t) j].voiced) w.push_back (F[(size_t) j].midi);
        med[(size_t) k] = detail::median (w);
    }
    for (int k = 0; k < numFrames; ++k) if (F[(size_t) k].voiced) F[(size_t) k].midi = med[(size_t) k];

    // fill short unvoiced gaps (<= 6 frames) between close pitches
    for (int k = 0; k < numFrames; )
    {
        if (F[(size_t) k].voiced) { ++k; continue; }
        int e = k; while (e < numFrames && ! F[(size_t) e].voiced) ++e;
        if (k > 0 && e < numFrames && e - k <= 6 && std::abs (F[(size_t) k - 1].midi - F[(size_t) e].midi) < 2.0f)
            for (int j = k; j < e; ++j)
            {
                const float t = (float) (j - k + 1) / (float) (e - k + 1);
                F[(size_t) j].midi = F[(size_t) k - 1].midi * (1 - t) + F[(size_t) e].midi * t;
                F[(size_t) j].voiced = true;
            }
        k = e;
    }
    // drop voiced runs shorter than 8 frames (40 ms)
    for (int k = 0; k < numFrames; )
    {
        if (! F[(size_t) k].voiced) { ++k; continue; }
        int e = k; while (e < numFrames && F[(size_t) e].voiced) ++e;
        if (e - k < 8) for (int j = k; j < e; ++j) F[(size_t) j].voiced = false;
        k = e;
    }
    return a;
}

//==============================================================================
inline void computeNoteStats (const Analysis& a, Note& n)
{
    std::vector<float> v;
    const int len = n.end - n.start;
    const int trim = len / 7;
    for (int k = n.start + trim; k < n.end - trim; ++k)
        if (a.frames[(size_t) k].voiced) v.push_back (a.frames[(size_t) k].midi);
    if (v.empty())
        for (int k = n.start; k < n.end; ++k)
            if (a.frames[(size_t) k].voiced) v.push_back (a.frames[(size_t) k].midi);
    n.center = v.empty() ? 60.0f : detail::median (v);
    n.origSemi = (int) std::lround (n.center);
    n.semi = n.origSemi;
}

inline std::vector<Note> segment (const Analysis& a)
{
    std::vector<Note> notes;
    const auto& F = a.frames;
    const int nf = (int) F.size();

    for (int k = 0; k < nf; )
    {
        if (! F[(size_t) k].voiced) { ++k; continue; }
        int e = k; while (e < nf && F[(size_t) e].voiced) ++e;

        // smoothed pitch over the run
        std::vector<float> s ((size_t) (e - k));
        for (int i = k; i < e; ++i)
        {
            std::vector<float> w;
            for (int j = std::max (k, i - 3); j <= std::min (e - 1, i + 3); ++j) w.push_back (F[(size_t) j].midi);
            s[(size_t) (i - k)] = detail::median (w);
        }

        std::vector<int> cuts;

        // pitch-change cuts
        int noteStart = k;
        for (int i = k + 8; i < e - 8; ++i)
        {
            std::vector<float> cur;
            for (int j = std::max (noteStart, i - 40); j < i; ++j) cur.push_back (s[(size_t) (j - k)]);
            const float ref = detail::median (cur);
            const float dv = s[(size_t) (i - k)] - ref;
            if (std::abs (dv) < 0.85f || i - noteStart < 8) continue;

            bool stays = true;
            for (int j = i; j < std::min (e, i + 12); ++j)
            {
                const float dj = s[(size_t) (j - k)] - ref;
                if (std::abs (dj) < 0.6f || (dj > 0) != (dv > 0)) { stays = false; break; }
            }
            if (! stays) continue;

            // cut where the glide crosses halfway
            const float target = detail::median (std::vector<float> (s.begin() + (i - k), s.begin() + std::min (e, i + 12) - k));
            int c = i;
            for (int j = i; j > noteStart + 4; --j)
                if (std::abs (s[(size_t) (j - k)] - ref) < std::abs (target - ref) * 0.5f) { c = j + 1; break; }
            cuts.push_back (c);
            noteStart = c;
            i = c + 8;
        }

        // energy-dip cuts (repeated notes on the same pitch)
        for (int i = k + 8; i < e - 8; ++i)
        {
            const float v = F[(size_t) i].rmsDb;
            bool isMin = true;
            for (int j = i - 3; j <= i + 3; ++j) if (F[(size_t) j].rmsDb < v) { isMin = false; break; }
            if (! isMin) continue;
            float before = -200, after = -200;
            for (int j = std::max (k, i - 30); j < i; ++j) before = std::max (before, F[(size_t) j].rmsDb);
            for (int j = i + 1; j < std::min (e, i + 30); ++j) after = std::max (after, F[(size_t) j].rmsDb);
            if (before - v > 9.0f && after - v > 9.0f)
            {
                bool near = false;
                for (int c : cuts) if (std::abs (c - i) < 10) near = true;
                if (! near) cuts.push_back (i);
            }
        }

        std::sort (cuts.begin(), cuts.end());
        int st = k;
        cuts.push_back (e);
        for (int c : cuts)
        {
            if (c - st >= 8)
            {
                Note n; n.start = st; n.end = c;
                computeNoteStats (a, n);
                notes.push_back (n);
                st = c;
            }
        }
        if (! notes.empty() && notes.back().end < e && notes.back().start >= k)
            notes.back().end = e;
        k = e;
    }
    return notes;
}

//==============================================================================
struct EditCurves
{
    std::vector<float> delta;     // semitones per frame
    std::vector<float> formant;   // semitones per frame
};

inline EditCurves buildEditCurves (const Analysis& a, const std::vector<Note>& notes)
{
    const int nf = (int) a.frames.size();
    EditCurves c;
    c.delta.assign ((size_t) nf, 0.0f);
    c.formant.assign ((size_t) nf, 0.0f);

    for (const auto& n : notes)
    {
        if (! n.isEdited()) continue;
        const int s = std::max (0, n.start), e = std::min (nf, n.end);
        std::vector<float> dv ((size_t) std::max (0, e - s), 0.0f);
        for (int k = s; k < e; ++k)
            dv[(size_t) (k - s)] = a.frames[(size_t) k].voiced ? a.frames[(size_t) k].midi - n.center : 0.0f;

        // slow drift = two moving averages (~185 ms and ~155 ms) -> removes 5-8 Hz vibrato
        std::vector<float> trend (dv.size(), 0.0f), tmp (dv.size(), 0.0f);
        auto movingAverage = [&] (const std::vector<float>& in, std::vector<float>& outV, int R)
        {
            for (int k = s; k < e; ++k)
            {
                double sum = 0; int cnt = 0;
                for (int j = std::max (s, k - R); j < std::min (e, k + R + 1); ++j)
                    if (a.frames[(size_t) j].voiced) { sum += in[(size_t) (j - s)]; ++cnt; }
                outV[(size_t) (k - s)] = cnt ? (float) (sum / cnt) : 0.0f;
            }
        };
        movingAverage (dv, tmp, 18);
        movingAverage (tmp, trend, 15);

        for (int k = s; k < e; ++k)
        {
            if (! a.frames[(size_t) k].voiced) continue;
            const float drift = trend[(size_t) (k - s)];
            const float vib = dv[(size_t) (k - s)] - drift;
            const float target = (float) n.semi + n.offset() * (1.0f - n.centerAmt)
                               + drift * (1.0f - n.driftAmt) + vib * n.vibrato;
            c.delta[(size_t) k] = target - a.frames[(size_t) k].midi;
            c.formant[(size_t) k] = n.formant;
        }
    }

    // soften jumps at note boundaries
    auto smooth = [nf] (std::vector<float>& v)
    {
        std::vector<float> o (v.size());
        for (int k = 0; k < nf; ++k)
        {
            double s = 0; int cnt = 0;
            for (int j = std::max (0, k - 3); j <= std::min (nf - 1, k + 3); ++j) { s += v[(size_t) j]; ++cnt; }
            o[(size_t) k] = (float) (s / cnt);
        }
        v.swap (o);
    };
    smooth (c.delta);
    smooth (c.formant);
    return c;
}

//==============================================================================
// TD-PSOLA render. Output has the same length as the input.
inline std::vector<float> render (const float* x, int64_t n, const Analysis& a, const EditCurves& ec)
{
    std::vector<float> out (x, x + n);
    const auto& F = a.frames;
    const int nf = (int) F.size();
    const double sr = a.sampleRate;
    const int hop = a.hop;

    auto frameAt = [&] (double sample) { return std::clamp (sample / hop, 0.0, (double) (nf - 1)); };
    auto lerpF = [&] (double fpos, auto get)
    {
        const int i = (int) fpos; const int j = std::min (nf - 1, i + 1); const double t = fpos - i;
        return get (i) * (1 - t) + get (j) * t;
    };

    for (int k = 0; k < nf; )
    {
        if (! F[(size_t) k].voiced) { ++k; continue; }
        int e = k; while (e < nf && F[(size_t) e].voiced) ++e;

        bool edited = false;
        for (int j = k; j < e && ! edited; ++j)
            if (std::abs (ec.delta[(size_t) j]) > 0.002f || std::abs (ec.formant[(size_t) j]) > 0.002f) edited = true;
        if (! edited) { k = e; continue; }

        const int64_t rs = std::max<int64_t> (0, (int64_t) k * hop - hop / 2);
        const int64_t re = std::min<int64_t> (n, (int64_t) (e - 1) * hop + hop / 2);
        if (re - rs < 64) { k = e; continue; }

        auto periodAt = [&] (double s)
        {
            const double fp = frameAt (s);
            const double m = lerpF (fp, [&] (int i) { return (double) (F[(size_t) i].voiced ? F[(size_t) i].midi : F[(size_t) k].midi); });
            return sr / midiToHz (m);
        };

        // analysis marks on positive peaks, one per period
        std::vector<int64_t> marks;
        {
            double T = periodAt ((double) rs);
            int64_t best = rs; float bv = -1e9f;
            for (int64_t i = rs; i < std::min (re, rs + (int64_t) T); ++i) if (x[i] > bv) { bv = x[i]; best = i; }
            int64_t m = best;
            while (m < re)
            {
                marks.push_back (m);
                T = periodAt ((double) m);
                const int64_t pred = m + (int64_t) std::lround (T);
                const int64_t w = (int64_t) (T * 0.2);
                int64_t bm = pred; float bvv = -1e9f;
                for (int64_t i = std::max (m + 1, pred - w); i <= std::min (n - 1, pred + w); ++i) if (x[i] > bvv) { bvv = x[i]; bm = i; }
                if (bm <= m) bm = pred;
                m = bm;
            }
        }
        if (marks.size() < 3) { k = e; continue; }

        const int64_t pad = (int64_t) (periodAt ((double) rs) * 2 + 8);
        const int64_t os = std::max<int64_t> (0, rs - pad), oe = std::min<int64_t> (n, re + pad);
        std::vector<float> acc ((size_t) (oe - os), 0.0f), wsum ((size_t) (oe - os), 0.0f);

        double t = (double) marks.front();
        size_t mi = 0;
        while (t < (double) re)
        {
            while (mi + 1 < marks.size() && std::abs ((double) marks[mi + 1] - t) < std::abs ((double) marks[mi] - t)) ++mi;
            const int64_t mk = marks[mi];
            const double Tin = (mi + 1 < marks.size()) ? (double) (marks[mi + 1] - marks[mi])
                                                       : (mi > 0 ? (double) (marks[mi] - marks[mi - 1]) : periodAt ((double) mk));
            const double fp = frameAt (t);
            const double dlt = lerpF (fp, [&] (int i) { return (double) ec.delta[(size_t) i]; });
            const double fo  = lerpF (fp, [&] (int i) { return (double) ec.formant[(size_t) i]; });
            const double ratio = std::pow (2.0, dlt / 12.0);
            const double ff = std::pow (2.0, fo / 12.0);
            const double Lo = Tin / ff;                    // grain half-length in output samples
            const int64_t c = (int64_t) std::lround (t);

            for (int64_t j = (int64_t) -Lo; j <= (int64_t) Lo; ++j)
            {
                const int64_t o = c + j;
                if (o < os || o >= oe) continue;
                const double src = (double) mk + (double) j * ff;
                const int64_t s0 = (int64_t) std::floor (src);
                if (s0 < 0 || s0 + 1 >= n) continue;
                const double fr = src - (double) s0;
                const double v = x[s0] * (1 - fr) + x[s0 + 1] * fr;
                const double u = ((double) j + Lo) / (2 * Lo);
                const double w = 0.5 - 0.5 * std::cos (2 * kPi * u);
                acc[(size_t) (o - os)] += (float) (v * w);
                wsum[(size_t) (o - os)] += (float) w;
            }
            t += std::max (8.0, Tin / ratio);
        }

        // blend: ramps of 10 ms at the region edges
        const double ramp = sr * 0.010;
        for (int64_t i = rs; i < re; ++i)
        {
            const size_t q = (size_t) (i - os);
            const float y = acc[q] / std::max (1.0f, wsum[q]);
            const double m = std::min (1.0, std::min ((double) (i - rs), (double) (re - 1 - i)) / ramp);
            out[(size_t) i] = (float) (m * y + (1 - m) * x[i]);
        }
        k = e;
    }
    return out;
}

} // namespace pf
