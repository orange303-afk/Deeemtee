#include "RenderManager.h"
#include "AudioTools.h"
#include "PitchTracker.h"
#include "PitchShift.h"

#include <cmath>

namespace dmt
{

RenderManager::RenderManager (std::unique_ptr<SpeechEngine> engineToOwn)
    : juce::Thread ("dmt-render"), engine (std::move (engineToOwn))
{
    startThread (juce::Thread::Priority::low);
}

RenderManager::~RenderManager()
{
    signalThreadShouldExit();
    wakeUp.signal();
    stopThread (4000);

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
        if (mode == newMode) return;
        mode = newMode;
    }
    prune();
    publish();
    trigger();
}

void RenderManager::setForcePitch (bool shouldForce)
{
    {
        const juce::ScopedLock sl (lock);
        if (forcePitch == shouldForce)
            return;
        forcePitch = shouldForce;
    }
    prune();
    publish();
    trigger();
}

void RenderManager::setRatePercent (int percent)
{
    {
        const juce::ScopedLock sl (lock);
        if (ratePercent == percent) return;
        ratePercent = percent;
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
    const auto now = juce::Time::getMillisecondCounter();
    const auto currentBlock = blocks.load (std::memory_order_acquire);

    std::vector<Retired> toFree;
    {
        const juce::ScopedLock sl (retiredLock);
        for (auto it = retired.begin(); it != retired.end();)
        {
            const bool blockSafe = currentBlock - it->atBlock >= 2;
            const bool timeSafe = now - it->atTime > 5000;
            if (blockSafe || timeSafe)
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

juce::String RenderManager::makeKey (const PhraseNote& note) const
{
    const double semis = noteToSemitones (note.midiNote);
    juce::String key;
    key << note.id << '|' << voice << '|' << ratePercent << '|' << juce::String (semis, 3)
        << (forcePitch ? "|p" : "|n");

    if (mode == SpeechMode::fit)
        key << "|f" << juce::String (note.lengthBeats * 60.0 / juce::jmax (20.0, tempo), 4);

    key << '|' << (int) sampleRate << '|' << note.text.hashCode64();
    return key;
}

std::shared_ptr<const Clip> RenderManager::build (const PhraseNote& note, juce::String& error)
{
    juce::String localError;
    double sr = 44100.0;
    SpeechMode m = SpeechMode::speech;
    double bpm = 120.0;
    int userRate = 0;

    {
        const juce::ScopedLock sl (lock);
        sr = sampleRate;
        m = mode;
        bpm = tempo;
        userRate = ratePercent;
    }

    auto renderSpeech = [&] (int rateToUse, RenderedSpeech& out) -> bool
    {
        juce::String err;
        if (! engine->render (note.text, rateToUse, out, err))
        {
            localError = err.isNotEmpty() ? err : juce::String ("Render failed");
            return false;
        }

        if (out.buffer.getNumSamples() < 8)
        {
            localError = "Voice returned an empty phrase";
            return false;
        }

        // Voices pad their output with silence; trim it before pitch and duration
        // processing so the phrase really starts and ends where it is spoken.
        audio::trimSilence (out.buffer, 0.002f, out.sampleRate);
        return true;
    };

    RenderedSpeech speech;
    if (! renderSpeech (userRate, speech))
    {
        error = localError;
        return {};
    }

    const int fitTarget = m == SpeechMode::fit
        ? juce::jmax (16, (int) std::llround (note.lengthBeats * 60.0 / juce::jmax (20.0, bpm) * sr))
        : 0;

    // Long notes sound much better when the voice itself speaks slower instead of
    // being stretched afterwards: pick the nearest SAPI rate, then only fine-tune.
    if (fitTarget > 0)
    {
        const double naturalSeconds = (double) speech.buffer.getNumSamples() / speech.sampleRate;
        const double targetSeconds = (double) fitTarget / sr;
        const double needed = targetSeconds / juce::jmax (0.05, naturalSeconds);

        if (needed > 1.25 || needed < 0.75)
        {
            // Never speed the voice up when the phrase is going to be clipped:
            // a faster delivery mostly adds sibilance, it does not help.
            const bool willClip = needed < 0.7;

            if (! willClip)
            {
                // SAPI rate is coarse: one step is roughly a 1.25x length change.
                // Positive steps mean "speak slower", which our percent parameter
                // expresses as a negative offset.
                const int slowerSteps = juce::jlimit (-8, 8,
                                                      (int) std::lround (std::log (needed) / std::log (1.25)));
                const int adjusted = juce::jlimit (-50, 50, userRate - slowerSteps * 5);

                if (adjusted != userRate)
                {
                    RenderedSpeech slower;
                    if (renderSpeech (adjusted, slower))
                        speech = std::move (slower);
                }
            }
        }
    }

    bool force = false;
    {
        const juce::ScopedLock sl (lock);
        force = forcePitch;
    }

    // Bring the voice to the project rate first.
    const double srSpeed = speech.sampleRate / sr;
    const int baseLength = juce::jmax (1, (int) std::llround ((double) speech.buffer.getNumSamples() / srSpeed));

    juce::AudioBuffer<float> base;
    audio::resample (speech.buffer, srSpeed, base, baseLength);

    // Pitch by resampling - clean, no granular artefacts - then put the formants
    // back with a spectral envelope match so the voice keeps its character.
    const double pitchRatio = std::pow (2.0, noteToSemitones (note.midiNote) / 12.0);

    juce::AudioBuffer<float> pitched;
    if (force)
    {
        const auto track = analysePitch (base, sr);
        if (track.medianF0 > 0.0f)
        {
            const double targetHz = 440.0 * std::pow (2.0, (note.midiNote - 69) / 12.0);
            flattenPitch (base, track, targetHz, sr, pitched);
            audio::matchSpectralEnvelope (pitched, base, sr);
        }
        else
        {
            pitched.makeCopyOf (base);
        }
    }
    else if (std::abs (pitchRatio - 1.0) > 1.0e-6)
    {
        const int pitchedLength = juce::jmax (1, (int) std::llround ((double) base.getNumSamples() / pitchRatio));
        audio::resample (base, pitchRatio, pitched, pitchedLength);
    }
    else
    {
        pitched.makeCopyOf (base);
    }

    // A very short note should play the start of the phrase, not squeeze all of
    // it into a burst - compressing more than ~1.4x turns into a machine-gun.
    juce::AudioBuffer<float> clipped;
    const juce::AudioBuffer<float>* source = &pitched;

    if (fitTarget > 0 && source->getNumSamples() > fitTarget)
    {
        const double needed = (double) fitTarget / (double) source->getNumSamples();

        if (needed < 0.7)
        {
            clipped.makeCopyOf (*source);
            clipped.setSize (1, juce::jmax (64, fitTarget), true, true, true);

            // Fade the cut so the chop does not click.
            const int fade = juce::jmin (clipped.getNumSamples() / 2, (int) (0.006 * sr));
            auto* d = clipped.getWritePointer (0);
            for (int i = 0; i < fade; ++i)
                d[clipped.getNumSamples() - 1 - i] *= (float) i / (float) fade;

            source = &clipped;
        }
    }

    juce::AudioBuffer<float> finalMono;
    if (m == SpeechMode::fit)
    {
        audio::timeStretch (*source, juce::jmax (16, fitTarget), finalMono);
    }
    else
    {
        finalMono.makeCopyOf (*source);
    }

    auto clip = std::make_shared<Clip>();

    // Voices differ wildly in level (Cellos vs Bad News); give every phrase the
    // same peak so the mix and the note velocity behave predictably.
    if (const float peak = finalMono.getMagnitude (0, 0, finalMono.getNumSamples()); peak > 1.0e-4f)
        finalMono.applyGain (juce::jmin (4.0f, 0.55f / peak));

    audio::monoToStereo (finalMono, clip->buffer);

    if (clip->buffer.getNumSamples() < 8)
    {
        error = "Voice produced silence";
        return {};
    }
    audio::applyEdgeFades (clip->buffer, sr, 0.002);
    clip->sampleRate = sr;

    // Keep a hard ceiling so a stray long phrase cannot eat the session.
    const int maxSamples = (int) (30.0 * sr);
    if (clip->buffer.getNumSamples() > maxSamples)
        clip->buffer.setSize (2, maxSamples, true, true, true);

    error.clear();
    return clip;
}

void RenderManager::run()
{
    while (! threadShouldExit())
    {
        wakeUp.wait (80);
        if (threadShouldExit())
            break;

        PartPtr currentPart;
        std::vector<PhraseNote> todo;

        {
            const juce::ScopedLock sl (lock);
            currentPart = part;
            if (currentPart == nullptr)
                continue;

            for (auto& n : currentPart->notes)
            {
                if (n.text.trim().isEmpty())
                    continue;
                if (clips.find (makeKey (n)) == clips.end())
                    todo.push_back (n);
            }
            pending.store ((int) todo.size());
        }

        if (todo.empty())
        {
            pending.store (0);
            continue;
        }

        busy.store (true);

        for (auto& note : todo)
        {
            if (threadShouldExit())
                break;

            juce::String key;
            {
                const juce::ScopedLock sl (lock);
                key = makeKey (note);
                if (clips.find (key) != clips.end())
                {
                    pending.fetch_sub (1);
                    continue;
                }
            }

            juce::String error;
            auto clip = build (note, error);

            {
                const juce::ScopedLock sl (lock);
                if (clip != nullptr)
                    clips[key] = clip;
                else if (error.isNotEmpty())
                    lastError = error;
            }

            pending.fetch_sub (1);
            publish();
        }

        busy.store (false);
        publish();
    }
}

void RenderManager::publish()
{
    PartPtr currentPart;
    {
        const juce::ScopedLock sl (lock);
        currentPart = part;
    }

    if (currentPart == nullptr)
        return;

    auto* next = new PlaybackPlan();
    next->notes.reserve (currentPart->notes.size());

    {
        const juce::ScopedLock sl (lock);
        for (auto& n : currentPart->notes)
        {
            PlanNote pn;
            pn.id = n.id;
            pn.startBeat = n.startBeat;
            pn.lengthBeats = n.lengthBeats;
            pn.midiNote = n.midiNote;
            pn.velocity = n.velocity;
            pn.hasText = n.text.trim().isNotEmpty();

            if (n.text.trim().isNotEmpty())
            {
                auto it = clips.find (makeKey (n));
                if (it != clips.end())
                    pn.clip = it->second;
            }

            next->notes.push_back (std::move (pn));
        }
    }

    auto* old = plan.exchange (next, std::memory_order_acq_rel);

    if (old != nullptr)
    {
        const juce::ScopedLock sl (retiredLock);
        retired.push_back ({ old, blocks.load (std::memory_order_acquire),
                             juce::Time::getMillisecondCounter() });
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

    std::vector<juce::String> keep;
    keep.reserve (part->notes.size());
    for (auto& n : part->notes)
        if (n.text.trim().isNotEmpty())
            keep.push_back (makeKey (n));

    for (auto it = clips.begin(); it != clips.end();)
    {
        if (std::find (keep.begin(), keep.end(), it->first) == keep.end())
            it = clips.erase (it);
        else
            ++it;
    }
}

std::shared_ptr<const Clip> RenderManager::renderNow (const PhraseNote& note)
{
    juce::String key, error;
    {
        const juce::ScopedLock sl (lock);
        key = makeKey (note);
        auto it = clips.find (key);
        if (it != clips.end())
            return it->second;
    }

    auto clip = build (note, error);

    {
        const juce::ScopedLock sl (lock);
        if (clip != nullptr)
            clips[key] = clip;
        else if (error.isNotEmpty())
            lastError = error;
    }

    publish();
    return clip;
}

void RenderManager::ensureAllRendered()
{
    PartPtr currentPart;
    {
        const juce::ScopedLock sl (lock);
        currentPart = part;
    }

    if (currentPart == nullptr)
        return;

    for (auto& n : currentPart->notes)
        if (n.text.trim().isNotEmpty())
            renderNow (n);
}

} // namespace dmt
