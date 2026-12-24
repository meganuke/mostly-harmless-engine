#pragma once

#include "MostlyHarmless/Api.h"
#include "MostlyHarmless/Fracture.h"
#include "MostlyHarmless/GpuCompute.h"
#include "MostlyHarmless/Matrix4.h"
#include "MostlyHarmless/Vector3.h"

#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

namespace mh
{

class Material;
class Mesh;
class PhysicsWorld;
class RenderSystem;

// What a piece of rubble looks like: one piece of a fractured mesh (Fracture.h). The mesh is
// shared, so it lives as long as any rubble of it does.
struct RubbleShape
{
    std::shared_ptr<Mesh> mesh;
    // Its triangles in the mesh, a run for each material, and the library material of each.
    std::vector<FractureRange> ranges;
    std::vector<std::string> materialIds;
    // The middle of the piece in its mesh, the box round it, and what it holds.
    vector3 centre;
    vector3 halfExtents;
    float volume = 0.f;
};

// The rubble of a scene (Scene::rubble): the pieces what breaks turns into, each a small
// rigid thing that flies, falls, bounces and comes to rest, by the tens of thousands. The
// GPU moves them and draws them; the CPU only says which pieces begin where.
//
// It is for the eye. Rubble pushes nothing, stops nothing and is in nobody's way: no
// collider, no body, no query finds it. What hits and crushes is the falling chunks of a
// Destructible, which are bodies of the physics world.
//
// What a piece knows of the world is the ground: a map of heights over the place the
// scene's destructibles stand in, taken from above from the colliders that are not
// destructibles, and a heap over it that rises where pieces come to rest, so later pieces
// lie on earlier ones. It does not know of a floor over another: rubble from an upper
// storey falls through the storeys under it to the ground.
//
// A piece that has come to rest stays, drawn, until its place is needed: there is room for
// `capacity` pieces, and when there is no more the oldest go.
//
// On a renderer that does not compute on the GPU there is no rubble: what breaks goes.
class MH_API Rubble
{
public:
    Rubble();
    ~Rubble();
    Rubble(const Rubble&) = delete;
    Rubble& operator=(const Rubble&) = delete;

    // How many pieces there is room for, 1024 to 262144: 65536 unless set. Changing it
    // lets go of the pieces there are.
    void setCapacity(int pieces);
    int capacity() const { return m_capacity; }
    // How much of its speed a piece keeps when it bounces (0.25 unless set), how much of
    // its speed along the ground a touch takes (0.35), the speed under which a piece on the
    // ground comes to rest (0.6 m/s), and how long one may move (12 s): after that a piece
    // on the ground lies where it is, and one still in the air is let go.
    void setBounce(float keeps) { m_bounce = keeps < 0.f ? 0.f : (keeps > 0.95f ? 0.95f : keeps); }
    float bounce() const { return m_bounce; }
    void setFriction(float takes) { m_friction = takes < 0.f ? 0.f : (takes > 1.f ? 1.f : takes); }
    float friction() const { return m_friction; }
    void setRestSpeed(float speed) { m_restSpeed = speed > 0.01f ? speed : 0.01f; }
    float restSpeed() const { return m_restSpeed; }
    void setMaxFlight(float seconds) { m_maxFlight = seconds > 0.5f ? seconds : 0.5f; }
    float maxFlight() const { return m_maxFlight; }

    // A shape, by the number it is known by from then on. The same mesh and first run give
    // the same number.
    int addShape(const RubbleShape& shape);
    int shapeCount() const { return static_cast<int>(m_shapes.size()); }
    // Null for a number that is no shape's.
    const RubbleShape* shape(int index) const;
    // Shapes kept under a name, so that whatever breaks the same thing the same way uses the
    // same shapes: a shape is a draw, and a hundred walls of one panel are the panel's
    // pieces, not a hundred times as many. Null when nothing is kept under the name.
    const std::vector<int>* sharedShapes(const std::string& name) const;
    void shareShapes(const std::string& name, std::vector<int> shapes);
    // One piece of a shape. `world` is what takes the shape's mesh to the world where the
    // piece begins (its turn and its size are taken from it, the size as one number);
    // velocity in metres a second and spin in radians a second about each axis, in the
    // world. It begins with the next frame that is drawn.
    void spawn(int shape, const Matrix4& world, const vector3& velocity, const vector3& spin);
    // Lets go of every piece.
    void clear();

    // Pieces begun since it was made or cleared, the places taken now (a piece that has
    // been let go by the GPU still holds its place), and the pieces waiting for a frame.
    std::uint64_t spawned() const { return m_spawned; }
    int placesTaken() const;
    int waiting() const { return static_cast<int>(m_new.size()); }
    // Seconds since a piece last began: after maxFlight of them every piece is at rest.
    float sinceLastSpawn() const { return m_sinceSpawn; }

    // Where the ground is known: the box the map covers, set by the scene from where its
    // destructibles stand. Changing it bakes the map again.
    void setRegion(const vector3& low, const vector3& high);
    // Called by the scene: time passes, and the frame's work is given to the renderer.
    // materialOf gives the material of a library id.
    void update(float dt);
    void submit(RenderSystem& renderSystem, PhysicsWorld* physics, const std::function<const Material*(const std::string&)>& materialOf);
    // Gives the renderer its buffers back. The pieces are gone with them.
    void releaseGpu();

    // How many slots of pieces a run is, and how many runs there are: for whoever tests it.
    int runSize() const { return m_runSize; }
    static constexpr int kRuns = 128;

private:
    // A run of slots, all of one shape, drawn as one list.
    struct Run
    {
        int shape = -1;
        // Slots given so far, and where the next goes once it is full.
        int used = 0;
        int next = 0;
        // When a piece last went into it, in spawns.
        std::uint64_t stamp = 0;
    };
    // What the GPU keeps of a piece: rubble_common.glsl.
    struct Piece
    {
        float position[4];
        float rotation[4];
        float velocity[4];
        float spin[4];
        float centre[4];
        float extra[4];
    };
    struct NewPiece
    {
        Piece piece;
        std::uint32_t slot[4];
    };

    int slotFor(int shape);
    void bakeGround(PhysicsWorld& physics);

    int m_capacity = 65536;
    int m_runSize = 512;
    float m_bounce = 0.25f;
    float m_friction = 0.35f;
    float m_restSpeed = 0.6f;
    float m_maxFlight = 12.f;
    std::vector<RubbleShape> m_shapes;
    std::unordered_map<std::string, std::vector<int>> m_shared;
    std::vector<Run> m_runs;
    std::vector<NewPiece> m_new;
    std::uint64_t m_spawned = 0;
    float m_sinceSpawn = 1.0e9f;
    float m_pendingDt = 0.f;

    // The map of the ground.
    vector3 m_low;
    vector3 m_high;
    bool m_regionSet = false;
    bool m_mapStale = true;
    float m_cell = 1.f;
    int m_mapWidth = 0;
    int m_mapDepth = 0;
    std::vector<float> m_heights;

    GpuCompute* m_compute = nullptr;
    std::uint32_t m_pieces = 0;
    std::uint32_t m_records = 0;
    std::uint32_t m_newBuffer = 0;
    std::uint32_t m_heightBuffer = 0;
    std::uint32_t m_heapBuffer = 0;
    std::size_t m_mapCells = 0;
    bool m_clearGpu = false;
    bool m_noComputeSaid = false;
    // Changes when a piece begins: a shadow map may keep rubble that is all at rest.
    std::uint64_t m_stillStamp = 1;
};

} // namespace mh
