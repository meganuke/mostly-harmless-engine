# Physics

This is the reference of the engine's physics for someone writing a game: how the world is stepped, the node objects that take part in it (`Collider`, `CharacterController`, `Joint`, `Vehicle`, `Ragdoll`, `Cloth`, `Rope`, `SpringBones`, `TailAnimator`, `Wind`), the queries, and the limits. The physics library is Jolt, linked into the engine DLL; game code uses only the `mh::` classes below and never includes a Jolt header.

To set these objects up in the editor through MCP, see `guide(topic="physics")` and `docs/editor-mcp.md` (`set_collider`, `set_character`, `set_joint`, `set_vehicle`, `set_ragdoll`, `set_cloth`, `set_rope`, `set_spring_bones`, `set_tail_animator`, `set_wind`, `skin_mesh_chain`, `get_physics_layers`, `set_physics_layers`, `set_scene_settings`).

## Where things are

| Header (`Engine/include/MostlyHarmless/`) | What it declares |
| --- | --- |
| `PhysicsWorld.h` | `PhysicsWorld`, `PhysicsHit`, `DebugLine`: stepping, queries, velocities, gravity |
| `Collider.h` | `Collider`, `ColliderShape`, `MotionType` |
| `CharacterController.h` | `CharacterController` |
| `Joint.h` | `Joint` |
| `Vehicle.h` | `Vehicle`, `VehicleWheel`, `VehicleWheelState` |
| `Ragdoll.h` | `Ragdoll`, `RagdollBone` |
| `Cloth.h`, `Rope.h`, `SoftBody.h` | `Cloth`, `Rope`, `ClothPin`, `SoftBody`, `SoftBodyDesc`, `SoftLattice` |
| `SpringBones.h` | `SpringBones`, `SpringBoneEntry`, `SpringBoneCollider` |
| `TailAnimator.h` | `TailAnimator`, `TailAnimatorSettings`, `TailChain`, `TailCollider` |
| `Wind.h` | `Wind`, `WindSettings` |
| `TailSkin.h` | `skinMeshToChain`, `chainSkinLine`, `addSkinNodes`, `ChainSkinOptions` |
| `Layer.h` | Layer bits and the collision table |

Each `Scene` owns a `PhysicsWorld`. A game reaches it through the scene:

```cpp
PhysicsWorld& Scene::physics();
const PhysicsWorld& Scene::physics() const;
PhysicsWorld& Scene::localPhysics();
```

`physics()` is the world the scene's bodies are in. In the game every running scene joins the world of the startup scene, so `physics()` of an additive scene returns that shared world and bodies of different scenes collide with each other. `localPhysics()` is the scene's own world, which is the shared one only for the startup scene.

A behaviour gets there from its node: `node()->scene()->physics()`.

The physics objects are node objects. To find one on a node, walk `node.objects()` and use `asCollider()`, `asCharacterController()`, `asJoint()`, `asVehicle()`, `asRagdoll()`, `asCloth()`, `asRope()`, `asSpringBones()`, `asTailAnimator()` or `asWind()`; each returns null for an object of another kind.

`Scene` creates them:

```cpp
Collider* addCollider(Node* node);
Joint* addJoint(Node* node);
Vehicle* addVehicle(Node* node);
Node* createCharacterNode(Node* parent, std::string name);
CharacterController* addCharacter(Node* node);
Node* createClothNode(Node* parent, std::string name);
Node* createRopeNode(Node* parent, std::string name);
Node* createSpringBonesNode(Node* parent, std::string name);
Node* createTailAnimatorNode(Node* parent, std::string name);
Node* createWindNode(Node* parent, std::string name);
Node* createRagdollNode(Node* parent, std::string name);
```

## Units and axes

| Quantity | Convention |
| --- | --- |
| Length | metres |
| Time | seconds |
| Mass | kilograms |
| Force | newtons (N), torque in N·m |
| Angles in the API and in JSON | degrees |
| Gravity | `(0, -9.81, 0)` m/s² by default |
| Up | +Y |
| Handedness | right-handed |
| Forward of a node or camera | -Z |
| Capsule axis | +Y of the shape; the node's rotation turns it |
| Character node | the feet of the capsule |
| Triangle winding of a collision mesh | counter-clockwise seen from outside |

Gravity belongs to the world and is not saved in the scene file:

```cpp
void setGravity(const vector3& gravity);
const vector3& gravity() const;
```

## Stepping

### The fixed step

Physics integrates in fixed steps of 1/60 s (`PhysicsWorld::kStepDt`), one collision step each. A frame runs at most 4 steps (`PhysicsWorld::kMaxTicksPerStep`). The frame time is clamped to 0.25 s before it is counted. Time beyond the 4 steps is dropped, not carried to later frames, so after a long frame the simulation falls behind real time instead of running fast to catch up.

```cpp
static constexpr float kStepDt = 1.f / 60.f;
static constexpr int kMaxTicksPerStep = 4;
```

### Order inside a game frame

1. The nodes of dynamic bodies and characters go back to their simulated pose (`restoreRenderPoses`), so game code reads the simulated pose, not the drawn one.
2. `onUpdate` of the game and of the behaviours runs. A behaviour sets a character's desired velocity here.
3. The fixed ticks of this frame are counted (same 1/60 s, same cap of 4, same 0.25 s clamp).
4. `Scene::update(dt)` runs: animation, then the wind and the tail animators, spring bones, ragdolls, cloth and rope (which hand their pinned points and wind to the world), soft bodies (which move their node and deform its mesh from the last step), particles and the rest. It does not integrate physics in the game.
5. For each counted tick, in order: `onFixedUpdate(1/60)` of the behaviours, then exactly one physics step. A velocity set in `onFixedUpdate` therefore applies to exactly one step, and a vehicle reads its driver input at the start of each step.
6. In a frame with no tick, bodies are still synced to their nodes without integrating, so queries and kinematic bodies see nodes moved this frame.
7. The drawn pose is written to the nodes (`publishRenderPoses`), then `onLateUpdate` runs. A camera that follows a physics object belongs in `onLateUpdate`.

Do not step the `PhysicsWorld` from `onFixedUpdate`; the game does it.

### Interpolation of the drawn pose

Between two steps, the node of a dynamic body or of a character is drawn at `previous + (current - previous) * alpha`, with `alpha` the leftover time divided by 1/60 s and the rotation taken along the short arc. Ragdoll parts are drawn the same way.

The next frame puts the simulated pose back before `onUpdate`. If game code moved the node while it wore the drawn pose, that move is kept and the node's interpolation history is dropped.

### Turning physics off

Two flags of `Scene` decide whether a scene simulates. Both must be true.

```cpp
void setPhysicsEnabled(bool enabled);
bool physicsEnabled() const;
void setPhysicsStepping(bool stepping);
bool physicsStepping() const;
```

- `physicsEnabled` is saved in the scene file as the root key `"physicsEnabled"` (bool, default `true`). The editor's scene settings have a "Physics simulation" checkbox for it, and `set_scene_settings` writes it.
- `physicsStepping` is runtime only and defaults to `true`. The editor sets it to `false`.

When a scene does not simulate, its colliders and characters still follow their nodes, but nothing integrates: no gravity, no write-back, no joints (only their settings exist), and cloth and rope show their rest shape. In the game, a running scene with physics off leaves the shared world: its bodies are removed until it is turned on again. Whether the shared world integrates at all is decided by the startup scene's flags.

When the game is paused the physics steps are skipped and the nodes keep the last drawn pose.

### The editor does not simulate

The editor never integrates physics. Bodies follow the nodes as they are moved, so the wireframes and the queries match the layout, and nothing falls. `Cloth` and `Rope` show their rest shape, joints are not made, behaviours do not run. To see the simulation, run the game.

### Stepping a world yourself

A program that owns a `Scene` outside the game (a test, a tool) can step it directly. A scene that has not joined a shared world integrates inside `Scene::update(dt)`. The lower-level calls are:

```cpp
void step(float dt, Node& root, bool simulate);
void step(float dt, Node* const* roots, int rootCount, bool simulate);
void sync(Node* const* roots, int rootCount, bool simulate);
void tick(Node* const* roots, int rootCount, bool simulate);
void setStepRemainder(float remainder);
void publishRenderPoses();
void restoreRenderPoses();
void resetStepClock();
void setSingleThreaded(bool single);
void reset();
```

- `step` binds and syncs every collider, character and joint under the roots, accumulates `dt` and runs the fixed steps that fit.
- `sync` binds and syncs without integrating.
- `tick` syncs, then integrates exactly one 1/60 s step, ignoring the accumulator. Call `setStepRemainder` after the frame's ticks so interpolation has its fraction. Its last argument, `sameFrame`, is true for a tick that follows another of the same frame, which `frameContacts` goes by.
- `resetStepClock` drops a partial step.
- `setSingleThreaded(true)` runs the solver's jobs on one thread. Normal play uses a thread pool; the web build is always single-threaded.
- `reset` removes every body, character, joint, vehicle, ragdoll and soft body.

## Collision layers

### Layer bits

A layer is one bit of a 32-bit mask. Five layers are built in:

| Index | Name | Constant | Value |
| --- | --- | --- | --- |
| 0 | `Default` | `kLayerDefault` | `1` |
| 1 | `Environment` | `kLayerEnvironment` | `2` |
| 2 | `Characters` | `kLayerCharacters` | `4` |
| 3 | `UI` | `kLayerUI` | `8` |
| 4 | `Hidden` | `kLayerHidden` | `16` |

`kLayerAll` is `0xFFFFFFFF`. A project can add layers up to 32 in total (`kMaxCollisionLayers`); layer `i` has the value `1u << i`.

A collider, character, cloth, rope or ragdoll is on one layer. If its mask has several bits set, the lowest set bit is used. A mask of 0 becomes the object's default layer.

### What collides with what

With no `physics` block in `project.json`:

- `Default`, `Environment` and `Characters` collide with each other and with themselves.
- `UI` and `Hidden` collide with nothing.

A project changes this in Project Settings, Physics tab, or with `set_physics_layers`. The result is stored in `project.json`:

```json
"physics": {
  "layers": ["Default", "Environment", "Characters", "UI", "Hidden", "Projectiles"],
  "matrix": [
    [1, 1, 1, 0, 0, 1],
    [1, 1, 1, 0, 0, 1],
    [1, 1, 1, 0, 0, 1],
    [0, 0, 0, 0, 0, 0],
    [0, 0, 0, 0, 0, 0],
    [1, 1, 1, 0, 0, 1]
  ]
}
```

| Key | Type | Meaning |
| --- | --- | --- |
| `layers` | array of strings | The name of each layer by index. The first five entries are always the built-in names. An empty string is a removed layer: its index stays empty so the bits saved in scenes keep their meaning. |
| `matrix` | array of rows of `0`/`1` (or booleans) | `matrix[a][b]` says whether layer `a` collides with layer `b`. A pair collides if either of its two cells is on. |
| `maxBodies` | number, 1024 to 65536 | How many bodies a world of the project holds. 4096 when the key is absent. Written by hand; the Physics tab keeps it. See How many bodies a world holds. |

Rules for the table:

- A layer name has 1 to 24 characters: letters, digits, spaces, `_` or `-`. Names are compared without case and must be unique.
- The built-in layers cannot be removed or renamed.
- A new layer collides with `Default`, `Environment`, `Characters` and itself. The same applies to custom layers of a file that has `layers` but no `matrix`.
- The table is global to the process. The game reads it when it opens the project.

From code (`Layer.h`):

```cpp
const CollisionLayerTable& collisionLayers();
void setCollisionLayers(CollisionLayerTable table);
bool collisionLayersCollide(int a, int b);
int findCollisionLayer(const std::string& name);      // -1 when the name is not a live layer
const char* collisionLayerName(int index);
```

`findCollisionLayer` returns an index; the mask for a setter or a query is `1u << index`.

The collision table applies to bodies, characters, cloth and rope. Queries do not use it: a query takes a `layerMask` and reports whatever is on those layers, `UI` and `Hidden` included.

## Collider

A `Collider` gives its node a body in the physics world. A node can carry several colliders, each its own body. A node cannot have both a `Collider` and a `CharacterController`: the second one is refused with an error in the log.

### Shapes

| `ColliderShape` | JSON `shape` | Size comes from | Notes |
| --- | --- | --- | --- |
| `Box` | `"box"` | `halfExtents` | Full size is twice the half extents. |
| `Sphere` | `"sphere"` | `radius` | |
| `Capsule` | `"capsule"` | `radius`, `height` | `height` is the total height, caps included. Its axis is the shape's Y. |
| `Mesh` | `"mesh"` | `mesh` (a mesh id of the scene) | Triangle mesh in the node's local space. Always static. |
| `HeightField` | not loadable | `setHeightField` | Made by a terrain object at run time. Always static. |

