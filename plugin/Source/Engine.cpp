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
        soloOversamplers[(size_t) i] = std::make_unique<juce::dsp::Oversampling<float>> (2, (size_t) i,
            juce::dsp::Oversampling<float>::filterHalfBandFIREquiripple, true, true);
        soloOversamplers[(size_t) i]->initProcessing ((size_t) maxBlock);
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
    pre.setSize (2, maxBlock); workBuf.setSize (2, maxBlock); soloBuf.setSize (2, maxBlock);
    delayLen = latencyFor (4) + maxBlock + 2;
    dryDelayBuf.setSize (2, delayLen); preDelayBuf.setSize (2, delayLen);
    for (int j = 0; j < 3; ++j) { bandInAbs[j].assign ((size_t) maxBlock, 0); bandOutAbs[j].assign ((size_t) maxBlock, 0); }
    sumAbs.assign ((size_t) maxBlock, 0); finalAbs.assign ((size_t) maxBlock, 0);
    driveGain.reset (sr, 0.02); outGain.reset (sr, 0.02); bypassGain.reset (sr, 0.2);
    bypassGain.setCurrentAndTargetValue (1.0f);
    for (auto* q : { &rCeil, &rKnee, &rbGain[0], &rbGain[1], &rbGain[2], &rbCeil[0], &rbCeil[1], &rbCeil[2], &rbKnee[0], &rbKnee[1], &rbKnee[2], &pathFade, &toneMix })
    {
        q->v.reset (sr, 0.02); q->buf.assign ((size_t) maxBlock, 0);
    }
    curOs = -1; toneDirty = true; snap = true;
    updateTone ({});   // sizes the coefficient storage here, so the audio thread never allocates
    toneDirty = true;
    reset();
}

void Engine::reset()
{
    for (auto& o : oversamplers) if (o) o->reset();
    for (auto& o : soloOversamplers) if (o) o->reset();
    for (auto& ch : tone) for (auto& f : ch) f.reset();
    for (auto& q : paths) q.resetFilters();
    dryDelayBuf.clear(); preDelayBuf.clear(); delayWrite = 0;
    rmsOut = rmsDry = 0; acc = {}; accCount = 0;
}

void Engine::Path::setFreqs (double f1, double f2, double rate)
{
    if (! mb || (f1 == lastXo1 && f2 == lastXo2 && rate == lastRate)) return;
    for (size_t c = 0; c < 2; ++c) { xoA[c].set (f1, slope, rate); xoB[c].set (f2, slope, rate); xoAP[c].set (f2, slope, rate); }
    lastXo1 = f1; lastXo2 = f2; lastRate = rate;
}

void Engine::updateTone (const EngineParams& p)
{
    using Coefs = juce::dsp::IIR::ArrayCoefficients<float>;
    for (int b = 0; b < 3; ++b)
    {
        auto& t = p.tone[b];
        if (! toneDirty && t.f == lastTone[b].f && t.g == lastTone[b].g && t.q == lastTone[b].q) continue;
        const float gain = juce::Decibels::decibelsToGain (t.g);
        const auto c = b == 0 ? Coefs::makeLowShelf (sr, t.f, t.q, gain) : b == 1 ? Coefs::makePeakFilter (sr, t.f, t.q, gain) : Coefs::makeHighShelf (sr, t.f, t.q, gain);
        for (auto& ch : tone) *ch[(size_t) b].coefficients = c;
        lastTone[b] = t;
    }
    toneDirty = false;
}

// One sample through one clipper layout. vi / vo receive the band levels before / after their clippers.
float Engine::clipPath (Path& path, int ch, int i, float x, float* vi, float* vo) noexcept
{
    const auto n = (size_t) i, c = (size_t) ch;
    if (! path.mb) return clipS (x, rCeil.buf[n], rKnee.buf[n]);
    float lo, rest, mi = 0, hi;
    path.xoA[c].split (x, lo, rest);
    if (path.three)
    {
        path.xoB[c].split (rest, mi, hi);
        if (path.slope != 6) { float a, b; path.xoAP[c].split (lo, a, b); lo = a + b; }
    }
    else hi = rest;
    vi[0] = lo * rbGain[0].buf[n]; vi[1] = mi * rbGain[1].buf[n]; vi[2] = hi * rbGain[2].buf[n];
    for (int b = 0; b < 3; ++b) vo[b] = clipS (vi[b], rbCeil[b].buf[n], rbKnee[b].buf[n]);
    return clipS (vo[0] + vo[1] + vo[2], rCeil.buf[n], rKnee.buf[n]);
}

