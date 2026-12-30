# Testing

This file covers the four automatic test programs of the engine: `EngineTests`, which checks that the engine is correct, `AgentTests`, which checks what the editor's agent panel is built on, `EditorTests`, which checks the editor's own pieces that need neither its window nor the engine, and `Bench`, which builds scenes in code, measures them and checks them against a bar. It says what each one covers, how to run it and what it writes.

## EngineTests

`EngineTests` is one executable built from `Engine/tests/EngineTests.cpp`. It links the engine DLL and reads its test files from `Engine/tests/data`. It checks results only. It measures no times.

### Run it

- Run the executable with no arguments, or run `ctest` in the build folder: the test is registered there as `EngineTests`.
- When every check passes it prints `EngineTests passed` and exits with 0.
- When a check fails it prints the failed checks and their count, and exits with 1.

### What it covers

| Area | What is checked |
| --- | --- |
| Math and nodes | Matrices, quaternions, look-at, world transforms of nodes, the event bus. |
| Physics reports and compounds | Contacts told with their speed and impulse, to a collider and to a compound, and a character as the other side; compounds made of boxes and hulls, found by a ray part by part, parts taken away; the world's capacity and the project's `maxBodies`. |
| Destructibles | What holds what and how many steps from the ground, damage by distance, what comes down, the events and who is blamed, the one body and its parts, blocks from the pieces of a kit drawn as copies, a mesh cut into blocks with its surface kept, the scene file; the warning before a collapse, chunks that fall and tell what they hit with what impulse, a character under one, the limit of moving chunks, light chunks on their own layer, chunks that lie as one static body, copies and runs of the cut mesh that follow their chunk; the pieces of two destructibles drawn as one list for each kind of piece, what is written to the GPU when nothing moves, the camera moves, a piece goes, a node moves and a chunk falls, and the same on a renderer without the clip program and on one without compute; the face a plane leaves in a solid (a box, a solid with a corner inwards, hollows left open and a solid inside one, a box with no lid, a solid that ends at the plane, a ring of corners on the plane in two hundred places), a sheet in the same mesh as a solid, rooms in a row and on a grid whose sides are in one line, a step at the height of the cut, three lines in a row too short to count, a solid far from the origin, a box all inside a solid, an open box with a bolt in it, a thin wall in a cell wider than it, a model with a floor at the height of a cut, the pieces of ten blocks of a model of 96 000 triangles, a mesh broken into pieces that hold what it held, each closed, with all of its surface, in a box as well, and a mesh that is no solid; the faces on the cuts of a cut mesh, which show when the block across goes, and the pieces of a block; the rubble's places (runs of one shape, a shape's own oldest piece giving way, runs in a row drawn as one list, another shape's run taken over with one record that empties it, 400 shapes that take runs from one another without the list of what waits growing, and rubble that casts no shadow), what the GPU is told of a piece that begins, the lists drawn and when a shadow map may keep them, the map of the ground taken through a compound four metres thick, its second height under a roof, a map that is not baked again for a box inside it, the level ground of a scene with no map, the map of the ground taken through a compound, shapes shared by what breaks, a chunk that breaks up when it lands fast enough, on the ground or on its own building; the effects of a break and of an impact, taken from their pools where it happened and given back in time, the scene file that keeps them, an effect's sound started again the second time the same copy comes out of its pool, the effect of a group that comes off begun in a blast that breaks eight blocks, effects given back when their destructible goes, and a scene read into another that starts its rubble again. The rubble's floors under a roof that does not break, in a place whose cells are over a metre wide, of planks with a gap between them and of blocks piled a quarter of a metre over one another; the floor of a block that leans, under its top face; and a chunk that comes to rest again, which a state taken meanwhile does not have as falling. |
| Camera and culling | Frustum, reverse-Z, a camera that draws to its far plane, orthographic cameras and sprite order, temporal jitter, depth prepass, occlusion, stencil. |
| Lights and shadows | Selection of the lights of a frame, shadow slots, directional cascades, the shadow atlas, light shafts. |
| Sky, fog and post-process | Sky and sky images, fog, reactive fog and its fluid, lens passes, colour grade, half-resolution pass, decals. |
| Materials and styles | Opacity, dissolve, fresnel shaders, vertex colours, Soft toon and Watercolor settings, pixel presentation. |
| Meshes and skin | The mesh draw plan, GPU vertex packing, mesh instances, skin deform, skin compaction, bounds of skinned draws, texture codec. |
| Animation | Animator clips, graphs and level of detail, motion poses, spring bones, tail animators, cloth and rope. |
| Characters with expressions | Expression rigs, their deformers, clips and voice, puppet assets, layers, shapes and wrap. |
| Particles | Colliders, prefabs and sub-emitters, curves, forces, ribbons, rings, the emitter tree, render modes, materials, noise and trails, the Effekseer importer. |
| Physics | Collision layers, interpolation, the fixed step, joints, vehicles, vehicles tied by a joint with their centres of mass apart and moved in the middle of play, rag dolls, planar bodies, one-way platforms, overlap of moving bodies. |
| Swarm and liquids | The swarm map, swarm rag doll rigs and meshes, navigation areas of the swarm, liquid ground, the shore of a liquid surface, what moves over a floor of many triangles. A wall thinner than a cell of the swarm's map, under no middle of one: with the navigation's floor the way goes round it, and no way beside it points at it. |
| Navigation and dungeons | Navigation, avoidance, the navigation mesh and its links, the dungeon builder (rooms, tiles, caves, missions, doors, pieces, learned levels, floors, populate), the city builder. |
| 2D | `world2d` scenes, tilemap grids, large tile maps in parts, terrains, animated tiles, tiles laid another way in their cell, maps of several layers, a layer's name and a layer that is not drawn, slopes (their shapes as a cell lays them, the collider's outline with a rise as one face, a ball let go down a long rise in the physics world, a slope laid, turned over and taken away after the body was made, a box moved over rises, slabs and ceilings without it, one two tiles wide, one pushed at an upright side from a map anywhere in the world, upright or too steep faces inside a cell met slow and fast by boxes of several widths, and the meshes of a map changed a tile at a time against those of a map made anew from the same cells), tile collision (boxes, a body in the physics world, the boxes of a large map in pieces, a body sliding over the pieces' edges, a map that grows into pieces, the pieces cooked when a tile changes, a collider made of a mesh in pieces, a box moved without it), sprite clips, a sprite's pivot and the events of its clips, sprite effects, filled sprites. |
| UI | Sliders, tweens, clipping, text shaping with HarfBuzz, modal documents, toggle groups, UI colour effects, localized widgets, anchors against a parent and layouts. |
| Input | The input map, gamepads, gamepad navigation of the UI, the mouse wheel. |
| Scenes and projects | Project scenes, session scripts, the splash screen, async and additive loading, scene pools, prefab pools, linked prefab instances and their overrides, an instance of a prefab whose tile map layers are named the older way, the lifetime of behaviours and nodes. |
| Files | The content pack, packs per scene, pack sections, the log ring and the log file, engine configuration, window resolution, saved games. |
| Sound and video | The choice of a Sound clip, sources created during async loads, PCM streams, video streams, the video player. |
| Localization | Text lookup and locale files. |
| Renderer | The clear of the WebGPU renderer, when the build has it. |

### Other modes

An environment variable makes `EngineTests` do one job and exit, without running the checks.

| Variable | What it does |
| --- | --- |
| `MH_TEST_ONLY=video` | Runs the video and PCM stream checks alone. |
| `MH_TEST_ONLY=vehicles` | Runs the vehicle checks alone. |
| `MH_TEST_ONLY=destruction` | Runs the checks of destructibles and rubble alone. |
| `MH_TEST_ONLY=swarm` | Runs the checks of the swarm's map and of the navigation alone. |
| `MH_TEST_ONLY=tail` | Runs the tail animator, wind and chain skinning checks alone. |
| `MH_PACK_FOLDER=<folder>` | Packs that folder in place, as a built game is packed: the files go into `<folder>/content.mhpack` and are removed from the folder. Use it on a copy of a project. `MH_PACK_TEXT` keeps JSON as text, `MH_PACK_RAW` turns compression off, `MH_PACK_SCENES` writes a pack per scene, `MH_PACK_WEB` packs as the web build does. |
| `MH_DEFLATE_FILE=<file>` | Writes `<file>.z`, deflated as the web build deflates `index.wasm`. |
| `MH_VIRTUAL_COOK=<mesh file>` | Cooks the virtualized form of a mesh beside it (`<file>.mhvmesh`), as the editor's Virtualized geometry does, and prints its triangles, clusters and pages. |
| `MH_VIRTUAL_BALL="<file> <passes>"` | Writes the bumpy ball of the tests as a mesh file of 20 × 4^passes triangles (7 passes, 327 680 triangles, by default): a dense mesh to try virtualized geometry with in a project. `Content/Content/dense_rock.mhmesh` of the repository is that ball at 6 passes, and `dense_rock.mhvmesh` its cook. |
| `MH_PIECES_DUMP="seed width height rooms emptyWeight"` | Prints a level made of the road pieces of the tests. |
| `MH_CAVE_DUMP="seed width height rooms fill smooth tunnel"` | Prints a cave level. |
| `MH_LEARN_DUMP="seed width height rooms"` | Prints a level learned from the example of the tests. |

## AgentTests

`AgentTests` is one executable built from `Editor/tests/AgentTests.cpp` and what it checks of the agent panel (`docs/agent-panel.md`): `AgentProcess`, `AgentClient` and `AgentSettings`. It links neither the editor nor the engine, opens no window and needs no agent installed: the same program, started again by the tests, plays the agent on the other side of the pipes and answers by a script. The panel's windows are checked by `EditorTests`.

### Run it

- Run the executable with no arguments, or run `ctest` in the build folder: the test is registered there as `AgentTests`.
- When every check passes it prints `AgentTests passed` and exits with 0.
- When a check fails it prints the line of each failed check and their count, and exits with 1.
- It makes and removes the folder `mh-agent-tests` in the temporary folder.

### What it covers

| Area | What is checked |
| --- | --- |
| The user's agents | A line of arguments split and joined back (blanks, quotes, an empty one, the backslashes of a path); variables a line each; the agents the editor knows; the settings written and read back; a file that is not well formed, of which the rest is taken; a chosen agent that is gone; a name no other agent has; an agent given another name (the blanks round it, an empty one, another agent's, the chosen one); and the settings of two editors merged: what each added, changed and took out, an agent of the same name added by both, and the chosen one. |
| Starting a program | A program that is not there and a folder that is not there; what is written comes back and the error stream is its own; the end of the input makes the program leave, with its exit code; thirteen arguments (spaces, quotes, backslashes, an empty one, signs a shell reads, letters outside ASCII) reach the program as they are, with its folder and its variables; a program that does not leave is ended and the read that waited ends with it; a name alone found in `PATH`. On Windows also a name without its ending, a batch file found by its name with nine arguments through `cmd.exe`, and the three kinds of argument a batch file is refused. |
| A conversation | The greeting and the session; the agent's name; options (a choice, a choice in groups, one that depends on another, a switch, a kind left out) and commands told before the session's id; a turn whose pieces make one message and a second message; a prompt refused while one runs and an empty one. A message that begins with `/` goes with no note before it. |
| Tools and permissions | A tool with its place in a file, its arguments and the diff that came with the question; a choice that is not offered; leave given, and the tool's result and the plan changed in place; leave refused; a second turn's own plan. |
| Cancelling | While the agent waits for leave (it is told the turn was cancelled and answered that the question was) and while a tool runs (what the agent tells of the tool afterwards is taken); a question left open at the end of a turn and one asked with no turn running. |
| What the agent is started with | Its folder, the session's folder, its arguments, the client's name, version and what it says it can do; an MCP server given by its name alone and told by its full path, with its arguments and variables; lines that end with a carriage return; what the editor tells with a message, sent before the user's words and not shown. An MCP server given by its whole path starts with a `PATH` of the agent's own that does not have it. |
| What is not of the conversation | A line that is no message, an array, an update of an unknown kind, an update of another session, an unknown notification, an answer to nothing asked and a request the client does not offer; a notice and the session's use of its context; a message of three million letters on one line. |
| Turns that go wrong | An error in place of an answer, a turn ended at its limit, and the turn after them. |
| Options | Values that are not offered; a choice set, with the option that depended on it gone; a switch; an option the agent changes by itself; the agent's modes of the older kind as one option. |
| Ends | A program that ends in a turn (the code, its last line, and a new start with nothing kept); one that ends while a program it started holds its output open, and that program ended too; a stop that lets the agent leave by itself and ends what it started; a program that neither answers nor leaves; a client let go of while its program runs; another version of the protocol; a program that is no agent. |
| Signing in | The ways offered; one that is done in a terminal; a try that does not go through and one that does; an agent that wants a sign-in and offers no way. |
| Files with a message | A picture and another file given as links to an agent that said nothing of pictures, after the words; files with no words, and neither; a file that is not there, which stops the message; a picture given whole to an agent that takes them, with a link for the file that is none and for a picture too large; and the same program started again as an agent that takes none. |
| A conversation gone on with | A session of an earlier run brought back: what the agent tells again, the user's words among them, and the next message as part of it, shown once; a session the agent no longer has, with what it told before it gave up not kept and a new one opened with a notice; an agent that brings none back, which is not asked; one that wants a sign-in first and is asked for the same session after it; and such an agent with no session to go on with. An agent that names no message: what the editor told with a message left out, alone or in one piece with the words, two messages of the user's one after the other kept as two, and a file with the words before it. How a turn the agent could not take ended. |

