# Build Game and packaging

How a project becomes a packaged game for Windows or for the web: the Build Game window, the settings it saves, what goes into a package, how the content is packed, and how the web player behaves.

## What an agent needs to know first

- The packaged game does not update by itself. MCP edits the project the editor has open; the user builds the game from the editor when they want to test the package.
- No MCP tool starts a build. `set_build_settings` writes the icon, the version, the web title, the limit on a package's textures and what each platform has of its own in the graphics. The other build settings are edited in the editor; do not edit `project.json` by hand.
- Do not copy DLLs or the packaged executable into a project's `Build/Windows`.
- Compiling behaviours and building a game do not write into the engine's folder.

## The Build Game window

File > Build Game opens a window with two tabs, Windows and Web, and a build type.

| Type | Player | `build.json` `configuration` |
|---|---|---|
| development | The Debug player (preset `debug`, with Vulkan validation) | `dev` |
| optimized | The Release player (preset `release`) | `prod` |

Save and the Windows Build write `project.json`. The Web Build also saves `project.json` before it builds.

### Settings the window saves

| Key in `project.json` | Tab | Meaning |
|---|---|---|
| `executable` | Windows | Name of the packaged executable, without `.exe`. An empty field removes the key. |
| `graphics.window.title` | Windows | The window title. It is compiled into the executable, not written to the package's `engine.json`. |
| `build.windows.icon` | Windows | A PNG of the project. Empty does not change the player's icon. |
| `build.windows.version` | Windows | Text. It is not drawn; it travels in `build.json`. |
| `build.web.title` | Web | Title of the page. Empty uses the window title. |
| `build.web.icon` | Web | A PNG, the icon of the page (its favicon). |
| `build.web.version` | Web | Text, written to `build.json`. |
| `build.packPerScene` | | A checkbox of the window. Splits the content of an optimized package by scene; see "Packs". |

`project.json` also holds `build.keep`, a list of paths to keep in an optimized package; see "What an optimized build leaves out".

### The executable name

The packaged executable takes its name from the `executable` key of `project.json`, which Project Settings → General and Build Game both write. Without the key, or if the name is not valid as a file name, the package writes `Build/Windows/game.exe`.

The engine's own player, in `bin/Game/<Config>`, is always `Game.exe`. Play in the editor starts that player.

### Icon, version, title and textures through MCP

`set_build_settings` writes the `build` block, and two keys of `graphics`: the limit on a package's textures and what each platform has of its own. It saves `project.json` at once. Only the fields passed change.

| Argument | Writes | Notes |
|---|---|---|
| `icon` | `build.windows.icon` | The icon of the game's window and of the packaged executable. |
| `webIcon` | `build.web.icon` | The icon of the web page. |
| `version` | `build.windows.version` | |
| `webTitle` | `build.web.title` | `""` uses the window title. |
| `webVersion` | `build.web.version` | |
| `maxTextureSize` | `graphics.maxTextureSize` | The longest side in pixels of a material texture in a package. 0 is no limit. |
| `platforms` | `graphics.platforms` | What the game has of its own on a platform: `{"web": {"textureCompression": "none", "maxTextureSize": 1024}}`. A value given takes the place of the one the platform had; `null` for a value goes back to the project's, and `null` for a platform clears all it has that the editor takes; what was written there by hand that it does not take stays as it was written. See "Graphics for each platform". |

- An icon is a PNG inside the project, given as a path from the project folder, for example `set_build_settings(icon="Content/icon.png")`. It cannot be in `Source`, `Build` or `Web`. Copy the file into the project first.
- `""` removes the icon, and the engine's icon is used.
- A path that is refused answers `icon_invalid: <reason>` (or `webIcon_invalid`) and changes nothing.
- `get_project_info` returns these fields in `build`.
- By hand, the same fields are in Project Settings → General and in File → Build Game.

The player applies `build.windows.icon` to its window with `SDL_SetWindowIcon` when the window opens.

### Graphics for each platform

`graphics.platforms.<platform>` in `project.json` holds what the game has of its own on one platform, over the project's graphics: `windows`, `mac`, `linux` or `web`. A key that is not there leaves the project's value.

