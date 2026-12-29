#include "AgentProcess.h"

#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <cstring>
#include <map>
#include <thread>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <cwchar>
#include <cwctype>
#else
#include <cerrno>
#include <csignal>
#include <fcntl.h>
#include <poll.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>

extern char** environ;
#endif

namespace
{
#ifdef _WIN32
std::wstring widen(const std::string& text)
{
    if (text.empty())
    {
        return {};
    }
    const int length = MultiByteToWideChar(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), nullptr, 0);
    if (length <= 0)
    {
        return {};
    }
    std::wstring wide(static_cast<std::size_t>(length), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), wide.data(), length);
    return wide;
}

std::string narrow(const std::wstring& wide)
{
    if (wide.empty())
    {
        return {};
    }
    const int length =
        WideCharToMultiByte(CP_UTF8, 0, wide.data(), static_cast<int>(wide.size()), nullptr, 0, nullptr, nullptr);
    if (length <= 0)
    {
        return {};
    }
    std::string text(static_cast<std::size_t>(length), '\0');
    WideCharToMultiByte(CP_UTF8, 0, wide.data(), static_cast<int>(wide.size()), text.data(), length, nullptr, nullptr);
    return text;
}

std::wstring lowered(std::wstring text)
{
    for (wchar_t& c : text)
    {
        c = static_cast<wchar_t>(std::towlower(c));
    }
    return text;
}

std::string lastErrorText()
{
    const DWORD code = GetLastError();
    wchar_t* raw = nullptr;
    const DWORD length = FormatMessageW(
        FORMAT_MESSAGE_ALLOCATE_BUFFER | FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS,
        nullptr,
        code,
        0,
        reinterpret_cast<wchar_t*>(&raw),
        0,
        nullptr);
    std::wstring text = (length > 0 && raw) ? std::wstring(raw, length) : std::wstring();
    if (raw)
    {
        LocalFree(raw);
    }
    while (!text.empty() && (text.back() == L'\r' || text.back() == L'\n' || text.back() == L' ' || text.back() == L'.'))
    {
        text.pop_back();
    }
    if (text.empty())
    {
        return "error " + std::to_string(code);
    }
    return narrow(text);
}

// Windows takes the names of variables without case.
struct NameLess
{
    bool operator()(const std::wstring& a, const std::wstring& b) const
    {
        return _wcsicmp(a.c_str(), b.c_str()) < 0;
    }
};
using Variables = std::map<std::wstring, std::wstring, NameLess>;

// The editor's variables with the launch's own over them.
Variables childVariables(const AgentProcess::Launch& launch)
{
    Variables variables;
    if (wchar_t* block = GetEnvironmentStringsW())
    {
        for (const wchar_t* entry = block; *entry != L'\0'; entry += std::wcslen(entry) + 1)
        {
            const std::wstring text(entry);
            // The entries that keep each drive's folder ("=C:=C:\dir") begin with the sign.
            const std::size_t equals = text.find(L'=', 1);
            if (equals == std::wstring::npos)
            {
                continue;
            }
            variables[text.substr(0, equals)] = text.substr(equals + 1);
        }
        FreeEnvironmentStringsW(block);
    }
    for (const auto& [name, value] : launch.environment)
    {
        if (name.empty() || name.find('=') != std::string::npos)
        {
            continue;
        }
        variables[widen(name)] = widen(value);
    }
    return variables;
}

std::vector<wchar_t> environmentBlock(const Variables& variables)
{
    std::vector<wchar_t> block;
    for (const auto& [name, value] : variables)
    {
        block.insert(block.end(), name.begin(), name.end());
        block.push_back(L'=');
        block.insert(block.end(), value.begin(), value.end());
        block.push_back(L'\0');
    }
    if (block.empty())
    {
        block.push_back(L'\0');
    }
    block.push_back(L'\0');
    return block;
}

