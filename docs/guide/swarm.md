# Swarms (GPU hordes)

This topic covers the swarm: a crowd of agents simulated on the GPU, its spawners, its statuses, its rag dolls, and the API a behaviour uses to fight it.

## What a swarm is

A swarm is a crowd simulated on the GPU: tens of thousands of agents that walk towards a goal and do not overlap. Where a wall blocks the way, they pile up against it and go over it.

Create one with `create_node(kind="swarm")` and configure it with `set_swarm`.

The swarm runs in the game and in Play, on a renderer that computes on the GPU (Vulkan, WebGPU, OpenGL 4.3). In the editor only its box, its goal and its initial batches are visible.

## Set up a swarm

### The box

Everything is in world coordinates. The box is `extents` (half its size) around the node. Only the position of the node counts, not its rotation or its scale. Agents do not leave the box.

### Floor and walls

The floor and the walls are the static colliders inside the box.

- Put a collider on the floor and on every wall, building or vehicle that must be in the way.
- Without a floor collider the agents walk on the bottom of the box.
- Without a collider on a wall they go through it.
- Anything taller than `stepHeight` is a wall.
- There is nothing under a bridge: the map is a height map.
- If the colliders change while the game runs, a behaviour calls `Swarm::rebake()`. It makes the whole map again in that frame, which stops the game for a moment on a large box.
- For a barrier or a door, the behaviour calls `Swarm::rebake(boxMin, boxMax)` with the part of the world that changed. Only the ground under that box is looked at again, in the next update. The way is then worked out a little each frame, and the agents follow the old way until the new one is ready. `Swarm::rebaking()` is true until then.

### Goal and climbing

The goal is `goal`.

A wall is not closed, it is expensive. `climbCost` is how many metres of walking each metre of wall is worth. With a high value the agents look for a gap; with a low value they go straight at the wall.

Where the path goes up a wall, the agents climb over each other at `climbSpeed`, in a pile with slope `pileSlope`. A lower slope gives a longer ramp.

### Jams

By default every agent follows the cheapest way, so a crowd larger than a gap lets through waits at it. `patience` gives the agents other ways. It is the time in seconds an agent stands held up before it changes; each agent's own time is between half of it and one and a half times it. 0 turns this off.

An agent goes up one level each time its patience runs out:

| Level | The way it follows |
| --- | --- |
| 0 | The cheapest way. Every agent starts here. |
| 1 | The cheapest way when ground packed with held up agents costs `crowdCost` times more. It leads out of the queue to the next gap that is not jammed. |
| 2 | The same way with climbing at `overClimbCost` instead of `climbCost`. Where the gaps are jammed it goes over the wall, and over the agents that wait in front of it: on this level an agent climbs one agent high anywhere, and at the foot of the wall pulls itself up it, alone too. |

- An agent is held up while it gets nearer the goal, measured along the cheapest way and looked at once a second, at under half its speed. One that is shoved about where it stands, or carried back, is held up however fast it moves. The agents at the mouth of a gap get on faster, so they stay on level 0 and go through it.
- No agent walks back: where the way of its level turns round against the cheapest way, it keeps to the cheapest.
- An agent goes back to level 0 once it walks and its way is the cheapest one again, which is past the jam. One held up on level 2 goes back when the cheapest way from where it stands is no longer jammed.
- This works at every jam of the map, also at one that appears when a behaviour builds a barrier and calls `Swarm::rebake(boxMin, boxMax)`.
- On levels 0 and 1 a wall is climbed over other agents only. On level 2 an agent climbs the wall its way goes up by itself, at `climbSpeed`; a high `overClimbCost` keeps that way off tall walls.
- With a patience the map holds three ways instead of one: making it takes three times as long, and the ways of levels 1 and 2 are worked out again about once a second while the crowd changes, a little each frame.

`Swarm::onWay(level)` is how many agents follow each way and `Swarm::heldUpAt(x, z)` how many stand held up at a point. `Swarm::flowAt(world, level)` is the direction of a way.

### Agents

| Key | Meaning |
| --- | --- |
| `agentRadius` | The sphere each agent is for the others. |
| `agentHeight` | Height of an agent. |
| `agentSpeed` | Walking speed. |
| `speedVariation` | Variation of the speed between agents. |
| `agentHealth` | Health of an agent. |
| `corpseSeconds` | How long a dead agent lies before it frees its slot. |
| `capacity` | How many can be alive at the same time, up to 262 144. |
| `totalLimit` | How many there are in total in the level, counting those that die. 0 (the default) is endless. |

