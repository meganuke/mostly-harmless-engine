#include "Game.h"
#include "MostlyHarmless/Files.h"

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#elif (defined(__linux__) || defined(__APPLE__)) && !defined(MH_STATIC_BEHAVIOURS)
#include <dlfcn.h>
#endif
#if defined(__APPLE__)
#include <mach-o/dyld.h>
#endif

#include "MostlyHarmless/Audio.h"
#include "MostlyHarmless/BehaviourRegistry.h"
#include "MostlyHarmless/Camera.h"
#include "MostlyHarmless/Config.h"
#include "MostlyHarmless/Localization.h"
#include "MostlyHarmless/Log.h"
#include "MostlyHarmless/Paths.h"
#include "MostlyHarmless/Matrix4.h"
#include "MostlyHarmless/Node.h"
#include "MostlyHarmless/RenderSystem.h"
#include "MostlyHarmless/Scene.h"
#include "MostlyHarmless/UiDocument.h"
#include "MostlyHarmless/SceneManager.h"
#include "MostlyHarmless/Window.h"
#include "MostlyHarmless/FrameStats.h"
#include "MostlyHarmless/Image.h"
#include "MostlyHarmless/Texture.h"

#include <cstring>

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <exception>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

Game::Game(unsigned short debugPort)
    : m_debugPort(debugPort)
{
}

Game::BehaviourLibrary::~BehaviourLibrary()
{
#if defined(_WIN32) && !defined(MH_STATIC_BEHAVIOURS)
    if (!module)
    {
        return;
    }
    mh::BehaviourRegistry::instance().clear();
    FreeLibrary(static_cast<HMODULE>(module));
    module = nullptr;
#elif (defined(__linux__) || defined(__APPLE__)) && !defined(MH_STATIC_BEHAVIOURS)
    if (!module)
    {
        return;
    }
    mh::BehaviourRegistry::instance().clear();
    dlclose(module);
    module = nullptr;
#else
    module = nullptr;
#endif
}