| Key | What it is on that platform |
|---|---|
| `renderer` | `opengl`, `vulkan` or `webgpu`. Not for `web`, whose page always draws with WebGPU. |
| `window` | `width`, `height` and `fullscreen`. For `web`, the size of the picture the page shows the game in. The title is the game's on every platform. |
| `antiAliasing`, `renderScale`, `shadowQuality`, `indirectBounces` | As in the graphics block. |
| `lod` | `bias`, `animation`, `animationDistance`, `animationStopDistance`: those given go over the project's, one by one. |
| `textureCompression`, `maxTextureSize`, `compressedUiSheets` | See "Textures of a package". |

- The game reads the block of the platform it runs on when it starts, so Play in the editor goes by the values of the computer's own platform, and a package by those of the platform it was built for.
- A desktop package's `engine.json` is written with the platform's renderer and window, and the package carries the shaders and libraries that renderer needs.
- The editor's own view goes by the project's values, not by a platform's.
- Project Settings → Graphics has them under "For each platform", for the platform the editor runs on and for the web: a value that is ticked is the platform's own. `set_build_settings(platforms=...)` writes them for any platform.
- `set_build_settings(platforms=...)` puts the values it is given over those the platform has, as the game puts a platform's over the project's: `window` and `lod` key by key, so `{"web": {"window": {"width": 960}}}` leaves the height the web had.
- A value that a platform cannot have is refused by `set_build_settings`, with the reason. One written by hand in `project.json` is left there as it is written: the editor does not go by it, says so in the log, reads the rest of the block and writes the value back unchanged when it saves.

```
set_build_settings(platforms={"web": {"window": {"width": 960, "height": 540}, "shadowQuality": "low", "antiAliasing": "off"}})
```

### Textures of a package

A package's textures can differ from the project's, by platform: images in place of the compressed copies, and a limit on their size. `guide(topic="rendering")`, "Textures for each platform", says what each value does. The usual case is a project kept as `bc7` whose web page would otherwise download the compressed copies and decode each one whole:

```
set_build_settings(platforms={"web": {"textureCompression": "none", "maxTextureSize": 1024}})
```

- It is done in the package, after the project is copied: the project keeps its textures.
- The build's log says what was done: how many images were cooked from `Source` or decoded from their copies, and how many textures were made smaller.
- `get_project_info` returns, under `game.platforms`, what each platform has of its own and what its package ends up with.

## Development and optimized packages

| | development | optimized |
|---|---|---|
| Player | Debug | Release |
| Content | Loose files, JSON as text | Packed in `content.mhpack`, JSON in binary |
| Files nothing names | Included | Left out |
| Behaviours on Windows | `GameBehaviours.dll`, with hot reload | Compiled into the game's executable; no DLL and no hot reload |
| Console on Windows | Opens a console, where the log is read | Opens no terminal |
| Debugging | Available | None |
| Web program | `index.wasm`, compiled with `-O1 -g1` | Compiled with `-O2` and shipped compressed as `index.wasm.z` |

An optimized game has no debugging at all: `debugGBuffer` is ignored, F1, F2 and F12 do nothing, and `--debug-port` does not open the port. To debug a package, use a development build.

If the single optimized executable cannot be built, the package keeps the player and `GameBehaviours.dll`, which work the same, and the log says why.

## The Windows build

The Windows Build writes `<project>/Build/Windows/`. It does not delete `Build/Web/` or anything else in `Build/`.

### Steps

1. It saves `project.json`.
2. If `build/lib/<Config>/MostlyHarmless.lib` is missing for that configuration, it compiles the `MostlyHarmless` target first.
3. It compiles the solution in `Behaviours/` and the `Game` target.
4. It copies the project and the runtime. Development reads the player from `bin/Game/Debug`, optimized from `bin/Game/Release`. The textures of the copy are then made what the platform asks for; see "Textures of a package".
5. For an optimized build, it packs the content.

If a required file is missing, the build stops and names the file.

### What goes in from the project

| In | Out |
|---|---|
| The scenes | `Source/` |
| `Content/` | `Behaviours/` |
| `ui/` | A `Web` folder of the project |
| The prefabs | What is in `docs/`, except its JSON data files |
| `project.json` and `input.json` | Any file with `.bak` in its name |
| JSON data files directly in `docs/` without `.bak` in the name | The file `startup` |
| The PNG of `build.windows.icon`, at its own path | |

