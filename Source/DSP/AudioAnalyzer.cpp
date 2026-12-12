#include "AudioAnalyzer.h"
#include <algorithm>
#include <cmath>

namespace glasskey
{

AudioAnalyzer::AudioAnalyzer(MonoAudioRingBuffer& inputRingBuffer)
    : juce::Thread("GlassKey DSP Thread"),
      ringBuffer(inputRingBuffer)
{
    slidingWindow.resize(KeyDetector::kFftSize, 0.0f);
    handleSampleRateChange(48000.0);
}

AudioAnalyzer::~AudioAnalyzer()
{
    stopAnalyzer();
}

void AudioAnalyzer::startAnalyzer()
{
    if (!isThreadRunning())
        startThread(juce::Thread::Priority::normal);
}

void AudioAnalyzer::stopAnalyzer()
{
    signalThreadShouldExit();
    stopThread(1500);
}

void AudioAnalyzer::prepareOffline(double sampleRate)
{
    handleSampleRateChange(sampleRate);
    resetAnalysis();
}

void AudioAnalyzer::processOfflineBlock(const float* samples, int numSamples)
{
    if (samples != nullptr && numSamples > 0)
        processSamplesInternal(samples, numSamples);
}

void AudioAnalyzer::setAnalysisMode(AnalysisMode mode)
{
    const int next = static_cast<int>(mode);
    if (analysisMode.exchange(next, std::memory_order_acq_rel) != next)
    {
        if (mode == AnalysisMode::Continuous)
            currentPhase.store(static_cast<int>(DetectionPhase::Detecting), std::memory_order_release);
        else
            currentPhase.store(static_cast<int>(DetectionPhase::Ready), std::memory_order_release);
        resetAnalysis();
    }
}

AnalysisMode AudioAnalyzer::getAnalysisMode() const noexcept
{
    return static_cast<AnalysisMode>(analysisMode.load(std::memory_order_acquire));
}

void AudioAnalyzer::setDetectDurationSeconds(float seconds)
{
    const float clamped = std::clamp(seconds, 10.0f, 15.0f);
    detectDurationSec.store(clamped, std::memory_order_release);
    std::lock_guard<std::mutex> lock(stateMutex);
    snapshot.detectDurationSec = clamped;
    if (snapshot.phase == DetectionPhase::Detecting)
        snapshot.detectProgress = std::clamp(snapshot.detectElapsedSec / clamped, 0.0f, 1.0f);
}

float AudioAnalyzer::getDetectDurationSeconds() const noexcept
{
    return detectDurationSec.load(std::memory_order_acquire);
}

void AudioAnalyzer::startDetection()
{
    if (getAnalysisMode() == AnalysisMode::Continuous)
        setAnalysisMode(AnalysisMode::WindowedConclusion);

    // If running synchronously offline (thread not running), reset inline immediately.
    if (!isThreadRunning())
    {
        beginDetectionReset();
        return;
    }

    pendingReset.store(false, std::memory_order_release);
    pendingCancelDetect.store(false, std::memory_order_release);
    pendingEarlyConclude.store(false, std::memory_order_release);
    pendingStartDetect.store(true, std::memory_order_release);
}

void AudioAnalyzer::cancelDetection()
{
    if (!isThreadRunning())
    {
        currentPhase.store(static_cast<int>(DetectionPhase::Ready), std::memory_order_release);
        std::lock_guard<std::mutex> lock(stateMutex);
        snapshot.phase = DetectionPhase::Ready;
        snapshot.detectElapsedSec = 0.0f;
        snapshot.detectProgress = 0.0f;
        return;
    }
    pendingCancelDetect.store(true, std::memory_order_release);
}

void AudioAnalyzer::concludeDetectionEarly()
{
    if (!isThreadRunning())
    {
        if (activeSeconds >= 2.0)
            finalizeWindowedConclusion();
        return;
    }
    pendingEarlyConclude.store(true, std::memory_order_release);
}

void AudioAnalyzer::setCurrentSourceLabel(const juce::String& label)
{
    std::lock_guard<std::mutex> lock(sourceMutex);
    currentSourceLabel = label.isNotEmpty() ? label : "Browser";
}

void AudioAnalyzer::setLocked(bool shouldLock)
{
    lockedFlag.store(shouldLock, std::memory_order_release);
    std::lock_guard<std::mutex> lock(stateMutex);
    snapshot.isLocked = shouldLock;
}

bool AudioAnalyzer::isLocked() const noexcept
{
    return lockedFlag.load(std::memory_order_acquire);
}

void AudioAnalyzer::resetAnalysis()
{
    // KeyDetector/BpmDetector own std::deque/std::array state that the analysis
    // thread indexes while it runs, so this thread must not touch it. Hand the
    // reset over to the analysis thread and return immediately.
    if (isThreadRunning())
    {
        pendingReset.store(true, std::memory_order_release);
        return;
    }

    resetToIdleState();
}

void AudioAnalyzer::resetDspState()
{
    keyDetector.reset();
    bpmDetector.reset();
    std::fill(slidingWindow.begin(), slidingWindow.end(), 0.0f);
    samplesSinceBpmHop = 0;
    samplesSinceKeyHop = 0;
    decimationCounter = 0;
    decimationAccum = 0.0;
    silentSeconds = 0.0;
    activeSeconds = 0.0;
    loudnessReference = 0.0f;
    wasInExtendedSilence = false;
    hasValidHold = false;
    pushedCurrentTrackToHistory = false;
    sessionBpmVotes.clear();
    sessionKeyVotes.fill(0.0);
    sessionMaxKeyScore = 0.0f;
    ++trackGenId;
}

void AudioAnalyzer::resetToIdleState()
{
    const auto mode = getAnalysisMode();
    const auto idlePhase = (mode == AnalysisMode::WindowedConclusion) ? DetectionPhase::Ready
                                                                     : DetectionPhase::Detecting;
    resetDspState();
    clearTapTempo();
    publishResetSnapshot(idlePhase, true);
}

void AudioAnalyzer::beginDetectionReset()
{
    resetDspState();
    clearTapTempo();
    lockedFlag.store(false, std::memory_order_release);
    publishResetSnapshot(DetectionPhase::WaitingForAudio, false);

    // A Detect click always implies the windowed workflow, whether or not the
    // caller just switched modes via setAnalysisMode().
    std::lock_guard<std::mutex> lock(stateMutex);
    snapshot.analysisMode = AnalysisMode::WindowedConclusion;
}

void AudioAnalyzer::publishResetSnapshot(DetectionPhase phase, bool preserveLock)
{
    const auto mode = getAnalysisMode();
    const float dur = detectDurationSec.load(std::memory_order_acquire);
    const float mult = bpmMultiplier.load(std::memory_order_acquire);
    const bool wasLocked = preserveLock && lockedFlag.load(std::memory_order_acquire);

    currentPhase.store(static_cast<int>(phase), std::memory_order_release);

    std::lock_guard<std::mutex> lock(stateMutex);
    snapshot = AnalysisSnapshot {};
    snapshot.analysisMode = mode;
    snapshot.phase = phase;
    snapshot.detectDurationSec = dur;
    snapshot.isLocked = wasLocked;
    snapshot.bpmMultiplier = mult;
    snapshot.trackGenerationId = trackGenId;
}

void AudioAnalyzer::drainRingBuffer()
{
    constexpr int kDrainBlock = 2048;
    float scratch[kDrainBlock];
    while (ringBuffer.pop(scratch, kDrainBlock) > 0) {}
}

void AudioAnalyzer::setBpmMultiplier(float mult)
{
    const float clamped = (mult < 0.75f) ? 0.5f : (mult > 1.5f ? 2.0f : 1.0f);
    bpmMultiplier.store(clamped, std::memory_order_release);
    std::lock_guard<std::mutex> lock(stateMutex);
    const float previousMultiplier = snapshot.bpmMultiplier > 0.0f ? snapshot.bpmMultiplier : 1.0f;
    snapshot.bpmMultiplier = clamped;
    if (snapshot.rawBpm > 0.0f)
        snapshot.displayBpm = static_cast<float>(juce::roundToInt(snapshot.rawBpm * clamped));
    if (snapshot.alternateBpm > 0.0f)
        snapshot.alternateBpm = snapshot.alternateBpm / previousMultiplier * clamped;
}

float AudioAnalyzer::getBpmMultiplier() const noexcept
{
    return bpmMultiplier.load(std::memory_order_acquire);
}

void AudioAnalyzer::setEnharmonicMode(EnharmonicMode mode)
{
    enharmonicMode.store(static_cast<int>(mode), std::memory_order_release);
    std::lock_guard<std::mutex> lock(stateMutex);
    if (snapshot.keyValid)
    {
        snapshot.keyName = MusicalTheory::formatKeyName(snapshot.pitchClass, snapshot.isMinor, mode, false);
        snapshot.keyShortName = MusicalTheory::formatKeyName(snapshot.pitchClass, snapshot.isMinor, mode, true);
        int relPc = 0;
        bool relMin = false;
        MusicalTheory::relativeKey(snapshot.pitchClass, snapshot.isMinor, relPc, relMin);
        snapshot.relativeKeyName = MusicalTheory::formatKeyName(relPc, relMin, mode, false);
    }
}

EnharmonicMode AudioAnalyzer::getEnharmonicMode() const noexcept
{
    return static_cast<EnharmonicMode>(enharmonicMode.load(std::memory_order_acquire));
}

void AudioAnalyzer::recordTapTempo()
{
    const double nowMs = juce::Time::getMillisecondCounterHiRes();
    std::lock_guard<std::mutex> lock(tapMutex);

    if (!tapTimestampsMs.empty() && (nowMs - tapTimestampsMs.back()) > 2000.0)
        tapTimestampsMs.clear();

    tapTimestampsMs.push_back(nowMs);
    if (tapTimestampsMs.size() > 6)
        tapTimestampsMs.pop_front();

    if (tapTimestampsMs.size() >= 2)
    {
        double sumIntervals = 0.0;
        for (size_t i = 1; i < tapTimestampsMs.size(); ++i)
            sumIntervals += (tapTimestampsMs[i] - tapTimestampsMs[i - 1]);
        const double avgMs = sumIntervals / static_cast<double>(tapTimestampsMs.size() - 1);
        if (avgMs > 200.0 && avgMs < 1500.0)
        {
            tapBpmValue = static_cast<float>(60000.0 / avgMs);
            tapBpmActive = true;
        }
    }
}

void AudioAnalyzer::clearTapTempo()
{
    std::lock_guard<std::mutex> lock(tapMutex);
    tapTimestampsMs.clear();
    tapBpmValue = 0.0f;
    tapBpmActive = false;
}

void AudioAnalyzer::pinCurrentToHistory()
{
    AnalysisSnapshot copy;
    {
        std::lock_guard<std::mutex> lock(stateMutex);
        copy = snapshot;
    }
    if (copy.keyValid || copy.bpmValid)
        maybePushHistoryEntry(copy);
}

void AudioAnalyzer::clearHistory()
{
    std::lock_guard<std::mutex> lock(stateMutex);
    historyEntries.clear();
}

AnalysisSnapshot AudioAnalyzer::getSnapshot() const
{
    std::lock_guard<std::mutex> lock(stateMutex);
    return snapshot;
}

std::vector<DetectionHistoryEntry> AudioAnalyzer::getHistory() const
{
    std::lock_guard<std::mutex> lock(stateMutex);
    return { historyEntries.begin(), historyEntries.end() };
}

void AudioAnalyzer::handleSampleRateChange(double incomingRate)
{
    sourceSampleRate = std::max(8000.0, incomingRate);
    decimationFactor = (sourceSampleRate > 54000.0) ? std::max(2, static_cast<int>(std::round(sourceSampleRate / 48000.0))) : 1;
    dspSampleRate = sourceSampleRate / static_cast<double>(decimationFactor);
    decimationCounter = 0;
    decimationAccum = 0.0;

    keyDetector.prepare(dspSampleRate);
    bpmDetector.prepare(dspSampleRate);
    std::fill(slidingWindow.begin(), slidingWindow.end(), 0.0f);
    samplesSinceBpmHop = 0;
    samplesSinceKeyHop = 0;
}

void AudioAnalyzer::run()
{
    std::vector<float> chunk(2048, 0.0f);

    while (!threadShouldExit())
    {
        if (pendingReset.exchange(false, std::memory_order_acq_rel))
        {
            drainRingBuffer();
            resetToIdleState();
            continue;
        }

        if (pendingStartDetect.exchange(false, std::memory_order_acq_rel))
        {
            // Drain stale samples currently sitting in ring buffer before starting fresh 12s capture.
            drainRingBuffer();
            beginDetectionReset();
        }

        if (pendingCancelDetect.exchange(false, std::memory_order_acq_rel))
        {
            currentPhase.store(static_cast<int>(DetectionPhase::Ready), std::memory_order_release);
            std::lock_guard<std::mutex> lock(stateMutex);
            snapshot.phase = DetectionPhase::Ready;
            snapshot.detectElapsedSec = 0.0f;
            snapshot.detectProgress = 0.0f;
        }

        if (pendingEarlyConclude.exchange(false, std::memory_order_acq_rel))
        {
            if (activeSeconds >= 2.0)
                finalizeWindowedConclusion();
        }

        const uint32_t gen = ringBuffer.getGeneration();
        const double sr = ringBuffer.getSampleRate();
        if (gen != observedRingGen || std::abs(sr - sourceSampleRate) > 1.0)
        {
            observedRingGen = gen;
            handleSampleRateChange(sr);
        }

        const int popped = ringBuffer.pop(chunk.data(), static_cast<int>(chunk.size()));
        if (popped > 0)
        {
            processSamplesInternal(chunk.data(), popped);
        }
        else
        {
            wait(8);
        }
    }
}

void AudioAnalyzer::processSamplesInternal(const float* samples, int numSamples)
{
    if (decimationFactor <= 1)
    {
        processDecimatedSamples(samples, numSamples);
        return;
    }

    std::vector<float> decimated;
    decimated.reserve(static_cast<size_t>(numSamples / decimationFactor) + 2);

    for (int i = 0; i < numSamples; ++i)
    {
        decimationAccum += static_cast<double>(samples[i]);
        ++decimationCounter;
        if (decimationCounter >= decimationFactor)
        {
            decimated.push_back(static_cast<float>(decimationAccum / static_cast<double>(decimationFactor)));
            decimationAccum = 0.0;
            decimationCounter = 0;
        }
    }

    if (!decimated.empty())
        processDecimatedSamples(decimated.data(), static_cast<int>(decimated.size()));
}

void AudioAnalyzer::processDecimatedSamples(const float* samples, int numSamples)
{
    const int winSize = KeyDetector::kFftSize;
    int idx = 0;

    while (idx < numSamples)
    {
        const int untilBpm = BpmDetector::kHopSize - samplesSinceBpmHop;
        const int untilKey = KeyDetector::kHopSize - samplesSinceKeyHop;
        const int step = std::min({ numSamples - idx, untilBpm, untilKey });

        if (step > 0)
        {
            std::memmove(slidingWindow.data(),
                         slidingWindow.data() + step,
                         static_cast<size_t>(winSize - step) * sizeof(float));
            std::memcpy(slidingWindow.data() + (winSize - step),
                        samples + idx,
                        static_cast<size_t>(step) * sizeof(float));

            samplesSinceBpmHop += step;
            samplesSinceKeyHop += step;
            idx += step;
        }

        const auto mode = getAnalysisMode();
        const auto phase = static_cast<DetectionPhase>(currentPhase.load(std::memory_order_acquire));

        if (samplesSinceBpmHop >= BpmDetector::kHopSize)
        {
            samplesSinceBpmHop = 0;

            const float* hopPtr = slidingWindow.data() + (winSize - BpmDetector::kHopSize);
            double sumSq = 0.0;
            float peak = 0.0f;
            for (int i = 0; i < BpmDetector::kHopSize; ++i)
            {
                const float s = hopPtr[i];
                sumSq += static_cast<double>(s) * static_cast<double>(s);
                peak = std::max(peak, std::abs(s));
            }
            const float rms = static_cast<float>(std::sqrt(sumSq / static_cast<double>(BpmDetector::kHopSize)));
            const double hopDur = static_cast<double>(BpmDetector::kHopSize) / dspSampleRate;

            const bool activelyCollecting = (mode == AnalysisMode::Continuous) ||
                                            (phase == DetectionPhase::WaitingForAudio) ||
                                            (phase == DetectionPhase::Detecting);

            // Activity gate. An absolute threshold alone fails in both directions:
            // a perfectly good signal from a tab or game turned down to -40 dBFS
            // reads as silence (so nothing is ever analysed), while an absolute
            // threshold low enough for it would also analyse a noisy idle device.
            // Track a slow peak-follower of the recent level instead and treat a
            // hop as active when it is within ~27 dB of that reference, with a very
            // low absolute floor (-100 dBFS) so digital silence still reads silent.
            // The floor has to sit below the quietest real material, otherwise the
            // gaps between quiet hits are gated out and the ODF loses its time grid.
            constexpr float kNoiseFloorRms = 1.0e-5f;   // ~ -100 dBFS: digital silence and idle capture only
            constexpr double kLevelReferenceTau = 2.5;  // seconds
            loudnessReference = std::max(rms, loudnessReference * static_cast<float>(std::exp(-hopDur / kLevelReferenceTau)));
            const float relativeFloor = loudnessReference * 0.045f; // ~ -27 dB
            const bool hopIsActive = rms > std::max(kNoiseFloorRms, relativeFloor);

            if (hopIsActive)
            {
                if (mode == AnalysisMode::WindowedConclusion && phase == DetectionPhase::WaitingForAudio)
                    currentPhase.store(static_cast<int>(DetectionPhase::Detecting), std::memory_order_release);

                if (mode == AnalysisMode::Continuous && wasInExtendedSilence)
                {
                    if (hasValidHold && activeSeconds >= 3.5 && !pushedCurrentTrackToHistory && !isLocked())
                    {
                        maybePushHistoryEntry(getSnapshot());
                        pushedCurrentTrackToHistory = true;
                    }

                    if (!isLocked())
                    {
                        keyDetector.reset();
                        bpmDetector.reset();
                        clearTapTempo();
                        ++trackGenId;
                        activeSeconds = 0.0;
                        hasValidHold = false;
                        pushedCurrentTrackToHistory = false;
                    }
                    wasInExtendedSilence = false;
                }

                silentSeconds = 0.0;

                if (activelyCollecting)
                {
                    activeSeconds += hopDur;
                    bpmDetector.processFrame(slidingWindow.data() + (winSize - BpmDetector::kFftSize), BpmDetector::kFftSize);

                    const auto bpmOut = bpmDetector.getLatestOutput();
                    if (mode == AnalysisMode::WindowedConclusion && bpmOut.valid && activeSeconds >= 2.2)
                    {
                        const float w = std::max(0.1f, bpmOut.confidence / 100.0f);
                        sessionBpmVotes.push_back({ bpmOut.rawBpm, w, bpmOut.alternateBpm });
                    }
                }
            }
            else
            {
                silentSeconds += hopDur;
                if (mode == AnalysisMode::Continuous && silentSeconds >= 2.2)
                {
                    wasInExtendedSilence = true;
                    if (hasValidHold && activeSeconds >= 4.0 && !pushedCurrentTrackToHistory && !isLocked())
                    {
                        maybePushHistoryEntry(getSnapshot());
                        pushedCurrentTrackToHistory = true;
                    }
                }
            }

            // In WindowedConclusion mode, finish once active audio reaches target duration (10-15s).
            if (mode == AnalysisMode::WindowedConclusion &&
                static_cast<DetectionPhase>(currentPhase.load(std::memory_order_acquire)) == DetectionPhase::Detecting &&
                activeSeconds >= static_cast<double>(detectDurationSec.load(std::memory_order_acquire)))
            {
                finalizeWindowedConclusion();
            }

            const auto keyOut = keyDetector.getLatestOutput();
            const auto bpmOut = bpmDetector.getLatestOutput();
            publishSnapshot(rms, peak, keyOut, bpmOut);
        }

        if (samplesSinceKeyHop >= KeyDetector::kHopSize)
        {
            samplesSinceKeyHop = 0;

            const auto curPhase = static_cast<DetectionPhase>(currentPhase.load(std::memory_order_acquire));
            const bool shouldRunKey = (mode == AnalysisMode::Continuous) || (curPhase == DetectionPhase::Detecting);

            // Even when Concluded or Ready, keep lightweight short-term chroma/chord monitoring alive only if audio plays;
            // during Concluded, keyDetector results are NOT allowed to overwrite the concluded snapshot.
            if (silentSeconds < 0.35 && (shouldRunKey || curPhase == DetectionPhase::Concluded))
            {
                keyDetector.processFrame(slidingWindow.data(), winSize);
                const auto keyOut = keyDetector.getLatestOutput();

                if (mode == AnalysisMode::WindowedConclusion &&
                    curPhase == DetectionPhase::Detecting &&
                    keyOut.key.valid &&
                    activeSeconds >= 1.5)
                {
                    const int idxBest = keyOut.key.pitchClass + (keyOut.key.isMinor ? 12 : 0);
                    const double confW = std::max(0.15, static_cast<double>(keyOut.key.confidence) / 100.0);
                    const double recencyW = 0.6 + 0.4 * std::clamp(activeSeconds / 12.0, 0.0, 1.0);
                    sessionKeyVotes[idxBest] += confW * recencyW;
                    sessionMaxKeyScore = std::max(sessionMaxKeyScore, keyOut.key.confidence);
                }

                if (mode == AnalysisMode::Continuous && keyOut.trackChangeDetected && activeSeconds >= 5.0 && !isLocked())
                {
                    if (!pushedCurrentTrackToHistory && hasValidHold)
                        maybePushHistoryEntry(getSnapshot());

                    keyDetector.decayForTrackChange();
                    bpmDetector.decayForTrackChange();
                    clearTapTempo();
                    ++trackGenId;
                    activeSeconds = 0.0;
                    hasValidHold = false;
                    pushedCurrentTrackToHistory = false;
                }
            }
        }
    }
}

void AudioAnalyzer::finalizeWindowedConclusion()
{
    const auto finalKeyOut = keyDetector.getLatestOutput();
    const auto finalBpmOut = bpmDetector.getLatestOutput();
    const auto enhMode = static_cast<EnharmonicMode>(enharmonicMode.load(std::memory_order_acquire));
    const float mult = bpmMultiplier.load(std::memory_order_acquire);

    // 1. Consensus Key across the 10-15s window (integrates full-window KeyDetector + frame votes).
    int bestKeyIdx = -1;
    int runnerUpIdx = -1;
    double bestVote = -1.0;
    double secondVote = -1.0;
    double totalVotes = 0.0;

    for (int i = 0; i < 24; ++i)
        totalVotes += sessionKeyVotes[i];

    // Give strong weight to final integrated full-window KeyDetector output since it accumulated the full 12s chromagram.
    std::array<double, 24> combinedKeyScore = sessionKeyVotes;
    if (finalKeyOut.key.valid && totalVotes > 0.0)
    {
        const int fIdx = finalKeyOut.key.pitchClass + (finalKeyOut.key.isMinor ? 12 : 0);
        combinedKeyScore[fIdx] += totalVotes * 0.45;
    }

    for (int i = 0; i < 24; ++i)
    {
        if (combinedKeyScore[i] > bestVote)
        {
            secondVote = bestVote;
            runnerUpIdx = bestKeyIdx;
            bestVote = combinedKeyScore[i];
            bestKeyIdx = i;
        }
        else if (combinedKeyScore[i] > secondVote)
        {
            secondVote = combinedKeyScore[i];
            runnerUpIdx = i;
        }
    }

    // 2. Consensus BPM across all tempogram estimates in the 10-15s window.
    float concludedBpm = finalBpmOut.valid ? finalBpmOut.rawBpm : 0.0f;
    float concludedBpmConf = finalBpmOut.confidence;
    // Keep the runner-up tempo in the same units as displayBpm (multiplier applied).
    float concludedAltBpm = finalBpmOut.alternateBpm > 0.0f ? finalBpmOut.alternateBpm * mult : 0.0f;

    if (!sessionBpmVotes.empty())
    {
        // Include final 12s-buffer estimate heavily since BpmDetector now holds the full window.
        if (finalBpmOut.valid)
        {
            for (int k = 0; k < 4; ++k)
                sessionBpmVotes.push_back({ finalBpmOut.rawBpm, std::max(0.2f, finalBpmOut.confidence / 100.0f) * 1.4f, finalBpmOut.alternateBpm });
        }

        float bestClusterWeight = -1.0f;
        float clusterWeightedBpm = concludedBpm;
        for (const auto& cand : sessionBpmVotes)
        {
            float wSum = 0.0f;
            float bSum = 0.0f;
            for (const auto& other : sessionBpmVotes)
            {
                if (std::abs(other.bpm - cand.bpm) <= 1.2f)
                {
                    wSum += other.weight;
                    bSum += other.bpm * other.weight;
                }
            }
            if (wSum > bestClusterWeight)
            {
                bestClusterWeight = wSum;
                clusterWeightedBpm = bSum / std::max(1e-5f, wSum);
            }
        }
        if (clusterWeightedBpm > 20.0f)
            concludedBpm = clusterWeightedBpm;

        float totalBpmW = 0.0f;
        for (const auto& v : sessionBpmVotes)
            totalBpmW += v.weight;
        const float agreement = (totalBpmW > 0.0f) ? std::clamp(bestClusterWeight / totalBpmW, 0.0f, 1.0f) : 0.5f;
        concludedBpmConf = std::clamp(0.55f * finalBpmOut.confidence + 0.45f * agreement * 100.0f, 0.0f, 99.0f);
    }

    currentPhase.store(static_cast<int>(DetectionPhase::Concluded), std::memory_order_release);

    AnalysisSnapshot concludedSnap;
    {
        std::lock_guard<std::mutex> lock(stateMutex);
        snapshot.analysisMode = AnalysisMode::WindowedConclusion;
        snapshot.phase = DetectionPhase::Concluded;
        snapshot.detectDurationSec = detectDurationSec.load(std::memory_order_acquire);
        snapshot.detectElapsedSec = snapshot.detectDurationSec;
        snapshot.detectProgress = 1.0f;
        snapshot.isAnalyzing = false;
        snapshot.isHeldAfterSilence = false;
        snapshot.isLocked = true;

        if (bestKeyIdx >= 0 && totalVotes > 0.0)
        {
            const int pc = bestKeyIdx % 12;
            const bool isMin = (bestKeyIdx >= 12);
            snapshot.keyValid = true;
            snapshot.pitchClass = pc;
            snapshot.isMinor = isMin;
            snapshot.keyName = MusicalTheory::formatKeyName(pc, isMin, enhMode, false);
            snapshot.keyShortName = MusicalTheory::formatKeyName(pc, isMin, enhMode, true);
            snapshot.camelot = MusicalTheory::camelotCode(pc, isMin);

            int relPc = 0;
            bool relMin = false;
            MusicalTheory::relativeKey(pc, isMin, relPc, relMin);
            snapshot.relativeKeyName = MusicalTheory::formatKeyName(relPc, relMin, enhMode, false);
            snapshot.relativeCamelot = MusicalTheory::camelotCode(relPc, relMin);

            if (runnerUpIdx >= 0 && runnerUpIdx != bestKeyIdx)
            {
                snapshot.runnerUpKeyName = MusicalTheory::formatKeyName(runnerUpIdx % 12, runnerUpIdx >= 12, enhMode, true) +
                                           " (" + MusicalTheory::camelotCode(runnerUpIdx % 12, runnerUpIdx >= 12) + ")";
            }
            else if (finalKeyOut.key.valid)
            {
                snapshot.runnerUpKeyName = MusicalTheory::formatKeyName(finalKeyOut.key.runnerUpPitchClass,
                                                                        finalKeyOut.key.runnerUpIsMinor,
                                                                        enhMode,
                                                                        true) +
                                           " (" + MusicalTheory::camelotCode(finalKeyOut.key.runnerUpPitchClass, finalKeyOut.key.runnerUpIsMinor) + ")";
            }

            const double totalAndBoost = totalVotes * 1.45;
            const float voteShare = static_cast<float>(std::clamp(bestVote / std::max(1e-6, totalAndBoost), 0.0, 1.0));
            snapshot.keyConfidence = std::clamp(0.55f * finalKeyOut.key.confidence + 0.45f * voteShare * 100.0f, 0.0f, 99.0f);
            snapshot.tuningHz = finalKeyOut.tuningHz;
            snapshot.centsOffset = finalKeyOut.centsOffset;
            snapshot.scaleNotesMask = MusicalTheory::scaleBitmask(pc, isMin);
            snapshot.chroma = finalKeyOut.smoothedChroma;
        }
        else if (finalKeyOut.key.valid)
        {
            snapshot.keyValid = true;
            snapshot.pitchClass = finalKeyOut.key.pitchClass;
            snapshot.isMinor = finalKeyOut.key.isMinor;
            snapshot.keyName = MusicalTheory::formatKeyName(snapshot.pitchClass, snapshot.isMinor, enhMode, false);
            snapshot.keyShortName = MusicalTheory::formatKeyName(snapshot.pitchClass, snapshot.isMinor, enhMode, true);
            snapshot.camelot = MusicalTheory::camelotCode(snapshot.pitchClass, snapshot.isMinor);
            snapshot.keyConfidence = finalKeyOut.key.confidence;
            snapshot.scaleNotesMask = MusicalTheory::scaleBitmask(snapshot.pitchClass, snapshot.isMinor);
        }

        if (concludedBpm >= 20.0f)
        {
            snapshot.bpmValid = true;
            snapshot.rawBpm = concludedBpm;
            snapshot.displayBpm = static_cast<float>(juce::roundToInt(concludedBpm * mult));
            snapshot.bpmMultiplier = mult;
            snapshot.bpmConfidence = concludedBpmConf;
            snapshot.alternateBpm = concludedAltBpm;
        }

        hasValidHold = snapshot.keyValid || snapshot.bpmValid;
        concludedSnap = snapshot;
    }

    if ((concludedSnap.keyValid || concludedSnap.bpmValid) && !pushedCurrentTrackToHistory)
    {
        maybePushHistoryEntry(concludedSnap);
        pushedCurrentTrackToHistory = true;
    }
}

void AudioAnalyzer::publishSnapshot(float rms, float peak, const KeyAnalysisOutput& keyOut, const BpmAnalysisOutput& bpmOut)
{
    const bool locked = lockedFlag.load(std::memory_order_acquire);
    const float mult = bpmMultiplier.load(std::memory_order_acquire);
    const auto enhMode = static_cast<EnharmonicMode>(enharmonicMode.load(std::memory_order_acquire));
    const auto mode = getAnalysisMode();
    const auto phase = static_cast<DetectionPhase>(currentPhase.load(std::memory_order_acquire));
    const float targetDur = detectDurationSec.load(std::memory_order_acquire);

    float tapBpm = 0.0f;
    bool useTap = false;
    {
        std::lock_guard<std::mutex> tapLock(tapMutex);
        tapBpm = tapBpmValue;
        useTap = tapBpmActive;
    }

    std::lock_guard<std::mutex> lock(stateMutex);

    snapshot.analysisMode = mode;
    snapshot.phase = phase;
    snapshot.detectDurationSec = targetDur;
    snapshot.detectElapsedSec = (phase == DetectionPhase::Concluded)
                                    ? targetDur
                                    : static_cast<float>(std::min(activeSeconds, static_cast<double>(targetDur)));
    snapshot.detectProgress = (phase == DetectionPhase::Concluded)
                                  ? 1.0f
                                  : ((phase == DetectionPhase::Detecting && targetDur > 0.0f)
                                         ? std::clamp(snapshot.detectElapsedSec / targetDur, 0.0f, 1.0f)
                                         : 0.0f);

    snapshot.rmsLevel = rms;
    snapshot.peakLevel = peak;
    snapshot.bpmMultiplier = mult;
    snapshot.trackGenerationId = trackGenId;
    snapshot.activeSeconds = static_cast<float>(activeSeconds);
    snapshot.isAnalyzing = (mode == AnalysisMode::Continuous)
                               ? (silentSeconds < 0.5)
                               : (phase == DetectionPhase::Detecting && silentSeconds < 0.5);
    snapshot.isHeldAfterSilence = (mode == AnalysisMode::Continuous) && (silentSeconds >= 0.5) && hasValidHold;

    // Live harmonic monitor meters stay softly responsive while audio plays.
    if (silentSeconds < 0.45)
    {
        if (phase != DetectionPhase::Concluded)
            snapshot.chroma = keyOut.smoothedChroma;
        snapshot.instantChroma = keyOut.instantChroma;
        snapshot.activeNotesMask = keyOut.activeNotesMask;
        snapshot.bassPitchClass = keyOut.detectedBassPitchClass;
        snapshot.chordName = keyOut.detectedChordName;
        snapshot.beatPhase = bpmOut.beatPhase;
        snapshot.beatFlash = bpmOut.beatFlash && (bpmOut.valid || useTap || snapshot.bpmValid);
    }
    else
    {
        for (float& v : snapshot.instantChroma)
            v *= 0.78f;
        snapshot.activeNotesMask = 0;
        snapshot.chordName.clear();
        snapshot.bassPitchClass = -1;
        snapshot.beatFlash = false;
    }

    // In WindowedConclusion mode, once Concluded (or while Ready before Detect is clicked), never overwrite Key/BPM!
    if (mode == AnalysisMode::WindowedConclusion &&
        (phase == DetectionPhase::Ready || phase == DetectionPhase::Concluded))
    {
        snapshot.isLocked = (phase == DetectionPhase::Concluded) || locked;
        if (useTap && phase == DetectionPhase::Concluded)
        {
            snapshot.bpmValid = true;
            snapshot.rawBpm = tapBpm;
            snapshot.displayBpm = static_cast<float>(juce::roundToInt(tapBpm * mult));
            snapshot.bpmConfidence = 100.0f;
            snapshot.usingTapTempo = true;
        }
        return;
    }

    snapshot.isLocked = locked;
    if (locked)
        return;

    if (keyOut.key.valid && silentSeconds < 1.0)
    {
        snapshot.keyValid = true;
        snapshot.pitchClass = keyOut.key.pitchClass;
        snapshot.isMinor = keyOut.key.isMinor;
        snapshot.keyName = MusicalTheory::formatKeyName(keyOut.key.pitchClass, keyOut.key.isMinor, enhMode, false);
        snapshot.keyShortName = MusicalTheory::formatKeyName(keyOut.key.pitchClass, keyOut.key.isMinor, enhMode, true);
        snapshot.camelot = MusicalTheory::camelotCode(keyOut.key.pitchClass, keyOut.key.isMinor);

        int relPc = 0;
        bool relMin = false;
        MusicalTheory::relativeKey(keyOut.key.pitchClass, keyOut.key.isMinor, relPc, relMin);
        snapshot.relativeKeyName = MusicalTheory::formatKeyName(relPc, relMin, enhMode, false);
        snapshot.relativeCamelot = MusicalTheory::camelotCode(relPc, relMin);
        snapshot.runnerUpKeyName = MusicalTheory::formatKeyName(keyOut.key.runnerUpPitchClass,
                                                                keyOut.key.runnerUpIsMinor,
                                                                enhMode,
                                                                true) +
                                   " (" + MusicalTheory::camelotCode(keyOut.key.runnerUpPitchClass, keyOut.key.runnerUpIsMinor) + ")";
        snapshot.keyConfidence = keyOut.key.confidence;
        snapshot.tuningHz = keyOut.tuningHz;
        snapshot.centsOffset = keyOut.centsOffset;
        snapshot.scaleNotesMask = MusicalTheory::scaleBitmask(keyOut.key.pitchClass, keyOut.key.isMinor);
        hasValidHold = true;
    }

    if (useTap)
    {
        snapshot.bpmValid = true;
        snapshot.rawBpm = tapBpm;
        snapshot.displayBpm = static_cast<float>(juce::roundToInt(tapBpm * mult));
        snapshot.bpmConfidence = 100.0f;
        snapshot.usingTapTempo = true;
        hasValidHold = true;
    }
    else if (bpmOut.valid && silentSeconds < 1.0)
    {
        snapshot.bpmValid = true;
        snapshot.rawBpm = bpmOut.rawBpm;
        snapshot.displayBpm = static_cast<float>(juce::roundToInt(bpmOut.rawBpm * mult));
        snapshot.bpmConfidence = bpmOut.confidence;
        snapshot.alternateBpm = bpmOut.alternateBpm > 0.0f ? bpmOut.alternateBpm * mult : 0.0f;
        snapshot.usingTapTempo = false;
        hasValidHold = true;
    }
}

void AudioAnalyzer::maybePushHistoryEntry(const AnalysisSnapshot& snap)
{
    if (!snap.keyValid && !snap.bpmValid)
        return;

    juce::String src;
    {
        std::lock_guard<std::mutex> sl(sourceMutex);
        src = currentSourceLabel;
    }

    DetectionHistoryEntry entry;
    entry.timestamp = juce::Time::getCurrentTime().formatted("%H:%M:%S");
    entry.sourceName = src;
    entry.keyName = snap.keyValid ? snap.keyName : "--";
    entry.camelot = snap.keyValid ? snap.camelot : "--";
    entry.bpm = snap.bpmValid ? snap.displayBpm : 0.0f;
    entry.keyConfidence = snap.keyConfidence;
    entry.bpmConfidence = snap.bpmConfidence;
    entry.pitchClass = snap.pitchClass;
    entry.isMinor = snap.isMinor;

    std::lock_guard<std::mutex> lock(stateMutex);
    if (!historyEntries.empty())
    {
        const auto& front = historyEntries.front();
        if (front.keyName == entry.keyName &&
            std::abs(front.bpm - entry.bpm) < 1.0f &&
            front.sourceName == entry.sourceName)
        {
            return;
        }
    }

    historyEntries.push_front(std::move(entry));
    if (historyEntries.size() > 24)
        historyEntries.pop_back();
}

} // namespace glasskey