namespace
{

std::string trimEnds(std::string text)
{
    while (!text.empty() && (text.back() == '\r' || text.back() == ' ' || text.back() == '\t'))
    {
        text.pop_back();
    }
    std::size_t start = 0;
    while (start < text.size() && (text[start] == ' ' || text[start] == '\t'))
    {
        ++start;
    }
    return text.substr(start);
}

// Screen pixels. The debug canvas uses the window height as its reference, so this
// size is not scaled up by the HUD's 720 reference.
constexpr float kDebugStatsFontPx = 14.f;
constexpr int kDebugStatsFacePx = 14;

std::filesystem::path debugStatsFacePath()
{
    const std::filesystem::path face = mh::resolveResourcePath("ui/fonts/DejaVuSans.ttf");
    std::error_code ec;
    if (mh::files::exists(face))
    {
        return face;
    }
    return {};
}

// project.json "scenes" is authoritative once that key exists. A project without it keeps
// startup.txt, a sibling of project.json, until Project Settings → General is saved.
std::filesystem::path startupScenePath()
{
    const auto fallback = mh::contentDir() / "scene.json";
    const mh::ProjectSceneList listed = mh::loadProjectScenes(mh::contentDir() / "project.json");
    if (listed.present)
    {
        auto exists = [](const std::string& relative) {
            if (relative.empty())
            {
                return false;
            }
            std::error_code ec;
            return mh::files::exists(mh::contentDir() / mh::pathFromUtf8(relative));
        };
        if (exists(listed.startupScene))
        {
            mh::logInfo("Startup scene: %s", listed.startupScene.c_str());
            return mh::contentDir() / mh::pathFromUtf8(listed.startupScene);
        }
        for (const std::string& scene : listed.scenes)
        {
            if (!exists(scene))
            {
                continue;
            }
            if (!listed.startupScene.empty())
            {
                mh::logError(
                    "Startup scene '%s' was not found; loading %s",
                    listed.startupScene.c_str(),
                    scene.c_str());
            }
            else
            {
                mh::logInfo("Startup scene: %s", scene.c_str());
            }
            return mh::contentDir() / mh::pathFromUtf8(scene);
        }
        mh::logError("No included scene was found; loading scene.json");
        return fallback;
    }

    const auto marker = mh::contentDir() / "startup.txt";
    mh::files::Stream in(marker);
    if (!in)
    {
        return fallback;
    }
    std::string line;
    while (std::getline(in, line))
    {
        line = trimEnds(std::move(line));
        if (line.empty() || line[0] == '#')
        {
            continue;
        }
        const auto candidate = mh::contentDir() / mh::pathFromUtf8(line);
        std::error_code ec;
        if (!mh::files::exists(candidate))
        {
            mh::logError("Startup scene '%s' was not found; loading scene.json", line.c_str());
            return fallback;
        }
        mh::logInfo("Startup scene: %s", line.c_str());
        return candidate;
    }
    return fallback;
}

std::filesystem::path gameExecutableDirectory()
{
#ifdef _WIN32
    std::wstring buffer(32768, L'\0');
    const DWORD length = GetModuleFileNameW(nullptr, buffer.data(), static_cast<DWORD>(buffer.size()));
    if (length == 0 || length >= buffer.size())
    {
        return {};
    }
    buffer.resize(length);
    return std::filesystem::path(buffer).parent_path();
#elif defined(__linux__)
    std::error_code ec;
    const std::filesystem::path self = std::filesystem::read_symlink("/proc/self/exe", ec);
    if (ec || self.empty())
    {
        return {};
    }
    return self.parent_path();
#elif defined(__APPLE__)
    std::uint32_t size = 0;
    _NSGetExecutablePath(nullptr, &size);
    std::string buffer(size + 1u, '\0');
    if (_NSGetExecutablePath(buffer.data(), &size) != 0)
    {
        return {};
    }
    std::error_code ec;
    const std::filesystem::path self = std::filesystem::canonical(buffer.c_str(), ec);
    if (ec || self.empty())
    {
        return {};
    }
    return self.parent_path();
#else
    return {};
#endif
}

// The behaviours library's file names: GameBehaviours.dll on Windows, libGameBehaviours.so on
// Linux and libGameBehaviours.dylib on macOS (what CMake names a SHARED library there). The
// second is the Debug one.
#if defined(__APPLE__)
const char* const kBehaviourLibrary = "libGameBehaviours.dylib";
const char* const kBehaviourLibraryDebug = "libGameBehavioursd.dylib";
const char* const kBehaviourStagedPrefix = "libGameBehaviours-";
const char* const kBehaviourStagedSuffix = ".dylib";
#elif defined(__linux__)
const char* const kBehaviourLibrary = "libGameBehaviours.so";
const char* const kBehaviourLibraryDebug = "libGameBehavioursd.so";
const char* const kBehaviourStagedPrefix = "libGameBehaviours-";
const char* const kBehaviourStagedSuffix = ".so";
#else
const char* const kBehaviourLibrary = "GameBehaviours.dll";
const char* const kBehaviourLibraryDebug = "GameBehavioursd.dll";
const char* const kBehaviourStagedPrefix = "GameBehaviours-";
const char* const kBehaviourStagedSuffix = ".dll";
#endif

// The open project's Behaviours/build output wins when it exists. A packaged game
// has no Behaviours/ folder, so the DLL beside the executable is next. The engine
// bin is looked in too: the newer of the two wins.
std::filesystem::path existingBehaviourDll(const std::filesystem::path& dir)
{
    std::error_code ec;
    const std::filesystem::path plain = dir / kBehaviourLibrary;
    if (std::filesystem::is_regular_file(plain, ec))
    {
        return plain;
    }
    const std::filesystem::path debugName = dir / kBehaviourLibraryDebug;
    if (std::filesystem::is_regular_file(debugName, ec))
    {
        return debugName;
    }
    return {};
}

std::filesystem::path newerBehaviourDll()
{
    const std::filesystem::path exeDir = gameExecutableDirectory();
    if (exeDir.empty())
    {
        return {};
    }
    const std::filesystem::path config = exeDir.filename();
    const std::filesystem::path projectDll =
        existingBehaviourDll(mh::contentDir() / "Behaviours" / "build" / "bin" / config);
    if (!projectDll.empty())
    {
        std::error_code ec;
        const std::filesystem::path canonical = std::filesystem::weakly_canonical(projectDll, ec);
        return ec ? projectDll : canonical;
    }
    const std::filesystem::path builtDir = exeDir / ".." / ".." / config;
    const std::filesystem::path candidates[] = {
        exeDir / kBehaviourLibrary,
        exeDir / kBehaviourLibraryDebug,
        builtDir / kBehaviourLibrary,
        builtDir / kBehaviourLibraryDebug,
    };
    std::filesystem::path best;
    std::filesystem::file_time_type bestTime{};
    bool found = false;
    for (const std::filesystem::path& candidate : candidates)
    {
        std::error_code ec;
        if (!std::filesystem::is_regular_file(candidate, ec))
        {
            continue;
        }
        const std::filesystem::file_time_type stamp = std::filesystem::last_write_time(candidate, ec);
        if (ec)
        {
            continue;
        }
        if (!found || stamp >= bestTime)
        {
            found = true;
            bestTime = stamp;
            best = candidate;
        }
    }
    if (!found)
    {
        return {};
    }
    std::error_code ec;
    const std::filesystem::path canonical = std::filesystem::weakly_canonical(best, ec);
    return ec ? best : canonical;
}

bool stageBehaviourCopy(
    int& generation,
    const std::filesystem::path& source,
    std::filesystem::path& staged,
    std::string& error)
{
    const std::filesystem::path exeDir = gameExecutableDirectory();
    std::error_code ec;
    // A folder for this game alone: two games started from the same place would write the
    // same GameBehaviours-<n> file, and the second cannot write over a library the first
    // has loaded.
    const std::filesystem::path dir = exeDir.empty() ? std::filesystem::path() : mh::processFolder(exeDir / "behaviour-hot");
    if (dir.empty())
    {
        error = "copy_failed";
        mh::logError("Could not create the behaviour reload folder");
        return false;
    }
    ++generation;
    staged = dir / (kBehaviourStagedPrefix + std::to_string(generation) + kBehaviourStagedSuffix);
    std::filesystem::copy_file(source, staged, std::filesystem::copy_options::overwrite_existing, ec);
    if (ec)
    {
        error = "copy_failed";
        mh::logError("Could not copy behaviour DLL: %s", ec.message().c_str());
        return false;
    }
    std::filesystem::path pdb = source;
    pdb.replace_extension(L".pdb");
    if (std::filesystem::is_regular_file(pdb, ec))
    {
        std::filesystem::path pdbCopy = staged;
        pdbCopy.replace_extension(L".pdb");
        std::filesystem::copy_file(pdb, pdbCopy, std::filesystem::copy_options::overwrite_existing, ec);
    }
    error.clear();
    return true;
}

bool adoptBehaviourModule(void*& moduleSlot, std::string& copyUtf8, const std::filesystem::path& copy, std::string& error)
{
#ifdef _WIN32
    const HMODULE module = LoadLibraryW(copy.wstring().c_str());
    if (!module)
    {
        error = "load_failed";
        mh::logError("LoadLibrary failed (%lu) for %s", GetLastError(), mh::pathToUtf8(copy).c_str());
        return false;
    }
    using RegisterFn = void (*)();
    auto* fn = reinterpret_cast<RegisterFn>(GetProcAddress(module, "registerGameBehaviours"));
    if (!fn)
    {
        FreeLibrary(module);
        error = "register_failed";
        mh::logError("GameBehaviours.dll does not export registerGameBehaviours");
        return false;
    }
    mh::BehaviourRegistry::instance().clear();
    try
    {
        fn();
    }
    catch (const std::exception& ex)
    {
        mh::BehaviourRegistry::instance().clear();
        FreeLibrary(module);
        error = "register_failed";
        mh::logError("registerGameBehaviours failed: %s", ex.what());
        return false;
    }
    moduleSlot = module;
    copyUtf8 = mh::pathToUtf8(copy);
    error.clear();
    return true;
#elif (defined(__linux__) || defined(__APPLE__)) && !defined(MH_STATIC_BEHAVIOURS)
    // RTLD_LOCAL: a reloaded copy must not have its symbols answered by the one before it.
    void* module = dlopen(copy.c_str(), RTLD_NOW | RTLD_LOCAL);
    if (!module)
    {
        error = "load_failed";
        const char* why = dlerror();
        mh::logError("dlopen failed for %s: %s", mh::pathToUtf8(copy).c_str(), why ? why : "");
        return false;
    }
    using RegisterFn = void (*)();
    auto* fn = reinterpret_cast<RegisterFn>(dlsym(module, "registerGameBehaviours"));
    if (!fn)
    {
        dlclose(module);
        error = "register_failed";
        mh::logError("%s does not export registerGameBehaviours", kBehaviourLibrary);
        return false;
    }
    mh::BehaviourRegistry::instance().clear();
    try
    {
        fn();
    }
    catch (const std::exception& ex)
    {
        mh::BehaviourRegistry::instance().clear();
        dlclose(module);
        error = "register_failed";
        mh::logError("registerGameBehaviours failed: %s", ex.what());
        return false;
    }
    moduleSlot = module;
    copyUtf8 = mh::pathToUtf8(copy);
    error.clear();
    return true;
#else
    (void)moduleSlot;
    (void)copyUtf8;
    (void)copy;
    error = "load_failed";
    return false;
#endif
}

bool treeHas(const mh::Node& node, const mh::Node* target)
{
    if (&node == target)
    {
        return true;
    }
    for (const std::unique_ptr<mh::Node>& child : node.children())
    {
        if (child && treeHas(*child, target))
        {
            return true;
        }
    }
    return false;
}

bool nodeStillLive(mh::Scene* scene, mh::Node* node, std::uint32_t generation)
{
    if (!scene || !node || !treeHas(scene->root(), node))
    {
        return false;
    }
    return node->generation() == generation;
}

struct BehaviourSnap
{
    std::string typeId;
    bool session = false;
    bool level = false;
    mh::Node* node = nullptr;
    std::uint32_t generation = 0;
    nlohmann::json fields = nlohmann::json::object();
};

struct SystemSnap
{
    mh::BehaviourSystem* system = nullptr;
    mh::Scene* scene = nullptr;
    bool primary = false;
    bool wasReady = false;
    std::vector<BehaviourSnap> session;
    std::vector<BehaviourSnap> world;
};

} // namespace

