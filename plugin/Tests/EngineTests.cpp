// Offline tests for the SMPL-CLIP DSP engine. Exit code 0 = all passed.
#include <juce_dsp/juce_dsp.h>
#include "Engine.h"
#include <juce_gui_basics/juce_gui_basics.h>
#define JucePlugin_VersionString "0.1.9"
#include "UpdateChecker.h"
#include <cstdio>

static int failures = 0;
static void check (bool ok, const juce::String& msg) { std::printf ("  %s %s\n", ok ? "PASS" : "FAIL", msg.toRawUTF8()); if (! ok) ++failures; }
static float db (double x) { return (float) (20.0 * std::log10 (std::max (x, 1e-30))); }

// Runs `seconds` of a stereo test signal through the engine in 512-sample blocks.
static juce::AudioBuffer<float> run (EngineParams p, std::function<float (int, int)> sig, int len, double sr = 48000, int* latencyOut = nullptr)
{
    Engine e; e.prepare (sr, 512); AnalysisBus bus;
    juce::AudioBuffer<float> out (2, len);
    for (int i = 0; i < len; ++i) { out.setSample (0, i, sig (0, i)); out.setSample (1, i, sig (1, i)); }
    for (int s = 0; s < len; s += 512)
    {
        const int n = std::min (512, len - s);
        juce::AudioBuffer<float> blk (out.getArrayOfWritePointers(), 2, s, n);
        e.process (blk, p, &bus);
    }
    if (latencyOut) *latencyOut = e.latencySamples();
    return out;
}

// in-band (0-20 kHz) energy that is not at a legitimate harmonic, relative to the fundamental
static float aliasDb (const juce::AudioBuffer<float>& b, int start, int bin, double sr)
{
    constexpr int order = 16, N = 1 << order; juce::dsp::FFT fft (order);
    std::vector<float> d (2 * N, 0.0f);
    for (int i = 0; i < N; ++i) d[(size_t) i] = b.getSample (0, start + i);
    fft.performFrequencyOnlyForwardTransform (d.data());
    std::vector<char> legit (N / 2, 0);
    for (int h = 1; (long) h * bin < N / 2; ++h) for (int k = -2; k <= 2; ++k) { const long j = (long) h * bin + k; if (j > 0 && j < N / 2) legit[(size_t) j] = 1; }
    double tot = 0; const int b20 = (int) (20000.0 * N / sr);
    for (int i = 3; i <= b20; ++i) if (! legit[(size_t) i]) tot += (double) d[(size_t) i] * d[(size_t) i];
    return db (std::sqrt (tot) / d[(size_t) bin]);
}

