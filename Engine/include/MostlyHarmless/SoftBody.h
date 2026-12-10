#pragma once

#include "MostlyHarmless/Api.h"
#include "MostlyHarmless/Layer.h"
#include "MostlyHarmless/Matrix4.h"
#include "MostlyHarmless/NodeObject.h"
#include "MostlyHarmless/Quaternion.h"
#include "MostlyHarmless/Vector2.h"
#include "MostlyHarmless/Vector3.h"

#include <cstdint>
#include <memory>
#include <vector>

namespace mh
{

class GameObject;
class Mesh;
class Node;
class PhysicsWorld;

// A body made of points held together by lengths, simulated by the physics world
// (PhysicsWorld::createSoftBody): a cloth when it has triangles, a rope when it has only
// edges, a solid when it has tetrahedra. Its points collide with the colliders of the scene,
// on the layers its own layer collides with. Two soft bodies do not collide with each other.
struct SoftBodyDesc
{
    // World positions, and 1 / mass of each: 0 is a pinned point, which stays where
    // PhysicsWorld::setSoftBodyPins puts it. Same count.
    std::vector<vector3> points;
    std::vector<float> inverseMass;
    // Cloth: three indices a triangle. The lengths that hold it are made from them, with
    // the three compliances below (0 is rigid; metres per newton).
    std::vector<std::uint32_t> triangles;
    float stretchCompliance = 0.f;
    float shearCompliance = 0.f;
    float bendCompliance = 0.f;
    // Keeps every point within its rest distance of the nearest pinned one, so a cloth
    // that hangs does not stretch like rubber under its own weight. Triangles only.
    bool limitStretch = true;
    // Rope, or more lengths for a cloth: two indices an edge, with its rest length (0: the
    // distance between the two points as given) and its compliance.
    std::vector<std::uint32_t> edges;
    std::vector<float> edgeRestLength;
    std::vector<float> edgeCompliance;
    // False: the triangles are only a surface (what a ray or a character touches) and the
    // lengths are the edges alone.
    bool trianglesMakeLengths = true;
    // A solid: four indices a tetrahedron. After every step each is pulled back towards its
    // volume at rest, with this compliance, which opens again one that was pressed flat or
    // turned inside out. What holds a weight up is the lengths.
    std::vector<std::uint32_t> tetrahedra;
    float volumeCompliance = 0.f;
    // How much of its speed a point keeps when it bounces, 0 to 1.
    float restitution = 0.f;

    float damping = 0.1f;
    float gravityScale = 1.f;
    float friction = 0.2f;
    // How far a point stays from what it touches.
    float pointRadius = 0.02f;
    int iterations = 5;
    // One layer bit, like a collider's.
    std::uint32_t layer = kLayerDefault;
};

// The rest shape of a Cloth, in the space of its node. A sheet hangs from the node: its
// top edge is centred on the origin along X and it goes down -Y, facing +Z. A tube stands
// around the Y axis with its top ring at the origin, facing outward: a skirt.
struct ClothShapeDesc
{
    bool tube = false;
    float width = 2.f;  // sheet
    float height = 2.f; // both
    float topRadius = 0.3f;
    float bottomRadius = 0.5f;
    // Cells across (around, for a tube) and down.
    int columns = 16;
    int rows = 16;
};

struct ClothShape
{
    std::vector<vector3> points;
    std::vector<vector2> uvs;
    std::vector<std::uint32_t> triangles;
    // Points across one row: columns + 1 for a sheet, columns for a tube, whose last cell
    // closes on the first point (the mesh repeats that column for its texture).
    int rowPoints = 0;
    int rowCount = 0;
};

MH_API ClothShape buildClothShape(const ClothShapeDesc& desc);

// Which points of a cloth are pinned.
enum class ClothPin
{
    None,
    Top,     // the whole top row (a curtain, a cape, the waist of a skirt)
    Corners, // the two ends of the top row (a banner between two posts)
    Left,    // the whole left column (a flag on its pole)
};

// The name a scene file and the editor use: none, top, corners, left. False for any other.
MH_API const char* clothPinName(ClothPin pin);
MH_API bool clothPinFromName(const char* name, ClothPin& out);

// One flag a point of shape. A tube has no corners or left side: anything but None pins
// its top ring.
MH_API std::vector<bool> clothPinned(const ClothShape& shape, bool tube, ClothPin pin);

// A tube of sides faces around a line of points, for a Rope: positions, normals and a
// texture that goes once around and repeats every uvLength metres along. Indices are in
// counter-clockwise order seen from outside. Fewer than two points give nothing.
struct RopeTube
{
    std::vector<vector3> positions;
    std::vector<vector3> normals;
    std::vector<vector2> uvs;
    std::vector<std::uint32_t> indices;
};

MH_API void buildRopeTube(const std::vector<vector3>& line, float radius, int sides, float uvLength, RopeTube& out);

// A node's world matrix with its scale taken out: where the node is and how it is turned.
// A Cloth and a Rope measure in metres whatever the scale of the nodes above them (the
// bones of an imported character are often a hundredth).
MH_API Matrix4 softBodyFrame(const Matrix4& world);

// Stiffness as the inspector shows it, 0 (limp) to 1 (rigid), to the compliance the solver
// takes. 1 is 0; each tenth less is about three times softer.
MH_API float softCompliance(float stiffness);

// A grid of points that fills a closed mesh, for a SoftBody: the cells whose middle is inside
// the mesh, with the points of the outer cells moved onto the surface. A mesh that is open,
// or thinner than a cell, takes the cells its triangles go through instead, as they are.
struct SoftLattice
{
    std::vector<vector3> points;
    // Two indices a length: the sides and the diagonals of every cell.
    std::vector<std::uint32_t> edges;
    // For each length: 0 for a side of a cell, 1 for a diagonal.
    std::vector<std::uint8_t> edgeDiagonal;
    // Four indices a tetrahedron, five a cell.
    std::vector<std::uint32_t> tetrahedra;
    // Three indices a triangle of the outside.
    std::vector<std::uint32_t> triangles;
    // For each vertex of the mesh: the eight points of the cell that moves it, in the order
    // x + 2 y + 4 z, and where it is in that cell (0 to 1 inside it).
    std::vector<std::uint32_t> corners;
    std::vector<vector3> coords;
    float cell = 0.f;
    int cells = 0;
};

// resolution is the number of cells along the longest side of the mesh, 1 to 12. False for a
// mesh with no size.
MH_API bool buildSoftLattice(
    const vector3* positions,
    std::uint32_t count,
    const std::uint32_t* indices,
    std::uint32_t indexCount,
    int resolution,
    SoftLattice& out);

// A soft solid: it makes the mesh of its node (the GameObject beside it) fall, squash, bounce
// and come back to its shape. The node needs no Collider. In play the node follows the body,
// so its children and whatever reads its position go with it, and the mesh is drawn deformed.
// Moving the node from game code takes the body there in one piece.
//
// It collides with the scene's colliders and pushes the dynamic ones with its mass. Its
// points are what collide, so something smaller than a cell can sink between them. Two soft
// bodies go through each other, and a skinned mesh is not simulated.
class MH_API SoftBody : public NodeObject
{
public:
    static constexpr int kMaxResolution = 12;