### Other modes

The tests start the program again with one of these, to have something to talk to. They are of no use by hand.

| Argument | What the program does |
| --- | --- |
| `--agent <script>` | Plays an agent: `basic`, `crlf` (lines that end with a carriage return), `auth`, `auth-none`, `modes`, `images` (takes pictures), `keeps` (brings a session back), `keeps-auth` (the same, after a sign-in), `v2` (answers with version 2), `silent` (never answers, and stays when its input ends). |
| `--echo` | Writes back each line it reads and ends with code 7 when its input ends. |
| `--arguments ...` | Prints its arguments, its folder and the variable `MH_AGENT_TEST` as JSON. |
| `--say <text>` | Prints the text and ends with code 5. |
| `--sleep` | Waits a minute. |

## EditorTests

`EditorTests` is one executable built from `Editor/tests/EditorTests.cpp`. It checks the pieces of the editor that are files of their own and need neither the editor's window nor the engine: `AssetUse`, `ProjectFileMove`, `RemoteDebugLink`, `RemoteDebugView`, `AgentPanel`, `ProjectStart` and `LocalPort`. It links neither the editor nor the engine, opens no window and uses no GPU. The editor's other windows, which the `Editor` class draws, are not checked by it.

### Run it

- Run the executable with no arguments, or run `ctest` in the build folder: the test is registered there as `EditorTests`.
- When every check passes it prints `EditorTests passed` and exits with 0.
- When a check fails it prints the line of each failed check and their count, and exits with 1. An assertion of ImGui's fails the run the same way, in Debug and in Release, with its text.
- `EditorTests --pictures <folder>` also writes into that folder a PNG of each window as the tests drew it: the harness's own window, the agent panel with a conversation, with a `/` written in a low panel, with a question in a narrow panel and in a wider one, with a part of the conversation selected, with files that go with a message and the picture of one, with messages in the queue, with a kept conversation offered and gone on with, the Agents window, and the start window with its projects, with a project the editor did not take, with the fields of a new project, and with no project to offer.
- The agent panel is drawn against the simulated agent, which is `AgentTests` in the same folder: build that target too. Without it that part fails and says so.
- It makes and removes the folder `mh-editor-tests` in the temporary folder.

### What it covers

