# Liquids

This topic covers the two kinds of liquid: the liquid volume (real liquid made of particles, which can also be sand) with its emitters, and the liquid surface (a sheet of water with waves). It also covers buoyancy and reading a liquid from a behaviour.

## Two kinds of liquid

There are two kinds, and they are not the same thing.

- A **liquid volume** is real liquid made of particles. It is expensive and small.
- A **liquid surface** is a sheet of water with waves. It is cheap and can be as wide as needed.

Both run in the game and in Play, on a renderer that computes on the GPU (Vulkan, WebGPU, OpenGL 4.3). In the editor only their box or rectangle is visible, not the liquid.

## Liquid volume

Create one with `create_node(kind="liquidVolume")` and configure it with `set_liquid_volume`.

The liquid pours, splashes, runs downhill and fills what contains it. It is for a tank that fills, a dam that breaks, lava that flows down, a tap. It is expensive: think of a box of a few metres.

### The box

Everything is in world coordinates. The box is `extents` (half its size) around the node. Only the position of the node counts.

The liquid does not leave the box and stays three cells inside its sides. Make the box somewhat larger than what you want to wet.

### The floor

The floor is the static colliders inside the box, taken as one height per column. Put a collider on the floor, the bowl, the edge of the pool.

Without a collider, the floor is the bottom of the box.

The floor is worked out when the scene starts. After a behaviour changes the static colliders, it calls `rebake()` on the `LiquidVolume` for the whole floor, or `rebake(boxMin, boxMax)` for the floor under a box of the world. A wall that comes apart over many frames calls the second one each frame with the wall's box: the whole floor every frame is slow, most of all in a browser.

The liquid does not fill a closed room and does not pass under a bridge.

### How much fits

`cellSize` is the detail and `capacity` is the number of particles (up to 1 048 576).

Four particles fill a cell: 100 000 particles with cells of 0.1 are 25 m³.

Changing `extents`, `cellSize` or `capacity` empties the volume.

### Where the liquid comes from

`fill` is the list of blocks that are full at the start: `[{"center": [x, y, z], "halfSize": [x, y, z]}]`.

To keep liquid coming in, add an emitter: `create_node(kind="liquidEmitter", parent=<volume node>)` and `set_liquid_emitter(name, rate, halfSize, velocity)`. An emitter is a tap of `rate` particles per second. The velocity is in the axes of the node, so you aim the tap by rotating the node.

With `drain=true` the emitter is a drain that removes the liquid within `radius` metres.

A volume meets 128 drains and moving bodies a frame. The drains come first; a body there is no room for still floats and does not push the liquid, and the log says so once.

### Behaviour of the liquid

- `viscosity`: 0 is water, 1 or more is honey. A higher value also calms a pool sooner; a freshly filled pool sways for more than ten seconds.
- `stiffness`: how hard it resists being squeezed, 3 by default. A low value (under 1) makes the liquid slow to push itself apart: it heaps up and flows like something thick whatever its viscosity. Too high and it shakes.
- `gravityScale`.
- `spread`: 0 by default. Liquid less than about a cell deep cannot push itself apart, so what lands on a flat stone stays there in a heap a cell high, as honey would. With `spread` at 1 a thin layer runs as a sheet of water does: toward where it is thinner, to the edge of the stone and off it. A layer that has spread thinner than `surfaceLevel` shows is still there, still runs, and is not seen. Use it for water that pours over things; leave it at 0 for a puddle that should stay a puddle. Sand does not read it.

### Look

- `color`.
- `opacity`: how much the liquid hides what is behind it, per metre.
- `refraction`.
- `waveRefraction`: on by default. Only the waves bend what is seen through the liquid, so still liquid shows what is under it where it is. With it off, the whole view through the liquid is shifted, and something that floats leaves an outline of its shape on the surface beside it.
- `reflection`: 0 by default, up to 1. How much the surface mirrors what stands round it. At 1 it is water: a mirror where it is seen at a low angle, clear where it is looked into from above. What it mirrors is the lit picture as it is before the transparent pass: the lit surfaces that are on the screen (a wall, a floor, a window), the sky and the fog. It does not mirror what is drawn after them: particles (a flame, smoke), the glow of an emissive material, sprites and transparent materials. For what is not on the screen (the ceiling over the camera, what is behind it) it takes the light from all round; the open sky is the exception, which it shows past the edge of the screen as well (a window that reaches the top of the screen is not taken for open sky). It does not mirror another liquid: a cascade is not seen in the pool it falls into. At 0 it has a pale sheen of that light and mirrors nothing.
- `localLights`: off by default. The point and spot lights light the liquid one by one, each with its shadow (see the end of this section).
- `surfaceLevel`: a lower value fattens the surface and keeps thin sheets.

The volume does not show detail finer than a cell. A sheet or drops of less than half a cell fade away.

A liquid casts no shadow. The sun's light on it and the sun's highlight are kept off by what shades it, through the sun's shadow maps and as dark as the light's shadow strength says: under a roof the liquid is lit by the light from all round alone. With two directional lights, the one that lights a liquid is the one whose shadows the scene draws. Sand is different; see below.

