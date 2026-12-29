# Debugging

This file covers the game's log and crash files, running the game from MCP, the Remote debugger panel, and the commands of the game's debug port (`input`, `screenshot` and the others).

## Game log

The game opens `game.log` next to the executable, in append mode. Each start adds a start line. The file receives the same lines as the console.

The editor, the tests and the bench do not open it.

The game also keeps the last 256 log lines in memory, in a ring that the debug port reads.

### Crashes

If the process closes because of an unhandled exception and no debugger is attached, it leaves `crash.txt` and `game.dmp` in that folder and shows a dialog with those names. A new crash replaces those two files.

`crash.txt` holds:

- the exception code and its address,
- whether it was a read or a write, and the pointer,
- the registers Rip, Rsp, Rcx, Rdx, R8 and R9,
- 32 stack addresses with module and offset.

`game.dmp` is a small dump.

### GPU hangs

If the graphics card stops answering, or a wait on the GPU goes past 5 s, the process shows a dialog and closes. The dialog and `game.log` name the call and the code.

## Run the game from MCP

| Tool | What it does |
| --- | --- |
| `play_game` | Does what the Play button does: starts `Game.exe` with `--debug-port` on the open project and connects the editor to it. |
| `get_game_state` | Says whether the game is `connected`. `status` is the text of the panel and says why a start failed. |
| `game_command(command)` | Sends the game one command of the debug port over the editor's connection and returns its answer in `response`. |
| `stop_game` | Closes the game the editor started. |

`play_game` runs the project as it is on disk, so save first with `save_scene`. Starting takes a few seconds: call `get_game_state` until `connected` is true.

### Live preview

`play_game(livePreview=true)` turns live preview on: from then on each `save_scene` makes the running game load that scene again from its file. Change the scene with the tools, save, and the change is on the game's window a moment later, where the person at the computer can see it and try it.

- The scene starts over each time: behaviours run `onStart` again and what the game had moved goes back to where the file puts it.
- What is reloaded is the scene that was saved. Saving another scene than the one the game shows makes the game show that one.
- `{"type": "reload_scene"}` through `game_command` does one reload by hand, of the scene the game shows; `"scene": "level2.json"` names another. A `scene` that is not a string answers `bad_scene`.
- The game answers the command at once and then loads the scene, and answers nothing else until it is loaded. The editor waits for it without stopping: `get_game_state` has `loading` true meanwhile. A `game_command` sent then waits for the game up to its `timeoutMs` and, if the scene is still loading, answers `game_loading`; the connection stays. A save made meanwhile is reloaded when the game is back.
- A changed behaviour needs `reload_behaviours` as before. The project's prefabs and library are read again with the scene: a prefab changed since the game started, and one made since, are in the reloaded scene.
- View → Live preview and the Remote debugger panel have the same switch, and the panel a Reload scene button.

Examples of `game_command`:

- `{"type": "screenshot", "path": "shots/a.png"}`
- `{"type": "log", "after": 0}`
- `{"type": "input", ...}`
- `pause`, `step`, `set_field`

The command types are `ping`, `stats`, `log`, `frame`, `set_frame`, `list_nodes`, `behaviours`, `set_node`, `set_field`, `pause`, `resume`, `step`, `input`, `screenshot`, `language`, `cutscene`, `video`, `ragdoll`, `replay`, `reload_behaviours` and `reload_scene`.

`game_command` waits for the answer up to `timeoutMs` (3000 by default; from 100 to 30000). The editor is stopped while it waits. A game that does not answer in that time is busy: the command answers `debug_timeout` and the connection stays. The editor then waits for the game without stopping, as after a `reload_scene`: `get_game_state` has `loading` true, and a command sent meanwhile answers `game_loading`. The command that was not answered may still run when the game is back; its answer is not returned. The game's own port waits 7 s for its game to take a command and then gives the command up: with a longer `timeoutMs` the answer is `debug_timeout` all the same, the game is waited for in the same way, and that command does not run. A `reload_scene` that got `debug_timeout` is carried out either way: by the game when it gets to it, or told again by the editor once the game answers. With no game connected it answers `game_not_connected`.

