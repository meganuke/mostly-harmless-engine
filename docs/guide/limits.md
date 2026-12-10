# What MCP cannot change

This file lists the things that exist in the engine or the editor and have no MCP tool, and the fields the editor accepts that the Python sidecar does not declare.

## No tool for these

### Editor

- Closing inspector panels.
- Changing project. File > New Project, Open Project and Open Recent close the editor and open the other project.
- Changing the editor's backend to Vulkan.

### Project settings

- The name of the packaged executable. It is edited in Project Settings → General.
- The anti-aliasing (see below).
- The render scale (see below).
- The splash screen. Project Settings → Splash Screen, key `splash`.

`get_project_info` reads the anti-aliasing, the render scale and the executable name, but no tool writes them.

### Scene and UI

- The state graph of an Animator. A behaviour builds it in `onStart`; see `guide(topic="behaviours")`. `set_animator` sets the clip and its playback, not the graph.
- The centre and the size of the UI clip rectangle.
- Occlusion computed apart from what the renderer already does.

### Building and code

- Building the game.
- Copying the behaviours DLL into the package.
- Running arbitrary code.
- Publishing messages on the bus.
- Editing the code of a behaviour. Reloading does have a tool: `reload_behaviours`, once the source exists.

## Anti-aliasing

Project Settings → Graphics, key `graphics.antiAliasing`. The values are `smaa`, `taa` and `off`. The default is `smaa`, which also applies when the key is missing.

- `off`: there is none. The image leaves the tonemap with its stair-stepped edges and is not blended with the previous frame. It is the cheapest.
- `taa`: the camera shifts by a fraction of a pixel each frame and the frames are blended. It smooths the edges and also calms the grain inside surfaces and in the distance.

With `taa`, an animated character has motion vectors from its previous pose, so its arms and legs leave no trail. Motion blur is still only for what moves as a whole (the node), not for an arm that moves while the node is still.

It works in OpenGL, Vulkan and WebGPU, and in the web build.

The viewport uses the setting when the control changes. The game reads it at start. A behaviour changes it while running with `session->renderer->setAntiAliasing(mh::AntiAliasing::Off)` (`Smaa`, `Taa`, `Off`).

## Render scale

Project Settings → Graphics, key `graphics.renderScale`, from 0.5 to 1. Without the key it is 1.

It only acts with `taa`. The scene is drawn at that fraction of the window's width and height, and the TAA brings it to full size, so the frame costs less: 0.75 draws a little more than half of the pixels, and 0.5 a quarter.

Edges stay sharp, textures become somewhat softer, and the UI does not change.

With `smaa` and with `off` it is ignored. It works in OpenGL and Vulkan.

## Fields the sidecar does not declare

The editor accepts these fields over TCP, and the Python sidecar does not declare them. Do not pass them to the tool. If a request needs one, the argument has to be added to the sidecar first.

| Tool | Fields |
| --- | --- |
| `set_sound` | `clips` |
| `set_terrain` | `worldTiling`, `heightDirtStart`, `heightRockStart`, `heightSnowStart`, `slopeStart`, `slopeFull`, `triplanarStrength` |
| `set_collider` | `mesh`, `mass`, `ccd`, `center`, `rotation` |
| `ui_set` | `flip` (`none`, `horizontal`, `vertical`, `both`), `thumb`, `thumbSize`, `thumbColor` |
| `ui_set_doc` | `clipOcclude` |
| `ui_new`, `ui_open` | `force`, to discard a dirty document |

`clipOcclude`, when the document already has it, makes a widget outside the rectangle keep the click and not run it. The empty space outside the rectangle still passes the click to the world.
