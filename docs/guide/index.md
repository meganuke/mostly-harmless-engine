# Guide for agents

This guide is for an agent that does not know Mostly Harmless Engine. It says what the engine does and how to change the open project with the MCP tools of the `mostly-harmless-editor` server.

## How to read this guide

- `guide()` returns this page: how to work, and the list of topics.
- `guide(topic="ui")` returns one topic. `guide(topic="all")` returns every topic in one long text.
- `guide` does not call the editor, so it works while the editor is closed.

Before you call a tool, read its schema, and pass only arguments that the schema declares. A call with an argument the schema does not list never leaves the host. The callable tools are defined in `tools/mh_editor_mcp/mh_editor_mcp/server.py`, and `docs/editor-mcp.md` describes every tool and its fields. The editor understands a few fields that the Python sidecar does not declare; see `guide(topic="limits")`.

## How to work

1. **Call `ping` first.** `not_connected` means the editor is closed or is not listening: ask the user to open it. Do not start `Editor.exe` or a packaged game yourself, and do not kill editor, game or Visual Studio processes.
   - The editor's MCP server listens on `127.0.0.1`, on the `MH_EDITOR_PORT` of the project's `.mcp.json`. That is the same port the sidecar of an agent opened in that folder uses.
   - At start the port comes from `--mcp-port`, then from `.mcp.json`, then from the environment variable `MH_EDITOR_PORT`, then 1313.
   - Project Settings → MCP changes the port of that editor (Apply port when it is already listening) and writes it to `.mcp.json`. Two projects with different ports can be open at once.
   - File > New Project, Open Project and Open Recent close the editor and open it again on that folder, on the port of that folder's `.mcp.json`. The new process waits for the old one to exit, and `ping` answers `not_connected` in that gap.
2. **Read the project.** `get_project_info` returns the open project in one call and changes nothing: folder, scenes and startup scene, game settings (`game`: renderer, resolution, anti-aliasing, shadow quality), how many assets of each type, the visual style ids, and the open scene. `get_scene_state` says whether the scene has unsaved changes (`dirty`), its path, whether a prefab is being edited (`prefabEdit`), the visual style and the level script. A clip that plays in the editor does not make the scene dirty; an edit does, until it is saved or undone.
3. **Check for prefab editing.** While `prefabEdit` is active most commands answer `prefab_edit_active`. `close_prefab_edit` leaves it; see `guide(topic="project")`. If you did not open the prefab, ask the user first.
4. **Name nodes by `path`** (`Root/Child`). A bare name works only when it is unique; with two matches the answer is `ambiguous_name`.
5. **Each call waits for the editor to finish that command.** `capture_viewport` returns the last frame already drawn, so call it after the edit has returned.
6. **Save.** `save_scene` writes the file of the open scene. These tools write their file at once and do not wait for `save_scene`:
   - `set_session_scripts`, `set_build_settings`, `set_library_material` and `set_material_shader` write `project.json`.
   - `set_input_action` and `remove_input_action` write `input.json`.
   - `move_file` moves the file and rewrites, at once, every JSON file of the project that names it. It refuses a scene with unsaved changes; see `guide(topic="project")`.

   `set_visual_style` changes only the open scene and leaves it dirty until `save_scene`.
7. **Do not discard the user's changes.** `load_scene` and `new_scene` refuse a dirty scene. `force` throws those changes away; use it only when the user asked to discard them.
8. **Do not edit `scene.json`, `project.json`, prefabs or `input.json` by hand.** There is no `execute_code`.
   - `undo` and `redo` are the editor's Ctrl+Z and Ctrl+Y. One step is what changed in one editor frame: one call, or several calls that landed in the same frame. `steps` undoes several, and the answer says how many were undone and how many remain.
   - Opening or saving a scene, and entering or leaving prefab editing, empty the undo list.
   - The asset library, the project settings and the input actions are not part of it.
   - While someone drags a control or types in a field, `undo` and `redo` answer `gesture_active`.
9. **The packaged game does not update by itself.** MCP edits the project the editor has open; the user builds the game from the editor (File > Build Game) when they want to test the package. Do not copy DLLs or the packaged exe into a project's `Build/Windows`. No MCP tool starts a build; `set_build_settings` writes the icon, version and web title. See `guide(topic="build")`.
10. **`reload_behaviours` compiles the solution in the open project's `Behaviours/` folder and reloads that DLL in the editor.** It blocks the editor window while it compiles, which can take minutes. It does not reconfigure the engine or write into the engine's folder. It does not copy the DLL to the packaged game and does not reload a game that is already running; the Reload behaviours button of the remote debugger does that, with the DLL already compiled.

