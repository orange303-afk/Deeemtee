#include "PluginProcessor.h"
#include "PluginEditor.h"

namespace dmt
{

namespace
{
    juce::AudioProcessorValueTreeState::ParameterLayout createLayout()
    {
        std::vector<std::unique_ptr<juce::RangedAudioParameter>> params;

        params.push_back (std::make_unique<juce::AudioParameterChoice> (
            juce::ParameterID { "mode", 1 }, "Mode",
            juce::StringArray { "Speech", "Fit" }, 1));

        params.push_back (std::make_unique<juce::AudioParameterChoice> (
            juce::ParameterID { "tune", 1 }, "Tune",
            juce::StringArray { "Natural", "Note" }, 1));

        params.push_back (std::make_unique<juce::AudioParameterFloat> (
            juce::ParameterID { "rate", 1 }, "Rate",
            juce::NormalisableRange<float> (-50.0f, 50.0f, 1.0f), 0.0f));

        params.push_back (std::make_unique<juce::AudioParameterFloat> (
            juce::ParameterID { "gain", 1 }, "Gain",
            juce::NormalisableRange<float> (-24.0f, 12.0f, 0.1f), 0.0f));

        return { params.begin(), params.end() };
    }

    struct DemoNote { double start, length; int note; const char* text; };

