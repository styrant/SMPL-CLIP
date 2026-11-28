#pragma once
#include <juce_audio_processors/juce_audio_processors.h>
#include "Params.h"
#include "Engine.h"

class SmplClipProcessor : public juce::AudioProcessor
{
public:
    SmplClipProcessor();
    ~SmplClipProcessor() override = default;

    void prepareToPlay (double sampleRate, int samplesPerBlock) override;
    void releaseResources() override {}
    bool isBusesLayoutSupported (const BusesLayout&) const override;
    void processBlock (juce::AudioBuffer<float>&, juce::MidiBuffer&) override;

    juce::AudioProcessorEditor* createEditor() override;
    bool hasEditor() const override { return true; }
    const juce::String getName() const override { return "SMPL-CLIP"; }
    bool acceptsMidi() const override { return false; }
    bool producesMidi() const override { return false; }
    double getTailLengthSeconds() const override { return 0.0; }
    int getNumPrograms() override { return 1; }
    int getCurrentProgram() override { return 0; }
    void setCurrentProgram (int) override {}
    const juce::String getProgramName (int) override { return {}; }
    void changeProgramName (int, const juce::String&) override {}
    void getStateInformation (juce::MemoryBlock&) override;
    void setStateInformation (const void*, int) override;

    juce::UndoManager undo;
    juce::AudioProcessorValueTreeState apvts { *this, &undo, "PARAMS", createLayout() };
    AnalysisBus bus;

    // editor-only settings (theme, view, window size, OpenGL...) saved with the session
    juce::ValueTree view { "VIEW" };
    // A/B comparison slots (parameter snapshots)
    juce::ValueTree slotA, slotB; int currentSlot = 0;
    void switchSlot (int to);
    void copySlotToOther();
    void applySnapshot (const juce::ValueTree& t);

private:
    Engine engine;
    std::atomic<int> reportedLatency { -1 };
    EngineParams readParams() const;
    float get (const juce::String& id) const { return apvts.getRawParameterValue (id)->load(); }
    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (SmplClipProcessor)
};
