#pragma once
#include <juce_audio_processors/juce_audio_processors.h>
#include "Theme.h"
#include "Model.h"

// Shared editor state handed to every view and widget.
struct Ctx
{
    juce::AudioProcessorValueTreeState& apvts;
    GuiModel& model;
    Pal pal;
    int editBand = 0, tab = 0, toneSel = 0, step = 3;
    float floorDb = -36.0f;   // bottom of the LVL and CURVE scales
    bool labels = true, overlays = true;

    float get (const juce::String& id) const { return apvts.getRawParameterValue (id)->load(); }
    juce::RangedAudioParameter* p (const juce::String& id) const { return apvts.getParameter (id); }
    void begin (const juce::String& id) { if (auto* q = p (id)) q->beginChangeGesture(); }
    void put (const juce::String& id, float v) { if (auto* q = p (id)) q->setValueNotifyingHost (q->convertTo0to1 (v)); }
    void end (const juce::String& id) { if (auto* q = p (id)) q->endChangeGesture(); }
    void set (const juce::String& id, float v) { begin (id); put (id, v); end (id); }
    bool mb() const { return get ("mb") > 0.5f; }
    bool three() const { return get ("bands") > 0.5f; }
    std::vector<int> bands() const { return three() ? std::vector<int> { 0, 1, 2 } : std::vector<int> { 0, 2 }; }
    int soloBand() const { const int b = (int) get ("solo") - 1; return mb() && b >= 0 && (b != 1 || three()) ? b : -1; }   // -1: nothing soloed
    std::function<void (int)> selectBand;            // makes a band the one being edited (knobs, solo and views follow)
    int focusBand() const { return mb() && tab == 2 ? editBand : -1; }
};

inline void drawTag (juce::Graphics& g, float x, float y, const juce::String& t, juce::Colour bg, juce::Colour fg, int align /*0 left 1 centre 2 right*/)
{
    auto f = monoFont (10.0f, true); g.setFont (f);
    const float w = juce::GlyphArrangement::getStringWidth (f, t) + 10.0f;
    const float bx = align == 2 ? x - w : align == 1 ? x - w / 2 : x;
    g.setColour (bg); g.fillRoundedRectangle (bx, y - 8, w, 16, 3.0f);
    g.setColour (fg); g.drawText (t, juce::Rectangle<float> (bx, y - 8, w, 16), juce::Justification::centred);
}
struct TagItem { float y; juce::String text; juce::Colour bg, fg; };
inline void stackTags (juce::Graphics& g, float xr, std::vector<TagItem> items, float yMin, float yMax)
{
    std::sort (items.begin(), items.end(), [] (auto& a, auto& b) { return a.y < b.y; });
    for (size_t i = 1; i < items.size(); ++i) if (items[i].y - items[i - 1].y < 17) items[i].y = items[i - 1].y + 17;
    if (! items.empty() && items.back().y > yMax) { const float o = items.back().y - yMax; for (auto& t : items) t.y -= o; }
    for (size_t i = 0; i < items.size(); ++i) { if (items[i].y < yMin) items[i].y = yMin; if (i && items[i].y - items[i - 1].y < 17) items[i].y = items[i - 1].y + 17; }
    for (auto& t : items) drawTag (g, xr, t.y, t.text, t.bg, t.fg, 2);
}

// --------------------------------------------------------------------------------------------
class Knob : public juce::Component, private juce::Slider::Listener
{
public:
    Knob (Ctx& c, int diameter = 58) : ctx (c), dia (diameter)
    {
        slider.setSliderStyle (juce::Slider::RotaryHorizontalVerticalDrag);
        slider.setTextBoxStyle (juce::Slider::NoTextBox, false, 0, 0);
        slider.setRotaryParameters (juce::MathConstants<float>::pi * 1.25f, juce::MathConstants<float>::pi * 2.75f, true);
        slider.setMouseDragSensitivity (220);
        slider.setLookAndFeel (&lnf);
        addAndMakeVisible (slider);
        value.setJustificationType (juce::Justification::centred);
        value.setFont (monoFont (12.0f, true));
        value.setEditable (true, false, false);
        value.setTooltip ("Click to type a value");
        value.onTextChange = [this] { typed (value.getText()); };
        addAndMakeVisible (value);
        slider.addListener (this);
    }
    ~Knob() override { slider.setLookAndFeel (nullptr); }

