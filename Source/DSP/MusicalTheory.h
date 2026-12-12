#pragma once

#include <juce_core/juce_core.h>
#include <array>
#include <cstdint>

namespace glasskey
{

enum class EnharmonicMode : int
{
    Auto = 0,
    PreferSharps = 1,
    PreferFlats = 2
};

struct KeyResult
{
    int pitchClass = 0;         // 0=C .. 11=B
    bool isMinor = false;
    float confidence = 0.0f;    // 0..100
    int runnerUpPitchClass = 0;
    bool runnerUpIsMinor = false;
    float runnerUpConfidence = 0.0f;
    bool valid = false;
};

namespace MusicalTheory
{
    inline juce::String noteName(int pitchClass, bool useFlats = false)
    {
        static const char* const kSharps[12] = { "C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B" };
        static const char* const kFlats[12]  = { "C", "Db", "D", "Eb", "E", "F", "Gb", "G", "Ab", "A", "Bb", "B" };
        const int pc = ((pitchClass % 12) + 12) % 12;
        return useFlats ? kFlats[pc] : kSharps[pc];
    }

    inline bool shouldUseFlatsForKey(int pitchClass, bool isMinor, EnharmonicMode mode = EnharmonicMode::Auto)
    {
        if (mode == EnharmonicMode::PreferSharps) return false;
        if (mode == EnharmonicMode::PreferFlats)  return true;

        const int pc = ((pitchClass % 12) + 12) % 12;
        if (isMinor)
        {
            // Minor keys normally written with flats: Dm(2), Gm(7), Cm(0), Fm(5), Bbm(10), Ebm(3), Abm(8)
            return pc == 2 || pc == 7 || pc == 0 || pc == 5 || pc == 10 || pc == 3;
        }
        // Major keys normally written with flats: F(5), Bb(10), Eb(3), Ab(8), Db(1), Gb(6)
        return pc == 5 || pc == 10 || pc == 3 || pc == 8 || pc == 1 || pc == 6;
    }

    inline juce::String formatKeyName(int pitchClass, bool isMinor, EnharmonicMode mode = EnharmonicMode::Auto, bool shortForm = false)
    {
        const bool flats = shouldUseFlatsForKey(pitchClass, isMinor, mode);
        const juce::String root = noteName(pitchClass, flats);
        if (shortForm)
            return isMinor ? (root + "m") : root;
        return isMinor ? (root + " Minor") : (root + " Major");
    }

    inline int camelotNumber(int pitchClass, bool isMinor)
    {
        static constexpr int kMajorCamelot[12] = { 8, 3, 10, 5, 12, 7, 2, 9, 4, 11, 6, 1 };
        static constexpr int kMinorCamelot[12] = { 5, 12, 7, 2, 9, 4, 11, 6, 1, 8, 3, 10 };
        const int pc = ((pitchClass % 12) + 12) % 12;
        return isMinor ? kMinorCamelot[pc] : kMajorCamelot[pc];
    }

    inline juce::String camelotCode(int pitchClass, bool isMinor)
    {
        return juce::String(camelotNumber(pitchClass, isMinor)) + (isMinor ? "A" : "B");
    }

    inline void relativeKey(int pitchClass, bool isMinor, int& outPitchClass, bool& outIsMinor)
    {
        const int pc = ((pitchClass % 12) + 12) % 12;
        if (isMinor)
        {
            outPitchClass = (pc + 3) % 12;
            outIsMinor = false;
        }
        else
        {
            outPitchClass = (pc + 9) % 12;
            outIsMinor = true;
        }
    }

    inline uint16_t scaleBitmask(int pitchClass, bool isMinor)
    {
        static constexpr int kMajorIntervals[7] = { 0, 2, 4, 5, 7, 9, 11 };
        static constexpr int kMinorIntervals[7] = { 0, 2, 3, 5, 7, 8, 10 };
        const int* intervals = isMinor ? kMinorIntervals : kMajorIntervals;
        uint16_t mask = 0;
        for (int i = 0; i < 7; ++i)
            mask |= static_cast<uint16_t>(1u << ((pitchClass + intervals[i]) % 12));
        return mask;
    }
} // namespace MusicalTheory

} // namespace glasskey