int main()
{
    const double sr = 48000; const int len = 1 << 17;
    auto sine = [&] (double f, float amp) { return [=] (int, int i) { return amp * (float) std::sin (2 * juce::MathConstants<double>::pi * f * i / sr); }; };

    std::printf ("\n1. Transparency below the ceiling (signal -12 dBFS, ceiling 0, no drive)\n");
    for (int os = 0; os <= 4; ++os)
    {
        EngineParams p; p.drive = 0; p.ceiling = 0; p.knee = 0; p.osIndex = os;
        int lat = 0; auto in = sine (1000, 0.25f);
        auto o = run (p, in, len, sr, &lat);
        double err = 0, ref = 0; for (int i = 20000; i < len; ++i) { const float x = in (0, i - lat); err += std::pow (o.getSample (0, i) - x, 2); ref += x * x; }
        for (double f : { 100.0, 1000.0, 5000.0, 10000.0, 18000.0 })
        {
            auto sg = sine (f, 0.25f); EngineParams q = p; auto y = run (q, sg, len, sr);
            double ci = 0, si = 0, co = 0, so = 0;
            for (int i = 20000; i < len; ++i) { const double c = std::cos (2 * juce::MathConstants<double>::pi * f * i / sr), s_ = std::sin (2 * juce::MathConstants<double>::pi * f * i / sr); ci += sg (0, i) * c; si += sg (0, i) * s_; co += y.getSample (0, i) * c; so += y.getSample (0, i) * s_; }
            double dph = std::atan2 (co, so) - std::atan2 (ci, si); while (dph > juce::MathConstants<double>::pi) dph -= juce::MathConstants<double>::twoPi; while (dph < -juce::MathConstants<double>::pi) dph += juce::MathConstants<double>::twoPi;
            std::printf ("     %6.0f Hz: gain %+.4f dB, delay %.3f samples\n", f, db (std::hypot (co, so) / std::hypot (ci, si)), -dph / (juce::MathConstants<double>::twoPi * f / sr) + 0.0);
        }
        check (db (std::sqrt (err / ref)) < -60, "os index " + juce::String (os) + ": error vs delayed input " + juce::String (db (std::sqrt (err / ref)), 1) + " dB, latency " + juce::String (lat) + " samples");
    }

    std::printf ("\n2. Multiband (6 dB/oct) is transparent below every ceiling\n");
    for (int slope : { 6, 12, 24 })
    {
        EngineParams p; p.drive = 0; p.ceiling = 0; p.mb = true; p.slope = slope; for (auto& b : p.band) b.ceiling = 0;
        auto in = [&] (int, int i) { return 0.1f * (float) (std::sin (0.013 * i) + std::sin (0.27 * i) + std::sin (1.3 * i)); };
        auto o = run (p, in, len, sr);
        double s = 0, r = 0; for (int i = 20000; i < len; ++i) { s += (double) o.getSample (0, i) * o.getSample (0, i); r += (double) in (0, i) * in (0, i); }
        check (std::abs (db (std::sqrt (s / r))) < 0.1, juce::String (slope) + " dB/oct: level change " + juce::String (db (std::sqrt (s / r)), 3) + " dB (allpass phase allowed)");
    }

    std::printf ("\n3. Hard clip holds the ceiling without oversampling\n");
    { EngineParams p; p.drive = 6; p.ceiling = -6; p.knee = 0; auto o = run (p, sine (997, 0.9f), len, sr);
      float pk = 0; for (int i = 4096; i < len; ++i) pk = std::max (pk, std::abs (o.getSample (0, i)));
      check (db (pk) <= -6.0f + 0.01f, "peak " + juce::String (db (pk), 2) + " dBFS at ceiling -6"); }

    std::printf ("\n4. Ceiling safety catches oversampling and mid/side overshoot\n");
    for (bool ms : { false, true })
        for (bool safety : { false, true })
        {
            EngineParams p; p.drive = 12; p.ceiling = -6; p.knee = 0; p.osIndex = 3; p.ms = ms; p.safety = safety;
            auto o = run (p, [&] (int ch, int i) { return 0.9f * (float) std::sin (2 * juce::MathConstants<double>::pi * (ch ? 7001.0 : 9973.0) * i / sr); }, len, sr);
            float pk = 0; for (int i = 8192; i < len; ++i) pk = std::max ({ pk, std::abs (o.getSample (0, i)), std::abs (o.getSample (1, i)) });
            const float over = db (pk) + 6.0f;
            if (safety) check (over <= 0.01f, juce::String (ms ? "M/S" : "L/R") + " 8x safety ON: peak " + juce::String (over, 2) + " dB over ceiling");
            else std::printf ("  INFO %s 8x safety OFF: peak %.2f dB over ceiling\n", ms ? "M/S" : "L/R", over);
        }

    std::printf ("\n5. Oversampling reduces aliasing (hard clip, sine driven +6 dB into the ceiling)\n");
    for (int bin : { 1365, 6827, 13653 }) // ~1 kHz, ~5 kHz, ~10 kHz on a 65536-point FFT at 48 kHz (odd bins)
    {
        const double f = bin * sr / 65536.0; float res[5];
        for (int os = 0; os <= 4; ++os) { EngineParams p; p.drive = 6; p.ceiling = -6; p.knee = 0; p.osIndex = os; auto o = run (p, sine (f, 0.5f * 1.0f), len, sr); res[os] = aliasDb (o, 40000, bin, sr); }
        std::printf ("  %5.0f Hz alias energy: OFF %.1f | 2x %.1f | 4x %.1f | 8x %.1f | 16x %.1f dB\n", f, res[0], res[1], res[2], res[3], res[4]);
        check (res[3] < res[0] - 15, juce::String (f, 0) + " Hz: 8x removes " + juce::String (res[0] - res[3], 1) + " dB of in-band aliasing");
    }

    std::printf ("\n6. Delta is silent when nothing is clipped, and equals the removed signal when it is\n");
    { EngineParams p; p.drive = 0; p.ceiling = 0; p.delta = true; auto o = run (p, sine (500, 0.25f), len, sr);
      float pk = 0; for (int i = 4096; i < len; ++i) pk = std::max (pk, std::abs (o.getSample (0, i))); check (db (pk) < -80, "delta peak with no clipping " + juce::String (db (pk), 1) + " dBFS"); }
    { EngineParams pd; pd.drive = 6; pd.ceiling = -6; pd.knee = 0; pd.delta = true; EngineParams pn = pd; pn.delta = false;
      auto in = sine (500, 0.5f); auto od = run (pd, in, len, sr), on = run (pn, in, len, sr);
      double e = 0, r = 0; for (int i = 4096; i < len; ++i) { const float pre = in (0, i) * juce::Decibels::decibelsToGain (6.0f); e += std::pow (od.getSample (0, i) - (pre - on.getSample (0, i)), 2); r += pre * pre; }
      check (db (std::sqrt (e / r)) < -80, "delta = input - output (error " + juce::String (db (std::sqrt (e / r)), 1) + " dB)"); }

    std::printf ("\n7. Level-matched bypass matches the processed loudness\n");
    { EngineParams p; p.drive = 12; p.ceiling = -6; p.knee = 0.5f; auto in = sine (220, 0.5f);
      auto on = run (p, in, len * 2, sr); p.bypass = true; auto ob = run (p, in, len * 2, sr);
      double a = 0, b = 0; for (int i = len; i < len * 2; ++i) { a += (double) on.getSample (0, i) * on.getSample (0, i); b += (double) ob.getSample (0, i) * ob.getSample (0, i); }
      check (std::abs (db (std::sqrt (b / a))) < 0.5, "bypass vs processed RMS " + juce::String (db (std::sqrt (b / a)), 2) + " dB"); }

    std::printf ("\n8. Tone EQ boosts into the clipper\n");
    { EngineParams p; p.drive = 0; p.ceiling = 0; p.toneOn = true; p.tone[1] = { 1000, 6, 1 }; p.tone[0] = { 100, 0, 0.71f }; p.tone[2] = { 8000, 0, 0.71f };
      auto o = run (p, sine (1000, 0.1f), len, sr); float pk = 0; for (int i = 20000; i < len; ++i) pk = std::max (pk, std::abs (o.getSample (0, i)));
      check (std::abs (db (pk / 0.1) - 6.0f) < 0.2f, "+6 dB bell at 1 kHz gives " + juce::String (db (pk / 0.1), 2) + " dB"); }

    std::printf ("\n9. Band solo and band solo delta\n");
    {   // with every band below its ceiling, the soloed bands add back up to the full output (6 dB/oct split is exact)
        auto in = [&] (int, int i) { return 0.1f * (float) (std::sin (0.013 * i) + std::sin (0.27 * i) + std::sin (1.3 * i)); };
        EngineParams p; p.mb = true; p.slope = 6; auto full = run (p, in, len, sr);
        std::vector<juce::AudioBuffer<float>> solos;
        for (int b = 0; b < 3; ++b) { EngineParams q = p; q.solo = b; solos.push_back (run (q, in, len, sr)); }
        double e = 0, r = 0, lowE = 0;
        for (int i = 20000; i < len; ++i) { const double sum = solos[0].getSample (0, i) + solos[1].getSample (0, i) + solos[2].getSample (0, i); e += std::pow (sum - full.getSample (0, i), 2); r += std::pow (full.getSample (0, i), 2); lowE += std::pow (solos[0].getSample (0, i), 2); }
        check (db (std::sqrt (e / r)) < -80, "low + mid + high solos rebuild the full output (error " + juce::String (db (std::sqrt (e / r)), 1) + " dB)");
        check (lowE > 0 && lowE < r, "a solo plays only its own band");
    }
    {   // solo delta = that band's input minus its clipped output; silent when the band is under its ceiling
        auto in = [&] (int, int i) { return 0.9f * (float) std::sin (2 * juce::MathConstants<double>::pi * 60.0 * i / sr) + 0.05f * (float) std::sin (2 * juce::MathConstants<double>::pi * 6000.0 * i / sr); };
        EngineParams p; p.mb = true; p.band[0].ceiling = -12; p.solo = 0; p.delta = true; auto low = run (p, in, len, sr);
        p.solo = 2; auto high = run (p, in, len, sr);
        float pl = 0, ph = 0; for (int i = 20000; i < len; ++i) { pl = std::max (pl, std::abs (low.getSample (0, i))); ph = std::max (ph, std::abs (high.getSample (0, i))); }
        check (db (pl) > -20 && db (ph) < -80, "low solo delta hears the low cut (" + juce::String (db (pl), 1) + " dBFS), high solo delta is silent (" + juce::String (db (ph), 1) + " dBFS)");
    }

    std::printf ("\n10. Update check compares versions as numbers\n");
    check (UpdateChecker::compare ("0.1.9", "0.1.10") < 0, "0.1.10 is newer than 0.1.9");
    check (UpdateChecker::compare ("v0.1.8", "0.1.8") == 0, "a leading v is ignored");
    check (UpdateChecker::compare ("0.2.0", "0.1.12") > 0, "0.2.0 is newer than 0.1.12");

    std::printf (failures ? "\n%d check(s) FAILED\n" : "\nAll checks passed\n", failures);
    return failures ? 1 : 0;
}
