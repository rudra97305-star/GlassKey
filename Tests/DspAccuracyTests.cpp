#include "DSP/AudioAnalyzer.h"
#include "DSP/MusicalTheory.h"
#include "Audio/ProcessAudioEnumerator.h"
#include "Audio/WindowsLoopbackCapture.h"

#include <juce_core/juce_core.h>
#include <array>
#include <cmath>
#include <iostream>
#include <random>
#include <vector>

namespace
{

constexpr double kTwoPi = 6.28318530717958647692;

double midiToHz(double midi, double a4Hz = 440.0)
{
    return a4Hz * std::pow(2.0, (midi - 69.0) / 12.0);
}

void addChordAndBass(std::vector<float>& out,
                     double sampleRate,
                     double startSec,
                     double durSec,
                     const std::vector<int>& midiNotes,
                     int bassMidi,
                     double a4Hz,
                     float gain)
{
    const int startSample = static_cast<int>(startSec * sampleRate);
    const int numSamples = static_cast<int>(durSec * sampleRate);
    const int endSample = std::min(static_cast<int>(out.size()), startSample + numSamples);

    for (int i = startSample; i < endSample; ++i)
    {
        const double tLocal = static_cast<double>(i - startSample) / sampleRate;
        const double env = std::min(1.0, tLocal / 0.025) *
                           std::min(1.0, static_cast<double>(endSample - i) / (0.04 * sampleRate));

        double sig = 0.0;
        for (int m : midiNotes)
        {
            const double f = midiToHz(m, a4Hz);
            // Rich harmonic pad (fundamental + 2nd + 3rd harmonic)
            sig += 0.65 * std::sin(kTwoPi * f * tLocal)
                 + 0.25 * std::sin(kTwoPi * 2.0 * f * tLocal)
                 + 0.10 * std::sin(kTwoPi * 3.0 * f * tLocal);
        }
        sig /= static_cast<double>(std::max<size_t>(1, midiNotes.size()));

        if (bassMidi >= 0)
        {
            const double bf = midiToHz(bassMidi, a4Hz);
            sig += 0.85 * std::sin(kTwoPi * bf * tLocal)
                 + 0.25 * std::sin(kTwoPi * 2.0 * bf * tLocal);
        }

        out[static_cast<size_t>(i)] += static_cast<float>(sig * env * gain);
    }
}

void addKick(std::vector<float>& out, double sampleRate, double timeSec, float gain)
{
    const int start = static_cast<int>(timeSec * sampleRate);
    const int len = static_cast<int>(0.18 * sampleRate);
    const int end = std::min(static_cast<int>(out.size()), start + len);
    double phase = 0.0;

    for (int i = start; i < end; ++i)
    {
        const double t = static_cast<double>(i - start) / sampleRate;
        const double freq = 48.0 + 95.0 * std::exp(-t * 36.0);
        phase += kTwoPi * freq / sampleRate;
        const double env = std::exp(-t * 16.0);
        out[static_cast<size_t>(i)] += static_cast<float>(std::sin(phase) * env * gain);
    }
}

void addSnareOrHat(std::vector<float>& out, double sampleRate, double timeSec, bool isSnare, float gain, std::mt19937& rng)
{
    std::uniform_real_distribution<float> dist(-1.0f, 1.0f);
    const int start = static_cast<int>(timeSec * sampleRate);
    const int len = static_cast<int>((isSnare ? 0.12 : 0.04) * sampleRate);
    const int end = std::min(static_cast<int>(out.size()), start + len);

    float prev = 0.0f;
    for (int i = start; i < end; ++i)
    {
        const double t = static_cast<double>(i - start) / sampleRate;
        const double env = std::exp(-t * (isSnare ? 22.0 : 55.0));
        const float noise = dist(rng);
        // Simple highpass for hats, body + noise for snare
        const float hp = noise - 0.85f * prev;
        prev = noise;
        double s = isSnare ? (0.45 * std::sin(kTwoPi * 190.0 * t) + 0.55 * noise) : hp;
        out[static_cast<size_t>(i)] += static_cast<float>(s * env * gain);
    }
}

std::vector<float> synthesizeSong(double sampleRate,
                                  double durationSec,
                                  double bpm,
                                  const std::vector<std::pair<std::vector<int>, int>>& progression,
                                  double a4Hz = 440.0,
                                  bool halfTimeTrapDrums = false)
{
    std::vector<float> audio(static_cast<size_t>(durationSec * sampleRate), 0.0f);
    std::mt19937 rng(42);

    const double beatDur = 60.0 / bpm;
    const double chordDur = beatDur * 2.0; // change chord every 2 beats
    const int totalChords = static_cast<int>(std::ceil(durationSec / chordDur));

    for (int c = 0; c < totalChords; ++c)
    {
        const auto& [notes, bass] = progression[static_cast<size_t>(c) % progression.size()];
        addChordAndBass(audio, sampleRate, c * chordDur, chordDur, notes, bass, a4Hz, 0.28f);
    }

    const int totalBeats = static_cast<int>(durationSec / beatDur);
    for (int b = 0; b < totalBeats; ++b)
    {
        const double t = b * beatDur;
        if (halfTimeTrapDrums)
        {
            // Kick on 1, 2.5; snare on 3; hats on every 1/2 beat
            if ((b % 4) == 0) addKick(audio, sampleRate, t, 0.55f);
            if ((b % 4) == 1) addKick(audio, sampleRate, t + beatDur * 0.5, 0.45f);
            if ((b % 4) == 2) addSnareOrHat(audio, sampleRate, t, true, 0.32f, rng);
            addSnareOrHat(audio, sampleRate, t, false, 0.14f, rng);
            addSnareOrHat(audio, sampleRate, t + beatDur * 0.5, false, 0.10f, rng);
        }
        else
        {
            // Four-on-the-floor kick + offbeat hat + snare on 2 & 4
            addKick(audio, sampleRate, t, 0.55f);
            if ((b % 2) == 1)
                addSnareOrHat(audio, sampleRate, t, true, 0.30f, rng);
            addSnareOrHat(audio, sampleRate, t + beatDur * 0.5, false, 0.15f, rng);
        }
    }

    return audio;
}

// One sustained chord with a bass root, used by the chord-naming fixture.
std::vector<float> synthesizeChord(double sampleRate, double durationSec,
                                   const std::vector<int>& notes, int bassNote, double a4Hz = 440.0)
{
    std::vector<float> audio(static_cast<size_t>(durationSec * sampleRate), 0.0f);
    const auto toHz = [a4Hz](int midi) { return a4Hz * std::pow(2.0, (midi - 69) / 12.0); };

    for (size_t i = 0; i < audio.size(); ++i)
    {
        const double t = static_cast<double>(i) / sampleRate;
        double v = 0.0;
        for (const int m : notes)
        {
            const double f = toHz(m);
            v += 0.65 * std::sin(2.0 * juce::MathConstants<double>::pi * f * t) +
                 0.22 * std::sin(4.0 * juce::MathConstants<double>::pi * f * t);
        }
        v /= static_cast<double>(notes.size());
        const double bf = toHz(bassNote);
        v += 0.45 * (0.7 * std::sin(2.0 * juce::MathConstants<double>::pi * bf * t) +
                     0.3 * std::sin(4.0 * juce::MathConstants<double>::pi * bf * t));
        const double env = std::min(1.0, std::min(t / 0.02, (durationSec - t) / 0.05));
        audio[i] += static_cast<float>(v * env * 0.35);
    }
    return audio;
}

glasskey::AnalysisSnapshot runOffline(double sampleRate, const std::vector<float>& audio)
{
    glasskey::MonoAudioRingBuffer rb;
    glasskey::AudioAnalyzer analyzer(rb);
    analyzer.prepareOffline(sampleRate);
    analyzer.setAnalysisMode(glasskey::AnalysisMode::Continuous);

    constexpr int blockSize = 512;
    for (size_t offset = 0; offset < audio.size(); offset += blockSize)
    {
        const int count = static_cast<int>(std::min<size_t>(blockSize, audio.size() - offset));
        analyzer.processOfflineBlock(audio.data() + offset, count);
    }
    return analyzer.getSnapshot();
}

} // namespace

