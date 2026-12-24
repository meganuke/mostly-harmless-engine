# Dungeon builder and city builder

This topic covers the two level builders: the dungeon builder, which makes a level from a seed with one of six models, and the city builder, which lays out streets and whole-building prefabs. It also covers stamp mode, which lets either builder add to a map piece by piece.

## Dungeon builder

`create_node(kind="dungeonBuilder")` creates the builder and `set_dungeon_builder` changes it. It makes a level from a seed.

### Models

`model` chooses how the level is made.

| `model` | What it makes | Output |
| --- | --- | --- |
| `prefabs` (default) | Room prefabs set door to door on a grid of cells. | Nodes |
| `free` | Room prefabs set door to door, with no grid. | Nodes |
| `pieces` | One-cell piece prefabs placed where their sides fit (wave function collapse). | Nodes |
| `tiles` | Rooms and corridors drawn on a Tilemap (2D). | Tiles |
| `caves` | A cave grown on a Tilemap (2D). | Tiles |
| `learned` | A level drawn on a Tilemap from a hand-painted example (2D, wave function collapse). | Tiles |

Every model gives the same kind of plan: the rooms, which rooms are linked, how many rooms from the start each one is, which one is the start and which one is the end.

### Generating

- `generate=true` builds the level under a child node named `Generated` and replaces the previous one.
- The result is ordinary nodes (`Room 0 Start`, `Room 1`, `Cap 0`) that are saved with the scene.
- With `generateOnStart` the game builds the level again when the scene starts.
- The same list, settings and seed give the same level.
- If `plan.complete` is false, fewer rooms fit than were asked for. With `prefabs` this means rooms with more doors are missing, or there are too many large rooms.

## Model `prefabs`

Rooms are prefabs, joined door to door on a grid of cells.

### Rooms and doors

- A room is a prefab that takes a whole number of cells, with its origin in the middle of its floor.
- A door is a node inside the prefab whose name starts with `Door`, placed on the edge of the room where the opening is. The builder reads the cell and the side from its position.

### Settings

| Key | Meaning |
| --- | --- |
| `rooms` | The list: `[{"prefab": id, "width": cells, "depth": cells, "weight": how often}]`. |
| `startRoom`, `endRoom` | Ids of that list. |
| `doorCap` | The prefab that closes a door that leads nowhere. |
| `doorway` | A prefab put on every door two rooms share (an arch, a frame, a door that opens). It is placed like `doorCap`, as a node `Doorway n`. A door the mission locked gets the door of its key instead. |

### Door kinds

The name of a door node can carry a kind in square brackets right after the prefix: `Door[wide] N` or `Door[secret]`.

- A door joins only a door of the same kind. A door without brackets joins only another one without brackets.
- For a door with a kind, `doorCap`, `doorway` and the door of a key are first looked for as `<prefab> <kind>` (`Arch wide`). If that prefab does not exist, the plain one is used.
- A room with one plain door and one door with a kind works as a passage between the two classes.

### Example

```
set_dungeon_builder(name="Dungeon", cellSize=8, roomCount=12, seed=5, rooms=[{"prefab": "Cross", "width": 1, "depth": 1}, {"prefab": "Corridor", "width": 1, "depth": 2}], doorCap="Plug", generate=True)
```

## Model `free`

Room prefabs joined door to door, with no grid.

- `rooms`, `startRoom`, `endRoom`, `doorCap`, `doorway`, `locks` and `spawns` work as in `prefabs`.
- A room goes where its door meets an open door, at the angle the two doors give, provided its footprint does not overlap the footprint of another room.
- `width` and `depth` of a room (in cells of `cellSize`) are only that footprint: a box around the origin of the prefab.
- A door is a node with `doorPrefix` anywhere on the outline, with its +Z pointing out of the room. If the node is not turned outwards, it is taken as opening straight out of the nearest side of the footprint.
- A door at a corner turned 45 degrees gives levels that turn in steps of 45.
- `floors` and `shareWalls` do not apply.

## Model `pieces`

`rooms` lists piece prefabs, one cell each. `pieceGrid` (`[width, height]` in cells, 2 to 64 per side) is filled with them where their sides fit.

### Sides

