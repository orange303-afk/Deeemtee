#include "PluginProcessor.h"
#include "AudioTools.h"
#include "BinaryData.h"
#include "PluginEditor.h"

#include <juce_audio_formats/juce_audio_formats.h>
#include <cmath>

namespace dmt
{

namespace
{
    juce::AudioProcessorValueTreeState::ParameterLayout createLayout()
    {
        std::vector<std::unique_ptr<juce::RangedAudioParameter>> params;

        params.push_back (std::make_unique<juce::AudioParameterChoice> (
            juce::ParameterID { "mode", 1 }, "Mode",
            juce::StringArray { "Speech", "Fit", "Chop" }, 1));

        params.push_back (std::make_unique<juce::AudioParameterChoice> (
            juce::ParameterID { "engine", 1 }, "Engine",
            juce::StringArray { "Auto", "Vocal (WORLD)", "Poly (Stretch)", "Sampler" }, 0));

        params.push_back (std::make_unique<juce::AudioParameterChoice> (
            juce::ParameterID { "tune", 1 }, "Tune",
            juce::StringArray { "Natural", "Force note" }, 1));

        params.push_back (std::make_unique<juce::AudioParameterChoice> (
            juce::ParameterID { "playMode", 1 }, "Play Mode",
            juce::StringArray { "Poly", "Mono", "Legato" }, 2));

        params.push_back (std::make_unique<juce::AudioParameterFloat> (
            juce::ParameterID { "rate", 1 }, "Rate",
            juce::NormalisableRange<float> (-50.0f, 50.0f, 1.0f), 0.0f));

        params.push_back (std::make_unique<juce::AudioParameterFloat> (
            juce::ParameterID { "formant", 1 }, "Formant",
            juce::NormalisableRange<float> (-12.0f, 12.0f, 0.25f), 0.0f));

        params.push_back (std::make_unique<juce::AudioParameterFloat> (
            juce::ParameterID { "formantLink", 1 }, "Formant Link",
            juce::NormalisableRange<float> (0.0f, 100.0f, 1.0f), 0.0f));

        params.push_back (std::make_unique<juce::AudioParameterFloat> (
            juce::ParameterID { "vibrato", 1 }, "Vibrato",
            juce::NormalisableRange<float> (0.0f, 60.0f, 1.0f), 10.0f));

        params.push_back (std::make_unique<juce::AudioParameterFloat> (
            juce::ParameterID { "robot", 1 }, "Robotize",
            juce::NormalisableRange<float> (0.0f, 100.0f, 1.0f), 15.0f));

        params.push_back (std::make_unique<juce::AudioParameterFloat> (
            juce::ParameterID { "width", 1 }, "Stereo Width",
            juce::NormalisableRange<float> (0.0f, 100.0f, 1.0f), 15.0f));

        params.push_back (std::make_unique<juce::AudioParameterFloat> (
            juce::ParameterID { "gain", 1 }, "Gain",
            juce::NormalisableRange<float> (-24.0f, 12.0f, 0.1f), 0.0f));

        return { params.begin(), params.end() };
    }

    struct DemoNote { double start, length; int note; const char* text; };

    const DemoNote demoPart[] =
    {
        // Bar 1: single sustained word, then stretched phrase
        { 0.00, 1.50, 50, "divine" },
        { 2.00, 2.00, 55, "moments of truth" },

        // Bar 2: melodic phrase with clear pitch movement
        { 4.00, 1.50, 60, "nothing is" },
        { 5.50, 1.00, 58, "something" },
        { 6.50, 1.50, 55, "worth" },

        // Bar 3: hyphen-linked syllables ("di-vi-ne" spoken as one natural word!)
        { 8.00, 0.50, 62, "di-" },
        { 8.50, 0.50, 63, "vi-" },
        { 9.00, 1.00, 60, "ne" },
        { 10.0, 2.00, 57, "moments of truth" },

        // Bar 4: deep baritone line
        { 12.0, 2.50, 48, "dmt is the key" },

        // Bar 5: rhythmic Shpongle-style call & response
        { 16.0, 0.50, 55, "dee" },
        { 16.5, 0.50, 58, "em" },
        { 17.0, 0.50, 62, "tee" },
        { 18.0, 2.00, 55, "moments of truth" },
    };

    juce::String normalizeVoiceKey (const juce::String& idOrName)
    {
        auto s = idOrName.fromLastOccurrenceOf ("\\", false, false).trim();
        if (s.startsWithIgnoreCase ("WinTalker"))
            s = s.substring (9);
        s = s.removeCharacters (" _-").toLowerCase();
        if (s == "pipeorgan")
            s = "organ";
        return s;
    }

    std::unique_ptr<SpeechEngine> selectDefaultVoiceAndReturn (std::unique_ptr<SpeechEngine> eng)
    {
        const auto voices = eng->listVoices();
        if (voices.empty())
            return {};

        int best = -1;
        const juce::StringArray preferred { "Bad News", "BadNews", "Good News", "GoodNews",
                                            "Cellos", "Organ", "PipeOrgan", "Pipe Organ",
                                            "Bells", "Bubbles", "Trinoids", "Zarvox" };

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
                if (voices[(size_t) i].language == "409" || voices[(size_t) i].language.startsWithIgnoreCase ("en"))
                    best = i;

        eng->setVoice (voices[(size_t) juce::jmax (0, best)].id);
        return eng;
    }

    std::unique_ptr<SpeechEngine> createBestEngine()
    {
       #if JUCE_MAC
        if (MacSpeechEngine::isAvailable())
            if (auto eng = selectDefaultVoiceAndReturn (std::make_unique<MacSpeechEngine>()))
                return eng;
       #endif

       #if JUCE_WINDOWS
        if (SapiEngine::isAvailable())
            if (auto eng = selectDefaultVoiceAndReturn (std::make_unique<SapiEngine>()))
                return eng;
       #endif

        return std::make_unique<ToneEngine>();
    }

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
    cachedVoices = renderer.getEngine().listVoices();
    voiceId = renderer.getEngine().getVoice();
    if (voiceId.isEmpty())
        voiceId = "tone";
    renderer.setVoice (voiceId);
    renderer.setPart (part.getSnapshot());

    part.onChanged = [this]
    {
        renderer.setPart (part.getSnapshot());
    };

    const char* renderParamIds[] = {
        "mode", "engine", "tune", "playMode", "rate",
        "formant", "formantLink", "vibrato", "robot"
    };
    for (auto* pid : renderParamIds)
        apvts.addParameterListener (pid, this);

    gainParam = apvts.getRawParameterValue ("gain");
    playModeParam = apvts.getRawParameterValue ("playMode");
    widthParam = apvts.getRawParameterValue ("width");
    modeParam = apvts.getRawParameterValue ("mode");
    engineParam = apvts.getRawParameterValue ("engine");
    formantLinkParam = apvts.getRawParameterValue ("formantLink");

