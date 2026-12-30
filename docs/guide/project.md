# Project, scene and saving

How to read the open scene, create and load scenes, create and move nodes, and edit a prefab through MCP. It also says what the kinds of scene file are and how the game loads several scenes at once.

## Read the scene

| Tool | What it returns or does |
|---|---|
| `list_nodes` | The live tree: `path`, parent, object types, and `meshId`, `materialId`, `clip` or `textureFile` when they exist. |
| `get_node` | One node, with its transform. |
| `get_selection` | The selected node. |
| `select_node` | Selects a node. |
| `frame_node` | Selects a node and points the editor camera at the node's world position, from 5 units away. It does not frame the size of the mesh. |
| `set_editor_view` | Sets the editor's own camera: `mode` `2d` (straight at the XY plane, no perspective) or `3d`, the `target` it looks at, and `distance` or, for a 2D level, `height`, how much of the world the view shows from bottom to top. |

## Create and load a scene

`new_scene` creates an unsaved world. `kind` is `world3d` or `world2d`; empty is `world3d`, and any other string answers `bad_scene_kind`.

- `world3d` comes with a camera and a sun.
- `world2d` comes with an orthographic camera (Size 5) at `(0, 0, 10)` and no sun.

`load_scene` loads a `world3d` or `world2d` JSON file under Content. A UI document is not opened with `load_scene`; open it with `ui_open`.

While the editor reads a scene its window shows `Loading <file> ...` and nothing else, and it answers no other command: at startup, from File > Open Scene, from the Content Browser, from `load_scene`, and when a prefab edit closes and its scene comes back.

Both tools refuse a scene with unsaved changes unless `force` is passed. `save_scene` writes the open scene. See `guide(topic="index")` for which tools save by themselves.

### The scene's UI document

When the editor loads a scene it opens the document named by the scene's `uiFile`. If the scene has none, the editor adopts `ui/scene_hud.json` and leaves that path in the scene.

`set_scene_settings` with `uiFile` (a path from the project folder, for example `"ui/faces_hud.json"`) gives the scene a UI document of its own. A file that does not exist starts empty and is written when the scene is saved. The call does nothing else when `uiFile` is passed, and a bad path answers `bad_ui_file`. The `ui_*` tools work on that document afterwards.

## Move or rename a file

`move_file(file, to)` moves a file of the project to another place in it, or gives it another name, and rewrites every JSON file of the project that names it: the library in `project.json`, the scenes, the prefabs and the UI documents. Do not move or rename a file of the project by hand: the names would point at nothing.

- `file` and `to` are paths from the project folder. The folder of `to` has to be there, and the name keeps its extension.
- An image takes its compressed copies with it, and a mesh its virtualized form.
- A texture of a project that keeps its textures compressed has no image any more, only its copies (`stone.png.bc7s.dds`). Name the image (`Content/stone.png`) as the scenes do, and the texture moves with both copies.
- Save the scene first: the library and the open scene are read again from disk, and with unsaved changes the call answers `scene_dirty`. The UI document that was open stays open.
- A JSON file (a scene, a prefab, a UI document) is renamed in its folder but not moved to another: it names its own files from where it is. A puppet goes to another folder, unless it was written by hand to name its atlas from its own.
- A name is changed in the place that names the file, not wherever the same text is: a widget whose own words are the font's name keeps them.
- The files the engine opens by a name of its own stay where they are: `project.json`, `input.json`, the project's `scene.json` and `startup.txt`, `ui/pause.json`, the fonts `ui/fonts/DejaVuSans.ttf` and `ui/fonts/default.fnt`, and what is under `locale/` and `shaders/`. So does what is in `Source`, `Build`, `Behaviours` and `Web` of the project's folder.
- `move_refused` means nothing was changed: a move is done whole, and one that cannot be finished is taken back. `move_failed` means it could not all be taken back, or the library was not read again; the message says what is left to do. `puppet_dirty`: save or close the puppet being edited first.
- The answer's `code` lists the sources under `Behaviours` that still have the old path in a string. Change them and compile.

In the editor the same is in View → Content browser: a right click on a file has Rename and Move to, and a file dragged onto a folder of the tree goes there. The content browser shows each image with its picture.

## Kinds of scene file

There are three kinds of scene file.

| Kind | What it is |
|---|---|
| `world3d` | The 3D world. |
| `world2d` | The same world for a 2D game: the same node list, the same 3D physics, the same game camera. The editor view stays in perspective. |
| `ui` | A document layer. It does not replace the world: it has no Jolt physics and delivers no geometry. |

## Several world scenes in the game

The game can have several world scenes loaded at once. MCP loads and saves only the scene the editor has open; no MCP tool loads several scenes.

