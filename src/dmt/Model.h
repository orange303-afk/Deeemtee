#pragma once

#include <juce_core/juce_core.h>
#include <memory>
#include <vector>

namespace dmt
{

/** One phrase or syllable typed into a note of the piano roll. */
struct PhraseNote
{
    juce::int64 id = 0;
    double startBeat = 0.0;
    double lengthBeats = 1.0;
    int midiNote = 60;
    float velocity = 0.85f;
    juce::String text;
    juce::String voiceId; // empty => inherit global track voice

    bool sameContent (const PhraseNote& o) const noexcept
    {
        return startBeat == o.startBeat
            && lengthBeats == o.lengthBeats
            && midiNote == o.midiNote
            && velocity == o.velocity
            && text == o.text
            && voiceId == o.voiceId;
    }

    double endBeat() const noexcept { return startBeat + lengthBeats; }
};

/** Immutable snapshot of the part, published to the render manager. */
struct PartSnapshot
{
    std::vector<PhraseNote> notes;

    const PhraseNote* find (juce::int64 id) const noexcept
    {
        for (auto& n : notes)
            if (n.id == id)
                return &n;
        return nullptr;
    }

    double endBeat() const noexcept
    {
        double e = 0.0;
        for (auto& n : notes)
            e = juce::jmax (e, n.endBeat());
        return e;
    }
};

using PartPtr = std::shared_ptr<const PartSnapshot>;

enum class SpeechMode
{
    speech = 0, // phrase keeps its natural length, note sets start
    fit = 1,    // phrase is smartly stretched to match note length
    chop = 2    // phrase is gated/chopped at note length
};

enum class SynthEngineMode
{
    autoEngine = 0,       // WORLD for vocal voices, Signalsmith Stretch for poly/FX voices
    vocalWorld = 1,       // WORLD vocoder (f0 + CheapTrick formants + D4C aperiodicity)
    polyStretch = 2,      // Signalsmith Stretch (phase-locked polyphonic/FX pitch & time)
    samplerVarispeed = 3  // Classic 1998 sampler varispeed resampling (+ optional stretch)
};

enum class VoicePlayMode
{
    poly = 0,
    mono = 1,
    legato = 2
};

/** One line of text in MIDI Script mode (one line = one playable phrase). */
struct MidiScriptLine
{
    int lineIndex = 0; // 0-based line number in the text editor
    juce::String text;
};

/** Pitch a note is sung at without any processing: C4. */
constexpr int kNaturalNote = 60;

inline double noteToSemitones (int midiNote) noexcept
{
    return (double) (midiNote - kNaturalNote);
}

inline double midiNoteToHz (int midiNote) noexcept
{
    return 440.0 * std::pow (2.0, (double) (midiNote - 69) / 12.0);
}

} // namespace dmt
