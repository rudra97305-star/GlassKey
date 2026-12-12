#include "WindowsLoopbackCapture.h"

#ifdef _WIN32

#include <windows.h>
#include <mmdeviceapi.h>
#include <audioclient.h>
#include <audioclientactivationparams.h>
#include <avrt.h>
#include <ksmedia.h>

#include <chrono>
#include <cmath>
#include <cstring>

namespace glasskey
{

namespace
{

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

class ProcessLoopbackCompletionHandler final : public IActivateAudioInterfaceCompletionHandler
{
public:
    // The handler owns its completion event. ActivateAudioInterfaceAsync may
    // invoke ActivateCompleted() on a COM thread after the caller has given up
    // waiting, so the caller must never close the handle itself - it is closed
    // here, when the last reference (ours or the async operation's) is dropped.
    ProcessLoopbackCompletionHandler()
        : eventHandle(CreateEventW(nullptr, FALSE, FALSE, nullptr))
    {
    }

    HANDLE getEvent() const noexcept { return eventHandle; }

    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void** ppvObject) override
    {
        if (ppvObject == nullptr)
            return E_POINTER;

        if (riid == __uuidof(IUnknown) ||
            riid == __uuidof(IActivateAudioInterfaceCompletionHandler) ||
            riid == __uuidof(IAgileObject))
        {
            *ppvObject = static_cast<IActivateAudioInterfaceCompletionHandler*>(this);
            AddRef();
            return S_OK;
        }

        *ppvObject = nullptr;
        return E_NOINTERFACE;
    }

    ULONG STDMETHODCALLTYPE AddRef() override
    {
        return static_cast<ULONG>(refCount.fetch_add(1, std::memory_order_relaxed) + 1);
    }

    ULONG STDMETHODCALLTYPE Release() override
    {
        const ULONG next = static_cast<ULONG>(refCount.fetch_sub(1, std::memory_order_acq_rel) - 1);
        if (next == 0)
            delete this;
        return next;
    }

    HRESULT STDMETHODCALLTYPE ActivateCompleted(IActivateAudioInterfaceAsyncOperation* operation) override
    {
        if (operation != nullptr)
        {
            HRESULT hrActivate = E_FAIL;
            ComPtr<IUnknown> unk;
            const HRESULT hr = operation->GetActivateResult(&hrActivate, unk.put());
            if (SUCCEEDED(hr) && SUCCEEDED(hrActivate) && unk)
            {
                activateHr = unk->QueryInterface(__uuidof(IAudioClient), activatedClient.putVoid());
            }
            else
            {
                activateHr = FAILED(hr) ? hr : hrActivate;
            }
        }

        if (eventHandle != nullptr)
            SetEvent(eventHandle);

        return S_OK;
    }

    HRESULT getActivateHr() const noexcept { return activateHr; }
    ComPtr<IAudioClient> takeClient() noexcept { return std::move(activatedClient); }

private:
    ~ProcessLoopbackCompletionHandler()
    {
        if (eventHandle != nullptr)
            CloseHandle(eventHandle);
    }

    std::atomic<long> refCount { 1 };
    HANDLE eventHandle = nullptr;
    HRESULT activateHr = E_FAIL;
    ComPtr<IAudioClient> activatedClient;
};

struct ActiveCaptureSession
{
    ComPtr<IAudioClient> audioClient;
    ComPtr<IAudioCaptureClient> captureClient;
    HANDLE sampleReadyEvent = nullptr;
    WAVEFORMATEX* mixFormat = nullptr;
    bool ownsCoTaskFormat = false;
    bool isProcessLoopback = false;
    bool isEventDriven = false;
    double sampleRate = 48000.0;
    uint16_t channels = 2;
    uint16_t bitsPerSample = 32;
    bool isFloat = true;
    bool formatSupported = true;   // false => convertSampleToMono() cannot read this format

