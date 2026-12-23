# Virtual geometry

A Virtual geometry draws a dense mesh by clusters. The mesh is cut into clusters of up to 128 triangles, with coarser clusters over them level after level. Each frame the GPU picks, for every part of the mesh, the level that part needs from where the camera is, and draws only those clusters. A part seen from far away costs a few triangles and a part against the camera gets all of its detail.

A mesh node draws every triangle of its mesh, or one coarse copy of the whole mesh when it is small on the screen. A Virtual geometry draws about as many triangles as the picture has pixels, however dense the mesh is and however many nodes draw it.

## When to use it

- Dense static scenery: a sculpted or scanned rock, a statue, a building, a piece of ground. The gain starts at some hundreds of thousands of triangles in view.
- Rigid props that move as a whole. The node moves, turns and scales like any other node.
- One dense mesh placed many times. Several nodes draw the same mesh, and its clusters are on the GPU once.

Use something else for:

- A character with a skin. A Virtual geometry takes no pose, and `set_virtual_geometry` refuses a mesh with a skin.
- A mesh of a few thousand triangles. There is nothing to gain; use a mesh node.
- Thousands of small props that need nothing of their own. Use mesh instances (`guide(topic="physics")`).
- A transparent material. See What it does not do.

## Steps

1. Cook the clusters of the mesh: `set_mesh_virtual(id=<mesh>, virtual=true)`. `import_asset(..., virtual=true)` does it for every mesh of the file as it imports.
2. Create the node: `create_node(kind="virtualGeometry", name=..., parent=...)`, and place it with `set_transform`.
3. Give it the mesh and the materials: `set_virtual_geometry(name=..., mesh=..., materials=[...])`.
4. Look at the result: `capture_viewport`, and `get_scene_state` for the numbers.
5. `save_scene`.

A model that is already in the scene as a mesh node is taken with `like`: `set_virtual_geometry(name="Statue VG", like="Statue")` copies its mesh and its materials. Put the new node where the old one is, then delete the mesh node or deactivate it.

In the editor: Virtual geometry in the create menu, or the button Draw as virtual geometry in the inspector of a mesh object whose mesh is virtualized, which replaces the mesh object in place. Draw as a mesh, in the inspector of a Virtual geometry, goes back.

## The cook

`set_mesh_virtual` writes `<mesh file>.mhvmesh` beside the cooked mesh and records it on the asset, so a reimport cooks it again. The answer has `sourceTriangles`, `clusters`, `levels`, `proxyTriangles` and `bytes`. The file is about twice the size of the mesh's own.

- `get_asset` returns `virtual`: `true` for a mesh that has it.
- `set_mesh_virtual(id, virtual=false)` removes the file. Nodes that drew it are drawn whole after.
- Cooking, cooking again and removing are fine while the open scene draws the mesh: its nodes take the new state at once.
- `reimport_asset` cooks it again from the reimported mesh and answers `virtual`. If that cook fails, `virtualError` says why, the old clusters are removed and the mesh is drawn whole until `set_mesh_virtual` cooks it again.
- A mesh with a skin is refused (`skinned_mesh`).

A Virtual geometry whose mesh has no cooked clusters is drawn whole, as a mesh node draws it, and the game's log says so once. `set_virtual_geometry` answers `virtual`: `false` for such a mesh.

## Mesh and materials

- `mesh` is a mesh id of the library.
- `materials` has one material id for each part of the mesh, in the order of its parts. A part without one takes the first. With none, the mesh is drawn untextured.
- The answer has `parts`: how many materials the mesh takes.
- A material with cutout cuts as on a mesh node, and a double-sided one shows its two sides. With both, the far side is lit as the side that faces the camera is, as for leaves. A transparent material is drawn solid.
- The vertex colours of the mesh tint it, as they tint a mesh node. A mesh cooked before this was read (an older `.mhvmesh`) is white until it is cooked again: `set_mesh_virtual(id, True)`.
- A highlight and an outline are drawn on the side that faces the camera, also on a double-sided material.
- The visual styles apply as to any mesh, since the clusters end in the same G-buffer. Under Soft toon the ink line is drawn from the coarse form of the mesh.

## Detail

`pixelError` is how large an error is let go, in pixels on the screen: 1 by default, from 0.25 to 64. A larger one draws fewer triangles. Leave it at 1 unless the scene needs the frame time back.

## Shadows

`castShadows` is true by default. The shadow is cast by the coarse form of the mesh, a fiftieth of its triangles and a thousand at least, which the cook keeps in the file. The Virtual geometry receives shadows like any surface.

The nodes of one mesh go into each shadow map together: one draw for each material of the mesh, two where some nodes are near and others far, since the coarse form has two levels of detail. Hundreds of nodes cost the triangles of their coarse forms in shadows, not a draw each. Turn `castShadows` off on pieces whose shadow is not seen.

## Effects

A Virtual geometry has three of a mesh's effects, saved on the node:

| Argument | Values | What it does |
| --- | --- | --- |
| `dissolve` | 0 to 1 | How much of it is dissolved away. 0 is solid, 1 all of it. |
| `dissolveStyle` | `points`, `edge`, `chunks`, `sweep`, `noise` | The pattern of the dissolve. |
| `dissolveEdgeColor` | `[r, g, b]` | The fringe that `edge`, `sweep` and `noise` draw. |
| `highlight` | 0 to 1 | A rim of light toward its silhouette. |
| `highlightColor` | `[r, g, b]` | The colour of the rim. |
| `outline` | bool | A border a few pixels outside what is seen of it. |
| `outlineColor` | `[r, g, b]` | The colour of the border. |

