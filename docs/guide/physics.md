# Physics

This topic covers physics through MCP: colliders, the character controller, collision layers, joints, rag dolls, cloth and rope, spring bones, tail animators, the wind, and mesh instances.

## When physics runs

- `physicsEnabled` in `set_scene_settings` is the flag the game reads.
- The editor does not step physics. Bodies, cloth, ropes, joints and rag dolls move only in the game.

## Colliders

`create_node(kind="collider", parent=...)` creates a collider and `set_collider` changes it.

| Argument | Meaning |
| --- | --- |
| `shape` | `box`, `sphere`, `capsule` or `mesh`. `heightfield` answers `heightfield_owned_by_terrain`: the terrain owns that shape. |
| `mesh` | With `shape="mesh"`: the library mesh whose triangles make the collider, up to 100 000. The collider is static. An id that is not in the library answers `unknown_mesh`. |
| `meshCoarse` | `true` makes a mesh collider of the coarse form of the mesh's virtualized file, a few thousand triangles, in place of the authored mesh: for a dense mesh drawn as Virtual geometry (`guide(topic="virtual-geometry")`). A mesh with no such file keeps the authored one. |
| `halfExtents` | `[x, y, z]`. |
| `radius`, `height` | Size of a sphere or a capsule. |
| `trigger` | The collider is a trigger. |
| `motionType` | `static`, `kinematic` or `dynamic`. |
| `friction`, `restitution` | Surface values. |
| `planar` | See below. |
| `oneWay` | See below. |
| `layer` | The name or the index of a live collision layer. A name that does not exist answers `bad_layer`. |

The editor also accepts mass, ccd, the centre and the rotation of the collider. The tool schema does not declare them.

`contactReports` (false by default) makes the game hear of what the body meets: each contact that begins is in `PhysicsWorld::contacts()` for one step, with the two nodes, the place, the way from this body toward the other, how fast they came together and the impulse that stopped them. A behaviour reads `PhysicsWorld::contacts()` in `onFixedUpdate`, where it is the last tick's, or `PhysicsWorld::frameContacts()` in `onUpdate`, which holds those of every tick of the last frame. A trigger tells none; what is inside it is `overlappingTriggers`.

### Planar bodies

`planar` true keeps a dynamic body on the world XY plane. It moves in X and in Y, and spins around Z. A static or kinematic body is placed by its node.

### One-way platforms

`oneWay` true is solid from above and from the side. A body or a character that comes from below passes through. A trigger ignores `oneWay`. A ray still hits the platform.

### Rays on the plane

`PhysicsWorld::raycast2d` casts the ray on the plane: an origin `(x, y)`, one `z`, and a direction `(x, y)`.

## Character controller

`create_node(kind="character", parent=...)` creates a character controller and `set_character` changes it.

| Argument | Meaning |
| --- | --- |
| `radius`, `height` | Size of the character. |
| `maxSlope` | Steepest slope it walks, in degrees. |
| `layer` | Collision layer, by name or index. |
| `planar` | Move in X and Y instead of XZ. |

- The character controller does not apply gravity in the behaviour. The behaviour writes the velocity it wants and Jolt integrates.
- By default the character walks on XZ.
- `planar` true moves it with the wanted velocity in X and in Y, and keeps the node's Z still during the step. Gravity still pulls down.
- The player's movement, if the project has one, is a behaviour on the node. It is not an MCP tool.

## Collision layers

Project Settings → Physics stores the collision matrix in `project.json`, under the key `physics`. Without that key the game uses the five built-in layers: Default, Environment and Characters collide with each other; UI and Hidden collide with nothing.

- The five built-in layers cannot be deleted or renamed.
- Add layer appends one at the end. A new layer collides with Default, Environment, Characters and itself.
- A checkbox is symmetric, on the diagonal too.
- Removing a custom layer leaves its number empty. Scenes that already use it do not move to another layer.
- The limit is 32 layers, because the layer of a node is one bit.

The same names appear in the layer combo of the collider and of the character, and in the culling mask of the camera. `set_collider` and `set_character` accept `layer` as the name or the index of a live layer. A name that does not exist answers `bad_layer`.

