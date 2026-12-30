# Destruction

A `Destructible` is something that breaks: a building, a wall, a bridge. It is made of blocks that hold each other up. Damage breaks blocks, what is left without support is warned of and then falls as chunks, and the destructible tells game code what happened and who did it. `docs/destruction.md` is the reference; this topic is how to make one with the tools.

## What it is made of

A destructible goes on a node. Its blocks come from one of two places (`source`):

| `source` | The blocks | Use it for |
| --- | --- | --- |
| `pieces` (the default) | Every mesh on an active node under the destructible's node, at any depth. Each mesh is one block. | A building put together from the pieces of a modular kit: walls, slabs, columns, each its own mesh node. It is used as it is. |
| `cut` | One library mesh, cut along a grid of cells. Each cell's share of the mesh is one block. | A finished model that is one mesh. |

The blocks are made when the game runs. The editor does not run a destructible: there the nodes under it are what they are, a destructible cut from a mesh is drawn as that mesh, whole, and nothing breaks. To see one break, run the game (`guide(topic="debugging")`).

While it stands a destructible costs little: one body of the physics world for all its blocks, and the same kind of piece of every destructible of the scene in one draw. No block is a node.

## A building made of pieces

1. Put the pieces under one node, or take a node that already has them under it: a prefab of a building made from a kit, instantiated.
2. `create_node(kind="destructible", parent="<that node>")` puts the Destructible on that node itself. No child is created. It answers `destructible_refused` when `parent` is left out. A node that has one keeps it.
3. `set_destructible` changes its settings and answers with all of them and with `pieces`, how many meshes under the node will be blocks.

```
create_node(kind="empty", name="Tower")
create_node(kind="mesh", parent="Tower", name="Column A", meshId="KitColumn")
...
create_node(kind="destructible", parent="Tower")
set_destructible(name="Tower", blockHealth=80, maxSpan=3, floorHeight=3.2)
```

What makes a building of pieces hold and fall well:

- **The pieces touch.** Two blocks hold each other when their boxes touch, with a few centimetres of slack. A block is the box round the piece's mesh, so a piece with a gap round it holds nothing. A piece that touches nothing which reaches the ground holds by itself and never falls.
- **Something stands on the ground.** The blocks whose underside is within `anchorHeight` of the lowest underside are the anchors. Everything else stands while it has a way to an anchor.
- **The pieces are library meshes with library materials.** A piece whose mesh was made in code, or whose material is an instance, is left as a plain node.
- **Materials are opaque.** A blended material is not drawn on a block.

## One model, cut

1. `create_node(kind="empty", name="Wall")`, then `create_node(kind="destructible", parent="Wall")`.
2. `set_destructible(name="Wall", source="cut", like="<a mesh node>")` takes the mesh and the materials of a mesh node of the scene. `mesh` and `materials` name them directly instead.
3. Delete or deactivate the mesh node the model was copied from: the destructible draws the model itself.
4. `cell` is the size of a block. The answer's `cells` is how many cells the grid has over the mesh's box, the most blocks there can be.

```
set_destructible(name="Wall", source="cut", like="WallModel", cell=[1, 1, 1], blockHealth=60)
delete_node(name="WallModel")
```

Where the model is a solid (its triangles close) the cuts have faces: a hole left by a block that broke has solid sides, drawn with `insideMaterial`. A room modelled inside the solid stays open, and the cut shows the thickness of the walls round it. A model that is a shell of sheets has no such faces, and is open where a block has gone; a sheet in the same mesh as a solid (a poster, a pane) takes nothing from the solid. Whether a model cut this way stands and falls believably depends on the model; look at it in the running game.

## Settings

All of them are arguments of `set_destructible`. Lengths are in the node's own space: under a scaled node they grow with it.

