# The engine

What Mostly Harmless Engine is made of: its binaries, what a project folder holds, axes and units, nodes and objects, how the game starts, and the parts that are not rendering (UI, physics, audio, behaviours, prefab pools, messages). Rendering is in `guide(topic="rendering")`.

## Binaries

Mostly Harmless is a C++17 engine.

| File | What it is |
|---|---|
| `MostlyHarmless.dll` | The engine. |
| `Editor.exe` | The editor. It opens its window without a console. |
| `Game.exe` | The engine's player. Play in the editor starts it. |

The content lives in the open project, not inside the engine's executable. The Windows package in `Build/Windows/` uses the executable name saved in Project Settings → General; see `guide(topic="build")`.

## What a project folder holds

| Path | Contents |
|---|---|
| `scene.json` (or the file the editor has open) | The world, and its visual style with that style's options. Each scene has its own. |
| `project.json` | The asset library, `sessionScripts`, the game's graphics settings, the splash screen, the name of the packaged executable (`executable`), the `build` block (icon and version for Windows; title, icon and version for Web) and the startup scene. |
| `input.json` | Keyboard, mouse and gamepad actions. |
| `Content/` | Cooked meshes (`.mhmesh`), textures, `ui/`, terrain. |
| `Source/` | The original files, archived on import. |
| `audio/` | `.wav` and `.ogg` files. |
| `Behaviours/` | The project's C++ classes and the solution that compiles them. The DLL is written to `Behaviours/build/bin/<Config>/GameBehaviours.dll`. |

Editing the game does not write into the engine's folder.

### What a new project contains

A new project creates the `Behaviours/` solution and copies only `PauseMenu`: the prefab `pause` and that id in `sessionScripts`. Its scene is empty and its `input.json` has the `pause` action alone. `DevCommands` is not included.

`ui/pause.json` is the pause menu: background, the title Paused, Resume and Quit.

It also gets the engine's two pictures in its `Content/` folder. `Content/engine_splash.png` is set as its splash screen (half the window, 2 seconds, then a half-second fade to black) and `Content/engine_icon.png` as its Windows icon. Project Settings changes either one.

It also gets the files for an AI agent: `.mcp.json`, which starts the editor's MCP server on port 1313, `AGENTS.md`, `CLAUDE.md` and `.claude/settings.json`.

## Axes and units

- Y is up, the space is right-handed, and forward is −Z.
- A node's euler is in degrees, applied in the order Y, then X, then Z.
- Distances are in metres.

For pieces placed in a left-handed engine, see `guide(topic="left-handed")`.

## Nodes and objects

A node is a transform with children and a list of objects. An object can be a mesh, light, camera, particle system, sprite, tilemap, line, terrain, sound, collider or character controller, among others. A node can carry several objects.

## Renderer of the editor and of the game

The editor always draws with OpenGL. The game chooses its renderer in `project.json` (`graphics`) or, when that block is missing, in the `engine.json` beside the executable. The project's resolution affects the game, not the editor window.

## How the editor reads a scene

When the editor opens or reloads a scene, it keeps every entry of `assets` and reads the file only of those that a node or `levelScriptFields` names.

- `save_scene` writes back the entries that were not read.
- Assigning that mesh or material, or instancing a prefab that names it, reads the file at that moment.
- The game still reads the whole catalogue, because a behaviour can ask for a mesh by id.

## The startup scene

The startup scene comes from `project.json`:

1. If `startupScene` is in the `scenes` list and the file exists, the game loads it.
2. Otherwise it loads the first scene of the list that exists.
3. Without a `scenes` list, it reads `startup.txt`.
4. Without that file, it loads `scene.json`.

The menu actions `new_game` and `play` load the same scene. F11, with `DevCommands` running, reloads `scene.json`.

Project Settings → General writes the startup scene. No MCP tool writes the `scenes` list, `startupScene` or `executable`; do not edit `project.json` by hand. `get_project_info` returns them.

## The splash screen

Project Settings → Splash Screen writes `splash` in `project.json`. No MCP tool writes it; do not edit `project.json` by hand.