| Area | What is checked |
| --- | --- |
| Who uses a material | The nodes of a tree that name a material: on a mesh, in a list of materials, inside a component (a swarm's other models, a destructible's inside), under other nodes; what a linked instance of a prefab changed (one material, an entry of a list, a whole list, a component or a node added whole), and what a linked instance inside another changed; a node only named like the material, a behaviour's field and a change taken out, which do not count; and the library's meshes that name it, the one of a mesh that names none among them. |
| Who uses a mesh | The nodes of a tree that name a mesh: the one that draws it, a component that has it as its mesh (a collider, mesh instances, a swarm and its other models, written as ids and as components), under other nodes; a model in pieces found by the id of a piece; what a linked instance of a prefab changed (the mesh an object draws, a component's mesh, one of a swarm's models, the whole list of them, a component or a node added whole), and what a linked instance inside another changed; a node only named like the mesh, an object of another kind with that id, a material of that name, a behaviour's field and a change taken out, which do not count. |
| A file moved or renamed | In a project made in the temporary folder: what is refused, with nothing changed (the project's own files, a path outside it or in `Source`, `Build`, `Behaviours` or a hidden folder, a file that is not there, a folder, a place that is taken, another extension, a name that differs by its letters' case alone, a scene sent to another folder, a mesh whose virtualized form would land on a file); a picture renamed, with its compressed copies, and every JSON that named it naming it anew from the folder it named it from, with the rest of each file byte for byte as it was, the original in `Source`, a file that is no JSON and a built package untouched, and the behaviours' source that names it listed; the picture moved to another folder; a mesh with its virtualized form; a scene renamed in its folder, which the project's list of scenes follows; a JSON that writes the name with another escape, written again whole; a JSON that names itself; and a file nothing names. A puppet that names its atlas from the project's folder moved to another folder, and one that names it from its own refused; a font's name changed in its place and not where the same text is a widget's words or a key; a font named without its ending when a `.ttf` of that name is there too; a name read from the project's folder by a prefab that has a file of that path beside it, and beside itself by a UI document and by a scene's `document`; a compressed copy named by its own name; a place where another texture's copies are; a folder named `web` below the project's top; a name that ends in a full stop or a blank; and a move taken back, with everything as it was, when a JSON file cannot be written or a file that goes with it does not move. |
| The connection to a running game | Against a game's debug port played by a thread of the test: a connection made and each request given its own answer; the game's own error; a game busy for longer than a request waits, with which the connection stays, a request made meanwhile answers `game_loading` and is not sent, the wait stops the caller for no time, and the late answer is not read as the next request's; half an answer in time and the rest late; a game whose port says it is busy, whole and in two pieces, which is asked again whether it is there; the wait after a `reload_scene`; a game that goes away while it is waited for, and one that goes away with a request unanswered; a connection closed by the editor; a request that is posted and not waited for, its answer taken when it has come, one at a time, with a request made meanwhile given its own answer; a posted request that becomes a game not answering after the time a request waits; the late answer to a request, which is given; a request the game's port gives up before the caller does; a `reload_scene` the game takes late, after which it is loading and not back; a scene to read again that the game takes late, that its port gives up and is told again, that is asked for while the game loads another, and that the game refuses, at once and from the queue; a game that takes the connection and does not answer the first question, which is not stayed with; and a port nobody listens on. A reload that still waits when another is asked for and taken at once, which is not told after it. |
| What the Remote debugger asks | Against a game that answers what the panel asks: the nodes read at the connection; a round of the stats, the log, the frame, the tape and the nodes with no call that waits, and the next round a quarter of a second later; the behaviours of a node that is selected, those of another chosen before they came never shown, a field set, and the session's; no nodes asked for while the user holds a widget; a game that answers every request late, with which no frame is stopped, the panel says it waits and what the game answers is shown; the buttons, the nodes read again, a field, a node, the frame and the tape, none of which is asked of a game that is not answering nor takes any time, with the behaviours shown left as they are; the game quick again; and the game let go of. |
| The harness | A window, a button, a tick box, a field and the rows of a child found by what they were drawn with; a row cut by its child's edge and one of which nothing shows; a click, a tick, letters written and one taken back; and the frame's picture: a square drawn red, the colour behind the windows, the letters on a button, and the file written. |
| The agent panel | A first message that starts the agent, with the conversation drawn and the field, Send, the tick box and Stop agent in the window; a message written in the field and sent with Enter; a `/` written in a low panel, with the field and what is under it still in the window and the field where it was; a question with three answers in a panel 150 pixels wide, each answer in reach on a line of its own, and in one 230 wide, where two share a line; the answer given by pressing it; the round corners of the field and its button; the text of the conversation selected by a drag, backwards, across two pieces and a word by two presses, copied, and let go of; a file's name opened with the key held, on a Mac with the system's own, and not without it; files let go of over the panel and not beside it, chosen with the button, taken out by the cross and sent with the words; the picture shown with the pointer on a file's name, and what is said there of how the file goes; a picture pasted from the clipboard, and a text pasted as text; messages sent while the agent answers, which wait in the queue, are taken out by the cross, go one a turn once the turn is stopped, and come back to the field, before what was being written, when the agent's program ends; what the panel keeps, written and read back, the conversation kept once the user has spoken in it, offered when no agent runs, gone on with and forgotten, and a panel that was shown, shown again by the next run; and the Agents window: an agent another editor added to the file there when it is opened, a name written with blanks round it kept without them, with the chosen agent following it, and an agent added empty, which the file does not give back, still there after the window is closed and opened, after a second one is added, and in the file once it has its command. Also: a name of another machine, and one with a byte that is no letter, which are no names; the marks of bold taken out of a paragraph and two stars that are none left in; a picture as Windows keeps it in the clipboard, of the screen and see-through; a Copy of what is selected and no longer shows; a turn the agent could not take, after which what waited is back in the field; and a conversation asked for that the agent no longer has, with the message written for it back in the field and the one kept still kept. |
| The start window | In folders made in the temporary folder: a project's name and the folder it is kept in, with a `Content` folder known by what holds it; the projects of a folder by name, without one that has no scene, a hidden one, a plain folder and a file; what is offered, the recent projects first and each once however it is written, then the project beside the editor, then those beside each recent one, with the port of each and a port asked about once; with no recent project, those of the folder new projects are made in. The window drawn: all of what it is drawn to, a row for each project in order and the buttons; the filter by name and by folder; a row pressed, which asks the editor to open its folder, and one the editor does not take, with why; Open Project with no folder chosen and with one; the fields of a new project, beside the last project under a name no folder there has, a name written and Enter, one that cannot be made, no name, the folder chosen with the button, and Cancel; a project made meanwhile, there after Refresh; Quit; and with no project to offer, the fields there at once for the first project. Whether a port is taken, asked of the system: one a program listens on, and the same port let go. The port the MCP server listens on (`listenOnLocalPort`): a second listener refused and told why while it is held, a program that lets its address be used again refused too, and the port to be had again at once when it is let go with a client still there. |

### A window drawn with no window

`UiHarness` (`Editor/tests/UiHarness.h`) is what the tests of a window stand on. ImGui runs with nothing behind it: no window of the system, no renderer, no file of settings, and a clipboard of its own.

| What a test does | With |
| --- | --- |
| Says what is drawn each frame | `draw`, a function called between `ImGui::NewFrame` and `ImGui::Render`. |
| Draws frames, a sixtieth of a second apart | `frames(count)`. |
| Finds a widget or a window of the last frame | `find(label, window)`, `findAll` and `findWindow(name)`. An item has its label (what follows `##` left out), the window and the child it is in, its rectangle, and the part of its window that shows there: `inView()` says that all of it shows, `partlyInView()` that some does. |
| Plays the user's hand | `moveMouse`, `click(item)` or `click(point)`, `doubleClick(point)`, `drag(from, to)`, `type(text)` and `press(key)`, which go through ImGui's queue of events and draw the frames it needs to take them. `press(key, held)` and `click(point, held)` hold `ImGuiMod_Ctrl`, `ImGuiMod_Shift` or `ImGuiMod_Super` meanwhile, and `asMac(true)` makes the interface take the keys as it does on a Mac. |
| Reads what a Copy left | `clipboard()`. |
| Looks at the frame | `picture()`, the frame as RGBA with rows from the top, and `savePicture(file)`, a PNG. |

- ImGui is compiled into the test program a second time, with `Editor/tests/TestImConfig.h`: it tells the harness of every item it lays out, and its assertions end the run as a failure.
- A widget of which nothing shows is laid out with no label, so it is not found. A widget that tells no label at all, such as a line of text, is not found either: check what is beside it.
- The picture is made in memory from the triangles ImGui draws. The interface's own font is the only texture: a picture drawn through any other texture comes out as a white rectangle.
- A window whose code is in the `Editor` class cannot be drawn here. A piece of it that is taken out into a file with no engine and no editor in it can.

## Bench

`Bench` is the benchmark program (`Bench/`). It opens a 1920×1080 window with vsync off, builds each test scene in code, and reports times, counts and pass or fail. It needs no art assets.

Each test is launched by name. `Bench` is not part of `ctest`.

Time bars are meant for a Release build. A Debug build runs the tests, and its times mean nothing.

