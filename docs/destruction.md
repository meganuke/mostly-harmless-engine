# Destruction

A `Destructible` is something that can be broken: a building, a wall, a bridge. It is made of blocks that hold each other up. Damage breaks blocks, what is left without support is warned of and then falls, what falls hits what is under it, and the destructible tells what happened and who did it.

This page covers the `Destructible` node object and what the physics world has for it. The contact reports and the compounds it stands on are in [Physics](physics.md).

## What it costs while it stands

- Its blocks are one body of the physics world, a compound with a box for each block, however many blocks it has.
- From pieces, its blocks are drawn as copies, and the same piece with the same materials goes in one draw for every destructible of the scene: two hundred buildings put together from the same three pieces are three draws, and three more into each shadow map that is drawn again.
- Where a copy is on the screen is worked out by the GPU. A camera that moves makes the CPU write nothing; a copy is written to the GPU again when it moves (a chunk that falls), goes, or its destructible's node moves, and then only the copies of that destructible.
- Cut from a mesh, the blocks that stand are one mesh, drawn once for each of its materials and once more for the faces of its cuts that show.
- No block is a node, a collider or a body.

On a renderer whose compute layer has no `instance_clip` program the CPU writes every copy whenever the camera moves, as a `MeshInstances` does, and on one that does not compute each copy is a draw of its own.

Bench `T57` measures a street of 200 buildings of 168 pieces each ([Testing](testing.md)).

## Where the blocks come from

| `source` | The blocks |
| --- | --- |
| `pieces` (the default) | The meshes of the nodes under the destructible's node, each a block. A building put together from the pieces of a modular kit is used as it is. |
| `cut` | One mesh (`mesh`) cut along a grid of cells (`cell`), each cell's share of the triangles a block. |

A destructible is built when the scene first runs. The editor does not run it: there the nodes under it are what they are, and a destructible that is cut from a mesh is drawn as that mesh, whole.

From pieces:

- Every active node under the destructible that has a mesh becomes a block, at any depth. The node is put to sleep (`setActive(false)`), with whatever is under it: the destructible draws the piece and holds it from then on.
- A block is the box round the piece's mesh, turned and sized as the piece's node is.
- A piece whose mesh or material is not in the scene's library (a mesh made in code, a material instance) is left as it is, and the log says how many.
- A node with no mesh (a light, a sound) stays as it is.

Cut from a mesh:

- The grid starts at the lowest corner of the mesh's bounds. A cell is `cell` across, up and deep; an axis has 64 cells at most, and a cell grows before the grid does.
- A triangle that crosses cells is cut at their sides, with its texture coordinates, normals and colours carried to the cuts.
- A face of the mesh that lies on a plane of the grid belongs to the cell behind it: the top of a floor at the height of a cut is the floor's, and the cell over it gets no sheet of it for a block.
- Where the mesh is a solid the cuts have faces: see The inside.
- A block is the box round what its cell got, so a cell that holds one face of a wall is a sheet.
- `materials` lists the library material of each part of the mesh, as a mesh instance does.

## Support

Two blocks touch when their boxes do, with a few centimetres of slack. One rests on the other when they share a fifth of the smaller one's footprint and overlap little in height; otherwise they touch by their sides.

- A block whose underside is within `anchorHeight` of the lowest underside stands on the ground: an anchor.
- A block that rests on another is held by it for nothing. A block held from the side, or from above, is one step farther from the ground.
- A block stands while some way leads from it to an anchor in no more than `maxSpan` steps. A slab on its columns stands; one that hangs from a far wall by a long row of slabs does not.
- With `maxSpan` at 0 the steps are not counted: only what is cut off from the ground comes down.
- As it is built, a destructible stands: a block that touches nothing that reaches the ground holds by itself (the log says how many), and a block that is farther than `maxSpan` from its supports may stay as far as it is.

How believable that is for a given model is for the game to see. `span(index)` and `neighbours(index, out)` show what the destructible worked out.

## Damage

```cpp
// Every destructible of the scene the blast reaches. Returns how many blocks broke.
scene.damage(point, 2.5f, 120.f, shooterNode);

// One destructible, or one block of it.
destructible->damage(point, 2.5f, 120.f, shooterNode);
destructible->damageBlock(index, 40.f, shooterNode);
destructible->breakBlock(index, shooterNode);
```

