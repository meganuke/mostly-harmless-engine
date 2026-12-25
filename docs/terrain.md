# Terrain

A terrain is a heightmap generated from seeded noise, with a Jolt `HeightField` collider and four albedo layers blended by height and slope. The ground can be sculpted and the layers painted over what is generated. This file covers the C++ API, the layered texturing, sculpting and painting, the parameters and their JSON, and the limits.

## Runtime API

```cpp
#include "MostlyHarmless/Terrain.h"

mh::Node* node = mh::GenerateTerrain(
    scene,
    parent,              // or nullptr: the scene root
    /*mapSize*/ 64.f,
    /*maxHeight*/ 8.f,
    /*noiseScale*/ 4.f,  // noise units across the map
    /*heightmapResolution*/ 257,
    material,            // may be nullptr: the layered default (gbuffer_terrain)
    /*seed*/ 42u);
```

`GenerateTerrain` does the following:

1. Creates a node under `parent`.
2. Positions it at `(-mapSize/2, 0, -mapSize/2)`, so the terrain is centred on the parent.
3. Sets its layer to `Environment`.
4. Calls `Terrain::regenerate()`.

It returns the created node, or null on failure.

An optional last argument, `layerAlbedoFiles`, is four project-relative paths (grass, dirt, rock, snow). A null entry keeps the engine default for that layer.

### The `Terrain` object

`mh::Terrain` is a `NodeObject`. Each parameter in the table below has a setter and a getter (`setMapSize` / `mapSize`, `setSeed` / `seed`, and so on).

| Call | What it does |
| --- | --- |
| `regenerate()` | Rebuilds heights, then the mesh, then the `HeightField` collider, and makes sure a `GameObject` is on the same node. |
| `syncMaterial()` | Writes the layer textures and the blend values onto the material instance of this terrain. It does not rebuild the mesh. |
| `heightAt(x, z, height)` | Gives the ground height at a point in the terrain's own space (`x` and `z` in metres from its node), interpolated between the samples around it. Returns false outside the terrain or before `regenerate` has built it. |
| `setLayerAlbedoId(index, file)` / `setLayerAlbedo(index, texture)` | Sets one of the four layer textures, by file or by `Texture*`. |
| `ensureDefaultLayerIds()` | Fills empty layer file ids with the defaults in `Content/terrain`. |
| `resolveLayerTextures(scene)` | Resolves the layer `Texture*` from the scene's file cache (sRGB). |
| `mesh()` | The runtime mesh the terrain owns. |
| `sculpt(mode, x, z, radius, amount, falloff, target)` | One touch of a sculpting brush. See Sculpting and painting. |
| `paint(layer, x, z, radius, opacity, falloff)` | One touch of a brush that lays a layer, or takes paint away. |
| `rebuildCollider()` | Makes the collider again from the sculpted ground. `colliderStale()` says whether it is behind. |
| `sculptAt(x, z, offset)` / `paintAt(x, z, weights, amount)` | What was done to the sample nearest a place. |
| `sculpted()` / `painted()` / `clearSculpt()` / `clearPaint()` | Whether there are edits, and taking them away. |
| `rayHit(origin, direction, maxDistance, out)` | Where a ray first meets the ground, in the terrain's own space. |

### Editor and MCP

The editor's Create → Terrain and the Inspector's Regenerate button use the same `regenerate()` path. Both bind the catalog material `terrain_layered` (shader `gbuffer_terrain`) with the default texture paths `terrain/grass_albedo.png`, `terrain/dirt_albedo.png`, `terrain/rock_albedo.png` and `terrain/snow_albedo.png`, relative to the project folder. The engine ships no pictures for them: the project supplies those four files, or the terrain names other ones.

In the Inspector, a change to a generation parameter regenerates when the edit is committed (the drag ends or the combo changes). A change to a blend value calls `syncMaterial()` without rebuilding the mesh.

