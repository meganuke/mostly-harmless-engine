#include "CrashReport.h"
#include "Game.h"

#include "MostlyHarmless/Log.h"
#include "MostlyHarmless/Config.h"
#if defined(MH_STATIC_BEHAVIOURS)
// Written by Game/Standalone: the window title this game was built with.
#include "GameTitle.h"
#endif
#include "MostlyHarmless/Paths.h"

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <shellapi.h>
#else
#include <SDL.h>
#endif

#include <cwchar>
#include <filesystem>
#include <string>

namespace
{

bool parseDebugPort(const std::wstring& text, unsigned short& port)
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

#ifndef _WIN32
// main's own arguments. Windows reads its command line as wide text instead.
int g_argc = 0;
char** g_argv = nullptr;

bool parseDebugPort(const std::string& text, unsigned short& port)
{
    return parseDebugPort(std::wstring(text.begin(), text.end()), port);
}
#endif

unsigned short useStartupProject(std::string& language)
{
    unsigned short port = 0;
#ifdef _WIN32
    int argc = 0;
    LPWSTR* argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    if (argv)
    {
        for (int i = 1; i < argc; ++i)
        {
            const std::wstring arg = argv[i];
            if (arg == L"--debug-port")
            {
                if (i + 1 >= argc || !parseDebugPort(argv[i + 1], port))
                {
                    mh::logError("Debug port needs a number from 1 to 65535");
                }
                else
                {
                    ++i;
                }
                continue;
            }
            if (arg == L"--language")
            {
                if (i + 1 >= argc)
                {
                    mh::logError("--language needs a code, like es or en");
                }
                else
                {
                    language = mh::pathToUtf8(std::filesystem::path(argv[i + 1]));
                    ++i;
                }
                continue;
            }
            const std::wstring languagePrefix = L"--language=";
            if (arg.compare(0, languagePrefix.size(), languagePrefix) == 0)
            {
                language = mh::pathToUtf8(std::filesystem::path(arg.substr(languagePrefix.size())));
                continue;
            }
            const std::wstring prefix = L"--debug-port=";
            if (arg.compare(0, prefix.size(), prefix) == 0)
            {
                if (!parseDebugPort(arg.substr(prefix.size()), port))
                {
                    mh::logError("Debug port needs a number from 1 to 65535");
                }
                continue;
            }
            if (!mh::tryUseProjectDirectory(argv[i]))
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
        const std::string arg = g_argv[i] ? g_argv[i] : "";
        if (arg == "--debug-port")
        {
            if (i + 1 >= g_argc || !parseDebugPort(std::string(g_argv[i + 1]), port))
            {
                mh::logError("Debug port needs a number from 1 to 65535");
            }
            else
            {
                ++i;
            }
            continue;
        }
        if (arg == "--language")
        {
            if (i + 1 >= g_argc)
            {
                mh::logError("--language needs a code, like es or en");
            }
            else
            {
                language = g_argv[i + 1];
                ++i;
            }
            continue;
        }
        const std::string languagePrefix = "--language=";
        if (arg.compare(0, languagePrefix.size(), languagePrefix) == 0)
        {
            language = arg.substr(languagePrefix.size());
            continue;
        }
        const std::string prefix = "--debug-port=";
        if (arg.compare(0, prefix.size(), prefix) == 0)
        {
            if (!parseDebugPort(arg.substr(prefix.size()), port))
            {
                mh::logError("Debug port needs a number from 1 to 65535");
            }
            continue;
        }
        if (!mh::tryUseProjectDirectory(mh::pathFromUtf8(arg)))
        {
            mh::logError("Ignoring project argument; the folder needs project.json and scene.json");
        }
    }
#endif
    return port;
}

} // namespace

int main(int argc, char** argv)
{
#ifdef _WIN32
    (void)argc;
    (void)argv;
#else
    g_argc = argc;
    g_argv = argv;
#endif
    installCrashReport();
#if defined(MH_STATIC_BEHAVIOURS)
    // The one-executable game is the release game: its title is its own and it has no
    // debug switches.
    mh::setReleaseGame(MH_GAME_TITLE);
#endif
    std::string language;
    unsigned short debugPort = useStartupProject(language);
    if (debugPort != 0 && mh::releaseGame())
    {
        // The debug port belongs to development builds: a release game does not open it.
        mh::logInfo("--debug-port is ignored: this is a release game");
        debugPort = 0;
    }
    Game game(debugPort);
    game.setStartupLanguage(language);
    if (!game.gameStart())
    {
#ifdef _WIN32
        // A double-click closes the console as soon as the process exits.
        // game.log keeps the lines.
        MessageBoxW(
            nullptr,
            L"The game could not start. See game.log next to this program.",
            L"Mostly Harmless",
            MB_OK | MB_ICONERROR);
#else
        // Started from a file manager there is no terminal to read. game.log keeps the lines.
        SDL_ShowSimpleMessageBox(
            SDL_MESSAGEBOX_ERROR,
            "Mostly Harmless",
            "The game could not start. See game.log next to this program.",
            nullptr);
#endif
        return 1;
    }

    armCrashReport();
    game.gameLoop();
    game.shutDown();
    return 0;
}
