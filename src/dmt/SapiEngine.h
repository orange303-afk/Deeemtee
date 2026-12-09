#pragma once

#include "SpeechEngine.h"

namespace dmt
{

/** Windows SAPI 5 backend. Works with any registered voice, including the
    classic MacinTalk voices once WinTalker SAPI5 is installed. */
class SapiEngine final : public SpeechEngine
{
public:
    SapiEngine();
    ~SapiEngine() override;

    juce::String getTypeId() const override { return "sapi"; }
    juce::String getDisplayName() const override { return "Windows SAPI 5"; }

    std::vector<VoiceInfo> listVoices() override;

    bool setVoice (const juce::String& voiceId) override;
    juce::String getVoice() const override;

    bool render (const juce::String& voiceId, const juce::String& text, int ratePercent,
                 RenderedSpeech& out, juce::String& error) override;

    static bool isAvailable();

private:
    std::vector<VoiceInfo> voices;
    juce::String currentVoice;
    mutable juce::CriticalSection engineLock;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (SapiEngine)
};

} // namespace dmt