In the Terrain section of the Inspector, "Brush in the viewport" makes the left button work on the ground of the selected terrain: raise, lower, smooth, flatten to the height the stroke began at, paint a layer, or take paint away, with a radius, a strength and a falloff. Ctrl turns a brush into its opposite. The brush is drawn on the ground as two rings, its rim and the part that has its whole strength. A stroke is one step of the history, and the collider is made again when it ends. "Clear sculpting" and "Clear paint" take all of either away.

Through MCP, `set_terrain` sets the parameters of a node that already has a terrain, and sculpts and paints it with lists of touches. See `guide(topic="terrain-sprites-lines")`.

## Layered texturing

The catalog material stays on `gbuffer_terrain`. At draw time the visual style selects one of these shaders:

- `gbuffer_terrain`
- `gbuffer_terrain_disney`
- `gbuffer_terrain_toon`
- `gbuffer_terrain_comic`
- `gbuffer_terrain_comic_nonormal`
- `gbuffer_terrain_watercolor`

Each one blends four tiled albedo layers by height and slope, then writes the g-buffer channels that the style's lighting pass reads. These shaders are not in the New Material list.

### Layer slots

The four layers travel in the material's texture slots. Three of those slots are reused to carry an albedo.

| Material slot | Default | Role |
| --- | --- | --- |
| `albedo` | grass | Low elevations |
| `normal` | dirt | Mid elevations |
| `metallicMap` | rock | High or steep ground |
| `roughnessMap` | snow | Peaks |

### How the layers blend

- **UV.** The layers tile in world XZ (`worldTiling`, default 0.2). On steep slopes a triplanar blend (XZ against YZ and XY, by `abs(N)`) reduces stretching.
- **Weights.** Soft bands come from the local mesh height (`Position.y / maxHeight`) and from the slope (`1 - N·up`). Rock is boosted on steep slopes. The soft edge width is fixed at about 0.08. `maxHeight` is the height the noise reaches, so a terrain with `maxHeight` 0 has no blend by height: its ground is the first layer, and rock where it is steep, however it was sculpted.
- **Normals.** The normal is geometric. There are no per-layer normal maps.

### Where the settings live

The terrain owns the layer file ids and the blend values. `syncMaterial()` writes them onto a material instance that belongs to that terrain's `GameObject`. The catalog material `terrain_layered` stays a shared template and is never changed.

### Style variants

Each style variant packs the material scalars the way that style's mesh shader packs its maps:

| Variant | Writes |
| --- | --- |
| Default | Albedo, with `albedo.a = 0` and `normal.a = 1`. It ignores metallic and roughness. |
| Disney | Metallic and roughness |
| Toon | Specular and `1 - rim` |
| Comic | Specular and ink |
| Watercolor | The key of the object (a number the renderer gives each object, so each one wavers by itself) and outline |

The stylized look stays in the lighting pass. The layer slots stay albedos in every variant.

## Sculpting and painting

The generated ground is a start. Over it a terrain keeps two edits, a value for each sample of its grid:

- **Sculpted heights**, in metres, added to the noise's. `regenerate()` makes the noise again and adds them, so a change of `seed` or `maxHeight` moves the hills under what was sculpted.
- **Paint**: how much of the sample is painted, and the share of each of the four layers in that paint. It goes over the blend by height and slope, a sample painted in full showing the paint alone.

Both are made a touch of a brush at a time, at a place of the terrain's own space, as `heightAt` takes it:

```cpp
// Up to 2 m higher within 8 m, fading over the outer half of the radius.
terrain->sculpt(mh::TerrainSculpt::Raise, x, z, 8.f, 2.f, 0.5f);
// Rock, a full coat.
terrain->paint(2, x, z, 6.f, 1.f, 0.5f);
// After a stroke: what stands on the ground stands on the new one.
terrain->rebuildCollider();
```

