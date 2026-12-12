#include "KeyDetector.h"
#include <algorithm>
#include <cmath>
#include <numeric>

namespace glasskey
{

namespace
{

constexpr double kPi = 3.14159265358979323846;

// Krumhansl-Kessler (1990) profiles
constexpr double kKKMajor[12] = { 6.35, 2.23, 3.48, 2.33, 4.38, 4.09, 2.52, 5.19, 2.39, 3.66, 2.29, 2.88 };
constexpr double kKKMinor[12] = { 6.33, 2.68, 3.52, 5.38, 2.60, 3.53, 2.54, 4.75, 3.98, 2.69, 3.34, 3.17 };

// Temperley (2001/2004) Major & Pop/Natural-Minor adapted profiles
constexpr double kTempMajor[12] = { 5.0, 2.0, 3.5, 2.0, 4.5, 4.0, 2.0, 4.5, 2.0, 3.5, 1.5, 4.0 };
constexpr double kTempMinor[12] = { 5.0, 2.0, 3.5, 4.5, 2.0, 4.0, 2.0, 4.5, 3.5, 2.0, 3.6, 2.5 };

// Sha'ath EDMA (Electronic/Pop/Urban) profiles
constexpr double kEdmaMajor[12] = { 1.00, 0.29, 0.50, 0.27, 0.67, 0.55, 0.31, 0.78, 0.34, 0.56, 0.35, 0.48 };
constexpr double kEdmaMinor[12] = { 1.00, 0.30, 0.52, 0.78, 0.28, 0.56, 0.30, 0.76, 0.58, 0.32, 0.60, 0.32 };

// ---------------------------------------------------------------------------
// Key-classification tuning constants.
//
// These are the only knobs that change WHICH key is reported. They were tuned
// against the synthetic fixtures in Tests/DspAccuracyTests.cpp, so run that
// suite before and after touching any of them. See docs/DSP.md.
//
// NOTE: there used to be an unconditional "+0.05" bonus for minor candidates
// here, which biased every conclusion towards the relative minor and inflated
// the reported confidence margin. It is gone - the bass/anchor bonuses below
// are the only disambiguation between relative major and minor.
// ---------------------------------------------------------------------------
constexpr double kBassTonicBonus  = 0.34;  // candidate pitch class carries the bass energy
constexpr double kBassFifthBonus  = 0.04;  // candidate's fifth is in the bass
constexpr double kPhraseAnchorBonus = 0.24; // matches the bass anchor from the first phrase (~1 s)

// Relative major/minor disambiguation.
// A relative pair (e.g. F# minor and A major) shares 6 of its 7 scale degrees, so
// profile correlation alone cannot separate them - it is the single most common
// wrong answer. The signal that does differ is *which* pitch class the bass and the
// phrase opening sit on, so each candidate is compared against its relative partner
// and the bonus is awarded to whichever of the two owns the anchor. Because the term
// is antisymmetric and depends only on the candidate index, it is stable frame to
// frame and cannot make the estimate oscillate.
constexpr double kBassEvidenceWeight   = 0.35;
constexpr double kAnchorEvidenceWeight = 0.65;
constexpr double kRelativePairBonus    = 0.25;

constexpr double kQuickAdaptAlpha  = 0.30;  // score EMA while the detector is warming up
constexpr double kSteadyAdaptAlpha = 0.14;  // score EMA once warmed up (smoother = fewer jumps)
constexpr int    kQuickAdaptFrames = 45;    // ~1.9 s at 23.4 Hz hop rate

constexpr double kScoreFloor  = 0.15;       // score that maps to 0 % confidence
constexpr double kScoreSpan   = 0.72;       // score range that maps to 0-100 % confidence
constexpr double kMarginSpan  = 0.22;       // leader/runner-up margin that maps to 0-100 %
constexpr double kWarmUpFrames = 36.0;
constexpr double kBaseQualityWeight   = 0.60;
constexpr double kMarginQualityWeight = 0.40;

constexpr int    kMinFramesForValid = 8;    // don't report a key from a couple of frames
constexpr double kMinScoreForValid  = 0.18;

std::array<double, 12> normalizeProfile(const double* src)
{
    std::array<double, 12> out {};
    double mean = 0.0;
    for (int i = 0; i < 12; ++i)
        mean += src[i];
    mean /= 12.0;

    double var = 0.0;
    for (int i = 0; i < 12; ++i)
    {
        out[i] = src[i] - mean;
        var += out[i] * out[i];
    }
    const double norm = std::sqrt(std::max(1e-12, var));
    for (int i = 0; i < 12; ++i)
        out[i] /= norm;
    return out;
}

struct CombinedProfiles
{
    std::array<double, 12> majorProfile;
    std::array<double, 12> minorProfile;
};

const CombinedProfiles& getProfiles()
{
    static const CombinedProfiles profiles = []()
    {
        const auto kkMaj = normalizeProfile(kKKMajor);
        const auto kkMin = normalizeProfile(kKKMinor);
        const auto tMaj  = normalizeProfile(kTempMajor);
        const auto tMin  = normalizeProfile(kTempMinor);
        const auto eMaj  = normalizeProfile(kEdmaMajor);
        const auto eMin  = normalizeProfile(kEdmaMinor);

        std::array<double, 12> maj {};
        std::array<double, 12> min {};
        for (int i = 0; i < 12; ++i)
        {
            maj[i] = 0.60 * eMaj[i] + 0.25 * tMaj[i] + 0.15 * kkMaj[i];
            min[i] = 0.60 * eMin[i] + 0.25 * tMin[i] + 0.15 * kkMin[i];
        }
        return CombinedProfiles { normalizeProfile(maj.data()), normalizeProfile(min.data()) };
    }();
    return profiles;
}

struct ChordTemplate
{
    const char* suffix;
    std::array<int, 4> intervals;
    int count;
    float complexityPenalty;
};

constexpr std::array<ChordTemplate, 8> kChordTemplates {{
    { "",     { 0, 4, 7, -1 }, 3, 0.00f },
    { "m",    { 0, 3, 7, -1 }, 3, 0.00f },
    { "5",    { 0, 7, -1, -1 }, 2, 0.08f },
    { "sus2", { 0, 2, 7, -1 }, 3, 0.05f },
    { "sus4", { 0, 5, 7, -1 }, 3, 0.05f },
    { "dim",  { 0, 3, 6, -1 }, 3, 0.07f },
    { "m7",   { 0, 3, 7, 10 }, 4, 0.04f },
    { "maj7", { 0, 4, 7, 11 }, 4, 0.04f }
}};

} // namespace

KeyDetector::KeyDetector()
{
    window.resize(kFftSize, 0.0f);
    // Hann (raised-cosine) window. Keeps the -31 dB sidelobe skirt low enough that a
    // 40 Hz partial two bins away is not smeared into its neighbour when resolving bass
    // semitones at 48 kHz / 8192 points (5.86 Hz per bin).
    for (int i = 0; i < kFftSize; ++i)
        window[i] = 0.5f * (1.0f - std::cos(2.0f * static_cast<float>(kPi) * static_cast<float>(i) / static_cast<float>(kFftSize - 1)));

    fftBuffer.resize(static_cast<size_t>(kFftSize) * 2, 0.0f);
    magnitudes.resize(static_cast<size_t>(kFftSize / 2) + 1, 0.0f);
    reset();
}

void KeyDetector::prepare(double sampleRate)
{
    if (sampleRate > 8000.0)
        sampleRateHz = sampleRate;
    reset();
}

void KeyDetector::reset()
{
    accumulatedMidChroma.fill(0.0);
    accumulatedBassChroma.fill(0.0);
    initialBassAnchor.fill(0.0);
    shortTermChroma.fill(0.0);
    shortTermBass.fill(0.0);
    smoothedKeyScores.fill(0.0);
    tuningHistogram.fill(0.0);
    currentCentsOffset = 0.0f;
    currentTuningHz = 440.0f;
    totalTonalWeight = 0.0;
    framesSinceTrackReset = 0;
    pendingTrackChange = false;
    heldKeyPc = -1;
    heldKeyIsMinor = false;
    framesWithDifferentKey = 0;
    latestOutput = KeyAnalysisOutput {};
}

void KeyDetector::decayForTrackChange()
{
    for (int i = 0; i < 12; ++i)
    {
        accumulatedMidChroma[i] *= 0.12;
        accumulatedBassChroma[i] *= 0.12;
        initialBassAnchor[i] *= 0.10;
    }
    for (double& s : smoothedKeyScores)
        s *= 0.25;
    totalTonalWeight *= 0.15;
    framesSinceTrackReset = 0;
    framesWithDifferentKey = 0;
}

void KeyDetector::processFrame(const float* timeDomainSamples, int numSamples)
{
    if (timeDomainSamples == nullptr || numSamples < kFftSize)
        return;

    std::fill(fftBuffer.begin(), fftBuffer.end(), 0.0f);
    for (int i = 0; i < kFftSize; ++i)
        fftBuffer[i] = timeDomainSamples[i] * window[i];

    fft.performRealOnlyForwardTransform(fftBuffer.data(), true);

    const int numBins = kFftSize / 2;
    for (int k = 0; k <= numBins; ++k)
    {
        const float re = fftBuffer[2 * k];
        const float im = fftBuffer[2 * k + 1];
        magnitudes[k] = std::sqrt(re * re + im * im);
    }

    analyzeSpectrum();
}

void KeyDetector::updateTuningEstimate(const float* mag, int maxBin)
{
    const double binHz = sampleRateHz / static_cast<double>(kFftSize);
    const int minBin = std::max(2, static_cast<int>(110.0 / binHz));
    const int upperBin = std::min(maxBin - 1, static_cast<int>(1200.0 / binHz));

    for (double& v : tuningHistogram)
        v *= 0.985;

    for (int k = minBin; k <= upperBin; ++k)
    {
        const float m0 = mag[k - 1];
        const float m1 = mag[k];
        const float m2 = mag[k + 1];
        if (m1 <= m0 || m1 <= m2 || m1 < 0.5f)
            continue;

        const float denom = m0 - 2.0f * m1 + m2;
        float delta = 0.0f;
        if (std::abs(denom) > 1e-12f)
            delta = std::clamp(0.5f * (m0 - m2) / denom, -0.5f, 0.5f);

        const double freq = (static_cast<double>(k) + delta) * binHz;
        if (freq < 90.0)
            continue;

        const double midi = 69.0 + 12.0 * std::log2(freq / 440.0);
        double dev = midi - std::round(midi); // [-0.5, 0.5] semitones
        int bin = static_cast<int>(std::floor((dev + 0.5) * static_cast<double>(kTuningBins)));
        bin = std::clamp(bin, 0, kTuningBins - 1);
        tuningHistogram[bin] += static_cast<double>(m1);
    }

    double sumWeight = 0.0;
    double bestVal = 0.0;
    int bestIdx = kTuningBins / 2;
    for (int i = 0; i < kTuningBins; ++i)
    {
        sumWeight += tuningHistogram[i];
        // Smooth circular 3-bin window
        const double smooth = tuningHistogram[(i + kTuningBins - 1) % kTuningBins] * 0.5 +
                              tuningHistogram[i] +
                              tuningHistogram[(i + 1) % kTuningBins] * 0.5;
        if (smooth > bestVal)
        {
            bestVal = smooth;
            bestIdx = i;
        }
    }

    if (sumWeight > 2.0)
    {
        const float estCents = (static_cast<float>(bestIdx) + 0.5f) - 50.0f;
        currentCentsOffset = 0.90f * currentCentsOffset + 0.10f * estCents;
        currentTuningHz = 440.0f * std::pow(2.0f, currentCentsOffset / 1200.0f);
    }
}

void KeyDetector::analyzeSpectrum()
{
    const double binHz = sampleRateHz / static_cast<double>(kFftSize);
    const int numBins = kFftSize / 2;

    updateTuningEstimate(magnitudes.data(), numBins);

    // Measure harmonic vs percussive/noise prominence via spectral flatness in 200..3600 Hz.
    const int flatStart = std::max(2, static_cast<int>(200.0 / binHz));
    const int flatEnd = std::min(numBins - 1, static_cast<int>(3600.0 / binHz));
    double logSum = 0.0;
    double linSum = 0.0;
    int flatCount = 0;
    for (int k = flatStart; k <= flatEnd; ++k)
    {
        const double p = static_cast<double>(magnitudes[k]) * static_cast<double>(magnitudes[k]) + 1e-18;
        logSum += std::log(p);
        linSum += p;
        ++flatCount;
    }

    const double geomMean = std::exp(logSum / std::max(1, flatCount));
    const double arithMean = linSum / std::max(1, flatCount);
    const double flatness = std::clamp(geomMean / std::max(1e-18, arithMean), 0.0, 1.0);
    // Low flatness (< 0.15) = strong tonal harmonics; high flatness (> 0.42) = drum/noise burst.
    const double tonalGate = std::clamp((0.42 - flatness) / 0.32, 0.02, 1.0);

    std::array<double, 12> frameMid {};
    std::array<double, 12> frameBass {};

    const int lowBin = std::max(2, static_cast<int>(40.0 / binHz));
    const int highBin = std::min(numBins - 1, static_cast<int>(3800.0 / binHz));

    // Peak-based frequency mapping prevents low-frequency bin leakage and resolves bass semitones accurately.
    for (int k = lowBin; k <= highBin; ++k)
    {
        const float m0 = magnitudes[k - 1];
        const float m1 = magnitudes[k];
        const float m2 = magnitudes[k + 1];

        const double rawFreq = static_cast<double>(k) * binHz;
        const bool isPeak = (m1 > m0 && m1 >= m2);

        // Below 240 Hz require strict spectral peaks; above 240 Hz use peaks strongly + mild continuum for dense pads.
        if (!isPeak && rawFreq < 240.0)
            continue;

        float interpDelta = 0.0f;
        if (isPeak)
        {
            const float denom = m0 - 2.0f * m1 + m2;
            if (std::abs(denom) > 1e-12f)
                interpDelta = std::clamp(0.5f * (m0 - m2) / denom, -0.5f, 0.5f);
        }

        const double freq = (static_cast<double>(k) + interpDelta) * binHz;
        if (freq < 40.0 || freq > 3800.0)
            continue;

        const double midi = 69.0 + 12.0 * std::log2(freq / static_cast<double>(currentTuningHz));
        const int nearestMidi = static_cast<int>(std::round(midi));
        const double centsErr = std::abs(midi - static_cast<double>(nearestMidi));
        if (centsErr > 0.36)
            continue;

        const int pc = ((nearestMidi % 12) + 12) % 12;
        const double sharpWeight = std::exp(-0.5 * std::pow(centsErr / 0.16, 2.0));
        const double amp = std::pow(static_cast<double>(m1), 0.75) * (isPeak ? 1.0 : 0.16) * sharpWeight;

        if (freq < 155.0)
        {
            // Attenuate sub-54Hz thump where kick drums concentrate.
            const double subWeight = (freq < 54.0) ? 0.25 : 1.0;
            frameBass[pc] += amp * subWeight;
        }
        else
        {
            frameMid[pc] += amp;
        }
    }

    // Normalize per-frame energy to detect frame signal strength without over-weighting loud drops.
    const double midEnergy = std::accumulate(frameMid.begin(), frameMid.end(), 0.0);
    const double bassEnergy = std::accumulate(frameBass.begin(), frameBass.end(), 0.0);
    const double frameEnergy = midEnergy + bassEnergy;

    if (frameEnergy < 0.02)
    {
        for (int i = 0; i < 12; ++i)
        {
            shortTermChroma[i] *= 0.86;
            shortTermBass[i] *= 0.86;
        }
        latestOutput.tonalStrength = 0.0f;
        detectChordAndActiveNotes();
        return;
    }

    // Short-term chroma: EMA with a ~0.21 s time constant at the 23.4 Hz hop rate
    // (decay 0.80 per frame, ~0.13 s half-life), i.e. it tracks the current chord.
    constexpr double kShortDecay = 0.80;
    // Long-term chroma: time constant ~5.3 s (decay 0.992/frame), ~16 s to fall to 5 %.
    // The first ~2.5 s use a much faster decay so a fresh Detect converges quickly.
    const double longDecay = (framesSinceTrackReset < 60) ? 0.94 : 0.992;

    const double invMidScale = 1.0 / std::max(1e-6, midEnergy + 0.25 * bassEnergy);
    const double invBassScale = 1.0 / std::max(1e-6, bassEnergy);
    const double frameWeight = tonalGate * std::min(1.5, std::sqrt(frameEnergy));
    const bool hasBassNow = (bassEnergy > frameEnergy * 0.04);

    for (int i = 0; i < 12; ++i)
    {
        const double normMid = frameMid[i] * invMidScale;
        const double normBass = hasBassNow ? (frameBass[i] * invBassScale) : 0.0;

        shortTermChroma[i] = shortTermChroma[i] * kShortDecay + (normMid + normBass * 0.35) * (1.0 - kShortDecay);
        shortTermBass[i]   = shortTermBass[i] * kShortDecay + normBass * (1.0 - kShortDecay);

        accumulatedMidChroma[i]  = accumulatedMidChroma[i] * longDecay + normMid * frameWeight * (1.0 - longDecay);
        if (hasBassNow)
        {
            accumulatedBassChroma[i] = accumulatedBassChroma[i] * longDecay + normBass * frameWeight * (1.0 - longDecay);
            if (framesSinceTrackReset < 22)
                initialBassAnchor[i] += normBass * frameWeight;
        }
    }

    totalTonalWeight = totalTonalWeight * longDecay + frameWeight * (1.0 - longDecay);
    ++framesSinceTrackReset;

    // Expose normalized chroma vectors to UI.
    double maxMid = 1e-9;
    double maxBass = 1e-9;
    double maxInst = 1e-9;
    for (int i = 0; i < 12; ++i)
    {
        maxMid = std::max(maxMid, accumulatedMidChroma[i]);
        maxBass = std::max(maxBass, accumulatedBassChroma[i]);
        maxInst = std::max(maxInst, shortTermChroma[i]);
    }
    for (int i = 0; i < 12; ++i)
    {
        latestOutput.smoothedChroma[i] = static_cast<float>(accumulatedMidChroma[i] / maxMid);
        latestOutput.bassChroma[i]     = static_cast<float>(accumulatedBassChroma[i] / maxBass);
        latestOutput.instantChroma[i]  = static_cast<float>(shortTermChroma[i] / maxInst);
    }

    latestOutput.tuningHz = currentTuningHz;
    latestOutput.centsOffset = currentCentsOffset;
    latestOutput.tonalStrength = static_cast<float>(tonalGate);
    classifyKey();
    detectChordAndActiveNotes();

    // Track change: the *key* has to change and stay changed. Comparing the
    // current chord against the accumulated chroma (the old rule) fired on every
    // loop of a repeating progression, because the accumulated chroma holds all
    // the chords in the loop and the current chord never matches it well.
    if (latestOutput.key.valid && latestOutput.key.confidence >= kTrackChangeMinConfidence)
    {
        const bool sameAsHeld = (heldKeyPc < 0) ||
                                (latestOutput.key.pitchClass == heldKeyPc &&
                                 latestOutput.key.isMinor == heldKeyIsMinor);

        if (sameAsHeld)
        {
            framesWithDifferentKey = 0;
            heldKeyPc = latestOutput.key.pitchClass;
            heldKeyIsMinor = latestOutput.key.isMinor;
        }
        else
        {
            ++framesWithDifferentKey;

            const int framesToHold = std::max(8, static_cast<int>(kTrackChangeHoldSeconds * sampleRateHz /
                                                                  static_cast<double>(kHopSize)));
            if (framesWithDifferentKey >= framesToHold)
            {
                pendingTrackChange = true;
                framesWithDifferentKey = 0;
                heldKeyPc = latestOutput.key.pitchClass;
                heldKeyIsMinor = latestOutput.key.isMinor;
            }
        }
    }

    latestOutput.trackChangeDetected = pendingTrackChange;
    pendingTrackChange = false;
}

void KeyDetector::classifyKey()
{
    std::array<double, 12> blended {};
    double midSum = 0.0;
    double bassSum = 0.0;
    double anchorSum = 0.0;
    for (int i = 0; i < 12; ++i)
    {
        midSum += accumulatedMidChroma[i];
        bassSum += accumulatedBassChroma[i];
        anchorSum += initialBassAnchor[i];
    }

    const double midNormInv = (midSum > 1e-6) ? (1.0 / midSum) : 0.0;
    const double bassNormInv = (bassSum > 1e-6) ? (1.0 / bassSum) : 0.0;
    const double anchorNormInv = (anchorSum > 1e-6) ? (1.0 / anchorSum) : 0.0;

    for (int i = 0; i < 12; ++i)
        blended[i] = accumulatedMidChroma[i] * midNormInv + 0.35 * (accumulatedBassChroma[i] * bassNormInv);

    double mean = std::accumulate(blended.begin(), blended.end(), 0.0) / 12.0;
    double var = 0.0;
    for (int i = 0; i < 12; ++i)
    {
        blended[i] -= mean;
        var += blended[i] * blended[i];
    }
    if (var < 1e-12)
        return;

    const double norm = std::sqrt(var);
    for (int i = 0; i < 12; ++i)
        blended[i] /= norm;

    const auto& profiles = getProfiles();

    // How strongly a pitch class is anchored by the bass line and by the opening
    // phrase. This is what separates a key from its relative major/minor.
    auto tonicEvidence = [&](int pc) -> double
    {
        double e = 0.0;
        if (bassNormInv > 0.0)
            e += kBassEvidenceWeight * accumulatedBassChroma[pc] * bassNormInv;
        if (anchorNormInv > 0.0)
            e += kAnchorEvidenceWeight * initialBassAnchor[pc] * anchorNormInv;
        return e;
    };

    struct ScoreEntry
    {
        int index;
        double score;
    };
    std::array<ScoreEntry, 24> ranked {};

    for (int tonic = 0; tonic < 12; ++tonic)
    {
        double corrMaj = 0.0;
        double corrMin = 0.0;
        for (int degree = 0; degree < 12; ++degree)
        {
            const int pc = (tonic + degree) % 12;
            corrMaj += blended[pc] * profiles.majorProfile[degree];
            corrMin += blended[pc] * profiles.minorProfile[degree];
        }

        // Bass-root + initial phrase-start bass disambiguation (cleanly resolves relative Major vs Minor).
        double bassBonus = 0.0;
        if (bassNormInv > 0.0)
        {
            const double bassTonic = accumulatedBassChroma[tonic] * bassNormInv;
            const double bassFifth = accumulatedBassChroma[(tonic + 7) % 12] * bassNormInv;
            bassBonus += kBassTonicBonus * bassTonic + kBassFifthBonus * bassFifth;
        }
        if (anchorNormInv > 0.0)
        {
            const double anchorTonic = initialBassAnchor[tonic] * anchorNormInv;
            bassBonus += kPhraseAnchorBonus * anchorTonic;
        }

        corrMaj += bassBonus;
        corrMin += bassBonus;

        // Antisymmetric relative-pair tie-break (see kRelativePairBonus above).
        if (bassNormInv > 0.0 || anchorNormInv > 0.0)
        {
            corrMaj += kRelativePairBonus * (tonicEvidence(tonic) - tonicEvidence((tonic + 9) % 12));
            corrMin += kRelativePairBonus * (tonicEvidence(tonic) - tonicEvidence((tonic + 3) % 12));
        }

        const int idxMaj = tonic;
        const int idxMin = tonic + 12;

        const double scoreAlpha = (framesSinceTrackReset < kQuickAdaptFrames) ? kQuickAdaptAlpha : kSteadyAdaptAlpha;
        smoothedKeyScores[idxMaj] = smoothedKeyScores[idxMaj] * (1.0 - scoreAlpha) + corrMaj * scoreAlpha;
        smoothedKeyScores[idxMin] = smoothedKeyScores[idxMin] * (1.0 - scoreAlpha) + corrMin * scoreAlpha;

        ranked[idxMaj] = { idxMaj, smoothedKeyScores[idxMaj] };
        ranked[idxMin] = { idxMin, smoothedKeyScores[idxMin] };
    }

    std::sort(ranked.begin(), ranked.end(), [](const ScoreEntry& a, const ScoreEntry& b)
    {
        return a.score > b.score;
    });

    const auto& best = ranked[0];
    const auto& second = ranked[1];

    KeyResult res;
    res.pitchClass = best.index % 12;
    res.isMinor = (best.index >= 12);
    res.runnerUpPitchClass = second.index % 12;
    res.runnerUpIsMinor = (second.index >= 12);

    const double margin = std::max(0.0, best.score - second.score);
    const double baseQuality = std::clamp((best.score - kScoreFloor) / kScoreSpan, 0.0, 1.0);
    const double marginQuality = std::clamp(margin / kMarginSpan, 0.0, 1.0);
    const double warmUp = std::clamp(static_cast<double>(framesSinceTrackReset) / kWarmUpFrames, 0.15, 1.0);

    res.confidence = static_cast<float>(std::clamp((kBaseQualityWeight * baseQuality + kMarginQualityWeight * marginQuality)
                                                       * warmUp * 100.0, 0.0, 99.0));
    res.runnerUpConfidence = static_cast<float>(std::clamp(std::max(0.0, (second.score - kScoreFloor) / kScoreSpan)
                                                               * warmUp * 95.0, 0.0, 95.0));
    res.valid = (framesSinceTrackReset >= kMinFramesForValid && best.score > kMinScoreForValid);

    latestOutput.key = res;
}

void KeyDetector::detectChordAndActiveNotes()
{
    uint16_t mask = 0;
    double maxShort = 0.0;
    for (int i = 0; i < 12; ++i)
        maxShort = std::max(maxShort, shortTermChroma[i]);

    if (maxShort > 0.015)
    {
        for (int i = 0; i < 12; ++i)
        {
            if (shortTermChroma[i] >= maxShort * 0.42)
                mask |= static_cast<uint16_t>(1u << i);
        }
    }
    latestOutput.activeNotesMask = mask;

    // Detect strongest current bass note.
    int bestBassPc = -1;
    double bestBassVal = 0.025;
    for (int i = 0; i < 12; ++i)
    {
        if (shortTermBass[i] > bestBassVal)
        {
            bestBassVal = shortTermBass[i];
            bestBassPc = i;
        }
    }
    latestOutput.detectedBassPitchClass = bestBassPc;

    if (maxShort < 0.02)
    {
        latestOutput.detectedChordName.clear();
        return;
    }

    std::array<float, 12> normC {};
    double energySq = 0.0;
    for (int i = 0; i < 12; ++i)
    {
        normC[i] = static_cast<float>(shortTermChroma[i]);
        energySq += normC[i] * normC[i];
    }
    const float invNorm = 1.0f / std::max(1e-5f, std::sqrt(static_cast<float>(energySq)));
    for (int i = 0; i < 12; ++i)
        normC[i] *= invNorm;

    const bool useFlats = latestOutput.key.valid
                              ? MusicalTheory::shouldUseFlatsForKey(latestOutput.key.pitchClass, latestOutput.key.isMinor, EnharmonicMode::Auto)
                              : false;

    float bestChordScore = 0.45f;
    int bestRoot = -1;
    const char* bestSuffix = "";

    for (int root = 0; root < 12; ++root)
    {
        for (const auto& tmpl : kChordTemplates)
        {
            float sum = 0.0f;
            std::array<bool, 12> inChord {};
            for (int k = 0; k < tmpl.count; ++k)
            {
                const int pc = (root + tmpl.intervals[k]) % 12;
                inChord[pc] = true;
                sum += normC[pc];
            }

            float outsidePenalty = 0.0f;
            for (int pc = 0; pc < 12; ++pc)
            {
                if (!inChord[pc])
                    outsidePenalty += normC[pc] * 0.45f;
            }

            float score = (sum / std::sqrt(static_cast<float>(tmpl.count))) - outsidePenalty - tmpl.complexityPenalty;
            if (bestBassPc == root)
                score += 0.14f;

            if (score > bestChordScore)
            {
                bestChordScore = score;
                bestRoot = root;
                bestSuffix = tmpl.suffix;
            }
        }
    }

    if (bestRoot >= 0)
        latestOutput.detectedChordName = MusicalTheory::noteName(bestRoot, useFlats) + bestSuffix;
    else
        latestOutput.detectedChordName.clear();
}

KeyAnalysisOutput KeyDetector::getLatestOutput() const noexcept
{
    return latestOutput;
}

} // namespace glasskey
