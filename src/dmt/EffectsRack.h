#pragma once

#include <juce_audio_basics/juce_audio_basics.h>
#include <juce_dsp/juce_dsp.h>
#include <vector>

namespace dmt
{

struct FxParams
{
    // Stereo Width / Chorus Doubler
    float stereoWidth = 0.15f; // 0..1

    // Voice clarity / warmth
    float warmthDrive = 0.12f; // 0..1
};

/**
    Real-time safe vocal polish stage:
      1. Voice clarity HPF (88 Hz) + gentle presence peak + soft warmth
      2. Modulated Stereo Doubler / Haas Chorus

    Zero allocations in process(). Pre-allocated in prepare().
*/
class EffectsRack
{
public:
    EffectsRack() = default;

    void prepare (double sampleRate, int maxBlockSize);
    void reset();

    void process (juce::AudioBuffer<float>& stereoBuffer, const FxParams& params);

private:
    double sr = 44100.0;

    // 1. Voice clarity filters (per channel)
    juce::dsp::IIR::Filter<float> hpf[2];
    juce::dsp::IIR::Filter<float> presence[2];

    // 2. Stereo doubler / chorus (short modulated delay, up to 50 ms)
    std::vector<float> chorusBufL, chorusBufR;
    int chorusWrite = 0;
    int chorusSize = 1;
    double chorusPhase = 0.0;

    juce::LinearSmoothedValue<float> smoothWidth { 0.0f };
};

} // namespace dmt