`Bench` prints `pass` or `fail` for a test, and `ok` or `no` for each check with the check's name, for example `frame`.

### Run it

Run it from the folder of the executable (`bin/Bench` in the build folder):

```
Bench list
Bench T0
Bench vulkan T0 T1
Bench gl T1
Bench webgpu T23
Bench shown T12
Bench C2 C3 C5 C7 T7 T11
Bench all
```

| Argument | Meaning |
| --- | --- |
| `list`, `help`, `-h`, `--help` | Prints the usage and every test with one line about it. No argument does the same. |
| `vulkan` | Uses the Vulkan renderer. This is the default. |
| `gl` or `opengl` | Uses the OpenGL renderer. |
| `webgpu` | Uses the WebGPU renderer. |
| `shown` | Shows the window. Without it the window is hidden. |
| `all` | Runs every test except `C1` and `T10`. |
| a test id | Runs that test. Upper and lower case are the same. |

The exit code is 0 when every test asked for passes, 1 when a test fails or the renderer cannot open, and 2 for an unknown test id.

### How a timed test measures

- A timed test runs 60 warm-up frames and then 300 measured frames with a frame time of 1/60 s.
- It keeps the median and the 99th percentile. The bar applies to the median. The 99th percentile is only reported.
- The frame time is the wall time from `beginFrame` to the end of `present`. The time of `Scene::update` is measured apart.
- The time of the first warm-up frame is stored as `coldWallMs`. It holds the cold compilation of pipelines and is never compared with a bar.

GPU times depend on the renderer:

- **Vulkan** takes them from timestamps.
- **WebGPU** takes them from timestamps too, as the sum of its render passes. Compute passes (swarm, liquid) are in no bucket. A browser rounds each time to 0.1 ms. An adapter without `timestamp-query` leaves them at 0. On the CPU side, the record time goes from `beginFrame` to the end of `endFrame`, the fence time is 0 and the present time is the copy to the canvas, in a browser only.
- **OpenGL** leaves them at 0, and a GPU bar is not required on it.

On Vulkan and WebGPU a GPU time of 0 fails a GPU bar.

### What it writes

Each test writes `bench-<backend>-<id>.json` next to the executable. `<backend>` is `vulkan`, `opengl` or `webgpu`, or `cpu` for a test that needs no renderer when no renderer is open.

| Key | Meaning |
| --- | --- |
| `id` | The test id. |
| `pass` | True when every check passed. |
| `renderer` | The backend name, or empty. |
| `medianWallMs` | The median of the main measurement, when the test has one. |
| `checks` | A list of `{ "name", "pass", "detail" }`. The detail holds the measured numbers. |
| `p99WallMs`, `medianGpuMs`, `p99GpuMs`, `medianRecordMs`, `medianUpdateMs`, `coldWallMs` | Times of a timed run. |
| `medianDraws`, `medianOpaque`, `maxSkinOverflows`, `gpuMeasured` | Draw calls, opaque draws, skinned draws that found no room for their palette, and whether a GPU time was read. |

A test adds keys of its own, for example `median2000Ms` in `T7` or `format1Ms` in `T11`.

`T1` and `T2` compare backends. A Vulkan run looks for the OpenGL report of the same test, and a run on another backend looks for the Vulkan report. When that report is already in the folder, the test fails if the two medians differ by more than 15 %. When that file is missing the check passes and says so.

### Environment variables

These apply to every test that opens a renderer:

| Variable | Effect |
| --- | --- |
| `MH_BENCH_AA=taa` | Uses TAA. Any other value uses SMAA. Unset, the bench measures SMAA. |
| `MH_BENCH_RENDER_SCALE=<0.5 to 1>` | Sets the render scale. Unset, the scene is drawn at full size. |
| `MH_BENCH_LOD_BIAS=<0.25 to 4>` | Sets the bias of the level of detail (`Lod.h`). |
| `MH_BENCH_LOD_ANIMATION=<metres>,<metres>` | Turns the level of detail of animation on, with its two distances. |
| `MH_BENCH_DOF=<pixels>` | Adds depth of field to the camera of the scene, with that widest blur, focused 10 m away with 2 m either side sharp. |
| `MH_BENCH_DUMP=<folder>` | Tests that capture a picture save it there as raw RGBA. |

These are engine variables, useful to compare runs:

| Variable | Effect |
| --- | --- |
| `MH_JOB_THREADS=0` | Runs the whole frame on one thread. Another number sets how many threads the job pool has. |
| `MH_JOB_SPREAD_ALL=1` | Sends every job to the pool, even small ones. |
| `MH_PIPELINE_CACHE=off` | Does not read or write the pipeline cache of Vulkan. Another value is the path of the cache file. |

These belong to single tests:

| Variable | Tests | Effect |
| --- | --- | --- |
| `MH_BENCH_SWARM_VIEW=x,y,z,pitch,yaw` | `T24`, `T26`, `T27`, `T29`, `T32`, `T36` | Moves the camera. |
| `MH_BENCH_SWARM_SECONDS=<seconds>` | `T24` | Changes the simulated time. With less than about 25 s the wall check fails, because the agents have had no time to cross. |
| `MH_BENCH_SWARM_COUNT=<agents>` | `T26` | Fewer agents (64 at least), to look at them one by one. |
| `MH_BENCH_SWARM_SHADOW=1` | `T26` | Adds a sun that casts shadows and a floor, and reports the shadow draws. `MH_BENCH_SUN_PITCH=<degrees>` tilts that sun (50 by default). |
| `MH_BENCH_SWARM_NOCAST=1` | `T26` | The swarm casts no shadows. |
| `MH_BENCH_SWARM_YAW=<degrees>` | `T26` | Turns the model of the agents (90 by default). |
| `MH_BENCH_SWARM_STILL=<metres>` | `T26` | Agents beyond that distance do not walk. |
| `MH_BENCH_SWARM_LOOK=<metres>` | `T26` | Puts the camera that far in front of one agent. |
| `MH_BENCH_LIQUID_SECONDS=<seconds>` | `T27` | Changes how long the test waits for the liquid to settle. |
| `MH_BENCH_LIQUID_STYLE=toon` | `T27`, `T29` | Draws the liquid in the Toon style. |
| `MH_BENCH_LIQUID_NOBUOY=1` | `T28` | Turns buoyancy off. |
| `MH_BENCH_DOLL_COUNT=<agents>` | `T32` | Fewer agents (64 at least). The checks expect the default 3000. |
| `MH_BENCH_DOLL_LOOK=1`, `MH_BENCH_DOLL_HIGH=1` | `T32` | Print details of moving rag dolls and of rag dolls high in the air. |
| `MH_BENCH_SAND=liquid` | `T36` | Runs the same scene as a liquid, to compare. The repose angle and carried load checks are then skipped. |
| `MH_BENCH_SAND_ANGLE=<degrees>`, `MH_BENCH_SAND_COHESION=<value>` | `T36` | Set the friction angle and the cohesion of the sand. |

## Bench tests

"Frame under 16.7 ms" means the median frame time of the measured run. A test marked **CPU** opens no renderer.

Tests that compute on the GPU (`T23` to `T29`, `T32`, `T33`, `T36`, `T43` to `T52`, `T54`, `T56`) pass with a note on a backend that cannot compute, for example OpenGL below 4.3. `T19` and `T21` pass with a note on WebGPU, which has no shaders for those styles.

### Correctness

| Id | What it checks | Pass bar |
| --- | --- | --- |
| `C1` | Image parity between OpenGL and Vulkan. | Not implemented: no backend pair can read back the albedo and the normal, so the test always fails. `all` leaves it out. |
| `C2` | **CPU.** The two `.mhmesh` vertex formats. | A mesh written in format 1 and in format 2 loads from both files with the same hash of positions, normals and UVs. A file with an index out of range is rejected. |
| `C3` | **CPU.** Parallel loading of 32 meshes. | Eight threads give the same hash as one thread, mesh by mesh. |
| `C4` | The skin palette ring. | `kMaxSkinDraws` is at least 1500. With 256 and with 1500 skinned characters, every one is drawn and none finds the ring full. |
| `C5` | **CPU.** The test character and `poseSkin`. | `poseSkin` builds the bind pose and the pose of the clip. Deformed with `deformSkinnedMesh`, a vertex with weight moves and a vertex with no weight stays. |
| `C6` | Round trip of a scene file through `Scene::save` and `Scene::load`, without the editor. | The scene kind (`world2d`), physics off, the `uiFile` and an unknown behaviour with its field come back. |
| `C7` | **CPU.** Shadow slots (`assignShadowCubeSlots`). | One sun that casts takes 1 slot, not 16. A sun that does not cast takes none. With 17 lights that cast, the 17th gets no slot. Video memory is not measured. |

