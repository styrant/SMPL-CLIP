#pragma once
#include <juce_opengl/juce_opengl.h>
#include "PluginProcessor.h"
#include "Views.h"
#include "UpdateChecker.h"

class SmplClipEditor : public juce::AudioProcessorEditor, private juce::Timer
{
public:
    explicit SmplClipEditor (SmplClipProcessor&);
    ~SmplClipEditor() override;
    void resized() override;
    bool keyPressed (const juce::KeyPress&) override;
    void mouseUp (const juce::MouseEvent&) override;

    static constexpr int W = 940, H = 714;

private:
    class Content;
    void paint (juce::Graphics&) override { paintStart = juce::Time::getMillisecondCounterHiRes(); }
    void paintOverChildren (juce::Graphics&) override { paintMs = 0.9 * paintMs + 0.1 * (juce::Time::getMillisecondCounterHiRes() - paintStart); }
    void timerCallback() override;
    void onVBlank (double timestamp);
    void frame (double dt);
    void applyScale();
    void applyOpenGL();

    SmplClipProcessor& proc;
    GuiModel model;
    Ctx ctx;
    std::unique_ptr<Content> content;
    juce::OpenGLContext gl;
public:
    UpdateChecker updater;
private:
    bool glAttached = false;
    // drawing follows the monitor's refresh; the timer only steps in if that signal is missing
    std::atomic<double> paintStart { 0 }, paintMs { 0 };
    double lastFrame = 0, lastVBlank = 0, lastDrawn = 0, period = 1.0 / 60.0, slowTick = 0; int skip = 0, extraSkip = 0;
    juce::VBlankAttachment vblank;
    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (SmplClipEditor)
};
