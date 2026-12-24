#include "MostlyHarmless/Destructible.h"

#include "MostlyHarmless/EventBus.h"
#include "MostlyHarmless/GameObject.h"
#include "MostlyHarmless/Log.h"
#include "MostlyHarmless/Mesh.h"
#include "MostlyHarmless/MeshInstances.h"
#include "MostlyHarmless/Node.h"
#include "MostlyHarmless/PhysicsWorld.h"
#include "MostlyHarmless/Scene.h"

#include <algorithm>
#include <cmath>
#include <deque>
#include <limits>
#include <unordered_map>

namespace mh
{

namespace
{

constexpr int kNoWay = std::numeric_limits<int>::max();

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
    default:
        return "destroyed";
    }
}

} // namespace

Destructible::Destructible()
    : NodeObject(NodeObjectKind::Destructible)
{
}

Destructible::~Destructible()
{
    dropBody();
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
    dropBody();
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
    m_buildFailed = false;
    m_destroyed = false;
    m_edgeStart.assign(count + 1, 0);
    m_edges.clear();
    m_span.assign(count, 0);
    m_standing = static_cast<int>(count);
    m_mass = 0.f;
    m_floors = 0;
    m_baseY = 0.f;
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
    for (std::size_t i = 0; i < count; ++i)
    {
        if (m_blocks[i].standing && m_blocks[i].anchor)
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
            if (!m_blocks[static_cast<std::size_t>(edge.other)].standing)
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
        if (!m_blocks[i].standing)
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

void Destructible::removeBlock(int index)
{
    DestructibleBlock& block = m_blocks[static_cast<std::size_t>(index)];
    if (!block.standing)
    {
        return;
    }
    block.standing = false;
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
    m_cutStale = m_cutBuilt;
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
                return m_blocks[i].standing && (m_span[i] == kNoWay || (m_maxSpan > 0 && m_span[i] > m_limit[i]));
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
            DestructibleEvent event;
            event.type = DestructibleEventType::Collapse;
            event.blocks = static_cast<int>(group.size());
            event.floor = m_floors;
            event.by = by;
            vector3 middle;
            for (const int index : group)
            {
                const DestructibleBlock& block = m_blocks[static_cast<std::size_t>(index)];
                event.mass += block.mass;
                event.floor = std::min(event.floor, block.floor);
                middle = middle + block.position;
            }
            event.point = worldPoint(middle * (1.f / static_cast<float>(group.size())));
            event.block = group.front();
            for (const int index : group)
            {
                removeBlock(index);
            }
            raise(event);
            fell = true;
        }
        if (!fell)
        {
            break;
        }
    }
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
    if ((local - m_middle).length() > m_reach + reach + 1.0e-3f)
    {
        return 0;
    }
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
    return static_cast<int>(broken.size());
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
    for (Node* piece : taken)
    {
        piece->setActive(false);
    }
    m_blocks = std::move(blocks);
    m_drawn = std::move(drawn);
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
            for (int axis = 0; axis < 3; ++axis)
            {
                const float a = along(vertices[corner[0]].position, axis);
                const float b = along(vertices[corner[1]].position, axis);
                const float c = along(vertices[corner[2]].position, axis);
                low[axis] = cellOf(std::min(a, std::min(b, c)), axis);
                high[axis] = cellOf(std::max(a, std::max(b, c)), axis);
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
        DestructibleBlock block;
        block.position = (low + high) * 0.5f;
        block.halfExtents = (high - low) * 0.5f;
        blocks.push_back(block);
    }
    m_cutMesh.clear();
    m_cutMesh.setVertices(std::move(all));
    m_cutRanges.assign(parts.size(), CutRange{});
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
        // The triangles of the blocks that stand, part after part.
        std::vector<std::uint32_t> indices;
        for (std::size_t p = 0; p < m_cutRanges.size(); ++p)
        {
            m_cutRanges[p].offset = static_cast<std::uint32_t>(indices.size());
            for (std::size_t b = 0; b < m_cutIndices.size() && b < m_blocks.size(); ++b)
            {
                if (m_blocks[b].standing && p < m_cutIndices[b].size())
                {
                    indices.insert(indices.end(), m_cutIndices[b][p].begin(), m_cutIndices[b][p].end());
                }
            }
            m_cutRanges[p].count = static_cast<std::uint32_t>(indices.size()) - m_cutRanges[p].offset;
        }
        m_cutMesh.setIndices(std::move(indices));
        m_cutStale = false;
    }
    return &m_cutMesh;
}

bool Destructible::cutPart(int index, std::uint32_t& indexOffset, std::uint32_t& indexCount) const
{
    if (index < 0 || index >= static_cast<int>(m_cutRanges.size()))
    {
        return false;
    }
    indexOffset = m_cutRanges[static_cast<std::size_t>(index)].offset;
    indexCount = m_cutRanges[static_cast<std::size_t>(index)].count;
    return indexCount > 0;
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
                EventArgs().set("block", event.block).set("floor", event.floor).set("blocks", event.blocks).set("mass", event.mass).set("point", event.point).set("by", event.by));
        }
    }
    if (!stepping)
    {
        return;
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
    syncBody(scene, stepping);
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
    releaseGpu();
    dropBody();
}

} // namespace mh