| Argument | Default | Meaning |
| --- | --- | --- |
| `source` | `"pieces"` | `"pieces"` or `"cut"`. |
| `mesh`, `materials`, `like` | none | Cut: the library mesh and one material for each part of it, or the mesh node to take both from. |
| `cell` | `[2, 3, 2]` | Cut: the size of a cell of the grid, 0.05 to 1000 each way. |
| `blockHealth` | `100` | The damage a block takes before it breaks, 1 or more. |
| `density` | `600` | Kilograms a cubic metre of a block's box: what a block and a falling chunk weigh. |
| `maxSpan` | `3` | The most steps sideways from what holds it that a block stands at. A block that rests on another is no step. 0: any number, so only what is cut off from the ground falls. |
| `anchorHeight` | `0.25` | How far over the lowest underside a block still stands on the ground. |
| `floorHeight` | `3` | How tall a storey is: which floor a block is in, for the `floorFell` event. |
| `destroyedShare` | `0.25` | It counts as destroyed when what stands weighs no more than this share of the whole. |
| `layer` | `"Environment"` | The collision layer of its body, by name. |
| `fragments` | `8` | How many pieces a block breaks into, 0 to 64. Under 2: none. |
| `insideMaterial` | none | The library material of the inside: the faces on the cuts of a model cut into blocks, and the faces inside the pieces of a block. None: the first material of the block's own. Opaque materials only. |
| `insideUvScale` | `1` | How many times a unit of length the inside material's texture repeats. |
| `rubble` | `true` | A block that goes leaves its pieces as rubble, thrown and left lying by the GPU. It is for the eye only: it stops nobody, unless the scene says its heap is ground (see Rubble as ground). |
| `rubbleSpeed` | `3` | About how fast, in metres a second, the pieces of a block that breaks are thrown from where the damage was. |
| `shatterSpeed` | `0` | How fast a falling chunk has to hit something to break up into rubble. 0: it stays whole. |
| `chunkDamage` | `false` | Damage also breaks the blocks of what has come off, falling or lying. Off: what has come off takes no damage. |
| `breakEffect`, `collapseEffect`, `impactEffect` | none | A prefab id each: what is put where a block breaks, where a group comes off, and where a falling chunk hits something. |
| `effectSeconds` | `3` | How long an effect is out before it goes back to its pool. |
| `warning` | `0.5` | Seconds what has lost its supports still stands before it comes off. 0: at once. |
| `chunkSize` | `4` | How large a part falls as one body. |
| `chunkLayer` | `"Environment"` | The layer of a falling chunk and of the chunks that lie. |
| `smallChunkMass` | `0` | A chunk lighter than this, in kilograms, falls on `smallChunkLayer` and is no body once it lies. 0: none is. |
| `smallChunkLayer` | `"Environment"` | The layer of a light chunk while it falls. |

How the settings shape a fall:

- **`maxSpan`** is how far a floor reaches from its supports. With 3, a slab three slabs away from the nearest column still stands, and the fourth falls. Lower it and more comes down when a column goes; 0 keeps everything that still touches the ground through something.
- **`chunkSize`** is the size of the bodies that fall. A building that loses its lowest storey drops as chunks of this size, lands and may fall over. Smaller chunks are more bodies.
- **`shatterSpeed`** makes a chunk break up when it lands, on the ground or on what still stands of its own building. With 0, as it starts, a chunk stays whole whatever it hits, and a building that drops a storey stands on its chunks like a tower. With 4 or 5, a chunk that falls a metre or more goes to rubble where it hits: the building comes down as a heap.
- **`chunkDamage`** lets the player clear what fell. With it off, as it starts, a slab that lies across a door stays there whatever hits it. With it on, damage breaks its blocks as it breaks standing ones, each a `blockBroken` event, and what is left of a slab that lay falls again if it rested on the block that went.
- **At most 64 chunks fall at once**, of all the destructibles there are. What would be one too many crumbles where it is, with no body. Game code changes the limit with `mh::Destructible::setMaxMovingChunks`.
- **Small chunks out of the player's way.** Make a layer for them with `set_physics_layers`, give it no collision with the player's layer, and set `smallChunkMass` and `smallChunkLayer`: light chunks then fall through the player and block nobody once they lie.

What comes off needs the scene's physics on and something under it to fall on, a collider for the ground. With physics off it crumbles where it is, with no body.

## Dust and sound

A destructible makes no dust and no sound by itself. Make a prefab with a particle emitter that puffs once (`guide(topic="particles")`), a sound that plays when it starts (`guide(topic="sound")`), or both, and name it in `breakEffect`, `collapseEffect` or `impactEffect`. The prefab is taken from the scene's pool where the thing happens and goes back `effectSeconds` later.

```
save_as_prefab(name="DustPuff")
set_scene_pool(prefabId="DustPuff", warm=16, limit=32)
set_destructible(name="Tower", breakEffect="DustPuff", impactEffect="DustPuff", effectSeconds=2)
```

Each time the prefab is taken out its emitter starts again and a sound with Play On Load plays again. An emitter with no picture of its own draws the engine's pale blue dot: give dust a white one (`guide(topic="particles")`).

`save_as_prefab` answers the id the prefab got: use that id in the other two calls. `set_scene_pool` makes the copies while the scene loads, so the first blast does not, and keeps no more than `limit` out over the whole scene.

## Game code

Game code does the damage and hears what happened. A behaviour keeps the `mh::Scene*` of its create context (`docs/game-behaviours.md`).

```cpp
#include "MostlyHarmless/Destructible.h"

// A blast: every destructible of the scene within 2.5 m takes up to 120, less the farther
// from the point. The last argument is who did it. Returns how many blocks broke.
m_scene->damage(point, 2.5f, 120.f, shooterNode);
```

```cpp
// On the destructible's node: what its events say.
node->local().subscribe("collapseWarning", [](const mh::EventArgs& args) {
    // Blocks will come off in args.getFloat("seconds"): get out from under args.getVector3("point").
});
node->local().subscribe("impact", [](const mh::EventArgs& args) {
    mh::Node* hit = args.getNode("other");      // what the chunk fell on
    const float impulse = args.getFloat("impulse"); // how hard, in newton seconds
    mh::Node* by = args.getNode("by");          // who brought it down
});
```

