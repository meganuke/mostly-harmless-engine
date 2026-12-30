# Rendering

How the engine draws a frame: the deferred passes, the limits on lights, shadows, light shafts, indirect light, fog, texture compression and texture samplers.

## Renderers

The editor always draws with OpenGL. The game draws with OpenGL, Vulkan or WebGPU; see `guide(topic="engine")` for where that is chosen. Unless a paragraph says otherwise, what this page describes is the same in the three.

## The frame

The frame is deferred:

1. **Geometry** writes albedo, world normal and depth.
2. **Lighting** accumulates the lights in HDR.
3. **Tonemap** writes to the swapchain.

## Lights and their limits

| Limit | Value |
|---|---|
| Lights per frame, OpenGL and Vulkan | 512 |
| Lights that get a shadow map | The first 16 that cast shadows. The rest light without a map. |
| Lights the reactive fog reads | The first 32 |
| Cluster grid | 16 × 9 screen zones by 24 depth slices |
| Cluster list entries per frame | 120000 in total; no limit per cluster |

The three backends light by clusters. The view is divided into the cluster grid, each cluster lists the lights that reach it, and one full-screen pass adds the lights of each pixel (`LightClusters.h`, `light_clusters.glsl`).

With the environment variable `MH_LIGHT_VOLUMES` set, OpenGL and Vulkan use a pass that draws one volume per light instead, which is useful for comparing.

## Indirect light

In the `disney` visual style, after the direct lights, a half-resolution pass adds indirect light: 4 rays a pixel, 12 steps, 12 m.

- A pass gives each pixel the mean of what its 4 rays hit. A ray that hits nothing on screen counts as black, so light from what the camera does not see is not gathered.
- The 4 rays of a pixel are 4 of 64 directions, in a pattern that repeats every 4x4 pixels of the pass. The apply step averages the 4x4 block around each pixel, keeping to texels at the pixel's depth.
- A ray hits a surface that is in front of it by less than 0.3 m plus three quarters of its step, and that faces it.
- The first bounce reads the direct HDR.
- Each following bounce, in the same frame, adds `albedo * (1 - metallic) * gathered` of the previous pass at the hit point.
- The apply step adds `albedo * weight * gathered` of the last bounce to the picture. In `disney` the weight is `1 - metallic`.
- A bounce is therefore about the albedo of the surfaces times the one before: grey walls of 0.5 give a half, a quarter, an eighth.
- The fixed sky reflection stays, and the screen-space reflection runs afterwards.

`visualStyleHasIndirect` is the switch in code; only `disney` returns true.

### Number of bounces

A scene names its number of bounces, from 0 to 4. 0 draws no indirect light. Scene Settings has the Indirect bounces control, and `set_scene_settings` takes `disney`, an object with `indirectBounces` (0 to 4; null clears it). A wrong type or a negative number answers `bad_disney` and writes nothing.

A scene that names none draws with `graphics.indirectBounces` of `project.json`, or with 2 without that key. No control and no MCP tool writes the project value.

A behaviour changes the scene's value with `Scene::setIndirectBounces` (a negative number clears it). `RenderSystem::setIndirectBounces` sets the project's value, which a scene that names its own does not use.

## Shadows

### Sun cascades

A directional light uses three orthographic cascades, snapped to the texel, in maps 0, 1 and 2 of its light: 16 m, 64 m and 256 m.

- Each cascade is centred ahead of the camera, at 0.6 of its half width along the view direction. So it reaches 12.8 m, 51 m and 205 m forwards, and covers less backwards.
- The outer edge of each map is blended with the next one.
- Beyond 256 m the sun casts no shadow.

### The shadow atlas

Every shadow map of the frame is a tile of one image of 8192 × 4096 (`ShadowAtlas.h`).

| Light | Tile size |
|---|---|
| Directional | 2048 per cascade |
| Spot | 2048, 1024 or 512, by the light's quality |
| Point | 1024, 512 or 256 for each of its six faces |

If the tiles do not fit, tiles are halved starting with the farthest lights, and the sun is the last to give way.

A map whose light and casters did not change is not drawn again. A skinned mesh puts its pose in the key (a hash of its bones). While the pose does not change, for example a character standing still or an animation stopped on one frame, the maps it is in are not drawn again; when it moves, they are.

### Shadow quality of the project

The global shadow quality belongs to the project: `graphics.shadowQuality` in `project.json`, set in Project Settings → Graphics → Shadow quality. No MCP tool changes it.

| Value | Atlas | What changes |
|---|---|---|
| `high` (default) | 8192 × 4096 (128 MB) | Three cascades. |
| `medium` | Half on each side (32 MB) | Every tile is halved too: a quarter of what is drawn, and slightly softer edges. |
| `low` | As `medium` | Two cascades, 16 m and 64 m, and the sun's shadow fades out about 50 m from the camera. |

