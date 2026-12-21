#include "PluginProcessor.h"
#include "PluginEditor.h"

SmplClipProcessor::SmplClipProcessor()
    : AudioProcessor (BusesProperties().withInput ("Input", juce::AudioChannelSet::stereo(), true)
                                       .withOutput ("Output", juce::AudioChannelSet::stereo(), true))
{
    slotA = apvts.copyState();
}

bool SmplClipProcessor::isBusesLayoutSupported (const BusesLayout& layouts) const
{
    const auto out = layouts.getMainOutputChannelSet();
    if (out != juce::AudioChannelSet::mono() && out != juce::AudioChannelSet::stereo()) return false;
    return layouts.getMainInputChannelSet() == out;
}

void SmplClipProcessor::prepareToPlay (double sampleRate, int samplesPerBlock)
{
    engine.prepare (sampleRate, juce::jmax (samplesPerBlock, 32));
    const int lat = engine.latencyFor ((int) raw.os->load());
    setLatencySamples (lat); reportedLatency = lat;
}

SmplClipProcessor::Raw::Raw (juce::AudioProcessorValueTreeState& s)
{
    auto v = [&s] (const juce::String& id) { return s.getRawParameterValue (id); };
    drive = v (ID::drive); ceiling = v (ID::ceiling); knee = v (ID::knee); output = v (ID::output);
    link = v (ID::link); delta = v (ID::delta); bypass = v (ID::bypass); mb = v (ID::mb); bands = v (ID::bands);
    slope = v (ID::slope); xo1 = v (ID::xo1); xo2 = v (ID::xo2); toneOn = v (ID::toneOn); os = v (ID::os);
    stereo = v (ID::stereo); safety = v (ID::safety); solo = v (ID::solo);
    for (int b = 0; b < 3; ++b)
    {
        band[b] = { v (ID::band (b, "drive")), v (ID::band (b, "ceiling")), v (ID::band (b, "knee")) };
        tone[b] = { v (ID::tone (b, "freq")), v (ID::tone (b, "gain")), v (ID::tone (b, "q")) };
    }
}

EngineParams SmplClipProcessor::readParams() const
{
    EngineParams p;
    auto on = [] (Raw::V v) { return v->load() > 0.5f; };
    p.drive = *raw.drive; p.ceiling = *raw.ceiling; p.knee = *raw.knee; p.output = *raw.output;
    p.link = on (raw.link); p.delta = on (raw.delta); p.bypass = on (raw.bypass);
    p.mb = on (raw.mb); p.bands = on (raw.bands) ? 3 : 2;
    const int s = (int) raw.slope->load(); p.slope = s == 0 ? 6 : s == 1 ? 12 : 24;
    p.xo1 = *raw.xo1; p.xo2 = juce::jmax (raw.xo2->load(), p.xo1 * 2.0f);
    for (int b = 0; b < 3; ++b)
    {
        p.band[b] = { *raw.band[b].drive, *raw.band[b].ceiling, *raw.band[b].knee };
        p.tone[b] = { *raw.tone[b].freq, *raw.tone[b].gain, *raw.tone[b].q };
    }
    p.toneOn = on (raw.toneOn); p.osIndex = (int) raw.os->load();
    p.ms = on (raw.stereo); p.safety = on (raw.safety);
    p.solo = (int) raw.solo->load() - 1;
    return p;
}

void SmplClipProcessor::processBlock (juce::AudioBuffer<float>& buffer, juce::MidiBuffer&) { run (buffer, false); }

// The DAW's bypass: same latency as when active, so the track stays in time.
void SmplClipProcessor::processBlockBypassed (juce::AudioBuffer<float>& buffer, juce::MidiBuffer&) { run (buffer, true); }

void SmplClipProcessor::run (juce::AudioBuffer<float>& buffer, bool hostBypass)
{
    juce::ScopedNoDenormals noDenormals;
    auto p = readParams(); p.hostBypass = hostBypass;
    const int lat = engine.latencyFor (p.osIndex);
    if (lat != reportedLatency.load()) { reportedLatency = lat; setLatencySamples (lat); }

    // process in chunks no larger than the prepared block size
    const int total = buffer.getNumSamples(), chunk = juce::jmax (32, getBlockSize());
    for (int start = 0; start < total; start += chunk)
    {
        const int len = juce::jmin (chunk, total - start);
        juce::AudioBuffer<float> view (buffer.getArrayOfWritePointers(), buffer.getNumChannels(), start, len);
        engine.process (view, p, &bus);
    }
}

void SmplClipProcessor::applySnapshot (const juce::ValueTree& t)
{
    if (! t.isValid()) return;
    for (auto* param : getParameters())
        if (auto* rp = dynamic_cast<juce::RangedAudioParameter*> (param))
        {
            auto child = t.getChildWithProperty ("id", rp->paramID);
            if (child.isValid())
            {
                const float v = (float) child.getProperty ("value");
                rp->beginChangeGesture(); rp->setValueNotifyingHost (rp->convertTo0to1 (v)); rp->endChangeGesture();
            }
        }
}

void SmplClipProcessor::switchSlot (int to)
{
    if (to == currentSlot) return;
    (currentSlot == 0 ? slotA : slotB) = apvts.copyState();
    currentSlot = to;
    auto& target = to == 0 ? slotA : slotB;
    if (target.isValid()) applySnapshot (target);
}

void SmplClipProcessor::copySlotToOther()
{
    (currentSlot == 0 ? slotB : slotA) = apvts.copyState();
}

void SmplClipProcessor::getStateInformation (juce::MemoryBlock& dest)
{
    juce::ValueTree root ("SMPLCLIP");
    root.appendChild (apvts.copyState(), nullptr);
    root.appendChild (view.createCopy(), nullptr);
    juce::ValueTree slots ("SLOTS");   // the A/B slot that is not showing; the one that is, is PARAMS
    slots.setProperty ("current", currentSlot, nullptr);
    if (const auto& other = currentSlot == 0 ? slotB : slotA; other.isValid()) slots.appendChild (other.createCopy(), nullptr);
    root.appendChild (slots, nullptr);
    if (auto xml = root.createXml()) copyXmlToBinary (*xml, dest);
}

void SmplClipProcessor::setStateInformation (const void* data, int size)
{
    if (auto xml = getXmlFromBinary (data, size))
    {
        auto root = juce::ValueTree::fromXml (*xml);
        auto params = root.getChildWithName (apvts.state.getType());
        if (params.isValid())
        {
            apvts.replaceState (params.createCopy());
            undo.clearUndoHistory();
            const auto slots = root.getChildWithName ("SLOTS");   // missing in sessions saved before 1.0.3
            currentSlot = (int) slots.getProperty ("current", 0) == 1 ? 1 : 0;
            auto other = slots.getChildWithName (apvts.state.getType());
            (currentSlot == 0 ? slotA : slotB) = params.createCopy();
            (currentSlot == 0 ? slotB : slotA) = other.isValid() ? other.createCopy() : juce::ValueTree();
        }
        auto v = root.getChildWithName ("VIEW");
        if (v.isValid()) view.copyPropertiesFrom (v, nullptr);
    }
}

juce::AudioProcessorEditor* SmplClipProcessor::createEditor() { return new SmplClipEditor (*this); }
juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter() { return new SmplClipProcessor(); }
