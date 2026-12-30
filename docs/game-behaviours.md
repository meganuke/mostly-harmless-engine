# Game behaviours

Gameplay code is written as behaviours: C++ classes that the engine creates on nodes and calls every frame. This file covers where that code lives, the callbacks and their order in a frame, who owns each kind of input, fields and the registry, how to add a behaviour, how the game is built, the remote debugger, and the rules of the boundary between the engine and the behaviours library.

## Where the code lives

| Layer | Owns |
|-------|------|
| Engine (`MostlyHarmless.dll`) | The base class `mh::Behaviour`, `mh::BehaviourSystem`, `mh::BehaviourRegistry`, and the export declaration `Game/src/Behaviours/RegisterGameBehaviours.h`. The engine contains no behaviour class. |
| Project (`<project>/Behaviours/`) | Every `Behaviour` subclass, `sources.cmake`, `RegisterGameBehaviours.cpp`, and `CMakeLists.txt`. These sources compile into `GameBehaviours.dll`. |

Do not add a behaviour class under `Game/src`, and do not make a second registry in a game.

### The behaviour solution

`<project>/Behaviours/CMakeLists.txt` is the behaviour solution.

- It lives in the game project and configures under `<project>/Behaviours/build`.
- It links the import library the engine already built (`build/mh-behaviour-host.cmake`).
- It does not configure the engine, and it does not pass the project back into the engine.
- A new project writes this file. If it is missing, the next behaviour compile writes it and leaves an existing source list untouched.
- The result is `<project>/Behaviours/build/bin/<Config>/GameBehaviours.dll`. On Linux the library is `libGameBehaviours.so` and on macOS `libGameBehaviours.dylib`.

### Who loads the library

`Game.exe` does not link `GameBehaviours.dll`. It loads a private copy at startup and can reload that copy from the remote debugger.

The editor does not link it either. It loads a private copy and can reload it after a compile.

Each running game and each open editor keeps its copies in a folder of its own, `behaviour-hot/<process id>` beside its executable (`mh::processFolder`), so several can run from the same place and reload at the same time. The folders of the ones that are no longer running are removed when another starts.

The library contains only the behaviour classes of the open project.

### Pieces

| Piece | Where | Role |
|-------|--------|------|
| `mh::Behaviour` | `Engine/include/MostlyHarmless/Behaviour.h` | Abstract base with the callbacks. Holds its `Node*`. |
| `mh::BehaviourSystem` | `Engine/include/MostlyHarmless/BehaviourSystem.h` | Owns the list of live behaviours and calls them: `add`, `addFromRegistry`, `addSessionFromRegistry`, `update`, `lateUpdate`, `fixedUpdate`, `clear`, `clearWorld`, `remove`, `removeForNode`, `removeForSubtree`, `behavioursForNode`, `findByType`, `hasType`, `owns`. |
| `mh::BehaviourRegistry` | `Engine/include/MostlyHarmless/BehaviourRegistry.h` | The list of behaviour types, with `BehaviourDesc` and `FieldDesc`. |

## The `Behaviour` class

A behaviour subclasses `mh::Behaviour`. `onUpdate` is the only callback it must implement.

| Callback | When it runs |
|----------|--------------|
| `onEnable()` | Each time the node enters the active hierarchy. The first call is before `onStart`. |
| `onStart()` | Once, when the behaviour starts on an active node. |
| `onWorldReady()` | Once per scene, after `Scene::markWorldReady`. Listeners spawn or snap here. A behaviour added after the scene is ready gets it after `onStart`. The behaviour that marks the scene ready should leave this empty so it does not re-enter itself. |
| `onUpdate(float dt)` | Every frame, before the scene update and physics. |
| `onFixedUpdate(float fixedDt)` | On fixed ticks of 1/60 s. Each tick runs right before exactly one physics integration step, so a force or a velocity set here applies once per step. |
| `onLateUpdate(float dt)` | Every frame, after the scene update and physics. |
| `onDisable()` | Each time the node leaves the active hierarchy. It does not release the node. |
| `onDestroy()` | When the behaviour is removed. |

A world behaviour on a node that is not active in the hierarchy does not receive `onUpdate`, `onFixedUpdate` or `onLateUpdate`.

