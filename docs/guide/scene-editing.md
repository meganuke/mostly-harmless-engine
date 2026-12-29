# Scene editing

This topic covers how to list and import assets, place them in the scene, look at the result, and create and edit materials through MCP.

## List assets

`list_assets` filters with `type`:

| `type` | What it lists |
| --- | --- |
| `mesh`, `material`, `texture`, `prefab`, `input` | Library assets of that type. |
| `clip` | The `.wav` and `.ogg` files of `audio/`. |
| `audio` | The audio entries of the library. |

Shortcuts: `list_meshes`, `list_materials`, `list_prefabs`, `list_clips`.

`get_asset` adds the import scale, material, source, shader and textures.

- A mesh with several submesh materials carries `materialIds` in submesh order.
- A material carries `transparent`, `opacity`, `cutout`, `alphaCutoff` and `doubleSided`.
- A skinned character also carries `parts`.

`get_mesh_bounds` returns the local box of a mesh after the baked scale.

## Import a model

`import_asset(path, scale, materialId)` cooks a model in the same way as File → Import Asset. `path` is absolute or relative to the project folder. The call waits up to about two minutes.

### Scale

- Omit `scale` to bake 1. The exception is a mesh larger than 1000 units, which shrinks by powers of ten.
- An explicit `scale` skips that automatic shrink. The range is 1e-6 to 1000.
- An FBX in centimetres usually wants `0.01`.

### What gets placed

- A single mesh stays in the library and is not placed. Place it with `create_node(kind="mesh", meshId=...)` or `create_nodes`.
- A skinned character with a single mesh is the exception: it is placed as a tree with its bones, like one with several meshes.
- Several static meshes are placed as a tree. Each piece is its own library mesh and keeps the transform of the file and the material it used. Pieces that shared a material still share it. A node of that tree with several materials is split into one child per material.
- A glTF with a single triangle node and several materials cooks one mesh and one placed node. The reply carries `materials[]`. The mesh stores `materialIds` in submesh order. The node scale of the file is baked once into the vertices, and the placed node has scale 1.

### Skinned characters

A skinned character is a single library asset (`oneAsset` is true). Placing it creates the tree.

- The pieces hang from a child named `Meshes`, with an identity transform, because the pose is already in the vertices.
- The bones are nodes. A clip with the path `Root/Root_Cat` moves the bone, not the mesh.
- Do not reparent the pieces to the bones.
- Do not mark the character with the type `prefab`.
- `create_node` with the id of a skinned character creates a loose node with that id, not the character's tree. To have more than one, call `duplicate_node` on the tree that the import placed.

The Animator is a child of the character. It is not created by the import. Without it, the bones are there and the animation does not run.

- `create_node(kind="animator", parent=<the character>)` creates it.
- `set_animator` sets the clip (`clip`, a file from `list_clips`), `loop`, `speed`, `playing`, `time` (seconds; it jumps without publishing events), `alwaysAnimate` and `play: true` (rewinds and plays).
- `attach: true` puts the Animator on the named node itself.

Bones and animation files:

- The GPU takes 128 bones per mesh. Each piece of a character keeps only the bones its vertices use, so a model of many meshes is drawn whole. A cooked piece that holds more bones is trimmed in the same way when it loads.
- An FBX that Assimp cannot read (the error is "failed to parse ID, unexpected data type, expected L(ong)") comes in exported to glTF from Blender, with its animations as NLA tracks. Each track becomes a clip.
- A single take that holds several clips as frame ranges is cut the same way: one copy of the action per clip, limited to its range, on its own track, exported with `export_anim_slide_to_zero` so that each clip starts at 0.

### Vertex colours

If the file has vertex colours (the first colour set of a glTF, an FBX or an OBJ), the mesh keeps them:

- The rgb multiplies the albedo in every style, for painted occlusion or a tint. A model that keeps something else there is darkened by it: a kit made for another engine often has masks in its vertex colours and comes out black. Import such a model with `import_asset(path, vertexColors=false)`: its meshes are cooked white and stay so when they are reimported. For a mesh that is already in the library, `reimport_asset(id, vertexColors=false)` cooks it again without them, and `true` brings them back. `get_asset` answers `vertexColors`.
- The alpha is the share of the ink outline that the vertex has in the styles `toon` and `soft_toon`: 1 is the whole line and 0 none. Paint the alpha to thin a line.

In Blender, paint them in a colour attribute and export glTF with vertex colours on. An OBJ does not store alpha. A `.blend` imported directly brings no colours, and a `.blend` saved with Blender 5.2 does not open.