- `radius` is in metres. `falloff`, 0 to 1, is the share of the radius the brush fades over, from its rim inward: 0 is a hard rim, 1 fades from the middle.
- `TerrainSculpt::Raise` and `Lower` move the ground by `amount` metres at the brush's middle. `Smooth` takes each sample `amount` (0 to 1) of the way to the mean of the ground round it. `Flatten` takes it `amount` of the way to the height `target`.
- `paint` lays layer 0 (grass), 1 (dirt), 2 (rock) or 3 (snow) over what is there as one coat over another, `opacity` (0 to 1) of it at the brush's middle. A layer below 0 takes paint away instead. The paint is kept finer than a touch is strong, so a weak brush adds up over its touches, and taking paint away ends with none: `painted()` is then false.
- Both answer false before `regenerate()` has built the terrain, when the brush touches no sample, and for a place, a radius or an amount that is no number.
- The mesh shows a touch at once: its vertices are made again and sent to the GPU, which on a grid of 257 samples a side takes a little over a millisecond. For many touches in a row, call `beginTouches()` before them and `endTouches()` after: the mesh is then made once, at the end.
- The collider is made again by `rebuildCollider()`, about 6 ms on that grid, so call it when a stroke ends, or after each touch for ground that things stand on meanwhile. It wakes the bodies asleep where the ground moved, so what lay there comes to lie on the new ground.
- A touch that moves the ground leaves the mesh without the coarse form it is drawn with from far away until `rebuildCollider()`. A touch of paint keeps it.
- A change of `resolution` brings both edits to the new grid, each new sample taking its value from the four old ones round it.

In the mesh the paint is the vertex colour: red, green and blue are each 1 less how much of the vertex the first, second and third layer has, and alpha is 1 less how much of the vertex is painted; the fourth layer has the rest. A vertex nobody painted is white with alpha 1, and the terrain shaders leave their blend as it is there; half way between it and a painted vertex there is half of the same paint. With alpha 1 nothing is painted whatever the colour, so a mesh that is not a terrain's and has colours of its own in its vertices is drawn by a terrain material as one without them: by its height and its slope.

The paint is drawn by a terrain material. Under any other material, which would take the vertex colour for a tint, the vertices stay white: the paint is kept, saved with the scene, and shows again when the terrain has a terrain material.

## Parameters and JSON

A scene object of type `"terrain"` stores parameters and, for a terrain that was sculpted or painted, those edits. It stores no other heights. Loading the scene regenerates the terrain from its seed and puts the edits over it.

| Field | Default | Notes |
| --- | --- | --- |
| `resolution` | 257 | Samples per side, clamped to 4..4097. `heightmapResolution` is read as an alias. See the warning below. |
| `mapSize` | 64 | Size in XZ, in metres. `worldSize` is read as an alias. |
| `maxHeight` | 8 | Heights are FBM in [0, 1] times `maxHeight`. `heightScale` is read as an alias. |
| `seed` | 1 | |
| `noiseScale` | 4 | Noise units across the map. A larger value gives more hills. When `noiseScale` is absent and `frequency` is present, `frequency` is taken as world-space and converted as `frequency * mapSize`. |
| `octaves` | 4 | FBM octaves |
| `lacunarity` | 2 | FBM lacunarity |
| `gain` | 0.5 | FBM gain |
| `uvTiles` | 8 | Mesh UVs. The layered shaders use world XZ instead. |
| `worldTiling` | 0.2 | World-XZ albedo repeat |
| `heightDirtStart` | 0.30 | Height (0..1) where dirt starts |
| `heightRockStart` | 0.55 | Height (0..1) where rock starts |
| `heightSnowStart` | 0.80 | Height (0..1) where snow starts |
| `slopeStart` | 0.35 | Slope where the rock boost starts |
| `slopeFull` | 0.70 | Slope where the rock boost is full |
| `triplanarStrength` | 0.85 | Triplanar mix, on steep ground only |
| `layerAlbedo` | grass, dirt, rock, snow | Array of four paths, relative to the project's content. The keys `layerAlbedo0`..`layerAlbedo3` are read when the array is absent. |
| `material` | `terrain_layered` | Catalog id |
| `layer` | `Environment` | |
| `editResolution` | absent | The grid `sculpt` and `paint` were made on, samples per side. Written with either. |
| `sculpt`, `sculptScale` | absent | The sculpted heights as text: sixteen bits a sample, in runs, in base64; and the metres one step of them is. Written when the ground was sculpted. |
| `paint` | absent | The paint as text: four bytes a sample, in runs, in base64. Written when something is painted. |

