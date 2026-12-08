#include "Psola.h"

#include <algorithm>
#include <cmath>
#include <limits>

namespace dmt
{

namespace
{
    int nearestMark (const std::vector<int>& marks, int position, float period)
    {
        if (marks.empty())
            return -1;

        const auto it = std::lower_bound (marks.begin(), marks.end(), position);
        int best = -1;
        int bestDistance = std::numeric_limits<int>::max();

        if (it != marks.end())
        {
            best = *it;
            bestDistance = std::abs (*it - position);
        }

        if (it != marks.begin())
        {
            const int before = *(it - 1);
            if (std::abs (before - position) < bestDistance)
            {
                best = before;
                bestDistance = std::abs (before - position);
            }
        }

        if (period > 1.0f && (float) bestDistance > period * 2.0f)
            return -1;

        return best;
    }

    float hann (int i, int length)
    {
        if (length <= 1)
            return 1.0f;
        const float phase = (float) (i + length / 2) / (float) length;
        return 0.5f - 0.5f * std::cos (2.0f * juce::MathConstants<float>::pi * phase);
    }
}

void retuneToPitch (const juce::AudioBuffer<float>& in,
                    const PitchTrack& track,
                    double targetHz,
                    int outputLength,
                    double sampleRate,
                    juce::AudioBuffer<float>& out)
{
    out.makeCopyOf (in);

    if (in.getNumChannels() == 0 || targetHz < 40.0 || targetHz > 2000.0)
        return;

    const int n = in.getNumSamples();
    const int outLen = outputLength > 64 ? outputLength : n;

    if (n < 512 || track.getNumFrames() == 0 || track.medianF0 <= 0.0f)
        return;

    const auto* x = in.getReadPointer (0);

    // Source period per sample, with a short smoothing so the grain length does
    // not jump between frames.
    std::vector<float> period ((size_t) n, 0.0f);
    for (int i = 0; i < n; ++i)
    {
        const float f0 = track.at (i);
        if (f0 > 40.0f)
            period[(size_t) i] = (float) (sampleRate / (double) f0);
    }

    std::vector<float> smooth (period.size(), 0.0f);
    const int radius = (int) (sampleRate * 0.01);
    for (int i = 0; i < n; ++i)
    {
        if (period[(size_t) i] <= 0.0f)
            continue;

        float sum = 0.0f;
        int count = 0;
        for (int k = juce::jmax (0, i - radius); k < juce::jmin (n, i + radius); k += 8)
        {
            if (period[(size_t) k] > 0.0f)
            {
                sum += period[(size_t) k];
                ++count;
            }
        }

        smooth[(size_t) i] = count > 0 ? sum / (float) count : period[(size_t) i];
    }
    period.swap (smooth);

    // Pitch marks: follow the local period and snap to the nearest peak of a
    // lightly smoothed signal, so the search locks onto the fundamental instead
    // of one of the harmonics.
    const int smoothingSpan = juce::jmax (2, (int) (sampleRate / 1500.0));
    std::vector<float> fundamental ((size_t) n, 0.0f);
    {
        float running = 0.0f;
        for (int i = 0; i < n; ++i)
        {
            running += x[i];
            if (i >= smoothingSpan)
                running -= x[i - smoothingSpan];
            fundamental[(size_t) i] = running / (float) smoothingSpan;
        }
    }

    std::vector<int> marks;
    marks.reserve ((size_t) (n / 64 + 8));

    for (int pos = 0; pos < n;)
    {
        const float p = period[(size_t) pos];
        if (p <= 1.0f)
        {
            pos += 64;
            continue;
        }

        const int half = juce::jmax (2, (int) (p * 0.35f));
        const int from = juce::jmax (0, pos - half);
        const int to = juce::jmin (n - 1, pos + half);

        int best = from;
        float bestValue = -1.0e9f;
        for (int i = from; i <= to; ++i)
        {
            const float v = fundamental[(size_t) i];
            if (v > bestValue)
            {
                bestValue = v;
                best = i;
            }
        }

        marks.push_back (best);
        pos = best + juce::jmax (16, (int) p);
    }

    if (marks.empty())
        return;

    const int targetPeriod = juce::jmax (8, (int) std::lround (sampleRate / targetHz));
    const double timeRatio = (double) (n - 1) / (double) juce::jmax (1, outLen - 1);

    juce::AudioBuffer<float> accumulated (1, outLen);
    accumulated.clear();
    std::vector<float> windowSum ((size_t) outLen, 0.0f);

    auto* acc = accumulated.getWritePointer (0);

    for (int outPos = 0; outPos < outLen;)
    {
        // Source position this output moment maps to, so pitch and duration are
        // decoupled: grain spacing sets the pitch, the mapping sets the timing.
        const int sourcePos = juce::jlimit (0, n - 1, (int) std::lround ((double) outPos * timeRatio));
        const float sourcePeriod = period[(size_t) sourcePos];

        if (sourcePeriod > 1.0f)
        {
            const int step = targetPeriod;
            const int windowLength = (int) std::lround (2.0 * juce::jmax (sourcePeriod, (float) targetPeriod));
            const int half = juce::jmax (4, windowLength / 2);
            int center = sourcePos;

            const int mark = nearestMark (marks, sourcePos, sourcePeriod);
            if (mark >= 0)
                center = mark;

            for (int i = -half; i <= half; ++i)
            {
                const int src = center + i;
                const int dst = outPos + i;

                if (src < 0 || src >= n || dst < 0 || dst >= outLen)
                    continue;

                const float w = hann (i, windowLength);
                acc[dst] += x[src] * w;
                windowSum[(size_t) dst] += w;
            }

            outPos += step;
        }
        else
        {
            // Consonants have no pitch: resample the grain instead of copying it,
            // otherwise overlapping windows comb-filter the noise into a buzz.
            constexpr int step = 256;
            constexpr int windowLength = 512;
            const int half = windowLength / 2;
            const double sourceSpan = (double) windowLength * timeRatio;

            for (int i = -half; i <= half; ++i)
            {
                const int dst = outPos + i;
                if (dst < 0 || dst >= outLen)
                    continue;

                const double t = ((double) i + (double) half) / (double) windowLength;
                const double sp = (double) sourcePos - sourceSpan * 0.5 + t * sourceSpan;
                const int i0 = juce::jlimit (0, n - 1, (int) sp);
                const int i1 = juce::jmin (n - 1, i0 + 1);
                const float frac = (float) (sp - (double) i0);
                const float sample = juce::jmap (frac, x[i0], x[i1]);

                const float w = hann (i, windowLength);
                acc[dst] += sample * w;
                windowSum[(size_t) dst] += w;
            }

            outPos += step;
        }
    }

    out.setSize (1, outLen, false, true, true);
    auto* dst = out.getWritePointer (0);

    for (int i = 0; i < outLen; ++i)
    {
        // Hann at 50% overlap sums to 1.0; the floor keeps the faded edges from
        // being boosted into clicks.
        const float w = juce::jmax (0.25f, windowSum[(size_t) i]);
        dst[i] = acc[i] / w;
    }
}

} // namespace dmt