`get_physics_layers` lists, for each layer, the layers it collides with. `set_physics_layers` changes them and saves `project.json`. It applies its arguments in this order:

1. `remove`: names or indices. The index stays empty.
2. `add`: names. A new layer collides with Default, Environment and Characters.
3. `rename`: `[{"layer", "name"}]`.
4. `pairs`: `[{"a", "b", "collide"}]`, applied both ways.

Removing or renaming one of the five built-in layers answers `builtin_layer`. The game reads the layers the next time it opens the project.

## Fixed step and drawing

- Physics steps at 1/60 s. Drawing follows the display rate.
- A dynamic body and a character are drawn between the pose of the previous step and the pose of the last one. The weight is the time left in the accumulator divided by 1/60. Rotation takes the short arc.
- `onUpdate` and `onFixedUpdate` read the pose of the body. `onLateUpdate` and drawing see the blended pose.
- Pausing keeps that blended pose still.
- The body in Jolt is not moved for drawing.
- Motion blur uses a quarter of the on-screen displacement since the previously presented frame. At half a pixel or less it does not run.
- The temporal history follows the pose of its own slot.

## Joints

`set_joint` ties the body of a node (its collider) to the body of another node, or to the world.

- The joint goes on the node that has the collider. One of the two bodies must be `dynamic`.
- The first call on a node adds a joint. `index` chooses one when there are several; the index after the last one adds another. `remove` takes it off.
- Joints exist only in Play. The pose of the two bodies at the start is the rest of the joint (angle 0, travel 0). Place the nodes as they must stay, then tie them.

### Kinds

| `kind` | What it does | Example |
| --- | --- | --- |
| `fixed` | Welded. | |
| `hinge` | Turns around `axis`, through `anchor`. | A door, a wheel. |
| `ball` | Turns freely around `anchor`. | A chain link. |
| `cone` | A ball that tilts up to `swing` degrees from the axis and twists within the limits. | A shoulder, a hip. |
| `slider` | Moves along `axis` without turning. | A piston, a drawer. |
| `distance` | Keeps `anchor` and `otherAnchor` within a distance. | A rope that holds, a spring. |

### Bodies and anchors

- `other` is the other node, by name or by path from the root (`Coche/Chasis`). Empty ties the body to the world.
- `anchor` and `axis` are in the space of this node.
- `otherAnchor` (only `distance`) is in the space of the other node, or in the world when there is no other node.

### Limits, springs, friction

- `limits` with `limitMin` and `limitMax`: degrees for `hinge` and for the twist of `cone`; metres for `slider` (minimum ≤ 0 ≤ maximum, measured from the rest). For `distance` they are the shortest and the longest length; without `limits` it keeps the length it has at the start.
- `springFrequency` (Hz; 0 is rigid) and `springDamping` (0 bounces, 1 settles) soften the stops of `hinge` and `slider`, or turn a `distance` into a spring.
- `friction` brakes the movement: N·m for `hinge` and `cone`, N for `slider`.

### Motor

- `motor`: `off`, `velocity` (`motorTarget` in degrees/s or m/s) or `position` (`motorTarget` in degrees or metres, and it holds it). Only `hinge` and `slider` have a motor.
- A positive target turns this node counter-clockwise seen from the tip of the axis, or moves it along the axis.
- `motorForce` limits the motor. 0 pushes as hard as needed.

### Collision and breaking

- `collide` decides whether the two bodies still collide with each other. By default they do not.
- `breakForce` is the force in newtons the joint stands before it breaks. 0 never breaks. A 10 kg body hanging still pulls with about 98.
- A broken joint is gone until Play starts again or a script calls `repair()`.
- When a joint breaks, its node receives the local event `jointBroken` with the argument `joint` (the index of the joint on the node).

### Result

The result has `problem`: empty, or the reason the joint would not be built: `node_has_no_collider`, `other_not_found`, `other_has_no_collider`, `other_is_this_node`.

### Recipes

