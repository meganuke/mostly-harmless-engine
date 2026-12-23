# Level of detail

The engine lowers the detail of what is far away in three places: meshes, swarms and animated characters. One project setting covers the three.

## The setting

The setting is the `lod` object inside `graphics` in `project.json`:

```json
"lod": { "bias": 1.0, "animation": "off", "animationDistance": 60, "animationStopDistance": 150 }
```

It is edited in Project Settings → Graphics, section Level of detail. No MCP tool writes it; `get_project_info` returns it in `game.lod`.

| Key | Values | Default | What it does |
|---|---|---|---|
| `bias` | 0.25 to 4 | 1 | Multiplies every detail distance. Above 1 the detail holds farther away; below 1 it is lost sooner. 1 leaves the distances as they are. |
| `animation` | `"on"`, `"off"` | `"off"` | Turns on the level of detail of characters with an `Animator`. |
| `animationDistance` | metres | 60 | Up to this distance from the camera a character is posed every frame. |
| `animationStopDistance` | metres | 150 | Beyond this distance no character is posed. |

## Meshes

Every mesh carries a set of coarse triangles that the engine generates by itself, and the engine switches to them when the mesh covers little of the screen. `bias` moves that size.

A mesh large enough to enter the depth pre-pass is always drawn whole.

A lit puppet is always drawn whole too, whatever its size on screen: the coarse triangles would close the lines of a face. A mesh that a behaviour builds in code can ask for the same with `mesh.setCoarseLod(false)` (`Mesh.h`).

## Swarms

The distances of a swarm (`lodDistance`, `shadowDistance`, `animationDistance`, `drawDistance`) are multiplied by `bias`. See `guide(topic="swarm")`.

## Characters with an `Animator`

This applies only with `animation` set to `"on"`.

- Up to `animationDistance` metres from the camera, a character is posed every frame.
- Between `animationDistance` and `animationStopDistance`, a character the camera sees is posed one frame in three, and one the camera does not see is not posed.
- Farther away, no character is posed.

The clip's time and its events keep running, so a behaviour that waits for `finished` or for a footstep event notices nothing. What stops is the pose: the bones, whatever hangs from them, and the skin.

An `Animator` with Always animate in the inspector (`"alwaysAnimate": true` in the scene, `setAlwaysAnimate` in code) is always posed. Use it for the player, for a character in a cutscene, and for one that carries something on a bone.

The editor always poses every character; this level of detail happens only in the game.

## Change it while the game runs

A behaviour can change the setting while the game runs, for example from an options menu:

```cpp
#include "MostlyHarmless/Lod.h"

mh::LodSettings lod = mh::lodSettings();
lod.bias = 0.5f; // less detail
mh::setLodSettings(lod);
```
