#include "BpmDetector.h"
#include <algorithm>
#include <cmath>
#include <numeric>

namespace glasskey
{

namespace
{
constexpr double kPi = 3.14159265358979323846;
constexpr float kMinBpm = 58.0f;
constexpr float kMaxBpm = 188.0f;
constexpr float kBpmStep = 0.25f;
} // namespace

BpmDetector::BpmDetector()
{
    window.resize(kFftSize, 0.0f);
    for (int i = 0; i < kFftSize; ++i)
        window[i] = 0.5f * (1.0f - std::cos(2.0f * static_cast<float>(kPi) * static_cast<float>(i) / static_cast<float>(kFftSize - 1)));

    fftBuffer.resize(static_cast<size_t>(kFftSize) * 2, 0.0f);
    prevLogSpectrum.resize(static_cast<size_t>(kFftSize / 2) + 1, 0.0f);
    currLogSpectrum.resize(static_cast<size_t>(kFftSize / 2) + 1, 0.0f);
    reset();
}

void BpmDetector::prepare(double sampleRate)
{
    if (sampleRate > 8000.0)
    {
        sampleRateHz = sampleRate;
        odfRateHz = sampleRateHz / static_cast<double>(kHopSize);
    }

    // Allocate the tempogram scratch once, up front, so computeTempogram() never
    // allocates on the analysis thread.
    const size_t capacity = static_cast<size_t>(kMaxOdfHistory) + 8;
    weightedOdf.assign(capacity, 0.0f);
    weightedLowMidOdf.assign(capacity, 0.0f);
    prefixEnergy.assign(capacity + 1, 0.0);
    acfCache.assign(capacity + 1, -1.0);
    candidateScores.assign(static_cast<size_t>((kMaxBpm - kMinBpm) / kBpmStep) + 1, 0.0);
    candidatePhase.assign(static_cast<size_t>((kMaxBpm - kMinBpm) / kBpmStep) + 1, 0.0);

    reset();
}

void BpmDetector::reset()
{
    std::fill(prevLogSpectrum.begin(), prevLogSpectrum.end(), 0.0f);
    std::fill(currLogSpectrum.begin(), currLogSpectrum.end(), 0.0f);
    rawTotalFlux.clear();
    odfBuffer.clear();
    lowMidOdfBuffer.clear();
    recentEstimates.clear();
    framesSinceEstimate = 0;
    totalFramesProcessed = 0;
    beatPhaseAccum = 0.0;
    lastPhaseAnchor = 0.0;
    smoothedBpm = 0.0f;
    lastConfidence = 0.0f;
    latestOutput = BpmAnalysisOutput {};
}

void BpmDetector::decayForTrackChange()
{
    const size_t keepCount = std::min<size_t>(odfBuffer.size(), static_cast<size_t>(odfRateHz * 1.2));
    while (odfBuffer.size() > keepCount)
        odfBuffer.pop_front();
    while (lowMidOdfBuffer.size() > keepCount)
        lowMidOdfBuffer.pop_front();
    while (rawTotalFlux.size() > keepCount)
        rawTotalFlux.pop_front();

    recentEstimates.clear();
    smoothedBpm = 0.0f;
    lastConfidence = 0.0f;
    framesSinceEstimate = 0;
    latestOutput.valid = false;
    latestOutput.confidence = 0.0f;
}

void BpmDetector::processFrame(const float* timeDomainSamples, int numSamples)
{
    if (timeDomainSamples == nullptr || numSamples < kFftSize)
        return;

    std::fill(fftBuffer.begin(), fftBuffer.end(), 0.0f);
    for (int i = 0; i < kFftSize; ++i)
        fftBuffer[i] = timeDomainSamples[i] * window[i];

    fft.performRealOnlyForwardTransform(fftBuffer.data(), true);

    const double binHz = sampleRateHz / static_cast<double>(kFftSize);
    const int numBins = kFftSize / 2;
    constexpr float kNormDiv = static_cast<float>(kFftSize) * 0.25f;

    const int lowStart  = std::max(1, static_cast<int>(30.0 / binHz));
    const int lowEnd    = std::max(lowStart + 1, static_cast<int>(180.0 / binHz));
    const int midEnd    = std::max(lowEnd + 1, static_cast<int>(2400.0 / binHz));
    const int highEnd   = std::min(numBins, static_cast<int>(9000.0 / binHz));

    float lowSum = 0.0f;
    float midSum = 0.0f;
    float highSum = 0.0f;

    for (int k = 1; k <= highEnd; ++k)
    {
        const float re = fftBuffer[2 * k];
        const float im = fftBuffer[2 * k + 1];
        const float mag = std::sqrt(re * re + im * im) / kNormDiv;
        const float logMag = std::log1p(100.0f * mag);
        currLogSpectrum[k] = logMag;

        const float diff = std::max(0.0f, logMag - prevLogSpectrum[k]);
        if (k <= lowEnd && k >= lowStart)
            lowSum += diff;
        else if (k <= midEnd)
            midSum += diff;
        else
            highSum += diff;
    }

    std::copy(currLogSpectrum.begin(), currLogSpectrum.begin() + highEnd + 1, prevLogSpectrum.begin());

    const float lowFlux  = lowSum  / std::sqrt(static_cast<float>(std::max(1, lowEnd - lowStart + 1)));
    const float midFlux  = midSum  / std::sqrt(static_cast<float>(std::max(1, midEnd - lowEnd)));
    const float highFlux = highSum / std::sqrt(static_cast<float>(std::max(1, highEnd - midEnd)));

    const float totalFlux  = 1.65f * lowFlux + 1.00f * midFlux + 0.40f * highFlux;
    const float lowMidFlux = 1.60f * lowFlux + 1.00f * midFlux;

    rawTotalFlux.push_back(totalFlux);
    if (rawTotalFlux.size() > 36)
        rawTotalFlux.pop_front();

    // Adaptive local baseline over ~0.35s
    float localMean = 0.0f;
    for (float v : rawTotalFlux)
        localMean += v;
    localMean /= static_cast<float>(std::max<size_t>(1, rawTotalFlux.size()));

    const float conditionedTotal  = std::max(0.0f, totalFlux - localMean * 1.08f);
    const float conditionedLowMid = std::max(0.0f, lowMidFlux - localMean * 0.85f);

    odfBuffer.push_back(conditionedTotal);
    lowMidOdfBuffer.push_back(conditionedLowMid);
    if (odfBuffer.size() > kMaxOdfHistory)
        odfBuffer.pop_front();
    if (lowMidOdfBuffer.size() > kMaxOdfHistory)
        lowMidOdfBuffer.pop_front();

    ++totalFramesProcessed;
    ++framesSinceEstimate;

    // Advance beat phase tracker smoothly.
    if (smoothedBpm > 20.0f)
    {
        const double beatsPerFrame = static_cast<double>(smoothedBpm) / (60.0 * odfRateHz);
        const double prevPhase = beatPhaseAccum;
        beatPhaseAccum = std::fmod(beatPhaseAccum + beatsPerFrame, 1.0);
        latestOutput.beatPhase = static_cast<float>(beatPhaseAccum);
        latestOutput.beatFlash = (beatPhaseAccum < prevPhase) || (beatPhaseAccum < 0.14);
    }
    else
    {
        latestOutput.beatPhase = 0.0f;
        latestOutput.beatFlash = false;
    }

    const int minFramesNeeded = static_cast<int>(odfRateHz * 2.2);
    if (static_cast<int>(odfBuffer.size()) >= minFramesNeeded && framesSinceEstimate >= 12)
    {
        framesSinceEstimate = 0;
        computeTempogram();
    }
}

void BpmDetector::computeTempogram()
{
    const int n = static_cast<int>(odfBuffer.size());
    if (n < 128)
        return;

    // ------------------------------------------------------------------
    // 1. Weighted ODF + prefix energy sums.
    // The weighting emphasises recent audio; the prefix sums turn the
    // per-lag energy normalisation below into O(1) lookups.
    // ------------------------------------------------------------------
    prefixEnergy[0] = 0.0;
    for (int i = 0; i < n; ++i)
    {
        const float w = 0.45f + 0.55f * (static_cast<float>(i) / static_cast<float>(n));
        const float a = odfBuffer[i] * w;
        weightedOdf[i] = a;
        weightedLowMidOdf[i] = lowMidOdfBuffer[i] * w;
        prefixEnergy[i + 1] = prefixEnergy[i] + static_cast<double>(a) * static_cast<double>(a);
    }

    const double energyTotal = prefixEnergy[n];

    // Scale-free sanity check only. Every score below is a ratio (normalised
    // autocorrelation, phase-histogram contrast, harmonic balance), so the level
    // of the onset envelope must never decide whether a signal is analysed at
    // all. An absolute floor here used to silently disable BPM detection for any
    // quietly attenuated source -- a background tab, a game's music slider, a
    // -40 dBFS master -- which is exactly the material this tool watches.
    if (!(energyTotal > 0.0) || !std::isfinite(energyTotal))
        return;

    // ------------------------------------------------------------------
    // 2. Autocorrelation, memoised per integer lag.
    // Candidates at 0.25 BPM resolution share integer lags heavily, so caching
    // turns ~2000 O(n) inner loops per estimate into a few hundred.
    // ------------------------------------------------------------------
    std::fill(acfCache.begin(), acfCache.begin() + n + 1, -1.0);

    auto acfAt = [this, n](int lag) -> double
    {
        double& cached = acfCache[static_cast<size_t>(lag)];
        if (cached < 0.0)
        {
            const int count = n - lag;
            const float* p = weightedOdf.data();
            double sum = 0.0;
            for (int i = 0; i < count; ++i)
                sum += static_cast<double>(p[i]) * static_cast<double>(p[i + lag]);
            cached = sum;
        }
        return cached;
    };

    const int numCandidates = static_cast<int>((kMaxBpm - kMinBpm) / kBpmStep) + 1;
    constexpr int kPhaseBins = 32;
    std::array<double, kPhaseBins> phaseHist {};

    static constexpr int kHarmonics[4] = { 1, 2, 3, 4 };
    static constexpr double kHarmWeights[4] = { 1.00, 0.52, 0.26, 0.14 };

    for (int c = 0; c < numCandidates; ++c)
    {
        const float bpm = kMinBpm + static_cast<float>(c) * kBpmStep;
        const double periodFrames = (60.0 * odfRateHz) / static_cast<double>(bpm);

        // 1. Multi-harmonic lag autocorrelation (1T, 2T, 3T, 4T).
        double acfSum = 0.0;
        double acfWeightSum = 0.0;

        for (int h = 0; h < 4; ++h)
        {
            const double lag = periodFrames * static_cast<double>(kHarmonics[h]);
            const int lagFloor = static_cast<int>(std::floor(lag));
            if (lagFloor < 1 || lagFloor + 1 >= n - 24)
                continue;

            const double frac = lag - static_cast<double>(lagFloor);
            const double num = acfAt(lagFloor) * (1.0 - frac) + acfAt(lagFloor + 1) * frac;

            // Energy over the same overlap, from the prefix sums.
            const double eA = prefixEnergy[static_cast<size_t>(n - lagFloor)];
            const double eB = energyTotal - prefixEnergy[static_cast<size_t>(lagFloor)];
            const double denom = std::sqrt(eA * eB) + 1e-9;

            acfSum += kHarmWeights[h] * (num / denom);
            acfWeightSum += kHarmWeights[h];
        }

        const double acfScore = (acfWeightSum > 0.0) ? (acfSum / acfWeightSum) : 0.0;

        // 2. Beat-phase grid sharpness & sub-beat balance.
        // Accumulated incrementally: a per-sample fmod() cost more than the rest
        // of this loop put together.
        phaseHist.fill(0.0);
        {
            const double binsPerFrame = static_cast<double>(kPhaseBins) / periodFrames;
            double phase = 0.0;
            for (int i = 0; i < n; ++i)
            {
                int bin = static_cast<int>(phase * binsPerFrame);
                if (bin >= kPhaseBins)
                    bin = kPhaseBins - 1;
                phaseHist[bin] += static_cast<double>(weightedLowMidOdf[static_cast<size_t>(i)]);

                phase += 1.0;
                if (phase >= periodFrames)
                    phase -= periodFrames;
            }
        }

        double maxPhase = 0.0;
        double meanPhase = 0.0;
        int maxPhaseIdx = 0;
        for (int b = 0; b < kPhaseBins; ++b)
        {
            const double smoothed = phaseHist[(b + kPhaseBins - 1) % kPhaseBins] * 0.5 +
                                    phaseHist[b] +
                                    phaseHist[(b + 1) % kPhaseBins] * 0.5;
            meanPhase += phaseHist[b];
            if (smoothed > maxPhase)
            {
                maxPhase = smoothed;
                maxPhaseIdx = b;
            }
        }
        meanPhase /= static_cast<double>(kPhaseBins);
        const double gridPeakRatio = (meanPhase > 1e-6) ? std::clamp((maxPhase * 0.5 / meanPhase - 1.0) / 3.0, 0.0, 1.0) : 0.0;

        // Compare beat peak vs halfway off-beat (penalizes spurious 2x double-time when odd beats are empty,
        // and rewards true beat pulse when every beat has rhythmic energy).
        const int halfIdx = (maxPhaseIdx + kPhaseBins / 2) % kPhaseBins;
        const double halfSmooth = phaseHist[(halfIdx + kPhaseBins - 1) % kPhaseBins] * 0.5 +
                                  phaseHist[halfIdx] +
                                  phaseHist[(halfIdx + 1) % kPhaseBins] * 0.5;
        const double halfRatio = (maxPhase > 1e-6) ? (halfSmooth / maxPhase) : 0.0;

        // Also inspect 1/2-period autocorrelation check: if T/2 already has huge
        // correlation, the candidate may be half-time. Only ever used to damp
        // candidates below 100 BPM, so only computed for those.
        double halfLagCorr = 0.0;
        if (bpm < 100.0f)
        {
            const double halfLag = periodFrames * 0.5;
            if (halfLag >= 8.0)
            {
                const int hl = static_cast<int>(std::floor(halfLag));
                if (hl >= 1 && hl + 1 < n)
                {
                    const double frac = halfLag - static_cast<double>(hl);
                    const double num = acfAt(hl) * (1.0 - frac) + acfAt(hl + 1) * frac;
                    const double eA = prefixEnergy[static_cast<size_t>(n - hl)];
                    const double eB = energyTotal - prefixEnergy[static_cast<size_t>(hl)];
                    halfLagCorr = num / (std::sqrt(eA * eB) + 1e-9);
                }
            }
        }

        // Smooth perceptual prior peaking around 120 BPM (breaks exact 2x octave ambiguity gently).
        const double octDist = std::log2(static_cast<double>(bpm) / 120.0);
        const double prior = 0.84 + 0.16 * std::exp(-0.5 * (octDist / 0.68) * (octDist / 0.68));

        double combined = (0.64 * acfScore + 0.36 * gridPeakRatio) * prior;
        // If halfway off-beat is almost completely dead while period is fast (>128), it's likely double-time.
        if (bpm > 128.0f && halfRatio < 0.25)
            combined *= 0.88;
        // If T/2 lag shows strong periodicity AND the halfway beat in lowMid has real beat hits (>0.50), avoid halving fast tempos like 172 BPM.
        if (bpm < 100.0f && halfLagCorr > acfScore * 0.72 && halfRatio > 0.50)
            combined *= 0.78;

        candidateScores[static_cast<size_t>(c)] = combined;
        candidatePhase[static_cast<size_t>(c)] = static_cast<double>(maxPhaseIdx) / static_cast<double>(kPhaseBins);
    }

    int bestIdx = 0;
    double bestScore = -1.0;
    for (int c = 0; c < numCandidates; ++c)
    {
        if (candidateScores[static_cast<size_t>(c)] > bestScore)
        {
            bestScore = candidateScores[static_cast<size_t>(c)];
            bestIdx = c;
        }
    }

    // Sub-bin parabolic refinement around bestIdx.
    double refinedC = static_cast<double>(bestIdx);
    if (bestIdx > 0 && bestIdx < numCandidates - 1)
    {
        const double s0 = candidateScores[static_cast<size_t>(bestIdx - 1)];
        const double s1 = candidateScores[static_cast<size_t>(bestIdx)];
        const double s2 = candidateScores[static_cast<size_t>(bestIdx + 1)];
        const double denom = s0 - 2.0 * s1 + s2;
        if (std::abs(denom) > 1e-12)
            refinedC += std::clamp(0.5 * (s0 - s2) / denom, -0.5, 0.5);
    }

    const float instantBpm = kMinBpm + static_cast<float>(refinedC) * kBpmStep;

    // Runner-up for display: strongest distinct candidate at least 6 % away.
    double secondScore = 0.0;
    float secondBpm = 0.0f;
    // Rival for *confidence*: the same, but ignoring the octave family, because
    // half/double time is a one-click /2 or x2 away and is not a competing
    // tempo class. Without this, an octave sibling made an otherwise certain
    // estimate report ~55 % confidence.
    double rivalScore = 0.0;

    for (int c = 0; c < numCandidates; ++c)
    {
        const float candBpm = kMinBpm + static_cast<float>(c) * kBpmStep;
        if (std::abs(candBpm - instantBpm) < instantBpm * 0.06f)
            continue;

        const double score = candidateScores[static_cast<size_t>(c)];
        if (score > secondScore)
        {
            secondScore = score;
            secondBpm = candBpm;
        }

        const double ratio = static_cast<double>(candBpm) / static_cast<double>(instantBpm);
        const bool octaveSibling = std::abs(ratio - 2.0) < 0.06 || std::abs(ratio - 0.5) < 0.03;
        if (! octaveSibling && score > rivalScore)
            rivalScore = score;
    }

    recentEstimates.push_back({ instantBpm, static_cast<float>(std::max(0.05, bestScore)) });
    if (recentEstimates.size() > 14)
        recentEstimates.pop_front();

    // Weighted consensus around the cluster mode to avoid sudden transient jumps.
    float bestClusterScore = -1.0f;
    float clusterBpm = instantBpm;
    for (const auto& cand : recentEstimates)
    {
        float clusterWeight = 0.0f;
        float weightedSum = 0.0f;
        for (const auto& other : recentEstimates)
        {
            if (std::abs(other.bpm - cand.bpm) <= 1.2f)
            {
                clusterWeight += other.weight;
                weightedSum += other.bpm * other.weight;
            }
        }
        if (clusterWeight > bestClusterScore)
        {
            bestClusterScore = clusterWeight;
            clusterBpm = weightedSum / std::max(1e-5f, clusterWeight);
        }
    }

    if (smoothedBpm <= 0.0f || std::abs(clusterBpm - smoothedBpm) > 4.0f)
        smoothedBpm = clusterBpm;
    else
        smoothedBpm = 0.72f * smoothedBpm + 0.28f * clusterBpm;

    // Sync beat phase gently toward detected grid anchor.
    const double periodFrames = (60.0 * odfRateHz) / static_cast<double>(std::max(30.0f, smoothedBpm));
    const double expectedModPhase = std::fmod(static_cast<double>(n), periodFrames) / periodFrames;
    const double targetPhase = std::fmod(expectedModPhase - candidatePhase[static_cast<size_t>(bestIdx)] + 1.0, 1.0);
    double phaseErr = targetPhase - beatPhaseAccum;
    if (phaseErr > 0.5) phaseErr -= 1.0;
    if (phaseErr < -0.5) phaseErr += 1.0;
    beatPhaseAccum = std::fmod(beatPhaseAccum + 0.15 * phaseErr + 1.0, 1.0);

    const double clarity = std::clamp((bestScore - 0.16) / 0.52, 0.0, 1.0);
    const double sep = std::clamp((bestScore - rivalScore) / 0.16, 0.0, 1.0);
    const double warmUp = std::clamp(static_cast<double>(n) / (odfRateHz * 5.0), 0.35, 1.0);
    const float conf = static_cast<float>(std::clamp((0.68 * clarity + 0.32 * sep) * warmUp * 100.0, 0.0, 99.0));

    lastConfidence = (lastConfidence <= 0.0f) ? conf : (0.75f * lastConfidence + 0.25f * conf);

    latestOutput.rawBpm = smoothedBpm;
    latestOutput.confidence = lastConfidence;
    latestOutput.valid = (smoothedBpm >= kMinBpm && bestScore > 0.16);
    latestOutput.alternateBpm = secondBpm;
    latestOutput.beatPhase = static_cast<float>(beatPhaseAccum);
}

BpmAnalysisOutput BpmDetector::getLatestOutput() const noexcept
{
    return latestOutput;
}

} // namespace glasskey