    ~ActiveCaptureSession()
    {
        if (audioClient)
            audioClient->Stop();
        if (ownsCoTaskFormat && mixFormat != nullptr)
            CoTaskMemFree(mixFormat);
        if (sampleReadyEvent != nullptr)
            CloseHandle(sampleReadyEvent);
    }
};

void parseWaveFormat(const WAVEFORMATEX* fmt, ActiveCaptureSession& session)
{
    if (fmt == nullptr)
    {
        session.formatSupported = false;
        return;
    }

    session.sampleRate = static_cast<double>(fmt->nSamplesPerSec);
    session.channels = std::max<uint16_t>(1, fmt->nChannels);
    session.bitsPerSample = fmt->wBitsPerSample;
    session.formatSupported = true;

    if (fmt->wFormatTag == WAVE_FORMAT_IEEE_FLOAT)
    {
        session.isFloat = true;
    }
    else if (fmt->wFormatTag == WAVE_FORMAT_EXTENSIBLE &&
             fmt->cbSize >= (sizeof(WAVEFORMATEXTENSIBLE) - sizeof(WAVEFORMATEX)))
    {
        const auto* ext = reinterpret_cast<const WAVEFORMATEXTENSIBLE*>(fmt);
        if (ext->SubFormat == KSDATAFORMAT_SUBTYPE_IEEE_FLOAT)
        {
            session.isFloat = true;
        }
        else if (ext->SubFormat == KSDATAFORMAT_SUBTYPE_PCM)
        {
            session.isFloat = false;
        }
        else
        {
            // e.g. an encoded/bitstream endpoint (Dolby, DTS) that reports channel
            // counts and bit depths we cannot interpret as raw PCM.
            session.isFloat = false;
            session.formatSupported = false;
        }
    }
    else if (fmt->wFormatTag == WAVE_FORMAT_PCM)
    {
        session.isFloat = false;
    }
    else
    {
        // Any other compressed format: we would emit pure silence from it.
        session.isFloat = false;
        session.formatSupported = false;
    }

    if (session.isFloat ? (session.bitsPerSample != 32)
                        : (session.bitsPerSample != 16 && session.bitsPerSample != 24 && session.bitsPerSample != 32))
    {
        session.formatSupported = false;
    }
}

bool createProcessLoopbackSession(uint32_t targetPid, ActiveCaptureSession& out, HRESULT& outHr)
{
    outHr = E_FAIL;
    if (targetPid == 0)
        return false;

    auto* handler = new ProcessLoopbackCompletionHandler();
    ComPtr<ProcessLoopbackCompletionHandler> handlerRef;
    handlerRef.reset(handler);

    if (handler->getEvent() == nullptr)
        return false;

    AUDIOCLIENT_ACTIVATION_PARAMS params {};
    params.ActivationType = AUDIOCLIENT_ACTIVATION_TYPE_PROCESS_LOOPBACK;
    params.ProcessLoopbackParams.TargetProcessId = targetPid;
    params.ProcessLoopbackParams.ProcessLoopbackMode = PROCESS_LOOPBACK_MODE_INCLUDE_TARGET_PROCESS_TREE;

    PROPVARIANT activateParams {};
    PropVariantInit(&activateParams);
    activateParams.vt = VT_BLOB;
    activateParams.blob.cbSize = sizeof(params);
    activateParams.blob.pBlobData = reinterpret_cast<BYTE*>(&params);

    ComPtr<IActivateAudioInterfaceAsyncOperation> asyncOp;
    outHr = ActivateAudioInterfaceAsync(VIRTUAL_AUDIO_DEVICE_PROCESS_LOOPBACK,
                                        __uuidof(IAudioClient),
                                        &activateParams,
                                        handler,
                                        asyncOp.put());
    if (FAILED(outHr))
        return false;

    // If this times out the handler stays alive through the async operation's
    // reference; it will close its own event once that reference is released.
    const DWORD waitRes = WaitForSingleObject(handler->getEvent(), 2500);
    if (waitRes != WAIT_OBJECT_0)
    {
        outHr = HRESULT_FROM_WIN32(ERROR_TIMEOUT);
        return false;
    }

    outHr = handler->getActivateHr();
    if (FAILED(outHr))
        return false;

    out.audioClient = handler->takeClient();
    if (!out.audioClient)
        return false;

    // Try 48kHz stereo float first, then 44.1kHz fallback.
    const DWORD sampleRates[] = { 48000, 44100 };
    bool initialized = false;
    WAVEFORMATEX chosenWfx {};

    for (DWORD sr : sampleRates)
    {
        WAVEFORMATEX wfx {};
        wfx.wFormatTag = WAVE_FORMAT_IEEE_FLOAT;
        wfx.nChannels = 2;
        wfx.nSamplesPerSec = sr;
        wfx.wBitsPerSample = 32;
        wfx.nBlockAlign = (wfx.nChannels * wfx.wBitsPerSample) / 8;
        wfx.nAvgBytesPerSec = wfx.nSamplesPerSec * wfx.nBlockAlign;

        HANDLE sampleEvent = CreateEventW(nullptr, FALSE, FALSE, nullptr);
        if (sampleEvent == nullptr)
            continue;

        const DWORD flags = AUDCLNT_STREAMFLAGS_LOOPBACK |
                            AUDCLNT_STREAMFLAGS_EVENTCALLBACK |
                            AUDCLNT_STREAMFLAGS_AUTOCONVERTPCM |
                            AUDCLNT_STREAMFLAGS_SRC_DEFAULT_QUALITY;

        outHr = out.audioClient->Initialize(AUDCLNT_SHAREMODE_SHARED, flags, 200000, 0, &wfx, nullptr);
        if (SUCCEEDED(outHr))
        {
            outHr = out.audioClient->SetEventHandle(sampleEvent);
            if (SUCCEEDED(outHr))
            {
                out.sampleReadyEvent = sampleEvent;
                out.isEventDriven = true;
                chosenWfx = wfx;
                initialized = true;
                break;
            }
        }
        CloseHandle(sampleEvent);
    }

    if (!initialized)
        return false;

    outHr = out.audioClient->GetService(__uuidof(IAudioCaptureClient), out.captureClient.putVoid());
    if (FAILED(outHr) || !out.captureClient)
        return false;

    outHr = out.audioClient->Start();
    if (FAILED(outHr))
        return false;

    out.isProcessLoopback = true;
    parseWaveFormat(&chosenWfx, out);
    return true;
}

bool createDeviceLoopbackSession(const juce::String& deviceId,
                                 ActiveCaptureSession& out,
                                 juce::String& outDeviceName,
                                 HRESULT& outHr)
{
    outHr = E_FAIL;

    ComPtr<IMMDeviceEnumerator> enumerator;
    outHr = CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL,
                             __uuidof(IMMDeviceEnumerator), enumerator.putVoid());
    if (FAILED(outHr) || !enumerator)
        return false;

