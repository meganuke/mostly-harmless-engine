#include "Editor.h"

#include "BehaviourModule.h"
#include "GameBuild.h"
#include "LocalPort.h"
#include "NativeDialog.h"
#include "ProjectFolder.h"
#include "ProjectStartWindow.h"
#include "TextureCompress.h"

#include "MostlyHarmless/Log.h"
#include "MostlyHarmless/Paths.h"

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <dbghelp.h>
#include <shellapi.h>
#include <shlobj.h>
#else
#include <SDL.h>

#include <chrono>
#include <csignal>
#include <cstdlib>
#include <thread>
#if defined(__APPLE__)
#include <unistd.h>
#endif
#endif

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cwchar>
#include <filesystem>
#include <string>
#include <system_error>
#include <vector>

namespace
{

#ifndef _WIN32
// main's own arguments. Windows reads its command line as wide text instead.
int g_argc = 0;
char** g_argv = nullptr;
#endif

bool parseMcpPort(const std::wstring& text, unsigned short& port)
{
    if (text.empty())
    {
        return false;
    }
    wchar_t* end = nullptr;
    const long value = std::wcstol(text.c_str(), &end, 10);
    if (!end || *end != L'\0' || value < 1 || value > 65535)
    {
        return false;
    }
    port = static_cast<unsigned short>(value);
    return true;
}

unsigned short portFromEnvironment()
{
#ifdef _WIN32
    wchar_t buffer[8]{};
    const DWORD length = GetEnvironmentVariableW(L"MH_EDITOR_PORT", buffer, 8);
    if (length == 0)
    {
        return 0;
    }
    unsigned short port = 0;
    if (length >= 8 || !parseMcpPort(buffer, port))
    {
        mh::logError("MH_EDITOR_PORT needs a number from 1 to 65535");
        return 0;
    }
    return port;
#else
    const char* text = std::getenv("MH_EDITOR_PORT");
    if (!text || text[0] == '\0')
    {
        return 0;
    }
    unsigned short port = 0;
    const std::string narrow = text;
    if (!parseMcpPort(std::wstring(narrow.begin(), narrow.end()), port))
    {
        mh::logError("MH_EDITOR_PORT needs a number from 1 to 65535");
        return 0;
    }
    return port;
#endif
}

// The folder that holds CMakePresets.json and Game/, above this Editor.exe: the checkout, or
// the base folder of a distribution. Empty when not found.
std::filesystem::path engineRootAboveEditor()
{
    std::filesystem::path dir = BehaviourModule::editorExecutableDirectory();
    std::error_code ec;
    for (int i = 0; i < 8 && !dir.empty(); ++i)
    {
        if (std::filesystem::is_regular_file(dir / "CMakePresets.json", ec) &&
            std::filesystem::is_regular_file(dir / "Game" / "CMakeLists.txt", ec))
        {
            return dir;
        }
        const std::filesystem::path parent = dir.parent_path();
        if (parent == dir)
        {
            break;
        }
        dir = parent;
    }
    return {};
}

// The user's Documents folder, or nothing when the system does not say where it is.
std::filesystem::path documentsFolder()
{
    std::filesystem::path documents;
#ifdef _WIN32
    PWSTR documentsText = nullptr;
    if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_Documents, KF_FLAG_CREATE, nullptr, &documentsText)) && documentsText)
    {
        documents = documentsText;
    }
    CoTaskMemFree(documentsText);
#else
    // The desktop's Documents folder when it says where that is, or Documents in the home folder.
    if (const char* named = std::getenv("XDG_DOCUMENTS_DIR"); named && named[0] == '/')
    {
        documents = named;
    }
    else if (const char* home = std::getenv("HOME"); home && home[0] == '/')
    {
        documents = std::filesystem::path(home) / "Documents";
    }
#endif
    return documents;
}