A capsule's height is kept at `2 * radius + 0.002` or more (`capsuleMinTotalHeight(radius)`), so the cylinder between the caps never vanishes.

A collision mesh may have at most 100000 triangles and 200000 vertices. A mesh that is empty, is not a triangle list, has an index past its vertices, or exceeds those numbers gets no body and an error in the log. When the mesh's content changes, its body is rebuilt.

`setCollisionMeshLarge(true)` raises those numbers to 2000000 triangles and 1500000 vertices (`Collider::kLargeMeshTriangles`, `kLargeMeshVertices`). It is off by default and is not in the scene file. A scene turns it on for the colliders it makes of a tile map's solid tiles, whose mesh is one box for each run of tiles and follows the size of the map. A larger mesh takes longer to build each time it changes.

A mesh with a virtualized form (`.mhvmesh`) is usually over those numbers. With `meshCoarse` (`setCollisionMeshCoarse`, Coarse form in the collider's inspector, `meshCoarse` of `set_collider`) the collider is made of the file's coarse form instead, a fiftieth of the triangles (a thousand at least). Whoever sets the mesh from code passes the one `Scene::colliderMesh(id, coarse)` gives; a scene file's is found when the scene loads.

A height field needs at least 4 x 4 samples. Samples are world Y heights in row-major order (`z * N + x`).

### JSON

A collider is an entry of a node's `objects` array:

```json
{
  "type": "collider",
  "shape": "box",
  "halfExtents": [10, 0.5, 10],
  "motion": "static",
  "isTrigger": false,
  "friction": 0.5,
  "restitution": 0
}
```

| Key | Type | Default | Meaning |
| --- | --- | --- | --- |
| `type` | string | required | `"collider"` |
| `shape` | string | `"box"` | `"box"`, `"sphere"`, `"capsule"` or `"mesh"`. `"heightfield"` and unknown names log an error and the object is skipped. |
| `halfExtents` | `[x, y, z]` | `[0.5, 0.5, 0.5]` | Box half size, metres. |
| `radius` | number | `0.5` | Sphere and capsule. |
| `height` | number | `1.8` | Capsule total height. |
| `mesh` | string | `""` | Mesh id, for `"shape": "mesh"`. An id that is not in the scene logs an error; the id is kept. |
| `meshCoarse` | bool | `false` | The collider is made of the coarse form of the mesh's virtualized file (`.mhvmesh`, `docs/mesh-format.md`), not of the authored mesh. A mesh with no such file keeps the authored mesh and logs a warning. |
| `motion` | string | `"static"` | `"static"`, `"kinematic"` or `"dynamic"`. |
| `isTrigger` | bool | `false` | The body is a sensor. |
| `friction` | number | `0.5` | |
| `restitution` | number | `0` | Bounce. |
| `mass` | number | absent | Kilograms, greater than 0. Absent: mass comes from the shape's volume at density 1000 kg/m³. |
| `ccd` | bool | `false` | Continuous collision, for dynamic bodies. |
| `contactReports` | bool | `false` | Its contacts are in `PhysicsWorld::contacts`. See Contacts. |
| `lockRotationX`, `lockRotationY`, `lockRotationZ` | bool | `false` | The body does not spin around that world axis. |
| `planar` | bool | `false` | A dynamic body stays on the world XY plane. |
| `oneWay` | bool | `false` | Solid from above only. |
| `layer` | unsigned integer | `1` | Layer mask (`1u << index`). |
| `center` | `[x, y, z]` | `[0, 0, 0]` | Shape centre in the node's space. |
| `rotation` | `[x, y, z]` | `[0, 0, 0]` | Shape rotation in the node's space, Euler degrees in YXZ order. |

Saving writes `type`, `shape`, `halfExtents`, `radius`, `height`, `motion`, `isTrigger`, `friction` and `restitution` always, and the other keys only when they differ from their default.

Linear and angular damping are not in the scene file. A loaded collider has the defaults (0.05 each); set them from code.

### C++ interface

```cpp
enum class ColliderShape { Box, Sphere, Capsule, HeightField, Mesh };
enum class MotionType { Static, Kinematic, Dynamic };

void setShape(ColliderShape shape);
ColliderShape shape() const;
void setHalfExtents(const vector3& halfExtents);
const vector3& halfExtents() const;
void setRadius(float radius);
float radius() const;
void setHeight(float height);
float height() const;
void setHeightField(std::vector<float> samples, int sampleCount, float sampleSpacing);
void setCollisionMesh(const std::string& id, Mesh* mesh);
const std::string& collisionMeshId() const;
Mesh* collisionMesh() const;
void setCollisionMeshCoarse(bool coarse);
bool collisionMeshCoarse() const;

void setMotionType(MotionType type);
MotionType motionType() const;
void setMassOverride(float mass);
void clearMassOverride();
bool hasMassOverride() const;
float massOverride() const;
void setCcd(bool ccd);
bool ccd() const;
void setContactReports(bool on);
bool contactReports() const;

void setTrigger(bool trigger);
bool isTrigger() const;
void setPlanar(bool planar);
bool planar() const;
void setOneWay(bool oneWay);
bool oneWay() const;
void setLayer(std::uint32_t layer);
std::uint32_t layer() const;

void setFriction(float friction);
float friction() const;
void setRestitution(float restitution);
float restitution() const;
void setLinearDamping(float linearDamping);
float linearDamping() const;
void setAngularDamping(float angularDamping);
float angularDamping() const;
void setLockRotation(int axis, bool locked);   // axis 0, 1, 2 = X, Y, Z
bool lockRotation(int axis) const;

void setCenter(const vector3& center);
const vector3& center() const;
void setEulerDegrees(const vector3& eulerDegrees);
const vector3& eulerDegrees() const;
quaternion localRotation() const;
```

Every setter except the two damping setters and `setOneWay` rebuilds the body at once. Damping is applied to the existing body. Rebuilding because the node's scale or the mesh changed keeps a dynamic body's velocity.

Sizes (`halfExtents`, `radius`, `height`, height field spacing) are clamped to 0.0001 to 10000. A mass override is clamped to 0.001 to 1000000; `setMassOverride` with a value that is not positive clears the override.

### Static, kinematic, dynamic

- **Static** bodies do not move by themselves. If the node moves, the body is placed at the new pose.
- **Kinematic** bodies follow their node: each sync places the body at the node's pose. Physics never moves the node. The body is placed, not driven with a velocity.
- **Dynamic** bodies are moved by physics, and physics writes their pose to the node after every step.

Mesh and height field colliders are always static. Asking for another motion logs "triangle meshes stay static" and keeps static.

### Mass

A dynamic or kinematic body's mass comes from its shape's volume at density 1000 kg/m³, unless `mass` is set. With a mass override, the inertia is still computed from the shape. Static bodies ignore mass.

### Continuous collision

`ccd` makes a dynamic body sweep its shape along its motion each step (a linear cast), so a small fast body does not pass through a thin wall. Static and kinematic bodies ignore it.

### Contacts

A body that asks is told what it meets. `contactReports` on a collider, or `CompoundDesc::contactReports` on a compound, puts each contact that begins into `PhysicsWorld::contacts()`:

```cpp
for (const mh::PhysicsContact& contact : scene.physics().contacts())
{
    // contact.node asked; contact.other is what it met (null when nothing has a node there).
    if (contact.impulse > 2000.f) { /* something heavy landed on contact.other */ }
}
```

| Field | Meaning |
| --- | --- |
| `node`, `other` | The node behind the body that asked and the one behind what it met: a collider's, a character's, a compound's owner. |
| `compound`, `part`, `otherCompound`, `otherPart` | For a side that is a compound, its id and the tag of the part that touched. 0 otherwise. |
| `point`, `normal` | Where they touched, and the unit vector from the one that asked toward the other. |
| `speed` | How fast they came together along the normal, in metres a second. |
| `impulse` | The impulse that stops them, in newton seconds: about the mass that hit times the speed it lost. 250 kg landing at 6.3 m/s give about 1570. |

- `contacts()` holds the contacts that began in the ticks of the last `step`, or in the last `tick`, and is made again by the next one. The player runs `tick`, none, one or several a frame, so there the list is the last tick's: a behaviour that reads it in `onFixedUpdate` sees each contact once.
- `frameContacts()` is the list for what reads once a frame, such as `onUpdate`: the contacts of every tick of the last frame, and none after a frame that ran no tick. After a `step` it is the same list as `contacts()`.
- Only the beginning of a contact is told: a body that rests on another tells once.
- When both bodies ask there are two entries, each with itself first and the normal its own way.
- A character is not a body: when one meets a body that asks, the entry has the body first and the character's node as `other`, with the impulse of the body's mass against the character's.
- A trigger tells none.

### How many bodies a world holds

A world is made for 4096 bodies unless the project's `physics.maxBodies` says otherwise (1024 to 65536). A collider, each part of a ragdoll, a soft body and a compound take one each. A body the world has no room for is not made, and the log says so. `PhysicsWorld::setCapacity` sets it from code, for the worlds made after the call.

### Compounds

A compound is a body made of boxes and convex hulls with no collider and no node behind it, made by a call and known by an id, as a ragdoll is. A `Destructible` stands and falls with them.

```cpp
mh::CompoundPart parts[2];
parts[0].position = {0.f, 0.5f, 0.f};          // a box of half a metre each way, by default
parts[0].tag = 1;
parts[1].position = {1.f, 0.5f, 0.f};
parts[1].hull = points;                         // or the convex hull of some points
parts[1].hullCount = pointCount;
parts[1].tag = 2;
mh::CompoundDesc desc;
desc.parts = parts;
desc.partCount = 2;
desc.owner = node;                              // what a ray and a contact name
const std::uint32_t id = scene.physics().createCompound(desc);
```

- A static compound (the default) costs the world one body however many parts it has. `removeCompoundPart(id, tag)` takes one part out; with the last one gone the compound is still alive and nothing meets it. What rested on a part that goes stays asleep until `wakeBodiesInBox` wakes it.
- A dynamic one (`dynamic = true`) falls, is pushed and comes to rest. Its mass is its parts' volume times `density` (1000 kg a cubic metre by default). `compoundPose`, `compoundVelocity`, `setCompoundVelocity`, `compoundSleeping` and `compoundMass` read and move it. `compoundDrawPose` gives where to draw it: between where it was before the last tick and after it, by how far the frame is into the next one, as the node of a body is drawn.
- A ray that hits one gives the owner as `PhysicsHit::node`, the id as `compound` and the tag of the part as `part`. A compound with no owner is found by no ray or overlap.
- `destroyCompound(id)` takes it out. `reset` destroys all of them. Whoever made one destroys it before its owner goes.
- A compound is not in the scene file and is not counted by `bodyCount`; `compoundCount` counts them.

### Height sheets

A height sheet is a static sheet of ground given as heights on a square grid, with no collider and no node behind it. A scene's rubble stands as sheets when its heap is ground (`docs/destruction.md`).

```cpp
std::vector<float> heights(8 * 8, 1.f);          // world Y, row after row along Z
heights[3 * 8 + 3] = mh::kNoHeight;              // no ground at that one
mh::HeightSheetDesc desc;
desc.origin = {-3.5f, 0.f, -3.5f};               // where the first height is; y is not read
desc.spacing = 1.f;                              // metres from one height to the next
desc.heights = heights.data();
desc.side = 8;
desc.layer = mh::kLayerDefault;
desc.owner = node;                               // what a ray and a contact name
const std::uint32_t id = scene.physics().createHeightSheet(desc);
```

- To everything else a sheet is a static compound with no parts. Its id is one of theirs: `compoundAlive`, `destroyCompound` and `compoundCount` take it, a ray that hits it gives the id in `PhysicsHit::compound` with `part` 0, and `raycastGround` passes through it. `isHeightSheet(id)` tells it from the others.
- Ground is a triangle of three heights. Where a height is `kNoHeight` the triangles that touch it are open. `createHeightSheet` answers 0 when no height is ground and when the world is full.
- A sheet stops what comes down on it and holds up what is on it. What is under it passes up through it, a body as a character: nothing is shut in below. A ray from under it passes through it as well.
- `setHeightSheet(id, heights)` gives it other heights at the same places. What rests on it is not woken: `wakeBodiesInBox` does that. It answers false, and leaves the sheet as it was, when no height is ground.
- `heightSheetAt(id, x, z, height)` gives how high its ground is under a point, false where it has none.
- `liftOntoHeightSheet(id, floors)` puts on the sheet what is inside it: every character, every dynamic body of a collider and every dynamic compound over whose own underside the sheet's ground stands more than 5 cm, at its middle or at one of four places about it, is moved straight up until it stands on it, and woken. What rests on a slope of the sheet is not inside it. `floors`, when given, is a height for each of the sheet's: what is more than half a metre under the lowest of the four round it is under what the sheet lies on, not inside the sheet, and stays. What has something in the way over it stays too (a floor, a box that rests on it), and so does what a joint holds. What it rests on or leans against, a little sunk into it, is not in the way. A body is looked at where its node is: one that was moved since the last step is taken there first. It answers how many it moved. Call it between steps.

### Rotation locks and planar bodies

`lockRotationX/Y/Z` stop a dynamic body from spinning around that world axis; translation stays free. Static and kinematic bodies ignore the locks.

`planar` keeps a dynamic body on the world XY plane: it moves in X and Y and spins only around Z. With `planar`, the X and Y locks have no further effect and `lockRotationZ` still applies.

### One-way platforms

A `oneWay` collider is solid from above. A body or a character that comes from below passes through; a contact on its side stays solid. Triggers ignore `oneWay`. Ray casts still hit a one-way collider; `raycast` and `raycastStatic` say so in `PhysicsHit::oneWay`.

### Velocity and damping of a body

```cpp
bool tryGetBodyVelocity(const Collider& collider, vector3& linear, vector3& angular) const;
void setBodyVelocity(Collider& collider, const vector3& linear, const vector3& angular);
void setBodyDamping(Collider& collider, float linear, float angular);
```

- `tryGetBodyVelocity` and `setBodyVelocity` work on dynamic bodies only. `tryGetBodyVelocity` returns false when the collider is not dynamic or has no body in the world yet. `setBodyVelocity` wakes the body.
- Linear velocity is in m/s. Set it in `onFixedUpdate` so it applies once per step.
- Damping follows `dv/dt = -c * v` and `dw/dt = -c * w`. `Collider::setLinearDamping` and `setAngularDamping` store the value and apply it; the stored value survives body rebuilds. Negative values become 0.

There is no call to apply a force or an impulse; a game changes a body's velocity.

### Triggers

A collider with `isTrigger` is a sensor: it detects overlaps and blocks nothing. Bodies pass through it, characters walk through it, and friction and restitution do not apply.

There is no trigger event. A game polls what overlaps:

```cpp
void PhysicsWorld::overlappingTriggers(const Node* node, std::vector<Node*>& out) const;
const std::vector<Node*>& CharacterController::triggerOverlaps() const;
```

- `overlappingTriggers(node, out)` fills `out` with the nodes that touch a sensor on `node`, or, when `node` is not a sensor, the sensor nodes that `node` touches. Each node appears once. The list is as of the last physics step.
- `triggerOverlaps()` is the same list for a character's node, refreshed every step.
- To get enter and exit, compare this frame's list with the last one.

An overlap is recorded between a sensor and a body that is not a sensor. Two sensors do not register each other, and two colliders of the same node do not either. The layers of the two must collide. A static sensor does not detect static bodies.

Ray casts hit sensors unless `ignoreSensors` is passed. Shape casts and `overlapSphere` report sensors too.

## Bodies and node transforms

### From node to body

The body's pose is the node's world position and rotation, plus the collider's `center` (multiplied by the node's world scale) and `rotation`.