    syncAllRenderSettings();
    loadDefaultPreset();
    startTimer (50);
}

DeeemteeProcessor::~DeeemteeProcessor()
{
    stopTimer();
    const char* renderParamIds[] = {
        "mode", "engine", "tune", "playMode", "rate",
        "formant", "formantLink", "vibrato", "robot"
    };
    for (auto* pid : renderParamIds)
        apvts.removeParameterListener (pid, this);
    part.onChanged = nullptr;
}

void DeeemteeProcessor::syncAllRenderSettings()
{
    renderer.setMode ((SpeechMode) juce::roundToInt (apvts.getRawParameterValue ("mode")->load()));
    renderer.setEngineMode ((SynthEngineMode) juce::roundToInt (apvts.getRawParameterValue ("engine")->load()));
    renderer.setForcePitch (apvts.getRawParameterValue ("tune")->load() > 0.5f);
    renderer.setLegatoGlide (juce::roundToInt (apvts.getRawParameterValue ("playMode")->load()) == (int) VoicePlayMode::legato);
    renderer.setRatePercent (juce::roundToInt (apvts.getRawParameterValue ("rate")->load()));
    renderer.setFormantShift (apvts.getRawParameterValue ("formant")->load());
    renderer.setFormantLink (apvts.getRawParameterValue ("formantLink")->load() * 0.01f);
    renderer.setVibratoDepth (apvts.getRawParameterValue ("vibrato")->load());
    renderer.setRobotize (apvts.getRawParameterValue ("robot")->load() * 0.01f);
}

juce::String DeeemteeProcessor::getEngineName() const
{
    return renderer.getEngine().getDisplayName();
}

std::vector<VoiceInfo> DeeemteeProcessor::getVoices()
{
    if (cachedVoices.empty())
        cachedVoices = renderer.getEngine().listVoices();
    return cachedVoices;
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
    const double clamped = juce::jlimit (20.0, 999.0, bpm);
    internalTempo.store (clamped);
    rendererTempo = clamped;
    renderer.setTempo (clamped);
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
        n.velocity = 0.85f;
        n.text = d.text;
        notes.push_back (n);
    }
    part.replaceAll (std::move (notes));
}

bool DeeemteeProcessor::loadDefaultPreset()
{
    const juce::String xmlText = juce::String::fromUTF8 (
        dmt_assets::default_schpongled_dmtpreset,
        dmt_assets::default_schpongled_dmtpresetSize);
    auto xml = juce::XmlDocument::parse (xmlText);
    if (xml == nullptr)
        return false;
    return applyStateTree (juce::ValueTree::fromXml (*xml));
}

juce::File DeeemteeProcessor::getPresetsDirectory()
{
    auto dir = juce::File::getSpecialLocation (juce::File::userDocumentsDirectory)
                   .getChildFile ("Deeemtee")
                   .getChildFile ("Presets");
    dir.createDirectory();
    return dir;
}

std::vector<juce::File> DeeemteeProcessor::listPresetFiles()
{
    std::vector<juce::File> result;
    const auto dir = getPresetsDirectory();
    if (! dir.isDirectory())
        return result;

    auto found = dir.findChildFiles (juce::File::findFiles, false, "*.dmtpreset");
    found.sort();
    for (const auto& f : found)
        result.push_back (f);
    return result;
}

bool DeeemteeProcessor::savePresetToFile (const juce::File& file, juce::String& errorOut)
{
    auto target = file.hasFileExtension (".dmtpreset") ? file : file.withFileExtension (".dmtpreset");
    target.getParentDirectory().createDirectory();

    auto state = createStateTree();
    state.setProperty ("presetName", target.getFileNameWithoutExtension(), nullptr);

    auto xml = state.createXml();
    if (xml == nullptr || ! xml->writeTo (target))
    {
        errorOut = "Could not write preset file";
        return false;
    }

    currentPresetName = target.getFileNameWithoutExtension();
    importStatusNotice = "Saved preset: " + currentPresetName;
    importNoticeTicks = 60;
    return true;
}

bool DeeemteeProcessor::loadPresetFromFile (const juce::File& file, juce::String& errorOut)
{
    if (! file.existsAsFile())
    {
        errorOut = "Preset file not found";
        return false;
    }

    auto xml = juce::XmlDocument::parse (file);
    if (xml == nullptr)
    {
        errorOut = "Invalid preset XML";
        return false;
    }

    const auto state = juce::ValueTree::fromXml (*xml);
    if (! applyStateTree (state))
    {
        errorOut = "Invalid preset state";
        return false;
    }

    currentPresetName = file.getFileNameWithoutExtension();
    importStatusNotice = "Loaded preset: " + currentPresetName;
    importNoticeTicks = 60;

    if (onPartImported != nullptr)
        onPartImported();
    return true;
}

bool DeeemteeProcessor::isMidiFile (const juce::File& file)
{
    if (! file.existsAsFile())
        return false;

    if (file.hasFileExtension (".mid;.midi;.smf"))
        return true;

    // Some DAWs drag temporary files with generic extensions; check SMF magic header "MThd".
    juce::FileInputStream in (file);
    if (! in.openedOk())
        return false;
    char header[4] {};
    if (in.read (header, 4) != 4)
        return false;
    return header[0] == 'M' && header[1] == 'T' && header[2] == 'h' && header[3] == 'd';
}

bool DeeemteeProcessor::importMidiFile (const juce::File& midiFile, juce::String& errorOut)
{
    juce::FileInputStream in (midiFile);
    if (! in.openedOk())
    {
        errorOut = "Could not open MIDI file";
        return false;
    }

    juce::MidiFile mf;
    if (! mf.readFrom (in))
    {
        errorOut = "Invalid MIDI file";
        return false;
    }

    const short timeFormat = mf.getTimeFormat();
    if (timeFormat <= 0)
    {
        errorOut = "SMPTE-timed MIDI files are not supported";
        return false;
    }

    const double ticksPerBeat = (double) timeFormat;
    std::vector<PhraseNote> imported;
    juce::int64 nextId = 1;

    // Pick the first track that contains actual note-on events.
    for (int t = 0; t < mf.getNumTracks(); ++t)
    {
        const auto* seq = mf.getTrack (t);
        if (seq == nullptr)
            continue;

        juce::MidiMessageSequence copy (*seq);
        copy.updateMatchedPairs();

        for (int i = 0; i < copy.getNumEvents(); ++i)
        {
            const auto* ev = copy.getEventPointer (i);
            if (ev == nullptr || ! ev->message.isNoteOn())
                continue;

            const double startBeat = ev->message.getTimeStamp() / ticksPerBeat;
            double lengthBeats = 1.0;
            if (ev->noteOffObject != nullptr)
                lengthBeats = juce::jmax (0.125, (ev->noteOffObject->message.getTimeStamp() - ev->message.getTimeStamp()) / ticksPerBeat);

            PhraseNote n;
            n.id = nextId++;
            n.startBeat = juce::jmax (0.0, startBeat);
            n.lengthBeats = lengthBeats;
            n.midiNote = juce::jlimit (24, 108, ev->message.getNoteNumber());
            n.velocity = juce::jlimit (0.15f, 1.0f, ev->message.getFloatVelocity());
            n.text = "la";
            imported.push_back (n);
        }

        if (! imported.empty())
            break;
    }

    if (imported.empty())
    {
        errorOut = "No MIDI notes found in file";
        return false;
    }

    const int count = (int) imported.size();
    part.replaceAll (std::move (imported));
    importStatusNotice = "Imported " + juce::String (count) + " MIDI note" + (count == 1 ? "" : "s")
                       + " from " + midiFile.getFileName();
    importNoticeTicks = 80; // ~4 seconds

    if (onPartImported != nullptr)
        onPartImported();
    return true;
}