`totalLimit` expresses "this level has 1000 zombies". When that many have entered, counting the initial batches and all the spawners together, no more enter.

A behaviour reads `Swarm::remaining()` (how many are still to enter; -1 when there is no limit) and `aliveCount()`. Their sum is how many are left to kill.

### Where agents come from

`spawn` is the list of batches present at the start: `[{"center": [x, y, z], "halfSize": [x, y, z], "count": n}]`.

To keep them coming, add a spawner: `create_node(kind="swarmSpawner", parent=<swarm node>)` and `set_swarm_spawner(name, rate, halfSize, limit, active)`. A spawner puts `rate` agents per second into the box `halfSize` around its node, up to `limit` (0 is endless) or until the swarm is full.

### How agents are drawn

- `mesh` is a skinned mesh of the library with a single material (`material`).
- `walkClip` and `deathClip` are clip files like the ones an `Animator` plays (`Content/Zombie_walk.mhclip`).
- Without a mesh the agents are capsules. Without a death clip the dead lie down.
- `poseCount` is the number of steps each clip is drawn in. Each pose costs two draws.
- `modelYaw` turns a model that does not face +Z.
- `sizeVariation` gives the agents different sizes.
- `lodDistance` and `drawDistance` decide when agents are drawn with fewer triangles and when they are not drawn.
- `castShadows` turns on the shadows of the near agents.

### A varied crowd

`variants` is a list of more models. Each entry is a mesh id or `{"mesh": id, "material": id}`; without a material the entry uses the material of the swarm.

- Each agent is drawn as one of the models: `mesh` (if set) and the variants. An agent always keeps the same model, and the models get equal shares.
- All of them walk and die with `walkClip` and `deathClip`, so their skeletons must have the bones the clips name (characters from the same pack).
- Each model costs the draws of one model, two per pose. When the list grows, lower `poseCount`: 8 models with 12 poses are 384 draws.
- At most 32 variants.
- The list replaces the previous one, and `[]` empties it.

### Detail by distance

There are three distances, each independent of the others.

| Key | Effect |
| --- | --- |
| `lodDistance` | Farther than this, the agent is drawn with the coarse triangles of the mesh. |
| `shadowDistance` | Nearer than this, the agent casts a shadow. 0 means up to `lodDistance`. |
| `animationDistance` | Farther than this, the agent does not animate. 0 means all agents animate. |

An agent beyond `animationDistance` stays in one of `farPoses` still poses (1 to 4, always the same one for each agent), and the dead lie as the death clip ends. The agent still moves, takes damage and dies.

What each thing costs:

- Triangles and shadows cost per agent. Shadows cost as much as drawing the agents a second time. With the camera near the crowd, shorten `shadowDistance` and `lodDistance` first.
- Animation does not cost per agent but in draws. Where agents animate, each model costs one draw per pose of the two clips. Where they do not, it costs `farPoses` + 1.
- Each different distance among the three opens one more level with its own draws (4 levels at most), whether or not there are agents in it. Equal distances are cheaper.

The three distances and `drawDistance` are multiplied by the `bias` of the project; see `guide(topic="lod")`.

### Navigation areas

With `navAreas` (on by default) the swarm reads the same `NavArea <cost> ...` nodes as the navigation mesh. The floor inside such a box costs that many times more on the way to the goal, so the swarm goes around mud and follows a path. With cost 0 the swarm avoids the area while there is another route.

`NavLink` nodes are not read. An agent already drops down any ledge and climbs walls by piling up.

See `guide(topic="navigation")` for the `NavArea` nodes.

### The navigation's floor

With `navMesh` (off by default) the swarm's way to the goal keeps to the floor of the scene's Navigation node, so the crowd goes where a `NavAgent` would.