// One argument, written so that the program's C runtime reads it back as it was.
void appendArgument(std::wstring& command, const std::wstring& argument, bool alwaysQuoted)
{
    if (!command.empty())
    {
        command.push_back(L' ');
    }
    if (!alwaysQuoted && !argument.empty() && argument.find_first_of(L" \t\"") == std::wstring::npos)
    {
        command += argument;
        return;
    }
    command.push_back(L'"');
    std::size_t slashes = 0;
    for (const wchar_t c : argument)
    {
        if (c == L'\\')
        {
            ++slashes;
            continue;
        }
        if (c == L'"')
        {
            command.append(slashes * 2 + 1, L'\\');
            command.push_back(L'"');
            slashes = 0;
            continue;
        }
        command.append(slashes, L'\\');
        command.push_back(c);
        slashes = 0;
    }
    command.append(slashes * 2, L'\\');
    command.push_back(L'"');
}

// The endings a file may be started with, in the order Windows tries them.
const wchar_t* const kProgramEndings[] = {L".com", L".exe", L".bat", L".cmd"};

bool isFile(const std::filesystem::path& path)
{
    std::error_code ec;
    return std::filesystem::is_regular_file(path, ec);
}

// The program at a path given with or without its ending.
std::filesystem::path programAt(const std::filesystem::path& base)
{
    const std::wstring ending = lowered(base.extension().wstring());
    for (const wchar_t* known : kProgramEndings)
    {
        if (ending == known)
        {
            return isFile(base) ? base : std::filesystem::path();
        }
    }
    for (const wchar_t* known : kProgramEndings)
    {
        std::filesystem::path candidate = base;
        candidate += known;
        if (isFile(candidate))
        {
            return candidate;
        }
    }
    return {};
}

const wchar_t kListSeparator = L';';
#else
void setCloseOnExec(int fd)
{
    const int flags = fcntl(fd, F_GETFD);
    if (flags >= 0)
    {
        fcntl(fd, F_SETFD, flags | FD_CLOEXEC);
    }
}

void setNonBlocking(int fd)
{
    const int flags = fcntl(fd, F_GETFL);
    if (flags >= 0)
    {
        fcntl(fd, F_SETFL, flags | O_NONBLOCK);
    }
}

void closeDescriptor(int& fd)
{
    if (fd >= 0)
    {
        ::close(fd);
        fd = -1;
    }
}

std::filesystem::path programAt(const std::filesystem::path& base)
{
    struct stat info
    {
    };
    if (stat(base.c_str(), &info) == 0 && S_ISREG(info.st_mode) && access(base.c_str(), X_OK) == 0)
    {
        return base;
    }
    return {};
}

const char kListSeparator = ':';
#endif

std::filesystem::path absoluteProgram(const std::filesystem::path& found)
{
    if (found.empty())
    {
        return found;
    }
    std::error_code ec;
    const std::filesystem::path whole = std::filesystem::absolute(found, ec);
    return (ec ? found : whole).lexically_normal();
}
} // namespace

AgentProcess::~AgentProcess()
{
    close();
}

std::filesystem::path AgentProcess::findProgram(
    const std::string& program,
    const std::filesystem::path& directory,
    const std::string& pathList)
{
    if (program.empty())
    {
        return {};
    }
    const std::filesystem::path named = std::filesystem::u8path(program);
    std::error_code ec;
    if (named.is_absolute() || named.has_parent_path() || named.has_root_name())
    {
        if (named.is_absolute())
        {
            return absoluteProgram(programAt(named));
        }
        const std::filesystem::path from = directory.empty() ? std::filesystem::current_path(ec) : directory;
        return absoluteProgram(programAt(from / named));
    }

#ifdef _WIN32
    std::wstring list = widen(pathList);
    if (pathList.empty())
    {
        const DWORD size = GetEnvironmentVariableW(L"PATH", nullptr, 0);
        if (size > 0)
        {
            list.assign(size, L'\0');
            const DWORD length = GetEnvironmentVariableW(L"PATH", list.data(), size);
            list.resize(length < size ? length : 0);
        }
    }
#else
    std::string list = pathList;
    if (pathList.empty())
    {
        const char* own = std::getenv("PATH");
        list = own ? own : "";
    }
#endif
    std::size_t begin = 0;
    while (begin <= list.size())
    {
        std::size_t end = list.find(kListSeparator, begin);
        if (end == std::string::npos)
        {
            end = list.size();
        }
        auto entry = list.substr(begin, end - begin);
        begin = end + 1;
#ifdef _WIN32
        // A folder with the separator in its name is written between quotes.
        if (entry.size() >= 2 && entry.front() == L'"' && entry.back() == L'"')
        {
            entry = entry.substr(1, entry.size() - 2);
        }
#endif
        // An empty entry stands for the folder the editor is in, which is not looked in.
        if (entry.empty())
        {
            continue;
        }
        const std::filesystem::path found = programAt(std::filesystem::path(entry) / named);
        if (!found.empty())
        {
            return absoluteProgram(found);
        }
    }
    return {};
}