- A side is named by a node inside the piece whose name starts with `edgePrefix` (`Edge`), placed towards that side: `Edge road`, `Edge wall brick`. A side with no such node is blank.
- Two pieces stand next to each other only if the two sides that touch have the same name. The builder turns each piece in quarter turns as needed.
- A side can be walked through unless it is blank or its name starts with `wall`. Those sides only make walls of the same kind meet.

### Settings

| Key | Meaning |
| --- | --- |
| `borderEdge` | The name the sides on the rim of the grid must have. Empty means blank: a closed level. |
| `emptyWeight` | How often a cell is left with no piece, next to the `weight` of the pieces. With `0` every cell has a piece. |
| `roomCount` | The least number of rooms wanted. |
| `startRoom`, `endRoom` | Pieces to start and to end on, if the level has them. |

### Plan

- The rooms of the plan are the cells that can be reached on foot: the largest connected group. Each cell is one room (`Room n`). The other pieces are named `Piece n`.
- Each shared open side is a door of the plan, so `doorway`, `locks` and `spawns` work as with `prefabs`. A spawn point is a node inside a piece.
- A set of pieces needs one that closes a way (a dead end), or the rim cannot be blank. `generate` answers `false` with the reason when the pieces cannot fill the grid.

### Example

```
set_dungeon_builder(name="Roads", model="pieces", pieceGrid=[12, 10], cellSize=4, roomCount=20, rooms=[{"prefab": "RoadStraight", "weight": 3}, {"prefab": "RoadCorner", "weight": 2}, {"prefab": "RoadTee"}, {"prefab": "RoadEnd", "weight": 0.5}], seed=2, generate=True)
```

## Model `tiles`

The algorithm draws rooms and corridors on the Tilemap of the node or of a child. If there is none, it creates a child `Tiles`; set its sheet with `set_tilemap`.

### Settings

| Key | Meaning |
| --- | --- |
| `grid` | `[width, height]` in tiles. The builder draws at most 4096 tiles: 64 x 64, 128 x 32. |
| `roomSize` | `[least, most]` tiles per side of a room. |
| `corridorWidth` | 1 to 4. |
| `loops` | 0 to 1: the chance that a room gets one corridor more. |
| `floorTile`, `wallTile` | The sheet indices that are drawn. `-1` leaves that kind empty. |
| `wallColliders` | On by default. Covers the walls with static boxes under a `Generated` child of the tilemap's node. |
| `wallThickness` | Thickness of those boxes across the plane. |
| `wallAuto` | Picks each wall by its neighbours. Also works in `caves`. |
| `doorTile` | The sheet index drawn where a corridor meets a room, across the width of the corridor. `-1` leaves floor. |
| `corridorDoor` | A prefab placed where a corridor meets a room, as a node `Door n` under `Generated`. |

### Walls by neighbours

With `wallAuto`, a wall is drawn with `wallTile` plus a number from 0 to 15. The number is the sum of:

- 1 if the tile above (+y) is a wall too,
- 2 for the tile to the right,
- 4 for the tile below,
- 8 for the tile to the left.

The sheet then has the 16 wall tiles one after another, starting at `wallTile`.

### Corridor doors

- A door is where a corridor reaches a room.
- The `corridorDoor` prefab has its origin in the middle of the corridor. Make the prefab for a corridor that runs along y. Where a corridor runs along x, the prefab is turned a quarter turn about z.
- Two corridors can join before they reach a room, so these doors mark entrances. They do not guarantee that a path is closed.

### Paths

The tilemap lies on the XY plane of its node. For paths, use a Navigation with `plane="xy"` and corridors at least 2 tiles wide for an agent of radius 0.3. See `guide(topic="navigation")`.

### Example

```
set_dungeon_builder(name="Dungeon", model="tiles", grid=[64, 40], roomCount=9, roomSize=[5, 11], corridorWidth=3, floorTile=0, wallTile=1, seed=5, generate=True)
```

## Model `caves`

A cave that grows on the same Tilemap. `grid`, `floorTile`, `wallTile`, `wallColliders` and `wallThickness` work as in `tiles`. `roomSize` and `loops` are not used.

| Key | Range | Default | Meaning |
| --- | --- | --- | --- |
| `caveFill` | 0.3 to 0.6 | 0.45 | How much rock there is at the start. More gives narrow, winding caves; less gives wide halls. |
| `caveSmooth` | 0 to 8 | 4 | How many times the grid is smoothed. |
| `corridorWidth` | | | Width in tiles of the tunnels that join separate parts. |
| `roomCount` | | | How many chambers to look for at most. |

