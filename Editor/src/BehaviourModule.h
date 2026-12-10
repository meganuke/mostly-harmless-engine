#pragma once

#include <filesystem>
#include <string>

// Loads GameBehaviours.dll from a private copy so a rebuild can overwrite the
// build output while the editor keeps running. Call from the main thread only.
// The configuration this editor was compiled in. A project's behaviours DLL has to be of the
// same one: a Debug DLL in a Release editor (or the reverse) mixes two C++ runtimes and crashes.
#ifdef NDEBUG
inline constexpr const char* kEditorBehaviourPreset = "release";
#else
inline constexpr const char* kEditorBehaviourPreset = "debug";
#endif

class BehaviourModule
{
public:
    enum class CompileEvent
    {
        Idle,
        Running,
        Succeeded,
        Failed
    };

    ~BehaviourModule();

    bool loaded() const { return m_module != nullptr; }
    bool compiling() const { return m_process != nullptr; }

    static std::filesystem::path editorExecutableDirectory();

    const std::filesystem::path& compiledProject() const { return m_projectDir; }

    // Point the next load at this project's behaviour DLL. Does not compile.
    void watchProject(const std::filesystem::path& projectDir, const char* preset = kEditorBehaviourPreset);
    // True when that project's Behaviours/build already has the DLL for the watched preset.
    bool hasBuiltDll() const;
    // Load the DLL already built under <project>/Behaviours/build and register its types.
    bool load(const std::filesystem::path& projectDir, std::string& error);
    // Behaviours: configure and build the solution inside the game project.
    // If build/lib/<Config>/MostlyHarmless.lib is missing, that compile builds the
    // MostlyHarmless target for the preset before the behaviour link.
    // Game: build the engine executable. That command does not reconfigure the engine
    // and does not pass the game project into it.
    // Does not block. Reload keeps the editor's own preset and target "GameBehaviours".
    // Build Game uses target "Game": Development on preset "debug", Optimized on "release".
    bool startCompile(
        const std::filesystem::path& repoRoot,
        const std::filesystem::path& projectDir,
        std::string& error,
        const char* preset = kEditorBehaviourPreset,
        const char* target = "GameBehaviours");
    // Same build as startCompile, but waits until cmake exits.
    bool compileNow(
        const std::filesystem::path& repoRoot,
        const std::filesystem::path& projectDir,
        std::string& error);
    // Idle while a build is still running. Succeeded/Failed once, then Idle.
    CompileEvent poll(std::string& detail);
    // Load the DLL produced by the last successful compile, without dropping the one in use.
    bool stageReload(std::string& error);
    // Live behaviour objects and the registry must already be cleared.
    bool commitReload(std::string& error);
    void shutdown();

private:
    std::filesystem::path builtDll() const;
    bool loadCopy(const std::filesystem::path& built, void*& outModule, std::filesystem::path& outCopy, std::string& error);
    bool registerModule(void* module, std::string& error);

    void* m_module = nullptr;
    void* m_staged = nullptr;
    void* m_process = nullptr;
    std::filesystem::path m_loadedCopy;
    std::filesystem::path m_stagedCopy;
    std::filesystem::path m_built;
    std::filesystem::path m_log;
    std::filesystem::path m_repoRoot;
    std::filesystem::path m_projectDir;
    std::wstring m_nextCommand;
    std::wstring m_afterNext;
    std::string m_preset{kEditorBehaviourPreset};
    bool m_engineTarget = false;
    int m_generation = 0;
    bool m_compileOk = false;
};