### Rendering

| Id | Scene | Pass bar |
| --- | --- | --- |
| `T0` | A camera and one directional light with no shadow. | GPU under 3 ms. CPU record time under 1 ms. |
| `T1` | One sun with three cascades and 100 different opaque meshes. | Frame under 8 ms. Within 15 % of the other backend. |
| `T2` | 32 lights, 17 of them asking for a shadow, and 500 meshes. | 16 shadow cubes are given and the 17th light gets none. Frame under 16.7 ms. Within 15 % of the other backend. |
| `T9` | 1000 different meshes and one sun. | Frame under 16.7 ms. |
| `T10` | 10 000 copies of one mesh, as 10 000 nodes. | Report only. It is slow, and `all` leaves it out. |
| `T31` | The 10 000 copies of `T10` in one `MeshInstances`, first still and then with the node moving every frame. | Frame under 16.7 ms in both runs. |
| `T16` | A sun and 31 small point lights (range 2.5 m) over 500 meshes. | Frame under 16.7 ms. |
| `T20` | A sun and 511 small point lights over 500 meshes: the limit of 512 lights in a frame. | The scene has 512 lights. Frame under 16.7 ms. |
| `T21` | A quad lit only by the 40th light of the frame, in the Watercolor comic and Default styles. | The quad is clearly brighter with that light than without it. |
| `T22` | `Content/LightTest.json` of the repository: a hall with 508 lights and three cameras. | Frame under 16.7 ms from each camera. The test passes with a note when the file is not there. |
| `T19` | A cutout material on a quad whose texture is half transparent, in the `default`, `toon`, `comic` and `comic_no_normal` styles. | The transparent half shows the background and the opaque half is drawn. |
| `T35` | Two boxes, one painted red at its vertices, under each of the eight visual styles. | The painted box is drawn red and the plain one is not. |
| `T18` | A reactive fog box of 16 × 16 m that covers most of the screen, with a sun with shadows and four point lights. | The fog adds less than 1 ms to the frame. |

### Characters and animation

| Id | Scene | Pass bar |
| --- | --- | --- |
| `T3` | One character with 128 bones and a sun with shadows. | Frame under 16.7 ms. The GPU time with 128 bones is under twice the time with 64 bones, where GPU times are read. |
| `T12` | 1500 animated characters of about 4900 triangles and 48 bones, 7.3 million triangles, no shadows. | Every character is posed: 1500 opaque draws or more and no palette left out. Frame under 16.7 ms. The update time of the animators is reported. |
| `T15` | **CPU.** 1500 skinned meshes of 64 bones: `Scene::update` and `Scene::draw` into a renderer that does nothing. | One frame makes 1500 draws and 1500 × 64 skin matrices. The time is reported. |

### Scene, physics, 2D and UI

| Id | Scene | Pass bar |
| --- | --- | --- |
| `T4` | A tilemap of 4096 cells and 50 sprites with an effect. | Fewer than 200 draw calls and at least 8192 triangles, so the tilemap is not a draw per cell. GPU under 3 ms. |
| `T5` | 200 widgets, 20 of them text labels. | UI update under 1 ms. |
| `T6` | Ten emitters full of particles, then five of them colliding with a floor. | Without collision, GPU under 4 ms. With collision, `Scene::update` under 2 ms. |
| `T7` | **CPU.** 500 dynamic boxes and a character capsule on a floor. | Physics step under 2 ms. 2000 boxes are reported only. |
| `T8` | The second load of `Content/scene.json` of the repository, with shaders warm. | The load takes under 100 ms on the main thread. The cold first frame is reported only. |
| `T13` | **CPU.** 20 000 mesh nodes, 32 lights and 1000 sprites: `Scene::update` and `Scene::draw` with no GPU. | Report only. |
| `T14` | **CPU.** 5000 static colliders and 200 dynamic boxes: `Scene::update`. | Report only. |
| `T17` | **CPU.** A reactive fog box of 12 × 12 m with four bodies moving through it: one simulation step at 96 and at 256 cells. | Report only. |
| `T30` | A `.mpg` (`Engine/tests/data/flash.mpg`) on a material and in the UI. | The texture is 64 × 48. The picture is white on the first frame, black at half a second and white again after a seek to 1 s, on the mesh and in the UI. |

### Mesh loading

| Id | What it does | Pass bar |
| --- | --- | --- |
| `T11` | **CPU.** Writes 3777 different `.mhmesh` files, each in format 1 and format 2, into a temporary folder and loads them. | Every file loads. Format 2 on one thread takes under half the time of format 1. Format 2 on eight threads takes under half the time of one thread. The hashes agree across the three runs. The speed of the first read, in MB/s, is reported only. |

`T11` measures reading and unpacking into memory. The upload to the GPU is not part of it.

### GPU compute, swarm and rag dolls

| Id | Scene | Pass bar |
| --- | --- | --- |
| `T23` | The compute layer of a backend: 50 176 points fall, bounce and are drawn as instanced boxes (`compute_test.comp`). | The buffers and the program are created. At least 20 readbacks arrive. Point 0 matches the same sum on the CPU within 1 cm. The atomic counter says every point is at rest. One frame is drawn with the count given by the caller and one with the count in an indirect buffer. More than 20 000 pixels are covered by the boxes in a capture. Frame under 16.7 ms. |
| `T24` | A `Swarm` of 50 000 agents walks to a goal behind a closed wall 4 m high, with a kinematic capsule of 3 m radius in its way. | After 60 simulated seconds all 50 000 are alive; none is broken, outside the box, under the floor, inside the wall or inside the capsule; at least 2500 have crossed the wall. An explosion throws agents away from its centre and kills some, and three seconds later they have landed. Frame under 16.7 ms. |
| `T25` | The game side of the swarm: 50 000 agents with all 32 queries and 16 zones in use. | The counts are exact (alive, a zone over the whole map, a zone over half of it holding 40 to 60 %). At least 20 queries find an agent and none finds one outside its radius. An explosion of 6 m kills more than 100 and nobody outside it. A shot kills only the agent it reports, and a shot in the air misses. A cone kills more than 20, all inside it. The places of the dead come back and a spawner fills exactly those. Killing everyone counts 50 000 deaths. Frame under 16.7 ms. |
| `T26` | The swarm drawn: 50 000 characters with a skeleton (144 triangles, 12 bones), 16 walk poses and 16 death poses. | Each agent is drawn once, split into near and far, in the number of draws the test expects (the draw count is not checked on WebGPU). The levels of detail nest: with shadow, whole mesh, walking, still. The dead are still drawn while they lie. With the camera turned away none is drawn, and with a short draw distance only the near ones. Frame under 16.7 ms. |
| `T32` | Rag dolls of the swarm: an explosion kills a crowd beside a wall, out of 3000 agents and 2048 rag dolls. | No rag doll is in use before a death. More than 200 die and each dead agent gets a rag doll. In the air none is broken or torn, under the floor or inside the wall, and they are thrown up and away from the explosion. They are drawn in rigid pieces, every piece of every rag doll in view. On the ground they lie still. After the corpse time they are gone. The rag dolls of agents killed beside the wall end neither inside it nor more than 1.5 m above where they died. With a pool of 64 rag dolls, no more than 64 are in use and none is broken. Agents that reach a target play their attack clip and damage it. |
| `T33` | States of swarm agents defined by the game (cold, fire, tar). | Slowed agents move at 10 to 40 % of their speed and recover after 4 s. Burning agents show particles, die of the fire, and nobody else dies. New agents take the places of the burnt. A tar zone slows those inside it and keeps the state on them. A contagious state spreads and a plain one does not. A state tints the agents it is on. Agents damage a target they reach, and stop to attack it. |

### Liquids and sand

