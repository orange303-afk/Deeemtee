#pragma once

#include "SpeechEngine.h"

namespace dmt
{

/**
    A placeholder "voice" that synthesises vowel-ish syllables from the text.
    It exists so the sequencer, pitch shifting and piano roll can be developed
    and tested on a machine without any TTS voice installed.
*/
class ToneEngine final : public SpeechEngine
{
public:
    ToneEngine() = default;
    ~ToneEngine() override = default;

    juce::String getTypeId() const override { return "tone"; }
    juce::String getDisplayName() const override { return "Test tone"; }

    std::vector<VoiceInfo> listVoices() override { return { { "tone", "Test syllables", "none" } }; }

    bool setVoice (const juce::String&) override { return true; }
    juce::String getVoice() const override { return "tone"; }

    bool render (const juce::String& voiceId, const juce::String& text, int ratePercent,
                 RenderedSpeech& out, juce::String& error) override;

private:
    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (ToneEngine)
};

} // namespace dmt
