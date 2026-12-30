"""stdio MCP server that forwards typed tools to the live Editor over TCP."""

from __future__ import annotations

import json
from pathlib import Path
from typing import Any

from mcp.server.fastmcp import FastMCP

from mh_editor_mcp.client import EditorNotConnected, EditorTimeout, call_editor, tool_result

_INSTRUCTIONS = """Tools that change the project the Mostly Harmless editor has open.

- Call `guide` first. It returns how to work and a list of topics; `guide(topic="ui")` returns one topic.
- The editor has to be running with the project open. `not_connected` means it is not: ask the user to open it. Do not start or stop the editor or the game yourself.
- Change scenes, materials, prefabs and UI with the tools, not by editing their JSON files. The editor holds the open scene in memory and saves over the file.
- Read a tool's schema before calling it and pass only the arguments it declares.
- `save_scene` writes the open scene. Look at the result with `capture_viewport` before reporting it done.
"""

mcp = FastMCP("mostly-harmless-editor", instructions=_INSTRUCTIONS)


# Model and image cooks can outlast the 8s command timeout. Stay above the editor's 120s import wait.
IMPORT_CALL_TIMEOUT_S = 130.0
# A large interior is hundreds of nodes. Stay above the editor's 60s batch wait.
BATCH_CALL_TIMEOUT_S = 70.0
# Behaviours → Reload reconfigures cmake and builds GameBehaviours. Stay above the editor's 300s wait.
BEHAVIOUR_CALL_TIMEOUT_S = 310.0


def _guide_dir() -> Path | None:
    here = Path(__file__).resolve()
    for parent in here.parents:
        candidate = parent / "docs" / "guide"
        if (candidate / "index.md").is_file():
            return candidate
    return None


def _guide_topics(folder: Path) -> list[str]:
    return sorted(p.stem for p in folder.glob("*.md") if p.stem != "index")


def _guide_text(topic: str) -> str:
    folder = _guide_dir()
    if folder is None:
        return json.dumps({"error": "guide_missing", "detail": "docs/guide/index.md"})
    name = topic.strip().lower()
    if name.endswith(".md"):
        name = name[:-3]
    if name in ("", "index"):
        return (folder / "index.md").read_text(encoding="utf-8")
    topics = _guide_topics(folder)
    if name == "all":
        parts = [(folder / "index.md").read_text(encoding="utf-8")]
        parts += [(folder / f"{t}.md").read_text(encoding="utf-8") for t in topics]
        return "\n\n".join(part.rstrip() for part in parts) + "\n"
    if name not in topics:
        return json.dumps({"error": "topic_not_found", "detail": topic, "topics": topics})
    return (folder / f"{name}.md").read_text(encoding="utf-8")


def _call(
    command_type: str,
    params: dict[str, Any] | None = None,
    timeout: float | None = None,
) -> str:
    try:
        if timeout is None:
            return tool_result(call_editor(command_type, params))
        return tool_result(call_editor(command_type, params, timeout=timeout))
    except EditorTimeout as exc:
        return json.dumps({"error": "editor_timeout", "detail": str(exc)})
    except EditorNotConnected as exc:
        return json.dumps({"error": "not_connected", "detail": str(exc)})


@mcp.tool()
def guide(topic: str = "") -> str:
    """Return the guide for agents (docs/guide/). Does not call the editor.

    With no topic: how to work with the editor, and the list of topics. With a topic
    (for example "ui", "physics", "build"): that topic. "all" returns every topic in one
    text, which is long. An unknown topic answers topic_not_found with the valid names.
    """
    return _guide_text(topic)


@mcp.resource("mh-guide://{topic}", mime_type="text/markdown")
def guide_resource(topic: str) -> str:
    """One topic of the guide for agents; "index" is the entry page."""
    return _guide_text(topic)


@mcp.tool()
def ping() -> str:
    """Health check. Returns pong when Editor MCP is listening; not_connected otherwise."""
    return _call("ping")


@mcp.tool()
def list_nodes() -> str:
    """List all nodes in the live Editor scene (name, path, parent, object kinds, meshId/materialId/clip/textureFile when present)."""
    return _call("list_nodes")


@mcp.tool()
def get_selection() -> str:
    """Return the currently selected node name, or null."""
    return _call("get_selection")


@mcp.tool()
def select_node(name: str) -> str:
    """Select a node by path (preferred, e.g. Root/Child) or unique bare name."""
    return _call("select_node", {"name": name})


@mcp.tool()
def set_editor_view(
    mode: str | None = None,
    target: list[float] | None = None,
    distance: float | None = None,
    height: float | None = None,
    grid: bool | None = None,
    gridSize: float | None = None,
    snap: bool | None = None,
) -> str:
    """Set the editor viewport's own camera: the 2D view or the orbit view, and where it looks.

    mode "2d" looks straight at the XY plane with no perspective (for 2D scenes: tile maps,
    sprites); "3d" is the orbit view. Another value is bad_mode. target = [x, y, z] is the
    point looked at (bad_target). distance is how far the orbit camera is from it; height is,
    in place of a distance, how much of the world's height the view shows at the target, which
    is what frames a 2D level: height=20 shows 20 units from bottom to top (bad_distance,
    bad_height: both over 0). Omitted fields stay. With nothing given it reads the view.
    grid true draws, in the 2D view, lines on the XY plane every gridSize units (over 0, 1 as the
    editor starts; held to 0.01..1024), and snap true keeps what the person moves with the arrows
    or drops on the viewport on those lines (bad_grid, bad_grid_size, bad_snap). Neither changes
    what tools do: set_transform puts a node where it is told. The grid is not in capture_viewport's
    picture. The reply has mode, target, distance, height, grid, gridSize and snap.
    This is the editor's camera, not the game's: the game draws with the scene's Camera node.
    Call capture_viewport after it returns to see the result.
    """
    params: dict[str, Any] = {}
    for key, val in (
        ("mode", mode),
        ("target", target),
        ("distance", distance),
        ("height", height),
        ("grid", grid),
        ("gridSize", gridSize),
        ("snap", snap),
    ):
        if val is not None:
            params[key] = val
    return _call("set_editor_view", params)


@mcp.tool()
def frame_node(name: str) -> str:
    """Move the editor camera onto a node, the same as selecting it and pressing F.

    Selects the node and looks at its world position from 5 units. name is a path
    (Root/Child) or a unique bare name. The picture capture_viewport saves is the
    frame already drawn, so call capture_viewport after this returns.
    """
    return _call("frame_node", {"name": name})


@mcp.tool()
def create_node(
    kind: str = "empty",
    name: str = "",
    parent: str = "",
    meshId: str = "",
    materialId: str = "",
) -> str:
    """Create a node. kind: empty|light|camera|particles|line|reactiveFog|cloth|rope|springBones|tailAnimator|wind|swarm|swarmSpawner|meshInstances|destructible|navigation|dungeonBuilder|liquidVolume|liquidEmitter|liquidSurface|expressionRig|videoPlayer|cameraScreen|puppet|terrain|sound|animator|sprite|tilemap|collider|character|cube|pyramid|sphere|cone|mesh.

    kind=mesh requires meshId (library mesh). The id of a skinned character makes one plain
    node with that id, not the character's tree: duplicate_node the tree the import placed.
    kind=particles creates a Particle system (configure with set_particle).
    kind=cloth creates a Cloth (a 2 x 2 m sheet pinned along its top; configure with set_cloth) and kind=rope a Rope
    (3 m, free end; configure with set_rope). kind=ragdoll creates a Ragdoll with its bones found by name (parent = the character; configure with set_ragdoll). kind=springBones creates Spring bones (parent = the character;
    configure with set_spring_bones). kind=tailAnimator creates a Tail animator (parent = the character; configure with
    set_tail_animator). kind=wind creates the scene's Wind (configure with set_wind).
    kind=swarm creates a Swarm (a crowd simulated on the GPU; configure with set_swarm) and kind=swarmSpawner a Swarm
    spawner (parent = the swarm's node or one under it; configure with set_swarm_spawner).
    kind=meshInstances creates Mesh instances (one mesh drawn many times in one call; fill with set_mesh_instances).
    kind=destructible puts a Destructible on the parent node itself (parent is required): the meshes under it
    become the blocks of something that breaks when the game runs (configure with set_destructible).
    kind=virtualGeometry creates a Virtual geometry (a dense mesh drawn by clusters, at the detail the view needs;
    configure with set_virtual_geometry; its mesh needs set_mesh_virtual first).
    kind=navigation creates a Navigation (the walkable floor of the scene, measured from its colliders; configure
    with set_navigation) and kind=dungeonBuilder a Dungeon builder (a level built out of room prefabs; configure
    and generate with set_dungeon_builder). kind=cityBuilder creates a City builder (a city seen from above
    built out of building prefabs; configure and generate with set_city_builder).
    kind=liquidVolume creates a Liquid volume (a liquid of particles simulated on the GPU; configure with
    set_liquid_volume), kind=liquidEmitter a tap or a drain for it (parent = the volume's node or one under it;
    configure with set_liquid_emitter) and kind=liquidSurface a sheet of water with waves (configure with
    set_liquid_surface).
    kind=expressionRig puts an Expression rig on the parent node itself, the root of a character (configure with
    set_expression_rig).
    kind=videoPlayer puts a Video player on the parent node itself, the one with the screen's mesh: the video goes
    in the albedo of its materials (configure with set_video_player; bring videos in with import_video).
    kind=cameraScreen puts a Camera screen on the parent node itself, the one with the screen's mesh: what another
    camera of the scene sees goes in the albedo of its materials (configure with set_camera_screen).
    kind=puppet creates a Puppet, a 2D character drawn from a .mhpuppet file, with the Expression rig that moves it
    (give it its file with set_puppet; make a file from a layered drawing with import_puppet).
    kind=reactiveFog creates a Reactive fog box (configure with set_reactive_fog). kind=terrain creates Terrain (configure with set_terrain). kind=collider/character attach to parent.
    """
    params: dict[str, Any] = {"kind": kind}
    if name:
        params["name"] = name
    if parent:
        params["parent"] = parent
    if meshId:
        params["meshId"] = meshId
    if materialId:
        params["materialId"] = materialId
    return _call("create_node", params)


@mcp.tool()
def create_nodes(nodes: list[dict[str, Any]]) -> str:
    """Create many mesh nodes in one call. Each item is name, mesh or meshId, material or materialId, parent, and position/euler/scale.

    parent empty uses the current selection, or the scene root when nothing is selected.
    A parent created earlier in the same list can be named, or given as a path (Root/Group).
    One bad item is reported in the result and does not cancel the rest. Up to 2048 items.
    Refuses while prefab edit is open.

    This engine is Y-up, right-handed, forward -Z. Euler is Y then X then Z, in degrees.
    FBX import keeps the file axes (no MakeLeftHanded). A left-handed engine negates X on
    FBX import. For an FBX placed in one, send position (-x, y, z). Its quaternion
    (x, y, z, w) becomes (x, -y, -z, w), then YXZ euler. Do not negate one euler component.
    Scale stays (x, y, z). A Z flip leaves pieces yawed 180 degrees. Identity rotation hides
    that. Compare two pieces that face each other. .blend is a different axis and not this rule.
    """
    return _call("create_nodes", {"nodes": nodes}, timeout=BATCH_CALL_TIMEOUT_S)


@mcp.tool()
def delete_node(name: str) -> str:
    """Delete a non-root node by path (preferred) or unique bare name."""
    return _call("delete_node", {"name": name})


@mcp.tool()
def set_transform(
    name: str,
    position: list[float] | None = None,
    euler: list[float] | None = None,
    scale: list[float] | None = None,
) -> str:
    """Set local position / euler degrees / scale on a node. Arrays are [x,y,z]."""
    params: dict[str, Any] = {"name": name}
    if position is not None:
        params["position"] = position
    if euler is not None:
        params["euler"] = euler
    if scale is not None:
        params["scale"] = scale
    return _call("set_transform", params)


@mcp.tool()
def set_light(
    name: str,
    lightType: str = "",
    color: list[float] | None = None,
    intensity: float | None = None,
    range: float | None = None,
    innerCone: float | None = None,
    outerCone: float | None = None,
    castShadows: bool | None = None,
    shadowType: str = "",
    shadowStrength: float | None = None,
    shadowQuality: str = "",
    angularDiameter: float | None = None,
    shafts: float | None = None,
) -> str:
    """Set light properties on a node that already has a Light. lightType: point|directional|spot.

    shadowType is hard or soft (bad_shadow_type otherwise), shadowStrength 0 to 1, and
    shadowQuality low, medium or high (bad_shadow_quality), the light's own filter:
    Low, Medium and High are 4, 8 and 16 taps on a cascade or a spot and 4, 4 and 8 on a
    point light, whose taps turn with the pixel and whose receiver moves off its surface
    by the slope as the cascades' does. angularDiameter is how wide a directional light
    looks in the sky, in degrees across, 0 to 20 (2 by default, about four suns; the real
    sun is 0.53; not a number is bad_angular_diameter): only the sun's contact-hardening
    shadow at Soft High reads it, whose penumbra widens by the tangent of half that angle
    per metre from the occluder, up to 12.5 cm. Saved in the scene for a directional
    light. shafts is how much of a point or spot light the air scatters, 0 to 16 (0 by
    default, none; not a number is bad_shafts): a glow round the light, cut into beams by
    what casts its shadow when the light casts one. It needs the scene's light shafts on
    (set_scene_settings lightShafts), whose density, distance and anisotropy it shares,
    and their intensity multiplies it. The six nearest such lights of a frame light the
    air. A directional light does not read it: the sun's beams are the scene's. OpenGL,
    Vulkan and WebGPU.
    """
    params: dict[str, Any] = {"name": name}
    if lightType:
        params["lightType"] = lightType
    if color is not None:
        params["color"] = color
    if intensity is not None:
        params["intensity"] = intensity
    if range is not None:
        params["range"] = range
    if innerCone is not None:
        params["innerCone"] = innerCone
    if outerCone is not None:
        params["outerCone"] = outerCone
    if castShadows is not None:
        params["castShadows"] = castShadows
    if shadowType:
        params["shadowType"] = shadowType
    if shadowStrength is not None:
        params["shadowStrength"] = shadowStrength
    if shadowQuality:
        params["shadowQuality"] = shadowQuality
    if angularDiameter is not None:
        params["angularDiameter"] = angularDiameter
    if shafts is not None:
        params["shafts"] = shafts
    return _call("set_light", params)


@mcp.tool()
def set_camera(
    name: str,
    fov: float | None = None,
    near: float | None = None,
    far: float | None = None,
    priority: int | None = None,
    enabled: bool | None = None,
    cullingMask: int | None = None,
    background: list[float] | None = None,
    makeMain: bool = False,
    projection: str = "",
    orthoSize: float | None = None,
    pixelsPerUnit: float | None = None,
    integerZoom: int | None = None,
    depthOfField: dict[str, Any] | None = None,
    vignette: dict[str, Any] | None = None,
    drawToFarPlane: bool | None = None,
) -> str:
    """Set camera properties on a node that already has a Camera.

    drawToFarPlane (false by default): off, the picture ends a little before the far plane,
    where a surface's depth is next to nothing: 91 m away with near 0.1 and far 100, 500 m
    with far 1000, never past 1000 m with near 0.1; what is farther gets the background. On,
    everything up to the far plane is drawn, lit, fogged and mirrored. The reply carries it.

    projection is "perspective", "orthographic", or "ortho". Empty leaves it unchanged.
    orthoSize is half the vertical view in world units. Perspective stays the default.
    pixelsPerUnit is how many art pixels make one world unit. 0 uses orthoSize.
    integerZoom is a whole number of screen pixels per art pixel, from 1 to 16.
    A non-number pixelsPerUnit is bad_pixels_per_unit. A non-integer integerZoom is bad_integer_zoom.
    Those errors change nothing. The editor view stays perspective. The game uses this camera.

    depthOfField puts the lens blur on the camera: an object with any of enabled (bool,
    default true), focusDistance (metres along the view to what is sharp, default 8),
    focusRange (metres either side of it that stay sharp, default 2), blurRange (metres past
    that band over which the blur reaches its widest, default 8), maxBlur (radius of the
    widest blur in pixels of a picture 1080 lines high, 0 to 12, default 6; the pass costs
    more the wider it is), nearBlurRange (the same as blurRange for what is nearer than the
    sharp band; 0, the default, is the same as blurRange; a shorter range is the wide blur of
    something close to the lens), focusNode (a node by name or path the focus follows: the
    focus distance is then how far along the view that node is, and focusDistance is used while
    it is not found; "" for none). A perspective camera only. vignette darkens the corners of the
    picture: an object with any of enabled (bool, default true) and strength (0 to 1, the
    share of the light lost in a corner, default 0.3). A wrong type is bad_depth_of_field or
    bad_vignette and changes nothing. Both need the camera's post-processing on, and a
    renderer of OpenGL or Vulkan. The reply carries both.
    """
    params: dict[str, Any] = {"name": name, "makeMain": makeMain}
    if fov is not None:
        params["fov"] = fov
    if near is not None:
        params["near"] = near
    if far is not None:
        params["far"] = far
    if priority is not None:
        params["priority"] = priority
    if enabled is not None:
        params["enabled"] = enabled
    if cullingMask is not None:
        params["cullingMask"] = cullingMask
    if background is not None:
        params["background"] = background
    if projection:
        params["projection"] = projection
    if orthoSize is not None:
        params["orthoSize"] = orthoSize
    if pixelsPerUnit is not None:
        params["pixelsPerUnit"] = pixelsPerUnit
    if integerZoom is not None:
        params["integerZoom"] = integerZoom
    if depthOfField is not None:
        params["depthOfField"] = depthOfField
    if vignette is not None:
        params["vignette"] = vignette
    if drawToFarPlane is not None:
        params["drawToFarPlane"] = drawToFarPlane
    return _call("set_camera", params)


@mcp.tool()
def assign_mesh_material(
    name: str,
    meshId: str | None = None,
    materialId: str | None = None,
) -> str:
    """Assign mesh and/or material on a node (path or unique name).

    Omit materialId to leave the material unchanged. Pass materialId="" to clear.
    Omit meshId to leave the mesh unchanged.
    """
    params: dict[str, Any] = {"name": name}
    if meshId is not None:
        params["meshId"] = meshId
    if materialId is not None:
        params["materialId"] = materialId
    return _call("assign_mesh_material", params)


@mcp.tool()
def set_ghost(
    name: str,
    amount: float | None = None,
    color: list[float] | None = None,
) -> str:
    """Set Ghost on the first mesh of a node. This is the mesh shell, not the sprite effect named ghost.

    amount is clamped to 0..1. 0 draws the solid mesh. 1 drops the solid from the view and draws a shell:
    the center stays faint and the rim marks the silhouette. The shadow pass ignores amount.
    color is [r, g, b] and tints the rim. The fill keeps the albedo.
    An omitted field stays. A non-number amount is bad_ghost and the mesh does not change.
    A color that is not three numbers is bad_color and the mesh does not change.
    A node with no mesh is no_mesh_object.
    get_node and list_nodes include ghost when it is not 0 and ghostColor when it is not white.
    Save the scene so scene.json keeps those keys.
    Dissolve, fresnel, decal, highlight, outline, and water still have no per-mesh command.
    """
    params: dict[str, Any] = {"name": name}
    if amount is not None:
        params["amount"] = amount
    if color is not None:
        params["color"] = color
    return _call("set_ghost", params)


@mcp.tool()
def save_scene() -> str:
    """Save the live Editor scene to its source path (same as File → Save).

    The scene's UI document is written with it. When that cannot be written (a sprite with no atlas)
    the scene is still saved and the answer is ui_not_saved, with the file; the log says why.
    """
    return _call("save_scene")


@mcp.tool()
def list_behaviour_types() -> str:
    """List registered Behaviour typeIds, display names, and FieldDesc fields."""
    return _call("list_behaviour_types")


@mcp.tool()
def reload_behaviours() -> str:
    """Compile the open project's Behaviours solution and reload that DLL.

    Same as Behaviours → Reload. Does not reconfigure the engine.
    Blocks until cmake finishes. The editor window does not draw during the build.
    Returns the registered type ids. Does not copy the DLL into the packaged game.
    A compile that is already running returns already_compiling.
    """
    return _call("reload_behaviours", timeout=BEHAVIOUR_CALL_TIMEOUT_S)


@mcp.tool()
def undo(steps: int = 1) -> str:
    """Take back the last change to the open scene or UI document, as Ctrl+Z does.

    A step is what one frame of the editor changed: one tool call, or several that landed in the same
    frame. steps (1 to 64) takes back that many. Opening or saving a scene, and entering or leaving a
    prefab edit, empty the list. The asset library, project settings and input actions are not in it.
    Returns done (how many were taken back; 0 when there was nothing), undoSteps and redoSteps left,
    and dirty. Errors: gesture_active (someone is dragging a handle or typing in a field), no_history,
    bad_steps.
    """
    return _call("undo", {"steps": steps})


@mcp.tool()
def redo(steps: int = 1) -> str:
    """Put back what undo took back, as Ctrl+Y does. A new change empties the list of what can be put
    back. Returns and errors as undo."""
    return _call("redo", {"steps": steps})


@mcp.tool()
def edit_prefab(id: str, saveScene: bool | None = None) -> str:
    """Open a library prefab alone to edit it, as the asset panel's Edit Prefab does.

    The open scene is unloaded while the prefab is open and read again from its file by
    close_prefab_edit. With unsaved changes in the scene the call answers scene_dirty: pass
    saveScene=True to save it first or saveScene=False to lose them.
    A world prefab comes as one node under the root (the answer's root); every node tool works on it
    (list_nodes, set_transform, create_node with parent, set_collider...). A UI prefab opens as the UI
    document (ui=true): use the ui_* tools. While a prefab is open, load_scene, new_scene, the scene
    settings and the level script tools answer prefab_edit_active, and save_scene saves the prefab.
    Then save_prefab_edit, then close_prefab_edit. Instances already in saved scenes are copies and do
    not change.
    Errors: prefab_not_found, prefab_edit_active, scene_dirty, scene_save_failed, no_scene_path (open a
    saved scene first), prefab_edit_failed (the file does not read, or an asset it names is missing).
    """
    params: dict[str, Any] = {"id": id}
    if saveScene is not None:
        params["saveScene"] = saveScene
    return _call("edit_prefab", params)


@mcp.tool()
def save_prefab_edit() -> str:
    """Write the prefab being edited to its file. Errors: not_editing_prefab, prefab_needs_one_root (a
    world prefab is one node with what hangs from it: delete or reparent the others), prefab_save_failed."""
    return _call("save_prefab_edit")


@mcp.tool()
def close_prefab_edit(discard: bool = False) -> str:
    """Leave the prefab edit and load the scene that was open again. With unsaved changes in the
    prefab the call answers prefab_dirty: save_prefab_edit first, or discard=True to lose them.
    Returns the scene's path and sceneReloaded (false when that scene had never been saved: an empty
    scene is left). Errors: not_editing_prefab, prefab_dirty."""
    return _call("close_prefab_edit", {"discard": discard})


@mcp.tool()
def play_game(port: int | None = None, livePreview: bool | None = None) -> str:
    """Start the game on the open project, as the Play button does, and connect the editor to it.

    livePreview=true turns live preview on (false turns it off; left out, it stays): from then on
    every save_scene makes the running game load that scene again from its file, so what was
    changed in the editor is on the game's window a moment later. The scene starts over each time.
    A value that is not a bool is bad_livePreview.

    It runs the engine's Game.exe of the editor's own build with --debug-port and the project's folder,
    from the files on disk: save_scene first. The call answers at once; starting takes several
    seconds (textures are compressed first when the project asks for it). Call get_game_state until
    connected is true, then game_command. If a game already listens on the port, it only connects.
    port: the game's debug port (1314 by default; not the editor's MCP port).
    Returns the state, as get_game_state. Errors: no_project, bad_port.
    """
    params: dict[str, Any] = {}
    if port is not None:
        params["port"] = port
    if livePreview is not None:
        params["livePreview"] = livePreview
    return _call("play_game", params)


@mcp.tool()
def stop_game() -> str:
    """Close the game that play_game or the Play button started, and drop the connection. A game
    started some other way is left running and only disconnected. Returns the state."""
    return _call("stop_game")


@mcp.tool()
def get_game_state() -> str:
    """Where Play is: connected (the editor talks to a running game), loading (the game answers
    nothing for now and the editor waits for it: it is loading a scene it was told to reload, or
    is busy with something of its own, such as loading its next scene), starting, startedByEditor
    (the game's process is the editor's), port, status (the text the Remote debugger shows, which
    says why a start failed) and runState."""
    return _call("get_game_state")


@mcp.tool()
def game_command(command: dict[str, Any], timeoutMs: int | None = None) -> str:
    """Send one command to the running game over the editor's connection (the game takes one client,
    and after play_game that is the editor). command is the JSON the game's debug port takes, with its
    type: ping, stats, log, frame, set_frame, list_nodes, behaviours, set_node, set_field, pause,
    resume, step, input, screenshot, language, cutscene, video, ragdoll, replay, reload_behaviours,
    reload_scene ({"type": "reload_scene"} loads again the scene the game shows from its file; with
    "scene": "level2.json" it loads that one; the game answers nothing else until the scene is
    loaded, and a command sent meanwhile waits up to timeoutMs and then answers game_loading, with
    the connection kept; get_game_state has loading true until then).
    The guide's section on the game's debug port describes each.
    {"type": "screenshot", "path": "shots/a.png"} writes a PNG of the frame the game presents, UI
    included (a relative path is inside the project). {"type": "log", "after": n} reads the log.
    {"type": "input", ...} replaces the next device sample.
    timeoutMs: how long to wait for the answer (3000 by default, 100 to 30000). The editor does not
    draw while it waits. A game that does not answer in that time is busy: the command answers
    debug_timeout, the connection stays, and until the game answers again get_game_state has
    loading true and a command answers game_loading. The command that was not answered may still
    run when the game is back. The game's port gives a command up after 7 s: a longer timeoutMs
    answers debug_timeout too, and that command does not run. A reload_scene that answered
    debug_timeout is carried out either way: late by the game, or told again once it answers.
    Returns response, the game's answer. Errors: game_not_connected, bad_command_type,
    command_required, debug_timeout, game_loading, or the game's own error.
    """
    params: dict[str, Any] = {"command": command}
    if timeoutMs is not None:
        params["timeoutMs"] = timeoutMs
    return _call("game_command", params, timeout=40.0)


@mcp.tool()
def set_animator(
    name: str,
    attach: bool = False,
    clip: str | None = None,
    loop: bool | None = None,
    speed: float | None = None,
    playing: bool | None = None,
    time: float | None = None,
    alwaysAnimate: bool | None = None,
    play: bool = False,
) -> str:
    """Animator on a node: it plays a clip on the skinned character it belongs to.

    The Animator is a child of the character's root: create_node(kind="animator", parent=<the
    character>) makes that node, and attach=True puts one on the named node itself.
    clip is a clip file ("Content/Hero_idle.mhclip"; list_clips lists them; "" for none), loop,
    speed (1 is the clip's own), playing (false holds the pose), time in seconds (a seek; events it
    jumps over are not published), alwaysAnimate (posed every frame whatever the project's LOD says:
    the player). play=True rewinds and plays. The clip graph (states and transitions) is built by a
    behaviour and is not saved.
    Errors: no_animator_on_node, bad_<field>.
    """
    params: dict[str, Any] = {"name": name}
    if attach:
        params["attach"] = True
    if play:
        params["play"] = True
    for key, val in (
        ("clip", clip),
        ("loop", loop),
        ("speed", speed),
        ("playing", playing),
        ("time", time),
        ("alwaysAnimate", alwaysAnimate),
    ):
        if val is not None:
            params[key] = val
    return _call("set_animator", params)


@mcp.tool()
def set_line(
    name: str,
    positions: list[list[float]] | None = None,
    width: float | None = None,
    startWidth: float | None = None,
    endWidth: float | None = None,
    color: list[float] | None = None,
    startColor: list[float] | None = None,
    endColor: list[float] | None = None,
    loop: bool | None = None,
    useWorldSpace: bool | None = None,
) -> str:
    """Line on a node (create_node(kind="line")): a ribbon through a list of points that faces the camera.

    positions replaces the points, [[x, y, z], ...], 256 at most, in the node's space, or in the world's with
    useWorldSpace. width sets both ends, startWidth and endWidth each one, in metres. color sets both
    ends, startColor and endColor each one, [r, g, b] or [r, g, b, a]. loop joins the last point to
    the first.
    Errors: no_line_on_node, bad_positions, bad_<field>.
    """
    params: dict[str, Any] = {"name": name}
    for key, val in (
        ("positions", positions),
        ("width", width),
        ("startWidth", startWidth),
        ("endWidth", endWidth),
        ("color", color),
        ("startColor", startColor),
        ("endColor", endColor),
        ("loop", loop),
        ("useWorldSpace", useWorldSpace),
    ):
        if val is not None:
            params[key] = val
    return _call("set_line", params)


@mcp.tool()
def get_physics_layers() -> str:
    """The project's collision layers: each with its index, name, builtin, and collides (the names of
    the layers it collides with). saved is false while project.json has no physics block and the
    five builtin layers apply."""
    return _call("get_physics_layers")


@mcp.tool()
def set_physics_layers(
    add: list[str] | None = None,
    remove: list[str | int] | None = None,
    rename: list[dict[str, Any]] | None = None,
    pairs: list[dict[str, Any]] | None = None,
) -> str:
    """Change the project's collision layers and which collide, and save project.json (Project
    Settings, Physics). The game reads it the next time it opens the project.

    Applied in this order: remove (names or indices; its index stays empty), add (names, up to 32
    layers; a new layer collides with Default, Environment and Characters), rename ([{"layer": name
    or index, "name": new name}]), pairs ([{"a": layer, "b": layer, "collide": true or false}], both
    ways at once). The five builtin layers are neither removed nor renamed. A call that is refused
    changes nothing. Unsaved edits in the Physics tab are replaced by what is saved.
    Returns the layers, as get_physics_layers. Errors: bad_layer, builtin_layer, bad_add, bad_rename,
    bad_pairs, no_project, save_failed, or a sentence that says what is wrong with a name.
    """
    params: dict[str, Any] = {}
    for key, val in (("remove", remove), ("add", add), ("rename", rename), ("pairs", pairs)):
        if val is not None:
            params[key] = val
    return _call("set_physics_layers", params)


@mcp.tool()
def list_node_behaviours(name: str) -> str:
    """List behaviours on a node (path or unique name; live + unknown stubs)."""
    return _call("list_node_behaviours", {"name": name})


@mcp.tool()
def attach_behaviour(name: str, typeId: str, fields: dict[str, Any] | None = None) -> str:
    """Attach a Behaviour type to a node by path/unique name (rejects duplicates). Optional fields JSON."""
    params: dict[str, Any] = {"name": name, "typeId": typeId}
    if fields:
        params["fields"] = fields
    return _call("attach_behaviour", params)


@mcp.tool()
def remove_behaviour(name: str, typeId: str) -> str:
    """Remove a behaviour (or unknown stub) of typeId from a node."""
    return _call("remove_behaviour", {"name": name, "typeId": typeId})


@mcp.tool()
def set_behaviour_field(name: str, typeId: str, field: str, value: Any) -> str:
    """Set one FieldDesc-typed behaviour field on a node (bool/int/float/string/vec3/enum).

    The node must already have that behaviour. A level script has no node;
    use set_level_script_field.
    """
    return _call(
        "set_behaviour_field",
        {"name": name, "typeId": typeId, "field": field, "value": value},
    )


@mcp.tool()
def get_level_script() -> str:
    """Read the scene level script type id and its fields.

    The level script is the session behaviour stored on the scene. It has no
    node. fields are the values the game applies, including defaults for keys
    the file left out. loaded is false when that type is not in the current
    GameBehaviours DLL. Refuses while prefab edit is open.
    """
    return _call("get_level_script")


@mcp.tool()
def set_level_script(typeId: str, fields: dict[str, Any] | None = None) -> str:
    """Set or clear the scene level script. Saves with the scene, not immediately.

    typeId is a registered behaviour id, or "" to clear it. An unknown id is
    type_not_found and the current script stays. Choosing a different type
    stores that behaviour's default fields, then applies fields when passed.
    The same type with no fields leaves the stored values. The same type with
    fields updates those keys and keeps the rest. Save the scene so scene.json
    keeps levelScript and levelScriptFields. Refuses while prefab edit is open.
    """
    params: dict[str, Any] = {"typeId": typeId}
    if fields is not None:
        params["fields"] = fields
    return _call("set_level_script", params)


@mcp.tool()
def set_level_script_field(field: str, value: Any) -> str:
    """Set one field on the scene level script. Same value kinds as set_behaviour_field.

    There is no node. The current level script must be loaded. An empty level
    script is level_script_required. An unknown field is field_not_found.
    Other fields stay. Save the scene so scene.json keeps the value. Refuses
    while prefab edit is open.
    """
    return _call("set_level_script_field", {"field": field, "value": value})


@mcp.tool()
def get_session_scripts() -> str:
    """Read project.json sessionScripts, the behaviours Game starts with no node.

    present is false when the key is absent. Game then starts no session script.
    PauseMenu and DevCommands run only when this list names them.
    """
    return _call("get_session_scripts")


