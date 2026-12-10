#include "CrashReport.h"

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <dbghelp.h>
#endif

#include "MostlyHarmless/Log.h"
#include "MostlyHarmless/Paths.h"

#ifdef _WIN32
#include <cstring>
#include <cwchar>
#include <filesystem>

namespace
{

// Static so the handler does not allocate and does not need leftover stack.
constexpr DWORD kPathCap = 32768;
wchar_t g_exeDir[kPathCap];
wchar_t g_crashPath[kPathCap];
DWORD g_exeDirLen = 0;

char g_text[4096];
int g_textUsed = 0;
HANDLE g_textFile = INVALID_HANDLE_VALUE;
bool g_textFailed = false;

wchar_t g_moduleName[512];
char g_moduleUtf8[1536];
void* g_frames[32];

void textFlush()
{
    if (g_textFile == INVALID_HANDLE_VALUE || g_textUsed <= 0 || g_textFailed)
    {
        g_textUsed = 0;
        return;
    }
    DWORD wrote = 0;
    if (!WriteFile(g_textFile, g_text, static_cast<DWORD>(g_textUsed), &wrote, nullptr)
        || wrote != static_cast<DWORD>(g_textUsed))
    {
        g_textFailed = true;
    }
    g_textUsed = 0;
}

void textAdd(const char* text)
{
    if (!text || g_textFailed)
    {
        return;
    }
    while (*text)
    {
        if (g_textUsed + 1 >= static_cast<int>(sizeof(g_text)))
        {
            textFlush();
            if (g_textFailed)
            {
                return;
            }
        }
        g_text[g_textUsed++] = *text++;
    }
}

void textHex(unsigned long long value, int digits)
{
    char tmp[19];
    const char* symbols = "0123456789ABCDEF";
    if (digits < 1)
    {
        digits = 1;
    }
    if (digits > 16)
    {
        digits = 16;
    }
    tmp[0] = '0';
    tmp[1] = 'x';
    for (int i = 0; i < digits; ++i)
    {
        const int shift = (digits - 1 - i) * 4;
        tmp[2 + i] = symbols[(value >> shift) & 0xF];
    }
    tmp[2 + digits] = '\0';
    textAdd(tmp);
}

void textWhere(const void* address)
{
    HMODULE module = nullptr;
    if (!address
        || !GetModuleHandleExW(
            GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
            reinterpret_cast<LPCWSTR>(address),
            &module))
    {
        textHex(reinterpret_cast<unsigned long long>(address), 16);
        return;
    }
    const DWORD length = GetModuleFileNameW(module, g_moduleName, 512);
    if (length == 0 || length >= 512)
    {
        textHex(reinterpret_cast<unsigned long long>(address), 16);
        return;
    }
    const int bytes = WideCharToMultiByte(
        CP_UTF8, 0, g_moduleName, static_cast<int>(length), g_moduleUtf8,
        static_cast<int>(sizeof(g_moduleUtf8)) - 1, nullptr, nullptr);
    if (bytes <= 0)
    {
        textHex(reinterpret_cast<unsigned long long>(address), 16);
        return;
    }
    g_moduleUtf8[bytes] = '\0';
    textAdd(g_moduleUtf8);
    textAdd("+");
    const auto at = reinterpret_cast<unsigned long long>(address);
    const auto base = reinterpret_cast<unsigned long long>(module);
    textHex(at - base, 16);
}

bool buildPath(const wchar_t* fileName)
{
    const DWORD nameLen = static_cast<DWORD>(std::wcslen(fileName));
    if (g_exeDirLen == 0 || g_exeDirLen + 1 + nameLen + 1 > kPathCap)
    {
        return false;
    }
    std::memcpy(g_crashPath, g_exeDir, g_exeDirLen * sizeof(wchar_t));
    g_crashPath[g_exeDirLen] = L'\\';
    std::memcpy(g_crashPath + g_exeDirLen + 1, fileName, (nameLen + 1) * sizeof(wchar_t));
    return true;
}

bool writeCrashText(EXCEPTION_POINTERS* info)
{
    g_textUsed = 0;
    g_textFailed = false;
    g_textFile = INVALID_HANDLE_VALUE;
    if (!info || !info->ExceptionRecord || !buildPath(L"crash.txt"))
    {
        return false;
    }
    g_textFile = CreateFileW(
        g_crashPath, GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (g_textFile == INVALID_HANDLE_VALUE)
    {
        return false;
    }

    const EXCEPTION_RECORD* record = info->ExceptionRecord;
    textAdd("exception=");
    textHex(record->ExceptionCode, 8);
    textAdd("\naddress=");
    textHex(reinterpret_cast<unsigned long long>(record->ExceptionAddress), 16);
    textAdd("\nmodule=");
    textWhere(record->ExceptionAddress);
    textAdd("\n");

    if ((record->ExceptionCode == EXCEPTION_ACCESS_VIOLATION
            || record->ExceptionCode == EXCEPTION_IN_PAGE_ERROR)
        && record->NumberParameters >= 2)
    {
        const char* access = "unknown";
        if (record->ExceptionInformation[0] == 0)
        {
            access = "read";
        }
        else if (record->ExceptionInformation[0] == 1)
        {
            access = "write";
        }
        else if (record->ExceptionInformation[0] == 8)
        {
            access = "execute";
        }
        textAdd("access=");
        textAdd(access);
        textAdd("\npointer=");
        textHex(static_cast<unsigned long long>(record->ExceptionInformation[1]), 16);
        textAdd("\n");
    }

#if defined(_M_X64)
    if (info->ContextRecord)
    {
        const CONTEXT* context = info->ContextRecord;
        textAdd("Rip=");
        textHex(context->Rip, 16);
        textAdd("\nRsp=");
        textHex(context->Rsp, 16);
        textAdd("\nRcx=");
        textHex(context->Rcx, 16);
        textAdd("\nRdx=");
        textHex(context->Rdx, 16);
        textAdd("\nR8=");
        textHex(context->R8, 16);
        textAdd("\nR9=");
        textHex(context->R9, 16);
        textAdd("\n");
    }
#else
    (void)info;
#endif

    textAdd("stack:\n");
    const USHORT count = CaptureStackBackTrace(0, 32, g_frames, nullptr);
    for (USHORT i = 0; i < count; ++i)
    {
        textWhere(g_frames[i]);
        textAdd("\n");
    }
    textFlush();

    const bool wrote = !g_textFailed;
    CloseHandle(g_textFile);
    g_textFile = INVALID_HANDLE_VALUE;
    if (!wrote)
    {
        DeleteFileW(g_crashPath);
    }
    return wrote;
}

using WriteDumpFn = BOOL(WINAPI*)(
    HANDLE,
    DWORD,
    HANDLE,
    MINIDUMP_TYPE,
    PMINIDUMP_EXCEPTION_INFORMATION,
    PMINIDUMP_USER_STREAM_INFORMATION,
    PMINIDUMP_CALLBACK_INFORMATION);

bool writeCrashDump(EXCEPTION_POINTERS* info)
{
    if (!info || !buildPath(L"game.dmp"))
    {
        return false;
    }
    wchar_t dll[MAX_PATH];
    const UINT systemLen = GetSystemDirectoryW(dll, MAX_PATH);
    const wchar_t* name = L"\\dbghelp.dll";
    if (systemLen == 0 || systemLen + 13 > MAX_PATH)
    {
        return false;
    }
    std::memcpy(dll + systemLen, name, 13 * sizeof(wchar_t));

    HMODULE library = LoadLibraryW(dll);
    if (!library)
    {
        return false;
    }
    auto writeDump = reinterpret_cast<WriteDumpFn>(GetProcAddress(library, "MiniDumpWriteDump"));
    if (!writeDump)
    {
        FreeLibrary(library);
        return false;
    }
    HANDLE file = CreateFileW(
        g_crashPath, GENERIC_READ | GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE)
    {
        FreeLibrary(library);
        return false;
    }
    MINIDUMP_EXCEPTION_INFORMATION exceptionInfo{};
    exceptionInfo.ThreadId = GetCurrentThreadId();
    exceptionInfo.ExceptionPointers = info;
    exceptionInfo.ClientPointers = FALSE;
    const BOOL ok = writeDump(
        GetCurrentProcess(),
        GetCurrentProcessId(),
        file,
        MiniDumpNormal,
        &exceptionInfo,
        nullptr,
        nullptr);
    CloseHandle(file);
    if (!ok)
    {
        if (buildPath(L"game.dmp"))
        {
            DeleteFileW(g_crashPath);
        }
        return false;
    }
    return true;
}

LONG WINAPI onCrash(EXCEPTION_POINTERS* info)
{
    if (IsDebuggerPresent())
    {
        return EXCEPTION_CONTINUE_SEARCH;
    }
    SetUnhandledExceptionFilter(nullptr);
    const bool wroteText = writeCrashText(info);
    const bool wroteDump = writeCrashDump(info);
    const wchar_t* text = L"The game crashed.\ncrash.txt and game.dmp were not written.";
    if (wroteText && wroteDump)
    {
        text = L"The game crashed.\ncrash.txt and game.dmp are in the same folder as this program.";
    }
    else if (wroteText)
    {
        text = L"The game crashed.\ncrash.txt is in the same folder as this program. game.dmp was not written.";
    }
    else if (wroteDump)
    {
        text = L"The game crashed.\ngame.dmp is in the same folder as this program. crash.txt was not written.";
    }
    MessageBoxW(nullptr, text, L"Mostly Harmless", MB_OK | MB_ICONERROR | MB_SETFOREGROUND | MB_TOPMOST);
    return EXCEPTION_EXECUTE_HANDLER;
}

void rememberExeDir()
{
    g_exeDirLen = 0;
    g_exeDir[0] = L'\0';
    const DWORD length = GetModuleFileNameW(nullptr, g_crashPath, kPathCap);
    if (length == 0 || length >= kPathCap)
    {
        return;
    }
    DWORD keep = length;
    while (keep > 0 && g_crashPath[keep - 1] != L'\\' && g_crashPath[keep - 1] != L'/')
    {
        --keep;
    }
    if (keep > 1)
    {
        --keep;
    }
    if (keep == 0 || keep >= kPathCap)
    {
        return;
    }
    std::memcpy(g_exeDir, g_crashPath, keep * sizeof(wchar_t));
    g_exeDir[keep] = L'\0';
    g_exeDirLen = keep;
}

} // namespace
#endif

#if defined(__linux__) || defined(__APPLE__)
#include <csignal>
#include <cstring>
#include <execinfo.h>
#include <fcntl.h>
#include <filesystem>
#include <string>
#include <unistd.h>
#if defined(__APPLE__)
#include <mach-o/dyld.h>
#include <vector>
#endif

namespace
{

// Everything the handler touches is here before a crash: it runs with the program broken, so
// it only calls what may be called from a signal handler (open, write, backtrace).
char g_crashTextPath[4096];
bool g_crashTextPathSet = false;
char g_signalStack[64 * 1024];
const int kCrashSignals[] = {SIGSEGV, SIGBUS, SIGILL, SIGFPE, SIGABRT};

void put(int fd, const char* text)
{
    const ssize_t wrote = write(fd, text, std::strlen(text));
    (void)wrote;
}

void putHex(int fd, unsigned long long value)
{
    char text[19];
    const char* symbols = "0123456789ABCDEF";
    text[0] = '0';
    text[1] = 'x';
    for (int i = 0; i < 16; ++i)
    {
        text[2 + i] = symbols[(value >> ((15 - i) * 4)) & 0xF];
    }
    text[18] = '\0';
    put(fd, text);
}

const char* signalName(int signal)
{
    switch (signal)
    {
    case SIGSEGV: return "SIGSEGV";
    case SIGBUS: return "SIGBUS";
    case SIGILL: return "SIGILL";
    case SIGFPE: return "SIGFPE";
    case SIGABRT: return "SIGABRT";
    default: return "signal";
    }
}

void onCrashSignal(int signal, siginfo_t* info, void*)
{
    // Back to the system's own handling: a second fault in here ends the program, and so does
    // the same signal once this returns (which also leaves a core file where those are kept).
    for (int crash : kCrashSignals)
    {
        ::signal(crash, SIG_DFL);
    }
    bool wrote = false;
    if (g_crashTextPathSet)
    {
        const int fd = open(g_crashTextPath, O_WRONLY | O_CREAT | O_TRUNC, 0644);
        if (fd >= 0)
        {
            put(fd, "signal=");
            put(fd, signalName(signal));
            if (info && signal != SIGABRT)
            {
                put(fd, "\naddress=");
                putHex(fd, reinterpret_cast<unsigned long long>(info->si_addr));
            }
            put(fd, "\nstack:\n");
            void* frames[32];
            const int count = backtrace(frames, 32);
            backtrace_symbols_fd(frames, count, fd);
            close(fd);
            wrote = true;
        }
    }
    put(STDERR_FILENO, wrote
        ? "The game crashed. crash.txt is in the same folder as this program.\n"
        : "The game crashed. crash.txt was not written.\n");
    raise(signal);
}

void installCrashSignals()
{
    stack_t stack{};
    stack.ss_sp = g_signalStack;
    stack.ss_size = sizeof(g_signalStack);
    sigaltstack(&stack, nullptr);

    struct sigaction action{};
    action.sa_sigaction = onCrashSignal;
    action.sa_flags = SA_SIGINFO | SA_ONSTACK;
    sigemptyset(&action.sa_mask);
    for (int crash : kCrashSignals)
    {
        sigaction(crash, &action, nullptr);
    }
}

} // namespace
#endif

void installCrashReport()
{
#if defined(__linux__) || defined(__APPLE__)
    std::error_code ec;
#if defined(__APPLE__)
    std::uint32_t selfSize = 0;
    _NSGetExecutablePath(nullptr, &selfSize);
    std::vector<char> selfText(selfSize + 1u, '\0');
    _NSGetExecutablePath(selfText.data(), &selfSize);
    const std::filesystem::path self = std::filesystem::canonical(selfText.data(), ec);
#else
    const std::filesystem::path self = std::filesystem::read_symlink("/proc/self/exe", ec);
#endif
    if (ec || self.empty())
    {
        mh::logError("Could not open game.log");
        return;
    }
    const std::string crashText = (self.parent_path() / "crash.txt").string();
    if (crashText.size() < sizeof(g_crashTextPath))
    {
        std::memcpy(g_crashTextPath, crashText.c_str(), crashText.size() + 1);
        g_crashTextPathSet = true;
    }
    // The first backtrace loads the unwinder, which must not happen inside the handler.
    void* warm[1];
    backtrace(warm, 1);
    installCrashSignals();
    if (!mh::setLogFile(mh::pathToUtf8(self.parent_path() / "game.log").c_str()))
    {
        mh::logError("Could not open game.log");
    }
#endif
#ifdef _WIN32
    rememberExeDir();
    armCrashReport();
    if (!buildPath(L"game.log"))
    {
        mh::logError("Could not open game.log");
        return;
    }
    const std::string utf8 = mh::pathToUtf8(std::filesystem::path(g_crashPath));
    if (!mh::setLogFile(utf8.c_str()))
    {
        mh::logError("Could not open game.log");
    }
#endif
}

void armCrashReport()
{
#if defined(__linux__) || defined(__APPLE__)
    installCrashSignals();
#endif
#ifdef _WIN32
    SetUnhandledExceptionFilter(onCrash);
#endif
}
