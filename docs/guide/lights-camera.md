# Lights and camera

This topic covers the MCP tools `set_light`, `set_camera` and `set_camera_screen`: the fields of a light, the camera's projection, pixel-art view, depth of field and vignette, and a mesh that shows what a camera sees. It also lists the comic and toon options of `set_scene_settings`.

## Lights

`set_light` changes a node that already has a light.

| Field | Values | Notes |
| --- | --- | --- |
| `lightType` | `point`, `directional`, `spot` | Another name answers `bad_light_type`. |
| `color` | `[r, g, b]` | |
| `intensity` | number | |
| `range` | number | |
| `innerCone`, `outerCone` | number | Spot lights. |
| `castShadows` | bool | |
| `shadowType` | `hard`, `soft` | Another name answers `bad_shadow_type`. |
| `shadowStrength` | 0 to 1 | |
| `shadowQuality` | `low`, `medium`, `high` | The quality of this light's own shadow filter. Another name answers `bad_shadow_quality`. |
| `angularDiameter` | degrees, 0 to 20, default 2 | How wide a directional light looks in the sky. Only the sun's shadow at Soft and High reads it. A value that is not a number answers `bad_angular_diameter`. |
| `shafts` | 0 to 16, default 0 | How much of a point or spot light the air scatters: a glow round it, in beams where the light casts a shadow. It needs the scene's light shafts on (`rendering`). The scene's fog takes a light's glow by its own `lightGlow`, whatever this is. A value that is not a number answers `bad_shafts`. |

A field that is left out does not change.

## Camera

`set_camera` changes a node that already has a camera. Its fields are `fov`, `near`, `far`, `drawToFarPlane`, `priority`, `enabled`, `cullingMask`, `background`, `makeMain`, `projection`, `orthoSize`, `pixelsPerUnit`, `integerZoom`, `depthOfField` and `vignette`.

A field that is left out does not change. An error answer leaves the camera as it was.

The editor view stays in perspective whatever the camera says. The game uses this camera.

### A picture from a camera

A behaviour takes a picture of the scene from any of its cameras, the active one or another, with `Scene::requestCapture`. The game draws one frame more from that camera, with every pass of a frame and no UI, which is not shown on the window, and keeps its picture.

```cpp
// Ask once. camera is the mh::Camera on a node of this scene.
m_scene.requestCapture(camera);

// Then, each update, until it comes:
mh::Image picture;
if (m_scene.takeCapture(picture))
{
    mh::saveImage("portrait.png", picture);   // ImageImporter.h
}
else if (m_scene.captureState() == mh::Scene::CaptureState::None)
{
    // The renderer could not make it.
}
```

- The picture is ready at the next update on the desktop and a few frames later in a browser.
- It is as large as the window, and the camera takes the window's shape for it. Cut or shrink the `Image` (RGBA, top row first) for a smaller one.
- It has no transparent background: it holds the camera's `background` colour or the sky where nothing is drawn.
- `RenderSystem::createTexture(picture)` makes a texture of it.
- One picture at a time: `requestCapture` returns false while another is on its way, and for a camera that is not in the scene.
- The scene has to be the one the game shows.
- The editor does not take pictures: there the request fails.

### A camera on a screen

A mesh shows what another camera of the scene sees, every frame: a monitor, a mirror, the sight of a scope, a map from above. `docs/camera-screen.md` is the full reference.

1. Make the second camera: `create_node(kind="camera", name="SecurityCamera")`, placed and turned with `set_transform`. `set_camera(name, enabled=false)` keeps it from ever being the camera the game is seen through; it draws for its screen all the same.
2. Take the node that has the screen's mesh and give it a material of its own (`create_material`, `assign_mesh_material`). The picture goes into the albedo of the node's materials, and a shared material shows it everywhere that material is used.
3. `create_node(kind="cameraScreen", parent=<that node>)` puts the screen on that node itself.
4. `set_camera_screen(name, camera="SecurityCamera", width?, height?, every?, whenVisible?, materialSlot?)`.

- `width` and `height` are the picture's size in pixels, 16 to 4096 each (512 by 288 unless set). The camera takes that shape while it draws for the screen, so give the mesh the same shape.
- Each picture is a whole frame of the scene drawn once more. `every` (1 to 600) draws a new one only every that many frames, and `whenVisible`, on by default, draws none while the mesh is out of the game's view. A frame draws four pictures at most; more screens take turns.
- `materialSlot` picks one material of the mesh; `-1`, the default, is every one.
- The reply says whether the camera is there (`cameraFound`: a camera on an active node of that name) and whether the node has a mesh (`hasMesh`).
- It draws in the game (`play_game`). In the editor the mesh shows its own material.
- The editor's primitive cube shows textures upside down (its v coordinate goes up), and the picture too. Use an imported quad, or turn the node.
- From a behaviour: `asCameraScreen()` on the node's objects, then `setCamera`, `setSize`, `setEvery`; `texture()` is the picture.

### Projection

