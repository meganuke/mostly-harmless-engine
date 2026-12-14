# Visual style

This topic covers how to change the look of a scene: the visual styles and the options of each one, the colour grade, the sky and background, the per-mesh visual effects, and the MCP tools that set them.

## Where the style lives

- The style belongs to the scene. It is stored in the scene file as `visualStyle`, and the game draws each scene with its own style.
- `project.json` has no style. To change the whole project, repeat this for every scene: `load_scene`, `set_visual_style`, `save_scene`.
- In the editor, Scene Settings → Visual style chooses the style and shows that style's options below it.

## Change the style of a scene

1. Call `ping` and `get_scene_state`. Note the current `visualStyle`.
2. Call `set_visual_style` with one of the style ids below.
3. Set the style's own options with `set_scene_settings` (see "Options per style").
4. Call `capture_viewport` with a path that ends in `.png`, after `set_visual_style` has returned, to see the frame. A relative path stays inside the project. The image has no panels and no gizmos.
5. Call `save_scene` if the user wants the scene file up to date. The command leaves the scene dirty.

### Style ids

| Id | What it draws |
| --- | --- |
| `default` | The standard lit look. |
| `disney` | The Disney look, with skin scattering, indirect light bounces and screen reflections. |
| `toon` | Banded toon lighting. |
| `comic` | Ink lines and a hard two-tone shade. |
| `comic_no_normal` | The comic look for materials without a normal map. |
| `watercolor_comic` | Watercolour on a sheet of paper, with ink lines and pencil hatching. |
| `soft_toon` | Drawn characters on a stage with normal lighting. It uses the `toon` materials (`gbuffer_toon`). |
| `pencil_comic` | A pencil drawing filled with opaque paint, like the painted background of an animated film: a thin dark line, flat tones with a brushed border, colour up to the edge of the picture and no sheet of paper. It uses the materials and shaders of `watercolor_comic`. |

An unknown id returns `style_invalid`. It does not fall back to `default`. Do not invent another name.

### What `set_visual_style` changes

- It changes the open scene and the renderer. It does not touch `project.json` or the other scenes.
- A new scene (`new_scene`) starts with the style of the scene that was open. Opening a scene shows the style stored in its file.
- It does not modify materials. The shader stored in each material stays the same, in the library and in the scene.
- Materials belong to the project and every scene shares them, so one material can appear in scenes of different styles with the same shader.
- A material created afterwards (`create_material` without `shader`) or imported afterwards takes the surface shader of the open scene's style. The same holds for the cutout shader when `cutout` is turned on.
- The tool refuses while prefab edit is open.

### How a style draws

The lighting of the whole frame follows the style: `deferred_light`, `lighting_disney`, `lighting_toon`, `lighting_comic`, `lighting_watercolor` or `lighting_soft_toon`.

- The terrain draws with the terrain variant of the style. Its catalog material is still `gbuffer_terrain`.
- In `watercolor_comic` and `pencil_comic`, opaque meshes draw with `gbuffer_watercolor`, also when the material stores a cutout shader.
- In `default`, `disney`, `toon`, `comic`, `comic_no_normal` and `soft_toon`, each opaque mesh keeps the surface shader stored in its material.
- Fresnel lives on the mesh. The material stores the surface shader, and the rim is an extra pass with the fresnel colour and intensity of that mesh.
- `gbuffer_skin` still asks for that shader. Its program source is that of `gbuffer_disney`.
- In `disney`, after the light come the skin scattering (only on `gbuffer_skin` meshes), the indirect light (0 to 4 bounces, `indirectBounces`) and the screen reflection, with the scene fog on top of everything. This works on OpenGL, Vulkan and WebGPU, and in the web build.

## The look of one material

When the request is the look of a single material, and it must stay that way, use `set_material_shader`, not the scene style. It sets the shader of a library material that already exists and saves `project.json`.

`shader` is a shader id or a style id. A style id selects the base shader of that style:

| Style id | Shader stored |
| --- | --- |
| `default` | `gbuffer` |
| `disney` | `gbuffer_disney` |
| `toon` | `gbuffer_toon` |
| `comic` | `gbuffer_comic` |
| `comic_no_normal` | `gbuffer_comic_nonormal` |
| `watercolor_comic` | `gbuffer_watercolor` |
| `soft_toon` | `gbuffer_toon` |
| `pencil_comic` | `gbuffer_watercolor` |

Other shader ids behave as follows:

- `gbuffer_fresnel`, `gbuffer_fresnel_disney`, `gbuffer_fresnel_toon`, `gbuffer_fresnel_comic`, `gbuffer_fresnel_comic_nonormal` and `gbuffer_fresnel_watercolor` are not stored. They turn the fresnel effect on for every mesh of the open scene that uses the material, copy the material's emissive colour and intensity to the effect, set the emissive intensity to 0 and store the base shader. If no mesh of the open scene uses the material, the base shader is stored and the effect is not kept on the material.
- `gbuffer_skin` is stored as it is.
- `gbuffer_cutout`, `gbuffer_disney_cutout`, `gbuffer_toon_cutout`, `gbuffer_comic_cutout` and `gbuffer_comic_nonormal_cutout` are stored as they are. They turn `cutout` on and discard the albedo alpha below `alphaCutoff` (default 0.5). Any other shader turns `cutout` off. The stored `alphaCutoff` does not change.
- A material stored as `gbuffer_cutout` draws with the style's cutout shader in Toon, Comic and Comic without normal.
- `decal` is not a value of `set_material_shader`. The decal is `GameObject::setDecal`, and no MCP command turns it on.

What the change keeps and moves:

- The colour texture moves to the slot the new shader uses (`baseColor` on Disney, `albedo` on the others).
- Metallic, roughness, colour, emissive colour, transparency and the normal file stay. A shader that does not sample the normal leaves that file in place.
- The open scene's catalog copy is updated when that id is already in the scene. Save the scene so that `scene.json` keeps the shader and the mesh effect.
- Prefabs store the material id, so they use the same material.
- A per-node copy made by `set_material_property` is left alone.

Errors: an unknown material id is `material_not_found`, an unknown shader is `shader_invalid`, and a terrain material or a terrain shader is `terrain_shader`. The tool refuses while prefab edit is open.

## Options per style

Each style reads its options from the scene. All of them are set with `set_scene_settings`, passing one object per style. Every field of an object is optional, and a field left out keeps its value. A wrong type returns the error named in each section and writes nothing. A style ignores the objects of the other styles.

### Disney

`set_scene_settings` with `disney`, an object with one key:

| Key | Range | Meaning |
| --- | --- | --- |
| `indirectBounces` | 0 to 4 (more is 4) | The indirect light gathers in one frame. 0 adds no indirect light, 1 gathers the direct light once, and each extra pass bounces the previous one again. |

- `null` clears it. The scene then draws with `graphics.indirectBounces` of `project.json`, or 2 when that is missing too.
- It is saved in the scene as `globalLighting.disney.indirectBounces`, only while the scene has its own value.
- A wrong type or a negative number returns `bad_disney`.
- The reply's `disney` object holds `indirectBounces` (the scene's value, `null` when it has none), `projectIndirectBounces` and `drawnBounces`, the number that is drawn.

### Toon

`set_scene_settings` with `toon`. A wrong type returns `bad_toon`.

| Key | Range | Default | Meaning |
| --- | --- | --- | --- |
| `litThreshold` | 0 to 1 | 0.45 | How much light a surface must take to be in the full band. |
| `midThreshold` | 0 to 1 | 0.12 | The same for the middle band. It is held at or below `litThreshold`. Under it a surface is in the shade. |
| `midTone` | 0 to 1 | 0.55 | What the middle band keeps of the full one. 1 makes two tones. |
| `brightness` | 0 to 4 | 0.45 | How bright the lit bands are. |
| `shade` | `[r, g, b]` | black | What a surface in the shade keeps of each light: albedo times this. |
| `highlight` | 0 to 4 | 1 | The hard highlight, times the material's specular. 0 draws none. |
| `highlightSize` | 0.1 to 8 | 1 | The size of the highlight as a multiple of the usual one. |
| `rim` | 0 to 4 | 1 | The rim along the silhouette, times the material's own. 0 draws none. |
| `rimWidth` | 0.1 to 8 | 1 | How far the rim reaches in from the silhouette, as a multiple of the usual one. |