- Every standing block within `radius` of the point takes `amount`, less the farther its box is from the point, down to nothing at the radius. A block inside which the point is takes all of it.
- A block starts with `blockHealth` and breaks when it has none left.
- A block that breaks is taken out at once: out of the picture and out of the body, and its pieces go flying as rubble (see Rubble). What rested on it in the physics world is woken. What it held may come down: see Collapse.
- The last argument is who did it, a node, and is given back in the events.
- What has come off takes no damage, unless `chunkDamage` is on (`setChunkDamage(true)`). With it, `damage` also takes from the blocks of the chunks, falling or lying, each by where the physics has it now and with the health it had left, and counts those it breaks. Such a block goes as a standing one does: out of the picture and out of its chunk's body at once, so a ray cast right after goes through where it was, its pieces as rubble, with a `BlockBroken` event whose `point` is where it was. The rest of its chunk stays one chunk. What is left of a chunk that lay may have rested on the block that went: it is a falling chunk again, comes to rest and lies again. That fall is the doing of whoever did the damage: the `Impact` events of it name that node as `by`, not the one that felled the chunk the first time. The bodies asleep on the chunk are woken and fall with it. When as many chunks fall as may (`setMaxMovingChunks`), it stays as it lies. `damageBlock`, `breakBlock` and `blockAt` are for standing blocks either way.
- `blockAt(worldPoint, reach)` gives the standing block a point is in, or the nearest within `reach`. A ray that hits the destructible's body gives the block too: `PhysicsHit::part` is the block's index plus one.

## Collapse

Blocks that lose their supports, and touch each other, come down together.

1. **The warning.** They are condemned: a `CollapseWarning` says so, and for `warning` seconds (half a second unless set) they stand where they are, still solid, holding nothing. A block broken in that time does not come off with the others. With `warning` at 0 they come off at once.
2. **The fall.** They come off (`Collapse`) as chunks: the blocks whose middle is in the same cube of `chunkSize` are one chunk, a body of the physics world that weighs what its blocks weigh. The blocks go on being drawn, where their chunk is: between the last two ticks of the physics, as the node of a body is, so a chunk falls smoothly at any frame rate.
3. **What they hit.** Each thing a falling chunk hits is an `Impact`: the node behind it (`other`: a collider's, a character's), where, how fast they met and with what impulse. What a chunk hits of its own destructible is not told.
4. **Lying.** A chunk that has been at rest for half a second stops being a body of its own. The heavy ones lie as parts of one static body for the destructible; the light ones lie as nothing that anybody can stand or be stuck on. Both are still drawn.

- At most `Destructible::setMaxMovingChunks` chunks fall at once, of all the destructibles there are: 64 unless set. A chunk that would be one too many crumbles where it is: its blocks go, into rubble, and the `Collapse` counts fewer `chunks`.
- A chunk lighter than `smallChunkMass` kilograms is a light one: it falls on `smallChunkLayer` in place of `chunkLayer`. Give that layer no collision with the player's and small pieces neither push the player nor block the way. With `smallChunkMass` at 0, as it starts, no chunk is light.
- A chunk that falls 500 m under the destructible's base is let go, with its blocks.
- In a scene with physics off there is nothing to fall in: what comes off crumbles.
- `chunkCount()`, `chunkMoving(index)` and `chunkPlace(index, world)` tell how many chunks there are, falling or lying, and where one is: where the last tick left it, which is what the game goes by, not where it is drawn.
- `wakeChunks(low, high)` makes the chunks that lie and reach into a box of the world fall again, for when what they lay on there is gone. The scene calls it where the heap of its rubble, as ground, went lower or away. While the destructible's node is not active none falls: the box is kept, and asked again at the first update once the node is active.
- A chunk stays whole when it lands, unless `shatterSpeed` is set: then a chunk that hits something at that speed or more, in metres a second, breaks up there, its blocks into rubble. Without it, a building that loses its lowest storey drops as chunks of `chunkSize`, stands on them, and may fall over.

## Keeping what has broken

`brokenState()` gives what has broken as a line of text, and `setBrokenState(text)` breaks a building as that text says.

