#include "PluginProcessor.h"
#include "PluginEditor.h"
#include <juce_gui_basics/juce_gui_basics.h>
#include <cmath>
#include <iostream>
#include <random>
#include <vector>

namespace
{
constexpr double kTwoPi = 6.28318530717958647692;

double midiToHz(double midi)
{
    return 440.0 * std::pow(2.0, (midi - 69.0) / 12.0);
}

std::vector<float> makeSampleTrack(double sr, double durSec, double bpm, const std::vector<std::pair<std::vector<int>, int>>& prog)
{
    std::vector<float> out(static_cast<size_t>(sr * durSec), 0.0f);
    const double beatDur = 60.0 / bpm;
    const double chordDur = beatDur * 2.0;
    const int numChords = static_cast<int>(std::ceil(durSec / chordDur));

    for (int c = 0; c < numChords; ++c)
    {
        const auto& [notes, bass] = prog[static_cast<size_t>(c) % prog.size()];
        const int s0 = static_cast<int>(c * chordDur * sr);
        const int s1 = std::min<int>(static_cast<int>(out.size()), static_cast<int>((c + 1) * chordDur * sr));
        for (int i = s0; i < s1; ++i)
        {
            const double t = static_cast<double>(i - s0) / sr;
            double v = 0.0;
            for (int m : notes)
            {
                const double f = midiToHz(m);
                v += 0.65 * std::sin(kTwoPi * f * t) + 0.25 * std::sin(kTwoPi * 2.0 * f * t);
            }
            v /= static_cast<double>(notes.size());
            const double bf = midiToHz(bass);
            v += 0.85 * std::sin(kTwoPi * bf * t) + 0.25 * std::sin(kTwoPi * 2.0 * bf * t);
            out[static_cast<size_t>(i)] += static_cast<float>(v * 0.28);
        }
    }

    const int beats = static_cast<int>(durSec / beatDur);
    for (int b = 0; b < beats; ++b)
    {
        const int s0 = static_cast<int>(b * beatDur * sr);
        const int s1 = std::min<int>(static_cast<int>(out.size()), s0 + static_cast<int>(0.14 * sr));
        double phase = 0.0;
        for (int i = s0; i < s1; ++i)
        {
            const double t = static_cast<double>(i - s0) / sr;
            phase += kTwoPi * (48.0 + 95.0 * std::exp(-t * 36.0)) / sr;
            out[static_cast<size_t>(i)] += static_cast<float>(std::sin(phase) * std::exp(-t * 16.0) * 0.52);
        }
    }
    return out;
}
} // namespace

int main(int argc, char* argv[])
{
    juce::ScopedJuceInitialiser_GUI guiInit;

    // Default to the current working directory instead of a hard-coded personal
    // path, so anyone can regenerate the README screenshots.
    const juce::String outPath = (argc > 1)
                                     ? juce::String(argv[1])
                                     : juce::File::getCurrentWorkingDirectory()
                                           .getChildFile("ui_preview.png").getFullPathName();

    glasskey::GlassKeyAudioProcessor processor;
    processor.setSourceMode(glasskey::AudioSourceMode::PluginMixerInput);
    processor.getAnalyzer().stopAnalyzer();
    processor.getAnalyzer().prepareOffline(48000.0);
    processor.getAnalyzer().setDetectDurationSeconds(12.0f);
    processor.getAnalyzer().setCurrentSourceLabel("Google Chrome");

    // Seed one history entry, then run a full 12s Detect -> Concluded session on F# Minor @ 128 BPM.
    const auto trackA = makeSampleTrack(48000.0, 12.4, 120.0, {
        { { 57, 60, 64 }, 45 }, { { 53, 57, 60 }, 41 }, { { 60, 64, 67 }, 48 }, { { 57, 60, 64 }, 45 }
    });
    const auto trackB = makeSampleTrack(48000.0, 12.4, 128.0, {
        { { 54, 57, 61 }, 42 }, { { 59, 62, 66 }, 47 }, { { 61, 64, 68 }, 49 }, { { 54, 57, 61 }, 42 }
    });

    auto feed = [&](const std::vector<float>& buf)
    {
        for (size_t off = 0; off < buf.size(); off += 512)
            processor.getAnalyzer().processOfflineBlock(buf.data() + off, static_cast<int>(std::min<size_t>(512, buf.size() - off)));
    };

    processor.getAnalyzer().startDetection();
    feed(trackA);
    processor.getAnalyzer().startDetection();
    feed(trackB);

    std::unique_ptr<juce::AudioProcessorEditor> editor(processor.createEditor());
    if (auto* gkEditor = dynamic_cast<glasskey::GlassKeyAudioProcessorEditor*>(editor.get()))
        gkEditor->refreshDisplayNow();

    const auto img = editor->createComponentSnapshot(editor->getLocalBounds());
    juce::File outFile(outPath);
    outFile.getParentDirectory().createDirectory();
    outFile.deleteFile();
    if (auto stream = std::unique_ptr<juce::FileOutputStream>(outFile.createOutputStream()))
    {
        juce::PNGImageFormat png;
        png.writeImageToStream(img, *stream);
        std::cout << "Saved preview to " << outPath << " (" << img.getWidth() << "x" << img.getHeight() << ")\n";
    }

    if (argc > 2)
    {
        processor.setCompactMode(true);
        std::unique_ptr<juce::AudioProcessorEditor> miniEditor(processor.createEditor());
        if (auto* gkMini = dynamic_cast<glasskey::GlassKeyAudioProcessorEditor*>(miniEditor.get()))
            gkMini->refreshDisplayNow();

        const auto miniImg = miniEditor->createComponentSnapshot(miniEditor->getLocalBounds());
        juce::File miniFile(argv[2]);
        miniFile.deleteFile();
        if (auto miniStream = std::unique_ptr<juce::FileOutputStream>(miniFile.createOutputStream()))
        {
            juce::PNGImageFormat png;
            png.writeImageToStream(miniImg, *miniStream);
            std::cout << "Saved mini preview to " << argv[2] << " (" << miniImg.getWidth() << "x" << miniImg.getHeight() << ")\n";
        }
    }
    return 0;
}
