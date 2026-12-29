# Particles

This topic covers the particle emitter and the MCP tool `set_particle`: emission, render modes, modules over the lifetime, forces, trails, ribbons, rings, emitter trees, level of detail, and what the Effekseer importer brings over.

## How `set_particle` works

`set_particle` changes the emitter of a node. A field that is left out does not change. An error answer leaves the emitter as it was.

Every optional module is off by default, and a scene saved without its keys loads with that module off.

`restart` true restarts the emitter.

Some fields are accepted by the editor but are not declared in the Python schema of the MCP tool, so they cannot be passed through it: `immortal`, `pivot`, `arcSteps`, `uvRect`, `corners`, `alphaRandom`, `alphaMax`, `accelerationRange`, `positionOverLifetime` and `rotation3D`. They are documented here because the scene file and the inspector use them.

## Main fields

| Field | Values | Notes |
| --- | --- | --- |
| `maxParticles` | 1 to 100000, default 128 | The limit of live particles of one emitter. |
| `playMode` | `loop`, `once` | Another name answers `bad_play_mode`. |
| `startDelay` | seconds | Waits that long before the first particle. |
| `simulationSpeed` | number | Scales the emitter's time. |
| `paused` | bool | Freezes the emitter as it is drawn. Not saved. |
| `step` | seconds | Advances a paused emitter by that time. Not saved. |
| `immortal` | bool | See below. Error: `bad_immortal`. |
| `rotationMin`, `rotationMax` | degrees | Start rotation. See below. |
| `colorRandom`, `colorMax` | bool, colour | Each particle takes a start colour between `color` and `colorMax`. |
| `alphaRandom`, `alphaMax` | bool, number | Each particle is born with an alpha between `alphaStart` and `alphaMax`, drawn apart from the colour. Error: `bad_alphaMax`. |
| `size3D`, `size3DMin`, `size3DMax` | bool, `[x, y, z]` | Start size per axis, with a single random draw so the proportion is kept. On billboards X is the width and Y the height. |
| `localSpace` | bool | The particles keep their position in the node's space, so they turn with the node. |

### Start rotation

`rotationMin` and `rotationMax` are the degrees of the start rotation. Each particle is born with a random angle between the two.

- If they are equal, the particle is born at that angle and does not use a random number of the emitter.
- If one key is missing, that end stays as it was.
- A value that is not a number does not change that end.
- 0 and 0 leave the angle at 0.

The result carries both. Rotation over Lifetime adds degrees per second starting from that angle.

### Immortal particles

With `immortal`, a particle is not retired when its life ends, and everything that runs over the lifetime stays as it was at the end. A kill rule, dying with the parent's particle, or a restart removes it.

### Time step

A frame longer than 0.1 s integrates 0.1 s now and keeps the rest. That rest is capped at 0.25 s, the same as the physics step. Each following update spends at most another 0.1 s. An update of 0.1 s or less is still a single step.

## Emission

### Shapes

`shape` is `point`, `sphere`, `box`, `cone`, `circle` or `line`. Another name answers `bad_shape`.

- `sphere` spreads the spawn through the ball: a sample of the cube with a length greater than 1 is drawn again, and the radius follows the cube root. Point, cone and the start velocity are not affected by this.
- `circle` emits in the local XY plane of the node, with radial velocity. See the table below.
- `line` emits along the local X of the node, over `lineLength`.

Fields of the `circle` shape:

| Field | Values | Notes |
| --- | --- | --- |
| `circleRadius` | default 1 | |
| `radiusThickness` | 0 to 1 | 0 is the rim only, 1 is the full disc. |
| `arc` | degrees, default 360 | |
| `arcMode` | `random`, `loop`, `pingPong`, `step` | Another name answers `bad_arc_mode`. |
| `arcSpeed` | turns of the arc per second of the emitter | For `loop` and `pingPong`. |
| `arcSteps` | integer | With `arcMode` `step`, each particle takes the next of that many equal steps of the arc. A negative value goes the other way. Error: `bad_arcSteps`. |

### Bursts

Each entry of `bursts` accepts:

| Key | Values | Notes |
| --- | --- | --- |
| `time` | seconds | |
| `countMin`, `countMax` | integers | Drawn on each cycle, both included. `count` sets both. |
| `cycles` | default 1 | 0 repeats while the emitter plays. |
| `interval` | seconds, default 0.01 | Time between cycles. |
| `probability` | 0 to 1 | |

A bad entry answers `bad_burst`.

### Launch velocity per axis

`velocityRange` is `{min [x, y, z], max [x, y, z]}`. It is off at zero. Each particle adds a velocity drawn between `min` and `max`, axis by axis, in the node's space, whatever the emission shape. Error: `bad_velocity_range`.

With `speedMin` and `speedMax` at 0 it is the whole launch: a box of velocities, where `spread` and the shapes give a fan or an explosion from the centre.

### Acceleration per particle

`accelerationRange` is `{min [x, y, z], max [x, y, z]}`, in m/s². It is off at zero. Each particle draws an acceleration between `min` and `max`, axis by axis, in the node's space as it was when the particle was born. Error: `bad_acceleration_range`.

A force field pushes all particles the same way; this acceleration belongs to each particle. It does not move prefabs or physics bodies.

## Render modes

`renderMode` is `billboard`, `mesh`, `none`, `horizontalBillboard`, `verticalBillboard`, `stretchedBillboard` (alias `stretched`) or `prefab`. An unknown name answers `bad_render_mode` and does not change the mode. The result carries `renderMode`.

| Mode | What it draws |
| --- | --- |
| `billboard` | A card that faces the camera. |
| `horizontalBillboard` | A card that lies on the ground and turns around Y. |
| `verticalBillboard` | A card that stands up and turns towards the camera. |
| `stretchedBillboard` | A card stretched along the velocity. See below. |
| `mesh` | The emitter's mesh. See below. |
| `none` | No card. |
| `prefab` | An instance of `prefabId` per particle. No card and no trail. See below. |

Billboard, horizontal and vertical draw the quad even if a mesh is saved. Trails still work in the other modes, except `prefab`.

The scene also keeps the bool `billboard`. A scene without the `renderMode` key uses it: true is billboard and false is mesh. If both arrive, `renderMode` wins. The bool is still saved, true only for billboard.

### Stretched billboard

The U of the quad runs along the velocity on screen, with the head (u = 1) on the particle and the tail behind.

- Width = size.
- Length = size * `lengthScale` (default 2) + speed * `velocityScale` (default 0).

A particle that does not move is drawn as a billboard.

### Mesh mode

Mesh mode draws the mesh `meshId` and follows the world rotation of the emitter, parent included. The rotation over the lifetime turns around the Z of that mesh.

Without a mesh, without a material, and without a saved texture or a saved shader other than `particle`, mesh mode does not draw the quad.

`renderAlignment`, in mesh mode only:

| Value | Notes |
| --- | --- |
| `local` | Follows the node. The default. |
| `world` | World axes even if the node turns. |
| `view` | Faces the camera. |
| `velocity` | The +Z of the mesh points along the movement. |

An unknown name answers `bad_render_alignment`. Meshes with a collider are posed by physics and do not use it.

`meshCollider`, in mesh mode only, is `none`, `sphere`, `box`, `capsule` or `mesh`.

- A file without the key stays at `none` and keeps drawing the card. A new emitter starts at `sphere`.
- An empty string sets `none`. An unknown name answers `bad_mesh_collider` and changes nothing.
- `none` creates no node, and the collide module of the emitter keeps working.
- `sphere`, `box` and `capsule` are dynamic. The shape comes from the bounding box of the mesh, scaled by the particle size. For the capsule, the longest axis of that box is the height.
- `mesh` is static.

With a collider, each live particle is a node with the mesh, the material and that collider. At birth it receives the pose and the velocity. If the body is dynamic, the scene's physics moves it from then on and the emitter does not write its pose again. When the particle dies, the node becomes inactive and waits for the next particle. Saving the scene does not write those nodes.

### Prefab mode

`renderMode` `prefab` instantiates `prefabId` on each live particle.

- A non-empty `prefabId` leaves the mode at `prefab`, even if the same call carries another `renderMode`.
- Leaving the mode clears the id, so a save does not bring the mode back.
- A scene file that has a non-empty `prefab` key loads as this mode.
- A prefab with the same id is suppressed.