## The debug port

### Ports

- The editor listens on `127.0.0.1` on its MCP port (1313 by default).
- The game listens on another port, and only if it started with `--debug-port`. The panel uses 1314.

The gate is the flag. A Release build with `--debug-port` also listens. A Debug build without the flag does not listen.

### One client

The game takes a single client. The Remote debugger panel holds the connection. An agent talks through it with `game_command`, or connects on its own when the panel lets go of it.

### Commands on the same socket

Besides the commands of the panel, the socket accepts `input`, `screenshot`, `language` (see `guide(topic="localization")`), and `cutscene` and `video` (see `guide(topic="video")`).

The debug port does not run code.

## Remote debugger panel

View → Remote debugger connects to the game's port.

### Play and Stop

- The Play button of the toolbar starts the `Game.exe` of the same build configuration as the editor, with `--debug-port` and the folder of the open project. The panel connects by itself.
- If the game already listens, Play only connects.
- Stop closes the game that the button started.

### What the panel does

- Pause the game and advance one frame.
- Read the log ring and the F12 block.

The Frame section lists the GPU passes in order, the Vulkan time bars (geometry plus transparents, shadows, lighting, bloom and post) and the draw counts. In OpenGL the times stay at 0.

G-buffer and Overdraw change the game's view, the same as F1 and F2.

### Hierarchy and inspector

While connected, the hierarchy and the inspector show the scene that is running: the tree, active, position, rotation in degrees, scale, the type of each object of the node, and the `FieldDesc` fields.

The viewport keeps drawing the open scene. Saving writes that scene, not the game's.

### Reload scene and live preview

Reload scene makes the game read the scene it shows again from its file and start it over, with the project's prefabs and library read again too. With Live preview ticked, the editor asks for it each time the scene is saved.

While the game loads the scene the panel shows `Reloading` and asks it nothing; it goes on when the game answers again. A reload asked for meanwhile, by the button or by a save, is kept, the last one asked for, and the game is told when it answers again.

### A game that does not answer

Four times a second the panel asks the game for what it shows: the stats, the log, the frame, the tape and the nodes, one request after the other, and none of them stops the editor for its answer. A game that has not answered for 750 ms for a reason of its own, such as loading its next scene from a behaviour, stays connected. The panel shows `Waiting for the game to answer`, asks it nothing more, and goes on when the game answers again, with what it answered late shown too.

- Meanwhile the buttons that ask the game, the inspector's fields and the Frame and Replay sections are greyed: nothing is asked of a game that is not answering. Reload scene is not: the game is told once it answers.
- `get_game_state` has `loading` true meanwhile. A scene saved with live preview on is reloaded when the game is back, also when that save was what the game did not answer.
- With a game that answers every request late, the editor keeps running: the panel goes between waiting and connected, and shows what the game says as it comes.
- What the user does in the panel waits for its answer: a button or a field up to 750 ms, Reload scene up to 3 s and Reload behaviours up to 8 s.
- If the game's process ends, the panel says that the game closed the connection.
- Disconnect in the panel lets go of a game that does not come back.
- A game that takes the connection and does not answer the first question is still starting: that connection is not kept. In the 20 s after Play the panel tries again by itself; later, press Connect in the panel.

### Reload behaviours

Reload behaviours in the panel loads into the game a private copy of the project's `GameBehaviours.dll`, from `Behaviours/build/bin/<Config>`. If that one is not there, it uses the one next to the executable. It does not compile and does not accept a path.

Behaviours → Reload in the editor compiles the project's solution first.

The command destroys the behaviours and creates them again: `onDestroy` runs, `onStart` runs, and the runtime state starts over.

### Replay

The Replay section records the device tape in memory: keys, mouse, wheel and text, one frame at a time, up to 3600 frames.