### What goes in from the runtime

- The player, renamed to the executable name.
- `MostlyHarmless.dll`.
- The SDL DLL of that configuration: `SDL2.dll`, or `SDL2d.dll` if the development build compiled that one.
- `OpenAL32.dll` and `LICENSE-OpenAL-Soft.txt`.
- The Visual C++ runtime DLLs, when they are beside `Game.exe`. With them the game runs on a machine that does not have the Visual C++ Redistributable installed.
- `engine.json`.
- `GameBehaviours.dll` from `<project>/Behaviours/build/bin/<Config>` (development only; see the table above).
- `ui/fonts/DejaVuSans.ttf` and `DejaVuSans.LICENSE.txt`.
- `THIRD_PARTY.md` and the `licenses/` folder: the notices of the libraries the game carries.
- The shaders of both desktop renderers: the GLSL files of `shaders/` and `shaders/vulkan/*.spv`.
- When the saved renderer is `webgpu`: `shaders/webgpu`, `MostlyHarmlessWebGpu.dll`, `dxcompiler.dll`, `dxil.dll` and `d3dcompiler_47.dll`.
- `build.json`, beside the executable, with `platform` `windows`, `configuration` `dev` or `prod`, and `version`.

The saved renderer is `graphics.renderer` of the project, or the one the platform has of its own; without a `graphics` block it is the renderer of `engine.json`.

Left out of the runtime: PDB and ILK files, Assimp, the `*d.dll` debug DLLs in an optimized build, and the WebGPU shaders and DLLs when the renderer is not `webgpu`.

### Newer engine DLLs

After the copy, an engine DLL from `bin/<Config>` or, in a development build made by the development editor, from the editor's folder replaces the one in the package only if it is already in the list above and is not newer than the packaged executable. The optimized editor's own DLLs never go into a development package. If it is newer, the DLL that came with the executable stays and the log notes it.

- This step never replaces `GameBehaviours.dll`: that DLL comes from the project.
- An optimized build does not use the editor's Debug folder.

## `engine.json` of a package

The `engine.json` of a package holds what the person who plays can change, and nothing else.

| Key | Values |
|---|---|
| `renderer` | `vulkan` or `opengl`. The package carries the shaders of both. |
| `window.width`, `window.height` | The window size. |
| `window.fullscreen` | Borderless full screen at the desktop resolution. |

The build writes it with the project's values (`graphics.renderer` and `graphics.window`, which also has `fullscreen`), or with the platform's own where it has them (`graphics.platforms`). In a packaged game `engine.json` wins over the project's values.

## Packs

In an optimized build the content goes into one file, `content.mhpack`. Its JSON files are stored in binary, and files are compressed where that pays off: meshes, clips, documents and shaders. Images are already compressed.

- On Windows these stay loose: the executable and the DLLs, `engine.json`, `build.json`, the licences and `docs/`. The shaders, the sound and the video go inside the pack.
- On the web, the page downloads the pack instead of each file.
- A development build leaves every file loose and as text.

### A loose file wins over the pack

A loose file with the same path wins over the one in the pack, so a package can be patched without building it again.

### One pack per scene

With `build.packPerScene`, the content of an optimized package is split: what only one scene names goes to `scene-<name>.mhpack`, and the rest goes to `content.mhpack`.

- On Windows all the packs are opened at startup.
- On the web the page downloads a scene's pack the first time that scene is loaded.
- A file that a scene's code loads without the scene's JSON naming it stays in the common pack.

### Reading files from a behaviour

A behaviour that opens a project file with `std::ifstream` sees only loose files. To read from the pack as well, use `mh::files::read`, `readText` or `mh::files::Stream` (`Files.h`), or keep the file in `docs/`.

## What an optimized build leaves out

An optimized build leaves out every file that nothing names. A development build carries everything.

A file goes in when one of these names it:

- A scene in the project's scene list, by its path or by the id of a library asset, directly or through a prefab, a UI document, a puppet or a font.
- `project.json`, outside its asset library.
- A file of the engine itself.
- A string in the sources of `Behaviours/`: a path such as `"Content/roca.mhmesh"`, or an id.