@mcp.tool()
def set_session_scripts(scripts: list[str]) -> str:
    """Replace project.json sessionScripts and save it immediately.

    Order is the start order. An empty list clears it. Each id is a behaviour
    type id. A loaded type that is not session-only is not_session and the
    file stays unchanged. An id that is not loaded yet is kept. A duplicate is
    script_duplicate. The level script is separate and is not this list.
    """
    return _call("set_session_scripts", {"scripts": scripts})


@mcp.tool()
def set_terrain(
    name: str,
    resolution: int | None = None,
    mapSize: float | None = None,
    maxHeight: float | None = None,
    noiseScale: float | None = None,
    seed: int | None = None,
    materialId: str | None = None,
    octaves: int | None = None,
    lacunarity: float | None = None,
    gain: float | None = None,
    uvTiles: float | None = None,
    regenerate: bool = False,
    sculpt: list[dict[str, Any]] | None = None,
    paint: list[dict[str, Any]] | None = None,
    clearSculpt: bool | None = None,
    clearPaint: bool | None = None,
    read: list[list[float]] | None = None,
) -> str:
    """Set Terrain params on a node that already has Terrain. Regenerates when params change (or regenerate=true).

    The ground can also be sculpted and painted over what the noise generates, a touch of a brush at a time.
    Places are in the world: at is [x, z].
    sculpt: a list of touches {mode, at, radius, amount, falloff, height}. mode is raise or lower (amount in
    metres at the brush's middle, default 1), smooth (amount 0..1 of the way to the mean of the ground round
    each sample, default 1) or flatten (amount 0..1 of the way to height, a height in the world, which is
    required). radius is in metres (default 1); falloff 0..1 (default 0.5) is how much of the radius the
    brush fades over, 0 a hard rim.
    paint: a list of touches {layer, at, radius, opacity, falloff}. layer is grass, dirt, rock or snow, laid
    over the blend by height and slope, or none, which takes paint away; opacity 0..1 (default 1).
    clearSculpt and clearPaint (true) take all of either away, before the touches of the same call.
    read: a list of [x, z]; the reply's heights has the ground's height in the world at each, null off the
    terrain.
    The edits are kept a sample of the grid each and saved with the scene; a change of resolution brings
    them to the new grid. The reply has sculpted and painted, and touched: how many touches met the ground.
    Paint is drawn by a terrain material; with another it is kept and not seen.
    A list has 4096 touches at most, and the brushes of a call cover 64 million samples between them at most
    (a smooth touch counts four times): past that the call answers too_many_samples and changes nothing.
    Errors: no_terrain_on_node, material_not_found, bad_sculpt, bad_paint, bad_clearSculpt, bad_clearPaint,
    bad_read, too_many_samples; a call with a bad touch changes nothing.
    """
    params: dict[str, Any] = {"name": name, "regenerate": regenerate}
    if sculpt is not None:
        params["sculpt"] = sculpt
    if paint is not None:
        params["paint"] = paint
    if clearSculpt is not None:
        params["clearSculpt"] = clearSculpt
    if clearPaint is not None:
        params["clearPaint"] = clearPaint
    if read is not None:
        params["read"] = read
    if resolution is not None:
        params["resolution"] = resolution
    if mapSize is not None:
        params["mapSize"] = mapSize
    if maxHeight is not None:
        params["maxHeight"] = maxHeight
    if noiseScale is not None:
        params["noiseScale"] = noiseScale
    if seed is not None:
        params["seed"] = seed
    if materialId is not None:
        params["materialId"] = materialId
    if octaves is not None:
        params["octaves"] = octaves
    if lacunarity is not None:
        params["lacunarity"] = lacunarity
    if gain is not None:
        params["gain"] = gain
    if uvTiles is not None:
        params["uvTiles"] = uvTiles
    # Many touches, or a large grid made again, outlast the 8s command timeout.
    return _call("set_terrain", params, timeout=BATCH_CALL_TIMEOUT_S)


@mcp.tool()
def set_particle(
    name: str,
    rate: float | None = None,
    shape: str = "",
    playMode: str = "",
    duration: float | None = None,
    playing: bool | None = None,
    bursts: list[dict[str, Any]] | None = None,
    lifetime: float | None = None,
    size: float | None = None,
    speedMin: float | None = None,
    speedMax: float | None = None,
    rotationMin: float | None = None,
    rotationMax: float | None = None,
    spread: float | None = None,
    color: list[float] | None = None,
    velocity: list[float] | None = None,
    gravity: float | None = None,
    gravityEnabled: bool | None = None,
    collide: bool | None = None,
    dampen: float | None = None,
    bounce: float | None = None,
    dieOnCollision: bool | None = None,
    billboard: bool | None = None,
    renderMode: str | None = None,
    localSpace: bool | None = None,
    maxParticles: int | None = None,
    meshId: str | None = None,
    meshCollider: str | None = None,
    prefabId: str | None = None,
    collisionPrefab: str | None = None,
    deathPrefab: str | None = None,
    textureFile: str | None = None,
    materialId: str | None = None,
    shading: str = "",
    sphereRadius: float | None = None,
    boxExtents: list[float] | None = None,
    coneAngleDeg: float | None = None,
    coneRadius: float | None = None,
    coneLength: float | None = None,
    alphaStart: float | None = None,
    sizeOverLifetime: dict[str, Any] | None = None,
    colorOverLifetime: dict[str, Any] | None = None,
    alphaOverLifetime: dict[str, Any] | None = None,
    velocityOverLifetime: dict[str, Any] | None = None,
    rotationOverLifetime: dict[str, Any] | None = None,
    noise: dict[str, Any] | None = None,
    trails: dict[str, Any] | None = None,
    ribbon: dict[str, Any] | None = None,
    secondTexture: dict[str, Any] | None = None,
    ring: dict[str, Any] | None = None,
    parentParticles: dict[str, Any] | None = None,
    columns: int | None = None,
    rows: int | None = None,
    startFrame: int | None = None,
    frameCount: int | None = None,
    fps: float | None = None,
    sheetLoop: bool | None = None,
    shader: str | None = None,
    sizeMin: float | None = None,
    sizeMax: float | None = None,
    size3D: bool | None = None,
    size3DMin: list[float] | None = None,
    size3DMax: list[float] | None = None,
    sizeSeparateAxes: bool | None = None,
    sizeOverLifetimeY: dict[str, Any] | None = None,
    sizeOverLifetimeZ: dict[str, Any] | None = None,
    limitVelocity: dict[str, Any] | None = None,
    forces: list[dict[str, Any]] | None = None,
    lod: dict[str, Any] | None = None,
    colorRandom: bool | None = None,
    colorMax: list[float] | None = None,
    simulationSpeed: float | None = None,
    paused: bool | None = None,
    step: float | None = None,
    cutoff: dict[str, Any] | None = None,
    killRule: dict[str, Any] | None = None,
    uvScroll: list[float] | None = None,
    flipU: float | None = None,
    frameBlend: bool | None = None,
    emission: float | None = None,
    softDistance: float | None = None,
    cameraFade: list[float] | None = None,
    startDelay: float | None = None,
    velocityRange: dict[str, Any] | None = None,
    lineLength: float | None = None,
    lengthScale: float | None = None,
    velocityScale: float | None = None,
    renderAlignment: str | None = None,
    birthPrefab: str | None = None,
    birthFollow: bool | None = None,
    inheritVelocity: float | None = None,
    inheritColor: bool | None = None,
    subEmitterLimit: int | None = None,
    circleRadius: float | None = None,
    radiusThickness: float | None = None,
    arc: float | None = None,
    arcMode: str | None = None,
    arcSpeed: float | None = None,
    startFrameMax: int | None = None,
    frameOverTime: dict[str, Any] | None = None,
    sheetCycles: float | None = None,
    restart: bool = False,
) -> str:
    """ParticleEmitter fields + over-lifetime curves (scene JSON shape) + sheet/shader. shape: point|sphere|box|cone|circle.
    prefabId makes each particle an instance of that prefab and selects renderMode prefab. A non-empty prefabId wins over renderMode in the same call.
    The editor instantiates it too. Physics stays paused there, so a dynamic body holds the birth pose. In the game the prefab collider owns the motion after birth.
    Size multiplies the file scale. Color, shading, texture, shader, emitter gravity, collide, noise, and trails stay off. collisionPrefab and deathPrefab still spawn on their events.
    Prefab mode does not run the emitter collision module, so collisionPrefab does not fire from it. deathPrefab still fires. An empty string clears the field.
    renderMode: billboard, mesh, none, horizontalBillboard, verticalBillboard, prefab. Spaces are ignored. horizontal and vertical are aliases.
    An unknown name is bad_render_mode and leaves the mode. If billboard and renderMode are both set, renderMode wins.
    materialId is a library material. Its shader and albedo draw the card. An empty string clears it. An unknown id is material_not_found.
    Shading stays alpha, additive, opaque, or multiply. particle_distortion and particle_distortion_additive ignore Shading.
    An empty materialId keeps textureFile and shader. Those two still apply for an old emitter. A saved file is not rewritten into a material.
    Billboard, horizontal, and vertical draw the quad. Mesh draws meshId. An empty mesh draws the quad only when a texture or a custom shader is saved and materialId is empty.
    meshCollider, mesh mode: none, sphere, box, capsule, mesh. Empty string is none. An unknown name is bad_mesh_collider and leaves the collider. A saved file with no key stays none and keeps the card. A new emitter starts on sphere.
    none creates no node. sphere, box, and capsule are dynamic. The shape is the mesh box times the particle size. The capsule's longest axis is its height. mesh stays static.
    Each live particle is a runtime node with the mesh, the material, and that collider. Birth writes the pose and the launch velocity. A dynamic body then keeps the pose. Death parks the node for the next particle. Save skips those nodes.
    None draws no card. Prefab draws the instance and skips the card and the ribbon.
    noise: enabled, strength, frequency, scrollSpeed, octaves (1-3), damping, positionAmount (default 1), rotationAmount (default 0), sizeAmount (default 0), quality.
    quality: low (1D), medium (2D), high (3D). Also 1d, 2d, 3d. Default high. An unknown name is bad_noise and leaves the noise unchanged.
    Each amount multiplies the Perlin into that property. Position offsets the particle. Rotation is degrees per second. Size scales by (1 + noise). Zero leaves that property alone.
    rotationMin and rotationMax are start degrees. Each particle picks once between them. Equal values are that angle. A non-number leaves that end.
    trails: enabled, lifetime, minVertexDistance, width, dieWithParticles, sizeAffectsWidth, inheritParticleColor.
    A trail keeps at most 16 points and fades toward the tail.
    renderMode stretchedBillboard (alias stretched): the quad's U runs along the velocity, head (u = 1) on the particle, tail behind.
    Width is the size, length is size * lengthScale (default 2) + speed * velocityScale (default 0). A still particle is a billboard.
    renderAlignment, mesh mode: local (default, follows the node), world (world axes while the node turns), view (faces the camera),
    velocity (mesh +Z along the travel). Unknown is bad_render_alignment.
    shape circle: node-local XY plane, velocity radial. circleRadius (1), radiusThickness (0 rim .. 1 disc, default 1),
    arc degrees (360), arcMode random|loop|pingPong, arcSpeed (arc sweeps per second for loop and pingPong).
    bursts entries: time, count (sets both ends) or countMin/countMax (drawn per cycle, both included), cycles (1; 0 repeats while playing),
    interval (seconds between cycles, 0.01), probability (0..1, 1).
    birthPrefab spawns with each particle. birthFollow (default true) keeps it on the particle. Its emitters stop when the particle dies.
    inheritVelocity (0..1) adds that share of the particle velocity to the spawned emitters' launches; inheritColor multiplies their start color
    by the particle color. Both apply to birth, collision, and death. subEmitterLimit (1..4096, default 256) is the most copies of
    birthPrefab/collisionPrefab/deathPrefab this emitter has out at once; an event that comes while that many are out makes none.
    Each copy is a whole prefab instance: for one effect on each of thousands of particles use parentParticles with emitOn instead.
    Bad value: bad_subEmitterLimit.
    size3D with size3DMin/size3DMax gives a per-axis start size (one random pick, so the aspect holds). Billboards use X as width, Y as height.
    sizeSeparateAxes uses sizeOverLifetime as X and sizeOverLifetimeY/Z for the other axes (same blob shape; sizeOverLifetime.enabled turns all on).
    limitVelocity: enabled, limit (number, constant) or mode/constant/keys for a curve, dampen (0..1 per 1/30 s, default 1), drag (v *= 1 - drag*dt).
    Curves: every over-lifetime blob takes mode constant|curve|randomConstants|randomCurves. A key is {t, v, interp, in, out}:
    interp says how it goes on to the next key (linear, step, smooth, easeInQuad, easeOutQuad, easeInOutQuad, and the same for
    Cubic, Quart, Quint, Back, Bounce); in/out are the slopes of a smooth key (left out: taken from its neighbours). The random
    modes give each particle a value between constant and constantMax, or between the curves keys and keysMax.
    colorOverLifetime keys take a (alpha, multiplies the particle's). colorRandom with colorMax: start colour between color and colorMax.
    forces (up to 8, replaces the list): {type directional|radial|vortex|turbulence|drag, strength, position, axis, worldSpace,
    falloff none|sphere|tube|cone, radius, minRadius, power, coneAngle, frequency, scrollSpeed, overLifetime}. directional pushes along
    axis (m/s2); radial pushes away from position, negative strength pulls to it; vortex turns around axis (strength degrees/s);
    position and axis are in the node's space unless worldSpace.
    lod: {enabled, levels[{distance, rateScale, hidden}]} (up to 4) by distance from the camera to the node.
    simulationSpeed scales the emitter's time. paused holds it as it is (not saved); step moves a paused emitter on by that many seconds.
    Drawing (cards with the particle shader): emission multiplies the colour past 1 for the bloom; frameBlend fades a sheet from each frame
    into the next; uvScroll [u, v] per second slides a repeating texture; flipU (0..1) is the share of particles born mirrored;
    cutoff {enabled, mode/constant/keys (the threshold 0..1 over life), edgeWidth (0..0.5), edgeColor, edgeIntensity} dissolves the card
    where the texture alpha is under the threshold, with a lit edge. killRule {shape none|box|sphere|plane, center, size (half extents;
    x is the sphere radius), normal, killInside, worldSpace} ends particles by where they are. startDelay waits before the first particle.
    shape line emits along node-local X over lineLength.
    velocityRange {min [x, y, z], max [x, y, z]}: a launch velocity of its own, whatever the shape: each particle adds one drawn
    between min and max, axis by axis, in the node's space (m/s). With speedMin/speedMax at 0 it is the whole launch. Off at zero.
    Bad value: bad_velocity_range.
    parentParticles {enabled, position, rotation, scale, color (each never|birth|always), inheritVelocity (0..1), dieWithParent,
    emitOn (life|collision|death, default life)}:
    the emitter tree. With it on, every live particle of the emitter on the PARENT node runs this emitter's whole emission of its
    own (rate, bursts, startDelay, duration and playMode, counted from that particle's birth), from where that particle is: make the
    node a child of the feeding emitter's node. never: not inherited (position: born from the node itself); birth: as the parent's
    particle was when each particle was born; always: carried along with it. Defaults: position always, the rest never. Bad value:
    bad_parent_particles. get_node reports fed (the parent node has an emitter) and sources.
    emitOn collision | death: a source is not a live particle but an event. It begins where a particle of the parent's touches
    something (the parent needs collide) or dies, stays there, and runs this emitter's emission once: startDelay, then rate and
    bursts for the duration, whatever playMode. always is then as birth and dieWithParent does nothing. One emitter draws every
    splash of a rain: the drops with collide and dieOnCollision, the splash emitter under them with emitOn death, a burst and
    playMode once.
    dieOnCollision (with collide): a particle dies where it first touches something, firing deathPrefab and emitOn death there.
    ring {enabled, mode/constant/keys (the inner radius as a share of the outer, 0..1 over life), segments (3..128), arc (degrees;
    under 360 a crescent), innerColor/middleColor/outerColor [r, g, b, a] (each times the particle's colour and alpha), middle (0..1,
    where the middle colour sits), innerHeight, outerHeight (the edges pushed along the axis, in outer radii), uv across|planar|strip
    (across, the default: the texture's middle column from the inner edge to the outer; planar: as on the card; strip: u round the arc
    uvRepeat times), uvRepeat}: a ring in place of the card (shock waves, auras). The particle's size is its outer diameter, so sizeOverLifetime grows
    the wave; the billboard render modes turn it (horizontalBillboard lays it on the ground).
    secondTexture {file, mode mask|multiply|add|subtract|blend|distort, strength, scale [u, v], scroll [u, v] per second}: a second
    texture mixed into the first on whatever the particle shader draws; file "" turns it off. mask: alpha times its red and alpha;
    distort: its red and green push the first texture's coordinates (strength 0.05 is plenty). With a sheet of frames its coordinate is
    the sheet's: scale by [columns, rows] to have it once per frame.
    ribbon {enabled, width, sizeAffectsWidth, widthHead, widthMiddle, widthTail, uv stretch|tile, tileLength, smooth (0..8),
    breakDistance}: one strip through the live particles in birth order, facing the camera, with the emitter's texture and shader
    (lightning, whips, sword wakes). The cards still draw; renderMode none leaves the ribbon alone. width is metres (times the particle size
    with sizeAffectsWidth) times widthTail at the oldest particle, widthMiddle half way, widthHead at the newest. uv stretch lays the
    texture once along it, tile once every tileLength metres. smooth adds points on a curve between particles. breakDistance (0 off)
    does not join two particles farther apart than that.
    softDistance (metres, 0 off; particle shader only) fades a card where it nears what is drawn behind it, so it does not end in a line
    at the floor. cameraFade [near, far]: a particle is gone at near metres in front of the camera and whole from far on (any shader).
    startFrame..startFrameMax picks a random frame per particle (startFrame alone sets both). frameOverTime (same blob as the over-lifetime curves,
    values 0..1) picks the frame over life instead of fps; sheetCycles repeats it."""
    params: dict[str, Any] = {"name": name, "restart": restart}
    for key, val in (
        ("rate", rate),
        ("shape", shape or None),
        ("playMode", playMode or None),
        ("duration", duration),
        ("playing", playing),
        ("bursts", bursts),
        ("lifetime", lifetime),
        ("size", size),
        ("speedMin", speedMin),
        ("speedMax", speedMax),
        ("rotationMin", rotationMin),
        ("rotationMax", rotationMax),
        ("spread", spread),
        ("color", color),
        ("velocity", velocity),
        ("gravity", gravity),
        ("gravityEnabled", gravityEnabled),
        ("collide", collide),
        ("dampen", dampen),
        ("bounce", bounce),
        ("dieOnCollision", dieOnCollision),
        ("billboard", billboard),
        ("renderMode", renderMode),
        ("localSpace", localSpace),
        ("maxParticles", maxParticles),
        ("meshId", meshId),
        ("meshCollider", meshCollider),
        ("prefabId", prefabId),
        ("collisionPrefab", collisionPrefab),
        ("deathPrefab", deathPrefab),
        ("textureFile", textureFile),
        ("materialId", materialId),
        ("shading", shading or None),
        ("sphereRadius", sphereRadius),
        ("boxExtents", boxExtents),
        ("coneAngleDeg", coneAngleDeg),
        ("coneRadius", coneRadius),
        ("coneLength", coneLength),
        ("alphaStart", alphaStart),
        ("sizeOverLifetime", sizeOverLifetime),
        ("colorOverLifetime", colorOverLifetime),
        ("alphaOverLifetime", alphaOverLifetime),
        ("velocityOverLifetime", velocityOverLifetime),
        ("rotationOverLifetime", rotationOverLifetime),
        ("noise", noise),
        ("trails", trails),
        ("ribbon", ribbon),
        ("secondTexture", secondTexture),
        ("ring", ring),
        ("parentParticles", parentParticles),
        ("columns", columns),
        ("rows", rows),
        ("startFrame", startFrame),
        ("frameCount", frameCount),
        ("fps", fps),
        ("sheetLoop", sheetLoop),
        ("shader", shader),
        ("sizeMin", sizeMin),
        ("sizeMax", sizeMax),
        ("size3D", size3D),
        ("size3DMin", size3DMin),
        ("size3DMax", size3DMax),
        ("sizeSeparateAxes", sizeSeparateAxes),
        ("sizeOverLifetimeY", sizeOverLifetimeY),
        ("sizeOverLifetimeZ", sizeOverLifetimeZ),
        ("limitVelocity", limitVelocity),
        ("forces", forces),
        ("lod", lod),
        ("colorRandom", colorRandom),
        ("colorMax", colorMax),
        ("simulationSpeed", simulationSpeed),
        ("paused", paused),
        ("step", step),
        ("cutoff", cutoff),
        ("killRule", killRule),
        ("uvScroll", uvScroll),
        ("flipU", flipU),
        ("frameBlend", frameBlend),
        ("emission", emission),
        ("softDistance", softDistance),
        ("cameraFade", cameraFade),
        ("startDelay", startDelay),
        ("velocityRange", velocityRange),
        ("lineLength", lineLength),
        ("lengthScale", lengthScale),
        ("velocityScale", velocityScale),
        ("renderAlignment", renderAlignment),
        ("birthPrefab", birthPrefab),
        ("birthFollow", birthFollow),
        ("inheritVelocity", inheritVelocity),
        ("inheritColor", inheritColor),
        ("subEmitterLimit", subEmitterLimit),
        ("circleRadius", circleRadius),
        ("radiusThickness", radiusThickness),
        ("arc", arc),
        ("arcMode", arcMode),
        ("arcSpeed", arcSpeed),
        ("startFrameMax", startFrameMax),
        ("frameOverTime", frameOverTime),
        ("sheetCycles", sheetCycles),
    ):
        if val is not None:
            params[key] = val
    return _call("set_particle", params)


@mcp.tool()
def set_spring_bones(
    name: str,
    bones: list[Any] | None = None,
    colliders: list[dict[str, Any]] | None = None,
    stiffness: float | None = None,
    drag: float | None = None,
    force: list[float] | None = None,
    radius: float | None = None,
    weight: float | None = None,
) -> str:
    """Spring bones on a node (create one with create_node kind=springBones, parent = the character):
    bones the character already has (hair, tail, skirt, ribbons, sleeves) swing after the animation and
    move its own mesh. Use this, not set_cloth, when the model was made with such bones. It swings in
    Play; it needs no physics.

    bones: the bones that swing, each a bone node's name or {"bone", "chain"?, "stiffness"?, "drag"?,
    "radius"?, "forceScale"? (0: the force does not pull this one)}. chain (default true) takes every bone below it too, so one entry is a whole strand; a
    bone with no child is only the tip of the one above. colliders: balls the tips stay out of, each
    {"bone" (a body bone that carries it), "offset" ([x, y, z] metres along the bone's axes), "radius"
    (metres)}. Both lists replace the ones before. stiffness: metres the tip is pulled back toward the
    animated pose each 1/60 s (0.01); drag: share of its speed lost each 1/60 s (0.4; low swings long);
    force: a push in the world each 1/60 s, metres (gravity: [0, -0.0001, 0]); radius: how far a tip
    stays from a ball; weight: 0 animation only .. 1 full swing. Returns the settings and "missing":
    the bone names with no node under the character.
    """
    params: dict[str, Any] = {"name": name}
    for key, val in (
        ("bones", bones),
        ("colliders", colliders),
        ("stiffness", stiffness),
        ("drag", drag),
        ("force", force),
        ("radius", radius),
        ("weight", weight),
    ):
        if val is not None:
            params[key] = val
    return _call("set_spring_bones", params)


@mcp.tool()
def set_tail_animator(
    name: str,
    chains: list[Any] | None = None,
    colliders: list[dict[str, Any]] | None = None,
    slithery: float | None = None,
    slitheryCurve: list[Any] | None = None,
    curling: float | None = None,
    curlingCurve: list[Any] | None = None,
    springiness: float | None = None,
    springinessCurve: list[Any] | None = None,
    reactionSpeed: float | None = None,
    reactionSpeedCurve: list[Any] | None = None,
    rotationRelevancy: float | None = None,
    rotationRelevancyCurve: list[Any] | None = None,
    smoothing: str | None = None,
    sustain: float | None = None,
    unifyBendiness: float | None = None,
    weight: float | None = None,
    weightCurve: list[Any] | None = None,
    maxStretching: float | None = None,
    angleLimit: float | None = None,
    angleLimitAxis: list[float] | None = None,
    limitSmoothing: float | None = None,
    motionInfluence: float | None = None,
    motionInfluenceY: float | None = None,
    axis2D: int | None = None,
    rotationOffset: list[float] | None = None,
    curving: list[float] | None = None,
    curvingCurve: list[Any] | None = None,
    gravity: list[float] | None = None,
    gravityCurve: list[Any] | None = None,
    lengthMultiplier: float | None = None,
    lengthCurve: list[Any] | None = None,
    endOffset: list[float] | None = None,
    waving: bool | None = None,
    wave: str | None = None,
    wavingSpeed: float | None = None,
    wavingRange: float | None = None,
    wavingAxis: list[float] | None = None,
    wavingCosine: bool | None = None,
    wavingCycle: float | None = None,
    wavingAlternate: float | None = None,
    wind: list[float] | None = None,
    windGusts: float | None = None,
    windTurbulence: float | None = None,
    windSpeed: float | None = None,
    radius: float | None = None,
    radiusCurve: list[Any] | None = None,
    slippery: float | None = None,
    reflect: float | None = None,
    deflection: float | None = None,
    deflectionAngle: float | None = None,
    deflectionSmooth: float | None = None,
    deflectionFalloff: list[Any] | None = None,
    deflectOnlyCollisions: bool | None = None,
    ik: bool | None = None,
    ikTarget: str | None = None,
    ikBlend: float | None = None,
    ikIterations: int | None = None,
    ikWeight: float | None = None,
    ikAngleLimit: float | None = None,
    updateRate: float | None = None,
    prewarm: bool | None = None,
    maxDistance: float | None = None,
    fadeTime: float | None = None,
    firstBone: str | None = None,
    tangle: float | None = None,
    rollLag: float | None = None,
    ignoreAnimation: float | None = None,
    angleLimitRange: list[float] | None = None,
    rotationOnly: bool | None = None,
    windInfluence: float | None = None,
    radiusFromLength: float | None = None,
    collisionShape: str | None = None,
    slipperyCurve: list[Any] | None = None,
    reflectCurve: list[Any] | None = None,
    collisionDamping: float | None = None,
    collisionDampingCurve: list[Any] | None = None,
    cheapCollision: bool | None = None,
    collide2D: bool | None = None,
    collideChains: bool | None = None,
    collideWorld: bool | None = None,
    worldLayers: int | None = None,
    worldIgnore: list[str] | None = None,
    ikWeightCurve: list[Any] | None = None,
    ikAngleLimitCurve: list[Any] | None = None,
    ikTwistLimit: float | None = None,
    ikInvert: bool | None = None,
    ikContinuous: bool | None = None,
    ikSmoothing: float | None = None,
    ikStretch: float | None = None,
    ikStretchCurve: list[Any] | None = None,
    ikAlignEnd: float | None = None,
    timeScale: float | None = None,
    maxTicks: int | None = None,
    distanceMargin: float | None = None,
    distanceFrom: str | None = None,
    distanceFlat: bool | None = None,
    onlyWhenVisible: bool | None = None,
    skinOnly: bool | None = None,
) -> str:
    """Tail animator on a node (create one with create_node kind=tailAnimator, parent = the character):
    chains of bones the character already has (a tail, ears, tentacles, antennae, hair, a spine) trail,
    whip and wave after the animation, and move its own mesh. Each bone follows the bone before it, so a
    turn travels down the chain; use set_spring_bones for bones that only have to swing each by itself.
    It moves in Play and needs no physics. A chain of plain nodes with no Animator works the same.

    chains: the lines of bones, each a first bone's name or {"start", "end"}. Without "end" the first
    child of each bone is followed down to a bone with none. colliders: shapes the bones stay out of,
    each {"node", "shape" (sphere|capsule|box|plane), "offset" ([x, y, z] metres along the node's axes),
    "radius" (sphere, capsule), "height" (capsule: between its two balls, along the node's Y),
    "halfSize" (box)}; a plane is a floor across the node's Y; the node is looked for under the
    character, then in the whole scene. Both lists replace the ones before.

    Chains may hang from one another: a chain whose first bone is under a bone of another chain, of this
    object or of another tail animator, goes with it. A setting with a ...Curve beside it is multiplied by
    that curve along the chain. A curve is a list
    of numbers spread evenly from the first bone to the tip ([1, 0.2]), or of keys {"t" (0 first bone ..
    1 tip), "v", "interp"?}; [] takes it away.

    Motion: firstBone turn (it turns, its origin stays) | anchor (it stays as the animation has it and the
    chain trails from its end) | free (its origin trails too) (turn); slithery 0 each bone holds to the
    animation like a branch .. 1 follows the bone before like a tentacle (default 1, to 1.2); curling 0..1
    how long the bones take, more curls (0.5); springiness 0..1 bounce (0); reactionSpeed 0..1, lower is
    slower as under water (0.9); rotationRelevancy 0..1, lower sends a turn down the chain more slowly (1);
    smoothing quick|accelerating|linear; sustain 0..1 goes on swinging after a move (0); unifyBendiness 0..1
    (0); tangle -1 a swing dies out along the chain .. 1 it winds up and knots (0); rollLag 0..1 a roll of
    the first bone travels down as a twist (0); weight 0 animation only .. 1 (1); ignoreAnimation 0..1, at 1
    the bones are taken as they were when the scene started whatever a clip does (0).
    Limits: maxStretching 0 the bones keep their length .. 1 free (0.375); angleLimit degrees a bone
    turns from the animation, 181 none; angleLimitAxis [x, y, z] limits only the turn about that axis;
    angleLimitRange [least, most] degrees about that axis in place of the same limit both ways;
    limitSmoothing 0..1 (0.5); motionInfluence 0..1.5 how much of the character's movement the chain
    feels (1); motionInfluenceY 0..1; axis2D 0 free, 1|2|3 flat across X|Y|Z; rotationOnly the bones only
    turn and keep their length exactly (false).
    Shape: rotationOffset [x, y, z] degrees on the first bone; curving [x, y, z] degrees more a bone;
    gravity [x, y, z], [0, -1, 0] bends a slack tail a little and [0, -10, 0] lets it hang; lengthMultiplier (1); endOffset [x, y, z]
    where the last bone ends.
    Waving (the first bone swings by itself): waving (true); wave sine|noise (noise); wavingSpeed (3);
    wavingRange (0.8); wavingAxis [x, y, z] (1, 1, 1); wavingCosine; wavingCycle (0: each chain its own
    start; the same number: together); wavingAlternate.
    Wind: wind [x, y, z] in the units of gravity; windGusts 0..1 (0.5); windTurbulence; windSpeed (1);
    windInfluence how much of the scene's wind it takes (set_wind) (1).
    Colliders: radius metres a bone stays from a collider (0.05); radiusFromLength over 0 the radius is
    that share of the bone's length; collisionShape points (a ball at each bone's origin) | chain (the whole
    bones, so nothing thin passes between two origins) (points); slippery 0..1 (1); reflect 0 lies along
    the collider .. 1 bounces off (0); collisionDamping 0..1, over 0 a touch comes and goes slowly and a
    chain that shakes against a collider stops (0); cheapCollision a bone stops at the first collider;
    collide2D everything is taken by its outline on the world's XY plane (a 2D game); collideChains the
    chains of this object stay out of one another; collideWorld the bones stay out of the scene's solid
    physics colliders too (set_collider, tile maps, terrain, characters; the character's own are passed
    through), with worldLayers a mask of collision layers (all) and worldIgnore names of nodes whose
    colliders are passed through.
    Deflection (a chain bent by a collider straightens toward the bend): deflection 0..1 (0);
    deflectionAngle 1..89 (10); deflectionSmooth 0..1; deflectionFalloff (a curve); deflectOnlyCollisions
    (true).
    Reaching (the chain bends for its tip to touch a node): ik (false); ikTarget a node's name; ikBlend
    0..1 (1); ikIterations 1..32 (2); ikWeight 0..1 (0.65) and ikWeightCurve (a curve that multiplies it
    along the chain in place of its falling off; 0 leaves a bone out); ikAngleLimit degrees (40) and
    ikAngleLimitCurve; ikTwistLimit degrees a bone twists about itself, 181 none; ikInvert from the first
    bone to the last, straighter; ikContinuous goes on from the bend it had; ikSmoothing over 0 the target
    is followed late; ikStretch over 0 the bones get longer for a target out of reach, each by up to that
    share of its length, with ikStretchCurve; ikAlignEnd 0..1 the last bone turns as the target node is.
    Running: timeScale how fast time goes for it, 0 holds it (1); updateRate ticks a second, 10..240 (60);
    maxTicks the most in a frame, 1..16 (4); prewarm; maxDistance metres from the camera past which it
    fades out, 0 never; distanceMargin 0..1 it stops only that share further once near; distanceFrom a node
    to measure from in place of the camera; distanceFlat without the height; fadeTime seconds (0.75);
    onlyWhenVisible it does nothing while out of the camera's view; skinOnly the motion goes to the skin
    alone and the bones' nodes stay as the animation has them (cheaper; needs an Animator).

    Returns the chains, the colliders, every setting, and "missing": the names with no node. Errors:
    no_tail_animator_on_node, bad_chains, bad_colliders, bad_<setting> (bad_gravity, bad_slithery_curve).
    A refused call changes nothing.
    """
    params: dict[str, Any] = {"name": name}
    for key, val in (
        ("chains", chains),
        ("colliders", colliders),
        ("slithery", slithery),
        ("slitheryCurve", slitheryCurve),
        ("curling", curling),
        ("curlingCurve", curlingCurve),
        ("springiness", springiness),
        ("springinessCurve", springinessCurve),
        ("reactionSpeed", reactionSpeed),
        ("reactionSpeedCurve", reactionSpeedCurve),
        ("rotationRelevancy", rotationRelevancy),
        ("rotationRelevancyCurve", rotationRelevancyCurve),
        ("smoothing", smoothing),
        ("sustain", sustain),
        ("unifyBendiness", unifyBendiness),
        ("weight", weight),
        ("weightCurve", weightCurve),
        ("maxStretching", maxStretching),
        ("angleLimit", angleLimit),
        ("angleLimitAxis", angleLimitAxis),
        ("limitSmoothing", limitSmoothing),
        ("motionInfluence", motionInfluence),
        ("motionInfluenceY", motionInfluenceY),
        ("axis2D", axis2D),
        ("rotationOffset", rotationOffset),
        ("curving", curving),
        ("curvingCurve", curvingCurve),
        ("gravity", gravity),
        ("gravityCurve", gravityCurve),
        ("lengthMultiplier", lengthMultiplier),
        ("lengthCurve", lengthCurve),
        ("endOffset", endOffset),
        ("waving", waving),
        ("wave", wave),
        ("wavingSpeed", wavingSpeed),
        ("wavingRange", wavingRange),
        ("wavingAxis", wavingAxis),
        ("wavingCosine", wavingCosine),
        ("wavingCycle", wavingCycle),
        ("wavingAlternate", wavingAlternate),
        ("wind", wind),
        ("windGusts", windGusts),
        ("windTurbulence", windTurbulence),
        ("windSpeed", windSpeed),
        ("radius", radius),
        ("radiusCurve", radiusCurve),
        ("slippery", slippery),
        ("reflect", reflect),
        ("deflection", deflection),
        ("deflectionAngle", deflectionAngle),
        ("deflectionSmooth", deflectionSmooth),
        ("deflectionFalloff", deflectionFalloff),
        ("deflectOnlyCollisions", deflectOnlyCollisions),
        ("ik", ik),
        ("ikTarget", ikTarget),
        ("ikBlend", ikBlend),
        ("ikIterations", ikIterations),
        ("ikWeight", ikWeight),
        ("ikAngleLimit", ikAngleLimit),
        ("updateRate", updateRate),
        ("prewarm", prewarm),
        ("maxDistance", maxDistance),
        ("fadeTime", fadeTime),
        ("firstBone", firstBone),
        ("tangle", tangle),
        ("rollLag", rollLag),
        ("ignoreAnimation", ignoreAnimation),
        ("angleLimitRange", angleLimitRange),
        ("rotationOnly", rotationOnly),
        ("windInfluence", windInfluence),
        ("radiusFromLength", radiusFromLength),
        ("collisionShape", collisionShape),
        ("slipperyCurve", slipperyCurve),
        ("reflectCurve", reflectCurve),
        ("collisionDamping", collisionDamping),
        ("collisionDampingCurve", collisionDampingCurve),
        ("cheapCollision", cheapCollision),
        ("collide2D", collide2D),
        ("collideChains", collideChains),
        ("collideWorld", collideWorld),
        ("worldLayers", worldLayers),
        ("worldIgnore", worldIgnore),
        ("ikWeightCurve", ikWeightCurve),
        ("ikAngleLimitCurve", ikAngleLimitCurve),
        ("ikTwistLimit", ikTwistLimit),
        ("ikInvert", ikInvert),
        ("ikContinuous", ikContinuous),
        ("ikSmoothing", ikSmoothing),
        ("ikStretch", ikStretch),
        ("ikStretchCurve", ikStretchCurve),
        ("ikAlignEnd", ikAlignEnd),
        ("timeScale", timeScale),
        ("maxTicks", maxTicks),
        ("distanceMargin", distanceMargin),
        ("distanceFrom", distanceFrom),
        ("distanceFlat", distanceFlat),
        ("onlyWhenVisible", onlyWhenVisible),
        ("skinOnly", skinOnly),
    ):
        if val is not None:
            params[key] = val
    return _call("set_tail_animator", params)


