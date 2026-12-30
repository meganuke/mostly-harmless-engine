#pragma once

#include "MostlyHarmless/Api.h"
#include "MostlyHarmless/Fracture.h"
#include "MostlyHarmless/GpuCompute.h"
#include "MostlyHarmless/Layer.h"
#include "MostlyHarmless/Matrix4.h"
#include "MostlyHarmless/Vector3.h"

#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

namespace mh
{

class Material;
class Mesh;
class Node;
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

// The top of something that still stands, as rubble takes it for a floor: a rectangle seen
// from above, turned any way, and how high it is. All in the world.
struct RubbleFloor
{
    // Its middle.
    float x = 0.f;
    float z = 0.f;
    // Half of each of its two sides, as they lie on the ground: (ax, az) and (bx, bz).
    float ax = 0.f;
    float az = 0.f;
    float bx = 0.f;
    float bz = 0.f;
    float top = 0.f;

    // One whose sides lie along x and z, from its low corner to its high one.
    static RubbleFloor box(float lowX, float lowZ, float highX, float highZ, float top)
    {
        RubbleFloor floor;
        floor.x = (lowX + highX) * 0.5f;
        floor.z = (lowZ + highZ) * 0.5f;
        floor.ax = (highX - lowX) * 0.5f;
        floor.bz = (highZ - lowZ) * 0.5f;
        floor.top = top;
        return floor;
    }
};

// The rubble of a scene (Scene::rubble): the pieces what breaks turns into, each a small
// rigid thing that flies, falls, bounces and comes to rest, by the tens of thousands. The
// GPU moves them and draws them; the CPU only says which pieces begin where.
//
// It is for the eye. Rubble pushes nothing, stops nothing and is in nobody's way: no
// collider, no body, no query finds it. What hits and crushes is the falling chunks of a
// Destructible, which are bodies of the physics world. The heap the pieces come to rest in
// can be made ground for the physics world (setHeapSolid): the pieces are still for the eye,
// and the heap they make holds up what walks, drives and falls on it.
//
// What a piece knows of the world is the ground: a map of heights over the place the
// scene's destructibles stand in, taken from above from the colliders that are not
// destructibles, and a heap over it that rises where pieces come to rest, so later pieces
// lie on earlier ones. And the floors of what still stands (setFloors): the tops of the
// blocks of the scene's destructibles, on which a piece comes to rest before it reaches the
// ground, and from which it falls again when the block is no longer there. On a floor the
// pieces lie and do not heap.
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
    // lets go of the pieces there are. The room is in runs of slots, a run for one shape:
    // 1024 runs at most, of 64 slots with 65536 pieces, and never under 8 slots. A shape
    // takes as many runs as it has pieces for, so as many shapes as there are runs can have
    // pieces at once.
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
    // Lets go of every piece, and takes the heap's ground out of the physics world.
    void clear();
    // For another scene in the same place (Scene::load): the pieces, the shapes and the map
    // of the ground go, which were that scene's, and the heap's ground with them. What the
    // game set stays: the capacity, the bounce, the friction, the rest speed, the longest
    // flight, the shadows. Whether the heap is ground the scene reads from its own file.
    void startOver();

    // Pieces begun since it was made or cleared, the places taken now (a piece that has
    // been let go by the GPU still holds its place), and the pieces waiting for a frame.
    std::uint64_t spawned() const { return m_spawned; }
    int placesTaken() const;
    int waiting() const { return static_cast<int>(m_new.size() - m_newHead); }
    // Seconds since a piece last began: after maxFlight of them every piece is at rest.
    float sinceLastSpawn() const { return m_sinceSpawn; }