    ComPtr<IMMDevice> device;
    if (deviceId.isNotEmpty())
        outHr = enumerator->GetDevice(deviceId.toWideCharPointer(), device.put());

    if (!device)
        outHr = enumerator->GetDefaultAudioEndpoint(eRender, eConsole, device.put());

    if (FAILED(outHr) || !device)
        return false;

    // Read friendly name for display.
    {
        ComPtr<IPropertyStore> store;
        if (SUCCEEDED(device->OpenPropertyStore(STGM_READ, store.put())) && store)
        {
            const PROPERTYKEY friendlyKey {
                { 0xa45c254e, 0xdf1c, 0x4efd, { 0x80, 0x20, 0x67, 0xd1, 0x46, 0xa8, 0x50, 0xe0 } },
                14
            };
            PROPVARIANT var;
            PropVariantInit(&var);
            if (SUCCEEDED(store->GetValue(friendlyKey, &var)) && var.vt == VT_LPWSTR && var.pwszVal != nullptr)
                outDeviceName = juce::String(var.pwszVal);
            PropVariantClear(&var);
        }
    }

    outHr = device->Activate(__uuidof(IAudioClient), CLSCTX_ALL, nullptr, out.audioClient.putVoid());
    if (FAILED(outHr) || !out.audioClient)
        return false;

    outHr = out.audioClient->GetMixFormat(&out.mixFormat);
    if (FAILED(outHr) || out.mixFormat == nullptr)
        return false;
    out.ownsCoTaskFormat = true;

    // Reject formats we cannot downmix instead of starting a session that can
    // only ever produce digital silence (which looks like "Waiting for audio").
    parseWaveFormat(out.mixFormat, out);
    if (!out.formatSupported)
    {
        outHr = AUDCLNT_E_UNSUPPORTED_FORMAT;
        return false;
    }

    // Polling mode (10ms) for device loopback is universally compatible across hardware & virtual audio drivers.
    outHr = out.audioClient->Initialize(AUDCLNT_SHAREMODE_SHARED,
                                        AUDCLNT_STREAMFLAGS_LOOPBACK,
                                        300000,
                                        0,
                                        out.mixFormat,
                                        nullptr);
    if (FAILED(outHr))
        return false;