In the game, the body uses the collider of the prefab, with the scene's gravity and contacts. The launch velocity is written once to each dynamic collider. Without a collider, or with a kinematic or static one, the instance follows the particle until it dies.

In the editor, the instance is shown too, with physics paused: the bodies stay still, so a dynamic body holds its birth pose.

The particle size multiplies the scale of the prefab file: 1 keeps it. Size over Lifetime still scales.

This mode ignores the colour, the alpha, the shading, the texture, the shader, the emitter's gravity, the collision module, the noise and the trails.

## Sub-emitters by prefab

`birthPrefab`, `collisionPrefab` and `deathPrefab` instantiate a prefab at the particle on that event. They work in every render mode. An empty string clears the field.

- `birthPrefab` instantiates the prefab when each particle is born. With `birthFollow` (default true) the copy travels with the particle. When the particle dies, the copy's emitters stop, and the copy is deleted once it has no particles.
- `collisionPrefab` fires on the first contact, and again after the particle separates and touches again. In prefab mode the emitter's collision module does not run, so the collision event does not fire from there.
- `deathPrefab` fires when the particle dies, in prefab mode too.

`inheritVelocity` (0 to 1) adds that share of the particle's velocity to the launches of the copy. `inheritColor` multiplies the copy's start colour by the particle's colour. Both apply to birth, collision and death.

A copy can fire one more generation, and the chain stops there. When all the emitters of a copy are stopped and have no particles, the copy is deleted. An emitter of the copy that is fed on `collision` or `death` (the emitter tree, below) still counts as running while one of its sources waits for its `startDelay` or emits.

The copies come from the scene's pool, and the same node comes back on the next event. The depth is rewritten each time a copy leaves the pool, so a copy that already reached the limit can fire its death event again when an emitter at depth 0 asks for it.

An emitter has at most `subEmitterLimit` copies out at once, of the three events together: 256 unless set, from 1 to 4096. An event that comes while that many are out makes no copy, and is not kept for later. The same when the scene's pool of the prefab has a `limit` and every instance of it is out: the next event after one is back makes a copy again. Each copy is a whole instance of the prefab, a node with its own emitters and its own draws, so this is for tens of effects, not thousands. For one effect on each of thousands of particles, rain that splashes, use the emitter tree with `emitOn`: one emitter draws them all.

The editor creates these copies too. Physics stays paused there, so a dynamic body holds its birth pose.

## Material, texture and shading

`materialId` is a material of the library. Its shader and its albedo replace the emitter's texture and shader when drawing.

- An empty string clears it and leaves those two saved fields in use.
- An unknown id answers `material_not_found`.
- Choosing a material does not delete the texture or the shader, and an emitter saved without a material is not rewritten.
- An emitter with no material and no texture draws the engine's soft round dot, which is pale blue. `color` multiplies it, so white comes out blue and a warm grey comes out teal: give dust or smoke a white picture of its own.

`shading` is `alpha`, `additive`, `opaque`, `multiply` or `subtract`. Another name answers `bad_shading`. It still applies with a material.

- `subtract` removes the particle's colour from what is behind it, without going below black. It works only with the particle shader and always at full resolution.
- The shaders `particle_distortion` and `particle_distortion_additive` ignore `shading`.

### Sprite sheet

The sheet fields are `columns`, `rows`, `startFrame`, `frameCount`, `fps` and `sheetLoop`. Frame 0 is the top left corner of the PNG.

| Field | Notes |
| --- | --- |
| `startFrameMax` | Draws the start frame of each particle between `startFrame` and this value, both included. `startFrame` alone sets both ends. |
| `frameOverTime` | A curve from 0 to 1 over the lifetime that chooses the frame (times `frameCount`) instead of `fps`. Error: `bad_frame_over_time`. |
| `sheetCycles` | Repeats `frameOverTime` that many times. |
| `frameBlend` | Fades each frame of the sheet into the next one instead of jumping. |

### Part of the texture

`uvRect` is `[x, y, width, height]`, in fractions: the part of the texture the emitter draws from. `[0, 0, 1, 1]` is all of it. The frame sheet, the ribbon and the coordinates of a mesh stay inside that part. Error: `bad_uvRect`.