### Filtering

The depth sampler compares in hardware with linear filtering: each tap compares the four texels around it and returns their weighted average, from 0 to 1.

| Filter of the light | Taps | Disc radius | Radius limit |
|---|---|---|---|
| Hard | 1 | | |
| Soft Low | 4 | 1.2 cm | 1.5 texels |
| Soft Medium | 8 | 2.4 cm | 3 texels |
| Soft High | 16 | 3.5 cm | 4.5 texels |

- The disc turns by a noise angle at each pixel, so a penumbra shows fine grain and not bands. With `taa` that grain is averaged out.
- The radius of the disc is a length in metres. So the penumbra measures the same in the 16 m cascade and in the 64 m one, about 4 to 6 cm in High. The 256 m cascade cannot resolve it and stays at one texel, about 12 cm.
- A spot light uses the same disc.
- The disc is the same in `default`, `disney`, `toon`, `comic`, `comic_no_normal` and `watercolor_comic`: the visual style only paints the 0 to 1 value.

### Sun penumbra

The directional light that writes the shadow mask, in Soft and High, does not use the fixed disc but PCSS: the penumbra grows with the distance to what casts the shadow, from one texel at the contact to 12.5 cm at most, in the 16 m and 64 m cascades.

How much it grows is set by the size of the sun in the sky, the light's `angularDiameter`: degrees of diameter, 0 to 20, default 2, which is 1.75 cm of radius per metre. The real sun measures 0.53. Set it with `set_light` and `angularDiameter`, or with Angular Diameter in the inspector. 0 leaves the minimum penumbra.

### Bias

The shadow of a directional light and of a spot light stores the depth of the raster. The pass does not cull faces, is a separate shader and does not write `gl_FragDepth`.

- The raster bias is slope 4 and constant 2.5: polygon offset in OpenGL, depth bias in Vulkan and WebGPU.
- The comparison bias is a length in metres taken from the texel of the map at the point that receives the shadow: one texel towards the light, plus the radius of the filter and one texel along the normal when the surface turns away from the light.
- In a spot light that texel grows with the distance to the light, so the shadow does not detach or disappear far from it.

### Point lights

A point light uses another shader (`cube_shadow.glsl`) and stores the radial distance, so the bias above does not apply to it.

- Its bias follows the slope: the point moves one and a half texels of the face towards the light, and as much again along the normal as the surface turns away from the light.
- Its six faces are six tiles of the atlas, drawn with 92 degrees so that a tap on the edge of a face reads its own tile.
- The faces use the same comparison sampler, so each tap compares four texels.
- In Soft its taps are a disc of 4 (Low and Medium) or 8 (High) that turns with the pixel. Each tap compares against the depth that the plane of the surface itself has in its direction, so a wall that the light grazes is not darkened.

## Light shafts

The sun's light shafts belong to the scene. Set them with `set_scene_settings` (or `set_environment`) and `lightShafts`, an object with these keys:

| Key | Range | Default | Meaning |
|---|---|---|---|
| `enabled` | bool | | Turns the shafts on. |
| `intensity` | 0 to 16 | 1 | |
| `density` | 0 to 1, per metre | 0.004 | |
| `distance` | 1 to 500 m | 50 | |
| `anisotropy` | 0 to 0.95 | 0.5 | How much brighter the air is when looking towards the sun. |

A wrong type answers `bad_light_shafts` and writes nothing. In the editor the controls are in Scene Settings, Light shafts.

- The shafts come from the sun's shadow maps: between trees, under the edge of a roof or through a window, even when the sun is not on screen.
- The sun that makes them is the first directional light that casts shadows. Without a shadow it makes none.
- Height fog shapes the air, and any fog covers the shafts behind it.
- They show best with a low sun, looking towards it. With a high sun behind the camera they are barely visible.

A point or a spot light lights the air too when its own `shafts` is over 0 (`set_light`, 0 to 16, 0 by default): a torch gets a glow round it, and a spot a cone of light.

- The scene's light shafts have to be on. The light uses their `density`, `distance` and `anisotropy`, and their `intensity` multiplies its `shafts`.
- A light that casts a shadow lights the air in beams, cut by what stands in its light. One that casts none lights the air all round it.
- The six nearest such lights of a frame light the air; the rest do not.

## Fog

A scene can have fog (`globalLighting.fog`, off by default): what is far away fades into a colour.

