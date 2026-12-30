#pragma once

#include "MostlyHarmless/Api.h"
#include "MostlyHarmless/Fracture.h"
#include "MostlyHarmless/Layer.h"
#include "MostlyHarmless/Matrix4.h"
#include "MostlyHarmless/Mesh.h"
#include "MostlyHarmless/NodeObject.h"
#include "MostlyHarmless/Quaternion.h"
#include "MostlyHarmless/Vector3.h"

#include <array>
#include <cstdint>
#include <memory>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace mh
{

class MeshInstances;
class PhysicsWorld;
class Scene;
struct RubbleFloor;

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
    // once it has broken or come off. A block that has lost its supports stands until its
    // warning runs out.
    int floor = 0;
    bool standing = true;
};

enum class DestructibleEventType
{
    // A block took all the damage it could: `block`, its `floor`, where it was.
    BlockBroken = 0,
    // Blocks that lost their supports came off together: how many (`blocks`), their `mass`,
    // the lowest `floor` among them, the middle of them, and into how many chunks that
    // fall as bodies (`chunks`; 0 when they crumbled where they were).
    Collapse = 1,
    // Half the blocks a storey had are no longer standing: `floor`. Once for each storey.
    FloorFell = 2,
    // What still stands is no more than destroyedShare of what the building weighed. Once.
    Destroyed = 3,
    // Blocks have lost their supports and will come off in `seconds`: the same `blocks`,
    // `mass`, `floor` and middle the Collapse that follows has.
    CollapseWarning = 4,
    // A falling chunk hit something: what (`other`, the node behind it, or null), where,
    // how fast (`speed`, metres a second) and how hard (`impulse`, newton seconds), the
    // chunk's `mass`, and one of its blocks.
    Impact = 5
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
    // Collapse: how many chunks. CollapseWarning: how long until it comes off.
    int chunks = 0;
    float seconds = 0.f;
    // Impact.
    Node* other = nullptr;
    float speed = 0.f;
    float impulse = 0.f;
};