In `lighting_toon`, each light paints only the face that looks at it. The term is the angle times the shadow, split into two steps (1.0 and 0.55) and multiplied by 0.45, so the patch of that light fades outward. Where the angle falls below the dark step, that light adds nothing and the ambient pass shows.

### Comic and comic without normal

`comic` and `comic_no_normal` share one object: `set_scene_settings` with `comic`. A wrong type returns `bad_comic`.

| Key | Range | Default | Meaning |
| --- | --- | --- | --- |
| `threshold` | 0 to 1 | 0.52 | Where the light tone meets the shade. |
| `shade` | `[r, g, b]` | `[0.22, 0.22, 0.22]` | What the albedo is multiplied by out of the light. |
| `ink` | `[r, g, b]` | `[0.02, 0.02, 0.02]` | The colour of the line. |
| `line` | 0 to 4 | 1 | The width of the line as a multiple of the usual one. 0 draws no line. |
| `lineRelative` | bool | `false` | `false`: the width is in pixels, so the line is a thinner part of the picture at 4K than at 1080p. `true`: the width is that many pixels of a picture 1080 lines high, the same part of the screen at every resolution. |
| `detail` | 0.1 to 10 | 1 | How readily a crease or a depth step gets a line. Higher draws more lines. |
| `highlight` | 0 to 4 | 1 | The hard highlight, times the material's specular. 0 draws none. |
| `highlightSize` | 0.1 to 8 | 1 | The size of the highlight as a multiple of the usual one. |
| `inkFadeStart`, `inkFadeEnd` | metres | 0 and 0 | Where the ink line starts to fade and where it is gone, so that a far crowd is not a black mass. 0 and 0 never fade. The end is held at or past the start. |
| `halftone` | 0 to 1 | 0 | Dots of the lit tone in the shade, like a print: large at the border with the light and gone in the deep shade. 0 is the flat shade. |
| `halftoneSize` | 2 to 64 | 6 | The side of a dot's cell in pixels. |

In `lighting_comic`, the inner ink looks at eight neighbours, the cross and the diagonals, at the same radius. The roughness of the material is the amount of ink and changes the width. The normal cut lies between 0.28 and 0.14, so a valley of a normal texture does not switch the edge off. The stroke stays hard.

### Soft toon

`soft_toon` is for characters drawn on a stage with normal lighting. It uses the `toon` materials (`gbuffer_toon`).

In each material, `roughness` is its Cel:

- 0 is lit like a matte surface. Use it for ground, walls and props.
- 1 has two flat tones with a soft edge. Use it for characters.

The shade colour, the threshold, the edge width, the rim and the ink line belong to the scene: `set_scene_settings` with `softToon`. A wrong type returns `bad_soft_toon`.

| Key | Range | Default | Meaning |
| --- | --- | --- | --- |
| `shade` | `[r, g, b]` | `[0.6, 0.6, 0.78]` | What a surface out of the directional light is multiplied by. The shade is never black: it is the albedo times this colour. |
| `threshold` | 0 to 1 | 0.5 | Where the two tones meet. |
| `edge` | 0.001 to 0.5 | 0.04 | How wide the edge between the two tones is. |
| `rim` | 0 to 4 | 0.2 | Light where a surface turns away from the camera. |
| `line` | 0 to 16 | 2 | The width of the ink outline, in pixels of a picture 1080 lines high. 0 removes every outline. |
| `ink` | `[r, g, b]` | `[0.22, 0.18, 0.28]` | What the albedo under the line is multiplied by. |

#### The ink outline

