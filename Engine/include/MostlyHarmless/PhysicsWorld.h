#pragma once

#include "MostlyHarmless/Api.h"
#include "MostlyHarmless/Layer.h"
#include "MostlyHarmless/Quaternion.h"
#include "MostlyHarmless/Vector2.h"
#include "MostlyHarmless/Vector3.h"

#include <cstdint>
#include <memory>
#include <vector>

namespace mh
{

class Collider;
class Joint;
class Vehicle;
struct VehicleWheelState;
class CharacterController;
class Node;
struct SoftBodyDesc;
struct RagdollDesc;

struct PhysicsHit
{
    bool hit = false;
    float t = 0.f;
    vector3 point;
    vector3 normal;
    Node* node = nullptr;
};

// Where a capsule is inside a solid body (PhysicsWorld::capsuleContacts).
struct PhysicsContact
{
    // The way out of the body, of length one, and how far along it, in metres.
    vector3 normal;
    float depth = 0.f;
    // On the body's surface, in the world.
    vector3 point;
    Node* node = nullptr;
};

struct DebugLine
{
    vector3 a;
    vector3 b;
    vector3 color;
    bool highlight = false;
};

class MH_API PhysicsWorld
{
public:
    PhysicsWorld();
    ~PhysicsWorld();

    PhysicsWorld(const PhysicsWorld&) = delete;
    PhysicsWorld& operator=(const PhysicsWorld&) = delete;

    void reset();

    // Fixed integration step. step() accumulates dt and runs at most kMaxTicksPerStep
    // ticks per call; time past the cap is dropped, not carried as debt.
    static constexpr float kStepDt = 1.f / 60.f;
    static constexpr int kMaxTicksPerStep = 4;

    void step(float dt, Node& root, bool simulate);
    // One simulate after every root is bound and synced. A null entry is skipped.
    void step(float dt, Node* const* roots, int rootCount, bool simulate);

    // Caller-clocked stepping. A caller that runs its own fixed-rate gameplay uses these
    // instead of step(), so each gameplay tick pairs with exactly one physics tick.
    // sync() binds and syncs the roots without integrating (a frame with no tick).
    // tick() syncs, then integrates exactly one kStepDt. It ignores the internal
    // accumulator; call setStepRemainder() after the frame's ticks for interpolation.
    void sync(Node* const* roots, int rootCount, bool simulate);
    void tick(Node* const* roots, int rootCount, bool simulate);
    void setStepRemainder(float remainder);

    // step() leaves dynamic bodies and characters on the simulated pose.
    // publishRenderPoses writes the draw pose: previous + (current - previous) * alpha,
    // alpha = step remainder / (1/60), rotation on the short arc.
    // restoreRenderPoses puts the simulated pose back when the node still wears the
    // published one. A node moved in between keeps that move and drops its history.
    // Restore before the next step.
    void publishRenderPoses();
    void restoreRenderPoses();

    void bind(Collider& collider);
    void unbind(Collider& collider);
    // Builds the collider's body again as the collider is now. The shapes made of the pieces
    // of its mesh are kept, so a piece that did not change is not cooked again.
    void rebind(Collider& collider);
    // Takes the body out of the world and keeps the shape. The next bind puts it back.
    void suspend(Collider& collider);
    void bind(CharacterController& character);
    void unbind(CharacterController& character);
    void suspend(CharacterController& character);

    // Joints (Joint.h). A bound joint is made as soon as both of its bodies are in the world
    // and the scene simulates, and made again when either body is rebuilt. jointChanged drops
    // it so the next step makes it with the joint's settings of that moment; with `frame` the
    // rest pose is taken again from where the bodies are then.
    void bind(Joint& joint);
    void unbind(Joint& joint);
    void jointChanged(Joint& joint, bool frame);
    void jointMotorChanged(Joint& joint);
    bool jointBuilt(const Joint& joint) const;
    // A joint that broke (Joint::setBreakForce) stays out of the world until it is repaired
    // or the scene stops simulating.
    bool jointBroken(const Joint& joint) const;
    void repairJoint(Joint& joint);
    // Hinge: degrees from the rest pose. Slider: metres. 0 for the others and when not built.
    float jointValue(const Joint& joint) const;
    // Joints that exist in the world now.
    int jointCount() const;