    SoftBody();
    ~SoftBody() override;

    // Kilograms, shared by the points.
    void setMass(float mass);
    float mass() const { return m_mass; }
    // 0 (a sack) to 1 (nearly rigid): how hard it keeps its shape.
    void setStiffness(float stiffness);
    float stiffness() const { return m_stiffness; }
    // 0 to 1: how hard it keeps its volume. High with a low stiffness bulges where it is
    // squashed, like jelly; low lets it flatten, like a sponge.
    void setVolumeStiffness(float stiffness);
    float volumeStiffness() const { return m_volumeStiffness; }
    void setDamping(float damping);
    float damping() const { return m_damping; }
    void setFriction(float friction);
    float friction() const { return m_friction; }
    // 0 (lands dead) to 1.
    void setBounce(float bounce);
    float bounce() const { return m_bounce; }
    void setGravityScale(float scale);
    float gravityScale() const { return m_gravityScale; }
    // Cells along the longest side of the mesh, 1 to kMaxResolution.
    void setResolution(int resolution);
    int resolution() const { return m_resolution; }
    void setIterations(int iterations);
    int iterations() const { return m_iterations; }
    // One collision layer bit, like a collider's.
    void setLayer(std::uint32_t layer);
    std::uint32_t layer() const { return m_layer; }

    // While it is simulated. An impulse is in kilogram metres per second, on the whole body.
    void addImpulse(const vector3& impulse);
    void setVelocity(const vector3& velocity);
    vector3 velocity() const;
    // The middle of its points in the world; the node's position when it is not simulated.
    vector3 center() const;
    bool simulating() const;
    // Drops the body: the next update makes it again where the node is, at rest.
    void resetSimulation();

    // Scene::update while the world steps: makes the body when there is none, moves the node
    // to where the body is and deforms the mesh the node draws.
    void update(Node& node, PhysicsWorld& physics);
    // Scene::update while it does not: the mesh is drawn as it was made.
    void rest(Node& node);
    // Makes the grid for the node's mesh as it is now, without a world. False with the reason
    // when there is nothing to simulate: "no_mesh", "skinned_mesh" or "mesh_has_no_size".
    bool prepare(Node& node, const char** problem = nullptr);
    int pointCount() const { return static_cast<int>(m_lattice.points.size()); }
    int cellCount() const { return m_lattice.cells; }
    // The points in the world, simulated or at rest under the node. For the editor.
    void currentPoints(std::vector<vector3>& out) const;
    const SoftLattice& lattice() const { return m_lattice; }

protected:
    void onAttached(Node* node) override;
    void onDetached() override;

private:
    void releaseBody();
    void changed();
    void deform(Node& node, GameObject& drawn, const std::vector<vector3>& points);

    float m_mass = 10.f;
    float m_stiffness = 0.5f;
    float m_volumeStiffness = 0.9f;
    float m_damping = 0.3f;
    float m_friction = 0.5f;
    float m_bounce = 0.f;
    float m_gravityScale = 1.f;
    int m_resolution = 4;
    int m_iterations = 8;
    std::uint32_t m_layer = kLayerDefault;

    Node* m_owner = nullptr;
    // What the grid was made for.
    const Mesh* m_mesh = nullptr;
    std::uint32_t m_meshVersion = 0;
    vector3 m_meshScale{};
    int m_latticeResolution = 0;
    SoftLattice m_lattice;
    vector3 m_restCenter{};
    // For each vertex: where it is from what its cell gives at rest, and the inverse of
    // how its cell is laid at rest (nine numbers, by columns; all 0 when it has none).
    std::vector<vector3> m_offsets;
    std::vector<float> m_restInverse;

    PhysicsWorld* m_world = nullptr;
    std::weak_ptr<void> m_worldAlive;
    std::uint32_t m_body = 0;
    quaternion m_rotation;
    // The node's world matrix as this object last left it: any other is a move by the game.
    Matrix4 m_written{};
    std::vector<vector3> m_points;
};

} // namespace mh
