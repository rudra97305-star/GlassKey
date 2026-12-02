#pragma once

#include "DSP/MusicalTheory.h"
#include <juce_gui_basics/juce_gui_basics.h>
#include <cmath>

namespace glasskey::GlassStyle
{

// Matte forest-obsidian & sage-cream palette inspired by the sonder studio aesthetic
inline const juce::Colour bgObsidian       { 0xFF111411 };
inline const juce::Colour bgRail           { 0xFF0E110E };
inline const juce::Colour bgCardTop        { 0xFF181D19 };
inline const juce::Colour bgCardBot        { 0xFF131714 };
inline const juce::Colour bgInputWell      { 0xFF0C0F0C };
inline const juce::Colour bgArtworkDeep    { 0xFF1A251C };
inline const juce::Colour bgArtworkSage    { 0xFF334B36 };

inline const juce::Colour accentSage       { 0xFFC6DBA8 };
inline const juce::Colour accentSageSoft   { 0xFF91AC82 };
inline const juce::Colour accentAmber      { 0xFFDA8852 };

inline const juce::Colour textPrimary      { 0xFFF2F0EA };
inline const juce::Colour textSecondary    { 0xFF939D8F };
inline const juce::Colour textMuted        { 0xFF5E675B };
inline const juce::Colour textOnSage       { 0xFF111411 };

inline const juce::Colour hairline         { 0x14FFFFFF };
inline const juce::Colour hairlineSage     { 0x2EC6DBA8 };

inline juce::Colour camelotAccentColour(int, bool)
{
    // Keep the cohesive sage-moss studio accent across keys with subtle warmth variation.
    return accentSage;
}

inline juce::Font serifFont(float size, bool bold = false, bool italic = false)
{
    int style = juce::Font::plain;
    if (bold) style |= juce::Font::bold;
    if (italic) style |= juce::Font::italic;
    return juce::Font(juce::FontOptions("Georgia", size, style));
}

inline juce::Font uiFont(float size, bool bold = false)
{
    return juce::Font(juce::FontOptions("Segoe UI", size, bold ? juce::Font::bold : juce::Font::plain));
}

inline juce::Font monoFont(float size, bool bold = false)
{
    return juce::Font(juce::FontOptions("Consolas", size, bold ? juce::Font::bold : juce::Font::plain));
}

inline void drawTrackedMicroText(juce::Graphics& g,
                                 const juce::String& text,
                                 juce::Rectangle<float> bounds,
                                 juce::Colour colour,
                                 float fontSize = 9.5f,
                                 float trackingPx = 1.6f,
                                 juce::Justification just = juce::Justification::centredLeft)
{
    g.setColour(colour);
    const auto font = monoFont(fontSize, false);
    g.setFont(font);

    if (trackingPx <= 0.1f || text.isEmpty())
    {
        g.drawText(text, bounds, just, false);
        return;
    }

    float totalW = 0.0f;
    for (int i = 0; i < text.length(); ++i)
        totalW += juce::GlyphArrangement::getStringWidth(font, text.substring(i, i + 1)) +
                  (i + 1 < text.length() ? trackingPx : 0.0f);

    float x = bounds.getX();
    if (just.testFlags(juce::Justification::horizontallyCentred))
        x = bounds.getCentreX() - totalW * 0.5f;
    else if (just.testFlags(juce::Justification::right))
        x = bounds.getRight() - totalW;

    for (int i = 0; i < text.length(); ++i)
    {
        const auto ch = text.substring(i, i + 1);
        const float cw = juce::GlyphArrangement::getStringWidth(font, ch);
        g.drawText(ch, juce::Rectangle<float>(x, bounds.getY(), cw + 2.0f, bounds.getHeight()),
                   juce::Justification::centredLeft, false);
        x += cw + trackingPx;
    }
}

inline void drawStarburst(juce::Graphics& g, juce::Point<float> center, float radius, juce::Colour colour, float thickness = 1.4f)
{
    g.setColour(colour);
    constexpr int numRays = 4;
    for (int i = 0; i < numRays; ++i)
    {
        const float angle = static_cast<float>(i) * juce::MathConstants<float>::pi / static_cast<float>(numRays);
        const float dx = std::cos(angle) * radius;
        const float dy = std::sin(angle) * radius;
        g.drawLine(center.x - dx, center.y - dy, center.x + dx, center.y + dy, thickness);
    }
}

inline void drawGlassPanel(juce::Graphics& g,
                           juce::Rectangle<float> bounds,
                           float cornerRadius,
                           juce::Colour tint = accentSage,
                           float tintStrength = 0.03f)
{
    if (bounds.isEmpty())
        return;

    // Soft ambient shadow
    {
        juce::Path shadow;
        shadow.addRoundedRectangle(bounds.translated(0.0f, 3.0f), cornerRadius);
        g.setColour(juce::Colours::black.withAlpha(0.28f));
        g.fillPath(shadow);
    }

    juce::Path card;
    card.addRoundedRectangle(bounds, cornerRadius);

    const auto topCol = bgCardTop.overlaidWith(tint.withAlpha(tintStrength));
    const auto botCol = bgCardBot.withAlpha(0.96f);
    juce::ColourGradient grad(topCol, bounds.getTopLeft(),
                              botCol, bounds.getBottomRight(), false);
    g.setGradientFill(grad);
    g.fillPath(card);

    // Subtle frosted top specular glaze
    {
        juce::Graphics::ScopedSaveState ss(g);
        g.reduceClipRegion(card);
        auto topSheen = bounds.withHeight(bounds.getHeight() * 0.30f);
        juce::ColourGradient sheen(juce::Colours::white.withAlpha(0.035f), topSheen.getTopLeft(),
                                   juce::Colours::white.withAlpha(0.0f), topSheen.getBottomLeft(), false);
        g.setGradientFill(sheen);
        g.fillRect(topSheen);
    }

    juce::ColourGradient borderGrad(juce::Colours::white.withAlpha(0.11f), bounds.getTopLeft(),
                                    juce::Colours::white.withAlpha(0.04f), bounds.getBottomRight(), false);
    borderGrad.addColour(0.3, tint.withAlpha(0.10f));
    g.setGradientFill(borderGrad);
    g.strokePath(card, juce::PathStrokeType(1.0f));
}

inline void drawNumberBadge(juce::Graphics& g, juce::Rectangle<float> bounds, const juce::String& numberText)
{
    g.setColour(juce::Colour(0xFF202721));
    g.fillRoundedRectangle(bounds, 5.0f);
    g.setColour(hairline);
    g.drawRoundedRectangle(bounds, 5.0f, 1.0f);
    g.setColour(textSecondary);
    g.setFont(monoFont(10.0f, true));
    g.drawText(numberText, bounds, juce::Justification::centred, false);
}

inline void drawGlassPill(juce::Graphics& g,
                          juce::Rectangle<float> bounds,
                          juce::Colour accent,
                          bool active,
                          bool hovered,
                          bool solidCta = false)
{
    const float radius = std::min(9.0f, bounds.getHeight() * 0.45f);
    juce::Path p;
    p.addRoundedRectangle(bounds, radius);

    if (solidCta)
    {
        const auto fill = hovered ? accent.brighter(0.08f) : accent;
        g.setColour(fill);
        g.fillPath(p);
        return;
    }

    if (active)
    {
        g.setColour(accent.withAlpha(hovered ? 0.22f : 0.16f));
        g.fillPath(p);
        g.setColour(accent.withAlpha(hovered ? 0.55f : 0.36f));
        g.strokePath(p, juce::PathStrokeType(1.0f));
    }
    else
    {
        g.setColour(juce::Colour(0xFF1A201B).withAlpha(hovered ? 0.95f : 0.72f));
        g.fillPath(p);
        g.setColour(juce::Colours::white.withAlpha(hovered ? 0.16f : 0.08f));
        g.strokePath(p, juce::PathStrokeType(1.0f));
    }
}

class GlassLookAndFeel final : public juce::LookAndFeel_V4
{
public:
    GlassLookAndFeel()
    {
        setColour(juce::PopupMenu::backgroundColourId, juce::Colour(0xF6131814));
        setColour(juce::PopupMenu::textColourId, textPrimary);
        setColour(juce::PopupMenu::highlightedBackgroundColourId, accentSage.withAlpha(0.18f));
        setColour(juce::PopupMenu::highlightedTextColourId, textPrimary);
    }

