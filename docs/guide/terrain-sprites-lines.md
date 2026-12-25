# Terrain, sprites, tilemaps and lines

This topic covers the MCP tools `set_terrain`, `set_sprite`, `set_tilemap` and `set_line`: procedural terrain, world sprites with their animation and effects, tilemaps, and line ribbons.

## Terrain

`set_terrain` changes a node of kind `terrain`. A node without terrain answers `no_terrain_on_node`.

| Field | Notes |
| --- | --- |
| `resolution` | 4 to 4097. For working, use 513 or 1025. |
| `mapSize` | |
| `maxHeight` | |
| `noiseScale` | |
| `seed` | |
| `octaves` | |
| `lacunarity` | |
| `gain` | |
| `uvTiles` | |
| `materialId` | A material of the library. |
| `regenerate` | bool. Forces a regeneration. |
| `sculpt` | A list of touches that move the ground. See Sculpting and painting. |
| `paint` | A list of touches that lay a layer over the blend by height and slope. |
| `clearSculpt`, `clearPaint` | bool. Takes all of either away, before the touches of the same call. |
| `read` | A list of `[x, z]`. The reply's `heights` has the ground's height in the world at each, `null` off the terrain. |

Changing any of the generation parameters regenerates the terrain.

### Sculpting and painting

The ground the noise generates can be worked on, a touch of a brush at a time. Places are in the world: `at` is `[x, z]`.

```
set_terrain(name="Terrain", sculpt=[
    {"mode": "raise", "at": [10, -4], "radius": 8, "amount": 3},
    {"mode": "flatten", "at": [-20, 12], "radius": 10, "height": 2.5},
    {"mode": "smooth", "at": [10, -4], "radius": 10}])
set_terrain(name="Terrain", paint=[
    {"layer": "rock", "at": [10, -4], "radius": 6},
    {"layer": "dirt", "at": [-20, 12], "radius": 9, "opacity": 0.6}])
```

