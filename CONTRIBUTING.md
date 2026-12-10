# Contributing

Bug reports, fixes and features are welcome. The engine is in alpha, so its API and its file
formats still change.

Everyone who takes part follows the [code of conduct](CODE_OF_CONDUCT_EN.md)
([español](CODE_OF_CONDUCT_ES.md)).

## Reporting a bug

Open an issue with:

- what you did, what you expected and what happened;
- the platform, the renderer (OpenGL, Vulkan or WebGPU) and the graphics card;
- the log (`editor.log` or the game's log), and a picture when the bug is one you see;
- the smallest project or scene that shows it.

## Proposing a change

For anything larger than a fix, open an issue first and say what you want to change and why.
It saves writing code that does not fit.

## Building and testing

`README.md` has the short version and `AGENTS.md` the full one. Before sending a change:

```
cmake --build --preset debug --target MostlyHarmless EngineTests Editor Game
build/bin/Debug/EngineTests.exe
```

`EngineTests` prints `EngineTests passed` or the checks that failed. `docs/testing.md` covers it
and `Bench`, which holds the tests that need a GPU.

## Rules for a change

- One subject per pull request, with a description of what changes for someone who uses the
  engine.
- Do not change what an existing feature does. A new behaviour is a new option, off by default.
- Add a test to `Engine/tests/EngineTests.cpp` for what you change, when it can be checked
  without a window.
- Change the documentation in the same pull request when your change alters what a document
  states. Documentation is in English and says what the engine does today: no history and no
  plans. What is not built yet goes in the Roadmap of `README.md`.
- An MCP tool has three parts that change together: the command in `Editor/src/Mcp*.cpp`, the
  tool in `tools/mh_editor_mcp/mh_editor_mcp/server.py`, and its entry in `docs/editor-mcp.md`
  and in the topic of `docs/guide/` it belongs to.
- The engine reads a project's files through `mh::files` (`Files.h`), not with `std::ifstream`.
- Say in the pull request when you changed a public header (`Engine/include/`): projects have to
  compile their behaviours again.
- Follow the style of the file you are in. Comments say what the code does and why it has to;
  they do not tell its history.

## Assets and third-party code

- Send only files you made or have the right to publish under the engine's license. No art,
  sounds or fonts from stores, packs or other engines.
- A new library needs a license that lets a closed-source game ship it, and an entry in
  `THIRD_PARTY.md` with its license text in `licenses/`.

## License

The engine is under the MIT License (`LICENSE`). By sending a contribution you agree that it is
published under that license.
