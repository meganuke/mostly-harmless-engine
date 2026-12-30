#include <Jolt/Jolt.h>

#include <Jolt/Core/JobSystemSingleThreaded.h>
#if !defined(__EMSCRIPTEN__)
#include <Jolt/Core/JobSystemThreadPool.h>
#endif
#include <Jolt/Core/TempAllocator.h>
#include <Jolt/Physics/Body/AllowedDOFs.h>
#include <Jolt/Physics/Body/BodyCreationSettings.h>
#include <Jolt/Physics/Body/BodyFilter.h>
#include <Jolt/Physics/Body/BodyInterface.h>
#include <Jolt/Physics/Body/BodyLock.h>
#include <Jolt/Physics/Body/MotionProperties.h>
#include <Jolt/Physics/Character/CharacterVirtual.h>
#include <Jolt/Physics/Collision/CastResult.h>
#include <Jolt/Physics/Collision/CollideShape.h>
#include <Jolt/Physics/Collision/CollisionCollectorImpl.h>
#include <Jolt/Physics/Collision/ContactListener.h>
#include <Jolt/Physics/Collision/EstimateCollisionResponse.h>
#include <Jolt/Physics/Collision/NarrowPhaseQuery.h>
#include <Jolt/Physics/Collision/RayCast.h>
#include <Jolt/Physics/Collision/ShapeCast.h>
#include <Jolt/Physics/Collision/Shape/BoxShape.h>
#include <Jolt/Physics/Collision/Shape/HeightFieldShape.h>
#include <Jolt/Physics/Collision/Shape/CapsuleShape.h>
#include <Jolt/Physics/Collision/Shape/ConvexHullShape.h>
#include <Jolt/Physics/Collision/Shape/MeshShape.h>
#include <Jolt/Physics/Collision/Shape/MutableCompoundShape.h>
#include <Jolt/Physics/Collision/Shape/OffsetCenterOfMassShape.h>
#include <Jolt/Physics/Collision/Shape/RotatedTranslatedShape.h>
#include <Jolt/Physics/Collision/Shape/ScaledShape.h>
#include <Jolt/Physics/Collision/Shape/SphereShape.h>
#include <Jolt/Physics/Collision/Shape/StaticCompoundShape.h>
#include <Jolt/Physics/Constraints/DistanceConstraint.h>
#include <Jolt/Physics/Constraints/FixedConstraint.h>
#include <Jolt/Physics/Constraints/HingeConstraint.h>
#include <Jolt/Physics/Constraints/PointConstraint.h>
#include <Jolt/Physics/Constraints/SliderConstraint.h>
#include <Jolt/Physics/Constraints/SwingTwistConstraint.h>
#include <Jolt/Physics/PhysicsSettings.h>
#include <Jolt/Physics/PhysicsSystem.h>
#include <Jolt/Physics/SoftBody/SoftBodyCreationSettings.h>
#include <Jolt/Physics/SoftBody/SoftBodyMotionProperties.h>
#include <Jolt/Physics/SoftBody/SoftBodySharedSettings.h>
#include <Jolt/Physics/Vehicle/VehicleCollisionTester.h>
#include <Jolt/Physics/Vehicle/VehicleConstraint.h>
#include <Jolt/Physics/Vehicle/WheeledVehicleController.h>

#include "Physics/JoltContext.h"
#include "Physics/JoltDebugRenderer.h"
#include "Physics/JoltLayers.h"
#include "Physics/JoltMath.h"

#include "MostlyHarmless/CharacterController.h"
#include "MostlyHarmless/Collider.h"
#include "MostlyHarmless/EventBus.h"
#include "MostlyHarmless/Joint.h"
#include "MostlyHarmless/Log.h"
#include "MostlyHarmless/Matrix4.h"
#include "MostlyHarmless/Mesh.h"
#include "MostlyHarmless/Node.h"
#include "MostlyHarmless/Scene.h"
#include "MostlyHarmless/PhysicsWorld.h"
#include "MostlyHarmless/Ragdoll.h"
#include "MostlyHarmless/SoftBody.h"
#include "MostlyHarmless/Vehicle.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <functional>
#include <mutex>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace mh
{
namespace
{

constexpr float kPoseEpsilon = 1e-4f;

struct BuiltBody
{
    ColliderShape shape = ColliderShape::Box;
    vector3 halfExtents;
    float radius = 0.f;
    float height = 0.f;
    int hfSampleCount = 0;
    float hfSampleSpacing = 0.f;
    std::uint32_t hfVersion = 0;
    MotionType motion = MotionType::Static;
    bool trigger = false;
    std::uint32_t layer = kLayerDefault;
    float friction = 0.f;
    float restitution = 0.f;
    vector3 scale{1.f, 1.f, 1.f};
    std::string meshId;
    const Mesh* mesh = nullptr;
    std::uint32_t meshVersion = 0;
    // The pieces of a mesh given in pieces, and the content each had (meshPartsKey).
    std::uint64_t meshPartsKey = 0;
    bool massOverride = false;
    float mass = 0.f;
    bool ccd = false;
    bool lockRotationX = false;
    bool lockRotationY = false;
    bool lockRotationZ = false;
    bool planar = false;
    // Node world revision and collision mesh version the body was last synced to.
    std::uint64_t syncedRevision = ~0ull;
    std::uint32_t syncedMeshVersion = 0;
    std::uint64_t syncedMeshPartsKey = 0;
};

// One number for the pieces of a collider's mesh and the content each has now: it changes
// when a piece does. 0 for a collider with no pieces.
std::uint64_t meshPartsKey(const Collider& collider)
{
    const std::vector<const Mesh*>& parts = collider.collisionMeshParts();
    if (parts.empty())
    {
        return 0;
    }
    std::uint64_t key = 1469598103934665603ull;
    const auto mix = [&key](std::uint64_t value) {
        key ^= value;
        key *= 1099511628211ull;
    };
    for (const Mesh* mesh : parts)
    {
        mix(static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(mesh)));
        mix(mesh ? mesh->contentVersion() : 0u);
    }
    return key != 0 ? key : 1;
}

struct WorldPose
{
    vector3 translation;
    quaternion rotation;
    vector3 scale;
    bool valid = false;
};

const char* colliderName(const Collider& collider)
{
    if (const Node* node = collider.node())
    {
        if (!node->name().empty())
        {
            return node->name().c_str();
        }
    }
    return "collider";
}

bool differs(float a, float b)
{
    return std::fabs(a - b) > kPoseEpsilon;
}

bool differs(const vector3& a, const vector3& b)
{
    return differs(a.x, b.x) || differs(a.y, b.y) || differs(a.z, b.z);
}

bool shapeDiffers(const BuiltBody& built, const Collider& collider, const vector3& scale)
{
    return built.shape != collider.shape()
        || built.motion != collider.motionType()
        || built.trigger != collider.isTrigger()
        || built.layer != collider.layer()
        || differs(built.radius, collider.radius())
        || differs(built.height, collider.height())
        || built.hfSampleCount != collider.heightFieldSampleCount()
        || differs(built.hfSampleSpacing, collider.heightFieldSampleSpacing())
        || built.hfVersion != collider.heightFieldVersion()
        || differs(built.friction, collider.friction())
        || differs(built.restitution, collider.restitution())
        || differs(built.halfExtents, collider.halfExtents())
        || differs(built.scale, scale)
        || built.mesh != collider.collisionMesh()
        || built.meshVersion != (collider.collisionMesh() ? collider.collisionMesh()->contentVersion() : 0)
        || built.meshPartsKey != meshPartsKey(collider)
        || built.meshId != collider.collisionMeshId()
        || built.massOverride != collider.hasMassOverride()
        || (collider.hasMassOverride() && differs(built.mass, collider.massOverride()))
        || built.ccd != collider.ccd()
        || built.lockRotationX != collider.lockRotation(0)
        || built.lockRotationY != collider.lockRotation(1)
        || built.lockRotationZ != collider.lockRotation(2)
        || built.planar != collider.planar();
}

WorldPose decomposeWorld(const Matrix4& world)
{
    WorldPose pose;
    const vector3 x{world.m[0], world.m[1], world.m[2]};
    const vector3 y{world.m[4], world.m[5], world.m[6]};
    const vector3 z{world.m[8], world.m[9], world.m[10]};
    const float sx = x.length();
    const float sy = y.length();
    const float sz = z.length();
    const float det = dot(x, cross(y, z));
    if (sx <= 1e-8f || sy <= 1e-8f || sz <= 1e-8f || det <= 0.f)
    {
        return pose;
    }

    Matrix4 rotation = Matrix4::identity();
    rotation.m[0] = x.x / sx;
    rotation.m[1] = x.y / sx;
    rotation.m[2] = x.z / sx;
    rotation.m[4] = y.x / sy;
    rotation.m[5] = y.y / sy;
    rotation.m[6] = y.z / sy;
    rotation.m[8] = z.x / sz;
    rotation.m[9] = z.y / sz;
    rotation.m[10] = z.z / sz;

    pose.translation = {world.m[12], world.m[13], world.m[14]};
    pose.rotation = quaternion::fromMatrix(rotation);
    pose.scale = {sx, sy, sz};
    pose.valid = true;
    return pose;
}

bool poseDiffers(JPH::Vec3Arg position, JPH::QuatArg rotation, const vector3& targetPos, const quaternion& targetRot)
{
    const vector3 delta = physics::fromJolt(position) - targetPos;
    if (delta.lengthSquared() > kPoseEpsilon * kPoseEpsilon)
    {
        return true;
    }
    const quaternion bodyRot = physics::fromJolt(rotation);
    const float alignment = std::fabs(
        bodyRot.x * targetRot.x + bodyRot.y * targetRot.y + bodyRot.z * targetRot.z + bodyRot.w * targetRot.w);
    return std::fabs(alignment - 1.f) > kPoseEpsilon;
}

JPH::EMotionType toJoltMotion(MotionType motion)
{
    switch (motion)
    {
    case MotionType::Kinematic:
        return JPH::EMotionType::Kinematic;
    case MotionType::Dynamic:
        return JPH::EMotionType::Dynamic;
    case MotionType::Static:
    default:
        return JPH::EMotionType::Static;
    }
}

struct BodyPose
{
    vector3 translation;
    quaternion rotation;
};

BodyPose colliderBodyPose(const Collider& collider, const WorldPose& node)
{
    BodyPose body;
    const quaternion localRot = collider.localRotation().normalized();
    body.rotation = (node.rotation * localRot).normalized();
    const vector3 center = collider.center();
    const vector3 scaled{
        center.x * node.scale.x,
        center.y * node.scale.y,
        center.z * node.scale.z};
    body.translation = node.translation + node.rotation.rotate(scaled);
    return body;
}

void nodePoseFromBody(
    const Collider& collider,
    const vector3& bodyPos,
    const quaternion& bodyRot,
    const vector3& nodeScale,
    vector3& nodePos,
    quaternion& nodeRot)
{
    const quaternion localRot = collider.localRotation().normalized();
    nodeRot = (bodyRot * localRot.conjugated()).normalized();
    const vector3 center = collider.center();
    const vector3 scaled{
        center.x * nodeScale.x,
        center.y * nodeScale.y,
        center.z * nodeScale.z};
    nodePos = bodyPos - nodeRot.rotate(scaled);
}

vector3 shapeScale(const Collider& collider, const vector3& worldScale, std::unordered_set<const Collider*>& nonUniformLogged)
{
    if (collider.shape() == ColliderShape::HeightField)
    {
        return worldScale;
    }
    if (collider.shape() == ColliderShape::Box || collider.shape() == ColliderShape::Mesh)
    {
        const quaternion localRot = collider.localRotation().normalized();
        auto stretch = [&](const vector3& axis) {
            const vector3 direction = localRot.rotate(axis);
            const vector3 weighted{
                direction.x * worldScale.x,
                direction.y * worldScale.y,
                direction.z * worldScale.z};
            const float length = weighted.length();
            return length > 1.0e-8f ? length : 1.0e-8f;
        };
        return {stretch({1.f, 0.f, 0.f}), stretch({0.f, 1.f, 0.f}), stretch({0.f, 0.f, 1.f})};
    }
    const float lo = std::min(worldScale.x, std::min(worldScale.y, worldScale.z));
    const float hi = std::max(worldScale.x, std::max(worldScale.y, worldScale.z));
    if (lo > 1e-8f && hi / lo > 1.01f && nonUniformLogged.insert(&collider).second)
    {
        logError("Collider '%s': non-uniform scale on %s, using max axis",
            colliderName(collider),
            collider.shape() == ColliderShape::Sphere ? "sphere" : "capsule");
    }
    return {hi, hi, hi};
}

void applyWorldPose(Node& node, const vector3& worldPos, const quaternion& worldRot)
{
    vector3 localPos = worldPos;
    quaternion localRot = worldRot;
    if (Node* parent = node.parent())
    {
        const Matrix4 world = Matrix4::translation(worldPos) * worldRot.toMatrix();
        const Matrix4 local = parent->worldMatrix().inverse() * world;
        localPos = {local.m[12], local.m[13], local.m[14]};
        const WorldPose localPose = decomposeWorld(local);
        if (localPose.valid)
        {
            localRot = localPose.rotation;
        }
    }
    node.setPosition(localPos);
    node.setRotation(localRot);
}

float quatDot(const quaternion& a, const quaternion& b)
{
    return a.x * b.x + a.y * b.y + a.z * b.z + a.w * b.w;
}

quaternion slerpShort(quaternion a, quaternion b, float u)
{
    a = a.normalized();
    b = b.normalized();
    float dot = quatDot(a, b);
    if (dot < 0.f)
    {
        b = {-b.x, -b.y, -b.z, -b.w};
        dot = -dot;
    }
    if (dot > 0.9995f)
    {
        quaternion mixed{
            a.x * (1.f - u) + b.x * u,
            a.y * (1.f - u) + b.y * u,
            a.z * (1.f - u) + b.z * u,
            a.w * (1.f - u) + b.w * u};
        return mixed.normalized();
    }
    dot = std::min(1.f, std::max(-1.f, dot));
    const float theta = std::acos(dot);
    const float sine = std::sin(theta);
    if (std::fabs(sine) <= 1.0e-6f)
    {
        return a;
    }
    const float w0 = std::sin((1.f - u) * theta) / sine;
    const float w1 = std::sin(u * theta) / sine;
    quaternion mixed{a.x * w0 + b.x * w1, a.y * w0 + b.y * w1, a.z * w0 + b.z * w1, a.w * w0 + b.w * w1};
    return mixed.normalized();
}

bool orientationsDiffer(const quaternion& a, const quaternion& b)
{
    const float alignment = std::fabs(quatDot(a, b));
    return std::fabs(alignment - 1.f) > kPoseEpsilon;
}

bool positionsDiffer(const vector3& a, const vector3& b)
{
    return (a - b).lengthSquared() > kPoseEpsilon * kPoseEpsilon;
}

// Draw-pose history for one node. Worlds are the poses written by the step.
// Locals are what publish stored so a parent move does not look like an edit.
struct RenderPose
{
    bool paired = false;
    vector3 previousWorld;
    quaternion previousWorldRot;
    vector3 currentWorld;
    quaternion currentWorldRot;
    bool published = false;
    vector3 publishedLocal;
    quaternion publishedLocalRot;
    vector3 authoritativeLocal;
    quaternion authoritativeLocalRot;
    vector3 currentLocal;
    quaternion currentLocalRot;
};

void assignRenderPair(RenderPose& pose, const Node& node, const vector3& worldPos, const quaternion& worldRot)
{
    pose.previousWorld = worldPos;
    pose.previousWorldRot = worldRot;
    pose.currentWorld = worldPos;
    pose.currentWorldRot = worldRot;
    pose.currentLocal = node.position();
    pose.currentLocalRot = node.rotation();
    pose.paired = true;
}

bool nodeHasCollider(const Node& node)
{
    for (const auto& object : node.objects())
    {
        if (object && object->asCollider())
        {
            return true;
        }
    }
    return false;
}

bool nodeHasCharacter(const Node& node)
{
    for (const auto& object : node.objects())
    {
        if (object && object->asCharacterController())
        {
            return true;
        }
    }
    return false;
}

class SensorSkipBodyFilter final : public JPH::BodyFilter
{
public:
    bool ShouldCollideLocked(const JPH::Body& body) const override
    {
        return !body.IsSensor();
    }
};

// Only what does not move: no dynamic or kinematic body, no character, no soft body, no trigger.
class StaticBodyFilter final : public JPH::BodyFilter
{
public:
    bool ShouldCollideLocked(const JPH::Body& body) const override
    {
        return body.IsStatic() && !body.IsSensor();
    }
};

// What a wheel of a vehicle stands on: not the vehicle itself, not a trigger and not a soft
// body, which Jolt's vehicle would push as if it were rigid.
class WheelBodyFilter final : public JPH::BodyFilter
{
public:
    explicit WheelBodyFilter(const JPH::BodyID& vehicle)
        : m_vehicle(vehicle)
    {
    }

    bool ShouldCollide(const JPH::BodyID& id) const override
    {
        return id != m_vehicle;
    }

    bool ShouldCollideLocked(const JPH::Body& body) const override
    {
        return !body.IsSensor() && !body.IsSoftBody();
    }

private:
    JPH::BodyID m_vehicle;
};

// What stands behind the body of a compound (PhysicsWorld::createCompound), by the body's
// user data. Changed only between steps.
struct CompoundOwner
{
    Node* owner = nullptr;
    std::uint32_t layer = 0;
    std::uint32_t id = 0;
    bool reports = false;
    // A height sheet (PhysicsWorld::createHeightSheet): what is under it passes through it.
    bool sheet = false;
};
using CompoundOwners = std::unordered_map<std::uintptr_t, CompoundOwner>;

// What does not move and is no compound: the ground under what stands on it as one.
class GroundBodyFilter final : public JPH::BodyFilter
{
public:
    explicit GroundBodyFilter(const CompoundOwners& compounds)
        : m_compounds(compounds)
    {
    }

    bool ShouldCollideLocked(const JPH::Body& body) const override
    {
        return body.IsStatic() && !body.IsSensor() && m_compounds.find(static_cast<std::uintptr_t>(body.GetUserData())) == m_compounds.end();
    }

private:
    const CompoundOwners& m_compounds;
};

// How many bodies the next world is made for (PhysicsWorld::setCapacity).
int g_worldCapacity = 4096;

struct QueryOwners
{
    const std::unordered_map<Collider*, JPH::BodyID>* bodies = nullptr;
    const std::unordered_map<CharacterController*, JPH::Ref<JPH::CharacterVirtual>>* characters = nullptr;
    const CompoundOwners* compounds = nullptr;
    std::uint32_t mask = 0;
    const Node* ignore = nullptr;
};

bool acceptQueryBody(const JPH::Body& body, const QueryOwners& owners, Node*& outNode)
{
    outNode = nullptr;
    if (body.GetUserData() == 0)
    {
        return false;
    }
    const auto user = static_cast<std::uintptr_t>(body.GetUserData());
    Node* node = nullptr;
    std::uint32_t layer = 0;
    if (owners.bodies)
    {
        auto* collider = reinterpret_cast<Collider*>(user);
        if (owners.bodies->find(collider) != owners.bodies->end())
        {
            node = collider->node();
            layer = collider->layer();
        }
    }
    if (!node && owners.characters)
    {
        auto* character = reinterpret_cast<CharacterController*>(user);
        if (owners.characters->find(character) != owners.characters->end())
        {
            node = character->node();
            layer = character->layer();
        }
    }
    if (!node && owners.compounds)
    {
        const auto compound = owners.compounds->find(user);
        if (compound != owners.compounds->end())
        {
            node = compound->second.owner;
            layer = compound->second.layer;
        }
    }
    if (!node || (layer & owners.mask) == 0)
    {
        return false;
    }
    if (owners.ignore)
    {
        for (const Node* cursor = node; cursor; cursor = cursor->parent())
        {
            if (cursor == owners.ignore)
            {
                return false;
            }
        }
    }
    outNode = node;
    return true;
}

std::uint64_t triggerPairKey(JPH::BodyID a, JPH::BodyID b)
{
    std::uint32_t ia = a.GetIndexAndSequenceNumber();
    std::uint32_t ib = b.GetIndexAndSequenceNumber();
    if (ia > ib)
    {
        std::swap(ia, ib);
    }
    return (static_cast<std::uint64_t>(ia) << 32) | ib;
}

class MaskedRayCollector final : public JPH::CastRayCollector
{
public:
    QueryOwners owners;
    JPH::RRayCast ray;
    bool hit = false;
    float fraction = 1.f;
    vector3 point;
    vector3 normal{0.f, 1.f, 0.f};
    Node* node = nullptr;
    std::uint32_t compound = 0;
    std::uint32_t part = 0;
    bool oneWay = false;

    void OnBody(const JPH::Body& body) override
    {
        m_accept = false;
        m_pendingNode = nullptr;
        m_pendingCompound = 0;
        m_pendingOneWay = false;
        if (!acceptQueryBody(body, owners, m_pendingNode))
        {
            return;
        }
        if (owners.bodies)
        {
            auto* collider = reinterpret_cast<Collider*>(static_cast<std::uintptr_t>(body.GetUserData()));
            m_pendingOneWay =
                owners.bodies->find(collider) != owners.bodies->end() && collider->oneWay() && !collider->isTrigger();
        }
        if (owners.compounds)
        {
            const auto found = owners.compounds->find(static_cast<std::uintptr_t>(body.GetUserData()));
            m_pendingCompound = found != owners.compounds->end() ? found->second.id : 0;
        }
        m_accept = true;
    }

    void AddHit(const JPH::RayCastResult& result) override
    {
        if (!m_accept || result.mFraction >= GetEarlyOutFraction())
        {
            return;
        }
        const JPH::RVec3 hitPoint = ray.GetPointOnRay(result.mFraction);
        vector3 hitNormal{0.f, 1.f, 0.f};
        if (const JPH::TransformedShape* shape = GetContext())
        {
            hitNormal = physics::fromJolt(shape->GetWorldSpaceSurfaceNormal(result.mSubShapeID2, hitPoint));
        }
        hit = true;
        fraction = result.mFraction;
        point = physics::fromJolt(hitPoint);
        normal = hitNormal;
        node = m_pendingNode;
        compound = m_pendingCompound;
        oneWay = m_pendingOneWay;
        part = 0;
        if (compound != 0)
        {
            // Each part of a compound carries its tag.
            if (const JPH::TransformedShape* shape = GetContext())
            {
                part = static_cast<std::uint32_t>(shape->mShape->GetSubShapeUserData(result.mSubShapeID2));
            }
        }
        UpdateEarlyOutFraction(result.mFraction);
    }

private:
    bool m_accept = false;
    Node* m_pendingNode = nullptr;
    std::uint32_t m_pendingCompound = 0;
    bool m_pendingOneWay = false;
};

void eachCollider(Node& node, const std::function<void(Collider&)>& visit)
{
    if (!node.active())
    {
        return;
    }
    for (const auto& object : node.objects())
    {
        if (Collider* collider = object ? object->asCollider() : nullptr)
        {
            visit(*collider);
        }
    }
    for (const auto& child : node.children())
    {
        if (child)
        {
            eachCollider(*child, visit);
        }
    }
}

void eachJoint(Node& node, const std::function<void(Joint&)>& visit)
{
    if (!node.active())
    {
        return;
    }
    for (const auto& object : node.objects())
    {
        if (Joint* joint = object ? object->asJoint() : nullptr)
        {
            visit(*joint);
        }
    }
    for (const auto& child : node.children())
    {
        if (child)
        {
            eachJoint(*child, visit);
        }
    }
}

void eachVehicle(Node& node, const std::function<void(Vehicle&)>& visit)
{
    if (!node.active())
    {
        return;
    }
    for (const auto& object : node.objects())
    {
        if (Vehicle* vehicle = object ? object->asVehicle() : nullptr)
        {
            visit(*vehicle);
        }
    }
    for (const auto& child : node.children())
    {
        if (child)
        {
            eachVehicle(*child, visit);
        }
    }
}

Collider* firstCollider(Node& node)
{
    for (const auto& object : node.objects())
    {
        if (Collider* collider = object ? object->asCollider() : nullptr)
        {
            return collider;
        }
    }
    return nullptr;
}

Node* findNodeNamed(Node& node, const std::string& name)
{
    if (node.name() == name)
    {
        return &node;
    }
    for (const auto& child : node.children())
    {
        if (Node* found = child ? findNodeNamed(*child, name) : nullptr)
        {
            return found;
        }
    }
    return nullptr;
}

// The node a joint names: names joined by '/' from the top of the tree `from` is in (the
// top's own name may lead), or a lone name, looked for anywhere under that top.
Node* findJointOther(Node& from, const std::string& path)
{
    Node* top = &from;
    while (top->parent())
    {
        top = top->parent();
    }
    Node* current = top;
    std::size_t begin = 0;
    bool first = true;
    bool walked = true;
    while (begin <= path.size() && walked)
    {
        std::size_t slash = path.find('/', begin);
        if (slash == std::string::npos)
        {
            slash = path.size();
        }
        const std::string name = path.substr(begin, slash - begin);
        begin = slash + 1;
        if (name.empty())
        {
            continue;
        }
        if (first && name == current->name())
        {
            first = false;
            continue;
        }
        first = false;
        Node* next = nullptr;
        for (const auto& child : current->children())
        {
            if (child && child->name() == name)
            {
                next = child.get();
                break;
            }
        }
        if (!next)
        {
            walked = false;
            break;
        }
        current = next;
    }
    if (walked && current != top)
    {
        return current;
    }
    if (path.find('/') == std::string::npos)
    {
        return findNodeNamed(*top, path);
    }
    return nullptr;
}

JPH::Vec3 worldPoint(const Matrix4& world, const vector3& p)
{
    return JPH::Vec3(
        world.m[0] * p.x + world.m[4] * p.y + world.m[8] * p.z + world.m[12],
        world.m[1] * p.x + world.m[5] * p.y + world.m[9] * p.z + world.m[13],
        world.m[2] * p.x + world.m[6] * p.y + world.m[10] * p.z + world.m[14]);
}

// A direction of the node in the world, of length 1. Y when the direction is zero.
JPH::Vec3 worldAxis(const Matrix4& world, const vector3& d)
{
    const JPH::Vec3 axis(
        world.m[0] * d.x + world.m[4] * d.y + world.m[8] * d.z,
        world.m[1] * d.x + world.m[5] * d.y + world.m[9] * d.z,
        world.m[2] * d.x + world.m[6] * d.y + world.m[10] * d.z);
    if (axis.LengthSq() > 1.0e-12f)
    {
        return axis.Normalized();
    }
    const JPH::Vec3 up(world.m[4], world.m[5], world.m[6]);
    return up.LengthSq() > 1.0e-12f ? up.Normalized() : JPH::Vec3::sAxisY();
}

constexpr float kDegToRad = 3.14159265358979f / 180.f;

void eachCharacter(Node& node, const std::function<void(CharacterController&)>& visit)
{
    if (!node.active())
    {
        return;
    }
    for (const auto& object : node.objects())
    {
        if (CharacterController* character = object ? object->asCharacterController() : nullptr)
        {
            visit(*character);
        }
    }
    for (const auto& child : node.children())
    {
        if (child)
        {
            eachCharacter(*child, visit);
        }
    }
}

void appendHeightFieldDebugLines(
    std::vector<DebugLine>& lines,
    const Collider& collider,
    const vector3& color,
    bool highlight)
{
    const int sampleCount = collider.heightFieldSampleCount();
    const auto& samples = collider.heightFieldSamples();
    if (sampleCount < 2
        || samples.size() < static_cast<std::size_t>(sampleCount) * static_cast<std::size_t>(sampleCount))
    {
        return;
    }
    const Node* node = collider.node();
    if (!node)
    {
        return;
    }

    const float spacing = collider.heightFieldSampleSpacing();
    float minY = samples[0];
    float maxY = samples[0];
    for (float h : samples)
    {
        minY = std::min(minY, h);
        maxY = std::max(maxY, h);
    }
    if (maxY - minY < 1.0e-4f)
    {
        maxY = minY + 1.0e-3f;
    }

    const Matrix4& world = node->worldMatrix();
    const auto transformPoint = [&world](float lx, float ly, float lz) -> vector3
    {
        return {
            world.m[0] * lx + world.m[4] * ly + world.m[8] * lz + world.m[12],
            world.m[1] * lx + world.m[5] * ly + world.m[9] * lz + world.m[13],
            world.m[2] * lx + world.m[6] * ly + world.m[10] * lz + world.m[14]};
    };
    const auto emit = [&lines, &color, highlight](const vector3& a, const vector3& b)
    {
        DebugLine line;
        line.a = a;
        line.b = b;
        line.color = color;
        line.highlight = highlight;
        lines.push_back(line);
    };

    // Required: world-space AABB from sample min/max Y + XZ extent (N-1)*spacing.
    const float extent = static_cast<float>(sampleCount - 1) * spacing;
    const vector3 corners[8] = {
        transformPoint(0.f, minY, 0.f),
        transformPoint(extent, minY, 0.f),
        transformPoint(extent, minY, extent),
        transformPoint(0.f, minY, extent),
        transformPoint(0.f, maxY, 0.f),
        transformPoint(extent, maxY, 0.f),
        transformPoint(extent, maxY, extent),
        transformPoint(0.f, maxY, extent)};
    static constexpr int kAabbEdges[12][2] = {
        {0, 1}, {1, 2}, {2, 3}, {3, 0},
        {4, 5}, {5, 6}, {6, 7}, {7, 4},
        {0, 4}, {1, 5}, {2, 6}, {3, 7}};
    for (const auto& edge : kAabbEdges)
    {
        emit(corners[edge[0]], corners[edge[1]]);
    }

    // Preferred: subsampled height grid (≤~64 segs/side, hard cap ~2k lines).
    constexpr int kMaxSegsPerSide = 64;
    constexpr int kMaxGridLines = 2000;
    int stride = std::max(1, (sampleCount - 1 + kMaxSegsPerSide - 1) / kMaxSegsPerSide);
    auto gridLineEstimate = [sampleCount](int s) -> int
    {
        const int segs = (sampleCount - 1 + s - 1) / s;
        return 2 * (segs + 1) * segs;
    };
    while (stride < sampleCount - 1 && gridLineEstimate(stride) > kMaxGridLines)
    {
        ++stride;
    }

    std::vector<int> indices;
    indices.reserve(static_cast<std::size_t>(kMaxSegsPerSide) + 2);
    for (int i = 0; i < sampleCount; i += stride)
    {
        indices.push_back(i);
    }
    if (indices.back() != sampleCount - 1)
    {
        indices.push_back(sampleCount - 1);
    }

    const auto sampleAt = [&samples, sampleCount](int x, int z) -> float
    {
        return samples[static_cast<std::size_t>(z) * static_cast<std::size_t>(sampleCount)
            + static_cast<std::size_t>(x)];
    };

    for (int z : indices)
    {
        for (std::size_t i = 0; i + 1 < indices.size(); ++i)
        {
            const int x0 = indices[i];
            const int x1 = indices[i + 1];
            emit(
                transformPoint(static_cast<float>(x0) * spacing, sampleAt(x0, z), static_cast<float>(z) * spacing),
                transformPoint(static_cast<float>(x1) * spacing, sampleAt(x1, z), static_cast<float>(z) * spacing));
        }
    }
    for (int x : indices)
    {
        for (std::size_t i = 0; i + 1 < indices.size(); ++i)
        {
            const int z0 = indices[i];
            const int z1 = indices[i + 1];
            emit(
                transformPoint(static_cast<float>(x) * spacing, sampleAt(x, z0), static_cast<float>(z0) * spacing),
                transformPoint(static_cast<float>(x) * spacing, sampleAt(x, z1), static_cast<float>(z1) * spacing));
        }
    }
}

struct MeshShapeBuild
{
    JPH::RefConst<JPH::Shape> shape;
    std::string error;
};

// One mesh as a shape. large: the limits of a mesh the scene makes (Collider::collisionMeshLarge).
MeshShapeBuild cookCollisionMesh(const Mesh* mesh, bool large)
{
    MeshShapeBuild built;
    if (!mesh || mesh->vertexCount() == 0 || mesh->indexCount() < 3 || (mesh->indexCount() % 3) != 0)
    {
        built.error = "needs a triangle mesh";
        return built;
    }
    const std::uint32_t vertexCount = mesh->vertexCount();
    const std::uint32_t indexCount = mesh->indexCount();
    const std::uint32_t triangles = indexCount / 3;
    // A mesh the scene makes of a tile map's solid tiles is as large as the map calls for.
    const std::uint32_t mostVertices = large ? Collider::kLargeMeshVertices : 200000u;
    const std::uint32_t mostTriangles = large ? Collider::kLargeMeshTriangles : 100000u;
    if (vertexCount > mostVertices || triangles > mostTriangles)
    {
        built.error = large ? "exceeds 2000000 triangles or 1500000 vertices" : "exceeds 100000 triangles or 200000 vertices";
        return built;
    }
    const std::uint32_t* indices = mesh->indices();
    const Vertex* source = mesh->vertices();
    if (!indices || !source)
    {
        built.error = "needs a triangle mesh";
        return built;
    }
    for (std::uint32_t i = 0; i < indexCount; ++i)
    {
        if (indices[i] >= vertexCount)
        {
            built.error = "has an index past the vertex list";
            return built;
        }
    }

    JPH::VertexList vertices;
    vertices.resize(vertexCount);
    for (std::uint32_t i = 0; i < vertexCount; ++i)
    {
        const vector3& position = source[i].position;
        vertices[i] = JPH::Float3(position.x, position.y, position.z);
    }
    JPH::IndexedTriangleList tris;
    tris.reserve(triangles);
    for (std::uint32_t i = 0; i < indexCount; i += 3)
    {
        tris.emplace_back(indices[i], indices[i + 1], indices[i + 2], 0);
    }
    JPH::MeshShapeSettings settings(std::move(vertices), std::move(tris));
    const JPH::ShapeSettings::ShapeResult result = settings.Create();
    if (result.HasError())
    {
        built.error = std::string("mesh cook failed: ") + result.GetError().c_str();
        return built;
    }
    built.shape = result.Get();
    return built;
}

MeshShapeBuild makeCollisionMesh(const Collider& collider)
{
    return cookCollisionMesh(collider.collisionMesh(), collider.collisionMeshLarge());
}

} // namespace