`set_scene_settings` and `set_environment` set it with `fog`, an object with any of `enabled`, `mode`, `color`, `skyColor`, `density`, `start`, `end`, `height`, `heightFalloff`, `maxOpacity`, `sunGlow`, `sunGlowFocus`, `shadow` and `lightGlow`. They also read the flat keys `fogEnabled`, `fogColor` and `fogDensity`. A wrong type answers `bad_fog` and writes nothing. The answer holds the whole fog. In the editor, Scene Settings has the Fog section.

### Modes

| `mode` | Behaviour |
|---|---|
| `height` (default) | Density `density` at the height `height`, thinning upwards by `heightFalloff` (per metre; 0 keeps it the same at every height), with no fog closer than `start` metres. It reaches the background too, so the horizon is hazy and the sky overhead stays clear. |
| `linear`, `exponential`, `exponentialSquared` | Fog by distance. `linear` has none before `start` and all of it at `end`, `exponential` covers `1 - e^(-density d)` and `exponentialSquared` covers `1 - e^(-(density d)^2)`. They measure the depth `d` along the view and leave the background without fog. Give a colour authored in gamma space converted to linear. |

### Colour

- With `skyColor` (the default) and the scene's sky on, the fog takes the colour of the sky in each direction, multiplied by `color`: the blurred sky image or the three sky colours.
- Below the horizon it takes the sky at the horizon of that heading, because the sky lights the fog and the ground does not.
- Without a sky, the fog is `color` alone.
- `sunGlow` brightens the fog towards the first directional light.
- `maxOpacity` limits how much the fog covers.

### Shadow

`shadow` (0 to 1, 0 by default) takes the fog's light away where that light does not reach, so the fog inside a building is not as bright as the fog outside:

- The sun's glow goes where the sun is hidden. The first directional light has to cast a shadow.
- The rest of the colour goes where the sky is blocked. The scene's sky has to be on with its `occlusion`.
- It reaches as far from the camera as the light shafts' `distance` (50 m by default), whether the light shafts are on or off. Past it the fog has its whole colour.
- The fog over a transparent material, a particle or water takes the shade too: as much of the shade of everything behind that pixel as the fog in front of the draw is of the fog there. So water inside a building is as dark as the floor beside it. A draw in the shade with a long stretch of lit fog behind it takes less shade than it should.

### Lamps in the fog

`lightGlow` (0 to 8, 0 by default) makes the fog take the light of the point and spot lights round them: a torch in the fog has a glow about it, and what stands between the torch and the fog leaves its shade in it. At 1 a fog thick enough to hide what is behind it is a quarter as bright, right by a lamp, as a white wall facing the lamp there; more makes the glow stronger.

- It follows the fog's own density, so it thins with the height as a height fog does. A light's own `shafts` lights the air instead, and needs the scene's light shafts on; `lightGlow` needs neither.
- A light that casts a shadow lights the fog in beams, cut by what stands in its light. One that casts none lights the fog all round it.
- Six lights of a frame light the fog: the nearest that light the air with their own `shafts`, and then the nearest of the others. The rest do not, so turning `lightGlow` on takes no light's shafts away.
- A lamp's glow shows against the background too, in every mode: the modes that leave the background clear of the fog's colour do not cut the glow at the edge of a wall.
- It reaches as far from the camera as the light shafts' `distance`, and shows over transparent materials, particles and water as the shade does.
- With `shadow` at 1 inside a building the fog is dark, and `lightGlow` puts the lamps' light back in it.

```json
{"fog": {"enabled": true, "density": 0.03, "shadow": 1, "lightGlow": 1.5}}
```

### What it covers

Fog covers surfaces, the background, transparent materials, particles, water and sprites, in OpenGL, Vulkan and WebGPU.

It does not cover distortion particles (they already show the fogged image behind them), reactive fog volumes, or the UI.

## Texture compression

With `graphics.textureCompression` set to `bc7` in `project.json`, the editor writes a BC7 copy beside each texture that a material names, and the game loads the copy instead of the image. The copy uses a quarter of the video memory.

| Copy | Used for |
|---|---|
| `<file>.bc7s.dds` | Colour |
| `<file>.bc7l.dds` | Data |

With `graphics.normalMapCompression` set to `bc5` as well (Project Settings, "Normal maps as BC5"), the copy of a normal map is made of BC5 blocks: the map's x and y alone, each with its own eight values in a block, where the BC7 copy has sixteen colours on one line for all its channels. A normal map with fine grain keeps its detail: the normals of a grainy map come back some two degrees off, against some nine.

- It is off by default, and costs nothing: the copy is the same size on disk and in video memory.
- The file keeps its name, `<file>.bc7l.dds`; what it holds is in its header.
- It is for an image that only the `normal` slot of materials names. One that a `metallic` or `roughness` slot names too stays BC7.
- A copy already made is made again, in the kind the project asks for, by the next Build Game or Play while its image is still in the project. For one whose image was removed, use `Restore images from Source` first.
- The shaders work out a normal's z from its x and y for every normal map, so a material needs no change.