// The behaviours are part of this executable: the web player, and a Windows game built as one
// executable (Game/Standalone, MH_STATIC_BEHAVIOURS). There is no DLL to load or to reload.
#if defined(__EMSCRIPTEN__) || defined(MH_STATIC_BEHAVIOURS)
extern "C" void registerGameBehaviours();
#endif

bool Game::loadGameBehaviours(std::string& error)
{
#if defined(__EMSCRIPTEN__) || defined(MH_STATIC_BEHAVIOURS)
    if (m_behaviourLibrary.module)
    {
        return true;
    }
    try
    {
        registerGameBehaviours();
    }
    catch (const std::exception& ex)
    {
        mh::BehaviourRegistry::instance().clear();
        error = "register_failed";
        mh::logError("registerGameBehaviours failed: %s", ex.what());
        return false;
    }
    m_behaviourLibrary.module = reinterpret_cast<void*>(1);
    error.clear();
    return true;
#else
    if (m_behaviourLibrary.module)
    {
        return true;
    }
    const std::filesystem::path source = newerBehaviourDll();
    if (source.empty())
    {
        error = "dll_not_found";
        return false;
    }
    std::filesystem::path staged;
    if (!stageBehaviourCopy(m_behaviourLibrary.generation, source, staged, error))
    {
        return false;
    }
    return adoptBehaviourModule(m_behaviourLibrary.module, m_behaviourLibrary.copyUtf8, staged, error);
#endif
}

nlohmann::json Game::reloadGameBehaviours()
{
    const auto fail = [](const char* message) {
        return nlohmann::json{{"status", "error"}, {"message", message}};
    };
    if (!m_behaviourLibrary.module)
    {
        return fail("not_loaded");
    }
#if defined(MH_STATIC_BEHAVIOURS)
    return fail("static_behaviours");
#else
    if (m_scenes && m_scenes->asyncLoadBusy())
    {
        return fail("async_busy");
    }
    const std::filesystem::path source = newerBehaviourDll();
    if (source.empty())
    {
        return fail("dll_not_found");
    }
    std::filesystem::path staged;
    std::string error;
    if (!stageBehaviourCopy(m_behaviourLibrary.generation, source, staged, error))
    {
        return fail("copy_failed");
    }

    auto capture = [](mh::BehaviourSystem& system, mh::Behaviour* level, SystemSnap& snap) {
        snap.system = &system;
        snap.wasReady = system.worldReady();
        system.forEach([&](mh::Behaviour& behaviour) {
            BehaviourSnap item;
            item.typeId = behaviour.typeId();
            item.session = behaviour.scope() == mh::BehaviourScope::Session;
            item.level = level != nullptr && level == &behaviour;
            item.node = behaviour.node();
            item.generation = item.node ? item.node->generation() : 0;
            const mh::BehaviourDesc* desc = mh::BehaviourRegistry::instance().find(item.typeId.c_str());
            item.fields = desc ? mh::BehaviourRegistry::writeFields(behaviour, *desc) : nlohmann::json::object();
            if (item.session)
            {
                snap.session.push_back(std::move(item));
            }
            else
            {
                snap.world.push_back(std::move(item));
            }
        });
    };

    std::vector<SystemSnap> snaps;
    {
        SystemSnap primary;
        primary.scene = &scene();
        primary.primary = true;
        capture(m_behaviours, m_levelScript, primary);
        snaps.push_back(std::move(primary));
    }
    if (m_scenes)
    {
        for (mh::WorldEntry& entry : m_scenes->worlds())
        {
            if (!entry.behaviours || !entry.scene)
            {
                continue;
            }
            SystemSnap snap;
            snap.scene = entry.scene;
            capture(*entry.behaviours, entry.levelScript, snap);
            snaps.push_back(std::move(snap));
        }
    }

    auto systemLive = [this](mh::BehaviourSystem* system) {
        if (system == &m_behaviours)
        {
            return true;
        }
        if (!m_scenes || !system)
        {
            return false;
        }
        for (const mh::WorldEntry& entry : m_scenes->worlds())
        {
            if (entry.behaviours.get() == system)
            {
                return true;
            }
        }
        return false;
    };

    auto recreate = [&](int& created, int& skipped) {
        for (SystemSnap& snap : snaps)
        {
            if (!systemLive(snap.system) || !snap.scene)
            {
                skipped += static_cast<int>(snap.session.size() + snap.world.size());
                continue;
            }
            snap.system->setWorldReady(false);
            auto spawn = [&](const BehaviourSnap& item, bool session) {
                if (item.typeId.empty())
                {
                    ++skipped;
                    return;
                }
                mh::Behaviour* createdBehaviour = nullptr;
                if (session)
                {
                    createdBehaviour = snap.system->addSessionFromRegistry(
                        item.typeId.c_str(), snap.scene->behaviourCreateContext(), item.fields);
                }
                else if (!nodeStillLive(snap.scene, item.node, item.generation))
                {
                    ++skipped;
                    return;
                }
                else
                {
                    createdBehaviour = snap.system->addFromRegistry(
                        item.typeId.c_str(), item.node, snap.scene->behaviourCreateContext(), item.fields);
                }
                if (!createdBehaviour)
                {
                    ++skipped;
                    return;
                }
                ++created;
                if (!item.level)
                {
                    return;
                }
                if (snap.primary)
                {
                    m_levelScript = createdBehaviour;
                    return;
                }
                if (!m_scenes)
                {
                    return;
                }
                for (mh::WorldEntry& entry : m_scenes->worlds())
                {
                    if (entry.scene == snap.scene)
                    {
                        entry.levelScript = createdBehaviour;
                    }
                }
            };
            for (const BehaviourSnap& item : snap.world)
            {
                spawn(item, false);
            }
            for (const BehaviourSnap& item : snap.session)
            {
                spawn(item, true);
            }
            if (snap.wasReady && snap.system->worldReady() == false)
            {
                snap.system->setWorldReady(true);
            }
        }
    };

    m_levelScript = nullptr;
    if (m_scenes)
    {
        for (mh::WorldEntry& entry : m_scenes->worlds())
        {
            entry.levelScript = nullptr;
        }
    }
    for (int pass = 0; pass < 4; ++pass)
    {
        bool any = false;
        for (SystemSnap& snap : snaps)
        {
            if (!systemLive(snap.system) || snap.system->size() == 0)
            {
                continue;
            }
            snap.system->clear();
            any = true;
        }
        if (!any)
        {
            break;
        }
    }
    for (const SystemSnap& snap : snaps)
    {
        if (systemLive(snap.system) && snap.system->size() != 0)
        {
            mh::logError("GameBehaviours reload stopped because a behaviour was still on the stack");
            return fail("behaviours_busy");
        }
    }
    if (m_scenes && m_scenes->asyncLoadBusy())
    {
        int created = 0;
        int skipped = 0;
        recreate(created, skipped);
        return fail("async_busy");
    }

    mh::BehaviourRegistry::instance().clear();
    const std::string previousCopy = m_behaviourLibrary.copyUtf8;
    void* previous = m_behaviourLibrary.module;
    m_behaviourLibrary.module = nullptr;
    m_behaviourLibrary.copyUtf8.clear();
#ifdef _WIN32
    if (previous)
    {
        FreeLibrary(static_cast<HMODULE>(previous));
    }
#elif (defined(__linux__) || defined(__APPLE__)) && !defined(MH_STATIC_BEHAVIOURS)
    if (previous)
    {
        dlclose(previous);
    }
#else
    (void)previous;
#endif

    if (!adoptBehaviourModule(m_behaviourLibrary.module, m_behaviourLibrary.copyUtf8, staged, error))
    {
        std::string rollbackError;
        const std::filesystem::path previousPath = mh::pathFromUtf8(previousCopy);
        if (!previousCopy.empty()
            && adoptBehaviourModule(m_behaviourLibrary.module, m_behaviourLibrary.copyUtf8, previousPath, rollbackError))
        {
            int created = 0;
            int skipped = 0;
            recreate(created, skipped);
        }
        else
        {
            mh::logError("GameBehaviours reload failed and the previous DLL did not load");
        }
        return fail(error.c_str());
    }

    int created = 0;
    int skipped = 0;
    recreate(created, skipped);
    if (!previousCopy.empty())
    {
        std::error_code ec;
        const std::filesystem::path oldCopy = mh::pathFromUtf8(previousCopy);
        std::filesystem::remove(oldCopy, ec);
        std::filesystem::path oldPdb = oldCopy;
        oldPdb.replace_extension(L".pdb");
        std::filesystem::remove(oldPdb, ec);
    }
    mh::logInfo("Reloaded GameBehaviours (%d created, %d skipped)", created, skipped);
    return nlohmann::json{{"created", created}, {"skipped", skipped}};
#endif
}

