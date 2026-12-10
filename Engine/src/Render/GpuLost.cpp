#include "Render/GpuLost.h"

#include "MostlyHarmless/Log.h"

#include <atomic>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <wchar.h>
#else
#include <chrono>
#include <cstdlib>
#include <thread>
#endif

namespace mh
{

void gpuLost(const char* what, int code)
{
    static std::atomic<int> reported{0};
    if (reported.exchange(1) != 0)
    {
        // The first caller owns the message. Staying here keeps this thread out of
        // another GPU wait, and out of ExitProcess while that box is up.
        for (;;)
        {
#ifdef _WIN32
            Sleep(1000);
#else
            std::this_thread::sleep_for(std::chrono::seconds(1));
#endif
        }
    }

    const char* name = (what && what[0]) ? what : "GPU";
    logError("%s failed (%d): the GPU stopped responding", name, code);

#ifdef _WIN32
    if (IsDebuggerPresent())
    {
        DebugBreak();
    }
    wchar_t text[512];
    _snwprintf_s(
        text,
        _TRUNCATE,
        L"La placa dej\u00f3 de responder y Windows reinici\u00f3 el driver. El juego se cierra.\n\n%hs (%d)",
        name,
        code);
    MessageBoxW(nullptr, text, L"Mostly Harmless", MB_OK | MB_ICONERROR | MB_SETFOREGROUND | MB_TOPMOST);
    ExitProcess(1);
#else
    std::_Exit(1);
#endif
}

} // namespace mh
