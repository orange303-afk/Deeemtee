#include "AudioTools.h"

#include <cmath>
#include <complex>
#include <vector>
#include <juce_dsp/juce_dsp.h>
namespace dmt::audio
{

void resample (const juce::AudioBuffer<float>& in, double speed,
               juce::AudioBuffer<float>& out, int numOutSamples)
{
    const int numIn = in.getNumSamples();
    numOutSamples = juce::jmax (1, numOutSamples);
    out.setSize (1, numOutSamples, false, true, true);
    out.clear();

    if (numIn <= 1)
        return;

    const auto* src = in.getReadPointer (0);
    auto* dst = out.getWritePointer (0);
    juce::LagrangeInterpolator interpolator;
    interpolator.reset();
    interpolator.process (speed, src, dst, numOutSamples);
}

void timeStretch (const juce::AudioBuffer<float>& in, int numOutSamples,
                  juce::AudioBuffer<float>& out)
{
    const int numIn = in.getNumSamples();
    numOutSamples = juce::jmax (1, numOutSamples);
    out.setSize (1, numOutSamples, false, true, true);
    out.clear();

    constexpr int frameSize = 1024;
    constexpr int hop = frameSize / 2;

    if (numIn < frameSize * 2 || numOutSamples < frameSize * 2)
    {
        // Too short to stretch meaningfully: nearest resample keeps the timing.
        for (int i = 0; i < numOutSamples; ++i)
        {
            const double srcPos = (double) i * (double) (numIn - 1) / (double) juce::jmax (1, numOutSamples - 1);
            const int i0 = (int) srcPos;
            const int i1 = juce::jmin (numIn - 1, i0 + 1);
            const float frac = (float) (srcPos - i0);
            out.getWritePointer (0)[i] = juce::jmap (frac, in.getReadPointer (0)[i0], in.getReadPointer (0)[i1]);
        }
        return;
    }

    const auto* src = in.getReadPointer (0);
    auto* dst = out.getWritePointer (0);

    std::vector<float> window ((size_t) frameSize);
    for (int i = 0; i < frameSize; ++i)
        window[(size_t) i] = 0.5f - 0.5f * (float) std::cos (2.0 * juce::MathConstants<double>::pi
                                                             * (double) i / (double) (frameSize - 1));

    const double ratio = (double) (numIn - frameSize) / (double) juce::jmax (1, numOutSamples - frameSize);
    const int searchRadius = hop / 2;
    const int corrLen = hop;

    int previousInputPos = -1;
    int synPos = 0;

    while (synPos + frameSize <= numOutSamples)
    {
        const int ideal = (int) std::lround ((double) synPos * ratio);
        int best = juce::jlimit (0, numIn - frameSize, ideal);

        if (previousInputPos >= 0)
        {
            const int contStart = previousInputPos + hop;
            if (contStart + corrLen < numIn)
            {
                double bestScore = -1.0e30;
                const int from = juce::jmax (0, ideal - searchRadius);
                const int to = juce::jmin (numIn - frameSize, ideal + searchRadius);

                for (int c = from; c <= to; c += 4)
                {
                    double dot = 0.0, energy = 0.0;
                    for (int i = 0; i < corrLen; i += 2)
                    {
                        const double a = src[c + i];
                        const double b = src[contStart + i];
                        dot += a * b;
                        energy += b * b;
                    }
                    const double score = dot / std::sqrt (energy + 1.0e-9);
                    if (score > bestScore)
                    {
                        bestScore = score;
                        best = c;
                    }
                }
            }
        }

        for (int i = 0; i < frameSize; ++i)
            dst[synPos + i] += src[best + i] * window[(size_t) i];

        previousInputPos = best;
        synPos += hop;
    }

    // Normalise the overlap-add gain (Hann at 50% sums to 1.0 in the middle).
    for (int i = 0; i < numOutSamples; ++i)
        dst[i] *= 1.0f;
}

void applyEdgeFades (juce::AudioBuffer<float>& buffer, double sampleRate, double fadeSeconds)
{
    const int n = buffer.getNumSamples();
    const int fade = juce::jmin (n / 2, (int) std::ceil (fadeSeconds * sampleRate));
    if (fade <= 1)
        return;

    for (int ch = 0; ch < buffer.getNumChannels(); ++ch)
    {
        auto* d = buffer.getWritePointer (ch);
        for (int i = 0; i < fade; ++i)
        {
            const float g = (float) i / (float) fade;
            d[i] *= g;
            d[n - 1 - i] *= g;
        }
    }
}

void trimSilence (juce::AudioBuffer<float>& buffer, float threshold, double sampleRate)
{
    const int n = buffer.getNumSamples();
    if (n <= 0 || buffer.getNumChannels() == 0)
        return;

    const auto* s = buffer.getReadPointer (0);

    int first = 0;
    while (first < n && std::abs (s[first]) < threshold)
        ++first;

    if (first >= n)
    {
        buffer.setSize (buffer.getNumChannels(), 0, true, true, true);
        return;
    }

    int last = n - 1;
    while (last > first && std::abs (s[last]) < threshold)
        --last;

    const int pad = (int) (0.002 * sampleRate);
    last = juce::jmin (n - 1, last + pad);
    // No padding before the first sound: the phrase has to start exactly on the beat.

    if (first == 0 && last == n - 1)
        return;

    juce::AudioBuffer<float> trimmed (buffer.getNumChannels(), last - first + 1);
    for (int ch = 0; ch < buffer.getNumChannels(); ++ch)
        trimmed.copyFrom (ch, 0, buffer, ch, first, trimmed.getNumSamples());

    buffer = std::move (trimmed);
}

void monoToStereo (const juce::AudioBuffer<float>& mono, juce::AudioBuffer<float>& stereo)
{
    const int n = mono.getNumSamples();
    stereo.setSize (2, n, false, true, true);

    if (mono.getNumChannels() == 0)
    {
        stereo.clear();
        return;
    }

    stereo.copyFrom (0, 0, mono, 0, 0, n);
    stereo.copyFrom (1, 0, mono, 0, 0, n);
}

namespace
{
    /** Average magnitude spectrum in dB, one value per FFT bin, smoothed. */
    std::vector<float> averageSpectrum (const float* data, int numSamples,
                                        int fftOrder, float smoothingOctaves)
    {
        const int fftSize = 1 << fftOrder;
        const int numBins = fftSize / 2 + 1;
        std::vector<float> average ((size_t) numBins, 0.0f);

        if (numSamples < fftSize)
            return average;

        juce::dsp::FFT fft (fftOrder);
                std::vector<float> window ((size_t) fftSize);
        for (int i = 0; i < fftSize; ++i)
            window[(size_t) i] = 0.5f - 0.5f * (float) std::cos (2.0 * juce::MathConstants<double>::pi * i / (fftSize - 1));

        std::vector<float> magnitudes ((size_t) fftSize * 2, 0.0f);
        int frames = 0;

        for (int start = 0; start + fftSize <= numSamples; start += fftSize / 2)
        {
            for (int i = 0; i < fftSize; ++i)
                magnitudes[(size_t) i] = data[start + i] * window[(size_t) i];

            std::fill (magnitudes.begin() + fftSize, magnitudes.end(), 0.0f);
            fft.performFrequencyOnlyForwardTransform (magnitudes.data());

            for (int i = 0; i < numBins; ++i)
                average[(size_t) i] += magnitudes[(size_t) i];

            ++frames;
        }

        if (frames == 0)
            return average;

        for (auto& v : average)
            v = 20.0f * std::log10 (juce::jmax (1.0e-6f, v / (float) frames));

        // Smooth in log-frequency: a moving average whose width grows with frequency.
        std::vector<float> smoothed (average.size(), 0.0f);
        for (int i = 0; i < numBins; ++i)
        {
            const double freq = (double) i;
            const int halfWidth = juce::jmax (2, (int) (freq * (std::pow (2.0, smoothingOctaves) - 1.0)));
            const int from = juce::jmax (0, i - halfWidth);
            const int to = juce::jmin (numBins - 1, i + halfWidth);

            float sum = 0.0f;
            for (int k = from; k <= to; ++k)
                sum += average[(size_t) k];
            smoothed[(size_t) i] = sum / (float) (to - from + 1);
        }

        return smoothed;
    }
}

void matchSpectralEnvelope (juce::AudioBuffer<float>& signal,
                            const juce::AudioBuffer<float>& reference,
                            double sampleRate)
{
    juce::ignoreUnused (sampleRate);

    if (signal.getNumChannels() == 0 || reference.getNumChannels() == 0)
        return;

    constexpr int fftOrder = 11; // 2048
    const int fftSize = 1 << fftOrder;
    const int numBins = fftSize / 2 + 1;

    if (signal.getNumSamples() < fftSize || reference.getNumSamples() < fftSize)
        return;

    const auto refEnvelope = averageSpectrum (reference.getReadPointer (0),
                                              reference.getNumSamples(), fftOrder, 0.16f);
    const auto sigEnvelope = averageSpectrum (signal.getReadPointer (0),
                                              signal.getNumSamples(), fftOrder, 0.16f);

    std::vector<float> gain ((size_t) numBins, 0.0f);
    for (int i = 0; i < numBins; ++i)
        gain[(size_t) i] = juce::jlimit (-14.0f, 14.0f,
                                         refEnvelope[(size_t) i] - sigEnvelope[(size_t) i]);

    // Apply as a zero-phase filter: magnitude scaled, phases untouched.
    juce::dsp::FFT fft (fftOrder);
        std::vector<float> magnitudes ((size_t) fftSize * 2, 0.0f);
    std::vector<juce::dsp::Complex<float>> spectrum ((size_t) fftSize);
    std::vector<juce::dsp::Complex<float>> timeData ((size_t) fftSize);
    std::vector<float> window ((size_t) fftSize);
    std::vector<float> output ((size_t) signal.getNumSamples(), 0.0f);
    std::vector<float> windowSum ((size_t) signal.getNumSamples(), 0.0f);

    for (int i = 0; i < fftSize; ++i)
        window[(size_t) i] = 0.5f - 0.5f * (float) std::cos (2.0 * juce::MathConstants<double>::pi * i / (fftSize - 1));

    juce::AudioBuffer<float> input;
    input.makeCopyOf (signal);
    const auto* src = input.getReadPointer (0);

    std::vector<float> frame ((size_t) fftSize, 0.0f);
    const int hop = fftSize / 4;

    for (int start = 0; start + fftSize <= signal.getNumSamples() + fftSize; start += hop)
    {
        for (int i = 0; i < fftSize; ++i)
        {
            const int index = start + i;
            frame[(size_t) i] = (index < signal.getNumSamples() ? src[index] : 0.0f) * window[(size_t) i];
        }

        for (int i = 0; i < fftSize; ++i)
            timeData[(size_t) i] = { frame[(size_t) i], 0.0f };

        fft.perform (timeData.data(), spectrum.data(), false);

        for (int i = 0; i <= fftSize / 2; ++i)
        {
            const float g = juce::Decibels::decibelsToGain (gain[(size_t) i]);
            spectrum[(size_t) i] *= g;

            if (i > 0 && i < fftSize / 2)
                spectrum[(size_t) (fftSize - i)] = std::conj (spectrum[(size_t) i]);
        }

        fft.perform (spectrum.data(), timeData.data(), true);

        for (int i = 0; i < fftSize; ++i)
        {
            const int index = start + i;
            if (index >= signal.getNumSamples())
                break;

            output[(size_t) index] += timeData[(size_t) i].real() * window[(size_t) i];
            windowSum[(size_t) index] += window[(size_t) i] * window[(size_t) i];
        }
    }

    auto* dst = signal.getWritePointer (0);
    for (int i = 0; i < signal.getNumSamples(); ++i)
        dst[i] = windowSum[(size_t) i] > 1.0e-4f ? output[(size_t) i] / windowSum[(size_t) i] : 0.0f;
}

} // namespace dmt::audio