struct PhysicsWorld::Impl final : public JPH::ContactListener, public JPH::CharacterContactListener
{
    Impl()
    {
        // Pairs and contacts in the measure they had with 4096 bodies.
        const JPH::uint bodies = static_cast<JPH::uint>(std::clamp(g_worldCapacity, 1024, 65536));
        m_system.Init(bodies, 0, bodies * 16, bodies * 4, m_broadPhase, m_objectVsBroadPhase, m_objectPair);
        m_system.SetGravity(JPH::Vec3(m_gravity.x, m_gravity.y, m_gravity.z));
        m_system.SetContactListener(this);
    }

    ~Impl() override
    {
        m_system.SetContactListener(nullptr);
    }

    // The shape of a collider whose mesh is in pieces (Collider::setCollisionMeshParts): a
    // shape for each piece that has triangles, all of them together. A piece that is as it
    // was the last time keeps the shape made of it then, so one changed tile of a large map
    // cooks one piece. No shape and no error when no piece has a triangle.
    MeshShapeBuild makeCollisionParts(const Collider& collider)
    {
        MeshShapeBuild built;
        // What was made of the pieces the last time: the collider's own list, or the one a
        // rebind carries over. Whichever it is, it is spent here: what is kept from now on
        // is of the pieces the collider has now, however this ends.
        std::vector<MeshPartShape> kept = std::move(m_meshPartShapes[&collider]);
        if (kept.empty() && m_carriedPartsOf == &collider)
        {
            kept = std::move(m_carriedParts);
        }
        std::vector<MeshPartShape>& next = m_meshPartShapes[&collider];
        next.clear();
        next.reserve(collider.collisionMeshParts().size());
        JPH::StaticCompoundShapeSettings together;
        JPH::RefConst<JPH::Shape> only;
        int pieces = 0;
        for (const Mesh* mesh : collider.collisionMeshParts())
        {
            MeshPartShape piece;
            piece.mesh = mesh;
            piece.version = mesh ? mesh->contentVersion() : 0u;
            if (mesh && mesh->indexCount() >= 3)
            {
                for (const MeshPartShape& old : kept)
                {
                    if (old.mesh == mesh && old.version == piece.version && old.shape)
                    {
                        piece.shape = old.shape;
                        break;
                    }
                }
                if (!piece.shape)
                {
                    const MeshShapeBuild cooked = cookCollisionMesh(mesh, collider.collisionMeshLarge());
                    if (!cooked.shape)
                    {
                        built.error = cooked.error;
                        return built;
                    }
                    piece.shape = cooked.shape;
                    ++m_meshPiecesCooked;
                }
                together.AddShape(JPH::Vec3::sZero(), JPH::Quat::sIdentity(), piece.shape);
                only = piece.shape;
                ++pieces;
            }
            next.push_back(std::move(piece));
        }
        if (pieces == 0)
        {
            return built;
        }
        if (pieces == 1)
        {
            built.shape = only;
            return built;
        }
        const JPH::ShapeSettings::ShapeResult result = together.Create();
        if (result.HasError())
        {
            built.error = std::string("the pieces could not be put together: ") + result.GetError().c_str();
            return built;
        }
        built.shape = result.Get();
        return built;
    }

    void destroyBody(Collider& collider)
    {
        dropRenderPose(collider.node());
        m_parked.erase(&collider);
        const auto found = m_bodies.find(&collider);
        if (found == m_bodies.end())
        {
            m_built.erase(&collider);
            return;
        }
        dropJointsOf(found->second);
        dropVehiclesOf(found->second);
        scrubTriggers(found->second);
        JPH::BodyInterface& bodies = m_system.GetBodyInterfaceNoLock();
        bodies.RemoveBody(found->second);
        bodies.DestroyBody(found->second);
        m_bodies.erase(found);
        m_built.erase(&collider);
    }

    bool createBody(Collider& collider)
    {
        Node* node = collider.node();
        if (!node)
        {
            logError("Collider '%s': no node", colliderName(collider));
            return false;
        }

        const WorldPose pose = decomposeWorld(node->worldMatrix());
        if (!pose.valid)
        {
            if (m_scaleErrors.insert(&collider).second)
            {
                logError("Collider '%s': non-positive scale", colliderName(collider));
            }
            return false;
        }
        m_scaleErrors.erase(&collider);

        const vector3 scale = shapeScale(collider, pose.scale, m_nonUniformLogged);
        JPH::RefConst<JPH::Shape> shape;
        if (collider.shape() == ColliderShape::HeightField)
        {
            const int sampleCount = collider.heightFieldSampleCount();
            if (sampleCount < 4 || collider.heightFieldSamples().size() < static_cast<std::size_t>(sampleCount) * static_cast<std::size_t>(sampleCount))
            {
                logError("Collider '%s': HeightField needs at least 4x4 samples", colliderName(collider));
                return false;
            }
            constexpr int kBlockSize = 2;
            const int paddedCount = ((sampleCount + kBlockSize - 1) / kBlockSize) * kBlockSize;
            std::vector<float> padded(static_cast<std::size_t>(paddedCount) * static_cast<std::size_t>(paddedCount), 0.f);
            const auto& src = collider.heightFieldSamples();
            // Edge pad (when sampleCount is not a multiple of block size) must not add a
            // collision strip past the authored mesh — use Jolt's no-collision sentinel.
            for (int z = 0; z < paddedCount; ++z)
            {
                for (int x = 0; x < paddedCount; ++x)
                {
                    const std::size_t dst = static_cast<std::size_t>(z) * static_cast<std::size_t>(paddedCount) + static_cast<std::size_t>(x);
                    if (x >= sampleCount || z >= sampleCount)
                    {
                        padded[dst] = JPH::HeightFieldShapeConstants::cNoCollisionValue;
                    }
                    else
                    {
                        padded[dst] = src[static_cast<std::size_t>(z) * static_cast<std::size_t>(sampleCount) + static_cast<std::size_t>(x)];
                    }
                }
            }
            const float spacing = collider.heightFieldSampleSpacing();
            JPH::HeightFieldShapeSettings hfSettings(
                padded.data(),
                JPH::Vec3::sZero(),
                JPH::Vec3(spacing * scale.x, scale.y, spacing * scale.z),
                static_cast<JPH::uint32>(paddedCount));
            hfSettings.mBlockSize = kBlockSize;
            hfSettings.mBitsPerSample = 16;
            const JPH::ShapeSettings::ShapeResult result = hfSettings.Create();
            if (result.HasError())
            {
                logError("Collider '%s': HeightField create failed: %s", colliderName(collider), result.GetError().c_str());
                return false;
            }
            shape = result.Get();
        }
        else
        {
            JPH::RefConst<JPH::Shape> inner;
            if (collider.shape() == ColliderShape::Mesh)
            {
                const bool inPieces = !collider.collisionMeshParts().empty();
                const MeshShapeBuild cooked = inPieces ? makeCollisionParts(collider) : makeCollisionMesh(collider);
                if (!inPieces)
                {
                    m_meshPartShapes.erase(&collider);
                }
                if (!cooked.shape)
                {
                    // A mesh made as the game runs (it has no id: a tile map's solid tiles)
                    // may have nothing in it, and that is no mistake: there is no body.
                    const bool madeEmpty =
                        collider.collisionMeshId().empty() &&
                        (inPieces ? cooked.error.empty() : (collider.collisionMesh() && collider.collisionMesh()->indexCount() == 0));
                    if (!madeEmpty && m_meshErrors.insert(&collider).second)
                    {
                        logError("Collider '%s': %s", colliderName(collider), cooked.error.c_str());
                    }
                    return false;
                }
                m_meshErrors.erase(&collider);
                inner = cooked.shape;
            }
            else if (collider.shape() == ColliderShape::Sphere)
            {
                inner = new JPH::SphereShape(collider.radius());
            }
            else if (collider.shape() == ColliderShape::Capsule)
            {
                float halfCylinder = collider.height() * 0.5f - collider.radius();
                if (halfCylinder < kCapsuleMinHalfCylinder)
                {
                    logError("Collider '%s': capsule height is shorter than the hemispheres", colliderName(collider));
                    halfCylinder = kCapsuleMinHalfCylinder;
                }
                inner = new JPH::CapsuleShape(halfCylinder, collider.radius());
            }
            else
            {
                inner = new JPH::BoxShape(physics::toJolt(collider.halfExtents()), 0.f);
            }
            shape = new JPH::ScaledShape(inner, physics::toJolt(scale));
        }
        const bool forceStatic = collider.shape() == ColliderShape::HeightField
            || collider.shape() == ColliderShape::Mesh;
        const JPH::EMotionType motion = forceStatic
            ? JPH::EMotionType::Static
            : toJoltMotion(collider.motionType());
        m_broadPhase.setMotionMoving(motion != JPH::EMotionType::Static);

        const BodyPose bodyPose = colliderBodyPose(collider, pose);
        JPH::BodyCreationSettings settings(
            shape.GetPtr(),
            physics::toJoltR(bodyPose.translation),
            physics::toJolt(bodyPose.rotation),
            motion,
            physics::objectLayerFromMask(collider.layer()));
        settings.mIsSensor = collider.isTrigger();
        settings.mFriction = collider.friction();
        settings.mRestitution = collider.restitution();
        settings.mLinearDamping = std::max(0.f, collider.linearDamping());
        settings.mAngularDamping = std::max(0.f, collider.angularDamping());
        settings.mUserData = reinterpret_cast<JPH::uint64>(&collider);
        if (motion != JPH::EMotionType::Static && collider.hasMassOverride())
        {
            settings.mOverrideMassProperties = JPH::EOverrideMassProperties::CalculateInertia;
            settings.mMassPropertiesOverride.mMass = collider.massOverride();
        }
        if (motion == JPH::EMotionType::Dynamic && collider.ccd())
        {
            settings.mMotionQuality = JPH::EMotionQuality::LinearCast;
        }
        if (motion == JPH::EMotionType::Dynamic)
        {
            // Jolt locks these in world space. Planar is Plane2D: X, Y, and spin around Z.
            JPH::EAllowedDOFs allowed = collider.planar()
                ? JPH::EAllowedDOFs::Plane2D
                : (JPH::EAllowedDOFs::TranslationX | JPH::EAllowedDOFs::TranslationY |
                   JPH::EAllowedDOFs::TranslationZ | JPH::EAllowedDOFs::RotationX |
                   JPH::EAllowedDOFs::RotationY | JPH::EAllowedDOFs::RotationZ);
            if (!collider.planar())
            {
                if (collider.lockRotation(0))
                {
                    allowed = allowed & ~JPH::EAllowedDOFs::RotationX;
                }
                if (collider.lockRotation(1))
                {
                    allowed = allowed & ~JPH::EAllowedDOFs::RotationY;
                }
            }
            if (collider.lockRotation(2))
            {
                allowed = allowed & ~JPH::EAllowedDOFs::RotationZ;
            }
            settings.mAllowedDOFs = allowed;
        }

        JPH::BodyInterface& bodies = m_system.GetBodyInterfaceNoLock();
        JPH::Body* body = bodies.CreateBody(settings);
        if (!body)
        {
            logError("Collider '%s': physics world is full", colliderName(collider));
            return false;
        }
        const JPH::EActivation activation = motion == JPH::EMotionType::Static
            ? JPH::EActivation::DontActivate
            : JPH::EActivation::Activate;
        bodies.AddBody(body->GetID(), activation);

        BuiltBody built;
        built.shape = collider.shape();
        built.halfExtents = collider.halfExtents();
        built.radius = collider.radius();
        built.height = collider.height();
        built.hfSampleCount = collider.heightFieldSampleCount();
        built.hfSampleSpacing = collider.heightFieldSampleSpacing();
        built.hfVersion = collider.heightFieldVersion();
        built.motion = collider.motionType();
        built.trigger = collider.isTrigger();
        built.layer = collider.layer();
        built.friction = collider.friction();
        built.restitution = collider.restitution();
        built.scale = scale;
        built.meshId = collider.collisionMeshId();
        built.mesh = collider.collisionMesh();
        built.meshVersion = collider.collisionMesh() ? collider.collisionMesh()->contentVersion() : 0;
        built.meshPartsKey = meshPartsKey(collider);
        built.massOverride = collider.hasMassOverride();
        built.mass = collider.massOverride();
        built.ccd = collider.ccd();
        built.lockRotationX = collider.lockRotation(0);
        built.lockRotationY = collider.lockRotation(1);
        built.lockRotationZ = collider.lockRotation(2);
        built.planar = collider.planar();
        m_bodies[&collider] = body->GetID();
        m_built[&collider] = built;
        m_broadPhaseDirty = true;
        return true;
    }

    void suspendBody(Collider& collider)
    {
        dropRenderPose(collider.node());
        const auto found = m_bodies.find(&collider);
        if (found == m_bodies.end() || m_parked.count(&collider) != 0)
        {
            return;
        }
        dropJointsOf(found->second);
        dropVehiclesOf(found->second);
        scrubTriggers(found->second);
        JPH::BodyInterface& bodies = m_system.GetBodyInterfaceNoLock();
        if (collider.motionType() != MotionType::Static)
        {
            bodies.SetLinearVelocity(found->second, JPH::Vec3::sZero());
            bodies.SetAngularVelocity(found->second, JPH::Vec3::sZero());
        }
        bodies.RemoveBody(found->second);
        m_parked.insert(&collider);
        m_broadPhaseDirty = true;
    }

    void resumeBody(Collider& collider)
    {
        const auto found = m_bodies.find(&collider);
        if (found == m_bodies.end())
        {
            createBody(collider);
            return;
        }
        if (m_parked.count(&collider) == 0)
        {
            return;
        }
        Node* node = collider.node();
        const WorldPose pose = node ? decomposeWorld(node->worldMatrix()) : WorldPose{};
        const vector3 scale = pose.valid ? shapeScale(collider, pose.scale, m_nonUniformLogged) : vector3{1.f, 1.f, 1.f};
        const auto built = m_built.find(&collider);
        if (!pose.valid || built == m_built.end() || shapeDiffers(built->second, collider, scale))
        {
            destroyBody(collider);
            createBody(collider);
            return;
        }
        const BodyPose bodyPose = colliderBodyPose(collider, pose);
        JPH::BodyInterface& bodies = m_system.GetBodyInterfaceNoLock();
        const bool moving = collider.motionType() != MotionType::Static;
        if (moving)
        {
            bodies.SetLinearVelocity(found->second, JPH::Vec3::sZero());
            bodies.SetAngularVelocity(found->second, JPH::Vec3::sZero());
        }
        const JPH::EActivation activation = moving ? JPH::EActivation::Activate : JPH::EActivation::DontActivate;
        bodies.SetPositionAndRotation(
            found->second,
            physics::toJoltR(bodyPose.translation),
            physics::toJolt(bodyPose.rotation),
            activation);
        if (!bodies.IsAdded(found->second))
        {
            bodies.AddBody(found->second, activation);
        }
        m_parked.erase(&collider);
        m_broadPhaseDirty = true;
    }

    void syncBody(Collider& collider, bool simulate)
    {
        if (m_parked.count(&collider) != 0)
        {
            return;
        }
        const auto found = m_bodies.find(&collider);
        if (found == m_bodies.end() || !collider.node())
        {
            return;
        }
        // Every Collider setter rebuilds its body at once. Between frames only the node pose
        // (scale included) and the collision mesh content can drift: skip when neither did.
        const std::uint64_t revision = collider.node()->worldRevision();
        const std::uint32_t meshVersion =
            collider.collisionMesh() ? collider.collisionMesh()->contentVersion() : 0u;
        const std::uint64_t partsKey = meshPartsKey(collider);
        {
            const auto synced = m_built.find(&collider);
            if (synced != m_built.end() && synced->second.syncedRevision == revision &&
                synced->second.syncedMeshVersion == meshVersion && synced->second.syncedMeshPartsKey == partsKey)
            {
                return;
            }
        }
        const WorldPose pose = decomposeWorld(collider.node()->worldMatrix());
        if (!pose.valid)
        {
            if (m_scaleErrors.insert(&collider).second)
            {
                logError("Collider '%s': non-positive scale", colliderName(collider));
            }
            destroyBody(collider);
            return;
        }

        const vector3 scale = shapeScale(collider, pose.scale, m_nonUniformLogged);
        const auto built = m_built.find(&collider);
        if (built == m_built.end() || shapeDiffers(built->second, collider, scale))
        {
            // Rebuilding the shape keeps a dynamic body's velocity.
            JPH::Vec3 keptLinear = JPH::Vec3::sZero();
            JPH::Vec3 keptAngular = JPH::Vec3::sZero();
            const bool keepVelocity = collider.motionType() == MotionType::Dynamic;
            if (keepVelocity)
            {
                JPH::BodyInterface& bodies = m_system.GetBodyInterfaceNoLock();
                keptLinear = bodies.GetLinearVelocity(found->second);
                keptAngular = bodies.GetAngularVelocity(found->second);
            }
            destroyBody(collider);
            if (createBody(collider) && keepVelocity)
            {
                const auto rebuilt = m_bodies.find(&collider);
                if (rebuilt != m_bodies.end())
                {
                    JPH::BodyInterface& bodies = m_system.GetBodyInterfaceNoLock();
                    bodies.SetLinearVelocity(rebuilt->second, keptLinear);
                    bodies.SetAngularVelocity(rebuilt->second, keptAngular);
                    bodies.ActivateBody(rebuilt->second);
                }
            }
            return;
        }

        const BodyPose bodyPose = colliderBodyPose(collider, pose);
        JPH::BodyInterface& bodies = m_system.GetBodyInterfaceNoLock();
        const bool moving = collider.motionType() != MotionType::Static;
        if (simulate && collider.motionType() == MotionType::Dynamic)
        {
            const JPH::RVec3 bodyPos = bodies.GetPosition(found->second);
            const JPH::Quat bodyRot = bodies.GetRotation(found->second);
            if (!poseDiffers(bodyPos, bodyRot, bodyPose.translation, bodyPose.rotation))
            {
                built->second.syncedRevision = revision;
                built->second.syncedMeshVersion = meshVersion;
                built->second.syncedMeshPartsKey = partsKey;
                return;
            }
        }
        const JPH::EActivation activation = moving
            ? JPH::EActivation::Activate
            : JPH::EActivation::DontActivate;
        bodies.SetPositionAndRotation(
            found->second,
            physics::toJoltR(bodyPose.translation),
            physics::toJolt(bodyPose.rotation),
            activation);
        built->second.syncedRevision = revision;
        built->second.syncedMeshVersion = meshVersion;
        built->second.syncedMeshPartsKey = partsKey;
    }

    void writeBackDynamic()
    {
        JPH::BodyInterface& bodies = m_system.GetBodyInterfaceNoLock();
        for (const auto& entry : m_bodies)
        {
            Collider* collider = entry.first;
            if (!collider || m_parked.count(collider) != 0 || collider->motionType() != MotionType::Dynamic)
            {
                continue;
            }
            Node* node = collider->node();
            if (!node)
            {
                continue;
            }
            const vector3 bodyPos = physics::fromJolt(bodies.GetPosition(entry.second));
            const quaternion bodyRot = physics::fromJolt(bodies.GetRotation(entry.second));
            const WorldPose nodeNow = decomposeWorld(node->worldMatrix());
            const vector3 nodeScale = nodeNow.valid ? nodeNow.scale : vector3{1.f, 1.f, 1.f};
            vector3 nodePos;
            quaternion nodeRot;
            nodePoseFromBody(*collider, bodyPos, bodyRot, nodeScale, nodePos, nodeRot);
            applyWorldPose(*node, nodePos, nodeRot);
        }
    }

    bool dynamicNodeWorld(const Collider& collider, JPH::BodyInterface& bodies, JPH::BodyID id,
        vector3& pos, quaternion& rot) const
    {
        const Node* node = collider.node();
        if (!node)
        {
            return false;
        }
        const WorldPose world = decomposeWorld(node->worldMatrix());
        if (!world.valid)
        {
            return false;
        }
        nodePoseFromBody(
            collider,
            physics::fromJolt(bodies.GetPosition(id)),
            physics::fromJolt(bodies.GetRotation(id)),
            world.scale,
            pos,
            rot);
        return true;
    }

    bool nodeStillInterpolated(const Node& node) const
    {
        for (const auto& object : node.objects())
        {
            if (!object)
            {
                continue;
            }
            if (const Collider* collider = object->asCollider())
            {
                if (collider->motionType() == MotionType::Dynamic && m_bodies.count(const_cast<Collider*>(collider)) != 0 &&
                    m_parked.count(const_cast<Collider*>(collider)) == 0)
                {
                    return true;
                }
            }
            if (const CharacterController* character = object->asCharacterController())
            {
                if (m_characters.count(const_cast<CharacterController*>(character)) != 0 &&
                    m_parkedCharacters.count(const_cast<CharacterController*>(character)) == 0)
                {
                    return true;
                }
            }
        }
        return false;
    }

    void dropRenderPose(Node* node)
    {
        if (!node)
        {
            return;
        }
        const auto found = m_renderPoses.find(node);
        if (found == m_renderPoses.end())
        {
            return;
        }
        const RenderPose& pose = found->second;
        if (pose.published && !positionsDiffer(node->position(), pose.publishedLocal) &&
            !orientationsDiffer(node->rotation(), pose.publishedLocalRot))
        {
            node->setPosition(pose.authoritativeLocal);
            node->setRotation(pose.authoritativeLocalRot);
        }
        m_renderPoses.erase(found);
    }

    void reconcileRenderPoses()
    {
        for (auto& entry : m_renderPoses)
        {
            Node* node = entry.first;
            RenderPose& pose = entry.second;
            if (!node || !pose.paired || !nodeStillInterpolated(*node))
            {
                continue;
            }
            if (!positionsDiffer(node->position(), pose.currentLocal) &&
                !orientationsDiffer(node->rotation(), pose.currentLocalRot))
            {
                continue;
            }
            const WorldPose world = decomposeWorld(node->worldMatrix());
            if (!world.valid)
            {
                continue;
            }
            assignRenderPair(pose, *node, world.translation, world.rotation);
        }
    }

    void sampleRenderPoses(bool previous)
    {
        JPH::BodyInterface& bodies = m_system.GetBodyInterfaceNoLock();
        for (const auto& entry : m_bodies)
        {
            Collider* collider = entry.first;
            if (!collider || m_parked.count(collider) != 0 || collider->motionType() != MotionType::Dynamic)
            {
                continue;
            }
            Node* node = collider->node();
            vector3 pos;
            quaternion rot;
            if (!node || !dynamicNodeWorld(*collider, bodies, entry.second, pos, rot))
            {
                continue;
            }
            RenderPose& pose = m_renderPoses[node];
            if (previous)
            {
                pose.previousWorld = pos;
                pose.previousWorldRot = rot;
                if (!pose.paired)
                {
                    pose.currentWorld = pos;
                    pose.currentWorldRot = rot;
                    pose.currentLocal = node->position();
                    pose.currentLocalRot = node->rotation();
                    pose.paired = true;
                }
            }
            else
            {
                pose.currentWorld = pos;
                pose.currentWorldRot = rot;
                pose.currentLocal = node->position();
                pose.currentLocalRot = node->rotation();
                pose.paired = true;
            }
        }
        for (const auto& entry : m_characters)
        {
            CharacterController* character = entry.first;
            JPH::CharacterVirtual* cv = entry.second.GetPtr();
            if (!character || !cv || m_parkedCharacters.count(character) != 0)
            {
                continue;
            }
            Node* node = character->node();
            if (!node)
            {
                continue;
            }
            const vector3 pos = physics::fromJolt(cv->GetPosition());
            const quaternion rot = physics::fromJolt(cv->GetRotation());
            RenderPose& pose = m_renderPoses[node];
            if (previous)
            {
                pose.previousWorld = pos;
                pose.previousWorldRot = rot;
                if (!pose.paired)
                {
                    pose.currentWorld = pos;
                    pose.currentWorldRot = rot;
                    pose.currentLocal = node->position();
                    pose.currentLocalRot = node->rotation();
                    pose.paired = true;
                }
            }
            else
            {
                pose.currentWorld = pos;
                pose.currentWorldRot = rot;
                pose.currentLocal = node->position();
                pose.currentLocalRot = node->rotation();
                pose.paired = true;
            }
        }
    }

    void publishRenderPoses()
    {
        if (!m_interpolationLive)
        {
            return;
        }
        const float stepDt = 1.f / 60.f;
        float alpha = m_stepRemainder / stepDt;
        if (alpha < 0.f)
        {
            alpha = 0.f;
        }
        else if (alpha > 1.f)
        {
            alpha = 1.f;
        }
        std::vector<Node*> stale;
        for (auto& entry : m_renderPoses)
        {
            Node* node = entry.first;
            RenderPose& pose = entry.second;
            if (!node || !pose.paired || !nodeStillInterpolated(*node))
            {
                stale.push_back(node);
                continue;
            }
            const vector3 visualPos = pose.previousWorld + (pose.currentWorld - pose.previousWorld) * alpha;
            const quaternion visualRot = slerpShort(pose.previousWorldRot, pose.currentWorldRot, alpha);
            if (!pose.published)
            {
                pose.authoritativeLocal = node->position();
                pose.authoritativeLocalRot = node->rotation();
            }
            applyWorldPose(*node, visualPos, visualRot);
            pose.publishedLocal = node->position();
            pose.publishedLocalRot = node->rotation();
            pose.published = true;
        }
        for (Node* node : stale)
        {
            dropRenderPose(node);
        }
    }

    void restoreRenderPoses()
    {
        for (auto& entry : m_renderPoses)
        {
            Node* node = entry.first;
            RenderPose& pose = entry.second;
            if (!node || !pose.published)
            {
                continue;
            }
            if (!positionsDiffer(node->position(), pose.publishedLocal) &&
                !orientationsDiffer(node->rotation(), pose.publishedLocalRot))
            {
                node->setPosition(pose.authoritativeLocal);
                node->setRotation(pose.authoritativeLocalRot);
            }
            else
            {
                pose.paired = false;
            }
            pose.published = false;
        }
    }

    void collapseRenderClock()
    {
        for (auto& entry : m_renderPoses)
        {
            RenderPose& pose = entry.second;
            pose.previousWorld = pose.currentWorld;
            pose.previousWorldRot = pose.currentWorldRot;
        }
    }

    void pushCharactersFromNodes()
    {
        m_characterWroteBack.clear();
        for (const auto& entry : m_characters)
        {
            CharacterController* character = entry.first;
            JPH::CharacterVirtual* cv = entry.second.GetPtr();
            if (!character || !cv || !character->node() || m_parkedCharacters.count(character) != 0)
            {
                continue;
            }
            const WorldPose pose = decomposeWorld(character->node()->worldMatrix());
            if (!pose.valid)
            {
                continue;
            }
            cv->SetPosition(physics::toJoltR(pose.translation));
            cv->SetRotation(physics::toJolt(pose.rotation));
        }
    }

    void refreshCharacters()
    {
        SensorSkipBodyFilter sensors;
        JPH::ShapeFilter shapes;
        for (const auto& entry : m_characters)
        {
            CharacterController* character = entry.first;
            JPH::CharacterVirtual* cv = entry.second.GetPtr();
            if (!character || !cv || m_parkedCharacters.count(character) != 0)
            {
                continue;
            }
            const JPH::ObjectLayer layer = physics::objectLayerFromMask(character->layer());
            cv->RefreshContacts(
                m_system.GetDefaultBroadPhaseLayerFilter(layer),
                m_system.GetDefaultLayerFilter(layer),
                sensors,
                shapes,
                m_tempAllocator);
        }
    }