@mcp.tool()
def set_wind(
    name: str,
    strength: float | None = None,
    wander: float | None = None,
    wanderSpeed: float | None = None,
    gusts: float | None = None,
    gustSpeed: float | None = None,
    turbulence: float | None = None,
    turbulenceSpeed: float | None = None,
    variation: float | None = None,
    variationSize: float | None = None,
    radius: float | None = None,
) -> str:
    """The wind of the scene, on a node (create one with create_node kind=wind). It blows the way the node
    points (its -Z; turn the node with set_transform) and every tail animator takes as much of it as its
    windInfluence says. Several winds add up. It blows in Play.

    strength: the push, in the units of a tail animator's gravity: 1 leans a slack tail a little, 10 carries
    it flat (default 1). wander: degrees it turns away from where the node points, to each side, 0..180 (45);
    wanderSpeed (0.25). gusts: how much the strength comes and goes, 0 steady .. 1 from none to twice (0.5);
    gustSpeed (1). turbulence: a push that keeps changing its way, as a share of the strength (0.3);
    turbulenceSpeed (1). variation: how much the strength differs from place to place, 0..1 (0.3);
    variationSize: metres between two places with a wind of their own (10). radius: over 0 it blows only
    inside a ball of that radius round the node, less toward its edge (0: everywhere).

    Returns the settings. Errors: no_wind_on_node, bad_<setting> for a value that is not a number.
    """
    params: dict[str, Any] = {"name": name}
    for key, val in (
        ("strength", strength),
        ("wander", wander),
        ("wanderSpeed", wanderSpeed),
        ("gusts", gusts),
        ("gustSpeed", gustSpeed),
        ("turbulence", turbulence),
        ("turbulenceSpeed", turbulenceSpeed),
        ("variation", variation),
        ("variationSize", variationSize),
        ("radius", radius),
    ):
        if val is not None:
            params[key] = val
    return _call("set_wind", params)


@mcp.tool()
def skin_mesh_chain(
    name: str,
    bones: int | None = None,
    axis: str | None = None,
    smoothness: float | None = None,
    boneName: str | None = None,
    start: list[float] | None = None,
    end: list[float] | None = None,
    points: list[list[float]] | None = None,
) -> str:
    """Give the mesh a node draws a chain of bones, so a tail animator can move it: for a tail, a tentacle,
    a rope or a blade of grass modelled as one mesh with no skeleton. It cooks a copy of the mesh with the
    bones into the library, draws it on the node in place of the other, makes the bones' nodes under the
    node (Tail0, Tail1, ... and TailEnd, which marks where the last one ends), puts an Animator on the node
    when there is none on it or over it, and adds a Tail animator child with the chain already set.
    Configure the motion with set_tail_animator on that child. The scene has to be saved first.

    bones: how many, 1..128 (8), of the same length. axis: the line they follow through the middle of the
    mesh's box: auto (its longest side), x, -x, y, -y, z, -z; the chain starts at the low end of the axis,
    or with a minus at the high end; put the start where the mesh is attached. start and end ([x, y, z] in
    the mesh's own space, both or neither) give the line in place of the axis; points (two or more [x, y, z])
    give a bent one, with a bone from each point to the next. smoothness: 0..1, how much two neighbouring
    bones share the mesh where they meet (0.8; 0 folds). boneName: what the bones are called before their
    number; left out, Tail, or the first of TailB, TailC... that the character has no bone of (a tail
    animator finds its bones by name under the whole character).

    Returns meshId (the new mesh), bones, firstBone, lastBone and tailAnimator (the child's name). Errors:
    no_mesh_on_node, already_skinned, bones_exist (the character has a bone of that name; another character
    of the scene may), bone_paths_too_long
    (a bone's path holds the names of the bones before it and a mesh file keeps 1024 bytes of one: fewer
    bones or a shorter name), bad_bones, bad_axis, bad_line, bad_points, bad_smoothness, bad_bone_name,
    empty_mesh, no_scene_path, prefab_edit_active, write_failed, library_failed. A refused call changes
    nothing.
    """
    params: dict[str, Any] = {"name": name}
    for key, val in (
        ("bones", bones),
        ("axis", axis),
        ("smoothness", smoothness),
        ("boneName", boneName),
        ("from", start),
        ("to", end),
        ("points", points),
    ):
        if val is not None:
            params[key] = val
    return _call("skin_mesh_chain", params)


@mcp.tool()
def import_puppet(path: str, name: str, pixelsPerUnit: float | None = None, keepRig: bool | None = None) -> str:
    """Make a puppet of a drawing. path (absolute, or from the project folder) is a Photoshop file (.psd, 8-bit RGB), or a folder with a
    picture for each part (PNG, TGA, BMP, JPG): those are taken by file name, the first at the back, each
    laid at the top left of a canvas as big as the biggest and cut to what it shows, so a set of pictures
    of the same size keeps its parts in place. name is the
    name of the files it writes in the project, Content/<name>.mhpuppet and Content/<name>_atlas.png
    (letters, digits, _ and -; bad_name), over any that are there.

    Every visible layer with pixels becomes a piece, in the file's order, with a mesh of cells over what
    it shows, and the pieces are packed in one atlas, with a small block of white for the shapes it may be
    given (puppet_edit setShape). The puppet has no parameters and no deformers yet:
    it is the drawing, cut in pieces, and it draws as the drawing does. pixelsPerUnit is how many pixels
    of the drawing are a metre (1000 by default). Returns the files, the size of the canvas and each
    piece with its name, its rectangle [x, y, width, height] in the canvas and its triangles.

    Importing over a puppet of that name keeps its rig (keepRig, true by default): its parameters, deformers,
    expressions, life, origin and pixelsPerUnit (unless given), and for each piece of the same name what it
    hangs from, what it is cut to, its order, opacity, keys and forms. A layer that did not move keeps its
    mesh as it was, made by hand too (kept); one that moved or changed size gets a new mesh and its forms are
    carried over, each vertex doing what the old one at the same place of the layer did (remeshed). The
    answer lists kept, remeshed, added (layers with no piece before) and dropped (pieces with no layer now,
    also taken out of what others are cut to), and rigKept. keepRig false starts with no rig. A shape of the
    puppet is of no layer and is kept. A drawing with a layer named as one of the puppet's shapes is refused
    and nothing is written: rename the layer or the shape (puppet_edit renamePiece), or pass keepRig false.
    An Inochi2D model (.inp or .inx, PNG or TGA textures) comes in rigged: its parts in the order it draws
    them, its parameters (a two-axis one as "<name> X" and "<name> Y"), what each does to each part as that
    piece's layers, masks as clips to an outline of the source's texture, Multiply parts that multiply, and
    its physics, blinking, breathing and look as the puppet's life. keepRig does not apply to it; with no
    pixelsPerUnit it is 1.6 metres tall.
    Parameters, meshes and key forms are made with puppet_edit, or by hand in the editor's puppet editor
    (a Puppet's inspector, Edit puppet), and so are deformers, clipping, expressions and what it does by
    itself. The file is JSON; its format is in Engine/include/MostlyHarmless/PuppetAsset.h.
    """
    params: dict[str, Any] = {"path": path, "name": name}
    if pixelsPerUnit is not None:
        params["pixelsPerUnit"] = pixelsPerUnit
    if keepRig is not None:
        params["keepRig"] = keepRig
    return _call("import_puppet", params, timeout=120.0)


@mcp.tool()
def puppet_edit(
    file: str,
    ops: list[dict[str, Any]] | None = None,
    piece: str | None = None,
    open: bool | None = None,
    create: dict[str, Any] | None = None,
) -> str:
    """Change a puppet's file (file is from the project's folder, "Content/Hero.mhpuppet"), or with no ops
    read what it has. The ops are done in order, all of them or none: one that is refused leaves the file
    as it was and says which and why ("op 2: ..."). Then the file is written and every puppet of the scene
    that draws it reads it again. Positions are pixels of the drawing's canvas, x right and y down.

    The ops:
      {"op": "setParameter", "name", "min"?, "max"?, "rest"?}   adds a parameter (0 to 1, rest 0) or changes one
      {"op": "removeParameter", "name"}                         refused while a piece, a deformer or an expression uses it
      {"op": "remesh", "piece", "cell"?}                        the piece's mesh again from its picture: square cells of
                                                                cell pixels (0: about eight along its longer side), keeping
                                                                those that show something. Its forms go back to rest.
      {"op": "setVertices", "piece", "vertices": [x, y, ...]}   the vertices of the mesh at rest; the triangles between them
                                                                are made, those over nothing left out, and a vertex left in
                                                                no triangle with them. The forms follow: each vertex keeps
                                                                what the nearest vertex of the old mesh did.
      {"op": "setKeys", "piece", "parameters": [names], "points": [[values], ...]}
                                                                the parameters (none, one or two) the piece's forms are on and
                                                                the values of each where a form is given, ascending. The forms
                                                                start as the piece was at those values. With two parameters the
                                                                form at key i of the first and j of the second is i + n * j.
      {"op": "setForm", "piece", "form", "vertices"?, "opacity"?, "order"?}
                                                                one form: where each vertex is (as many as the piece has), how
                                                                opaque the piece is and its order (a higher one is drawn over a
                                                                lower). Form 0 of a piece with no keys is the piece itself.
      {"op": "addDeformer", "name", "type": "rotation"|"warp", "parent"?, "pivot": [x, y] | "bounds": [x, y, w, h], "columns"?, "rows"?}
                                                                a deformer: a rotation turns and scales what hangs from it about
                                                                its pivot; a warp bends what is inside its rectangle with a grid
                                                                of (columns + 1) * (rows + 1) points. At rest neither changes
                                                                anything, so hanging a piece does not move it.
      {"op": "removeDeformer", "name"}                          what hung from it hangs from what it hung from
      {"op": "setParent", "piece" | "deformer", "parent"}       what a piece or a deformer hangs from ("" for nothing)
      {"op": "setDeformer", "deformer", "pivot"? | "bounds"?, "columns"?, "rows"?}
                                                                a deformer at rest; new cells put a warp's forms back to rest
      {"op": "setDeformerKeys", "deformer", "parameters", "points"}   as setKeys, for a deformer
      {"op": "setDeformerForm", "deformer", "form", "angle"?, "scale"?, "pivot"? | "points"?}
                                                                one form: a rotation's angle (degrees, positive clockwise on the
                                                                canvas), scale and where its hinge is put (what hangs goes with
                                                                it); a warp's points, x, y of each, rows from the top
      {"op": "setClip", "piece", "clip": [pieces]}              the pieces it is cut to: only what is inside their meshes is
                                                                drawn (a pupil in the white of its eye). [] is not cut.
      {"op": "setExpressions", "expressions": [{"name", "entries": [{"parameter", "value", "mode": "set"|"add"|"multiply"}]}]}
                                                                the puppet's expressions, all of them
      {"op": "setLife", "life": {...}}                          what it does by itself, as set_expression_rig's life; {} takes it away
      {"op": "renamePiece", "piece", "to"}, {"op": "renameDeformer", "deformer", "to"}, {"op": "renameParameter", "name", "to"}
                                                                a new name, free, everywhere the old one is used: clips, what hangs
                                                                from a deformer, keys, expressions, the life
      {"op": "removePiece", "piece"}                            takes a piece away, and out of what others are cut to
      {"op": "setShape", "piece", "points"?: [x, y, ...], "shape"?: {...}, "order"?, "opacity"?, "blend"?, "glow"?, "parent"?, "clip"?}
                                                                a piece that is a shape, drawn from its outline and not from
                                                                the picture: makes one of that name over the others, or changes
                                                                the one there is. See below.

    A shape is an outline through points, a smooth curve but at the points that are sharp. points are x, y
    of each at rest (a new shape needs them: three or more closed, two or more open; with another number of
    them the shape's forms go back to rest). shape sets how it is drawn, each key optional and null taking
    one away:
      closed (true): closed it is filled; open it is its line alone
      fill (true), color [r, g, b] or [r, g, b, a] (white): the fill of a closed one, a colour as a material's
      line (0), lineColor (black): the outline drawn over it, that many pixels wide
      taper, a number or [first, last] (0): open, how much of the line's length thins to a point from each end
      sharp [point indices]: where the outline turns a corner
      steps (8): straight parts between two points; feather (1): pixels its edge fades over where edges are soft
    Four points round a centre draw an ellipse. Its points move as a piece's vertices do: setKeys and setForm
    with as many vertices as it has points (an eye that shuts: the upper points down onto the lower ones, and
    what encloses nothing draws nothing), a deformer over it (setParent, or parent here), setClip (or clip
    here) to cut it to other pieces, and other pieces cut to what a closed one encloses. remesh and
    setVertices are not for a shape. A lit puppet has hard edges and ignores alpha, but for a shape with
    blend "multiply" (a blush, a shadow) or "add" (light), which stays soft. On a shape with keys, order
    and opacity are each form's own: setShape refuses them there, and setForm sets them a form at a time. A shape that adds puts its
    colour over what is behind glow times (1 if left out): above 1 it is brighter than white in the scene
    and a camera with a bloom pass spreads it, a glint that shines. A form with opacity 0 turns it off.
    The UI and the puppet editor do not draw the pieces that multiply or add.
    create {"width", "height", "pixelsPerUnit"? (1000), "origin"?: [x, y]} makes file, a puppet with no
    picture, for shapes alone (puppet_exists when it is there). A call that writes, with ops or create, is
    refused with bad_file when file is not inside the project (an absolute path elsewhere, or one with ".."). A puppet made of a drawing takes shapes too:
    import_puppet puts a white point for them in its atlas ("plain" in the state); one imported before that,
    or from Inochi2D, has none and setShape says so: import its drawing again, which keeps the rig.

    To make a head turn: addDeformer a warp around the face, setParent the eyes, brows and mouth to it,
    setDeformerKeys on a parameter with points [[-1, 0, 1]], and setDeformerForm forms 0 and 2 with the
    middle column of points moved to the side.
    To make a mouth open: setParameter mouthOpen, setKeys on the mouth piece with points [[0, 1]], read the
    piece (piece="mouth") for its vertices, and setForm form 1 with them moved.

    Returns the canvas, the parameters and each piece with its vertices, triangles, keys and forms counted;
    piece names one to return whole (vertices, uvs, indices, keys, forms). open true shows the file in the
    editor's puppet editor, where the same is done by hand, and where Play shows the puppet as it is in the
    game. The state lists the deformers (type, parent, keys, forms), the expressions and the life.
    """
    params: dict[str, Any] = {"file": file}
    if ops is not None:
        params["ops"] = ops
    if piece is not None:
        params["piece"] = piece
    if open is not None:
        params["open"] = open
    if create is not None:
        params["create"] = create
    return _call("puppet_edit", params, timeout=60.0)


@mcp.tool()
def set_puppet(
    name: str,
    file: str | None = None,
    reload: bool | None = None,
    pixelsPerUnit: float | None = None,
    color: list[float] | None = None,
    opacity: float | None = None,
    flipX: bool | None = None,
    sortingOrder: int | None = None,
    lit: bool | None = None,
    wrap: list[float] | None = None,
) -> str:
    """Puppet on a node (create one with create_node kind=puppet): a 2D character, a drawing cut in pieces
    that parameters bend. file is its .mhpuppet, from the project's folder ("Content/Hero.mhpuppet");
    reload true reads the same file from disk again. It is a flat sheet in the node's XY plane facing +Z,
    its origin (the feet) at the node, drawn with no light as a sprite is. pixelsPerUnit overrides the
    file's pixels a metre (0: the file's). color [r, g, b] and opacity tint it, flipX mirrors it,
    sortingOrder places it among the sprites of a 2D scene. lit true draws it with the scene's light, visual
    style, fog and shadows, and it casts one: for a character standing in a 3D scene. Its edges then turn
    hard (the pieces are cut out at half opacity) and a faint piece is not drawn.

    A face of sprites on a 3D character: make the puppet under the head's bone (create_node kind=puppet
    with that bone as parent), move its node to the front of the face facing out of it (+Z), set lit true
    and wrap [x, y, z], the half width, half height and half depth in metres of an ellipsoid about the size
    of the head: the drawing is wrapped over it, touching the node's position, so eyes and mouth follow
    the roundness of the face and take its light. [0, 0, 0] is flat (bad_wrap). The file's origin is then
    the middle of the face, and pixelsPerUnit sizes the drawing to it. Made under a character that has an
    Expression rig, the puppet gets none of its own and follows that one (the state's rig is its node).

    It moves by the Expression rig on the same node, which takes the file's parameters and expressions:
    set them with set_expression_rig on this node. It runs in the editor too. Returns the state, with
    whether the file loaded and how many pieces, deformers, parameters and triangles it has.
    """
    params: dict[str, Any] = {"name": name}
    for key, val in (
        ("file", file),
        ("reload", reload),
        ("pixelsPerUnit", pixelsPerUnit),
        ("color", color),
        ("opacity", opacity),
        ("flipX", flipX),
        ("sortingOrder", sortingOrder),
        ("lit", lit),
        ("wrap", wrap),
    ):
        if val is not None:
            params[key] = val
    return _call("set_puppet", params)


@mcp.tool()
def set_expression_rig(
    name: str,
    values: dict[str, float] | None = None,
    parameters: list[dict[str, Any]] | None = None,
    removeParameters: list[str] | None = None,
    reset: bool | None = None,
    expressions: list[dict[str, Any]] | None = None,
    expression: str | None = None,
    fade: float | None = None,
    life: dict[str, Any] | None = None,
    look: list[float] | None = None,
    lookAt: list[float] | None = None,
    voice: float | None = None,
    clearVoice: bool = False,
    deformers: list[dict[str, Any]] | None = None,
) -> str:
    """Expression rig on a node (put one on a character's root with create_node kind=expressionRig, parent = that
    node): the dials of a character and the faces made of them. Every mesh on the node and under it that has
    blend shapes follows the parameter with the name of each shape, and a parameter from 0 to 1 is made by
    itself for a shape that has none, so a model imported with blend shapes works with no setup: call this
    with only the name to see the parameters it found. It runs in the editor too.

    values sets parameters: {"MTH_A": 1, "EYE_DEF_C": 0.5} (unknown_parameter). A value is held to its
    parameter's ends. reset true first puts every parameter back to its rest.
    parameters adds parameters or changes their ends: [{"name": "headAngleX", "min": -30, "max": 30, "rest": 0}].
    removeParameters takes parameters away by name.
    expressions replaces the faces it knows: [{"name": "happy", "entries": [{"parameter": "MTH_SMILE1",
    "value": 1, "mode": "set"}]}]. mode is set (takes the parameter to the value), add or multiply.
    expression puts one of them on alone ("" for none), coming on over fade seconds (0.25 by default) while
    the others go off (unknown_expression). The value drawn is the parameter's value with the expressions
    that are on over it.

    deformers moves soft parts of a face that have no blend shape, all of them at once ([] takes them away):
      [{"parameter": "cheekPuffL", "mesh": "", "center": [0.04, 1.52, 0.07], "radius": 0.035, "push": 0.006,
        "shift": [0, 0, 0]}]
    Every vertex within radius of center moves as the parameter grows, all of the way at the centre and less
    toward the rim, which stays: out along the surface by push and by shift, both for the parameter at 1
    (under 0 the other way). center, radius, push and shift are in the mesh's own space and units, as its
    vertices are (get_mesh_bounds gives its box there); for a character with a skeleton, where it stands at
    rest. mesh is the name of the node whose mesh it moves; "" is every mesh under the rig that has vertices
    there. A parameter from 0 to 1 is made for one that names a parameter there is not: give it min -1 in
    parameters for a cheek that also sinks. Several on one parameter add up, so a pout is a push and a
    shift. The state has each with vertices, how many it moves: 0 is one that reaches nothing (bad_deformers).

    life is what the character does by itself, all of it at once (a part left out is off; {} turns it all off):
      {"blink": {"targets": [{"parameter": "eyeOpen", "closed": 0}], "interval": 3.5},
       "breath": {"parameter": "breath", "amount": 1, "period": 3.5},
       "gaze": {"targets": [{"parameter": "eyeBallX", "axis": "x", "amount": 1}], "speed": 8, "height": 1.2, "range": 1},
       "springs": [{"output": "hairSwing", "scale": 0.05, "frequency": 1.5, "damping": 0.25, "move": 0,
                    "inputs": [{"parameter": "headAngleZ", "weight": 1}]}],
       "lipSync": {"parameter": "mouthOpen", "amount": 1, "gain": 4, "floor": 0.02, "attack": 0.04,
                   "release": 0.12, "sound": ""}}
    blink shuts each target to its closed value about every interval seconds, never evenly (a blend shape that
    closes the eye at 1 has closed 1; a parameter where 1 is open has closed 0). breath adds a slow wave from 0
    to amount. gaze says what the look moves: each target gets amount added when the look is all the way along
    its axis (x to the character's right, y up). A spring is something that hangs and swings (hair, a ribbon):
    it follows the sum of its inputs late and past it, frequency swings a second, and how far behind it is,
    by scale, is added to output; move adds the node's own sideways movement, per metre (bad_life).
    look [x, y] is where it looks, each from -1 to 1; lookAt [x, y, z] is a point of the world it keeps
    looking at, from height metres over the node, range metres away being all the way to a side.
    lipSync opens the mouth with a voice: how loud the Sound on the rig's node or under it is where it
    is playing (or the one on the node at sound, a path from the rig's node). Under floor it is shut,
    gain is how fast it opens with loudness, and all the way open adds amount to the parameter. It is by
    loudness, not by vowels. voice (0 to 1) holds the loudness at a number in place of the Sound's, to
    try a mouth in the editor, where sounds do not play; clearVoice gives it back (bad_voice).
    A clip's parameter tracks ("parameters": [{"name", "keys": [{"t", "v"}]}] in a .mhclip) go to this rig
    from the Animator on the same node, over it or right under it, between the base and the expressions.
    A puppet's file may carry a life of its own, which its rig takes unless the scene has one.
    A refused call changes nothing. Returns the state: for each parameter its value and
    the value drawn, the expressions, the one that is on, and how many meshes follow.
    """
    params: dict[str, Any] = {"name": name}
    for key, val in (
        ("values", values),
        ("parameters", parameters),
        ("removeParameters", removeParameters),
        ("reset", reset),
        ("expressions", expressions),
        ("expression", expression),
        ("fade", fade),
        ("life", life),
        ("look", look),
        ("lookAt", lookAt),
        ("voice", voice),
        ("deformers", deformers),
    ):
        if val is not None:
            params[key] = val
    if clearVoice:
        params["voice"] = None
    return _call("set_expression_rig", params)


@mcp.tool()
def set_liquid_volume(
    name: str,
    extents: list[float] | None = None,
    cellSize: float | None = None,
    capacity: int | None = None,
    viscosity: float | None = None,
    stiffness: float | None = None,
    restDensity: float | None = None,
    gravityScale: float | None = None,
    spread: float | None = None,
    granular: bool | None = None,
    frictionAngle: float | None = None,
    cohesion: float | None = None,
    castShadows: bool | None = None,
    color: list[float] | None = None,
    opacity: float | None = None,
    refraction: float | None = None,
    waveRefraction: bool | None = None,
    reflection: float | None = None,
    localLights: bool | None = None,
    surfaceLevel: float | None = None,
    drawParticles: bool | None = None,
    buoyancy: bool | None = None,
    density: float | None = None,
    drag: float | None = None,
    material: str | None = None,
    fill: list[dict[str, Any]] | None = None,
) -> str:
    """Liquid volume on a node (create one with create_node kind=liquidVolume): a liquid made of particles,
    simulated on the GPU. It pours, splashes, runs downhill and fills what holds it. It runs in Play and in
    the game, on a renderer that computes on the GPU (Vulkan, WebGPU, OpenGL 4.3); the editor shows its box
    and the blocks it starts filled with.

    Everything is in the world: extents [x, y, z] is half the size of the box around the node (the node's
    rotation and scale are not read), and the liquid never leaves it; it keeps three cells inside its sides.
    The ground is the static colliders inside the box, as a height for each column: give a collider to the
    floor, the basin, the rim. It cannot fill a closed room or run under a bridge. Characters and moving
    bodies push it aside.

    cellSize (metres) is its detail and capacity the most particles (1024 to 1048576): four particles fill a
    cell, so 100000 particles at 0.1 are 25 cubic metres. A box of more than about two million cells takes
    larger cells. Changing extents, cellSize or capacity empties it.
    viscosity 0 water, 1 and more honey (higher also calms a pool sooner); stiffness how hard it resists
    being squeezed (0.1 to 12); gravityScale.
    granular true makes it sand (gravel, earth) instead of a liquid: it stands in a heap, slides where the
    heap is steeper than frictionAngle (degrees, 5 to 60: dry sand 30 to 35, gravel 40), a blade pushes it in
    a pile and a bucket carries it. cohesion (0 to 4) makes it hold together as wet sand does, 0 dry. With
    granular, the box colliders that move (kinematic or dynamic) are met as the boxes they are, turned as
    their nodes are: build a blade, a bucket or a truck's bed from box colliders, each on its own node, and
    move the nodes (a plate counts as at least a cell and a half thick). Static colliders are still the
    ground, a height for each column. Nothing floats in it, and it is drawn opaque in `color`, with a grain.
    Ground that can be dug is a `fill` block of it lying on the floor. castShadows true (granular only,
    off by default) makes the heap shade the ground, what stands by it and itself, under the sun and the
    spot lights (not the point lights); it takes the shadows of everything else either way.
    Look: color [r, g, b], opacity (how fast it hides what is behind it, 1 / metres), refraction (how far it
    bends what is seen through it, 0 none), waveRefraction (true, the default: only the waves bend it, so still liquid
    shows what is under it where it is and what floats leaves no outline of itself; false shifts the whole
    view through it as well), reflection (0 to 1, 0 by default: how much it mirrors what stands round it; 1 is
    water, a mirror at a low angle and clear from above; it mirrors the lit surfaces, the sky and the fog the
    picture shows, not particles, emissive glow, sprites or transparent materials, and, for the rest, the
    light from all round), localLights (false by default: true, the point and spot lights light it one by
    one, each where it reaches the liquid, as bright as it is there, with its cone and kept off by what casts
    its shadow, the six nearest that reach the liquid's box; false, they are taken together at the middle of
    the box, the same over the whole liquid and through walls), surfaceLevel (0.05 to 0.9: lower is fatter and keeps thin
    sheets). drawParticles shows the particles instead, with the library material `material`.
    spread (0 to 2, 0 by default) makes thin layers run: liquid less than a cell deep cannot push itself apart,
    so at 0 what lands on a flat stone stays there in a heap, as honey would; at 1 it runs as a sheet of water
    does, to the edge and off it. Not read by a granular material.
    buoyancy: dynamic bodies float by the liquid's density (kg/m3, water 1000) against their own, which is
    their collider's mass over its volume; a collider with no mass set is as dense as water. drag is how
    fast a body takes the liquid's velocity, per second.
    fill replaces the blocks of the world that are full of liquid at the start: [{"center": [x, y, z],
    "halfSize": [x, y, z]}]. For liquid that keeps coming, add Liquid emitters under the node. Reading the
    liquid (level, fill, current) is for behaviours (LiquidVolume.h): there is no MCP for it. Returns the state.
    """
    params: dict[str, Any] = {"name": name}
    for key, val in (
        ("extents", extents),
        ("cellSize", cellSize),
        ("capacity", capacity),
        ("viscosity", viscosity),
        ("stiffness", stiffness),
        ("restDensity", restDensity),
        ("gravityScale", gravityScale),
        ("spread", spread),
        ("granular", granular),
        ("frictionAngle", frictionAngle),
        ("cohesion", cohesion),
        ("castShadows", castShadows),
        ("color", color),
        ("opacity", opacity),
        ("refraction", refraction),
        ("waveRefraction", waveRefraction),
        ("reflection", reflection),
        ("localLights", localLights),
        ("surfaceLevel", surfaceLevel),
        ("drawParticles", drawParticles),
        ("buoyancy", buoyancy),
        ("density", density),
        ("drag", drag),
        ("material", material),
        ("fill", fill),
    ):
        if val is not None:
            params[key] = val
    return _call("set_liquid_volume", params)