| Event | When |
| --- | --- |
| `blockBroken` | A block took all the damage it could. |
| `collapseWarning` | Blocks lost their supports and will come off in `seconds`. |
| `collapse` | They came off, as `chunks` bodies. |
| `impact` | A falling chunk hit something: `other`, `point`, `speed`, `impulse`. |
| `floorFell` | Half the blocks of a storey no longer stand. Once for each storey. |
| `destroyed` | What stands weighs no more than `destroyedShare` of the whole. Once. |

Each event has `by`, the node given with the damage that caused it. `docs/destruction.md` lists every field.

### Keeping what has broken

`brokenState()` gives what has broken as a line of text, and `setBrokenState(text)` breaks a building that stands whole as that text says. A game keeps the text with its saved game (`guide(topic="saves")`) and gives it back when the level is loaded again.

```cpp
// Saving: the text of each destructible that has broken, under its node's name.
nlohmann::json broken = nlohmann::json::object();
if (const std::string text = tower->brokenState(); !text.empty())
{
    broken["Tower"] = text;
}
mh::save::write("slot1", nlohmann::json{{"broken", broken}}.dump());

// Loading, once the level's scene is there, before its first frame or after it.
tower->setBrokenState(broken.value("Tower", std::string()));
```

- The text has the blocks that have gone, what the others have left to take, and the chunks that came off, each where it lies. It is empty while nothing has broken.
- Putting it back tells nothing: no event, no dust or sound, no rubble. A chunk that was falling falls again from where it was. In a scene whose heap of rubble is ground (`rubbleSolid`) the chunks that lay fall again too, a few at a time and without breaking up: the heap is not in the text.
- Given to a destructible that is not built yet, or not on a node yet, it is kept and put at the next update.
- It is for the same building as it is loaded: one with another number of blocks refuses it, and so does one of which something has broken already. `setBrokenState` answers false and the log says why.
- The rubble is not kept: the pieces that lay about are gone, and the ground their heap made with them.
- A scene saved while it runs (`Scene::save`) writes the text with the destructible, and a scene loaded from that file is broken as it was once it runs. The editor shows such a building whole, and keeps the text when it saves the scene.

## Rubble on floors

`set_scene_settings(rubbleFloors=true)` makes the rubble come to rest on what still stands of the scene's destructibles: the tops of their standing blocks, a slab, a roof. It is off by default and saved in the scene; in the editor it is under Rubble in Scene Settings. With it off, rubble falls through what stands, to the ground.

- The rubble of an upper storey lies on the storey under it while that one stands, and falls again, to the next floor down or to the ground, when the block it lies on breaks or comes off.
- On a floor the pieces lie and do not heap, and they are no ground for the physics. A floor less than 0.6 m over the ground does not count: the slab a building stands on leaves the rubble to the ground under it, where it heaps.
- A floor holds a piece where it covers a cell of the rubble's map (half a metre or more) from side to side. A piece beside the edge of a slab falls past it, and a wall thinner than a cell is no floor. A block that leans more than ten degrees is none either.

## Rubble as ground

`set_scene_settings(rubbleSolid=true)` makes the heap the rubble comes to rest in ground for the game's physics: a character walks up it, a car drives over it, a ray stops at it and a box rests on it. It is off by default and saved in the scene. `rubbleLayer` is the collision layer of that ground, by name (`"Default"` unless set). In the editor both are under Rubble in Scene Settings. The editor does not simulate, so the heap is ground in the game.

- There is ground only where rubble lies 10 cm deep or more, with a foot one cell of the heap's map (half a metre or more) out. Nothing is added to the world anywhere else.
- The ground follows the heap as the pieces come to rest, a few times a second, and what the heap rises round is put on top of it, unless something is over it or a joint holds it. What is under the heap passes up through it.
- Where the heap goes lower or away, what lay on it comes down, the chunks of a destructible that lie there as well. Those of a destructible whose node is not active come down when the node is active again.
- The heap is in the world with the scene's bodies: not while the scene's physics is off, and not while the scene is stopped in a world it shares. The chunks that lie on it stay as they lie meanwhile.
- A behaviour tells the heap from the rest with `scene.rubble().isHeap(hit.compound)` on a ray's `PhysicsHit`; the hit's node is the scene's root.
- `scene.rubble().clear()` and loading another scene take the ground away with the pieces.
- Check it in the running game: `play_game`, break something, then `get_game_state` or a picture. `get_scene_state` answers `rubble`: `solid` and `layer`.

## What it does not do

- Rubble is for the eye: nothing collides with a piece. It lies on the ground, where it heaps. With `set_scene_settings(rubbleFloors=true)` it also lies on the floors of a building that still stands (Rubble on floors); on a floor it does not heap. Its heap is ground for the physics only when the scene says so (Rubble as ground). It needs a renderer that computes on the GPU.
- Every shape of rubble that has pieces is a draw, and one more in each shadow map while anything moves. A building made of many kinds of piece leaves many shapes: lower `fragments`, or have game code call `scene.rubble().setCastShadows(false)`.
- The rubble of a block cut from one model is plain pieces of the inside material, not pieces of the model's own surface.
- Nothing of a destructible shows in the editor's viewport as blocks: the pieces are plain nodes there.