    void tickCharacters(float dt)
    {
        const JPH::Vec3 gravity = physics::toJolt(m_gravity);
        JPH::CharacterVirtual::ExtendedUpdateSettings updateSettings;
        updateSettings.mStickToFloorStepDown = JPH::Vec3(0.f, -0.5f, 0.f);
        updateSettings.mWalkStairsStepUp = JPH::Vec3(0.f, 0.4f, 0.f);
        SensorSkipBodyFilter sensors;
        JPH::ShapeFilter shapes;
        for (const auto& entry : m_characters)
        {
            CharacterController* character = entry.first;
            JPH::CharacterVirtual* cv = entry.second.GetPtr();
            Node* node = character ? character->node() : nullptr;
            if (!character || !cv || !node || m_parkedCharacters.count(character) != 0)
            {
                continue;
            }

            const bool wroteBack = m_characterWroteBack.erase(character) > 0;
            const WorldPose pose = decomposeWorld(node->worldMatrix());
            if (!wroteBack && pose.valid &&
                poseDiffers(cv->GetPosition(), cv->GetRotation(), pose.translation, pose.rotation))
            {
                cv->SetPosition(physics::toJoltR(pose.translation));
                cv->SetRotation(physics::toJolt(pose.rotation));
            }

            JPH::Vec3 desired = physics::toJolt(character->desiredVelocity());
            const float planeZ = pose.valid ? pose.translation.z : physics::fromJolt(cv->GetPosition()).z;
            if (character->planar())
            {
                float y = cv->GetLinearVelocity().GetY();
                if (cv->GetGroundState() == JPH::CharacterVirtual::EGroundState::OnGround)
                {
                    y = cv->GetGroundVelocity().GetY();
                }
                if (desired.GetY() > 0.f)
                {
                    y = desired.GetY();
                }
                cv->SetLinearVelocity(JPH::Vec3(desired.GetX(), y, 0.f) + JPH::Vec3(0.f, gravity.GetY(), 0.f) * dt);
            }
            else
            {
                // A wish to go up is a jump: the character takes that speed upward, from the
                // floor or in the air, as a planar one does. Any other vertical wish is not
                // read: falling is gravity's, and the floor's.
                const float rise = desired.GetY();
                desired.SetY(0.f);
                if (rise > 0.f)
                {
                    cv->SetLinearVelocity(JPH::Vec3(desired.GetX(), rise, desired.GetZ()) + gravity * dt);
                }
                else if (cv->GetGroundState() == JPH::CharacterVirtual::EGroundState::OnGround)
                {
                    cv->SetLinearVelocity(cv->GetGroundVelocity() + desired + gravity * dt);
                }
                else
                {
                    const JPH::Vec3 current = cv->GetLinearVelocity();
                    cv->SetLinearVelocity(JPH::Vec3(desired.GetX(), current.GetY(), desired.GetZ()) + gravity * dt);
                }
            }

            const JPH::ObjectLayer layer = physics::objectLayerFromMask(character->layer());
            cv->ExtendedUpdate(
                dt,
                gravity,
                updateSettings,
                m_system.GetDefaultBroadPhaseLayerFilter(layer),
                m_system.GetDefaultLayerFilter(layer),
                sensors,
                shapes,
                m_tempAllocator);

            if (character->planar())
            {
                JPH::RVec3 stayed = cv->GetPosition();
                stayed.SetZ(planeZ);
                cv->SetPosition(stayed);
                JPH::Vec3 velocity = cv->GetLinearVelocity();
                velocity.SetZ(0.f);
                cv->SetLinearVelocity(velocity);
            }
            applyWorldPose(*node, physics::fromJolt(cv->GetPosition()), physics::fromJolt(cv->GetRotation()));
            character->m_onGround = cv->GetGroundState() == JPH::CharacterVirtual::EGroundState::OnGround;
            character->m_simVelocity = physics::fromJolt(cv->GetLinearVelocity());
            character->m_groundNormal = physics::fromJolt(cv->GetGroundNormal());
            m_characterWroteBack.insert(character);
            collectTriggerNodes(node, character->m_triggerOverlaps);
        }
    }

    void suspendCharacter(CharacterController& character)
    {
        dropRenderPose(character.node());
        const auto found = m_characters.find(&character);
        if (found == m_characters.end() || !found->second || m_parkedCharacters.count(&character) != 0)
        {
            return;
        }
        JPH::CharacterVirtual* cv = found->second.GetPtr();
        cv->SetLinearVelocity(JPH::Vec3::sZero());
        const JPH::BodyID inner = cv->GetInnerBodyID();
        if (!inner.IsInvalid())
        {
            scrubTriggers(inner);
            m_system.GetBodyInterfaceNoLock().RemoveBody(inner);
        }
        m_parkedCharacters.insert(&character);
        m_characterWroteBack.erase(&character);
        character.m_triggerOverlaps.clear();
        m_broadPhaseDirty = true;
    }

    void resumeCharacter(CharacterController& character)
    {
        const auto found = m_characters.find(&character);
        if (found == m_characters.end() || !found->second)
        {
            m_parkedCharacters.erase(&character);
            createCharacter(character);
            return;
        }
        if (m_parkedCharacters.count(&character) == 0)
        {
            return;
        }
        JPH::CharacterVirtual* cv = found->second.GetPtr();
        if (Node* node = character.node())
        {
            const WorldPose pose = decomposeWorld(node->worldMatrix());
            if (pose.valid)
            {
                cv->SetPosition(physics::toJoltR(pose.translation));
                cv->SetRotation(physics::toJolt(pose.rotation));
            }
        }
        cv->SetLinearVelocity(JPH::Vec3::sZero());
        const JPH::BodyID inner = cv->GetInnerBodyID();
        JPH::BodyInterface& bodies = m_system.GetBodyInterfaceNoLock();
        if (!inner.IsInvalid() && !bodies.IsAdded(inner))
        {
            bodies.AddBody(inner, JPH::EActivation::Activate);
        }
        m_parkedCharacters.erase(&character);
        m_broadPhaseDirty = true;
    }

    bool createCharacter(CharacterController& character)
    {
        Node* node = character.node();
        if (!node)
        {
            logError("Character has no node");
            return false;
        }
        const WorldPose pose = decomposeWorld(node->worldMatrix());
        if (!pose.valid)
        {
            logError("Character '%s': non-positive scale", node->name().c_str());
            return false;
        }
        const float scaleError = std::max(
            std::fabs(pose.scale.x - 1.f),
            std::max(std::fabs(pose.scale.y - 1.f), std::fabs(pose.scale.z - 1.f)));
        if (scaleError > 0.01f && m_characterScaleLogged.insert(&character).second)
        {
            logError("Character '%s': node scale is ignored", node->name().empty() ? "character" : node->name().c_str());
        }

        float halfCylinder = character.height() * 0.5f - character.radius();
        if (halfCylinder < kCapsuleMinHalfCylinder)
        {
            logError("Character '%s': height is shorter than the hemispheres", node->name().c_str());
            halfCylinder = kCapsuleMinHalfCylinder;
        }
        JPH::Ref<JPH::Shape> capsule = new JPH::CapsuleShape(halfCylinder, character.radius());
        JPH::CharacterVirtualSettings settings;
        settings.mShape = new JPH::RotatedTranslatedShape(
            JPH::Vec3(0.f, character.height() * 0.5f, 0.f),
            JPH::Quat::sIdentity(),
            capsule);
        settings.mMaxSlopeAngle = JPH::DegreesToRadians(character.maxSlopeDegrees());
        settings.mSupportingVolume = JPH::Plane(JPH::Vec3::sAxisY(), -character.radius());
        const float innerRadius = std::max(character.radius() * 0.85f, 1.0e-4f);
        settings.mInnerBodyShape = new JPH::RotatedTranslatedShape(
            JPH::Vec3(0.f, character.height() * 0.5f, 0.f),
            JPH::Quat::sIdentity(),
            new JPH::CapsuleShape(halfCylinder, innerRadius));
        settings.mInnerBodyLayer = physics::objectLayerFromMask(character.layer());

        JPH::Ref<JPH::CharacterVirtual> cv = new JPH::CharacterVirtual(
            &settings,
            physics::toJoltR(pose.translation),
            physics::toJolt(pose.rotation),
            reinterpret_cast<JPH::uint64>(&character),
            &m_system);
        cv->SetListener(this);
        m_characters[&character] = cv;
        m_broadPhaseDirty = true;
        return true;
    }

    bool castShape(const JPH::Shape& shape, const vector3& origin, const quaternion& rotation,
        const vector3& direction, float maxDistance, PhysicsHit& out, std::uint32_t layerMask);

    void ensureBroadPhase()
    {
        if (!m_broadPhaseDirty)
        {
            return;
        }
        m_system.OptimizeBroadPhase();
        m_broadPhaseDirty = false;
    }

    Collider* colliderFromUser(JPH::uint64 userData)
    {
        if (userData == 0)
        {
            return nullptr;
        }
        auto* collider = reinterpret_cast<Collider*>(userData);
        if (m_bodies.find(collider) == m_bodies.end())
        {
            return nullptr;
        }
        return collider;
    }

    static bool oneWayRejects(const Collider* platform, float towardOtherY)
    {
        // Below the deck only. A side sits near Y = 0 and stays solid.
        // A looser threshold also drops contacts that are only slightly above the horizon.
        constexpr float kBelow = -1.0e-3f;
        return platform && platform->oneWay() && !platform->isTrigger() && towardOtherY < kBelow;
    }

    // Whether the body behind a user data is a height sheet. The table changes only between
    // steps, and with no sheet in the world nothing is looked up.
    bool sheetFromUser(JPH::uint64 userData) const
    {
        if (m_sheetCount == 0 || userData == 0)
        {
            return false;
        }
        const auto found = m_compoundOwners.find(static_cast<std::uintptr_t>(userData));
        return found != m_compoundOwners.end() && found->second.sheet;
    }

    // A sheet holds up what is on it. What is under it, toward which the way out of the
    // sheet goes down, is not met: as under a one-way platform.
    static bool sheetRejects(bool sheet, float towardOtherY)
    {
        constexpr float kBelow = -1.0e-3f;
        return sheet && towardOtherY < kBelow;
    }

    Node* ownerNode(JPH::uint64 userData)
    {
        if (userData == 0)
        {
            return nullptr;
        }
        const auto user = static_cast<std::uintptr_t>(userData);
        auto* collider = reinterpret_cast<Collider*>(user);
        if (m_bodies.find(collider) != m_bodies.end())
        {
            return collider->node();
        }
        auto* character = reinterpret_cast<CharacterController*>(user);
        if (m_characters.find(character) != m_characters.end())
        {
            return character->node();
        }
        const auto compound = m_compoundOwners.find(user);
        if (compound != m_compoundOwners.end())
        {
            return compound->second.owner;
        }
        return nullptr;
    }

    // ---- Contact reports (PhysicsWorld::contacts).

    // Whether the body behind a user data asked for its contacts, and what it is.
    struct Reporter
    {
        bool wants = false;
        Node* node = nullptr;
        std::uint32_t compound = 0;
    };
    Reporter reporterOf(JPH::uint64 userData)
    {
        Reporter out;
        if (userData == 0)
        {
            return out;
        }
        const auto user = static_cast<std::uintptr_t>(userData);
        auto* collider = reinterpret_cast<Collider*>(user);
        if (m_bodies.find(collider) != m_bodies.end())
        {
            out.wants = collider->contactReports();
            out.node = collider->node();
            return out;
        }
        const auto compound = m_compoundOwners.find(user);
        if (compound != m_compoundOwners.end())
        {
            out.wants = compound->second.reports;
            out.node = compound->second.owner;
            out.compound = compound->second.id;
            return out;
        }
        auto* character = reinterpret_cast<CharacterController*>(user);
        if (m_characters.find(character) != m_characters.end())
        {
            out.node = character->node();
        }
        return out;
    }

    // Called by the jobs of a tick, several at once: the maps are only read, and the list
    // has its lock.
    void noteContact(const JPH::Body& a, const JPH::Body& b, const JPH::ContactManifold& manifold, const JPH::ContactSettings& settings)
    {
        if (a.IsSensor() || b.IsSensor() || manifold.mRelativeContactPointsOn1.empty())
        {
            return;
        }
        const Reporter first = reporterOf(a.GetUserData());
        const Reporter second = reporterOf(b.GetUserData());
        if (!first.wants && !second.wants)
        {
            return;
        }
        // The middle of what touches, and the way from the first to the second.
        JPH::RVec3 middle = JPH::RVec3::sZero();
        const JPH::uint count = manifold.mRelativeContactPointsOn1.size();
        for (JPH::uint i = 0; i < count; ++i)
        {
            middle += manifold.GetWorldSpaceContactPointOn1(i);
        }
        middle = middle / static_cast<JPH::Real>(count);
        const JPH::Vec3 toward = manifold.mWorldSpaceNormal;
        const JPH::Vec3 velocityA = a.IsStatic() ? JPH::Vec3::sZero() : a.GetPointVelocity(middle);
        const JPH::Vec3 velocityB = b.IsStatic() ? JPH::Vec3::sZero() : b.GetPointVelocity(middle);
        const float closing = std::max((velocityA - velocityB).Dot(toward), 0.f);
        // What stops them, by the solver's own sums.
        JPH::CollisionEstimationResult estimate;
        JPH::EstimateCollisionResponse(a, b, manifold, estimate, settings.mCombinedFriction, settings.mCombinedRestitution);
        float impulse = 0.f;
        for (const float each : estimate.mContactImpulse)
        {
            impulse += each;
        }
        PhysicsContact contact;
        contact.point = physics::fromJolt(middle);
        contact.speed = closing;
        contact.impulse = std::max(impulse, 0.f);
        const std::uint32_t partA = first.compound != 0 ? static_cast<std::uint32_t>(a.GetShape()->GetSubShapeUserData(manifold.mSubShapeID1)) : 0u;
        const std::uint32_t partB = second.compound != 0 ? static_cast<std::uint32_t>(b.GetShape()->GetSubShapeUserData(manifold.mSubShapeID2)) : 0u;
        std::lock_guard<std::mutex> lock(m_contactMutex);
        if (first.wants)
        {
            contact.node = first.node;
            contact.other = second.node;
            contact.compound = first.compound;
            contact.part = partA;
            contact.otherCompound = second.compound;
            contact.otherPart = partB;
            contact.normal = physics::fromJolt(toward);
            m_contacts.push_back(contact);
        }
        if (second.wants)
        {
            contact.node = second.node;
            contact.other = first.node;
            contact.compound = second.compound;
            contact.part = partB;
            contact.otherCompound = first.compound;
            contact.otherPart = partA;
            contact.normal = physics::fromJolt(-toward);
            m_contacts.push_back(contact);
        }
    }

    // A character is no body: what it meets is told here, as it moves.
    void OnContactAdded(const JPH::CharacterVirtual* character, const JPH::CharacterContact& contact, JPH::CharacterContactSettings&) override
    {
        if (!character || contact.mIsSensorB || contact.mUserData == 0)
        {
            return;
        }
        const Reporter body = reporterOf(contact.mUserData);
        if (!body.wants)
        {
            return;
        }
        // The normal is toward the character.
        const JPH::Vec3 toward = contact.mContactNormal;
        const float closing = std::max((contact.mLinearVelocity - character->GetLinearVelocity()).Dot(toward), 0.f);
        float mass = 0.f;
        std::uint32_t part = 0;
        {
            JPH::BodyLockRead lock(m_system.GetBodyLockInterfaceNoLock(), contact.mBodyB);
            if (lock.Succeeded())
            {
                const JPH::Body& hit = lock.GetBody();
                if (hit.IsDynamic())
                {
                    const float inverse = hit.GetMotionProperties()->GetInverseMass();
                    mass = inverse > 0.f ? 1.f / inverse : 0.f;
                }
                if (body.compound != 0)
                {
                    part = static_cast<std::uint32_t>(hit.GetShape()->GetSubShapeUserData(contact.mSubShapeIDB));
                }
            }
        }
        // What a body of that mass loses against one of the character's: all of it when the
        // body does not move by itself (a wall the character runs into).
        const float own = character->GetMass();
        const float reduced = mass > 0.f ? (own > 0.f ? mass * own / (mass + own) : mass) : own;
        PhysicsContact made;
        made.node = body.node;
        made.other = ownerNode(character->GetUserData());
        made.compound = body.compound;
        made.part = part;
        made.point = physics::fromJolt(contact.mPosition);
        made.normal = physics::fromJolt(toward);
        made.speed = closing;
        made.impulse = closing * reduced;
        std::lock_guard<std::mutex> lock(m_contactMutex);
        m_contacts.push_back(made);
    }

    // ---- Compounds (PhysicsWorld::createCompound).

    struct CompoundRecord
    {
        JPH::BodyID body;
        bool inWorld = false;
        bool dynamic = false;
        // A static one: its shape, to take parts out of, and the tag of each part by its place.
        JPH::Ref<JPH::MutableCompoundShape> shape;
        std::vector<std::uint32_t> tags;
        int parts = 0;
        // What the body's user data is: this record's own address, which does not move.
        std::uintptr_t user = 0;
        // A height sheet: its shape as it is now, how many heights a side it was given, the
        // metres between them, and where the first is.
        JPH::RefConst<JPH::HeightFieldShape> sheet;
        int sheetSide = 0;
        float sheetSpacing = 1.f;
        vector3 sheetOrigin;
        // A dynamic one: where it was before the last tick and after it (sampleCompounds).
        vector3 previousAt;
        vector3 currentAt;
        quaternion previousTurn;
        quaternion currentTurn;
    };
    std::unordered_map<std::uint32_t, std::unique_ptr<CompoundRecord>> m_compounds;
    CompoundOwners m_compoundOwners;
    std::uint32_t m_nextCompound = 1;
    // How many of the compounds are height sheets, and how many are dynamic.
    int m_sheetCount = 0;
    int m_dynamicCompounds = 0;

    // As sampleRagdolls: before a tick the pose of every dynamic compound becomes its
    // previous one, and after it the body is read again. compoundDrawPose gives what is
    // between.
    void sampleCompounds(bool before)
    {
        if (m_dynamicCompounds <= 0)
        {
            return;
        }
        JPH::BodyInterface& bodies = m_system.GetBodyInterfaceNoLock();
        for (auto& entry : m_compounds)
        {
            CompoundRecord& record = *entry.second;
            if (!record.dynamic)
            {
                continue;
            }
            if (before)
            {
                record.previousAt = record.currentAt;
                record.previousTurn = record.currentTurn;
                continue;
            }
            JPH::RVec3 at;
            JPH::Quat turned;
            bodies.GetPositionAndRotation(record.body, at, turned);
            record.currentAt = physics::fromJolt(at);
            record.currentTurn = physics::fromJolt(turned);
        }
    }

    // ---- Height sheets (PhysicsWorld::createHeightSheet).

    // The heights as a shape, about the first of them. Null when none of them is ground.
    static JPH::RefConst<JPH::HeightFieldShape> heightSheetShape(const float* heights, int side, float spacing)
    {
        if (!heights || side < 2 || !(spacing > 0.f))
        {
            return nullptr;
        }
        // Jolt wants a whole number of blocks a side and at least two of them: what is added
        // to get there is no ground.
        constexpr int kBlock = 2;
        const int padded = std::max(((side + kBlock - 1) / kBlock) * kBlock, 2 * kBlock);
        std::vector<float> samples(
            static_cast<std::size_t>(padded) * static_cast<std::size_t>(padded), JPH::HeightFieldShapeConstants::cNoCollisionValue);
        bool any = false;
        for (int z = 0; z < side; ++z)
        {
            for (int x = 0; x < side; ++x)
            {
                const float height = heights[static_cast<std::size_t>(z) * static_cast<std::size_t>(side) + static_cast<std::size_t>(x)];
                if (height == height && height > -1.0e30f && height < 1.0e30f)
                {
                    samples[static_cast<std::size_t>(z) * static_cast<std::size_t>(padded) + static_cast<std::size_t>(x)] = height;
                    any = true;
                }
            }
        }
        if (!any)
        {
            return nullptr;
        }
        JPH::HeightFieldShapeSettings settings(
            samples.data(), JPH::Vec3::sZero(), JPH::Vec3(spacing, 1.f, spacing), static_cast<JPH::uint32>(padded));
        settings.mBlockSize = kBlock;
        settings.mBitsPerSample = 16;
        const JPH::ShapeSettings::ShapeResult result = settings.Create();
        if (result.HasError())
        {
            logError("A height sheet could not be made: %s", result.GetError().c_str());
            return nullptr;
        }
        return JPH::RefConst<JPH::HeightFieldShape>(static_cast<const JPH::HeightFieldShape*>(result.Get().GetPtr()));
    }

    std::uint32_t createSheetRecord(const HeightSheetDesc& desc)
    {
        const float spacing = desc.spacing;
        const JPH::RefConst<JPH::HeightFieldShape> shape = heightSheetShape(desc.heights, desc.side, spacing);
        if (!shape)
        {
            return 0;
        }
        auto record = std::make_unique<CompoundRecord>();
        record->user = reinterpret_cast<std::uintptr_t>(record.get());
        record->sheet = shape;
        record->sheetSide = desc.side;
        record->sheetSpacing = spacing;
        record->sheetOrigin = {desc.origin.x, 0.f, desc.origin.z};
        m_broadPhase.setMotionMoving(false);
        JPH::BodyCreationSettings settings(
            shape.GetPtr(),
            physics::toJoltR(record->sheetOrigin),
            JPH::Quat::sIdentity(),
            JPH::EMotionType::Static,
            physics::objectLayerFromMask(desc.layer));
        settings.mFriction = std::max(desc.friction, 0.f);
        settings.mUserData = static_cast<JPH::uint64>(record->user);
        JPH::BodyInterface& bodies = m_system.GetBodyInterfaceNoLock();
        JPH::Body* body = bodies.CreateBody(settings);
        if (!body)
        {
            if (!m_fullLogged)
            {
                m_fullLogged = true;
                logError("A height sheet could not be made: the physics world is full (PhysicsWorld::setCapacity)");
            }
            return 0;
        }
        record->body = body->GetID();
        record->inWorld = true;
        bodies.AddBody(record->body, JPH::EActivation::DontActivate);
        const std::uint32_t id = m_nextCompound++;
        CompoundOwner owner;
        owner.owner = desc.owner;
        owner.layer = desc.layer;
        owner.id = id;
        owner.sheet = true;
        m_compoundOwners.emplace(record->user, owner);
        m_compounds.emplace(id, std::move(record));
        ++m_sheetCount;
        m_broadPhaseDirty = true;
        return id;
    }

    bool setSheetHeights(std::uint32_t id, const float* heights)
    {
        const auto found = m_compounds.find(id);
        if (found == m_compounds.end() || !found->second->sheet)
        {
            return false;
        }
        CompoundRecord& record = *found->second;
        const JPH::RefConst<JPH::HeightFieldShape> shape = heightSheetShape(heights, record.sheetSide, record.sheetSpacing);
        if (!shape)
        {
            return false;
        }
        record.sheet = shape;
        m_system.GetBodyInterfaceNoLock().SetShape(record.body, shape.GetPtr(), false, JPH::EActivation::DontActivate);
        return true;
    }

    // How high a sheet's ground is under a point of the world.
    static bool sheetHeight(const CompoundRecord& record, float x, float z, float& height)
    {
        if (!record.sheet)
        {
            return false;
        }
        JPH::Vec3 on;
        JPH::SubShapeID part;
        if (!record.sheet->ProjectOntoSurface(JPH::Vec3(x - record.sheetOrigin.x, 0.f, z - record.sheetOrigin.z), on, part))
        {
            return false;
        }
        height = on.GetY();
        return true;
    }

    // The lowest of the floors given for the four heights round a point: far below when
    // none was given. The lowest and not the nearest: on a hillside the nearest height
    // stands over the ground of what is downhill of it, by more the larger the cells.
    static float sheetFloor(const CompoundRecord& record, const float* floors, float x, float z)
    {
        if (!floors || record.sheetSide <= 0)
        {
            return -1.0e30f;
        }
        const int last = record.sheetSide - 1;
        const int column = std::clamp(static_cast<int>(std::floor((x - record.sheetOrigin.x) / record.sheetSpacing)), 0, std::max(last - 1, 0));
        const int row = std::clamp(static_cast<int>(std::floor((z - record.sheetOrigin.z) / record.sheetSpacing)), 0, std::max(last - 1, 0));
        float lowest = 1.0e30f;
        for (int j = row; j <= std::min(row + 1, last); ++j)
        {
            for (int i = column; i <= std::min(column + 1, last); ++i)
            {
                lowest = std::min(lowest, floors[static_cast<std::size_t>(j) * static_cast<std::size_t>(record.sheetSide) + static_cast<std::size_t>(i)]);
            }
        }
        return lowest;
    }

    int liftOntoSheet(std::uint32_t id, const float* floors)
    {
        const auto found = m_compounds.find(id);
        if (found == m_compounds.end() || !found->second->sheet || !found->second->inWorld)
        {
            return 0;
        }
        const CompoundRecord& record = *found->second;
        // Deeper than this is inside: less is the slack a body rests with. And how far under
        // the floor given something may be and still be in the sheet.
        constexpr float kInside = 0.05f;
        constexpr float kOnTop = 0.01f;
        constexpr float kUnderFloor = 0.5f;
        ensureBroadPhase();
        JPH::BodyInterface& bodies = m_system.GetBodyInterfaceNoLock();
        const JPH::BodyLockInterface& locks = m_system.GetBodyLockInterfaceNoLock();
        const JPH::AABox bounds = bodies.GetTransformedShape(record.body).GetWorldSpaceBounds();
        int lifted = 0;
        // Where something is looked at, seen from above: its middle and four places about it.
        // It is inside the sheet by how far the sheet stands over its own underside at one of
        // them, not by its lowest point anywhere against the sheet's highest: what rests on
        // a slope has a low edge and a high ground, and is not inside.
        const float offsets[5][2] = {{0.f, 0.f}, {-0.6f, -0.6f}, {0.6f, -0.6f}, {-0.6f, 0.6f}, {0.6f, 0.6f}};
        // In the way of something that goes up: any body but itself, a sheet or a trigger.
        class Above final : public JPH::BodyFilter
        {
        public:
            const Impl* world = nullptr;
            JPH::BodyID own;
            bool ShouldCollide(const JPH::BodyID& candidate) const override { return candidate != own; }
            bool ShouldCollideLocked(const JPH::Body& candidate) const override
            {
                return !candidate.IsSensor() && !world->sheetFromUser(candidate.GetUserData());
            }
        };
        // What the way up goes into: something over the body. What it rests on, a little
        // sunk into it as a body at rest is, and what it leans against are met where the
        // way begins and are not in it. The places are given from the body's middle.
        class Over final : public JPH::CastShapeCollector
        {
        public:
            bool met = false;
            void AddHit(const JPH::ShapeCastResult& hit) override
            {
                // The axis is the way the other body leaves this one by: up, for one over
                // it. Of two that only touch that way is not known and the cast's own is
                // given: there, over it is what it touches above its middle.
                const float length = hit.mPenetrationAxis.Length();
                const bool upward = length > 1.0e-6f && hit.mPenetrationAxis.GetY() > 0.2f * length;
                if (upward && (hit.mFraction > 0.f || hit.mContactPointOn2.GetY() > 0.f))
                {
                    met = true;
                    ForceEarlyOut();
                }
            }
        };
        // What a joint holds stays where the joint has it: a door on its hinge.
        std::unordered_set<JPH::uint32> jointed;
        for (const auto& entry : m_joints)
        {
            if (entry.second.constraint && !entry.second.broken)
            {
                jointed.insert(entry.second.first.GetIndexAndSequenceNumber());
                jointed.insert(entry.second.second.GetIndexAndSequenceNumber());
            }
        }

        // The bodies whose bounds reach into the sheet's, from far under it up.
        JPH::AABox reach = bounds;
        reach.mMin.SetY(-1.0e6f);
        JPH::AllHitCollisionCollector<JPH::CollideShapeBodyCollector> touched;
        m_system.GetBroadPhaseQuery().CollideAABox(reach, touched);
        struct Candidate
        {
            Collider* collider = nullptr;
            JPH::BodyID body;
        };
        std::vector<Candidate> candidates;
        for (const JPH::BodyID& bodyId : touched.mHits)
        {
            if (bodyId == record.body)
            {
                continue;
            }
            const JPH::Body* body = locks.TryGetBody(bodyId);
            if (!body || !body->IsDynamic() || body->IsSensor() || body->IsSoftBody())
            {
                continue;
            }
            const auto user = static_cast<std::uintptr_t>(body->GetUserData());
            auto* collider = reinterpret_cast<Collider*>(user);
            const bool ofCollider = m_bodies.find(collider) != m_bodies.end();
            const auto compound = ofCollider ? m_compoundOwners.end() : m_compoundOwners.find(user);
            if (!ofCollider && compound == m_compoundOwners.end())
            {
                // A part of a rag doll, or something else that is not moved one body at a time.
                continue;
            }
            if (ofCollider && (m_parked.count(collider) != 0 || !collider->node()))
            {
                continue;
            }
            candidates.push_back({ofCollider ? collider : nullptr, bodyId});
        }
        for (const Candidate& candidate : candidates)
        {
            JPH::BodyID bodyId = candidate.body;
            if (candidate.collider)
            {
                // Its node says where it is, and the game may have moved the node since the
                // last step: the body is taken there first, as the step that comes would.
                // Judged where the last step left it, it would be written back to there.
                syncBody(*candidate.collider, true);
                const auto again = m_bodies.find(candidate.collider);
                if (again == m_bodies.end())
                {
                    continue;
                }
                bodyId = again->second;
            }
            const JPH::Body* body = locks.TryGetBody(bodyId);
            if (!body || !body->IsDynamic() || jointed.count(bodyId.GetIndexAndSequenceNumber()) != 0)
            {
                continue;
            }
            const JPH::AABox box = body->GetWorldSpaceBounds();
            const JPH::Vec3 middle = box.GetCenter();
            const JPH::Vec3 half = box.GetExtent();
            const JPH::TransformedShape shape = body->GetTransformedShape();
            const float from = box.mMin.GetY() - 0.1f;
            const float span = box.mMax.GetY() - from + 0.1f;
            float deepest = 0.f;
            for (const auto& offset : offsets)
            {
                const float x = middle.GetX() + offset[0] * half.GetX();
                const float z = middle.GetZ() + offset[1] * half.GetZ();
                float ground = 0.f;
                if (!sheetHeight(record, x, z, ground))
                {
                    continue;
                }
                // Its underside there: where a ray from under it first meets it.
                JPH::RayCastResult under;
                if (shape.CastRay(JPH::RRayCast(JPH::RVec3(x, from, z), JPH::Vec3(0.f, span, 0.f)), under))
                {
                    deepest = std::max(deepest, ground - (from + under.mFraction * span));
                }
            }
            if (deepest <= kInside || box.mMin.GetY() < sheetFloor(record, floors, middle.GetX(), middle.GetZ()) - kUnderFloor)
            {
                continue;
            }
            const float up = deepest + kOnTop;
            // Room over it for the way up. Something in the way that is no sheet (a box that
            // rests on it, a floor) leaves it where it is: the sheet lifts what it holds
            // from under a little each step, and with it what that carries.
            {
                Above above;
                above.world = this;
                above.own = bodyId;
                const JPH::ObjectLayer layer = body->GetObjectLayer();
                const JPH::RShapeCast cast = JPH::RShapeCast::sFromWorldTransform(
                    body->GetShape(), JPH::Vec3::sReplicate(1.f), body->GetCenterOfMassTransform(), JPH::Vec3(0.f, up, 0.f));
                // Of what it is sunk into at the start the way out is asked for: without
                // it that is given as the way of the cast, and what holds the body up
                // would be taken for something over it.
                JPH::ShapeCastSettings settings;
                settings.mReturnDeepestPoint = true;
                Over blocked;
                m_system.GetNarrowPhaseQueryNoLock().CastShape(
                    cast, settings, cast.mCenterOfMassStart.GetTranslation(), blocked,
                    m_system.GetDefaultBroadPhaseLayerFilter(layer), m_system.GetDefaultLayerFilter(layer), above);
                if (blocked.met)
                {
                    continue;
                }
            }
            const JPH::RVec3 at = bodies.GetPosition(bodyId) + JPH::Vec3(0.f, up, 0.f);
            bodies.SetPosition(bodyId, at, JPH::EActivation::Activate);
            if (candidate.collider)
            {
                // The node is what the body follows: it goes up with it.
                vector3 nodeAt;
                quaternion nodeTurned;
                if (dynamicNodeWorld(*candidate.collider, bodies, bodyId, nodeAt, nodeTurned))
                {
                    applyWorldPose(*candidate.collider->node(), nodeAt, nodeTurned);
                }
            }
            ++lifted;
        }

        // The characters, whose feet are where their node is.
        for (const auto& entry : m_characters)
        {
            CharacterController* character = entry.first;
            JPH::CharacterVirtual* cv = entry.second.GetPtr();
            Node* node = character ? character->node() : nullptr;
            if (!character || !cv || !node || m_parkedCharacters.count(character) != 0)
            {
                continue;
            }
            // Where the node is, which the game may have moved since the last tick.
            const WorldPose pose = decomposeWorld(node->worldMatrix());
            const vector3 feet = pose.valid ? pose.translation : physics::fromJolt(cv->GetPosition());
            if (feet.x < bounds.mMin.GetX() || feet.x > bounds.mMax.GetX() || feet.z < bounds.mMin.GetZ() || feet.z > bounds.mMax.GetZ())
            {
                continue;
            }
            // The underside of its capsule is round: over the sheet by that much more away
            // from its middle, so one that stands on a slope is not inside it.
            const float radius = character->radius();
            float deepest = 0.f;
            for (const auto& offset : offsets)
            {
                const float dx = offset[0] * radius * 0.7f;
                const float dz = offset[1] * radius * 0.7f;
                float ground = 0.f;
                if (sheetHeight(record, feet.x + dx, feet.z + dz, ground))
                {
                    const float under = feet.y + radius - std::sqrt(std::max(radius * radius - dx * dx - dz * dz, 0.f));
                    deepest = std::max(deepest, ground - under);
                }
            }
            if (deepest <= kInside || feet.y < sheetFloor(record, floors, feet.x, feet.z) - kUnderFloor)
            {
                continue;
            }
            const float up = deepest + kOnTop;
            // Room over its head for the way up: something solid there that is no sheet (the
            // floor over a room that fills) leaves it where it is, under the sheet, which
            // lets it out.
            Above overhead;
            overhead.world = this;
            overhead.own = cv->GetInnerBodyID();
            const JPH::ObjectLayer layer = physics::objectLayerFromMask(character->layer());
            const JPH::RRayCast ray(physics::toJoltR(feet + vector3{0.f, character->height() - character->radius(), 0.f}), JPH::Vec3(0.f, up + character->radius(), 0.f));
            JPH::RayCastResult blocked;
            if (m_system.GetNarrowPhaseQueryNoLock().CastRay(
                    ray, blocked, m_system.GetDefaultBroadPhaseLayerFilter(layer), m_system.GetDefaultLayerFilter(layer), overhead))
            {
                continue;
            }
            const vector3 raised = feet + vector3{0.f, up, 0.f};
            cv->SetPosition(physics::toJoltR(raised));
            applyWorldPose(*node, raised, pose.valid ? pose.rotation : physics::fromJolt(cv->GetRotation()));
            ++lifted;
        }
        if (lifted > 0)
        {
            m_broadPhaseDirty = true;
        }
        return lifted;
    }