void DeeemteeProcessor::pushCapturedMidiNote (double startBeat, double lengthBeats,
                                              int midiNote, float vel) noexcept
{
    int start1 = 0, size1 = 0, start2 = 0, size2 = 0;
    capturedMidiFifo.prepareToWrite (1, start1, size1, start2, size2);
    if (size1 > 0)
    {
        capturedMidiRing[(size_t) start1] = {
            juce::jmax (0.0, startBeat),
            juce::jmax (0.125, lengthBeats),
            juce::jlimit (24, 108, midiNote),
            juce::jlimit (0.15f, 1.0f, vel)
        };
        capturedMidiFifo.finishedWrite (1);
    }
}

void DeeemteeProcessor::flushHeldMidiNotes (double endBeat) noexcept
{
    for (int n = 0; n < 128; ++n)
    {
        if (heldMidiNotes[(size_t) n].active)
        {
            const double len = juce::jmax (0.125, endBeat - heldMidiNotes[(size_t) n].startBeat);
            pushCapturedMidiNote (heldMidiNotes[(size_t) n].startBeat, len, n, heldMidiNotes[(size_t) n].velocity);
            heldMidiNotes[(size_t) n].active = false;
        }
    }
}

juce::String DeeemteeProcessor::getStatusText()
{
    const int pending = renderer.getPendingCount();
    const auto error = renderer.getLastError();

    if (midiCaptureEnabled.load (std::memory_order_acquire))
        return "REC MIDI ARMED: Play your DAW MIDI track to capture notes directly onto the Piano Roll...";

    if (importNoticeTicks > 0 && importStatusNotice.isNotEmpty())
        return importStatusNotice;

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
    else if (id == "engine")
        renderer.setEngineMode ((SynthEngineMode) juce::roundToInt (value));
    else if (id == "tune")
        renderer.setForcePitch (value > 0.5f);
    else if (id == "playMode")
        renderer.setLegatoGlide (juce::roundToInt (value) == (int) VoicePlayMode::legato);
    else if (id == "rate")
        renderer.setRatePercent (juce::roundToInt (value));
    else if (id == "formant")
        renderer.setFormantShift (value);
    else if (id == "formantLink")
        renderer.setFormantLink (value * 0.01f);
    else if (id == "vibrato")
        renderer.setVibratoDepth (value);
    else if (id == "robot")
        renderer.setRobotize (value * 0.01f);
}

void DeeemteeProcessor::timerCallback()
{
    renderer.collectGarbage();

    if (importNoticeTicks > 0)
        --importNoticeTicks;

    // Drain any MIDI notes captured from the DAW track onto the Piano Roll.
    const int ready = capturedMidiFifo.getNumReady();
    if (ready > 0)
    {
        int start1 = 0, size1 = 0, start2 = 0, size2 = 0;
        capturedMidiFifo.prepareToRead (ready, start1, size1, start2, size2);

        part.beginTransaction();
        for (int i = 0; i < size1; ++i)
        {
            const auto& cn = capturedMidiRing[(size_t) (start1 + i)];
            part.addNote (cn.startBeat, cn.lengthBeats, cn.midiNote, "la", cn.velocity);
        }
        for (int i = 0; i < size2; ++i)
        {
            const auto& cn = capturedMidiRing[(size_t) (start2 + i)];
            part.addNote (cn.startBeat, cn.lengthBeats, cn.midiNote, "la", cn.velocity);
        }
        part.endTransaction();
        capturedMidiFifo.finishedRead (size1 + size2);

        if (onPartImported != nullptr)
            onPartImported();
    }

    const double tempo = hostTempo.load();
    if (std::abs (tempo - rendererTempo) > 0.01 && tempo > 20.0)
    {
        rendererTempo = tempo;
        renderer.setTempo (tempo);
    }
}

void DeeemteeProcessor::setMidiScriptMode (bool enabled)
{
    const bool prev = midiScriptMode.exchange (enabled, std::memory_order_acq_rel);
    if (prev == enabled)
        return;

    if (enabled)
        midiCaptureEnabled.store (false, std::memory_order_release);

    renderer.setMidiScriptMode (enabled);
    if (enabled)
        syncMidiScriptToRenderer();
}

juce::String DeeemteeProcessor::getMidiScriptText() const
{
    const juce::ScopedLock sl (midiScriptLock);
    return midiScriptText;
}

void DeeemteeProcessor::setMidiScriptText (const juce::String& text)
{
    {
        const juce::ScopedLock sl (midiScriptLock);
        if (midiScriptText == text)
            return;
        midiScriptText = text;
    }
    syncMidiScriptToRenderer();
}

void DeeemteeProcessor::syncMidiScriptToRenderer()
{
    juce::String textCopy;
    {
        const juce::ScopedLock sl (midiScriptLock);
        textCopy = midiScriptText;
    }

    std::vector<MidiScriptLine> lines;
    auto rawLines = juce::StringArray::fromLines (textCopy);
    for (int i = 0; i < rawLines.size(); ++i)
    {
        const auto trimmed = rawLines[i].trim();
        if (trimmed.isNotEmpty())
            lines.push_back ({ i, trimmed });
    }

    if (lines.empty())
    {
        midiScriptNextEditorLine.store (0, std::memory_order_release);
        midiScriptActiveEditorLine.store (-1, std::memory_order_release);
    }

    renderer.setMidiScriptLines (std::move (lines));
}

void DeeemteeProcessor::setMidiScriptCursorToEditorLine (int editorLineIndex)
{
    juce::String textCopy;
    {
        const juce::ScopedLock sl (midiScriptLock);
        textCopy = midiScriptText;
    }

    auto rawLines = juce::StringArray::fromLines (textCopy);
    int playableIdx = 0;
    int targetPlayable = 0;
    int targetEditorLine = 0;
    bool found = false;

    for (int i = 0; i < rawLines.size(); ++i)
    {
        if (rawLines[i].trim().isEmpty())
            continue;

        if (! found && i >= editorLineIndex)
        {
            targetPlayable = playableIdx;
            targetEditorLine = i;
            found = true;
            break;
        }
        ++playableIdx;
    }

    if (! found)
    {
        targetPlayable = 0;
        for (int i = 0; i < rawLines.size(); ++i)
        {
            if (rawLines[i].trim().isNotEmpty())
            {
                targetEditorLine = i;
                break;
            }
        }
    }

    midiScriptJumpIndex.store (targetPlayable, std::memory_order_release);
    midiScriptNextEditorLine.store (targetEditorLine, std::memory_order_release);
}

