# Camera screens

This file covers `CameraScreen`: a node object that shows what a camera of the scene sees on the mesh of its node. It is for a monitor, a mirror at the end of a corridor, the sight of a scope, a map seen from above.

To set one up in the editor through MCP, see `guide(topic="lights-camera")`.

## What it does

- The screen goes on the node that draws the mesh. Its picture takes the place of the albedo of the mesh's materials, every one or the one at `materialSlot`, so the surface takes the scene's light like any other and does not glow by itself. The texture the materials had comes back when the screen goes.
- The camera is any camera of the scene, named by its node: the first camera on an active node of that name, whatever other node has the name. It need not be the one the game is seen through. Turn it off (`"enabled": false`) or give it a priority after the main camera's so that it never is: it draws for its screen either way.
- For each picture the game draws one frame more from that camera, before the frame the window shows: every pass of a frame, with no UI. That frame is not shown. It is drawn at the window's size, in the shape of the screen (`width` over `height`), and brought to the screen's size.
- The picture is of the same moment as the frame the window shows. A screen that is in its own camera's view shows in it the picture it had the frame before, smaller each time.
- A material shared with other meshes shows the picture on all of them. Give the screen a material of its own. Two screens on one material each put their picture on it, and the one drawn last shows; when both are gone the material has the texture it had before either. A material that has another screen's `texture()` because a behaviour put it there gets that picture back when the screen shown on it goes, or nothing if that picture is gone by then.
- It draws while the game runs, for the scene the game shows. In the editor the mesh shows its own material.

## What a picture costs

A picture is a frame of the scene: its shadows, its lighting, its post-processing. Two settings draw fewer:

- `whenVisible`, on unless set off: no picture is drawn while the mesh is out of the view the game is seen through.
- `every`: a new picture every that many frames. With 1, the default, every frame. The frames a screen is out of view count too, so one that comes back into view after its wait gets a picture at once.

A game frame draws four pictures at most. When more screens are due they take turns, so each still gets its picture, later.

The renderer puts the frame in the screen's texture on the GPU. Where it cannot (a Vulkan surface with no sRGB format, a copy the driver refuses), the frame is read back and the texture written from the CPU, which at 1920 x 1080 costs about 6 ms a picture. A frame that is read back and gives no picture leaves its screen as it was: that screen is tried again in `every` frames, and no sooner than thirty, and the other screens are drawn meanwhile.

A frame drawn for a screen takes no part in temporal anti-aliasing: it is not jittered, it has no history of its own, and the history of the frames the window shows is left as it was. It measures no motion, of meshes or of virtual geometry, so it has no motion blur, and the motion of the frames the window shows is measured from one of them to the next as if the screen's frames were not there.

A scene with more lights than the renderer takes in a frame chooses them for each camera by itself: what a screen's camera is near does not change the lights of the frame the window shows.

## JSON

A screen is an object of the node that has the mesh:

```json
{ "name": "Monitor", "objects": [
    { "type": "mesh", "id": "screen_quad", "materials": ["monitor_glass"] },
    { "type": "cameraScreen", "camera": "SecurityCamera", "width": 640, "height": 360 } ] }
```

| Key | Type | Default | Meaning |
| --- | --- | --- | --- |
| `type` | string | required | `"cameraScreen"` |
| `camera` | string | `""` | The name of the node that carries the camera, looked for in the whole scene. Empty: no picture. |
| `width`, `height` | integer | `512`, `288` | The picture's size in pixels, 16 to 4096 each way. The camera takes that shape while it draws for the screen. |
| `every` | integer | `1` | A new picture every that many frames, 1 to 600. |
| `whenVisible` | bool | `true` | No picture while the mesh is out of the game's view. |
| `materialSlot` | integer | `-1` | The material of the mesh that shows it, from 0. `-1`: every one. |

## C++

```cpp
#include "MostlyHarmless/CameraScreen.h"

mh::CameraScreen* screen = scene.addCameraScreen(monitorNode);
screen->setCamera("SecurityCamera");
screen->setSize(640, 360);
screen->setEvery(2);
```

```cpp
void setCamera(std::string name);
void setSize(int width, int height);
void setEvery(int frames);
void setWhenVisible(bool on);
void setMaterialSlot(int slot);
Texture* texture() const;
std::uint32_t pictureCount() const;
```

- Each setter has a getter of the same name without `set` (`width()` and `height()` for the size).
- `Scene::addCameraScreen(node)` gives the node a screen, or the one it has. `asCameraScreen()` finds it among a node's objects.
- `texture()` is the picture, null until the first one is drawn, for whatever else should show it. Something that shows it elsewhere than on the node's mesh turns `whenVisible` off, since the mesh is what that looks at.
- `pictureCount()` counts the pictures it has been given since its texture was made.
- A change of size makes a new texture at the next picture.

A game that does not use `BaseGame` draws the screens itself, once a frame before its own frame:

```cpp
mh::CameraScreenWait wait;   // kept from one frame to the next
mh::drawCameraScreens(scene, renderer, [&]() { scene.draw(renderer); }, wait);
```

`drawCameraScreens` asks the scene which screens are due (`Scene::cameraScreensDue`), and for each draws a frame between `Scene::beginScreenDraw` and `Scene::endScreenDraw`, during which `Scene::camera()` answers the screen's camera (`Scene::cameraNamed` is the camera a name gives). It draws nothing while a picture asked for with `Scene::requestCapture` is on its way, or while `RenderSystem::presentedCaptureArmed()` says the next frame's picture is wanted by somebody else: the renderer keeps one at a time.