    // The shape of one part: its hull, or its box. Null when it has no size.
    static JPH::RefConst<JPH::Shape> compoundPartShape(const CompoundPart& part, float density)
    {
        JPH::Ref<JPH::ConvexShape> made;
        vector3 half{std::fabs(part.halfExtents.x), std::fabs(part.halfExtents.y), std::fabs(part.halfExtents.z)};
        if (part.hull && part.hullCount >= 4)
        {
            JPH::Array<JPH::Vec3> points;
            points.reserve(static_cast<std::size_t>(part.hullCount));
            vector3 low = part.hull[0];
            vector3 high = part.hull[0];
            for (int i = 0; i < part.hullCount; ++i)
            {
                const vector3& p = part.hull[i];
                points.push_back(physics::toJolt(p));
                low = {std::min(low.x, p.x), std::min(low.y, p.y), std::min(low.z, p.z)};
                high = {std::max(high.x, p.x), std::max(high.y, p.y), std::max(high.z, p.z)};
            }
            JPH::ConvexHullShapeSettings settings(points, 0.f);
            const JPH::ShapeSettings::ShapeResult result = settings.Create();
            if (!result.HasError())
            {
                made = static_cast<JPH::ConvexShape*>(const_cast<JPH::Shape*>(result.Get().GetPtr()));
            }
            else
            {
                // Points in a plane, or all in one place: the box round them, about their middle.
                half = (high - low) * 0.5f;
                const vector3 middle = (high + low) * 0.5f;
                const float least = 0.005f;
                half = {std::max(half.x, least), std::max(half.y, least), std::max(half.z, least)};
                JPH::Ref<JPH::BoxShape> box = new JPH::BoxShape(physics::toJolt(half), 0.f);
                box->SetDensity(density);
                box->SetUserData(part.tag);
                JPH::Ref<JPH::Shape> moved = new JPH::RotatedTranslatedShape(physics::toJolt(middle), JPH::Quat::sIdentity(), box);
                moved->SetUserData(part.tag);
                return JPH::RefConst<JPH::Shape>(moved.GetPtr());
            }
        }
        if (!made)
        {
            if (!(half.x > 1.0e-4f && half.y > 1.0e-4f && half.z > 1.0e-4f))
            {
                return nullptr;
            }
            made = new JPH::BoxShape(physics::toJolt(half), 0.f);
        }
        made->SetDensity(density);
        made->SetUserData(part.tag);
        return JPH::RefConst<JPH::Shape>(made.GetPtr());
    }

    std::uint32_t createCompoundRecord(const CompoundDesc& desc)
    {
        if (!desc.parts || desc.partCount <= 0)
        {
            return 0;
        }
        const float density = desc.density > 1.f ? desc.density : 1.f;
        auto record = std::make_unique<CompoundRecord>();
        record->dynamic = desc.dynamic;
        record->user = reinterpret_cast<std::uintptr_t>(record.get());
        JPH::RefConst<JPH::Shape> whole;
        if (desc.dynamic)
        {
            // Made once and not changed: the kind of compound that is found fastest.
            JPH::StaticCompoundShapeSettings together;
            JPH::RefConst<JPH::Shape> only;
            const CompoundPart* onlyPart = nullptr;
            for (int i = 0; i < desc.partCount; ++i)
            {
                const JPH::RefConst<JPH::Shape> shape = compoundPartShape(desc.parts[i], density);
                if (!shape)
                {
                    continue;
                }
                together.AddShape(physics::toJolt(desc.parts[i].position), physics::toJolt(desc.parts[i].rotation.normalized()), shape);
                only = shape;
                onlyPart = &desc.parts[i];
                ++record->parts;
            }
            if (record->parts == 0)
            {
                return 0;
            }
            if (record->parts == 1)
            {
                JPH::Ref<JPH::Shape> moved = new JPH::RotatedTranslatedShape(
                    physics::toJolt(onlyPart->position), physics::toJolt(onlyPart->rotation.normalized()), only);
                moved->SetUserData(onlyPart->tag);
                whole = moved.GetPtr();
            }
            else
            {
                const JPH::ShapeSettings::ShapeResult result = together.Create();
                if (result.HasError())
                {
                    logError("A compound could not be made: %s", result.GetError().c_str());
                    return 0;
                }
                whole = result.Get();
            }
        }
        else
        {
            record->shape = new JPH::MutableCompoundShape();
            for (int i = 0; i < desc.partCount; ++i)
            {
                const JPH::RefConst<JPH::Shape> shape = compoundPartShape(desc.parts[i], density);
                if (!shape)
                {
                    continue;
                }
                record->shape->AddShape(
                    physics::toJolt(desc.parts[i].position), physics::toJolt(desc.parts[i].rotation.normalized()), shape, desc.parts[i].tag);
                record->tags.push_back(desc.parts[i].tag);
                ++record->parts;
            }
            if (record->parts == 0)
            {
                return 0;
            }
            whole = record->shape.GetPtr();
        }

        const JPH::EMotionType motion = desc.dynamic ? JPH::EMotionType::Dynamic : JPH::EMotionType::Static;
        m_broadPhase.setMotionMoving(desc.dynamic);
        JPH::BodyCreationSettings settings(
            whole.GetPtr(),
            physics::toJoltR(desc.position),
            physics::toJolt(desc.rotation.normalized()),
            motion,
            physics::objectLayerFromMask(desc.layer));
        settings.mFriction = std::max(desc.friction, 0.f);
        settings.mRestitution = std::clamp(desc.restitution, 0.f, 1.f);
        settings.mUserData = static_cast<JPH::uint64>(record->user);
        if (desc.dynamic)
        {
            settings.mLinearVelocity = physics::toJolt(desc.velocity);
            settings.mAngularVelocity = physics::toJolt(desc.angularVelocity);
        }
        JPH::BodyInterface& bodies = m_system.GetBodyInterfaceNoLock();
        JPH::Body* body = bodies.CreateBody(settings);
        if (!body)
        {
            if (!m_fullLogged)
            {
                m_fullLogged = true;
                logError("A compound could not be made: the physics world is full (PhysicsWorld::setCapacity)");
            }
            return 0;
        }
        record->body = body->GetID();
        record->inWorld = true;
        bodies.AddBody(record->body, desc.dynamic ? JPH::EActivation::Activate : JPH::EActivation::DontActivate);
        if (desc.dynamic)
        {
            // Until its first tick it is drawn where it was made.
            JPH::RVec3 at;
            JPH::Quat turned;
            bodies.GetPositionAndRotation(record->body, at, turned);
            record->currentAt = physics::fromJolt(at);
            record->currentTurn = physics::fromJolt(turned);
            record->previousAt = record->currentAt;
            record->previousTurn = record->currentTurn;
            ++m_dynamicCompounds;
        }
        const std::uint32_t id = m_nextCompound++;
        CompoundOwner owner;
        owner.owner = desc.owner;
        owner.layer = desc.layer;
        owner.id = id;
        owner.reports = desc.contactReports;
        m_compoundOwners.emplace(record->user, owner);
        m_compounds.emplace(id, std::move(record));
        m_broadPhaseDirty = true;
        return id;
    }

    void destroyCompoundRecord(std::uint32_t id)
    {
        const auto found = m_compounds.find(id);
        if (found == m_compounds.end())
        {
            return;
        }
        CompoundRecord& record = *found->second;
        scrubTriggers(record.body);
        JPH::BodyInterface& bodies = m_system.GetBodyInterfaceNoLock();
        if (record.inWorld)
        {
            bodies.RemoveBody(record.body);
        }
        bodies.DestroyBody(record.body);
        if (record.sheet)
        {
            --m_sheetCount;
        }
        if (record.dynamic)
        {
            --m_dynamicCompounds;
        }
        m_compoundOwners.erase(record.user);
        m_compounds.erase(found);
    }

    bool removeCompoundPartOf(std::uint32_t id, std::uint32_t tag)
    {
        const auto found = m_compounds.find(id);
        if (found == m_compounds.end() || found->second->dynamic || !found->second->shape)
        {
            return false;
        }
        CompoundRecord& record = *found->second;
        const auto at = std::find(record.tags.begin(), record.tags.end(), tag);
        if (at == record.tags.end())
        {
            return false;
        }
        const JPH::uint index = static_cast<JPH::uint>(at - record.tags.begin());
        JPH::BodyInterface& bodies = m_system.GetBodyInterfaceNoLock();
        const JPH::Vec3 before = record.shape->GetCenterOfMass();
        if (record.tags.size() == 1)
        {
            // A shape with nothing in it has no bounds: the body leaves the world, and the
            // last part stays in the shape nobody meets.
            if (record.inWorld)
            {
                bodies.RemoveBody(record.body);
                record.inWorld = false;
            }
            record.tags.clear();
            record.parts = 0;
            return true;
        }
        record.shape->RemoveShape(index);
        record.tags.erase(at);
        record.parts = static_cast<int>(record.tags.size());
        bodies.NotifyShapeChanged(record.body, before, false, JPH::EActivation::DontActivate);
        m_broadPhaseDirty = true;
        return true;
    }

    void noteSensorContact(const JPH::Body& a, const JPH::Body& b, bool persisted)
    {
        if (a.IsSensor() == b.IsSensor())
        {
            return;
        }
        Node* first = ownerNode(a.GetUserData());
        Node* second = ownerNode(b.GetUserData());
        if (!first || !second || first == second)
        {
            return;
        }
        const std::uint64_t key = triggerPairKey(a.GetID(), b.GetID());
        std::lock_guard<std::mutex> lock(m_triggerMutex);
        const auto found = m_triggers.find(key);
        if (found == m_triggers.end())
        {
            TriggerContact contact;
            contact.a = a.GetID();
            contact.b = b.GetID();
            contact.count = 1;
            m_triggers.emplace(key, contact);
            return;
        }
        if (!persisted)
        {
            ++found->second.count;
        }
    }

    JPH::ValidateResult OnContactValidate(
        const JPH::Body& body1,
        const JPH::Body& body2,
        JPH::RVec3Arg,
        const JPH::CollideShapeResult& collision) override
    {
        // Two bodies a joint ties do not collide with each other, unless the joint says so.
        // The set changes only between steps.
        if (!m_noCollide.empty() && m_noCollide.count(triggerPairKey(body1.GetID(), body2.GetID())) != 0)
        {
            return JPH::ValidateResult::RejectAllContactsForThisBodyPair;
        }
        if (!m_ragdollBodies.empty() &&
            ragdollRejects(body1.GetID(), body2.GetID(), ownerNode(body1.GetUserData()), ownerNode(body2.GetUserData())))
        {
            return JPH::ValidateResult::RejectAllContactsForThisBodyPair;
        }
        const Collider* first = colliderFromUser(body1.GetUserData());
        const Collider* second = colliderFromUser(body2.GetUserData());
        const bool firstWay = first && first->oneWay() && !first->isTrigger();
        const bool secondWay = second && second->oneWay() && !second->isTrigger();
        const bool firstSheet = !first && sheetFromUser(body1.GetUserData());
        const bool secondSheet = !second && sheetFromUser(body2.GetUserData());
        if (!firstWay && !secondWay && !firstSheet && !secondSheet)
        {
            return JPH::ValidateResult::AcceptAllContactsForThisBodyPair;
        }
        if (collision.mPenetrationAxis.LengthSq() <= 1.0e-12f)
        {
            return JPH::ValidateResult::AcceptContact;
        }
        // -penetrationAxis points from body 2 toward body 1.
        const JPH::Vec3 fromSecondToFirst = -collision.mPenetrationAxis.Normalized();
        if (oneWayRejects(second, fromSecondToFirst.GetY()) || oneWayRejects(first, (-fromSecondToFirst).GetY()) ||
            sheetRejects(secondSheet, fromSecondToFirst.GetY()) || sheetRejects(firstSheet, (-fromSecondToFirst).GetY()))
        {
            return JPH::ValidateResult::RejectContact;
        }
        return JPH::ValidateResult::AcceptContact;
    }

    bool OnContactValidate(const JPH::CharacterVirtual* character, const JPH::CharacterContact& contact) override
    {
        if (!m_ragdollBodies.empty() && character)
        {
            const auto part = m_ragdollBodies.find(contact.mBodyB.GetIndexAndSequenceNumber());
            if (part != m_ragdollBodies.end())
            {
                const auto record = m_ragdolls.find(part->second.ragdoll);
                Node* walker = ownerNode(character->GetUserData());
                if (record != m_ragdolls.end() && walker && walker == record->second.owner)
                {
                    return false;
                }
            }
        }
        const Collider* platform = colliderFromUser(contact.mUserData);
        if (!platform && !contact.mIsSensorB && sheetFromUser(contact.mUserData))
        {
            // The way out of the sheet toward the character: down, and it is under it.
            return !sheetRejects(true, contact.mContactNormal.GetY());
        }
        if (!platform || contact.mIsSensorB)
        {
            return true;
        }
        return !oneWayRejects(platform, contact.mContactNormal.GetY());
    }

    void OnContactAdded(const JPH::Body& body1, const JPH::Body& body2, const JPH::ContactManifold& manifold, JPH::ContactSettings& settings) override
    {
        noteSensorContact(body1, body2, false);
        noteContact(body1, body2, manifold, settings);
    }

    void OnContactPersisted(const JPH::Body& body1, const JPH::Body& body2, const JPH::ContactManifold&, JPH::ContactSettings&) override
    {
        noteSensorContact(body1, body2, true);
    }

    void OnContactRemoved(const JPH::SubShapeIDPair& pair) override
    {
        const std::uint64_t key = triggerPairKey(pair.GetBody1ID(), pair.GetBody2ID());
        std::lock_guard<std::mutex> lock(m_triggerMutex);
        const auto found = m_triggers.find(key);
        if (found == m_triggers.end())
        {
            return;
        }
        if (--found->second.count <= 0)
        {
            m_triggers.erase(found);
        }
    }

    void scrubTriggers(JPH::BodyID id)
    {
        std::lock_guard<std::mutex> lock(m_triggerMutex);
        for (auto it = m_triggers.begin(); it != m_triggers.end();)
        {
            if (it->second.a == id || it->second.b == id)
            {
                it = m_triggers.erase(it);
            }
            else
            {
                ++it;
            }
        }
    }

    Node* nodeForBody(JPH::BodyID id)
    {
        JPH::BodyLockRead lock(m_system.GetBodyLockInterfaceNoLock(), id);
        if (!lock.Succeeded())
        {
            return nullptr;
        }
        return ownerNode(lock.GetBody().GetUserData());
    }

    void collectTriggerNodes(const Node* node, std::vector<Node*>& out)
    {
        out.clear();
        if (!node)
        {
            return;
        }
        std::lock_guard<std::mutex> lock(m_triggerMutex);
        std::unordered_set<Node*> seen;
        for (const auto& entry : m_triggers)
        {
            if (entry.second.count <= 0)
            {
                continue;
            }
            Node* first = nodeForBody(entry.second.a);
            Node* second = nodeForBody(entry.second.b);
            Node* other = nullptr;
            if (first == node)
            {
                other = second;
            }
            else if (second == node)
            {
                other = first;
            }
            if (!other || other == node || !seen.insert(other).second)
            {
                continue;
            }
            out.push_back(other);
        }
    }

    struct TriggerContact
    {
        JPH::BodyID a;
        JPH::BodyID b;
        int count = 0;
    };

    physics::BroadPhaseLayers m_broadPhase;
    physics::ObjectVsBroadPhaseFilter m_objectVsBroadPhase;
    physics::ObjectPairFilter m_objectPair;
    JPH::TempAllocatorImpl m_tempAllocator{64 * 1024 * 1024};
#if !defined(__EMSCRIPTEN__)
    JPH::JobSystemThreadPool m_jobSystem{
        static_cast<JPH::uint>(JPH::cMaxPhysicsJobs),
        static_cast<JPH::uint>(JPH::cMaxPhysicsBarriers),
        -1};
#endif
    JPH::JobSystemSingleThreaded m_jobSystemSingle{
        static_cast<JPH::uint>(JPH::cMaxPhysicsJobs)};
#if defined(__EMSCRIPTEN__)
    bool m_singleThreaded = true;
#else
    bool m_singleThreaded = false;
#endif
    JPH::PhysicsSystem m_system;
    physics::JoltDebugRenderer* m_debugRenderer = nullptr;
    std::unordered_map<Collider*, JPH::BodyID> m_bodies;

    // Pins that move further than this in one tick are a jump, not a motion: 60 m/s.
    static constexpr float kSoftJump = 1.f;
    // A soft body (createSoftBody) and what it is told between ticks.
    struct SoftRecord
    {
        JPH::BodyID body;
        std::vector<std::uint32_t> pinIndices;
        std::vector<vector3> pinPositions;
        std::vector<std::uint32_t> triangles;
        // A solid's tetrahedra, wound so that their volume is positive, and six times the
        // volume of each at rest.
        std::vector<std::uint32_t> tetrahedra;
        std::vector<float> restVolume;
        float volumeCompliance = 0.f;
        int volumePasses = 1;
        std::vector<JPH::Vec3> volumeMoves;
        vector3 wind{};
        float drag = 0.f;
    };
    std::unordered_map<std::uint32_t, SoftRecord> m_soft;
    std::uint32_t m_nextSoft = 1;
    std::shared_ptr<int> m_softOwner = std::make_shared<int>(0);

    JPH::SoftBodyMotionProperties* softMotion(const SoftRecord& record, JPH::RVec3& origin) const
    {
        JPH::Body* body = m_system.GetBodyLockInterfaceNoLock().TryGetBody(record.body);
        if (!body || !body->IsSoftBody())
        {
            return nullptr;
        }
        origin = body->GetCenterOfMassPosition();
        return static_cast<JPH::SoftBodyMotionProperties*>(body->GetMotionProperties());
    }

    // Before a tick: the pinned points go where they were last told, and the wind pushes.
    void driveSoftBodies(float dt)
    {
        JPH::BodyInterface& bodies = m_system.GetBodyInterfaceNoLock();
        for (auto& entry : m_soft)
        {
            SoftRecord& record = entry.second;
            JPH::RVec3 origin;
            JPH::SoftBodyMotionProperties* motion = softMotion(record, origin);
            if (!motion)
            {
                continue;
            }
            JPH::Array<JPH::SoftBodyVertex>& vertices = motion->GetVertices();
            const std::uint32_t vertexCount = static_cast<std::uint32_t>(vertices.size());
            bool wake = false;
            // A jump of the pins in one tick (a respawn, a cut to another place) takes the
            // whole body along. Left to the solver, the free points would be pulled across
            // at the speed of the jump and whip around for seconds.
            JPH::Vec3 jump = JPH::Vec3::sZero();
            std::uint32_t jumped = 0;
            for (std::size_t i = 0; i < record.pinIndices.size(); ++i)
            {
                const std::uint32_t index = record.pinIndices[i];
                if (index < vertexCount)
                {
                    jump += JPH::Vec3(physics::toJoltR(record.pinPositions[i]) - origin) - vertices[index].mPosition;
                    ++jumped;
                }
            }
            if (jumped > 0)
            {
                jump /= static_cast<float>(jumped);
                if (jump.LengthSq() > kSoftJump * kSoftJump)
                {
                    for (JPH::SoftBodyVertex& vertex : vertices)
                    {
                        if (vertex.mInvMass > 0.f)
                        {
                            vertex.mPosition += jump;
                            vertex.mPreviousPosition += jump;
                        }
                    }
                }
            }
            for (std::size_t i = 0; i < record.pinIndices.size(); ++i)
            {
                const std::uint32_t index = record.pinIndices[i];
                if (index >= vertexCount)
                {
                    continue;
                }
                const JPH::Vec3 target = JPH::Vec3(physics::toJoltR(record.pinPositions[i]) - origin);
                JPH::SoftBodyVertex& vertex = vertices[index];
                if (!vertex.mPosition.IsClose(target, 1.0e-10f))
                {
                    wake = true;
                }
                vertex.mPosition = target;
                vertex.mVelocity = JPH::Vec3::sZero();
            }
            if (record.drag > 0.f)
            {
                const JPH::Vec3 wind = physics::toJolt(record.wind);
                // A point is never pushed past the speed of the air in one tick.
                const float push = std::min(record.drag * dt, 1.f);
                if (record.triangles.empty())
                {
                    for (JPH::SoftBodyVertex& vertex : vertices)
                    {
                        if (vertex.mInvMass > 0.f)
                        {
                            vertex.mVelocity += (wind - vertex.mVelocity) * push;
                        }
                    }
                }
                else
                {
                    for (std::size_t t = 0; t + 2 < record.triangles.size(); t += 3)
                    {
                        JPH::SoftBodyVertex& a = vertices[record.triangles[t]];
                        JPH::SoftBodyVertex& b = vertices[record.triangles[t + 1]];
                        JPH::SoftBodyVertex& c = vertices[record.triangles[t + 2]];
                        const JPH::Vec3 normal = (b.mPosition - a.mPosition).Cross(c.mPosition - a.mPosition);
                        const float length = normal.Length();
                        if (length < 1.0e-12f)
                        {
                            continue;
                        }
                        // Only the part of the air's speed that goes through the triangle
                        // moves it: a cloth edge-on to the wind is not pushed.
                        const JPH::Vec3 facing = normal / length;
                        const JPH::Vec3 relative =
                            wind - (a.mVelocity + b.mVelocity + c.mVelocity) * (1.f / 3.f);
                        const JPH::Vec3 change = facing * (relative.Dot(facing) * push);
                        if (a.mInvMass > 0.f) { a.mVelocity += change; }
                        if (b.mInvMass > 0.f) { b.mVelocity += change; }
                        if (c.mInvMass > 0.f) { c.mVelocity += change; }
                    }
                }
                wake = wake || record.wind.lengthSquared() > 0.f;
            }
            if (wake)
            {
                bodies.ActivateBody(record.body);
            }
        }
    }

    // After a tick: every tetrahedron of a solid is taken towards its volume at rest, which
    // opens again a cell that was pressed flat or turned inside out. Jolt has a volume
    // constraint of its own, which is not used: it takes the size of the volume and not its
    // sign, so a tetrahedron turned inside out, larger than at rest, is pushed further out
    // at every iteration.
    void holdSoftVolumes(float dt)
    {
        if (dt <= 0.f)
        {
            return;
        }
        for (auto& entry : m_soft)
        {
            SoftRecord& record = entry.second;
            if (record.tetrahedra.empty())
            {
                continue;
            }
            JPH::Body* body = m_system.GetBodyLockInterfaceNoLock().TryGetBody(record.body);
            if (!body || !body->IsSoftBody() || !body->IsActive())
            {
                continue;
            }
            JPH::Array<JPH::SoftBodyVertex>& vertices =
                static_cast<JPH::SoftBodyMotionProperties*>(body->GetMotionProperties())->GetVertices();
            record.volumeMoves.assign(vertices.size(), JPH::Vec3::sZero());
            const int passes = std::clamp(record.volumePasses, 1, 16);
            const float step = dt / static_cast<float>(passes);
            const float softness = record.volumeCompliance / (step * step);
            for (int pass = 0; pass < passes; ++pass)
            {
                for (std::size_t t = 0; t < record.restVolume.size(); ++t)
                {
                    const float rest = record.restVolume[t];
                    const std::uint32_t* index = &record.tetrahedra[t * 4];
                    const JPH::Vec3 x1 = vertices[index[0]].mPosition;
                    const JPH::Vec3 x2 = vertices[index[1]].mPosition;
                    const JPH::Vec3 x3 = vertices[index[2]].mPosition;
                    const JPH::Vec3 x4 = vertices[index[3]].mPosition;
                    const float error = (x2 - x1).Cross(x3 - x1).Dot(x4 - x1) - rest;
                    const JPH::Vec3 gradient[4] = {
                        (x4 - x2).Cross(x3 - x2), (x3 - x1).Cross(x4 - x1), (x4 - x1).Cross(x2 - x1), (x2 - x1).Cross(x3 - x1)};
                    float denominator = softness;
                    for (int i = 0; i < 4; ++i)
                    {
                        denominator += vertices[index[i]].mInvMass * gradient[i].LengthSq();
                    }
                    if (denominator < 1.0e-12f)
                    {
                        continue;
                    }
                    const float lambda = error / denominator;
                    // No point goes further than a quarter of a cell in one go.
                    const float reach = 0.25f * std::cbrt(rest);
                    for (int i = 0; i < 4; ++i)
                    {
                        JPH::SoftBodyVertex& vertex = vertices[index[i]];
                        JPH::Vec3 move = -lambda * vertex.mInvMass * gradient[i];
                        const float length = move.Length();
                        if (length > reach)
                        {
                            move *= reach / length;
                        }
                        vertex.mPosition += move;
                        record.volumeMoves[index[i]] += move;
                    }
                }
            }
            // The points keep the speed of the move, as they would had the solver made it.
            for (std::size_t i = 0; i < vertices.size(); ++i)
            {
                if (vertices[i].mInvMass > 0.f)
                {
                    vertices[i].mVelocity += record.volumeMoves[i] / dt;
                }
            }
        }
    }

    void destroySoft(std::uint32_t id)
    {
        const auto found = m_soft.find(id);
        if (found == m_soft.end())
        {
            return;
        }
        JPH::BodyInterface& bodies = m_system.GetBodyInterfaceNoLock();
        bodies.RemoveBody(found->second.body);
        bodies.DestroyBody(found->second.body);
        m_soft.erase(found);
    }