- The grid is filled with rock at random and then smoothed.
- Parts that end up separate are joined with tunnels. Parts of fewer than 9 tiles are filled in. All the floor ends up connected.
- A cave has no rooms. The rooms of the plan are its chambers, the widest places; each one is the largest square of floor around its centre.
- Each floor tile belongs to the nearest chamber on foot, and two chambers that touch are linked.
- The start is a chamber at one end of the cave. The end is the chamber that is the most chambers away from it.
- If `plan.complete` is false, the cave has fewer chambers than `roomCount`: ask for fewer or enlarge the grid.

Example:

```
set_dungeon_builder(name="Cave", model="caves", grid=[64, 48], roomCount=6, caveFill=0.45, caveSmooth=4, corridorWidth=2, floorTile=0, wallTile=1, seed=3, generate=True)
```

## Model `learned`

The level is drawn on a Tilemap, as in `tiles`, with the tiles of an example painted by hand.

- The example is another Tilemap, on a child of the node named by `sample` (`Sample` by default). Paint it with `set_tilemap`: at least 3 tiles per side, and the larger and more varied the better.
- Each block of 3 x 3 tiles of the example is a pattern, and each 3 x 3 of the level is one of them. For that reason walls stay closed and corridors keep the width you painted. A pattern appears as often as it appears in the example.
- The rim of the level holds what the rim of the example holds. Paint the example with a rim of empty tiles or of wall.
- `walkable` lists the sheet indices that can be walked on (`[]`: `floorTile`). The other tiles are walls and get `wallColliders`. A tile flipped or turned in its cell counts as the tile it is, and the level lays it as the example does.
- The rooms of the plan are chambers, as in `caves`.
- If there is no Tilemap to draw on, a child `Tiles` is created with the sheet of the example.
- Turn the example's node off (`set_active`) so that the game does not draw it.
- `generate` answers `false` with the reason if nothing comes out of the example. An example with few combinations fails more often: add variety or lower `grid`.

Example:

```
set_dungeon_builder(name="Dungeon", model="learned", sample="Sample", walkable=[0], grid=[48, 30], roomCount=5, seed=1, generate=True)
```

## Options shared by several models

### Several floors (`prefabs`)

`floors` (1 to 16), `floorHeight` and `stairs`.

- Each floor is planned on its own with `roomCount` rooms and lies `floorHeight` above the previous one.
- Its start room falls right above the end room of the floor below. The two are linked in the plan.
- The `stairs` prefab is placed in the middle of the lower room as `Stairs n`. The prefabs of those two rooms must let the stairs through.

### Shared walls (`prefabs`, `pieces`)

`shareWalls` and `wallPrefix` (`Wall`). A node inside a room whose name starts with `wallPrefix` is a wall on the nearest cell edge. Where two rooms have one on the same edge, only the wall of the first room stays.

### Repeated meshes as instances (`prefabs`, `pieces`, `free`, and tile models with `tiles3d`)

`instanced`. When the level is built, every mesh that two or more nodes draw with the same materials is drawn once, as copies in a node `Instances <mesh>`, and is taken off those nodes. The nodes keep their colliders.

- It does not touch skinned meshes, materials with transparency, material instances or effects.
- `instancedCount` in the answer says how many meshes became copies.
- For mesh instances see `guide(topic="physics")`.

### Tiles in 3D (`tiles`, `caves`, `learned`)

`tiles3d`, `floorPrefab` and `wallPrefab`. The level lies on the floor of a 3D world.

- Nothing is drawn on the Tilemap. It only gives the place and the tile size. The `Tiles` child the builder creates is turned so that the `y` of the map is the `z` of the world.
- Each floor tile gets `floorPrefab` and each wall tile gets `wallPrefab`, upright, as nodes `Tile n`.
- The wall colliders rise `wallThickness` metres from the floor.
- `grid` can be up to 256 per side.
- Use it with `instanced`. A tile prefab that has only meshes (no collider, light or anything else; the walls already have their own colliders) creates no node per tile, only one node `Instances <mesh>` with one copy per tile. If the prefab has anything else, there is still one node per tile and its meshes are drawn as copies.