// For when the start window cannot be shown, no project was open the last time and there is
// none beside the editor. The editor cannot open without a project, so it makes
// Documents/MostlyHarmless/FirstProject (or opens it, when it is there from an earlier time)
// and starts on it.
void openFirstProject()
{
    std::error_code ec;
    if (std::filesystem::is_regular_file(mh::contentDir() / "scene.json", ec))
    {
        return;
    }
    const std::filesystem::path documents = documentsFolder();
    if (documents.empty())
    {
        mh::logError("No project to open, and the Documents folder was not found to make one in");
        return;
    }
    const std::filesystem::path parent = documents / "MostlyHarmless";
    const std::filesystem::path root = parent / "FirstProject";
    if (mh::tryUseProjectDirectory(root))
    {
        mh::logInfo("No project was open before; opening %s", mh::pathToUtf8(root).c_str());
        return;
    }
    std::filesystem::create_directories(parent, ec);
    const std::filesystem::path engineRoot = engineRootAboveEditor();
    const std::filesystem::path inputTemplate =
        engineRoot.empty() ? std::filesystem::path() : engineRoot / "Content" / "input.json";
    std::filesystem::path made;
    std::string error;
    if (!createProjectFolder(parent, "FirstProject", made, error, inputTemplate))
    {
        mh::logError("No project to open, and could not make %s: %s", mh::pathToUtf8(root).c_str(), error.c_str());
        return;
    }
    if (!mh::tryUseProjectDirectory(made))
    {
        mh::logError("No project to open, and the one made in %s could not be opened", mh::pathToUtf8(made).c_str());
        return;
    }
    mh::logInfo("No project was open before; made %s to start on", mh::pathToUtf8(made).c_str());
}

// No project was named on the command line: the start window asks which (ProjectStart), with
// the user's recent projects, those beside them, a new one and any folder. flagPort is the
// port --mcp-port gave, which whatever project is chosen would be opened on, or 0. Opened
// leaves the chosen project as the one the editor reads.
ProjectStartWindowResult chooseStartProject(unsigned short flagPort)
{
    ProjectStartContext context;
    std::filesystem::path last;
    readEditorHub(last, context.recent);
    if (!last.empty() && std::find(context.recent.begin(), context.recent.end(), last) == context.recent.end())
    {
        context.recent.insert(context.recent.begin(), last);
    }
    // The project beside the editor: the sample of a checkout.
    context.sample = mh::contentDir();
    const std::filesystem::path documents = documentsFolder();
    if (!documents.empty())
    {
        context.newProjectFolder = documents / "MostlyHarmless";
    }
    // The port a project would be opened on, as useStartupProject finds it.
    const unsigned short environment = flagPort != 0 ? static_cast<unsigned short>(0) : portFromEnvironment();
    context.portOf = [flagPort, environment](const std::filesystem::path& project) -> unsigned short {
        if (flagPort != 0)
        {
            return flagPort;
        }
        const unsigned short own = projectMcpPort(project);
        if (own != 0)
        {
            return own;
        }
        return environment != 0 ? environment : kDefaultMcpPort;
    };
    context.portTaken = [](unsigned short port) { return localPortTaken(port); };
    context.pickFolder = [](std::filesystem::path& folder) { return pickFolderDialog(folder, L"Open project"); };
    context.createProject = [](const std::filesystem::path& parent, const std::string& name, std::filesystem::path& made,
                               std::string& error) {
        std::error_code ec;
        std::filesystem::create_directories(parent, ec);
        const std::filesystem::path engineRoot = engineRootAboveEditor();
        const std::filesystem::path inputTemplate =
            engineRoot.empty() ? std::filesystem::path() : engineRoot / "Content" / "input.json";
        return createProjectFolder(parent, name, made, error, inputTemplate);
    };
    context.open = [](const std::filesystem::path& folder, std::string& error) {
        if (mh::tryUseProjectDirectory(folder))
        {
            return true;
        }
        error = "That folder holds no project: it needs project.json and scene.json, in it or in its Content folder.";
        return false;
    };
    std::string error;
    const ProjectStartWindowResult result = runProjectStartWindow(context, error);
    if (result == ProjectStartWindowResult::Failed)
    {
        mh::logError("The start window could not be shown (%s)", error.c_str());
    }
    else if (result == ProjectStartWindowResult::Opened)
    {
        mh::logInfo("Project chosen in the start window: %s", mh::pathToUtf8(mh::contentDir()).c_str());
    }
    return result;
}

