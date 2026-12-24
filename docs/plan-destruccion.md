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
