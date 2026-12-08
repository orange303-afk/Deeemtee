#pragma once

#include <juce_core/juce_core.h>
#include <memory>
#include <vector>

namespace dmt
{

/** One phrase typed into a note of the piano roll. */
struct PhraseNote
{
    juce::int64 id = 0;
    double startBeat = 0.0;
    double lengthBeats = 1.0;
    int midiNote = 60;
    float velocity = 0.8f;
    juce::String text;

    bool sameContent (const PhraseNote& o) const noexcept
    {
        return startBeat == o.startBeat
            && lengthBeats == o.lengthBeats
            && midiNote == o.midiNote
            && velocity == o.velocity
            && text == o.text;
    }

    double endBeat() const noexcept { return startBeat + lengthBeats; }
};

/** Immutable snapshot of the part, published to the audio thread. */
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
    speech = 0, // phrase keeps its natural length, note only sets the start
    fit = 1     // phrase is time-stretched to the note length
};

/** Pitch a note is sung at without any processing: C4. */
constexpr int kNaturalNote = 60;

inline double noteToSemitones (int midiNote) noexcept
{
    return (double) (midiNote - kNaturalNote);
}

} // namespace dmt
