#include "ProcessAudioEnumerator.h"

#ifdef _WIN32

#include <windows.h>
#include <tlhelp32.h>
#include <mmdeviceapi.h>
#include <audiopolicy.h>
#include <endpointvolume.h>
#include <propsys.h>

#include <algorithm>
#include <unordered_map>
#include <unordered_set>

namespace glasskey
{

namespace
{

class ScopedComInit
{
public:
    ScopedComInit()
    {
        const HRESULT hr = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
        shouldUninit = (hr == S_OK || hr == S_FALSE);
    }

    ~ScopedComInit()
    {
        if (shouldUninit)
            CoUninitialize();
    }

    ScopedComInit(const ScopedComInit&) = delete;
    ScopedComInit& operator=(const ScopedComInit&) = delete;

private:
    bool shouldUninit = false;
};

template <typename T>
class ComPtr
{
public:
    ComPtr() = default;
    ~ComPtr() { reset(); }

    ComPtr(const ComPtr&) = delete;
    ComPtr& operator=(const ComPtr&) = delete;

    ComPtr(ComPtr&& other) noexcept : ptr(other.ptr) { other.ptr = nullptr; }
    ComPtr& operator=(ComPtr&& other) noexcept
    {
        if (this != &other)
        {
            reset();
            ptr = other.ptr;
            other.ptr = nullptr;
        }
        return *this;
    }

    T* get() const noexcept { return ptr; }
    T* operator->() const noexcept { return ptr; }
    explicit operator bool() const noexcept { return ptr != nullptr; }

    T** put() noexcept
    {
        reset();
        return &ptr;
    }

    void** putVoid() noexcept
    {
        reset();
        return reinterpret_cast<void**>(&ptr);
    }

    void reset(T* newPtr = nullptr) noexcept
    {
        if (ptr != nullptr)
            ptr->Release();
        ptr = newPtr;
    }

private:
    T* ptr = nullptr;
};

struct ProcNode
{
    uint32_t pid = 0;
    uint32_t parentPid = 0;
    juce::String exeName;
    juce::String exeLower;
};

bool isSystemUtilityExecutable(const juce::String& exeLower)
{
    if (exeLower == "audiodg.exe" || exeLower == "svchost.exe" || exeLower == "system" ||
        exeLower == "explorer.exe" || exeLower == "sihost.exe" || exeLower == "dwm.exe" ||
        exeLower == "shellexperiencehost.exe" || exeLower == "startmenuexperiencehost.exe" ||
        exeLower == "searchhost.exe" || exeLower == "runtimebroker.exe" ||
        exeLower.startsWith("rtkaud") || exeLower.startsWith("nahimic") ||
        exeLower.startsWith("dolby") || exeLower.startsWith("waves"))
    {
        return true;
    }
    return false;
}

std::unordered_map<uint32_t, ProcNode> buildProcessTable()
{
    std::unordered_map<uint32_t, ProcNode> table;
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snap == INVALID_HANDLE_VALUE)
        return table;

    PROCESSENTRY32W entry {};
    entry.dwSize = sizeof(entry);

    if (Process32FirstW(snap, &entry))
    {
        do
        {
            ProcNode node;
            node.pid = entry.th32ProcessID;
            node.parentPid = entry.th32ParentProcessID;
            node.exeName = juce::String(entry.szExeFile);
            node.exeLower = node.exeName.toLowerCase();
            table[node.pid] = std::move(node);
        } while (Process32NextW(snap, &entry));
    }