| Key of the text | What it holds |
| --- | --- |
| `blocks` | How many blocks the building has. |
| `gone` | The blocks that are gone, by their index. |
| `health` | A block's index and what it has left to take, one after the other, for each block that is not gone and has not what it was built with: `blockHealth`, or the health of its own that `setBlocks` gave it. A block that cannot be broken, one given a health without end, is never there. |
| `chunks` | For each chunk that came off: `blocks`, its blocks; `at`, the sixteen numbers of the matrix that takes them from where they stood to where the chunk is, in the world; and `falling`, when it was. One that only comes to rest again where a state put it is not falling. |

- The text is empty while nothing has broken. Blocks that stand condemned, their warning running, are written as standing.
- `setBrokenState` is for a building that stands whole, as its scene has just been loaded. Given before the destructible is built, or before it is on a node, it is kept and put at its next update; `brokenState()` gives that text back meanwhile. It answers false, and the log says why, for a text that is not such a state, for one of a building of another number of blocks, and when something has broken already. An empty text asks for nothing.
- Nothing is told of what is put: no event, no effect and no rubble. A chunk lies where it lay, as a part of the static body when it is a heavy one. One that was falling falls again from where it was, from rest. What stood condemned is condemned again, with its `CollapseWarning`, and comes off after the warning.
- The rubble is not in the text, nor the ground its heap made. In a scene whose heap is ground (`rubbleSolid`) a chunk that lay may have lain on the heap, so every chunk that lay falls again too, from rest, and comes to rest on what is there. That is not a fall that breaks it up or that is told: `shatterSpeed` does not count for it, and it raises no `Impact`.
- The chunks that fall again count for the limit of moving chunks. When more are to fall than may, those that were falling go first, then those that lay, the lowest first, each as soon as one more may fall. Those that only lay take half of the limit at most, so what falls, in this destructible and in any other, has the rest. None falls while the destructible's node is not active.
- A chunk that still waits for its turn to fall again is given back by `brokenState()` as one that falls.
- A chunk the physics lost, with a place that is no number, is written as blocks that are gone. A `health` written as `null`, by a text that could not hold the number, leaves the block with what it was built with.
- A game keeps the text with its saved game (`SaveData.h`) and gives it back when it loads the level.
- A scene written while it runs (`Scene::save`) has the text in the destructible's object, under `broken`, and the pieces the destructible switched off when it was built are written as they were: the scene read again is built from them and broken as it was. A scene that is never run, as in the editor, keeps a `broken` it read and writes it again.

## The inside

