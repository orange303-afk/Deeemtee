#include "SapiEngine.h"

#if JUCE_WINDOWS
 #define WIN32_LEAN_AND_MEAN
 #include <windows.h>
 #include <sapi.h>
 #pragma comment(lib, "ole32.lib")
#endif

namespace dmt
{

#if JUCE_WINDOWS

namespace
{
    struct ComScope
    {
        ComScope()
        {
            hr = CoInitializeEx (nullptr, COINIT_MULTITHREADED);
            // Microsoft COM rule: EVERY call returning S_OK OR S_FALSE increments the thread's
            // COM refcount and MUST be paired with CoUninitialize(). RPC_E_CHANGED_MODE does not.
            ownsInit = SUCCEEDED (hr);
        }
        ~ComScope()
        {
            if (ownsInit)
                CoUninitialize();
        }
        HRESULT hr = E_FAIL;
        bool ownsInit = false;
        bool ok() const { return SUCCEEDED (hr) || hr == RPC_E_CHANGED_MODE; }
    };

    juce::String fromWide (const wchar_t* w)
    {
        return w != nullptr ? juce::String::fromUTF8 (juce::CharPointer_UTF8 (
                   juce::String (juce::CharPointer_UTF16 ((juce::CharPointer_UTF16::CharType*) w)).toRawUTF8()))
                            : juce::String();
    }

    std::wstring toWide (const juce::String& s)
    {
        std::wstring w;
        w.reserve ((size_t) s.length());
        auto p = s.toUTF16();
        while (*p != 0)
            w.push_back ((wchar_t) *p++);
        return w;
    }

    ISpObjectToken* openTokenDirect (const juce::String& voiceId)
    {
        if (voiceId.isEmpty())
            return nullptr;

        ISpObjectToken* token = nullptr;
        if (FAILED (CoCreateInstance (CLSID_SpObjectToken, nullptr, CLSCTX_ALL,
                                      IID_ISpObjectToken, (void**) &token))
            || token == nullptr)
            return nullptr;

        const auto wide = toWide (voiceId);
        if (FAILED (token->SetId (nullptr, wide.c_str(), FALSE)))
        {
            token->Release();
            return nullptr;
        }

        return token;
    }

    ISpObjectToken* findToken (const juce::String& voiceId)
    {
        if (auto* direct = openTokenDirect (voiceId))
            return direct;

        ISpObjectTokenCategory* category = nullptr;
        if (FAILED (CoCreateInstance (CLSID_SpObjectTokenCategory, nullptr, CLSCTX_ALL,
                                      IID_ISpObjectTokenCategory, (void**) &category))
            || category == nullptr)
            return nullptr;

        category->SetId (SPCAT_VOICES, FALSE);

        IEnumSpObjectTokens* tokens = nullptr;
        ISpObjectToken* result = nullptr;
        if (SUCCEEDED (category->EnumTokens (nullptr, nullptr, &tokens)) && tokens != nullptr)
        {
            ULONG count = 0;
            tokens->GetCount (&count);
            ISpObjectToken* first = nullptr;

            for (ULONG i = 0; i < count && result == nullptr; ++i)
            {
                ISpObjectToken* token = nullptr;
                if (FAILED (tokens->Item (i, &token)) || token == nullptr)
                    continue;

                LPWSTR id = nullptr;
                token->GetId (&id);
                const juce::String tokenId = fromWide (id);
                CoTaskMemFree (id);

                if (tokenId == voiceId)
                {
                    if (first != nullptr)
                        first->Release();
                    result = token;
                    break;
                }

                if (first == nullptr)
                    first = token;
                else
                    token->Release();
            }

            if (result == nullptr)
                result = first;

            tokens->Release();
        }

        category->Release();
        return result;
    }