    // Where the ground is known: the box the map covers, set by the scene from where its
    // destructibles stand. The map covers it out to a grid of 16 m and only grows: it is
    // baked again, and the heap on it starts again, when a box reaches outside it.
    void setRegion(const vector3& low, const vector3& high);
    // How high the ground is taken to be where the map does not say: with no physics world
    // to ask, everywhere. The scene gives the lowest ground its destructibles stand on. 0
    // unless set.
    void setFloor(float height);
    // The floors of what still stands: the tops of the standing blocks of the scene's
    // destructibles, which a scene whose rubble has floors (Scene::setRubbleFloors) gives
    // again when what stands changes. A piece comes to rest on the highest floor that was
    // under it, before the ground; it raises no heap there and does not slide. When the
    // floor a piece lies on is no longer among those given, the piece falls again.
    //
    // A floor counts in the cells of the map it covers the middle of (nine points, 0.4 of a
    // cell from the middle and never more than 0.2 m), alone or with others: floors side by
    // side are one where they meet, with a gap of up to 6 cm between them, and those whose
    // tops are within 0.3 m of the lowest of them are one floor. A cell that is only partly
    // under a floor has none, so a piece beside the edge of a slab, or on a wall thinner
    // than a cell, falls past it. kFloors heights a cell, the highest. One less than
    // kFloorClear over the ground is no floor: the ground under it takes the piece, and its
    // heap. The ground is the map's, or what the map has under it for a floor under a roof.
    // It needs the map: with no physics world there are no floors. What comes up from under
    // a floor passes through it.
    void setFloors(std::vector<RubbleFloor> floors);
    int floorCount() const { return static_cast<int>(m_floorBoxes.size()); }
    static constexpr int kFloors = 8;
    static constexpr float kFloorClear = 0.6f;
    // Called by the scene: time passes, and the frame's work is given to the renderer.
    // materialOf gives the material of a library id.
    void update(float dt);
    void submit(RenderSystem& renderSystem, PhysicsWorld* physics, const std::function<const Material*(const std::string&)>& materialOf);
    // Gives the renderer its buffers back. The pieces are gone with them.
    void releaseGpu();

    // How many slots of pieces a run is, and how many runs there are: for whoever tests it.
    int runSize() const { return m_runSize; }
    // The most runs there are, and how many runs a shape first grows through before it has
    // to take one elsewhere: runs in a row are one draw.
    static constexpr int kRuns = 1024;
    static constexpr int kRunsInRow = 8;
    int runCount() const { return static_cast<int>(m_runs.size()); }
    // Whether the rubble is drawn into the shadow maps: on unless set. With many shapes
    // lying, the shadow passes are most of what rubble costs to draw.
    void setCastShadows(bool casts) { m_castShadows = casts; }
    bool castShadows() const { return m_castShadows; }

    // The heap as ground: off unless set. On, the heap is read back from the GPU as the
    // pieces come to rest, five times a second at most, and stands in the physics world as
    // height sheets (PhysicsWorld::createHeightSheet): a character walks up it, a ray stops
    // at it and a box rests on it. It needs the map of the ground, so a physics world.
    //
    // Only where rubble lies kHeapSolidHeight deep or more is there ground, with a foot
    // one cell out that goes down to the ground the heap lies on; everywhere else nothing
    // is added to the world. The ground is the heap as it is seen, not as it is counted:
    // where many pieces came to rest in one frame the count of a cell stands over what
    // lies there, so no cell is taken steeper over the cells round it than rubble lies
    // (a metre up for a metre along), nor higher than all eight of them. One cell of
    // rubble by itself is therefore no ground. Against a wall, a kerb or a roof's edge that stands more than
    // a step over it the heap runs level and stops there, and a heap up on such a thing is
    // ground only two cells in from an edge that has rubble under it. What is inside the
    // heap as it rises is put on top of it (PhysicsWorld::liftOntoHeightSheet); what is
    // under it passes up through it. The map is in sheets of kHeapTile cells a side, and
    // only the sheets whose rubble changed are made again. clear, startOver and turning
    // this off take the sheets out of the world at once.
    void setHeapSolid(bool solid);
    bool heapSolid() const { return m_heapSolid; }
    // The layer of that ground, one bit (Layer.h): kLayerDefault unless set. Changing it
    // makes the sheets again.
    void setHeapLayer(std::uint32_t layer);
    std::uint32_t heapLayer() const { return m_heapLayer; }
    // Whether a compound of the physics world (PhysicsHit::compound,
    // PhysicsContact::otherCompound) is a sheet of the heap.
    bool isHeap(std::uint32_t compound) const;
    // How many sheets stand in the world now, and how many times one was made or made
    // again since the rubble was.
    int heapSheets() const;
    std::uint64_t heapSheetsMade() const { return m_heapMade; }
    // Called by the scene between steps, with the nodes where the last step left them: the
    // heap as it was last read becomes the sheets. owner is the node a ray that hits the
    // heap gives (the scene's root); with no physics world the sheets go.
    void settleHeap(PhysicsWorld* physics, Node* owner);
    // The scene's bodies leave the physics world (the scene stops running, or leaves a
    // world it shared): so do the sheets. They are made again from the heap as it was last
    // read when settleHeap next has a world.
    void leaveWorld();
    // The boxes of the world, each as its low and its high corner, where the heap's ground
    // went lower or away since this was last asked. The heap wakes the bodies there itself:
    // this is for what lies there with no body of its own to wake (the chunks of a
    // Destructible that came to rest, Destructible::wakeChunks). False when there are none.
    bool takeHeapLowered(std::vector<std::pair<vector3, vector3>>& boxes);
    static constexpr int kHeapTile = 31;
    static constexpr float kHeapSolidHeight = 0.1f;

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

