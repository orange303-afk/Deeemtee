#include "PitchTracker.h"

#include <algorithm>
#include <cmath>

namespace dmt
{

float PitchTrack::at (int sampleIndex) const noexcept
{
    if (f0.empty())
        return 0.0f;

    // Frame `f` spans [f*hop, f*hop + frameLength], so its centre is at
    // f*hop + frameLength/2 (0.02 s for a 40 ms analysis window).
    const double seconds = (double) sampleIndex / sampleRate - 0.02;
    const int frame = juce::jlimit (0, (int) f0.size() - 1, (int) std::lround (seconds / hopSeconds));

    return voiced[(size_t) frame] != 0 ? f0[(size_t) frame] : 0.0f;
}

namespace
{
    /** Decimate to ~8 kHz with a 2-pass triangular low-pass filter to reduce aliasing. */
    std::vector<float> decimate (const juce::AudioBuffer<float>& mono, double sampleRate,
                                 double& rateOut, int& stepOut)
    {
        const int step = juce::jmax (1, (int) std::lround (sampleRate / 8000.0));
        stepOut = step;
        rateOut = sampleRate / (double) step;

        const int n = mono.getNumSamples();
        std::vector<float> out ((size_t) (n / step + 1), 0.0f);

        if (mono.getNumChannels() == 0 || n <= 0)
            return out;

        const auto* src = mono.getReadPointer (0);
        const int radius = step;

        for (size_t i = 0; i < out.size(); ++i)
        {
            const int centre = (int) i * step;
            double sum = 0.0;
            double wsum = 0.0;
            for (int k = -radius; k <= radius; ++k)
            {
                const int idx = centre + k;
                if (idx < 0 || idx >= n)
                    continue;
                const double w = 1.0 - (double) std::abs (k) / (double) (radius + 1);
                sum += (double) src[idx] * w;
                wsum += w;
            }
            out[i] = wsum > 0.0 ? (float) (sum / wsum) : 0.0f;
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

    if (mono.getNumSamples() < 1024 || sampleRate <= 0.0)
        return track;

    double rate = 0.0;
    int step = 1;
    const auto signal = decimate (mono, sampleRate, rate, step);

    track.hopSeconds = 0.01;
    const int hop = juce::jmax (1, (int) std::lround (rate * track.hopSeconds));
    const int frameLength = juce::jmax (hop * 2, (int) std::lround (rate * 0.04));

    const int minLag = juce::jmax (2, (int) std::floor (rate / 650.0));
    const int maxLag = juce::jmin (frameLength - 4, (int) std::ceil (rate / 48.0));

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

    std::vector<double> diff ((size_t) (maxLag + 1), 0.0);
    std::vector<double> cmndf ((size_t) (maxLag + 1), 1.0);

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

        // YIN cumulative mean normalized difference function (octave-error resistant).
        diff[0] = 0.0;
        cmndf[0] = 1.0;
        double runningSum = 0.0;

        for (int lag = 1; lag <= maxLag; ++lag)
        {
            double sum = 0.0;
            const int count = frameLength - lag;
            for (int i = 0; i < count; ++i)
            {
                const double d = (frame[i] - mean) - (frame[i + lag] - mean);
                sum += d * d;
            }
            diff[(size_t) lag] = sum / (double) count;
            runningSum += diff[(size_t) lag];
            cmndf[(size_t) lag] = runningSum > 1.0e-12
                                      ? diff[(size_t) lag] * (double) lag / runningSum
                                      : 1.0;
        }

        // First dip below YIN threshold (0.10) avoids subharmonic lock while
        // rejecting weak H2 dips on voices with strong 2nd harmonic (like BadNews).
        int chosen = -1;
        for (int lag = minLag; lag < maxLag; ++lag)
        {
            if (cmndf[(size_t) lag] < 0.10)
            {
                while (lag + 1 < maxLag && cmndf[(size_t) (lag + 1)] < cmndf[(size_t) lag])
                    ++lag;
                chosen = lag;
                break;
            }
        }

        if (chosen < 0)
        {
            double bestVal = 1.0;
            for (int lag = minLag; lag <= maxLag; ++lag)
            {
                if (cmndf[(size_t) lag] < bestVal)
                {
                    bestVal = cmndf[(size_t) lag];
                    chosen = lag;
                }
            }
            if (bestVal > 0.35)
                continue;
        }
        else if (cmndf[(size_t) chosen] > 0.06 && chosen * 2 < maxLag)
        {
            // Only guard against 2nd-harmonic lock when the first dip is weak (> 0.06);
            // a clean fundamental dip (< 0.06) must never be dropped an octave to 2*T.
            int bestDouble = chosen * 2;
            for (int k = juce::jmax (minLag, chosen * 2 - 2); k <= juce::jmin (maxLag, chosen * 2 + 2); ++k)
                if (cmndf[(size_t) k] < cmndf[(size_t) bestDouble])
                    bestDouble = k;
            if (cmndf[(size_t) bestDouble] < cmndf[(size_t) chosen] * 0.35)
                chosen = bestDouble;
        }

        double refined = (double) chosen;
        if (chosen > minLag && chosen < maxLag)
        {
            const double a = cmndf[(size_t) (chosen - 1)];
            const double b = cmndf[(size_t) chosen];
            const double c = cmndf[(size_t) (chosen + 1)];
            const double denom = a - 2.0 * b + c;
            if (std::abs (denom) > 1.0e-12)
                refined += 0.5 * (a - c) / denom;
        }

        const float hz = (float) (rate / refined);
        if (hz < 46.0f || hz > 660.0f)
            continue;

        track.f0[(size_t) f] = hz;
        track.voiced[(size_t) f] = 1;
    }

    // Median smoothing (5 frames) removes isolated octave jumps.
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
