#pragma once

#include "Model.h"
#include <functional>

namespace dmt
{

/** Message-thread model of the part with a small snapshot based undo stack. */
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

    juce::int64 addNote (double startBeat, double lengthBeats, int midiNote, const juce::String& text);
    void removeNote (juce::int64 id);
    void setText (juce::int64 id, const juce::String& text);
    void setPosition (juce::int64 id, double startBeat, int midiNote);
    void setLength (juce::int64 id, double lengthBeats);

    void replaceAll (std::vector<PhraseNote> notes);
    void clear();

    std::function<void()> onChanged;

private:
    void pushUndo();
    void commit (const std::function<void (std::vector<PhraseNote>&)>& mutate);

    std::vector<PhraseNote> notes;
    PartPtr current;
    std::vector<PartPtr> undoStack, redoStack;
    bool inTransaction = false;
    juce::int64 nextId = 1;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (PartModel)
};

} // namespace dmt
