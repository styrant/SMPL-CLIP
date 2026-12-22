#pragma once
#include "Widgets.h"

// Display components ported from design/views.html.

struct Geo { std::vector<float> ceilY; std::function<float (float)> dbAt; std::vector<std::pair<int, float>> bandY; juce::Point<float> knee { -100, -100 }; std::function<float (float)> dbAtX; };

class ScopeBase : public juce::Component
{
public:
    explicit ScopeBase (Ctx& c) : ctx (c) {}
    void mouseMove (const juce::MouseEvent& e) override;
    void mouseExit (const juce::MouseEvent&) override { hover = false; }
    void mouseDown (const juce::MouseEvent& e) override;
    void mouseDrag (const juce::MouseEvent& e) override;
    void mouseUp (const juce::MouseEvent&) override;
    void mouseWheelMove (const juce::MouseEvent& e, const juce::MouseWheelDetails& w) override;
    std::function<void (int)> onZoom;
protected:
    Ctx& ctx; Geo geo; bool hover = false; juce::Point<float> hp; juce::String dragId; int dragMode = 0; // 1 ceiling, 2 band, 3 knee
    struct Cols { int n = 0; double bpp = 1, col0 = 0; float x0 = 0; int64_t start = 0; std::vector<float> iM, im, oM, om, bm[3], bo[3]; std::vector<uint8_t> cl; };
    Cols columns (int n, float padL) const;
    std::vector<TagItem> bandLines (juce::Graphics&, float x0, float x1, std::function<float (float, int)> yOf, bool mirror, std::vector<float> taken);
    void bandEnvelopes (juce::Graphics&, const Cols&, std::function<float (float, int)> yOf, bool mirror);
    bool stacked() const;
    float laneHeight() const;
    float hitX (const Cols&, const GuiModel::Hit&) const;
    struct Label { GuiModel::Hit h; float alpha; bool on; };
    std::vector<Label> shown; double shownKey = -1;    // labels on screen, kept between frames so they can fade when a bigger cut replaces them
    void updateLabels (const Cols&, float left, float right, int focus);
    void drawLabels (juce::Graphics&, const Cols&, float left, float right, int focus, std::function<float (const GuiModel::Hit&)> peakY);
    void legend (juce::Graphics&, float x, float y);
    void hoverReadout (juce::Graphics&, const Cols&, float padL, float ph, float top, float bot);
    void txt (juce::Graphics& g, const juce::String& s, float x, float y, int align, juce::Colour c, float size = 10.0f) const;
    void dashLine (juce::Graphics& g, float x0, float x1, float y, juce::Colour c, std::vector<float> dash, float th = 1.0f) const;
};

class LvlView : public ScopeBase { public: using ScopeBase::ScopeBase; void paint (juce::Graphics&) override; };
class WaveView : public ScopeBase { public: using ScopeBase::ScopeBase; void paint (juce::Graphics&) override; float vm = 1; };
class CurveView : public ScopeBase { public: using ScopeBase::ScopeBase; void paint (juce::Graphics&) override; float pin = 0; };

class MeterView : public juce::Component
{
public:
    explicit MeterView (Ctx& c) : ctx (c) { setTooltip(); }
    void paint (juce::Graphics&) override;
    void mouseDown (const juce::MouseEvent&) override { for (auto& h : hold) h = { 0, 0, 0 }; }
private:
    void setTooltip() {}
    Ctx& ctx; struct H { float live, hold; double t; }; std::array<H, 4> hold {};
};

class StripView : public juce::Component
{
public:
    explicit StripView (Ctx& c) : ctx (c) {}
    void paint (juce::Graphics&) override;
    void mouseMove (const juce::MouseEvent&) override;
    void mouseDown (const juce::MouseEvent&) override;
    void mouseDrag (const juce::MouseEvent&) override;
    void mouseUp (const juce::MouseEvent&) override;
    void mouseDoubleClick (const juce::MouseEvent&) override;
    void mouseWheelMove (const juce::MouseEvent&, const juce::MouseWheelDetails&) override;
    float meterW = 150;
    std::function<void()> onToneSelect;
private:
    Ctx& ctx; int drag = -1; // 0..2 tone nodes, 10/11 crossovers
    float pl = 48, pr = 158, top = 6, bot = 82;
    float X (float f) const { return pl + std::log (f / 20.0f) / std::log (1000.0f) * ((float) getWidth() - pl - pr); }
    float F (float x) const { return 20.0f * std::pow (1000.0f, (x - pl) / ((float) getWidth() - pl - pr)); }
    float GY (float d) const { return top + (18 - juce::jlimit (-18.0f, 18.0f, d)) / 36.0f * (bot - top); }
    float eqDb (float f) const;
    int hitNode (juce::Point<float> p) const;
    int hitXo (juce::Point<float> p) const;
};