While one of them is on, and for a cutout material always, the renderer's rasterizer draws every cluster of that node instead of compute. The node costs more for that time. A behaviour turns them on and off with `VirtualGeometry`'s setters.

## Colliders

A dense mesh is usually over the 100 000 triangles a mesh collider takes. Make the collider of the coarse form instead:

```
create_node(kind="collider", parent="Statue VG")
set_collider(name="Statue VG", shape="mesh", mesh="statue", meshCoarse=true)
```

A mesh with no cooked clusters keeps the authored mesh. A box, a sphere or a capsule that covers the piece is cheaper still.

## Memory

The clusters' triangles are on the GPU by the page, a group of clusters that a view takes or leaves together. Only the pages the views need are there, and they come and go as the camera moves. What a view needs and is not there yet is drawn coarser for the frames it takes to arrive.

`set_scene_settings(virtualGeometryMemory=<megabytes>)` sets how much memory the pages of the scene may take: 128 by default, from 8 to 160. A view that needs more than fits stays coarser where it does not fit. It is saved in the scene. The default is enough for most scenes; lower it for a game that has to run on little GPU memory.

## Occlusion by meshes

Virtual geometry behind other virtual geometry is not drawn. Virtual geometry behind a mesh node (a wall, a floor, a terrain) is drawn all the same, and then covered, unless the scene asks for its meshes to hide it:

`set_scene_settings(virtualGeometryMeshOcclusion=true)` makes the scene's other meshes hide the clusters of its virtual meshes. It is off by default and saved in the scene. In the editor it is the "Meshes hide clusters" box of Scene Settings.

- The picture is the same either way. What a mesh uncovers, by moving or by the camera's moving, is drawn that same frame.
- It costs a little every frame (about 1.3 ms on Vulkan at 1920 x 1080 on a mid-range card, less on WebGPU), whatever is hidden. Turn it on where meshes hide a lot of virtual geometry, such as a town of virtual buildings behind a terrain, and leave it off where nearly everything is virtual geometry.
- `hiddenClusters` of `get_scene_state` says how many clusters are left out; compare it with the option off and on.

## Checking that it works

`get_scene_state` returns `virtualGeometry`, what the last frames of the editor's view came to:

| Key | Meaning |
| --- | --- |
| `memory` | The megabytes the pages may take. |
| `meshOcclusion` | Whether the scene's other meshes hide clusters. |
| `instances` | Nodes in view. |
| `clusters` | Clusters drawn in compute. |
| `rasterizerClusters` | Clusters the rasterizer drew: seen from near, with a cutout material or with an effect. |
| `hiddenClusters` | Clusters in view that were not drawn because others were in front. |
| `pages`, `pagesHere` | The pages of the meshes drawn so far, and how many are on the GPU. |
| `pageBytes` | The bytes those take on the GPU. |

- All of them but `memory` are 0 when no Virtual geometry is in view, when the mesh has no cooked clusters, and in the first frames after one comes into view: the counts come back from the GPU a few frames late. Call it again.
- The editor's viewport shows the same numbers in its lower left corner while there are any.
- `capture_viewport` shows the picture. A piece that looks faceted from near, and whose `pagesHere` keeps rising, is still loading.

In the game a behaviour reads the same numbers with `Scene::virtualGeometryStats()` (`VirtualGeometry.h`).

## What it does not do

- No pose: no skin, no blend shapes, no animator.
- Its materials are not transparent.
- No levels of detail setting: the `lod` setting of the project does not move it. `pixelError` is its own.
- The other effects of a mesh (fresnel, decal, ghost, water) and a material override of the node.
- A mesh node in front of it hides its pixels, but its clusters are still drawn unless the scene asks otherwise (Occlusion by meshes, above).
- A node costs the coarsest clusters of its mesh however small it is seen. Thousands of nodes a few pixels wide add up to the limit below.
- A frame draws 131 072 clusters in compute and 32 768 with the rasterizer at most, and leaves out the rest: those of the nodes that come last in the scene.

## Renderers and the package

Vulkan, OpenGL and WebGPU draw it, and so does the web build. A renderer or a machine that cannot draws the mesh whole, with the same materials; nothing has to change in the scene.

Build Game and the web build take the `.mhvmesh` files with the rest of the content. In a package the pages are read from the pack as they are asked for.

## In the game

`VirtualGeometry` (`VirtualGeometry.h`) is the node object. A behaviour finds it on its node with `asVirtualGeometry()` and calls `setPixelError`, `setCastShadows`, `setDissolve`, `setHighlight`, `setOutline` and their colours. `Scene::setVirtualGeometryMemory` sets the memory, and `Scene::virtualGeometryStats` returns the numbers above with how many pages were asked for, read and let go.

## Example

```
set_mesh_virtual(id="statue", virtual=true)
create_node(kind="virtualGeometry", name="Statue VG")
set_transform(name="Statue VG", position=[0, 0, -4])
set_virtual_geometry(name="Statue VG", mesh="statue", materials=["statue_stone"])
get_scene_state()
```
