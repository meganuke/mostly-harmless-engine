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

// A rope, cable, vine or chain: a line of points that starts at its node, hangs, swings
// and collides with the scene's colliders (a soft body of the physics world, SoftBody.h).
// Its far end is free, or pinned to a point beside the node, or to another node, which may
// move: a cable between two posts, a lamp cord, a tail or a strand of hair under a bone.
// It holds nothing up and pulls nothing: a rigid body does not feel it.
//
// It is drawn as a round tube with its material. While the scene is not simulating it
// shows a straight line to where its end is pinned, or straight down.
class MH_API Rope : public NodeObject
{
public:
    enum class End
    {
        Free,
        Point, // endPoint, in the space of the rope's node
        Node,  // the node endNode names
    };

    // free, point, node: the names a scene file and the editor use. False for any other.
    static const char* endName(End end);
    static bool endFromName(const char* name, End& out);

    Rope();
    ~Rope() override;

    // Changing these starts the simulation again from rest.
    void setLength(float length);
    float length() const { return m_length; }
    // Pieces, 2 to 128. More bend rounder and cost more.
    void setSegments(int segments);
    int segments() const { return m_segments; }
    void setEnd(End end);
    End end() const { return m_end; }
    void setEndPoint(const vector3& point);
    const vector3& endPoint() const { return m_endPoint; }
    // A path from the scene root, names joined by '/' (the root's own name may lead), or a
    // bare name: the first node called that anywhere in the scene.
    void setEndNode(std::string path);
    const std::string& endNode() const { return m_endNode; }
    // 0 (a thread) to 1 (a stiff cable): how it resists a bend.
    void setStiffness(float stiffness);
    float stiffness() const { return m_stiffness; }
    void setDamping(float damping);
    float damping() const { return m_damping; }
    void setGravityScale(float scale);
    float gravityScale() const { return m_gravityScale; }
    void setFriction(float friction);
    float friction() const { return m_friction; }
    void setIterations(int iterations);
    int iterations() const { return m_iterations; }
    void setLayer(std::uint32_t layer);
    std::uint32_t layer() const { return m_layer; }
    // Half its thickness, in metres: what is drawn and what collides.
    void setRadius(float radius);
    float radius() const { return m_radius; }

    // Faces around the drawn tube, 3 to 16.
    void setSides(int sides) { m_sides = sides < 3 ? 3 : (sides > 16 ? 16 : sides); }
    int sides() const { return m_sides; }
    // Air, as for Cloth.
    void setWind(const vector3& wind) { m_wind = wind; }
    const vector3& wind() const { return m_wind; }
    void setWindDrag(float drag) { m_windDrag = drag < 0.f ? 0.f : drag; }
    float windDrag() const { return m_windDrag; }
    void setGust(float gust) { m_gust = gust < 0.f ? 0.f : (gust > 1.f ? 1.f : gust); }
    float gust() const { return m_gust; }
    void setMaterialId(std::string id) { m_materialId = std::move(id); }
    const std::string& materialId() const { return m_materialId; }

    // Scene::update, before the physics step. endWorld is where the end is pinned now, null
    // when it is free (Scene resolves endNode).
    void update(float dt, const Matrix4& world, const vector3* endWorld, PhysicsWorld& physics);
    void submit(RenderSystem& renderSystem, const Material& material, const Matrix4& world, const vector3* endWorld);
    // The simulated line (world), or the rest line when nothing simulates.
    void currentPoints(const Matrix4& world, const vector3* endWorld, std::vector<vector3>& out) const;
    void resetSimulation();
    bool simulating() const;

    const Mesh& mesh() const { return m_mesh; }

protected:
    void onDetached() override;

private:
    void releaseBody();
    void restLine(const Matrix4& world, const vector3* endWorld, std::vector<vector3>& out) const;

    float m_length = 3.f;
    int m_segments = 24;
    End m_end = End::Free;
    vector3 m_endPoint{2.f, 0.f, 0.f};
    std::string m_endNode;
    float m_stiffness = 0.2f;
    float m_damping = 0.2f;
    float m_gravityScale = 1.f;
    float m_friction = 0.3f;
    int m_iterations = 8;
    std::uint32_t m_layer = kLayerDefault;
    float m_radius = 0.03f;
    int m_sides = 6;
    vector3 m_wind{};
    float m_windDrag = 0.5f;
    float m_gust = 0.5f;
    std::string m_materialId;

    bool m_dirty = true;
    bool m_bodyEndPinned = false;
    float m_time = 0.f;
    PhysicsWorld* m_world = nullptr;
    std::weak_ptr<void> m_worldAlive;
    std::uint32_t m_body = 0;
    mutable std::vector<vector3> m_points;
    RopeTube m_tube;
    // The segments and sides the mesh's indices were made for.
    int m_meshSegments = 0;
    int m_meshSides = 0;
    // What drawMesh is told the mesh belongs to: it reads a GameObject's effects (ghost,
    // fresnel, decal) from that pointer, and keys motion and occlusion by it. Never attached.
    GameObject m_drawObject;
    Mesh m_mesh;
};

} // namespace mh
