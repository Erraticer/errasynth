#pragma once

// Included only on macOS. Native paths are JUCE UTF-8, never locale-converted.
#include <cerrno>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string>
#include <unistd.h>

namespace erraMac::preset
{
    // Consume the descriptor, including on failure. Never retry close.
    inline int writeAndClose (int fd, const void* data, size_t size)
    {
        auto p = static_cast<const char*> (data);
        int error = 0;
        while (size != 0)
        {
            const auto n = ::write (fd, p, size > 1048576 ? 1048576 : size);
            if (n < 0 && errno == EINTR) continue;
            if (n <= 0) { error = n < 0 ? errno : EIO; break; }
            p += n;
            size -= static_cast<size_t> (n);
        }
        if (::close (fd) != 0 && error == 0) error = errno;
        return error;
    }

    inline bool writeNew (const char* path, const void* data, size_t size)
    {
        const int fd = ::open (path, O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, 0666);
        if (fd < 0) return false;
        if (writeAndClose (fd, data, size) == 0) return true;
        ::unlink (path);
        return false;
    }

    // Publish a fully written snapshot without replacing even a racing writer.
    // Keep the temporary name short and on the destination volume.
    inline int snapshot (const std::string& path, const void* data, size_t size)
    {
        const auto slash = path.rfind ('/');
        if (slash == std::string::npos || ! data || ! size) return EINVAL;
        auto temp = path.substr (0, slash + 1) + ".erra-snapshot-XXXXXX";
        const int fd = ::mkstemp (temp.data());
        if (fd < 0) return errno;
        int error = writeAndClose (fd, data, size);
        if (error == 0)
        {
           #if defined (RENAME_EXCL)
            if (::renamex_np (temp.c_str(), path.c_str(), RENAME_EXCL) == 0) return 0;
            error = errno;
            if (error == ENOTSUP || error == EOPNOTSUPP || error == EINVAL || error == ENOSYS)
           #endif
                error = ::link (temp.c_str(), path.c_str()) == 0 ? 0 : errno;
        }
        ::unlink (temp.c_str());
        return error;
    }
}
