#include "GlassComponents.h"
#include <algorithm>
#include <cmath>

namespace glasskey
{

GlassPillButton::GlassPillButton(const juce::String& text, Style buttonStyle, juce::Colour accentColour)
    : juce::Button(text), style(buttonStyle), accent(accentColour)
{
    setMouseCursor(juce::MouseCursor::PointingHandCursor);
}

void GlassPillButton::setStyle(Style s)
{
    if (style != s)
    {
        style = s;
        repaint();
    }
}

void GlassPillButton::setAccentColour(juce::Colour c)
{
    if (accent != c)
    {
        accent = c;
        repaint();
    }
}

void GlassPillButton::setActiveState(bool shouldBeActive)
{
    if (active != shouldBeActive)
    {
        active = shouldBeActive;
        repaint();
    }
}

void GlassPillButton::setIndicatorColour(juce::Colour c)
{
    if (indicatorColour != c)
    {
        indicatorColour = c;
        repaint();
    }
}

void GlassPillButton::paintButton(juce::Graphics& g, bool isMouseOverButton, bool isButtonDown)
{
    auto bounds = getLocalBounds().toFloat().reduced(0.5f);
    if (isButtonDown)
        bounds = bounds.reduced(0.8f);

    const bool on = active || getToggleState();

    if (style == Style::SolidSageCta)
    {
        GlassStyle::drawGlassPill(g, bounds, accent, true, isMouseOverButton, true);
        g.setColour(GlassStyle::textOnSage);
        g.setFont(GlassStyle::uiFont(12.0f, true));
        g.drawFittedText(getButtonText(), bounds.toNearestInt().reduced(8, 0), juce::Justification::centred, 1);
        return;
    }

    if (style == Style::SidebarNav)
    {
        if (on || isMouseOverButton)
        {
            g.setColour(on ? juce::Colour(0xFF1A201B) : juce::Colour(0xFF151916));
            g.fillRoundedRectangle(bounds, 8.0f);
            if (on)
            {
                g.setColour(GlassStyle::hairline);
                g.drawRoundedRectangle(bounds, 8.0f, 1.0f);
            }
        }

        const float dotCx = bounds.getX() + 14.0f;
        const float dotCy = bounds.getCentreY();
        if (on)
        {
            g.setColour(GlassStyle::accentSage.withAlpha(0.24f));
            g.fillEllipse(dotCx - 6.0f, dotCy - 6.0f, 12.0f, 12.0f);
            g.setColour(GlassStyle::accentSage);
            g.drawEllipse(dotCx - 4.0f, dotCy - 4.0f, 8.0f, 8.0f, 1.1f);
            g.fillEllipse(dotCx - 2.0f, dotCy - 2.0f, 4.0f, 4.0f);
        }
        else
        {
            g.setColour(GlassStyle::textMuted);
            g.drawEllipse(dotCx - 3.5f, dotCy - 3.5f, 7.0f, 7.0f, 1.0f);
        }

        g.setColour(on ? GlassStyle::textPrimary : GlassStyle::textSecondary);
        g.setFont(GlassStyle::uiFont(12.5f, on));
        g.drawText(getButtonText(), bounds.withTrimmedLeft(26.0f), juce::Justification::centredLeft, true);
        return;
    }

    if (style == Style::StatusChip)
    {
        const float radius = bounds.getHeight() * 0.5f;
        g.setColour(juce::Colour(0xFF171C18).withAlpha(isMouseOverButton ? 0.96f : 0.82f));
        g.fillRoundedRectangle(bounds, radius);
        g.setColour(juce::Colours::white.withAlpha(isMouseOverButton ? 0.16f : 0.08f));
        g.drawRoundedRectangle(bounds, radius, 1.0f);

        const float dotX = bounds.getX() + 12.0f;
        const float dotY = bounds.getCentreY();
        g.setColour(indicatorColour.withAlpha(0.32f));
        g.fillEllipse(dotX - 5.0f, dotY - 5.0f, 10.0f, 10.0f);
        g.setColour(indicatorColour);
        g.fillEllipse(dotX - 2.6f, dotY - 2.6f, 5.2f, 5.2f);

        g.setColour(GlassStyle::textPrimary);
        g.setFont(GlassStyle::uiFont(11.5f, true));
        g.drawFittedText(getButtonText(), bounds.withTrimmedLeft(22.0f).withTrimmedRight(8.0f).toNearestInt(),
                         juce::Justification::centredLeft, 1);
        return;
    }

    GlassStyle::drawGlassPill(g, bounds, accent, on, isMouseOverButton, false);
    g.setColour(on ? GlassStyle::accentSage : GlassStyle::textSecondary);
    g.setFont(GlassStyle::uiFont(11.5f, true));
    g.drawFittedText(getButtonText(), bounds.toNearestInt().reduced(6, 0), juce::Justification::centred, 1);
}

void OrbitalRadarArtwork::updateData(const AnalysisSnapshot& snap)
{
    analysisMode = snap.analysisMode;
    phase = snap.phase;
    detectProgress = snap.detectProgress;
    detectElapsedSec = snap.detectElapsedSec;
    detectDurationSec = snap.detectDurationSec;
    keyValid = snap.keyValid;
    bpmValid = snap.bpmValid;
    isLive = snap.isAnalyzing;
    camelotText = snap.keyValid ? snap.camelot : "--";
    displayBpm = snap.displayBpm;
    beatPhase = snap.beatPhase;
    rmsLevel = snap.rmsLevel;
    scaleMask = snap.keyValid ? snap.scaleNotesMask : 0;
    activeMask = snap.activeNotesMask;
    repaint();
}

void OrbitalRadarArtwork::paint(juce::Graphics& g)
{
    const auto bounds = getLocalBounds().toFloat();
    if (bounds.isEmpty())
        return;

    juce::Path clip;
    clip.addRoundedRectangle(bounds, 12.0f);

    {
        juce::Graphics::ScopedSaveState ss(g);
        g.reduceClipRegion(clip);

        // Deep botanical olive-forest backdrop matching sonder artwork card
        juce::ColourGradient bg(juce::Colour(0xFF162018), bounds.getTopLeft(),
                                juce::Colour(0xFF283C2B), bounds.getBottomRight(), false);
        bg.addColour(0.55, juce::Colour(0xFF1F2E22));
        g.setGradientFill(bg);
        g.fillRect(bounds);

        // Soft radial sage glow behind center orb
        const float pulse = (isLive && bpmValid) ? std::exp(-beatPhase * 4.0f)
                                                 : (phase == DetectionPhase::Concluded ? 0.45f : 0.15f);
        const auto center = bounds.getCentre().translated(0.0f, -6.0f);
        const float glowR = bounds.getWidth() * (0.42f + 0.08f * pulse);
        juce::ColourGradient centerGlow(GlassStyle::accentSage.withAlpha(0.22f + 0.14f * pulse), center,
                                        GlassStyle::accentSage.withAlpha(0.0f), center.translated(glowR, 0.0f), true);
        g.setGradientFill(centerGlow);
        g.fillEllipse(center.x - glowR, center.y - glowR, glowR * 2.0f, glowR * 2.0f);

        // Subtle dot-grid matrix
        g.setColour(GlassStyle::accentSage.withAlpha(0.14f));
        constexpr float step = 12.0f;
        for (float y = bounds.getY() + 10.0f; y < bounds.getBottom() - 6.0f; y += step)
        {
            for (float x = bounds.getX() + 10.0f; x < bounds.getRight() - 6.0f; x += step)
                g.fillEllipse(x - 0.75f, y - 0.75f, 1.5f, 1.5f);
        }

        // Concentric orbital rings
        const float maxR = std::min(bounds.getWidth(), bounds.getHeight()) * 0.42f;
        const float ringRadii[3] = { maxR * 0.56f, maxR * 0.78f, maxR };
        for (int r = 0; r < 3; ++r)
        {
            const float rad = ringRadii[r];
            g.setColour(GlassStyle::accentSage.withAlpha(r == 0 ? 0.30f : (r == 1 ? 0.18f : 0.11f)));
            g.drawEllipse(center.x - rad, center.y - rad, rad * 2.0f, rad * 2.0f, 1.0f);
        }

        // Windowed detection progress arc around middle ring
        if (analysisMode == AnalysisMode::WindowedConclusion &&
            (phase == DetectionPhase::Detecting || phase == DetectionPhase::Concluded))
        {
            const float prog = (phase == DetectionPhase::Concluded) ? 1.0f : std::clamp(detectProgress, 0.02f, 1.0f);
            const float arcR = ringRadii[1];
            const float startAng = -juce::MathConstants<float>::halfPi;
            const float endAng = startAng + juce::MathConstants<float>::twoPi * prog;
            juce::Path progArc;
            progArc.addCentredArc(center.x, center.y, arcR, arcR, 0.0f, startAng, endAng, true);
            g.setColour(GlassStyle::accentSage.withAlpha(phase == DetectionPhase::Concluded ? 0.72f : 0.92f));
            g.strokePath(progArc, juce::PathStrokeType(2.2f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
        }

        // Scale degree nodes around the middle orbit
        for (int pc = 0; pc < 12; ++pc)
        {
            const bool inScale = (scaleMask & (1u << pc)) != 0;
            const bool sounding = (activeMask & (1u << pc)) != 0;
            if (!inScale && !sounding)
                continue;

            const float ang = -juce::MathConstants<float>::halfPi +
                              static_cast<float>(pc) * juce::MathConstants<float>::twoPi / 12.0f;
            const float rad = sounding ? ringRadii[0] : ringRadii[1];
            const float nx = center.x + std::cos(ang) * rad;
            const float ny = center.y + std::sin(ang) * rad;
            const float dotR = sounding ? 3.2f : 1.9f;
            g.setColour(GlassStyle::accentSage.withAlpha(sounding ? 0.95f : 0.45f));
            g.fillEllipse(nx - dotR, ny - dotR, dotR * 2.0f, dotR * 2.0f);
        }

        // Central luminous sage orb
        const float orbRadius = 22.0f + 2.5f * pulse;
        g.setColour(GlassStyle::accentSage.withAlpha(0.22f + 0.15f * pulse));
        g.fillEllipse(center.x - orbRadius - 5.0f, center.y - orbRadius - 5.0f,
                      (orbRadius + 5.0f) * 2.0f, (orbRadius + 5.0f) * 2.0f);

        g.setColour(GlassStyle::accentSage);
        g.fillEllipse(center.x - orbRadius, center.y - orbRadius, orbRadius * 2.0f, orbRadius * 2.0f);

        if (phase == DetectionPhase::Detecting && !keyValid)
        {
            const juce::String pct = juce::String(juce::roundToInt(detectProgress * 100.0f)) + "%";
            g.setColour(GlassStyle::textOnSage);
            g.setFont(GlassStyle::monoFont(12.5f, true));
            g.drawText(pct,
                       juce::Rectangle<float>(center.x - orbRadius, center.y - orbRadius, orbRadius * 2.0f, orbRadius * 2.0f),
                       juce::Justification::centred, false);
        }
        else if (keyValid)
        {
            g.setColour(GlassStyle::textOnSage);
            g.setFont(GlassStyle::monoFont(15.0f, true));
            g.drawText(camelotText,
                       juce::Rectangle<float>(center.x - orbRadius, center.y - orbRadius, orbRadius * 2.0f, orbRadius * 2.0f),
                       juce::Justification::centred, false);
        }
        else
        {
            GlassStyle::drawStarburst(g, center, 7.5f, GlassStyle::textOnSage, 1.5f);
        }

        // Bottom-left micro label
        juce::String caption;
        if (analysisMode == AnalysisMode::WindowedConclusion && phase == DetectionPhase::Detecting)
        {
            caption = "SCANNING  " + juce::String(detectElapsedSec, 1) + "s / " +
                      juce::String(juce::roundToInt(detectDurationSec)) + "s";
            if (keyValid)
                caption << "\n~" << camelotText << (bpmValid ? ("  " + juce::String(juce::roundToInt(displayBpm)) + " BPM") : "");
        }
        else if (analysisMode == AnalysisMode::WindowedConclusion && phase == DetectionPhase::WaitingForAudio)
        {
            caption = "WAITING FOR\nBROWSER AUDIO";
        }
        else if (phase == DetectionPhase::Concluded && (keyValid || bpmValid))
        {
            caption = "CONCLUSION  " + camelotText + (bpmValid ? ("\n" + juce::String(juce::roundToInt(displayBpm)) + " BPM") : "\nNO PULSE");
        }
        else if (keyValid)
        {
            caption = "KEY WHEEL  " + camelotText + (bpmValid ? ("\n" + juce::String(juce::roundToInt(displayBpm)) + " BPM") : "");
        }
        else
        {
            caption = "THE SPACE\nBETWEEN NOTES";
        }

        g.setColour(GlassStyle::accentSage.withAlpha(0.75f));
        g.setFont(GlassStyle::monoFont(8.5f, false));
        g.drawMultiLineText(caption,
                            static_cast<int>(bounds.getX() + 12.0f),
                            static_cast<int>(bounds.getBottom() - 22.0f),
                            static_cast<int>(bounds.getWidth() - 24.0f));
    }

    g.setColour(GlassStyle::hairlineSage);
    g.drawRoundedRectangle(bounds.reduced(0.5f), 12.0f, 1.0f);
}

void ChromaSpectrumView::updateData(const AnalysisSnapshot& snap, EnharmonicMode enharmonic)
{
    smoothed = snap.chroma;
    instant = snap.instantChroma;
    scaleMask = snap.keyValid ? snap.scaleNotesMask : 0;
    rootPc = snap.keyValid ? snap.pitchClass : -1;
    bassPc = snap.bassPitchClass;
    rmsLevel = snap.rmsLevel;
    useFlats = snap.keyValid ? MusicalTheory::shouldUseFlatsForKey(snap.pitchClass, snap.isMinor, enharmonic)
                             : (enharmonic == EnharmonicMode::PreferFlats);
    repaint();
}

void ChromaSpectrumView::paint(juce::Graphics& g)
{
    const auto bounds = getLocalBounds().toFloat();
    if (bounds.isEmpty())
        return;

    juce::Path clip;
    clip.addRoundedRectangle(bounds, 10.0f);

    {
        juce::Graphics::ScopedSaveState ss(g);
        g.reduceClipRegion(clip);

        // Split-card emerald-olive translucent gradient matching sonder card 02 graphic
        juce::ColourGradient bg(juce::Colour(0xFF161E18), bounds.getTopLeft(),
                                juce::Colour(0xFF283B2A), bounds.getBottomRight(), false);
        g.setGradientFill(bg);
        g.fillRect(bounds);

        const auto center = bounds.getCentre();
        const float centerY = bounds.getCentreY() - 5.0f;
        const float glowR = bounds.getWidth() * 0.45f;
        juce::ColourGradient glow(GlassStyle::accentSage.withAlpha(0.16f), center,
                                  GlassStyle::accentSage.withAlpha(0.0f), center.translated(glowR, 0.0f), true);
        g.setGradientFill(glow);
        g.fillEllipse(center.x - glowR, center.y - glowR, glowR * 2.0f, glowR * 2.0f);

        // Subtle central luminous orb BEHIND the vertical chroma bars so bars stay crisp
        const float orbR = 15.0f + std::min(4.0f, rmsLevel * 12.0f);
        g.setColour(GlassStyle::accentSage.withAlpha(0.12f));
        g.fillEllipse(center.x - orbR - 5.0f, centerY - orbR - 5.0f, (orbR + 5.0f) * 2.0f, (orbR + 5.0f) * 2.0f);
        g.setColour(GlassStyle::accentSage.withAlpha(0.24f));
        g.fillEllipse(center.x - orbR, centerY - orbR, orbR * 2.0f, orbR * 2.0f);
        GlassStyle::drawStarburst(g, { center.x, centerY }, 5.5f, GlassStyle::accentSage.withAlpha(0.42f), 1.2f);

        // Symmetric vertical waveform-style chroma lines across the panel
        const float plotLeft = bounds.getX() + 12.0f;
        const float plotWidth = bounds.getWidth() - 24.0f;
        const float colW = plotWidth / 12.0f;
        const float maxHalfH = (bounds.getHeight() - 32.0f) * 0.46f;

        for (int pc = 0; pc < 12; ++pc)
        {
            const float cx = plotLeft + (static_cast<float>(pc) + 0.5f) * colW;
            const bool inScale = (scaleMask & (1u << pc)) != 0;
            const bool isRoot = (pc == rootPc);
            const float level = std::clamp(std::max(smoothed[pc] * 0.85f, instant[pc]), 0.06f, 1.0f);
            const float halfH = std::max(3.5f, maxHalfH * level);

            const auto col = isRoot ? GlassStyle::accentSage
                                    : (inScale ? GlassStyle::accentSageSoft : GlassStyle::textMuted.withAlpha(0.6f));
            g.setColour(col.withAlpha(0.28f + 0.68f * level));
            g.fillRoundedRectangle(cx - 1.75f, centerY - halfH, 3.5f, halfH * 2.0f, 1.75f);

            const juce::String note = MusicalTheory::noteName(pc, useFlats);
            g.setColour(isRoot ? GlassStyle::accentSage : (inScale ? GlassStyle::textPrimary : GlassStyle::textMuted));
            g.setFont(GlassStyle::monoFont(8.5f, isRoot));
            g.drawText(note,
                       juce::Rectangle<float>(cx - colW * 0.5f, bounds.getBottom() - 18.0f, colW, 13.0f),
                       juce::Justification::centred, false);
        }

        GlassStyle::drawTrackedMicroText(g, "LIVE CHROMA",
                                         bounds.withTrimmedBottom(20.0f).removeFromTop(14.0f).reduced(10.0f, 0.0f),
                                         GlassStyle::accentSage.withAlpha(0.55f), 8.0f, 1.2f, juce::Justification::centredRight);
    }

    g.setColour(GlassStyle::hairline);
    g.drawRoundedRectangle(bounds.reduced(0.5f), 10.0f, 1.0f);
}

void LiveScalePianoView::updateData(const AnalysisSnapshot& snap, EnharmonicMode enharmonic)
{
    keyValid = snap.keyValid;
    scaleMask = snap.keyValid ? snap.scaleNotesMask : 0;
    activeMask = snap.activeNotesMask;
    rootPc = snap.keyValid ? snap.pitchClass : -1;
    bassPc = snap.bassPitchClass;
    useFlats = snap.keyValid ? MusicalTheory::shouldUseFlatsForKey(snap.pitchClass, snap.isMinor, enharmonic)
                             : (enharmonic == EnharmonicMode::PreferFlats);
    repaint();
}

void LiveScalePianoView::paint(juce::Graphics& g)
{
    const auto bounds = getLocalBounds().toFloat().reduced(1.0f);
    constexpr int numOctaves = 2;
    constexpr int totalWhite = 14;
    static constexpr int whitePitchClasses[7] = { 0, 2, 4, 5, 7, 9, 11 };
    static constexpr int blackAfterWhite[7]   = { 1, 3, -1, 6, 8, 10, -1 };

    const float whiteW = bounds.getWidth() / static_cast<float>(totalWhite);
    const float whiteH = bounds.getHeight();
    const float blackW = whiteW * 0.58f;
    const float blackH = whiteH * 0.58f;

    // White keys in matte olive-glass
    for (int i = 0; i < totalWhite; ++i)
    {
        const int pc = whitePitchClasses[i % 7];
        const bool inScale = keyValid && ((scaleMask & (1u << pc)) != 0);
        const bool isRoot  = keyValid && (pc == rootPc);
        const bool isSounding = (activeMask & (1u << pc)) != 0;

        auto keyRect = juce::Rectangle<float>(bounds.getX() + static_cast<float>(i) * whiteW + 1.0f,
                                              bounds.getY(),
                                              whiteW - 2.0f,
                                              whiteH);

        juce::Colour fill = juce::Colour(0xFF1B211C);
        if (isSounding)
            fill = GlassStyle::accentSage.withAlpha(0.88f);
        else if (isRoot)
            fill = GlassStyle::accentSage.withAlpha(0.32f);
        else if (inScale)
            fill = GlassStyle::accentSageSoft.withAlpha(0.20f);

        g.setColour(fill);
        g.fillRoundedRectangle(keyRect, 4.0f);

        g.setColour(isSounding ? GlassStyle::accentSage
                               : (inScale ? GlassStyle::accentSage.withAlpha(0.45f) : GlassStyle::hairline));
        g.drawRoundedRectangle(keyRect, 4.0f, isRoot ? 1.4f : 1.0f);

        if (isRoot || isSounding || (inScale && i < 7))
        {
            g.setColour(isSounding ? GlassStyle::textOnSage
                                   : (isRoot ? GlassStyle::accentSage : GlassStyle::textSecondary));
            g.setFont(GlassStyle::monoFont(8.5f, isRoot || isSounding));
            g.drawText(MusicalTheory::noteName(pc, useFlats),
                       keyRect.removeFromBottom(14.0f),
                       juce::Justification::centred,
                       false);
        }
    }

    // Black keys
    for (int oct = 0; oct < numOctaves; ++oct)
    {
        for (int w = 0; w < 7; ++w)
        {
            const int pc = blackAfterWhite[w];
            if (pc < 0)
                continue;

            const int whiteIdx = oct * 7 + w;
            const float centerX = bounds.getX() + static_cast<float>(whiteIdx + 1) * whiteW;
            auto keyRect = juce::Rectangle<float>(centerX - blackW * 0.5f,
                                                  bounds.getY(),
                                                  blackW,
                                                  blackH);

            const bool inScale = keyValid && ((scaleMask & (1u << pc)) != 0);
            const bool isRoot  = keyValid && (pc == rootPc);
            const bool isSounding = (activeMask & (1u << pc)) != 0;

            juce::Colour fill = GlassStyle::bgInputWell;
            if (isSounding)
                fill = GlassStyle::accentSage;
            else if (isRoot)
                fill = GlassStyle::accentSage.withAlpha(0.55f);
            else if (inScale)
                fill = GlassStyle::accentSageSoft.withAlpha(0.35f);

            g.setColour(fill);
            g.fillRoundedRectangle(keyRect, 3.5f);

            g.setColour(isSounding ? GlassStyle::accentSage
                                   : (inScale ? GlassStyle::accentSage.withAlpha(0.60f) : GlassStyle::hairline));
            g.drawRoundedRectangle(keyRect, 3.5f, isRoot ? 1.3f : 1.0f);

            if (isRoot || isSounding)
            {
                g.setColour(isSounding ? GlassStyle::textOnSage : GlassStyle::textPrimary);
                g.setFont(GlassStyle::monoFont(8.0f, true));
                g.drawText(MusicalTheory::noteName(pc, useFlats),
                           keyRect.removeFromBottom(11.0f),
                           juce::Justification::centred,
                           false);
            }
        }
    }
}

void BeatPulseRing::updatePulse(float phase, bool active, bool flash, juce::Colour accentColour)
{
    beatPhase = phase;
    isActive = active;
    isFlash = flash;
    accent = accentColour;
    repaint();
}

void BeatPulseRing::paint(juce::Graphics& g)
{
    const auto bounds = getLocalBounds().toFloat().reduced(2.0f);
    const float side = std::min(bounds.getWidth(), bounds.getHeight());
    const auto circle = juce::Rectangle<float>(side, side).withCentre(bounds.getCentre());

    const float decay = isActive ? std::exp(-beatPhase * 4.2f) : 0.0f;
    const float pulseAlpha = isActive ? (0.24f + 0.72f * decay) : 0.16f;

    if (isActive && decay > 0.15f)
    {
        g.setColour(accent.withAlpha(0.20f * decay));
        g.fillEllipse(circle.expanded(2.5f * decay));
    }

    g.setColour(GlassStyle::hairline);
    g.drawEllipse(circle, 1.2f);

    if (isActive)
    {
        juce::Path arc;
        const float startAngle = -juce::MathConstants<float>::halfPi;
        const float endAngle = startAngle + juce::MathConstants<float>::twoPi * (1.0f - beatPhase);
        arc.addCentredArc(circle.getCentreX(), circle.getCentreY(),
                          circle.getWidth() * 0.5f, circle.getHeight() * 0.5f,
                          0.0f, startAngle, endAngle, true);
        g.setColour(accent.withAlpha(0.82f));
        g.strokePath(arc, juce::PathStrokeType(1.6f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
    }

    const float dotRadius = isActive ? (3.5f + 2.0f * decay) : 3.0f;
    g.setColour(isActive ? accent.withAlpha(pulseAlpha) : GlassStyle::textMuted.withAlpha(0.4f));
    g.fillEllipse(circle.getCentreX() - dotRadius, circle.getCentreY() - dotRadius, dotRadius * 2.0f, dotRadius * 2.0f);
}

HistoryListView::HistoryListView()
{
    listBox.setColour(juce::ListBox::backgroundColourId, juce::Colours::transparentBlack);
    listBox.setColour(juce::ListBox::outlineColourId, juce::Colours::transparentBlack);
    listBox.setRowHeight(26);
    addAndMakeVisible(listBox);
}

void HistoryListView::setEntries(std::vector<DetectionHistoryEntry> entries)
{
    if (entries.size() == items.size())
    {
        bool identical = true;
        for (size_t i = 0; i < entries.size(); ++i)
        {
            if (entries[i].timestamp != items[i].timestamp ||
                entries[i].keyName != items[i].keyName ||
                entries[i].sourceName != items[i].sourceName ||
                std::abs(entries[i].bpm - items[i].bpm) > 0.05f)
            {
                identical = false;
                break;
            }
        }
        if (identical)
            return;
    }

    items = std::move(entries);
    listBox.updateContent();
    repaint();
}

void HistoryListView::resized()
{
    listBox.setBounds(getLocalBounds());
}

void HistoryListView::paint(juce::Graphics& g)
{
    if (items.empty())
    {
        g.setColour(GlassStyle::textMuted);
        g.setFont(GlassStyle::uiFont(11.5f, false));
        g.drawText("Your detected browser tracks will appear here automatically (or click Pin).",
                   getLocalBounds(),
                   juce::Justification::centredLeft,
                   true);
    }
}

int HistoryListView::getNumRows()
{
    return static_cast<int>(items.size());
}

void HistoryListView::paintListBoxItem(int rowNumber, juce::Graphics& g, int width, int height, bool rowIsSelected)
{
    if (rowNumber < 0 || rowNumber >= static_cast<int>(items.size()))
        return;

    const auto& item = items[static_cast<size_t>(rowNumber)];
    auto rowBounds = juce::Rectangle<float>(0.0f, 1.0f, static_cast<float>(width), static_cast<float>(height) - 2.0f);

    g.setColour(juce::Colour(0xFF171C18).withAlpha(rowIsSelected ? 0.95f : 0.65f));
    g.fillRoundedRectangle(rowBounds, 6.0f);
    g.setColour(GlassStyle::hairline);
    g.drawRoundedRectangle(rowBounds, 6.0f, 1.0f);

    // Timestamp
    g.setColour(GlassStyle::textMuted);
    g.setFont(GlassStyle::monoFont(10.5f, false));
    g.drawText(item.timestamp, rowBounds.removeFromLeft(76.0f).reduced(10, 0), juce::Justification::centredLeft, false);

    // Source
    g.setColour(GlassStyle::textSecondary);
    g.setFont(GlassStyle::uiFont(11.0f, false));
    g.drawText(item.sourceName, rowBounds.removeFromLeft(118.0f).reduced(4, 0), juce::Justification::centredLeft, true);

    // Sage Camelot badge
    const auto camRect = rowBounds.removeFromLeft(40.0f).reduced(2.0f, 3.0f);
    g.setColour(GlassStyle::accentSage.withAlpha(0.18f));
    g.fillRoundedRectangle(camRect, camRect.getHeight() * 0.5f);
    g.setColour(GlassStyle::accentSage);
    g.setFont(GlassStyle::monoFont(10.5f, true));
    g.drawText(item.camelot, camRect, juce::Justification::centred, false);

    // Key Name in warm serif
    g.setColour(GlassStyle::textPrimary);
    g.setFont(GlassStyle::serifFont(13.0f, true, false));
    g.drawText(item.keyName, rowBounds.removeFromLeft(112.0f).reduced(8, 0), juce::Justification::centredLeft, false);

    // BPM
    const juce::String bpmText = (item.bpm > 1.0f) ? (juce::String(juce::roundToInt(item.bpm)) + " BPM") : "-- BPM";
    g.setColour(GlassStyle::accentSage);
    g.setFont(GlassStyle::monoFont(11.5f, true));
    g.drawText(bpmText, rowBounds.removeFromLeft(84.0f).reduced(4, 0), juce::Justification::centredLeft, false);

    g.setColour(GlassStyle::textMuted);
    g.setFont(GlassStyle::uiFont(10.0f, false));
    g.drawText("Copy", rowBounds.reduced(8, 0), juce::Justification::centredRight, false);
}

void HistoryListView::listBoxItemClicked(int row, const juce::MouseEvent&)
{
    if (row >= 0 && row < static_cast<int>(items.size()) && onCopyEntry)
        onCopyEntry(items[static_cast<size_t>(row)]);
}

} // namespace glasskey
