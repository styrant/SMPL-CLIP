#include "Engine.h"

using juce::MathConstants;

void Engine::Biquad::set (bool lp, double f, double Q, double fs)
{
    const double w = 2 * MathConstants<double>::pi * f / fs, cs = std::cos (w), al = std::sin (w) / (2 * Q), a0 = 1 + al;
    const double bb0 = lp ? (1 - cs) / 2 : (1 + cs) / 2, bb1 = lp ? 1 - cs : -(1 + cs);
    b0 = (float) (bb0 / a0); b1 = (float) (bb1 / a0); b2 = (float) (bb0 / a0);
    a1 = (float) (-2 * cs / a0); a2 = (float) ((1 - al) / a0);
}

void Engine::XOver::set (double f, int s, double fs)
{
    slope = s;
    op.set (f, fs);
    const double q = s == 12 ? 0.5 : MathConstants<double>::sqrt2 * 0.5;
    l1.set (true, f, q, fs);  l2.set (true, f, q, fs);
    h1.set (false, f, q, fs); h2.set (false, f, q, fs);
}

void Engine::XOver::split (float x, float& lo, float& hi) noexcept
{
    if (slope == 6)       { lo = op (x); hi = x - lo; }          // complementary: lo + hi == x
    else if (slope == 12) { lo = l1 (x); hi = -h1 (x); }         // LR2: high band inverted for a flat sum
    else                  { lo = l2 (l1 (x)); hi = h2 (h1 (x)); } // LR4
}

int Engine::latencyFor (int osIndex) const
{
    if (osIndex <= 0 || oversamplers[(size_t) osIndex] == nullptr) return 0;
    return (int) std::round (oversamplers[(size_t) osIndex]->getLatencyInSamples());
}

void Engine::prepare (double sampleRate, int block)
{
    sr = sampleRate; maxBlock = juce::jmax (1, block);
    for (int i = 1; i <= 4; ++i)
    {
        oversamplers[(size_t) i] = std::make_unique<juce::dsp::Oversampling<float>> (2, (size_t) i,
            juce::dsp::Oversampling<float>::filterHalfBandFIREquiripple, true, true);
        oversamplers[(size_t) i]->initProcessing ((size_t) maxBlock);
        // measure the up/down chain's passband gain once (JUCE's cascade is ~0.04 dB low at 16x) and correct it
        juce::dsp::Oversampling<float> probe (1, (size_t) i, juce::dsp::Oversampling<float>::filterHalfBandFIREquiripple, true, true);
        probe.initProcessing (512);
        juce::AudioBuffer<float> b (1, 512); double ci = 0, si = 0, co = 0, so = 0; int t = 0;
        for (int blk = 0; blk < 64; ++blk)
        {
            for (int k = 0; k < 512; ++k) b.setSample (0, k, 0.25f * (float) std::sin (2 * MathConstants<double>::pi * 1000.0 * (t + k) / sr));
            juce::dsp::AudioBlock<float> ab (b); probe.processSamplesUp (ab); probe.processSamplesDown (ab);
            for (int k = 0; k < 512; ++k, ++t)
                if (blk >= 16)
                {
                    const double ph = 2 * MathConstants<double>::pi * 1000.0 * t / sr;
                    ci += 0.25 * std::sin (ph) * std::cos (ph); si += 0.25 * std::sin (ph) * std::sin (ph);
                    co += b.getSample (0, k) * std::cos (ph); so += b.getSample (0, k) * std::sin (ph);
                }
        }
        osGainComp[(size_t) i] = (float) (std::hypot (ci, si) / std::max (1e-12, std::hypot (co, so)));
    }
    juce::dsp::ProcessSpec spec { sr, (juce::uint32) maxBlock, 1 };
    for (auto& ch : tone) for (auto& f : ch) f.prepare (spec);
    pre.setSize (2, maxBlock); workBuf.setSize (2, maxBlock);
    delayLen = latencyFor (4) + maxBlock + 2;
    dryDelayBuf.setSize (2, delayLen); preDelayBuf.setSize (2, delayLen);
    for (int j = 0; j < 3; ++j) { bandInAbs[j].assign ((size_t) maxBlock, 0); bandOutAbs[j].assign ((size_t) maxBlock, 0); }
    sumAbs.assign ((size_t) maxBlock, 0); finalAbs.assign ((size_t) maxBlock, 0);
    driveGain.reset (sr, 0.02); outGain.reset (sr, 0.02); bypassGain.reset (sr, 0.2);
    bypassGain.setCurrentAndTargetValue (1.0f);
    curOs = -1; toneDirty = true; lastSlope = -1;
    reset();
}