    void drawPopupMenuBackground(juce::Graphics& g, int width, int height) override
    {
        const auto bounds = juce::Rectangle<float>(0.0f, 0.0f, static_cast<float>(width), static_cast<float>(height));
        g.setColour(juce::Colour(0xF8131814));
        g.fillRoundedRectangle(bounds, 10.0f);
        g.setColour(juce::Colours::white.withAlpha(0.11f));
        g.drawRoundedRectangle(bounds.reduced(0.5f), 10.0f, 1.0f);
    }

    void drawScrollbar(juce::Graphics& g,
                       juce::ScrollBar&,
                       int x, int y, int width, int height,
                       bool isScrollbarVertical,
                       int thumbStartPosition, int thumbSize,
                       bool isMouseOver, bool isMouseDown) override
    {
        if (thumbSize <= 0)
            return;

        juce::Rectangle<float> thumb;
        if (isScrollbarVertical)
            thumb = { static_cast<float>(x) + 2.0f, static_cast<float>(thumbStartPosition),
                      static_cast<float>(width) - 4.0f, static_cast<float>(thumbSize) };
        else
            thumb = { static_cast<float>(thumbStartPosition), static_cast<float>(y) + 2.0f,
                      static_cast<float>(thumbSize), static_cast<float>(height) - 4.0f };

        const float alpha = isMouseDown ? 0.42f : (isMouseOver ? 0.28f : 0.16f);
        g.setColour(accentSage.withAlpha(alpha));
        g.fillRoundedRectangle(thumb, 3.0f);
    }
};

} // namespace glasskey::GlassStyle