A mesh that is already imported does not gain colours by itself: reimport it from its original file.

### Normals

The normals of the file are kept, so a faceted model stays faceted. A mesh without normals is smoothed up to 80°, and so is a `.blend` imported directly.

### Materials on import

Omit `materialId`, and a file with maps creates its own material. Its shader is the surface shader of the scene's style.

Pass a library material id to use that material on every piece and skip cooking the maps. An unknown id returns `material_not_found` and nothing is cooked. An empty string returns `material_required`.

A glTF with alpha mode MASK uses the cutout shader of the style:

| Style | Cutout shader |
| --- | --- |
| Default | `gbuffer_cutout` |
| Disney | `gbuffer_disney_cutout` |
| Toon | `gbuffer_toon_cutout` |
| Comic | `gbuffer_comic_cutout` |
| Comic without normal | `gbuffer_comic_nonormal_cutout` |
| Watercolor | `gbuffer_watercolor_cutout` |

- The Toon and Comic cutout shaders write the specular and the rim or the ink in the same way as the solid shader of that style.
- In watercolor, the style's geometry shader replaces the cutout shader when drawing.

A metallic-roughness map is split into two single-channel PNG files:

- The blue channel times `metallicFactor` goes to metallic, and the green channel times `roughnessFactor` goes to roughness.
- With a metallic-roughness map and no `metallicFactor` in the glTF, the metallic is baked as the blue channel times 1.
- With no map and no `metallicFactor`, the metallic is 0.
- With the map and no roughness key, the roughness is baked times 1.

### Reimport and delete

`reimport_asset` recooks from `Source/`. The source file must still be in the project.

### Virtualized geometry

`set_mesh_virtual(id, virtual)` cooks the virtualized form of a mesh with no skin: the mesh cut into clusters with levels of detail, in `<mesh file>.mhvmesh` beside the cooked mesh. It is for dense static models, hundreds of thousands of triangles and up. `import_asset(..., virtual=true)` does it for every mesh of the file. A reimport cooks it again. A Virtual geometry node draws the file (`create_node(kind="virtualGeometry")` and `set_virtual_geometry`), and a mesh placed the usual way draws as before. See `guide(topic="virtual-geometry")`.

- On a static piece, it recooks only that piece. On a skinned asset, it keeps the tree.
- `scale` (1e-6 to 1000) applies to a mesh only: it is stored and baked, and the automatic shrink is not used. Omit it to rebake the stored import scale. A texture rejects `scale`.
- A material that already exists keeps its shader, colour, metallic, roughness, cutout and double-sided setting, and updates albedo and normal.
- `restoreMaterials` true writes the cooked shading back onto those materials.
- A material that does not exist yet is created from the file.

`delete_asset` removes a mesh, texture, clip, prefab or material from the library. The files stay on disk.

A mesh is removed only when nothing uses it. When a node of the open scene draws it or has it as the mesh of a component (a collider, a swarm, mesh instances, ...), or a prefab's file names it, the answer is `mesh_in_use` and `usedBy` lists the `nodes` and the `prefabs`. Give those nodes another mesh or delete them, change the prefabs with `edit_prefab`, and call `delete_asset` again.

A material is removed only when nothing uses it:

- When a node of the open scene, a library mesh or a prefab names it, the answer is `material_in_use` and `usedBy` lists the `nodes`, `meshes` and `prefabs`.
- Free it first: `assign_mesh_material` on the nodes, `delete_asset` on the meshes, `edit_prefab` on the prefabs. Then call `delete_asset` again.
- The open scene's own copy of the material goes with it. Save the scene after.
- `scene_not_readable` names a `node` that cannot be written, such as a mesh object with no mesh. Give it a mesh or delete it, then ask again. A mesh's deletion can answer it too.
- A material that only game code asks for by id counts as unused.

## Import a texture

`import_texture(path, colorSpace, directX)` cooks a `png`, `jpg`, `jpeg`, `bmp`, `tga`, `tif` or `tiff` file.

- `colorSpace` is `srgb` or `linear`.
- `directX` true flips the green channel of a DirectX normal map.
- It does not assign the texture to a material and does not place it in the scene.

## Assign a mesh or a material to a node

`assign_mesh_material` changes the mesh or the material of a node. It stamps the material on every slot of the node.

- Omitting `materialId` leaves the material. `""` clears the material.
- Omitting `meshId` leaves the mesh. An empty string does not clear the mesh.

## Look at the result

