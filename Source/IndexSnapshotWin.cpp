#if defined (_WIN32)
#define NOMINMAX
#include <windows.h>
#include <roapi.h>
#include "IndexSnapshotWin.h"
#include <winrt/Windows.Foundation.h>
#include <winrt/Windows.Storage.h>
#include <winrt/Windows.Storage.Streams.h>
#include <juce_events/juce_events.h>
#pragma comment(lib, "windowsapp.lib")

namespace erraindex
{
    using namespace winrt::Windows::Foundation;
    using namespace winrt::Windows::Storage;
    using namespace winrt::Windows::Storage::Streams;

    struct Read final : SnapshotRead, private juce::Timer
    {
        struct Apartment
        {
            HRESULT result = RoInitialize (RO_INIT_SINGLETHREADED);
            ~Apartment() { if (SUCCEEDED (result)) RoUninitialize(); }
        } apartment;
        IAsyncOperation<StorageFile> file { nullptr };
        IAsyncOperation<IRandomAccessStreamWithContentType> open { nullptr };
        IRandomAccessStreamWithContentType stream { nullptr };
        IAsyncOperationWithProgress<IBuffer, uint32_t> read { nullptr };
        IBuffer buffer { nullptr };
        unsigned limit, length = 0;
        const void* ptr = nullptr;
        DWORD started = GetTickCount();
        bool done = false;

        Read (const wchar_t* path, unsigned cap) : limit (cap)
        {
            file = StorageFile::GetFileFromPathAsync (path);
            startTimer (5);
        }
        ~Read() override { stopTimer(); }
        void timerCallback() override { finished(); }
        bool finished() override
        {
            if (done) return true;
            try
            {
                if (GetTickCount() - started < 1500)
                {
                    if (! open)
                    {
                        if (file.Status() == AsyncStatus::Started) return false;
                        open = file.GetResults().OpenReadAsync();
                    }
                    if (! read)
                    {
                        if (open.Status() == AsyncStatus::Started) return false;
                        stream = open.GetResults();
                        auto n = stream.Size();
                        if (n >= 13 && n <= limit)
                            read = stream.ReadAsync (Buffer ((unsigned) n), (unsigned) n, InputStreamOptions::None);
                    }
                    if (read)
                    {
                        if (read.Status() == AsyncStatus::Started) return false;
                        buffer = read.GetResults();
                        ptr = buffer.data();
                        length = buffer.Length();
                    }
                }
            }
            catch (...) { /* Missing, inaccessible or evicted. Use the normal helper. */ }
            stopTimer();
            done = true;
            return true;
        }
        const void* bytes() const override { return ptr; }
        unsigned size() const override { return length; }
    };

    std::shared_ptr<SnapshotRead> SnapshotRead::start (const wchar_t* path, unsigned limit)
    {
        try { return std::make_shared<Read> (path, limit); }
        catch (...) { return {}; }
    }
}
#endif
