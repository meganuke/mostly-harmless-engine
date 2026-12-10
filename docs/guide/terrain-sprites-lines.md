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

Changing any of the generation parameters regenerates the terrain.

The catalogue material is `terrain_layered`, with the shader `gbuffer_terrain` and four albedo textures: grass, dirt, rock and snow. The visual style chooses the shader variant when the terrain is drawn.

The editor also accepts the blend settings `worldTiling`, `heightDirtStart`, `heightRockStart`, `heightSnowStart`, `slopeStart`, `slopeFull` and `triplanarStrength` (blend by height, by slope, and world tiling). The Python schema of `set_terrain` does not declare them, so they cannot be passed through the MCP tool.

For the terrain system itself, see `docs/terrain.md`.

## Sprites

`set_sprite` changes the world sprite of a node. It is not the UI sprite widget (see `guide(topic="ui")`).

Its fields are `textureFile`, `color`, `size`, `billboard`, `shading`, `flipX`, `flipY`, the animation sheet (`columns`, `rows`, `startFrame`, `frameCount`, `fps`, `loop`, `playing`, `frame`), `sortingOrder`, `ySort`, `clips`, `clip`, `pixelsPerUnit`, `crisp`, `spriteFx` and `fxColor`.

A field that is left out does not change. An error answer leaves the sprite as it was.

`shading` is `alpha`, `additive`, `opaque` or `multiply`. Another name answers `bad_shading`.

### Frame order and flipping

Frame 0 of a world sprite, and frame 0 of a particle sheet, is the top left corner of the PNG. The top edge of the quad carries the small v of that row, the same as the UI.

`flipY` flips only that sprite. The UI does not change.

### Draw order

| Field | Values | Notes |
| --- | --- | --- |
| `sortingOrder` | integer, -100000 to 100000 | A higher value draws in front of the other sprites that have an order. A value that is not an integer answers `bad_sorting_order`. |
| `ySort` | bool | Inside the same order, a higher world Y draws behind. |

Order 0 with `ySort` off keeps the order by distance to the camera. An opaque sprite still follows the depth buffer.

### Named clips

`clips` replaces the named frame ranges of the sheet, for example idle and run. Each entry is `{name, startFrame, frameCount}`.

- The name is not empty, has at most 64 characters and is not repeated.
- There are at most 32 entries.
- `startFrame` is an integer from 0 to 4096.
- `frameCount` is an integer from 1 to 4096.

A list that breaks one of these rules answers `bad_clips` and the sprite does not change. An empty list removes the ranges.

`clip` is the name of the range to play. It copies that range to Start frame and Frame count, goes back to the first frame and starts playing.

- A name that is not in the list answers `bad_clip` and the sprite does not change.
- An empty `clip` removes the active name and leaves the range that is already playing.
- If the same call carries `clip` and `startFrame`, `clip` wins.

FPS and loop belong to the sprite and are shared by all ranges. The Animator still moves bones and transforms.

The result carries `clip` and `clips`.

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
| `width`, `height` | 1 to 256 each | The size of the map in cells. |
| `sortingOrder` | integer, -100000 to 100000 | A value that is not an integer answers `bad_sorting_order`. |
| `cells` | list of integers | See below. |
| `crisp` | bool | See below. |

A field that is left out does not change.

### Cells

- Cell (0, 0) is the bottom left corner of the node.
- -1 is an empty cell.
- Tile 0 is the top left cell of the PNG and is drawn with that corner up.
- If `width * height` is more than 4096 cells, the height is cut first and then the width.
- `width` and `height`, when given, change the size first and keep the corner that overlaps. New cells are -1.
- `cells` is a list of integers, row by row, with y = 0 in the bottom row. It must have the length of the resulting `width * height`. If it is not a list of integers of that length, the answer is `bad_cells` and the map does not change.

### Drawing

Order 0 keeps the order by distance to the camera. Another order draws like a sprite with that order.

The map is a single draw with alpha blending. It does not collide.

`crisp` true samples the nearest pixel, with clamp and without mipmaps, on a separate GPU copy. `crisp` false keeps the filter with mipmaps. The UI atlas stays linear. A `crisp` that is not a bool answers `bad_crisp` and the map does not change.

The scene JSON omits `crisp` when it is false.

The result carries `width`, `height`, `tileSize`, `sortingOrder`, `crisp` and `cellCount`, without the list of cells.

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