int AgentProcess::readOutput(char* buffer, int size)
{
    return readStream(false, buffer, size);
}

int AgentProcess::readError(char* buffer, int size)
{
    return readStream(true, buffer, size);
}

bool AgentProcess::wait(int milliseconds)
{
    if (!m_started)
    {
        return true;
    }
#ifdef _WIN32
    const DWORD span = milliseconds < 0 ? 0u : static_cast<DWORD>(milliseconds);
    return WaitForSingleObject(static_cast<HANDLE>(m_process), span) == WAIT_OBJECT_0;
#else
    const auto until = std::chrono::steady_clock::now() + std::chrono::milliseconds(std::max(milliseconds, 0));
    for (;;)
    {
        int code = 0;
        if (exited(code))
        {
            return true;
        }
        if (std::chrono::steady_clock::now() >= until)
        {
            return false;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(2));
    }
#endif
}

#ifdef _WIN32

bool AgentProcess::start(const Launch& launch, std::string& error)
{
    close();
    error.clear();

    const Variables variables = childVariables(launch);
    std::string pathList;
    if (const auto found = variables.find(L"PATH"); found != variables.end())
    {
        pathList = narrow(found->second);
    }
    const std::filesystem::path program = findProgram(launch.program, launch.directory, pathList);
    if (program.empty())
    {
        error = "Could not find the program \"" + launch.program + "\". Give its full path, or put its folder in PATH.";
        return false;
    }
    std::error_code ec;
    if (!launch.directory.empty() && !std::filesystem::is_directory(launch.directory, ec))
    {
        error = "The folder to start \"" + launch.program + "\" in does not exist.";
        return false;
    }

    std::wstring application = program.wstring();
    std::wstring command;
    const std::wstring ending = lowered(program.extension().wstring());
    if (ending == L".cmd" || ending == L".bat")
    {
        // cmd.exe runs a batch file, and reads the line by rules of its own. Inside quotes
        // only a quote and a percent sign still mean something to it, so every argument
        // goes between quotes and those two are refused.
        const auto unsafe = [](const std::wstring& text) { return text.find_first_of(L"\"%\r\n") != std::wstring::npos; };
        bool refused = unsafe(application);
        std::wstring line;
        appendArgument(line, application, true);
        for (const std::string& argument : launch.arguments)
        {
            const std::wstring wide = widen(argument);
            refused = refused || unsafe(wide);
            appendArgument(line, wide, true);
        }
        if (refused)
        {
            error = "\"" + launch.program +
                    "\" is a batch file, and a quote, a percent sign or a line break cannot be passed to one. "
                    "Start the program the batch file starts.";
            return false;
        }
        wchar_t system[MAX_PATH]{};
        const UINT length = GetSystemDirectoryW(system, MAX_PATH);
        if (length == 0 || length >= MAX_PATH)
        {
            error = "Could not find cmd.exe to run \"" + launch.program + "\".";
            return false;
        }
        application = std::wstring(system, length) + L"\\cmd.exe";
        appendArgument(command, application, false);
        command += L" /d /v:off /s /c \"" + line + L"\"";
    }
    else
    {
        appendArgument(command, application, false);
        for (const std::string& argument : launch.arguments)
        {
            appendArgument(command, widen(argument), false);
        }
    }

    HANDLE inRead = nullptr;
    HANDLE inWrite = nullptr;
    HANDLE outRead = nullptr;
    HANDLE outWrite = nullptr;
    HANDLE errRead = nullptr;
    HANDLE errWrite = nullptr;
    const auto closeAll = [&]() {
        for (HANDLE* handle : {&inRead, &inWrite, &outRead, &outWrite, &errRead, &errWrite})
        {
            if (*handle)
            {
                CloseHandle(*handle);
                *handle = nullptr;
            }
        }
    };
    // The ends this side keeps are never handed down; the program's three are, and by name
    // (the list below), so it gets no other handle of the editor's.
    if (!CreatePipe(&inRead, &inWrite, nullptr, 0) || !CreatePipe(&outRead, &outWrite, nullptr, 1 << 16) ||
        !CreatePipe(&errRead, &errWrite, nullptr, 1 << 16) ||
        !SetHandleInformation(inRead, HANDLE_FLAG_INHERIT, HANDLE_FLAG_INHERIT) ||
        !SetHandleInformation(outWrite, HANDLE_FLAG_INHERIT, HANDLE_FLAG_INHERIT) ||
        !SetHandleInformation(errWrite, HANDLE_FLAG_INHERIT, HANDLE_FLAG_INHERIT))
    {
        error = "Could not make the pipes to \"" + launch.program + "\": " + lastErrorText();
        closeAll();
        return false;
    }

    SIZE_T listSize = 0;
    InitializeProcThreadAttributeList(nullptr, 1, 0, &listSize);
    std::vector<char> listStorage(listSize);
    const auto attributes = reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(listStorage.data());
    HANDLE handedDown[3] = {inRead, outWrite, errWrite};
    if (listSize == 0 || !InitializeProcThreadAttributeList(attributes, 1, 0, &listSize))
    {
        error = "Could not start \"" + launch.program + "\": " + lastErrorText();
        closeAll();
        return false;
    }
    if (!UpdateProcThreadAttribute(
            attributes, 0, PROC_THREAD_ATTRIBUTE_HANDLE_LIST, handedDown, sizeof(handedDown), nullptr, nullptr))
    {
        error = "Could not start \"" + launch.program + "\": " + lastErrorText();
        DeleteProcThreadAttributeList(attributes);
        closeAll();
        return false;
    }

    STARTUPINFOEXW startup{};
    startup.StartupInfo.cb = sizeof(startup);
    startup.StartupInfo.dwFlags = STARTF_USESTDHANDLES;
    startup.StartupInfo.hStdInput = inRead;
    startup.StartupInfo.hStdOutput = outWrite;
    startup.StartupInfo.hStdError = errWrite;
    startup.lpAttributeList = attributes;

    std::vector<wchar_t> commandBuffer(command.begin(), command.end());
    commandBuffer.push_back(L'\0');
    std::vector<wchar_t> environment = environmentBlock(variables);
    const std::wstring directory = launch.directory.wstring();
    PROCESS_INFORMATION process{};
    // Without a window of its own; what it starts shares its hidden console, so none of
    // them opens one either. Held until it is in the job.
    const BOOL started = CreateProcessW(
        application.c_str(),
        commandBuffer.data(),
        nullptr,
        nullptr,
        TRUE,
        CREATE_NO_WINDOW | CREATE_UNICODE_ENVIRONMENT | CREATE_SUSPENDED | EXTENDED_STARTUPINFO_PRESENT,
        environment.data(),
        directory.empty() ? nullptr : directory.c_str(),
        &startup.StartupInfo,
        &process);
    if (!started)
    {
        error = "Could not start \"" + launch.program + "\": " + lastErrorText();
    }
    DeleteProcThreadAttributeList(attributes);
    if (!started)
    {
        closeAll();
        return false;
    }
    CloseHandle(inRead);
    CloseHandle(outWrite);
    CloseHandle(errWrite);

    // A job, so that the programs this one starts end with it, and all of them with the
    // editor: the job closes when the editor does, however it ends.
    HANDLE job = CreateJobObjectW(nullptr, nullptr);
    if (job)
    {
        JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits{};
        limits.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
        if (!SetInformationJobObject(job, JobObjectExtendedLimitInformation, &limits, sizeof(limits)) ||
            !AssignProcessToJobObject(job, process.hProcess))
        {
            CloseHandle(job);
            job = nullptr;
        }
    }
    ResumeThread(process.hThread);
    CloseHandle(process.hThread);

    m_process = process.hProcess;
    m_job = job;
    m_input = inWrite;
    m_output = outRead;
    m_error = errRead;
    m_killed.store(false);
    m_started = true;
    return true;
}