    outHr = out.audioClient->GetService(__uuidof(IAudioCaptureClient), out.captureClient.putVoid());
    if (FAILED(outHr) || !out.captureClient)
        return false;

    outHr = out.audioClient->Start();
    if (FAILED(outHr))
        return false;

    out.isProcessLoopback = false;
    out.isEventDriven = false;
    return true;
}

float convertSampleToMono(const BYTE* framePtr, const ActiveCaptureSession& s) noexcept
{
    const int chCount = static_cast<int>(s.channels);
    float sum = 0.0f;

    if (s.isFloat && s.bitsPerSample == 32)
    {
        const auto* f = reinterpret_cast<const float*>(framePtr);
        for (int c = 0; c < chCount; ++c)
            sum += f[c];
    }
    else if (!s.isFloat && s.bitsPerSample == 16)
    {
        const auto* p = reinterpret_cast<const int16_t*>(framePtr);
        constexpr float inv = 1.0f / 32768.0f;
        for (int c = 0; c < chCount; ++c)
            sum += static_cast<float>(p[c]) * inv;
    }
    else if (!s.isFloat && s.bitsPerSample == 24)
    {
        constexpr float inv = 1.0f / 8388608.0f;
        for (int c = 0; c < chCount; ++c)
        {
            const BYTE* b = framePtr + c * 3;
            int32_t v = (static_cast<int32_t>(b[0])) |
                        (static_cast<int32_t>(b[1]) << 8) |
                        (static_cast<int32_t>(static_cast<int8_t>(b[2])) << 16);
            sum += static_cast<float>(v) * inv;
        }
    }
    else if (!s.isFloat && s.bitsPerSample == 32)
    {
        const auto* p = reinterpret_cast<const int32_t*>(framePtr);
        constexpr float inv = 1.0f / 2147483648.0f;
        for (int c = 0; c < chCount; ++c)
            sum += static_cast<float>(p[c]) * inv;
    }

    return sum / static_cast<float>(chCount);
}

juce::String formatHresult(HRESULT hr)
{
    return "0x" + juce::String::toHexString(static_cast<int>(hr)).toUpperCase();
}

} // namespace

WindowsLoopbackCapture::WindowsLoopbackCapture(MonoAudioRingBuffer& targetRingBuffer)
    : ringBuffer(targetRingBuffer)
{
    CaptureStatus init;
    init.activeSourceName = "Initializing...";
    updateStatus(init);
}

WindowsLoopbackCapture::~WindowsLoopbackCapture()
{
    stop();
}

void WindowsLoopbackCapture::start()
{
    if (workerThread.joinable())
        return;

    shouldStop.store(false, std::memory_order_release);
    configDirty.store(true, std::memory_order_release);
    workerThread = std::thread(&WindowsLoopbackCapture::captureThreadMain, this);
}

void WindowsLoopbackCapture::stop()
{
    shouldStop.store(true, std::memory_order_release);
    if (workerThread.joinable())
        workerThread.join();
}

void WindowsLoopbackCapture::setSourceMode(AudioSourceMode mode)
{
    const int next = static_cast<int>(mode);
    if (sourceMode.exchange(next, std::memory_order_acq_rel) != next)
        configDirty.store(true, std::memory_order_release);
}

AudioSourceMode WindowsLoopbackCapture::getSourceMode() const noexcept
{
    return static_cast<AudioSourceMode>(sourceMode.load(std::memory_order_acquire));
}

void WindowsLoopbackCapture::setTargetExecutable(const juce::String& exeName)
{
    std::lock_guard<std::mutex> lock(configMutex);
    if (targetExeName != exeName)
    {
        targetExeName = exeName;
        configDirty.store(true, std::memory_order_release);
    }
}

juce::String WindowsLoopbackCapture::getTargetExecutable() const
{
    std::lock_guard<std::mutex> lock(configMutex);
    return targetExeName;
}

void WindowsLoopbackCapture::setTargetOutputDeviceId(const juce::String& deviceId)
{
    std::lock_guard<std::mutex> lock(configMutex);
    if (targetDeviceId != deviceId)
    {
        targetDeviceId = deviceId;
        configDirty.store(true, std::memory_order_release);
    }
}

juce::String WindowsLoopbackCapture::getTargetOutputDeviceId() const
{
    std::lock_guard<std::mutex> lock(configMutex);
    return targetDeviceId;
}