void Game::afterSceneLoad()
{
    if (m_levelScript)
    {
        mh::Behaviour* previous = m_levelScript;
        m_levelScript = nullptr;
        m_behaviours.remove(previous);
    }

    const std::string& typeId = scene().levelScript();
    if (typeId.empty())
    {
        return;
    }
    m_levelScript = m_behaviours.addSessionFromRegistry(
        typeId.c_str(),
        scene().behaviourCreateContext(),
        scene().levelScriptFields());
    if (!m_levelScript)
    {
        mh::logError("Level script '%s' was not created", typeId.c_str());
    }
}

bool Game::onStart()
{
    if (!presentProjectSplash())
    {
        return false;
    }

    std::string behaviourError;
    if (!loadGameBehaviours(behaviourError))
    {
        mh::logError("GameBehaviours: %s", behaviourError.c_str());
        return false;
    }
    scene().setBehaviourSystem(&m_behaviours);
    scene().setRenderSystem(&renderer());

    std::string inputError;
    if (!inputMap.load(mh::contentDir() / "input.json", inputError))
    {
        mh::logError("InputMap: %s", inputError.c_str());
    }

    // Before any scene: the startup document's labels look their keys up as they are made.
    const int languages = mh::localization().loadProject(mh::contentDir(), m_startupLanguage);
    if (languages > 0)
    {
        mh::logInfo(
            "Localization: %s (%d languages in locale/, default %s)",
            mh::localization().language().c_str(),
            languages,
            mh::localization().defaultLanguage().c_str());
    }

    m_scenes = std::make_unique<mh::SceneManager>(
        scene(),
        renderer(),
        [this]() { return window().aspect(); });

    m_session.device = &input;
    m_session.actions = &inputMap;
    m_session.router = &router;
    m_session.pointer = &router.pointer();
    m_session.renderer = &renderer();
    m_session.cutscene = &m_cutscene;
    m_session.window = &window();
    m_session.scenes = m_scenes.get();
    m_session.afterSceneLoad = [this]() { afterSceneLoad(); };

    {
        mh::BehaviourCreateContext ctx;
        ctx.input = &input;
        ctx.scene = &scene();
        ctx.actions = &inputMap;
        ctx.pointer = &router.pointer();
        ctx.session = &m_session;
        scene().setBehaviourCreateContext(std::move(ctx));
    }

    // Bind before the startup UI document is instantiated. Buttons copy the action then.
    // The load itself waits until onUpdate, after the canvas finishes the click.
    // Same file as the first load: project.json startupScene, then the scenes list,
    // then startup.txt, then scene.json.
    scene().uiActions().bind("new_game", [this]() {
        mh::logInfo("New Game");
        m_pendingScene = mh::pathToUtf8(startupScenePath());
    });
    scene().uiActions().bind("play", [this]() {
        mh::logInfo("Play");
        m_pendingScene = mh::pathToUtf8(startupScenePath());
    });
    scene().uiActions().bind("exit", [this]() {
        mh::logInfo("Exit from main menu");
        m_session.quitRequested = true;
    });
    if (mh::ui::StartupActionBinder bindStartup = mh::ui::startupActionBinder())
    {
        bindStartup(scene().uiActions());
    }

    if (!m_scenes->loadScene(startupScenePath(), mh::LoadMode::Single))
    {
        mh::logError("Could not load the startup scene");
        return false;
    }

    const mh::ProjectSessionScripts sessionScripts =
        mh::loadProjectSessionScripts(mh::contentDir() / "project.json");
    for (const std::string& typeId : sessionScripts.scripts)
    {
        const mh::BehaviourDesc* desc = mh::BehaviourRegistry::instance().find(typeId.c_str());
        if (!desc || !desc->sessionOnly
            || !m_behaviours.addSessionFromRegistry(typeId.c_str(), scene().behaviourCreateContext()))
        {
            mh::logError("Session script '%s' was not created", typeId.c_str());
        }
    }

    afterSceneLoad();
    mh::logInfo("Physics bodies: %d", scene().physics().bodyCount());
    mh::logInfo(
        "Input: actions from input.json. Session scripts come from project.json. F1: G-buffer debug. F2: quad overdraw. F11 reloads scene.json when DevCommands is running. F12: debug stats.");
    if (m_debugPort != 0)
    {
        std::string debugError;
        if (!m_debugHost.start(m_debugPort, debugError))
        {
            mh::logError("Debug port: %s", debugError.c_str());
        }
    }
    return true;
}