Point and spot lights light a liquid in one of two ways:

- By default they are taken together at the middle of the liquid's box, and add to the light from all round: the same over the whole liquid, through walls too, and none at all when the middle is out of their reach.
- With `localLights=true` each lights the liquid where it reaches it, as bright as it is there, with a highlight, and what casts its shadow keeps it off: a torch makes a pool of light on the water, and the water behind a pillar is dark. The six nearest lights that reach the liquid's box do. Between them they bring twelve shadow maps (a spot has one, a point light six); a light left without one lights the liquid with no shadow.

## Sand (`granular=true`)

With `granular=true` the same volume is a granular material: sand, gravel, loose earth. It stays in a heap instead of flattening.

- `frictionAngle` (degrees): the sand slides where the heap is steeper than this. Dry sand is 30 to 35, gravel 40.
- `cohesion`: holds the sand together like wet sand. 0 is dry.

It serves a building site: a blade that pushes a pile, a bucket that scoops and dumps into the bed of a truck.

### Machines

Machines are made of box colliders that move (kinematic or dynamic), one per node. The sand meets them as the boxes they are, rotated like their node.

- A plate counts as at least a cell and a half thick, so there is no need to make it thick.
- A bucket is a floor, a back and two sides. Move and rotate their parent node.
- Static colliders are still the floor, one height per column. The bed of a parked truck can be static; the bed of a moving truck is kinematic boxes.

### Terrain and pouring

Terrain that can be dug is a `fill` block lying on the floor. Four particles fill a cell: with cells of 0.1, 100 000 particles are 25 m³ of sand.

When you pour sand with an emitter, the flow must fit through the mouth: `rate` ≈ mouth area × speed × 4 / `cellSize`³. With more, it comes out under pressure towards the sides.

### Look and shadows of sand

- Nothing floats in sand.
- It is drawn opaque, in `color`, with grain.
- It receives the shadow the sun casts from everything else (machines, buildings, characters) and shadows itself.
- Shadows from the other lights (a spot light, a torch) reach it with `localLights=true`, as they reach a liquid. The heap does not shadow itself from them.
- With `castShadows=true` (off by default) the heap casts a shadow on the floor, on the machines and on itself, under the sun and under spot lights. Point lights do not make it cast a shadow.
- `castShadows` has a cost: the shadow maps the box of the volume reaches are redrawn every frame.

## Liquid surface

Create one with `create_node(kind="liquidSurface")` and configure it with `set_liquid_surface`.

A liquid surface is a sheet of water with waves, for a lake, a pond or a puddle. It is a rectangle of the world (`halfX` by `halfZ` from the node) at the height of the node.

The waves travel, hit the shore and come back, and whatever crosses the surface leaves a wake. A surface does not pour and does not fill anything. In exchange it is very cheap and can be as wide as needed.

### The shore

The shore is where a static collider rises above the level. Put the node at the height of the water and put colliders on the bottom and on the shores.

With no collider below, the whole rectangle is water.

A bridge less than two metres above the water counts as shore.

### Waves

- `waveSpeed`.
- `damping`: how long the waves take to die.
- `maxWave`: how high they rise.
- `push`: the size of the wake.
- `cellSize`: the detail of the waves, at most 512 cells per side.

### Look

- `color`.
- `opacity`: the shallow shore stays clear and the deep water takes the colour.
- `refraction`.
- `waveRefraction`: on by default. Only the waves bend what is seen through the liquid, so still liquid shows what is under it where it is. With it off, the whole view through the liquid is shifted, and something that floats leaves an outline of its shape on the surface beside it.
- `reflection`: as a liquid volume's. A still sheet with `reflection` at 1 is a mirror of the room it lies in.
- `localLights`: as a liquid volume's.

The water stays at its level: a splash and a body that falls in throw rings, and do not leave the water lower, in each basin of the sheet by itself. A splash is at least a cell and a quarter in radius; one asked for smaller is that wide and weaker. Where a collider stands in the water the surface reaches it at the height it has beside it.

## Buoyancy

Both kinds have buoyancy (`buoyancy`, `density`, `drag`). A dynamic body floats according to its density against the density of the liquid (1000 is water).

The density of a body is its mass divided by the volume of its collider. A collider with no mass set weighs the same as water, so it neither floats nor sinks. Give a mass to anything that must float (`set_collider` with `mass`).

Characters do not float and are not slowed down by themselves.

## Read a liquid from a behaviour

Reading a liquid has no MCP commands. It is for behaviours.

With `LiquidVolume.h`:

- `fillAt(point)`.
- `velocityAt(point)`.
- `surfaceHeight(x, z, height)`.
- `fillIn(center, half)`, to know whether a container has filled.
- `volume()`.
- `fill`, `emit`, `drain`, `clear`, to add or remove liquid.
- `rebake()` and `rebake(boxMin, boxMax)`, after the static colliders change.

With `LiquidSurface.h`:

- `surfaceHeight`.
- `depthAt`.
- `splash(point, radius, strength)`.

What these calls read is two or three frames late and coarse. It is good for a level that rises or a bowl that fills, not for knowing where a drop is.
