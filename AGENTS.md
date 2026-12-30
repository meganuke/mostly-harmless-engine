# Mostly Harmless Engine

A C++17 game engine: a DLL, an editor, a player, and an MCP server that lets an agent drive the
editor. This file is for an agent changing the engine itself. An agent making a game with the
engine works in a project folder, which has its own `AGENTS.md`, and reads the guide in
`docs/guide/`.

## Layout

| Path | What it is |
| --- | --- |
| `Engine/` | `MostlyHarmless` (the engine DLL). Public API in `Engine/include/MostlyHarmless/`, sources in `Engine/src/`, shaders in `Engine/shaders/`, tests in `Engine/tests/` |
| `Engine/src/Render/` | The three render backends: `OpenGL/`, `Vulkan/`, `WebGpu/` |
| `Editor/` | `Editor.exe`. ImGui interface; its MCP commands are in `Editor/src/Mcp*.cpp`, its agent panel in `Editor/src/Agent*.cpp` and `EditorAgent.cpp`, its tests in `Editor/tests/` |
| `Game/` | `Game.exe`, the player: loads a project and runs it |
| `Web/` | The browser player (Emscripten, WebGPU) |
| `Bench/` | `Bench`, timed and correctness scenes that need a GPU |
| `tools/mh_editor_mcp/` | The Python MCP server that forwards tools to the running editor |
| `Content/` | The sample project, which the editor's start window lists from a checkout |
| `docs/` | Documentation; `docs/llms.txt` is its index |

`ARCHITECTURE.md` explains how the engine works inside. Read the section of the subsystem you are
about to change.

## Build

Windows uses the `vs2026` configure preset (Visual Studio 2026, x64) and the `debug` and `release`
build presets. Linux and macOS have `linux-*` and `mac-*` presets. The Vulkan SDK has to be
installed: its `glslangValidator` compiles the shaders.

```
cmake --preset vs2026
cmake --build --preset debug --target MostlyHarmless EngineTests
cmake --build --preset debug --target Editor Game
```

- Always name the targets: `MostlyHarmless`, `EngineTests`, `Editor`, `Game`, `Bench`,
  `BlendCook`, `MostlyHarmlessWebGpu`, `EditorLauncher`, `AgentTests`, `EditorTests`.
- Do not build everything in Release. That runs the `EngineRelease` step, which also builds
  Debug, compiles the engine for the browser and replaces the content of `../MHEngineRelease`
  (`docs/release.md`).
- Output is under `build/bin/`: `build/bin/<Config>/` for the engine DLL, `EngineTests`,
  `AgentTests` and `EditorTests`, `build/bin/Editor/<Config>/`, `build/bin/Game/<Config>/`,
  `build/bin/Bench/<Config>/`.
- A running editor or game keeps its executable and DLLs locked. If a link fails because a file
  is in use, say so; do not close the user's programs.
- Do not edit engine sources while a web build (`Editor.exe --build-web`) is compiling: a build
  that mixes two states of the sources crashes at run time.
- A new engine source file is listed twice: in `Engine/CMakeLists.txt` and, for the browser
  player, in `Web/engine.cmake`. Left out of the second, the engine builds and the web build
  does not link.

## Test

```
build/bin/Debug/EngineTests.exe
```

It prints `EngineTests passed` or the checks that failed. Add a test to
`Engine/tests/EngineTests.cpp` for what you change when it can be checked without a window.

`build/bin/Debug/AgentTests.exe` does the same for what the editor's agent panel is built on
(`AgentProcess`, `AgentClient` and `AgentSettings` in `Editor/src`, `docs/agent-panel.md`): it
prints `AgentTests passed`, and its tests are in `Editor/tests/AgentTests.cpp`.

`build/bin/Debug/EditorTests.exe` does the same for the editor's own pieces that need neither
its window nor the engine: who uses a material or a mesh (`AssetUse`), a file of the project
moved with the JSON that names it (`ProjectFileMove`), the connection to a running game and what
the Remote debugger panel asks over it (`RemoteDebugLink`, `RemoteDebugView`), the agent
panel's two windows (`AgentPanel`), which it draws with no window and no GPU
(`Editor/tests/UiHarness`) against the simulated agent of `AgentTests`, and the start window
that asks which project to open (`ProjectStart`), drawn the same way.
It prints `EditorTests passed`, and its tests are in `Editor/tests/EditorTests.cpp`.
`EditorTests.exe --pictures <folder>` also writes there a PNG of each window it drew: look at
them after changing one. Add a test there for what you change in the editor when it can be
run or drawn without the `Editor` class; a piece taken out of `Editor.cpp` into a file of its
own, as these were, can be.

Neither links the engine or the editor, so both build and run while an editor is open. The
editor's other windows, which are drawn by the `Editor` class, are not checked by them.

`docs/testing.md` covers `EngineTests`, `AgentTests`, `EditorTests` and `Bench`.

To try a change in a running program:

- Do not start, stop or click on the user's editor. Without a window, `Editor.exe --build-game
  <project>` and `Editor.exe --build-web <project> [dev]` package a project. `Editor.exe` with
  no argument opens the start window on the user's screen.
- Work on a copy of a project in a scratch folder, not on the user's project.
- `Game.exe --debug-port <n> <project>` runs a project with the debug server on.

## Rules

- Do not change what an existing feature does without asking. A new behaviour is a new option,
  off by default.
- The engine reads a project's files through `mh::files` (`Files.h`), which reads a loose file
  or the packed one. Do not open project files with `std::ifstream` in engine or player code.
- The editor runs no behaviour callbacks (`BehaviourSystem::setEditOnly`). Editor code must not
  depend on game code having run.
- `Engine/src/Render/WebGpu/` and `tools/mh_editor_mcp/` have their own `AGENTS.md`.
- An MCP tool has three parts that change together: the command in `Editor/src/Mcp*.cpp`, the
  typed tool in `tools/mh_editor_mcp/mh_editor_mcp/server.py`, and its entry in
  `docs/editor-mcp.md` and in the topic of `docs/guide/` it belongs to.
- A changed public header (`Engine/include/`) means a project's behaviours have to be compiled
  again. Say so in your report.

## Documentation

Documentation is in English and says what the engine does today: no history, no plans, no
reasons for past decisions. What is not built yet is listed in one place, the Roadmap section of
`README.md`; take an entry out when it ships. When a change alters what a document states, change the document in
the same piece of work. `docs/guide/` is what the `guide` MCP tool serves, one file per topic;
`docs/guide/index.md` lists the topics.

## Git

Commit only when the user asks. Never push and never add a remote.