Call `capture_viewport` to check a change. Do not claim that you saw the result if you did not read that PNG.

For a 2D scene, put the viewport in the 2D view first: `set_editor_view(mode="2d", target=[x, y, 0], height=20)` looks straight at the XY plane and shows 20 units of the level from bottom to top around that point. `mode="3d"` goes back to the orbit view. The person at the editor has the same switch in View → 2D view.

The 2D view has a grid for the person at the editor: `set_editor_view(grid=True, gridSize=1)` draws lines on the XY plane every unit, and `snap=True` keeps what they move with the arrows, or drop on the viewport, on those lines. Neither changes what a tool does: `set_transform` puts a node where it is told. The grid is not in the picture `capture_viewport` saves.

## Materials

### Cutout, alpha cutoff and double-sided

These three settings appear in several tools and mean the same in all of them.

- `alphaCutoff` is the discard threshold, from 0 to 1. The default is 0.5. The cutout shaders and the projected shadow drop a texel when the albedo alpha falls below it.
- The opaque pass and the projected shadow decide the cutout together: a cutout shader, or the `cutout` flag, selects the shader that discards.
- The projected shadow of a directional light or a spot light discards with the same `alphaCutoff`. The shadow of a point light uses the solid shader.
- `doubleSided` is a separate flag. Those faces are drawn from both sides, and the normal of the back face is flipped in the cutout shader.

### Create a material

`create_material(id, albedoTexture, ...)` creates a library material. It does not assign it to a node.

| Argument | Meaning |
| --- | --- |
| `id` | The new material's id. An id that already exists returns `id_in_use`. |
| `albedoTexture` | A texture id or a project-relative path. In Disney the file goes to `baseColor`. In the other styles it goes to `albedo`. |
| `shader` | Omitted: the shader of the open scene's style. |
| `normalTexture` | Optional. A style without a normal slot (`watercolor`, `comic_no_normal`) returns `normal_unsupported`. |
| `emission` | A colour `[r, g, b]`, not a texture. A string returns `emission_texture_unsupported`. |
| `emissionIntensity` | 0 to 16. The default is 1 when there is a colour. |
| `transparent`, `cutout`, `doubleSided` | A bool, or a number where 0.5 or more is on. |
| `opacity`, `alphaCutoff` | 0 to 1. |

The emissive glow is added over the opaque surface and is drawn before particles and the other transparent draws, so a particle in front of it covers it.

The reply carries `cutout`, `alphaCutoff` and `doubleSided`.

### Change a library material

`set_library_material` changes `transparent`, `opacity`, `cutout`, `alphaCutoff` and `doubleSided` of a material that already exists, and saves `project.json`. At least one field is required.

- `cutout` true sets the cutout shader of the style.
- `cutout` false, when the shader was a discarding one, sets it back to the surface shader of the style.
- The reply carries `shader`.
- It updates the catalog copy of the open scene. Call `save_scene` so that `scene.json` matches.
- A per-node copy is not touched.

To change the shader of a library material, see `set_material_shader` in `guide(topic="visual-style")`.

### Change a texture slot

`set_material_texture(id, slot, textureId)` changes one slot: `albedo`, `baseColor`, `normal`, `metallic` or `roughness`, when that shader has it. The Toon shaders also have `faceMask`; see `guide(topic="visual-style")`.

- `textureId` is a texture library id or a project-relative image path. An empty `textureId` clears the slot.
- Emission is not a slot.

### Change a property on a node's material

`set_material_property` changes one property of the material on a node's mesh.

Properties: `albedoColor`, `_BaseColor`, `_Color`, `color`, `emissive`, `_EmissionColor`, `emissiveIntensity`, `metallic`, `roughness`, `transparent`, `opacity`, `_Opacity`, `cutout`, `alphaCutoff`, `doubleSided`. The Toon material also has `lineWidth`, `faceShade` and `faceFlat`; see `guide(topic="visual-style")`.

- `cutout` and `doubleSided` are on at 0.5 or more.
- `cutout` also changes the shader to match the flag. The reply carries `shader`.
- `alphaCutoff` is clamped to between 0 and 1.
- An unknown name returns `unknown_property`.

By default the call makes a copy of the material for that node (`instance` true). That copy is not saved: the reply carries `persisted: false`.

`instance: false` edits the shared material, saves `project.json` and replies `persisted: true`.

`get_material_property` does not create the copy. `using_material_instance` says whether the slot is already a copy.

For several nodes that share a material, edit the library material. A per-node copy affects only that node.
