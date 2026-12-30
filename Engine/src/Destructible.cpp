#include "MostlyHarmless/Destructible.h"

#include "MostlyHarmless/EventBus.h"
#include "MostlyHarmless/GameObject.h"
#include "MostlyHarmless/Log.h"
#include "MostlyHarmless/Mesh.h"
#include "MostlyHarmless/MeshInstances.h"
#include "MostlyHarmless/Node.h"
#include "MostlyHarmless/PhysicsWorld.h"
#include "MostlyHarmless/Rubble.h"
#include "MostlyHarmless/Scene.h"
#include "MostlyHarmless/Sound.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <deque>
#include <limits>
#include <unordered_map>

namespace mh
{

namespace
{

constexpr int kNoWay = std::numeric_limits<int>::max();

// The chunks that fall, of every destructible, and the most there may be.
int g_movingChunks = 0;
int g_maxMovingChunks = 64;

Matrix4 placeOf(const vector3& position, const quaternion& rotation)
{
    return Matrix4::translation(position) * Matrix4::rotation(rotation.normalized());
}

vector3 transformed(const Matrix4& m, const vector3& p)
{
    return {
        m.m[0] * p.x + m.m[4] * p.y + m.m[8] * p.z + m.m[12],
        m.m[1] * p.x + m.m[5] * p.y + m.m[9] * p.z + m.m[13],
        m.m[2] * p.x + m.m[6] * p.y + m.m[10] * p.z + m.m[14]};
}

// How much a matrix stretches lengths: the mean of its three axes.
float lengthScale(const Matrix4& m)
{
    const float x = vector3{m.m[0], m.m[1], m.m[2]}.length();
    const float y = vector3{m.m[4], m.m[5], m.m[6]}.length();
    const float z = vector3{m.m[8], m.m[9], m.m[10]}.length();
    const float mean = (x + y + z) / 3.f;
    return mean > 1.0e-6f ? mean : 1.f;
}

// The box round a block, with its sides along the destructible's own axes.
struct Bounds
{
    vector3 low;
    vector3 high;
};

Bounds boundsOf(const DestructibleBlock& block)
{
    const quaternion turn = block.rotation.normalized();
    const vector3 x = turn.rotate({block.halfExtents.x, 0.f, 0.f});
    const vector3 y = turn.rotate({0.f, block.halfExtents.y, 0.f});
    const vector3 z = turn.rotate({0.f, 0.f, block.halfExtents.z});
    const vector3 reach{
        std::fabs(x.x) + std::fabs(y.x) + std::fabs(z.x),
        std::fabs(x.y) + std::fabs(y.y) + std::fabs(z.y),
        std::fabs(x.z) + std::fabs(y.z) + std::fabs(z.z)};
    return {block.position - reach, block.position + reach};
}

// How far a point is from a block's box, 0 inside it. All in the destructible's own space.
float distanceToBlock(const DestructibleBlock& block, const vector3& point)
{
    const vector3 local = block.rotation.normalized().conjugated().rotate(point - block.position);
    const vector3 out{
        std::max(std::fabs(local.x) - block.halfExtents.x, 0.f),
        std::max(std::fabs(local.y) - block.halfExtents.y, 0.f),
        std::max(std::fabs(local.z) - block.halfExtents.z, 0.f)};
    return out.length();
}

const char* eventName(DestructibleEventType type)
{
    switch (type)
    {
    case DestructibleEventType::BlockBroken:
        return "blockBroken";
    case DestructibleEventType::Collapse:
        return "collapse";
    case DestructibleEventType::FloorFell:
        return "floorFell";
    case DestructibleEventType::CollapseWarning:
        return "collapseWarning";
    case DestructibleEventType::Impact:
        return "impact";
    default:
        return "destroyed";
    }
}

} // namespace

Destructible::Destructible()
    : NodeObject(NodeObjectKind::Destructible)
{
    static std::atomic<std::uint64_t> made{0};
    m_serial = ++made;
}

Destructible::~Destructible()
{
    dropChunks();
    dropBody();
}

void Destructible::setWarning(float seconds)
{
    m_warning = seconds > 0.f ? std::min(seconds, 60.f) : 0.f;
}

void Destructible::setChunkSize(float size)
{
    m_chunkSize = size >= 0.1f ? std::min(size, 1000.f) : 0.1f;
}

void Destructible::setChunkLayer(std::uint32_t layer)
{
    m_chunkLayer = layer != 0 ? layer : kLayerEnvironment;
}

void Destructible::setSmallChunkMass(float mass)
{
    m_smallChunkMass = mass > 0.f ? mass : 0.f;
}

void Destructible::setSmallChunkLayer(std::uint32_t layer)
{
    m_smallChunkLayer = layer != 0 ? layer : kLayerEnvironment;
}

void Destructible::setMaxMovingChunks(int count)
{
    g_maxMovingChunks = std::clamp(count, 0, 4096);
}

int Destructible::maxMovingChunks()
{
    return g_maxMovingChunks;
}

int Destructible::movingChunks()
{
    return g_movingChunks;
}

void Destructible::setSource(DestructibleSource source)
{
    m_source = source == DestructibleSource::Cut ? DestructibleSource::Cut : DestructibleSource::Pieces;
}

void Destructible::setMeshId(std::string id)
{
    m_meshId = std::move(id);
}

void Destructible::setMaterialIds(std::vector<std::string> ids)
{
    m_materialIds = std::move(ids);
}

void Destructible::setInsideMaterialId(std::string id)
{
    m_insideMaterialId = std::move(id);
}

void Destructible::setInsideUvScale(float scale)
{
    m_insideUvScale = scale >= 0.001f ? std::min(scale, 1000.f) : (scale == scale && scale > 0.f ? 0.001f : 1.f);
}

void Destructible::setFragments(int count)
{
    m_fragments = std::clamp(count, 0, 64);
    // Other pieces the next time they are asked for.
    for (Kind& kind : m_kinds)
    {
        kind.pieces.reset();
        kind.piecesTried = false;
    }
    m_cutPieces.clear();
}

void Destructible::setEffectSeconds(float seconds)
{
    m_effectSeconds = seconds >= 0.05f ? std::min(seconds, 600.f) : 0.05f;
}

namespace
{

// The sounds of an effect that has just been taken out of its pool. A sound with Play On Load
// starts by itself once, the first time its node is heard; a copy that comes out of the
// pool again has been heard before, so it is started here, from where the copy now is.
void startEffectSounds(Node& node)
{
    for (const auto& object : node.objects())
    {
        Sound* sound = object ? object->asSound() : nullptr;
        if (sound && sound->playOnLoad())
        {
            // Placed, started, and placed again: a sound with several clips takes another
            // clip and a new source when it plays, which would be heard from the world's
            // origin until the next update.
            sound->update(node.worldMatrix());
            sound->play();
            sound->update(node.worldMatrix());
        }
    }
    for (const auto& child : node.children())
    {
        if (child && child->active())
        {
            startEffectSounds(*child);
        }
    }
}

} // namespace

void Destructible::runEffects(Scene& scene, float dt)
{
    // Those whose time is up go back to their pool.
    for (std::size_t i = 0; i < m_effects.size();)
    {
        LiveEffect& effect = m_effects[i];
        effect.left -= dt;
        if (effect.left > 0.f)
        {
            ++i;
            continue;
        }
        if (scene.isLive(effect.node, effect.generation))
        {
            scene.release(effect.node);
        }
        m_effects.erase(m_effects.begin() + static_cast<std::ptrdiff_t>(i));
    }
    constexpr std::size_t kOut = 24;
    for (const EffectRequest& request : m_effectRequests)
    {
        // A group that comes off is seen and heard whatever else is out: there is one of
        // them for many blocks.
        if ((m_effects.size() >= kOut && request.kind != 1) || request.kind < 0 || request.kind > 2 || m_effectIds[request.kind].empty())
        {
            continue;
        }
        Node* made = scene.acquire(m_effectIds[request.kind], nullptr, request.point);
        if (made)
        {
            startEffectSounds(*made);
            m_effects.push_back({made, made->generation(), m_effectSeconds});
            m_effectScene = &scene;
            m_effectSceneAlive = scene.alive();
        }
    }
    m_effectRequests.clear();
}

void Destructible::setRubbleSpeed(float speed)
{
    m_rubbleSpeed = speed >= 0.f ? std::min(speed, 200.f) : 0.f;
}

void Destructible::setShatterSpeed(float speed)
{
    m_shatterSpeed = speed > 0.f ? std::min(speed, 1000.f) : 0.f;
}

bool Destructible::worldBounds(vector3& centre, float& radius) const
{
    const Node* owner = node();
    if (!owner || !m_built || m_blocks.empty())
    {
        return false;
    }
    centre = worldPoint(m_middle);
    radius = m_reach * lengthScale(owner->worldMatrix());
    return true;
}

bool Destructible::groundLevel(float& height) const
{
    if (!node() || !m_built || m_blocks.empty())
    {
        return false;
    }
    height = worldPoint({m_middle.x, m_baseY, m_middle.z}).y;
    return true;
}

void Destructible::setCell(const vector3& size)
{
    const auto held = [](float value, float fallback) { return value >= 0.05f ? std::min(value, 1000.f) : (value == value && value > 0.f ? 0.05f : fallback); };
    m_cell = {held(size.x, 2.f), held(size.y, 3.f), held(size.z, 2.f)};
}

void Destructible::setBlockHealth(float health)
{
    m_blockHealth = health >= 1.f ? std::min(health, 1.0e9f) : 1.f;
}

void Destructible::setDensity(float density)
{
    m_density = density >= 1.f ? std::min(density, 100000.f) : 1.f;
}

void Destructible::setFloorHeight(float height)
{
    m_floorHeight = height >= 0.1f ? std::min(height, 1000.f) : 0.1f;
}

void Destructible::setAnchorHeight(float height)
{
    m_anchorHeight = height >= 0.f ? std::min(height, 1000.f) : 0.f;
}

void Destructible::setMaxSpan(int span)
{
    m_maxSpan = std::clamp(span, 0, 1000);
}

void Destructible::setDestroyedShare(float share)
{
    m_destroyedShare = share >= 0.f ? std::min(share, 1.f) : 0.f;
}

void Destructible::setLayer(std::uint32_t layer)
{
    m_layer = layer != 0 ? layer : kLayerEnvironment;
}

const DestructibleBlock& Destructible::block(int index) const
{
    static const DestructibleBlock none = [] {
        DestructibleBlock block;
        block.standing = false;
        return block;
    }();
    return index >= 0 && index < blockCount() ? m_blocks[static_cast<std::size_t>(index)] : none;
}

void Destructible::setBlocks(std::vector<DestructibleBlock> blocks)
{
    dropChunks();
    dropBody();
    m_doomed.clear();
    m_placed.clear();
    m_taken.clear();
    m_settleRestored = false;
    m_restoredLying = false;
    // What had gone and was waiting to be thrown was of the blocks there were.
    m_scattered.clear();
    for (Kind& kind : m_kinds)
    {
        if (kind.copies)
        {
            kind.copies->releaseGpu();
        }
    }
    m_kinds.clear();
    m_cutMesh.clear();
    m_cutIndices.clear();
    m_cutRanges.clear();
    m_cutCaps.clear();
    m_cutBeside.clear();
    m_cutPieces.clear();
    m_cutCapped = false;
    m_cutSolid = -1;
    m_cutBuilt = false;
    m_cutStale = false;
    m_blocks = std::move(blocks);
    m_drawn.assign(m_blocks.size(), Drawn{});
    finishBlocks();
}

void Destructible::rebuild()
{
    setBlocks({});
    m_built = false;
    m_buildFailed = false;
}

void Destructible::finishBlocks()
{
    const std::size_t count = m_blocks.size();
    m_built = true;
    ++m_standingRevision;
    m_kindOf.assign(count, -1);
    for (std::size_t i = 0; i < count && i < m_drawn.size(); ++i)
    {
        m_kindOf[i] = m_drawn[i].kind;
    }
    m_buildFailed = false;
    m_destroyed = false;
    m_edgeStart.assign(count + 1, 0);
    m_edges.clear();
    m_span.assign(count, 0);
    m_state.assign(count, kStanding);
    if (m_placed.size() != count)
    {
        m_placed.assign(count, Matrix4::identity());
    }
    m_standing = static_cast<int>(count);
    m_mass = 0.f;
    m_floors = 0;
    m_baseY = 0.f;
    m_builtHealth.assign(count, m_blockHealth);
    if (count == 0)
    {
        m_standingMass = 0.f;
        m_floorBlocks.clear();
        m_floorStanding.clear();
        m_floorFell.clear();
        return;
    }
    std::vector<Bounds> bounds(count);
    float base = std::numeric_limits<float>::max();
    for (std::size_t i = 0; i < count; ++i)
    {
        DestructibleBlock& block = m_blocks[i];
        block.halfExtents = {
            std::max(std::fabs(block.halfExtents.x), 0.005f), std::max(std::fabs(block.halfExtents.y), 0.005f),
            std::max(std::fabs(block.halfExtents.z), 0.005f)};
        if (!(block.mass > 0.f))
        {
            // A sheet with no thickness (a wall that is one face) weighs as one 0.2 thick.
            block.mass = 8.f * std::max(block.halfExtents.x, 0.1f) * std::max(block.halfExtents.y, 0.1f) * std::max(block.halfExtents.z, 0.1f) * m_density;
        }
        if (!(block.health > 0.f))
        {
            block.health = m_blockHealth;
        }
        m_builtHealth[i] = block.health;
        block.standing = true;
        bounds[i] = boundsOf(block);
        base = std::min(base, bounds[i].low.y);
        m_mass += block.mass;
    }
    m_baseY = base;
    m_standingMass = m_mass;
    {
        vector3 low = bounds[0].low;
        vector3 high = bounds[0].high;
        for (const Bounds& each : bounds)
        {
            low = {std::min(low.x, each.low.x), std::min(low.y, each.low.y), std::min(low.z, each.low.z)};
            high = {std::max(high.x, each.high.x), std::max(high.y, each.high.y), std::max(high.z, each.high.z)};
        }
        m_middle = (low + high) * 0.5f;
        m_reach = (high - low).length() * 0.5f;
    }
    for (std::size_t i = 0; i < count; ++i)
    {
        DestructibleBlock& block = m_blocks[i];
        block.anchor = block.anchor || bounds[i].low.y - base <= m_anchorHeight;
        block.floor = std::max(static_cast<int>(std::floor((block.position.y - base) / m_floorHeight)), 0);
        m_floors = std::max(m_floors, block.floor + 1);
    }
    m_floorBlocks.assign(static_cast<std::size_t>(m_floors), 0);
    for (const DestructibleBlock& block : m_blocks)
    {
        ++m_floorBlocks[static_cast<std::size_t>(block.floor)];
    }
    m_floorStanding = m_floorBlocks;
    m_floorFell.assign(static_cast<std::size_t>(m_floors), false);

    // What touches what: the boxes, a little larger. Sorted along x so that each is tried
    // only against those that begin before it ends.
    std::vector<int> order(count);
    for (std::size_t i = 0; i < count; ++i)
    {
        order[i] = static_cast<int>(i);
    }
    std::sort(order.begin(), order.end(), [&bounds](int a, int b) { return bounds[static_cast<std::size_t>(a)].low.x < bounds[static_cast<std::size_t>(b)].low.x; });
    const auto least = [](const vector3& half) { return std::min(half.x, std::min(half.y, half.z)); };
    struct Pair
    {
        int a = 0;
        int b = 0;
        std::uint8_t kindOfA = 2;
    };
    std::vector<Pair> pairs;
    for (std::size_t at = 0; at < count; ++at)
    {
        const int a = order[at];
        const Bounds& first = bounds[static_cast<std::size_t>(a)];
        for (std::size_t next = at + 1; next < count; ++next)
        {
            const int b = order[next];
            const Bounds& second = bounds[static_cast<std::size_t>(b)];
            const float slack = std::min(0.02f + 0.05f * std::min(least(m_blocks[static_cast<std::size_t>(a)].halfExtents), least(m_blocks[static_cast<std::size_t>(b)].halfExtents)), 0.1f);
            if (second.low.x > first.high.x + 0.1f)
            {
                break;
            }
            const float overX = std::min(first.high.x, second.high.x) - std::max(first.low.x, second.low.x);
            const float overY = std::min(first.high.y, second.high.y) - std::max(first.low.y, second.low.y);
            const float overZ = std::min(first.high.z, second.high.z) - std::max(first.low.z, second.low.z);
            if (overX < -slack || overY < -slack || overZ < -slack)
            {
                continue;
            }
            // One rests on the other when they share a fifth of the smaller one's footprint
            // and overlap little in height; otherwise they touch by their sides.
            const float shared = std::max(overX, 0.f) * std::max(overZ, 0.f);
            const float footA = (first.high.x - first.low.x) * (first.high.z - first.low.z);
            const float footB = (second.high.x - second.low.x) * (second.high.z - second.low.z);
            const float tall = std::min(first.high.y - first.low.y, second.high.y - second.low.y);
            Pair pair;
            pair.a = a;
            pair.b = b;
            if (shared >= 0.2f * std::min(footA, footB) && overY <= 0.25f * tall + slack)
            {
                const bool aOver = first.low.y + first.high.y > second.low.y + second.high.y;
                pair.kindOfA = aOver ? 0 : 1;
            }
            pairs.push_back(pair);
        }
    }
    for (const Pair& pair : pairs)
    {
        ++m_edgeStart[static_cast<std::size_t>(pair.a) + 1];
        ++m_edgeStart[static_cast<std::size_t>(pair.b) + 1];
    }
    for (std::size_t i = 0; i < count; ++i)
    {
        m_edgeStart[i + 1] += m_edgeStart[i];
    }
    m_edges.assign(static_cast<std::size_t>(m_edgeStart[count]), Edge{});
    std::vector<int> fill(m_edgeStart.begin(), m_edgeStart.end() - 1);
    for (const Pair& pair : pairs)
    {
        const std::uint8_t kindOfB = pair.kindOfA == 2 ? 2 : (pair.kindOfA == 0 ? 1 : 0);
        m_edges[static_cast<std::size_t>(fill[static_cast<std::size_t>(pair.a)]++)] = {pair.b, pair.kindOfA};
        m_edges[static_cast<std::size_t>(fill[static_cast<std::size_t>(pair.b)]++)] = {pair.a, kindOfB};
    }

    // As it is built it stands: what no way leads to the ground from holds by itself, and
    // what is farther from it than maxSpan may be as far as it is.
    solveSupport();
    int loose = 0;
    m_limit.assign(count, m_maxSpan);
    for (std::size_t i = 0; i < count; ++i)
    {
        if (m_span[i] == kNoWay)
        {
            m_blocks[i].anchor = true;
            ++loose;
        }
        else if (m_maxSpan > 0)
        {
            m_limit[i] = std::max(m_maxSpan, m_span[i]);
        }
    }
    if (loose > 0)
    {
        solveSupport();
        const Node* owner = node();
        logInfo(
            "Destructible '%s': %d of its %d blocks touch nothing that reaches the ground, and hold by themselves", owner ? owner->name().c_str() : "",
            loose, static_cast<int>(count));
    }
}

void Destructible::solveSupport()
{
    const std::size_t count = m_blocks.size();
    m_span.assign(count, kNoWay);
    std::deque<int> open;
    // What is condemned holds nothing: it is on its way down.
    const auto holds = [this](std::size_t i) { return m_blocks[i].standing && m_state[i] == kStanding; };
    for (std::size_t i = 0; i < count; ++i)
    {
        if (holds(i) && m_blocks[i].anchor)
        {
            m_span[i] = 0;
            open.push_back(static_cast<int>(i));
        }
    }
    // Steps of 0 and of 1: those of 0 go to the front.
    while (!open.empty())
    {
        const int at = open.front();
        open.pop_front();
        const int here = m_span[static_cast<std::size_t>(at)];
        for (int e = m_edgeStart[static_cast<std::size_t>(at)]; e < m_edgeStart[static_cast<std::size_t>(at) + 1]; ++e)
        {
            const Edge& edge = m_edges[static_cast<std::size_t>(e)];
            if (!holds(static_cast<std::size_t>(edge.other)))
            {
                continue;
            }
            // The other rests on this one: it is held for nothing.
            const int step = edge.kind == 1 ? 0 : 1;
            if (here + step < m_span[static_cast<std::size_t>(edge.other)])
            {
                m_span[static_cast<std::size_t>(edge.other)] = here + step;
                if (step == 0)
                {
                    open.push_front(edge.other);
                }
                else
                {
                    open.push_back(edge.other);
                }
            }
        }
    }
    for (std::size_t i = 0; i < count; ++i)
    {
        if (!holds(i))
        {
            m_span[i] = kNoWay;
        }
    }
}

void Destructible::neighbours(int index, std::vector<int>& out) const
{
    out.clear();
    if (index < 0 || index >= blockCount())
    {
        return;
    }
    for (int e = m_edgeStart[static_cast<std::size_t>(index)]; e < m_edgeStart[static_cast<std::size_t>(index) + 1]; ++e)
    {
        out.push_back(m_edges[static_cast<std::size_t>(e)].other);
    }
}

int Destructible::span(int index) const
{
    if (index < 0 || index >= blockCount() || !m_blocks[static_cast<std::size_t>(index)].standing)
    {
        return -1;
    }
    const int steps = m_span[static_cast<std::size_t>(index)];
    return steps == kNoWay ? -1 : steps;
}

vector3 Destructible::worldPoint(const vector3& local) const
{
    const Node* owner = node();
    return owner ? transformed(owner->worldMatrix(), local) : local;
}

int Destructible::blockAt(const vector3& point, float reach) const
{
    const Node* owner = node();
    const Matrix4 world = owner ? owner->worldMatrix() : Matrix4::identity();
    const vector3 local = owner ? transformed(world.inverse(), point) : point;
    const float scale = lengthScale(world);
    int best = -1;
    float nearest = std::max(reach, 0.f) / scale + 1.0e-4f;
    for (std::size_t i = 0; i < m_blocks.size(); ++i)
    {
        if (!m_blocks[i].standing)
        {
            continue;
        }
        const float distance = distanceToBlock(m_blocks[i], local);
        if (distance < nearest)
        {
            nearest = distance;
            best = static_cast<int>(i);
        }
    }
    return best;
}

void Destructible::raise(DestructibleEvent event)
{
    m_pending.push_back(event);
}

void Destructible::removeBlock(int index, bool keepDrawn)
{
    DestructibleBlock& block = m_blocks[static_cast<std::size_t>(index)];
    if (!block.standing)
    {
        return;
    }
    block.standing = false;
    ++m_standingRevision;
    m_state[static_cast<std::size_t>(index)] = keepDrawn ? kInChunk : kGone;
    m_cutStale = m_cutBuilt;
    --m_standing;
    m_standingMass = std::max(m_standingMass - block.mass, 0.f);
    --m_floorStanding[static_cast<std::size_t>(block.floor)];
    // Its part of the body, and what rested on it is woken.
    if (m_body != 0 && m_world && !m_worldAlive.expired() && m_world->compoundAlive(m_body))
    {
        m_world->removeCompoundPart(m_body, static_cast<std::uint32_t>(index) + 1u);
        const Bounds bounds = boundsOf(block);
        vector3 low = worldPoint(bounds.low);
        vector3 high = low;
        for (int corner = 1; corner < 8; ++corner)
        {
            const vector3 at = worldPoint(
                {(corner & 1) ? bounds.high.x : bounds.low.x, (corner & 2) ? bounds.high.y : bounds.low.y, (corner & 4) ? bounds.high.z : bounds.low.z});
            low = {std::min(low.x, at.x), std::min(low.y, at.y), std::min(low.z, at.z)};
            high = {std::max(high.x, at.x), std::max(high.y, at.y), std::max(high.z, at.z)};
        }
        const vector3 margin{0.5f, 0.5f, 0.5f};
        m_world->wakeBodiesInBox(low - margin, high + margin);
    }
    if (keepDrawn)
    {
        return;
    }
    // What it leaves: its pieces, scattered by the next update. Not when it is put as it
    // was (setBrokenState): those pieces were thrown when it broke.
    if (m_toRubble && m_fragments >= 2 && !m_restoring)
    {
        Scattered gone;
        gone.block = index;
        if (blockWorld(index, gone.world))
        {
            gone.blast = m_blasting;
            gone.from = m_blastPoint;
            m_scattered.push_back(gone);
        }
    }
    // Its copy: the last of its kind takes its place.
    Drawn& drawn = m_drawn[static_cast<std::size_t>(index)];
    if (drawn.kind >= 0 && drawn.kind < static_cast<int>(m_kinds.size()) && drawn.copy >= 0)
    {
        Kind& kind = m_kinds[static_cast<std::size_t>(drawn.kind)];
        const int last = static_cast<int>(kind.blocks.size()) - 1;
        if (kind.copies && drawn.copy <= last)
        {
            if (drawn.copy != last)
            {
                kind.copies->set(drawn.copy, kind.copies->instance(last));
                const int moved = kind.blocks[static_cast<std::size_t>(last)];
                kind.blocks[static_cast<std::size_t>(drawn.copy)] = moved;
                m_drawn[static_cast<std::size_t>(moved)].copy = drawn.copy;
            }
            kind.copies->remove(last);
            kind.blocks.pop_back();
        }
    }
    drawn = Drawn{};
}

void Destructible::settle(Node* by)
{
    const std::size_t count = m_blocks.size();
    std::vector<int> group;
    std::vector<bool> seen;
    // What comes down may have been on the way of something that stood only because it was
    // allowed more than maxSpan as built: asked again until nothing more does.
    for (int round = 0; round < 64; ++round)
    {
        solveSupport();
        seen.assign(count, false);
        bool fell = false;
        for (std::size_t start = 0; start < count; ++start)
        {
            const auto loose = [&](std::size_t i) {
                return m_blocks[i].standing && m_state[i] == kStanding && (m_span[i] == kNoWay || (m_maxSpan > 0 && m_span[i] > m_limit[i]));
            };
            if (seen[start] || !loose(start))
            {
                continue;
            }
            // Those that touch each other come down as one.
            group.clear();
            group.push_back(static_cast<int>(start));
            seen[start] = true;
            for (std::size_t next = 0; next < group.size(); ++next)
            {
                const int at = group[next];
                for (int e = m_edgeStart[static_cast<std::size_t>(at)]; e < m_edgeStart[static_cast<std::size_t>(at) + 1]; ++e)
                {
                    const std::size_t other = static_cast<std::size_t>(m_edges[static_cast<std::size_t>(e)].other);
                    if (!seen[other] && loose(other))
                    {
                        seen[other] = true;
                        group.push_back(static_cast<int>(other));
                    }
                }
            }
            if (m_warning > 0.f)
            {
                // It stands for the time of the warning, holding nothing.
                DestructibleEvent event;
                event.type = DestructibleEventType::CollapseWarning;
                event.blocks = static_cast<int>(group.size());
                event.floor = m_floors;
                event.by = by;
                event.seconds = m_warning;
                vector3 middle;
                for (const int index : group)
                {
                    const DestructibleBlock& block = m_blocks[static_cast<std::size_t>(index)];
                    m_state[static_cast<std::size_t>(index)] = kCondemned;
                    event.mass += block.mass;
                    event.floor = std::min(event.floor, block.floor);
                    middle = middle + block.position;
                }
                event.point = worldPoint(middle * (1.f / static_cast<float>(group.size())));
                event.block = group.front();
                raise(event);
                Doomed doomed;
                doomed.blocks = group;
                doomed.left = m_warning;
                doomed.by = by;
                m_doomed.push_back(std::move(doomed));
            }
            else
            {
                comeOff(group, by);
            }
            fell = true;
        }
        if (!fell)
        {
            break;
        }
    }
    storeysAndEnd(by);
}

void Destructible::comeOff(const std::vector<int>& group, Node* by)
{
    // Those of the group that still stand: some may have been broken during the warning.
    std::vector<int> left;
    for (const int index : group)
    {
        if (m_blocks[static_cast<std::size_t>(index)].standing)
        {
            left.push_back(index);
        }
    }
    if (left.empty())
    {
        return;
    }
    DestructibleEvent event;
    event.type = DestructibleEventType::Collapse;
    event.blocks = static_cast<int>(left.size());
    event.floor = m_floors;
    event.by = by;
    vector3 middle;
    for (const int index : left)
    {
        const DestructibleBlock& block = m_blocks[static_cast<std::size_t>(index)];
        event.mass += block.mass;
        event.floor = std::min(event.floor, block.floor);
        middle = middle + block.position;
    }
    event.point = worldPoint(middle * (1.f / static_cast<float>(left.size())));
    event.block = left.front();

    Node* owner = node();
    const bool bodies = owner && m_world && !m_worldAlive.expired();
    // A chunk for each part of the building the group is in: the blocks whose middle is in
    // the same cube of chunkSize.
    std::vector<std::pair<std::int64_t, int>> keyed;
    keyed.reserve(left.size());
    for (const int index : left)
    {
        const vector3& at = m_blocks[static_cast<std::size_t>(index)].position;
        const auto cell = [this](float value) { return static_cast<std::int64_t>(std::floor(value / m_chunkSize)) & 0xfffff; };
        keyed.emplace_back((cell(at.x) << 40) | (cell(at.y) << 20) | cell(at.z), index);
    }
    std::sort(keyed.begin(), keyed.end());
    const Matrix4 placed = owner ? owner->worldMatrix() : Matrix4::identity();
    const MeshInstance pose = meshInstanceFrom(placed);
    const vector3 size{std::fabs(pose.scale.x), std::fabs(pose.scale.y), std::fabs(pose.scale.z)};
    std::vector<CompoundPart> parts;
    for (std::size_t first = 0; first < keyed.size();)
    {
        std::size_t end = first;
        while (end < keyed.size() && keyed[end].first == keyed[first].first)
        {
            ++end;
        }
        Chunk chunk;
        vector3 centre;
        for (std::size_t i = first; i < end; ++i)
        {
            const DestructibleBlock& block = m_blocks[static_cast<std::size_t>(keyed[i].second)];
            chunk.blocks.push_back(keyed[i].second);
            chunk.mass += block.mass;
            centre = centre + block.position;
        }
        centre = centre * (1.f / static_cast<float>(end - first));
        first = end;
        chunk.by = by;
        chunk.small = m_smallChunkMass > 0.f && chunk.mass < m_smallChunkMass;
        std::uint32_t body = 0;
        if (bodies && g_movingChunks < g_maxMovingChunks)
        {
            // Its body: the blocks' boxes about their middle, a little smaller so that it
            // does not start wedged between what still stands, and no thinner than 10 cm.
            parts.clear();
            float volume = 0.f;
            for (const int index : chunk.blocks)
            {
                const DestructibleBlock& block = m_blocks[static_cast<std::size_t>(index)];
                CompoundPart part;
                const vector3 offset = block.position - centre;
                part.position = {offset.x * size.x, offset.y * size.y, offset.z * size.z};
                part.rotation = block.rotation;
                part.halfExtents = {
                    std::max(block.halfExtents.x * size.x * 0.97f, 0.05f), std::max(block.halfExtents.y * size.y * 0.97f, 0.05f),
                    std::max(block.halfExtents.z * size.z * 0.97f, 0.05f)};
                part.tag = static_cast<std::uint32_t>(index) + 1u;
                volume += 8.f * part.halfExtents.x * part.halfExtents.y * part.halfExtents.z;
                parts.push_back(part);
            }
            CompoundDesc desc;
            desc.parts = parts.data();
            desc.partCount = static_cast<int>(parts.size());
            desc.position = transformed(placed, centre);
            desc.rotation = pose.rotation;
            desc.dynamic = true;
            // It weighs what its blocks weigh.
            desc.density = volume > 1.0e-6f ? std::max(chunk.mass / volume, 1.f) : m_density;
            desc.layer = chunk.small ? m_smallChunkLayer : m_chunkLayer;
            desc.owner = owner;
            desc.contactReports = true;
            body = m_world->createCompound(desc);
            if (body != 0)
            {
                chunk.cameOff = placeOf(desc.position, desc.rotation).inverse();
                chunk.centre = centre;
            }
        }
        if (body == 0)
        {
            // No world to fall in, or one chunk too many: it crumbles where it is.
            for (const int index : chunk.blocks)
            {
                removeBlock(index);
            }
            continue;
        }
        for (const int index : chunk.blocks)
        {
            removeBlock(index, true);
        }
        chunk.body = body;
        chunk.moving = true;
        ++g_movingChunks;
        ++event.chunks;
        m_chunks.push_back(std::move(chunk));
    }
    raise(event);
    m_cutStale = m_cutBuilt;
    storeysAndEnd(by);
}

void Destructible::storeysAndEnd(Node* by)
{
    const std::size_t count = m_blocks.size();
    for (int floor = 0; floor < m_floors; ++floor)
    {
        const std::size_t at = static_cast<std::size_t>(floor);
        if (!m_floorFell[at] && m_floorStanding[at] * 2 <= m_floorBlocks[at])
        {
            m_floorFell[at] = true;
            DestructibleEvent event;
            event.type = DestructibleEventType::FloorFell;
            event.floor = floor;
            event.blocks = m_floorBlocks[at] - m_floorStanding[at];
            event.point = worldPoint({0.f, m_baseY + (static_cast<float>(floor) + 0.5f) * m_floorHeight, 0.f});
            event.by = by;
            raise(event);
        }
    }
    if (!m_destroyed && m_mass > 0.f && m_standingMass <= m_destroyedShare * m_mass)
    {
        m_destroyed = true;
        DestructibleEvent event;
        event.type = DestructibleEventType::Destroyed;
        event.blocks = static_cast<int>(count) - m_standing;
        event.mass = m_mass - m_standingMass;
        event.point = worldPoint({0.f, m_baseY, 0.f});
        event.by = by;
        raise(event);
    }
}

bool Destructible::breakBlock(int index, Node* by)
{
    if (index < 0 || index >= blockCount() || !m_blocks[static_cast<std::size_t>(index)].standing)
    {
        return false;
    }
    DestructibleBlock& block = m_blocks[static_cast<std::size_t>(index)];
    block.health = 0.f;
    DestructibleEvent event;
    event.type = DestructibleEventType::BlockBroken;
    event.block = index;
    event.floor = block.floor;
    event.blocks = 1;
    event.mass = block.mass;
    event.point = worldPoint(block.position);
    event.by = by;
    removeBlock(index);
    raise(event);
    settle(by);
    return true;
}

bool Destructible::damageBlock(int index, float amount, Node* by)
{
    if (index < 0 || index >= blockCount() || !m_blocks[static_cast<std::size_t>(index)].standing)
    {
        return false;
    }
    DestructibleBlock& block = m_blocks[static_cast<std::size_t>(index)];
    if (amount > 0.f)
    {
        block.health -= amount;
        if (block.health <= 0.f)
        {
            breakBlock(index, by);
        }
    }
    return true;
}

int Destructible::damage(const vector3& point, float radius, float amount, Node* by)
{
    if (m_blocks.empty() || !(amount > 0.f))
    {
        return 0;
    }
    const Node* owner = node();
    const Matrix4 world = owner ? owner->worldMatrix() : Matrix4::identity();
    const vector3 local = owner ? transformed(world.inverse(), point) : point;
    const float reach = std::max(radius, 0.f) / lengthScale(world);
    // What has come off, where it is now, and first: what this damage brings down is not
    // hit by it a second time.
    const int fallen = m_chunkDamage ? damageChunks(point, reach, amount, by) : 0;
    if ((local - m_middle).length() > m_reach + reach + 1.0e-3f)
    {
        return fallen;
    }
    // What breaks now is thrown away from here.
    struct Blast
    {
        Destructible& of;
        ~Blast() { of.m_blasting = false; }
    } blast{*this};
    m_blasting = true;
    m_blastPoint = point;
    std::vector<int> broken;
    for (std::size_t i = 0; i < m_blocks.size(); ++i)
    {
        DestructibleBlock& block = m_blocks[i];
        if (!block.standing)
        {
            continue;
        }
        const float distance = distanceToBlock(block, local);
        if (distance > reach + 1.0e-4f)
        {
            continue;
        }
        const float share = reach > 1.0e-4f ? std::clamp(1.f - distance / reach, 0.f, 1.f) : 1.f;
        block.health -= amount * share;
        if (block.health <= 0.f)
        {
            broken.push_back(static_cast<int>(i));
        }
    }
    for (const int index : broken)
    {
        DestructibleBlock& block = m_blocks[static_cast<std::size_t>(index)];
        block.health = 0.f;
        DestructibleEvent event;
        event.type = DestructibleEventType::BlockBroken;
        event.block = index;
        event.floor = block.floor;
        event.blocks = 1;
        event.mass = block.mass;
        event.point = worldPoint(block.position);
        event.by = by;
        removeBlock(index);
        raise(event);
    }
    if (!broken.empty())
    {
        settle(by);
    }
    return static_cast<int>(broken.size()) + fallen;
}

int Destructible::damageChunks(const vector3& point, float reach, float amount, Node* by)
{
    const Node* owner = node();
    if (!owner || m_chunks.empty())
    {
        return 0;
    }
    const Matrix4 placed = owner->worldMatrix();
    const bool world = m_world && !m_worldAlive.expired();
    int count = 0;
    std::vector<int> broken;
    for (Chunk& chunk : m_chunks)
    {
        if (chunk.blocks.empty())
        {
            continue;
        }
        // Where a falling chunk is now, not where the last update found it: a ray cast after
        // the frame's physics hit it where the physics has it.
        if (chunk.moving && world && chunk.body != 0 && m_world->compoundAlive(chunk.body))
        {
            vector3 at;
            quaternion turned;
            if (m_world->compoundPose(chunk.body, at, turned))
            {
                chunk.moved = placeOf(at, turned) * chunk.cameOff;
            }
        }
        // The point as the chunk's blocks would have it had the chunk not moved.
        const Matrix4 lies = chunk.moved * placed;
        const vector3 local = transformed(lies.inverse(), point);
        broken.clear();
        for (const int index : chunk.blocks)
        {
            DestructibleBlock& block = m_blocks[static_cast<std::size_t>(index)];
            const float distance = distanceToBlock(block, local);
            if (distance > reach + 1.0e-4f)
            {
                continue;
            }
            const float share = reach > 1.0e-4f ? std::clamp(1.f - distance / reach, 0.f, 1.f) : 1.f;
            block.health -= amount * share;
            if (block.health <= 0.f)
            {
                broken.push_back(index);
            }
        }
        if (broken.empty())
        {
            continue;
        }
        const bool lying = !chunk.moving;
        for (const int index : broken)
        {
            DestructibleBlock& block = m_blocks[static_cast<std::size_t>(index)];
            block.health = 0.f;
            DestructibleEvent event;
            event.type = DestructibleEventType::BlockBroken;
            event.block = index;
            event.floor = block.floor;
            event.blocks = 1;
            event.mass = block.mass;
            event.point = transformed(lies, block.position);
            event.by = by;
            // Its pieces, from where it is: asked while it is still in its chunk.
            if (m_toRubble && m_fragments >= 2)
            {
                Scattered gone;
                gone.block = index;
                if (blockWorld(index, gone.world))
                {
                    gone.blast = true;
                    gone.from = point;
                    m_scattered.push_back(gone);
                }
            }
            chunk.blocks.erase(std::find(chunk.blocks.begin(), chunk.blocks.end(), index));
            chunk.mass = std::max(chunk.mass - block.mass, 0.f);
            m_state[static_cast<std::size_t>(index)] = kGone;
            dropCopy(index);
            if (lying && !chunk.small && world && m_rubble != 0 && m_world->compoundAlive(m_rubble))
            {
                // Out of the body that lies at once: the next ray of the same frame goes
                // through where it was.
                m_world->removeCompoundPart(m_rubble, static_cast<std::uint32_t>(index) + 1u);
            }
            if (world)
            {
                // What rested on it is woken.
                const float size = lengthScale(placed);
                const float half = std::max({block.halfExtents.x, block.halfExtents.y, block.halfExtents.z}) * size + 0.5f;
                m_world->wakeBodiesInBox(event.point - vector3{half, half, half}, event.point + vector3{half, half, half});
            }
            raise(event);
            ++count;
        }
        m_cutStale = m_cutBuilt;
        if (chunk.blocks.empty())
        {
            layDown(chunk, true);
        }
        else if (!lying)
        {
            remakeChunkBody(chunk);
            // Hit on its way down, it is no longer one that only comes to rest again: it
            // breaks up where it lands as any chunk that falls.
            chunk.settling = false;
        }
        else
        {
            wakeChunk(chunk, by);
        }
    }
    if (world && m_rubble != 0 && m_world->compoundAlive(m_rubble) && m_world->compoundPartCount(m_rubble) == 0)
    {
        // Nothing lies any more.
        m_world->destroyCompound(m_rubble);
        m_rubble = 0;
    }
    return count;
}

std::uint32_t Destructible::makeChunkBody(const Chunk& chunk, const vector3& at, const quaternion& turned)
{
    Node* owner = node();
    if (!owner || !m_world || m_worldAlive.expired() || chunk.blocks.empty())
    {
        return 0;
    }
    // As comeOff makes it, about the same middle, so that the chunk's place still holds.
    const MeshInstance pose = meshInstanceFrom(owner->worldMatrix());
    const vector3 size{std::fabs(pose.scale.x), std::fabs(pose.scale.y), std::fabs(pose.scale.z)};
    std::vector<CompoundPart> parts;
    float volume = 0.f;
    for (const int index : chunk.blocks)
    {
        const DestructibleBlock& block = m_blocks[static_cast<std::size_t>(index)];
        CompoundPart part;
        const vector3 offset = block.position - chunk.centre;
        part.position = {offset.x * size.x, offset.y * size.y, offset.z * size.z};
        part.rotation = block.rotation;
        part.halfExtents = {
            std::max(block.halfExtents.x * size.x * 0.97f, 0.05f), std::max(block.halfExtents.y * size.y * 0.97f, 0.05f),
            std::max(block.halfExtents.z * size.z * 0.97f, 0.05f)};
        part.tag = static_cast<std::uint32_t>(index) + 1u;
        volume += 8.f * part.halfExtents.x * part.halfExtents.y * part.halfExtents.z;
        parts.push_back(part);
    }
    CompoundDesc desc;
    desc.parts = parts.data();
    desc.partCount = static_cast<int>(parts.size());
    desc.position = at;
    desc.rotation = turned;
    desc.dynamic = true;
    desc.density = volume > 1.0e-6f ? std::max(chunk.mass / volume, 1.f) : m_density;
    desc.layer = chunk.small ? m_smallChunkLayer : m_chunkLayer;
    desc.owner = owner;
    desc.contactReports = true;
    return m_world->createCompound(desc);
}

void Destructible::wakeChunk(Chunk& chunk, Node* by)
{
    const bool world = node() && m_world && !m_worldAlive.expired();
    // With no world to fall in, or one chunk too many falling, it stays as it lies.
    if (!world || chunk.moving || chunk.blocks.empty() || g_movingChunks >= g_maxMovingChunks)
    {
        return;
    }
    // Where it lies is where its body was when it came to rest.
    const MeshInstance where = meshInstanceFrom(chunk.moved * chunk.cameOff.inverse());
    const std::uint32_t body = makeChunkBody(chunk, where.position, where.rotation);
    if (body == 0)
    {
        return;
    }
    if (!chunk.small && m_rubble != 0 && m_world->compoundAlive(m_rubble))
    {
        // Out of the body that lies: it is one of its own again.
        for (const int index : chunk.blocks)
        {
            m_world->removeCompoundPart(m_rubble, static_cast<std::uint32_t>(index) + 1u);
        }
    }
    chunk.body = body;
    chunk.moving = true;
    chunk.still = 0;
    chunk.shatter = false;
    chunk.settling = false;
    // It falls: a state that left it to fall again asks no more of it.
    chunk.fallAgain = 0;
    // This fall is the doing of whoever broke the block, not of whoever felled the chunk
    // the first time, who may be long gone: its impacts name the one of now.
    chunk.by = by;
    ++g_movingChunks;
    // What slept on it falls with it: left asleep it would stay in the air where the chunk
    // lay. Everything the chunk's blocks reach, not the place of the broken one alone.
    const Matrix4 lies = chunk.moved * node()->worldMatrix();
    const float size = lengthScale(node()->worldMatrix());
    vector3 low;
    vector3 high;
    bool any = false;
    for (const int index : chunk.blocks)
    {
        const DestructibleBlock& block = m_blocks[static_cast<std::size_t>(index)];
        const vector3 middle = transformed(lies, block.position);
        const float reach = block.halfExtents.length() * size + 0.5f;
        const vector3 from = middle - vector3{reach, reach, reach};
        const vector3 to = middle + vector3{reach, reach, reach};
        low = any ? vector3{std::min(low.x, from.x), std::min(low.y, from.y), std::min(low.z, from.z)} : from;
        high = any ? vector3{std::max(high.x, to.x), std::max(high.y, to.y), std::max(high.z, to.z)} : to;
        any = true;
    }
    if (any)
    {
        m_world->wakeBodiesInBox(low, high);
    }
}

void Destructible::remakeChunkBody(Chunk& chunk)
{
    Node* owner = node();
    if (!owner || !m_world || m_worldAlive.expired() || chunk.body == 0 || !m_world->compoundAlive(chunk.body))
    {
        return;
    }
    vector3 at;
    quaternion turned;
    vector3 linear;
    vector3 angular;
    if (!m_world->compoundPose(chunk.body, at, turned) || !m_world->compoundVelocity(chunk.body, linear, angular))
    {
        return;
    }
    const std::uint32_t body = makeChunkBody(chunk, at, turned);
    if (body == 0)
    {
        // The one it has stays, with the part of the block that went.
        return;
    }
    m_world->setCompoundVelocity(body, linear, angular);
    m_world->destroyCompound(chunk.body);
    // What the body it had met in the frame's ticks is still to be told (updateChunks).
    chunk.bodyBefore = chunk.bodyBefore != 0 ? chunk.bodyBefore : chunk.body;
    chunk.body = body;
    chunk.still = 0;
}

void Destructible::dropCopy(int index)
{
    Drawn& drawn = m_drawn[static_cast<std::size_t>(index)];
    if (drawn.kind >= 0 && drawn.kind < static_cast<int>(m_kinds.size()) && drawn.copy >= 0)
    {
        Kind& kind = m_kinds[static_cast<std::size_t>(drawn.kind)];
        const int last = static_cast<int>(kind.blocks.size()) - 1;
        if (kind.copies && drawn.copy <= last)
        {
            // The last of its kind takes its place.
            if (drawn.copy != last)
            {
                kind.copies->set(drawn.copy, kind.copies->instance(last));
                const int moved = kind.blocks[static_cast<std::size_t>(last)];
                kind.blocks[static_cast<std::size_t>(drawn.copy)] = moved;
                m_drawn[static_cast<std::size_t>(moved)].copy = drawn.copy;
            }
            kind.copies->remove(last);
            kind.blocks.pop_back();
        }
    }
    drawn = Drawn{};
}

void Destructible::buildFromPieces(Scene& scene)
{
    Node* owner = node();
    if (!owner)
    {
        return;
    }
    const Matrix4 toOwn = owner->worldMatrix().inverse();
    std::vector<DestructibleBlock> blocks;
    std::vector<Drawn> drawn;
    std::vector<Matrix4> placedAt;
    std::vector<Node*> taken;
    int unnamed = 0;
    std::vector<Node*> stack;
    for (const auto& child : owner->children())
    {
        if (child)
        {
            stack.push_back(child.get());
        }
    }
    while (!stack.empty())
    {
        Node* at = stack.back();
        stack.pop_back();
        if (!at->active())
        {
            continue;
        }
        for (const auto& child : at->children())
        {
            if (child)
            {
                stack.push_back(child.get());
            }
        }
        GameObject* piece = nullptr;
        for (const auto& object : at->objects())
        {
            piece = object && object->asGameObject() ? object->asGameObject() : piece;
        }
        const Mesh* mesh = piece ? piece->mesh() : nullptr;
        if (!mesh || mesh->indexCount() < 3 || mesh->bounds().empty)
        {
            continue;
        }
        std::string meshId;
        std::vector<std::string> materialIds;
        if (!scene.meshObjectIds(*piece, meshId, materialIds))
        {
            ++unnamed;
            continue;
        }
        // The piece where it stands, seen from the destructible's node.
        const Matrix4 place = toOwn * at->worldMatrix();
        const MeshInstance copy = meshInstanceFrom(place);
        const Aabb& box = mesh->bounds();
        const vector3 middle = (box.min + box.max) * 0.5f;
        const vector3 half = (box.max - box.min) * 0.5f;
        DestructibleBlock block;
        block.position = transformed(place, middle);
        block.rotation = copy.rotation;
        block.halfExtents = {half.x * std::fabs(copy.scale.x), half.y * std::fabs(copy.scale.y), half.z * std::fabs(copy.scale.z)};
        int kind = -1;
        for (std::size_t k = 0; k < m_kinds.size(); ++k)
        {
            if (m_kinds[k].meshId == meshId && m_kinds[k].materialIds == materialIds)
            {
                kind = static_cast<int>(k);
                break;
            }
        }
        if (kind < 0)
        {
            Kind made;
            made.meshId = meshId;
            made.materialIds = materialIds;
            made.copies = std::make_unique<MeshInstances>();
            made.copies->setMeshId(meshId);
            made.copies->setMaterialIds(materialIds);
            m_kinds.push_back(std::move(made));
            kind = static_cast<int>(m_kinds.size()) - 1;
        }
        Kind& into = m_kinds[static_cast<std::size_t>(kind)];
        Drawn where;
        where.kind = kind;
        where.copy = into.copies->add(copy);
        into.blocks.push_back(static_cast<int>(blocks.size()));
        blocks.push_back(block);
        drawn.push_back(where);
        placedAt.push_back(place);
        taken.push_back(at);
    }
    if (unnamed > 0)
    {
        logError(
            "Destructible '%s': %d pieces have a mesh or a material that is not in the scene's library, and are left as they are", owner->name().c_str(),
            unnamed);
    }
    if (blocks.empty())
    {
        m_buildFailed = true;
        logError("Destructible '%s': no node under it has a mesh to make a block of", owner->name().c_str());
        return;
    }
    // The pieces are the destructible's to draw and to hold from here on.
    m_taken.clear();
    for (Node* piece : taken)
    {
        piece->setActive(false);
        m_taken.insert(piece);
    }
    m_blocks = std::move(blocks);
    m_drawn = std::move(drawn);
    m_placed = std::move(placedAt);
    finishBlocks();
}

namespace
{

Vertex between(const Vertex& a, const Vertex& b, float t)
{
    Vertex out;
    out.position = a.position + (b.position - a.position) * t;
    out.texCoord = {a.texCoord.x + (b.texCoord.x - a.texCoord.x) * t, a.texCoord.y + (b.texCoord.y - a.texCoord.y) * t};
    const vector3 normal = a.normal + (b.normal - a.normal) * t;
    out.normal = normal.lengthSquared() > 1.0e-12f ? normal.normalized() : a.normal;
    const vector3 tangent = a.tangent + (b.tangent - a.tangent) * t;
    out.tangent = tangent.lengthSquared() > 1.0e-12f ? tangent.normalized() : a.tangent;
    out.bitangentSign = a.bitangentSign;
    out.color = a.color + (b.color - a.color) * t;
    out.alpha = a.alpha + (b.alpha - a.alpha) * t;
    return out;
}

float along(const vector3& v, int axis)
{
    return axis == 0 ? v.x : (axis == 1 ? v.y : v.z);
}

// Keeps what a polygon has on one side of a plane across an axis.
void keepSide(std::vector<Vertex>& polygon, std::vector<Vertex>& scratch, int axis, float at, bool above)
{
    scratch.clear();
    const std::size_t count = polygon.size();
    for (std::size_t i = 0; i < count; ++i)
    {
        const Vertex& a = polygon[i];
        const Vertex& b = polygon[(i + 1) % count];
        const float da = above ? along(a.position, axis) - at : at - along(a.position, axis);
        const float db = above ? along(b.position, axis) - at : at - along(b.position, axis);
        if (da >= 0.f)
        {
            scratch.push_back(a);
        }
        if ((da >= 0.f) != (db >= 0.f))
        {
            scratch.push_back(between(a, b, da / (da - db)));
        }
    }
    polygon.swap(scratch);
}

} // namespace

void Destructible::buildFromCut(Scene& scene)
{
    const Node* owner = node();
    const char* name = owner ? owner->name().c_str() : "";
    const Mesh* source = m_meshId.empty() ? nullptr : scene.mesh(m_meshId);
    if (!source || source->indexCount() < 3 || source->vertexCount() < 3 || source->bounds().empty)
    {
        m_buildFailed = true;
        logError("Destructible '%s': the mesh '%s' to cut is not in the scene, or has no triangle", name, m_meshId.c_str());
        return;
    }
    const Aabb box = source->bounds();
    const vector3 size = box.max - box.min;
    // A grid of cells from the mesh's lowest corner. No more than 64 along an axis: a cell
    // grows before the grid does.
    int cells[3];
    float step[3];
    for (int axis = 0; axis < 3; ++axis)
    {
        const float length = std::max(along(size, axis), 1.0e-4f);
        const float wanted = std::max(along(m_cell, axis), 0.05f);
        cells[axis] = std::clamp(static_cast<int>(std::ceil(length / wanted - 1.0e-4f)), 1, 64);
        step[axis] = std::max(wanted, length / static_cast<float>(cells[axis]));
    }
    const auto cellOf = [&](float value, int axis) {
        return std::clamp(static_cast<int>(std::floor((value - along(box.min, axis)) / step[axis])), 0, cells[axis] - 1);
    };
    // The parts of the mesh, each with its own material.
    struct Part
    {
        std::uint32_t offset = 0;
        std::uint32_t count = 0;
    };
    std::vector<Part> parts;
    for (const SubMesh& sub : source->subMeshes())
    {
        parts.push_back({sub.indexOffset, sub.indexCount});
    }
    if (parts.empty())
    {
        parts.push_back({0, source->indexCount()});
    }
    // What each cell gets: its own vertices, and its triangles for each part.
    struct Cell
    {
        std::vector<Vertex> vertices;
        std::vector<std::vector<std::uint32_t>> indices;
        // A vertex of the mesh that is whole in this cell, by its number there.
        std::unordered_map<std::uint32_t, std::uint32_t> whole;
    };
    std::unordered_map<int, Cell> filled;
    const auto cellAt = [&](int x, int y, int z) -> Cell& {
        Cell& cell = filled[(z * cells[1] + y) * cells[0] + x];
        if (cell.indices.empty())
        {
            cell.indices.resize(parts.size());
        }
        return cell;
    };
    const Vertex* vertices = source->vertices();
    const std::uint32_t* indices = source->indices();
    std::vector<Vertex> polygon;
    std::vector<Vertex> scratch;
    for (std::size_t p = 0; p < parts.size(); ++p)
    {
        const std::uint32_t end = std::min(parts[p].offset + parts[p].count, source->indexCount());
        for (std::uint32_t i = parts[p].offset; i + 2 < end; i += 3)
        {
            const std::uint32_t corner[3] = {indices[i], indices[i + 1], indices[i + 2]};
            if (corner[0] >= source->vertexCount() || corner[1] >= source->vertexCount() || corner[2] >= source->vertexCount())
            {
                continue;
            }
            int low[3];
            int high[3];
            const vector3 facing = cross(
                vertices[corner[1]].position - vertices[corner[0]].position, vertices[corner[2]].position - vertices[corner[0]].position);
            for (int axis = 0; axis < 3; ++axis)
            {
                const float a = along(vertices[corner[0]].position, axis);
                const float b = along(vertices[corner[1]].position, axis);
                const float c = along(vertices[corner[2]].position, axis);
                low[axis] = cellOf(std::min(a, std::min(b, c)), axis);
                high[axis] = cellOf(std::max(a, std::max(b, c)), axis);
                // A face that lies on a plane of the grid is of the cell behind it: the top
                // of a floor at the plane belongs to the floor, not to the air over it.
                if (a == b && b == c && low[axis] > 0 && a == along(box.min, axis) + static_cast<float>(low[axis]) * step[axis] &&
                    along(facing, axis) > 0.f)
                {
                    --low[axis];
                    --high[axis];
                }
            }
            if (low[0] == high[0] && low[1] == high[1] && low[2] == high[2])
            {
                // Whole in one cell: as it is, its corners shared with its neighbours there.
                Cell& cell = cellAt(low[0], low[1], low[2]);
                for (const std::uint32_t index : corner)
                {
                    const auto known = cell.whole.find(index);
                    std::uint32_t at = 0;
                    if (known == cell.whole.end())
                    {
                        at = static_cast<std::uint32_t>(cell.vertices.size());
                        cell.vertices.push_back(vertices[index]);
                        cell.whole.emplace(index, at);
                    }
                    else
                    {
                        at = known->second;
                    }
                    cell.indices[p].push_back(at);
                }
                continue;
            }
            for (int z = low[2]; z <= high[2]; ++z)
            {
                for (int y = low[1]; y <= high[1]; ++y)
                {
                    for (int x = low[0]; x <= high[0]; ++x)
                    {
                        polygon.assign({vertices[corner[0]], vertices[corner[1]], vertices[corner[2]]});
                        const int at[3] = {x, y, z};
                        for (int axis = 0; axis < 3 && polygon.size() >= 3; ++axis)
                        {
                            // The outermost cells take what is past the grid too.
                            if (at[axis] > 0)
                            {
                                keepSide(polygon, scratch, axis, along(box.min, axis) + static_cast<float>(at[axis]) * step[axis], true);
                            }
                            if (at[axis] < cells[axis] - 1 && polygon.size() >= 3)
                            {
                                keepSide(polygon, scratch, axis, along(box.min, axis) + static_cast<float>(at[axis] + 1) * step[axis], false);
                            }
                        }
                        if (polygon.size() < 3)
                        {
                            continue;
                        }
                        // A sliver with no area is nothing to draw.
                        vector3 area;
                        for (std::size_t k = 1; k + 1 < polygon.size(); ++k)
                        {
                            area = area + cross(polygon[k].position - polygon[0].position, polygon[k + 1].position - polygon[0].position);
                        }
                        if (area.lengthSquared() < 1.0e-14f)
                        {
                            continue;
                        }
                        Cell& cell = cellAt(x, y, z);
                        const std::uint32_t first = static_cast<std::uint32_t>(cell.vertices.size());
                        cell.vertices.insert(cell.vertices.end(), polygon.begin(), polygon.end());
                        for (std::size_t k = 1; k + 1 < polygon.size(); ++k)
                        {
                            cell.indices[p].push_back(first);
                            cell.indices[p].push_back(first + static_cast<std::uint32_t>(k));
                            cell.indices[p].push_back(first + static_cast<std::uint32_t>(k) + 1u);
                        }
                    }
                }
            }
        }
    }
    // The faces on the cuts. Where a plane of the grid goes through the solid of the mesh
    // its section is a face of the cell before it and, seen from the other side, of the
    // cell after it. A mesh that is no solid there leaves no closed line, and has none.
    struct Caps
    {
        std::array<std::vector<Vertex>, 6> sides;
    };
    std::unordered_map<int, Caps> caps;
    {
        FractureSource whole;
        whole.vertices = vertices;
        whole.vertexCount = source->vertexCount();
        whole.indices = indices;
        whole.indexCount = source->indexCount();
        std::vector<Vertex> faces;
        const auto filledAt = [&](const int at[3]) {
            const int key = (at[2] * cells[1] + at[1]) * cells[0] + at[0];
            const auto found = filled.find(key);
            return found != filled.end() && !found->second.vertices.empty() ? key : -1;
        };
        for (int axis = 0; axis < 3; ++axis)
        {
            const int across[2] = {(axis + 1) % 3, (axis + 2) % 3};
            for (int k = 1; k < cells[axis]; ++k)
            {
                const float level = along(box.min, axis) + static_cast<float>(k) * step[axis];
                vector3 normal;
                (axis == 0 ? normal.x : (axis == 1 ? normal.y : normal.z)) = 1.f;
                faces.clear();
                if (meshSection(whole, normal, level, m_insideUvScale, faces) == 0)
                {
                    continue;
                }
                for (std::size_t t = 0; t + 2 < faces.size(); t += 3)
                {
                    int low[2];
                    int high[2];
                    for (int side = 0; side < 2; ++side)
                    {
                        const float a = along(faces[t].position, across[side]);
                        const float b = along(faces[t + 1].position, across[side]);
                        const float c = along(faces[t + 2].position, across[side]);
                        low[side] = cellOf(std::min(a, std::min(b, c)), across[side]);
                        high[side] = cellOf(std::max(a, std::max(b, c)), across[side]);
                    }
                    for (int first = low[0]; first <= high[0]; ++first)
                    {
                        for (int second = low[1]; second <= high[1]; ++second)
                        {
                            polygon.assign({faces[t], faces[t + 1], faces[t + 2]});
                            const int place[2] = {first, second};
                            for (int side = 0; side < 2 && polygon.size() >= 3; ++side)
                            {
                                const int other = across[side];
                                if (place[side] > 0)
                                {
                                    keepSide(polygon, scratch, other, along(box.min, other) + static_cast<float>(place[side]) * step[other], true);
                                }
                                if (place[side] < cells[other] - 1 && polygon.size() >= 3)
                                {
                                    keepSide(polygon, scratch, other, along(box.min, other) + static_cast<float>(place[side] + 1) * step[other], false);
                                }
                            }
                            if (polygon.size() < 3)
                            {
                                continue;
                            }
                            vector3 area;
                            for (std::size_t n = 1; n + 1 < polygon.size(); ++n)
                            {
                                area = area + cross(polygon[n].position - polygon[0].position, polygon[n + 1].position - polygon[0].position);
                            }
                            if (area.lengthSquared() < 1.0e-14f)
                            {
                                continue;
                            }
                            int at[3];
                            at[across[0]] = first;
                            at[across[1]] = second;
                            // The cell before the plane: the face looks along the axis.
                            at[axis] = k - 1;
                            int key = filledAt(at);
                            if (key >= 0)
                            {
                                std::vector<Vertex>& list = caps[key].sides[static_cast<std::size_t>(axis * 2 + 1)];
                                for (std::size_t n = 1; n + 1 < polygon.size(); ++n)
                                {
                                    list.push_back(polygon[0]);
                                    list.push_back(polygon[n]);
                                    list.push_back(polygon[n + 1]);
                                }
                            }
                            // The cell after it: the same face from the other side.
                            at[axis] = k;
                            key = filledAt(at);
                            if (key >= 0)
                            {
                                std::vector<Vertex>& list = caps[key].sides[static_cast<std::size_t>(axis * 2)];
                                for (std::size_t n = 1; n + 1 < polygon.size(); ++n)
                                {
                                    for (const std::size_t corner : {std::size_t{0}, n + 1, n})
                                    {
                                        Vertex vertex = polygon[corner];
                                        vertex.normal = vertex.normal * -1.f;
                                        vertex.bitangentSign = -vertex.bitangentSign;
                                        list.push_back(vertex);
                                    }
                                }
                            }
                        }
                    }
                }
            }
        }
    }
    // A block for each cell that got something, in the order of the cells, with all their
    // vertices in one mesh.
    std::vector<int> keys;
    keys.reserve(filled.size());
    for (const auto& entry : filled)
    {
        if (!entry.second.vertices.empty())
        {
            keys.push_back(entry.first);
        }
    }
    std::sort(keys.begin(), keys.end());
    if (keys.empty())
    {
        m_buildFailed = true;
        logError("Destructible '%s': the mesh '%s' gave no block", name, m_meshId.c_str());
        return;
    }
    std::vector<Vertex> all;
    std::vector<DestructibleBlock> blocks;
    m_cutIndices.clear();
    m_cutCaps.assign(keys.size(), {});
    m_cutBeside.assign(keys.size(), {-1, -1, -1, -1, -1, -1});
    m_cutSolid = -1;
    m_cutPieces.clear();
    m_cutCapped = false;
    std::unordered_map<int, int> blockOf;
    for (std::size_t i = 0; i < keys.size(); ++i)
    {
        blockOf.emplace(keys[i], static_cast<int>(i));
    }
    for (std::size_t i = 0; i < keys.size(); ++i)
    {
        const int key = keys[i];
        const int at[3] = {key % cells[0], (key / cells[0]) % cells[1], key / (cells[0] * cells[1])};
        for (int side = 0; side < 6; ++side)
        {
            int beside[3] = {at[0], at[1], at[2]};
            beside[side / 2] += (side % 2) ? 1 : -1;
            if (beside[side / 2] < 0 || beside[side / 2] >= cells[side / 2])
            {
                continue;
            }
            const auto found = blockOf.find((beside[2] * cells[1] + beside[1]) * cells[0] + beside[0]);
            m_cutBeside[i][static_cast<std::size_t>(side)] = found != blockOf.end() ? found->second : -1;
        }
    }
    for (const int key : keys)
    {
        Cell& cell = filled[key];
        const std::uint32_t base = static_cast<std::uint32_t>(all.size());
        vector3 low = cell.vertices[0].position;
        vector3 high = low;
        for (const Vertex& vertex : cell.vertices)
        {
            low = {std::min(low.x, vertex.position.x), std::min(low.y, vertex.position.y), std::min(low.z, vertex.position.z)};
            high = {std::max(high.x, vertex.position.x), std::max(high.y, vertex.position.y), std::max(high.z, vertex.position.z)};
        }
        all.insert(all.end(), cell.vertices.begin(), cell.vertices.end());
        for (std::vector<std::uint32_t>& list : cell.indices)
        {
            for (std::uint32_t& index : list)
            {
                index += base;
            }
        }
        m_cutIndices.push_back(std::move(cell.indices));
        // Its faces on the cuts, after its own vertices. They are no part of its box.
        const auto capped = caps.find(key);
        if (capped != caps.end())
        {
            for (std::size_t side = 0; side < 6; ++side)
            {
                std::vector<std::uint32_t>& list = m_cutCaps[blocks.size()][side];
                for (const Vertex& vertex : capped->second.sides[side])
                {
                    list.push_back(static_cast<std::uint32_t>(all.size()));
                    all.push_back(vertex);
                }
                m_cutCapped = m_cutCapped || !list.empty();
            }
        }
        DestructibleBlock block;
        block.position = (low + high) * 0.5f;
        block.halfExtents = (high - low) * 0.5f;
        blocks.push_back(block);
    }
    m_cutMesh.clear();
    m_cutMesh.setVertices(std::move(all));
    m_cutRanges.assign(parts.size() + (m_cutCapped ? 1 : 0), CutRange{});
    m_cutParts = static_cast<int>(parts.size());
    m_cutBuilt = true;
    m_cutStale = true;
    m_blocks = std::move(blocks);
    m_drawn.assign(m_blocks.size(), Drawn{});
    finishBlocks();
}

const Mesh* Destructible::cutMesh()
{
    if (!m_cutBuilt)
    {
        return nullptr;
    }
    if (m_cutStale)
    {
        // The triangles of the blocks that stand, part after part; then each chunk's.
        std::vector<std::uint32_t> indices;
        const std::size_t partCount = static_cast<std::size_t>(m_cutParts);
        const auto add = [&](std::size_t block, std::size_t part) {
            if (block < m_cutIndices.size() && part < m_cutIndices[block].size())
            {
                indices.insert(indices.end(), m_cutIndices[block][part].begin(), m_cutIndices[block][part].end());
            }
        };
        for (std::size_t p = 0; p < partCount; ++p)
        {
            m_cutRanges[p].offset = static_cast<std::uint32_t>(indices.size());
            for (std::size_t b = 0; b < m_blocks.size(); ++b)
            {
                if (m_blocks[b].standing)
                {
                    add(b, p);
                }
            }
            m_cutRanges[p].count = static_cast<std::uint32_t>(indices.size()) - m_cutRanges[p].offset;
        }
        // The faces on the cuts of what stands: those across which nothing stands.
        const auto addCaps = [&](std::size_t block, const std::vector<int>& group, int own) {
            if (block >= m_cutCaps.size())
            {
                return;
            }
            for (std::size_t side = 0; side < 6; ++side)
            {
                const int beside = m_cutBeside[block][side];
                if (beside >= 0 && static_cast<std::size_t>(beside) < group.size() && group[static_cast<std::size_t>(beside)] == own)
                {
                    continue;
                }
                indices.insert(indices.end(), m_cutCaps[block][side].begin(), m_cutCaps[block][side].end());
            }
        };
        // Which run each block is drawn in: 0 standing, 1 and up its chunk, -1 none.
        std::vector<int> runOf(m_blocks.size(), -1);
        for (std::size_t b = 0; b < m_blocks.size(); ++b)
        {
            runOf[b] = m_blocks[b].standing ? 0 : -1;
        }
        for (std::size_t c = 0; c < m_chunks.size(); ++c)
        {
            for (const int block : m_chunks[c].blocks)
            {
                if (block >= 0 && static_cast<std::size_t>(block) < runOf.size())
                {
                    runOf[static_cast<std::size_t>(block)] = static_cast<int>(c) + 1;
                }
            }
        }
        if (m_cutCapped)
        {
            m_cutRanges[partCount].offset = static_cast<std::uint32_t>(indices.size());
            for (std::size_t b = 0; b < m_blocks.size(); ++b)
            {
                if (m_blocks[b].standing)
                {
                    addCaps(b, runOf, 0);
                }
            }
            m_cutRanges[partCount].count = static_cast<std::uint32_t>(indices.size()) - m_cutRanges[partCount].offset;
        }
        const std::size_t lists = partCount + (m_cutCapped ? 1 : 0);
        for (std::size_t c = 0; c < m_chunks.size(); ++c)
        {
            Chunk& chunk = m_chunks[c];
            chunk.offsets.assign(lists, 0);
            chunk.counts.assign(lists, 0);
            for (std::size_t p = 0; p < partCount; ++p)
            {
                chunk.offsets[p] = static_cast<std::uint32_t>(indices.size());
                for (const int block : chunk.blocks)
                {
                    add(static_cast<std::size_t>(block), p);
                }
                chunk.counts[p] = static_cast<std::uint32_t>(indices.size()) - chunk.offsets[p];
            }
            if (m_cutCapped)
            {
                chunk.offsets[partCount] = static_cast<std::uint32_t>(indices.size());
                for (const int block : chunk.blocks)
                {
                    addCaps(static_cast<std::size_t>(block), runOf, static_cast<int>(c) + 1);
                }
                chunk.counts[partCount] = static_cast<std::uint32_t>(indices.size()) - chunk.offsets[partCount];
            }
        }
        m_cutMesh.setIndices(std::move(indices));
        m_cutStale = false;
    }
    return &m_cutMesh;
}

bool Destructible::cutRun(int run, int part, Matrix4& world, std::uint32_t& indexOffset, std::uint32_t& indexCount) const
{
    const Node* owner = node();
    if (!m_cutBuilt || m_cutStale || !owner || part < 0 || part >= cutPartCount() || run < 0 || run > static_cast<int>(m_chunks.size()))
    {
        return false;
    }
    if (run == 0)
    {
        world = owner->worldMatrix();
        indexOffset = m_cutRanges[static_cast<std::size_t>(part)].offset;
        indexCount = m_cutRanges[static_cast<std::size_t>(part)].count;
        return indexCount > 0;
    }
    const Chunk& chunk = m_chunks[static_cast<std::size_t>(run) - 1];
    if (static_cast<std::size_t>(part) >= chunk.counts.size())
    {
        return false;
    }
    world = chunk.drawn * owner->worldMatrix();
    indexOffset = chunk.offsets[static_cast<std::size_t>(part)];
    indexCount = chunk.counts[static_cast<std::size_t>(part)];
    return indexCount > 0;
}

const Fractured* Destructible::fractured(Scene& scene, int block)
{
    if (!m_built || block < 0 || block >= blockCount() || m_fragments < 2)
    {
        return nullptr;
    }
    FractureSettings settings;
    settings.pieces = m_fragments;
    settings.uvScale = m_insideUvScale;
    if (m_cutBuilt)
    {
        const auto known = m_cutPieces.find(block);
        if (known != m_cutPieces.end())
        {
            return known->second.get();
        }
        // From the block's own triangles: its part of the mesh's surface, part by part, and
        // the faces on its cuts as one part more. Together they close when the mesh is a
        // solid, though their corners were worked out two ways and are a digit apart, which
        // the cutting allows for; and they are few, where the mesh may be many.
        const std::size_t at = static_cast<std::size_t>(block);
        if (m_cutSolid < 0)
        {
            const Mesh* mesh = m_meshId.empty() ? nullptr : scene.mesh(m_meshId);
            FractureSource whole;
            if (mesh)
            {
                whole.vertices = mesh->vertices();
                whole.vertexCount = mesh->vertexCount();
                whole.indices = mesh->indices();
                whole.indexCount = mesh->indexCount();
            }
            m_cutSolid = mesh && isSolid(whole) ? 1 : 0;
        }
        std::vector<std::uint32_t> indices;
        std::vector<FractureRange> parts;
        for (std::size_t p = 0; p < static_cast<std::size_t>(m_cutParts); ++p)
        {
            FractureRange range;
            range.offset = static_cast<std::uint32_t>(indices.size());
            if (at < m_cutIndices.size() && p < m_cutIndices[at].size())
            {
                indices.insert(indices.end(), m_cutIndices[at][p].begin(), m_cutIndices[at][p].end());
            }
            range.count = static_cast<std::uint32_t>(indices.size()) - range.offset;
            parts.push_back(range);
        }
        FractureRange cuts;
        cuts.offset = static_cast<std::uint32_t>(indices.size());
        if (at < m_cutCaps.size())
        {
            for (const std::vector<std::uint32_t>& side : m_cutCaps[at])
            {
                indices.insert(indices.end(), side.begin(), side.end());
            }
        }
        cuts.count = static_cast<std::uint32_t>(indices.size()) - cuts.offset;
        parts.push_back(cuts);
        FractureSource source;
        source.vertices = m_cutMesh.vertices();
        source.vertexCount = m_cutMesh.vertexCount();
        source.indices = indices.data();
        source.indexCount = indices.size();
        source.parts = parts.data();
        source.partCount = static_cast<int>(parts.size());
        source.solid = m_cutSolid;
        settings.seed = static_cast<std::uint32_t>(block) * 7919u + 1u;
        auto made = std::make_unique<Fractured>();
        if (!fracture(source, settings, *made))
        {
            made.reset();
        }
        else
        {
            // The faces on the block's cuts and the faces inside its pieces are one part,
            // the inside: they are one after the other in each piece.
            for (FracturePiece& piece : made->pieces)
            {
                const std::size_t last = piece.ranges.size() - 1;
                piece.ranges[last - 1].count += piece.ranges[last].count;
                piece.ranges.pop_back();
            }
            made->parts = m_cutParts;
        }
        return m_cutPieces.emplace(block, std::move(made)).first->second.get();
    }
    const int kindIndex = static_cast<std::size_t>(block) < m_kindOf.size() ? m_kindOf[static_cast<std::size_t>(block)] : -1;
    if (kindIndex < 0 || kindIndex >= static_cast<int>(m_kinds.size()))
    {
        return nullptr;
    }
    Kind& kind = m_kinds[static_cast<std::size_t>(kindIndex)];
    if (!kind.piecesTried)
    {
        kind.piecesTried = true;
        const Mesh* mesh = kind.meshId.empty() ? nullptr : scene.mesh(kind.meshId);
        // By the mesh's name: the same piece breaks the same way wherever it is.
        settings.seed = 1u;
        for (const char letter : kind.meshId)
        {
            settings.seed = settings.seed * 16777619u + static_cast<std::uint8_t>(letter);
        }
        auto made = std::make_unique<Fractured>();
        if (mesh && fractureMesh(*mesh, settings, *made))
        {
            kind.pieces = std::move(made);
        }
    }
    return kind.pieces.get();
}

bool Destructible::blockWorld(int block, Matrix4& world) const
{
    const Node* owner = node();
    if (!owner || !m_built || block < 0 || block >= blockCount())
    {
        return false;
    }
    const std::size_t at = static_cast<std::size_t>(block);
    // A piece's mesh is put where the piece was; the cut mesh is in the node's own space.
    Matrix4 place = owner->worldMatrix();
    if (at < m_state.size() && m_state[at] == kInChunk)
    {
        for (const Chunk& chunk : m_chunks)
        {
            if (std::find(chunk.blocks.begin(), chunk.blocks.end(), block) != chunk.blocks.end())
            {
                place = chunk.moved * place;
                break;
            }
        }
    }
    world = !m_cutBuilt && at < m_placed.size() ? place * m_placed[at] : place;
    return true;
}

bool Destructible::chunkMoving(int index) const
{
    return index >= 0 && index < chunkCount() && m_chunks[static_cast<std::size_t>(index)].moving;
}

int Destructible::wakeChunks(const vector3& low, const vector3& high, Node* by)
{
    Node* owner = node();
    if (owner && !owner->activeInHierarchy())
    {
        // It is not updated while its node is off: a chunk woken now would never be laid
        // down again. The box is kept for the update that comes when the node is on, a
        // few of them and then one round them all.
        if (m_wakeLater.size() >= 8)
        {
            std::pair<vector3, vector3> all = m_wakeLater.front();
            for (const auto& box : m_wakeLater)
            {
                all.first = {std::min(all.first.x, box.first.x), std::min(all.first.y, box.first.y), std::min(all.first.z, box.first.z)};
                all.second = {std::max(all.second.x, box.second.x), std::max(all.second.y, box.second.y), std::max(all.second.z, box.second.z)};
            }
            m_wakeLater.assign(1, all);
        }
        m_wakeLater.emplace_back(low, high);
        return 0;
    }
    if (!owner || !m_world || m_worldAlive.expired())
    {
        return 0;
    }
    const Matrix4 placed = owner->worldMatrix();
    const float size = lengthScale(placed);
    int woken = 0;
    for (Chunk& chunk : m_chunks)
    {
        if (chunk.moving || chunk.blocks.empty())
        {
            continue;
        }
        // Where it lies, block by block: the ball round each against the box.
        const Matrix4 lies = chunk.moved * placed;
        bool reaches = false;
        for (const int index : chunk.blocks)
        {
            const DestructibleBlock& block = m_blocks[static_cast<std::size_t>(index)];
            const vector3 middle = transformed(lies, block.position);
            const float reach = block.halfExtents.length() * size;
            const vector3 nearest{std::clamp(middle.x, low.x, high.x), std::clamp(middle.y, low.y, high.y), std::clamp(middle.z, low.z, high.z)};
            if ((nearest - middle).lengthSquared() <= reach * reach)
            {
                reaches = true;
                break;
            }
        }
        if (!reaches)
        {
            continue;
        }
        wakeChunk(chunk, by);
        woken += chunk.moving ? 1 : 0;
    }
    return woken;
}

bool Destructible::chunkPlace(int index, Matrix4& world) const
{
    const Node* owner = node();
    if (index < 0 || index >= chunkCount() || !owner || m_chunks[static_cast<std::size_t>(index)].blocks.empty())
    {
        return false;
    }
    // Where the middle of its first block is now, turned as the chunk is.
    const Chunk& chunk = m_chunks[static_cast<std::size_t>(index)];
    const DestructibleBlock& block = m_blocks[static_cast<std::size_t>(chunk.blocks.front())];
    world = chunk.moved * owner->worldMatrix() * placeOf(block.position, block.rotation);
    return true;
}

void Destructible::layDown(Chunk& chunk, bool gone)
{
    if (chunk.moving)
    {
        g_movingChunks = std::max(g_movingChunks - 1, 0);
    }
    if (chunk.body != 0 && m_world && !m_worldAlive.expired())
    {
        m_world->destroyCompound(chunk.body);
    }
    chunk.body = 0;
    chunk.moving = false;
    chunk.settling = false;
    if (!gone)
    {
        // The heavy ones lie as a part of one static body; the light ones as nothing.
        m_rubbleStale = m_rubbleStale || !chunk.small;
        // It is drawn where it lies.
        chunk.drawn = chunk.moved;
        placeCopies(chunk, chunk.moved);
        return;
    }
    // Fallen out of the world: its blocks are no longer drawn.
    for (const int index : chunk.blocks)
    {
        m_state[static_cast<std::size_t>(index)] = kGone;
        Drawn& drawn = m_drawn[static_cast<std::size_t>(index)];
        if (drawn.kind >= 0 && drawn.kind < static_cast<int>(m_kinds.size()) && drawn.copy >= 0)
        {
            Kind& kind = m_kinds[static_cast<std::size_t>(drawn.kind)];
            const int last = static_cast<int>(kind.blocks.size()) - 1;
            if (kind.copies && drawn.copy <= last)
            {
                if (drawn.copy != last)
                {
                    kind.copies->set(drawn.copy, kind.copies->instance(last));
                    const int moved = kind.blocks[static_cast<std::size_t>(last)];
                    kind.blocks[static_cast<std::size_t>(drawn.copy)] = moved;
                    m_drawn[static_cast<std::size_t>(moved)].copy = drawn.copy;
                }
                kind.copies->remove(last);
                kind.blocks.pop_back();
            }
        }
        drawn = Drawn{};
    }
    chunk.blocks.clear();
    m_cutStale = m_cutBuilt;
}

void Destructible::dropChunks()
{
    for (Chunk& chunk : m_chunks)
    {
        if (chunk.moving)
        {
            g_movingChunks = std::max(g_movingChunks - 1, 0);
        }
        if (chunk.body != 0 && m_world && !m_worldAlive.expired())
        {
            m_world->destroyCompound(chunk.body);
        }
    }
    m_chunks.clear();
    m_fallAgain = false;
    if (m_rubble != 0 && m_world && !m_worldAlive.expired())
    {
        m_world->destroyCompound(m_rubble);
    }
    m_rubble = 0;
    m_rubbleStale = false;
}

void Destructible::wakeRestored()
{
    Node* owner = node();
    if (!m_fallAgain || !owner || !m_world || m_worldAlive.expired())
    {
        return;
    }
    const Matrix4 placed = owner->worldMatrix();
    bool left = false;
    // Those that were falling hang in the air until they do: they go first. Then those
    // that lay, from the lowest up, so that one comes to rest before what lies on it falls.
    for (const std::uint8_t wanted : {std::uint8_t{2}, std::uint8_t{1}})
    {
        for (;;)
        {
            Chunk* next = nullptr;
            float lowest = 0.f;
            for (Chunk& chunk : m_chunks)
            {
                if (chunk.fallAgain != 0 && (chunk.moving || chunk.blocks.empty()))
                {
                    // Woken by something else, or all of it gone, since the state was put.
                    chunk.fallAgain = 0;
                }
                if (chunk.fallAgain != wanted)
                {
                    continue;
                }
                const float height = transformed(chunk.moved * placed, chunk.centre).y;
                if (!next || height < lowest)
                {
                    next = &chunk;
                    lowest = height;
                }
            }
            if (!next)
            {
                break;
            }
            // Those that only lay take half of the room at most: the rest is for what
            // falls, here and in every other destructible.
            const int room = wanted == 2 ? g_maxMovingChunks : (g_maxMovingChunks + 1) / 2;
            if (g_movingChunks >= room)
            {
                // One more may not fall now: asked again at the next update.
                left = true;
                break;
            }
            // One that cannot be given a body stays as it lies, and is not asked again.
            next->fallAgain = 0;
            wakeChunk(*next, nullptr);
            // One that lay comes to rest again: it is not a fall that breaks it up.
            next->settling = wanted == 1 && next->moving;
        }
        if (left)
        {
            break;
        }
    }
    m_fallAgain = left;
}

void Destructible::updateChunks()
{
    Node* owner = node();
    if (!owner || m_chunks.empty())
    {
        return;
    }
    const bool world = m_world && !m_worldAlive.expired();
    const Matrix4 placed = owner->worldMatrix();
    // What the falling chunks hit in the last step. What they hit of their own building is
    // not told, but it breaks them up as anything else does: a storey that drops on the one
    // under it is the fall shatterSpeed is for.
    if (world)
    {
        for (const PhysicsContact& contact : m_world->frameContacts())
        {
            if (contact.compound == 0)
            {
                continue;
            }
            for (Chunk& chunk : m_chunks)
            {
                if (chunk.body != contact.compound && (chunk.bodyBefore == 0 || chunk.bodyBefore != contact.compound))
                {
                    continue;
                }
                // Hard enough, and it breaks up: after the frame's hits are told.
                chunk.shatter =
                    chunk.shatter || (m_shatterSpeed > 0.f && chunk.moving && !chunk.settling && contact.speed >= m_shatterSpeed);
                // One that only comes to rest again where it lay, after a state was put back,
                // tells nothing of it: putting a state back tells nothing.
                if (contact.other == owner || chunk.settling)
                {
                    break;
                }
                DestructibleEvent event;
                event.type = DestructibleEventType::Impact;
                event.block = contact.part > 0 ? static_cast<int>(contact.part) - 1 : (chunk.blocks.empty() ? -1 : chunk.blocks.front());
                event.floor = event.block >= 0 && event.block < blockCount() ? m_blocks[static_cast<std::size_t>(event.block)].floor : -1;
                event.blocks = static_cast<int>(chunk.blocks.size());
                event.mass = chunk.mass;
                event.point = contact.point;
                event.by = chunk.by;
                event.other = contact.other;
                event.speed = contact.speed;
                event.impulse = contact.impulse;
                raise(event);
                break;
            }
        }
    }
    const float floorY = worldPoint({0.f, m_baseY, 0.f}).y;
    for (Chunk& chunk : m_chunks)
    {
        // The frame's contacts have been told: the body it had is nobody's name any more.
        chunk.bodyBefore = 0;
        if (!chunk.moving)
        {
            continue;
        }
        if (chunk.shatter && world && m_world->compoundAlive(chunk.body))
        {
            // Its blocks go where they are, each into its pieces, with the chunk's speed.
            vector3 linear;
            vector3 angular;
            m_world->compoundVelocity(chunk.body, linear, angular);
            for (const int index : chunk.blocks)
            {
                Scattered gone;
                gone.block = index;
                if (m_toRubble && m_fragments >= 2 && blockWorld(index, gone.world))
                {
                    gone.velocity = linear * 0.5f;
                    m_scattered.push_back(gone);
                }
            }
            layDown(chunk, true);
            continue;
        }
        if (!world || !m_world->compoundAlive(chunk.body))
        {
            chunk.body = 0;
            layDown(chunk, false);
            continue;
        }
        vector3 at;
        quaternion turned;
        m_world->compoundPose(chunk.body, at, turned);
        chunk.moved = placeOf(at, turned) * chunk.cameOff;
        // Its copies follow it. Where it is drawn is refined when the scene draws
        // (placeChunksForDraw): until then it is where this tick left it.
        chunk.drawn = chunk.moved;
        placeCopies(chunk, chunk.moved);
        if (at.y < floorY - 500.f)
        {
            // Nothing under it: it is let go.
            layDown(chunk, true);
            continue;
        }
        chunk.still = m_world->compoundSleeping(chunk.body) ? chunk.still + 1 : 0;
        if (chunk.still >= 30)
        {
            layDown(chunk, false);
        }
    }
    if (m_rubbleStale && world)
    {
        // Every heavy chunk that lies, as it lies, in one static body.
        if (m_rubble != 0)
        {
            m_world->destroyCompound(m_rubble);
            m_rubble = 0;
        }
        std::vector<CompoundPart> parts;
        for (const Chunk& chunk : m_chunks)
        {
            if (chunk.moving || chunk.small)
            {
                continue;
            }
            const Matrix4 lies = chunk.moved * placed;
            for (const int index : chunk.blocks)
            {
                const DestructibleBlock& block = m_blocks[static_cast<std::size_t>(index)];
                const MeshInstance where = meshInstanceFrom(lies * placeOf(block.position, block.rotation));
                CompoundPart part;
                part.position = where.position;
                part.rotation = where.rotation;
                part.halfExtents = {
                    std::max(block.halfExtents.x * std::fabs(where.scale.x), 0.05f), std::max(block.halfExtents.y * std::fabs(where.scale.y), 0.05f),
                    std::max(block.halfExtents.z * std::fabs(where.scale.z), 0.05f)};
                part.tag = static_cast<std::uint32_t>(index) + 1u;
                parts.push_back(part);
            }
        }
        if (!parts.empty())
        {
            CompoundDesc desc;
            desc.parts = parts.data();
            desc.partCount = static_cast<int>(parts.size());
            desc.layer = m_chunkLayer;
            desc.owner = owner;
            m_rubble = m_world->createCompound(desc);
        }
        m_rubbleStale = false;
    }
}

void Destructible::dropBody()
{
    if (m_body != 0 && m_world && !m_worldAlive.expired())
    {
        m_world->destroyCompound(m_body);
    }
    m_body = 0;
    m_world = nullptr;
    m_worldAlive.reset();
}

void Destructible::syncBody(Scene& scene, bool stepping)
{
    Node* owner = node();
    if (!owner || !m_built || !stepping || !scene.physicsEnabled())
    {
        return;
    }
    PhysicsWorld& world = scene.physics();
    const bool alive = m_body != 0 && m_world == &world && !m_worldAlive.expired() && world.compoundAlive(m_body);
    if (alive && m_bodyRevision == owner->worldRevision())
    {
        return;
    }
    dropBody();
    if (m_standing == 0)
    {
        // Nothing stands, and it has no body. Its chunks still lie and fall in this world:
        // one put as it was broken (setBrokenState) may have nothing standing from the start.
        m_world = &world;
        m_worldAlive = world.softBodyOwner();
        m_bodyRevision = owner->worldRevision();
        return;
    }
    // The node's place and turn are the body's; its size goes into the parts.
    const Matrix4& placed = owner->worldMatrix();
    const MeshInstance pose = meshInstanceFrom(placed);
    const vector3 size{std::fabs(pose.scale.x), std::fabs(pose.scale.y), std::fabs(pose.scale.z)};
    std::vector<CompoundPart> parts;
    parts.reserve(static_cast<std::size_t>(m_standing));
    for (std::size_t i = 0; i < m_blocks.size(); ++i)
    {
        const DestructibleBlock& block = m_blocks[i];
        if (!block.standing)
        {
            continue;
        }
        CompoundPart part;
        part.position = {block.position.x * size.x, block.position.y * size.y, block.position.z * size.z};
        part.rotation = block.rotation;
        // A turned block under a size that is not the same every way is taken as its own box.
        part.halfExtents = {block.halfExtents.x * size.x, block.halfExtents.y * size.y, block.halfExtents.z * size.z};
        part.tag = static_cast<std::uint32_t>(i) + 1u;
        parts.push_back(part);
    }
    CompoundDesc desc;
    desc.parts = parts.data();
    desc.partCount = static_cast<int>(parts.size());
    desc.position = pose.position;
    desc.rotation = pose.rotation;
    desc.layer = m_layer;
    desc.owner = owner;
    m_body = world.createCompound(desc);
    m_world = m_body != 0 ? &world : nullptr;
    m_worldAlive = m_body != 0 ? world.softBodyOwner() : std::weak_ptr<void>();
    m_bodyRevision = owner->worldRevision();
}

void Destructible::update(Scene& scene, float dt, bool stepping)
{
    (void)dt;
    // What happened since the last time is this frame's to read, and is told on the bus.
    m_events = std::move(m_pending);
    m_pending.clear();
    if (Node* owner = node())
    {
        for (const DestructibleEvent& event : m_events)
        {
            owner->local().publish(
                eventName(event.type),
                EventArgs()
                    .set("block", event.block)
                    .set("floor", event.floor)
                    .set("blocks", event.blocks)
                    .set("mass", event.mass)
                    .set("point", event.point)
                    .set("by", event.by)
                    .set("chunks", event.chunks)
                    .set("seconds", event.seconds)
                    .set("other", event.other)
                    .set("speed", event.speed)
                    .set("impulse", event.impulse));
        }
    }
    if (!stepping)
    {
        return;
    }
    // What this frame's events are seen and heard as: asked for here, begun by the scene
    // once it has walked its objects (runEffects).
    // No more than six begin in a frame. A blast breaks many blocks and brings one group
    // down: the group and what lands are asked for first, the blocks with what is left.
    constexpr std::size_t kBegun = 6;
    for (const bool blocks : {false, true})
    {
        for (const DestructibleEvent& event : m_events)
        {
            int kind = -1;
            switch (event.type)
            {
            case DestructibleEventType::BlockBroken:
                kind = 0;
                break;
            case DestructibleEventType::Collapse:
                kind = 1;
                break;
            case DestructibleEventType::Impact:
                kind = event.speed >= 1.5f ? 2 : -1;
                break;
            default:
                break;
            }
            if (kind >= 0 && (kind == 0) == blocks && !m_effectIds[kind].empty() && m_effectRequests.size() < kBegun)
            {
                m_effectRequests.push_back({kind, event.point});
            }
        }
    }
    if (!m_built && !m_buildFailed)
    {
        if (m_source == DestructibleSource::Cut)
        {
            buildFromCut(scene);
        }
        else
        {
            buildFromPieces(scene);
        }
    }
    // A state it was given before it was built (a scene saved while it ran, a saved game)
    // is put now, before its body is made: the body is of what stands.
    if (m_built && node() && !m_brokenPending.empty())
    {
        const std::string pending = std::move(m_brokenPending);
        m_brokenPending.clear();
        applyBroken(pending);
    }
    syncBody(scene, stepping);
    if (m_settleRestored)
    {
        // What the state left without support: condemned again, or off at once.
        m_settleRestored = false;
        settle(nullptr);
    }
    if (m_restoredLying)
    {
        // The rubble is not in a state, nor the ground its heap made: where the heap is
        // ground, a chunk the state put as it lay may have lain on it, and falls again.
        m_restoredLying = false;
        if (scene.rubbleSolid())
        {
            for (Chunk& chunk : m_chunks)
            {
                if (!chunk.moving && !chunk.blocks.empty() && chunk.fallAgain == 0)
                {
                    chunk.fallAgain = 1;
                    m_fallAgain = true;
                }
            }
        }
    }
    // The chunks a state left to fall again, once there is a world to fall in.
    wakeRestored();
    // The boxes wakeChunks was given while the node was off, once it has a world to fall in.
    if (!m_wakeLater.empty() && m_world && !m_worldAlive.expired())
    {
        std::vector<std::pair<vector3, vector3>> boxes;
        boxes.swap(m_wakeLater);
        for (const auto& box : boxes)
        {
            wakeChunks(box.first, box.second);
        }
    }
    // What was condemned comes off when its warning has run out.
    for (std::size_t i = 0; i < m_doomed.size();)
    {
        m_doomed[i].left -= dt;
        if (m_doomed[i].left > 0.f)
        {
            ++i;
            continue;
        }
        const Doomed doomed = std::move(m_doomed[i]);
        m_doomed.erase(m_doomed.begin() + static_cast<std::ptrdiff_t>(i));
        comeOff(doomed.blocks, doomed.by);
    }
    updateChunks();
    scatter(scene);
}

void Destructible::scatter(Scene& scene)
{
    if (m_scattered.empty())
    {
        return;
    }
    std::vector<Scattered> list;
    list.swap(m_scattered);
    Rubble& rubble = scene.rubble();
    const auto random = [this]() {
        m_scatterSeed ^= m_scatterSeed << 13;
        m_scatterSeed ^= m_scatterSeed >> 17;
        m_scatterSeed ^= m_scatterSeed << 5;
        return static_cast<float>(m_scatterSeed >> 8) / 16777216.f;
    };
    const std::string none;
    const std::string settingsName = "|" + m_insideMaterialId + "|" + std::to_string(m_fragments) + "|" + std::to_string(m_insideUvScale);
    for (const Scattered& gone : list)
    {
        // The shapes of the block's pieces to the scene's rubble. They are kept there under
        // a name, so that every destructible that breaks the same thing the same way has
        // the same shapes: a shape is a draw.
        Matrix4 world = gone.world;
        std::string name;
        const std::vector<std::string>* materials = &m_materialIds;
        bool allInside = false;
        vector3 half;
        int kindIndex = -1;
        if (m_cutBuilt)
        {
            // Every block of a cut mesh has pieces of its own, too many to be a draw each:
            // its rubble is the pieces of a box of the block's size, of the inside
            // material, the same for every block of that size, where the block's box is.
            const DestructibleBlock& block = m_blocks[static_cast<std::size_t>(gone.block)];
            // The box of a block is as tight as its share of the mesh, so nearly every block
            // has a size of its own. A shape is a draw and a fracture: the size is taken to
            // the nearest of a ladder of sizes a quarter apart, which the eye does not tell
            // in rubble, and the blocks of a mesh share a few shapes.
            const auto rung = [](float value) { return static_cast<int>(std::lround(std::log(std::clamp(value, 0.02f, 1000.f) / 0.02f) / std::log(1.25f))); };
            const int rungs[3] = {rung(block.halfExtents.x), rung(block.halfExtents.y), rung(block.halfExtents.z)};
            half = {0.02f * std::pow(1.25f, static_cast<float>(rungs[0])), 0.02f * std::pow(1.25f, static_cast<float>(rungs[1])),
                    0.02f * std::pow(1.25f, static_cast<float>(rungs[2]))};
            // The material is in the name: with no inside material the pieces are of the
            // destructible's own first one, which another destructible need not share.
            const std::string& drawnWith = !m_insideMaterialId.empty() ? m_insideMaterialId : (m_materialIds.empty() ? none : m_materialIds[0]);
            name = "box|" + std::to_string(rungs[0]) + "x" + std::to_string(rungs[1]) + "x" + std::to_string(rungs[2]) + "|" + drawnWith + settingsName;
            allInside = true;
            world = gone.world * placeOf(block.position, block.rotation);
        }
        else
        {
            kindIndex = static_cast<std::size_t>(gone.block) < m_kindOf.size() ? m_kindOf[static_cast<std::size_t>(gone.block)] : -1;
            if (kindIndex < 0 || kindIndex >= static_cast<int>(m_kinds.size()))
            {
                continue;
            }
            const Kind& kind = m_kinds[static_cast<std::size_t>(kindIndex)];
            materials = &kind.materialIds;
            name = "mesh|" + kind.meshId;
            for (const std::string& id : kind.materialIds)
            {
                name += "|" + id;
            }
            name += settingsName;
        }
        const std::vector<int>* shapes = rubble.sharedShapes(name);
        if (!shapes)
        {
            Fractured ofBox;
            const Fractured* pieces = nullptr;
            if (m_cutBuilt)
            {
                std::vector<Vertex> corners;
                std::vector<std::uint32_t> triangles;
                const auto face = [&](const vector3& a, const vector3& b, const vector3& c, const vector3& d) {
                    const std::uint32_t first = static_cast<std::uint32_t>(corners.size());
                    const vector3 normal = cross(b - a, c - a).normalized();
                    const vector3 along = (b - a).normalized();
                    const vector3 up = cross(normal, along);
                    for (const vector3& at : {a, b, c, d})
                    {
                        Vertex vertex;
                        vertex.position = at;
                        vertex.normal = normal;
                        vertex.tangent = along;
                        vertex.texCoord = {dot(at, along) * m_insideUvScale, dot(at, up) * m_insideUvScale};
                        corners.push_back(vertex);
                    }
                    triangles.insert(triangles.end(), {first, first + 1, first + 2, first, first + 2, first + 3});
                };
                const float x = half.x;
                const float y = half.y;
                const float z = half.z;
                face({-x, -y, z}, {x, -y, z}, {x, y, z}, {-x, y, z});
                face({x, -y, -z}, {-x, -y, -z}, {-x, y, -z}, {x, y, -z});
                face({x, -y, z}, {x, -y, -z}, {x, y, -z}, {x, y, z});
                face({-x, -y, -z}, {-x, -y, z}, {-x, y, z}, {-x, y, -z});
                face({-x, -y, -z}, {x, -y, -z}, {x, -y, z}, {-x, -y, z});
                face({-x, y, z}, {x, y, z}, {x, y, -z}, {-x, y, -z});
                FractureSource source;
                source.vertices = corners.data();
                source.vertexCount = corners.size();
                source.indices = triangles.data();
                source.indexCount = triangles.size();
                FractureSettings settings;
                settings.pieces = m_fragments;
                settings.uvScale = m_insideUvScale;
                settings.seed = 1u;
                for (const char letter : name)
                {
                    settings.seed = settings.seed * 16777619u + static_cast<std::uint8_t>(letter);
                }
                if (fracture(source, settings, ofBox))
                {
                    pieces = &ofBox;
                }
            }
            else
            {
                pieces = fractured(scene, gone.block);
            }
            std::vector<int> made;
            if (pieces && !pieces->pieces.empty())
            {
                const std::shared_ptr<Mesh> mesh = std::make_shared<Mesh>();
                mesh->setVertices(pieces->vertices);
                mesh->setIndices(pieces->indices);
                const std::string& first = materials->empty() ? none : (*materials)[0];
                for (const FracturePiece& piece : pieces->pieces)
                {
                    RubbleShape shape;
                    shape.mesh = mesh;
                    shape.ranges = piece.ranges;
                    for (std::size_t part = 0; part < piece.ranges.size(); ++part)
                    {
                        // The last run is the faces inside.
                        if (allInside || part + 1 == piece.ranges.size())
                        {
                            shape.materialIds.push_back(!m_insideMaterialId.empty() ? m_insideMaterialId : first);
                        }
                        else
                        {
                            shape.materialIds.push_back(part < materials->size() && !(*materials)[part].empty() ? (*materials)[part] : first);
                        }
                    }
                    shape.centre = piece.centre;
                    shape.halfExtents = piece.halfExtents;
                    shape.volume = piece.volume;
                    made.push_back(rubble.addShape(shape));
                }
            }
            // Kept even when nothing came of it: it is not tried again.
            rubble.shareShapes(name, std::move(made));
            shapes = rubble.sharedShapes(name);
        }
        for (std::size_t p = 0; shapes && p < shapes->size(); ++p)
        {
            const RubbleShape* form = rubble.shape((*shapes)[p]);
            if (!form)
            {
                continue;
            }
            const vector3 middle = transformed(world, form->centre);
            vector3 away{random() - 0.5f, random() - 0.5f, random() - 0.5f};
            if (gone.blast && (middle - gone.from).lengthSquared() > 1.0e-8f)
            {
                away = (middle - gone.from).normalized() + away * 0.6f;
            }
            away = away.lengthSquared() > 1.0e-8f ? away.normalized() : vector3{0.f, 1.f, 0.f};
            const float speed = m_rubbleSpeed * (gone.blast ? 0.5f + 0.9f * random() : 0.15f + 0.35f * random());
            const vector3 velocity = away * speed + vector3{0.f, 0.3f * speed, 0.f} + gone.velocity;
            const vector3 spin{(random() - 0.5f) * 10.f, (random() - 0.5f) * 10.f, (random() - 0.5f) * 10.f};
            rubble.spawn((*shapes)[p], world, velocity, spin);
        }
    }
}

void Destructible::placeCopies(const Chunk& chunk, const Matrix4& moved)
{
    const Node* owner = node();
    if (!owner)
    {
        return;
    }
    const Matrix4& placed = owner->worldMatrix();
    const Matrix4 inOwn = placed.inverse() * moved * placed;
    for (const int index : chunk.blocks)
    {
        const Drawn& drawn = m_drawn[static_cast<std::size_t>(index)];
        if (drawn.kind >= 0 && drawn.kind < static_cast<int>(m_kinds.size()) && drawn.copy >= 0 && m_kinds[static_cast<std::size_t>(drawn.kind)].copies)
        {
            m_kinds[static_cast<std::size_t>(drawn.kind)].copies->set(drawn.copy, meshInstanceFrom(inOwn * m_placed[static_cast<std::size_t>(index)]));
        }
    }
}

void Destructible::placeChunksForDraw()
{
    if (m_chunks.empty() || !node() || !m_world || m_worldAlive.expired())
    {
        return;
    }
    for (Chunk& chunk : m_chunks)
    {
        // One that lies is where its last tick left it, and is drawn there already.
        vector3 at;
        quaternion turned;
        if (!chunk.moving || chunk.blocks.empty() || !m_world->compoundDrawPose(chunk.body, at, turned))
        {
            continue;
        }
        // Drawn again in the same frame, it is where it was: its copies are not written again.
        const Matrix4 drawn = placeOf(at, turned) * chunk.cameOff;
        if (std::equal(std::begin(drawn.m), std::end(drawn.m), std::begin(chunk.drawn.m)))
        {
            continue;
        }
        chunk.drawn = drawn;
        placeCopies(chunk, chunk.drawn);
    }
}

void Destructible::standingTops(std::vector<RubbleFloor>& floors) const
{
    if (!node() || !m_built)
    {
        return;
    }
    for (const DestructibleBlock& block : m_blocks)
    {
        if (!block.standing)
        {
            continue;
        }
        // Its own box in the world, turned and placed as the block and the node are: its
        // middle, and half of each of its three sides.
        const quaternion turn = block.rotation.normalized();
        const vector3 middle = worldPoint(block.position);
        const vector3 sides[3] = {
            worldPoint(block.position + turn.rotate({block.halfExtents.x, 0.f, 0.f})) - middle,
            worldPoint(block.position + turn.rotate({0.f, block.halfExtents.y, 0.f})) - middle,
            worldPoint(block.position + turn.rotate({0.f, 0.f, block.halfExtents.z})) - middle};
        // The side that stands: its top face is the floor, the other two its sides on the
        // ground. One that leans has no face that holds a piece as level ground does.
        int up = 0;
        float steepest = -1.f;
        for (int i = 0; i < 3; ++i)
        {
            const float length = sides[i].length();
            const float share = length > 1.0e-6f ? std::fabs(sides[i].y) / length : 0.f;
            if (share > steepest)
            {
                steepest = share;
                up = i;
            }
        }
        // The cosine of ten degrees.
        if (!(steepest >= 0.9848f))
        {
            continue;
        }
        const vector3& a = sides[(up + 1) % 3];
        const vector3& b = sides[(up + 2) % 3];
        // Under the face that is its top: in a block that leans a little, that is not over
        // its middle.
        const float toTop = sides[up].y >= 0.f ? 1.f : -1.f;
        RubbleFloor floor;
        floor.x = middle.x + toTop * sides[up].x;
        floor.z = middle.z + toTop * sides[up].z;
        floor.ax = a.x;
        floor.az = a.z;
        floor.bx = b.x;
        floor.bz = b.z;
        floor.top = middle.y + std::fabs(sides[up].y);
        floors.push_back(floor);
    }
}

bool Destructible::tookPiece(const Node& node) const
{
    return m_taken.find(&node) != m_taken.end();
}

std::string Destructible::brokenState() const
{
    if (!m_built || !m_brokenPending.empty())
    {
        // Not built yet, and in the editor never, or built and not updated since: what it
        // was given is still to be put.
        return m_brokenPending;
    }
    nlohmann::json gone = nlohmann::json::array();
    nlohmann::json health = nlohmann::json::array();
    for (std::size_t i = 0; i < m_blocks.size(); ++i)
    {
        if (m_state[i] == kGone)
        {
            gone.push_back(static_cast<int>(i));
            continue;
        }
        // What it has left, when that is not what it was built with. A text holds no
        // number without end: a block that cannot be broken has all of it left.
        const float left = m_blocks[i].health;
        const float whole = i < m_builtHealth.size() ? m_builtHealth[i] : m_blockHealth;
        if (std::isfinite(left) && (!std::isfinite(whole) || std::fabs(left - whole) > 1.0e-4f * std::max(whole, 1.f)))
        {
            health.push_back(static_cast<int>(i));
            health.push_back(left);
        }
    }
    nlohmann::json chunks = nlohmann::json::array();
    for (const Chunk& chunk : m_chunks)
    {
        if (chunk.blocks.empty())
        {
            continue;
        }
        if (!std::all_of(std::begin(chunk.moved.m), std::end(chunk.moved.m), [](float value) { return std::isfinite(value); }))
        {
            // A chunk the physics has lost is nowhere a text can say: its blocks are gone.
            for (const int index : chunk.blocks)
            {
                gone.push_back(index);
            }
            continue;
        }
        nlohmann::json came = nlohmann::json::object();
        came["blocks"] = chunk.blocks;
        nlohmann::json at = nlohmann::json::array();
        for (const float value : chunk.moved.m)
        {
            at.push_back(value);
        }
        came["at"] = std::move(at);
        // One a state left to fall again, and that still waits for its turn, falls too. One
        // that only comes to rest again where it lay does not: read back as falling, its
        // way down would be a fall, which may break it up.
        if ((chunk.moving && !chunk.settling) || chunk.fallAgain == 2)
        {
            came["falling"] = true;
        }
        chunks.push_back(std::move(came));
    }
    if (gone.empty() && health.empty() && chunks.empty())
    {
        return std::string();
    }
    nlohmann::json state = nlohmann::json::object();
    state["blocks"] = blockCount();
    if (!gone.empty())
    {
        state["gone"] = std::move(gone);
    }
    if (!health.empty())
    {
        state["health"] = std::move(health);
    }
    if (!chunks.empty())
    {
        state["chunks"] = std::move(chunks);
    }
    return state.dump();
}

bool Destructible::setBrokenState(const std::string& state)
{
    if (state.empty())
    {
        m_brokenPending.clear();
        return true;
    }
    const nlohmann::json parsed = nlohmann::json::parse(state, nullptr, false);
    if (!parsed.is_object() || !parsed.contains("blocks") || !parsed["blocks"].is_number_integer())
    {
        logError("Destructible '%s': what it was given is not a state of what has broken", node() ? node()->name().c_str() : "");
        return false;
    }
    if (!m_built || !node())
    {
        // Put by the first update it has as a built destructible on a node.
        m_brokenPending = state;
        return true;
    }
    m_brokenPending.clear();
    return applyBroken(state);
}

bool Destructible::applyBroken(const std::string& text)
{
    const Node* owner = node();
    const char* name = owner ? owner->name().c_str() : "";
    const nlohmann::json state = nlohmann::json::parse(text, nullptr, false);
    const int count = blockCount();
    if (!owner || !state.is_object() || !state.contains("blocks") || !state["blocks"].is_number_integer())
    {
        logError("Destructible '%s': what it was given is not a state of what has broken", name);
        return false;
    }
    if (state["blocks"].get<long long>() != count)
    {
        logError(
            "Destructible '%s': the state it was given is of a building of %lld blocks, and this one has %d: it is left as it is", name,
            state["blocks"].get<long long>(), count);
        return false;
    }
    if (m_standing != count || !m_chunks.empty() || !m_doomed.empty())
    {
        logError("Destructible '%s': a state is put on a building that stands whole, and something of this one has broken already", name);
        return false;
    }
    // All of it is read before anything is changed: each block named once at most.
    struct Came
    {
        std::vector<int> blocks;
        Matrix4 moved = Matrix4::identity();
        bool falling = false;
    };
    std::vector<int> gone;
    std::vector<std::pair<int, float>> healths;
    std::vector<Came> came;
    std::vector<bool> named(static_cast<std::size_t>(count), false);
    bool sound = true;
    const auto blockOf = [&](const nlohmann::json& value, int& index) {
        if (!value.is_number_integer())
        {
            return false;
        }
        const long long at = value.get<long long>();
        if (at < 0 || at >= count)
        {
            return false;
        }
        index = static_cast<int>(at);
        return true;
    };
    const auto leaves = [&](const nlohmann::json& value, int& index) {
        if (!blockOf(value, index) || named[static_cast<std::size_t>(index)])
        {
            return false;
        }
        named[static_cast<std::size_t>(index)] = true;
        return true;
    };
    if (state.contains("gone"))
    {
        sound = sound && state["gone"].is_array();
        for (std::size_t i = 0; sound && i < state["gone"].size(); ++i)
        {
            int index = 0;
            sound = leaves(state["gone"][i], index);
            gone.push_back(index);
        }
    }
    if (sound && state.contains("chunks"))
    {
        sound = state["chunks"].is_array();
        for (std::size_t c = 0; sound && c < state["chunks"].size(); ++c)
        {
            const nlohmann::json& entry = state["chunks"][c];
            sound = entry.is_object() && entry.contains("blocks") && entry["blocks"].is_array() && !entry["blocks"].empty() &&
                    entry.contains("at") && entry["at"].is_array() && entry["at"].size() == 16;
            Came one;
            for (std::size_t i = 0; sound && i < entry["blocks"].size(); ++i)
            {
                int index = 0;
                sound = leaves(entry["blocks"][i], index);
                one.blocks.push_back(index);
            }
            for (std::size_t i = 0; sound && i < 16; ++i)
            {
                sound = entry["at"][i].is_number() && std::isfinite(entry["at"][i].get<double>());
                one.moved.m[i] = sound ? entry["at"][i].get<float>() : 0.f;
            }
            one.falling = sound && entry.contains("falling") && entry["falling"].is_boolean() && entry["falling"].get<bool>();
            came.push_back(std::move(one));
        }
    }
    if (sound && state.contains("health"))
    {
        const nlohmann::json& list = state["health"];
        sound = list.is_array() && list.size() % 2 == 0;
        for (std::size_t i = 0; sound && i + 1 < list.size(); i += 2)
        {
            int index = 0;
            if (blockOf(list[i], index) && list[i + 1].is_null())
            {
                // A number a text could not hold: the block is left with what it was built with.
                continue;
            }
            sound = blockOf(list[i], index) && list[i + 1].is_number() && std::isfinite(list[i + 1].get<double>()) && list[i + 1].get<float>() > 0.f;
            healths.emplace_back(index, sound ? list[i + 1].get<float>() : 0.f);
        }
    }
    if (!sound)
    {
        logError("Destructible '%s': the state it was given cannot be read, and it is left as it is", name);
        return false;
    }

    m_restoring = true;
    for (const auto& left : healths)
    {
        m_blocks[static_cast<std::size_t>(left.first)].health = left.second;
    }
    for (const int index : gone)
    {
        removeBlock(index);
    }
    const Matrix4 placed = owner->worldMatrix();
    const MeshInstance pose = meshInstanceFrom(placed);
    for (const Came& one : came)
    {
        // As comeOff makes a chunk, with no body: it lies where it was.
        Chunk chunk;
        vector3 centre;
        for (const int index : one.blocks)
        {
            const DestructibleBlock& block = m_blocks[static_cast<std::size_t>(index)];
            chunk.blocks.push_back(index);
            chunk.mass += block.mass;
            centre = centre + block.position;
        }
        centre = centre * (1.f / static_cast<float>(one.blocks.size()));
        chunk.centre = centre;
        chunk.small = m_smallChunkMass > 0.f && chunk.mass < m_smallChunkMass;
        chunk.cameOff = placeOf(transformed(placed, centre), pose.rotation).inverse();
        chunk.moved = one.moved;
        chunk.drawn = one.moved;
        for (const int index : one.blocks)
        {
            removeBlock(index, true);
        }
        m_rubbleStale = m_rubbleStale || !chunk.small;
        placeCopies(chunk, chunk.moved);
        if (one.falling)
        {
            // It falls again once there is a world to fall in, and room for one more to
            // fall: itself, and not whatever lies beside it.
            chunk.fallAgain = 2;
            m_fallAgain = true;
        }
        m_chunks.push_back(std::move(chunk));
    }
    m_restoring = false;
    m_restoredLying = !m_chunks.empty();
    m_cutStale = m_cutBuilt;
    // The storeys that fell and the end of the building were told when they happened.
    for (std::size_t floor = 0; floor < m_floorFell.size(); ++floor)
    {
        m_floorFell[floor] = m_floorStanding[floor] * 2 <= m_floorBlocks[floor];
    }
    m_destroyed = m_mass > 0.f && m_standingMass <= m_destroyedShare * m_mass;
    solveSupport();
    // What stood condemned when the state was taken is seen to by the next update.
    m_settleRestored = true;
    return true;
}

MeshInstances* Destructible::drawKind(int index)
{
    return index >= 0 && index < static_cast<int>(m_kinds.size()) ? m_kinds[static_cast<std::size_t>(index)].copies.get() : nullptr;
}

void Destructible::releaseGpu()
{
    for (Kind& kind : m_kinds)
    {
        if (kind.copies)
        {
            kind.copies->releaseGpu();
        }
    }
}

void Destructible::onDetached()
{
    // The effects it has out go back to their pools: nothing else would give them back, and
    // a pool with a limit would run dry. A node kept after its scene is gone has no pool to
    // give them back to.
    if (m_effectScene && !m_effectSceneAlive.expired())
    {
        for (const LiveEffect& effect : m_effects)
        {
            if (m_effectScene->isLive(effect.node, effect.generation))
            {
                m_effectScene->release(effect.node);
            }
        }
    }
    m_effects.clear();
    m_effectRequests.clear();
    m_effectScene = nullptr;
    m_effectSceneAlive.reset();
    releaseGpu();
    dropChunks();
    dropBody();
}

} // namespace mh
