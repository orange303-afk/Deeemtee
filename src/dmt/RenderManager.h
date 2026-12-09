#pragma once

#include "Model.h"
#include "SpeechEngine.h"
#include "VocalSynth.h"

#include <array>
#include <atomic>
#include <map>

namespace dmt
{

/** A phrase rendered, pitch-shifted and time-mapped at the project sample rate,
    ready for the audio thread to mix. */
struct Clip
{
    juce::AudioBuffer<float> buffer; // stereo
    double sampleRate = 44100.0;
    std::array<float, 64> waveform {};
};

struct PlanNote
{
    juce::int64 id = 0;
    double startBeat = 0.0;
    double lengthBeats = 0.0;
    int midiNote = 60;
    float velocity = 1.0f;
    bool hasText = false;
    std::shared_ptr<const Clip> clip; // null while still rendering
};

struct PlanScriptLine
{
    int lineIndex = 0;
    bool hasText = false;
    std::shared_ptr<const Clip> clip; // pre-rendered at C4 (60), natural length
    int sustainStartSample = -1;      // best steady-vowel loop start in samples
    int sustainEndSample = -1;        // best steady-vowel loop end in samples
    double baseMidiNote = 60.0;       // effective pitch of clip
};

/** Immutable playback plan read by the audio thread. */
struct PlaybackPlan
{
    juce::uint64 generation = 0;
    std::vector<PlanNote> notes;
    std::vector<PlanScriptLine> scriptLines;
};

/** Rendering parameters bundled cleanly so RenderManager and Processor stay in sync. */
struct RenderSettings
{
    SpeechMode mode = SpeechMode::fit;
    SynthEngineMode engineMode = SynthEngineMode::autoEngine;
    bool forcePitch = true;
    int ratePercent = 0;
    float formantShift = 0.0f;   // -12..+12 semitones
    float formantLink = 0.0f;    // 0..1
    float vibratoDepth = 10.0f;  // 0..80 cents
    float robotize = 0.15f;      // 0..1
    bool legatoGlide = true;
};

/**
    Renders phrases in the background with a 2-level cache and publishes
    immutable PlaybackPlans via epoch-safe atomic pointers.

    - Level-1 cache: (voiceId, text, sapiRate, sampleRate) -> AnalyzedSpeech (WORLD)
    - Level-2 cache: content key (NO note.id!) -> Clip

    The audio thread never allocates or locks; it reports the minimum plan
    generation still referenced by any playing voice so collectGarbage()
    never frees an in-use Clip (zero use-after-free).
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
    void setEngineMode (SynthEngineMode newEngine);
    void setForcePitch (bool shouldForce);
    void setRatePercent (int percent);
    void setFormantShift (float semitones);
    void setFormantLink (float linkAmount);
    void setVibratoDepth (float cents);
    void setRobotize (float amount);
    void setLegatoGlide (bool enabled);
    void setVoice (const juce::String& voiceId);
    void setPart (PartPtr newPart);
    void setMidiScriptMode (bool enabled);
    void setMidiScriptLines (std::vector<MidiScriptLine> lines);
    void setPriorityNote (juce::int64 noteId) noexcept { priorityNoteId.store (noteId, std::memory_order_release); }

    // Audio thread (lock-free, wait-free)
    const PlaybackPlan* getPlan() const noexcept { return plan.load (std::memory_order_acquire); }
    void reportAudioProgress (juce::uint64 minInUseGeneration) noexcept
    {
        minActiveGen.store (minInUseGeneration, std::memory_order_release);
        blocks.fetch_add (1, std::memory_order_release);
    }
    void collectGarbage();

    // Editor / status (lock-free read via plan or brief lock)
    bool isBusy() const noexcept { return busy.load(); }
    int getPendingCount() const noexcept { return pending.load(); }
    juce::String getLastError() const;

    /** Returns a copy of currently cached L2 clips for portable state serialization. */
    std::map<juce::String, std::shared_ptr<const Clip>> snapshotCachedClips() const;

    /** Pre-populates the L2 clip cache (e.g. from embedded DAW project state). */
    void injectCachedClips (const std::map<juce::String, std::shared_ptr<const Clip>>& injected);

    /** Renders one phrase synchronously. Only for non-realtime rendering / tests. */
    std::shared_ptr<const Clip> renderNow (const PhraseNote& note);

    /** Blocks until every phrase in the current part has a clip. Non-realtime only. */
    void ensureAllRendered();

    /** Computes the content cache key for a note (used also for clip embedding). */
    juce::String getCacheKeyForNote (juce::int64 noteId) const;

private:
    struct ResolvedNoteJob
    {
        PhraseNote note;
        juce::String effectiveVoice;
        juce::String speakText;       // joined phrase for hyphen-linked syllable chains
        double sliceStart = 0.0;
        double sliceEnd = 1.0;
        int chainIndex = 0;
        int chainCount = 1;
        int glideFromMidi = -1;
        juce::String cacheKey;
    };

    struct ScriptClipEntry
    {
        std::shared_ptr<const Clip> clip;
        int sustainStartSample = -1;
        int sustainEndSample = -1;
        double baseMidiNote = 60.0;
    };

    void run() override;
    std::vector<ResolvedNoteJob> resolvePartJobs (const PartSnapshot& snapshot,
                                                  const RenderSettings& s,
                                                  const juce::String& globalVoice,
                                                  double sr, double bpm) const;
    juce::String makeContentKey (const ResolvedNoteJob& job, const RenderSettings& s,
                                 double sr, double bpm) const;
    juce::String makeScriptKey (const juce::String& text, const RenderSettings& s,
                                const juce::String& globalVoice, double sr) const;
    std::shared_ptr<const AnalyzedSpeech> getOrAnalyse (const juce::String& voiceId,
                                                        const juce::String& text,
                                                        int sapiRatePercent,
                                                        double targetSr,
                                                        bool needWorld,
                                                        juce::String& error);
    std::shared_ptr<const Clip> buildJob (const ResolvedNoteJob& job, juce::String& error);
    ScriptClipEntry buildScriptLine (const juce::String& text, juce::String& error);
    void publish();
    void prune();
    void trigger();

    std::unique_ptr<SpeechEngine> engine;

    mutable juce::CriticalSection lock;
    PartPtr part;
    bool midiScriptMode = false;
    std::vector<MidiScriptLine> midiScriptLines;
    double sampleRate = 44100.0;
    double tempo = 120.0;
    RenderSettings settings;
    juce::String voice;

    // Level-1 cache: raw TTS + WORLD analysis
    std::map<juce::String, std::shared_ptr<const AnalyzedSpeech>> analysisCache;
    // Level-2 cache: synthesized stereo clips (keyed by content, NOT note.id)
    std::map<juce::String, std::shared_ptr<const Clip>> clips;
    // Level-2 cache for MIDI script base clips (rendered at C4, natural length)
    std::map<juce::String, ScriptClipEntry> scriptClips;
    juce::String lastError;

    std::atomic<PlaybackPlan*> plan { nullptr };
    juce::uint64 nextGeneration = 1;

    struct Retired
    {
        PlaybackPlan* plan = nullptr;
        juce::uint64 generation = 0;
        juce::int64 atBlock = 0;
    };
    std::vector<Retired> retired;
    juce::CriticalSection retiredLock;
    std::atomic<juce::int64> blocks { 0 };
    std::atomic<juce::uint64> minActiveGen { 0 };

    juce::WaitableEvent wakeUp;
    std::atomic<bool> busy { false };
    std::atomic<int> pending { 0 };
    std::atomic<juce::int64> priorityNoteId { 0 };

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (RenderManager)
};

} // namespace dmt