    struct MemStream
    {
        IStream* stream = nullptr;
        MemStream() { CreateStreamOnHGlobal (nullptr, TRUE, &stream); }
        ~MemStream() { if (stream) stream->Release(); }
    };
}

SapiEngine::SapiEngine() = default;
SapiEngine::~SapiEngine() = default;

bool SapiEngine::isAvailable()
{
    ComScope com;
    if (! com.ok()) return false;
    ISpObjectTokenCategory* category = nullptr;
    const bool ok = SUCCEEDED (CoCreateInstance (CLSID_SpObjectTokenCategory, nullptr, CLSCTX_ALL,
                                                 IID_ISpObjectTokenCategory, (void**) &category))
                    && category != nullptr;
    if (category) category->Release();
    return ok;
}

std::vector<VoiceInfo> SapiEngine::listVoices()
{
    const juce::ScopedLock engineGuard (engineLock);
    std::vector<VoiceInfo> result;
    ComScope com;
    if (! com.ok()) return result;

    ISpObjectTokenCategory* category = nullptr;
    if (FAILED (CoCreateInstance (CLSID_SpObjectTokenCategory, nullptr, CLSCTX_ALL,
                                  IID_ISpObjectTokenCategory, (void**) &category))
        || category == nullptr)
        return result;

    category->SetId (SPCAT_VOICES, FALSE);

    IEnumSpObjectTokens* tokens = nullptr;
    if (SUCCEEDED (category->EnumTokens (nullptr, nullptr, &tokens)) && tokens != nullptr)
    {
        ULONG count = 0;
        tokens->GetCount (&count);
        for (ULONG i = 0; i < count; ++i)
        {
            ISpObjectToken* token = nullptr;
            if (FAILED (tokens->Item (i, &token)) || token == nullptr)
                continue;

            VoiceInfo info;
            LPWSTR id = nullptr, desc = nullptr;
            token->GetId (&id);
            token->GetStringValue (nullptr, &desc);
            info.id = fromWide (id);
            info.name = fromWide (desc);
            CoTaskMemFree (id);
            CoTaskMemFree (desc);
            if (info.name.isEmpty())
                info.name = info.id.upToLastOccurrenceOf ("\\", false, false);

            ISpDataKey* attrs = nullptr;
            if (SUCCEEDED (token->OpenKey (L"Attributes", &attrs)) && attrs != nullptr)
            {
                LPWSTR lang = nullptr;
                if (SUCCEEDED (attrs->GetStringValue (L"Language", &lang)) && lang != nullptr)
                {
                    info.language = fromWide (lang);
                    CoTaskMemFree (lang);
                }
                attrs->Release();
            }

            result.push_back (info);
            token->Release();
        }
        tokens->Release();
    }

    category->Release();
    voices = result;
    return result;
}

bool SapiEngine::setVoice (const juce::String& voiceId)
{
    const juce::ScopedLock engineGuard (engineLock);
    currentVoice = voiceId;
    return true;
}

juce::String SapiEngine::getVoice() const
{
    const juce::ScopedLock engineGuard (engineLock);
    return currentVoice;
}

bool SapiEngine::render (const juce::String& requestedVoice, const juce::String& text,
                         int ratePercent, RenderedSpeech& out, juce::String& error)
{
    if (text.trim().isEmpty())
    {
        error = "Empty phrase";
        return false;
    }

    // All SAPI calls are serialized by engineLock to prevent 0xC0000409 crashes
    // when background worker and offline export run concurrently.
    const juce::ScopedLock renderLock (engineLock);

    const juce::String targetVoice = requestedVoice.isNotEmpty() ? requestedVoice : currentVoice;

    ComScope com;
    if (! com.ok())
    {
        error = "COM could not start";
        return false;
    }

    bool ok = false;
    const int sapiRate = juce::jlimit (-10, 10, juce::roundToInt (ratePercent / 5.0f));
    const auto wide = toWide (text);

    for (const int sampleRate : { 44100, 22050 })
    {
        MemStream mem;
        if (mem.stream == nullptr)
            break;

        ISpStream* spStream = nullptr;
        if (FAILED (CoCreateInstance (CLSID_SpStream, nullptr, CLSCTX_ALL, IID_ISpStream, (void**) &spStream))
            || spStream == nullptr)
            break;

        WAVEFORMATEX wfx {};
        wfx.wFormatTag = WAVE_FORMAT_PCM;
        wfx.nChannels = 1;
        wfx.nSamplesPerSec = (DWORD) sampleRate;
        wfx.wBitsPerSample = 16;
        wfx.nBlockAlign = (WORD) (wfx.nChannels * wfx.wBitsPerSample / 8);
        wfx.nAvgBytesPerSec = wfx.nSamplesPerSec * wfx.nBlockAlign;

        if (SUCCEEDED (spStream->SetBaseStream (mem.stream, SPDFID_WaveFormatEx, &wfx)))
        {
            // Create a fresh ISpVoice per attempt and NEVER call voice->SetOutput(nullptr, TRUE),
            // because NULL tells SAPI5 to open the default Windows audio output device (SpMMAudioOut/WASAPI)
            // inside the DAW process, which can hang Cubase on shutdown!
            ISpVoice* voice = nullptr;
            if (SUCCEEDED (CoCreateInstance (CLSID_SpVoice, nullptr, CLSCTX_ALL, IID_ISpVoice, (void**) &voice))
                && voice != nullptr)
            {
                if (ISpObjectToken* token = findToken (targetVoice))
                {
                    voice->SetVoice (token);
                    token->Release();
                }

                voice->SetRate ((long) sapiRate);

                if (SUCCEEDED (voice->SetOutput (spStream, TRUE)))
                {
                    const HRESULT speak = voice->Speak (wide.c_str(), SPF_DEFAULT, nullptr);

                    // Release voice FIRST so it drops its reference to spStream cleanly
                    // without ever touching the system audio output device.
                    voice->Release();
                    voice = nullptr;

                    ULONGLONG streamBytes = 0;
                    {
                        STATSTG stat {};
                        if (SUCCEEDED (mem.stream->Stat (&stat, STATFLAG_NONAME)))
                            streamBytes = stat.cbSize.QuadPart;
                    }

                    spStream->Close();

                    if (SUCCEEDED (speak))
                    {
                        HGLOBAL handle = nullptr;
                        if (SUCCEEDED (GetHGlobalFromStream (mem.stream, &handle)) && handle != nullptr)
                        {
                            const SIZE_T size = (SIZE_T) juce::jmin (streamBytes, (ULONGLONG) GlobalSize (handle));
                            if (size > 44)
                            {
                                const auto* bytes = static_cast<const unsigned char*> (GlobalLock (handle));
                                if (bytes != nullptr)
                                {
                                    size_t dataOffset = 0;
                                    size_t dataSize = size;
                                    for (size_t i = 0; i + 8 < size; ++i)
                                    {
                                        if (bytes[i] == 'd' && bytes[i + 1] == 'a'
                                            && bytes[i + 2] == 't' && bytes[i + 3] == 'a')
                                        {
                                            dataOffset = i + 8;
                                            const auto* d = &bytes[i + 4];
                                            dataSize = (size_t) d[0] | ((size_t) d[1] << 8)
                                                     | ((size_t) d[2] << 16) | ((size_t) d[3] << 24);
                                            if (dataSize == 0 || dataOffset + dataSize > size)
                                                dataSize = size - dataOffset;
                                            break;
                                        }
                                    }

                                    const int numSamples = (int) (dataSize / 2);
                                    if (numSamples > 0)
                                    {
                                        out.buffer.setSize (1, numSamples);
                                        auto* dst = out.buffer.getWritePointer (0);
                                        const auto* src = reinterpret_cast<const short*> (bytes + dataOffset);
                                        for (int i = 0; i < numSamples; ++i)
                                            dst[i] = (float) src[i] / 32768.0f;
                                        out.sampleRate = (double) sampleRate;
                                        ok = true;
                                    }
                                    GlobalUnlock (handle);
                                }
                            }
                        }
                    }
                }
                else
                {
                    voice->Release();
                    voice = nullptr;
                }
            }
        }
        spStream->Release();
        if (ok) break;
    }

    if (! ok)
        error = "The voice produced no audio";

    return ok;
}

#else

SapiEngine::SapiEngine() = default;
SapiEngine::~SapiEngine() = default;
bool SapiEngine::isAvailable() { return false; }
std::vector<VoiceInfo> SapiEngine::listVoices() { return {}; }
bool SapiEngine::setVoice (const juce::String& v)
{
    const juce::ScopedLock engineGuard (engineLock);
    currentVoice = v;
    return false;
}
juce::String SapiEngine::getVoice() const
{
    const juce::ScopedLock engineGuard (engineLock);
    return currentVoice;
}

bool SapiEngine::render (const juce::String&, const juce::String&, int,
                         RenderedSpeech&, juce::String& error)
{
    error = "SAPI is only available on Windows";
    return false;
}

#endif

} // namespace dmt