## Populating the level

`spawns` is the list of what is put in the level after it is built. It works with any model. Each rule takes spawn points and puts its prefab on them, as nodes `Spawn n <prefab>` under `Generated`.

### Spawn points

- With `prefabs`, a point is a node inside the room prefab whose name starts with the `point` of the rule (`Spawn Enemy`, `Spawn Chest`). The prefab is placed where the node is, facing its +Z.
- With `tiles` or `caves`, each room gets points of its own: one for every `spawnEvery` floor tiles, on tiles picked at random and never on the middle one. `point` is not looked at.

### Rule keys

| Key | Meaning |
| --- | --- |
| `prefab` | What is placed. |
| `point` | Prefix of the spawn point names the rule takes. |
| `where` | The role of the room: `any`, `start`, `end`, `between` (neither start nor end) or `notStart`. |
| `minSteps`, `maxSteps` | Rooms from the start. `-1` is no limit. |
| `chance` | The chance that a point gets the prefab. |
| `chanceFar` | The same chance in the farthest room; rooms in between are in proportion. With `chance=0.2, chanceFar=1` there are more enemies the farther the room is. |
| `weight` | Decides between rules that want the same point. A point gets one thing only. |
| `max`, `perRoom` | The most in the level and per room. `0` is no limit. |
| `countMin`, `countMax` | A group: that many of the prefab on each point the rule takes, one on the point and the rest on a ring of `spread` metres. For `max` and `perRoom` a group counts as one. |
| `apart` | Metres the rule keeps between its own things: two chests never end up side by side. |
| `cost` | What one placement spends of the room's budget. |
| `minZone`, `maxZone` | Limit the rule to zones of the mission (below). `-1` is no limit. |

The same seed puts the same things in the same places. Changing the rules does not change the layout of the level.

### Budget

- `spawnBudget` (a setting of the builder) is what each room can spend on the rules that have a `cost`. A rule does not take a point in a room that cannot pay for one more.
- `spawnBudgetFar` is the budget of the farthest room, with the rooms in between in proportion.
- Rules without `cost` spend nothing.
- With `spawnBudget=4, spawnBudgetFar=12`, a rat of `cost` 1 and an ogre of `cost` 4, the far rooms have more enemies or worse ones.

### Example

```
spawns=[{"prefab": "Goblin", "point": "Spawn Enemy", "where": "notStart", "chance": 0.2, "chanceFar": 1}, {"prefab": "Chest", "point": "Spawn Chest", "max": 4}, {"prefab": "Boss", "point": "Spawn Boss", "where": "end", "max": 1}]
```

## Mission: keys and locks

`locks` is the list of keys: `[{"key": prefab, "door": prefab, "point": "Spawn Key"}]`. The first entry is key 1. `[]` removes the mission. It works with any model.

### Zones

- The rooms are cut into zones by their distance from the start. Zone 0 surrounds the start, each key opens one more zone, and the end room is in the last zone.
- Every link between rooms of two zones is locked with the key of the farther zone, loops included, so there is no shortcut.
- Key n is in a room of zone n - 1, away from what it opens and, if possible, in a dead end and not in the start room. The level can always be played in order.
- A level takes no more keys than there are rooms from the start to the farthest one. The extra keys are not placed.

### Keys and doors in the level

- The key appears in its room as a node `Key n`, on a point whose name starts with `point`. If there is none, it goes on any point of the room; if the room has no points, in its centre.
- With `prefabs`, each door between two zones gets the `door` prefab as a node `Lock n m`, placed like `doorCap`.
- With `tiles`, the door prefab of each lock is put on every entrance of every room of that key's zone (`Lock n m`, in place of `corridorDoor` there). A corridor can fork, so a single path cannot be closed; the rooms are closed instead.
- `caves` and `learned` have no doors to lock. They keep the zones and the keys.
- What a key or a door does is up to the game. They are your prefabs, and they pair by the number in the name: `Key 2` opens every `Lock 2 ...`.
- The answer has `zone` on each room of the plan, plus `locks` and `keyRooms`.

### Example

```
locks=[{"key": "KeyRed", "door": "DoorRed"}, {"key": "KeyBlue", "door": "DoorBlue"}]
spawns=[{"prefab": "Boss", "where": "end", "max": 1}, {"prefab": "Goblin", "minZone": 1, "countMin": 2, "countMax": 4, "cost": 1}]
spawnBudget=4
```