Before each step, and in a frame with no step, every collider under the stepped roots is synced:

- A body is created for a collider that has none. Colliders created or loaded at run time enter the world at the next step or sync; a query made before that step does not see them.
- A node whose world transform has not changed since the last sync is skipped.
- If the node's world scale or the mesh content changed, the body is rebuilt.
- Static and kinematic bodies are placed at the node's pose.
- A dynamic body is placed at the node's pose only when the two differ by more than 0.0001 (metres, or the same amount in rotation alignment). So setting the position of a dynamic body's node teleports the body; its velocity is kept.

### From body to node

After each step, the pose of every dynamic body is written to its node, converted to the parent's space. Scale is never written. Character nodes are written the same way.

### Scale

Sizes are authored in metres at node scale 1 and multiplied by the node's world scale.

- Box and mesh: non-uniform scale is allowed.
- Sphere and capsule: a non-uniform scale logs an error once and the largest axis is used for all three.
- A zero or negative scale (a mirrored node) gives no body and logs "non-positive scale".
- A character ignores node scale; a scale further than 1% from 1 logs "node scale is ignored" once.

### Removing bodies

A body leaves the world when its collider is detached or destroyed, when the node is destroyed, or when its node becomes inactive; activating the node puts it back with zero velocity.

## Character controller

A `CharacterController` is a capsule that walks: it slides along walls, climbs steps, sticks to the floor going down and stands on slopes up to a limit. It is not a rigid body: physics does not push it around, and the engine applies gravity to it.

The node's position is the capsule's feet. A mesh for the character goes on a child at local `(0, 0, 0)` with its feet at the origin.

### JSON

```json
{
  "type": "character",
  "radius": 0.3,
  "height": 1.8,
  "maxSlope": 50
}
```

| Key | Type | Default | Meaning |
| --- | --- | --- | --- |
| `type` | string | required | `"character"` |
| `radius` | number | `0.3` | Capsule radius, metres. |
| `height` | number | `1.8` | Total height, caps included. |
| `maxSlope` | number | `50` | Steepest slope it stands on, degrees. Clamped to 0 to 89. |
| `planar` | bool | `false` | Moves in X and Y only; Z stays where the node is. |
| `layer` | unsigned integer | `4` (`kLayerCharacters`) | Layer mask. |

`radius` and `height` are clamped to 0.0001 to 10000. A height shorter than `2 * radius` logs "height is shorter than the hemispheres".

### What a game calls

```cpp
void setRadius(float radius);
float radius() const;
void setHeight(float height);
float height() const;
void setMaxSlopeDegrees(float degrees);
float maxSlopeDegrees() const;
void setLayer(std::uint32_t layer);
std::uint32_t layer() const;
void setPlanar(bool planar);
bool planar() const;

void setDesiredVelocity(const vector3& velocityMetersPerSec);
const vector3& desiredVelocity() const;

bool onGround() const;
vector3 velocity() const;
vector3 groundNormal() const;
const std::vector<Node*>& triggerOverlaps() const;
```

A game moves a character only by its desired velocity, in m/s, world space:

- X and Z are the walk. They are taken as they are: there is no acceleration or air control model, so the game shapes them.
- Y is read only when it is positive: the character takes that speed upward, from the floor or in the air. That is a jump. Set it for one update and back to 0, or the character keeps rising.
- A negative Y does nothing. Gravity makes the character fall; the game does not apply it.
- The value stays until it is set again.

Each physics step, per character:

1. If the game moved or turned the node since the last step, the character goes there. Setting the node's position is how to teleport a character.
2. The velocity is built: on the ground, the ground's velocity plus the walk plus one step of gravity (so a character rides a moving platform); in the air, the walk in X and Z, the current vertical speed, plus gravity.
3. The character moves, with a step-up of 0.4 m and a stick-to-floor step-down of 0.5 m.
4. The node gets the new pose, and `onGround()`, `velocity()`, `groundNormal()` and `triggerOverlaps()` are refreshed.

The character's rotation is the node's rotation. Physics never turns it; a game turns the node.

A planar character moves in X and Y. Its Z is the node's Z, and gravity still pulls along -Y. The Z of the desired velocity is ignored.

### How a character meets other bodies

- It collides with the layers its own layer collides with.
- It passes through triggers and records them in `triggerOverlaps()`.
- It passes up through one-way colliders and stands on them.
- It carries an inner body, a capsule of 85% of its radius, on its own layer. That body is what ray casts, shape casts and overlaps hit, what triggers detect, and what dynamic bodies bump into. The `PhysicsHit::node` of such a hit is the character's node.
- It does not collide with the parts of its own ragdoll.

## Joints

A `Joint` ties the body of its node to the body of another node, or to the world. It goes on the node that has the `Collider`; at least one of the two bodies must be dynamic. A node can carry several joints.

The pose the two bodies have when the scene starts simulating is the joint at rest: angle 0, travel 0. The anchor and the axis are in the joint's node space.

A joint is made as soon as both bodies are in the world and the scene simulates, and made again when either body is rebuilt. Nothing has to be called. If it cannot be made (the other node is not found, neither body is dynamic), the reason is logged and it is tried again 20 steps later.

### Kinds

| `Joint::Kind` | JSON `kind` | Movement |
| --- | --- | --- |
| `Fixed` | `"fixed"` | None: the two are welded. |
| `Hinge` | `"hinge"` | Turns around the axis through the anchor (a door, a wheel). |
| `Ball` | `"ball"` | Turns freely around the anchor (a chain link). |
| `Cone` | `"cone"` | Swings inside a cone around the axis and twists within limits (a shoulder). |
| `Slider` | `"slider"` | Moves along the axis without turning (a piston, a drawer). |
| `Distance` | `"distance"` | Keeps the two anchors within a distance (a rope that holds, a spring). |

### JSON

| Key | Type | Default | Meaning |
| --- | --- | --- | --- |
| `type` | string | required | `"joint"` |
| `kind` | string | `"hinge"` | One of the names above. An unknown name logs an error and keeps hinge. |
| `other` | string | `""` | The other node: names joined by `/` from the scene root, or a lone name, looked for anywhere in the scene. Empty ties the body to the world. |
| `anchor` | `[x, y, z]` | `[0, 0, 0]` | Where the joint is, in this node's space. |
| `otherAnchor` | `[x, y, z]` | `[0, 0, 0]` | Distance only: the point on the other node, in its space (in the world with no other). |
| `axis` | `[x, y, z]` | `[0, 1, 0]` | Hinge: what it turns around. Slider: where it slides. Cone: the middle of the cone. A zero axis is taken as Y. |
| `limits` | bool | `false` | Turns the limits on. |
| `limitMin`, `limitMax` | number | `-45`, `45` | Hinge: degrees each way from rest. Slider: metres. Cone: degrees of twist. Distance: the shortest and the longest distance. Min is at most 0 and max at least 0, except on Distance. |
| `swing` | number | `45` | Cone: how far it swings from the axis, degrees, 0 to 180. |
| `springFrequency` | number | `0` | Hz. Makes the limits soft (Hinge, Slider) or the whole joint a spring (Distance). 0 is rigid. |
| `springDamping` | number | `0.5` | 0 rings, 1 does not overshoot. |
| `friction` | number | `0` | Resistance with no motor: N·m on Hinge and Cone, N on Slider. |
| `motor` | string | `"off"` | `"off"`, `"velocity"` or `"position"`. Hinge and Slider. |
| `motorTarget` | number | `0` | Velocity: degrees per second or metres per second. Position: degrees or metres. |
| `motorForce` | number | `0` | The most the motor pushes: N·m on Hinge, N on Slider. 0 is as much as it takes. |
| `collide` | bool | `false` | Whether the two jointed bodies still collide with each other. |
| `breakForce` | number | `0` | Newtons. 0 never breaks. |

A Distance joint with `limits` off keeps the distance it starts with. Saving writes only the keys the kind reads.

### C++ interface

```cpp
void setKind(Kind kind);
void setOther(const std::string& other);
void setAnchor(const vector3& anchor);
void setOtherAnchor(const vector3& anchor);
void setAxis(const vector3& axis);
void setLimits(bool limits);
void setLimitMin(float value);
void setLimitMax(float value);
void setSwing(float degrees);
void setSpringFrequency(float hertz);
void setSpringDamping(float damping);
void setFriction(float friction);
void setMotor(Motor motor);
void setMotorTarget(float target);
void setMotorForce(float force);
void setCollide(bool collide);
void setBreakForce(float newtons);
bool broken() const;
void repair();
bool built() const;
float value() const;
```

Each setter has a getter of the same name without `set` (`kind()`, `other()`, `anchor()`, `limitMin()`, `motorTarget()` and so on).

- `built()` is true while the joint exists in the world.
- `value()` is the hinge's angle in degrees or the slider's travel in metres, from rest; 0 for the other kinds and when not built.
- `setMotorTarget` may be called every frame; it does not rebuild the joint.
- Changing the kind, the other node, an anchor or the axis takes the rest pose again from where the bodies are at that moment.

### Breaking

A joint with `breakForce` above 0 breaks when the force that holds its anchors together passes that many newtons. A 10 kg body hanging still pulls with about 98 N.

