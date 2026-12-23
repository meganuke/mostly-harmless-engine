#pragma once

#include <filesystem>
#include <string>

// Optional. Called while packageGame copies files. fraction is 0..1 for the copy only.
using PackageProgressFn = void (*)(void* user, float fraction, const char* label);

// Writes <project>/Build/Windows/<name>.exe, the runtime that graphics.renderer needs,
// and the project files. <name> is project.json "executable" (no .exe). A missing or
// unusable name writes game.exe. Source/, Behaviours/, and a project Web/ folder are not
// copied. Only Build/Windows is replaced. Build/Web and the rest of Build/ stay. The
// engine player in bin/Game stays Game.exe. scene.json sits next to the packaged exe, so
// a double-click (working directory = the exe folder) starts the project with no arguments.
// editorExecutableDir is the folder that contains the running Editor.exe.
// runtimeConfig null uses that folder name (Debug while developing).
// "Debug" reads build/bin/Game/Debug. "Release" reads build/bin/Game/Release and does
// not copy the editor's Debug DLLs, and "Debug" does not copy the DLLs of an editor that
// runs from a Release folder. A DLL newer than the packaged exe is not copied
// over the one that shipped with it, and a DLL that is not already in the package stays out.
// progress may be called from a worker thread. It must not touch the editor or OpenGL.
bool packageGame(
    const std::filesystem::path& projectRoot,
    const std::filesystem::path& editorExecutableDir,
    std::filesystem::path& gameExeOut,
    std::string& error,
    PackageProgressFn progress = nullptr,
    void* progressUser = nullptr,
    const char* runtimeConfig = nullptr);

// Writes only <project>/Build/Web. Does not touch Build/Windows and does not
// delete the rest of Build/. emcmake runs in a temp directory. The Web folder is
// replaced only after the player links. dev compiles wasm at -O1; prod uses -O2.
// indexOut is Build/Web/index.html. progress may run on a worker thread.
bool packageWebGame(
    const std::filesystem::path& projectRoot,
    const std::filesystem::path& editorExecutableDir,
    std::filesystem::path& indexOut,
    std::string& error,
    PackageProgressFn progress = nullptr,
    void* progressUser = nullptr,
    bool dev = true);

// Compiles the engine once for the browser into <engine>/build/web/lib (libMostlyHarmlessWeb.a
// and libJolt.a), which a project's web build links when the engine's sources are not there.
// Needs the engine's sources and emsdk. Takes minutes.
bool buildWebEngineLibrary(const std::filesystem::path& editorExecutableDir, std::string& error);

// Opens the folder in the system file browser.
void revealInFileExplorer(const std::filesystem::path& directory);