    void bind (const juce::String& paramId, const juce::String& lbl, juce::Colour arc, double resetValue)
    {
        if (paramId == id && att) { label = lbl; lnf.arc = arc; repaint(); return; }
        att.reset(); id = paramId; label = lbl; lnf.arc = arc;
        att = std::make_unique<juce::AudioProcessorValueTreeState::SliderAttachment> (ctx.apvts, id, slider);
        slider.setDoubleClickReturnValue (true, resetValue);
        refreshText(); repaint();
    }
    void setDim (bool d) { dim = d; setAlpha (d ? 0.38f : 1.0f); }
    void refreshText() { if (auto* q = ctx.p (id)) if (! value.isBeingEdited()) value.setText (q->getCurrentValueAsText(), juce::dontSendNotification); }
    void paint (juce::Graphics& g) override
    {
        g.setColour (ctx.pal.label); g.setFont (monoFont (10.0f, true));
        g.drawText (label, 0, dia + 2, getWidth(), 14, juce::Justification::centred);
        value.setColour (juce::Label::textColourId, ctx.pal.text);
    }
    void resized() override { slider.setBounds ((getWidth() - dia) / 2, 0, dia, dia); value.setBounds (0, dia + 16, getWidth(), 16); }
    juce::Slider slider; juce::String id;

private:
    struct LnF : juce::LookAndFeel_V4
    {
        juce::Colour arc { 0xff9fe3ff };
        void drawRotarySlider (juce::Graphics& g, int x, int y, int w, int h, float pos, float a0, float a1, juce::Slider&) override
        {
            auto b = juce::Rectangle<float> ((float) x, (float) y, (float) w, (float) h).reduced (3);
            const float r = b.getWidth() / 2 - 2, cx = b.getCentreX(), cy = b.getCentreY(), ang = a0 + pos * (a1 - a0);
            juce::Path track; track.addCentredArc (cx, cy, r, r, 0, a0, a1, true);
            g.setColour (juce::Colour (0xff10151c)); g.strokePath (track, juce::PathStrokeType (r * 0.17f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
            if (pos > 0.002f) { juce::Path v; v.addCentredArc (cx, cy, r, r, 0, a0, ang, true); g.setColour (arc); g.strokePath (v, juce::PathStrokeType (r * 0.17f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded)); }
            const float cr = r * 0.68f;
            g.setColour (juce::Colour (0xff2e3744)); g.fillEllipse (cx - cr, cy - cr, cr * 2, cr * 2);
            g.setColour (juce::Colour (0xff3b4655)); g.drawEllipse (cx - cr, cy - cr, cr * 2, cr * 2, 1.0f);
            juce::Path ptr; ptr.addRoundedRectangle (-1.25f, -cr, 2.5f, cr * 0.45f, 1.2f);
            g.setColour (juce::Colour (0xffdfe6ef)); g.fillPath (ptr, juce::AffineTransform::rotation (ang).translated (cx, cy));
        }
    } lnf;
    Ctx& ctx; int dia; bool dim = false;
    juce::Label value; juce::String label;
    std::unique_ptr<juce::AudioProcessorValueTreeState::SliderAttachment> att;
    void sliderValueChanged (juce::Slider*) override { refreshText(); }
    void typed (juce::String t)
    {
        auto* q = ctx.p (id); if (! q) return;
        t = t.trim().toUpperCase().replace (juce::CharPointer_UTF8 ("\xe2\x88\x92"), "-");
        float v;
        if (t == "HARD") v = 0;
        else { v = t.getFloatValue(); if (t.containsChar ('K')) v *= 1000; if (t.containsChar ('%')) v /= 100; else if (id.endsWith ("knee") && v > 1) v /= 100; }
        ctx.set (id, q->getNormalisableRange().snapToLegalValue (v));
        refreshText();
    }
};

// --------------------------------------------------------------------------------------------
// Segmented option selector; draws itself, options share the width equally.
class Seg : public juce::Component
{
public:
    Seg (Ctx& c, juce::StringArray opts) : options (std::move (opts)), ctx (c) {}
    std::function<int()> getSel;
    std::function<void (int)> onPick;
    std::function<juce::Colour (int)> colourFor;     // optional per-option text colour
    std::function<bool (int)> isDisabled;
    bool frosted = false;
    void paint (juce::Graphics& g) override
    {
        auto b = getLocalBounds().toFloat();
        g.setColour (frosted ? ctx.pal.bezel.withAlpha (0.55f) : ctx.pal.bezel); g.fillRoundedRectangle (b, 5.0f);
        const int sel = getSel ? getSel() : -1; const float w = (b.getWidth() - 4) / (float) options.size();
        for (int i = 0; i < options.size(); ++i)
        {
            auto r = juce::Rectangle<float> (2 + i * w, 2, w, b.getHeight() - 4);
            const bool on = i == sel, dis = isDisabled && isDisabled (i);
            if (on) { g.setColour (ctx.pal.light ? juce::Colour (0xff4a5464) : juce::Colour (0xff3a4555)); g.fillRoundedRectangle (r, 4.0f); }
            auto tc = colourFor ? colourFor (i) : (on ? ctx.pal.text : ctx.pal.label);
            if (ctx.pal.light && ! colourFor) tc = on ? juce::Colours::white : juce::Colour (0xffc6ccd5);
            g.setColour (dis ? tc.withAlpha (0.3f) : tc); g.setFont (monoFont (frosted ? 10.0f : 11.0f, true));
            g.drawText (options[i], r, juce::Justification::centred);
            if (on && colourFor) { g.setColour (colourFor (i)); g.fillRect (r.getX() + 6, r.getBottom() - 2, r.getWidth() - 12, 2.0f); }
        }
    }
    void mouseDown (const juce::MouseEvent& e) override
    {
        const int i = juce::jlimit (0, options.size() - 1, (int) ((e.position.x - 2) / ((getWidth() - 4) / (float) options.size())));
        if (isDisabled && isDisabled (i)) return;
        if (onPick) onPick (i); repaint();
    }
    juce::StringArray options;
private:
    Ctx& ctx;
};

// Simple custom-drawn button (toggle or momentary).
class Btn : public juce::Component
{
public:
    Btn (Ctx& c, juce::String t) : text (std::move (t)), ctx (c) {}
    std::function<bool()> isOn;
    std::function<void()> onClick;
    juce::Colour onColour { 0xffff4f8b }, onText { 0xff1a0710 };
    juce::String text; bool enabledFlag = true;
    void paint (juce::Graphics& g) override
    {
        auto b = getLocalBounds().toFloat().reduced (0.5f);
        const bool on = isOn && isOn();
        g.setColour (on ? onColour : ctx.pal.bezel); g.fillRoundedRectangle (b, 4.0f);
        g.setColour (on ? onColour : (ctx.pal.light ? juce::Colour (0xff9aa3af) : juce::Colour (0xff2b3442))); g.drawRoundedRectangle (b, 4.0f, 1.0f);
        g.setColour ((on ? onText : ctx.pal.label).withMultipliedAlpha (enabledFlag ? 1.0f : 0.35f));
        g.setFont (monoFont (11.0f, true)); g.drawText (text, b, juce::Justification::centred);
    }
    void mouseUp (const juce::MouseEvent& e) override { if (enabledFlag && getLocalBounds().contains (e.getPosition()) && onClick) { onClick(); repaint(); } }
private:
    Ctx& ctx;
};
