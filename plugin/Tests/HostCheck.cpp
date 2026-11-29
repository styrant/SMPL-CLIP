// Loads the built SMPL-CLIP.vst3 the way a DAW does, runs audio through it, round-trips its
// state, toggles every choice parameter, and saves a screenshot of the editor at each window size.
#include <juce_audio_processors/juce_audio_processors.h>
#include <juce_gui_basics/juce_gui_basics.h>
#include <cstdio>

static int failures = 0;
static void check (bool ok, const juce::String& m) { std::printf ("  %s %s\n", ok ? "PASS" : "FAIL", m.toRawUTF8()); if (! ok) ++failures; }

int main (int argc, char** argv)
{
    if (argc < 3) { std::printf ("usage: HostCheck <plugin.vst3> <screenshot-dir>\n"); return 2; }
    juce::ScopedJuceInitialiser_GUI gui;
    juce::AudioPluginFormatManager fm; fm.addFormat (std::make_unique<juce::VST3PluginFormat>());
    juce::OwnedArray<juce::PluginDescription> found; juce::VST3PluginFormat vst3;
    vst3.findAllTypesForFile (found, argv[1]);
    check (found.size() == 1, "plugin found in bundle (" + juce::String (found.size()) + ")");
    if (found.isEmpty()) return 1;
    std::printf ("  name: %s, manufacturer: %s, category: %s\n", found[0]->name.toRawUTF8(), found[0]->manufacturerName.toRawUTF8(), found[0]->category.toRawUTF8());
    juce::String err; auto inst = fm.createPluginInstance (*found[0], 48000, 512, err);
    check (inst != nullptr, "instantiated " + err);
    if (! inst) return 1;
    check (inst->getTotalNumInputChannels() == 2 && inst->getTotalNumOutputChannels() == 2, "stereo in/out");
    check (inst->getParameters().size() >= 30, juce::String (inst->getParameters().size()) + " parameters exposed");

    inst->prepareToPlay (48000, 512);
    juce::AudioBuffer<float> buf (2, 512); juce::MidiBuffer midi; float peak = 0; bool finite = true;
    auto runBlocks = [&] (int nBlocks, float amp)
    {
        peak = 0;
        for (int b = 0; b < nBlocks; ++b)
        {
            for (int i = 0; i < 512; ++i) { const float v = amp * (float) std::sin ((b * 512 + i) * 0.0654); buf.setSample (0, i, v); buf.setSample (1, i, v * 0.8f); }
            inst->processBlock (buf, midi);
            for (int c = 0; c < 2; ++c) for (int i = 0; i < 512; ++i) { const float v = buf.getSample (c, i); finite = finite && std::isfinite (v); if (b > 20) peak = std::max (peak, std::abs (v)); }
        }
    };
    runBlocks (200, 1.0f);
    check (finite, "output is finite");
    check (peak <= juce::Decibels::decibelsToGain (-6.0f) * 1.001f, "default settings hold -6 dBFS ceiling (peak " + juce::String (juce::Decibels::gainToDecibels (peak), 2) + " dBFS)");

    // sweep every choice/bool parameter through all values while processing
    for (auto* p : inst->getParameters())
    {
        const int steps = p->getNumSteps(); if (steps < 2 || steps > 8) continue;
        for (int s = 0; s < steps; ++s) { p->setValue ((float) s / (float) (steps - 1)); runBlocks (8, 1.0f); }
        p->setValue (p->getDefaultValue());
    }
    check (finite, "all discrete parameter values process without NaN/inf");
    std::printf ("  reported latency at 16x: "); for (auto* p : inst->getParameters()) if (p->getName (32) == "Oversampling") { p->setValue (1.0f); runBlocks (4, 0.5f); std::printf ("%d samples\n", inst->getLatencySamples()); p->setValue (0); runBlocks (4, 0.5f); }

    // state round trip
    for (auto* p : inst->getParameters()) if (p->getName (32) == "Drive") p->setValue (0.75f);
    juce::MemoryBlock st; inst->getStateInformation (st);
    for (auto* p : inst->getParameters()) if (p->getName (32) == "Drive") p->setValue (0.1f);
    inst->setStateInformation (st.getData(), (int) st.getSize());
    float drive = 0; for (auto* p : inst->getParameters()) if (p->getName (32) == "Drive") drive = p->getValue();
    check (std::abs (drive - 0.75f) < 1e-3f, "state save/restore round-trips (drive " + juce::String (drive, 3) + ")");

    // optional preset for screenshots: argv[3] == "mb" turns on multiband, tone and mid/side
    const juce::String mode = argc > 3 ? juce::String (argv[3]) : juce::String();
    auto setByName = [&] (const juce::String& n, float plain)
    { for (auto* p : inst->getParameters()) if (p->getName (64) == n) if (auto* rp = dynamic_cast<juce::HostedAudioProcessorParameter*> (p)) { (void) rp; p->setValue (p->getValueForText (juce::String (plain))); } };
    if (mode == "mb")
    {
        for (auto* p : inst->getParameters())
        {
            const auto n = p->getName (64);
            if (n == "Multiband" || n == "Tone") p->setValue (1.0f);
            if (n == "Stereo Mode") p->setValue (1.0f);
            if (n == "Low Ceiling") p->setValue (p->getValueForText ("-9"));
            if (n == "High Ceiling") p->setValue (p->getValueForText ("-4"));
            if (n == "LOW SHELF Gain") p->setValue (p->getValueForText ("4"));
            if (n == "Drive") p->setValue (p->getValueForText ("10"));
        }
    }
    (void) setByName;

    // editor
    std::unique_ptr<juce::AudioProcessorEditor> ed (inst->createEditorIfNeeded());
    check (ed != nullptr, "editor opens");
    if (ed)
    {
        std::printf ("  editor size %d x %d\n", ed->getWidth(), ed->getHeight());
        ed->setTopLeftPosition (0, 0); ed->addToDesktop (0); ed->setVisible (true);
        check (ed->isResizable(), "editor is resizable");
        if (const int rw = juce::SystemStats::getEnvironmentVariable ("RESIZE_W", "0").getIntValue(); rw > 0)
        {   // resize from the host side, as a DAW does when the user drags the window corner
            ed->setSize (rw, juce::roundToInt (rw * 714.0 / 940.0));
            for (int i = 0; i < 10; ++i) juce::MessageManager::getInstance()->runDispatchLoopUntil (20);
            std::printf ("  host resized editor to %d x %d\n", ed->getWidth(), ed->getHeight());
        }
        // keep the editor up with audio running so an external tool can capture the screen
        const int holdMs = juce::SystemStats::getEnvironmentVariable ("HOLD_MS", "1500").getIntValue();
        for (int t = 0; t < holdMs; t += 20) { runBlocks (2, 1.0f); juce::MessageManager::getInstance()->runDispatchLoopUntil (20); }
        check (finite, "output stays finite with the editor open");
        std::fflush (stdout);
        std::_Exit (failures ? 1 : 0); // skip window teardown in this minimal host
    }
    inst->releaseResources(); inst.reset();
    std::printf (failures ? "\n%d check(s) FAILED\n" : "\nAll host checks passed\n", failures);
    return failures ? 1 : 0;
}