- A sculpting touch is `{mode, at, radius, amount, falloff, height}`. `mode` is `raise` or `lower` (`amount` in metres of the world at the brush's middle, 1 unless given), `smooth` (`amount` 0 to 1 of the way to the mean of the ground round each sample) or `flatten` (`amount` 0 to 1 of the way to `height`, a height in the world, which it needs).
- A painting touch is `{layer, at, radius, opacity, falloff}`. `layer` is `grass`, `dirt`, `rock` or `snow`, or `none`, which takes paint away. `opacity` is 0 to 1, 1 unless given. Paint goes over the blend by height and slope; a place painted in full shows the paint alone. Paint is drawn by a terrain material (`terrain_layered`): with another material it is kept and not seen.
- `radius` is in metres, 1 unless given. `falloff`, 0 to 1 and 0.5 unless given, is how much of the radius the brush fades over: 0 is a hard rim.
- A touch changes the samples of the terrain's grid within its radius, so a brush narrower than the grid's step (`mapSize` over `resolution`) does little. A path, a road or a river bed is a row of touches a radius or less apart.
- The reply has `sculpted`, `painted` and `touched`, how many touches met the ground. A call with a touch that cannot be read answers `bad_sculpt` or `bad_paint` and changes nothing.
- A list has 4096 touches at most, and the brushes of one call cover 64 million samples of the grid between them at most, a smooth touch counting four times. Past that the call answers `too_many_samples` and changes nothing: send the touches in several calls. The tool waits up to 70 s for a call.
- A terrain whose `maxHeight` is 0 has no blend by height: sculpted ground on it is grass, and rock where it is steep, until it is painted.
- The edits are saved with the scene, and a change of `resolution` brings them to the new grid. `seed`, `maxHeight` and the other generation parameters still change the hills under them.
- In the editor a person does the same with the mouse: the Terrain section of the Inspector has "Brush in the viewport".

The catalogue material is `terrain_layered`, with the shader `gbuffer_terrain` and four albedo textures: grass, dirt, rock and snow. The visual style chooses the shader variant when the terrain is drawn.

The editor also accepts the blend settings `worldTiling`, `heightDirtStart`, `heightRockStart`, `heightSnowStart`, `slopeStart`, `slopeFull` and `triplanarStrength` (blend by height, by slope, and world tiling). The Python schema of `set_terrain` does not declare them, so they cannot be passed through the MCP tool.

For the terrain system itself, see `docs/terrain.md`.

## Sprites

`set_sprite` changes the world sprite of a node. It is not the UI sprite widget (see `guide(topic="ui")`).

Its fields are `textureFile`, `color`, `size`, `billboard`, `shading`, `flipX`, `flipY`, `pivot`, the animation sheet (`columns`, `rows`, `startFrame`, `frameCount`, `fps`, `loop`, `playing`, `frame`), `sortingOrder`, `ySort`, `clips`, `clip`, `pixelsPerUnit`, `crisp`, `spriteFx` and `fxColor`.

A field that is left out does not change. An error answer leaves the sprite as it was.

`shading` is `alpha`, `additive`, `opaque` or `multiply`. Another name answers `bad_shading`.

### Frame order and flipping

Frame 0 of a world sprite, and frame 0 of a particle sheet, is the top left corner of the PNG. The top edge of the quad carries the small v of that row, the same as the UI.

`flipY` flips only that sprite. The UI does not change.

### Pivot

`pivot` is the point of the picture that sits at the node, as `[x, y]` shares of its width and height from its bottom-left corner.

| `pivot` | Where the node is |
| --- | --- |
| `[0.5, 0.5]` | The middle of the picture. This is the default. |
| `[0.5, 0]` | The middle of its bottom edge: a character's feet. |
| `[0, 0]` | Its bottom-left corner. |

- The pivot is a point of the picture, so a flipped sprite turns over about it and the feet stay where they were.
- A pivot at the feet makes `ySort` sort by where the character stands.
- Values outside 0 to 1 put the node outside the picture. Each is held to -8..9. A value that is not two numbers answers `bad_pivot`.

The scene JSON omits `pivot` when it is the middle.

### Draw order

| Field | Values | Notes |
| --- | --- | --- |
| `sortingOrder` | integer, -100000 to 100000 | A higher value draws in front of the other sprites that have an order. A value that is not an integer answers `bad_sorting_order`. |
| `ySort` | bool | Inside the same order, a higher world Y draws behind. |

Order 0 with `ySort` off keeps the order by distance to the camera. An opaque sprite still follows the depth buffer.

### Named clips

`clips` replaces the named frame ranges of the sheet, for example idle and run. Each entry is `{name, startFrame, frameCount}`, and may have `fps`, `loop` and `events` of its own (below).

- The name is not empty, has at most 64 characters and is not repeated.
- There are at most 32 entries.
- `startFrame` is an integer from 0 to 4096.
- `frameCount` is an integer from 1 to 4096.

A list that breaks one of these rules answers `bad_clips` and the sprite does not change. An empty list removes the ranges.

`clip` is the name of the range to play. It copies that range to Start frame and Frame count, goes back to the first frame and starts playing.

- A name that is not in the list answers `bad_clip` and the sprite does not change.
- An empty `clip` removes the active name and leaves the range that is already playing.
- If the same call carries `clip` and `startFrame`, `clip` wins.

A clip plays at the sprite's `fps` and `loop` unless it gives its own:

- `fps`: a number above 0. 0, or left out, is the sprite's.
- `loop`: `true` or `false`. Left out, it is the sprite's.

So an idle can loop at 6 frames a second and an attack play once at 20 on the same sprite: `{"name": "attack", "startFrame": 8, "frameCount": 5, "fps": 20, "loop": false}`.

The Animator still moves bones and transforms.

The result carries `clip` and `clips`.

### Events on a clip's frames

A clip tells the game when it comes to a frame. `events` on a clip is a list of `{frame, message}`:

- `frame` is counted from the clip's first frame, 0 for it, and has to be inside the clip.
- `message` is a name of your own, at most 64 characters. A clip has at most 16 events.

```json
{"name": "attack", "startFrame": 8, "frameCount": 5, "fps": 20, "loop": false,
 "events": [{"frame": 2, "message": "hit"}]}
```

The message is published on the node's own bus with two values, `clip` (the clip's name) and `frame`. A behaviour on that node listens to it:

```cpp
node()->local().subscribe("hit", [this](const mh::EventArgs& args) { strike(); });
node()->local().subscribe(mh::Sprite::kFinishedMessage, [this](const mh::EventArgs& args) {
    if (args.getString("clip") == "attack") { sprite->playClip("idle"); }
});
```