    CloseHandle(snap);
    return table;
}

uint32_t resolveSameExeRootPid(uint32_t pid, const std::unordered_map<uint32_t, ProcNode>& table)
{
    auto it = table.find(pid);
    if (it == table.end())
        return pid;

    const juce::String& targetExe = it->second.exeLower;
    uint32_t current = pid;
    std::unordered_set<uint32_t> visited;

    for (int hop = 0; hop < 16; ++hop)
    {
        visited.insert(current);
        auto curIt = table.find(current);
        if (curIt == table.end())
            break;

        const uint32_t parent = curIt->second.parentPid;
        if (parent == 0 || visited.count(parent) > 0)
            break;

        auto parentIt = table.find(parent);
        if (parentIt == table.end() || parentIt->second.exeLower != targetExe)
            break;

        current = parent;
    }

    return current;
}

juce::String readDeviceFriendlyName(IMMDevice* device)
{
    if (device == nullptr)
        return {};

    ComPtr<IPropertyStore> store;
    if (FAILED(device->OpenPropertyStore(STGM_READ, store.put())) || !store)
        return {};

    // PKEY_Device_FriendlyName = {a45c254e-df1c-4efd-8020-67d146a850e0}, pid 14
    const PROPERTYKEY friendlyKey {
        { 0xa45c254e, 0xdf1c, 0x4efd, { 0x80, 0x20, 0x67, 0xd1, 0x46, 0xa8, 0x50, 0xe0 } },
        14
    };

    PROPVARIANT varName;
    PropVariantInit(&varName);
    juce::String result;
    if (SUCCEEDED(store->GetValue(friendlyKey, &varName)) && varName.vt == VT_LPWSTR && varName.pwszVal != nullptr)
        result = juce::String(varName.pwszVal);

    PropVariantClear(&varName);
    return result;
}

} // namespace

bool ProcessAudioEnumerator::isBrowserExecutable(const juce::String& exeNameLower)
{
    static const char* const kBrowsers[] = {
        "chrome.exe",
        "msedge.exe",
        "firefox.exe",
        "brave.exe",
        "opera.exe",
        "opera_gx.exe",
        "vivaldi.exe",
        "arc.exe",
        "zen.exe",
        "waterfox.exe",
        "floorp.exe",
        "librewolf.exe",
        "thorium.exe",
        "browser.exe",
        "chromium.exe",
        "whale.exe",
        "dragon.exe",
        "iridium.exe"
    };

    for (const char* name : kBrowsers)
    {
        if (exeNameLower == name)
            return true;
    }
    return false;
}

bool ProcessAudioEnumerator::isDawExecutable(const juce::String& exeNameLower)
{
    if (exeNameLower == "fl64.exe" || exeNameLower == "fl.exe" || exeNameLower == "fl32.exe" ||
        exeNameLower == "fl64 (scaled).exe" || exeNameLower == "reaper.exe" ||
        exeNameLower == "studio one.exe" || exeNameLower == "bitwig studio.exe" ||
        exeNameLower.startsWith("ableton live") || exeNameLower.startsWith("cubase"))
    {
        return true;
    }
    return false;
}

juce::String ProcessAudioEnumerator::friendlyNameForExecutable(const juce::String& exeNameLower)
{
    if (exeNameLower == "chrome.exe")     return "Google Chrome";
    if (exeNameLower == "msedge.exe")     return "Microsoft Edge";
    if (exeNameLower == "firefox.exe")    return "Mozilla Firefox";
    if (exeNameLower == "brave.exe")      return "Brave";
    if (exeNameLower == "opera.exe")      return "Opera";
    if (exeNameLower == "opera_gx.exe")   return "Opera GX";
    if (exeNameLower == "vivaldi.exe")    return "Vivaldi";
    if (exeNameLower == "arc.exe")        return "Arc";
    if (exeNameLower == "zen.exe")        return "Zen Browser";
    if (exeNameLower == "waterfox.exe")   return "Waterfox";
    if (exeNameLower == "floorp.exe")     return "Floorp";
    if (exeNameLower == "librewolf.exe")  return "LibreWolf";
    if (exeNameLower == "thorium.exe")    return "Thorium";
    if (exeNameLower == "browser.exe")    return "Yandex Browser";
    if (exeNameLower == "chromium.exe")   return "Chromium";
    if (exeNameLower == "spotify.exe")    return "Spotify";
    if (exeNameLower == "vlc.exe")        return "VLC";
    if (exeNameLower == "tidal.exe")      return "TIDAL";
    if (exeNameLower == "discord.exe")    return "Discord";
    if (exeNameLower == "applemusic.exe") return "Apple Music";

    juce::String stem = exeNameLower.upToLastOccurrenceOf(".exe", false, true);
    if (stem.isEmpty())
        stem = exeNameLower;
    return stem.substring(0, 1).toUpperCase() + stem.substring(1);
}

uint32_t ProcessAudioEnumerator::findRootPidForExecutable(const juce::String& exeNameLower)
{
    const auto table = buildProcessTable();
    std::vector<uint32_t> roots;
    for (const auto& [pid, node] : table)
    {
        if (node.exeLower == exeNameLower)
            roots.push_back(resolveSameExeRootPid(pid, table));
    }
    if (roots.empty())
        return 0;
    std::sort(roots.begin(), roots.end());
    return roots.front();
}

