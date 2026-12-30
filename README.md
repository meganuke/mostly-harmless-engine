<p align="center"><img src="docs/images/logo.png" alt="Mostly Harmless Engine" width="600"></p>

# Mostly Harmless Engine

A C++17 game engine with an editor, a player for Windows, Linux, macOS and the browser, and an MCP
server that lets an agent drive the editor. It has three render backends (OpenGL, Vulkan, WebGPU),
deferred rendering with several visual styles, Jolt physics, a JSON UI, and swarms and liquids
simulated on the GPU. Gameplay is written in C++ classes called behaviours.

## Status

The engine is in alpha: its API and its file formats still change. It is mature enough to ship a
game. Crimson Landing, made with it, is in review at Steam for a release in January 2027.

![Crimson Landing: the mothership, turrets and a swarm on a mining planet](docs/images/crimson-landing.jpg)

*Crimson Landing, a hover-ship survival game made with the engine.*

## Getting started

To build the engine you need:

- CMake 3.20 or later, and a C++17 compiler: Visual Studio 2026 on Windows, GCC or Clang with
  Ninja on Linux, Xcode's Clang with Ninja on macOS.
- The Vulkan SDK. Its `glslangValidator` compiles the shaders.
- For the browser player, the Emscripten SDK (`docs/guide/build.md`).
- For the MCP server, Python 3.10 or later (`tools/mh_editor_mcp/README.md`).

On Windows:

```
cmake --preset vs2026
cmake --build --preset debug --target MostlyHarmless EngineTests Editor Game
build/bin/Debug/EngineTests.exe
build/bin/Editor/Debug/Editor.exe
```

Linux uses the `linux` configure preset with `linux-debug` and `linux-release`, and macOS uses
`mac` with `mac-debug` and `mac-release`. The other libraries are downloaded when CMake
configures.

The editor starts on a window that asks which project to open: the recent ones, those in the
folders beside them, a new one, or any folder. The first time it offers to make one in
`Documents/MostlyHarmless/FirstProject`. Started with a project's folder as its argument, it
opens that project at once. A project is a folder with its scenes, its
assets and a `Behaviours/` folder of C++ gameplay code, which the editor compiles and reloads.
File > Build Game packages it for Windows or for the browser.

To have an agent build a game, start it in the project folder: the project's `.mcp.json` starts
the editor's MCP server, and the agent's first call is the `guide` tool.

## Features

### Platforms and tools

- The engine, the editor and the player build on Windows, Linux and macOS.
- A player for Windows, Linux, macOS and the browser (Emscripten and WebGPU).
- Three render backends: OpenGL, Vulkan and WebGPU.
- An editor with undo and redo, copy and paste, prefabs, a 2D view, a content browser, a live
  preview that reloads the running game when the scene is saved, and editors for scenes, UI, materials,
  particles and 2D puppets.
- A panel in the editor for working with a coding agent of the user's choice, which runs in the
  project's folder with the editor's tools (`docs/agent-panel.md`).
- An MCP server with more than a hundred tools, so an agent builds a game in the editor, and a
  guide it reads one topic at a time.
- Packaging from the editor or from the command line: a development or an optimized package,
  with the project's files in packs.
- A debug server in the player: reading the log, sending input and taking pictures of a running
  game.

### Rendering

![One village in five visual styles: default, Disney, comic book, watercolor comic and pencil comic](docs/images/visual-styles.jpg)

*One scene in five of the visual styles. Switching is one setting per scene; the materials stay
as they are.*

![35,000 trees and rocks drawn as instances: 102 draw calls at 58 fps](docs/images/instancing.jpg)

*35,000 copies of 37 meshes with `MeshInstances`: 102 draw calls, 15.5 million triangles, 58 fps
on an RTX 3070 at 1080p.*

![A hall lit by 508 point lights with metal spheres and coloured boxes](docs/images/lights.jpg)

*`Content/LightTest.json`, in the repository: a hall with 508 lights.*

![A ruined hall drawn as virtualized geometry: the frame, then the clusters it is drawn from, each in a colour](docs/images/virtual-geometry.gif)

*Virtualized geometry: a hall of 45 million triangles, of which a frame draws about 780,000.
The second half shows the clusters that frame is drawn from, each in a colour.*

- Deferred rendering with point, spot and directional lights, up to 512 a frame on OpenGL
  and Vulkan.
- Shadows in an atlas with a cache, cascades for the sun, soft penumbras (PCSS) and point-light
  shadows.
- Visual styles chosen per scene: default, Disney (skin scattering, indirect light bounces,
  screen reflections), toon, soft toon, comic, watercolor comic and pencil comic, each with its own
  options.
- Ink lines, a face that is lit as a sphere or a plane, and vertex colours that tint a toon
  material.
- Temporal anti-aliasing, render scale, bloom, depth of field, vignette, and a colour grade per
  scene with a blend between two tables.