int AgentProcess::readStream(bool error, char* buffer, int size)
{
    const HANDLE handle = static_cast<HANDLE>(error ? m_error : m_output);
    if (!handle || size <= 0)
    {
        return 0;
    }
    for (;;)
    {
        if (m_killed.load())
        {
            return 0;
        }
        if (!m_job)
        {
            // No job holds what the program started: one of those may keep the pipe open
            // after kill, so this read does not wait inside the system.
            DWORD waiting = 0;
            if (!PeekNamedPipe(handle, nullptr, 0, nullptr, &waiting, nullptr))
            {
                return 0;
            }
            if (waiting == 0)
            {
                Sleep(5);
                continue;
            }
        }
        DWORD got = 0;
        if (!ReadFile(handle, buffer, static_cast<DWORD>(size), &got, nullptr))
        {
            return 0;
        }
        if (got > 0)
        {
            return static_cast<int>(got);
        }
    }
}

bool AgentProcess::write(const char* data, std::size_t size)
{
    HANDLE handle = nullptr;
    {
        std::lock_guard<std::mutex> lock(m_inputMutex);
        handle = static_cast<HANDLE>(m_input);
    }
    if (!handle)
    {
        return false;
    }
    while (size > 0)
    {
        if (m_killed.load())
        {
            return false;
        }
        DWORD wrote = 0;
        const DWORD part = static_cast<DWORD>(std::min<std::size_t>(size, 1u << 16));
        if (!WriteFile(handle, data, part, &wrote, nullptr))
        {
            return false;
        }
        data += wrote;
        size -= wrote;
    }
    return true;
}

