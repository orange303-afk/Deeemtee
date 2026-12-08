// tts_probe - list SAPI 5 voices and render text to a 16-bit PCM WAV file.
//
// Stand-alone validation tool for the speech stage of the plugin: it produces
// PCM without touching the system audio device, and works with any installed
// voice (the classic Mac voices appear here once macvoices-sapi5 is installed).
//
// Usage:
//   tts_probe --list
//   tts_probe --voice "Zira" --text "Divine moments of truth" --out demo.wav
//   tts_probe --voice "Zira" --text-file phrase.txt --rate 2 --out demo.wav
//   tts_probe --voice "Zira" --ssml "<speak>...</speak>" --out demo.wav

#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <sapi.h>
#include <cstdio>
#include <cwctype>
#include <string>
#include <vector>

#pragma comment(lib, "ole32.lib")

namespace
{

std::string wideToUtf8 (const std::wstring& w)
{
    if (w.empty()) return {};
    int n = WideCharToMultiByte (CP_UTF8, 0, w.c_str(), (int) w.size(), nullptr, 0, nullptr, nullptr);
    std::string out ((size_t) n, '\0');
    WideCharToMultiByte (CP_UTF8, 0, w.c_str(), (int) w.size(), out.data(), n, nullptr, nullptr);
    return out;
}

std::wstring utf8ToWide (const std::string& s)
{
    if (s.empty()) return {};
    int n = MultiByteToWideChar (CP_UTF8, 0, s.c_str(), (int) s.size(), nullptr, 0);
    std::wstring out ((size_t) n, L'\0');
    MultiByteToWideChar (CP_UTF8, 0, s.c_str(), (int) s.size(), out.data(), n);
    return out;
}

std::wstring lower (std::wstring s)
{
    for (auto& c : s) c = (wchar_t) towlower (c);
    return s;
}

std::string readFileBytes (const std::wstring& path)
{
    HANDLE h = CreateFileW (path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr,
                            OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) return {};
    LARGE_INTEGER size {};
    GetFileSizeEx (h, &size);
    std::string data ((size_t) size.QuadPart, '\0');
    DWORD read = 0;
    if (! ReadFile (h, data.data(), (DWORD) data.size(), &read, nullptr)) data.clear();
    CloseHandle (h);
    return data;
}

void printVoices (ISpObjectTokenCategory* category)
{
    IEnumSpObjectTokens* tokens = nullptr;
    if (FAILED (category->EnumTokens (nullptr, nullptr, &tokens)) || tokens == nullptr)
        return;

    ULONG count = 0;
    tokens->GetCount (&count);
    for (ULONG i = 0; i < count; ++i)
    {
        ISpObjectToken* token = nullptr;
        if (FAILED (tokens->Item (i, &token)) || token == nullptr)
            continue;

        LPWSTR desc = nullptr, id = nullptr;
        token->GetStringValue (nullptr, &desc);
        token->GetId (&id);

        std::wstring language, vendor;
        ISpDataKey* attributes = nullptr;
        if (SUCCEEDED (token->OpenKey (L"Attributes", &attributes)) && attributes != nullptr)
        {
            LPWSTR value = nullptr;
            if (SUCCEEDED (attributes->GetStringValue (L"Language", &value)) && value)
            {
                language = value;
                CoTaskMemFree (value);
            }
            value = nullptr;
            if (SUCCEEDED (attributes->GetStringValue (L"Vendor", &value)) && value)
            {
                vendor = value;
                CoTaskMemFree (value);
            }
            attributes->Release();
        }

        wprintf (L"[%lu] %s\n", i, desc ? desc : L"(no description)");
        wprintf (L"     language=%s vendor=%s\n", language.c_str(), vendor.c_str());
        wprintf (L"     id=%s\n", id ? id : L"?");

        CoTaskMemFree (desc);
        CoTaskMemFree (id);
        token->Release();
    }
    tokens->Release();
}

bool selectVoice (ISpObjectTokenCategory* category, const std::wstring& filter, ISpObjectToken** out)
{
    IEnumSpObjectTokens* tokens = nullptr;
    if (FAILED (category->EnumTokens (nullptr, nullptr, &tokens)) || tokens == nullptr)
        return false;

    ULONG count = 0;
    tokens->GetCount (&count);
    const auto needle = lower (filter);

    for (ULONG i = 0; i < count; ++i)
    {
        ISpObjectToken* token = nullptr;
        if (FAILED (tokens->Item (i, &token)) || token == nullptr)
            continue;

        std::wstring text;
        LPWSTR desc = nullptr;
        token->GetStringValue (nullptr, &desc);
        if (desc) { text = desc; CoTaskMemFree (desc); }

        LPWSTR id = nullptr;
        token->GetId (&id);
        if (id) { text += L" "; text += id; CoTaskMemFree (id); }

        if (needle.empty() || lower (text).find (needle) != std::wstring::npos)
        {
            *out = token;
            tokens->Release();
            return true;
        }
        token->Release();
    }
    tokens->Release();
    return false;
}

} // namespace

