# Scene management

`SceneManager` loads scene files, keeps several worlds loaded at once, and decides which of them update, draw and take part in physics. This file covers the kinds of scene, loading and unloading, the difference between `activeWorld()` and `BaseGame::scene()`, the per-frame work for each world, and the scene file commands of the editor.

## Scene kinds

A scene file states its kind in the JSON key `kind`.

| `kind` | Where it loads | Notes |
|--------|------|-------|
| `world3d` (the default when the key is missing) | The `mh::Scene` list | Drawn into the g-buffer. Running scenes share the startup scene's `PhysicsWorld`. Loaded with `Scene::load`. |
| `world2d` | The `mh::Scene` list | Same load, update and draw as `world3d`. A new scene has one orthographic camera (Size 5) at `(0, 0, 10)` and no sun. |
| `ui` | `mh::UiHost` | A UI document and a canvas. It has no physics and submits no geometry. |

An unknown `kind` fails the load. `Scene::save` writes `"kind": "world3d"`, `"world2d"` or `"ui"`.

`peekSceneKind(path, out, error)` reads only the kind of a file.

## Several worlds at once

`SceneManager` keeps a `std::vector<WorldEntry>`:

- **Entry 0 is the primary world.** It is a non-owning view of the `Scene` that `BaseGame` owns (`owned == nullptr`). It is never destroyed. Unloading it clears its content into a minimal empty `world3d` and keeps the slot.
- **The other entries are additive worlds.** Each is a `std::unique_ptr<Scene>` owned by the manager. While an additive world is running, its colliders live in the startup scene's `PhysicsWorld`.

```cpp
enum class LoadMode { Single, Additive };

struct WorldEntry {
  std::string pathOrId;          // resolved path string (the unload key)
  Scene* scene = nullptr;        // non-owning view
  std::unique_ptr<Scene> owned;  // null for the primary
  bool active = false;           // spawn target; not the camera and not the simulation
  bool running = true;           // false: no update, no draw, no joined physics
  std::unique_ptr<BehaviourSystem> behaviours; // filled by an Additive load and by adoptScene
  Behaviour* levelScript = nullptr;
};
```

Three things are independent for each world:

| Property | Meaning | Set with |
|----------|---------|----------|
| Active | The world that spawns and tools target | `setActiveWorld(pathOrId)` |
| Running | The world updates, draws and joins the physics step | `setWorldRunning(pathOrId, running)` |
| View | The one scene that supplies the camera and the UI | `setViewScene(pathOrId)` |

## Load and unload

| Call | Behaviour |
|------|----------|
| `loadScene(path, Single)`, `world3d` or `world2d` | Loads into the primary first. On success it destroys the additive worlds, makes the primary active, and resets the view to the primary. On failure the additive worlds and the primary stay as they were. The `UiHost` is kept in both cases. |
| `loadScene(path, Additive)`, `world3d` or `world2d` | Creates an owned `Scene`, loads it, adds an entry, and joins it to the startup physics. The new world becomes active. The primary stays. |
| `loadScene(path, *)`, `ui` | Replaces or reloads the `UiHost` only. The worlds are untouched. An additive load of a `ui` scene replaces it too. |
| `unloadScene(pathOrId)`, additive | Detaches its bodies, calls `destroyGpu`, and erases the entry. If it was active, the primary becomes active. If it was the view, the view falls back to the primary. |
| `unloadScene(pathOrId)`, primary | Clears the primary's content, leaving a minimal empty scene. The slot is kept. |
| `unloadUi()` | Unloads the `ui` scene. |

`unloadScene`, `setActiveWorld`, `setWorldRunning`, `setViewScene` and `hasOwnedWorld` find a world by its path. Two paths match when they are the same canonical path (`resolveResourcePath`, then `weakly_canonical`). A file name alone is not enough.

`setWorldRunning` accepts the primary too. An unknown path is logged and nothing changes. Turning a world on, with physics on, binds its bodies before the call returns. Turning it off removes its bodies from the joined world.

### Loading in the background

`loadSceneAsync(path, onLoaded)` queues a world load on the upload thread. It does not unload, draw or tick anything.

- It returns false when the path is empty, the callback is empty, or the aspect getter is missing.
- A renderer that cannot upload off the main thread reports that through `onLoaded`, with `ok == false`.
- `dispatchAsyncCallbacks()` runs on the main thread once per frame, before update and draw, and calls each `onLoaded` once. The game calls it at the start of its update.
- `asyncLoadBusy()` is true while a load is queued, building its behaviours, or waiting to be delivered.

`loadSceneAsync(path, options, onLoaded)` takes a `SceneLoadOptions`. `options.onDemand` names nodes whose meshes and textures stay on disk until `Scene::bringMeshes` asks for them; `Scene::releaseMeshes` is the way back. See `guide/project.md`, "Loading part of a scene".

The callback receives an `AsyncSceneLoad` (`ok`, `path`, `error`, `scene`, `behaviours`, `levelScript`). To keep the scene, call `adoptScene(load, running)` inside the callback:

- It inserts the delivered scene. It does not remove or retarget any other world.
- It returns false when the load failed or that path is already loaded. In that case the load stays with the caller, and running and the view are left alone.
- `running` false keeps the scene loaded without update, draw or joined physics.
- `running` true, with physics on, puts the bodies in the shared world before the call returns.

If `scene` is still set when the callback returns, the manager destroys it on the main thread.