void AgentProcess::closeInput()
{
    std::lock_guard<std::mutex> lock(m_inputMutex);
    if (m_input)
    {
        CloseHandle(static_cast<HANDLE>(m_input));
        m_input = nullptr;
    }
}

bool AgentProcess::exited(int& exitCode)
{
    if (!m_started || WaitForSingleObject(static_cast<HANDLE>(m_process), 0) != WAIT_OBJECT_0)
    {
        return false;
    }
    DWORD code = 0;
    GetExitCodeProcess(static_cast<HANDLE>(m_process), &code);
    exitCode = static_cast<int>(code);
    return true;
}

void AgentProcess::kill()
{
    if (!m_started)
    {
        return;
    }
    m_killed.store(true);
    if (m_job)
    {
        TerminateJobObject(static_cast<HANDLE>(m_job), 1);
    }
    TerminateProcess(static_cast<HANDLE>(m_process), 1);
    // The pipes end when the last program that holds them does. These are for a read or a
    // write that waits on one a program outside the job still holds.
    CancelIoEx(static_cast<HANDLE>(m_output), nullptr);
    CancelIoEx(static_cast<HANDLE>(m_error), nullptr);
    std::lock_guard<std::mutex> lock(m_inputMutex);
    if (m_input)
    {
        CancelIoEx(static_cast<HANDLE>(m_input), nullptr);
    }
}

void AgentProcess::close()
{
    if (m_started)
    {
        int code = 0;
        if (!exited(code))
        {
            kill();
            wait(2000);
        }
    }
    closeInput();
    for (void** handle : {&m_output, &m_error, &m_process, &m_job})
    {
        // Closing the job ends what the program started and left behind.
        if (*handle)
        {
            CloseHandle(static_cast<HANDLE>(*handle));
            *handle = nullptr;
        }
    }
    m_killed.store(false);
    m_started = false;
}

#else

