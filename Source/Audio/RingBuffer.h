#pragma once

#include <juce_core/juce_core.h>
#include <atomic>
#include <vector>
#include <algorithm>
#include <cstring>

namespace glasskey
{

/**
 * Lock-free single-producer / single-consumer mono audio ring buffer.
 * Used to pass captured audio from either the WASAPI capture thread or the
 * DAW audio thread to the background DSP analysis thread without allocations.
 */
class MonoAudioRingBuffer
{
public:
    explicit MonoAudioRingBuffer(int capacitySamples = 1 << 18) // ~5.4s @ 48kHz
        : fifo(capacitySamples), buffer(static_cast<size_t>(capacitySamples), 0.0f)
    {
    }

    void reset()
    {
        fifo.reset();
        generation.fetch_add(1, std::memory_order_release);
    }

    void setSampleRate(double newSampleRate)
    {
        if (newSampleRate > 1000.0)
        {
            const double prev = sampleRateHz.load(std::memory_order_relaxed);
            if (std::abs(prev - newSampleRate) > 1.0)
            {
                sampleRateHz.store(newSampleRate, std::memory_order_release);
                generation.fetch_add(1, std::memory_order_release);
            }
        }
    }

    double getSampleRate() const noexcept
    {
        return sampleRateHz.load(std::memory_order_acquire);
    }

    uint32_t getGeneration() const noexcept
    {
        return generation.load(std::memory_order_acquire);
    }

    int push(const float* samples, int numSamples) noexcept
    {
        if (samples == nullptr || numSamples <= 0)
            return 0;

        int start1 = 0, size1 = 0, start2 = 0, size2 = 0;
        const int available = fifo.getFreeSpace();
        const int toWrite = std::min(numSamples, available);
        if (toWrite <= 0)
            return 0;

        fifo.prepareToWrite(toWrite, start1, size1, start2, size2);
        if (size1 > 0)
            std::memcpy(buffer.data() + start1, samples, static_cast<size_t>(size1) * sizeof(float));
        if (size2 > 0)
            std::memcpy(buffer.data() + start2, samples + size1, static_cast<size_t>(size2) * sizeof(float));
        fifo.finishedWrite(size1 + size2);
        return size1 + size2;
    }

    int pop(float* destination, int maxSamples) noexcept
    {
        if (destination == nullptr || maxSamples <= 0)
            return 0;

        int start1 = 0, size1 = 0, start2 = 0, size2 = 0;
        const int ready = fifo.getNumReady();
        const int toRead = std::min(maxSamples, ready);
        if (toRead <= 0)
            return 0;

        fifo.prepareToRead(toRead, start1, size1, start2, size2);
        if (size1 > 0)
            std::memcpy(destination, buffer.data() + start1, static_cast<size_t>(size1) * sizeof(float));
        if (size2 > 0)
            std::memcpy(destination + size1, buffer.data() + start2, static_cast<size_t>(size2) * sizeof(float));
        fifo.finishedRead(size1 + size2);
        return size1 + size2;
    }

    int getNumReady() const noexcept
    {
        return fifo.getNumReady();
    }

private:
    juce::AbstractFifo fifo;
    std::vector<float> buffer;
    std::atomic<double> sampleRateHz { 48000.0 };
    std::atomic<uint32_t> generation { 1 };
};

} // namespace glasskey