    // Vehicles (Vehicle.h). A bound vehicle is made as soon as its chassis body is in the
    // world and the scene simulates, and made again when the body is rebuilt. vehicleChanged
    // drops it so the next step makes it with the vehicle's settings of that moment.
    void bind(Vehicle& vehicle);
    void unbind(Vehicle& vehicle);
    void vehicleChanged(Vehicle& vehicle);
    bool vehicleBuilt(const Vehicle& vehicle) const;
    int vehicleGear(const Vehicle& vehicle) const;
    float vehicleRpm(const Vehicle& vehicle) const;
    float vehicleSpeed(const Vehicle& vehicle) const;
    bool vehicleWheelState(const Vehicle& vehicle, int index, VehicleWheelState& out) const;
    // Vehicles that exist in the world now.
    int vehicleCount() const;

    // ignoreSensors leaves triggers out of this cast. The default (false) hits sensors.
    bool raycast(const vector3& origin, const vector3& direction,
                 float maxDistance, PhysicsHit& out,
                 std::uint32_t layerMask = kLayerAll,
                 const Node* ignore = nullptr,
                 bool ignoreSensors = false);

    // The same ray against what does not move only: static bodies that are not triggers. A
    // dynamic or kinematic body, a character and a soft body are passed through, however
    // many of them the ray crosses.
    bool raycastStatic(const vector3& origin, const vector3& direction,
                       float maxDistance, PhysicsHit& out,
                       std::uint32_t layerMask = kLayerAll);

    // Ray on the plane z. Direction is XY. One-way platforms still register a hit.
    bool raycast2d(const vector2& origin, float z, const vector2& direction,
                   float maxDistance, PhysicsHit& out,
                   std::uint32_t layerMask = kLayerAll,
                   const Node* ignore = nullptr,
                   bool ignoreSensors = false);

    // Dynamic bodies only. False when the collider has no simulated body yet.
    bool tryGetBodyVelocity(const Collider& collider, vector3& linear, vector3& angular) const;
    void setBodyVelocity(Collider& collider, const vector3& linear, const vector3& angular);
    // Dynamic and kinematic bodies. No body yet is a no-op; createBody reads the collider.
    void setBodyDamping(Collider& collider, float linear, float angular);

    bool overlapSphere(const vector3& center, float radius,
                       std::vector<Node*>& out,
                       std::uint32_t layerMask = kLayerAll) const;

    // Wakes the sleeping bodies whose bounds touch a box of the world: for when what they
    // rest on was changed or taken away, which by itself leaves them asleep where they are.
    void wakeBodiesInBox(const vector3& min, const vector3& max);

    // Nodes whose moving body (dynamic, kinematic, a character) has bounds within `radius` of
    // `center`. Bounds only, no contacts, and static bodies (terrain, level meshes) are skipped:
    // cheap for a large area, where overlapSphere would test every triangle in reach.
    void overlapMovers(const vector3& center, float radius,
                       std::vector<Node*>& out,
                       std::uint32_t layerMask = kLayerAll) const;

    // The triangles of what stands still inside a box of the world: every static body that is
    // not a trigger, whatever its shape (a box, a sphere and a capsule come as the triangles
    // of their surface, a mesh and a height field as their own). Three points a triangle,
    // added to `out`. What a navigation mesh is baked from.
    void staticTriangles(const vector3& boxMin, const vector3& boxMax,
                         std::vector<vector3>& out,
                         std::uint32_t layerMask = kLayerAll) const;

    // The solid bodies a capsule is inside of, whose two balls of `radius` have their centres
    // at `a` and `b` (the same point: a ball), with the shortest way out of each. A mesh gives
    // one for every triangle touched. Triggers are left out, and so is a one-way platform that
    // is not under the capsule. ignore: bodies of these nodes and of the nodes under them are
    // passed through. It may be called from several threads at once while nothing changes the
    // world; the first call after bodies came or went has to be on one.
    void capsuleContacts(const vector3& a, const vector3& b, float radius,
                         std::vector<PhysicsContact>& out,
                         std::uint32_t layerMask = kLayerAll,
                         const std::vector<const Node*>* ignore = nullptr) const;