- The first frame's events come at the first update after the clip starts.
- A slow frame that passes over several frames publishes the events of each, in order.
- A clip that loops publishes its events every time round.
- What plays once publishes `spriteFinished` (`mh::Sprite::kFinishedMessage`) when it stops on its last frame, clip or not. A clip of one frame that plays once stops, and publishes it, when that frame's time is up.
- A handler may play another clip.
- A handler may destroy the sprite's node. The messages that were left for that update are not published.

### Size from the texture and crisp sampling

`pixelsPerUnit` sizes the sprite from its texture: the width is `(width in pixels / pixelsPerUnit) * size`, and the height follows the same rule. The Z axis stays at `size`.

- 0 leaves `size` as the width and the height.
- A negative value becomes 0.
- A value between 0 and 1 becomes 1.
- A value that is not a number answers `bad_pixels_per_unit` and the sprite does not change.

`crisp` true samples the nearest pixel, with clamp and without mipmaps, on a separate GPU copy of the texture. The nearest sampling is kept if the sprite drops to half resolution. `crisp` false follows the world filter, with mipmaps. A value that is not a bool answers `bad_crisp` and the sprite does not change.

The UI atlas stays linear, clamped and without mipmaps.

The scene JSON omits `pixelsPerUnit` when it is 0 and `crisp` when it is false. The result carries `pixelsPerUnit` and `crisp`.

### Sprite effects

`spriteFx` replaces the effects of the sprite: at most three single-pass effects on the sprite's texture. Each entry is `{name, amount, speed}`.

| Key | Values | Notes |
| --- | --- | --- |
| `name` | one of the names below | |
| `amount` | 0 to 1, default 1 | An effect with `amount` 0 is not drawn. |
| `speed` | 0 to 8, default 1 | |

An empty list removes the effects. An empty name, an unknown name, a wrong type or more than three entries answers `bad_sprite_fx` and the sprite does not change.

The names are `none`, `glow`, `fade`, `outline`, `alphaOutline`, `innerOutline`, `hue`, `hit`, `negative`, `pixelate`, `greyscale`, `posterize`, `blur`, `motionBlur`, `ghost`, `hologram`, `chromatic`, `glitch`, `flicker`, `shadow`, `shine`, `contrast`, `alphaCutoff`, `alphaRound`, `gradient`, `wave`, `roundWave`, `offset`, `clip`, `radialClip`, `scroll`, `zoom`, `distort`, `warp`, `twist`, `rotate`, `fishEye`, `pinch`, `shake`, `polar`, `wind`, `handDrawn` and `changeColor`.

`fxColor` is the colour shared by the effects, a vec3. A wrong type answers `bad_fx_color` and the sprite does not change.

The scene JSON omits `spriteFx` when there are no live effects, and `fxColor` when it is white or there are no effects. The result carries `spriteFx` and `fxColor`.

Limits of the sprite effects:

- They run in one pass with one texture.
- There is no lit sprite, UI mask, fog, colour ramp, overlay texture or colour-change mask.
- The outline and the shadow are drawn on the transparent texels of the quad.
- The tilemap does not use these effects.
- `shading` `multiply` still darkens: the effect comes out as a factor, not as a premultiplied colour.

## Tilemaps

`set_tilemap` configures the tilemap of a node. `name` is the path or the unique name of the node.

| Field | Values | Notes |
| --- | --- | --- |
| `textureFile` | path | The tile sheet. |
| `columns`, `rows` | integers | The grid of the tile sheet. |
| `tileSize` | number | The size of one cell. The tilemap has no pixels per unit. |
| `width`, `height` | 1 to 1024 each | The size of the map in cells, 262144 cells at most. |
| `sortingOrder` | integer, -100000 to 100000 | A value that is not an integer answers `bad_sorting_order`. |
| `cells` | list of integers | The whole map. See Cells. |
| `layers` | 1 to 8 | How many layers the map has. See Layers. |
| `layer` | 0 to `layers` - 1 | The layer that `cells`, `fill`, `setTiles`, `paintTerrain` and `read` of this call are of. 0, the bottom one, when left out. |
| `layerName`, `layerVisible` | string, bool | The name of that layer and whether it is drawn. See Layers. |
| `fill`, `setTiles`, `read` | lists | A part of the map. See A part of the map. |
| `terrains`, `paintTerrain`, `retile` | | Tiles that join by themselves. See Terrains. |
| `animations` | list | Tiles that change by themselves. See Animated tiles. |
| `collision`, `solid`, `oneWay`, `collisionDepth` | | What the map stops. See Collision. |
| `slopes` | list | The tiles that are slopes. See Slopes. |
| `crisp` | bool | See Drawing. |