    // A joint as the world has it. The frames are kept in each body's own space from the
    // first time it is made, so making it again (a body rebuilt, a limit changed) keeps the
    // rest pose it started with. `first` is the other body, or the world; `second` is the
    // body of the joint's own node: Jolt measures the second against the first, so an angle
    // or a travel is this node's.
    struct JointRecord
    {
        JPH::Ref<JPH::TwoBodyConstraint> constraint;
        Joint::Kind kind = Joint::Kind::Hinge;
        JPH::BodyID first;
        JPH::BodyID second;
        bool noCollide = false;
        bool captured = false;
        JPH::Vec3 pointFirst = JPH::Vec3::sZero();
        JPH::Vec3 axisFirst = JPH::Vec3::sAxisY();
        JPH::Vec3 normalFirst = JPH::Vec3::sAxisX();
        JPH::Vec3 pointSecond = JPH::Vec3::sZero();
        JPH::Vec3 axisSecond = JPH::Vec3::sAxisY();
        JPH::Vec3 normalSecond = JPH::Vec3::sAxisX();
        bool broken = false;
        bool errorLogged = false;
        // Prepares to let pass before trying again, after a try that could not make it.
        int wait = 0;
    };
    std::unordered_map<Joint*, JointRecord> m_joints;
    // Body pairs that a joint keeps from colliding, and how many joints say so.
    std::unordered_map<std::uint64_t, int> m_noCollide;

    void wakeJointBodies(const JointRecord& record)
    {
        JPH::BodyInterface& bodies = m_system.GetBodyInterfaceNoLock();
        for (const JPH::BodyID id : {record.first, record.second})
        {
            if (!id.IsInvalid() && bodies.IsAdded(id) && bodies.GetMotionType(id) == JPH::EMotionType::Dynamic)
            {
                bodies.ActivateBody(id);
            }
        }
    }

    void dropConstraint(JointRecord& record)
    {
        if (!record.constraint)
        {
            return;
        }
        m_system.RemoveConstraint(record.constraint);
        record.constraint = nullptr;
        wakeJointBodies(record);
        if (record.noCollide)
        {
            const auto pair = m_noCollide.find(triggerPairKey(record.first, record.second));
            if (pair != m_noCollide.end() && --pair->second <= 0)
            {
                m_noCollide.erase(pair);
            }
            record.noCollide = false;
        }
        record.first = JPH::BodyID();
        record.second = JPH::BodyID();
    }

    // Before a body leaves the world: a constraint must not outlive either of its bodies.
    void dropJointsOf(JPH::BodyID id)
    {
        for (auto& entry : m_joints)
        {
            JointRecord& record = entry.second;
            if (record.constraint && (record.first == id || record.second == id))
            {
                dropConstraint(record);
                record.wait = 0;
            }
        }
    }

    void applyMotor(const Joint& joint, JointRecord& record)
    {
        if (!record.constraint)
        {
            return;
        }
        const JPH::EMotorState state = joint.motor() == Joint::Motor::Velocity
            ? JPH::EMotorState::Velocity
            : (joint.motor() == Joint::Motor::Position ? JPH::EMotorState::Position : JPH::EMotorState::Off);
        if (record.kind == Joint::Kind::Hinge)
        {
            auto* hinge = static_cast<JPH::HingeConstraint*>(record.constraint.GetPtr());
            hinge->SetMotorState(state);
            hinge->SetTargetAngularVelocity(joint.motorTarget() * kDegToRad);
            hinge->SetTargetAngle(joint.motorTarget() * kDegToRad);
        }
        else if (record.kind == Joint::Kind::Slider)
        {
            auto* slider = static_cast<JPH::SliderConstraint*>(record.constraint.GetPtr());
            slider->SetMotorState(state);
            slider->SetTargetVelocity(joint.motorTarget());
            slider->SetTargetPosition(joint.motorTarget());
        }
        else
        {
            return;
        }
        if (state != JPH::EMotorState::Off)
        {
            wakeJointBodies(record);
        }
    }

    // False when the joint cannot be made now. A body that is not there yet is not an
    // error; a joint that can never be made says why, once.
    bool buildJoint(Joint& joint, JointRecord& record)
    {
        Node* node = joint.node();
        if (!node)
        {
            return false;
        }
        const auto refuse = [&](const std::string& why) {
            if (!record.errorLogged)
            {
                logError("Joint '%s': %s", node->name().c_str(), why.c_str());
                record.errorLogged = true;
            }
            return false;
        };
        Collider* own = firstCollider(*node);
        if (!own)
        {
            return refuse("its node has no collider");
        }
        Node* otherNode = nullptr;
        Collider* other = nullptr;
        if (!joint.other().empty())
        {
            otherNode = findJointOther(*node, joint.other());
            if (!otherNode)
            {
                return refuse("no node '" + joint.other() + "'");
            }
            if (otherNode == node)
            {
                return refuse("the other node is its own");
            }
            other = firstCollider(*otherNode);
            if (!other)
            {
                return refuse("node '" + joint.other() + "' has no collider");
            }
        }
        const auto ownBody = m_bodies.find(own);
        if (ownBody == m_bodies.end() || m_parked.count(own) != 0)
        {
            return false;
        }
        JPH::BodyID otherId;
        if (other)
        {
            const auto otherBody = m_bodies.find(other);
            if (otherBody == m_bodies.end() || m_parked.count(other) != 0)
            {
                return false;
            }
            otherId = otherBody->second;
        }
        const JPH::BodyID ownId = ownBody->second;
        JPH::BodyInterface& bodies = m_system.GetBodyInterfaceNoLock();
        const bool ownDynamic = bodies.GetMotionType(ownId) == JPH::EMotionType::Dynamic;
        const bool otherDynamic = other && bodies.GetMotionType(otherId) == JPH::EMotionType::Dynamic;
        if (!ownDynamic && !otherDynamic)
        {
            return refuse("neither body is dynamic");
        }

        const JPH::RMat44 firstWorld = other ? bodies.GetWorldTransform(otherId) : JPH::RMat44::sIdentity();
        const JPH::RMat44 secondWorld = bodies.GetWorldTransform(ownId);
        if (!record.captured)
        {
            const Matrix4& nodeWorld = node->worldMatrix();
            const JPH::Vec3 anchor = worldPoint(nodeWorld, joint.anchor());
            const JPH::Vec3 axis = worldAxis(nodeWorld, joint.axis());
            const JPH::Vec3 normal = axis.GetNormalizedPerpendicular();
            JPH::Vec3 otherAnchor = anchor;
            if (joint.kind() == Joint::Kind::Distance)
            {
                otherAnchor = otherNode
                    ? worldPoint(otherNode->worldMatrix(), joint.otherAnchor())
                    : physics::toJolt(joint.otherAnchor());
            }
            const JPH::RMat44 firstInverse = firstWorld.InversedRotationTranslation();
            const JPH::RMat44 secondInverse = secondWorld.InversedRotationTranslation();
            record.pointFirst = JPH::Vec3(firstInverse * otherAnchor);
            record.axisFirst = firstInverse.Multiply3x3(axis);
            record.normalFirst = firstInverse.Multiply3x3(normal);
            record.pointSecond = JPH::Vec3(secondInverse * anchor);
            record.axisSecond = secondInverse.Multiply3x3(axis);
            record.normalSecond = secondInverse.Multiply3x3(normal);
            record.captured = true;
        }
        const JPH::RVec3 point1 = firstWorld * record.pointFirst;
        const JPH::Vec3 axis1 = firstWorld.Multiply3x3(record.axisFirst).Normalized();
        const JPH::Vec3 normal1 = firstWorld.Multiply3x3(record.normalFirst).Normalized();
        const JPH::RVec3 point2 = secondWorld * record.pointSecond;
        const JPH::Vec3 axis2 = secondWorld.Multiply3x3(record.axisSecond).Normalized();
        const JPH::Vec3 normal2 = secondWorld.Multiply3x3(record.normalSecond).Normalized();

        JPH::SpringSettings spring;
        spring.mMode = JPH::ESpringMode::FrequencyAndDamping;
        spring.mFrequency = joint.springFrequency();
        spring.mDamping = joint.springDamping();
        const float low = std::min(joint.limitMin(), 0.f);
        const float high = std::max(joint.limitMax(), 0.f);

        const JPH::BodyLockInterface& locks = m_system.GetBodyLockInterfaceNoLock();
        JPH::Body* second = locks.TryGetBody(ownId);
        JPH::Body* first = other ? locks.TryGetBody(otherId) : &JPH::Body::sFixedToWorld;
        if (!first || !second)
        {
            return false;
        }

        JPH::Ref<JPH::TwoBodyConstraint> made;
        switch (joint.kind())
        {
        case Joint::Kind::Fixed:
        {
            JPH::FixedConstraintSettings settings;
            settings.mPoint1 = point1;
            settings.mAxisX1 = axis1;
            settings.mAxisY1 = normal1;
            settings.mPoint2 = point2;
            settings.mAxisX2 = axis2;
            settings.mAxisY2 = normal2;
            made = settings.Create(*first, *second);
            break;
        }
        case Joint::Kind::Hinge:
        {
            JPH::HingeConstraintSettings settings;
            settings.mPoint1 = point1;
            settings.mHingeAxis1 = axis1;
            settings.mNormalAxis1 = normal1;
            settings.mPoint2 = point2;
            settings.mHingeAxis2 = axis2;
            settings.mNormalAxis2 = normal2;
            if (joint.limits())
            {
                settings.mLimitsMin = std::max(low, -180.f) * kDegToRad;
                settings.mLimitsMax = std::min(high, 180.f) * kDegToRad;
                settings.mLimitsSpringSettings = spring;
            }
            settings.mMaxFrictionTorque = joint.friction();
            if (joint.motorForce() > 0.f)
            {
                settings.mMotorSettings.SetTorqueLimit(joint.motorForce());
            }
            made = settings.Create(*first, *second);
            break;
        }
        case Joint::Kind::Ball:
        {
            JPH::PointConstraintSettings settings;
            settings.mPoint1 = point1;
            settings.mPoint2 = point2;
            made = settings.Create(*first, *second);
            break;
        }
        case Joint::Kind::Cone:
        {
            JPH::SwingTwistConstraintSettings settings;
            settings.mPosition1 = point1;
            settings.mTwistAxis1 = axis1;
            settings.mPlaneAxis1 = normal1;
            settings.mPosition2 = point2;
            settings.mTwistAxis2 = axis2;
            settings.mPlaneAxis2 = normal2;
            settings.mNormalHalfConeAngle = joint.swing() * kDegToRad;
            settings.mPlaneHalfConeAngle = joint.swing() * kDegToRad;
            settings.mTwistMinAngle = (joint.limits() ? std::max(low, -180.f) : -180.f) * kDegToRad;
            settings.mTwistMaxAngle = (joint.limits() ? std::min(high, 180.f) : 180.f) * kDegToRad;
            settings.mMaxFrictionTorque = joint.friction();
            made = settings.Create(*first, *second);
            break;
        }
        case Joint::Kind::Slider:
        {
            JPH::SliderConstraintSettings settings;
            settings.mPoint1 = point1;
            settings.mSliderAxis1 = axis1;
            settings.mNormalAxis1 = normal1;
            settings.mPoint2 = point2;
            settings.mSliderAxis2 = axis2;
            settings.mNormalAxis2 = normal2;
            if (joint.limits())
            {
                settings.mLimitsMin = low;
                settings.mLimitsMax = high;
                settings.mLimitsSpringSettings = spring;
            }
            settings.mMaxFrictionForce = joint.friction();
            if (joint.motorForce() > 0.f)
            {
                settings.mMotorSettings.SetForceLimit(joint.motorForce());
            }
            made = settings.Create(*first, *second);
            break;
        }
        case Joint::Kind::Distance:
        {
            JPH::DistanceConstraintSettings settings;
            settings.mPoint1 = point1;
            settings.mPoint2 = point2;
            if (joint.limits())
            {
                settings.mMinDistance = std::max(0.f, joint.limitMin());
                settings.mMaxDistance = std::max(settings.mMinDistance, joint.limitMax());
            }
            settings.mLimitsSpringSettings = spring;
            made = settings.Create(*first, *second);
            break;
        }
        }
        if (!made)
        {
            return false;
        }
        record.constraint = made;
        record.kind = joint.kind();
        record.first = otherId;
        record.second = ownId;
        m_system.AddConstraint(made);
        if (other && !joint.collide())
        {
            ++m_noCollide[triggerPairKey(otherId, ownId)];
            record.noCollide = true;
        }
        applyMotor(joint, record);
        wakeJointBodies(record);
        record.errorLogged = false;
        return true;
    }

    // After a tick: a joint asked to hold more than its break force is taken out. The force is
    // the one that keeps the anchors together (the impulse of the tick over its time), not the
    // torque. The node is told after every joint is looked at: a handler may change joints.
    void breakJoints(float dt)
    {
        std::vector<Joint*> broke;
        for (auto& entry : m_joints)
        {
            Joint* joint = entry.first;
            JointRecord& record = entry.second;
            if (!record.constraint || joint->breakForce() <= 0.f)
            {
                continue;
            }
            const JPH::TwoBodyConstraint* made = record.constraint.GetPtr();
            float impulse = 0.f;
            switch (record.kind)
            {
            case Joint::Kind::Fixed:
                impulse = static_cast<const JPH::FixedConstraint*>(made)->GetTotalLambdaPosition().Length();
                break;
            case Joint::Kind::Hinge:
                impulse = static_cast<const JPH::HingeConstraint*>(made)->GetTotalLambdaPosition().Length();
                break;
            case Joint::Kind::Ball:
                impulse = static_cast<const JPH::PointConstraint*>(made)->GetTotalLambdaPosition().Length();
                break;
            case Joint::Kind::Cone:
                impulse = static_cast<const JPH::SwingTwistConstraint*>(made)->GetTotalLambdaPosition().Length();
                break;
            case Joint::Kind::Slider:
            {
                const auto lambda = static_cast<const JPH::SliderConstraint*>(made)->GetTotalLambdaPosition();
                impulse = std::sqrt(lambda[0] * lambda[0] + lambda[1] * lambda[1]);
                break;
            }
            case Joint::Kind::Distance:
                impulse = std::fabs(static_cast<const JPH::DistanceConstraint*>(made)->GetTotalLambdaPosition());
                break;
            }
            if (impulse / dt > joint->breakForce())
            {
                dropConstraint(record);
                record.broken = true;
                broke.push_back(joint);
            }
        }
        for (Joint* joint : broke)
        {
            Node* node = joint->node();
            if (!node)
            {
                continue;
            }
            int index = 0;
            for (const auto& object : node->objects())
            {
                if (object.get() == joint)
                {
                    break;
                }
                index += (object && object->asJoint()) ? 1 : 0;
            }
            node->local().publish("jointBroken", EventArgs().set("joint", index));
        }
    }

    // Once per prepare, after the bodies are where their nodes are. Not simulating, there are
    // no joints, and the next play takes the pose of that moment as the rest pose.
    void updateJoints(bool simulate)
    {
        if (m_joints.empty())
        {
            return;
        }
        if (!simulate)
        {
            for (auto& entry : m_joints)
            {
                dropConstraint(entry.second);
                entry.second.captured = false;
                entry.second.broken = false;
                entry.second.wait = 0;
            }
            return;
        }
        for (auto& entry : m_joints)
        {
            JointRecord& record = entry.second;
            if (record.constraint || record.broken)
            {
                continue;
            }
            if (record.wait > 0)
            {
                --record.wait;
                continue;
            }
            if (!buildJoint(*entry.first, record))
            {
                record.wait = 20;
            }
        }
    }


    // A vehicle as the world has it (Vehicle.h): Jolt's vehicle constraint on the chassis
    // body, which is also a step listener, and what is needed to show its wheels. The rest
    // rotation of each wheel node is taken once per play, so a vehicle made again in the
    // middle of it does not take a wheel that is already turned as its rest.
    struct VehicleRecord
    {
        JPH::Ref<JPH::VehicleConstraint> constraint;
        JPH::RefConst<JPH::VehicleCollisionTester> tester;
        // The tester keeps a pointer to it.
        std::shared_ptr<JPH::BodyFilter> wheelFilter;
        JPH::BodyID body;
        // The body's shape before the centre of mass was moved; null when it was not.
        JPH::RefConst<JPH::Shape> plainShape;
        bool restCaptured = false;
        std::vector<quaternion> restRotations;
        std::vector<Node*> wheelNodes;
        const Scene* nodesScene = nullptr;
        std::uint64_t nodesVersion = 0;
        bool nodesResolved = false;
        // Suspension length (metres), steer (radians) and spin (radians, not wrapped) before
        // and after the last tick.
        std::vector<float> previousLength;
        std::vector<float> currentLength;
        std::vector<float> previousSteer;
        std::vector<float> currentSteer;
        std::vector<float> previousSpin;
        std::vector<float> currentSpin;
        std::vector<float> lastAngle;
        bool errorLogged = false;
        int wait = 0;
    };
    std::unordered_map<Vehicle*, VehicleRecord> m_vehicles;

    // Puts a shape on a body and keeps the mass it had. A joint keeps its anchor measured from
    // the centre of mass of the body, so the joints of this one are told how far it went:
    // their anchors stay where they are in the body. The inertia is the new shape's, or that
    // of `inertiaOf` when one is given.
    void swapBodyShape(JPH::BodyID id, const JPH::Shape* shape, const JPH::Shape* inertiaOf = nullptr)
    {
        JPH::BodyInterface& bodies = m_system.GetBodyInterfaceNoLock();
        JPH::Body* body = m_system.GetBodyLockInterfaceNoLock().TryGetBody(id);
        if (!body || !shape)
        {
            return;
        }
        JPH::MotionProperties* motion = body->GetMotionPropertiesUnchecked();
        const float inverseMass = motion ? motion->GetInverseMass() : 0.f;
        const JPH::Vec3 centreBefore = body->GetShape()->GetCenterOfMass();
        bodies.SetShape(id, shape, false, JPH::EActivation::DontActivate);
        if (motion && inverseMass > 0.f)
        {
            JPH::MassProperties mass = (inertiaOf ? inertiaOf : shape)->GetMassProperties();
            mass.ScaleToMass(1.f / inverseMass);
            motion->SetMassProperties(motion->GetAllowedDOFs(), mass);
        }
        const JPH::Vec3 moved = shape->GetCenterOfMass() - centreBefore;
        if (moved.LengthSq() > 0.f)
        {
            for (auto& entry : m_joints)
            {
                JointRecord& joint = entry.second;
                if (joint.constraint && (joint.first == id || joint.second == id))
                {
                    joint.constraint->NotifyShapeChanged(id, moved);
                }
            }
        }
    }

    void dropVehicle(VehicleRecord& record)
    {
        if (!record.constraint)
        {
            return;
        }
        m_system.RemoveStepListener(record.constraint.GetPtr());
        m_system.RemoveConstraint(record.constraint);
        record.constraint = nullptr;
        record.tester = nullptr;
        JPH::BodyInterface& bodies = m_system.GetBodyInterfaceNoLock();
        const bool there = !record.body.IsInvalid() && bodies.IsAdded(record.body);
        if (record.plainShape && there)
        {
            swapBodyShape(record.body, record.plainShape.GetPtr());
        }
        record.plainShape = nullptr;
        if (there && bodies.GetMotionType(record.body) == JPH::EMotionType::Dynamic)
        {
            bodies.ActivateBody(record.body);
        }
        record.body = JPH::BodyID();
    }

    // Before a body leaves the world: the constraint must not outlive its chassis.
    void dropVehiclesOf(JPH::BodyID id)
    {
        for (auto& entry : m_vehicles)
        {
            VehicleRecord& record = entry.second;
            if (record.constraint && record.body == id)
            {
                dropVehicle(record);
                record.wait = 0;
            }
        }
    }

    // The wheel nodes are looked up again when the scene changed shape: one may be gone.
    void resolveWheelNodes(Vehicle& vehicle, VehicleRecord& record)
    {
        Node* node = vehicle.node();
        const Scene* scene = node ? node->scene() : nullptr;
        const std::uint64_t version = scene ? scene->structureVersion() : 0;
        const std::size_t count = vehicle.wheels().size();
        if (record.nodesResolved && scene && record.nodesScene == scene && record.nodesVersion == version &&
            record.wheelNodes.size() == count)
        {
            return;
        }
        record.wheelNodes.assign(count, nullptr);
        for (std::size_t i = 0; node && i < count; ++i)
        {
            record.wheelNodes[i] = vehicle.wheelNode(static_cast<int>(i));
        }
        record.nodesScene = scene;
        record.nodesVersion = version;
        record.nodesResolved = scene != nullptr;
    }

    // False when the vehicle cannot be made now. A body that is not there yet is not an
    // error; a vehicle that can never be made says why, once.
    bool buildVehicle(Vehicle& vehicle, VehicleRecord& record)
    {
        Node* node = vehicle.node();
        if (!node)
        {
            return false;
        }
        const auto refuse = [&](const char* why) {
            if (!record.errorLogged)
            {
                logError("Vehicle '%s': %s", node->name().c_str(), why);
                record.errorLogged = true;
            }
            return false;
        };
        Collider* own = firstCollider(*node);
        if (!own)
        {
            return refuse("its node has no collider");
        }
        const std::vector<VehicleWheel>& wheels = vehicle.wheels();
        if (wheels.empty())
        {
            return refuse("it has no wheels");
        }
        const auto ownBody = m_bodies.find(own);
        if (ownBody == m_bodies.end() || m_parked.count(own) != 0)
        {
            return false;
        }
        const JPH::BodyID id = ownBody->second;
        JPH::BodyInterface& bodies = m_system.GetBodyInterfaceNoLock();
        if (bodies.GetMotionType(id) != JPH::EMotionType::Dynamic)
        {
            return refuse("its collider is not dynamic");
        }
        const Matrix4& nodeWorld = node->worldMatrix();
        const WorldPose nodePose = decomposeWorld(nodeWorld);
        if (!nodePose.valid)
        {
            return false;
        }

        // The centre of mass first: the constraint reads the body as it is when it is made.
        const vector3 shift = vehicle.centerOfMass();
        if (shift.x != 0.f || shift.y != 0.f || shift.z != 0.f)
        {
            JPH::Body* plain = m_system.GetBodyLockInterfaceNoLock().TryGetBody(id);
            if (!plain)
            {
                return false;
            }
            const JPH::Quat bodyRotation = bodies.GetRotation(id);
            const JPH::Vec3 offset =
                bodyRotation.Conjugated() * physics::toJolt(nodePose.rotation.rotate(shift));
            record.plainShape = plain->GetShape();
            const JPH::Ref<JPH::Shape> moved = new JPH::OffsetCenterOfMassShape(record.plainShape.GetPtr(), offset);
            // The shape with its centre moved counts its inertia from the new centre, which is
            // more than the collider's own; with keepInertia it stays the collider's.
            swapBodyShape(id, moved.GetPtr(), vehicle.keepInertia() ? record.plainShape.GetPtr() : nullptr);
        }

        JPH::Body* body = m_system.GetBodyLockInterfaceNoLock().TryGetBody(id);
        if (!body)
        {
            return false;
        }
        const JPH::RMat44 bodyInverse = bodies.GetWorldTransform(id).InversedRotationTranslation();
        const JPH::Vec3 up = bodyInverse.Multiply3x3(worldAxis(nodeWorld, vector3{0.f, 1.f, 0.f})).Normalized();
        const JPH::Vec3 forward = bodyInverse.Multiply3x3(worldAxis(nodeWorld, vector3{0.f, 0.f, -1.f})).Normalized();

        JPH::VehicleConstraintSettings settings;
        settings.mUp = up;
        settings.mForward = forward;
        settings.mMaxPitchRollAngle = vehicle.maxTilt() * kDegToRad;
        for (const VehicleWheel& wheel : wheels)
        {
            JPH::Ref<JPH::WheelSettingsWV> made = new JPH::WheelSettingsWV;
            const JPH::Vec3 centre = JPH::Vec3(bodyInverse * worldPoint(nodeWorld, wheel.position));
            made->mPosition = centre + up * wheel.suspensionUp;
            made->mSuspensionDirection = -up;
            made->mSteeringAxis = up;
            made->mWheelUp = up;
            made->mWheelForward = forward;
            made->mSuspensionMinLength = 0.f;
            made->mSuspensionMaxLength = wheel.suspensionUp + wheel.suspensionDown;
            made->mSuspensionSpring.mMode = JPH::ESpringMode::FrequencyAndDamping;
            made->mSuspensionSpring.mFrequency = wheel.springFrequency;
            made->mSuspensionSpring.mDamping = wheel.springDamping;
            made->mRadius = wheel.radius;
            made->mWidth = wheel.width;
            made->mMaxSteerAngle = wheel.steer * kDegToRad;
            made->mMaxBrakeTorque = wheel.brakeTorque;
            made->mMaxHandBrakeTorque = wheel.handBrakeTorque;
            for (auto& point : made->mLongitudinalFriction.mPoints)
            {
                point.mY *= wheel.grip;
            }
            for (auto& point : made->mLateralFriction.mPoints)
            {
                point.mY *= wheel.grip;
            }
            settings.mWheels.push_back(made.GetPtr());
        }

        JPH::Ref<JPH::WheeledVehicleControllerSettings> controller = new JPH::WheeledVehicleControllerSettings;
        controller->mEngine.mMaxTorque = vehicle.maxTorque();
        controller->mEngine.mMinRPM = vehicle.minRpm();
        controller->mEngine.mMaxRPM = std::max(vehicle.maxRpm(), vehicle.minRpm() + 1.f);
        controller->mTransmission.mMode =
            vehicle.automatic() ? JPH::ETransmissionMode::Auto : JPH::ETransmissionMode::Manual;
        controller->mTransmission.mGearRatios.clear();
        for (const float ratio : vehicle.gearRatios())
        {
            controller->mTransmission.mGearRatios.push_back(ratio);
        }
        controller->mTransmission.mReverseGearRatios.clear();
        controller->mTransmission.mReverseGearRatios.push_back(-vehicle.reverseRatio());
        controller->mTransmission.mShiftUpRPM = vehicle.shiftUpRpm();
        controller->mTransmission.mShiftDownRPM = std::min(vehicle.shiftDownRpm(), vehicle.shiftUpRpm());

        // Axles: a wheel left of the middle and one right of it at the same place along the
        // vehicle. A pair shares an anti-roll bar, and a differential when either is driven;
        // a driven wheel with no partner has a differential of its own.
        const int count = static_cast<int>(wheels.size());
        std::vector<int> partner(static_cast<std::size_t>(count), -1);
        for (int i = 0; i < count; ++i)
        {
            if (partner[static_cast<std::size_t>(i)] >= 0)
            {
                continue;
            }
            const VehicleWheel& a = wheels[static_cast<std::size_t>(i)];
            for (int j = i + 1; j < count; ++j)
            {
                const VehicleWheel& b = wheels[static_cast<std::size_t>(j)];
                if (partner[static_cast<std::size_t>(j)] < 0 && a.position.x * b.position.x < 0.f &&
                    std::fabs(a.position.z - b.position.z) < std::max(a.radius, b.radius))
                {
                    partner[static_cast<std::size_t>(i)] = j;
                    partner[static_cast<std::size_t>(j)] = i;
                    break;
                }
            }
        }
        for (int i = 0; i < count; ++i)
        {
            const int other = partner[static_cast<std::size_t>(i)];
            if (other >= 0 && other < i)
            {
                continue;
            }
            const VehicleWheel& a = wheels[static_cast<std::size_t>(i)];
            if (other < 0)
            {
                if (a.driven)
                {
                    JPH::VehicleDifferentialSettings differential;
                    differential.mLeftWheel = i;
                    differential.mRightWheel = -1;
                    differential.mLeftRightSplit = 0.f;
                    differential.mDifferentialRatio = vehicle.differentialRatio();
                    differential.mLimitedSlipRatio = vehicle.limitedSlip();
                    controller->mDifferentials.push_back(differential);
                }
                continue;
            }
            const VehicleWheel& b = wheels[static_cast<std::size_t>(other)];
            const int left = a.position.x < 0.f ? i : other;
            const int right = left == i ? other : i;
            if (vehicle.antiRoll() > 0.f)
            {
                JPH::VehicleAntiRollBar bar;
                bar.mLeftWheel = left;
                bar.mRightWheel = right;
                bar.mStiffness = vehicle.antiRoll();
                settings.mAntiRollBars.push_back(bar);
            }
            if (a.driven || b.driven)
            {
                const bool leftDriven = wheels[static_cast<std::size_t>(left)].driven;
                const bool rightDriven = wheels[static_cast<std::size_t>(right)].driven;
                JPH::VehicleDifferentialSettings differential;
                differential.mLeftWheel = leftDriven ? left : -1;
                differential.mRightWheel = rightDriven ? right : -1;
                differential.mLeftRightSplit = leftDriven && rightDriven ? 0.5f : (leftDriven ? 0.f : 1.f);
                differential.mDifferentialRatio = vehicle.differentialRatio();
                differential.mLimitedSlipRatio = vehicle.limitedSlip();
                controller->mDifferentials.push_back(differential);
            }
        }
        for (JPH::VehicleDifferentialSettings& differential : controller->mDifferentials)
        {
            differential.mEngineTorqueRatio = 1.f / static_cast<float>(controller->mDifferentials.size());
        }
        settings.mController = controller.GetPtr();

        JPH::Ref<JPH::VehicleConstraint> made = new JPH::VehicleConstraint(*body, settings);
        const JPH::ObjectLayer layer = physics::objectLayerFromMask(own->layer());
        JPH::Ref<JPH::VehicleCollisionTester> tester;
        if (vehicle.wheelCast() == Vehicle::WheelCast::Ray)
        {
            tester = new JPH::VehicleCollisionTesterRay(layer);
        }
        else
        {
            tester = new JPH::VehicleCollisionTesterCastCylinder(layer);
        }
        record.wheelFilter = std::make_shared<WheelBodyFilter>(id);
        tester->SetBodyFilter(record.wheelFilter.get());
        record.tester = tester.GetPtr();
        made->SetVehicleCollisionTester(record.tester.GetPtr());
        m_system.AddConstraint(made);
        m_system.AddStepListener(made.GetPtr());
        record.constraint = made;
        record.body = id;

        const std::size_t wheelCount = wheels.size();
        resolveWheelNodes(vehicle, record);
        if (!record.restCaptured || record.restRotations.size() != wheelCount)
        {
            record.restRotations.assign(wheelCount, quaternion::identity());
            for (std::size_t i = 0; i < wheelCount; ++i)
            {
                if (const Node* wheelNode = record.wheelNodes[i])
                {
                    const WorldPose wheelPose = decomposeWorld(wheelNode->worldMatrix());
                    if (wheelPose.valid)
                    {
                        record.restRotations[i] = (nodePose.rotation.conjugated() * wheelPose.rotation).normalized();
                    }
                }
            }
            record.restCaptured = true;
        }
        record.previousLength.assign(wheelCount, 0.f);
        record.currentLength.assign(wheelCount, 0.f);
        for (std::size_t i = 0; i < wheelCount; ++i)
        {
            // Until the first tick the wheel is shown where it is modelled.
            record.previousLength[i] = wheels[i].suspensionUp;
            record.currentLength[i] = wheels[i].suspensionUp;
        }
        record.previousSteer.assign(wheelCount, 0.f);
        record.currentSteer.assign(wheelCount, 0.f);
        record.previousSpin.assign(wheelCount, 0.f);
        record.currentSpin.assign(wheelCount, 0.f);
        record.lastAngle.assign(wheelCount, 0.f);
        bodies.ActivateBody(id);
        record.errorLogged = false;
        return true;
    }