@mcp.tool()
def set_liquid_emitter(
    name: str,
    rate: float | None = None,
    halfSize: list[float] | None = None,
    velocity: list[float] | None = None,
    drain: bool | None = None,
    radius: float | None = None,
    active: bool | None = None,
) -> str:
    """Liquid emitter on a node (create one with create_node kind=liquidEmitter, parent = the liquid volume's
    node or one under it): a tap or a drain. As a tap it puts rate particles a second (four fill a cell)
    into the box of halfSize [x, y, z] around the node, moving at velocity [x, y, z] metres a second along
    the node's own axes: turn the node to aim the stream. With drain true it takes away the liquid within
    radius metres of the node instead. active false stops it. Returns the state.
    """
    params: dict[str, Any] = {"name": name}
    for key, val in (
        ("rate", rate),
        ("halfSize", halfSize),
        ("velocity", velocity),
        ("drain", drain),
        ("radius", radius),
        ("active", active),
    ):
        if val is not None:
            params[key] = val
    return _call("set_liquid_emitter", params)


@mcp.tool()
def set_liquid_surface(
    name: str,
    halfX: float | None = None,
    halfZ: float | None = None,
    cellSize: float | None = None,
    waveSpeed: float | None = None,
    damping: float | None = None,
    maxWave: float | None = None,
    push: float | None = None,
    color: list[float] | None = None,
    opacity: float | None = None,
    refraction: float | None = None,
    waveRefraction: bool | None = None,
    reflection: float | None = None,
    localLights: bool | None = None,
    buoyancy: bool | None = None,
    density: float | None = None,
    drag: float | None = None,
) -> str:
    """Liquid surface on a node (create one with create_node kind=liquidSurface): a sheet of water with waves,
    for a lake, a pond or a puddle. It is a rectangle of the world at the node's height, halfX by halfZ
    metres each way from the node (rotation and scale are not read). Waves travel on it, meet the shore and
    come back; what moves through it leaves a wake. It does not pour or fill: for that use a liquid volume.
    It is much cheaper than one. It runs in Play and in the game, on a renderer that computes on the GPU.

    The shore is where a static collider stands over the level: those places are dry. Put the node at the
    height of the water and colliders on the bed and the banks; with none under it, it is water all over.
    cellSize (metres) is the detail of the waves, 512 cells a side at most. waveSpeed metres a second;
    damping how fast the waves die, per second; maxWave how far from the level a wave may reach, metres;
    push how hard what moves through the water pushes it, the size of a wake.
    Look: color [r, g, b], opacity (1 / metres: the shallows stay clear and the deep takes the colour),
    refraction, waveRefraction, reflection, localLights, buoyancy, density and drag as set_liquid_volume. A splash and reading the water's height
    are for behaviours (LiquidSurface.h). Returns the state.
    """
    params: dict[str, Any] = {"name": name}
    for key, val in (
        ("halfX", halfX),
        ("halfZ", halfZ),
        ("cellSize", cellSize),
        ("waveSpeed", waveSpeed),
        ("damping", damping),
        ("maxWave", maxWave),
        ("push", push),
        ("color", color),
        ("opacity", opacity),
        ("refraction", refraction),
        ("waveRefraction", waveRefraction),
        ("reflection", reflection),
        ("localLights", localLights),
        ("buoyancy", buoyancy),
        ("density", density),
        ("drag", drag),
    ):
        if val is not None:
            params[key] = val
    return _call("set_liquid_surface", params)


@mcp.tool()
def set_swarm(
    name: str,
    extents: list[float] | None = None,
    cellSize: float | None = None,
    capacity: int | None = None,
    totalLimit: int | None = None,
    goal: list[float] | None = None,
    agentRadius: float | None = None,
    agentHeight: float | None = None,
    agentSpeed: float | None = None,
    speedVariation: float | None = None,
    agentHealth: float | None = None,
    corpseSeconds: float | None = None,
    ragdolls: int | None = None,
    agentDamage: float | None = None,
    attackReach: float | None = None,
    attackSeconds: float | None = None,
    attackStrike: float | None = None,
    attackClip: str | None = None,
    statuses: list[dict] | None = None,
    navAreas: bool | None = None,
    navMesh: bool | None = None,
    acceleration: float | None = None,
    stepHeight: float | None = None,
    climbSpeed: float | None = None,
    climbCost: float | None = None,
    patience: float | None = None,
    crowdCost: float | None = None,
    overClimbCost: float | None = None,
    pileSlope: float | None = None,
    mesh: str | None = None,
    walkClip: str | None = None,
    deathClip: str | None = None,
    poseCount: int | None = None,
    modelScale: float | None = None,
    modelYaw: float | None = None,
    sizeVariation: float | None = None,
    walkRate: float | None = None,
    lodDistance: float | None = None,
    drawDistance: float | None = None,
    castShadows: bool | None = None,
    animationDistance: float | None = None,
    farPoses: int | None = None,
    shadowDistance: float | None = None,
    material: str | None = None,
    spawn: list[dict[str, Any]] | None = None,
    variants: list[Any] | None = None,
) -> str:
    """Swarm on a node (create one with create_node kind=swarm): a crowd simulated on the GPU. Tens of
    thousands of agents walk to a goal, do not overlap, and where a wall is in their way they pile up
    against it and climb over. It runs in Play and in the game, on a renderer that computes on the GPU
    (Vulkan, WebGPU, OpenGL 4.3); the editor shows its box, goal and batches.

    The box: extents [x, y, z] is half its size, around the node (the node's position only: rotation and
    scale are not read). Everything is in world coordinates. The static colliders inside the box are the
    ground and the walls: give the floor and every wall a collider, or the agents walk at the bottom of
    the box and through the scenery. cellSize is the side of a cell of its map (0.5 m; a box over 256 m
    takes larger cells). capacity is the most agents alive at once (64 to 262144).
    totalLimit is the most there will ever be, the dead counted ("this level has 1000 zombies"): once that
    many have come in, from the initial batches and every spawner together, no more come. 0 is without end.

    Where they go: goal [x, y, z]. A wall is not closed to them but dear: climbCost is how many metres
    of walking a metre of wall is worth (high and they look for a gap, low and they go straight at it).
    stepHeight is the tallest step they walk up alone; anything taller is a wall, where they climb over
    each other at climbSpeed (0: they never pile up), in a pile of slope pileSlope (height for each metre
    from the wall; low is a long ramp).

    Jams: patience (seconds, 0 by default: off) is how long an agent stands held up before it takes
    another way. Those at the mouth of a jammed gap keep going through it; those behind go to the next
    gap that is not jammed; those held up there too go over the wall. crowdCost is how many times more
    the ground packed with held up agents costs to those looking for another way (8 by default; high
    and they leave for a far gap sooner). overClimbCost is the climbCost of those that go over (1 by
    default). No agent walks back against the cheapest way.

    Agents: agentRadius (the sphere each is to the others), agentHeight, agentSpeed with speedVariation
    (0 to 0.9), agentHealth, corpseSeconds (how long the dead lie before their place is free),
    acceleration. statuses: the states some agents can be put in, 8 at most, each
    {"name", "speed"?, "damage"?, "linger"?, "emitter"?, "rate"?, "spread"?, "spreadSeconds"?,
    "tint"?, "tintAmount"?}: fire, ice, tar, poison, anything
    that changes the speed, hurts over time and shows an effect. speed is the share of its speed an
    agent in the state walks at (1 unchanged, 0.25 a quarter, 0 still, up to 4); damage the health it
    loses each second (it dies of it as of any damage); emitter the name of a child node of the swarm
    with a particle emitter (rate 0, world space) that puts out `rate` particles a second at each agent
    in the state, its maxParticles the most at once ("" shows nothing). Agents are put in a state two
    ways: a behaviour calls Swarm::applyStatus(index, center, radius, seconds) (statusIndex(name) gives
    the index), or the scene has a node named "SwarmStatus <name> ..." with a collider set as a
    trigger (a sphere, a capsule, or a box taken as a capsule along its longer side): whoever is
    inside is in the state, and for `linger` seconds after leaving. Such nodes may move and are read
    a few times a second; the answer's sceneStatusZones says how many were found. In several states at
    once the speeds multiply and the damages add. A state's "attack" is the share of its damage an
    agent in it deals to a target (0: none, frozen). agentDamage is what each agent deals a second to
    a target it reaches, attackReach how far beyond touching it still reaches; the targets (the
    player, a tower, a barricade) are told to the swarm by a behaviour (Swarm::addTarget), which also
    takes what was dealt (takeTargetDamage): the health is the game's. attackSeconds 0 (default): an
    agent hurts a target all the while it touches it and walks on. Above 0 it is an attack: the agent
    stops at the target, turns to it and attacks once every attackSeconds, drawn in attackClip (a clip
    file like walkClip, played over each attack; none: it stands in its walk), and each attack lands
    one blow at attackStrike (0 to 1, a share of the attack) worth agentDamage * attackSeconds. Two options, off unless set: spread is the chance
    each second that an agent touching one in the state catches it, for spreadSeconds (in a packed
    crowd a state that spreads and lasts reaches everyone); tintAmount (0 to 1) draws an agent in the
    state with its material's colour moved that much towards tint [r, g, b] (rag dolls are not
    tinted; each tinted state keeps one more set of draws). navAreas (on by default): nodes named
    "NavArea <cost> ..." with a trigger box make the ground inside cost that many times more on the
    crowd's way to its goal (0: avoided), the same nodes a navigation mesh reads. navMesh (off by
    default): the way keeps to the floor of the scene's Navigation node (a mesh or a grid, the one
    made for agents at least as wide as agentRadius); ground that is not its floor (beside a wall,
    a gap its agents do not fit through, under a low ceiling) costs a thousand times more, so it
    is crossed only where there is no other way; read in the game once the navigation is baked,
    and again when its floor changes, a little each update. ragdolls (0 to
    4096, 0 none): how many of the dead are a rag doll at a time instead of
    playing deathClip. The GPU throws them as a blast threw them and stops them at the ground and walls
    of the swarm's own map (nothing passes under a bridge; they touch no physics body and nobody gets up).
    Humanoid models only, found by bone names (hips or pelvis, head, and for each side arm, forearm, upleg or
    thigh, leg or calf, the side first as LeftArm or last as UpperArm_L / Shoulder_L / Elbow_L / LowerLeg_L);
    with several models each gets an equal share, and every model has to be one. A
    doll is drawn in rigid pieces, so its joints do not bend smoothly. Make it at least the deaths expected
    in corpseSeconds.

    Drawn as: mesh is a skinned library mesh with ONE material, walkClip and deathClip clip files (as an
    Animator's clip); with no mesh they are capsules, with no deathClip the dead are laid down. poseCount
    (1 to 64) is the steps each clip is drawn in, two draws each. modelScale, modelYaw (degrees, for a
    model that does not face +Z), sizeVariation (0 to 0.5), walkRate. Beyond lodDistance an agent is
    drawn with the mesh's coarse triangles and beyond drawDistance not at all. castShadows: the near
    ones. material: a library material, "" for the untextured one.

    Detail by distance: shadowDistance is how far the agents cast shadows (0: as far as lodDistance);
    shadows cost about as much as drawing the agents again, so a short one is the first thing to try
    when a camera near the crowd is slow. Beyond animationDistance an agent does not walk through the
    poses: it stands in one of farPoses still poses (1 to 4, always the same one for an agent) and the
    dead lie as the death clip ends; it still moves, is hurt and dies. 0: every agent walks. That
    saves draws, not work for each agent: where they walk a model costs a draw for each pose of both
    clips, where they do not, farPoses + 1. Each different distance among lodDistance, shadowDistance
    and animationDistance starts one more level with its own draws (4 levels at most), so equal
    distances are cheaper. All of them, drawDistance too, are multiplied by the project's LOD bias
    (project.json graphics.lod.bias).

    variants is more models, for a crowd that is not one character: a list of mesh ids or of
    {"mesh": id, "material": id} (no material, or "": the swarm's). Each agent is drawn as one of the
    models, mesh (when there is one) and these, always the same one, in equal shares. All walk and die
    with walkClip and deathClip, so their skeletons have to carry the bone paths the clips name. Each
    model costs the draws of one (two a pose): lower poseCount as the list grows (8 models at 12 poses
    is 384 draws). Up to 32. The list replaces the one before, [] takes them all away (bad_variants,
    unknown_mesh, unknown_material).

    spawn replaces the batches there at the start: [{"center": [x, y, z], "halfSize": [x, y, z],
    "count": n}]. For agents that keep coming, add Swarm spawners under the node. Damage, shots,
    queries and events are for behaviours (Swarm.h): there is no MCP for them. Returns the state.
    """
    params: dict[str, Any] = {"name": name}
    for key, val in (
        ("extents", extents),
        ("cellSize", cellSize),
        ("capacity", capacity),
        ("totalLimit", totalLimit),
        ("goal", goal),
        ("agentRadius", agentRadius),
        ("agentHeight", agentHeight),
        ("agentSpeed", agentSpeed),
        ("speedVariation", speedVariation),
        ("agentHealth", agentHealth),
        ("corpseSeconds", corpseSeconds),
        ("ragdolls", ragdolls),
        ("agentDamage", agentDamage),
        ("attackReach", attackReach),
        ("attackSeconds", attackSeconds),
        ("attackStrike", attackStrike),
        ("attackClip", attackClip),
        ("statuses", statuses),
        ("navAreas", navAreas),
        ("navMesh", navMesh),
        ("acceleration", acceleration),
        ("stepHeight", stepHeight),
        ("climbSpeed", climbSpeed),
        ("climbCost", climbCost),
        ("patience", patience),
        ("crowdCost", crowdCost),
        ("overClimbCost", overClimbCost),
        ("pileSlope", pileSlope),
        ("mesh", mesh),
        ("walkClip", walkClip),
        ("deathClip", deathClip),
        ("poseCount", poseCount),
        ("modelScale", modelScale),
        ("modelYaw", modelYaw),
        ("sizeVariation", sizeVariation),
        ("walkRate", walkRate),
        ("lodDistance", lodDistance),
        ("drawDistance", drawDistance),
        ("castShadows", castShadows),
        ("animationDistance", animationDistance),
        ("farPoses", farPoses),
        ("shadowDistance", shadowDistance),
        ("material", material),
        ("spawn", spawn),
        ("variants", variants),
    ):
        if val is not None:
            params[key] = val
    return _call("set_swarm", params)


@mcp.tool()
def set_navigation(
    name: str,
    size: list[float] | None = None,
    cellSize: float | None = None,
    agentRadius: float | None = None,
    agentHeight: float | None = None,
    stepHeight: float | None = None,
    probeUp: float | None = None,
    probeDown: float | None = None,
    layerMask: int | None = None,
    bakeOnStart: bool | None = None,
    bake: bool = False,
    pathFrom: list[float] | None = None,
    pathTo: list[float] | None = None,
    plane: str | None = None,
    method: str | None = None,
    background: bool | None = None,
) -> str:
    """Navigation on a node (create one with create_node kind=navigation): the walkable floor of the
    scene, measured from the colliders that stand still
    (moving bodies, characters and triggers are left out). Nav agents and Scene::findPath use the first
    active Navigation of the scene. The node is the middle of the area and the height of its floor;
    the area does not turn with the node.

    size = [width x, depth z] in metres; cellSize the side of a cell (about half the agent's radius to
    its whole radius); agentRadius and agentHeight the agent a cell must have room for; stepHeight the
    highest step between two cells. probeUp is how far above the node the ray that looks for the floor
    starts and probeDown how far below it reaches: under a roof keep probeUp lower than the ceiling,
    on open ground with hills raise both. layerMask: which physics layers are floor and obstacle.
    The grid is not saved: the game measures it when the scene starts (bakeOnStart, on by default) and
    when a behaviour calls requestBake, as a dungeon builder does after it builds.
    bake=True measures it now in the editor, to check it: the answer then has cols, rows, walkable
    (cells) and bakeMs. pathFrom and pathTo ([x, y, z] world, both) ask for a path over the baked grid:
    pathFound and path, the points to walk through, the goal last.
    plane "xz" (default) is that 3D floor. plane "xy" is for a 2D world: the area is size wide (x) and
    high (y) around the node, at the node's z; no floor is looked for, a cell is walkable when an
    agent's circle there touches no static collider (agentHeight, stepHeight and the probes are not
    used), and agents move in x and y without turning the node.
    method, on plane "xz": "mesh" (default) holds the floor as polygons, built with Recast from the
    triangles of the static colliders found between probeDown below the node and probeUp (plus the
    agent's height) above it, with paths by Detour. It follows walls at any angle, keeps agentRadius
    away from every wall and agentHeight under every ceiling, walks ramps up to 45 degrees and steps up
    to stepHeight, and has floors one above another (a bridge, a second storey): raise probeUp to take
    the upper floors in. cellSize is then the side of the boxes the world is measured with, never
    wider than half agentRadius. After bake=True the answer has polygons, tiles and bakeMs, not cols
    With the mesh two kinds of nodes are read at each bake, by name. A node named "NavLink ..." with a
    child node is a way that is not floor, from the node to its first child (a drop, a jump, a ladder),
    both ways unless the name has "one way"; both ends must be within about half a metre of floor. An
    agent crosses it in a straight line (NavAgent::onLink is true meanwhile); one with a character
    controller is only steered along the ground, so its links should be drops and steps. A node named
    "NavArea <cost> ..." with a box collider (make it a trigger) makes the floor inside the box cost
    that much a metre in a path, plain floor being 1 ("NavArea 4 mud"); "NavArea 0" is no floor.
    A scene may have several Navigation nodes with different agentRadius: each nav agent uses the one
    made for the narrowest agent at least as wide as its own radius. A behaviour that opens a door or
    drops a wall calls Navigation::requestBake(boxMin, boxMax): only the tiles the box touches are
    built again.
    background=True (mesh only) bakes on another thread while the game runs: the mesh takes the place
    of the old one some updates later, agents waiting for the first one, so a large level does not
    hold a frame. bake=True in the editor is always done at once.
    and rows. "grid" is the square cells described above, one height a cell. plane "xy" always uses the
    grid; the answer's method says which is in use.
    Errors: no_navigation_on_node, bad_<field>, bad_path; nothing changes on an error.
    """
    params: dict[str, Any] = {"name": name}
    for key, val in (
        ("method", method),
        ("background", background),
        ("size", size),
        ("cellSize", cellSize),
        ("agentRadius", agentRadius),
        ("agentHeight", agentHeight),
        ("stepHeight", stepHeight),
        ("probeUp", probeUp),
        ("probeDown", probeDown),
        ("layerMask", layerMask),
        ("bakeOnStart", bakeOnStart),
        ("plane", plane),
        ("pathFrom", pathFrom),
        ("pathTo", pathTo),
    ):
        if val is not None:
            params[key] = val
    if bake:
        params["bake"] = True
    return _call("set_navigation", params)


@mcp.tool()
def set_nav_agent(
    name: str,
    attach: bool = False,
    speed: float | None = None,
    stoppingDistance: float | None = None,
    turnSpeed: float | None = None,
    radius: float | None = None,
    avoidance: bool | None = None,
    avoidLayers: int | None = None,
) -> str:
    """Nav agent on a node: it walks the node to a destination along the scene's Navigation. attach=True
    puts one on the node if it has none. A behaviour gives the destination at run time
    (NavAgent::setDestination, Navigation.h); nothing moves in the editor. A node that also has a
    character controller is moved through it, so it collides and falls; a node without one is moved
    directly and kept on the grid's floor.
    speed in metres a second, stoppingDistance how near the destination counts as arrived, turnSpeed
    the degrees a second the node turns to face the way it walks (+Z forward; 0 leaves its rotation).
    avoidance (on by default) makes it walk round the other agents, the characters and the bodies that
    are not static (box, sphere and capsule colliders, each taken as a circle); when something that
    stands still blocks its way for a second it looks for another way, and waits if there is none
    (NavAgent::blocked). radius is how wide it is to the others, in metres; avoidLayers a bit mask of
    the layers of characters and bodies it walks round (all by default; other agents always count).
    Errors: no_nav_agent_on_node, bad_<field>.
    """
    params: dict[str, Any] = {"name": name}
    if attach:
        params["attach"] = True
    for key, val in (
        ("speed", speed),
        ("stoppingDistance", stoppingDistance),
        ("turnSpeed", turnSpeed),
        ("radius", radius),
        ("avoidance", avoidance),
        ("avoidLayers", avoidLayers),
    ):
        if val is not None:
            params[key] = val
    return _call("set_nav_agent", params)


@mcp.tool()
def set_dungeon_builder(
    name: str,
    rooms: list[dict[str, Any]] | None = None,
    seed: int | None = None,
    randomSeed: bool | None = None,
    cellSize: float | None = None,
    roomCount: int | None = None,
    attempts: int | None = None,
    startRoom: str | None = None,
    endRoom: str | None = None,
    doorCap: str | None = None,
    doorPrefix: str | None = None,
    generateOnStart: bool | None = None,
    generate: bool = False,
    clear: bool = False,
    model: str | None = None,
    grid: list[int] | None = None,
    roomSize: list[int] | None = None,
    corridorWidth: int | None = None,
    loops: float | None = None,
    caveFill: float | None = None,
    caveSmooth: int | None = None,
    floorTile: int | None = None,
    wallTile: int | None = None,
    wallColliders: bool | None = None,
    wallThickness: float | None = None,
    spawns: list[dict[str, Any]] | None = None,
    spawnEvery: int | None = None,
    spawnBudget: float | None = None,
    spawnBudgetFar: float | None = None,
    locks: list[dict[str, Any]] | None = None,
    doorway: str | None = None,
    wallAuto: bool | None = None,
    doorTile: int | None = None,
    corridorDoor: str | None = None,
    pieceGrid: list[int] | None = None,
    edgePrefix: str | None = None,
    borderEdge: str | None = None,
    emptyWeight: float | None = None,
    sample: str | None = None,
    walkable: list[int] | None = None,
    floors: int | None = None,
    floorHeight: float | None = None,
    stairs: str | None = None,
    shareWalls: bool | None = None,
    wallPrefix: str | None = None,
    instanced: bool | None = None,
    tiles3d: bool | None = None,
    floorPrefab: str | None = None,
    wallPrefab: str | None = None,
    stamp: bool | None = None,
) -> str:
    """Dungeon builder on a node (create one with create_node kind=dungeonBuilder): a level made from a
    seed, by one of six models. All give the same kind of plan (rooms, links, steps, start and end).

    stamp (off by default; the models that make nodes: prefabs, pieces, free): for making a map by hand.
    What generate builds is moved beside the builder, under a node "<builder's node> Map", in place of
    whatever of that map stood where the new level is; the rest of the map stays. Move the builder and
    generate again to add to the map. The builder's own "Generated" child is then empty.

    model "tiles" (2D): rooms and corridors drawn by the algorithm onto the Tilemap of the node or of a
    child (a child "Tiles" is made if there is none; set its sheet with set_tilemap). grid = [width,
    height] in tiles (each 8 to 256, 4096 tiles in all at most), roomSize = [least, most] tiles a room
    is wide and deep, corridorWidth 1 to 4 tiles, loops 0 to 1 (how likely a room gets a corridor more
    than it needs), floorTile and wallTile the sheet indices drawn (-1 leaves them empty), wallColliders
    (on by default) static box colliders over the walls, under a "Generated" child of the tilemap's
    node, wallThickness metres thick across the map's plane. roomCount, attempts, seed, randomSeed,
    generateOnStart, generate and clear work as below; a room's cell is then a tile, and its node is "".
    The tilemap lies on its node's XY plane: use a Navigation with plane "xy" for paths over it.
    wallAuto (tiles and caves) picks each wall by its neighbours: it is drawn with wallTile plus 0 to
    15, the sum of 1 if the tile above it (+y) is a wall too, 2 for the one to its right, 4 for the one
    below, 8 for the one to its left, so the sheet has the sixteen wall tiles one after another from
    wallTile. Where a corridor meets a room (tiles only) doorTile is the sheet index drawn across the
    corridor (-1: floor) and corridorDoor a prefab put there as a node "Door n" under "Generated", its
    origin in the middle of the corridor, made for a corridor that runs along y and turned a quarter
    about z where one runs along x; the answer's corridorDoors is how many there are.

    model "caves" (2D): a cave grown onto the same Tilemap, with grid, floorTile, wallTile,
    wallColliders and wallThickness as in "tiles". The grid is filled with rock at random and smoothed;
    caveFill 0.3 to 0.6 is how much starts as rock (more: narrow and winding; less: wide halls, 0.45 by
    default), caveSmooth 0 to 8 how many times it is smoothed (4), corridorWidth how wide the tunnels
    that join the parts that came out apart are. A cave has no rooms: the plan's rooms are its
    chambers, the widest open places (each a square of floor round its middle, cells [w, d]), at most
    roomCount of them; every floor tile belongs to its nearest chamber and chambers that touch are
    linked. complete is false when the cave has fewer chambers than roomCount: ask for fewer, or a
    larger grid. roomSize and loops are not used.

    spawns (any model) replaces the list of what is put in the level after it is built, enemies,
    loot, props: [{"prefab": id, "point": "Spawn", "where": "any"|"start"|"end"|"between"|"notStart",
    "minSteps": 0, "maxSteps": -1, "chance": 1, "chanceFar": -1, "weight": 1, "max": 0, "perRoom": 0}].
    A rule takes spawn points and puts its prefab on each as a node "Spawn n" under "Generated". With
    prefabs, a point is a node inside a room prefab whose name starts with the rule's point ("Spawn
    Enemy", "Spawn Chest"...; "" takes any node another rule names): the prefab goes there, facing the
    node's +Z. With tiles or caves, every room gets points of its own, one for every spawnEvery tiles of its
    floor on tiles picked at random (never the middle one), and point is not looked at. where is the
    room's role (between: neither start nor end); minSteps and maxSteps how many rooms from the start
    (-1: no limit); chance how likely a point gets the prefab, and chanceFar (0 to 1, -1 off) the same
    in the farthest room, with the rooms between in proportion: more enemies the deeper, or less loot;
    weight is for rules after the same point (a point holds one thing); max and perRoom are the most
    in the level and in a room (0: no limit): a boss is where "end" with max 1, a key "notStart" with
    max 1. The same seed puts the same things in the same places. The answer has spawnPoints and, for
    each rule, placed. More a rule may have: "countMin" and "countMax" make a group (that many of the
    prefab on a point it takes, one on the point and the rest in a ring "spread" metres round it; a
    group counts as one for max and perRoom); "apart" metres to keep from the others of the same rule;
    "cost" what each one takes of its room's budget; "minZone" and "maxZone" the zones of the mission
    (below) a room must be in (-1: no limit). spawnBudget is what a room has to spend on the rules that
    have a cost (a rule takes no point of a room that cannot pay for one more; 0: no budget), and
    spawnBudgetFar the same in the farthest room, the rooms between in proportion (-1: the same
    everywhere): spawnBudget=4, spawnBudgetFar=12 with a rat of cost 1 and an ogre of cost 4 fills the
    far rooms with more, or with worse.

    locks (any model) is the mission: [{"key": prefab, "door": prefab or "", "point": "Spawn Key"}], one
    entry a key, the first is key 1 ([] for none; 16 at most, and no more than the farthest room is
    rooms from the start). The rooms are cut into zones by their steps: zone 0 round the start, one more
    a key, the end room in the last. Every link between rooms of two zones is locked by the farther
    zone's key, loops included, and key n is in a room of zone n - 1, away from the ways it opens, so
    the level can always be played in order and the end is behind the last key. The key prefab is put in
    its room as a node "Key n", on a spawn point whose name starts with point (any point of the room if
    there is none, the middle of the room if it has no points). With prefabs, every door between two
    zones gets the door prefab as a node "Lock n m" (placed like doorCap); tiles and caves have no doors
    to lock and get the keys and the zones only. What a key and a lock do is the game's: tell them by
    the number in the name. The plan in the answer has, for each room, zone, and locks [{rooms [a, b],
    key}] and keyRooms.

    model "learned" (2D, wave function collapse from an example): the level is drawn onto a Tilemap as
    in "tiles" (grid, wallColliders, wallThickness; a child "Tiles" with the example's sheet is made if
    there is none), out of an example painted by hand: another Tilemap, on a child of the node called
    sample ("Sample"). Every three by three block of tiles of the example is a pattern, and every three
    by three of the level is one of them, so walls stay closed and corridors as wide as painted; a
    pattern is as likely as it is common in the example, and the level's rim holds what the example's
    rim holds (paint the example with a rim of empty tiles, or of wall). walkable lists the sheet
    indices one can walk on ([]: floorTile); the other tiles are walls. The plan's rooms are chambers,
    as in "caves". Paint the example with set_tilemap, three tiles a side at least and the larger the
    better, and turn its node off (set_active) so the game does not draw it. generate answers false
    with an error when nothing can be made from the example.

    model "pieces" (wave function collapse): rooms lists piece prefabs, a cell each (width and depth
    are not used), and pieceGrid = [width, height] cells (each 2 to 64) is filled with them where their
    sides fit. A side is named by a node inside the piece whose name starts with edgePrefix ("Edge"),
    placed towards that side: "Edge road", "Edge wall brick"; a side with no such node is blank. Two
    pieces stand side by side only where the two sides that touch have the same name, and a piece is
    turned by quarter turns as needed. A side can be walked through unless it is blank or its name
    starts with "wall" (those only make walls of a kind meet). borderEdge is what the sides on the rim
    of the grid must be ("" blank: a closed level); emptyWeight how often a cell is left with no piece,
    next to the pieces' weights (0: every cell has one). The plan's rooms are the cells one can walk
    to, the largest connected group: one room a cell ("Room n"; other pieces are "Piece n"), linked
    through open sides, each also a door two rooms share, so doorway, locks and spawns work as with
    prefabs (a spawn point is a node inside a piece). roomCount is the least rooms wanted (complete is
    false with fewer), startRoom and endRoom pieces to start and end on where the level has them,
    cellSize the side of a cell. generate answers false with an error when the pieces cannot fill the
    grid: a set needs pieces that close a way (a dead end) or the rim cannot be blank.

    model "free": room prefabs set door to door on no grid. rooms, startRoom, endRoom, doorCap, doorway,
    locks and spawns as with "prefabs", but a room goes wherever its door meets an open door, at
    whatever angle the two doors give, if its footprint then overlaps no other room's. A room's width
    and depth (cells of cellSize) are only that footprint, a box round the prefab's origin. A door is
    a node named with doorPrefix anywhere on the room's outline, its +Z the way out of the room; one
    that is not turned outwards opens straight out of the nearest side of the footprint. A door at a
    corner turned 45 degrees gives levels that turn by 45. floors and shareWalls do not apply.

    More for some models:
    floors (1 to 16), floorHeight, stairs (model "prefabs"): floors one above another, each planned on
    its own with roomCount rooms and set floorHeight above the one before, its start room right over
    the end room of the floor below; the two are linked in the plan and the stairs prefab is put in the
    middle of the lower one as "Stairs n" (a staircase, a lift, a ladder: the two room prefabs must let
    it through). The level's start is the lowest floor's and its end the highest's.
    shareWalls, wallPrefix ("Wall") (models "prefabs" and "pieces"): a node inside a room whose name
    starts with wallPrefix is a wall on the edge of the cell it is nearest; where two rooms have one on
    the same edge, only the first room's is kept.
    instanced (models "prefabs", "pieces", "free", and tiles with tiles3d): after the level is built,
    every mesh that two or more of its nodes draw with the same materials is drawn once as copies by a
    "Instances <mesh>" node (mesh instances) and taken off those nodes, which stay with their colliders.
    Skinned meshes, blended materials, material instances and effects are left alone. The answer's
    instancedCount says how many meshes became copies.
    tiles3d, floorPrefab, wallPrefab (models "tiles", "caves", "learned"): the level lies on the floor
    of a 3D world. Nothing is drawn on the Tilemap, which only gives the place and the tile size (the
    "Tiles" child the builder makes is turned so the map's y is the world's z); each floor tile gets
    floorPrefab and each wall tile wallPrefab, upright, as "Tile n" nodes; wall colliders rise from the
    floor by wallThickness; keys, locks, corridor doors and spawns stand upright. grid may then be up
    to 256 a side. Use instanced with it: a tile prefab that is only meshes then makes no node a tile,
    just one "Instances <mesh>" node with a copy for every tile; one with anything else in it (a
    collider, a light) is still a node a tile, its meshes drawn as copies.
    locks with model "tiles": the lock's door prefab is put on every way into every room of the key's
    zone ("Lock n m", in place of corridorDoor there), since a corridor may fork and a single way
    cannot be shut. Caves and learned levels have no doors to lock.

    model "prefabs" (default): room prefabs set door to door on a grid of cells.

    A room is a prefab a whole number of cells wide (x) and deep (z), its origin in the middle of its
    floor. A door is a node inside the prefab whose name starts with doorPrefix ("Door"), placed on the
    edge of the room where the opening is; the builder reads the cell and the side from its position.
    rooms replaces the list: [{"prefab": id, "width": cells, "depth": cells, "weight": how often}].
    cellSize is the side of a cell in metres, roomCount how many rooms, attempts how many seeds to try
    until a level has them all. startRoom and endRoom are prefab ids of the list (or ""): the room to
    start in, and one placed last, as far from the start as the level allows and nowhere else.
    doorCap is a prefab that closes a door that leads nowhere (origin in the middle of the opening, on
    the floor, +Z out of the room; "" leaves them open). The same rooms, settings and seed build the
    same level; randomSeed takes a seed from the clock instead. doorway is a prefab put on every door
    two rooms share (an arch, a frame, a door that opens), placed like doorCap, as "Doorway n"; a door
    the mission locked gets its lock's door instead. A door node may name a kind in square brackets
    right after the prefix ("Door[wide] N", "Door[secret]"): a door only joins a door of the same kind
    (one with no brackets only another with none), and for a door of a kind doorCap, doorway and a
    lock's door are first looked for as "<prefab> <kind>" ("Arch wide"), the plain prefab when there
    is no such one. The answer's doorKinds lists the kinds met.

    generate=True builds it now under a child node "Generated", replacing the one before: ordinary
    nodes (Room 0 Start, Room 1, ... and Cap n) that are saved with the scene. clear=True removes it.
    generateOnStart makes the game build it again when the scene starts. A Navigation in the scene is
    asked to bake again after a level is built in the game.
    Returns the settings and plan: seed, complete (false when fewer rooms than asked fit), doorsClosed
    and rooms [{index, prefab, node, cell [x, z], cells [w, d], turns (quarter turns), role
    start|end|room, steps (rooms from the start), links (rooms its doors lead to)}]; after generate,
    generated and, when false, error.
    Errors: no_dungeon_builder_on_node, bad_<field>, prefab_not_found; nothing changes on an error.
    """
    params: dict[str, Any] = {"name": name}
    for key, val in (
        ("rooms", rooms),
        ("seed", seed),
        ("randomSeed", randomSeed),
        ("cellSize", cellSize),
        ("roomCount", roomCount),
        ("attempts", attempts),
        ("startRoom", startRoom),
        ("endRoom", endRoom),
        ("doorCap", doorCap),
        ("doorPrefix", doorPrefix),
        ("generateOnStart", generateOnStart),
        ("model", model),
        ("grid", grid),
        ("roomSize", roomSize),
        ("corridorWidth", corridorWidth),
        ("loops", loops),
        ("caveFill", caveFill),
        ("caveSmooth", caveSmooth),
        ("floorTile", floorTile),
        ("wallTile", wallTile),
        ("wallColliders", wallColliders),
        ("wallThickness", wallThickness),
        ("spawns", spawns),
        ("spawnEvery", spawnEvery),
        ("spawnBudget", spawnBudget),
        ("spawnBudgetFar", spawnBudgetFar),
        ("locks", locks),
        ("doorway", doorway),
        ("wallAuto", wallAuto),
        ("doorTile", doorTile),
        ("corridorDoor", corridorDoor),
        ("pieceGrid", pieceGrid),
        ("edgePrefix", edgePrefix),
        ("borderEdge", borderEdge),
        ("emptyWeight", emptyWeight),
        ("sample", sample),
        ("walkable", walkable),
        ("floors", floors),
        ("floorHeight", floorHeight),
        ("stairs", stairs),
        ("shareWalls", shareWalls),
        ("wallPrefix", wallPrefix),
        ("instanced", instanced),
        ("tiles3d", tiles3d),
        ("floorPrefab", floorPrefab),
        ("wallPrefab", wallPrefab),
        ("stamp", stamp),
    ):
        if val is not None:
            params[key] = val
    if generate:
        params["generate"] = True
    if clear:
        params["clear"] = True
    return _call("set_dungeon_builder", params)


