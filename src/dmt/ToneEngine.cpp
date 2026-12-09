#include "ToneEngine.h"

#include <cmath>

namespace dmt
{

namespace
{
    bool isVowel (juce::juce_wchar c)
    {
        c = juce::CharacterFunctions::toLowerCase (c);
        return c == 'a' || c == 'e' || c == 'i' || c == 'o' || c == 'u' || c == 'y';
    }

    struct Vowel
    {
        float f1, f2, gain;
    };

    Vowel vowelFor (juce::juce_wchar c)
    {
        c = juce::CharacterFunctions::toLowerCase (c);
        switch (c)
        {
            case 'a': return { 730.0f, 1090.0f, 1.0f };
            case 'e': return { 530.0f, 1840.0f, 0.9f };
            case 'i': return { 270.0f, 2290.0f, 0.75f };
            case 'o': return { 570.0f, 840.0f, 0.95f };
            case 'u': return { 300.0f, 870.0f, 0.8f };
            default:  return { 500.0f, 1500.0f, 0.7f };
        }
    }

    float formantWeight (float freq, float centre, float widthDb)
    {
        const float octaves = std::log2 (juce::jmax (freq, 20.0f) / centre);
        return std::exp (-0.5f * (octaves * octaves) / (widthDb * widthDb));
    }
}

bool ToneEngine::render (const juce::String& voiceId, const juce::String& text, int ratePercent,
                         RenderedSpeech& out, juce::String& error)
{
    juce::ignoreUnused (voiceId, error);

    const double sr = 44100.0;
    const double rateScale = juce::jlimit (0.5, 2.0, 1.0 + ratePercent / 100.0);

    struct Syllable { juce::juce_wchar vowel; double length; double gap; };
    std::vector<Syllable> syllables;

    for (int i = 0; i < text.length(); ++i)
    {
        const auto c = text[i];
        if (isVowel (c))
        {
            Syllable s;
            s.vowel = c;
            s.length = 0.13 * rateScale;
            s.gap = 0.035 * rateScale;
            syllables.push_back (s);
        }
        else if (c == ' ' || c == '\n' || c == ',' || c == '.')
        {
            if (! syllables.empty())
                syllables.back().gap += 0.07 * rateScale;
        }
    }

    if (syllables.empty())
    {
        error = "Nothing to speak";
        return false;
    }

    double total = 0.12;
    for (auto& s : syllables) total += s.length + s.gap;

    const int numSamples = (int) std::ceil (total * sr);
    out.buffer.setSize (1, numSamples);
    out.buffer.clear();
    out.sampleRate = sr;
    auto* dst = out.buffer.getWritePointer (0);

    double pos = 0.06 * sr;
    juce::Random rng (0x51f0);

    for (auto& syl : syllables)
    {
        const auto vowel = vowelFor (syl.vowel);
        const int start = (int) pos;
        const int length = (int) (syl.length * sr);
        const double f0 = 96.0 + rng.nextDouble() * 14.0;

        for (int n = 0; n < length && start + n < numSamples; ++n)
        {
            const double t = (double) n / sr;
            const double env = std::exp (-3.0 * t / syl.length) * juce::jmin (1.0, t / 0.012);

            float sample = 0.0f;
            for (int h = 1; h <= 24; ++h)
            {
                const float freq = (float) (f0 * h);
                if (freq > 8000.0f) break;
                const float w = formantWeight (freq, vowel.f1, 0.28f)
                              + 0.55f * formantWeight (freq, vowel.f2, 0.22f)
                              + 0.08f;
                sample += w * (float) std::sin (2.0 * juce::MathConstants<double>::pi * freq * t) / (float) h;
            }

            // A little breath noise makes the syllables read as consonants.
            sample += 0.02f * (rng.nextFloat() * 2.0f - 1.0f);
            dst[start + n] += (float) env * sample * 0.22f * vowel.gain;
        }

        pos += (syl.length + syl.gap) * sr;
    }

    return true;
}

} // namespace dmt
