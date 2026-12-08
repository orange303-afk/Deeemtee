// Headless checks for the speech sequencer: timing, phrase rendering, loops.
// Usage: dmt_render_test [outputDirectory]

#include "dmt/PluginProcessor.h"

#include <juce_audio_formats/juce_audio_formats.h>
#include <juce_events/juce_events.h>
#include "dmt/AudioTools.h"

#include <cmath>
#include <cstdio>
#include <vector>

namespace
{
    constexpr double kSampleRate = 48000.0;
    constexpr int kBlockSize = 512;

    struct Results
    {
        int failed = 0;

        void check (bool ok, const juce::String& what)
        {
            std::printf ("%s  %s\n", ok ? "[ ok ]" : "[FAIL]", what.toRawUTF8());
            if (! ok)
                ++failed;
        }
    };

    void renderSeconds (dmt::DeeemteeProcessor& proc, double seconds,
                        juce::AudioBuffer<float>& dest, int destOffset)
    {
        juce::AudioBuffer<float> block (2, kBlockSize);
        juce::MidiBuffer midiBuffer;
        const int total = (int) std::llround (seconds * kSampleRate);

        for (int done = 0; done < total && destOffset + done + kBlockSize <= dest.getNumSamples();
             done += kBlockSize)
        {
            block.clear();
            midiBuffer.clear();
            proc.processBlock (block, midiBuffer);

            for (int ch = 0; ch < 2; ++ch)
                dest.copyFrom (ch, destOffset + done, block, ch, 0, kBlockSize);
        }
    }

    int firstSound (const juce::AudioBuffer<float>& buffer, float threshold = 0.0004f)
    {
        const auto* d = buffer.getReadPointer (0);
        for (int i = 0; i < buffer.getNumSamples(); ++i)
            if (std::abs (d[i]) > threshold)
                return i;
        return -1;
    }

    bool writeWav (const juce::File& file, const juce::AudioBuffer<float>& buffer)
    {
        file.deleteFile();
        auto stream = file.createOutputStream();
        if (stream == nullptr)
            return false;

        juce::WavAudioFormat wav;
        std::unique_ptr<juce::AudioFormatWriter> writer (
            wav.createWriterFor (stream.release(), kSampleRate, (unsigned int) buffer.getNumChannels(),
                                 24, {}, 0));
        if (writer == nullptr)
            return false;

        writer->writeFromAudioSampleBuffer (buffer, 0, buffer.getNumSamples());
        return true;
    }

    dmt::PhraseNote makeNote (juce::int64 id, double start, double length, int note, const juce::String& text)
    {
        dmt::PhraseNote n;
        n.id = id;
        n.startBeat = start;
        n.lengthBeats = length;
        n.midiNote = note;
        n.text = text;
        return n;
    }
}