Each loaded scene has these states:

- **`running`**: the scene updates and delivers its geometry. Several scenes can run at once, the primary one included. A stopped scene does not simulate and is not drawn.
- **`viewScene`**: exactly one scene. It sets the camera, the clear colour, the mask, the visual style, the post-processing, the ambient light, the canvas and the audio listener.
- **`active`**: only marks the world where spawns go.

The lights come from every running scene, and the frame keeps at most its light limit (512 in OpenGL and Vulkan; see `guide(topic="rendering")`).

### Shared physics

- The running scenes share the physics world of the scene the executable started with: one step per frame.
- A running scene with `physicsEnabled` set to false, the primary one included, does not enter that step. Its bodies stay out of the world and a raycast does not see them. `physicsStepping` set to false does the same.
- `scene.physics()` of a running scene is that shared world, and `setGravity` on it sets the gravity of all of them.
- The editor does not enter that step. It sets `physicsStepping` to false during the session and does not integrate. Particles do advance in the editor.

## How the game loads a scene

There are two ways to load a scene from game code: `loadScene`, which blocks, and `loadSceneAsync`.

### Decoding assets

The files of a scene's assets are read on other threads, ahead of the thread that loads the scene: mesh files, images, and the compressed copies of images. One thread per logical processor is used, a number read once at startup; with fewer files than processors, one thread per file. A scene with one file, and the browser player, read on the loading thread.

- The loading thread makes the meshes and the textures in the order of the scene's asset list. Uploading textures to the GPU stays on it: the main thread in `loadScene`, the worker in `loadSceneAsync`.
- The pictures that were read and wait for their turn stay under 256 MB, decoded images and compressed copies together. Past that the reading threads stop until the loading thread catches up. A picture is started only under that limit, so one more picture per thread can be added to it.
- A mesh file that cannot be read fails the load. An image that cannot be read is logged and leaves its material without that texture.

The editor loads the same way, and reads only the assets that a node or `levelScriptFields` names. So does a scene loaded with nodes left for later (`SceneLoadOptions::onDemand`), for what it reads at once.

### `loadScene`

`loadScene` blocks until the scene is loaded.

- In Single mode it replaces the primary scene. If that load succeeds, it unloads the other scenes and the view goes back to the primary one.
- In Additive mode it leaves the new scene beside the others, running, inside the same physics. It instantiates the behaviours of the JSON and the level script, as the async load does.

### `loadSceneAsync`

`loadSceneAsync` takes no mode and unloads nothing. It queues the file on another thread, which reads the JSON, decodes the images and uploads the textures through a second Vulkan queue or a shared OpenGL context.

What runs on the worker thread:

- `onStart` of the new scene runs there, once the tree is committed and the colliders of the file are bound. A load that fails does not run it. A `markWorldReady` called in that `onStart` stays set.
- `onUpdate` does not run there, and nothing is drawn.
- From that thread, do not touch the session, the input, the audio, a shared message bus, or the physics of the scenes that are already running.
- A `Sound` of that scene leaves its source pending. The first `audio::update` on the main thread creates it, and it plays from then on.

When the load ends, the main thread receives the callback inside `dispatchAsyncCallbacks`, once per frame, before update and draw. Several loads can be queued, and finishing one does not unload the others.

The web player has no worker thread: the load runs on the main thread, with no worker upload, and the callback still arrives in the `dispatchAsyncCallbacks` of the next frame.

### Loading part of a scene

A character that can wear hundreds of pieces wears a few of them. `loadSceneAsync(path, options, callback)` leaves the others on disk:

- `SceneLoadOptions::onDemand` is a list of node names. The mesh objects below those nodes load without their mesh, and the materials that only those objects use load without their textures. Everything else of the scene loads as usual.
- A linked prefab instance at or below a named node waits like nodes written out in the scene's file. Only assets that the scene's file lists can wait: one that the prefab names and the file does not is read whole, and the log says so. Saving the scene in the editor lists them.
- A material that a prefab linked anywhere else also uses loads with its textures.
- Assets that no node names are not read either.
- `Scene::bringMeshes(objects, renderSystem)` reads what those objects draw, several files at a time, and returns when they can be drawn. It blocks: the frame that calls it takes that long.
- `Scene::releaseMeshes(objects, renderSystem)` lets go of the meshes and textures that nothing else needs, and of the renderer's buffers for them. Hide the objects first.
- A mesh or a texture that a behaviour gave to something else (another object, a collider, another material, a terrain layer) stays, and goes at a later release that finds it on nothing.
- A brought object that is destroyed is no longer counted. What it had brought goes at the next release: `releaseMeshes({}, renderSystem)` is enough.
- A prefab instantiated later at or below a named node waits too, with the meshes and materials of the scene's file that no node named until then. One instantiated anywhere else that draws with a mesh or a material that waits has it read when it is made, and keeps it until it is destroyed. Its behaviours start after that, so an `onStart` finds the mesh object with its mesh.
- A mesh or a material that waits and that something other than a mesh object names when it is made (a collider made of the mesh) is read then, and stays in memory.
- A mesh object stays one of these when it is moved to another node (`Node::detach`, `Node::attach`), and while its node is out of the tree (`Node::removeChild`).
- `Scene::meshOnDemand(object)` says whether those two do anything with an object. In a scene loaded whole they do nothing, so the same behaviour works in the editor.
- An object that was not brought draws nothing. It has its materials, so a behaviour can change their colours.

