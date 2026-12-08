#include "AudioTools.h"

#include <cmath>
#include <vector>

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

} // namespace dmt::audio
