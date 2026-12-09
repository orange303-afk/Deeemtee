#include "MacSpeechEngine.h"

#include <juce_audio_formats/juce_audio_formats.h>

#include <algorithm>
#include <cmath>

namespace dmt
{

#if JUCE_MAC

namespace
{
    struct TempFileGuard
    {
        juce::File file;
        ~TempFileGuard()
        {
            if (file.existsAsFile())
                file.deleteFile();
        }
    };

    int classicVoiceRank (const juce::String& name)
    {
        static const char* kPreferred[] = {
            "Bad News", "Good News", "Cellos", "Organ", "Pipe Organ",
            "Bells", "Bubbles", "Trinoids", "Zarvox", "Whisper",
            "Boing", "Wobble", "Jester", "Superstar", "Albert",
            "Bahh", "Fred", "Junior", "Kathy", "Ralph", "Victoria"
        };
        constexpr int kCount = (int) (sizeof (kPreferred) / sizeof (kPreferred[0]));
        for (int i = 0; i < kCount; ++i)
            if (name.equalsIgnoreCase (kPreferred[i]))
                return i;
        return kCount;
    }

    bool parseSayVoiceLine (const juce::String& line, VoiceInfo& out)
    {
        // Format: "Bad News            en_US    # Hello! My name is Bad News."
        const int hashIdx = line.indexOfChar ('#');
        const juce::String left = (hashIdx >= 0 ? line.substring (0, hashIdx) : line).trim();
        if (left.isEmpty())
            return false;

        // Locale token is the last whitespace-delimited token on the left side (e.g. en_US, ru_RU)
        const int lastSpace = left.lastIndexOfAnyOf (" \t");
        if (lastSpace <= 0)
            return false;

        const juce::String locale = left.substring (lastSpace + 1).trim();
        const juce::String name = left.substring (0, lastSpace).trim();
        if (name.isEmpty())
            return false;

        out.id = name;
        out.name = name;
        out.language = locale;
        return true;
    }
}

MacSpeechEngine::MacSpeechEngine() = default;
MacSpeechEngine::~MacSpeechEngine() = default;

bool MacSpeechEngine::isAvailable()
{
    return juce::File ("/usr/bin/say").existsAsFile();
}

std::vector<VoiceInfo> MacSpeechEngine::listVoices()
{
    const juce::ScopedLock engineGuard (engineLock);
    if (! voices.empty())
        return voices;

    juce::ChildProcess proc;
    if (! proc.start (juce::StringArray { "/usr/bin/say", "-v", "?" }))
        return {};

    const juce::String output = proc.readAllProcessOutput();
    proc.waitForProcessToFinish (5000);

    std::vector<VoiceInfo> parsed;
    juce::StringArray lines;
    lines.addLines (output);

    for (const auto& line : lines)
    {
        VoiceInfo info;
        if (parseSayVoiceLine (line, info))
            parsed.push_back (std::move (info));
    }

    // Put classic MacinTalk singing/novelty voices right at the top of the menu,
    // followed by the remaining macOS voices alphabetically.
    std::stable_sort (parsed.begin(), parsed.end(), [] (const VoiceInfo& a, const VoiceInfo& b)
    {
        const int ra = classicVoiceRank (a.name);
        const int rb = classicVoiceRank (b.name);
        if (ra != rb)
            return ra < rb;
        return a.name.compareIgnoreCase (b.name) < 0;
    });

    voices = parsed;
    return voices;
}

bool MacSpeechEngine::setVoice (const juce::String& voiceId)
{
    const juce::ScopedLock engineGuard (engineLock);
    currentVoice = voiceId;
    return true;
}

juce::String MacSpeechEngine::getVoice() const
{
    const juce::ScopedLock engineGuard (engineLock);
    return currentVoice;
}

bool MacSpeechEngine::render (const juce::String& requestedVoice, const juce::String& text,
                              int ratePercent, RenderedSpeech& out, juce::String& error)
{
    if (text.trim().isEmpty())
    {
        error = "Empty phrase";
        return false;
    }

    const juce::ScopedLock renderLock (engineLock);

    const juce::String targetVoice = requestedVoice.isNotEmpty() ? requestedVoice : currentVoice;

    // Default MacinTalk speaking rate is ~175 WPM; map ratePercent (-50..+50) smoothly to 88..265 WPM.
    const int wpm = juce::jlimit (80, 280,
        juce::roundToInt (175.0f * (1.0f + (float) juce::jlimit (-50, 50, ratePercent) / 100.0f)));

    TempFileGuard tmp { juce::File::createTempFile (".wav") };

    juce::StringArray args;
    args.add ("/usr/bin/say");
    if (targetVoice.isNotEmpty())
    {
        args.add ("-v");
        args.add (targetVoice);
    }
    args.add ("-r");
    args.add (juce::String (wpm));
    args.add ("-o");
    args.add (tmp.file.getFullPathName());
    args.add ("--file-format=WAVE");
    args.add ("--data-format=LEI16@44100");
    args.add ("--");
    args.add (text);

    juce::ChildProcess proc;
    if (! proc.start (args, 0))
    {
        error = "Failed to launch /usr/bin/say";
        return false;
    }

    if (! proc.waitForProcessToFinish (10000))
    {
        proc.kill();
        error = "macOS speech synthesis timed out";
        return false;
    }

    if (proc.getExitCode() != 0 || ! tmp.file.existsAsFile() || tmp.file.getSize() <= 44)
    {
        error = "macOS speech synthesis produced no audio";
        return false;
    }

    juce::WavAudioFormat wavFormat;
    std::unique_ptr<juce::AudioFormatReader> reader (
        wavFormat.createReaderFor (tmp.file.createInputStream().release(), true));

    if (reader == nullptr || reader->lengthInSamples <= 0 || reader->numChannels == 0)
    {
        error = "Could not decode synthesized WAV";
        return false;
    }

    const int numSamples = (int) juce::jmin<juce::int64> (reader->lengthInSamples, 44100 * 60);
    juce::AudioBuffer<float> raw ((int) reader->numChannels, numSamples);
    if (! reader->read (&raw, 0, numSamples, 0, true, true))
    {
        error = "Failed reading synthesized WAV";
        return false;
    }

    // Mix down to mono
    out.buffer.setSize (1, numSamples);
    out.buffer.clear();
    const float gain = 1.0f / (float) raw.getNumChannels();
    for (int ch = 0; ch < raw.getNumChannels(); ++ch)
        out.buffer.addFrom (0, 0, raw, ch, 0, numSamples, gain);

    out.sampleRate = reader->sampleRate > 1000.0 ? reader->sampleRate : 44100.0;
    return true;
}

#else

MacSpeechEngine::MacSpeechEngine() = default;
MacSpeechEngine::~MacSpeechEngine() = default;
bool MacSpeechEngine::isAvailable() { return false; }
std::vector<VoiceInfo> MacSpeechEngine::listVoices() { return {}; }
bool MacSpeechEngine::setVoice (const juce::String& v)
{
    const juce::ScopedLock engineGuard (engineLock);
    currentVoice = v;
    return false;
}
juce::String MacSpeechEngine::getVoice() const
{
    const juce::ScopedLock engineGuard (engineLock);
    return currentVoice;
}
bool MacSpeechEngine::render (const juce::String&, const juce::String&, int,
                              RenderedSpeech&, juce::String& error)
{
    error = "MacSpeechEngine is only available on macOS";
    return false;
}

#endif

} // namespace dmt