- The outline of a material measures `line` times its Cel, so a material with Cel 0 has none. The outline takes the colour of what surrounds it.
- Cutout materials, double-sided materials and the terrain have no outline.
- A mesh with hard edges (a cube, a pyramid) also gets a closed outline of the requested width. The outline is pushed along normals smoothed over the edges, and the shading normals are not touched.
- The outline has the depth and the motion of its mesh. A depth of field focused on the character leaves it sharp, and with `taa` it follows a moving character without leaving a stroke behind.
- Each material can have more or less line than the scene. `set_material_property` with `lineWidth` (1 is the scene's line, 0 none, up to 4) multiplies the width of `line` times the Cel. Pass `instance: false` so that it is saved. `get_asset` returns it.
- Vertex colours of an imported mesh also shape the line: see `guide(topic="scene-editing")`.

#### Face shading

The Toon material can light a face from a simple shape instead of its normals, so that the face has no shadow of the nose or the cheeks. This works in every style that draws the Toon material with its own shader, which is all of them except `watercolor_comic`.

| Property or slot | Range | Meaning |
| --- | --- | --- |
| `faceShade` (alias `face`) | 0 to 1 | How much of the surface takes the light of the simple shape instead of its normals. 0 turns it off. |
| `faceFlat` | 0 to 1 | 0 is a sphere around the face, with one clean line between light and shade that moves with the light. 1 is a plane facing forward, so the whole face has one tone. |
| `faceMask` (texture slot) | texture | Its red channel multiplies `faceShade`. It says which part of a material is the face, for example to leave the ears with their normal shade. |

Set `faceShade` and `faceFlat` with `set_material_property` and `instance: false`. Set `faceMask` with `set_material_texture`.

The shape comes from the mesh, with no setup:

- It uses the vertices of the material, or the vertices of the head bone when the mesh has a skeleton with a bone named Head (or `mixamorig:Head`, `J_Bip_C_Head` and similar names). A character with a single material therefore also works, with a mask.
- The centre is the centre of the bounding box of those vertices. The front is their mean normal, or +Z when the head is closed and the normals cancel out. +Z is where a character from glTF, FBX or Unity looks.
- A face split into several meshes has one shape. All the parts on the same head of the same skeleton add their vertices, so the meshes do not need to be joined.

The face does not shade itself:

- From `faceShade` 0.5 (times the red of the mask, when there is a mask) the face casts into the shadow map pushed 4 cm back along the light.
- Its nose, brows and cheeks, which are closer than that to what they would shade, cast no shadow on it. Its chin still shades the neck, and the face still shades the ground.
- Hair and other objects shade the face as usual.
- With a mask, the shadow is cut by the mask for the sun and for spot lights, on OpenGL, Vulkan and WebGPU. Under a point light a face with a mask still casts as a whole.

#### Toon texture slots

The Toon material also has the slots `metallic`, its Specular map, and `roughness`, its Cel map in Soft toon or its Rim map in Toon.

- A map replaces the value texel by texel with its red channel.
- In Soft toon the Cel number still sets the width of the outline.
- Importing a model in a Toon style does not put its PBR maps in these slots.

#### WebGPU

WebGPU, and with it the web build, draws the same style with its outline, the scene's colour table, the depth of field and the vignette. It has SMAA with its one-frame history, `taa` with its render scale, motion vectors (also for skinned characters and their outline) and motion blur, as on desktop.

### Watercolor comic

`watercolor_comic` reads `globalLighting.watercolor` from the scene: `set_scene_settings` with `watercolor`. A wrong type returns `bad_watercolor`.

| Key | Range | Default | Meaning |
| --- | --- | --- | --- |
| `vignette` | 0 to 2 | 1 | How much paper is left unpainted around the picture. 1 is a border of about 7 % of the screen height. 0 leaves no border. |
| `hatchInterval` | 0 to 10 | 0.5 | The seconds between two drawings of the pencil hatching in the shade. 0 keeps it still. |
| `fadeDistance` | 0 to 100000 | 150 | The distance in metres at which a far surface is half faded into the paper. 0 fades nothing. |
| `shade` | `[r, g, b]` | `[0.32, 0.38, 0.6]` | The colour a surface out of the light is washed with. |
| `hatch` | 0 to 2 | 1 | The weight of the hatching. 0 does not draw it. |
| `line` | 0 to 4 | 1 | The width of the ink outline as a multiple of the usual one. 0 removes the outlines. |
| `ink` | `[r, g, b]` | `[0.17, 0.14, 0.17]` | The colour of the ink. |
| `boil` | 0 to 4 | 1 | How far each new drawing lands from the previous one. 1 is about half a pixel either way. 0 keeps the borders still. |
| `paperInterval` | 0 to 60 | 2 | The seconds the picture stays on one sheet of paper before it moves to another, with another grain and another brush along the border. 0 keeps the same sheet. |
| `surface` | `"none"` or `"watercolor"` | `"none"` | What is done to the colour of each surface before the light. `none` leaves the textures as painted. `watercolor` filters a detailed texture into flat patches with a brushed border and does nothing to flat colours such as a palette texture. See [watercolor-textures.md](../watercolor-textures.md). |

In this style the `roughness` of a material is its own outline: 0 has none, and from 0.4 up it has the full one.

### Pencil comic

`pencil_comic` reads `globalLighting.pencil` from the scene: `set_scene_settings` with `pencil`. A wrong type returns `bad_pencil`.

| Key | Range | Default | Meaning |
| --- | --- | --- | --- |
| `tones` | 2 to 5 | 3 | How many flat tones a surface has from the shade to the full light. |
| `shade` | `[r, g, b]` | `[0.46, 0.46, 0.8]` | The colour that what is out of the light is washed with. |
| `line` | 0 to 4 | 0.7 | The width of the pencil line. 1 is about one pixel of a picture 1080 lines high. 0 draws no line. |
| `ink` | `[r, g, b]` | `[0.1, 0.09, 0.12]` | The colour of the pencil. |
| `boil` | 0 to 4 | 1 | How far each new drawing moves from the previous one. 0 keeps the borders still. |
| `redrawInterval` | 0 to 10 | 0.5 | The seconds between two drawings. 0 keeps the same one. |
| `fadeDistance` | 0 to 100000 | 300 | The distance in metres at which a far surface has lost half of its colour. 0 fades nothing. |
| `clouds` | 0 to 1 | 0.5 | How much of the sky the painted clouds cover. 0 paints none. No clouds are painted over a background that is close to black. |
| `surface` | `"none"` or `"watercolor"` | `"none"` | The same as in `watercolor`. |

The `roughness` of a material is its outline, as in `watercolor_comic`.

## Colour grade

Typical requests: "give this scene a sepia look" or "make it go from the day look to the sunset look". The colour table belongs to the scene (`globalLighting.grade`) and works with any style.

`set_scene_settings` with `grade`, an object with any of these keys:

| Key | Range | Meaning |
| --- | --- | --- |
| `lut` | path or `""` | A strip image of the project, by convention in its `luts` folder, as a path relative to the scene's folder. `""` removes it. |
| `strength` | 0 to 1 | How much of the table's colour replaces the picture's. |
| `blendLut` | path or `""` | A second table. `""` removes it. |
| `blend` | 0 to 1 | How far the first table's colour goes toward the second's. |

- With both tables, the colour of the first is mixed toward the second by `blend`, and `strength` says how much of that colour replaces the picture's. A game moves `blend` and one look turns into the other without passing through the ungraded picture.
- Without `lut`, the cross starts from the picture itself.
- The image is a strip of N slices of N × N texels, N × N wide and N high (256 × 16 or 1024 × 32). Red runs across a slice, green runs down it, and blue picks the slice.
- The grade is applied after the tonemap, to the colour as the screen shows it, and does not touch the UI.
- The editor reads both files before it writes anything. A file that cannot be read returns `grade_lut_missing`, a file that is not a strip returns `grade_lut_not_a_strip`, and a wrong type returns `bad_grade`. None of them writes anything.
- The reply carries the four keys. Save the scene with `save_scene`.
- A behaviour fades the look by changing `scene.lighting().grade.strength`.

To make a table, start from the neutral strip, the one that changes nothing. The button New neutral table in Scene Settings writes it to `luts/neutral.png`; no MCP tool creates it. Paint the neutral strip next to a capture of the game with the same adjustment in a paint program. The resulting strip gives the game that look.

## Background and sky

### Background colour

Without a sky, the background is the colour of the active camera: `set_scene_settings` or `set_environment`, field `background` as `[r, g, b]` or with alpha. Without a camera, setting only the background returns `background_no_camera`.

`set_scene_settings` also accepts `ambient` and `physicsEnabled`.

### Procedural sky

The procedural sky belongs to the scene and is saved in `globalLighting.sky`. `set_scene_settings` and `set_environment` both accept `sky`, an object with these keys:

| Key | Type | Meaning |
| --- | --- | --- |
| `enabled` | bool | Turns the sky on. |
| `zenith`, `horizon`, `ground` | `[r, g, b]`, linear | The three colours of the sky. |
| `intensity` | number | Scales those colours. |
| `ambientIntensity` | number, default 0.4 | How much light the sky gives, without changing how the sky looks. In the editor it is called Scene light. |
| `sunSize` | degrees | The size of the sun disc. 0 hides it. |
| `occlusion` | bool, default `true` | What stands above a surface blocks the sky from it. |

- A field left out keeps its value. A wrong type returns `bad_sky` and writes nothing.
- When enabled, the sky replaces the camera background, the flat ambient and the Disney reflection.
- The sun is the first directional light.
- With the sky on, the scene's `ambient` lights only what is under cover. What is in the open is lit by the sky.
- If the request is a dark scene, lowering `ambient` and the lights to 0 is not enough. Also set `ambientIntensity` to 0, or turn the sky off.
- The sky works on OpenGL, Vulkan and WebGPU.

With `occlusion` on, under a roof the ambient goes back to the scene's flat `ambient` and the sky reflection disappears, so an interior is lit by that `ambient` and by its own lights. Only what is vertically above counts: sky light that would come in sideways through a window does not light the room. Occlusion costs one shadow slot. The occluder map is one more tile of the shadow atlas, on OpenGL, Vulkan and WebGPU.

### Skybox (a picture as the sky)

The sky can be a picture instead of the three colours, with more keys of the same `sky` object:

| Key | Meaning |
| --- | --- |
| `panorama` | A path relative to the scene's folder, by convention `skies/<file>`. One equirectangular PNG or JPG, twice as wide as it is high. |
| `faces` | An object with `right`, `left`, `up`, `down`, `front`, `back`: six square pictures of the same size. |
| `rotation` | Degrees. |

- When there is a panorama, it wins over the faces. An empty string clears a name.
- Both forms follow Unity's layout (Skybox/Panoramic and Skybox/6 Sided). The face slots are Unity's, which in engine axes are +X, -X, +Y, -Y, +Z, -Z, each face seen from inside and upright. The centre of the panorama looks toward -X. `rotation` turns with the same sign as the Rotation of a Unity skybox. A Unity skybox, for example the six PNG files of an asset pack, goes in face by face and looks the same.
- With a picture, the background, the ambient light (in every style) and the reflections come from it. `intensity` scales the picture, `ambientIntensity` says how much it lights, and `ground` is not used.
- The sun disc is still drawn where the first directional light points. Set `sunSize` to 0 to remove it when the picture already has a sun.
- The scene builds a cubemap from the picture the first time it draws. With faces of 2048 pixels the cube takes about 134 MB of GPU memory, and building it takes a noticeable moment, longer in a Debug editor and in the web build, where the cube is built on a single thread.
- The reply carries `sky.pictureSize`, the edge of the cube of the last frame. It is 0 when there is none; a file that fails is reported in the log.
- Naming the same files again reloads them.
- It works on OpenGL, Vulkan and WebGPU, and in the web build.
- Only 8-bit images are supported. `.hdr` and `.exr` are not read.
- With the Watercolor style, the background is washed into the style's paper and the picture is barely visible.

In Scene Settings, the sky section has the panorama, the six faces, the rotation and a button to reload. A combo fills the six faces from files named `<prefix>_Right` ... `<prefix>_Back` in the project's `skies` folder.

## Ambient occlusion, cavity and contact shadows

The camera can ask for three occlusion passes inside the Lighting pass. All three are off by default.

| Camera key | What it does |
| --- | --- |
| `ambientOcclusion` | `mode` chooses the algorithm: `ssao`, `hbao` or `gtao`. The radius is 0.35 m. The factor multiplies the ambient in all six lighting shaders. GTAO also writes a bent normal that the Disney indirect gather uses. |
| `cavity` | Darkens pores and edges about two texels wide, with strength 0.65, and multiplies the same ambient. It is still useful in comic and toon with ambient occlusion off. |
| `contactShadows` | Walks 0.25 m in 6 steps toward the first directional light, over the resolved depth, and multiplies the R8 mask of that light. |

- All three renderers run the pass. WebGPU draws the occlusion and the contact shadows in a single screen pass before the light, with the same includes.
- In the inspector they are Add ambient occlusion, Add cavity, Add contact shadows and the mode combo.
- No MCP tool writes these passes.

## Visual effects on a placed mesh

Dissolve, fresnel and decal are on the placed mesh, not on the material. Highlight, outline, water and ghost are on that mesh too. Two meshes can share a material and carry different effects.

In the inspector, Visual effects is a section of its own, at the same level as Material.

| Effect | What it stores |
| --- | --- |
| Dissolve | Amount, style and edge colour. |
| Fresnel | Colour and intensity. The terrain has no fresnel. |
| Decal | On or off. The mesh stops drawing and its box stamps the material. |
| Ghost | Amount and colour. 0 is the solid mesh. 1 takes it out of view and draws a shell: the centre shows what is behind and the edge marks the silhouette. The shadow does not use the amount. |

From code, call the setters of `GameObject`: `setDissolve`, `setFresnel`, `setFresnelColor`, `setFresnelIntensity`, `setDecal`, `setGhost`, `setGhostColor`, and the ones for highlight, outline and water.

The material's emissive glow, the fresnel, the dissolve edge and the highlight are drawn before particles and the other transparent draws.

### `set_ghost`

`set_ghost(name, amount?, color?)` changes Ghost on a placed mesh. It is the only one of these effects with an MCP command: dissolve, fresnel, decal, highlight, outline and water have no per-mesh command.

- `amount` is between 0 and 1.
- `color` is `[r, g, b]` and tints the edge. The fill follows the albedo.
- A field left out does not change.
- An `amount` that is not a number returns `bad_ghost`. A `color` that is not three numbers returns `bad_color`. A node without a mesh returns `no_mesh_object`. In each case the mesh does not change.
- It affects the first mesh of the node.
- `get_node` and `list_nodes` include `ghost` when it is not 0 and `ghostColor` when it is not white. `save_scene` writes those keys to the scene.
- This Ghost is not the sprite effect that is also called `ghost`.

### Scene files that store an effect shader

When a scene file stores a `gbuffer_fresnel*` shader, or a shader name that contains `decal`, on a material, loading it turns the effect on for every mesh that used that material, and the material goes back to the surface shader. The material's emissive intensity becomes 0 and its emissive colour stays. Skin remains the shader `gbuffer_skin`.

## The shared shader library

The style shaders share a library in `Engine/shaders/`. Each file does one job:

| File | Job |
| --- | --- |
| `directional_cascade.glsl` | The filter disc of the directional light and the spot light, the same in every style. |
| `cube_shadow.glsl` | Filters the cube shadow. |
| `shadow_atlas_gl.glsl` | Declares the shadow atlas in OpenGL, with the matrix and the tile of each map. |
| `light_shadow.glsl`, `light_shadow_vulkan.glsl` | Choose cascade, cube or spot. |
| `tangent_normal.glsl` | Rebuilds the normal from the map. |
| `light_vector.glsl` | Computes direction and attenuation. |
| `world_from_depth.glsl` | Rebuilds the world position. |
| `terrain_blend.glsl` | Blends the four terrain layers. |

- OpenGL pastes each `#include` once only, so an include does not include another one.
- Vulkan uses the same files.
- The look of each style, the g-buffer packing and the light function stay in the style's own shader.
- The depth formula of OpenGL and that of Vulkan are not the same.