// leave: the user closed the start window without a project, so no editor is opened.
unsigned long useStartupProject(unsigned short& port, bool& leave)
{
    port = 0;
    leave = false;
    unsigned long waitPid = 0;
    bool sawPortFlag = false;
    bool openedProject = false;
#ifdef _WIN32
    int argc = 0;
    LPWSTR* argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    if (argv)
    {
        for (int i = 1; i < argc; ++i)
        {
            const std::wstring arg = argv[i];
            if (arg == L"--wait-pid")
            {
                if (i + 1 >= argc)
                {
                    mh::logError("--wait-pid needs a process id");
                }
                else
                {
                    wchar_t* end = nullptr;
                    const unsigned long value = std::wcstoul(argv[i + 1], &end, 10);
                    if (!end || *end != L'\0' || value == 0)
                    {
                        mh::logError("--wait-pid needs a process id");
                    }
                    else
                    {
                        waitPid = value;
                    }
                    ++i;
                }
                continue;
            }
            if (arg == L"--mcp-port")
            {
                sawPortFlag = true;
                unsigned short parsed = 0;
                if (i + 1 >= argc || !parseMcpPort(argv[i + 1], parsed))
                {
                    mh::logError("MCP port needs a number from 1 to 65535");
                }
                else
                {
                    port = parsed;
                    ++i;
                }
                continue;
            }
            const std::wstring prefix = L"--mcp-port=";
            if (arg.compare(0, prefix.size(), prefix) == 0)
            {
                sawPortFlag = true;
                unsigned short parsed = 0;
                if (!parseMcpPort(arg.substr(prefix.size()), parsed))
                {
                    mh::logError("MCP port needs a number from 1 to 65535");
                }
                else
                {
                    port = parsed;
                }
                continue;
            }
            if (mh::tryUseProjectDirectory(argv[i]))
            {
                openedProject = true;
            }
            else
            {
                mh::logError("Ignoring project argument; the folder needs project.json and scene.json");
            }
        }
        LocalFree(argv);
    }
#else
    // The same switches, read from UTF-8 arguments.
    for (int i = 1; g_argv && i < g_argc; ++i)
    {
        const std::string narrow = g_argv[i] ? g_argv[i] : "";
        const std::wstring arg(narrow.begin(), narrow.end());
        const auto wideNext = [&]() {
            const std::string next = g_argv[i + 1] ? g_argv[i + 1] : "";
            return std::wstring(next.begin(), next.end());
        };
        if (arg == L"--wait-pid")
        {
            if (i + 1 >= g_argc)
            {
                mh::logError("--wait-pid needs a process id");
            }
            else
            {
                const std::wstring text = wideNext();
                wchar_t* end = nullptr;
                const unsigned long value = std::wcstoul(text.c_str(), &end, 10);
                if (!end || *end != L'\0' || value == 0)
                {
                    mh::logError("--wait-pid needs a process id");
                }
                else
                {
                    waitPid = value;
                }
                ++i;
            }
            continue;
        }
        if (arg == L"--mcp-port")
        {
            sawPortFlag = true;
            unsigned short parsed = 0;
            if (i + 1 >= g_argc || !parseMcpPort(wideNext(), parsed))
            {
                mh::logError("MCP port needs a number from 1 to 65535");
            }
            else
            {
                port = parsed;
                ++i;
            }
            continue;
        }
        const std::wstring prefix = L"--mcp-port=";
        if (arg.compare(0, prefix.size(), prefix) == 0)
        {
            sawPortFlag = true;
            unsigned short parsed = 0;
            if (!parseMcpPort(arg.substr(prefix.size()), parsed))
            {
                mh::logError("MCP port needs a number from 1 to 65535");
            }
            else
            {
                port = parsed;
            }
            continue;
        }
        if (mh::tryUseProjectDirectory(mh::pathFromUtf8(narrow)))
        {
            openedProject = true;
        }
        else
        {
            mh::logError("Ignoring project argument; the folder needs project.json and scene.json");
        }
    }
#endif
    if (!openedProject)
    {
        const ProjectStartWindowResult chosen = chooseStartProject(sawPortFlag ? port : static_cast<unsigned short>(0));
        if (chosen == ProjectStartWindowResult::Closed)
        {
            leave = true;
            return waitPid;
        }
        openedProject = chosen == ProjectStartWindowResult::Opened;
    }
    if (!openedProject)
    {
        // The start window could not be shown: the project that was open the last time.
        std::filesystem::path last;
        std::vector<std::filesystem::path> recent;
        if (readEditorHub(last, recent) && !last.empty())
        {
            openedProject = mh::tryUseProjectDirectory(last);
        }
    }
    if (!openedProject)
    {
        openFirstProject();
    }
    // --mcp-port, then the project's .mcp.json (the port an agent started in the project
    // folder will call), then MH_EDITOR_PORT, then 1313.
    if (!sawPortFlag)
    {
        port = projectMcpPort(mh::contentDir());
        if (port != 0)
        {
            mh::logInfo("MCP port %u from the project's .mcp.json", static_cast<unsigned>(port));
        }
    }
    if (!sawPortFlag && port == 0)
    {
        const unsigned short fromEnv = portFromEnvironment();
        if (fromEnv != 0)
        {
            port = fromEnv;
        }
    }
    if (port == 0)
    {
        port = static_cast<unsigned short>(1313);
    }
    return waitPid;
}

