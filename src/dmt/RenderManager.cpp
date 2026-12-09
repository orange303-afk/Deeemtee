#include "RenderManager.h"
#include "AudioTools.h"

#if JUCE_WINDOWS
 #define WIN32_LEAN_AND_MEAN
 #include <windows.h>
 #include <objbase.h>
#endif

#include <algorithm>
#include <cmath>
#include <set>

namespace dmt
{

namespace
{
    bool endsWithLink (const juce::String& t)
    {
        const auto s = t.trim();
        return s.endsWithChar ('-') || s.endsWithChar ('+');
    }

    bool startsWithLink (const juce::String& t)
    {
        const auto s = t.trim();
        return s.startsWithChar ('-') || s.startsWithChar ('+');
    }

    juce::String stripLinkMarkers (const juce::String& t)
    {
        auto s = t.trim();
        while (s.startsWithChar ('-') || s.startsWithChar ('+'))
            s = s.substring (1).trimStart();
        while (s.endsWithChar ('-') || s.endsWithChar ('+'))
            s = s.dropLastCharacters (1).trimEnd();
        return s;
    }

    juce::String makeL1Key (const juce::String& voiceId, const juce::String& text,
                            int ratePercent, double sr, bool withWorld)
    {
        juce::String k;
        k << voiceId << '|' << ratePercent << '|' << (int) std::lround (sr)
          << (withWorld ? "|w|" : "|r|") << text.hashCode64();
        return k;
    }
}

RenderManager::RenderManager (std::unique_ptr<SpeechEngine> engineToOwn)
    : juce::Thread ("dmt-render"), engine (std::move (engineToOwn))
{
    startThread (juce::Thread::Priority::low);
}

RenderManager::~RenderManager()
{
    signalThreadShouldExit();
    wakeUp.signal();
    // Generous join timeout so the worker finishes any in-flight SAPI/WORLD call cleanly
    // instead of risking TerminateThread() inside COM/heap locks.
    stopThread (12000);

    delete plan.exchange (nullptr);
    for (auto& r : retired)
        delete r.plan;
}

void RenderManager::setSampleRate (double newSampleRate)
{
    {
        const juce::ScopedLock sl (lock);
        if (juce::approximatelyEqual (sampleRate, newSampleRate))
            return;
        sampleRate = newSampleRate;
        analysisCache.clear();
    }
    prune();
    publish();
    trigger();
}

void RenderManager::setTempo (double bpm)
{
    {
        const juce::ScopedLock sl (lock);
        if (juce::approximatelyEqual (tempo, bpm))
            return;
        tempo = bpm;
    }
    publish();
    trigger();
}

void RenderManager::setMode (SpeechMode newMode)
{
    {
        const juce::ScopedLock sl (lock);
        if (settings.mode == newMode) return;
        settings.mode = newMode;
    }
    prune();
    publish();
    trigger();
}

void RenderManager::setEngineMode (SynthEngineMode newEngine)
{
    {
        const juce::ScopedLock sl (lock);
        if (settings.engineMode == newEngine) return;
        settings.engineMode = newEngine;
    }
    prune();
    publish();
    trigger();
}

void RenderManager::setForcePitch (bool shouldForce)
{
    {
        const juce::ScopedLock sl (lock);
        if (settings.forcePitch == shouldForce) return;
        settings.forcePitch = shouldForce;
    }
    prune();
    publish();
    trigger();
}

void RenderManager::setRatePercent (int percent)
{
    {
        const juce::ScopedLock sl (lock);
        if (settings.ratePercent == percent) return;
        settings.ratePercent = percent;
    }
    prune();
    publish();
    trigger();
}

void RenderManager::setFormantShift (float semitones)
{
    {
        const juce::ScopedLock sl (lock);
        if (std::abs (settings.formantShift - semitones) < 0.05f) return;
        settings.formantShift = semitones;
    }
    prune();
    publish();
    trigger();
}

void RenderManager::setFormantLink (float linkAmount)
{
    {
        const juce::ScopedLock sl (lock);
        if (std::abs (settings.formantLink - linkAmount) < 0.01f) return;
        settings.formantLink = linkAmount;
    }
    prune();
    publish();
    trigger();
}

void RenderManager::setVibratoDepth (float cents)
{
    {
        const juce::ScopedLock sl (lock);
        if (std::abs (settings.vibratoDepth - cents) < 0.2f) return;
        settings.vibratoDepth = cents;
    }
    prune();
    publish();
    trigger();
}

void RenderManager::setRobotize (float amount)
{
    {
        const juce::ScopedLock sl (lock);
        if (std::abs (settings.robotize - amount) < 0.01f) return;
        settings.robotize = amount;
    }
    prune();
    publish();
    trigger();
}

void RenderManager::setLegatoGlide (bool enabled)
{
    {
        const juce::ScopedLock sl (lock);
        if (settings.legatoGlide == enabled) return;
        settings.legatoGlide = enabled;
    }
    prune();
    publish();
    trigger();
}

void RenderManager::setVoice (const juce::String& voiceId)
{
    {
        const juce::ScopedLock sl (lock);
        if (voice == voiceId) return;
        voice = voiceId;
    }
    prune();
    publish();
    trigger();
}

void RenderManager::setPart (PartPtr newPart)
{
    {
        const juce::ScopedLock sl (lock);
        part = std::move (newPart);
    }
    prune();
    publish();
    trigger();
}

void RenderManager::setMidiScriptMode (bool enabled)
{
    {
        const juce::ScopedLock sl (lock);
        if (midiScriptMode == enabled)
            return;
        midiScriptMode = enabled;
    }
    publish();
    trigger();
}

void RenderManager::setMidiScriptLines (std::vector<MidiScriptLine> lines)
{
    {
        const juce::ScopedLock sl (lock);
        midiScriptLines = std::move (lines);
    }
    prune();
    publish();
    trigger();
}

juce::String RenderManager::getLastError() const
{
    const juce::ScopedLock sl (lock);
    return lastError;
}

void RenderManager::trigger()
{
    wakeUp.signal();
}

void RenderManager::collectGarbage()
{
    const auto currentBlock = blocks.load (std::memory_order_acquire);
    const auto activeMinGen = minActiveGen.load (std::memory_order_acquire);

    std::vector<Retired> toFree;
    {
        const juce::ScopedLock sl (retiredLock);
        for (auto it = retired.begin(); it != retired.end();)
        {
            // Safe to free ONLY once the audio thread has completed >= 2 blocks
            // AND no active voice still references this plan's generation.
            const bool audioAdvanced = currentBlock - it->atBlock >= 2;
            const bool notReferencedByVoices = (activeMinGen == 0 || it->generation < activeMinGen);

            if (audioAdvanced && notReferencedByVoices)
            {
                toFree.push_back (*it);
                it = retired.erase (it);
            }
            else
            {
                ++it;
            }
        }
    }

    for (auto& r : toFree)
        delete r.plan;
}

std::vector<RenderManager::ResolvedNoteJob> RenderManager::resolvePartJobs (
    const PartSnapshot& snapshot,
    const RenderSettings& s,
    const juce::String& globalVoice,
    double sr, double bpm) const
{
    // Sort indices chronologically so we can detect hyphen-linked syllable chains
    // and legato pitch glides cleanly.
    std::vector<size_t> order (snapshot.notes.size());
    for (size_t i = 0; i < order.size(); ++i)
        order[i] = i;

    std::sort (order.begin(), order.end(), [&] (size_t a, size_t b)
    {
        const auto& na = snapshot.notes[a];
        const auto& nb = snapshot.notes[b];
        if (std::abs (na.startBeat - nb.startBeat) > 1.0e-6)
            return na.startBeat < nb.startBeat;
        return na.id < nb.id;
    });

    std::vector<ResolvedNoteJob> jobs (snapshot.notes.size());

    for (size_t idx = 0; idx < order.size(); ++idx)
    {
        const auto& n = snapshot.notes[order[idx]];
        auto& job = jobs[order[idx]];
        job.note = n;
        job.effectiveVoice = n.voiceId.isNotEmpty() ? n.voiceId : globalVoice;
        job.speakText = stripLinkMarkers (n.text);
        job.sliceStart = 0.0;
        job.sliceEnd = 1.0;
        job.chainIndex = 0;
        job.chainCount = 1;
        job.glideFromMidi = -1;
    }

    // Detect hyphen-linked syllable chains: e.g. "di-" -> "vi-" -> "ne" or "di" -> "-vi" -> "-ne"
    // Consecutive notes with the same voice and small gap (<= 0.5 beats) linked by '-' or '+'
    // get rendered as ONE joined word/phrase ("divine") and cleanly segmented across the notes.
    size_t i = 0;
    while (i < order.size())
    {
        const auto& firstNote = snapshot.notes[order[i]];
        if (firstNote.text.trim().isEmpty())
        {
            ++i;
            continue;
        }

        std::vector<size_t> chain;
        chain.push_back (order[i]);

        size_t j = i + 1;
        while (j < order.size())
        {
            const auto& prev = snapshot.notes[chain.back()];
            const auto& curr = snapshot.notes[order[j]];

            if (curr.text.trim().isEmpty())
                break;

            const auto prevVoice = prev.voiceId.isNotEmpty() ? prev.voiceId : globalVoice;
            const auto currVoice = curr.voiceId.isNotEmpty() ? curr.voiceId : globalVoice;
            const double gap = curr.startBeat - prev.endBeat();
            const bool linked = (endsWithLink (prev.text) || startsWithLink (curr.text));

            if (linked && prevVoice == currVoice && gap >= -0.05 && gap <= 0.5)
            {
                chain.push_back (order[j]);
                ++j;
            }
            else
            {
                break;
            }
        }

        if (chain.size() > 1)
        {
            juce::String joined;
            for (size_t k = 0; k < chain.size(); ++k)
                joined += stripLinkMarkers (snapshot.notes[chain[k]].text);

            const int count = (int) chain.size();
            for (int k = 0; k < count; ++k)
            {
                auto& job = jobs[chain[(size_t) k]];
                job.speakText = joined;
                job.chainIndex = k;
                job.chainCount = count;
                if (k > 0 && s.legatoGlide)
                    job.glideFromMidi = snapshot.notes[chain[(size_t) (k - 1)]].midiNote;
            }
        }
        else if (i > 0 && s.legatoGlide)
        {
            const auto& prev = snapshot.notes[order[i - 1]];
            const auto& curr = snapshot.notes[order[i]];
            const double gap = curr.startBeat - prev.endBeat();
            if (prev.text.trim().isNotEmpty() && gap >= -0.05 && gap <= 0.08
                && prev.midiNote != curr.midiNote)
            {
                jobs[order[i]].glideFromMidi = prev.midiNote;
            }
        }

        i = (chain.size() > 1) ? j : (i + 1);
    }

    for (auto& job : jobs)
        job.cacheKey = makeContentKey (job, s, sr, bpm);

    return jobs;
}

juce::String RenderManager::makeContentKey (const ResolvedNoteJob& job,
                                            const RenderSettings& s,
                                            double sr, double bpm) const
{
    // Content-only key (NO note.id!): duplicated or repeated notes share cached clips!
    juce::String key;
    key << job.effectiveVoice
        << '|' << (int) s.engineMode
        << '|' << (int) s.mode
        << '|' << (s.forcePitch ? 'p' : 'n')
        << '|' << s.ratePercent
        << '|' << job.note.midiNote
        << '|' << job.glideFromMidi
        << '|' << juce::String (s.formantShift, 1)
        << '|' << juce::String (s.formantLink, 2)
        << '|' << juce::String (s.vibratoDepth, 1)
        << '|' << juce::String (s.robotize, 2)
        << '|' << job.chainIndex << '/' << job.chainCount;

    if (s.mode == SpeechMode::fit || s.mode == SpeechMode::chop)
    {
        const double durSec = job.note.lengthBeats * 60.0 / juce::jmax (20.0, bpm);
        key << "|d" << juce::String (durSec, 3);
    }

    key << '|' << (int) std::lround (sr)
        << '|' << job.speakText.hashCode64();
    return key;
}

std::shared_ptr<const AnalyzedSpeech> RenderManager::getOrAnalyse (
    const juce::String& voiceId,
    const juce::String& text,
    int sapiRatePercent,
    double targetSr,
    bool needWorld,
    juce::String& error)
{
    const juce::String l1Key = makeL1Key (voiceId, text, sapiRatePercent, targetSr, needWorld);
    {
        const juce::ScopedLock sl (lock);
        auto it = analysisCache.find (l1Key);
        if (it != analysisCache.end())
            return it->second;
    }

    RenderedSpeech speech;
    juce::String err;
    if (threadShouldExit())
        return {};

    if (! engine->render (voiceId, text, sapiRatePercent, speech, err))
    {
        error = err.isNotEmpty() ? err : juce::String ("Render failed");
        return {};
    }

    if (threadShouldExit())
        return {};

    if (speech.buffer.getNumSamples() < 8)
    {
        error = "Voice returned an empty phrase";
        return {};
    }

    // Trim silence BEFORE resampling and analysis.
    audio::trimSilence (speech.buffer, 0.002f, speech.sampleRate);
    if (speech.buffer.getNumSamples() < 8)
    {
        error = "Voice produced silence";
        return {};
    }

    juce::AudioBuffer<float> atTargetSr;
    if (std::abs (speech.sampleRate - targetSr) > 1.0)
    {
        const double ratio = speech.sampleRate / targetSr;
        const int outLen = juce::jmax (16, (int) std::llround ((double) speech.buffer.getNumSamples() / ratio));
        audio::resample (speech.buffer, ratio, atTargetSr, outLen);
    }
    else
    {
        atTargetSr = std::move (speech.buffer);
    }

    if (threadShouldExit())
        return {};

    auto analyzed = analyseSpeech (atTargetSr, targetSr, needWorld);

    {
        const juce::ScopedLock sl (lock);
        if (analysisCache.size() > 192)
            analysisCache.erase (analysisCache.begin());
        analysisCache[l1Key] = analyzed;
    }

    return analyzed;
}

std::shared_ptr<const Clip> RenderManager::buildJob (const ResolvedNoteJob& job, juce::String& error)
{
    if (job.speakText.trim().isEmpty())
    {
        error = "Empty phrase";
        return {};
    }

    double sr = 44100.0;
    double bpm = 120.0;
    RenderSettings s;
    {
        const juce::ScopedLock sl (lock);
        sr = sampleRate;
        bpm = tempo;
        s = settings;
    }

    const bool needWorld = (s.engineMode == SynthEngineMode::vocalWorld)
        || (s.engineMode == SynthEngineMode::autoEngine && ! isPolyphonicVoiceName (job.effectiveVoice));

    // Step 1: fetch or render at user's speaking rate (cached in L1).
    auto speech = getOrAnalyse (job.effectiveVoice, job.speakText, s.ratePercent, sr, needWorld, error);
    if (speech == nullptr)
        return {};

    const double targetSeconds = (s.mode == SpeechMode::fit || s.mode == SpeechMode::chop)
        ? (job.note.lengthBeats * 60.0 / juce::jmax (20.0, bpm))
        : 0.0;

    // For single (non-chained) Fit notes that are much longer than the natural speech,
    // ask SAPI to speak slower first so WORLD/Stretch has less stretching to do.
    if (s.mode == SpeechMode::fit && job.chainCount == 1 && targetSeconds > 0.05)
    {
        const double naturalSeconds = (double) speech->rawMono.getNumSamples() / speech->sampleRate;
        const double needed = targetSeconds / juce::jmax (0.05, naturalSeconds);

        if (needed > 1.45 || needed < 0.65)
        {
            const int limit = needed < 0.65 ? 3 : 7;
            const int slowerSteps = juce::jlimit (-limit, limit,
                (int) std::lround (std::log (needed) / std::log (1.28)));
            const int adjustedRate = juce::jlimit (-50, 50, s.ratePercent - slowerSteps * 5);

            if (adjustedRate != s.ratePercent)
            {
                juce::String dummyErr;
                if (auto alt = getOrAnalyse (job.effectiveVoice, job.speakText, adjustedRate, sr, needWorld, dummyErr))
                    speech = std::move (alt);
            }
        }
    }

    // Step 2: resolve syllable slice bounds for hyphen-linked chains.
    double sliceStart = 0.0;
    double sliceEnd = 1.0;
    if (job.chainCount > 1)
    {
        const auto bounds = findSyllableBoundaries (*speech, job.chainCount);
        if (job.chainIndex >= 0 && job.chainIndex + 1 < (int) bounds.size())
        {
            sliceStart = bounds[(size_t) job.chainIndex];
            sliceEnd = bounds[(size_t) (job.chainIndex + 1)];
        }
    }

    // Step 3: synthesize pitched & time-mapped audio.
    SynthParams sp;
    sp.engineMode = s.engineMode;
    sp.speechMode = s.mode;
    sp.forcePitch = s.forcePitch;
    sp.midiNote = job.note.midiNote;
    sp.glideFromMidiNote = job.glideFromMidi;
    sp.glideSeconds = 0.07;
    sp.targetDurationSeconds = targetSeconds;
    sp.formantShiftSemitones = (double) s.formantShift;
    sp.formantLink = (double) s.formantLink;
    sp.vibratoDepthCents = (double) s.vibratoDepth;
    sp.robotize = (double) s.robotize;
    sp.sliceStart = sliceStart;
    sp.sliceEnd = sliceEnd;
    sp.voiceNameHint = job.effectiveVoice;

    juce::AudioBuffer<float> finalMono;
    synthesizeVocal (*speech, sp, finalMono);

    if (finalMono.getNumSamples() < 8)
    {
        error = "Synthesis produced silence";
        return {};
    }

    // Active-RMS loudness normalization with peak ceiling.
    audio::normalizeLoudness (finalMono, 0.19f, 0.68f);

    // WORLD synthesis can introduce a tiny quiet unvoiced lead-in on breathy starts
    // (like "h"); trim leading silence so every phrase attacks tightly on the beat.
    if (s.mode == SpeechMode::speech)
    {
        audio::trimSilence (finalMono, 0.002f, sr);
    }
    else
    {
        const auto* d = finalMono.getReadPointer (0);
        const int n = finalMono.getNumSamples();
        int first = 0;
        while (first < n && std::abs (d[first]) < 0.002f)
            ++first;
        if (first > 16 && first < n / 2)
        {
            juce::AudioBuffer<float> shifted (1, n);
            shifted.clear();
            shifted.copyFrom (0, 0, finalMono, 0, first, n - first);
            finalMono = std::move (shifted);
        }
    }

    auto clip = std::make_shared<Clip>();
    audio::monoToStereo (finalMono, clip->buffer);
    audio::applyEdgeFades (clip->buffer, sr, 0.003);
    clip->sampleRate = sr;
    clip->waveform = audio::buildWaveformPreview (finalMono);

    const int maxSamples = (int) (30.0 * sr);
    if (clip->buffer.getNumSamples() > maxSamples)
        clip->buffer.setSize (2, maxSamples, true, true, true);

    error.clear();
    return clip;
}

juce::String RenderManager::makeScriptKey (const juce::String& text, const RenderSettings& s,
                                           const juce::String& globalVoice, double sr) const
{
    juce::String k;
    k << "midi|" << globalVoice
      << '|' << (int) s.engineMode
      << '|' << (s.forcePitch ? 1 : 0)
      << '|' << s.ratePercent
      << '|' << (int) std::lround (s.formantShift * 10.0f)
      << '|' << (int) std::lround (s.vibratoDepth)
      << '|' << (int) std::lround (s.robotize * 100.0f)
      << '|' << (int) std::lround (sr)
      << '|' << text.trim().hashCode64();
    return k;
}

RenderManager::ScriptClipEntry RenderManager::buildScriptLine (const juce::String& rawText, juce::String& error)
{
    ScriptClipEntry result;
    const auto text = rawText.trim();
    if (text.isEmpty())
    {
        error = "Empty line";
        return result;
    }

    double sr = 44100.0;
    RenderSettings s;
    juce::String globalVoice;
    {
        const juce::ScopedLock sl (lock);
        sr = sampleRate;
        s = settings;
        globalVoice = voice;
    }

    const bool needWorld = (s.engineMode == SynthEngineMode::vocalWorld)
        || (s.engineMode == SynthEngineMode::autoEngine && ! isPolyphonicVoiceName (globalVoice));

    auto speech = getOrAnalyse (globalVoice, text, s.ratePercent, sr, needWorld, error);
    if (speech == nullptr)
        return result;

    SynthParams sp;
    sp.engineMode = s.engineMode;
    sp.speechMode = SpeechMode::speech; // natural length; duration is shaped live via MIDI gate/sustain
    sp.forcePitch = s.forcePitch;
    sp.midiNote = kNaturalNote;         // C4 base pitch; transposed live by incoming MIDI note
    sp.glideFromMidiNote = -1;
    sp.targetDurationSeconds = 0.0;
    sp.formantShiftSemitones = (double) s.formantShift;
    sp.formantLink = 0.0;               // applied dynamically in realtime for the pressed MIDI note
    sp.vibratoDepthCents = (double) s.vibratoDepth;
    sp.robotize = (double) s.robotize;
    sp.sliceStart = 0.0;
    sp.sliceEnd = 1.0;
    sp.voiceNameHint = globalVoice;

    juce::AudioBuffer<float> finalMono;
    synthesizeVocal (*speech, sp, finalMono);

    if (finalMono.getNumSamples() < 8)
    {
        error = "Synthesis produced silence";
        return result;
    }

    audio::normalizeLoudness (finalMono, 0.19f, 0.68f);
    audio::trimSilence (finalMono, 0.002f, sr);

    const int nSamples = finalMono.getNumSamples();
    if (nSamples < 8)
    {
        error = "Synthesis produced silence";
        return result;
    }

    // Locate the best steady-vowel sustain region in the latter 65% of the phrase
    // so holding a MIDI note in FIT mode can smoothly sustain the vowel until Note Off.
    if (! speech->stretchWeight.empty() && nSamples > (int) (0.18 * sr))
    {
        const int numFrames = (int) speech->stretchWeight.size();
        const int winFrames = juce::jmax (6, (int) std::lround (85.0 / juce::jmax (1.0, speech->framePeriodMs)));
        if (numFrames > winFrames + 4)
        {
            const int startSearch = juce::jmax (0, (int) (numFrames * 0.35));
            const int endSearch = juce::jmax (startSearch + 1, numFrames - winFrames - 2);
            int bestF = -1;
            float bestScore = 0.28f; // require a genuinely voiced/steady vowel

            for (int f = startSearch; f < endSearch; ++f)
            {
                float sum = 0.0f;
                for (int k = 0; k < winFrames; ++k)
                    sum += speech->stretchWeight[(size_t) (f + k)];
                const float avg = sum / (float) winFrames;
                // Slightly prefer later vowels (closer to the end of the word)
                const float posBias = 1.0f + 0.15f * ((float) (f - startSearch) / (float) juce::jmax (1, endSearch - startSearch));
                if (avg * posBias > bestScore)
                {
                    bestScore = avg * posBias;
                    bestF = f;
                }
            }

            if (bestF >= 0)
            {
                const int s0 = (int) std::llround ((double) bestF / (double) numFrames * (double) nSamples);
                const int s1 = (int) std::llround ((double) (bestF + winFrames) / (double) numFrames * (double) nSamples);
                const int minLoop = (int) (0.045 * sr);
                if (s1 - s0 >= minLoop && s0 >= (int) (0.10 * nSamples) && s1 <= (int) (0.94 * nSamples))
                {
                    result.sustainStartSample = s0;
                    result.sustainEndSample = s1;
                }
            }
        }
    }

    auto clip = std::make_shared<Clip>();
    audio::monoToStereo (finalMono, clip->buffer);
    audio::applyEdgeFades (clip->buffer, sr, 0.003);
    clip->sampleRate = sr;
    clip->waveform = audio::buildWaveformPreview (finalMono);

    const int maxSamples = (int) (30.0 * sr);
    if (clip->buffer.getNumSamples() > maxSamples)
        clip->buffer.setSize (2, maxSamples, true, true, true);

    result.clip = std::move (clip);
    result.baseMidiNote = (double) kNaturalNote;
    error.clear();
    return result;
}

void RenderManager::run()
{
#if JUCE_WINDOWS
    // Initialize MTA COM once for the lifetime of this worker thread instead of
    // spinning COM apartment teardown up/down on every phrase render.
    const HRESULT comHr = CoInitializeEx (nullptr, COINIT_MULTITHREADED);
    const bool comOwned = SUCCEEDED (comHr);
#endif

    while (! threadShouldExit())
    {
        wakeUp.wait (60);
        if (threadShouldExit())
            break;

        std::vector<ResolvedNoteJob> todo;
        struct PendingScriptJob { juce::String key; juce::String text; };
        std::vector<PendingScriptJob> scriptTodo;
        bool inScriptMode = false;

        {
            const juce::ScopedLock sl (lock);
            inScriptMode = midiScriptMode;

            if (inScriptMode)
            {
                std::set<juce::String> queuedKeys;
                for (const auto& line : midiScriptLines)
                {
                    const auto trimmed = line.text.trim();
                    if (trimmed.isEmpty())
                        continue;
                    const auto key = makeScriptKey (trimmed, settings, voice, sampleRate);
                    if (scriptClips.find (key) == scriptClips.end() && queuedKeys.insert (key).second)
                        scriptTodo.push_back ({ key, trimmed });
                }
                pending.store ((int) scriptTodo.size());
            }
            else if (part != nullptr)
            {
                const auto jobs = resolvePartJobs (*part, settings, voice, sampleRate, tempo);
                std::set<juce::String> queuedKeys;

                for (const auto& j : jobs)
                {
                    if (j.speakText.trim().isEmpty())
                        continue;
                    if (clips.find (j.cacheKey) == clips.end() && queuedKeys.insert (j.cacheKey).second)
                        todo.push_back (j);
                }

                // Render the currently dragged/auditioned note FIRST for instant pitch feedback.
                const auto prioId = priorityNoteId.load (std::memory_order_acquire);
                if (prioId != 0 && todo.size() > 1)
                {
                    std::stable_partition (todo.begin(), todo.end(),
                                           [prioId] (const ResolvedNoteJob& j) { return j.note.id == prioId; });
                }

                pending.store ((int) todo.size());
            }
            else
            {
                pending.store (0);
                continue;
            }
        }

        if (inScriptMode)
        {
            if (scriptTodo.empty())
            {
                pending.store (0);
                continue;
            }

            busy.store (true);
            for (const auto& sj : scriptTodo)
            {
                if (threadShouldExit())
                    break;

                {
                    const juce::ScopedLock sl (lock);
                    if (! midiScriptMode)
                        break;
                    if (scriptClips.find (sj.key) != scriptClips.end())
                    {
                        pending.fetch_sub (1);
                        continue;
                    }
                }

                juce::String error;
                auto entry = buildScriptLine (sj.text, error);

                {
                    const juce::ScopedLock sl (lock);
                    if (entry.clip != nullptr)
                        scriptClips[sj.key] = std::move (entry);
                    else if (error.isNotEmpty())
                        lastError = error;
                }

                pending.fetch_sub (1);
                publish();
            }

            busy.store (false);
            if (! threadShouldExit())
                publish();
            continue;
        }

        if (todo.empty())
        {
            pending.store (0);
            continue;
        }

        busy.store (true);

        for (const auto& job : todo)
        {
            if (threadShouldExit())
                break;

            // If user dragged the priority note to a new pitch, restart queue immediately
            // so we don't waste time finishing stale intermediate pitches.
            const auto prioId = priorityNoteId.load (std::memory_order_acquire);
            if (prioId != 0 && job.note.id != prioId)
            {
                bool prioNeedsWork = false;
                {
                    const juce::ScopedLock sl (lock);
                    if (part != nullptr)
                    {
                        const auto curJobs = resolvePartJobs (*part, settings, voice, sampleRate, tempo);
                        for (const auto& cj : curJobs)
                            if (cj.note.id == prioId && cj.speakText.trim().isNotEmpty()
                                && clips.find (cj.cacheKey) == clips.end())
                                prioNeedsWork = true;
                    }
                }
                if (prioNeedsWork)
                    break;
            }

            {
                const juce::ScopedLock sl (lock);
                if (clips.find (job.cacheKey) != clips.end())
                {
                    pending.fetch_sub (1);
                    continue;
                }
            }

            juce::String error;
            auto clip = buildJob (job, error);

            {
                const juce::ScopedLock sl (lock);
                if (clip != nullptr)
                    clips[job.cacheKey] = clip;
                else if (error.isNotEmpty())
                    lastError = error;
            }

            pending.fetch_sub (1);
            publish();
        }

        busy.store (false);
        if (! threadShouldExit())
            publish();
    }

#if JUCE_WINDOWS
    if (comOwned)
        CoUninitialize();
#endif
}

void RenderManager::publish()
{
    PartPtr currentPart;
    std::vector<MidiScriptLine> currentScript;
    RenderSettings s;
    juce::String globalVoice;
    double sr = 44100.0, bpm = 120.0;

    {
        const juce::ScopedLock sl (lock);
        currentPart = part;
        currentScript = midiScriptLines;
        s = settings;
        globalVoice = voice;
        sr = sampleRate;
        bpm = tempo;
    }

    std::vector<ResolvedNoteJob> jobs;
    if (currentPart != nullptr)
        jobs = resolvePartJobs (*currentPart, s, globalVoice, sr, bpm);

    auto* next = new PlaybackPlan();
    next->notes.reserve (jobs.size());
    next->scriptLines.reserve (currentScript.size());

    {
        const juce::ScopedLock sl (lock);
        next->generation = nextGeneration++;

        for (const auto& j : jobs)
        {
            PlanNote pn;
            pn.id = j.note.id;
            pn.startBeat = j.note.startBeat;
            pn.lengthBeats = j.note.lengthBeats;
            pn.midiNote = j.note.midiNote;
            pn.velocity = j.note.velocity;
            pn.hasText = j.speakText.trim().isNotEmpty();

            if (pn.hasText)
            {
                auto it = clips.find (j.cacheKey);
                if (it != clips.end())
                    pn.clip = it->second;
            }

            next->notes.push_back (std::move (pn));
        }

        for (const auto& line : currentScript)
        {
            const auto trimmed = line.text.trim();
            if (trimmed.isEmpty())
                continue;

            PlanScriptLine pl;
            pl.lineIndex = line.lineIndex;
            pl.hasText = true;

            const auto key = makeScriptKey (trimmed, s, globalVoice, sr);
            auto it = scriptClips.find (key);
            if (it != scriptClips.end())
            {
                pl.clip = it->second.clip;
                pl.sustainStartSample = it->second.sustainStartSample;
                pl.sustainEndSample = it->second.sustainEndSample;
                pl.baseMidiNote = it->second.baseMidiNote;
            }

            next->scriptLines.push_back (std::move (pl));
        }
    }

    auto* old = plan.exchange (next, std::memory_order_acq_rel);

    if (old != nullptr)
    {
        const juce::ScopedLock sl (retiredLock);
        retired.push_back ({ old, old->generation, blocks.load (std::memory_order_acquire) });
    }
}

void RenderManager::prune()
{
    const juce::ScopedLock sl (lock);
    if (part == nullptr)
    {
        clips.clear();
        return;
    }

    // Keep recently synthesized clips cached (up to 256 entries) so dragging a note
    // back and forth across pitches replays cached pitches with 0 ms latency!
    constexpr size_t kMaxCachedClips = 256;
    if (clips.size() <= kMaxCachedClips)
        return;

    const auto jobs = resolvePartJobs (*part, settings, voice, sampleRate, tempo);
    std::set<juce::String> keep;
    for (const auto& j : jobs)
        if (j.speakText.trim().isNotEmpty())
            keep.insert (j.cacheKey);

    for (auto it = clips.begin(); it != clips.end() && clips.size() > kMaxCachedClips;)
    {
        if (keep.count (it->first) == 0)
            it = clips.erase (it);
        else
            ++it;
    }

    constexpr size_t kMaxScriptClips = 256;
    if (scriptClips.size() > kMaxScriptClips)
    {
        std::set<juce::String> keepScript;
        for (const auto& line : midiScriptLines)
        {
            const auto trimmed = line.text.trim();
            if (trimmed.isNotEmpty())
                keepScript.insert (makeScriptKey (trimmed, settings, voice, sampleRate));
        }

        for (auto it = scriptClips.begin(); it != scriptClips.end() && scriptClips.size() > kMaxScriptClips;)
        {
            if (keepScript.count (it->first) == 0)
                it = scriptClips.erase (it);
            else
                ++it;
        }
    }
}

std::map<juce::String, std::shared_ptr<const Clip>> RenderManager::snapshotCachedClips() const
{
    const juce::ScopedLock sl (lock);
    std::map<juce::String, std::shared_ptr<const Clip>> active;
    if (part == nullptr)
        return active;

    // Only serialize clips actually used by the current part (not drag-history cache).
    const auto jobs = resolvePartJobs (*part, settings, voice, sampleRate, tempo);
    for (const auto& j : jobs)
    {
        if (j.speakText.trim().isEmpty())
            continue;
        auto it = clips.find (j.cacheKey);
        if (it != clips.end() && it->second != nullptr)
            active[j.cacheKey] = it->second;
    }
    return active;
}

void RenderManager::injectCachedClips (const std::map<juce::String, std::shared_ptr<const Clip>>& injected)
{
    {
        const juce::ScopedLock sl (lock);
        for (const auto& kv : injected)
            if (kv.second != nullptr)
                clips[kv.first] = kv.second;
    }
    publish();
}

juce::String RenderManager::getCacheKeyForNote (juce::int64 noteId) const
{
    const juce::ScopedLock sl (lock);
    if (part == nullptr)
        return {};

    const auto jobs = resolvePartJobs (*part, settings, voice, sampleRate, tempo);
    for (const auto& j : jobs)
        if (j.note.id == noteId)
            return j.cacheKey;
    return {};
}

std::shared_ptr<const Clip> RenderManager::renderNow (const PhraseNote& note)
{
    ResolvedNoteJob job;
    {
        const juce::ScopedLock sl (lock);
        if (part != nullptr)
        {
            const auto jobs = resolvePartJobs (*part, settings, voice, sampleRate, tempo);
            bool matched = false;
            for (const auto& j : jobs)
            {
                if (j.note.id == note.id && j.note.sameContent (note))
                {
                    job = j;
                    matched = true;
                    break;
                }
            }
            if (! matched)
            {
                job.note = note;
                job.effectiveVoice = note.voiceId.isNotEmpty() ? note.voiceId : voice;
                job.speakText = stripLinkMarkers (note.text);
                job.cacheKey = makeContentKey (job, settings, sampleRate, tempo);
            }
        }
        else
        {
            job.note = note;
            job.effectiveVoice = note.voiceId.isNotEmpty() ? note.voiceId : voice;
            job.speakText = stripLinkMarkers (note.text);
            job.cacheKey = makeContentKey (job, settings, sampleRate, tempo);
        }

        auto it = clips.find (job.cacheKey);
        if (it != clips.end())
            return it->second;
    }

    juce::String error;
    auto clip = buildJob (job, error);

    {
        const juce::ScopedLock sl (lock);
        if (clip != nullptr)
            clips[job.cacheKey] = clip;
        else if (error.isNotEmpty())
            lastError = error;
    }

    publish();
    return clip;
}

void RenderManager::ensureAllRendered()
{
    bool inScriptMode = false;
    std::vector<MidiScriptLine> scriptCopy;
    RenderSettings s;
    juce::String globalVoice;
    double sr = 44100.0;
    std::vector<ResolvedNoteJob> jobs;
    {
        const juce::ScopedLock sl (lock);
        inScriptMode = midiScriptMode;
        if (inScriptMode)
        {
            scriptCopy = midiScriptLines;
            s = settings;
            globalVoice = voice;
            sr = sampleRate;
        }
        else
        {
            if (part == nullptr)
                return;
            jobs = resolvePartJobs (*part, settings, voice, sampleRate, tempo);
        }
    }

    bool anyRendered = false;

    if (inScriptMode)
    {
        for (const auto& line : scriptCopy)
        {
            const auto trimmed = line.text.trim();
            if (trimmed.isEmpty())
                continue;

            const auto key = makeScriptKey (trimmed, s, globalVoice, sr);
            bool alreadyCached = false;
            {
                const juce::ScopedLock sl (lock);
                alreadyCached = (scriptClips.find (key) != scriptClips.end());
            }
            if (alreadyCached)
                continue;

            juce::String error;
            auto entry = buildScriptLine (trimmed, error);
            {
                const juce::ScopedLock sl (lock);
                if (entry.clip != nullptr)
                {
                    scriptClips[key] = std::move (entry);
                    anyRendered = true;
                }
                else if (error.isNotEmpty())
                {
                    lastError = error;
                }
            }
        }

        if (anyRendered)
            publish();
        return;
    }
    for (const auto& j : jobs)
    {
        if (j.speakText.trim().isEmpty())
            continue;

        bool alreadyCached = false;
        {
            const juce::ScopedLock sl (lock);
            alreadyCached = (clips.find (j.cacheKey) != clips.end());
        }
        if (alreadyCached)
            continue;

        juce::String error;
        auto clip = buildJob (j, error);
        {
            const juce::ScopedLock sl (lock);
            if (clip != nullptr)
            {
                clips[j.cacheKey] = clip;
                anyRendered = true;
            }
            else if (error.isNotEmpty())
            {
                lastError = error;
            }
        }
    }

    if (anyRendered)
        publish();
}

} // namespace dmt
