#pragma once

#include "MostlyHarmless/Api.h"
#include "MostlyHarmless/Layer.h"
#include "MostlyHarmless/Matrix4.h"
#include "MostlyHarmless/NodeObject.h"
#include "MostlyHarmless/Vector2.h"
#include "MostlyHarmless/Vector3.h"

#include <cstddef>
#include <cstdint>
#include <memory>
#include <vector>

namespace mh
{

class CharacterController;
class Node;
class PhysicsWorld;

// Something an agent walks round: a circle on the floor and how it moves. Another agent, a
// character, a body that is pushed about.
struct NavObstacle
{
    vector3 position;
    // Metres a second.
    vector3 velocity;
    float radius = 0.4f;
    // Whose it is, to tell it from the agent that asks. Never read through.
    const Node* owner = nullptr;
};

// A floor cut into square cells, each one walkable or not, and the paths across it. The
// cells lie on the XZ plane; every walkable cell keeps the height of its floor, and two
// neighbours are joined only when their floors are within a step of each other.
//
// It knows nothing of the scene: Navigation fills one from the colliders, a generator or a
// test fills one by hand. findPath keeps its working memory in the grid, so one grid is
// asked from one thread at a time.
class MH_API NavGrid
{
public:
    // origin is the corner of cell (0, 0) with the least x and z, and the height the floors
    // are measured from. Every cell starts not walkable.
    void reset(const vector3& origin, float cellSize, int cols, int rows);
    void clear();

    int cols() const { return m_cols; }
    int rows() const { return m_rows; }
    float cellSize() const { return m_cellSize; }
    const vector3& origin() const { return m_origin; }
    bool empty() const { return m_cols <= 0 || m_rows <= 0; }
    // Goes up every time a cell changes: a path found before is then out of date.
    std::uint64_t revision() const { return m_revision; }
    // The largest difference of floor between two cells an agent steps across.
    void setStepHeight(float step);
    float stepHeight() const { return m_step; }

    bool inside(int x, int z) const { return x >= 0 && z >= 0 && x < m_cols && z < m_rows; }
    // False outside the grid.
    bool walkable(int x, int z) const;
    // floorY is the height of the floor, in the world. Outside the grid: nothing.
    void setCell(int x, int z, bool walkable, float floorY);
    float floorY(int x, int z) const;
    int walkableCount() const;

    // The cell a point is over. False outside the grid.
    bool cellAt(const vector3& world, int& x, int& z) const;
    // The middle of a cell, on its floor.
    vector3 cellCenter(int x, int z) const;
    // The walkable cell nearest a point, looking up to maxRing cells away. A point outside
    // the grid is first brought to its edge.
    bool nearestWalkable(const vector3& world, int& x, int& z, int maxRing = 6) const;
    // True when the straight line between two points crosses walkable cells only, with no
    // step too high on the way.
    bool lineClear(const vector3& from, const vector3& to) const;

    // The points to walk through from one place to another, the first after `from` and the
    // last the goal, each on its floor. A start or a goal on a cell that is not walkable is
    // moved to the nearest one that is. False, and out empty, when there is no way.
    bool findPath(const vector3& from, const vector3& to, std::vector<vector3>& out) const;
    // The same, with the cells under some obstacles closed for this one search: each
    // obstacle's circle, wider by `clearance` (the radius of who walks). The cell the path
    // starts on stays open.
    bool findPath(
        const vector3& from,
        const vector3& to,
        std::vector<vector3>& out,
        const std::vector<NavObstacle>& closed,
        float clearance) const;

private:
    int index(int x, int z) const { return z * m_cols + x; }
    bool canStep(int fromIndex, int toIndex) const;
    bool canMove(int x, int z, int dx, int dz) const;
    bool lineOpen(const vector3& from, const vector3& to, bool closures) const;
    bool search(const vector3& from, const vector3& to, std::vector<vector3>& out, bool closures) const;

    vector3 m_origin;
    float m_cellSize = 0.5f;
    float m_step = 0.4f;
    int m_cols = 0;
    int m_rows = 0;
    std::uint64_t m_revision = 1;
    std::vector<std::uint8_t> m_walkable;
    std::vector<float> m_floor;

