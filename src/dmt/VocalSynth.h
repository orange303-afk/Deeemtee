#pragma once

#include "Model.h"
#include <juce_audio_basics/juce_audio_basics.h>
#include <memory>
#include <vector>

namespace dmt
{

/**
    Level-1 cached acoustic analysis of a rendered TTS phrase.
    Computed once per (voiceId, text, sapiRate, sampleRate) and reused whenever
    a note is moved in pitch, resized, or its formant/vibrato controls change.
*/
struct AnalyzedSpeech
{
    juce::AudioBuffer<float> rawMono; // trimmed, at analysis sampleRate
    double sampleRate = 44100.0;

    // WORLD analysis parameters
    bool hasWorld = false;
    int f0Length = 0;
    int fftSize = 0;
    int numBins = 0;
    double framePeriodMs = 5.0;

    std::vector<double> temporalPositions;
    std::vector<double> f0;
    std::vector<double> spectrogramFlat;   // f0Length * numBins
    std::vector<double> aperiodicityFlat;  // f0Length * numBins
    std::vector<float> frameEnergy;        // RMS energy per frame
    std::vector<float> stretchWeight;      // high on steady vowels, low on consonants

    double medianF0 = 0.0;
};

struct SynthParams
{
    SynthEngineMode engineMode = SynthEngineMode::autoEngine;
    SpeechMode speechMode = SpeechMode::fit;
    bool forcePitch = true;

    int midiNote = 60;
    int glideFromMidiNote = -1; // -1 => no glide
    double glideSeconds = 0.075;

    double targetDurationSeconds = 0.0; // <= 0 => natural duration
    double formantShiftSemitones = 0.0; // -12..+12
    double formantLink = 0.0;           // 0..1 (1 = classic sampler chipmunk shift)
    double vibratoDepthCents = 12.0;    // 0..80
    double vibratoRateHz = 5.4;         // 3..8
    double robotize = 0.15;             // 0..1 (reduces aperiodicity on voiced frames)

    // Optional normalized slice [sliceStart, sliceEnd] in 0..1 for hyphen-linked syllable chains.
    double sliceStart = 0.0;
    double sliceEnd = 1.0;

    juce::String voiceNameHint; // used by Auto engine to distinguish vocal vs poly/FX voices
};

/** Returns true if a MacinTalk/SAPI voice is polyphonic, chordal, or FM-based
    (better suited to Signalsmith Stretch in Auto mode). */
bool isPolyphonicVoiceName (const juce::String& voiceIdOrName);

/** Runs WORLD analysis (Harvest/DIO+StoneMask + CheapTrick + D4C) and computes
    vowel-aware stretch weights on a trimmed mono phrase. Thread-safe. */
std::shared_ptr<const AnalyzedSpeech> analyseSpeech (const juce::AudioBuffer<float>& rawMono,
                                                     double sampleRate,
                                                     bool runWorldAnalysis = true);

/** Computes syllable split points (in normalized 0..1 coordinates) for a phrase
    that is distributed across `numSyllables` hyphen-linked notes. */
std::vector<double> findSyllableBoundaries (const AnalyzedSpeech& speech, int numSyllables);

/** Synthesizes a pitched and time-mapped mono audio buffer from an AnalyzedSpeech
    using WORLD, Signalsmith Stretch, or classic Sampler Varispeed. */
void synthesizeVocal (const AnalyzedSpeech& speech,
                      const SynthParams& params,
                      juce::AudioBuffer<float>& outMono);

} // namespace dmt
