# Plan: virtualized geometry

Approved on 2026-12-22. A mesh of hundreds of thousands to millions of triangles is cut into
clusters with levels of detail, and each frame the GPU picks the clusters a view needs and
rasterizes them in compute into a visibility buffer, which a screen pass turns into the
G-buffer.

## Decisions

- Content: dense static scenery and rigid bodies that move. No skinned meshes.
- Renderers: the three, stage by stage, Vulkan first. One algorithm for all of them.
- Shadows in the first version: a coarse mesh kept with each virtual mesh goes into the shadow
  atlas that exists.
- Nothing is left out for good: streaming, occlusion by cluster, non-opaque materials and the
  style passes, and the browser are stages of this plan.

## What the engine imposes

- The compute layer has buffers only, eight a program, and 32-bit integer atomics (WebGPU's
  default limits). The visibility buffer is two buffers of `uint` a pixel: depth and identifier.
- With no 64-bit atomics the rasterizer runs twice: the first pass keeps the nearest depth with
  `atomicMax`, the second writes the identifier where the depth is the one kept.
- Compute runs before anything is drawn. The clusters are rasterized there, and a screen pass
  then writes albedo, normal and depth into the G-buffer, so lights, shadows, styles and fog see
  nothing new.
- A fragment shader that reads compute buffers exists on the three renderers (the liquid surface).
- WebGPU has no unbounded texture arrays: the resolve is one screen draw a material.
- meshoptimizer (MIT) is a new dependency, for cutting and simplifying. It is in the engine
  library with the other importers, and not in the web player.

## Stages

1. **Cook.** Clusters of up to 128 triangles, grouped, simplified with the group's border held,
   and cut again, up to the root, each with its error. A file of its own beside the `.mhmesh`,
   with a coarse mesh in it. An import option, off by default. Tests: no cracks between levels,
   and an error that never falls toward the root.
2. **Vulkan, the least that shows.** A node object, the choice of level by error on screen and
   the frustum test in compute, the two raster passes and the resolve into the G-buffer.
   Clusters that cross the near plane or have large triangles are drawn the usual way. A Bench
   case that compares the picture with the authored mesh and times it.
3. **OpenGL and desktop WebGPU.** Where there is no compute the mesh is drawn whole.
4. **Bodies that move, and shadows.** Motion vectors by instance for TAA; the coarse mesh in the
   shadow atlas, and for colliders and picking.
5. **Occlusion by cluster.** A depth pyramid of the last frame, in a buffer, in two phases.
6. **Materials and styles.** Alpha cutout, the ink line, highlight and dissolve.
7. **Streaming.** Pages of clusters loaded by where the camera is, read through `mh::files`.
8. **The browser.**
9. **Editor, MCP, guide, a sample scene and the documents.**

Each stage is handed over for a commit.

## Risks

- Speed is not measured. Two software passes may be slower than drawing the same clusters with
  the GPU's rasterizer when triangles are not tiny. Stage 2 ends with a measurement at 1080p;
  if software does not win, it is kept for small triangles only.
- The quality of the levels. A bad grouping shows as cracks or as a jump when the level changes.
- Size. Stages 5 and 7 are close to plans of their own.
- A bound buffer holds 128 MB by default on WebGPU, which limits the geometry without streaming.

## Progress

- Stage 1: done on 2026-12-22. `VirtualMesh.h`, `Engine/src/VirtualMesh.cpp`,
  `Engine/src/Import/VirtualMeshBuild.cpp`, the `.mhvmesh` file (`docs/mesh-format.md`),
  `set_mesh_virtual`, `import_asset(virtual)`, and the mesh inspector's checkbox.
  - Measured in Release: 1.28 million triangles cook in 2.4 s into 20 783 clusters on 15
    levels, 50 MB. The 603 static meshes of Showcase1 (1.69 million triangles) come down to
    58 704 at their roots.
  - Not checked: the editor's command and checkbox were compiled and not run.
  - Still open: the coarse levels of a faceted mesh take their normals from vertices of
    other faces; a model made of loose pieces that cross groups keeps more triangles at its
    root (6 483 of 45 936 in the worst case seen).