void Engine::process (juce::AudioBuffer<float>& buffer, const EngineParams& p, AnalysisBus* bus)
{
    const int n = juce::jmin (buffer.getNumSamples(), maxBlock);
    const int nCh = buffer.getNumChannels();
    if (n <= 0 || nCh == 0) return;

    if (p.osIndex != curOs)
    {
        curOs = p.osIndex; latency = latencyFor (curOs);
        for (auto* o : { &oversamplers, &soloOversamplers }) if ((*o)[(size_t) curOs]) (*o)[(size_t) curOs]->reset();
        for (auto& q : paths) q.resetFilters();
        if (bus) bus->latencyMs = (float) (latency * 1000.0 / sr);
    }
    const int L = 1 << curOs;
    updateTone (p);

    // clipper layout: a change is crossfaded over 20 ms
    const bool three = p.bands == 3;
    if (! paths[curPath].sameLayout (p.mb, three, p.slope) && (snap || ! pathFade.v.isSmoothing()))
    {
        curPath ^= 1; paths[curPath].setLayout (p.mb, three, p.slope);
        pathFade.v.setCurrentAndTargetValue (0.0f);
    }
    auto& path = paths[curPath]; auto& oldPath = paths[curPath ^ 1];
    for (auto& q : paths) q.setFreqs (p.xo1, p.xo2, sr * L);

    // targets; ramped over 20 ms, except on the first block, which starts right on them
    auto aim = [this] (juce::SmoothedValue<float>& v, float t) { if (snap) v.setCurrentAndTargetValue (t); else v.setTargetValue (t); };
    auto gain = [] (float d) { return juce::Decibels::decibelsToGain (d); };
    if (p.toneOn && ! toneMix.v.isSmoothing() && toneMix.v.getCurrentValue() <= 0.0f)   // coming back on: no leftovers from last time
        for (auto& ch : tone) for (auto& f : ch) f.reset();
    aim (driveGain, gain (p.drive)); aim (outGain, gain (p.output + (p.link ? -p.ceiling : 0.0f)));
    aim (rCeil.v, gain (p.ceiling)); aim (rKnee.v, p.knee); aim (pathFade.v, 1.0f); aim (toneMix.v, p.toneOn ? 1.0f : 0.0f);
    for (int b = 0; b < 3; ++b) { aim (rbGain[b].v, gain (p.band[b].drive)); aim (rbCeil[b].v, gain (p.band[b].ceiling)); aim (rbKnee[b].v, p.band[b].knee); }
    snap = false;
    const bool fading = pathFade.v.isSmoothing(), toneActive = toneMix.v.isSmoothing() || p.toneOn;
    for (auto* q : { &rCeil, &rKnee, &rbGain[0], &rbGain[1], &rbGain[2], &rbCeil[0], &rbCeil[1], &rbCeil[2], &rbKnee[0], &rbKnee[1], &rbKnee[2], &pathFade, &toneMix }) q->fill (n);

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
    if (toneActive)
        for (int ch = 0; ch < 2; ++ch)
        {
            auto* d = pre.getWritePointer (ch); auto& f = tone[(size_t) ch];
            for (int i = 0; i < n; ++i)
            {
                const float wet = f[2].processSample (f[1].processSample (f[0].processSample (d[i]))), m = toneMix.buf[(size_t) i];
                d[i] = m >= 1.0f ? wet : d[i] + m * (wet - d[i]);
            }
        }

    // keep the clipper input for delta / display, then clip a copy
    auto& work = workBuf;
    work.copyFrom (0, 0, pre, 0, 0, n); work.copyFrom (1, 0, pre, 1, 0, n);
    auto block = juce::dsp::AudioBlock<float> (work).getSubBlock (0, (size_t) n);
    auto up = L > 1 ? oversamplers[(size_t) curOs]->processSamplesUp (block) : block;
    const int upN = (int) up.getNumSamples();

    for (int j = 0; j < 3; ++j) { std::fill_n (bandInAbs[j].begin(), n, 0.0f); std::fill_n (bandOutAbs[j].begin(), n, 0.0f); }
    std::fill_n (sumAbs.begin(), n, 0.0f); std::fill_n (finalAbs.begin(), n, 0.0f);

    // band solo (and band solo delta) is taken off beside the mix, which carries on to the meters and level matching
    const bool soloing = path.mb && p.solo >= 0 && (path.three || p.solo != 1);
    auto soloBlock = juce::dsp::AudioBlock<float> (soloBuf).getSubBlock (0, (size_t) n);
    auto soloUp = soloBlock;
    if (soloing)
    {
        soloBlock.clear();
        if (L > 1)
        {
            if (! wasSoloing) soloOversamplers[(size_t) curOs]->reset();
            soloUp = soloOversamplers[(size_t) curOs]->processSamplesUp (soloBlock);
        }
    }
    wasSoloing = soloing;

    for (int ch = 0; ch < 2; ++ch)
    {
        float* d = up.getChannelPointer ((size_t) ch);
        float* sd = soloing ? soloUp.getChannelPointer ((size_t) ch) : nullptr;
        for (int j = 0; j < upN; ++j)
        {
            const float x = d[j]; const int base = juce::jmin (n - 1, j >> curOs);
            float vi[3] {}, vo[3] {};
            float y = clipPath (path, ch, base, x, vi, vo);
            if (path.mb)
            {
                for (int b = 0; b < 3; ++b)
                {
                    bandInAbs[b][(size_t) base]  = std::max (bandInAbs[b][(size_t) base],  std::abs (vi[b]));
                    bandOutAbs[b][(size_t) base] = std::max (bandOutAbs[b][(size_t) base], std::abs (vo[b]));
                }
                sumAbs[(size_t) base]   = std::max (sumAbs[(size_t) base],   std::abs (vo[0] + vo[1] + vo[2]));
                finalAbs[(size_t) base] = std::max (finalAbs[(size_t) base], std::abs (y));
                if (soloing) sd[j] = p.delta ? vi[p.solo] - vo[p.solo] : vo[p.solo];
            }
            if (fading)
            {
                float a[3], b[3]; const float yOld = clipPath (oldPath, ch, base, x, a, b);
                y = yOld + pathFade.buf[(size_t) base] * (y - yOld);
            }
            d[j] = y;
        }
    }
    if (soloing && L > 1) { soloOversamplers[(size_t) curOs]->processSamplesDown (soloBlock); soloBlock.multiplyBy (osGainComp[(size_t) curOs]); }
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

        const float c = rCeil.buf[(size_t) i];
        float ya = wa[i], yb = wb[i], yL, yR, pL, pR;
        if (p.ms) { yL = ya + yb; yR = ya - yb; pL = qa + qb; pR = qa - qb; }
        else      { yL = ya; yR = yb; pL = qa; pR = qb; }
        if (p.safety) { yL = juce::jlimit (-c, c, yL); yR = juce::jlimit (-c, c, yR); if (! p.ms) { ya = yL; yb = yR; } }

        // what is heard: the mix, or one band alone
        float hL = yL, hR = yR, ha = ya, hb = yb;
        if (soloing)
        {
            ha = soloBuf.getSample (0, i); hb = soloBuf.getSample (1, i);
            if (p.ms) { hL = ha + hb; hR = ha - hb; } else { hL = ha; hR = hb; }
            if (p.safety && ! p.delta) { hL = juce::jlimit (-c, c, hL); hR = juce::jlimit (-c, c, hR); if (! p.ms) { ha = hL; hb = hR; } }
        }

        const float og = outGain.getNextValue();
        rmsOut += alpha * ((yL * yL + yR * yR) * og * og - rmsOut);
        rmsDry += alpha * ((dL * dL + dR * dR) - rmsDry);
        if (rmsDry > 1e-9)   // hold the last match through silence
            bypassGain.setTargetValue ((float) juce::jlimit (0.05, 8.0, std::sqrt (rmsOut / rmsDry)));
        const float bgain = bypassGain.getNextValue();

        float outLv, outRv;
        if (p.hostBypass) { outLv = dL;          outRv = dR; }
        else if (p.bypass) { outLv = dL * bgain;  outRv = dR * bgain; }
        else if (p.delta && ! soloing) { outLv = pL - yL; outRv = pR - yR; }
        else              { outLv = hL * og;     outRv = hR * og; }
        oL[i] = outLv; if (oR) oR[i] = outRv;

        if (bus)
        {
            acc.inMax = std::max ({ acc.inMax, qa, qb }); acc.inMin = std::min ({ acc.inMin, qa, qb });
            acc.outMax = std::max ({ acc.outMax, ya, yb }); acc.outMin = std::min ({ acc.outMin, ya, yb });
            for (int b = 0; b < 3; ++b) { acc.bandIn[b] = std::max (acc.bandIn[b], bandInAbs[b][(size_t) i]); acc.bandOut[b] = std::max (acc.bandOut[b], bandOutAbs[b][(size_t) i]); }
            acc.sumIn = std::max (acc.sumIn, sumAbs[(size_t) i]); acc.finalOut = std::max (acc.finalOut, finalAbs[(size_t) i]);
            acc.dryPeak = std::max ({ acc.dryPeak, std::abs (dL), std::abs (dR) });
            acc.outL = std::max (acc.outL, std::abs (hL)); acc.outR = std::max (acc.outR, std::abs (hR));
            acc.chA = std::max (acc.chA, std::abs (ha)); acc.chB = std::max (acc.chB, std::abs (hb));
            if (++accCount >= BIN) { bus->bins.push (acc); acc = {}; accCount = 0; }
            bus->spectrum.push ((hL + hR) * 0.5f);
            if (++dotCount >= 3) { dotCount = 0; bus->dots.push ({ std::max (std::abs (qa), std::abs (qb)), std::abs (std::abs (qa) >= std::abs (qb) ? ya : yb) }); }
        }
    }
    if (bus) bus->sampleRate = sr;
}