What the build cannot see is a name that code assembles at run time (`"enemigo_" + number`). List those files in `"build": { "keep": [...] }` in `project.json`, each one as a path or as a folder ending in `/`.

`Build/left-out-files.txt` lists what was excluded, from the largest file to the smallest. If, after an optimized build, the game's log says it could not open a file, add that file to `keep`.

## The web build

The Web Build saves `project.json` and writes only `<project>/Build/Web/`. It does not touch the Windows executable.

The result is an Emscripten player of the open project: a canvas and WebGPU, with no SDL window, no Vulkan, no OpenGL and no OpenAL.

### Requirements

- The editor looks for Emscripten (`emcmake`) in `PATH`, in the folder of the `EMSDK` environment variable, and in an `emsdk` folder in the user's home folder.
- If `emcmake` is missing, the build stops and does not leave `Build/Web` half written.
- Emscripten is not part of the `vs2026` CMake preset.
- A distribution without the engine's sources builds the web game against the library that `Editor.exe --build-web-engine` leaves in `build/web/lib`. That library must be generated again when the engine changes. `release.md` says what a distribution carries.

### What the folder holds

- The scene, the input, the UI and the content go loose beside the html, listed in `files.json`. In an optimized build the page downloads the pack instead.
- A compressed copy of a texture goes in only when its image is not there, unless the web has `textureCompression` `none` of its own: then the image goes in, and no copy. See "Textures of a package".
- The folder must be served over HTTP. Opening the html from the disk does not load the files.
- The behaviours are linked into the wasm; there is no `GameBehaviours.dll`.
- Jolt is in the player. Clip audio is played through Web Audio.
- The shaders are the WGSL files of `shaders/webgpu`.
- `made-with.png`, which the build copies from the engine's `Web/` folder.
- `build.json`, with `platform` `web`, `configuration` `dev` or `prod`, and `version`.
- A copy of `project.json` that starts in WebGPU. The build does not rewrite `graphics.renderer` of the source project.

Left out, as in the Windows build: what is in `docs/`, the `.bak` copies, and the file `startup`. The JSON files directly in `docs/` without `.bak` in the name go in.

### The page

- The html carries `build.web.title` (empty uses the window title) and the icon as its favicon.
- The page shows the game in a frame of the size of `graphics.window` (`width` and `height`, 1280x720 when they are missing), or of the size the web has of its own (`graphics.platforms.web.window`), centred, under a strip that says "made with" and shows the engine's logo.
- The canvas keeps those pixels. A smaller browser window shows it scaled down without distorting it, and the mouse position is scaled to the canvas pixels.
- Keys are read on the window, because the canvas does not receive the keyboard.
- An optimized page carries its program compressed (`index.wasm.z`) and decompresses it itself.

## How the web player draws

These points describe the web player's renderer. They matter when a picture differs between the web and the desktop.

- The frame is drawn into an internal target, and the player copies it to the canvas inside the animation frame.
- The target stores linear colour. The copy encodes it to sRGB, because the canvas is unorm.
- The copy does not call `Present`: emdawn aborts that call. On Windows the same target is read for the tests and the swapchain is not presented.
- The camera projection negates Y once more, because the vertex compile leaves the world upside down with respect to Vulkan's negative viewport. The UI is not part of that flip.
- A transparent material is blended after the lighting and does not write the G-buffer. Its alpha comes from the vertex, so reactive fog lets the ground show where it has been explored.
- The fog and the particles use Vulkan's projection, and that pass compares against a copy of the depth with Y flipped, so a fog circle falls on the ground that is seen.
- Opaque meshes sample the material's albedo, multiplied by the vertex colour and by the material colour. Without a texture they use a 1x1 white.

## Build without the window

| Command | Result |
|---|---|
| `Editor.exe --build-game <project>` | The Windows package, in `<project>/Build/Windows/`, made with the configuration of that `Editor.exe`: a Debug editor makes the development package, a Release editor the optimized one. |
| `Editor.exe --build-web <project> [dev]` | The web package, in `<project>/Build/Web/`. With `dev` it is the development page; without it, the optimized one. |
| `Editor.exe --build-web-engine` | The engine's library for the web, in `build/web/lib`, for a distribution to carry. |

Each command exits with 0 on success and 1 on failure, and writes the reason to the log.