A field that is left out does not change. A call that is refused changes nothing.

### Cells

- Cell (0, 0) is the bottom left corner of the node.
- -1 is an empty cell.
- Tile 0 is the top left cell of the PNG and is drawn with that corner up.
- Each side is held to 1 to 1024. If `width * height` is more than 262144 cells, the height is cut first and then the width.
- `width` and `height`, when given, change the size first and keep the corner that overlaps. New cells are -1.
- `cells` is a list of integers, row by row, with y = 0 in the bottom row. It must have the length of the resulting `width * height`. If it is not a list of integers of that length, the answer is `bad_cells` and the map does not change.

### Flipped and turned tiles

A tile can be laid another way in its cell. Add to its number:

| Add | The tile is |
| --- | --- |
| 268435456 | turned over from left to right |
| 536870912 | turned over from top to bottom |
| 1073741824 | turned over across its diagonal: its top right and bottom left corners change places |

The diagonal is applied first, then left to right, then top to bottom, as Tiled does. So a quarter turn clockwise is the tile + 1342177280, a half turn the tile + 805306368, and a quarter turn the other way the tile + 1610612736.

- `cells`, `fill`, `setTiles` and `read` take and give the whole number.
- `solid`, `oneWay`, `terrains` and `animations` name a tile by its number alone: a solid tile is solid however it is laid.
- In C++ the three are `Tilemap::kFlipX`, `kFlipY` and `kFlipDiagonal`; `Tilemap::tileOf(cell)` and `flipsOf(cell)` take a cell's number apart, and `Tilemap::turnedClockwise(cell)` turns it a quarter.

### Layers

A map has one layer or several (`layers`, 1 to 8): each is a grid of its own, drawn over the one before, all with the same sheet. A background, the ground and what stands on it can be one map.

- `layers` more than the map has adds empty layers over those there are. Fewer drops the upper ones with what they hold. Another value answers `bad_layers`.
- `layer` says which layer a call works on. One the map does not have answers `bad_layer`.
- A cell is solid when the tile of any of its layers is solid. It is a platform when none is solid and one is a platform.
- A terrain joins with the cells of its own layer.
- `layerName` names the layer that `layer` says, in 64 bytes at most. Nothing in the engine goes by a name: it is for whoever edits the map, and `findLayer(name)` gives a behaviour the layer's number. Another value answers `bad_layer_name`.
- `layerVisible` false leaves that layer undrawn, in the editor and in the game. Its tiles stop what they stop all the same, so a layer of solid tiles that is not drawn is the collision drawn by hand. Another value answers `bad_layer_visible`.
- The result has `layers` and `layerInfo`, a `{name, visible}` for each layer from the bottom one.
- The scene JSON keeps the layers over the first under `layers`, and has none for a map of one. A name and a layer that is not drawn are written only when there is one, as `layerName` and `layerHidden`: on the map for the first layer, in its entry of `layers` for another.

```json
{"name": "Level", "layers": 2, "layer": 1, "fill": [[4, 2, 3, 1, 12]]}
```

```json
{"name": "Level", "layer": 0, "layerName": "Collision", "layerVisible": false}
```

### A part of the map

A large map is edited a part at a time. These are applied after the size and `cells`, in this order:

| Field | Value | Notes |
| --- | --- | --- |
| `fill` | `[[x, y, width, height, tile], ...]` | Sets every cell of each rectangle that is inside the map. `tile` -1 empties them. A bad entry answers `bad_fill`. |
| `setTiles` | `[[x, y, tile], ...]` | Sets single cells. A cell outside the map answers `bad_set_tiles`. |
| `paintTerrain` | see Terrains | |
| `retile` | bool | see Terrains |

```json
{"name": "Level", "width": 200, "height": 40,
 "fill": [[0, 0, 200, 2, 1], [30, 2, 6, 1, 1]],
 "setTiles": [[12, 5, 7], [13, 5, 7]]}
```

