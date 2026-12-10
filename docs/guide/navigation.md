# Navigation

This topic covers the walkable floor of a scene (the Navigation node, baked as a polygon mesh or as a grid) and the agents that walk on it.

## The Navigation node

`create_node(kind="navigation")` creates the node and `set_navigation` changes it. It is the walkable floor of the scene, measured from the static colliders.

- In 3D (the XZ plane) it is a polygon mesh by default, or a grid of square cells with `method="grid"`.
- Moving bodies, characters and triggers do not count.
- The node is the centre of the area and the height of the floor. The area does not rotate with the node.
- A scene uses the first active Navigation.

## Method: mesh or grid

`method` applies only to the `xz` plane: `mesh` (the default) or `grid`. The `method` field of the answer says which one is in use. A saved scene that has no `method` uses the mesh.

### `mesh`

- Recast builds the floor as polygons from the triangles of the static colliders that lie between `probeDown` below the node and `probeUp` plus the agent height above it. Detour finds the paths.
- The mesh follows walls at any angle. It leaves `agentRadius` free next to every wall and `agentHeight` under every ceiling.
- It climbs ramps of up to 45 degrees and steps of up to `stepHeight`.
- It supports floors one above another (a bridge, a second storey). Raise `probeUp` to include the upper floors.
- `cellSize` is the side of the boxes the world is measured with. It never exceeds half of `agentRadius`.
- After `bake=True` the answer has `polygons`, `tiles` and `bakeMs` instead of `cols` and `rows`.

### `grid`

- The grid is square cells with a single height each.
- The `xy` plane always uses the grid.
- `cellSize` is the side of a cell: between half the agent radius and the whole radius.
- The grid is not saved. The game measures it when the scene starts (`bakeOnStart`).

## Settings

| Key | Meaning |
| --- | --- |
| `size` | `[width x, depth z]` in metres. |
| `cellSize` | Side of a cell (grid) or of a measuring box (mesh). See above. |
| `agentRadius`, `agentHeight`, `stepHeight` | Which agent has to fit and which step it climbs. |
| `probeUp` | The height above the node from which the ray that looks for the floor comes down. Indoors, keep it below the ceiling. On open terrain with hills, raise it together with `probeDown`. |
| `probeDown` | How far below the node the floor is looked for. |
| `bakeOnStart` | The game measures the floor when the scene starts. |
| `bake` | `bake=true` measures it in the editor so you can check it. In the editor the bake always runs at once. |
| `pathFrom`, `pathTo` | Together they return a path. |
| `background` | Mesh only. See "Changes while the game runs". |
| `plane` | `xz` or `xy`. See "2D worlds". |

## Links and areas (mesh only)

With the mesh, every bake reads two kinds of nodes by their name.

### `NavLink ...`

A node named `NavLink ...` with a child node is a way that is not floor, from the node to its first child: a drop, a jump, a ladder.

- It works both ways unless the name contains `one way`.
- Both ends must be within half a metre of walkable floor.
- The agent crosses it in a straight line, and `NavAgent::onLink()` is `true` meanwhile.
- An agent with a `CharacterController` steers only along the floor, so its links must be drops or steps.

### `NavArea <cost> ...`

A node named `NavArea <cost> ...` with a box collider marked as a trigger changes the cost of the floor inside the box. The floor costs that much per metre in the path search; normal floor costs 1.

- Example: `NavArea 4 mud`.
- `NavArea 0` removes the floor.

## Several agent sizes

Put one Navigation per size, each with its own `agentRadius`. Each agent uses the one made for the narrowest agent that is at least as wide as its `radius`.

## Changes while the game runs

- When the level changes during play (a door opens, a wall falls), the behaviour calls `navigation->requestBake(boxMin, boxMax)` with the box of the change. Only that part of the mesh is rebuilt.
- `background=True` (mesh only): while the game runs, the mesh is built on another thread and replaces the previous one a few frames later, so a large level does not stall a frame. Agents wait for the first mesh.

## 2D worlds

`plane="xy"` is for a 2D world.

- The area lies around the node, at its z, with `size` as `[width x, height y]`.
- No floor is looked for. A cell is walkable when the circle of the agent touches no static collider.
- `agentHeight`, `stepHeight` and the probes are not used.
- Agents move in x and y without turning the node.

## Agents

`set_nav_agent(name, attach=true)` puts an agent on a node. The agent walks to the destination a behaviour gives it (`NavAgent::setDestination`). Nothing moves in the editor. If the node has a character controller, the agent moves through it.

- `avoidance` (on by default) makes the agent go around other agents, characters, and non-static bodies with a box, sphere or capsule collider.
- `radius` is its width towards the others.
- `avoidLayers` limits which layers of characters and bodies it goes around.
- When something that stands still blocks its way for one second, it looks for another path. If there is none, it waits: `NavAgent::blocked()` says so, and the behaviour decides.
- When you send an agent to a point where another one already stands, it arrives next to it and counts the destination as reached.
- A corridor has to be wider than the agent by about one cell. For two agents to pass each other, twice that.