## `activeWorld()` and `BaseGame::scene()`

| API | Meaning |
|-----|---------|
| `BaseGame::scene()` | Always the primary world (entry 0). Gameplay systems that need the playable character bind here. |
| `SceneManager::primary()` | The same primary world, from the manager. |
| `SceneManager::activeWorld()` / `world()` | The world marked active: the context for spawns and tools. An additive load makes the new world active, and the primary stays loaded. Falls back to the primary. |
| `SceneManager::viewScene()` | The scene that supplies the camera and the UI. |

The sample `PlayerMotor` binds to the `Player` node of the primary world through `BaseGame::scene()`. It does not follow `activeWorld()` or `viewScene()` when another world is shown.

Running worlds share one physics step and one frame. Treat `activeWorld()` as the spawn context only.

## Update, view, draw and physics

### Update

Every running world updates. The primary updates through `BaseGame`, which asks `simulatePrimaryScene()`; the game answers with the `running` flag of the primary slot. Owned worlds update through `updateAdditives(dt, paused)`. A world that is not running does not tick.

`fixedUpdateAdditives` and `lateUpdateAdditives` run the fixed and late ticks of the behaviours of the owned worlds. `paused` has the same meaning as in `BehaviourSystem::update`: session scripts may tick, and the scene does not step.

### View

The view is one scene: `viewScene()` and `setViewScene(pathOrId)`. It supplies:

- the camera
- the clear color
- the culling mask
- the visual style
- post-processing
- the ambient light
- that scene's UI canvas
- the audio listener

Setting the view does not unload anything and does not change `running`. A view that is missing or unloaded falls back to the primary.

### Draw

`drawRunning(renderer)` builds one frame:

1. Lights are gathered from every running scene.
2. `selectFrameLights` keeps at most `kMaxLights` (512), or fewer when the renderer's `maxFrameLights()` is lower.
3. `setLights` runs once.
4. Each running scene submits its geometry with the view camera.

A view that is not running still supplies the camera and the UI. Its geometry and its lights are left out. A view with no camera makes each scene draw itself.

### Physics

All running scenes share the startup scene's `PhysicsWorld`. A running root takes part when both its `physicsEnabled` and `physicsStepping` flags are on. A scene with either flag off is unbound, and a raycast does not see it. With no participating roots there is no step. The primary's flag still decides whether that world integrates.

The manager offers two ways to advance it:

| Call | Use |
|------|-----|
| `stepRunningPhysics(dt)` | One step of the shared world. It accumulates `dt` and runs fixed ticks itself. |
| `syncRunningPhysics()`, `tickRunningPhysics()`, `setRunningPhysicsRemainder(remainder)` | For a caller that keeps the clock. `tickRunningPhysics` integrates exactly one fixed tick. `syncRunningPhysics` makes bodies follow the nodes that moved, without integrating. `setRunningPhysicsRemainder` sets the interpolation fraction after the frame's ticks. |

Each of these calls reads the startup scene and its roots again, so a fixed tick may load or unload scenes between two of them.

The game uses the second way. In `onAfterSceneUpdate` it runs, for each fixed tick of 1/60 s the frame owes, the behaviours' `onFixedUpdate` and then one `tickRunningPhysics()`. A frame that owes no tick calls `syncRunningPhysics()`. See `docs/game-behaviours.md`, Tick order.

The editor does not advance physics. It calls `setPhysicsStepping(false)` on its scene. `Scene::update` still advances animation and particles there, and the physics call does not integrate.

### Example

```cpp
scenes.loadScene("scene.json", LoadMode::Single);
scenes.loadScene("level2.json", LoadMode::Additive);
scenes.setViewScene("scene.json");
scenes.setWorldRunning("level2.json", true);
scenes.updateAdditives(dt);
scenes.stepRunningPhysics(dt);
scenes.drawRunning(renderer);
scenes.unloadScene("level2.json");
```

## Scene files in the editor

The File menu works on the open scene path, `scene.json` by default.

| Item | Behaviour |
|------|----------|
| **New Scene…** | A dialog asks for a name and a kind. `world3d` replaces the editor's scene with an empty one that has a camera and a light, with no path yet. `world2d` gives one orthographic camera and no sun. `ui` opens a save dialog and writes a UI manifest (`kind: ui` and `document`); it does not clear the open world. |
| **Open Scene…** | A native `*.json` dialog. The editor reads the kind with `peekSceneKind`. A `world3d` or `world2d` file loads with `scene().load`. A `ui` file opens its document: the manifest's `document`, or the file itself. |
| **Save** (Ctrl+S) | `scene().save()` for the open world, with its kind written. |
| **Save As Scene…** | A dialog, then `scene().save(path)`. The open path changes to the new file. |

Through MCP the same operations are `new_scene`, `load_scene` and `save_scene`. See `guide(topic="scene-editing")`.

## Scene loads in the player

The player loads the startup scene with `LoadMode::Single`.

**F11** reloads `scene.json` with `LoadMode::Single` only while the session script `DevCommands` is running and the action `debugSceneReload` is pressed. The pause UI stays across that reload.

Examples of an additive load, an unload and instantiating a UI document are in `docs/examples.md`.

## Limits

- Running scenes share one g-buffer. There is no g-buffer per world, and no mode that draws only the active world.
- `PlayerMotor` does not follow `activeWorld()` or the view. It stays bound to the primary world.
- There is one `ui` scene in the `UiHost` at a time. Loading another replaces it.
