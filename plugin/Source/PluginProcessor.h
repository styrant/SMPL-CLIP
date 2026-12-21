#pragma once
#include <juce_audio_processors/juce_audio_processors.h>
#include "Params.h"
#include "Engine.h"

// Undo history of what the user does in the editor. Every edit is a parameter gesture, so each one is
// recorded whole when the gesture ends; host automation has no gesture and is never recorded.
class EditHistory : private juce::AudioProcessorParameter::Listener
{
public:
    EditHistory (juce::AudioProcessor& p, juce::UndoManager& u) : proc (p), undo (u)
    {
        before.resize ((size_t) proc.getParameters().size());
        for (auto* q : proc.getParameters()) q->addListener (this);
    }
    ~EditHistory() override { for (auto* q : proc.getParameters()) q->removeListener (this); }

private:
    struct Edit : public juce::UndoableAction
    {
        Edit (EditHistory& h, int i, float a, float b) : owner (h), index (i), from (a), to (b) {}
        bool perform() override { if (std::exchange (done, true)) apply (to); return true; }   // the first time it has already happened
        bool undo() override { apply (from); return true; }
        void apply (float v)
        {
            const juce::ScopedValueSetter<bool> quiet (owner.restoring, true);
            auto* q = owner.proc.getParameters()[index];
            q->beginChangeGesture(); q->setValueNotifyingHost (v); q->endChangeGesture();
        }
        EditHistory& owner; int index; float from, to; bool done = false;
    };
    void parameterValueChanged (int, float) override {}
    void parameterGestureChanged (int index, bool starting) override
    {
        if (restoring || ! juce::MessageManager::existsAndIsCurrentThread()) return;
        const float now = proc.getParameters()[index]->getValue();
        if (starting)
        {
            // edits made together (a preset, a mouse-wheel spin) are one step; a pause starts a new one
            if (open == 0 && juce::Time::getMillisecondCounter() - lastEnd > 400) undo.beginNewTransaction();
            ++open; before[(size_t) index] = now;
            return;
        }
        open = juce::jmax (0, open - 1); lastEnd = juce::Time::getMillisecondCounter();
        if (now != before[(size_t) index]) undo.perform (new Edit (*this, index, before[(size_t) index], now));
    }
    juce::AudioProcessor& proc; juce::UndoManager& undo;
    std::vector<float> before; bool restoring = false; int open = 0; juce::uint32 lastEnd = 0;
};

class SmplClipProcessor : public juce::AudioProcessor
{
public:
    SmplClipProcessor();
    ~SmplClipProcessor() override = default;

    void prepareToPlay (double sampleRate, int samplesPerBlock) override;
    void releaseResources() override {}
    bool isBusesLayoutSupported (const BusesLayout&) const override;
    void processBlock (juce::AudioBuffer<float>&, juce::MidiBuffer&) override;
    void processBlockBypassed (juce::AudioBuffer<float>&, juce::MidiBuffer&) override;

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
    juce::AudioProcessorValueTreeState apvts { *this, nullptr, "PARAMS", createLayout() };
    EditHistory history { *this, undo };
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
    // Parameter values looked up once: the audio thread must not build strings or search for them.
    struct Raw
    {
        using V = std::atomic<float>*;
        V drive, ceiling, knee, output, link, delta, bypass, mb, bands, slope, xo1, xo2, toneOn, os, stereo, safety, solo;
        struct Band { V drive, ceiling, knee; } band[3];
        struct Tone { V freq, gain, q; } tone[3];
        explicit Raw (juce::AudioProcessorValueTreeState&);
    } raw { apvts };
    EngineParams readParams() const;
    void run (juce::AudioBuffer<float>&, bool hostBypass);
    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (SmplClipProcessor)
};
