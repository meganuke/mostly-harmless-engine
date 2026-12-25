#include "MostlyHarmless/SceneManager.h"
#include "FilesJson.h"

#include "MostlyHarmless/Camera.h"
#include "MostlyHarmless/Light.h"
#include "MostlyHarmless/Log.h"
#include "MostlyHarmless/RenderSystem.h"
#include "Platform.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <atomic>
#include <filesystem>
#include <fstream>
#include <utility>

namespace mh
{

nlohmann::json emptyWorldSceneJson(const std::string& name)
{
    nlohmann::json json = nlohmann::json::object();
    json["name"] = name;
    json["kind"] = "world3d";
    json["assets"] = nlohmann::json::array();
    json["nodes"] = nlohmann::json::array({
        {
            {"name", "Camera"},
            {"position", {0.0, 1.6, 4.0}},
            {"objects", nlohmann::json::array({{{"type", "camera"}}})},
        },
        {
            {"name", "Sun"},
            {"position", {2.0, 4.0, 2.0}},
            // Euler YXZ. -Z aims from this position at the origin.
            {"rotation", {-54.73561031724535, 45.0, 0.0}},
            {"objects",
             nlohmann::json::array({{{"type", "light"},
                                     {"lightType", "directional"},
                                     {"intensity", 1.0},
                                     {"castShadows", true},
                                     {"color", {1.0, 1.0, 1.0}}}})},
        },
    });
    return json;
}

nlohmann::json emptyWorld2dSceneJson(const std::string& name)
{
    nlohmann::json json = nlohmann::json::object();
    json["name"] = name;
    json["kind"] = "world2d";
    json["assets"] = nlohmann::json::array();
    json["nodes"] = nlohmann::json::array({
        {
            {"name", "Camera"},
            {"position", {0.0, 0.0, 10.0}},
            {"objects",
             nlohmann::json::array({{{"type", "camera"},
                                     {"projection", "orthographic"},
                                     {"orthoSize", 5.0}}})},
        },
    });
    return json;
}

namespace
{

std::filesystem::path canonicalResourceKey(const std::string& pathOrId)
{
    std::error_code ec;
    const std::filesystem::path asPath = pathFromUtf8(pathOrId);
    const auto resolved = asPath.is_absolute() ? asPath : resolveResourcePath(asPath);
    const auto canon = std::filesystem::weakly_canonical(resolved, ec);
    if (!ec)
    {
        return canon;
    }
    ec.clear();
    const auto abs = std::filesystem::absolute(resolved, ec);
    if (!ec)
    {
        return abs;
    }
    return resolved;
}

// Prefer fully resolved absolute/canonical path equality (not filename-only).
bool pathKeysMatch(const std::string& stored, const std::string& query)
{
    if (stored.empty() || query.empty())
    {
        return false;
    }
    if (stored == query)
    {
        return true;
    }
    return canonicalResourceKey(stored) == canonicalResourceKey(query);
}

} // namespace

bool peekSceneKind(const std::filesystem::path& path, SceneKind& out, std::string& error)
{
    const auto resolved = resolveResourcePath(path);
    mh::JsonFile file(resolved);
    if (!file)
    {
        error = "failed to open " + pathToUtf8(resolved);
        return false;
    }

    nlohmann::json json;
    try
    {
        file >> json;
    }
    catch (const std::exception& ex)
    {
        error = std::string("parse failed: ") + ex.what();
        return false;
    }

    if (!json.contains("kind"))
    {
        out = SceneKind::World3d;
        return true;
    }
    if (!json["kind"].is_string())
    {
        error = "kind must be a string";
        return false;
    }
    return parseSceneKindString(json["kind"].get<std::string>(), out, &error);
}

SceneManager::SceneManager(Scene& primary, RenderSystem& renderSystem, std::function<float()> aspect)
    : m_primary(&primary)
    , m_renderSystem(renderSystem)
    , m_aspect(std::move(aspect))
{
    ensurePrimaryEntry();
    if (m_primary)
    {
        m_primary->attachToSharedPhysics(m_primary->localPhysics());
    }
}

SceneManager::~SceneManager()
{
    {
        std::lock_guard<std::mutex> lock(m_asyncMutex);
        m_asyncStop = true;
        m_jobs.clear();
    }
    m_asyncCv.notify_all();
    if (m_thread.joinable())
    {
        m_thread.join();
    }
    for (AsyncLoadDelivery& delivery : m_done)
    {
        releaseUndelivered(delivery.load);
    }
    m_done.clear();
    clearOwnedWorlds();
}

void SceneManager::ensurePrimaryEntry()
{
    if (!m_worlds.empty())
    {
        return;
    }
    WorldEntry entry;
    entry.pathOrId = m_primary->sourcePath().empty() ? std::string{} : pathToUtf8(m_primary->sourcePath());
    entry.scene = m_primary;
    entry.owned = nullptr;
    entry.active = true;
    m_worlds.push_back(std::move(entry));
}

void SceneManager::setActiveIndex(std::size_t index)
{
    for (std::size_t i = 0; i < m_worlds.size(); ++i)
    {
        m_worlds[i].active = (i == index);
    }
}

Scene& SceneManager::activeWorld()
{
    for (auto& entry : m_worlds)
    {
        if (entry.active && entry.scene)
        {
            return *entry.scene;
        }
    }
    return *m_primary;
}

const Scene& SceneManager::activeWorld() const
{
    for (const auto& entry : m_worlds)
    {
        if (entry.active && entry.scene)
        {
            return *entry.scene;
        }
    }
    return *m_primary;
}

void SceneManager::destroyOwnedEntry(WorldEntry& entry)
{
    if (entry.behaviours)
    {
        entry.behaviours->clear();
    }
    entry.levelScript = nullptr;
    if (entry.scene)
    {
        if (m_view == entry.scene)
        {
            m_view = nullptr;
        }
        entry.scene->detachFromSharedPhysics();
    }
    if (entry.owned && entry.scene)
    {
        entry.scene->destroyGpu(m_renderSystem);
        entry.owned.reset();
        entry.scene = nullptr;
    }
    entry.behaviours.reset();
}

void SceneManager::clearOwnedWorlds()
{
    m_view = nullptr;
    for (auto& entry : m_worlds)
    {
        if (entry.owned)
        {
            destroyOwnedEntry(entry);
        }
    }
    // Keep only the primary slot.
    WorldEntry primary;
    primary.scene = m_primary;
    primary.pathOrId = m_primary->sourcePath().empty() ? std::string{} : pathToUtf8(m_primary->sourcePath());
    primary.owned = nullptr;
    primary.active = true;
    m_worlds.clear();
    m_worlds.push_back(std::move(primary));
}

WorldEntry* SceneManager::findWorld(const std::string& pathOrId)
{
    for (auto& entry : m_worlds)
    {
        if (pathKeysMatch(entry.pathOrId, pathOrId))
        {
            return &entry;
        }
    }
    return nullptr;
}

const WorldEntry* SceneManager::findWorld(const std::string& pathOrId) const
{
    for (const auto& entry : m_worlds)
    {
        if (pathKeysMatch(entry.pathOrId, pathOrId))
        {
            return &entry;
        }
    }
    return nullptr;
}

bool SceneManager::clearPrimaryContent()
{
    if (!m_aspect)
    {
        return false;
    }
    const std::string name = m_primary->name().empty() ? "Empty" : m_primary->name();
    const auto json = emptyWorldSceneJson(name);
    const auto path = m_primary->sourcePath().empty()
        ? std::filesystem::path("Empty.json")
        : m_primary->sourcePath();
    if (!m_primary->load(json, path, m_renderSystem, m_aspect()))
    {
        logError("SceneManager: failed to clear primary world content");
        return false;
    }
    ensurePrimaryEntry();
    m_worlds[0].pathOrId = pathToUtf8(path);
    m_worlds[0].scene = m_primary;
    return true;
}

bool SceneManager::loadScene(const std::string& pathOrId, LoadMode mode)
{
    return loadScene(pathFromUtf8(pathOrId), mode);
}

bool SceneManager::loadScene(const std::filesystem::path& path, LoadMode mode)
{
    if (!m_aspect)
    {
        logError("SceneManager: aspect getter missing");
        return false;
    }

    const auto resolved = path.is_absolute() ? path : resolveResourcePath(path);
    mh::JsonFile file(resolved);
    if (!file)
    {
        logError("SceneManager: failed to open %s", pathToUtf8(resolved).c_str());
        return false;
    }

    nlohmann::json json;
    try
    {
        file >> json;
    }
    catch (const std::exception& ex)
    {
        logError("SceneManager: failed to parse %s: %s", pathToUtf8(resolved).c_str(), ex.what());
        return false;
    }

    SceneKind kind = SceneKind::World3d;
    if (json.contains("kind"))
    {
        if (!json["kind"].is_string())
        {
            logError("SceneManager: kind must be a string in %s", pathToUtf8(resolved).c_str());
            return false;
        }
        std::string error;
        if (!parseSceneKindString(json["kind"].get<std::string>(), kind, &error))
        {
            logError("SceneManager: %s (%s)", error.c_str(), pathToUtf8(resolved).c_str());
            return false;
        }
    }

    ensurePrimaryEntry();

    if (kind == SceneKind::Ui)
    {
        // Single and Additive ui both replace/reload UiHost (worlds untouched).
        if (!m_ui.loadFromManifest(json, resolved, m_renderSystem, m_uiActions))
        {
            logError("SceneManager: ui load failed: %s", pathToUtf8(resolved).c_str());
            return false;
        }
        logInfo(
            "SceneManager: %s ui loaded '%s'%s",
            mode == LoadMode::Additive ? "Additive" : "Single",
            m_ui.name().c_str(),
            mode == LoadMode::Additive ? " (UiHost replace)" : "");
        return true;
    }

    if (kind != SceneKind::World3d && kind != SceneKind::World2d)
    {
        logError("SceneManager: unhandled kind for %s", pathToUtf8(resolved).c_str());
        return false;
    }
    const char* kindName = sceneKindToString(kind);

    if (mode == LoadMode::Single)
    {
        // Load into primary first. Only on success destroy additives — failed Single
        // must leave owned worlds untouched (and primary is unchanged by Scene::load).
        if (!m_primary->load(json, resolved, m_renderSystem, m_aspect()))
        {
            logError("SceneManager: %s Single load failed: %s", kindName, pathToUtf8(resolved).c_str());
            return false;
        }
        clearOwnedWorlds();
        ensurePrimaryEntry();
        m_worlds[0].pathOrId = pathToUtf8(resolved);
        m_worlds[0].scene = m_primary;
        setActiveIndex(0);
        logInfo("SceneManager: Single %s loaded '%s' (active)", kindName, m_primary->name().c_str());
        return true;
    }

    // Additive world3d — new load becomes active; primary stays.
    const std::string resolvedKey = pathToUtf8(resolved);
    const std::string requestedKey = pathToUtf8(path);
    if (findWorld(resolvedKey) || findWorld(requestedKey))
    {
        logInfo(
            "SceneManager: Additive world already loaded (%s); setting active",
            resolvedKey.c_str());
        return setActiveWorld(resolvedKey) || setActiveWorld(requestedKey);
    }

    // Same order as the async worker. ~Node calls behaviourSystem(), so the system
    // is declared first and outlives the scene if this frame unwinds.
    auto behaviours = std::make_unique<BehaviourSystem>();
    auto owned = std::make_unique<Scene>();
    owned->uiActions().copyFrom(m_primary->uiActions());
    owned->setBehaviourSystem(behaviours.get());
    BehaviourCreateContext ctx = m_primary->behaviourCreateContext();
    ctx.scene = owned.get();
    owned->setBehaviourCreateContext(ctx);
    if (!owned->load(json, resolved, m_renderSystem, m_aspect()))
    {
        logError("SceneManager: %s Additive load failed: %s", kindName, pathToUtf8(resolved).c_str());
        behaviours->clear();
        owned->destroyGpu(m_renderSystem);
        owned.reset();
        behaviours.reset();
        return false;
    }

    Behaviour* level = nullptr;
    const std::string typeId = owned->levelScript();
    if (!typeId.empty())
    {
        level = behaviours->addSessionFromRegistry(
            typeId.c_str(),
            owned->behaviourCreateContext(),
            owned->levelScriptFields());
        if (!level)
        {
            logError("Level script '%s' was not created", typeId.c_str());
        }
    }

    WorldEntry entry;
    entry.pathOrId = pathToUtf8(resolved);
    entry.scene = owned.get();
    entry.owned = std::move(owned);
    entry.behaviours = std::move(behaviours);
    entry.levelScript = level;
    if (entry.scene && entry.behaviours)
    {
        entry.scene->setBehaviourSystem(entry.behaviours.get());
    }
    entry.active = false;
    m_worlds.push_back(std::move(entry));
    if (m_worlds.back().scene && m_worlds.back().running)
    {
        m_worlds.back().scene->attachToSharedPhysics(m_primary->localPhysics());
    }
    setActiveIndex(m_worlds.size() - 1);
    logInfo(
        "SceneManager: Additive %s loaded '%s' (active, worlds=%zu)",
        kindName,
        m_worlds.back().scene->name().c_str(),
        m_worlds.size());
    return true;
}

bool SceneManager::unloadScene(const std::string& pathOrId)
{
    ensurePrimaryEntry();
    WorldEntry* entry = findWorld(pathOrId);
    if (!entry)
    {
        logError("SceneManager: unloadScene - no world matching '%s'", pathOrId.c_str());
        return false;
    }

    const bool wasActive = entry->active;
    const bool isPrimary = (entry->scene == m_primary);

    if (isPrimary)
    {
        // Cannot destroy primary pointer — clear content; keep slot.
        if (!clearPrimaryContent())
        {
            return false;
        }
        logInfo("SceneManager: primary world cleared (slot kept)");
        if (wasActive || m_worlds.size() == 1)
        {
            setActiveIndex(0);
        }
        return true;
    }

    // Owned additive — destroy.
    const std::string name = entry->scene ? entry->scene->name() : pathOrId;
    destroyOwnedEntry(*entry);
    m_worlds.erase(
        std::remove_if(
            m_worlds.begin(),
            m_worlds.end(),
            [](const WorldEntry& e) { return e.scene == nullptr && e.owned == nullptr; }),
        m_worlds.end());
    ensurePrimaryEntry();

    if (wasActive)
    {
        // Prefer primary as the new active world.
        setActiveIndex(0);
    }
    else
    {
        // Preserve existing active; if none marked, prefer primary.
        bool anyActive = false;
        for (const auto& e : m_worlds)
        {
            if (e.active)
            {
                anyActive = true;
                break;
            }
        }
        if (!anyActive)
        {
            setActiveIndex(0);
        }
    }

    logInfo("SceneManager: unloaded additive '%s' (worlds=%zu)", name.c_str(), m_worlds.size());
    return true;
}

bool SceneManager::setActiveWorld(const std::string& pathOrId)
{
    ensurePrimaryEntry();
    for (std::size_t i = 0; i < m_worlds.size(); ++i)
    {
        if (pathKeysMatch(m_worlds[i].pathOrId, pathOrId))
        {
            setActiveIndex(i);
            const char* name = m_worlds[i].scene ? m_worlds[i].scene->name().c_str() : "?";
            logInfo("SceneManager: active world -> '%s'", name);
            return true;
        }
    }
    logError("SceneManager: setActiveWorld - no world matching '%s'", pathOrId.c_str());
    return false;
}

bool SceneManager::hasOwnedWorld(const std::string& pathOrId) const
{
    const WorldEntry* entry = findWorld(pathOrId);
    return entry != nullptr && entry->owned != nullptr;
}

void SceneManager::unloadUi()
{
    m_ui.clear();
}

void SceneManager::updateAdditives(float dt, bool paused)
{
    for (auto& entry : m_worlds)
    {
        if (!entry.owned || !entry.scene || !entry.running)
        {
            continue;
        }
        if (entry.behaviours)
        {
            entry.behaviours->update(dt, paused);
        }
        if (!paused)
        {
            entry.scene->update(dt);
        }
    }
}

void SceneManager::fixedUpdateAdditives(float fixedDt, bool paused)
{
    for (auto& entry : m_worlds)
    {
        if (!entry.owned || !entry.running || !entry.behaviours)
        {
            continue;
        }
        entry.behaviours->fixedUpdate(fixedDt, paused);
    }
}

void SceneManager::lateUpdateAdditives(float dt, bool paused)
{
    for (auto& entry : m_worlds)
    {
        if (!entry.owned || !entry.running || !entry.behaviours)
        {
            continue;
        }
        entry.behaviours->lateUpdate(dt, paused);
    }
}

void SceneManager::drawAdditives(RenderSystem& renderSystem)
{
    // Draw owned additives into the same frame using the primary camera when available
    // so sector geometry composites under one view. Falls back to each additive's camera.
    Matrix4 view = Matrix4::identity();
    Matrix4 projection = Matrix4::identity();
    vector3 cameraPos;
    bool havePrimaryCam = false;
    if (Camera* cam = m_primary->camera())
    {
        view = cam->viewMatrix();
        projection = cam->projectionMatrix();
        cameraPos = cam->worldPosition();
        havePrimaryCam = true;
        // The additives are drawn with the primary camera's matrices, as it draws.
        renderSystem.setDrawToFarPlane(cam->drawToFarPlane());
    }

    for (auto& entry : m_worlds)
    {
        if (!entry.owned || !entry.scene || !entry.running)
        {
            continue;
        }
        if (havePrimaryCam)
        {
            entry.scene->draw(renderSystem, view, projection, cameraPos);
        }
        else
        {
            entry.scene->draw(renderSystem);
        }
    }
}

void SceneManager::releaseUndelivered(AsyncSceneLoad& load)
{
    if (load.behaviours)
    {
        load.behaviours->clear();
    }
    load.levelScript = nullptr;
    if (load.scene)
    {
        load.scene->destroyGpu(m_renderSystem);
        // ~Node calls behaviourSystem(). The scene has to go while that object is alive.
        load.scene.reset();
    }
    load.behaviours.reset();
}

bool SceneManager::loadSceneAsync(
    const std::string& pathOrId,
    std::function<void(AsyncSceneLoad&)> onLoaded)
{
    return loadSceneAsync(pathOrId, SceneLoadOptions{}, std::move(onLoaded));
}

bool SceneManager::loadSceneAsync(
    const std::filesystem::path& path,
    std::function<void(AsyncSceneLoad&)> onLoaded)
{
    return loadSceneAsync(pathToUtf8(path), SceneLoadOptions{}, std::move(onLoaded));
}

bool SceneManager::loadSceneAsync(
    const std::string& pathOrId,
    const SceneLoadOptions& options,
    std::function<void(AsyncSceneLoad&)> onLoaded)
{
    const std::filesystem::path path = pathFromUtf8(pathOrId);
    if (path.empty() || !onLoaded || !m_aspect || !m_primary)
    {
        return false;
    }

#if defined(__EMSCRIPTEN__)
    // No worker thread in this player. The load runs here, on the thread that
    // already owns the device, and the callback waits for the next dispatch
    // so the loading overlay can draw first.
    AsyncLoadRequest job;
    job.path = path.is_absolute() ? path : resolveResourcePath(path);
    job.aspect = m_aspect();
    job.actions.copyFrom(m_primary->uiActions());
    job.ctx = m_primary->behaviourCreateContext();
    job.options = options;
    job.onLoaded = std::move(onLoaded);

    AsyncLoadDelivery delivery;
    delivery.onLoaded = std::move(job.onLoaded);
    delivery.load = buildAsyncScene(job, false);
    {
        std::lock_guard<std::mutex> lock(m_asyncMutex);
        m_done.push_back(std::move(delivery));
    }
    logInfo("SceneManager: load queued on the main thread %s", pathToUtf8(job.path).c_str());
    return true;
#else
    AsyncLoadRequest job;
    job.path = path.is_absolute() ? path : resolveResourcePath(path);
    job.aspect = m_aspect();
    job.actions.copyFrom(m_primary->uiActions());
    job.ctx = m_primary->behaviourCreateContext();
    job.options = options;
    job.onLoaded = std::move(onLoaded);

    {
        std::lock_guard<std::mutex> lock(m_asyncMutex);
        if (m_asyncStop)
        {
            return false;
        }
        m_jobs.push_back(std::move(job));
        if (!m_thread.joinable())
        {
            try
            {
                m_thread = std::thread([this]() { asyncWorkerMain(); });
            }
            catch (const std::exception& ex)
            {
                logError("SceneManager: async load thread failed: %s", ex.what());
                if (!m_jobs.empty())
                {
                    m_jobs.pop_back();
                }
                return false;
            }
        }
    }
    m_asyncCv.notify_one();
    logInfo("SceneManager: async load queued %s", pathToUtf8(path).c_str());
    return true;
#endif
}

void SceneManager::dispatchAsyncCallbacks()
{
    std::deque<AsyncLoadDelivery> ready;
    {
        std::lock_guard<std::mutex> lock(m_asyncMutex);
        ready.swap(m_done);
    }
    for (AsyncLoadDelivery& delivery : ready)
    {
        try
        {
            if (delivery.onLoaded)
            {
                delivery.onLoaded(delivery.load);
            }
        }
        catch (const std::exception& ex)
        {
            logError("SceneManager: async load callback failed: %s", ex.what());
        }
        releaseUndelivered(delivery.load);
    }
}

bool SceneManager::adoptScene(AsyncSceneLoad& load, bool running)
{
    if (!load.ok || !load.scene)
    {
        return false;
    }
    ensurePrimaryEntry();
    if (findWorld(load.path))
    {
        logError("SceneManager: adoptScene - world already loaded '%s'", load.path.c_str());
        return false;
    }
    WorldEntry entry;
    entry.pathOrId = load.path;
    entry.scene = load.scene.get();
    entry.owned = std::move(load.scene);
    entry.behaviours = std::move(load.behaviours);
    entry.levelScript = load.levelScript;
    load.levelScript = nullptr;
    entry.active = false;
    entry.running = running;
    if (entry.scene && entry.behaviours)
    {
        entry.scene->setBehaviourSystem(entry.behaviours.get());
    }
    if (running && entry.scene)
    {
        entry.scene->attachToSharedPhysics(m_primary->localPhysics());
    }
    const std::string name = entry.scene->name();
    m_worlds.push_back(std::move(entry));
    logInfo(
        "SceneManager: adopted '%s' running=%s (worlds=%zu)",
        name.c_str(),
        running ? "true" : "false",
        m_worlds.size());
    return true;
}

void SceneManager::setWorldRunning(const std::string& pathOrId, bool running)
{
    WorldEntry* entry = findWorld(pathOrId);
    if (!entry || !entry->scene)
    {
        logError("SceneManager: setWorldRunning - no world matching '%s'", pathOrId.c_str());
        return;
    }
    if (running)
    {
        // The primary is not owned. Resume still has to bind before this returns.
        entry->scene->attachToSharedPhysics(m_primary->localPhysics());
        entry->running = true;
        return;
    }
    entry->scene->detachFromSharedPhysics();
    entry->running = false;
}

Scene& SceneManager::viewScene()
{
    if (m_view)
    {
        for (const auto& entry : m_worlds)
        {
            if (entry.scene == m_view)
            {
                return *m_view;
            }
        }
        m_view = nullptr;
    }
    return *m_primary;
}

const Scene& SceneManager::viewScene() const
{
    if (m_view)
    {
        for (const auto& entry : m_worlds)
        {
            if (entry.scene == m_view)
            {
                return *m_view;
            }
        }
    }
    return *m_primary;
}

bool SceneManager::setViewScene(const std::string& pathOrId)
{
    WorldEntry* entry = findWorld(pathOrId);
    if (!entry || !entry->scene)
    {
        logError("SceneManager: setViewScene - no world matching '%s'", pathOrId.c_str());
        return false;
    }
    m_view = entry->scene;
    logInfo("SceneManager: view -> '%s'", entry->scene->name().c_str());
    return true;
}

bool SceneManager::collectPhysicsRoots(std::vector<Node*>& roots)
{
    roots.clear();
    if (!m_primary)
    {
        return false;
    }
    roots.reserve(m_worlds.size());
    for (auto& entry : m_worlds)
    {
        if (!entry.scene || !entry.running)
        {
            continue;
        }
        const bool participates = entry.scene->physicsEnabled() && entry.scene->physicsStepping();
        if (!participates)
        {
            // The primary flag still decides whether the shared world integrates.
            // A running scene with physics off leaves that world and is not bound this step.
            entry.scene->dropJoinedBodies();
            continue;
        }
        roots.push_back(&entry.scene->root());
    }
    return m_primary->physicsEnabled() && m_primary->physicsStepping();
}

void SceneManager::stepRunningPhysics(float dt)
{
    std::vector<Node*> roots;
    const bool simulate = collectPhysicsRoots(roots);
    if (roots.empty())
    {
        return;
    }
    m_primary->localPhysics().step(dt, roots.data(), static_cast<int>(roots.size()), simulate);
}

void SceneManager::syncRunningPhysics()
{
    std::vector<Node*> roots;
    const bool simulate = collectPhysicsRoots(roots);
    if (roots.empty())
    {
        return;
    }
    m_primary->localPhysics().sync(roots.data(), static_cast<int>(roots.size()), simulate);
}

void SceneManager::tickRunningPhysics(bool sameFrame)
{
    std::vector<Node*> roots;
    const bool simulate = collectPhysicsRoots(roots);
    if (roots.empty())
    {
        return;
    }
    m_primary->localPhysics().tick(roots.data(), static_cast<int>(roots.size()), simulate, sameFrame);
}

void SceneManager::setRunningPhysicsRemainder(float remainder)
{
    if (m_primary)
    {
        m_primary->localPhysics().setStepRemainder(remainder);
    }
}

void SceneManager::drawRunning(RenderSystem& renderSystem)
{
    std::vector<Scene*> running;
    running.reserve(m_worlds.size());
    for (auto& entry : m_worlds)
    {
        if (entry.scene && entry.running)
        {
            running.push_back(entry.scene);
        }
    }
    if (running.empty())
    {
        return;
    }

    Scene& view = viewScene();
    Camera* camera = view.camera();
    if (!camera)
    {
        for (Scene* scene : running)
        {
            scene->draw(renderSystem);
        }
        return;
    }

    const int fbWidth = renderSystem.framebufferWidth();
    const int fbHeight = renderSystem.framebufferHeight();
    camera->setViewportPixels(fbWidth, fbHeight);
    if (view.screenAspect() > 0.f)
    {
        // The frame of a CameraScreen, in the screen's shape.
        camera->setAspect(view.screenAspect());
    }
    else if (fbWidth > 0 && fbHeight > 0)
    {
        camera->setAspect(static_cast<float>(fbWidth) / static_cast<float>(fbHeight));
    }
    renderSystem.setClearColor(camera->background());
    renderSystem.setCullingMask(camera->cullingMask());
    renderSystem.setVisualStyle(view.visualStyle());
    const Matrix4 viewMatrix = camera->viewMatrix();
    const vector3 cameraPosition = camera->worldPosition();
    const Matrix4 projection = camera->projectionMatrix();
    renderSystem.setDrawToFarPlane(camera->drawToFarPlane());
    renderSystem.setViewProjection(viewMatrix, projection);
    renderSystem.setCameraPosition(cameraPosition);

    std::vector<LightData>& lights = m_frameLights;
    lights.clear();
    m_frameLightKeys.clear();
    for (Scene* scene : running)
    {
        scene->appendLights(lights, m_frameLightKeys);
    }
    Frustum frustum = extractFrustum(projection * viewMatrix);
    LightData chosen[kMaxLights];
    int chosenCount = selectFrameLights(
        lights.data(),
        static_cast<int>(lights.size()),
        &frustum,
        cameraPosition,
        chosen,
        std::min(renderSystem.maxFrameLights(), kMaxLights),
        m_frameLightKeys.data(),
        &m_lightSelection);
    chosenCount = addSkyOccluder(
        view.lighting().sky,
        renderSystem.supportsSkyOcclusion(),
        chosen,
        chosenCount,
        std::min(renderSystem.maxFrameLights(), kMaxLights));
    renderSystem.setAmbient(view.lighting().ambient);
    renderSystem.setSky(view.lighting().sky);
    renderSystem.setSoftToon(view.lighting().softToon);
    renderSystem.setWatercolor(view.lighting().watercolor);
    renderSystem.setPencil(view.lighting().pencil);
    renderSystem.setComic(view.lighting().comic);
    renderSystem.setToon(view.lighting().toon);
    renderSystem.setSceneIndirectBounces(view.indirectBounces());
    renderSystem.setFog(view.lighting().fog);
    renderSystem.setLightShafts(view.lighting().lightShafts);
    renderSystem.setColorGrade(view.gradeTexture(renderSystem), view.lighting().grade.strength);
    renderSystem.setColorGradeBlend(
        view.gradeBlendTexture(renderSystem), view.gradeBlend().amount, view.lighting().grade.strength);
    // Before setLights: the backends fill the sky block's picture slots there.
    view.applySkyImage(renderSystem);
    renderSystem.setLights(chosenCount > 0 ? chosen : nullptr, static_cast<std::uint32_t>(chosenCount));

    bool bloom = false;
    BloomSettings bloomSettings;
    if (view.postProcessEnabled() && camera->postProcess().isPassEnabled("bloom"))
    {
        bloom = true;
        bloomSettings = camera->bloomSettings();
    }
    renderSystem.setBloomEnabled(bloom);
    renderSystem.setBloomSettings(bloomSettings);
    {
        // The camera's depth of field and vignette, while its post-processing is on.
        const bool lens = view.postProcessEnabled();
        const bool focus = lens && camera->postProcess().isPassEnabled("depthOfField");
        renderSystem.setDepthOfField(focus, focus ? camera->focusedDepthOfField() : DepthOfFieldSettings{});
        renderSystem.setVignette(
            lens && camera->postProcess().isPassEnabled("vignette") ? camera->vignette().strength : 0.f);
    }

    int aoMode = 0;
    bool cavity = false;
    bool contact = false;
    if (view.postProcessEnabled())
    {
        const ScreenOcclusionRequest occlusion = screenOcclusionRequest(camera->postProcess());
        aoMode = occlusion.aoMode;
        cavity = occlusion.cavity;
        contact = occlusion.contact;
    }
    renderSystem.noteScreenOcclusion(aoMode, cavity, contact);

    for (Scene* scene : running)
    {
        scene->submitGeometry(renderSystem, viewMatrix, cameraPosition, &projection);
    }
}

namespace
{

// Set under m_asyncMutex around buildAsyncScene, including the gap after the job
// leaves the queue and before the result is pushed to m_done.
std::atomic<int> g_asyncSceneBuilds{0};

} // namespace

bool SceneManager::asyncLoadBusy()
{
    std::lock_guard<std::mutex> lock(m_asyncMutex);
    return g_asyncSceneBuilds.load(std::memory_order_relaxed) != 0 || !m_jobs.empty() || !m_done.empty();
}

void SceneManager::asyncWorkerMain()
{
    for (;;)
    {
        AsyncLoadRequest job;
        {
            std::unique_lock<std::mutex> lock(m_asyncMutex);
            m_asyncCv.wait(lock, [this]() { return m_asyncStop || !m_jobs.empty(); });
            if (m_jobs.empty())
            {
                return;
            }
            job = std::move(m_jobs.front());
            m_jobs.pop_front();
            g_asyncSceneBuilds.fetch_add(1, std::memory_order_relaxed);
        }

        AsyncLoadDelivery delivery;
        delivery.onLoaded = std::move(job.onLoaded);
        try
        {
            delivery.load = buildAsyncScene(job);
        }
        catch (...)
        {
            std::lock_guard<std::mutex> lock(m_asyncMutex);
            g_asyncSceneBuilds.fetch_sub(1, std::memory_order_relaxed);
            throw;
        }
        {
            std::lock_guard<std::mutex> lock(m_asyncMutex);
            m_done.push_back(std::move(delivery));
            g_asyncSceneBuilds.fetch_sub(1, std::memory_order_relaxed);
        }
    }
}

AsyncSceneLoad SceneManager::buildAsyncScene(const AsyncLoadRequest& job, bool workerUploads)
{
    AsyncSceneLoad result;
    result.path = pathToUtf8(job.path);

    struct UploadGuard
    {
        RenderSystem* renderer = nullptr;
        ~UploadGuard()
        {
            if (renderer)
            {
                renderer->endWorkerUploads();
            }
        }
    } guard;
    if (workerUploads)
    {
        bool uploads = false;
        try
        {
            uploads = m_renderSystem.beginWorkerUploads();
        }
        catch (const std::exception& ex)
        {
            logError("SceneManager: worker uploads failed: %s", ex.what());
            result.error = ex.what();
            return result;
        }
        if (!uploads)
        {
            result.error = "this renderer cannot upload off the main thread";
            logError("SceneManager: %s (%s)", result.error.c_str(), result.path.c_str());
            return result;
        }
        guard.renderer = &m_renderSystem;
    }

    bool ok = false;
    std::unique_ptr<Scene> scene;
    std::unique_ptr<BehaviourSystem> behaviours;
    Behaviour* level = nullptr;
    try
    {
        behaviours = std::make_unique<BehaviourSystem>();
        scene = std::make_unique<Scene>();
        scene->uiActions().copyFrom(job.actions);
        scene->setBehaviourSystem(behaviours.get());
        BehaviourCreateContext ctx = job.ctx;
        ctx.scene = scene.get();
        scene->setBehaviourCreateContext(ctx);
        if (!job.options.onDemand.empty())
        {
            scene->setOnDemandNodes(job.options.onDemand);
            scene->setLoadReferencedAssetsOnly(true);
        }

        mh::JsonFile file(job.path);
        if (!file)
        {
            result.error = "failed to open " + result.path;
            logError("SceneManager: %s", result.error.c_str());
        }
        else
        {
            nlohmann::json json;
            file >> json;
            SceneKind kind = SceneKind::World3d;
            bool kindOk = true;
            if (json.contains("kind"))
            {
                if (!json["kind"].is_string())
                {
                    kindOk = false;
                    result.error = "kind must be a string";
                    logError("SceneManager: %s in %s", result.error.c_str(), result.path.c_str());
                }
                else
                {
                    std::string error;
                    if (!parseSceneKindString(json["kind"].get<std::string>(), kind, &error))
                    {
                        kindOk = false;
                        result.error = error;
                        logError("SceneManager: %s (%s)", error.c_str(), result.path.c_str());
                    }
                    else if (kind != SceneKind::World3d && kind != SceneKind::World2d)
                    {
                        kindOk = false;
                        result.error = "async load only supports a world";
                        logError("SceneManager: %s (%s)", result.error.c_str(), result.path.c_str());
                    }
                }
            }
            if (kindOk)
            {
                ok = scene->load(json, job.path, m_renderSystem, job.aspect);
                if (!ok && result.error.empty())
                {
                    result.error = "load failed";
                }
            }
        }

        if (ok)
        {
            const std::string typeId = scene->levelScript();
            if (!typeId.empty())
            {
                level = behaviours->addSessionFromRegistry(
                    typeId.c_str(),
                    scene->behaviourCreateContext(),
                    scene->levelScriptFields());
                if (!level)
                {
                    logError("Level script '%s' was not created", typeId.c_str());
                }
            }
        }
    }
    catch (const std::exception& ex)
    {
        logError("SceneManager: async load failed: %s", ex.what());
        result.error = ex.what();
        ok = false;
    }

    if (!ok)
    {
        // Drop GPU names while the upload context is still current.
        // ~Node calls behaviourSystem(), so that object outlives the scene.
        level = nullptr;
        if (behaviours)
        {
            behaviours->clear();
        }
        scene.reset();
        behaviours.reset();
        return result;
    }

    result.ok = true;
    result.scene = std::move(scene);
    result.behaviours = std::move(behaviours);
    result.levelScript = level;
    if (result.scene)
    {
        logInfo("SceneManager: async load ready '%s'", result.scene->name().c_str());
    }
    return result;
}

void SceneManager::retargetPrimary(Scene& scene)
{
    m_primary = &scene;
    ensurePrimaryEntry();
    if (m_worlds.empty())
    {
        return;
    }
    m_worlds[0].scene = m_primary;
    m_worlds[0].owned.reset();
    m_worlds[0].pathOrId = m_primary->sourcePath().empty() ? std::string{} : pathToUtf8(m_primary->sourcePath());
    m_worlds[0].active = true;
    setActiveIndex(0);
}

} // namespace mh
