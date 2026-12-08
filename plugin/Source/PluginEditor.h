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
    void timerCallback() override;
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
    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (SmplClipEditor)
};
