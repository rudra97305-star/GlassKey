#pragma once

#include "MusicalTheory.h"
#include <juce_dsp/juce_dsp.h>
#include <array>
#include <vector>

namespace glasskey
{

struct KeyAnalysisOutput
{
    KeyResult key;
    std::array<float, 12> smoothedChroma {};
    std::array<float, 12> bassChroma {};
    std::array<float, 12> instantChroma {};
    uint16_t activeNotesMask = 0;
    int detectedBassPitchClass = -1;
    juce::String detectedChordName;
    float tuningHz = 440.0f;
    float centsOffset = 0.0f;
    float tonalStrength = 0.0f;
    bool trackChangeDetected = false;
};

class KeyDetector
{
public:
    static constexpr int kFftOrder = 13; // 8192 samples
    static constexpr int kFftSize = 1 << kFftOrder;
    static constexpr int kHopSize = 2048;

    // How long a different key has to stay in front before it counts as a new
    // track. Chord progressions cycle through the same key every few seconds, so
    // anything shorter reports a "track change" on every loop of a 4-chord
    // progression (which used to decay confidence to ~55 % five seconds apart).
    static constexpr double kTrackChangeHoldSeconds = 4.0;
    static constexpr float kTrackChangeMinConfidence = 55.0f;

    KeyDetector();

    void prepare(double sampleRate);
    void reset();
    void decayForTrackChange();

    void processFrame(const float* timeDomainSamples, int numSamples);
    KeyAnalysisOutput getLatestOutput() const noexcept;

private:
    void analyzeSpectrum();
    void updateTuningEstimate(const float* mag, int maxBin);
    void classifyKey();
    void detectChordAndActiveNotes();

    double sampleRateHz = 48000.0;
    juce::dsp::FFT fft { kFftOrder };
    std::vector<float> window;
    std::vector<float> fftBuffer;
    std::vector<float> magnitudes;

    std::array<double, 12> accumulatedMidChroma {};
    std::array<double, 12> accumulatedBassChroma {};
    std::array<double, 12> initialBassAnchor {};
    std::array<double, 12> shortTermChroma {};
    std::array<double, 12> shortTermBass {};
    std::array<double, 24> smoothedKeyScores {};

    static constexpr int kTuningBins = 100;
    std::array<double, kTuningBins> tuningHistogram {};
    float currentCentsOffset = 0.0f;
    float currentTuningHz = 440.0f;

    double totalTonalWeight = 0.0;
    int framesSinceTrackReset = 0;
    bool pendingTrackChange = false;

    // Track-change detection. A change is only reported when the classified key
    // differs from the one currently held *and keeps differing* for
    // kTrackChangeHoldSeconds of audio, with real confidence behind it.
    int heldKeyPc = -1;
    bool heldKeyIsMinor = false;
    int framesWithDifferentKey = 0;

    KeyAnalysisOutput latestOutput;
};

} // namespace glasskey