| Id | Scene | Pass bar |
| --- | --- | --- |
| `T27` | A liquid dam break: a block of 2.8 × 1.2 × 7.4 m (more than 90 000 particles) in a box of 8 × 6 × 8 m with a low wall, a kinematic capsule, a drain and an emitter. | The particle count is kept. None is under the floor, inside the wall, outside the box or inside the capsule. More than 5 % cross the wall and more than half stay behind it. At 20 s the mean speed is under 0.5 m/s. A drain open for 2 s takes more than 500 particles. An emitter at 600 a second adds 580 to 620 in one second. At 6 s more than 4 % of the picture has the colour of the liquid. Frame under 16.7 ms, simulation and surface included. |
| `T28` | The liquid read back on the CPU: a pool with walls and two dynamic boxes of 40 cm, one with a third of the density of water and one with three times that. | The report comes back from the GPU. Its volume is within 12 % of the volume of the particles. Its level is within 15 cm of the highest particle. The fill is near 1 at the bottom and 0 in the air, with no liquid outside the box. A box twice as high as the liquid reports a fill of 0.4 to 0.6. The current in the still pool is under 0.3 m/s. The light box floats by the surface (centre from 15 cm below to 30 cm above the level beside it) and the heavy one rests on the bottom. Frame under 16.7 ms. |
| `T29` | A surface with waves: a lake of 20 × 20 m (cells of 20 cm) with the bottom at 1.5 m, an island, a kinematic capsule that wades 8 m, a light dynamic box and a splash. | Before anything moves the water is flat. The body leaves a wake of more than 2 cm and no wave passes the maximum. The island is dry, there is no water outside the rectangle and the depth read is 1.5 m. More than 10 % of the picture has the colour of the water. Twenty seconds later the wave is under a quarter of what it was. The box floats with its centre near the level. The splash raises a ring of more than 1 cm. Frame under 16.7 ms. |
| `T36` | Sand (a granular `LiquidVolume`): a column of 1.2 × 1.8 × 1.2 m falls into a heap, a blade pushes the heap, and a bucket scoops part of it and tips it into the bed of a truck. | More than 7000 particles are poured and the count is kept to the end. The heap stands (top above 0.35 m) and is at rest at 6.5 s, and still stands five seconds later. The sand casts a shadow. The blade moves the centre of the heap more than 1 m and leaves almost nothing behind it. The bucket lifts more than 300 particles, and more than half of them end in the bed with none through its floor. A cone of sand has a slope from 12 degrees under to 8 degrees over the friction angle asked for. A load carried 2.5 m in a cart keeps more than nine tenths of its particles. Frame under 16.7 ms. |

### Particles in the picture

These tests draw still particles and tell the pictures apart. They have no time bar.