// Something that can be broken: a building, a wall, a bridge. It is made of blocks that
// hold each other up. Damage breaks blocks; what is then left without support comes down,
// and the destructible says what happened and who did it.
//
// While it stands it costs the scene next to nothing: its blocks are one body of the
// physics world (a compound with a box for each, PhysicsWorld::createCompound) and are
// drawn by instances, the same kind of piece of every destructible of the scene in one
// draw. No block is a node or a body.
//
// Support. Two blocks touch when their boxes do. A block that rests on another is held by
// it for nothing; a block held from the side, or from above, is one step farther from the
// ground. A block stands while some way leads from it to an anchor in no more than maxSpan
// such steps: a slab on its columns stands, and one that hangs from a far wall by a long
// row of slabs does not. How believable that is for a given model is for the game to see.
//
// What loses its supports is condemned: it stands for the time of the warning, so that
// whoever is under it can get out, and then comes off. It falls as chunks, each a body of
// the physics world made of the blocks of one part of the building (chunkSize), which hit
// what is under them and say so. The moving chunks of all destructibles are limited
// (setMaxMovingChunks): what would be one too many crumbles where it is. A chunk that has
// come to rest stops being a body of its own: the heavy ones lie as one more static
// body, and the light ones (smallChunkMass) as nothing anybody can be stuck on.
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
    // The inside of what it is made of, shown where it is cut or broken: the faces on the
    // cuts of a mesh cut into blocks, and the faces inside the pieces a block breaks into.
    // The library material they are drawn with (none: the first of the block's own), and how
    // many times a unit of length its texture repeats: once unless set.
    void setInsideMaterialId(std::string id);
    const std::string& insideMaterialId() const { return m_insideMaterialId; }
    void setInsideUvScale(float scale);
    float insideUvScale() const { return m_insideUvScale; }
    // How many pieces a block breaks into, 0 to 64: 8 unless set. Under 2: it is not broken
    // into pieces.
    void setFragments(int count);
    int fragments() const { return m_fragments; }
    // What a block that goes leaves behind: its pieces, as rubble of the scene (Rubble.h),
    // thrown away from where the damage was at about rubbleSpeed metres a second (3 unless
    // set). On unless set off. With `fragments` under 2, or on a renderer that does not
    // compute on the GPU, a block that goes leaves nothing. The rubble of a block of a
    // building made of pieces is the pieces `fractured` gives; that of a block cut from a
    // mesh is pieces of the block's box, all of the inside material.
    void setRubble(bool on) { m_toRubble = on; }
    bool rubble() const { return m_toRubble; }
    void setRubbleSpeed(float speed);
    float rubbleSpeed() const { return m_rubbleSpeed; }
    // How fast, in metres a second, a falling chunk has to hit something to break up: its
    // blocks go, into rubble. 0, as it starts: a chunk stays whole whatever it hits.
    void setShatterSpeed(float speed);
    float shatterSpeed() const { return m_shatterSpeed; }
    // A sphere round all its blocks as built, in the world. False until it is built.
    bool worldBounds(vector3& centre, float& radius) const;
    // How high the underside of its lowest block is, in the world: the ground it was built
    // on. False until it is built.
    bool groundLevel(float& height) const;
    // What is seen and heard when something happens: a prefab of the project (a puff of
    // dust, a sound, both) put where a block broke, where a group came off, and where a
    // falling chunk hit something at 1.5 m/s or more. It is taken from the scene's pool of
    // that prefab (Scene::acquire) and given back effectSeconds later: 3 unless set. No
    // more than six begin in a frame and no more than 24 are out at once, for each
    // destructible; a pool with a limit holds them to it. None unless set.
    void setBreakEffect(std::string prefabId) { m_effectIds[0] = std::move(prefabId); }
    const std::string& breakEffect() const { return m_effectIds[0]; }
    void setCollapseEffect(std::string prefabId) { m_effectIds[1] = std::move(prefabId); }
    const std::string& collapseEffect() const { return m_effectIds[1]; }
    void setImpactEffect(std::string prefabId) { m_effectIds[2] = std::move(prefabId); }
    const std::string& impactEffect() const { return m_effectIds[2]; }
    void setEffectSeconds(float seconds);
    float effectSeconds() const { return m_effectSeconds; }
    // How many effects are out now.
    int effectCount() const { return static_cast<int>(m_effects.size()); }
    // Called by the scene once its objects are updated, when effectsPending: an effect is a
    // node, and nodes do not come and go while the scene walks its objects.
    bool effectsPending() const { return !m_effectRequests.empty() || !m_effects.empty(); }
    void runEffects(Scene& scene, float dt);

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
    // How long what has lost its supports still stands, in seconds: 0.5 unless set. 0: it
    // comes off at once.
    void setWarning(float seconds);
    float warning() const { return m_warning; }
    // How large a part of the building falls as one chunk, in the destructible's own space:
    // 4 unless set.
    void setChunkSize(float size);
    float chunkSize() const { return m_chunkSize; }
    // The layer of a falling chunk and of the chunks that lie: Environment unless set. A
    // chunk lighter than smallChunkMass (kilograms; 0, as it starts: none is) takes
    // smallChunkLayer while it falls, and is no body once it lies, so a game can keep the
    // small ones out of the player's way.
    void setChunkLayer(std::uint32_t layer);
    std::uint32_t chunkLayer() const { return m_chunkLayer; }
    void setSmallChunkMass(float mass);
    float smallChunkMass() const { return m_smallChunkMass; }
    void setSmallChunkLayer(std::uint32_t layer);
    std::uint32_t smallChunkLayer() const { return m_smallChunkLayer; }
    // The most chunks that fall at once, of all the destructibles there are: 64 unless set.
    static void setMaxMovingChunks(int count);
    static int maxMovingChunks();
    static int movingChunks();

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
    // Damage that reaches what has come off as well. With it on, `damage` also takes from
    // the blocks of the chunks, falling or lying, each by where it is now and with the
    // health it had left, and counts those it breaks. A block of a chunk that breaks goes
    // as a standing one does: out of the picture and out of the chunk's body, its pieces as
    // rubble, with a BlockBroken event whose point is where it was lying. The rest of its
    // chunk stays one chunk, in two parts if the block was between them. Off unless set:
    // what has come off takes no damage.
    void setChunkDamage(bool on) { m_chunkDamage = on; }
    bool chunkDamage() const { return m_chunkDamage; }

    // What happened since the update before the last: each event is here for one frame,
    // whenever in the frame it is read. The same events are published on the node's own
    // bus as "blockBroken", "collapse", "floorFell" and "destroyed", with "block", "floor",
    // "blocks", "mass", "point" and "by".
    const std::vector<DestructibleEvent>& events() const { return m_events; }

    // Called by the scene each frame. stepping: the scene simulates (a game, not the editor).
    void update(Scene& scene, float dt, bool stepping);
    // What the scene draws for it. From pieces: a list of copies for each kind of piece,
    // which the scene draws together with the lists of the same piece of other destructibles.
    int drawKindCount() const { return static_cast<int>(m_kinds.size()); }
    MeshInstances* drawKind(int index);
    // Cut from a mesh: one mesh of all its blocks, drawn in runs: run 0 is what stands, at
    // the node's place, and each run after it a chunk, where the chunk is. A part is a part
    // of the mesh that was cut, with its place in materialIds; when the mesh is a solid
    // there is one part more, the last, for the faces on the cuts (cutInsidePart), drawn
    // with the inside material. A block shows the face of a cut only while the block across
    // it is not beside it: gone, or in another chunk. Null until it is built.
    const Mesh* cutMesh();
    int cutPartCount() const { return m_cutParts + (m_cutCapped ? 1 : 0); }
    int cutInsidePart() const { return m_cutCapped ? m_cutParts : -1; }
    int cutRunCount() const { return m_cutBuilt ? 1 + static_cast<int>(m_chunks.size()) : 0; }
    // False when the run has nothing of that part to draw.
    bool cutRun(int run, int part, Matrix4& world, std::uint32_t& indexOffset, std::uint32_t& indexCount) const;
    // The chunks there are, falling or lying, and where one is in the world.
    int chunkCount() const { return static_cast<int>(m_chunks.size()); }
    bool chunkMoving(int index) const;
    bool chunkPlace(int index, Matrix4& world) const;
    // The chunks that lie and reach into a box of the world fall again: what they lay on
    // there went lower or away (the heap of the scene's rubble, when it is ground). One
    // that had nothing taken from under it comes to rest again where it was. Returns how
    // many fell; none past the limit of moving chunks. While its node is not active none
    // falls: the box is kept, and asked again at the first update once it is.
    int wakeChunks(const vector3& low, const vector3& high, Node* by = nullptr);
    // The pieces a block breaks into (Fracture.h), in the space of the block's mesh: its
    // piece's own, or the cut mesh's. They are worked out the first time they are asked
    // for, once for each kind of piece and once for each block of a cut mesh, from the
    // block's own triangles and the faces on its cuts. The last part of the pieces is
    // their faces inside. Null when the block has no mesh of its own (blocks given by
    // setBlocks), when `fragments` is under 2, or when nothing came of it.
    const Fractured* fractured(Scene& scene, int block);
    // What takes that mesh to where the block is in the world: where it stands or stood,
    // or where its chunk has it. False for a block there is not.
    bool blockWorld(int block, Matrix4& world) const;
    // Gives the renderer its buffers back; the next draw makes them again.
    void releaseGpu();

    // What has broken, as a line of text for a game to keep (a saved game, SaveData.h) and
    // to give back: the blocks that have gone, what each of the others has left to take
    // when that is not what it was built with, and the chunks that came off, each where it
    // is. Empty while nothing has broken. A scene writes it with the destructible, so a
    // scene saved while it runs is loaded as broken as it was. The rubble is not in it.
    std::string brokenState() const;
    // Breaks it as that text says, and tells nothing of it: no event, no effect and no
    // rubble. For a building that stands whole, as its scene has just been loaded: given
    // before it is built, or before it has a node, it is kept and put at its next update.
    // A chunk that was falling falls again from where it was, from rest; so does one that
    // lay, in a scene whose heap of rubble is ground (Scene::setRubbleSolid): the heap it
    // may have lain on is not in the text. False, with the reason in the log, when the
    // text is not such a state, when it is of a building of another number of blocks, or
    // when something has broken already. An empty text asks for nothing.
    bool setBrokenState(const std::string& state);
    // Whether it switched that node off when it was built from pieces: one of the nodes
    // whose mesh it draws itself from then on. A scene writes such a node as it was.
    bool tookPiece(const Node& node) const;
    // Called by the scene before it draws: a chunk that falls is put where it is between
    // the last two ticks of the physics (PhysicsWorld::compoundDrawPose), as the node of a
    // body is. After `update` and until then it is where the last tick left it.
    void placeChunksForDraw();
    // The tops of the blocks that stand, added to `floors`: what the scene's rubble comes to
    // rest on before it reaches the ground (Rubble::setFloors). Each is the top face of the
    // block in the world, turned as the block and its node are, and the height of its
    // middle. A block that leans more than ten degrees has no face that is a floor. What
    // has come off, in a chunk that falls or lies, is no floor.
    void standingTops(std::vector<RubbleFloor>& floors) const;
    // Changes whenever the blocks that stand do: built, built again, or one of them gone or
    // come off. The scene gives the rubble its floors again when it has changed.
    std::uint64_t standingRevision() const { return m_standingRevision; }
    // A number no other destructible of this run has or had: what tells one from another
    // that was made where it was.
    std::uint64_t serial() const { return m_serial; }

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
        // The pieces a block of this kind breaks into, once asked for.
        std::unique_ptr<Fractured> pieces;
        bool piecesTried = false;
    };
    struct Drawn
    {
        int kind = -1;
        int copy = -1;
    };

    // What a block is doing.
    enum : std::uint8_t
    {
        kStanding = 0,
        // Without support, standing until its warning runs out.
        kCondemned = 1,
        // In a chunk, falling or lying.
        kInChunk = 2,
        kGone = 3
    };
    // Blocks that will come off together.
    struct Doomed
    {
        std::vector<int> blocks;
        float left = 0.f;
        Node* by = nullptr;
    };
    struct Chunk
    {
        std::vector<int> blocks;
        // Its body while it falls, 0 once it lies.
        std::uint32_t body = 0;
        bool moving = false;
        bool small = false;
        float mass = 0.f;
        Node* by = nullptr;
        // Frames it has been at rest.
        int still = 0;
        // It hit something hard enough to break up (shatterSpeed).
        bool shatter = false;
        // What takes the blocks from where they stood to where the chunk has them, in the
        // world; and the inverse of the body's pose as it came off.
        Matrix4 moved = Matrix4::identity();
        Matrix4 cameOff = Matrix4::identity();
        // The middle of its blocks as it came off, in the destructible's own space: what
        // the parts of its body are placed about.
        vector3 centre;
        // The body it had before it was made again without a block (chunkDamage), until the
        // next update: the frame's contacts may still name that one.
        std::uint32_t bodyBefore = 0;
        // Cut: its indices in the mesh, for each part.
        std::vector<std::uint32_t> offsets;
        std::vector<std::uint32_t> counts;
        // `moved` as it is drawn: between two ticks while it falls (placeChunksForDraw).
        Matrix4 drawn = Matrix4::identity();
        // Put by a state (setBrokenState) and still to fall again, once one more chunk may:
        // 2 for one that was falling, 1 for one that lay where a heap of rubble may have
        // held it. 0 for any other.
        std::uint8_t fallAgain = 0;
        // Woken by a state to come to rest again where it lay (fallAgain 1): this fall does
        // not break it up, whatever shatterSpeed is.
        bool settling = false;
    };

    void finishBlocks();
    void buildFromPieces(Scene& scene);
    void buildFromCut(Scene& scene);
    void solveSupport();
    // Takes a block out of what stands: its part of the body, its weight, and its copy
    // unless a chunk goes on drawing it.
    void removeBlock(int index, bool keepDrawn = false);
    // What no longer stands after a change is condemned, in groups, or comes off at once.
    void settle(Node* by);
    void comeOff(const std::vector<int>& group, Node* by);
    void storeysAndEnd(Node* by);
    void updateChunks();
    // chunkDamage: the blocks of the chunks within `reach` (in the destructible's own
    // lengths) of a point of the world. Returns how many it broke.
    int damageChunks(const vector3& point, float reach, float amount, Node* by);
    // The body of a falling chunk made again from the blocks it still has, where it is.
    void remakeChunkBody(Chunk& chunk);
    // A chunk that lay and lost a block: what is left may have rested on it, so it is a
    // body again and comes to rest again.
    void wakeChunk(Chunk& chunk, Node* by);
    // A dynamic body of a chunk's blocks at a pose. 0 when it cannot be made.
    std::uint32_t makeChunkBody(const Chunk& chunk, const vector3& at, const quaternion& turned);
    // Takes a block's copy out of the list that draws its kind.
    void dropCopy(int index);
    void layDown(Chunk& chunk, bool gone);
    void dropChunks();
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
    float m_warning = 0.5f;
    float m_chunkSize = 4.f;
    std::uint32_t m_chunkLayer = kLayerEnvironment;
    float m_smallChunkMass = 0.f;
    std::uint32_t m_smallChunkLayer = kLayerEnvironment;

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
    // From pieces: where each block's copy was put, in the destructible's own space.
    std::vector<Matrix4> m_placed;
    std::vector<std::uint8_t> m_state;
    std::vector<Doomed> m_doomed;
    std::vector<Chunk> m_chunks;
    // The heavy chunks that lie: one static body, made again when one more lies down.
    std::uint32_t m_rubble = 0;
    bool m_rubbleStale = false;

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
    int m_cutParts = 0;
    bool m_cutBuilt = false;
    bool m_cutStale = false;
    // Cut: the faces on the cuts. For each block and each side of its cell (x-, x+, y-,
    // y+, z-, z+) the triangles that close it there, and the block of the cell across, or
    // -1. Capped: some block has such a face.
    std::vector<std::array<std::vector<std::uint32_t>, 6>> m_cutCaps;
    std::vector<std::array<int, 6>> m_cutBeside;
    bool m_cutCapped = false;
    // Whether the mesh that was cut is a solid: -1 until it is asked.
    int m_cutSolid = -1;
    std::unordered_map<int, std::unique_ptr<Fractured>> m_cutPieces;
    // A block that has gone, to be scattered as rubble by the next update: where its mesh
    // was, where the damage came from if it was damage, and how fast it was moving.
    struct Scattered
    {
        int block = -1;
        Matrix4 world = Matrix4::identity();
        vector3 from;
        bool blast = false;
        vector3 velocity;
    };
    std::vector<Scattered> m_scattered;
    void scatter(Scene& scene);
    bool m_toRubble = true;
    float m_rubbleSpeed = 3.f;
    float m_shatterSpeed = 0.f;
    // While damage is being done: where, in the world.
    vector3 m_blastPoint;
    bool m_blasting = false;
    // Effects: the prefab for a block broken, a collapse and an impact; those asked for by
    // this frame's events; and those out, each until its time is up.
    std::string m_effectIds[3];
    float m_effectSeconds = 3.f;
    struct EffectRequest
    {
        int kind = 0;
        vector3 point;
    };
    struct LiveEffect
    {
        Node* node = nullptr;
        std::uint32_t generation = 0;
        float left = 0.f;
    };
    std::vector<EffectRequest> m_effectRequests;
    std::vector<LiveEffect> m_effects;
    std::uint32_t m_scatterSeed = 0x2545F491u;
    // The kind of piece each block was built as, kept when the block has gone.
    std::vector<int> m_kindOf;
    std::string m_insideMaterialId;
    float m_insideUvScale = 1.f;
    int m_fragments = 8;

    // The body: a compound of the world it was made in, and the node's pose it was made at.
    PhysicsWorld* m_world = nullptr;
    std::weak_ptr<void> m_worldAlive;
    std::uint32_t m_body = 0;
    std::uint64_t m_bodyRevision = 0;

    // The scene whose pools its effects came out of, to give them back when it goes.
    Scene* m_effectScene = nullptr;
    // Appended. chunkDamage.
    bool m_chunkDamage = false;
    // Appended. Whether m_effectScene is still there.
    std::weak_ptr<void> m_effectSceneAlive;
    // Appended. The boxes wakeChunks was given while the node was not active.
    std::vector<std::pair<vector3, vector3>> m_wakeLater;
    // Appended. A state given before it was built (setBrokenState), put when it is.
    std::string m_brokenPending;
    bool applyBroken(const std::string& state);
    // Appended. While a state is being put: what goes leaves no rubble.
    bool m_restoring = false;
    // Appended. A state was put: what it left without support is seen to by the next
    // update, once there is a world for it to fall in.
    bool m_settleRestored = false;
    // Appended. The nodes it switched off when it was built from pieces. Only compared.
    std::unordered_set<const Node*> m_taken;
    // Appended. Puts the copies of a chunk's blocks where `moved` has the chunk.
    void placeCopies(const Chunk& chunk, const Matrix4& moved);
    // Appended. What each block had to take when it was built: blockHealth, or its own.
    std::vector<float> m_builtHealth;
    // Appended. A state was put, and the next update has not looked at its scene yet: where
    // the heap of rubble is ground, the chunks that lie fall again.
    bool m_restoredLying = false;
    // Appended. Some chunk may still be to fall again (Chunk::fallAgain).
    bool m_fallAgain = false;
    // Appended. Makes the chunks that are to fall again fall, as many as may: those that
    // were falling first, then those that lay, the lowest first.
    void wakeRestored();
    // Appended. standingRevision.
    std::uint64_t m_standingRevision = 1;
    // Appended. serial.
    std::uint64_t m_serial = 0;
};

} // namespace mh