int main(int argc, char* argv[])
{
    int failures = 0;

    auto check = [&](bool cond, const juce::String& label, const juce::String& detail)
    {
        if (cond)
            std::cout << "[PASS] " << label << " -> " << detail << "\n";
        else
        {
            std::cout << "[FAIL] " << label << " -> " << detail << "\n";
            ++failures;
        }
    };

    // 0. Music-theory tables: the Camelot wheel, enharmonic spelling, relative
    //    keys and scale masks are pure functions that every displayed result
    //    depends on, but a wrong entry in them fails silently forever.
    {
        int camelotPermutationErrors = 0;
        int relativeNumberErrors = 0;
        int wheelErrors = 0;

        std::array<bool, 13> seenMajor {}, seenMinor {};
        for (int pc = 0; pc < 12; ++pc)
        {
            const int majNum = glasskey::MusicalTheory::camelotNumber(pc, false);
            const int minNum = glasskey::MusicalTheory::camelotNumber(pc, true);

            if (majNum < 1 || majNum > 12 || seenMajor[static_cast<size_t>(majNum)]) ++camelotPermutationErrors;
            if (minNum < 1 || minNum > 12 || seenMinor[static_cast<size_t>(minNum)]) ++camelotPermutationErrors;
            if (majNum >= 1 && majNum <= 12) seenMajor[static_cast<size_t>(majNum)] = true;
            if (minNum >= 1 && minNum <= 12) seenMinor[static_cast<size_t>(minNum)] = true;

            // A relative pair always shares one Camelot number: A minor (8A) / C major (8B).
            int relPc = 0;
            bool relIsMinor = false;
            glasskey::MusicalTheory::relativeKey(pc, true, relPc, relIsMinor);
            if (relIsMinor || glasskey::MusicalTheory::camelotNumber(relPc, false) != minNum)
                ++relativeNumberErrors;

            // The numbers advance by one per perfect fifth (7 semitones), which is the
            // structure of the wheel itself, so transposing by k semitones must move the
            // number by (7 * k) mod 12. This validates the whole table in one go
            // (e.g. 8B C major -> 9B G major at +7, -> 3B Db major at +1).
            for (const int k : { 1, 2, 5, 7 })
            {
                const int shift = (7 * k) % 12;
                const int expectedMaj = ((majNum - 1 + shift) % 12) + 1;
                const int expectedMin = ((minNum - 1 + shift) % 12) + 1;
                if (glasskey::MusicalTheory::camelotNumber((pc + k) % 12, false) != expectedMaj)
                    ++wheelErrors;
                if (glasskey::MusicalTheory::camelotNumber((pc + k) % 12, true) != expectedMin)
                    ++wheelErrors;
            }
        }

        check(camelotPermutationErrors == 0 && relativeNumberErrors == 0 && wheelErrors == 0,
              "Camelot wheel tables",
              "permutationErrors=" + juce::String(camelotPermutationErrors) +
              ", relativeErrors=" + juce::String(relativeNumberErrors) +
              ", transpositionErrors=" + juce::String(wheelErrors));

        // Spot checks against the published wheel.
        const bool spot =
            glasskey::MusicalTheory::camelotCode(0, false) == "8B" &&   // C major
            glasskey::MusicalTheory::camelotCode(9, true) == "8A" &&    // A minor
            glasskey::MusicalTheory::camelotCode(6, true) == "11A" &&   // F# minor
            glasskey::MusicalTheory::camelotCode(3, false) == "5B" &&   // Eb major
            glasskey::MusicalTheory::camelotCode(1, true) == "12A";     // C# minor
        check(spot, "Camelot spot checks", "8B/8A/11A/5B/12A");

        // Relative key round trip: minor --(+3)--> major --(+9)--> minor.
        const bool relativeOk =
            glasskey::MusicalTheory::formatKeyName(0, false) == "C Major" &&
            glasskey::MusicalTheory::formatKeyName(6, true, glasskey::EnharmonicMode::Auto, true) == "F#m";
        int relA = 0;
        bool relAMinor = true;
        glasskey::MusicalTheory::relativeKey(9, true, relA, relAMinor);   // A minor -> C major
        const bool relativeOk2 = (relA == 0 && !relAMinor);
        check(relativeOk && relativeOk2, "Key naming & relative keys", "C Major / F#m / Am->C");

        // Enharmonic spelling and scale masks.
        const bool spellingOk =
            glasskey::MusicalTheory::noteName(6, false) == "F#" &&
            glasskey::MusicalTheory::noteName(6, true) == "Gb" &&
            glasskey::MusicalTheory::shouldUseFlatsForKey(5, false) &&    // F major: flats
            !glasskey::MusicalTheory::shouldUseFlatsForKey(2, false) &&   // D major: sharps
            glasskey::MusicalTheory::shouldUseFlatsForKey(3, false);      // Eb major: flats

        const auto popcount = [](uint16_t mask)
        {
            int n = 0;
            for (int i = 0; i < 16; ++i) n += (mask >> i) & 1;
            return n;
        };
        const uint16_t cMajorMask = glasskey::MusicalTheory::scaleBitmask(0, false);
        const uint16_t aMinorMask = glasskey::MusicalTheory::scaleBitmask(9, true);
        const bool masksOk = popcount(cMajorMask) == 7 && popcount(aMinorMask) == 7 &&
                             (cMajorMask & (1u << 0)) && (cMajorMask & (1u << 4)) && (cMajorMask & (1u << 7)) &&
                             (aMinorMask & (1u << 9)) && (aMinorMask & (1u << 0)) && (aMinorMask & (1u << 4)) &&
                             cMajorMask == aMinorMask;   // C major and A minor share a note set
        check(spellingOk && masksOk, "Enharmonic spelling & scale masks", "F#/Gb, F/Eb flats, 7-note masks");
    }

    // 0b. Lock-free ring buffer: wraparound, overflow accounting, generation bumps.
    {
        glasskey::MonoAudioRingBuffer rb(1024);
        std::vector<float> out(2048, -1.0f);
        std::vector<float> chunk(700, 0.25f);

        const int firstPush = rb.push(chunk.data(), 700);
        const int secondPush = rb.push(chunk.data(), 700);   // only part of this fits
        const uint64_t droppedAfterOverflow = rb.getDroppedSamples();
        const int readBack = rb.pop(out.data(), static_cast<int>(out.size()));

        // Contract: every sample is either written or counted as dropped, and a
        // full read returns exactly what was written. (AbstractFifo keeps one
        // slot free, so the split between the two pushes is its business.)
        bool bufferOk = (firstPush == 700) && (secondPush > 0) && (secondPush < 700) &&
                        (static_cast<uint64_t>(secondPush) + droppedAfterOverflow == 700) &&
                        (readBack == firstPush + secondPush) && (rb.getNumReady() == 0);

        // Wraparound: interleave writes/reads past the end of the storage many times.
        for (int i = 0; i < 50; ++i)
        {
            rb.push(chunk.data(), 400);
            if (rb.pop(out.data(), 400) != 400)
                bufferOk = false;
        }
        if (rb.getNumReady() != 0)
            bufferOk = false;

        const uint32_t genBefore = rb.getGeneration();
        rb.setSampleRate(44100.0);
        const bool rateOk = std::abs(rb.getSampleRate() - 44100.0) < 1.0 && rb.getGeneration() == genBefore + 1;

        rb.reset();
        const bool resetOk = rb.getDroppedSamples() == 0 && rb.getGeneration() == genBefore + 2;

        check(bufferOk && rateOk && resetOk,
              "MonoAudioRingBuffer wraparound/overflow/generation",
              "dropped=" + juce::String(static_cast<int>(droppedAfterOverflow)) +
              ", wraparound=ok, genBump=" + juce::String(resetOk ? "ok" : "FAIL"));
    }

    // 1. BPM tests across genres & sample rates
    {
        struct BpmCase { double sr; double bpm; bool trap; };
        const std::vector<BpmCase> cases = {
            { 48000.0,  92.0, false },
            { 44100.0, 124.0, false },
            { 48000.0, 128.0, false },
            { 48000.0, 140.0, true  },
            { 48000.0, 172.0, false },
            { 96000.0, 128.0, false }
        };

        const std::vector<std::pair<std::vector<int>, int>> amProg = {
            { { 57, 60, 64 }, 45 }, // Am
            { { 53, 57, 60 }, 41 }, // F
            { { 60, 64, 67 }, 48 }, // C
            { { 55, 59, 62 }, 43 }  // G
        };

        for (const auto& tc : cases)
        {
            const auto audio = synthesizeSong(tc.sr, 12.0, tc.bpm, amProg, 440.0, tc.trap);
            const auto snap = runOffline(tc.sr, audio);
            const bool isWhole = std::abs(snap.displayBpm - std::round(snap.displayBpm)) < 0.001f;
            const bool bpmExact = std::abs(snap.displayBpm - static_cast<float>(tc.bpm)) <= 0.8f;
            const bool bpmHalfDouble = std::abs(snap.displayBpm * 2.0f - static_cast<float>(tc.bpm)) <= 0.8f ||
                                       std::abs(snap.displayBpm * 0.5f - static_cast<float>(tc.bpm)) <= 0.8f;
            const bool ok = snap.bpmValid && isWhole && (tc.trap ? (bpmExact || bpmHalfDouble) : bpmExact);
            check(ok,
                  "BPM @" + juce::String(tc.sr, 0) + "Hz target=" + juce::String(tc.bpm, 1),
                  "detected=" + juce::String(juce::roundToInt(snap.displayBpm)) + " BPM conf=" + juce::String(snap.bpmConfidence, 1) + "%");
        }
    }

    // 2. Key tests including relative Major/Minor disambiguation and 432Hz tuning
    {
        struct KeyCase
        {
            juce::String name;
            int expectedPc;
            bool expectedMinor;
            double a4Hz;
            std::vector<std::pair<std::vector<int>, int>> prog;
        };

        const std::vector<KeyCase> keyCases = {
            {
                "A Minor (8A)", 9, true, 440.0,
                {
                    { { 57, 60, 64 }, 45 }, // Am / A2
                    { { 53, 57, 60 }, 41 }, // F / F2
                    { { 60, 64, 67 }, 48 }, // C / C3
                    { { 57, 60, 64 }, 45 }  // Am / A2
                }
            },
            {
                "C Major (8B) vs rel Am", 0, false, 440.0,
                {
                    { { 60, 64, 67 }, 36 }, // C / C2
                    { { 55, 59, 62 }, 43 }, // G / G2
                    { { 57, 60, 64 }, 45 }, // Am / A2
                    { { 60, 64, 67 }, 36 }  // C / C2
                }
            },
            {
                "F# Minor (11A)", 6, true, 440.0,
                {
                    { { 54, 57, 61 }, 42 }, // F#m / F#2
                    { { 62, 66, 69 }, 38 }, // D / D2
                    { { 57, 61, 64 }, 45 }, // A / A2
                    { { 52, 56, 59 }, 40 }  // E / E2
                }
            },
            {
                "Eb Major (5B) vs rel Cm", 3, false, 440.0,
                {
                    { { 63, 67, 70 }, 39 }, // Eb / Eb2
                    { { 58, 62, 65 }, 46 }, // Bb / Bb2
                    { { 60, 63, 67 }, 48 }, // Cm / C3
                    { { 63, 67, 70 }, 39 }  // Eb / Eb2
                }
            },
            {
                "G Minor (6A) @ 432Hz", 7, true, 432.0,
                {
                    { { 55, 58, 62 }, 43 }, // Gm / G2
                    { { 63, 67, 70 }, 39 }, // Eb / Eb2
                    { { 58, 62, 65 }, 46 }, // Bb / Bb2
                    { { 62, 65, 69 }, 38 }  // Dm / D2
                }
            }
        };

        for (const auto& kc : keyCases)
        {
            const auto audio = synthesizeSong(48000.0, 11.0, 122.0, kc.prog, kc.a4Hz, false);
            const auto snap = runOffline(48000.0, audio);
            const bool keyOk = snap.keyValid && (snap.pitchClass == kc.expectedPc) && (snap.isMinor == kc.expectedMinor);
            const bool tuneOk = std::abs(snap.tuningHz - static_cast<float>(kc.a4Hz)) <= 4.0f;
            check(keyOk && tuneOk,
                  "Key " + kc.name,
                  "detected=" + snap.keyName + " (" + snap.camelot + "), conf=" + juce::String(snap.keyConfidence, 1) +
                  "%, tuning=" + juce::String(snap.tuningHz, 1) + "Hz");
        }
    }

    // 2b. Negative controls. Without these, a detector that always returns
    //     *something* would still pass every check above.
    {
        const std::vector<float> silence(static_cast<size_t>(8.0 * 48000.0), 0.0f);
        const auto silenceSnap = runOffline(48000.0, silence);
        const bool silenceOk = !silenceSnap.keyValid && !silenceSnap.bpmValid && silenceSnap.chordName.isEmpty();

        std::vector<float> noise(static_cast<size_t>(8.0 * 48000.0), 0.0f);
        std::mt19937 rng(7);
        std::uniform_real_distribution<float> dist(-0.25f, 0.25f);
        for (auto& v : noise)
            v = dist(rng);

        const auto noiseSnap = runOffline(48000.0, noise);
        // Broadband noise holds no key and no pulse, so whatever it reports must
        // at least be reported with low confidence.
        const bool noiseOk = (!noiseSnap.keyValid || noiseSnap.keyConfidence < 75.0f) &&
                             (!noiseSnap.bpmValid || noiseSnap.bpmConfidence < 75.0f);

        check(silenceOk && noiseOk,
              "Negative controls (silence / white noise)",
              "silence: keyValid=" + juce::String(silenceSnap.keyValid ? 1 : 0) +
              " bpmValid=" + juce::String(silenceSnap.bpmValid ? 1 : 0) +
              ", noise: key=" + noiseSnap.keyName + " conf=" + juce::String(noiseSnap.keyConfidence, 1) +
              "%, bpmConf=" + juce::String(noiseSnap.bpmConfidence, 1) + "%");
    }

    // 2c. Quiet sources. People analyse audio from a browser tab with the system
    //     or tab volume turned down, or from a game's music slider. The activity
    //     gate is absolute, so a perfectly good signal at -40 dBFS used to be
    //     classified as silence and never analysed at all.
    {
        const std::vector<std::pair<std::vector<int>, int>> amProg = {
            { { 57, 60, 64 }, 45 }, { { 53, 57, 60 }, 41 }, { { 60, 64, 67 }, 48 }, { { 57, 60, 64 }, 45 }
        };

        const auto loudSong = synthesizeSong(48000.0, 11.0, 128.0, amProg, 440.0, false);
        const auto loudSnap = runOffline(48000.0, loudSong);

        struct QuietCase { double gainDb; float gain; const char* label; };
        const QuietCase quietCases[] = {
            { -20.0, 0.1f, "-20 dBFS" },
            { -40.0, 0.01f, "-40 dBFS" },
            { -55.0, 0.0018f, "-55 dBFS" },
            { -70.0, 0.00032f, "-70 dBFS" }
        };

        bool allOk = true;
        juce::String detail;

        for (const auto& qc : quietCases)
        {
            auto quietSong = loudSong;
            for (auto& s : quietSong)
                s *= qc.gain;

            const auto snap = runOffline(48000.0, quietSong);
            const bool sameKey = snap.keyValid && (snap.pitchClass == loudSnap.pitchClass) &&
                                 (snap.isMinor == loudSnap.isMinor);
            const bool sameBpm = snap.bpmValid &&
                                 std::abs(snap.displayBpm - loudSnap.displayBpm) <= 1.0f &&
                                 snap.bpmConfidence >= 90.0f;

            if (!(sameKey && sameBpm))
                allOk = false;

            detail << qc.label << ": " << snap.keyName
                   << " conf=" << juce::String(snap.keyConfidence, 1) << "% "
                   << juce::String(snap.displayBpm, 1) << " BPM"
                   << " (bpmConf=" << juce::String(snap.bpmConfidence, 1) << "%)  ";
        }

        check(allOk, "Quiet sources keep full analysis quality (vs " + loudSnap.keyName + ")", detail);
    }

    // 2d. Chord naming. The chord readout is one of the three things the UI puts
    //     front and centre, and it was only covered by a single Am7 check, so a
    //     regression in template ordering or the root bonus could rename every
    //     chord without any test noticing.
    {
        struct ChordCase { const char* expected; std::vector<int> notes; int bass; };
        const ChordCase chordCases[] = {
            { "F#m",   { 54, 57, 61 }, 42 },
            { "Bm",    { 59, 62, 66 }, 47 },
            { "C#m",   { 61, 64, 68 }, 49 },
            { "Am7",   { 57, 60, 64, 67 }, 45 },
            { "C",     { 60, 64, 67 }, 36 },
            { "G",     { 55, 59, 62 }, 43 },
            { "Dmaj7", { 50, 54, 57, 61 }, 38 },
            { "Esus4", { 52, 57, 59 }, 40 },
            { "G5",    { 55, 62 }, 43 },
            { "Bdim",  { 59, 62, 65 }, 47 }
        };

        int wrong = 0;
        juce::String detail;
        for (const auto& cc : chordCases)
        {
            const auto audio = synthesizeChord(48000.0, 3.0, cc.notes, cc.bass);
            const auto snap = runOffline(48000.0, audio);
            if (snap.chordName != juce::String(cc.expected))
            {
                ++wrong;
                detail << cc.expected << "->" << (snap.chordName.isEmpty() ? "none" : snap.chordName) << "  ";
            }
        }

        check(wrong == 0, "Chord naming (triads, sevenths, sus, power, dim)",
              wrong == 0 ? juce::String(static_cast<int>(std::size(chordCases))) + "/10 named correctly"
                         : juce::String(wrong) + " wrong: " + detail);
    }

    // 2e. Track-change detection. Continuous mode used to report a track change
    //     -- decaying both detectors by ~75 %, bumping the generation id and
    //     pushing a history row -- on every loop of a repeating chord
    //     progression, because it compared the current chord with the accumulated
    //     chroma. A loop must be stable; a genuinely different key must not be.
    {
        const std::vector<std::pair<std::vector<int>, int>> amProg = {
            { { 57, 60, 64 }, 45 }, { { 53, 57, 60 }, 41 }, { { 60, 64, 67 }, 48 }, { { 57, 60, 64 }, 45 }
        };
        const std::vector<std::pair<std::vector<int>, int>> fSharpProg = {
            { { 54, 57, 61 }, 42 }, { { 59, 62, 66 }, 47 }, { { 61, 64, 68 }, 49 }, { { 54, 57, 61 }, 42 }
        };

        glasskey::MonoAudioRingBuffer rbA;
        glasskey::AudioAnalyzer loopAnalyzer(rbA);
        loopAnalyzer.prepareOffline(48000.0);
        loopAnalyzer.setAnalysisMode(glasskey::AnalysisMode::Continuous);

        const uint32_t loopBaselineGen = loopAnalyzer.getSnapshot().trackGenerationId;
        const auto loop = synthesizeSong(48000.0, 20.0, 128.0, amProg, 440.0, false);
        for (size_t off = 0; off < loop.size(); off += 512)
            loopAnalyzer.processOfflineBlock(loop.data() + off, static_cast<int>(std::min<size_t>(512, loop.size() - off)));

        const auto loopSnap = loopAnalyzer.getSnapshot();
        const bool loopIsStable = loopSnap.trackGenerationId == loopBaselineGen &&
                                  loopAnalyzer.getHistory().empty() &&
                                  loopSnap.bpmConfidence >= 90.0f &&
                                  loopSnap.displayBpm > 0.0f;

        // Same audio path, but the key really does change (Am loop -> F#m loop).
        glasskey::MonoAudioRingBuffer rbB;
        glasskey::AudioAnalyzer switchAnalyzer(rbB);
        switchAnalyzer.prepareOffline(48000.0);
        switchAnalyzer.setAnalysisMode(glasskey::AnalysisMode::Continuous);

        const uint32_t switchBaselineGen = switchAnalyzer.getSnapshot().trackGenerationId;
        const auto firstHalf = synthesizeSong(48000.0, 9.0, 128.0, amProg, 440.0, false);
        const auto secondHalf = synthesizeSong(48000.0, 9.0, 122.0, fSharpProg, 440.0, false);
        for (const auto* song : { &firstHalf, &secondHalf })
            for (size_t off = 0; off < song->size(); off += 512)
                switchAnalyzer.processOfflineBlock(song->data() + off, static_cast<int>(std::min<size_t>(512, song->size() - off)));

        const auto switchSnap = switchAnalyzer.getSnapshot();
        const bool switchIsDetected = switchSnap.trackGenerationId > switchBaselineGen &&
                                      switchSnap.keyValid && switchSnap.pitchClass == 6 && switchSnap.isMinor;

        check(loopIsStable && switchIsDetected,
              "Track-change detection (loop is stable, real switch fires)",
              "loop: gen=" + juce::String(static_cast<int>(loopSnap.trackGenerationId)) +
              " history=" + juce::String(static_cast<int>(loopAnalyzer.getHistory().size())) +
              " bpmConf=" + juce::String(loopSnap.bpmConfidence, 1) + "%"
              ", switch: gen=" + juce::String(static_cast<int>(switchSnap.trackGenerationId)) +
              " key=" + switchSnap.keyName);
    }

    // 3. Silence hold, track change, and history logging
    {
        const std::vector<std::pair<std::vector<int>, int>> amProg = {
            { { 57, 60, 64 }, 45 }, { { 53, 57, 60 }, 41 }, { { 60, 64, 67 }, 48 }, { { 57, 60, 64 }, 45 }
        };
        const std::vector<std::pair<std::vector<int>, int>> dmProg = {
            { { 62, 65, 69 }, 38 }, { { 58, 62, 65 }, 46 }, { { 60, 64, 67 }, 48 }, { { 62, 65, 69 }, 38 }
        };

        const auto track1 = synthesizeSong(48000.0, 6.0, 120.0, amProg, 440.0, false);
        const std::vector<float> silence(static_cast<size_t>(3.0 * 48000.0), 0.0f);
        const auto track2 = synthesizeSong(48000.0, 7.0, 134.0, dmProg, 440.0, false);

        glasskey::MonoAudioRingBuffer rb;
        glasskey::AudioAnalyzer analyzer(rb);
        analyzer.prepareOffline(48000.0);
        analyzer.setAnalysisMode(glasskey::AnalysisMode::Continuous);
        analyzer.setCurrentSourceLabel("Google Chrome");

        auto feed = [&](const std::vector<float>& v)
        {
            for (size_t off = 0; off < v.size(); off += 512)
                analyzer.processOfflineBlock(v.data() + off, static_cast<int>(std::min<size_t>(512, v.size() - off)));
        };

        feed(track1);
        feed(silence);
        const auto heldSnap = analyzer.getSnapshot();
        const bool heldOk = heldSnap.isHeldAfterSilence && heldSnap.keyValid && heldSnap.pitchClass == 9 && heldSnap.isMinor;

        feed(track2);
        const auto nextSnap = analyzer.getSnapshot();
        const auto hist = analyzer.getHistory();
        const bool switchOk = nextSnap.trackGenerationId > heldSnap.trackGenerationId &&
                              nextSnap.keyValid && nextSnap.pitchClass == 2 && nextSnap.isMinor &&
                              std::abs(nextSnap.displayBpm - 134.0f) <= 1.0f &&
                              !hist.empty();

        check(heldOk && switchOk,
              "Silence Hold + Auto Track Switch + History",
              "heldKey=" + heldSnap.keyName + ", nextKey=" + nextSnap.keyName +
              ", nextBpm=" + juce::String(nextSnap.displayBpm, 1) +
              ", historyCount=" + juce::String(static_cast<int>(hist.size())));
    }

    // 3b. Live Chord & Bass detection accuracy check
    {
        std::vector<float> chordAudio(static_cast<size_t>(2.0 * 48000.0), 0.0f);
        addChordAndBass(chordAudio, 48000.0, 0.0, 2.0, { 57, 60, 64, 67 }, 45, 440.0, 0.32f); // Am7
        const auto snap = runOffline(48000.0, chordAudio);
        const bool chordOk = (snap.chordName == "Am7" || snap.chordName == "Am") && snap.bassPitchClass == 9;
        check(chordOk,
              "Live Chord + Bass Detection (Am7 / A)",
              "chord=" + snap.chordName + ", bassPc=" + juce::String(snap.bassPitchClass));
    }

    // 3c. Windowed Detect (12s) -> Conclusion Lock Stability Test
    {
        const std::vector<std::pair<std::vector<int>, int>> fSharpProg = {
            { { 54, 57, 61 }, 42 }, { { 59, 62, 66 }, 47 }, { { 61, 64, 68 }, 49 }, { { 54, 57, 61 }, 42 }
        };
        const std::vector<std::pair<std::vector<int>, int>> amProg = {
            { { 57, 60, 64 }, 45 }, { { 53, 57, 60 }, 41 }, { { 60, 64, 67 }, 48 }, { { 57, 60, 64 }, 45 }
        };

        const auto song1 = synthesizeSong(48000.0, 12.6, 128.0, fSharpProg, 440.0, false);
        const auto song2 = synthesizeSong(48000.0, 12.6, 92.0, amProg, 440.0, false);

        glasskey::MonoAudioRingBuffer rb;
        glasskey::AudioAnalyzer analyzer(rb);
        analyzer.prepareOffline(48000.0);
        analyzer.setDetectDurationSeconds(12.0f);
        analyzer.setCurrentSourceLabel("Google Chrome");

        auto feedSlice = [&](const std::vector<float>& buf, size_t startSample, size_t endSample)
        {
            for (size_t off = startSample; off < endSample; off += 512)
                analyzer.processOfflineBlock(buf.data() + off, static_cast<int>(std::min<size_t>(512, endSample - off)));
        };

        // Feeding audio before Detect is clicked should stay Ready without changing Key/BPM.
        feedSlice(song1, 0, static_cast<size_t>(2.0 * 48000.0));
        const auto readySnap = analyzer.getSnapshot();
        const bool readyOk = (readySnap.phase == glasskey::DetectionPhase::Ready) && !readySnap.keyValid && !readySnap.bpmValid;

        // Click Detect -> analyze 6s (halfway) -> analyze remaining 6.6s -> Concluded!
        analyzer.startDetection();
        const auto waitSnap = analyzer.getSnapshot();
        feedSlice(song1, 0, static_cast<size_t>(6.0 * 48000.0));
        const auto midSnap = analyzer.getSnapshot();
        feedSlice(song1, static_cast<size_t>(6.0 * 48000.0), song1.size());
        const auto concluded1 = analyzer.getSnapshot();

        // Feed 8s of a completely different track WITHOUT clicking Detect again -> conclusion MUST remain locked!
        feedSlice(song2, 0, static_cast<size_t>(8.0 * 48000.0));
        const auto stillLocked = analyzer.getSnapshot();

        // Click Detect again -> concludes on Song 2 (A Minor @ 92 BPM)
        analyzer.startDetection();
        feedSlice(song2, 0, song2.size());
        const auto concluded2 = analyzer.getSnapshot();

        const bool ok1 = readyOk &&
                         waitSnap.phase == glasskey::DetectionPhase::WaitingForAudio &&
                         midSnap.phase == glasskey::DetectionPhase::Detecting &&
                         midSnap.detectProgress > 0.40f && midSnap.detectProgress < 0.65f &&
                         concluded1.phase == glasskey::DetectionPhase::Concluded &&
                         concluded1.keyValid && concluded1.pitchClass == 6 && concluded1.isMinor &&
                         std::abs(concluded1.displayBpm - 128.0f) <= 0.8f;

        const bool stayOk = stillLocked.phase == glasskey::DetectionPhase::Concluded &&
                            stillLocked.pitchClass == concluded1.pitchClass &&
                            stillLocked.isMinor == concluded1.isMinor &&
                            std::abs(stillLocked.displayBpm - concluded1.displayBpm) < 0.01f;

        const bool ok2 = concluded2.phase == glasskey::DetectionPhase::Concluded &&
                         concluded2.keyValid && concluded2.pitchClass == 9 && concluded2.isMinor &&
                         std::abs(concluded2.displayBpm - 92.0f) <= 0.8f &&
                         analyzer.getHistory().size() >= 2;

        check(ok1 && stayOk && ok2,
              "Windowed Detect (12s) -> Conclusion Lock & Re-Detect",
              "concluded1=" + concluded1.keyName + " " + juce::String(concluded1.displayBpm, 1) + " BPM" +
              ", lockedAfterOtherSong=" + stillLocked.keyName + " " + juce::String(stillLocked.displayBpm, 1) + " BPM" +
              ", concluded2=" + concluded2.keyName + " " + juce::String(concluded2.displayBpm, 1) + " BPM");
    }

    // 3d. Threaded path. Everything above drives processOfflineBlock() directly,
    //     which bypasses the ring buffer, run() and every atomic flag - i.e. the
    //     code path users actually run. This exercises that path, including
    //     resetAnalysis() racing the analysis thread mid-frame.
    {
        glasskey::MonoAudioRingBuffer rb(1 << 20);
        glasskey::AudioAnalyzer analyzer(rb);
        analyzer.setAnalysisMode(glasskey::AnalysisMode::Continuous);
        analyzer.startAnalyzer();

        const std::vector<std::pair<std::vector<int>, int>> amProg = {
            { { 57, 60, 64 }, 45 }, { { 53, 57, 60 }, 41 }, { { 60, 64, 67 }, 48 }, { { 57, 60, 64 }, 45 }
        };
        const std::vector<std::pair<std::vector<int>, int>> fSharpProg = {
            { { 54, 57, 61 }, 42 }, { { 59, 62, 66 }, 47 }, { { 61, 64, 68 }, 49 }, { { 54, 57, 61 }, 42 }
        };

        const auto stormAudio = synthesizeSong(48000.0, 2.0, 128.0, amProg, 440.0, false);

        // Hammer resetAnalysis() while audio is queued in the ring buffer. Before
        // the fix this cleared the std::deque-backed ODF buffers from this thread
        // while computeTempogram() indexed them on the analysis thread.
        for (int round = 0; round < 40; ++round)
        {
            rb.push(stormAudio.data(), static_cast<int>(stormAudio.size()));
            analyzer.resetAnalysis();
            juce::Thread::sleep(2);
        }

        analyzer.setAnalysisMode(glasskey::AnalysisMode::WindowedConclusion);
        analyzer.setDetectDurationSeconds(12.0f);
        analyzer.startDetection();
        juce::Thread::sleep(80);   // let run() drain the buffer and publish WaitingForAudio

        const auto song = synthesizeSong(48000.0, 12.6, 128.0, fSharpProg, 440.0, false);
        for (size_t off = 0; off < song.size(); off += 1024)
        {
            rb.push(song.data() + off, static_cast<int>(std::min<size_t>(1024, song.size() - off)));
            juce::Thread::sleep(1);
        }

        // Budget is 40 s of wall clock because this path is also run under
        // ThreadSanitizer, which slows the analysis thread by an order of
        // magnitude. A healthy build breaks out of the loop in about a second.
        glasskey::AnalysisSnapshot snap;
        for (int i = 0; i < 1600; ++i)
        {
            snap = analyzer.getSnapshot();
            if (snap.phase == glasskey::DetectionPhase::Concluded)
                break;
            juce::Thread::sleep(25);
        }
        analyzer.stopAnalyzer();

        const bool ok = snap.phase == glasskey::DetectionPhase::Concluded &&
                        snap.keyValid && snap.pitchClass == 6 && snap.isMinor &&
                        std::abs(snap.displayBpm - 128.0f) <= 0.8f;
        check(ok,
              "Threaded analyzer (ring buffer + reset race + Detect)",
              "phase=" + juce::String(static_cast<int>(snap.phase)) + " key=" + snap.keyName +
              " bpm=" + juce::String(snap.displayBpm, 1));
    }

#if defined(_WIN32)
    // 4. Windows audio enumeration & loopback capture lifecycle smoke check.
    // This is a machine-dependent integration probe (it needs a render endpoint
    // and a WASAPI session), so it is guarded: on Linux/macOS the DSP half of
    // this suite must still run green in CI.
    {
        const auto devices = glasskey::ProcessAudioEnumerator::enumerateOutputDevices();
        const auto apps = glasskey::ProcessAudioEnumerator::enumerateAudioApps();

        std::cout << "[INFO] Output devices found: " << devices.size() << "\n";
        for (const auto& d : devices)
            std::cout << "  - " << d.name << (d.isDefault ? " [DEFAULT]" : "") << "\n";

        std::cout << "[INFO] Audio apps/browsers found: " << apps.size() << "\n";
        for (const auto& a : apps)
            std::cout << "  - " << a.displayName << " (" << a.exeName << ", pid=" << a.rootPid
                      << (a.isBrowser ? ", Browser" : "") << (a.isAudioActive ? ", Active" : "") << ")\n";

        glasskey::MonoAudioRingBuffer rb;
        glasskey::WindowsLoopbackCapture capture(rb);
        capture.setSourceMode(glasskey::AudioSourceMode::SystemLoopback);
        capture.start();
        juce::Thread::sleep(250);
        const auto stSys = capture.getStatus();
        capture.setSourceMode(glasskey::AudioSourceMode::AutoBrowser);
        juce::Thread::sleep(250);
        const auto stBrowser = capture.getStatus();
        capture.stop();

        check(!devices.empty() && stSys.isRunning,
              "Windows Loopback Capture Smoke Test",
              "sys=" + stSys.activeSourceName + " (" + stSys.detailMessage + "), autoBrowser=" +
              stBrowser.activeSourceName + " (" + stBrowser.detailMessage + ")");
    }
#else
    std::cout << "[SKIP] Windows Loopback Capture Smoke Test (not on Windows)\n";
    std::cout << "[SKIP] Process/device enumeration smoke checks (not on Windows)\n";
#endif

    if (argc > 1 && juce::String(argv[1]) == "--probe-live")
    {
        std::cout << "[INFO] Running 4s live capture probe...\n";
        glasskey::MonoAudioRingBuffer rb;
        glasskey::WindowsLoopbackCapture cap(rb);
        glasskey::AudioAnalyzer analyzer(rb);
        cap.setSourceMode(glasskey::AudioSourceMode::AutoBrowser);
        cap.start();
        analyzer.startAnalyzer();
        for (int i = 0; i < 8; ++i)
        {
            juce::Thread::sleep(500);
            const auto st = cap.getStatus();
            const auto sn = analyzer.getSnapshot();
            std::cout << "  t=" << (i + 1) * 0.5 << "s src=" << st.activeSourceName
                      << " isolated=" << (st.isProcessIsolated ? "Y" : "N")
                      << " rms=" << sn.rmsLevel
                      << " key=" << sn.keyName
                      << " bpm=" << sn.displayBpm << "\n";
        }
        analyzer.stopAnalyzer();
        cap.stop();
    }

    std::cout << "\nTotal failures: " << failures << "\n";
    return failures == 0 ? 0 : 1;
}