int wmain (int argc, wchar_t** argv)
{
    std::wstring textArg, textFile, outPath = L"out.wav", voiceFilter;
    bool list = false, ssml = false;
    long rate = 0;

    for (int i = 1; i < argc; ++i)
    {
        std::wstring a = argv[i];
        auto next = [&]() -> std::wstring { return (i + 1 < argc) ? std::wstring (argv[++i]) : std::wstring(); };

        if (a == L"--list")           list = true;
        else if (a == L"--ssml")      ssml = true;
        else if (a == L"--text")      textArg = next();
        else if (a == L"--voice")     voiceFilter = next();
        else if (a == L"--out")       outPath = next();
        else if (a == L"--text-file") textFile = next();
        else if (a == L"--rate")      rate = wcstol (next().c_str(), nullptr, 10);
    }

    HRESULT hr = CoInitializeEx (nullptr, COINIT_APARTMENTTHREADED);
    if (FAILED (hr) && hr != RPC_E_CHANGED_MODE)
    {
        fprintf (stderr, "CoInitializeEx failed: 0x%08lx\n", (unsigned long) hr);
        return 1;
    }

    ISpObjectTokenCategory* category = nullptr;
    hr = CoCreateInstance (CLSID_SpObjectTokenCategory, nullptr, CLSCTX_ALL,
                           IID_ISpObjectTokenCategory, (void**) &category);
    if (FAILED (hr) || category == nullptr)
    {
        fprintf (stderr, "Token category failed: 0x%08lx\n", (unsigned long) hr);
        CoUninitialize();
        return 1;
    }
    category->SetId (SPCAT_VOICES, FALSE);

    if (list)
    {
        printVoices (category);
        category->Release();
        CoUninitialize();
        return 0;
    }

    std::string textUtf8 = wideToUtf8 (textArg);
    if (! textFile.empty())
    {
        auto bytes = readFileBytes (textFile);
        if (bytes.size() >= 3 && (unsigned char) bytes[0] == 0xEF
            && (unsigned char) bytes[1] == 0xBB && (unsigned char) bytes[2] == 0xBF)
            bytes.erase (0, 3);
        textUtf8 = bytes;
    }

    if (textUtf8.empty())
    {
        fprintf (stderr, "No text given (use --text or --text-file).\n");
        category->Release();
        CoUninitialize();
        return 1;
    }

    ISpObjectToken* voiceToken = nullptr;
    if (! selectVoice (category, voiceFilter, &voiceToken))
    {
        fprintf (stderr, "No voice matched the filter. Run --list.\n");
        category->Release();
        CoUninitialize();
        return 1;
    }
    category->Release();

    ISpVoice* voice = nullptr;
    hr = CoCreateInstance (CLSID_SpVoice, nullptr, CLSCTX_ALL, IID_ISpVoice, (void**) &voice);
    if (FAILED (hr) || voice == nullptr)
    {
        fprintf (stderr, "SpVoice failed: 0x%08lx\n", (unsigned long) hr);
        voiceToken->Release();
        CoUninitialize();
        return 1;
    }

    voice->SetVoice (voiceToken);
    voiceToken->Release();

    if (rate != 0)
        voice->SetRate (rate);

    ISpStream* stream = nullptr;
    hr = CoCreateInstance (CLSID_SpStream, nullptr, CLSCTX_ALL, IID_ISpStream, (void**) &stream);
    if (FAILED (hr) || stream == nullptr)
    {
        fprintf (stderr, "SpStream failed: 0x%08lx\n", (unsigned long) hr);
        voice->Release();
        CoUninitialize();
        return 1;
    }

    WAVEFORMATEX wfx {};
    wfx.wFormatTag = WAVE_FORMAT_PCM;
    wfx.nChannels = 1;
    wfx.nSamplesPerSec = 44100;
    wfx.wBitsPerSample = 16;
    wfx.nBlockAlign = (WORD) (wfx.nChannels * wfx.wBitsPerSample / 8);
    wfx.nAvgBytesPerSec = wfx.nSamplesPerSec * wfx.nBlockAlign;

    hr = stream->BindToFile (outPath.c_str(), SPFM_CREATE_ALWAYS, &SPDFID_WaveFormatEx, &wfx, 0);
    if (FAILED (hr))
    {
        wchar_t msg[256] {};
        swprintf (msg, 256, L"BindToFile failed: 0x%08lx", (unsigned long) hr);
        fwprintf (stderr, L"%ls\n", msg);
        stream->Release();
        voice->Release();
        CoUninitialize();
        return 1;
    }

    hr = voice->SetOutput (stream, TRUE);
    if (FAILED (hr))
    {
        fprintf (stderr, "SetOutput failed: 0x%08lx\n", (unsigned long) hr);
        stream->Release();
        voice->Release();
        CoUninitialize();
        return 1;
    }

    std::wstring wide = utf8ToWide (textUtf8);
    const ULONGLONG start = GetTickCount64();
    hr = voice->Speak (wide.c_str(), ssml ? SPF_IS_XML : SPF_DEFAULT, nullptr);
    const ULONGLONG elapsed = GetTickCount64() - start;

    voice->SetOutput (nullptr, TRUE);
    stream->Close();
    stream->Release();
    voice->Release();
    CoUninitialize();

    if (FAILED (hr))
    {
        fprintf (stderr, "Speak failed: 0x%08lx\n", (unsigned long) hr);
        return 1;
    }

    HANDLE f = CreateFileW (outPath.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr,
                            OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (f != INVALID_HANDLE_VALUE)
    {
        LARGE_INTEGER size {};
        GetFileSizeEx (f, &size);
        CloseHandle (f);
        const double seconds = (double) (size.QuadPart - 44) / (44100.0 * 2.0);
        printf ("rendered in %llu ms: %.3f s (%lld bytes)\n",
                elapsed, seconds, (long long) size.QuadPart);
    }
    return 0;
}