- Record and Play reload the startup scene and use a step of 1/60 s per frame.
- Play ignores the real device.
- During the tape, physics runs on a single thread.
- It is not a snapshot of memory. Particles, audio, GPU times, and a behaviour that uses the wall clock or its own randomness may not match.
- The first frame does not release a key that was already held.
- It does not write a file and does not accept a path.

## The `input` command

`input` replaces the device for the next sample, at the same point as the replay. The answer comes back at once and carries `applied` set to `next_frame`.

```json
{"type":"input","down":["W","Left Shift"],"mouse":{"x":12,"y":40,"dx":1.5,"dy":-0.25,"buttons":["left"],"wheel":1,"wheelX":0},"text":"a"}
```

### Fields

| Field | Meaning |
| --- | --- |
| `down` | Keys held in that frame. SDL scancode names, the same as in `input.json`. |
| `mouse.x`, `mouse.y` | Window pixels, origin at the top left. If missing, the cursor stays where it was. |
| `mouse.dx`, `mouse.dy` | The delta of that frame. 0 if missing. |
| `mouse.buttons` | `left`, `right`, `middle`. |
| `mouse.wheel` | The Y axis, positive away from the user. |
| `mouse.wheelX` | The sideways axis. |
| `text` | The UTF-8 text of that frame, up to 1024 bytes. |
| `gamepad` | A gamepad in slot 0. |

What is not in the lists is released in that frame: the real keyboard and mouse do not come in. Without `down`, `mouse` and `text`, the frame arrives empty.

### Gamepad

```json
{"gamepad":{"buttons":["a","dpdown"],"axes":{"leftx":0.6,"righttrigger":1}}}
```

The names are those of `input.json` (see `guide(topic="input")`). Sticks go from -1 to 1 with up positive. Triggers go from 0 to 1. Unknown names answer `bad_gamepad_button` and `bad_gamepad_axis`.

### Errors

| Error | Cause |
| --- | --- |
| `bad_key` | Unknown key name. |
| `bad_button` | Unknown mouse button. |
| `bad_value` | A field of another type. |
| `replay_playing` | The replay is in Play. |

With `bad_key`, `bad_button` and `bad_value` the sample is not built.

### When the sample runs

- If several `input` commands arrive before the sample, the last one stays.
- The sample runs in the next `beforeInputEvaluate`, also with the debugger's pause on.
- The game's pause and a modal canvas follow their own rules: an injected W with the menu open does not move the camera.
- The command leaves relative mouse capture as the behaviour left it.

### Pressed edges

The edges `wasPressed` and `wasMousePressed` are computed against the previous `input` when that sample was also an `input`.

The first command, and any command that does not fall on the sample right after the previous one, treats every key or button in `down` as an edge.

Holding W means repeating the command on consecutive frames: the first one presses, and the following ones only stay down.

## The `screenshot` command

`screenshot` writes a PNG of the frame that is about to be presented, UI included, and answers after that present with `path`, `width` and `height`.

### Path

- `path` ends in `.png`.
- A relative path is resolved inside the project. If it leaves the project the answer is `path_outside_project`.
- An absolute path is used as given.

### How each renderer captures

- OpenGL reads the back buffer before the swap.
- Vulkan copies the swapchain image after drawing the UI.
- WebGPU on desktop reads its final target and encodes it to sRGB, as the browser shows it.

### Errors

| Error | Cause |
| --- | --- |
| `path_required` | No path. The capture is not armed. |
| `path_not_png` | The path does not end in `.png`. The capture is not armed. |
| `path_outside_project` | A relative path leaves the project. |
| `screenshot_unsupported` | The renderer cannot capture. |
| `screenshot_pending` | A second request while the first is still open. |
| `screenshot_failed` | The read came back empty. |
| `write_failed` | The file cannot be written. |

### See the effect of an input

1. Send the `input`.
2. Wait for the ok.
3. Send `screenshot`. That PNG has already sampled that `input`.

`capture_viewport` is a different thing: it captures the editor's 3D view.
