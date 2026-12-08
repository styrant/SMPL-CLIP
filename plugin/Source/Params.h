#pragma once
#include <juce_audio_processors/juce_audio_processors.h>

// Parameter IDs and the parameter layout. Ranges match design/views.html.
namespace ID
{
    inline constexpr auto drive   = "drive";
    inline constexpr auto ceiling = "ceiling";
    inline constexpr auto knee    = "knee";
    inline constexpr auto output  = "output";
    inline constexpr auto link    = "link";
    inline constexpr auto delta   = "delta";
    inline constexpr auto bypass  = "bypassMatched";
    inline constexpr auto mb      = "mb";
    inline constexpr auto bands   = "bands";   // 0 = 2 bands, 1 = 3 bands
    inline constexpr auto slope   = "slope";   // 0 = 6, 1 = 12, 2 = 24 dB/oct
    inline constexpr auto xo1     = "xo1";
    inline constexpr auto xo2     = "xo2";
    inline constexpr auto toneOn  = "toneOn";
    inline constexpr auto os      = "os";      // 0 off, 1 2x, 2 4x, 3 8x, 4 16x
    inline constexpr auto stereo  = "stereo";  // 0 L/R, 1 M/S
    inline constexpr auto safety  = "safety";
    inline constexpr auto solo    = "solo";    // 0 off, 1 low, 2 mid, 3 high (multiband only)

    inline juce::String band (int b, const char* what) { return "b" + juce::String (b) + "_" + what; }
    inline juce::String tone (int b, const char* what) { return "t" + juce::String (b) + "_" + what; }
}

struct ToneSpec { const char* name; float fMin, fMax, qMin, qMax, fDef, qDef; };
inline constexpr ToneSpec toneSpecs[3] = {
    { "LOW SHELF",  40.0f,   400.0f, 0.25f, 2.0f,  100.0f, 0.71f },
    { "MID BELL",   200.0f,  5000.0f, 0.30f, 4.0f, 1000.0f, 1.0f  },
    { "HIGH SHELF", 2000.0f, 18000.0f, 0.25f, 2.0f, 8000.0f, 0.71f } };

inline juce::NormalisableRange<float> logRange (float lo, float hi)
{
    return { lo, hi,
             [] (float s, float e, float t) { return s * std::pow (e / s, t); },
             [] (float s, float e, float v) { return std::log (v / s) / std::log (e / s); } };
}