bool previousEditorExited(unsigned long pid)
{
#ifdef _WIN32
    if (pid == 0 || pid == GetCurrentProcessId())
    {
        return true;
    }
    HANDLE process = OpenProcess(SYNCHRONIZE, FALSE, pid);
    if (!process)
    {
        return GetLastError() == ERROR_INVALID_PARAMETER;
    }
    const DWORD result = WaitForSingleObject(process, 60000);
    CloseHandle(process);
    return result == WAIT_OBJECT_0;
#else
    if (pid == 0 || pid == static_cast<unsigned long>(getpid()))
    {
        return true;
    }
    // Up to a minute, as on Windows. kill with signal 0 only asks whether the process is there.
    for (int i = 0; i < 600; ++i)
    {
        if (kill(static_cast<pid_t>(pid), 0) != 0)
        {
            return true;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
    }
    return false;
#endif
}

std::filesystem::path g_editorLog;
#ifdef _WIN32
// Where a crash writes its dump: the log's own name with .dmp. Made when the log opens, so the
// crash filter builds no path while the program is broken.
wchar_t g_editorDump[2048] = L"";
#endif

// The editor has no console, so what it logs goes to a file as well: the one
// MH_EDITOR_LOG names (the launcher of a distribution sets it to a file beside itself, where a
// tester finds it), or editor.log beside Editor.exe. It is appended to, and started again once
// it has grown past 2 MB.
void openEditorLog()
{
    std::filesystem::path path;
#ifdef _WIN32
    std::wstring named(2048, L'\0');
    const DWORD length = GetEnvironmentVariableW(L"MH_EDITOR_LOG", named.data(), static_cast<DWORD>(named.size()));
    if (length > 0 && length < named.size())
    {
        named.resize(length);
        path = named;
    }
    else
#else
    if (const char* named = std::getenv("MH_EDITOR_LOG"); named && named[0] != '\0')
    {
        path = mh::pathFromUtf8(named);
    }
    else
#endif
    {
        const std::filesystem::path editorDir = BehaviourModule::editorExecutableDirectory();
        if (!editorDir.empty())
        {
            path = editorDir / "editor.log";
        }
    }
    if (path.empty())
    {
        return;
    }
    std::error_code ec;
    const std::uintmax_t size = std::filesystem::file_size(path, ec);
    if (!ec && size > 2u * 1024u * 1024u)
    {
        std::filesystem::remove(path, ec);
    }
    if (mh::setLogFile(mh::pathToUtf8(path).c_str()))
    {
        g_editorLog = path;
#ifdef _WIN32
        std::filesystem::path dump = path;
        dump.replace_extension(L".dmp");
        const std::wstring text = dump.wstring();
        if (text.size() < sizeof(g_editorDump) / sizeof(g_editorDump[0]))
        {
            std::wmemcpy(g_editorDump, text.c_str(), text.size() + 1);
        }
#endif
    }
}

#ifdef _WIN32
// Says that the editor did not open and where the reason is: a window that only closes tells a
// tester nothing.
void sayEditorFailed(const wchar_t* what)
{
    std::wstring text = what;
    if (!g_editorLog.empty())
    {
        text += L"\n\nThe reason is in this file. Send it to whoever gave you the editor:\n" + g_editorLog.wstring();
    }
    MessageBoxW(nullptr, text.c_str(), L"Mostly Harmless", MB_OK | MB_ICONERROR);
}

// The module an address is in and how far into it, which is what a map or a .pdb of that
// build turns into a function and a line.
unsigned long long whereInModule(const void* address, char* module, int moduleSize)
{
    HMODULE handle = nullptr;
    if (!address
        || !GetModuleHandleExW(
            GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
            static_cast<LPCWSTR>(address),
            &handle)
        || !handle)
    {
        std::snprintf(module, static_cast<std::size_t>(moduleSize), "an unknown module");
        return reinterpret_cast<unsigned long long>(address);
    }
    wchar_t wide[MAX_PATH]{};
    if (GetModuleFileNameW(handle, wide, MAX_PATH) == 0
        || WideCharToMultiByte(CP_UTF8, 0, wide, -1, module, moduleSize, nullptr, nullptr) <= 0)
    {
        std::snprintf(module, static_cast<std::size_t>(moduleSize), "an unnamed module");
    }
    return static_cast<unsigned long long>(static_cast<const char*>(address) - reinterpret_cast<const char*>(handle));
}

// The state of the program at the crash, for a debugger: the threads, their stacks and the
// memory those point at. dbghelp.dll is the system's.
bool writeEditorDump(EXCEPTION_POINTERS* info)
{
    if (g_editorDump[0] == L'\0')
    {
        return false;
    }
    wchar_t dll[MAX_PATH];
    const UINT systemLen = GetSystemDirectoryW(dll, MAX_PATH);
    const wchar_t name[] = L"\\dbghelp.dll";
    if (systemLen == 0 || systemLen + sizeof(name) / sizeof(name[0]) > MAX_PATH)
    {
        return false;
    }
    std::wmemcpy(dll + systemLen, name, sizeof(name) / sizeof(name[0]));
    const HMODULE library = LoadLibraryW(dll);
    if (!library)
    {
        return false;
    }
    using WriteDumpFn = BOOL(WINAPI*)(
        HANDLE,
        DWORD,
        HANDLE,
        MINIDUMP_TYPE,
        PMINIDUMP_EXCEPTION_INFORMATION,
        PMINIDUMP_USER_STREAM_INFORMATION,
        PMINIDUMP_CALLBACK_INFORMATION);
    const auto writeDump = reinterpret_cast<WriteDumpFn>(GetProcAddress(library, "MiniDumpWriteDump"));
    if (!writeDump)
    {
        return false;
    }
    const HANDLE file = CreateFileW(
        g_editorDump, GENERIC_READ | GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE)
    {
        return false;
    }
    MINIDUMP_EXCEPTION_INFORMATION exception{};
    exception.ThreadId = GetCurrentThreadId();
    exception.ExceptionPointers = info;
    exception.ClientPointers = FALSE;
    // With the memory the stacks point at: the objects a crashed call was working on.
    const BOOL ok = writeDump(
        GetCurrentProcess(),
        GetCurrentProcessId(),
        file,
        static_cast<MINIDUMP_TYPE>(MiniDumpNormal | MiniDumpWithIndirectlyReferencedMemory),
        &exception,
        nullptr,
        nullptr);
    CloseHandle(file);
    if (!ok)
    {
        DeleteFileW(g_editorDump);
    }
    return ok != FALSE;
}

// A crash (often inside the graphics driver, while the renderer starts) closes the window with
// no word from Windows. This writes where it was (the module, the kind of access, the calls
// that led there) into the log and a dump beside it, and says so.
LONG WINAPI editorCrashed(EXCEPTION_POINTERS* info)
{
    static LONG entered = 0;
    if (InterlockedExchange(&entered, 1) != 0 || !info || !info->ExceptionRecord)
    {
        return EXCEPTION_CONTINUE_SEARCH;
    }
    const EXCEPTION_RECORD* record = info->ExceptionRecord;
    char module[MAX_PATH] = "";
    const unsigned long long offset = whereInModule(record->ExceptionAddress, module, MAX_PATH);
    mh::logError(
        "The editor crashed: exception 0x%08lX in %s at +0x%llX",
        static_cast<unsigned long>(record->ExceptionCode),
        module,
        offset);
    if ((record->ExceptionCode == EXCEPTION_ACCESS_VIOLATION || record->ExceptionCode == EXCEPTION_IN_PAGE_ERROR)
        && record->NumberParameters >= 2)
    {
        const ULONG_PTR kind = record->ExceptionInformation[0];
        mh::logError(
            "  %s at address 0x%016llX",
            kind == 0 ? "read" : (kind == 1 ? "write" : (kind == 8 ? "execute" : "access")),
            static_cast<unsigned long long>(record->ExceptionInformation[1]));
    }
#if defined(_M_X64)
    if (const CONTEXT* context = info->ContextRecord)
    {
        mh::logError(
            "  Rip=0x%016llX Rsp=0x%016llX Rcx=0x%016llX Rdx=0x%016llX R8=0x%016llX R9=0x%016llX",
            context->Rip, context->Rsp, context->Rcx, context->Rdx, context->R8, context->R9);
    }
#endif
    // From here up: the first lines are this filter and the system's dispatch, then the call
    // that crashed and the ones that led to it.
    static void* frames[48];
    const USHORT count = CaptureStackBackTrace(0, 48, frames, nullptr);
    for (USHORT i = 0; i < count; ++i)
    {
        const unsigned long long at = whereInModule(frames[i], module, MAX_PATH);
        mh::logError("  stack %2u: %s+0x%llX", static_cast<unsigned>(i), module, at);
    }
    const bool dumped = writeEditorDump(info);
    if (dumped)
    {
        char dumpPath[MAX_PATH * 3] = "";
        WideCharToMultiByte(CP_UTF8, 0, g_editorDump, -1, dumpPath, sizeof(dumpPath), nullptr, nullptr);
        mh::logError("  dump: %s", dumpPath);
    }
    else
    {
        mh::logError("  the dump was not written");
    }
    sayEditorFailed(dumped ? L"The editor crashed. A dump (.dmp) is beside the log." : L"The editor crashed.");
    return EXCEPTION_CONTINUE_SEARCH;
}
#else
// Says that the editor did not open and where the reason is.
void sayEditorFailed(const char* what)
{
    std::string text = what;
    if (!g_editorLog.empty())
    {
        text += "\n\nThe reason is in this file. Send it to whoever gave you the editor:\n" + mh::pathToUtf8(g_editorLog);
    }
    SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, "Mostly Harmless", text.c_str(), nullptr);
}

