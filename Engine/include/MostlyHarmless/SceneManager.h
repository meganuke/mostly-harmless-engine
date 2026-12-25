#pragma once

#include "MostlyHarmless/Api.h"
#include "MostlyHarmless/BehaviourSystem.h"
#include "MostlyHarmless/Scene.h"
#include "MostlyHarmless/UiHost.h"

#include <condition_variable>
#include <deque>
#include <filesystem>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include <nlohmann/json.hpp>

namespace mh
{

class RenderSystem;

enum class LoadMode
{
    Single,
    Additive,
};

struct WorldEntry
{
    std::string pathOrId;          // resolved path string used as unload key
    Scene* scene = nullptr;        // non-owning view
    std::unique_ptr<Scene> owned;  // null for the BaseGame primary slot
    // Spawn target. Independent of running and of the view.
    bool active = false;
    // False: loaded, not updated, not drawn, and out of the joined physics step.
    // The primary slot uses the same flag.
    bool running = true;
    // Filled by a blocking Additive load and by adoptScene. The primary slot leaves this empty.
    std::unique_ptr<BehaviourSystem> behaviours;
    Behaviour* levelScript = nullptr;
};

// Empty world3d document: camera plus one directional light. Shared by New Scene and new projects.
MH_API nlohmann::json emptyWorldSceneJson(const std::string& name);
// Empty world2d document: one orthographic camera at (0, 0, 10), Size 5. No sun.
MH_API nlohmann::json emptyWorld2dSceneJson(const std::string& name);

// Peek JSON "kind" only (missing ⇒ World3d). Unknown kind ⇒ false + error.
// Uses parseSceneKindString from Scene.h.
MH_API bool peekSceneKind(
    const std::filesystem::path& path,
    SceneKind& out,
    std::string& error);

// Delivered on the main thread by dispatchAsyncCallbacks. adoptScene moves the
// scene into the resident list. If scene is still set when the callback returns,
// the manager destroys it on the main thread.
struct AsyncSceneLoad
{
    bool ok = false;
    std::string path;
    std::string error;
    std::unique_ptr<Scene> scene;
    std::unique_ptr<BehaviourSystem> behaviours;
    Behaviour* levelScript = nullptr;
};

// How loadSceneAsync reads a scene. With nothing said it reads all of it.
struct SceneLoadOptions
{
    // Names of nodes. The meshes of what hangs from them, and the textures that only those
    // meshes use, stay on disk until Scene::bringMeshes asks for them: for a character with
    // hundreds of pieces that wears a few. The assets that no node names stay there too.
    std::vector<std::string> onDemand;
};

// Multi-world SceneManager: Single + Additive world3d; UiHost for kind:ui.
// Primary BaseGame Scene is always entry 0 (owned == nullptr).
class MH_API SceneManager
{
public:
    SceneManager(Scene& primary, RenderSystem& renderSystem, std::function<float()> aspect);
    ~SceneManager();

    SceneManager(const SceneManager&) = delete;
    SceneManager& operator=(const SceneManager&) = delete;

    // Active world3d (spawns / default context). Falls back to primary.
    Scene& world() { return activeWorld(); }
    const Scene& world() const { return activeWorld(); }
    Scene& activeWorld();
    const Scene& activeWorld() const;
    Scene& primary() { return *m_primary; }
    const Scene& primary() const { return *m_primary; }

    // Camera, clear, mask, style, post, ambient, ui canvas, and the audio listener.
    // A missing or unloaded view falls back to the primary. Does not change running.
    Scene& viewScene();
    const Scene& viewScene() const;
    bool setViewScene(const std::string& pathOrId);

    UiHost& ui() { return m_ui; }
    const UiHost& ui() const { return m_ui; }

    std::size_t worldCount() const { return m_worlds.size(); }
    std::vector<WorldEntry>& worlds() { return m_worlds; }
    const std::vector<WorldEntry>& worlds() const { return m_worlds; }
    // True while an async load is queued, building behaviours, or waiting to be delivered.
    bool asyncLoadBusy();

    // Optional ActionMap used when loading kind:ui manifests (non-owning).
    void setUiActions(const ui::ActionMap* actions) { m_uiActions = actions; }

    bool loadScene(const std::filesystem::path& path, LoadMode mode = LoadMode::Single);
    bool loadScene(const std::string& pathOrId, LoadMode mode = LoadMode::Single);
    bool loadScene(const char* pathOrId, LoadMode mode = LoadMode::Single)
    {
        return loadScene(std::string(pathOrId ? pathOrId : ""), mode);
    }