Saving writes `resolution`, `mapSize`, `maxHeight` and `noiseScale`, not the aliases.

**Resolution warning.** The collider needs at least 4 samples per side. A resolution of 4097 peaks at several gigabytes of memory (temporary buffers, mesh vertices and indices, and the height field) and takes long to regenerate. Prefer 513 or 1025 at most while authoring.

## How it is built

- **Noise.** FBM from the vendored `stb_perlin.h` (`stb_perlin_noise3`). The seed is applied as an offset of the noise domain over the full 32 bits, because the seed argument of `stb_perlin` holds only 8 bits.
- **Mesh.** A runtime `Mesh` owned by `mh::Terrain`. No `.mhmesh` file is written.
- **Collider.** `ColliderShape::HeightField`, from the same samples as the mesh. Jolt pads the sample count to a multiple of its block size, 2. The pad cells are set to no collision (`cNoCollisionValue`), so the strip past the mesh does not collide. Texturing does not change the collider.
- **Physics wires.** The debug overlay of the height field draws a world AABB and a sparse grid of samples, not the full triangle mesh.
- **Saving.** A save writes only the terrain object. The `GameObject` and the `HeightField` collider that the terrain manages are skipped, and are made again on load.
- **Edits.** The heights the noise gave at the last `regenerate`, the sculpted heights and the paint are kept behind a pointer (`Terrain::Edits`). The paint is four numbers a sample, how much of it each layer has; the scene file's four bytes are made from them when it is saved. A touch changes the edits and makes the mesh's vertices again, with the normals and the paint in the vertex colour (`refreshMesh`); the triangles stay. A touch that moves the ground gives the mesh new vertices (`Mesh::setVertices`), one that paints gives it the same vertices with other colours (`Mesh::updateVertices`, which keeps the coarse form). `rebuildCollider` hands the height field the noise's heights plus the sculpted ones, and wakes the bodies in the box of the ground that moved since the collider was last made (`PhysicsWorld::wakeBodiesInBox`). The text the scene file has for the edits is kept until they change, because the editor reads the scene every frame for its history.
- **The brush's ray.** `rayHit` walks only the part of the ray that is over the terrain and between its lowest and highest ground, in a counted number of steps, so a ray of any length ends.
- **Paint in the shaders.** Every terrain vertex shader passes the vertex colour on, and `terrain_blend.glsl` (and the browser's `gbuffer_terrain_view.frag`) mixes the painted shares into the weights the height and the slope gave. The Vulkan pipelines of the terrain shaders take the colour attribute for it, and the WebGPU terrain pipeline reads it from the vertex.
- **Vulkan.** The geometry push constants (`GeometryPushConstants`) carry the color, eight terrain floats, and metallic and roughness. Other `gbuffer*` shaders may use a smaller push block.

## Shadows

A directional light casts three texel-snapped orthographic cascades on the terrain, of 16 m, 64 m and 256 m, on the 2048 map. A spot light casts a shadow on it too. The shadow filter is the same for every visual style; see `guide(topic="rendering")`.

## Limits

The terrain does not have:

- Paint finer than its grid of samples, or more than its four layers
- Levels of detail or chunks
- Holes
- Streaming
- Erosion
- Per-layer normal maps