## Stamp mode for the dungeon builder

`set_dungeon_builder(stamp=True)` makes the dungeon builder a stamp. It is off by default and works with the models that make nodes: `prefabs`, `pieces`, `free`.

- What `generate` builds is moved to a sibling node `<builder's node> Map`, in place of whatever part of that map stood where the new level lands. The rest of the map stays.
- It is for making a map by hand, part by part.
- With the stamp, the builder no longer has its rooms under it. Anything that asks for them afterwards (game rules that read the plan) does not find them.

## City builder

`create_node(kind="cityBuilder")` creates the builder and `set_city_builder` changes it. It makes a city to be seen from above, with prefabs that are one whole building each.

The city is a grid of cells (`grid` `[width, depth]`, `cellSize` metres per cell) centred on the builder's node, on its XZ plane.

### Streets

The streets are laid out first.

| Key | Meaning |
| --- | --- |
| `avenueEvery` | Avenues cross the whole city, one every this many cells. 0 is none. |
| `avenueWidth` | Width of an avenue in cells. |
| `blockMax` | One-cell streets cut what is left until no block is larger than this. |
| `blockMin` | No block comes out smaller than this. |
| `ringRoad` | Puts a street on the rim. |

Every street leads to another one: there are no dead ends.

### Buildings

Each block is then filled with the buildings that fit, each with its front (the +Z of its prefab) towards the nearest street.

`buildings` is the list `[{prefab, width, depth, weight, centerMin, centerMax, park, heightMin, heightMax}]`.

| Key | Meaning |
| --- | --- |
| `prefab` | The building prefab. |
| `width`, `depth` | The footprint in cells. The origin of the prefab goes in the middle of the footprint, on the ground. |
| `weight` | How often it is picked. |
| `centerMin`, `centerMax` | Where it may go: 0 is the centre of the city, 1 is the rim. Towers with 0 to 0.3 and houses with 0.4 to 1 give a centre and its outskirts. |
| `park` | Keeps it for the blocks that come out as parks (`parkChance`). |
| `heightMin`, `heightMax` | Stretch each copy in Y by a number drawn between the two. |
| `district` | The building goes only in blocks of that district. Without `district` it goes in any block. |

### Street prefabs

Street prefabs are optional. Without one, the streets are the gaps between buildings. The pieces are one cell each.

| Key | Piece |
| --- | --- |
| `road` | Used for any piece. |
| `roadStraight` | Runs along Z. |
| `roadCorner` | Joins +Z and +X. |
| `roadTee` | Open to every side except -Z. |
| `roadCross` | A crossing. |
| `roadEnd` | Open to +Z. |

### Districts

`districts` (none by default) is the list `[{name, x, z, radius}]`: a point in metres from the builder's node (the middle of the city) and how far it reaches. `radius` 0 reaches as far as the city does.

- Each block belongs to the nearest district that reaches it.
- `generate` fails if a building names a district that is not in the list.

### Terrain

`followTerrain` (off by default) puts each building and each street piece at the height of the scene's terrain under its origin, without tilting it. Where there is no terrain it stays on the builder's plane.

### Generating and stamp mode

`generate` plans and builds: ordinary nodes (`Building n`, `Park n`, `Road n`) that are saved with the scene and can be edited by hand.

`stamp` (on by default) makes the builder a stamp:

- The nodes go under a sibling of the builder, `<builder's node> Map`. Before building, only what was inside the builder's rectangle is removed.
- Moving the builder and generating again adds to the map.
- Generating again in the same place redoes only that part.
- What was changed by hand outside the rectangle is never touched.

With `stamp: false` the nodes go under a `Generated` child of the builder, which is replaced whole.

`clear` removes what `generate` would replace.

The answer has `map`, `plan` `{seed, blocks, parks, lots, roads}`, `placed` and `removed`.

### Example

```
set_city_builder(name="City", grid=[32, 26], cellSize=10, buildings=[{"prefab": "Tower", "width": 2, "depth": 2, "centerMax": 0.35, "heightMin": 0.7, "heightMax": 1.6}, {"prefab": "House", "centerMin": 0.45, "weight": 3}, {"prefab": "Green", "park": true}], road="Asphalt", generate=True)
```
