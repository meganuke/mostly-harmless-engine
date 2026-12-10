# Prefabs

This file covers the MCP tools that list, instantiate and save prefabs, and the errors they answer.

## Tools

- `list_prefabs` lists the prefabs of the library.
- `instantiate_prefab(prefabId, parent, position)` puts an instance of a prefab in the scene.
- `save_as_prefab(name, prefabId)` saves the selected node, or the node named by `name`, as a prefab.
- `save_ui_prefab` creates a UI prefab.

## Save a prefab

`save_as_prefab` needs a node that is not the root, or a widget if the prefab is a UI prefab.

Without `prefabId`:

- It creates a new id. If that id already exists, the file gets a `_2` suffix.
- With a UI widget selected, it saves a new UI prefab.

With the `prefabId` of a library prefab, it replaces that file and keeps the same id.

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

Instances already in saved scenes are copies and do not change.

| Error | Cause |
| --- | --- |
| `prefab_not_found` | The id is not a prefab. |
| `prefab_edit_active` | A prefab is already open. |
| `scene_dirty` | The scene has unsaved changes and `saveScene` was not given. |
| `scene_save_failed` | The scene could not be saved. |
| `no_scene_path` | The open scene has never been saved. Open a saved scene first. |
| `prefab_edit_failed` | The file does not read, or an asset it names is missing. |
| `not_editing_prefab` | `save_prefab_edit` or `close_prefab_edit` with no prefab open. |
| `prefab_needs_one_root` | A world prefab is one node with what hangs from it: delete or reparent the others. |
| `prefab_save_failed` | The prefab file could not be written. |
| `prefab_dirty` | `close_prefab_edit` with unsaved changes and without `discard`. |

## Imported characters

Do not use the catalog type `prefab` for an imported character with a skin. That character is a mesh asset.