- **Door:** a `dynamic` collider on the leaf, a `hinge` with `anchor` on the hinge edge, `axis` `[0, 1, 0]`, `limits` from -100 to 0, no `other`.
- **Wheel with a motor:** a `hinge` with `other` the chassis, `axis` the axle of the wheel, `motor` `velocity`.
- **Pendulum or hanging lamp:** a `ball` with `anchor` at the hanging point.
- **Rope bridge or chain:** each plank with a `hinge` or a `ball` to the one before.
- **Box hanging from a rope:** a `distance` with `otherAnchor` on the ceiling.
- **Platform that goes up and down:** a `slider` with `motor` `position`; the script changes `setMotorTarget`.

### In C++ and in the inspector

- The class is `mh::Joint` (`Joint.h`), with the same names as setters: `setKind`, `setOther`, `setMotorTarget`.
- `value()` gives the current angle or travel, `built()` says whether the joint exists, and `broken()` says whether it broke.
- In the inspector, "Move the anchor in the viewport" puts the viewport arrows on the anchor of the joint instead of on the node.

## Vehicles

`set_vehicle` makes a node a car, a truck or a three-wheeler.

- The vehicle goes on the node that has the collider, which is the chassis. The collider must be `dynamic` and have a mass (`mass` of `set_collider`): about 1200 for a car. Without `mass` a box weighs 1000 kg per cubic metre, which is several times too heavy for the default engine.
- The wheels are not bodies and need no colliders. Each is a cast from the chassis down to the ground, with a spring.
- Forward is the node's -Z, up is +Y, and right is +X. Model the car that way, or put the model under the vehicle's node turned to face -Z.
- Vehicles exist only in Play.

### Steps

1. Create the node of the car and give it a box collider that covers the body: `set_collider(name="Car", shape="box", halfExtents=[0.9, 0.4, 2], motionType="dynamic", mass=1200)`.
2. `set_vehicle(name="Car")`. The first call adds four wheels at the corners of the box: the front pair steers 35 degrees, the rear pair is driven and has the hand brake.
3. If the model has a node for each wheel, name them and take the centres from them: `set_vehicle(name="Car", wheels=[{"node": "Wheel_FL"}, {"node": "Wheel_FR"}, {"node": "Wheel_RL"}, {"node": "Wheel_RR"}], positionsFromNodes=true)`. Keep the order front left, front right, rear left, rear right, so each wheel keeps the steering and the drive the first call gave it.
4. Set `radius` and `width` of each wheel to those of the model.
5. Attach a behaviour that calls `setInput` (below). Without one the car stands still.

### Wheels

`wheels` is the whole list. In each wheel, a key that is left out keeps the value the wheel of that index had.

| Key | Meaning |
| --- | --- |
| `node` | The node that shows the wheel. In Play the vehicle moves it with the suspension, steers it and spins it. |
| `position` | The centre of the wheel as modelled, in the space of the vehicle's node. |
| `radius`, `width` | Metres. |
| `suspensionUp`, `suspensionDown` | Metres the wheel travels up and down from `position` (0.1 and 0.2). |
| `springFrequency`, `springDamping` | The spring: Hz (1 to 2 for a road car) and how fast it settles (0 bounces, 1 does not overshoot). |
| `steer` | The most it steers, in degrees. 0 does not steer. |
| `driven` | Whether the engine turns it. |
| `brakeTorque`, `handBrakeTorque` | N·m of each brake on this wheel. |
| `grip` | Multiplies the friction of the tyre. Below 1 it slides. |

A wheel with `x` below 0 and one with `x` above 0 at the same `z` are an axle. They share a differential when driven, and an anti-roll bar.

### Engine, gear box and body

- `maxTorque`, `minRpm`, `maxRpm`: the engine.
- `automatic` (the default) changes gear by itself and reverses when the throttle is negative. With `false` the behaviour calls `setGear`.
- `gearRatios`, `reverseRatio`, `shiftUpRpm`, `shiftDownRpm`, `differentialRatio`, `limitedSlip`: the gear box and the differentials.
- `centerOfMass`: a car that rolls over in corners wants it lower, `[0, -0.3, 0]`. It also makes the car rest a few centimetres higher, so two vehicles tied by a joint stand level with the same `centerOfMass` and lean a little (a quarter of a degree for 40 cm of difference) with different ones.
- `keepInertia` (off by default): with it the car rests at the same height wherever its centre of mass is, and vehicles tied by a joint stand level with different ones. Turn it on for both.
- `antiRoll`: the bar between the two wheels of an axle. `maxTilt` below 180 keeps the car from rolling over at all.
- `wheelCast`: `cylinder` climbs kerbs and steps; `ray` is cheaper and sinks into them.