`read` `[x, y, width, height]` gives back the tiles of a rectangle: the result has `tiles`, row by row from the bottom one, and `read`, the rectangle as cut to the map. A rectangle with no cell in the map, or with more than 4096, answers `bad_read`. With edits in the same call, it reads what they left.

### Terrains

A terrain is a set of tiles that join by themselves: painted with it, a cell takes the tile its neighbours of the same terrain call for, and the cells round it change to match. `terrains` replaces the map's list, 32 at most:

| Field | Notes |
| --- | --- |
| `name` | The name to paint with. |
| `firstTile` | The set's first tile on the sheet. Its tiles follow each other from there. |
| `tiles` | 16 (the default) or 47. |

- **16 tiles**: the four sides count. The tile is `firstTile + mask`, where the mask adds 1 for a neighbour above, 2 to the right, 4 below and 8 to the left. Tile `firstTile` stands alone and `firstTile + 15` is surrounded.
- **47 tiles**: the corners count too. The mask adds 1 above, 2 above right, 4 right, 8 below right, 16 below, 32 below left, 64 left and 128 above left, and a corner counts only when the two cells beside it do. The tiles are in the order of the masks that can come out, the smallest first:

  `0, 1, 4, 5, 7, 16, 17, 20, 21, 23, 28, 29, 31, 64, 65, 68, 69, 71, 80, 81, 84, 85, 87, 92, 93, 95, 112, 113, 116, 117, 119, 124, 125, 127, 193, 197, 199, 209, 213, 215, 221, 223, 241, 245, 247, 253, 255`

  So `firstTile` stands alone, `firstTile + 1` has a neighbour above only, and `firstTile + 46` is surrounded.
- A cell past the edge of the map counts as one of the terrain, so a terrain runs off the map with no border.
- A cell is of a terrain when its tile is one of the set's. Sets whose tiles overlap are told apart by their place in the list: the first one wins.

`paintTerrain` is a list of strokes, each `{"terrain": name, "rect": [x, y, width, height]}` or `{"terrain": name, "cells": [[x, y], ...]}`:

- A rectangle paints what of it is inside the map. A cell of `cells` outside the map answers `bad_paint_terrain`.
- `"terrain": ""` empties the cells and joins the terrain round them again.
- A name that is not in `terrains` answers `unknown_terrain`.

`retile` true works out again the tile of every cell that is of a terrain. Use it after `cells` or `fill` wrote the tiles of a terrain directly.

```json
{"name": "Level",
 "terrains": [{"name": "grass", "firstTile": 16, "tiles": 16}],
 "paintTerrain": [{"terrain": "grass", "rect": [0, 0, 40, 3]},
                  {"terrain": "", "cells": [[10, 2], [11, 2]]}]}
```

### Animated tiles

`animations` replaces the list of tiles that change by themselves, 64 at most:

| Field | Notes |
| --- | --- |
| `tile` | The tile that is animated. A tile has one animation. |
| `frames` | The tiles shown one after another, 1 to 32 of them. |
| `fps` | Frames a second, over 0. 6 when left out. |

Every cell that holds `tile` shows the frames in turn and starts over. The cell keeps its tile: `read` and collision see `tile`, never a frame. All the cells of a tile change together. A bad list answers `bad_animations`.

```json
{"name": "Level", "animations": [{"tile": 40, "frames": [40, 41, 42, 41], "fps": 5}]}
```

### Collision

`collision` `solid` makes the map stop bodies and characters. `none`, the default, leaves it only drawn.

| Field | Notes |
| --- | --- |
| `solid` | The tiles that are solid, as indices into the sheet. With an empty list, every tile is. |
| `oneWay` | The tiles that are platforms: solid from above only, jumped up through from below. They are never in the solid set. |
| `collisionDepth` | How thick the tiles are along the map's z. 0, the default, is one tile. |

Other values answer `bad_collision`, `bad_solid`, `bad_one_way` and `bad_collision_depth`.