- Ground that the navigation does not have as floor costs a thousand times more on the way, as inside a `NavArea 0` (and no more for being both): the strip beside every wall, as wide as the agents the navigation was baked for; a gap those agents do not fit through; what lies under a ceiling too low for them; a slope too steep.
- A cell of the swarm's map is on the floor when the navigation has floor under its middle or under one of four points toward its corners, so a way the navigation has that is narrower than a cell (a door) is not lost between two cells. The floor is looked for at the height of the swarm's own ground there, give or take what the agents step up and what a hillside rises across the cell.
- Between two cells that both have floor, the step costs the same thousand times more when no point of the one is walked to in a straight line from a point of the other on the navigation: a wall thinner than a cell, which the swarm's own ground may not have at all. The way of a cell beside it has no part toward it. Nothing but the way keeps the agents from it: a crowd that pushes hard can still shove one through.
- What the held up add to the cost of a cell (`crowdCost`) counts off the floor as on it.
- How far an agent is from the goal, which says whether it is held up (`patience`), is counted without that cost: an agent the crowd pushed off the floor is no nearer or farther for it. `Swarm::goalDistanceAt(point)` gives it.
- No ground is closed. Where there is no way on the navigation's floor, the swarm crosses what is not floor at its narrowest, and climbs a wall by piling up as it does without this. An agent the crowd shoves off the floor walks back to it.
- The navigation is the one made for the narrowest agents at least as wide as the swarm's `agentRadius`, or the widest when none is. It can be a mesh or a grid, on the `xz` plane. Where it has floors one above another, the one at the height of the swarm's own ground counts: the swarm's map is still a height map.
- It is read in the game once the navigation is baked, and again whenever its floor changes (`requestBake`), about a second later at most. It is read a little each update, so a large map does not hold a frame, and a reading goes on to its end whatever the navigation does meanwhile: when it changed, it is read once more. The ways are then worked out again a little each frame, and the agents follow the old ones until the new are ready. With no baked navigation in the scene the way is the swarm's own.
- The first way waits for the first reading, and for a navigation that is about to be baked for the first time, so the crowd does not set off as if there were no navigation. After `Swarm::rebake()` of the whole map, the floor read before is gone by until it is read again.
- `Swarm::rebake(boxMin, boxMax)` looks at the navigation at once: its floor is read again under that box, or, when the navigation has that part to bake again itself, all of it once it has; a box that comes while the whole floor is being read is read again after it. `Swarm::rebaking()` stays true until the way has what changed in it: the navigation's bake, its first one among them, the reading of its floor and the ways worked out from it. A bake the navigation has to do and does not begin is waited for three seconds and no more. Tell both of a door that opened: `navigation.requestBake(box)` and `swarm.rebake(box)`.
- `Swarm::navFloorCells()` is how many cells of the swarm's map are on the navigation's floor, -1 while it has not been read.
- `NavLink` nodes are not read with this either.

## Statuses

`statuses` is the list of statuses that part of the swarm can be put in, up to 8. The game defines them: fire, ice, tar, poison.

Each status is `{"name", "speed"?, "damage"?, "linger"?, "emitter"?, "rate"?}` plus the optional keys below.

| Key | Meaning |
| --- | --- |
| `name` | Name of the status. |
| `speed` | The fraction of its speed an agent in the status walks at: 1 does not change it, 0.25 is a quarter, 0 is still. Up to 4. |
| `damage` | Health lost per second. An agent that runs out of health dies as with any damage (`Death` event, rag doll). |
| `attack` | The fraction of its damage an agent in the status deals. With 0, a frozen or stuck agent deals no damage. |
| `emitter`, `rate` | What is seen. `emitter` is the name of a child node of the swarm that has a particle emitter (with `rate` 0 and in world space). The swarm makes it emit `rate` particles per second on each agent in the status. `maxParticles` of the emitter is the maximum at the same time. Empty: nothing is shown. |
| `linger` | How long the status lasts on an agent after it leaves a zone. |
| `spread`, `spreadSeconds` | Contagion, off by default. `spread` is the probability per second that an agent touching another agent in the status catches it, and `spreadSeconds` is how long it lasts on the one that caught it. |
| `tint`, `tintAmount` | Tint, off by default. With `tintAmount` (0 to 1) an agent in the status is drawn with the colour of its material moved that amount towards `tint` (`[r, g, b]`). |

Notes:

- In several statuses at the same time, the speeds multiply and the damages add up.
- A status stays on the corpse until its time ends.
- In a tight crowd, a status that spreads and lasts long reaches everyone. To make it die out, use a low probability or a short `spreadSeconds`.
- An agent in several tinted statuses shows the first one of the list.
- Corpses that are rag dolls are not tinted.
- Each tinted status makes the swarm keep one more set of draws.

### Status zones without code

A node named `SwarmStatus <status name> ...` with a collider marked as trigger puts whoever is inside in that status: tar on the floor, a cloud of poison.

- A sphere, a capsule or a box works. A box is taken as the capsule along its longest side.
- The node can move. Zones are read about four times per second.
- `sceneStatusZones` in the response of `set_swarm` says how many zones were found.

## Rag dolls for the dead

