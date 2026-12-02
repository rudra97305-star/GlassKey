#pragma once

#include <juce_core/juce_core.h>
#include <cstdint>
#include <vector>

namespace glasskey
{

struct AudioAppInfo
{
    uint32_t rootPid = 0;
    uint32_t activeSessionPid = 0;
    juce::String exeName;        // e.g. "chrome.exe"
    juce::String displayName;    // e.g. "Google Chrome"
    bool isBrowser = false;
    bool isAudioActive = false;
    float peakLevel = 0.0f;
};

struct OutputDeviceInfo
{
    juce::String id;
    juce::String name;
    bool isDefault = false;
};

class ProcessAudioEnumerator
{
public:
    static std::vector<AudioAppInfo> enumerateAudioApps();
    static std::vector<OutputDeviceInfo> enumerateOutputDevices();
    static bool isBrowserExecutable(const juce::String& exeNameLower);
    static bool isDawExecutable(const juce::String& exeNameLower);
    static juce::String friendlyNameForExecutable(const juce::String& exeNameLower);
    static uint32_t findRootPidForExecutable(const juce::String& exeNameLower);
};

} // namespace glasskey
