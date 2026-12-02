#pragma once

#include "GlassStyle.h"
#include "DSP/AudioAnalyzer.h"
#include "DSP/MusicalTheory.h"
#include <juce_gui_basics/juce_gui_basics.h>
#include <functional>
#include <vector>

namespace glasskey
{

class GlassPillButton final : public juce::Button
{
public:
    enum class Style
    {
        DarkPill,
        SolidSageCta,
        SidebarNav,
        StatusChip
    };

    explicit GlassPillButton(const juce::String& text,
                             Style buttonStyle = Style::DarkPill,
                             juce::Colour accentColour = GlassStyle::accentSage);

    void setStyle(Style s);
    void setAccentColour(juce::Colour c);
    void setActiveState(bool shouldBeActive);
    void setIndicatorColour(juce::Colour c);
    bool isActiveState() const noexcept { return active; }

protected:
    void paintButton(juce::Graphics& g, bool isMouseOverButton, bool isButtonDown) override;

private:
    Style style = Style::DarkPill;
    juce::Colour accent;
    juce::Colour indicatorColour { GlassStyle::accentAmber };
    bool active = false;
};

class OrbitalRadarArtwork final : public juce::Component
{
public:
    void updateData(const AnalysisSnapshot& snap);
    void paint(juce::Graphics& g) override;

private:
    AnalysisMode analysisMode = AnalysisMode::WindowedConclusion;
    DetectionPhase phase = DetectionPhase::Ready;
    float detectProgress = 0.0f;
    float detectElapsedSec = 0.0f;
    float detectDurationSec = 12.0f;
    bool keyValid = false;
    bool bpmValid = false;
    bool isLive = false;
    juce::String camelotText { "--" };
    float displayBpm = 0.0f;
    float beatPhase = 0.0f;
    float rmsLevel = 0.0f;
    uint16_t scaleMask = 0;
    uint16_t activeMask = 0;
};

class ChromaSpectrumView final : public juce::Component
{
public:
    void updateData(const AnalysisSnapshot& snap, EnharmonicMode enharmonic);
    void paint(juce::Graphics& g) override;

private:
    std::array<float, 12> smoothed {};
    std::array<float, 12> instant {};
    uint16_t scaleMask = 0;
    int rootPc = -1;
    int bassPc = -1;
    bool useFlats = false;
    float rmsLevel = 0.0f;
};

class LiveScalePianoView final : public juce::Component
{
public:
    void updateData(const AnalysisSnapshot& snap, EnharmonicMode enharmonic);
    void paint(juce::Graphics& g) override;

private:
    uint16_t scaleMask = 0;
    uint16_t activeMask = 0;
    int rootPc = -1;
    int bassPc = -1;
    bool keyValid = false;
    bool useFlats = false;
};

class BeatPulseRing final : public juce::Component
{
public:
    void updatePulse(float phase, bool active, bool flash, juce::Colour accentColour);
    void paint(juce::Graphics& g) override;

private:
    float beatPhase = 0.0f;
    bool isActive = false;
    bool isFlash = false;
    juce::Colour accent { GlassStyle::accentSage };
};

class HistoryListView final : public juce::Component,
                              private juce::ListBoxModel
{
public:
    HistoryListView();

    void setEntries(std::vector<DetectionHistoryEntry> entries);
    std::function<void(const DetectionHistoryEntry&)> onCopyEntry;

    void resized() override;
    void paint(juce::Graphics& g) override;

private:
    int getNumRows() override;
    void paintListBoxItem(int rowNumber, juce::Graphics& g, int width, int height, bool rowIsSelected) override;
    void listBoxItemClicked(int row, const juce::MouseEvent&) override;

    juce::ListBox listBox { "History", this };
    std::vector<DetectionHistoryEntry> items;
};

} // namespace glasskey
