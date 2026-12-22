#pragma once
#include <juce_dsp/juce_dsp.h>
#include "Analysis.h"
#include "Theme.h"

// Editor-side history of analysis bins plus derived data for the views.
struct GuiModel
{
    static constexpr int H = 32768;                // bins of history (~43 s at 48 kHz, ~21 s at 96 kHz)
    std::vector<Bin> hist = std::vector<Bin> (H);
    std::vector<Bin> frozen;                       // snapshot shown while frozen
    int64_t head = 0;                              // total bins received
    int64_t frozenHead = 0;
    bool isFrozen = false;
    double sr = 48000;
    float windowSec = 3.0f;
    std::vector<DotPair> dots = std::vector<DotPair> (900); int dotHead = 0;
    static constexpr int FN = 2048;
    std::vector<float> specRing = std::vector<float> (FN); int specHead = 0;
    std::vector<float> spec = std::vector<float> (FN / 2, -120.0f);
    juce::dsp::FFT fft { 11 };
    std::vector<float> fftBuf = std::vector<float> (FN * 2);

    void pull (AnalysisBus& bus)
    {
        sr = bus.sampleRate.load();
        Bin b; while (bus.bins.pop (b)) { hist[(size_t) (head % H)] = b; ++head; }
        DotPair d; while (bus.dots.pop (d)) { dots[(size_t) dotHead] = d; dotHead = (dotHead + 1) % (int) dots.size(); }
        float s; while (bus.spectrum.pop (s)) { specRing[(size_t) specHead] = s; specHead = (specHead + 1) % FN; }
    }
    // ---- smooth scrolling. Audio arrives a whole host block at a time, so scrolling by `head` moves in steps.
    // `pos` runs on the screen's clock instead, just far enough behind the newest audio never to run out of it.
    double pos = 0, frozenPos = 0, speed = 1, idle = 0, minT = 0, minLag = 1e9, prevMin = 1e9, frameSec = 1.0 / 60.0;
    int64_t lastHead = 0;
    void advance (double dt)
    {
        frameSec = dt;
        const double rate = sr / BIN, margin = 0.008 * rate;   // bins per second; spare audio to keep in hand
        auto restart = [this] { speed = 1; minT = 0; minLag = prevMin = 1e9; };
        if (head != lastHead) { lastHead = head; idle = 0; } else idle += dt;
        pos += dt * rate * speed;
        const double lag = (double) head - pos;
        if (lag > 0.75 * rate) { pos = (double) head; restart(); return; }   // editor just opened, or an offline render
        if (lag < 0) pos = (double) head;                                    // ran dry: wait for the next block
        if (idle > 0.25) { restart(); return; }                              // playback stopped
        // steer the smallest lag seen lately towards the margin; at most 3 % off speed, which the eye does not notice
        minLag = std::min (minLag, lag);
        if ((minT += dt) > 0.5) { prevMin = minLag; minLag = 1e9; minT = 0; }
        const double low = std::min (minLag, prevMin);
        speed = prevMin > 1e8 ? 1.0 : 1.0 + juce::jlimit (-0.03, 0.03, 0.5 * (low - margin) / rate);
    }
    double viewPos() const { return isFrozen ? frozenPos : pos; }

    void setFrozen (bool f) { if (f && ! isFrozen) { frozen = hist; frozenHead = head; frozenPos = pos; } isFrozen = f; }
    const Bin& at (int64_t idx) const { static const Bin empty; if (idx < 0 || idx < now() - H || idx >= now()) return empty; return isFrozen ? frozen[(size_t) (idx % H)] : hist[(size_t) (idx % H)]; }
    int64_t now() const { return isFrozen ? frozenHead : head; }
    int binsInWindow() const { return juce::jmax (8, (int) (windowSec * sr / BIN)); }

    static float cutOf (const Bin& b) { const float i = std::max (b.inMax, -b.inMin), o = std::max (b.outMax, -b.outMin); return i > 1e-6f ? std::max (0.0f, lin2db (i) - lin2db (o)) : 0.0f; }
    static float bandCut (const Bin& b, int j) { return b.bandIn[j] > 1e-6f ? std::max (0.0f, lin2db (b.bandIn[j]) - lin2db (b.bandOut[j])) : 0.0f; }

    // transient cut labels: local maxima of the cut inside the visible window
    struct Hit { int64_t idx; float cut, inPk; int sign; float band[3]; };
    std::vector<Hit> hits (int64_t from, int64_t to) const
    {
        std::vector<Hit> out; const int W = juce::jmax (4, (int) (0.03 * sr / BIN));
        for (int64_t i = from; i < to; ++i)
        {
            const float c = cutOf (at (i)); if (c < 0.15f) continue;
            bool isMax = true;
            for (int64_t j = i - W; j <= i + W && isMax; ++j) if (j != i && j >= from && j < to) { const float cj = cutOf (at (j)); if (cj > c || (cj == c && j < i)) isMax = false; }
            if (! isMax) continue;
            const auto& b = at (i); Hit h { i, c, std::max (b.inMax, -b.inMin), b.inMax >= -b.inMin ? 1 : -1, {} };
            for (int k = 0; k < 3; ++k) { float m = 0; for (int64_t j = i - 2; j <= i + 2; ++j) m = std::max (m, bandCut (at (j), k)); h.band[k] = m; }
            out.push_back (h); i += W;
        }
        return out;
    }
    void updateSpectrum()
    {
        std::fill (fftBuf.begin(), fftBuf.end(), 0.0f);
        for (int i = 0; i < FN; ++i) { const float w = 0.5f - 0.5f * std::cos (juce::MathConstants<float>::twoPi * (float) i / (FN - 1)); fftBuf[(size_t) i] = specRing[(size_t) ((specHead + i) % FN)] * w; }
        fft.performFrequencyOnlyForwardTransform (fftBuf.data());
        for (int i = 1; i < FN / 2; ++i) spec[(size_t) i] = std::max (lin2db (fftBuf[(size_t) i] / (FN / 4)), spec[(size_t) i] - 1.5f);
    }
};