    // Queues a world load on the upload thread. Does not unload, draw, or tick anything.
    // False when the path is empty, the callback is empty, or the aspect getter is missing.
    // A renderer that cannot upload off-thread reports that through onLoaded (ok == false).
    bool loadSceneAsync(
        const std::filesystem::path& path,
        std::function<void(AsyncSceneLoad&)> onLoaded);
    bool loadSceneAsync(
        const std::string& pathOrId,
        std::function<void(AsyncSceneLoad&)> onLoaded);
    bool loadSceneAsync(const char* pathOrId, std::function<void(AsyncSceneLoad&)> onLoaded)
    {
        return loadSceneAsync(std::string(pathOrId ? pathOrId : ""), std::move(onLoaded));
    }

    bool loadSceneAsync(
        const std::string& pathOrId,
        const SceneLoadOptions& options,
        std::function<void(AsyncSceneLoad&)> onLoaded);

    // Main thread, once per frame, before update and draw. Invokes each onLoaded once.
    void dispatchAsyncCallbacks();

    // Inserts the delivered scene. Does not remove or retarget any other world.
    // False when the load failed or that path is already resident. A duplicate
    // leaves the load with the caller, and leaves running and the view alone.
    // running false keeps it resident without update, draw, or joined physics.
    // running true with physics on puts the bodies in the shared world before return.
    bool adoptScene(AsyncSceneLoad& load, bool running);
    // Primary included. Unknown path logs and returns.
    // running true with physics on binds that scene's bodies before return.
    // running false removes that scene's bodies from the joined world.
    void setWorldRunning(const std::string& pathOrId, bool running);

    // Caller tool. loadSceneAsync does not call this.
    void retargetPrimary(Scene& scene);
    bool unloadScene(const std::string& pathOrId);
    bool setActiveWorld(const std::string& pathOrId);
    // True if an owned (additive) world matches pathOrId via pathKeysMatch.
    bool hasOwnedWorld(const std::string& pathOrId) const;
    void unloadUi();

    // Owned worlds with running == true. Primary updates and draws through BaseGame.
    // paused matches BehaviourSystem::update: session scripts may tick, the scene does not step.
    void updateAdditives(float dt, bool paused = false);
    // paused matches BehaviourSystem::lateUpdate and fixedUpdate.
    void fixedUpdateAdditives(float fixedDt, bool paused = false);
    void lateUpdateAdditives(float dt, bool paused = false);
    void drawAdditives(RenderSystem& renderSystem);
    // One frame: the view camera and state, lights from every running scene, then
    // each running scene's geometry. A view with no camera draws each scene itself.
    void drawRunning(RenderSystem& renderSystem);
    // One step of the startup scene's world. A running scene with physics off does not
    // contribute its root. No roots: no step.
    void stepRunningPhysics(float dt);
    // Caller-clocked variants (PhysicsWorld::sync / tick) over the same roots. Each call
    // re-reads the startup scene and its roots, so a fixed tick may load or unload scenes
    // between them. sameFrame: the tick follows another of the same frame, so the contacts
    // the ticks before it told stay in PhysicsWorld::frameContacts.
    void syncRunningPhysics();
    void tickRunningPhysics(bool sameFrame = false);
    // Interpolation fraction for the startup world after the frame's ticks.
    void setRunningPhysicsRemainder(float remainder);

private:
    // Roots of the running scenes that join the startup world. Returns the simulate flag.
    bool collectPhysicsRoots(std::vector<Node*>& roots);

    struct AsyncLoadRequest
    {
        std::filesystem::path path;
        float aspect = 1.f;
        ui::ActionMap actions;
        BehaviourCreateContext ctx;
        SceneLoadOptions options;
        std::function<void(AsyncSceneLoad&)> onLoaded;
    };

    struct AsyncLoadDelivery
    {
        AsyncSceneLoad load;
        std::function<void(AsyncSceneLoad&)> onLoaded;
    };

    void ensurePrimaryEntry();
    void clearOwnedWorlds();
    void destroyOwnedEntry(WorldEntry& entry);
    WorldEntry* findWorld(const std::string& pathOrId);
    const WorldEntry* findWorld(const std::string& pathOrId) const;
    void setActiveIndex(std::size_t index);
    bool clearPrimaryContent();
    void asyncWorkerMain();
    AsyncSceneLoad buildAsyncScene(const AsyncLoadRequest& job, bool workerUploads = true);
    void releaseUndelivered(AsyncSceneLoad& load);

    Scene* m_primary = nullptr;
    Scene* m_view = nullptr;
    RenderSystem& m_renderSystem;
    std::function<float()> m_aspect;
    UiHost m_ui;
    const ui::ActionMap* m_uiActions = nullptr;
    std::vector<WorldEntry> m_worlds;
    // Reused by drawRunning every frame.
    std::vector<LightData> m_frameLights;
    std::vector<std::uint64_t> m_frameLightKeys;
    LightSelectionState m_lightSelection;

    std::mutex m_asyncMutex;
    std::condition_variable m_asyncCv;
    std::deque<AsyncLoadRequest> m_jobs;
    std::deque<AsyncLoadDelivery> m_done;
    bool m_asyncStop = false;
    std::thread m_thread;
};

} // namespace mh