CaptureStatus WindowsLoopbackCapture::getStatus() const
{
    std::lock_guard<std::mutex> lock(statusMutex);
    return currentStatus;
}

std::vector<AudioAppInfo> WindowsLoopbackCapture::getCachedApps() const
{
    std::lock_guard<std::mutex> lock(statusMutex);
    return cachedApps;
}

std::vector<OutputDeviceInfo> WindowsLoopbackCapture::getCachedDevices() const
{
    std::lock_guard<std::mutex> lock(statusMutex);
    return cachedDevices;
}

void WindowsLoopbackCapture::updateStatus(const CaptureStatus& next)
{
    std::lock_guard<std::mutex> lock(statusMutex);
    currentStatus = next;
}

void WindowsLoopbackCapture::captureThreadMain()
{
    const HRESULT comHr = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    const bool comOwned = (comHr == S_OK || comHr == S_FALSE);

    DWORD taskIndex = 0;
    HANDLE mmcssHandle = AvSetMmThreadCharacteristicsW(L"Audio", &taskIndex);

    std::unique_ptr<ActiveCaptureSession> session;
    std::vector<float> monoScratch(8192, 0.0f);
    std::vector<float> silenceScratch(2048, 0.0f);

    uint32_t attachedPid = 0;
    uint32_t triedSessionFallbackPid = 0;
    juce::String attachedExe;
    juce::String attachedDeviceId;
    AudioSourceMode activeMode = getSourceMode();

    auto lastEnumTime = std::chrono::steady_clock::now() - std::chrono::seconds(5);
    auto lastSignalTime = std::chrono::steady_clock::now() - std::chrono::seconds(10);
    auto sessionStartTime = std::chrono::steady_clock::now();
    auto lastFramePushTime = std::chrono::steady_clock::now();
    auto lastReconnectAttempt = std::chrono::steady_clock::now() - std::chrono::seconds(5);

    std::vector<AudioAppInfo> apps;
    std::vector<OutputDeviceInfo> devices;

    while (!shouldStop.load(std::memory_order_acquire))
    {
        const auto now = std::chrono::steady_clock::now();
        const AudioSourceMode desiredMode = getSourceMode();

        juce::String desiredExe;
        juce::String desiredDeviceId;
        {
            std::lock_guard<std::mutex> lock(configMutex);
            desiredExe = targetExeName;
            desiredDeviceId = targetDeviceId;
        }

        // Enumerating every process and every audio session twice a second is
        // real work on the capture thread (which must also drain WASAPI on time).
        // While a session is actually producing audio there is nothing to switch
        // to, so back off to 2 s and only poll fast when we are looking for a
        // source or the config just changed.
        const bool sessionIsLive = (session != nullptr) &&
                                   ((now - lastSignalTime) < std::chrono::milliseconds(1000));
        const auto enumInterval = sessionIsLive ? std::chrono::milliseconds(2000)
                                                : std::chrono::milliseconds(500);
        const bool refreshEnum = configDirty.load(std::memory_order_acquire) ||
                                 (now - lastEnumTime) > enumInterval;

        if (refreshEnum)
        {
            apps = ProcessAudioEnumerator::enumerateAudioApps();
            devices = ProcessAudioEnumerator::enumerateOutputDevices();
            {
                std::lock_guard<std::mutex> lock(statusMutex);
                cachedApps = apps;
                cachedDevices = devices;
            }
            lastEnumTime = now;
        }

        if (desiredMode == AudioSourceMode::PluginMixerInput)
        {
            if (session)
            {
                session.reset();
                attachedPid = 0;
                attachedExe.clear();
            }
            configDirty.store(false, std::memory_order_release);

            CaptureStatus st;
            st.requestedMode = AudioSourceMode::PluginMixerInput;
            st.isRunning = true;
            st.sampleRateHz = ringBuffer.getSampleRate();
            st.activeSourceName = "FL Studio Mixer";
            st.detailMessage = "Analyzing DAW channel input";
            updateStatus(st);

            Sleep(40);
            continue;
        }

        // Resolve desired target PID when in AutoBrowser or SpecificProcess.
        uint32_t desiredPid = 0;
        uint32_t desiredSessionPid = 0;
        float desiredAppPeak = 0.0f;
        juce::String desiredFriendly;
        bool desiredIsBrowser = false;

        if (desiredMode == AudioSourceMode::AutoBrowser)
        {
            const AudioAppInfo* bestBrowser = nullptr;
            const AudioAppInfo* bestAnyAudio = nullptr;

            for (const auto& app : apps)
            {
                if (app.isBrowser)
                {
                    if (bestBrowser == nullptr)
                        bestBrowser = &app;
                    else if (!bestBrowser->isAudioActive && app.isAudioActive)
                        bestBrowser = &app;
                    else if (app.peakLevel > bestBrowser->peakLevel + 0.0005f)
                        bestBrowser = &app;
                }
                else if (bestAnyAudio == nullptr && app.peakLevel > 0.001f)
                {
                    bestAnyAudio = &app;
                }
            }

            if (bestBrowser != nullptr)
            {
                desiredPid = bestBrowser->rootPid;
                desiredSessionPid = bestBrowser->activeSessionPid;
                desiredAppPeak = bestBrowser->peakLevel;
                desiredFriendly = bestBrowser->displayName;
                desiredExe = bestBrowser->exeName;
                desiredIsBrowser = true;
            }
            else if (bestAnyAudio != nullptr)
            {
                desiredPid = bestAnyAudio->rootPid;
                desiredSessionPid = bestAnyAudio->activeSessionPid;
                desiredAppPeak = bestAnyAudio->peakLevel;
                desiredFriendly = bestAnyAudio->displayName;
                desiredExe = bestAnyAudio->exeName;
            }
        }
        else if (desiredMode == AudioSourceMode::SpecificProcess)
        {
            const juce::String targetLower = desiredExe.toLowerCase();
            for (const auto& app : apps)
            {
                if (app.exeName.toLowerCase() == targetLower)
                {
                    desiredPid = app.rootPid;
                    desiredSessionPid = app.activeSessionPid;
                    desiredAppPeak = app.peakLevel;
                    desiredFriendly = app.displayName;
                    desiredIsBrowser = app.isBrowser;
                    break;
                }
            }
        }

        // If root process-tree loopback missed an active detached audio service, switch to its exact audio session PID.
        uint32_t effectivePid = desiredPid;
        if (session && session->isProcessLoopback &&
            desiredAppPeak > 0.01f &&
            desiredSessionPid != 0 &&
            desiredSessionPid != desiredPid &&
            (now - sessionStartTime) > std::chrono::milliseconds(2500) &&
            (now - lastSignalTime) > std::chrono::milliseconds(2500) &&
            triedSessionFallbackPid != desiredSessionPid)
        {
            effectivePid = desiredSessionPid;
        }

        // Decide whether we need to rebuild the WASAPI capture session.
        // configDirty is deliberately NOT cleared here: the rebuild below is
        // throttled, and clearing it now would drop a config change that arrives
        // while we are waiting the throttle out.
        const bool configChanged = configDirty.load(std::memory_order_acquire);
        bool needRebuild = configChanged ||
                           (activeMode != desiredMode) ||
                           (!session);

        if (!needRebuild && desiredMode == AudioSourceMode::AutoBrowser)
        {
            if (effectivePid != 0 && effectivePid != attachedPid)
            {
                // Switch immediately if no current live signal, or if current PID vanished.
                const bool currentSignalStale = (now - lastSignalTime) > std::chrono::milliseconds(1500);
                bool currentStillExists = false;
                for (const auto& app : apps)
                {
                    if (app.rootPid == attachedPid || app.activeSessionPid == attachedPid)
                    {
                        currentStillExists = true;
                        break;
                    }
                }
                if (!currentStillExists || currentSignalStale)
                    needRebuild = true;
            }
        }
        else if (!needRebuild && desiredMode == AudioSourceMode::SpecificProcess)
        {
            if (effectivePid != attachedPid || desiredExe.compareIgnoreCase(attachedExe) != 0)
                needRebuild = true;
        }
        else if (!needRebuild && desiredMode == AudioSourceMode::SystemLoopback)
        {
            if (desiredDeviceId != attachedDeviceId)
                needRebuild = true;
        }

        if (needRebuild && (now - lastReconnectAttempt) > std::chrono::milliseconds(350))
        {
            lastReconnectAttempt = now;
            configDirty.store(false, std::memory_order_release);
            session.reset();
            activeMode = desiredMode;
            attachedPid = 0;
            attachedExe = desiredExe;
            attachedDeviceId = desiredDeviceId;

            CaptureStatus st;
            st.requestedMode = desiredMode;

            if (desiredMode == AudioSourceMode::AutoBrowser || desiredMode == AudioSourceMode::SpecificProcess)
            {
                if (effectivePid != 0)
                {
                    if (effectivePid == desiredSessionPid && desiredSessionPid != desiredPid)
                        triedSessionFallbackPid = desiredSessionPid;
                    else
                        triedSessionFallbackPid = 0;

                    auto nextSession = std::make_unique<ActiveCaptureSession>();
                    HRESULT procHr = E_FAIL;
                    if (createProcessLoopbackSession(effectivePid, *nextSession, procHr))
                    {
                        session = std::move(nextSession);
                        attachedPid = effectivePid;
                        sessionStartTime = std::chrono::steady_clock::now();
                        ringBuffer.setSampleRate(session->sampleRate);

                        st.isRunning = true;
                        st.isProcessIsolated = true;
                        st.activePid = effectivePid;
                        st.sampleRateHz = session->sampleRate;
                        st.activeSourceName = desiredFriendly.isNotEmpty() ? desiredFriendly : desiredExe;
                        st.detailMessage = desiredIsBrowser
                                               ? "Isolated browser audio (FL Studio excluded)"
                                               : "Isolated app audio";
                    }
                    else
                    {
                        // Graceful fallback to System Loopback if Process Loopback is unsupported by OS/policy.
                        juce::String devName;
                        HRESULT devHr = E_FAIL;
                        auto fbSession = std::make_unique<ActiveCaptureSession>();
                        if (createDeviceLoopbackSession(desiredDeviceId, *fbSession, devName, devHr))
                        {
                            session = std::move(fbSession);
                            ringBuffer.setSampleRate(session->sampleRate);
                            st.isRunning = true;
                            st.usingFallbackSystemLoopback = true;
                            st.sampleRateHz = session->sampleRate;
                            st.activeSourceName = "System Audio (Fallback)";
                            st.detailMessage = "Process loopback hr=" + formatHresult(procHr) + " -> System Loopback";
                        }
                        else
                        {
                            st.detailMessage = "Audio capture failed (" + formatHresult(procHr) + ")";
                            st.activeSourceName = "Capture Unavailable";
                        }
                    }
                }
                else
                {
                    st.activeSourceName = desiredMode == AudioSourceMode::AutoBrowser
                                              ? "Waiting for Browser"
                                              : (desiredExe.isNotEmpty() ? ProcessAudioEnumerator::friendlyNameForExecutable(desiredExe.toLowerCase())
                                                                         : "App Not Running");
                    st.detailMessage = "Play audio in Chrome, Edge, Firefox, or Brave";
                }
            }
            else if (desiredMode == AudioSourceMode::SystemLoopback)
            {
                auto devSession = std::make_unique<ActiveCaptureSession>();
                juce::String devName;
                HRESULT devHr = E_FAIL;
                if (createDeviceLoopbackSession(desiredDeviceId, *devSession, devName, devHr))
                {
                    session = std::move(devSession);
                    ringBuffer.setSampleRate(session->sampleRate);
                    st.isRunning = true;
                    st.sampleRateHz = session->sampleRate;
                    st.activeSourceName = devName.isNotEmpty() ? devName : "System Loopback";
                    st.detailMessage = "Capturing all Windows desktop audio";
                }
                else
                {
                    st.activeSourceName = "Device Unavailable";
                    st.detailMessage = "System loopback error " + formatHresult(devHr);
                }
            }

            updateStatus(st);
            lastFramePushTime = std::chrono::steady_clock::now();
        }

        if (!session)
        {
            Sleep(60);
            continue;
        }

        if (session->isEventDriven && session->sampleReadyEvent != nullptr)
            WaitForSingleObject(session->sampleReadyEvent, 25);
        else
            Sleep(10);

        bool gotFrames = false;
        float blockPeak = 0.0f;

        UINT32 packetFrames = 0;
        HRESULT pktHr = session->captureClient->GetNextPacketSize(&packetFrames);
        while (SUCCEEDED(pktHr) && packetFrames > 0)
        {
            BYTE* data = nullptr;
            UINT32 numFrames = 0;
            DWORD flags = 0;
            const HRESULT getHr = session->captureClient->GetBuffer(&data, &numFrames, &flags, nullptr, nullptr);
            if (FAILED(getHr))
            {
                pktHr = getHr;
                break;
            }

            if (numFrames > 0)
            {
                gotFrames = true;
                if (monoScratch.size() < numFrames)
                    monoScratch.resize(numFrames);

                if ((flags & AUDCLNT_BUFFERFLAGS_SILENT) != 0 || data == nullptr)
                {
                    std::fill_n(monoScratch.begin(), numFrames, 0.0f);
                }
                else
                {
                    const int frameBytes = (static_cast<int>(session->channels) * static_cast<int>(session->bitsPerSample)) / 8;
                    for (UINT32 i = 0; i < numFrames; ++i)
                    {
                        const float m = convertSampleToMono(data + static_cast<size_t>(i) * static_cast<size_t>(frameBytes), *session);
                        monoScratch[i] = m;
                        blockPeak = std::max(blockPeak, std::abs(m));
                    }
                }

                ringBuffer.push(monoScratch.data(), static_cast<int>(numFrames));
                lastFramePushTime = std::chrono::steady_clock::now();
            }

            session->captureClient->ReleaseBuffer(numFrames);
            pktHr = session->captureClient->GetNextPacketSize(&packetFrames);
        }

        if (pktHr == AUDCLNT_E_DEVICE_INVALIDATED || pktHr == AUDCLNT_E_SERVICE_NOT_RUNNING)
        {
            session.reset();
            configDirty.store(true, std::memory_order_release);
            continue;
        }

        const auto afterNow = std::chrono::steady_clock::now();
        if (blockPeak > 0.0005f)
            lastSignalTime = afterNow;

        // Keep sample timeline continuous when Windows loopback pauses packet emission during silence.
        if (!gotFrames)
        {
            const auto silentMs = std::chrono::duration_cast<std::chrono::milliseconds>(afterNow - lastFramePushTime).count();
            if (silentMs >= 20)
            {
                const int silentFrames = std::min(static_cast<int>(silenceScratch.size()),
                                                  static_cast<int>((session->sampleRate * static_cast<double>(silentMs)) / 1000.0));
                if (silentFrames > 0)
                    ringBuffer.push(silenceScratch.data(), silentFrames);
                lastFramePushTime = afterNow;
            }
        }

        {
            std::lock_guard<std::mutex> lock(statusMutex);
            currentStatus.hasLiveSignal = (afterNow - lastSignalTime) < std::chrono::milliseconds(600);
            currentStatus.droppedSamples = ringBuffer.getDroppedSamples();
        }
    }

    session.reset();

    if (mmcssHandle != nullptr)
        AvRevertMmThreadCharacteristics(mmcssHandle);

    if (comOwned)
        CoUninitialize();
}

} // namespace glasskey