    // findPath's working memory: a cell's entries count when its stamp is this search's.
    mutable std::vector<float> m_cost;
    mutable std::vector<int> m_cameFrom;
    mutable std::vector<std::uint32_t> m_stamp;
    mutable std::vector<std::uint8_t> m_closed;
    // A cell is under an obstacle in this search when its entry is the search's number.
    mutable std::vector<std::uint32_t> m_shut;
    mutable std::uint32_t m_search = 0;
};

// What a NavMesh is built for: who walks on it and how finely the world is measured.
struct NavMeshSettings
{
    // The side and the height of the boxes the world is cut into before the floor is found.
    // The side is usually half the agent's radius or less.
    float cellSize = 0.2f;
    float cellHeight = 0.1f;
    float agentRadius = 0.4f;
    float agentHeight = 1.8f;
    // The highest step an agent walks up or down.
    float stepHeight = 0.4f;
    // The steepest floor an agent walks on, in degrees from level.
    float maxSlope = 45.f;
};

// A way between two places of a NavMesh that is not floor: a drop, a jump, a ladder. A path
// that takes it has the two ends one after the other, and whoever walks it goes straight
// from one to the other.
struct NavMeshLink
{
    vector3 from;
    vector3 to;
    bool bothWays = true;
    // How near its ends the floor must be for the link to join it.
    float radius = 0.5f;
};

// A part of a NavMesh's floor that costs more or less to cross (mud, a road), or is not to
// be walked on at all: what stands on the floor inside a box that may be turned about Y.
struct NavMeshArea
{
    // The four corners of the box seen from above, in order round it.
    vector3 corners[4];
    // The heights it reaches from and to.
    float low = 0.f;
    float high = 0.f;
    // What a metre across it counts for in a path, a metre of plain floor being 1. Zero or
    // less: no floor.
    float cost = 1.f;
};

// A floor as polygons, built with Recast from the triangles of what stands still, and the
// paths across it, found with Detour. Unlike a NavGrid it follows walls at any angle, has
// floors one above another (a bridge, a second storey) and ramps, and keeps the agent's
// radius away from every wall and its height under every ceiling.
//
// It knows nothing of the scene: Navigation gives it the triangles of the colliders, a test
// gives it some by hand. One mesh is asked from one thread at a time.
class MH_API NavMesh
{
public:
    NavMesh();
    ~NavMesh();
    NavMesh(const NavMesh&) = delete;
    NavMesh& operator=(const NavMesh&) = delete;

    // triangles: three points each, counter-clockwise seen from the side one walks on.
    // boxMin and boxMax bound what is measured. False, and an empty mesh, when nothing
    // inside can be walked on.
    bool build(
        const std::vector<vector3>& triangles,
        const vector3& boxMin,
        const vector3& boxMax,
        const NavMeshSettings& settings,
        const std::vector<NavMeshLink>& links = {},
        const std::vector<NavMeshArea>& areas = {});
    // Builds again the part of a built mesh that a box touches, with what stands there now:
    // a door that opened, a wall that fell. The rest is left as it is. triangles must hold
    // everything inside the box grown by rebuildMargin() to the sides (more does no harm).
    // The links and the areas are those of the build. False on a mesh never built.
    bool rebuild(const std::vector<vector3>& triangles, const vector3& boxMin, const vector3& boxMax);
    // How far beyond a box rebuild looks, to the sides: up to a tile and its border.
    float rebuildMargin() const;
    void clear();
    // Changes places with another mesh.
    void swap(NavMesh& other) { m_impl.swap(other.m_impl); }
    bool empty() const;
    int polygonCount() const;
    int tileCount() const;

