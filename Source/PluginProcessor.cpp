#include "PluginProcessor.h"
#include "PluginEditor.h"
#include <algorithm>

namespace glasskey
{

GlassKeyAudioProcessor::GlassKeyAudioProcessor()
    : AudioProcessor(BusesProperties()
                         .withInput("Input", juce::AudioChannelSet::stereo(), true)
                         .withOutput("Output", juce::AudioChannelSet::stereo(), true))
{
    mixerMonoScratch.resize(4096, 0.0f);
    loopbackCapture.setSourceMode(AudioSourceMode::AutoBrowser);
    loopbackCapture.start();
    analyzer.startAnalyzer();
}

GlassKeyAudioProcessor::~GlassKeyAudioProcessor()
{
    analyzer.stopAnalyzer();
    loopbackCapture.stop();
}

void GlassKeyAudioProcessor::prepareToPlay(double sampleRate, int samplesPerBlock)
{
    const int needed = std::max(1024, samplesPerBlock);
    if (static_cast<int>(mixerMonoScratch.size()) < needed)
        mixerMonoScratch.resize(static_cast<size_t>(needed), 0.0f);

    if (loopbackCapture.getSourceMode() == AudioSourceMode::PluginMixerInput)
        ringBuffer.setSampleRate(sampleRate);
}

void GlassKeyAudioProcessor::releaseResources()
{
}

bool GlassKeyAudioProcessor::isBusesLayoutSupported(const BusesLayout& layouts) const
{
    const auto mainIn = layouts.getMainInputChannelSet();
    const auto mainOut = layouts.getMainOutputChannelSet();

    if (mainOut != juce::AudioChannelSet::mono() && mainOut != juce::AudioChannelSet::stereo())
        return false;

    return mainIn == mainOut;
}

void GlassKeyAudioProcessor::processBlock(juce::AudioBuffer<float>& buffer, juce::MidiBuffer&)
{
    juce::ScopedNoDenormals noDenormals;

    if (auto* hostPlayHead = getPlayHead())
    {
        if (const auto pos = hostPlayHead->getPosition())
        {
            if (const auto bpmOpt = pos->getBpm())
                hostBpm.store(*bpmOpt, std::memory_order_release);
        }
    }

    if (loopbackCapture.getSourceMode() == AudioSourceMode::PluginMixerInput)
    {
        const int numSamples = buffer.getNumSamples();
        const int numChannels = buffer.getNumChannels();
        const int scratchSize = static_cast<int>(mixerMonoScratch.size());

        if (numSamples > 0 && numChannels > 0 && scratchSize > 0)
        {
            ringBuffer.setSampleRate(getSampleRate());
            const float invCh = 1.0f / static_cast<float>(numChannels);

            // Mix down in scratch-sized chunks instead of requiring the whole block
            // to fit. A host that hands us a larger block than prepareToPlay()
            // announced used to have the entire block dropped (no analysis at all),
            // and resizing here would allocate on the audio thread.
            for (int offset = 0; offset < numSamples; offset += scratchSize)
            {
                const int chunk = std::min(scratchSize, numSamples - offset);
                std::fill_n(mixerMonoScratch.begin(), chunk, 0.0f);

                for (int ch = 0; ch < numChannels; ++ch)
                {
                    const float* chPtr = buffer.getReadPointer(ch) + offset;
                    for (int i = 0; i < chunk; ++i)
                        mixerMonoScratch[static_cast<size_t>(i)] += chPtr[i] * invCh;
                }

                ringBuffer.push(mixerMonoScratch.data(), chunk);
            }
        }
    }
    // Pass audio through completely unmodified.
}

void GlassKeyAudioProcessor::setSourceMode(AudioSourceMode mode, const juce::String& exeOrDeviceId)
{
    if (mode == AudioSourceMode::SpecificProcess)
        loopbackCapture.setTargetExecutable(exeOrDeviceId);
    else if (mode == AudioSourceMode::SystemLoopback)
        loopbackCapture.setTargetOutputDeviceId(exeOrDeviceId);

    loopbackCapture.setSourceMode(mode);
    ringBuffer.reset();

    if (mode == AudioSourceMode::PluginMixerInput && getSampleRate() > 8000.0)
        ringBuffer.setSampleRate(getSampleRate());
}

void GlassKeyAudioProcessor::getStateInformation(juce::MemoryBlock& destData)
{
    juce::XmlElement xml("GlassKeyState");
    xml.setAttribute("sourceMode", static_cast<int>(loopbackCapture.getSourceMode()));
    xml.setAttribute("targetExe", loopbackCapture.getTargetExecutable());
    xml.setAttribute("targetDeviceId", loopbackCapture.getTargetOutputDeviceId());
    xml.setAttribute("enharmonicMode", static_cast<int>(analyzer.getEnharmonicMode()));
    xml.setAttribute("bpmMultiplier", static_cast<double>(analyzer.getBpmMultiplier()));
    xml.setAttribute("compactMode", isCompactMode());
    xml.setAttribute("analysisMode", static_cast<int>(analyzer.getAnalysisMode()));
    xml.setAttribute("detectDurationSec", static_cast<double>(analyzer.getDetectDurationSeconds()));
    copyXmlToBinary(xml, destData);
}

void GlassKeyAudioProcessor::setStateInformation(const void* data, int sizeInBytes)
{
    if (auto xml = getXmlFromBinary(data, sizeInBytes))
    {
        if (xml->hasTagName("GlassKeyState"))
        {
            const int modeInt = xml->getIntAttribute("sourceMode", static_cast<int>(AudioSourceMode::AutoBrowser));
            const auto mode = static_cast<AudioSourceMode>(std::clamp(modeInt, 0, 3));
            const juce::String exe = xml->getStringAttribute("targetExe");
            const juce::String dev = xml->getStringAttribute("targetDeviceId");

            if (mode == AudioSourceMode::SpecificProcess)
                setSourceMode(mode, exe);
            else if (mode == AudioSourceMode::SystemLoopback)
                setSourceMode(mode, dev);
            else
                setSourceMode(mode);

            const int enh = xml->getIntAttribute("enharmonicMode", 0);
            analyzer.setEnharmonicMode(static_cast<EnharmonicMode>(std::clamp(enh, 0, 2)));
            analyzer.setBpmMultiplier(static_cast<float>(xml->getDoubleAttribute("bpmMultiplier", 1.0)));
            const int aMode = xml->getIntAttribute("analysisMode", static_cast<int>(AnalysisMode::WindowedConclusion));
            analyzer.setAnalysisMode(static_cast<AnalysisMode>(std::clamp(aMode, 0, 1)));
            analyzer.setDetectDurationSeconds(static_cast<float>(xml->getDoubleAttribute("detectDurationSec", 12.0)));
            setCompactMode(xml->getBoolAttribute("compactMode", false));
        }
    }
}

juce::AudioProcessorEditor* GlassKeyAudioProcessor::createEditor()
{
    return new GlassKeyAudioProcessorEditor(*this);
}

} // namespace glasskey

juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new glasskey::GlassKeyAudioProcessor();
}