void DeeemteeProcessor::resetMidiScriptCursor() noexcept
{
    midiScriptJumpIndex.store (0, std::memory_order_release);
}

void DeeemteeProcessor::prepareToPlay (double sampleRate, int samplesPerBlock)
{
    for (auto& v : voices)
        v = Voice {};

    const int scratchInCap = juce::jmax (8192, samplesPerBlock + 8192);
    const int scratchOutCap = juce::jmax (4096, samplesPerBlock + 512);
    for (auto& mv : midiVoices)
    {
        mv.active = false;
        mv.noteHeld = false;
        mv.releasing = false;
        mv.clip = nullptr;
        mv.planGen = 0;
        mv.blockStartOffset = 0;
        mv.stretch.presetCheaper (1, (float) juce::jmax (8000.0, sampleRate), false);
        mv.scratchIn.assign ((size_t) scratchInCap, 0.0f);
        mv.scratchOut.assign ((size_t) scratchOutCap, 0.0f);
    }

    fxRack.prepare (sampleRate, samplesPerBlock);
    renderer.setSampleRate (sampleRate);
    renderer.setPart (part.getSnapshot());
    syncMidiScriptToRenderer();

    outputGain.reset (sampleRate, 0.02);
    outputGain.setCurrentAndTargetValue (
        juce::Decibels::decibelsToGain (gainParam != nullptr ? gainParam->load() : 0.0f));

    lastPpq = 0.0;
    lastSpb = 0.0;
    lastBlockSize = 0;
    wasPlaying = false;
    pendingAuditionNoteId = 0;
    pendingAuditionTimeoutBlocks = 0;
    totalAudioSamples = 0;
    lastChordTriggerSample = -1000000;
}

void DeeemteeProcessor::releaseResources()
{
    for (auto& v : voices)
        v = Voice {};
    for (auto& mv : midiVoices)
    {
        mv.active = false;
        mv.noteHeld = false;
        mv.releasing = false;
        mv.clip = nullptr;
        mv.planGen = 0;
    }
    fxRack.reset();
}

void DeeemteeProcessor::clearTransportVoices()
{
    for (auto& v : voices)
    {
        if (v.active && v.transportBound)
            v = Voice {};
    }
}

void DeeemteeProcessor::fadeOutTransportVoices (int fadeSamples)
{
    fadeSamples = juce::jmax (16, fadeSamples);
    for (auto& v : voices)
    {
        if (v.active && v.transportBound && v.fadeOutTotal == 0)
        {
            v.fadeOutTotal = fadeSamples;
            v.fadeOutRemaining = fadeSamples;
        }
    }
}

void DeeemteeProcessor::mixVoice (juce::AudioBuffer<float>& out, int startInBlock, Voice& voice)
{
    if (! voice.active || voice.clip == nullptr)
        return;

    const auto& src = voice.clip->buffer;
    const int clipLength = src.getNumSamples();
    const int remaining = clipLength - (int) voice.posInClip;

    if (remaining <= 0)
    {
        voice = Voice {};
        return;
    }

    int count = juce::jmin (remaining, out.getNumSamples() - startInBlock);
    if (voice.fadeOutTotal > 0)
        count = juce::jmin (count, voice.fadeOutRemaining);

    if (count <= 0)
    {
        if (voice.fadeOutTotal > 0 && voice.fadeOutRemaining <= 0)
            voice = Voice {};
        return;
    }

    if (voice.fadeOutTotal == 0)
    {
        for (int ch = 0; ch < out.getNumChannels(); ++ch)
        {
            const int srcCh = juce::jmin (ch, src.getNumChannels() - 1);
            out.addFrom (ch, startInBlock, src, srcCh, (int) voice.posInClip, count, voice.gain);
        }
    }
    else
    {
        const float invTotal = 1.0f / (float) voice.fadeOutTotal;
        for (int ch = 0; ch < out.getNumChannels(); ++ch)
        {
            const int srcCh = juce::jmin (ch, src.getNumChannels() - 1);
            const auto* s = src.getReadPointer (srcCh, (int) voice.posInClip);
            auto* d = out.getWritePointer (ch, startInBlock);
            for (int i = 0; i < count; ++i)
            {
                const float env = (float) (voice.fadeOutRemaining - i) * invTotal;
                d[i] += s[i] * voice.gain * env;
            }
        }
        voice.fadeOutRemaining -= count;
    }

    voice.posInClip += count;

    if (voice.posInClip >= clipLength || (voice.fadeOutTotal > 0 && voice.fadeOutRemaining <= 0))
        voice = Voice {};
}

void DeeemteeProcessor::startVoice (juce::AudioBuffer<float>& out, const PlanNote& note,
                                    juce::uint64 planGen, int startInBlock, juce::int64 clipOffset,
                                    float gain, bool transportBound)
{
    if (note.clip == nullptr)
        return;

    const auto playMode = (VoicePlayMode) juce::roundToInt (playModeParam != nullptr ? playModeParam->load() : 2.0f);
    if (transportBound && (playMode == VoicePlayMode::mono || playMode == VoicePlayMode::legato))
        fadeOutTransportVoices (juce::jmax (32, (int) (0.008 * getSampleRate())));

    Voice voice;
    voice.active = true;
    voice.clip = note.clip.get();
    voice.planGen = planGen;
    voice.posInClip = clipOffset;
    voice.noteId = note.id;
    voice.gain = gain;
    voice.transportBound = transportBound;

    mixVoice (out, startInBlock, voice);

    if (voice.active)
    {
        // Find free slot, or steal oldest active voice.
        int slot = -1;
        for (int i = 0; i < kMaxVoices; ++i)
        {
            if (! voices[(size_t) i].active)
            {
                slot = i;
                break;
            }
        }
        if (slot < 0)
            slot = 0;

        voices[(size_t) slot] = voice;
    }
}

void DeeemteeProcessor::releaseMidiLiveVoice (MidiLiveVoice& v, double sr) noexcept
{
    if (! v.active)
        return;
    v.noteHeld = false;
    if (! v.releasing)
    {
        v.releasing = true;
        const int releaseSamples = juce::jmax (32, (int) (0.020 * sr));
        v.releaseStep = v.env / (float) releaseSamples;
    }
}

void DeeemteeProcessor::releaseAllMidiLiveVoices (double sr) noexcept
{
    for (auto& mv : midiVoices)
        if (mv.active)
            releaseMidiLiveVoice (mv, sr);
}