    // The point of the floor nearest a point, looking `reach` metres to the sides and
    // `reachUp` up and down. False when there is no floor that near.
    bool nearest(const vector3& at, vector3& out, float reach = 3.f, float reachUp = 2.f) const;
    // The height of the floor right under or over a point (within reachUp). False off it.
    bool floorAt(const vector3& at, float& y, float reachUp = 1.5f) const;
    // True when the straight line between two points, along the floor, leaves it nowhere.
    bool lineClear(const vector3& from, const vector3& to) const;
    // The points to walk through from one place to another, the first after `from` and the
    // last the goal, each on the floor. A start or a goal off the floor is moved to the
    // nearest place on it. False, and out empty, when there is no way. links, when given,
    // has for each point of the path 1 when it is the far end of a NavMeshLink: the stretch
    // that ends there is not floor.
    bool findPath(
        const vector3& from,
        const vector3& to,
        std::vector<vector3>& out,
        std::vector<std::uint8_t>* links = nullptr) const;
    // The same, keeping clear of some things that stand still: where the straight way runs
    // into one, the path goes through a point to one side of it.
    bool findPath(
        const vector3& from,
        const vector3& to,
        std::vector<vector3>& out,
        const std::vector<NavObstacle>& closed,
        float clearance) const;

    // The sides of its polygons, two points a line, added to out; the sides no other polygon
    // shares (the edge of the floor) go to `border` when given, and to out when not.
    void outline(std::vector<vector3>& out, std::vector<vector3>* border = nullptr) const;

private:
    struct Impl;
    std::unique_ptr<Impl> m_impl;
};

class Node;
// The links and the areas the nodes under `root` ask for by their names ("NavLink ...",
// "NavArea <cost> ...": see Navigation), added to the two lists. What a Navigation reads at
// each bake, and a Swarm for the cost of its own way.
MH_API void navigationNodes(const Node& root, float linkRadius, std::vector<NavMeshLink>& links, std::vector<NavMeshArea>& areas);

// How a Navigation holds the floor.
enum class NavMethod
{
    // Polygons (NavMesh): the default on the XZ plane.
    Mesh,
    // Square cells (NavGrid): what the XY plane always uses.
    Grid
};

// The plane a Navigation's area lies on.
enum class NavPlane
{
    // The floor of a 3D world: x and z, with y up.
    XZ,
    // A 2D world seen from the front or from above: x and y, at the node's z.
    XY
};

// The walkable floor of a scene (NavGrid), measured from its colliders. The node is the
// middle of the area and the height of its floor: the area is `size` wide and deep around
// it, and unrotated (the node's rotation and scale do not turn or stretch the grid).
//
// bake asks the physics world, cell by cell: a ray down finds the floor, and a cell is
// walkable when there is one and an agent of the given radius and height fits standing on
// it. Only what stands still counts: bodies that move, characters and triggers are left
// out. The grid is not kept in the scene file; it is measured again when the scene starts
// (bakeOnStart) and whenever requestBake is called, as after a level is generated.
//
// On the XY plane (setPlane), for a 2D world, the area is `size` wide and high around the
// node, at the node's z, and there is no floor to look for: a cell is walkable when an
// agent's circle there touches no static collider. The agent height, the step and the
// probes are not used, and the grid keeps its cells' rows along y (NavGrid's z).
//
// With the mesh, two kinds of nodes of the scene are read at each bake, by their names:
//   "NavLink ..." with a child node: a way that is not floor (NavMeshLink) from the node to
//       its first child, both ways unless the name has "one way" in it. A drop, a jump, a
//       ladder. An agent that takes it goes straight from one end to the other.
//   "NavArea <cost> ..." with a box Collider (make it a trigger): the floor inside the box
//       costs that much a metre in a path, plain floor being 1 ("NavArea 4 mud"); with 0 it
//       is not floor at all.
//
// A scene may have several, for agents of several sizes: each agent uses the one made for
// the narrowest agent that is at least as wide as itself (Scene::navigationFor), and
// Scene::navigation is the first active one.
class MH_API Navigation : public NodeObject
{
public:
    Navigation();
    ~Navigation() override;

    void setPlane(NavPlane plane) { m_plane = plane; }
    // Mesh by default. On the XY plane the grid is used whatever is set here.
    void setMethod(NavMethod method) { m_method = method; }
    NavMethod method() const { return m_method; }
    // True when the floor is held as a NavMesh: the Mesh method on the XZ plane.
    bool usesMesh() const { return m_method == NavMethod::Mesh && m_plane == NavPlane::XZ; }
    NavPlane plane() const { return m_plane; }
    // A point or a direction of the world as the grid has it, and back: the same on XZ; on
    // XY the grid's z is the world's y, and its floor height the world's z.
    vector3 toGrid(const vector3& world) const
    {
        return m_plane == NavPlane::XY ? vector3{world.x, world.z, world.y} : world;
    }
    vector3 toWorld(const vector3& grid) const { return toGrid(grid); }