bool Game::debugWorldPaused() const
{
    // A cutscene that asks for it stops the world too.
    return (m_session.paused && m_debugStepFrames == 0) || m_cutscene.pausesWorld();
}

std::string Game::debugStatsText()
{
    const mh::FrameStats& s = renderer().lastFrameStats();
    const float ms = s.dtSeconds * 1000.f;
    char buf[1024];
    std::snprintf(
        buf,
        sizeof(buf),
        "DEBUG STATS (F12)\n"
        "Renderer: %s\n"
        "Window: %dx%d\n"
        "FPS: %.1f\n"
        "Frame: %.2f ms\n"
        "Draws: %u\n"
        "  Opaque: %u\n"
        "  Transparent: %u\n"
        "  Shadow: %u\n"
        "  UI: %u\n"
        "  Pass: %u\n"
        "Triangles: %u\n"
        "Lights: %u\n"
        "Frustum: %u\n"
        "Occluded: %u\n"
        "GPU ms\n"
        "  Geometry: %.2f\n"
        "  Shadow: %.2f\n"
        "  Light: %.2f\n"
        "  Bloom: %.2f\n"
        "  Post: %.2f\n"
        "CPU ms\n"
        "  Update: %.2f\n"
        "  Record: %.2f\n"
        "  Fence: %.2f\n"
        "  Present: %.2f",
        renderer().name(),
        window().width(),
        window().height(),
        s.fpsSmoothed,
        ms,
        s.drawCalls,
        s.drawsOpaque,
        s.drawsTransparent,
        s.drawsShadow,
        s.drawsUi,
        s.drawsPass,
        s.triangles,
        s.lights,
        s.culledFrustum,
        s.culledOcclusion,
        s.gpuGeometryMs,
        s.gpuShadowMs,
        s.gpuLightMs,
        s.gpuBloomMs,
        s.gpuPostMs,
        s.cpuUpdateMs,
        s.cpuRecordMs,
        s.cpuFenceMs,
        s.cpuPresentMs);
    return buf;
}

void Game::flushDebugHost()
{
    if (!m_debugHost.listening())
    {
        return;
    }
    m_debugHost.flush([this](const nlohmann::json& request) { return handleDebugRequest(request); });
}

nlohmann::json Game::replayStatus() const
{
    const char* mode = "idle";
    if (m_replay.mode == ReplayMode::Recording || m_replay.arm == ReplayMode::Recording)
    {
        mode = "recording";
    }
    else if (m_replay.mode == ReplayMode::Playing || m_replay.arm == ReplayMode::Playing)
    {
        mode = "playing";
    }
    return nlohmann::json{
        {"mode", mode},
        {"frame", m_replay.index},
        {"count", static_cast<int>(m_replay.frames.size())},
        {"cap", kReplayFrameCap},
        {"capped", m_replay.capped},
    };
}

void Game::finishReplay(bool capped)
{
    m_replay.mode = ReplayMode::Idle;
    m_replay.arm = ReplayMode::Idle;
    m_replay.load = false;
    m_replay.seed = false;
    m_replay.hold = false;
    if (capped)
    {
        m_replay.capped = true;
    }
    scene().physics().setSingleThreaded(false);
    scene().physics().resetStepClock();
    resetFixedClock();
    if (capped)
    {
        mh::logInfo("Replay tape full (%d frames)", static_cast<int>(m_replay.frames.size()));
    }
}

void Game::loadReplayScene()
{
    if (!m_replay.load)
    {
        return;
    }
    m_replay.load = false;
    m_pendingScene.clear();
    const std::string relative = mh::pathToUtf8(startupScenePath());
    if (!m_scenes || !m_scenes->loadScene(relative, mh::LoadMode::Single))
    {
        mh::logError("Replay could not load the startup scene");
        finishReplay(false);
        return;
    }
    if (m_session.afterSceneLoad)
    {
        m_session.afterSceneLoad();
    }
    if (m_replay.mode != ReplayMode::Idle)
    {
        scene().physics().setSingleThreaded(true);
        scene().physics().resetStepClock();
    }
}

nlohmann::json Game::handleReplay(const nlohmann::json& request)
{
    auto fail = [](const char* message) {
        return nlohmann::json{{"status", "error"}, {"message", message}};
    };
    if (!request.contains("action") || !request["action"].is_string())
    {
        return fail("bad_value");
    }
    const std::string action = request["action"].get<std::string>();
    if (action == "status")
    {
        return replayStatus();
    }
    if (action == "record")
    {
        if (m_replay.mode == ReplayMode::Playing || m_replay.arm == ReplayMode::Playing)
        {
            return fail("playing");
        }
        m_replay.frames.clear();
        m_replay.frames.reserve(static_cast<std::size_t>(kReplayFrameCap));
        m_replay.capped = false;
        m_replay.index = 0;
        m_replay.arm = ReplayMode::Recording;
        m_replay.mode = ReplayMode::Recording;
        m_replay.load = false;
        mh::logInfo("Replay recording");
        return replayStatus();
    }
    if (action == "play")
    {
        if (m_replay.mode == ReplayMode::Recording || m_replay.arm == ReplayMode::Recording)
        {
            return fail("recording");
        }
        if (m_replay.frames.empty())
        {
            return fail("empty");
        }
        m_replay.arm = ReplayMode::Playing;
        m_replay.mode = ReplayMode::Playing;
        m_replay.index = 0;
        m_replay.load = false;
        mh::logInfo("Replay playing (%d frames)", static_cast<int>(m_replay.frames.size()));
        return replayStatus();
    }
    if (action == "stop")
    {
        const bool active = m_replay.mode != ReplayMode::Idle || m_replay.arm != ReplayMode::Idle;
        finishReplay(false);
        if (active)
        {
            mh::logInfo("Replay stopped");
        }
        return replayStatus();
    }
    return fail("bad_value");
}

