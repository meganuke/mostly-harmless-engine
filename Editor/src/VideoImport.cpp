#include "VideoImport.h"

#include "MostlyHarmless/Paths.h"

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <fstream>
#include <sstream>
#include <vector>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#elif defined(__linux__) || defined(__APPLE__)
#include <csignal>
#include <fcntl.h>
#include <sys/wait.h>
#include <unistd.h>
#endif

namespace
{
std::string lowerExtension(const std::filesystem::path& path)
{
    std::string ext = mh::pathToUtf8(path.extension());
    std::transform(ext.begin(), ext.end(), ext.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return ext;
}

int mpegFrameRate(int wanted)
{
    const int rates[] = {24, 25, 30, 50, 60};
    for (int rate : rates)
    {
        if (rate == wanted)
        {
            return rate;
        }
    }
    return 30;
}

#ifdef _WIN32
void appendArgument(std::wstring& command, const std::wstring& argument)
{
    if (!command.empty())
    {
        command.push_back(L' ');
    }
    command.push_back(L'"');
    for (wchar_t c : argument)
    {
        if (c == L'"')
        {
            command.push_back(L'\\');
        }
        command.push_back(c);
    }
    command.push_back(L'"');
}
#endif
} // namespace

bool isMpegVideoFile(const std::filesystem::path& path)
{
    const std::string ext = lowerExtension(path);
    return ext == ".mpg" || ext == ".mpeg";
}

bool isConvertibleVideoFile(const std::filesystem::path& path)
{
    const std::string ext = lowerExtension(path);
    return ext == ".mp4" || ext == ".mov" || ext == ".webm" || ext == ".avi" || ext == ".mkv" || ext == ".m4v" ||
           ext == ".wmv" || ext == ".flv" || ext == ".ogv";
}

std::filesystem::path findFfmpeg()
{
    std::error_code ec;
#ifdef _WIN32
    wchar_t named[MAX_PATH]{};
    const DWORD namedLength = GetEnvironmentVariableW(L"MH_FFMPEG", named, MAX_PATH);
    if (namedLength > 0 && namedLength < MAX_PATH && std::filesystem::is_regular_file(named, ec))
    {
        return std::filesystem::path(named);
    }
    wchar_t found[MAX_PATH]{};
    if (SearchPathW(nullptr, L"ffmpeg.exe", nullptr, MAX_PATH, found, nullptr) > 0)
    {
        return std::filesystem::path(found);
    }
    return {};
#else
    if (const char* named = std::getenv("MH_FFMPEG"); named && std::filesystem::is_regular_file(named, ec))
    {
        return std::filesystem::path(named);
    }
    if (const char* path = std::getenv("PATH"))
    {
        std::stringstream dirs(path);
        std::string dir;
        while (std::getline(dirs, dir, ':'))
        {
            const std::filesystem::path candidate = std::filesystem::path(dir) / "ffmpeg";
            if (std::filesystem::is_regular_file(candidate, ec))
            {
                return candidate;
            }
        }
    }
    return {};
#endif
}

namespace
{
// ffmpeg's arguments, one each, after the program's own name.
std::vector<std::wstring> ffmpegArgumentList(
    const std::filesystem::path& source,
    const std::filesystem::path& target,
    const VideoConvertOptions& options)
{
    const int maxWidth = std::clamp(options.maxWidth, 16, 4094);
    const int quality = std::clamp(options.quality, 2, 31);
    // Even sizes no wider than maxWidth, the frame rate MPEG-1 can hold; MP2 sound at 44.1 kHz
    // in stereo, which pl_mpeg reads. A video with no sound gets none.
    const std::wstring filter = L"scale='trunc(min(iw," + std::to_wstring(maxWidth) +
                                L")/2)*2':-2,fps=" + std::to_wstring(mpegFrameRate(options.frameRate));
    const std::vector<std::wstring> arguments = {
        L"-hide_banner",
        L"-nostdin",
        L"-y",
        L"-loglevel",
        L"error",
        L"-i",
        source.wstring(),
        L"-vf",
        filter,
        L"-c:v",
        L"mpeg1video",
        L"-q:v",
        std::to_wstring(quality),
        L"-c:a",
        L"mp2",
        L"-b:a",
        L"192k",
        L"-ar",
        L"44100",
        L"-ac",
        L"2",
        L"-f",
        L"mpeg",
        target.wstring(),
    };
    return arguments;
}
} // namespace

std::wstring ffmpegConvertArguments(
    const std::filesystem::path& source,
    const std::filesystem::path& target,
    const VideoConvertOptions& options)
{
    const std::vector<std::wstring> arguments = ffmpegArgumentList(source, target, options);
    std::wstring command;
#ifdef _WIN32
    for (const std::wstring& argument : arguments)
    {
        appendArgument(command, argument);
    }
#else
    for (const std::wstring& argument : arguments)
    {
        command += (command.empty() ? L"" : L" ") + argument;
    }
#endif
    return command;
}

bool convertVideoToMpeg1(
    const std::filesystem::path& ffmpeg,
    const std::filesystem::path& source,
    const std::filesystem::path& target,
    const VideoConvertOptions& options,
    std::string& error)
{
    error.clear();
#ifdef _WIN32
    // What ffmpeg says goes to a file next to the target, read back on a failure.
    const std::filesystem::path logPath = target.parent_path() / (target.filename().wstring() + L".ffmpeg.log");
    SECURITY_ATTRIBUTES inherit{};
    inherit.nLength = sizeof(inherit);
    inherit.bInheritHandle = TRUE;
    HANDLE log = CreateFileW(
        logPath.c_str(), GENERIC_WRITE, FILE_SHARE_READ, &inherit, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    std::wstring command;
    appendArgument(command, ffmpeg.wstring());
    command += L" " + ffmpegConvertArguments(source, target, options);
    command.push_back(L'\0');
    STARTUPINFOW startup{};
    startup.cb = sizeof(startup);
    startup.dwFlags = STARTF_USESTDHANDLES;
    startup.hStdInput = nullptr;
    startup.hStdOutput = log;
    startup.hStdError = log;
    PROCESS_INFORMATION process{};
    const BOOL started = CreateProcessW(
        ffmpeg.c_str(), &command[0], nullptr, nullptr, TRUE, CREATE_NO_WINDOW, nullptr, nullptr, &startup, &process);
    if (log != INVALID_HANDLE_VALUE)
    {
        CloseHandle(log);
    }
    if (!started)
    {
        error = "ffmpeg could not start (" + std::to_string(GetLastError()) + ")";
        std::error_code ec;
        std::filesystem::remove(logPath, ec);
        return false;
    }
    // A long film takes a while: up to an hour.
    const DWORD waited = WaitForSingleObject(process.hProcess, 60u * 60u * 1000u);
    DWORD code = 1;
    if (waited == WAIT_OBJECT_0)
    {
        GetExitCodeProcess(process.hProcess, &code);
    }
    else
    {
        TerminateProcess(process.hProcess, 1);
        error = "ffmpeg took more than an hour";
    }
    CloseHandle(process.hThread);
    CloseHandle(process.hProcess);
    std::error_code ec;
    if (code != 0 && error.empty())
    {
        std::ifstream in(logPath);
        std::string line;
        std::vector<std::string> lines;
        while (std::getline(in, line))
        {
            if (!line.empty())
            {
                lines.push_back(line);
            }
        }
        error = "ffmpeg failed";
        const std::size_t first = lines.size() > 3 ? lines.size() - 3 : 0;
        for (std::size_t i = first; i < lines.size(); ++i)
        {
            error += (i == first ? ": " : " / ") + lines[i];
        }
    }
    std::filesystem::remove(logPath, ec);
    if (code != 0)
    {
        std::filesystem::remove(target, ec);
        return false;
    }
    return std::filesystem::is_regular_file(target, ec);
#elif defined(__linux__) || defined(__APPLE__)
    // What ffmpeg says goes to a file next to the target, read back on a failure.
    std::filesystem::path logPath = target;
    logPath += ".ffmpeg.log";
    std::vector<std::string> arguments = {ffmpeg.string()};
    for (const std::wstring& argument : ffmpegArgumentList(source, target, options))
    {
        arguments.push_back(std::filesystem::path(argument).string());
    }
    const pid_t child = fork();
    if (child < 0)
    {
        error = "ffmpeg could not start";
        return false;
    }
    if (child == 0)
    {
        const int log = open(logPath.c_str(), O_WRONLY | O_CREAT | O_TRUNC, 0644);
        const int nul = open("/dev/null", O_RDONLY);
        if (nul >= 0)
        {
            dup2(nul, STDIN_FILENO);
        }
        if (log >= 0)
        {
            dup2(log, STDOUT_FILENO);
            dup2(log, STDERR_FILENO);
        }
        std::vector<char*> argv;
        for (std::string& argument : arguments)
        {
            argv.push_back(argument.data());
        }
        argv.push_back(nullptr);
        execv(argv[0], argv.data());
        _exit(127);
    }
    // A long film takes a while: up to an hour.
    int status = 0;
    bool ended = false;
    for (int i = 0; i < 60 * 60 * 20 && !ended; ++i)
    {
        ended = waitpid(child, &status, WNOHANG) != 0;
        if (!ended)
        {
            usleep(50000);
        }
    }
    int code = 1;
    if (ended)
    {
        code = WIFEXITED(status) ? WEXITSTATUS(status) : 1;
    }
    else
    {
        kill(child, SIGKILL);
        waitpid(child, &status, 0);
        error = "ffmpeg took more than an hour";
    }
    std::error_code ec;
    if (code == 127 && error.empty())
    {
        error = "ffmpeg could not start";
    }
    if (code != 0 && error.empty())
    {
        std::ifstream in(logPath);
        std::string line;
        std::vector<std::string> lines;
        while (std::getline(in, line))
        {
            if (!line.empty())
            {
                lines.push_back(line);
            }
        }
        error = "ffmpeg failed";
        const std::size_t first = lines.size() > 3 ? lines.size() - 3 : 0;
        for (std::size_t i = first; i < lines.size(); ++i)
        {
            error += (i == first ? ": " : " / ") + lines[i];
        }
    }
    std::filesystem::remove(logPath, ec);
    if (code != 0)
    {
        std::filesystem::remove(target, ec);
        return false;
    }
    return std::filesystem::is_regular_file(target, ec);
#else
    (void)ffmpeg;
    (void)source;
    (void)target;
    (void)options;
    error = "video conversion is only wired on Windows";
    return false;
#endif
}