    // Once per prepare, after the bodies are where their nodes are. Not simulating, there
    // are no vehicles.
    void updateVehicles(bool simulate)
    {
        if (m_vehicles.empty())
        {
            return;
        }
        if (!simulate)
        {
            for (auto& entry : m_vehicles)
            {
                dropVehicle(entry.second);
                entry.second.restCaptured = false;
                entry.second.wait = 0;
            }
            return;
        }
        for (auto& entry : m_vehicles)
        {
            VehicleRecord& record = entry.second;
            if (record.constraint)
            {
                continue;
            }
            if (record.wait > 0)
            {
                --record.wait;
                continue;
            }
            if (!buildVehicle(*entry.first, record))
            {
                record.wait = 20;
            }
        }
    }

    // Before a tick: what the driver does goes to the controller.
    void driveVehicles()
    {
        JPH::BodyInterface& bodies = m_system.GetBodyInterfaceNoLock();
        for (auto& entry : m_vehicles)
        {
            const Vehicle& vehicle = *entry.first;
            VehicleRecord& record = entry.second;
            if (!record.constraint)
            {
                continue;
            }
            auto* controller = static_cast<JPH::WheeledVehicleController*>(record.constraint->GetController());
            controller->SetDriverInput(vehicle.throttle(), vehicle.steer(), vehicle.brake(), vehicle.handBrake());
            if (!vehicle.automatic())
            {
                controller->GetTransmission().Set(vehicle.m_gear, 1.f);
            }
            if (vehicle.throttle() != 0.f || vehicle.steer() != 0.f)
            {
                bodies.ActivateBody(record.body);
            }
        }
    }

    // After a tick: where every wheel is, for drawing between this tick and the next.
    void sampleVehicles()
    {
        constexpr float kTwoPi = 6.28318530717959f;
        for (auto& entry : m_vehicles)
        {
            VehicleRecord& record = entry.second;
            if (!record.constraint)
            {
                continue;
            }
            const JPH::Wheels& wheels = record.constraint->GetWheels();
            const std::size_t count = std::min(wheels.size(), record.currentLength.size());
            for (std::size_t i = 0; i < count; ++i)
            {
                const JPH::Wheel* wheel = wheels[i];
                record.previousLength[i] = record.currentLength[i];
                record.previousSteer[i] = record.currentSteer[i];
                record.previousSpin[i] = record.currentSpin[i];
                record.currentLength[i] = wheel->GetSuspensionLength();
                record.currentSteer[i] = wheel->GetSteerAngle();
                // The angle wraps at a full turn; the spin does not, so it can be blended.
                float delta = wheel->GetRotationAngle() - record.lastAngle[i];
                if (delta > kTwoPi * 0.5f)
                {
                    delta -= kTwoPi;
                }
                else if (delta < -kTwoPi * 0.5f)
                {
                    delta += kTwoPi;
                }
                record.lastAngle[i] = wheel->GetRotationAngle();
                record.currentSpin[i] += delta;
                if (std::fabs(record.currentSpin[i]) > 1024.f * kTwoPi)
                {
                    const float turns = std::floor(record.currentSpin[i] / kTwoPi) * kTwoPi;
                    record.currentSpin[i] -= turns;
                    record.previousSpin[i] -= turns;
                }
            }
        }
    }

    // Moves and turns the node of every wheel that has one. alpha is how far the drawn frame
    // is between the last two ticks; the chassis node already wears the pose of that moment.
    void poseVehicleWheels(float alpha)
    {
        for (auto& entry : m_vehicles)
        {
            Vehicle& vehicle = *entry.first;
            VehicleRecord& record = entry.second;
            Node* node = vehicle.node();
            if (!record.constraint || !node)
            {
                continue;
            }
            resolveWheelNodes(vehicle, record);
            const std::vector<VehicleWheel>& wheels = vehicle.wheels();
            const std::size_t count =
                std::min(std::min(wheels.size(), record.wheelNodes.size()), record.currentLength.size());
            const Matrix4& world = node->worldMatrix();
            const WorldPose pose = decomposeWorld(world);
            if (!pose.valid || record.restRotations.size() < count)
            {
                continue;
            }
            const vector3 up = pose.rotation.rotate(vector3{0.f, 1.f, 0.f});
            for (std::size_t i = 0; i < count; ++i)
            {
                Node* wheelNode = record.wheelNodes[i];
                if (!wheelNode)
                {
                    continue;
                }
                const VehicleWheel& wheel = wheels[i];
                const float length =
                    record.previousLength[i] + (record.currentLength[i] - record.previousLength[i]) * alpha;
                const float steer =
                    record.previousSteer[i] + (record.currentSteer[i] - record.previousSteer[i]) * alpha;
                const float spin =
                    record.previousSpin[i] + (record.currentSpin[i] - record.previousSpin[i]) * alpha;
                const vector3 centre =
                    physics::fromJolt(worldPoint(world, wheel.position)) + up * (wheel.suspensionUp - length);
                // Steer is positive to the left, around up; rolling forward turns the top of
                // the wheel towards -Z, which is a negative turn around +X.
                const quaternion turn =
                    quaternion::fromAxisAngle(vector3{0.f, 1.f, 0.f}, steer / kDegToRad) *
                    quaternion::fromAxisAngle(vector3{1.f, 0.f, 0.f}, -spin / kDegToRad);
                applyWorldPose(*wheelNode, centre, (pose.rotation * turn * record.restRotations[i]).normalized());
            }
        }
    }


    // A ragdoll: bodies with no Collider behind them, tied by cone joints. What made it
    // (Ragdoll.h) reads their poses back and owns the id.
    struct RagdollRecord
    {
        std::vector<JPH::BodyID> bodies;
        std::vector<int> parents;
        std::vector<JPH::Ref<JPH::Constraint>> constraints;
        Node* owner = nullptr;
        bool selfCollide = false;
        // Where every part was before the last tick and after it: what is drawn is between.
        std::vector<vector3> previousPositions;
        std::vector<quaternion> previousRotations;
        std::vector<vector3> currentPositions;
        std::vector<quaternion> currentRotations;
    };
    struct RagdollBodyRef
    {
        std::uint32_t ragdoll = 0;
        int part = 0;
    };
    std::unordered_map<std::uint32_t, RagdollRecord> m_ragdolls;
    // By BodyID::GetIndexAndSequenceNumber. Changed only between steps.
    std::unordered_map<std::uint32_t, RagdollBodyRef> m_ragdollBodies;
    std::uint32_t m_nextRagdoll = 1;

    // Whether a contact with a ragdoll part is refused: part against part of the same
    // ragdoll (all of them, or only a part and its parent), and a part against the collider
    // or the character of the ragdoll's own node. `otherOwner` is the node behind the other
    // body when it is no part.
    bool ragdollRejects(JPH::BodyID first, JPH::BodyID second, Node* firstOwner, Node* secondOwner) const
    {
        const auto a = m_ragdollBodies.find(first.GetIndexAndSequenceNumber());
        const auto b = m_ragdollBodies.find(second.GetIndexAndSequenceNumber());
        const bool hasA = a != m_ragdollBodies.end();
        const bool hasB = b != m_ragdollBodies.end();
        if (!hasA && !hasB)
        {
            return false;
        }
        if (hasA && hasB)
        {
            if (a->second.ragdoll != b->second.ragdoll)
            {
                return false;
            }
            const auto record = m_ragdolls.find(a->second.ragdoll);
            if (record == m_ragdolls.end() || !record->second.selfCollide)
            {
                return true;
            }
            const std::vector<int>& parents = record->second.parents;
            return parents[static_cast<std::size_t>(a->second.part)] == b->second.part ||
                   parents[static_cast<std::size_t>(b->second.part)] == a->second.part;
        }
        const auto record = m_ragdolls.find(hasA ? a->second.ragdoll : b->second.ragdoll);
        Node* other = hasA ? secondOwner : firstOwner;
        return record != m_ragdolls.end() && other != nullptr && other == record->second.owner;
    }


    // Before a tick the pose of every ragdoll becomes its previous one; after it the bodies
    // are read again. ragdollPose gives what is between, as publishRenderPoses does for nodes.
    void sampleRagdolls(bool before)
    {
        if (m_ragdolls.empty())
        {
            return;
        }
        JPH::BodyInterface& bodies = m_system.GetBodyInterfaceNoLock();
        for (auto& entry : m_ragdolls)
        {
            RagdollRecord& record = entry.second;
            if (before)
            {
                record.previousPositions = record.currentPositions;
                record.previousRotations = record.currentRotations;
                continue;
            }
            for (std::size_t i = 0; i < record.bodies.size(); ++i)
            {
                record.currentPositions[i] = physics::fromJolt(JPH::Vec3(bodies.GetPosition(record.bodies[i])));
                record.currentRotations[i] = physics::fromJolt(bodies.GetRotation(record.bodies[i]));
            }
        }
    }

    void destroyRagdollRecord(std::uint32_t id)
    {
        const auto found = m_ragdolls.find(id);
        if (found == m_ragdolls.end())
        {
            return;
        }
        for (const JPH::Ref<JPH::Constraint>& constraint : found->second.constraints)
        {
            m_system.RemoveConstraint(constraint);
        }
        JPH::BodyInterface& bodies = m_system.GetBodyInterfaceNoLock();
        for (const JPH::BodyID body : found->second.bodies)
        {
            m_ragdollBodies.erase(body.GetIndexAndSequenceNumber());
            bodies.RemoveBody(body);
            bodies.DestroyBody(body);
        }
        m_ragdolls.erase(found);
        m_broadPhaseDirty = true;
    }

    std::uint32_t createRagdollRecord(const RagdollDesc& desc)
    {
        if (desc.parts.empty())
        {
            return 0;
        }
        const std::uint32_t id = m_nextRagdoll++;
        RagdollRecord record;
        record.owner = desc.owner;
        record.selfCollide = desc.selfCollide;
        JPH::BodyInterface& bodies = m_system.GetBodyInterfaceNoLock();
        m_broadPhase.setMotionMoving(true);
        bool full = false;
        for (const RagdollPart& part : desc.parts)
        {
            const float radius = std::max(part.radius, 0.005f);
            JPH::RefConst<JPH::Shape> shape;
            if (part.halfHeight > kCapsuleMinHalfCylinder)
            {
                shape = new JPH::CapsuleShape(part.halfHeight, radius);
            }
            else
            {
                shape = new JPH::SphereShape(radius);
            }
            JPH::BodyCreationSettings settings(
                shape.GetPtr(),
                physics::toJoltR(part.position),
                physics::toJolt(part.rotation.normalized()),
                JPH::EMotionType::Dynamic,
                physics::objectLayerFromMask(desc.layer));
            settings.mFriction = desc.friction;
            settings.mRestitution = 0.f;
            settings.mLinearDamping = 0.05f;
            // A limb left to spin freely never settles.
            settings.mAngularDamping = 0.6f;
            settings.mOverrideMassProperties = JPH::EOverrideMassProperties::CalculateInertia;
            settings.mMassPropertiesOverride.mMass = std::max(part.mass, 0.01f);
            settings.mUserData = 0;
            settings.mLinearVelocity = physics::toJolt(part.velocity);
            JPH::Body* body = bodies.CreateBody(settings);
            if (!body)
            {
                full = true;
                break;
            }
            record.bodies.push_back(body->GetID());
            record.parents.push_back(part.parent);
        }
        if (full)
        {
            logError("Ragdoll: physics world is full");
            for (const JPH::BodyID body : record.bodies)
            {
                bodies.DestroyBody(body);
            }
            return 0;
        }
        const JPH::BodyLockInterface& locks = m_system.GetBodyLockInterfaceNoLock();
        for (std::size_t i = 0; i < desc.parts.size(); ++i)
        {
            const RagdollPart& part = desc.parts[i];
            m_ragdollBodies[record.bodies[i].GetIndexAndSequenceNumber()] = {id, static_cast<int>(i)};
            if (part.parent < 0 || part.parent >= static_cast<int>(i))
            {
                continue;
            }
            JPH::Body* above = locks.TryGetBody(record.bodies[static_cast<std::size_t>(part.parent)]);
            JPH::Body* below = locks.TryGetBody(record.bodies[i]);
            if (!above || !below)
            {
                continue;
            }
            JPH::Vec3 axis = physics::toJolt(part.axis);
            axis = axis.LengthSq() > 1.0e-12f ? axis.Normalized() : JPH::Vec3::sAxisY();
            const JPH::Vec3 plane = axis.GetNormalizedPerpendicular();
            if (part.hinge)
            {
                // An elbow, a knee: it turns around the axis and no other way.
                JPH::HingeConstraintSettings hinge;
                hinge.mPoint1 = physics::toJoltR(part.joint);
                hinge.mPoint2 = hinge.mPoint1;
                hinge.mHingeAxis1 = axis;
                hinge.mHingeAxis2 = axis;
                hinge.mNormalAxis1 = plane;
                hinge.mNormalAxis2 = plane;
                hinge.mLimitsMin = std::clamp(std::min(part.hingeMin, 0.f), -180.f, 0.f) * kDegToRad;
                hinge.mLimitsMax = std::clamp(std::max(part.hingeMax, 0.f), 0.f, 180.f) * kDegToRad;
                hinge.mMaxFrictionTorque = 0.5f * std::max(part.mass, 0.01f);
                JPH::Ref<JPH::Constraint> made = hinge.Create(*above, *below);
                m_system.AddConstraint(made);
                record.constraints.push_back(made);
                continue;
            }
            JPH::SwingTwistConstraintSettings settings;
            settings.mPosition1 = physics::toJoltR(part.joint);
            settings.mPosition2 = settings.mPosition1;
            settings.mTwistAxis1 = axis;
            settings.mTwistAxis2 = axis;
            settings.mPlaneAxis1 = plane;
            settings.mPlaneAxis2 = plane;
            const float swing = std::clamp(part.swing, 0.f, 180.f) * kDegToRad;
            const float twist = std::clamp(part.twist, 0.f, 180.f) * kDegToRad;
            settings.mNormalHalfConeAngle = swing;
            settings.mPlaneHalfConeAngle = swing;
            settings.mTwistMinAngle = -twist;
            settings.mTwistMaxAngle = twist;
            // A little stiffness in every joint: a body, not a string of beads.
            settings.mMaxFrictionTorque = 0.5f * std::max(part.mass, 0.01f);
            JPH::Ref<JPH::Constraint> made = settings.Create(*above, *below);
            m_system.AddConstraint(made);
            record.constraints.push_back(made);
        }
        for (const JPH::BodyID body : record.bodies)
        {
            bodies.AddBody(body, JPH::EActivation::Activate);
        }
        for (const RagdollPart& part : desc.parts)
        {
            record.currentPositions.push_back(part.position);
            record.currentRotations.push_back(part.rotation.normalized());
        }
        record.previousPositions = record.currentPositions;
        record.previousRotations = record.currentRotations;
        m_ragdolls.emplace(id, std::move(record));
        m_broadPhaseDirty = true;
        return id;
    }

    std::unordered_set<Collider*> m_parked;
    std::unordered_map<Collider*, BuiltBody> m_built;
    std::unordered_set<Collider*> m_scaleErrors;
    std::unordered_set<const Collider*> m_nonUniformLogged;
    std::unordered_set<const Collider*> m_meshErrors;
    // For each collider whose mesh is in pieces, the shape made of each piece and the
    // content it was made of (makeCollisionParts).
    struct MeshPartShape
    {
        const Mesh* mesh = nullptr;
        std::uint32_t version = 0;
        JPH::RefConst<JPH::Shape> shape;
    };
    std::unordered_map<const Collider*, std::vector<MeshPartShape>> m_meshPartShapes;
    // The list of a collider whose body is being made again (PhysicsWorld::rebind), for
    // makeCollisionParts to take. It is nobody's once that rebind ends.
    std::vector<MeshPartShape> m_carriedParts;
    const Collider* m_carriedPartsOf = nullptr;
    std::uint64_t m_meshPiecesCooked = 0;
    std::mutex m_triggerMutex;
    std::unordered_map<std::uint64_t, TriggerContact> m_triggers;
    // The contacts of the last step (PhysicsWorld::contacts): added to by the jobs of a tick.
    // And those of all the ticks of the last frame (PhysicsWorld::frameContacts).
    std::mutex m_contactMutex;
    std::vector<PhysicsContact> m_contacts;
    std::vector<PhysicsContact> m_frameContacts;
    bool m_fullLogged = false;
    bool m_broadPhaseDirty = false;
    float m_stepRemainder = 0.f;

    // Colliders and characters found under each step root. Rebuilt only when that root's
    // scene changed shape, or when bodies were unbound or parked from outside (m_bindEpoch).
    struct RootCache
    {
        Node* root = nullptr;
        std::uint32_t rootGeneration = 0;
        const Scene* scene = nullptr;
        std::uint64_t structureVersion = 0;
        std::uint64_t bindEpoch = 0;
        bool valid = false;
        std::vector<Collider*> colliders;
        std::vector<CharacterController*> characters;
        std::vector<Joint*> joints;
        std::vector<Vehicle*> vehicles;
    };
    std::vector<RootCache> m_rootCaches;
    std::uint64_t m_bindEpoch = 0;
    bool m_interpolationLive = false;
    std::unordered_map<Node*, RenderPose> m_renderPoses;
    std::vector<DebugLine> m_debugLines;
    vector3 m_gravity{0.f, -9.81f, 0.f};
    std::unordered_map<CharacterController*, JPH::Ref<JPH::CharacterVirtual>> m_characters;
    std::unordered_set<CharacterController*> m_parkedCharacters;
    std::unordered_set<CharacterController*> m_characterWroteBack;
    std::unordered_set<const CharacterController*> m_characterScaleLogged;
    bool m_wasSimulating = false;
};

PhysicsWorld::PhysicsWorld()
{
    physics::JoltContext::acquire();
    try
    {
        m_impl = std::make_unique<Impl>();
        m_impl->m_debugRenderer = &physics::JoltContext::debugRenderer();
    }
    catch (...)
    {
        physics::JoltContext::release();
        throw;
    }
#if defined(__EMSCRIPTEN__)
    logInfo("Physics: Jolt v5.6.0, gravity (0, -9.81, 0), 1/60, single-thread");
#else
    logInfo("Physics: Jolt v5.6.0, gravity (0, -9.81, 0), 1/60, thread-pool, AVX2");
#endif
}

PhysicsWorld::~PhysicsWorld()
{
    reset();
    m_impl.reset();
    physics::JoltContext::release();
}

void PhysicsWorld::reset()
{
    if (!m_impl)
    {
        return;
    }
    ++m_impl->m_bindEpoch;
    m_impl->m_rootCaches.clear();
    while (!m_impl->m_joints.empty())
    {
        unbind(*m_impl->m_joints.begin()->first);
    }
    while (!m_impl->m_vehicles.empty())
    {
        unbind(*m_impl->m_vehicles.begin()->first);
    }
    const std::vector<Collider*> colliders = [&] {
        std::vector<Collider*> keys;
        keys.reserve(m_impl->m_bodies.size());
        for (const auto& entry : m_impl->m_bodies)
        {
            keys.push_back(entry.first);
        }
        return keys;
    }();
    for (Collider* collider : colliders)
    {
        if (collider)
        {
            unbind(*collider);
        }
    }
    const std::vector<CharacterController*> characters = [&] {
        std::vector<CharacterController*> keys;
        keys.reserve(m_impl->m_characters.size());
        for (const auto& entry : m_impl->m_characters)
        {
            keys.push_back(entry.first);
        }
        return keys;
    }();
    for (CharacterController* character : characters)
    {
        if (character)
        {
            unbind(*character);
        }
    }
    while (!m_impl->m_ragdolls.empty())
    {
        m_impl->destroyRagdollRecord(m_impl->m_ragdolls.begin()->first);
    }
    while (!m_impl->m_compounds.empty())
    {
        m_impl->destroyCompoundRecord(m_impl->m_compounds.begin()->first);
    }
    m_impl->m_contacts.clear();
    m_impl->m_frameContacts.clear();
    while (!m_impl->m_soft.empty())
    {
        m_impl->destroySoft(m_impl->m_soft.begin()->first);
    }
    m_impl->m_wasSimulating = false;
    m_impl->m_interpolationLive = false;
    m_impl->m_renderPoses.clear();
    m_impl->m_stepRemainder = 0.f;
    m_impl->m_debugLines.clear();
    m_impl->m_broadPhaseDirty = false;
}

std::uint32_t PhysicsWorld::createSoftBody(const SoftBodyDesc& desc)
{
    const std::uint32_t pointCount = static_cast<std::uint32_t>(desc.points.size());
    if (!m_impl || pointCount < 2 || ((desc.triangles.size() < 3 || !desc.trianglesMakeLengths) && desc.edges.size() < 2))
    {
        return 0;
    }
    const vector3 origin = desc.points[0];
    JPH::Ref<JPH::SoftBodySharedSettings> shared = new JPH::SoftBodySharedSettings;
    shared->mVertices.reserve(pointCount);
    for (std::uint32_t i = 0; i < pointCount; ++i)
    {
        const vector3 local = desc.points[i] - origin;
        const float inverseMass = i < desc.inverseMass.size() ? std::max(desc.inverseMass[i], 0.f) : 1.f;
        shared->mVertices.push_back(JPH::SoftBodySharedSettings::Vertex(
            JPH::Float3(local.x, local.y, local.z), JPH::Float3(0.f, 0.f, 0.f), inverseMass));
    }
    std::vector<std::uint32_t> triangles;
    for (std::size_t t = 0; t + 2 < desc.triangles.size(); t += 3)
    {
        const std::uint32_t a = desc.triangles[t];
        const std::uint32_t b = desc.triangles[t + 1];
        const std::uint32_t c = desc.triangles[t + 2];
        if (a >= pointCount || b >= pointCount || c >= pointCount || a == b || b == c || a == c)
        {
            continue;
        }
        shared->AddFace(JPH::SoftBodySharedSettings::Face(a, b, c));
        triangles.insert(triangles.end(), {a, b, c});
    }
    if (!triangles.empty() && desc.trianglesMakeLengths)
    {
        // Edges, shears and bends from the triangles.
        const JPH::SoftBodySharedSettings::VertexAttributes attributes(
            std::max(desc.stretchCompliance, 0.f),
            std::max(desc.shearCompliance, 0.f),
            std::max(desc.bendCompliance, 0.f),
            desc.limitStretch ? JPH::SoftBodySharedSettings::ELRAType::EuclideanDistance
                              : JPH::SoftBodySharedSettings::ELRAType::None,
            1.05f);
        shared->CreateConstraints(&attributes, 1, JPH::SoftBodySharedSettings::EBendType::Distance);
    }
    for (std::size_t e = 0; e + 1 < desc.edges.size(); e += 2)
    {
        const std::uint32_t a = desc.edges[e];
        const std::uint32_t b = desc.edges[e + 1];
        if (a >= pointCount || b >= pointCount || a == b)
        {
            continue;
        }
        const std::size_t index = e / 2;
        JPH::SoftBodySharedSettings::Edge edge(
            a, b, index < desc.edgeCompliance.size() ? std::max(desc.edgeCompliance[index], 0.f) : 0.f);
        const float rest = index < desc.edgeRestLength.size() ? desc.edgeRestLength[index] : 0.f;
        edge.mRestLength = rest > 0.f ? rest : std::max((desc.points[a] - desc.points[b]).length(), 1.0e-4f);
        shared->mEdgeConstraints.push_back(edge);
    }
    if (shared->mEdgeConstraints.empty())
    {
        return 0;
    }
    // The volumes are kept after each step (holdSoftVolumes), not by Jolt.
    std::vector<std::uint32_t> tetrahedra;
    std::vector<float> restVolume;
    for (std::size_t t = 0; t + 3 < desc.tetrahedra.size(); t += 4)
    {
        const std::uint32_t a = desc.tetrahedra[t];
        const std::uint32_t b = desc.tetrahedra[t + 1];
        std::uint32_t c = desc.tetrahedra[t + 2];
        std::uint32_t d = desc.tetrahedra[t + 3];
        if (a < pointCount && b < pointCount && c < pointCount && d < pointCount)
        {
            const vector3 ab = desc.points[b] - desc.points[a];
            const vector3 ac = desc.points[c] - desc.points[a];
            const vector3 ad = desc.points[d] - desc.points[a];
            float volume = dot(cross(ab, ac), ad);
            if (volume < 0.f)
            {
                std::swap(c, d);
                volume = -volume;
            }
            if (volume > 1.0e-12f)
            {
                tetrahedra.insert(tetrahedra.end(), {a, b, c, d});
                restVolume.push_back(volume);
            }
        }
    }
    shared->Optimize();

    JPH::SoftBodyCreationSettings settings(
        shared, physics::toJoltR(origin), JPH::Quat::sIdentity(), physics::objectLayerFromMask(desc.layer));
    settings.mNumIterations = static_cast<JPH::uint32>(std::clamp(desc.iterations, 1, 32));
    settings.mLinearDamping = std::max(desc.damping, 0.f);
    settings.mGravityFactor = desc.gravityScale;
    settings.mFriction = std::max(desc.friction, 0.f);
    settings.mRestitution = std::clamp(desc.restitution, 0.f, 1.f);
    settings.mVertexRadius = std::max(desc.pointRadius, 0.f);
    settings.mPressure = 0.f;
    // Nothing made of cloth or rope moves faster, and a solver that is pulled hard stays sane.
    settings.mMaxLinearVelocity = 60.f;
    // The pinned points say where the body is. Its own position stays where it was made.
    settings.mUpdatePosition = false;
    settings.mMakeRotationIdentity = true;
    settings.mAllowSleeping = true;
    settings.mFacesDoubleSided = true;
    const JPH::BodyID body =
        m_impl->m_system.GetBodyInterfaceNoLock().CreateAndAddSoftBody(settings, JPH::EActivation::Activate);
    if (body.IsInvalid())
    {
        logError("Physics: no room for another soft body");
        return 0;
    }
    const std::uint32_t id = m_impl->m_nextSoft++;
    Impl::SoftRecord record;
    record.body = body;
    record.triangles = std::move(triangles);
    record.tetrahedra = std::move(tetrahedra);
    record.restVolume = std::move(restVolume);
    record.volumeCompliance = std::max(desc.volumeCompliance, 0.f);
    record.volumePasses = desc.iterations;
    m_impl->m_soft.emplace(id, std::move(record));
    return id;
}

void PhysicsWorld::destroySoftBody(std::uint32_t id)
{
    if (m_impl)
    {
        m_impl->destroySoft(id);
    }
}

bool PhysicsWorld::softBodyAlive(std::uint32_t id) const
{
    return m_impl && id != 0 && m_impl->m_soft.find(id) != m_impl->m_soft.end();
}

void PhysicsWorld::setSoftBodyPins(
    std::uint32_t id,
    const std::uint32_t* indices,
    const vector3* positions,
    std::uint32_t count)
{
    if (!m_impl)
    {
        return;
    }
    const auto found = m_impl->m_soft.find(id);
    if (found == m_impl->m_soft.end())
    {
        return;
    }
    found->second.pinIndices.assign(indices, indices + (indices ? count : 0));
    found->second.pinPositions.assign(positions, positions + (positions ? count : 0));
}

void PhysicsWorld::setSoftBodyWind(std::uint32_t id, const vector3& velocity, float drag)
{
    if (!m_impl)
    {
        return;
    }
    const auto found = m_impl->m_soft.find(id);
    if (found != m_impl->m_soft.end())
    {
        found->second.wind = velocity;
        found->second.drag = std::max(drag, 0.f);
    }
}

bool PhysicsWorld::softBodyPoints(std::uint32_t id, std::vector<vector3>& out) const
{
    if (!m_impl)
    {
        return false;
    }
    const auto found = m_impl->m_soft.find(id);
    if (found == m_impl->m_soft.end())
    {
        return false;
    }
    JPH::RVec3 origin;
    const JPH::SoftBodyMotionProperties* motion = m_impl->softMotion(found->second, origin);
    if (!motion)
    {
        return false;
    }
    const JPH::Array<JPH::SoftBodyVertex>& vertices = motion->GetVertices();
    out.resize(vertices.size());
    for (std::size_t i = 0; i < vertices.size(); ++i)
    {
        out[i] = physics::fromJolt(JPH::Vec3(origin + vertices[i].mPosition));
    }
    return true;
}

vector3 PhysicsWorld::softBodyVelocity(std::uint32_t id) const
{
    if (!m_impl)
    {
        return {};
    }
    const auto found = m_impl->m_soft.find(id);
    JPH::RVec3 origin = JPH::RVec3::sZero();
    const JPH::SoftBodyMotionProperties* motion =
        found != m_impl->m_soft.end() ? m_impl->softMotion(found->second, origin) : nullptr;
    if (!motion)
    {
        return {};
    }
    JPH::Vec3 sum = JPH::Vec3::sZero();
    int count = 0;
    for (const JPH::SoftBodyVertex& vertex : motion->GetVertices())
    {
        if (vertex.mInvMass > 0.f)
        {
            sum += vertex.mVelocity;
            ++count;
        }
    }
    return count > 0 ? physics::fromJolt(sum / static_cast<float>(count)) : vector3{};
}

void PhysicsWorld::addSoftBodyVelocity(std::uint32_t id, const vector3& velocity)
{
    if (!m_impl)
    {
        return;
    }
    const auto found = m_impl->m_soft.find(id);
    JPH::RVec3 origin = JPH::RVec3::sZero();
    JPH::SoftBodyMotionProperties* motion =
        found != m_impl->m_soft.end() ? m_impl->softMotion(found->second, origin) : nullptr;
    if (!motion)
    {
        return;
    }
    const JPH::Vec3 added = physics::toJolt(velocity);
    for (JPH::SoftBodyVertex& vertex : motion->GetVertices())
    {
        if (vertex.mInvMass > 0.f)
        {
            vertex.mVelocity += added;
        }
    }
    m_impl->m_system.GetBodyInterfaceNoLock().ActivateBody(found->second.body);
}