| Field | Values | Notes |
| --- | --- | --- |
| `projection` | `perspective`, `orthographic`, `ortho` | An empty string does not change the projection. Another string answers `bad_projection`. |
| `orthoSize` | minimum 0.01, default 5 | Half of the vertical view in world units. The width follows the aspect ratio. |

Perspective is the default and is not written to the scene file.

### How far a camera draws

A camera does not draw all the way to its far plane unless it is asked to. Depth gets coarser with the distance, and what is drawn so far that its depth is next to nothing is taken for a pixel nothing is drawn in: it gets the background, and nothing lights it, fogs it or mirrors it.

| `near` | `far` | The picture ends at |
| --- | --- | --- |
| 0.1 | 100 (the planes a camera starts with) | 91 m |
| 0.1 | 1000 | 500 m |
| 0.1 | 10000 | 909 m |
| 1 | 10000 | 5000 m |

With a `near` of 0.1 it never passes 1000 m, whatever the far plane.

`drawToFarPlane` (false by default) makes the camera draw everything between its planes: `set_camera` with `drawToFarPlane=true`, the "Draw to the far plane" box of the camera in the Inspector, or `Camera::setDrawToFarPlane(true)`.

- Turn it on for a scene with scenery far away: hills on the horizon, a city seen from a tower, a far shore a lake should mirror.
- What is behind the far plane is still left out, as always, whether it is opaque or transparent (a transparent mesh, particles, a liquid's surface). Of a thing that crosses the far plane, the part behind it shows a little farther: 0.1 % with planes of 0.1 and 100, 1 % with planes of 0.1 and 1000.
- It costs what lighting those pixels costs. They were the background before.
- The editor's view draws as far as the scene's camera does.
- The scene JSON has `drawToFarPlane` only when it is on.

### Pixel-art view

| Field | Values | Notes |
| --- | --- | --- |
| `pixelsPerUnit` | number, default 0 | How many pixels of the art make one world unit. 0 turns it off and the view uses `orthoSize`. A negative value becomes 0. A value between 0 and 1 becomes 1. A value that is not a number answers `bad_pixels_per_unit`. |
| `integerZoom` | integer, 1 to 16, default 1 | How many screen pixels fit in one pixel of the art. A value that is not an integer answers `bad_integer_zoom`. |

With both active and an orthographic camera, half of the view height is the framebuffer height divided by `2 * pixelsPerUnit * integerZoom`.

The scene JSON omits `pixelsPerUnit` when it is 0 and `integerZoom` when it is 1. The result of `set_camera` carries `pixelsPerUnit` and `integerZoom`.

### Depth of field

`depthOfField` is an object. Passing it adds the pass to the camera and turns it on. It works only with a perspective camera.

| Key | Values | Notes |
| --- | --- | --- |
| `enabled` | bool, default true | |
| `focusDistance` | metres, default 8 | Distance along the view to what is sharp. |
| `focusRange` | metres, default 2 | Distance on each side of the focus that stays sharp. |
| `blurRange` | metres, default 8 | Distance past the sharp band over which the blur reaches its maximum. |
| `maxBlur` | 0 to 12, default 6 | Maximum blur radius in pixels of a picture 1080 lines high. The wider it is, the more the pass costs. |
| `nearBlurRange` | metres, default 0 | The same as `blurRange` for what is nearer than the sharp band. 0 uses `blurRange`. A short value gives the wide blur of something close to the lens. |
| `focusNode` | node name or path | A node the focus follows: the focus distance becomes how far that node is along the view. `focusDistance` is used while the node is not found. `""` removes it. |

A wrong type answers `bad_depth_of_field` and changes nothing.

For a dialogue shot, set `focusDistance` to the distance of the character, `focusRange` to 1 and `maxBlur` to 8.

A behaviour moves the focus with `camera->depthOfField().focusDistance`.

### Vignette

`vignette` is an object that darkens the corners of the picture.

| Key | Values | Notes |
| --- | --- | --- |
| `enabled` | bool, default true | |
| `strength` | 0 to 1, default 0.3 | The share of the light that is lost in a corner. |

A wrong type answers `bad_vignette` and changes nothing.

### Requirements of depth of field and vignette

Both need `postProcessEnabled` on the camera and the OpenGL or Vulkan renderer. The result of `set_camera` carries both objects.

## Options of the drawn styles

These options belong to `set_scene_settings`. For the visual styles themselves, see `guide(topic="visual-style")`.

`comic` accepts:

| Key | Values | Notes |
| --- | --- | --- |
| `highlightSize` | number, default 1 | Size of the hard highlight. |
| `inkFadeStart`, `inkFadeEnd` | metres | Distance at which the ink line starts to fade and distance at which it is gone. 0 never fades. Use them so that a distant crowd is not a black blot. |
| `halftone` | 0 to 1 | A dot screen in the shade, like a print. The dots are large next to the light and disappear in deep shade. |
| `halftoneSize` | pixels, default 6 | Side of the cell of one dot. |

`toon` accepts:

| Key | Notes |
| --- | --- |
| `highlightSize` | Size of the hard highlight. |
| `rimWidth` | How far the rim reaches in from the silhouette. |

The vertex colours of a model tint the albedo in every style.