- A sky from a picture (a panorama or six faces) that gives the background, the ambient light
  and the reflections.
- Distance and height fog that can take the shade of roofs and walls and the light of the
  lamps in it, light shafts of the sun and of point and spot lights, and fog volumes that
  react to what moves through them.
- Ambient occlusion, cavity and contact shadows.
- Occlusion and frustum culling, automatic instancing, `MeshInstances` for many copies of a
  mesh, and levels of detail.
- Virtualized geometry: a dense mesh cut into clusters with levels of detail, of which each
  frame draws what the view needs, in compute, with its pages on the GPU as they are asked
  for. On the three renderers and in the browser.
- Mesh effects: dissolve, fresnel, highlight, outline, water refraction and decals.
- Skinned meshes with blend shapes, and BC7 texture compression, with BC5 for normal maps
  where the project asks.

### World

- A scene graph in JSON, several scenes loaded at once, additive worlds and scene pools.
- Prefabs, as copies or as linked instances that follow the prefab and keep what was changed
  in each.
- 3D and 2D scenes: sprites with a pivot, named clips with their own speed and events on
  their frames, and effects; tilemaps of up to 262144 cells in layers, with collision and
  slopes, tiles that join by themselves and animated tiles; 2D collision, pixel presentation
  and lines.
- Terrain with layers blended by height and slope, sculpted and painted with a brush in the
  editor.
- Particles: modules over the lifetime, noise, force fields, collision, trails, ribbons, rings,
  sub-emitters, an emitter tree, distortion, and an importer for Effekseer effects.
- Liquids and sand simulated on the GPU, with emitters, drains and floating bodies, and liquid
  surfaces.
- Video on a mesh, in the UI and as a cutscene, with its audio in step.
- Camera screens: a mesh that shows what another camera of the scene sees, every frame.

### Gameplay

![A horde of thousands of zombies against a wall, running in the browser](docs/images/swarm.jpg)

*A swarm simulated on the GPU, with shadows, collisions and pathfinding, running in the browser
with WebGPU at 120 fps on an RTX 3070.*

- Behaviours: C++ classes attached to nodes, reloaded in the editor without closing it, with
  fields edited in the inspector, level scripts and session scripts.
- Physics with Jolt: colliders, a character controller, collision layers, queries, joints, rag
  dolls, cloth, rope and spring bones.
- Tail animator: chains of bones a character already has (tails, tentacles, ears, hair) trail,
  whip and wave after the animation, with limits, reaching, colliders of their own and the
  scene's, a wind for the whole scene, and a tool that gives a mesh with no skeleton a chain of
  bones. Many are worked out on several threads.
- Vehicles: wheels with suspension, an engine, a gear box, differentials and steering.
- Destructibles: a building made of the pieces of a kit, or cut from one model, whose blocks
  break under damage and, when they lose their supports, fall as chunks after a warning and
  say what they hit, how hard and who is to blame. While they stand: one body each, and one draw
  for each kind of piece in the whole scene. A solid model cut into blocks shows its inside where
  it is cut, and what breaks turns into rubble: tens of thousands of pieces thrown, dropped and
  left lying by the GPU, whose heap a scene can make ground that is walked on, driven over and
  hit by rays. A prefab of dust or sound where a block breaks and where a chunk lands. What has
  broken is a line of text a saved game keeps and gives back.
- Soft bodies: a mesh that falls, squashes and comes back to its shape, and holds up and pushes
  rigid bodies.
- Navigation: a grid or a navigation mesh (Recast), agents that avoid each other, links, areas
  and several agent sizes.
- Swarms: crowds of thousands simulated and drawn on the GPU, with damage, states, spawners and
  rag dolls for the dead.
- A dungeon builder and a city builder: rooms from prefabs, tiles, caves, wave function
  collapse, doors, a mission graph and populating.
- Animation: clips, an animator with states, transitions and blends, and events on keys.
- Expressions: face rigs over blend shapes and over soft parts with no blend shape, and 2D
  puppets imported from layered art or drawn from vector shapes, in the scene and in the UI.
- Messages between nodes: a mailbox per node and a bus per scene.
- Saved games: slots of text kept for whoever plays, in a folder of the user's on a desktop and
  in the browser's storage on the web.

### Interface, input and sound

- A UI described in JSON: widgets, atlases, fonts shaped with HarfBuzz, anchors to the canvas
  or to a parent, layouts in rows, columns and grids, tweens, colour effects, UI prefabs, and
  navigation with keyboard or gamepad.
- Input actions bound to keyboard, mouse and gamepad.
- Localization with one JSON file per language.
- Audio: buses, 3D sound, music streams, reverb, `.wav` and `.ogg`.

## Documentation

- `docs/llms.txt` is the index of the documentation.
- `docs/guide/` is the guide for making a game through the editor's MCP tools.
- `ARCHITECTURE.md` explains how the engine works inside.
- `AGENTS.md` has the build and test commands and the rules for changing the engine.
- `docs/release.md` describes the distribution of the engine.
- `CONTRIBUTING.md` says how to report a bug and send a change, and `CODE_OF_CONDUCT_EN.md`
  (`CODE_OF_CONDUCT_ES.md` in Spanish) is the code of conduct.

