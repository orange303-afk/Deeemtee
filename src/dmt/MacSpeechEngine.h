#pragma once

#include "SpeechEngine.h"

namespace dmt
{

/** Native macOS MacinTalk / Speech Synthesis backend powered by `/usr/bin/say`.
    Works identically on both arm64 and x86_64 (Universal binary) and supports all
    classic MacinTalk voices (Bad News, Good News, Cellos, Organ, Bells, Bubbles,
    Trinoids, Zarvox, Whisper, etc.) without deprecated Objective-C SDK bindings. */
class MacSpeechEngine final : public SpeechEngine
{
public:
    MacSpeechEngine();
    ~MacSpeechEngine() override;

    juce::String getTypeId() const override { return "macsay"; }
    juce::String getDisplayName() const override { return "macOS MacinTalk"; }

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

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MacSpeechEngine)
};

} // namespace dmt
