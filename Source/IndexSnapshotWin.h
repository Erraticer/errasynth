#pragma once
#include <memory>
#include <string>
namespace erraindex
{
    // OS-owned async operations. No completion delegate into the plugin.
    struct SnapshotRead
    {
        virtual ~SnapshotRead() = default;
        virtual bool finished() = 0;
        virtual const void* bytes() const = 0;
        virtual unsigned size() const = 0;
        static std::shared_ptr<SnapshotRead> start (const wchar_t*, unsigned limit);
    };
}
