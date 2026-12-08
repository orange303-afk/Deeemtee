#include "PitchShift.h"

#include <juce_dsp/juce_dsp.h>

#include <algorithm>
#include <cmath>
#include <vector>

namespace dmt
{

void flattenPitch (const juce::AudioBuffer<float>& in,
                   const PitchTrack& track,
                   double targetHz,
                   double sampleRate,
                   juce::AudioBuffer<float>& out)
{
    out.makeCopyOf (in);

    if (in.getNumChannels() == 0 || targetHz < 40.0 || targetHz > 2000.0)
        return;

    const int n = in.getNumSamples();
    if (n < 4096 || track.getNumFrames() == 0 || track.medianF0 <= 0.0f)
        return;

    constexpr int fftOrder = 11;
    const int fftSize = 1 << fftOrder;
    const int numBins = fftSize / 2 + 1;
    const int hop = fftSize / 4;

    const auto* x = in.getReadPointer (0);

    std::vector<float> window ((size_t) fftSize);
    for (int i = 0; i < fftSize; ++i)
        window[(size_t) i] = 0.5f - 0.5f * (float) std::cos (2.0 * juce::MathConstants<double>::pi * i / (fftSize - 1));

    juce::dsp::FFT fft (fftOrder);

    std::vector<juce::dsp::Complex<float>> timeData ((size_t) fftSize);
    std::vector<juce::dsp::Complex<float>> spectrum ((size_t) fftSize);

    std::vector<float> magnitude ((size_t) numBins), phase ((size_t) numBins);
    std::vector<float> outMagnitude ((size_t) numBins), outPhase ((size_t) numBins);
    std::vector<float> bestMagnitude ((size_t) numBins), bestOmega ((size_t) numBins);
    std::vector<float> lastPhase ((size_t) numBins, 0.0f);
    std::vector<float> phaseSum ((size_t) numBins, 0.0f);

    std::vector<float> result ((size_t) n, 0.0f);
    std::vector<float> windowSum ((size_t) n, 0.0f);

    const double twoPi = juce::MathConstants<double>::twoPi;
    const double radiansPerBin = twoPi / (double) fftSize;

    // Per-frame shift ratio, smoothed hard: a jittery ratio makes the vocoder
    // smear harmonics between frames and the pitch stops being stable.
    const double frameSeconds = track.hopSeconds;
    const int numFrames = track.getNumFrames();
    std::vector<float> ratio ((size_t) juce::jmax (1, numFrames), 1.0f);
    std::vector<float> filled ((size_t) ratio.size(), 0.0f);

    for (int f = 0; f < numFrames; ++f)
        if (track.voiced[(size_t) f] != 0 && track.f0[(size_t) f] > 40.0f)
            filled[(size_t) f] = (float) juce::jlimit (0.25, 4.0, targetHz / (double) track.f0[(size_t) f]);

    // Fill unvoiced frames from the nearest voiced neighbour.
    int lastVoiced = -1;
    for (int f = 0; f < numFrames; ++f)
    {
        if (filled[(size_t) f] > 0.0f)
            lastVoiced = f;
        else if (lastVoiced >= 0)
            filled[(size_t) f] = filled[(size_t) lastVoiced];
    }
    for (int f = numFrames - 1; f >= 0; --f)
        if (filled[(size_t) f] <= 0.0f)
            filled[(size_t) f] = (f + 1 < numFrames) ? filled[(size_t) (f + 1)] : 1.0f;

    // Median smoothing over 9 frames.
    for (int f = 0; f < numFrames; ++f)
    {
        float window[9];
        int count = 0;
        for (int k = juce::jmax (0, f - 4); k <= juce::jmin (numFrames - 1, f + 4); ++k)
            window[count++] = filled[(size_t) k];
        std::sort (window, window + count);
        ratio[(size_t) f] = window[count / 2];
    }

    juce::ignoreUnused (frameSeconds);

    for (int start = 0; start < n; start += hop)
    {
        for (int i = 0; i < fftSize; ++i)
        {
            const int index = start + i;
            timeData[(size_t) i] = { index < n ? x[index] * window[(size_t) i] : 0.0f, 0.0f };
        }

        fft.perform (timeData.data(), spectrum.data(), false);

        for (int k = 0; k < numBins; ++k)
        {
            magnitude[(size_t) k] = std::abs (spectrum[(size_t) k]);
            phase[(size_t) k] = std::arg (spectrum[(size_t) k]);
        }

        const int centre = juce::jlimit (0, n - 1, start + fftSize / 2);
        const int frameIndex = juce::jlimit (0, (int) ratio.size() - 1,
                                             (int) std::lround ((double) centre / sampleRate / track.hopSeconds));
        const double shift = (double) ratio[(size_t) frameIndex];

        std::fill (outMagnitude.begin(), outMagnitude.end(), 0.0f);
        std::fill (outPhase.begin(), outPhase.end(), 0.0f);
        std::fill (bestMagnitude.begin(), bestMagnitude.end(), 0.0f);
        std::fill (bestOmega.begin(), bestOmega.end(), 0.0f);

        for (int k = 1; k < numBins - 1; ++k)
        {
            const double position = (double) k * shift;
            const int j0 = (int) std::floor (position);
            const double frac = position - (double) j0;

            // Instantaneous frequency of this source bin, then scaled by the shift.
            const double expected = radiansPerBin * (double) k * (double) hop;
            double delta = (double) phase[(size_t) k] - (double) lastPhase[(size_t) k] - expected;
            delta -= twoPi * std::round (delta / twoPi);

            const double omega = radiansPerBin * (double) k + delta / (double) hop;
            const float shiftedOmega = (float) (omega * shift);

            // Spread the magnitude over both neighbouring output bins, otherwise
            // an upshift leaves holes in the spectrum.
            for (int step = 0; step < 2; ++step)
            {
                const int j = j0 + step;
                if (j < 1 || j >= numBins - 1)
                    continue;

                const float weight = (step == 0) ? (float) (1.0 - frac) : (float) frac;
                if (weight <= 0.0f)
                    continue;

                outMagnitude[(size_t) j] += magnitude[(size_t) k] * weight;

                const float energy = magnitude[(size_t) k] * weight;
                if (energy > bestMagnitude[(size_t) j])
                {
                    bestMagnitude[(size_t) j] = energy;
                    bestOmega[(size_t) j] = shiftedOmega;
                }
            }
        }

        for (int k = 0; k < numBins; ++k)
            lastPhase[(size_t) k] = phase[(size_t) k];

        for (int j = 0; j < numBins; ++j)
        {
            phaseSum[(size_t) j] += bestOmega[(size_t) j] * (float) hop;
            outPhase[(size_t) j] = phaseSum[(size_t) j];
        }

        for (int j = 0; j < numBins; ++j)
            spectrum[(size_t) j] = std::polar (outMagnitude[(size_t) j], outPhase[(size_t) j]);

        for (int j = 1; j < fftSize / 2; ++j)
            spectrum[(size_t) (fftSize - j)] = std::conj (spectrum[(size_t) j]);

        fft.perform (spectrum.data(), timeData.data(), true);

        for (int i = 0; i < fftSize; ++i)
        {
            const int index = start + i;
            if (index >= n)
                break;

            result[(size_t) index] += timeData[(size_t) i].real() * window[(size_t) i];
            windowSum[(size_t) index] += window[(size_t) i] * window[(size_t) i];
        }
    }

    out.setSize (1, n, false, true, true);
    auto* dst = out.getWritePointer (0);

    for (int i = 0; i < n; ++i)
        dst[i] = windowSum[(size_t) i] > 1.0e-4f ? result[(size_t) i] / windowSum[(size_t) i] : 0.0f;

    juce::ignoreUnused (sampleRate);
}

} // namespace dmt