void Game::applyDebugDevice()
{
    mh::Input next;
    next.setRelativeCapture(input.relativeCapture());
    const float x = m_debugDevice.hasX ? m_debugDevice.x : input.mouseX();
    const float y = m_debugDevice.hasY ? m_debugDevice.y : input.mouseY();
    next.onMouseMove(x, y, m_debugDevice.dx, m_debugDevice.dy);
    next.onMouseWheel(m_debugDevice.wheelX, m_debugDevice.wheelY);
    if (!m_debugDevice.text.empty())
    {
        next.onTextInput(m_debugDevice.text.c_str());
    }
    for (int code = 0; code < mh::Input::kScancodeCount; ++code)
    {
        if (!m_debugDevice.scanDown[code])
        {
            continue;
        }
        const bool edge = !m_debugDevice.chained || !m_debugDevice.prevScan[code];
        next.setScancodeState(code, true, edge);
        const mh::Key key = mh::keyFromScancode(code);
        if (key != mh::Key::Count)
        {
            next.setKeyState(key, true, edge);
        }
    }
    for (int button = 0; button < static_cast<int>(mh::MouseButton::Count); ++button)
    {
        if (!m_debugDevice.mouseDown[button])
        {
            continue;
        }
        const bool edge = !m_debugDevice.chained || !m_debugDevice.prevMouse[button];
        next.setMouseButtonState(static_cast<mh::MouseButton>(button), true, edge);
    }
    if (m_debugDevice.pad)
    {
        next.onGamepadConnected(0, true);
        for (int button = 0; button < static_cast<int>(mh::GamepadButton::Count); ++button)
        {
            const bool down = m_debugDevice.padDown[button];
            const bool edge = down && (!m_debugDevice.chained || !m_debugDevice.prevPad[button]);
            next.setGamepadButtonState(0, static_cast<mh::GamepadButton>(button), down, edge);
        }
        for (int axis = 0; axis < static_cast<int>(mh::GamepadAxis::Count); ++axis)
        {
            next.onGamepadAxis(0, static_cast<mh::GamepadAxis>(axis), m_debugDevice.padAxis[axis]);
        }
    }
    std::memcpy(m_debugDevice.prevPad, m_debugDevice.padDown, sizeof(m_debugDevice.prevPad));
    std::memcpy(m_debugDevice.prevScan, m_debugDevice.scanDown, sizeof(m_debugDevice.prevScan));
    std::memcpy(m_debugDevice.prevMouse, m_debugDevice.mouseDown, sizeof(m_debugDevice.prevMouse));
    m_debugDevice.chained = true;
    m_debugDevice.armed = false;
    input = std::move(next);
}

void Game::beforeInputEvaluate()
{
    const bool playing = m_replay.mode == ReplayMode::Playing || m_replay.arm == ReplayMode::Playing;
    if (playing || !m_debugDevice.armed)
    {
        if (m_debugDevice.armed)
        {
            m_debugDevice.armed = false;
        }
        m_debugDevice.chained = false;
    }
    else
    {
        applyDebugDevice();
    }

    const bool simulating = !debugWorldPaused();
    if (!simulating)
    {
        if (m_replay.mode != ReplayMode::Idle || m_replay.arm != ReplayMode::Idle)
        {
            m_replay.hold = true;
        }
        return;
    }

    if (m_replay.hold)
    {
        m_replay.hold = false;
        scene().physics().resetStepClock();
        resetFixedClock();
    }

    if (m_replay.arm != ReplayMode::Idle)
    {
        const ReplayMode starting = m_replay.arm;
        m_replay.arm = ReplayMode::Idle;
        m_replay.mode = starting;
        m_replay.load = true;
        m_replay.index = 0;
        m_replay.seed = true;
        m_replay.hold = false;
        if (starting == ReplayMode::Recording)
        {
            m_replay.frames.clear();
            m_replay.capped = false;
        }
        scene().physics().setSingleThreaded(true);
        scene().physics().resetStepClock();
        resetFixedClock();
    }

    if (m_replay.mode == ReplayMode::Idle)
    {
        return;
    }

    if (m_replay.mode == ReplayMode::Playing)
    {
        if (m_replay.index < 0 || m_replay.index >= static_cast<int>(m_replay.frames.size()))
        {
            const int count = static_cast<int>(m_replay.frames.size());
            finishReplay(false);
            mh::logInfo("Replay finished (%d frames)", count);
            return;
        }
        input = m_replay.frames[static_cast<std::size_t>(m_replay.index)];
        ++m_replay.index;
    }

    if (m_replay.seed)
    {
        inputMap.noteHeld(input);
        m_replay.seed = false;
    }

    if (m_replay.mode == ReplayMode::Recording)
    {
        if (static_cast<int>(m_replay.frames.size()) >= kReplayFrameCap)
        {
            finishReplay(true);
            return;
        }
        m_replay.frames.push_back(input);
        m_replay.index = static_cast<int>(m_replay.frames.size());
    }

    setSimulationDelta(1.f / 60.f);
}

void Game::afterPresent()
{
    finishPresentedCapture();
}

