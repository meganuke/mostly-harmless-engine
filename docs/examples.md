# Game code examples

Short examples of game code: how to load UI and scenes from a behaviour, and where input and audio come from. For the full API of each subject see `docs/scene-management.md`, `docs/ui.md`, `docs/game-behaviours.md` and `docs/audio.md`.

Paths are relative to the content folder. In the editor that is the project folder. In a packaged game it is the package folder, for example `Build/Windows/`.

## UI that travels with a scene

In the JSON of a `world3d` scene:

```json
"uiFile": "ui/scene_hud.json"
```

When the scene loads, the engine instantiates that document in the canvas of the scene. If the pause menu is open, it stays on top: it has a canvas of its own.

## UI as a separate layer

A scene file with `"kind": "ui"` creates no physics and no geometry. It only replaces the UI layer (`UiHost`). The 3D worlds that are already loaded are not touched.

```json
{
  "name": "pause_layer",
  "kind": "ui",
  "document": "ui/pause.json"
}
```

```cpp
m_session.scenes->loadScene("ui_layer.json", mh::LoadMode::Single);
```

`LoadMode::Additive` on a `kind: ui` file does the same: it replaces that layer.

## A UI prefab in the running scene

`project.json` has to list the prefab:

```json
{
  "file": "ui/pause.json",
  "id": "pause",
  "name": "Pause",
  "type": "prefab"
}
```

From a behaviour that has a node:

```cpp
mh::Scene* world = node()->scene();
if (world)
{
    world->instantiate("pause", nullptr, {0.f, 0.f}, true);
}
```

- `nullptr` as the parent hangs the prefab from the root of the canvas.
- The last `bool` says whether it starts visible.
- A prefab of nodes, not of UI, uses the other overload of `instantiate`, which takes a `Node*` and a `vector3`.

### Button actions

The buttons of a document fire actions through their `onClick` field. A behaviour binds a function to each action name.

The sample pause menu (`Content/Behaviours/PauseMenu.cpp`) binds `resume` and `quit`.

## A scene on top of another

`LoadMode::Additive` keeps the primary scene loaded and adds another one.

- The two scenes share the physics of the startup scene.
- The picture is drawn with the camera of `viewScene`, which at first is the primary scene.
- The player is not moved to the new scene.

```cpp
if (mh::SceneManager* scenes = m_session.scenes)
{
    scenes->loadScene("sector.json", mh::LoadMode::Additive);
    scenes->unloadScene("sector.json");
}
```

`unloadScene` looks for the resolved path. Pass the same text you passed to `loadScene`.

## Replace the scene

`LoadMode::Single` loads the file into the primary scene and, when the load succeeds, drops the scenes that were added. When it fails, the previous world stays. The pause UI is not destroyed.

```cpp
if (m_session.scenes->loadScene("scene.json", mh::LoadMode::Single) && m_session.afterSceneLoad)
{
    m_session.afterSceneLoad();
}
```

- Call `afterSceneLoad` only when `loadScene` returns true.
- `afterSceneLoad` does not create the player and does not remove the session behaviours.

The sample session script `DevCommands` (`Content/Behaviours/DevCommands.cpp`) runs exactly this code with `scene.json` when the `debugSceneReload` input action is pressed (F11).

## Input

The actions live in `input.json`, next to `scene.json`. Edit them in Settings > Project Settings > Input. The packaged game reads the copy in its package folder.

```json
{
  "name": "jump",
  "type": "button",
  "context": "gameplay",
  "bindings": [{ "key": "Space" }]
}
```

- An action with `"context": "menu"` keeps working while a text field is open.
- An action with `"context": "gameplay"` is off while the UI has the pointer or the keyboard.

In a behaviour, read an action with `actions->down("jump")` or `actions->axis("moveX")`.

## Audio

Nothing plays by itself.

- A `Sound` node with a clip and Play On Load sounds when the scene loads.
- From code, call `mh::audio::playOneShot("audio/clip.wav")` or `mh::audio::playMusic`.
- The listener follows the camera.
