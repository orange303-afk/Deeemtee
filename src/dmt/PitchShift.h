#pragma once

#include "PitchTracker.h"

namespace dmt
{

/**
    Forces every voiced part of the phrase onto one frequency with a phase
    vocoder, keeping the duration. Unlike time-domain PSOLA this does not repeat
    grains, so it does not add high-frequency grit when shifting up a lot.
    Formants move with the shift; call audio::matchSpectralEnvelope afterwards
    to put them back.
*/
void flattenPitch (const juce::AudioBuffer<float>& in,
                   const PitchTrack& track,
                   double targetHz,
                   double sampleRate,
                   juce::AudioBuffer<float>& out);

} // namespace dmt
