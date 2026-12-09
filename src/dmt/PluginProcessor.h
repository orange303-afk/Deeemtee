#pragma once

#include <juce_audio_processors/juce_audio_processors.h>

#include "EffectsRack.h"
#include "MacSpeechEngine.h"
#include "Model.h"
#include "PartModel.h"
#include "RenderManager.h"
#include "SapiEngine.h"
#include "ToneEngine.h"

#if defined (_MSC_VER)
 #pragma warning (push)
 #pragma warning (disable : 4244 4267 4458 4100 4305)
#endif
#include "signalsmith-stretch.h"
#if defined (_MSC_VER)
 #pragma warning (pop)
#endif

#include <array>

namespace dmt
{

class DeeemteeProcessor final : public juce::AudioProcessor,
                                private juce::AudioProcessorValueTreeState::Listener,
                                private juce::Timer
{
public:
    DeeemteeProcessor();
    ~DeeemteeProcessor() override;

    void prepareToPlay (double sampleRate, int samplesPerBlock) override;
    void releaseResources() override;
    void processBlock (juce::AudioBuffer<float>&, juce::MidiBuffer&) override;

    juce::AudioProcessorEditor* createEditor() override;
    bool hasEditor() const override { return true; }

    const juce::String getName() const override { return "Deeemtee"; }
    bool acceptsMidi() const override { return true; }
    bool producesMidi() const override { return false; }
    bool isMidiEffect() const override { return false; }
    double getTailLengthSeconds() const override { return 30.0; }

    int getNumPrograms() override { return 1; }
    int getCurrentProgram() override { return 0; }
    void setCurrentProgram (int) override {}
    const juce::String getProgramName (int) override { return "Default"; }
    void changeProgramName (int, const juce::String&) override {}

    void getStateInformation (juce::MemoryBlock& destData) override;
    void setStateInformation (const void* data, int sizeInBytes) override;

    // ---- editor facing -------------------------------------------------

    juce::AudioProcessorValueTreeState apvts;
    PartModel part;
    RenderManager renderer;

    SpeechEngine& getEngine() { return renderer.getEngine(); }
    juce::String getEngineName() const;
    std::vector<VoiceInfo> getVoices();

    juce::String getVoiceId() const;
    void setVoiceId (const juce::String& id);

    void requestAudition (juce::int64 noteId) noexcept
    {
        renderer.setPriorityNote (noteId);
        auditionRequest.store (noteId, std::memory_order_release);
        auditionSerial.fetch_add (1, std::memory_order_release);
    }

    void loadDemoPart();
    bool loadDefaultPreset();

    /** Preset management (.dmtpreset XML files in Documents/Deeemtee/Presets). */
    static juce::File getPresetsDirectory();
    static std::vector<juce::File> listPresetFiles();
    bool savePresetToFile (const juce::File& file, juce::String& errorOut);
    bool loadPresetFromFile (const juce::File& file, juce::String& errorOut);
    juce::String getCurrentPresetName() const { return currentPresetName; }

    /** Returns true if a file looks like a Standard MIDI File (by extension or MThd magic). */
    static bool isMidiFile (const juce::File& file);

    /** Imports notes from a Standard MIDI File (.mid/.midi/.smf) into the piano roll. */
    bool importMidiFile (const juce::File& midiFile, juce::String& errorOut);

    /** Live DAW MIDI track capture: records incoming DAW MIDI notes directly onto the Piano Roll. */
    void setMidiCaptureEnabled (bool enabled) noexcept { midiCaptureEnabled.store (enabled, std::memory_order_release); }
    bool isMidiCaptureEnabled() const noexcept { return midiCaptureEnabled.load (std::memory_order_acquire); }

    /** Alternative MIDI Script mode: one line of text = one phrase triggered in order by incoming MIDI. */
    void setMidiScriptMode (bool enabled);
    bool isMidiScriptMode() const noexcept { return midiScriptMode.load (std::memory_order_acquire); }

    juce::String getMidiScriptText() const;
    void setMidiScriptText (const juce::String& text);
    void setMidiScriptCursorToEditorLine (int editorLineIndex);
    void resetMidiScriptCursor() noexcept;
    int getMidiScriptNextEditorLine() const noexcept { return midiScriptNextEditorLine.load (std::memory_order_acquire); }
    int getMidiScriptActiveEditorLine() const noexcept { return midiScriptActiveEditorLine.load (std::memory_order_acquire); }

    /** Optional UI hook invoked on message thread when preset/state changes MIDI script mode or text. */
    std::function<void()> onMidiScriptChanged;

    /** Headless fallback transport used only by automated render tests (when no DAW PlayHead exists). */
    void setInternalTransport (bool shouldPlay) noexcept { internalTransport.store (shouldPlay); }
    void setInternalPosition (double beat) noexcept { internalPpq.store (juce::jmax (0.0, beat)); }
    void setInternalTempo (double bpm);

    double getPlayheadBeat() const noexcept { return hostPpq.load(); }
    double getHostTempo() const noexcept { return hostTempo.load(); }
    bool isHostPlaying() const noexcept { return hostPlaying.load(); }
    float getOutputMeterLevel() const noexcept { return outputMeterLevel.load (std::memory_order_relaxed); }

    /** Optional UI hook invoked on message thread after MIDI import/capture. */
    std::function<void()> onPartImported;

    juce::String getStatusText();

private:
    void parameterChanged (const juce::String& id, float value) override;
    void timerCallback() override;
    void syncAllRenderSettings();

    static constexpr int kMaxVoices = 32;
    static constexpr int kMaxMidiVoices = 8;

    struct Voice
    {
        bool active = false;
        const Clip* clip = nullptr;
        juce::uint64 planGen = 0;
        juce::int64 posInClip = 0;
        juce::int64 noteId = 0;
        float gain = 1.0f;
        bool transportBound = true;
        int fadeOutRemaining = 0;
        int fadeOutTotal = 0;
    };

    struct MidiLiveVoice
    {
        signalsmith::stretch::SignalsmithStretch<float> stretch { 0xD3337E };
        std::vector<float> scratchIn;
        std::vector<float> scratchOut;

        bool active = false;
        bool noteHeld = false;
        bool releasing = false;
        bool useVarispeed = false;
        int midiNote = 60;
        int editorLineIndex = 0;
        int blockStartOffset = 0;
        const Clip* clip = nullptr;
        juce::uint64 planGen = 0;
        juce::uint64 startOrder = 0;

        double readPos = 0.0;        // fractional sample pos for varispeed
        double varispeedRatio = 1.0;
        int stretchReadPos = 0;      // source sample cursor for Signalsmith Stretch
        int emittedSamples = 0;      // output samples emitted so far
        int sustainStart = -1;
        int sustainEnd = -1;

        float gain = 1.0f;
        float env = 1.0f;
        float releaseStep = 0.0f;
    };

    void mixVoice (juce::AudioBuffer<float>& out, int startInBlock, Voice& voice);
    void startVoice (juce::AudioBuffer<float>& out, const PlanNote& note, juce::uint64 planGen,
                     int startInBlock, juce::int64 clipOffset, float gain, bool transportBound);
    void clearTransportVoices();
    void fadeOutTransportVoices (int fadeSamples);

    void startMidiLiveVoice (juce::AudioBuffer<float>& out, const PlanScriptLine& line,
                             juce::uint64 planGen, int startInBlock, int midiNote, float velocity,
                             double sr);
    void mixMidiLiveVoice (juce::AudioBuffer<float>& out, int startInBlock, MidiLiveVoice& v,
                           SpeechMode speechMode, double sr);
    void releaseMidiLiveVoice (MidiLiveVoice& v, double sr) noexcept;
    void releaseAllMidiLiveVoices (double sr) noexcept;
    void syncMidiScriptToRenderer();

    juce::ValueTree createStateTree();
    bool applyStateTree (const juce::ValueTree& state);

    juce::String voiceId;
    juce::String currentPresetName;
    std::vector<VoiceInfo> cachedVoices;

    std::atomic<float>* gainParam = nullptr;
    std::atomic<float>* playModeParam = nullptr;
    std::atomic<float>* widthParam = nullptr;
    std::atomic<float>* modeParam = nullptr;
    std::atomic<float>* engineParam = nullptr;
    std::atomic<float>* formantLinkParam = nullptr;

    juce::LinearSmoothedValue<float> outputGain { 1.0f };
    EffectsRack fxRack;

    std::array<Voice, kMaxVoices> voices {};
    std::array<MidiLiveVoice, kMaxMidiVoices> midiVoices {};
    juce::uint64 midiVoiceOrderCounter = 0;

    // MIDI Script mode state
    std::atomic<bool> midiScriptMode { false };
    mutable juce::CriticalSection midiScriptLock;
    juce::String midiScriptText;
    int midiScriptCursor = 0; // audio-thread playable line index
    std::atomic<int> midiScriptJumpIndex { -1 }; // >= 0 => audio thread resets cursor to this playable index
    std::atomic<int> midiScriptNextEditorLine { 0 };
    std::atomic<int> midiScriptActiveEditorLine { -1 };
    juce::int64 totalAudioSamples = 0;
    juce::int64 lastChordTriggerSample = -1000000;
    int lastChordPlayableIndex = 0;
    std::atomic<juce::int64> auditionRequest { 0 };
    std::atomic<juce::uint32> auditionSerial { 0 };
    juce::uint32 lastAuditionSerial = 0;
    juce::int64 pendingAuditionNoteId = 0;
    int pendingAuditionTimeoutBlocks = 0;

    // Lock-free MIDI capture from DAW track -> message thread Piano Roll
    struct CapturedMidiNote
    {
        double startBeat = 0.0;
        double lengthBeats = 0.5;
        int midiNote = 60;
        float velocity = 0.85f;
    };
    struct HeldMidiNote
    {
        bool active = false;
        double startBeat = 0.0;
        float velocity = 0.85f;
    };
    static constexpr int kMidiCaptureCapacity = 256;
    std::atomic<bool> midiCaptureEnabled { false };
    bool wasMidiCapturing = false;
    std::array<HeldMidiNote, 128> heldMidiNotes {};
    juce::AbstractFifo capturedMidiFifo { kMidiCaptureCapacity };
    std::array<CapturedMidiNote, kMidiCaptureCapacity> capturedMidiRing {};
    void pushCapturedMidiNote (double startBeat, double lengthBeats, int midiNote, float vel) noexcept;
    void flushHeldMidiNotes (double endBeat) noexcept;

    std::atomic<double> hostPpq { 0.0 }, hostTempo { 120.0 };
    std::atomic<bool> hostPlaying { false };
    std::atomic<float> outputMeterLevel { 0.0f };

    // Headless test fallback only
    std::atomic<bool> internalTransport { false };
    std::atomic<double> internalPpq { 0.0 };
    std::atomic<double> internalTempo { 120.0 };

    double lastPpq = 0.0, lastSpb = 0.0;
    int lastBlockSize = 0;
    bool wasPlaying = false;
    double rendererTempo = 120.0;
    juce::String importStatusNotice;
    int importNoticeTicks = 0;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (DeeemteeProcessor)
};

} // namespace dmt