bool AgentProcess::start(const Launch& launch, std::string& error)
{
    close();
    error.clear();

    std::map<std::string, std::string> variables;
    for (char** entry = environ; entry && *entry; ++entry)
    {
        const char* equals = std::strchr(*entry, '=');
        if (equals)
        {
            variables[std::string(*entry, static_cast<std::size_t>(equals - *entry))] = equals + 1;
        }
    }
    for (const auto& [name, value] : launch.environment)
    {
        if (!name.empty() && name.find('=') == std::string::npos)
        {
            variables[name] = value;
        }
    }
    const auto ownPath = variables.find("PATH");
    const std::filesystem::path program =
        findProgram(launch.program, launch.directory, ownPath == variables.end() ? std::string() : ownPath->second);
    if (program.empty())
    {
        error = "Could not find the program \"" + launch.program + "\". Give its full path, or put its folder in PATH.";
        return false;
    }

    // Everything the new process needs is made before the fork: after it, in a program with
    // threads, only the system's own calls are safe.
    std::vector<std::string> argumentText;
    argumentText.push_back(program.string());
    argumentText.insert(argumentText.end(), launch.arguments.begin(), launch.arguments.end());
    std::vector<char*> arguments;
    for (std::string& text : argumentText)
    {
        arguments.push_back(text.data());
    }
    arguments.push_back(nullptr);
    std::vector<std::string> variableText;
    for (const auto& [name, value] : variables)
    {
        variableText.push_back(name + "=" + value);
    }
    std::vector<char*> environment;
    for (std::string& text : variableText)
    {
        environment.push_back(text.data());
    }
    environment.push_back(nullptr);
    const std::string programText = program.string();
    const std::string directory = launch.directory.string();

    int in[2] = {-1, -1};
    int out[2] = {-1, -1};
    int err[2] = {-1, -1};
    int report[2] = {-1, -1};
    int wake[2] = {-1, -1};
    const auto closeAll = [&]() {
        for (int* pair : {in, out, err, report, wake})
        {
            closeDescriptor(pair[0]);
            closeDescriptor(pair[1]);
        }
    };
    if (pipe(in) != 0 || pipe(out) != 0 || pipe(err) != 0 || pipe(report) != 0 || pipe(wake) != 0)
    {
        error = std::string("Could not make the pipes to \"") + launch.program + "\": " + std::strerror(errno);
        closeAll();
        return false;
    }
    for (int* pair : {in, out, err, report, wake})
    {
        setCloseOnExec(pair[0]);
        setCloseOnExec(pair[1]);
    }

    const pid_t child = fork();
    if (child < 0)
    {
        error = std::string("Could not start \"") + launch.program + "\": " + std::strerror(errno);
        closeAll();
        return false;
    }
    if (child == 0)
    {
        // A group of its own, so that kill reaches what it starts as well.
        setpgid(0, 0);
        signal(SIGPIPE, SIG_DFL);
        int failed = 0;
        if (dup2(in[0], STDIN_FILENO) < 0 || dup2(out[1], STDOUT_FILENO) < 0 || dup2(err[1], STDERR_FILENO) < 0)
        {
            failed = errno;
        }
        else if (!directory.empty() && chdir(directory.c_str()) != 0)
        {
            failed = errno;
        }
        else
        {
            execve(programText.c_str(), arguments.data(), environment.data());
            failed = errno;
        }
        // The report pipe closes by itself when the program starts; this is the other case.
        const ssize_t wrote = ::write(report[1], &failed, sizeof(failed));
        (void)wrote;
        _exit(127);
    }

    setpgid(child, child);
    closeDescriptor(in[0]);
    closeDescriptor(out[1]);
    closeDescriptor(err[1]);
    closeDescriptor(report[1]);
    int failed = 0;
    ssize_t got = 0;
    do
    {
        got = ::read(report[0], &failed, sizeof(failed));
    } while (got < 0 && errno == EINTR);
    closeDescriptor(report[0]);
    if (got == static_cast<ssize_t>(sizeof(failed)))
    {
        int status = 0;
        while (waitpid(child, &status, 0) < 0 && errno == EINTR)
        {
        }
        error = std::string("Could not start \"") + launch.program + "\": " + std::strerror(failed);
        closeAll();
        return false;
    }

    // A write to a program that does not read must be able to give up when kill is called.
    setNonBlocking(in[1]);
    m_pid = child;
    m_input = in[1];
    m_output = out[0];
    m_error = err[0];
    m_wake[0] = wake[0];
    m_wake[1] = wake[1];
    m_reaped = false;
    m_groupKilled = false;
    m_exitCode = 0;
    m_killed.store(false);
    m_started = true;
    return true;
}

int AgentProcess::readStream(bool error, char* buffer, int size)
{
    const int fd = error ? m_error : m_output;
    if (fd < 0 || size <= 0)
    {
        return 0;
    }
    for (;;)
    {
        if (m_killed.load())
        {
            return 0;
        }
        pollfd waiting[2] = {{fd, POLLIN, 0}, {m_wake[0], POLLIN, 0}};
        if (poll(waiting, 2, -1) < 0)
        {
            if (errno == EINTR)
            {
                continue;
            }
            return 0;
        }
        if (waiting[1].revents != 0)
        {
            return 0;
        }
        const ssize_t got = ::read(fd, buffer, static_cast<std::size_t>(size));
        if (got > 0)
        {
            return static_cast<int>(got);
        }
        if (got < 0 && (errno == EINTR || errno == EAGAIN))
        {
            continue;
        }
        return 0;
    }
}

