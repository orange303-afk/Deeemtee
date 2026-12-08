#pragma once

#include "PitchTracker.h"

namespace dmt
{

/**
    TD-PSOLA resynthesis that forces every voiced part of the phrase onto one
    frequency, keeping the formants of the original voice. It also sets the
    output length, so pitch and duration are handled in one pass - no separate
    time stretcher is needed when the pitch is forced.
*/
void retuneToPitch (const juce::AudioBuffer<float>& in,
                    const PitchTrack& track,
                    double targetHz,
                    int outputLength,
                    double sampleRate,
                    juce::AudioBuffer<float>& out);

} // namespace dmt