std::vector<AudioAppInfo> ProcessAudioEnumerator::enumerateAudioApps()
{
    ScopedComInit comInit;
    const auto procTable = buildProcessTable();

    std::unordered_map<uint64_t, AudioAppInfo> byRootKey;
    auto makeKey = [](uint32_t rootPid, const juce::String& exeLower) -> uint64_t
    {
        return (static_cast<uint64_t>(rootPid) << 32) ^ static_cast<uint64_t>(exeLower.hashCode());
    };

    // 1. Inspect active audio sessions across all active render endpoints.
    ComPtr<IMMDeviceEnumerator> enumerator;
    if (SUCCEEDED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL,
                                   __uuidof(IMMDeviceEnumerator), enumerator.putVoid())) && enumerator)
    {
        ComPtr<IMMDeviceCollection> collection;
        if (SUCCEEDED(enumerator->EnumAudioEndpoints(eRender, DEVICE_STATE_ACTIVE, collection.put())) && collection)
        {
            UINT deviceCount = 0;
            collection->GetCount(&deviceCount);

            for (UINT d = 0; d < deviceCount; ++d)
            {
                ComPtr<IMMDevice> device;
                if (FAILED(collection->Item(d, device.put())) || !device)
                    continue;

                ComPtr<IAudioSessionManager2> sessionMgr;
                if (FAILED(device->Activate(__uuidof(IAudioSessionManager2), CLSCTX_ALL, nullptr, sessionMgr.putVoid())) || !sessionMgr)
                    continue;

                ComPtr<IAudioSessionEnumerator> sessionEnum;
                if (FAILED(sessionMgr->GetSessionEnumerator(sessionEnum.put())) || !sessionEnum)
                    continue;

                int sessionCount = 0;
                sessionEnum->GetCount(&sessionCount);

                for (int s = 0; s < sessionCount; ++s)
                {
                    ComPtr<IAudioSessionControl> ctrl;
                    if (FAILED(sessionEnum->GetSession(s, ctrl.put())) || !ctrl)
                        continue;

                    ComPtr<IAudioSessionControl2> ctrl2;
                    if (FAILED(ctrl->QueryInterface(__uuidof(IAudioSessionControl2), ctrl2.putVoid())) || !ctrl2)
                        continue;

                    if (ctrl2->IsSystemSoundsSession() == S_OK)
                        continue;

                    DWORD sessionPid = 0;
                    if (FAILED(ctrl2->GetProcessId(&sessionPid)) || sessionPid == 0)
                        continue;

                    auto procIt = procTable.find(sessionPid);
                    if (procIt == procTable.end())
                        continue;

                    const juce::String& exeLower = procIt->second.exeLower;
                    if (isDawExecutable(exeLower) || isSystemUtilityExecutable(exeLower))
                        continue;

                    AudioSessionState state = AudioSessionStateInactive;
                    ctrl->GetState(&state);

                    float peak = 0.0f;
                    ComPtr<IAudioMeterInformation> meter;
                    if (SUCCEEDED(ctrl->QueryInterface(__uuidof(IAudioMeterInformation), meter.putVoid())) && meter)
                        meter->GetPeakValue(&peak);

                    const uint32_t rootPid = resolveSameExeRootPid(sessionPid, procTable);
                    const uint64_t key = makeKey(rootPid, exeLower);

                    auto& entry = byRootKey[key];
                    entry.rootPid = rootPid;
                    entry.exeName = procIt->second.exeName;
                    entry.displayName = friendlyNameForExecutable(exeLower);
                    entry.isBrowser = isBrowserExecutable(exeLower);

                    const bool activeNow = (state == AudioSessionStateActive) || (peak > 0.0002f);
                    if (activeNow)
                        entry.isAudioActive = true;

                    if (peak >= entry.peakLevel)
                    {
                        entry.peakLevel = peak;
                        entry.activeSessionPid = sessionPid;
                    }
                    else if (entry.activeSessionPid == 0)
                    {
                        entry.activeSessionPid = sessionPid;
                    }
                }
            }
        }
    }

    // 2. Also include running browsers even if they haven't opened an audio session yet.
    for (const auto& [pid, node] : procTable)
    {
        if (!isBrowserExecutable(node.exeLower))
            continue;

        const uint32_t rootPid = resolveSameExeRootPid(pid, procTable);
        const uint64_t key = makeKey(rootPid, node.exeLower);
        if (byRootKey.find(key) == byRootKey.end())
        {
            AudioAppInfo info;
            info.rootPid = rootPid;
            info.activeSessionPid = rootPid;
            info.exeName = node.exeName;
            info.displayName = friendlyNameForExecutable(node.exeLower);
            info.isBrowser = true;
            info.isAudioActive = false;
            info.peakLevel = 0.0f;
            byRootKey[key] = std::move(info);
        }
    }

    std::vector<AudioAppInfo> result;
    result.reserve(byRootKey.size());
    for (auto& [_, info] : byRootKey)
        result.push_back(std::move(info));

    std::sort(result.begin(), result.end(), [](const AudioAppInfo& a, const AudioAppInfo& b)
    {
        const bool aSound = a.peakLevel > 0.0003f;
        const bool bSound = b.peakLevel > 0.0003f;
        if (aSound != bSound)
            return aSound > bSound;
        if (a.isBrowser != b.isBrowser)
            return a.isBrowser > b.isBrowser;
        if (a.isAudioActive != b.isAudioActive)
            return a.isAudioActive > b.isAudioActive;
        if (std::abs(a.peakLevel - b.peakLevel) > 0.001f)
            return a.peakLevel > b.peakLevel;
        return a.displayName.compareIgnoreCase(b.displayName) < 0;
    });

    return result;
}

