#include "BehaviourModule.h"
#include "SelfExecutable.h"

#include "MostlyHarmless/Paths.h"

#include <cctype>
#include <cstdint>
#include <cstring>
#include <fstream>
#include <sstream>
#include <vector>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#elif defined(__linux__) || defined(__APPLE__)
#include <chrono>
#include <dlfcn.h>
#include <fcntl.h>
#include <sys/wait.h>
#include <thread>
#include <unistd.h>
#endif

namespace
{

// The names that differ between the platforms: cmake itself, the behaviours library a project
// builds, and the engine's build presets (CMakePresets.json).
#if defined(__APPLE__)
const wchar_t* const kCmake = L"cmake";
const char* const kBehaviourLibrary = "libGameBehaviours.dylib";
const char* const kBehaviourLibraryDebug = "libGameBehavioursd.dylib";
const char* const kBehaviourCopyPrefix = "libGameBehaviours-";
const char* const kBehaviourCopySuffix = ".dylib";
const wchar_t* const kEnginePresetPrefix = L"mac-";
#elif defined(__linux__)
const wchar_t* const kCmake = L"cmake";
const char* const kBehaviourLibrary = "libGameBehaviours.so";
const char* const kBehaviourLibraryDebug = "libGameBehavioursd.so";
const char* const kBehaviourCopyPrefix = "libGameBehaviours-";
const char* const kBehaviourCopySuffix = ".so";
const wchar_t* const kEnginePresetPrefix = L"linux-";
#else
const wchar_t* const kCmake = L"cmake.exe";
const char* const kBehaviourLibrary = "GameBehaviours.dll";
const char* const kBehaviourLibraryDebug = "GameBehavioursd.dll";
const char* const kBehaviourCopyPrefix = "GameBehaviours-";
const char* const kBehaviourCopySuffix = ".dll";
const wchar_t* const kEnginePresetPrefix = L"";
#endif

// What a project's behaviours link of the engine: when it is missing, the engine library is
// built before them.
std::filesystem::path engineLinkFile(const std::filesystem::path& repoRoot, const wchar_t* config)
{
#if defined(__APPLE__)
    return repoRoot / "build" / "bin" / config / "libMostlyHarmless.dylib";
#elif defined(__linux__)
    return repoRoot / "build" / "bin" / config / "libMostlyHarmless.so";
#else
    return repoRoot / "build" / "lib" / config / "MostlyHarmless.lib";
#endif
}

std::filesystem::path executableDir()
{
    return BehaviourModule::editorExecutableDirectory();
}

std::string tailText(const std::filesystem::path& path)
{
    std::ifstream in(path);
    if (!in)
    {
        return {};
    }
    std::stringstream buffer;
    buffer << in.rdbuf();
    std::string text = buffer.str();
    constexpr std::size_t kMax = 280;
    if (text.size() > kMax)
    {
        text.erase(0, text.size() - kMax);
    }
    for (char& c : text)
    {
        if (c == '\r' || c == '\n' || c == '\t')
        {
            c = ' ';
        }
    }
    return text;
}

std::wstring forwardSlashes(const std::filesystem::path& path)
{
    std::wstring text = path.lexically_normal().wstring();
    for (wchar_t& c : text)
    {
        if (c == L'\\')
        {
            c = L'/';
        }
    }
    return text;
}

void releasePdb(const std::filesystem::path& pdb)
{
    std::filesystem::path bak = pdb;
    bak += ".bak";
    std::error_code ec;
    std::filesystem::remove(bak, ec);
    std::filesystem::rename(pdb, bak, ec);
}

bool cacheValue(const std::filesystem::path& cache, const char* key, std::string& value)
{
    std::ifstream in(cache);
    if (!in)
    {
        return false;
    }
    const std::string prefix = std::string(key) + "=";
    std::string line;
    while (std::getline(in, line))
    {
        if (line.size() >= prefix.size() && line.compare(0, prefix.size(), prefix) == 0)
        {
            value = line.substr(prefix.size());
            while (!value.empty() && (value.back() == '\r' || value.back() == ' '))
            {
                value.pop_back();
            }
            return !value.empty();
        }
    }
    return false;
}

bool readEngineGenerator(
    const std::filesystem::path& repoRoot, std::string& generator, std::string& platform)
{
    generator.clear();
    platform.clear();
    const std::filesystem::path cache = repoRoot / "build" / "CMakeCache.txt";
    if (!cacheValue(cache, "CMAKE_GENERATOR:INTERNAL", generator))
    {
        return false;
    }
    cacheValue(cache, "CMAKE_GENERATOR_PLATFORM:INTERNAL", platform);
    return generator.find('"') == std::string::npos && platform.find('"') == std::string::npos;
}

bool buildToken(const char* text)
{
    if (!text || text[0] == '\0')
    {
        return false;
    }
    for (const char* cursor = text; *cursor != '\0'; ++cursor)
    {
        const unsigned char c = static_cast<unsigned char>(*cursor);
        if (std::isalnum(c) == 0 && c != '_')
        {
            return false;
        }
    }
    return true;
}

std::wstring widenToken(const char* text)
{
    std::wstring wide;
    for (const char* cursor = text; *cursor != '\0'; ++cursor)
    {
        wide.push_back(static_cast<wchar_t>(*cursor));
    }
    return wide;
}

#ifdef _WIN32
// cmd.exe splits "Visual Studio 18 2026" on spaces. CreateProcess quotes each argument itself.
void appendCommandArg(std::wstring& command, const std::wstring& arg)
{
    if (!command.empty())
    {
        command.push_back(L' ');
    }
    if (arg.find_first_of(L" \t\"") == std::wstring::npos && !arg.empty())
    {
        command += arg;
        return;
    }
    command.push_back(L'"');
    std::size_t slashes = 0;
    for (const wchar_t c : arg)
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

bool launchLogged(
    const std::wstring& command,
    const std::filesystem::path& logPath,
    const std::filesystem::path& cwd,
    bool append,
    void*& outProcess,
    std::string& error)
{
    SECURITY_ATTRIBUTES security{};
    security.nLength = sizeof(security);
    security.bInheritHandle = TRUE;
    HANDLE log = CreateFileW(
        logPath.wstring().c_str(),
        append ? FILE_APPEND_DATA : GENERIC_WRITE,
        FILE_SHARE_READ,
        &security,
        append ? OPEN_ALWAYS : CREATE_ALWAYS,
        FILE_ATTRIBUTE_NORMAL,
        nullptr);
    if (log == INVALID_HANDLE_VALUE)
    {
        error = "Could not open the behaviour build log";
        return false;
    }
    std::vector<wchar_t> commandBuffer(command.begin(), command.end());
    commandBuffer.push_back(L'\0');
    STARTUPINFOW startup{};
    startup.cb = sizeof(startup);
    startup.dwFlags = STARTF_USESTDHANDLES;
    startup.hStdOutput = log;
    startup.hStdError = log;
    PROCESS_INFORMATION process{};
    const BOOL started = CreateProcessW(
        nullptr,
        commandBuffer.data(),
        nullptr,
        nullptr,
        TRUE,
        CREATE_NO_WINDOW,
        nullptr,
        cwd.wstring().c_str(),
        &startup,
        &process);
    CloseHandle(log);
    if (!started)
    {
        error = "Could not start cmake. It needs to be on PATH.";
        return false;
    }
    CloseHandle(process.hThread);
    outProcess = process.hProcess;
    return true;
}
#elif defined(__linux__) || defined(__APPLE__)
// A command is kept as its arguments with this between them: none is ever split or quoted.
constexpr wchar_t kArgSeparator = L'\x1f';

void appendCommandArg(std::wstring& command, const std::wstring& arg)
{
    if (!command.empty())
    {
        command.push_back(kArgSeparator);
    }
    command += arg;
}

// Starts the command with its output in the log. outProcess holds the child's process id.
bool launchLogged(
    const std::wstring& command,
    const std::filesystem::path& logPath,
    const std::filesystem::path& cwd,
    bool append,
    void*& outProcess,
    std::string& error)
{
    std::vector<std::string> args;
    {
        std::wstring current;
        for (const wchar_t c : command)
        {
            if (c == kArgSeparator)
            {
                args.push_back(std::filesystem::path(current).string());
                current.clear();
            }
            else
            {
                current.push_back(c);
            }
        }
        args.push_back(std::filesystem::path(current).string());
    }
    std::vector<char*> argv;
    for (std::string& arg : args)
    {
        argv.push_back(arg.data());
    }
    argv.push_back(nullptr);
    const int log = open(logPath.c_str(), O_WRONLY | O_CREAT | (append ? O_APPEND : O_TRUNC), 0644);
    if (log < 0)
    {
        error = "Could not open the behaviour build log";
        return false;
    }
    const pid_t child = fork();
    if (child < 0)
    {
        close(log);
        error = "Could not start cmake. It needs to be on PATH.";
        return false;
    }
    if (child == 0)
    {
        const int nul = open("/dev/null", O_RDONLY);
        if (nul >= 0)
        {
            dup2(nul, STDIN_FILENO);
        }
        dup2(log, STDOUT_FILENO);
        dup2(log, STDERR_FILENO);
        if (chdir(cwd.c_str()) != 0)
        {
            _exit(126);
        }
        execvp(argv[0], argv.data());
        // cmake is not on PATH: the exit code tells the editor, and the log says why.
        const char* message = "Could not start cmake. It needs to be on PATH.\n";
        const ssize_t wrote = write(STDERR_FILENO, message, std::strlen(message));
        (void)wrote;
        _exit(127);
    }
    close(log);
    outProcess = reinterpret_cast<void*>(static_cast<std::intptr_t>(child));
    return true;
}
#endif

} // namespace

std::filesystem::path BehaviourModule::editorExecutableDirectory()
{
#ifdef _WIN32
    wchar_t buffer[MAX_PATH]{};
    const DWORD length = GetModuleFileNameW(nullptr, buffer, MAX_PATH);
    if (length == 0 || length >= MAX_PATH)
    {
        return {};
    }
    return std::filesystem::path(buffer).parent_path();
#elif defined(__linux__) || defined(__APPLE__)
    std::error_code ec;
    const std::filesystem::path self = selfExecutable(ec);
    if (ec || self.empty())
    {
        return {};
    }
    return self.parent_path();
#else
    return {};
#endif
}

BehaviourModule::~BehaviourModule()
{
    shutdown();
}

std::filesystem::path BehaviourModule::builtDll() const
{
    const char* config = m_preset == "release" ? "Release" : "Debug";
    const std::filesystem::path dir = m_projectDir / "Behaviours" / "build" / "bin" / config;
    const std::filesystem::path plain = dir / kBehaviourLibrary;
    std::error_code ec;
    if (std::filesystem::is_regular_file(plain, ec))
    {
        return plain;
    }
    const std::filesystem::path debugName = dir / kBehaviourLibraryDebug;
    if (std::filesystem::is_regular_file(debugName, ec))
    {
        return debugName;
    }
    return plain;
}

void BehaviourModule::watchProject(const std::filesystem::path& projectDir, const char* preset)
{
    m_projectDir = projectDir;
    m_preset = preset && preset[0] != '\0' ? preset : kEditorBehaviourPreset;
    m_built = builtDll();
}

bool BehaviourModule::hasBuiltDll() const
{
    std::error_code ec;
    return std::filesystem::is_regular_file(builtDll(), ec) && !ec;
}

bool BehaviourModule::loadCopy(
    const std::filesystem::path& built,
    void*& outModule,
    std::filesystem::path& outCopy,
    std::string& error)
{
    outModule = nullptr;
    outCopy.clear();
#if defined(_WIN32) || defined(__linux__) || defined(__APPLE__)
    std::error_code ec;
    if (!std::filesystem::is_regular_file(built, ec))
    {
        error = "Behaviour DLL was not built: " + built.string();
        return false;
    }
    // A folder for this editor alone: every open editor counts its copies from 1, and one
    // cannot write over the library another has loaded.
    const std::filesystem::path hot = executableDir() / "behaviour-hot";
    const std::filesystem::path dir = mh::processFolder(hot);
    if (dir.empty())
    {
        error = "Could not create a folder under " + hot.string();
        return false;
    }
    ++m_generation;
    const std::filesystem::path copy =
        dir / (kBehaviourCopyPrefix + std::to_string(m_generation) + kBehaviourCopySuffix);
    std::filesystem::copy_file(built, copy, std::filesystem::copy_options::overwrite_existing, ec);
    if (ec)
    {
        error = "Could not copy behaviour DLL: " + ec.message();
        return false;
    }
#if defined(_WIN32)
    HMODULE module = LoadLibraryW(copy.wstring().c_str());
    if (!module)
    {
        error = "LoadLibrary failed for " + copy.filename().string();
        std::filesystem::remove(copy, ec);
        return false;
    }
#else
    // RTLD_LOCAL: the copy staged by a reload must not have its symbols answered by the one in use.
    void* module = dlopen(copy.c_str(), RTLD_NOW | RTLD_LOCAL);
    if (!module)
    {
        const char* why = dlerror();
        error = "dlopen failed for " + copy.filename().string() + (why ? std::string(": ") + why : std::string());
        std::filesystem::remove(copy, ec);
        return false;
    }
#endif
    outModule = module;
    outCopy = copy;
    return true;
#else
    (void)built;
    error = "Behaviour reload is only implemented on Windows";
    return false;
#endif
}

bool BehaviourModule::registerModule(void* module, std::string& error)
{
#ifdef _WIN32
    if (!module)
    {
        error = "Behaviour DLL is not loaded";
        return false;
    }
    using RegisterFn = void (*)();
    auto* fn = reinterpret_cast<RegisterFn>(GetProcAddress(static_cast<HMODULE>(module), "registerGameBehaviours"));
    if (!fn)
    {
        error = "GameBehaviours.dll does not export registerGameBehaviours";
        return false;
    }
    fn();
    return true;
#elif defined(__linux__) || defined(__APPLE__)
    if (!module)
    {
        error = "Behaviour library is not loaded";
        return false;
    }
    using RegisterFn = void (*)();
    auto* fn = reinterpret_cast<RegisterFn>(dlsym(module, "registerGameBehaviours"));
    if (!fn)
    {
        error = std::string(kBehaviourLibrary) + " does not export registerGameBehaviours";
        return false;
    }
    fn();
    return true;
#else
    (void)module;
    error = "Behaviour reload is only implemented on Windows";
    return false;
#endif
}

bool BehaviourModule::load(const std::filesystem::path& projectDir, std::string& error)
{
    if (m_module)
    {
        return true;
    }
    watchProject(projectDir, kEditorBehaviourPreset);
    if (!loadCopy(m_built, m_module, m_loadedCopy, error))
    {
        return false;
    }
    if (!registerModule(m_module, error))
    {
        shutdown();
        return false;
    }
    return true;
}

bool BehaviourModule::startCompile(
    const std::filesystem::path& repoRoot,
    const std::filesystem::path& projectDir,
    std::string& error,
    const char* preset,
    const char* target)
{
    if (m_process)
    {
        error = "Behaviours are already compiling";
        return false;
    }
    const bool engineTarget = target != nullptr && std::strcmp(target, "Game") == 0;
    if (engineTarget)
    {
        if (repoRoot.empty() || !std::filesystem::is_regular_file(repoRoot / "CMakePresets.json"))
        {
            error = "Could not find CMakePresets.json to build the game";
            return false;
        }
    }
    std::error_code ec;
    if (projectDir.empty() || !std::filesystem::is_regular_file(projectDir / "Behaviours" / "sources.cmake", ec) ||
        !std::filesystem::is_regular_file(projectDir / "Behaviours" / "CMakeLists.txt", ec))
    {
        error = "The project has no Behaviours/sources.cmake";
        return false;
    }
#if defined(_WIN32) || defined(__linux__) || defined(__APPLE__)
    const std::wstring project = forwardSlashes(projectDir);
    const std::wstring engine = forwardSlashes(repoRoot);
    if (project.empty() || project.find(L'"') != std::wstring::npos || engine.find(L'"') != std::wstring::npos)
    {
        error = "Project path cannot be passed to cmake";
        return false;
    }
    if (!buildToken(preset) || !buildToken(target))
    {
        error = "Could not start the game build";
        return false;
    }
    m_repoRoot = repoRoot;
    m_engineTarget = engineTarget;
    m_nextCommand.clear();
    m_afterNext.clear();
    watchProject(projectDir, preset);
    const wchar_t* config = m_preset == "release" ? L"Release" : L"Debug";
    if (engineTarget)
    {
        if (m_preset == "release")
        {
            releasePdb(repoRoot / "build" / "bin" / "Release" / "MostlyHarmless.pdb");
        }
        else
        {
            releasePdb(repoRoot / "build" / "bin" / "Debug" / "MostlyHarmless.pdb");
            releasePdb(repoRoot / "build" / "bin" / "Game" / "Debug" / "Game.pdb");
        }
    }
    else
    {
        releasePdb(m_projectDir / "Behaviours" / "build" / "bin" / config / "GameBehaviours.pdb");
        if (!std::filesystem::is_regular_file(repoRoot / "build" / "mh-behaviour-host.cmake", ec))
        {
            error = "Build the engine before compiling behaviours";
            return false;
        }
    }
    std::string generator;
    std::string platform;
    if (!engineTarget && !readEngineGenerator(repoRoot, generator, platform))
    {
        error = "Build the engine before compiling behaviours";
        return false;
    }
    m_log = std::filesystem::temp_directory_path() / "mh-behaviours-build.log";
    const std::wstring presetWide = kEnginePresetPrefix + widenToken(preset);
    std::wstring command;
    if (engineTarget)
    {
        appendCommandArg(command, kCmake);
        appendCommandArg(command, L"--build");
        appendCommandArg(command, L"--preset");
        appendCommandArg(command, presetWide);
        appendCommandArg(command, L"--target");
        appendCommandArg(command, L"Game");
    }
    else
    {
        const std::wstring generatorWide(generator.begin(), generator.end());
        const std::wstring platformWide(platform.begin(), platform.end());
        const std::wstring source = project + L"/Behaviours";
        const std::wstring binary = source + L"/build";
        appendCommandArg(command, kCmake);
        appendCommandArg(command, L"-S");
        appendCommandArg(command, source);
        appendCommandArg(command, L"-B");
        appendCommandArg(command, binary);
        appendCommandArg(command, L"-G");
        appendCommandArg(command, generatorWide);
        if (!platformWide.empty())
        {
            appendCommandArg(command, L"-A");
            appendCommandArg(command, platformWide);
        }
        appendCommandArg(command, L"-DMH_ENGINE_DIR=" + engine);
        appendCommandArg(command, L"-DMH_ENGINE_BUILD=" + engine + L"/build");
        appendCommandArg(m_nextCommand, kCmake);
        appendCommandArg(m_nextCommand, L"--build");
        appendCommandArg(m_nextCommand, binary);
        appendCommandArg(m_nextCommand, L"--config");
        appendCommandArg(m_nextCommand, config);
        appendCommandArg(m_nextCommand, L"--target");
        appendCommandArg(m_nextCommand, L"GameBehaviours");
        // Release behaviours link build/lib/Release/MostlyHarmless.lib. A Debug-only
        // tree does not have it, so build that DLL before the behaviour link.
        const std::filesystem::path implib = engineLinkFile(repoRoot, config);
        if (!std::filesystem::is_regular_file(implib, ec))
        {
            releasePdb(repoRoot / "build" / "bin" / config / "MostlyHarmless.pdb");
            m_afterNext = m_nextCommand;
            m_nextCommand.clear();
            appendCommandArg(m_nextCommand, kCmake);
            appendCommandArg(m_nextCommand, L"--build");
            appendCommandArg(m_nextCommand, L"--preset");
            appendCommandArg(m_nextCommand, presetWide);
            appendCommandArg(m_nextCommand, L"--target");
            appendCommandArg(m_nextCommand, L"MostlyHarmless");
        }
    }
    if (!launchLogged(command, m_log, repoRoot, false, m_process, error))
    {
        m_nextCommand.clear();
        m_afterNext.clear();
        return false;
    }
    m_compileOk = false;
    return true;
#else
    (void)repoRoot;
    (void)projectDir;
    (void)engineTarget;
    error = "Behaviour reload is only implemented on Windows";
    return false;
#endif
}

bool BehaviourModule::compileNow(
    const std::filesystem::path& repoRoot,
    const std::filesystem::path& projectDir,
    std::string& error)
{
    if (!startCompile(repoRoot, projectDir, error))
    {
        return false;
    }
#ifdef _WIN32
    for (;;)
    {
        WaitForSingleObject(static_cast<HANDLE>(m_process), INFINITE);
        std::string detail;
        const CompileEvent event = poll(detail);
        if (event == CompileEvent::Running)
        {
            continue;
        }
        if (event != CompileEvent::Succeeded)
        {
            error = detail.empty() ? "Behaviour compile failed" : detail;
            return false;
        }
        return true;
    }
#elif defined(__linux__) || defined(__APPLE__)
    for (;;)
    {
        std::string detail;
        const CompileEvent event = poll(detail);
        if (event == CompileEvent::Running)
        {
            std::this_thread::sleep_for(std::chrono::milliseconds(20));
            continue;
        }
        if (event != CompileEvent::Succeeded)
        {
            error = detail.empty() ? "Behaviour compile failed" : detail;
            return false;
        }
        return true;
    }
#else
    error = "Behaviour reload is only implemented on Windows";
    return false;
#endif
}

BehaviourModule::CompileEvent BehaviourModule::poll(std::string& detail)
{
    detail.clear();
    if (!m_process)
    {
        return CompileEvent::Idle;
    }
#if defined(_WIN32) || defined(__linux__) || defined(__APPLE__)
#if defined(_WIN32)
    if (WaitForSingleObject(static_cast<HANDLE>(m_process), 0) == WAIT_TIMEOUT)
    {
        return CompileEvent::Running;
    }
    DWORD code = 1;
    GetExitCodeProcess(static_cast<HANDLE>(m_process), &code);
    CloseHandle(static_cast<HANDLE>(m_process));
#else
    const pid_t child = static_cast<pid_t>(reinterpret_cast<std::intptr_t>(m_process));
    int status = 0;
    const pid_t waited = waitpid(child, &status, WNOHANG);
    if (waited == 0)
    {
        return CompileEvent::Running;
    }
    const int code = (waited == child && WIFEXITED(status)) ? WEXITSTATUS(status) : 1;
#endif
    m_process = nullptr;
    m_compileOk = (code == 0);
    if (!m_compileOk)
    {
        m_nextCommand.clear();
        m_afterNext.clear();
        const std::string tail = tailText(m_log);
        detail = tail.empty() ? "Behaviour compile failed" : tail;
        return CompileEvent::Failed;
    }
    if (!m_nextCommand.empty())
    {
        const std::wstring next = m_nextCommand;
        m_nextCommand = m_afterNext;
        m_afterNext.clear();
        std::string launchError;
        if (!launchLogged(next, m_log, m_repoRoot, true, m_process, launchError))
        {
            detail = launchError.empty() ? "Could not start cmake. It needs to be on PATH." : launchError;
            return CompileEvent::Failed;
        }
        return CompileEvent::Running;
    }
    if (m_compileOk)
    {
        std::error_code ec;
        if (m_engineTarget)
        {
            std::filesystem::remove(m_repoRoot / "build" / "bin" / "Debug" / "MostlyHarmless.pdb.bak", ec);
            std::filesystem::remove(m_repoRoot / "build" / "bin" / "Game" / "Debug" / "Game.pdb.bak", ec);
            std::filesystem::remove(m_repoRoot / "build" / "bin" / "Release" / "MostlyHarmless.pdb.bak", ec);
        }
        else
        {
            const char* config = m_preset == "release" ? "Release" : "Debug";
            std::filesystem::remove(
                m_projectDir / "Behaviours" / "build" / "bin" / config / "GameBehaviours.pdb.bak", ec);
            std::filesystem::remove(m_repoRoot / "build" / "bin" / config / "MostlyHarmless.pdb.bak", ec);
        }
    }
    detail = "Behaviours compiled";
    return CompileEvent::Succeeded;
#else
    return CompileEvent::Idle;
#endif
}

bool BehaviourModule::stageReload(std::string& error)
{
    if (m_staged)
    {
        return true;
    }
    return loadCopy(m_built, m_staged, m_stagedCopy, error);
}

bool BehaviourModule::commitReload(std::string& error)
{
    if (!m_staged)
    {
        error = "No behaviour DLL is staged";
        return false;
    }
#if defined(_WIN32) || defined(__linux__) || defined(__APPLE__)
    if (m_module)
    {
#if defined(_WIN32)
        FreeLibrary(static_cast<HMODULE>(m_module));
#else
        dlclose(m_module);
#endif
        m_module = nullptr;
    }
    std::error_code ec;
    if (!m_loadedCopy.empty())
    {
        std::filesystem::remove(m_loadedCopy, ec);
    }
    m_module = m_staged;
    m_loadedCopy = m_stagedCopy;
    m_staged = nullptr;
    m_stagedCopy.clear();
    if (!registerModule(m_module, error))
    {
        return false;
    }
    return true;
#else
    error = "Behaviour reload is only implemented on Windows";
    return false;
#endif
}

void BehaviourModule::shutdown()
{
#ifdef _WIN32
    m_nextCommand.clear();
    m_afterNext.clear();
    if (m_process)
    {
        CloseHandle(static_cast<HANDLE>(m_process));
        m_process = nullptr;
    }
    if (m_staged)
    {
        FreeLibrary(static_cast<HMODULE>(m_staged));
        m_staged = nullptr;
    }
    if (m_module)
    {
        FreeLibrary(static_cast<HMODULE>(m_module));
        m_module = nullptr;
    }
#elif defined(__linux__) || defined(__APPLE__)
    m_nextCommand.clear();
    m_afterNext.clear();
    // A build still running is left to finish on its own; init collects it.
    m_process = nullptr;
    if (m_staged)
    {
        dlclose(m_staged);
        m_staged = nullptr;
    }
    if (m_module)
    {
        dlclose(m_module);
        m_module = nullptr;
    }
#endif
    std::error_code ec;
    // This editor's own folder of copies (mh::processFolder), which goes with them.
    const std::filesystem::path own = !m_loadedCopy.empty() ? m_loadedCopy.parent_path() : m_stagedCopy.parent_path();
    if (!m_loadedCopy.empty())
    {
        std::filesystem::remove(m_loadedCopy, ec);
        m_loadedCopy.clear();
    }
    if (!m_stagedCopy.empty())
    {
        std::filesystem::remove(m_stagedCopy, ec);
        m_stagedCopy.clear();
    }
    if (!own.empty())
    {
        // Only when nothing is left in it.
        std::filesystem::remove(own, ec);
    }
}