    // Width (x) and depth (z) of the area, in metres.
    void setSize(const vector2& size);
    const vector2& size() const { return m_size; }
    void setCellSize(float metres);
    float cellSize() const { return m_cellSize; }
    void setAgentRadius(float metres);
    float agentRadius() const { return m_agentRadius; }
    void setAgentHeight(float metres);
    float agentHeight() const { return m_agentHeight; }
    // The highest step an agent walks up or down between two cells.
    void setStepHeight(float metres);
    float stepHeight() const { return m_stepHeight; }
    // How far above the node the ray that looks for the floor starts, and how far below
    // the node it reaches. Under a roof, keep the first lower than the ceiling; on open
    // ground with hills, raise both to the hills' height.
    void setProbeUp(float metres);
    float probeUp() const { return m_probeUp; }
    void setProbeDown(float metres);
    float probeDown() const { return m_probeDown; }
    // Which layers are floor and obstacle. Default and Environment by default.
    void setLayerMask(std::uint32_t mask) { m_layerMask = mask; }
    std::uint32_t layerMask() const { return m_layerMask; }
    void setBakeOnStart(bool bake) { m_bakeOnStart = bake; }
    bool bakeOnStart() const { return m_bakeOnStart; }

    // Measures the grid now. world is the node's world matrix. The colliders must be in
    // the physics world already, which they are from the first step of a running scene.
    void bake(PhysicsWorld& physics, const Matrix4& world);
    // Measures it again at the next update of a running scene.
    void requestBake()
    {
        ++m_requests;
        m_bakePending = true;
        // What was just made enters the physics world at the next step.
        m_wait = 1;
    }
    // The same for what stands inside a box of the world only: a door that opened, a wall
    // that fell. With the mesh only the part the box touches is built again, which is much
    // quicker than the whole; with the grid, and before the first bake, it is the whole.
    void requestBake(const vector3& boxMin, const vector3& boxMax);
    // That, now. False when the whole had to be baked instead.
    bool bakeBox(PhysicsWorld& physics, const Matrix4& world, const vector3& boxMin, const vector3& boxMax);
    bool bakePending() const { return m_bakePending; }
    bool baked() const { return m_baked; }
    // Bakes the mesh of a running scene on another thread, so a large level does not hold a
    // frame: the triangles are taken from the colliders when the bake is asked for, the mesh
    // is built aside and takes the place of the old one when it is ready, some updates
    // later. Meanwhile the agents go on with the old mesh, or wait when there is none yet.
    // Off by default. A part baked again (requestBake with a box), the grid, bake() called
    // straight and a build for the browser are done at once.
    void setBakeInBackground(bool background) { m_background = background; }
    bool bakeInBackground() const { return m_background; }
    // True while a mesh is being built on another thread.
    bool baking() const { return m_job != nullptr; }
    // How long the last bake took, in milliseconds.
    float bakeMs() const { return m_bakeMs; }

    // The grid is empty when the floor is held as a mesh, and the mesh when as a grid.
    NavGrid& grid() { return m_grid; }
    const NavGrid& grid() const { return m_grid; }
    const NavMesh& mesh() const { return m_mesh; }
    // Points of the world, whatever the plane.
    // links, when given, has 1 for each point that is the far end of a link (NavMeshLink).
    bool findPath(
        const vector3& from,
        const vector3& to,
        std::vector<vector3>& out,
        std::vector<std::uint8_t>* links = nullptr) const
    {
        if (links)
        {
            links->clear();
        }
        if (usesMesh())
        {
            return m_mesh.findPath(from, to, out, links);
        }
        const bool found = m_grid.findPath(toGrid(from), toGrid(to), out);
        if (m_plane == NavPlane::XY)
        {
            for (vector3& point : out)
            {
                point = toWorld(point);
            }
        }
        return found;
    }

