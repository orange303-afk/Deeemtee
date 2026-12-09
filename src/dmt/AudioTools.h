#pragma once

#include <juce_audio_basics/juce_audio_basics.h>
#include <array>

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

/** Active-RMS loudness normalization with a peak ceiling so short syllables
    and full phrases match in perceived loudness without clipping. */
void normalizeLoudness (juce::AudioBuffer<float>& mono,
                        float targetRms = 0.18f,
                        float peakCeiling = 0.72f);

/** Computes a compact 64-bin peak waveform preview for UI rendering. */
std::array<float, 64> buildWaveformPreview (const juce::AudioBuffer<float>& buffer);

/** Copies mono into a stereo buffer. */
void monoToStereo (const juce::AudioBuffer<float>& mono, juce::AudioBuffer<float>& stereo);

} // namespace dmt::audio
