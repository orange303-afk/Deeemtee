#pragma once

#include <juce_audio_basics/juce_audio_basics.h>
#include <vector>

namespace dmt
{

/** Per-frame fundamental frequency of a rendered phrase. */
struct PitchTrack
{
    double sampleRate = 44100.0;
    double hopSeconds = 0.01;
    int frameLength = 0;

    std::vector<float> f0;       // Hz, 0 for unvoiced frames
    std::vector<juce::uint8> voiced;

    float medianF0 = 0.0f;
    float minF0 = 0.0f;
    float maxF0 = 0.0f;

    int getNumFrames() const noexcept { return (int) f0.size(); }

    /** f0 at a sample position, 0 when unvoiced. */
    float at (int sampleIndex) const noexcept;
};

/** Autocorrelation pitch tracking on a decimated copy of the signal. */
PitchTrack analysePitch (const juce::AudioBuffer<float>& mono, double sampleRate);

} // namespace dmt
