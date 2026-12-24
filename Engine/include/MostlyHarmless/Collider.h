#pragma once

#include "MostlyHarmless/Api.h"
#include "MostlyHarmless/Layer.h"
#include "MostlyHarmless/NodeObject.h"
#include "MostlyHarmless/Quaternion.h"
#include "MostlyHarmless/Vector3.h"

#include <cstdint>
#include <string>
#include <vector>

namespace mh
{

class Mesh;
class PhysicsWorld;

/// Minimum Jolt CapsuleShape cylinder half-height. Authoring total height must be
/// at least `2 * radius + 2 * kCapsuleMinHalfCylinder` so createBody never forces this clamp.
inline constexpr float kCapsuleMinHalfCylinder = 0.001f;

inline float capsuleMinTotalHeight(float radius)
{
    return 2.f * radius + 2.f * kCapsuleMinHalfCylinder;
}

enum class ColliderShape
{
    Box,
    Sphere,
    Capsule,
    HeightField,
    Mesh
};

enum class MotionType
{
    Static,
    Kinematic,
    Dynamic
};

class MH_API Collider : public NodeObject
{
public:
    Collider();
    ~Collider() override;

    void setShape(ColliderShape shape);
    ColliderShape shape() const { return m_shape; }

    void setHalfExtents(const vector3& halfExtents);
    const vector3& halfExtents() const { return m_halfExtents; }

    void setRadius(float radius);
    float radius() const { return m_radius; }

    void setHeight(float height);
    float height() const { return m_height; }

    /// HeightField samples are world Y heights in row-major order (z * N + x).
    /// sampleSpacing is world XZ distance between adjacent samples (mapSize / (N-1)).
    void setHeightField(std::vector<float> samples, int sampleCount, float sampleSpacing);
    const std::vector<float>& heightFieldSamples() const { return m_hfSamples; }
    int heightFieldSampleCount() const { return m_hfSampleCount; }
    float heightFieldSampleSpacing() const { return m_hfSampleSpacing; }
    std::uint32_t heightFieldVersion() const { return m_hfVersion; }

    /// Triangle mesh in this node's local space. Forces the shape to Mesh and the motion to static.
    /// `mesh` may be null when the id is not loaded yet; the id is still stored.
    void setCollisionMesh(const std::string& id, Mesh* mesh);
    const std::string& collisionMeshId() const { return m_meshId; }
    Mesh* collisionMesh() const { return m_mesh; }
    /// The collider is made of the coarse form of the mesh's virtualized file (VirtualMesh.h),
    /// a few thousand triangles, and not of the authored mesh. Whoever sets the mesh passes
    /// the one Scene::colliderMesh gives for this; a mesh with no such file keeps the authored.
    void setCollisionMeshCoarse(bool coarse) { m_meshCoarse = coarse; }
    bool collisionMeshCoarse() const { return m_meshCoarse; }
    /// Lets the mesh be as large as kLargeMeshTriangles and kLargeMeshVertices. Off, the
    /// default, a mesh of more than 100 000 triangles or 200 000 vertices makes no body.
    /// A scene turns it on for the mesh it makes of a tile map's solid tiles, whose size
    /// follows the map. A larger mesh takes longer to give to the physics each time it
    /// changes. Set it before the mesh.
    void setCollisionMeshLarge(bool large) { m_meshLarge = large; }
    bool collisionMeshLarge() const { return m_meshLarge; }
    /// A triangle mesh in several pieces, in this node's local space: the shape is all of
    /// them together, each made for the physics by itself, so when one piece changes only
    /// that one is made again. A scene gives a large tile map's solid tiles this way
    /// (Tilemap::collisionPartMesh). The meshes are not owned and have to outlive their being
    /// set here; a piece with no triangle, or a null one, counts for nothing, and with none
    /// that has any there is no body. Forces the shape to Mesh and the motion to static, and takes the
    /// place of the mesh of setCollisionMesh, as that one takes the place of these. An empty
    /// list leaves a mesh collider with no mesh. Each piece is held to the limits of one mesh.
    void setCollisionMeshParts(std::vector<const Mesh*> parts);
    const std::vector<const Mesh*>& collisionMeshParts() const { return m_meshParts; }
    static constexpr std::uint32_t kLargeMeshTriangles = 2000000u;
    static constexpr std::uint32_t kLargeMeshVertices = 1500000u;