bool Game::onUpdate()
{
    if (m_session.quitRequested)
    {
        return false;
    }

    // Before the tick, so pause and step cover this whole frame.
    flushDebugHost();

    if (m_scenes)
    {
        m_scenes->dispatchAsyncCallbacks();
    }

    if (m_replay.load)
    {
        loadReplayScene();
    }

    if (!m_pendingScene.empty())
    {
        const std::string relative = std::move(m_pendingScene);
        m_pendingScene.clear();
        if (!m_scenes || !m_scenes->loadScene(relative, mh::LoadMode::Single))
        {
            mh::logError("Could not load %s", relative.c_str());
        }
        else if (m_session.afterSceneLoad)
        {
            m_session.afterSceneLoad();
        }
    }

    const float dt = time.deltaTime();

    // Before the world's pause is read: the cutscene may end, or be skipped, this frame.
    // What is pressed while it plays, the press that skips it too, is not the game's: a
    // pause menu would open on the Escape that skipped it.
    const bool cutsceneHadInput = m_cutscene.playing();
    m_cutscene.update(dt, &inputMap, &input);
    if (cutsceneHadInput)
    {
        inputMap.silence();
    }

    // Router already fed canvases. Session behaviours (pause, dev keys) tick even while paused.
    // tickWorld follows the primary running flag so a parked startup scene stays still.
    const bool paused = debugWorldPaused();
    // Videos hold with their world: nothing updates them then, and their sound would go on.
    if (m_scenes)
    {
        for (const mh::WorldEntry& entry : m_scenes->worlds())
        {
            const bool hold = paused || !entry.running;
            if (entry.scene && entry.scene->videosHeld() != hold)
            {
                entry.scene->setVideosHeld(hold);
            }
        }
    }
    else if (scene().videosHeld() != paused)
    {
        scene().setVideosHeld(paused);
    }
    m_behaviours.update(dt, paused, primaryWorldRunning());

    if (m_scenes)
    {
        m_scenes->ui().update(dt);
    }
    if (m_session.pauseCanvas)
    {
        m_session.pauseCanvas->update(dt);
    }
    shownScene().uiCanvas().update(dt);

    // Running owned worlds. Primary still updates via BaseGame after onUpdate.
    if (m_scenes)
    {
        m_scenes->updateAdditives(dt, paused);
    }

    // Build HUD off the draw path (F12 rising edge / first onUpdate while visible).
    // Never create GPU resources in onDraw — Font::load + createTexture mid-frame hitch.
    if (debugStatsVisible())
    {
        if (!m_debugStatsWasVisible)
        {
            m_debugStatsLoadFailed = false;
        }
        m_debugStatsWasVisible = true;
        if (!m_debugStatsLoadFailed)
        {
            ensureDebugStatsHud();
        }
        updateDebugStatsHud();
    }
    else
    {
        m_debugStatsWasVisible = false;
    }

    scene().flushDestroyed();
    if (m_scenes)
    {
        for (const mh::WorldEntry& entry : m_scenes->worlds())
        {
            if (entry.scene && entry.scene != &scene())
            {
                entry.scene->flushDestroyed();
            }
        }
    }
    // Its picture goes up now: nothing is made on the GPU while the frame is drawn.
    m_cutscene.prepare(renderer());
    return true;
}

bool Game::primaryWorldRunning() const
{
    if (!m_scenes || m_scenes->worlds().empty())
    {
        return true;
    }
    return m_scenes->worlds()[0].running;
}

bool Game::simulatePrimaryScene() const
{
    return primaryWorldRunning();
}

mh::Scene& Game::shownScene()
{
    return m_scenes ? m_scenes->viewScene() : scene();
}

mh::Scene* Game::captureScene()
{
    return &shownScene();
}

void Game::drawScene()
{
    if (m_scenes)
    {
        m_scenes->drawRunning(renderer());
        return;
    }
    mh::BaseGame::drawScene();
}

void Game::onFixedUpdate(float fixedDt)
{
    // Counted only. onAfterSceneUpdate pairs each one with a physics tick.
    m_fixedDt = fixedDt;
    ++m_fixedTicksOwed;
}

void Game::runFixedTick(bool paused)
{
    // Session scripts and the level script still tick. World ticks follow running and pause.
    m_behaviours.fixedUpdate(m_fixedDt, paused, primaryWorldRunning());
    if (m_scenes)
    {
        m_scenes->fixedUpdateAdditives(m_fixedDt, paused);
    }
}

void Game::onAfterSceneUpdate(float dt)
{
    const bool paused = debugWorldPaused();
    const int ticks = m_fixedTicksOwed;
    m_fixedTicksOwed = 0;
    // Fixed gameplay then physics, tick by tick, on BaseGame's clock. A force or velocity
    // set in onFixedUpdate lands on exactly one integration step. A fixed tick may load a
    // scene, so the physics calls re-read the running worlds every time.
    for (int i = 0; i < ticks; ++i)
    {
        runFixedTick(paused);
        if (!paused && m_scenes)
        {
            // The frame's ticks tell their contacts in one list (PhysicsWorld::frameContacts).
            m_scenes->tickRunningPhysics(i > 0);
        }
    }
    if (!paused && m_scenes)
    {
        if (ticks == 0)
        {
            // Bodies still follow nodes moved this frame (queries, kinematic targets).
            m_scenes->syncRunningPhysics();
        }
        m_scenes->setRunningPhysicsRemainder(fixedRemainder());
    }
    // Pause keeps the last blended pose. onUpdate already saw the simulated one.
    if (m_scenes)
    {
        m_scenes->primary().localPhysics().publishRenderPoses();
    }
    // Session scripts and the level script still tick. World ticks follow running and pause.
    m_behaviours.lateUpdate(dt, paused, primaryWorldRunning());
    if (m_scenes)
    {
        m_scenes->lateUpdateAdditives(dt, paused);
    }
    if (m_debugStepFrames > 0)
    {
        --m_debugStepFrames;
    }

    // Listener matches the view camera after the joined step and lateUpdate.
    if (mh::Camera* camera = shownScene().camera(); camera && camera->node())
    {
        const mh::Matrix4 world = camera->node()->worldMatrix();
        mh::audio::ListenerPose pose;
        pose.position = camera->worldPosition();
        pose.forward = mh::vector3{-world.m[8], -world.m[9], -world.m[10]}.normalized();
        pose.up = mh::vector3{world.m[4], world.m[5], world.m[6]}.normalized();
        mh::audio::setListener(pose);
    }
}

void Game::onDraw()
{
    // Geometry is drawRunning, from drawScene. UI is the view scene, then the host.
    if (m_session.pauseCanvas)
    {
        m_session.pauseCanvas->submit(renderer());
    }
    shownScene().uiCanvas().submit(renderer());
    if (m_scenes)
    {
        m_scenes->ui().submit(renderer());
    }
    // Over the scene and every canvas.
    m_cutscene.submit(renderer(), renderer().framebufferWidth(), renderer().framebufferHeight());
    // Submit only — HUD is built/updated in onUpdate (no GPU create mid-draw).
    if (debugStatsVisible() && m_debugStatsReady)
    {
        m_debugStatsCanvas.submit(renderer());
    }
}

void Game::onShutDown()
{
    m_debugHost.stop();
    shutdownDebugStatsHud();
    m_cutscene.stop();
    m_cutscene.releaseGpu();
    m_levelScript = nullptr;
    m_behaviours.clear();

    if (m_scenes)
    {
        m_scenes->unloadUi();
        m_scenes.reset();
    }
    scene().destroyGpu(renderer());
}