## Roadmap

What is not built yet. Nothing here is scheduled.

### Rendering

- Render scale: a mip bias for material textures, and motion blur for animated limbs.
- Shadows: a sun wider than about 6 degrees shows grain in its penumbra without TAA. WebGPU counts
  no shadow draws in its frame stats.
- Fog:
  - light shafts are covered by the transparent draws in front of the air they light;
  - reactive fog volumes, the UI and distortion particles are not fogged;
  - an orthographic camera's height fog starts at the camera's position;
  - a fog colour authored in gamma space is not converted.
- Sky picture: a cooked cube to shorten loading, BC7 compression (a 2048 cube takes 134 MB in
  RGBA8), and HDR pictures (`.hdr`, `.exr`).
- Texture compression: the BC7 compressor writes one of the format's eight modes (mode 6):
  more modes, for colour with fine grain. The web player samples no compressed texture: it
  decodes each compressed copy whole when it loads, four bytes a texel where the copy had one.
- Depth of field: depth for transparent draws, which are blurred as what is behind them.
- Liquids: a liquid mirrored in another (the lit picture a mirror reads is copied once, before
  any liquid is drawn), and what the transparent pass draws in a liquid's mirror: particles,
  the glow of emissive materials, sprites and transparent materials.
- A `.blend` reader for Blender 5.x meshes, objects and actions.
- Eyes and hair: a forward pass on the pixels the base pass marked.
- Shaders: `UI/unlit/transparent`, `UI/lit/text`, `UI/lit/transparent`, `UI/lit/bumped`,
  `UI/lit/refraction`.
- A G-buffer per world for additive scenes.
- Virtualized geometry (`VirtualGeometry`): transparent materials, the ink line's width
  painted on the vertices, pages read off the frame's thread, compressed pages, occlusion
  by its own larger triangles (a virtual triangle of more than 256 pixels hides no cluster), something cheaper than its coarsest clusters for
  a mesh a few pixels wide, and a view coarsened to fit when its clusters are more than a
  frame's lists hold (those of the last nodes are left out).
- Pictures from a camera (`Scene::requestCapture`): a size other than the window's and a
  transparent background.
- Camera screens (`CameraScreen`): a frame drawn at the screen's own size and not the
  window's, a widget that shows one in the UI, screens of one camera sharing its picture,
  and temporal anti-aliasing in what a screen shows.

### Gameplay

- Physics: a partial rag doll (a limp arm on an animated body), tracked vehicles, and
  motorcycles that lean.
- Soft bodies: collision between two soft bodies, ray casts that hit one, points pinned to
  another node, and a drawn pose interpolated between physics steps.
- Navigation:
  - crowds that flow through a narrow door (ORCA, or a queue at the door);
  - movers with mesh colliders are not seen;
  - GPU swarms take none of the navigation's links, and of its floors one above another
    only the one their own height map has.
- Dungeon builder:
  - footprints that are not a box;
  - a 47-tile set that sees corners diagonally;
  - locked doors in the `caves` and `learned` models;
  - things that must not be placed near a door.
- Terrain: level of detail by chunks, holes, streaming, erosion, normals per layer, paint finer
  than the grid of heights, and a brush that sends only the part of the mesh it changed.
- Tile maps: slopes that are one-way platforms.
- Destructibles: rubble that heaps on a floor of a building, and is ground for the physics
  world there.
- Networking: multiplayer between players, with reliable and unreliable messages, on the native
  players and in the browser.
- Messages: ids authored in the editor, and payloads that return a value.
- Audio: optional Steam Audio.

### Editor

- The agent panel: the earlier conversations of an agent to choose among (the last one with
  each agent in each project is kept), the second version of the protocol, a change the user
  takes or refuses piece by piece, an agent that works in a copy of the project, a sign-in of
  the kind done in a terminal, the pictures of a message shown in the conversation, and the
  user's voice: dictation into the field and a spoken conversation.
- An MCP tool to change projects.
- Plugins.
- The content browser: pictures of meshes, materials and prefabs; folders made, renamed and
  deleted, and files deleted; a scene or a prefab moved to another folder; and a watch on the
  folder (it reads the disk when it is opened, when a folder is chosen and on Refresh).
- ImGui on Vulkan, so the viewport can show the Vulkan renderer.

### Foundation

- Broader unit tests.
- Release of GPU meshes before shutdown.
- Packaging: an optimized package cannot see a file whose name the code builds at run time; the
  project has to list it in `build.keep`.

## License

The engine is under the MIT License: see `LICENSE`. The libraries it uses keep their own
licenses: `THIRD_PARTY.md` lists them and says what they ask of a game that ships with the
engine, and `licenses/` has their texts.
