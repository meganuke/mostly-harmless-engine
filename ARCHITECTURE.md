# Mostly Harmless Engine architecture

This document explains how the engine is built inside: the layout of the repository, the frame, the scene graph, assets, the three render backends, and each subsystem. It is for someone who wants to understand or change the engine. To make a game with it, start from the agent guide (`guide()`) and the reference documents under `docs/`.

## Overview

Mostly Harmless Engine is a small C++17 3D engine with a DLL core, a separate game executable, and an editor.

### Repository layout

| Folder | What it is |
| --- | --- |
| `Engine/` | The DLL (`MostlyHarmless`). The public API is under `include/MostlyHarmless/`. |
| `Game/` | The player executable. It starts from `engine.json`, then loads the open project's scenes. |
| `Editor/` | The editor executable. The same engine, with an ImGui hierarchy and inspector. It always uses OpenGL. |

The engine is a library. The game starts, loads scenes, and ticks behaviours. Content lives in JSON, not in `Game.cpp`.

### Rules that hold across the engine

- `RenderSystem` is abstract. Game and scene code never include a backend header.
- There are three backends: OpenGL (desktop, 3.3 and up), Vulkan, and WebGPU. The backend is selected at run time, not compiled out.
- The editor always forces OpenGL, for ImGui.
- Cooked meshes are `.mhmesh`. Assimp loads source models in the editor only. `RenderSystem` does not link Assimp and never talks to an importer.
- Images are decoded with `stb_image` at load time. The renderer only receives `Image` / `GpuTexture`; the GPU backends do not know about file formats.
- Math types are the engine's own (`vector2`, `vector3`, `Matrix4`), without aliases to another library.
- JSON is the project's resource language.
- The WebGPU renderer is a separate DLL that uses the release C++ runtime in every configuration, Debug included. No std container crosses the boundary between it and the engine; data crosses as plain bytes (for example `takeReadback(ticket, out, bytes)`).

## Configuration

### Renderer selection

The runtime backend is chosen from `Game/engine.json` (`opengl`, `vulkan`, or `webgpu`), or from `graphics.renderer` in `project.json`. There is one executable for all three.

### Project graphics

A packaged game prefers a `graphics` block in `project.json`. `BaseGame` loads `engine.json` beside the executable first, then overlays the project graphics from `contentDir()/project.json` when that block exists. A project without `graphics`, or a bare `Game.exe`, runs on the `engine.json` values.

What the block's `platforms` has under the name of the platform the game runs on (`graphicsPlatform()`: `windows`, `mac`, `linux`, `web`) goes over the block's own values before it is read: key by key, and the keys of `window` and `lod` one by one (`platformGraphicsJson`, `Config.cpp`). The same function gives the editor's packager the block as a platform reads it, so `engine.json`, the shaders a package carries and the size of a web page's picture come from the same values the game will read. The editor checks what a platform may have of its own (`checkPlatformGraphics`, `Editor/src/ProjectLibrary.cpp`): not a `renderer` for the web, and not the window's title.

| Key | Values | Missing key | Notes |
| --- | --- | --- | --- |
| renderer | `opengl`, `vulkan`, `webgpu` | `engine.json` value | |
| window width, height, title | | `engine.json` value | |
| `indirectBounces` | 0 to 4 | 2 | The Disney gather count for scenes that name none of their own (`globalLighting.disney.indirectBounces`, set in Scene Settings). Project Settings does not show it; the editor keeps the key when it saves the graphics block. |
| `antiAliasing` | `smaa`, `taa`, `off` | `smaa` | `taa` is temporal anti-aliasing. With `off` the tonemap writes the picture and no frame is blended with the one before. |
| `renderScale` | 0.5 to 1 | 1 | Only `taa` uses it. |
| `shadowQuality` | `low`, `medium`, `high` | `high` | The global shadow quality (`RenderSystem::setShadowQuality`). See Shadow atlas. |
| `textureCompression` | `none`, `bc7` | `none` | See Compressed textures. |
| `normalMapCompression` | `bc7`, `bc5` | `bc7` | With `bc5`, and `textureCompression` `bc7`, the compressed copy of a normal map is BC5. Read by the editor's compressor alone. See Compressed textures. |
| `compressedUiSheets` | `true`, `false` | `false` | The game loads the compressed copy of a UI atlas's image when one made from it lies beside it. See Compressed textures. |
| `maxTextureSize` | 0, 16 to 16384 | 0 | The longest side of a material texture in a package. Read by the editor's packager alone. See Compressed textures. |
| `platforms` | an object by platform | none | What the game has of its own on a platform: keys of this block. For the textures, see Compressed textures. |

`debugGBuffer` stays in `engine.json`, not in the project block.

The renderer and the size apply to the Game and to Build output only. The editor forces OpenGL and resets the window width and height in `Editor::configure`, so the project resolution does not drive the editor window.

### Window changes at run time

While the game runs, `Window::setResolution` and `Window::setFullscreen` (borderless, at the desktop's resolution) change the window. A behaviour reaches them through `Session::window`. The new size arrives as the resize event, so the renderer and the camera follow on the next frame. `savePlayerWindow` writes the size and the mode back into `engine.json` when a settings menu asks.

A minimized window has no size, and a game may be opened that way. It runs all the same: it updates, and no frame is drawn until the window is shown. Vulkan has no swapchain for a window with no size. `VulkanSwapchain::create` then makes only the pass that draws into the window, `VulkanRenderSystem::init` makes its targets at the size the window says it will have, and `beginFrame` makes the swapchain, and the targets again at its size, at the first frame the window has one (`m_needsResize`), as it does after a resize.

## Frame

`BaseGame` owns the window, renderer, scene, input, and timer.

### Order of a frame

1. SDL events.
2. `onUpdate` (the game).
3. `beginFrame`.
4. `scene.draw`: camera, lights, node submit.
5. Geometry pass (G-buffer).
6. Shadow maps, then the first directional light's R8 screen mask.
7. Lighting pass (HDR), with the optional camera occlusion and, under the Disney style, its extra passes (below).
8. Motion blur, then the camera's depth of field.
9. Tonemap, with the camera's vignette and the colour tables.
10. SMAA and the one-frame temporal resolve, or temporal anti-aliasing (or the optional G-buffer debug view).
11. `endFrame` / present.

### A frame that is not shown

`Scene::requestCapture` asks for a picture from one of the scene's cameras. `BaseGame::drawCaptureFrame` then runs one more frame before the ordinary one: `RenderSystem::requestHiddenCapture`, `beginFrame`, `drawScene` (while it is drawn, `Scene::camera()` answers the capture's camera), `endFrame` and `present`, with no UI. The renderer keeps what it would have presented for `takePresentedCapture` and leaves the window as it was:

- OpenGL reads the back buffer and does not swap it.
- Vulkan copies the swapchain image and does not present it; the next frame acquires no image and draws into the one kept (`m_imageHeld`).
- WebGPU reads its final target and skips the blit to the canvas. In a browser the copy is mapped some frames later (`collectCaptureAsync`), so `BaseGame::collectCapture` asks again each frame.

A `CameraScreen` (`CameraScreen.h`) is the same frame drawn every frame, for a mesh that shows what a camera sees. `drawCameraScreens`, which `BaseGame` calls after `drawCaptureFrame`, asks the scene for the screens that are due (`Scene::cameraScreensDue`: active, with a camera named, their mesh in the view the scene was last drawn with unless `whenVisible` is off, their turn by `every`, four a frame at most) and draws a frame for each between `Scene::beginScreenDraw` and `endScreenDraw`, which make `Scene::camera()` answer the screen's camera and give it the screen's shape (`screenAspect`). The picture goes into the screen's texture, one from `createDynamicTexture`, which `CameraScreen::prepareDraw` puts on the mesh's materials before the meshes of the next frame are drawn, as a `VideoPlayer` does.

`RenderSystem::requestHiddenFrameInto(texture)` is `requestHiddenCapture` with the picture kept on the GPU, scaled into the texture at the end of the frame:

- Vulkan blits the swapchain image (`blitPresentedInto`), when its format is an sRGB one.
- OpenGL blits the back buffer, turned over (`blitBackBufferInto`); a window with several samples a pixel is first brought to one in a buffer of its own size.
- WebGPU draws its final target into the texture with four taps a pixel (`drawOffscreenInto`), and the texture's sRGB format does the encode. A one-level texture is made with `RenderAttachment` for this.

Where the renderer answers false, `drawCameraScreens` falls back on `requestHiddenCapture`, brings the picture to the screen's size on the CPU and writes it with `updateTexture`.

A frame that is not shown is another camera's, and the renderers keep it out of what the shown frames carry from one to the next. None of them jitters it or resolves it with temporal anti-aliasing, none lets it store the worlds the motion vectors are measured from, and none streaks anything in it against the frame presented last. Vulkan, whose histories are one for each frame in flight, draws it in the last slot and, for `kSideFrames` frames after one, draws the frames that are shown in the first slot only, so each slot's history stays one camera's. OpenGL skips the one-frame temporal resolve for it and puts the indirect light's history aside while it is drawn (`swapSideHistory`). WebGPU resolves it with SMAA alone.

What follows from the slots on Vulkan:

- A compute readback is read when the fence of the slot it was recorded in is signalled. The frame's compute work is recorded in the first frame that ends, which is the screen's, so its readbacks are in the last slot, whose turn may be `kSideFrames` frames away. `beginFrame` therefore takes the readbacks of every other slot whose fence is signalled (`VulkanCompute::collectReadbacks`), and a result comes a frame later at most.
- A slot's own history is as many shown frames old as it is since a shown frame was drawn in it (`m_slotShown`): two while the slots take turns, one while the shown frames keep to a slot. That is the `historyAge` the virtual geometry is told.

The virtual geometry keeps where each instance was in the last frames, by a count of frames (`VirtualGeometryPass::begin`). A frame that is not shown is told to it as such (`VirtualGeometryTarget::side`): it is not counted, it reads no history, and it keeps no place, so the shown frames measure their motion from one of them to the next.

`Scene::draw` chooses the frame's lights with a `LightSelectionState` that makes the choice past the cap stick from one frame to the next. A frame from another camera than the one the game is seen through, a screen's or a capture's, has a state of its own for that camera (`Scene::lightSelection`).

Two things `drawCameraScreens` does not wait for: a screen out of view still counts its frames (`CameraScreen::due`), and a frame read back that gives no picture is waited for only while the renderer says it is on its way (`RenderSystem::presentedCapturePending`, a browser); otherwise the screen is tried again later (`CameraScreen::missed`) and the other screens are drawn.

Notes on step 7:

- The optional camera occlusion (ambient occlusion, cavity, contact shadows) runs in the lighting pass when that camera enables it.
- WebGPU draws both into one RG target before its light pass (`screen_masks_view.frag`, with the same `screen_occlusion.glsl` and `contact_shadow.glsl`). Its lighting shaders read that target at their pixel (`mhScreenMasks`): the ambient is multiplied by red, the sun's cascades by green. A second target holds GTAO's bent normal for Disney's indirect light.
- Disney adds a half-resolution gather when that style is on. On every renderer, after its light, come the skin scatter, the indirect light and the screen reflection, then the distance fog (on WebGPU in `disneyAfterLight`).

### Pass list

`FramePassList` is the ordered list of those GPU passes. Toggling the G-buffer debug view (F1, or `debugGBuffer` in `engine.json`) rebuilds the list; draw code has no special case for it. The debug view shows albedo, normals, and depth.

### Jobs

`parallelFor` (`Jobs.h`) spreads the work of one frame over the processors, fork and join.

- It calls a body over pieces of a range, on the calling thread and on a pool of one thread per logical processor less one, and returns when every piece is done. Nothing a job reads changes under it and nothing outlives the call.
- A body gets a worker index no other running body has, for scratch memory kept per worker.
- One call has the pool at a time. A call from inside a body, from another thread meanwhile, or of a count no larger than its grain runs whole on the caller.
- The pool wakes only as many sleeping threads as the call has pieces. A thread looks for the next call for a moment before it sleeps, because the jobs of a frame come one after another.
- `MH_JOB_THREADS` sets the pool's size (0: everything on the caller). A web build has no pool.

`parallelStableSort` (`Render/ParallelSort.h`) is `std::stable_sort` on the pool: runs sorted by the workers, then merged two by two.

The scene has its Animators' poses made on the pool before it submits, and the Vulkan renderer gives it more work at `endFrame` (see The frame on several threads, under Rendering). The scene's update, its traversal, and the recording of OpenGL and WebGPU run on the frame thread.

## Input

### Gamepads

`Input` holds up to four pads (`kMaxGamepads`). Each is a slot it keeps from plugging in to unplugging.