@mcp.tool()
def set_city_builder(
    name: str,
    buildings: list[dict[str, Any]] | None = None,
    seed: int | None = None,
    randomSeed: bool | None = None,
    cellSize: float | None = None,
    grid: list[int] | None = None,
    avenueEvery: int | None = None,
    avenueWidth: int | None = None,
    blockMin: int | None = None,
    blockMax: int | None = None,
    ringRoad: bool | None = None,
    parkChance: float | None = None,
    emptyChance: float | None = None,
    road: str | None = None,
    roadStraight: str | None = None,
    roadCorner: str | None = None,
    roadTee: str | None = None,
    roadCross: str | None = None,
    roadEnd: str | None = None,
    stamp: bool | None = None,
    districts: list[dict[str, Any]] | None = None,
    followTerrain: bool | None = None,
    generateOnStart: bool | None = None,
    generate: bool = False,
    clear: bool = False,
) -> str:
    """City builder on a node (create one with create_node kind=cityBuilder): a city seen from above,
    built out of prefabs that are a whole building each.

    The city is a grid of cells: grid = [width, depth] (3 to 256 each), cellSize metres a cell, centred
    on the builder's node and lying on its XZ plane. Roads first: avenues right across it, one every
    avenueEvery cells (0: none), avenueWidth cells wide; then streets, a cell wide, cut what is between
    the avenues until no block is longer than blockMax (none comes out shorter than blockMin). ringRoad
    (on by default) puts a road round the rim. Every road leads to another: there are no dead ends.
    Each block is then filled with the buildings that fit, each with its front (+Z of its prefab) turned
    to the nearest road. parkChance is the share of the blocks that are parks, emptyChance of the lots
    left empty.

    buildings (replaces the list): [{prefab, width, depth, weight, centerMin, centerMax, park,
    heightMin, heightMax}]. width and depth are the footprint in cells as the prefab stands; its origin
    must be in the middle of that footprint, on the ground. weight is how often it is picked. centerMin
    and centerMax (0 the middle of the city, 1 its rim) say where it may stand: towers with 0 to 0.3 and
    houses with 0.4 to 1 give a downtown and its outskirts. park: it fills park blocks and nothing else.
    heightMin and heightMax: each copy is scaled in Y by a number drawn between the two. district: the
    name of one of `districts`; the building then stands only in that district's blocks (left out: any).

    districts (replaces the list; none by default): [{name, x, z, radius}]. x and z are a spot in metres
    from the builder's node (the middle of the city), radius how far the district reaches (0: as far as
    the city goes). Each block goes to the nearest district that reaches its middle; a block none
    reaches takes only the buildings with no district. generate fails when a building names a district
    that is not listed.

    followTerrain (off by default): each building and road piece is set down at the height of the
    scene's terrain under its origin, upright; where there is no terrain it stays on the builder's plane.

    Roads are optional: with no road prefab they are the gaps between the buildings. road is used for
    any piece without its own; the pieces, each a cell: roadStraight (along Z), roadCorner (joins +Z
    and +X), roadTee (open to all but -Z), roadCross, roadEnd (open to +Z).

    generate plans and builds; what it builds is ordinary nodes ("Building n", "Park n", "Road n"),
    saved with the scene. stamp (on by default) is where they go: under a node beside the builder,
    "<builder's node> Map", after removing only what stood inside the builder's rectangle. So moving the
    builder and generating again adds to the map, generating again in place redoes just that part, and
    nodes changed by hand outside the rectangle are never touched. With stamp off they go under a child
    of the builder called "Generated", replaced whole each time. clear removes what generate would
    replace. generateOnStart: the game builds it when the scene starts.

    The reply has the settings, `map` (the node the city is under), `plan` {seed, blocks, parks, lots,
    roads}, `placed` and `removed` (nodes set down and nodes taken away by the last generate), and with
    generate `generated` and, when it failed, `error` (no buildings listed, a prefab not found).
    Errors: node_not_found, no_city_builder_on_node, bad_<param>.
    """
    params: dict[str, Any] = {"name": name}
    for key, val in (
        ("buildings", buildings),
        ("seed", seed),
        ("randomSeed", randomSeed),
        ("cellSize", cellSize),
        ("grid", grid),
        ("avenueEvery", avenueEvery),
        ("avenueWidth", avenueWidth),
        ("blockMin", blockMin),
        ("blockMax", blockMax),
        ("ringRoad", ringRoad),
        ("parkChance", parkChance),
        ("emptyChance", emptyChance),
        ("road", road),
        ("roadStraight", roadStraight),
        ("roadCorner", roadCorner),
        ("roadTee", roadTee),
        ("roadCross", roadCross),
        ("roadEnd", roadEnd),
        ("stamp", stamp),
        ("districts", districts),
        ("followTerrain", followTerrain),
        ("generateOnStart", generateOnStart),
    ):
        if val is not None:
            params[key] = val
    if generate:
        params["generate"] = True
    if clear:
        params["clear"] = True
    return _call("set_city_builder", params)


@mcp.tool()
def set_mesh_instances(
    name: str,
    mesh: str | None = None,
    materials: list[str] | None = None,
    like: str = "",
    castShadows: bool | None = None,
    instances: list[dict[str, Any]] | None = None,
    add: list[dict[str, Any]] | None = None,
) -> str:
    """Mesh instances on a node (create one with create_node kind=meshInstances): one library mesh drawn
    many times, the whole list in one call to the renderer. For props repeated tens to thousands of
    times (rocks, crates, fence posts, trees) that need nothing of their own: the copies are not nodes,
    so no collider, no behaviour, no selection, no outline or dissolve, and all of them are drawn while
    the node is active. For a few props, or props the player touches, use mesh nodes.

    mesh is a library mesh id and materials one library material id for each part of the mesh (a part
    with none takes the first; none at all draws untextured; opaque materials only). like = the name of
    a mesh node takes its mesh and materials instead, so a prop set out once is copied.
    instances replaces the list and add appends to it. A copy is {"position": [x, y, z], "rotation":
    [x, y, z] in degrees, "scale": [x, y, z] or one number}, every key optional, in the space of the
    node: moving the node moves them all. instances=[] removes them. A behaviour changes the list at
    run time (MeshInstances.h).
    Returns mesh, materials, parts (how many materials the mesh takes), castShadows and count.
    Errors: no_mesh_instances_on_node, like_not_found, like_has_no_mesh, bad_mesh, bad_materials,
    bad_castShadows, bad_instances, bad_add, mesh_not_found, material_not_found; nothing changes on an
    error.
    """
    params: dict[str, Any] = {"name": name}
    for key, val in (
        ("mesh", mesh),
        ("materials", materials),
        ("castShadows", castShadows),
        ("instances", instances),
        ("add", add),
    ):
        if val is not None:
            params[key] = val
    if like:
        params["like"] = like
    return _call("set_mesh_instances", params)


@mcp.tool()
def set_destructible(
    name: str,
    source: str | None = None,
    mesh: str | None = None,
    materials: list[str] | None = None,
    like: str = "",
    cell: list[float] | None = None,
    blockHealth: float | None = None,
    density: float | None = None,
    maxSpan: int | None = None,
    anchorHeight: float | None = None,
    floorHeight: float | None = None,
    destroyedShare: float | None = None,
    layer: str | None = None,
    fragments: int | None = None,
    insideMaterial: str | None = None,
    insideUvScale: float | None = None,
    rubble: bool | None = None,
    rubbleSpeed: float | None = None,
    shatterSpeed: float | None = None,
    chunkDamage: bool | None = None,
    breakEffect: str | None = None,
    collapseEffect: str | None = None,
    impactEffect: str | None = None,
    effectSeconds: float | None = None,
    warning: float | None = None,
    chunkSize: float | None = None,
    chunkLayer: str | None = None,
    smallChunkMass: float | None = None,
    smallChunkLayer: str | None = None,
) -> str:
    """Destructible on a node (put one there with create_node kind=destructible parent=<the node>):
    something that breaks. It is made of blocks that hold each other up; damage from game code breaks
    blocks, and what loses its supports is warned of and falls as chunks. The blocks are made when the
    game runs: the editor shows the meshes as they are and nothing breaks there. guide(topic="destruction")
    has the whole subject.

    source="pieces" (the default): every mesh on an active node under this one is a block, so a building
    put together from the pieces of a kit is used as it is. The pieces have to touch to hold each other.
    source="cut": one library mesh (mesh, with one library material for each of its parts in materials;
    or like = the name of a mesh node, whose mesh and materials are taken) is cut along a grid of cells
    of size cell [x, y, z], each cell's share a block. The destructible draws that mesh itself.
    blockHealth is the damage a block takes (1 or more), density the kilograms a cubic metre of a
    block's box, maxSpan the most steps sideways from what holds it that a block stands at (0: any
    number), anchorHeight how far over the lowest underside a block still stands on the ground,
    floorHeight how tall a storey is and destroyedShare (0 to 1) the share of its weight under which
    it counts as destroyed. fragments (0 to 64, default 8) is how many pieces a block breaks into;
    insideMaterial is the library material of the inside, shown on the faces of the cuts of a mesh cut
    into blocks and inside those pieces ("" for the first of the block's own), and insideUvScale how
    many times a unit of length its texture repeats. rubble (true by default): a block that goes leaves
    its pieces as rubble, moved and drawn by the GPU, for the eye only; rubbleSpeed is about how fast,
    in metres a second, they are thrown from where the damage was. shatterSpeed is how fast a falling
    chunk has to hit something to break up into rubble (0, the default: it stays whole). chunkDamage
    (false by default): damage also breaks the blocks of what has come off, falling or lying, so a slab
    in the way can be shot to rubble. breakEffect,
    collapseEffect and impactEffect are prefab ids ("" for none): a prefab with dust or a sound, put where a
    block breaks, where a group comes off and where a falling chunk hits something, taken from the scene's
    pool of that prefab and given back effectSeconds later (3 by default). warning is the seconds what has lost its supports still stands (0: none)
    and chunkSize how large a part falls as one body. layer, chunkLayer and smallChunkLayer are
    collision layers by name; a chunk lighter than smallChunkMass kilograms falls on smallChunkLayer
    and is no body once it lies (0: no chunk is light).
    Returns every setting, pieces (the meshes under the node that will be blocks) and cells (the cells
    of the grid over the mesh's box, the most blocks a cut can make).
    Errors: no_destructible_on_node, bad_source, like_not_found, like_has_no_mesh, bad_mesh,
    bad_materials, bad_cell, bad_<a number's name>, bad_maxSpan, bad_fragments, bad_insideMaterial, bad_rubble, bad_chunkDamage, bad_breakEffect, bad_collapseEffect, bad_impactEffect,
    bad_layer, bad_chunkLayer, bad_smallChunkLayer, mesh_not_found, material_not_found; nothing
    changes on an error.
    """
    params: dict[str, Any] = {"name": name}
    for key, val in (
        ("source", source),
        ("mesh", mesh),
        ("materials", materials),
        ("cell", cell),
        ("blockHealth", blockHealth),
        ("density", density),
        ("maxSpan", maxSpan),
        ("anchorHeight", anchorHeight),
        ("floorHeight", floorHeight),
        ("destroyedShare", destroyedShare),
        ("layer", layer),
        ("fragments", fragments),
        ("insideMaterial", insideMaterial),
        ("insideUvScale", insideUvScale),
        ("rubble", rubble),
        ("rubbleSpeed", rubbleSpeed),
        ("shatterSpeed", shatterSpeed),
        ("chunkDamage", chunkDamage),
        ("breakEffect", breakEffect),
        ("collapseEffect", collapseEffect),
        ("impactEffect", impactEffect),
        ("effectSeconds", effectSeconds),
        ("warning", warning),
        ("chunkSize", chunkSize),
        ("chunkLayer", chunkLayer),
        ("smallChunkMass", smallChunkMass),
        ("smallChunkLayer", smallChunkLayer),
    ):
        if val is not None:
            params[key] = val
    if like:
        params["like"] = like
    return _call("set_destructible", params)


@mcp.tool()
def set_virtual_geometry(
    name: str,
    mesh: str | None = None,
    materials: list[str] | None = None,
    like: str = "",
    pixelError: float | None = None,
    castShadows: bool | None = None,
    dissolve: float | None = None,
    dissolveStyle: str | None = None,
    dissolveEdgeColor: list[float] | None = None,
    highlight: float | None = None,
    highlightColor: list[float] | None = None,
    outline: bool | None = None,
    outlineColor: list[float] | None = None,
) -> str:
    """Virtual geometry on a node (create one with create_node kind=virtualGeometry): a dense mesh,
    hundreds of thousands of triangles and up, drawn by clusters at the detail each part of it needs
    from where it is seen. For static scenery and rigid props that move as a whole; the node places
    it, and several nodes may draw the same mesh. It takes no pose (a mesh with a skin is refused), and
    its materials are not transparent (a cutout material cuts as usual, a double-sided one shows its
    two sides, and the mesh's vertex colours tint it).

    The mesh must have its virtualized form cooked: set_mesh_virtual(id, True), or
    import_asset(virtual=True). The reply's virtual says whether it has; with false the mesh is drawn
    whole, as a mesh node draws it, until it is cooked.

    mesh is a library mesh id and materials one library material id for each part of the mesh (a part
    with none takes the first; none at all draws untextured). like = the name of a mesh node takes its
    mesh and materials instead, so a model set out as a mesh node is drawn this way: delete or
    deactivate that node after.
    pixelError (0.25 to 64, default 1) is how large an error is let go, in pixels on the screen: a
    larger one draws fewer triangles. castShadows (default true): the coarse form of the mesh casts
    its shadow.
    dissolve (0 none to 1 all of it), dissolveStyle ("points", "edge", "chunks", "sweep", "noise") and
    dissolveEdgeColor ([r, g, b], the fringe of edge, sweep and noise); highlight (0 to 1, a rim of
    light) and highlightColor; outline (bool, a border outside its silhouette) and outlineColor. A
    node with one of them on costs more: the rasterizer draws every cluster of it.
    A collider on the node can be made of the coarse form: set_collider(shape="mesh", meshCoarse=True).
    get_scene_state reports what the view's virtual geometry came to (virtualGeometry).
    Returns mesh, materials, parts (how many materials the mesh takes), virtual, pixelError,
    castShadows and the effects.
    Errors: no_virtual_geometry_on_node, like_not_found, like_has_no_mesh, bad_mesh, bad_materials,
    bad_pixelError, bad_castShadows, bad_dissolve, bad_dissolveStyle, bad_dissolveEdgeColor,
    bad_highlight, bad_highlightColor, bad_outline, bad_outlineColor, skinned_mesh, mesh_not_found,
    material_not_found; nothing changes on an error.
    """
    params: dict[str, Any] = {"name": name}
    for key, val in (
        ("mesh", mesh),
        ("materials", materials),
        ("pixelError", pixelError),
        ("castShadows", castShadows),
        ("dissolve", dissolve),
        ("dissolveStyle", dissolveStyle),
        ("dissolveEdgeColor", dissolveEdgeColor),
        ("highlight", highlight),
        ("highlightColor", highlightColor),
        ("outline", outline),
        ("outlineColor", outlineColor),
    ):
        if val is not None:
            params[key] = val
    if like:
        params["like"] = like
    return _call("set_virtual_geometry", params)


@mcp.tool()
def set_swarm_spawner(
    name: str,
    rate: float | None = None,
    halfSize: list[float] | None = None,
    limit: int | None = None,
    active: bool | None = None,
) -> str:
    """Swarm spawner on a node (create one with create_node kind=swarmSpawner, parent = the swarm's node or
    one under it): puts rate agents a second into the swarm, spread over the box of halfSize [x, y, z]
    around the node, until it has put in limit of them (0: without end) or the swarm is full. active
    false stops it. Returns the state.
    """
    params: dict[str, Any] = {"name": name}
    for key, val in (("rate", rate), ("halfSize", halfSize), ("limit", limit), ("active", active)):
        if val is not None:
            params[key] = val
    return _call("set_swarm_spawner", params)


@mcp.tool()
def set_cloth(
    name: str,
    shape: str | None = None,
    width: float | None = None,
    height: float | None = None,
    topRadius: float | None = None,
    bottomRadius: float | None = None,
    columns: int | None = None,
    rows: int | None = None,
    pin: str | None = None,
    stiffness: float | None = None,
    bendStiffness: float | None = None,
    damping: float | None = None,
    gravityScale: float | None = None,
    friction: float | None = None,
    thickness: float | None = None,
    iterations: int | None = None,
    layer: int | str | None = None,
    wind: list[float] | None = None,
    windDrag: float | None = None,
    gust: float | None = None,
    material: str | None = None,
) -> str:
    """Cloth on a node (create one with create_node kind=cloth): simulated fabric that hangs from its pinned
    points, moves with the wind and collides with the scene's colliders. It moves in Play; in the editor it
    shows its rest shape.

    shape: "sheet" hangs from the node (top edge centred on it along X, going down -Y, facing +Z; width and
    height in metres) or "tube" stands around the node (topRadius at the node, bottomRadius at the bottom,
    height): a skirt. columns/rows: cells across (around, for a tube) and down, up to 64; more folds finer
    and costs CPU. pin: "top" (curtain, cape, waist of a skirt), "corners" (banner between two posts),
    "left" (flag on a pole) or "none" (falls). The pinned points go with the node: for clothes on a
    character, put the cloth node under a bone and add kinematic capsule colliders on the bones it should
    not pass through. stiffness (0..1, 1 does not stretch), bendStiffness (0 silk .. 1 cardboard), damping,
    gravityScale, friction, thickness (metres it stays from colliders), iterations (solver passes, 1..32).
    layer: one collision layer, as a collider's. wind: the air's velocity [x, y, z] in m/s; windDrag: how
    hard it pushes (0 = no air); gust: 0 steady .. 1 very gusty. material: a library material id ("" for
    untextured); a double-sided one shows both faces. Changing the shape or a physical setting starts the
    simulation again from rest. Returns the current settings.
    """
    params: dict[str, Any] = {"name": name}
    for key, val in (
        ("shape", shape),
        ("width", width),
        ("height", height),
        ("topRadius", topRadius),
        ("bottomRadius", bottomRadius),
        ("columns", columns),
        ("rows", rows),
        ("pin", pin),
        ("stiffness", stiffness),
        ("bendStiffness", bendStiffness),
        ("damping", damping),
        ("gravityScale", gravityScale),
        ("friction", friction),
        ("thickness", thickness),
        ("iterations", iterations),
        ("layer", layer),
        ("wind", wind),
        ("windDrag", windDrag),
        ("gust", gust),
        ("material", material),
    ):
        if val is not None:
            params[key] = val
    return _call("set_cloth", params)


@mcp.tool()
def set_ragdoll(
    name: str,
    humanoid: bool | None = None,
    bones: list[Any] | None = None,
    mass: float | None = None,
    friction: float | None = None,
    selfCollide: bool | None = None,
    blendTime: float | None = None,
    active: bool | None = None,
    push: list[float] | None = None,
) -> str:
    """Ragdoll on a node (create one with create_node kind=ragdoll, parent = the character): lets the
    character fall limp. The listed bones become capsules tied by cone joints; while active (in Play)
    the physics moves them in place of the animation, the Animator's clip is held still and the
    character's node follows the body. Turning it off puts the animation back at once where the
    body lies. The character's own collider or character controller does not collide with the
    parts but still collides with the world: move or disable it from the game's script if needed.

    create_node already fills the bones from the character's bone names when it is a humanoid named
    the usual way (Hips, Spine, Spine2 or Chest, Head, LeftArm, LeftForeArm, LeftUpLeg, LeftLeg and
    the right side, with any prefix); humanoid=true does that again and returns humanoidFound (0 when
    there is no bone ending in Hips or Pelvis: then list them). bones: a list of bone names, or of
    {"bone", "radius" (metres, half the capsule's thickness), "swing", "twist" (degrees the joint
    to the listed bone above it gives each way)}. A part runs from its bone to the next listed bone
    below it, or to the bone's first child; a bone with several listed bones below it is a ball.
    A bone with "hinge": true is an elbow or a knee: it turns only around "axis" ([x, y, z] in the
    bone's own space) from "min" to "max" degrees (0 is the pose it has when the character goes
    limp); humanoid=true sets these for forearms and lower legs so they fold the right way. With no
    bones listed, a humanoid's are found when it first goes limp. blendTime: seconds it takes to get
    up when active goes false (the bones go back to the animation and the node to the ground under
    the body); play a get-up clip first if there is one. Each part starts with the speed its bone
    had in the animation.
    mass: the whole body in kg (default 70). friction. selfCollide: parts collide with each other
    (default false). active: limp or animated, saved with the scene. push: [x, y, z] metres per second
    given to every part (the blow that knocks it down). Returns the settings, simulating and parts.
    In a behaviour: mh::Ragdoll (Ragdoll.h), setActive(true) and push(velocity).
    """
    params: dict[str, Any] = {"name": name}
    for key, val in (
        ("humanoid", humanoid),
        ("bones", bones),
        ("mass", mass),
        ("friction", friction),
        ("selfCollide", selfCollide),
        ("blendTime", blendTime),
        ("active", active),
        ("push", push),
    ):
        if val is not None:
            params[key] = val
    return _call("set_ragdoll", params)


@mcp.tool()
def set_joint(
    name: str,
    index: int | None = None,
    remove: bool | None = None,
    kind: str | None = None,
    other: str | None = None,
    anchor: list[float] | None = None,
    otherAnchor: list[float] | None = None,
    axis: list[float] | None = None,
    limits: bool | None = None,
    limitMin: float | None = None,
    limitMax: float | None = None,
    swing: float | None = None,
    springFrequency: float | None = None,
    springDamping: float | None = None,
    friction: float | None = None,
    motor: str | None = None,
    motorTarget: float | None = None,
    motorForce: float | None = None,
    collide: bool | None = None,
    breakForce: float | None = None,
) -> str:
    """Joint on a node: ties the node's Collider to another node's Collider, or to the world. The node
    must have a collider (set_collider) and one of the two bodies must be dynamic. A node may carry
    several joints: index picks one (default 0) and the index one past the last adds a joint, so the
    first call on a node adds it. remove=true takes that joint off. Joints exist only in Play; the pose
    the two bodies have when play starts is the joint at rest (angle 0, travel 0).

    kind: "fixed" (welded), "hinge" (turns around axis through anchor: door, wheel), "ball" (turns
    freely around anchor: chain link), "cone" (a ball that swings up to `swing` degrees from axis and
    twists within the limits: shoulder, hip), "slider" (moves along axis without turning: piston,
    drawer), "distance" (keeps anchor and otherAnchor within a distance: a rope that holds, a spring).
    other: the other node, by name or by a path from the scene root such as "Car/Body"; "" ties to
    the world. anchor and axis are [x, y, z] in this node's space. otherAnchor (distance only) is in
    the other node's space, or in the world with no other node.
    limits with limitMin/limitMax: degrees for hinge and cone twist, metres for slider (min <= 0 <=
    max, measured from the rest pose); for distance the shortest and longest length, and with limits
    off it keeps the length it starts with. springFrequency (Hz, 0 rigid) and springDamping (0 rings,
    1 settles) soften the limits of a hinge or slider, or turn a distance joint into a spring.
    friction resists movement (N m on hinge and cone, N on slider).
    motor: "off", "velocity" (motorTarget in deg/s or m/s) or "position" (motorTarget in deg or m,
    held); hinge and slider only. A positive target turns this node counter-clockwise seen from the
    tip of the axis, or moves it along the axis. motorForce caps it (N m or N; 0 = as much as it takes).
    collide: whether the two bodies still collide with each other (default false).
    breakForce: newtons the joint holds before it breaks (0 never; a 10 kg body hanging still pulls
    about 98); a broken joint is gone until play restarts and its node gets the "jointBroken" event.
    Returns the settings, the number of joints on the node, built and value (angle or travel, in Play)
    and problem: "" or why the joint would not be made (node_has_no_collider, other_not_found,
    other_has_no_collider, other_is_this_node).
    """
    params: dict[str, Any] = {"name": name}
    for key, val in (
        ("index", index),
        ("remove", remove),
        ("kind", kind),
        ("other", other),
        ("anchor", anchor),
        ("otherAnchor", otherAnchor),
        ("axis", axis),
        ("limits", limits),
        ("limitMin", limitMin),
        ("limitMax", limitMax),
        ("swing", swing),
        ("springFrequency", springFrequency),
        ("springDamping", springDamping),
        ("friction", friction),
        ("motor", motor),
        ("motorTarget", motorTarget),
        ("motorForce", motorForce),
        ("collide", collide),
        ("breakForce", breakForce),
    ):
        if val is not None:
            params[key] = val
    return _call("set_joint", params)


@mcp.tool()
def set_vehicle(
    name: str,
    remove: bool | None = None,
    fillCar: bool | None = None,
    wheels: list[dict[str, Any]] | None = None,
    positionsFromNodes: bool | None = None,
    maxTorque: float | None = None,
    minRpm: float | None = None,
    maxRpm: float | None = None,
    automatic: bool | None = None,
    gearRatios: list[float] | None = None,
    reverseRatio: float | None = None,
    shiftUpRpm: float | None = None,
    shiftDownRpm: float | None = None,
    differentialRatio: float | None = None,
    limitedSlip: float | None = None,
    antiRoll: float | None = None,
    maxTilt: float | None = None,
    centerOfMass: list[float] | None = None,
    keepInertia: bool | None = None,
    wheelCast: str | None = None,
) -> str:
    """Vehicle on a node: a car, a truck, a three-wheeler. The node's dynamic Collider (set_collider,
    motion "dynamic", with a mass) is the chassis; the wheels are not bodies, each is a cast from the
    chassis to the ground with a suspension spring. Forward is the node's -Z and up is +Y. The first
    call on a node adds the vehicle with four wheels at the corners of its box collider (front pair
    steers, rear pair driven with the hand brake); remove=true takes it off. Vehicles exist only in
    Play, and a game drives one from a behaviour with Vehicle::setInput(throttle, steer, brake,
    handBrake).

    fillCar: true replaces the wheels with those four again (after resizing the collider).
    wheels: the whole list, at most 16. Each is an object; a key left out keeps what the wheel of that
    index had, or the default for a new one. Keys: node (the node that shows the wheel, by name or by
    a path from the scene root; a name is looked for under the vehicle first; the vehicle moves and
    turns it in Play), position ([x, y, z], the centre of the wheel as modelled, in the vehicle node's
    space), radius and width (m), suspensionUp and suspensionDown (m the wheel travels from position;
    defaults 0.1 and 0.2), springFrequency (Hz; 1 to 2 a road car, default 1.5) and springDamping (0
    bounces, 1 settles; default 0.5), steer (the most it steers, degrees; 0 does not steer), driven
    (the engine turns it), brakeTorque and handBrakeTorque (N m), grip (multiplies the tyre friction;
    1 a road tyre, below 1 slides).
    positionsFromNodes: true puts every wheel that names a node where that node is now.
    A wheel left of the middle (x < 0) and one right of it at the same z are an axle: they share a
    differential when driven, and an anti-roll bar.
    maxTorque (N m, default 500), minRpm and maxRpm (idle and top, defaults 1000 and 6000).
    automatic (default true): changes gear by itself and reverses on a negative throttle; false leaves
    the gear to Vehicle::setGear. gearRatios (first gear first, at most 12), reverseRatio,
    shiftUpRpm, shiftDownRpm, differentialRatio (higher pulls harder and tops out sooner), limitedSlip
    (1 locks the two wheels of an axle together, a large number lets one spin).
    antiRoll (N/m, 0 none), maxTilt (degrees it may lean from upright; 180 lets it roll over),
    centerOfMass ([x, y, z] metres from the middle of the collider along the node's axes; a car that
    rolls over in corners wants [0, -0.3, 0]), keepInertia (off by default: with the centre of mass
    moved the body is harder to turn and rests a few centimetres higher; true keeps the collider's
    own inertia, so it rests as with the centre in the middle, which is what two vehicles tied by a
    joint with different centres want), wheelCast ("cylinder" climbs kerbs, "ray" is cheaper).
    Returns the settings, the wheels (nodeFound says whether each wheel's node exists) and problem: ""
    or why the vehicle would not be made or would not move (node_has_no_collider,
    collider_not_dynamic, no_wheels, wheel_node_not_found, no_driven_wheel).
    """
    params: dict[str, Any] = {"name": name}
    for key, val in (
        ("remove", remove),
        ("fillCar", fillCar),
        ("wheels", wheels),
        ("positionsFromNodes", positionsFromNodes),
        ("maxTorque", maxTorque),
        ("minRpm", minRpm),
        ("maxRpm", maxRpm),
        ("automatic", automatic),
        ("gearRatios", gearRatios),
        ("reverseRatio", reverseRatio),
        ("shiftUpRpm", shiftUpRpm),
        ("shiftDownRpm", shiftDownRpm),
        ("differentialRatio", differentialRatio),
        ("limitedSlip", limitedSlip),
        ("antiRoll", antiRoll),
        ("maxTilt", maxTilt),
        ("centerOfMass", centerOfMass),
        ("keepInertia", keepInertia),
        ("wheelCast", wheelCast),
    ):
        if val is not None:
            params[key] = val
    return _call("set_vehicle", params)