int main (int argc, char** argv)
{
    std::setvbuf (stdout, nullptr, _IONBF, 0);
    std::printf ("dmt_render_test starting\n");

    juce::ScopedJuceInitialiser_GUI juceInit;
    std::printf ("JUCE initialised\n");

    const juce::File outDir = argc > 1 ? juce::File (juce::String (argv[1]))
                                       : juce::File::getCurrentWorkingDirectory().getChildFile ("test-out");
    outDir.createDirectory();

    Results results;

    dmt::DeeemteeProcessor proc;
    proc.setPlayConfigDetails (0, 2, kSampleRate, kBlockSize);
    proc.prepareToPlay (kSampleRate, kBlockSize);

    std::printf ("engine: %s, voice: %s\n",
                 proc.getEngineName().toRawUTF8(), proc.getVoiceId().toRawUTF8());

    // ---- 1. A single phrase at beat 2 must start at 1.0 s at 120 bpm ---------
    {
        std::vector<dmt::PhraseNote> notes;
        notes.push_back (makeNote (1, 2.0, 1.0, 60, "hello"));
        proc.part.replaceAll (std::move (notes));
        proc.renderer.ensureAllRendered();

        proc.setInternalPosition (0.0);
        proc.setInternalTransport (true);

        juce::AudioBuffer<float> out (2, (int) (3.0 * kSampleRate));
        out.clear();
        renderSeconds (proc, 3.0, out, 0);

        const int onset = firstSound (out);
        const double onsetSeconds = onset >= 0 ? onset / kSampleRate : -1.0;

        results.check (onset >= 0, "phrase produced audio");
        results.check (onset >= 0 && std::abs (onsetSeconds - 1.0) < 0.004,
                       "phrase starts on beat 2 (1.0 s): got "
                           + juce::String (onsetSeconds, 4) + " s");

        writeWav (outDir.getChildFile ("01_single_phrase.wav"), out);
    }

    // ---- 2. Locate back to zero restarts the phrase --------------------------
    {
        juce::AudioBuffer<float> out (2, (int) (3.0 * kSampleRate));
        out.clear();
        renderSeconds (proc, 1.5, out, 0);

        proc.setInternalPosition (0.0);
        renderSeconds (proc, 1.5, out, (int) (1.5 * kSampleRate));

        juce::AudioBuffer<float> tail (2, (int) (1.5 * kSampleRate));
        tail.copyFrom (0, 0, out, 0, (int) (1.5 * kSampleRate), tail.getNumSamples());
        const int onset = firstSound (tail);
        const double onsetSeconds = (onset >= 0 ? onset / kSampleRate : -1.0) + 1.5;

        results.check (onsetSeconds > 2.4 && onsetSeconds < 2.6,
                       "loop back to 0 retriggers at 2.5 s: got " + juce::String (onsetSeconds, 4) + " s");
    }

    // ---- 3. Fit mode makes the phrase as long as the note --------------------
    {
        std::printf ("test 3: fit mode\n");
        std::vector<dmt::PhraseNote> notes;
        notes.push_back (makeNote (2, 0.0, 2.0, 57, "fit me to the note"));
        proc.part.replaceAll (std::move (notes));
        proc.apvts.getParameter ("mode")->setValueNotifyingHost (1.0f); // Fit
        proc.renderer.setMode (dmt::SpeechMode::fit); // deliver without a message loop
        proc.renderer.ensureAllRendered();
        std::printf ("test 3: rendered\n");

        if (auto clip = proc.renderer.renderNow (proc.part.getNotes().front()))
            std::printf ("test 3: clip %.3f s\n", clip->buffer.getNumSamples() / kSampleRate);

        {
            // Isolate the time stretcher.
            juce::AudioBuffer<float> sine (1, 24000);
            for (int i = 0; i < sine.getNumSamples(); ++i)
                sine.getWritePointer (0)[i] = std::sin (2.0 * juce::MathConstants<double>::pi * 220.0 * i / kSampleRate);
            juce::AudioBuffer<float> stretched;
            dmt::audio::timeStretch (sine, 48000, stretched);
            int lastNZ = -1;
            for (int i = 0; i < stretched.getNumSamples(); ++i)
                if (std::abs (stretched.getReadPointer (0)[i]) > 0.001f)
                    lastNZ = i;
            std::printf ("test 3: wsola 24000 -> %d, last non-zero %d\n",
                         stretched.getNumSamples(), lastNZ);
        }

        juce::AudioBuffer<float> out (2, (int) (3.0 * kSampleRate));
        out.clear();
        proc.setInternalPosition (0.0);
        renderSeconds (proc, 3.0, out, 0);

        int last = -1;
        const auto* d = out.getReadPointer (0);
        for (int i = 0; i < out.getNumSamples(); ++i)
            if (std::abs (d[i]) > 0.003f)
                last = i;

        const double endSeconds = last / kSampleRate;
        results.check (endSeconds > 0.85 && endSeconds < 1.15,
                       "Fit note of 2 beats lasts ~1.0 s: got " + juce::String (endSeconds, 3) + " s");

        writeWav (outDir.getChildFile ("02_fit_mode.wav"), out);
        proc.apvts.getParameter ("mode")->setValueNotifyingHost (0.0f); // Speech
        proc.renderer.setMode (dmt::SpeechMode::speech);
    }

    // ---- 4. Demo part to listen to, one file per voice and mode --------------
    {
        std::printf ("test 4: demo part\n");
        proc.loadDemoPart();
        const double seconds = 14.0;

        auto renderDemo = [&] (const juce::String& voiceId, dmt::SpeechMode mode,
                               double bpm, const juce::String& fileName)
        {
            proc.setVoiceId (voiceId);
            proc.setInternalTempo (bpm);
            proc.apvts.getParameter ("mode")->setValueNotifyingHost (mode == dmt::SpeechMode::fit ? 1.0f : 0.0f);
            proc.renderer.setMode (mode);
            proc.renderer.ensureAllRendered();

            juce::AudioBuffer<float> out (2, (int) (seconds * kSampleRate));
            out.clear();
            proc.setInternalPosition (0.0);
            renderSeconds (proc, seconds, out, 0);

            const auto file = outDir.getChildFile (fileName);
            writeWav (file, out);

            float peak = 0.0f;
            for (int ch = 0; ch < 2; ++ch)
                peak = juce::jmax (peak, out.getMagnitude (ch, 0, out.getNumSamples()));

            results.check (peak > 0.01f, file.getFileName() + " peak " + juce::String (peak, 3));
        };

        const auto voices = proc.getVoices();

        std::vector<dmt::VoiceInfo> demoVoices;
        for (auto& v : voices)
            if (v.name == "BadNews" || v.name == "GoodNews" || v.name == "Cellos")
                demoVoices.push_back (v);

        if (demoVoices.empty())
        {
            for (auto& v : voices)
            {
                if ((int) demoVoices.size() >= 2)
                    break;
                demoVoices.push_back (v);
            }
        }

        // 100 BPM: short syllables sit on half beats, whole words stretch over 1-3 beats.
        for (auto& voice : demoVoices)
        {
            auto tag = voice.name.retainCharacters ("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789");
            if (tag.isEmpty())
                tag = "voice";

            renderDemo (voice.id, dmt::SpeechMode::fit, 100.0, "03_demo_" + tag + "_fit.wav");
            renderDemo (voice.id, dmt::SpeechMode::speech, 100.0, "03_demo_" + tag + "_speech.wav");
        }

        // A slower take on the default voice, to hear how far stretching can go.
        if (! demoVoices.empty())
            renderDemo (demoVoices.front().id, dmt::SpeechMode::fit, 80.0, "04_demo_slow80_fit.wav");

        proc.setInternalTempo (120.0);
    }

    proc.setInternalTransport (false);

    std::printf ("\n%d check(s) failed. Files in %s\n", results.failed, outDir.getFullPathName().toRawUTF8());
    return results.failed == 0 ? 0 : 1;
}
