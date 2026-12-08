#pragma once

#include "Model.h"
#include "SpeechEngine.h"

#include <atomic>
#include <map>

namespace dmt
{

/** A phrase rendered, pitch-shifted and (in Fit mode) stretched, at the
    project sample rate, ready for the audio thread to mix. */
struct Clip
{
    juce::AudioBuffer<float> buffer; // stereo
    double sampleRate = 44100.0;
};

struct PlanNote
{
    juce::int64 id = 0;
    double startBeat = 0.0;
    double lengthBeats = 0.0;
    int midiNote = 60;
    float velocity = 1.0f;
    bool hasText = false;
    std::shared_ptr<const Clip> clip; // null while the phrase is still rendering
};

/** Immutable playback plan read by the audio thread. */
struct PlaybackPlan
{
    std::vector<PlanNote> notes;
};

/**
    Renders phrases in the background and publishes immutable playback plans.

    The audio thread only ever reads the atomic plan pointer; clips and plans
    are freed on the message thread once the audio thread has moved on.
*/
class RenderManager : private juce::Thread
{
public:
    explicit RenderManager (std::unique_ptr<SpeechEngine> engineToOwn);
    ~RenderManager() override;

    SpeechEngine& getEngine() noexcept { return *engine; }
    const SpeechEngine& getEngine() const noexcept { return *engine; }

    // Settings (message thread)
    void setSampleRate (double newSampleRate);
    void setTempo (double bpm);
    void setMode (SpeechMode newMode);
    void setForcePitch (bool shouldForce);
    void setRatePercent (int percent);
    void setVoice (const juce::String& voiceId);
    void setPart (PartPtr newPart);

    // Audio thread
    const PlaybackPlan* getPlan() const noexcept { return plan.load (std::memory_order_acquire); }
    void audioBlockDone() noexcept { blocks.fetch_add (1, std::memory_order_release); }
    void collectGarbage();

    /** True when a clip for this note is already rendered and cached. */
    bool hasClipFor (const PhraseNote& note) const
    {
        const juce::ScopedLock sl (lock);
        return clips.find (makeKey (note)) != clips.end();
    }

    // Editor / status
    bool isBusy() const noexcept { return busy.load(); }
    int getPendingCount() const noexcept { return pending.load(); }
    juce::String getLastError() const;

    /** Renders one phrase synchronously. Only for non-realtime rendering. */
    std::shared_ptr<const Clip> renderNow (const PhraseNote& note);

    /** Blocks until every phrase in the current part has a clip. Non-realtime only. */
    void ensureAllRendered();

private:
    void run() override;
    juce::String makeKey (const PhraseNote& note) const;
    std::shared_ptr<const Clip> build (const PhraseNote& note, juce::String& error);
    void publish();
    void prune();
    void trigger();

    std::unique_ptr<SpeechEngine> engine;

    mutable juce::CriticalSection lock;
    PartPtr part;
    double sampleRate = 44100.0;
    double tempo = 120.0;
    SpeechMode mode = SpeechMode::speech;
    bool forcePitch = true;
    int ratePercent = 0;
    juce::String voice;

    std::map<juce::String, std::shared_ptr<const Clip>> clips;
    juce::String lastError;

    std::atomic<PlaybackPlan*> plan { nullptr };

    struct Retired
    {
        PlaybackPlan* plan = nullptr;
        juce::int64 atBlock = 0;
        juce::uint32 atTime = 0;
    };
    std::vector<Retired> retired;
    juce::CriticalSection retiredLock;
    std::atomic<juce::int64> blocks { 0 };

    juce::WaitableEvent wakeUp;
    std::atomic<bool> busy { false };
    std::atomic<int> pending { 0 };

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (RenderManager)
};

} // namespace dmt
