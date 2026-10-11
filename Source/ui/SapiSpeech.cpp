// PROBE - see SapiSpeech.h. No JUCE here on purpose; that is the point of the
// file. Delete it with the rest of the probe.

#include "SapiSpeech.h"

#ifdef _WIN32

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <mmsystem.h>   // WAVEFORMATEX: sapi.h wants it and lean windows.h drops it
#include <objbase.h>
#include <sapi.h>

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <thread>
#include <vector>

namespace
{
    // ---- why it failed ------------------------------------------------------
    //  SAPI fails silently in the sense that matters here: every call returns an
    //  HRESULT, and an HRESULT that nobody reads is indistinguishable from the
    //  feature not working. This is the one place it is recorded, so the UI can
    //  say which step gave up instead of "speech synthesis failed".
    char g_last_error[192] = {};

    void fail (const char* what, HRESULT hr = 0)
    {
        if (hr != 0)
            std::snprintf (g_last_error, sizeof (g_last_error), "%s (0x%08lX)",
                           what, (unsigned long) hr);
        else
            std::snprintf (g_last_error, sizeof (g_last_error), "%s", what);
    }

    // ---- a COM pointer that cannot leak on an early return ----------------
    //  Every failure below is an early return, and there are nine of them. A
    //  hand-written Release per path is nine chances to miss one; the speech
    //  object holds a voice loaded from disk.
    template <typename T>
    struct Ref
    {
        Ref() = default;
        ~Ref() { reset(); }
        Ref (const Ref&) = delete;
        Ref& operator= (const Ref&) = delete;

        T** put() { reset(); return &p_; }
        T*  get() const { return p_; }
        T*  operator->() const { return p_; }

        void reset()
        {
            if (p_ != nullptr)
            {
                p_->Release();
                p_ = nullptr;
            }
        }

    private:
        T* p_ = nullptr;
    };

    // One COM apartment per call, on a thread this file owns. SAPI's voice is a
    // single-threaded-server object, and a JUCE worker gives no guarantee about
    // the apartment state of the thread it hands us - a CoInitializeEx that
    // returns RPC_E_CHANGED_MODE means somebody already made it MTA, which SAPI
    // tolerates, so that is treated as usable rather than as a failure.
    struct Apartment
    {
        Apartment() : hr (::CoInitializeEx (nullptr, COINIT_APARTMENTTHREADED)) {}
        ~Apartment() { if (SUCCEEDED (hr)) ::CoUninitialize(); }
        bool usable() const { return SUCCEEDED (hr) || hr == RPC_E_CHANGED_MODE; }
        HRESULT hr;
    };

    std::wstring utf8ToWide (const char* text)
    {
        if (text == nullptr || *text == '\0')
            return {};

        const int needed = ::MultiByteToWideChar (CP_UTF8, 0, text, -1, nullptr, 0);
        if (needed <= 1)
            return {};

        std::wstring wide ((size_t) needed, L'\0');
        ::MultiByteToWideChar (CP_UTF8, 0, text, -1, &wide[0], needed);
        wide.resize ((size_t) needed - 1);   // the count above included the NUL
        return wide;
    }

    // Only enough to tell "this sentence needs a Chinese voice" from "this one
    // does not". CJK punctuation is left out on purpose: a sentence made only of
    // full-width commas is not text to speak.
    bool hasCjk (const std::wstring& text)
    {
        for (wchar_t c : text)
        {
            const unsigned int u = (unsigned int) c;
            if ((u >= 0x3400u && u <= 0x4dbfu)      // CJK ext A
                || (u >= 0x4e00u && u <= 0x9fffu)   // CJK unified ideographs
                || (u >= 0xf900u && u <= 0xfaffu))  // compatibility ideographs
                return true;
        }
        return false;
    }

    bool tokenLanguageIsChinese (ISpObjectToken* token)
    {
        LPWSTR language = nullptr;
        if (FAILED (token->GetStringValue (L"Language", &language)) || language == nullptr)
            return false;

        // "Language" is a hex LCID, sometimes with a trailing ";N" - "804" for
        // zh-CN, "1004" for zh-HK, "404" for zh-TW. The low ten bits are the
        // primary language, and 0x004 is Chinese in all three.
        const long lcid = ::wcstol (language, nullptr, 16);
        ::CoTaskMemFree (language);
        return (lcid & 0x3ff) == 0x004;
    }