@mcp.tool()
def set_soft_body(
    name: str,
    remove: bool | None = None,
    mass: float | None = None,
    stiffness: float | None = None,
    volumeStiffness: float | None = None,
    damping: float | None = None,
    friction: float | None = None,
    bounce: float | None = None,
    gravityScale: float | None = None,
    resolution: int | None = None,
    iterations: int | None = None,
    layer: str | int | None = None,
) -> str:
    """Soft body on a node: the mesh the node draws falls, squashes, wobbles and comes back to its
    shape (jelly, a rubber ball, a cushion, a sack). The node needs a mesh without a skin and no
    Collider. The first call on a node adds it; remove=true takes it off. It moves only in Play: the
    node follows the body (its children go with it) and the mesh is drawn deformed. It collides with
    the scene's colliders, holds up and pushes dynamic ones with its mass; two soft bodies go through
    each other. A game pushes one from a behaviour with SoftBody::addImpulse.

    mass: kilograms (default 10).
    stiffness: 0 to 1, how hard it keeps its shape (default 0.5, firm rubber that holds up a rigid
    body as heavy as itself; 0.4 jelly; 0.3 a cushion that sags; 0.2 a sack that slumps; from 0.65
    up nearly rigid).
    volumeStiffness: 0 to 1, how hard it keeps its volume (default 0.9). High bulges where it is
    squashed; low flattens like a sponge.
    damping: how fast it stops wobbling (default 0.3). friction (default 0.5). bounce: 0 to 1
    (default 0). gravityScale (default 1).
    resolution: cells along the longest side of the mesh, 1 to 12 (default 4). More follow the shape
    closer and cost more: the points grow with its cube.
    iterations: solver passes a step, 1 to 32 (default 8).
    layer: one collision layer, by name or index, as a collider's.
    Returns the settings, points and cells (the grid made for the mesh), cellSize in metres, and
    problem: "" or why nothing would be simulated (no_mesh, skinned_mesh, mesh_has_no_size).
    """
    params: dict[str, Any] = {"name": name}
    for key, val in (
        ("remove", remove),
        ("mass", mass),
        ("stiffness", stiffness),
        ("volumeStiffness", volumeStiffness),
        ("damping", damping),
        ("friction", friction),
        ("bounce", bounce),
        ("gravityScale", gravityScale),
        ("resolution", resolution),
        ("iterations", iterations),
        ("layer", layer),
    ):
        if val is not None:
            params[key] = val
    return _call("set_soft_body", params)


@mcp.tool()
def set_rope(
    name: str,
    length: float | None = None,
    segments: int | None = None,
    radius: float | None = None,
    sides: int | None = None,
    end: str | None = None,
    endPoint: list[float] | None = None,
    endNode: str | None = None,
    stiffness: float | None = None,
    damping: float | None = None,
    gravityScale: float | None = None,
    friction: float | None = None,
    iterations: int | None = None,
    layer: int | str | None = None,
    wind: list[float] | None = None,
    windDrag: float | None = None,
    gust: float | None = None,
    material: str | None = None,
) -> str:
    """Rope on a node (create one with create_node kind=rope): a rope, cable, vine or chain that starts at
    the node, hangs, swings and collides with the scene's colliders. It holds nothing up and pulls nothing:
    rigid bodies do not feel it. It moves in Play; in the editor it shows a straight line.

    length in metres; segments (2..128, more bends rounder); radius (half its thickness: drawn and
    collided); sides (3..16 faces around the drawn tube). end: "free", "point" (pinned at endPoint, [x, y,
    z] in the rope node's space) or "node" (pinned to the node at endNode, a path from the scene root such
    as "Posts/PostB", which may move). A rope longer than the distance between its ends sags. Under a bone
    of a character it is a tail or a strand of hair. stiffness: 0 thread .. 1 stiff cable. damping,
    gravityScale, friction, iterations, layer, wind, windDrag, gust, material: as set_cloth. Returns the
    current settings, with endPinned false when end is "node" and the scene has no node at that path.
    """
    params: dict[str, Any] = {"name": name}
    for key, val in (
        ("length", length),
        ("segments", segments),
        ("radius", radius),
        ("sides", sides),
        ("end", end),
        ("endPoint", endPoint),
        ("endNode", endNode),
        ("stiffness", stiffness),
        ("damping", damping),
        ("gravityScale", gravityScale),
        ("friction", friction),
        ("iterations", iterations),
        ("layer", layer),
        ("wind", wind),
        ("windDrag", windDrag),
        ("gust", gust),
        ("material", material),
    ):
        if val is not None:
            params[key] = val
    return _call("set_rope", params)


@mcp.tool()
def set_reactive_fog(
    name: str,
    size: list[float] | None = None,
    fogHeight: float | None = None,
    resolution: int | None = None,
    layerCount: int | None = None,
    color: list[float] | None = None,
    density: float | None = None,
    refillRate: float | None = None,
    pushStrength: float | None = None,
    swirl: float | None = None,
    damping: float | None = None,
    noiseScale: float | None = None,
    noiseSpeed: float | None = None,
    edgeFade: float | None = None,
    autoPushers: bool | None = None,
    findGround: bool = False,
    refill: bool = False,
) -> str:
    """Reactive fog box on a node (create one with create_node kind=reactiveFog). Low ground fog that parts
    around characters and dynamic bodies and slowly closes back in.

    size: full box size [x, y, z] centred on the node; the ground is searched inside it, so the box must
    enclose the floor. fogHeight: fog thickness above the ground. resolution: simulation cells along the
    longer side (16..256). layerCount: stacked slices used to draw it (4..64; more is smoother, costs GPU).
    color: RGB 0..1. density: opacity 0..4. refillRate: how fast cleared fog fills back in per second
    (low keeps trails longer). pushStrength, swirl, damping: how movers stir it and how long the motion
    lasts. noiseScale/noiseSpeed: drifting detail. edgeFade: fade distance at the box sides.
    autoPushers: characters and dynamic bodies push it. findGround: search the ground again after moving
    props. refill: fill the box with fog again. Returns the current settings.
    """
    params: dict[str, Any] = {"name": name}
    for key, val in (
        ("size", size),
        ("fogHeight", fogHeight),
        ("resolution", resolution),
        ("layerCount", layerCount),
        ("color", color),
        ("density", density),
        ("refillRate", refillRate),
        ("pushStrength", pushStrength),
        ("swirl", swirl),
        ("damping", damping),
        ("noiseScale", noiseScale),
        ("noiseSpeed", noiseSpeed),
        ("edgeFade", edgeFade),
        ("autoPushers", autoPushers),
    ):
        if val is not None:
            params[key] = val
    if findGround:
        params["findGround"] = True
    if refill:
        params["refill"] = True
    return _call("set_reactive_fog", params)


@mcp.tool()
def set_sound(
    name: str,
    clip: str | None = None,
    volume: float | None = None,
    loop: bool | None = None,
    spatial: bool | None = None,
    playing: bool | None = None,
    playOnLoad: bool | None = None,
    mute: bool | None = None,
    pitch: float | None = None,
    bus: str = "",
    refDistance: float | None = None,
    maxDistance: float | None = None,
) -> str:
    """Set Sound Inspector fields. clip is Content-relative (e.g. audio/beep.wav). bus: sfx|music|master."""
    params: dict[str, Any] = {"name": name}
    if clip is not None:
        params["clip"] = clip
    if volume is not None:
        params["volume"] = volume
    if loop is not None:
        params["loop"] = loop
    if spatial is not None:
        params["spatial"] = spatial
    if playing is not None:
        params["playing"] = playing
    if playOnLoad is not None:
        params["playOnLoad"] = playOnLoad
    if mute is not None:
        params["mute"] = mute
    if pitch is not None:
        params["pitch"] = pitch
    if bus:
        params["bus"] = bus
    if refDistance is not None:
        params["refDistance"] = refDistance
    if maxDistance is not None:
        params["maxDistance"] = maxDistance
    return _call("set_sound", params)


@mcp.tool()
def set_video_player(
    name: str,
    clip: str | None = None,
    loop: bool | None = None,
    playOnLoad: bool | None = None,
    volume: float | None = None,
    muted: bool | None = None,
    bus: str = "",
    materialSlot: int | None = None,
) -> str:
    """Set the Video player on a node (create_node kind=videoPlayer puts one there).

    clip is a .mpg (MPEG-1 video, MP2 sound) relative to the project folder, e.g.
    videos/intro.mpg; import_video brings other videos in. The picture goes in the albedo of
    the materials of the mesh on the same node: every one (materialSlot -1, the default) or
    the one at materialSlot. A material shared with other meshes shows it there too, so give
    the screen a material of its own (create_material, assign_mesh_material). It plays once
    the game runs (playOnLoad, default on), loops by default, holds while the game is paused;
    its sound is 2D on bus sfx (default) or music, volume 0..1.
    The reply says whether the clip can be read (readable) and, when it can, its width,
    height, frameRate, duration and hasAudio. Errors: no_video_player_on_node, bad_clip,
    bad_loop, bad_playOnLoad, bad_muted, bad_volume, bad_bus, bad_material_slot; nothing
    changes on an error.
    """
    params: dict[str, Any] = {"name": name}
    for key, val in (
        ("clip", clip),
        ("loop", loop),
        ("playOnLoad", playOnLoad),
        ("volume", volume),
        ("muted", muted),
        ("materialSlot", materialSlot),
    ):
        if val is not None:
            params[key] = val
    if bus:
        params["bus"] = bus
    return _call("set_video_player", params)


@mcp.tool()
def set_camera_screen(
    name: str,
    camera: str | None = None,
    width: int | None = None,
    height: int | None = None,
    every: int | None = None,
    whenVisible: bool | None = None,
    materialSlot: int | None = None,
) -> str:
    """Set the Camera screen on a node (create_node kind=cameraScreen puts one there): the mesh of the node
    shows what another camera of the scene sees. A monitor, a mirror, the sight of a scope, a map from above.

    camera is the name of the node that carries the camera (create_node kind=camera). It need not be the
    camera the game is seen through: set_camera enabled=false, or a priority after the main camera's, keeps
    it from ever being, and it still draws for the screen. width and height are the picture's size in pixels,
    16..4096 (512 x 288 by default); the camera takes that shape while it draws for the screen. The picture
    goes in the albedo of the materials of the mesh on the same node: every one (materialSlot -1, the
    default) or the one at materialSlot. A material shared with other meshes shows it there too, so give the
    screen a material of its own (create_material, assign_mesh_material).
    Each picture is a whole frame of the scene drawn once more, so: every (1..600, default 1) draws a new one
    only every that many frames, and whenVisible (default true) draws none while the mesh is out of the
    game's view. It draws in the game (play_game); in the editor the mesh shows its own material.
    The reply gives every setting, materials (how many the mesh has), hasMesh and cameraFound (an active node
    of that name with a camera is in the scene). Errors: no_camera_screen_on_node, bad_camera, bad_width,
    bad_height, bad_every, bad_whenVisible, bad_material_slot; nothing changes on an error.
    """
    params: dict[str, Any] = {"name": name}
    for key, val in (
        ("camera", camera),
        ("width", width),
        ("height", height),
        ("every", every),
        ("whenVisible", whenVisible),
        ("materialSlot", materialSlot),
    ):
        if val is not None:
            params[key] = val
    return _call("set_camera_screen", params)


@mcp.tool()
def import_effekseer(path: str, scale: float | None = None) -> str:
    """Bring an effect made with Effekseer (.efkefc or .efkproj) into the scene, same as Assets > Import Effekseer Effect.

    path is absolute, or relative to the project folder. The effect is rebuilt out of the engine's own emitters, not played
    by Effekseer's runtime: an empty node named after the file with a particle node for each node of the effect, in the same
    tree; a node under another is fed by the particles of the one above (set_particle parentParticles). The node is left in
    the scene, selected, and saved as a prefab. The effect's textures are imported as import_texture does, from where the
    effect names them (beside the effect file). scale is what one unit of the effect is in metres (default 1).
    Time in Effekseer is frames of 1/60 s; the emitters get seconds.
    The reply has name, prefabId, emitters, toolVersion and notes: one line for each thing an emitter does not have and was
    left out or approximated ("<node>: <what>"). Read them: models, sounds, materials from the material editor, curves of
    position, rotation in three axes, most force fields, triggers and dynamic parameters are not carried.
    Errors: file_not_found, not_an_effect, damaged_file, no_nodes, no_scene_path, scale_invalid.
    """
    params: dict[str, Any] = {"path": path}
    if scale is not None:
        params["scale"] = scale
    return _call("import_effekseer", params, timeout=120.0)


@mcp.tool()
def import_video(
    path: str,
    frameRate: int | None = None,
    maxWidth: int | None = None,
    quality: int | None = None,
) -> str:
    """Bring a video into the project's videos/ folder, same as File > Import Video. No file dialog.

    path is absolute, or relative to the project folder. A .mpg (MPEG-1) is copied as it is.
    .mp4, .mov, .webm, .avi, .mkv, .m4v, .wmv are converted to .mpg with ffmpeg, which has to
    be installed (on the PATH, or named by the MH_FFMPEG environment variable); the original
    is kept in Source/videos. Conversion options: frameRate 24, 25, 30 (default), 50 or 60;
    maxWidth (default 1280) scales wider videos down, keeping their shape; quality is
    ffmpeg's -q:v, 2 (best, biggest) to 31 (smallest), default 4. It waits for ffmpeg.
    The reply has id, file (videos/<name>.mpg, for set_video_player or a UI video widget),
    width, height, frameRate, duration, hasAudio and converted. Errors: file_not_found,
    not_video, ffmpeg_not_found, not_mpeg1 (a .mpg that is not MPEG-1), "ffmpeg failed: ...",
    bad_quality, bad_maxWidth.
    """
    params: dict[str, Any] = {"path": path}
    if frameRate is not None:
        params["frameRate"] = frameRate
    if maxWidth is not None:
        params["maxWidth"] = maxWidth
    if quality is not None:
        params["quality"] = quality
    return _call("import_video", params)


@mcp.tool()
def set_collider(
    name: str,
    shape: str = "",
    halfExtents: list[float] | None = None,
    radius: float | None = None,
    height: float | None = None,
    trigger: bool | None = None,
    motionType: str = "",
    friction: float | None = None,
    restitution: float | None = None,
    planar: bool | None = None,
    oneWay: bool | None = None,
    layer: str | int | None = None,
    mass: float | None = None,
    center: list[float] | None = None,
    ccd: bool | None = None,
    contactReports: bool | None = None,
    mesh: str | None = None,
    meshCoarse: bool | None = None,
) -> str:
    """Set Collider shape/size/trigger. shape: box|sphere|capsule|mesh. halfExtents=[x,y,z]. HeightField (terrain) refused.

    shape="mesh" is a static collider made of the triangles of a library mesh: mesh is its id
    (unknown_mesh), "" for none. Up to 100000 triangles. meshCoarse true makes it of the coarse form
    of the mesh's virtualized file (set_mesh_virtual), a few thousand triangles, in place of the
    authored mesh: for a dense mesh drawn as Virtual geometry. A mesh with no such file keeps the
    authored one. Not a bool is bad_mesh_coarse.

    motionType: static|kinematic|dynamic.
    mass: kilograms of a dynamic body, in place of the mass its size gives it (a box weighs 1000 kg per
    cubic metre); 0 goes back to the mass of its size. center: [x, y, z], where the shape is in the
    node's space. ccd: a fast dynamic body does not pass through thin walls. contactReports: the game is
    told what this body meets, where and how hard (PhysicsWorld::contacts); a trigger tells none.

    planar: a dynamic body stays on the XY plane (moves in X and Y, spins around Z).
    oneWay: solid from above. A body or character coming from below passes through. Triggers ignore it.
    layer is a live project layer name, or the index of a live layer. Names come from Project Settings → Physics. An unknown name is bad_layer.
    """
    params: dict[str, Any] = {"name": name}
    if shape:
        params["shape"] = shape
    if halfExtents is not None:
        params["halfExtents"] = halfExtents
    if radius is not None:
        params["radius"] = radius
    if height is not None:
        params["height"] = height
    if trigger is not None:
        params["trigger"] = trigger
    if motionType:
        params["motionType"] = motionType
    if friction is not None:
        params["friction"] = friction
    if restitution is not None:
        params["restitution"] = restitution
    if planar is not None:
        params["planar"] = planar
    if oneWay is not None:
        params["oneWay"] = oneWay
    if layer is not None:
        params["layer"] = layer
    if mass is not None:
        params["mass"] = mass
    if center is not None:
        params["center"] = center
    if ccd is not None:
        params["ccd"] = ccd
    if contactReports is not None:
        params["contactReports"] = contactReports
    if mesh is not None:
        params["mesh"] = mesh
    if meshCoarse is not None:
        params["meshCoarse"] = meshCoarse
    return _call("set_collider", params)


@mcp.tool()
def list_assets(type: str = "") -> str:
    """List project library assets. Optional type filter: mesh|material|texture|prefab|input. type=clip lists Content/audio/*.wav."""
    params: dict[str, Any] = {}
    if type:
        params["type"] = type
    return _call("list_assets", params)


@mcp.tool()
def import_asset(
    path: str,
    scale: float | None = None,
    materialId: str | None = None,
    virtual: bool | None = None,
    vertexColors: bool | None = None,
) -> str:
    """Import a model into the open project, same as File → Import Asset. No file dialog.

    path is absolute, or relative to the project folder (the scene file's parent).
    .blend uses the Blender axis. Other files stay Y-up. Writes the cooked mesh
    and any clips into the library. A file with one mesh stays in the library
    and is not placed. A static model with several mesh objects is placed in
    the open scene as a node tree, and each piece is its own library mesh.
    A skinned character is one library asset. Placing that asset creates the
    node tree. Piece meshes are not library entries. The bones are placed as
    nodes, and the mesh pieces hang under Meshes. Create the Animator as a
    child of the character. That child drives the bones and the pieces. Each piece keeps the
    material it had in the file. Pieces that shared a material still share it.
    meshId is the root node name. For a skinned character it is also the one
    library asset, and oneAsset is true. nodes lists each piece and its materialId.
    Each piece keeps only the bones its vertices use; the GPU takes 128 per mesh.
    Every animation in the file becomes a clip (Content/<meshId>_<name>.mhclip, listed
    in clips): a glTF exported from Blender with one NLA track per animation gives one
    clip per track. An FBX Assimp cannot read ("expected L(ong)") goes through Blender.
    Refuses while prefab edit is open.

    scale is baked into the vertex positions (1e-6..1000). Omit it to keep 1, except
    a mesh larger than 1000 units, which shrinks by powers of ten. Pass a scale to
    use that factor and skip the automatic fit. A centimeter FBX usually wants 0.01.

    Vertex colours in the file are kept: the first colour set of a glTF, FBX or OBJ.
    Every style multiplies the albedo by their rgb (painted occlusion or a tint), and
    the toon and soft_toon styles also the width of the ink line by their alpha (1 the
    whole line, 0 none). An OBJ holds no alpha, and a .blend imported directly brings
    no colours: export glTF from Blender with vertex colours on.

    vertexColors false leaves them out: every mesh of the file is cooked white, and
    stays so when it is reimported. Use it for a model that comes out dark or black
    because it keeps something else in its vertex colours, as a kit made for another
    engine does with its masks. Default true. A value that is not a bool is
    vertex_colors_invalid.

    The file's normals are kept, so a faceted low-poly model stays faceted. A mesh
    without normals, and a .blend imported directly, is smoothed up to 80 degrees.

    Omit materialId and each piece gets the material from the file. A single
    mesh still creates one gbuffer material when the file has maps. Pass a
    library material id to put that material on every piece and skip map
    extraction. An unknown id is material_not_found and nothing is cooked.
    An empty string is material_required.

    virtual true also cooks the virtualized form of every mesh of the file that has no
    skin (see set_mesh_virtual). The reply then holds virtual, one entry a mesh: what
    set_mesh_virtual returns, or its id with virtual false and an error. Default false.
    A value that is not a bool is virtual_invalid.
    """
    params: dict[str, Any] = {"path": path}
    if scale is not None:
        params["scale"] = scale
    if materialId is not None:
        params["materialId"] = materialId
    if virtual is not None:
        params["virtual"] = virtual
    if vertexColors is not None:
        params["vertexColors"] = vertexColors
    return _call("import_asset", params, timeout=IMPORT_CALL_TIMEOUT_S)


@mcp.tool()
def set_mesh_virtual(id: str, virtual: bool) -> str:
    """Cook, or remove, the virtualized form of a library mesh.

    A virtualized mesh is the mesh cut into clusters of up to 128 triangles, with coarser
    clusters over them level after level, so that a view can draw each part at the detail
    it needs. It is meant for dense static models: hundreds of thousands of triangles and up.

    virtual true cooks <mesh file>.mhvmesh beside the cooked mesh, from the cooked mesh (no
    source file is needed), and records it on the asset in project.json: a reimport cooks
    it again. Returns file, sourceTriangles, clusters, levels, triangles (of every level
    together), proxyTriangles (the coarse form kept for shadows and for renderers that do
    not compute) and bytes. virtual false deletes the file and clears the record.

    The file is what a Virtual geometry draws (create_node kind=virtualGeometry, then
    set_virtual_geometry), and what a mesh collider with meshCoarse takes its coarse form
    from. Cooking or removing it while the open scene draws the mesh is fine: the scene's
    nodes take the new state at once.

    Errors: asset_not_found, skinned_mesh (a mesh with a skin cannot be virtualized),
    mesh_load_failed, virtual_build_failed, virtual_write_failed, virtual_remove_failed (the
    file is open in another program, a running game for one; nothing changes),
    virtual_invalid. Refuses while prefab edit is open.
    """
    return _call("set_mesh_virtual", {"id": id, "virtual": virtual}, timeout=IMPORT_CALL_TIMEOUT_S)


@mcp.tool()
def import_texture(path: str, colorSpace: str = "srgb", directX: bool = False) -> str:
    """Import an image into the open project, same as File → Import Texture. No file dialog.

    Accepts png, jpg, jpeg, bmp, tga, tif, and tiff. path is absolute or project-relative.
    colorSpace is srgb or linear. directX flips a DirectX normal map's green channel.
    Does not assign the texture to a material. Refuses while prefab edit is open.
    """
    return _call(
        "import_texture",
        {"path": path, "colorSpace": colorSpace, "directX": directX},
        timeout=IMPORT_CALL_TIMEOUT_S,
    )


@mcp.tool()
def create_material(
    id: str,
    albedoTexture: str,
    shader: str = "",
    normalTexture: str = "",
    emission: Any = None,
    emissionIntensity: float | None = None,
    transparent: bool | float | None = None,
    opacity: float | None = None,
    cutout: bool | float | None = None,
    alphaCutoff: float | None = None,
    doubleSided: bool | float | None = None,
) -> str:
    """Create a library material and assign its color texture. No dialog.

    albedoTexture is a texture library id or a project-relative image path
    (Content/....png). Disney stores that image on baseColor; other styles use albedo.
    normalTexture is optional and uses the same id or path. A style with no normal
    slot (watercolor, comic no-normal) returns normal_unsupported.
    emission is a color [r, g, b], not a texture path. A string returns
    emission_texture_unsupported. emissionIntensity defaults to 1 when a color is
    set, and is clamped to 0..16. shader defaults to the open scene's visual style.
    transparent is a bool, or a number (0.5 and above is on). opacity is 0..1.
    cutout and doubleSided use that same bool or number. alphaCutoff is clamped
    to 0..1 and is the discard threshold. The default is 0.5. The opaque pass
    and the projected shadow discard below it. All of these are
    stored on the new library material. Does not assign the material to a
    node. Refuses an id that is already in the library or the scene, and refuses
    while prefab edit is open. An existing material's transparency is
    set_library_material. Its shader is set_material_shader.
    """
    params: dict[str, Any] = {"id": id, "albedoTexture": albedoTexture}
    if shader:
        params["shader"] = shader
    if normalTexture:
        params["normalTexture"] = normalTexture
    if emission is not None:
        params["emission"] = emission
    if emissionIntensity is not None:
        params["emissionIntensity"] = emissionIntensity
    if transparent is not None:
        params["transparent"] = transparent
    if opacity is not None:
        params["opacity"] = opacity
    if cutout is not None:
        params["cutout"] = cutout
    if alphaCutoff is not None:
        params["alphaCutoff"] = alphaCutoff
    if doubleSided is not None:
        params["doubleSided"] = doubleSided
    return _call("create_material", params)


@mcp.tool()
def set_library_material(
    id: str,
    transparent: bool | float | None = None,
    opacity: float | None = None,
    cutout: bool | float | None = None,
    alphaCutoff: float | None = None,
    doubleSided: bool | float | None = None,
) -> str:
    """Edit surface flags on a library material and save project.json.

    The material must already exist. create_material returns id_in_use for that.
    transparent, cutout, and doubleSided are a bool, or a number (0.5 and above
    is on). opacity and alphaCutoff are clamped to 0..1. At least one field is
    required. cutout true stores the style cutout shader. cutout false returns a
    discarding shader to the style surface shader. The reply includes shader.
    alphaCutoff is the discard threshold for the opaque pass and the projected
    shadow. The default is 0.5. An unknown id is material_not_found.
    The open scene's catalog copy of that id is updated too. Save the scene so
    scene.json keeps it. A per-node copy from set_material_property is left alone.
    Refuses while prefab edit is open.
    """
    params: dict[str, Any] = {"id": id}
    if transparent is not None:
        params["transparent"] = transparent
    if opacity is not None:
        params["opacity"] = opacity
    if cutout is not None:
        params["cutout"] = cutout
    if alphaCutoff is not None:
        params["alphaCutoff"] = alphaCutoff
    if doubleSided is not None:
        params["doubleSided"] = doubleSided
    return _call("set_library_material", params)


@mcp.tool()
def set_material_shader(id: str, shader: str) -> str:
    """Set the shader on a library material that already exists. Saves project.json.

    shader is a shader id, or a style id. A style id selects that style's base
    shader and does not keep fresnel or skin: default is gbuffer, disney is
    gbuffer_disney, toon is gbuffer_toon, comic is gbuffer_comic,
    comic_no_normal is gbuffer_comic_nonormal, watercolor_comic is
    gbuffer_watercolor, soft_toon is gbuffer_toon (Soft toon draws the Toon
    materials; roughness is their Cel), pencil_comic is gbuffer_watercolor (Pencil
    comic draws the Watercolor materials). gbuffer_fresnel, gbuffer_fresnel_disney,
    gbuffer_fresnel_toon, gbuffer_fresnel_comic, gbuffer_fresnel_comic_nonormal,
    and gbuffer_fresnel_watercolor do not stay stored. They enable the fresnel
    effect on every open-scene mesh that uses this material, copy the material
    emissive color and intensity onto that effect, set emissive intensity to 0,
    and store the base shader. A material with no mesh in the open scene stores
    the base shader and the effect is not kept on the material. decal is not a
    shader id. gbuffer_cutout, gbuffer_disney_cutout, gbuffer_toon_cutout,
    gbuffer_comic_cutout and gbuffer_comic_nonormal_cutout are shader ids. They
    discard below alphaCutoff (default 0.5) and turn cutout on. Any other shader turns cutout off.
    alphaCutoff stays the stored value. gbuffer_skin is stored
    as that shader. The color texture moves
    to the slot that shader uses (baseColor on Disney, albedo on the others).
    Metallic, roughness, color, emissive color, transparency, and the normal
    file stay. A shader that does not sample the normal leaves that file in
    place. An unknown id is material_not_found. An unknown shader is
    shader_invalid. A terrain material is terrain_shader. The open scene's
    catalog copy is updated when that id is already in the scene. Save the
    scene so scene.json keeps the shader and the mesh effect. Prefabs store
    the material id, so they use this same material. A per-node copy from
    set_material_property is left alone. Refuses while prefab edit is open.
    """
    return _call("set_material_shader", {"id": id, "shader": shader})


@mcp.tool()
def set_material_texture(id: str, slot: str, textureId: str) -> str:
    """Change one texture on a material that already exists. Does not assign it to a node.

    slot is albedo, baseColor, normal, metallic, or roughness, when that shader has it.
    The Toon shaders also have faceMask: its red channel multiplies the material's
    faceShade, so a texture says which part of the surface is the face. On them metallic is
    the Specular map and roughness the Rim map (the Cel map under Soft toon): a map
    replaces the value texel by texel (red channel); under Soft toon the Cel number still
    sets the ink line's width. An import under a Toon style leaves both free.
    textureId is a texture library id or a project-relative image path. Pass "" to clear
    the slot. Emission is a color (set_material_property property emissive), not a slot.
    Refuses while prefab edit is open.
    """
    return _call("set_material_texture", {"id": id, "slot": slot, "textureId": textureId})


@mcp.tool()
def set_visual_style(style: str) -> str:
    """Set the open scene's visual style. Each scene has its own; project.json has none.

    style is default, disney, toon, comic, comic_no_normal, watercolor_comic, soft_toon, or
    pencil_comic.
    An unknown id is style_invalid and does not fall back to default. The scene becomes
    dirty and its file changes on save_scene; the Game draws each scene with the style in
    its file. Other scenes keep theirs, and a new scene starts with the style of the scene
    that was open. This does not change material shaders (materials are the project's and
    shared by every scene); set_material_shader does that for one material. A material
    made or imported from now on takes the surface shader of the open scene's style.
    The style's own options are set_scene_settings (softToon, watercolor, pencil, comic, toon, disney).
    Refuses while prefab edit is open.
    """
    return _call("set_visual_style", {"style": style})


