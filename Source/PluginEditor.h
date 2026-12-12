#pragma once

#include "PluginProcessor.h"
#include "UI/GlassStyle.h"
#include "UI/GlassComponents.h"
#include <juce_gui_basics/juce_gui_basics.h>

namespace glasskey
{

class GlassKeyAudioProcessorEditor final : public juce::AudioProcessorEditor,
                                           private juce::Timer
{
public:
    explicit GlassKeyAudioProcessorEditor(GlassKeyAudioProcessor& processor);
    ~GlassKeyAudioProcessorEditor() override;

    void paint(juce::Graphics& g) override;
    void resized() override;
    void mouseUp(const juce::MouseEvent& event) override;

    void refreshDisplayNow() { timerCallback(); }

private:
    enum class ActiveTab { Studio, Settings };

    void timerCallback() override;
    void showSourceMenu(juce::Component* target);
    void setActiveTab(ActiveTab tab);
    // forceGeometry == true applies the window size even if the compact state did
    // not change (constructor only); tab switches must not resize the window.
    void applyCompactMode(bool compact, bool forceGeometry = false);
    void updateRailLockVisibility();
    void copyToClipboard(const juce::String& text, const juce::String& toastMessage);
    void triggerDetectAction();

    void paintStudioPage(juce::Graphics& g);
    void paintSettingsPage(juce::Graphics& g);
    void paintRightColumn(juce::Graphics& g);
    void paintLeftRail(juce::Graphics& g);
    void paintCompactLayout(juce::Graphics& g);

    GlassKeyAudioProcessor& processor;
    GlassStyle::GlassLookAndFeel glassLookAndFeel;

    AnalysisSnapshot currentSnap;
    CaptureStatus currentCapture;
    double currentHostBpm = 0.0;
    float smoothedLevel = 0.0f;
    float toastAlpha = 0.0f;
    juce::String toastText;

    ActiveTab activeTab = ActiveTab::Studio;
    bool compactMode = false;
    int ticksSinceHistoryRefresh = 0;

    // Left Rail navigation & quick mode
    GlassPillButton navStudioButton   { "Studio", GlassPillButton::Style::SidebarNav };
    GlassPillButton navSettingsButton { "Settings", GlassPillButton::Style::SidebarNav };
    GlassPillButton compactButton     { "Mini Bar", GlassPillButton::Style::DarkPill };

    // Top bar & actions
    GlassPillButton sourceStatusChip  { "Auto Browser", GlassPillButton::Style::StatusChip };
    GlassPillButton detectButton      { "Detect (12s)", GlassPillButton::Style::SolidSageCta };
    GlassPillButton copyKeyBpmButton  { "Copy", GlassPillButton::Style::DarkPill };
    GlassPillButton enharmonicButton  { "Auto #/b", GlassPillButton::Style::DarkPill };
    GlassPillButton halfBpmButton     { "/2", GlassPillButton::Style::DarkPill };
    GlassPillButton normalBpmButton   { "1x", GlassPillButton::Style::DarkPill };
    GlassPillButton doubleBpmButton   { "x2", GlassPillButton::Style::DarkPill };
    GlassPillButton tapTempoButton    { "TAP", GlassPillButton::Style::DarkPill };
    GlassPillButton clearHistoryButton{ "Clear", GlassPillButton::Style::DarkPill };

    // Right column actions
    GlassPillButton lockButton        { "Lock", GlassPillButton::Style::DarkPill };
    GlassPillButton resetButton       { "Reset", GlassPillButton::Style::DarkPill };
    GlassPillButton pinHistoryButton  { "Pin", GlassPillButton::Style::DarkPill };

    // Settings tab controls
    GlassPillButton modeAutoBrowserBtn { "Auto Isolate Browser", GlassPillButton::Style::DarkPill };
    GlassPillButton modeSystemBtn      { "System Loopback", GlassPillButton::Style::DarkPill };
    GlassPillButton modeMixerBtn       { "FL Studio Mixer", GlassPillButton::Style::DarkPill };
    GlassPillButton pickAppBtn         { "Choose App / Device...", GlassPillButton::Style::SolidSageCta };

    GlassPillButton modeWindowedBtn    { "Detect & Conclude", GlassPillButton::Style::DarkPill };
    GlassPillButton modeContinuousBtn  { "Continuous Live", GlassPillButton::Style::DarkPill };
    GlassPillButton dur10sBtn          { "10s", GlassPillButton::Style::DarkPill };
    GlassPillButton dur12sBtn          { "12s", GlassPillButton::Style::DarkPill };
    GlassPillButton dur15sBtn          { "15s", GlassPillButton::Style::DarkPill };

    // Visualizers
    OrbitalRadarArtwork orbitalArtwork;
    BeatPulseRing beatPulseRing;
    ChromaSpectrumView chromaView;
    LiveScalePianoView pianoView;
    HistoryListView historyView;

    // Cached layout areas
    juce::Rectangle<float> leftRailRect;
    juce::Rectangle<float> rightRailRect;
    juce::Rectangle<float> centerRect;
    juce::Rectangle<float> topBarRect;
    juce::Rectangle<float> heroRect;
    juce::Rectangle<float> card01Rect;
    juce::Rectangle<float> card01WellRect;
    juce::Rectangle<float> card01DropRect;
    juce::Rectangle<float> card02Rect;
    juce::Rectangle<float> historySectionRect;
    juce::Rectangle<float> levelBarRect;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(GlassKeyAudioProcessorEditor)
};

} // namespace glasskey
