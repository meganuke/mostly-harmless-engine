#include "MostlyHarmless/Log.h"

#include "MostlyHarmless/Paths.h"

#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <deque>
#include <mutex>

#ifdef _WIN32
#include <stdio.h>
#endif

namespace mh
{
namespace
{

bool g_logQuiet = false;
std::mutex g_logMutex;
std::uint64_t g_logSequence = 0;
FILE* g_logFile = nullptr;

struct RetainedLog
{
    std::uint64_t sequence = 0;
    char level[8]{};
    char text[1024]{};
};

std::deque<RetainedLog> g_logRing;
constexpr std::size_t kLogRingCap = 256;

void retainLog(const char* level, const char* text)
{
    RetainedLog line;
    line.sequence = ++g_logSequence;
    if (level)
    {
        std::snprintf(line.level, sizeof(line.level), "%s", level);
    }
    if (text)
    {
        std::snprintf(line.text, sizeof(line.text), "%s", text);
    }
    g_logRing.push_back(line);
    while (g_logRing.size() > kLogRingCap)
    {
        g_logRing.pop_front();
    }
}

void writeLine(FILE* stream, const char* prefix, const char* text)
{
    std::fputs(prefix, stream);
    std::fputs(text, stream);
    std::fputc('\n', stream);
    std::fflush(stream);
}

void writeStartMarker(FILE* file)
{
    const std::time_t now = std::time(nullptr);
    std::tm local{};
    char line[64] = "---- start ----\n";
#if defined(_WIN32)
    if (localtime_s(&local, &now) == 0)
#else
    if (localtime_r(&now, &local) != nullptr)
#endif
    {
        if (std::strftime(line, sizeof(line), "---- %Y-%m-%d %H:%M:%S ----\n", &local) == 0)
        {
            std::snprintf(line, sizeof(line), "%s", "---- start ----\n");
        }
    }
    std::fputs(line, file);
    std::fflush(file);
}

FILE* openLogAppend(const char* path)
{
#ifdef _WIN32
    const std::filesystem::path wide = pathFromUtf8(path);
    if (wide.empty())
    {
        return nullptr;
    }
    FILE* file = nullptr;
    if (_wfopen_s(&file, wide.c_str(), L"ab") != 0)
    {
        return nullptr;
    }
    return file;
#else
    return std::fopen(path, "ab");
#endif
}

void writeLog(FILE* stream, const char* prefix, const char* level, bool info, const char* fmt, va_list args)
{
    char text[1024];
    if (!fmt)
    {
        text[0] = '\0';
    }
    else
    {
        std::vsnprintf(text, sizeof(text), fmt, args);
        text[sizeof(text) - 1] = '\0';
    }

    std::lock_guard<std::mutex> lock(g_logMutex);
    retainLog(level, text);
    if (info && g_logQuiet)
    {
        return;
    }
    writeLine(stream, prefix, text);
    if (g_logFile)
    {
        writeLine(g_logFile, prefix, text);
    }
}

} // namespace

void setLogQuiet(bool quiet)
{
    std::lock_guard<std::mutex> lock(g_logMutex);
    g_logQuiet = quiet;
}

bool setLogFile(const char* path)
{
    std::lock_guard<std::mutex> lock(g_logMutex);
    if (g_logFile)
    {
        std::fclose(g_logFile);
        g_logFile = nullptr;
    }
    if (!path || path[0] == '\0')
    {
        return true;
    }
    FILE* file = openLogAppend(path);
    if (!file)
    {
        return false;
    }
    writeStartMarker(file);
    g_logFile = file;
    return true;
}

void logInfo(const char* fmt, ...)
{
    va_list args;
    va_start(args, fmt);
    writeLog(stdout, "[mh] ", "info", true, fmt, args);
    va_end(args);
}

void logWarn(const char* fmt, ...)
{
    va_list args;
    va_start(args, fmt);
    writeLog(stderr, "[mh:warn] ", "warn", false, fmt, args);
    va_end(args);
}

void logError(const char* fmt, ...)
{
    va_list args;
    va_start(args, fmt);
    writeLog(stderr, "[mh:error] ", "error", false, fmt, args);
    va_end(args);
}

int copyLogLines(std::uint64_t after, LogLine* out, int capacity)
{
    if (!out || capacity < 1)
    {
        return 0;
    }
    std::lock_guard<std::mutex> lock(g_logMutex);
    int written = 0;
    for (const RetainedLog& line : g_logRing)
    {
        if (line.sequence <= after)
        {
            continue;
        }
        if (written >= capacity)
        {
            break;
        }
        LogLine& slot = out[written];
        slot.sequence = line.sequence;
        std::snprintf(slot.level, sizeof(slot.level), "%s", line.level);
        std::snprintf(slot.text, sizeof(slot.text), "%s", line.text);
        ++written;
    }
    return written;
}

} // namespace mh
