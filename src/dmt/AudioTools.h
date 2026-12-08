#pragma once

#include <juce_audio_basics/juce_audio_basics.h>

namespace dmt::audio
{

/** Resamples `in` with the given input-samples-per-output-sample speed.
    speed > 1 raises pitch and shortens the result. Output is mono. */
void resample (const juce::AudioBuffer<float>& in, double speed,
               juce::AudioBuffer<float>& out, int numOutSamples);

/** WSOLA time stretch: keeps pitch, changes length to `numOutSamples`. */
void timeStretch (const juce::AudioBuffer<float>& in, int numOutSamples,
                  juce::AudioBuffer<float>& out);

/** Short fade at both ends so a phrase never clicks when it starts or stops. */
void applyEdgeFades (juce::AudioBuffer<float>& buffer, double sampleRate,
                     double fadeSeconds = 0.004);

/** Removes leading and trailing silence so a phrase starts tight on the beat. */
void trimSilence (juce::AudioBuffer<float>& buffer, float threshold = 0.002f,
                  double sampleRate = 44100.0);

/** Copies mono into a stereo buffer. */
void monoToStereo (const juce::AudioBuffer<float>& mono, juce::AudioBuffer<float>& stereo);

/**
    Matches the long-term spectral envelope of `signal` to `reference`.
    Used after a pitch shift by resampling: the resample moves the formants up,
    this filter puts them back where the voice had them, so the timbre survives.
*/
void matchSpectralEnvelope (juce::AudioBuffer<float>& signal,
                            const juce::AudioBuffer<float>& reference,
                            double sampleRate);

} // namespace dmt::audio