When it breaks, the node's local event bus gets `"jointBroken"`; its `EventArgs` has `"joint"`, the index of the joint among the node's joints. A broken joint stays out of the world until `repair()` is called or the scene starts simulating again.

## Vehicle

A `Vehicle` is a car, a truck or a three-wheeler: a body on wheels with suspension, an engine, a gear box and steering. It goes on the node that has a dynamic `Collider`, which is the chassis. The wheels are not bodies: each is a cast from the chassis down to the ground, held up by a spring.

The vehicle's forward is the node's -Z, its up is +Y and its right is +X.

A vehicle is made as soon as its chassis body is in the world and the scene simulates, and made again when the body is rebuilt or one of the vehicle's settings changes. Nothing has to be called. If it cannot be made (no collider, a collider that is not dynamic, no wheels), the reason is logged and it is tried again 20 steps later. Being made again puts the engine back at idle in its first state.

`Scene::addVehicle(node)` returns the node's vehicle, and makes one when the node has none: four wheels at the corners of the node's box collider (`fillCar`), the front pair steering 35 degrees, the rear pair driven and with the hand brake.

### Wheels

Each wheel is a `VehicleWheel`. Lengths are metres whatever the scale of the nodes.

| Key | Type | Default | Meaning |
| --- | --- | --- | --- |
| `node` | string | `""` | The node that shows the wheel: a name, or names joined by `/` from the scene root. A lone name is looked for under the vehicle's node first. In Play the vehicle moves and turns this node and keeps its scale. Empty shows nothing. |
| `position` | `[x, y, z]` | `[0, 0, 0]` | The centre of the wheel as it is modelled, in the vehicle node's space. |
| `radius` | number, metres | `0.35` | At least 0.01. |
| `width` | number, metres | `0.25` | At least 0.01. |
| `suspensionUp` | number, metres | `0.1` | How far the wheel moves up from `position`. |
| `suspensionDown` | number, metres | `0.2` | How far it moves down. |
| `springFrequency` | number, Hz | `1.5` | 1 to 2 is a road car, 3 and more a race car. |
| `springDamping` | number | `0.5` | 0 keeps bouncing, 1 settles without overshooting. |
| `steer` | number, degrees | `0` | The most this wheel steers, 0 to 89. 0 does not steer. |
| `driven` | bool | `false` | The engine turns it. |
| `brakeTorque` | number, N·m | `1500` | The brake pedal on this wheel. |
| `handBrakeTorque` | number, N·m | `0` | The hand brake on this wheel. |
| `grip` | number | `1` | Multiplies the tyre's friction. 1 is a road tyre on a road; below 1 slides. |

`suspensionUp + suspensionDown` is at least 0.01. A vehicle has at most 16 wheels (`Vehicle::kMaxWheels`).

A wheel left of the middle (`position.x` below 0) and one right of it whose `position.z` differs by less than a wheel radius are an axle. An axle has an anti-roll bar, and a differential when either wheel is driven. A driven wheel with no partner has a differential of its own. The engine's torque is shared equally among the differentials.

The node of a wheel is moved in the world every frame: up and down with the suspension, turned around the vehicle's up by the steering and around its right by the rolling. The rotation the wheel node has, relative to the vehicle, when play starts is its rest, so a wheel modelled along any axis keeps its orientation. Between two physics steps the wheel is drawn blended, as the chassis is. The node may be anywhere in the scene except the vehicle's own node or one above it.

### JSON

| Key | Type | Default | Meaning |
| --- | --- | --- | --- |
| `type` | string | required | `"vehicle"` |
| `maxTorque` | number | `500` | N·m, the most the engine gives. |
| `minRpm` | number | `1000` | Where the engine idles. |
| `maxRpm` | number | `6000` | Where it tops. |
| `automatic` | bool | `true` | The gear box changes gear by itself and reverses on a negative throttle. |
| `gearRatios` | array of numbers | `[2.66, 1.78, 1.3, 1, 0.74]` | Engine turns per turn of the gear box's output, first gear first. At most 12 (`Vehicle::kMaxGears`). |
| `reverseRatio` | number | `2.9` | The reverse gear. |
| `shiftUpRpm` | number | `4000` | Automatic: above it, the next gear. |
| `shiftDownRpm` | number | `2000` | Automatic: below it, the gear before. |
| `differentialRatio` | number | `3.42` | Turns of the gear box's output per turn of the wheels. |
| `limitedSlip` | number | `1.4` | How much faster one wheel of an axle may turn than the other before all the torque goes to the slower one. At least 1, which locks the two together. |
| `antiRoll` | number | `1000` | N/m of the bar between the two suspensions of an axle. 0 is none. |
| `maxTilt` | number | `180` | Degrees the vehicle may lean from upright, 1 to 180. 180 lets it roll over. |
| `centerOfMass` | `[x, y, z]` | `[0, 0, 0]` | Metres the centre of mass is moved from the middle of the collider, along the node's axes. The mass does not change, and the joints that hold the body stay at their anchors. The body is harder to turn the farther the centre goes, which makes the springs a little stiffer: the vehicle rests a few centimetres higher, unless `keepInertia` is on. |
| `keepInertia` | bool | `false` | With the centre of mass moved, the body's inertia stays the collider's own and is not counted from the new centre: the vehicle rests where it does with the centre in the middle, and two vehicles tied by a joint stand level whatever centre each has. Written when it is true. |
| `wheelCast` | string | `"cylinder"` | `"cylinder"` casts the wheel's shape; `"ray"` casts one ray down the middle of the wheel. |
| `wheels` | array of objects | `[]` | The wheels, with the keys of the table above. |

The driver's input and the gear are not saved.

### C++ interface

```cpp
enum class WheelCast { Ray, Cylinder };

void setWheels(std::vector<VehicleWheel> wheels);
const std::vector<VehicleWheel>& wheels() const;
void fillCar(const vector3& center, const vector3& halfExtents);
Node* wheelNode(int index) const;
int wheelPositionsFromNodes();

void setMaxTorque(float torque);
void setMinRpm(float rpm);
void setMaxRpm(float rpm);
void setAutomatic(bool automatic);
void setGearRatios(std::vector<float> ratios);
void setReverseRatio(float ratio);
void setShiftUpRpm(float rpm);
void setShiftDownRpm(float rpm);
void setDifferentialRatio(float ratio);
void setLimitedSlip(float ratio);
void setAntiRoll(float stiffness);
void setMaxTilt(float degrees);
void setCenterOfMass(const vector3& offset);
void setKeepInertia(bool keep);
void setWheelCast(WheelCast cast);

void setInput(float throttle, float steer, float brake, float handBrake);
void setGear(int gear);
int gear() const;
float rpm() const;
float speed() const;
bool built() const;
bool wheelState(int index, VehicleWheelState& out) const;
```

Each setter of a setting has a getter of the same name without `set`; `throttle()`, `steer()`, `brake()` and `handBrake()` return the last input.

- `setInput` takes the throttle from -1 to 1, the steering from -1 (left) to 1 (right) and the two brakes from 0 to 1; values outside are clamped. It may be called every frame and does not rebuild the vehicle. The input stays until it is set again.
- On an automatic a negative throttle brakes while the vehicle moves forward and then reverses.
- `setGear` is for a vehicle that is not automatic: -1 reverse, 0 neutral, 1 first. `gear()` is the gear the box is in.
- `speed()` is metres per second along the vehicle's forward, negative going backwards. `rpm()` is the engine's. Both are 0 while not built.
- `built()` is true while the vehicle exists in the world.
- `wheelPositionsFromNodes()` puts every wheel that has a node where that node is, and returns how many it moved.
- Any other setter drops the vehicle; the next step makes it again.

`wheelState` fills a `VehicleWheelState` from the last physics step and returns false for an index out of range or while not built:

| Field | Meaning |
| --- | --- |
| `contact` | The wheel touches something. |
| `contactPoint`, `contactNormal` | Where, in the world. Valid with `contact`. |
| `contactNode` | The node of the collider it stands on; null for none. |
| `compression` | 0 with the suspension fully stretched, 1 fully pressed. |
| `load` | Newtons the suspension pushes with: the weight this wheel carries. |
| `steer` | Degrees, positive to the left. |
| `spin`, `spinSpeed` | Degrees the wheel has turned around its axle (0 to 360) and degrees per second. Positive rolls the vehicle forward. |
| `slip` | How much faster (positive) or slower the tyre turns than the ground passes under it, as a fraction of the ground's speed: 0 grips, 1 and more spins, -1 is locked. |
| `sideSlip` | Degrees between where the wheel points and where it moves. |

### What collides

The wheel casts use the layer of the chassis collider: a wheel stands on whatever that layer collides with. They skip triggers, soft bodies and the vehicle's own body. Only the chassis collides as a body, so a wheel does not push a dynamic body aside, and a wheel does not stand on a `CharacterController`.

## Ragdoll

A `Ragdoll` makes a character fall limp. It goes on the character's node or on a node under it. The bones it lists become capsule bodies tied by joints, and while it is active physics moves those bones in place of the animation.

### How the parts are made

- The character is the nearest node up that has an `Animator` on it or on a child. Bones are found by name under it.
- Each part is a capsule from its bone to the next listed bone below it, or to the bone's first child. A bone with several listed bones below it, like the hips, is a ball.
- A part is tied to the listed bone above it by a cone joint, or by a hinge for an elbow or a knee.
- The first listed bone found above all the others is the root. The character's node follows it, so the node is where the body ends up.
- The mass is shared among the parts by their size.
- Parts are bodies with no `Collider` behind them: queries do not report them.

### Going limp and getting up

- `setActive(true)` makes the bodies. Each starts with the speed its bone had in the animation, plus any `push`. The Animator's clip is held still.
- `setActive(false)` removes the bodies. Over `blendTime` seconds each bone goes from where the fall left it to where the animation has it, and the character's node goes to the ground under the body (a ray down from the root finds it). Set a get-up clip on the Animator before turning it off.
- The character's own collider or character controller does not collide with the parts but still collides with the world; the game turns it off if it should not.
- A ragdoll saved active starts limp.

### JSON

| Key | Type | Default | Meaning |
| --- | --- | --- | --- |
| `type` | string | required | `"ragdoll"` |
| `mass` | number | `70` | The whole body, kg. At least 0.1. |
| `friction` | number | `0.6` | |
| `layer` | unsigned integer | `1` | Layer mask of the parts. |
| `selfCollide` | bool | `false` | False: parts pass through each other. True: all collide except a part and its parent. |
| `blendTime` | number | `0.4` | Seconds to get up. 0 snaps. |
| `active` | bool | `false` | Limp when the scene starts. |
| `bones` | array of objects | `[]` | The bones that become bodies. |

Each entry of `bones`:

| Key | Type | Default | Meaning |
| --- | --- | --- | --- |
| `bone` | string | required | The bone's name. |
| `radius` | number | `0.08` | Half the thickness of its capsule, metres. |
| `swing` | number | `40` | Cone: how far it leans from where it starts, degrees. |
| `twist` | number | `20` | Cone: how far it twists each way, degrees. |
| `hinge` | bool | `false` | A hinge in place of the cone. |
| `axis` | `[x, y, z]` | `[1, 0, 0]` | Hinge axis, in the bone's own space. Read only with `hinge`. |
| `min`, `max` | number | `-5`, `140` | Hinge range in degrees; 0 is the pose it has when it goes limp. Read only with `hinge`. |

### C++ interface

```cpp
void setBones(std::vector<RagdollBone> bones);
const std::vector<RagdollBone>& bones() const;
int fillHumanoid();
void setMass(float mass);
void setFriction(float friction);
void setLayer(std::uint32_t layer);
void setSelfCollide(bool selfCollide);
void setBlendTime(float seconds);
void setActive(bool active);
bool active() const;
void push(const vector3& velocity);
bool simulating() const;
bool gettingUp() const;
int partCount() const;
```

- `fillHumanoid()` fills the list from the character's bone names for a humanoid named the usual way (`Hips`, `Spine`, `Head`, `LeftArm`, `LeftForeArm`, `LeftUpLeg`, `LeftLeg`..., with any prefix), with hinges for the forearms and the lower legs. It returns how many bones it found and leaves the list alone when it finds no hips. A ragdoll whose list is empty when it goes limp calls it itself.
- `push(velocity)` adds metres per second to every part: the blow that knocks the character down. Called before the bodies exist, it is kept and given when they are made.
- `simulating()` is true while the bodies exist; `gettingUp()` while the bones blend back.

## Cloth