inline juce::AudioProcessorValueTreeState::ParameterLayout createLayout()
{
    using namespace juce;
    AudioProcessorValueTreeState::ParameterLayout l;
    auto db = [] (float v, int) { return String (v, 1) + " dB"; };
    auto pct = [] (float v, int) { return v < 0.005f ? String ("HARD") : String (roundToInt (v * 100)) + "%"; };
    auto hz = [] (float v, int) { return v >= 1000 ? String (v / 1000, 1) + " kHz" : String (roundToInt (v)) + " Hz"; };

    l.add (std::make_unique<AudioParameterFloat> (ParameterID { ID::drive, 1 }, "Drive", NormalisableRange<float> (0, 24, 0.01f), 0.0f, AudioParameterFloatAttributes().withStringFromValueFunction (db)));
    l.add (std::make_unique<AudioParameterFloat> (ParameterID { ID::ceiling, 1 }, "Ceiling", NormalisableRange<float> (-18, 0, 0.01f), 0.0f, AudioParameterFloatAttributes().withStringFromValueFunction (db)));
    l.add (std::make_unique<AudioParameterFloat> (ParameterID { ID::knee, 1 }, "Knee", NormalisableRange<float> (0, 1, 0.001f), 0.5f, AudioParameterFloatAttributes().withStringFromValueFunction (pct)));
    l.add (std::make_unique<AudioParameterFloat> (ParameterID { ID::output, 1 }, "Output", NormalisableRange<float> (-12, 12, 0.01f), 0.0f, AudioParameterFloatAttributes().withStringFromValueFunction (db)));
    l.add (std::make_unique<AudioParameterBool> (ParameterID { ID::link, 1 }, "Ceiling Output Link", false));
    l.add (std::make_unique<AudioParameterBool> (ParameterID { ID::delta, 1 }, "Delta", false));
    l.add (std::make_unique<AudioParameterBool> (ParameterID { ID::bypass, 1 }, "Bypass (Level Matched)", false));
    l.add (std::make_unique<AudioParameterBool> (ParameterID { ID::mb, 1 }, "Multiband", false));
    l.add (std::make_unique<AudioParameterChoice> (ParameterID { ID::bands, 1 }, "Bands", StringArray { "2 Band", "3 Band" }, 1));
    l.add (std::make_unique<AudioParameterChoice> (ParameterID { ID::slope, 1 }, "Crossover Slope", StringArray { "6 dB", "12 dB", "24 dB" }, 0));
    l.add (std::make_unique<AudioParameterFloat> (ParameterID { ID::xo1, 1 }, "Crossover Low", logRange (40, 4000), 150.0f, AudioParameterFloatAttributes().withStringFromValueFunction (hz)));
    l.add (std::make_unique<AudioParameterFloat> (ParameterID { ID::xo2, 1 }, "Crossover High", logRange (800, 12000), 2500.0f, AudioParameterFloatAttributes().withStringFromValueFunction (hz)));
    const char* bandNames[3] = { "Low", "Mid", "High" };
    for (int b = 0; b < 3; ++b)
    {
        l.add (std::make_unique<AudioParameterFloat> (ParameterID { ID::band (b, "drive"), 1 }, String (bandNames[b]) + " Drive", NormalisableRange<float> (0, 24, 0.01f), 0.0f, AudioParameterFloatAttributes().withStringFromValueFunction (db)));
        l.add (std::make_unique<AudioParameterFloat> (ParameterID { ID::band (b, "ceiling"), 1 }, String (bandNames[b]) + " Ceiling", NormalisableRange<float> (-18, 0, 0.01f), 0.0f, AudioParameterFloatAttributes().withStringFromValueFunction (db)));
        l.add (std::make_unique<AudioParameterFloat> (ParameterID { ID::band (b, "knee"), 1 }, String (bandNames[b]) + " Knee", NormalisableRange<float> (0, 1, 0.001f), 0.5f, AudioParameterFloatAttributes().withStringFromValueFunction (pct)));
    }
    l.add (std::make_unique<AudioParameterBool> (ParameterID { ID::toneOn, 1 }, "Tone", false));
    for (int b = 0; b < 3; ++b)
    {
        auto& t = toneSpecs[b];
        l.add (std::make_unique<AudioParameterFloat> (ParameterID { ID::tone (b, "freq"), 1 }, String (t.name) + " Freq", logRange (t.fMin, t.fMax), t.fDef, AudioParameterFloatAttributes().withStringFromValueFunction (hz)));
        l.add (std::make_unique<AudioParameterFloat> (ParameterID { ID::tone (b, "gain"), 1 }, String (t.name) + " Gain", NormalisableRange<float> (-18, 18, 0.01f), 0.0f, AudioParameterFloatAttributes().withStringFromValueFunction (db)));
        l.add (std::make_unique<AudioParameterFloat> (ParameterID { ID::tone (b, "q"), 1 }, String (t.name) + " Q", logRange (t.qMin, t.qMax), t.qDef, AudioParameterFloatAttributes().withStringFromValueFunction ([] (float v, int) { return String (v, 2); })));
    }
    l.add (std::make_unique<AudioParameterChoice> (ParameterID { ID::os, 1 }, "Oversampling", StringArray { "Off", "2x", "4x", "8x", "16x" }, 0));
    l.add (std::make_unique<AudioParameterChoice> (ParameterID { ID::stereo, 1 }, "Stereo Mode", StringArray { "L/R", "Mid/Side" }, 0));
    l.add (std::make_unique<AudioParameterBool> (ParameterID { ID::safety, 1 }, "Ceiling Safety", false));
    l.add (std::make_unique<AudioParameterChoice> (ParameterID { ID::solo, 1 }, "Solo Band", StringArray { "Off", "Low", "Mid", "High" }, 0));
    return l;
}
