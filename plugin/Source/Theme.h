#pragma once
#include <juce_gui_basics/juce_gui_basics.h>

struct Theme
{
    juce::String name; bool light = false;
    juce::Colour face, bezel, label, text;
};
struct MeterTheme { juce::String name; juce::Colour kept, shave, ceil; };

inline const std::vector<Theme>& guiThemes()
{
    static const std::vector<Theme> t {
        { "GRAPHITE", false, juce::Colour (0xff232a35), juce::Colour (0xff151a22), juce::Colour (0xff8693a6), juce::Colour (0xffdfe6ef) },
        { "MIDNIGHT", false, juce::Colour (0xff141a2b), juce::Colour (0xff0a0e19), juce::Colour (0xff7d8bb0), juce::Colour (0xffe2e8f7) },
        { "WALNUT",   false, juce::Colour (0xff2e2621), juce::Colour (0xff1b1613), juce::Colour (0xffa39280), juce::Colour (0xfff0e6da) },
        { "LIGHT",    true,  juce::Colour (0xffd7dbe1), juce::Colour (0xffaab2bd), juce::Colour (0xff4d5765), juce::Colour (0xff141a22) },
        { "ONYX",     false, juce::Colour (0xff141414), juce::Colour (0xff050505), juce::Colour (0xff8a8a8a), juce::Colour (0xfff2f2f2) } };
    return t;
}
inline const std::vector<MeterTheme>& meterThemes()
{
    static const std::vector<MeterTheme> t {
        { "CLASSIC",    juce::Colour (0xff9fe3ff), juce::Colour (0xffff4f8b), juce::Colour (0xffffb547) },
        { "HEAT",       juce::Colour (0xff8be07a), juce::Colour (0xffff5a3c), juce::Colour (0xffffd84a) },
        { "MONO",       juce::Colour (0xffc9d1db), juce::Colour (0xffff7a45), juce::Colour (0xffffffff) },
        { "COLORBLIND", juce::Colour (0xff56b4e9), juce::Colour (0xffe69f00), juce::Colour (0xfff0e442) },
        { "OCEAN",      juce::Colour (0xff4fd1c5), juce::Colour (0xffff7b6b), juce::Colour (0xffffd166) } };
    return t;
}

// colours shared by all views; screen colours stay dark in every interface theme
struct Pal
{
    juce::Colour face, bezel, label, text; bool light = false;
    juce::Colour screen { 0xff0d1218 }, grid { 0xff1b2430 }, gridHi { 0xff2a3646 }, slabel { 0xff7f8ca0 }, stext { 0xffdfe6ef };
    juce::Colour kept, shave, ceil;
    juce::Colour band[3] { juce::Colour (0xff8fa8ff), juce::Colour (0xff7ee0a3), juce::Colour (0xffe3a6ff) };
    juce::Colour ink { 0xff0d1218 };
};

inline juce::Font monoFont (float h, bool bold = false)
{
    return juce::Font (juce::FontOptions (juce::Font::getDefaultMonospacedFontName(), h, bold ? juce::Font::bold : juce::Font::plain));
}
inline juce::String fmtDb (float v, int d = 1)
{
    const float r = (float) (std::round (v * std::pow (10.0, d)) / std::pow (10.0, d));
    juce::String s (std::abs (r), d);
    return (r < 0 ? juce::String (juce::CharPointer_UTF8 ("\xe2\x88\x92")) : r > 0 ? "+" : "") + s;
}
inline juce::String fmtHz (float f) { return f >= 1000 ? juce::String (f / 1000, f >= 10000 ? 0 : 1) + " kHz" : juce::String (juce::roundToInt (f)) + " Hz"; }
inline float lin2db (float x) { return 20.0f * std::log10 (std::max (x, 1e-9f)); }
inline float db2lin (float d) { return std::pow (10.0f, d / 20.0f); }