Other members:

- `node()` is the node the behaviour is attached to.
- `scope()` is `BehaviourScope::World` or `BehaviourScope::Session`.
- `typeId()` is the registered type id.
- `tickWhilePaused()` returns false by default. A session behaviour overrides it to keep running while the game is paused.
- `markDead()` marks the behaviour for removal.

### World behaviours, session scripts and the level script

- A **world behaviour** is attached to a node and listed in the scene JSON. A scene load destroys it with the old scene.
- A **session script** is not attached to a node. `Game.exe` starts the types listed in `sessionScripts` in `project.json`, and only those. An absent list starts nothing. A scene load does not clear session scripts. A type registered with `sessionOnly` can only be created this way: scene JSON and "add to node" cannot attach it.
- The **level script** is one behaviour type named by the scene. It runs as a session behaviour while that scene is loaded and is replaced when another scene loads.

All three receive `onUpdate`, `onFixedUpdate` and `onLateUpdate`.

### The create context

A behaviour's factory receives a `BehaviourCreateContext`:

| Member | What it is |
|--------|-----------|
| `input` | The device snapshot (`Input*`) |
| `scene` | The scene the behaviour is created in |
| `actions` | The named actions (`const InputMap*`) |
| `pointer` | The pointer after the UI pass (`const Pointer*`) |
| `session` | The `Session`: `paused`, `quitRequested`, `device`, `actions`, `router`, `pointer`, `renderer`, `scenes`, `pauseCanvas`, `afterSceneLoad`, `onPauseChanged`, `cutscene`, `window` |

## Sample behaviours

The sample project in `Content/Behaviours` has these. Each project has its own `Behaviours/` folder.

| Type | Fields | Role |
|------|--------|------|
| `PlayerMotor` | `walkSpeed` (0.1 to 50) | Reads `moveX` and `moveY` and sets a camera-relative `CharacterController::setDesiredVelocity`. |
| `CameraFollow` | `targetName` (default `"Player"`), `offset` (default `{0, 3, 6}`), `smooth` (0 snaps) | Finds the target under the scene root. In `onLateUpdate` it moves its node toward `target + offset` and looks at the target, after physics. |
| `SelfRotate` | `degreesPerSecond` (default 40) | Calls `rotateY` on its node. |
| `CameraCycler` | `cameras` (a comma-separated list of node names, each holding a camera), `interval` (seconds) | Every `interval` seconds makes the next camera of the list the scene's main camera. The order loops. |
| `PauseMenu` | none (session only) | The pause menu. |
| `DevCommands` | none (session only) | Development keys. |

The demo `Content/scene.json` puts `SelfRotate` on `empty node` and `CameraFollow` on `camera`.

### Characters and gravity

The engine owns the Jolt `CharacterVirtual` and its gravity. A behaviour only sets intent with `setDesiredVelocity`. It does not apply gravity.

A positive Y in that intent is a jump: the character takes that speed upward for the step, in 3D as in planar movement. Set it for one update and then back to 0.

### What the player executable does not do

`Game.exe` does not move the player or the camera. It never looks up a node named `Player`, never attaches a behaviour to a node by itself, and never spawns a player or a floor. Behaviours come only from the scene JSON and the registry.

A scene must place the player, its collider and its behaviours. A missing `PlayerMotor` or `CameraFollow` is a gap in the scene, and the game does not fall back to a free camera. A scene without a live `CameraFollow` leaves the camera at the pose saved in the scene.

`CameraFollow` owns the pose of its camera node while its target resolves.

## Tick order

Each frame runs in this order:

1. **Input.** `BaseGame` fills the device snapshot, evaluates the `InputMap` (`Content/input.json`), and then `InputRouter` feeds the registered canvases.
2. **Update.** `Game::onUpdate` calls `BehaviourSystem::update`. Session behaviours run first, then world behaviours (`PlayerMotor`, `SelfRotate`). `CameraFollow` does not pose here.
3. **Fixed ticks are counted.** `BaseGame` adds the frame time to an accumulator and counts the fixed ticks of 1/60 s that are due, at most 4 per frame. Time beyond the cap is dropped. The game does not run them yet.
4. **Scene update.** `BaseGame` calls `scene->update(dt)`: animation, particles and the other effects. It is skipped while `simulationPaused()`.
5. **Fixed ticks and physics.** `BaseGame` calls `onAfterSceneUpdate(dt)`. For each tick counted in step 3 the game calls `onFixedUpdate(1/60)` on the behaviours and then integrates exactly one physics step. A frame that owes no tick still makes bodies follow the nodes that moved.
6. **Late update.** Still inside `onAfterSceneUpdate`, the game calls `BehaviourSystem::lateUpdate(dt)`. `CameraFollow` poses and looks at its target here.
7. **Draw.** `beginFrame`, `drawScene`, and the rest of the frame.

