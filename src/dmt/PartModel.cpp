#include "PartModel.h"

#include <algorithm>

namespace dmt
{

PartModel::PartModel()
{
    current = std::make_shared<PartSnapshot>();
}

void PartModel::pushUndo()
{
    undoStack.push_back (current);
    if (undoStack.size() > 64)
        undoStack.erase (undoStack.begin());
    redoStack.clear();
}

void PartModel::beginTransaction()
{
    if (! inTransaction)
    {
        pushUndo();
        inTransaction = true;
    }
}

void PartModel::commit (const std::function<void (std::vector<PhraseNote>&)>& mutate)
{
    if (! inTransaction)
        pushUndo();

    auto next = std::make_shared<PartSnapshot> (*current);
    mutate (next->notes);
    current = next;

    if (onChanged != nullptr)
        onChanged();
}

void PartModel::undo()
{
    if (undoStack.empty())
        return;

    redoStack.push_back (current);
    current = undoStack.back();
    undoStack.pop_back();

    if (onChanged != nullptr)
        onChanged();
}

void PartModel::redo()
{
    if (redoStack.empty())
        return;

    undoStack.push_back (current);
    current = redoStack.back();
    redoStack.pop_back();

    if (onChanged != nullptr)
        onChanged();
}

juce::int64 PartModel::addNote (double startBeat, double lengthBeats, int midiNote,
                                const juce::String& text, float velocity,
                                const juce::String& voiceId)
{
    const juce::int64 id = nextId++;
    commit ([&] (std::vector<PhraseNote>& notes)
    {
        PhraseNote n;
        n.id = id;
        n.startBeat = juce::jmax (0.0, startBeat);
        n.lengthBeats = juce::jmax (0.0625, lengthBeats);
        n.midiNote = juce::jlimit (24, 108, midiNote);
        n.velocity = juce::jlimit (0.05f, 1.0f, velocity);
        n.text = text;
        n.voiceId = voiceId;
        notes.push_back (n);
    });
    return id;
}

void PartModel::removeNote (juce::int64 id)
{
    commit ([&] (std::vector<PhraseNote>& notes)
    {
        notes.erase (std::remove_if (notes.begin(), notes.end(),
                                     [id] (const PhraseNote& n) { return n.id == id; }),
                     notes.end());
    });
}

void PartModel::removeNotes (const std::set<juce::int64>& ids)
{
    if (ids.empty())
        return;

    commit ([&] (std::vector<PhraseNote>& notes)
    {
        notes.erase (std::remove_if (notes.begin(), notes.end(),
                                     [&ids] (const PhraseNote& n) { return ids.count (n.id) > 0; }),
                     notes.end());
    });
}

void PartModel::setText (juce::int64 id, const juce::String& text)
{
    commit ([&] (std::vector<PhraseNote>& notes)
    {
        for (auto& n : notes)
            if (n.id == id)
                n.text = text;
    });
}

void PartModel::setPosition (juce::int64 id, double startBeat, int midiNote)
{
    commit ([&] (std::vector<PhraseNote>& notes)
    {
        for (auto& n : notes)
        {
            if (n.id == id)
            {
                n.startBeat = juce::jmax (0.0, startBeat);
                n.midiNote = juce::jlimit (24, 108, midiNote);
            }
        }
    });
}

void PartModel::setPositions (const std::vector<NoteMoveTarget>& targets)
{
    if (targets.empty())
        return;

    commit ([&] (std::vector<PhraseNote>& notes)
    {
        for (const auto& t : targets)
        {
            for (auto& n : notes)
            {
                if (n.id == t.id)
                {
                    n.startBeat = juce::jmax (0.0, t.startBeat);
                    n.midiNote = juce::jlimit (24, 108, t.midiNote);
                    break;
                }
            }
        }
    });
}

void PartModel::setLength (juce::int64 id, double lengthBeats)
{
    commit ([&] (std::vector<PhraseNote>& notes)
    {
        for (auto& n : notes)
            if (n.id == id)
                n.lengthBeats = juce::jmax (0.0625, lengthBeats);
    });
}

void PartModel::setStartAndLength (juce::int64 id, double startBeat, double lengthBeats)
{
    commit ([&] (std::vector<PhraseNote>& notes)
    {
        for (auto& n : notes)
        {
            if (n.id == id)
            {
                n.startBeat = juce::jmax (0.0, startBeat);
                n.lengthBeats = juce::jmax (0.0625, lengthBeats);
            }
        }
    });
}

void PartModel::setSpans (const std::vector<NoteSpanTarget>& targets)
{
    if (targets.empty())
        return;

    commit ([&] (std::vector<PhraseNote>& notes)
    {
        for (const auto& t : targets)
        {
            for (auto& n : notes)
            {
                if (n.id == t.id)
                {
                    n.startBeat = juce::jmax (0.0, t.startBeat);
                    n.lengthBeats = juce::jmax (0.0625, t.lengthBeats);
                    break;
                }
            }
        }
    });
}

void PartModel::setVelocity (juce::int64 id, float velocity)
{
    commit ([&] (std::vector<PhraseNote>& notes)
    {
        for (auto& n : notes)
            if (n.id == id)
                n.velocity = juce::jlimit (0.05f, 1.0f, velocity);
    });
}

void PartModel::setNoteVoice (juce::int64 id, const juce::String& voiceId)
{
    commit ([&] (std::vector<PhraseNote>& notes)
    {
        for (auto& n : notes)
            if (n.id == id)
                n.voiceId = voiceId;
    });
}

std::vector<juce::int64> PartModel::duplicateNotes (const std::set<juce::int64>& ids,
                                                    double deltaBeat, int deltaMidi)
{
    std::vector<juce::int64> created;
    if (ids.empty())
        return created;

    commit ([&] (std::vector<PhraseNote>& notes)
    {
        std::vector<PhraseNote> copies;
        for (const auto& n : notes)
        {
            if (ids.count (n.id) > 0)
            {
                PhraseNote c = n;
                c.id = nextId++;
                c.startBeat = juce::jmax (0.0, c.startBeat + deltaBeat);
                c.midiNote = juce::jlimit (24, 108, c.midiNote + deltaMidi);
                created.push_back (c.id);
                copies.push_back (std::move (c));
            }
        }
        for (auto& c : copies)
            notes.push_back (std::move (c));
    });

    return created;
}

void PartModel::replaceAll (std::vector<PhraseNote> newNotes)
{
    pushUndo();
    auto next = std::make_shared<PartSnapshot>();
    next->notes = std::move (newNotes);

    juce::int64 maxId = 0;
    for (auto& n : next->notes)
        maxId = juce::jmax (maxId, n.id);
    nextId = maxId + 1;

    current = next;

    if (onChanged != nullptr)
        onChanged();
}

void PartModel::clear()
{
    pushUndo();
    current = std::make_shared<PartSnapshot>();

    if (onChanged != nullptr)
        onChanged();
}

} // namespace dmt