    // The machine's default voice is very often an English one, and an English
    // voice handed Chinese text either skips it or spells it out letter by
    // letter. Picking by the Language attribute rather than by name is what
    // makes this work on any machine: the token here is called "Microsoft
    // Huihui Desktop" and is called something else elsewhere, but they all say
    // 804 in that attribute. On a machine with no Chinese voice this returns
    // false and the default voice is used unchanged, which is the best that can
    // be done and is still better than failing outright.
    bool findChineseVoice (ISpObjectToken** out)
    {
        *out = nullptr;

        Ref<ISpObjectTokenCategory> category;
        if (FAILED (::CoCreateInstance (CLSID_SpObjectTokenCategory, nullptr, CLSCTX_ALL,
                                        IID_ISpObjectTokenCategory, (void**) category.put()))
            || category.get() == nullptr)
            return false;

        if (FAILED (category->SetId (SPCAT_VOICES, FALSE)))
            return false;

        Ref<IEnumSpObjectTokens> tokens;
        if (FAILED (category->EnumTokens (nullptr, nullptr, tokens.put()))
            || tokens.get() == nullptr)
            return false;

        ULONG count = 0;
        if (FAILED (tokens->GetCount (&count)))
            return false;

        for (ULONG i = 0; i < count; ++i)
        {
            Ref<ISpObjectToken> token;
            if (FAILED (tokens->Item (i, token.put())) || token.get() == nullptr)
                continue;

            if (! tokenLanguageIsChinese (token.get()))
                continue;

            token.get()->AddRef();   // the caller takes this reference
            *out = token.get();
            return true;
        }

        return false;
    }

