#pragma once

// The running program's own file, on the systems that are not Windows: Linux keeps a link to
// it, macOS is asked for it.

#include <filesystem>
#include <system_error>

#if defined(__APPLE__)
#include <cstdint>
#include <mach-o/dyld.h>
#include <string>
#endif

inline std::filesystem::path selfExecutable(std::error_code& ec)
{
#if defined(__APPLE__)
    std::uint32_t size = 0;
    _NSGetExecutablePath(nullptr, &size);
    std::string text(size + 1u, '\0');
    if (_NSGetExecutablePath(text.data(), &size) != 0)
    {
        ec = std::make_error_code(std::errc::no_such_file_or_directory);
        return {};
    }
    return std::filesystem::canonical(text.c_str(), ec);
#else
    return std::filesystem::read_symlink("/proc/self/exe", ec);
#endif
}