    // What an agent asks while it walks. The points are as the grid has them (toGrid), and
    // so are the answers.
    // Goes up whenever the floor changes: a path found before is then out of date.
    std::uint64_t revision() const { return usesMesh() ? m_meshRevision : m_grid.revision(); }
    // True when the straight line between two points stays on the floor.
    bool lineClear(const vector3& from, const vector3& to) const
    {
        return usesMesh() ? m_mesh.lineClear(from, to) : m_grid.lineClear(from, to);
    }
    // The height of the floor under a point. False where there is none.
    bool floorAt(const vector3& at, float& y) const;
    // A number no other navigation of this run has or had: what tells one from another
    // that was made where it was.
    std::uint64_t serial() const { return m_serial; }
    // A path that keeps clear of some things that stand still (NavGrid::findPath).
    bool findPathRound(
        const vector3& from,
        const vector3& to,
        std::vector<vector3>& out,
        const std::vector<NavObstacle>& closed,
        float clearance) const
    {
        return usesMesh() ? m_mesh.findPath(from, to, out, closed, clearance)
                          : m_grid.findPath(from, to, out, closed, clearance);
    }
    // How near a point of a path counts as reached for an agent turned off its line.
    float slack() const { return m_grid.cellSize() * 0.75f; }

    // Called by the scene every update while it runs.
    void update(PhysicsWorld& physics, const Matrix4& world);

private:
    void bakeMesh(PhysicsWorld& physics, const vector3& centre);
    struct MeshInput;
    void gatherMesh(PhysicsWorld& physics, const vector3& centre, MeshInput& out) const;
    bool finishBackground(bool wait);
    struct Job;
    std::unique_ptr<Job> m_job;
    bool m_background = false;
    std::uint32_t m_requests = 0;
    void meshBox(const vector3& centre, vector3& low, vector3& high) const;

    NavPlane m_plane = NavPlane::XZ;
    NavMethod m_method = NavMethod::Mesh;
    vector2 m_size{40.f, 40.f};
    float m_cellSize = 0.5f;
    float m_agentRadius = 0.4f;
    float m_agentHeight = 1.8f;
    float m_stepHeight = 0.4f;
    float m_probeUp = 1.f;
    float m_probeDown = 1.f;
    std::uint32_t m_layerMask = kLayerDefault | kLayerEnvironment;
    bool m_bakeOnStart = true;

    NavGrid m_grid;
    NavMesh m_mesh;
    std::uint64_t m_meshRevision = 1;
    std::uint64_t m_serial = 0;
    bool m_baked = false;
    bool m_bakePending = false;
    bool m_started = false;
    // Updates to wait before a bake: the colliders enter the world at the step after the
    // update that asked.
    int m_wait = 0;
    float m_bakeMs = 0.f;
    // A part to bake again (requestBake with a box), when m_partPending.
    bool m_partPending = false;
    vector3 m_partMin;
    vector3 m_partMax;
};

enum class NavAgentState
{
    Idle,     // no destination
    Moving,   // on its way
    Arrived,  // at the destination
    NoPath    // there is no way to the destination, or no baked Navigation in the scene
};

// Walks its node to a destination along the scene's Navigation. A behaviour says where
// (setDestination); the scene moves the node every update while it runs. A node that has a
// CharacterController is moved through it (setDesiredVelocity), so it collides and falls
// as a character does; a node without one is moved directly and kept on the grid's floor.
//
// With avoidance on (the default) it walks round what is in its way and moves: the other
// agents, and the characters and the bodies that are not static within reach (boxes, spheres
// and capsules, each taken as a circle on the floor). It turns aside or slows down so as
// not to run into them, staying on the walkable floor. When something that stands still
// keeps it from going on for a second, it looks for another way round it; when there is
// none it waits, and blocked() says so.
class MH_API NavAgent : public NodeObject
{
public:
    NavAgent();