    // The pieces waiting are those of m_new from here on: what has been sent is dropped from
    // the front in one go when the list empties, not moved down every frame.
    std::size_t m_newHead = 0;
    // How many times each run has been given to another shape, and what that number was
    // for the run of each waiting piece when it was queued: a piece whose run has since gone
    // to another shape is not sent.
    std::vector<std::uint32_t> m_runTimes;
    std::vector<std::uint32_t> m_newTimes;
    // The runs given to another shape since the last frame: the GPU empties each, whole,
    // before the frame's new pieces go in.
    std::vector<int> m_emptied;
    std::vector<NewPiece> m_sending;
    // setFloor, and the level the GPU's one-cell map was last written with.
    float m_floor = 0.f;
    float m_floorWritten = 0.f;
    // The runs each shape holds, in the order it took them, and which of them its next
    // piece goes over once every run is taken; the run a shape with none takes next.
    std::vector<std::vector<int>> m_shapeRuns;
    std::vector<int> m_shapeOver;
    int m_nextTaken = 0;
    // How many runs nobody has: with none there is nothing to look for.
    int m_freeRuns = 0;
    bool m_castShadows = true;
    void startRuns();
    int freeRunFor(int shape) const;

    // The heap as ground. A sheet of the map: the compound it is in the world (0: none),
    // the heights it was made of and the box it fills.
    struct HeapSheet
    {
        std::uint32_t compound = 0;
        std::vector<float> heights;
        vector3 low;
        vector3 high;
    };
    enum class HeapKind
    {
        None,
        Ground,
        Foot,
        Wall
    };
    HeapKind heapVertex(int x, int z, float& height, float& floor) const;
    // Whether the map's ground from a cell to one beside it is a hillside, and not a wall
    // or an edge, though it rises more than a step: as `slopes` of rubble_step.
    bool heapSlopes(int x, int z, int dx, int dz) const;
    // The heap's ground went lower or away in a box: the bodies there wake, and the box is
    // kept for takeHeapLowered unless keep is false.
    void heapWentDown(const vector3& low, const vector3& high, bool keep = true);
    void levelHeap();
    void makeHeapSheet(std::size_t index);
    // lowered false: the sheets go with the world they were in (leaveWorld), the heap
    // itself has not gone lower, and no box is kept for takeHeapLowered.
    void dropHeapSheets(bool lowered = true);
    void heapStartsAgain();
    void takeHeap(GpuCompute* compute);
    bool m_heapSolid = false;
    std::uint32_t m_heapLayer = kLayerDefault;
    PhysicsWorld* m_world = nullptr;
    std::weak_ptr<void> m_worldAlive;
    Node* m_heapOwner = nullptr;
    std::vector<HeapSheet> m_heapSheets;
    int m_heapSheetsWide = 0;
    // The heap as it last came from the GPU, in counts, and where the bytes of a readback
    // land; how deep the rubble of each cell is taken to lie, in metres (levelHeap), and
    // what the sheets were last made of.
    std::vector<std::uint32_t> m_heapRead;
    std::vector<std::uint32_t> m_heapArriving;
    std::vector<float> m_heapLevel;
    std::vector<float> m_heapMadeOf;
    std::uint32_t m_heapTicket = 0;
    int m_heapTicketAge = 0;
    // Which heap a readback is of: it starts again with the map and with clear.
    std::uint32_t m_heapEpoch = 1;
    std::uint32_t m_heapTicketEpoch = 0;
    // The GPU's heap may be other than the one last asked for; one has arrived that the
    // sheets are not made of yet; every sheet is to be looked at again.
    bool m_heapChanged = false;
    bool m_heapPending = false;
    bool m_heapAll = false;
    float m_heapSince = 1.0e9f;
    std::uint64_t m_heapMade = 0;
    std::vector<std::pair<vector3, vector3>> m_heapLowered;

    // Appended. The floors as they were given, and as the GPU has them: kFloors heights for
    // each cell of the map, or for one cell when there is no map or no floor.
    std::vector<RubbleFloor> m_floorBoxes;
    std::vector<float> m_floorTops;
    std::uint32_t m_floorBuffer = 0;
    std::size_t m_floorCells = 0;
    // To be laid out on the map and written again; written since the last step, so the
    // pieces that lie on a floor look whether it is still there.
    bool m_floorsStale = false;
    bool m_floorsChanged = false;
    void layFloors();
};

} // namespace mh