    // The whole synthesis, on a thread that already owns a COM apartment.
    bool render (const std::wstring& text, std::vector<unsigned char>* out)
    {
        HRESULT hr = S_OK;

        Ref<ISpVoice> voice;
        hr = ::CoCreateInstance (CLSID_SpVoice, nullptr, CLSCTX_ALL,
                                 IID_ISpVoice, (void**) voice.put());
        if (FAILED (hr) || voice.get() == nullptr)
            return fail ("voice create", hr), false;

        if (hasCjk (text))
        {
            ISpObjectToken* chinese = nullptr;
            if (findChineseVoice (&chinese))
            {
                voice->SetVoice (chinese);
                chinese->Release();
            }
        }

        // Through a temp file, not through an HGlobal stream, and that is not a
        // preference: ISpStream::SetBaseStream with SPDFID_WaveFormatEx means
        // "the bytes in this stream are PCM of the format given", NOT "wrap them
        // in a RIFF container". The memory-stream version of this wrote 75 kB of
        // headerless samples - a wav reader sees no RIFF id and reports zero
        // samples - which cost two builds to find. BindToFile writes a real
        // RIFF/WAVE image, which is the same call the working Python probe made.
        wchar_t tempDir[MAX_PATH] = {};
        wchar_t tempFile[MAX_PATH] = {};
        if (::GetTempPathW (MAX_PATH, tempDir) == 0
            || ::GetTempFileNameW (tempDir, L"esw", 0, tempFile) == 0)
            return fail ("temp file"), false;

        Ref<ISpStream> stream;
        hr = ::CoCreateInstance (CLSID_SpStream, nullptr, CLSCTX_ALL,
                                 IID_ISpStream, (void**) stream.put());
        if (FAILED (hr) || stream.get() == nullptr)
        {
            ::DeleteFileW (tempFile);
            return fail ("spstream create", hr), false;
        }

        // The format has to be named, and this is the second thing about this
        // call that is not obvious. A null WAVEFORMATEX here means "take the
        // format from the file" - useless for a file that is being created - and
        // asking SAPI to pick came back as SPERR_UNSUPPORTED_FORMAT (0x80045003)
        // out of Speak, one call later. 22.05 kHz 16-bit mono is what this voice
        // renders at natively: the headerless run this replaced measured 75594
        // bytes, which is 1.714 s at exactly that rate for this sentence, and the
        // Python probe's own wav came out at the same rate.
        WAVEFORMATEX format = {};
        format.wFormatTag = WAVE_FORMAT_PCM;
        format.nChannels = 1;
        format.wBitsPerSample = 16;
        format.nSamplesPerSec = 22050;
        format.nBlockAlign = (WORD) (format.nChannels * format.wBitsPerSample / 8);
        format.nAvgBytesPerSec = format.nSamplesPerSec * format.nBlockAlign;
        format.cbSize = 0;

        hr = stream->BindToFile (tempFile, SPFM_CREATE_ALWAYS, &SPDFID_WaveFormatEx,
                                 &format, 0);
        if (FAILED (hr))
        {
            ::DeleteFileW (tempFile);
            return fail ("bind to file", hr), false;
        }

        hr = voice->SetOutput (stream.get(), TRUE);
        if (FAILED (hr))
            return fail ("set output", hr), false;

        hr = voice->Speak (text.c_str(), SPF_DEFAULT, nullptr);
        if (FAILED (hr))
            return fail ("speak", hr), false;

        // Closed before reading: the header is only finalised when the stream is
        // closed, so reading past this point would size the buffer against a
        // header the writer has not fixed yet.
        voice->SetOutput (nullptr, FALSE);
        stream->Close();

        // Read it back and drop it. Nothing outside this call ever needs the
        // path, and a temp wav left behind is somebody else's bug report.
        HANDLE file = ::CreateFileW (tempFile, GENERIC_READ, FILE_SHARE_READ, nullptr,
                                     OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (file == INVALID_HANDLE_VALUE)
        {
            ::DeleteFileW (tempFile);
            return fail ("open temp wav"), false;
        }

        LARGE_INTEGER fileSize = {};
        ::GetFileSizeEx (file, &fileSize);
        const unsigned long long size = (unsigned long long) fileSize.QuadPart;

        bool readOk = false;
        if (size >= 44 && size <= 64ull * 1024 * 1024)   // 44 = a bare RIFF header
        {
            out->assign ((size_t) size, 0);
            DWORD got = 0;
            readOk = ::ReadFile (file, out->data(), (DWORD) size, &got, nullptr) != FALSE
                     && got >= 44;
            out->resize (readOk ? (size_t) got : 0);
        }

        ::CloseHandle (file);
        ::DeleteFileW (tempFile);

        if (! readOk)
        {
            std::snprintf (g_last_error, sizeof (g_last_error),
                           "temp wav %llu bytes", size);
            return false;
        }

        return true;
    }
}

bool erraSapiSynthesizeWav (const char* utf8Text,
                            unsigned char** outData, unsigned int* outSize)
{
    if (outData == nullptr || outSize == nullptr)
        return false;

    *outData = nullptr;
    *outSize = 0;
    g_last_error[0] = '\0';

    const std::wstring text = utf8ToWide (utf8Text);
    if (text.empty())
        return fail ("empty text"), false;

    std::vector<unsigned char> wav;
    bool ok = false;
    bool apartmentOk = false;

    // Its own thread, not the caller's: this is the only way to be sure the
    // apartment is ours to open and close, which is what SAPI needs and what a
    // pooled JUCE worker cannot promise.
    std::thread worker ([&]
    {
        Apartment apartment;
        apartmentOk = apartment.usable();
        if (apartmentOk)
            ok = render (text, &wav);
        else
            fail ("apartment", apartment.hr);
    });
    worker.join();

    if (! apartmentOk)
        return false;

    // ERRA_SAPI_DUMP=<path> drops the image the voice produced. Kept because
    // "the generator printed nothing" and "the wav is malformed" look identical
    // from the UI, and this is one line to tell them apart.
    if (const char* dump = std::getenv ("ERRA_SAPI_DUMP"))
    {
        if (*dump != '\0')
            if (std::FILE* f = std::fopen (dump, "wb"))
            {
                if (! wav.empty())
                    std::fwrite (wav.data(), 1, wav.size(), f);
                std::fclose (f);
            }
    }

    if (! ok || wav.empty())
        return false;

    auto* block = (unsigned char*) std::malloc (wav.size());
    if (block == nullptr)
        return fail ("out of memory"), false;

    std::memcpy (block, wav.data(), wav.size());
    *outData = block;
    *outSize = (unsigned int) wav.size();
    return true;
}

void erraSapiFree (unsigned char* data)
{
    std::free (data);
}

const char* erraSapiLastError()
{
    return g_last_error;
}

bool erraSapiAvailable()
{
    // Asked once and remembered: creating a voice costs disk I/O, and the
    // answer cannot change while the plugin is loaded.
    static const bool available = []
    {
        bool found = false;
        std::thread worker ([&]
        {
            Apartment apartment;
            if (! apartment.usable())
                return;

            Ref<ISpVoice> voice;
            found = SUCCEEDED (::CoCreateInstance (CLSID_SpVoice, nullptr, CLSCTX_ALL,
                                                   IID_ISpVoice, (void**) voice.put()))
                    && voice.get() != nullptr;
        });
        worker.join();
        return found;
    }();

    return available;
}

#else   // not Windows: the seam still exists, it just never has anything to do

bool erraSapiSynthesizeWav (const char*, unsigned char** outData, unsigned int* outSize)
{
    if (outData != nullptr)
        *outData = nullptr;
    if (outSize != nullptr)
        *outSize = 0;
    return false;
}

void erraSapiFree (unsigned char*) {}

const char* erraSapiLastError() { return "no SAPI on this platform"; }

bool erraSapiAvailable() { return false; }

#endif
