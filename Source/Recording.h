#pragma once

#include <juce_audio_basics/juce_audio_basics.h>
#include <algorithm>
#include <array>
#include <atomic>
#include <memory>
#include <vector>

// Mono audio recorded against the host timeline (sample positions from song start).
// Storage is split into chunks that are allocated on the message thread and handed
// to the audio thread through a lock-free FIFO, so writing never allocates.
class Recording
{
public:
    static constexpr int chunkSize = 1 << 15;                       // 32768 samples
    static constexpr int64_t maxSamples = (int64_t) 60 * 60 * 192000; // 1 hour at 192 kHz

    Recording()
        : table ((size_t) (maxSamples / chunkSize + 1))
    {
        for (auto& t : table) t.store (nullptr);
    }

    // ---- message thread ------------------------------------------------------
    // keep enough free chunks ready for the audio thread
    void refillPool (int wanted = 64)
    {
        int free1, size1, free2, size2;
        while (fifo.getNumReady() < wanted && fifo.getFreeSpace() > 0)
        {
            auto chunk = std::make_unique<float[]> ((size_t) chunkSize);
            std::fill (chunk.get(), chunk.get() + chunkSize, 0.0f);
            fifo.prepareToWrite (1, free1, size1, free2, size2);
            if (size1 == 0) break;
            pool[(size_t) free1] = chunk.get();
            fifo.finishedWrite (1);
            owned.push_back (std::move (chunk));
        }
    }

    // fill from a contiguous block (used when loading a saved project)
    void setFrom (int64_t start, const float* data, int64_t n)
    {
        for (int64_t i = 0; i < n; )
        {
            const int64_t t = start + i;
            const int64_t c = t / chunkSize;
            if (c < 0 || c >= (int64_t) table.size()) break;
            float* p = table[(size_t) c].load();
            if (p == nullptr)
            {
                auto chunk = std::make_unique<float[]> ((size_t) chunkSize);
                std::fill (chunk.get(), chunk.get() + chunkSize, 0.0f);
                p = chunk.get();
                owned.push_back (std::move (chunk));
                table[(size_t) c].store (p);
            }
            const int off = (int) (t % chunkSize);
            const int num = (int) std::min<int64_t> (n - i, chunkSize - off);
            std::copy (data + i, data + i + num, p + off);
            i += num;
        }
        extendRange (start, start + n);
    }

    // copy [start, end) into a vector (missing chunks are silence)
    std::vector<float> copyRange (int64_t start, int64_t end) const
    {
        std::vector<float> out ((size_t) std::max<int64_t> (0, end - start), 0.0f);
        for (int64_t i = 0; i < (int64_t) out.size(); )
        {
            const int64_t t = start + i;
            const int64_t c = t / chunkSize;
            const int off = (int) (t % chunkSize);
            const int num = (int) std::min<int64_t> ((int64_t) out.size() - i, chunkSize - off);
            if (c >= 0 && c < (int64_t) table.size())
                if (const float* p = table[(size_t) c].load())
                    std::copy (p + off, p + off + num, out.begin() + i);
            i += num;
        }
        return out;
    }

    // only call while nothing is being recorded
    void clear()
    {
        for (auto& t : table) t.store (nullptr);
        int s1, n1, s2, n2;
        fifo.prepareToRead (fifo.getNumReady(), s1, n1, s2, n2);
        fifo.finishedRead (n1 + n2);
        owned.clear();
        firstSample.store (-1);
        lastSample.store (-1);
    }

    bool isEmpty() const        { return firstSample.load() < 0; }
    int64_t getStart() const    { return firstSample.load(); }
    int64_t getEnd() const      { return lastSample.load(); }

    // ---- audio thread --------------------------------------------------------
    void write (int64_t timelineStart, const float* data, int n)
    {
        for (int i = 0; i < n; )
        {
            const int64_t t = timelineStart + i;
            if (t < 0) { ++i; continue; }
            const int64_t c = t / chunkSize;
            if (c >= (int64_t) table.size()) return;

            float* p = table[(size_t) c].load (std::memory_order_acquire);
            if (p == nullptr)
            {
                int s1, n1, s2, n2;
                fifo.prepareToRead (1, s1, n1, s2, n2);
                if (n1 == 0) return;                     // pool empty: drop (message thread will refill)
                p = pool[(size_t) s1];
                fifo.finishedRead (1);
                table[(size_t) c].store (p, std::memory_order_release);
            }
            const int off = (int) (t % chunkSize);
            const int num = std::min (n - i, chunkSize - off);
            std::copy (data + i, data + i + num, p + off);
            i += num;
        }
        extendRange (timelineStart < 0 ? 0 : timelineStart, timelineStart + n);
    }

private:
    void extendRange (int64_t s, int64_t e)
    {
        int64_t cur = firstSample.load();
        while ((cur < 0 || s < cur) && ! firstSample.compare_exchange_weak (cur, s)) {}
        cur = lastSample.load();
        while (e > cur && ! lastSample.compare_exchange_weak (cur, e)) {}
    }

    std::vector<std::atomic<float*>> table;
    std::array<float*, 256> pool {};
    juce::AbstractFifo fifo { 256 };
    std::vector<std::unique_ptr<float[]>> owned;
    std::atomic<int64_t> firstSample { -1 }, lastSample { -1 };
};