A `Cloth` is a sheet that hangs from its node, or a tube around it. Its pinned points go with the node; the rest are simulated in the scene's physics world and collide with the scene's colliders.

- A flag, a curtain or an awning is a `Cloth` on a node that stands still.
- A cape or a skirt is a `Cloth` on a node under a bone of the character, with kinematic capsule colliders on the bones it should not go through.

It is drawn as a mesh with its material, so it takes the scene's light, style and shadows. Give it a double-sided material to see its back.

### Shape

- A sheet has its top edge centred on the node's origin along X, goes down -Y and faces +Z.
- A tube stands around the node's Y axis with its top ring at the origin, facing outward.
- The cloth measures in metres whatever the scale of the nodes above it.

### What it does and does not do

- It collides with colliders on the layers its own layer collides with.
- It pushes nothing: a rigid body does not feel it.
- Two cloths, or a cloth and a rope, do not collide with each other.
- A point is never faster than 60 m/s.
- When its pins jump more than 1 m in one step (a respawn), the whole cloth moves along instead of being dragged.
- While the scene does not simulate it shows its rest shape.

### JSON

| Key | Type | Default | Meaning |
| --- | --- | --- | --- |
| `type` | string | required | `"cloth"` |
| `shape` | string | `"sheet"` | `"sheet"` or `"tube"`. |
| `width` | number | `2` | Sheet width, metres. At least 0.01. |
| `height` | number | `2` | Height of both shapes. At least 0.01. |
| `topRadius` | number | `0.3` | Tube. At least 0.01. |
| `bottomRadius` | number | `0.5` | Tube. At least 0.01. |
| `columns` | integer | `16` | Cells across (around, for a tube). 1 to 64. |
| `rows` | integer | `16` | Cells down. 1 to 64. |
| `pin` | string | `"top"` | `"none"`, `"top"` (the whole top row), `"corners"` (the two ends of the top row) or `"left"` (the whole left column). On a tube anything but `"none"` pins the top ring. |
| `stiffness` | number | `1` | 0 stretches like rubber, 1 does not stretch. |
| `bendStiffness` | number | `0.3` | 0 to 1: how it resists a fold. |
| `damping` | number | `0.2` | At least 0. |
| `gravityScale` | number | `1` | |
| `friction` | number | `0.2` | At least 0. |
| `thickness` | number | `0.02` | How far the cloth stays from what it touches, metres. 0 to 1. |
| `iterations` | integer | `6` | Solver iterations. 1 to 32. |
| `layer` | unsigned integer | `1` | Layer mask. |
| `wind` | `[x, y, z]` | `[0, 0, 0]` | Air velocity in the world, m/s. |
| `windDrag` | number | `2` | How hard the air pushes, per second. 0 is no air. |
| `gust` | number | `0.5` | 0 steady, 1 between nothing and double. |
| `material` | string | `""` | Library material id. Empty: the untextured one. |

Wind pushes each triangle by how much it faces the air: a cloth edge-on to the wind is not pushed.

### C++ interface

```cpp
void setTube(bool tube);
void setWidth(float width);
void setHeight(float height);
void setTopRadius(float radius);
void setBottomRadius(float radius);
void setColumns(int columns);
void setRows(int rows);
void setPin(ClothPin pin);
void setStiffness(float stiffness);
void setBendStiffness(float stiffness);
void setDamping(float damping);
void setGravityScale(float scale);
void setFriction(float friction);
void setThickness(float thickness);
void setIterations(int iterations);
void setLayer(std::uint32_t layer);
void setWind(const vector3& wind);
void setWindDrag(float drag);
void setGust(float gust);
void setMaterialId(std::string id);
void currentPoints(const Matrix4& world, std::vector<vector3>& out) const;
void resetSimulation();
bool simulating() const;
```

Each setter has a getter of the same name without `set`. Changing the shape (tube, sizes, columns, rows) starts the simulation again from rest. `setWind`, `setWindDrag` and `setGust` change while the cloth moves. `resetSimulation()` drops the body; the next update makes it again from the rest shape.

## Rope

A `Rope` is a rope, cable, vine or chain: a line of points that starts at its node, hangs, swings and collides with the scene's colliders. Its far end is free, pinned to a point beside the node, or pinned to another node, which may move.

It is drawn as a round tube with its material. While the scene does not simulate it shows a straight line to where its end is pinned, or straight down.

A rope holds nothing up and pulls nothing: a rigid body does not feel it. To hold a body, use a Distance joint. The other limits are those of cloth: it collides with colliders only, on the layers its own layer collides with, and not with other ropes or cloths.

### JSON