- The scene keeps a Collider on the tilemap's node for the solid tiles, and a Collider on a child node `One way` for the platforms. Each is the tiles joined into as few boxes as cover them, and follows the map: a tile set or emptied while the game runs changes what stops, and a body that rested on it falls.
- The colliders are ordinary ones: `set_collider` on the node sets their layer, friction and restitution. Leave their shape alone.
- Do not put another collider or a character on the tilemap's node: the map's tiles then get no collider, and the log says so.
- The tiles are boxes in 3D, centred on the map's plane. Bodies and characters with `planar` on stay on that plane.
- The collider is as large as the map calls for, whatever its size: twelve triangles a box, past the 100 000 triangles of a mesh collider with a library mesh.
- A map of more than 4096 cells gives its boxes to the collider in pieces, one for each 64 by 64 cells it is drawn in. A box is not cut where two pieces meet: a floor is one box from end to end, and a body slides along it with nothing to catch on. A tile set or emptied makes again only the pieces whose boxes changed, so digging in a large map costs about the same wherever it is. A smaller map is one piece.

A behaviour that moves things without the physics world asks the map itself. Points are in the world, on the map's plane:

```cpp
mh::Tilemap* map = nullptr;
for (const auto& object : level->objects())
{
    map = object && object->asTilemap() ? object->asTilemap() : map;
}

// A box that slides along walls: first along x, then along y.
bool hitX = false;
bool hitY = false;
const mh::vector3 next = map->moveBox(node()->position(), 0.4f, 0.6f, velocity * dt, &hitX, &hitY);
node()->setPosition(next);
if (hitY && velocity.y < 0.f) { onGround = true; }
```

| Call | What it gives |
| --- | --- |
| `worldToCell(point, x, y)` | The cell a point is in. False outside the map. |
| `cellToWorld(x, y)` | The middle of a cell. |
| `solidAt(x, y)`, `oneWayAt(x, y)`, `solidTile(tile)`, `oneWayTile(tile)` | Whether a cell or a tile is solid, or a platform. False with `collision` `none`. |
| `slopeAt(x, y, shape)`, `slopeTile(tile)`, `setSlopes(list)`, `slopes()` | The slopes. `slopeAt` gives the solid part of a cell as the cell lays its tile: three or four corners going round anticlockwise, each from 0 to 1 across the cell and up it. |
| `boxOverlapsSolid(center, halfWidth, halfHeight)` | Whether a box touches a solid tile. |
| `moveBox(center, halfWidth, halfHeight, move, &hitX, &hitY)` | Moves a box and stops it at the solid tiles. A platform stops it only when it comes down onto it. See Slopes for a map that has them. |
| `setTile`, `fillTiles`, `paintTerrain`, `fillTerrain` | Change the map while the game runs. Each has a form that takes the layer first: `setTile(layer, x, y, tile)`. |
| `setLayerCount(count)`, `layerCount()`, `tileAt(layer, x, y)`, `layerCells(layer)`, `setLayerCells(layer, cells)` | The layers. |
| `setLayerName(layer, name)`, `layerName(layer)`, `findLayer(name)`, `setLayerVisible(layer, visible)`, `layerVisible(layer)` | A layer's name, the layer of a name (-1 for none), and whether a layer is drawn. |

### Slopes

`slopes` replaces the list of tiles that are slopes, 256 at most. A slope tile is solid under a straight line that goes from its left side to its right side:

| Field | Notes |
| --- | --- |
| `tile` | The tile. A tile has one slope. |
| `left`, `right` | How high the line is at the tile's left side and at its right side: 0 is the tile's bottom and 1 its top. 0 and 1 when left out. |
| `ceiling` | True: the tile is solid over the line and not under it. |

- `{"tile": 10, "left": 0, "right": 1}` rises to the right, one up for one across.
- `{"tile": 11, "left": 0, "right": 0.5}` and `{"tile": 12, "left": 0.5, "right": 1}`, side by side, rise one tile over two.
- `left` equal to `right` is a slab of that height.
- The heights are as the tile is on the sheet. A cell that lays the tile flipped or turned turns the slope with it: the rise above turned over from left to right falls to the right, and turned over from top to bottom it hangs from the ceiling. One drawing of a rise gives all four.
- A slope tile is neither solid nor a platform, whatever `solid` and `oneWay` say. In a cell of several layers a solid tile wins over a slope.
- A tile twice, a height outside 0 to 1 or a line that leaves nothing solid answers `bad_slopes`.

```json
{"name": "Level", "collision": "solid",
 "slopes": [{"tile": 10, "left": 0, "right": 1}, {"tile": 13, "left": 0, "right": 1, "ceiling": true}],
 "setTiles": [[6, 1, 10], [9, 1, 268435466]]}
```

