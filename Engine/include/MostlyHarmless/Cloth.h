#pragma once

#include "MostlyHarmless/Api.h"
#include "MostlyHarmless/GameObject.h"
#include "MostlyHarmless/Layer.h"
#include "MostlyHarmless/Matrix4.h"
#include "MostlyHarmless/Mesh.h"
#include "MostlyHarmless/NodeObject.h"
#include "MostlyHarmless/SoftBody.h"
#include "MostlyHarmless/Vector3.h"

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace mh
{

class Material;
class PhysicsWorld;
class RenderSystem;

// A piece of cloth: a sheet that hangs from its node, or a tube around it. Its pinned
// points go with the node, the rest are simulated (a soft body of the scene's physics world,
// SoftBody.h) and collide with the scene's colliders. A flag, a curtain or an awning is a
// Cloth on a node that stands still; a cape or a skirt is a Cloth on a node under a bone of
// the character, with kinematic capsule colliders on the bones it should not go through.
//
// It is drawn as a mesh with its material, so it takes the scene's light, style and
// shadows; give it a double-sided material to see its back. While the scene is not
// simulating (the editor, before play) it shows its rest shape.
class MH_API Cloth : public NodeObject
{
public:
    Cloth();
    ~Cloth() override;

    // The shape. Changing it starts the simulation again from rest.
    void setTube(bool tube);
    bool tube() const { return m_shape.tube; }
    void setWidth(float width);
    float width() const { return m_shape.width; }
    void setHeight(float height);
    float height() const { return m_shape.height; }
    void setTopRadius(float radius);
    float topRadius() const { return m_shape.topRadius; }
    void setBottomRadius(float radius);
    float bottomRadius() const { return m_shape.bottomRadius; }
    // Cells across (around, for a tube) and down, 1 (3 around) to 64.
    void setColumns(int columns);
    int columns() const { return m_shape.columns; }
    void setRows(int rows);
    int rows() const { return m_shape.rows; }
    void setPin(ClothPin pin);
    ClothPin pin() const { return m_pin; }

    // 0 (stretches like rubber) to 1 (does not stretch), and the same for how it resists a fold.
    void setStiffness(float stiffness);
    float stiffness() const { return m_stiffness; }
    void setBendStiffness(float stiffness);
    float bendStiffness() const { return m_bendStiffness; }
    void setDamping(float damping);
    float damping() const { return m_damping; }
    void setGravityScale(float scale);
    float gravityScale() const { return m_gravityScale; }
    void setFriction(float friction);
    float friction() const { return m_friction; }
    // How far the cloth stays from what it touches, in metres.
    void setThickness(float thickness);
    float thickness() const { return m_thickness; }
    void setIterations(int iterations);
    int iterations() const { return m_iterations; }
    // One collision layer bit, like a collider's: what the cloth collides with.
    void setLayer(std::uint32_t layer);
    std::uint32_t layer() const { return m_layer; }

    // Air: its velocity in the world (metres per second), how hard it pushes (per second,
    // 0 is no air at all) and how much it gusts (0 steady, 1 between nothing and double).
    // These change while the cloth moves.
    void setWind(const vector3& wind) { m_wind = wind; }
    const vector3& wind() const { return m_wind; }
    void setWindDrag(float drag) { m_windDrag = drag < 0.f ? 0.f : drag; }
    float windDrag() const { return m_windDrag; }
    void setGust(float gust) { m_gust = gust < 0.f ? 0.f : (gust > 1.f ? 1.f : gust); }
    float gust() const { return m_gust; }

    // The library material it is drawn with. Empty: the untextured one.
    void setMaterialId(std::string id) { m_materialId = std::move(id); }
    const std::string& materialId() const { return m_materialId; }

    // Scene::update, before the physics step: makes the body when there is none, moves the
    // pinned points with the node and sets the wind.
    void update(float dt, const Matrix4& world, PhysicsWorld& physics);
    // Scene::draw: the mesh as it is now, in world space, through drawMesh. material is
    // what materialId names.
    void submit(RenderSystem& renderSystem, const Material& material, const Matrix4& world);
    // The simulated points (world), or the rest shape under world when nothing simulates.
    void currentPoints(const Matrix4& world, std::vector<vector3>& out) const;
    // Drops the body: the next update makes it again from the rest shape.
    void resetSimulation();
    bool simulating() const;

    const Mesh& mesh() const { return m_mesh; }

protected:
    void onDetached() override;

private:
    void releaseBody();
    void rebuildShape();

    ClothShapeDesc m_shape;
    ClothPin m_pin = ClothPin::Top;
    float m_stiffness = 1.f;
    float m_bendStiffness = 0.3f;
    float m_damping = 0.2f;
    float m_gravityScale = 1.f;
    float m_friction = 0.2f;
    float m_thickness = 0.02f;
    int m_iterations = 6;
    std::uint32_t m_layer = kLayerDefault;
    vector3 m_wind{};
    float m_windDrag = 2.f;
    float m_gust = 0.5f;
    std::string m_materialId;

    ClothShape m_rest;
    std::vector<bool> m_pinned;
    bool m_shapeDirty = true;
    bool m_indicesDirty = true;
    float m_time = 0.f;

    PhysicsWorld* m_world = nullptr;
    std::weak_ptr<void> m_worldAlive;
    std::uint32_t m_body = 0;
    std::vector<std::uint32_t> m_pinIndices;
    std::vector<vector3> m_pinPositions;
    mutable std::vector<vector3> m_points;
    // What drawMesh is told the mesh belongs to: it reads a GameObject's effects (ghost,
    // fresnel, decal) from that pointer, and keys motion and occlusion by it. Never attached.
    GameObject m_drawObject;
    Mesh m_mesh;
};

} // namespace mh
