# Mostly Harmless editor MCP sidecar

This folder holds the MCP server that lets an AI agent drive the running Mostly Harmless editor. This file explains how to install, configure and run it, how to point a client at it, and which groups of tools it offers.

Two other documents go with it:

- The `guide` tool returns the guide for agents, kept under `docs/guide/`: what the engine does, and which tool to call for a request such as changing the visual style or building a UI. `guide()` returns the index with the list of topics, `guide(topic="ui")` one topic, and `guide(topic="all")` every topic.
- `docs/editor-mcp.md` is the reference of every tool: its arguments, what it returns and its errors.

## How it works

The sidecar is a Python MCP server that talks to its client over stdio. It forwards each tool call as JSON over TCP to `127.0.0.1` (port `1313` by default), where the editor's `McpHost` listens. The editor runs the queued commands on its main thread at the end of `onUpdate`.

The editor accepts a fixed list of typed commands and binds to the loopback address only. There is no authentication, and no tool runs arbitrary code.

## Requirements

- Python 3.10 or later.
- The `mcp` package, version 1.9.0 or later and below 2 (`requirements.txt`).
- A running editor. Building it in Debug is enough.

## Enable MCP in the editor

1. Build and run the editor.
2. The editor starts listening when it launches, on loopback only. There is nothing to turn on.
3. Open a project. The editor listens on the port that project names (see [Port](#port)).

While the editor is closed or not listening, every tool returns `not_connected` at once and does not hang.

## Install and run

With a virtual environment, on Windows:

```powershell
cd tools\mh_editor_mcp
python -m venv .venv
.\.venv\Scripts\Activate.ps1
pip install -r requirements.txt
python -m mh_editor_mcp
```

Or with uv, from the engine folder:

```powershell
uv run --directory tools\mh_editor_mcp python -m mh_editor_mcp
```

The server then waits for an MCP client on stdio. A client normally starts it by itself from its configuration, as shown below.

### Environment variables

| Variable | Default | Meaning |
| --- | --- | --- |
| `MH_EDITOR_HOST` | `127.0.0.1` | The host of the editor. A host that is not loopback is refused. `::1` is accepted as a name, but the editor listens on IPv4 only, so use `127.0.0.1`. |
| `MH_EDITOR_PORT` | `1313` | The port of the editor. Set it to the port the editor listens on. |

## Point a client at the sidecar

A client that reads an `mcpServers` block (Cursor, Grok Build, Claude Code and others) takes an entry like this one. The path in `--directory` is relative to the folder the client starts in; use an absolute path when the project is outside the engine checkout.

```json
{
  "mcpServers": {
    "mostly-harmless-editor": {
      "command": "uv",
      "args": ["run", "--directory", "tools/mh_editor_mcp", "python", "-m", "mh_editor_mcp"],
      "env": { "MH_EDITOR_HOST": "127.0.0.1", "MH_EDITOR_PORT": "1313" }
    }
  }
}
```

The editor writes this entry for each project it opens, so an agent started in the project folder needs no setup. See the next section.

### Files the editor writes in a project

When the editor opens a project and starts listening, it writes these files in the project folder:

| File | Content |
| --- | --- |
| `.mcp.json` | The `mostly-harmless-editor` server, pointing at this sidecar and carrying the port the editor listens on. |
| `AGENTS.md` | What the project is, how to work on it through the editor, and what is in each folder. |
| `CLAUDE.md` | One line, `@AGENTS.md`, for agents that read that name. |
| `.claude/settings.json` | Lets Claude Code call the tools that only read (`get_project_info`, `get_scene_state`, the `list_*` and `get_*` tools, `ui_get` and the like) without asking each time. Tools that change the project still ask, and so does `capture_viewport`, which writes a PNG. |

Rules for `.mcp.json`:

- Only the `mostly-harmless-editor` entry is written or brought up to date. Other servers and keys in an existing file stay. The file is saved again with its keys in alphabetical order.
- A file that is not a JSON object is left alone.
- The path to the sidecar is relative when the project is inside the engine checkout (the sample projects), and absolute otherwise.

`AGENTS.md`, `CLAUDE.md` and `.claude/settings.json` are written only when they are missing, so they can be edited. File > Build Game copies none of these files into a player package.

## Port

The default port is `1313`. Two editors open at once need two projects with different ports: an editor whose port another program has does not listen, and says so over its viewport.

At launch the editor takes its port from the first of these that is set:

1. `--mcp-port` on the command line of `Editor.exe`.
2. `MH_EDITOR_PORT` in the `mostly-harmless-editor` entry of the project's `.mcp.json`.
3. The `MH_EDITOR_PORT` environment variable.
4. `1313`.

Project Settings → MCP changes the port of a running editor and writes it back into the project's `.mcp.json`.

The sidecar reads only its own `MH_EDITOR_PORT` environment variable. A client that starts the sidecar from the project's `.mcp.json` passes the right number, because the editor wrote it there.

File > New Project, Open Project and Open Recent close the editor and start it again on that folder, on the port of that folder's `.mcp.json`. The sidecar returns `not_connected` until the new editor listens. There is no MCP tool that changes projects.

## Timeouts

The sidecar waits a little longer than the editor for each command, so a slow editor is reported as `editor_timeout` and not as a lost connection.

| Command | Editor waits | Sidecar waits |
| --- | --- | --- |
| Most commands | 7 s | 8 s |
| `import_asset`, `import_texture`, `reimport_asset`, `set_mesh_virtual` | 120 s | 130 s |
| `create_nodes` | 60 s | 70 s |
| `game_command` | 35 s | 40 s |
| `reload_behaviours` | 300 s | 310 s |
| `import_puppet`, `import_effekseer` | 7 s | 120 s |
| `puppet_edit` | 7 s | 60 s |

The two results that come from the connection itself:

| Error | Meaning |
| --- | --- |
| `not_connected` | The editor is closed, or nothing listens on the port. |
| `editor_timeout` | The editor accepted the connection and did not answer in time. |

## Check the connection

1. Start the editor and open a project.
2. Call `ping`. It returns pong.
3. Call `get_project_info` to see the project, its scenes and the open scene.

With the editor closed, `ping` returns `not_connected`.

## Tools

The sidecar offers more than a hundred tools. `docs/editor-mcp.md` documents each one; this section only says what there is.

A node is addressed by the `path` that `list_nodes` returns, such as `Root/Child`. A bare name works only when it is unique; otherwise the tool returns `ambiguous_name`.

| Group | Tools |
| --- | --- |
| Guide and health | `guide`, `ping` |
| Project | `get_project_info`, `set_build_settings` |
| Scenes | `get_scene_state`, `save_scene`, `load_scene`, `new_scene`, `set_scene_pool` |
| Nodes and transforms | `list_nodes`, `get_node`, `get_selection`, `select_node`, `frame_node`, `create_node`, `create_nodes`, `delete_node`, `rename_node`, `reparent_node`, `duplicate_node`, `set_active`, `set_transform` |
| Asset library | `list_assets`, `list_meshes`, `list_materials`, `list_prefabs`, `list_clips`, `get_asset`, `get_mesh_bounds`, `delete_asset`, `reimport_asset`, `set_mesh_virtual` |
| Import | `import_asset`, `import_texture`, `import_video`, `import_effekseer`, `import_puppet` |
| Meshes and materials | `assign_mesh_material`, `create_material`, `set_library_material`, `set_material_shader`, `set_material_texture`, `set_material_property`, `get_material_property`, `using_material_instance`, `set_ghost`, `set_mesh_instances`, `set_virtual_geometry` |
| Lights and camera | `set_light`, `set_camera` |
| Style and environment | `set_visual_style`, `set_scene_settings`, `set_environment` |
| Viewport | `capture_viewport` |
| Particles | `set_particle` |
| Terrain, lines, 2D, fog | `set_terrain`, `set_line`, `set_sprite`, `set_tilemap`, `set_reactive_fog` |
| Sound and animation | `set_sound`, `set_animator` |
| Camera screens | `set_camera_screen` |
| Physics | `set_collider`, `set_character`, `get_physics_layers`, `set_physics_layers`, `set_joint`, `set_vehicle`, `set_ragdoll`, `set_soft_body`, `set_destructible` |
| Cloth, rope, spring bones, tail animator, wind | `set_cloth`, `set_rope`, `set_spring_bones`, `set_tail_animator`, `set_wind`, `skin_mesh_chain` |
| Liquids | `set_liquid_volume`, `set_liquid_emitter`, `set_liquid_surface` |
| Swarm | `set_swarm`, `set_swarm_spawner` |
| Navigation | `set_navigation`, `set_nav_agent` |
| Level builders | `set_dungeon_builder`, `set_city_builder` |
| Expressions and puppets | `set_expression_rig`, `set_puppet`, `puppet_edit` |
| Prefabs | `instantiate_prefab`, `save_as_prefab`, `save_ui_prefab`, `edit_prefab`, `save_prefab_edit`, `close_prefab_edit` |
| UI | `ui_new`, `ui_open`, `ui_save`, `ui_set_doc`, `ui_list_widgets`, `ui_get`, `ui_select`, `ui_create`, `ui_set`, `ui_delete`, `ui_create_atlas`, `ui_list_atlases`, `ui_atlas_set`, `ui_atlas_set_sprite`, `ui_atlas_delete_sprite` |
| Behaviours | `list_behaviour_types`, `reload_behaviours`, `list_node_behaviours`, `attach_behaviour`, `remove_behaviour`, `set_behaviour_field`, `get_level_script`, `set_level_script`, `set_level_script_field`, `get_session_scripts`, `set_session_scripts` |
| Input | `list_input_actions`, `set_input_action`, `remove_input_action` |
| Localization | `get_localization`, `set_localization`, `remove_language` |
| Video | `set_video_player` |
| Undo | `undo`, `redo` |
| Play the game | `play_game`, `stop_game`, `get_game_state`, `game_command` |

A few things to know before the first call:

- Most components are made with `create_node(kind=...)` and then configured with their `set_*` tool. The kinds are listed under `create_node` in `docs/editor-mcp.md`.
- Edits change the open scene in memory. `save_scene` writes them. Some tools write `project.json` or `input.json` at once; their entries say so.
- The UI tools need an open UI document (`ui_new` or `ui_open`); without one they return `ui_document_required`.
- `capture_viewport` saves the editor's 3D view. A screenshot of the running game, and input sent to it, go through `play_game` and `game_command`.
- The graphics settings of the project, the name of the packaged executable and the splash screen have no tool. They are edited in Project Settings.