With slopes listed, the Collider on the tilemap's node is the outline of everything solid, tiles and slopes together: one wall for each straight stretch of its edge, and no face between a slope and the tiles under it or beside it. A rise of many tiles is one face from its foot to its top, so a body or a character goes up it, onto the ground at its top and down again with nothing to catch on. Put solid tiles under a rise that climbs more than one tile.

`moveBox` meets a slope by the middle of the box, as platform games do:

- The middle of the box's foot rides the slope. The box's sides hang over the slope and over the tile the slope leads onto, so a narrow box sits best.
- Going across, the slope under the foot lifts the box, up ground no steeper than four up for one across. `hitX` is true where it cannot go on: at a slope's upright face (at the edge of its cell, or inside it for a slope laid across its diagonal), at a face steeper than that, and where a slope overhead leaves no room to pass under. It stops at the same place however fast it comes, a hair from an upright face.
- Coming down, it lands on the slope under the middle of its foot (`hitY`). Going up, the middle of its head stops at a slope overhead.
- A box that stood on the ground and is not moving up keeps to a slope that falls away under it, so it walks down a rise without leaving the ground and `hitY` is true at every step. It does not follow ground steeper than four up for one across.
- `boxOverlapsSolid` takes the box the same way.

### Painting in the editor

The person at the editor paints a map with the pointer: with the map's node selected, the Tilemap section of the Inspector has the sheet to take the brush tile from, how it is laid (Flip X, Flip Y, Diagonal, Turn), the layers, and "Paint in the viewport". Each layer has a mark for the one the brush paints, a box for whether it is drawn and its name: taking the box off an upper layer shows what is under it. With "Paint in the viewport" on:

- The left button paints the cell under the pointer, and goes on along a drag.
- Shift and a drag fills a rectangle.
- Ctrl empties in place of painting.
- Alt takes the tile under the pointer as the brush.
- "Paint with" chooses between the brush tile, emptying with the terrains joined, and a terrain.

It works best in the 2D view (View, 2D view). A drag is one step of Undo. An agent edits the same cells with `fill`, `setTiles` and `paintTerrain`.

The 2D view has a grid: View, 2D grid draws lines every "Grid size" units, and "2D grid of this size" in the Tilemap section sets that to the map's tile size. With View, Snap to the 2D grid, a node moved with the arrows keeps to the grid's lines and a prefab dropped on the viewport lands on them. `set_editor_view` has the same three as `grid`, `gridSize` and `snap`.

### Drawing

Order 0 keeps the order by distance to the camera. Another order draws like a sprite with that order.

A map of 4096 cells or fewer is a single draw with alpha blending. A larger one is drawn in parts of 64 by 64 cells: only the parts in view are drawn, and a part is made again only when one of its cells changes. The layers of a map are in the same draws, the lower ones under the upper ones; a layer that is not visible is left out of them.

`crisp` true samples the nearest pixel, with clamp and without mipmaps, on a separate GPU copy. `crisp` false keeps the filter with mipmaps. The UI atlas stays linear. A `crisp` that is not a bool answers `bad_crisp` and the map does not change.

The scene JSON omits `crisp` when it is false.

The result carries `width`, `height`, `tileSize`, `sortingOrder`, `crisp`, `cellCount`, `layers`, `layerInfo`, `collision`, `solid`, `oneWay`, `slopes`, `collisionDepth`, `terrains` and `animations`, without the list of cells. A call with `fill`, `setTiles` or `paintTerrain` adds `painted`, how many cells of the map they went over.

## Lines

`create_node(kind="line")` creates a ribbon that faces the camera and passes through a list of points.

The defaults are two local points from `(0,0,0)` to `(0,0,1)`, width 0.1, white, no loop, in local space. A line has at most 256 points.

`set_line` changes it:

| Field | Notes |
| --- | --- |
| `positions` | `[[x, y, z], ...]`. Replaces the list of points. |
| `width` | Sets both ends, in metres. |
| `startWidth`, `endWidth` | Set each end. |
| `color` | Sets both ends, `[r, g, b]` or `[r, g, b, a]`. |
| `startColor`, `endColor` | Set each end. |
| `loop` | Joins the last point to the first. |
| `useWorldSpace` | The points are in world space instead of the node's space. |

The errors are `no_line_on_node`, `bad_positions` and `bad_<field>` for a field of the wrong type.