- Do not name those copies in any JSON and do not delete them by hand. Materials keep naming the `.png`, and the engine reads the copy.
- After compressing, the editor deletes the image from the project if no JSON names it outside a material. An image that a sprite or a UI atlas also uses stays.
- The image does not need an original in `Source` to be deleted. If `project.json` does not record the original, or that file does not exist, the image is deleted all the same and only the compressed copy remains.
- `Restore images from Source` in Project Settings, or `Editor.exe --restore-textures <project>`, generates again the images that do have an original.
- If the image is still there and changes, the game goes back to the image until Build Game or Play makes the copy again.
- Sprites, tilemaps and particles are not compressed.
- UI atlases stay images unless `graphics.compressedUiSheets` is `true` in `project.json` (Project Settings, "UI sheets from compressed copies"). With it the game loads `<atlas image>.bc7s.dds` in place of the image when that copy was made from the image, or the image is gone. The editor writes such a copy only for an image that a material uses too; another tool can write the others. Only its first level is used, and the editor always shows the image.
- A sheet's sprites are measured in the image's pixels whatever the size of the copy: the copy records the size of its image. For a copy that does not, the image is asked, and with the image gone the copy's own size is taken.
- Materials that name one picture share one texture. Two files with the same picture share it too when their compressed copies are what loads: each copy records the size and the hash of the image it was made from.
- A copy may be smaller than its image. A tool can drop the first levels of a copy and keep the record of the image: the editor takes it as up to date.
- The editor and the web build read the copy of an image that is no longer there.

### Textures for each platform

The project is kept one way, images or compressed copies, and that is what Play shows. A package can differ, and it is in the package that it does: the project's files are not changed.

| Key in `project.json` | Values | Meaning |
|---|---|---|
| `graphics.maxTextureSize` | 0, or 16 to 16384 | The longest side in pixels of a material texture in a package. 0, and a missing key, is no limit. |
| `graphics.platforms.<platform>.textureCompression` | `none`, `bc7` | What a package for that platform carries: the images, or the compressed copies. Missing: as the project. |
| `graphics.platforms.<platform>.maxTextureSize` | 0, or 16 to 16384 | The limit for that platform alone. Missing: the project's. |

The platforms are `windows`, `mac`, `linux` and `web`. Project Settings → Graphics has them under "For each platform", for the computer the editor runs on and for the web, and `set_build_settings` writes them. A platform has a renderer, a window size and quality settings of its own in the same block: `guide(topic="build")`, "Graphics for each platform".

- `none` for a platform, in a project kept as `bc7`: each compressed copy in the package gives way to its image. An image that has an original in `Source` is cooked again from it, as `Restore images from Source` does, when that gives the image the copy was made from; one that has no original, or whose image was changed after it was brought in, is decoded from the copy, so the package shows what Play shows.
- `bc7` for a platform, in a project that is not compressed: the textures are compressed in the package at each build, which takes as long as compressing the project does.
- A texture over the limit is halved until it fits: a compressed copy loses its first levels, and an image is written again smaller when it is a PNG. An image of another format stays as it is.
- Only the textures of materials are touched, and of those only the ones nothing else names: an image that a sprite, a tile map, a particle emitter or the UI names too is measured in pixels by them, and stays as it is. So does one the game's code names, by its path or by the id of a texture of the library, in a string of the sources under `Behaviours`.
- A limit is a whole number of pixels; `2048.0` is read as `2048`, and one that cannot be read is no limit.
- The web player cannot sample a compressed copy: it decodes each one whole when it loads, four bytes a texel. So for the web the limit is what lowers both the download and the memory. With `none` the page downloads PNG images, which are exact and usually larger than the copies; with the copies it downloads less and shows what BC7 kept.
- The game reads the platform's own `textureCompression` when it starts, so an image that is in the package together with its copy is loaded as the platform says.

## Samplers

| Use | Sampler |
|---|---|
| World textures | Anisotropic filtering, at most 16. |
| UI | Isotropic, clamp, linear, no mipmaps. |
| Sprite or tilemap with `crisp` | Nearest pixel, clamp, no mipmaps, in a separate GPU copy. |

- The nearest filter of a `crisp` sprite is kept when the sprite drops to half resolution.
- A mesh that uses the same file as a `crisp` sprite keeps its mipmaps.
- The UI atlas does not switch to nearest.

## Vulkan material descriptors

If the pool of material descriptors fills up, Vulkan opens another pool of the same size. Old sets are freed in the pool where they were created, and a new material keeps drawing.
