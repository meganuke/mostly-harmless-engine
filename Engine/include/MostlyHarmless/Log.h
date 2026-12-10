#pragma once

#include "MostlyHarmless/Api.h"

#include <cstdint>

namespace mh
{

MH_API void logInfo(const char* fmt, ...);
MH_API void logWarn(const char* fmt, ...);
MH_API void logError(const char* fmt, ...);

// Hides logInfo. Warnings and errors still print. The bench uses this while it
// times thousands of mesh loads, so the clock measures the unpack and not the console.
MH_API void setLogQuiet(bool quiet);

// Appends later console lines to a UTF-8 path and flushes each one.
// A null or empty path closes the file. The console stays.
// Each open writes a start line that does not enter the ring.
// Returns false when a path was given and the file could not be opened.
MH_API bool setLogFile(const char* path);

// One retained log line. The ring keeps the newest 256. text is truncated.
struct LogLine
{
    std::uint64_t sequence = 0;
    char level[8]{};
    char text[1024]{};
};

// Copies lines whose sequence is greater than after, oldest first.
// Returns how many were written into out. A null out or a capacity below 1 writes nothing.
MH_API int copyLogLines(std::uint64_t after, LogLine* out, int capacity);

} // namespace mh