- A pad has fifteen buttons and six axes, in SDL's GameController order and names (`GamepadButton`, `GamepadAxis`, `gamepadButtonName`).
- Sticks run from -1 to 1 with right and up positive (SDL's Y is flipped on the way in). Triggers run from 0 to 1.
- A query names a pad or takes any connected one (the axis farthest from rest), so one player plays with any pad.
- `gamepadDeadzone` takes out 0.2 of a stick and 0.1 of a trigger.

Platform side:

- On the desktop, `SdlGamepads`, which `BaseGame` owns with `SDL_INIT_GAMECONTROLLER`, opens every pad SDL knows (those plugged in at start too, and during the splash), turns its controller events into that state and sends rumble.
- On the web, `webPollGamepads` samples the browser's Gamepad API once a frame through the standard mapping, and `webApplyRumble` plays a dual rumble on its `vibrationActuator`.

Rumble is a request a behaviour makes on `Input` (`rumble(low, high, seconds, pad)`). The platform takes it after the frame (`takeRumble`), as it takes the relative mouse.

`InputMap` binds pads to actions (`input.json`):

- A button action binds to buttons, to `lefttrigger` and `righttrigger`, or to a stick pushed one way (`leftx+` to `righty-`), held past half, with an edge of its own.
- An axis action binds to analog axes (`gamepad`; a `-` in front flips one) and to buttons that push it to +1 or -1 (`gamepadPositive`, `gamepadNegative`). An axis is whichever binding is farthest from rest.
- A gameplay action goes quiet under the UI for the gamepad as for the keys.

Replay records whole `Input` samples, pads included. The debug server's `input` takes a pad on slot 0.

### Menu navigation

`InputRouter` runs `Canvas::processNavigation` on the front modal canvas, after the pointer and the text.

- The d-pad, the left stick and the arrow keys move a selection between the enabled, visible widgets that accept it (`Widget::acceptsNavigation`: buttons, toggles, sliders).
- The left stick steps when pushed, again after 0.4 s held, and then every 0.12 s.
- The selection moves to the nearest widget in that direction, with a step to the side costing twice a step ahead. The first move picks the top left.
- A or Return presses the selection: down while held, and a click on release.
- Left and right move a selected slider by a tenth.
- The selection is the widget's hover. A pointer that moves, or its button, takes the selection back; a pointer that stays put does not.
- Nothing moves while a text field has the keys.
- A behaviour can place the selection (`setNavigationSelected`).

## Localization

A project's languages are `locale/<code>.json`, one file each:

```json
{"name": "Español", "strings": {"pause.title": "Juego en pausa"}}
```

- The code is the file name (`isLanguageCode`: `es`, `en`, `pt-BR`).
- A key is letters, digits, `.`, `_` and `-`, up to 128 characters (`isLocaleKey`).
- `project.json` `localization.defaultLanguage` is where a key the current language lacks is looked up next (`Localization.h`).

There is one `Localization` per process (`localization()`). The game loads it before the startup scene (`Game::onStart`) and picks the starting language in this order:

1. `--language <code>` (`?lang=` in the browser), when a file has it.
2. The first of the player's languages a file has (`systemPreferredLanguages`: `SDL_GetPreferredLocales` on the desktop, `navigator.languages` in the browser; `es-AR` finds `es`, `pt` finds `pt-BR`).
3. The default language.

A lookup tries the current language, then the default, then the text the widget was authored with, then the key. It logs the first miss of each key and language. Lookups take a shared lock, since a scene loads its document on another thread.

UI widgets name keys: `DocumentWidget::textKey` on a label, `placeholderKey` on a text field, `tooltipKey` on any widget. `Label::setTextKey` looks the text up at once, and `prepareGeometryUpdate` looks again when `Localization::serial` moved, so `setLanguage` reaches every keyed label on the next frame without a list of canvases. `setText` drops the key.

Behaviours call `mh::tr(key)` and `mh::tr(key, {{"name", value}})` for `{name}` placeholders (`formatText`; `{{` and `}}` are literal braces).

A bitmap font draws a gap for a glyph it lacks and logs the first one. The canvas tooltip takes a FreeType face when one is loaded, including one that a prefab appended later brings.

## Video

The engine plays MPEG-1 video with MP2 sound in a `.mpg` (program stream), decoded by pl_mpeg (`Engine/third_party/pl_mpeg`, MIT) on the main thread, on desktop and browser alike. [docs/video.md](docs/video.md) is the guide.

### VideoStream

`VideoStream` (`Video.h`) opens a file, keeps the time, decodes the pictures due and turns the last one into RGBA on the CPU. It owns a texture from `RenderSystem::createDynamicTexture`, which `texture(renderSystem)` brings up to date. It is the same `Texture*` every frame, so a material or a widget keeps it.

With sound, the time is what has been heard. The track goes to a 2D push stream (`audio::createPcmStream`, `pushPcm`, `pcmPlayedSeconds`, `pcmLive`) kept a quarter of a second ahead, and the picture follows. The push stream is an OpenAL buffer queue on the desktop and Web Audio buffers scheduled on the context clock in the browser. Without sound or a live device, the time is the sum of `dt`.

### Dynamic texture

The dynamic texture is part of the `RenderSystem` vtable (`createDynamicTexture`, `updateTexture`): RGBA8 sRGB, one level, `ClampLinear`.

| Backend | How an update is written |
| --- | --- |
| OpenGL | The base class writes into the same GPU image (`glTexSubImage2D`). |
| Vulkan | A mapped staging buffer per frame in flight; the copy is recorded at the start of the next frame's command buffer, so the image, its view, and the descriptor sets that hold it stay. |
| WebGPU | `WriteTexture` into the same texture. |

### Users

- `VideoPlayer` (`VideoPlayer.h`, a `NodeObject`, saved as `videoPlayer`) puts the texture in the albedo of the GameObject materials on its node before the mesh batch (`Scene::submitRenderables`) and gives back the texture they had. It updates only while the scene runs. `Scene::setVideosHeld`, which the game calls when its world pauses, and an inactive node hold it.
- `ui::VideoWidget` (`UiVideo.h`, document type `video`) plays by the clock in `prepareGeometryUpdate` and makes its texture there, on the main thread.
- `CutscenePlayer` (`Cutscene.h`, the game's, `Session::cutscene`) draws the picture on its background with two `drawUi` quads after every canvas, and pauses the world while it plays (`Game::debugWorldPaused`). It is skipped by the `skip` action, Escape, Return, Space, a click, or A, B, Start. `InputMap::silence` hides from the game's actions what was pressed while it played.

## Scene graph

A `Node` is a named transform (position, Euler rotation in degrees, scale) plus children and a list of attachments. It is not a mesh and not a light.

Anything that hangs off a node implements `NodeObject`:

| Type | Role |
| --- | --- |
| `GameObject` | Mesh and materials, submitted for drawing. |
| `Light` | Point, directional or spot; world pose from the node. |
| `Camera` | View = inverse(node world); projection from fov, aspect and clip. |

The subsystems below add more node objects (`VideoPlayer`, `MeshInstances`, `Navigation`, `NavAgent`, `DungeonBuilder`, `Cloth`, `Rope`, `SpringBones`, `TailAnimator`, `Wind`, `LiquidVolume`, `LiquidEmitter`, `LiquidSurface`, `ExpressionRig`, `Puppet`, `Swarm`, `SwarmSpawner`, and others).

One node can hold several objects, so scene JSON uses an `objects` array, not a single `mesh` or `light` key on the node.

Parenting is how motion is composed. An empty node can rotate while a child light keeps a local offset. Lights are collected from the tree using each node's world matrix, so that rotation moves the light in the world.

The game finds nodes by name (`Node::find`) when it needs to drive them (a camera, a light pivot).

## Assets and instances

There are two kinds of file: cooked meshes and scenes.

### Cooked mesh

A cooked mesh (`.mhmesh`) is geometry only: vertex format, packed vertices, indices, submeshes. It holds no materials. It is runtime data, written by the editor's Assimp import. The format is in `docs/mesh-format.md`.

### Virtualized mesh

A mesh may have a virtualized form beside it (`.mhvmesh`, `VirtualMesh.h`): the same triangles cut into clusters of up to 128, with coarser clusters over them, so that a view can take each part of the mesh at the detail it needs. A `VirtualGeometry` node object draws it (Virtualized geometry, under Rendering).

`buildVirtualMesh` (`Import/VirtualMeshBuild.cpp`, with meshoptimizer) makes it:

1. The mesh is cut into clusters, each of one material. A vertex that two materials share is made twice, so a triangle's material is its vertices'.
2. Clusters that share the most border are put in groups of about eight (`meshopt_partitionClusters`).
3. Each group's triangles are simplified to half. The places on the border between two groups are locked, so what each side becomes still meets the other. An edge may be folded across a seam of the normals or of the texture, never across two materials, and a loose piece that has become too small goes whole; when that would open a hole (`tornBy`) the group is simplified again with nothing taken out.
4. The result is cut into clusters again. They take the group's error (the largest error under it plus what the simplification added, in the mesh's units) and its sphere (one that holds every sphere under it); the clusters of the group take both as their parent's.
5. The same is done with the new clusters, level after level, until there is one cluster a material or no group loses triangles. A group that keeps more than 85 % of its triangles waits for the next level.

The clusters of a group are a page: what a view takes or leaves together. The cook writes the clusters a page after another and gives each page vertices of its own (a vertex two pages use is made twice), so that a page can be on the GPU or not by itself. Page 0 is the clusters nothing replaces. `clusterSource` says, for each cluster, the page whose clusters it replaces, and `linkVirtualPages` works out from it each page's parents: the pages that hold the clusters that replace its own. `openVirtualMesh` reads everything but the pages' vertices and links and keeps the file open (`files::section`, so a pack's entry too: a `.mhvmesh` is stored in a pack as it is); `readVirtualPage` reads one page. A file that cannot be read a part at a time is read whole.

A vertex is twelve words, 48 bytes: position, normal, texture coordinates, tangent, and a word that holds the bitangent's sign in its top bit and the mesh's vertex colour under it (`packVirtualShade`: ten bits a channel, each the square root of the channel, held between 0 and 1). Bit 30 is the opposite of bit 29, so the word read as a float is always an ordinary number of the bitangent's sign: the buffer the GPU reads is one of floats, and a NaN may not come through one bit for bit. On a mesh with a colour that is not white the simplifier weighs the colour with the normal when it picks the edge to fold. A file of version 2, cooked before a vertex had a colour, is still read, as white.

`selectVirtualClusters` is the rule a view follows: a cluster is drawn when its own error is small enough and its parent's is not. Since a group's clusters share one parent error and one parent sphere, they are replaced together, and with the border locked there is no crack between parts at different levels. For a view the error counts as error over distance to the near side of the sphere; a parent's sphere holds its children's, so a parent's error is never seen smaller than a child's.

When only some pages can be drawn, a cluster of a page that is not there is left out and a cluster whose finer form is not there is drawn in its place, however coarse it is seen (`selectVirtualClusters` with `present`, and the cull on the GPU). That is whole, with nothing drawn twice, as long as page 0 is there and every page that is there has its parents.

The file also holds a coarse form of the whole mesh, with vertices of its own, a level taken the same everywhere that fits in a fiftieth of the triangles (a thousand at least), for what will not use the clusters: a shadow map, a collider, a ray. `buildVirtualProxyMesh` makes a `Mesh` of it. With it goes how far it stands out of the authored mesh at most (`proxyError`, `coarseFormRise`): the farthest a vertex of the mesh lies under the coarse triangle nearest to it, looked for within the level's own error and a twentieth of the mesh's size. The level's own error is what its clusters may be off by at worst, several times what they are.

In the editor a library mesh asks for it with `"virtual": true` in `project.json` (the mesh inspector's Virtualized geometry, or `set_mesh_virtual`): `Editor::cookVirtualMesh` cooks it from the cooked `.mhmesh`, and a reimport cooks it again. A mesh with a skin is refused. The open scene may be drawing the file there is, and holds it open: the editor has it let go first (`Scene::forgetVirtualMesh`, under Virtualized geometry).

### Scene

A scene (`scene.json`) is the world:

- Globals: `name` and the `globalLighting` block, plus the physics, visual style, pools, and level script.
- `assets[]` with stable ids.
- `nodes[]` that reference those ids.

The assets are read by `loadAssets` (`Scene.cpp`), files ahead of the thread that loads the scene:

- It first lists the files of the assets that are read now, in the order the asset list will ask for them: a mesh's file, and for each picture a material names, once, its compressed copy when that is what the GPU gets and its pixels when not. An asset the scene does not name (`Scene::setLoadReferencedAssetsOnly`, which the editor sets) and one that waits in a scene loaded on demand are only recorded.
- `DecodeAhead` (`DecodeAhead.h`) reads that list on other threads, one per logical processor or per file, while the loading thread walks the asset list, takes each file when its turn comes (waiting for it when it is not read yet) and makes the mesh or the texture. With fewer than two threads, as in the browser, a file is read where it is taken.
- A file that was read weighs its bytes until it is taken, and no file is started while the ones that wait weigh 256 MB or more (`kDecodedAheadBytes`): the loading thread uploads slower than the others decode. A mesh weighs nothing, since it stays in the scene. A file passed over is dropped (a picture a second material shares was taken by the first).
- A material read by itself afterwards (`Scene::realizeAsset`, for a prefab made in a scene that left it on disk) reads its files on the calling thread.

What runs on those threads (`Asset::load` with `Mesh::rebuildCoarse`, `loadImage`, `loadCompressedImage`) keeps maps and `push_back` out of its loops over vertices: in a Debug build with checked iterators each of those holds one lock of the runtime, and the threads would wait for each other.

An object of a node is read by the function of its kind (`loadMeshObject`, `loadParticlesObject` and the rest, in `Scene.cpp`), which `loadNodeObject` reaches through a table of pointers (`kNodeObjectLoaders`). They stay apart: read in one function, every kind together is a function of over 600 KB in the web player, and a browser's WebAssembly compiler runs out of memory on it. A new kind is a new function and a row of the table.

`globalLighting` holds:

| Key | Content |
| --- | --- |
| `ambient` | The flat scene ambient. |
| `sky` | Optional sky, with its picture. |
| `fog` | Scene fog. |
| `lightShafts` | Light shafts. |
| `softToon`, `watercolor`, `pencil` | Settings of those visual styles. |
| `disney` | `indirectBounces`, saved only when the scene names its own. |
| `grade` | `lut`, `strength`, and `blendLut` with `blend` while a second table is named. |

The visual style is the scene's alone. The Game and the editor draw each scene with the style in its file; `project.json` has none. The editor's Scene Settings chooses it, with that style's options under it.

Disney's indirect bounces are the scene's too. `Scene::draw` hands them to the renderer every frame (`RenderSystem::setSceneIndirectBounces`), and a scene that names none draws with `project.json`'s `graphics.indirectBounces`.

Materials are the project's and keep their shader under any scene's style.

### Linked prefab instances

A node may be a linked instance of a prefab of the project (`Node::prefabLink`, the prefab's id). The link is a name on the node and nothing else: the node is edited like any other.

- **Written.** `writeNode` writes a linked node whole with `"prefab"`, and `Scene::collapsePrefabLinks` (from `Scene::save` and `Scene::exportNode`) turns it into what a file keeps of one: `name`, `position`, `rotation`, `scale`, `active`, `prefab`, and `overrides`, the differences between the node as written and the prefab's file (`prefabOverrides`). The deepest instances are collapsed first, so a prefab that holds an instance of another is compared link against link.
- **What is not a change.** A prefab's file and an instance nobody touched are not written alike: the file may be older than a field a behaviour has now, or written by hand with less in it. `Scene::prefabNoise` works those differences out once for each prefab, from a copy of the prefab built aside (under a node that is in no scene, with a `BehaviourSystem` of its own whose behaviours never start) and written as an instance is. `collapsePrefabLinks` leaves out of `overrides` every difference that is also one of those. The scene forgets them with the prefab's file (`clearPrefabCatalog`, `refreshPrefabInstances`), and the editor clears them when the behaviours are reloaded.
- **Overrides** are a list of `{"path", "value"}` and `{"path", "remove": true}`, the path a JSON pointer into the node. Numbers that differ by rounding are equal. A list of plain values is one value. In a list of things, each is compared with the one at its place, or replaced whole when it is of another `type` or `name`; what the instance has more is added at the end (`/children/-`), and what it has fewer is removed from the end. A list that only one side has is compared with an empty one, since `writeNode` leaves out the children, objects and behaviours a node has none of: the first child given to a node is one `/children/-`, and `applyPrefabOverrides` makes the list when the prefab's file has none.
- **Read.** `loadNode` makes a node with `"prefab"` an empty one that holds its overrides (`Node::prefabPending`). Once the file is read, `Scene::expandPrefabLinks` builds each: the prefab's JSON, the overrides applied to it (`applyPrefabOverrides`, which leaves out a path the prefab no longer has), the node's own name and place, instantiated the way `Scene::instantiate` does and put where the empty node was. `instantiatePrefab` does the same for what it makes, so a prefab in a prefab, a pasted instance and an undone edit are built too. A prefab that holds itself stops eight deep.
- **Assets.** A scene lists the meshes and materials its nodes use, and a prefab's file may come to name one the scene was never told of. Before an instance is built, `Scene::addLibraryAssets` adds to the scene every mesh and material of the project's library (`project.json` `assets`, read with the prefab list) that the prefab's JSON names as a string and the scene does not list. The pieces of a model the library holds in pieces (`parts`, each with `meshId` and `meshFile`) are meshes under their own ids there, and in the packer's list of what an id names (`Files.cpp`).
- **Behaviours.** `fillPrefabInstance` holds back the start of the behaviours it creates (`BehaviourSystem::exchangeDeferNodeStarts`) until the instance has taken the empty node's place, then starts them node by node. `Scene::load` holds them back around `expandPrefabLinks` as it does for the nodes the file brought whole, so every behaviour of the scene starts in `startLoadedWorld`. Before that, `Scene::load` binds the colliders and characters again: the first pass ran before the instances were built, and theirs need their bodies when `onStart` runs.
- **A prefab that is gone.** The node stays empty and pending, and is written as it was read.
- **In a running game** the scene keeps what it read of `project.json` and of each prefab's file from one scene to the next. The debug command `reload_scene` clears it (`Scene::clearPrefabCatalog`) before the scene is loaded, so a prefab written or made while the game runs is read.
- **After a prefab's file is written** in the editor, `Scene::refreshPrefabInstances` exports each instance against the prefab as it was cached, drops the cached file and builds each again in its place. `Scene::revertPrefabInstance` builds one again without its overrides.

### Asset catalog

Asset types in the catalog:

- `mesh`: the path to a cooked mesh file.
- `material`: a shader name and texture slots. Disney uses `baseColor`, metallic, and roughness. Other styles use `albedo`, and a normal when that style has a normal slot. Cutout, `alphaCutoff`, `doubleSided`, opacity, and an emissive colour live on the material.

A node object binds them:

```json
{ "type": "mesh", "id": "prop", "material": "rock" }
```

Without `material` the mesh draws untextured (white, with a flat normal fallback).

There is no `texturedMesh` catalog type. A mesh with a material is a choice of the instance, not a third asset: the same mesh with a different material is another object with a different `material` id, not another catalog entry.

### Shared materials and material instances

`GameObject::materials()` and `sharedMaterial()` hold catalog `Material*` pointers. Changing one affects every user of that asset id.

`GameObject::material()` and `ensureMaterialInstance()` clone into storage the GameObject owns, for runtime effects such as a damage flash. Those clones are ephemeral and are never catalog assets, so saving a scene keeps the original material id and the catalog `albedoColor`.

### Compressed textures

`graphics.textureCompression` in `project.json` is `none` (the default, and what a missing key means) or `bc7`.

What `bc7` writes:

- Build Game and Play in the editor write a BC7 copy next to every texture a material names: `<file>.bc7s.dds` for colour, `<file>.bc7l.dds` for data such as normals and roughness.
- `Editor.exe --compress-textures <project>` does the same with no window.
- The copy is a DDS with the DX10 header and holds the whole mip chain.
- A BC7 texture is 1 byte per texel against 4, mips included on both sides.
- The encoder is the engine's own and writes mode 6 only (`TextureCodec.h`): one colour line per 4x4 block.
- With `graphics.normalMapCompression` set to `bc5` the copy of a normal map is BC5 (`compressImageBc5`): two channels, the map's red and green, each a BC4 block with its own two ends of 8 bits and 3-bit indices, 16 bytes per 4x4 texels as BC7. The file is still `<file>.bc7l.dds`: its DX10 header says which blocks it holds (`CompressedImage::twoChannel`, `compressedImageTwoChannel`). The compressor (`compressProjectTextures`) makes it so for an image that the `normal` slot of a material names and no other slot of linear data does, since the copy is the one texture every material that names the image gets. A copy of the other kind than the project asks for is made again while its image is there. OpenGL uploads it as `GL_COMPRESSED_RG_RGTC2` and Vulkan as `VK_FORMAT_BC5_UNORM_BLOCK`; a sampler reads its blue as 0, and `mhDecodeTangentNormal` (`tangent_normal.glsl`) works a normal's z out of its x and y for every normal map, so no shader knows the difference. Read as pixels (`decodeCompressedImage`), its blue is that z.

What happens to the original image:

- Once the copy is written the editor deletes the image from the project, so a package does not carry the texture twice.
- An image that a JSON names outside a material stays: one that a sprite or a UI atlas also uses is not deleted.
- An original in the project's `Source` folder is not required.
- An image that `project.json` no longer records, or whose original is gone from `Source`, is deleted too. The report counts those apart, because only the compressed copy is left of them.
- "Restore images from Source" in Project Settings, or `Editor.exe --restore-textures <project>`, cooks back the missing images that have an original.

Which file a load uses:

- A compressed copy whose image is gone is the texture, whatever the setting says. A renderer that samples BC7 uploads it. Anything else that asks for the image (`loadImage`) gets the copy's top level decoded to pixels. The editor, WebGPU, and the web package read a compressed project this way.
- While the image is still there, the game uses the copy only when the setting is on and the copy records the size of that image, so a replaced image is not shadowed by an old copy.

Limits:

- Only material textures are compressed. Sprites, tilemaps, particles, and UI atlases are not materials and stay as images.
- A UI atlas whose image has a compressed copy beside it (an image that a material uses too, or a copy another tool wrote) is loaded from the copy only with `graphics.compressedUiSheets` on (`uiSheetCompression`, `ui::Atlas::load`). The copy's first level alone is used, clamped. The atlas keeps the size of the image for its sprites' rectangles: the one the copy records (`CompressedImage::sourceWidth`), or the image's own (`imageSize`).
- What a copy was made from is read from the first bytes of the file (`mh::files::readStart`), not from the whole copy.
- OpenGL and Vulkan sample the blocks. WebGPU and the web package decode them when they load.

What a platform has of its own:

- `graphics.platforms.<platform>` (`windows`, `mac`, `linux`, `web`) holds a `textureCompression` and a `maxTextureSize` for that platform's package, over the project's own `textureCompression` and `graphics.maxTextureSize`.
- `applyProjectGraphics` puts what the platform it runs on has of its own over the project's before it reads the block (see Project graphics), `textureCompression` among it, so a game loads the copy of an image that is in the package with it as its platform says.
- The rest is the packager's, on the copy of the project a package is made of (`applyPackageTextures`, `Editor/src/TextureCompress.cpp`), after the copy and before the content is packed. The project is only read.
- `none` of its own: each compressed copy in the package is replaced by its image, cooked from the original `project.json` records in `Source` (`cookImageFile`) or, with none, decoded from the copy's level of the size asked for (`dropCompressedLevels`, `decodeCompressedImage`).
- `bc7` of its own in a project that is not compressed: `compressProjectTextures` runs on the package.
- The limit: the package is scanned as a project is for compression. An image only materials name is halved until it fits (`halveImage`, which is what makes a compressed copy's levels) when it is a PNG, and a compressed copy loses its first levels (`dropCompressedLevels`), keeping what it records of its image. A copy smaller than its image is what the engine already takes: it records the image's size in pixels.
- An image a JSON names outside a material is never resized: a sprite, a tile map or the UI measures it in pixels.

## Rendering

### Backends and GPU objects

`RenderSystem` is abstract. `OpenGLRenderSystem`, `VulkanRenderSystem` and `WebGpuRenderSystem` implement it.

`Program` is one shader stage (vertex or fragment). Backends load GLSL (OpenGL), SPIR-V (Vulkan, compiled with `glslangValidator` at build time), or WGSL (WebGPU). Linking a program pair or building a pipeline stays in the backend.

GPU resources follow the same pattern:

- `GpuBuffer`: vertex, index or uniform; immutable or dynamic.
- `GpuTexture`: sampled, colour target, or depth target.

`Texture` is the engine-facing sampled image used by materials. G-buffer and HDR targets are `GpuTexture`s created as render targets. A window resize recreates the swapchain (Vulkan), the G-buffer, the HDR target, and the camera aspect, so those targets match the drawable size.

### Deferred passes

The frame is deferred:

1. **Geometry.** Writes albedo (sRGB), world normal (`R11G11B10Float`), and depth (`D32FloatS8`).
2. **Lighting.** A fullscreen pass that reconstructs the world position from depth and the inverse view-projection, and accumulates lights into HDR.
3. **Tonemap.** GT (`gtTonemap`) to the swapchain, then the engine's fixed colour table and the scene's own (`globalLighting.grade`, crossed to its second table by `blend`).

**Depth and the background.** The depth is reverse Z: 1 at the near plane, less the farther, cleared to 0. Every pass that reads it takes a depth of 0.0001 or less for a pixel nothing is drawn in (`isSkyDepth` in `directional_cascade.glsl`, and the same test in the fog, the light shafts, the decals, the depth of field, the indirect light, the reflection trace, the temporal resolves and the liquids; `kSkyDepth` in `FarDepth.h`), and that pixel gets the background. A surface that deep gets it too: one farther than `near * far / (near + 0.0001 * (far - near))`, which is 90.9 m with planes of 0.1 and 100 m and 500 m with a far plane of 1000 m.

A camera asked to draw to its far plane (`Camera::setDrawToFarPlane`, off by default) has that plane at a depth of 0.000101 in place of 0 (`drawnToFarPlane`, `kDrawnFarDepth`): each depth `d` becomes `0.000101 + (1 - 0.000101) d`, by the third row of the projection. No shader changes. The scene tells the renderer before `setViewProjection` (`RenderSystem::setDrawToFarPlane`), and each renderer takes its frustum from the projection as the camera gives it and draws with the other one, so what is culled against the far plane is culled where the camera has it, and every pass that rebuilds a position from a depth uses the inverse of the matrix that made the depth. That projection also moves the place the GPU clips at, past the far plane: to 111 m with planes of 0.1 and 100 m, and to nowhere with a far plane of 1000 m. So such a camera's depths are cleared to 0.0000999 in place of 0 (`kDrawnClearDepth`, `sceneClearDepth`: the geometry pass of each renderer, the passes that keep depths of their own from the camera's view, and on WebGPU the copy of the depths the shaders read). That is still nothing drawn to every pass, and the depth test leaves out whatever is past the far plane: the opaque, which the lighting would have taken for the background, and what only that test hides, the transparent meshes, the particles and a liquid's surface. Of a thing that crosses the far plane, what is behind it shows until its depth comes down to that: 0.1 % farther with planes of 0.1 and 100 m, 1 % farther with planes of 0.1 and 1000 m. The geometry pass is begun before the scene names the frame's camera on Vulkan and OpenGL, so a camera that turns the option on or off is cleared for a frame as it was before.

### Lights

The scene stores every light. Each frame keeps the directional lights, then the point and spot lights whose volume meets the camera frustum, nearest first, and submits at most 512 (`kMaxLights`). The first 16 of those can cast shadows (`kMaxShadowLights`); the rest illuminate without a shadow map.

OpenGL and Vulkan read the lights of a pixel from a clustered grid of 16 by 9 tiles and 24 depth slices (`LightClusters.h`).

### Shadow atlas

On all three renderers every shadow map of a frame is a square tile of one depth image, 8192 by 4096 (`ShadowAtlas.h`). The image is 128 MB whatever the scene holds.

What each light asks for, by the light's own quality:

| Light | High | Medium | Low |
| --- | --- | --- | --- |
| Directional, per cascade | 2048 | 2048 | 2048 |
| Spot, one tile | 2048 | 1024 | 512 |
| Point, six tiles | 1024 | 512 | 256 |

Those are the sizes at the global shadow quality High (`graphics.shadowQuality`, `RenderSystem::setShadowQuality`, `ShadowAtlasLayout`). The other global qualities:

- Medium halves the image on each side, 4096 by 2048 and 32 MB, and every tile in it, so the atlas packs the same way with a quarter of the texels to draw.
- Low is Medium with two cascades, 16 m and 64 m. The sun's shadow fades out over the 64 m map's outer ring (`directionalCascadeShadow`) instead of ending at its edge, about 50 m ahead of the camera.
- The sky occluder keeps its 256 m map at any quality.

When the frame asks for more than the image holds, the largest tile that can still shrink is halved, the later light first. A sun keeps its 2048 while a spot or a point light can give way, then halves its cascades too, down to 512. Only with every tile at its smallest does a light lose its shadow.

A change of quality between frames makes the image again and draws every map anew. OpenGL keeps the image when only the window or the render scale changes.

### Shadow atlas on WebGPU

WebGPU has the same atlas, packing and content keys (`shadowPass`). Its light passes read it through the desktop's shadow includes:

- `scene_light_frame.glsl` holds the matrix and tile of every map in its frame block, as the Vulkan block does, and defines how the includes read the atlas.
- A compare is at level 0 (`MH_SHADOW_COMPARE`), since WGSL allows an implicit-level compare only in uniform control flow.
- The PCSS loads the stored depth (`MH_SHADOW_DEPTH`). It is turned on for the sun alone (`MH_SHADOW_PCSS_ON`), the light whose mask carries it on the desktop.

Drawing the tiles:

- A render pass clears a whole image, so a tile is cleared by a triangle through its viewport that writes depth 1 (`shadow_clear_view.frag`).
- The casters are depth only, with the desktop's raster bias.
- A point light's fragment writes the distance to the light (`shadow_point_view.frag`).
- A cutout or a masked face goes through `shadow_clip_view.frag`; a masked face takes two draws, as on the desktop.

### Shadow cache

A tile keeps its place while its light casts at that size. The renderer keeps a key of what the tile was drawn from: its matrix, and for every caster in its frustum the mesh and the version of its vertices, its world matrix, LOD fade, dissolve, and cutout texture. A map whose key has not changed is not drawn.

- A light that does not move, over geometry that does not move, is drawn once.
- A cascade is drawn again when the camera moves it by a texel or a caster in it changes.
- A skinned caster adds its pose: a hash of the palette it is drawn with (`shadowPoseKey`). A character that stands still, or an animation held on a frame, leaves the maps it is in as they are; one that moves redraws them.
- The 256 m cascade lets casters that moved wait up to four frames.
- On a frame that draws no map, OpenGL does not touch the state of the pass.
- WebGPU keeps the same keys.

### Directional shadows

A directional light uses three texel-snapped orthographic cascades, 16 m, 64 m, then 256 m, each a tile of the atlas.

- Each cascade is centred ahead of the camera, by 0.6 of its half-extent along the view direction (`shadowFocus`), so less of the map lies behind the view.
- The part of the view direction that runs along the light is dropped, so the depth window stays centred on the camera.

Every visual style reads the same shadow value. The first directional light writes it to an R8 screen mask.

### Shadow filtering

On all three renderers the depth sampler compares in hardware with a linear filter (`sampler2DShadow` on the atlas). One tap is the weighted compare of the four texels around it and returns a lit amount from 0 to 1. A Vulkan device that cannot filter D32 linearly keeps the compare on the nearest texel.

- A light's shadow is Hard or Soft, and has a quality of Low, Medium or High.
- Hard is one tap.
- Soft averages a disk of taps: Low 4, Medium 8, High 16.
- Each pixel turns its disk by its own angle, from interleaved gradient noise, so the steps a few taps leave across a penumbra come out as a fine grain and not as bands. Under TAA the angle also changes every frame, and the resolve averages the grain away.
- The disk radius is a length in metres: 1.2 cm, 2.4 cm, and 3.5 cm. The penumbra keeps its width from one cascade to the next.
- The radius is capped at 1.5, 3, and 4.5 texels so the taps still overlap. The 16 m cascade and a spot sit at the cap. On the 256 m cascade the radius is under one texel and the linear compare is the whole penumbra, about 12 cm.
- Spots use that disk.

### Sun penumbra (PCSS)

The sun at Soft and High hardens toward its occluder (PCSS, `shadowSunPenumbra`).

- The pass that draws its screen mask reads the atlas a second time as plain depth, looks for occluders in 16 taps around the receiver, and sizes the disk from how far toward the light they are.
- The light is a disk as wide in the sky as its `angularDiameterDegrees` (2 by default, a radius of one degree; the real sun is 0.53).
- The penumbra widens by the tangent of half that angle for each metre between occluder and receiver. By default that is 1.75 cm a metre: one texel where a wall meets the floor, 3.5 cm under a head 2 m up, and 12.5 cm, the most at any angle, under a roof 7 m up.
- The shaders read that tangent from `lightSpot.w` (`lightSunSpread`, `MH_SHADOW_SUN_SPREAD`). 0 leaves the one-texel disk.
- A texel counts as an occluder only inside the cone that disk opens from the receiver, which keeps the receiver's own slope out of the search.
- The filter then takes 8, 16, or 32 taps by its radius.
- The 16 m and 64 m cascades do this. The 256 m cascade, whose texel is 12.5 cm, keeps the plain disk, and so does a directional light other than the one that writes the mask.

### Point light shadows

Point lights use the same sampler on a disk of 4 or 8 taps across the direction to the light (4 at Low and Medium, 8 at High), turned by the pixel as the other disks are.

- A tap picks the face it points into and goes through that face's matrix. The faces are drawn 92 degrees wide, so a tap at the edge of one still reads its own tile.
- Each tap compares the depth the receiver's own plane has along its direction, less a quarter of its distance from the centre for the face beside it in a valley. On a slope the disk therefore does not take the surface itself for an occluder (`cube_shadow.glsl`).

### Shadow bias

The shadow bias is a length in metres, sized from the texel the map covers at the receiver.

- A cascade or a spot moves the receiver one texel toward the light, and along its normal by the filter radius plus one texel as the surface turns away from the light (`directional_cascade.glsl`). A spot texel widens with the distance along its axis, so that bias follows it.
- A point light moves the receiver a texel and a half of its face toward the light, and as much along its normal as the surface turns away (`cube_shadow.glsl`). Its map holds the distance its fragment shader writes, with no raster bias, and its soft taps then follow the receiver's plane.
- The cascade and spot maps keep the slope-scaled raster bias of the shadow pass.

### Occlusion culling

Every opaque mesh in view asks whether its box was hidden (`Occlusion.h`). A mesh that a recent query found behind the scene's depth, with the camera still near where it stood, leaves the G-buffer and its overlay passes and stays a shadow caster.

- OpenGL and Vulkan draw the boxes after the opaque draws inside occlusion queries and read the counts back a frame later.
- WebGPU does the same in its geometry pass (`occlusion_box_view.vert`, each box from a storage buffer by the instance index). It resolves the counts into a buffer of a ring of three and maps it without waiting after the frame is submitted; the counts are read at the start of a later frame.
- A mesh whose box the camera is inside, or within a metre of, is not tested and always draws (`occlusionCameraTooClose`): the near plane cuts away the face of the box in front of the camera, and the faces left are behind the mesh itself.
- The WebGPU boxes carry a few steps of depth bias toward the camera, since a box is often its mesh's own faces and the two vertex stages need not round them alike.

### Frustum culling

- Opaque meshes are tested against the frustum when their draw is planned.
- Transparent draws are tested in `drawTransparent` (the mesh's box under its world matrix; a posed mesh is kept).
- `RenderSystem::boxInView` answers the same question for a box in world space before anything is built.

`ParticleEmitter::submit` asks `boxInView` with the box of its particles and trails, grown by the largest thing it draws at one and by where it emits from, and builds nothing when the answer is no. It also remembers the answer (`m_unseen`): `update` returns at once for an emitter that was out of view at its last `submit` and that `holdsUnseen` (it loops, and no prefab, sub-emitter, collision or physics body depends on its particles). Such an emitter waits as it was and goes on when it is seen again. An emitter that is never drawn is never held.

### Disney passes

Disney indirect light is a separate half-resolution gather, 0 to 4 bounces (the scene's `globalLighting.disney.indirectBounces`, or `graphics.indirectBounces` when the scene names none). It does not move the shadow edge. The gather is `indirect_gi.glsl`: each pixel of the pass traces 4 of 64 cosine-weighted directions, chosen by a 4x4 ordered pattern, and writes their mean radiance with its depth in the alpha. The apply step (`indirect_filter.glsl`) averages the 4x4 block around a pixel, leaves out texels at another depth and holds a texel to three times the block's mean brightness, then adds albedo times the result.

In the Disney style two passes read a copy of the HDR target after the light pass: the indirect light, once per bounce, and the screen reflection. A wrong pixel from the light pass therefore spreads: a NaN becomes a NaN in every pixel whose ray lands on it, and again on each bounce. Two rules follow:

- A light shader clamps a dot product at both ends before it goes into `pow` or `sqrt`. Two unit vectors that line up can give a hair over 1, and `pow` of a negative base is NaN.
- The screen reflection (`reflection_trace.glsl`) starts its ray off the face the pixel is on, whose normal it works out from the depth buffer. The G-buffer normal is the shading normal, and a normal map can point its reflection into the face.

### Disney passes on WebGPU

WebGPU runs Disney's passes after its light as the desktop does, in its order (`disneyAfterLight`): the skin scatter, the indirect light, the screen reflection, each over a copy of the lit picture as it stands (`m_sceneGrab`, the heat haze's), then the distance fog.

They are the desktop's shaders (`skin_scatter.glsl`, `indirect_gi.glsl`, `reflection_trace.glsl`) in WebGPU wrappers (`skin_scatter_view.frag`, `indirect_trace_view.frag`, `indirect_apply_view.frag`, `reflection_screen_view.frag`, `distance_fog_view.frag`). Three things differ:

- The G-buffer runs its rows top first and the lit picture the other way. Each include reads the lit picture through `MH_LIT_UV`, and the indirect light reads the bent normal, drawn with the screen masks, through `MH_BENT_UV`. The desktop leaves both at the uv.
- The G-buffer has no stencil. A `gbuffer_skin` mesh writes 1 into the green of the depth colour, which is RG16F for it (`gbuffer_cube.frag`, style mode 3; every mesh writes 0 elsewhere, so a nearer one clears it), and the skin scatter discards every other pixel.
- The Disney light pass leaves out the fog that the other WebGPU lighting shaders end with, so the three passes read the picture unfogged and the fog covers what they add.

Each bounce of the indirect light has its own uniform block, since a buffer written twice in one frame holds the last write when the frame runs.

The screen reflection reads the light pass's frame block, cascade array and sky picture through texture and sampler objects of their own, whose bindings the WGSL compile keeps.

### Half-resolution transparent draws

A particle or sprite at least 16 pixels across on screen (`isLowFrequency`, `HalfRes.h`) draws at half resolution on all three renderers when its shader has a half variant (`halfResShaderName`: the plain transparent quad, `particle`, the two heat hazes).

1. Before the transparent pass the renderer writes, at half size, the range of the 2x2 depths under each pixel and, for a heat haze, the lit picture averaged.
2. The half draws go into a half-size target with no depth test, each fading where it is behind that range (`half_coverage.glsl`).
3. The transparent pass composites that target first, premultiplied, before its full-resolution draws.

A forward or skinned draw stays at full resolution.

On WebGPU it is `halfResPass`, with `half_view.glsl` for the texture group. The half target runs its rows as the lit picture does, so the depths' range (`half_minmax_view.frag`) turns the G-buffer's rows over. It reads the Depth32Float attachment itself, without a sampler, not the 16-bit depth colour.

### Soft toon style

The visual style `soft_toon` (`SoftToon.h`) is for a drawn look next to a scene that is lit normally: a character in two flat tones with a soft edge between them, on ground and walls lit like any matte surface.

It has no G-buffer shaders of its own. It draws the Toon style's materials, so a material made under one style works under the other. Only the lighting pass differs (`lighting_soft_toon.frag`, `soft_toon.glsl`).

Lighting:

- Each material has a Cel, 0 to 1, the value the Toon style reads as its rim (the roughness slot). At 0 the surface takes a light by the angle it meets it at; at 1 it is either in the light or out of it; between them the two blend.
- The scene sets the rest (`globalLighting.softToon`): where the tones meet, how wide the edge is, a rim, and a shade colour.
- Out of a directional light a surface keeps that light times the shade colour. Shade is the albedo tinted and never black, and the side that faces away and what lies in a cast shadow are the same tone.
- A point light or a spot leaves nothing where it does not reach.
- A lit surface has the weight of the Toon style's brightest band, so a scene is as bright in one style as in the other.

The style runs on OpenGL, Vulkan and WebGPU. WebGPU has its own copies of the lighting shader and of the line (`lighting_soft_toon_view.frag`, `outline_hull_view.*`) over the same shared functions. The scene's settings ride in its frame block after the sky, and its one G-buffer shader multiplies the albedo by the vertex colour in every style.

#### Ink line

A drawn surface has an ink line (`outline_hull.glsl`). One more pass draws the back faces of the mesh, each vertex pushed out on screen along its normal, in the albedo times the scene's `ink` colour: the line on skin is brown and the line on blue cloth is dark blue. The front faces hide all of it but what sticks out past them: the silhouette, and where one part of the mesh passes in front of another.

- The width is the scene's `line`, in pixels of a picture 1080 lines high, times the material's Cel. A Cel 0 material has no line.
- A material has its own share of the line (`Material::lineWidth`: 1 the scene's, 0 none, up to 4), which the draw plan multiplies into the width.
- The push is scaled by how far the normal lies across the view, so a vertex whose normal points at the camera stays where it is.
- The hull is drawn 0.4 % of its distance further away, so it never wins against the surface it lies on.
- Past 8 m the line thins with the distance.
- A cutout, a double-sided material and the terrain have no line.

The pass runs with the transparent draws, unlit and opaque, and writes its depth, so the passes after it find the line at its mesh's distance. The depth of field then keeps a line in focus with its mesh.

- OpenGL and Vulkan copy the camera depth again into the copy those passes sample (`copyDepthForLighting`, `resolveDepthForLighting`) when a line was drawn.
- WebGPU draws the hull once more into the G-buffer's depth colour (`hullDepthPass`, with vertex stages compiled without the flip of Y).

#### Ink line motion

After the transparent pass, the hull of a mesh that moved or changed its pose is drawn into the motion target (`motion_hull.vert`, `drawHullMotion`). It is pushed in this frame and in the last with the matrix and palette the mesh's own motion used, over the line's depth and pulled 0.2 % nearer to pass it. Temporal anti-aliasing therefore reprojects the line with its mesh and not with what is behind it.

- On Vulkan that pass is `motionLoadPass`: the motion pass loaded instead of cleared, with the same dependencies so the motion framebuffer serves it.
- On WebGPU it is `hullMotionPass` at the end of the transparent pass, after the line's depth pass (`hullDepthPass`) wrote that depth into the G-buffer's, with the line's own uniform block and palette.

#### Hull normals

The hull is pushed along normals of its own (`computeHullNormals`): at every place of the mesh, the sum of the different normals there. A mesh with hard edges, whose vertices are split one per face, gets a closed line of the asked width instead of one thin and open at the corners. A smooth surface, and a seam of its texture, keeps its normals.

- OpenGL and Vulkan pack them as snorm8 into the three bytes of padding after `bitangentSign` in `GpuVertex` at a static mesh's upload. The line's pipeline reads those four bytes on location 8 (yzw).
- A mesh refilled every frame, and Vulkan's unpacked `mh::Vertex` layout, leave the vertex's own normal.
- WebGPU, which uploads `mh::Vertex`, makes a separate snorm8x4 buffer per mesh the first time it draws a line (`mhMeshHullNormals`) and binds it on the slot after the skin's.

#### Vertex colours

A mesh can carry vertex colours, and the Toon surface shaders, which Soft toon and Toon share, read them.

- rgb multiplies the albedo, for painted occlusion or a tint.
- The ink line takes the same tint and uses alpha as the share of the material's line that vertex has, so a line can thin out and stop.
- The importer reads the first colour set of a glTF, FBX or OBJ file. A mesh that has any is written with the 64-byte vertex layout, which keeps colour (`docs/mesh-format.md`). Other meshes are white with alpha 1.
- On Vulkan only the pipelines of those two shaders are given the colour attribute.

### Pencil comic style

The visual style `pencil_comic` (`Pencil.h`) is a pencil drawing filled with opaque paint: a thin dark line, flat tones with a brushed border between them, colour up to the edge of the picture.

- It has no shaders of its own. It draws the Watercolor comic materials with that style's G-buffer shaders and `lighting_watercolor` (`visualStyleIsPainted` is true for both).
- Its settings (`globalLighting.pencil`) go in the same style block. The first number is its count of tones, which is 0 under Watercolor comic; that is how `watercolor.glsl` knows which of the two it paints.
- The tones are cut from the light. A noise read at the world position moves the border of a cast shadow, so it stays on the surface as the camera moves.
- The shade colour is also painted over the picture in the display range, so it shows under a strong ambient light.
- The pencil runs along depth and normal edges and where the albedo steps.
- Its sky is painted full, with clouds in two flat tones on a layer far above, read from the direction of the pixel so they stay in place as the camera turns.
- The last pass of the frame draws no sheet of paper for it.

### Face shade

A Toon material can keep a face out of the shade its own normals would give it (`FaceShade.h`, `face_shade.glsl`): no shadow from the nose or the cheeks, one clean edge between light and shade, or one tone.

The G-buffer has no channel free to tell the light pass which pixels are a face, so nothing new reaches the light pass. Instead the Toon G-buffer shaders (`gbuffer_toon`, `gbuffer_toon_cutout`, and WebGPU's one `gbuffer_cube`) bend the normal they write toward the normal of a simple shape. The light, the highlight, the rim and the reflections all read the bent normal.

A Toon material keeps its shader under every style but Watercolor comic, so it bends its face under them all.

#### Material values

| Value | Meaning |
| --- | --- |
| `faceShade` | How much; 0 is off. |
| `faceFlat` | 0: a sphere round the face, one clean edge that moves with the light. 1: a plane facing forward, the whole face one tone. |
| `faceMask` | A texture slot whose red channel multiplies `faceShade`, so a texture says which part of a surface is the face. |

The Toon shaders' slot table (`VisualStyle.cpp`) also lists `metallic` (Specular map) and `roughness` (Rim map; the Cel map under Soft toon). The shaders always read those two as textures, and every backend binds the material's map there or a texture of its value, so a map replaces the value texel by texel. An import under a Toon style leaves them empty; it does not fill them with PBR maps.

#### The shape

The shape comes from the mesh, in its bind pose (`meshFaceFrame`, kept per mesh content and index range).

- It is built from the vertices of the drawn range.
- When the mesh has a skeleton with a head bone (`meshHeadBinding`: a node named Head, `mixamorig:Head`, `J_Bip_C_Head`, and so on; not HeadTop_End, Forehead or Eye) and at least 8 vertices are bound to it by half their weight, only those vertices count. One material for a whole character still gets the head's shape.
- When the head is not bound, the head is the skeleton node whose name scores best. When too few vertices are on the head itself, those on the head or on nodes under it count.
- The centre is the middle of their bounding box.
- Forward is their mean normal where it is clear (a face that is its own part) and +Z otherwise, the way a glTF or FBX character faces, since a closed head's normals cancel.

The parts of one face share one shape. Every drawn range on the same head of the same skeleton (the head's path and the bind pose of the nodes up to the root) adds its vertices, posed by the skin's bind palette so that parts stored in different spaces meet. Each part draws that shape taken back through its main binding into its own mesh space. A part joins when it is first drawn.

The vertex shader works out the shape's normal from the bind position and turns it with the skin (`mhSkinDirection`) and the model, so a face turns with the head. The fragment shader mixes the normal toward it, after the normal map, by `faceShade` times the mask.

#### Backend bindings

The draw plan (`planMeshDraw`) builds the two vectors (`FaceShadeBlock`) for a Toon shader only.

| Backend | Vectors | Mask |
| --- | --- | --- |
| OpenGL | `uFaceShade[2]` | Texture unit 4. |
| Vulkan | The bytes of `terrain0` and `terrain1` in the geometry push constants, which a Toon shader does not use (a non-terrain draw writes zeros there, `drawMesh` and `drawMeshInstances` alike: the block's own defaults are the terrain's, and would read as a face shade). | A fifth binding of the material descriptor set (null is filled with the albedo for the sets whose shaders do not read it). |
| WebGPU | `surface3` and `surface4`, appended to the draw's block. | A fifth texture and sampler pair in the material group. |

#### Face shadows

The face does not shade itself. Where the shape lights it half or more (`faceShade` times the mask's red, 0.5 and up, `faceShadowCast`), it casts into the shadow maps pushed back along each light by `kFaceShadowPush`, 4 cm. Its nose, brow and cheeks, nearer than that to what they would shade, throw no shadow across it. Its chin still shades the neck and the face still shades the ground. Hair and everything else shade the face as any surface.

- The draw plan decides it once (`MeshDrawPlan::faceShadow`: Full, Pushed or Masked).
- Each backend moves the draw's world matrix for each light (`faceShadowWorld`, `Render/ShadowMaps.cpp`): along a sun's direction, which keeps every point on its own ray, and away from a spot or a point light toward the draw's centre, a few millimetres off each point's ray at a face's size.
- A masked face is two draws through `shadow_cutout`: with its `faceShade`, the parts under 0.5 (an ear) cast as any surface; with minus it, only the face, pushed. This holds for sun and spot on all three renderers. A point light has no clipped shadow, so there the whole range is pushed.
- The shadow atlas key takes the face's amount, mask, sign and push.

### Skinned meshes

The draw path takes 128 skin bindings per mesh (`uBones[128]`, `skinning.inc.glsl`). Bindings past that are dropped and their vertices stay in the bind pose.

The model importer builds one binding list for the whole file, one entry per bone per mesh. `compactMeshSkin` keeps the bindings the vertices of one mesh use, in their order, and renumbers the joints, so a character of many meshes and more than 128 bones still fits when each piece uses fewer. The importer runs it on each piece (`takeSkinnedPieces`), and `Mesh::setSkin` runs it on a list longer than 128.

Some files store a skinned mesh's vertices in another space than its drawn bind pose, which the skin's offsets undo (a glTF mesh under a bone; the importer warns "Skin bind pose does not match the static mesh"). The frustum, occlusion and shadow tests use the mesh's box (`Mesh::bounds`), so `Mesh::rebuildBounds` takes the drawn bind pose's box (`poseSkin` with no clip, `deformSkinnedMesh`) when it disagrees with the stored positions' box by more than 1 % of its size. A mesh stored in its bind pose keeps its box exactly.

### Depth of field and vignette

A camera can have two passes in its post-process stack, `depthOfField` and `vignette` (`PostProcess.h`). Both are off unless the scene lists them. They run on OpenGL, Vulkan and WebGPU.

Depth of field is one pass over the lit picture, after the motion blur and before the tonemap (`depth_of_field.glsl`). On WebGPU it runs between bloom and tonemap and reads the depth the G-buffer kept as a colour. It works for a perspective camera only.

| Setting | Meaning |
| --- | --- |
| `focusDistance` | What lies this many metres along the view is sharp. |
| `focusRange` | Metres either side of that distance that are also sharp. |
| `blurRange` | Past the sharp band, the blur disc grows with the distance and reaches `maxBlur` this many metres further on. |
| `maxBlur` | The largest disc radius, in pixels of a picture 1080 lines high. It stops at 12. |
| `nearBlurRange` | When above 0, the blur in front of the band grows over this many metres, so something close to the lens can go soft faster than the background does. |

- The camera may name a node its focus follows (`Camera::setFocusNode`). Each frame `focusedDepthOfField` puts the distance along the view to that node in place of `focusDistance`, which is used while no node has the name.
- Each pixel looks at a golden-angle spiral of taps over the widest disc and takes a tap only if that tap's own blur reaches it. A blurred thing spreads over its neighbours and a sharp one does not.
- A tap behind the pixel is held to twice the pixel's own blur, so a soft background does not leak over a sharp figure in front of it.
- The taps are the cost, a read of the picture and a read of the depth each: 16 at the least, 32 at a radius of 6 pixels, 64 from 8.5 on.
- The distance of a tap comes from its depth and two numbers the CPU fits each frame (`Render/DepthOfField.h`), not from the matrix that rebuilds a position.
- The result is a target of its own, which the tonemap then reads.

The vignette is in the tonemap pass. The lit picture is multiplied, before the curve, by one minus `strength` at a corner and by one within 40 % of the way out.

### Colour grade

A scene can name a lookup table of its own (`globalLighting.grade`, `ColorGrade.h`): `lut`, an image of the project, and `strength`, 0 to 1. Every colour of the finished picture goes through it in the tonemap pass, after the GT curve and the engine's fixed 16-step table, and before anti-aliasing and the UI, which it does not touch.

The table image:

- It is a strip of N slices of N by N texels, N * N wide and N high, with red across a slice, green down it and blue picking the slice.
- 256 by 16 and 1024 by 32 are the usual sizes. Any N from 2 to 64 is read.
- The pass reads it between its texels by hand, eight texels a pixel, so the strip needs no filtering and no particular sampler.
- The scene loads the image the first time a frame asks, as plain numbers and not as sRGB colour. A file that is missing or is not a strip is logged once and leaves the picture ungraded.

Mixing:

- `strength` mixes the colour the table gives with the colour that went in, so a game fades a look in and out by moving it.
- A second table (`grade.blendLut`, `Scene::gradeBlend`, `ColorGradeBlend`) lets the grade cross from one look to another. The first table's colour is mixed toward the second's by `grade.blend`, 0 to 1, and `strength` of that replaces the picture's.
- With no first table each backend binds a neutral strip in its place, so the cross starts from the picture.
- `sceneGradeBind` (`Render/SceneGrade.h`) decides what a tonemap binds for the two tables, the same on every backend, and `applySceneGradeBlend` mixes them.

The tables and both mixes work on the colour as the screen shows it. The pass encodes the tonemap's linear colour to sRGB before the lookups and decodes it after, since the target encodes again (`gradeEncodeSrgb`, `gradeDecodeSrgb`). To make a table, grade a capture of the game and the neutral strip together in a paint program; the game then takes the same look. Scene Settings writes the neutral strip.

Backends:

- On Vulkan the table reaches the pass as a material descriptor set, so a table still in use by a frame in flight is kept like any material texture.
- WebGPU binds the scene's table next to the engine's in its tonemap pass and drops it when its texture is forgotten.

### Sky

A scene can turn on a procedural sky (`globalLighting.sky`, `Sky.h`): a zenith, a horizon, and a ground colour over the vertical, plus the disc and halo of the first directional light. It is off unless the scene asks for it. It runs on OpenGL, Vulkan, and WebGPU.

When it is on it replaces three constants:

- The pixels behind the scene show the sky along the camera ray instead of the camera background.
- The ambient light is a hemisphere, the sky's mean on a surface that faces up and the ground's mean on one that faces down, instead of the flat scene ambient.
- The Disney reflection fallback is the sky along the reflected ray, blurred by roughness and weighted by a fitted environment BRDF, instead of a fixed gradient.

`ambientIntensity` scales the light the sky gives without changing the sky the camera sees.

Without a picture (next section) everything is closed form in `sky.glsl`: no cube map and no prefiltered mips, a few instructions per pixel and no memory. Every style takes the background and the ambient. Only Disney has the reflection.

#### Sky occlusion

What stands above a surface blocks the sky from it (`occlusion`, on by default).

- The frame carries a hidden light, the sky occluder: a directional light that points straight down, adds no light, and casts a shadow. Only its 256 m cascade is drawn, which is the scene seen from above.
- A lighting pass reads that map with a wide filter, 16 taps over 4.5 texels, so the edge of a roof fades over about a metre.
- Under cover the ambient goes back to the scene's flat ambient and the sky reflection goes.
- The screen-reflection pass reads the same map, so a traced hit still replaces exactly what the lighting pass added.
- The occluder takes one of the 16 shadow slots. The clustered grid leaves it out, so no pixel walks it as a light.
- It knows only what is overhead: sky that enters a room sideways through a window does not light it.
- On WebGPU the occluder's map is a tile of its shadow atlas too, and its lighting shaders read it through the same `sky_visibility.glsl` (`mhSkyOccluderVisibility` in `scene_light_frame.glsl`).

### Sky picture

The sky can be a picture instead of its three colours (`SkyImage.h`). The keys are `globalLighting.sky.panorama`, or `.faces` keyed `right`, `left`, `up`, `down`, `front`, `back`, and `.rotation` in degrees.

#### Layout

The picture is one equirectangular panorama or six square faces of one size:

- The face slots `right`, `left`, `up`, `down`, `front` and `back` are +X, -X, +Y, -Y, +Z, -Z in engine axes, each seen from inside and upright. Up has its top edge toward -Z and down toward +Z.
- The panorama's top row is straight up and its centre column looks toward -X.
- The rotation turns the picture about +Y, counter-clockwise seen from above: at 90 degrees the right face shows toward -Z.

`testSkyImage` pins this layout.

Only 8-bit pictures are read (PNG, JPG, TGA, BMP). An HDR file is not read, so a photographed sun is clipped at white and the directional light carries its light.

#### The cube

The scene builds one cube from the files on the CPU the first frame it is asked for (`Scene::applySkyImage`), keeps it while the sky is switched off, and lets it go when another picture is named or `reloadSkyImage` is called. The six faces are built on six threads; the web build makes the cube on one thread.

| Levels | Content |
| --- | --- |
| Level 0 | The picture at a power-of-two edge from 128 to 2048. A face of that size is copied texel for texel, mirrored left to right, since the GPU cube table reads a face as seen from outside. A 4096 x 2048 panorama makes a 1024 cube. |
| Down to 128 texels | Level 0 made smaller in linear colour. |
| 64, 32, 16, 8 and 4 texels | Blurred for roughness 0.2, 0.4, 0.6, 0.8 and 1 with the Disney GGX lobe by filtered importance sampling, 64 samples a texel, from the 128-texel level and its chain. |

Nine spherical harmonics of the diffuse light come from the 32-texel level, folded with the cosine lobe over pi so they read like the three colours' ambient.

A 2048 cube takes 134 MB of RGBA8 sRGB on the GPU.

#### In the renderer

The renderer makes the cube (`RenderSystem::createSkyCube`, `GpuTexture::allocateCube` with every level given) and gets it each frame with `setSkyImage`.

The sky block is 20 vectors. Slots 9 to 19 carry whether there is a picture, its roughness level, the level the camera's view reads (log2 of face texels per pixel, so a picture larger than the screen is not sampled sparsely), the turn, and the harmonics times intensity.

`sky.glsl` then reads:

- The colour behind the scene from the cube.
- The ambient light from the harmonics, in every style.
- The reflection from the level of its roughness (the Disney fallback and the screen-reflection miss): up to 0.2 the picture made smaller, then the blurred levels.

The sky's intensity scales the picture, and `ambientIntensity` how much of it lights the scene. The ground colour is not used. The sun's disc and halo are still drawn over the picture where the first directional light points; `sunSize` 0 hides them, for a picture that has its own sun.

| Backend | Binding |
| --- | --- |
| OpenGL | Texture unit 12 (`uSkyCube`). |
| Vulkan | Binding 11 of the G-buffer set. |
| WebGPU | `scene_light_frame.glsl` declares the cube as a texture and a sampler of their own (GLSL bindings 8 and 9, which the WGSL compile puts at 12 and 13, after the four texture and sampler pairs it splits). |

Each backend binds a 1 x 1 blank cube when there is no picture, since the shaders declare it either way. On WebGPU the renderer fills the picture's slots of the frame block in `lightPass` and binds the cube or a 1 x 1 black one, which its screen reflection binds too (`reflectionPass`), so the fallback it replaces where a ray hits is the light pass's.

### Light shafts

A scene can have the sun light the air in beams (`LightShafts.h`; `globalLighting.lightShafts`, off by default: `intensity`, `density` per metre, `distance` in metres, `anisotropy`). They come from the shadow maps, not from the sun on screen, so they fall between trees and through windows with the sun behind the camera too. A point or a spot light can light the air as well.

The half-size pass (`light_shafts.glsl`):

- It walks each pixel's ray from the camera to its surface, or to `distance`, in 24 steps, each started a little later by interleaved gradient noise (turned by the frame under TAA, as the shadow filter is).
- At each step one hardware compare in the finest of the sun's cascades that holds the point says whether the light reaches it (`mhShaftLit`).
- What does is scattered toward the camera with a Henyey-Greenstein lobe of `anisotropy`, times `density`, the air's own fading on the way (`e^(-density t)`), and how much the scene's fog leaves seen between the camera and that point (`mhFogOpacity`).
- Under a height fog the air thickens and thins with the fog's height too.
- The half-size picture holds the light and, in alpha, each ray's length.

The full-size pass (`light_shafts_upsample.glsl`) brings it up with a tent over the 4 x 4 texels around each pixel, each weighed by how near its ray's length is to the pixel's, so the light of the open air does not run over the edge of what stands in front. It adds the result to the lit picture after the scene's fog and before the transparent draws.

Point and spot lights (`mhLocalShafts`):

- A light lights the air when its own `shafts` is over 0 (`LightData::shafts`, 0 by default), with the scene's shafts on: their density, distance and anisotropy are the air's, and their intensity multiplies the light's amount.
- `buildLightShaftBlock` lists the first six such lights of the frame, which are the nearest, by their index in the frame's lights. The march reads each light where the lighting shaders do (the parents' `MH_SHAFT_LIGHT_*`).
- Each is walked in 12 steps over the part of the ray inside its reach alone: its sphere, and for a spot the smallest sphere that holds its cone as well. A step takes the light as a surface there would (`mhLightVector`: its fall with the distance and its cone) and asks its shadow map with one compare, a spot's tile or the face of a point light's cube. A light with no shadow lights the air all round it.

The fog's shade (`FogSettings::shadow`, 0 by default) is the same march's:

- The fog pass has given every pixel the fog's whole colour. Each step of the sun's march takes back the share of the fog it stands for (the rise of `mhFogOpacity` since the step before) whose light does not reach it: the sun's glow by the sun's maps, when the glow's light is the sun that casts them, and the rest of the colour by the sky occluder's map (`mhShaftSkyOpen`). `mhFogColorParts` gives the two parts.
- So the march's picture can be under 0. The pass that adds it holds what it takes to what the fog gave that pixel (`mhShaftsOverFog`), since at the edge of something near the upsample may bring the shade of what is far.
- It runs with the light shafts off too, to the shafts' `distance`. A background the fog leaves clear (the `linear`, `exponential` and `exponentialSquared` modes) takes no shade.

The fog's light from point and spot lights (`FogSettings::lightGlow`, 0 by default) is the march of those lights: with it over 0 the block lists, after the lights that light the air, the nearest of the other point and spot lights in the places those leave of the six, so the lights that light the air are the same ones with the glow and without it; and each step gives the fog its share there (the same rise of `mhFogOpacity`) of the light as a surface would take it, by the light's shadow map, a quarter of it at a `lightGlow` of 1. A light that lights the fog alone has an air amount of 0. Before a background that the fog leaves clear (every mode but Height) the march adds what the fog takes of the lamps and not what it loses to the shade: no fog was given there to take from, and the lamps' light is light all the same.

The fog's own picture. The march writes two pictures (`mhLightShafts`): the light the next pass adds, and beside it what it took from the fog and gave it along the ray, with how much the fog covers where the march ends in alpha. The transparent draws and the liquids fog themselves, after that pass, with the fog in front of them alone, so they read the second picture (`mhFogLit` in `fog.glsl`): a draw takes as much of the change as its own cover is of the ray's, by the four texels round its pixel. The fog block says whether the frame has one (`setFogPicture`, the alpha of vector 6).

| Backend | The picture's binding |
| --- | --- |
| OpenGL | Texture unit 14 (`uFogShade`), bound for the transparent pass and the liquid pass. |
| Vulkan | Binding 2 of the frame set, which every transparent shader has through `fog_frame_vulkan.glsl`, and binding 5 of the liquid's set. One picture for each frame in flight, made with the targets (`ensureFogPictures`) and brought to its readable layout the first time, since the set is bound before any march. A new one is made before the old one is let go (`makeFogPicture`): when it cannot be made at the targets' new size the frame keeps the one it had and the march is left out of every frame while any frame is without its picture (the scene draws without the shafts, the shade and the lamps' light; marched in one frame in flight and not in the other, they would flicker). `beginFrame` asks again for each such frame every 64 frames, counted for each frame by itself, when that frame's commands are done. The frame block is sent again from the march's pass, where the picture is known. |
| WebGPU | Binding 6 of group 0 beside a draw's block (`transparent_block.glsl`), for the pipelines whose shader fogs its draw (`fogsItsDraw`), and binding 8 of the liquid's group. Its lit picture runs its rows the other way from the march's, so these shaders read the picture upside down (`MH_FOG_SHADE_FLIP_Y`). The draws are queued with their fog block before the march runs: the block says there is a picture from what asks for one, and the march's pass clears the picture when it has nothing to write. |

A pass drawn at half size reads a texel for a pixel (`MH_FOG_SHADE_SCALE`).

Limits:

- The shafts add light and do not darken what is behind them.
- The sun that casts them is the first directional light with shadow maps. A sun with no shadow has none.
- Past the sun's cascades (256 m; 64 m at the global shadow quality Low) the air is evenly lit.
- A transparent draw takes the fog's shade and the lamps' light in the fog by the share of its ray's fog that is in front of it, as if the shade lay evenly along the ray: one in the shade with lit fog behind it takes too little.
- The light the air scatters (the shafts themselves) is added before the transparent draws, which cover it where they are in front of it.

`RenderSystem::setLightShafts` takes the settings each frame, and each backend builds a `LightShaftBlock` of eight vectors with its sun, the sun's slot, the sky occluder's map and the camera (`buildLightShaftBlock`). All zeros, it skips the passes.

| Backend | Shaders | Block |
| --- | --- | --- |
| OpenGL | `light_shafts.frag`, `light_shafts_apply.frag` | A uniform array. |
| Vulkan | The same names under `shaders/vulkan` | Push constants, 128 bytes. The half-size target goes through the half pass, as the indirect light's does. |
| WebGPU | `light_shafts_view.frag`, `light_shafts_apply_view.frag`, over the separate scene frame | A uniform of its own. |

### Scene fog

A scene can fade what is far into a colour (`Fog.h`; `globalLighting.fog`, off by default).

There are four modes:

- `linear` has no fog before `start` and all of it at `end`, `exponential` covers `1 - e^(-density d)` and `exponentialSquared` covers `1 - e^(-(density d)^2)`. The three measure the depth `d` along the view and leave the background clear.
- `height`, the default, is a density at a world height that thins upward by `e^(-heightFalloff h)`, integrated along each ray from `start` metres in closed form. The horizon goes into it and the sky overhead stays clear.

Colour:

- With `skyColor` and the scene sky on, the colour is the sky's along each direction times `color`: the three colours, or the picture's nine harmonics (the picture blurred to its broad light).
- Below the horizon it is the sky at the horizon of that heading, because the sky lights the fog and the ground does not.
- `sunGlow` adds the first directional light's colour in a lobe toward it.
- `maxOpacity` caps the fog.
- `shadow` takes that light away where it does not reach; the light shafts' march does it (Light shafts).

`RenderSystem::setFog` takes the settings each frame, and each backend makes a `FogBlock` of 19 vectors once it has the frame's sky, lights and camera (`buildFogBlock`). `fog.glsl` reads it. `fogOpacity` in `Fog.h` is the same arithmetic for the tests.

Where it is applied:

- On OpenGL and Vulkan the lit surfaces and the background get it in one full-screen pass after the light and its reflections and before the transparent draws (`distance_fog.frag`, blended by its alpha with the HDR alpha left alone).
- On WebGPU, whose light is one pass, it is at the end of each lighting shader (`mhSceneFog` in `scene_light_frame.glsl`). Disney is the exception: its skin scatter, indirect light and screen reflection come after its light, so a pass of its own follows them (`distance_fog_view.frag`).
- Every transparent shader then fogs its own output by how it blends into what is behind it (`mhFogForward`, `Render/FogBlend.h`): a premultiplied draw takes its share of the fog, an added one only loses light, a multiplying one goes back toward 1, and a distortion, which shows the already fogged picture behind it, is left alone.
- The reactive fog volumes, the UI and the editor's gizmos are not fogged.

How the fog block travels:

| Backend | Block |
| --- | --- |
| OpenGL | A uniform array. |
| Vulkan | At the end of the frame block. The transparent shaders declare that block through `fog_frame_vulkan.glsl`, and their blend code is a specialization constant of each pipeline. |
| WebGPU | At the end of the frame block and of each draw's block (`transparent_block.glsl`). |

### Temporal anti-aliasing

`graphics.antiAliasing` `taa` replaces SMAA and its one-frame resolve on all three renderers.

#### Jitter

`setViewProjection` moves the projection by a part of a pixel, one of eight Halton offsets (`TemporalJitter.h`), and the whole frame is drawn with it. The renderer also keeps the view-projection without the offset. Only three passes know the offset is there:

- The resolve reads the history with the matrices that carry no offset.
- The motion pass puts this frame's offset on the previous position, so the two positions differ by the motion alone.
- The outline mask is drawn without the offset, because the ring goes on the resolved picture.

#### Resolve

The resolve (`taa_resolve.glsl`) runs after the tonemap, on the display-linear picture, and blends it into a history: two RGBA16F images at the size of the picture, written in turn.

- It reads the history where the pixel's surface was a frame ago: from the motion image for a mesh that moved and from depth for the rest. A still camera reads each history texel in place.
- A history colour outside the spread of the current 3x3 block is pulled back to it. There is no history depth.
- The last pass sharpens the history onto the screen. The UI draws after it and never enters the history.
- Textures are not biased toward a finer mip.

Vulkan keeps the one-frame resolve's history per frame in flight, and the TAA history as a single pair: a frame has to read what the frame before it wrote, whichever slot that was, and the queue runs frames in order. Under `taa` the Vulkan motion pass therefore writes red and green against the last frame presented and not against the slot's own last frame.

#### Render scale

Render scale (`graphics.renderScale`, under `taa` only) is why the renderers keep two sizes.

| Size | What uses it | OpenGL | Vulkan |
| --- | --- | --- | --- |
| The scene's (the picture's times the scale) | The G-buffer and every pass up to the tonemap. | `m_width` by `m_height` | `m_renderExtent`, `setRenderViewport` |
| The picture's | The history, the last pass, the UI, and a capture. | `m_outputWidth` by `m_outputHeight` | The swapchain's extent, `setSwapchainViewport` |

- `framebufferWidth` and `framebufferHeight` return the picture's size.
- A pass that draws the scene must use the scene's size.
- The resolve brings the frame up: a pixel of the picture takes the frame's texel nearest to where the jitter put its surface and counts it by how near that sample fell. The jitter cycle is longer the smaller the frame (`taaJitterCount`).
- A still pixel is built only from samples taken on it. One the camera moves is also refreshed from the frame read between texels. One the motion pass drew is treated as any pixel that moves.
- The renderers make their targets again when the scale or the mode changes.

#### Motion pass

The motion pass draws a mesh when its world matrix or its pose changed.

- Each renderer keeps the skin palette every instance had in the history's frame (`MotionPoses`, `Render/MotionPose.h`). On Vulkan there is one per in-flight slot and one for the last presented frame, beside the previous worlds.
- The palette is uploaded as a second palette block: OpenGL `SkinBonesPrev` on uniform binding 3; Vulkan the skin set again as set 1 at that offset.
- `motion.vert` skins the previous position with it, so a limb that moves while its node stands still has its exact motion.

Motion blur streaks only a mesh whose world matrix changed, though its vector carries the pose's motion too. The blur gathers along each pixel's own motion and stops at the silhouette in a hard edge.

#### On WebGPU

WebGPU runs all of it with the same includes (`motion_view.vert`, `motion_skin_view.vert`, `motion_hull_view.vert`, `temporal_view.frag`, `taa_resolve_view.frag`, `taa_present_view.frag`, `motion_blur_view.frag`).

- It keeps one history, the last frame presented, as Vulkan does under `taa`.
- Every resolve reads its images with the top row first: the tonemapped frame, the G-buffer's depth colour (its red, 16-bit float) and the velocity.
- The motion pass draws the velocity over the G-buffer's depth with the G-buffer's own matrix (`screenClip`), and its previous position through the unflipped Vulkan clip. It is tested GreaterEqual with a few steps of bias, not Equal, since its shaders and the G-buffer's are not invariant.
- Only the motion blur reads the HDR, whose rows run the other way (`MH_BLUR_HDR_UV`).
- The jitter goes into `m_projection`, which every WebGPU matrix derives from.
- The render scale goes into the size of the G-buffer and every target up to the tonemap (`fitRenderSize`). The histories, the picture and the UI keep the window's size.

### Automatic instancing

Nothing in a scene or in `drawMesh` changes for instancing: the grouping is automatic on all three renderers.

#### Vulkan

The opaque queue is sorted by bucket, pipeline, material textures, mesh, and then the rest of the draw. Consecutive draws that differ only in their world matrix become one instanced draw, in the depth pre-pass and in the base pass. The shadow pass does the same for the casters each cascade or cube face keeps.

- Each instance is one record in a per-frame vertex buffer on binding 2, at instance rate, 65536 records per frame: the world matrix, and the clip matrix for the camera passes. `instance.inc.glsl` reads them.
- A single draw uses instance 0 and keeps its push constants.
- A skinned mesh has its own palette and stays a single draw.
- When the buffer is full the remaining meshes draw one by one.

Two rules keep depth-equal passes exact:

- The clip matrix in the record is the one the CPU computes for a single draw, copied, not a product the shader makes. A pass that draws a mesh again over the depth its base pass wrote (the highlight and dissolve-edge overlays, motion vectors, the outline mask) sends that same matrix and tests against that depth, and a product made on the GPU differs from it in the last bit.
- Every vertex shader of those passes declares `invariant gl_Position`, as the base pass does. The qualifier also stops the compiler from fusing a multiply and an add, so with it on one side only the two positions disagree.

A shadow pass has nothing drawn over it, so its batches multiply the light's matrix by the world matrix in the shader.

#### WebGPU

The grouping is made in the passes. An opaque unskinned draw has no uniform block of its own.

- `geometryPass` sorts the frame's draws by block (the material's vectors), material textures, mesh and index range.
- It writes one `InstanceMatrices` a draw (world and the CPU's clip matrix, for the same reason as on Vulkan) into a per-frame vertex buffer in that order with a single queue write.
- It draws each group of equal neighbours with one `DrawIndexed` whose first instance is the group's first record (`gbuffer_cube_batched.vert`).
- Draws that share a block share one uniform buffer, whatever their mesh.
- Each shadow tile does the same for its casters through the instanced shadow pipelines `drawMeshInstances` made. A caster pushed back from the light (a Toon face with no mask, the coarse form of a virtual mesh) goes in with the others: its record holds the world it casts with into that tile's light.
- Skinned meshes, terrain, and cutout or masked face shadows stay single draws.
- Under a painted style each object carries its own key in the block, so nothing groups there.

#### OpenGL

`flushOpaque` marks the unskinned, non-terrain draws whose program has a batched form and sorts them next to their equals. The first draw of each run draws the run with `glDrawElementsInstanced`, in the depth pre-pass and in the base pass. Each shadow face does the same for its casters, those pushed back from the light among them (a Toon face with no mask, the coarse form of a virtual mesh): the record of one holds the world it casts with into that face's light. Skinned, cutout and masked face casters stay single draws.

- The batched form is the program's name plus `@batched` (`OpenGLProgram::setBatched`): the text of the vertex shader with `uMVP` and `uModel` (`uWorld` in the shadow shaders) read from a buffer texture, one `InstanceMatrices` an instance starting at `uBatchBase`. No mesh's vertex array changes.
- The G-buffer, depth pre-pass, motion, outline mask and overdraw vertex shaders declare `invariant gl_Position`. The base pass, the motion vectors and the outline mask test their depth for equality against a position another program made, and a batch has to come to the single draw's position to the last bit.
- Painted styles do not batch.

### Mesh instances

`MeshInstances` (`MeshInstances.h`, a node object, `"type": "meshInstances"` in a scene file) is one library mesh drawn many times. It holds a mesh id, a library material id for each sub-mesh, and a list of copies, each a position, a rotation and a scale in the space of the node (`"instances"`, nine numbers a copy: position, rotation in degrees, scale).

It is the explicit side of instancing. The automatic one still walks, culls and sorts every node; the copies of a `MeshInstances` are not nodes and do not pay that cost per copy.

- `Scene::submitEffects` resolves the ids and calls `submit`.
- `submit` keeps the copies' world matrices, worked out again on the job pool when a copy or the node moves.
- It writes them as `InstanceMatrices` into one compute buffer. They are written again when the camera moves too, because a record holds the clip matrix.
- It makes one `drawMeshInstances` run for each sub-mesh, with a `stillKey` so shadow maps keep static copies.
- On a renderer with no compute it calls `drawMesh` once a copy, which the automatic instancing then groups.
- The compute buffer is the renderer's. `Scene::destroyGpu` gives it back (`releaseGpu`) before the renderer goes, and the next `submit` makes it again.

The copies are not nodes. They have no collider, no behaviour, no picking, no culling of their own, no outline, highlight or dissolve, and no level of detail (a node far away draws its coarse mesh; a copy always draws the authored one). Only opaque materials are supported.

### Virtualized geometry

`VirtualGeometry` (`VirtualGeometry.h`, a node object, `"type": "virtualGeometry"` in a scene file with `"mesh"`, `"materials"`, `"pixelError"`, `"castShadows"` and a mesh's `"dissolve"`, `"dissolveStyle"`, `"dissolveEdge"`, `"highlight"`, `"highlightColor"`, `"outline"` and `"outlineColor"`) draws a virtualized mesh (Virtualized mesh, under Assets): each frame the GPU takes the clusters a view needs and draws their triangles itself, in compute. The scene reads the mesh's `.mhvmesh` the first time the node is drawn, once for every node of that mesh (`Scene::virtualMeshData`); code may hand the clusters in (`setData`).

`VirtualGeometryPass` (`Engine/src/VirtualGeometryPass.h`), one a scene, holds every mesh's clusters in three compute buffers they share (vertices, clusters, and links: each cluster's vertices and triangles). The record of every cluster is written when a mesh is first drawn; its vertices and links come by the page (Pages, below). `Scene::submitEffects` adds each instance whose box is in view, and the pass queues the frame's work (`virtual_types.glsl` has the layouts):

1. The instances and their materials are written: for each instance its clip and world matrices, the eye in the mesh's own space, where its mesh's tree of pages is, and where its candidates start.
2. `virtual_clear`: no pixel has a depth.
3. `virtual_walk`: the candidates, which are the clusters of each instance the cull has to look at (The tree of pages, below).
4. `virtual_cull`, the first phase, a thread a candidate. A cluster is taken when its own error is seen under `pixelError` pixels and its parent's is not, and its sphere touches the view. It goes into the visible list, in one of two parts: with triangles under 12 pixels a side, the part drawn in compute; with larger ones, or cut by the near side, the part the rasterizer draws. A cluster that was behind what the last frame drew is not taken: it is set aside (Occlusion, below).
5. `virtual_raster`, a thread a triangle: each pixel keeps the nearest depth with an atomic maximum of the depth's bits.
6. `virtual_pyramid`, `virtual_cull` again and `virtual_raster` again: the second phase, which takes and draws the clusters set aside that this frame's depths do not hide.
7. `virtual_raster` once more, every cluster drawn again the same: a pixel takes the identifier of the triangle whose depth it kept. There are no 64-bit atomics on WebGPU, so depth and identifier cannot be written together.
8. `RenderSystem::drawVirtualGeometry`, inside the G-buffer pass after the meshes, once for each material: the rasterizer's part as an indirect draw with no vertex buffer (`virtual_hw.vert` reads the same buffers; the instance count is the GPU's), then a triangle over the picture (`virtual_resolve.frag`) that finds each pixel's triangle from its identifier, works out where on it the pixel is, and writes albedo, normal and the depth kept. A pixel of another material is discarded.

The tree of pages. The cull does not look at every cluster of every instance in view: a frame's work grows with what is drawn, and a mesh seen from afar costs a few tests whatever its size.

- The clusters of a page share the sphere and the error of the coarser form that replaces them, so one test says for all of them whether that form is fine enough from the eye. When it is, it is for every finer page under it too: a parent's sphere holds its children's and its error is no smaller. That sphere also holds every triangle of the page and of the pages under it, so a page whose sphere is out of the view has nothing in it either.
- `VirtualGeometryPass::buildPageTree` hangs the pages of a mesh in a tree when the mesh is first drawn: each from one of its parents (`VirtualPageLinks`), the one of least error among those whose sphere holds its own, and page 0 at the root. Nothing of it is in the `.mhvmesh`. A page with no such parent, one more than 48 pages down, and one whose clusters do not share one parent (never a cook's) hang from the root, and the last always passes: whatever the data, the walk leaves out no cluster the cull would take.
- The tree is words in a buffer every mesh shares (`virtual_types.glsl`): the nodes in the order of a walk that goes down before it goes across, each with how many nodes on the first one not under it is, so a node that fails is stepped over with what hangs from it. A node has 64 clusters at most (a page with more takes several nodes in a row). The nodes are cut into spans of up to 64 nodes and 512 clusters, each with the list of the nodes its first node hangs from.
- `virtual_walk.comp` has a thread for each span of each instance. It tests the nodes above its first node from the top down, and when one fails goes on from the first node not under it, which for a mesh seen from afar is past the span's end. Then it goes along the span and writes the clusters of the nodes that pass into the list of candidates, which the cull reads in place of every cluster.
- The walk and the cull of what it lists go in parts: the spans of some instances, in the instances' order, that have 4 194 240 clusters between them (`VirtualGeometryPass::addWalkSpans`), each part's cull after its walk. That is how many candidates a dispatch of the cull over every cluster takes, so a frame whose clusters are more than the visible list holds leaves out the same instances' with the walk as without it: the last ones'. A part's candidates start the list again, and each part has its own count in the list's first words.
- The list holds 524 288 candidates and is no limit. What a part lists past that, the walk's thread culls itself, with the cull's own code (`virtual_cull_body.glsl`), so nothing is left out for want of room; such a frame only costs more. `MH_VIRTUAL_CANDIDATES=<n>` gives the list room for n, to see that: the clusters taken are the same with any room. A frame of more parts than the list has counts for (two thousand million clusters in view) is not walked.
- The walk leaves a page out when its coarser form is seen at 0.999 of the error let go or less, and the cull, which tests each cluster again against 1, has the last word: the two never disagree by how each program was compiled.
- With 842 balls of 327 680 triangles in view (4.5 million clusters between them) the walk hands the cull 129 568 clusters, of which 48 348 are drawn and 12 497 hidden. The clusters taken are the same with the walk and without it. `MH_VIRTUAL_HIERARCHY=0` leaves the walk out, as does a renderer where `virtual_walk` does not build: every cluster of every instance is then a candidate, a thread each, which finds its instance by a search over where each instance's candidates start.
- `VirtualGeometryStats::consideredClusters` is how many the walk listed, of the `candidates` the instances have.

Rules that keep it whole:

- The G-buffer's depth is tested and written by both draws, so a mesh drawn the usual way hides the virtual geometry's pixels and is hidden by it, and lights, fog and styles see nothing new. Whether it hides its clusters too is the scene's to say (Occlusion, below).
- The compute rasterizer snaps corners to the rasterizer's steps of a pixel (`subPixelPrecisionBits`) and gives a pixel on an edge to the left or top edge's triangle, as the rasterizer does: a cluster drawn in compute and one drawn by the rasterizer beside it leave no pixel between them.
- An edge is worked out from the same end whichever triangle asks, so two triangles drawn in compute never both take, or both leave, a pixel.
- A triangle the near side cuts is cut there, in clip space, into one or two.

`RenderSystem::virtualGeometryTarget` says whether the renderer draws it and how it lays a picture out: its size, the matrix the G-buffer is rasterized with, which way rows go, which side faces, which depth is nearest and where the near side is. The compute programs work in that matrix's clip space, so they are the same on the three renderers:

- Vulkan (`VulkanVirtualGeometry`): the parameters of a draw are push constants. Its two G-buffer pipelines write the stencil every mesh of that pass writes (a lit model, the skin's bit cleared), as OpenGL's draws do.
- What a material's G-buffer shader packs beside the albedo and the normal is one rule for the three, by the shader's name (`visualStyleSurfaceMode`, `VisualStyle.h`).
- OpenGL (`OpenGLRenderSystem::drawVirtual`): it needs the compute layer and a depth range of 0 to 1 (`glClipControl`, OpenGL 4.5 or `ARB_clip_control`). The three shaders are `shaders/virtual_*.vert` / `.frag`, with the same bodies (`virtual_resolve_body.glsl`, `virtual_hw_body.glsl`, `virtual_surface_body.glsl`).
- WebGPU, on the desktop and in the browser (`WebGpuRenderSystem::drawVirtual`): the matrix is `screenClip`'s, in whose space row 0 is the bottom since the vertex stage negates Y. `virtual_resolve_view.frag` and `virtual_hw_view.vert` / `.frag` take their parameters in a block and write that G-buffer's three colours.

Where the renderer does not draw it, and for a mesh with no `.mhvmesh`, the node draws the mesh whole with `drawMesh`.

Its shadow is cast by the coarse form of its mesh, not by its clusters:

- `Scene::virtualProxyMesh` makes the coarse form a `Mesh`, once for each virtualized mesh, and `submitVirtualGeometry` hands it to `RenderSystem::drawShadowCaster` for each material, whether or not the node is in view.
- `drawShadowCaster` is `drawMesh` for what is only a caster (`MeshDrawInput::shadowOnly`): the planner gives it its range and leaves it out of the view, so it reaches the shadow maps, their content keys and their batches as any mesh, and nothing else. Where a mesh that is seen fades between its two levels of detail (`Mesh::lodDraws`), what only casts takes the nearer of the two whole, with no fade: a fade is a number of each caster's own, and would make each caster between the levels a draw of its own.
- The coarse forms of the nodes of one mesh go into a shadow map together, in one draw for each part of the mesh at each of the two levels, whatever each node is pushed back by: on the three renderers a caster's record in the batch holds the world it casts with into that map's light. 256 nodes of a mesh of two parts take 4 draws a map at most: 13 for a sun's three cascades with the floor's, 5 for a spot light, 17 for a point light's six faces (Bench `T51`). A node that dissolves is a draw of its own.
- The coarse form stands out of the mesh where it cuts across a dip, and there it would shade the mesh under it. So it casts pushed back along each light (`faceShadowWorld`, as a Toon face) by twice `proxyError` times the node's scale: the shadow falls where it would, and the mesh under the coarse form is lit. From a spot or a point light the caster grows about the light's place instead (`casterShadowWorld`): each point goes away from the light along its own ray, where one direction for the whole caster would bring the far side of a mesh the light is in nearer the light.
- Drawn whole (a renderer that does not compute, a mesh with no clusters cooked), a node that is not to cast is drawn between `RenderSystem::setMeshShadowCasting(false)` and `(true)`: each renderer leaves those `drawMesh` out of its shadow maps. The object of those draws is `VirtualGeometry::wholeObject`, a `GameObject` the node keeps for this with no effect on: the planner takes the object of a mesh draw for a `GameObject` and reads the mesh's effects from it (`planMeshDraw`), and it names the draw from one frame to the next for its motion vectors.
- `"castShadows": false` leaves it out.

A node that moved has motion vectors, as a mesh has (Motion pass):

- `VirtualGeometryTarget` says which histories the renderer has: the frame its anti-aliasing blends with (`history`, `historyAge` frames back) and the frame shown last, which the motion blur streaks from (`shutter`), each with what took the world to its clip space, this frame's jitter on it.
- `VirtualGeometryPass` keeps the world matrix each node had in the last four frames. A node whose matrix differs from the one it had in a history's frame gets, in its instance record, a flag and what took the mesh to that frame's clip space.
- The renderer draws twice into its motion target, over the depth the G-buffer kept (`virtual_motion_body.glsl`): the rasterizer's clusters again, placed by the expression that drew them (`virtual_hw_motion`), and a triangle over the picture (`virtual_motion`) that finds each pixel's triangle as the resolve does, where on the mesh the pixel is, and where that point was. It writes the depth the compute programs kept and is tested for equality, so only a pixel the G-buffer shows is written. Both leave out an instance that did not move: the camera's own motion places it.
- On Vulkan and WebGPU both draws are inside the motion pass. On OpenGL the motion target is drawn before the virtual geometry is in the G-buffer, so they come at the end of `drawVirtual`. `MH_VIRTUAL_MOTION=0` leaves the vectors out.

A mesh collider may be made of the coarse form (`Collider::setCollisionMeshCoarse`, `"meshCoarse": true` in a scene file): `Scene::colliderMesh` gives that mesh, or the authored one when the mesh has no `.mhvmesh`. A collider takes it where it is made, so its body is never made of the authored mesh: a loaded scene's before its bodies are bound (`Scene::load`), and a prefab's instance through the loader's catalog (`AssetCatalog::coarseMesh`, set by `instantiatePrefab`). The editor picks a `VirtualGeometry` node by a ray against the coarse form.

Pages. A mesh's vertices and links are on the GPU only as far as the views need them:

- The vertices and the links have two buffers of a fixed size that every page of every mesh shares, three quarters of the memory for the vertices (`Scene::setVirtualGeometryMemory`, 128 MB by default, 8 to 160, in the scene file as `virtualGeometryMemory` when it is not 128; `VirtualRangePool` hands out their ranges). The clusters' records are apart and always there.
- A cluster's record on the GPU has its page's number among every mesh's in place of its level, and two bits: its page is away, and the page of the finer clusters it replaces is away. The cull leaves out a cluster whose page is away and takes one whose finer form is away in its place.
- The cull writes a 1 in the buffer of wanted pages for each page it draws of, and for each it would draw of were it there (a cluster that was behind the last frame's depths asks for nothing). `virtual_clear` zeroes that buffer each frame, and it comes back from the GPU a few frames later.
- With an answer in hand, `readWanted` marks the pages in use and brings those asked for that are away, the coarser first and each one's parents before it (`bringPage`), up to 4 MB a frame. A page is read from the file on the frame's thread, sent to the two buffers, and the records of its clusters and of the clusters that stood in for them are written again. Only `kVirtualOpenFiles` (64) of the meshes' files are open at a time, whatever the number of meshes: the one read longest ago is closed and opened again when a page of it is asked for (`VirtualMesh.cpp`). The coarsest page of a mesh that did not fit when the mesh was placed is tried again every frame, since a mesh without it has no cluster to ask for anything.
- When there is no room, pages go: those the GPU's last two answers did not ask for and that no page on the GPU has as a parent, the oldest first. Page 0 never goes. A view that needs more than fits stays coarser where it does not fit.
- `Scene::virtualGeometryStats` has the pages there are, those on the GPU and their bytes, and how many were asked for, read and let go.

A file cooked again. The scene keeps what it read of each mesh's file by the mesh's id, that it found none as well, and the file stays open for its pages. `Scene::forgetVirtualMesh` undoes that for one mesh, for a tool that writes or removes the file while the scene is open:

- The entry goes, and each `VirtualGeometry` of that mesh loses the data the scene gave it and the mark of having found none, so it looks for the file when it is next drawn. Data that code set (`setData`) stays.
- The coarse form's `Mesh` is set apart, since a collider may still be made of it and the frame being drawn may hold it; the editor gives such colliders the new one after the cook (`Editor::refreshCoarseColliders`). `sweepVirtualProxies` frees the ones set apart for a second that no collider is made of, and those of data that went (the scene holds the data of a coarse form by a weak reference, so clusters that code made and replaced are not kept alive by it).
- The scene does the same by itself when a mesh is added to its catalog (a node drawn before its mesh was there had found none), removed from it, or renamed (`renameAsset` also gives the new id to the `VirtualGeometry` nodes of the mesh). `Scene::load` drops all of it: the next scene's catalog and folder are others.
- `Scene::virtualMeshFile` and `virtualMeshFileOf` are the one rule of where the file is, for the scene and for the editor's cook.
- `VirtualGeometryPass::forgetMeshes` lets go of every mesh and page the pass held, which is what closes the file, and the answer of wanted pages on its way from the GPU is read and not used. The meshes in view are taken as new in the next frame.

In the editor a `VirtualGeometry` is made from the create menu or from a mesh object whose mesh is virtualized (`Editor::meshNodeToVirtual`, and `virtualNodeToMesh` back, which swap the node's object and keep the mesh, the materials and the three effects), and edited in `drawVirtualGeometryInspector`. Scene Settings has the pages' memory, and the viewport prints `Scene::virtualGeometryStats` while any is in view. Over MCP: `create_node` with `virtualGeometry`, `set_virtual_geometry`, `virtualGeometryMemory` of `set_scene_settings`, `virtualGeometry` of `get_scene_state`, and `mesh` and `meshCoarse` of `set_collider`.

`Content/VirtualGeometry.json` of the repository is a sample: 259 nodes of one mesh of 81 920 triangles, one of them turning, one with a highlight and an outline, one dissolving, and the same mesh as a mesh node beside them. `CameraCycler` goes through three cameras and `VirtualShow` (`Content/Behaviours`) writes `Scene::virtualGeometryStats` to the scene's HUD.

Occlusion. A cluster behind other virtual geometry is not drawn, and the frame it comes into sight it is:

- The pyramid of depths (`virtual_pyramid.glsl`) is one compute buffer: a level of half the picture's size, then halves down to sixteen texels a side, each texel the farthest depth of its block and 0 where a pixel of it has nothing. It is made of what the first phase drew in compute, and of the triangles of the rasterizer's clusters whose box is 256 pixels or fewer, which compute draws too, depths only, into the buffer of identifiers before the identifiers are written (`MH_VIRTUAL_OCCLUDER_BOX` changes the 256; `0` draws none). Larger triangles hide nothing, and neither do the scene's other meshes unless the scene asks for them (below).
- A cluster is hidden when the box of its sphere, taken to the picture, has its nearest corner behind the farthest depth of the texels that cover it, at the level where those are four a side at most. A box the near side cuts, one out of the picture, and one too large for the coarsest level are never hidden.
- The first phase looks for each cluster where it was in the last frame (`VirtualParams::last`), in the pyramid that frame left, and sets aside those hidden then, 131 072 at most; past that they are drawn. That pyramid may be wrong for this frame, which costs nothing but work: whatever it hid is looked at again.
- The second phase looks for those set aside in the pyramid made of this frame's first phase, and takes the ones it does not hide. They have 16 384 places of their own at the end of the compute part of the visible list, so their depths are drawn without drawing the others again; past those the rasterizer draws them.
- It costs a fixed 0.1 to 0.2 ms a frame at 1920 x 1080 on an RTX 3070 and saves the drawing of what is hidden. `MH_VIRTUAL_OCCLUSION=0` turns it off; `2` leaves the second phase out.

The scene's other meshes hide clusters with `Scene::setVirtualGeometryMeshOcclusion` (`virtualGeometryMeshOcclusion` in the scene file, off by default), and then the compute programs run after those meshes are drawn:

- The pass queues everything from the clear to its readbacks between `GpuCompute::beginAfterScene` and `endAfterScene`. Each of the three compute layers keeps what is queued there in a list of its own, in its order, apart from the frame's other compute work, which still runs first.
- A renderer that says it can (`VirtualGeometryTarget::sceneDepth`) draws the frame's meshes into the G-buffer, ends that pass, copies the G-buffer's depths into the buffer the draw names (`VirtualGeometryDraw::sceneDepth`: a float a pixel, in the picture's own rows, each row a multiple of 256 bytes, `VirtualGeometryPass::sceneDepthPitch`), runs the list, and begins the G-buffer's pass again over what it holds for the virtual geometry's own draws.
- `virtual_pyramid` takes those depths into level 0 with the ones compute drew (`stream.w`, the row's length; 0 for none). So the second phase hides a cluster behind a mesh of this same frame, and the pyramid the next frame's first phase looks in has the meshes too. What a mesh uncovers, by moving or by the camera's moving, is drawn that frame, as for virtual geometry.
- Vulkan (`splitGeometryPass`): the depth image goes to a transfer source and back, a copy of its depth aspect to the buffer, `VulkanCompute::recordAfterScene`, and a second render pass (`geometryLoadPass`) that is the first but for loading its three attachments, on the same framebuffer. OpenGL (`copySceneDepth`): a triangle over the picture, drawn into a framebuffer with nothing attached, whose fragments write their pixel's depth to the buffer (`virtual_scene_depth.frag`); a read of the framebuffer into the buffer stalls the frame. WebGPU (`geometryPass`): the pass ends, `CopyTextureToBuffer` of the depth texture, `WebGpuCompute::executeAfterScene`, and the pass again with every attachment loaded.
- A frame that does not stop (no virtual geometry drawn, or the option off) runs that list right after the rest, as before.
- It costs the copy and the second pass every frame: about 1.3 ms on Vulkan and 0.3 ms on WebGPU at 1920 x 1080 on an RTX 3070, for 16 balls behind a wall (Bench `T56`, whose 1 459 clusters drawn behind the wall become none). It pays where meshes hide much virtual geometry, and not where nearly everything is virtual geometry, which hides itself already.

Effects. A virtual mesh has what a mesh has (`VirtualGeometry::setDissolve`, `setHighlight`, `setOutline` and their colours; the scene file's keys are a mesh's), and a material that cuts pixels out (`Material::cutout`) does so:

- Compute reads no texture and a later pass has to draw the surface again, so the rasterizer draws every cluster of an instance that is dissolving, highlighted or outlined (word 76 of its record), and every cluster of a material that cuts out (a bit of its number in the instance's list). Those clusters hide nothing behind them. A mesh costs more while it has one of these: its triangles are small for the rasterizer.
- `virtual_hw.frag` discards by the dissolve (`dissolve.glsl`, on the position in the mesh) and by the albedo's alpha against the material's cutoff, after every texture is read.
- `virtual_overlay` (`virtual_overlay_body.glsl`) draws the rasterizer's clusters again over their own depth, one draw for every instance: with the transparent draws, added to the lit picture, the highlight's rim and the edge of a dissolve that has one (the Edge, Sweep and Noise styles); and into the outline's mask, the outline's colour, which the ring is then drawn around as for a mesh. On WebGPU those two passes have their rows the other way up from the G-buffer, so the shader turns the vertices over.
- The coarse form casts the shadow with the node's dissolve.
- Under the Soft toon style the ink line is the coarse form's, drawn as a mesh's is (`outline_hull`) for a material a mesh would have one for.
- With no rasterizer (`MH_VIRTUAL_SPLIT=0`) none of these is drawn.

Colours and sides. A vertex's colour tints its material, as a mesh's does under every style: `virtual_resolve_body.glsl` gives a pixel the colour of its triangle's three corners, shared out as its normal is, and the rasterizer's clusters hand it down from the vertex. A material with two sides (`Material::doubleSided`) has a bit in its number in the instances' list (`kVirtualMaterialTwoSided`):

- `virtual_raster.comp` draws a triangle of it whichever way it faces. The pixel has the normal the triangle has, not turned to the view, as a mesh's has when its material cuts nothing out.
- A material that cuts pixels out is another matter, as for a mesh: what faces away from the view is lit as if it faced it (`gbuffer_cutout.frag` turns the normal there), so leaves seen from under are lit from under. Its clusters are always the rasterizer's, and `virtual_surface_body.glsl` turns the normal the same way. (WebGPU's own mesh shaders do not turn it, so there a virtual mesh's far side is lit and a mesh's is not.)
- The rasterizer draws its clusters into the G-buffer with a pipeline that leaves no side out; a material is one draw, so each takes its own. The motion vectors' draw takes every material at once: in a frame with a material of two sides it is made twice, of the materials with one side and of those with two, and the vertex shader leaves the other kind's clusters out (`kVirtualDrawOneSided`, `kVirtualDrawTwoSided`).
- The highlight, the dissolve's edge and the outline's mask are drawn on the side that faces the view alone, whatever the material, as Vulkan and OpenGL draw a mesh's. (WebGPU draws the two sides of every mesh, its mask among them, so there a mesh's outline goes round the far side too.)
- The shadow maps leave no side out for any caster, and the ink line is not drawn for a material with two sides, as for a mesh.

What it does not do: its materials are not transparent; the width a mesh's vertices give the ink line (their alpha) is not kept; a painted style gives every virtual mesh the same key; its highlight and its dissolve's edge take no fog; a node that moves gives its ink line no motion vectors; and on WebGPU a moving mesh writes its motion vectors in the pixels its dissolve or its texture left out, and a highlight shows in the holes a texture cut. A page is read on the frame's thread, and what a view first sees of a part is coarse for the frames its pages take to come (a few on Vulkan and OpenGL, some tens on WebGPU, whose answers take longer). A frame draws 131 072 clusters in compute (16 384 of them the second phase's) and 32 768 with the rasterizer at most, and leaves out the rest: those of the instances that come last, a part of the walk after another (The tree of pages, above). A mesh costs the clusters of its coarsest page however small it is seen, so thousands of meshes a few pixels wide fill those lists. `Scene::virtualGeometryStats` gives the counts, those left out as hidden among them, which come back from the GPU some frames late. `MH_VIRTUAL_SPLIT=<pixels>` moves where the rasterizer takes over; `0` leaves every cluster to compute. A dispatch with a thread a pixel (the clear, the pyramid) is made in parts above 16.7 million pixels, as the walk's is above as many spans and the cull's above as many candidates, each part told where it starts (`VirtualParams::counts.y`). The outline's mask is drawn without the frame's jitter, as a mesh's, since the ring is drawn on the resolved picture. A `VirtualGeometryPass` whose list holds a mesh that nothing else does lets go of its meshes (checked every 256 frames).

### Row order on WebGPU

- The WGSL vertex stage negates clip Y once (`cmake/webgpu_vertex.cmake`).
- `screenClip`, the Vulkan clip matrix with one more Y flip, draws the G-buffer, so its row 0 is the top of the view.
- A pass that draws into the G-buffer or reads it rebuilds the world position with `mhWorldFromDepthVk`. The inverse it is given is of `vulkanClip`, not of `screenClip`: row v holds `screenClip` y = 2v - 1, which is `vulkanClip` y = 1 - 2v, the value that function forms.
- The light pass writes the lit picture on flipped rows and the tonemap flips it back.
- The final target holds the tonemapped picture before the sRGB encode. In the browser the blit to the canvas encodes it.
- On the desktop this backend presents nothing to its window. A capture (`readPresentedCapture`) encodes the picture when it is read; `copyFrame`, which the tests read, returns the target as it is.

### Vulkan pipeline cache

`VulkanDevice` owns one `VkPipelineCache`, and every pipeline the renderer creates takes it, so the driver compiles a pipeline once per machine and driver, not once per run.

- It is read at start from a file per GPU in the user's folder (`SDL_GetPrefPath("MostlyHarmless", "cache")`, `vulkan-pipelines-<vendor>-<device>.bin`), after its header is checked against the GPU and the driver build.
- It is written back when the device is destroyed, and five seconds after the last pipeline was created, on a thread of its own, to a file beside it that is renamed over.
- `MH_PIPELINE_CACHE` names another file or, with `off`, keeps none.

### Vulkan objects that outlive the renderer

A texture, a buffer and a shader module each hold a pointer to the `VulkanDevice` (`VulkanDeviceChild`), and the device keeps the list of those alive. When the device is destroyed it has each one free what it holds and drop the pointer. An object a game still owns after that (a global with an atlas or a mesh, destroyed when the program exits) is destroyed without touching the device.

### The frame on several threads

Two things happen on the job pool before the renderer's own work, in `Scene::submitRenderables`:

- Every `Animator` that poses one skin works out its palette, on every backend.
- The scene submits its meshes as a batch (`RenderSystem::beginMeshBatch` to `endMeshBatch`: only `drawMesh` in between, and nothing passed changes). The Vulkan renderer keeps the batch, plans it together on the pool (`planMeshDraw`) and commits it in the order of the calls on the frame thread (`commitMesh`), so every list comes out as if each call had been worked out when made.

At `endFrame` the Vulkan renderer hands `parallelFor` what is done once per object or per map:

- The skin palettes of the frame (block, write to the ring, pose hash).
- The shadow casters' keys.
- Each shadow map's content key.
- The recording of each map that is drawn again. A worker records it into a secondary command buffer from its own command pool, and the frame's command buffer runs them in order.
- The two sorts (opaque draws, shadow casters).
- The lookups of `collectMotion` in the two motion histories.

Whatever a worker would look up in a cache that is not thread safe (the mesh on the GPU, a descriptor set) is looked up before, on the frame thread.

Each of these has a size under which it stays on the frame thread. A typical scene is below them; a frame with thousands of casters or hundreds of skinned meshes is above.

OpenGL and WebGPU record on one thread.

## GPU compute

`GpuCompute` (`GpuCompute.h`, from `RenderSystem::compute`, null where the backend cannot) is how simulation runs on the GPU.

- Buffers that live on the GPU.
- Programs: compute shaders, one GLSL source each in `Engine/shaders/vulkan/<name>.comp`, built to SPIR-V and from that to each backend's form.
- Dispatches with a small parameter block and up to eight buffers.
- Writes from the CPU, and readbacks that arrive some frames later.

Rules:

- Its limits are WebGPU's defaults, so what is written against it runs on every backend. A new backend implements the interface and nothing else.
- Calls are queued and the GPU does them at one point of the frame, before anything is drawn.
- A readback is taken as plain bytes (`takeReadback(ticket, out, bytes)`): the WebGPU renderer is another module, and no container crosses to it.

### Instanced draws from a buffer

`RenderSystem::drawMeshInstances` draws a mesh once for each record of a run a program wrote, lit and styled like any mesh. The copies of a run have no face shade (`FaceShade.h`), on the three backends. Under the painted styles a run carries one object key for all its copies, with the surface the scene picked (`paintedSurfaceCode`), as a mesh's draw does. `InstancedMeshDraw` holds the buffer of `InstanceMatrices`, the run's first record and how many, the indices, and optionally one skin palette, the pose of every copy of the draw.

- The count comes from the caller or from the GPU (an indirect buffer). The indirect buffer's first instance is what `indirectFirstInstance(firstRecord)` answers for the backend: the record on Vulkan, 0 on the others, which reach the run by where they bind the buffer.
- Record 0 of the buffer is never a copy.
- OpenGL and WebGPU work the clip position out from the world matrix. Only Vulkan reads the record's `clip`.

A run that asks to (`castShadows`) is drawn into the shadow maps as well, on the three backends. Where each copy is only the GPU knows, so such runs are taken to reach every map and to have moved: while a frame has one, no shadow map keeps what it held. The exception is a run that gives a `stillKey`, a number that stays the same while its copies stand where they stood. It goes into the maps' content key in place of the frame. `MeshInstances` fills its records from the CPU and gives one.

### Vulkan

`VulkanCompute`:

- Buffers are device memory.
- One descriptor layout serves every program: binding 0 the parameters, 1 to 8 storage buffers.
- The queue is recorded into the frame's command buffer at the start of `endFrame`, with a full barrier between two operations. The G-buffer pass opens after it (`beginGeometryPass`), so a dispatch queued while the scene submits uses this frame's camera.
- A readback is a staging buffer read when its frame slot comes round again, three frames later at most.
- The instances reach the existing geometry pipelines as their instance vertex buffer, so no pipeline is specific to them.

### OpenGL

`OpenGLCompute` needs OpenGL 4.3 and up; below it `compute()` is null.

- A program is the same `.comp` source read as text, with its version line changed to 430 and the `set = 0` of its layouts taken out. `shaders/vulkan/*.comp` therefore ships with an OpenGL game too (`GameBuild.cpp` copies them).
- The queue runs at the start of `endFrame` with a memory barrier after each operation.
- A readback is copied to a small buffer and read when its fence signals.
- A G-buffer program has an instanced variant made from the same file (`<name>@instanced` in `OpenGLProgramCache`, `OpenGLProgram::setInstanced`): `uModel` becomes an attribute read once an instance at location 9, and `uMVP` that matrix under `uInstanceViewProj`.

### WebGPU

`WebGpuCompute.h`, desktop and browser:

- A program is the WGSL tint makes of the SPIR-V (`shaders/webgpu/<name>.comp.wgsl`, atomics included).
- Its bind group holds exactly the bindings the WGSL declares, found by reading the text, so every buffer a program declares has to be given.
- Each dispatch is a compute pass of its own on the frame's encoder.
- A write goes through a staging buffer and a copy on that encoder, to keep its place among the dispatches.
- A readback is mapped after the frame is submitted, so it arrives when the device says, some milliseconds later (tens of frames when frames take half a millisecond).
- Instances have their own pipeline (`gbuffer_cube_instanced.vert`: the cube vertex shader with the world matrix as four instance attributes, and the same fragment shader).

## Navigation

### Grid

`NavGrid` (`Navigation.h`) is the walkable floor as square cells on the XZ plane. Each cell is walkable or not and keeps the height of its floor. Two neighbours are joined when their floors are within `stepHeight` of each other. The grid knows nothing of the scene.

`findPath` is A* over eight neighbours, never across a corner between two closed cells. The cells it finds are then pulled straight (`lineClear`), so a path is the few points to walk through, the goal last. A start or a goal on a closed cell is moved to the nearest open one.

### Navigation node object

`Navigation`, a node object, fills a grid from the physics world (`bake`):

- For each cell, a ray from `probeUp` above the node down to `probeDown` below it finds the floor.
- Two spheres, at the agent's feet (clear of the floor by the step) and at its head, say whether it fits. They are wider than the agent by half a cell's diagonal, since a path crosses a cell anywhere and not only through its middle.
- Only static colliders are floor and obstacle. A body that moves, a character and a trigger are looked through.
- The node is the middle of the area and the height of its floor. The area does not turn with the node.

The grid is not saved with the scene. `Scene::updateEffects` bakes it one update after the scene starts (the colliders enter the world at the first step) and one update after `requestBake`.

`Scene::navigation` and `Scene::findPath` are what a behaviour uses on its own.

### NavAgent

`NavAgent`, a node object, is given a destination by a behaviour and is moved by the scene while it runs.

- It asks the scene's Navigation for a path, and asks again when the `revision` changes.
- It walks toward the next point at its speed and turns to face the way.
- A node with a `CharacterController` is moved through `setDesiredVelocity`. Since a character moves at the physics step, a point of the path counts as reached from as far as it can go in a thirtieth of a second.
- A node without one is moved directly and eased onto the floor of the cell it is over.

`Scene::navigationFor(radius)` picks, for each agent, the Navigation made for the narrowest agent at least as wide. A mesh is worn back by one radius, so different sizes need separate meshes.

### Navigation mesh

On the XZ plane a `Navigation` holds the floor as a `NavMesh` unless its method is the grid (`NavMethod`). The XY plane always uses the grid. A scene file without `"method"` is a mesh.

`NavMesh` (`Navigation.h`, `Engine/src/NavMesh.cpp`) is Recast and Detour behind a class that knows nothing of the scene: `build` takes triangles and a box. Recast and Detour have the zlib licence; CMake fetches them as sources only and builds them into the static target `MHRecast`. The browser build compiles the same sources with the engine's (`Web/engine.cmake`).

Input:

- The triangles come from `PhysicsWorld::staticTriangles`, which asks Jolt for the triangles of every static body that is not a trigger inside the box, whatever its shape. The mesh is made of what the colliders are and not of what is drawn.
- The box is the Navigation's area, from `probeDown` below the node to `probeUp` plus the agent's height above it.

The build is tiled:

- The area is cut into tiles of 64 cells a side. Each is rasterized with a border as wide as the agent's radius and three cells, so its floor is worn back from the next tile's walls too. Each is its own Detour tile.
- No tile runs into Detour's limit of points, and a large level costs many small builds and not one great one.
- A cell is never wider than half the agent's radius, or the wearing back would round the radius up to a whole cell.
- The tiles are worked out on the job threads (`parallelFor`, a tile a job, each with its own Recast context) and put into the Detour mesh on the caller, one after another. The call still waits for all of them.

Queries:

- `Navigation` answers the questions a `NavAgent` asks (`findPath`, `lineClear`, `floorAt`, `findPathRound`, `revision`) from the mesh or from the grid, so the agent and its steering are the same for both.
- DetourCrowd is not used. The agent's own steering also minds characters and moving bodies, which a Detour crowd does not see.
- Detour cannot close a part of a polygon for one search. `findPathRound` on a mesh therefore goes round a thing that stands still by a point to either side of it, the shorter of the two ways that work.

Baking:

- The mesh is not saved: it is baked when the scene starts and on `requestBake`.
- With `setBakeInBackground` a running scene builds it on a thread of its own. The triangles, links and areas are gathered on the thread that owns the scene, the build fills a second `NavMesh`, and `update` swaps it in when the thread says it is done. When asked again meanwhile, another bake follows.
- A partial bake, a direct `bake` and the browser build are done at once, not in the background.
- `requestBake(boxMin, boxMax)` builds again only the tiles a box touches (`NavMesh::rebuild`), from the triangles round them. Several boxes asked in one update are joined.

Links and areas are not node objects. At each bake `Navigation` walks the scene for nodes by name:

| Node name | Requirement | Effect |
| --- | --- | --- |
| `NavLink ...` | A child node | A Detour off-mesh connection from the node to the child. |
| `NavArea <cost> ...` | A box collider | A Recast area marked inside the box's outline, with an id for each distinct cost and the cost set on the query filter. Cost 0 is the null area: no floor. |

`findPath` gives, with the points, which of them end a link. A `NavAgent` walks such a stretch straight in three dimensions, without steering or floor.

### Avoidance

A path is found once. What moves is walked round by steering, each update.

1. `Scene::updateEffects` lists every agent as a circle (`NavObstacle`), where it stood before any moved, and hands the list to each `NavAgent::update`.
2. An agent adds what else moves near it: characters and non-static box, sphere and capsule bodies, as circles. It asks `PhysicsWorld::overlapMovers` ten times a second and carries the circles along at their own speed in between.
3. `steer` scores a fixed set of velocities (the wanted one turned and slowed, and standing still) by how far each is from the wanted one, by the time to the first collision with a circle moving as it does now, and by whether the floor ahead is walkable (`lineClear`). It takes the cheapest.

A path cannot be followed to the letter in a crowd, so a point counts as reached from three quarters of a cell, and is skipped when the one after it is in sight.

Progress is measured once a second:

- An agent that made less than a quarter of its way asks for a path with the cells under the still circles closed (`NavGrid::findPath` with obstacles; the closing lasts one search, kept as a stamp a cell). It is `blocked` when there is none.
- After two seconds it leaves out of its steering the agents whose nodes come before its own by address, an order every agent agrees on. Of two agents that block each other, exactly one pushes on.

With `NavPlane::XY` all of this runs unchanged on the grid, and the world's y and z change places on the way in and out (`Navigation::toGrid`). The bake has no floor to find and tests one circle a cell.

## Tile maps

`Tilemap` is a grid of indices into a sheet, on its node's XY plane (`Tilemap.h`).

**Cells and layers.** A cell's number is its tile and, in three bits over it, how the tile is laid (`kFlipX`, `kFlipY`, `kFlipDiagonal`, as Tiled has them: the diagonal first): `tileOf` and `flipsOf` take it apart, and everything that knows a tile by its number (the sets, the animations, the lists of solid tiles) takes `tileOf`. `turnedClockwise` gives the number of the same cell a quarter turn on, found among the eight ways there are. A map has one layer or up to `kMaxLayers` (8): `m_cells` is the first, `m_upper` the ones over it, each a grid of the map's size; the calls that name no layer are the first one's.

**Drawing.** A part's mesh has the tiles of every layer, a layer after another, so an upper layer's triangles are drawn over the lower's in the one draw; a tile's four texture corners are changed over by how its cell lays it (`rebuildPart`). A map of `kWholeCells` (4096) cells or fewer is one mesh. A larger one is cut into parts of `kPartEdge` (64) cells a side, each with a mesh of its own: a changed cell marks its part, `submit` makes again the parts that are marked, and draws those whose box is in view (`RenderSystem::boxInView`). An empty part is not drawn. A layer has a name, which nothing in the engine reads, and may be left undrawn (`setLayerVisible`): `rebuildPart` leaves its tiles out of the mesh, and its cells still count for collision.

**Terrains.** A terrain names a run of 16 or 47 tiles on the sheet. `paintTerrain` sets a cell to the run's first tile and gives it and the eight cells round it the tile their neighbours call for (`fixTerrainAt`): a cell is of a terrain when its tile is inside the run, so nothing but the tiles is kept. With 16 the tile is the first plus a mask of the four sides. With 47 the mask has the corners too, a corner counting only when both cells beside it do, and the tile is the mask's rank among the 47 that can come out (`blobIndex`). Past the edge of the map the terrain goes on.

**Animated tiles.** `m_shown` holds, for each animation, the tile its frame shows now; nothing is kept for each tile of the sheet, whose `columns` and `rows` are not bounded. `Tilemap::update`, called by `Scene::update` in the game and in the editor, moves the frames on with the scene's time and, when one changed, makes again only the parts that hold an animated tile. The cells keep their tiles.

**Collision.** With `TilemapCollision::Solid` the map makes meshes of boxes in its own space, for the solid tiles and for the one-way tiles: each row is cut into runs, a run that the row above repeats exactly is the same box made taller, and each box is as deep as `collisionDepth`. A cell is solid when the tile of any of its layers is, and one-way when none is solid and one is one-way (`solidAt`, `oneWayAt`). `collisionVersion` grows whenever the boxes would change, and only a cell that turns solid or one-way, stops being it, or whose slope is another (one laid, taken away or turned over) counts. What each cell stops is kept in a byte beside the cells (`cellKinds`: nothing, solid, a platform, a slope), made whole after the lists, the size or the layers change and a cell at a time by `setTile`; the passes that collect the boxes and the outline read it, so a changed tile costs a pass over those bytes and not a look at every layer's tile of every cell.

- The boxes are shared out among the parts the map is drawn in: each part has a mesh of the solid tiles' boxes and one of the one-way tiles' (`collisionPartMesh`, `oneWayPartMesh`). A box is never cut at a part's edge: it goes whole to the part its bottom left cell is in, however far it reaches, so a floor is one box across the parts and what slides along it meets no edge. A map of one part also has them whole (`collisionMesh`, `oneWayMesh`).
- When a cell changes what it stops, the boxes of the whole map are worked out again and shared out (`refreshPartBoxes`), and a part's mesh is made again only when its boxes are not the ones it was made of. That is usually the part the cell is in and the one the box it cut began in.
- A map of several parts gives a collider its pieces (`Collider::setCollisionMeshParts`), a smaller one its whole mesh. The physics world makes a shape of each piece that has triangles and puts them together (`makeCollisionParts`: a `StaticCompoundShape` of mesh shapes); it keeps each piece's shape with the content it was made of (`Mesh::contentVersion`), so when the pieces are given again only those that changed are cooked. A collider's setters build its body again through `PhysicsWorld::rebind`, which carries those shapes over to the body it makes; `unbind` drops them, and so does a rebind whose body is not made. A piece that is empty or null counts for nothing, and with none that has triangles there is no body.
- When the parts are laid out again (another size) their meshes go: the map first makes its colliders let go of them (`releaseColliders`), and the scene gives the new ones at its next update. A map of one part that grows into several makes the collider that holds its whole mesh let go of it too, so that collider takes the pieces.

- `Scene::update` gives the solid tiles' mesh, or pieces, to a mesh `Collider` on the map's node, and the one-way tiles' to one on a child node `One way` (`syncTilemapCollision`), making them when they are not there. The physics world builds the body again when the content changes.
- Those colliders have `setCollisionMeshLarge` on: a map of the largest size with no two solid tiles side by side is 131072 boxes, twelve triangles each, far past what a mesh collider otherwise takes.
- The scene then wakes the bodies in the box of the cells that changed (`Tilemap::takeCollisionChange`, `PhysicsWorld::wakeBodiesInBox`): a body asleep on a tile that is dug away would stay in the air.
- A scene file keeps those colliders as mesh colliders with no mesh named. Loading takes such a collider up again, so its layer and friction are kept. A mesh collider with no mesh named and an empty mesh makes no body.
- A map taken off its node clears the mesh of the colliders that pointed at its own.
- `worldToCell`, `boxOverlapsSolid` and `moveBox` answer from the cells, with no physics world. `moveBox` sweeps along x and then along y, and a one-way tile stops only what comes down onto it from above.

**Slopes.** A slope tile (`TilemapSlope`) is solid under a line from its left side to its right one, or over it. `slopeShape` gives the solid part as three or four corners going round anticlockwise, and lays it as a cell lays the tile, in the order `rebuildPart` turns the picture (the diagonal, left to right, top to bottom); `slopeAt` is the slope of a cell, which a solid tile in any layer takes away. A slope tile is neither solid nor one-way.

- With slopes listed the solid tiles' mesh is an outline (`collectOutline`), not boxes. Along every line between cells, each of the two cells says how much of that side it has solid (all of it for a tile, a stretch for a slope), and where only one has it there is a wall, facing the other; walls that follow each other along a line are one. The slopes' own lines, the ones that cross their cells, are chained while they go on straight from tile to tile, so a rise of many tiles is one wall. The boxes of the solid tiles and the slopes' shapes give only the two faces across the map's plane. A map with no slope listed is boxes as before.
- What a mesh is made of is a `CollisionShapes` (boxes, walls, slopes): a wall goes to the part it begins in as a box does, and a part's mesh is made again when its shapes are not the ones it was made of.
- `moveBox` on a map with slopes (`moveBoxOnSlopes`) takes the box whole against the tiles and by its middle line against the slopes. Along x it goes from one place where something may change to the next (the leading side at a column, the middle line at a column; the middle line first when both are at one place, which a box whose half width is a whole number of tiles has at every edge). Between two of them `advance` takes the way from one corner of the column's slopes to the next, where a slope's top is one straight line: the slope under the foot lifts it (`rest`, onto a top no steeper than four up for one across, and only with room over the head), and an upright face that begins at a corner inside the cell and stands over the foot stops it (`slopeFace`), as a slope's side on the edge of the cell does. So what stops a box does not depend on how long its step is. Stopped at an upright face it is left a hair before it, either way, and where it cannot be otherwise it stops as near as ten halvings find. A box that begins a hair inside a face it could not have gone up is put back beside the face, not on the slope: the place it was left at may come back a hair off through the node's matrix. Along y the tiles stop the whole box, and the slope under the middle of the foot or over the middle of the head stops that point. A tile beside the slope under the middle line, on the side where that slope is as tall as the cell, does not stop the box (`slopeShelters`): the slope leads onto it. A box that stood on the ground and does not go up is put on ground that fell away under it, when the gap is no more than the slope it was on or comes to explains.

**Scene file.** A map of more than 4096 cells writes `cellRuns`, pairs of a tile and how many cells in a row have it, and a smaller one `cells`. The layers over the first are under `layers`, an object each with its `cells` or `cellRuns`; a map of one layer writes none. `terrains`, `animations`, `collision`, `solid`, `oneWay`, `slopes` and `collisionDepth` are written when they are set. A layer's name and a layer that is not drawn are written when there is one, as `layerName` and `layerHidden`: on the map for the first layer, in the entry of another. An entry has no `name`: in a list, a linked instance of a prefab takes an entry of another name for another thing and keeps it whole.

**In the editor.** With "Paint in the viewport" on in the Tilemap section of the Inspector, `Editor::updateTilemapPaint` runs each frame the viewport is drawn: the pointer's ray is taken to the map's own space and met with its plane, which gives a cell. The left button lays the brush there (the tile with how it is laid, a terrain, or nothing with Ctrl) on the paint layer, and along a drag every cell between the last one and this; Shift drags out a rectangle that is filled when the button is let go; Alt takes the cell's tile as the brush. While it is on, a click picks no node (`m_tilemapPaintHot`), the node's arrows are not drawn, and a drag is one gesture of the history (`historyGestureActive`). The sheet in the Inspector is the file's picture, 1024 pixels a side at most (`tileSheetPicture`).

The 2D view's grid (`Editor::drawGrid2d`) is lines drawn over the viewport's picture with the interface's own draw list, under the gizmos: the 2D view looks straight at the XY plane with its target in the middle, so a place of the plane is a place of the picture by a scale alone. The lines are every `m_grid2dSize` units, doubled until they are eight pixels apart. With the snap on, `drawGizmo` rounds to the grid the world x and y of what the arrows give, each only when it changed that frame: the arrows give where the pointer has the node, so the node goes from line to line along a drag and an arrow that moves it one way leaves the other alone. Neither is kept when the editor closes.

## Dungeon builder

A level is made in steps: a plan, an optional mission over the plan, the building, and populating. More than one generation model can share everything after the plan.

### The plan

The plan (`DungeonPlan`, `DungeonBuilder.h`) is rooms on a grid of cells. For each room it holds its shape, its corner cell, its quarter turns, the rooms its doors lead to, its steps from the start and its role. It also holds the doors left to close.

The generator is the engine's own, so a seed gives the same level on every machine.

### The builder

`DungeonBuilder`, a node object, turns room prefabs into shapes by reading their files (`Scene::prefabJson`): every node under the root whose name starts with the door prefix is a door, on the edge of the room nearest to it.

`generate` plans and then builds under a child node called `Generated`, which it replaces:

- `Scene::instantiate` for each room, at the middle of its cells and turned.
- The cap prefab at each closed door, its +Z out of the room.

What it builds are ordinary nodes. The plan is saved with the builder, so a game that does not generate again can still ask `roomAt`, `roomCenter` and `roomNode`.

With `generateOnStart`, `Scene::update` generates before the first update of a running scene, and the builder asks the scene's Navigation to bake.

### Prefabs model

`planDungeon` works on rooms the user made. A shape is a count of cells and a list of doors, each a cell of the room and a side.

1. From the seed it places the start.
2. It repeatedly takes an open door at random and puts behind it the first shape, turn and door, in a weighted random order, whose cells are free.
3. A new room's door that faces another room's open door joins the two. One that faces a wall is left to close.
4. An end shape of its own goes last, behind the open door farthest from the start.

Every room is reachable by construction. A seed that falls short of the room count is followed by the next seed.

### Tiles model

`DungeonModel::Tiles` draws the level instead of assembling it.

- `planTileDungeon` places rectangles of tiles two tiles apart, joins them with one-bend corridors along a minimum spanning tree of their middles plus a few more for loops, and walls every empty tile beside a floor. The plan it returns has the same form, a room's cell being a tile.
- `generateTiles` writes the tiles to a `Tilemap` (on the builder's node or a child) and covers the walls with box colliders, merged by runs of a row and then by rows, under a `Generated` child of the tilemap's node.
- Since the tilemap is on XY, `roomAt` and `roomCenter` switch to that plane with the model.

### Caves model

`DungeonModel::Caves` grows the level. `planCaveDungeon`:

1. Fills the grid with rock at random.
2. Smooths it as a cellular automaton: a tile turns to rock with five or more of its eight neighbours rock and stays rock with four.
3. Joins the parts that came out apart to the largest with one-bend tunnels, filling those under nine tiles.
4. Walls it like the tiles model.

A cave has no rooms, and everything after the plan needs them, so the plan's rooms are its chambers (`planChambers`):

- Tiles are sorted by how wide the cave is round them (the half side of the largest square of floor with the tile in its middle) and taken widest first where their squares do not overlap.
- A flood from all the chambers at once gives every floor tile to the chamber nearest by walking. Chambers whose tiles touch are linked. Since the floor is one piece, so is the graph.
- The flood runs twice, the second time with a chamber at one end of the graph first, so the start is at an end.

The builder draws a cave with the code of the tiles model (`DungeonBuilder::onTilemap` is true for both).

### Pieces model

`DungeonModel::Pieces` is wave function collapse over pieces a cell each. `planPieceDungeon`:

- Numbers the names of the pieces' sides and makes a variant of each piece for each quarter turn that looks different.
- Keeps for every cell what it can still be. The cell with the fewest left is given one by weight, and a worklist takes from each neighbour the variants that show, on the side towards it, a name the cell can no longer show.
- Starts the rim of the grid the same way, as a constraint on the outward sides.
- Ends the try when a cell has nothing left and takes the next seed. There is no backtracking, which holds for the small sets a game has.

Where a side's name is neither blank nor `wall...` it is a way through. That gives this model the plan the rest of the builder needs:

- The largest group of cells joined by ways through are the rooms, a room a cell, in the order a walk from the start reaches them.
- Each way through is a `DungeonDoorway`, so the code for doorways, locks and spawn points of the Prefabs model serves unchanged.
- Pieces outside that group are built but are no room.

The sides are read from the piece prefab's file like doors: a node named with the edge prefix names the side it is nearest.

### Learned model

`DungeonModel::Learned` is the same collapse over what an example shows instead of what pieces say. Both go through one solver (`solveWfc`, with `WfcRules`: a weight for each thing a cell can be, a row of bits for each thing and side saying what may stand there, and what may have the rim on each side).

`planLearnedDungeon` takes every three by three block of the example tilemap as a pattern. A level cell holds a pattern, two patterns one tile apart must agree on the six tiles they share, and the tile drawn is the pattern's first.

A level made this way has floor and walls but no rooms, so its plan comes from `planChambers`, the second half of the cave model, run over the largest piece of walkable floor.

### Free model

`DungeonModel::Free` keeps to no grid. `planFreeDungeon` takes shapes that are a footprint (half its sides) and doors with a place and a way out in degrees.

- A room is turned so one of its doors looks back at an open door and moved so the two are one.
- It is kept when its footprint, a turned box, overlaps no other's (separating axes, each box drawn in five centimetres so rooms that share a wall do not count).
- A room's other doors that land face to face with an open door are joined, which is where loops come from.

Since nothing of it is a cell, a room of such a plan is `free` and carries its place, its turn and its footprint, and so do its caps and doorways. `DungeonBuilder::roomPlace` gives a room's matrix for either kind of plan; through that one function the building, the spawn points, `roomCenter` and `roomAt` serve both. The scene file keeps those places beside the rows of the plan (`"places"`).

### Options

Four options sit on top of the models.

**Floors** (`setFloors`, room prefabs). Each floor is its own `planDungeon`, moved so its first room's corner is over the corner of the end room of the floor below, appended to one plan with the room numbers shifted and one link between the two rooms. `floor` on rooms, caps and doorways lifts them by `floorHeight`, and `roomAt` reads the floor from the height.

**Shared walls** (`setShareWalls`). After the rooms are instanced, every node named with the wall prefix is put on the edge of a cell it is nearest to, and a second room's wall on an edge that has one is destroyed.

**Copies** (`setInstanced`). `instanceRepeats` walks what was built and groups the `GameObject`s by the ids of their mesh and materials (`Scene::meshObjectIds`) and their layer. For a group of two or more it makes a `MeshInstances` node with one copy for each (`meshInstanceFrom` of the node's matrix in the container's space) and removes the `GameObject`s. The nodes stay, since they carry colliders, doors and spawn points.

**Tiles on the floor** (`setTiles3d`). The Tilemap's node is turned a quarter about x so the map's plane is the floor, nothing is drawn on the map, and what is placed on it is turned back to stand (`standUp`). Every piece of the tile models (rooms, doors, locks, spawns, `roomAt`) works as on XY.

- Not drawing on the map frees the grid from the 4096 tiles the builder draws on one.
- With copies asked for, a tile prefab that is nothing but meshes is not instanced a tile at all (`tileCopies`): one of it is made to see what it holds, each of its meshes becomes a `MeshInstances` with a copy for every tile, and it is destroyed. A tile prefab with a collider or a light in it keeps a node a tile.

### Doors

Doors have kinds. A door node's name may carry one in square brackets after the prefix (`Door[wide] N`).

- The builder numbers the kinds it meets (`DungeonBuilder::doorKinds`).
- The planner only puts a room behind a door through a door of the same kind and only joins two facing doors of one kind, capping them otherwise.
- A kind needs no setting: the cap, the doorway and a lock's door are looked up as `<prefab> <kind>` first.

What goes on a shared door is decided in one place, `DungeonBuilder::placeLocks`: the lock's door where the mission locked it, the doorway prefab elsewhere.

In the tiles model:

- A door is where a corridor steps out of a room or into one (`DungeonTiles::doors`: the corridor tile outside the room, the way the corridor runs and its width). The builder can draw a tile across the corridor there and put a prefab on it.
- Corridors may merge before a room, so these mark entrances and are not what a mission could lock.
- The Tiles model's locks shut rooms and not ways. `placeTileLocks` reads every run of floor along the outside of a room's rim from the tiles (not from the list of corridor doors, which misses where two corridors meet at a wall) and puts the lock of the room's zone on each.
- Walls picked by their neighbours are a 4-bit mask of which of the four tiles beside a wall are walls, added to the wall tile's index.

### Mission

A mission is a step between the plan and populating. It works on the plan alone, so on any model's. `planDungeonMission`:

1. Cuts the rooms into zones by bands of their steps (the end room always in the last).
2. Locks every link between rooms of two zones with the farther zone's key.
3. Picks for key n a room of zone n - 1: the one farthest, through the rooms reached so far, from the ways the key opens, with a dead end preferred and the start room avoided.

Every link that crosses two zones is locked, not only the links of a spanning tree. There is therefore no way round a lock, loops included, and since a key is always in an earlier zone the keys can be found in order.

Where the doors go:

- The Prefabs plan records the doors rooms share (`DungeonPlan::doorways`), which is where the builder puts the locked-door prefab.
- A level of tiles has corridors that may run into each other and a cave has open borders between chambers, so those get the zones and the keys but no doors.

The builder places keys before the spawn rules run and tells `populateDungeon` which points they took (`DungeonPopulateOptions::taken`), where the rules also get the room budget. A group's size comes from the same random number as its chance, so these options do not change what a seed gives.

### Populating

Populating is a step every model shares.

`DungeonBuilder::populate` first lists the level's spawn points (`DungeonPoint`: room, name, place and facing in the space of the node the level hangs from):

- With prefabs they are read from the room prefab's file, like the doors: every node whose name starts with a prefix some rule asks for, carried into the level by the room's cell and quarter turns.
- With tiles they are tiles of each room picked at random, one for every `spawnEvery`.

`populateDungeon` then shares them out among the rules (`DungeonSpawnRule`) and knows nothing of nodes:

- It takes the points in a shuffled order. For each, it finds the rules that may take it (name, role, steps, limits), picks one by weight, then applies its chance, which may run from one value beside the start to another at the farthest room.
- Two numbers are drawn for every point whether or not a rule wants it, so removing a rule leaves the other points as they were.

The builder instantiates each result under `Generated`.

## Contacts and compounds of the physics world

`PhysicsWorld` (`Physics/PhysicsWorld.cpp`) is Jolt behind an interface of its own. A world is made for `PhysicsWorld::capacity()` bodies (4096, or the project's `physics.maxBodies`, read by `reloadCollisionLayersFromProject`), with sixteen pairs and four contact constraints a body.

**Contacts.** Jolt's contact listener is the world's `Impl`. When a contact begins between two bodies, `noteContact` asks who is behind each (`reporterOf`: a collider with `contactReports`, a compound made with it, a character) and, when either asks, adds a `PhysicsContact` to a list under a lock, since the callback runs on the jobs of the tick: the middle of the manifold, the normal toward the other, the speed they close at along it, and the impulse Jolt's own `EstimateCollisionResponse` gives. A character is not a body, so what it meets comes through the character listener's `OnContactAdded`, with the impulse of the body's mass against the character's. `step` and `tick` empty the list before they integrate. A second list, `frameContacts`, is for what reads once a frame: a `tick` adds its contacts to it and empties it first unless it is told it follows another tick of the same frame, `sync` (a frame with no tick) empties it, and a `step` leaves it a copy of the first. The destructibles read that one.

**Compounds.** `createCompound` makes a body with no `Collider` behind it, as `createRagdoll` does: its user data is the address of its record, which `m_compoundOwners` maps to the owner node, the layer and the id, and every query that names a node (`acceptQueryBody`) looks there after the colliders and the characters. A static compound is a `MutableCompoundShape`, so `removeCompoundPart` takes a sub-shape out and tells the body its shape changed; a dynamic one is a `StaticCompoundShape`, made once. Each part's shape carries its tag as user data, which a ray hit and a contact read back through the sub-shape id. A hull that cannot be made (points in one plane) is the box round its points.

## Destructibles

A `Destructible` (`Destructible.cpp`) holds its blocks in its node's own space, each a box turned any way, and what it works out of them. It is an effect of the scene: `Scene::updateEffects` calls its `update`, which builds it the first time the scene simulates and keeps its body.

**Blocks.** From pieces (`buildFromPieces`) every active node under it with a mesh is a block, the box round the mesh under the node's matrix seen from the destructible's node, and a copy in a `MeshInstances` the destructible owns for that mesh and those materials (`Scene::meshObjectIds`); the nodes are then put to sleep. Cut from a mesh (`buildFromCut`) the triangles are shared out among the cells of a grid over the mesh's bounds: one whole in a cell goes as it is, with its corners shared in that cell, and one that crosses cells is cut by each cell's sides (`keepSide`, the attributes carried to the cut). All the cells' vertices are one mesh, each block keeps its indices for each part of the source, and the mesh's own indices are those of the standing blocks, made again when one goes (`cutMesh`).

**The graph.** `finishBlocks` takes the boxes with their sides along the destructible's axes, sorts them along x and tries each against those that begin before it ends. A pair that overlaps, with a little slack, is an edge: resting when they share a fifth of the smaller footprint and overlap little in height, by the sides otherwise. Blocks near the base are anchors. `solveSupport` is a search from the anchors in which a step onto a block that rests on the one left costs nothing and any other costs one (a deque, the free steps to the front); the cost is the block's span. A block stands while its span is within its limit, which is `maxSpan`, or its span as built when that was more; a block no way reaches as built is made an anchor.

**What comes down.** `damage` takes the point into the destructible's space, skips at once when it is out of reach of a sphere round all the blocks, and takes from each standing block by its distance to the block's box. A block with no health left is taken out (`removeBlock`: its part of the body by its tag, which is its index plus one, its copy by putting the last of its kind in its place, and the cut mesh marked stale). `settle` then solves the support again and takes out, in groups of blocks that touch, what no longer stands, until nothing more does. Events are kept and handed over at the next `update`: the list a game reads is the one of the frame before, and the node's bus gets them then.

**Collapse.** With a `warning`, `settle` does not take the loose groups out: it marks their blocks condemned (they stand, and `solveSupport` lets nothing through them) and keeps each group with its time left. `update` counts the time down and calls `comeOff`, which shares the group's blocks that still stand among cubes of `chunkSize` and makes a dynamic compound for each, with the blocks' boxes about their middle, a little smaller and no thinner than 10 cm, at the density that gives it its blocks' weight and with contact reports on. A chunk keeps the inverse of the body's pose as it came off; each frame `updateChunks` reads the body's pose and has `moved`, what takes the blocks from where they stood to where they are, by which the copies of its blocks are placed again (from pieces) or its run of the cut mesh is drawn (`cutRun`: the cut mesh's indices are the standing blocks' and then each chunk's, part by part). `moved` is where the last tick left the chunk, and is what damage, rays and the lying body go by. What is drawn is `drawn`: the scene calls `placeChunksForDraw` before it draws a destructible, which asks the world for each falling chunk's pose between the last two ticks (`PhysicsWorld::compoundDrawPose`; the world samples its dynamic compounds before and after a tick, `sampleCompounds`, as it does its rag dolls) and places the copies or the run by it. A chunk that lies is drawn where it lies. The world's contacts whose compound is one of its chunks, and whose other side is not the destructible's own node, become `Impact` events. A chunk asleep for thirty frames lies down (`layDown`): its body goes, and the heavy ones are made again into one static compound of their blocks where they lie. The count of moving chunks is the process's, not a destructible's. With `chunkDamage`, `damage` goes through the chunks before the standing blocks (`damageChunks`): the point is taken back through a chunk's `moved` to where its blocks stood, a block with no health left is taken out of the chunk's list, and the chunk's body is made again from the blocks it keeps, where it is and at the speed it had (`remakeChunkBody`). For a chunk that lies, the block's part is taken out of the static compound of all that lies (`removeCompoundPart`) and what is left of the chunk is woken (`wakeChunk`): a dynamic compound again where it lay, its parts out of the static one, which is destroyed when it has none left. The chunk's `by` becomes the node that did the damage, which its `Impact` events then name, and the sleeping bodies in the box of all its blocks are woken (`wakeBodiesInBox`), since what lay on it has nothing under it any more. A falling chunk's `moved` is read from its body before the point is taken back, so a point from a ray cast after the frame's ticks is measured against where the body is. A chunk whose body was made again keeps the id of the one it had until the next `updateChunks` (`bodyBefore`), which matches the frame's contacts by either.

**Drawing.** The scene does not submit a destructible's lists of copies one by one. `Scene::submitEffects` hands each list to `InstanceBatches` (`InstanceBatch.h`) with its node's matrix, and the batches put together the lists that draw the same mesh with the same materials: one buffer of `InstanceMatrices` and one `drawMeshInstances` for each part of the mesh, whatever number of destructibles the copies belong to. A batch keeps the lists in the order they came: while the same lists come with the same number of copies, a list whose `MeshInstances::revision` or matrix changed is placed again and only its records are written, at its place in the buffer; other lists, or other counts, and the whole batch is placed and written again. The world matrices are all the CPU writes. The clip matrices are worked out by the compute program `instance_clip`, dispatched once for a batch in a frame whose camera (`RenderSystem::instanceViewProjection`) or copies changed, after every write of the frame. The run's `stillKey` changes only when a copy moved, so a shadow map keeps the pieces while they stand. A batch no list named in a frame is let go with its buffer. Without the program the CPU writes world and clip for every copy when the camera moves, and without compute each copy is a `drawMesh`. A destructible cut from a mesh is not batched: its runs are `drawMesh` calls over the one mesh it owns.

**The inside.** `Fracture.cpp` has the operations. `meshSection` takes the triangles a plane crosses, finds where each of their crossed edges meets the plane (from the edge's two ends in one order whichever triangle asks, and an end that is on the plane as it is, so two triangles that share an edge get the same point to the bit), turns each triangle's two points into a line with the solid on its left, and joins the lines by their ends into loops: ends within a tolerance of the section's size, found through a grid of cells that wide, so a mesh that was itself cut, whose corners are a digit apart and whose edges end part of the way along others, closes too. A loop that runs counter-clockwise is round the solid and one that runs clockwise round a hollow in it; each hollow is given to the smallest loop it is in and joined to it by a bridge (from the hollow's point farthest along one axis straight to the outer line, where a point is put), and the one line that makes is filled by cutting off ears. A loop that runs all its way along edges of triangles that lie in the plane and look along its normal is left out: the solid ends there with a face of its own. `fracture` puts points on a jittered grid over the box, as near cubes as the box lets the cells be, and makes a piece of what is nearer each point than any other: the surface cut by the planes between that point and every other, and for each pair of points the section of the solid by their plane, kept by each to its own cell and turned for the second. A source is a solid when every edge has its return (`isSolid`, by the bits of its ends) or says so itself; the faces inside are its own section wherever a line closes, and where one that is not a solid closes none, the section of its box. With `within` the pieces are kept in a box, spread over what the source has in it, and the box's sides are sections too. `buildFromCut` takes the section of the mesh at every plane of its grid, shares each face out among the cells on both sides and keeps them for each block by side (`m_cutCaps`), with the block across each side (`m_cutBeside`); `cutMesh` puts a block's face of a side into the last part of the mesh only when the block across is not in the same run. In `buildFromCut` a triangle that lies on a plane of the grid goes to the cell behind it. `fractured` breaks a kind of piece once, and a block of a cut mesh from the block's own triangles and the faces on its cuts, which are few whatever the mesh is: they do not share their corners to the bit, which the joining allows for, and whether they are a solid is the mesh's answer (`isSolid` of the mesh, asked once).

**Rubble.** `Rubble` (`Rubble.cpp`) is the scene's: `Scene::rubble()`, made on first use, given time in `Scene::update` and its frame's work in `Scene::submitEffects`, after the scene has told it the box round every destructible. A block that goes is remembered by `removeBlock` (and a chunk's blocks by `updateChunks` when it hit something at `shatterSpeed`) with where its mesh was and where the damage came from, and `scatter`, at the end of the destructible's update, turns each into pieces: the shapes of its pieces are looked up in the rubble by a name (the mesh, its materials and the settings; or the size of the box for a block of a cut mesh), made the first time (`RubbleShape`: a shared mesh of the fractured pieces, a run of indices and a material id for each part, the middle and the box of the piece), and one piece of each is spawned with a speed away from the damage. The places of the pieces are the CPU's to give: the capacity is in runs of slots (1024 runs of 64 with 65 536 pieces; a run is the capacity over 1024, rounded up and never under 8 slots, so there are never more than 1024 runs, the most the list sent to the GPU each frame has room for), a run holds one shape, and a shape takes a new run when its last is full: the run after its last while that keeps its runs in a row of eight, else the first run of a row nobody has any of, else any, so that up to 128 shapes each grow in a row of their own and full runs in a row are one draw. When no run is free a shape's next piece takes the place of its own oldest, a run at a time; a shape with no run takes the runs in turn, whose pieces go: one record tells the GPU to empty the run, in a pass of `rubble_spawn` of its own before the pass that puts the frame's new pieces in, and a piece of that run that was still waiting to be sent is known by how many times the run has changed hands and is dropped. So a run is a list, drawn with `drawMeshInstances` for each material of its shape from the record after its first slot, and nothing is sorted or counted on the GPU. Two compute programs do the rest (`rubble_common.glsl`): `rubble_spawn` copies the frame's new pieces (4096 a frame at most) to their slots, and `rubble_step` moves every piece that is not at rest (gravity, its spin on its quaternion, the ground from the map of heights and the heap between the four cells round it, a bounce, a push down the heap where the heap of the piece's cell stands over one of the eight cells round it by more than 0.7 of the way to it and the ground with its heap goes down that way as much (toward the lower cells, each by how far it drops, and on a peak away from the middle of the cell), friction and rest under a speed where it does not, which adds what the piece holds to its cell of the heap with an atomic add, by no more than the piece is tall) and writes every piece's instance record, world and clip. The map is `bakeGround`: one ray down a cell that no compound stops (`PhysicsWorld::raycastGround`; compounds are what destructibles stand and lie as), to the first collider, with the next thing down as the map's second height, for a piece under a roof. In `rubble_step` a cell more than a step (0.6 m, or the piece's height) from the piece's own is level with it between the four cells and a wall to move into, unless `slopes` says the ground between the two is a hillside: only on a map whose cells are so large that 50 degrees is more than a step, where the rise is no more than that and the ground goes on the same way a cell behind or a cell beyond. A piece is under a roof when its cell has a second height and it is more than a step under the map's own ground, the heap not counted, now and before the step; any other piece under the ground is put back on it. The wall a piece under a roof meets is measured from what holds it there (`heldBy`), not from the roof: it goes on into a cell where it would be under a roof again, and stays out of a higher cell that has no second height. The box the map covers is the scene's destructibles' out to a grid of 16 m and only grows (`setRegion`). While a piece may still move the runs give no `stillKey`, so the shadow maps are drawn again; once as long as a piece may move has passed since the last one began they give one. `Scene::load` does not make another `Rubble`: it starts the one it has over (`startOver`), which lets go of the pieces, the shapes and the map and keeps the settings.

**The floors of what stands.** In a scene whose rubble has floors (`Scene::setRubbleFloors`, the scene's `rubbleFloors`, off by default) the rubble has floors over the map of the ground: `Scene::submitEffects`, as it walks the destructibles it draws, mixes each one's `standingRevision()` (raised by `removeBlock` and `finishBlocks`) with its node's world revision and its `serial()`, and when the sum differs from the one it last gave (`m_rubbleFloorsSeen`) it collects `Destructible::standingTops` into `Rubble::setFloors`: at once for the first change, and no sooner than a tenth of a second after the last time (`m_rubbleFloorsSince`). A `RubbleFloor` is the top face of a standing block in the world, a rectangle turned as the block and its node are (its middle and half of each side) and its height; a block that leans more than ten degrees gives none. `Rubble::layFloors` lays them on the map: for each cell a rectangle reaches, which of nine points of the cell it is over; the parts of a cell whose tops are within 0.3 m are one floor, which counts when the nine points are all under it and it is `kFloorClear` (0.6 m) or more over the cell's ground. A cell keeps the `kFloors` highest. `submit` writes them to a buffer of their own, bound sixth to `rubble_step`, with `floors.x` of the parameters saying how many a cell has and `floors.y` that they changed, and counts the rubble as not at rest from then (`m_sinceSpawn`), since a piece whose floor went falls again. In the step, the highest floor of a piece's cell that is no higher than where its feet were a step ago holds it before the ground does: so one that falls fast does not pass it, and one that comes up from under it does. Such a piece raises no heap and does not slide, and at rest keeps the floor's height (`extra.z`, with `extra.w` 1). In the one step after the floors changed, a piece at rest on a floor looks for that height in its cell, and with none there is a moving piece again. With no map, or no floor, the buffer is one cell of none and the step is told there are no floors.

**The heap as ground.** With `Scene::setRubbleSolid` the heap is the physics world's as well. The heap is the GPU's (`m_heapBuffer`), so `Rubble::submit` asks for it back (`GpuCompute::requestReadback`) after the frame's passes, one reading at a time and no sooner than a fifth of a second after the last, while a piece may still come to rest or go: until `maxFlight` after the last spawn, after a run was emptied, after the option was turned on. A reading carries the number of the heap it is of, which changes with `clear` and with a map baked again, and one of an older heap is dropped. `Rubble::settleHeap`, called from `Scene::update` (between physics steps, with the nodes where the last step left them, since it moves bodies), turns the last reading into ground. `levelHeap` first takes the counts for what is seen: pieces that come to rest in one frame all lie at the height the heap had then, so the count of their cell stands over them, and a cell is held to a metre up for a metre along over the cells round it and to the highest of its eight neighbours. `heapVertex` then says what each cell is: the heap's top where 10 cm or more lies, the foot of a heap beside it (just under its own ground), a wall to a heap that lies more than a step under its ground (the heap's height, so the heap runs level into it), or nothing; a cell that would stand more than a step over a wall cell beside it is nothing, so no sheet joins two heights. `heapSlopes` is `slopes` of `rubble_step` on the map's own ground: on a map of large cells two cells of a hillside are not a wall to each other, here or in `levelHeap`. The map is cut into sheets of 31 cells, each a `PhysicsWorld::createHeightSheet` of 32 heights a side that shares its last row and column with the next; a sheet is looked at again when a cell of it or within two cells of it changed, and made again (`setHeightSheet`) only when its heights did. A height sheet is a record among the compounds with a Jolt height field for a shape and `sheet` set in its owner entry, which is why `raycastGround`'s filter passes through it and why a ray gives its id as a compound. `OnContactValidate`, for bodies and for characters, drops a contact of a sheet whose way out of the sheet points down, so what is under it is not held there. After a sheet is made `liftOntoHeightSheet` moves up what is inside it (the node of a character or of a collider's body, which the body follows; the body itself for a dynamic compound). A body is inside by how far the sheet stands over its own underside, found with a ray from under it at five places, so what rests on a slope is not; a collider's body is first taken where its node is (`syncBody`), since the game may have moved the node since the last step; and what a joint holds, or what a cast of its shape up the way finds something over, stays. The cast asks for the deepest point (`mReturnDeepestPoint`), so the way out of what the body is sunk into at the start is known, and a hit counts only when that way is upward and, for one met at the start, the two touch above the body's middle: what it rests on or leans against is not in the way. The floor a body may be half a metre under is the lowest of the four given round it (`sheetFloor`): on a hillside the nearest one stands over the ground of what is downhill of it. Where a sheet got lower or went, `heapWentDown` wakes the bodies in the box round the heights that went down and keeps the box: `Scene::update` takes the boxes (`takeHeapLowered`) and, while the scene's physics is on, has every destructible wake the chunks that lie in them (`Destructible::wakeChunks`), which are parts of a static body that no waking reaches. A destructible whose node is not active is not updated and would never lay a chunk down again: it keeps the box (`m_wakeLater`) and wakes them at its first update with the node active. `clear`, `startOver`, `releaseGpu` and a new map all go through `heapStartsAgain`, which destroys the sheets at once; `leaveWorld` takes them out, waking the bodies there but keeping no box (the heap is as high as it was, and the chunks that lie on it stay as they lie), and has them all made again from the last reading, for a scene whose physics is off (`settleHeap` with no world) or whose bodies leave a world it shares (`Scene::dropJoinedBodies`, `detachFromSharedPhysics`). A ray that hits a sheet of the heap names the scene's root, which is no body that stands still: the grid of a `Navigation` takes a hit on a height sheet as floor by the sheet itself (`isHeightSheet`).

**Effects.** `update` turns the frame's events into requests (a block broken, a collapse, an impact at 1.5 m/s or more; six a frame at most), and the scene, once it has walked its objects, calls `runEffects` on the destructibles that have requests or effects out: an effect is a node of a pool (`Scene::acquire`), and nodes do not come and go during the walk. Each is kept with its node's generation and its time left, and released when that runs out. A destructible keeps the scene its effects are out in, with the scene's `alive()` token beside the pointer: a node taken out of its scene (`Node::removeChild`) may outlive it, and `onDetached` gives the effects back only while the token holds.

**The body.** `syncBody` makes one static compound (`PhysicsWorld::createCompound`) with a box for each standing block, at the node's place and turn with its size folded into the parts, and makes it again when the node moves. The destructible keeps the world's own life token (`softBodyOwner`) to know whether there is still a world to give the body back to. With no block standing it makes no body and keeps the world all the same: its chunks lie and fall in it.

**What has broken, kept.** `brokenState` writes a JSON text of the blocks that are gone, the health of those that have another than they were built with (`m_builtHealth`, set by `finishBlocks`; a health that is no finite number is never written), and each chunk's blocks with its `moved`. `setBrokenState` keeps the text until the destructible is built and on a node (`m_brokenPending`, which `brokenState` gives back meanwhile, so a scene that is never run writes what it read) and `update` puts it right after the build and before `syncBody`, so the body is made of what stands. `applyBroken` reads the whole text before it changes anything, and refuses one of another number of blocks or a building of which something has broken. It takes the blocks out with `removeBlock` under `m_restoring`, which leaves no rubble, makes each chunk as `comeOff` does but with no body, lying at its `moved`, sets the storeys that fell and `m_destroyed` from what stands without telling, and leaves `settle` to the next update, after `syncBody`: what stood condemned is condemned again. A chunk that is to fall again is marked (`Chunk::fallAgain`): one that was falling, and, when the update finds that the scene's heap of rubble is ground (`m_restoredLying`), every one that lay, since the heap is not in the text. `wakeRestored` wakes the marked chunks themselves at each update, as many as the limit of moving chunks leaves room for: those that were falling first, then those that lay from the lowest up. The scene writes the text under `broken` in the destructible's object and gives it back on load. A piece the destructible switched off when it was built from pieces (`m_taken`, `tookPiece`) is written by `writeNode` as active, so the file has its pieces to build from.

## Cloth, rope and spring bones

### Cloth and rope

`Cloth` and `Rope` are node objects simulated as Jolt soft bodies in the scene's `PhysicsWorld` (`SoftBody.h`: `createSoftBody` from points, inverse masses and triangles or edges; `setSoftBodyPins`, `setSoftBodyWind`, `softBodyPoints`).

- The body's points collide with the scene's colliders on the layers its own layer collides with. It pushes nothing back, and soft bodies do not collide with each other.
- A `SoftBody` is a solid on the same soft bodies: a grid of points that fills the mesh of its node (`buildSoftLattice`), held by lengths along the sides and the diagonals of its cells. After each step `PhysicsWorld` pulls every tetrahedron of the grid back towards its volume at rest (`holdSoftVolumes`). Jolt's own volume constraint is not used: it takes the size of a volume and not its sign, so a tetrahedron that a heavy body turns inside out is pushed further out at every iteration and the points end up kilometres away. Every frame the `SoftBody` puts its node where the body is (the best rigid fit of the rest shape to the points) and hands the node's `GameObject` a deformed copy of the mesh's vertices (`GameObject::setDeformedVertices`).
- A `Cloth` builds a rest shape in its node's space (`buildClothShape`: a sheet that hangs from the node, or a tube around it) and pins the top row, its two corners, the left column or nothing (`clothPinned`).
- A `Rope` is a line of points from its node, its far end free, pinned to a point beside the node or to another node (`Scene::ropeEndWorld`).
- Both measure in metres: the node's world matrix is used without its scale (`softBodyFrame`), because bones are often scaled.

Simulation:

- `Scene::updateEffects` calls their `update` while the world steps, before the physics step. It makes the body when there is none and hands the pins' world positions and the wind to the world.
- `PhysicsWorld` writes them into the body before every tick (`driveSoftBodies`), so it does not matter who clocks the ticks.
- Pins that jump more than a metre in a tick take the whole body with them.
- A physical setter drops the body and the next update starts it again from rest.
- Nothing simulates in the editor, where the scene's physics stepping is off: it draws the rest shapes.

Drawing (`Scene::submitEffects`):

- The points are read back, and the pinned ones are put where the node is this frame, so the cloth does not come off a character between ticks.
- A `Mesh` owned by the object is rewritten (a grid with smooth normals, or a tube around the rope's line, `buildRopeTube`) and drawn through `drawMesh` in world space with the library material the object names. It takes the scene's style, light and shadows on the three backends.
- `drawMesh` reads a `GameObject` behind its object pointer, so each keeps one of its own for that.

Character clothing is the same two objects on nodes under bones, with kinematic capsule colliders on the bones.

### Spring bones

`SpringBones` is a node object for secondary motion of bones a character already has (hair, tails, skirts, sleeves). It draws nothing; it turns bones. No physics world is involved.

Finding the bones:

- It sits on a node of the character and finds the character as the nearest node, from itself up, that has an `Animator` on it or on a child.
- The bones, and the bones that carry collider balls, are found by name under that node, again whenever the scene's structure version changes.

Each update:

- `Scene::updateEffects` calls `update` after `updateAnimation`, so each bone has this frame's animated rotation. That is the one found on the node, unless it is still the one this object wrote last frame (a bone with no track), in which case the animated rotation it had is kept.
- Each bone with a child is a pendulum. Its tip (where the child is) is carried by Verlet steps of 1/60 s with a drag, a pull toward where the animated pose puts the tip (`stiffness`) and a world force, then put back at the bone's length and pushed out of the balls (`radius` + ball radius).
- The bone is then turned by the shortest arc from the animated direction to the tip, part of the way between the last two tips when the frame falls between ticks, blended by `weight`.
- Parents are done before children.
- A character that jumps more than a metre between updates takes its tips along.

The skin is not posed from the scene's nodes but from the clip (`Animator::skinPalette`), so the rotations are also handed to the Animator (`setBoneRotations`), which puts them in the place of the clip's for the joints of that name in every palette. They are kept in a table beside the Animator, by its address, so the size of the `Animator` class does not change.

Nothing swings in the editor, where the scene does not step.

### Tail animator

`TailAnimator` is a node object for chains of bones that move as one thing: tails, tentacles, ears, hair, a spine. Like `SpringBones` it draws nothing, is not simulated by the physics world, sits on a node of the character and finds the character and the bones the same way, with one more rule (`bind`): above its node's parent, a child that has an `Animator` and a tree of its own is passed by when a chain's first bone is found in the branch the tail animator is in, since that child is another creature. Its settings are one struct (`TailAnimatorSettings`); its state is behind a pointer, so the class is the size of that pointer.

A chain is a line of bones, each the parent of the next, given by its first bone and, optionally, its last (otherwise the first child of each bone is followed). It has one point for each bone's origin and one for the tip. A value that changes along the chain (`slithery`, `weight`, `gravity`, the bones' `radius` and others) is read once for each point from its setting and that setting's curve. A chain whose first bone is under a bone of another chain of the same object hangs from it (`hangChains`): the chains are worked out by level, and one that hangs takes its parent's matrix from where the other's bones were just put (`placed`), not from the nodes.

An update is in three parts, so that the middle one can run off the frame's thread:

- `prepare`, on the frame's thread: finds the bones again when the tree changed, fades with the distance, and stops there with nothing to do when the weight is none, it is too far, or (`onlyWhenVisible`) no chain's box is in the camera's frustum. Otherwise it reads what the motion needs from the nodes: each bone's rotation and position, which are the animation's unless they are still what this object wrote; its parent's matrix; the colliders' places; the target; the scene's wind where each chain starts.
- `simulate`, on any thread: touches no node. The pose the motion starts from is made of numbers (`begin`): each bone's rotation in its parent (with `ignoreAnimation`, toward the one it had when first found; the first bone's with `rotationOffset` and the swing of `waving`; all of them bent by `reach` when `ik` is on), then each bone's rotation in the world and where the animation puts each point (`forward`). Under a parent whose matrix mirrors, a bone's rotation in its parent is kept as the mirror of what the node holds, so that the turns add up as they do in the world: `worldScaleOf` gives such a matrix a first axis below zero, `rotationOf` leaves the mirror out, and `write` mirrors the rotations back for the nodes. The ticks of this update run (`run`, `step`), each with the first bone where it was at that tick's time between the last update and this one, so a tick rate that is not the frame rate still sees an even movement. Then how the bones are turned and moved onto the points is worked out (`write`).
- `apply`, on the frame's thread: writes the bones' rotations and positions to their nodes (not with `skinOnly`) and hands them to the Animator.

`TailAnimator::update` does the three in a row. A scene does not call it: `Scene::updateTails`, at the start of `updateEffects` and only while the scene steps, updates the winds, then all the active tail animators together. They are put in waves (`orderTails`): one that moves a bone another one's chain hangs from, or a node that carries another one's collider or target, is in a wave before it (`movedNodes`, `watchedNodes`). Each wave is prepared, simulated with `parallelFor` when its tail animators have 256 bones or more between them, and applied. One that is no longer in the frame lists is looked for in the tree: found (its node was made inactive), it gives the bones back (`rest`: what it wrote on the nodes is taken back and its poses are taken from the Animator); not found, it is gone, and its poses are taken from the Animator by its address. The camera its frame is given (`tailFrame`) is the scene's own, or, when the scene was last drawn with a view given from outside (several scenes running, `submitGeometry` or the `draw` with matrices), that view.

One tick, for each point from the first that moves to the tip:

- It goes on with a share of the speed it had (`keep`, from `springiness` and `slithery`; less while it touches a collider when `slippery` is under 1).
- Where it is pulled to is the point before it plus the bone's vector, turned by one of two rotations or a blend of them by `slithery`: the rotation the animation gives the bone before (a chain that holds its shape), or the rotation the bone before that one was given at the last tick times the bone's own rotation in its parent (a chain where a turn takes one tick to pass each bone). `curving` adds a turn to either, and `tangle` makes the second one's turn away from the first larger or smaller.
- Gravity and wind turn that place about the point before, divided by how hard the point is pulled, so a steady push bends the chain by a steady angle.
- The point goes a share of the way there (`pull`, from `curling`), is slowed by `reactionSpeed`, is pushed out of what it collides with, and is held to its bone's length (`maxStretching`), to a plane (`axis2D`) and to an angle from the animated direction (`angleLimit`, or a range about one axis). It is then pushed out again: where the limits and a collider cannot both be had, the collider is.
- With `deflection`, a second copy of the chain's state (`plain`) is run without it; a bone bent there past `deflectionAngle` marks a bend, and the points before a bend in the first copy are laid toward the point past it.

Which point is the first that moves is `firstBone`: the second (the first bone turns onto it), the third (`anchor`: the first bone is as the animation has it), or the first itself (`free`: the first bone's origin is pulled to where the animation has it and held to its distance from its parent).

What a point is pushed out of (`collide`):

- The object's own shapes. `gapTo` gives how far a point is outside one and the way out; it is the only place that knows the shapes, and with `collide2D` it measures on the XY plane. With `collisionShape` `chain` the bone is held out too (`pushEdgeOut`): the place along the bone that is deepest in a shape is found by thirds, the gap being convex along it, and the bone's far end is moved by that depth over its share of the way.
- With `collideWorld`, the scene's solid bodies (`pushOutOfWorld`), through `PhysicsWorld::capsuleContacts`, a narrow-phase query that returns, for each body a capsule is inside of, the way out and the depth. A ray from where the point was a tick before stops one that would cross a static body, but not the underside of a one-way platform (`PhysicsHit::oneWay`). The body left out as the character's own is the nearest character controller from the character up, or the nearest body that is not static. The query only reads the world, so it runs on the pool; the scene makes one call first on the frame's thread, which is the one that puts the broad phase in order after bodies changed.
- With `collideChains`, the points of the object's other chains, each giving way by half, and never closer than the animation puts them.
- A touch is remembered for a few ticks and felt by the next two points: while it lasts a point takes `reflect` for its `slithery`. With `collisionDamping` what a point feels of a touch comes and goes slowly, what it was pushed is taken out of its speed, and it is pulled less hard when let go.

After the points, each bone's rotation is worked out again from them, the shortest turn from where the bone points given the bone before to where its point is, and kept (smoothed by `rotationRelevancy`) as what the bones after it follow at the next tick. That turn carries a roll of the bone before to every bone at once; with `rollLag` each bone keeps a rotation of its own (`rolled`) that goes only part of the way to the one before's each tick, and the difference about the bone's own line is added when the bone is written.

`reach` is a cyclic coordinate descent with a weight, an angle limit and a twist limit for each bone, from the last bone to the first or the other way (`ikInvert`). A bone whose end is past a target that is straight ahead has no turn that brings it nearer, so it is turned to one side, which folds the chain. `ikContinuous` starts from the bend of the frame before, `ikSmoothing` eases the target, `ikAlignEnd` turns the last bone as the target is and bends the others again for its end, and `ikStretch` makes the bones' vectors longer by what is left to the target, shared out by how much each points at it.

The points are kept as places from the first bone at the last two ticks, and shown between them by how far the update is past the last tick, added to where the first bone is now. Shown this way a character moving steadily carries its tail without the lag of one tick that points kept in the world would have.

The scene's structure version changes whenever a node comes or goes anywhere, and the bones are then found again by name. A chain found again with the same bones keeps its state and the animated pose it had, so a tail neither starts over nor takes the pose it was last given for the animation's each time something is spawned. One found with fewer or more bones keeps the state of the ones it still has.

The rotations and positions are handed to the Animator with `setBonePoses`, which keeps a list for each owner beside the one of `setBoneRotations`; `skinPalette` poses with all of them in one list (the rotations first, then the owners in the order they came, the first of a name being the one used), and a pose with a position moves the joint as well. An owner that goes takes its list away with `Animator::dropBonePoses`, which needs no Animator: it marks the entry, and the Animator makes its palette again when it next asks for one. An Animator takes its entry away when it is destroyed.

`Wind` is a node object with no state but three clocks: `Scene::windAt` adds up the active ones at a place, each the way its node points turned by a wandering noise, times a gust, plus turbulence, times a noise of the place. `TailSkin.h` makes a skin for a mesh that has none: a chain of nodes along a line, each vertex bound to the bone it is nearest to and, near a joint, to the next one as well.

`Content/TailAnimator.json` of the repository is a sample: a creature of boxes that runs in a circle, with a tail of seven bones that hangs under gravity and lies on the floor (a plane collider), two antennae on a second tail animator with other settings, and a wind.

## Liquids

### Liquid volume

`LiquidVolume` (`LiquidVolume.h`, a node object, `"type": "liquidVolume"` in a scene file) is a liquid simulated on the GPU through `GpuCompute`: particles that pour, splash, run downhill and fill what holds them.

It runs only while the scene runs, needs a renderer that computes, and is not deterministic.

#### Simulation

The method is MLS-MPM. The particles carry mass and velocity, and how the velocity changes around them (the affine matrix of APIC). A grid over the box is where they push on each other, so there is no search for neighbours.

A step is five programs (`liquid_common.glsl` holds what they share):

| Program | What it does |
| --- | --- |
| `liquid_clear` | Empties the grid. |
| `liquid_p2g` | Each particle adds its mass and momentum to the 27 cells around it, with atomic sums of fixed-point integers, which is what WebGPU allows. |
| `liquid_force` | Reads the density back from the grid and adds the push of the pressure and of the viscosity. The pressure only pushes: a liquid thinner than at rest is not pulled together. |
| `liquid_grid` | Turns momentum into velocity, adds gravity, moves the thin layers (below) and meets what is solid. |
| `liquid_g2p` | Gives each particle its new velocity and moves it, a ten-thousandth of a cell off its own way each step: two particles at one same point would move as one for ever. |

- Positions are in cells and velocities in cells a unit of the simulation's own time. The CPU turns metres and seconds into those.
- **Thin layers** (`spread`, off at 0). The pressure only pushes where the liquid is denser than at rest, and a layer less than about a cell deep is nowhere that dense: it would stay where it landed. With `spread` a sixth program, `liquid_column`, runs before `liquid_grid` and adds up, for each column, the liquid that lies on its ground, in cells of liquid at rest: the cells from one under the ground to five over it, and when the last of those is at least half as full as liquid at rest, the ones over them while they are that full, then the cell that holds the surface and the one over it. So a pool has its depth to its surface, which a thin layer beside it reads, and a stream that falls through the air over a layer is not counted. `liquid_grid` then moves the cells near the ground of a column less than two cells deep down the slope of the liquid's surface, as a sheet of water moves: the surface is the ground plus that depth, a neighbour whose ground stands over it is a wall, a dry neighbour is its bare ground, and each difference is held to a cell so a ledge pushes no harder than a step. It fades out between one and two cells deep, where the pressure takes over. A granular material does not run it.
- The simulation runs at 120 steps a second whatever the frame rate, four a frame at most.
- It lives in a box around its node, in world space (the node's rotation and scale are not read), and never leaves it.

#### Ground and movers

- The ground is a height for each column of the box, baked on the CPU by `bakeGroundHeights` (`Physics/GroundBake.h`, which the swarm shares, with `moverCapsule`): what a ray from the top finds first among the static colliders (`PhysicsWorld::raycastStatic`, which passes through every body that moves). There is no liquid under a bridge.
- `rebake()` casts the rays of every column again at the next update. `rebake(boxMin, boxMax)` casts them only for the columns under that box and one more each side (`bakePatch`), which is what a game calls while colliders change frame after frame, as when a wall comes apart.
- What moves (characters, bodies that are not static) is gathered each update as capsules with their velocity, where it touches the box. It is asked of `PhysicsWorld::overlapMovers`, which looks at the bounds of the bodies that move and at none of the ground, so a floor of many triangles costs nothing here. The grid takes their velocity inside them and the particles are put out of them, each up to a quarter of a cell past the skin: all of them on the skin itself would be a sheet the flow gathers into points. A frame holds `kMaxShapes` (128) drains and movers: the drains go in first, a mover there is no room for still floats and does not move the liquid, and the log says so once.

#### Sources and drains

- Liquid comes in through `fill` (a block at rest; the scene's `fill` list at the start) and `emit`, and leaves through `drain`.
- `LiquidEmitter` (`"type": "liquidEmitter"`, a node under the volume's) is a tap or a drain.
- The CPU never counts free slots: `liquid_emit` hands every free slot a ticket with an atomic counter and the first tickets become the new particles.
- `requestParticles` / `takeParticles` read the particles back some frames later.

#### Drawing

The liquid is drawn as a surface by `RenderSystem::drawLiquidSurface` (`LiquidSurfaceDraw`): one full-screen pass over the lit picture, after the light and before the reactive fog and the transparent draws, that sends a ray through the liquid's grid for each pixel. The shaders are `liquid_surface.glsl` and `liquid_surface_body.glsl`, shared by `liquid_surface.frag`, `vulkan/liquid_surface.frag` and `vulkan/liquid_surface_view.frag`.

- The grid is the buffer the last step left, a vec4 a cell whose w is the mass the particles gave it, read from the fragment shader as a storage buffer. Nothing else is computed for the picture.
- The ray steps a cell at a time through empty cells and half a cell near liquid, finds where the density passes a part of the density at rest (`surfaceLevel`), takes the normal from the slope of the density, and goes on to measure how much liquid is behind.
- What is behind is the lit picture, copied first (the copy the distortion draws use), read where the ray bent by the surface would come out.
- The liquid's colour hides it by the thickness (`opacity`), the surface mirrors the ambient light at a glancing angle (or, with `reflection`, the lit picture: below) and carries the sun's highlight, and the scene's fog is applied to it.
- The ray ends at the scene's depth, so the liquid is hidden by what stands in front of it.
- Under the styles of flat tones the look is flat: two tones, a hard highlight and no bending.
- **Reflection** (`reflection`, off at 0, for a `LiquidVolume` and a `LiquidSurface`). The mirrored ray is followed through the world in the same pass (`liquidMirrored`), by steps that are two pixels of the picture at first and grow after 48 of them, 112 at most. Where it passes behind what the depth buffer shows, the place is found between the last two steps and the lit picture is read there. How much of the mirror that gives falls off with how far behind the ray passes (0.4 m plus 6 % of its length), and the ray goes on with the rest: a sharp limit shows the stair of pixels of an edge as teeth. What the ray is behind for three pixels or fewer is not taken, and each pixel starts a part of a step off its neighbours. A ray that met nothing sees what is at the end of it, the place in the picture a ray that goes on for ever comes to: the sky there, a window being the sky seen through a wall, or anything farther than the ray was followed. A ray that leaves the picture over open sky sees the sky too, as drawn at the place it left by (`liquidOpenSky`): open is the sky being the whole of that edge of the picture, by four places along it, and the eye looking up at the place, so a window that reaches the top of the picture is not taken for more sky and a sea with no bed is not taken for sky under the horizon. Where it leaves it over anything else, the mirror shows the ambient light. The amount mirrored is Fresnel's (2 % head on) times `reflection`; the ray is followed for every pixel of the liquid, since two parts in a hundred of a flame still show. The lit picture is copied once, before the transparent pass and any liquid, so a liquid does not mirror another, nor what that pass draws after it: particles, the overlay of an emissive material, sprites, transparent materials.
- **The sun.** Its colour on the liquid and its highlight are multiplied by how much of the sun reaches the surface: `directionalCascadeShadow`, as the scene's light reads the three maps (each blends into the next, and the shadow fades out where there is no farther one), mixed with the light's `shadowStrength`. The sun of the block is the light those maps are of (`LiquidSunShadow::light`), so what lights the liquid is what shades it; with no maps it is the first directional light. With the eye under the water the question is asked at the eye. Under the styles of flat tones the shade is the darker of the two tones, with a hard edge.
- **The other lights.** A point or a spot light is taken at the middle of the liquid's box: all of them together add to the light from all round, the same over the whole liquid and with no shadow, and with no sun the strongest stands for it. With `localLights` (`LiquidSurfaceDraw::localLights`, off by default) they are taken one by one instead (`liquidLamps`): `fillLiquidSurfaceBlock` lists the first six of the frame's lights that reach the liquid's box, which are the nearest to the camera, and copies their shadow maps after the sun's three while there is room (twelve maps: one for a spot, six for a point light; a light left without casts none on the liquid). Each lights a pixel as a surface there is lit (`mhLightVector`: its fall with the distance and its cone), as much of the liquid's colour as the sun gives and a highlight, and its map is read as the scene's light reads it (`mhCubeShadow`, `spotProjectiveShadow`, with the light's own filter and strength). Under the styles of flat tones a pixel is in a lamp's light or out of it, with a hard edge to the shadow.
- The block of parameters is filled the same way for the three renderers (`Render/LiquidSurfacePass.h`). Vulkan has `VulkanLiquidSurface`, a pipeline inside the transparent pass.

Limits:

- The detail is that of the grid, so a sheet or a drop thinner than about half a cell fades out.
- The liquid casts no shadow and takes none.

`setDrawParticles` draws each particle as a small instanced octahedron instead (`liquid_present`, `drawMeshInstances`), to look at the simulation.

#### Report for the game

The game reads the liquid through a report. `liquid_report` writes a coarse grid (32 blocks a side at most, each a block of cells) of how full of liquid each block is and how that liquid moves, the cells under the ground left out of the count. It is read back as soon as the last one has arrived, two or three frames late.

`fillAt`, `velocityAt`, `surfaceHeight`, `fillIn` and `volume` answer from the last report on the CPU, for behaviours: a level that rises, a current, a basin that has filled.

#### Buoyancy

At each update, a dynamic body in the box has the liquid's level read at four points round it (round it, not in it: the liquid is pushed out of where the body is). Its velocity is changed through `PhysicsWorld::setBodyVelocity`:

- By the weight of the liquid it displaces over its own mass: the liquid's `density` over the body's, which is its mass override over its collider's volume, or water's with none.
- Toward the liquid's velocity (`drag`).

The body is its upright capsule for this, so nothing rights a boat that leans. The liquid takes no push back from the body beyond being moved aside. The shared code is `floatBody` (`Physics/Buoyancy.h`).

### Sand

A `LiquidVolume` with `granular` on is a granular material (sand, gravel, loose earth) and not a liquid, in the same simulation.

#### Simulation

- `liquid_force.comp` gives each particle, besides its pressure, the stress it keeps while its shape is held. That is six numbers: the `w` of the three columns of its affine matrix and a sixth `vec4`, `shear`.
- The stress grows each step by how the material around it shears, turns with it, and is cut to what the pressure lets it hold: `grain.y` times the pressure plus `grain.z`, the cohesion. Under that it is a solid and stands in a heap; over it, it flows.
- The angle of repose comes out of `frictionAngle` without anything measuring slopes.
- A small cohesion is always there (`kSkinCohesion`): the skin of a heap is under no pressure and would run off it like water.
- `liquid_grid.comp` makes it rub on the ground and on what moves by how hard it is pressed on them (Coulomb, `grain.w`).

What moves, for sand, is the box colliders that are not static, as boxes turned any way (`LiquidShape` kind 2: centre, half sizes, a quaternion, a velocity and a spin; `LiquidVolume::gatherBoxes`). Each is at least a cell and a half thick so the grid sees it: a blade, the plates of a bucket, a truck's bed. Nothing floats in sand.

#### Drawing

Sand is drawn by the liquid's own pass (`liquid_surface_body.glsl`, `liquidSolid`) as an opaque surface lit by the sun and the sky, shaded by its own heap along the way to the sun through the grid, with a grain made of noise in the world. In the styles of flat tones it has three tones and a darker contour.

- It takes the shadow the sun casts from everything else. The pass reads the sun's three shadow maps from the atlas (the first three of `shadowMap` and `shadowTile` in the surface's block, filled by each renderer from where it keeps them; `directional_cascade.glsl`, eight taps), with the heap's own smooth normal.
- It takes the other lights as a liquid does: together and with no shadow, or with `localLights` one by one, each with its shadow maps. The heap does not shade itself from them.
- It writes no depth.

#### Shadows cast by sand

With `castShadows` (an option of the volume, off by default, granular only) the sand casts a shadow.

- Each renderer's shadow pass, after the meshes of a map of the sun or of a spot light, draws a triangle through the pixels of the tile the volume's box covers (`fillLiquidShadowBlock` in `Render/LiquidSurfacePass.h`: the block and that rectangle).
- `liquid_shadow.frag` sends a ray of the light through the grid for each pixel (`liquid_shadow_body.glsl`, the same march as the surface over `liquid_density.glsl`) and writes the depth where it meets the heap, a cell and a pixel of the map behind the surface so the lit side does not shade itself.
- The ground, the machines and the heap itself take that shadow as they take any other, in every style, and the light shafts with them.
- A map the box reaches is drawn again every frame: a heap is never taken to stand still.
- Point lights are left out: their maps hold a distance, not a depth.

### Liquid surface

`LiquidSurface` (`LiquidSurface.h`, a node object, `"type": "liquidSurface"`) is a sheet of water with waves: a lake, a pond, a puddle. The water does not pour or fill. It is a rectangle of the world at its node's height with a field of heights on it, 512 cells a side at most. A volume and a surface do not know of each other.

Two compute programs run over `surface_common.glsl`:

- `surface_step` pulls each cell toward the mean of its four neighbours (the wave equation, at 60 steps a second, the speed held to what the cell allows) and adds what moves through the water, read from two buffers in turn.
- `surface_report` writes the coarse grid the CPU reads back (64 blocks a side at most), as the volume's does.

Shore and movers:

- The shore is where the ground comes over the level: `bakeGroundHeights` from two metres over the water. Those cells are dry, send the waves back, and are not drawn as water because the ground stands in front. The pass still draws the sheet through them, so a dry cell holds, for the picture alone, the mean height of the four cells beside it, kept a centimetre under its own ground: the surface goes on under the shore at the height it reaches it with, does not stand as a rim round every stone when the water is not at its level, and is not drawn over a bank lower than the waves beside it.
- The water stays at its level. A splash throws the water under it down and the water round it up, as much (two cones of the same volume, the outer one one and a half times as wide), and so does the vertical part of a body's push: pushed down alone, every one would leave the whole sheet lower, for as long as the waves take to die. A splash is at least a cell and a quarter in radius, and as much weaker as that made it wider. What is still left of a height that stays (a wave cut off at `maxWave`) each cell gives back by itself: it keeps the mean of its height over the last half second (the y of the cell), and that mean goes in two seconds, the two times chosen so the level comes back without swinging. A wave passes too fast to count; and since it is each cell's own, a basin the shore cuts off from the rest keeps its own level.
- What moves is gathered as for the volume. A body that crosses the surface piles water up ahead of it and leaves a hollow behind, which is its wake. `splash` throws a ring. `takeHeights` gives a dry cell as 0.
- Dynamic bodies float in it through the same `floatBody` (`Physics/Buoyancy.h`) the volume uses.

It is drawn by the same pass as the volume (`LiquidSurfaceDraw::kind` 1). The ray meets the field of heights between the top and the bottom of the waves, the normal is the slope of the heights, and the thickness is all the water down to what the depth buffer has under it, so the shallows are clear and the deep takes the colour.

`surfaceHeight` and `depthAt` answer for behaviours.

## Expressions

Expressions move a character by parameters: a name and a value between two ends.

### ExpressionRig

`ExpressionRig` (`ExpressionRig.h`, a node object, `"type": "expressionRig"`) holds a character's parameters and the expressions made of them, and sits on the character's root node.

- An expression is a name and what it does to some parameters (set, add or multiply). It comes on and goes off over a fade, and several stack in the order they were put on.
- Each frame a parameter's value is its base (what the game, the inspector or MCP set) with the expressions that are on over it, held to its ends.
- What a parameter does is not the rig's business: in 3D it moves blend shapes, in 2D a puppet.
- The rig runs in the editor too.

### Blend shapes (3D)

- `Mesh` keeps `MeshMorph` records: a name, the vertices a shape moves, and what it adds to their positions and normals.
- The model importer reads them from the file's animation meshes when it cooks a skinned character, and `.mhmesh` stores them in a blob of their own (`docs/mesh-format.md`).
- `blendMeshMorphs` mixes them on the CPU.
- `GameObject::setMorphWeights` gives an object a copy of its mesh with the shapes mixed in, made again only when a weight changes, which it draws in place of the shared mesh. The skin is the same, so the Animator's palette poses the copy as it poses the mesh.
- A rig's deformers (`ExpressionDeformer`: a parameter, a centre, a radius, a push along the surface and a shift) are blend shapes the rig makes by itself. `buildDeformerMorph` makes one of a mesh: each vertex within the radius takes `(1 - (d / r)^2)^2` of the movement, vertices at one place move along the mean of their normals so a texture seam does not open, and the normals turn as the triangles around them do. The rig keeps the shapes per object, makes them again when the mesh, the deformers or the node's name change (a deformer may name the node whose mesh it is of), and gives them to `GameObject::setMorphs` beside the weights of the mesh's own shapes, so a mesh with no blend shape gets a copy too. The object blends other shapes into the copy it has, and makes a new copy only when the mesh itself changed: a deformer dragged in the inspector does not hand the renderer a new mesh each frame.

The rig walks the meshes on its node and under it every update and hands each the weights of its shapes, by name. One parameter moves every shape of that name, so a face split into brows, eyes and mouth moves as one. A shape with no parameter gets one from 0 to 1 by itself.

### Puppet asset (2D)

`PuppetAsset` (`PuppetAsset.h`) is a drawing cut in pieces, read from a `.mhpuppet` (JSON) with an atlas beside it. Everything is in the pixels of the drawing's canvas.

- A piece is a region of the atlas with a mesh over it. It keeps the rectangle of the canvas its picture covers (`region`), so its mesh can be made again.
- A deformer moves what hangs from it, pieces or other deformers. A rotation deformer turns and scales about a pivot. A warp deformer bends a rectangle with a grid of points.
- Pieces and deformers have key forms at some values of one or two parameters, blended in between (along one, or across the four corners of two) and held past the ends.
- A piece may be a shape (`PuppetShape`) and not a region of the atlas: its vertices are the points of an outline, filled with a colour or drawn as a line. A file with no atlas is drawn with shapes alone, over the scene's white texture (or a white pixel of its own in a UI widget); one with an atlas names a white point of it (`plain`) for them.

`evaluate` works a pose out on the CPU, in this order: each deformer's form, each piece's form, the piece through the deformers above it from the nearest out, the pieces in their order, and a piece with clips cut triangle by triangle to the meshes of the pieces it names (to their meshes, not to their pictures' transparency).

A shape is made into triangles each time, between its form and the deformers:

- `shapeOutline` draws the outline through the blended points: a cubic between each two, leaving each point the way the outline goes there (between the way it comes and the way it leaves), straight at a sharp point and at the ends of an open one. The pull at each end grows with the turn between the two points, so points spaced round a circle draw a circle.
- The deformers above move the outline's points, not the few it is given by, so a warp bends the curve.
- `fillOutline` cuts ears off a closed outline for the fill. It never covers more than the outline encloses, so an outline that goes back over itself (an eye shut) draws nothing. Those triangles are also what another piece is cut to.
- `buildShape` adds the line as a strip along the outline, thinning toward the ends of an open one, and where edges are soft a ring that fades out past the fill and past each side of the line. The fill and the line are a layer apart.
- The vertices carry the shape's colour over the piece's colour, the alpha in the vertices' alpha, and the atlas's white point as texture coordinates. `Puppet` asks for hard edges when it is lit, since the cutout shaders ignore the vertices' alpha; a shape that multiplies or adds stays soft.

The pose is one list of triangles in drawing order with each piece's opacity in its vertices' alpha, in runs (`PuppetRun`) of the pieces laid the same way: over what is behind, multiplying it (`"blend": "multiply"`) or adding to it (`"blend": "add"`). A puppet whose pieces are all laid over is one run and one draw. A run that adds carries its pieces' `glow`, how many times their colour is added, so pieces of different glow are runs of their own; the colours in the vertices stay as drawn. `evaluate` also takes a colour for each piece and writes it in that piece's vertices' colour, which the sprite, cutout and UI shaders multiply the atlas by; `PuppetPieceColors` keeps those colours by piece name for `Puppet::setPieceColor` and `PuppetWidget::setPieceColor`.

### Puppet node object

`Puppet` (`Puppet.h`, a node object, `"type": "puppet"`) draws a `PuppetAsset`.

- It gives the `ExpressionRig` on its node the file's parameters and expressions, reads the rig's values each update, and makes its mesh again when one changed.
- It follows the rig on its own node or, with none there, the nearest on a node over it. One rig on the character's root therefore moves its blend shapes and its drawn face. `Scene::createPuppetNode` gives no rig to a puppet made under one.
- Unlit, it draws through `drawTransparent` as a sprite is drawn, with no light, in the node's XY plane with the file's origin (the feet) at the node. It needs nothing specific in a renderer.

Lit (`Puppet::setLit`), it goes through `drawMesh` with a material of its own, the atlas cut out with the cutout shader of the scene's style. It takes the scene's light, style, fog and shadows and casts a shadow.

- The pose carries each piece's place in the drawing order in its z. Lit, the pieces stand 0.3 mm apart by it so the depth buffer keeps their order.
- The runs that multiply or add are not in that mesh's draw: they go through `drawTransparent` over the lit picture (`TransparentBlend::Multiply`, `TransparentBlend::Additive`), behind what is drawn after them by that depth. What adds is light: its colour times its glow, which over 1 is past white in the HDR picture, where the camera's bloom takes it. Unlit, every run goes through `drawTransparent` in order, the same way.
- A run that adds is tagged `RenderSystem::tagTransparentSorted`. The renderers sort the transparent draws that blend and multiply far to near and leave one that adds in the slot it was queued in (`sortTransparentByDistance`, `Render/TransparentSort.h`, one rule for the three); a tagged one is sorted with them, and draws equally far keep their order, so the light stays between the runs it was laid between whatever else transparent is in view.
- Every triangle is turned to face +Z, by the way it goes round in the node's plane: the canvas has y down and the plane y up, a shape goes round the way its outline was drawn, and a deformer may turn a piece over. A renderer turns the normal of a back face, so a triangle left facing away would be lit from behind.
- Its mesh has no coarse form (`Mesh::setCoarseLod(false)`), so it is drawn as authored at every size on screen. The coarse form of a mesh joins the vertices that are near each other (`Mesh::rebuildCoarse`), which closes a drawn line and lays the pieces over each other, and a face on a head is small enough on screen to be drawn with it.

A face of sprites on a 3D character is a `Puppet` under the head's bone: the Animator poses the bones' nodes, so the puppet's node goes with the head.

`Puppet::setWrap` wraps the sheet over an ellipsoid of the head's half sizes that touches the node's origin from behind (`wrapPuppetPoint`). A distance along the sheet becomes that distance round the surface, up to a quarter of the way; each vertex takes the ellipsoid's normal; and lit, each piece stands 0.3 mm further off the surface than the one before. A triangle is flat between its corners, so the pose's triangles are cut first (`refinePuppetPose`) until no point of one is more than 0.1 mm under the ellipsoid where it curves the most: a wide piece would otherwise sink behind the pieces under it and into the head. It is worked out on the CPU when a parameter changes, with no extra pass.

### Puppet in the UI

`ui::PuppetWidget` (`UiPuppet.h`, a document widget of type `puppet`) has its own texture for the atlas and its own `ExpressionRig`, worked out with `advance` by the clock. It fills the panel's quads with the pose fitted into its rectangle, a triangle as a quad with its last corner twice.

### Life

What a character does by itself is the rig's too (`ExpressionLife`, `setLife`, or the same as JSON through `setLifeJson`, which a scene's rig and a puppet's file both carry as `life`). It is worked out after the expressions each frame and never written to a parameter's base.

- **Blink.** It shuts its targets toward a closed value each (so a parameter where 1 is open and a blend shape where 1 is shut both work) in 70 ms, holds 40 ms and opens in 130 ms, every 0.4 to 1.6 of its interval.
- **Breath.** It adds a raised cosine to a parameter.
- **Look.** Two numbers from -1 to 1 go toward where they were told (`setLook`, or `lookAt` a point of the world, measured each update from the node) by an exponential, and add to their targets by an amount each.
- **Springs.** They come last and read the others. Each follows the sum of its inputs (parameters by weights, and the node's place along its own right by `move`) as a mass on a damped spring, in steps of a 120th of a second so it swings the same at any frame rate, and adds how far behind it is, by its scale, to its output. That gives hair and cloth with no bones: a parameter that swings.
- **Lip sync** (`lipSync`). The mouth follows a voice. Each audio backend keeps, for every clip it loads, the RMS of each hundredth of a second (`Audio/AudioLevel.h`). `audio::sourceLevel` reads it where the source is playing (OpenAL's offset on desktop, the clock since it started on the web) and `Sound::level` gives it to the rig, which opens the mouth by `(level - floor) * gain`, fast, and shuts it a little slower. It is the clip's loudness, not what is heard, so a quiet or muted voice still moves the mouth. It goes by loudness, not by vowels.

### Parameters in animation clips

`AnimationClip::parameters` are tracks of numbers by parameter name. In a `.mhclip` they are a `"parameters"` array of objects with a `"name"` and a `"keys"` array, each key an object with `"t"` and `"v"`. Values run in straight lines between keys.

- The `Animator` gives them each update to the rig on its node, on a node over it or on one right under it (`ExpressionRig::beginClip`, `setClipValue`), as a layer between the base and the expressions.
- In a blend between two clips, a parameter both have goes from one number to the other, and one only the old clip has lets go.
- The importer writes those tracks from a model's blend shape animation, by the shapes' names.

### Puppet editing

A puppet is made in the editor.

- `PuppetImport` makes a puppet of a layered drawing: a reader of Photoshop layers, an atlas, and a mesh of cells over what each layer shows.
- `Editor/src/PuppetEdit.h` has the changes to a `.mhpuppet`: parameters, a piece's mesh made again from its picture or from vertices given, its keys, its forms, and shapes made or changed (`puppetSetShape`). The atlas `makePuppetFromLayers` packs has a block of white for them, and importing a drawing again keeps the shapes; it writes the atlas only once the new puppet is known to be read, and refuses a drawing with a layer named as one of the puppet's shapes. It also adds and removes deformers (kept in an order where each comes after the one it hangs from), hangs pieces and deformers, gives a deformer its keys and forms, cuts a piece to others, and sets the expressions and the life.
- Each change is made on the file's JSON, so what the editor does not know of a file is kept, and is tried on a `PuppetAsset` before it is taken.
- The MCP tool `puppet_edit` exposes those changes, and the puppet editor window (`EditorPuppet.cpp`) does them by hand on a canvas.
- `PuppetAsset::shapePiece`, `deformPoint` and `poseDeformer` give an editor one piece as it is drawn, a point through the deformers and a deformer's own form.
- The window draws a rotation as a hinge with a handle for its angle and a warp as its grid, taking a drag back through the deformers above. Its Play runs an `ExpressionRig` of the file's parameters, expressions and life on the canvas.

## Swarm

`Swarm` (`Swarm.h`, a node object, `"type": "swarm"` in a scene file) is a crowd simulated on the GPU through `GpuCompute`: tens of thousands of agents, each a sphere, that walk to a goal, do not overlap, and pile up against a wall until they are over it.

- It lives in a box around its node, in world space (the node's rotation and scale are not read).
- It runs only while the scene runs (`physicsStepping`), needs a renderer that computes, and is not deterministic.
- In the editor a swarm is its box, its goal and its first batches (`drawSwarmGizmo`), set from Create, the inspector or MCP (`set_swarm`, `set_swarm_spawner`).
- `SwarmSpawner` is a node object under the swarm's node that puts agents in at a rate, up to a limit.

### The map

The CPU works out a map of the box and the GPU reads it. For each cell it holds:

- **The height of the ground.** The tallest of four rays cast down through the static colliders. A wall is a tall cell, a wall thinner than a cell is still found, and nothing is under a bridge.
- **The way.** The cheapest path to the goal, by Dijkstra out from the goal (`buildFlow`). A step taller than `stepHeight` is not closed but costs `climbCost` metres for each metre of it: the crowd goes round a wall when there is a way round and to its foot when there is none. The cost of a cell is multiplied by the scene's `NavArea` boxes (`navigationNodes`, the same reading a `Navigation` bakes with), so the crowd and the navigation mesh agree on mud and roads without the swarm needing a mesh. With `setNavMesh` a cell that is not floor of the scene's `Navigation` costs a thousand times plain ground (`FlowJob::stepCost`, the larger of that and the cell's own cost), so the way keeps to that floor while there is one; the cost without it is added up beside (`FlowJob::plain`, kept as `m_cheapestPlain`) and is what the map's third block gives the step as the distance to the goal, so who is held up is not judged by which side of the floor's edge it stands. `navFloorIn` asks `Navigation::floorAt` at the middle of a cell and at four points toward its corners, at the height of the swarm's own ground (the highest of four places of the cell, so the two may differ by more the larger the cell is), and `m_navFloor` keeps a byte a cell. `watchNavigation` looks for the navigation about once a second (`findNavigation`, by the agents' radius, as `Scene::navigationFor`), and at every update while it waits: it knows the navigation by its `serial` and `revision`, does not read one that has a bake to do (`bakePending`, `baking`), reads the map a couple of milliseconds an update into `m_navReading`, which takes the place of `m_navFloor` when it is whole, and starts the ways again in slices. `rebake(box)` makes it look at once, and reads the box again when the navigation is as it was read; `rebaking()` is true while any of that is to do (`m_navWaiting`). `NavMesh` counts its polygons once for each change of its tiles, since `floorAt` asks whether there is a mesh every time.
- **How high the pile may stand.** The wall the way goes up, less `pileSlope` for each metre back from it. This keeps the crowd on the ground: a jam in open field does not stack.

With a `patience` the map holds three such ways, a block of cells each, and an agent follows the one of its level (`wayLevels`, `swarm_step.comp`):

- **Level 0** is the cheapest way above.
- **Level 1** keeps off the held up. They are counted in a map of their own (`heldSideWanted`, by `swarm_report.comp`) and smoothed in `updateCrowd`; a cell packed with them costs `crowdCost` times more (`startFlow`). It is worked out again as a job about once a second when the crowd has changed. Only the first block holds the ground: in that place the second holds how much its way costs over the cheapest, as a share, and the third how far the goal is by the cheapest way.
- **Level 2** is the way of level 1 with `overClimbCost` in place of `climbCost`, worked out after it in the same job. An agent on it may stand one agent high anywhere, so it walks over a queue to the wall behind it, and at the foot of that wall it climbs it by itself.

The level and its clock live in the agent's slot of the states' buffer. Once a second an agent reads how far the goal is by the cheapest way (the x of the third block) and compares it with a second before: its clock runs while that got shorter by under half of what its speed makes, climbing counted, and runs back over seven tenths; past its patience it goes up a level. A way that turns back against the cheapest one is not followed: the agent keeps to the cheapest until its own leads on or aside. It goes back to level 0 after `kCalmSeconds` of walking a way that is the cheapest one again, or when it is held up on level 2 and the share in the block of level 1 is under `kJamShare`.

`rebake()` makes the map again after colliders change, all of it in one update. `rebake(boxMin, boxMax)` casts the rays again only for the cells under that box (`bakePatch`), writes their heights into the map at once, and works the way out again as a job that `stepFlow` advances for `kFlowSliceMs` milliseconds each update (`m_flow`); the map takes the new way and pile when the job ends. A whole rebake or a changed goal, cost or slope ends a running job by building the way in that update.

### Simulation step

Steps run at 60 a second, three a frame at most. Each is three programs:

1. `swarm_clear` empties a hash table of cells.
2. `swarm_grid` has each agent put itself at the head of its cell's list with one atomic exchange (no sorting).
3. `swarm_step` reads the agents as they were and writes them as they will be, into a second buffer.

`swarm_step` applies, in order: steering toward the way; gravity; half of each overlap with the neighbours in the 27 cells around, undone; a climb when those ahead stop the agent and the pile may stand higher here; movers (characters and moving bodies, as capsules), which push the agent out of them whole; walls, one axis at a time; the ground; and the velocity taken from what it really moved.

### Drawing

Agents are drawn as a skinned mesh of the scene's library with a walk clip and a death clip (`setModel`), or as a capsule when there is none. More models can be added: every agent is drawn as one of them, always the same one, in equal shares. Each model is drawn with one material.

A draw has one pose for all its copies, so the existing skinned and instanced pipelines of every style draw the agents with no shader of their own (on WebGPU, `gbuffer_skin_instanced.vert`). The clips are sampled once on the CPU into `poseCount` palettes each (`poseSkin`), and the agents are sorted into bins by pose. Each bin is a run of the instance buffer with a place known beforehand: nothing is counted first and nothing compacted after.

How poses are given out:

- The living walk. Agent i is always in walk bin i mod K, and the CPU turns the palette each bin is drawn with as the clock runs. Every agent walks, no two neighbours are in step, and a bin can never hold more than its share. An agent's legs do not slow when it does.
- The dead go by how long they have lain: one small bin for each step of the death clip and a last one, the lying pose, that holds everyone. A dead agent that finds its bin full goes straight to the last.
- Every bin is there twice, near and far. The far one draws the mesh's coarse indices (the ones the engine draws a distant mesh with).

`swarm_draw`, once a frame, puts each agent the camera sees (a sphere against the view-projection, and a draw distance) into its bin by adding one to the bin's count, which is the second word of its record in the indirect buffer, and writes its matrix there, with a size of its own. The CPU then issues two draws a pose, each with its palette.

- The near bins cast shadows (`setCastShadows`).
- `requestDrawn` reads the counts back.

Everything the GPU is asked happens in `Swarm::submit`, from `Scene::draw`, which hands it the model's mesh and the camera's eye. `Swarm::update` only bakes, gathers the movers (`PhysicsWorld::overlapMovers`, as the liquids do) and counts time, so nothing shows before play and the editor shows no agents.

`requestAgents` asks for the whole agent buffer and `takeAgents` has it some frames later. `Scene::destroyGpu` gives the buffers back before the renderer goes.

### Rounds: damage, shots and queries

The game's side is a round for each frame that simulated, after its steps. What a behaviour asked since the last one goes up with it as a list of at most 64 shapes:

- Damage over a sphere, a capsule or a cone (`damageSphere`, `damageCapsule`, `damageCone`), applied once.
- A shot that hurts only the first agent it meets (`shoot`).
- The standing questions "who is nearest to this point" (`addQuery`, up to 32).

A shot and a query are the same thing, a probe. In `swarm_probe` every agent inside it races for an atomic minimum over one word that packs its distance (14 bits) above its own number (18 bits). In `swarm_hit` the one whose number is left takes the damage and writes where it is.

`swarm_hit` also takes the area damage and, when an agent's health is gone, writes a death record and turns it into a corpse. A round holds 1024 deaths. An agent that finds it full stays alive with no health and dies in the next, so none is lost (50 000 at once take about fifty rounds).

`swarm_report` counts who is alive, who is in each of up to 16 boxes (`addZone`) and who is in each cell of a 64 x 64 map of the box (`densityAt`, `densest`).

The counts and the records are read back and arrive some frames later, in order:

- `queryResult`, `zoneCount`, `aliveCount` answer with the last round that arrived.
- `takeEvents` hands over the deaths and each shot's hit or miss with the tag it was fired with.
- At most 8 rounds are on their way at once. A frame beyond that keeps its shapes for the next.

### Corpses and spawning

A corpse lies `corpseSeconds` and its slot is then free on the GPU. The CPU learns of the death from the event, waits the same time and half a second more, and gives the slot out again. New agents therefore go to scattered slots, so they travel as a list (`swarm_spawn`: one write and one pass, 4096 a frame).

### Rag dolls

With `ragdolls` above 0 a dead agent of a humanoid model takes a rag doll instead of the death clip (`SwarmRagdoll.h`, `swarm_ragdoll.glsl`): 15 points held by sticks, given out by `swarm_doll_start`, moved against the height map by `swarm_doll_step`, and drawn by `swarm_doll_draw` as 11 rigid pieces of a mesh cut for it, a matrix a piece.

### States

A state is something the game defines, not the engine: a `SwarmStatusType` (a name, a share of the walking speed, damage a second, how long it lingers after a zone, and the child emitter that shows it). A swarm has eight at most (`kMaxStatusTypes`), so fire, ice, tar and poison are four rows of one list and none of them is code.

Storage:

- An agent's three vec4 are full, so the states live beside the agents in a buffer of floats (`swarm_common.glsl`): first a table of what each state does, written when the list changes, then eight floats a slot, the seconds the agent is still in each.

How a state is applied and runs:

- Being put in a state is asked for like damage, as a shape of a round (kind 4, the state's number and the seconds in it). `swarm_hit.comp` writes the longer of the time the agent had and the new one.
- `swarm_step.comp`, which has the time of a step, counts every state down, multiplies the shares of the speed of those that are on, adds their damages and takes them from the health, to zero and no lower. It walks the agent at that share of its pace without changing the pace it keeps.
- `swarm_hit.comp` is what sees an agent with no health and makes it die, with its record and its event, as for any damage.
- `swarm_spawn.comp` clears the states of a slot it gives out, so a new agent is not born in the state of whoever died there.

Two things a state may also do are options of its row, off unless set:

- **Spreading.** In the loop where `swarm_step.comp` meets the neighbours an agent overlaps, it reads their seconds in the states that spread and, by a chance a second from a hash of the pair and the moment, takes the state itself.
- **A tint.** The agents are drawn in bins by model, level and pose, each a draw with one material, so a colour for some agents cannot be a value of the instance. Instead the models are there once more for each tinted state, `swarm_draw.comp` puts an agent in a tinted state into that set, and `Swarm::submit` draws the set with a copy of the model's material moved towards the tint. No renderer and no material shader knows of it. When an agent is in several tinted states, the first of the list shows. Rag dolls, which have their own draws, are not tinted.

### State zones

A zone is the same shape asked for again every round, with the state's `linger` for seconds. Whoever stands in it stays in the state and whoever leaves is out of it soon after.

Zones come from a behaviour (`addStatusZone`) or from the scene with no code: nodes named `SwarmStatus <state>` with a collider, which `Swarm::update` looks for four times a second.

### Showing a state

What shows a state is not drawn by the swarm. While any state may be on, `update` asks the GPU ten times a second for the agents and their seconds (two readbacks, used when both are back), keeps where the agents in each state are (`inStatus`), and has the particle emitter of the child the state names put particles out there (`ParticleEmitter::emitAt`). The look of a state is an emitter the user makes like any other.

### Targets and attacks

The agents hurt what the game calls a target (`Swarm::addTarget`): capsules that go after the zones in a round's shapes.

- `swarm_report.comp`, which goes over every living agent to count it, adds one to the target's count when the agent reaches it, and adds to another count the share of its damage its states leave it (their `attack`, a sum in 256ths).
- `finishRound` turns that into damage: the sum times `agentDamage` and the seconds of the game since the round before. It keeps the damage for the game to take: a target's health is not the swarm's.

When an attack takes time (`attackSeconds` above 0):

- The step itself reads the targets, which the shapes' buffer still holds from the last round.
- An agent in reach has nowhere it wants to go, so it stops, turns to the nearest point of the target, and runs a clock in its slot of the states' buffer.
- When the clock passes the moment of the blow it adds one to a count beside it, which `swarm_report.comp` then deals to the target instead of the plain "it is there", and clears.
- `swarm_draw.comp` reads the same clock to put the agent in one of the attack's pose bins, which sit between the walk's and the death's and are baked from the attack clip as those are from theirs. A full attack bin sends the agent back to the walk bin it always fits in.
