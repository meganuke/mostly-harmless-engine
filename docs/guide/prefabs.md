# Prefabs

This file covers the MCP tools that list, instantiate and save prefabs, and the errors they answer.

## Tools

- `list_prefabs` lists the prefabs of the library.
- `instantiate_prefab(prefabId, parent, position, linked)` puts an instance of a prefab in the scene.
- `set_prefab_link(name, prefabId | unlink | revert)` links a node to a prefab, unlinks it, or gives it back to its prefab.
- `save_as_prefab(name, prefabId)` saves the selected node, or the node named by `name`, as a prefab.
- `save_ui_prefab` creates a UI prefab.

## Copies and linked instances

`instantiate_prefab` makes a **copy** unless told otherwise: the nodes are the scene's own, and editing the prefab later does not change them.

With `linked=true` the instance stays **linked** to the prefab. Use it for anything placed many times that you will want to change in one place: enemies, pickups, doors, props.

- The scene file keeps a linked instance as the prefab's id, its name, its position, rotation and scale, whether it is active, and what was changed in it.
- Loading the scene, in the editor and in the game, builds the instance from the prefab as its file is then. Edit the prefab and every linked instance in every scene follows.
- A mesh or a material the prefab names that the scene does not list is taken from the project's library when the instance is built. It is in the scene's list the next time the scene is saved. A piece of a model imported in pieces, such as a character with a skeleton, is taken by the piece's own mesh id.
- A behaviour in an instance starts like one in any other node: when the scene loads, once every node of the scene is there; when the instance is built while the game runs, once the instance is whole.
- When the scene loads, the colliders and characters inside an instance have their physics bodies before any behaviour starts, so a ray cast from `onStart` finds them.
- An instance is edited like any node. What you change in it or under it (a collider's size, a behaviour's field, a child moved) is its own and stays when the prefab changes. What you did not change follows the prefab.
- What the prefab's file does not say is not a change: a field a behaviour gained after the file was saved, or a value the file leaves out, follows the prefab when the prefab is saved with it.
- A child, an object or a behaviour added to an instance is kept after those of the prefab, each as one change. That holds for a node that has none of them in the prefab too: what the prefab gives that node later is in the instance, before what the instance added.
- A prefab can hold linked instances of other prefabs.

`set_prefab_link` works on a node that is already in the scene:

| Call | What it does |
| --- | --- |
| `set_prefab_link(name)` | Reads the link: `prefab`, `linked`, and `overrides`, how many changes the instance holds. |
| `set_prefab_link(name, prefabId="Enemy")` | Links the node to that prefab. What it holds that the prefab does not becomes its own changes. An instance that was never built, because its prefab was not in the project, is built from that prefab with the changes it held; `prefab_build_failed` when it cannot be. |
| `set_prefab_link(name, unlink=true)` | Makes it a copy: it stays as it is and no longer follows. An instance that was never built stays empty, and the changes it held are dropped. |
| `set_prefab_link(name, revert=true)` | Drops its changes: it is built again as the prefab is, at the same place. |

`get_node` shows `prefab` on a linked node. UI prefabs have no linked instances.

Limits:

- A change is kept by where it is in the prefab: the first child, the second object. A prefab whose children or objects are put in another order, or have one taken out of the middle, can leave an instance's changes on the wrong one. Add at the end, or `revert` the instances after such an edit.
- A linked instance whose prefab is no longer in the project loads as an empty node, says so in the log, and is saved as it was read.
- Renaming a prefab's id in the library links the instances of the open scene to the new id. The files of the other scenes keep the old one: their instances load empty until they are linked again.
- A prefab deleted from the library while a scene with its instances is open: those instances are saved as nodes of their own, and the log says so.

## Save a prefab

`save_as_prefab` needs a node that is not the root, or a widget if the prefab is a UI prefab.

Without `prefabId`:

- It creates a new id. If that id already exists, the file gets a `_2` suffix.
- With a UI widget selected, it saves a new UI prefab.

With the `prefabId` of a library prefab, it replaces that file and keeps the same id. The linked instances of that prefab in the open scene are built again from the new file, each keeping its own changes. Saving a linked instance over its own prefab is how an instance's changes are given to the prefab: that instance holds none afterwards.

## Errors

| Error | Cause |
| --- | --- |
| `prefab_not_found` | The id is not a prefab. |
| `prefab_is_ui` | The id is a UI prefab and the thing being saved is a world node. |
| `prefab_is_world` | The id is a world prefab and the selection is a widget. |
| `prefab_path` | The path is outside the project. |

## Edit a prefab

1. `edit_prefab(id, saveScene?)` opens a library prefab alone, as Edit Prefab in the asset panel does. The open scene is unloaded while the prefab is open. With unsaved changes in the scene the call answers `scene_dirty`: pass `saveScene=true` to save the scene first or `saveScene=false` to lose the changes.
2. Edit it. A world prefab comes as one node under the root, and every node tool works on it. A UI prefab opens as the UI document: use the `ui_*` tools.
3. `save_prefab_edit` writes the prefab to its file.
4. `close_prefab_edit(discard?)` leaves the edit and loads the scene that was open again. With unsaved changes in the prefab it answers `prefab_dirty`: save first, or pass `discard=true` to lose them.

While a prefab is open, `load_scene`, `new_scene`, the scene settings and the level script tools answer `prefab_edit_active`, and `save_scene` saves the prefab.

Copies already in saved scenes do not change. Linked instances follow the prefab when their scene is loaded again, which closing the prefab edit does for the scene that was open.

| Error | Cause |
| --- | --- |
| `prefab_not_found` | The id is not a prefab. |
| `prefab_edit_active` | A prefab is already open. |
| `scene_dirty` | The scene has unsaved changes and `saveScene` was not given. |
| `scene_save_failed` | The scene could not be saved. |
| `no_scene_path` | The open scene has never been saved. Open a saved scene first. |
| `prefab_edit_failed` | The file does not read, or an asset it names is missing. The mesh of a Mesh instances or a Virtual geometry object is not one of those: without it the prefab opens and that object draws nothing. |
| `not_editing_prefab` | `save_prefab_edit` or `close_prefab_edit` with no prefab open. |
| `prefab_needs_one_root` | A world prefab is one node with what hangs from it: delete or reparent the others. |
| `prefab_save_failed` | The prefab file could not be written. |
| `prefab_dirty` | `close_prefab_edit` with unsaved changes and without `discard`. |

## Imported characters

Do not use the catalog type `prefab` for an imported character with a skin. That character is a mesh asset.