@mcp.tool()
def set_scene_settings(
    ambient: list[float] | None = None,
    physicsEnabled: bool | None = None,
    background: list[float] | None = None,
    fog: Any = None,
    sky: dict[str, Any] | None = None,
    softToon: dict[str, Any] | None = None,
    grade: dict[str, Any] | None = None,
    watercolor: dict[str, Any] | None = None,
    pencil: dict[str, Any] | None = None,
    comic: dict[str, Any] | None = None,
    toon: dict[str, Any] | None = None,
    disney: dict[str, Any] | None = None,
    lightShafts: dict[str, Any] | None = None,
    uiFile: str | None = None,
    virtualGeometryMemory: float | None = None,
    virtualGeometryMeshOcclusion: bool | None = None,
    rubbleSolid: bool | None = None,
    rubbleLayer: str | int | None = None,
    rubbleFloors: bool | None = None,
) -> str:
    """Set scene ambient, the saved physics flag, and the active camera background.

    rubbleFloors (false by default) makes the rubble of the scene's destructibles come to
    rest on the blocks that still stand: on the slab of a storey, and it falls again when
    the slab goes. Only where a floor is 0.6 m or more over the ground and covers a cell of
    the rubble's map from side to side; rubble raises no heap on a floor and is no ground
    for the physics there. Off, rubble falls through what stands, to the ground. Saved in the
    scene when true. Not a bool is bad_rubble_floors.

    rubbleSolid (false by default) makes the heap the rubble of the scene's destructibles
    (set_destructible) comes to rest in ground for the game's physics: a character walks up
    it, a ray stops at it and a box rests on it. Only where rubble lies 10 cm deep or more,
    with a foot one cell of the heap's map out; nothing is added to the world anywhere else.
    What the heap rises round is put on top of it. Off, rubble is for the eye only. rubbleLayer
    is the collision layer of that ground, by name or index ("Default" unless set). Both are
    saved in the scene when rubbleSolid is true. The editor does not simulate: the heap is
    ground in the game. Not a bool is bad_rubble_solid; an unknown layer is bad_rubble_layer.

    virtualGeometryMemory is how much GPU memory the pages of the scene's virtual meshes
    (set_virtual_geometry) may take, in megabytes: 128 by default, from 8 to 160 (a number
    outside is brought in). A view that needs more than fits is drawn coarser where it does
    not fit. Another size lets go of every page; they come back as they are asked for. Saved
    in the scene. Not a number is bad_virtual_geometry_memory.
    virtualGeometryMeshOcclusion (false by default) makes the scene's other meshes hide the
    clusters of its virtual meshes: one behind a wall that is a mesh node is not drawn, as
    one behind other virtual geometry is not. The frame then draws its meshes first, copies
    their depths and runs the virtual geometry's compute work after them, which costs a
    little every frame and saves the drawing of what is hidden; what comes into sight is
    drawn that same frame. Saved in the scene when true. Not a bool is
    bad_virtual_geometry_mesh_occlusion.

    uiFile ("ui/faces_hud.json", from the project's folder) gives the scene a UI document of its own; a
    new scene starts on the shared ui/scene_hud.json. A file that is not there starts empty and is written
    when the scene is saved. It is done alone: the call does nothing else, and the ui_* tools work on that
    document after it (bad_ui_file).

    ambient and background are [r, g, b] or [r, g, b, a]. physicsEnabled is saved for
    the game. The editor does not simulate physics. background is the sky color on the
    active camera. Refuses while prefab edit is open. With the scene sky on, ambient only
    lights what is covered: the sky's ambientIntensity lights everything open to it, so a
    scene taken to black ambient and no lights stays lit until that is 0 too.

    fog is the scene's fog, an object with any of: enabled (bool), mode ("height", the
    default, or "linear", "exponential", "exponentialSquared"), color ([r, g, b],
    linear), skyColor (bool, default true: with the scene sky on, the fog takes the sky's
    colour along each direction, the picture blurred or the three colours, times color;
    off, or with no sky, color alone), density (per metre, default 0.02: exponential,
    exponentialSquared and height), start and end (metres: linear fades from start to end;
    height has no fog nearer than start), height (the world height where height fog has its
    density) and heightFalloff (per metre, default 0.1, how fast it thins upward; 0 the same
    everywhere), maxOpacity (0 to 1, the most it covers), sunGlow (default 0.5, how much of
    the first directional light brightens the fog toward it; 0 none), sunGlowFocus (1 to
    256, how narrow that glow is), shadow (0 to 1, default 0: how much of its light the
    fog loses where that light does not reach, the sun's glow where the sun is hidden,
    which needs a sun that casts a shadow, and the rest of its colour where the sky is
    blocked, which needs the sky's occlusion) and lightGlow (0 to 8, default 0: how much
    of the light of the point and spot lights the fog takes round them, each with its
    own shadow, for six lights of a frame: the nearest that light the air with their own
    shafts, then the nearest of the others). shadow and lightGlow reach as far from the
    camera as the light shafts' distance, with the shafts on or off; the fog over a
    transparent material, a particle or water takes them by the share of its ray's fog
    that is in front of it. linear, exponential and exponentialSquared measure the depth
    along the view and leave the background clear; color is linear, so convert a colour
    authored in gamma space. Height fog is integrated along each ray and reaches the background,
    so the horizon goes into it while the sky overhead stays clear. The fog covers the lit
    surfaces, the background, transparent surfaces, particles, water and sprites, on
    OpenGL, Vulkan and WebGPU. The flat keys fogEnabled, fogColor and fogDensity are read
    too. A field left out keeps its value; a wrong type is bad_fog and writes nothing. The
    reply carries the full fog.

    sky is the procedural sky of the scene, an object with any of: enabled (bool), zenith,
    horizon, ground ([r, g, b], linear, may exceed 1), intensity (scales those colours),
    ambientIntensity (how much of the sky lights the scene, default 0.4), sunSize (degrees,
    0 hides the sun disc), occlusion (bool, default true: what stands above a surface blocks
    the sky from it, so a room keeps the flat ambient and loses the sky reflection). When enabled it replaces the camera background, the flat ambient,
    and the Disney reflection fallback. The sun is the first directional light. A field left out keeps its value. A wrong type is bad_sky and writes nothing.
    The sky can be a picture instead of the three colours, with the same keys: panorama (a
    path relative to the scene's folder, conventionally skies/<file>; one equirectangular
    PNG/JPG twice as wide as high: the top row is straight up and the centre column
    looks toward -X), or faces (an object keyed right, left, up, down, front, back,
    which are +X, -X, +Y, -Y, +Z, -Z in engine axes, each seen from inside and upright;
    square pictures of one size), and rotation (degrees about +Y, counter-clockwise seen
    from above: at 90 the right face shows toward -Z). The panorama wins over the faces; an
    empty string clears a name. With a picture the background, the ambient light (nine
    spherical harmonics of the picture) and the reflections (a cube blurred by roughness)
    all come from it; intensity scales it, ambientIntensity how much of it lights the scene,
    the ground colour is unused, and the sun disc is still drawn where the first directional
    light points (sunSize 0 hides it). The cube is built the next frame the editor draws:
    the reply's sky.pictureSize is the last frame's cube edge, 0 while none is loaded (a
    file that fails is logged). Naming the same files again reloads them. OpenGL, Vulkan and
    WebGPU (the web build too).

    softToon is what the soft_toon visual style reads from the scene, an object with any of:
    shade ([r, g, b], what a surface out of a directional light is multiplied by, default
    [0.6, 0.6, 0.78]), threshold (0 to 1, where the two tones meet, default 0.5), edge
    (0.001 to 0.5, how wide the edge between them is, default 0.04), rim (0 to 4, light where
    a surface turns away from the camera, default 0.2), line (0 to 16, the width of the ink
    line around a drawn surface in pixels of a picture 1080 lines high, default 2, 0 for no
    line; the line has its mesh's depth and motion, so a camera's depth of field and TAA
    treat it as the mesh), ink ([r, g, b], what the albedo under the line is multiplied by,
    default [0.22, 0.18, 0.28]). Other styles ignore it. Each material has a Cel, the roughness of
    set_material_property: 0 is lit like a matte surface, for ground and walls, and has no
    line; 1 has the two flat tones of a drawn character and the full line. A material's
    lineWidth (set_material_property, 1 by default, 0 none, up to 4) multiplies its line.
    Cutout and double-sided materials and the terrain have no line. A mesh with hard edges
    gets a closed line too: the hull is pushed along normals smoothed over its edges. A
    wrong type is bad_soft_toon and writes nothing.

    watercolor is what the watercolor_comic visual style reads from the scene, an object
    with any of: vignette (0 to 2, how much of the sheet is left unpainted around the
    picture, default 1, about 7 % of the height of the screen; 0 for no border at all),
    hatchInterval (0 to 10, the seconds between two drawings of the pencil strokes in the
    shade, default 0.5; 0 keeps the same strokes), fadeDistance (0 to 100000, the distance
    in metres at which a far surface is half faded into the sheet, default 150; 0 fades
    nothing), shade ([r, g, b], what a surface out of the light is washed with, default
    [0.32, 0.38, 0.6]), hatch (0 to 2, the weight of the pencil strokes, default 1, 0 for
    none), line (0 to 4, the width of the ink line as a multiple of the usual one, default
    1, 0 for no line), ink ([r, g, b], the colour of the line, default [0.17, 0.14, 0.17]),
    boil (0 to 4, how far each new drawing lands from the last one, default 1, about half
    a pixel either way; 0 keeps every border where it is), paperInterval (0 to 60, the
    seconds the picture stays on one sheet of paper before it is taken to a new one, with
    another grain and another brush along the border, default 2; 0 keeps the same sheet),
    surface ("none" or "watercolor", what is done to the colour of every surface
    before the light: none leaves the textures as painted, watercolor filters a texture with
    detail into flat brushed patches and does nothing to flat colours such as a palette
    texture, see docs/watercolor-textures.md; default "none").
    A material's roughness is its own line: 0 none, 0.4 and up a full one. Other styles
    ignore it. A wrong type is
    bad_watercolor and writes nothing.

    pencil is what the pencil_comic visual style reads from the scene (a pencil drawing
    filled with opaque paint: a thin dark line, flat tones with a brushed border, colour up
    to the edge of the picture, no sheet of paper), an object with any of: tones (2 to 5,
    how many flat tones a surface has from the shade to the full light, default 3), shade
    ([r, g, b], what a surface out of the light is washed with, default [0.46, 0.46, 0.8]),
    line (0 to 4, the width of the pencil line, default 0.7, about a pixel of a picture
    1080 lines high at 1; 0 for no line), ink ([r, g, b], the colour of the pencil, default
    [0.1, 0.09, 0.12]), boil (0 to 4, how far each new drawing lands from the last one,
    default 1; 0 keeps every border where it is), redrawInterval (0 to 10, the seconds
    between two drawings, default 0.5; 0 keeps the same one), fadeDistance (0 to 100000,
    the distance in metres at which a far surface has lost half of its colour, default
    300; 0 fades nothing), clouds (0 to 1, how much of the sky the painted clouds cover,
    default 0.5; 0 paints none, and none are painted over a background close to black),
    surface ("none" or "watercolor", as in watercolor). The style
    draws the watercolor_comic materials: a material's roughness is its own line there too.
    A wrong type is bad_pencil and writes nothing.
    comic is what the comic and comic_no_normal visual styles read from the scene: threshold
    (0 to 1, where the light tone meets the shade, default 0.52), shade ([r, g, b], what a
    surface out of the light keeps: albedo times this, default [0.22, 0.22, 0.22]), ink
    ([r, g, b], the line colour, default [0.02, 0.02, 0.02]), line (0 to 4, the width of the
    ink line as a multiple of the usual one, default 1, 0 for no line), detail (0.1 to 10,
    how readily a crease or depth step gets a line, default 1, higher draws more), highlight
    (0 to 4, the hard highlight times the material's specular, default 1, 0 for none),
    lineRelative (bool, default false: the line's width is in pixels, a thinner part of the
    picture at 4K than at 1080p; true: it is that many pixels of a picture 1080 high, as wide a
    part of the screen at every resolution), highlightSize (0.1 to 8, how large the highlight
    is as a multiple of the usual one, default 1), inkFadeStart and inkFadeEnd (metres: from
    where the ink line starts to fade and from where it is gone, so a far crowd is not a black
    mass; 0 and 0 by default, it never fades; the end is held at or past the start), halftone
    (0 to 1, dots of the lit tone in the shade as a print's, large at the border with the
    light and gone in the deep shade; default 0, the flat shade), halftoneSize (2 to 64, the
    side of a dot's cell in pixels, default 6). Every field is optional. The defaults are the
    look the styles had before. A wrong type is bad_comic and writes nothing.
    toon is what the toon visual style reads from the scene: litThreshold (0 to 1, how much
    light a surface must take to be in the full band, default 0.45), midThreshold (0 to 1, the
    same for the middle band, held at or below litThreshold, default 0.12; under it a surface
    is in the shade), midTone (0 to 1, what the middle band keeps of the full one, default
    0.55; 1 makes two tones), brightness (0 to 4, how bright the lit bands are, default 0.45),
    shade ([r, g, b], what a surface in the shade keeps of each light: albedo times this,
    default black), highlight (0 to 4, the hard highlight times the material's specular,
    default 1, 0 for none), rim (0 to 4, the rim along the silhouette times the material's own,
    default 1, 0 for none), highlightSize (0.1 to 8, how large the highlight is as a multiple
    of the usual one, default 1), rimWidth (0.1 to 8, how far the rim reaches in from the
    silhouette as a multiple of the usual one, default 1). Every field is optional. The
    defaults are the look the style had before. A wrong type is bad_toon and writes nothing.

    disney is what the disney visual style reads from the scene: an object with
    indirectBounces, the indirect light gathers in one frame, 0 to 4 (more is 4; 0 adds no
    indirect light, 1 gathers the direct light once, each extra pass bounces the last one
    again). null clears it, and
    the scene then draws with project.json's graphics.indirectBounces (2 when that is
    missing too), which is how an older scene keeps its look. Saved in the scene as
    globalLighting.disney.indirectBounces, only while the scene names its own. A wrong type
    or a negative number is bad_disney and writes nothing. The reply's disney holds
    indirectBounces (the scene's, null for none), projectIndirectBounces and drawnBounces.
    Other styles ignore it. OpenGL, Vulkan and WebGPU (the web build too) draw it.

    grade is the scene's colour grade, for any visual style: an object with any of lut (an
    image of the project, relative to it, or "" for no grade) and strength (0 to 1, how much
    of the table's colour replaces the picture's, default 1), blendLut (a second table, or
    "" for none) and blend (0 to 1, how far the first table's colour goes toward the
    second's). Moving blend turns one look into the other without the ungraded picture
    between; with no lut the cross starts from the picture itself. The image is a strip of N
    slices of N x N texels, N * N wide and N high (256 x 16, 1024 x 32): red across a slice,
    green down it, blue picking the slice. It is applied after the tonemap, to the colour as
    the screen shows it (sRGB-encoded). A file (lut or blendLut) that cannot be read is
    grade_lut_missing, one that is not a strip grade_lut_not_a_strip, a wrong type
    bad_grade, and none of them writes anything. The reply's grade has all four. The
    editor's Scene Settings writes a neutral strip (luts/neutral.png) to grade in a paint
    program.

    lightShafts is the sun's light shafts, an object with any of: enabled (bool),
    intensity (0 to 16, default 1: how much of the sun's light the air scatters, times the
    light's colour and intensity), density (per metre, 0 to 1, default 0.004: how thick
    the air is; beams fade with distance by it too), distance (metres, 1 to 500, default
    50: the farthest from the camera the air is lit) and anisotropy (0 to 0.95, default
    0.5: how much brighter the air is looking toward the sun than across it). The sun (the
    first directional light that casts a shadow) lights the air in beams where it passes
    between what casts, with the sun off screen or behind the camera too: a half-size pass
    walks each pixel's ray in 24 steps against the sun's shadow cascades, and a full-size
    pass brings it up without crossing edges and adds it after the fog, before transparent
    draws. A height fog shapes the air (thicker below its height, thinner above) and any
    fog hides beams behind it. A sun with no shadow has none. A point or a spot light
    lights the air too, by its own shafts (set_light), with these density, distance and
    anisotropy. A wrong type is
    bad_light_shafts and writes nothing; the reply's lightShafts has all five. Saved in the
    scene as globalLighting.lightShafts. OpenGL, Vulkan and WebGPU (the web build too).

    """
    params: dict[str, Any] = {}
    if ambient is not None:
        params["ambient"] = ambient
    if physicsEnabled is not None:
        params["physicsEnabled"] = physicsEnabled
    if background is not None:
        params["background"] = background
    if fog is not None:
        params["fog"] = fog
    if sky is not None:
        params["sky"] = sky
    if softToon is not None:
        params["softToon"] = softToon
    if grade is not None:
        params["grade"] = grade
    if watercolor is not None:
        params["watercolor"] = watercolor
    if pencil is not None:
        params["pencil"] = pencil
    if comic is not None:
        params["comic"] = comic
    if toon is not None:
        params["toon"] = toon
    if disney is not None:
        params["disney"] = disney
    if lightShafts is not None:
        params["lightShafts"] = lightShafts
    if uiFile is not None:
        params["uiFile"] = uiFile
    if virtualGeometryMemory is not None:
        params["virtualGeometryMemory"] = virtualGeometryMemory
    if virtualGeometryMeshOcclusion is not None:
        params["virtualGeometryMeshOcclusion"] = virtualGeometryMeshOcclusion
    if rubbleSolid is not None:
        params["rubbleSolid"] = rubbleSolid
    if rubbleLayer is not None:
        params["rubbleLayer"] = rubbleLayer
    if rubbleFloors is not None:
        params["rubbleFloors"] = rubbleFloors
    return _call("set_scene_settings", params)


@mcp.tool()
def set_environment(
    background: list[float] | None = None,
    fog: Any = None,
    sky: dict[str, Any] | None = None,
    lightShafts: dict[str, Any] | None = None,
) -> str:
    """Set the active camera background, the scene sky, the scene fog and the light shafts.

    Same paths as set_scene_settings. background is [r, g, b] or [r, g, b, a]. fog is the
    object described there (enabled, mode, color, skyColor, density, start, end, height,
    heightFalloff, maxOpacity, sunGlow, sunGlowFocus, shadow, lightGlow). sky is the
    object described there: enabled, zenith, horizon, ground, intensity, ambientIntensity,
    sunSize, occlusion, and the picture: panorama, faces (right, left, up, down, front,
    back), rotation. lightShafts is the object described there (enabled, intensity,
    density, distance, anisotropy).
    """
    params: dict[str, Any] = {}
    if background is not None:
        params["background"] = background
    if fog is not None:
        params["fog"] = fog
    if sky is not None:
        params["sky"] = sky
    if lightShafts is not None:
        params["lightShafts"] = lightShafts
    return _call("set_environment", params)


@mcp.tool()
def get_mesh_bounds(id: str) -> str:
    """Local bounds of a library mesh, after the baked import scale. min, max, size, empty."""
    return _call("get_mesh_bounds", {"id": id})


@mcp.tool()
def set_scene_pool(prefabId: str, warm: int | None = None, limit: int | None = None) -> str:
    """Declare one scene prefab pool. Save the scene so scene.json keeps pools.

    The load applies warm and limit after the prefab catalog is read and before the world is ready.
    warm is how many inactive instances to create. limit 0 is no cap. Both are integers; a negative
    becomes 0. A missing or non-integer warm or limit is bad_pool and writes nothing.
    An empty prefabId removes every pool entry. Refuses while prefab edit is open.
    get_scene_state includes pools.
    """
    params: dict[str, Any] = {"prefabId": prefabId}
    if warm is not None:
        params["warm"] = warm
    if limit is not None:
        params["limit"] = limit
    return _call("set_scene_pool", params)


@mcp.tool()
def get_project_info() -> str:
    """The project the editor has open, in one call. Changes nothing.

    projectDir and name; engineDir (the engine checkout, where docs/ is); mcpPort;
    editorRenderer (what the editor draws with); game (what the Game and a build use, from
    project.json's graphics: renderer, width, height, title, antiAliasing, renderScale,
    shadowQuality, lod (bias, animation on or off, animationDistance, animationStopDistance:
    the level of detail, set in Project graphics), textureCompression, normalMapCompression
    (bc7 or bc5: the kind of compressed copy a normal map gets), indirectBounces,
    maxTextureSize (the longest side of a material texture in a package, 0 for no limit),
    platforms (windows, mac, linux, web: for each, own, what it has of its own, and what the
    game goes by there with it: renderer, width, height, fullscreen, antiAliasing,
    renderScale, shadowQuality, lodBias, textureCompression, maxTextureSize), and executable
    when it is set); build (icon, version, webTitle, webIcon, webVersion: what
    set_build_settings writes, which also writes maxTextureSize and platforms);
    scenes (the scene files the project includes) and startupScene; sessionScripts;
    assetCounts (how many library assets of each type); visualStyles (every style id
    set_visual_style takes); openScene (path, dirty, prefabEdit, visualStyle).
    """
    return _call("get_project_info")


@mcp.tool()
def set_build_settings(
    icon: str | None = None,
    version: str | None = None,
    webIcon: str | None = None,
    webTitle: str | None = None,
    webVersion: str | None = None,
    maxTextureSize: int | None = None,
    platforms: dict[str, Any] | None = None,
) -> str:
    """Set the game's icon and the other fields of project.json's build block, and what a
    package does with the textures of materials and what each platform has of its own in the
    graphics. Saved at once.

    Only the fields given change. icon is the icon of the game's window and of the packaged
    executable (Build Game embeds it); webIcon is the web page's. Both are a PNG inside the
    project, as a path from the project folder ("Content/icon.png"), not in Source, Build or
    Web; copy the file into the project first. "" clears it: the engine's icon is used.
    A path that is refused answers icon_invalid or webIcon_invalid with the reason, and the
    file stays as it was. version is the executable's version, webTitle the page's title
    ("" uses the window title), webVersion the page's version.

    The running editor shows its own icon; the game's shows in the Game window and in a build
    made after the change. get_project_info returns the same fields under build.

    maxTextureSize is the longest side in pixels of a material texture in a package (0: no
    limit; 16 to 16384): a larger one is halved in the package until it fits, and the project
    keeps its textures. platforms is what the game has of its own on a platform, by the
    platform's name (windows, mac, linux, web), each an object of keys of the graphics block:
    renderer ("opengl", "vulkan", "webgpu"; not for web), window (width, height, fullscreen; for
    web, the size of the page's picture), antiAliasing, renderScale, shadowQuality,
    indirectBounces, lod, textureCompression ("none": the package carries the images in place
    of the compressed copies; "bc7": the copies), maxTextureSize and compressedUiSheets. A value
    given takes the place of the one the platform had; null for a value goes back to the
    project's, null for a platform clears all it has that the editor takes (what project.json has
    there that it does not take stays as written). Only what is given changes. The game reads
    its platform's values when it starts: Play those of the computer's platform, a package those
    of the platform it was built for. A browser cannot sample a compressed copy and decodes each
    one whole, so for a web package of a project kept as bc7:
    set_build_settings(platforms={"web": {"textureCompression": "none", "maxTextureSize": 1024}}).
    get_project_info returns them under game (maxTextureSize, platforms). Errors:
    maxTextureSize_invalid, platforms_invalid with the platform and the reason,
    no_graphics_block (the project has no graphics block: Project Settings > Graphics > Save
    writes it), nothing_to_set.
    """
    params: dict[str, Any] = {}
    for key, value in (
        ("icon", icon),
        ("version", version),
        ("webIcon", webIcon),
        ("webTitle", webTitle),
        ("webVersion", webVersion),
        ("maxTextureSize", maxTextureSize),
        ("platforms", platforms),
    ):
        if value is not None:
            params[key] = value
    return _call("set_build_settings", params)


@mcp.tool()
def move_file(file: str, to: str) -> str:
    """Move a file of the project to another place in it, or give it another name, and rewrite
    every JSON file of the project that names it: the library in project.json, the scenes, the
    prefabs, the UI documents. Use it instead of moving the file by hand, which leaves those names
    pointing at nothing.

    file and to are paths from the project folder ("Content/stone.png" to "Content/walls/stone.png").
    The folder of to has to be there, and the name keeps its extension. An image takes its
    compressed copies with it, and a mesh its virtualized form. In a project that keeps its
    textures compressed the image is no longer there, only its copies: name the image all the
    same, or either copy (both names with the copy's ending), and the texture moves. The JSON
    files read for names are the .json, the puppets and the clips; a name is read as the engine
    reads it (a UI document: beside itself, under ui/ for a bare name, then from the project
    folder; any other file: from the project folder), a font named without its extension stays
    named without it, and a string is changed in the place it was found, not wherever the same
    text is. A move is done whole or taken back. The library and the open scene are read again
    afterwards, so save the scene first: with unsaved changes the call answers scene_dirty,
    puppet_dirty with unsaved changes in the puppet editor, and prefab_edit_open while a prefab
    is edited. The UI document that was open stays open.

    Refused with move_refused and the reason, nothing changed: a path outside the project or in
    Source, Build, Behaviours or Web of the project folder, or in a hidden folder; a name with a
    part that ends in a full stop or a blank; a file the engine opens by a name
    of its own (project.json, input.json, the project's scene.json and startup.txt,
    ui/pause.json, ui/fonts/DejaVuSans.ttf, ui/fonts/default.fnt, and what is under locale/ and
    shaders/); a file that is not there, or a folder; a place that is taken; another extension; a
    JSON file (a scene, a prefab, a UI document) to another folder, since it names its own files
    from where it is (it can be renamed in its folder; a puppet goes to another unless it names
    a file from its own); a JSON file of the project that cannot be read at that moment; and a
    move that could not be finished, which is taken back. move_failed is only when the file did
    move and something after it went wrong (what was done could not all be taken back, or
    project.json not read again): the message says what.

    Returns file and to (as it was moved: the image, when a copy was named), alsoMoved (the files
    that went with it), rewritten (the JSON files that named it), references (how many times they
    named it), and code: the sources under Behaviours that still have the old path in a string.
    Those are not changed: change them and compile.
    """
    # Every JSON file of the project is read, and the scene read again: longer than the 8s default.
    return _call("move_file", {"file": file, "to": to}, timeout=IMPORT_CALL_TIMEOUT_S)


@mcp.tool()
def get_scene_state() -> str:
    """Whether the open scene has unsaved changes, plus its path, visual style, level script, and pools.

    virtualGeometry is what the view's virtual geometry (set_virtual_geometry) came to in the last
    frames: memory (megabytes its pages may take, set_scene_settings), instances (nodes in view),
    clusters (drawn in compute), rasterizerClusters (drawn by the rasterizer: seen near, or with a
    cutout material or an effect), hiddenClusters (behind others, not drawn), pages and pagesHere (how
    many the meshes drawn have, and how many are on the GPU) and pageBytes. All 0 with none in view, on
    a renderer that draws it whole, and in the first frames after it comes into view.

    rubble is whether the heap of the scene's rubble is ground for the game's physics (solid), the
    collision layer of that ground (layer) and whether rubble comes to rest on what still stands
    (floors): set_scene_settings rubbleSolid, rubbleLayer and rubbleFloors.
    """
    return _call("get_scene_state")


@mcp.tool()
def get_asset(id: str) -> str:
    """One library asset, including importScale, materialId, materialIds, source, shader, and textures.

    A mesh also reports virtual: true when it has a virtualized form (set_mesh_virtual).

    A material also reports transparent, opacity, cutout, alphaCutoff, doubleSided, and
    lineWidth (its share of the Soft toon ink line, 1 the scene's).
    alphaCutoff is the discard threshold. The default is 0.5. Cutout shaders
    and the projected shadow discard below it.
    """
    return _call("get_asset", {"id": id})


@mcp.tool()
def list_input_actions() -> str:
    """List actions in the project input map (Project Settings → Input)."""
    return _call("list_input_actions")


@mcp.tool()
def set_input_action(
    name: str,
    bindings: list[Any] | None = None,
    type: str | None = None,
    context: str | None = None,
    yieldToText: bool | None = None,
    positive: list[str] | None = None,
    negative: list[str] | None = None,
    newName: str | None = None,
    gamepad: list[str] | None = None,
    gamepadPositive: list[str] | None = None,
    gamepadNegative: list[str] | None = None,
) -> str:
    """Create or edit one input action and save input.json the same way as the Input tab.

    An existing name is edited. Only fields you pass change. A missing name is created.
    type is button or axis. context is gameplay or menu. newName renames an existing action.
    Button bindings are ["Space"] or [{"key": "Space"}, {"mouse": "left"}]. Mouse names are
    left, right, and middle. Key names are SDL scancode names (Escape, Space, F11, A).
    Axis actions use positive and negative key lists instead of bindings.
    A new button with no bindings gets Space, the same as Add. Saving an empty map is refused.

    Gamepads (any connected pad drives every action; SDL GameController names). A button
    action takes {"gamepad": name} in bindings: a, b, x, y, back, guide, start, leftstick,
    rightstick, leftshoulder, rightshoulder, dpup, dpdown, dpleft, dpright, lefttrigger and
    righttrigger (held past half), or a stick pushed one way, leftx+ leftx- lefty+ lefty-
    rightx+ rightx- righty+ righty-. An axis action takes gamepad, its analog axes (leftx,
    lefty, rightx, righty, lefttrigger, righttrigger, each with a "-" in front to flip it;
    sticks read up and right positive, past a dead zone of 0.2), and gamepadPositive and
    gamepadNegative, names as a button's that push it to +1 and -1. The axis is whichever
    binding is farthest from rest. Up to 8 in each list; an unknown name is gamepad_invalid,
    gamepad lists on a button action axis_gamepad. list_input_actions returns them.
    """
    params: dict[str, Any] = {"name": name}
    if bindings is not None:
        params["bindings"] = bindings
    if type is not None:
        params["type"] = type
    if context is not None:
        params["context"] = context
    if yieldToText is not None:
        params["yieldToText"] = yieldToText
    if positive is not None:
        params["positive"] = positive
    if negative is not None:
        params["negative"] = negative
    if newName is not None:
        params["newName"] = newName
    if gamepad is not None:
        params["gamepad"] = gamepad
    if gamepadPositive is not None:
        params["gamepadPositive"] = gamepadPositive
    if gamepadNegative is not None:
        params["gamepadNegative"] = gamepadNegative
    return _call("set_input_action", params)


@mcp.tool()
def remove_input_action(name: str) -> str:
    """Remove one input action and save input.json. Refuses to remove the last action."""
    return _call("remove_input_action", {"name": name})


@mcp.tool()
def get_localization(language: str = "", key: str = "") -> str:
    """Read the project's languages (Project Settings → Localization).

    Each language is locale/<code>.json in the project: {"name": "Español", "strings":
    {"menu.play": "Jugar"}}. Returns folder, defaultLanguage (where a key a language lacks
    falls back to), previewLanguage (what keyed labels show in the editor's UI view),
    unsaved (the tab has edits not written yet), languages [{code, name, file, strings,
    missing}] and keys (every key any language has). language adds that language's strings
    and the keys it is missing; key adds values, {code: text or null}. An unknown language
    is unknown_language, a malformed code bad_language_code, a malformed key bad_key.
    """
    params: dict[str, Any] = {}
    if language:
        params["language"] = language
    if key:
        params["key"] = key
    return _call("get_localization", params)


@mcp.tool()
def set_localization(
    language: str = "",
    strings: dict[str, Any] | None = None,
    name: str | None = None,
    remove: list[str] | None = None,
    defaultLanguage: str | None = None,
    previewLanguage: str | None = None,
) -> str:
    """Create or edit a language and save the language files, as the Localization tab does.

    language is a code: 2 or 3 lowercase letters, then optional -parts (es, en, pt-BR). A
    code with no file creates locale/<code>.json (created is true); the first language
    becomes the default. strings merges {key: text}: a key is 1 to 128 letters, digits,
    '.', '_' or '-'; text "" or null removes the key from that language. Text may hold
    {name} placeholders that behaviours fill with mh::tr(key, {{"name", value}}); "{{" and
    "}}" are literal braces. name is what a language menu shows. remove lists keys to drop:
    from language, or from every language when language is omitted. defaultLanguage sets
    project.json localization.defaultLanguage (null clears it). previewLanguage switches the
    editor's UI view to a saved language. Everything is checked before anything changes;
    errors are language_required, bad_language_code, unknown_language, bad_key, bad_text,
    bad_strings, bad_remove, bad_name and locale_file_unreadable (the file exists but does
    not parse; fix it by hand). Returns what get_localization(language) returns.
    """
    params: dict[str, Any] = {}
    if language:
        params["language"] = language
    if strings is not None:
        params["strings"] = strings
    if name is not None:
        params["name"] = name
    if remove is not None:
        params["remove"] = remove
    if defaultLanguage is not None:
        params["defaultLanguage"] = defaultLanguage
    if previewLanguage is not None:
        params["previewLanguage"] = previewLanguage
    return _call("set_localization", params)


@mcp.tool()
def remove_language(language: str) -> str:
    """Delete locale/<language>.json. When it was the default, the first remaining code is."""
    return _call("remove_language", {"language": language})


@mcp.tool()
def capture_viewport(path: str) -> str:
    """Save a PNG of the last drawn 3D view. No panels and no gizmos.

    path is a .png, absolute or project-relative. Call it after the edits have returned,
    so the editor has drawn that frame. The editor viewport is OpenGL.
    """
    return _call("capture_viewport", {"path": path})


@mcp.tool()
def delete_asset(id: str) -> str:
    """Remove a mesh, texture, audio clip, prefab or material from the project library. No dialog.

    Same as Asset Library → Delete. The id stays out of project.json. Cooked files
    under Content/ and the archived source are kept.

    A mesh is removed only when nothing uses it; the open scene's own copy of it goes
    too (unassigned: save the scene so its file stops listing it). When a node of the
    open scene draws it or has it as the mesh of a component (a collider, particles, a
    swarm, a destructible, mesh instances, virtual geometry), or a prefab's file names
    it, the answer is mesh_in_use with usedBy: {"nodes": [paths], "prefabs": [ids]},
    each key only when it has entries. A model imported in pieces is in use when one of
    its pieces is. Free it first: give the nodes another mesh or delete them, edit_prefab
    on the prefabs.

    A material is removed only when nothing uses it; the open scene's own copy of it
    goes too (sceneCopyRemoved: save the scene so its file stops listing it). When a
    node of the open scene, a library mesh or a prefab names it, the answer is
    material_in_use with usedBy: {"nodes": [paths], "meshes": [ids], "prefabs": [ids]},
    each key only when it has entries. Free it first: assign_mesh_material on the nodes,
    delete_asset on the meshes, edit_prefab on the prefabs. A node inside a linked prefab
    instance is freed in its prefab. A material that only game code asks for by id, or
    that only another scene uses, counts as unused; that scene keeps its own copy.
    When the open scene's copy goes, the editor's undo history starts again.

    A node that cannot be written stops the search: scene_not_readable, with node, its
    path. A mesh object with no mesh is one, and the scene cannot be saved with it
    either: give it a mesh (assign_mesh_material) or delete it (delete_node), then ask again.

    Errors: asset_not_found, asset_not_deletable (not one of the kinds above), mesh_in_use,
    material_in_use, scene_not_readable, prefab_edit_active (a prefab is open for editing).
    """
    return _call("delete_asset", {"id": id})


@mcp.tool()
def reimport_asset(
    id: str,
    scale: float | None = None,
    restoreMaterials: bool | float | None = None,
    vertexColors: bool | None = None,
) -> str:
    """Recook a mesh or texture from its archived source. No dialog.

    Same as Asset Library → Reimport. The source file must still be in the project.
    scale (1e-6..1000) applies only to a mesh: it is stored and baked, and the
    automatic >1000 fit is not used. Omit scale to rebake the stored import scale.
    A centimeter FBX usually wants 0.01. Textures reject scale. A material that
    already exists keeps its shader, color, metallic, roughness, cutout, and
    doubleSided, and refreshes albedo and normal. restoreMaterials true writes
    the cooked shading back onto those materials. A material that does not exist
    yet is created from the file. Refuses while prefab edit is open.

    vertexColors applies only to a mesh: false cooks it without the vertex colours of
    its file, true with them, and the choice is stored for later reimports. Omit it to
    keep what the mesh has stored. The reply of a mesh has vertexColors. A value that
    is not a bool, and any value for a texture or audio, is vertex_colors_invalid.

    A mesh with a virtualized form (set_mesh_virtual) has it cooked again from the
    reimported mesh. The reply of a mesh has virtual: whether it has one after. When
    that cook fails (the new mesh has a skin, or the file cannot be written) the
    reimport still succeeds, virtualError says why, the old clusters are removed and
    the mesh is drawn whole (virtual false) until set_mesh_virtual cooks it again.
    """
    params: dict[str, Any] = {"id": id}
    if scale is not None:
        params["scale"] = scale
    if restoreMaterials is not None:
        params["restoreMaterials"] = restoreMaterials
    if vertexColors is not None:
        params["vertexColors"] = vertexColors
    return _call("reimport_asset", params, timeout=IMPORT_CALL_TIMEOUT_S)


@mcp.tool()
def list_prefabs() -> str:
    """List prefab assets from the project library."""
    return _call("list_prefabs")


@mcp.tool()
def list_meshes() -> str:
    """List mesh assets from the project library."""
    return _call("list_meshes")


@mcp.tool()
def list_materials() -> str:
    """List material assets from the project library."""
    return _call("list_materials")


@mcp.tool()
def list_clips() -> str:
    """List audio clips under Content/audio (*.wav) as clip ids (audio/<file>)."""
    return _call("list_clips")