void Engine::reset()
{
    for (auto& o : oversamplers) if (o) o->reset();
    for (auto& ch : tone) for (auto& f : ch) f.reset();
    for (int c = 0; c < 2; ++c) { xoA[(size_t) c].reset(); xoB[(size_t) c].reset(); xoAP[(size_t) c].reset(); }
    dryDelayBuf.clear(); preDelayBuf.clear(); delayWrite = 0;
    rmsOut = rmsDry = 0; acc = {}; accCount = 0;
}

void Engine::updateFilters (const EngineParams& p, double rate)
{
    if (p.xo1 != lastXo1 || p.xo2 != lastXo2 || p.slope != lastSlope || rate != lastRate)
    {
        for (int c = 0; c < 2; ++c)
        {
            xoA[(size_t) c].set (p.xo1, p.slope, rate);
            xoB[(size_t) c].set (p.xo2, p.slope, rate);
            xoAP[(size_t) c].set (p.xo2, p.slope, rate);
        }
        lastXo1 = p.xo1; lastXo2 = p.xo2; lastSlope = p.slope; lastRate = rate;
    }
    for (int b = 0; b < 3; ++b)
    {
        auto& t = p.tone[b];
        if (! toneDirty && t.f == lastTone[b].f && t.g == lastTone[b].g && t.q == lastTone[b].q) continue;
        const float gain = juce::Decibels::decibelsToGain (t.g);
        typename juce::dsp::IIR::Coefficients<float>::Ptr c;
        if (b == 0)      c = juce::dsp::IIR::Coefficients<float>::makeLowShelf (sr, t.f, t.q, gain);
        else if (b == 1) c = juce::dsp::IIR::Coefficients<float>::makePeakFilter (sr, t.f, t.q, gain);
        else             c = juce::dsp::IIR::Coefficients<float>::makeHighShelf (sr, t.f, t.q, gain);
        for (auto& ch : tone) *ch[(size_t) b].coefficients = *c;
        lastTone[b] = t;
    }
    toneDirty = false;
}

