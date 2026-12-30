# Editor MCP reference

This file describes every MCP tool of the Mostly Harmless editor: what each one does, its arguments, what it returns and its errors. An agent that does not know the engine starts with the `guide` tool, which explains how to work and which tool serves which request; `tools/mh_editor_mcp/README.md` explains how to install and run the sidecar.

## Contents

- [Connection](#connection), [Port](#port), [Timeouts](#timeouts), [Node addressing](#node-addressing), [Conventions](#conventions)
- [Guide and health check](#guide-and-health-check)
- [Project](#project)
- [Scenes](#scenes)
- [Nodes and transforms](#nodes-and-transforms)
- [Asset library](#asset-library)
- [Import models and textures](#import-models-and-textures)
- [Meshes and materials](#meshes-and-materials)
- [Lights and camera](#lights-and-camera)
- [Visual style, scene settings and environment](#visual-style-scene-settings-and-environment)
- [Viewport capture](#viewport-capture)
- [Particles](#particles)
- [Terrain, lines, sprites, tilemaps and reactive fog](#terrain-lines-sprites-tilemaps-and-reactive-fog)
- [Sound](#sound)
- [Animation](#animation)
- [Physics](#physics)
- [Cloth, rope and spring bones](#cloth-rope-and-spring-bones)
- [Liquids](#liquids)
- [Swarm](#swarm)
- [Navigation](#navigation)
- [Dungeon and city builders](#dungeon-and-city-builders)
- [Expressions and puppets](#expressions-and-puppets)
- [Prefabs](#prefabs)
- [UI](#ui)
- [Behaviours](#behaviours)
- [Input](#input)
- [Localization](#localization)
- [Video](#video)
- [Undo and redo](#undo-and-redo)
- [Play the game](#play-the-game)
- [Limits](#limits)

## Connection

The MCP host (Cursor, Grok Build, Claude Code or another client) starts the sidecar `tools/mh_editor_mcp` and talks to it over stdio. The sidecar forwards each tool call as JSON over TCP to `127.0.0.1:<port>`, where the editor's `McpHost` listens. The editor runs the queued commands on its main thread at the end of `onUpdate`.

The editor accepts a fixed list of typed commands. The list in `Editor/src/McpCommands.cpp` and the tools in `tools/mh_editor_mcp/mh_editor_mcp/server.py` are kept in step. There is no tool that runs arbitrary code.

### Security

- The editor binds to the IPv4 loopback address `127.0.0.1` only.
- There is no authentication. The loopback bind and the typed command list are the protection.
- The sidecar refuses a host that is not loopback.

### Connection errors

Every tool can return these two errors:

| Error | Meaning |
| --- | --- |
| `not_connected` | The editor is closed or nothing listens on the port. A connect timeout on a host that drops packets to closed ports is reported the same way. |
| `editor_timeout` | The editor accepted the TCP connection but did not answer in time. |

## Port

The default port is `1313` on `127.0.0.1`. A second `Editor.exe`, or another local tool on that port, needs a different one.

The port is one editor's alone. An editor whose port another program has does not listen: it says "MCP is not listening: port N is in use by another program" over its viewport, and in Project Settings → MCP, where another port is chosen and Start MCP tries again. Calls to that port go on reaching the program that has it.

At launch the editor takes its port from the first of these that is set:

1. `--mcp-port <1-65535>` or `--mcp-port=<port>` on the command line. The project folder argument can sit before or after the flag. An invalid flag is logged and the next rule applies.
2. `MH_EDITOR_PORT` in the `env` of the `mostly-harmless-editor` entry of the project's `.mcp.json` (a string or a number). The log says "MCP port N from the project's .mcp.json".
3. The `MH_EDITOR_PORT` environment variable.
4. `1313`.

In a running editor, Project Settings → MCP changes the port. Apply rebinds when the editor is already listening, and Start MCP uses the field when it is stopped. Both write the port into the project's `.mcp.json`, not into `project.json`, so the project opens on that port next time and an agent started in the project folder calls it.

The sidecar reads `MH_EDITOR_PORT` (default `1313`). Point each sidecar at the editor it drives.

The editor listens on IPv4 only. The sidecar accepts `::1` as a host name, but a connection through `::1` does not reach the editor's socket. Use `127.0.0.1`.

### Which project

`Editor.exe <project folder>` opens that project. With no folder named, the editor shows its start window before it reads any project:

- The user's recent projects, the last one first, and under them the projects found in the folders the recent ones are kept in: each folder there that holds `project.json` and `scene.json`, or whose `Content` folder does. From a checkout the engine's sample project is listed too. A filter keeps the rows whose name or folder has what is written.
- Each row shows the port the project would be opened on, by the rules above, and says "in use" when a program listens there already: an editor with that project open, or with another project on the same port.
- New Project makes a project, beside the last one unless another folder is written, and opens it. Open Project takes any folder that holds a project.
- A click on a row opens the project. Refresh reads the folders and the ports again, and so does coming back to the window.
- Quit, or closing the window, ends the editor.

Until a project is chosen the editor listens on no port and writes nothing in any project. If the window cannot be shown, the editor opens the project that was open the last time.

### Changing projects

There is no MCP tool that changes projects. File > New Project, Open Project and Open Recent close the editor and start another one on that folder, on the port of that folder's `.mcp.json` (no `--mcp-port` is passed). The new process waits until the old one has exited and then listens. During that gap the sidecar returns `not_connected`.

A new project copies `PauseMenu` only (`sessionScripts` and the `pause` prefab). `DevCommands` is not copied.

## Timeouts

The sidecar always waits a little longer than the editor, so a slow main-thread flush comes back as the editor's `editor_timeout` and not as a dropped connection reported as `not_connected`.

| Command | Editor waits | Sidecar waits |
| --- | --- | --- |
| Every command not listed below | 7 s | 8 s |
| `import_asset`, `import_texture`, `reimport_asset`, `set_mesh_virtual` | 120 s | 130 s |
| `create_nodes`, `set_terrain` | 60 s | 70 s |
| `game_command` | 35 s | 40 s |
| `reload_behaviours` | 300 s | 310 s |
| `import_puppet`, `import_effekseer` | 7 s | 120 s |
| `puppet_edit` | 7 s | 60 s |

The editor's wait is `kWaitTimeout` in `McpHost::enqueueAndWait`. The sidecar's default is `DEFAULT_CALL_TIMEOUT_S` in `client.py`.

A cook that is still queued when the editor's wait ends is cancelled. A cook the main thread has already started runs to the end.

## Node addressing

`list_nodes` returns a `path` for every node, such as `Root/Child`. Pass the path wherever a tool takes a node `name`.

A bare name resolves only when it is unique in the scene. A name that several nodes share returns `ambiguous_name`. A name or path that matches no node returns `node_not_found`.

## Conventions

- An optional argument that is left out keeps the current value, unless its entry says otherwise. The tables below give a default only where one applies.
- Vectors and colours are JSON arrays: `[x, y, z]`, `[r, g, b]`, `[r, g, b, a]`.
- The engine is Y-up and right-handed, and forward is -Z. Node euler angles are in degrees, applied Y, then X, then Z.
- A tool that is refused changes nothing, unless its entry says otherwise.
- Many tools refuse while a prefab is open for editing and return `prefab_edit_active`. The entries say which.
- Most edits change the open scene in memory. `save_scene` writes them. The entries say which tools write `project.json`, `input.json` or another file at once.
- A `set_<component>` tool works on a node that already has that component. On a node without it the tool returns `no_<component>_on_node`, for example `no_cloth_on_node`.

## Guide and health check

### `guide`

Returns the guide for agents. It reads files under `docs/guide/` and does not call the editor, so it works while the editor is closed.

| Argument | Type | Meaning |
| --- | --- | --- |
| `topic` | string, optional | Left out: returns `docs/guide/index.md`, which says how to work and lists the topics. A topic name returns `docs/guide/<topic>.md`. `all` returns every topic. |

Topic names: `index`, `engine`, `rendering`, `build`, `project`, `left-handed`, `lod`, `visual-style`, `ui`, `scene-editing`, `lights-camera`, `particles`, `terrain-sprites-lines`, `sound`, `physics`, `navigation`, `dungeon`, `swarm`, `characters`, `liquids`, `behaviours`, `input`, `localization`, `video`, `game-window`, `saves`, `prefabs`, `debugging`, `limits`, `tools`.

The same texts are MCP resources: `mh-guide://index`, `mh-guide://ui` and so on.

Errors: `guide_missing` when `docs/guide/index.md` is not found; `topic_not_found` for an unknown topic, with the valid names in `topics`.

### `ping`

Health check. It takes no arguments and returns pong when the editor is listening, `not_connected` otherwise.

## Project

### `get_project_info`

Returns the open project in one call and changes nothing. It takes no arguments.

| Field | Meaning |
| --- | --- |
| `projectDir`, `name` | The project folder and its name. |
| `engineDir` | The engine checkout, where `docs/` is. |
| `mcpPort` | The port the editor listens on. |
| `editorRenderer` | What the editor draws with. |
| `game` | What the Game and a build use, from the `graphics` block of `project.json`: `renderer`, `width`, `height`, `title`, `antiAliasing`, `renderScale`, `shadowQuality`, `lod`, `textureCompression`, `compressedUiSheets`, `normalMapCompression`, `indirectBounces`, `maxTextureSize`, `platforms`, and `executable` when it is set. `platforms` has `windows`, `mac`, `linux` and `web`, each with `own` (what the platform has of its own, as `set_build_settings` wrote it), `unread` (what `project.json` has for the platform that the editor does not take: a key it does not know, a value of a kind it refuses; the values beside it are without those, and the game reads the file as it is) and what the game goes by there with `own`: `renderer`, `width`, `height`, `fullscreen`, `antiAliasing`, `renderScale`, `shadowQuality`, `lodBias`, `textureCompression` and `maxTextureSize`. |
| `game.lod` | The level of detail, edited in Project Settings → Graphics: `bias`, `animation` (`on` or `off`), `animationDistance`, `animationStopDistance`. |
| `build` | `icon`, `version`, `webTitle`, `webIcon`, `webVersion`: what `set_build_settings` writes. |
| `scenes`, `startupScene` | The scene files the project includes and the one the game starts in. |
| `sessionScripts` | The behaviours the game starts with no node. |
| `assetCounts` | The number of library assets of each type. |
| `visualStyles` | Every style id `set_visual_style` takes. |
| `openScene` | `path`, `dirty`, `prefabEdit`, `visualStyle`. |

### `set_build_settings`

Writes the `build` block of `project.json`, the limit on a package's textures, and what each platform has of its own in the graphics, and saves the file at once. Only the fields given change. `get_project_info` returns the fields of the block under `build`, and the others under `game`.

| Argument | Type | Meaning |
| --- | --- | --- |
| `icon` | string | The icon of the game's window and of the packaged executable (Build Game embeds it). A PNG inside the project, as a path from the project folder such as `Content/icon.png`, not in `Source`, `Build` or `Web`. `""` clears it and the engine's icon is used. |
| `webIcon` | string | The icon of the web page. Same rules as `icon`. |
| `version` | string | The version of the executable. |
| `webTitle` | string | The title of the web page. `""` uses the window title. |
| `webVersion` | string | The version of the web page. |
| `maxTextureSize` | int | The longest side in pixels of a material texture in a package: 0 for no limit, or 16 to 16384. A larger texture is halved in the package until it fits; the project keeps its textures. Written as `graphics.maxTextureSize`. |
| `platforms` | object | What the game has of its own on a platform, by the platform's name: `windows`, `mac`, `linux`, `web`. Each is an object of keys of the graphics block: `renderer` (not for `web`), `window` (`width`, `height`, `fullscreen`), `antiAliasing`, `renderScale`, `shadowQuality`, `indirectBounces`, `lod`, `textureCompression` (`"none"`: the package carries the images in place of the compressed copies; `"bc7"`: the copies), `maxTextureSize` and `compressedUiSheets`. A value given takes the place of the one the platform had, `window` and `lod` key by key (a `width` alone leaves the `height` there was); `null` for a value, or for a key of `window` or `lod`, goes back to the project's; `null` for a platform clears all it has that the editor takes, and what `project.json` has there that it does not take stays as written. Written as `graphics.platforms`. |

- A browser cannot sample a compressed copy and decodes each one whole. For the web package of a project kept as `bc7`: `set_build_settings(platforms={"web": {"textureCompression": "none", "maxTextureSize": 1024}})`.
- The game reads its platform's values when it starts: Play goes by those of the computer's platform, a package by those of the platform it was built for. `set_build_settings(platforms={"web": {"window": {"width": 960, "height": 540}, "shadowQuality": "low"}})` gives the web page a smaller picture and cheaper shadows.
- The answer has `maxTextureSize` and `platforms`, as `get_project_info` gives them.
- Project Settings → Graphics shows the values the call gave. What is being edited there and is not saved yet stays as it is.
- `guide(topic="build")`, "Graphics for each platform", lists the values; `guide(topic="rendering")`, "Textures for each platform", says what the texture values do and which textures they leave alone.

Errors: a refused path returns `icon_invalid: <reason>` or `webIcon_invalid: <reason>`, and the file stays as it was. `maxTextureSize_invalid` and `platforms_invalid: <platform>: <reason>` for a value that is not one of those above, a key a platform cannot have of its own (the window's `title`, `normalMapCompression`), or a `renderer` for `web`. `no_graphics_block` when the project has no `graphics` block yet: Project Settings → Graphics → Save writes it. `nothing_to_set` when no field is given.

The file has to be inside the project, so copy it there first. The running editor shows its own icon; the game's icon shows in the Game window and in a build made after the change. The same two icons are in Project Settings → General and in the Build Game window.

### `move_file`

Moves a file of the project to another place in it, or gives it another name, and rewrites every JSON file of the project that names it: the library in `project.json`, the scenes, the prefabs and the UI documents. Moving the file by hand leaves those names pointing at nothing.

| Argument | Type | Meaning |
| --- | --- | --- |
| `file` | string | The file, as a path from the project folder: `Content/stone.png`. |
| `to` | string | Where it goes, the same way: `Content/walls/stone.png`. Its folder has to be there, and the name keeps its extension. |

- An image takes its compressed copies with it (`.bc7s.dds`, `.bc7l.dds`), and a mesh its virtualized form (`.mhvmesh`).
- In a project that keeps its textures compressed (`textureCompression` `bc7`) the image of a material's texture is no longer there, only its copies, and the files still name the image. Name the image all the same, or either copy with the copy's ending in both names: the texture moves, both copies with it.
- The JSON files read for names are the `.json`, the puppets (`.mhpuppet`) and the clips (`.mhclip`). Each names the file as the engine reads a name, with either slash, and goes on naming it the same way:
  - A UI document (a JSON file with `widgets`) looks beside itself first, then for a bare file name under `ui/`, then from the project's folder.
  - Any other file names what it uses from the project's folder, and from its own folder only what is not found there. A scene's `document` is the exception: it is beside the scene.
  - The first of those places that has a file is the one a string means, so a string that names another file of that path is left alone.
  - A font named without its extension, by a value whose key has `font` in it, is the first the engine finds among `.ttf`, `.otf`, `.ttc` and `.fnt`: it is renamed only when that one is the file, and stays named without the extension.
  - A compressed copy named by its own name (`stone.png.bc7s.dds`) is named by the copy's new name.
  - A string is changed in the place it was found. The same text elsewhere in the file, where it names nothing (a widget's own words, a key), stays. Nothing else of those files changes.
- A move is done whole or not at all: when a file that goes with it does not move, or a JSON file that names it cannot be written, what was done is taken back and the answer is `move_refused`.
- A puppet goes to another folder unless it names a file from its own. The puppet editor, when it has the puppet that moved or one that names the file, has it as it is now; with unsaved changes in it the call answers `puppet_dirty`.
- The library and the open scene are read again afterwards, with the view where it was, the undo history started again and the scene without changes. The UI document that was open stays open. Save the scene first.
- The sources under `Behaviours` are not changed. `code` lists those that still have the old path in a string.
- A mesh reimported after it was moved or renamed is written where it is now.

Returns `file` and `to` (as it was moved: the image, when a copy was named), `alsoMoved` (the files that went with it), `rewritten` (the JSON files that named it), `references` (how many times they named it) and `code`.

Errors: `file_and_to_required`; `scene_dirty` with unsaved changes in the scene; `puppet_dirty` with unsaved changes in the puppet editor; `prefab_edit_open` while a prefab is edited; `move_refused: <reason>`, with nothing changed, for a path outside the project, with a part that ends in a full stop or a blank, or in `Source`, `Build`, `Behaviours` or `Web` of the project's folder (in any case of their letters) or in a hidden folder, for a file the engine opens by a name of its own (`project.json`, `input.json`, the project's `scene.json` and `startup.txt`, `ui/pause.json`, `ui/fonts/DejaVuSans.ttf`, `ui/fonts/default.fnt`, and what is under `locale/` and `shaders/`), for a file that is not there or is a folder, for a place that is taken, for another extension, for a place where what goes with another file is (a texture's compressed copies, a mesh's virtualized form), for a JSON file (a scene, a prefab, a UI document) sent to another folder, which names its own files from where it is and can only be renamed there, for a puppet that names a file from its own folder sent to another, for a JSON file of the project that cannot be read at that moment, since it may name the file, and for a move that could not be finished and was taken back; `move_failed: <reason>` only when the file did move and something after it went wrong: what was done could not all be taken back, or `project.json` was not read again. The scene and the library are then as the disk has them.

### Project settings with no tool

No tool writes `graphics.antiAliasing`, `graphics.renderScale`, `graphics.shadowQuality`, the packaged `executable` stem or `splash`. They are edited in Project Settings → Graphics, General and Splash Screen. Do not edit `project.json` by hand. What one platform has of its own in the graphics is written by `set_build_settings` (`platforms`).

| Setting | Values |
| --- | --- |
| `graphics.antiAliasing` | `smaa`, `taa` or `off`. A missing key is `smaa`. The editor view takes the choice at once. Game and Build read it at startup, on every renderer, the web build included. |
| `graphics.renderScale` | 0.5 to 1. Only `taa` uses it. A missing key is 1. |
| `graphics.shadowQuality` | The size of the shadow atlas and the number of cascades. `low` draws two cascades. |
| `graphics.indirectBounces` | The Disney gathers for scenes that name none of their own. It is not in Project Settings. See `disney` under `set_scene_settings`. |
| `executable` | The stem of the packaged executable. A missing or unusable stem packages `game.exe`. The engine's player stays `Game.exe`. |

The session scripts of the project are in [Behaviours](#behaviours), the physics layers in [Physics](#physics), the input actions in [Input](#input) and the languages in [Localization](#localization).

## Scenes

### `get_scene_state`

Returns the state of the open scene. It takes no arguments.

Returns `dirty` (the scene has unsaved changes), `path`, `prefabEdit`, `visualStyle`, `levelScript`, `pools`, `rubble` and `virtualGeometry`.

`rubble` is whether the heap of the scene's rubble is ground for the game's physics (`solid`), the collision layer of that ground, by name (`layer`), and whether rubble comes to rest on what still stands (`floors`): `rubbleSolid`, `rubbleLayer` and `rubbleFloors` of `set_scene_settings`.

`dirty` is true when the scene holds an edit made since it was opened or last saved, and `undo` has not taken it back. It is also true when the scene differs from the saved one in something no step of the history accounts for, and for a scene that has no file yet.

- What plays in the editor is not a change: the time of an Animator and the bones it poses, the nodes a spring bone or a tail moves, the frame of a sprite, and whether an Animator, a sprite, a sound or a particle emitter is playing. Saving writes them as they are at that moment.
- A node moved and moved back by hand is still an edit: `undo` is what returns the scene to the saved one.
- While the inspector previews a clip, the poses under that Animator's node are what plays. A node moved anywhere else in that time is an edit.
- An edit counts from when it is made, in a field that is still being typed in as well.
- The same holds for every `dirty` and for `scene_dirty` and `prefab_dirty` in the other tools.

`virtualGeometry` is what the view's Virtual geometry (`set_virtual_geometry`) came to in the last frames:

| Key | Meaning |
| --- | --- |
| `memory` | The megabytes its pages may take (`set_scene_settings`). |
| `meshOcclusion` | Whether the scene's other meshes hide clusters (`set_scene_settings`). |
| `instances` | Nodes in view. |
| `clusters` | Clusters drawn in compute. |
| `rasterizerClusters` | Clusters drawn by the rasterizer: seen from near, with a cutout material or with an effect. |
| `hiddenClusters` | Clusters in view that others were in front of, not drawn. |
| `pages`, `pagesHere` | The pages of the meshes drawn so far, and how many are on the GPU. |
| `pageBytes` | The bytes those take on the GPU. |

All but `memory` are 0 with none in view, on a renderer that draws the meshes whole, and in the first frames after one comes into view: the counts come back from the GPU some frames late.

### `save_scene`

Saves the open scene to its source path, as File → Save does. It takes no arguments. While a prefab is open for editing it saves the prefab.

The scene's UI document is written with it. When the scene was saved and its UI document could not be (a sprite with no atlas), the answer is `ui_not_saved` with the file, and the log says why.

### `load_scene`

Loads a `world3d` or `world2d` scene JSON file under `Content`.

| Argument | Type | Meaning |
| --- | --- | --- |
| `path` | string | The scene file. |
| `force` | bool, default `false` | Load even when the open scene has unsaved changes, which are lost. |

Errors: `scene_dirty` when the open scene has unsaved changes and `force` is not set, `path_required` for an empty path, `prefab_edit_active` while a prefab is open for editing.

The call answers when the scene is loaded. Until then the editor's window shows `Loading <file> ...`.

### `new_scene`

Creates a new unsaved world scene.

| Argument | Type | Meaning |
| --- | --- | --- |
| `name` | string, default `Untitled` | The name of the scene. |
| `force` | bool, default `false` | Replace the open scene even when it has unsaved changes. |
| `kind` | string, default `""` | `world3d` or `world2d`. Empty is `world3d`. |

A `world3d` scene has a camera and a sun. A `world2d` scene has one orthographic camera (size 5) at (0, 0, 10) and no sun. The new scene starts with the visual style of the scene that was open.

Errors: `scene_dirty` when the open scene has unsaved changes and `force` is not set, `prefab_edit_active` while a prefab is open for editing.

### `set_scene_pool`

Writes one entry of the scene's `pools` key, which sits next to `levelScript` in the scene file. Each entry is `prefab`, `warm` and `limit`.

| Argument | Type | Meaning |
| --- | --- | --- |
| `prefabId` | string | The prefab to pool. An empty string removes every pool entry. |
| `warm` | int | How many inactive instances the scene creates when it loads. A negative value becomes 0. |
| `limit` | int | The most instances of the pool. 0 is no cap. A negative value becomes 0. |

Errors: a missing value, or a value that is not an integer, is `bad_pool` and the pools stay as they were. Refuses while a prefab is open for editing.

When the scene loads, after the prefab catalog is read and before the world starts, it applies the limit and warms that many inactive instances. Editing the entry does not warm the open scene; the next load does. Save the scene so the scene file keeps `pools`. `get_scene_state` returns the array.

Scene Settings shows the same list: a prefab combo in alphabetical order, Warm and Limit. Limit 0 reads "No cap", and "(none)" removes the row.

## Nodes and transforms

### `list_nodes`

Lists every node of the open scene. It takes no arguments.

Each node has its `name`, `path`, `parent` and the kinds of objects on it. A node also carries `meshId`, `materialId`, `clip` and `textureFile` when it has them, `video` (the clip of a video player), `ghost` when it is not 0 and `ghostColor` when it is not white.

The object kinds reported include `terrain`, `swarm`, `swarmSpawner`, `meshInstances`, `navigation`, `navAgent`, `dungeonBuilder`, `cityBuilder`, `destructible`, `liquidVolume`, `liquidEmitter`, `liquidSurface`, `expressionRig`, `puppet`, `cloth`, `springBones`, `tailAnimator`, `wind`, `rope`, `joint`, `ragdoll`, `videoPlayer`, `cameraScreen` and `animator`.

### `get_node`

Returns one node with its transform, and `meshId`, `materialId`, `clip` and `textureFile` when present.

| Argument | Type | Meaning |
| --- | --- | --- |
| `name` | string | Path or unique bare name. |

It also returns `ghost` and `ghostColor` as `list_nodes` does, `clips` of a Sound when the list is not empty, `videoPlayer` and `video` for a video player, and `fed` and `sources` for a particle emitter fed by its parent's particles.

### `get_selection`

Returns the name of the selected node, or null. It takes no arguments.

### `select_node`

Selects a node.

| Argument | Type | Meaning |
| --- | --- | --- |
| `name` | string | Path or unique bare name. |

### `set_editor_view`

Sets the viewport's own camera. It is the editor's, not the game's: the game draws with the scene's Camera node.

| Argument | Type | Meaning |
| --- | --- | --- |
| `mode` | `2d`, `3d` | `2d` looks straight at the XY plane with no perspective, for 2D scenes; `3d` is the orbit view. View → 2D view is the same switch. |
| `target` | `[x, y, z]` | The point looked at. |
| `distance` | number over 0 | How far the orbit camera is from the target. |
| `height` | number over 0 | In place of `distance`: how much of the world's height the view shows at the target. |
| `grid` | bool | In the 2D view, draws lines on the XY plane every `gridSize` units, fewer when the view is far. View → 2D grid is the same switch. |
| `gridSize` | number over 0 | How far apart the grid's lines are, held to 0.01 to 1024. 1 as the editor starts. |
| `snap` | bool | In the 2D view, a node the person moves with the arrows keeps to the grid's lines, along the ways it is moved, and a prefab dropped on the viewport lands on them. View → Snap to the 2D grid is the same switch. |

Omitted fields stay, and a call with none reads the view. The reply has `mode`, `target`, `distance`, `height`, `grid`, `gridSize` and `snap`. In the 2D view the right button drags the picture, the wheel zooms, a click picks what is under the pointer, and a prefab dropped on the viewport lands on the XY plane.

The grid and the snap are for the person at the editor: a tool puts a node where it is told, and the grid is not in the picture `capture_viewport` saves. None of the three is kept when the editor closes.

Errors, each of which changes nothing: `bad_mode`, `bad_target`, `bad_distance`, `bad_height`, `bad_grid`, `bad_grid_size`, `bad_snap`.

### `frame_node`

Selects a node and moves the editor camera as pressing F does: the camera looks at the node's world position from 5 units. It does not fit the mesh bounds.

| Argument | Type | Meaning |
| --- | --- | --- |
| `name` | string | Path or unique bare name. |

### `create_node`

Creates one node, or attaches a component to the parent node for the kinds that say so.

| Argument | Type | Meaning |
| --- | --- | --- |
| `kind` | string, default `empty` | One of the kinds below. |
| `name` | string, default `""` | The name of the new node. |
| `parent` | string, default `""` | The parent node. |
| `meshId` | string, default `""` | A library mesh. Required for `kind` `mesh`. |
| `materialId` | string, default `""` | A library material for the mesh. |

| Kind | What it creates | Configure with |
| --- | --- | --- |
| `empty` | An empty node. | `set_transform` |
| `cube`, `pyramid`, `sphere`, `cone` | A primitive mesh. | `assign_mesh_material` |
| `mesh` | A node with the library mesh `meshId`. The id of a skinned character makes one plain node with that id, not the character's tree: use `duplicate_node` on the tree the import placed. | `assign_mesh_material` |
| `light` | A light. | `set_light` |
| `camera` | A camera. | `set_camera` |
| `particles` | A particle system. | `set_particle` |
| `line` | A line: a ribbon through points that faces the camera. | `set_line` |
| `terrain` | A terrain. | `set_terrain` |
| `sound` | A sound. | `set_sound` |
| `sprite` | A sprite. | `set_sprite` |
| `tilemap` | An empty 8 × 8 tilemap. | `set_tilemap` |
| `reactiveFog` | A reactive fog box. | `set_reactive_fog` |
| `animator` | A node with an Animator. Give it the character as `parent`. | `set_animator` |
| `collider` | A collider on the parent node itself. No child is created. | `set_collider` |
| `character` | A character controller on the parent node itself. No child is created. | `set_character` |
| `cloth` | A 2 × 2 m sheet pinned along its top. | `set_cloth` |
| `rope` | A 3 m rope with a free end. | `set_rope` |
| `ragdoll` | A ragdoll with its bones found by name when the character is a humanoid named the usual way. `parent` is the character. | `set_ragdoll` |
| `springBones` | Spring bones with no bones listed. `parent` is the character. | `set_spring_bones` |
| `tailAnimator` | A tail animator with no chain listed. `parent` is the character. | `set_tail_animator` |
| `wind` | The wind of the scene, blowing the way the node points. | `set_wind` |
| `swarm` | A swarm, a crowd simulated on the GPU. | `set_swarm` |
| `swarmSpawner` | A swarm spawner. `parent` is the swarm's node or one under it. | `set_swarm_spawner` |
| `meshInstances` | Mesh instances: one mesh drawn many times in one call. | `set_mesh_instances` |
| `destructible` | A Destructible on the parent node itself, the node the pieces of a building are under. No child is created. `parent` is required: without it the answer is `destructible_refused`. | `set_destructible` |
| `virtualGeometry` | A Virtual geometry: a dense mesh drawn by clusters, at the detail the view needs. Its mesh needs `set_mesh_virtual`. | `set_virtual_geometry` |
| `navigation` | A Navigation: the walkable floor of the scene. | `set_navigation` |
| `dungeonBuilder` | A dungeon builder. | `set_dungeon_builder` |
| `cityBuilder` | A city builder. | `set_city_builder` |
| `liquidVolume` | A liquid of particles simulated on the GPU. | `set_liquid_volume` |
| `liquidEmitter` | A tap or a drain. `parent` is the volume's node or one under it. | `set_liquid_emitter` |
| `liquidSurface` | A sheet of water with waves. | `set_liquid_surface` |
| `expressionRig` | An Expression rig on the parent node itself, the root of a character. | `set_expression_rig` |
| `puppet` | A Puppet, a 2D character drawn from a `.mhpuppet` file, with the Expression rig that moves it. | `set_puppet` |
| `videoPlayer` | A Video player on the parent node itself, the one with the screen's mesh. | `set_video_player` |
| `cameraScreen` | A Camera screen on the parent node itself, the one with the screen's mesh. | `set_camera_screen` |

Errors: `expression_rig_refused` when the Expression rig cannot be put on the parent.

A joint is not a kind: `set_joint` adds one to a node that has a collider. A vehicle is not a kind either: `set_vehicle` adds one to a node that has a dynamic collider. Nor is a soft body: `set_soft_body` adds one to a node that has a mesh. A nav agent is added with `set_nav_agent(attach=true)`.

Cloth and rope move in Play, in a scene with physics enabled.

### `create_nodes`

Creates many mesh nodes in one call.

| Argument | Type | Meaning |
| --- | --- | --- |
| `nodes` | list of objects | Up to 2048 items. |

Each item has these keys:

| Key | Meaning |
| --- | --- |
| `name` | The name of the node. |
| `mesh` or `meshId` | A library mesh. |
| `material` or `materialId` | A library material. |
| `parent` | The parent, as a name or a path such as `Root/Group`. A parent created earlier in the same list can be named. Empty uses the current selection, or the scene root when nothing is selected. |
| `position` | `[x, y, z]`. |
| `euler` or `rotation` | The rotation. |
| `scale` | `[x, y, z]`. |

A bad item becomes an error entry in the result and the rest still run. The result includes the `path` of each node created. Refuses while a prefab is open for editing.

### Coordinates of transforms that come from a left-handed engine

This rule is for the script that places, with `create_nodes` or `set_transform`, transforms taken from a scene of a left-handed engine, one that negates X when it imports an FBX. It is not a tool.

FBX import keeps the file's axes: a Y-up file keeps `(x, y, z)`. The left-handed engine negates X when it imports the same FBX. So, for an FBX placed as that engine placed it:

- Send the position `(x, y, z)` as `(-x, y, z)`.
- Send that engine's quaternion `(x, y, z, w)` as `(x, -y, -z, w)`, then convert that quaternion to YXZ euler angles.
- Do not negate a single euler component.
- Scale stays `(x, y, z)`.

Mirroring Z instead puts the positions on the opposite side of the room and leaves each piece yawed 180°, so two objects that faced each other end up back to back. The identity rotation is the identity in both formulas, so one unrotated mesh cannot show the mistake. Compare two pieces that face each other.

A `.blend` import rotates from Z-up and does not follow this rule.

### `delete_node`

Deletes a node that is not the root.

| Argument | Type | Meaning |
| --- | --- | --- |
| `name` | string | Path or unique bare name. |

### `rename_node`

Renames a node that is not the root.

| Argument | Type | Meaning |
| --- | --- | --- |
| `name` | string | Path or unique bare name. |
| `newName` | string | The new name. |

### `reparent_node`

Moves a node that is not the root under another parent. The node keeps its world pose.

| Argument | Type | Meaning |
| --- | --- | --- |
| `name` | string | The node. |
| `parent` | string | The new parent. |

### `duplicate_node`

Duplicates a node that is not the root, with everything under it, under the same parent.

| Argument | Type | Meaning |
| --- | --- | --- |
| `name` | string | Path or unique bare name. |

### `set_active`

Turns a node that is not the root on or off, as the inspector's Active box does. A node that is off, and everything under it, is out of the world: not drawn, not updated, no physics. The scene keeps it, so it can be turned on again.

| Argument | Type | Meaning |
| --- | --- | --- |
| `name` | string | Path or unique bare name. |
| `active` | bool | On or off. |

Returns `active` and `activeInHierarchy`, which is off when a node above it is off.

Errors: `active_required`, `cannot_change_root`.

### `set_transform`

Sets the local position, rotation and scale of a node.

| Argument | Type | Meaning |
| --- | --- | --- |
| `name` | string | Path or unique bare name. |
| `position` | `[x, y, z]` | Local position. |
| `euler` | `[x, y, z]` | Local rotation in degrees. |
| `scale` | `[x, y, z]` | Local scale. |

## Asset library

### `list_assets`

Lists the assets of the project library. Each entry has `id`, `type`, `file` and `name`.

| Argument | Type | Meaning |
| --- | --- | --- |
| `type` | string, default `""` | A type filter: `mesh`, `material`, `texture`, `prefab`, `input`, `audio` or `clip`. Empty lists every library asset. |

`type` `audio` lists the library's audio entries. `type` `clip` does not read the library: it lists the `.wav` and `.ogg` files in the project's `audio/` folder, each with the id `audio/<file>`.

### `list_meshes`, `list_materials`, `list_prefabs`

List the mesh, material or prefab assets of the project library. They take no arguments.

### `list_clips`

Lists the audio files in the project's `audio/` folder (`.wav` and `.ogg`) as clip ids, `audio/<file>`. It takes no arguments. These are the ids `set_sound` takes as `clip`.

### `get_asset`

Returns one library asset with the fields `list_assets` leaves out.

| Argument | Type | Meaning |
| --- | --- | --- |
| `id` | string | The library id. |

Returns `importScale`, `materialId`, `source`, `shader`, the textures and the other library fields. In addition:

- A mesh returns `virtual`: `true` when it has a virtualized form (`set_mesh_virtual`).
- A mesh returns `vertexColors`: `false` when it is cooked without the vertex colours of its file.

- A mesh with several submesh materials returns `materialIds` in submesh order.
- A material returns `transparent`, `opacity`, `cutout`, `alphaCutoff`, `doubleSided` and `lineWidth` (its share of the Soft toon ink line, 1 being the scene's). `alphaCutoff` is the discard threshold, 0.5 by default. Cutout shaders and the projected shadow discard below it.
- A skinned model returns `parts`, each with `name`, `parent`, `meshId`, `meshFile` and `materialId`.

### `get_mesh_bounds`

Returns the local box of a library mesh, after the baked import scale.

| Argument | Type | Meaning |
| --- | --- | --- |
| `id` | string | The mesh id. |

Returns `min`, `max`, `size` and `empty`.

### `delete_asset`

Removes a mesh, texture, audio clip, prefab or material from the library, as Asset Library → Delete does.

| Argument | Type | Meaning |
| --- | --- | --- |
| `id` | string | The library id. |

The id leaves `project.json`. The cooked files under `Content/` and the archived source stay on disk. Refuses while a prefab is open for editing.

A mesh is removed only when nothing uses it:

- It is in use when a node of the open scene draws it, when a component of a node has it as its mesh (a collider, particles, a swarm and its other models, a destructible, mesh instances, virtual geometry), or when a prefab's file names it. A model imported in pieces is in use when one of its pieces is. The scene is looked through as it is in the editor, saved or not.
- The answer is then `mesh_in_use`, with `usedBy` beside the message: `nodes` (paths in the open scene) and `prefabs` (library ids), each only when it has entries.
- To free it: give the nodes another mesh (`assign_mesh_material`, or the component's own tool) or delete them (`delete_node`), and `edit_prefab` on the prefabs. A node inside a linked instance of a prefab is listed with its prefab, and is freed there.
- A mesh nothing uses leaves the open scene's own copy too, and the answer has `unassigned` true. Save the scene so its file stops listing it. The editor's undo history starts again then: an earlier state could draw the mesh and could no longer be built.
- A mesh that only game code asks for by its id is not seen as in use. Nor is one that only another scene uses: that scene keeps the copy saved in its file.

A material is removed only when nothing uses it:

- It is in use when a component of a node of the open scene names it (a mesh's slots, particles, a terrain, a liquid, a rope, cloth, a swarm, a destructible, mesh instances, virtual geometry), when a library mesh was cooked with it, or when a prefab's file names it. The scene is looked through as it is in the editor, saved or not.
- The answer is then `material_in_use`, with `usedBy` beside the message: `nodes` (paths in the open scene), `meshes` and `prefabs` (library ids), each only when it has entries.
- To free it: `assign_mesh_material` on the nodes, `delete_asset` on the meshes, `edit_prefab` on the prefabs. A node inside a linked instance of a prefab is listed with its prefab, and is freed there.
- A material nothing uses leaves the open scene's own copy too, and the answer has `sceneCopyRemoved`. Save the scene so its file stops listing it. The editor's undo history starts again then: an earlier state could name the material and could no longer be built.
- A node that cannot be written stops the search for a material's users and for a mesh's, and the answer is `scene_not_readable` with `node`, its path. A mesh object with no mesh is one, and the scene cannot be saved with it either: give it a mesh (`assign_mesh_material`) or delete it (`delete_node`), then ask again.
- A material that only game code asks for by its id is not seen as in use. Nor is one that only another scene uses: that scene keeps the copy saved in its file.

Errors:

| Error | Cause |
| --- | --- |
| `asset_not_found` | No library asset has that id. |
| `asset_not_deletable` | The asset is not a mesh, texture, audio clip, prefab or material. |
| `mesh_in_use` | A node or a prefab names the mesh. `usedBy` says which. |
| `material_in_use` | A node, a mesh or a prefab names the material. `usedBy` says which. |
| `scene_not_readable` | A node of the open scene cannot be written, so who uses the mesh or the material cannot be told. `node` is its path. |
| `prefab_edit_active` | A prefab is open for editing. |

### `reimport_asset`

Cooks a mesh or texture again from its archived source, as Asset Library → Reimport does, or copies an audio clip back over `audio/<name>.wav` or `.ogg`. The source file must still be in the project.

| Argument | Type | Meaning |
| --- | --- | --- |
| `id` | string | The library id. |
| `scale` | number, 1e-6 to 1000 | Meshes only. It is stored and baked, and the automatic fit of meshes larger than 1000 units is not used. Left out, the stored import scale is baked again. Textures and audio reject it. |
| `restoreMaterials` | bool or number | `true` writes the cooked shading back onto the materials that already exist. |
| `vertexColors` | bool | Meshes only. `false` cooks the mesh without the vertex colours of its file, `true` with them, as the Vertex colours box of the mesh in the Asset Library does. The choice is stored for later reimports. Left out, the mesh keeps what it has stored. When the reimport fails the library says what the cooked files are: the `vertexColors` and the scale the mesh had when the files were not written, the ones of the call when they were written before it failed. |

The answer of a mesh has `vertexColors`. A `vertexColors` that is not a bool, and any `vertexColors` for a texture or an audio clip, is `vertex_colors_invalid`.

A material that already exists keeps its shader, colour, metallic, roughness, cutout and double-sided, and gets its albedo and normal refreshed. A material that does not exist yet is created from the file.

What is cooked again depends on how the asset was imported:

- A static piece of a model with several meshes: that piece only.
- A mesh that was cooked as one file: it stays one file.
- A skinned asset: the node tree is kept.

A mesh with a virtualized form (`set_mesh_virtual`) has it cooked again from the reimported mesh, and the answer of a mesh has `virtual`: whether it has one after. When that cook fails (the new mesh has a skin, or the file cannot be written) the reimport still succeeds, `virtualError` says why, the old clusters are removed, and the mesh is drawn whole (`virtual`: `false`) until `set_mesh_virtual` cooks it again.


Errors: `restore_materials_invalid` when `restoreMaterials` is not a bool or a number. Refuses while a prefab is open for editing.

### `set_mesh_virtual`

Cooks, or removes, the virtualized form of a library mesh: the mesh cut into clusters of up to 128 triangles, with coarser clusters over them level after level (`docs/mesh-format.md`). It is meant for dense static models. The file is what a Virtual geometry draws (`create_node(kind="virtualGeometry")`, then `set_virtual_geometry`) and what a mesh collider with `meshCoarse` takes its coarse form from; a mesh placed the usual way draws as before. Cooking or removing it while the open scene draws the mesh is fine: the scene's nodes take the new state at once.

| Argument | Type | Meaning |
| --- | --- | --- |
| `id` | string | The mesh id. |
| `virtual` | bool | `true` cooks `<mesh file>.mhvmesh` beside the cooked mesh, from the cooked mesh, and records it on the asset in `project.json`. `false` deletes the file and clears the record. |

No source file is needed. With `true` it returns `file`, `sourceTriangles`, `clusters`, `levels`, `triangles` (of every level together), `proxyTriangles` (the coarse form) and `bytes`.

Errors: `asset_not_found`, `skinned_mesh` (a mesh with a skin cannot be virtualized), `mesh_load_failed`, `virtual_build_failed`, `virtual_write_failed`, `virtual_remove_failed` (the file is open in another program, a running game for one; nothing changes), and `virtual_invalid` when `virtual` is missing or not a bool. Refuses while a prefab is open for editing.

## Import models and textures

`import_video` is in [Video](#video), `import_effekseer` in [Particles](#particles) and `import_puppet` in [Expressions and puppets](#expressions-and-puppets).

### `import_asset`

Cooks a model into the open project, as File → Import Asset does, with no file dialog.

| Argument | Type | Meaning |
| --- | --- | --- |
| `path` | string | Absolute, or relative to the project folder (the parent of the open scene file). The source may be outside the project: the editor copies it into `Source/` and writes the cooked file under `Content/`. |
| `scale` | number, 1e-6 to 1000 | Baked into the vertex positions. Left out, the scale is 1, except for a mesh larger than 1000 units, which shrinks by powers of ten. A passed scale is used and that automatic fit is skipped. An FBX in centimetres usually wants `0.01`. |
| `materialId` | string | A library material to put on every piece. The mesh records that id, no new material is added and albedo and normal are not cooked. Left out, each piece gets the material from the file. |
| `virtual` | bool | `true` also cooks the virtualized form of every mesh of the file that has no skin, as `set_mesh_virtual` does. The reply then holds `virtual`, one entry a mesh: what `set_mesh_virtual` returns, or the id with `virtual` false and an `error`. `false` by default. |
| `vertexColors` | bool | `false` leaves the file's vertex colours out: every mesh of the file is cooked white, and stays so when it is reimported. `true` by default. |

Errors: an unknown `materialId` is `material_not_found` and nothing is cooked. An empty `materialId` is `material_required`. A `virtual` that is not a bool is `virtual_invalid`, and a `vertexColors` that is not a bool is `vertex_colors_invalid`. Refuses while a prefab is open for editing.

#### What the reply holds

| Field | Meaning |
| --- | --- |
| `meshId` | The name of the root node. For a skinned character it is also the one library asset. |
| `nodes` | Each piece: `name`, `parent`, `meshId`, `meshFile`, `materialId`, `sourceNode`, `position`, `rotation`, `scale`. |
| `materials` | The cooked materials. |
| `clips` | The clips made from the file's animations. |
| `oneAsset` | `true` for a skinned character. |

#### What is placed in the scene

- A model with one mesh stays in the library and is not placed.
- A static model with several mesh objects is placed in the open scene as a node tree. Each piece is its own library mesh, keeps its node's transform and keeps the material it used in the file. Pieces that shared a material share one library material.
- In a file with several triangle nodes, a node that holds several materials becomes one child mesh per material.
- A glTF with one triangle node and several materials cooks one mesh, places one node and returns `materials[]`. That mesh stores `materialIds` in submesh order. `assign_mesh_material` puts one material on every slot.
- The file's node scale is baked into the vertices once, and the placed node stays at scale 1.
- Dragging one ordinary library mesh into the scene places only that piece.

#### Skinned characters

- A skinned character is one library asset. Its piece meshes are not separate library entries. `get_asset` on it includes `parts`.
- Placing the asset creates the node tree. The bones are placed as nodes and the mesh pieces hang under a `Meshes` node, so a clip path such as `Root/Head` moves the bone and not the mesh.
- Each skinned piece keeps the skeleton in the mesh and uses an identity transform, because the pose is already in the vertices and the skin.
- Each piece keeps only the bones its vertices use (the GPU takes 128 per mesh), so a character of many meshes draws whole.
- Every animation in the file becomes a clip, `Content/<meshId>_<name>.mhclip`. A glTF exported from Blender with one NLA track per animation gives one clip per track.
- Create the Animator as a child of the character. That child drives the bones and the pieces.

#### Axes, normals and vertex colours

- A `.blend` file uses the Blender axis. Other files stay Y-up.
- An FBX that Assimp cannot read ("expected L(ong)") goes through Blender.
- The file's normals are kept, so a faceted model stays faceted. A mesh without normals, and a `.blend` read directly, is smoothed up to 80 degrees.
- Vertex colours in a glTF, FBX or OBJ file are kept (the first colour set). Every style multiplies the albedo by their rgb (painted occlusion or a tint), so a model that keeps something else there, as a kit made for another engine does with its masks, comes out darkened or black: import it with `vertexColors` false. The `toon` and `soft_toon` styles also multiply the width of the ink line by their alpha (1 the whole line, 0 none).
- An OBJ holds no alpha, and a `.blend` imported directly brings no colours: export glTF from Blender with vertex colours on.

#### Materials made by the import

- With no `materialId`, a file that contains maps creates its own material. A single mesh creates one material when the file has maps.
- The shader is the surface shader of the open scene's visual style.
- A glTF material whose alpha mode is MASK uses the style's cutout shader:

| Style | Cutout shader |
| --- | --- |
| Default | `gbuffer_cutout` |
| Disney | `gbuffer_disney_cutout` |
| Toon | `gbuffer_toon_cutout` |
| Comic | `gbuffer_comic_cutout` |
| Comic no-normal | `gbuffer_comic_nonormal_cutout` |
| Watercolor | `gbuffer_watercolor_cutout` |

- The Toon and Comic cutout shaders write specular and rim or ink as the solid shader of that style does.
- A cutout shader discards where the albedo alpha is below `alphaCutoff`, 0.5 by default. `doubleSided` is its own flag, and the cutout shader flips the normal of a back face.
- The opaque pass and the projected shadows share one cutout decision: a cutout shader name, or the cutout flag, selects the shader that discards. A directional or spot shadow discards with the same `alphaCutoff`. A point light's shadow uses the solid shadow shader.
- Watercolor's geometry shader replaces a stored cutout shader when that mesh draws.
- A packed metallic-roughness map is split into two one-channel PNGs: blue times `metallicFactor` is the metallic file, and green times `roughnessFactor` is the roughness file. With no `metallicFactor`, blue is baked times 1. With a map and no roughness key, roughness is baked times 1. With no map and no metallic key, metallic stays 0.

### `import_texture`

Cooks an image into the open project, as File → Import Texture does, with no file dialog. The texture is not placed and not assigned to a material.

| Argument | Type | Meaning |
| --- | --- | --- |
| `path` | string | Absolute or relative to the project folder. A source outside the project is copied into `Source/`, and the cooked file is written under `Content/`. |
| `colorSpace` | string, default `srgb` | `srgb` or `linear`. |
| `directX` | bool, default `false` | Flips the green channel of a DirectX normal map. |

Accepted images: png, jpg, jpeg, bmp, tga, tif, tiff. Refuses while a prefab is open for editing.

## Meshes and materials

A material exists at three levels:

- The library material, saved in `project.json` and shared by every scene. `create_material`, `set_library_material`, `set_material_shader` and `set_material_texture` edit it.
- The open scene's catalog copy of that material, saved with the scene. The library tools update it when the id is already in the scene; save the scene so the scene file matches.
- A per-node copy (a material instance), made by `set_material_property`. It is not saved.

### `assign_mesh_material`

Assigns a library mesh, a library material, or both to a node.

| Argument | Type | Meaning |
| --- | --- | --- |
| `name` | string | Path or unique bare name. |
| `meshId` | string | Left out: the mesh stays. An empty string does not clear the mesh. |
| `materialId` | string | Left out: the material stays. `""` clears it. |

On a mesh with several material slots it puts the one material on every slot.

### `create_material`

Adds a library material and sets its colour texture. The material is not assigned to a node.

| Argument | Type | Meaning |
| --- | --- | --- |
| `id` | string | The new library id. |
| `albedoTexture` | string | A texture library id, or an image path relative to the project (`Content/....png`). Disney writes it on `baseColor`; other styles write `albedo`. |
| `shader` | string, default `""` | A shader id. Left out, the shader of the open scene's visual style. |
| `normalTexture` | string, default `""` | An id or a path, as `albedoTexture`. |
| `emission` | `[r, g, b]` | A colour, not a texture. |
| `emissionIntensity` | number, 0 to 16 | Defaults to 1 when a colour is set. Clamped. |
| `transparent` | bool or number | A number is on at 0.5 and above. |
| `opacity` | number, 0 to 1 | Clamped. |
| `cutout` | bool or number | A number is on at 0.5 and above. |
| `alphaCutoff` | number, 0 to 1 | The discard threshold of the opaque pass and the projected shadow. Default 0.5. Clamped. |
| `doubleSided` | bool or number | A number is on at 0.5 and above. |

The reply includes `cutout`, `alphaCutoff` and `doubleSided`.

Errors:

| Error | Cause |
| --- | --- |
| `id_in_use` | The id is already in the library or the scene. |
| `normal_unsupported` | The style has no normal slot (watercolor, comic no-normal). |
| `emission_texture_unsupported` | `emission` is a string. |
| `prefab_edit_active` | A prefab is open for editing. |

### `set_library_material`

Edits the surface flags of a library material that already exists and writes `project.json` at once.

| Argument | Type | Meaning |
| --- | --- | --- |
| `id` | string | The library id. |
| `transparent` | bool or number | A number is on at 0.5 and above. |
| `opacity` | number, 0 to 1 | Clamped. |
| `cutout` | bool or number | `true` stores the style's cutout shader. `false` returns a discarding shader to the style's surface shader. |
| `alphaCutoff` | number, 0 to 1 | The discard threshold, default 0.5. The opaque pass and the projected shadow discard below it. Clamped. |
| `doubleSided` | bool or number | A number is on at 0.5 and above. |

At least one field besides `id` is required. The reply includes `shader`.

The open scene's catalog material is updated when that id is already in the scene. Save the scene so the scene file keeps the same values. A per-node copy made by `set_material_property` is left as it is.

Errors: `material_not_found` for an unknown id. Refuses while a prefab is open for editing.

### `set_material_shader`

Sets the shader of a library material that already exists and writes `project.json` at once.

| Argument | Type | Meaning |
| --- | --- | --- |
| `id` | string | The library id. |
| `shader` | string | A shader id or a style id. |

A style id selects that style's base shader and does not keep Fresnel or skin:

| Style id | Shader stored |
| --- | --- |
| `default` | `gbuffer` |
| `disney` | `gbuffer_disney` |
| `toon` | `gbuffer_toon` |
| `comic` | `gbuffer_comic` |
| `comic_no_normal` | `gbuffer_comic_nonormal` |
| `watercolor_comic` | `gbuffer_watercolor` |
| `soft_toon` | `gbuffer_toon` (the style draws the Toon materials; roughness is their Cel) |
| `pencil_comic` | `gbuffer_watercolor` (the style draws the Watercolor materials) |

Shader ids with special handling:

- `gbuffer_fresnel`, `gbuffer_fresnel_disney`, `gbuffer_fresnel_toon`, `gbuffer_fresnel_comic`, `gbuffer_fresnel_comic_nonormal` and `gbuffer_fresnel_watercolor` are not stored. They turn the fresnel effect on for every mesh of the open scene that uses the material, copy the material's emissive colour and intensity onto the effect, set the emissive intensity to 0 and store the base shader. A successful call reports `fresnel: true` and `shader` as that base. A material with no mesh in the open scene stores the base, and the effect is not kept on the material.
- `gbuffer_cutout`, `gbuffer_disney_cutout`, `gbuffer_toon_cutout`, `gbuffer_comic_cutout` and `gbuffer_comic_nonormal_cutout` discard below `alphaCutoff` (default 0.5; the stored value stays) and turn `cutout` on. Any other stored shader turns `cutout` off. A material stored as `gbuffer_cutout` draws with the style's cutout shader under Toon, Comic and Comic no-normal.
- `gbuffer_skin` is stored as that shader.
- `decal` is not a shader id. There is no MCP command for a mesh decal; code calls `GameObject::setDecal`.

What the change keeps:

- The colour texture moves to the slot the new shader uses: `baseColor` on Disney, `albedo` on the others.
- Metallic, roughness, colour, emissive colour, transparency and the normal file stay, also on a shader that does not sample the normal.
- The open scene's catalog copy is updated when that id is already in the scene. Save the scene so the scene file keeps the shader and the mesh effect.
- Prefabs store the material id, so they keep using this material.
- A per-node copy is left as it is.

Errors:

| Error | Cause |
| --- | --- |
| `material_not_found` | Unknown id. |
| `shader_required` | Empty shader. |
| `shader_invalid` | Unknown shader. |
| `terrain_shader` | A terrain material, or a terrain shader id. |
| `prefab_edit_active` | A prefab is open for editing. |

### `set_material_texture`

Changes one texture slot of a material that already exists. It does not assign the material to a node.

| Argument | Type | Meaning |
| --- | --- | --- |
| `id` | string | The material id. |
| `slot` | string | `albedo`, `baseColor`, `normal`, `metallic` or `roughness`, when the shader has it. The Toon shaders also have `faceMask`. |
| `textureId` | string | A texture library id or an image path relative to the project. `""` clears the slot. |

Emission is a colour (the `emissive` property of `set_material_property`), not a texture slot.

The Toon shaders (`gbuffer_toon`, `gbuffer_toon_cutout`) read their slots this way, on OpenGL, Vulkan and WebGPU:

- `faceMask`: its red channel multiplies the material's `faceShade`, so a texture says which part of the surface is the face.
- `metallic` is the Specular map.
- `roughness` is the Rim map under Toon and the Cel map under Soft toon.
- A map replaces the value texel by texel (its red channel). Under Soft toon the Cel number still sets the width of the ink line, one per material.
- A model imported under a Toon style does not put its PBR metallic and roughness maps there.

Errors: `slot_unsupported` for a slot the shader does not have. Refuses while a prefab is open for editing.

### `set_material_property`

Sets a named property on one material of a node.

| Argument | Type | Meaning |
| --- | --- | --- |
| `name` | string | The node. |
| `property` | string | One of the properties below. |
| `color` | list of numbers | The value of a colour property. |
| `value` | number | The value of a number property. |
| `index` | int, default 0 | The material slot. |
| `instance` | bool, default `true` | `true` edits a per-node copy, so a flash does not change the catalog. `false` edits the shared catalog material. |
| `ensure_instance` | bool, default `true` | With `instance` `true`: `true` makes the per-node copy when there is none; `false` edits a copy that already exists only. |

The result has `persisted`:

- `persisted: false` on a per-node copy. That copy is not saved.
- `persisted: true` when `instance` is `false`. The shared edit also updates `project.json`, and the scene file changes on the next scene save.

| Property | Meaning |
| --- | --- |
| `albedoColor`, `_BaseColor`, `_Color`, `color` | The base colour. |
| `emissive`, `_EmissionColor` | The emissive colour. |
| `emissiveIntensity` | The emissive intensity. |
| `metallic`, `roughness` | The material's metallic and roughness. |
| `transparent` | 0 off, 0.5 and above on. |
| `opacity`, `_Opacity` | The opacity. |
| `cutout` | On at 0.5 and above. It also switches the shader to match, and the reply includes `shader`. |
| `alphaCutoff` | Clamped to 0 to 1. The discard threshold of the cutout shader, the opaque pass and the projected shadow. Default 0.5. |
| `doubleSided` | On at 0.5 and above. |
| `lineWidth` | 0 to 4, default 1. A Toon material's share of the Soft toon ink line: the scene's `line` times the Cel times this. 0 is no line, 2 twice the line. |
| `faceShade` (alias `face`) | 0 to 1. How much of a Toon material's surface is lit by a simple shape instead of its own normals, so a face keeps no shadow of its nose or cheeks. 0 is off. |
| `faceFlat` | 0 to 1. Whether that shape is a sphere round the face (0, one clean edge between light and shade) or a plane facing forward (1, one tone). |

Set `lineWidth`, `faceShade` and `faceFlat` with `instance: false` so they are saved.

How the face shade works:

- The shape comes from the mesh: the vertices of the head bone when the mesh has a skeleton.
- The parts of one face cut into several meshes on one skeleton's head (each parented to its own node under the head) share a single shape, so the parts meet in one tone.
- From `faceShade` 0.5 (times the mask's red, with a `faceMask`) the face casts into the shadow maps pushed 4 cm back along the light. Its nose, brow and cheeks do not shade it, its chin still shades the neck, it still shades the ground, and hair and other objects shade it as before.
- With a mask only the masked part is pushed for the sun and the spot lights, on OpenGL, Vulkan and WebGPU. Under a point light the whole range is pushed.
- See `ARCHITECTURE.md`, Face shade.

Errors: `unknown_property` for an unknown name. `no_material_instance` when `ensure_instance` is `false` and the node has no per-node copy.

To swap the material of a node for another library material use `assign_mesh_material`. To edit a library material that several nodes share use `set_library_material`, and for its shader `set_material_shader`.

### `get_material_property`

Reads a named property from one material of a node. It never makes a per-node copy.

| Argument | Type | Meaning |
| --- | --- | --- |
| `name` | string | The node. |
| `property` | string | A property name, as in `set_material_property`. |
| `index` | int, default 0 | The material slot. |
| `instance` | bool, default `true` | `true` reads the per-node copy when there is one, the shared material otherwise. `false` reads the shared material. |

### `using_material_instance`

Reports whether a material slot of a node uses a per-node copy.

| Argument | Type | Meaning |
| --- | --- | --- |
| `name` | string | The node. |
| `index` | int, default 0 | The material slot. |
| `ensure_instance` | bool, default `false` | `true` makes the copy first when there is none. |

### `set_ghost`

Sets Ghost on the first mesh of a node. This is the mesh shell, not the sprite effect whose name is `ghost`.

| Argument | Type | Meaning |
| --- | --- | --- |
| `name` | string | The node. |
| `amount` | number, 0 to 1 | Clamped. 0 is the solid mesh. 1 drops the solid from the view and draws a shell: the centre stays faint and the rim marks the silhouette. The shadow pass ignores the amount. |
| `color` | `[r, g, b]` | Tints the rim. The fill keeps the albedo. |

`get_node` and `list_nodes` include `ghost` when it is not 0 and `ghostColor` when it is not white. Save the scene so the scene file keeps those keys.

Errors, each of which leaves the mesh unchanged:

| Error | Cause |
| --- | --- |
| `bad_ghost` | `amount` is not a number. |
| `bad_color` | `color` is not three numbers. |
| `no_mesh_object` | The node has no mesh. |

Dissolve, fresnel, decal, highlight, outline and water have no per-mesh command.

### `set_mesh_instances`

Sets Mesh instances on a node made with `create_node(kind="meshInstances")`: one library mesh drawn many times, the whole list in one call to the renderer.

It is for props repeated tens to thousands of times (rocks, crates, fence posts, trees) that need nothing of their own. The copies are not nodes, so they have no collider, no behaviour, no selection, no outline and no dissolve, and all of them are drawn while the node is active. For a few props, or props the player touches, use mesh nodes.

| Argument | Type | Meaning |
| --- | --- | --- |
| `name` | string | The node. |
| `mesh` | string | A library mesh id. |
| `materials` | list of strings | One library material id for each part of the mesh. A part with none takes the first. None at all draws untextured. Opaque materials only. |
| `like` | string, default `""` | The name of a mesh node: its mesh and materials are taken instead, so a prop set out once is copied. |
| `castShadows` | bool | Whether the copies cast shadows. |
| `instances` | list of objects | Replaces the list of copies. `[]` removes them. |
| `add` | list of objects | Appends copies to the list. |

Each copy is `{"position": [x, y, z], "rotation": [x, y, z], "scale": [x, y, z] or a number}`, every key optional, rotation in degrees, in the space of the node. Moving the node moves them all. A behaviour changes the list at run time (`MeshInstances.h`).

Returns `mesh`, `materials`, `parts` (how many materials the mesh takes), `castShadows` and `count`.

Errors: `no_mesh_instances_on_node`, `like_not_found`, `like_has_no_mesh`, `bad_mesh`, `bad_materials`, `bad_castShadows`, `bad_instances`, `bad_add`, `mesh_not_found`, `material_not_found`. Nothing changes on an error.

### `set_destructible`

Sets a Destructible on a node (`create_node(kind="destructible", parent="<the node>")` puts one there): something that breaks. It is made of blocks that hold each other up. Damage from game code breaks blocks, and what loses its supports is warned of and falls as chunks. `guide(topic="destruction")` has the whole subject and `docs/destruction.md` the reference.

The blocks are made when the game runs. The editor shows the meshes as they are, and nothing breaks there.

| Argument | Type | Meaning |
| --- | --- | --- |
| `name` | string | The node. |
| `source` | `"pieces"` or `"cut"` | Where the blocks come from. `pieces`: every mesh on an active node under this one is a block. `cut`: one mesh is cut along a grid. Another name answers `bad_source`. |
| `mesh` | string | Cut: a library mesh id. |
| `materials` | list of strings | Cut: one library material id for each part of the mesh. A part with none takes the first. Opaque materials only. |
| `like` | string, default `""` | Cut: the name of a mesh node, whose mesh and materials are taken instead. |
| `cell` | `[x, y, z]` | Cut: the size of a cell of the grid, 0.05 to 1000 each way, in the node's own space. |
| `blockHealth` | number, 1 or more | The damage a block takes before it breaks. |
| `density` | number, 1 to 100000 | Kilograms a cubic metre of a block's box. |
| `maxSpan` | int, 0 to 1000 | The most steps sideways from what holds it that a block stands at. 0: any number. |
| `anchorHeight` | number, 0 to 1000 | How far over the lowest underside a block still stands on the ground. |
| `floorHeight` | number, 0.1 to 1000 | How tall a storey is. |
| `destroyedShare` | number, 0 to 1 | The share of its weight under which it counts as destroyed. |
| `layer` | string | The collision layer of its body, by name. |
| `fragments` | int, 0 to 64 | How many pieces a block breaks into. Under 2: none. |
| `insideMaterial` | string | The library material of the inside: the faces on the cuts of a mesh cut into blocks, and the faces inside the pieces of a block. `""`: the first material of the block's own. |
| `insideUvScale` | number, 0.001 to 1000 | How many times a unit of length the inside material's texture repeats. |
| `rubble` | bool | A block that goes leaves its pieces as rubble, moved and drawn by the GPU, for the eye only. On by default. Not a bool: `bad_rubble`. |
| `rubbleSpeed` | number, 0 to 200 | About how fast, in metres a second, the pieces of a block that breaks are thrown from where the damage was. |
| `shatterSpeed` | number, 0 to 1000 | How fast a falling chunk has to hit something to break up into rubble. 0: it stays whole. |
| `chunkDamage` | bool | Damage also breaks the blocks of what has come off, falling or lying, so a slab in the way can be cleared. Off by default. Not a bool: `bad_chunkDamage`. |
| `breakEffect`, `collapseEffect`, `impactEffect` | string | A prefab id each (`""` for none): what is put where a block breaks, where a group comes off, and where a falling chunk hits something at 1.5 m/s or more. Taken from the scene's pool of the prefab. Not a string: `bad_` and the argument's name. |
| `effectSeconds` | number, 0.05 to 600 | How long an effect is out before it goes back to its pool. |
| `warning` | number, 0 to 60 | Seconds what has lost its supports still stands. 0: it comes off at once. |
| `chunkSize` | number, 0.1 to 1000 | How large a part falls as one body. |
| `chunkLayer` | string | The collision layer of a falling chunk and of the chunks that lie. |
| `smallChunkMass` | number, 0 or more | A chunk lighter than this, in kilograms, falls on `smallChunkLayer` and is no body once it lies. 0: no chunk is light. |
| `smallChunkLayer` | string | The collision layer of a light chunk while it falls. |

A number out of its range, or a value that is not a number, answers `bad_` and the argument's name (`bad_blockHealth`). A layer that is not one of the project's answers `bad_layer`, `bad_chunkLayer` or `bad_smallChunkLayer`.

Returns every setting, with the layers by name, and:

- `pieces`: how many meshes under the node will be blocks with `source` at `pieces`.
- `cells`: how many cells the grid has over the mesh's box, the most blocks a cut can make: as the engine cuts, with no more than 64 cells along an axis. 0 with no mesh.

Errors: `no_destructible_on_node`, `bad_source`, `like_not_found`, `like_has_no_mesh`, `bad_mesh`, `bad_materials`, `bad_cell`, `bad_maxSpan`, `bad_fragments`, `bad_insideMaterial`, `mesh_not_found`, `material_not_found`, and those above. Nothing changes on an error.

### `set_virtual_geometry`

Sets a Virtual geometry on a node made with `create_node(kind="virtualGeometry")`: a dense mesh, hundreds of thousands of triangles and up, drawn by clusters at the detail each part of it needs from where it is seen.

It is for static scenery and for rigid props that move as a whole. The node places it, and several nodes may draw the same mesh. It takes no pose, and its materials are not transparent; a cutout material cuts as usual, a double-sided one shows its two sides, and the mesh's vertex colours tint it. `guide(topic="virtual-geometry")` has the whole subject.

The mesh has to have its virtualized form cooked (`set_mesh_virtual`, or `import_asset` with `virtual`). Without it the mesh is drawn whole, as a mesh node draws it.

| Argument | Type | Meaning |
| --- | --- | --- |
| `name` | string | The node. |
| `mesh` | string | A library mesh id. |
| `materials` | list of strings | One library material id for each part of the mesh. A part with none takes the first. None at all draws untextured. |
| `like` | string, default `""` | The name of a mesh node: its mesh and materials are taken instead, so a model set out as a mesh node is drawn this way. |
| `pixelError` | number, 0.25 to 64, default 1 | How large an error is let go, in pixels on the screen. A larger one draws fewer triangles. |
| `castShadows` | bool, default `true` | The coarse form of the mesh casts its shadow. |
| `dissolve` | number, 0 to 1 | How much of it is dissolved away. |
| `dissolveStyle` | string | `points`, `edge`, `chunks`, `sweep` or `noise`. |
| `dissolveEdgeColor` | `[r, g, b]` | The fringe that `edge`, `sweep` and `noise` draw. |
| `highlight` | number, 0 to 1 | A rim of light toward its silhouette. |
| `highlightColor` | `[r, g, b]` | The colour of the rim. |
| `outline` | bool | A border a few pixels outside what is seen of it. |
| `outlineColor` | `[r, g, b]` | The colour of the border. |

While a dissolve, a highlight or an outline is on, the rasterizer draws every cluster of the node, which costs more.

Returns `mesh`, `materials`, `parts` (how many materials the mesh takes), `virtual` (whether the mesh has its virtualized form), `pixelError`, `castShadows` and the seven effect values.

Errors: `no_virtual_geometry_on_node`, `like_not_found`, `like_has_no_mesh`, `bad_mesh`, `bad_materials`, `bad_pixelError`, `bad_castShadows`, `bad_dissolve`, `bad_dissolveStyle`, `bad_dissolveEdgeColor`, `bad_highlight`, `bad_highlightColor`, `bad_outline`, `bad_outlineColor`, `skinned_mesh` (a mesh with a skin), `mesh_not_found`, `material_not_found`. Nothing changes on an error.

## Lights and camera

### `set_light`

Sets the properties of a light on a node that already has one.

| Argument | Type | Meaning |
| --- | --- | --- |
| `name` | string | The node. |
| `lightType` | string | `point`, `directional` or `spot`. |
| `color` | `[r, g, b]` | The colour. |
| `intensity` | number | The intensity. |
| `range` | number | The range. |
| `innerCone`, `outerCone` | number | The cone of a spot light. |
| `castShadows` | bool | Whether the light casts shadows. |
| `shadowType` | string | `hard` or `soft`. |
| `shadowStrength` | number, 0 to 1 | How dark the shadow is. |
| `shadowQuality` | string | `low`, `medium` or `high`: the light's own filter. |
| `angularDiameter` | number, 0 to 20 | How wide a directional light looks in the sky, in degrees across. Default 2; the real sun is 0.53. Saved in the scene for a directional light. |
| `shafts` | number, 0 to 16, default 0 | How much of a point or spot light the air scatters: a glow round the light, cut into beams by what casts its shadow. It needs the scene's `lightShafts` on. Saved in the scene when over 0. |

Errors: `bad_shadow_type`, `bad_shadow_quality`, `bad_angular_diameter` when it is not a number, and `bad_shafts` when it is not a number.

#### Shadows

Shadow type and quality belong to each light. The filter is the same in every visual style and on every renderer (OpenGL, Vulkan and WebGPU): the atlas sampler compares in hardware with a linear filter.

| Setting | Taps on a cascade or a spot | Taps on a point light |
| --- | --- | --- |
| Hard | 1 | 1 |
| Soft, `low` | 4 | 4 |
| Soft, `medium` | 8 | 4 |
| Soft, `high` | 16 | 8 |

- Soft is a disk turned by the pixel. A point light's taps follow the receiver's plane (`cube_shadow.glsl`).
- A directional light uses three cascades: 16 m, 64 m, then 256 m.
- Only the sun's contact-hardening shadow at Soft `high` reads `angularDiameter`. Its penumbra widens by the tangent of half that angle per metre from the occluder, up to 12.5 cm.
- The size of the atlas and the number of cascades are the project's `graphics.shadowQuality`, which has no MCP tool.

### `set_camera`

Sets the properties of a camera on a node that already has one. The editor view stays perspective; the game uses this camera.

| Argument | Type | Meaning |
| --- | --- | --- |
| `name` | string | The node. |
| `fov` | number | The field of view. |
| `near`, `far` | number | The clip planes. |
| `drawToFarPlane` | bool, default `false` | Draws everything between the planes. Off, the picture ends before the far plane, where a surface's depth is next to nothing: 91 m away with planes of 0.1 and 100, 500 m with a far plane of 1000, never past 1000 m with a near plane of 0.1; what is farther gets the background. The reply carries it. |
| `priority` | int | The camera's priority. |
| `enabled` | bool | Whether the camera is on. |
| `cullingMask` | int | The layers the camera draws. |
| `background` | `[r, g, b]` or `[r, g, b, a]` | The background colour. |
| `makeMain` | bool, default `false` | Makes this the main camera. |
| `projection` | string | `perspective`, `orthographic` or `ortho`. Empty leaves it unchanged. Perspective is the default of a camera. |
| `orthoSize` | number | Half the vertical view in world units. |
| `pixelsPerUnit` | number | How many art pixels make one world unit. 0 uses `orthoSize`. |
| `integerZoom` | int, 1 to 16 | A whole number of screen pixels per art pixel. |
| `depthOfField` | object | The lens blur. See below. |
| `vignette` | object | Darkens the corners. See below. |

`depthOfField` and `vignette` are the camera's lens passes. Giving the object adds the pass to the camera's stack when it is missing. Values are held to their ranges. Both need the camera's post-processing on, and a renderer of OpenGL or Vulkan. The reply carries both objects.

`depthOfField` keys, for a perspective camera only:

| Key | Type | Meaning |
| --- | --- | --- |
| `enabled` | bool, default `true` | Turns the pass on. |
| `focusDistance` | number, default 8 | Metres along the view to what is sharp. |
| `focusRange` | number, default 2 | Metres either side of it that stay sharp. |
| `blurRange` | number, default 8 | Metres past that band over which the blur reaches its widest. |
| `maxBlur` | number, 0 to 12, default 6 | The radius of the widest blur, in pixels of a picture 1080 lines high. The pass costs more the wider it is. |
| `nearBlurRange` | number, default 0 | `blurRange` for what is nearer than the sharp band. 0 is the same as `blurRange`. A shorter range is the wide blur of something close to the lens. |
| `focusNode` | string | A node, by name or path, that the focus follows: the focus distance is how far along the view that node is. `focusDistance` is used while the node is not found. `""` for none. |

`vignette` keys:

| Key | Type | Meaning |
| --- | --- | --- |
| `enabled` | bool, default `true` | Turns the pass on. |
| `strength` | number, 0 to 1, default 0.3 | The share of the light lost in a corner. |

Errors, each of which changes nothing on the camera:

| Error | Cause |
| --- | --- |
| `bad_pixels_per_unit` | `pixelsPerUnit` is not a number. |
| `bad_integer_zoom` | `integerZoom` is not an integer. |
| `bad_depth_of_field` | A wrong type in `depthOfField`, a `focusNode` that is not a string included. |
| `bad_vignette` | A wrong type in `vignette`. |

## Visual style, scene settings and environment

### `set_visual_style`

Sets the visual style of the open scene, and the renderer draws with it.

| Argument | Type | Meaning |
| --- | --- | --- |
| `style` | string | `default`, `disney`, `toon`, `comic`, `comic_no_normal`, `watercolor_comic`, `soft_toon` or `pencil_comic`. |

The style belongs to each scene:

- It is saved in the scene file, and the Game draws each scene with its own. Other scenes keep theirs.
- `project.json` has no style. A `visualStyle` key in `project.json` is not read, and it is removed the next time the library is saved.
- Opening a scene shows the style in its file. `new_scene` starts with the style of the scene that was open.
- The scene file updates when the scene is saved, and `get_scene_state` reports the change as dirty.

The style does not change the shaders of materials, which belong to the project and are shared by every scene. `set_material_shader` changes one material. A material created without a shader, or imported, takes the surface shader of the open scene's style, and turning `cutout` on stores that style's cutout shader.

The options of a style are the `softToon`, `watercolor`, `pencil`, `comic`, `toon` and `disney` objects of `set_scene_settings`. In the editor, Scene Settings → Visual style chooses the style and shows its options under it.

Errors: an unknown id is `style_invalid` and the style does not become `default`. Refuses while a prefab is open for editing.

### `set_scene_settings`

Writes the settings of the open scene. Every argument is optional, and every object argument takes any subset of its keys: a key left out keeps its value. Refuses while a prefab is open for editing.

| Argument | Type | Meaning |
| --- | --- | --- |
| `ambient` | `[r, g, b]` or `[r, g, b, a]` | The scene's ambient light. |
| `physicsEnabled` | bool | Saved for the game. The editor does not simulate physics. |
| `background` | `[r, g, b]` or `[r, g, b, a]` | The background of the active camera (the sky colour). |
| `fog` | object | The scene's fog. |
| `sky` | object | The scene's procedural sky, or a picture. |
| `lightShafts` | object | The sun's beams through the air. |
| `grade` | object | The scene's colour grade, for any style. |
| `softToon` | object | Options of the `soft_toon` style. |
| `watercolor` | object | Options of the `watercolor_comic` style. |
| `pencil` | object | Options of the `pencil_comic` style. |
| `comic` | object | Options of the `comic` and `comic_no_normal` styles. |
| `toon` | object | Options of the `toon` style. |
| `disney` | object | Options of the `disney` style. |
| `uiFile` | string | The scene's own UI document. |
| `virtualGeometryMemory` | number, megabytes | How much GPU memory the pages of the scene's Virtual geometry may take: 128 by default, from 8 to 160; a number outside is brought in. A view that needs more than fits is drawn coarser where it does not fit. Saved in the scene. Not a number is `bad_virtual_geometry_memory`. |
| `virtualGeometryMeshOcclusion` | bool, default `false` | The scene's other meshes hide the clusters of its Virtual geometry: one behind a wall that is a mesh node is not drawn. The frame then draws its meshes first, copies their depths and runs the virtual geometry's compute work after them, which costs a little every frame. The picture is the same. Saved in the scene when `true`. Not a bool is `bad_virtual_geometry_mesh_occlusion`. |
| `rubbleSolid` | bool, default `false` | The heap the rubble of the scene's destructibles comes to rest in is ground for the game's physics: a character walks up it, a ray stops at it and a box rests on it. Only where rubble lies 10 cm deep or more, with a foot one cell of the heap's map out; nothing is added to the world anywhere else. What the heap rises round is put on top of it. Off, rubble is for the eye only. Saved in the scene when `true`. The editor does not simulate: the heap is ground in the game. Not a bool is `bad_rubble_solid`. |
| `rubbleLayer` | layer name or index, default `"Default"` | The collision layer of that ground. Saved in the scene when `rubbleSolid` is `true` and it is not the default layer. A layer the project does not have is `bad_rubble_layer`. The reply carries `rubbleSolid` and `rubbleLayer`, the layer by its name. |
| `rubbleFloors` | bool, default `false` | The rubble of the scene's destructibles comes to rest on the blocks that still stand: on the slab of a storey, and it falls again when the slab goes. Only where a floor is 0.6 m or more over the ground and covers a cell of the rubble's map from side to side; rubble raises no heap on a floor and is no ground for the physics there. Off, rubble falls through what stands, to the ground. Saved in the scene when `true`. Not a bool is `bad_rubble_floors`. The reply carries `rubbleFloors`. |

Each object is checked before anything is written. A wrong type returns the error of that object and writes nothing. Number values are held to their ranges. The reply carries each object in full. A style's object is ignored by the other styles.

Errors: `bad_fog`, `bad_sky`, `bad_light_shafts`, `bad_grade`, `grade_lut_missing`, `grade_lut_not_a_strip`, `bad_soft_toon`, `bad_watercolor`, `bad_pencil`, `bad_comic`, `bad_toon`, `bad_disney`, `bad_ui_file`, `background_no_camera` (a background with no camera, when nothing else was set), `prefab_edit_active`.

#### `uiFile`

`uiFile` gives the open scene a UI document of its own, as a path from the project's folder such as `ui/faces_hud.json`. A new scene starts on the shared `ui/scene_hud.json`. A file that is not there starts empty and is written when the scene is saved.

It is done alone: a call with `uiFile` does nothing else. The `ui_*` tools work on that document after it. A bad value is `bad_ui_file`.

#### `fog`

The scene's fog, saved as `globalLighting.fog`.

| Key | Type | Meaning |
| --- | --- | --- |
| `enabled` | bool | Turns the fog on. |
| `mode` | string | `height` (the default), `linear`, `exponential` or `exponentialSquared`. |
| `color` | `[r, g, b]`, linear | The colour of the fog. |
| `skyColor` | bool, default `true` | With the scene sky on, the fog takes the sky's colour along each direction (the picture blurred, or the three colours) times `color`, and below the horizon the sky at the horizon. Off, or with no sky, `color` alone. |
| `density` | number, per metre, default 0.02 | Used by `exponential`, `exponentialSquared` and `height`. |
| `start`, `end` | number, metres | `linear` fades from `start` to `end`. `height` has no fog nearer than `start`. |
| `height` | number | The world height where height fog has its `density`. |
| `heightFalloff` | number, per metre, default 0.1 | How fast height fog thins upward. 0 is the same everywhere. |
| `maxOpacity` | number, 0 to 1 | The most the fog covers. |
| `sunGlow` | number, default 0.5 | How much the first directional light brightens the fog toward it. 0 is none. |
| `sunGlowFocus` | number, 1 to 256 | How narrow that glow is. |
| `shadow` | number, 0 to 1, default 0 | How much of its light the fog loses where that light does not reach: the sun's glow where the sun is hidden, and the rest of its colour where the sky is blocked. Saved in the scene when over 0. |
| `lightGlow` | number, 0 to 8, default 0 | How much of the light of the point and spot lights the fog takes round them, each with its own shadow: a lamp in the fog has a glow about it. At 1, a quarter of what a white wall facing the lamp shows where the fog covers all. Six lights of a frame: the nearest that light the air with their own `shafts`, then the nearest of the others. Saved in the scene when over 0. |

- `shadow` and `lightGlow` work through the light shafts' march, with the shafts on or off, as far from the camera as their `distance`. The glow is shaded by the shadow maps of the sun, when the glow's light is the one that casts them; the rest of the colour by the scene sky's `occlusion`; a lamp's light by the lamp's own shadow map.
- The fog over a transparent material, a particle or water takes both: as much of what the march found behind that pixel as the fog in front of the draw is of the fog there.
- `linear` has no fog before `start` and all of it at `end`, `exponential` covers `1 - e^(-density d)` and `exponentialSquared` covers `1 - e^(-(density d)^2)`. The three measure the depth `d` along the view and leave the background clear. `color` is linear: convert a colour authored in gamma space.
- Height fog is integrated along each ray and reaches the background, so the horizon goes into it while the sky overhead stays clear.
- The fog covers the lit surfaces, the background, transparent surfaces, particles, water and sprites, on OpenGL, Vulkan and WebGPU.
- The flat keys `fogEnabled`, `fogColor` and `fogDensity` are read too.

#### `sky`

The scene's sky: three colours, or a picture. When enabled it replaces the camera background, the flat ambient and the Disney reflection fallback. The sun is the first directional light.

| Key | Type | Meaning |
| --- | --- | --- |
| `enabled` | bool | Turns the sky on. |
| `zenith`, `horizon`, `ground` | `[r, g, b]`, linear | The three colours. They may exceed 1. |
| `intensity` | number | Scales those colours, or the picture. |
| `ambientIntensity` | number, default 0.4 | How much of the sky lights the scene ("Scene light" in the editor). |
| `sunSize` | number, degrees | The size of the sun disc. 0 hides it. |
| `occlusion` | bool, default `true` | What stands above a surface blocks the sky from it, so a room keeps the flat ambient and loses the sky reflection. |
| `panorama` | string | A picture for the sky: a path relative to the scene's folder, by convention `skies/<file>`. One equirectangular PNG or JPG twice as wide as high. `""` clears it. |
| `faces` | object | Six square pictures of one size, keyed `right`, `left`, `up`, `down`, `front`, `back`. An empty string clears a name. |
| `rotation` | number, degrees | Rotation about +Y. |

With the sky on, the scene `ambient` lights only what is covered, and `ambientIntensity` lights everything open to the sky. A scene with black ambient and no lights stays lit until `ambientIntensity` is 0 as well.

A picture for the sky:

- The panorama wins over the faces.
- The face slots `right`, `left`, `up`, `down`, `front`, `back` are +X, -X, +Y, -Y, +Z, -Z in engine axes, each seen from inside and upright. The top row of the panorama is straight up and its centre column looks toward -X. `rotation` turns the picture counter-clockwise seen from above: at 90 the right face shows toward -Z.
- With a picture, the background, the ambient light and the reflections come from it. `intensity` scales it, `ambientIntensity` is how much of it lights the scene, `ground` is unused, and the sun disc is still drawn where the first directional light points (`sunSize` 0 hides it).
- The scene builds the cube the next frame the editor draws. The reply's `sky.pictureSize` is the cube edge of the last frame, 0 while none is loaded. A file that fails is logged.
- Naming the same files again reloads them.
- It works on OpenGL, Vulkan and WebGPU, the web build included. The editor itself draws with OpenGL.

An unknown face key, or a rotation that is not a number, is `bad_sky`.

#### `lightShafts`

The sun's beams through the air, saved as `globalLighting.lightShafts`. The reply has all five keys.

| Key | Type | Meaning |
| --- | --- | --- |
| `enabled` | bool | Turns the shafts on. |
| `intensity` | number, 0 to 16, default 1 | How much of the sun's light the air scatters, times the light's colour and intensity. |
| `density` | number per metre, 0 to 1, default 0.004 | How thick the air is. Beams fade with distance by it too. |
| `distance` | number, metres, 1 to 500, default 50 | The farthest from the camera the air is lit. |
| `anisotropy` | number, 0 to 0.95, default 0.5 | How much brighter the air is looking toward the sun than across it. |

- The sun that casts them is the first directional light that casts a shadow, with shadow maps. A sun with no shadow has none.
- A point or a spot light lights the air too when its own `shafts` is over 0 (`set_light`): a glow round the light, in beams where the light casts a shadow. It uses this `density`, `distance` and `anisotropy`, and `intensity` multiplies it. The six nearest such lights of a frame do.
- The beams show where the light passes between what casts shadows, also with the sun off screen or behind the camera.
- A height fog shapes the air (thicker below its height, thinner above), and any fog hides beams behind it.
- They are added after the fog and before transparent draws.
- OpenGL, Vulkan and WebGPU, the web build included.

#### `grade`

The scene's colour grade, for any visual style. The reply has all four keys.

| Key | Type | Meaning |
| --- | --- | --- |
| `lut` | string | An image of the project, as a path relative to it, or `""` for no grade. |
| `strength` | number, 0 to 1, default 1 | How much of the table's colour replaces the picture's. |
| `blendLut` | string | A second table, or `""` for none. |
| `blend` | number, 0 to 1 | How far the first table's colour goes toward the second's. |

- The first table's colour is mixed toward the second's by `blend`, and `strength` of that replaces the picture's. Moving `blend` turns one look into the other without the ungraded picture between. With no `lut` the cross starts from the picture itself.
- The image is a strip of N slices of N by N texels, N * N wide and N high (256 by 16, 1024 by 32): red across a slice, green down it, blue picking the slice.
- The tables and the mixes are applied after the tonemap, to the colour as the screen shows it (sRGB-encoded). A table graded in a paint program beside a capture gives the game that look.
- The editor's Scene Settings writes a neutral strip (`luts/neutral.png`) to grade in a paint program.

The editor reads both files before it writes anything. A file that cannot be read is `grade_lut_missing`, one that is not a strip is `grade_lut_not_a_strip`, and a wrong type is `bad_grade`.

#### `softToon`

What the `soft_toon` style reads from the scene.

| Key | Type | Meaning |
| --- | --- | --- |
| `shade` | `[r, g, b]`, default `[0.6, 0.6, 0.78]` | What a surface out of a directional light is multiplied by. |
| `threshold` | number, 0 to 1, default 0.5 | Where the two tones meet. |
| `edge` | number, 0.001 to 0.5, default 0.04 | How wide the edge between them is. |
| `rim` | number, 0 to 4, default 0.2 | Light where a surface turns away from the camera. |
| `line` | number, 0 to 16, default 2 | The width of the ink line around a drawn surface, in pixels of a picture 1080 lines high. 0 is no line. |
| `ink` | `[r, g, b]`, default `[0.22, 0.18, 0.28]` | What the albedo under the line is multiplied by. |

- The line has its mesh's depth and motion, so a camera's depth of field and TAA treat it as the mesh.
- Under this style a material's `roughness` is its Cel: 0 is lit like any matte surface (ground, walls) and has no ink line; 1 has the two flat tones of a drawn character and the full line.
- A material's `lineWidth` (`set_material_property`) multiplies its line.
- Cutout and double-sided materials and the terrain have no line.
- A mesh with hard edges gets a closed line too: the hull is pushed along normals smoothed over its edges.

#### `watercolor`

What the `watercolor_comic` style reads from the scene.

| Key | Type | Meaning |
| --- | --- | --- |
| `vignette` | number, 0 to 2, default 1 | How much of the sheet is left unpainted around the picture. 1 is about 7 % of the height of the screen. 0 is no border at all. |
| `hatchInterval` | number, 0 to 10, default 0.5 | The seconds between two drawings of the pencil strokes in the shade. 0 keeps the same strokes. |
| `fadeDistance` | number, 0 to 100000, default 150 | The distance in metres at which a far surface is half faded into the sheet. 0 fades nothing. |
| `shade` | `[r, g, b]`, default `[0.32, 0.38, 0.6]` | What a surface out of the light is washed with. |
| `hatch` | number, 0 to 2, default 1 | The weight of the pencil strokes. 0 draws none. |
| `line` | number, 0 to 4, default 1 | The width of the ink line as a multiple of the usual one. 0 draws no line. |
| `ink` | `[r, g, b]`, default `[0.17, 0.14, 0.17]` | The colour of the line. |
| `boil` | number, 0 to 4, default 1 | How far each new drawing lands from the last one. 1 is about half a pixel either way. 0 keeps every border where it is. |
| `paperInterval` | number, 0 to 60, default 2 | The seconds the picture stays on one sheet of paper before it is taken to a new one, with another grain and another brush along the border. 0 keeps the same sheet. |
| `surface` | string, default `none` | What is done to the colour of every surface before the light. `none` leaves the textures as painted. `watercolor` filters a texture with detail into flat brushed patches and does nothing to flat colours such as a palette texture. See [watercolor-textures.md](watercolor-textures.md). |

Under this style a material's `roughness` is its own line: 0 has none, 0.4 and up a full one.

#### `pencil`

What the `pencil_comic` style reads from the scene. The style is a pencil drawing filled with opaque paint: a thin dark line, flat tones with a brushed border between them, colour up to the edge of the picture and no sheet of paper. It draws the `watercolor_comic` materials with that style's shaders, so a material's `roughness` is its own line here too.

| Key | Type | Meaning |
| --- | --- | --- |
| `tones` | number, 2 to 5, default 3 | How many flat tones a surface has from the shade to the full light. |
| `shade` | `[r, g, b]`, default `[0.46, 0.46, 0.8]` | What a surface out of the light is washed with. |
| `line` | number, 0 to 4, default 0.7 | The width of the pencil line. 1 is about a pixel of a picture 1080 lines high. 0 draws none. |
| `ink` | `[r, g, b]`, default `[0.1, 0.09, 0.12]` | The colour of the pencil. |
| `boil` | number, 0 to 4, default 1 | How far each new drawing lands from the last one. 0 keeps every border where it is. |
| `redrawInterval` | number, 0 to 10, default 0.5 | The seconds between two drawings. 0 keeps the same one. |
| `fadeDistance` | number, 0 to 100000, default 300 | The distance in metres at which a far surface has lost half of its colour. 0 fades nothing. |
| `clouds` | number, 0 to 1, default 0.5 | How much of the sky the painted clouds cover. 0 paints none, and none are painted over a background close to black. |
| `surface` | string, default `none` | `none` or `watercolor`, as under `watercolor`. |

#### `comic`

What the `comic` and `comic_no_normal` styles read from the scene.

| Key | Type | Meaning |
| --- | --- | --- |
| `threshold` | number, 0 to 1, default 0.52 | Where the light tone meets the shade. |
| `shade` | `[r, g, b]`, default `[0.22, 0.22, 0.22]` | What a surface out of the light keeps: albedo times this. |
| `ink` | `[r, g, b]`, default `[0.02, 0.02, 0.02]` | The colour of the line. |
| `line` | number, 0 to 4, default 1 | The width of the ink line as a multiple of the usual one. 0 draws none. |
| `lineRelative` | bool, default `false` | `false`: the line's width is in pixels, a thinner part of the picture at 4K than at 1080p. `true`: it is that many pixels of a picture 1080 high, as wide a part of the screen at every resolution. |
| `detail` | number, 0.1 to 10, default 1 | How readily a crease or a depth step gets a line. Higher draws more. |
| `highlight` | number, 0 to 4, default 1 | The hard highlight times the material's specular. 0 draws none. |
| `highlightSize` | number, 0.1 to 8, default 1 | How large the highlight is as a multiple of the usual one. |
| `inkFadeStart`, `inkFadeEnd` | number, metres, default 0 and 0 | From where the ink line starts to fade and from where it is gone, so a far crowd is not a black mass. At 0 and 0 it never fades. The end is held at or past the start. |
| `halftone` | number, 0 to 1, default 0 | Dots of the lit tone in the shade, as a print's: large at the border with the light and gone in the deep shade. 0 is the flat shade. |
| `halftoneSize` | number, 2 to 64, default 6 | The side of a dot's cell in pixels. |

#### `toon`

What the `toon` style reads from the scene.

| Key | Type | Meaning |
| --- | --- | --- |
| `litThreshold` | number, 0 to 1, default 0.45 | How much light a surface must take to be in the full band. |
| `midThreshold` | number, 0 to 1, default 0.12 | The same for the middle band. It is held at or below `litThreshold`. Under it a surface is in the shade. |
| `midTone` | number, 0 to 1, default 0.55 | What the middle band keeps of the full one. 1 makes two tones. |
| `brightness` | number, 0 to 4, default 0.45 | How bright the lit bands are. |
| `shade` | `[r, g, b]`, default black | What a surface in the shade keeps of each light: albedo times this. |
| `highlight` | number, 0 to 4, default 1 | The hard highlight times the material's specular. 0 is none. |
| `rim` | number, 0 to 4, default 1 | The rim along the silhouette times the material's own. 0 is none. |
| `highlightSize` | number, 0.1 to 8, default 1 | How large the highlight is as a multiple of the usual one. |
| `rimWidth` | number, 0.1 to 8, default 1 | How far the rim reaches in from the silhouette as a multiple of the usual one. |

#### `disney`

What the `disney` style reads from the scene.

| Key | Type | Meaning |
| --- | --- | --- |
| `indirectBounces` | int, 0 to 4 | The indirect light gathers in one frame. More than 4 is 4. 0 adds no indirect light, 1 gathers the direct light once, and each extra pass bounces the last one again. `null` clears it. |

- When it is cleared, the scene draws with `graphics.indirectBounces` of `project.json`, or with 2 when that key is missing too.
- It is saved in the scene as `globalLighting.disney.indirectBounces`, only while the scene names its own.
- A wrong type or a negative number is `bad_disney` and writes nothing.
- The reply's `disney` holds `indirectBounces` (the scene's, `null` for none), `projectIndirectBounces` and `drawnBounces`, the one the view uses.
- Only the Disney style reads it, on OpenGL, Vulkan and WebGPU, the web build included.

### `set_environment`

Sets the background of the active camera, the scene's sky, fog and light shafts. It writes through the same paths as `set_scene_settings`, with the same objects, replies and errors.

| Argument | Type | Meaning |
| --- | --- | --- |
| `background` | `[r, g, b]` or `[r, g, b, a]` | The background of the active camera. |
| `fog` | object | As `fog` of `set_scene_settings`. |
| `sky` | object | As `sky` of `set_scene_settings`. A colour given as `sky` is read as the background. |
| `lightShafts` | object | As `lightShafts` of `set_scene_settings`. |

## Viewport capture

### `capture_viewport`

Writes a PNG of the last drawn 3D view of the editor, without panels or gizmos. The editor viewport draws with OpenGL.

| Argument | Type | Meaning |
| --- | --- | --- |
| `path` | string | A path that ends in `.png`, absolute or relative to the project. A relative path stays inside the project. |

The picture is the frame already drawn, so call it after `frame_node`, or any other edit, has returned.

This is the editor's view. A PNG of the running game, UI included, is the `screenshot` command of `game_command`. See [Play the game](#play-the-game).

## Particles

### `set_particle`

Sets a particle emitter on a node that already has one (`create_node(kind="particles")`). The object arguments have the shape the scene JSON uses.

Besides the arguments in the tables below, the tool takes `name` (string, the node) and `restart` (bool, default `false`: starts the emitter again).

The reply adds `lodLevel`.

#### Emission

| Argument | Type | Meaning |
| --- | --- | --- |
| `rate` | number | Particles a second. |
| `playMode` | string | The emitter's play mode. |
| `duration` | number | The length of one run. |
| `playing` | bool | Whether the emitter plays. |
| `startDelay` | number | Seconds to wait before the first particle. |
| `maxParticles` | int, up to 100000 | The most particles alive at once. |
| `bursts` | list of objects | The bursts. See below. |
| `simulationSpeed` | number | Scales the emitter's time. |
| `paused` | bool | Holds the emitter as it is. Not saved. |
| `step` | number | Moves a paused emitter on by that many seconds. Not saved. |
| `localSpace` | bool | The particles stay in the node's space. |

A burst entry has `time`; `count` (sets both ends) or `countMin` and `countMax` (drawn for each cycle, both included); `cycles` (default 1; 0 repeats while playing); `interval` (seconds between cycles, default 0.01); and `probability` (0 to 1, default 1).

#### Shape

| Argument | Type | Meaning |
| --- | --- | --- |
| `shape` | string | `point`, `sphere`, `box`, `cone`, `circle` or `line`. |
| `sphereRadius` | number | The radius of a `sphere`. |
| `boxExtents` | `[x, y, z]` | The extents of a `box`. |
| `coneAngleDeg`, `coneRadius`, `coneLength` | number | The `cone`. |
| `circleRadius` | number, default 1 | The radius of a `circle`. The circle is in the node's local XY plane and the velocity is radial. |
| `radiusThickness` | number, 0 to 1, default 1 | 0 emits from the rim, 1 from the whole disc. |
| `arc` | number, degrees, default 360 | The part of the circle that emits. |
| `arcMode` | string | `random`, `loop`, `pingPong` or `step`. |
| `arcSpeed` | number | Arc sweeps a second, for `loop` and `pingPong`. |
| `lineLength` | number | A `line` emits along the node's local X over this length. |

#### Start values

| Argument | Type | Meaning |
| --- | --- | --- |
| `lifetime` | number | The life of a particle in seconds. |
| `size` | number | The start size. |
| `sizeMin`, `sizeMax` | number | A start size drawn between the two. |
| `size3D` | bool | With `size3DMin` and `size3DMax` (`[x, y, z]`), a start size per axis. One random pick is used for the three axes, so the aspect holds. Billboards use X as width and Y as height. |
| `speedMin`, `speedMax` | number | The launch speed. |
| `spread` | number | The spread of the launch. |
| `velocity` | `[x, y, z]` | A velocity added to the launch. |
| `velocityRange` | object | `{min [x, y, z], max [x, y, z]}`: a launch velocity of its own, whatever the shape. Each particle adds one drawn between `min` and `max`, axis by axis, in the node's space (m/s). With `speedMin` and `speedMax` at 0 it is the whole launch. Off at zero. |
| `rotationMin`, `rotationMax` | number, degrees | The start rotation. Each particle picks once between them. Equal values are that angle. A value that is not a number leaves that end. |
| `color` | list of numbers | The start colour. |
| `colorRandom` | bool | With `colorMax`, a start colour drawn between `color` and `colorMax`. |
| `alphaStart` | number | The start alpha. |

#### Motion

| Argument | Type | Meaning |
| --- | --- | --- |
| `gravity` | number | The emitter's gravity. |
| `gravityEnabled` | bool | Turns the gravity on. |
| `collide` | bool | The particles collide. |
| `dampen`, `bounce` | number, 0 to 1 | What a collision takes from the speed, and how much it bounces. |
| `dieOnCollision` | bool, default `false` | A particle dies where it first touches something. It needs `collide`. |
| `noise` | object | Perlin noise. See below. |
| `forces` | list of objects | Up to 8 force fields. The list replaces the one before. See below. |
| `limitVelocity` | object | `enabled`; `limit` (a number), or `mode`, `constant` and `keys` for a curve; `dampen` (0 to 1 per 1/30 s, default 1); `drag` (the speed is multiplied by 1 - drag × dt). |
| `killRule` | object | `{shape, center, size, normal, killInside, worldSpace}`: ends particles by where they are. `shape` is `none`, `box`, `sphere` or `plane`. `size` is the half extents, and its x is the radius of a sphere. |

`noise` keys: `enabled`, `strength`, `frequency`, `scrollSpeed`, `octaves` (1 to 3), `damping`, `positionAmount` (default 1), `rotationAmount` (default 0), `sizeAmount` (default 0) and `quality`.

- `quality` is `low` (1D), `medium` (2D) or `high` (3D); `1d`, `2d` and `3d` are accepted too. The default is `high`.
- Each amount multiplies the noise into that property. Position offsets the particle, rotation is in degrees a second, and size scales by (1 + noise). Zero leaves that property alone.

A `forces` entry is `{type, strength, position, axis, worldSpace, falloff, radius, minRadius, power, coneAngle, frequency, scrollSpeed, overLifetime}`:

- `type` is `directional`, `radial`, `vortex`, `turbulence` or `drag`.
- `directional` pushes along `axis` (m/s²). `radial` pushes away from `position`, and a negative `strength` pulls toward it. `vortex` turns around `axis`, with `strength` in degrees a second.
- `falloff` is `none`, `sphere`, `tube` or `cone`.
- `position` and `axis` are in the node's space unless `worldSpace` is set.

#### Curves over the life

`sizeOverLifetime`, `colorOverLifetime`, `alphaOverLifetime`, `velocityOverLifetime` and `rotationOverLifetime` are objects of one shape: `enabled`, `mode`, `constant`, `keys`.

- `mode` is `constant`, `curve`, `randomConstants` or `randomCurves`.
- A key is `{t, v, interp, in, out}`. A colour key is `{t, rgb}` and may carry `a`, an alpha that multiplies the particle's.
- `interp` says how the curve goes on to the next key: `linear`, `step`, `smooth`, or `easeIn`, `easeOut` and `easeInOut` followed by `Quad`, `Cubic`, `Quart`, `Quint`, `Back` or `Bounce` (`easeInQuad`, `easeOutBounce` and so on).
- `in` and `out` are the slopes of a `smooth` key. Left out, they are taken from the neighbouring keys.
- The random modes give each particle a value between `constant` and `constantMax`, or between the curves `keys` and `keysMax`.
- `colorOverLifetime` also takes `random` with `keysMax`: a colour drawn between two gradients.

`sizeSeparateAxes` (bool) uses `sizeOverLifetime` as X and `sizeOverLifetimeY` and `sizeOverLifetimeZ` (objects of the same shape) for the other axes. `sizeOverLifetime.enabled` turns all three on.

#### Drawing

| Argument | Type | Meaning |
| --- | --- | --- |
| `renderMode` | string | `billboard`, `stretchedBillboard` (alias `stretched`), `horizontalBillboard` (alias `horizontal`), `verticalBillboard` (alias `vertical`), `mesh`, `prefab` or `none`. Spaces are ignored. |
| `billboard` | bool | The card faces the camera. When `billboard` and `renderMode` are both set, `renderMode` wins. |
| `renderAlignment` | string | For mesh mode: `local` (default, follows the node), `world` (world axes while the node turns), `view` (faces the camera) or `velocity` (the mesh's +Z along the travel). |
| `lengthScale`, `velocityScale` | number, defaults 2 and 0 | For `stretchedBillboard`. |
| `meshId` | string | The library mesh drawn in mesh mode. |
| `meshCollider` | string | For mesh mode: `none`, `sphere`, `box`, `capsule` or `mesh`. An empty string is `none`. |
| `prefabId` | string | Makes each particle an instance of that prefab and selects `renderMode` `prefab`. |
| `materialId` | string | A library material. Its shader and albedo draw the card. `""` clears it. |
| `textureFile` | string | The texture of the card. |
| `shader` | string | The shader of the card. |
| `shading` | string | `alpha`, `additive`, `opaque`, `multiply` or `subtract`. |
| `emission` | number | Multiplies the colour. Past 1 it glows (bloom). |
| `frameBlend` | bool | Fades a sheet from each frame into the next. |
| `uvScroll` | `[u, v]` | Slides a repeating texture, per second. |
| `flipU` | number, 0 to 1 | The share of particles born mirrored. |
| `cutoff` | object | `{enabled, mode/constant/keys, edgeWidth, edgeColor, edgeIntensity}`: dissolves the card where the texture's alpha is under the threshold (0 to 1 over the life), with a lit edge. `edgeWidth` is 0 to 0.5. |
| `softDistance` | number, metres | A card fades as it nears what is drawn behind it, so it does not end in a line at the floor or a wall. 0 is off. |
| `cameraFade` | `[near, far]` | A particle is gone `near` metres in front of the camera and whole from `far` on. Any shader. |
| `secondTexture` | object | A second texture mixed into the first. See below. |

How the modes draw:

- `billboard`, `horizontalBillboard` and `verticalBillboard` draw the quad. `mesh` draws `meshId`. With an empty mesh, mesh mode draws the quad only when a texture or a custom shader is saved and `materialId` is empty.
- `stretchedBillboard`: the quad's U runs along the velocity, with the head (u = 1) on the particle and the tail behind. The width is the size and the length is size × `lengthScale` + speed × `velocityScale`. A still particle is a billboard.
- `none` draws no card. `prefab` draws the instance and skips the card and the ribbon.
- `emission`, `frameBlend`, `cutoff`, `softDistance` and the `subtract` shading act on cards drawn with the `particle` shader only. `subtract` takes the particle's colour away from what is behind it.
- The `particle_distortion` and `particle_distortion_additive` shaders ignore `shading`.

Material, texture and shader:

- `materialId` picks a library material for billboard, horizontal, vertical and mesh modes. Its shader and albedo replace the texture and shader fields.
- An empty `materialId` keeps the saved `textureFile` and `shader`, which still apply. A saved file is not rewritten into a material.

Mesh mode with a collider:

- A new emitter starts on `sphere`. A saved file with no key stays `none` and keeps the card.
- `none` creates no node. With any other value each live particle is a runtime node with the mesh, the material and that collider.
- `sphere`, `box` and `capsule` are dynamic. The shape is the mesh's box times the particle size, and the capsule's longest axis is its height. `mesh` stays static.
- Birth writes the pose and the launch velocity, and a dynamic body then keeps the pose. Death parks the node for the next particle. Saving the scene skips those nodes.

Prefab mode:

- A non-empty `prefabId` wins over `renderMode` in the same call. An empty string clears the field.
- The editor instantiates the prefab too, even though physics is paused there, so a dynamic body holds the birth pose in the editor. In the game the prefab's collider owns the motion after birth.
- Size multiplies the prefab file's scale.
- Colour, shading, texture, shader, the emitter's gravity, `collide`, noise and trails do not apply.
- The emitter's collision module does not run, so `collisionPrefab` does not fire from it. `deathPrefab` still fires.

`secondTexture` is `{file, mode, strength, scale [u, v], scroll [u, v]}`:

- It is mixed into the first texture on whatever the particle shader draws. `file` `""` turns it off. `scroll` is per second.
- `mode` is `mask`, `multiply`, `add`, `subtract`, `blend` or `distort`. `mask` multiplies the alpha by its red and alpha. `distort` pushes the first texture's coordinates by its red and green; a `strength` of 0.05 is plenty.
- With a sheet of frames its coordinate is the sheet's: scale by `[columns, rows]` to have it once per frame.

#### Sprite sheet

| Argument | Type | Meaning |
| --- | --- | --- |
| `columns`, `rows` | int | The grid of the sheet. |
| `startFrame` | int | The first frame. |
| `startFrameMax` | int | With `startFrame`, a random start frame for each particle between the two. `startFrame` alone sets both. |
| `frameCount` | int | How many frames play. |
| `fps` | number | Frames a second. |
| `sheetLoop` | bool | The sheet loops. |
| `frameOverTime` | object | A curve of the same shape as the over-lifetime curves, with values 0 to 1, that picks the frame over the life instead of `fps`. |
| `sheetCycles` | number | Repeats `frameOverTime` that many times over the life. |

#### Trails, ribbon and ring

`trails` is `{enabled, lifetime, minVertexDistance, width, dieWithParticles, sizeAffectsWidth, inheritParticleColor}`. A trail keeps at most 16 points and fades toward the tail.

`ribbon` is `{enabled, width, sizeAffectsWidth, widthHead, widthMiddle, widthTail, uv, tileLength, smooth, breakDistance, colors}`: one strip through the live particles in birth order, facing the camera, with the emitter's texture and shader (lightning, whips, sword wakes).

- The cards still draw. `renderMode` `none` leaves the ribbon alone.
- `width` is in metres (times the particle size with `sizeAffectsWidth`), times `widthTail` at the oldest particle, `widthMiddle` half way and `widthHead` at the newest.
- `uv` is `stretch` (the texture once along the ribbon) or `tile` (once every `tileLength` metres).
- `smooth` (0 to 8) adds points on a curve between particles.
- `breakDistance` does not join two particles farther apart than that. 0 is off.
- `colors` is `{enabled, left, center, right, leftMiddle, centerMiddle, rightMiddle}`, each `[r, g, b, a]`.

`ring` is `{enabled, mode/constant/keys, segments, arc, innerColor, middleColor, outerColor, middle, innerHeight, outerHeight, uv, uvRepeat, colorMode, innerColorEnd, middleColorEnd, outerColorEnd}`: a ring in place of the card (shock waves, auras).

- The particle's size is the outer diameter, so `sizeOverLifetime` grows the wave. The billboard render modes turn the ring; `horizontalBillboard` lays it on the ground.
- `mode`, `constant` and `keys` give the inner radius as a share of the outer, 0 to 1 over the life.
- `segments` is 3 to 128. `arc` is in degrees; under 360 the ring is a crescent.
- `innerColor`, `middleColor` and `outerColor` are `[r, g, b, a]`, each times the particle's colour and alpha. `middle` (0 to 1) is where the middle colour sits.
- `innerHeight` and `outerHeight` push the edges along the axis, in outer radii.
- `uv` is `across` (the default: the texture's middle column from the inner edge to the outer), `planar` (as on the card) or `strip` (u round the arc `uvRepeat` times).
- `colorMode` is `fixed`, `overLife` or `random`, with `innerColorEnd`, `middleColorEnd` and `outerColorEnd`.

#### Prefabs spawned by particles

| Argument | Type | Meaning |
| --- | --- | --- |
| `birthPrefab` | string | Spawns with each particle. Its emitters stop when the particle dies. |
| `birthFollow` | bool, default `true` | Keeps the spawned prefab on the particle. |
| `collisionPrefab` | string | Spawns when a particle collides. `""` clears it. |
| `deathPrefab` | string | Spawns when a particle dies. `""` clears it. |
| `inheritVelocity` | number, 0 to 1 | Adds that share of the particle's velocity to the launches of the spawned emitters. |
| `inheritColor` | bool | Multiplies the start colour of the spawned emitters by the particle's colour. |
| `subEmitterLimit` | int, 1 to 4096, default 256 | The most copies of the three prefabs this emitter has out at once. An event that comes while that many are out makes none. Less than 1 or not a whole number answers `bad_subEmitterLimit`; more than 4096 is 4096. |

`inheritVelocity` and `inheritColor` apply to birth, collision and death copies. Each copy is a whole instance of the prefab: for one effect on each of thousands of particles use `parentParticles` with `emitOn`.

#### Emitter tree

`parentParticles` is `{enabled, position, rotation, scale, color, inheritVelocity, dieWithParent, emitOn}`. With it on, the emitter is fed by the particles of the emitter on its parent node: every live particle of that emitter runs this emitter's whole emission of its own (rate, bursts, `startDelay`, `duration` and `playMode`, counted from that particle's birth), from where that particle is. Make the node a child of the feeding emitter's node.

- `position`, `rotation`, `scale` and `color` are each `never`, `birth` or `always`. `never`: not inherited (for `position`, born from the node itself). `birth`: as the parent's particle was when each particle was born. `always`: carried along with it. The defaults are `position` `always` and the rest `never`.
- `inheritVelocity` is 0 to 1.
- `emitOn` is `life` (the default), `collision` or `death`. With `collision` or `death` a source begins where a particle of the parent emitter touches something (the parent needs `collide`) or dies, stays there, and runs this emitter's emission once: `startDelay`, then `rate` and `bursts` for `duration`, whatever `playMode` says. `always` is then as `birth`, and `dieWithParent` does nothing. See "Emitting on a collision or a death" in `guide/particles.md`.
- `get_node` reports `fed` (the parent node has an emitter) and `sources`.

#### Level of detail

`lod` is `{enabled, levels}`, with up to 4 levels of `{distance, rateScale, hidden, emitWhileHidden}`, chosen by the distance from the camera to the node. `emitWhileHidden` keeps a hidden level emitting.

#### Options the sidecar does not declare

The editor's `set_particle` command accepts these keys, but the tool in `server.py` does not declare them as arguments, so they cannot be passed through the MCP tool. They are saved in the scene JSON under the same names.

| Key | Meaning |
| --- | --- |
| `immortal` | bool. The particle is not removed when its life ends. |
| `pivot` | `[x, y]`. The card's centre from the particle, in card sizes. |
| `arcSteps` | int. The steps of `arcMode` `step`. |
| `uvRect` | `[x, y, w, h]`. The part of the texture that is drawn from. |
| `corners` | `{enabled, positions [[x, y] x4], colors [[r, g, b, a] x4]}`, in the order lower left, lower right, upper right, upper left. |
| `alphaRandom`, `alphaMax` | bool, and a number 0 to 1. A start alpha drawn for each particle between `alphaStart` and `alphaMax`. |
| `accelerationRange` | `{min [x, y, z], max [x, y, z]}`. An acceleration drawn for each particle, axis by axis, in the node's space as it was at birth. |
| `positionOverLifetime` | `{enabled, x, y, z}`. Three curves over the life (each as an over-lifetime curve), in metres in the node's space at birth, added to the simulated place. |
| `rotation3D` | `{enabled, startMin, startMax, velocityMin, velocityMax, accelerationMin, accelerationMax, curves, x, y, z, aboutAxis, axisMin, axisMax}`. Degrees about X, Y and Z. A billboard card stops facing the camera and stands in the frame of `renderAlignment`, a mesh turns, and emitters fed by its particles inherit the whole orientation. |

#### Errors

| Error | Cause |
| --- | --- |
| `bad_render_mode` | Unknown `renderMode`. The mode stays. |
| `bad_render_alignment` | Unknown `renderAlignment`. |
| `bad_mesh_collider` | Unknown `meshCollider`. The collider stays. |
| `material_not_found` | Unknown `materialId`. |
| `bad_noise` | A bad `noise`, an unknown `quality` included. The noise stays. |
| `bad_trails`, `bad_forces`, `bad_lod` | A bad value in that object. |
| `bad_velocity_range`, `bad_parent_particles`, `bad_ribbon`, `bad_second_texture`, `bad_ring` | A bad value in that object. |
| `bad_subEmitterLimit` | `subEmitterLimit` is not a whole number, or is less than 1. |
| `bad_immortal`, `bad_pivot`, `bad_arcSteps`, `bad_uvRect`, `bad_corners`, `bad_alphaMax`, `bad_acceleration_range`, `bad_position_over_lifetime`, `bad_rotation_3d` | A bad value in one of the keys the sidecar does not declare. |

### `import_effekseer`

Brings an Effekseer effect (`.efkefc` or `.efkproj`) into the scene, as Assets > Import Effekseer Effect does, with no file dialog.

| Argument | Type | Meaning |
| --- | --- | --- |
| `path` | string | Absolute, or relative to the project folder. |
| `scale` | number, default 1 | What one unit of the effect is in metres. |

The effect is rebuilt out of the engine's own emitters (`MostlyHarmless/EffekseerImport.h`); Effekseer's runtime does not play it.

- The result is an empty node named after the file, with a particle node for each node of the effect, in the same tree. A node under another is fed by the particles of the one above (`parentParticles` of `set_particle`).
- The node is left in the scene, selected, and saved as a prefab.
- The effect's textures are imported as `import_texture` does, from where the effect names them (beside the effect file). Its models (`.efkmodel`) become library meshes with no source file.
- Time in Effekseer is frames of 1/60 s; the emitters get seconds.

The reply has `name`, `prefabId`, `emitters`, `toolVersion` and `notes`. `notes` has one line, `<node>: <what>`, for each thing an emitter does not have and that was left out or approximated. Read them: sounds, materials from the material editor, most force fields, triggers and dynamic parameters are not carried.

Errors: `file_not_found`, `not_an_effect`, `damaged_file`, `no_nodes`, `no_scene_path`, `scale_invalid`.

## Terrain, lines, sprites, tilemaps and reactive fog

### `set_terrain`

Sets the parameters of a Terrain on a node that already has one (`create_node(kind="terrain")`). The terrain is generated again when a parameter changes. It also sculpts the ground and paints its layers, a touch of a brush at a time.

| Argument | Type | Meaning |
| --- | --- | --- |
| `name` | string | The node. |
| `resolution` | int | The resolution of the height map. |
| `mapSize` | number | The size of the map. |
| `maxHeight` | number | The greatest height. |
| `noiseScale` | number | The scale of the noise. |
| `seed` | int | The seed of the noise. |
| `octaves` | int | The octaves of the noise. |
| `lacunarity`, `gain` | number | How the octaves change in frequency and in weight. |
| `uvTiles` | number | How many times the texture repeats. |
| `materialId` | string | The terrain's material. |
| `regenerate` | bool, default `false` | Generates the terrain again even when nothing changed. |
| `sculpt` | list of touches | Each `{mode, at, radius, amount, falloff, height}`: `mode` `raise` or `lower` (`amount` metres of the world, default 1), `smooth` (`amount` 0 to 1, default 1) or `flatten` (`amount` 0 to 1 of the way to `height`, a height in the world, required). `at` is `[x, z]` in the world, `radius` metres (default 1), `falloff` 0 to 1 (default 0.5). 4096 at most. |
| `paint` | list of touches | Each `{layer, at, radius, opacity, falloff}`: `layer` `grass`, `dirt`, `rock`, `snow`, or `none` to take paint away; `opacity` 0 to 1 (default 1). 4096 at most. |
| `clearSculpt`, `clearPaint` | bool | Takes all the sculpting or all the paint away, before the touches of the same call. |
| `read` | list of `[x, z]` | The reply's `heights` has the ground's height in the world at each place, `null` off the terrain. 4096 at most. |

- The touches are applied in the order given, the sculpting first, after any regeneration the call asks for. The mesh and the collider are made again once, at the end.
- The edits are kept a sample of the grid each and saved with the scene. A change of `resolution` brings them to the new grid.
- A place, a radius, a metre of a raise and a height are of the world, whatever the scale of the terrain's node.
- Paint is drawn by a terrain material. With another material it is kept and not seen.
- The brushes of one call cover 64 million samples of the grid between them at most, a `smooth` touch counting four times. A call that asks for more answers `too_many_samples` and changes nothing.

The reply has `resolution`, `mapSize`, `maxHeight`, `noiseScale`, `seed`, `materialId`, `sculpted`, `painted`, and with touches `touched`: how many of them met the ground.

Errors: `no_terrain_on_node`, `material_not_found`, `bad_sculpt`, `bad_paint`, `bad_clearSculpt`, `bad_clearPaint`, `bad_read`, `too_many_samples`. A touch that cannot be read, a place that is no number among them, refuses the call. A refused call changes nothing: no setting, no clearing and no touch of it is applied.

See `docs/terrain.md`.

### `set_line`

Sets a Line on a node (`create_node(kind="line")`): a ribbon through a list of points that faces the camera.

| Argument | Type | Meaning |
| --- | --- | --- |
| `name` | string | The node. |
| `positions` | list of `[x, y, z]` | Replaces the points. 256 at most. They are in the node's space, or in the world's with `useWorldSpace`. |
| `width` | number, metres | Sets both ends. |
| `startWidth`, `endWidth` | number, metres | Each end. |
| `color` | `[r, g, b]` or `[r, g, b, a]` | Sets both ends. |
| `startColor`, `endColor` | `[r, g, b]` or `[r, g, b, a]` | Each end. |
| `loop` | bool | Joins the last point to the first. |
| `useWorldSpace` | bool | The points are in world space. |

A new line has two local points, (0, 0, 0) and (0, 0, 1), width 0.1, white, with `loop` and `useWorldSpace` off. In the scene JSON it is `type: "line"` with `positions`, `startWidth`, `endWidth`, `startColor` and `endColor` as `[r, g, b, a]`, `loop` and `useWorldSpace`.

Errors: `no_line_on_node`, `bad_positions` (more than 256 points included), `bad_<field>`.

### `set_sprite`

Sets a Sprite on a node that already has one (`create_node(kind="sprite")`).

| Argument | Type | Meaning |
| --- | --- | --- |
| `name` | string | The node. |
| `textureFile` | string | The texture. |
| `color` | list of numbers | The tint. |
| `size` | number | The size. |
| `billboard` | bool | The sprite faces the camera. |
| `shading` | string | The blend mode. |
| `flipX`, `flipY` | bool | Mirror the sprite. |
| `pivot` | `[x, y]` | The point of the picture that is at the node, as a share of its width and height from its bottom-left corner. `[0.5, 0.5]` is its middle (the default), `[0.5, 0]` the middle of its bottom edge. Flipped, the sprite turns over about it. Each is held to -8..9. |
| `columns`, `rows` | int | The grid of a sprite sheet. |
| `startFrame`, `frameCount` | int | The frames that play. |
| `fps` | number | Frames a second. |
| `loop` | bool | The animation loops. |
| `playing` | bool | The animation plays. |
| `frame` | int | The current frame. |
| `sortingOrder` | int | A higher order draws in front of other ordered sprites. 0 with `ySort` off keeps the order by distance to the camera. |
| `ySort` | bool | Inside the same order, a higher world Y draws behind. |
| `clips` | list of objects | Replaces the named frame ranges. Each item is `{name, startFrame, frameCount, fps?, loop?, events?}`. `fps` (above 0) and `loop` are the clip's own; left out, it plays at the sprite's. `events` is a list of `{frame, message}`, at most 16, the frame counted from the clip's first: the node's bus gets the message when the clip comes to it. An empty list clears them. |
| `clip` | string | Plays that named range. An empty string clears the active name and leaves the live range. |
| `pixelsPerUnit` | number | Sizes the sprite from the texture. 0 keeps `size`. |
| `crisp` | bool | Samples the nearest pixel. The UI atlas stays linear. |
| `spriteFx` | list of objects | Replaces the effects, up to three. Each item is `{name, amount, speed}`; `amount` and `speed` default to 1. An empty list clears them. |
| `fxColor` | list of numbers | The colour the effects share. |

Errors, each of which leaves the sprite unchanged:

| Error | Cause |
| --- | --- |
| `bad_clips` | A bad `clips` list. |
| `bad_clip` | An unknown clip name. |
| `bad_pivot` | `pivot` is not two numbers. |
| `bad_pixels_per_unit` | `pixelsPerUnit` is not a number. |
| `bad_crisp` | `crisp` is not a bool. |
| `bad_sprite_fx` | A bad `spriteFx` list or an unknown effect name. |
| `bad_fx_color` | A bad `fxColor`. |

### `set_tilemap`

Sets a Tilemap on a node that already has one (`create_node(kind="tilemap")`). Cell (0, 0) is the bottom-left corner. -1 is an empty cell. Tile 0 is the top-left tile of the sheet.

| Argument | Type | Meaning |
| --- | --- | --- |
| `name` | string | Path or unique bare name. |
| `textureFile` | string | The tile sheet. |
| `columns`, `rows` | int | The grid of the sheet. |
| `tileSize` | number | The size of a tile in the world. |
| `width`, `height` | int | The size of the map in cells. A resize is done first and keeps the overlapping corner. Each edge is clamped to 1 to 1024, and the cell count is clamped to 262144 by shrinking the height, then the width. |
| `sortingOrder` | int | As a sprite's. |
| `cells` | list of int | A flat list in row-major order; y = 0 is the bottom row. It must match the resulting `width` × `height`. |
| `layers` | int, 1 to 8 | How many layers the map has: each a grid of its own, drawn over the one before, all of the same sheet. More adds empty ones over those there are; fewer drops the upper ones. |
| `layer` | int | The layer that `cells`, `fill`, `setTiles`, `paintTerrain` and `read` of this call are of. 0, the bottom one, when left out. |
| `layerName` | string, 64 bytes at most | The name of that layer. Nothing in the engine goes by it. |
| `layerVisible` | bool | False leaves that layer undrawn, in the editor and in the game. Its tiles stop what they stop all the same. |
| `crisp` | bool | Samples the nearest pixel. The UI atlas stays linear. |
| `fill` | list of `[x, y, width, height, tile]` | Sets the cells of each rectangle that are inside the map. |
| `setTiles` | list of `[x, y, tile]` | Sets single cells. |
| `read` | `[x, y, width, height]` | Gives back the tiles of the rectangle, 4096 cells at most: `tiles`, row by row from the bottom one, and `read`, the rectangle as cut to the map. |
| `terrains` | list of `{name, firstTile, tiles}` | Replaces the sets of tiles that join by themselves, 32 at most. `tiles` is 16 (the four sides count) or 47 (the corners too). |
| `paintTerrain` | list of `{terrain, rect}` or `{terrain, cells}` | Paints a rectangle `[x, y, width, height]` or a list of `[x, y]` with a terrain: each cell and those round it take the tile their neighbours call for. `"terrain": ""` empties the cells. |
| `retile` | bool | Works out again the tile of every cell that is of a terrain. |
| `animations` | list of `{tile, frames, fps}` | Replaces the tiles that change by themselves, 64 at most: every cell with `tile` shows `frames` (1 to 32 tiles) in turn, `fps` a second (6 when left out). |
| `collision` | `none`, `solid` | With `solid` the map stops bodies and characters. |
| `solid` | list of int | The tiles that are solid. Empty: every tile. |
| `oneWay` | list of int | The tiles that are platforms, solid from above only. |
| `slopes` | list of `{tile, left, right, ceiling}` | Replaces the tiles that are slopes, 256 at most. Each is solid under a straight line from its left side to its right one; `left` and `right` are the line's heights there, from 0 (the tile's bottom) to 1 (its top), 0 and 1 when left out. With `ceiling` true it is solid over the line. |
| `collisionDepth` | number | How thick the solid tiles are along the map's z. 0 is one tile. |

The edits of a part of the map come after the size and `cells`, in the order `fill`, `setTiles`, `paintTerrain`, `retile`.

A tile may be laid another way in its cell: add 268435456 to its number to turn it over from left to right, 536870912 from top to bottom, and 1073741824 across its diagonal (the diagonal first, as Tiled has them). A quarter turn clockwise is the tile + 1342177280, a half turn + 805306368, and a quarter turn the other way + 1610612736. `solid`, `oneWay`, `terrains` and `animations` name a tile by its number alone. A cell is solid when the tile of any of its layers is.

With `collision` `solid` the scene keeps a Collider on the tilemap's node for the solid tiles and one on a child node `One way` for the platforms, each the tiles joined into boxes. A map of more than 4096 cells gives them in pieces, one for each 64 by 64 cells; a box is whole in the piece it begins in, so a floor is one box however long, and a tile that changes makes again only the pieces whose boxes changed. They follow the map, and `set_collider` sets their layer and friction. Another collider or a character on the tilemap's node leaves the map's tiles with no collider.

A slope's heights are as its tile is on the sheet: a cell that lays the tile flipped or turned turns the slope with it. `{"tile": 10, "left": 0, "right": 1}` rises to the right, `left` 0 and `right` 0.5 with `left` 0.5 and `right` 1 beside it rise one tile over two, and `left` equal to `right` is a slab. A slope tile is neither solid nor a platform. With slopes listed, the Collider of the solid tiles is the outline of everything solid, tiles and slopes together, with one wall for each straight stretch of its edge: a rise of many tiles is one face, and a body goes up it and onto the ground at its top with nothing to catch on.

The reply carries the map's settings, `cellCount`, `layers`, `layerInfo` (a `{name, visible}` for each layer from the bottom one) and `slopes`, without the cells, and `painted` when the call edited a part of the map. A tilemap has no sprite effects. `guide(topic="terrain-sprites-lines")` has the tile each neighbourhood of a terrain takes and the calls a behaviour makes on the map.

Errors, each of which changes nothing:

| Error | Cause |
| --- | --- |
| `bad_cells` | The list does not match the size. |
| `bad_sorting_order`, `bad_crisp`, `bad_retile` | Not an integer; not a bool. |
| `bad_layers`, `bad_layer` | Not an integer from 1 to 8; not a layer the map has. |
| `bad_layer_name`, `bad_layer_visible` | Not a string of 64 bytes or fewer; not a bool. |
| `bad_fill`, `bad_set_tiles` | An entry that is not integers of that count, a rectangle with no size, a tile under -1, or a single cell outside the map. |
| `bad_read` | Not four integers, no cell inside the map, or more than 4096. |
| `bad_terrains` | Not a list of up to 32 `{name, firstTile, tiles}` with a name each, no name twice, a first tile of 0 or more, and 16 or 47 tiles. |
| `bad_paint_terrain`, `unknown_terrain` | A stroke with neither or both of `rect` and `cells`, or a cell outside the map; a terrain that is not in the list. |
| `bad_animations` | Not a list of up to 64 `{tile, frames, fps}`, a tile twice, no frames or more than 32, or an `fps` of 0 or under. |
| `bad_collision`, `bad_solid`, `bad_one_way`, `bad_collision_depth` | A value other than `none` and `solid`; a list that is not indices from 0 up; a depth under 0. |
| `bad_slopes` | Not a list of up to 256 `{tile, left, right, ceiling}`, a tile under 0 or twice, a height that is not a number from 0 to 1, a `ceiling` that is not a bool, or a line that leaves nothing solid. |

### `set_reactive_fog`

Sets a Reactive fog box on a node (`create_node(kind="reactiveFog")`): low ground fog that parts around characters and dynamic bodies and slowly closes back in.

| Argument | Type | Meaning |
| --- | --- | --- |
| `name` | string | The node. |
| `size` | `[x, y, z]` | The full size of the box, centred on the node. The ground is searched inside it, so the box must enclose the floor. |
| `fogHeight` | number | The thickness of the fog above the ground. |
| `resolution` | int, 16 to 256 | Simulation cells along the longer side. |
| `layerCount` | int, 4 to 64 | Stacked slices used to draw it. More is smoother and costs GPU. |
| `color` | `[r, g, b]`, 0 to 1 | The colour. |
| `density` | number, 0 to 4 | The opacity. |
| `refillRate` | number | How fast cleared fog fills back in, per second. A low value keeps trails longer. |
| `pushStrength`, `swirl`, `damping` | number | How movers stir the fog and how long the motion lasts. |
| `noiseScale`, `noiseSpeed` | number | Drifting detail. |
| `edgeFade` | number | The fade distance at the sides of the box. |
| `autoPushers` | bool | Characters and dynamic bodies push the fog. |
| `findGround` | bool, default `false` | Searches the ground again, after props have moved. |
| `refill` | bool, default `false` | Fills the box with fog again. |

Returns the current settings.

## Sound

### `set_sound`

Sets a Sound on a node that already has one (`create_node(kind="sound")`).

| Argument | Type | Meaning |
| --- | --- | --- |
| `name` | string | The node. |
| `clip` | string | An audio file, such as `audio/beep.wav`. `list_clips` lists them. |
| `volume` | number | The volume. |
| `loop` | bool | The sound loops. |
| `spatial` | bool | The sound is placed in the world. |
| `playing` | bool | The sound plays. In the editor `true` starts it now and `false` stops it: a sound is silent there until it is played. |
| `playOnLoad` | bool | The sound starts when the game loads the scene. |
| `mute` | bool | The sound is muted. |
| `pitch` | number | The pitch. |
| `bus` | string | `sfx`, `music` or `master`. |
| `refDistance`, `maxDistance` | number | The distances of a spatial sound. |

Errors: `no_sound_on_node`.

#### Several clips

The editor's `set_sound` command also accepts `clips`, an array of paths such as `audio/wind_a.wav`. The tool in `server.py` does not declare `clips`, so it cannot be passed through the MCP tool.

- An empty array clears the list.
- With zero or one entry the Sound keeps playing `clip`.
- With two or more, each play picks one file that exists. A looping Sound picks another when the clip ends, and does not repeat the clip that just played when another file exists.
- A missing file is skipped. When every entry is missing the Sound stays silent.
- A `clips` that is not an array is `bad_clips`.
- The reply includes `clips`, and `get_node` includes `clips` when the list is not empty.

See `docs/audio.md`.

## Animation

### `set_animator`

Sets an Animator, which plays a clip on the skinned character it belongs to. The Animator is a child of the character's root: `create_node(kind="animator", parent=<the character>)` makes that node.

| Argument | Type | Meaning |
| --- | --- | --- |
| `name` | string | The node. |
| `attach` | bool, default `false` | Puts an Animator on the named node itself. |
| `clip` | string | A clip file, such as `Content/Hero_idle.mhclip`. `""` for none. |
| `loop` | bool | The clip loops. |
| `speed` | number | 1 is the clip's own speed. |
| `playing` | bool | `false` holds the pose. |
| `time` | number, seconds | A seek. Events it jumps over are not published. |
| `alwaysAnimate` | bool | The character is posed every frame whatever the project's level of detail says. For the player. |
| `play` | bool, default `false` | Rewinds and plays. |

The clip graph (states and transitions) is built by a behaviour and is not saved.

Errors: `no_animator_on_node`, `bad_<field>`.

## Physics

### `set_collider`

Sets the Collider of a node that already has one (`create_node(kind="collider", parent=<node>)` puts one on the parent).

| Argument | Type | Meaning |
| --- | --- | --- |
| `name` | string | The node. |
| `shape` | string | `box`, `sphere`, `capsule` or `mesh`. |
| `mesh` | string | With `shape` `mesh`: the library mesh whose triangles make a static collider, up to 100 000. `""` for none. |
| `meshCoarse` | bool | A mesh collider is made of the coarse form of the mesh's virtualized file (`set_mesh_virtual`), a few thousand triangles, in place of the authored mesh. A mesh with no such file keeps the authored one. |
| `halfExtents` | `[x, y, z]` | Half the size of a box. |
| `radius` | number | The radius of a sphere or capsule. |
| `height` | number | The height of a capsule. |
| `trigger` | bool | The collider is a trigger. |
| `motionType` | string | `static`, `kinematic` or `dynamic`. |
| `mass` | number, kg | The mass of a dynamic body, in place of the one its size gives it. 0 goes back to the mass of its size. |
| `center` | `[x, y, z]` | Where the shape is, in the node's space. |
| `ccd` | bool | A fast dynamic body does not pass through thin walls. |
| `contactReports` | bool, default `false` | The game is told what this body meets, where and how hard (`PhysicsWorld::contacts`). A trigger tells none. |
| `friction`, `restitution` | number | The surface. |
| `planar` | bool | A dynamic body stays on the XY plane: it moves in X and Y and spins around Z. |
| `oneWay` | bool | Solid from above. A body or a character coming from below passes through. Triggers ignore it. |
| `layer` | string or int | The name of a live project layer, or its index. |

Errors: `bad_layer` for an unknown layer name, `bad_mass`, `bad_center`, `unknown_mesh`, `bad_mesh_coarse`. A HeightField collider (terrain) is refused.

### `set_character`

Sets the Character controller of a node that already has one (`create_node(kind="character", parent=<node>)` puts one on the parent).

| Argument | Type | Meaning |
| --- | --- | --- |
| `name` | string | The node. |
| `radius`, `height` | number | The capsule. |
| `maxSlope` | number, degrees | The steepest slope it walks up. |
| `layer` | string or int | The name of a live project layer, or its index. |
| `planar` | bool | The character moves in X and Y and keeps the node's Z. Gravity still pulls down. |

Errors: `bad_layer` for an unknown layer name.

### `get_physics_layers`

Returns the project's collision layers. It takes no arguments.

Each layer has its `index`, `name`, `builtin` and `collides` (the names of the layers it collides with). `saved` is `false` while `project.json` has no `physics` block and the five builtin layers apply.

### `set_physics_layers`

Changes the project's collision layers and which of them collide, and saves `project.json`. It is the Physics tab of Project Settings. The game reads the result the next time it opens the project.

| Argument | Type | Meaning |
| --- | --- | --- |
| `remove` | list of names or indices | Layers to remove. The index of a removed layer stays empty. |
| `add` | list of names | New layers, appended, up to 32 layers in all. A new layer collides with Default, Environment and Characters. |
| `rename` | list of objects | `[{"layer": name or index, "name": new name}]`. |
| `pairs` | list of objects | `[{"a": layer, "b": layer, "collide": true or false}]`. A pair is set both ways at once. |

The arguments are applied in that order: `remove`, `add`, `rename`, `pairs`. The five builtin layers are neither removed nor renamed. Unsaved edits in the Physics tab are replaced by what is saved. The layers are stored under the `physics` key of `project.json` (`layers`, `matrix`).

Returns the layers, as `get_physics_layers`.

Errors: `bad_layer`, `builtin_layer`, `bad_add`, `bad_rename`, `bad_pairs`, `no_project`, `save_failed`, or a sentence that says what is wrong with a name. A refused call changes nothing.

### `set_joint`

Sets a Joint on a node: it ties the node's Collider to another node's Collider, or to the world. `list_nodes` reports `joint`.

The node must have a collider, and one of the two bodies must be dynamic. Joints exist only in Play. The pose the two bodies have when play starts is the joint at rest (angle 0, travel 0).

| Argument | Type | Meaning |
| --- | --- | --- |
| `name` | string | The node. |
| `index` | int, default 0 | Which joint of the node. The index one past the last adds a joint, so the first call on a node adds its first joint. |
| `remove` | bool | Takes that joint off. |
| `kind` | string | `fixed`, `hinge`, `ball`, `cone`, `slider` or `distance`. See below. |
| `other` | string | The other node, by name or by a path from the scene root such as `Car/Body`. `""` ties to the world. |
| `anchor` | `[x, y, z]` | In this node's space. |
| `otherAnchor` | `[x, y, z]` | `distance` only. In the other node's space, or in the world with no other node. |
| `axis` | `[x, y, z]` | In this node's space. |
| `limits` | bool | Turns the limits on. |
| `limitMin`, `limitMax` | number | Degrees for a hinge and for a cone's twist; metres for a slider (min ≤ 0 ≤ max, measured from the rest pose); for `distance`, the shortest and longest length. With `limits` off a distance joint keeps the length it starts with. |
| `swing` | number, degrees | How far a `cone` swings from `axis`. |
| `springFrequency` | number, Hz | 0 is rigid. With `springDamping`, softens the limits of a hinge or slider, or turns a distance joint into a spring. |
| `springDamping` | number | 0 rings, 1 settles. |
| `friction` | number | Resists movement: N m on hinge and cone, N on slider. |
| `motor` | string | `off`, `velocity` or `position`. Hinge and slider only. |
| `motorTarget` | number | For `velocity`, deg/s or m/s. For `position`, degrees or metres, held. A positive target turns this node counter-clockwise seen from the tip of the axis, or moves it along the axis. |
| `motorForce` | number | The cap of the motor, N m or N. 0 is as much as it takes. |
| `collide` | bool, default `false` | Whether the two bodies still collide with each other. |
| `breakForce` | number, newtons | What the joint holds before it breaks. 0 never breaks. A 10 kg body hanging still pulls about 98. |

| Kind | Behaviour |
| --- | --- |
| `fixed` | Welded. |
| `hinge` | Turns around `axis` through `anchor`: a door, a wheel. |
| `ball` | Turns freely around `anchor`: a chain link. |
| `cone` | A ball that swings up to `swing` degrees from `axis` and twists within the limits: a shoulder, a hip. |
| `slider` | Moves along `axis` without turning: a piston, a drawer. |
| `distance` | Keeps `anchor` and `otherAnchor` within a distance: a rope that holds, a spring. |

A broken joint is gone until play restarts, and its node gets the `jointBroken` event.

Returns the settings, the number of joints on the node, `built`, `value` (the angle or travel, in Play) and `problem`: empty, or why the joint would not be made (`node_has_no_collider`, `other_not_found`, `other_has_no_collider`, `other_is_this_node`).

Errors: `bad_kind`, `bad_motor`.

### `set_vehicle`

Sets a Vehicle on a node: a car, a truck, a three-wheeler. `list_nodes` reports `vehicle`.

The node's Collider is the chassis and must be dynamic, with a mass. The wheels are not bodies: each is a cast from the chassis to the ground, with a suspension spring. Forward is the node's -Z and up is +Y. Vehicles exist only in Play; a game drives one from a behaviour with `Vehicle::setInput` (`docs/physics.md`).

The first call on a node adds the vehicle with four wheels at the corners of its box collider: the front pair steers, the rear pair is driven and has the hand brake.

| Argument | Type | Meaning |
| --- | --- | --- |
| `name` | string | The node. |
| `remove` | bool | Takes the vehicle off. |
| `fillCar` | bool | `true` replaces the wheels with four at the corners of the box collider. |
| `wheels` | list of objects | The whole list of wheels, at most 16. See below. |
| `positionsFromNodes` | bool | `true` puts every wheel that names a node where that node is now. Applied after `wheels`. |
| `maxTorque` | number, N·m, default 500 | The most the engine gives. |
| `minRpm`, `maxRpm` | number, defaults 1000 and 6000 | Where the engine idles and tops. |
| `automatic` | bool, default `true` | Changes gear by itself and reverses on a negative throttle. `false` leaves the gear to `Vehicle::setGear`. |
| `gearRatios` | list of numbers | Engine turns per turn of the gear box, first gear first. 1 to 12 ratios, each above 0. Default `[2.66, 1.78, 1.3, 1, 0.74]`. |
| `reverseRatio` | number, default 2.9 | The reverse gear. |
| `shiftUpRpm`, `shiftDownRpm` | number, defaults 4000 and 2000 | Where an automatic changes gear. |
| `differentialRatio` | number, default 3.42 | Turns of the gear box per turn of the wheels. Higher pulls harder and tops out sooner. |
| `limitedSlip` | number, default 1.4 | How much faster one wheel of an axle may turn than the other before all the torque goes to the slower one. 1 locks them together; a large number lets one spin. |
| `antiRoll` | number, N/m, default 1000 | The bar that ties the two suspensions of an axle. 0 is none. |
| `maxTilt` | number, degrees, default 180 | The most the vehicle may lean from upright. 180 lets it roll over. |
| `centerOfMass` | `[x, y, z]`, metres | Moves the centre of mass from the middle of the collider, along the node's axes. A car that rolls over in corners wants `[0, -0.3, 0]`. |
| `keepInertia` | bool | Off by default. With the centre of mass moved the body is harder to turn, its springs a little stiffer, and the vehicle rests a few centimetres higher; `true` keeps the collider's own inertia, so it rests as with the centre in the middle. |
| `wheelCast` | string, default `cylinder` | `cylinder` casts the wheel's own shape and climbs kerbs; `ray` casts one ray down its middle and is cheaper. |

Each item of `wheels` is an object. A key left out keeps what the wheel of that index had, or the default for a new index.

| Key | Type | Default | Meaning |
| --- | --- | --- | --- |
| `node` | string | `""` | The node that shows the wheel: a name, or names joined by `/` from the scene root. A lone name is looked for under the vehicle's node first. In Play the vehicle moves and turns this node and keeps its scale. Empty shows nothing. |
| `position` | `[x, y, z]` | `[0, 0, 0]` | The centre of the wheel as it is modelled, in the vehicle node's space. |
| `radius` | number, metres | `0.35` | At least 0.01. |
| `width` | number, metres | `0.25` | At least 0.01. |
| `suspensionUp` | number, metres | `0.1` | How far the wheel moves up from `position`. |
| `suspensionDown` | number, metres | `0.2` | How far it moves down. |
| `springFrequency` | number, Hz | `1.5` | 1 to 2 is a road car, 3 and more a race car. |
| `springDamping` | number | `0.5` | 0 keeps bouncing, 1 settles without overshooting. |
| `steer` | number, degrees | `0` | The most this wheel steers, 0 to 89. 0 does not steer. |
| `driven` | bool | `false` | The engine turns it. |
| `brakeTorque` | number, N·m | `1500` | The brake pedal on this wheel. |
| `handBrakeTorque` | number, N·m | `0` | The hand brake on this wheel. |
| `grip` | number | `1` | Multiplies the tyre's friction. 1 is a road tyre on a road; below 1 slides. |

A wheel left of the middle (`x` below 0) and one right of it at the same `z` are an axle: they share a differential when either is driven, and an anti-roll bar. A driven wheel with no partner has a differential of its own.

Returns the settings, `created`, `wheels` (each with `nodeFound`), `positionsMoved` and `problem`: empty, or why the vehicle would not be made or would not move (`node_has_no_collider`, `collider_not_dynamic`, `no_wheels`, `wheel_node_not_found`, `no_driven_wheel`).

Errors: `no_vehicle_on_node` (for `remove`), `bad_wheels`, `bad_gearRatios`, `bad_wheelCast`, `bad_vector`, `bad_<argument>` for a value of the wrong type, `bad_wheel_<key>` for one inside a wheel. A refused call changes nothing.

### `set_ragdoll`

Sets a Ragdoll on a node (`create_node(kind="ragdoll", parent=<the character>)`): it lets the character fall limp.

The listed bones become capsules tied by cone joints. While it is active, in Play, the physics moves them in place of the animation, the Animator's clip is held still and the character's node follows the body. Turning it off puts the animation back where the body lies.

| Argument | Type | Meaning |
| --- | --- | --- |
| `name` | string | The node. |
| `humanoid` | bool | `true` fills the bone list again from the character's bone names. |
| `bones` | list | Bone names, or objects. See below. |
| `mass` | number, kg, default 70 | The whole body. |
| `friction` | number | The friction of the parts. |
| `selfCollide` | bool, default `false` | The parts collide with each other. |
| `blendTime` | number, seconds | How long it takes to get up when `active` goes `false`: the bones go back to the animation and the node to the ground under the body. Play a get-up clip first if there is one. |
| `active` | bool | Limp or animated. Saved with the scene. |
| `push` | `[x, y, z]`, m/s | A velocity given to every part: the blow that knocks it down. |

Bones:

- `create_node` fills the bones from the character's bone names when it is a humanoid named the usual way: `Hips`, `Spine`, `Spine2` or `Chest`, `Head`, `LeftArm`, `LeftForeArm`, `LeftUpLeg`, `LeftLeg` and the right side, with any prefix.
- `humanoid=true` does that again and returns `humanoidFound`, which is 0 when there is no bone ending in `Hips` or `Pelvis`. In that case list the bones.
- A `bones` item is a bone name, or `{bone, radius, swing, twist, hinge?, axis?, min?, max?}`. `radius` is in metres, half the capsule's thickness. `swing` and `twist` are the degrees the joint to the listed bone above it gives each way.
- A part runs from its bone to the next listed bone below it, or to the bone's first child. A bone with several listed bones below it is a ball.
- A bone with `"hinge": true` is an elbow or a knee: it turns only around `axis` (`[x, y, z]` in the bone's own space) from `min` to `max` degrees, where 0 is the pose it has when the character goes limp. `humanoid=true` sets these for forearms and lower legs so they fold the right way.
- With no bones listed, a humanoid's bones are found when it first goes limp.

Each part starts with the speed its bone had in the animation. The character's own collider or character controller does not collide with the parts but still collides with the world; move or disable it from the game's script if needed.

Returns the settings, `simulating`, `parts` and `gettingUp`.

Errors: `bad_bones`.

In a behaviour the same is done with `mh::Ragdoll` (`Ragdoll.h`): `setActive(true)` and `push(velocity)`.

See `docs/physics.md`.

### `set_soft_body`

Sets a Soft body on a node: the mesh the node draws falls, squashes, wobbles and comes back to its shape. `list_nodes` reports `softBody`.

The node needs a mesh without a skin, and no Collider. The first call on a node adds the soft body. It moves only in Play: the node follows the body, so its children go with it, and the mesh is drawn deformed. It collides with the scene's colliders, and holds up and pushes the dynamic ones with its mass. A game pushes one from a behaviour with `SoftBody::addImpulse` (`docs/physics.md`).

| Argument | Type | Meaning |
| --- | --- | --- |
| `name` | string | The node. |
| `remove` | bool | Takes the soft body off. |
| `mass` | number, kg | Default 10. |
| `stiffness` | number, 0 to 1 | How hard it keeps its shape. Default 0.5 (firm rubber, which holds up a rigid body as heavy as itself); 0.4 is jelly, 0.3 a cushion that sags, 0.2 a sack that slumps, and from 0.65 up it is nearly rigid. |
| `volumeStiffness` | number, 0 to 1 | How hard it keeps its volume. Default 0.9. High bulges where it is squashed; low flattens like a sponge. |
| `damping` | number | How fast it stops wobbling. Default 0.3. |
| `friction` | number | Friction against colliders. Default 0.5. |
| `bounce` | number, 0 to 1 | Default 0. |
| `gravityScale` | number | Scales gravity. |
| `resolution` | int, 1 to 12 | Cells along the longest side of the mesh. Default 4. More follow the shape closer and cost more. |
| `iterations` | int, 1 to 32 | Solver passes a step. Default 8. |
| `layer` | string or int | One collision layer, by name or index, as a collider's. |

- The body is a grid of points that fills the mesh. `resolution` 4 on a cube gives 125 points; 8 gives 729.
- Its points are what collide: something smaller than a cell can sink between them.
- Two soft bodies go through each other, and a ray cast goes through one.
- Changing a setting in Play starts the body again at rest where the node is.

Returns every setting, `points` and `cells` (the grid made for the mesh), `cellSize` in metres, and `problem`: `""`, or why nothing would be simulated: `no_mesh`, `skinned_mesh`, `mesh_has_no_size`.

Errors: `no_soft_body_on_node` (with `remove`), `bad_<argument>` for an argument of the wrong type, `bad_mass`, `bad_layer`. A refused call changes nothing.

## Cloth, rope and spring bones

### `set_cloth`

Sets a Cloth on a node (`create_node(kind="cloth")`): simulated fabric that hangs from its pinned points, moves with the wind and collides with the scene's colliders. It moves in Play; in the editor it shows its rest shape.

| Argument | Type | Meaning |
| --- | --- | --- |
| `name` | string | The node. |
| `shape` | string | `sheet` or `tube`. |
| `width`, `height` | number, metres | The size of a sheet; `height` is also the height of a tube. |
| `topRadius`, `bottomRadius` | number | A tube's radius at the node and at the bottom. |
| `columns`, `rows` | int, up to 64 | Cells across (around, for a tube) and down. More folds finer and costs CPU. |
| `pin` | string | `top` (a curtain, a cape, the waist of a skirt), `corners` (a banner between two posts), `left` (a flag on a pole) or `none` (it falls). |
| `stiffness` | number, 0 to 1 | 1 does not stretch. |
| `bendStiffness` | number, 0 to 1 | 0 is silk, 1 cardboard. |
| `damping` | number | How fast the motion dies. |
| `gravityScale` | number | Scales gravity. |
| `friction` | number | Friction against colliders. |
| `thickness` | number, metres | How far it stays from colliders. |
| `iterations` | int, 1 to 32 | Solver passes. |
| `layer` | string or int | One collision layer, by name or index, as a collider's. |
| `wind` | `[x, y, z]`, m/s | The air's velocity. |
| `windDrag` | number | How hard the air pushes. 0 is no air. |
| `gust` | number, 0 to 1 | 0 is steady, 1 very gusty. |
| `material` | string | A library material id, or `""` for untextured. A double-sided material shows both faces. |

- A `sheet` hangs from the node: its top edge is centred on the node along X, it goes down -Y and faces +Z. A `tube` stands around the node: a skirt.
- The pinned points go with the node. For clothes on a character, put the cloth node under a bone and add kinematic capsule colliders on the bones it should not pass through.
- Changing the shape or a physical setting starts the simulation again from rest.

Returns every setting.

Errors: `no_cloth_on_node`, `bad_shape`, `bad_pin`, `bad_layer`, `unknown_material`. A refused call changes nothing.

### `set_rope`

Sets a Rope on a node (`create_node(kind="rope")`): a rope, cable, vine or chain that starts at the node, hangs, swings and collides with the scene's colliders. It holds nothing up and pulls nothing: rigid bodies do not feel it. It moves in Play; in the editor it shows a straight line.

| Argument | Type | Meaning |
| --- | --- | --- |
| `name` | string | The node. |
| `length` | number, metres | The length. A rope longer than the distance between its ends sags. |
| `segments` | int, 2 to 128 | More segments bend rounder. |
| `radius` | number | Half its thickness, drawn and collided. |
| `sides` | int, 3 to 16 | Faces around the drawn tube. |
| `end` | string | `free`, `point` or `node`. |
| `endPoint` | `[x, y, z]` | For `point`: where the end is pinned, in the rope node's space. |
| `endNode` | string | For `node`: the node the end is pinned to, as a path from the scene root such as `Posts/PostB`, or a bare node name. That node may move. |
| `stiffness` | number, 0 to 1 | 0 is thread, 1 a stiff cable. |
| `damping`, `gravityScale`, `friction`, `iterations`, `layer`, `wind`, `windDrag`, `gust`, `material` | | As in `set_cloth`. |

Under a bone of a character a rope is a tail or a strand of hair.

Returns the current settings. `endPinned` is `false` when `end` is `node` and the scene has no node at that path.

Errors: `no_rope_on_node`, `bad_end`.

### `set_spring_bones`

Sets Spring bones on a node (`create_node(kind="springBones", parent=<the character>)`): bones the character already has (hair, tail, skirt, ribbons, sleeves) swing after the animation and move its own mesh. Use this, not `set_cloth`, when the model was made with such bones. It swings in Play and needs no physics.

| Argument | Type | Meaning |
| --- | --- | --- |
| `name` | string | The node. |
| `bones` | list | The bones that swing. Replaces the list before. |
| `colliders` | list of objects | Balls the tips stay out of. Replaces the list before. |
| `stiffness` | number, default 0.01 | Metres the tip is pulled back toward the animated pose each 1/60 s. |
| `drag` | number, default 0.4 | The share of its speed a tip loses each 1/60 s. A low value swings long. |
| `force` | `[x, y, z]` | A push in the world each 1/60 s, in metres. Gravity is `[0, -0.0001, 0]`. |
| `radius` | number | How far a tip stays from a ball. |
| `weight` | number, 0 to 1 | 0 is the animation only, 1 the full swing. |

- A `bones` item is a bone node's name, or `{bone, chain?, stiffness?, drag?, radius?, forceScale?}`. `chain` (default `true`) takes every bone below it too, so one entry is a whole strand. A bone with no child is only the tip of the one above. `forceScale` 0 means the force does not pull that bone.
- A `colliders` item is `{bone, offset?, radius?}`: `bone` is a body bone that carries the ball, `offset` is `[x, y, z]` in metres along the bone's axes, and `radius` is in metres.

Returns the settings, the bone names and `missing`: the names with no node under the node's parent.

Errors: `no_spring_bones_on_node`, `bad_bones`, `bad_colliders`, `bad_force`. A refused call changes nothing.

### `set_tail_animator`

Sets a Tail animator on a node (`create_node(kind="tailAnimator", parent=<the character>)`): chains of bones the character already has (a tail, ears, tentacles, antennae, hair, a spine) trail, whip and wave after the animation and move its own mesh. Each bone follows the bone before it, so a turn travels down the chain; for bones that only have to swing each by itself use `set_spring_bones`. It moves in Play and needs no physics. A chain of plain nodes with no Animator works the same.

| Argument | Type | Meaning |
| --- | --- | --- |
| `name` | string | The node. |
| `chains` | list | The chains of bones. Replaces the list before. |
| `colliders` | list of objects | Shapes the bones stay out of. Replaces the list before. |
| every setting | | One argument a setting of the scene file's `tailAnimator` object, with the same name, type and range: `docs/physics.md`, Tail animator. A setting that is not given keeps its value. |

- A `chains` item is a first bone's name, or `{start, end?}`. Without `end` the first child of each bone is followed down to a bone with none. A chain whose first bone is under a bone of another chain, of this node or of another tail animator, hangs from it.
- A `colliders` item is `{node, shape?, offset?, radius?, height?, halfSize?}`. `shape` is `sphere`, `capsule`, `box` or `plane`; `offset` is `[x, y, z]` in metres along the node's axes; a plane is a floor across the node's Y. The node is looked for under the character, then in the whole scene.
- A setting with a `...Curve` argument beside it is multiplied by that curve along the chain. A curve is a list of numbers spread evenly from the first bone to the tip (`[1, 0.2]`), or of keys `{t, v, interp?}`; `[]` takes it away.
- The settings most used: `slithery` (0 a branch, 1 a tentacle), `curling`, `springiness`, `weight`, `maxStretching` (0 keeps the bones' length), `angleLimit`, `gravity`, `waving` with `wavingSpeed` and `wavingRange`, `wind`, `radius`, `ik` with `ikTarget`.
- `collideWorld` holds the bones out of the scene's solid physics colliders too (the ones `set_collider` makes, tile maps, terrain, characters); `worldLayers` is a mask of collision layers and `worldIgnore` a list of node names whose colliders are passed through. `collide2D` is for a 2D game, `collideChains` keeps the chains of the node apart, and `collisionShape` `"chain"` holds the whole bones out and not only their origins.

Returns `chains`, `colliders`, `settings` (every setting as it is now) and `missing`: the names with no node. A chain's bones are looked for under the node's parent.

Errors: `no_tail_animator_on_node`, `bad_chains`, `bad_colliders`, and `bad_<setting>` for a setting of the wrong kind (`bad_gravity`, `bad_slithery_curve`). A refused call changes nothing.

### `set_wind`

Sets the wind of the scene on a node (`create_node(kind="wind")`). It blows the way the node points (its -Z; turn the node with `set_transform`) and every tail animator takes as much of it as its `windInfluence` says. Several winds add up. It blows in Play.

| Argument | Type | Meaning |
| --- | --- | --- |
| `name` | string | The node. |
| `strength` | number, default 1 | The push, in the units of a tail animator's `gravity`: 1 leans a slack tail a little, 10 carries it flat. |
| `wander` | number, default 45 | Degrees the wind turns away from where the node points, to each side. 0 to 180. |
| `wanderSpeed` | number, default 0.25 | How fast it wanders. |
| `gusts` | number, default 0.5 | How much the strength comes and goes: 0 steady, 1 from none to twice. |
| `gustSpeed` | number, default 1 | |
| `turbulence` | number, default 0.3 | A push that keeps changing its way, as a share of the strength. |
| `turbulenceSpeed` | number, default 1 | |
| `variation` | number, default 0.3 | How much the strength differs from place to place. 0 to 1. |
| `variationSize` | number, default 10 | Metres between two places with a wind of their own. |
| `radius` | number, default 0 | Over 0: it blows only inside a ball of that radius round the node. |

Returns the settings.

Errors: `no_wind_on_node`, `bad_<setting>` for a value that is not a number. A refused call changes nothing.

### `skin_mesh_chain`

Gives the mesh a node draws a chain of bones, so a tail animator can move it: for a tail, a tentacle, a rope or a blade of grass modelled as one mesh with no skeleton.

- It cooks a copy of the mesh with the bones into the library and draws it on the node in place of the other.
- It makes the bones' nodes under the node: `Tail0`, `Tail1`... each the parent of the next, and `TailEnd`, which marks where the last bone ends. A tail animator finds its bones by name under the whole character, so the names are new to the character: without `boneName`, the first of `Tail`, `TailB`, `TailC`... that the character has no bone of. Another character of the scene may have bones of the same names.
- It puts an Animator on the node when there is none on it or over it, and adds a `Tail Animator` child with the chain already set. Configure the motion with `set_tail_animator` on that child.
- The scene has to be saved first.

| Argument | Type | Meaning |
| --- | --- | --- |
| `name` | string | The node that draws the mesh. |
| `bones` | integer, default 8 | How many, 1 to 128, of the same length. |
| `axis` | string, default `auto` | The line the bones follow through the middle of the mesh's box: `auto` (its longest side), `x`, `-x`, `y`, `-y`, `z`, `-z`. The chain starts at the low end of the axis, or with a minus at the high end: put the start where the mesh is attached. |
| `start`, `end` | `[x, y, z]` | The line in the mesh's own space, in place of `axis`. Both or neither. |
| `points` | list of `[x, y, z]` | A bent line, in place of the others: a bone from each point to the next. |
| `smoothness` | number, default 0.8 | 0 to 1: how much two neighbouring bones share the mesh where they meet. 0 folds. |
| `boneName` | string | What the bones are called before their number. Left out: `Tail`, or the first of `TailB`, `TailC`... that is free. |

Returns `meshId` (the new mesh), `bones`, `firstBone`, `lastBone` and `tailAnimator` (the child's name).

Errors: `no_mesh_on_node`, `already_skinned`, `bones_exist` (the character already has a bone of that name. The character is the nearest node, from this one up, that has an Animator on it or on a child; over this node, a child that has an Animator and children of its own is another character and does not count), `bone_paths_too_long` (a bone's path holds the names of the bones before it and a mesh file keeps 1024 bytes of one: fewer bones or a shorter name), `bad_bones`, `bad_axis`, `bad_line`, `bad_points`, `bad_smoothness`, `bad_bone_name`, `empty_mesh`, `no_scene_path`, `prefab_edit_active`, `write_failed`, `library_failed`. A refused call changes nothing.

## Liquids

The three liquid components run in Play and in the game, on a renderer that computes on the GPU (Vulkan, WebGPU, OpenGL 4.3). The editor shows the box, the blocks, the emitter and the rectangle. Each tool returns the state. Reading a liquid (level, fill, current, the water's height) and making a splash are for behaviours (`LiquidVolume.h`, `LiquidSurface.h`); there is no MCP tool for them.

### `set_liquid_volume`

Sets a Liquid volume on a node (`create_node(kind="liquidVolume")`): a liquid made of particles, simulated on the GPU. It pours, splashes, runs downhill and fills what holds it.

| Argument | Type | Meaning |
| --- | --- | --- |
| `name` | string | The node. |
| `extents` | `[x, y, z]` | Half the size of the box around the node, in the world. The node's rotation and scale are not read. |
| `cellSize` | number, metres | The detail of the liquid. |
| `capacity` | int, 1024 to 1048576 | The most particles. |
| `viscosity` | number | 0 is water, 1 and more honey. A higher value also calms a pool sooner. |
| `stiffness` | number, 0.1 to 12 | How hard it resists being squeezed. |
| `restDensity` | number | The density at rest. |
| `gravityScale` | number | Scales gravity. |
| `spread` | number, 0 to 2, default 0 | Makes thin layers run. Liquid less than a cell deep cannot push itself apart: at 0 what lands on a flat stone stays there in a heap. At 1 it runs as a sheet of water does, to the edge and off it. Not read by a granular material. |
| `granular` | bool | Makes it sand (gravel, earth) instead of a liquid. |
| `frictionAngle` | number, degrees, 5 to 60 | The slope a granular heap rests at. Dry sand is 30 to 35, gravel 40. |
| `cohesion` | number, 0 to 4 | Makes a granular material hold together as wet sand does. 0 is dry. |
| `castShadows` | bool, default `false` | Granular only. The heap shades the ground, what stands by it and itself, under the sun and the spot lights (not the point lights). It takes the shadows of everything else either way. |
| `color` | `[r, g, b]` | The colour. |
| `opacity` | number, 1 / metres | How fast it hides what is behind it. |
| `refraction` | number | How far it bends what is seen through it. 0 is none. |
| `waveRefraction` | bool, default `true` | Only the waves bend what is seen through it: the bend is measured against the one a level surface gives. Still liquid shows what is under it where it is, and what floats on it leaves no outline of itself on the surface. `false` shifts the whole view through it as well. |
| `reflection` | number, 0 to 1, default 0 | How much it mirrors what stands round it. 1 is water: a mirror at a low angle, clear from above. It mirrors the lit surfaces, the sky and the fog that the picture shows (not particles, the glow of emissive materials, sprites or transparent materials, which are drawn after it) and, for the rest, the light from all round. 0 is a sheen of that light and no mirror. |
| `localLights` | bool, default `false` | The point and spot lights light it one by one: each where it reaches the liquid, as bright as it is there, with its cone, and kept off by what casts its shadow. The six nearest that reach the liquid's box do. `false`: they are taken together at the middle of the box, the same over the whole liquid. |
| `surfaceLevel` | number, 0.05 to 0.9 | Lower is fatter and keeps thin sheets. |
| `drawParticles` | bool | Shows the particles instead, with the library material `material`. |
| `buoyancy` | bool | Dynamic bodies float. |
| `density` | number, kg/m³ | The liquid's density. Water is 1000. |
| `drag` | number, per second | How fast a body takes the liquid's velocity. |
| `material` | string | A library material id, or `""`. |
| `fill` | list of objects | Replaces the blocks of the world that are full of liquid at the start: `[{"center": [x, y, z], "halfSize": [x, y, z]}]`. |

The box and the ground:

- The liquid never leaves the box. It keeps three cells inside its sides.
- The ground is the static colliders inside the box, as a height for each column. Give a collider to the floor, the basin and the rim.
- It cannot fill a closed room or run under a bridge.
- Characters and moving bodies push it aside.

Size:

- Four particles fill a cell, so 100000 particles at a `cellSize` of 0.1 are 25 cubic metres.
- A box of more than about two million cells takes larger cells.
- Changing `extents`, `cellSize` or `capacity` empties it.

Sand:

- A granular material stands in a heap and slides where the heap is steeper than `frictionAngle`. A blade pushes it in a pile and a bucket carries it.
- With `granular`, the box colliders that move (kinematic or dynamic) are met as the boxes they are, turned as their nodes are. Build a blade, a bucket or a truck's bed from box colliders, each on its own node, and move the nodes. A plate counts as at least a cell and a half thick.
- Static colliders are still the ground, a height for each column.
- Nothing floats in it. It is drawn opaque in `color`, with a grain.
- Ground that can be dug is a `fill` block of it lying on the floor.

Buoyancy: a dynamic body floats by the liquid's `density` against its own, which is its collider's mass over its volume. A collider with no mass set is as dense as water.

For liquid that keeps coming, add Liquid emitters under the node.

Errors: `no_liquid_volume_on_node`, `unknown_material`, `bad_material`, `bad_fill`. A refused call changes nothing.

### `set_liquid_emitter`

Sets a Liquid emitter on a node (`create_node(kind="liquidEmitter", parent=<the volume's node or one under it>)`): a tap or a drain.

| Argument | Type | Meaning |
| --- | --- | --- |
| `name` | string | The node. |
| `rate` | number | Particles a second a tap puts in. Four fill a cell. |
| `halfSize` | `[x, y, z]` | The box around the node the tap fills. |
| `velocity` | `[x, y, z]`, m/s | The velocity of the stream, along the node's own axes. Turn the node to aim it. |
| `drain` | bool | `true` makes it a drain: it takes away the liquid within `radius` metres of the node. |
| `radius` | number, metres | The reach of a drain. |
| `active` | bool | `false` stops it. |

Errors: `no_liquid_emitter_on_node`.

### `set_liquid_surface`

Sets a Liquid surface on a node (`create_node(kind="liquidSurface")`): a sheet of water with waves, for a lake, a pond or a puddle. Waves travel on it, meet the shore and come back, and what moves through it leaves a wake. It does not pour or fill; use a liquid volume for that. It is much cheaper than one.

| Argument | Type | Meaning |
| --- | --- | --- |
| `name` | string | The node. |
| `halfX`, `halfZ` | number, metres | The rectangle of the world, each way from the node, at the node's height. Rotation and scale are not read. |
| `cellSize` | number, metres | The detail of the waves. 512 cells a side at most. |
| `waveSpeed` | number, m/s | The speed of the waves. |
| `damping` | number, per second | How fast the waves die. |
| `maxWave` | number, metres | How far from the level a wave may reach. |
| `push` | number | How hard what moves through the water pushes it: the size of a wake. |
| `color` | `[r, g, b]` | The colour. |
| `opacity` | number, 1 / metres | The shallows stay clear and the deep takes the colour. |
| `refraction` | number | As in `set_liquid_volume`. |
| `waveRefraction` | bool, default `true` | As in `set_liquid_volume`. |
| `reflection` | number, 0 to 1, default 0 | As in `set_liquid_volume`. |
| `localLights` | bool, default `false` | As in `set_liquid_volume`. |
| `buoyancy`, `density`, `drag` | | As in `set_liquid_volume`. |

The shore is where a static collider stands over the level: those places are dry. Put the node at the height of the water and colliders on the bed and the banks. With none under it, it is water all over.

Errors: `no_liquid_surface_on_node`.

## Swarm

### `set_swarm`

Sets a Swarm on a node (`create_node(kind="swarm")`): a crowd simulated on the GPU. Tens of thousands of agents walk to a goal, do not overlap, and where a wall is in their way they pile up against it and climb over.

It runs in Play and in the game, on a renderer that computes on the GPU (Vulkan, WebGPU, OpenGL 4.3). The editor shows its box, goal and batches. Returns every setting. A refused call changes nothing.

Damage, shots, queries and events have no MCP command: they are for behaviours (`Swarm.h`).

#### The box, the goal and the walls

| Argument | Type | Meaning |
| --- | --- | --- |
| `name` | string | The node. |
| `extents` | `[x, y, z]` | Half the size of the box, around the node. Only the node's position is read, not its rotation or scale. Everything is in world coordinates. |
| `cellSize` | number, default 0.5 m | The side of a cell of the swarm's map. A box over 256 m takes larger cells. |
| `capacity` | int, 64 to 262144 | The most agents alive at once. |
| `totalLimit` | int | The most agents there will ever be, the dead counted ("this level has 1000 zombies"). Once that many have come in, from the initial batches and every spawner together, no more come. 0 is without end. |
| `goal` | `[x, y, z]` | Where the agents go. |
| `climbCost` | number | How many metres of walking a metre of wall is worth. High, and they look for a gap; low, and they go straight at the wall. |
| `patience` | number, default `0` | Seconds an agent stands held up in a jam before it takes another way: the next gap that is not jammed, then over the wall. 0: one way for all. |
| `crowdCost` | number, default `8` | With a patience: how many times more the ground packed with held up agents costs to those looking for another way. |
| `overClimbCost` | number, default `1` | With a patience: the `climbCost` of those held up at every gap, who go over the wall. |
| `stepHeight` | number | The tallest step they walk up alone. Anything taller is a wall. |
| `climbSpeed` | number | The speed at which they climb over each other at a wall. 0: they never pile up. |
| `pileSlope` | number | The slope of the pile: height for each metre from the wall. Low is a long ramp. |
| `navAreas` | bool, default `true` | Nodes named `NavArea <cost> ...` with a trigger box make the ground inside cost that many times more on the crowd's way to its goal (0: avoided). They are the same nodes a navigation mesh reads. |
| `navMesh` | bool, default `false` | The crowd's way keeps to the floor of the scene's Navigation node. Ground that is not its floor costs a thousand times more, so it is crossed only where there is no other way. See `guide(topic="swarm")`, "The navigation's floor". |
| `spawn` | list of objects | Replaces the batches there at the start: `[{"center": [x, y, z], "halfSize": [x, y, z], "count": n}]`. |

The static colliders inside the box are the ground and the walls. Give the floor and every wall a collider, or the agents walk at the bottom of the box and through the scenery.

For agents that keep coming, add Swarm spawners under the node.

#### Agents

| Argument | Type | Meaning |
| --- | --- | --- |
| `agentRadius` | number | The sphere each agent is to the others. |
| `agentHeight` | number | The height of an agent. |
| `agentSpeed` | number | The walking speed. |
| `speedVariation` | number, 0 to 0.9 | How much the speed differs between agents. |
| `acceleration` | number | How fast an agent reaches its speed. |
| `agentHealth` | number | The health of an agent. |
| `corpseSeconds` | number | How long the dead lie before their place is free. |
| `ragdolls` | int, 0 to 4096 | How many of the dead are a GPU rag doll at a time instead of playing `deathClip`. 0 is none. |

#### Attacks

| Argument | Type | Meaning |
| --- | --- | --- |
| `agentDamage` | number | What each agent deals a second to a target it reaches. |
| `attackReach` | number | How far beyond touching it still reaches. |
| `attackSeconds` | number, default 0 | 0: an agent hurts a target all the while it touches it, and walks on. Above 0 it is an attack: the agent stops at the target, turns to it and attacks once every `attackSeconds`. |
| `attackStrike` | number, 0 to 1 | The share of the attack at which its one blow lands. The blow is worth `agentDamage` × `attackSeconds`. |
| `attackClip` | string | A clip file, as `walkClip`, played over each attack. With none the agent stands in its walk. |

The targets (the player, a tower, a barricade) are told to the swarm by a behaviour (`Swarm::addTarget`), which also takes what was dealt (`takeTargetDamage`). The health is the game's.

#### Statuses

`statuses` is a list of the states some agents can be put in (fire, ice, tar, poison: anything that changes the speed, hurts over time and shows an effect), 8 at most. Each is `{name, speed?, damage?, attack?, linger?, emitter?, rate?, spread?, spreadSeconds?, tint?, tintAmount?}`.

| Key | Meaning |
| --- | --- |
| `speed` | The share of its speed an agent in the state walks at: 1 unchanged, 0.25 a quarter, 0 still, up to 4. |
| `damage` | The health it loses each second. It dies of it as of any damage. |
| `attack` | The share of its damage an agent in the state deals to a target. 0 is none (frozen). |
| `linger` | Seconds the state lasts after an agent leaves a status zone. |
| `emitter` | The name of a child node of the swarm with a particle emitter (rate 0, world space) that shows the state. `""` shows nothing. |
| `rate` | Particles a second that emitter puts out at each agent in the state. The emitter's `maxParticles` is the most at once. |
| `spread`, `spreadSeconds` | The chance each second that an agent touching one in the state catches it, for `spreadSeconds`. Off unless set. In a packed crowd a state that spreads and lasts reaches everyone. |
| `tint`, `tintAmount` | `tintAmount` (0 to 1) draws an agent in the state with its material's colour moved that much toward `tint` `[r, g, b]`. Off unless set. Rag dolls are not tinted, and each tinted state keeps one more set of draws. |

Agents are put in a state in two ways:

- A behaviour calls `Swarm::applyStatus(index, center, radius, seconds)`; `statusIndex(name)` gives the index.
- The scene has a node named `SwarmStatus <name> ...` with a collider set as a trigger (a sphere, a capsule, or a box taken as a capsule along its longer side). Whoever is inside is in the state, and for `linger` seconds after leaving. Such nodes may move and are read a few times a second. The answer's `sceneStatusZones` says how many were found.

In several states at once the speeds multiply and the damages add.

#### Rag dolls

- The GPU throws a rag doll as a blast threw it and stops it at the ground and walls of the swarm's own height map. Nothing passes under a bridge, the dolls touch no physics body and nobody gets up.
- Humanoid models only, found by bone names: hips or pelvis, head, and for each side arm, forearm, upleg or thigh, leg or calf, with the side first (`LeftArm`) or last (`UpperArm_L`, `Shoulder_L`, `Elbow_L`, `LowerLeg_L`).
- With several models each gets an equal share, and every model has to be a humanoid.
- A doll is drawn in rigid pieces, so its joints do not bend smoothly.
- Make `ragdolls` at least the deaths expected in `corpseSeconds`.

#### Drawing

| Argument | Type | Meaning |
| --- | --- | --- |
| `mesh` | string | A skinned library mesh with one material, or `""`. With no mesh the agents are capsules. |
| `material` | string | A library material, or `""` for the untextured one. |
| `walkClip`, `deathClip` | string | Clip files, as an Animator's clip. With no `deathClip` the dead are laid down. |
| `poseCount` | int, 1 to 64 | The steps each clip is drawn in, two draws each. |
| `modelScale` | number | The scale of the model. |
| `modelYaw` | number, degrees | For a model that does not face +Z. |
| `sizeVariation` | number, 0 to 0.5 | How much the size differs between agents. |
| `walkRate` | number | The rate of the walk clip. |
| `castShadows` | bool | The near agents cast shadows. |
| `variants` | list | More models. See below. |

`variants` is a list of up to 32 more models, for a crowd that is not one character. Each item is a mesh id or `{"mesh": id, "material": id}`; with no material, or `""`, it takes the swarm's. The list replaces the one before, and `[]` takes them all away.

- Each agent is drawn as one of the models, `mesh` (when there is one) and these, always the same one, in equal shares.
- All walk and die with `walkClip` and `deathClip`, so their skeletons have to carry the bone paths the clips name.
- Each model costs the draws of one, two a pose. Lower `poseCount` as the list grows: 8 models at 12 poses is 384 draws.

#### Detail by distance

| Argument | Type | Meaning |
| --- | --- | --- |
| `lodDistance` | number | Beyond it an agent is drawn with the mesh's coarse triangles. |
| `drawDistance` | number | Beyond it an agent is not drawn. |
| `shadowDistance` | number | How far the agents cast shadows. 0: as far as `lodDistance`. |
| `animationDistance` | number | Beyond it an agent does not walk through the poses: it stands in one still pose, and the dead lie as the death clip ends. It still moves, is hurt and dies. 0: every agent walks. |
| `farPoses` | int, 1 to 4 | How many still poses there are beyond `animationDistance`. An agent always has the same one. |

- Shadows cost about as much as drawing the agents again, so a short `shadowDistance` is the first thing to try when a camera near the crowd is slow.
- `animationDistance` saves draws, not work for each agent. Where agents walk, a model costs a draw for each pose of both clips; where they do not, `farPoses` + 1.
- Each different distance among `lodDistance`, `shadowDistance` and `animationDistance` starts one more level of detail with its own draws (4 levels at most), so equal distances are cheaper.
- All of them, `drawDistance` too, are multiplied by the project's `graphics.lod.bias`.

#### Errors

`no_swarm_on_node`, `unknown_mesh`, `unknown_material`, `bad_spawn`, `bad_variants`.

### `set_swarm_spawner`

Sets a Swarm spawner on a node (`create_node(kind="swarmSpawner", parent=<the swarm's node or one under it>)`). It puts agents into the swarm until it has put in `limit` of them or the swarm is full.

| Argument | Type | Meaning |
| --- | --- | --- |
| `name` | string | The node. |
| `rate` | number | Agents a second. |
| `halfSize` | `[x, y, z]` | The box around the node the agents are spread over. |
| `limit` | int | How many it puts in. 0 is without end. |
| `active` | bool | `false` stops it. |

Returns the state. Errors: `no_swarm_spawner_on_node`.

## Navigation

### `set_navigation`

Sets a Navigation on a node (`create_node(kind="navigation")`): the walkable floor of the scene, measured from the colliders that stand still. Moving bodies, characters and triggers are left out.

Nav agents and `Scene::findPath` use the first active Navigation of the scene. The node is the middle of the area and the height of its floor; the area does not turn with the node.

| Argument | Type | Meaning |
| --- | --- | --- |
| `name` | string | The node. |
| `size` | `[width, depth]`, metres | The area, along x and z. |
| `cellSize` | number | The side of a cell: about half the agent's radius to its whole radius. With the mesh method it is the side of the boxes the world is measured with, never wider than half `agentRadius`. |
| `agentRadius`, `agentHeight` | number | The agent a cell must have room for. |
| `stepHeight` | number | The highest step between two cells. |
| `probeUp` | number | How far above the node the ray that looks for the floor starts. |
| `probeDown` | number | How far below the node it reaches. |
| `layerMask` | int | Which physics layers are floor and obstacle. |
| `bakeOnStart` | bool, default `true` | The game measures the floor when the scene starts. |
| `bake` | bool, default `false` | Measures it now in the editor, to check it. |
| `pathFrom`, `pathTo` | `[x, y, z]`, world | Given together, they ask for a path over the baked floor. |
| `plane` | string, default `xz` | `xz` is a 3D floor. `xy` is for a 2D world. |
| `method` | string, default `mesh` | On the `xz` plane: `mesh` or `grid`. |
| `background` | bool | Mesh only: bakes on another thread while the game runs. |

The floor is not saved. The game measures it when the scene starts (`bakeOnStart`) and when a behaviour calls `requestBake`, as a dungeon builder does after it builds.

Under a roof keep `probeUp` lower than the ceiling. On open ground with hills raise both probes.

#### What the reply adds

- With `bake=true` and the grid: `cols`, `rows`, `walkable` (cells) and `bakeMs`.
- With `bake=true` and the mesh: `polygons`, `tiles` and `bakeMs`.
- With `pathFrom` and `pathTo`: `pathFound` and `path`, the points to walk through, the goal last.
- `method` says which method is in use.

#### The `mesh` method

The floor is held as polygons, built with Recast from the triangles of the static colliders found between `probeDown` below the node and `probeUp` (plus the agent's height) above it. Paths are found by Detour.

- It follows walls at any angle, keeps `agentRadius` away from every wall and `agentHeight` under every ceiling, walks ramps up to 45 degrees and steps up to `stepHeight`.
- It has floors one above another (a bridge, a second storey). Raise `probeUp` to take the upper floors in.
- `background=true` bakes on another thread while the game runs: the mesh takes the place of the old one some updates later, and agents wait for the first one, so a large level does not hold a frame. `bake=true` in the editor is always done at once.
- A behaviour that opens a door or drops a wall calls `Navigation::requestBake(boxMin, boxMax)`: only the tiles the box touches are built again.

Two kinds of nodes are read at each bake, by name:

- A node named `NavLink ...` with a child node is a way that is not floor, from the node to its first child (a drop, a jump, a ladder). It goes both ways unless the name has "one way". Both ends must be within about half a metre of floor. An agent crosses it in a straight line (`NavAgent::onLink` is true meanwhile). An agent with a character controller is only steered along the ground, so its links should be drops and steps.
- A node named `NavArea <cost> ...` with a box collider (make it a trigger) makes the floor inside the box cost that much a metre in a path, plain floor being 1 (`NavArea 4 mud`). `NavArea 0` is no floor.

A scene may have several Navigation nodes with different `agentRadius`. Each nav agent uses the one made for the narrowest agent at least as wide as its own radius.

#### The `grid` method

The floor is held as square cells, one height a cell.

#### The `xy` plane

For a 2D world. The area is `size` wide (x) and high (y) around the node, at the node's z. No floor is looked for: a cell is walkable when an agent's circle there touches no static collider. `agentHeight`, `stepHeight` and the probes are not used. Agents move in x and y without turning the node. The `xy` plane always uses the grid.

#### Errors

`no_navigation_on_node`, `bad_<field>`, `bad_path`. Nothing changes on an error.

### `set_nav_agent`

Sets a Nav agent on a node: it walks the node to a destination along the scene's Navigation. `list_nodes` reports `navAgent`.

| Argument | Type | Meaning |
| --- | --- | --- |
| `name` | string | The node. |
| `attach` | bool, default `false` | Puts a nav agent on the node if it has none. |
| `speed` | number, m/s | The walking speed. |
| `stoppingDistance` | number | How near the destination counts as arrived. |
| `turnSpeed` | number, degrees a second | How fast the node turns to face the way it walks (+Z forward). 0 leaves its rotation. |
| `radius` | number, metres | How wide it is to the others. |
| `avoidance` | bool, default `true` | It walks round the other agents, the characters and the bodies that are not static. |
| `avoidLayers` | int | A bit mask of the layers of characters and bodies it walks round. All by default. Other agents always count. |

- A behaviour gives the destination at run time (`NavAgent::setDestination`, `Navigation.h`). Nothing moves in the editor.
- A node that also has a character controller is moved through it, so it collides and falls. A node without one is moved directly and kept on the floor.
- With `avoidance`, box, sphere and capsule colliders are each taken as a circle. When something that stands still blocks its way for a second, the agent looks for another way, and waits if there is none (`NavAgent::blocked`).

Errors: `no_nav_agent_on_node`, `bad_<field>`.

## Dungeon and city builders

### `set_dungeon_builder`

Sets a Dungeon builder on a node (`create_node(kind="dungeonBuilder")`): a level made from a seed, by one of six models. All models give the same kind of plan: rooms, links, steps, a start and an end.

| Model | What it builds |
| --- | --- |
| `prefabs` (default) | Room prefabs set door to door on a grid of cells. |
| `free` | Room prefabs set door to door on no grid, at any angle. |
| `pieces` | A grid of cells filled with piece prefabs where their sides fit (wave function collapse). |
| `tiles` | 2D: rooms and corridors drawn onto a Tilemap. |
| `caves` | 2D: a cave grown onto a Tilemap. |
| `learned` | 2D: a level drawn onto a Tilemap out of an example painted by hand (wave function collapse). |

#### Arguments for every model

| Argument | Type | Meaning |
| --- | --- | --- |
| `name` | string | The node. |
| `model` | string | One of the six models. |
| `seed` | int | The seed. The same rooms, settings and seed build the same level. |
| `randomSeed` | bool | Takes a seed from the clock instead. |
| `roomCount` | int | How many rooms. |
| `attempts` | int | How many seeds to try until a level has all its rooms. |
| `generateOnStart` | bool | The game builds the level again when the scene starts. |
| `generate` | bool, default `false` | Builds it now under a child node `Generated`, replacing the one before. |
| `clear` | bool, default `false` | Removes what was generated. |
| `spawns` | list of objects | What is put in the level after it is built. See [Spawns](#spawns). |
| `spawnEvery` | int | With a tile model: one spawn point for every `spawnEvery` tiles of a room's floor. |
| `spawnBudget`, `spawnBudgetFar` | number | What a room has to spend on the spawn rules that have a cost. |
| `locks` | list of objects | The mission: keys and locked doors. See [Locks](#locks). |
| `stamp` | bool, default `false` | For making a map by hand. See [Stamp](#stamp). |

What `generate` builds is ordinary nodes (`Room 0 Start`, `Room 1`, ... and `Cap n`) that are saved with the scene. A Navigation in the scene is asked to bake again after a level is built in the game.

#### What the reply holds

The settings and `plan`:

| Field | Meaning |
| --- | --- |
| `seed` | The seed used. |
| `complete` | `false` when fewer rooms than asked fit. |
| `doorsClosed` | How many doors that lead nowhere were closed. |
| `rooms` | Each room: `index`, `prefab`, `node`, `cell` `[x, z]`, `cells` `[w, d]`, `turns` (quarter turns), `role` (`start`, `end` or `room`), `steps` (rooms from the start), `links` (the rooms its doors lead to), and `zone` when there are locks. |
| `locks`, `keyRooms` | With a mission: `locks` is `[{rooms [a, b], key}]`. |

After `generate` the reply has `generated` and, when it is `false`, `error`. Depending on the model it also has `tilemap` (the node drawn on), `spawnPoints` and `placed` for each spawn rule, `corridorDoors`, `doorKinds` and `instancedCount`.

Errors: `no_dungeon_builder_on_node`, `bad_<field>`, `prefab_not_found`. Nothing changes on an error.

#### Model `prefabs`

| Argument | Type | Meaning |
| --- | --- | --- |
| `rooms` | list of objects | Replaces the list: `[{"prefab": id, "width": cells, "depth": cells, "weight": how often}]`. |
| `cellSize` | number, metres | The side of a cell. |
| `startRoom`, `endRoom` | string | Prefab ids of the list, or `""`: the room to start in, and one placed last, as far from the start as the level allows and nowhere else. |
| `doorPrefix` | string, default `Door` | The start of the name of a door node. |
| `doorCap` | string | A prefab that closes a door that leads nowhere. `""` leaves such doors open. |
| `doorway` | string | A prefab put on every door two rooms share (an arch, a frame, a door that opens), as `Doorway n`. |
| `floors` | int, 1 to 16 | Floors one above another. |
| `floorHeight` | number | The height between two floors. |
| `stairs` | string | The prefab that links two floors. |
| `shareWalls` | bool | Keeps one wall where two rooms share an edge. |
| `wallPrefix` | string, default `Wall` | The start of the name of a wall node. |
| `instanced` | bool | Draws repeated meshes as copies. See [Instanced meshes](#instanced-meshes). |

- A room is a prefab a whole number of cells wide (x) and deep (z), with its origin in the middle of its floor.
- A door is a node inside the prefab whose name starts with `doorPrefix`, placed on the edge of the room where the opening is. The builder reads the cell and the side from its position.
- `doorCap` has its origin in the middle of the opening, on the floor, with +Z out of the room. `doorway` is placed the same way. A door the mission locked gets its lock's door instead of the doorway.
- A door node may name a kind in square brackets right after the prefix (`Door[wide] N`, `Door[secret]`). A door only joins a door of the same kind, and one with no brackets only another with none. For a door of a kind, `doorCap`, `doorway` and a lock's door are first looked for as `<prefab> <kind>` (`Arch wide`), and the plain prefab is used when there is no such one. The answer's `doorKinds` lists the kinds met.
- With `floors`, each floor is planned on its own with `roomCount` rooms and set `floorHeight` above the one before, its start room right over the end room of the floor below. The two are linked in the plan and the `stairs` prefab is put in the middle of the lower one as `Stairs n` (a staircase, a lift, a ladder: the two room prefabs must let it through). The level's start is the lowest floor's and its end the highest's.
- With `shareWalls`, a node inside a room whose name starts with `wallPrefix` is a wall on the edge of the cell it is nearest. Where two rooms have one on the same edge, only the first room's is kept.

#### Model `free`

`rooms`, `startRoom`, `endRoom`, `doorCap`, `doorway`, `locks` and `spawns` work as with `prefabs`, but a room goes wherever its door meets an open door, at whatever angle the two doors give, if its footprint then overlaps no other room's.

- A room's `width` and `depth` (cells of `cellSize`) are only that footprint, a box round the prefab's origin.
- A door is a node named with `doorPrefix` anywhere on the room's outline, with its +Z the way out of the room. One that is not turned outwards opens straight out of the nearest side of the footprint.
- A door at a corner turned 45 degrees gives levels that turn by 45.
- `floors` and `shareWalls` do not apply.

#### Model `pieces`

| Argument | Type | Meaning |
| --- | --- | --- |
| `rooms` | list of objects | The piece prefabs, a cell each. `width` and `depth` are not used. |
| `pieceGrid` | `[width, height]`, each 2 to 64 | The grid of cells that is filled. |
| `cellSize` | number | The side of a cell. |
| `edgePrefix` | string, default `Edge` | The start of the name of a node that names a side. |
| `borderEdge` | string | What the sides on the rim of the grid must be. `""` is blank: a closed level. |
| `emptyWeight` | number | How often a cell is left with no piece, next to the pieces' weights. 0: every cell has one. |
| `roomCount` | int | The least rooms wanted. `complete` is `false` with fewer. |
| `startRoom`, `endRoom` | string | Pieces to start and end on, where the level has them. |

- A side is named by a node inside the piece whose name starts with `edgePrefix`, placed toward that side: `Edge road`, `Edge wall brick`. A side with no such node is blank.
- Two pieces stand side by side only where the two sides that touch have the same name. A piece is turned by quarter turns as needed.
- A side can be walked through unless it is blank or its name starts with `wall` (those only make walls of a kind meet).
- The plan's rooms are the cells one can walk to, the largest connected group: one room a cell (`Room n`; other pieces are `Piece n`), linked through open sides. Each open side is also a door two rooms share, so `doorway`, `locks` and `spawns` work as with `prefabs` (a spawn point is a node inside a piece).
- `generate` answers `false` with an error when the pieces cannot fill the grid. A set needs pieces that close a way (a dead end), or the rim cannot be blank.
- `shareWalls`, `wallPrefix` and `instanced` apply.

#### Model `tiles`

Rooms and corridors are drawn onto the Tilemap of the node or of a child. A child `Tiles` is made if there is none; set its sheet with `set_tilemap`. The tilemap lies on its node's XY plane: use a Navigation with `plane` `xy` for paths over it.

| Argument | Type | Meaning |
| --- | --- | --- |
| `grid` | `[width, height]` in tiles | Each 8 to 256, and 4096 tiles in all at most. |
| `roomSize` | `[least, most]` | How many tiles a room is wide and deep. |
| `corridorWidth` | int, 1 to 4 | The width of a corridor in tiles. |
| `loops` | number, 0 to 1 | How likely a room gets a corridor more than it needs. |
| `floorTile`, `wallTile` | int | The sheet indices drawn. -1 leaves them empty. |
| `wallColliders` | bool, default `true` | Static box colliders over the walls, under a `Generated` child of the tilemap's node. |
| `wallThickness` | number, metres | How thick those colliders are across the map's plane. |
| `wallAuto` | bool | Picks each wall tile by its neighbours. |
| `doorTile` | int | The sheet index drawn across a corridor where it meets a room. -1 draws floor. |
| `corridorDoor` | string | A prefab put where a corridor meets a room, as a node `Door n` under `Generated`. |

- A room's `cell` is a tile, and its `node` is `""`.
- With `wallAuto` a wall is drawn with `wallTile` plus 0 to 15: the sum of 1 if the tile above it (+y) is a wall too, 2 for the one to its right, 4 for the one below and 8 for the one to its left. So the sheet has the sixteen wall tiles one after another from `wallTile`.
- `corridorDoor` has its origin in the middle of the corridor. It is made for a corridor that runs along y and is turned a quarter about z where one runs along x. The answer's `corridorDoors` is how many there are.

#### Model `caves`

A cave is grown onto the same Tilemap, with `grid`, `floorTile`, `wallTile`, `wallColliders`, `wallThickness` and `wallAuto` as in `tiles`. The grid is filled with rock at random and smoothed.

| Argument | Type | Meaning |
| --- | --- | --- |
| `caveFill` | number, 0.3 to 0.6, default 0.45 | How much starts as rock. More is narrow and winding; less is wide halls. |
| `caveSmooth` | int, 0 to 8, default 4 | How many times it is smoothed. |
| `corridorWidth` | int | How wide the tunnels that join the parts that came out apart are. |

- A cave has no rooms. The plan's rooms are its chambers, the widest open places (each a square of floor round its middle, `cells` `[w, d]`), at most `roomCount` of them. Every floor tile belongs to its nearest chamber, and chambers that touch are linked.
- `complete` is `false` when the cave has fewer chambers than `roomCount`: ask for fewer, or a larger grid.
- `roomSize` and `loops` are not used.

#### Model `learned`

The level is drawn onto a Tilemap as in `tiles` (`grid`, `wallColliders`, `wallThickness`; a child `Tiles` with the example's sheet is made if there is none), out of an example painted by hand.

| Argument | Type | Meaning |
| --- | --- | --- |
| `sample` | string, default `Sample` | The name of the child of the node that holds the example, another Tilemap. |
| `walkable` | list of int | The sheet indices one can walk on. `[]` is `floorTile`. The other tiles are walls. A tile flipped or turned in its cell counts as the tile it is. |

- Every three by three block of tiles of the example is a pattern, and every three by three of the level is one of them, so walls stay closed and corridors as wide as painted.
- A pattern is as likely as it is common in the example. The level's rim holds what the example's rim holds, so paint the example with a rim of empty tiles, or of wall.
- Paint the example with `set_tilemap`, three tiles a side at least and the larger the better, and turn its node off with `set_active` so the game does not draw it.
- The plan's rooms are chambers, as in `caves`.
- `generate` answers `false` with an error when nothing can be made from the example.

#### A tile level on the floor of a 3D world

`tiles3d` (bool), `floorPrefab` and `wallPrefab` (strings) apply to the models `tiles`, `caves` and `learned`.

- Nothing is drawn on the Tilemap, which only gives the place and the tile size. The `Tiles` child the builder makes is turned so the map's y is the world's z.
- Each floor tile gets `floorPrefab` and each wall tile `wallPrefab`, upright, as `Tile n` nodes.
- Wall colliders rise from the floor by `wallThickness`. Keys, locks, corridor doors and spawns stand upright.
- `grid` may then be up to 256 a side.
- Use `instanced` with it. A tile prefab that is only meshes then makes no node a tile, just one `Instances <mesh>` node with a copy for every tile. A prefab with anything else in it (a collider, a light) is still a node a tile, with its meshes drawn as copies.

#### Instanced meshes

`instanced` applies to the models `prefabs`, `pieces` and `free`, and to the tile models with `tiles3d`. After the level is built, every mesh that two or more of its nodes draw with the same materials is drawn once as copies by an `Instances <mesh>` node (mesh instances) and taken off those nodes, which stay with their colliders. Skinned meshes, blended materials, material instances and effects are left alone. The answer's `instancedCount` says how many meshes became copies.

#### Spawns

`spawns` replaces the list of what is put in the level after it is built: enemies, loot, props. It works with any model. Each rule takes spawn points and puts its prefab on each as a node `Spawn n` under `Generated`. The same seed puts the same things in the same places.

| Key | Default | Meaning |
| --- | --- | --- |
| `prefab` | | The prefab id. |
| `point` | `Spawn` | With prefabs: the start of the name of the spawn point nodes the rule takes. `""` takes any node another rule names. |
| `where` | `any` | The room's role: `any`, `start`, `end`, `between` (neither start nor end) or `notStart`. |
| `minSteps`, `maxSteps` | 0, -1 | How many rooms from the start. -1 is no limit. |
| `chance` | 1 | How likely a point gets the prefab. |
| `chanceFar` | -1 | 0 to 1: the chance in the farthest room, with the rooms between in proportion. More enemies the deeper, or less loot. -1 is off. |
| `weight` | 1 | For rules after the same point. A point holds one thing. |
| `max` | 0 | The most in the level. 0 is no limit. |
| `perRoom` | 0 | The most in a room. 0 is no limit. |
| `countMin`, `countMax` | | Make a group: that many of the prefab on a point the rule takes, one on the point and the rest in a ring `spread` metres round it. A group counts as one for `max` and `perRoom`. |
| `spread` | | The radius of that ring, in metres. |
| `apart` | | Metres to keep from the others of the same rule. |
| `cost` | | What each one takes of its room's budget. |
| `minZone`, `maxZone` | | The zones of the mission a room must be in. -1 is no limit. |

- With prefabs, a point is a node inside a room prefab whose name starts with the rule's `point` (`Spawn Enemy`, `Spawn Chest`). The prefab goes there, facing the node's +Z.
- With the tile models, every room gets points of its own, one for every `spawnEvery` tiles of its floor, on tiles picked at random (never the middle one), and `point` is not looked at.
- A boss is `where` `end` with `max` 1. A key is `notStart` with `max` 1.
- `spawnBudget` is what a room has to spend on the rules that have a `cost`. A rule takes no point of a room that cannot pay for one more. 0 is no budget.
- `spawnBudgetFar` is the budget in the farthest room, with the rooms between in proportion. -1 is the same everywhere. For example, `spawnBudget=4` and `spawnBudgetFar=12`, with a rat of cost 1 and an ogre of cost 4, fills the far rooms with more, or with worse.

The answer has `spawnPoints` and, for each rule, `placed`.

#### Locks

`locks` is the mission, for any model: `[{"key": prefab, "door": prefab or "", "point": "Spawn Key"}]`. One entry is a key, and the first is key 1. `[]` is none. There are 16 at most, and no more than the farthest room is rooms from the start.

- The rooms are cut into zones by their steps: zone 0 round the start, one more for each key, the end room in the last.
- Every link between rooms of two zones is locked by the farther zone's key, loops included. Key n is in a room of zone n - 1, away from the ways it opens. So the level can always be played in order, and the end is behind the last key.
- The key prefab is put in its room as a node `Key n`, on a spawn point whose name starts with `point` (any point of the room if there is none, the middle of the room if it has no points).
- With prefabs, every door between two zones gets the door prefab as a node `Lock n m`, placed like `doorCap`.
- With `tiles`, the lock's door prefab is put on every way into every room of the key's zone (`Lock n m`, in place of `corridorDoor` there), since a corridor may fork and a single way cannot be shut.
- Caves and learned levels have no doors to lock and get the keys and the zones only.
- What a key and a lock do is the game's: tell them by the number in the name.

#### Stamp

`stamp` is for the models that make nodes (`prefabs`, `pieces`, `free`). What `generate` builds is moved beside the builder, under a node `<builder's node> Map`, in place of whatever of that map stood where the new level is. The rest of the map stays. Move the builder and generate again to add to the map. The builder's own `Generated` child is then empty.

### `set_city_builder`

Sets a City builder on a node (`create_node(kind="cityBuilder")`): a city seen from above, built out of prefabs that are a whole building each.

| Argument | Type | Meaning |
| --- | --- | --- |
| `name` | string | The node. |
| `buildings` | list of objects | Replaces the list of buildings. See below. |
| `seed` | int | The seed. |
| `randomSeed` | bool | Takes a seed from the clock. |
| `cellSize` | number, metres | The side of a cell. |
| `grid` | `[width, depth]`, each 3 to 256 | The city in cells, centred on the builder's node and lying on its XZ plane. |
| `avenueEvery` | int | An avenue every that many cells, right across the city. 0 is none. |
| `avenueWidth` | int | The width of an avenue in cells. |
| `blockMin`, `blockMax` | int | Streets, a cell wide, cut what is between the avenues until no block is longer than `blockMax`. None comes out shorter than `blockMin`. |
| `ringRoad` | bool, default `true` | Puts a road round the rim. |
| `parkChance` | number | The share of the blocks that are parks. |
| `emptyChance` | number | The share of the lots left empty. |
| `road` | string | A road prefab used for any piece without its own. |
| `roadStraight`, `roadCorner`, `roadTee`, `roadCross`, `roadEnd` | string | The road pieces, each a cell: straight (along Z), corner (joins +Z and +X), tee (open to all but -Z), cross, end (open to +Z). |
| `stamp` | bool, default `true` | Where the nodes go. See below. |
| `districts` | list of objects | Replaces the list of districts. None by default. |
| `followTerrain` | bool, default `false` | Each building and road piece is set down at the height of the scene's terrain under its origin, upright. Where there is no terrain it stays on the builder's plane. |
| `generateOnStart` | bool | The game builds it when the scene starts. |
| `generate` | bool, default `false` | Plans and builds. |
| `clear` | bool, default `false` | Removes what `generate` would replace. |

How the city is laid out:

- Roads come first: the avenues, then the streets, then the ring road. Every road leads to another; there are no dead ends.
- Each block is then filled with the buildings that fit, each with its front (+Z of its prefab) turned to the nearest road.
- Roads are optional. With no road prefab they are the gaps between the buildings.

A `buildings` item is `{prefab, width, depth, weight, centerMin, centerMax, park, heightMin, heightMax, district}`:

- `width` and `depth` are the footprint in cells as the prefab stands. Its origin must be in the middle of that footprint, on the ground.
- `weight` is how often it is picked.
- `centerMin` and `centerMax` (0 the middle of the city, 1 its rim) say where it may stand. Towers with 0 to 0.3 and houses with 0.4 to 1 give a downtown and its outskirts.
- `park`: it fills park blocks and nothing else.
- `heightMin` and `heightMax`: each copy is scaled in Y by a number drawn between the two.
- `district`: the name of one of `districts`. The building then stands only in that district's blocks. Left out, it stands in any.

A `districts` item is `{name, x, z, radius}`. `x` and `z` are a spot in metres from the builder's node (the middle of the city). `radius` is how far the district reaches; 0 is as far as the city goes. Each block goes to the nearest district that reaches its middle. A block none reaches takes only the buildings with no district. `generate` fails when a building names a district that is not listed.

What `generate` builds is ordinary nodes (`Building n`, `Park n`, `Road n`), saved with the scene:

- With `stamp` on, they go under a node beside the builder, `<builder's node> Map`, after removing only what stood inside the builder's rectangle. Moving the builder and generating again adds to the map, generating again in place redoes just that part, and nodes changed by hand outside the rectangle are never touched.
- With `stamp` off, they go under a child of the builder called `Generated`, replaced whole each time.

The reply has the settings, `map` (the node the city is under), `plan` `{seed, blocks, parks, lots, roads}`, `placed` and `removed` (nodes set down and nodes taken away by the last generate), and with `generate`, `generated` and, when it failed, `error` (no buildings listed, a prefab not found).

Errors: `node_not_found`, `no_city_builder_on_node`, `bad_<param>`.

## Expressions and puppets

### `set_expression_rig`

Sets an Expression rig on a node: the dials of a character and the faces made of them. `create_node(kind="expressionRig", parent=<the character's root>)` puts one on that node. It runs in the editor too.

Every mesh on the node and under it that has blend shapes follows the parameter with the name of each shape. A parameter from 0 to 1 is made by itself for a shape that has none, so a model imported with blend shapes works with no setup. Call the tool with only `name` to see the parameters it found.

| Argument | Type | Meaning |
| --- | --- | --- |
| `name` | string | The node. |
| `values` | object | Sets parameters: `{"MTH_A": 1, "EYE_DEF_C": 0.5}`. A value is held to its parameter's ends. |
| `reset` | bool | `true` first puts every parameter back to its rest. |
| `parameters` | list of objects | Adds parameters or changes their ends: `[{"name": "headAngleX", "min": -30, "max": 30, "rest": 0}]`. |
| `removeParameters` | list of strings | Takes parameters away by name. |
| `expressions` | list of objects | Replaces the faces it knows: `[{"name": "happy", "entries": [{"parameter": "MTH_SMILE1", "value": 1, "mode": "set"}]}]`. `mode` is `set` (takes the parameter to the value), `add` or `multiply`. |
| `expression` | string | Puts one expression on alone, while the others go off. `""` for none. |
| `fade` | number, seconds, default 0.25 | How long the expression takes to come on. |
| `life` | object | What the character does by itself, all of it at once. A part left out is off, and `{}` turns it all off. |
| `look` | `[x, y]`, each -1 to 1 | Where it looks. |
| `lookAt` | `[x, y, z]` | A point of the world it keeps looking at. |
| `voice` | number, 0 to 1 | Holds the loudness of the lip sync at a number in place of the Sound's, to try a mouth in the editor, where sounds do not play. |
| `clearVoice` | bool, default `false` | Gives the loudness back to the Sound. |
| `deformers` | list of objects | The soft parts of the face that have no blend shape, all of them at once. `[]` takes them away. |

The value drawn is the parameter's value with the expressions that are on over it.

`deformers` moves parts of a face that have no blend shape: a cheek that puffs out, a lip that pouts.

```json
[{"parameter": "cheekPuffL", "mesh": "", "center": [0.04, 1.52, 0.07], "radius": 0.035, "push": 0.006, "shift": [0, 0, 0]}]
```

- Every vertex within `radius` of `center` moves as the parameter grows: all of the way at the centre, less toward the rim, which stays.
- `push` is how far it goes out along the surface and `shift` how far in a direction, both for the parameter at 1. Under 0 it moves the other way.
- `center`, `radius`, `push` and `shift` are in the mesh's own space and units, as its vertices are (`get_mesh_bounds` gives its box there). For a character with a skeleton that is where it stands at rest.
- `mesh` is the name of the node whose mesh it moves. `""` is every mesh under the rig that has vertices there.
- A parameter from 0 to 1 is made for a deformer that names one there is not. Give it `min` -1 in `parameters` for a cheek that also sinks.
- Several deformers on one parameter add up, and a mesh's own blend shapes are mixed with them.

`life` has these parts:

```json
{
  "blink": {"targets": [{"parameter": "eyeOpen", "closed": 0}], "interval": 3.5},
  "breath": {"parameter": "breath", "amount": 1, "period": 3.5},
  "gaze": {"targets": [{"parameter": "eyeBallX", "axis": "x", "amount": 1}], "speed": 8, "height": 1.2, "range": 1},
  "springs": [{"output": "hairSwing", "scale": 0.05, "frequency": 1.5, "damping": 0.25, "move": 0,
               "inputs": [{"parameter": "headAngleZ", "weight": 1}]}],
  "lipSync": {"parameter": "mouthOpen", "amount": 1, "gain": 4, "floor": 0.02, "attack": 0.04,
              "release": 0.12, "sound": ""}
}
```

- `blink` shuts each target to its `closed` value about every `interval` seconds, never evenly. A blend shape that closes the eye at 1 has `closed` 1; a parameter where 1 is open has `closed` 0.
- `breath` adds a slow wave from 0 to `amount`.
- `gaze` says what the look moves: each target gets `amount` added when the look is all the way along its `axis` (`x` to the character's right, `y` up). `lookAt` looks from `height` metres over the node, with `range` metres away being all the way to a side.
- A spring is something that hangs and swings (hair, a ribbon). It follows the sum of its `inputs` late and past it, `frequency` swings a second, and how far behind it is, times `scale`, is added to `output`. `move` adds the node's own sideways movement, per metre.
- `lipSync` opens the mouth with a voice: how loud the Sound on the rig's node or under it is where it is playing, or the Sound on the node at `sound`, a path from the rig's node. Under `floor` the mouth is shut, `gain` is how fast it opens with loudness, and all the way open adds `amount` to the parameter. It follows loudness, not vowels.

Other sources of parameters:

- A clip's parameter tracks (`"parameters": [{"name", "keys": [{"t", "v"}]}]` in a `.mhclip`) go to this rig from the Animator on the same node, over it or right under it, between the base and the expressions.
- A puppet's file may carry a life of its own, which its rig takes unless the scene has one.

Returns the state: each parameter with its value and the value drawn, the expressions, the one that is on, the life, the look, the voice, how many meshes follow, and each deformer with `vertices`, how many it moves (0 is one that reaches no mesh).

Errors:

| Error | Cause |
| --- | --- |
| `no_expression_rig_on_node` | The node has no rig. |
| `unknown_parameter`, `bad_values` | A bad `values`. |
| `bad_parameters` | A bad `parameters`. |
| `bad_expressions`, `bad_expression_mode` | A bad `expressions`. |
| `unknown_expression` | `expression` names none of the rig's. |
| `bad_life: <why>` | A bad `life`. |
| `bad_deformers: <why>` | A bad `deformers`. |
| `bad_look`, `bad_look_at` | A bad `look` or `lookAt`. |
| `bad_voice` | A bad `voice`. |

A refused call changes nothing.

### `import_puppet`

Makes a puppet of a drawing. It writes `Content/<name>.mhpuppet` and `Content/<name>_atlas.png` in the project, over any that are there.

| Argument | Type | Meaning |
| --- | --- | --- |
| `path` | string | The source, absolute or from the project's folder. See below. |
| `name` | string | The name of the files it writes: letters, digits, `_` and `-`. |
| `pixelsPerUnit` | number, default 1000 | How many pixels of the drawing are a metre. |
| `keepRig` | bool, default `true` | Importing over a puppet of that name keeps its rig. |

Sources:

- A Photoshop file (`.psd`, 8-bit RGB). Every visible layer with pixels becomes a piece, in the file's order.
- A folder with a picture for each part (PNG, TGA, BMP, JPG). The pictures are taken by file name, the first at the back, each laid at the top left of a canvas as big as the biggest and cut to what it shows, so a set of pictures of the same size keeps its parts in place.
- An Inochi2D model (`.inp` or `.inx`, with PNG or TGA textures), which comes in rigged.

From a `.psd` or a folder, each piece gets a mesh of cells over what it shows, and the pieces are packed in one atlas, with a small block of white for the shapes the puppet may be given (`setShape` of `puppet_edit`; `plain` in the file). The puppet has no parameters and no deformers yet: it is the drawing, cut in pieces, and it draws as the drawing does.

An Inochi2D model brings:

- its parts, in the order it draws them;
- its parameters, a two-axis one as `<name> X` and `<name> Y`;
- what each parameter does to each part, as that piece's `layers`;
- masks, as clips to an outline of the source's texture (`<source> Mask`, not drawn);
- Multiply parts, with `blend` `multiply`;
- its physics, blinking, breathing and look, as the puppet's `life`.

`keepRig` does not apply to an Inochi2D model. With no `pixelsPerUnit` it is 1.6 metres tall.

Importing over a puppet of the same name, with `keepRig`:

- It keeps the puppet's parameters, deformers, expressions, life, origin and `pixelsPerUnit` (unless given), and for each piece of the same name what it hangs from, what it is cut to, its order, opacity, keys and forms.
- A layer that did not move keeps its mesh as it was, a mesh made by hand included (`kept`).
- A layer that moved or changed size gets a new mesh, and its forms are carried over, each vertex doing what the old one at the same place of the layer did (`remeshed`).
- A piece that is a shape is of no layer and stays as it was (`kept`). When a layer it was cut to is gone, it is no longer cut to it.
- A drawing with a layer named as one of the puppet's shapes is refused, and nothing is written: rename the layer or the shape (`renamePiece`), or import with `keepRig` `false`.
- The answer lists `kept`, `remeshed`, `added` (layers with no piece before) and `dropped` (pieces with no layer now, also taken out of what others are cut to), and `rigKept`.
- `keepRig` `false` starts with no rig.

Returns the files, the size of the canvas and each piece with its name, its rectangle `[x, y, width, height]` in the canvas and its triangles.

Errors: `path_required`, `bad_name`, `bad_pixels_per_unit`, or the reason the file could not be read.

Parameters, meshes, key forms, deformers, clipping, expressions and the life are made with `puppet_edit`, or by hand in the editor's puppet editor (a Puppet's inspector, Edit puppet). The file is JSON; its format is in `Engine/include/MostlyHarmless/PuppetAsset.h`.

### `set_puppet`

Sets a Puppet on a node (`create_node(kind="puppet")`): a 2D character, a drawing cut in pieces that parameters bend. It is a flat sheet in the node's XY plane facing +Z, with its origin (the feet) at the node, drawn with no light as a sprite is. It runs in the editor too.

| Argument | Type | Meaning |
| --- | --- | --- |
| `name` | string | The node. |
| `file` | string | Its `.mhpuppet`, from the project's folder (`Content/Hero.mhpuppet`). |
| `reload` | bool | `true` reads the same file from disk again. |
| `pixelsPerUnit` | number | Overrides the file's pixels a metre. 0 uses the file's. |
| `color` | `[r, g, b]` | Tints it. |
| `opacity` | number | Its opacity. |
| `flipX` | bool | Mirrors it. |
| `sortingOrder` | int | Places it among the sprites of a 2D scene. |
| `lit` | bool | Draws it with the scene's light, visual style, fog and shadows, and it casts a shadow. For a character standing in a 3D scene. Its edges then turn hard (the pieces are cut out at half opacity) and a faint piece is not drawn. |
| `wrap` | `[x, y, z]`, metres | Wraps the drawing over an ellipsoid of those half sizes (half width, half height, half depth). `[0, 0, 0]` is flat. |

The puppet moves by the Expression rig on the same node, which takes the file's parameters and expressions: set them with `set_expression_rig` on this node.

A face of sprites on a 3D character:

1. Make the puppet under the head's bone (`create_node(kind="puppet")` with that bone as `parent`).
2. Move its node to the front of the face, facing out of it (+Z).
3. Set `lit` `true` and `wrap` to an ellipsoid about the size of the head.

The drawing is wrapped over the ellipsoid, touching the node's position, so eyes and mouth follow the roundness of the face and take its light. The file's origin is then the middle of the face, and `pixelsPerUnit` sizes the drawing to it. Made under a character that has an Expression rig, the puppet gets none of its own and follows that one.

Returns the state with `loaded`, the counts of pieces, deformers, parameters and triangles, and `rig`, the node of the Expression rig it follows (its own, or one over it).

Errors: `no_puppet_on_node`, `bad_file`, `bad_color`, `bad_number`, `bad_wrap`.

In the UI a puppet is a widget. See [UI](#ui).

### `puppet_edit`

Changes a puppet's file, or with no `ops` reads what it has.

| Argument | Type | Meaning |
| --- | --- | --- |
| `file` | string | The file, from the project's folder (`Content/Hero.mhpuppet`). A call that writes (`ops`, `create`) is refused with `bad_file` when the file is not inside the project: an absolute path elsewhere, or one that leaves it with `..`. |
| `ops` | list of objects | The changes, done in order. |
| `piece` | string | Names one piece to return whole: vertices, uvs, indices, keys, forms. |
| `open` | bool | `true` shows the file in the editor's puppet editor, where the same is done by hand, and where Play shows the puppet as it is in the game. |
| `create` | object | Makes `file`, a puppet with no picture, for shapes alone: `{"width", "height", "pixelsPerUnit"?, "origin"?}`. `file` has to end in `.mhpuppet` (`bad_file`). The canvas is `width` by `height` pixels, `pixelsPerUnit` (1000) of them a metre, and `origin` (`[x, y]`, the middle of the bottom edge) the point that is the node's position. |

The ops are done all or none. One that is refused leaves the file as it was and says which and why (`op 2: ...`). Then the file is written and every puppet of the scene that draws it reads it again. Positions are pixels of the drawing's canvas, x right and y down.

| Op | Keys | What it does |
| --- | --- | --- |
| `setParameter` | `name`, `min`?, `max`?, `rest`? | Adds a parameter (0 to 1, rest 0) or changes one. |
| `removeParameter` | `name` | Refused while a piece, a deformer or an expression uses it. |
| `remesh` | `piece`, `cell`? | Makes the piece's mesh again from its picture: square cells of `cell` pixels (0: about eight along its longer side), keeping those that show something. Its forms go back to rest. |
| `setVertices` | `piece`, `vertices` `[x, y, ...]` | Sets the vertices of the mesh at rest. The triangles between them are made, those over nothing are left out, and a vertex left in no triangle goes with them. The forms follow: each vertex keeps what the nearest vertex of the old mesh did. |
| `setKeys` | `piece`, `parameters` `[names]`, `points` `[[values], ...]` | Sets the parameters (none, one or two) the piece's forms are on, and the values of each where a form is given, ascending. The forms start as the piece was at those values. With two parameters the form at key i of the first and j of the second is i + n × j. |
| `setForm` | `piece`, `form`, `vertices`?, `opacity`?, `order`? | Sets one form: where each vertex is (as many as the piece has), how opaque the piece is, and its order (a higher one is drawn over a lower). Form 0 of a piece with no keys is the piece itself. |
| `addDeformer` | `name`, `type`, `parent`?, `pivot` `[x, y]` or `bounds` `[x, y, w, h]`, `columns`?, `rows`? | Adds a deformer. `type` is `rotation` or `warp`. A rotation turns and scales what hangs from it about its pivot. A warp bends what is inside its rectangle with a grid of (columns + 1) × (rows + 1) points. At rest neither changes anything, so hanging a piece does not move it. |
| `removeDeformer` | `name` | What hung from it hangs from what it hung from. |
| `setParent` | `piece` or `deformer`, `parent` | Sets what a piece or a deformer hangs from. `""` for nothing. |
| `setDeformer` | `deformer`, `pivot`? or `bounds`?, `columns`?, `rows`? | Sets a deformer at rest. New cells put a warp's forms back to rest. |
| `setDeformerKeys` | `deformer`, `parameters`, `points` | As `setKeys`, for a deformer. |
| `setDeformerForm` | `deformer`, `form`, `angle`?, `scale`?, `pivot`? or `points`? | Sets one form. For a rotation: its angle (degrees, positive clockwise on the canvas), its scale and where its hinge is put (what hangs goes with it). For a warp: its points, x and y of each, rows from the top. |
| `setClip` | `piece`, `clip` `[pieces]` | Sets the pieces it is cut to: only what is inside their meshes is drawn (a pupil in the white of its eye). `[]` is not cut. |
| `setExpressions` | `expressions` | Sets the puppet's expressions, all of them: `[{"name", "entries": [{"parameter", "value", "mode": "set"\|"add"\|"multiply"}]}]`. |
| `setLife` | `life` | Sets what it does by itself, as the `life` of `set_expression_rig`. `{}` takes it away. |
| `renamePiece` | `piece`, `to` | Gives a new, free name, everywhere the old one is used: clips, what hangs from a deformer, keys, expressions, the life. |
| `renameDeformer` | `deformer`, `to` | The same for a deformer. |
| `renameParameter` | `name`, `to` | The same for a parameter. |
| `removePiece` | `piece` | Takes a piece away, and out of what others are cut to. |
| `setShape` | `piece`, `points`? `[x, y, ...]`, `shape`?, `order`?, `opacity`?, `blend`?, `glow`?, `parent`?, `clip`? | Makes a piece that is a shape, over the others, or changes the one of that name. `points` are the points of its outline at rest; `shape` is how it is drawn (below). `order`, `opacity`, `parent` and `clip` are as a piece's. On a shape with keys, `order` and `opacity` are each form's own: the op is refused there, and `setForm` sets them a form at a time. `blend` is `normal`, `multiply` (it multiplies what is behind: a blush, a shadow) or `add` (it adds its colour to what is behind: light). `glow` is how many times a piece that adds does it, a number from 0 up, 1 if left out. |

A shape is a piece drawn from its outline and not from the picture: an eye, an iris, a glint, a mouth, a brow. Its outline goes through its points, a smooth curve but at the points that are sharp, where it turns a corner. Four points round a centre draw an ellipse.

| Key of `shape` | Default | Meaning |
| --- | --- | --- |
| `closed` | `true` | Closed, it is filled. Open, it is its line alone. |
| `fill` | `true` | Whether what a closed one encloses is drawn. |
| `color` | `[1, 1, 1]` | The fill: `[r, g, b]` or `[r, g, b, a]`, a colour as a material's. |
| `line` | 0 | The width in pixels of the outline drawn over the fill. 0 is none. |
| `lineColor` | `[0, 0, 0]` | The line's colour. |
| `taper` | 0 | Open: how much of the line's length thins to a point, from its first end and from its last. A number for both, or `[first, last]`, each 0 to 1. |
| `sharp` | `[]` | The points (by index) where the outline turns a corner. |
| `steps` | 8 | How many straight parts the curve between two points is drawn with, 1 to 32. |
| `feather` | 1 | How many pixels its edge fades over, where edges are soft. |

- A new shape needs `points`: three or more closed, two or more open. A key of `shape` left out stays as it is, and `null` takes it away.
- Its points are its vertices: `setKeys` and `setForm` give it forms, with as many vertices as it has points. With another number of `points` its forms go back to rest.
- A closed shape whose forms bring its points together encloses nothing and draws nothing: an eye shuts by its upper points coming down onto its lower ones.
- It hangs from a deformer and is cut to other pieces as any piece, and a piece cut to a closed shape is drawn only inside its outline.
- `remesh` and `setVertices` are refused for a shape.
- The fill and the line of a shape may be drawn with its points either way round.
- A lit puppet has hard edges and ignores a colour's alpha. A shape with `blend` `multiply` or `add` keeps its soft edge and its alpha there.
- A shape that adds with a `glow` above 1 is brighter than white in the scene, and a camera with bloom (**Add bloom** in its inspector) spreads it around the shape: a glint that shines. With a form whose `opacity` is 0 (`setForm`) a parameter turns the light on and off. `glow` is not read for the other blends.
- The UI and the puppet editor do not draw the pieces that multiply or add. The state lists a piece's `blend` and `glow` when the file has them.
- A puppet with no picture (`create`) is drawn with shapes alone. A puppet made of a drawing takes them when its atlas has a white point (`plain` in the state), which `import_puppet` makes; one imported before that, or from Inochi2D, has none and `setShape` is refused: import the drawing again, which keeps the rig.

To make a head turn:

1. `addDeformer` a warp around the face.
2. `setParent` the eyes, brows and mouth to it.
3. `setDeformerKeys` on a parameter with `points` `[[-1, 0, 1]]`.
4. `setDeformerForm` forms 0 and 2 with the middle column of points moved to the side.

To make a mouth open:

1. `setParameter` `mouthOpen`.
2. `setKeys` on the mouth piece with `points` `[[0, 1]]`.
3. Read the piece (`piece="mouth"`) for its vertices.
4. `setForm` form 1 with them moved.

To make an eye of shapes that blinks:

1. `setShape` `white` with eight points round the eye and `sharp` at its two corners.
2. `setShape` `iris` with four points and `clip` `["white"]`; `pupil` and `glint` the same way.
3. `setShape` `lid` with `shape` `{"closed": false, "line": 8, "taper": 0.3}` along the top of the eye.
4. `setParameter` `eyeOpen` with `rest` 1, `setKeys` on `white` and `lid` with `points` `[[0, 1]]`.
5. `setForm` form 0 of each with the upper points moved down onto the lower ones.

Returns the canvas, the parameters and each piece with its vertices, triangles, keys and forms counted, and `shape` for a piece that is one. The state also lists `plain` (the atlas's white point, when it has one), the deformers (`type`, `parent`, keys, forms), the expressions and the life.

Errors: `file_required`, `puppet_not_read`, `puppet_exists`, `bad_create`, `bad_file`, `bad_ops`, `piece_not_found`, `puppet_not_written`, and `op N: <why>` for a refused op.

## Prefabs

`list_prefabs` is in [Asset library](#asset-library).

### `instantiate_prefab`

Instantiates a world prefab or a UI prefab from the project library.

| Argument | Type | Meaning |
| --- | --- | --- |
| `prefabId` | string | The library id. |
| `parent` | string, default `""` | The parent node. |
| `position` | `[x, y, z]` | Where to place it. |
| `linked` | bool, default false | The instance stays linked to the prefab. World prefabs only: on a UI prefab the call answers `prefab_is_ui`. Not a bool: `bad_linked`. |

A UI prefab needs an open UI document.

Without `linked` the instance is a copy: it never changes again. A linked instance is kept in the scene file as the prefab's id, its name, its place, whether it is active, and what is changed in it afterwards; loading the scene builds it from the prefab as its file is then. The reply has `linked`.

### `set_prefab_link`

Links a scene node to a prefab, unlinks it, or gives it back to its prefab. A call does one of the three; with none it only reads the link.

| Argument | Type | Meaning |
| --- | --- | --- |
| `name` | string | The node, as a name or a path. |
| `prefabId` | string | Links the node to that world prefab. What the node holds that the prefab does not becomes its own changes. An instance that was never built (its prefab was not in the project, so the node is empty) is built from that prefab with the changes it held, and the node is a new one afterwards. |
| `unlink` | bool | Keeps the node as it is, as a copy that no longer follows the prefab. An instance that was never built stays empty, and the changes it held are dropped. |
| `revert` | bool | Drops what was changed in the instance and builds it again as the prefab is. It keeps its name, its place and whether it is active. The node is a new one afterwards. |

The reply has `name`, `path`, `prefab` (the id, `""` for none), `linked` and `overrides`, how many changes the instance holds. `get_node` and `list_nodes` with details show `prefab` on a linked node.

| Error | Cause |
| --- | --- |
| `node_not_found`, `ambiguous_name` | The node. |
| `one_action` | More than one of `prefabId`, `unlink` and `revert`. |
| `bad_flag` | `unlink` or `revert` is not a bool. |
| `prefab_not_found` | `prefabId` is not a prefab of the library, or `revert` on a node whose prefab is gone. |
| `prefab_is_ui` | `prefabId` is a UI prefab. |
| `prefab_edit_active` | `prefabId` is the prefab open for editing. |
| `prefab_build_failed` | `prefabId` on an instance that was never built, and it cannot be built from that prefab either. The node keeps the link it had. |
| `not_linked` | `revert` on a node with no link. |

### `save_as_prefab`

Saves a scene node as a world prefab. With a UI widget selected it saves that widget as a UI prefab, as `save_ui_prefab` does.

| Argument | Type | Meaning |
| --- | --- | --- |
| `name` | string, default `""` | The node, as a name or a path. Empty uses the selected node. |
| `prefabId` | string, default `""` | Left out: a new library prefab is written, and an id that already exists gets a `_2` suffix. The id of an existing library prefab: that file is replaced and the id is kept. |

When a file is replaced, the editor drops its parsed copy of that file, and the linked instances of that prefab in the open scene are built again from the new file, each keeping what it had changed. A node linked to the prefab it is saved over holds no change afterwards. The prefab's file holds the node whole, without a link of its own; a linked instance of another prefab under it stays a link.

| Error | Cause |
| --- | --- |
| `prefab_not_found` | `prefabId` is unknown. |
| `prefab_is_ui` | The library prefab is a UI document and the selection is a world node. |
| `prefab_is_world` | The library prefab is a world prefab and the selection is a UI widget. |
| `prefab_path` | The library file is outside the project. |

### `save_ui_prefab`

Saves a UI widget and what is under it as a UI prefab (a document of kind `ui`).

| Argument | Type | Meaning |
| --- | --- | --- |
| `id` | string, default `""` | The widget. Empty uses the selected widget. |

It needs the path of the scene or of the UI document.

### `edit_prefab`

Opens a library prefab alone to edit it, as Edit Prefab in the asset panel does.

| Argument | Type | Meaning |
| --- | --- | --- |
| `id` | string | The library prefab. |
| `saveScene` | bool | What to do with unsaved changes in the open scene: `true` saves it first, `false` loses them. |

While the prefab is open:

- The open scene is unloaded. `close_prefab_edit` reads it again from its file.
- A world prefab comes as one node under the root (the answer's `root`), and every node tool works on it: `list_nodes`, `set_transform`, `create_node` with `parent`, `set_collider` and the rest.
- A UI prefab opens as the UI document (`ui` is `true`): use the `ui_*` tools.
- `load_scene`, `new_scene`, the scene settings and the level script tools answer `prefab_edit_active`, and `save_scene` saves the prefab.

Then call `save_prefab_edit`, then `close_prefab_edit`. Instances already in saved scenes are copies and do not change.

| Error | Cause |
| --- | --- |
| `prefab_not_found` | Unknown id. |
| `prefab_edit_active` | A prefab is already open. |
| `scene_dirty` | The scene has unsaved changes and `saveScene` was not given. |
| `scene_save_failed` | The scene could not be saved. |
| `no_scene_path` | The scene has never been saved. Open a saved scene first. |
| `prefab_edit_failed` | The file does not read, or an asset it names is missing. The mesh of a Mesh instances or a Virtual geometry object is not one of those: without it the prefab opens and that object draws nothing. |

### `save_prefab_edit`

Writes the prefab being edited to its file. It takes no arguments.

Errors: `not_editing_prefab`; `prefab_needs_one_root` (a world prefab is one node with what hangs from it: delete or reparent the others); `prefab_save_failed`.

### `close_prefab_edit`

Leaves the prefab edit and loads the scene that was open again.

| Argument | Type | Meaning |
| --- | --- | --- |
| `discard` | bool, default `false` | Loses unsaved changes in the prefab. |

Returns the scene's path and `sceneReloaded`, which is `false` when that scene had never been saved: an empty scene is left.

Errors: `not_editing_prefab`; `prefab_dirty` when the prefab has unsaved changes and `discard` is not set (call `save_prefab_edit` first).

## UI

The widget and atlas tools work on the open UI document. Without one they return `ui_document_required`. Open one with `ui_new` or `ui_open`, or in the editor with File → New UI or Open UI. A scene has a UI document of its own, set with `uiFile` of `set_scene_settings` and saved with the scene.

Other errors these tools share: `widget_not_found`, `atlas_required`, `atlas_not_found`.

See `docs/ui.md` for the format of a UI document, and `guide(topic="ui")` for how to build one.

### `ui_new`

Creates a new unsaved UI document in the editor, in place of any open one. It takes no arguments.

Errors: `ui_document_dirty` when the open UI document has unsaved changes; `prefab_edit_active`.

### `ui_open`

Opens a UI JSON document, with no file dialog.

| Argument | Type | Meaning |
| --- | --- | --- |
| `path` | string | Absolute, or relative to `Content`. |

Errors: `path_required`; `ui_document_dirty` when the open UI document has unsaved changes; `prefab_edit_active`.

### `ui_save`

Saves the open UI document.

| Argument | Type | Meaning |
| --- | --- | --- |
| `path` | string, default `""` | Optional when the document already has a path. Required otherwise. |

### `ui_set_doc`

Sets the settings of the open UI document.

| Argument | Type | Meaning |
| --- | --- | --- |
| `name` | string | The name of the document. |
| `referenceHeight` | int | The height of the canvas in its own units. The canvas scale is the screen height over it. |
| `modal` | bool | The document is modal. |
| `clipping` | bool | The document clips. |
| `dragThreshold` | number | How far the pointer moves before a drag starts. |
| `tooltipDelay` | number | The wait before a tooltip shows. |
| `tooltipAtlas`, `tooltipSprite` | string | The box behind the hover tip: a sprite of one of the document's atlases, sliced and tinted dark. With both empty the tip is text alone. |

### `ui_list_widgets`

Lists the widgets of the open UI document. It takes no arguments.

### `ui_get`

Returns one UI widget.

| Argument | Type | Meaning |
| --- | --- | --- |
| `id` | string, default `""` | The widget. Empty uses the selected widget. |

The result includes `textKey`, `placeholderKey` and `tooltipKey` with `tooltip` and `placeholder`, and the video fields of a video widget.

### `ui_select`

Selects a UI widget in the open document.

| Argument | Type | Meaning |
| --- | --- | --- |
| `id` | string, default `""` | The widget. An empty id clears the UI selection. |

### `ui_delete`

Deletes a widget of the open UI document.

| Argument | Type | Meaning |
| --- | --- | --- |
| `id` | string, default `""` | The widget. Empty uses the selected widget. |

### `ui_create`

Creates a UI widget in the open document.

| Argument | Type | Meaning |
| --- | --- | --- |
| `kind` | string | `sprite`, `button`, `toggle`, `slider`, `label`, `scrollview`, `input`, `puppet`, `video` or `group`. |
| `parentId` | string, default `""` | The parent widget. |
| `id` | string, default `""` | The id of the new widget. |
| `x`, `y`, `w`, `h` | number | Position and size. |
| `text` | string | The text of the widget. |
| `textKey` | string | Labels only: a key into the language files. |
| `video`, `loop`, `autoplay`, `volume`, `muted`, `fit` | | Video widgets only. See [Video widgets](#video-widgets). |
| `anchor`, `anchorMargin`, `layout`, `layoutSpacing`, `layoutPadding`, `layoutAlign`, `layoutColumns`, `layoutFit` | | As in `ui_set`. |

A `group` draws nothing and is never picked: it holds other widgets, lays them out and moves them together.

A `textKey` label shows that key's text in the current language, and `text` when no language has the key.

A `puppet` widget is a 2D character from a `.mhpuppet` file. It has two properties, `puppet` (the file) and `expression`. The editor's `ui_create` and `ui_set` commands accept both, but the tools in `server.py` do not declare them as arguments.

Errors: `text_key_label_only` (`textKey` on another kind), `bad_locale_key` (a malformed key), `video_fields_video_only`, `bad_video`, `bad_loop`, `bad_autoplay`, `bad_volume`, `bad_muted`, `bad_fit`.

### `ui_set`

Sets the properties of a UI widget. Every argument besides `id` is optional.

Common properties:

| Argument | Type | Meaning |
| --- | --- | --- |
| `id` | string | The widget. |
| `x`, `y`, `w`, `h` | number | Position and size. |
| `parentId` | string | Moves the widget under another parent. |
| `visible`, `enabled` | bool | Shown, and reacting to input. |
| `alpha` | number | The opacity. |
| `depth` | int | The draw order. |
| `raycastTarget` | bool | The widget takes pointer events. |
| `anchor` | string | Snaps the widget to its parent, or to the canvas when it has none: `none`, `center`, `left`, `right`, `top`, `bottom`, `tl`, `tr`, `bl`, `br`, `fill`, `stretchTop`, `stretchBottom`, `stretchLeft`, `stretchRight`. Another value is `bad_anchor`. |
| `anchorOffsetX`, `anchorOffsetY` | number | The offset from the anchor. |
| `anchorOffset` | `[x, y]` | Both offsets at once. |
| `anchorMargin` | `[left, bottom, right, top]` | What `fill` and the stretch anchors leave free at each side. Not four numbers: `bad_anchor_margin`. |
| `layout` | string | How the widget arranges its children: `none`, `row`, `column` or `grid`. Another value is `bad_layout`. |
| `layoutSpacing` | number | The gap between children (`bad_layout_spacing`). |
| `layoutPadding` | `[left, bottom, right, top]` | The room between the widget's edges and its children (`bad_layout_padding`). |
| `layoutAlign` | string | `start`, `center`, `end` or `stretch`: where a child goes across a row or a column, or in its cell of a grid (`bad_layout_align`). |
| `layoutColumns` | int, 1 to 64 | Grid: the cells in a row (`bad_layout_columns`). |
| `layoutFit` | bool | The widget takes the size its children need (`bad_layout_fit`). |
| `color` | list of numbers | The colour. |
| `tooltip` | string | The hover tip. |
| `tooltipKey` | string | A language key for the hover tip, on any widget. |
| `tweens` | list of objects | The widget's tweens, in the editor's `TweenDesc` JSON shape. |
| `uiFx` | list of objects | Replaces the colour effects, up to three. |
| `uiFxColor` | `[r, g, b]` | The tint the effects share. Left out, the current tint stays. |

Sprites:

| Argument | Type | Meaning |
| --- | --- | --- |
| `atlas`, `sprite` | string | The atlas and the sprite region drawn. |
| `spriteType` | string | How the sprite is drawn. |
| `fillAmount` | number | How much of a filled sprite shows. |
| `fillDirection` | string | The direction of the fill. |
| `fillInvert` | bool | Inverts the fill. |

Text, labels and inputs:

| Argument | Type | Meaning |
| --- | --- | --- |
| `text` | string | The text. |
| `textKey` | string | Labels: a language key for the text. |
| `font`, `fontSize`, `align` | string, number, string | The font, its size and the alignment. |
| `effect`, `effectColor`, `effectDistance` | string, colour, number | The label's text effect. |
| `maxWidth` | number | The widest a label grows. |
| `placeholder` | string | Inputs: the text shown while empty. |
| `placeholderKey` | string | Inputs: a language key for the placeholder. |
| `characterLimit` | int | Inputs: the most characters. 0 is no limit. |
| `onSubmit` | string | Inputs: the action id run on submit. |

Buttons, toggles and sliders:

| Argument | Type | Meaning |
| --- | --- | --- |
| `normalColor`, `hoverColor`, `pressedColor`, `disabledColor` | colour | A button's state colours. |
| `hoverSprite`, `pressedSprite`, `disabledSprite` | string | A button's state sprites. |
| `onClick` | string | The action id a button runs. |
| `value` | bool | A toggle's value. |
| `onColor`, `offColor`, `onSprite`, `offSprite` | colour, string | A toggle's two states. |
| `group` | string | A toggle's group. |
| `onChanged` | string | The action id run when the value changes. |
| `sliderValue` | number | A slider's value. |
| `trackColor`, `fillColor` | colour | A slider's colours. |

Scroll views:

| Argument | Type | Meaning |
| --- | --- | --- |
| `movement` or `scrollMovement` | string | The direction the view scrolls. |
| `content` or `scrollContent` | list of strings | The widgets that scroll. |
| `restrictWithin` | bool | Keeps the content within the view. |

Video widgets: `video`, `loop`, `autoplay`, `volume`, `muted` and `fit`, as in [Video widgets](#video-widgets).

Colour effects:

- Each `uiFx` item is `{name, amount, speed}`. An empty list clears the effects.
- The names are `none`, `fade`, `hue`, `hit`, `negative`, `greyscale`, `posterize`, `flicker`, `contrast`, `alphaCutoff`, `alphaRound` and `changeColor`.
- A name outside that set, `outline` and `glow` included, is `bad_ui_fx` and the widget does not change. A bad tint is `bad_ui_fx_color`.

Language keys:

- `textKey` (label), `placeholderKey` (input) and `tooltipKey` (any widget) are keys into the project's language files. The widget shows that key's text in the current language and follows a language switch. `text`, `placeholder` and `tooltip` show when no language has the key.
- `""` clears a key.
- All three are checked before anything changes.

Errors: `bad_ui_fx`, `bad_ui_fx_color`, `bad_locale_key`, `text_key_label_only`, `placeholder_key_input_only`, `video_fields_video_only`. A bad video value changes nothing.

### Video widgets

A widget of kind `video` plays a `.mpg`. `ui_create` and `ui_set` take these fields, and `ui_get` returns them. They are checked before anything changes.

| Field | Type | Meaning |
| --- | --- | --- |
| `video` | string | The file, as a path from the project folder. A document is not saved with a video widget that has none. |
| `loop` | bool, default off | The video loops. |
| `autoplay` | bool, default on | The video starts by itself. |
| `volume` | number, 0 to 1 | The volume. |
| `muted` | bool | No sound. |
| `fit` | string | `stretch`, `contain` (the default: whole, in the middle) or `cover` (fills the widget, cutting what sticks out). |

On a widget of another kind these fields are `video_fields_video_only`. The editor's preview plays the video without sound.

### `ui_create_atlas`

Creates a blank UI atlas sheet in the open UI document, as Create → UI → Atlas does.

| Argument | Type | Meaning |
| --- | --- | --- |
| `width` | int, default 2048 | The width of the sheet. |
| `height` | int, default 2048 | The height of the sheet. |

### `ui_list_atlases`

Lists the atlases and the sprite regions of the open UI document. It takes no arguments.

### `ui_atlas_set`

Sets the image path of an atlas, renames it, or both.

| Argument | Type | Meaning |
| --- | --- | --- |
| `atlas` | string | The atlas id. |
| `image` | string | The image path. |
| `newId` | string | The new id. |

### `ui_atlas_set_sprite`

Adds or edits a sprite region of an atlas. The sprite is created if it is missing.

| Argument | Type | Meaning |
| --- | --- | --- |
| `atlas` | string | The atlas id. |
| `sprite` | string | The sprite name. |
| `x`, `y`, `w`, `h` | int | The rectangle. |
| `rect` | list of int | The rectangle in one value. |
| `border` | list of int | The borders in one value. |
| `borderL`, `borderR`, `borderT`, `borderB` | int | Each border. |
| `newName` | string | Renames the sprite. |

There is no tool for the editor's dialog that packs an atlas from files. Set the image path with `ui_atlas_set` and the rectangles with this tool.

### `ui_atlas_delete_sprite`

Deletes a sprite region from an atlas. Widgets that used it keep a reference to a sprite that is gone, as when it is deleted in the editor's panel.

| Argument | Type | Meaning |
| --- | --- | --- |
| `atlas` | string | The atlas id. |
| `sprite` | string | The sprite name. |

## Behaviours

See `docs/game-behaviours.md` for how behaviours are written, and `guide(topic="behaviours")`. No tool scaffolds a C++ behaviour class.

### `list_behaviour_types`

Lists the registered behaviour types: their `typeId`, display name and fields. It takes no arguments.

### `reload_behaviours`

Compiles the open project's `Behaviours/` solution and loads that DLL into the editor, as Behaviours → Reload does. It takes no arguments.

- It configures and builds the project's solution. It does not reconfigure the engine.
- The call blocks until cmake exits, and the editor window does not draw during the build. The editor waits 300 s and the sidecar 310 s.
- The result lists the registered type ids.
- The new DLL is not copied onto the packaged game, and the call does not reload a game that is already running. Remote debugger → Reload behaviours loads the compiled DLL into the game.

Errors: `already_compiling` when a compile is in progress.

### `list_node_behaviours`

Lists the behaviours on a node: the live ones and the stubs of unknown types.

| Argument | Type | Meaning |
| --- | --- | --- |
| `name` | string | Path or unique bare name. |

### `attach_behaviour`

Attaches a behaviour type to a node. A type that is already on the node is rejected.

| Argument | Type | Meaning |
| --- | --- | --- |
| `name` | string | The node. |
| `typeId` | string | The behaviour type. |
| `fields` | object | Field values to set. |

### `remove_behaviour`

Removes a behaviour, or the stub of an unknown type, from a node.

| Argument | Type | Meaning |
| --- | --- | --- |
| `name` | string | The node. |
| `typeId` | string | The behaviour type. |

### `set_behaviour_field`

Sets one field of a behaviour that is already on a node.

| Argument | Type | Meaning |
| --- | --- | --- |
| `name` | string | The node. |
| `typeId` | string | The behaviour type. |
| `field` | string | The field. |
| `value` | any | The value. The kinds are bool, int, float, string, vec3 and enum. |

A level script is not on a node; use `set_level_script_field` for it.

### Level script

The level script is the session behaviour stored on the scene. It has no node. The three tools below work on the open scene, and they refuse while a prefab is open for editing. Save the scene so the scene file keeps `levelScript` and `levelScriptFields`.

#### `get_level_script`

Returns `typeId`, `fields` and `loaded`. It takes no arguments.

`fields` are the values the game applies, with the defaults for keys the file left out. `loaded` is `false` when that type is not in the current GameBehaviours DLL.

#### `set_level_script`

Sets or clears the level script of the scene.

| Argument | Type | Meaning |
| --- | --- | --- |
| `typeId` | string | A registered behaviour id, or `""` to clear the script. |
| `fields` | object | Field values. |

- A different type stores that behaviour's default fields, then applies `fields` when it is passed.
- The same type without `fields` leaves the stored values.
- The same type with `fields` updates those keys and keeps the rest.

Errors: `type_not_found` for an unknown id; the current script stays.

#### `set_level_script_field`

Sets one field of the current level script and leaves the others.

| Argument | Type | Meaning |
| --- | --- | --- |
| `field` | string | The field. |
| `value` | any | The value, of the same kinds as in `set_behaviour_field`. |

Errors: `level_script_required` (the scene has no level script), `behaviour_not_loaded` (the type is not loaded), `field_not_found`.

### Session scripts

`sessionScripts` in `project.json` is the list of behaviours the game starts with no node. The game creates each id once, in order. A missing type, or one that is not a session behaviour, is logged and skipped. `PauseMenu` and `DevCommands` run only when the list names them. The level script is separate and is not in this list. The Behaviours panel marks a session behaviour with "Run with the game".

#### `get_session_scripts`

Reads `sessionScripts` from `project.json`. It takes no arguments.

`present` is `false` when the key is absent, and then `Game.exe` starts no session script.

#### `set_session_scripts`

Replaces the list and saves `project.json` at once.

| Argument | Type | Meaning |
| --- | --- | --- |
| `scripts` | list of strings | Behaviour type ids, in start order. An empty list clears it. |

An id that is not loaded is kept, so a script can be listed before its DLL is loaded.

Errors: `not_session` when a loaded type is not session-only; `script_duplicate` for a duplicate. The file stays as it was.

## Input

The tools work on the same model as the Input tab of Project Settings and save `input.json` the way that tab does, with its verify-and-restore step. The packaged game keeps reading the `input.json` copied into `Build/Windows/` until the next game build.

### `list_input_actions`

Lists the actions of the project's input map. It takes no arguments.

### `set_input_action`

Creates or edits one input action and saves `input.json`. An existing name is edited, and only the fields passed change. A missing name is created.

| Argument | Type | Meaning |
| --- | --- | --- |
| `name` | string | The action. |
| `type` | string | `button` or `axis`. |
| `context` | string | `gameplay` or `menu`. |
| `bindings` | list | A button's bindings. |
| `positive`, `negative` | list of strings | An axis's keys. An axis uses these instead of `bindings`. |
| `yieldToText` | bool | A menu action marked with it goes quiet on a frame that began with a focused text field. |
| `newName` | string | Renames an action that already exists. |
| `gamepad` | list of strings | An axis's analog gamepad axes. Up to 8. |
| `gamepadPositive`, `gamepadNegative` | list of strings | Gamepad buttons that push an axis to +1 and to -1. Up to 8 each. |

Keyboard and mouse:

- Button bindings are key strings or objects: `["Space"]`, or `[{"key": "Space"}, {"mouse": "left"}]`.
- Mouse names are `left`, `right` and `middle`.
- Key names are SDL scancode names (`Escape`, `Space`, `F11`, `A`).
- A new button with no bindings gets `Space`, as Add in the Input tab does.

Gamepads (any connected pad drives every action; the names are SDL GameController names):

- A button binding may be `{"gamepad": name}`: `a`, `b`, `x`, `y`, `back`, `guide`, `start`, `leftstick`, `rightstick`, `leftshoulder`, `rightshoulder`, `dpup`, `dpdown`, `dpleft`, `dpright`, `lefttrigger` and `righttrigger` (held past half), or a stick pushed one way: `leftx+`, `leftx-`, `lefty+`, `lefty-`, `rightx+`, `rightx-`, `righty+`, `righty-`.
- An axis takes `gamepad`, its analog axes: `leftx`, `lefty`, `rightx`, `righty`, `lefttrigger`, `righttrigger`, each with a `-` in front to flip it. Sticks read up and right as positive, past a dead zone of 0.2.
- `gamepadPositive` and `gamepadNegative` take names as a button's.
- The axis is whichever binding is farthest from rest.

Limits: 100 actions. Add in the Input tab stops there, and a file with more than 100 actions keeps the first 100. Saving an empty map is refused.

| Error | Cause |
| --- | --- |
| `too_many_actions` | A 101st action. Nothing is written. |
| `gamepad_invalid` | An unknown gamepad name. |
| `axis_gamepad` | Gamepad lists on a button action. |
| `input_load_failed` | The file could not be loaded. It is not replaced. |

### `remove_input_action`

Removes one input action and saves `input.json`.

| Argument | Type | Meaning |
| --- | --- | --- |
| `name` | string | The action. |

Errors: `last_action` (the last action cannot be removed), `input_load_failed`.

## Localization

Each language is a file `locale/<code>.json` in the project: `{"name": "Español", "strings": {"menu.play": "Jugar"}}`. The tools work on the same model as the Localization tab of Project Settings. With no unsaved edits in the tab, the model is read from disk again first.

### `get_localization`

Reads the project's languages.

| Argument | Type | Meaning |
| --- | --- | --- |
| `language` | string, default `""` | Adds that language's `strings` and the keys it is `missing`. |
| `key` | string, default `""` | Adds `values`, `{code: text or null}`. |

| Field | Meaning |
| --- | --- |
| `folder` | The folder of the language files. |
| `defaultLanguage` | Where a key a language lacks falls back to. |
| `previewLanguage` | What keyed labels show in the editor's UI view. |
| `unsaved` | The tab has edits not written yet. |
| `languages` | Each language: `code`, `name`, `file`, `strings`, `missing`. |
| `keys` | Every key any language has. |

Errors: `unknown_language`, `bad_language_code` (a malformed code), `bad_key` (a malformed key).

### `set_localization`

Creates or edits a language and saves the language files at once. Everything is checked before anything changes.

| Argument | Type | Meaning |
| --- | --- | --- |
| `language` | string, default `""` | A code: 2 or 3 lowercase letters, then optional `-` parts (`es`, `en`, `pt-BR`). A code with no file creates `locale/<code>.json` (`created` is `true`). The first language becomes the default. |
| `strings` | object | Merges `{key: text}`. A key is 1 to 128 letters, digits, `.`, `_` or `-`. Text `""` or `null` removes the key from that language. |
| `name` | string | What a language menu shows. |
| `remove` | list of strings | Keys to drop: from `language`, or from every language when `language` is left out. |
| `defaultLanguage` | string or null | Sets `localization.defaultLanguage` in `project.json`. `null` clears it. |
| `previewLanguage` | string | Switches the editor's UI view to a saved language. |

Text may hold `{name}` placeholders, which behaviours fill with `mh::tr(key, {{"name", value}})`. `{{` and `}}` are literal braces.

Returns what `get_localization(language)` returns.

Errors: `language_required`, `bad_language_code`, `unknown_language`, `bad_key`, `bad_text`, `bad_strings`, `bad_remove`, `bad_name`, `locale_file_unreadable` (the file exists but does not parse; fix it by hand), `localization_save_failed: ...`.

### `remove_language`

Deletes `locale/<language>.json`. When it was the default, the first remaining code becomes the default.

| Argument | Type | Meaning |
| --- | --- | --- |
| `language` | string | The code. |

### Language keys on widgets

`ui_create` takes `textKey`. `ui_set` takes `textKey` (label), `placeholderKey` (input) and `tooltipKey` (any widget). `ui_get` returns the three with `tooltip` and `placeholder`. See [UI](#ui).

## Video

See `docs/video.md`.

### `import_video`

Brings a video into the project's `videos/` folder, as File > Import Video does, with no file dialog.

| Argument | Type | Meaning |
| --- | --- | --- |
| `path` | string | Absolute, or relative to the project folder. |
| `frameRate` | int, default 30 | 24, 25, 30, 50 or 60. Used when converting. |
| `maxWidth` | int, default 1280 | Scales wider videos down, keeping their shape. Used when converting. |
| `quality` | int, 2 to 31, default 4 | ffmpeg's `-q:v`: 2 is the best and biggest, 31 the smallest. Used when converting. |

- A `.mpg` is checked (it has to open as MPEG-1) and copied as it is.
- `.mp4`, `.mov`, `.webm`, `.avi`, `.mkv`, `.m4v` and `.wmv` are converted to `.mpg` with ffmpeg, which has to be installed: on the PATH, or named by the `MH_FFMPEG` environment variable. The original is archived in `Source/videos`. The call waits for ffmpeg.

The reply has `id`, `file` (`videos/<name>.mpg`, for `set_video_player` or a UI video widget), `source`, `converted`, `width`, `height`, `frameRate`, `duration` and `hasAudio`.

Errors: `file_not_found`, `not_video`, `ffmpeg_not_found`, `not_mpeg1` (a `.mpg` that is not MPEG-1), `ffmpeg failed: ...`, `bad_quality`, `bad_maxWidth`.

### `set_video_player`

Sets the Video player of a node. `create_node(kind="videoPlayer", parent=<node>)` puts one on the parent itself, the node with the screen's mesh.

| Argument | Type | Meaning |
| --- | --- | --- |
| `name` | string | The node. |
| `clip` | string | A `.mpg` (MPEG-1 video, MP2 sound) relative to the project folder, such as `videos/intro.mpg`. |
| `loop` | bool, default on | The video loops. |
| `playOnLoad` | bool, default on | It plays once the game runs. |
| `volume` | number, 0 to 1 | The volume. |
| `muted` | bool | No sound. |
| `bus` | string | `sfx` (the default) or `music`. Its sound is 2D. |
| `materialSlot` | int, default -1 | Which material of the mesh takes the picture. -1 is every one. |

- The picture goes in the albedo of the materials of the mesh on the same node. A material shared with other meshes shows it there too, so give the screen a material of its own (`create_material`, `assign_mesh_material`).
- The video holds while the game is paused.
- Everything is checked before anything changes.

The reply says whether the clip can be read (`readable`) and, when it can, its `width`, `height`, `frameRate`, `duration` and `hasAudio`.

Errors: `no_video_player_on_node`, `bad_clip`, `bad_loop`, `bad_playOnLoad`, `bad_muted`, `bad_volume`, `bad_bus`, `bad_material_slot`. Nothing changes on an error.

A video in the UI is a widget of kind `video`. See [Video widgets](#video-widgets).

### `set_camera_screen`

Sets the Camera screen of a node: the mesh of the node shows what another camera of the scene sees. `create_node(kind="cameraScreen", parent=<node>)` puts one on the parent itself, the node with the screen's mesh. See `docs/camera-screen.md`.

| Argument | Type | Meaning |
| --- | --- | --- |
| `name` | string | The node. |
| `camera` | string | The name of the node that carries the camera. It need not be the one the game is seen through. `""`: no picture. |
| `width`, `height` | int, 16 to 4096, default 512 and 288 | The picture's size in pixels. The camera takes that shape while it draws for the screen. |
| `every` | int, 1 to 600, default 1 | A new picture every that many frames. |
| `whenVisible` | bool, default on | No picture while the mesh is out of the game's view. |
| `materialSlot` | int, default -1 | Which material of the mesh takes the picture. -1 is every one. |

- The picture goes in the albedo of the materials of the mesh on the same node. A material shared with other meshes shows it there too, so give the screen a material of its own (`create_material`, `assign_mesh_material`).
- Each picture is a whole frame of the scene drawn once more, with no UI. A frame draws four at most; more screens take turns.
- It draws in the game. In the editor the mesh shows its own material.
- Everything is checked before anything changes.

The reply gives every setting, `materials` (how many the mesh has), `hasMesh` and `cameraFound`: whether the game will find the camera, which is the first camera on an active node of that name. Another node of the same name with no camera does not hide it.

Errors: `no_camera_screen_on_node`, `bad_camera`, `bad_width`, `bad_height`, `bad_every`, `bad_whenVisible`, `bad_material_slot`. Nothing changes on an error. `create_node` answers `camera_screen_refused` when the screen cannot be put on the parent.

## Undo and redo

### `undo`

Takes back the last change to the open scene or UI document, as Ctrl+Z does.

| Argument | Type | Meaning |
| --- | --- | --- |
| `steps` | int, 1 to 64, default 1 | How many steps to take back. |

- A step is what one frame of the editor changed: one tool call, or several that were flushed in the same frame. A call first closes the step of what earlier commands of its frame changed, and so does a call that answers whether the scene or the prefab is dirty (`get_scene_state`, `get_project_info`, `load_scene`, `new_scene`, `edit_prefab`, `save_prefab_edit`, `close_prefab_edit`).
- Opening or saving a scene, and entering or leaving a prefab edit, empty the list.
- The asset library, project settings and input actions are not in it.

Returns `done` (how many steps were taken back; 0 when there was nothing), `undoSteps` and `redoSteps` (what is left) and `dirty`.

Errors: `gesture_active` (someone is dragging a handle or typing in a field), `no_history`, `bad_steps`.

### `redo`

Puts back what `undo` took back, as Ctrl+Y does. A new change empties the list of what can be put back.

| Argument | Type | Meaning |
| --- | --- | --- |
| `steps` | int, default 1 | How many steps to put back. |

Returns and errors as `undo`.

## Play the game

The running game listens on a debug port (`--debug-port`) and takes one client. The editor's Remote debugger is that client, so MCP reaches the game through the editor.

### `play_game`

Starts the game on the open project, as the Play button does, and connects the editor to it.

| Argument | Type | Meaning |
| --- | --- | --- |
| `port` | int, default 1314 | The game's debug port. It is not the editor's MCP port. |
| `livePreview` | bool | Turns live preview on or off; left out, it stays as it is. Not a bool: `bad_livePreview`. |

- It runs the engine's `Game.exe` of the editor's own build, with `--debug-port` and the project's folder, from the files on disk. Call `save_scene` first.
- With live preview on, every save of the scene makes the running game load that scene again from its file, and the scene starts over. View → Live preview and the Remote debugger panel have the same switch.
- The call answers at once. Starting takes several seconds; textures are compressed first when the project asks for it. Call `get_game_state` until `connected` is `true`, then `game_command`.
- If a game already listens on the port, the editor only connects.

Returns the state, as `get_game_state`. Errors: `no_project`, `bad_port`.

### `stop_game`

Closes the game that `play_game` or the Play button started, and drops the connection. A game started some other way is left running and only disconnected. It takes no arguments and returns the state.

### `get_game_state`

Returns where Play is. It takes no arguments.

| Field | Meaning |
| --- | --- |
| `connected` | The editor talks to a running game. |
| `loading` | The game answers nothing for now and the editor waits for it: it is loading a scene it was told to reload, or is busy with something of its own, such as loading its next scene. |
| `livePreview` | Saving the scene reloads it in the running game. |
| `starting` | The game is starting. |
| `startedByEditor` | The game's process is the editor's. |
| `port` | The debug port. |
| `status` | The text the Remote debugger shows, which says why a start failed. |
| `runState` | The run state of the game. |

### `game_command`

Sends one command to the running game over the editor's connection and returns the game's answer.

| Argument | Type | Meaning |
| --- | --- | --- |
| `command` | object | The JSON the game's debug port takes, with its `type`. |
| `timeoutMs` | int, 100 to 30000, default 3000 | How long to wait for the answer. |

The command types are `ping`, `stats`, `log`, `frame`, `set_frame`, `list_nodes`, `behaviours`, `set_node`, `set_field`, `pause`, `resume`, `step`, `input`, `screenshot`, `language`, `cutscene`, `video`, `ragdoll`, `replay`, `reload_behaviours` and `reload_scene`. `guide(topic="debugging")` describes each. Three examples:

- `{"type": "screenshot", "path": "shots/a.png"}` writes a PNG of the frame the game presents, UI included. A relative path is inside the project.
- `{"type": "log", "after": n}` reads the log.
- `{"type": "input", ...}` replaces the next device sample.

The editor does not draw while it waits for the answer. A game that does not answer in `timeoutMs` is busy: the command answers `debug_timeout`, the connection stays, and the game is waited for from then on. The command may still run when the game is back; its answer is not returned. The game's own port gives a command up when its game has not taken it in 7 s: with a longer `timeoutMs` the answer is `debug_timeout` too, the game is waited for in the same way, and that command does not run. A `reload_scene` that answered `debug_timeout` is carried out either way: by the game when it gets to it, or told again by the editor once the game answers. The editor waits up to 35 s for `game_command` and the sidecar 40 s.

After `reload_scene` the game answers nothing until the scene is loaded. A command sent then, or while a busy game is waited for, waits for the game up to `timeoutMs` and answers `game_loading` if it has not answered yet; the connection stays. `get_game_state` has `loading` true until the game is back.

Returns `response`, the game's answer.

Errors: `game_not_connected`, `bad_command_type`, `command_required`, `debug_timeout`, `game_loading`, or the game's own error.

## Limits

- No tool runs arbitrary code in the editor.
- No tool changes the open project. See [Changing projects](#changing-projects).
- No tool writes the graphics settings of the project, the packaged executable name or the splash screen. See [Project settings with no tool](#project-settings-with-no-tool).
- No tool scaffolds a C++ behaviour class.
- Dissolve, fresnel, decal, highlight, outline and water have no per-mesh command. `set_ghost` is the only per-mesh effect with a tool, and the fresnel shader ids of `set_material_shader` turn the fresnel effect on for the meshes that use a material.
- Reading a liquid, and a swarm's damage, shots, queries and events, are for behaviours.
- The clip graph of an Animator is built by a behaviour.
- There is no tool for the dialog that packs a UI atlas from files.
- Some keys the editor accepts are not declared by the sidecar and cannot be passed through the MCP tools: `clips` of `set_sound`, `puppet` and `expression` of `ui_create` and `ui_set`, and the keys listed under "Options the sidecar does not declare" in `set_particle`.
