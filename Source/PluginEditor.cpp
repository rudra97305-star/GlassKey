#include "PluginEditor.h"
#include <algorithm>
#include <cmath>

#ifndef GLASSKEY_VERSION_STRING
    #define GLASSKEY_VERSION_STRING "0.0.0-dev"
#endif

namespace glasskey
{

GlassKeyAudioProcessorEditor::GlassKeyAudioProcessorEditor(GlassKeyAudioProcessor& p)
    : AudioProcessorEditor(&p), processor(p)
{
    setLookAndFeel(&glassLookAndFeel);

    auto bind = [this](GlassPillButton& btn, std::function<void()> fn)
    {
        btn.onClick = std::move(fn);
        addAndMakeVisible(btn);
    };

    bind(navStudioButton, [this]() { setActiveTab(ActiveTab::Studio); });
    bind(navSettingsButton, [this]() { setActiveTab(ActiveTab::Settings); });
    bind(compactButton, [this]() { applyCompactMode(!compactMode); });

    bind(sourceStatusChip, [this]() { showSourceMenu(&sourceStatusChip); });
    bind(detectButton, [this]() { triggerDetectAction(); });
    bind(copyKeyBpmButton, [this]()
    {
        if (!currentSnap.keyValid && !currentSnap.bpmValid)
            return;
        juce::String text;
        if (currentSnap.keyValid)
            text << currentSnap.keyName << " (" << currentSnap.camelot << ")";
        if (currentSnap.bpmValid)
        {
            if (text.isNotEmpty()) text << " - ";
            text << juce::String(juce::roundToInt(currentSnap.displayBpm)) << " BPM";
        }
        copyToClipboard(text, "Copied: " + text);
    });
    bind(enharmonicButton, [this]()
    {
        const auto cur = processor.getAnalyzer().getEnharmonicMode();
        const auto next = (cur == EnharmonicMode::Auto)
                              ? EnharmonicMode::PreferSharps
                              : (cur == EnharmonicMode::PreferSharps ? EnharmonicMode::PreferFlats : EnharmonicMode::Auto);
        processor.getAnalyzer().setEnharmonicMode(next);
    });
    bind(halfBpmButton, [this]() { processor.getAnalyzer().setBpmMultiplier(0.5f); });
    bind(normalBpmButton, [this]() { processor.getAnalyzer().setBpmMultiplier(1.0f); });
    bind(doubleBpmButton, [this]() { processor.getAnalyzer().setBpmMultiplier(2.0f); });
    bind(tapTempoButton, [this]()
    {
        processor.getAnalyzer().recordTapTempo();
        tapTempoButton.setActiveState(true);
    });
    bind(clearHistoryButton, [this]()
    {
        processor.getAnalyzer().clearHistory();
        historyView.setEntries({});
    });

    bind(lockButton, [this]()
    {
        // A button labelled "Lock" only ever locks. (It used to relaunch the Copy
        // action in windowed mode, which made the same widget mean two unrelated
        // things and gave Copy a second, invisible entry point.)
        const bool next = !processor.getAnalyzer().isLocked();
        processor.getAnalyzer().setLocked(next);
        lockButton.setActiveState(next);
    });
    bind(resetButton, [this]()
    {
        processor.getAnalyzer().resetAnalysis();
        copyToClipboard({}, "Analysis Reset");
    });
    bind(pinHistoryButton, [this]()
    {
        processor.getAnalyzer().pinCurrentToHistory();
        historyView.setEntries(processor.getAnalyzer().getHistory());
        copyToClipboard({}, "Pinned to Recent Activity");
    });

    bind(modeAutoBrowserBtn, [this]() { processor.setSourceMode(AudioSourceMode::AutoBrowser); });
    bind(modeSystemBtn, [this]() { processor.setSourceMode(AudioSourceMode::SystemLoopback, {}); });
    bind(modeMixerBtn, [this]() { processor.setSourceMode(AudioSourceMode::PluginMixerInput); });
    bind(pickAppBtn, [this]() { showSourceMenu(&pickAppBtn); });

    bind(modeWindowedBtn, [this]() { processor.getAnalyzer().setAnalysisMode(AnalysisMode::WindowedConclusion); });
    bind(modeContinuousBtn, [this]() { processor.getAnalyzer().setAnalysisMode(AnalysisMode::Continuous); });
    bind(dur10sBtn, [this]() { processor.getAnalyzer().setDetectDurationSeconds(10.0f); });
    bind(dur12sBtn, [this]() { processor.getAnalyzer().setDetectDurationSeconds(12.0f); });
    bind(dur15sBtn, [this]() { processor.getAnalyzer().setDetectDurationSeconds(15.0f); });

    historyView.onCopyEntry = [this](const DetectionHistoryEntry& entry)
    {
        juce::String text = entry.keyName + " (" + entry.camelot + ")";
        if (entry.bpm > 1.0f)
            text << " - " << juce::String(juce::roundToInt(entry.bpm)) << " BPM";
        copyToClipboard(text, "Copied: " + text);
    };

    addAndMakeVisible(orbitalArtwork);
    addAndMakeVisible(beatPulseRing);
    addAndMakeVisible(chromaView);
    addAndMakeVisible(pianoView);
    addAndMakeVisible(historyView);

    // The resize limits in applyCompactMode() were dead code until this call:
    // without setResizable() the host keeps the editor at a fixed size.
    setResizable(true, true);

    compactMode = processor.isCompactMode();
    applyCompactMode(compactMode, true);
    timerCallback();
    startTimerHz(30);
}

GlassKeyAudioProcessorEditor::~GlassKeyAudioProcessorEditor()
{
    stopTimer();
    setLookAndFeel(nullptr);
}

void GlassKeyAudioProcessorEditor::triggerDetectAction()
{
    if (currentSnap.analysisMode == AnalysisMode::Continuous)
    {
        processor.getAnalyzer().setAnalysisMode(AnalysisMode::WindowedConclusion);
        processor.getAnalyzer().startDetection();
        return;
    }

    if (currentSnap.phase == DetectionPhase::WaitingForAudio)
    {
        processor.getAnalyzer().cancelDetection();
    }
    else if (currentSnap.phase == DetectionPhase::Detecting)
    {
        if (currentSnap.detectElapsedSec >= 3.0f)
            processor.getAnalyzer().concludeDetectionEarly();
        else
            processor.getAnalyzer().cancelDetection();
    }
    else
    {
        processor.getAnalyzer().startDetection();
    }
}

void GlassKeyAudioProcessorEditor::setActiveTab(ActiveTab tab)
{
    activeTab = tab;
    navStudioButton.setActiveState(tab == ActiveTab::Studio);
    navSettingsButton.setActiveState(tab == ActiveTab::Settings);
    applyCompactMode(compactMode);
}

void GlassKeyAudioProcessorEditor::updateRailLockVisibility()
{
    // In windowed mode the conclusion is already locked by finalizeWindowedConclusion(),
    // so a Lock toggle would be a no-op button. Hide it and let Reset/Pin fill the row.
    const bool showLock = !compactMode && currentSnap.analysisMode == AnalysisMode::Continuous;
    if (lockButton.isVisible() != showLock)
    {
        lockButton.setVisible(showLock);
        resized();
    }
}

void GlassKeyAudioProcessorEditor::applyCompactMode(bool compact, bool forceGeometry)
{
    const bool modeChanged = (compactMode != compact) || forceGeometry;
    compactMode = compact;
    processor.setCompactMode(compact);
    compactButton.setButtonText(compact ? "Expand" : "Mini Bar");
    compactButton.setActiveState(compact);

    const bool fullStudio = (!compact && activeTab == ActiveTab::Studio);
    const bool fullSettings = (!compact && activeTab == ActiveTab::Settings);

    navStudioButton.setVisible(!compact);
    navSettingsButton.setVisible(!compact);
    orbitalArtwork.setVisible(!compact);
    lockButton.setVisible(!compact);
    resetButton.setVisible(!compact);
    pinHistoryButton.setVisible(!compact);

    detectButton.setVisible(compact || fullStudio);
    beatPulseRing.setVisible(compact || fullStudio);
    halfBpmButton.setVisible(compact || fullStudio || fullSettings);
    doubleBpmButton.setVisible(compact || fullStudio || fullSettings);
    copyKeyBpmButton.setVisible(compact || fullStudio);

    normalBpmButton.setVisible(fullStudio || fullSettings);
    tapTempoButton.setVisible(fullStudio);
    enharmonicButton.setVisible(fullStudio || fullSettings);
    chromaView.setVisible(fullStudio);
    pianoView.setVisible(fullStudio);
    historyView.setVisible(fullStudio);
    clearHistoryButton.setVisible(fullStudio);

    modeAutoBrowserBtn.setVisible(fullSettings);
    modeSystemBtn.setVisible(fullSettings);
    modeMixerBtn.setVisible(fullSettings);
    pickAppBtn.setVisible(fullSettings);
    modeWindowedBtn.setVisible(fullSettings);
    modeContinuousBtn.setVisible(fullSettings);
    dur10sBtn.setVisible(fullSettings);
    dur12sBtn.setVisible(fullSettings);
    dur15sBtn.setVisible(fullSettings);

    if (modeChanged)
    {
        // Only touch the window geometry when the compact state actually changes,
        // so switching Studio <-> Settings no longer snaps the window back to its
        // default size.
        if (compact)
        {
            setResizeLimits(580, 128, 840, 164);
            setSize(680, 138);
        }
        else
        {
            setResizeLimits(840, 550, 1280, 840);
            setSize(940, 612);
        }
    }

    updateRailLockVisibility();
    resized();
    repaint();
}

void GlassKeyAudioProcessorEditor::copyToClipboard(const juce::String& text, const juce::String& toastMessage)
{
    if (text.isNotEmpty())
        juce::SystemClipboard::copyTextToClipboard(text);
    toastText = toastMessage;
    toastAlpha = 1.0f;
    repaint();
}

void GlassKeyAudioProcessorEditor::mouseUp(const juce::MouseEvent& event)
{
    if (!compactMode && activeTab == ActiveTab::Studio &&
        card01DropRect.contains(event.position))
    {
        showSourceMenu(this);
    }
}

void GlassKeyAudioProcessorEditor::showSourceMenu(juce::Component* target)
{
    juce::PopupMenu menu;
    const auto mode = processor.getSourceMode();
    const auto apps = processor.getCapture().getCachedApps();
    const auto devices = processor.getCapture().getCachedDevices();
    const auto curExe = processor.getCapture().getTargetExecutable();
    const auto curDev = processor.getCapture().getTargetOutputDeviceId();

    menu.addItem(1, "Auto Isolate Browser (Recommended)", true, mode == AudioSourceMode::AutoBrowser);
    menu.addSeparator();
    menu.addSectionHeader("Running Browsers & Audio Apps");

    int nextId = 100;
    std::vector<juce::String> appExes;
    if (apps.empty())
    {
        menu.addItem(99, "No active browser audio detected", false, false);
    }
    else
    {
        for (const auto& app : apps)
        {
            juce::String label;
            if (app.peakLevel > 0.0004f)
                label << "[PLAYING] ";
            else if (app.isAudioActive)
                label << "[ACTIVE] ";
            label << app.displayName;
            if (app.isBrowser)
                label << " (Browser)";

            const bool ticked = (mode == AudioSourceMode::SpecificProcess && curExe.equalsIgnoreCase(app.exeName));
            menu.addItem(nextId++, label, true, ticked);
            appExes.push_back(app.exeName);
        }
    }

    menu.addSeparator();
    menu.addItem(2, "System Loopback (All Windows Audio)", true, mode == AudioSourceMode::SystemLoopback && curDev.isEmpty());

    juce::PopupMenu deviceMenu;
    int devStartId = 500;
    std::vector<juce::String> devIds;
    for (const auto& dev : devices)
    {
        const bool ticked = (mode == AudioSourceMode::SystemLoopback && curDev == dev.id);
        deviceMenu.addItem(devStartId++, dev.name + (dev.isDefault ? " (Default)" : ""), true, ticked);
        devIds.push_back(dev.id);
    }
    if (!devices.empty())
        menu.addSubMenu("System Output Device", deviceMenu);

    menu.addSeparator();
    menu.addItem(3, "FL Studio Mixer Input (Channel Audio)", true, mode == AudioSourceMode::PluginMixerInput);

    menu.showMenuAsync(juce::PopupMenu::Options().withTargetComponent(target != nullptr ? target : &sourceStatusChip),
                       [this, appExes = std::move(appExes), devIds = std::move(devIds)](int result)
    {
        if (result == 1)
            processor.setSourceMode(AudioSourceMode::AutoBrowser);
        else if (result == 2)
            processor.setSourceMode(AudioSourceMode::SystemLoopback, {});
        else if (result == 3)
            processor.setSourceMode(AudioSourceMode::PluginMixerInput);
        else if (result >= 100 && result < 100 + static_cast<int>(appExes.size()))
            processor.setSourceMode(AudioSourceMode::SpecificProcess, appExes[static_cast<size_t>(result - 100)]);
        else if (result >= 500 && result < 500 + static_cast<int>(devIds.size()))
            processor.setSourceMode(AudioSourceMode::SystemLoopback, devIds[static_cast<size_t>(result - 500)]);
    });
}

void GlassKeyAudioProcessorEditor::timerCallback()
{
    currentCapture = processor.getCapture().getStatus();
    currentSnap = processor.getAnalyzer().getSnapshot();
    currentHostBpm = processor.getHostBpm();

    // The source label and the detection history change a handful of times per
    // minute, not 30 times a second. Refreshing them on a slow tick avoids copying
    // the whole history deque (with its juce::Strings) under a mutex every frame.
    const bool slowTick = (++ticksSinceHistoryRefresh >= 15); // ~2 Hz at 30 Hz
    if (slowTick)
    {
        ticksSinceHistoryRefresh = 0;
        processor.getAnalyzer().setCurrentSourceLabel(currentCapture.activeSourceName);
    }
    smoothedLevel = smoothedLevel * 0.72f + std::clamp(currentSnap.rmsLevel * 3.8f, 0.0f, 1.0f) * 0.28f;

    const bool live = currentCapture.hasLiveSignal || currentSnap.isAnalyzing;
    sourceStatusChip.setIndicatorColour(live ? GlassStyle::accentSage : GlassStyle::accentAmber);

    juce::String srcText = currentCapture.activeSourceName;
    if (srcText == "Waiting for Browser")
        srcText = "Auto Browser";
    else if (currentCapture.isProcessIsolated)
        srcText << " (Isolated)";

    // A failing process-loopback falls back to system loopback, which puts the
    // DAW's own audio back in the analysis - make that visible in the main view.
    if (currentCapture.usingFallbackSystemLoopback && !compactMode)
        srcText << " - includes DAW";

    sourceStatusChip.setButtonText(srcText);

    // Update primary Detect CTA label & state
    const int durInt = juce::roundToInt(currentSnap.detectDurationSec);
    if (currentSnap.analysisMode == AnalysisMode::Continuous)
    {
        detectButton.setButtonText("Switch to Detect");
    }
    else if (currentSnap.phase == DetectionPhase::WaitingForAudio)
    {
        detectButton.setButtonText("Waiting... (Cancel)");
    }
    else if (currentSnap.phase == DetectionPhase::Detecting)
    {
        if (compactMode)
            detectButton.setButtonText(juce::String(currentSnap.detectElapsedSec, 0) + "s / " + juce::String(durInt) + "s");
        else if (currentSnap.detectElapsedSec >= 3.0f)
            detectButton.setButtonText("Finish (" + juce::String(currentSnap.detectElapsedSec, 1) + "s)");
        else
            detectButton.setButtonText("Analyzing " + juce::String(currentSnap.detectElapsedSec, 1) + "s");
    }
    else if (currentSnap.phase == DetectionPhase::Concluded)
    {
        detectButton.setButtonText(compactMode ? "Re-Detect" : ("Detect Again (" + juce::String(durInt) + "s)"));
    }
    else
    {
        detectButton.setButtonText(compactMode ? "Detect" : ("Detect (" + juce::String(durInt) + "s)"));
    }

    navStudioButton.setActiveState(activeTab == ActiveTab::Studio);
    navSettingsButton.setActiveState(activeTab == ActiveTab::Settings);

    lockButton.setActiveState(currentSnap.isLocked);
    lockButton.setButtonText(currentSnap.isLocked ? "Locked" : "Lock");
    updateRailLockVisibility();

    const auto enh = processor.getAnalyzer().getEnharmonicMode();
    enharmonicButton.setButtonText(enh == EnharmonicMode::Auto ? "Auto #/b"
                                                               : (enh == EnharmonicMode::PreferSharps ? "Sharps #" : "Flats b"));

    halfBpmButton.setActiveState(currentSnap.bpmMultiplier < 0.75f);
    normalBpmButton.setActiveState(currentSnap.bpmMultiplier >= 0.75f && currentSnap.bpmMultiplier <= 1.5f);
    doubleBpmButton.setActiveState(currentSnap.bpmMultiplier > 1.5f);
    tapTempoButton.setActiveState(currentSnap.usingTapTempo);

    modeAutoBrowserBtn.setActiveState(currentCapture.requestedMode == AudioSourceMode::AutoBrowser);
    modeSystemBtn.setActiveState(currentCapture.requestedMode == AudioSourceMode::SystemLoopback);
    modeMixerBtn.setActiveState(currentCapture.requestedMode == AudioSourceMode::PluginMixerInput);

    modeWindowedBtn.setActiveState(currentSnap.analysisMode == AnalysisMode::WindowedConclusion);
    modeContinuousBtn.setActiveState(currentSnap.analysisMode == AnalysisMode::Continuous);
    dur10sBtn.setActiveState(std::abs(currentSnap.detectDurationSec - 10.0f) < 0.5f);
    dur12sBtn.setActiveState(std::abs(currentSnap.detectDurationSec - 12.0f) < 0.5f);
    dur15sBtn.setActiveState(std::abs(currentSnap.detectDurationSec - 15.0f) < 0.5f);

    beatPulseRing.updatePulse(currentSnap.beatPhase,
                              currentSnap.bpmValid && (currentSnap.isAnalyzing || currentSnap.phase == DetectionPhase::Concluded),
                              currentSnap.beatFlash,
                              GlassStyle::accentSage);

    if (!compactMode)
    {
        orbitalArtwork.updateData(currentSnap);
        if (activeTab == ActiveTab::Studio)
        {
            chromaView.updateData(currentSnap, enh);
            pianoView.updateData(currentSnap, enh);
            if (slowTick)
                historyView.setEntries(processor.getAnalyzer().getHistory());
        }
    }

    if (toastAlpha > 0.0f)
        toastAlpha = std::max(0.0f, toastAlpha - 0.04f);

    repaint();
}

void GlassKeyAudioProcessorEditor::resized()
{
    const auto total = getLocalBounds().toFloat();

    if (compactMode)
    {
        auto area = total.reduced(14.0f, 10.0f);
        auto top = area.removeFromTop(28.0f);
        top.removeFromLeft(116.0f);
        compactButton.setBounds(top.removeFromRight(66.0f).toNearestInt());
        top.removeFromRight(8.0f);
        sourceStatusChip.setBounds(top.removeFromRight(175.0f).toNearestInt());

        area.removeFromTop(8.0f);
        auto rightStrip = area.removeFromRight(298.0f).reduced(8.0f, 22.0f);
        detectButton.setBounds(rightStrip.removeFromRight(86.0f).toNearestInt());
        rightStrip.removeFromRight(6.0f);
        copyKeyBpmButton.setBounds(rightStrip.removeFromRight(52.0f).toNearestInt());
        rightStrip.removeFromRight(6.0f);
        doubleBpmButton.setBounds(rightStrip.removeFromRight(32.0f).toNearestInt());
        rightStrip.removeFromRight(4.0f);
        halfBpmButton.setBounds(rightStrip.removeFromRight(32.0f).toNearestInt());
        rightStrip.removeFromRight(8.0f);
        beatPulseRing.setBounds(rightStrip.removeFromRight(28.0f).withSizeKeepingCentre(24, 24).toNearestInt());
        return;
    }

    leftRailRect = total.withWidth(156.0f);
    rightRailRect = total.withLeft(total.getRight() - 210.0f);
    centerRect = total.withLeft(leftRailRect.getRight()).withRight(rightRailRect.getX());

    // Left rail controls
    {
        auto lr = leftRailRect.reduced(14.0f, 18.0f);
        lr.removeFromTop(72.0f);
        navStudioButton.setBounds(lr.removeFromTop(32.0f).toNearestInt());
        lr.removeFromTop(4.0f);
        navSettingsButton.setBounds(lr.removeFromTop(32.0f).toNearestInt());
        compactButton.setBounds(lr.removeFromBottom(28.0f).toNearestInt());
    }

    // Right rail controls
    {
        auto rr = rightRailRect.reduced(16.0f, 18.0f);
        const float artSide = rr.getWidth();
        orbitalArtwork.setBounds(rr.removeFromTop(artSide).toNearestInt());

        auto botBtns = rr.removeFromBottom(28.0f);
        constexpr float kGap = 5.0f;
        const int columns = lockButton.isVisible() ? 3 : 2;
        const float bw = (botBtns.getWidth() - kGap * static_cast<float>(columns - 1))
                             / static_cast<float>(columns);
        if (lockButton.isVisible())
        {
            lockButton.setBounds(botBtns.removeFromLeft(bw).toNearestInt());
            botBtns.removeFromLeft(kGap);
        }
        resetButton.setBounds(botBtns.removeFromLeft(bw).toNearestInt());
        botBtns.removeFromLeft(kGap);
        pinHistoryButton.setBounds(botBtns.toNearestInt());
    }

    // Center studio workspace
    auto c = centerRect.reduced(22.0f, 16.0f);
    topBarRect = c.removeFromTop(30.0f);
    sourceStatusChip.setBounds(topBarRect.withTrimmedLeft(topBarRect.getWidth() - 165.0f).toNearestInt());

    c.removeFromTop(10.0f);
    heroRect = c.removeFromTop(84.0f);

    if (activeTab == ActiveTab::Studio)
    {
        c.removeFromTop(8.0f);
        card01Rect = c.removeFromTop(132.0f);
        {
            auto inner = card01Rect.reduced(14.0f, 12.0f);
            auto hdr = inner.removeFromTop(26.0f);
            enharmonicButton.setBounds(hdr.removeFromRight(72.0f).reduced(0, 1).toNearestInt());
            hdr.removeFromRight(6.0f);
            copyKeyBpmButton.setBounds(hdr.removeFromRight(56.0f).reduced(0, 1).toNearestInt());

            inner.removeFromTop(8.0f);
            card01WellRect = inner.removeFromTop(42.0f);
            auto well = card01WellRect.reduced(6.0f, 5.0f);
            detectButton.setBounds(well.removeFromRight(136.0f).toNearestInt());
            well.removeFromRight(8.0f);
            tapTempoButton.setBounds(well.removeFromRight(38.0f).toNearestInt());
            well.removeFromRight(4.0f);
            doubleBpmButton.setBounds(well.removeFromRight(30.0f).toNearestInt());
            well.removeFromRight(4.0f);
            normalBpmButton.setBounds(well.removeFromRight(30.0f).toNearestInt());
            well.removeFromRight(4.0f);
            halfBpmButton.setBounds(well.removeFromRight(30.0f).toNearestInt());
            well.removeFromRight(6.0f);
            beatPulseRing.setBounds(well.removeFromRight(26.0f).withSizeKeepingCentre(24, 24).toNearestInt());

            inner.removeFromTop(8.0f);
            card01DropRect = inner;
            levelBarRect = card01DropRect.withTrimmedLeft(card01DropRect.getWidth() - 104.0f).reduced(10.0f, 9.0f);
        }

        c.removeFromTop(12.0f);
        card02Rect = c.removeFromTop(168.0f);
        {
            auto inner = card02Rect.reduced(14.0f, 12.0f);
            auto rightArt = inner.removeFromRight(inner.getWidth() * 0.42f);
            chromaView.setBounds(rightArt.toNearestInt());

            inner.removeFromRight(14.0f);
            auto pianoArea = inner.removeFromBottom(66.0f);
            pianoView.setBounds(pianoArea.toNearestInt());
        }

        c.removeFromTop(12.0f);
        historySectionRect = c;
        {
            auto hTop = historySectionRect.withHeight(28.0f);
            clearHistoryButton.setBounds(hTop.removeFromRight(62.0f).reduced(0, 2).toNearestInt());
            historyView.setBounds(historySectionRect.withTrimmedTop(34.0f).toNearestInt());
        }
    }
    else
    {
        c.removeFromTop(12.0f);
        card01Rect = c.removeFromTop(156.0f);
        {
            auto inner = card01Rect.reduced(16.0f, 14.0f);
            inner.removeFromTop(42.0f);
            auto row = inner.removeFromTop(34.0f);
            const float bw = (row.getWidth() - 16.0f) / 3.0f;
            modeAutoBrowserBtn.setBounds(row.removeFromLeft(bw).toNearestInt());
            row.removeFromLeft(8.0f);
            modeSystemBtn.setBounds(row.removeFromLeft(bw).toNearestInt());
            row.removeFromLeft(8.0f);
            modeMixerBtn.setBounds(row.toNearestInt());

            inner.removeFromTop(12.0f);
            pickAppBtn.setBounds(inner.removeFromTop(32.0f).removeFromLeft(210.0f).toNearestInt());
        }

        c.removeFromTop(14.0f);
        card02Rect = c.removeFromTop(182.0f);
        {
            auto inner = card02Rect.reduced(16.0f, 14.0f);
            inner.removeFromTop(42.0f);

            auto modeRow = inner.removeFromTop(32.0f);
            modeWindowedBtn.setBounds(modeRow.removeFromLeft(142.0f).toNearestInt());
            modeRow.removeFromLeft(8.0f);
            modeContinuousBtn.setBounds(modeRow.removeFromLeft(132.0f).toNearestInt());
            modeRow.removeFromLeft(14.0f);
            dur10sBtn.setBounds(modeRow.removeFromLeft(44.0f).toNearestInt());
            modeRow.removeFromLeft(6.0f);
            dur12sBtn.setBounds(modeRow.removeFromLeft(44.0f).toNearestInt());
            modeRow.removeFromLeft(6.0f);
            dur15sBtn.setBounds(modeRow.removeFromLeft(44.0f).toNearestInt());

            inner.removeFromTop(14.0f);
            auto row = inner.removeFromTop(30.0f);
            enharmonicButton.setBounds(row.removeFromLeft(96.0f).toNearestInt());
            row.removeFromLeft(10.0f);
            halfBpmButton.setBounds(row.removeFromLeft(42.0f).toNearestInt());
            row.removeFromLeft(6.0f);
            normalBpmButton.setBounds(row.removeFromLeft(42.0f).toNearestInt());
            row.removeFromLeft(6.0f);
            doubleBpmButton.setBounds(row.removeFromLeft(42.0f).toNearestInt());
        }
    }
}

void GlassKeyAudioProcessorEditor::paintLeftRail(juce::Graphics& g)
{
    g.setColour(GlassStyle::bgRail);
    g.fillRect(leftRailRect);

    g.setColour(GlassStyle::hairline);
    g.drawLine(leftRailRect.getRight(), 0.0f, leftRailRect.getRight(), static_cast<float>(getHeight()), 1.0f);

    auto lr = leftRailRect.reduced(16.0f, 20.0f);
    auto brandRow = lr.removeFromTop(26.0f);
    GlassStyle::drawStarburst(g, { brandRow.getX() + 7.0f, brandRow.getCentreY() }, 6.0f, GlassStyle::accentSage, 1.4f);

    g.setColour(GlassStyle::textPrimary);
    g.setFont(GlassStyle::serifFont(18.0f, true, false));
    g.drawText("glasskey", brandRow.withTrimmedLeft(20.0f), juce::Justification::centredLeft, false);

    lr.removeFromTop(24.0f);
    GlassStyle::drawTrackedMicroText(g, "WORKSPACE", lr.removeFromTop(16.0f), GlassStyle::textMuted, 9.0f, 1.6f);

    auto footer = leftRailRect.reduced(16.0f, 18.0f).removeFromBottom(86.0f).removeFromTop(48.0f);
    g.setColour(GlassStyle::textSecondary);
    g.setFont(GlassStyle::uiFont(10.5f, false));
    g.drawText("by Rudra Balpande", footer.removeFromTop(16.0f), juce::Justification::centredLeft, true);

    g.setColour(GlassStyle::textMuted);
    g.setFont(GlassStyle::monoFont(9.5f, false));
    const juce::String rateInfo = juce::String(currentCapture.sampleRateHz / 1000.0, 1) + " kHz  |  " +
                                  juce::String(juce::roundToInt(currentSnap.tuningHz)) + " Hz";
    g.drawText(rateInfo, footer, juce::Justification::centredLeft, false);
}

void GlassKeyAudioProcessorEditor::paintRightColumn(juce::Graphics& g)
{
    g.setColour(GlassStyle::bgRail);
    g.fillRect(rightRailRect);

    g.setColour(GlassStyle::hairline);
    g.drawLine(rightRailRect.getX(), 0.0f, rightRailRect.getX(), static_cast<float>(getHeight()), 1.0f);

    auto rr = rightRailRect.reduced(16.0f, 18.0f);
    rr.removeFromTop(rr.getWidth() + 18.0f);

    const bool concluded = (currentSnap.analysisMode == AnalysisMode::WindowedConclusion &&
                            currentSnap.phase == DetectionPhase::Concluded);
    const bool scanning = (currentSnap.analysisMode == AnalysisMode::WindowedConclusion &&
                           currentSnap.phase == DetectionPhase::Detecting);

    GlassStyle::drawTrackedMicroText(g,
                                     concluded ? "CONCLUSION" : (scanning ? "ANALYZING" : "IN YOUR SESSION"),
                                     rr.removeFromTop(16.0f),
                                     concluded ? GlassStyle::accentSage : GlassStyle::textMuted,
                                     9.0f, 1.6f);
    rr.removeFromTop(4.0f);

    juce::String line1 = "One sound.";
    juce::String line2 = "Click Detect.";
    if (concluded || (currentSnap.keyValid && currentSnap.analysisMode == AnalysisMode::Continuous))
    {
        line1 = currentSnap.keyValid ? (currentSnap.keyName + ".") : "No clear key.";
        line2 = currentSnap.bpmValid ? (juce::String(juce::roundToInt(currentSnap.displayBpm)) + " BPM.") : "No steady pulse.";
    }
    else if (scanning)
    {
        line1 = "Scanning " + juce::String(juce::roundToInt(currentSnap.detectProgress * 100.0f)) + "%.";
        line2 = currentSnap.keyValid ? ("~" + currentSnap.keyShortName + " / " + juce::String(juce::roundToInt(currentSnap.displayBpm)) + " BPM")
                                     : (juce::String(currentSnap.detectElapsedSec, 1) + "s of " +
                                        juce::String(juce::roundToInt(currentSnap.detectDurationSec)) + "s");
    }
    else if (currentSnap.phase == DetectionPhase::WaitingForAudio)
    {
        line1 = "Waiting.";
        line2 = "Play audio now.";
    }

    g.setColour(GlassStyle::textPrimary);
    g.setFont(GlassStyle::serifFont(19.0f, true, false));
    g.drawFittedText(line1, rr.removeFromTop(23.0f).toNearestInt(), juce::Justification::centredLeft, 1);

    g.setFont(GlassStyle::serifFont(18.5f, false, true));
    g.drawFittedText(line2, rr.removeFromTop(23.0f).toNearestInt(), juce::Justification::centredLeft, 1);

    rr.removeFromTop(14.0f);
    g.setColour(GlassStyle::hairline);
    g.drawLine(rr.getX(), rr.getY(), rr.getRight(), rr.getY(), 1.0f);
    rr.removeFromTop(12.0f);

    auto drawDetailRow = [&](const juce::String& label, const juce::String& val, juce::Colour valCol = GlassStyle::textSecondary)
    {
        auto row = rr.removeFromTop(19.0f);
        g.setColour(GlassStyle::textMuted);
        g.setFont(GlassStyle::uiFont(10.5f, false));
        g.drawText(label, row.removeFromLeft(66.0f), juce::Justification::centredLeft, false);

        g.setColour(valCol);
        g.setFont(GlassStyle::monoFont(10.5f, false));
        g.drawFittedText(val, row.toNearestInt(), juce::Justification::centredRight, 1);
    };

    drawDetailRow("Relative", currentSnap.keyValid ? (currentSnap.relativeKeyName + " (" + currentSnap.relativeCamelot + ")") : "--");
    drawDetailRow("Runner-up", currentSnap.keyValid ? currentSnap.runnerUpKeyName : "--");
    drawDetailRow("Confidence", (currentSnap.keyValid || currentSnap.bpmValid)
                                    ? (juce::String(juce::roundToInt(currentSnap.keyConfidence)) + "% / " +
                                       juce::String(juce::roundToInt(currentSnap.bpmConfidence)) + "%")
                                    : "--");

    if (currentHostBpm > 10.0)
    {
        // Compare unrounded tempos: displayBpm is an integer, so comparing two
        // rounded integers can only ever report "equal" or "off by >= 1".
        const bool matched = currentSnap.bpmValid && std::abs(currentSnap.rawBpm - currentHostBpm) <= 0.5;
        drawDetailRow("FL Tempo",
                      juce::String(juce::roundToInt(currentHostBpm)) + (matched ? " MATCH" : ""),
                      matched ? GlassStyle::accentSage : GlassStyle::textSecondary);
    }
    else
    {
        const juce::String statusStr = concluded ? "Concluded"
                                                 : (scanning ? "Scanning"
                                                             : (currentSnap.phase == DetectionPhase::WaitingForAudio ? "Waiting" : "Ready"));
        drawDetailRow("Status", statusStr, (concluded || scanning) ? GlassStyle::accentSage : GlassStyle::textSecondary);
    }
}

void GlassKeyAudioProcessorEditor::paintStudioPage(juce::Graphics& g)
{
    GlassStyle::drawTrackedMicroText(g, "STUDIO  /  LIVE MONITOR",
                                     topBarRect.withTrimmedRight(175.0f),
                                     GlassStyle::textMuted, 9.5f, 1.5f);

    const bool concluded = (currentSnap.analysisMode == AnalysisMode::WindowedConclusion &&
                            currentSnap.phase == DetectionPhase::Concluded);
    const bool scanning = (currentSnap.analysisMode == AnalysisMode::WindowedConclusion &&
                           currentSnap.phase == DetectionPhase::Detecting);
    const bool waiting = (currentSnap.analysisMode == AnalysisMode::WindowedConclusion &&
                          currentSnap.phase == DetectionPhase::WaitingForAudio);

    // Editorial Hero (Georgia serif upright + italic)
    {
        auto h = heroRect;
        auto tag = h.removeFromTop(16.0f);
        GlassStyle::drawStarburst(g, { tag.getX() + 5.0f, tag.getCentreY() }, 4.2f,
                                  concluded ? GlassStyle::accentSage : (scanning ? GlassStyle::accentAmber : GlassStyle::accentSage), 1.2f);

        juce::String tagText;
        if (concluded)
            tagText = "CONCLUSION  |  LOCKED FROM " + juce::String(juce::roundToInt(currentSnap.detectDurationSec)) + "S ANALYSIS";
        else if (scanning)
            tagText = "ANALYZING AUDIO  |  " + juce::String(currentSnap.detectElapsedSec, 1) + "S / " +
                      juce::String(juce::roundToInt(currentSnap.detectDurationSec)) + "S";
        else if (waiting)
            tagText = "WAITING FOR AUDIO  |  PLAY SOUND IN BROWSER";
        else if (currentSnap.analysisMode == AnalysisMode::Continuous)
            tagText = "CONTINUOUS LIVE HARMONIC ENGINE";
        else
            tagText = "READY  |  " + juce::String(juce::roundToInt(currentSnap.detectDurationSec)) + "S CONCLUSION WINDOW";

        GlassStyle::drawTrackedMicroText(g, tagText,
                                         tag.withTrimmedLeft(15.0f),
                                         concluded ? GlassStyle::accentSage : GlassStyle::textMuted,
                                         9.0f, 1.5f);

        h.removeFromTop(4.0f);
        if (currentSnap.keyValid && (concluded || scanning || currentSnap.analysisMode == AnalysisMode::Continuous))
        {
            auto titleLine = h.removeFromTop(38.0f);
            const auto sp = currentSnap.keyName.indexOfChar(' ');
            const juce::String rootPart = sp > 0 ? currentSnap.keyName.substring(0, sp) : currentSnap.keyName;
            const juce::String modePart = sp > 0 ? currentSnap.keyName.substring(sp) : "";

            const auto boldFont = GlassStyle::serifFont(32.0f, true, false);
            const auto italicFont = GlassStyle::serifFont(32.0f, false, true);
            const float rootW = juce::GlyphArrangement::getStringWidth(boldFont, rootPart);
            const float modeW = juce::GlyphArrangement::getStringWidth(italicFont, modePart);

            g.setColour(scanning ? GlassStyle::textSecondary : GlassStyle::textPrimary);
            g.setFont(boldFont);
            g.drawText(rootPart, titleLine.withWidth(rootW + 4.0f), juce::Justification::centredLeft, false);

            g.setFont(italicFont);
            g.drawText(modePart, titleLine.withTrimmedLeft(rootW + 2.0f).withWidth(modeW + 6.0f),
                       juce::Justification::centredLeft, false);

            const auto camPill = juce::Rectangle<float>(titleLine.getX() + rootW + modeW + 16.0f,
                                                        titleLine.getCentreY() - 11.0f,
                                                        46.0f, 22.0f);
            g.setColour(GlassStyle::accentSage.withAlpha(concluded ? 0.24f : 0.14f));
            g.fillRoundedRectangle(camPill, 11.0f);
            g.setColour(GlassStyle::hairlineSage);
            g.drawRoundedRectangle(camPill, 11.0f, 1.0f);
            g.setColour(GlassStyle::accentSage);
            g.setFont(GlassStyle::monoFont(11.5f, true));
            g.drawText(currentSnap.camelot, camPill, juce::Justification::centred, false);

            if (concluded)
            {
                const auto badge = juce::Rectangle<float>(camPill.getRight() + 8.0f, camPill.getY() + 1.0f, 88.0f, 20.0f);
                g.setColour(GlassStyle::accentSage.withAlpha(0.14f));
                g.fillRoundedRectangle(badge, 10.0f);
                g.setColour(GlassStyle::accentSage);
                g.setFont(GlassStyle::monoFont(9.5f, true));
                g.drawText("FINAL RESULT", badge, juce::Justification::centred, false);
            }
        }
        else if (scanning || waiting)
        {
            g.setColour(GlassStyle::textPrimary);
            g.setFont(GlassStyle::serifFont(27.0f, true, false));
            g.drawText(waiting ? "Waiting for sound..." : "Listening to phrase...",
                       h.removeFromTop(34.0f), juce::Justification::centredLeft, false);
        }
        else
        {
            auto titleLine = h.removeFromTop(34.0f);
            const auto boldFont = GlassStyle::serifFont(28.0f, true, false);
            const auto italicFont = GlassStyle::serifFont(28.0f, false, true);
            const juce::String p1 = "Press Detect ";
            const juce::String p2 = "for a clear conclusion.";
            const float w1 = juce::GlyphArrangement::getStringWidth(boldFont, p1);
            g.setColour(GlassStyle::textPrimary);
            g.setFont(boldFont);
            g.drawText(p1, titleLine.withWidth(w1 + 4.0f), juce::Justification::centredLeft, false);
            g.setFont(italicFont);
            g.drawText(p2, titleLine.withTrimmedLeft(w1), juce::Justification::centredLeft, false);
        }

        g.setColour(GlassStyle::textSecondary);
        g.setFont(GlassStyle::uiFont(11.5f, false));
        juce::String sub;
        if (concluded)
        {
            sub = "Tuning A4 = " + juce::String(currentSnap.tuningHz, 1) + " Hz   |   Key " +
                  juce::String(juce::roundToInt(currentSnap.keyConfidence)) + "%   |   Tempo " +
                  juce::String(juce::roundToInt(currentSnap.bpmConfidence)) + "%   |   Locked";
        }
        else if (scanning)
        {
            sub = "Sampling browser audio across " + juce::String(juce::roundToInt(currentSnap.detectDurationSec)) +
                  "s to lock an accurate key & tempo conclusion...";
        }
        else if (currentCapture.hasLiveSignal)
        {
            sub = "Live signal detected from " + currentCapture.activeSourceName +
                  " — click Detect (" + juce::String(juce::roundToInt(currentSnap.detectDurationSec)) + "s) to analyze.";
        }
        else
        {
            sub = "Play a track in Chrome, Edge, Firefox, or Brave, then click Detect (" +
                  juce::String(juce::roundToInt(currentSnap.detectDurationSec)) + "s).";
        }
        g.drawText(sub, h, juce::Justification::centredLeft, true);
    }

    // Card 01: Tempo & Capture
    GlassStyle::drawGlassPanel(g, card01Rect, 12.0f, GlassStyle::accentSage, concluded ? 0.045f : 0.025f);
    {
        auto inner = card01Rect.reduced(14.0f, 12.0f);
        auto hdr = inner.removeFromTop(26.0f);
        GlassStyle::drawNumberBadge(g, hdr.removeFromLeft(24.0f).withSizeKeepingCentre(22.0f, 22.0f), "01");
        hdr.removeFromLeft(10.0f);

        auto titleCol = hdr.withTrimmedRight(142.0f);
        g.setColour(GlassStyle::textPrimary);
        g.setFont(GlassStyle::uiFont(13.0f, true));
        g.drawText("Tempo & Capture", titleCol.removeFromTop(15.0f), juce::Justification::centredLeft, false);
        g.setColour(GlassStyle::textMuted);
        g.setFont(GlassStyle::uiFont(10.5f, false));
        g.drawText(currentCapture.activeSourceName + "  |  " + currentCapture.detailMessage,
                   titleCol, juce::Justification::centredLeft, true);

        // Recessed BPM well + progress bar along bottom edge when scanning
        g.setColour(GlassStyle::bgInputWell);
        g.fillRoundedRectangle(card01WellRect, 8.0f);
        g.setColour(concluded ? GlassStyle::hairlineSage : GlassStyle::hairline);
        g.drawRoundedRectangle(card01WellRect, 8.0f, 1.0f);

        if (scanning && currentSnap.detectProgress > 0.0f)
        {
            const auto barArea = card01WellRect.reduced(2.0f, 0.0f).removeFromBottom(3.0f);
            g.setColour(GlassStyle::accentSage.withAlpha(0.85f));
            g.fillRoundedRectangle(barArea.withWidth(barArea.getWidth() * currentSnap.detectProgress), 1.5f);
        }

        auto bpmTextArea = card01WellRect.reduced(12.0f, 4.0f).withTrimmedRight(330.0f);
        g.setColour(currentSnap.bpmValid ? GlassStyle::textPrimary : GlassStyle::textSecondary);
        g.setFont(GlassStyle::serifFont(20.5f, true, false));
        const juce::String bpmReadout = currentSnap.bpmValid
                                            ? (juce::String(juce::roundToInt(currentSnap.displayBpm)) + " BPM")
                                            : "-- BPM";
        g.drawFittedText(bpmReadout, bpmTextArea.toNearestInt(), juce::Justification::centredLeft, 1);

        // Lower source picker bar
        g.setColour(GlassStyle::bgInputWell.withAlpha(0.55f));
        g.fillRoundedRectangle(card01DropRect, 7.0f);
        g.setColour(GlassStyle::hairline);
        g.drawRoundedRectangle(card01DropRect, 7.0f, 1.0f);

        g.setColour(GlassStyle::textMuted);
        g.setFont(GlassStyle::uiFont(10.5f, false));
        const juce::String dropText = "Click here to switch browser, Windows device, or FL Mixer input";
        g.drawText(dropText, card01DropRect.reduced(12.0f, 0.0f).withTrimmedRight(115.0f),
                   juce::Justification::centredLeft, true);

        if (!levelBarRect.isEmpty())
        {
            g.setColour(juce::Colours::white.withAlpha(0.08f));
            g.fillRoundedRectangle(levelBarRect, 3.0f);
            if (smoothedLevel > 0.01f)
            {
                g.setColour(GlassStyle::accentSage.withAlpha(0.85f));
                g.fillRoundedRectangle(levelBarRect.withWidth(levelBarRect.getWidth() * smoothedLevel), 3.0f);
            }
        }
    }

    // Card 02: Harmonic Scale, Chords & Split Chroma Panel
    GlassStyle::drawGlassPanel(g, card02Rect, 12.0f, GlassStyle::accentSage, 0.025f);
    {
        auto inner = card02Rect.reduced(14.0f, 12.0f);
        auto leftPane = inner.withWidth(inner.getWidth() * 0.56f);

        auto hdr = leftPane.removeFromTop(28.0f);
        GlassStyle::drawNumberBadge(g, hdr.removeFromLeft(24.0f).withSizeKeepingCentre(22.0f, 22.0f), "02");
        hdr.removeFromLeft(10.0f);
        g.setColour(GlassStyle::textPrimary);
        g.setFont(GlassStyle::uiFont(13.0f, true));
        g.drawText("Scale & Harmonics", hdr.removeFromTop(15.0f), juce::Justification::centredLeft, false);
        g.setColour(GlassStyle::textMuted);
        g.setFont(GlassStyle::uiFont(10.5f, false));
        g.drawText("Live chord detection & 2-octave scale guide", hdr, juce::Justification::centredLeft, true);

        leftPane.removeFromTop(8.0f);
        auto chipsRow = leftPane.removeFromTop(24.0f);

        auto drawChip = [&](const juce::String& num, const juce::String& label, bool active)
        {
            const float w = 86.0f;
            const auto chip = chipsRow.removeFromLeft(w);
            chipsRow.removeFromLeft(6.0f);

            g.setColour(active ? juce::Colour(0xFF1F2720) : juce::Colour(0xFF171C18));
            g.fillRoundedRectangle(chip, chip.getHeight() * 0.5f);
            g.setColour(active ? GlassStyle::hairlineSage : GlassStyle::hairline);
            g.drawRoundedRectangle(chip, chip.getHeight() * 0.5f, 1.0f);

            g.setColour(GlassStyle::textMuted);
            g.setFont(GlassStyle::monoFont(9.5f, true));
            g.drawText(num, chip.withWidth(24.0f).withTrimmedLeft(6.0f), juce::Justification::centredLeft, false);

            g.setColour(active ? GlassStyle::accentSage : GlassStyle::textSecondary);
            g.setFont(GlassStyle::uiFont(10.5f, active));
            g.drawFittedText(label, chip.withTrimmedLeft(24.0f).withTrimmedRight(6.0f).toNearestInt(),
                             juce::Justification::centredLeft, 1);
        };

        const bool useFlats = currentSnap.keyValid
                                  ? MusicalTheory::shouldUseFlatsForKey(currentSnap.pitchClass, currentSnap.isMinor, processor.getAnalyzer().getEnharmonicMode())
                                  : false;
        drawChip("01", currentSnap.chordName.isNotEmpty() ? currentSnap.chordName : "No chord", currentSnap.chordName.isNotEmpty());
        drawChip("02", currentSnap.bassPitchClass >= 0 ? ("Bass " + MusicalTheory::noteName(currentSnap.bassPitchClass, useFlats)) : "Bass --",
                 currentSnap.bassPitchClass >= 0);
        drawChip("03", juce::String(juce::roundToInt(currentSnap.tuningHz)) + " Hz", currentSnap.keyValid);
    }

    // Recent Activity header
    {
        auto h = historySectionRect.withHeight(30.0f);
        GlassStyle::drawTrackedMicroText(g, "RECENT ACTIVITY", h.removeFromTop(12.0f), GlassStyle::textMuted, 8.5f, 1.5f);
        g.setColour(GlassStyle::textPrimary);
        g.setFont(GlassStyle::serifFont(16.0f, true, false));
        g.drawText("Your detections", h, juce::Justification::centredLeft, false);
    }
}

void GlassKeyAudioProcessorEditor::paintSettingsPage(juce::Graphics& g)
{
    GlassStyle::drawTrackedMicroText(g, "SETTINGS  /  AUDIO CAPTURE",
                                     topBarRect.withTrimmedRight(175.0f),
                                     GlassStyle::textMuted, 9.5f, 1.5f);

    auto h = heroRect;
    auto tag = h.removeFromTop(16.0f);
    GlassStyle::drawStarburst(g, { tag.getX() + 5.0f, tag.getCentreY() }, 4.2f, GlassStyle::accentSage, 1.2f);
    GlassStyle::drawTrackedMicroText(g, "CAPTURE ROUTING & ENGINE", tag.withTrimmedLeft(15.0f), GlassStyle::textMuted, 9.0f, 1.6f);
    h.removeFromTop(4.0f);
    g.setColour(GlassStyle::textPrimary);
    g.setFont(GlassStyle::serifFont(28.0f, true, false));
    g.drawText("Audio input & analysis", h.removeFromTop(34.0f), juce::Justification::centredLeft, false);
    g.setColour(GlassStyle::textSecondary);
    g.setFont(GlassStyle::uiFont(11.5f, false));
    g.drawText("Configure browser isolation, conclusion window (10-15s), and display preferences.",
               h, juce::Justification::centredLeft, true);

    GlassStyle::drawGlassPanel(g, card01Rect, 12.0f, GlassStyle::accentSage, 0.025f);
    {
        auto inner = card01Rect.reduced(16.0f, 14.0f);
        auto hdr = inner.removeFromTop(26.0f);
        GlassStyle::drawNumberBadge(g, hdr.removeFromLeft(24.0f).withSizeKeepingCentre(22.0f, 22.0f), "01");
        hdr.removeFromLeft(10.0f);
        g.setColour(GlassStyle::textPrimary);
        g.setFont(GlassStyle::uiFont(13.0f, true));
        g.drawText("Capture Source Mode", hdr.removeFromTop(15.0f), juce::Justification::centredLeft, false);
        g.setColour(GlassStyle::textMuted);
        g.setFont(GlassStyle::uiFont(10.5f, false));
        juce::String captureDetail = "Active: " + currentCapture.activeSourceName
                                     + " (" + currentCapture.detailMessage + ")";
        if (currentCapture.droppedSamples > 0)
            captureDetail << "  |  "
                          << juce::String(static_cast<juce::int64>(currentCapture.droppedSamples))
                          << " samples dropped - analysis is behind real audio";
        g.drawText(captureDetail, hdr, juce::Justification::centredLeft, true);
    }

    GlassStyle::drawGlassPanel(g, card02Rect, 12.0f, GlassStyle::accentSage, 0.025f);
    {
        auto inner = card02Rect.reduced(16.0f, 14.0f);
        auto hdr = inner.removeFromTop(26.0f);
        GlassStyle::drawNumberBadge(g, hdr.removeFromLeft(24.0f).withSizeKeepingCentre(22.0f, 22.0f), "02");
        hdr.removeFromLeft(10.0f);
        g.setColour(GlassStyle::textPrimary);
        g.setFont(GlassStyle::uiFont(13.0f, true));
        g.drawText("Detection Window & Notation", hdr.removeFromTop(15.0f), juce::Justification::centredLeft, false);
        g.setColour(GlassStyle::textMuted);
        g.setFont(GlassStyle::uiFont(10.5f, false));
        g.drawText("Pick 10s, 12s, or 15s conclusion window (or continuous live) and sharp/flat spelling.",
                   hdr, juce::Justification::centredLeft, true);
    }

    auto aboutCard = card02Rect.withY(card02Rect.getBottom() + 14.0f).withHeight(64.0f);
    GlassStyle::drawGlassPanel(g, aboutCard, 12.0f, GlassStyle::accentSage, 0.02f);
    {
        auto inner = aboutCard.reduced(16.0f, 12.0f);
        GlassStyle::drawTrackedMicroText(g, "ABOUT GLASSKEY", inner.removeFromTop(14.0f), GlassStyle::textMuted, 8.5f, 1.5f);
        g.setColour(GlassStyle::textPrimary);
        g.setFont(GlassStyle::uiFont(12.0f, true));
        g.drawText(juce::String("GlassKey v") + GLASSKEY_VERSION_STRING + "  -  Created by Rudra Balpande", inner.removeFromTop(16.0f), juce::Justification::centredLeft, true);
        g.setColour(GlassStyle::textMuted);
        g.setFont(GlassStyle::uiFont(10.0f, false));
        g.drawText("Licensed under GNU AGPLv3 / GPLv3  |  VST3 & Standalone for Windows", inner, juce::Justification::centredLeft, true);
    }
}

void GlassKeyAudioProcessorEditor::paintCompactLayout(juce::Graphics& g)
{
    g.fillAll(GlassStyle::bgObsidian);

    auto area = getLocalBounds().toFloat().reduced(14.0f, 10.0f);
    auto top = area.removeFromTop(28.0f);
    GlassStyle::drawStarburst(g, { top.getX() + 7.0f, top.getCentreY() }, 5.5f, GlassStyle::accentSage, 1.3f);
    g.setColour(GlassStyle::textPrimary);
    g.setFont(GlassStyle::serifFont(16.0f, true, false));
    g.drawText("glasskey", top.withTrimmedLeft(18.0f).removeFromLeft(90.0f), juce::Justification::centredLeft, false);

    area.removeFromTop(8.0f);
    GlassStyle::drawGlassPanel(g, area, 12.0f, GlassStyle::accentSage, 0.04f);

    if (currentSnap.phase == DetectionPhase::Detecting && currentSnap.detectProgress > 0.0f)
    {
        const auto bar = area.reduced(4.0f, 0.0f).removeFromBottom(2.5f);
        g.setColour(GlassStyle::accentSage.withAlpha(0.85f));
        g.fillRoundedRectangle(bar.withWidth(bar.getWidth() * currentSnap.detectProgress), 1.25f);
    }

    auto inner = area.reduced(14.0f, 10.0f).withTrimmedRight(300.0f);

    const auto camRect = inner.removeFromLeft(42.0f).withSizeKeepingCentre(38.0f, 26.0f);
    g.setColour(GlassStyle::accentSage.withAlpha(currentSnap.keyValid ? 0.20f : 0.07f));
    g.fillRoundedRectangle(camRect, 7.0f);
    g.setColour(currentSnap.keyValid ? GlassStyle::accentSage : GlassStyle::textMuted);
    g.setFont(GlassStyle::monoFont(12.0f, true));
    g.drawText(currentSnap.keyValid ? currentSnap.camelot : "--", camRect, juce::Justification::centred, false);

    inner.removeFromLeft(12.0f);
    auto keyBox = inner.removeFromLeft(142.0f);
    g.setColour(GlassStyle::textPrimary);
    g.setFont(GlassStyle::serifFont(20.0f, true, false));
    const juce::String keyDisplay = currentSnap.keyValid
                                        ? currentSnap.keyName
                                        : (currentSnap.phase == DetectionPhase::Detecting ? "Analyzing..." : "Click Detect");
    g.drawFittedText(keyDisplay,
                     keyBox.removeFromTop(28.0f).toNearestInt(),
                     juce::Justification::centredLeft, 1);

    g.setColour(GlassStyle::textSecondary);
    g.setFont(GlassStyle::uiFont(10.5f, false));
    juce::String subInfo = "Ready (" + juce::String(juce::roundToInt(currentSnap.detectDurationSec)) + "s)";
    if (currentSnap.phase == DetectionPhase::Concluded && currentSnap.keyValid)
        subInfo = "Conclusion  |  Rel " + currentSnap.relativeKeyName;
    else if (currentSnap.phase == DetectionPhase::Detecting)
        subInfo = "Scanning " + juce::String(currentSnap.detectElapsedSec, 1) + "s / " +
                  juce::String(juce::roundToInt(currentSnap.detectDurationSec)) + "s";
    else if (currentSnap.chordName.isNotEmpty())
        subInfo = "Chord " + currentSnap.chordName;
    g.drawText(subInfo, keyBox, juce::Justification::centredLeft, true);

    g.setColour(GlassStyle::hairline);
    g.drawLine(inner.getX() + 4.0f, area.getY() + 14.0f, inner.getX() + 4.0f, area.getBottom() - 14.0f, 1.0f);
    inner.removeFromLeft(14.0f);

    g.setColour(GlassStyle::textPrimary);
    g.setFont(GlassStyle::serifFont(20.0f, true, false));
    g.drawFittedText(currentSnap.bpmValid ? (juce::String(juce::roundToInt(currentSnap.displayBpm)) + " BPM") : "-- BPM",
                     inner.toNearestInt(), juce::Justification::centredLeft, 1);
}

void GlassKeyAudioProcessorEditor::paint(juce::Graphics& g)
{
    if (compactMode)
    {
        paintCompactLayout(g);
    }
    else
    {
        g.fillAll(GlassStyle::bgObsidian);

        const auto cTop = centerRect.getCentreX();
        juce::ColourGradient centerHaze(GlassStyle::accentSage.withAlpha(0.055f), { cTop, 95.0f },
                                        GlassStyle::accentSage.withAlpha(0.0f), { cTop + 260.0f, 95.0f }, true);
        g.setGradientFill(centerHaze);
        g.fillRect(centerRect);

        paintLeftRail(g);
        paintRightColumn(g);

        if (activeTab == ActiveTab::Studio)
            paintStudioPage(g);
        else
            paintSettingsPage(g);
    }

    if (toastAlpha > 0.01f && toastText.isNotEmpty())
    {
        const auto toastArea = juce::Rectangle<float>(290.0f, 28.0f)
                                   .withCentre({ getWidth() * 0.5f, static_cast<float>(getHeight()) - 24.0f });
        g.setColour(juce::Colour(0xEE141915).withAlpha(toastAlpha));
        g.fillRoundedRectangle(toastArea, 14.0f);
        g.setColour(GlassStyle::hairlineSage.withAlpha(toastAlpha));
        g.drawRoundedRectangle(toastArea, 14.0f, 1.0f);
        g.setColour(GlassStyle::textPrimary.withAlpha(toastAlpha));
        g.setFont(GlassStyle::uiFont(11.0f, true));
        g.drawText(toastText, toastArea, juce::Justification::centred, true);
    }
}

} // namespace glasskey