std::vector<OutputDeviceInfo> ProcessAudioEnumerator::enumerateOutputDevices()
{
    ScopedComInit comInit;
    std::vector<OutputDeviceInfo> devices;

    ComPtr<IMMDeviceEnumerator> enumerator;
    if (FAILED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL,
                                __uuidof(IMMDeviceEnumerator), enumerator.putVoid())) || !enumerator)
    {
        return devices;
    }

    juce::String defaultId;
    {
        ComPtr<IMMDevice> defDev;
        if (SUCCEEDED(enumerator->GetDefaultAudioEndpoint(eRender, eConsole, defDev.put())) && defDev)
        {
            LPWSTR rawId = nullptr;
            if (SUCCEEDED(defDev->GetId(&rawId)) && rawId != nullptr)
            {
                defaultId = juce::String(rawId);
                CoTaskMemFree(rawId);
            }
        }
    }

    ComPtr<IMMDeviceCollection> collection;
    if (SUCCEEDED(enumerator->EnumAudioEndpoints(eRender, DEVICE_STATE_ACTIVE, collection.put())) && collection)
    {
        UINT count = 0;
        collection->GetCount(&count);
        for (UINT i = 0; i < count; ++i)
        {
            ComPtr<IMMDevice> dev;
            if (FAILED(collection->Item(i, dev.put())) || !dev)
                continue;

            LPWSTR rawId = nullptr;
            if (FAILED(dev->GetId(&rawId)) || rawId == nullptr)
                continue;

            OutputDeviceInfo info;
            info.id = juce::String(rawId);
            CoTaskMemFree(rawId);
            info.name = readDeviceFriendlyName(dev.get());
            if (info.name.isEmpty())
                info.name = "Audio Output " + juce::String(i + 1);
            info.isDefault = (info.id == defaultId);
            devices.push_back(std::move(info));
        }
    }

    std::sort(devices.begin(), devices.end(), [](const OutputDeviceInfo& a, const OutputDeviceInfo& b)
    {
        if (a.isDefault != b.isDefault)
            return a.isDefault > b.isDefault;
        return a.name.compareIgnoreCase(b.name) < 0;
    });

    return devices;
}

} // namespace glasskey

#else

namespace glasskey
{
bool ProcessAudioEnumerator::isBrowserExecutable(const juce::String&) { return false; }
bool ProcessAudioEnumerator::isDawExecutable(const juce::String&) { return false; }
juce::String ProcessAudioEnumerator::friendlyNameForExecutable(const juce::String& name) { return name; }
uint32_t ProcessAudioEnumerator::findRootPidForExecutable(const juce::String&) { return 0; }
std::vector<AudioAppInfo> ProcessAudioEnumerator::enumerateAudioApps() { return {}; }
std::vector<OutputDeviceInfo> ProcessAudioEnumerator::enumerateOutputDevices() { return {}; }
} // namespace glasskey

#endif