    /// Positive mass replaces density 1000 on dynamic and kinematic bodies. Static bodies ignore it.
    void setMassOverride(float mass);
    void clearMassOverride();
    bool hasMassOverride() const { return m_massOverride; }
    float massOverride() const { return m_mass; }

    /// Continuous collision (linear cast). Dynamic bodies only; other motions ignore it.
    void setCcd(bool ccd);
    bool ccd() const { return m_ccd; }

    // Its contacts are told (PhysicsWorld::contacts): what it meets, where, and how hard.
    // Off as it starts, and read as each contact begins, so it can change while the body is
    // in the world. A trigger tells none: what is in it is PhysicsWorld::overlappingTriggers.
    void setContactReports(bool on) { m_contactReports = on; }
    bool contactReports() const { return m_contactReports; }

    void setMotionType(MotionType type);
    MotionType motionType() const { return m_motion; }

    void setTrigger(bool trigger);
    bool isTrigger() const { return m_trigger; }

    /// Dynamic body stays on the world XY plane: it moves in X and Y and spins around Z.
    void setPlanar(bool planar);
    bool planar() const { return m_planar; }

    /// Solid from above. A body or character coming from below passes through.
    /// Triggers ignore this. Raycasts still hit.
    void setOneWay(bool oneWay);
    bool oneWay() const { return m_oneWay; }

    void setLayer(std::uint32_t layer);
    std::uint32_t layer() const { return m_layer; }

    void setFriction(float friction);
    float friction() const { return m_friction; }

    void setRestitution(float restitution);
    float restitution() const { return m_restitution; }

    // Jolt defaults. dv/dt = -c * v and dw/dt = -c * w. Kept across body rebuilds.
    void setLinearDamping(float linearDamping);
    float linearDamping() const { return m_linearDamping; }
    void setAngularDamping(float angularDamping);
    float angularDamping() const { return m_angularDamping; }

    /// World-axis spin lock. Axis 0, 1, 2 are X, Y, Z. Translation stays free.
    /// A dynamic body ignores collision spin on a locked axis. Static and kinematic ignore it.
    void setLockRotation(int axis, bool locked);
    bool lockRotation(int axis) const;

    // Node-local shape center. Rotation is YXZ degrees in that same space.
    // Forward is local -Z after the rotation.
    void setCenter(const vector3& center);
    const vector3& center() const { return m_center; }
    void setEulerDegrees(const vector3& eulerDegrees);
    const vector3& eulerDegrees() const { return m_euler; }
    quaternion localRotation() const { return quaternion::fromEulerYXZ(m_euler); }

    void bindWorld(PhysicsWorld* world);
    PhysicsWorld* world() const { return m_world; }

protected:
    void onDetached() override;

private:
    friend class PhysicsWorld;

    void rebuildBody();

    PhysicsWorld* m_world = nullptr;
    ColliderShape m_shape = ColliderShape::Box;
    vector3 m_halfExtents{0.5f, 0.5f, 0.5f};
    float m_radius = 0.5f;
    float m_height = 1.8f;
    std::vector<float> m_hfSamples;
    int m_hfSampleCount = 0;
    float m_hfSampleSpacing = 1.f;
    std::uint32_t m_hfVersion = 0;
    std::string m_meshId;
    Mesh* m_mesh = nullptr;
    std::vector<const Mesh*> m_meshParts;
    bool m_massOverride = false;
    float m_mass = 1.f;
    bool m_ccd = false;
    bool m_contactReports = false;
    MotionType m_motion = MotionType::Static;
    bool m_trigger = false;
    bool m_planar = false;
    bool m_oneWay = false;
    std::uint32_t m_layer = kLayerDefault;
    float m_friction = 0.5f;
    float m_restitution = 0.f;
    float m_linearDamping = 0.05f;
    float m_angularDamping = 0.05f;
    bool m_lockRotation[3] = {false, false, false};
    vector3 m_center{0.f, 0.f, 0.f};
    vector3 m_euler{0.f, 0.f, 0.f};
    // Appended.
    bool m_meshCoarse = false;
    bool m_meshLarge = false;
};

} // namespace mh
