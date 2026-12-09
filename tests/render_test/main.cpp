// Headless checks for the speech sequencer: timing, phrase rendering, loops.
// Usage: dmt_render_test [outputDirectory]

#include "dmt/PluginProcessor.h"

#include <juce_audio_formats/juce_audio_formats.h>
#include <juce_events/juce_events.h>
#include "dmt/AudioTools.h"
#include "dmt/PitchTracker.h"
#include "dmt/Psola.h"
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

    std::printf ("engine: %s, voice: %s, defaultPreset: %s (%zu notes)\n",
                 proc.getEngineName().toRawUTF8(), proc.getVoiceId().toRawUTF8(),
                 proc.getCurrentPresetName().toRawUTF8(), proc.part.getNotes().size());

    results.check (proc.getCurrentPresetName() == "Schpongled" && proc.part.getNotes().size() == 26,
                   "default Schpongled preset loaded automatically with 26 notes");

    // Reset vibrato to 10 cents for strict pitch steadiness measurements below.
    proc.renderer.setVibratoDepth (10.0f);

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
            if (v.name == "BadNews" || v.name == "Bad News"
                || v.name == "GoodNews" || v.name == "Good News"
                || v.name == "Cellos")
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

            const auto track = dmt::analysePitch (clip->buffer, clip->sampleRate);
            if (track.getNumFrames() == 0 || track.medianF0 <= 0.0f)
            {
                results.check (false, label + ": no pitch detected");
                return std::nullopt;
            }

            std::vector<float> voiced;
            for (int i = 0; i < track.getNumFrames(); ++i)
                if (track.voiced[(size_t) i] != 0)
                    voiced.push_back (track.f0[(size_t) i]);

            double sum = 0.0;
            for (auto v : voiced) sum += v;
            const double mean = sum / (double) voiced.size();

            double variance = 0.0, centsVariance = 0.0;
            for (auto v : voiced)
            {
                variance += (v - mean) * (v - mean);
                const double c = 1200.0 * std::log2 ((double) v / mean);
                centsVariance += c * c;
            }
            const double sd = std::sqrt (variance / (double) voiced.size());
            const double sdCents = std::sqrt (centsVariance / (double) voiced.size());

            const double target = 440.0 * std::pow (2.0, (midiNote - 69) / 12.0);
            const double cents = 1200.0 * std::log2 (mean / target);

            std::printf ("  %-16s mean %.1f Hz (target %.1f), sd %.1f Hz / %.0f cents, %+.0f cents\n",
                         label.toRawUTF8(), mean, target, sd, sdCents, cents);

            return std::pair<double, double> { cents, sdCents };
        };

        const auto forced = measure (true, 60, "force C4");
        const auto natural = measure (false, 60, "natural");


        if (forced.has_value())
        {
            results.check (std::abs (forced->first) < 40.0,
                           "forced pitch within 40 cents of C4: " + juce::String (forced->first, 0) + " cents");
            results.check (forced->second < 150.0,
                           "forced pitch is steady: " + juce::String (forced->second, 0) + " cents sd");
        }

        if (natural.has_value())
            results.check (natural->second > forced->second,
                           "natural melody wanders more than the forced note ("
                               + juce::String (natural->second, 0) + " vs " + juce::String (forced->second, 0) + " cents)");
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
            const int n = clip->buffer.getNumSamples();

            float maxDelta = 0.0f;
            for (int i = 1; i < n; ++i)
                maxDelta = juce::jmax (maxDelta, std::abs (d[i] - d[i - 1]));

            const auto track = dmt::analysePitch (clip->buffer, clip->sampleRate);
            const double target = 196.0;

            std::vector<double> deviations;
            for (int i = 0; i < track.getNumFrames(); ++i)
            {
                const double t = i * track.hopSeconds;
                if (t < 0.2 || t > 2.2 || track.voiced[(size_t) i] == 0)
                    continue;
                deviations.push_back (std::abs (1200.0 * std::log2 ((double) track.f0[(size_t) i] / target)));
            }

            std::sort (deviations.begin(), deviations.end());
            const double medianCents = deviations.empty() ? 9999.0 : deviations[deviations.size() / 2];
            const double worstCents = deviations.empty() ? 9999.0 : deviations[(size_t) ((double) deviations.size() * 0.9)];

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
        }

        proc.setInternalTempo (120.0);
    }

    // ---- 7. New engines, hyphen syllable chain, Shpongle FX & clip embedding --
    {
        std::printf ("test 7: engines, syllable chain, FX & state embedding\n");
        proc.setInternalTempo (110.0);
        proc.renderer.setMode (dmt::SpeechMode::fit);
        proc.renderer.setForcePitch (true);

        // 7a. Hyphen-linked syllables ("di-vi-ne") on 3 distinct pitches
        std::vector<dmt::PhraseNote> sylNotes;
        sylNotes.push_back (makeNote (71, 0.0, 0.75, 55, "di-"));
        sylNotes.push_back (makeNote (72, 0.75, 0.75, 60, "vi-"));
        sylNotes.push_back (makeNote (73, 1.50, 1.50, 62, "ne"));
        proc.part.replaceAll (std::move (sylNotes));
        proc.renderer.ensureAllRendered();

        {
            juce::AudioBuffer<float> out (2, (int) (3.0 * kSampleRate));
            out.clear();
            proc.setInternalPosition (0.0);
            renderSeconds (proc, 3.0, out, 0);
            writeWav (outDir.getChildFile ("09_syllable_chain.wav"), out);
            results.check (out.getMagnitude (0, 0, out.getNumSamples()) > 0.05f, "hyphen syllable chain renders");
        }

        // 7b. Stereo Width vocal polish check
        proc.loadDemoPart();
        if (auto* wp = proc.apvts.getParameter ("width"))
            wp->setValueNotifyingHost (wp->convertTo0to1 (45.0f));
        proc.renderer.setEngineMode (dmt::SynthEngineMode::autoEngine);
        proc.renderer.ensureAllRendered();
        {
            juce::AudioBuffer<float> out (2, (int) (12.0 * kSampleRate));
            out.clear();
            proc.setInternalPosition (0.0);
            renderSeconds (proc, 12.0, out, 0);
            writeWav (outDir.getChildFile ("10_shpongle_fx_demo.wav"), out);

            double diffEnergy = 0.0;
            const auto* l = out.getReadPointer (0);
            const auto* r = out.getReadPointer (1);
            for (int i = 0; i < out.getNumSamples(); ++i)
            {
                const double d = (double) l[i] - (double) r[i];
                diffEnergy += d * d;
            }
            const double sideRms = std::sqrt (diffEnergy / (double) out.getNumSamples());
            results.check (sideRms > 0.005, "Stereo Width produces wide stereo image: side RMS "
                                           + juce::String (sideRms, 4));
        }

        // 7c. Signalsmith Stretch poly engine explicitly (e.g. for PipeOrgan/Zarvox/Cellos)
        proc.renderer.setEngineMode (dmt::SynthEngineMode::polyStretch);
        proc.renderer.ensureAllRendered();
        {
            juce::AudioBuffer<float> out (2, (int) (4.0 * kSampleRate));
            out.clear();
            proc.setInternalPosition (0.0);
            renderSeconds (proc, 4.0, out, 0);
            writeWav (outDir.getChildFile ("11_poly_stretch.wav"), out);
            results.check (out.getMagnitude (0, 0, out.getNumSamples()) > 0.05f, "Signalsmith polyStretch engine renders");
        }

        // 7d. Preset save & load (.dmtpreset) round-trip
        const auto presetFile = outDir.getChildFile ("test_roundtrip.dmtpreset");
        juce::String presetErr;
        if (auto* fp = proc.apvts.getParameter ("formant"))
            fp->setValueNotifyingHost (fp->convertTo0to1 (3.5f));
        const bool saved = proc.savePresetToFile (presetFile, presetErr);
        results.check (saved && presetFile.existsAsFile(), "preset saves to .dmtpreset file");

        dmt::DeeemteeProcessor restored;
        restored.setPlayConfigDetails (0, 2, kSampleRate, kBlockSize);
        restored.prepareToPlay (kSampleRate, kBlockSize);
        const bool loaded = restored.loadPresetFromFile (presetFile, presetErr);
        results.check (loaded, "preset loads from .dmtpreset file");
        results.check (restored.part.getNotes().size() == proc.part.getNotes().size(),
                       "preset round-trip restores all notes");
        results.check (std::abs (restored.apvts.getRawParameterValue ("formant")->load() - 3.5f) < 0.05f,
                       "preset round-trip restores vocal parameters");
        presetFile.deleteFile();
    }

    // ---- 8. MIDI Script Mode: chords, sequence, Note Off gating & state ----
    {
        std::printf ("test 8: MIDI Script mode\n");
        proc.setInternalTransport (false);
        proc.setMidiScriptText ("divine moments\n\nsecond line\nthird phrase");
        proc.setMidiScriptMode (true);
        proc.resetMidiScriptCursor();
        proc.renderer.ensureAllRendered();

        auto runMidiBlocks = [&] (int numBlocks, const juce::MidiBuffer& firstBlockMidi, float& outPeak)
        {
            juce::AudioBuffer<float> blk (2, kBlockSize);
            outPeak = 0.0f;
            for (int b = 0; b < numBlocks; ++b)
            {
                blk.clear();
                juce::MidiBuffer m = (b == 0) ? firstBlockMidi : juce::MidiBuffer();
                proc.processBlock (blk, m);
                outPeak = juce::jmax (outPeak, blk.getMagnitude (0, 0, kBlockSize));
            }
        };

        // 8a. 3-note chord within 5 ms sings line 0 together and advances next line to line 2 (skipping blank line 1)
        juce::MidiBuffer chordOn;
        chordOn.addEvent (juce::MidiMessage::noteOn (1, 60, 0.85f), 0);
        chordOn.addEvent (juce::MidiMessage::noteOn (1, 64, 0.85f), 64);
        chordOn.addEvent (juce::MidiMessage::noteOn (1, 67, 0.85f), 128);

        float chordPeak = 0.0f;
        runMidiBlocks (20, chordOn, chordPeak);
        results.check (chordPeak > 0.05f, "MIDI Script chord produced audio: peak " + juce::String (chordPeak, 3));
        results.check (proc.getMidiScriptNextEditorLine() == 2,
                       "MIDI Script chord advanced once to line 2 (got " + juce::String (proc.getMidiScriptNextEditorLine()) + ")");

        // Release chord via Note Off (CHOP/FIT gate)
        juce::MidiBuffer chordOff;
        chordOff.addEvent (juce::MidiMessage::noteOff (1, 60), 0);
        chordOff.addEvent (juce::MidiMessage::noteOff (1, 64), 0);
        chordOff.addEvent (juce::MidiMessage::noteOff (1, 67), 0);
        float offPeak = 0.0f;
        runMidiBlocks (20, chordOff, offPeak);
        float afterReleasePeak = 0.0f;
        runMidiBlocks (8, juce::MidiBuffer(), afterReleasePeak);
        results.check (proc.getMidiScriptActiveEditorLine() == -1 && afterReleasePeak < 0.01f,
                       "MIDI Script Note Off gated voices cleanly: tail " + juce::String (afterReleasePeak, 4));

        // 8b. Next single note plays line 2 and advances to line 3
        juce::MidiBuffer nextNote;
        nextNote.addEvent (juce::MidiMessage::noteOn (1, 69, 0.9f), 0);
        float note2Peak = 0.0f;
        runMidiBlocks (15, nextNote, note2Peak);
        results.check (note2Peak > 0.05f, "MIDI Script 2nd note produced audio");
        results.check (proc.getMidiScriptNextEditorLine() == 3,
                       "MIDI Script advanced to line 3 (got " + juce::String (proc.getMidiScriptNextEditorLine()) + ")");

        // 8c. State round-trip preserves midiScriptMode & midiScriptText
        juce::MemoryBlock stateBlock;
        proc.getStateInformation (stateBlock);

        dmt::DeeemteeProcessor restoredMidi;
        restoredMidi.setPlayConfigDetails (0, 2, kSampleRate, kBlockSize);
        restoredMidi.prepareToPlay (kSampleRate, kBlockSize);
        restoredMidi.setStateInformation (stateBlock.getData(), (int) stateBlock.getSize());
        results.check (restoredMidi.isMidiScriptMode(), "state round-trip restores midiScriptMode");
        results.check (restoredMidi.getMidiScriptText() == proc.getMidiScriptText(),
                       "state round-trip restores midiScriptText");

        proc.setMidiScriptMode (false);
    }

    proc.setInternalTransport (false);

    std::printf ("\n%d check(s) failed. Files in %s\n", results.failed, outDir.getFullPathName().toRawUTF8());
    return results.failed == 0 ? 0 : 1;
}