void Engine::process (juce::AudioBuffer<float>& buffer, const EngineParams& p, AnalysisBus* bus)
{
    const int n = juce::jmin (buffer.getNumSamples(), maxBlock);
    const int nCh = buffer.getNumChannels();
    if (n <= 0 || nCh == 0) return;

    if (p.osIndex != curOs)
    {
        curOs = p.osIndex; latency = latencyFor (curOs);
        if (oversamplers[(size_t) curOs]) oversamplers[(size_t) curOs]->reset();
        lastSlope = -1; for (int c = 0; c < 2; ++c) { xoA[(size_t) c].reset(); xoB[(size_t) c].reset(); xoAP[(size_t) c].reset(); }
        if (bus) bus->latencyMs = (float) (latency * 1000.0 / sr);
    }
    const int L = 1 << curOs;
    const double rate = sr * L;
    updateFilters (p, rate);

    const float c = juce::Decibels::decibelsToGain (p.ceiling), k = p.knee;
    driveGain.setTargetValue (juce::Decibels::decibelsToGain (p.drive));
    outGain.setTargetValue (juce::Decibels::decibelsToGain (p.output + (p.link ? -p.ceiling : 0.0f)));

    const float* inL = buffer.getReadPointer (0);
    const float* inR = buffer.getReadPointer (nCh > 1 ? 1 : 0);
    float* pa = pre.getWritePointer (0); float* pb = pre.getWritePointer (1);

    // drive, mid/side encode
    for (int i = 0; i < n; ++i)
    {
        const float g = driveGain.getNextValue(), l = inL[i], r = inR[i];
        if (p.ms) { pa[i] = (l + r) * 0.5f * g; pb[i] = (l - r) * 0.5f * g; }
        else      { pa[i] = l * g;               pb[i] = r * g; }
    }
    // tone (pre-clip EQ)
    if (p.toneOn)
        for (int ch = 0; ch < 2; ++ch)
            for (int b = 0; b < 3; ++b)
                if (std::abs (p.tone[b].g) > 0.01f)
                {
                    auto* d = pre.getWritePointer (ch);
                    for (int i = 0; i < n; ++i) d[i] = tone[(size_t) ch][(size_t) b].processSample (d[i]);
                }

    // keep the clipper input for delta / display, then clip a copy
    auto& work = workBuf;
    work.copyFrom (0, 0, pre, 0, 0, n); work.copyFrom (1, 0, pre, 1, 0, n);
    auto block = juce::dsp::AudioBlock<float> (work).getSubBlock (0, (size_t) n);
    auto up = L > 1 ? oversamplers[(size_t) curOs]->processSamplesUp (block) : block;
    const int upN = (int) up.getNumSamples();

    for (int j = 0; j < 3; ++j) { std::fill_n (bandInAbs[j].begin(), n, 0.0f); std::fill_n (bandOutAbs[j].begin(), n, 0.0f); }
    std::fill_n (sumAbs.begin(), n, 0.0f); std::fill_n (finalAbs.begin(), n, 0.0f);

    const bool three = p.bands == 3;
    const bool soloing = p.mb && p.solo >= 0 && (three || p.solo != 1);
    float bg[3], bc[3], bk[3];
    for (int b = 0; b < 3; ++b) { bg[b] = juce::Decibels::decibelsToGain (p.band[b].drive); bc[b] = juce::Decibels::decibelsToGain (p.band[b].ceiling); bk[b] = p.band[b].knee; }

    for (int ch = 0; ch < 2; ++ch)
    {
        float* d = up.getChannelPointer ((size_t) ch);
        for (int j = 0; j < upN; ++j)
        {
            const float x = d[j];
            if (p.mb)
            {
                float lo, rest, mi = 0, hi;
                xoA[(size_t) ch].split (x, lo, rest);
                if (three)
                {
                    xoB[(size_t) ch].split (rest, mi, hi);
                    if (p.slope != 6) { float a, b; xoAP[(size_t) ch].split (lo, a, b); lo = a + b; }
                }
                else hi = rest;
                const float v0 = lo * bg[0], v1 = mi * bg[1], v2 = hi * bg[2];
                const float c0 = clipS (v0, bc[0], bk[0]), c1 = clipS (v1, bc[1], bk[1]), c2 = clipS (v2, bc[2], bk[2]);
                const float sum = c0 + c1 + c2, y = clipS (sum, c, k);
                const int base = juce::jmin (n - 1, j >> curOs);
                const float vi[3] = { v0, v1, v2 }, vo[3] = { c0, c1, c2 };
                for (int b = 0; b < 3; ++b)
                {
                    bandInAbs[b][(size_t) base]  = std::max (bandInAbs[b][(size_t) base],  std::abs (vi[b]));
                    bandOutAbs[b][(size_t) base] = std::max (bandOutAbs[b][(size_t) base], std::abs (vo[b]));
                }
                sumAbs[(size_t) base]   = std::max (sumAbs[(size_t) base],   std::abs (sum));
                finalAbs[(size_t) base] = std::max (finalAbs[(size_t) base], std::abs (y));
                if (soloing) { const int sb = p.solo; d[j] = p.delta ? vi[sb] - vo[sb] : vo[sb]; }  // band solo / band solo delta
                else d[j] = y;
            }
            else d[j] = clipS (x, c, k);
        }
    }
    if (L > 1) { oversamplers[(size_t) curOs]->processSamplesDown (block); block.multiplyBy (osGainComp[(size_t) curOs]); }

    const double alpha = 1.0 - std::exp (-1.0 / (0.6 * sr));
    float* oL = buffer.getWritePointer (0);
    float* oR = nCh > 1 ? buffer.getWritePointer (1) : nullptr;
    const float* wa = work.getReadPointer (0); const float* wb = work.getReadPointer (1);

    for (int i = 0; i < n; ++i)
    {
        // delay dry input and clipper input by the oversampling latency
        const int w = delayWrite, r = (delayWrite - latency + delayLen) % delayLen;
        dryDelayBuf.setSample (0, w, inL[i]); dryDelayBuf.setSample (1, w, inR[i]);
        preDelayBuf.setSample (0, w, pa[i]);  preDelayBuf.setSample (1, w, pb[i]);
        const float dL = dryDelayBuf.getSample (0, r), dR = dryDelayBuf.getSample (1, r);
        const float qa = preDelayBuf.getSample (0, r), qb = preDelayBuf.getSample (1, r);
        delayWrite = (delayWrite + 1) % delayLen;

        float ya = wa[i], yb = wb[i], yL, yR, pL, pR;
        if (p.ms) { yL = ya + yb; yR = ya - yb; pL = qa + qb; pR = qa - qb; }
        else      { yL = ya; yR = yb; pL = qa; pR = qb; }
        if (p.safety && ! (soloing && p.delta)) { yL = juce::jlimit (-c, c, yL); yR = juce::jlimit (-c, c, yR); if (! p.ms) { ya = yL; yb = yR; } }

        const float og = outGain.getNextValue();
        rmsOut += alpha * ((yL * yL + yR * yR) * og * og - rmsOut);
        rmsDry += alpha * ((dL * dL + dR * dR) - rmsDry);
        bypassGain.setTargetValue ((float) juce::jlimit (0.05, 8.0, std::sqrt (rmsOut / std::max (rmsDry, 1e-12))));
        const float bgain = bypassGain.getNextValue();

        float outLv, outRv;
        if (p.bypass)     { outLv = dL * bgain;  outRv = dR * bgain; }
        else if (p.delta && ! soloing) { outLv = pL - yL; outRv = pR - yR; }
        else              { outLv = yL * og;     outRv = yR * og; }
        oL[i] = outLv; if (oR) oR[i] = outRv;

        if (bus)
        {
            acc.inMax = std::max ({ acc.inMax, qa, qb }); acc.inMin = std::min ({ acc.inMin, qa, qb });
            acc.outMax = std::max ({ acc.outMax, ya, yb }); acc.outMin = std::min ({ acc.outMin, ya, yb });
            for (int b = 0; b < 3; ++b) { acc.bandIn[b] = std::max (acc.bandIn[b], bandInAbs[b][(size_t) i]); acc.bandOut[b] = std::max (acc.bandOut[b], bandOutAbs[b][(size_t) i]); }
            acc.sumIn = std::max (acc.sumIn, sumAbs[(size_t) i]); acc.finalOut = std::max (acc.finalOut, finalAbs[(size_t) i]);
            acc.dryPeak = std::max ({ acc.dryPeak, std::abs (dL), std::abs (dR) });
            acc.outL = std::max (acc.outL, std::abs (yL)); acc.outR = std::max (acc.outR, std::abs (yR));
            acc.chA = std::max (acc.chA, std::abs (ya)); acc.chB = std::max (acc.chB, std::abs (yb));
            if (++accCount >= BIN) { bus->bins.push (acc); acc = {}; accCount = 0; }
            bus->spectrum.push ((yL + yR) * 0.5f);
            if (++dotCount >= 3) { dotCount = 0; bus->dots.push ({ std::max (std::abs (qa), std::abs (qb)), std::abs (std::abs (qa) >= std::abs (qb) ? ya : yb) }); }
        }
    }
    if (bus) bus->sampleRate = sr;
}