void PhysicsWorld::moveSoftBody(std::uint32_t id, const Matrix4& delta)
{
    if (!m_impl)
    {
        return;
    }
    const auto found = m_impl->m_soft.find(id);
    JPH::RVec3 origin = JPH::RVec3::sZero();
    JPH::SoftBodyMotionProperties* motion =
        found != m_impl->m_soft.end() ? m_impl->softMotion(found->second, origin) : nullptr;
    if (!motion)
    {
        return;
    }
    const vector3 base = physics::fromJolt(JPH::Vec3(origin));
    const auto moved = [&](const JPH::Vec3& local) {
        const vector3 p = base + physics::fromJolt(local);
        const vector3 q{
            delta.m[0] * p.x + delta.m[4] * p.y + delta.m[8] * p.z + delta.m[12],
            delta.m[1] * p.x + delta.m[5] * p.y + delta.m[9] * p.z + delta.m[13],
            delta.m[2] * p.x + delta.m[6] * p.y + delta.m[10] * p.z + delta.m[14]};
        return physics::toJolt(q - base);
    };
    for (JPH::SoftBodyVertex& vertex : motion->GetVertices())
    {
        vertex.mPosition = moved(vertex.mPosition);
        vertex.mPreviousPosition = moved(vertex.mPreviousPosition);
        const vector3 v = physics::fromJolt(vertex.mVelocity);
        vertex.mVelocity = physics::toJolt(vector3{
            delta.m[0] * v.x + delta.m[4] * v.y + delta.m[8] * v.z,
            delta.m[1] * v.x + delta.m[5] * v.y + delta.m[9] * v.z,
            delta.m[2] * v.x + delta.m[6] * v.y + delta.m[10] * v.z});
    }
    m_impl->m_system.GetBodyInterfaceNoLock().ActivateBody(found->second.body);
}

std::weak_ptr<void> PhysicsWorld::softBodyOwner() const
{
    return m_impl ? std::weak_ptr<void>(m_impl->m_softOwner) : std::weak_ptr<void>();
}

int PhysicsWorld::softBodyCount() const
{
    return m_impl ? static_cast<int>(m_impl->m_soft.size()) : 0;
}

void PhysicsWorld::step(float dt, Node& root, bool simulate)
{
    Node* roots[1] = {&root};
    step(dt, roots, 1, simulate);
}

bool PhysicsWorld::prepareStep(Node* const* roots, int rootCount, bool simulate)
{
    // Each root keeps the colliders and characters found under it. The tree is walked and
    // everything bound again only when that root's scene changed shape (attach, detach,
    // activation, add or remove a node) or someone unbound or parked a body. A root outside
    // any scene is walked every time.
    std::vector<Impl::RootCache> caches;
    caches.reserve(static_cast<std::size_t>(std::max(rootCount, 0)));
    for (int i = 0; roots && i < rootCount; ++i)
    {
        Node* root = roots[i];
        if (!root)
        {
            continue;
        }
        Impl::RootCache cache;
        for (Impl::RootCache& old : m_impl->m_rootCaches)
        {
            if (old.root == root)
            {
                cache = std::move(old);
                old.root = nullptr;
                break;
            }
        }
        const Scene* scene = root->scene();
        const bool fresh = cache.valid && scene && cache.root == root &&
                           cache.rootGeneration == root->generation() && cache.scene == scene &&
                           cache.structureVersion == scene->structureVersion() &&
                           cache.bindEpoch == m_impl->m_bindEpoch;
        if (!fresh)
        {
            cache.colliders.clear();
            cache.characters.clear();
            cache.joints.clear();
            cache.vehicles.clear();
            eachJoint(*root, [&cache](Joint& joint) { cache.joints.push_back(&joint); });
            eachVehicle(*root, [&cache](Vehicle& vehicle) { cache.vehicles.push_back(&vehicle); });
            eachCollider(*root, [&cache](Collider& collider) { cache.colliders.push_back(&collider); });
            eachCharacter(
                *root, [&cache](CharacterController& character) { cache.characters.push_back(&character); });
            for (Collider* collider : cache.colliders)
            {
                bind(*collider);
            }
            for (CharacterController* character : cache.characters)
            {
                bind(*character);
            }
            for (Joint* joint : cache.joints)
            {
                bind(*joint);
            }
            for (Vehicle* vehicle : cache.vehicles)
            {
                bind(*vehicle);
            }
            cache.root = root;
            cache.rootGeneration = root->generation();
            cache.scene = scene;
            cache.structureVersion = scene ? scene->structureVersion() : 0;
            cache.bindEpoch = m_impl->m_bindEpoch;
            cache.valid = scene != nullptr;
        }
        caches.push_back(std::move(cache));
    }
    m_impl->m_rootCaches = std::move(caches);
    for (const Impl::RootCache& cache : m_impl->m_rootCaches)
    {
        for (Collider* collider : cache.colliders)
        {
            m_impl->syncBody(*collider, simulate);
        }
    }
    m_impl->updateJoints(simulate);
    m_impl->updateVehicles(simulate);
    if (m_impl->m_broadPhaseDirty)
    {
        m_impl->m_system.OptimizeBroadPhase();
        m_impl->m_broadPhaseDirty = false;
    }

    if (!simulate)
    {
        m_impl->pushCharactersFromNodes();
        m_impl->m_wasSimulating = false;
        m_impl->m_interpolationLive = false;
        return false;
    }
    return true;
}

void PhysicsWorld::beginSimulating()
{
    m_impl->m_interpolationLive = true;
    if (!m_impl->m_wasSimulating)
    {
        m_impl->pushCharactersFromNodes();
        m_impl->refreshCharacters();
        m_impl->m_wasSimulating = true;
    }
}

void PhysicsWorld::integrateTick()
{
    const float stepDt = kStepDt;
    m_impl->sampleRenderPoses(true);
    m_impl->sampleRagdolls(true);
    m_impl->sampleCompounds(true);
    m_impl->driveSoftBodies(stepDt);
    m_impl->driveVehicles();
#if defined(__EMSCRIPTEN__)
    JPH::JobSystem* jobs = &m_impl->m_jobSystemSingle;
#else
    JPH::JobSystem* jobs = &m_impl->m_jobSystem;
    if (m_impl->m_singleThreaded)
    {
        jobs = &m_impl->m_jobSystemSingle;
    }
#endif
    const JPH::EPhysicsUpdateError error = m_impl->m_system.Update(
        stepDt,
        1,
        &m_impl->m_tempAllocator,
        jobs);
    if (error != JPH::EPhysicsUpdateError::None)
    {
        logError("Physics update error: %d", static_cast<int>(error));
    }
    m_impl->holdSoftVolumes(stepDt);
    m_impl->breakJoints(stepDt);
    m_impl->writeBackDynamic();
    m_impl->tickCharacters(stepDt);
    m_impl->sampleRenderPoses(false);
    m_impl->sampleRagdolls(false);
    m_impl->sampleCompounds(false);
    m_impl->sampleVehicles();
    m_impl->poseVehicleWheels(1.f);
}

void PhysicsWorld::step(float dt, Node* const* roots, int rootCount, bool simulate)
{
    if (!m_impl)
    {
        return;
    }
    if (!prepareStep(roots, rootCount, simulate))
    {
        return;
    }
    if (dt <= 0.f)
    {
        return;
    }
    beginSimulating();
    m_impl->m_contacts.clear();

    dt = std::min(dt, 0.25f);
    m_impl->m_stepRemainder += dt;
    m_impl->reconcileRenderPoses();
    // A character's node holds what the last tick wrote, or what the game put there since
    // (a teleport, a turn to face something). The first tick of this step reads the node
    // again and takes the difference; only the ticks after it, in the same step, know the
    // node is their own writing. Left set from one frame to the next, the mark would throw
    // away every setPosition on a character node.
    m_impl->m_characterWroteBack.clear();

    const float stepDt = kStepDt;
    int ticks = 0;
    while (m_impl->m_stepRemainder >= stepDt && ticks < kMaxTicksPerStep)
    {
        m_impl->m_stepRemainder -= stepDt;
        integrateTick();
        ++ticks;
    }
    // A step is a frame's ticks: the two lists are the same.
    m_impl->m_frameContacts = m_impl->m_contacts;
    // The tick cap leaves the rest of a long frame unsimulated. Keeping it as debt would
    // run every later frame at the cap (fast-forward) until it drained. Drop whole ticks
    // and keep only the fraction for interpolation.
    if (m_impl->m_stepRemainder >= stepDt)
    {
        m_impl->m_stepRemainder = std::fmod(m_impl->m_stepRemainder, stepDt);
    }
}

void PhysicsWorld::sync(Node* const* roots, int rootCount, bool simulate)
{
    if (!m_impl)
    {
        return;
    }
    // A frame with no tick has no contacts of its own.
    m_impl->m_frameContacts.clear();
    prepareStep(roots, rootCount, simulate);
}

void PhysicsWorld::tick(Node* const* roots, int rootCount, bool simulate, bool sameFrame)
{
    if (!m_impl)
    {
        return;
    }
    if (!sameFrame)
    {
        m_impl->m_frameContacts.clear();
    }
    if (!prepareStep(roots, rootCount, simulate))
    {
        return;
    }
    beginSimulating();
    m_impl->m_contacts.clear();
    m_impl->reconcileRenderPoses();
    // As in step: the game may have moved a character's node since the last tick.
    m_impl->m_characterWroteBack.clear();
    integrateTick();
    m_impl->m_frameContacts.insert(m_impl->m_frameContacts.end(), m_impl->m_contacts.begin(), m_impl->m_contacts.end());
}

void PhysicsWorld::setStepRemainder(float remainder)
{
    if (!m_impl)
    {
        return;
    }
    m_impl->m_stepRemainder = std::max(0.f, std::fmod(remainder, kStepDt));
}

void PhysicsWorld::setCapacity(int maxBodies)
{
    g_worldCapacity = std::clamp(maxBodies, 1024, 65536);
}

int PhysicsWorld::capacity()
{
    return g_worldCapacity;
}

const std::vector<PhysicsContact>& PhysicsWorld::contacts() const
{
    static const std::vector<PhysicsContact> none;
    return m_impl ? m_impl->m_contacts : none;
}

const std::vector<PhysicsContact>& PhysicsWorld::frameContacts() const
{
    static const std::vector<PhysicsContact> none;
    return m_impl ? m_impl->m_frameContacts : none;
}

std::uint32_t PhysicsWorld::createCompound(const CompoundDesc& desc)
{
    return m_impl ? m_impl->createCompoundRecord(desc) : 0;
}

void PhysicsWorld::destroyCompound(std::uint32_t id)
{
    if (m_impl)
    {
        m_impl->destroyCompoundRecord(id);
    }
}

bool PhysicsWorld::compoundAlive(std::uint32_t id) const
{
    return m_impl && id != 0 && m_impl->m_compounds.find(id) != m_impl->m_compounds.end();
}

bool PhysicsWorld::compoundPose(std::uint32_t id, vector3& position, quaternion& rotation) const
{
    if (!compoundAlive(id))
    {
        return false;
    }
    const JPH::BodyInterface& bodies = m_impl->m_system.GetBodyInterfaceNoLock();
    JPH::RVec3 at;
    JPH::Quat turned;
    bodies.GetPositionAndRotation(m_impl->m_compounds.find(id)->second->body, at, turned);
    position = physics::fromJolt(at);
    rotation = physics::fromJolt(turned);
    return true;
}

bool PhysicsWorld::compoundDrawPose(std::uint32_t id, vector3& position, quaternion& rotation) const
{
    if (!compoundAlive(id))
    {
        return false;
    }
    const Impl::CompoundRecord& record = *m_impl->m_compounds.find(id)->second;
    if (!record.dynamic || !m_impl->m_interpolationLive)
    {
        return compoundPose(id, position, rotation);
    }
    // Between the last two ticks, by how far the frame is into the next one.
    const float alpha = std::clamp(m_impl->m_stepRemainder / kStepDt, 0.f, 1.f);
    position = record.previousAt + (record.currentAt - record.previousAt) * alpha;
    rotation = slerpShort(record.previousTurn, record.currentTurn, alpha);
    return true;
}

bool PhysicsWorld::compoundVelocity(std::uint32_t id, vector3& linear, vector3& angular) const
{
    if (!compoundAlive(id) || !m_impl->m_compounds.find(id)->second->dynamic)
    {
        return false;
    }
    const JPH::BodyInterface& bodies = m_impl->m_system.GetBodyInterfaceNoLock();
    JPH::Vec3 along;
    JPH::Vec3 about;
    bodies.GetLinearAndAngularVelocity(m_impl->m_compounds.find(id)->second->body, along, about);
    linear = physics::fromJolt(along);
    angular = physics::fromJolt(about);
    return true;
}

bool PhysicsWorld::setCompoundVelocity(std::uint32_t id, const vector3& linear, const vector3& angular)
{
    if (!compoundAlive(id) || !m_impl->m_compounds.find(id)->second->dynamic)
    {
        return false;
    }
    JPH::BodyInterface& bodies = m_impl->m_system.GetBodyInterfaceNoLock();
    bodies.SetLinearAndAngularVelocity(m_impl->m_compounds.find(id)->second->body, physics::toJolt(linear), physics::toJolt(angular));
    return true;
}

bool PhysicsWorld::compoundSleeping(std::uint32_t id) const
{
    if (!compoundAlive(id))
    {
        return false;
    }
    const auto& record = *m_impl->m_compounds.find(id)->second;
    return !record.dynamic || !m_impl->m_system.GetBodyInterfaceNoLock().IsActive(record.body);
}

float PhysicsWorld::compoundMass(std::uint32_t id) const
{
    if (!compoundAlive(id) || !m_impl->m_compounds.find(id)->second->dynamic)
    {
        return 0.f;
    }
    JPH::BodyLockRead lock(m_impl->m_system.GetBodyLockInterfaceNoLock(), m_impl->m_compounds.find(id)->second->body);
    if (!lock.Succeeded() || !lock.GetBody().IsDynamic())
    {
        return 0.f;
    }
    const float inverse = lock.GetBody().GetMotionProperties()->GetInverseMass();
    return inverse > 0.f ? 1.f / inverse : 0.f;
}

bool PhysicsWorld::removeCompoundPart(std::uint32_t id, std::uint32_t tag)
{
    return m_impl && m_impl->removeCompoundPartOf(id, tag);
}

int PhysicsWorld::compoundPartCount(std::uint32_t id) const
{
    return compoundAlive(id) ? m_impl->m_compounds.find(id)->second->parts : 0;
}

int PhysicsWorld::compoundCount() const
{
    return m_impl ? static_cast<int>(m_impl->m_compounds.size()) : 0;
}

std::uint32_t PhysicsWorld::createHeightSheet(const HeightSheetDesc& desc)
{
    return m_impl ? m_impl->createSheetRecord(desc) : 0;
}

bool PhysicsWorld::setHeightSheet(std::uint32_t id, const float* heights)
{
    return m_impl && m_impl->setSheetHeights(id, heights);
}

bool PhysicsWorld::isHeightSheet(std::uint32_t id) const
{
    return compoundAlive(id) && m_impl->m_compounds.find(id)->second->sheet;
}

bool PhysicsWorld::heightSheetAt(std::uint32_t id, float x, float z, float& height) const
{
    return isHeightSheet(id) && Impl::sheetHeight(*m_impl->m_compounds.find(id)->second, x, z, height);
}

int PhysicsWorld::liftOntoHeightSheet(std::uint32_t id, const float* floors)
{
    return m_impl ? m_impl->liftOntoSheet(id, floors) : 0;
}

std::uint32_t PhysicsWorld::createRagdoll(const RagdollDesc& desc)
{
    return m_impl ? m_impl->createRagdollRecord(desc) : 0;
}

void PhysicsWorld::destroyRagdoll(std::uint32_t id)
{
    if (m_impl)
    {
        m_impl->destroyRagdollRecord(id);
    }
}

bool PhysicsWorld::ragdollAlive(std::uint32_t id) const
{
    return m_impl && id != 0 && m_impl->m_ragdolls.find(id) != m_impl->m_ragdolls.end();
}

bool PhysicsWorld::ragdollPose(std::uint32_t id, std::vector<vector3>& positions, std::vector<quaternion>& rotations) const
{
    positions.clear();
    rotations.clear();
    if (!m_impl)
    {
        return false;
    }
    const auto found = m_impl->m_ragdolls.find(id);
    if (found == m_impl->m_ragdolls.end())
    {
        return false;
    }
    // Between the last two ticks, by how far the frame is into the next one.
    const Impl::RagdollRecord& record = found->second;
    float alpha = 1.f;
    if (m_impl->m_interpolationLive)
    {
        alpha = std::clamp(m_impl->m_stepRemainder / kStepDt, 0.f, 1.f);
    }
    for (std::size_t i = 0; i < record.currentPositions.size(); ++i)
    {
        const vector3& from = record.previousPositions[i];
        const vector3& to = record.currentPositions[i];
        positions.push_back(from + (to - from) * alpha);
        rotations.push_back(slerpShort(record.previousRotations[i], record.currentRotations[i], alpha));
    }
    return true;
}

void PhysicsWorld::addRagdollVelocity(std::uint32_t id, const vector3& velocity)
{
    if (!m_impl)
    {
        return;
    }
    const auto found = m_impl->m_ragdolls.find(id);
    if (found == m_impl->m_ragdolls.end())
    {
        return;
    }
    JPH::BodyInterface& bodies = m_impl->m_system.GetBodyInterfaceNoLock();
    for (const JPH::BodyID body : found->second.bodies)
    {
        bodies.SetLinearVelocity(body, bodies.GetLinearVelocity(body) + physics::toJolt(velocity));
        bodies.ActivateBody(body);
    }
}

int PhysicsWorld::ragdollCount() const
{
    return m_impl ? static_cast<int>(m_impl->m_ragdolls.size()) : 0;
}

void PhysicsWorld::bind(Joint& joint)
{
    if (!m_impl)
    {
        return;
    }
    joint.m_world = this;
    m_impl->m_joints.emplace(&joint, Impl::JointRecord{});
}

void PhysicsWorld::unbind(Joint& joint)
{
    if (m_impl)
    {
        const auto found = m_impl->m_joints.find(&joint);
        if (found != m_impl->m_joints.end())
        {
            m_impl->dropConstraint(found->second);
            m_impl->m_joints.erase(found);
        }
        ++m_impl->m_bindEpoch;
    }
    joint.m_world = nullptr;
}

void PhysicsWorld::jointChanged(Joint& joint, bool frame)
{
    if (!m_impl)
    {
        return;
    }
    const auto found = m_impl->m_joints.find(&joint);
    if (found == m_impl->m_joints.end())
    {
        return;
    }
    m_impl->dropConstraint(found->second);
    found->second.wait = 0;
    found->second.errorLogged = false;
    if (frame)
    {
        found->second.captured = false;
    }
}

void PhysicsWorld::jointMotorChanged(Joint& joint)
{
    if (!m_impl)
    {
        return;
    }
    const auto found = m_impl->m_joints.find(&joint);
    if (found != m_impl->m_joints.end())
    {
        m_impl->applyMotor(joint, found->second);
    }
}

bool PhysicsWorld::jointBuilt(const Joint& joint) const
{
    if (!m_impl)
    {
        return false;
    }
    const auto found = m_impl->m_joints.find(const_cast<Joint*>(&joint));
    return found != m_impl->m_joints.end() && found->second.constraint != nullptr;
}

bool PhysicsWorld::jointBroken(const Joint& joint) const
{
    if (!m_impl)
    {
        return false;
    }
    const auto found = m_impl->m_joints.find(const_cast<Joint*>(&joint));
    return found != m_impl->m_joints.end() && found->second.broken;
}

void PhysicsWorld::repairJoint(Joint& joint)
{
    if (!m_impl)
    {
        return;
    }
    const auto found = m_impl->m_joints.find(&joint);
    if (found != m_impl->m_joints.end() && found->second.broken)
    {
        // Mended where the bodies are now: the old rest pose may be far from it.
        found->second.broken = false;
        found->second.captured = false;
        found->second.wait = 0;
    }
}

float PhysicsWorld::jointValue(const Joint& joint) const
{
    if (!m_impl)
    {
        return 0.f;
    }
    const auto found = m_impl->m_joints.find(const_cast<Joint*>(&joint));
    if (found == m_impl->m_joints.end() || !found->second.constraint)
    {
        return 0.f;
    }
    if (found->second.kind == Joint::Kind::Hinge)
    {
        return static_cast<const JPH::HingeConstraint*>(found->second.constraint.GetPtr())->GetCurrentAngle() / kDegToRad;
    }
    if (found->second.kind == Joint::Kind::Slider)
    {
        return static_cast<const JPH::SliderConstraint*>(found->second.constraint.GetPtr())->GetCurrentPosition();
    }
    return 0.f;
}

int PhysicsWorld::jointCount() const
{
    if (!m_impl)
    {
        return 0;
    }
    int count = 0;
    for (const auto& entry : m_impl->m_joints)
    {
        count += entry.second.constraint ? 1 : 0;
    }
    return count;
}

void PhysicsWorld::bind(Vehicle& vehicle)
{
    if (!m_impl)
    {
        return;
    }
    vehicle.m_world = this;
    m_impl->m_vehicles.emplace(&vehicle, Impl::VehicleRecord{});
}

void PhysicsWorld::unbind(Vehicle& vehicle)
{
    if (m_impl)
    {
        const auto found = m_impl->m_vehicles.find(&vehicle);
        if (found != m_impl->m_vehicles.end())
        {
            m_impl->dropVehicle(found->second);
            m_impl->m_vehicles.erase(found);
        }
        ++m_impl->m_bindEpoch;
    }
    vehicle.m_world = nullptr;
}

void PhysicsWorld::vehicleChanged(Vehicle& vehicle)
{
    if (!m_impl)
    {
        return;
    }
    const auto found = m_impl->m_vehicles.find(&vehicle);
    if (found == m_impl->m_vehicles.end())
    {
        return;
    }
    m_impl->dropVehicle(found->second);
    found->second.wait = 0;
    found->second.errorLogged = false;
    found->second.nodesResolved = false;
}

bool PhysicsWorld::vehicleBuilt(const Vehicle& vehicle) const
{
    if (!m_impl)
    {
        return false;
    }
    const auto found = m_impl->m_vehicles.find(const_cast<Vehicle*>(&vehicle));
    return found != m_impl->m_vehicles.end() && found->second.constraint != nullptr;
}

int PhysicsWorld::vehicleGear(const Vehicle& vehicle) const
{
    if (m_impl)
    {
        const auto found = m_impl->m_vehicles.find(const_cast<Vehicle*>(&vehicle));
        if (found != m_impl->m_vehicles.end() && found->second.constraint)
        {
            const auto* controller =
                static_cast<const JPH::WheeledVehicleController*>(found->second.constraint->GetController());
            return controller->GetTransmission().GetCurrentGear();
        }
    }
    return vehicle.m_gear;
}

float PhysicsWorld::vehicleRpm(const Vehicle& vehicle) const
{
    if (!m_impl)
    {
        return 0.f;
    }
    const auto found = m_impl->m_vehicles.find(const_cast<Vehicle*>(&vehicle));
    if (found == m_impl->m_vehicles.end() || !found->second.constraint)
    {
        return 0.f;
    }
    const auto* controller =
        static_cast<const JPH::WheeledVehicleController*>(found->second.constraint->GetController());
    return controller->GetEngine().GetCurrentRPM();
}

float PhysicsWorld::vehicleSpeed(const Vehicle& vehicle) const
{
    if (!m_impl)
    {
        return 0.f;
    }
    const auto found = m_impl->m_vehicles.find(const_cast<Vehicle*>(&vehicle));
    if (found == m_impl->m_vehicles.end() || !found->second.constraint)
    {
        return 0.f;
    }
    const JPH::VehicleConstraint& constraint = *found->second.constraint;
    JPH::BodyInterface& bodies = m_impl->m_system.GetBodyInterfaceNoLock();
    const JPH::Vec3 forward = bodies.GetRotation(found->second.body) * constraint.GetLocalForward();
    return bodies.GetLinearVelocity(found->second.body).Dot(forward);
}

bool PhysicsWorld::vehicleWheelState(const Vehicle& vehicle, int index, VehicleWheelState& out) const
{
    out = VehicleWheelState{};
    if (!m_impl || index < 0)
    {
        return false;
    }
    const auto found = m_impl->m_vehicles.find(const_cast<Vehicle*>(&vehicle));
    if (found == m_impl->m_vehicles.end() || !found->second.constraint)
    {
        return false;
    }
    const JPH::Wheels& wheels = found->second.constraint->GetWheels();
    if (static_cast<std::size_t>(index) >= wheels.size())
    {
        return false;
    }
    const auto* wheel = static_cast<const JPH::WheelWV*>(wheels[static_cast<std::size_t>(index)]);
    const JPH::WheelSettings* settings = wheel->GetSettings();
    const float travel = settings->mSuspensionMaxLength - settings->mSuspensionMinLength;
    out.compression = travel > 0.f
        ? std::clamp(1.f - (wheel->GetSuspensionLength() - settings->mSuspensionMinLength) / travel, 0.f, 1.f)
        : 0.f;
    out.steer = wheel->GetSteerAngle() / kDegToRad;
    out.spin = wheel->GetRotationAngle() / kDegToRad;
    out.spinSpeed = wheel->GetAngularVelocity() / kDegToRad;
    out.contact = wheel->HasContact();
    if (out.contact)
    {
        out.contactPoint = physics::fromJolt(wheel->GetContactPosition());
        out.contactNormal = physics::fromJolt(wheel->GetContactNormal());
        out.load = std::max(0.f, wheel->GetSuspensionLambda() / kStepDt);
        out.slip = wheel->mLongitudinalSlip;
        out.sideSlip = wheel->mLateralSlip / kDegToRad;
        JPH::BodyLockRead lock(m_impl->m_system.GetBodyLockInterfaceNoLock(), wheel->GetContactBodyID());
        if (lock.Succeeded())
        {
            auto* collider = reinterpret_cast<Collider*>(static_cast<std::uintptr_t>(lock.GetBody().GetUserData()));
            if (collider && m_impl->m_bodies.find(collider) != m_impl->m_bodies.end())
            {
                out.contactNode = collider->node();
            }
        }
    }
    return true;
}

std::uint64_t PhysicsWorld::meshPiecesCooked() const
{
    return m_impl ? m_impl->m_meshPiecesCooked : 0;
}

int PhysicsWorld::vehicleCount() const
{
    if (!m_impl)
    {
        return 0;
    }
    int count = 0;
    for (const auto& entry : m_impl->m_vehicles)
    {
        count += entry.second.constraint ? 1 : 0;
    }
    return count;
}

void PhysicsWorld::bind(Collider& collider)
{
    if (!m_impl)
    {
        return;
    }
    if (m_impl->m_bodies.find(&collider) != m_impl->m_bodies.end())
    {
        if (m_impl->m_parked.count(&collider) != 0)
        {
            m_impl->resumeBody(collider);
        }
        return;
    }
    if (collider.node() && nodeHasCharacter(*collider.node()))
    {
        logError("Node '%s' already has a character; collider refused", collider.node()->name().c_str());
        return;
    }
    collider.m_world = this;
    m_impl->createBody(collider);
}

void PhysicsWorld::suspend(Collider& collider)
{
    if (m_impl)
    {
        ++m_impl->m_bindEpoch;
        m_impl->suspendBody(collider);
    }
}

void PhysicsWorld::unbind(Collider& collider)
{
    if (m_impl)
    {
        ++m_impl->m_bindEpoch;
        m_impl->destroyBody(collider);
        m_impl->m_scaleErrors.erase(&collider);
        m_impl->m_nonUniformLogged.erase(&collider);
        m_impl->m_meshErrors.erase(&collider);
        m_impl->m_meshPartShapes.erase(&collider);
    }
    collider.m_world = nullptr;
}

void PhysicsWorld::rebind(Collider& collider)
{
    if (!m_impl)
    {
        unbind(collider);
        bind(collider);
        return;
    }
    // Everything a setter of the collider changes makes the body again, and so does a tile
    // of a large map: the shapes of the pieces that are as they were go over to the new body.
    // They are held aside while it is made and dropped after: a body that is not made (no
    // scale, a character on the node) leaves nothing kept, since the pieces those shapes
    // were made of may be gone by the next time.
    std::vector<Impl::MeshPartShape> kept;
    const auto found = m_impl->m_meshPartShapes.find(&collider);
    if (found != m_impl->m_meshPartShapes.end())
    {
        kept = std::move(found->second);
    }
    unbind(collider);
    m_impl->m_carriedParts = std::move(kept);
    m_impl->m_carriedPartsOf = &collider;
    bind(collider);
    m_impl->m_carriedParts.clear();
    m_impl->m_carriedPartsOf = nullptr;
}

void PhysicsWorld::bind(CharacterController& character)
{
    if (!m_impl)
    {
        return;
    }
    if (m_impl->m_characters.find(&character) != m_impl->m_characters.end())
    {
        if (m_impl->m_parkedCharacters.count(&character) != 0)
        {
            m_impl->resumeCharacter(character);
        }
        return;
    }
    if (character.node() && nodeHasCollider(*character.node()))
    {
        logError("Node '%s' already has a collider; character refused", character.node()->name().c_str());
        return;
    }
    character.m_world = this;
    m_impl->createCharacter(character);
}

void PhysicsWorld::suspend(CharacterController& character)
{
    if (m_impl)
    {
        ++m_impl->m_bindEpoch;
        m_impl->suspendCharacter(character);
    }
}

void PhysicsWorld::unbind(CharacterController& character)
{
    if (m_impl)
    {
        ++m_impl->m_bindEpoch;
        m_impl->m_parkedCharacters.erase(&character);
        m_impl->dropRenderPose(character.node());
        const auto found = m_impl->m_characters.find(&character);
        if (found != m_impl->m_characters.end() && found->second)
        {
            found->second->SetListener(nullptr);
            const JPH::BodyID inner = found->second->GetInnerBodyID();
            if (!inner.IsInvalid())
            {
                m_impl->scrubTriggers(inner);
            }
        }
        m_impl->m_characters.erase(&character);
        m_impl->m_characterWroteBack.erase(&character);
        m_impl->m_characterScaleLogged.erase(&character);
        character.m_triggerOverlaps.clear();
        m_impl->m_broadPhaseDirty = true;
    }
    character.m_world = nullptr;
}

bool PhysicsWorld::raycast(const vector3& origin, const vector3& direction,
    float maxDistance, PhysicsHit& out, std::uint32_t layerMask, const Node* ignore,
    bool ignoreSensors)
{
    out = {};
    if (!m_impl || maxDistance <= 0.f || direction.lengthSquared() <= 1.0e-12f)
    {
        return false;
    }
    // Bodies bound since the last step (terrain generated in onStart) must be queryable
    // before this frame's physics tick.
    m_impl->ensureBroadPhase();
    const vector3 dir = direction.normalized();
    MaskedRayCollector collector;
    collector.owners.bodies = &m_impl->m_bodies;
    collector.owners.compounds = &m_impl->m_compoundOwners;
    collector.owners.characters = &m_impl->m_characters;
    collector.owners.mask = layerMask;
    collector.owners.ignore = ignore;
    collector.ray = JPH::RRayCast(physics::toJoltR(origin), physics::toJolt(dir * maxDistance));
    JPH::RayCastSettings settings;
    if (ignoreSensors)
    {
        SensorSkipBodyFilter skipSensors;
        m_impl->m_system.GetNarrowPhaseQueryNoLock().CastRay(
            collector.ray, settings, collector, {}, {}, skipSensors);
    }
    else
    {
        m_impl->m_system.GetNarrowPhaseQueryNoLock().CastRay(collector.ray, settings, collector);
    }
    if (!collector.hit)
    {
        return false;
    }
    out.hit = true;
    out.t = collector.fraction * maxDistance;
    out.point = collector.point;
    out.normal = collector.normal;
    out.node = collector.node;
    out.compound = collector.compound;
    out.part = collector.part;
    out.oneWay = collector.oneWay;
    return true;
}

