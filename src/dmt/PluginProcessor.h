#pragma once

#include <juce_audio_processors/juce_audio_processors.h>

#include "Model.h"
#include "PartModel.h"
#include "RenderManager.h"
#include "SapiEngine.h"
#include "ToneEngine.h"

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
    bool acceptsMidi() const override { return false; }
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

    void requestAudition (juce::int64 noteId) noexcept { auditionRequest.store (noteId); }
    void loadDemoPart();

    /** Fallback transport for the standalone app and for automated tests. */
    void setInternalTransport (bool shouldPlay) noexcept { internalTransport.store (shouldPlay); }
    void setInternalPosition (double beat) noexcept { internalPpq.store (beat); }
    void setInternalTempo (double bpm);
    bool isUsingInternalTransport() const noexcept { return internalTransport.load(); }

    double getPlayheadBeat() const noexcept { return hostPpq.load(); }
    bool isHostPlaying() const noexcept { return hostPlaying.load(); }

    juce::String getStatusText();

private:
    void parameterChanged (const juce::String& id, float value) override;
    void timerCallback() override;

    struct Voice
    {
        const Clip* clip = nullptr;
        juce::int64 posInClip = 0;
        juce::int64 noteId = 0;
        float gain = 1.0f;
        bool transportBound = true;
    };

    void mixVoice (juce::AudioBuffer<float>& out, int startInBlock, Voice& voice);
    void startVoice (juce::AudioBuffer<float>& out, const PlanNote& note, int startInBlock,
                     juce::int64 clipOffset, float gain, bool transportBound);
    void clearTransportVoices();

    juce::String voiceId;

    juce::AudioParameterFloat* gainParam = nullptr;
    juce::LinearSmoothedValue<float> outputGain { 1.0f };

    std::vector<Voice> voices;
    std::atomic<juce::int64> auditionRequest { 0 };

    std::atomic<double> hostPpq { 0.0 }, hostTempo { 120.0 };
    std::atomic<bool> hostPlaying { false };

    std::atomic<bool> internalTransport { false };
    std::atomic<double> internalPpq { 0.0 };
    std::atomic<double> internalTempo { 120.0 };

    double lastPpq = 0.0, lastSpb = 0.0;
    int lastBlockSize = 0;
    bool wasPlaying = false;
    double rendererTempo = 120.0;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (DeeemteeProcessor)
};

} // namespace dmt
