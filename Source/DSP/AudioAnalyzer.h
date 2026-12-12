#pragma once

#include "Audio/RingBuffer.h"
#include "KeyDetector.h"
#include "BpmDetector.h"
#include "MusicalTheory.h"
#include <juce_core/juce_core.h>
#include <array>
#include <atomic>
#include <deque>
#include <mutex>
#include <vector>

namespace glasskey
{

enum class AnalysisMode : int
{
    WindowedConclusion = 0, // Default: Click Detect -> analyzes 10-15s -> locks final conclusion
    Continuous = 1          // Optional: continuously updates live
};

enum class DetectionPhase : int
{
    Ready = 0,
    WaitingForAudio = 1,
    Detecting = 2,
    Concluded = 3
};

struct DetectionHistoryEntry
{
    juce::String timestamp;
    juce::String sourceName;
    juce::String keyName;
    juce::String camelot;
    float bpm = 0.0f;
    float keyConfidence = 0.0f;
    float bpmConfidence = 0.0f;
    int pitchClass = 0;
    bool isMinor = false;
};

struct AnalysisSnapshot
{
    // Workflow phase & progress
    AnalysisMode analysisMode = AnalysisMode::WindowedConclusion;
    DetectionPhase phase = DetectionPhase::Ready;
    float detectDurationSec = 12.0f;
    float detectElapsedSec = 0.0f;
    float detectProgress = 0.0f; // 0..1

    // Key data
    bool keyValid = false;
    int pitchClass = 0;
    bool isMinor = false;
    juce::String keyName { "--" };
    juce::String keyShortName { "--" };
    juce::String camelot { "--" };
    juce::String relativeKeyName { "--" };
    juce::String relativeCamelot { "--" };
    juce::String runnerUpKeyName;
    float keyConfidence = 0.0f;
    float tuningHz = 440.0f;
    float centsOffset = 0.0f;

    // BPM data
    bool bpmValid = false;
    float rawBpm = 0.0f;
    float displayBpm = 0.0f;
    float bpmMultiplier = 1.0f;
    float bpmConfidence = 0.0f;
    float alternateBpm = 0.0f;
    float beatPhase = 0.0f;
    bool beatFlash = false;
    bool usingTapTempo = false;

    // Live harmonic & meter data
    std::array<float, 12> chroma {};
    std::array<float, 12> instantChroma {};
    uint16_t scaleNotesMask = 0;
    uint16_t activeNotesMask = 0;
    int bassPitchClass = -1;
    juce::String chordName;
    float rmsLevel = 0.0f;
    float peakLevel = 0.0f;

    // Lifecycle & state
    bool isAnalyzing = false;
    bool isHeldAfterSilence = false;
    bool isLocked = false;
    float activeSeconds = 0.0f;
    uint32_t trackGenerationId = 1;
};

class AudioAnalyzer final : private juce::Thread
{
public:
    explicit AudioAnalyzer(MonoAudioRingBuffer& inputRingBuffer);
    ~AudioAnalyzer() override;

    void startAnalyzer();
    void stopAnalyzer();

    // Direct synchronous processing helper for deterministic offline unit tests.
    void prepareOffline(double sampleRate);
    void processOfflineBlock(const float* samples, int numSamples);

    void setAnalysisMode(AnalysisMode mode);
    AnalysisMode getAnalysisMode() const noexcept;

    void setDetectDurationSeconds(float seconds); // clamped 10..15s
    float getDetectDurationSeconds() const noexcept;

    void startDetection();
    void cancelDetection();
    void concludeDetectionEarly();

    void setCurrentSourceLabel(const juce::String& label);
    void setLocked(bool shouldLock);
    bool isLocked() const noexcept;

    void resetAnalysis();
    void setBpmMultiplier(float mult);
    float getBpmMultiplier() const noexcept;

    void setEnharmonicMode(EnharmonicMode mode);
    EnharmonicMode getEnharmonicMode() const noexcept;

    void recordTapTempo();
    void clearTapTempo();

    void pinCurrentToHistory();
    void clearHistory();

    AnalysisSnapshot getSnapshot() const;
    std::vector<DetectionHistoryEntry> getHistory() const;

private:
    struct BpmVote
    {
        float bpm = 0.0f;
        float weight = 0.0f;
        float alternate = 0.0f;
    };

    struct KeyVote
    {
        int pitchClass = 0;
        bool isMinor = false;
        float weight = 0.0f;
        float confidence = 0.0f;
    };

    void run() override;
    void handleSampleRateChange(double incomingRate);
    void processSamplesInternal(const float* samples, int numSamples);
    void processDecimatedSamples(const float* samples, int numSamples);
    void finalizeWindowedConclusion();
    void publishSnapshot(float rms, float peak, const KeyAnalysisOutput& keyOut, const BpmAnalysisOutput& bpmOut);
    void maybePushHistoryEntry(const AnalysisSnapshot& snap);

    // ---- Reset plumbing ----------------------------------------------------
    // KeyDetector/BpmDetector own std::deque/std::array state that the analysis
    // thread indexes concurrently. All of it is therefore only ever touched on
    // the analysis thread (or, for the offline test path, on a thread where the
    // analyzer thread is not running). The message thread just raises a flag.
    void resetDspState();                                        // analysis thread only
    void resetToIdleState();                                     // analysis thread only
    void publishResetSnapshot(DetectionPhase phase, bool preserveLock); // analysis thread only
    void beginDetectionReset();                                  // analysis thread only
    void drainRingBuffer();                                      // analysis thread only

    MonoAudioRingBuffer& ringBuffer;
    KeyDetector keyDetector;
    BpmDetector bpmDetector;

    double sourceSampleRate = 48000.0;
    double dspSampleRate = 48000.0;
    int decimationFactor = 1;
    int decimationCounter = 0;
    double decimationAccum = 0.0;
    uint32_t observedRingGen = 0;

    std::vector<float> slidingWindow;
    int samplesSinceBpmHop = 0;
    int samplesSinceKeyHop = 0;

    float loudnessReference = 0.0f; // slow peak-follower used by the activity gate
    double silentSeconds = 0.0;
    double activeSeconds = 0.0;
    bool wasInExtendedSilence = false;
    bool hasValidHold = false;
    bool pushedCurrentTrackToHistory = false;
    uint32_t trackGenId = 1;

    std::atomic<int> analysisMode { static_cast<int>(AnalysisMode::WindowedConclusion) };
    std::atomic<float> detectDurationSec { 12.0f };
    std::atomic<int> currentPhase { static_cast<int>(DetectionPhase::Ready) };
    std::atomic<bool> pendingStartDetect { false };
    std::atomic<bool> pendingCancelDetect { false };
    std::atomic<bool> pendingEarlyConclude { false };

    std::vector<BpmVote> sessionBpmVotes;
    std::array<double, 24> sessionKeyVotes {};
    float sessionMaxKeyScore = 0.0f;

    std::atomic<bool> lockedFlag { false };
    std::atomic<bool> pendingReset { false };
    std::atomic<float> bpmMultiplier { 1.0f };
    std::atomic<int> enharmonicMode { static_cast<int>(EnharmonicMode::Auto) };

    mutable std::mutex tapMutex;
    std::deque<double> tapTimestampsMs;
    float tapBpmValue = 0.0f;
    bool tapBpmActive = false;

    mutable std::mutex sourceMutex;
    juce::String currentSourceLabel { "Browser" };

    mutable std::mutex stateMutex;
    AnalysisSnapshot snapshot;
    std::deque<DetectionHistoryEntry> historyEntries;
};

} // namespace glasskey
