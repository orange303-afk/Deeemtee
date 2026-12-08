// Headless checks for the speech sequencer: timing, phrase rendering, loops.
// Usage: dmt_render_test [outputDirectory]

#include "dmt/PluginProcessor.h"

#include <juce_audio_formats/juce_audio_formats.h>
#include <juce_events/juce_events.h>
#include <juce_dsp/juce_dsp.h>
#include "dmt/AudioTools.h"
#include "dmt/PitchTracker.h"
#include "dmt/PitchShift.h"
#include <algorithm>

#include <cmath>
#include <cstdio>
#include <optional>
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

    /** Fundamental estimate by harmonic product spectrum, robust to octave errors. */
    double estimateFundamental (const juce::AudioBuffer<float>& buffer, double sampleRate,
                                double minHz, double maxHz)
    {
        const int n = juce::jmin (buffer.getNumSamples(), (int) (1.5 * sampleRate));
        if (n < 4096 || buffer.getNumChannels() == 0)
            return 0.0;

        constexpr int order = 16; // 64k
        const int fftSize = 1 << order;
        std::vector<float> data ((size_t) fftSize * 2, 0.0f);
        const auto* src = buffer.getReadPointer (0);

        for (int i = 0; i < n && i < fftSize; ++i)
            data[(size_t) i] = src[i] * (0.5f - 0.5f * (float) std::cos (2.0 * juce::MathConstants<double>::pi * i / n));

        juce::dsp::FFT fft (order);
        fft.performFrequencyOnlyForwardTransform (data.data());

        const int numBins = fftSize / 2;
        const double binHz = sampleRate / (double) fftSize;

        auto magnitudeAt = [&] (double hz)
        {
            const int bin = (int) std::lround (hz / binHz);
            if (bin < 1 || bin >= numBins)
                return 0.0f;
            return juce::jmax (data[(size_t) bin], juce::jmax (data[(size_t) (bin - 1)], data[(size_t) (bin + 1)]));
        };

        double bestHz = 0.0;
        double bestScore = 0.0;

        for (double hz = minHz; hz <= maxHz; hz *= 1.003)
        {
            double score = 0.0;
            for (int k = 1; k <= 8; ++k)
            {
                const double h = hz * k;
                if (h > sampleRate * 0.45)
                    break;
                score += magnitudeAt (h) / k;
            }

            if (score > bestScore)
            {
                bestScore = score;
                bestHz = hz;
            }
        }

        return bestHz;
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

            // Same stretch ratio as a short Fit note, on a tone of the note pitch.
            juce::AudioBuffer<float> tone (1, 38640);
            for (int i = 0; i < tone.getNumSamples(); ++i)
                tone.getWritePointer (0)[i] = std::sin (2.0 * juce::MathConstants<double>::pi * 311.0 * i / kSampleRate)
                                            + 0.4f * std::sin (2.0 * juce::MathConstants<double>::pi * 622.0 * i / kSampleRate);
            juce::AudioBuffer<float> squashed;
            dmt::audio::timeStretch (tone, 14400, squashed);

            int crossings = 0;
            const auto* d = squashed.getReadPointer (0);
            for (int i = 1; i < squashed.getNumSamples(); ++i)
                if ((d[i - 1] < 0.0f) != (d[i] < 0.0f))
                    ++crossings;
            const double hz = 0.5 * crossings / (squashed.getNumSamples() / kSampleRate);
            std::printf ("test 3: wsola 38640 -> 14400 keeps %.1f Hz (expected 311)\n", hz);
            results.check (std::abs (hz - 311.0) < 20.0, "WSOLA keeps pitch under compression");

            // Pitch flattener: a 200 Hz tone retuned to 300 Hz, same length.
            juce::AudioBuffer<float> tone200 (1, (int) kSampleRate);
            for (int i = 0; i < tone200.getNumSamples(); ++i)
                tone200.getWritePointer (0)[i] = 0.5f * (float) std::sin (2.0 * juce::MathConstants<double>::pi * 200.0 * i / kSampleRate);

            dmt::PitchTrack fake;
            fake.sampleRate = kSampleRate;
            fake.hopSeconds = 0.01;
            fake.medianF0 = 200.0f;
            fake.f0.assign (200, 200.0f);
            fake.voiced.assign (200, 1);

            juce::AudioBuffer<float> flat;
            dmt::flattenPitch (tone200, fake, 300.0, kSampleRate, flat);

            const int from = flat.getNumSamples() / 4;
            const int to = flat.getNumSamples() * 3 / 4;
            int zc = 0;
            const auto* fd = flat.getReadPointer (0);
            for (int i = from + 1; i < to; ++i)
                if ((fd[i - 1] < 0.0f) != (fd[i] < 0.0f))
                    ++zc;

            const double flatHz = 0.5 * zc / (((to - from) / kSampleRate));
            std::printf ("test 3: flattenPitch 200 -> %.1f Hz (expected 300)\n", flatHz);
            results.check (std::abs (flatHz - 300.0) < 12.0, "flattenPitch retunes to the target");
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

    // ---- 5. Force-note tuning: the voice must sit on the note, not on its own melody
    {
        std::printf ("test 5: force-note tuning\n");
        std::vector<dmt::PhraseNote> notes;
        notes.push_back (makeNote (20, 0.0, 4.0, 60, "hello world"));
        proc.part.replaceAll (std::move (notes));
        proc.renderer.setMode (dmt::SpeechMode::speech);

        auto measure = [&] (bool force, int midiNote, const juce::String& label)
            -> std::optional<std::pair<double, double>>
        {
            proc.renderer.setForcePitch (force);
            auto pending = proc.part.getNotes().front();
            pending.midiNote = midiNote;

            auto clip = proc.renderer.renderNow (pending);
            if (clip == nullptr)
            {
                results.check (false, label + ": no clip");
                return std::nullopt;
            }

            const double hz = estimateFundamental (clip->buffer, clip->sampleRate, 60.0, 800.0);
            if (hz <= 0.0)
            {
                results.check (false, label + ": no pitch detected");
                return std::nullopt;
            }

            const double target = 440.0 * std::pow (2.0, (midiNote - 69) / 12.0);
            const double cents = 1200.0 * std::log2 (hz / target);

            std::printf ("  %-16s %.1f Hz (target %.1f), %+.0f cents\n",
                         label.toRawUTF8(), hz, target, cents);

            return std::pair<double, double> { cents, cents };
        };

        const auto forced = measure (true, 60, "force C4");
        const auto natural = measure (false, 60, "natural");

        if (forced.has_value())
            results.check (std::abs (forced->first) < 40.0,
                           "forced pitch within 40 cents of C4: " + juce::String (forced->first, 0) + " cents");

        if (natural.has_value())
            results.check (std::abs (natural->first) > 100.0,
                           "natural melody is not on the note (" + juce::String (natural->first, 0) + " cents)");
    }

    // ---- 6. A long note must stay even: no clicks, no pitch drift -----------
    {
        std::printf ("test 6: long note\n");
        proc.setInternalTempo (100.0);

        std::vector<dmt::PhraseNote> notes;
        notes.push_back (makeNote (30, 0.0, 4.0, 55, "divine moments of truth"));
        proc.part.replaceAll (std::move (notes));
        proc.renderer.setMode (dmt::SpeechMode::fit);
        proc.renderer.setForcePitch (true);
        proc.renderer.ensureAllRendered();

        if (auto clip = proc.renderer.renderNow (proc.part.getNotes().front()))
        {
            writeWav (outDir.getChildFile ("05_long_note.wav"), clip->buffer);

            const auto* d = clip->buffer.getReadPointer (0);
            const double target = 196.0;
            const int n = clip->buffer.getNumSamples();

            float maxDelta = 0.0f;
            for (int i = 1; i < n; ++i)
                maxDelta = juce::jmax (maxDelta, std::abs (d[i] - d[i - 1]));

            std::vector<double> deviations;
            for (double t : { 0.45, 1.2, 1.95 })
            {
                juce::AudioBuffer<float> slice (1, (int) (0.25 * clip->sampleRate));
                slice.copyFrom (0, 0, clip->buffer, 0, (int) (t * clip->sampleRate), slice.getNumSamples());
                const double hz = estimateFundamental (slice, clip->sampleRate, 80.0, 400.0);
                if (hz > 0.0)
                    deviations.push_back (std::abs (1200.0 * std::log2 (hz / target)));
            }

            std::sort (deviations.begin(), deviations.end());
            const double medianCents = deviations.empty() ? 9999.0 : deviations[deviations.size() / 2];
            const double worstCents = deviations.empty() ? 9999.0 : deviations.back();

            std::printf ("  length %.2fs, max sample step %.3f, pitch median %.0f cents, p90 %.0f cents\n",
                         n / clip->sampleRate, maxDelta, medianCents, worstCents);

            results.check (n / clip->sampleRate > 2.2 && n / clip->sampleRate < 2.6,
                           "long note is 4 beats at 100 BPM");
            results.check (maxDelta < 0.6f, "no clicks in the long note");
            results.check (medianCents < 30.0 && worstCents < 90.0, "long note holds the pitch");
        }
        else
        {
            results.check (false, "long note rendered");
        }

        // A part of long notes only, at two tempos, to hear how even they are.
        auto renderLong = [&] (double bpm, const juce::String& fileName)
        {
            std::vector<dmt::PhraseNote> part;
            part.push_back (makeNote (41, 0.0, 2.0, 48, "divine moments"));
            part.push_back (makeNote (42, 2.0, 2.0, 55, "nothing is something"));
            part.push_back (makeNote (43, 4.0, 2.0, 60, "dmt is the key"));
            part.push_back (makeNote (44, 6.0, 2.0, 55, "forever and ever"));

            proc.part.replaceAll (std::move (part));
            proc.setInternalTempo (bpm);
            proc.renderer.setMode (dmt::SpeechMode::fit);
            proc.renderer.setForcePitch (true);
            proc.renderer.ensureAllRendered();

            const double seconds = 8.0 * 60.0 / bpm + 1.0;
            juce::AudioBuffer<float> out (2, (int) (seconds * kSampleRate));
            out.clear();
            proc.setInternalPosition (0.0);
            renderSeconds (proc, seconds, out, 0);

            writeWav (outDir.getChildFile (fileName), out);

            float peak = 0.0f;
            for (int ch = 0; ch < 2; ++ch)
                peak = juce::jmax (peak, out.getMagnitude (ch, 0, out.getNumSamples()));
            results.check (peak > 0.05f, fileName + " peak " + juce::String (peak, 3));
        };

        renderLong (100.0, "06_long_notes_100.wav");
        renderLong (70.0, "07_long_notes_70.wav");

        // Consonant-heavy phrase on a long note: the consonants must stay crisp.
        {
            std::vector<dmt::PhraseNote> part;
            part.push_back (makeNote (51, 0.0, 4.0, 55, "sister susie sits on thistles"));
            part.push_back (makeNote (52, 4.0, 4.0, 60, "six slick sticks, strict tricks"));

            proc.part.replaceAll (std::move (part));
            proc.setInternalTempo (100.0);
            proc.renderer.setMode (dmt::SpeechMode::fit);
            proc.renderer.setForcePitch (true);
            proc.renderer.ensureAllRendered();

            juce::AudioBuffer<float> out (2, (int) (6.0 * kSampleRate));
            out.clear();
            proc.setInternalPosition (0.0);
            renderSeconds (proc, 6.0, out, 0);
            writeWav (outDir.getChildFile ("08_consonants.wav"), out);
            results.check (out.getMagnitude (0, 0, out.getNumSamples()) > 0.05f, "consonant demo renders");

            // Diagnostic: same phrase, force-note vs natural melody.
            dmt::PhraseNote single = makeNote (53, 0.0, 4.0, 55, "sister susie sits on thistles");
            for (int mode = 0; mode < 2; ++mode)
            {
                proc.renderer.setForcePitch (mode == 0);
                if (auto clip = proc.renderer.renderNow (single))
                    writeWav (outDir.getChildFile (mode == 0 ? "dbg_consonant_force.wav"
                                                            : "dbg_consonant_natural.wav"),
                              clip->buffer);
            }
            proc.renderer.setForcePitch (true);
        }

        proc.setInternalTempo (120.0);
    }

    proc.setInternalTransport (false);

    std::printf ("\n%d check(s) failed. Files in %s\n", results.failed, outDir.getFullPathName().toRawUTF8());
    return results.failed == 0 ? 0 : 1;
}
