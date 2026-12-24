# Plan: destruction

Approved on 2026-12-24. A building is made of blocks that hold each other up. Damage breaks
blocks, what loses its supports falls after a warning, what falls hits things and says so, and
what breaks turns into rubble simulated on the GPU. The picture to reach is a field of concrete
walls blown into tens of thousands of pieces that settle as rubble.

## Decisions

- Two ways to make a destructible, both in the plan: a finished model of one piece is cut into
  blocks by the engine, and a building already put together from the pieces of a modular kit
  (each wall, slab and column a mesh of its own) is used as it is, each piece a block. How
  believable the supports of a model are is for each game to check.
- The order: what a game needs to play first (stages 1 to 4), the picture after (5 to 7).
- The rubble of the GPU is for the eye only: it pushes nothing and crushes nothing. What hits,
  crushes and reports is the falling chunks, which are bodies of the physics world.
- What it is designed for: 200 buildings of about 200 blocks in view, 64 chunks moving at once,
  100,000 pieces of rubble.
- A sample project, `Showcase5`, with models from the user's asset library.
- Left out: holes cut inside a block, terrain that breaks, and a simulation that repeats bit
  for bit for a network.

## What a game needs of it

| Need | How |
| --- | --- |
| A building that stands costs next to nothing | One static body for a building, made of a box or a hull for each block, and its blocks drawn by instances. No node and no body for a block. The world's limit of 4096 bodies becomes a project setting |
| Damage at a point, with a radius and an amount | `damage(point, radius, amount, by)` on a destructible or on the scene |
| Floors fall when they lose their supports | A graph of what holds what, with anchors to the ground: what has no way left to an anchor, or carries more than it bears, falls |
| A warning before it falls | The group is condemned for a time, half a second unless set, and says so |
| Events, and who caused them | A block broke, a floor is about to fall, a floor fell, the building is gone; who did it comes from `damage` |
| What a falling chunk hits, and how hard | Contact reports of the physics world: with whom, where, and with what impulse |
| A limit of moving chunks, and which of them the player meets | A budget of bodies (what is over it crumbles straight into rubble) and a collision layer chosen by size |

## What the engine imposes

- The physics world is made for 4096 bodies, fixed in the code, and tells nobody of a contact:
  only triggers are reported.
- A collider is a box, a sphere, a capsule, a height field or a mesh, and a mesh does not move.
  A chunk needs a shape made of several boxes and convex hulls that does.
- Ragdolls and soft bodies are bodies with no `Collider` and no node behind them, made and
  read by an id (`PhysicsWorld::createRagdoll`). Chunks and a building's own body are made the
  same way, so nothing of them is in the scene file or in the editor's lists.
- Drawing by instances exists (`RenderSystem::drawMeshInstances`), from a buffer the CPU or a
  compute program fills, with a count the GPU may give. The copies are opaque and are not
  culled one by one.
- The compute layer has eight buffers a program and reads nothing back at once
  (`GpuCompute.h`). A simulation on the GPU knows the scenery as a map of heights
  (`bakeGroundHeights`) and a few capsules and boxes, as the liquids and the swarms do.

## Stages

1. **Physics.** Contact reports for the colliders that ask; the world's capacity as a project
   setting; bodies made of boxes and hulls with no collider behind them (compounds), static
   with parts that can be taken away one by one, or dynamic, which a ray finds part by part.
2. **Structure.** `Destructible`: blocks from the pieces of a modular model or cut from one
   model, their health, damage, the graph of supports and its anchors, floors, the events, and
   the cost of a building that stands. Tests without a GPU.
3. **Collapse.** The warning, groups that come off as dynamic chunks within a budget, their
   layers, and what they hit with what force.
4. **Scale and tools.** Whole streets measured in Bench, the scene file, the Inspector, MCP
   and the guide.
5. **Fracture.** Each kind of block cut into fragments with faces inside, worked out the first
   time they are asked for and kept by kind; and faces on the cuts of a model cut into blocks.
