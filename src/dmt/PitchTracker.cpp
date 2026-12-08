#include "PitchTracker.h"

#include <algorithm>
#include <cmath>

namespace dmt
{

float PitchTrack::at (int sampleIndex) const noexcept
{
    if (f0.empty())
        return 0.0f;

    const double seconds = (double) sampleIndex / sampleRate;
    const int frame = (int) (seconds / hopSeconds);

    if (frame < 0 || frame >= (int) f0.size())
        return 0.0f;

    return voiced[(size_t) frame] != 0 ? f0[(size_t) frame] : 0.0f;
}

namespace
{
    /** Decimate to ~8 kHz with a short box filter; enough for f0 up to 400 Hz. */
    std::vector<float> decimate (const juce::AudioBuffer<float>& mono, double sampleRate,
                                 double& rateOut, int& stepOut)
    {
        const int step = juce::jmax (1, (int) std::lround (sampleRate / 8000.0));
        stepOut = step;
        rateOut = sampleRate / (double) step;

        const int n = mono.getNumSamples();
        std::vector<float> out ((size_t) (n / step + 1), 0.0f);

        if (mono.getNumChannels() == 0)
            return out;

        const auto* src = mono.getReadPointer (0);

        for (size_t i = 0; i < out.size(); ++i)
        {
            const int start = (int) i * step;
            float sum = 0.0f;
            int count = 0;

            for (int k = 0; k < step && start + k < n; ++k)
            {
                sum += src[start + k];
                ++count;
            }

            out[i] = count > 0 ? sum / (float) count : 0.0f;
        }

        return out;
    }

    float medianOf (std::vector<float> values)
    {
        if (values.empty())
            return 0.0f;
        std::sort (values.begin(), values.end());
        return values[values.size() / 2];
    }
}

PitchTrack analysePitch (const juce::AudioBuffer<float>& mono, double sampleRate)
{
    PitchTrack track;
    track.sampleRate = sampleRate;

    if (mono.getNumSamples() < 2048 || sampleRate <= 0.0)
        return track;

    double rate = 0.0;
    int step = 1;
    const auto signal = decimate (mono, sampleRate, rate, step);

    track.hopSeconds = 0.01;
    const int hop = juce::jmax (1, (int) std::lround (rate * track.hopSeconds));
    const int frameLength = juce::jmax (hop * 2, (int) std::lround (rate * 0.04));

    const int minLag = juce::jmax (2, (int) std::floor (rate / 400.0));
    const int maxLag = juce::jmin (frameLength - 1, (int) std::ceil (rate / 60.0));

    if (maxLag <= minLag + 2)
        return track;

    const int numSamples = (int) signal.size();
    const int numFrames = juce::jmax (0, (numSamples - frameLength) / hop + 1);

    track.frameLength = frameLength;
    track.f0.resize ((size_t) numFrames, 0.0f);
    track.voiced.resize ((size_t) numFrames, 0);

    float peakEnergy = 0.0f;
    for (int f = 0; f < numFrames; ++f)
        for (int i = 0; i < frameLength; ++i)
            peakEnergy = juce::jmax (peakEnergy, std::abs (signal[(size_t) (f * hop + i)]));

    if (peakEnergy < 1.0e-4f)
        return track;

    for (int f = 0; f < numFrames; ++f)
    {
        const float* frame = signal.data() + (size_t) (f * hop);

        double mean = 0.0;
        for (int i = 0; i < frameLength; ++i)
            mean += frame[i];
        mean /= (double) frameLength;

        double energy = 0.0;
        for (int i = 0; i < frameLength; ++i)
        {
            const double v = frame[i] - mean;
            energy += v * v;
        }

        const double rms = std::sqrt (energy / (double) frameLength);
        if (rms < peakEnergy * 0.02 || energy < 1.0e-9)
            continue;

        // Normalised autocorrelation over the plausible f0 range.
        std::vector<double> corr ((size_t) (maxLag - minLag + 1), 0.0);

        for (int lag = minLag; lag <= maxLag; ++lag)
        {
            double sum = 0.0;
            const int count = frameLength - lag;
            for (int i = 0; i < count; ++i)
                sum += (frame[i] - mean) * (frame[i + lag] - mean);
            corr[(size_t) (lag - minLag)] = sum / energy;
        }

        double best = 0.0;
        int bestLag = minLag;
        for (int lag = minLag; lag <= maxLag; ++lag)
        {
            const double v = corr[(size_t) (lag - minLag)];
            if (v > best)
            {
                best = v;
                bestLag = lag;
            }
        }

        if (best < 0.35)
            continue;

        // Prefer the first strong peak so we do not lock onto a subharmonic.
        int chosen = bestLag;
        for (int lag = minLag + 1; lag < bestLag; ++lag)
        {
            const double v = corr[(size_t) (lag - minLag)];
            if (v > 0.5 * best && v >= corr[(size_t) (lag - 1 - minLag)]
                && v >= corr[(size_t) (lag + 1 - minLag)])
            {
                chosen = lag;
                break;
            }
        }

        double refined = (double) chosen;
        if (chosen > minLag && chosen < maxLag)
        {
            const double a = corr[(size_t) (chosen - 1 - minLag)];
            const double b = corr[(size_t) (chosen - minLag)];
            const double c = corr[(size_t) (chosen + 1 - minLag)];
            const double denom = a - 2.0 * b + c;
            if (std::abs (denom) > 1.0e-12)
                refined += 0.5 * (a - c) / denom;
        }

        const float hz = (float) (rate / refined);
        if (hz < 55.0f || hz > 420.0f)
            continue;

        track.f0[(size_t) f] = hz;
        track.voiced[(size_t) f] = 1;
    }

    // Median smoothing (5 frames) removes single-frame octave jumps.
    std::vector<float> smoothed = track.f0;
    for (int f = 0; f < numFrames; ++f)
    {
        if (track.voiced[(size_t) f] == 0)
            continue;

        std::vector<float> window;
        for (int k = juce::jmax (0, f - 2); k <= juce::jmin (numFrames - 1, f + 2); ++k)
            if (track.voiced[(size_t) k] != 0)
                window.push_back (track.f0[(size_t) k]);

        if (! window.empty())
            smoothed[(size_t) f] = medianOf (window);
    }
    track.f0.swap (smoothed);

    // Fill short unvoiced gaps from both sides.
    for (int f = 0; f < numFrames; ++f)
    {
        if (track.voiced[(size_t) f] != 0)
            continue;

        int left = f - 1, right = f + 1;
        while (left >= 0 && track.voiced[(size_t) left] == 0) --left;
        while (right < numFrames && track.voiced[(size_t) right] == 0) ++right;

        if (left >= 0 && right < numFrames && (right - left) <= 3)
        {
            track.f0[(size_t) f] = 0.5f * (track.f0[(size_t) left] + track.f0[(size_t) right]);
            track.voiced[(size_t) f] = 1;
        }
    }

    std::vector<float> voicedValues;
    for (int f = 0; f < numFrames; ++f)
        if (track.voiced[(size_t) f] != 0)
            voicedValues.push_back (track.f0[(size_t) f]);

    if (! voicedValues.empty())
    {
        track.medianF0 = medianOf (voicedValues);
        track.minF0 = *std::min_element (voicedValues.begin(), voicedValues.end());
        track.maxF0 = *std::max_element (voicedValues.begin(), voicedValues.end());
    }

    juce::ignoreUnused (step);
    return track;
}

} // namespace dmt