### Driving from a behaviour

```cpp
void CarDriver::onStart()
{
    for (const auto& object : node()->objects())
    {
        if (object && object->asVehicle())
        {
            m_vehicle = object->asVehicle();
        }
    }
}

void CarDriver::onFixedUpdate(float)
{
    if (!m_vehicle)
    {
        return;
    }
    const float throttle = m_actions->axis("moveY");
    const float steer = m_actions->axis("moveX");
    const float handBrake = m_actions->down("jump") ? 1.f : 0.f;
    m_vehicle->setInput(throttle, steer, 0.f, handBrake);
}
```

- `setInput(throttle, steer, brake, handBrake)`: throttle from -1 to 1, steer from -1 (left) to 1 (right), the brakes from 0 to 1. Call it every tick or only when it changes.
- `speed()` is metres per second along the car's forward. `rpm()` and `gear()` are for a dashboard and for the engine's sound.
- `wheelState(index, state)` tells whether a wheel touches the ground, where, on which node, how far the suspension is pressed, the weight it carries and how much the tyre slips. A skid sound or a skid mark reads `slip` and `sideSlip`.

### Result

The result has `problem`: empty, or the reason the vehicle would not be built or would not move: `node_has_no_collider`, `collider_not_dynamic`, `no_wheels`, `wheel_node_not_found`, `no_driven_wheel`.

### What a vehicle does not do

- The wheels do not push other bodies aside: only the chassis collides. A wheel rolls over a small dynamic body and may press it into the ground.
- A wheel does not stand on a character or on a soft body: only the chassis touches a soft body.
- There are no tracked vehicles and no motorcycles that lean.

## Rag doll

`create_node(kind="ragdoll")` and `set_ragdoll` make a character fall limp. The node goes under the character, like spring bones.

### How it works

- The listed bones become capsules tied with cone joints.
- While `active` is true (in Play) physics moves the bones instead of the animation. The Animator's clip stands still and the character's node follows the body, so the node ends up where the body falls.
- When the rag doll falls, each part starts with the velocity its bone had in the animation.
- The character's own collider or character controller does not collide with the parts, but it still collides with the world. The game script turns it off or moves it if it is in the way.
- If the character has spring bones, they stop moving while it is limp.

### Bones

- When the node is created, the list fills itself if the character is a humanoid with the usual names, with any prefix: `Hips`, `Spine`, `Spine2` or `Chest`, `Head`, `LeftArm`, `LeftForeArm`, `LeftUpLeg`, `LeftLeg` and the right side.
- `humanoid: true` does that again and returns `humanoidFound`. It is 0 when no bone ends in `Hips` or `Pelvis`; then list the bones by hand.
- A rag doll with no listed bones looks for the humanoid ones the first time it falls, so creating the node is enough.
- `bones` is a list of names or of `{bone, radius, swing, twist}`. `radius` is half the thickness of the capsule in metres. `swing` and `twist` are the degrees the joint gives towards the listed bone above.
- Each part goes from its bone to the next listed bone below, or to the first child of the bone. A bone with several listed bones below it, like the hips, is a ball.
- A bone with `"hinge": true` is an elbow or a knee. It turns only around `axis` (in the space of the bone itself) between `min` and `max` degrees, where 0 is the pose it falls with.
- `humanoid: true` (and the automatic fill) puts hinges on forearms and lower legs, so that the forearm bends forwards and the lower leg bends backwards.

### Settings

| Key | Meaning | Default |
| --- | --- | --- |
| `active` | The character is limp. | |
| `mass` | The whole body, in kg. | 70 |
| `selfCollide` | The parts collide with each other. | false |
| `push` | A velocity in m/s given to every part: the blow that knocks it down. | |
| `blendTime` | Seconds it takes to get up. | 0.4 |

### Getting up