void Game::ensureDebugStatsHud()
{
    if (m_debugStatsReady)
    {
        return;
    }

    m_debugStatsFont = std::make_unique<mh::ui::Font>();
    const std::filesystem::path facePath = debugStatsFacePath();
    if (facePath.empty() ||
        !m_debugStatsFont->loadFace(renderer(), mh::pathToUtf8(facePath), kDebugStatsFacePx))
    {
        mh::logError(
            "Debug stats: failed to load face '%s'",
            facePath.empty() ? "ui/fonts/DejaVuSans.ttf" : mh::pathToUtf8(facePath).c_str());
        m_debugStatsFont.reset();
        m_debugStatsLoadFailed = true;
        return;
    }

    mh::Image whiteImage;
    whiteImage.width = 1;
    whiteImage.height = 1;
    whiteImage.format = mh::PixelFormat::RGBA8Unorm;
    whiteImage.pixels = {255, 255, 255, 255};
    m_debugStatsWhite = renderer().createTexture(whiteImage);
    if (!m_debugStatsWhite)
    {
        mh::logError("Debug stats: white texture unavailable");
        if (m_debugStatsFont)
        {
            if (mh::Texture* fontTex = m_debugStatsFont->texture())
            {
                renderer().forgetTexture(fontTex);
            }
        }
        m_debugStatsFont.reset();
        m_debugStatsLoadFailed = true;
        return;
    }
    mh::Texture* white = m_debugStatsWhite.get();

    m_debugStatsCanvas.referenceHeight = 1080;
    m_debugStatsCanvas.modal = false;

    // Anchor::None + absolute top-left placement in updateDebugStatsHud (after setScreen).
    m_debugStatsFrame = std::make_unique<mh::ui::SpriteWidget>();
    m_debugStatsFrame->setSize(16.f, 16.f);
    m_debugStatsFrame->anchor = mh::ui::Anchor::None;
    m_debugStatsFrame->depth = 900;
    m_debugStatsFrame->raycastTarget = false;
    m_debugStatsFrame->setTexture(white);
    m_debugStatsFrame->setColor({0.15f, 0.55f, 0.95f});
    m_debugStatsFrame->setAlpha(0.95f);

    m_debugStatsBg = std::make_unique<mh::ui::SpriteWidget>();
    m_debugStatsBg->setSize(14.f, 14.f);
    m_debugStatsBg->anchor = mh::ui::Anchor::None;
    m_debugStatsBg->depth = 901;
    m_debugStatsBg->raycastTarget = false;
    m_debugStatsBg->setTexture(white);
    m_debugStatsBg->setColor({0.04f, 0.05f, 0.08f});
    m_debugStatsBg->setAlpha(0.92f);

    m_debugStatsLabel = std::make_unique<mh::ui::Label>();
    m_debugStatsLabel->setSize(12.f, 12.f);
    m_debugStatsLabel->anchor = mh::ui::Anchor::None;
    m_debugStatsLabel->depth = 902;
    m_debugStatsLabel->raycastTarget = false;
    m_debugStatsLabel->setFont(m_debugStatsFont.get());
    m_debugStatsLabel->setFontSize(kDebugStatsFontPx);
    m_debugStatsLabel->setAlign(mh::ui::LabelAlign::Left);
    m_debugStatsLabel->setEffect(mh::ui::LabelEffect::Shadow);
    m_debugStatsLabel->setEffectColor({0.f, 0.f, 0.f});
    m_debugStatsLabel->setEffectDistance(1.f);
    m_debugStatsLabel->setColor({0.95f, 0.97f, 1.f});
    m_debugStatsLabel->setText("DEBUG");

    m_debugStatsCanvas.panel().add(m_debugStatsFrame.get());
    m_debugStatsCanvas.panel().add(m_debugStatsBg.get());
    m_debugStatsCanvas.panel().add(m_debugStatsLabel.get());
    m_debugStatsReady = true;
}

void Game::updateDebugStatsHud()
{
    if (!m_debugStatsReady || !m_debugStatsLabel)
    {
        return;
    }

    const int screenH = std::max(1, window().height());
    m_debugStatsCanvas.referenceHeight = screenH;
    m_debugStatsCanvas.setScreen(window().width(), screenH);

    const std::string text = debugStatsText();
    m_debugStatsLabel->setText(text);

    const mh::vector2 measured =
        mh::ui::measureTextSize(*m_debugStatsFont, text.c_str(), kDebugStatsFontPx);
    constexpr float kInset = 8.f;
    constexpr float kPad = 6.f;
    constexpr float kBorder = 1.f;
    const float textW = std::max(1.f, measured.x);
    const float textH = std::max(1.f, measured.y);
    const float bgW = textW + kPad * 2.f;
    const float bgH = textH + kPad * 2.f;
    const float frameW = bgW + kBorder * 2.f;
    const float frameH = bgH + kBorder * 2.f;
    const float ch = m_debugStatsCanvas.canvasHeight();
    const float top = ch - kInset;
    m_debugStatsLabel->setSize(textW, textH);
    m_debugStatsLabel->setPosition(kInset + kBorder + kPad, top - kBorder - kPad - textH);
    if (m_debugStatsBg)
    {
        m_debugStatsBg->setSize(bgW, bgH);
        m_debugStatsBg->setPosition(kInset + kBorder, top - kBorder - bgH);
    }
    if (m_debugStatsFrame)
    {
        m_debugStatsFrame->setSize(frameW, frameH);
        m_debugStatsFrame->setPosition(kInset, top - frameH);
    }
    m_debugStatsCanvas.update(0.f);
}

void Game::shutdownDebugStatsHud()
{
    if (!m_debugStatsReady)
    {
        m_debugStatsFont.reset();
        m_debugStatsFrame.reset();
        m_debugStatsBg.reset();
        m_debugStatsLabel.reset();
        return;
    }
    m_debugStatsCanvas.panel().clear();
    m_debugStatsLabel.reset();
    m_debugStatsBg.reset();
    m_debugStatsFrame.reset();
    if (m_debugStatsWhite)
    {
        renderer().forgetTexture(m_debugStatsWhite.get());
        m_debugStatsWhite.reset();
    }
    if (m_debugStatsFont)
    {
        if (mh::Texture* fontTex = m_debugStatsFont->texture())
        {
            renderer().forgetTexture(fontTex);
        }
    }
    m_debugStatsFont.reset();
    m_debugStatsReady = false;
    m_debugStatsLoadFailed = false;
    m_debugStatsWasVisible = false;
}
