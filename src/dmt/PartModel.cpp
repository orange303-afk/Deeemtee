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

juce::int64 PartModel::addNote (double startBeat, double lengthBeats, int midiNote, const juce::String& text)
{
    const juce::int64 id = nextId++;
    commit ([&] (std::vector<PhraseNote>& notes)
    {
        PhraseNote n;
        n.id = id;
        n.startBeat = juce::jmax (0.0, startBeat);
        n.lengthBeats = juce::jmax (0.0625, lengthBeats);
        n.midiNote = midiNote;
        n.text = text;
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
                n.midiNote = midiNote;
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