What a destructible is made of has an inside, which shows where it is cut or broken. It is drawn with `insideMaterial`, a library material (none: the first material of the block's own), whose texture repeats `insideUvScale` times a unit of length across the face.

A mesh is a solid where its triangles close: each has a neighbour across every edge, facing the same way round. A plane through a solid leaves closed lines on it, and what is inside them is what a cut shows:

- A line round the solid is filled, less the lines round the hollows in it. A building that is one closed mesh with a room modelled inside, its walls having two sides, shows the thickness of its walls and not a face across the room, with any number of rooms, in a row or on a grid.
- Where the model has a face of its own in the plane of the cut, looking the way the cut's face would (a step at that height), that face closes its part and the cut's face is the rest: what stands on the step. This holds when the edges of that face are edges of the walls under it; where one ends part of the way along a wall's edge, the cut's face is filled over it.
- It goes line by line, not mesh by mesh. A sheet of one side in the same mesh as a solid (a poster, a pane of glass), or a shell with a hole in it, leaves a line that does not close, and only that line gets no face.
- A solid that ends at the plane, with a face of its own there (the top of a floor at the height of the cut), is closed by that face: the cut shows nothing more, and nothing where another solid only stands on it.
- The ends of the lines are joined when they are next to nothing apart, so corners that are a digit off still close.

**The faces on the cuts.** A mesh cut into blocks (`source` at `cut`) has such a face wherever a plane of the grid goes through its solid. A block shows the face of a cut only while the block across it is not beside it: once that block has broken, or is in another chunk. So a wall that stands whole draws none of them, and a hole in it has solid sides. The cell of a thick solid that no part of the surface reaches is no block: when the blocks round it go, the faces of the others show a hollow there.

**The pieces of a block.** A block breaks into `fragments` pieces (8 unless set; under 2, none) that fit together as the block was: each keeps its part of the block's surface and has faces inside where it touched the others.

```cpp
// The pieces of a block, and where the block is: for whoever draws or throws them.
const mh::Fractured* pieces = destructible->fractured(scene, block);
mh::Matrix4 world;
destructible->blockWorld(block, world);
```

- `fractured` gives the pieces in the space of the block's mesh: the piece's own for a building made of pieces, the cut mesh's for a block cut from one. `blockWorld` takes that space to the world, where the block stands or stood, or where its chunk has it.
- They are worked out the first time they are asked for: once for each kind of piece (the same mesh breaks the same way everywhere), and once for each block of a cut mesh, from the block's own triangles and the faces on its cuts. What that costs goes by the block, not by the model: ten blocks of a model of 96 000 triangles take about 40 ms, most of it finding out once whether the model is a solid.
- `Fractured` (`Fracture.h`) holds one list of vertices and indices and, for each piece, a run of indices for each part of the mesh and a last one for its faces inside, the box round it, and what it holds when the mesh is a solid.
- The faces inside are the mesh's own section between the pieces, wherever its lines close there. Where a mesh that is no solid closes none, the pieces get the section of its box instead, unless the box is flat. They get the box's too where most of the mesh's surface is open and what it closes on a plane is under a quarter of the box's section: a shell with a bolt on it is closed as the shell, not as the bolt.
- With `FractureSettings::within`, a box that is all inside a solid breaks into pieces of the box, of the inside all over; one that is all outside the mesh gives nothing.
- The pieces are points of a grid over the block's box moved about a little: of a size, and a thin wall breaks across and not into leaves.

`Fracture.h` has the operations by themselves: `meshSection` (the faces of a mesh's section by a plane), `fracture` / `fractureMesh`, and `isSolid`. `fracture` can keep to what a mesh has in a box (`FractureSettings::within`); every plane is then still looked for through the whole mesh, so for a large one it is slower than cutting the part out first.

## Rubble

A block that goes leaves its pieces behind as rubble: thrown, dropped on the ground and left lying. A block goes when damage breaks it, when the chunk it would fall in is one too many, or when its chunk breaks up on landing (`shatterSpeed`).

Rubble is the scene's (`Scene::rubble()`, `Rubble.h`), not the destructible's, and it is for the eye:

- The GPU moves it and draws it, tens of thousands of pieces at once. Each piece falls, turns, bounces and comes to rest.
- It pushes nothing and stops nothing. It has no collider and no body, and no query finds it. What hits and crushes is the falling chunks. The heap the pieces come to rest in can be made ground for the physics world: see The heap as ground.
- What a piece knows of the world is the ground: a map of heights round the scene's destructibles, as the colliders are from above, taken through the destructibles themselves; and a heap over it, which rises where pieces come to rest, so later pieces lie on earlier ones. A piece does not lie on rubble that stands steeper than rubble heaps at, about 35 degrees: where the heap under it is that much higher than the heap beside it, it slides down and comes to rest where the heap is flatter. A cell whose ground stands higher (a wall, the hillside above) is nowhere to slide to, however little lies on it: pieces heap against a wall. So pieces that all fall on one spot end as a mound, not as a tower. When a piece's place is given to another, what it added to the heap comes off it.
- A cell whose ground stands more than a step over a piece (0.6 m, or the piece's own height when that is more) is a wall to it: the piece stays on its side and does not climb it. A piece that is more than a step under the map's ground, where the map has something under that ground, and was so a frame before, is under a roof: it lies on what the map has under that roof, which is the next thing down that is ground, and falls away when it is under that as well. Those are the two heights the map has for a place. A piece that lies under a roof goes on under a roof that has something under it, and meets as a wall a higher cell that has nothing under its ground: it does not come out on top of it. A piece that ends under the ground any other way, a fast one in a long frame or one that begins inside a heap, is put back on it.
- In a scene whose rubble has floors (`Scene::setRubbleFloors(true)`, off by default) there are, over the ground, the floors of what still stands: the tops of the standing blocks of the scene's destructibles, a slab, a roof, the top of a wall thick enough. A piece comes to rest on the highest floor that was under it, before it reaches the ground, so the rubble of an upper storey lies on the storey under it while that one stands. When the block a piece lies on breaks or comes off, the piece falls again, to the next floor down or to the ground. With it off, rubble falls through what stands, to the ground.
  - On a floor the pieces lie and do not heap: they raise nothing, and do not slide. The heap, and the ground it can be for the physics world, is of the ground alone.
  - A floor less than 0.6 m over the ground is none: the slab a building stands on does not keep the rubble from the ground under it, which takes the piece there, and its heap. Under a roof that does not break, where the map's ground is the roof, the ground a floor is measured from is what the map has under that roof.
  - A floor counts in the cells of the map it covers the middle of: nine points of the cell, its middle and eight round it, 0.4 of the cell away and never more than 0.2 m, so that in a place whose cells are metres wide a slab still holds what falls on it. A cell that is only partly under a floor has none: a piece beside the edge of a slab falls past it, and a wall thinner than a cell is no floor.
  - Floors side by side are one where they meet: a gap of up to 6 cm between two planks is no hole. Those whose tops are within 0.3 m of the lowest of them are one floor, at the highest of those tops; tops that go up by less than that each, as a pile of blocks, are several. A cell holds eight floors, the highest.
  - The floor of a block is its own top face, turned as the block and its node are, and under that face: in a block that leans a little, not under its middle. A block that leans more than ten degrees has none.
  - A piece that comes up from under a floor passes through it, and one that begins under a floor stays under it.
  - What has come off, a chunk that falls or lies, is no floor. Nor are the roofs of the scenery: those are the map's own two heights.
  - The scene gives the rubble its floors when it draws, when the blocks that stand of a destructible change or the destructible moves (`Destructible::standingTops`, `Rubble::setFloors`): the first change at once, and then ten times a second at most, so a building that comes down block after block is not laid out again at every one. They need the map, so a scene with physics.
- Where the place is so large that the map's cells are over half a metre, a hillside rises more than a step from one cell to the next. Ground that rises no steeper than 50 degrees, and goes on the same way a cell behind or a cell beyond, is a slope and not a wall: pieces cross it and lie on it.
- The map is baked when the destructibles are built, half a metre a cell or coarser, 256 cells a side at most. It covers the box round them out to a grid of 16 m, and only grows: a destructible that comes, goes or moves inside it leaves the map and the heap as they are, and one that reaches outside it has the map baked again and the heap started again. Scenery that changes afterwards is not seen. With the scene's physics off there is no map: the ground is level, as high as the lowest ground a destructible stands on.
- The pieces of a block of a building made of pieces are the block's own (The inside): those of a kind of piece are the same shapes all over the scene. A block cut from a mesh leaves pieces of a box about its size, all of the inside material (of the destructible's own first material when it has none): every block of a cut mesh has a shape of its own, and each shape of rubble is a draw and a fracture, so the box's sides are taken to the nearest of a ladder of sizes a quarter apart and the blocks of a mesh share a few boxes.
- They are thrown away from where the damage was at about `rubbleSpeed` metres a second; with no damage (a block that crumbles) they come apart with little speed where they are, and those of a chunk that breaks up keep half its speed.
- There is room for 65 536 pieces in a scene (`Rubble::setCapacity`, 1024 to 262 144), in runs of 64 places, a run for one shape: a shape takes as many runs as it has pieces for, and 1024 shapes can have pieces at once. The room is whole runs, 1024 at most and none under 8 places, so a capacity between two sizes is a few places less than was asked. A piece that has come to rest stays until its place is needed: with every run taken a shape's new piece takes the place of its own oldest, and a shape with no run takes the run that has been another's the longest, whose pieces go.
- Each shape that has pieces is a draw for each of its materials, in the picture and again in every shadow map while anything moves. A scene with many kinds of piece has many shapes: `Rubble::setCastShadows(false)` leaves the rubble out of the shadow maps, and a lower `fragments` makes fewer shapes. A piece that has moved for 12 seconds lies where it is if it is on the ground, and is let go if it is still in the air; one that has fallen far under the map is let go.
- Pieces at rest cost their draws and no more: a shadow map keeps them once every piece has had the time to come to rest.
- `rubble` set to false, `fragments` under 2, or a renderer that does not compute on the GPU: a block that goes leaves nothing.

```cpp
mh::Rubble& rubble = scene.rubble();
rubble.setCapacity(131072);
rubble.clear(); // lets go of every piece
```

The rubble is the scene's for as long as the `Scene` is. Loading another scene into it (`Scene::load`) lets go of the pieces, the shapes and the map of the ground, and keeps what was set: the capacity, the bounce, the friction, the rest speed, the longest flight and the shadows. Whether the heap is ground, and on which layer, is read from the scene's file. A reference to it stays good.

### The heap as ground

`Scene::setRubbleSolid(true)` makes the heap the pieces come to rest in ground for the physics world. It is off by default. The pieces stay what they are, for the eye; the heap they make holds up what walks, drives and falls on it, and stops a ray.

```cpp
scene.setRubbleSolid(true);
scene.setRubbleLayer(mh::kLayerEnvironment);   // kLayerDefault unless set

mh::PhysicsHit hit;
if (scene.physics().raycast(from, toward, 100.f, hit) && scene.rubble().isHeap(hit.compound))
{
    // The ray stopped at the rubble. hit.node is the scene's root.
}
```

- The heap lives on the GPU. While a piece may still come to rest or go, it is read back, five times a second at most and one reading at a time; once every piece lies it is not read again. A reading is a few frames old when it arrives.
- The heap stands in the world as height sheets (`PhysicsWorld::createHeightSheet`, see `docs/physics.md`): static, with no collider and no node. The map of the ground is in sheets of 31 cells a side, a sheet for each part of the map that has rubble, and only the sheets whose rubble changed are made again. `Rubble::heapSheets` says how many stand, `heapSheetsMade` how many times one was made.
- There is ground only where rubble lies 10 cm deep or more (`Rubble::kHeapSolidHeight`), and a foot one cell out, which goes down to just under the ground the heap lies on. Everywhere else nothing is added to the world: the ground is the ground.
- The ground is the heap as it is seen, not as it is counted. Where many pieces come to rest in one frame the count of a cell stands over what lies there, so a cell is taken no steeper over the cells round it than a metre up for a metre along, and no higher than all eight of them. One cell of rubble by itself is no ground.
- A wall, a kerb or the edge of a roof that stands more than 0.6 m over the heap is a wall to it: the heap runs level into it and stops there. A heap up on such a thing is ground two cells in from an edge that has rubble under it, so no sheet goes from the one height to the other. On a map of cells larger than half a metre a hillside rises more than that from a cell to the next and is no wall, as for the pieces: the heap on it is ground, up and down the hill.
- What the heap rises round is put on top of it: a character, a dynamic body of a collider and a falling chunk over whose own underside the heap's ground stands more than 5 cm, and which is no more than half a metre under the ground the heap lies on (the lowest ground of the four cells round it, so on a hillside what is downhill of a cell's middle counts), is moved straight up. What rests on a slope of the heap is not inside it, and is not moved. What has no room over it for the way up (a floor over a character's head, a box with another on it) stays where it is, and so does what a joint holds, a door on its hinge. What a body rests on or leans against, a little sunk into it, is not in its way. A body is looked at where its node is: one that a behaviour moved in that frame stays where the behaviour put it. The parts of a ragdoll and soft bodies are not moved.
- Where the heap goes lower or away, what rested on it comes down: the bodies there are woken, and the chunks of a destructible that lie there fall again, up to the limit of moving chunks. Those of a destructible whose node is not active fall when the node is active again.
- The heap leaves the world with the scene's bodies: while the scene's physics is off, and when the scene stops running in a world it shares with other scenes (`SceneManager::setWorldRunning`). When they are back it is ground again, from the heap as it was last read. The chunks of a destructible that lie on it stay as they lie meanwhile.
- A grid of navigation baked while the heap stands takes it as floor, at the heap's height.
- What is under the heap passes up through it: a sheet stops what comes down on it, as a one-way platform does. A character that the heap has closed over walks out or jumps out, and a ray cast from under the heap does not stop at it.
- The ray the map of the ground is baked with (`raycastGround`) passes through the heap, as through any compound: the heap is never taken for the ground it lies on.
- A ray that hits the heap gives the scene's root as `PhysicsHit::node` and the sheet as `compound`; `Rubble::isHeap(compound)` says it is the heap. A contact of a falling chunk with the heap has the sheet as `otherCompound`. A wheel that stands on the heap has a contact point and no `contactNode`, as on the body of a destructible.
- `Rubble::clear`, loading another scene and turning it off take the sheets out of the world at once, and wake what rested on them. So does a renderer that goes, and a map that is baked again.
- It needs the map of the ground, so a scene with physics, and a renderer that computes on the GPU. The heap is of the ground alone: what lies on a floor of a building that still stands does not heap, and is no ground. The rubble that reaches the ground under such a building heaps there: a room on that ground fills with it, and who stands in the room is put on the heap while there is room over their head.
- `Rubble::setHeapSolid`, `setHeapLayer` and `settleHeap` are what the scene calls: a `Rubble` used without a scene is given its world with `settleHeap(&world, owner)` between steps. `leaveWorld()` takes the sheets out until the next `settleHeap`, and `takeHeapLowered(boxes)` gives the boxes where the ground went lower or away since it was last asked, for what lies there with no body of its own.

In the scene file they are keys of the scene itself, beside `physicsEnabled`:

| Key | Type | Default | Meaning |
| --- | --- | --- | --- |
| `rubbleSolid` | bool | `false` | The heap of the scene's rubble is ground for the physics world. Written when it is true. |
| `rubbleLayer` | number | `1` | The collision layer of that ground, as a collider's `layer`: one bit. Written when `rubbleSolid` is true and it is not the default layer. |
| `rubbleFloors` | bool | `false` | The scene's rubble comes to rest on the blocks that still stand of its destructibles. Written when it is true. |

## Effects

What is seen and heard when something happens is a prefab of the project: a puff of dust (a particle emitter), a sound, or both in one prefab.

| Setting | Where the prefab is put |
| --- | --- |
| `breakEffect` | Where a block broke. |
| `collapseEffect` | In the middle of a group that came off. |
| `impactEffect` | Where a falling chunk hit something at 1.5 m/s or more. |

- The prefab is taken from the scene's pool of that prefab (`Scene::acquire`) and given back `effectSeconds` later: 3 unless set. Give the prefab's emitter and its sound less time than that.
- Each time it is taken out its emitters start again, and so does each sound in it that has Play On Load, from where the prefab was put.
- No more than six begin in a frame and no more than 24 are out at once, for each destructible. Of a frame's six, the group that came off and what landed come before the blocks that broke, and the effect of a group that comes off begins even with 24 out.
- A destructible that goes gives back what it has out. A pool with a limit (`set_scene_pool`, `Scene::setPoolLimit`) holds them to it over the whole scene, and a pool that is warmed has them ready before the first blast.
- They begin the frame after the event, with the events themselves.
- A prefab the project does not have gives nothing.

Game code that wants something else listens to the events.

## Events

What happened is in `events()` for one frame, the frame after it happened, whenever in that frame it is read. The same events are published on the node's own bus.

| Event | Bus name | When | Fields |
| --- | --- | --- | --- |
| `BlockBroken` | `blockBroken` | A block took all the damage it could. | `block`, `floor`, `mass`, `point` (its middle), `by` |
| `CollapseWarning` | `collapseWarning` | Blocks lost their supports and will come off. | `blocks` (how many), `mass`, `floor` (the lowest among them), `point` (their middle), `seconds`, `by` |
| `Collapse` | `collapse` | They came off. | `blocks`, `mass`, `floor`, `point`, `chunks` (how many fall as bodies), `by` |
| `Impact` | `impact` | A falling chunk hit something. | `other` (the node hit), `point`, `speed` (m/s), `impulse` (N s), `mass` (the chunk's), `blocks`, `block` (the one that touched), `by` |
| `FloorFell` | `floorFell` | Half the blocks a storey had no longer stand. Once for each storey. | `floor`, `blocks`, `by` |
| `Destroyed` | `destroyed` | What stands weighs no more than `destroyedShare` of the building. Once. | `blocks`, `mass`, `by` |

A chunk of 360 kg that falls 3 m lands at 7.7 m/s: an impulse of up to 2800 N s. A game that crushes what is under a fall compares `impulse` with what its enemies stand.

```cpp
node->local().subscribe("collapse", [](const mh::EventArgs& args) {
    const int blocks = args.getInt("blocks");
    mh::Node* by = args.getNode("by");
});
```

A storey is `floorHeight` tall, counted from 0 at the base. `by` is the node given with the damage that broke the block, or that took away the supports of what came down; an `Impact` has the `by` of the collapse its chunk came off in.

## Settings

The object in a scene file is `"type": "destructible"`.

| Key | Type | Default | Meaning |
| --- | --- | --- | --- |
| `source` | `"pieces"` or `"cut"` | `"pieces"` | Where the blocks come from. |
| `mesh` | string | absent | Cut: the mesh, as the scene names it. |
| `materials` | array of strings | absent | Cut: the library material of each part of the mesh. |
| `cell` | `[x, y, z]` | `[2, 3, 2]` | Cut: the size of a cell, 0.05 or more each way. |
| `blockHealth` | number | `100` | What a block takes before it breaks, 1 or more. |
| `density` | number | `600` | Kilograms a cubic metre of a block's box. A sheet weighs as a wall 0.2 thick. |
| `floorHeight` | number | `3` | How tall a storey is. |
| `anchorHeight` | number | `0.25` | How far over the lowest underside a block still stands on the ground. |
| `maxSpan` | int | `3` | The most steps from its supports a block stands at. 0: any number. |
| `destroyedShare` | number, 0 to 1 | `0.25` | The share of its weight under which the building counts as destroyed. |
| `fragments` | int, 0 to 64 | `8` | How many pieces a block breaks into. Under 2: none. |
| `insideMaterial` | string | absent | The library material of the inside: the faces on the cuts and inside the pieces. Absent: the first of the block's own. |
| `insideUvScale` | number | `1` | How many times a unit of length the inside material's texture repeats. Written when it is not 1. |
| `rubble` | bool | `true` | A block that goes leaves its pieces as rubble. Written when it is false. |
| `rubbleSpeed` | number | `3` | About how fast, in metres a second, the pieces of a block that breaks are thrown. Written when it is not 3. |
| `shatterSpeed` | number | `0` | How fast a falling chunk has to hit something to break up. 0: it stays whole. Written when it is not 0. |
| `chunkDamage` | bool | `false` | Damage also breaks the blocks of what has come off, falling or lying. Written when it is true. |
| `breakEffect`, `collapseEffect`, `impactEffect` | string | absent | The prefab put where a block breaks, where a group comes off, and where a chunk hits. |
| `effectSeconds` | number | `3` | How long an effect is out before it goes back to its pool. Written when it is not 3. |
| `layer` | number | Environment | The layer bit of its body. |
| `warning` | number | `0.5` | Seconds what has lost its supports still stands. 0: none. |
| `chunkSize` | number | `4` | How large a part of the building falls as one chunk. |
| `chunkLayer` | number | Environment | The layer bit of a falling chunk and of the chunks that lie. |
| `smallChunkMass` | number | `0` | Kilograms under which a chunk is a light one. 0: none is. |
| `smallChunkLayer` | number | Environment | The layer bit of a light chunk while it falls. |

The lengths are in the destructible's own space: under a node that is scaled they grow with it. `broken`, an object, is what had broken when the scene was written while it ran (Keeping what has broken).

`Scene::createDestructibleNode(parent, name)` makes a node with one, and `Scene::addDestructible(node)` puts one on a node that has its pieces under it. `setBlocks(blocks)` gives the blocks from code in place of a source, each a `DestructibleBlock` (a position, a rotation, half sizes, and optionally a mass, a health and `anchor`); `rebuild()` forgets them, and they are made again from the source the next time the scene runs.

## In the editor

- **Create > Destructible** puts one on the selected node, the node the pieces are under. With no node selected it makes a new node.
- The Inspector's **Destructible** section has every setting of the table above, the inside material and its texture scale among them. With the blocks from the meshes under the node it shows how many pieces there are; with one mesh, cut, it has the mesh, a material for each of its parts and the cell, and shows how many cells the grid has.
- The editor does not build a destructible: nothing breaks in it, and the viewport shows the nodes as they are.
- The MCP tools are `create_node(kind="destructible")` and `set_destructible` ([Editor MCP](editor-mcp.md)), and `docs/guide/destruction.md` is the guide's topic.
