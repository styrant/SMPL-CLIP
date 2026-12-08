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
    const int lat = engine.latencyFor ((int) get (ID::os));
    setLatencySamples (lat); reportedLatency = lat;
}

EngineParams SmplClipProcessor::readParams() const
{
    EngineParams p;
    p.drive = get (ID::drive); p.ceiling = get (ID::ceiling); p.knee = get (ID::knee); p.output = get (ID::output);
    p.link = get (ID::link) > 0.5f; p.delta = get (ID::delta) > 0.5f; p.bypass = get (ID::bypass) > 0.5f;
    p.mb = get (ID::mb) > 0.5f; p.bands = get (ID::bands) > 0.5f ? 3 : 2;
    const int s = (int) get (ID::slope); p.slope = s == 0 ? 6 : s == 1 ? 12 : 24;
    p.xo1 = get (ID::xo1); p.xo2 = juce::jmax (get (ID::xo2), p.xo1 * 2.0f);
    for (int b = 0; b < 3; ++b)
    {
        p.band[b] = { get (ID::band (b, "drive")), get (ID::band (b, "ceiling")), get (ID::band (b, "knee")) };
        p.tone[b] = { get (ID::tone (b, "freq")), get (ID::tone (b, "gain")), get (ID::tone (b, "q")) };
    }
    p.toneOn = get (ID::toneOn) > 0.5f; p.osIndex = (int) get (ID::os);
    p.ms = get (ID::stereo) > 0.5f; p.safety = get (ID::safety) > 0.5f;
    p.solo = (int) get (ID::solo) - 1;
    return p;
}

void SmplClipProcessor::processBlock (juce::AudioBuffer<float>& buffer, juce::MidiBuffer&)
{
    juce::ScopedNoDenormals noDenormals;
    const auto p = readParams();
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
    if (auto xml = root.createXml()) copyXmlToBinary (*xml, dest);
}

void SmplClipProcessor::setStateInformation (const void* data, int size)
{
    if (auto xml = getXmlFromBinary (data, size))
    {
        auto root = juce::ValueTree::fromXml (*xml);
        auto params = root.getChildWithName (apvts.state.getType());
        if (params.isValid()) apvts.replaceState (params);
        auto v = root.getChildWithName ("VIEW");
        if (v.isValid()) view.copyPropertiesFrom (v, nullptr);
    }
}

juce::AudioProcessorEditor* SmplClipProcessor::createEditor() { return new SmplClipEditor (*this); }
juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter() { return new SmplClipProcessor(); }
