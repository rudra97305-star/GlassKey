#pragma once

#include "Audio/RingBuffer.h"
#include "Audio/WindowsLoopbackCapture.h"
#include "DSP/AudioAnalyzer.h"
#include <juce_audio_processors/juce_audio_processors.h>
#include <atomic>
#include <vector>

namespace glasskey
{

class GlassKeyAudioProcessor final : public juce::AudioProcessor
{
public:
    GlassKeyAudioProcessor();
    ~GlassKeyAudioProcessor() override;

    void prepareToPlay(double sampleRate, int samplesPerBlock) override;
    void releaseResources() override;
    bool isBusesLayoutSupported(const BusesLayout& layouts) const override;
    void processBlock(juce::AudioBuffer<float>&, juce::MidiBuffer&) override;

    juce::AudioProcessorEditor* createEditor() override;
    bool hasEditor() const override { return true; }

    const juce::String getName() const override { return "GlassKey"; }
    bool acceptsMidi() const override { return false; }
    bool producesMidi() const override { return false; }
    bool isMidiEffect() const override { return false; }
    double getTailLengthSeconds() const override { return 0.0; }

    int getNumPrograms() override { return 1; }
    int getCurrentProgram() override { return 0; }
    void setCurrentProgram(int) override {}
    const juce::String getProgramName(int) override { return {}; }
    void changeProgramName(int, const juce::String&) override {}

    void getStateInformation(juce::MemoryBlock& destData) override;
    void setStateInformation(const void* data, int sizeInBytes) override;

    // Accessors for Editor
    AudioAnalyzer& getAnalyzer() noexcept { return analyzer; }
    WindowsLoopbackCapture& getCapture() noexcept { return loopbackCapture; }

    void setSourceMode(AudioSourceMode mode, const juce::String& exeOrDeviceId = {});
    AudioSourceMode getSourceMode() const noexcept { return loopbackCapture.getSourceMode(); }

    void setCompactMode(bool compact) noexcept { compactMode.store(compact, std::memory_order_release); }
    bool isCompactMode() const noexcept { return compactMode.load(std::memory_order_acquire); }

    double getHostBpm() const noexcept { return hostBpm.load(std::memory_order_acquire); }

private:
    MonoAudioRingBuffer ringBuffer { 1 << 18 };
    WindowsLoopbackCapture loopbackCapture { ringBuffer };
    AudioAnalyzer analyzer { ringBuffer };

    std::vector<float> mixerMonoScratch;
    std::atomic<double> hostBpm { 0.0 };
    std::atomic<bool> compactMode { false };

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(GlassKeyAudioProcessor)
};

} // namespace glasskey