// The commands that run without a window. Returns false when the arguments name none of them;
// otherwise exitCode is the program's.
bool runHeadlessCommand(int& exitCode)
{
    if (!g_argv || g_argc < 3)
    {
        return false;
    }
    const std::string command = g_argv[1] ? g_argv[1] : "";
    const std::filesystem::path project = mh::pathFromUtf8(g_argv[2] ? g_argv[2] : "");
    if (command == "--build-game")
    {
        // A third argument "release" makes the optimized package; without it the package is of
        // this editor's own configuration, as on Windows.
        const std::filesystem::path editorDir = BehaviourModule::editorExecutableDirectory();
        const bool release = g_argc >= 4 && g_argv[3] && std::string(g_argv[3]) == "release";
        std::filesystem::path gameExe;
        std::string error;
        const bool ok = !editorDir.empty()
            && packageGame(project, editorDir, gameExe, error, nullptr, nullptr, release ? "Release" : nullptr);
        if (!ok)
        {
            mh::logError("Build Game: %s", error.empty() ? "Could not find this editor's folder" : error.c_str());
        }
        else
        {
            mh::logInfo("Build Game: %s", mh::pathToUtf8(gameExe).c_str());
        }
        exitCode = ok ? 0 : 1;
        return true;
    }
    if (command == "--compress-textures" || command == "--restore-textures")
    {
        std::filesystem::path root = project;
        if (!mh::isProjectDirectory(root) && mh::isProjectDirectory(root / "Content"))
        {
            root = root / "Content";
        }
        TextureCompressReport textures;
        bool ok = false;
        if (command == "--restore-textures")
        {
            ok = restoreProjectTextures(root, textures) && textures.failed == 0;
        }
        else if (startTextureCompression(root, kTextureCompressFromSettings))
        {
            std::string lastLabel;
            while (!takeTextureCompressionResult(kTextureCompressFromSettings, textures, ok))
            {
                const TextureCompressProgress progress = textureCompressionProgress();
                if (progress.running && !progress.label.empty() && progress.label != lastLabel)
                {
                    lastLabel = progress.label;
                    mh::logInfo("%3d%% %s", static_cast<int>(progress.fraction * 100.f + 0.5f), lastLabel.c_str());
                }
                std::this_thread::sleep_for(std::chrono::milliseconds(20));
            }
            ok = ok && textures.failed == 0;
        }
        exitCode = ok ? 0 : 1;
        return true;
    }
    return false;
}
#endif

} // namespace