Consequences:

- A desired velocity set in `onUpdate` is in time for the character's step of the same frame.
- A velocity or force written in `onFixedUpdate` lands on exactly one physics step. A ship controller that writes the linear and angular velocity of a dynamic body (hover, yaw, thrust) belongs there.
- The camera reads the target's pose after physics.
- Do not step `PhysicsWorld` from `onFixedUpdate`.

### Pause

The world is paused while `Session::paused` is set, and while a cutscene that asks for it plays. `simulationPaused()` reports it.

- World behaviours and `scene->update` stop. Physics does not step.
- Session behaviours whose `tickWhilePaused()` returns true keep `onUpdate`, `onFixedUpdate` and `onLateUpdate`. Other session behaviours stop too.
- The fixed ticks are still counted and delivered while paused, to those session behaviours only.

### Scene loads

`Scene::load` attaches the new scene's behaviours to a pending `BehaviourSystem`. Only when the load succeeds are the old world behaviours cleared and the new ones committed. A failed load leaves the old world and its behaviours intact.

A load clears world behaviours only. Session scripts stay.

A session behaviour that loads a scene with `LoadMode::Single` calls `session.afterSceneLoad()` after a successful `loadScene`, and only then:

```cpp
if (m_session.scenes->loadScene("scene.json", mh::LoadMode::Single) && m_session.afterSceneLoad)
{
    m_session.afterSceneLoad();
}
```

`afterSceneLoad` removes the previous level script and starts the one the new scene names. It does not spawn a player, a floor or any node behaviour, and it does not clear the live `BehaviourSystem`.

On shutdown the game clears every behaviour before it tears down the scene and the UI, so no behaviour pointer outlives the node graph.

See `docs/scene-management.md` for several worlds at once and `docs/examples.md` for additive loads and UI.

## Input ownership