| Id | Scene | Pass bar |
| --- | --- | --- |
| `T37` | One particle card with emission, dissolve with an edge, and the blend between two frames of a sheet. | Emission 4 raises the mean of the covered pixels. A dissolve threshold of 0.5 cuts the card and leaves pixels of the edge colour, and a threshold of 1 leaves none. With everything off the picture is the first one. A sheet of two frames, half way, is symmetric only with the blend on. |
| `T38` | Soft particles: a card 0.2 m in front of a wall, off the centre, at full and at half resolution. | With a fade distance of 0.1 the card is whole. With 0.4 it is as with a camera fade at half. With 4 a tenth of it is left. With the wall 60 m away, a distance of 4 changes nothing. A camera fade of 4 to 6 at 5 m leaves half, and one of 1 to 2 leaves it whole. |
| `T39` | A ribbon through three still particles, with their cards off. | A strip is drawn where there was nothing. It passes through the three in the order they were born. With three times the width it covers more than twice as much. With the ends at zero width it covers a quarter to three quarters of that. |
| `T40` | A second texture over a still card, large (half-resolution pass) and small (full resolution). | The mask leaves half the card, and at half strength leaves that half at half. A negative scale leaves the other half. With scroll the edge moves within a second. Blend paints the right half green. Add brightens, subtract darkens, multiply cuts like the mask, and distortion shifts the picture. Off, the picture is the first one. |
| `T41` | A ring in place of the card, large (half resolution) and small (full resolution). | The middle pixel is free. With an inner radius of 0.9 it covers less. With an arc of 180 degrees it covers half, all on one side. With a flat texture and the outer edge at zero the hole is still there. The colour of the inner edge shows. Laid flat (Horizontal Billboard), the camera sees it edge on. |
| `T42` | An emitter tree: an emitter that draws nothing holds two particles, one to each side, and the emitter under it, fed by them, draws a card on each. | Without the link the card is born at the node, in the middle. With the link there are cards on both sides and none in the middle, two sources and two particles. With the inherited colour set to always, the white cards take the green of the emitter above. |
| `T43` | A swarm jam: agents keep coming to a wall 1.5 m tall with two gaps of 1 m, one of them on their way, once without a `patience` and once with one of 3 s. | Without a patience nobody goes over the wall. With it agents go through both gaps, at least 50 go over the wall, and more get past in the same time. From 30 s to 70 s every ten seconds see agents through both gaps and over the wall, and under 10 % of the agents seen short of the wall walk away from it. |
| `T44` | Virtualized geometry: eight bumpy balls of 327 680 triangles each (two near, six far, one half behind a post drawn the usual way), cooked into clusters, drawn from them and then drawn whole as meshes. `MH_BENCH_VIRTUAL_PASSES=8` makes each ball 1 310 720 triangles; `MH_BENCH_SWARM_VIEW` moves the camera; `MH_VIRTUAL_SPLIT=0` leaves every cluster to compute. | The clusters taken are under a quarter of those there are and within the list. The picture differs from the meshes drawn whole by a mean under 1.5 of 255, with under 2 % of the balls' pixels far apart. Both costs are reported. On a renderer that does not draw virtualized geometry it passes with a note. |
| `T45` | Virtualized geometry that casts a shadow and moves: two bumpy balls of 81 920 triangles over a floor, lit by a sun from the camera's side. Shot casting, not casting, and as whole meshes; then, under temporal anti-aliasing, one ball slides 1.5 m in 30 frames and is shot as it arrives, as virtual geometry and as a mesh. `MH_BENCH_VIRTUAL_PASSES=7` makes each ball 327 680 triangles; `MH_BENCH_T45_SMAA=1` keeps the session's anti-aliasing; `MH_BENCH_T45_TWO_SIDED=1` gives the balls' materials two sides, which takes the draws such a material has of its own (with `MH_VIRTUAL_SPLIT=1`, the rasterizer's motion vectors); `MH_VIRTUAL_MOTION=0` leaves the motion vectors out, and the last check then fails. | The shadow of the coarse form darkens the pixels the whole mesh's does, within a tenth, and the picture differs from the whole meshes' by a mean under 1.5 of 255. The sliding virtual ball is as near to the sliding mesh as the standing one is to the standing mesh: no more than one and a half times the pixels far apart. On a renderer that does not draw virtualized geometry it passes with a note. Then the same slide with a monitor in the picture that carries a `CameraScreen` of a second camera, which looks at where the ball arrives and draws a frame for the screen every frame: checks that under temporal anti-aliasing the virtual ball is still as near the mesh as when both stand, and that with the session's anti-aliasing the monitor shows the ball as it arrives within 3 of 255 of the ball standing there. |
| `T46` | Virtualized geometry behind other virtualized geometry: a ball of 327 680 triangles 7 m across, and sixteen smaller ones behind it from where the camera starts. Shot from there, then the camera steps 12 m aside between one frame and the next and that frame is shot; both against the same balls drawn whole as meshes. `MH_BENCH_T46_ROWS` sets how many rows of eight balls are behind (2); `MH_VIRTUAL_OCCLUSION=0` draws the hidden clusters, and the first check then fails; `MH_VIRTUAL_OCCLUSION=2` leaves the second phase out, and the third then fails. | More clusters are left out as hidden than are drawn. Each picture differs from the whole meshes' by a mean under 1.5 of 255, with under 2 % of the balls' pixels far apart, the one of the frame the camera steps aside included, where the balls take over 1 % of the picture. Both costs are reported. On a renderer that does not draw virtualized geometry it passes with a note. |
| `T47` | Virtualized geometry with what a mesh has: four bumpy balls of 81 920 triangles in a row, one with a material that cuts squares out of it, one 45 % dissolved in the Edge style with a coloured edge, one with a highlight and one with an outline. Shot as virtual geometry and as meshes with the same settings, and as meshes with none. Then the balls plain, their materials `gbuffer_toon`, under the Soft toon style, with the ink line and with none. `MH_VIRTUAL_SPLIT=0` leaves no rasterizer to draw the effects, and the four checks then fail. | With no effect the virtual balls are under 4 000 pixels far apart from the meshes. In each ball's quarter of the picture the effect changes over 500 pixels of the mesh, and the virtual ball with it is far apart from the mesh with it in under a quarter as many (a half for the first two on WebGPU, which draws a mesh's two sides, so the mesh shows its inside through the holes). The ink line changes over 1 500 pixels of the virtual balls. On a renderer that does not draw virtualized geometry it passes with a note. |
| `T48` | Virtualized geometry by the page: a bumpy ball of 327 680 triangles cooked, written to a file and opened from it twice, as two meshes 60 m apart, with 8 MB for their pages where one ball takes 21 whole. Seen from afar, then the first from near, then the second from near; each view is shot in its first frame and once no page has been read for 40 frames, against the same balls as meshes. `MH_BENCH_T48_MEMORY` sets the megabytes; `MH_BENCH_VIRTUAL_PASSES=8` makes the ball 1 310 720 triangles. | The pages stay in the file. Each settled picture differs from the meshes' by a mean under 1.5 of 255, and the first frame of a view is whole though coarser. From afar under an eighth of a ball is on the GPU; the pages never take more than the memory given; and going to the second ball lets go of pages of the first. On a renderer that does not draw virtualized geometry it passes with a note. |
| `T49` | Virtualized geometry under a tool: two meshes of 81 920 triangles drawn from their files; the file of one written again after `Scene::forgetVirtualMesh`, then removed. | Both drawn by clusters before; the same picture and pages on the GPU after the file is written again (under 2 % of the meshes' pixels far apart); the file can be removed under the open scene, its node is then drawn whole and the other mesh still by clusters, the picture as before. Passes with a note on a backend that does not draw virtualized geometry. |
| `T50` | Virtualized geometry by its tree of pages: a field of 32 x 32 bumpy balls of 327 680 triangles each, seen from low at one end, drawn from their clusters and then whole as meshes. `MH_BENCH_T50_SIDE=<n>` makes the field n x n; `MH_BENCH_VIRTUAL_PASSES` sets the balls' triangles; `MH_VIRTUAL_HIERARCHY=0` leaves the walk of the trees out, to time the same field with every cluster looked at; `MH_VIRTUAL_CANDIDATES=<n>` gives the walk's list room for n candidates, and the walk then culls the rest itself, with the same clusters drawn. The field is two parts of the walk. | Clusters drawn, within the visible list; the walk hands the cull at least what is drawn or hidden, and under an eighth of the clusters the balls in view have; the picture is the whole meshes' (mean under 3 of 255, under 2 % of the balls' pixels far apart). Reports the frame's time. Passes with a note on a backend that does not draw virtualized geometry. |
| `T51` | Virtualized geometry casting shadows by the hundred: 16 x 16 bumpy balls of 81 920 triangles in three sizes over a floor, lit in turn by a sun, a spot light and a point light that cast. Under each light the balls are drawn whole as meshes and then from their clusters, and the most draws a frame's shadow maps take is counted. `MH_BENCH_T51_SIDE=<n>` makes the grid n x n. | Under each light the coarse forms take no more draws than a floor and two parts at two levels of detail in each of six maps (30), and no more than the same balls as meshes; the picture, shadows and all, is the whole meshes' (mean under 3 of 255). Passes with a note on a backend that does not draw virtualized geometry. |
| `T52` | Virtualized geometry with vertex colours and a material of two sides: a bumpy ball of 81 920 triangles painted in stripes at its vertices, and three open bowls (the ball's lower part) turned to show their inside to the camera, one near, one far and one with a highlight and an outline. Shot as meshes and as virtual geometry, then with the bowls' material given one side, and then with a fourth bowl of a material that cuts squares out and has two sides. `MH_VIRTUAL_SPLIT=0` and `1` draw every cluster in compute and by the rasterizer (with `0` the effects check fails: the rasterizer draws them). | The stripes' red and green pixels are the mesh's within a tenth; so are the pixels of the bowls seen from inside; with one side under an eighth of them are left; the picture is the meshes' (mean under 1.5 of 255); the highlight and the outline change at least half the pixels they change on a mesh, and the picture with them is the meshes'; at least a quarter of the cut bowl's pixels are lit, and where the renderer lights a mesh's that way (Vulkan and OpenGL) they are the mesh's within a tenth and the picture is the meshes'. Passes with a note on a backend that does not draw virtualized geometry. |
| `T53` | The copies of a `MeshInstances` under the styles whose shaders take something more with each draw. Under Toon: a floor and a wall of 60 boxes of a Toon material under a point light, shot as loose meshes and then as the copies of one `MeshInstances`. Under Watercolor comic with the `watercolor` surface: 50 tiles with a texture of fine noise, shot loose with the texture as it is, loose with the surface's filter, and as copies with it. | The lamp lights over a twentieth of the picture; the copies' picture is the loose meshes' (mean under 0.25 of 255, under one pixel in 200 apart); the filter leaves under half the fine detail of the noise on the loose tiles, and the copies have no more than one and a half times theirs. Passes with a note where the filter does not flatten the noise. |
| `T54` | Water that mirrors, keeps its level and runs. A `LiquidSurface` before a red wall, shot with `reflection` at 0 and at 1. The same sheet under 1440 splashes in three seconds, then two seconds of rest. The sheet under a blue background, with and without its mirror. The sheet in a light colour under a sun that casts, in the open, under a roof, and under the roof with the sun's shadow strength at a half. The sheet at night under a point light, a slab standing in the water beside the light, with the sheet's `localLights` off and on, and then under a spot. A red wall before the far plane, 98 m away with planes of 0.1 and 100 m and 900 m away with a far plane of 1000 m, with the camera as it starts and drawing to its far plane, the lake's mirror off and on; and, drawing to its far plane, a green transparent pane that fills the view just before the far plane and then past it (106 m away, and 2000 m). Then a slab of liquid a cell and a half deep laid on a stone in a `LiquidVolume`, with `spread` at 0 and at 1, six seconds each. Then a tank 11 cells deep with a shelf beside it a cell under its surface, the same water over both, with `spread` at 0 and at 1. | With its mirror the lake is redder than green or blue where the wall's image falls, by 12 of 255 more than without; after the splashes the water far from them is within 2 cm of its level, and a splash a fifth of a cell wide lowers the water of the cell it falls in; beside the wall's image the lake is bluer with its mirror by 15 of 255, and nearer the camera, where the sky mirrored is over the top of the picture, by 8; under the roof the lake is under 85 % as bright as in the open, and with shadows of half strength it stands between the two; with its lamps taken together the lake is as bright behind the slab as on the open side, and taken one by one it is darker behind it by 15 of 255, under the point light and under the spot, unless the light casts no shadow; the far wall is the background as a camera starts and red, the same from its top to its foot, when the camera draws to its far plane, and the lake then mirrors it by 12 of 255; with `spread` under two fifths of the liquid that stays over the stone without it is left there, and over the shelf beside the tank at least two fifths of it stays. Passes with a note on a backend that cannot compute. With the camera drawing to its far plane the pane before the plane leaves the sky over 20 of 255 greener than red or blue, and the pane past it under 2. |
| `T55` | The air a lamp lights, the fog's shade and the lamps' light in the fog. A spot that points down in the dark and then a point light, each with its `shafts` at 0 and at 1, and with something in its light while it casts a shadow and while it does not. The same point light with the light shafts off and the fog's `lightGlow` at 0 and at 1, a black pane drawn with the transparent draws behind it, and the same lamp seen against the background with an Exponential fog. Then a fog with the light shafts off, a roof over half the view, with `shadow` at 0 and at 1: once with the sky's colour alone, once with the sun's glow alone, with black panes under the roof and in the open, one of them asked at half size. Then a lake under the same roof. | With `shafts` at 1 the air in the cone and round the point light is brighter by 6 of 255 and the air out of the light's reach is the same within 2; behind what stands in the light the air is under 70 % as bright when the light casts a shadow. The fog round the lamp does the same with `lightGlow`, shows over the pane, and is brighter by 6 of 255 against a background the fog leaves clear. Under the roof the fog is darker by 8 of 255 with its shadow, both for the sky's colour and for the glow, and in the open it is the same within 3; over the panes under the roof it is under 20 % as bright, and the lake under the roof is darker by 8 of 255. |
| `T56` | Virtualized geometry behind a mesh. Sixteen bumpy balls behind a wall drawn the usual way, with the scene's other meshes left out of the occlusion and then in it (`Scene::setVirtualGeometryMeshOcclusion`). The camera steps aside between one frame and the next; back behind the wall, the wall goes between one frame and the next. | With the meshes in the occlusion under a tenth of the clusters are drawn behind the wall and the picture is the same; the first picture from aside is the one of half a second later within 50 pixels and a two-hundredth of the balls'; the first picture without the wall is as far from the one of half a second later as it is with the meshes left out, within a half and 50 pixels. Passes with a note on a backend that does not draw virtualized geometry or cannot hand it the meshes' depths. |
| `T57` | A street of destructibles. 200 buildings in 20 rows of 10, each put together from 168 pieces of three kinds on eight storeys (33 600 blocks), read from a scene file. What a frame costs with nothing moving and with the camera moving every frame, against the same walk through a scene with no building; a thousand blasts that reach nothing and one that hurts a wall; and one building brought down by its twelve lowest pieces, shot before and after. | Every building is built and is one body; with the camera moving the pieces of all of them reach the renderer in fewer draws than there are buildings (26 with three cascades of shadow), with under 1 ms of update; the nearest building fills its part of the picture, lit, with sky over the roofs and in the street beside it; the blast that reaches nothing breaks nothing; the building is warned of, comes off in chunks within the limit, hits the ground and lies, its place in the picture left to the sky, and the other 199 stand whole. The times are reported. |
| `T58` | The inside of what breaks. A wall 4 by 3 and 0.8 thick, one solid mesh, cut into twelve blocks, with an inside material of another colour. Shot whole, with a block out of its middle, with that block's pieces drawn where it was, and with them pulled apart. | Whole, none of the picture is of the inside's colour; with the block out, the sides of the hole are (over 0.2 % of the picture) and less of the wall shows; the block breaks into 8 pieces that hold its 0.8 cubic metres; drawn in place they give the picture of the wall whole within 1 of 255, with none of the inside's colour; pulled apart they show more of it than the hole alone. |
| `T59` | A field of walls blown to rubble. 96 walls, each twelve panels of one kind that break into sixteen pieces, blown a row every four frames. Shot standing, with the pieces of the last row in the air, twelve seconds later, and forty frames after that. | The 1152 panels break into 18 432 pieces of 16 shapes, each with a place, none waiting, in under 400 draws; with the pieces in the air and once they lie over 1 % of the picture under the sky is of their inside's colour, and none of the sky; the two pictures differ; forty frames later the picture has not changed (under 0.05 of 255). On a renderer that does not compute nothing is left. The times are reported. |
| `T63` | Rubble and the ground it is given, with pieces put where each fault would show. Checks that 100 pieces thrown at level ground at 60 m/s in a frame of a tenth of a second, which ends each a metre under it, lie on it; that 300 pieces dropped on the two cells beside a wall come to rest as a heap some metres wide, and the picture does not change nine frames later; that on a hillside of 20 degrees, under a map whose cells are 2.5 m because the place is 640 m long, a row of pieces lies within a piece's height of the slope; and that pieces thrown along a floor under a roof, at a block as high as the roof that has nothing under it, stay on the floor and do not come out on top. |
| `T64` | A scene loaded on demand (`Scene::setOnDemandNodes`), on the renderer. Two boxes, each with a picture of its own, the second under the node the load was given. Checks that the frame shows the first box and nothing where the second is; that `bringMeshes` reads two files and the frame then shows both; that `releaseMeshes` lets go of two and the frame shows the first alone; and that six more rounds of bringing and letting go, with frames in between and with none, end with both drawn. Reports what the first `bringMeshes` took. |
| `T65` | The heap of rubble as ground (`rubbleSolid`). The post of `T60` in a scene whose file says its rubble is ground, with a box and a character at its foot. | No sheet while it stands. Once the pieces lie the mound stands in the physics world in sheets, a ray from above stops between 0.4 and 3 m up, the ray the map of the ground is baked with passes to the ground, fourteen metres away there is the ground alone, and with every piece at rest no sheet is made again; the mound's ground is no more than 0.3 m over the highest of its pieces in the picture, nor more than 0.6 m under it; the box and the character at the foot are each on whatever is under them, not in the mound; a box dropped over the top is stopped at the top and comes to rest on what is under it; a character walks across the mound, a metre and a quarter from its top, up to about the height the mound has there, never more than 12 cm into it, and down to the ground on the far side; with the rubble cleared no sheet is left and everything is on the ground again. On a renderer that does not compute there is no rubble. The cost of the scene's update in the frames that make sheets is reported. |
| `T68` | Rubble on the floors of what still stands (`rubbleFloors` in the scene's file). A slab of 6 m on four columns, blocks of a destructible, seen from the side level with its top. A hundred pieces are dropped on one half of it from above, and forty begin under the other half. Then the slab is broken. | The pieces dropped on the slab lie just over its top, and none of them on the ground under it; those that began under it lie on the ground, and none over the slab; and five seconds after the slab is broken, what lay on it is on the ground. |
| `T67` | A normal map in two channels (BC5) on the GPU. A wall lit from one side is drawn with a normal map of one normal leaning 37 degrees along the surface, one way and then the other, each given as an image, as BC7 blocks and as BC5 blocks. | The two leans light the wall differently; the BC5 copy, which has no blue, lights it as the image does both ways, and so does the BC7 copy. On a renderer that samples no compressed texture: that it is given none, and that the image read from the BC5 copy has its blue. |
| `T66` | A scene read on the load thread while the frames go on (`SceneManager::loadSceneAsync`). A level of twelve boxes with a picture each is asked for twelve times, each as the one before it is handed over and destroyed. Meanwhile the frame thread draws a wall with a new texture in every frame and lets go of the one before while its frame may still be in flight, every fourth time after waiting for the GPU. The scene on screen has a colour grade. Then a level whose file has its pictures and no nodes is asked for six times: the load thread makes its textures, fails, and lets go of them there. | The twelve levels are handed over with their twelve pictures; a frame at least was drawn for each, and every texture but the last was let go of; the six loads of the level that cannot be read are handed over as failed, with no scene; after every frame the renderer still holds the grade's table of the scene on screen; the wall then shows its last picture, and the first level handed over, drawn, shows its own. On WebGPU, which reads a scene on the frame thread only, that the first load says exactly that and no scene is handed over; on the other renderers a load that fails, for any reason, fails the case with what it said. The time the loads took and the frames drawn meanwhile are reported. |
| `T62` | A terrain painted and sculpted. Flat ground 64 m across whose four layers are plain colours, seen from straight above. Checks that it is all grass before any edit; that a disc of rock, one of dirt and one of snow show their layers, half a coat of dirt shows both it and the grass, the ground past the discs is as it was, and a mound raised 12 m has grass on top (a flat terrain has no blend by height) and rock round its flank (by its slope); that across the hard rim of a disc of snow the colour goes from grass to snow through no other layer; that under a material that is not a terrain's the painted places are of the colour of an unpainted one, and the paint shows again with the terrain's material; that with the edits cleared it is all grass again; and that a slab that is not the terrain's, grey in its vertex colour, shows grass under the terrain's material: its colour is no paint. Reports what a touch of the brush, the collider after a stroke and a frame while painting take on 257 samples a side. |
| `T61` | A camera on a screen. A monitor six metres from the camera carries a `CameraScreen` of a second camera a kilometre away, which sees a red box up and to the left of the middle of its view against a blue background, while the first camera's background is green. Checks that the screen is given a picture each frame and its material shows it; that in the shot the monitor is blue with the red box in its upper left quarter and what is round it green, with the default anti-aliasing and with temporal anti-aliasing; that the screen's camera draws in the screen's shape and the other in the window's; and reports what a frame takes with the screen drawing every frame, every fourth, and off. Also checks that a readback of the GPU asked for just before a frame drawn for the screen, with no other such frame for a long while after, comes back within 120 frames. |
| `T60` | Rubble that heaps. A post of 24 blocks, 0.4 m wide, in the middle of one cell of the rubble's map of the ground, broken at once with nothing to throw its 384 pieces. Shot from the side fifteen seconds later: what is red in the picture has to be under 3 m high and over 2 m wide (it comes to about 0.9 m by 5.7 m). A renderer that does not compute passes with nothing to heap. |