// Windows reads its own command line below (wide characters), under these same two names.
#ifdef _WIN32
int main(int, char**)
#else
int main(int argc, char** argv)
#endif
{
#ifndef _WIN32
    g_argc = argc;
    g_argv = argv;
    openEditorLog();
    {
        int exitCode = 0;
        if (runHeadlessCommand(exitCode))
        {
            return exitCode;
        }
    }
#endif
#ifdef _WIN32
    openEditorLog();
    SetUnhandledExceptionFilter(editorCrashed);
    int argc = 0;
    LPWSTR* argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    if (argv && argc >= 3 && std::wstring(argv[1]) == L"--build-game")
    {
        const std::filesystem::path editorDir = BehaviourModule::editorExecutableDirectory();
        std::filesystem::path gameExe;
        std::string error;
        const bool ok = !editorDir.empty() && packageGame(argv[2], editorDir, gameExe, error);
        if (!ok)
        {
            mh::logError("Build Game: %s", error.empty() ? "Could not find this Editor.exe" : error.c_str());
        }
        else
        {
            mh::logInfo("Build Game: %s", mh::pathToUtf8(gameExe).c_str());
        }
        LocalFree(argv);
        return ok ? 0 : 1;
    }
    if (argv && argc >= 2 && std::wstring(argv[1]) == L"--build-web-engine")
    {
        // The engine's library for the web, for a distribution to carry: build/web/lib.
        const std::filesystem::path editorDir = BehaviourModule::editorExecutableDirectory();
        std::string error;
        const bool ok = !editorDir.empty() && buildWebEngineLibrary(editorDir, error);
        if (!ok)
        {
            mh::logError("Build web engine: %s", error.empty() ? "Could not find this Editor.exe" : error.c_str());
        }
        else
        {
            mh::logInfo("Build web engine: build/web/lib is ready");
        }
        LocalFree(argv);
        return ok ? 0 : 1;
    }
    if (argv && argc >= 3 && std::wstring(argv[1]) == L"--build-web")
    {
        // The Web tab of Build Game, with no window: writes <project>/Build/Web. A third
        // argument "dev" makes the development page; without it the page is the optimized one.
        const std::filesystem::path editorDir = BehaviourModule::editorExecutableDirectory();
        const bool dev = argc >= 4 && std::wstring(argv[3]) == L"dev";
        std::filesystem::path index;
        std::string error;
        const bool ok = !editorDir.empty() && packageWebGame(argv[2], editorDir, index, error, nullptr, nullptr, dev);
        if (!ok)
        {
            mh::logError("Build Web: %s", error.empty() ? "Could not find this Editor.exe" : error.c_str());
        }
        else
        {
            mh::logInfo("Build Web: %s", mh::pathToUtf8(index).c_str());
        }
        LocalFree(argv);
        return ok ? 0 : 1;
    }
    if (argv && argc >= 3 && std::wstring(argv[1]) == L"--compress-textures")
    {
        // Writes the BC7 copy of every material texture of the project, whatever
        // graphics.textureCompression says, and removes the images that nothing but a
        // material uses. No window and no GPU.
        std::filesystem::path root = argv[2];
        if (!mh::isProjectDirectory(root) && mh::isProjectDirectory(root / "Content"))
        {
            root = root / "Content";
        }
        // The same background run the editor's bar follows. Each texture is one log line.
        TextureCompressReport textures;
        bool ok = false;
        if (startTextureCompression(root, kTextureCompressFromSettings))
        {
            std::string lastLabel;
            while (!takeTextureCompressionResult(kTextureCompressFromSettings, textures, ok))
            {
                const TextureCompressProgress progress = textureCompressionProgress();
                if (progress.running && !progress.label.empty() && progress.label != lastLabel)
                {
                    lastLabel = progress.label;
                    mh::logInfo("%3d%% %s", static_cast<int>(progress.fraction * 100.f + 0.5f), lastLabel.c_str());
                }
                Sleep(20);
            }
        }
        ok = ok && textures.failed == 0;
        LocalFree(argv);
        return ok ? 0 : 1;
    }
    if (argv && argc >= 3 && std::wstring(argv[1]) == L"--restore-textures")
    {
        // Writes back from Source every image a compression removed. No window and no GPU.
        std::filesystem::path root = argv[2];
        if (!mh::isProjectDirectory(root) && mh::isProjectDirectory(root / "Content"))
        {
            root = root / "Content";
        }
        TextureCompressReport textures;
        const bool ok = restoreProjectTextures(root, textures) && textures.failed == 0;
        LocalFree(argv);
        return ok ? 0 : 1;
    }
    if (argv && argc >= 3 && std::wstring(argv[1]) == L"--build-web")
    {
        bool dev = true;
        if (argc >= 4)
        {
            const std::wstring mode(argv[3]);
            if (mode == L"prod")
            {
                dev = false;
            }
            else if (mode != L"dev")
            {
                mh::logError("Build Web: expected dev or prod");
                LocalFree(argv);
                return 1;
            }
        }
        const std::filesystem::path editorDir = BehaviourModule::editorExecutableDirectory();
        std::filesystem::path indexHtml;
        std::string error;
        const bool ok = !editorDir.empty() && packageWebGame(argv[2], editorDir, indexHtml, error, nullptr, nullptr, dev);
        if (!ok)
        {
            mh::logError("Build Web: %s", error.empty() ? "Could not find this Editor.exe" : error.c_str());
        }
        else
        {
            mh::logInfo("Build Web: %s", mh::pathToUtf8(indexHtml).c_str());
        }
        LocalFree(argv);
        return ok ? 0 : 1;
    }
    if (argv)
    {
        LocalFree(argv);
    }
#endif
    unsigned short mcpPort = 0;
    bool leave = false;
    const unsigned long previousEditor = useStartupProject(mcpPort, leave);
    if (leave)
    {
        mh::logInfo("The start window was closed with no project chosen");
        return 0;
    }
    if (!previousEditorExited(previousEditor))
    {
        mh::logError("The previous editor did not exit. This window was not opened.");
#ifdef _WIN32
        MessageBoxW(
            nullptr,
            L"The previous editor is still running, so this window was not opened.",
            L"Mostly Harmless",
            MB_OK | MB_ICONWARNING);
#else
        SDL_ShowSimpleMessageBox(
            SDL_MESSAGEBOX_WARNING,
            "Mostly Harmless",
            "The previous editor is still running, so this window was not opened.",
            nullptr);
#endif
        return 1;
    }
    Editor editor;
    editor.setMcpPort(mcpPort);
    if (!editor.gameStart())
    {
        mh::logError("The editor did not start");
#ifdef _WIN32
        sayEditorFailed(L"The editor could not start.");
#else
        sayEditorFailed("The editor could not start.");
#endif
        return 1;
    }

    editor.gameLoop();
    editor.shutDown();
    return 0;
}