| Key | Values | Meaning |
|---|---|---|
| `image` | A path in the project: `png`, `jpg`, `jpeg`, `bmp`, `tga`, `tif` or `tiff`, of any size | The image to show. |
| `seconds` | Integer, 1 to 4 | How long the image stays at full opacity. |
| `size` | Number, 0 to 1 | 0, or no key, draws the image at its own pixel size. Any other value fits the image, keeping its shape, inside that fraction of the window's width and height: 1 makes it as large as the window allows, 0.5 half of that. |
| `intro`, `outro` | Objects with `type` and `seconds` | The fade in and the fade out. |
| `type` (of a fade) | `none` or `fadeToBlack` | Without the key it is `none`, and the image appears and disappears at once. |
| `seconds` (of a fade) | Number, 0 to 4 | The editor control starts at 0.5. A 0 does not lengthen that phase. |

`fadeToBlack` blends the image with the black background: the intro goes from 0 to 1 before the wait, and the outro goes from 1 to 0 after it.

How it is shown:

- When the game starts, before it loads the startup scene, the image is drawn centred, at the size `size` gives, with the top of the file at the top.
- If the window changes size, the image stays centred, and one with a `size` is fitted again.
- Without `image`, or if the file does not load, the game does not wait.
- Closing the window during the splash screen exits the game.

## Game UI

The game UI is not ImGui; ImGui is the editor's interface. The game UI is a JSON document (`Content/ui/*.json`) made of widgets. See `guide(topic="ui")`.

## Physics

Physics is Jolt. The editor does not simulate: it saves `physicsEnabled` for the game. A terrain generates its own heightfield. See `guide(topic="physics")`.

## Audio

Audio is OpenAL Soft, in a separate DLL. The buses are `sfx`, `music` and `master`. The listener follows the camera of the scene that the game is viewing. See `guide(topic="sound")`.

## Behaviours

The project's behaviours live in `Behaviours/` and are registered in the DLL. The engine does not contain the game's classes. See `guide(topic="behaviours")` for how to write one.

### Where a behaviour can run

| Place | What it is | Tools |
|---|---|---|
| On a node | A behaviour attached to a node. | `attach_behaviour`, `set_behaviour_field` |
| Level script | One behaviour of the scene, with no node. It is saved with the scene. | `get_level_script`, `set_level_script`, `set_level_script_field` |
| Session scripts | A list in `project.json`. The game creates each id once, with no node. | `set_session_scripts` |

Session scripts:

- `PauseMenu` and `DevCommands` start only if the list names them. A missing list starts none. A new project names only `PauseMenu`.
- The sample `PauseMenu` instances the prefab `pause` on the canvas of the view scene, and the modal is that scene's.
- If the widgets it stored are not all still in that document, it drops its list and instances the prefab again, without destroying anything by address. When it closes, it destroys a widget only if that document still has it.

### Callbacks and pause

`onUpdate`, `onLateUpdate` and `onFixedUpdate` reach a node's behaviour, the level script and the session scripts. A method that is not written stays empty.

While the game is paused, a node's behaviour stays still. The level script and a session script keep ticking only if `tickWhilePaused` returns true.

### Behaviours do not run in the editor

In the editor, behaviours are created, show their fields and are saved, but none of their callbacks run (`onEnable`, `onStart`, `onWorldReady`, `onUpdate`, `onDisable`, `onDestroy`). They run only in the game.

What an `onStart` does to the scene (instancing a prefab, turning a node off) is not seen in the editor viewport and does not reach the scene file.

## The prefab pool

The prefab pool belongs to the scene and is used from C++ with `warm`, `acquire`, `release` and `setPoolLimit`. Call them from the game thread. For prefabs themselves, see `guide(topic="prefabs")`.

### The calls

| Call | What it does |
|---|---|
| `warm(id, n)` | Creates free instances until free plus in-use instances reach `n`. Repeating it creates no more. |
| `setPoolLimit(id, n)` | Sets the cap of the bucket. 0 means no cap. |
| `acquire(id, parent, position, euler)` | Takes an instance. It restores the scale and rotation of the prefab file, writes the position and, if given, the world euler, and turns the node on. |
| `release(node)` | Returns an instance to the pool. |