| Key | Type | Default | Meaning |
| --- | --- | --- | --- |
| `type` | string | required | `"rope"` |
| `length` | number | `3` | Metres. At least 0.05. |
| `segments` | integer | `24` | Pieces, 2 to 128. More bend rounder and cost more. |
| `radius` | number | `0.03` | Half its thickness: what is drawn and what collides. 0.001 to 1. |
| `sides` | integer | `6` | Faces around the drawn tube, 3 to 16. |
| `end` | string | `"free"` | `"free"`, `"point"` or `"node"`. |
| `endPoint` | `[x, y, z]` | `[2, 0, 0]` | For `"point"`: in the space of the rope's node. |
| `endNode` | string | `""` | For `"node"`: a path from the scene root, names joined by `/` (the root's own name may lead), or a bare name: the first node called that anywhere in the scene. |
| `stiffness` | number | `0.2` | 0 (a thread) to 1 (a stiff cable): how it resists a bend. |
| `damping` | number | `0.2` | At least 0. |
| `gravityScale` | number | `1` | |
| `friction` | number | `0.3` | At least 0. |
| `iterations` | integer | `8` | 1 to 32. |
| `layer` | unsigned integer | `1` | Layer mask. |
| `wind` | `[x, y, z]` | `[0, 0, 0]` | As for cloth. Wind pushes a rope along its whole length. |
| `windDrag` | number | `0.5` | |
| `gust` | number | `0.5` | |
| `material` | string | `""` | Library material id. |

### C++ interface

```cpp
enum class End { Free, Point, Node };

void setLength(float length);
void setSegments(int segments);
void setEnd(End end);
void setEndPoint(const vector3& point);
void setEndNode(std::string path);
void setStiffness(float stiffness);
void setDamping(float damping);
void setGravityScale(float scale);
void setFriction(float friction);
void setIterations(int iterations);
void setLayer(std::uint32_t layer);
void setRadius(float radius);
void setSides(int sides);
void setWind(const vector3& wind);
void setWindDrag(float drag);
void setGust(float gust);
void setMaterialId(std::string id);
void currentPoints(const Matrix4& world, const vector3* endWorld, std::vector<vector3>& out) const;
void resetSimulation();
bool simulating() const;
```

Each setter has a getter of the same name without `set`. `Scene::ropeEndWorld(rope, world, out)` gives where the far end is pinned now, and false when it is free or names a node the scene does not have.

## Soft body

A `SoftBody` makes the mesh of its node soft: it falls, squashes, wobbles and comes back to its shape. It goes on a node that has a `GameObject` with a mesh; the node needs no `Collider`. `Scene::addSoftBody(node)` returns the node's soft body and makes one when the node has none.

### The grid

The body is not the mesh's own vertices. It is a grid of points that fills the mesh (`buildSoftLattice`), `resolution` cells along the mesh's longest side:

- A cell is part of the body when its middle is inside the mesh. Inside is decided by counting how many times a line to the cell crosses the surface, along the three axes, two of which have to agree.
- The points on the outside of the grid are moved onto the nearest place of the mesh's surface, so a ball collides as a ball and not as a box.
- A part of the mesh too thin to hold the middle of a cell still gets the cells its surface goes through.
- A mesh with no inside at all (an open sheet) takes the cells its triangles go through, as they are.

The points are held together by lengths along the sides and the diagonals of every cell. `stiffness` sets how far the sides give, and the diagonals are stiffer than the sides, the more so the higher `volumeStiffness`: they make a squashed cell bulge sideways and keep it from folding flat. Every cell is also five tetrahedra, and after every physics step each is pulled back towards its volume at rest, which opens again a cell that was pressed flat or turned inside out. A tetrahedron that the move onto the surface left with less than a quarter of its volume is not kept. Every vertex of the mesh goes with the cell it is in, or the nearest one.

The grid is made in metres, with the node's scale applied, and made again when the mesh, the node's scale or `resolution` changes.

### What it does in play

A soft body is made the first time `Scene::update` runs while the world steps, at the node's place. From then on, every frame:

1. If game code moved the node since the last frame, every point of the body is taken through the same move, with its velocity.
2. The node is put where the body is: at the turn and the place that best lay the rest shape over the points. Its scale is kept. Its children go with it.
3. The mesh is deformed: the `GameObject` draws a copy of its vertices, moved and with their normals and tangents turned by their cells (`GameObject::setDeformedVertices`). The mesh itself, which other nodes may share, is not changed.

What is drawn is the body as the last physics step left it; it is not interpolated between steps.

While the scene does not simulate (the editor, a paused world) the body is given back to the world and the mesh is drawn as it was made. Detaching the soft body does the same.

### What collides

- Its points collide with the colliders the layer of the soft body collides with. Between two points nothing collides, so a body smaller than a cell can sink in.
- A dynamic body it touches is pushed by the mass of the points that touch it: a box put on a soft body is held up, and a soft body thrown at a box moves it.
- A `CharacterController` stands on it and is stopped by it, without weighing on it or pushing it.
- The world's queries do not see it: a ray cast goes through a soft body.
- Two soft bodies do not collide with each other.

### JSON

```json
{
  "type": "softBody",
  "mass": 10.0,
  "stiffness": 0.5,
  "volumeStiffness": 0.9,
  "damping": 0.3,
  "friction": 0.5,
  "bounce": 0.0,
  "gravityScale": 1.0,
  "resolution": 4,
  "iterations": 8,
  "layer": 1
}
```

| Key | Default | Meaning |
| --- | --- | --- |
| `mass` | 10 | Kilograms, shared by the points. |
| `stiffness` | 0.5 | 0 to 1: how hard it keeps its shape. 1 is nearly rigid; each tenth less is about three times softer. At 0.5 a 1 m cube of 10 kg squashes 6 cm under its own weight. |
| `volumeStiffness` | 0.9 | 0 to 1: how hard each cell keeps its volume: how much stiffer its diagonals are than its sides, and how hard it is pulled open again. |
| `damping` | 0.3 | Per second: how fast the motion of the points dies. |
| `friction` | 0.5 | Against colliders. |
| `bounce` | 0 | 0 to 1: how much of its speed a point keeps when it bounces. |
| `gravityScale` | 1 | Scales the world's gravity. |
| `resolution` | 4 | Cells along the longest side of the mesh, 1 to 12. |
| `iterations` | 8 | Solver passes a step, 1 to 32. |
| `layer` | 1 | One layer bit, as a collider's. |

The same stiffness feels the same whatever the mass: the compliance of the lengths is divided by the mass of a point.

### C++ interface

```cpp
#include "MostlyHarmless/SoftBody.h"

void setMass(float kg);
void setStiffness(float stiffness);
void setVolumeStiffness(float stiffness);
void setDamping(float damping);
void setFriction(float friction);
void setBounce(float bounce);
void setGravityScale(float scale);
void setResolution(int resolution);
void setIterations(int iterations);
void setLayer(std::uint32_t layer);

void addImpulse(const vector3& impulse);
void setVelocity(const vector3& velocity);
vector3 velocity() const;
vector3 center() const;
bool simulating() const;
void resetSimulation();

bool prepare(Node& node, const char** problem = nullptr);
int pointCount() const;
int cellCount() const;
void currentPoints(std::vector<vector3>& out) const;
```

- Each setter has a getter of the same name without `set`. A setter called in play drops the body; the next frame makes it again at rest where the node is.
- `addImpulse` takes kilogram metres per second and adds `impulse / mass` to the velocity of every point. `setVelocity` sets the mean velocity and keeps the wobble. Both do nothing while the body is not simulated.
- `velocity()` is the mean velocity of the points, and `center()` their middle in the world (the node's position while not simulated).
- `prepare` makes the grid for the node's mesh without a world, and returns false with `problem` set to `no_mesh`, `skinned_mesh` or `mesh_has_no_size` when there is nothing to simulate.
- To move a soft body, set its node's position or rotation: the body follows on the next frame.

## Soft bodies from code

`Cloth`, `Rope` and `SoftBody` are built on the world's soft bodies, which a game can also use directly (`SoftBody.h`):

```cpp
std::uint32_t createSoftBody(const SoftBodyDesc& desc);
void destroySoftBody(std::uint32_t id);
bool softBodyAlive(std::uint32_t id) const;
void setSoftBodyPins(std::uint32_t id, const std::uint32_t* indices, const vector3* positions, std::uint32_t count);
void setSoftBodyWind(std::uint32_t id, const vector3& velocity, float drag);
bool softBodyPoints(std::uint32_t id, std::vector<vector3>& out) const;
vector3 softBodyVelocity(std::uint32_t id) const;
void addSoftBodyVelocity(std::uint32_t id, const vector3& velocity);
void moveSoftBody(std::uint32_t id, const Matrix4& delta);
int softBodyCount() const;
```

- A `SoftBodyDesc` has world `points`, an `inverseMass` per point (0 is a pinned point), `triangles` for a cloth or `edges` for a rope, compliances (0 is rigid; metres per newton), `damping`, `gravityScale`, `friction`, `restitution`, `pointRadius`, `iterations` (1 to 32) and a `layer`.
- A solid adds `tetrahedra` (four indices each) and sets `trianglesMakeLengths` to false so its triangles are only its outside and its `edges` are its lengths. After every step each tetrahedron is pulled back towards its volume at rest, with `volumeCompliance`; what holds a weight up is the lengths. The tetrahedra may be wound either way.
- `softBodyVelocity` is the mean velocity of the free points, `addSoftBodyVelocity` adds a velocity to each of them, and `moveSoftBody` takes every point through a matrix and turns its velocity with it.
- An id of 0 means none. `createSoftBody` returns 0 for fewer than 2 points, for a body with no lengths to hold it, or when the world is full.
- An id stops being alive when the body is destroyed or the world is reset.
- Pinned points stay where `setSoftBodyPins` put them until it is called again.
- `softCompliance(stiffness)` converts a stiffness of 0 (limp) to 1 (rigid) to a compliance: 1 gives 0, and each tenth less is about three times softer.

## Spring bones

`SpringBones` gives secondary motion to bones a character already has: hair, tails, skirts, ribbons, sleeves. It does not use the physics world: it does not collide with colliders, only with its own collider balls, and it runs whether or not the scene's physics is enabled.

Each listed bone is a pendulum on a spring. After the animation has posed it, the bone is turned to point at a tip that lags behind, is pulled back toward the animated direction, keeps its length and stays out of the collider balls. Nothing new is drawn: the mesh is the character's own.

It goes on a node of the character: the node that has the `Animator`, or a child of the character beside it. The bones are found by name under the character. It runs after the animation, at 1/60 s ticks (at most 4 a frame), and blends between ticks. In the editor nothing swings.

A bone swings only if it has a child: the child marks its tip. When the character jumps more than 1 m in one update, the tips move along with it.

### JSON

| Key | Type | Default | Meaning |
| --- | --- | --- | --- |
| `type` | string | required | `"springBones"` |
| `stiffness` | number | `0.01` | How far (metres, per 1/60 s tick) the tip is pulled toward where the animation points the bone. At least 0. |
| `drag` | number | `0.4` | The share of its speed the tip loses each tick. 0 to 1. |
| `force` | `[x, y, z]` | `[0, -0.0001, 0]` | A push in the world per tick. Gravity is a small negative Y. |
| `radius` | number | `0.05` | How far a tip stays from a collider ball, on top of the ball's radius. |
| `weight` | number | `1` | 0 leaves the animation as it is, 1 is the full swing. |
| `bones` | array | `[]` | Bones that swing. Each entry is a bone name, or an object. |
| `colliders` | array of objects | `[]` | Balls the bones stay out of. |

An object in `bones`:

| Key | Type | Default | Meaning |
| --- | --- | --- | --- |
| `bone` | string | required | The bone's name. |
| `chain` | bool | `true` | Every bone below it that has a child swings too, so a strand of hair is one entry. |
| `stiffness`, `drag`, `radius` | number | `-1` | Negative: the object's own value. |
| `forceScale` | number | `1` | How much of `force` this bone takes. 0 for a bone gravity does not pull. |

An object in `colliders`:

| Key | Type | Default | Meaning |
| --- | --- | --- | --- |
| `bone` | string | required | The bone that carries the ball. |
| `offset` | `[x, y, z]` | `[0, 0, 0]` | From the bone's origin, in metres, along the bone's own axes. The bone's scale is not applied. |
| `radius` | number | `0.1` | |

`stiffness`, `drag` and `force` are per tick of 1/60 s.

### C++ interface

```cpp
void setStiffness(float stiffness);
void setDrag(float drag);
void setForce(const vector3& force);
void setRadius(float radius);
void setWeight(float weight);
void setBones(std::vector<SpringBoneEntry> bones);
void setColliders(std::vector<SpringBoneCollider> colliders);
void resetSimulation();
int simulatedBoneCount() const;
int resolvedColliderCount() const;
bool tipPosition(const std::string& name, vector3& out) const;
```

- `resetSimulation()` puts every tip back on its bone; the next update starts from the animated pose.
- `simulatedBoneCount()` counts the bones that swing after the last update: entries whose bone was found and has a child, with the bones of their chains.
- `tipPosition(name, out)` gives the world position of that bone's tip, and false when the bone does not swing.

## Tail animator

`TailAnimator` gives procedural motion to chains of bones a character already has: tails, tentacles, ears, antennae, hair, a spine. It is not simulated by the physics world and runs whether or not the scene's physics is enabled. It stays out of its own colliders and, with `collideWorld`, out of the scene's.

It differs from `SpringBones` in what a bone follows. There each bone is a pendulum of its own. Here each bone follows the bone before it, so a turn of the first bone travels down the chain, which trails and whips behind the character; and the first bone can swing by itself. Nothing new is drawn: the mesh is the character's own.

It goes on a node of the character: the node that has the `Animator`, or a child of the character beside it. The bones are found by name under the character. A chain of plain nodes with no `Animator` works the same.

The character is the nearest node, from the tail animator's node up, that has an `Animator` on it or on one of its children. Above the tail animator's parent, a child that has an `Animator` and children of its own is taken for another creature, and passed by, when the first bone of a chain is found in the branch the tail animator is in. With no `Animator` found, the bones are looked for under the tail animator's parent.

Under a parent that mirrors (a scale below zero, as a 2D character turned the other way has) the tail is the mirror of what it is under the same parent not mirrored. The rest lengths of the bones follow the size the character has in the world, so one that is found while it has no size and grows moves as any other.

### How it runs

- A chain is a line of bones, each the parent of the next. It has a point for each bone's origin and one for the tip of the last bone.
- The first bone's origin stays where the animation puts it (`firstBone` `"turn"`); with `"anchor"` the whole first bone stays as the animation has it and the chain trails from its end, and with `"free"` its origin trails too, at the distance it has from its parent. Each other point keeps some of its speed (`springiness`) and is pulled (`curling`) to where the bone before puts it: by how the animation turns that bone, or by how the bone before that one was turned at the last tick (`slithery`), which is what sends a turn down the chain one bone a tick.
- Gravity and wind turn the place a point is pulled to about the point before it. The point is then held out of the colliders, to its bone's length (`maxStretching`) and to the angle limit.
- The bones are turned onto the points and moved to them, so a bone is longer while its point is further than its length. With `rotationOnly` they are only turned and keep their length exactly.
- A chain whose first bone is under a bone of another chain hangs from it: it is worked out after that one, from where that one's bone is this same update. The other chain may be of the same object or of another tail animator.
- It runs after the animation, in ticks of 1 / `updateRate` s (at most 4 a frame), and shows the points part of the way between the last two ticks. The points are kept as places from the first bone, so a character that moves steadily carries its tail with no extra lag.
- A character that moves more than 1 m in one update takes its points along.
- With a `weight` of 0, faded out (`setFaded`), or further than `maxDistance` from the camera, the bones are the animation's and nothing is worked out. The motion starts over from the animated pose when it comes back. With `onlyWhenVisible` it also does nothing while the chain is out of the camera's view, and then goes on from the shape it had.
- A chain that is given fewer or more bones while it moves (`setChains`) goes on with the bones it keeps. With no chain left, the bones and the skin are the animation's again.
- While its node is not active the bones are the animation's, on the nodes and in the skin. It starts over from the animated pose when the node is active again.
- With several scenes running, the camera that `maxDistance` and `onlyWhenVisible` go by is the one the scene is drawn with, which may be another scene's.
- It runs while the scene runs. In the editor nothing moves.
- The scene updates all of its tail animators together, after the animation and before the spring bones: the poses are read on the frame's thread, the motion of each is worked out on the job pool (`Jobs.h`) when there are enough of them, and the bones are written on the frame's thread. One that moves a bone another one's chain hangs from, or a node that carries another one's collider or target, is done before it.

Colliders:

- `colliders` are shapes of its own, carried by nodes. `radius` is how far a bone's origin stays from them; with `collisionShape` `"chain"` the whole bone is held out, as a capsule from each origin to the next, so nothing thin passes between two origins.
- With `collideWorld` the bones also stay out of the solid colliders of the scene's physics (`Collider`, tile maps, terrain, character controllers) of the layers in `worldLayers`. Triggers are passed through, and so are the colliders of the node the character's own body is on and of the nodes in `worldIgnore`, with what is under them. The character's own body is the nearest character controller from the character up, or with none the nearest body that is not static; what is over that node, such as a lift or a vehicle the character rides, is held out of like anything else. A point that would cross a static collider in one tick is stopped at it. A one-way platform holds the bones from above and lets them through from below. The scene's physics has to be enabled.
- With `collide2D` every collider is taken by its outline on the world's XY plane, whatever its depth, and the bones are pushed along that plane only: for a 2D game.
- With `collideChains` the chains of one object stay out of one another, each giving way by half.
- A point that touches takes `reflect` as its `slithery` for a few ticks and keeps `slippery` of its speed. With `collisionDamping` the touch comes and goes slowly, the push is not taken for speed, and the point comes back slowly when let go: a chain that shakes against a collider stops shaking.

What the animation wants of a bone is what is found on its node each frame, unless that is still what this object wrote the frame before (a bone with no track), in which case what it had is kept. With `ignoreAnimation` the pose the bones had when they were first found is used in its place. The rotation and position of each bone are written to its node and handed to the `Animator` (`setBonePoses`), which poses the skin. With `skinOnly` they go to the `Animator` alone and the nodes stay as the animation has them, which costs less for a chain nothing hangs from. Several tail animators, spring bones and a ragdoll can move bones of the same character; a bone named by two of them takes the spring bones' or the ragdoll's, then the first tail animator's.

### JSON

| Key | Type | Default | Meaning |
| --- | --- | --- | --- |
| `type` | string | required | `"tailAnimator"` |
| `chains` | array | `[]` | The chains. Each entry is a bone's name, or an object. |
| `colliders` | array of objects | `[]` | Shapes the bones stay out of. |
| `firstBone` | string | `"turn"` | What the first bone does: `"turn"` (it turns, its origin stays), `"anchor"` (it stays as the animation has it and the chain trails from its end) or `"free"` (its origin trails too). |
| `slithery` | number | `1` | 0: each bone holds to where the animation points it, like a branch. 1: each bone follows the bone before it, so a turn travels down the chain, like a tentacle or an animal's tail. Up to 1.2, which follows later still. |
| `curling` | number | `0.5` | 0: the points hurry to where they are pulled. 1: they take their time and the chain curls more. |
| `springiness` | number | `0` | How much of its speed a point keeps: 0 settles at once, 1 bounces. |
| `reactionSpeed` | number | `0.9` | Under 1 the points go to their place more slowly, as under water. |
| `rotationRelevancy` | number | `1` | Under 1 the turn the next bones follow comes more slowly: a lazier chain. |
| `smoothing` | string | `"accelerating"` | How a point or a turn arrives when the two values above are under 1: `"quick"` (a share of the way each tick), `"accelerating"` (gathers speed and slows down on arriving) or `"linear"` (at one speed). |
| `sustain` | number | `0` | Over 0 the start of the chain is kicked against the way its middle moves, so it goes on swinging for a while after a move. |
| `unifyBendiness` | number | `0` | Over 0, chains of few long bones and of many short ones bend about the same. |
| `tangle` | number | `0` | -1 to 1. Over 0 each bone makes more of the turn the one before gives it, so a swing winds up toward the tip and the chain knots. Under 0 it makes less, and a swing dies out along the chain. It needs `slithery`. |
| `rollLag` | number | `0` | 0 to 1. Over 0 a roll of the first bone about the chain travels down it as a twist, the later the higher. At 0 every bone rolls at once with the animation. |
| `weight` | number | `1` | 0 leaves the animation as it is, 1 is the whole motion. |
| `ignoreAnimation` | number | `0` | 0: the motion is on top of what the animation does with the bones. 1: the bones are taken as they were when they were first found, whatever a clip does with them. |
| `maxStretching` | number | `0.375` | How far a bone may get longer than it is: 0 not at all, 1 as far as it is pulled. |
| `angleLimit` | number | `181` | The most a bone turns away from where the animation points it, in degrees. 180 and over is no limit. |
| `angleLimitAxis` | `[x, y, z]` | `[0, 0, 0]` | Not zero: only the turn about this axis of the bone is held to `angleLimit`. |
| `angleLimitRange` | `[least, most]` | `[0, 0]` | With an axis: the least and the most the bone turns about it, in degrees, in place of the same `angleLimit` both ways. Two equal numbers: not used. |
| `limitSmoothing` | number | `0.5` | 0 stops at the angle limit at once, 1 is brought back softly. |
| `motionInfluence` | number | `1` | How much of the character's own movement the chain feels, 0 to 1.5. At 0 the chain goes with the character and only turns move it. |
| `motionInfluenceY` | number | `1` | The same for the movement up and down, used when `motionInfluence` is not 1: a jump. |
| `axis2D` | integer | `0` | 0: free. 1, 2 or 3: the bones do not move along the X, Y or Z of the bone before them. |
| `rotationOnly` | bool | `false` | The bones only turn: they are never moved, and keep the length the animation gives them exactly. `maxStretching` then only says how loosely they follow. |
| `rotationOffset` | `[x, y, z]` | `[0, 0, 0]` | Turns the first bone, in degrees about its own axes. |
| `curving` | `[x, y, z]` | `[0, 0, 0]` | Turns each bone a little more than the one before, in degrees: a curl. |
| `gravity` | `[x, y, z]` | `[0, 0, 0]` | A pull in the world. `[0, -1, 0]` bends a slack tail a little, `[0, -10, 0]` lets it hang. |
| `lengthMultiplier` | number | `1` | 1 is the length the bones have. |
| `endOffset` | `[x, y, z]` | `[0, 0, 0]` | Where the last bone ends, from its origin and along its own axes. Zero: where its first child is, or, with no child or one right on the bone, as far as the bone before is long. |
| `waving` | bool | `true` | The first bone swings by itself. |
| `wave` | string | `"noise"` | `"sine"`, or `"noise"`, which never repeats. |
| `wavingSpeed` | number | `3` | |
| `wavingRange` | number | `0.8` | 1 is a swing of about 30 degrees. |
| `wavingAxis` | `[x, y, z]` | `[1, 1, 1]` | How much of the swing goes about each axis of the first bone. |
| `wavingCosine` | bool | `false` | `"sine"` only: a second, slower wave on top. |
| `wavingCycle` | number | `0` | 0: each chain starts somewhere of its own, taken from its first bone's name. Another value: where the wave starts, so chains given the same number wave together. |
| `wavingAlternate` | number | `1` | `"noise"` only: another number, another wave. |
| `wind` | `[x, y, z]` | `[0, 0, 0]` | A push in the world, in the units of `gravity`. |
| `windGusts` | number | `0.5` | How much the wind's strength comes and goes: 0 steady, 1 from none to twice. |
| `windTurbulence` | number | `0` | A push that keeps changing its way, as a share of the wind's strength. |
| `windSpeed` | number | `1` | How fast the gusts and the turbulence change. |
| `windInfluence` | number | `1` | How much of the scene's wind it takes (Wind, below), on top of its own. |
| `radius` | number | `0.05` | How far a bone's origin stays from a collider, in metres. |
| `radiusFromLength` | number | `0` | Over 0: the radius is this share of the length of the bone before, in place of `radius`. |
| `collisionShape` | string | `"points"` | `"points"`: a ball at each bone's origin. `"chain"`: the whole bones, as capsules. |
| `slippery` | number | `1` | How much of its speed a point that touches a collider keeps: 1 slides, 0 sticks. |
| `reflect` | number | `0` | The `slithery` a bone takes while it touches a collider: 0 lies along it, 1 bounces off. |
| `collisionDamping` | number | `0` | 0: a touch acts at once. Up to 1 it comes and goes slowly and does not throw the point off. |
| `cheapCollision` | bool | `false` | A point stops at the first collider that touches it. Cheaper; it shakes between two. |
| `collide2D` | bool | `false` | Every collider is taken by its outline on the world's XY plane. |
| `collideChains` | bool | `false` | The chains of this object stay out of one another. |
| `collideWorld` | bool | `false` | The bones stay out of the solid colliders of the scene's physics too. |
| `worldLayers` | integer | all | With `collideWorld`: a mask of the collision layers that count (`Layer.h`). |
| `worldIgnore` | array of strings | `[]` | With `collideWorld`: nodes whose colliders, and those of the nodes under them, are passed through. |
| `deflection` | number | `0` | Over 0, the bones before a bend made by a collider are laid toward the point past the bend, so the chain straightens toward it. |
| `deflectionAngle` | number | `10` | The bend, in degrees, deflection starts at. 1 to 89. |
| `deflectionSmooth` | number | `0` | 0 at once, 1 comes and goes slowly. |
| `deflectOnlyCollisions` | bool | `true` | False: any bend counts, not only one against a collider. |
| `ik` | bool | `false` | The chain bends for its tip to touch a point. |
| `ikTarget` | string | `""` | The node it reaches for: looked for under the character, then in the whole scene. |
| `ikBlend` | number | `1` | 0 to 1. |
| `ikIterations` | integer | `2` | 1 to 32. |
| `ikWeight` | number | `0.65` | How much of each turn a bone takes: the first bone this much, the last about a quarter of it. |
| `ikAngleLimit` | number | `40` | The most a bone turns from the animation to reach, in degrees; the first third of the chain less. 180 and over is no limit. |
| `ikTwistLimit` | number | `181` | The most a bone twists about itself to reach, in degrees. 180 and over is no limit. |
| `ikInvert` | bool | `false` | The bones are turned from the first to the last in place of from the last to the first: the chain points at the target sooner and curls less. |
| `ikContinuous` | bool | `false` | It goes on from the bend it had the frame before in place of from the animation: with few iterations it settles on a better one, and it does not come back by itself. |
| `ikSmoothing` | number | `0` | Over 0 the point reached for is followed late, about this many half seconds. |
| `ikStretch` | number | `0` | Over 0 the bones get longer to reach a target out of reach, each by up to this share of its length. `maxStretching` has to let them. |
| `ikAlignEnd` | number | `0` | 1: the last bone turns as the target node is turned, and its end touches it. |
| `timeScale` | number | `1` | How fast time goes for the chain: 0.5 is slow motion, 0 holds it still. |
| `updateRate` | number | `60` | Ticks a second, 10 to 240. The values above are tuned for 60. |
| `maxTicks` | integer | `4` | The most ticks in one frame, 1 to 16. A longer frame drops the rest. |
| `prewarm` | bool | `false` | It starts settled, as if it had been running for a second. |
| `maxDistance` | number | `0` | Over 0: further than this from the scene's camera, in metres, it fades to the animation and stops working. |
| `distanceMargin` | number | `0` | Once near it stops only past `maxDistance` and this share of it, so it does not come and go at the edge. |
| `distanceFrom` | string | `""` | The node the distance is measured from, in place of the camera. |
| `distanceFlat` | bool | `false` | The distance is measured on the ground, without the height. |
| `fadeTime` | number | `0.75` | Seconds that fade takes. |
| `onlyWhenVisible` | bool | `false` | It does nothing while the chain is out of the camera's view. A shadow that is in view stays still meanwhile. |
| `skinOnly` | bool | `false` | The motion goes to the skin alone and the bones' nodes stay as the animation has them. It needs an `Animator`. |

These settings also take a curve along the chain, under the setting's name followed by `Curve`: `slitheryCurve`, `curlingCurve`, `springinessCurve`, `reactionSpeedCurve`, `rotationRelevancyCurve`, `weightCurve`, `curvingCurve`, `gravityCurve`, `radiusCurve`, `slipperyCurve`, `reflectCurve`, `collisionDampingCurve`, `ikStretchCurve`, and `lengthCurve` for `lengthMultiplier`. The setting is multiplied by its curve, which is read at 0 for the first bone and at 1 for the tip. `ikWeightCurve` and `ikAngleLimitCurve` multiply `ikWeight` and `ikAngleLimit` the same way, and while they have keys they take the place of the weight falling off along the chain and of the first bones turning less. `deflectionFalloff` is a curve too: how much of the deflection each bone before the bend takes, read from 0 at the first bone to 1 at the bend. A curve is a list of keys, each `{ "t", "v" }` with `"interp"` and `"in"`/`"out"` as a particle's curve has them, or a list of numbers spread evenly from the first bone to the tip (`[1, 0.2]`). A curve with no keys, the default, is 1 everywhere, and is not written.

An object in `chains`:

| Key | Type | Default | Meaning |
| --- | --- | --- | --- |
| `start` | string | required | The first bone that moves. |
| `end` | string | `""` | The last one, a node under `start`. Empty: the first child of each bone is followed, down to a bone that has none. |

An object in `colliders`:

| Key | Type | Default | Meaning |
| --- | --- | --- | --- |
| `node` | string | required | The node that carries it: looked for under the character, then in the whole scene. |
| `shape` | string | `"sphere"` | `"sphere"`, `"capsule"`, `"box"` or `"plane"`. |
| `offset` | `[x, y, z]` | `[0, 0, 0]` | From the node's origin, in metres, along the node's own axes. The node's scale is not applied. |
| `radius` | number | `0.1` | Sphere and capsule. |
| `height` | number | `0.5` | Capsule: between the centres of its two balls, along the node's Y. |
| `halfSize` | `[x, y, z]` | `[0.25, 0.25, 0.25]` | Box. |

A plane goes through the point across the node's Y, and the bones stay on the side Y points to: a floor. Every collider applies to every chain.

`gravity` and `wind` are numbers near 1. The motion is worked out per tick, so another `updateRate` than 60 makes it slower or faster.

### C++ interface

```cpp
void setSettings(const TailAnimatorSettings& settings);
const TailAnimatorSettings& settings() const;
void setChains(std::vector<TailChain> chains);
void setColliders(std::vector<TailCollider> colliders);
void setWeight(float weight);
void setIkTargetPosition(const vector3& position);
void clearIkTargetPosition();
void setFaded(bool faded);
bool faded() const;
void update(float dt);
void resetSimulation();
void rest();
int resolvedChainCount() const;
int simulatedBoneCount() const;
int resolvedColliderCount() const;
bool pointPosition(const std::string& name, vector3& out) const;
bool tipPosition(const std::string& start, vector3& out) const;
```

- `TailAnimatorSettings` has one member a JSON key above, with the same name; `setSettings` brings values out of range into it. To change one, copy `settings()`, change the copy and set it.
- `setWeight` changes the settings' `weight` alone.
- `setIkTargetPosition` gives a point in the world to reach for in place of the node `ikTarget` names; `ik` has to be on.
- `setFaded(true)` fades the motion out to the animation in `fadeTime`, and `setFaded(false)` back in.
- `update(dt)` is one update by itself, for a tail animator in a scene that is not being updated. The scene calls `refresh`, `prepare`, `simulate` and `apply` in its place, for all of its tail animators together.
- `resetSimulation()` puts every point back on its bone; the next update starts from the animated pose.
- `rest()` gives the bones back to the animation, on the nodes and in the skin, until the next update. The scene calls it when the node is made inactive.
- `resolvedChainCount()` counts the chains whose bones were found at the last update, `simulatedBoneCount()` the bones of all of them, `resolvedColliderCount()` the colliders whose node was found.
- `pointPosition(name, out)` gives where the point that carries that bone is shown, in the world, and false when no chain has the bone. The bone is known by the name it had when the chains were last found. `tipPosition(start, out)` gives where the chain that starts at that bone ends.
- `readTailAnimatorSettings`, `writeTailAnimatorSettings`, `readTailChains`, `writeTailChains`, `readTailColliders` and `writeTailColliders` (`TailAnimator.h`) turn the settings and the two lists into the JSON above and back.

## Wind

`Wind` is the wind of a scene. It blows the way its node points (its -Z), wandering round that, and every `TailAnimator` takes as much of it as its `windInfluence` says, on top of the wind of its own settings. Several add up. It draws nothing and moves nothing by itself, and it blows while the scene runs.

### JSON

| Key | Type | Default | Meaning |
| --- | --- | --- | --- |
| `type` | string | required | `"wind"` |
| `strength` | number | `1` | The push at its mean, in the units of a tail animator's `gravity`: 1 leans a slack tail a little, 10 carries it flat. |
| `wander` | number | `45` | How far the wind turns away from where the node points, to each side, in degrees, 0 to 180. It tilts up and down a sixth of that. |
| `wanderSpeed` | number | `0.25` | How fast it wanders. |
| `gusts` | number | `0.5` | How much the strength comes and goes: 0 steady, 1 from none to twice. |
| `gustSpeed` | number | `1` | |
| `turbulence` | number | `0.3` | A push that keeps changing its way, as a share of the strength. |
| `turbulenceSpeed` | number | `1` | |
| `variation` | number | `0.3` | How much the strength differs from place to place, 0 to 1: gusts that cross a field. |
| `variationSize` | number | `10` | How far apart two places are, in metres, that have a wind of their own. |
| `radius` | number | `0` | Over 0: it blows inside a ball of this radius round the node, less toward its edge. 0: everywhere. |

### C++ interface

```cpp
void setSettings(const WindSettings& settings);
const WindSettings& settings() const;
vector3 at(const vector3& position) const;
```

`Scene::windAt(position)` adds up every active `Wind` at a place of the world: for anything of a game that the wind should move.

## A mesh given a chain of bones

`TailSkin.h` gives a mesh that has no bones a chain of them, so a tail animator, a clip or a behaviour can move it: a tail, a tentacle or a blade of grass modelled as one mesh with no skeleton. The editor does it from the Tail animator's inspector and with `skin_mesh_chain`, which also cook the mesh into the library.

```cpp
bool chainSkinLine(const Mesh& mesh, const std::string& axis, vector3& from, vector3& to);
bool skinMeshToChain(const Mesh& source, const ChainSkinOptions& options, Mesh& out, std::string* error = nullptr);
Node* addSkinNodes(Node& parent, const MeshSkin& skin);
```

- `chainSkinLine` gives the line through the middle of the mesh's box along an axis: `"x"`, `"-x"`, `"y"`, `"-y"`, `"z"`, `"-z"`, the sign being the way the chain goes, or `"auto"`, the longest side.
- `skinMeshToChain` makes `out` a copy of `source` with `options.bones` bones (1 to 128) of the same length from `options.from` to `options.to`, or with a bone from each of `options.points` to the next. Each vertex follows the bone it is nearest to; within `options.smoothness` (0 to 1) of a joint it follows both. The bones are named `options.name` and a number (`Tail0`, `Tail1`...), each the parent of the next, and a last node `TailEnd` marks where the last bone ends. It refuses a mesh that has a skin (`"already_skinned"`), one with no vertices (`"empty_mesh"`), a line with no length (`"bad_line"`), and a chain whose last bone's path is over 1024 bytes (`"bone_paths_too_long"`): a bone's path holds the names of all the bones before it, and that is what a mesh file keeps of one. Fewer bones or a shorter name fit.
- `addSkinNodes` makes a node under `parent` for each node of a skin, in its bind pose. The mesh is drawn by an object of `parent`, with an `Animator` on it; a tail animator under `parent` takes the chain `{ "start": "Tail0", "end": "Tail7" }`.

## Queries

All queries are methods of `PhysicsWorld`. They can be called at any time from game code.

```cpp
struct PhysicsHit
{
    bool hit = false;
    float t = 0.f;
    vector3 point;
    vector3 normal;
    Node* node = nullptr;
    std::uint32_t compound = 0;
    std::uint32_t part = 0;
    bool oneWay = false;
};
```

- `t` is the distance along the cast in metres, not a 0 to 1 fraction.
- `point` and `normal` are in the world.
- `node` is the node of the collider or character that was hit.
- `compound` and `part` are the id of a compound that was hit and the tag of the part of it, 0 otherwise.
- `oneWay` is true when a ray of `raycast` or `raycastStatic` hit a one-way platform.

Common rules:

- `direction` does not have to be normalized. A zero direction or a `maxDistance` of 0 or less returns false.
- `layerMask` selects by the layer bit of the collider or character. The collision table is not consulted.
- Only bodies of colliders and characters are reported. Ragdoll parts, cloth and rope are never hit and never hide a hit behind them.
- A collider created this frame is visible to queries after the next physics step or sync.

### Ray casts

```cpp
bool raycast(const vector3& origin, const vector3& direction,
             float maxDistance, PhysicsHit& out,
             std::uint32_t layerMask = kLayerAll,
             const Node* ignore = nullptr,
             bool ignoreSensors = false);

bool raycast2d(const vector2& origin, float z, const vector2& direction,
               float maxDistance, PhysicsHit& out,
               std::uint32_t layerMask = kLayerAll,
               const Node* ignore = nullptr,
               bool ignoreSensors = false);

bool raycastStatic(const vector3& origin, const vector3& direction,
                   float maxDistance, PhysicsHit& out,
                   std::uint32_t layerMask = kLayerAll);
```

- `raycast` returns the closest hit.
- `raycastStatic` returns the closest hit among static bodies that are not triggers. The ray passes through every dynamic or kinematic body, character and soft body.
- `raycastGround(origin, direction, maxDistance, out, layerMask, below)` is the same ray against the static bodies that are not compounds either, nor height sheets: the ground under whatever stands on it as a compound, as a destructible does, however thick that is. `below`, when given, takes how far along the ray the next such thing is that is more than half a metre past the first (the floor under a roof), or -1.
- `ignore` leaves out that node and everything under it. Pass the character's own node for a ray that starts inside the character.
- `ignoreSensors` leaves triggers out. By default a ray hits them.
- `raycast2d` casts on the plane `z` with an XY direction. One-way platforms register a hit from any side.

### Shape casts

```cpp
bool shapecastBox(const vector3& origin, const vector3& halfExtents,
                  const quaternion& rotation, const vector3& direction,
                  float maxDistance, PhysicsHit& out,
                  std::uint32_t layerMask = kLayerAll) const;

bool shapecastCapsule(const vector3& origin, float radius, float height,
                      const quaternion& rotation, const vector3& direction,
                      float maxDistance, PhysicsHit& out,
                      std::uint32_t layerMask = kLayerAll) const;
```

- Both sweep a shape from `origin` along `direction` and return the first thing it touches.
- For the capsule, `origin` is the capsule's centre, `height` is the total height with the caps, and `rotation` orients its Y axis.
- `normal` points from the surface that was hit toward the cast shape.
- Shape casts have no `ignore` and no `ignoreSensors`: they report triggers, and a shape that starts inside the caller's own body hits it. Use `layerMask` to leave bodies out.
- A `layerMask` of 0 returns false.

### Overlaps

```cpp
bool overlapSphere(const vector3& center, float radius,
                   std::vector<Node*>& out,
                   std::uint32_t layerMask = kLayerAll) const;

void capsuleContacts(const vector3& a, const vector3& b, float radius,
                     std::vector<CapsuleContact>& out,
                     std::uint32_t layerMask = kLayerAll,
                     const std::vector<const Node*>* ignore = nullptr) const;
void overlapMovers(const vector3& center, float radius,
                   std::vector<Node*>& out,
                   std::uint32_t layerMask = kLayerAll) const;

void overlappingTriggers(const Node* node, std::vector<Node*>& out) const;
```

- `overlapSphere` fills `out` with every active node whose collider or character touches the sphere, each once, and returns whether there is any. It tests exact shapes, triggers included.
- `capsuleContacts` fills `out` with the solid bodies a capsule is inside of, and for each the way out of it (`normal`, of length one), how far along it (`depth`, in metres), a point of the body's surface and the node. The capsule is two balls of `radius` with their centres at `a` and `b`; the same point twice is a ball. A mesh gives a contact for each triangle touched. Triggers are left out, a one-way platform counts only from above, and the bodies of the nodes in `ignore`, with those under them, are passed through.
- `overlapMovers` fills `out` with the nodes whose moving body (dynamic, kinematic or a character) has its bounding box within `radius` of `center`. It tests bounds only, skips static bodies and triggers, and is cheap over a large area, where `overlapSphere` would test every triangle of the level in reach.
- `overlappingTriggers` is described under Triggers.
- All three clear `out` first.

### Static geometry

```cpp
void staticTriangles(const vector3& boxMin, const vector3& boxMax,
                     std::vector<vector3>& out,
                     std::uint32_t layerMask = kLayerAll) const;
```

`staticTriangles` appends to `out` the triangles, three points each, of every static body that is not a trigger and lies inside the box, whatever its shape: a box, a sphere and a capsule come as the triangles of their surface, a mesh and a height field as their own. The navigation mesh is baked from it. It does not clear `out`.

### Counts

```cpp
int bodyCount() const;
int characterCount() const;
int jointCount() const;
int ragdollCount() const;
int softBodyCount() const;
```

`bodyCount()` counts rigid bodies in the world: collider bodies and the inner bodies of characters, without ragdoll parts, soft bodies and bodies of inactive nodes.

## Debug drawing

The world can describe itself as coloured line segments:

```cpp
struct DebugLine
{
    vector3 a;
    vector3 b;
    vector3 color;
    bool highlight = false;
};

void gatherDebugLines(const vector3& cameraPos, const Collider* highlightCollider = nullptr,
                     const CharacterController* highlightCharacter = nullptr);
const std::vector<DebugLine>& debugLines() const;
```

`gatherDebugLines` rebuilds the list for every collider, character and joint in the world; `debugLines()` returns it. Colours are 0 to 1 RGB.

| What | Colour |
| --- | --- |
| Static collider | green `(0.2, 0.9, 0.3)` |
| Kinematic collider | orange `(1.0, 0.6, 0.1)` |
| Dynamic collider | red `(0.95, 0.25, 0.2)` |
| Trigger (wins over the motion colour) | magenta `(0.9, 0.2, 0.9)` |
| Character | cyan `(0.2, 0.9, 1.0)` |
| Joint | yellow `(1.0, 0.85, 0.2)` |

- The collider or character passed as highlight is drawn in a lighter tint and its lines have `highlight` set.
- A height field is drawn as its bounding box and a sparse grid, not every triangle.
- A joint is a small cross at its anchor, a line along its axis for hinge, slider and cone, and a line to the node it is tied to (for a distance joint, the line it keeps).
- Ragdoll parts, cloth and rope are not in the list.

In the editor, View > Physics wires shows these lines over the viewport. It is off by default. With it on, the selected collider also shows handles to move its centre and resize it.

## Limits

| Limit | Value |
| --- | --- |
| Bodies in a world (colliders, character inner bodies, ragdoll parts, soft bodies) | 4096 |
| Body pairs per step | 65536 |
| Contact constraints per step | 16384 |
| Step | 1/60 s, at most 4 per frame, frame time clamped to 0.25 s |
| Collision layers | 32, 5 of them built in |
| Collision mesh | 100000 triangles, 200000 vertices; 2000000 and 1500000 with `setCollisionMeshLarge` |
| Height field | at least 4 x 4 samples |
| Collider sizes | 0.0001 to 10000 m |
| Mass override | 0.001 to 1000000 kg |
| Wheels of a vehicle | 16 |
| Gears of a vehicle | 12 forward, 1 reverse |
| Character slope | 0 to 89 degrees |
| Cloth cells | 1 to 64 columns and rows |
| Rope segments | 2 to 128 |
| Soft body resolution | 1 to 12 cells along the longest side |
| Soft body solver iterations | 1 to 32 |
| Soft body point speed | 60 m/s |

When the world is full, a new collider logs "physics world is full" and gets no body; a ragdoll and a soft body log the same kind of error and are not made.

What is not supported:

- Dynamic or kinematic triangle meshes and height fields. They are always static.
- Convex hull and compound shapes. For a compound, put several colliders on child nodes; each is its own body.
- Loading a height field collider from a scene file. A terrain object makes its own.
- Trigger enter and exit events, and contact events between solid bodies. Overlaps are polled.
- Forces and impulses. A game sets velocities.
- Scale on a character controller, and non-uniform scale on spheres and capsules.
- Mirrored (negative) scale on any collider.
- A `Collider` and a `CharacterController` on the same node.
- Cloth and rope acting on rigid bodies, or colliding with each other.
- Spring bones colliding with scene colliders.
- A tail animator colliding with a soft body, a cloth, a rope or a liquid: with `collideWorld` it stays out of colliders and characters only.
- A tail animator pushing what it touches: bodies are not moved by it.
- Gravity saved per scene. Set it from code when the scene starts.
- Simulation in the editor.
