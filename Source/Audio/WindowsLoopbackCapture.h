#pragma once

#include "RingBuffer.h"
#include "ProcessAudioEnumerator.h"
#include <juce_core/juce_core.h>
#include <atomic>
#include <mutex>
#include <thread>
#include <vector>

namespace glasskey
{

enum class AudioSourceMode : int
{
    AutoBrowser = 0,
    SpecificProcess = 1,
    SystemLoopback = 2,
    PluginMixerInput = 3
};

struct CaptureStatus
{
    AudioSourceMode requestedMode = AudioSourceMode::AutoBrowser;
    bool isRunning = false;
    bool isProcessIsolated = false;
    bool usingFallbackSystemLoopback = false;
    bool hasLiveSignal = false;
    uint32_t activePid = 0;
    double sampleRateHz = 48000.0;
    uint64_t droppedSamples = 0;   // >0 means the DSP thread could not keep up
    juce::String activeSourceName;
    juce::String detailMessage;
};

class WindowsLoopbackCapture
{
public:
    explicit WindowsLoopbackCapture(MonoAudioRingBuffer& targetRingBuffer);
    ~WindowsLoopbackCapture();

    WindowsLoopbackCapture(const WindowsLoopbackCapture&) = delete;
    WindowsLoopbackCapture& operator=(const WindowsLoopbackCapture&) = delete;

    void start();
    void stop();

    void setSourceMode(AudioSourceMode mode);
    AudioSourceMode getSourceMode() const noexcept;

    void setTargetExecutable(const juce::String& exeName);
    juce::String getTargetExecutable() const;

    void setTargetOutputDeviceId(const juce::String& deviceId);
    juce::String getTargetOutputDeviceId() const;

    CaptureStatus getStatus() const;
    std::vector<AudioAppInfo> getCachedApps() const;
    std::vector<OutputDeviceInfo> getCachedDevices() const;

private:
    void captureThreadMain();
    void updateStatus(const CaptureStatus& next);

    MonoAudioRingBuffer& ringBuffer;
    std::atomic<bool> shouldStop { false };
    std::atomic<bool> configDirty { true };
    std::atomic<int> sourceMode { static_cast<int>(AudioSourceMode::AutoBrowser) };

    mutable std::mutex configMutex;
    juce::String targetExeName;
    juce::String targetDeviceId;

    mutable std::mutex statusMutex;
    CaptureStatus currentStatus;
    std::vector<AudioAppInfo> cachedApps;
    std::vector<OutputDeviceInfo> cachedDevices;

    std::thread workerThread;
};

} // namespace glasskey