- With a cap, `acquire` creates instances while the bucket is not full and, when none is free, returns null.
- An id that does not exist, a UI prefab or a full bucket return null.
- `acquire` with a null euler pointer leaves the rotation of the file. With an euler, that world orientation is written before `onEnable`. Afterwards the caller can change the scale or rotation.
- The same id shares one bucket between every caller, for example emitters and missiles.
- Pooled instances and the `Pool` root node are not saved. When a prefab in editing is saved, that root does not count as a child either.

### When to warm

`warm` belongs in the load, before `markWorldReady`: a spawner warms in its `onStart`. `onWorldReady` is already the notice that the world can be seen, so warming there puts the creation into that frame.

A level script can also warm the peak number in advance with `warm` and leave the limit at 0.

### Callbacks of a pooled node

- `onEnable` runs on every appearance and `onStart` only once, in that order. So an enemy restores its health in `onEnable`.
- `onDisable` runs on release. It does not return the node to the pool, and it must not call `release`.
- `release` from `onUpdate` is allowed: the tick skips inactive nodes.
- On release, the Jolt body leaves the world and stays created. On return, it enters at the new pose with zero velocity.

### Example

```cpp
class Grunt : public mh::Behaviour {
public:
    void onStart() override { /* cache the muzzle, once */ }
    void onEnable() override
    {
        m_health = 3;
        for (const auto& object : node()->objects())
        {
            if (!object)
            {
                continue;
            }
            if (mh::Animator* anim = object->asAnimator())
            {
                anim->play();
                break;
            }
        }
    }
    void onDisable() override { /* cut the attack short */ }
    void onUpdate(float dt) override
    {
        (void)dt;
        if (m_health <= 0)
        {
            node()->scene()->release(node());
        }
    }

private:
    int m_health = 3;
};

class Spawner : public mh::Behaviour {
public:
    void onStart() override
    {
        // During the load, before markWorldReady. onWorldReady is already the frame the player sees.
        mh::Scene& scene = *node()->scene();
        scene.warm("Grunt", 8);
        scene.setPoolLimit("Grunt", 8);
    }
    void spawn(const mh::vector3& position, const mh::vector3& euler)
    {
        node()->scene()->acquire("Grunt", nullptr, position, &euler);
    }
};
```

The spawner checks for null: with the eight grunts in play, `acquire` returns null and no grunt appears that frame.

An emitter calls `acquire` and `release` directly:

```cpp
scene.warm("Fireball", 32);
mh::Node* ball = scene.acquire("Fireball", &scene.root(), position);
scene.release(ball);
```

### Pools declared in the scene

A scene can declare its buckets in `pools`, beside `levelScript`. Each entry has `prefab`, `warm` and `limit`.

```json
"pools": [
  { "prefab": "Grunt", "warm": 8, "limit": 8 },
  { "prefab": "Fireball", "warm": 32, "limit": 0 }
]
```

Here `Grunt` stays at 8: the ninth `acquire` returns null while the eight are in play. `Fireball` starts with 32, and the limit 0 lets out as many as are needed.

On load, with the prefab catalogue already read and before `startLoadedWorld`, the scene applies the limit and `warm`. The instances stay inactive.

`set_scene_pool(prefabId, warm, limit)` creates or replaces one entry.

- Both numbers are integers, and a negative one becomes 0.
- If one is missing or is not an integer, the answer is `bad_pool` and nothing is written.
- An empty `prefabId` removes the buckets.
- `save_scene` saves the key, and `get_scene_state` returns `pools`.
- The command is refused during prefab editing.

In the editor, the Pools section of Scene Settings has the prefab list in alphabetical order, Warm and Limit. Limit 0 is shown as No cap, and (none) removes that row. Changing it there does not warm the open scene: the next load does.

## Messages

There is one message bus per node and one per scene. They are used from C++; no MCP tool publishes a message. See `docs/messaging.md`.