- Stage 2: done on 2026-12-22, on Vulkan. `VirtualGeometry` (node object, scene type
  `virtualGeometry`), `VirtualGeometryPass`, `virtual_clear` / `virtual_cull` /
  `virtual_raster`, `virtual_resolve.frag`, `virtual_hw.vert` / `.frag`,
  `VulkanVirtualGeometry`, Bench `T44`. A package keeps a mesh's `.mhvmesh` with it.
  - Where it left the plan: a triangle the near side cuts is cut in compute, and the
    rasterizer takes clusters by the size of their triangles on the screen (over 12 pixels
    a side) or when the near side cuts them, drawing them from the compute buffers with no
    vertex buffer, straight into the G-buffer.
  - Measured in Release at 1920 x 1080 on an RTX 3070 that other programs were using
    (GPU ms a frame, virtual against the same meshes drawn whole): eight balls of 327 680
    triangles from afar 0.97 against 1.74; of 1 310 720 triangles 1.07 against 6.07; the
    camera against a ball 1.09 against 0.68; between the two 1.09 against 0.95. The picture
    differs from the whole meshes by a mean of 0.2 to 0.34 of 255.
  - What that says of the risk named above: compute wins from afar and loses a little from
    near, where about half a millisecond is the fixed cost of the passes (two dispatches of
    16.7 million threads, most of which leave at once, the clear and the screen draws).
    With every cluster in compute the near view cost 8.2 ms: the split is needed.
  - Learned: a thread for a cluster (128 triangles in a row) cost 8.5 ms a pass where a
    thread for a triangle costs 0.2; a triangle that winds counter-clockwise in the view has
    a negative area in pixels on Vulkan; a new include of a fragment shader has to be in the
    SPIR-V rule's DEPENDS or its shader keeps the old layout.
  - Not checked: TAA and a render scale under 1, a style other than the default, a mesh
    with textures and a normal map (the bench's materials are plain colours), a scene file
    read by the Game, the web player's build with the two new sources, and a `.mhvmesh`
    read from a package by a running game.
  - For stage 3: the three programs already convert to WGSL; OpenGL and WebGPU need
    `virtualGeometryTarget`, `drawVirtualGeometry` and the two pipelines; the rasterizer's
    rules there (which way rows go, which side faces, the nearest depth) are parameters
    already.
- Stage 3: done on 2026-12-22. OpenGL (`OpenGLRenderSystem::drawVirtual`, the shaders
  `shaders/virtual_resolve.frag` and `virtual_hw.vert` / `.frag`) and desktop WebGPU
  (`WebGpuRenderSystem::drawVirtual`, `virtual_resolve_view.frag`, `virtual_hw_view.vert` /
  `.frag`). The shaders' work is in three bodies the renderers share, and
  `VirtualGeometryTarget::clip` is the matrix each renderer rasterizes its G-buffer with.
  - Where it left the plan: with no compute the node draws the mesh whole, not the coarse
    mesh of the file. OpenGL also needs a depth range of 0 to 1 (4.5 or `ARB_clip_control`).
  - Checked with Bench `T44` on the three renderers, Debug and Release, from afar, against
    a ball and between the two: a mean of 0.18 to 0.34 of 255 from the whole meshes, and
    the same count of pixels far apart with the rasterizer's part and without it.
  - Measured in Release, a whole frame in ms (the GPU shared, so the figures move): OpenGL
    2.2 against 2.4 from afar, 2.7 against 6.8 with 1.3 million triangles a ball, 2.7
    against 1.8 from near. WebGPU 1.9 against 1.5 to 1.7 from afar (some runs 3.6 to 4.6),
    2.2 against 5.4 with 1.3 million, 2.8 against 1.2 from near: its frame costs more on
    the CPU than its GPU time says, and where that goes was not looked into.
  - Not checked: what stage 2 lists, on these two renderers as well; OpenGL on a driver
    without clip control; WebGPU in the browser (stage 8).
- Stage 4: done on 2026-12-22, on the three renderers. Shadows: `Scene::virtualProxyMesh`,
  `RenderSystem::drawShadowCaster`, `MeshDrawInput::shadowOnly`, `VirtualGeometry::castShadows`.
  Motion: the histories in `VirtualGeometryTarget`, the last worlds in `VirtualGeometryPass`,
  `virtual_motion_body.glsl` and its shaders. The coarse form for a collider
  (`Collider::collisionMeshCoarse`, `Scene::colliderMesh`) and for the editor's picking. Bench
  `T45`. Every node of one mesh now shares one copy of its clusters (`Scene::virtualMeshData`).
  - Where it left the plan: the coarse form shaded the mesh under it (black spots on the lit
    side), so it casts pushed back along each light by twice what it stands out of the mesh,
    which the cook now measures and the file keeps (`proxyError`, in what was reserved).
    Setting it inside the surface along its normals was tried first and made the shadow a
    tenth smaller; the level's own error, tried before that, is several times too large.
  - Checked with `T45`, Debug and Release: the coarse form's shadow covers 97 to 98.5 % of
    the pixels the whole mesh's does, under a sun from the camera's side and from behind,
    and the picture is 0.17 to 0.27 of 255 from the whole meshes'. A ball sliding under
    temporal anti-aliasing is as near to the same ball as a mesh as when both stand
    (3 022 pixels far apart against 2 883 on Vulkan); with `MH_VIRTUAL_MOTION=0` it is 7 841
    and the check fails, on the three. The same with every cluster in compute and with every
    cluster by the rasterizer (`MH_VIRTUAL_SPLIT=0` and `1`). Vulkan's validation layer says
    nothing new.
  - Learned: the anti-aliasing here pulls a history colour back to the current block, so a
    moving ball with no vectors leaves almost no trail; what shows the vectors is the motion
    blur, which only streaks where they are. The Bench's box winds its faces inward and
    shades itself under a sun that casts.
  - Not checked: the shadow under a point or a spot light (the push is then along the line
    from the light to the caster's middle); the vectors against Vulkan's other history,
    two frames back, which the run without temporal anti-aliasing draws but whose picture
    says nothing of; a collider made of the coarse form in a running game, and the
    editor's picking (both compiled, and the scene file's keys tested); what the two
    motion draws and the casters cost; and what stages 2 and 3 list.
- Stage 5: done on 2026-12-22, on the three renderers, all of it in the pass and its compute
  programs (`virtual_pyramid.comp`, `virtual_pyramid.glsl`, the two phases of
  `virtual_cull.comp`, two more runs of `virtual_raster.comp`). Bench `T46`.
  - Where it left the plan: the pyramid is of what virtual geometry drew, not of the
    G-buffer: compute runs before anything is drawn and has buffers only. The first phase
    reads the pyramid the last frame's first phase left; no second one is made at the end
    of a frame.
  - What the first try showed: the clusters the rasterizer draws left holes in the pyramid,
    and a hole in a block empties every coarser level over it. A smooth part of a mesh keeps
    large triangles, so they are everywhere: behind a ball that hid sixteen others, 307
    clusters of some 2 100 were left out. Their triangles of a small box are now drawn in
    compute too, depths only, and 1 588 are left out.
  - Checked with `T46`, Debug and Release, on the three: the picture from behind the large
    ball and the picture of the frame the camera steps aside are those of the whole meshes
    (means of 0.12 and 0.33 of 255). With the second phase left out
    (`MH_VIRTUAL_OCCLUSION=2`) the second is 1.83 with 21 376 pixels far apart, and the check
    fails. The same with every cluster in compute and with every cluster by the rasterizer.
    `T44` and `T45` pass as before. Vulkan's validation layer says nothing new.
  - Measured in Release at 1920 x 1080 on an RTX 3070, Vulkan, GPU ms a frame, with it and
    without: `T46` 1.09 against 0.92 (1 588 clusters hidden); `T44` from afar 1.20 against
    1.03, and against a ball 1.50 against 1.15; `T46` with 80 balls behind 1.10 against 1.07
    (7 172 hidden), and with 320 balls 1.16 against 1.31 (18 108 hidden). It costs 0.1 to
    0.2 ms whatever is hidden (0.35 where the rasterizer has many clusters), and pays from
    about 7 000 hidden clusters on.
  - Learned: a thousand clusters cost about 0.02 ms to draw here, far less than one dispatch
    over the whole visible list (16.7 million threads that leave at once), so the second
    phase has a short list of its own; drawing the first phase's again for it lost 0.1 ms.
  - Not checked: a scene where what hides is itself moving; two views in one frame (the
    pyramid is then of the other view, which the second phase is there for); more clusters
    coming into sight in a frame than the second phase has places for, with no rasterizer
    to take them; and what stages 2 to 4 list.
- Stage 6: done on 2026-12-22, on the three renderers. `VirtualGeometry` has a mesh's
  dissolve, highlight and outline (and the scene file's keys for them); a material that cuts
  out does; the coarse form draws the Soft toon ink line. `virtual_overlay_body.glsl` and its
  shaders, `VulkanVirtualGeometry::drawOverlay` / `drawMask`,
  `OpenGLRenderSystem::drawVirtualOverlay`, `WebGpuRenderSystem::drawVirtualOverlay`. Bench
  `T47`.
  - Where it left the plan: nothing of this is drawn in compute. The rasterizer draws every
    cluster of an instance with one of the effects and of a material that cuts out, since
    compute reads no texture and the passes that come later draw the surface again; and the
    ink line is the coarse form's hull, not the clusters'.
  - Checked with `T47`, Debug and Release: on Vulkan and OpenGL each effect on the virtual
    ball is the mesh's (360 pixels far apart of 14 332 the cutout changes, 613 of 41 400 for
    the dissolve, 304 of 2 868 for the highlight, 62 of 825 for the outline). The ink line
    changes 4 248 pixels and is as many far apart from the mesh's: the same line by eye, a
    pixel off here and there. With no rasterizer (`MH_VIRTUAL_SPLIT=0`) the four fail.
    `T44` to `T46` pass as before, and Vulkan's validation layer says nothing new.
  - Found on the way: WebGPU draws a mesh's two sides, so through a cutout's holes the mesh
    shows its inside and the virtual ball does not (4 778 pixels of 14 351); its transparent
    pass did not run with nothing but virtual highlights to draw; a renderer in another
    module does not keep the style where `RenderSystem::visualStyle` reads it, so the scene
    asks itself; and on WebGPU a virtual material with no metallic or roughness map read 1
    for both under the Toon and Disney styles (the texture bound is white there), which
    `VirtualGeometryMaterial::shader` and a fourth row of the draw's block now set right.
  - Not checked: what the rasterizer costs for a large mesh while it has an effect; a
    cutout material's shadow from the coarse form (its texture coordinates are the coarse
    level's); the dissolve styles other than Edge; an effect on a node that moves; the ink
    line on a mesh whose coarse form is far from its outline; and what stages 2 to 5 list.
- Stage 7: done on 2026-12-22, on the three renderers, all of it in the cook, the file and
  the pass. `VirtualPage`, `clusterSource`, `openVirtualMesh`, `readVirtualPage`,
  `linkVirtualPages`, the `.mhvmesh` at version 2, `VirtualRangePool`,
  `VirtualGeometryPass::readWanted` / `bringPage` / `makeRoom`, the buffer of wanted pages in
  `virtual_cull.comp`, `Scene::setVirtualGeometryMemory`. Bench `T48`.
  - Where it left the plan: a page is a group of clusters, not a block of a fixed size, and
    what is asked for is what the GPU's cull says it would draw, not where the camera is.
    The record of every cluster stays in memory and on the GPU (80 bytes each); the pages
    are their vertices and links. A page has vertices of its own, which makes the file
    larger: the ball of 327 680 triangles has 371 909 vertices in its pages for the 163 842
    of the mesh, 21 MB where it was about 11.
  - Checked without a GPU (`EngineTests`): whatever pages are there, each with its parents,
    what a view takes is a closed surface, from three eyes and twelve sets taken at random;
    a page read from the file, and from a pack, is the one in memory.
  - Checked with `T48`, Debug and Release, on the three: from afar 0.68 MB of two balls of
    21 MB; from near the first, 5.87 MB after 161 pages read in 4 frames; then the second,
    with 128 pages of the first let go, 7.47 MB at most of 8. Each settled picture is the
    meshes' (0.02 to 0.17 of 255), and the first frame of each view is whole. `T44` to `T47`
    pass as before, with the same clusters drawn, and cost what they did. Vulkan's
    validation layer says nothing new.
  - Learned: a page that was just in use has to be kept by answers of the GPU, not by
    frames. An answer takes 3 or 4 frames on Vulkan and OpenGL and a dozen or more on
    WebGPU, where a rule in frames let go of nothing and the second ball stayed coarse. The
    second view settles in 8 frames on Vulkan and 75 on WebGPU.
  - Not checked: a mesh larger than the memory seen whole from near (it stays coarse where
    it does not fit, by the rule the tests check, with no picture of it); what reading on
    the frame's thread costs on a slow disk; many meshes (the list of pages that may go is
    made by looking at every page); a scene file loaded by the Game with a `.mhvmesh` in a
    pack (the pack's reading is tested, not the Game); the web player; and what stages 2
    to 6 list.
- Stage 8: done on 2026-12-22. The browser draws it with the code the desktop's WebGPU has:
  nothing of the renderer or of the pass had to change. What had to change was the scene's
  loader. `EngineTests` has two modes to make a test project without the editor
  (`MH_VIRTUAL_BALL`, `MH_VIRTUAL_COOK`).
  - What stopped it: the page died a few seconds in, out of memory. Not the GPU and not the
    pages: `loadNodeObject`, which read every kind of node object in one function, was
    661 664 bytes of WebAssembly with 30 259 locals in the web player (three times its size
    off the compiler, with what lets a function wait for the browser added), and Chrome's
    optimizing compiler took about 8 GB on it. Every development build of the web player had
    that peak at its start; with more objects in the scene the function was compiled a
    second time and the process went. Found with the page's own process watched from
    outside (4 to 7 GB a second), a crash dump that said out of memory, Chrome run with
    only that function optimized, and the player linked again with its functions' names.
  - The loader is now a function a kind, reached through a table of pointers so that
    neither compiler nor the optimizer that runs after it on the web player puts them back
    together. The largest function of a development player went to 185 KB and of an
    optimized one is 92 KB; the page holds at 250 to 330 MB.
  - Checked in Chrome 159 (headless, the machine's own NVIDIA adapter, a profile of its
    own), a development and an optimized build, with a scene of nine virtual balls (one with
    a highlight and an outline, one dissolving) and the same ball as a mesh, under a sun that
    casts: the same picture as the desktop's three renderers, and the same numbers as they
    give for the same scene file (from afar 94 clusters in compute, 58 by the rasterizer and
    9 pages; against a ball 188, 110, 1 hidden and 44 pages), at 120 frames a second. The
    optimized build ran 75 s at 240 to 290 MB. In the optimized build the `.mhvmesh` comes
    out of the page's pack.
  - Also checked on the way: the desktop Game loads that scene file on Vulkan, OpenGL and
    WebGPU (what stage 2 had left unchecked), and everything of stages 1 to 7 compiles with
    Emscripten's compiler.
  - Not checked: another browser than Chrome, a phone, a machine with less memory for the
    GPU than the pages' 128 MB, and what stages 2 to 7 list.
- Stage 9: done on 2026-12-22. The editor, MCP, the guide, a sample scene and the documents.
  - The engine: `Scene::forgetVirtualMesh`, for a tool that cooks or removes a mesh's
    `.mhvmesh` while a scene that draws it is open (the scene kept what it had read the first
    time, a file or none, and held the file open), with `VirtualGeometryPass::forgetMeshes`;
    and the pages' memory in the scene file (`virtualGeometryMemory`).
  - The editor: Virtual geometry in the create menu, its inspector (mesh, a material a part,
    pixel error, shadows, the three effects), Draw as virtual geometry on a mesh object whose
    mesh is virtualized and Draw as a mesh back, the pages' memory in Scene Settings, the
    view's numbers in the viewport, and Coarse form on a mesh collider.
  - MCP: `create_node` with `virtualGeometry`, `set_virtual_geometry`,
    `virtualGeometryMemory` of `set_scene_settings`, `virtualGeometry` of `get_scene_state`,
    `mesh` and `meshCoarse` of `set_collider`, and `virtual_remove_failed` of
    `set_mesh_virtual`. The guide's topic is `docs/guide/virtual-geometry.md`.
  - The sample: `Content/VirtualGeometry.json`, 259 nodes of one mesh of 81 920 triangles
    (21 million in the scene; the tests' ball at 6 passes, 2.9 MB and 5.7 MB cooked), with a
    mesh node of the same mesh, a node that turns, one with a highlight and an outline and
    one that dissolves, three cameras and the numbers on the HUD (`VirtualShow`).
  - Checked: `EngineTests` (Debug and Release) with the scene's new key and a mesh cooked
    again and removed under an open scene; `T44` to `T48` on the three renderers in Release;
    the sample in the desktop Game on Vulkan, OpenGL and WebGPU with the same numbers on
    the three (from the close camera 3 856 clusters in compute, 453 by the rasterizer, 459
    hidden, 24 of 159 pages in 0.7 MB); Build Game of the sample, the packaged game left
    running, and the package's content drawn by the Release player from the pack at
    1920 x 1080 on an RTX 3070: 437 frames a second from afar, 217 among the rocks.
  - Not checked: the editor's inspector, its menu, its buttons and every MCP command of this
    stage were compiled and not run; the sample was not built for the browser; the web
    player was not compiled with this stage's two engine functions.
  - Seen on the way: each node that casts is one draw a shadow cascade (1 030 shadow draws
    for 256 rocks from afar), which is in the Roadmap.
- Review: on 2026-12-22 the nine stages went through three reviews, in three commits (the
  mesh and the scene; the pass and the renderers; the tests, the editor and the documents).
  Twenty-three of their twenty-six findings were real and are corrected:
  - The scene: a collider of the coarse form takes it where it is made (a prefab's instance
    and a pool's had the authored mesh); what a scene read of its meshes' files goes when
    another scene is loaded, and when a mesh is added, removed or renamed; drawn whole, a
    node that is not to cast casts none; at most 64 of the meshes' files are open at a time;
    the coarse forms and the clusters that code made are not kept past their use; the
    warning of a mesh with no clusters is said once a mesh.
  - The pass and the renderers: letting go of the meshes left the pages' pools with no room,
    so nothing was drawn after a mesh was cooked again under an open scene; a coarsest page
    that did not fit is tried again; the clear and the pyramid are dispatched in parts above
    16.7 million pixels; Vulkan writes the stencil; a spot's or a point light's caster
    grows about the light; one rule for the surface mode; WebGPU reads no `Material`, and
    draws a frame whose only solid content is virtual geometry; the outline's mask has no
    jitter on OpenGL and Vulkan.
  - The editor: Draw as a mesh keeps each material on its part; a stale `.mhvmesh` goes when
    a mesh is imported or reimported; a reimport whose cook fails says so
    (`virtualError`) and leaves the mesh drawn whole; `import_asset` with `virtual` cooks
    only what it added; one rule of where the file is.
  - Not found by the reviews, found by the test written for them (`T49`): drawn whole, the
    node handed the renderer itself as the object of the draw, which the planner reads a
    mesh's effects from as from a `GameObject`. The mesh came out black, or not, by what
    lay in memory. It is now handed a `GameObject` of the node's own.
  - Checked after: `EngineTests` in Debug and Release, with new checks for each of the
    above that needs no window; `T44` to `T49` on the three renderers.