### Useful error codes

`not_connected`, `editor_timeout`, `ambiguous_name`, `node_not_found`, `prefab_edit_active`, `prefab_not_found`, `prefab_is_ui`, `prefab_is_world`, `prefab_path`, `ui_document_required`, `ui_document_dirty`, `style_invalid`, `shader_invalid`, `terrain_shader`, `material_not_found`, `id_in_use`, `type_not_found`, `field_not_found`, `level_script_required`, `not_session`, `last_action`, `too_many_actions`.

## Topics

Ask for the topic of what you are about to change: `guide(topic="<name>")`.

The engine and the project:

| Topic | What it covers |
| --- | --- |
| `engine` | The binaries, what a project folder holds, axes and units, nodes and objects, the startup scene, the splash screen, prefab pools, messages |
| `rendering` | The deferred frame, limits on lights, shadows, light shafts, indirect light, fog, texture compression |
| `project` | Reading the open scene, creating and loading scenes, creating and moving nodes, kinds of scene file, several scenes at once |
| `build` | Build Game for Windows and the web, what goes into a package, packs, `engine.json` of a package, building without the window |
| `lod` | The level of detail setting for meshes, swarms and animated characters |
| `limits` | What has no MCP tool, and the fields the editor accepts that the tools do not declare |
| `tools` | Every MCP tool, grouped by subject |

Building a scene:

| Topic | What it covers |
| --- | --- |
| `scene-editing` | Listing and importing assets, placing them, looking at the result, materials |
| `virtual-geometry` | Dense meshes drawn by clusters at the detail the view needs: the cook, placing them, materials, effects, colliders, memory |
| `prefabs` | Listing, instantiating, saving and editing prefabs; copies and linked instances |
| `left-handed` | Converting the position, rotation and scale of a piece placed in a scene of a left-handed engine, one that negates X when it imports an FBX |
| `visual-style` | The visual styles and their options, the colour grade, sky and background, per-mesh effects |
| `lights-camera` | Lights, the camera's projection, depth of field and vignette, camera screens |
| `particles` | The particle emitter and all of `set_particle`, emitter trees, the Effekseer importer |
| `terrain-sprites-lines` | Terrain, sprites and their animation, tilemaps, lines |
| `sound` | Sound nodes, and how game code reads project files |
| `video` | Importing a video, a screen in the scene, a video widget, cutscenes |
| `ui` | Building a game UI: documents, widgets, atlases, UI prefabs |
| `localization` | The project's languages and text keys |

Simulation and characters:

| Topic | What it covers |
| --- | --- |
| `physics` | Colliders, the character controller, collision layers, joints, vehicles, rag dolls, soft bodies, cloth and rope, spring bones, tail animators, the wind, mesh instances |
| `navigation` | The walkable floor (mesh or grid), links, areas and agents |
| `swarm` | Crowds simulated on the GPU, spawners, statuses, the API to fight them |
| `liquids` | Liquid volumes and emitters, sand, liquid surfaces, buoyancy |
| `destruction` | Destructibles: buildings made of the pieces of a kit or cut from one model, their settings, damage and events from game code, and rubble whose heap is ground |
| `characters` | Expression rigs (faces) and puppets (2D characters) |
| `dungeon` | The dungeon builder, the city builder and stamp mode |

Game code and running the game:

| Topic | What it covers |
| --- | --- |
| `behaviours` | Listing, attaching and reloading behaviours, the level script, session scripts, driving an `Animator` |
| `input` | Input actions and binding names for keyboard, mouse and gamepad, menu navigation |
| `game-window` | Changing resolution and full screen from a behaviour |
| `saves` | Saved games: slots of text kept for whoever plays, on a desktop and in a browser |
| `debugging` | The game's log and crash files, running the game from MCP, the debug port |

## Other documentation

`docs/llms.txt` in the engine's folder lists every document. The ones an agent making a game needs most:

- `docs/editor-mcp.md`: every MCP tool with its arguments and errors.
- `docs/game-behaviours.md`: how gameplay code is written.
- `docs/examples.md`: short examples of game code.
- `docs/ui.md`, `docs/physics.md`, `docs/scene-management.md`, `docs/messaging.md`, `docs/audio.md`, `docs/video.md`, `docs/terrain.md`: the reference of each subject.