    const DemoNote demoPart[] =
    {
        // Bar 1: one long word, a breath, then a stretched phrase
        { 0.00, 1.00, 48, "divine" },
        { 2.00, 2.00, 55, "moments of truth" },

        // Bar 2: medium notes with a gap
        { 4.00, 1.50, 60, "nothing is" },
        { 6.00, 1.00, 58, "something" },
        { 7.00, 1.00, 55, "worth" },

        // Bar 3: two short syllables, then a long stretched phrase
        { 8.00, 0.50, 63, "di" },
        { 8.50, 0.50, 63, "vi-" },
        { 9.00, 3.00, 60, "ne moments of truth" },

        // Bar 4: sparse, stretched
        { 12.0, 2.00, 48, "dmt is the key" },

        // Bar 5: rhythm with space between hits, long tail
        { 16.0, 0.50, 55, "di" },
        { 17.0, 0.50, 58, "vi" },
        { 18.0, 2.00, 55, "moments of truth" },
    };
}

namespace
{
    std::unique_ptr<SpeechEngine> createBestEngine()
    {
        auto sapi = std::make_unique<SapiEngine>();
        if (sapi->isAvailable())
        {
            const auto voices = sapi->listVoices();
            if (! voices.empty())
            {
                // Prefer the MacinTalk "singing" voices - Bad News, Good News and
                // Cellos are the ones used for the Shpongle-style parts.
                int best = -1;
                const juce::StringArray preferred { "BadNews", "GoodNews", "Cellos",
                                                    "PipeOrgan", "Bells", "Bubbles",
                                                    "Trinoids", "Zarvox" };

                for (const auto& want : preferred)
                {
                    for (int i = 0; i < (int) voices.size() && best < 0; ++i)
                        if (voices[(size_t) i].name.equalsIgnoreCase (want))
                            best = i;
                }

                if (best < 0)
                    for (int i = 0; i < (int) voices.size(); ++i)
                        if (voices[(size_t) i].id.containsIgnoreCase ("WinTalker"))
                            best = i;

                if (best < 0)
                    for (int i = 0; i < (int) voices.size(); ++i)
                        if (voices[(size_t) i].language == "409")
                            best = i;

                sapi->setVoice (voices[(size_t) juce::jmax (0, best)].id);
                return sapi;
            }
        }

        return std::make_unique<ToneEngine>();
    }
}

namespace
{
    /** Gentle soft knee above 0.9 so overlapping phrases cannot hard-clip. */
    inline float softClip (float x) noexcept
    {
        constexpr float threshold = 0.9f;
        constexpr float range = 1.0f - threshold;

        if (x > threshold)
            return threshold + range * std::tanh ((x - threshold) / range);
        if (x < -threshold)
            return -threshold - range * std::tanh ((-x - threshold) / range);
        return x;
    }
}

DeeemteeProcessor::DeeemteeProcessor()
    : juce::AudioProcessor (BusesProperties().withOutput ("Output", juce::AudioChannelSet::stereo(), true)),
      apvts (*this, nullptr, "Deeemtee", createLayout()),
      renderer (createBestEngine())
{
    voiceId = renderer.getEngine().getVoice();
    if (voiceId.isEmpty())
        voiceId = "tone";
    renderer.setVoice (voiceId);
    renderer.setPart (part.getSnapshot());

    part.onChanged = [this]
    {
        renderer.setPart (part.getSnapshot());
    };

    apvts.addParameterListener ("mode", this);
    apvts.addParameterListener ("tune", this);
    apvts.addParameterListener ("rate", this);
    apvts.addParameterListener ("gain", this);

    gainParam = dynamic_cast<juce::AudioParameterFloat*> (apvts.getParameter ("gain"));

    renderer.setMode ((SpeechMode) juce::roundToInt (apvts.getRawParameterValue ("mode")->load()));
    renderer.setForcePitch (apvts.getRawParameterValue ("tune")->load() > 0.5f);
    renderer.setRatePercent (juce::roundToInt (apvts.getRawParameterValue ("rate")->load()));

    startTimer (200);
}

DeeemteeProcessor::~DeeemteeProcessor()
{
    stopTimer();
    apvts.removeParameterListener ("mode", this);
    apvts.removeParameterListener ("tune", this);
    apvts.removeParameterListener ("rate", this);
    apvts.removeParameterListener ("gain", this);
    part.onChanged = nullptr;
}

juce::String DeeemteeProcessor::getEngineName() const
{
    return renderer.getEngine().getDisplayName();
}

std::vector<VoiceInfo> DeeemteeProcessor::getVoices()
{
    return renderer.getEngine().listVoices();
}

juce::String DeeemteeProcessor::getVoiceId() const
{
    return voiceId;
}

void DeeemteeProcessor::setVoiceId (const juce::String& id)
{
    if (id == voiceId)
        return;

    voiceId = id;
    renderer.getEngine().setVoice (id);
    renderer.setVoice (id);
    renderer.setPart (part.getSnapshot());
}

void DeeemteeProcessor::setInternalTempo (double bpm)
{
    internalTempo.store (juce::jlimit (20.0, 999.0, bpm));
    renderer.setTempo (bpm);
}

void DeeemteeProcessor::loadDemoPart()
{
    std::vector<PhraseNote> notes;
    juce::int64 id = 1;
    for (auto& d : demoPart)
    {
        PhraseNote n;
        n.id = id++;
        n.startBeat = d.start;
        n.lengthBeats = d.length;
        n.midiNote = d.note;
        n.text = d.text;
        notes.push_back (n);
    }
    part.replaceAll (std::move (notes));
}

juce::String DeeemteeProcessor::getStatusText()
{
    const int pending = renderer.getPendingCount();
    const auto error = renderer.getLastError();

    if (error.isNotEmpty() && pending == 0)
        return error;

    if (pending > 0)
        return "Rendering " + juce::String (pending) + " phrase" + (pending == 1 ? "" : "s") + "...";

    return {};
}

void DeeemteeProcessor::parameterChanged (const juce::String& id, float value)
{
    if (id == "mode")
        renderer.setMode ((SpeechMode) juce::roundToInt (value));
    else if (id == "tune")
        renderer.setForcePitch (value > 0.5f);
    else if (id == "rate")
        renderer.setRatePercent (juce::roundToInt (value));
}

void DeeemteeProcessor::timerCallback()
{
    renderer.collectGarbage();

    const double tempo = hostTempo.load();
    if (std::abs (tempo - rendererTempo) > 0.01 && tempo > 20.0)
    {
        rendererTempo = tempo;
        renderer.setTempo (tempo);
    }
}

void DeeemteeProcessor::prepareToPlay (double sampleRate, int samplesPerBlock)
{
    juce::ignoreUnused (samplesPerBlock);

    voices.clear();
    voices.reserve (32);

    renderer.setSampleRate (sampleRate);
    renderer.setPart (part.getSnapshot());

    outputGain.reset (sampleRate, 0.02);
    outputGain.setCurrentAndTargetValue (
        juce::Decibels::decibelsToGain (gainParam != nullptr ? gainParam->get() : 0.0f));

    lastPpq = 0.0;
    lastSpb = 0.0;
    lastBlockSize = 0;
    wasPlaying = false;
}

void DeeemteeProcessor::releaseResources()
{
    voices.clear();
}

void DeeemteeProcessor::clearTransportVoices()
{
    for (auto& v : voices)
        if (v.transportBound)
            v.clip = nullptr;
}

void DeeemteeProcessor::mixVoice (juce::AudioBuffer<float>& out, int startInBlock, Voice& voice)
{
    if (voice.clip == nullptr)
        return;

    const auto& src = voice.clip->buffer;
    const int clipLength = src.getNumSamples();
    const int remaining = clipLength - (int) voice.posInClip;

    if (remaining <= 0)
    {
        voice.clip = nullptr;
        return;
    }

    const int count = juce::jmin (remaining, out.getNumSamples() - startInBlock);
    if (count <= 0)
        return;

    for (int ch = 0; ch < out.getNumChannels(); ++ch)
    {
        const int srcCh = juce::jmin (ch, src.getNumChannels() - 1);
        out.addFrom (ch, startInBlock, src, srcCh, (int) voice.posInClip, count, voice.gain);
    }

    voice.posInClip += count;

    if (voice.posInClip >= clipLength)
        voice.clip = nullptr;
}

void DeeemteeProcessor::startVoice (juce::AudioBuffer<float>& out, const PlanNote& note,
                                    int startInBlock, juce::int64 clipOffset,
                                    float gain, bool transportBound)
{
    if (note.clip == nullptr)
        return;

    Voice voice;
    voice.clip = note.clip.get();
    voice.posInClip = clipOffset;
    voice.noteId = note.id;
    voice.gain = gain;
    voice.transportBound = transportBound;

    mixVoice (out, startInBlock, voice);

    if (voice.clip != nullptr)
    {
        if (voices.size() >= 32)
            voices.erase (voices.begin());
        voices.push_back (voice);
    }
}

void DeeemteeProcessor::processBlock (juce::AudioBuffer<float>& buffer, juce::MidiBuffer& midi)
{
    juce::ScopedNoDenormals noDenormals;

    const int numSamples = buffer.getNumSamples();
    buffer.clear();
    midi.clear();

    const double sr = getSampleRate();
    if (sr <= 0.0 || numSamples == 0)
        return;

    double bpm = 120.0;
    double ppq = 0.0;
    bool playing = false;
    bool havePpq = false;

    if (auto* head = getPlayHead())
    {
        if (const auto pos = head->getPosition())
        {
            bpm = pos->getBpm().orFallback (120.0);
            playing = pos->getIsPlaying();

            if (const auto p = pos->getPpqPosition())
            {
                ppq = *p;
                havePpq = true;
            }
            else if (const auto t = pos->getTimeInSamples())
            {
                ppq = (double) *t / sr * bpm / 60.0;
                havePpq = true;
            }
        }
    }

    bpm = juce::jlimit (20.0, 999.0, bpm);

    const bool hostHasPosition = havePpq;

    if (! hostHasPosition)
        bpm = internalTempo.load();

    if (! havePpq && internalTransport.load())
    {
        playing = true;
        ppq = internalPpq.load();
        havePpq = true;
    }

    if (! havePpq)
        ppq = 0.0;

    const double spb = 60.0 / bpm * sr;
    const double blockBeats = (double) numSamples / spb;

    if (! hostHasPosition && internalTransport.load())
        internalPpq.store (ppq + blockBeats);

    hostPpq.store (ppq);
    hostTempo.store (bpm);
    hostPlaying.store (playing);

    outputGain.setTargetValue (juce::Decibels::decibelsToGain (gainParam != nullptr ? gainParam->get() : 0.0f));

    const auto* plan = renderer.getPlan();

    // Offline export must not depend on the background worker: render everything
    // synchronously on the render thread before the first block is scheduled.
    if (isNonRealtime() && plan != nullptr)
    {
        bool missing = false;
        for (auto& n : plan->notes)
        {
            if (n.hasText && n.clip == nullptr)
            {
                missing = true;
                break;
            }
        }

        if (missing)
        {
            renderer.ensureAllRendered();
            plan = renderer.getPlan();
        }
    }

    struct PendingStart
    {
        const PlanNote* note = nullptr;
        int blockOffset = 0;
        juce::int64 clipOffset = 0;
        float gain = 1.0f;
    };

    PendingStart pendingStarts[32];
    int numStarts = 0;

    // 1. Audition request from the editor.
    const auto auditionId = auditionRequest.exchange (0);
    if (auditionId != 0 && plan != nullptr)
    {
        for (auto& n : plan->notes)
        {
            if (n.id == auditionId && n.clip != nullptr)
            {
                startVoice (buffer, n, 0, 0, juce::jlimit (0.0f, 1.0f, n.velocity), false);
                break;
            }
        }
    }

    // 2. Transport scheduling.
    if (playing && plan != nullptr)
    {
        bool jump = ! wasPlaying;

        if (! jump && lastSpb > 0.0)
        {
            const double expected = lastPpq + (double) lastBlockSize / lastSpb;
            if (std::abs (ppq - expected) > 0.002)
                jump = true;
        }

        if (jump)
            clearTransportVoices();

        for (auto& note : plan->notes)
        {
            if (note.clip == nullptr || numStarts >= 32)
                continue;

            const double clipBeats = (double) note.clip->buffer.getNumSamples() / spb;
            const double startBeat = note.startBeat;
            const double endBeat = startBeat + clipBeats;

            PendingStart s;
            s.note = &note;
            s.gain = juce::jlimit (0.0f, 1.0f, note.velocity);

            if (jump)
            {
                // Locate into the middle of a phrase that should already be sounding.
                if (ppq >= startBeat && ppq < endBeat)
                {
                    s.blockOffset = 0;
                    s.clipOffset = (juce::int64) std::llround ((ppq - startBeat) * spb);
                }
                else
                {
                    continue;
                }
            }
            else
            {
                if (startBeat >= ppq - 1.0e-9 && startBeat < ppq + blockBeats)
                {
                    s.blockOffset = (int) std::llround ((startBeat - ppq) * spb);
                    s.clipOffset = 0;
                }
                else
                {
                    continue;
                }
            }

            if (s.blockOffset < 0) s.blockOffset = 0;
            if (s.blockOffset >= numSamples) continue;
            if (s.clipOffset < 0) s.clipOffset = 0;
            if (s.clipOffset >= note.clip->buffer.getNumSamples()) continue;

            pendingStarts[numStarts++] = s;
        }

        lastPpq = ppq;
        lastSpb = spb;
        lastBlockSize = numSamples;
        wasPlaying = true;
    }
    else if (! playing)
    {
        if (wasPlaying)
            clearTransportVoices();
        wasPlaying = false;
    }

    // 3. Mix everything that is already sounding.
    for (auto& v : voices)
        if (v.clip != nullptr)
            mixVoice (buffer, 0, v);

    // 4. Start the phrases that begin at this block boundary.
    for (int i = 0; i < numStarts; ++i)
        startVoice (buffer, *pendingStarts[i].note, pendingStarts[i].blockOffset,
                    pendingStarts[i].clipOffset, pendingStarts[i].gain, true);

    voices.erase (std::remove_if (voices.begin(), voices.end(),
                                  [] (const Voice& v) { return v.clip == nullptr; }),
                  voices.end());

    outputGain.applyGain (buffer, numSamples);

    for (int ch = 0; ch < buffer.getNumChannels(); ++ch)
    {
        auto* d = buffer.getWritePointer (ch);
        for (int i = 0; i < numSamples; ++i)
            d[i] = softClip (d[i]);
    }
}

void DeeemteeProcessor::getStateInformation (juce::MemoryBlock& destData)
{
    auto state = apvts.copyState();
    state.setProperty ("voice", voiceId, nullptr);
    state.setProperty ("engine", getEngineName(), nullptr);

    juce::ValueTree notes ("NOTES");
    for (auto& n : part.getNotes())
    {
        juce::ValueTree t ("NOTE");
        t.setProperty ("id", n.id, nullptr);
        t.setProperty ("start", n.startBeat, nullptr);
        t.setProperty ("length", n.lengthBeats, nullptr);
        t.setProperty ("note", n.midiNote, nullptr);
        t.setProperty ("vel", n.velocity, nullptr);
        t.setProperty ("text", n.text, nullptr);
        notes.appendChild (t, nullptr);
    }

    if (auto existing = state.getChildWithName ("NOTES"); existing.isValid())
        state.removeChild (existing, nullptr);

    state.appendChild (notes, nullptr);

    if (auto xml = state.createXml())
        copyXmlToBinary (*xml, destData);
}

void DeeemteeProcessor::setStateInformation (const void* data, int sizeInBytes)
{
    auto xml = getXmlFromBinary (data, sizeInBytes);
    if (xml == nullptr)
        return;

    const auto state = juce::ValueTree::fromXml (*xml);
    if (! state.isValid())
        return;

    apvts.replaceState (state);

    std::vector<PhraseNote> notes;
    if (auto notesTree = state.getChildWithName ("NOTES"); notesTree.isValid())
    {
        for (int i = 0; i < notesTree.getNumChildren(); ++i)
        {
            const auto t = notesTree.getChild (i);
            PhraseNote n;
            n.id = (juce::int64) t.getProperty ("id", i + 1);
            n.startBeat = (double) t.getProperty ("start", 0.0);
            n.lengthBeats = (double) t.getProperty ("length", 1.0);
            n.midiNote = (int) t.getProperty ("note", 60);
            n.velocity = (float) (double) t.getProperty ("vel", 0.8);
            n.text = t.getProperty ("text", "").toString();
            notes.push_back (n);
        }
    }

    part.replaceAll (std::move (notes));

    const auto savedVoice = state.getProperty ("voice", "").toString();
    if (savedVoice.isNotEmpty())
    {
        voiceId = savedVoice;
        renderer.getEngine().setVoice (savedVoice);
        renderer.setVoice (savedVoice);
        renderer.setPart (part.getSnapshot());
    }

    const double tempo = hostTempo.load();
    if (tempo > 20.0)
        renderer.setTempo (tempo);
}

juce::AudioProcessorEditor* DeeemteeProcessor::createEditor()
{
    return new DeeemteeEditor (*this);
}

} // namespace dmt

juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new dmt::DeeemteeProcessor();
}