Turning `active` off gets the character up. During `blendTime` seconds the bones go from the fallen pose back to the animation, and the character's node goes to the floor under the body. What shows meanwhile is whatever the Animator plays, so a script sets the get-up clip first. `gettingUp` says whether it is in progress.

### From a behaviour and from the debug port

- In a behaviour the class is `mh::Ragdoll` (`Ragdoll.h`): `setActive(true)` and `push(velocity)`.
- With the game running with `--debug-port`, `{"type": "ragdoll", "path": "<node>", "active": true, "push": [x, y, z]}` knocks it down and `"active": false` gets it up.

## Soft bodies

`set_soft_body` makes the mesh of a node soft: it falls, squashes when it lands, wobbles and comes back to its shape. Use it for jelly, a rubber ball, a cushion, a sack, a blob enemy.

1. The node has a mesh (an imported model or a primitive). It must not be a skinned mesh, and it needs no collider: the soft body is its own.
2. `set_soft_body(name="Jelly")`. Read `problem` in the result: `""` means it will be simulated.
3. Tune `stiffness`, `mass`, `bounce` and `damping`. A `stiffness` of 0.5 is firm rubber: it gives a hundredth of its height under its own weight and holds up a rigid body as heavy as itself. 0.4 is jelly, 0.3 a cushion that sags, 0.2 a sack that slumps to two thirds of its height, and from 0.65 up it is nearly rigid. Below 0.4 a rigid body as heavy as the soft one sinks into it.

What to know:

- It moves in the game, and only when the scene has `physicsEnabled`. In the editor the mesh shows as it was made.
- The node follows the body: its position and rotation are the body's, and its children ride on it. Setting the node's position from game code takes the whole body there.
- It collides with the scene's colliders. It holds up a dynamic body put on it and pushes the ones it hits, with its `mass`.
- The body is a grid of points that fills the mesh, `resolution` cells along its longest side. The points are what collide, so something smaller than a cell can sink between them. A closed mesh gives the best grid; an open one, or one thinner than a cell, collides as the cells it goes through.
- A character stands on it and is stopped by it, without squashing it. A ray cast goes through it.
- Two soft bodies go through each other.
- The cost grows with the cube of `resolution`. 4 is enough for a ball or a box; use 6 to 8 for a shape with limbs.

From a behaviour the class is `mh::SoftBody` (`SoftBody.h`):

```cpp
#include "MostlyHarmless/SoftBody.h"

void Hopper::onStart()
{
    for (const auto& object : node()->objects())
    {
        if (object && object->asSoftBody())
        {
            m_soft = object->asSoftBody();
        }
    }
}

void Hopper::onFixedUpdate(float)
{
    // Every time it has come to rest it is thrown up at 5 m/s. An impulse is in kilogram
    // metres per second.
    if (m_soft && m_soft->simulating() && m_soft->velocity().length() < 0.05f)
    {
        m_soft->addImpulse({0.f, m_soft->mass() * 5.f, 0.f});
    }
}
```

`velocity()`, `setVelocity(v)` and `center()` read and set its motion; `resetSimulation()` puts it back at rest where the node is.

## Cloth and rope

`create_node(kind="cloth")` with `set_cloth`, and `create_node(kind="rope")` with `set_rope`, make simulated cloths and ropes. They hang, move with the wind and collide with the colliders of the scene.

- They move in the game, and only when the scene has `physicsEnabled`. In the editor a cloth shows its rest shape and a rope shows a straight line.
- They do not push or hold anything. A rigid body does not feel them, and two cloths do not collide with each other.
- All sizes are in metres, even when the node is under a scaled node. The bones of an imported character are often at 0.01.

### Cloth (`set_cloth`)

Shape:

| Key | Meaning |
| --- | --- |
| `shape` | `sheet` is a cloth that hangs from the node: the top edge centred on the node along X, going down along -Y, facing +Z (`width`, `height`). `tube` is a tube around the node with `topRadius` at the top, `bottomRadius` at the bottom, and `height`: a skirt. |
| `columns`, `rows` | Cells across (around, for a tube) and down, up to 64. More cells bend finer and cost more CPU. |
| `pin` | Which points are pinned to the node: `top` (a curtain, a cape, the waist of a skirt), `corners` (a banner between two posts), `left` (a flag on its pole) or `none` (it falls). |