bool AgentProcess::write(const char* data, std::size_t size)
{
    int fd = -1;
    {
        std::lock_guard<std::mutex> lock(m_inputMutex);
        fd = m_input;
    }
    if (fd < 0)
    {
        return false;
    }
    // A program that has gone must not end the editor with SIGPIPE: the signal is held
    // back for this thread while it writes, and the write fails with EPIPE in its place.
    sigset_t pipeSignal;
    sigemptyset(&pipeSignal);
    sigaddset(&pipeSignal, SIGPIPE);
    sigset_t before;
    sigemptyset(&before);
    pthread_sigmask(SIG_BLOCK, &pipeSignal, &before);
    bool whole = true;
    bool broken = false;
    while (size > 0)
    {
        if (m_killed.load())
        {
            whole = false;
            break;
        }
        const ssize_t wrote = ::write(fd, data, size);
        if (wrote > 0)
        {
            data += wrote;
            size -= static_cast<std::size_t>(wrote);
            continue;
        }
        if (wrote < 0 && errno == EINTR)
        {
            continue;
        }
        if (wrote < 0 && (errno == EAGAIN || errno == EWOULDBLOCK))
        {
            pollfd waiting[2] = {{fd, POLLOUT, 0}, {m_wake[0], POLLIN, 0}};
            if (poll(waiting, 2, -1) < 0 && errno != EINTR)
            {
                whole = false;
                break;
            }
            if (waiting[1].revents != 0)
            {
                whole = false;
                break;
            }
            continue;
        }
        broken = wrote < 0 && errno == EPIPE;
        whole = false;
        break;
    }
    if (!sigismember(&before, SIGPIPE))
    {
        // The signal the failed write left waiting is taken before it is let through again.
        if (broken)
        {
            sigset_t pending;
            sigemptyset(&pending);
            if (sigpending(&pending) == 0 && sigismember(&pending, SIGPIPE))
            {
                int taken = 0;
                sigwait(&pipeSignal, &taken);
            }
        }
        pthread_sigmask(SIG_SETMASK, &before, nullptr);
    }
    return whole;
}

void AgentProcess::closeInput()
{
    std::lock_guard<std::mutex> lock(m_inputMutex);
    closeDescriptor(m_input);
}

bool AgentProcess::exited(int& exitCode)
{
    if (!m_started)
    {
        return false;
    }
    if (!m_reaped)
    {
        int status = 0;
        pid_t got = 0;
        do
        {
            got = waitpid(m_pid, &status, WNOHANG);
        } while (got < 0 && errno == EINTR);
        if (got == m_pid)
        {
            m_reaped = true;
            if (WIFEXITED(status))
            {
                m_exitCode = WEXITSTATUS(status);
            }
            else
            {
                m_exitCode = 128 + (WIFSIGNALED(status) ? WTERMSIG(status) : 0);
            }
        }
        else if (got < 0)
        {
            m_reaped = true;
            m_exitCode = -1;
        }
    }
    exitCode = m_exitCode;
    return m_reaped;
}

void AgentProcess::kill()
{
    if (!m_started)
    {
        return;
    }
    m_killed.store(true);
    // Once: the group's number is the program's, and it is free for another to take when
    // the last of the group is gone.
    if (!m_groupKilled)
    {
        m_groupKilled = true;
        ::kill(-m_pid, SIGKILL);
        if (!m_reaped)
        {
            ::kill(m_pid, SIGKILL);
        }
    }
    const char byte = 1;
    const ssize_t wrote = ::write(m_wake[1], &byte, 1);
    (void)wrote;
}

void AgentProcess::close()
{
    if (m_started)
    {
        kill();
        while (!m_reaped)
        {
            int status = 0;
            const pid_t got = waitpid(m_pid, &status, 0);
            if (got == m_pid || (got < 0 && errno != EINTR))
            {
                m_reaped = true;
            }
        }
    }
    closeInput();
    closeDescriptor(m_output);
    closeDescriptor(m_error);
    closeDescriptor(m_wake[0]);
    closeDescriptor(m_wake[1]);
    m_pid = -1;
    m_killed.store(false);
    m_started = false;
}

#endif
