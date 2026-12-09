#pragma once

#include <juce_audio_basics/juce_audio_basics.h>
#include <juce_core/juce_core.h>
#include <vector>

namespace dmt
{

struct VoiceInfo
{
    juce::String id;
    juce::String name;
    juce::String language;
};

/** A phrase rendered to audio, mono, at the engine's sample rate. */
struct RenderedSpeech
{
    juce::AudioBuffer<float> buffer;
    double sampleRate = 0.0;
};

/** A text-to-speech backend. Rendering may block; call it off the audio thread. */
class SpeechEngine
{
public:
    virtual ~SpeechEngine() = default;

    virtual juce::String getTypeId() const = 0;
    virtual juce::String getDisplayName() const = 0;

    virtual std::vector<VoiceInfo> listVoices() = 0;

    /** Selects a default voice by its engine id. */
    virtual bool setVoice (const juce::String& voiceId) = 0;
    virtual juce::String getVoice() const = 0;

    /** Renders `text` with explicit `voiceId` (empty => default voice).
        `ratePercent` is -50..+50; mapped by the engine onto its own speaking rate. */
    virtual bool render (const juce::String& voiceId, const juce::String& text, int ratePercent,
                         RenderedSpeech& out, juce::String& error) = 0;
};

} // namespace dmt