void DeeemteeProcessor::startMidiLiveVoice (juce::AudioBuffer<float>&, const PlanScriptLine& line,
                                            juce::uint64 planGen, int startInBlock, int midiNote,
                                            float velocity, double sr)
{
    if (line.clip == nullptr || line.clip->buffer.getNumSamples() < 8)
        return;

    // Pick a free voice slot, or steal the oldest releasing/active voice.
    int slot = -1;
    for (int i = 0; i < kMaxMidiVoices; ++i)
    {
        if (! midiVoices[(size_t) i].active)
        {
            slot = i;
            break;
        }
    }
    if (slot < 0)
    {
        juce::uint64 oldestOrder = std::numeric_limits<juce::uint64>::max();
        for (int i = 0; i < kMaxMidiVoices; ++i)
        {
            const auto& mv = midiVoices[(size_t) i];
            const juce::uint64 score = mv.releasing ? mv.startOrder : (mv.startOrder + (1ULL << 50));
            if (score < oldestOrder)
            {
                oldestOrder = score;
                slot = i;
            }
        }
    }
    if (slot < 0)
        slot = 0;

    auto& v = midiVoices[(size_t) slot];
    v.active = true;
    v.noteHeld = true;
    v.releasing = false;
    v.midiNote = midiNote;
    v.editorLineIndex = line.lineIndex;
    v.blockStartOffset = startInBlock;
    v.clip = line.clip.get();
    v.planGen = planGen;
    v.startOrder = ++midiVoiceOrderCounter;
    v.gain = juce::jlimit (0.05f, 1.0f, velocity);
    v.env = 1.0f;
    v.releaseStep = 0.0f;
    v.sustainStart = line.sustainStartSample;
    v.sustainEnd = line.sustainEndSample;
    v.emittedSamples = 0;

    const double transposeSemis = juce::jlimit (-24.0, 24.0, (double) midiNote - line.baseMidiNote);
    const auto eng = (SynthEngineMode) juce::roundToInt (engineParam != nullptr ? engineParam->load() : 0.0f);
    v.useVarispeed = (eng == SynthEngineMode::samplerVarispeed);

    if (v.useVarispeed)
    {
        v.readPos = 0.0;
        v.varispeedRatio = std::pow (2.0, transposeSemis / 12.0);
    }
    else
    {
        const float fLink = formantLinkParam != nullptr ? formantLinkParam->load() * 0.01f : 0.0f;
        const float formantSemis = (float) juce::jlimit (-18.0, 18.0, (double) fLink * transposeSemis);

        v.stretch.setTransposeSemitones ((float) transposeSemis);
        v.stretch.setFormantSemitones (formantSemis, /*compensatePitch=*/ true);

        const int clipLen = v.clip->buffer.getNumSamples();
        const int seekLen = juce::jmin ((int) v.scratchIn.size(), v.stretch.outputSeekLength (1.0f));
        const int copyN = juce::jmin (seekLen, clipLen);
        const auto* src = v.clip->buffer.getReadPointer (0);

        if (copyN > 0)
            std::memcpy (v.scratchIn.data(), src, (size_t) copyN * sizeof (float));
        if (seekLen > copyN)
            std::fill (v.scratchIn.begin() + copyN, v.scratchIn.begin() + seekLen, 0.0f);

        const float* inPtrs[1] = { v.scratchIn.data() };
        v.stretch.outputSeek (inPtrs, seekLen);
        v.stretchReadPos = copyN;
    }

    juce::ignoreUnused (sr);
}

void DeeemteeProcessor::mixMidiLiveVoice (juce::AudioBuffer<float>& out, int startInBlock,
                                          MidiLiveVoice& v, SpeechMode speechMode, double sr)
{
    if (! v.active || v.clip == nullptr)
        return;

    const int totalOut = out.getNumSamples() - startInBlock;
    if (totalOut <= 0)
        return;

    const auto* src = v.clip->buffer.getReadPointer (0);
    const int clipLen = v.clip->buffer.getNumSamples();
    if (clipLen < 4)
    {
        v.active = false;
        return;
    }

    const bool canSustain = (speechMode == SpeechMode::fit) && v.noteHeld && ! v.releasing
        && v.sustainStart >= 0 && v.sustainEnd > v.sustainStart + 256 && v.sustainEnd <= clipLen;
    const int xfadeLen = canSustain ? juce::jmin (256, (v.sustainEnd - v.sustainStart) / 4) : 0;

    if (v.useVarispeed)
    {
        const int numCh = out.getNumChannels();
        for (int i = 0; i < totalOut; ++i)
        {
            if (canSustain && v.readPos >= (double) v.sustainEnd)
                v.readPos = (double) v.sustainStart + std::fmod (v.readPos - (double) v.sustainStart,
                                                                 (double) (v.sustainEnd - v.sustainStart));

            const int idx = (int) v.readPos;
            if (idx >= clipLen - 1)
            {
                v.active = false;
                break;
            }

            const float frac = (float) (v.readPos - (double) idx);
            float sample = src[idx] * (1.0f - frac) + src[idx + 1] * frac;

            // Smooth crossfade near the sustain loop boundary
            if (canSustain && xfadeLen > 0 && idx >= v.sustainEnd - xfadeLen)
            {
                const float t = (float) (v.readPos - (double) (v.sustainEnd - xfadeLen)) / (float) xfadeLen;
                const int wrapIdx = juce::jlimit (0, clipLen - 2, v.sustainStart + (idx - (v.sustainEnd - xfadeLen)));
                const float wrapSample = src[wrapIdx] * (1.0f - frac) + src[wrapIdx + 1] * frac;
                sample = sample * (1.0f - t) + wrapSample * t;
            }

            if (v.releasing)
            {
                v.env -= v.releaseStep;
                if (v.env <= 0.0f)
                {
                    v.env = 0.0f;
                    v.active = false;
                    break;
                }
            }

            const float outSample = sample * v.gain * v.env;
            for (int ch = 0; ch < numCh; ++ch)
                out.addSample (ch, startInBlock + i, outSample);

            v.readPos += v.varispeedRatio;
        }
        return;
    }

    // Signalsmith Stretch real-time pitch shifting (zero-allocation, pre-allocated scratch buffers)
    const int count = juce::jmin (totalOut, juce::jmin ((int) v.scratchIn.size(), (int) v.scratchOut.size()));
    if (count <= 0)
        return;

    for (int i = 0; i < count; ++i)
    {
        if (canSustain && v.stretchReadPos >= v.sustainEnd)
            v.stretchReadPos = v.sustainStart;

        float s = 0.0f;
        if (v.stretchReadPos < clipLen)
        {
            s = src[v.stretchReadPos];
            if (canSustain && xfadeLen > 0 && v.stretchReadPos >= v.sustainEnd - xfadeLen)
            {
                const int d = v.stretchReadPos - (v.sustainEnd - xfadeLen);
                const float t = (float) d / (float) xfadeLen;
                const int wrapIdx = juce::jlimit (0, clipLen - 1, v.sustainStart + d);
                s = s * (1.0f - t) + src[wrapIdx] * t;
            }
            ++v.stretchReadPos;
        }
        v.scratchIn[(size_t) i] = s;
    }

    const float* inPtrs[1] = { v.scratchIn.data() };
    float* outPtrs[1] = { v.scratchOut.data() };
    v.stretch.process (inPtrs, count, outPtrs, count);

    const int numCh = out.getNumChannels();
    for (int i = 0; i < count; ++i)
    {
        if (v.releasing)
        {
            v.env -= v.releaseStep;
            if (v.env <= 0.0f)
            {
                v.env = 0.0f;
                v.active = false;
                break;
            }
        }

        const float raw = v.scratchOut[(size_t) i];
        const float outSample = (std::isfinite (raw) ? raw : 0.0f) * v.gain * v.env;
        for (int ch = 0; ch < numCh; ++ch)
            out.addSample (ch, startInBlock + i, outSample);

        ++v.emittedSamples;
        if (! canSustain && v.emittedSamples >= clipLen + (int) (0.025 * sr))
        {
            v.active = false;
            break;
        }
    }
}