    // Metres a second.
    void setSpeed(float speed);
    float speed() const { return m_speed; }
    // It has arrived when it is this near the destination.
    void setStoppingDistance(float metres);
    float stoppingDistance() const { return m_stoppingDistance; }
    // Degrees a second the node turns to face the way it walks (+Z forward). 0 leaves the
    // node's rotation alone, and so does a Navigation on the XY plane: a 2D game flips or
    // turns its sprite by velocity().
    void setTurnSpeed(float degreesPerSecond);
    float turnSpeed() const { return m_turnSpeed; }
    // How wide it is, for the others to keep clear of and to keep clear of them. It does
    // not change where the floor is walkable: that is the Navigation's agent radius.
    void setRadius(float metres);
    float radius() const { return m_radius; }
    // Walks round the other agents and what moves. Off: it follows its path and nothing else.
    void setAvoidance(bool avoid) { m_avoidance = avoid; }
    bool avoidance() const { return m_avoidance; }
    // Which layers of characters and moving bodies it walks round. All by default. The
    // other agents are walked round whatever their layer.
    void setAvoidLayers(std::uint32_t mask) { m_avoidLayers = mask; }
    std::uint32_t avoidLayers() const { return m_avoidLayers; }

    // A point in the world. The path is found at the next update, and again when the
    // Navigation is baked again.
    void setDestination(const vector3& world);
    // Stops where it is.
    void stop();
    bool hasDestination() const { return m_hasDestination; }
    const vector3& destination() const { return m_destination; }
    NavAgentState state() const { return m_state; }
    bool arrived() const { return m_state == NavAgentState::Arrived; }
    // True while it crosses a link of the mesh (a drop, a jump, a ladder).
    bool onLink() const { return m_onLink; }
    // The points still to walk through, the next one first.
    const std::vector<vector3>& path() const { return m_path; }
    int pathIndex() const { return m_pathIndex; }
    // What it moved at in the last update, metres a second.
    const vector3& velocity() const { return m_velocity; }
    // True while something keeps it from going on and there is no way round.
    bool blocked() const { return m_blocked; }

    // Called by the scene every update while it runs. navigation, agents (every agent of
    // the scene as a circle, this one among them) and physics may be null.
    void update(
        float dt,
        const Navigation* navigation,
        CharacterController* character,
        const std::vector<NavObstacle>* agents = nullptr,
        const PhysicsWorld* physics = nullptr);

private:
    void lookForMovers(const PhysicsWorld& physics, const vector3& position, float reach, float elapsed, bool flat);
    // The velocity nearest `wanted` that runs into nothing of m_near and stays on the floor.
    // ahead is how far the floor is looked at; through leaves the other agents out.
    vector3 steer(const vector3& position, const vector3& wanted, const Navigation& navigation, float ahead, bool through) const;

    float m_speed = 3.5f;
    float m_stoppingDistance = 0.1f;
    float m_turnSpeed = 540.f;
    float m_radius = 0.4f;
    bool m_avoidance = true;
    std::uint32_t m_avoidLayers = kLayerAll;

    bool m_hasDestination = false;
    bool m_pathDirty = false;
    vector3 m_destination;
    NavAgentState m_state = NavAgentState::Idle;
    std::vector<vector3> m_path;
    // For each point of the path, 1 when the stretch that ends there is a link, not floor.
    std::vector<std::uint8_t> m_pathLinks;
    int m_pathIndex = 0;
    std::uint64_t m_pathRevision = 0;
    vector3 m_velocity;

    // What moves within reach, looked for a few times a second and carried along at its
    // own speed between two looks.
    struct Mover
    {
        NavObstacle circle;
        // Where it was at the last look, to tell how fast it goes.
        vector3 seenAt;
        bool seen = false;
    };
    std::vector<Mover> m_movers;
    float m_sinceLook = 0.f;
    // What it steers round in this update: the agents and the movers that are near.
    // The agents come first, m_nearAgents of them.
    std::vector<NavObstacle> m_near;
    std::size_t m_nearAgents = 0;
    // The way it turned last, kept to so it does not waver between two.
    vector3 m_steered;
    // Where it was when it last measured how far it got, and for how long it has not got on.
    vector3 m_progressFrom;
    float m_progressTime = 0.f;
    float m_stuckTime = 0.f;
    bool m_blocked = false;
    bool m_onLink = false;
};

} // namespace mh