#else

namespace glasskey
{
WindowsLoopbackCapture::WindowsLoopbackCapture(MonoAudioRingBuffer& targetRingBuffer) : ringBuffer(targetRingBuffer) {}
WindowsLoopbackCapture::~WindowsLoopbackCapture() {}
void WindowsLoopbackCapture::start() {}
void WindowsLoopbackCapture::stop() {}
void WindowsLoopbackCapture::setSourceMode(AudioSourceMode mode) { sourceMode.store(static_cast<int>(mode)); }
AudioSourceMode WindowsLoopbackCapture::getSourceMode() const noexcept { return static_cast<AudioSourceMode>(sourceMode.load()); }
void WindowsLoopbackCapture::setTargetExecutable(const juce::String& exe) { targetExeName = exe; }
juce::String WindowsLoopbackCapture::getTargetExecutable() const { return targetExeName; }
void WindowsLoopbackCapture::setTargetOutputDeviceId(const juce::String& id) { targetDeviceId = id; }
juce::String WindowsLoopbackCapture::getTargetOutputDeviceId() const { return targetDeviceId; }
CaptureStatus WindowsLoopbackCapture::getStatus() const { return {}; }
std::vector<AudioAppInfo> WindowsLoopbackCapture::getCachedApps() const { return {}; }
std::vector<OutputDeviceInfo> WindowsLoopbackCapture::getCachedDevices() const { return {}; }
void WindowsLoopbackCapture::captureThreadMain() {}
void WindowsLoopbackCapture::updateStatus(const CaptureStatus&) {}
} // namespace glasskey

#endif