## Modules over the lifetime

The curves are `sizeOverLifetime`, `colorOverLifetime`, `alphaOverLifetime`, `velocityOverLifetime` and `rotationOverLifetime`. Each one is an object:

| Key | Notes |
| --- | --- |
| `enabled` | bool |
| `mode` | `constant`, `curve`, `randomConstants` (each particle takes a value between `constant` and `constantMax`) or `randomCurves` (between the curves `keys` and `keysMax`). |
| `constant`, `constantMax` | The value, and the other end for `randomConstants`. |
| `keys`, `keysMax` | The curve, and the other curve for `randomCurves`. |

A key is `{t, v, interp, in, out}`. In colour it is `{t, rgb}`.

- `interp` says how the curve goes on to the next key: `linear`, `step`, `smooth`, or an easing: `easeInQuad`, `easeOutQuad`, `easeInOutQuad`, and the same with `Cubic`, `Quart`, `Quint`, `Back` and `Bounce`.
- `in` and `out` are the slopes of a `smooth` key. If they are missing they come from the neighbouring keys.
- The keys of `colorOverLifetime` accept `a`, which multiplies the alpha.

`colorOverLifetime` also accepts `random` (bool) and `keysMax` (another gradient, like `keys`): each particle takes a colour between the two.

The errors are `bad_size_over_lifetime`, `bad_color_over_lifetime`, `bad_alpha_over_lifetime`, `bad_velocity_over_lifetime` and `bad_rotation_over_lifetime`.

### Size on separate axes

`sizeSeparateAxes` uses `sizeOverLifetime` as X, and `sizeOverLifetimeY` and `sizeOverLifetimeZ` for the other axes.

### Limit velocity

`limitVelocity` is an object:

| Key | Notes |
| --- | --- |
| `enabled` | bool |
| `limit` | A number, or use `mode`, `constant` and `keys` for a curve. |
| `dampen` | 0 to 1, applied per 1/30 s. |
| `drag` | `v *= 1 - drag * dt`. |

With Velocity over Lifetime on, the dampen does not accumulate. Error: `bad_limit_velocity`.

### Position over the lifetime

`positionOverLifetime` is `{enabled, x, y, z}`: three curves over the particle's life, in metres and in the node's space as it was when the particle was born. They are added to where the simulation has the particle. Error: `bad_position_over_lifetime`.

Each curve is given like the other lifetime modules (`{mode, constant, keys, constantMax, keysMax}`; the keys carry `interp` for an easing).

Without launch velocity and gravity it is the whole path: from one point to another with an easing, or along any curve. The random modes give each particle its own path between two.

The velocity that the stretched billboard and the `velocity` alignment read includes it.

### Rotation on three axes

`rotation3D` is `{enabled, startMin, startMax, velocityMin, velocityMax, accelerationMin, accelerationMax, curves, x, y, z, aboutAxis, axisMin, axisMax}`.

When it is off, a particle has a single angle (`rotation`, `rotationOverLifetime`) and the card turns in the plane in which it is drawn.

When it is on, each particle has its own orientation: `start + velocity * age + acceleration * age² / 2`, in degrees on X, Y and Z (per second, and per second²). Each term is drawn once between its two ends. An end that is given alone counts for both.

- With `curves`, the curves `x`, `y` and `z` (degrees over the lifetime) are added.
- The rotation is applied as Z, then X, then Y, like the rotation of a node.
- With `aboutAxis`, the turn is around a single axis drawn between `axisMin` and `axisMax`, and its angle is the X of everything above.

What turns:

- In `renderMode` `billboard`, the card stops facing the camera and stands in space, in the frame that `renderAlignment` says (`local`: the node's frame, with the card in its XY plane).
- A ring (`ring`) turns with the card, so `startMin [90, 0, 0]` lays it on the node's ground.
- In `renderMode` `mesh`, the mesh turns.
- The other billboards (horizontal, vertical, stretched) ignore it when drawing.

An emitter fed by the particles of this one (`parentParticles` with `rotation` other than `never`) is born in the whole orientation and is carried with it, and its free cards and meshes stay in that frame. For that reason it is useful to turn `rotation3D` on in an emitter that draws nothing.

## Noise

`noise` is an object:

| Key | Values | Notes |
| --- | --- | --- |
| `enabled` | bool | Off leaves the path, the angle and the size alone. |
| `strength` | number | Scales the three amounts. |
| `frequency` | number | |
| `scrollSpeed` | number | Moves the field along the Y of the simulation. |
| `octaves` | 1 to 3 | |
| `damping` | | Divides the strength by the frequency. |
| `positionAmount` | default 1 | Offsets the position. The next frame removes that offset before integrating, so it does not accumulate. |
| `rotationAmount` | default 0 | Adds degrees per second. |
| `sizeAmount` | default 0 | Scales the size by (1 + noise). |
| `quality` | `low`, `medium`, `high` (also `1d`, `2d`, `3d`), default `high` | Low is 1D and moves on X. Medium is 2D and moves on X and Y. High is 3D and moves on the three axes. |

Each amount multiplies the Perlin noise on that property. An amount of 0 leaves that property alone.

An unknown quality name, or an object of the wrong type, answers `bad_noise` and does not change the noise. The result carries `noise`.

## Force fields

`forces` is the list of force fields, at most 8. It replaces the list. Each entry:

| Key | Notes |
| --- | --- |
| `type` | `directional` (wind or the emitter's own gravity, along `axis`), `radial` (pushes away from `position`; with a negative `strength` it attracts, and `position` is then the target), `vortex` (turns around `axis`, `strength` in degrees per second), `turbulence` (`frequency`, `scrollSpeed`) or `drag`. |
| `strength` | |
| `position`, `axis` | In the node's space unless `worldSpace`. |
| `falloff` | `none`, `sphere`, `tube` or `cone`, with `radius`, `minRadius`, `power` and `coneAngle`. |
| `worldSpace` | Leaves the field fixed in the scene instead of moving it with the emitter. |
| `overLifetime` | Multiplies the force over the particle's life. |

The errors are `bad_forces`, `bad_force_type` and `bad_force_falloff`.

From a behaviour, `setForcePosition(index, position)` moves the target of a field.

## Collision and kill rule

For the emitter's collision module, `dampen` and `bounce` go from 0 to 1. `dieOnCollision` makes a particle die where it first touches something, instead of bouncing or sliding on; it needs `collide`. That death fires the death sub-emitter and feeds an emitter tree with `emitOn: "death"`.

`killRule` is `{shape none|box|sphere|plane, center, size, normal, killInside, worldSpace}`. It kills a particle by where it is:

- on leaving a box or a sphere, or on entering it with `killInside`;
- on crossing to the side of a plane that is opposite to `normal`.

`size` holds the half extents; its x is the radius of the sphere. Dying this way fires the death sub-emitter. Error: `bad_killRule`.

## Trails

`trails` is an object with `enabled`, `lifetime`, `minVertexDistance`, `width`, `dieWithParticles`, `sizeAffectsWidth` and `inheritParticleColor`.

Each particle keeps at most 16 points and draws a ribbon that faces the camera and fades at the tail.

- `dieWithParticles` true removes the trail when the particle dies.
- `dieWithParticles` false leaves it until its points reach `lifetime`.

An object of the wrong type answers `bad_trails` and the emitter does not change. The result carries `trails`.

## Ribbon between particles

`ribbon` is a strip that passes through the live particles of the emitter in the order in which they were born, facing the camera, with the emitter's texture and shader. Use it for lightning, whips, or the trail of a sword.

It is not the trail (`trails`), which runs behind each particle. The cards are still drawn: `renderMode` `none` leaves the ribbon alone.

| Key | Values | Notes |
| --- | --- | --- |
| `enabled` | bool | |
| `width` | metres | Multiplied by the particle size with `sizeAffectsWidth`. |
| `sizeAffectsWidth` | bool | |
| `widthHead`, `widthMiddle`, `widthTail` | multipliers | `widthTail` at the oldest particle, `widthMiddle` half way, `widthHead` at the newest. |
| `uv` | `stretch`, `tile` | `stretch` puts the texture once along the ribbon. `tile` puts it once every `tileLength` metres. |
| `tileLength` | metres | |
| `smooth` | 0 to 8 | Adds points on a curve between particles. |
| `breakDistance` | metres, 0 is off | Does not join two particles that are farther apart than this. |
| `colors` | object | See below. |

The colour and the alpha of each point are those of its particle (colour over the lifetime, emission, camera fade). With the default texture, which is a round blob, the ribbon fades towards its ends.

`ribbon.colors` is `{enabled, left, center, right, leftMiddle, centerMiddle, rightMiddle}`, each one `[r, g, b, a]`: colours across the width of the ribbon (one edge, the middle line, the other edge) at the ends and half way along, multiplied by the particle's own colour.

Error: `bad_ribbon`. To check the drawing without opening the game: `Bench.exe vulkan|gl|webgpu T39`.

## Ring

`ring` draws a ring instead of the card, for shock waves and auras. It works only in the billboard modes.

The ring takes the place of the card. The particle size is its outer diameter (with `sizeOverLifetime` the wave grows), and the billboard modes orient it (`horizontalBillboard` lays it on the ground).

| Key | Notes |
| --- | --- |
| `enabled` | bool |
| `mode`, `constant`, `keys` | The inner radius as a share of the outer one, over the lifetime. 0 is a disc. |
| `segments` | 3 to 128. |
| `arc` | Degrees. Less than 360 gives a crescent, centred on the "up" of the card. |
| `innerColor`, `middleColor`, `outerColor` | Three RGBA colours from the inside out, each multiplied by the particle's colour and alpha. A wave is usually transparent, solid, transparent. |
| `middle` | Where the middle colour sits. |
| `colorMode` | `fixed`, `overLife` or `random`, with `innerColorEnd`, `middleColorEnd` and `outerColorEnd`: the three colours go from the first set to these over the lifetime, or each particle takes one between the two sets. |
| `innerHeight`, `outerHeight` | Push each edge along the axis, in outer radii (a cone, a crown). |
| `uv` | `across` (the default: the central column of the texture from the inside out; with the default soft dot it gives a band that fades towards both edges), `planar` (as on the card) or `strip` (U around the arc `uvRepeat` times, V from the inside out). |

Everything that applies to cards (dissolve, soft particles, second texture, half resolution) applies to rings the same way. Error: `bad_ring`.

## Drawing options

These options are off by default.

| Field | Notes |
| --- | --- |
| `emission` | Multiplies the colour above 1 so the bloom picks it up. |
| `uvScroll` | `[u, v]`. Slides the texture per second of life. For a texture that repeats, not for a sheet. Error: `bad_uvScroll`. |
| `flipU` | 0 to 1. The share of the particles that are born with the texture mirrored. |
| `softDistance` | Metres, 0 is off. See below. |
| `cameraFade` | `[near, far]`. See below. |
| `pivot` | `[x, y]`. Where the centre of the card sits relative to the particle, in card sizes across and up (`[0, 0.5]` stands the card on the particle). Cards and rings. Error: `bad_pivot`. |
| `corners` | `{enabled, positions, colors}`. The four corners of the card (bottom left, bottom right, top right, top left), each with its own position `[x, y]` in card sizes from the centre and its own colour `[r, g, b, a]`. Cards only. Error: `bad_corners`. |

`emission`, `frameBlend` and `cutoff` act only on cards drawn with the `particle` shader (not with distortion, multiply, or a material of your own).

### Dissolve

`cutoff` is `{enabled, mode/constant/keys, edgeWidth, edgeColor, edgeIntensity}`. It dissolves the card: the card is cut where the alpha of the texture is under a threshold that goes from 0 (nothing) to 1 (everything) over the lifetime, and what remains next to the cut takes the edge colour. `edgeWidth` goes from 0 to 0.5. Error: `bad_cutoff`.

### Soft particles and camera fade

With `softDistance`, the card fades as it gets close to what is drawn behind it, so it does not end in a line where it crosses the floor or a wall. At that distance or more the card is whole. It works only on cards drawn with the `particle` shader, at full and at half resolution.

With `cameraFade`, the particle disappears at `near` metres in front of the camera and is whole from `far` on. It is off while `far` is not greater than `near`. It works with any shader.

To check the drawing without opening the game: `Bench.exe vulkan|gl|webgpu T38`.

### Second texture

`secondTexture` is `{file, mode, strength, scale [u, v], scroll [u, v]}`. It is off while `file` is empty. It is one more texture, mixed with the first in everything the emitter draws with the `particle` shader (cards, meshes, trails, ribbon).

| `mode` | Effect |
| --- | --- |
| `mask` | The alpha is multiplied by the red and the alpha of the second texture: a mask that eats the card. |
| `multiply` | |
| `add` | |
| `subtract` | |
| `blend` | Its colour on top, according to its alpha. |
| `distort` | Its red and green push the coordinate of the first texture. A `strength` of 0.05 is already visible. |

Where the second texture is data and not a colour (the red of `mask`, the push of `distort`), it is read as it was painted: a middle grey is one half, and in `distort` it does not push.

The second texture has its own scale and slides by itself: `scroll` is in turns per second of the emitter's clock, which respects the pause and `simulationSpeed`.

Its coordinate is that of the card. With a frame sheet it is the coordinate of the whole sheet, so to have it once per frame, scale it by `[columns, rows]`.

In the game the scene loads it. Code that draws an emitter by hand passes the texture with `setSecondTextureHandle`. Error: `bad_second_texture`.

## Emitter tree

`parentParticles` is `{enabled, position, rotation, scale, color, inheritVelocity, dieWithParent, emitOn}`. With it on, the emitter is fed by the particles of the emitter on its parent node.

Each live particle of the parent emitter is a source. It runs the whole emission of this emitter on its own (`rate`, `bursts`, `startDelay`, `duration` and `playMode`, counted from the birth of the source), as if the node stood on that particle, with the node's own position as an offset. Emitters can sit under emitters as deep as needed: a spark that drops smoke, a rocket that throws a ring when it is born, a firework of three generations.

To build one:

1. Create the particle node as a child of the node of the emitter that feeds it.
2. Turn on `parentParticles`.

Each of `position`, `rotation`, `scale` and `color` takes one of these values:

| Value | Meaning |
| --- | --- |
| `never` | Not inherited. For `position`, the particle is born from the node itself. |
| `birth` | As the source was when each particle was born. |
| `always` | As the source is now: the particles go with it. |

By default `position` is `always` and the rest are `never`.

- `rotation` is the angle of the source around the Z of the parent node.
- `scale` is how much the source has grown since it was born (its `sizeOverLifetime`), applied to the offsets and the size.
- `color` is the source's colour and alpha as it is drawn.
- `rotation` and `scale` at `always` only drag the particles around the source if `position` is also `always`.
- `inheritVelocity` (0 to 1) adds that share of the source's velocity to each launch.
- When the source dies, its particles stay where it left them, or die with it with `dieWithParent`.

Other rules:

- `playMode: once` counts per source: each one emits for its `duration` and stops. The emitter goes on.
- A fed emitter is simulated in scene space (`localSpace` is turned off), and its ribbon (`ribbon`) makes one strip per source.
- The emitter at the top can draw nothing (`renderMode: none`) and serve only as a carrier.
- If the parent node has no emitter, the emitter emits as usual.
- `get_node` reports `fed` and `sources`.

Error: `bad_parent_particles`.

### Emitting on a collision or a death

`emitOn` says what makes a source:

| Value | Meaning |
| --- | --- |
| `life` | Each live particle of the parent emitter, for as long as it lives. The default, and what the rest of this section describes. |
| `collision` | Each time a particle of the parent emitter touches something: on the first contact, and again after it came off and touches again. The parent emitter needs `collide`. |
| `death` | Each particle of the parent emitter when it dies: at the end of its life, by a kill rule, or where it touches something with `dieOnCollision`. |

With `collision` or `death` a source is not a particle but what happened to one:

- It begins where that happened, with what the particle was then (its velocity, colour, scale and angle, as far through its life as it was), and stays there. The first frame of the two emitters counts like any other. `always` is the same as `birth`, and `dieWithParent` does nothing.
- It runs the emitter's emission once: `startDelay`, then `rate` and `bursts` for `duration`, whatever `playMode` says. An emitter of one burst and a `duration` of 0 fires that burst and is done.
- A collision is where the particle's middle was when it touched, half its size off the surface. `inheritVelocity` takes the velocity it leaves with, after the bounce.
- Every source of the emitter is drawn by that one emitter. Its `maxParticles` is the limit: when it is full, a source emits nothing.

Rain that splashes on the terrain, with any number of drops:

1. The rain: a particle node with `collide` and `dieOnCollision`, so a drop dies where it lands. The terrain needs its collider.
2. The splash: a particle node under the rain's node, with `parentParticles: {enabled: true, emitOn: "death"}`, one burst, `playMode: "once"` and a short `lifetime`. Raise its `maxParticles` to the drops that land in one lifetime of a splash, times the burst.

A particle of an emitter with `collide` costs a ray of the physics world in each frame it is alive.

The sub-emitters by prefab (`birthPrefab`, `collisionPrefab`, `deathPrefab`) are a different feature and are not affected.

## Level of detail

`lod` is `{enabled, levels[{distance, rateScale, hidden}]}`, with at most 4 levels by distance from the camera to the node.

- `rateScale` multiplies the rate and the bursts. 0 lets the live particles finish and emits no more.
- `hidden` neither draws nor emits.
- With `emitWhileHidden` on the level, the emitter does not draw but keeps emitting and simulating, so the effect is whole as soon as the camera comes back.

Error: `bad_lod`. For the LOD of meshes, see `guide(topic="lod")`.

## Effekseer importer

`import_effekseer(path, scale?)` brings in an effect made with Effekseer (`.efkefc` or `.efkproj`). It does not use the Effekseer runtime: it rebuilds the effect with the engine's particle emitters.

### What the import leaves

- An empty node in the scene, selected, with the name of the file.
- Under it, one particle node for each node of the effect, in the same tree. A node under another has `parentParticles`.
- The whole tree saved as a prefab.
- The textures, imported as with `import_texture`, from where the effect names them (next to the effect's file).

`scale` is how many metres one unit of the effect is worth.

### Reply

The reply carries `name`, `prefabId`, `emitters`, `toolVersion` and `notes`.

`notes` has one line for each thing the engine's emitter does not have and that was left out or approximated, as `"<node>: <what>"`. Read them and tell the user.

Errors: `file_not_found`, `not_an_effect`, `damaged_file`, `no_nodes`, `no_scene_path`, `scale_invalid`.

### What is not imported

- Sounds.
- Materials of the material editor.
- NURBS paths.
- Procedural models.
- Almost all force fields.
- Triggers.
- Dynamic parameters.

### What is imported

- Rotation on three axes (`rotation3D`): a "fixed" sprite or ring stays still in space.
- Movement with easing or by curve (`positionOverLifetime`).
- Acceleration with a range (`accelerationRange`).
- Colour by gradient.
- Distortion (`shader: particle_distortion`).
- `.efkmodel` models. Each one becomes a library mesh without a source file, with its vertex colours, which the emitter draws in `renderMode: mesh` without a collider. A model without a texture gets a white texture (`efk_white`).
- A fixed part of the texture (an atlas) comes through as a sheet cell (`columns`, `rows`, `startFrame`) when it falls on a grid of the texture.
- A sprite with different width and height comes through with `size3D`.

`uvScroll`, the frame sheet and `flipU` also work in `renderMode: mesh` with the particle shader. The mesh's own coordinate, from 0 to 1, is placed over the particle's cell. The emitter's meshes are built each frame and drawn together.

### Make an imported effect repeat

An Effekseer effect plays once and ends. To make it repeat in a scene:

1. Put on its root node an emitter that does not draw: `renderMode: none`, one burst of 1, `playMode: loop`, and `duration` and `lifetime` equal to the period.
2. Turn on `parentParticles` in the top emitters of the effect.

### Emitter fields the importer fills

The Effekseer importer brings these parts of an Effekseer effect over to the emitter fields above:

- the levels of detail, as `lod` levels;
- the local force fields, as `forces`: wind, vortex, turbulence, drag and radial. The vortex and the turbulence leave a note because their strength is approximate;
- the alpha cut, as `cutoff`;
- the texture that distorts the coordinates, or the blend texture, as `secondTexture` (only one of them);
- subtractive blending, as `shading` `subtract`;
- the attraction to a target, as a `radial` field that pulls towards the origin of the effect. The game points it with `setForcePosition`.
