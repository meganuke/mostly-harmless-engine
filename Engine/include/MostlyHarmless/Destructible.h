#pragma once

#include "MostlyHarmless/Api.h"
#include "MostlyHarmless/Layer.h"
#include "MostlyHarmless/Matrix4.h"
#include "MostlyHarmless/Mesh.h"
#include "MostlyHarmless/NodeObject.h"
#include "MostlyHarmless/Quaternion.h"
#include "MostlyHarmless/Vector3.h"

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace mh
{

class MeshInstances;
class PhysicsWorld;
class Scene;

// Where the blocks of a Destructible come from.
enum class DestructibleSource
{
    // The meshes of the nodes under its node, each a block: a building put together from
    // the pieces of a modular kit, used as it is.
    Pieces = 0,
    // One mesh (setMeshId) cut along a grid of cells (setCell), each cell's share a block.
    Cut = 1
};

// One block: the smallest thing that breaks and falls. It is taken for a box, turned any
// way, in the destructible's own space: that box is what stops a body, what damage is
// measured against and what touches the blocks beside it.
struct DestructibleBlock
{
    vector3 position;
    quaternion rotation;
    vector3 halfExtents{0.5f, 0.5f, 0.5f};
    // Kilograms. 0: the box's volume times the destructible's density.
    float mass = 0.f;
    // What it still takes before it breaks. 0: the destructible's blockHealth.
    float health = 0.f;
    // It holds by itself: it stands on the ground. Blocks near the base are anchors without
    // being told (setAnchorHeight).
    bool anchor = false;
    // Set by the destructible: the storey it is in, counted from 0 at the base, and false
    // once it has broken or fallen.
    int floor = 0;
    bool standing = true;
};

enum class DestructibleEventType
{
    // A block took all the damage it could: `block`, its `floor`, where it was.
    BlockBroken = 0,
    // Blocks lost their supports and came down together: how many (`blocks`), their `mass`,
    // the lowest `floor` among them, the middle of them.
    Collapse = 1,
    // Half the blocks a storey had are no longer standing: `floor`. Once for each storey.
    FloorFell = 2,
    // What still stands is no more than destroyedShare of what the building weighed. Once.
    Destroyed = 3
};

struct DestructibleEvent
{
    DestructibleEventType type = DestructibleEventType::BlockBroken;
    int block = -1;
    int floor = -1;
    int blocks = 0;
    float mass = 0.f;
    // In the world.
    vector3 point;
    // Who did it: the node given with the damage that broke the block, or that took away
    // the supports of what came down. Null when nobody was named.
    Node* by = nullptr;
};

// Something that can be broken: a building, a wall, a bridge. It is made of blocks that
// hold each other up. Damage breaks blocks; what is then left without support comes down,
// and the destructible says what happened and who did it.
//
// While it stands it costs the scene next to nothing: its blocks are one body of the
// physics world (a compound with a box for each, PhysicsWorld::createCompound) and are
// drawn by instances, a draw for each kind of piece. No block is a node or a body.
//
// Support. Two blocks touch when their boxes do. A block that rests on another is held by
// it for nothing; a block held from the side, or from above, is one step farther from the
// ground. A block stands while some way leads from it to an anchor in no more than maxSpan
// such steps: a slab on its columns stands, and one that hangs from a far wall by a long
// row of slabs does not. How believable that is for a given model is for the game to see.
//
// It is built when the scene first runs, not in the editor: there the nodes under it are
// what they are.
class MH_API Destructible : public NodeObject
{
public:
    Destructible();
    ~Destructible() override;
    Destructible(const Destructible&) = delete;
    Destructible& operator=(const Destructible&) = delete;

    void setSource(DestructibleSource source);
    DestructibleSource source() const { return m_source; }
    // Cut: the mesh that is cut, as the scene names it, the library material of each of its
    // parts, and the size of a cell of the grid, in the destructible's own space.
    void setMeshId(std::string id);
    const std::string& meshId() const { return m_meshId; }
    void setMaterialIds(std::vector<std::string> ids);
    const std::vector<std::string>& materialIds() const { return m_materialIds; }
    void setCell(const vector3& size);
    const vector3& cell() const { return m_cell; }

    // What a block takes before it breaks, 1 or more: 100 unless set.
    void setBlockHealth(float health);
    float blockHealth() const { return m_blockHealth; }
    // Kilograms a cubic metre of a block's box: 600 unless set, a wall with its holes.
    void setDensity(float density);
    float density() const { return m_density; }
    // How tall a storey is, in the destructible's own space: 3 unless set.
    void setFloorHeight(float height);
    float floorHeight() const { return m_floorHeight; }
    // A block whose underside is within this of the lowest underside stands on the ground:
    // 0.25 unless set.
    void setAnchorHeight(float height);
    float anchorHeight() const { return m_anchorHeight; }
    // The most steps sideways from what holds it that a block stands at: 3 unless set. 0:
    // any number, so only what is cut off from the ground comes down.
    void setMaxSpan(int span);
    int maxSpan() const { return m_maxSpan; }
    // The share of its weight under which the building counts as destroyed: 0.25 unless set.
    void setDestroyedShare(float share);
    float destroyedShare() const { return m_destroyedShare; }
    // The layer of its body, one bit (Layer.h): Environment unless set.
    void setLayer(std::uint32_t layer);
    std::uint32_t layer() const { return m_layer; }

    // The blocks given by code, in place of a source: what they touch and what holds them
    // is worked out from their boxes. It is built from then on.
    void setBlocks(std::vector<DestructibleBlock> blocks);
    // Forgets the blocks: they are made again from the source the next time the scene runs.
    void rebuild();
    bool built() const { return m_built; }
    int blockCount() const { return static_cast<int>(m_blocks.size()); }
    const DestructibleBlock& block(int index) const;
    int standingCount() const { return m_standing; }
    int floorCount() const { return m_floors; }
    // Kilograms: of all its blocks as built, and of those that stand.
    float mass() const { return m_mass; }
    float standingMass() const { return m_standingMass; }
    bool destroyed() const { return m_destroyed; }
    // The blocks that touch a block, for whoever wants to see the graph.
    void neighbours(int index, std::vector<int>& out) const;
    // How many steps from the ground a standing block is (see Support). -1 for a block that
    // does not stand.
    int span(int index) const;
    // The standing block a point of the world is in, or the nearest within `reach`. -1 for none.
    int blockAt(const vector3& worldPoint, float reach = 0.f) const;

    // Damage at a point of the world: every standing block within `radius` of it takes
    // `amount`, less the farther its box is from the point, down to nothing at the radius.
    // A block that has no health left breaks, and what it held may come down. `by` is who
    // did it, for the events. Returns how many blocks it broke (not those that fell).
    int damage(const vector3& worldPoint, float radius, float amount, Node* by = nullptr);
    // The same to one block. False when it does not stand.
    bool damageBlock(int index, float amount, Node* by = nullptr);
    bool breakBlock(int index, Node* by = nullptr);

    // What happened since the update before the last: each event is here for one frame,
    // whenever in the frame it is read. The same events are published on the node's own
    // bus as "blockBroken", "collapse", "floorFell" and "destroyed", with "block", "floor",
    // "blocks", "mass", "point" and "by".
    const std::vector<DestructibleEvent>& events() const { return m_events; }

    // Called by the scene each frame. stepping: the scene simulates (a game, not the editor).
    void update(Scene& scene, float dt, bool stepping);
    // What the scene draws for it. From pieces: a list of copies for each kind of piece.
    int drawKindCount() const { return static_cast<int>(m_kinds.size()); }
    MeshInstances* drawKind(int index);
    // Cut from a mesh: one mesh of the blocks that stand, and for each part of the mesh that
    // was cut the range of its indices and its place in materialIds. Null until it is built.
    const Mesh* cutMesh();
    int cutPartCount() const { return static_cast<int>(m_cutRanges.size()); }
    bool cutPart(int index, std::uint32_t& indexOffset, std::uint32_t& indexCount) const;
    // Gives the renderer its buffers back; the next draw makes them again.
    void releaseGpu();

protected:
    void onDetached() override;

private:
    struct Edge
    {
        int other = 0;
        // 0: the other is under this one, which rests on it. 1: the other rests on this
        // one. 2: they touch by their sides.
        std::uint8_t kind = 2;
    };
    struct Kind
    {
        std::string meshId;
        std::vector<std::string> materialIds;
        std::unique_ptr<MeshInstances> copies;
        // The block each copy is of.
        std::vector<int> blocks;
    };
    struct Drawn
    {
        int kind = -1;
        int copy = -1;
    };

    void finishBlocks();
    void buildFromPieces(Scene& scene);
    void buildFromCut(Scene& scene);
    void solveSupport();
    // Takes a block out of what stands: its part of the body, its copy, its weight.
    void removeBlock(int index);
    // What no longer stands after a change comes down, in groups, with an event each.
    void settle(Node* by);
    void raise(DestructibleEvent event);
    void syncBody(Scene& scene, bool stepping);
    void dropBody();
    vector3 worldPoint(const vector3& local) const;

    DestructibleSource m_source = DestructibleSource::Pieces;
    std::string m_meshId;
    std::vector<std::string> m_materialIds;
    vector3 m_cell{2.f, 3.f, 2.f};
    float m_blockHealth = 100.f;
    float m_density = 600.f;
    float m_floorHeight = 3.f;
    float m_anchorHeight = 0.25f;
    int m_maxSpan = 3;
    float m_destroyedShare = 0.25f;
    std::uint32_t m_layer = kLayerEnvironment;

    bool m_built = false;
    bool m_buildFailed = false;
    std::vector<DestructibleBlock> m_blocks;
    // The edges of block i are m_edges[m_edgeStart[i]] to m_edges[m_edgeStart[i + 1] - 1].
    std::vector<int> m_edgeStart;
    std::vector<Edge> m_edges;
    std::vector<int> m_span;
    // The most steps each block stands at: maxSpan, or more for one that was farther as built.
    std::vector<int> m_limit;
    std::vector<int> m_floorBlocks;
    std::vector<int> m_floorStanding;
    std::vector<bool> m_floorFell;
    float m_baseY = 0.f;
    // A sphere round all the blocks as built, in the destructible's own space: damage that
    // does not reach it reaches no block.
    vector3 m_middle;
    float m_reach = 0.f;
    int m_standing = 0;
    int m_floors = 0;
    float m_mass = 0.f;
    float m_standingMass = 0.f;
    bool m_destroyed = false;

    std::vector<DestructibleEvent> m_events;
    std::vector<DestructibleEvent> m_pending;

    std::vector<Kind> m_kinds;
    std::vector<Drawn> m_drawn;

    // Cut: every block's triangles in one mesh. The indices of each block for each part of
    // the source mesh, and the mesh's own indices, which are those of the blocks that stand,
    // part after part, made again when a block goes.
    struct CutRange
    {
        std::uint32_t offset = 0;
        std::uint32_t count = 0;
    };
    Mesh m_cutMesh;
    std::vector<std::vector<std::vector<std::uint32_t>>> m_cutIndices;
    std::vector<CutRange> m_cutRanges;
    bool m_cutBuilt = false;
    bool m_cutStale = false;

    // The body: a compound of the world it was made in, and the node's pose it was made at.
    PhysicsWorld* m_world = nullptr;
    std::weak_ptr<void> m_worldAlive;
    std::uint32_t m_body = 0;
    std::uint64_t m_bodyRevision = 0;
};

} // namespace mh