### What the callback can do

The callback receives the loaded scene in a `unique_ptr` and decides what happens to it.

- **`adoptScene`** keeps the scene loaded beside the others. With `running` false the scene stays still and outside the physics. With `running` true it is updated and drawn, and its colliders enter the shared physics.
  - With `running` true and physics enabled, the colliders are in the shared world before `adoptScene` returns, and a raycast in that frame sees them. The simulation step is not advanced.
  - If that path is already loaded, `adoptScene` returns false, the scene stays in the callback's `unique_ptr`, and the `running` state and the view of the scene that was already loaded do not change.
- **Releasing the `unique_ptr`** makes the engine destroy the scene when the callback returns.

### Other scene calls

| Call | What it does |
|---|---|
| `setViewScene` | Changes which scene sets the camera and the UI. It unloads nothing and does not stop the other scenes. |
| `setWorldRunning` | Wakes or stops a scene that is already loaded, the primary one included. `setWorldRunning(true)` puts the colliders into the shared world as `adoptScene` with `running` true does. |
| `unloadScene` | Removes one scene. If it was the view scene, the view goes back to the primary one. |

When a scene is unloaded, its textures return their material descriptor sets to the Vulkan pool once the frame that used them has finished. If a canvas registered in the UI router is destroyed, the router lets go of it before it is used again.

`docs/scene-management.md` describes this API in full.

## Create nodes

`create_node` creates one node. Without `parent`, the parent is the selection, or the root when nothing is selected.

- `kind` is one of `empty`, `light`, `camera`, `particles`, `line`, `terrain`, `sound`, `animator`, `sprite`, `tilemap`, `collider`, `character`, `cube`, `pyramid`, `sphere`, `cone`, `mesh`, or one of the feature kinds: `reactiveFog`, `cloth`, `rope`, `ragdoll`, `springBones`, `tailAnimator`, `wind`, `swarm`, `swarmSpawner`, `meshInstances`, `navigation`, `dungeonBuilder`, `cityBuilder`, `liquidVolume`, `liquidEmitter`, `liquidSurface`, `expressionRig`, `videoPlayer`, `cameraScreen`, `puppet`. The topic of each feature says how to configure it.
- `mesh` requires a `meshId` from the library.
- `collider` and `character` attach to the parent; they do not create a child node.
- `tilemap` creates an empty 8×8 grid.

After `create_node`, set the pose with `set_transform` (`position`, `euler`, `scale`, each one `[x, y, z]`).

`create_nodes` creates up to 2048 meshes in one call. Each item carries `name`, `mesh` or `meshId`, `material` or `materialId`, `parent`, `position`, `euler` or `rotation`, and `scale`. An item can name a parent created earlier in the same list. A bad item is returned as an error and the rest continue. The result holds the `path` of each node.

## Delete, rename, duplicate and reparent

- `delete_node`, `rename_node` and `duplicate_node` do not work on the root.
- `duplicate_node` copies the node under the same parent.
- `reparent_node` keeps the world pose.

## Edit a prefab

`edit_prefab(id)` opens a library prefab on its own, as Edit Prefab does in the assets panel.

1. Call `edit_prefab(id)`. The open scene is unloaded meanwhile, and `close_prefab_edit` reads it again from its file. So with unsaved changes in the scene the call answers `scene_dirty`: `saveScene: true` saves the scene first and `saveScene: false` loses the changes.
2. Edit the prefab.
   - A world prefab arrives as a single node under the root (`root` in the answer) and is edited with the usual node tools.
   - A UI prefab opens as a UI document (`ui: true`) and is edited with the `ui_*` tools.
3. Call `save_prefab_edit` to write it. It answers `prefab_needs_one_root` when there is not exactly one node under the root.
4. Call `close_prefab_edit` to leave. With unsaved changes it answers `prefab_dirty`, and `discard: true` loses them.

The instances already placed in saved scenes are copies and do not change.

For instancing and saving prefabs, see `guide(topic="prefabs")`.