    // Nodes currently touching a sensor on `node`, or sensors `node` is touching.
    // Filled from the last physics step. Movement still does not block on sensors.
    void overlappingTriggers(const Node* node, std::vector<Node*>& out) const;

    bool shapecastBox(const vector3& origin, const vector3& halfExtents,
                      const quaternion& rotation, const vector3& direction,
                      float maxDistance, PhysicsHit& out,
                      std::uint32_t layerMask = kLayerAll) const;

    // `origin` is the capsule center. `height` is the total height, caps included.
    // `rotation` orients the capsule's Y axis.
    bool shapecastCapsule(const vector3& origin, float radius, float height,
                          const quaternion& rotation, const vector3& direction,
                          float maxDistance, PhysicsHit& out,
                          std::uint32_t layerMask = kLayerAll) const;

    void gatherDebugLines(const vector3& cameraPos, const Collider* highlightCollider = nullptr,
                         const CharacterController* highlightCharacter = nullptr);
    const std::vector<DebugLine>& debugLines() const;

    int bodyCount() const;
    int characterCount() const;
    // How many pieces of colliders' meshes (Collider::setCollisionMeshParts) were made into
    // shapes since the world began. A piece kept from the last time is not counted.
    std::uint64_t meshPiecesCooked() const;

    void setGravity(const vector3& gravity);
    const vector3& gravity() const;

    // Drops a partial step so the next step() starts from the dt it is given.
    void resetStepClock();
    // While set, step() runs jobs on one thread. Normal play stays on the pool.
    void setSingleThreaded(bool single);

    // Ragdolls (Ragdoll.h): dynamic capsules with no Collider behind them, each tied to its
    // parent part by a cone joint. An id is 0 for none and stops being alive when the ragdoll
    // is destroyed or the world is reset. softBodyOwner tells whether the world is still there.
    std::uint32_t createRagdoll(const RagdollDesc& desc);
    void destroyRagdoll(std::uint32_t id);
    bool ragdollAlive(std::uint32_t id) const;
    // Where the centre of every part is and how it is turned, after the last tick.
    bool ragdollPose(std::uint32_t id, std::vector<vector3>& positions, std::vector<quaternion>& rotations) const;
    // Metres per second added to every part.
    void addRagdollVelocity(std::uint32_t id, const vector3& velocity);
    int ragdollCount() const;

    // Soft bodies (SoftBody.h): what Cloth and Rope simulate with. An id is 0 for none, and
    // stops being alive when the body is destroyed or the world is reset.
    std::uint32_t createSoftBody(const SoftBodyDesc& desc);
    void destroySoftBody(std::uint32_t id);
    bool softBodyAlive(std::uint32_t id) const;
    // Where the pinned points are from the next tick on: count indices and world positions.
    // Kept until set again.
    void setSoftBodyPins(std::uint32_t id, const std::uint32_t* indices, const vector3* positions, std::uint32_t count);
    // Air moving at velocity (world, metres per second) pushes the body every tick: a cloth
    // by how much each triangle faces it, a rope along its whole length. drag is how hard,
    // per second; 0 turns it off.
    void setSoftBodyWind(std::uint32_t id, const vector3& velocity, float drag);
    // The world position of every point, after the last tick. False for an id that is not alive.
    bool softBodyPoints(std::uint32_t id, std::vector<vector3>& out) const;
    // The mean velocity of its free points, a velocity added to every one of them, and every
    // point taken through a matrix (a move of the whole body, with its velocities turned).
    vector3 softBodyVelocity(std::uint32_t id) const;
    void addSoftBodyVelocity(std::uint32_t id, const vector3& velocity);
    void moveSoftBody(std::uint32_t id, const Matrix4& delta);
    int softBodyCount() const;
    // Expires when this world is destroyed: what holds a soft body id keeps it, to know
    // whether the world is still there to give the body back to.
    std::weak_ptr<void> softBodyOwner() const;

private:
    // Binds and syncs every root. False when not simulating (characters follow nodes).
    bool prepareStep(Node* const* roots, int rootCount, bool simulate);
    void beginSimulating();
    void integrateTick();

    struct Impl;
    std::unique_ptr<Impl> m_impl;
};

} // namespace mh
