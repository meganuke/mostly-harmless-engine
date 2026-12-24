# Tool index

This file lists every MCP tool of the editor, grouped by subject. The arguments of each tool are in its own description and in `docs/editor-mcp.md`.

## Help

`guide` returns this guide and does not call the editor. `guide()` returns the index, `guide(topic="ui")` returns one topic, and `guide(topic="all")` returns every topic.

## Scene

`ping`, `get_project_info`, `set_build_settings`, `get_scene_state`, `list_nodes`, `get_node`, `get_selection`, `select_node`, `frame_node`, `set_editor_view`, `create_node`, `create_nodes`, `delete_node`, `rename_node`, `reparent_node`, `duplicate_node`, `set_active`, `set_transform`, `save_scene`, `load_scene`, `new_scene`, `capture_viewport`, `set_scene_pool`, `undo`, `redo`.

## Look

`set_visual_style`, `set_scene_settings`, `set_environment`, `set_light`, `set_camera`, `set_ghost`, `set_reactive_fog`.

## Assets

`list_assets`, `get_asset`, `get_mesh_bounds`, `list_meshes`, `list_materials`, `list_prefabs`, `list_clips`, `import_asset`, `import_texture`, `import_effekseer`, `reimport_asset`, `set_mesh_virtual`, `delete_asset`, `assign_mesh_material`, `create_material`, `set_library_material`, `set_material_shader`, `set_material_texture`, `set_material_property`, `get_material_property`, `using_material_instance`.

## World

`set_terrain`, `set_particle`, `set_line`, `set_city_builder`, `set_sprite`, `set_tilemap`, `set_sound`, `set_animator`, `set_collider`, `get_physics_layers`, `set_physics_layers`, `set_character`, `set_cloth`, `set_rope`, `set_joint`, `set_vehicle`, `set_soft_body`, `set_destructible`, `set_ragdoll`, `set_spring_bones`, `set_tail_animator`, `set_wind`, `skin_mesh_chain`, `set_swarm`, `set_swarm_spawner`, `set_mesh_instances`, `set_virtual_geometry`, `set_navigation`, `set_nav_agent`, `set_dungeon_builder`, `set_expression_rig`, `import_puppet`, `puppet_edit`, `set_puppet`, `set_liquid_volume`, `set_liquid_emitter`, `set_liquid_surface`.

## Prefabs

`instantiate_prefab`, `set_prefab_link`, `save_as_prefab`, `edit_prefab`, `save_prefab_edit`, `close_prefab_edit`. `list_prefabs` is under Assets and `save_ui_prefab` under UI.

## UI

`ui_new`, `ui_open`, `ui_save`, `ui_set_doc`, `ui_list_widgets`, `ui_create`, `ui_set`, `ui_get`, `ui_select`, `ui_delete`, `ui_create_atlas`, `ui_list_atlases`, `ui_atlas_set`, `ui_atlas_set_sprite`, `ui_atlas_delete_sprite`, `save_ui_prefab`.

## Game code and input

`list_behaviour_types`, `reload_behaviours`, `list_node_behaviours`, `attach_behaviour`, `remove_behaviour`, `set_behaviour_field`, `get_level_script`, `set_level_script`, `set_level_script_field`, `get_session_scripts`, `set_session_scripts`, `list_input_actions`, `set_input_action`, `remove_input_action`.

## Running game

`play_game`, `stop_game`, `get_game_state`, `game_command`.

## Localization

`get_localization`, `set_localization`, `remove_language`.

## Video

`import_video`, `set_video_player`, and the video fields of `ui_create` and `ui_set`.

## Camera screens

`set_camera_screen`: a mesh that shows what another camera of the scene sees (topic `lights-camera`).