`ragdolls` (0 to 4096; 0 is none) is how many dead agents can be a rag doll at the same time instead of playing `deathClip`.

The GPU moves them, so hundreds cost little. They are thrown as `blast` threw them, tumble, and collide with the floor and the walls of the swarm's own map.

Limits:

- Nothing passes under a bridge or a roof (the map is a height map).
- Rag dolls do not touch physics bodies or each other.
- Nobody gets up.
- They are drawn in 11 rigid pieces: the joints do not bend smoothly.
- Corpses that are rag dolls are not tinted by a status.

Only humanoid models work. They are recognized by the names of their bones: hips or pelvis, head, and for each side arm, forearm, thigh and leg. The side can come first (`LeftArm`, `LeftForeArm`, `LeftUpLeg`, `LeftLeg`) or last (`UpperArm_L`, `Shoulder_L`, `Elbow_L`, `UpperLeg_L`, `LowerLeg_L`). If a model is not recognized, the log says so and the dead keep using the clip.

With variants, each model gets an equal share and all of them must be humanoid.

Set at least as many as die within `corpseSeconds`. If there are not enough, the oldest rag doll is cut.

## The swarm from a behaviour

The game side has no MCP commands. It is for behaviours, with `Swarm.h`. A behaviour finds the `Swarm` by walking the nodes (`object->asSwarm()`).

All the answers arrive a few frames late. They are good for aiming and counting, not for logic that needs the exact state of the same frame.

Agents do not damage anything by themselves. The game decides that, with a target, a zone or a query.

### Damage and queries

| Call | What it does |
| --- | --- |
| `damageSphere`, `damageCapsule`, `damageCone` | Deals damage in a volume. |
| `blast(center, radius, damage, push, lift)` | An explosion that also throws into the air the agents it catches, alive and dead. |
| `shoot` | Shoots the first thing a line touches. |
| `addQuery`, `queryResult` | Asks which agent is nearest to a point. |
| `addZone`, `zoneCount` | Counts agents in a box. |
| `aliveCount`, `densityAt`, `densest` | How many are left and where there are most. |
| `onWay`, `heldUpAt` | With a `patience`: how many follow the way of each level, and how many stand held up at a point. |
| `takeEvents` | Receives the deaths and the result of each shot. |

For `blast`, `push` is in m/s at the centre and nothing at the edge, and `lift` is the part that goes upwards. The agents fly until they land and slide a little; the living ones keep walking.

### Targets: what the horde damages

The horde damages what the game says is a target.

- `addTarget(a, b, radius)` registers a target (the player, a tower, a barricade) as a sphere or a capsule between two points, and returns its index (-1 if there are already 16).
- `setTarget` moves it when the thing moves. `removeTarget` removes it.
- Each living agent that touches the target, or is within `attackReach` metres of touching it, deals `agentDamage` damage per second to it. Both are options of the swarm (`set_swarm`). With `agentDamage` 0 the horde deals no damage.
- `takeTargetDamage(index)` returns the damage accumulated since the last time it was asked for.
- `targetAttackers(index)` returns how many agents are attacking the target.
- The health of the target, and what happens when it runs out, is up to the game.
- A target is not an obstacle. If the thing has no collider, the agents walk over it.

### Timed attacks

With `attackSeconds` at 0 (the default) an agent deals damage all the time it touches the target and keeps walking.

With a larger value, an agent that reaches the target stops, turns towards it and attacks once every `attackSeconds`. Each attack lands one hit at the moment `attackStrike` (0 to 1, a fraction of the attack), worth `agentDamage × attackSeconds`.

While it attacks, the agent is drawn with `attackClip`, a clip file like `walkClip`, played once per attack. Without a clip it stays in its walking pose.

A slowed agent attacks that much more slowly.

The `attack` field of a status is the fraction of its damage an agent in that status deals.

### Statuses from a behaviour

Statuses are defined in `statuses` of the swarm, or with `setStatusTypes`.

- `statusIndex("fire")` gives the index of a status by its name (-1 if it does not exist).
- `applyStatus(index, center, radius, seconds)` and `applyStatusCapsule(index, a, b, radius, seconds)` put the living agents inside the volume in that status for that time. An agent that already had it keeps the longer time.
- `addStatusZone(index, a, b, radius)` creates a zone that keeps applying the status until `removeStatusZone`. `setStatusZone` moves it. It is the same as a `SwarmStatus` node, made from code.
- `inStatus(index)` returns the positions of the agents in the status (alive or dead), updated about ten times per second, in case the game wants to show the status its own way.