@mcp.tool()
def instantiate_prefab(
    prefabId: str,
    parent: str = "",
    position: list[float] | None = None,
    linked: bool | None = None,
) -> str:
    """Instantiate a world (or UI) prefab from the project library. UI prefabs require an open UI document.

    linked=true makes the instance stay linked to the prefab (world prefabs only, else prefab_is_ui):
    the scene keeps it as the prefab's id, its name, its place and what is changed in it afterwards,
    so editing the prefab changes every linked instance in every scene. Left out, the instance is a
    copy that never changes again. A value that is not a bool is bad_linked.
    """
    params: dict[str, Any] = {"prefabId": prefabId}
    if parent:
        params["parent"] = parent
    if position is not None:
        params["position"] = position
    if linked is not None:
        params["linked"] = linked
    return _call("instantiate_prefab", params)


@mcp.tool()
def set_prefab_link(
    name: str,
    prefabId: str | None = None,
    unlink: bool | None = None,
    revert: bool | None = None,
) -> str:
    """Link a scene node to a prefab, unlink it, or give it back to its prefab. One action a call.

    name is a path or a unique bare name. With no action the call only reads the link.
    prefabId links the node to that world prefab: what the node holds that the prefab does not
    becomes its own changes (prefab_not_found, prefab_is_ui). An instance that was never built,
    because its prefab was not in the project, is built from that prefab with the changes it
    held (prefab_build_failed when it cannot be).
    unlink=true keeps the node as it is, as a copy that no longer follows the prefab; an
    instance that was never built stays empty and the changes it held are dropped.
    revert=true drops what was changed in the instance and builds it again as the prefab is; it
    keeps its name, place and whether it is active (not_linked for a node with no link,
    prefab_not_found when the prefab is gone). The node is a new one after a revert.
    More than one action is one_action. The reply has prefab (the id, "" for none), linked and
    overrides, the count of changes the instance holds.
    """
    params: dict[str, Any] = {"name": name}
    if prefabId is not None:
        params["prefabId"] = prefabId
    if unlink is not None:
        params["unlink"] = unlink
    if revert is not None:
        params["revert"] = revert
    return _call("set_prefab_link", params)


@mcp.tool()
def save_as_prefab(name: str = "", prefabId: str = "") -> str:
    """Save a scene node as a world prefab (select a node or pass name/path).

    Omit prefabId to create a new library id. If that id already exists, the new file uses a _2 suffix.
    Pass prefabId to overwrite that library prefab's file and keep the id: the linked instances of
    that prefab in the open scene are built again from the new file, each keeping its own changes,
    and a node linked to it that the prefab is saved from holds no change afterwards.
    """
    params: dict[str, Any] = {}
    if name:
        params["name"] = name
    if prefabId:
        params["prefabId"] = prefabId
    return _call("save_as_prefab", params)


@mcp.tool()
def ui_new() -> str:
    """Create a new unsaved UI document in the Editor (replaces any open UI doc)."""
    return _call("ui_new")


@mcp.tool()
def ui_open(path: str) -> str:
    """Open a UI JSON document by path (absolute or Content-relative). Requires Editor; no file dialog."""
    return _call("ui_open", {"path": path})


@mcp.tool()
def ui_save(path: str = "") -> str:
    """Save the open UI document. path optional if already saved; otherwise path is required."""
    params: dict[str, Any] = {}
    if path:
        params["path"] = path
    return _call("ui_save", params)


@mcp.tool()
def ui_list_widgets() -> str:
    """List widgets in the open UI document. Errors with ui_document_required if none open."""
    return _call("ui_list_widgets")


@mcp.tool()
def ui_create(
    kind: str,
    parentId: str = "",
    id: str = "",
    x: float | None = None,
    y: float | None = None,
    w: float | None = None,
    h: float | None = None,
    text: str | None = None,
    textKey: str | None = None,
    video: str | None = None,
    loop: bool | None = None,
    autoplay: bool | None = None,
    volume: float | None = None,
    muted: bool | None = None,
    fit: str | None = None,
    anchor: str | None = None,
    anchorMargin: list[float] | None = None,
    layout: str | None = None,
    layoutSpacing: float | None = None,
    layoutPadding: list[float] | None = None,
    layoutAlign: str | None = None,
    layoutColumns: int | None = None,
    layoutFit: bool | None = None,
) -> str:
    """Create a UI widget. kind: sprite|button|toggle|slider|label|scrollview|input|puppet (a 2D character from a .mhpuppet: give it "puppet", the file, and optionally "expression")|video|group (draws nothing and is never picked: it holds other widgets and lays them out). UI document must be open.

    anchor, anchorMargin and the layout fields are those of ui_set: a group made with
    layout="column" arranges the widgets created under it (parentId) as they come.

    kind=video plays a .mpg (video, a path from the project folder; a document is not saved
    without one). loop (default off), autoplay (default on), volume 0..1, muted, and fit:
    stretch, contain (default: whole, in the middle) or cover (fills it, cutting what sticks
    out). These six belong to video widgets (else video_fields_video_only); bad values are
    bad_video, bad_loop, bad_autoplay, bad_volume, bad_muted, bad_fit. The editor's preview
    plays it without sound.

    textKey (labels only, else text_key_label_only) is a key into the language files: the
    label shows that key's text in the current language, and text when no language has it.
    A malformed key is bad_locale_key.
    """
    params: dict[str, Any] = {"kind": kind}
    if parentId:
        params["parentId"] = parentId
    if id:
        params["id"] = id
    if x is not None:
        params["x"] = x
    if y is not None:
        params["y"] = y
    if w is not None:
        params["w"] = w
    if h is not None:
        params["h"] = h
    if text is not None:
        params["text"] = text
    if textKey is not None:
        params["textKey"] = textKey
    for key, val in (
        ("video", video),
        ("loop", loop),
        ("autoplay", autoplay),
        ("volume", volume),
        ("muted", muted),
        ("fit", fit),
        ("anchor", anchor),
        ("anchorMargin", anchorMargin),
        ("layout", layout),
        ("layoutSpacing", layoutSpacing),
        ("layoutPadding", layoutPadding),
        ("layoutAlign", layoutAlign),
        ("layoutColumns", layoutColumns),
        ("layoutFit", layoutFit),
    ):
        if val is not None:
            params[key] = val
    return _call("ui_create", params)


@mcp.tool()
def ui_set(
    id: str,
    x: float | None = None,
    y: float | None = None,
    w: float | None = None,
    h: float | None = None,
    text: str | None = None,
    visible: bool | None = None,
    enabled: bool | None = None,
    alpha: float | None = None,
    depth: int | None = None,
    atlas: str | None = None,
    sprite: str | None = None,
    font: str | None = None,
    fontSize: float | None = None,
    align: str | None = None,
    color: list[float] | None = None,
    placeholder: str | None = None,
    value: bool | None = None,
    sliderValue: float | None = None,
    parentId: str | None = None,
    raycastTarget: bool | None = None,
    anchor: str | None = None,
    anchorOffsetX: float | None = None,
    anchorOffsetY: float | None = None,
    anchorOffset: list[float] | None = None,
    spriteType: str | None = None,
    fillAmount: float | None = None,
    fillDirection: str | None = None,
    fillInvert: bool | None = None,
    normalColor: list[float] | None = None,
    hoverColor: list[float] | None = None,
    pressedColor: list[float] | None = None,
    disabledColor: list[float] | None = None,
    hoverSprite: str | None = None,
    pressedSprite: str | None = None,
    disabledSprite: str | None = None,
    onClick: str | None = None,
    offColor: list[float] | None = None,
    onColor: list[float] | None = None,
    onSprite: str | None = None,
    offSprite: str | None = None,
    group: str | None = None,
    onChanged: str | None = None,
    trackColor: list[float] | None = None,
    fillColor: list[float] | None = None,
    effect: str | None = None,
    effectColor: list[float] | None = None,
    effectDistance: float | None = None,
    maxWidth: float | None = None,
    characterLimit: int | None = None,
    onSubmit: str | None = None,
    scrollMovement: str | None = None,
    movement: str | None = None,
    scrollContent: list[str] | None = None,
    content: list[str] | None = None,
    restrictWithin: bool | None = None,
    tooltip: str | None = None,
    textKey: str | None = None,
    placeholderKey: str | None = None,
    tooltipKey: str | None = None,
    tweens: list[dict[str, Any]] | None = None,
    uiFx: list | None = None,
    uiFxColor: list[float] | None = None,
    video: str | None = None,
    loop: bool | None = None,
    autoplay: bool | None = None,
    volume: float | None = None,
    muted: bool | None = None,
    fit: str | None = None,
    anchorMargin: list[float] | None = None,
    layout: str | None = None,
    layoutSpacing: float | None = None,
    layoutPadding: list[float] | None = None,
    layoutAlign: str | None = None,
    layoutColumns: int | None = None,
    layoutFit: bool | None = None,
) -> str:
    """Set UI widget props (anchors, layout, button states/onClick, scroll, tweens, color effects).

    anchor snaps the widget to its parent, or to the canvas when it has none: none, center,
    left, right, top, bottom, tl, tr, bl, br, fill (the parent's size), stretchTop and
    stretchBottom (as wide as the parent, held to that side), stretchLeft and stretchRight
    (as tall). anchorOffset moves it from there. anchorMargin = [left, bottom, right, top]
    is what fill and the stretch anchors leave free at each side. Another value is bad_anchor,
    bad_anchor_margin.

    layout makes the widget arrange its children: none, row (from the left), column (from
    the top) or grid (rows of layoutColumns cells, each as large as the largest child). It
    places the visible children that have no anchor, in their order in the document, and
    places them again when one is added, hidden or resized. layoutSpacing is the gap between
    them, layoutPadding = [left, bottom, right, top] the room at the edges, layoutAlign
    (start, center, end, stretch) where a child goes across the row or column or in its cell,
    layoutFit makes the widget take the size its children need. Errors: bad_layout,
    bad_layout_align, bad_layout_spacing, bad_layout_padding, bad_layout_columns (1 to 64),
    bad_layout_fit. All are checked before anything changes.

    A video widget takes video, loop, autoplay, volume (0..1), muted and fit
    (stretch|contain|cover), as in ui_create; on another type they are
    video_fields_video_only, and a bad value changes nothing.

    uiFx replaces up to three color effects. Each item is {name, amount, speed}.
    Names: none, fade, hue, hit, negative, greyscale, posterize, flicker, contrast,
    alphaCutoff, alphaRound, changeColor. An empty list clears them. A name outside
    that set, including outline or glow, is bad_ui_fx and the widget does not change.
    uiFxColor is the shared tint [r, g, b]. Omit it to keep the current tint.
    A bad tint is bad_ui_fx_color. UI document must be open.

    textKey (label), placeholderKey (input) and tooltipKey (any widget) are keys into the
    project's language files (get_localization): the widget shows that key's text in the
    current language and follows a language switch; text, placeholder and tooltip show when
    no language has the key. "" clears a key. A malformed key is bad_locale_key, textKey on
    another type text_key_label_only, placeholderKey placeholder_key_input_only; all three are
    checked before anything changes.
    """
    params: dict[str, Any] = {"id": id}
    for key, val in (
        ("x", x),
        ("y", y),
        ("w", w),
        ("h", h),
        ("text", text),
        ("visible", visible),
        ("enabled", enabled),
        ("alpha", alpha),
        ("depth", depth),
        ("atlas", atlas),
        ("sprite", sprite),
        ("font", font),
        ("fontSize", fontSize),
        ("align", align),
        ("color", color),
        ("placeholder", placeholder),
        ("value", value),
        ("sliderValue", sliderValue),
        ("parentId", parentId),
        ("raycastTarget", raycastTarget),
        ("anchor", anchor),
        ("anchorOffsetX", anchorOffsetX),
        ("anchorOffsetY", anchorOffsetY),
        ("anchorOffset", anchorOffset),
        ("spriteType", spriteType),
        ("fillAmount", fillAmount),
        ("fillDirection", fillDirection),
        ("fillInvert", fillInvert),
        ("normalColor", normalColor),
        ("hoverColor", hoverColor),
        ("pressedColor", pressedColor),
        ("disabledColor", disabledColor),
        ("hoverSprite", hoverSprite),
        ("pressedSprite", pressedSprite),
        ("disabledSprite", disabledSprite),
        ("onClick", onClick),
        ("offColor", offColor),
        ("onColor", onColor),
        ("onSprite", onSprite),
        ("offSprite", offSprite),
        ("group", group),
        ("onChanged", onChanged),
        ("trackColor", trackColor),
        ("fillColor", fillColor),
        ("effect", effect),
        ("effectColor", effectColor),
        ("effectDistance", effectDistance),
        ("maxWidth", maxWidth),
        ("characterLimit", characterLimit),
        ("onSubmit", onSubmit),
        ("scrollMovement", scrollMovement),
        ("movement", movement),
        ("scrollContent", scrollContent),
        ("content", content),
        ("restrictWithin", restrictWithin),
        ("tooltip", tooltip),
        ("textKey", textKey),
        ("placeholderKey", placeholderKey),
        ("tooltipKey", tooltipKey),
        ("tweens", tweens),
        ("uiFx", uiFx),
        ("uiFxColor", uiFxColor),
        ("video", video),
        ("loop", loop),
        ("autoplay", autoplay),
        ("volume", volume),
        ("muted", muted),
        ("fit", fit),
        ("anchorMargin", anchorMargin),
        ("layout", layout),
        ("layoutSpacing", layoutSpacing),
        ("layoutPadding", layoutPadding),
        ("layoutAlign", layoutAlign),
        ("layoutColumns", layoutColumns),
        ("layoutFit", layoutFit),
    ):
        if val is not None:
            params[key] = val
    return _call("ui_set", params)


@mcp.tool()
def ui_set_doc(
    name: str | None = None,
    referenceHeight: int | None = None,
    modal: bool | None = None,
    clipping: bool | None = None,
    dragThreshold: float | None = None,
    tooltipDelay: float | None = None,
    tooltipAtlas: str | None = None,
    tooltipSprite: str | None = None,
) -> str:
    """Set open UI document settings (name, referenceHeight, modal, clipping, dragThreshold, tooltipDelay,
    tooltipAtlas and tooltipSprite: the box behind the hover tip, a sprite of one of the document's
    atlases, sliced and tinted dark; both empty, the tip is text alone)."""
    params: dict[str, Any] = {}
    for key, val in (
        ("name", name),
        ("referenceHeight", referenceHeight),
        ("modal", modal),
        ("clipping", clipping),
        ("dragThreshold", dragThreshold),
        ("tooltipDelay", tooltipDelay),
        ("tooltipAtlas", tooltipAtlas),
        ("tooltipSprite", tooltipSprite),
    ):
        if val is not None:
            params[key] = val
    return _call("ui_set_doc", params)


@mcp.tool()
def set_sprite(
    name: str,
    textureFile: str | None = None,
    color: list[float] | None = None,
    size: float | None = None,
    billboard: bool | None = None,
    shading: str = "",
    flipX: bool | None = None,
    flipY: bool | None = None,
    columns: int | None = None,
    rows: int | None = None,
    startFrame: int | None = None,
    frameCount: int | None = None,
    fps: float | None = None,
    loop: bool | None = None,
    playing: bool | None = None,
    frame: int | None = None,
    sortingOrder: int | None = None,
    ySort: bool | None = None,
    clips: list | None = None,
    clip: str | None = None,
    pixelsPerUnit: float | None = None,
    crisp: bool | None = None,
    spriteFx: list | None = None,
    fxColor: list[float] | None = None,
    pivot: list[float] | None = None,
) -> str:
    """Set Sprite Inspector fields (texture/color/size/billboard/shading/flip/pivot/sheet/order/clips/effects).

    sortingOrder: higher draws in front of other ordered sprites. 0 with ySort off keeps camera distance.
    ySort: inside the same order, a higher world Y draws behind.
    pivot [x, y]: the point of the picture that is at the node, as a share of its width and height from its
    bottom-left corner. [0.5, 0.5] is its middle (the default), [0.5, 0] the middle of its bottom edge (a
    character's feet). Flipped, the sprite turns over about it. A bad one is bad_pivot.
    clips: replaces named frame ranges. Each item is {name, startFrame, frameCount, fps?, loop?, events?}.
    A clip plays at the sprite's fps and loop unless it gives its own (fps above 0, loop true or false).
    events is a list of {frame, message}, at most 16: when the clip comes to that frame, counted from its
    first (0), the node's bus gets the message with "clip" and "frame" (node->local().subscribe in a
    behaviour). What plays once also publishes "spriteFinished" when it stops on its last frame.
    An empty list clears them. A bad list is bad_clips and the sprite does not change.
    clip: plays that named range. An unknown name is bad_clip and the sprite does not change.
    An empty clip clears the active name and leaves the live range.
    pixelsPerUnit sizes the sprite from the texture. 0 keeps Size.
    crisp samples the nearest pixel. The UI atlas stays linear.
    A non-number pixelsPerUnit is bad_pixels_per_unit. A non-bool crisp is bad_crisp.
    Those errors change nothing.
    spriteFx replaces up to three effects. Each item is {name, amount, speed}.
    amount and speed default to 1. An empty list clears them.
    A bad list or an unknown name is bad_sprite_fx and the sprite does not change.
    fxColor is the shared effect color. A bad color is bad_fx_color and the sprite does not change.
    """
    params: dict[str, Any] = {"name": name}
    for key, val in (
        ("textureFile", textureFile),
        ("color", color),
        ("size", size),
        ("billboard", billboard),
        ("shading", shading or None),
        ("flipX", flipX),
        ("flipY", flipY),
        ("columns", columns),
        ("rows", rows),
        ("startFrame", startFrame),
        ("frameCount", frameCount),
        ("fps", fps),
        ("loop", loop),
        ("playing", playing),
        ("frame", frame),
        ("sortingOrder", sortingOrder),
        ("ySort", ySort),
        ("clips", clips),
        ("clip", clip),
        ("pixelsPerUnit", pixelsPerUnit),
        ("crisp", crisp),
        ("spriteFx", spriteFx),
        ("fxColor", fxColor),
        ("pivot", pivot),
    ):
        if val is not None:
            params[key] = val
    return _call("set_sprite", params)


@mcp.tool()
def set_tilemap(
    name: str,
    textureFile: str | None = None,
    columns: int | None = None,
    rows: int | None = None,
    tileSize: float | None = None,
    width: int | None = None,
    height: int | None = None,
    sortingOrder: int | None = None,
    cells: list[int] | None = None,
    crisp: bool | None = None,
    fill: list[list[int]] | None = None,
    setTiles: list[list[int]] | None = None,
    read: list[int] | None = None,
    terrains: list[dict[str, Any]] | None = None,
    paintTerrain: list[dict[str, Any]] | None = None,
    retile: bool | None = None,
    animations: list[dict[str, Any]] | None = None,
    collision: str | None = None,
    solid: list[int] | None = None,
    oneWay: list[int] | None = None,
    collisionDepth: float | None = None,
    layers: int | None = None,
    layer: int | None = None,
    layerName: str | None = None,
    layerVisible: bool | None = None,
    slopes: list[dict[str, Any]] | None = None,
) -> str:
    """Set a tilemap. Cell (0, 0) is the bottom-left corner. -1 is empty. Tile 0 is the top-left of the sheet.

    name is a path or a unique bare name. Omitted fields stay unchanged. A call that is refused changes nothing.
    width and height resize first and keep the overlapping corner. Each edge clamps to 1..1024,
    and the cell count clamps to 262144 by shrinking height, then width.
    cells is a flat row-major list, y = 0 is the bottom row. It must match the resulting width * height
    or the call is bad_cells. sortingOrder is an integer, or bad_sorting_order.
    crisp samples the nearest pixel (a non-bool is bad_crisp). The UI atlas stays linear.

    layers is how many layers the map has, 1 to 8 (bad_layers): each a grid of its own drawn over the one
    before, all of the same sheet; more adds empty ones over those there are, fewer drops the upper ones.
    layer (0 by default, the bottom one; bad_layer for one the map does not have) is the layer that cells,
    fill, setTiles, paintTerrain and read of this call are of. A cell is solid when the tile of any of its
    layers is. The reply has "layers".
    layerName names that layer (64 bytes at most, bad_layer_name; nothing in the engine goes by it) and
    layerVisible false leaves it undrawn, in the editor and in the game (bad_layer_visible): its tiles stop
    what they stop all the same, so a layer of solid tiles that is not drawn is the collision drawn by hand.
    The reply has "layerInfo", a {"name", "visible"} for each layer from the bottom one.
    A tile may be laid another way in its cell: add 268435456 to its number to turn it over from left to
    right, 536870912 from top to bottom, and 1073741824 across its diagonal (the diagonal first, as Tiled
    has them): a quarter turn clockwise is the tile + 1342177280, a half turn + 805306368, a quarter turn the
    other way + 1610612736. solid, oneWay, terrains and animations name a tile by its number alone.

    Part of the map, applied in this order after the size and cells:
    fill = [[x, y, width, height, tile], ...] sets the cells of each rectangle that are inside the map (bad_fill).
    setTiles = [[x, y, tile], ...] sets single cells; one outside the map is bad_set_tiles.
    paintTerrain = [{"terrain": name, "rect": [x, y, width, height]} or {"terrain": name, "cells": [[x, y], ...]}]
    paints with a terrain, and each cell and those round it take the tile their neighbours call for;
    "terrain": "" empties the cells and joins what is round them (bad_paint_terrain, unknown_terrain).
    retile = true works out again the tile of every cell that is of a terrain, after cells set whole.
    read = [x, y, width, height] gives back that rectangle's tiles as "tiles", rows from the bottom up,
    with "read" the rectangle as cut to the map; more than 4096 cells or none is bad_read.

    terrains = [{"name", "firstTile", "tiles": 16 or 47}] replaces the sets of tiles that join by themselves
    (32 at most, bad_terrains). A set's tiles follow each other on the sheet from firstTile. With 16, the
    tile is firstTile + mask, the mask having 1 for a neighbour of the set above, 2 to the right, 4 below,
    8 to the left. With 47 the corners count too, in the order guide(topic="terrain-sprites-lines") gives.
    animations = [{"tile", "frames": [tile, ...], "fps"}] replaces the tiles that change by themselves
    (64 at most, 32 frames each, fps over 0 and 6 when left out; bad_animations). The cell keeps its tile.

    collision is "none" or "solid" (bad_collision). With "solid" the tiles listed in solid stop bodies and
    characters, or every tile when solid is empty; the tiles of oneWay are platforms, solid from above only
    (bad_solid, bad_one_way: lists of indices from 0 up). collisionDepth is how thick they are along z, 0 for
    one tile (bad_collision_depth). The scene keeps a Collider on the node for the solid tiles and one on a
    child "One way" for the platforms; set their layer and friction with set_collider. Do not put another
    collider or a character on the tilemap's node.
    slopes = [{"tile", "left", "right", "ceiling"}] replaces the tiles that are slopes (256 at most,
    bad_slopes): each is solid under a straight line from its left side to its right one, left and right
    being the line's heights there from 0 (the tile's bottom) to 1 (its top), 0 and 1 when left out; with
    "ceiling" true it is solid over the line. {"tile": 10, "left": 0, "right": 1} rises to the right,
    {"tile": 11, "left": 0, "right": 0.5} and {"tile": 12, "left": 0.5, "right": 1} are a rise over two
    tiles, and left equal to right is a slab. The heights are as the tile is on the sheet: a cell that
    lays it flipped or turned turns the slope with it. A slope tile is neither solid nor a platform. A
    tile twice, or a line that leaves nothing solid, is bad_slopes. The reply has "slopes".
    """
    params: dict[str, Any] = {"name": name}
    for key, val in (
        ("textureFile", textureFile),
        ("columns", columns),
        ("rows", rows),
        ("tileSize", tileSize),
        ("width", width),
        ("height", height),
        ("sortingOrder", sortingOrder),
        ("cells", cells),
        ("crisp", crisp),
        ("fill", fill),
        ("setTiles", setTiles),
        ("read", read),
        ("terrains", terrains),
        ("paintTerrain", paintTerrain),
        ("retile", retile),
        ("animations", animations),
        ("collision", collision),
        ("solid", solid),
        ("oneWay", oneWay),
        ("collisionDepth", collisionDepth),
        ("layers", layers),
        ("layer", layer),
        ("layerName", layerName),
        ("layerVisible", layerVisible),
        ("slopes", slopes),
    ):
        if val is not None:
            params[key] = val
    return _call("set_tilemap", params)


@mcp.tool()
def set_character(
    name: str,
    radius: float | None = None,
    height: float | None = None,
    maxSlope: float | None = None,
    layer: str | int | None = None,
    planar: bool | None = None,
) -> str:
    """Set CharacterController fields (radius, height, maxSlope degrees, layer name or index, planar).

    layer is a live project layer name, or the index of a live layer. Names come from Project Settings → Physics. An unknown name is bad_layer. get_physics_layers reads the layers and set_physics_layers edits them.
    planar moves the character in X and Y and keeps the node's Z. Gravity still pulls down.
    """
    params: dict[str, Any] = {"name": name}
    if radius is not None:
        params["radius"] = radius
    if height is not None:
        params["height"] = height
    if maxSlope is not None:
        params["maxSlope"] = maxSlope
    if layer is not None:
        params["layer"] = layer
    if planar is not None:
        params["planar"] = planar
    return _call("set_character", params)


@mcp.tool()
def set_material_property(
    name: str,
    property: str,
    color: list[float] | None = None,
    value: float | None = None,
    index: int = 0,
    instance: bool = True,
    ensure_instance: bool = True,
) -> str:
    """Set a named property on one GameObject material.

    Default instance=True forks a per-node copy so a flash does not change the
    catalog. That copy is not saved: the result has persisted false. Pass
    instance=False to edit the shared catalog material. That result has
    persisted true, project.json is updated, and the scene file changes on the
    next scene save.

    Properties: albedoColor, _BaseColor, _Color, color, emissive, _EmissionColor,
    emissiveIntensity, metallic, roughness, transparent (0 off, 0.5 and above on),
    opacity, _Opacity, cutout, alphaCutoff, doubleSided. cutout and doubleSided
    are on at 0.5 and above. cutout also switches the shader to match, and the
    reply includes shader. alphaCutoff is clamped to 0..1 and is the discard
    threshold for the cutout shader and the projected shadow. The default is 0.5.
    lineWidth, clamped to 0..4, is a Toon material's share of the Soft toon ink line: 1
    the scene's line (times the Cel), 0 none, 2 twice it; set it with instance=False so it
    is saved.
    faceShade (alias face) and faceFlat, clamped to 0..1, are a Toon material's face
    shade: how much of the surface is lit by a simple shape instead of its own normals
    (0 off), so a face keeps no shadow of its nose or cheeks, and whether that shape is
    a sphere round the face (0, one clean edge between light and shade) or a plane
    facing forward (1, one tone). Set them with instance=False so they are saved. The
    shape comes from the mesh, the head bone's vertices when it has a skeleton, and a
    face cut into several meshes on one head (each parented to its own node under the
    head, an eyes mesh and a mouth mesh for example) shares one shape, so the parts meet in one
    tone. From faceShade 0.5 (times the mask's red, with a mask) the face casts into the
    shadow maps pushed 4 cm back along the light, so its nose, brow and cheeks do not shade
    it while its chin still shades the neck and it still shades the ground; hair and other
    objects shade it as before. With a mask only the masked part is pushed for the sun and
    spots, on OpenGL, Vulkan and WebGPU; under a point light the whole range is.
    An unknown name is unknown_property.
    Use assign_mesh_material to swap catalog ids. For a library material that
    several nodes share, use set_library_material.
    """
    params: dict[str, Any] = {
        "name": name,
        "property": property,
        "index": index,
        "instance": instance,
        "ensure_instance": ensure_instance,
    }
    if color is not None:
        params["color"] = color
    if value is not None:
        params["value"] = value
    return _call("set_material_property", params)


@mcp.tool()
def get_material_property(
    name: str,
    property: str,
    index: int = 0,
    instance: bool = True,
) -> str:
    """Get named MatProp from GameObject material (instance slot via material() when instance=True, else sharedMaterial())."""
    return _call(
        "get_material_property",
        {"name": name, "property": property, "index": index, "instance": instance},
    )


@mcp.tool()
def using_material_instance(
    name: str,
    index: int = 0,
    ensure_instance: bool = False,
) -> str:
    """Report whether GameObject slot uses a per-GO material instance; optionally ensure_instance first."""
    return _call(
        "using_material_instance",
        {"name": name, "index": index, "ensure_instance": ensure_instance},
    )




@mcp.tool()
def ui_delete(id: str = "") -> str:
    """Delete a widget in the open UI document by id (or current UI selection if id empty)."""
    params: dict[str, Any] = {}
    if id:
        params["id"] = id
    return _call("ui_delete", params)


@mcp.tool()
def ui_select(id: str = "") -> str:
    """Select a UI widget by id in the open document. Empty id clears UI selection."""
    return _call("ui_select", {"id": id})


@mcp.tool()
def ui_get(id: str = "") -> str:
    """Get one UI widget (by id, or current UI selection if id empty)."""
    params: dict[str, Any] = {}
    if id:
        params["id"] = id
    return _call("ui_get", params)


@mcp.tool()
def ui_list_atlases() -> str:
    """List atlases and sprite regions in the open UI document."""
    return _call("ui_list_atlases")


@mcp.tool()
def ui_atlas_set(atlas: str, image: str | None = None, newId: str | None = None) -> str:
    """Set atlas image path and/or rename atlas id in the open UI document."""
    params: dict[str, Any] = {"atlas": atlas}
    if image is not None:
        params["image"] = image
    if newId is not None:
        params["newId"] = newId
    return _call("ui_atlas_set", params)


@mcp.tool()
def ui_atlas_set_sprite(
    atlas: str,
    sprite: str,
    x: int | None = None,
    y: int | None = None,
    w: int | None = None,
    h: int | None = None,
    rect: list[int] | None = None,
    border: list[int] | None = None,
    borderL: int | None = None,
    borderR: int | None = None,
    borderT: int | None = None,
    borderB: int | None = None,
    newName: str | None = None,
) -> str:
    """Add or edit an atlas sprite region (x,y,w,h + optional borders). Creates sprite if missing."""
    params: dict[str, Any] = {"atlas": atlas, "sprite": sprite}
    for key, val in (
        ("x", x),
        ("y", y),
        ("w", w),
        ("h", h),
        ("rect", rect),
        ("border", border),
        ("borderL", borderL),
        ("borderR", borderR),
        ("borderT", borderT),
        ("borderB", borderB),
        ("newName", newName),
    ):
        if val is not None:
            params[key] = val
    return _call("ui_atlas_set_sprite", params)


@mcp.tool()
def ui_atlas_delete_sprite(atlas: str, sprite: str) -> str:
    """Delete a sprite region from an atlas (widget refs left dangling, same as Editor panel)."""
    return _call("ui_atlas_delete_sprite", {"atlas": atlas, "sprite": sprite})


@mcp.tool()
def save_ui_prefab(id: str = "") -> str:
    """Save selected (or id) UI widget subtree as a UI prefab (Document.kind=ui). Needs scene or UI doc path."""
    params: dict[str, Any] = {}
    if id:
        params["id"] = id
    return _call("save_ui_prefab", params)


@mcp.tool()
def set_active(name: str, active: bool) -> str:
    """Turn a non-root scene node on or off (path preferred), as the inspector's Active box. Off, it and
    everything under it are out of the world: not drawn, not updated, no physics. The scene keeps it, so it
    can be turned on again. Returns active and activeInHierarchy (off when a node above it is off).
    """
    return _call("set_active", {"name": name, "active": active})


@mcp.tool()
def rename_node(name: str, newName: str) -> str:
    """Rename a non-root scene node (path preferred)."""
    return _call("rename_node", {"name": name, "newName": newName})


@mcp.tool()
def reparent_node(name: str, parent: str) -> str:
    """Reparent a non-root node under parent (paths preferred). Preserves world pose."""
    return _call("reparent_node", {"name": name, "parent": parent})


@mcp.tool()
def duplicate_node(name: str) -> str:
    """Duplicate a non-root node under the same parent (exportNode + instantiatePrefab)."""
    return _call("duplicate_node", {"name": name})


@mcp.tool()
def get_node(name: str) -> str:
    """Get one node with transform + meshId/materialId/clip/textureFile when present."""
    return _call("get_node", {"name": name})


@mcp.tool()
def load_scene(path: str, force: bool = False) -> str:
    """Load a world3d or world2d scene JSON under Content. Refuses dirty scene unless force=True."""
    return _call("load_scene", {"path": path, "force": force})


@mcp.tool()
def new_scene(name: str = "Untitled", force: bool = False, kind: str = "") -> str:
    """Create a new unsaved world scene. kind is "world3d" or "world2d". Empty is world3d.

    world3d is Camera+Sun. world2d is one orthographic camera (size 5) at (0, 0, 10).
    Refuses a dirty scene unless force=True.
    """
    params: dict[str, Any] = {"name": name, "force": force}
    if kind:
        params["kind"] = kind
    return _call("new_scene", params)


@mcp.tool()
def ui_create_atlas(width: int = 2048, height: int = 2048) -> str:
    """Create a blank UI atlas sheet in the open UI document (Create → UI → Atlas)."""
    return _call("ui_create_atlas", {"width": width, "height": height})



def main() -> None:
    mcp.run(transport="stdio")


if __name__ == "__main__":
    main()