6. **Rubble on the GPU.** The simulation, the heaps, drawing by instances, shadows and the
   limit. A Bench case with a field of walls, on the three renderers. A chunk that breaks up
   when it lands, as an option.
7. **Dust, sound and finish; the browser.**
8. **The sample project and the documents.**

Each stage is handed over for a commit. Until stage 6 a block that breaks goes with a plain
effect.

## Risks

- Supports that look right. It starts as a way to an anchor and a load a block bears; a model
  cut by the engine may fall in ways a builder would not expect.
- Rubble that does not meet rubble: it heaps by raising the ground where it lands. Seen close
  it is not a real stack.
- Spikes when much comes off at once: many bodies made in one frame. It may have to be spread
  over frames.
- Nothing is measured yet. Stages 4 and 6 end with numbers.
- The asset library is mostly packages made for other engines: the models for `Showcase5`
  have to be taken out of them first.

## Progress

- Stage 1: done on 2026-12-24. Contact reports (`PhysicsWorld::contacts`), compounds
  (`PhysicsWorld::createCompound`) and `physics.maxBodies` in `project.json`.
- Stage 2: done on 2026-12-24. `Destructible` (`docs/destruction.md`): blocks from the pieces
  of a kit or cut from one mesh, supports and anchors, damage, and the events.
- Stage 3: done on 2026-12-24. The warning, groups that come off as chunks, what a chunk hits,
  the limit of 64 moving chunks, and light chunks on a layer of their own.
- Stage 4: done on 2026-12-24. Bench `T57`: 200 buildings of 168 pieces are 26 draws with
  the camera moving, 2414 before the pieces of every destructible were drawn as one list a
  kind. Create > Destructible, the Inspector, `set_destructible` and the guide topic.
  - Not checked: the menu entry, the Inspector section and the MCP commands were compiled
    and not run.
- Stage 5: done on 2026-12-24. `Fracture.h`, the faces on the cuts of a cut model, and
  `fragments`, `insideMaterial` and `insideUvScale`. Bench `T58`.
- Stage 6: done on 2026-12-24. `Rubble`: 65 536 pieces moved by two compute programs, and
  `shatterSpeed`. Bench `T59`: 96 walls give 18 432 pieces of 16 shapes, on the three
  renderers.
- Stage 7: done on 2026-12-24. The effect prefabs, and the browser player: a scene of walls
  ran in a browser on WebGPU.
  - Still open: a chunk is drawn where the physics step left it, not between steps.
- Stage 8: done on 2026-12-25. `Showcase5`, a project of its own outside this repository: a
  yard of 48 concrete walls and 4 brick walls, each one model cut into blocks, and a street
  of 8 blocks of flats of 2 to 8 storeys put together from 1034 pieces of a kit of the asset
  library. A shot, a rocket and a charge are calls to `Scene::damage`; dust is a prefab from
  the scene's pool; a panel shows what stands, what falls and the rubble.
  - Measured with the release player at 1920 x 1080 on Vulkan, with other programs running:
    1946 blocks standing are 96 draws and 1.55 million triangles, at the screen's 144 frames a
    second; with four buildings and five walls brought down, 4462 pieces of rubble and
    between 1200 and 1700 draws, 77 to 104 frames a second. In a run at 1280 x 720 that
    logged its long frames, none of more than 50 ms came with a blast.
  - Found on the way: the kit's models came out black, because they keep masks in their
    vertex colours and every style multiplies the albedo by them (the project's cooked
    meshes were made white; the importer's `vertexColors` came after it); and a sound in an effect prefab was heard
    only the first time its copy left the pool, which `Destructible` now starts each time.
  - Not checked: the project was made with the editor's own code for a new project and for
    importing a model, from outside the editor, and was not opened in the editor; no
    packaged build and no browser build of it was made; its sounds were played and not
    listened to.