void DeeemteeProcessor::processBlock (juce::AudioBuffer<float>& buffer, juce::MidiBuffer& midi)
{
    juce::ScopedNoDenormals noDenormals;

    const int numSamples = buffer.getNumSamples();
    buffer.clear();

    const double sr = getSampleRate();
    if (sr <= 0.0 || numSamples == 0)
    {
        midi.clear();
        return;
    }

    double bpm = internalTempo.load();
    double ppq = 0.0;
    bool playing = false;
    bool haveHostBpm = false;
    bool havePpq = false;

    if (auto* head = getPlayHead())
    {
        if (const auto pos = head->getPosition())
        {
            if (const auto b = pos->getBpm())
            {
                bpm = *b;
                haveHostBpm = true;
            }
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
    if (! haveHostBpm)
        bpm = internalTempo.load();

    // Headless render test fallback when no DAW playhead is attached.
    const bool usingHeadlessFallback = (! havePpq && internalTransport.load (std::memory_order_acquire));
    if (usingHeadlessFallback)
    {
        playing = true;
        ppq = internalPpq.load (std::memory_order_acquire);
        havePpq = true;
    }

    if (! havePpq)
        ppq = 0.0;

    const double spb = 60.0 / bpm * sr;
    const double blockBeats = (double) numSamples / spb;

    const auto* plan = renderer.getPlan();

    if (usingHeadlessFallback)
        internalPpq.store (ppq + blockBeats, std::memory_order_release);

    hostPpq.store (ppq);
    hostTempo.store (bpm);
    hostPlaying.store (playing);

    outputGain.setTargetValue (juce::Decibels::decibelsToGain (gainParam != nullptr ? gainParam->load() : 0.0f));

    // Offline export: synchronously render any missing clips before scheduling.
    const bool inMidiScriptMode = midiScriptMode.load (std::memory_order_acquire);

    if (isNonRealtime() && plan != nullptr)
    {
        bool missing = false;
        if (inMidiScriptMode)
        {
            for (auto& sl : plan->scriptLines)
            {
                if (sl.hasText && sl.clip == nullptr)
                {
                    missing = true;
                    break;
                }
            }
        }
        else
        {
            for (auto& n : plan->notes)
            {
                if (n.hasText && n.clip == nullptr)
                {
                    missing = true;
                    break;
                }
            }
        }

        if (missing)
        {
            renderer.ensureAllRendered();
            plan = renderer.getPlan();
        }
    }

    const juce::uint64 currentPlanGen = plan != nullptr ? plan->generation : 0;

    // ---- Alternative MIDI Script Mode: external MIDI triggers text lines in order ----
    if (inMidiScriptMode)
    {
        // Apply any manual cursor jump requested from UI click
        const int jumpReq = midiScriptJumpIndex.exchange (-1, std::memory_order_acq_rel);
        if (jumpReq >= 0)
        {
            midiScriptCursor = jumpReq;
            lastChordTriggerSample = -1000000;
        }

        // Auto-reset line counter when DAW transport restarts near bar 1 or rewinds
        if (playing)
        {
            const bool startedNearZero = (! wasPlaying && ppq < 0.25);
            const bool rewound = (wasPlaying && lastSpb > 0.0 && ppq < lastPpq - 0.05 && ppq < 0.25);
            if (startedNearZero || rewound)
            {
                midiScriptCursor = 0;
                lastChordTriggerSample = -1000000;
                releaseAllMidiLiveVoices (sr);
            }
            lastPpq = ppq;
            lastSpb = spb;
            lastBlockSize = numSamples;
            wasPlaying = true;
        }
        else
        {
            if (wasPlaying)
                releaseAllMidiLiveVoices (sr);
            wasPlaying = false;
        }

        const auto speechMode = (SpeechMode) juce::roundToInt (modeParam != nullptr ? modeParam->load() : 1.0f);
        const auto playMode = (VoicePlayMode) juce::roundToInt (playModeParam != nullptr ? playModeParam->load() : 0.0f);
        const juce::int64 chordWindowSamples = (juce::int64) std::llround (0.020 * sr);

        const int numLines = plan != nullptr ? (int) plan->scriptLines.size() : 0;
        if (numLines > 0 && midiScriptCursor >= numLines)
            midiScriptCursor = 0;

        if (! midi.isEmpty())
        {
            for (const auto metadata : midi)
            {
                const auto msg = metadata.getMessage();
                const int samplePos = juce::jlimit (0, numSamples - 1, metadata.samplePosition);

                if (msg.isNoteOn())
                {
                    if (plan != nullptr && numLines > 0)
                    {
                        const juce::int64 eventSample = totalAudioSamples + (juce::int64) samplePos;
                        int playableIdx = 0;
                        const bool sameChord = (eventSample - lastChordTriggerSample) <= chordWindowSamples
                                            && lastChordPlayableIndex >= 0
                                            && lastChordPlayableIndex < numLines;

                        if (sameChord)
                        {
                            playableIdx = lastChordPlayableIndex;
                        }
                        else
                        {
                            playableIdx = midiScriptCursor % numLines;
                            lastChordPlayableIndex = playableIdx;
                            lastChordTriggerSample = eventSample;
                            midiScriptCursor = (playableIdx + 1) % numLines;

                            if (playMode == VoicePlayMode::mono || playMode == VoicePlayMode::legato)
                                releaseAllMidiLiveVoices (sr);
                        }

                        const auto& scriptLine = plan->scriptLines[(size_t) playableIdx];
                        midiScriptActiveEditorLine.store (scriptLine.lineIndex, std::memory_order_release);
                        midiScriptNextEditorLine.store (
                            plan->scriptLines[(size_t) (midiScriptCursor % numLines)].lineIndex,
                            std::memory_order_release);

                        if (scriptLine.clip != nullptr)
                        {
                            startMidiLiveVoice (buffer, scriptLine, currentPlanGen,
                                                samplePos, msg.getNoteNumber(),
                                                msg.getFloatVelocity(), sr);
                        }
                    }
                }
                else if (msg.isNoteOff())
                {
                    if (speechMode != SpeechMode::speech)
                    {
                        const int nn = msg.getNoteNumber();
                        for (auto& mv : midiVoices)
                        {
                            if (mv.active && mv.noteHeld && mv.midiNote == nn)
                                releaseMidiLiveVoice (mv, sr);
                        }
                    }
                }
                else if (msg.isAllNotesOff() || msg.isAllSoundOff())
                {
                    releaseAllMidiLiveVoices (sr);
                }
            }
        }
        midi.clear();

        // Update next-line indicator even when idle
        if (plan != nullptr && numLines > 0)
        {
            midiScriptNextEditorLine.store (
                plan->scriptLines[(size_t) (midiScriptCursor % numLines)].lineIndex,
                std::memory_order_release);
        }

        // Mix active live MIDI voices
        bool anyLiveActive = false;
        for (auto& mv : midiVoices)
        {
            if (mv.active)
            {
                const int offset = mv.blockStartOffset;
                mv.blockStartOffset = 0;
                mixMidiLiveVoice (buffer, offset, mv, speechMode, sr);
                if (mv.active)
                    anyLiveActive = true;
            }
        }
        if (! anyLiveActive)
            midiScriptActiveEditorLine.store (-1, std::memory_order_release);

        // Also let any fading Piano Roll voices finish cleanly after mode switch
        for (auto& v : voices)
            if (v.active)
                mixVoice (buffer, 0, v);

        // Real-time vocal polish (EQ + Warmth + Stereo Doubler) + gain + metering
        FxParams fx;
        fx.stereoWidth = widthParam != nullptr ? widthParam->load() * 0.01f : 0.15f;
        fx.warmthDrive = 0.12f;
        fxRack.process (buffer, fx);

        outputGain.applyGain (buffer, numSamples);

        double blockEnergy = 0.0;
        for (int ch = 0; ch < buffer.getNumChannels(); ++ch)
        {
            auto* d = buffer.getWritePointer (ch);
            for (int i = 0; i < numSamples; ++i)
            {
                d[i] = softClip (d[i]);
                blockEnergy += (double) d[i] * (double) d[i];
            }
        }

        const float blockRms = (float) std::sqrt (blockEnergy / (double) juce::jmax (1, numSamples * buffer.getNumChannels()));
        outputMeterLevel.store (juce::jlimit (0.0f, 1.5f, blockRms * 2.2f), std::memory_order_relaxed);

        juce::uint64 minGen = currentPlanGen;
        for (const auto& mv : midiVoices)
            if (mv.active && mv.planGen > 0 && (minGen == 0 || mv.planGen < minGen))
                minGen = mv.planGen;
        for (const auto& v : voices)
            if (v.active && v.planGen > 0 && (minGen == 0 || v.planGen < minGen))
                minGen = v.planGen;

        renderer.reportAudioProgress (minGen);
        totalAudioSamples += numSamples;
        return;
    }

    struct PendingStart
    {
        const PlanNote* note = nullptr;
        int blockOffset = 0;
        juce::int64 clipOffset = 0;
        float gain = 1.0f;
    };

    PendingStart pendingStarts[kMaxVoices];
    int numStarts = 0;

    // 1. Audition request from editor (waits until clip finishes rendering if not yet ready).
    const auto curSerial = auditionSerial.load (std::memory_order_acquire);
    if (curSerial != lastAuditionSerial)
    {
        lastAuditionSerial = curSerial;
        const auto newAuditionId = auditionRequest.exchange (0, std::memory_order_acq_rel);
        if (newAuditionId != 0)
        {
            pendingAuditionNoteId = newAuditionId;
            pendingAuditionTimeoutBlocks = (int) std::ceil (4.0 * sr / (double) juce::jmax (1, numSamples));
        }
    }

    if (pendingAuditionNoteId != 0 && plan != nullptr)
    {
        bool foundNote = false;
        for (auto& n : plan->notes)
        {
            if (n.id == pendingAuditionNoteId)
            {
                foundNote = true;
                if (n.clip != nullptr)
                {
                    // Soft 6 ms fade-out on previous audition voice so rapid pitch-dragging is click-free.
                    const int fadeSamples = juce::jmax (32, (int) (0.006 * sr));
                    for (auto& v : voices)
                    {
                        if (v.active && ! v.transportBound && v.fadeOutTotal == 0)
                        {
                            v.fadeOutTotal = fadeSamples;
                            v.fadeOutRemaining = fadeSamples;
                        }
                    }

                    startVoice (buffer, n, currentPlanGen, 0, 0, juce::jlimit (0.0f, 1.0f, n.velocity), false);
                    pendingAuditionNoteId = 0;
                    pendingAuditionTimeoutBlocks = 0;
                }
                break;
            }
        }

        if (! foundNote || --pendingAuditionTimeoutBlocks <= 0)
            pendingAuditionNoteId = 0;
    }

    // 1b. Live DAW MIDI Capture (Rec MIDI) + live MIDI audition.
    const bool captureNow = midiCaptureEnabled.load (std::memory_order_acquire);
    if (wasMidiCapturing && (! captureNow || ! playing))
        flushHeldMidiNotes (ppq);
    wasMidiCapturing = captureNow && playing;

    if (! midi.isEmpty())
    {
        for (const auto metadata : midi)
        {
            const auto msg = metadata.getMessage();
            const double eventBeat = ppq + (double) metadata.samplePosition / spb;

            if (captureNow && playing)
            {
                if (msg.isNoteOn())
                {
                    const int nn = juce::jlimit (0, 127, msg.getNoteNumber());
                    if (heldMidiNotes[(size_t) nn].active)
                    {
                        const double len = juce::jmax (0.125, eventBeat - heldMidiNotes[(size_t) nn].startBeat);
                        pushCapturedMidiNote (heldMidiNotes[(size_t) nn].startBeat, len, nn, heldMidiNotes[(size_t) nn].velocity);
                    }
                    heldMidiNotes[(size_t) nn] = { true, eventBeat, msg.getFloatVelocity() };
                }
                else if (msg.isNoteOff())
                {
                    const int nn = juce::jlimit (0, 127, msg.getNoteNumber());
                    if (heldMidiNotes[(size_t) nn].active)
                    {
                        const double len = juce::jmax (0.125, eventBeat - heldMidiNotes[(size_t) nn].startBeat);
                        pushCapturedMidiNote (heldMidiNotes[(size_t) nn].startBeat, len, nn, heldMidiNotes[(size_t) nn].velocity);
                        heldMidiNotes[(size_t) nn].active = false;
                    }
                }
                else if (msg.isAllNotesOff() || msg.isAllSoundOff())
                {
                    flushHeldMidiNotes (eventBeat);
                }
            }
            else if (plan != nullptr && msg.isNoteOn())
            {
                const int midiPitch = msg.getNoteNumber();
                const PlanNote* match = nullptr;
                for (const auto& n : plan->notes)
                {
                    if (n.clip != nullptr && n.midiNote == midiPitch)
                    {
                        match = &n;
                        break;
                    }
                }
                if (match != nullptr)
                {
                    startVoice (buffer, *match, currentPlanGen,
                                juce::jlimit (0, numSamples - 1, metadata.samplePosition),
                                0, msg.getFloatVelocity(), false);
                }
            }
        }
    }
    midi.clear();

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
            if (note.clip == nullptr || numStarts >= kMaxVoices)
                continue;

            const double clipBeats = (double) note.clip->buffer.getNumSamples() / spb;
            const double startBeat = note.startBeat;
            const double endBeat = startBeat + clipBeats;

            PendingStart s;
            s.note = &note;
            s.gain = juce::jlimit (0.0f, 1.0f, note.velocity);

            if (jump)
            {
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

    // 3. Mix currently sounding voices.
    for (auto& v : voices)
        if (v.active)
            mixVoice (buffer, 0, v);

    // 4. Start phrases beginning in this block.
    for (int i = 0; i < numStarts; ++i)
        startVoice (buffer, *pendingStarts[i].note, currentPlanGen,
                    pendingStarts[i].blockOffset, pendingStarts[i].clipOffset,
                    pendingStarts[i].gain, true);

    // 5. Real-time vocal polish (EQ + Warmth + Stereo Doubler).
    FxParams fx;
    fx.stereoWidth = widthParam != nullptr ? widthParam->load() * 0.01f : 0.15f;
    fx.warmthDrive = 0.12f;

    fxRack.process (buffer, fx);

    outputGain.applyGain (buffer, numSamples);

    double blockEnergy = 0.0;
    for (int ch = 0; ch < buffer.getNumChannels(); ++ch)
    {
        auto* d = buffer.getWritePointer (ch);
        for (int i = 0; i < numSamples; ++i)
        {
            d[i] = softClip (d[i]);
            blockEnergy += (double) d[i] * (double) d[i];
        }
    }

    const float blockRms = (float) std::sqrt (blockEnergy / (double) juce::jmax (1, numSamples * buffer.getNumChannels()));
    outputMeterLevel.store (juce::jlimit (0.0f, 1.5f, blockRms * 2.2f), std::memory_order_relaxed);

    // 6. Report minimum active plan generation so GC NEVER deletes an in-use Clip.
    juce::uint64 minGen = currentPlanGen;
    for (const auto& v : voices)
        if (v.active && v.planGen > 0 && (minGen == 0 || v.planGen < minGen))
            minGen = v.planGen;
    for (const auto& mv : midiVoices)
        if (mv.active && mv.planGen > 0 && (minGen == 0 || mv.planGen < minGen))
            minGen = mv.planGen;

    renderer.reportAudioProgress (minGen);
    totalAudioSamples += numSamples;
}

juce::ValueTree DeeemteeProcessor::createStateTree()
{
    auto state = apvts.copyState();
    state.setProperty ("voice", voiceId, nullptr);
    state.setProperty ("engineName", getEngineName(), nullptr);
    state.setProperty ("midiScriptMode", isMidiScriptMode(), nullptr);
    state.setProperty ("midiScriptText", getMidiScriptText(), nullptr);
    if (currentPresetName.isNotEmpty())
        state.setProperty ("presetName", currentPresetName, nullptr);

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
        if (n.voiceId.isNotEmpty())
            t.setProperty ("voice", n.voiceId, nullptr);
        notes.appendChild (t, nullptr);
    }

    if (auto existing = state.getChildWithName ("NOTES"); existing.isValid())
        state.removeChild (existing, nullptr);
    state.appendChild (notes, nullptr);

    if (auto existingClips = state.getChildWithName ("CLIPS"); existingClips.isValid())
        state.removeChild (existingClips, nullptr);

    return state;
}

bool DeeemteeProcessor::applyStateTree (const juce::ValueTree& state)
{
    if (! state.isValid())
        return false;

    apvts.replaceState (state);
    syncAllRenderSettings();

    currentPresetName = state.getProperty ("presetName", "").toString();

    auto resolveCrossPlatformVoice = [this] (const juce::String& saved) -> juce::String
    {
        if (saved.isEmpty())
            return {};

        const auto voicesList = getVoices();
        for (const auto& v : voicesList)
            if (v.id == saved || v.name.equalsIgnoreCase (saved))
                return v.id;

        const auto normSaved = normalizeVoiceKey (saved);
        if (normSaved.isNotEmpty())
        {
            for (const auto& v : voicesList)
                if (normalizeVoiceKey (v.name) == normSaved || normalizeVoiceKey (v.id) == normSaved)
                    return v.id;
        }
        return {};
    };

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
            n.velocity = (float) (double) t.getProperty ("vel", 0.85);
            n.text = t.getProperty ("text", "").toString();
            const auto noteVoice = t.getProperty ("voice", "").toString();
            n.voiceId = noteVoice.isNotEmpty() ? resolveCrossPlatformVoice (noteVoice) : juce::String();
            notes.push_back (n);
        }
    }

    part.replaceAll (std::move (notes));

    const auto savedVoice = state.getProperty ("voice", "").toString();
    if (savedVoice.isNotEmpty())
    {
        const auto resolved = resolveCrossPlatformVoice (savedVoice);
        const auto chosen = resolved.isNotEmpty() ? resolved : voiceId;
        if (chosen.isNotEmpty())
        {
            voiceId = chosen;
            renderer.getEngine().setVoice (chosen);
            renderer.setVoice (chosen);
        }
        renderer.setPart (part.getSnapshot());
    }

    const double tempo = hostTempo.load();
    if (tempo > 20.0)
        renderer.setTempo (tempo);

    const bool savedScriptMode = (bool) state.getProperty ("midiScriptMode", false);
    const auto savedScriptText = state.getProperty ("midiScriptText", "").toString();
    setMidiScriptText (savedScriptText);
    setMidiScriptMode (savedScriptMode);
    resetMidiScriptCursor();

    if (onMidiScriptChanged != nullptr)
        onMidiScriptChanged();

    return true;
}

void DeeemteeProcessor::getStateInformation (juce::MemoryBlock& destData)
{
    const auto state = createStateTree();
    if (auto xml = state.createXml())
        copyXmlToBinary (*xml, destData);
}

void DeeemteeProcessor::setStateInformation (const void* data, int sizeInBytes)
{
    auto xml = getXmlFromBinary (data, sizeInBytes);
    if (xml == nullptr)
        return;

    applyStateTree (juce::ValueTree::fromXml (*xml));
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
