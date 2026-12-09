#pragma once

#include "Model.h"
#include <functional>
#include <set>

namespace dmt
{

/** Message-thread model of the part with a snapshot-based undo stack. */
class PartModel
{
public:
    PartModel();

    PartPtr getSnapshot() const noexcept { return current; }
    const std::vector<PhraseNote>& getNotes() const noexcept { return current->notes; }

    /** Pushes the current state onto the undo stack (call once per gesture). */
    void beginTransaction();
    void endTransaction() { inTransaction = false; }

    bool canUndo() const noexcept { return ! undoStack.empty(); }
    bool canRedo() const noexcept { return ! redoStack.empty(); }
    void undo();
    void redo();

    juce::int64 addNote (double startBeat, double lengthBeats, int midiNote,
                         const juce::String& text, float velocity = 0.85f,
                         const juce::String& voiceId = {});
    void removeNote (juce::int64 id);
    void removeNotes (const std::set<juce::int64>& ids);
    void setText (juce::int64 id, const juce::String& text);
    void setPosition (juce::int64 id, double startBeat, int midiNote);
    void setLength (juce::int64 id, double lengthBeats);
    void setStartAndLength (juce::int64 id, double startBeat, double lengthBeats);
    void setVelocity (juce::int64 id, float velocity);
    void setNoteVoice (juce::int64 id, const juce::String& voiceId);

    /** Batch-updates positions from an initial snapshot of (id -> {startBeat, midiNote}). */
    struct NoteMoveTarget
    {
        juce::int64 id = 0;
        double startBeat = 0.0;
        int midiNote = 60;
    };
    void setPositions (const std::vector<NoteMoveTarget>& targets);

    /** Batch-updates start and length for multi-note resizing in a single snapshot commit. */
    struct NoteSpanTarget
    {
        juce::int64 id = 0;
        double startBeat = 0.0;
        double lengthBeats = 1.0;
    };
    void setSpans (const std::vector<NoteSpanTarget>& targets);

    /** Duplicates the given notes with an optional offset, returning the new note IDs. */
    std::vector<juce::int64> duplicateNotes (const std::set<juce::int64>& ids,
                                             double deltaBeat = 0.0, int deltaMidi = 0);

    void replaceAll (std::vector<PhraseNote> notes);
    void clear();

    std::function<void()> onChanged;

private:
    void pushUndo();
    void commit (const std::function<void (std::vector<PhraseNote>&)>& mutate);

    PartPtr current;
    std::vector<PartPtr> undoStack, redoStack;
    bool inTransaction = false;
    juce::int64 nextId = 1;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (PartModel)
};

} // namespace dmt
