# Terrain

A terrain is a heightmap generated from seeded noise, with a Jolt `HeightField` collider and four albedo layers blended by height and slope. This file covers the C++ API, the layered texturing, the parameters and their JSON, and the limits.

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

### Editor and MCP

The editor's Create → Terrain and the Inspector's Regenerate button use the same `regenerate()` path. Both bind the catalog material `terrain_layered` (shader `gbuffer_terrain`) with the default texture paths `terrain/grass_albedo.png`, `terrain/dirt_albedo.png`, `terrain/rock_albedo.png` and `terrain/snow_albedo.png`, relative to the project folder. The engine ships no pictures for them: the project supplies those four files, or the terrain names other ones.

In the Inspector, a change to a generation parameter regenerates when the edit is committed (the drag ends or the combo changes). A change to a blend value calls `syncMaterial()` without rebuilding the mesh.

Through MCP, `set_terrain` sets the parameters of a node that already has a terrain. See `guide(topic="terrain-sprites-lines")`.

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
- **Weights.** Soft bands come from the local mesh height (`Position.y / maxHeight`) and from the slope (`1 - N·up`). Rock is boosted on steep slopes. The soft edge width is fixed at about 0.08.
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

## Parameters and JSON

A scene object of type `"terrain"` stores parameters only. It stores no heights. Loading the scene regenerates the terrain from its seed.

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

Saving writes `resolution`, `mapSize`, `maxHeight` and `noiseScale`, not the aliases.

**Resolution warning.** The collider needs at least 4 samples per side. A resolution of 4097 peaks at several gigabytes of memory (temporary buffers, mesh vertices and indices, and the height field) and takes long to regenerate. Prefer 513 or 1025 at most while authoring.

## How it is built

- **Noise.** FBM from the vendored `stb_perlin.h` (`stb_perlin_noise3`). The seed is applied as an offset of the noise domain over the full 32 bits, because the seed argument of `stb_perlin` holds only 8 bits.
- **Mesh.** A runtime `Mesh` owned by `mh::Terrain`. No `.mhmesh` file is written.
- **Collider.** `ColliderShape::HeightField`, from the same samples as the mesh. Jolt pads the sample count to a multiple of its block size, 2. The pad cells are set to no collision (`cNoCollisionValue`), so the strip past the mesh does not collide. Texturing does not change the collider.
- **Physics wires.** The debug overlay of the height field draws a world AABB and a sparse grid of samples, not the full triangle mesh.
- **Saving.** A save writes only the terrain object. The `GameObject` and the `HeightField` collider that the terrain manages are skipped, and are made again on load.
- **Vulkan.** The geometry push constants (`GeometryPushConstants`) carry the color, eight terrain floats, and metallic and roughness. Other `gbuffer*` shaders may use a smaller push block.

## Shadows

A directional light casts three texel-snapped orthographic cascades on the terrain, of 16 m, 64 m and 256 m, on the 2048 map. A spot light casts a shadow on it too. The shadow filter is the same for every visual style; see `guide(topic="rendering")`.

## Limits

The terrain does not have:

- Splat maps or a paint tool
- Sculpting
- Levels of detail or chunks
- Holes
- Streaming
- Erosion
- Per-layer normal maps