Simulation:

| Key | Meaning |
| --- | --- |
| `stiffness` | 0 to 1. 1 does not stretch. |
| `bendStiffness` | 0 (silk) to 1 (cardboard). |
| `damping`, `gravityScale`, `friction` | Simulation values. |
| `thickness` | How many metres it stays away from what it touches. |
| `iterations` | Solver passes, 1 to 32. |
| `layer` | A collision layer, by name or index. |

Wind and material:

| Key | Meaning |
| --- | --- |
| `wind` | The air velocity `[x, y, z]` in m/s. |
| `windDrag` | How much the air pushes. 0 is no air. |
| `gust` | Gusts, 0 to 1. |
| `material` | An id of the library. Empty draws without a texture. With a two-sided material both sides show. |

Changing the shape or a simulation setting restarts the simulation from rest. Changing the wind or the material does not.

### Rope (`set_rope`)

A rope starts at its node.

| Key | Meaning |
| --- | --- |
| `length` | Length of the rope. |
| `segments` | 2 to 128. |
| `radius` | What is drawn and what collides. |
| `sides` | Faces of the drawn tube. |
| `end` | `free` (it hangs), `point` (pinned at `endPoint`, in the space of the rope's node) or `node` (pinned to the node `endNode`). |
| `endNode` | A path from the root such as `Postes/PosteB`, or a bare name, which takes the first node with that name. |
| `stiffness` | 0 (thread) to 1 (stiff cable). |

- The node at the other end can move.
- A rope longer than the distance between its ends hangs in a curve.
- The answer has `endPinned`. It is false when `end` is `node` and no node is at that path; the rope then hangs free.
- The other settings work as for cloth.

### Clothes on a character

First check whether the model already has bones for it. A character made with bones for hair, a tail, a skirt, ribbons or sleeves moves them with spring bones (below), which move the character's own mesh. Cloth is for garments the model does not have.

With cloth:

- A cape is a `sheet` cloth on a child node of a back bone.
- A skirt is a `tube` cloth on a child node of the hip bone.
- A tail or a lock of hair is a rope on a child node of the bone it comes out of.

The pinned points follow the bone with the animation.

To keep the cloth from going through the body, put `capsule` colliders with `motionType` `kinematic` on child nodes of the bones (torso, legs). Those colliders do take the scale of the bone, so their `radius` and `height` are in the units of the bone.

The rotation of the cloth's node sets the direction of the cloth. The editor shows the rest shape, which helps to place it.

Garments cannot be made from a mesh of your own: a cloth is always a sheet or a tube.

## Spring bones

`create_node(kind="springBones", parent=<the character>)` and `set_spring_bones` make bones the character already has (hair, tail, skirt, ribbons, sleeves) swing after the animation. Each bone is a pendulum with a spring that lags behind when the character moves and returns to the animated pose.

- The result shows on the character's own mesh. Nothing new is drawn.
- They work in the game, without physics: `physicsEnabled` does not matter. In the editor they do not move.
- The node goes as a child of the character, next to its Animator. The bones are found by name under the character.

### Bones and colliders

- `bones` is the list of bones that swing. An entry is the name of a bone node, or `{"bone", "chain", "stiffness", "drag", "radius", "forceScale"}`.
- With `chain` true (the default) every bone below is included too, so a whole lock of hair is one entry with its first bone.
- A bone without children does not swing. It is only the tip of the one before.
- `colliders` are balls the tips do not pass through: `{"bone", "offset", "radius"}`. `bone` is a body bone that carries the ball, `offset` is in metres on the axes of the bone, and `radius` is in metres.
- Both lists replace the previous ones.
- Every ball applies to every bone.

### Settings

| Key | Meaning | Default |
| --- | --- | --- |
| `stiffness` | Metres the tip is pulled towards the animated pose every 1/60 s. | 0.01 |
| `drag` | Part of its velocity the tip loses every 1/60 s. Lower swings longer. | 0.4 |
| `force` | A push in world space every 1/60 s. Gravity is `[0, -0.0001, 0]`. | |
| `radius` | Distance kept from the balls. | |
| `weight` | 0 (animation only) to 1. | |

Every ball applies to every bone.

The answer has `missing`: the names in `bones` and `colliders` that have no node under the character.

## Tail animator

`create_node(kind="tailAnimator", parent=<the character>)` and `set_tail_animator` make chains of bones the character already has (a tail, ears, tentacles, antennae, hair, a spine) trail, whip and wave after the animation.

- Each bone follows the bone before it, so a turn of the first bone travels down the chain. Spring bones are for bones that only swing each by itself; a tail animator is for a chain that moves as one thing.
- The result shows on the character's own mesh. Nothing new is drawn.
- It works in the game, without physics. In the editor it does not move.
- The node goes as a child of the character, next to its Animator. The bones are found by name under the character. A chain of plain nodes with no Animator works too: its bones are looked for under the tail animator's parent, and another creature's Animator further up the tree is not taken.
- A character mirrored with a negative scale has the mirror of the tail.
- While the tail animator's node is not active, the bones are the animation's.

### Chains and colliders

- `chains` is the list of chains. An entry is the name of the first bone that moves, or `{"start", "end"}`. Without `end` the first child of each bone is followed down to a bone with no children.
- One tail animator can have many chains with the same settings: every lock of hair, both ears.
- A chain may hang from another: a fin on a tail, a branch on a branch. Give each its own chain; the one whose first bone is under a bone of the other goes with it, in the same tail animator or in two.
- `colliders` are shapes the bones do not pass through: `{"node", "shape", "offset", "radius", "height", "halfSize"}`. `shape` is `sphere`, `capsule`, `box` or `plane`. A `plane` on a node at floor height keeps a tail from going through the floor.
- A collider's node is looked for under the character and then in the whole scene.
- Both lists replace the previous ones.
- `collideWorld: true` also keeps the bones out of the solid colliders the scene already has (`set_collider`, tile maps, terrain, characters), so a tail lies on the level with no collider of its own. The character's own colliders are passed through (the nearest character controller over the character, or with none the nearest body that is not static), not those of a lift or a vehicle it rides; a one-way platform holds the tail from above only; `worldIgnore` names more nodes to pass through and `worldLayers` is a mask of collision layers. The scene's `physicsEnabled` has to be on.
- In a 2D game set `collide2D: true`, and `axis2D` to the axis that points at the camera.
- `collisionShape: "chain"` holds the whole bones out of the colliders, not only their origins: use it when a thin collider slips between two bones. `collideChains: true` keeps the chains of the node apart.

### Settings

| Key | Meaning | Default |
| --- | --- | --- |
| `firstBone` | `turn`: it turns and its origin stays. `anchor`: it stays as the animation has it. `free`: its origin trails too. | `turn` |
| `slithery` | 0: each bone holds to the animation, like a branch. 1: each follows the one before, like a tentacle. | 1 |
| `curling` | How long the bones take to get to their place. Higher curls more. | 0.5 |
| `springiness` | Bounce. | 0 |
| `weight` | 0 (animation only) to 1. | 1 |
| `maxStretching` | 0 keeps the bones' length, 1 lets them stretch freely. | 0.375 |
| `angleLimit` | Degrees a bone may turn from the animation. 181 is no limit. | 181 |
| `gravity` | A pull in world space. `[0, -1, 0]` bends a slack tail a little, `[0, -10, 0]` lets it hang. | `[0, 0, 0]` |
| `waving` | The first bone swings by itself, with `wavingSpeed` and `wavingRange`. | true |
| `wind` | A push in world space, in the units of `gravity`. | `[0, 0, 0]` |
| `radius` | Distance a bone keeps from the colliders, in metres. | 0.05 |
| `ik`, `ikTarget` | The chain bends for its tip to touch the node named. | false |

- A setting with a `...Curve` beside it (`slitheryCurve`, `weightCurve`, `gravityCurve`...) changes along the chain: `[1, 0.2]` multiplies it by 1 at the first bone and by 0.2 at the tip.
- For a stiff tail that only sways, lower `slithery` and `curling`. For hair, set `waving` to false and give it `gravity`.
- `rotationOnly: true` keeps every bone's length exactly; `skinOnly: true` leaves the bones' nodes alone and moves the skin only, which is cheaper when nothing is attached to the bones.
- `onlyWhenVisible: true` and `maxDistance` stop the work for tails nobody sees. Many tail animators are worked out on several threads by themselves.
- `set_tail_animator` takes every setting of the scene file's object; `docs/physics.md` lists them all.

The answer has `missing`: the names in `chains`, `colliders` and `ikTarget` that have no node.

### A mesh with no bones

`skin_mesh_chain(name=<the node that draws the mesh>, bones=8, axis="-z")` gives a mesh with no skeleton a chain of bones and a tail animator on it: a tail or a tentacle modelled as one mesh.

- `axis` is the side of the mesh the chain runs along (`auto` is its longest), and its sign where the chain starts: start it where the mesh is attached.
- It makes a new mesh in the library and bone nodes under the node. Save the scene before calling it.
- Without `boneName` the bones take the first name the character has no bone of: `Tail0`..., then `TailB0`..., `TailC0`... A name the character already has is refused (`bones_exist`), and so is a chain whose names are too long for the mesh file (`bone_paths_too_long`: fewer bones or a shorter name).
- Then configure the `Tail Animator` child it made with `set_tail_animator`.

## Wind

`create_node(kind="wind")` and `set_wind` make the wind of the scene. It blows the way its node points (its -Z): turn the node with `set_transform`. Every tail animator takes it, as much as its `windInfluence` says.

| Key | Meaning | Default |
| --- | --- | --- |
| `strength` | The push, in the units of a tail animator's `gravity`. 1 leans a slack tail a little, 10 carries it flat. | 1 |
| `wander` | Degrees it turns away from where the node points. | 45 |
| `gusts` | How much the strength comes and goes, 0 to 1. | 0.5 |
| `turbulence` | A push that keeps changing its way, as a share of the strength. | 0.3 |
| `variation`, `variationSize` | How much it differs from place to place, and metres between two places with a wind of their own. | 0.3, 10 |
| `radius` | Over 0: only inside a ball of that radius round the node. | 0 |

Several winds add up. A tail animator also has a wind of its own (`wind`), for one that no other should feel.

## Mesh instances

`create_node(kind="meshInstances")` and `set_mesh_instances` draw one mesh many times in one draw call: rocks, crates, posts, trees. Use it when the same prop repeats tens or thousands of times and no copy needs anything of its own. Many copies cost much less per frame than the same number of mesh nodes.

### What the copies cannot do

- The copies are not nodes. They have no collider, no behaviour and no selection, and they cannot be clicked in the viewport.
- They have no outline, highlight or dissolve.
- They do not use levels of detail, and all of them are drawn while the node is active.
- Only opaque materials work.

For a few props, or props the player touches, use mesh nodes.

### Mesh and materials

- `mesh` is a mesh id of the library.
- `materials` has one material id per part of the mesh. A part without a material takes the first one. With none, the mesh is drawn without a texture.
- `like=<node>` copies the mesh and the materials of a mesh node already placed. This is the most convenient way: place the prop once, check that it looks right, and pass it in `like`.
- The answer has `parts`: how many materials the mesh takes.

### The copies

- `instances` replaces the list and `add` appends to it. `instances=[]` removes all copies.
- Each copy is `{"position": [x, y, z], "rotation": [x, y, z], "scale": [x, y, z]}`. Rotation is in degrees and `scale` also accepts one number. Every key is optional.
- The copies are in the space of the node: moving the node moves them all.

### Shadows

`castShadows` is true by default. While neither the copies nor the node move, the shadow maps are not redrawn because of them.

### In the game

A behaviour changes the list with `MeshInstances` (`MeshInstances.h`): `setInstances`, `add`, `set`, `remove`, `clear`.

### Example

```
create_node(kind="meshInstances", name="Rocas")
set_mesh_instances(name="Rocas", like="Roca_01", instances=[{"position": [0, 0, 0]}, {"position": [3, 0, 1], "rotation": [0, 40, 0], "scale": 1.5}])
```
