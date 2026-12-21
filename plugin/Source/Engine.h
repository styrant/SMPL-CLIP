#pragma once
#include <juce_dsp/juce_dsp.h>
#include "Analysis.h"

// SMPL-CLIP DSP: drive -> tone EQ -> (oversampled) clipper / multiband clipper
// -> mid/side decode -> ceiling safety -> output, delta and level-matched bypass.

inline float clipS (float x, float c, float k) noexcept
{
    const float a = std::abs (x), w = k * c, s = c - w;
    if (a <= s) return x;
    const float y = w <= 1e-9f ? c : s + w * std::tanh ((a - s) / w);
    return x < 0 ? -y : y;
}

struct EngineParams
{
    float drive = 0, ceiling = 0, knee = 0.5f, output = 0;
    bool link = false, delta = false, bypass = false, mb = false;
    int bands = 3, slope = 6;
    float xo1 = 150, xo2 = 2500;
    struct Band { float drive = 0, ceiling = 0, knee = 0.5f; } band[3];
    bool toneOn = false;
    struct Tone { float f = 1000, g = 0, q = 1; } tone[3];
    int osIndex = 0; // 0..4 -> 1x..16x
    bool ms = false, safety = false;
    bool hostBypass = false;  // the DAW's own bypass: the dry input, delayed by the reported latency
    int solo = -1;   // multiband: -1 off, else the band heard alone (with delta: only what that band's clipper removes)
};

class Engine
{
public:
    void prepare (double sampleRate, int maxBlock);
    void reset();
    void process (juce::AudioBuffer<float>& buffer, const EngineParams& p, AnalysisBus* bus);
    int  latencySamples() const noexcept { return latency; }
    int  latencyFor (int osIndex) const;

private:
    struct OnePole { float a = 0, y = 0; void set (double f, double fs) { a = (float) std::exp (-2.0 * juce::MathConstants<double>::pi * f / fs); }
                     float operator() (float x) noexcept { return y = (1 - a) * x + a * y; } void reset() { y = 0; } };
    struct Biquad
    {
        float b0 = 1, b1 = 0, b2 = 0, a1 = 0, a2 = 0, z1 = 0, z2 = 0;
        void set (bool lp, double f, double Q, double fs);
        float operator() (float x) noexcept { const float y = b0 * x + z1; z1 = b1 * x - a1 * y + z2; z2 = b2 * x - a2 * y; return y; }
        void reset() { z1 = z2 = 0; }
    };
    struct XOver
    {
        int slope = 6; OnePole op; Biquad l1, l2, h1, h2;
        void set (double f, int s, double fs);
        void split (float x, float& lo, float& hi) noexcept;
        void reset() { op.reset(); l1.reset(); l2.reset(); h1.reset(); h2.reset(); }
    };

    double sr = 48000; int maxBlock = 512, latency = 0, curOs = -1;
    std::array<std::unique_ptr<juce::dsp::Oversampling<float>>, 5> oversamplers;
    std::array<std::unique_ptr<juce::dsp::Oversampling<float>>, 5> soloOversamplers;   // band solo has its own way down, so the mix keeps feeding the meters
    std::array<float, 5> osGainComp { 1, 1, 1, 1, 1 };
    std::array<std::array<juce::dsp::IIR::Filter<float>, 3>, 2> tone;
    EngineParams::Tone lastTone[3] {}; bool toneDirty = true;
    // One clipper layout with its own crossover filters. Changing the layout (multiband on/off, slope,
    // band count) starts the other one from a clean state and crossfades to it.
    struct Path
    {
        bool mb = false, three = true; int slope = 6;
        std::array<XOver, 2> xoA, xoB, xoAP;              // per channel: low split, high split, low-band allpass
        double lastXo1 = -1, lastXo2 = -1, lastRate = 0;
        bool sameLayout (bool m, bool t, int s) const noexcept { return mb == m && (! m || (three == t && slope == s)); }
        void setLayout (bool m, bool t, int s) { mb = m; three = t; slope = s; lastXo1 = -1; resetFilters(); }
        void resetFilters() { for (auto* a : { &xoA, &xoB, &xoAP }) for (auto& x : *a) x.reset(); }
        void setFreqs (double f1, double f2, double rate);
    } paths[2];
    int curPath = 0;
    // Clipper settings, ramped per sample so moving them does not click
    struct Ramp { juce::SmoothedValue<float> v; std::vector<float> buf; void fill (int n) noexcept { if (v.isSmoothing()) for (int i = 0; i < n; ++i) buf[(size_t) i] = v.getNextValue(); else std::fill_n (buf.begin(), n, v.getTargetValue()); } };
    Ramp rCeil, rKnee, rbGain[3], rbCeil[3], rbKnee[3], pathFade, toneMix;
    bool snap = true, wasSoloing = false;                  // snap: jump to the settings on the first block instead of ramping
    float clipPath (Path& path, int ch, int base, float x, float* vi, float* vo) noexcept;
    juce::AudioBuffer<float> pre, workBuf, soloBuf, dryDelayBuf, preDelayBuf;
    int delayWrite = 0, delayLen = 1;
    juce::SmoothedValue<float> driveGain, outGain, bypassGain;
    double rmsOut = 0, rmsDry = 0;
    std::vector<float> bandInAbs[3], bandOutAbs[3], sumAbs, finalAbs;
    Bin acc; int accCount = 0, dotCount = 0;
    void updateTone (const EngineParams& p);
};
