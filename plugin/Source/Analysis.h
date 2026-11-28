#pragma once
#include <juce_core/juce_core.h>
#include <juce_events/juce_events.h>
#include <atomic>
#include <array>
#include <vector>

// Lock-free hand-off of metering data from the audio thread to the editor.
// The audio thread summarises every BIN samples into one Bin; the editor keeps
// a history of bins and draws all views from it.

constexpr int BIN = 64;

struct Bin
{
    float inMax = 0, inMin = 0, outMax = 0, outMin = 0; // processing-domain (L/R or M/S) signal into / out of the clipper
    float bandIn[3] {}, bandOut[3] {};                   // per-band peak level before / after the band clipper
    float sumIn = 0, finalOut = 0;                       // multiband: summed bands before / after the final stage
    float dryPeak = 0;                                   // plugin input peak (L/R)
    float outL = 0, outR = 0;                            // final output peak before the output gain
    float chA = 0, chB = 0;                              // processing-channel output peaks (L,R or M,S)
};

template <typename T, int N>
class SpscRing
{
public:
    void push (const T& v) noexcept
    {
        auto w = write.load (std::memory_order_relaxed);
        auto r = read.load (std::memory_order_acquire);
        if (w - r >= N) return; // full: drop
        data[(size_t) (w % N)] = v;
        write.store (w + 1, std::memory_order_release);
    }
    bool pop (T& v) noexcept
    {
        auto r = read.load (std::memory_order_relaxed);
        if (r == write.load (std::memory_order_acquire)) return false;
        v = data[(size_t) (r % N)];
        read.store (r + 1, std::memory_order_release);
        return true;
    }
private:
    std::array<T, N> data {};
    std::atomic<uint64_t> write { 0 }, read { 0 };
};

struct DotPair { float in = 0, out = 0; };

struct AnalysisBus
{
    SpscRing<Bin, 8192> bins;
    SpscRing<float, 32768> spectrum;  // mono final output (pre output gain), every sample
    SpscRing<DotPair, 8192> dots;     // |in|,|out| pairs for the curve view, decimated
    std::atomic<double> sampleRate { 48000.0 };
    std::atomic<float> latencyMs { 0.0f };
};
