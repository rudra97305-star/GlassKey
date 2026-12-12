#pragma once

#include <juce_dsp/juce_dsp.h>
#include <array>
#include <deque>
#include <vector>

namespace glasskey
{

struct BpmAnalysisOutput
{
    float rawBpm = 0.0f;
    float confidence = 0.0f;      // 0..100
    float beatPhase = 0.0f;       // 0..1
    bool beatFlash = false;
    bool valid = false;
    float alternateBpm = 0.0f;
};

class BpmDetector
{
public:
    static constexpr int kFftOrder = 11; // 2048 samples
    static constexpr int kFftSize = 1 << kFftOrder;
    static constexpr int kHopSize = 512;

    BpmDetector();

    void prepare(double sampleRate);
    void reset();
    void decayForTrackChange();

    void processFrame(const float* timeDomainSamples, int numSamples);
    BpmAnalysisOutput getLatestOutput() const noexcept;

private:
    void computeTempogram();

    double sampleRateHz = 48000.0;
    double odfRateHz = 48000.0 / kHopSize;

    juce::dsp::FFT fft { kFftOrder };
    std::vector<float> window;
    std::vector<float> fftBuffer;
    std::vector<float> prevLogSpectrum;
    std::vector<float> currLogSpectrum;

    static constexpr int kMaxOdfHistory = 1600; // ~17s @ 48kHz
    std::deque<float> rawTotalFlux;
    std::deque<float> odfBuffer;
    std::deque<float> lowMidOdfBuffer;

    struct EstimateSample
    {
        float bpm = 0.0f;
        float weight = 0.0f;
    };
    std::deque<EstimateSample> recentEstimates;

    // Scratch reused by every tempogram estimate. Sized once in prepare() so the
    // analysis thread never allocates while it is holding audio.
    std::vector<float> weightedOdf;
    std::vector<float> weightedLowMidOdf;
    std::vector<double> prefixEnergy;   // prefixEnergy[i] = sum(j<i) odf[j]^2
    std::vector<double> acfCache;       // acfCache[lag] = sum(i<n-lag) odf[i]*odf[i+lag]
    std::vector<double> candidateScores;
    std::vector<double> candidatePhase;

    int framesSinceEstimate = 0;
    int totalFramesProcessed = 0;
    double beatPhaseAccum = 0.0;
    double lastPhaseAnchor = 0.0;
    float smoothedBpm = 0.0f;
    float lastConfidence = 0.0f;

    BpmAnalysisOutput latestOutput;
};

} // namespace glasskey