bool PhysicsWorld::raycastStatic(const vector3& origin, const vector3& direction,
    float maxDistance, PhysicsHit& out, std::uint32_t layerMask)
{
    out = {};
    if (!m_impl || maxDistance <= 0.f || direction.lengthSquared() <= 1.0e-12f)
    {
        return false;
    }
    m_impl->ensureBroadPhase();
    const vector3 dir = direction.normalized();
    MaskedRayCollector collector;
    collector.owners.bodies = &m_impl->m_bodies;
    collector.owners.compounds = &m_impl->m_compoundOwners;
    collector.owners.characters = &m_impl->m_characters;
    collector.owners.mask = layerMask;
    collector.ray = JPH::RRayCast(physics::toJoltR(origin), physics::toJolt(dir * maxDistance));
    JPH::RayCastSettings settings;
    StaticBodyFilter onlyStatic;
    m_impl->m_system.GetNarrowPhaseQueryNoLock().CastRay(collector.ray, settings, collector, {}, {}, onlyStatic);
    if (!collector.hit)
    {
        return false;
    }
    out.hit = true;
    out.t = collector.fraction * maxDistance;
    out.point = collector.point;
    out.normal = collector.normal;
    out.node = collector.node;
    out.compound = collector.compound;
    out.part = collector.part;
    out.oneWay = collector.oneWay;
    return true;
}

namespace
{

// Every place a ray enters something, in no order.
class EveryHitCollector final : public JPH::CastRayCollector
{
public:
    QueryOwners owners;
    std::vector<float> fractions;

    void OnBody(const JPH::Body& body) override
    {
        Node* node = nullptr;
        m_accept = acceptQueryBody(body, owners, node);
    }

    void AddHit(const JPH::RayCastResult& result) override
    {
        if (m_accept)
        {
            fractions.push_back(result.mFraction);
        }
    }

private:
    bool m_accept = false;
};

} // namespace

bool PhysicsWorld::raycastGround(const vector3& origin, const vector3& direction,
    float maxDistance, PhysicsHit& out, std::uint32_t layerMask, float* below)
{
    out = {};
    if (below)
    {
        *below = -1.f;
    }
    if (!m_impl || maxDistance <= 0.f || direction.lengthSquared() <= 1.0e-12f)
    {
        return false;
    }
    m_impl->ensureBroadPhase();
    const vector3 dir = direction.normalized();
    MaskedRayCollector collector;
    collector.owners.bodies = &m_impl->m_bodies;
    collector.owners.compounds = &m_impl->m_compoundOwners;
    collector.owners.characters = &m_impl->m_characters;
    collector.owners.mask = layerMask;
    collector.ray = JPH::RRayCast(physics::toJoltR(origin), physics::toJolt(dir * maxDistance));
    JPH::RayCastSettings settings;
    GroundBodyFilter ground(m_impl->m_compoundOwners);
    m_impl->m_system.GetNarrowPhaseQueryNoLock().CastRay(collector.ray, settings, collector, {}, {}, ground);
    if (!collector.hit)
    {
        return false;
    }
    out.hit = true;
    out.t = collector.fraction * maxDistance;
    out.point = collector.point;
    out.normal = collector.normal;
    out.node = collector.node;
    if (below)
    {
        // The same ray again for everything it enters: the nearest of those that is past
        // the first by more than half a metre.
        EveryHitCollector every;
        every.owners = collector.owners;
        m_impl->m_system.GetNarrowPhaseQueryNoLock().CastRay(collector.ray, settings, every, {}, {}, ground);
        float next = -1.f;
        for (const float fraction : every.fractions)
        {
            const float along = fraction * maxDistance;
            if (along > out.t + 0.5f && (next < 0.f || along < next))
            {
                next = along;
            }
        }
        *below = next;
    }
    return true;
}

bool PhysicsWorld::raycast2d(
    const vector2& origin,
    float z,
    const vector2& direction,
    float maxDistance,
    PhysicsHit& out,
    std::uint32_t layerMask,
    const Node* ignore,
    bool ignoreSensors)
{
    return raycast(
        {origin.x, origin.y, z},
        {direction.x, direction.y, 0.f},
        maxDistance,
        out,
        layerMask,
        ignore,
        ignoreSensors);
}

bool PhysicsWorld::tryGetBodyVelocity(const Collider& collider, vector3& linear, vector3& angular) const
{
    linear = {};
    angular = {};
    if (!m_impl || collider.motionType() != MotionType::Dynamic)
    {
        return false;
    }
    const auto found = m_impl->m_bodies.find(const_cast<Collider*>(&collider));
    if (found == m_impl->m_bodies.end() || m_impl->m_parked.count(const_cast<Collider*>(&collider)) != 0)
    {
        return false;
    }
    JPH::BodyInterface& bodies = m_impl->m_system.GetBodyInterfaceNoLock();
    linear = physics::fromJolt(bodies.GetLinearVelocity(found->second));
    angular = physics::fromJolt(bodies.GetAngularVelocity(found->second));
    return true;
}

void PhysicsWorld::setBodyVelocity(Collider& collider, const vector3& linear, const vector3& angular)
{
    if (!m_impl || collider.motionType() != MotionType::Dynamic)
    {
        return;
    }
    const auto found = m_impl->m_bodies.find(&collider);
    if (found == m_impl->m_bodies.end() || m_impl->m_parked.count(&collider) != 0)
    {
        return;
    }
    JPH::BodyInterface& bodies = m_impl->m_system.GetBodyInterfaceNoLock();
    bodies.SetLinearVelocity(found->second, physics::toJolt(linear));
    bodies.SetAngularVelocity(found->second, physics::toJolt(angular));
    bodies.ActivateBody(found->second);
}

void PhysicsWorld::setBodyDamping(Collider& collider, float linear, float angular)
{
    if (!m_impl || collider.motionType() == MotionType::Static)
    {
        return;
    }
    const auto found = m_impl->m_bodies.find(&collider);
    if (found == m_impl->m_bodies.end())
    {
        return;
    }
    if (linear < 0.f)
    {
        linear = 0.f;
    }
    if (angular < 0.f)
    {
        angular = 0.f;
    }
    JPH::Body* body = m_impl->m_system.GetBodyLockInterfaceNoLock().TryGetBody(found->second);
    if (!body || body->IsStatic())
    {
        return;
    }
    JPH::MotionProperties* motion = body->GetMotionPropertiesUnchecked();
    if (!motion)
    {
        return;
    }
    motion->SetLinearDamping(linear);
    motion->SetAngularDamping(angular);
}

class MaskedShapeCollector final : public JPH::CastShapeCollector
{
public:
    QueryOwners owners;
    JPH::RVec3 baseOffset = JPH::RVec3::sZero();
    bool hit = false;
    float fraction = 1.f;
    vector3 point;
    vector3 normal{0.f, 1.f, 0.f};
    Node* node = nullptr;

    void OnBody(const JPH::Body& body) override
    {
        m_accept = false;
        m_pendingNode = nullptr;
        if (!acceptQueryBody(body, owners, m_pendingNode))
        {
            return;
        }
        m_accept = true;
    }

    void AddHit(const JPH::ShapeCastResult& result) override
    {
        if (!m_accept || result.GetEarlyOutFraction() >= GetEarlyOutFraction())
        {
            return;
        }
        const JPH::Vec3 worldPoint = result.mContactPointOn2 + JPH::Vec3(baseOffset);
        JPH::Vec3 axis = result.mPenetrationAxis;
        if (axis.LengthSq() > 1.0e-12f)
        {
            axis = -axis.Normalized();
        }
        else
        {
            axis = JPH::Vec3::sAxisY();
        }
        hit = true;
        fraction = std::max(0.f, result.mFraction);
        point = physics::fromJolt(worldPoint);
        normal = physics::fromJolt(axis);
        node = m_pendingNode;
        UpdateEarlyOutFraction(result.GetEarlyOutFraction());
    }

private:
    bool m_accept = false;
    Node* m_pendingNode = nullptr;
};

class MaskedOverlapCollector final : public JPH::CollideShapeCollector
{
public:
    QueryOwners owners;
    std::vector<Node*>* nodes = nullptr;

    void OnBody(const JPH::Body& body) override
    {
        m_accept = false;
        m_pending = nullptr;
        Node* node = nullptr;
        if (!acceptQueryBody(body, owners, node) || !node->activeInHierarchy())
        {
            return;
        }
        m_accept = true;
        m_pending = node;
    }

    void AddHit(const JPH::CollideShapeResult&) override
    {
        if (!m_accept || !m_pending || !nodes)
        {
            return;
        }
        if (std::find(nodes->begin(), nodes->end(), m_pending) == nodes->end())
        {
            nodes->push_back(m_pending);
        }
    }

private:
    bool m_accept = false;
    Node* m_pending = nullptr;
};

bool PhysicsWorld::overlapSphere(const vector3& center, float radius,
    std::vector<Node*>& out, std::uint32_t layerMask) const
{
    out.clear();
    if (!m_impl || radius <= 0.f || layerMask == 0)
    {
        return false;
    }
    m_impl->ensureBroadPhase();
    MaskedOverlapCollector collector;
    collector.owners.bodies = &m_impl->m_bodies;
    collector.owners.compounds = &m_impl->m_compoundOwners;
    collector.owners.characters = &m_impl->m_characters;
    collector.owners.mask = layerMask;
    collector.nodes = &out;
    JPH::SphereShape sphere(radius);
    JPH::CollideShapeSettings settings;
    m_impl->m_system.GetNarrowPhaseQueryNoLock().CollideShape(
        &sphere,
        JPH::Vec3::sReplicate(1.0f),
        JPH::RMat44::sTranslation(physics::toJoltR(center)),
        settings,
        JPH::RVec3::sZero(),
        collector);
    return !out.empty();
}

void PhysicsWorld::capsuleContacts(const vector3& a, const vector3& b, float radius,
    std::vector<CapsuleContact>& out, std::uint32_t layerMask, const std::vector<const Node*>* ignore) const
{
    out.clear();
    if (!m_impl || radius <= 0.f || layerMask == 0)
    {
        return;
    }
    m_impl->ensureBroadPhase();

    class ContactCollector final : public JPH::CollideShapeCollector
    {
    public:
        QueryOwners owners;
        const std::vector<const Node*>* ignore = nullptr;
        std::vector<CapsuleContact>* contacts = nullptr;

        void OnBody(const JPH::Body& body) override
        {
            m_node = nullptr;
            m_oneWay = false;
            Node* node = nullptr;
            if (body.IsSensor() || !acceptQueryBody(body, owners, node) || !node->activeInHierarchy())
            {
                return;
            }
            for (const Node* cursor = ignore ? node : nullptr; cursor; cursor = cursor->parent())
            {
                if (std::find(ignore->begin(), ignore->end(), cursor) != ignore->end())
                {
                    return;
                }
            }
            auto* collider = reinterpret_cast<Collider*>(static_cast<std::uintptr_t>(body.GetUserData()));
            m_oneWay = owners.bodies->find(collider) != owners.bodies->end() && collider->oneWay();
            m_node = node;
        }

        void AddHit(const JPH::CollideShapeResult& hit) override
        {
            const float size = hit.mPenetrationAxis.Length();
            if (!m_node || hit.mPenetrationDepth <= 0.f || size < 1.0e-12f)
            {
                return;
            }
            CapsuleContact contact;
            // The axis is the way the body would have to move.
            contact.normal = physics::fromJolt(-hit.mPenetrationAxis / size);
            if (m_oneWay && contact.normal.y < 0.5f)
            {
                return;
            }
            contact.depth = hit.mPenetrationDepth;
            contact.point = physics::fromJolt(hit.mContactPointOn2);
            contact.node = m_node;
            contacts->push_back(contact);
        }

    private:
        Node* m_node = nullptr;
        bool m_oneWay = false;
    };

    ContactCollector collector;
    collector.owners.bodies = &m_impl->m_bodies;
    // Compounds too: what a destructible stands as and what falls off it.
    collector.owners.compounds = &m_impl->m_compoundOwners;
    collector.owners.characters = &m_impl->m_characters;
    collector.owners.mask = layerMask;
    collector.ignore = ignore && !ignore->empty() ? ignore : nullptr;
    collector.contacts = &out;
    const JPH::CollideShapeSettings settings;
    const vector3 along = b - a;
    const float length = along.length();
    if (length * 0.5f < kCapsuleMinHalfCylinder)
    {
        const JPH::SphereShape sphere(radius);
        m_impl->m_system.GetNarrowPhaseQueryNoLock().CollideShape(
            &sphere, JPH::Vec3::sReplicate(1.0f), JPH::RMat44::sTranslation(physics::toJoltR(a)), settings,
            JPH::RVec3::sZero(), collector);
        return;
    }
    const JPH::CapsuleShape capsule(length * 0.5f, radius);
    const JPH::Quat turn = JPH::Quat::sFromTo(JPH::Vec3::sAxisY(), physics::toJolt(along / length));
    m_impl->m_system.GetNarrowPhaseQueryNoLock().CollideShape(
        &capsule, JPH::Vec3::sReplicate(1.0f),
        JPH::RMat44::sRotationTranslation(turn, physics::toJoltR((a + b) * 0.5f)), settings, JPH::RVec3::sZero(), collector);
}

void PhysicsWorld::wakeBodiesInBox(const vector3& min, const vector3& max)
{
    if (!m_impl || max.x < min.x || max.y < min.y || max.z < min.z)
    {
        return;
    }
    m_impl->ensureBroadPhase();
    const JPH::AABox box(physics::toJolt(min), physics::toJolt(max));
    m_impl->m_system.GetBodyInterfaceNoLock().ActivateBodiesInAABox(box, JPH::BroadPhaseLayerFilter(), JPH::ObjectLayerFilter());
}

void PhysicsWorld::overlapMovers(const vector3& center, float radius,
    std::vector<Node*>& out, std::uint32_t layerMask) const
{
    out.clear();
    if (!m_impl || radius <= 0.f || layerMask == 0)
    {
        return;
    }
    m_impl->ensureBroadPhase();

    class MoverCollector final : public JPH::CollideShapeBodyCollector
    {
    public:
        const JPH::BodyLockInterface* locks = nullptr;
        QueryOwners owners;
        std::vector<Node*>* nodes = nullptr;

        void AddHit(const JPH::BodyID& id) override
        {
            JPH::BodyLockRead lock(*locks, id);
            if (!lock.Succeeded())
            {
                return;
            }
            const JPH::Body& body = lock.GetBody();
            if (body.IsStatic() || body.IsSensor())
            {
                return;
            }
            Node* node = nullptr;
            if (!acceptQueryBody(body, owners, node) || !node->activeInHierarchy())
            {
                return;
            }
            if (std::find(nodes->begin(), nodes->end(), node) == nodes->end())
            {
                nodes->push_back(node);
            }
        }
    };

    MoverCollector collector;
    collector.locks = &m_impl->m_system.GetBodyLockInterfaceNoLock();
    collector.owners.bodies = &m_impl->m_bodies;
    collector.owners.compounds = &m_impl->m_compoundOwners;
    collector.owners.characters = &m_impl->m_characters;
    collector.owners.mask = layerMask;
    collector.nodes = &out;
    m_impl->m_system.GetBroadPhaseQuery().CollideSphere(physics::toJolt(center), radius, collector);
}

void PhysicsWorld::staticTriangles(const vector3& boxMin, const vector3& boxMax,
    std::vector<vector3>& out, std::uint32_t layerMask) const
{
    if (!m_impl || layerMask == 0)
    {
        return;
    }
    m_impl->ensureBroadPhase();

    // Bodies that stand still, are no trigger and are on a layer asked for.
    class StillFilter final : public JPH::BodyFilter
    {
    public:
        QueryOwners owners;

        bool ShouldCollideLocked(const JPH::Body& body) const override
        {
            if (!body.IsStatic() || body.IsSensor())
            {
                return false;
            }
            Node* node = nullptr;
            return acceptQueryBody(body, owners, node) && node->activeInHierarchy();
        }
    };
    StillFilter filter;
    filter.owners.bodies = &m_impl->m_bodies;
    filter.owners.compounds = &m_impl->m_compoundOwners;
    filter.owners.mask = layerMask;

    const JPH::AABox box(
        JPH::Vec3(std::min(boxMin.x, boxMax.x), std::min(boxMin.y, boxMax.y), std::min(boxMin.z, boxMax.z)),
        JPH::Vec3(std::max(boxMin.x, boxMax.x), std::max(boxMin.y, boxMax.y), std::max(boxMin.z, boxMax.z)));
    JPH::AllHitCollisionCollector<JPH::TransformedShapeCollector> shapes;
    m_impl->m_system.GetNarrowPhaseQueryNoLock().CollectTransformedShapes(box, shapes, {}, {}, filter);

    constexpr int kBatch = 256;
    std::vector<JPH::Float3> corners(static_cast<std::size_t>(kBatch) * 3u);
    for (const JPH::TransformedShape& shape : shapes.mHits)
    {
        JPH::Shape::GetTrianglesContext context;
        shape.GetTrianglesStart(context, box, JPH::RVec3::sZero());
        for (;;)
        {
            const int count = shape.GetTrianglesNext(context, kBatch, corners.data());
            if (count <= 0)
            {
                break;
            }
            for (int i = 0; i < count * 3; ++i)
            {
                const JPH::Float3& corner = corners[static_cast<std::size_t>(i)];
                out.push_back(vector3{corner.x, corner.y, corner.z});
            }
        }
    }
}

void PhysicsWorld::overlappingTriggers(const Node* node, std::vector<Node*>& out) const
{
    out.clear();
    if (!m_impl)
    {
        return;
    }
    m_impl->collectTriggerNodes(node, out);
}

bool PhysicsWorld::Impl::castShape(const JPH::Shape& shape, const vector3& origin,
    const quaternion& rotation, const vector3& direction, float maxDistance, PhysicsHit& out,
    std::uint32_t layerMask)
{
    out = {};
    if (maxDistance <= 0.f || direction.lengthSquared() <= 1.0e-12f || layerMask == 0)
    {
        return false;
    }
    ensureBroadPhase();
    const vector3 dir = direction.normalized();
    const JPH::RVec3 base = physics::toJoltR(origin);
    const JPH::RMat44 world = JPH::RMat44::sRotationTranslation(physics::toJolt(rotation), base);
    const JPH::RShapeCast cast = JPH::RShapeCast::sFromWorldTransform(
        &shape,
        JPH::Vec3::sReplicate(1.f),
        world,
        physics::toJolt(dir * maxDistance));
    MaskedShapeCollector collector;
    collector.owners.bodies = &m_bodies;
    collector.owners.compounds = &m_compoundOwners;
    collector.owners.characters = &m_characters;
    collector.owners.mask = layerMask;
    collector.baseOffset = base;
    JPH::ShapeCastSettings settings;
    m_system.GetNarrowPhaseQueryNoLock().CastShape(cast, settings, base, collector);
    if (!collector.hit)
    {
        return false;
    }
    out.hit = true;
    out.t = collector.fraction * maxDistance;
    out.point = collector.point;
    out.normal = collector.normal;
    out.node = collector.node;
    return true;
}

bool PhysicsWorld::shapecastBox(const vector3& origin, const vector3& halfExtents,
    const quaternion& rotation, const vector3& direction,
    float maxDistance, PhysicsHit& out, std::uint32_t layerMask) const
{
    out = {};
    if (!m_impl)
    {
        return false;
    }
    const vector3 half{
        std::max(halfExtents.x, 1.0e-4f),
        std::max(halfExtents.y, 1.0e-4f),
        std::max(halfExtents.z, 1.0e-4f)};
    const JPH::BoxShape box(physics::toJolt(half), 0.f);
    return m_impl->castShape(box, origin, rotation, direction, maxDistance, out, layerMask);
}

bool PhysicsWorld::shapecastCapsule(const vector3& origin, float radius, float height,
    const quaternion& rotation, const vector3& direction,
    float maxDistance, PhysicsHit& out, std::uint32_t layerMask) const
{
    out = {};
    if (!m_impl || radius <= 0.f || height <= 0.f)
    {
        return false;
    }
    float halfCylinder = height * 0.5f - radius;
    if (halfCylinder < kCapsuleMinHalfCylinder)
    {
        halfCylinder = kCapsuleMinHalfCylinder;
    }
    const JPH::CapsuleShape capsule(halfCylinder, std::max(radius, 1.0e-4f));
    return m_impl->castShape(capsule, origin, rotation, direction, maxDistance, out, layerMask);
}

void PhysicsWorld::gatherDebugLines(
    const vector3& cameraPos,
    const Collider* highlightCollider,
    const CharacterController* highlightCharacter)
{
    if (!m_impl)
    {
        return;
    }
    if (!m_impl->m_debugRenderer)
    {
        return;
    }
    m_impl->m_debugLines.clear();
    m_impl->m_debugRenderer->setLines(&m_impl->m_debugLines);
    m_impl->m_debugRenderer->SetCameraPos(physics::toJoltR(cameraPos));

    for (const auto& entry : m_impl->m_bodies)
    {
        const Collider* collider = entry.first;
        if (!collider || m_impl->m_parked.count(const_cast<Collider*>(collider)) != 0)
        {
            continue;
        }
        JPH::BodyLockRead lock(m_impl->m_system.GetBodyLockInterfaceNoLock(), entry.second);
        if (!lock.Succeeded() || lock.GetBody().GetShape() == nullptr)
        {
            continue;
        }
        vector3 color{0.2f, 0.9f, 0.3f};
        if (collider->motionType() == MotionType::Kinematic)
        {
            color = {1.f, 0.6f, 0.1f};
        }
        else if (collider->motionType() == MotionType::Dynamic)
        {
            color = {0.95f, 0.25f, 0.2f};
        }
        if (collider->isTrigger())
        {
            color = {0.9f, 0.2f, 0.9f};
        }
        const bool highlight = (collider == highlightCollider);
        if (highlight)
        {
            color = {
                std::min(1.f, color.x * 0.35f + 0.65f),
                std::min(1.f, color.y * 0.35f + 0.65f),
                std::min(1.f, color.z * 0.35f + 0.65f)};
        }
        m_impl->m_debugRenderer->setHighlight(highlight);
        if (collider->shape() == ColliderShape::HeightField)
        {
            // Skip full Shape::Draw (dense HF triangle wires); sparse AABB + grid.
            appendHeightFieldDebugLines(m_impl->m_debugLines, *collider, color, highlight);
        }
        else
        {
            const JPH::Color joltColor(
                static_cast<JPH::uint8>(color.x * 255.f),
                static_cast<JPH::uint8>(color.y * 255.f),
                static_cast<JPH::uint8>(color.z * 255.f));
            lock.GetBody().GetShape()->Draw(
                m_impl->m_debugRenderer,
                lock.GetBody().GetCenterOfMassTransform(),
                JPH::Vec3::sOne(),
                joltColor,
                false,
                true);
        }
    }

    for (const auto& entry : m_impl->m_characters)
    {
        JPH::CharacterVirtual* cv = entry.second.GetPtr();
        if (!cv || cv->GetShape() == nullptr)
        {
            continue;
        }
        vector3 color{0.2f, 0.9f, 1.f};
        const bool highlight = (entry.first == highlightCharacter);
        if (highlight)
        {
            color = {
                std::min(1.f, color.x * 0.35f + 0.65f),
                std::min(1.f, color.y * 0.35f + 0.65f),
                std::min(1.f, color.z * 0.35f + 0.65f)};
        }
        const JPH::Color joltColor(
            static_cast<JPH::uint8>(color.x * 255.f),
            static_cast<JPH::uint8>(color.y * 255.f),
            static_cast<JPH::uint8>(color.z * 255.f));
        m_impl->m_debugRenderer->setHighlight(highlight);
        cv->GetShape()->Draw(
            m_impl->m_debugRenderer,
            cv->GetCenterOfMassTransform(),
            JPH::Vec3::sOne(),
            joltColor,
            false,
            true);
    }

    // Joints, from their nodes, so they show while the scene is laid out too: a cross at the
    // anchor, the axis where the kind has one, and for a distance joint the line it keeps.
    for (const auto& entry : m_impl->m_joints)
    {
        const Joint* joint = entry.first;
        Node* node = joint ? joint->node() : nullptr;
        if (!node)
        {
            continue;
        }
        const vector3 color{1.f, 0.85f, 0.2f};
        const vector3 anchor = physics::fromJolt(worldPoint(node->worldMatrix(), joint->anchor()));
        const auto line = [&](const vector3& a, const vector3& b) {
            DebugLine made;
            made.a = a;
            made.b = b;
            made.color = color;
            m_impl->m_debugLines.push_back(made);
        };
        constexpr float kArm = 0.08f;
        line(anchor - vector3{kArm, 0.f, 0.f}, anchor + vector3{kArm, 0.f, 0.f});
        line(anchor - vector3{0.f, kArm, 0.f}, anchor + vector3{0.f, kArm, 0.f});
        line(anchor - vector3{0.f, 0.f, kArm}, anchor + vector3{0.f, 0.f, kArm});
        const Joint::Kind kind = joint->kind();
        if (kind == Joint::Kind::Hinge || kind == Joint::Kind::Slider || kind == Joint::Kind::Cone)
        {
            const vector3 axis = physics::fromJolt(worldAxis(node->worldMatrix(), joint->axis()));
            line(anchor - axis * 0.4f, anchor + axis * 0.4f);
        }
        Node* other = joint->other().empty() ? nullptr : findJointOther(*node, joint->other());
        if (kind == Joint::Kind::Distance)
        {
            const vector3 far = other
                ? physics::fromJolt(worldPoint(other->worldMatrix(), joint->otherAnchor()))
                : joint->otherAnchor();
            if (other || joint->other().empty())
            {
                line(anchor, far);
            }
        }
        else if (other)
        {
            // To the node it is tied to.
            line(anchor, physics::fromJolt(worldPoint(other->worldMatrix(), vector3{0.f, 0.f, 0.f})));
        }
    }

    // Every wheel of every vehicle: a circle where it is modelled and the travel of its
    // suspension.
    for (const auto& entry : m_impl->m_vehicles)
    {
        const Vehicle* vehicle = entry.first;
        const Node* node = vehicle ? vehicle->node() : nullptr;
        if (!node)
        {
            continue;
        }
        const Matrix4& world = node->worldMatrix();
        const vector3 color{0.3f, 0.8f, 1.f};
        const vector3 up = physics::fromJolt(worldAxis(world, vector3{0.f, 1.f, 0.f}));
        const vector3 forward = physics::fromJolt(worldAxis(world, vector3{0.f, 0.f, -1.f}));
        const vector3 right = physics::fromJolt(worldAxis(world, vector3{1.f, 0.f, 0.f}));
        const auto line = [&](const vector3& a, const vector3& b) {
            DebugLine made;
            made.a = a;
            made.b = b;
            made.color = color;
            m_impl->m_debugLines.push_back(made);
        };
        for (const VehicleWheel& wheel : vehicle->wheels())
        {
            const vector3 centre = physics::fromJolt(worldPoint(world, wheel.position));
            constexpr int kSides = 20;
            for (const float side : {-0.5f, 0.5f})
            {
                const vector3 rim = centre + right * (wheel.width * side);
                for (int i = 0; i < kSides; ++i)
                {
                    const float a = 6.28318530717959f * static_cast<float>(i) / static_cast<float>(kSides);
                    const float b = 6.28318530717959f * static_cast<float>(i + 1) / static_cast<float>(kSides);
                    line(rim + (up * std::sin(a) + forward * std::cos(a)) * wheel.radius,
                         rim + (up * std::sin(b) + forward * std::cos(b)) * wheel.radius);
                }
            }
            line(centre + up * wheel.suspensionUp, centre - up * wheel.suspensionDown);
            if (wheel.steer > 0.f)
            {
                line(centre, centre + forward * (wheel.radius * 1.5f));
            }
        }
    }

    m_impl->m_debugRenderer->setHighlight(false);
    m_impl->m_debugRenderer->setLines(nullptr);
    m_impl->m_debugRenderer->NextFrame();
}

const std::vector<DebugLine>& PhysicsWorld::debugLines() const
{
    return m_impl->m_debugLines;
}

int PhysicsWorld::bodyCount() const
{
    if (!m_impl)
    {
        return 0;
    }
    int count = static_cast<int>(m_impl->m_system.GetNumBodies());
    // Rigid bodies: a soft body has its own count.
    count -= static_cast<int>(m_impl->m_soft.size());
    count -= static_cast<int>(m_impl->m_ragdollBodies.size());
    count -= static_cast<int>(m_impl->m_compounds.size());
    count -= static_cast<int>(m_impl->m_parked.size());
    for (const CharacterController* character : m_impl->m_parkedCharacters)
    {
        const auto found = m_impl->m_characters.find(const_cast<CharacterController*>(character));
        if (found != m_impl->m_characters.end() && found->second && !found->second->GetInnerBodyID().IsInvalid())
        {
            --count;
        }
    }
    return count;
}

int PhysicsWorld::characterCount() const
{
    return m_impl ? static_cast<int>(m_impl->m_characters.size()) : 0;
}

void PhysicsWorld::setGravity(const vector3& gravity)
{
    if (!m_impl)
    {
        return;
    }
    m_impl->m_gravity = gravity;
    m_impl->m_system.SetGravity(JPH::Vec3(gravity.x, gravity.y, gravity.z));
}

const vector3& PhysicsWorld::gravity() const
{
    return m_impl->m_gravity;
}

void PhysicsWorld::publishRenderPoses()
{
    if (m_impl)
    {
        m_impl->publishRenderPoses();
        if (m_impl->m_interpolationLive)
        {
            m_impl->poseVehicleWheels(std::clamp(m_impl->m_stepRemainder / kStepDt, 0.f, 1.f));
        }
    }
}

void PhysicsWorld::restoreRenderPoses()
{
    if (m_impl)
    {
        m_impl->restoreRenderPoses();
    }
}

void PhysicsWorld::resetStepClock()
{
    if (!m_impl)
    {
        return;
    }
    m_impl->m_stepRemainder = 0.f;
    m_impl->collapseRenderClock();
}

void PhysicsWorld::setSingleThreaded(bool single)
{
    if (!m_impl)
    {
        return;
    }
    m_impl->m_singleThreaded = single;
}

} // namespace mh