| Input | Owner |
|-------|--------|
| Device snapshot (keys, mouse, text, gamepads) | `BaseGame`, which polls SDL into `Input` (`SdlGamepads` for pads; the web player polls the browser's Gamepad API) |
| Named actions | `InputMap`, from `Content/input.json`. Edit them in Project Settings → Input. |
| UI pointer and text | `InputRouter`, over the registered canvases, front to back |
| `moveX` / `moveY` | `PlayerMotor`. These are gameplay actions: they go quiet while the UI has the pointer or the keyboard. |
| `pause` | `PauseMenu`, when `sessionScripts` in `project.json` lists it |
| F11 | `DevCommands`, when `sessionScripts` lists it. It reloads `scene.json` with `LoadMode::Single`. |
| Camera pose | `CameraFollow` when it resolves a live target. Otherwise the pose saved in the scene. |
| F1 (g-buffer view), Escape to quit when `quitOnEscape` | `BaseGame` |

### The pause menu

`PauseMenu` is session only and ticks while paused. Scene JSON cannot attach it.

It instantiates the prefab id `pause` (`ui/pause.json`). That document is the menu: a backdrop, the Paused title, Resume and Quit, with its text in `ui/fonts/DejaVuSans.ttf`.

New projects and Build Game include that file. If the catalog omits it, the player still loads `ui/pause.json` from the project or from the engine's `Content/`.

### Actions and the pointer

`click` is a gameplay action. Its pointer position is `InputRouter::pointer()`. `captured` is true when a modal canvas or a widget owns the cursor.

Cursor capture stays off unless something calls `Input::setRelativeCapture`.

### Gamepads

Bind pads in `input.json` and read the actions as for keys (`InputActionDesc::gamepad`; see `ARCHITECTURE.md`, Gamepads).

A behaviour that wants a pad itself reads the `Input*` of its create context:

| Call | Meaning |
|------|---------|
| `isGamepadDown(mh::GamepadButton::A)` | The button is held |
| `wasGamepadPressed(...)` | The button was pressed this frame |
| `gamepadAxisDeadzoned(mh::GamepadAxis::LeftX)` | An axis with the dead zone applied |
| `gamepadConnected(slot)` | A pad is in that slot |

These read any connected pad, or one slot when a slot 0..3 is passed.

Rumble is `input->rumble(low, high, seconds)`:

- The motors take 0..1 and the time is at most 10 s.
- A slot as the fourth argument picks one pad. Without it every pad rumbles.
- `0, 0` stops it.
- It is sent after the frame, on the desktop and in the browser. A pad with no motors ignores it.

Modal canvases take the d-pad, the left stick, A, the arrow keys and Return for their selection (`Canvas::processNavigation`). `canvas.setNavigationSelected(widget)` puts the selection where a menu wants it to start.

### Mouse wheel

`Input::mouseWheelY()` is the wheel for this frame. Positive is away from the user. A full notch on Windows is about 1, and a partial notch stays fractional. `mouseWheelX()` is the horizontal tilt, positive to the right.

Events in the same frame add up. The next frame is 0.

The wheel is not an `input.json` binding. A session behaviour reads `session.device`. A world behaviour reads the `Input*` from its `BehaviourCreateContext`. The UI does not take the value.

## Video

See `docs/video.md` for the format.

- **A full-screen cutscene** is `session->cutscene->play("videos/intro.mpg", options, [](bool skipped) { ... })` (`Cutscene.h`). It pauses the world. It is skipped by the `skip` action, Escape, Return, Space, a click, or the A, B or Start buttons. What is pressed while it plays does not reach the game's actions.
- **A screen in the scene** is a `VideoPlayer` on the node (`asVideoPlayer()`): `play`, `pause`, `stop`, `seek`, `finished`, `setClip`.
- **A UI video widget** is reached with `dynamic_cast<mh::ui::VideoWidget*>` and its `stream()`.

A session behaviour that opens a menu on a key should leave that key alone while `session->cutscene->playing()`: the key may be skipping the cutscene.

## Camera screens

A mesh that shows what another camera sees is a `CameraScreen` on the node (`asCameraScreen()`): `setCamera`, `setSize`, `setEvery`, `setWhenVisible`, and `texture()` for the picture. See `docs/camera-screen.md`.

## Text in the player's language

Include `MostlyHarmless/Localization.h` (see `ARCHITECTURE.md`, Localization).

- `mh::tr("hud.title")` gives the text of a key in the current language.
- `mh::tr("hud.score", {{"n", std::to_string(score)}})` fills a `{n}` in the string.
- A label that should follow the language takes `label->setTextKey("hud.title")` instead of `setText`.
- A text built every frame can be set every frame, or set again when `mh::localization().serial()` changes.
- `mh::localization().setLanguage(code)` switches the whole game. `languages()` lists the codes and names for a menu.

The engine does not keep the player's choice. A game that offers a choice saves it and calls `setLanguage` at start.

## The game window

A behaviour changes the window while the game runs through `session->window` (`Window.h`): `setResolution`, `setFullscreen`, `fullscreen`, `windowedWidth`, `windowedHeight`, `desktopSize`.

- `session->window` is null in the editor's play mode.
- Both setters return false on web.
- Full screen is borderless at the desktop's resolution. A size set while in full screen is the one the window comes back to.

`mh::savePlayerWindow(width, height, fullscreen)` (`Config.h`) keeps the choice for the next start. It writes those three values into `engine.json` and leaves the rest of the file. Nothing calls it automatically: a settings menu does, after `setResolution` or `setFullscreen`. It returns false when the size is not positive or the file cannot be written.

## Saved games

`mh::save` (`SaveData.h`) keeps what a game wants to find at its next run: named slots of text, JSON as a rule.

```cpp
mh::save::write("slot1", state.dump());
std::string text;
if (mh::save::read("slot1", text)) { /* parse it */ }
```

- `write`, `read`, `exists`, `remove` and `list` work on slots; a slot's name is 1 to 64 letters, digits, `-` and `_`.
- On a desktop a slot is the file `<slot>.sav` in a folder of the user's, named after the project's executable (`%APPDATA%\<game>\saves` on Windows). The file is written beside the old one and then put in its place.
- In a browser a slot is an entry of the page's `localStorage`, so a web game saves with the same calls.
- `setGameName` gives the folder another name, and `setFolder` another place.

`guide(topic="saves")` has the places on each platform and the limits of a browser.

## Fields, the registry and scene JSON

### Registering a type

A type is registered with a `BehaviourDesc`:

| Member | Meaning |
|--------|---------|
| `typeId` | The id written in scene JSON |
| `displayName` | The name the editor shows |
| `create` | The factory: `Behaviour* (*)(const BehaviourCreateContext&)`. It may return null. |
| `fields`, `fieldCount` | An array of `FieldDesc` |
| `sessionOnly` | True for a type that only `addSessionFromRegistry` may create |

All registration happens inside `registerGameBehaviours()` in the project's `RegisterGameBehaviours.cpp`. An editor reload clears the registry and calls that function again, so a type registered anywhere else is lost.

`ui::setStartupActionBinder` can also be called from `registerGameBehaviours()`. The player runs that binder before the startup scene, so the `onClick` ids of the startup scene's UI document already exist.

### Fields

A `FieldDesc` exposes one value of a behaviour to the editor and to the scene file.

| Member | Meaning |
|--------|---------|
| `name` | The JSON key and the Inspector label |
| `kind` | `FieldKind::Bool`, `Int`, `Float`, `String`, `Vec3` or `Enum` |
| `getFloat` / `setFloat`, `getBool` / `setBool`, `getInt` / `setInt`, `getString` / `setString`, `getVec3` / `setVec3` | The pair of functions for the field's kind. The others stay null. |
| `minValue`, `maxValue`, `hasRange` | An optional range |
| `enumNames`, `enumCount` | The names of an `Enum` field |

### Scene JSON

A node lists its behaviours by type, with their fields beside the type:

```json
"behaviours": [{ "type": "PlayerMotor", "walkSpeed": 4.0 }]
```

- An unknown type is kept on the node and written back on save. So is a known type whose factory fails.
- Extra JSON keys on a known type are preserved (`Behaviour::sourceJson`). Saving merges the current field values into the original entry.

### Behaviours in the editor

The Inspector has a Behaviours panel to add, remove and edit the fields of a node's behaviours. Remove sits on the header of each behaviour row and stays visible when the row is collapsed.

Create → Behaviour opens a submenu when two or more types are registered.

No behaviour callback runs in the editor (`BehaviourSystem::setEditOnly`). A behaviour there holds its fields and is saved. `onEnable`, `onStart`, `onWorldReady`, `onDisable`, `onDestroy` and the update callbacks run only in the game, so what they do to the scene is never saved into the scene file.

Through MCP, see `guide(topic="behaviours")`.

## Add a behaviour

1. In the editor, Behaviours → New… writes `<project>/Behaviours/YourBehaviour.h` and `.cpp`. It also inserts the class before the markers in that folder's `sources.cmake` and `RegisterGameBehaviours.cpp`.
2. Subclass `mh::Behaviour`. Resolve any `NodeObject` you need in `onStart`, for example the character with `asCharacterController`.
3. The type is registered inside `registerGameBehaviours()`. Add a `FieldDesc` there for each value the editor and the scene file should see.
4. Behaviours → Reload configures and builds the project's behaviour solution, then loads the new library. It does not run CMake on the engine tree.
5. Attach the behaviour to a node, in the Inspector or in the scene JSON.

### New projects

A new project copies `PauseMenu` from `Content/Behaviours` when that sample is present, writes that id into `sessionScripts` in `project.json`, and writes `Behaviours/CMakeLists.txt`. `DevCommands` stays in the sample project and is not copied.

File > New Project, Open Project and Open Recent close the editor and start it again on that folder, so the behaviour list is always the library of the project on disk. The new process waits until the previous one has exited, and then listens on the same MCP port.

## Build the game

File > Build Game opens a window with one tab for the desktop system the editor runs on (Windows, Linux or Mac) and one for Web. `development` is the Debug player and `optimized` is the Release player. See `guide(topic="build")` for the settings.

### Windows

1. The build compiles the behaviour solution for the chosen config. If `build/lib/<Config>/MostlyHarmless.lib` is missing, it builds the `MostlyHarmless` target for that preset first.
2. It builds the engine's `Game` target.
3. It copies `GameBehaviours.dll` from `Behaviours/build/bin/<Config>` into `Build/Windows/`.

The build does not copy the `Behaviours/` sources. It replaces only `Build/Windows/`, and `Build/Web` stays. An engine DLL does not replace the copied behaviours library.

On Linux the package is `Build/Linux/<name>.x86_64` and on macOS `Build/Mac/<name>.app`.

### Web

The web build saves `project.json` and writes `<project>/Build/Web/`. It does not write `Build/Windows` and it does not delete the rest of `Build/`.

- The page is an Emscripten player of the open project.
- It shows the game in a frame of the `graphics.window` size, under a strip that says "made with" and the engine logo. A smaller browser window shows the frame smaller.
- Behaviours are linked into the wasm. There is no `GameBehaviours.dll` on web.
- `development` and `optimized` change the wasm optimization and how the content travels.
- An optimized page carries its program deflated (`index.wasm.z`) and inflates it itself.

### Files a package leaves out

Every package leaves out:

- backup copies (any file with `.bak` in its name)
- the file named `startup`
- what is in the project's `docs/` folder, except the JSON data files directly in it

An optimized package, Windows or web, also leaves out the files that nothing names. A file goes in when:

- a scene of the project's scene list names it, by path or by library id, directly or through a prefab, a UI document, a puppet or a font. The mesh id of one piece of a model imported in pieces names that piece's mesh file;
- `project.json` names it outside its library; or
- a string in the sources of `Behaviours/` names it.

A file whose name the code builds at run time is not seen. List it, or its folder ending in `/`, in `build.keep`. `Build/left-out-files.txt` says what was left out.

### Optimized packages

- **Content in one file.** The content travels in `content.mhpack`, with its JSON documents in binary and its entries deflated where that saves a tenth or more. A development package keeps loose files in text.
- **A pack per scene.** With `build.packPerScene`, the package also has one pack per scene (`scene-<name>.mhpack`) with the files only that scene names. A web page fetches each one when its scene first loads.
- **Loose files on Windows.** The executable and the DLLs, `engine.json`, `build.json`, the licence texts and `docs/` stay loose beside the pack. The shaders, sound and video are inside it.
- **A loose file wins** over the pack's entry of the same path.
- **One executable on Windows.** The project's behaviours are compiled into the executable (`Game/Standalone`), so the package carries no `GameBehaviours.dll` and does not reload behaviours. When that executable cannot be built, the package falls back to the player and the DLL, and the log says why.
- **Debug features are off.** The window title is compiled into the executable, and an optimized game ignores `debugGBuffer`, the debug keys and `--debug-port`.

### Reading project files from game code

Game code that opens a project file itself, with the standard library, only sees loose files. `mh::files` (`Files.h`) reads loose files and packs alike. Use it for every project file a behaviour reads.

### `engine.json` in a package

A package's `engine.json` holds what the person who plays may change. The build writes it from the project's graphics settings:

| Key | Meaning |
|-----|---------|
| `renderer` | Vulkan or OpenGL. Both sets of shaders are in the package. |
| `window.width`, `window.height` | The window size |
| `window.fullscreen` | Whether the window fills the screen |

In a packaged game this file wins over the project.

## Remote debugger

A game started with `--debug-port 1314` listens on `127.0.0.1` only. A packaged game stays silent without the flag. The port is one game's alone: a second game started on it does not listen, and its log says "Debug port: port 1314 is in use by another program".

The editor panel is View → Remote debugger. Play on the menu bar starts `Game.exe` from the editor's config with `--debug-port` and the open project, and then the panel connects. If a game is already listening, Play only connects. Stop closes the game that Play started.

The panel can:

- pause the game and step one frame;
- read the log ring and the F12 stat block;
- list, in its Frame section, the GPU passes in order, the Vulkan time bars (geometry plus transparent, shadows, lighting, bloom, and post), and the draw counts. OpenGL leaves those times at 0;
- switch the game view with G-buffer and Overdraw, the same way F1 and F2 do.

While the panel is connected, the Hierarchy and the Inspector show the running game: the node tree, active, position, rotation in degrees, scale, the kind of each object on the node, and the live `FieldDesc` values. The viewport keeps drawing the open scene, and Save writes that scene.

### Reload behaviours

Reload behaviours on that panel loads a private copy of the project's `GameBehaviours.dll` from `Behaviours/build/bin/<Config>`. If that file is missing, it uses the DLL beside the executable. It does not compile and it takes no path.

Behaviours → Reload in the editor compiles the project's behaviour solution first.

Running behaviours are destroyed and created again. `onDestroy` runs, `onStart` runs, and runtime state starts over.

### Replay

Replay records a device tape in memory: keys, mouse, wheel and text, one snapshot per frame, up to 3600 frames. It writes no file and takes no path.

- Record and Play reload the startup scene and take one step of 1/60 s per frame.
- Play ignores the real device.
- Physics uses one thread for the tape.
- The first taped frame does not release a key that was already held.

A replay is not a memory checkpoint. Particles, audio, GPU times, and a behaviour that reads the wall clock or its own random stream can still diverge.

### The `input` and `screenshot` commands

The same socket accepts `input` and `screenshot`. It takes one client: the remote debugger holds the connection until it disconnects.

**`input`** replaces the next device sample, at the point where replay copies the device. The reply returns immediately with `applied` set to `next_frame`.

| Field | Meaning |
|-------|---------|
| `down` | SDL scancode names, the same strings as `input.json`. Keys and buttons absent from the command are up for that frame, so the real keyboard and mouse stay out of it. |
| `x`, `y` | The cursor. When missing, the cursor stays. |
| `dx`, `dy` | Relative motion. Default 0. |
| `wheel` | Vertical, positive away from the user. Default 0. |
| Buttons | `left`, `right` and `middle` |
| `text` | That frame's UTF-8 text, at most 1024 bytes |

- An unknown name returns `bad_key` or `bad_button` and does not arm the sample.
- While Replay Play runs, the command returns `replay_playing`.
- Several commands before the sample keep the last one.
- A press is an edge against the previous injected sample, when that sample also came from `input`. The first command, and any command that skips a sample, treats every listed key or button as a press.
- The command still applies while the debug pause is on. Pause menus and modal canvases keep their own rules.
- Relative capture stays as the behaviour left it.

**`screenshot`** writes a PNG of the frame about to be presented, UI included. It replies after that present with `path`, `width` and `height`.

- A relative path stays inside the project. An absolute path is used as given. The path ends in `.png`.
- OpenGL reads the back buffer before the swap. Vulkan copies the swapchain image after the UI. WebGPU on the desktop reads its final target back and encodes it to sRGB, as the browser shows it.
- A renderer that cannot capture returns `screenshot_unsupported`.

To capture the result of an input, send `input`, wait for the reply, and then send `screenshot`. That PNG has already sampled the injected device.

The MCP tool `capture_viewport` captures the editor view, not the game.

## Rules of the library boundary

Behaviours are allocated in `GameBehaviours.dll` (`new` inside the factories registered by `registerGameBehaviours`) and destroyed inside `MostlyHarmless.dll` (`BehaviourSystem::clear` and the removal of dead behaviours).

A game programmer must respect these rules:

- **One C runtime on both sides.** Both modules must use the same shared CRT (`/MD` on MSVC, in Debug and in Release). The behaviour solution the editor writes does this. Do not change the runtime library of the behaviours target.
- **Destroy before unregistering.** `BehaviourRegistry::clear` drops every type. Live behaviour objects must already be destroyed, because their factories and field functions belong to the module that registered them. The editor and the game do this on a reload.
- **Register only in `registerGameBehaviours()`.** A reload clears the registry and calls it again.
- **Do not link the library.** Neither the game nor the editor links `GameBehaviours.dll`. Its only export is `registerGameBehaviours()`.
- **No state across a reload.** A reload destroys and creates every running behaviour again. Keep nothing in the library that must survive one.
- **No callbacks in the editor.** Do not rely on `onStart` or `onEnable` to prepare a scene for editing.
