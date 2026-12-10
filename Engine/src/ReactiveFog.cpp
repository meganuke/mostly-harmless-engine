#include "MostlyHarmless/ReactiveFog.h"

#include "MostlyHarmless/CharacterController.h"
#include "MostlyHarmless/Collider.h"
#include "MostlyHarmless/Node.h"
#include "MostlyHarmless/PhysicsWorld.h"
#include "MostlyHarmless/RenderSystem.h"

#include <algorithm>
#include <atomic>
#include <cmath>

namespace mh
{

namespace
{

// The simulation runs at a fixed rate so the look does not depend on the frame rate.
constexpr float kStepDt = 1.f / 30.f;
constexpr int kMaxStepsPerUpdate = 3;
// Pushers not seen for this many updates are forgotten.
constexpr std::uint64_t kPusherForgetTicks = 30;

std::atomic<std::uint64_t> g_nextFogId{1};

vector3 transformPoint(const Matrix4& m, const vector3& p)
{
    return {
        m.m[0] * p.x + m.m[4] * p.y + m.m[8] * p.z + m.m[12],
        m.m[1] * p.x + m.m[5] * p.y + m.m[9] * p.z + m.m[13],
        m.m[2] * p.x + m.m[6] * p.y + m.m[10] * p.z + m.m[14]};
}

vector3 transformVector(const Matrix4& m, const vector3& v)
{
    return {
        m.m[0] * v.x + m.m[4] * v.y + m.m[8] * v.z,
        m.m[1] * v.x + m.m[5] * v.y + m.m[9] * v.z,
        m.m[2] * v.x + m.m[6] * v.y + m.m[10] * v.z};
}

float columnLength(const Matrix4& m, int column)
{
    const float x = m.m[column * 4 + 0];
    const float y = m.m[column * 4 + 1];
    const float z = m.m[column * 4 + 2];
    return std::sqrt(x * x + y * y + z * z);
}

bool sameMatrix(const Matrix4& a, const Matrix4& b)
{
    for (int i = 0; i < 16; ++i)
    {
        if (std::fabs(a.m[i] - b.m[i]) > 1.0e-5f)
        {
            return false;
        }
    }
    return true;
}

// A mover: something that pushes fog instead of being ground under it.
bool moverShape(const Node& node, float& radius, float& halfHeight, vector3& centerOffset)
{
    for (const auto& object : node.objects())
    {
        if (!object)
        {
            continue;
        }
        if (const CharacterController* character = object->asCharacterController())
        {
            radius = character->radius();
            halfHeight = std::max(character->height() * 0.5f, character->radius());
            centerOffset = {};
            return true;
        }
        if (const Collider* collider = object->asCollider())
        {
            if (collider->isTrigger() || collider->motionType() == MotionType::Static)
            {
                continue;
            }
            centerOffset = collider->center();
            switch (collider->shape())
            {
            case ColliderShape::Sphere:
                radius = collider->radius();
                halfHeight = collider->radius();
                break;
            case ColliderShape::Capsule:
                radius = collider->radius();
                halfHeight = std::max(collider->height() * 0.5f, collider->radius());
                break;
            default:
                radius = std::max(collider->halfExtents().x, collider->halfExtents().z);
                halfHeight = collider->halfExtents().y;
                break;
            }
            return true;
        }
    }
    return false;
}

} // namespace

ReactiveFog::ReactiveFog()
    : NodeObject(NodeObjectKind::ReactiveFog)
    , m_id(g_nextFogId.fetch_add(1))
{
}

void ReactiveFog::setExtents(const vector3& extents)
{
    const vector3 clamped{std::max(0.05f, extents.x), std::max(0.05f, extents.y), std::max(0.05f, extents.z)};
    if (clamped.x != m_extents.x || clamped.y != m_extents.y || clamped.z != m_extents.z)
    {
        m_extents = clamped;
        m_gridDirty = true;
    }
}

void ReactiveFog::setFogHeight(float height)
{
    height = std::max(0.01f, height);
    if (height != m_fogHeight)
    {
        m_fogHeight = height;
        // The obstacle test compares props against the fog top.
        m_groundDirty = true;
    }
}

void ReactiveFog::setResolution(int cells)
{
    cells = std::clamp(cells, 16, 256);
    if (cells != m_resolution)
    {
        m_resolution = cells;
        m_gridDirty = true;
    }
}

void ReactiveFog::setLayerCount(int layers)
{
    m_layerCount = std::clamp(layers, 4, 64);
}

void ReactiveFog::setDensity(float density)
{
    m_density = std::clamp(density, 0.f, 4.f);
}

void ReactiveFog::setRefillRate(float rate)
{
    m_refillRate = std::max(0.f, rate);
}

void ReactiveFog::setPushStrength(float strength)
{
    m_pushStrength = std::max(0.f, strength);
}

void ReactiveFog::setSwirl(float swirl)
{
    m_swirl = std::max(0.f, swirl);
}

void ReactiveFog::setDamping(float damping)
{
    m_damping = std::max(0.f, damping);
}

void ReactiveFog::setNoiseScale(float scale)
{
    m_noiseScale = std::max(0.f, scale);
}

void ReactiveFog::setNoiseSpeed(float speed)
{
    m_noiseSpeed = speed;
}

void ReactiveFog::setEdgeFade(float distance)
{
    m_edgeFade = std::max(0.f, distance);
}

float ReactiveFog::cellSize() const
{
    // Square cells: the longer side gets `resolution` cells.
    return 2.f * std::max(m_extents.x, m_extents.z) / static_cast<float>(m_resolution);
}

void ReactiveFog::rebuildGrid()
{
    const float size = cellSize();
    const int width = std::max(2, static_cast<int>(std::lround(2.f * m_extents.x / size)));
    const int height = std::max(2, static_cast<int>(std::lround(2.f * m_extents.z / size)));
    m_fluid.resize(width, height);
    m_floor.assign(static_cast<std::size_t>(width) * static_cast<std::size_t>(height), -m_extents.y);
    m_fluid.reset(1.f);
    m_gridDirty = false;
    m_groundDirty = true;
    m_emptyBakes = 0;
    m_pushers.clear();
    packTexels();
}

bool ReactiveFog::localToCell(const vector3& local, float& cx, float& cz) const
{
    const int width = m_fluid.width();
    const int height = m_fluid.height();
    if (width == 0)
    {
        return false;
    }
    cx = (local.x + m_extents.x) / (2.f * m_extents.x) * static_cast<float>(width);
    cz = (local.z + m_extents.z) / (2.f * m_extents.z) * static_cast<float>(height);
    return true;
}

float ReactiveFog::floorHeight(int x, int z) const
{
    const int width = m_fluid.width();
    if (x < 0 || z < 0 || x >= width || z >= m_fluid.height() || m_floor.empty())
    {
        return -m_extents.y;
    }
    return m_floor[static_cast<std::size_t>(z) * static_cast<std::size_t>(width) + static_cast<std::size_t>(x)];
}

void ReactiveFog::bakeGround(const Matrix4& nodeWorld, PhysicsWorld& physics)
{
    const int width = m_fluid.width();
    const int height = m_fluid.height();
    const std::size_t cells = static_cast<std::size_t>(width) * static_cast<std::size_t>(height);
    const Matrix4 toLocal = nodeWorld.inverse();
    vector3 down = transformVector(nodeWorld, {0.f, -1.f, 0.f});
    const float downLength = down.length();
    if (downLength < 1.0e-6f)
    {
        return;
    }
    down = down * (1.f / downLength);
    const float maxDistance = 2.f * m_extents.y * downLength;

    // Raw ground: the first static surface below each cell centre. Movers (characters,
    // dynamic bodies) are skipped by casting again from just under them.
    std::vector<float> ground(cells, -m_extents.y);
    int hits = 0;
    for (int z = 0; z < height; ++z)
    {
        for (int x = 0; x < width; ++x)
        {
            const vector3 local{
                (static_cast<float>(x) + 0.5f) / static_cast<float>(width) * 2.f * m_extents.x - m_extents.x,
                m_extents.y,
                (static_cast<float>(z) + 0.5f) / static_cast<float>(height) * 2.f * m_extents.z - m_extents.z};
            vector3 origin = transformPoint(nodeWorld, local);
            float remaining = maxDistance;
            for (int attempt = 0; attempt < 4 && remaining > 0.f; ++attempt)
            {
                PhysicsHit hit;
                if (!physics.raycast(origin, down, remaining, hit, kLayerAll, nullptr, true) || !hit.hit)
                {
                    break;
                }
                float r = 0.f;
                float h = 0.f;
                vector3 offset;
                if (hit.node && moverShape(*hit.node, r, h, offset))
                {
                    const float skip = 0.05f;
                    remaining -= hit.t + skip;
                    origin = hit.point + down * skip;
                    continue;
                }
                const float groundY = transformPoint(toLocal, hit.point).y;
                ground[static_cast<std::size_t>(z) * width + x] = std::clamp(groundY, -m_extents.y, m_extents.y);
                ++hits;
                break;
            }
        }
    }

    // Obstacles are props, not slopes: a cell is solid when its ground stands more than the fog
    // height above the lowest ground within half a metre (an abrupt step). A slope rises too
    // gently over that distance, so the fog keeps following the terrain.
    const float size = cellSize();
    const int stepRadius = std::clamp(static_cast<int>(std::lround(0.5f / size)), 1, 8);
    auto minPass = [&](const std::vector<float>& in, std::vector<float>& out, bool alongX) {
        for (int z = 0; z < height; ++z)
        {
            for (int x = 0; x < width; ++x)
            {
                float value = 1.0e30f;
                for (int k = -stepRadius; k <= stepRadius; ++k)
                {
                    const int sx = alongX ? std::clamp(x + k, 0, width - 1) : x;
                    const int sz = alongX ? z : std::clamp(z + k, 0, height - 1);
                    value = std::min(value, in[static_cast<std::size_t>(sz) * width + sx]);
                }
                out[static_cast<std::size_t>(z) * width + x] = value;
            }
        }
    };
    std::vector<float> scratch(cells);
    std::vector<float> lowest(cells);
    minPass(ground, scratch, true);
    minPass(scratch, lowest, false);
    std::vector<std::uint8_t> solid(cells, 0);
    for (std::size_t i = 0; i < cells; ++i)
    {
        solid[i] = ground[i] - lowest[i] > m_fogHeight ? 1 : 0;
    }

    // The floor the layers sit on: the ground softened over about 0.3 m, from open cells only,
    // so the fog does not climb up the sides of props.
    const int blurRadius = std::clamp(static_cast<int>(std::lround(0.3f / size)), 1, 6);
    std::vector<float> weight(cells);
    auto blurPass = [&](const std::vector<float>& in, const std::vector<float>& inWeight, std::vector<float>& out,
                        std::vector<float>& outWeight, bool alongX) {
        for (int z = 0; z < height; ++z)
        {
            for (int x = 0; x < width; ++x)
            {
                float sum = 0.f;
                float total = 0.f;
                for (int k = -blurRadius; k <= blurRadius; ++k)
                {
                    const int sx = alongX ? std::clamp(x + k, 0, width - 1) : x;
                    const int sz = alongX ? z : std::clamp(z + k, 0, height - 1);
                    const std::size_t j = static_cast<std::size_t>(sz) * width + sx;
                    sum += in[j] * inWeight[j];
                    total += inWeight[j];
                }
                const std::size_t i = static_cast<std::size_t>(z) * width + x;
                out[i] = total > 1.0e-6f ? sum / total : in[i];
                outWeight[i] = total > 1.0e-6f ? 1.f : 0.f;
            }
        }
    };
    std::vector<float> openWeight(cells);
    for (std::size_t i = 0; i < cells; ++i)
    {
        openWeight[i] = solid[i] ? 0.f : 1.f;
    }
    std::vector<float> floor(cells);
    blurPass(ground, openWeight, scratch, weight, true);
    blurPass(scratch, weight, floor, openWeight, false);

    m_floor = floor;
    for (int z = 0; z < height; ++z)
    {
        for (int x = 0; x < width; ++x)
        {
            m_fluid.setSolid(x, z, solid[static_cast<std::size_t>(z) * width + x] != 0);
        }
    }
    m_bakedWorld = nodeWorld;
    // Nothing hit: the colliders may not be bound yet (the scene updates effects before the
    // first physics step). Try again for a while before accepting an empty box.
    constexpr int kEmptyBakeRetries = 60;
    m_groundDirty = hits == 0 && ++m_emptyBakes < kEmptyBakeRetries;
    if (hits > 0)
    {
        m_emptyBakes = 0;
    }
}

void ReactiveFog::pushFromMovers(const Matrix4& nodeWorld, PhysicsWorld& physics, float dt)
{
    const vector3 center = transformPoint(nodeWorld, {0.f, 0.f, 0.f});
    const vector3 corner = transformVector(nodeWorld, m_extents);
    std::vector<Node*> nodes;
    // Bounds of moving bodies only: a narrow-phase overlap over the whole box tested every
    // terrain and level-mesh triangle in reach, each frame.
    physics.overlapMovers(center, corner.length() + 1.f, nodes);
    const Matrix4 toLocal = nodeWorld.inverse();
    const float localScale = std::max(1.0e-4f, columnLength(nodeWorld, 0));
    const float size = cellSize();
    for (Node* node : nodes)
    {
        if (!node)
        {
            continue;
        }
        float radius = 0.f;
        float halfHeight = 0.f;
        vector3 offset;
        if (!moverShape(*node, radius, halfHeight, offset))
        {
            continue;
        }
        const Matrix4& world = node->worldMatrix();
        const vector3 local = transformPoint(toLocal, transformPoint(world, offset));
        Pusher& state = m_pushers[node];
        const bool known = state.seenTick != 0 && state.generation == node->generation();
        const vector3 previous = known ? state.localPosition : local;
        state.generation = node->generation();
        state.localPosition = local;
        state.seenTick = m_tick;

        float cx = 0.f;
        float cz = 0.f;
        if (!localToCell(local, cx, cz) || cx < -2.f || cz < -2.f ||
            cx > static_cast<float>(m_fluid.width()) + 2.f || cz > static_cast<float>(m_fluid.height()) + 2.f)
        {
            continue;
        }
        // Only what is down in the fog stirs it.
        const int ix = std::clamp(static_cast<int>(cx), 0, m_fluid.width() - 1);
        const int iz = std::clamp(static_cast<int>(cz), 0, m_fluid.height() - 1);
        const float floorY = floorHeight(ix, iz);
        const float localHalf = halfHeight / localScale;
        if (local.y - localHalf > floorY + m_fogHeight || local.y + localHalf < floorY - 0.25f)
        {
            continue;
        }
        const vector3 velocity = dt > 0.f ? (local - previous) * (1.f / dt) : vector3{};
        const float speed = std::sqrt(velocity.x * velocity.x + velocity.z * velocity.z);
        const float radiusCells = std::max(0.75f, (radius / localScale) / size * 1.6f);
        (void)speed;
        const float vx = velocity.x / size;
        const float vz = velocity.z / size;
        // A light pull: the mover nudges the fog and passes through it. A strong one would drive a
        // current along its path that carries fog back into the trail within a second.
        const float pull = std::clamp(0.08f * m_pushStrength, 0.f, 1.f);
        // Sweep the path since the last update so fast movers leave a continuous wake.
        float pcx = cx;
        float pcz = cz;
        localToCell(previous, pcx, pcz);
        const float pathCells = std::sqrt((cx - pcx) * (cx - pcx) + (cz - pcz) * (cz - pcz));
        const int samples = std::clamp(static_cast<int>(std::ceil(pathCells / (radiusCells * 0.5f))), 1, 16);
        // Clearing follows the distance travelled, not the time spent: every cell the body crosses
        // ends up nearly clean whatever its speed (about 7% left on its path at push strength 1).
        // Standing still keeps a small clearing open. Both are independent of the update rate.
        constexpr float kClearPerRadius = 1.5f;
        constexpr float kClearStanding = 1.5f;
        const float stepRadii = pathCells / static_cast<float>(samples) / radiusCells;
        const float exposure =
            (kClearPerRadius * stepRadii + kClearStanding * dt / static_cast<float>(samples)) * m_pushStrength;
        const float clear = 1.f - std::exp(-exposure);
        const float dirX = pathCells > 1.0e-4f ? (cx - pcx) / pathCells : 0.f;
        const float dirZ = pathCells > 1.0e-4f ? (cz - pcz) / pathCells : 0.f;
        for (int s = 1; s <= samples; ++s)
        {
            const float t = static_cast<float>(s) / static_cast<float>(samples);
            const float sx = pcx + (cx - pcx) * t;
            const float sz = pcz + (cz - pcz) * t;
            m_fluid.drag(sx, sz, radiusCells, vx, vz, pull, 0.f);
            // The fog is pushed to the edges of the trail and ahead, so it piles up there.
            m_fluid.pushAside(sx, sz, radiusCells, dirX, dirZ, clear);
        }
        // A wake of eddies coming off alternate sides (a vortex street), one every two radii.
        // They spin in place, so they stir the fog without a current that refills the trail;
        // the swirl setting keeps them turning.
        state.shedDistance += pathCells;
        const float spacing = radiusCells * 2.f;
        constexpr float kEddySpin = 0.7f;
        // A teleport is not a wake: at most a few eddies per update, at a sane speed.
        const float speedCells = std::min(std::sqrt(vx * vx + vz * vz), 12.f / size);
        state.shedDistance = std::min(state.shedDistance, spacing * 4.f);
        while (state.shedDistance >= spacing && speedCells > 0.f)
        {
            state.shedDistance -= spacing;
            // Left of the path (-dirZ, dirX) spins positive, right negative: the flow between
            // them follows the body, as in a real wake.
            const float side = state.shedSide;
            state.shedSide = -side;
            // Out at the fog piled along the edge, not over the trail: stirring there makes the
            // disturbance visible without mixing fog back into the trail.
            const float ex = cx - dirX * radiusCells * 0.6f + -dirZ * radiusCells * 1.9f * side;
            const float ez = cz - dirZ * radiusCells * 0.6f + dirX * radiusCells * 1.9f * side;
            m_fluid.vortex(ex, ez, radiusCells * 0.8f, side * speedCells * kEddySpin * m_pushStrength);
        }
    }
    for (auto it = m_pushers.begin(); it != m_pushers.end();)
    {
        if (m_tick - it->second.seenTick > kPusherForgetTicks)
        {
            it = m_pushers.erase(it);
        }
        else
        {
            ++it;
        }
    }
}

void ReactiveFog::stir(const vector3& position, float radius, const vector3& velocity, float clear)
{
    const Node* owner = node();
    if (!owner || m_fluid.width() == 0)
    {
        return;
    }
    const Matrix4& world = owner->worldMatrix();
    const Matrix4 toLocal = world.inverse();
    const vector3 local = transformPoint(toLocal, position);
    const vector3 localVelocity = transformVector(toLocal, velocity);
    const float localRadius = radius / std::max(1.0e-4f, columnLength(world, 0));
    float cx = 0.f;
    float cz = 0.f;
    if (!localToCell(local, cx, cz))
    {
        return;
    }
    const float size = cellSize();
    m_fluid.splat(cx, cz, std::max(0.5f, localRadius / size), localVelocity.x / size, localVelocity.z / size, clear);
}

void ReactiveFog::resetFog()
{
    m_fluid.reset(1.f);
    packTexels();
}

void ReactiveFog::prepare(const Matrix4& nodeWorld, PhysicsWorld* physics)
{
    if (m_gridDirty)
    {
        rebuildGrid();
    }
    if (physics && !m_groundDirty && !sameMatrix(nodeWorld, m_bakedWorld))
    {
        m_groundDirty = true;
    }
    if (physics && m_groundDirty)
    {
        bakeGround(nodeWorld, *physics);
        m_fluid.reset(1.f);
        packTexels();
    }
}

void ReactiveFog::update(float dt, const Matrix4& nodeWorld, PhysicsWorld* physics)
{
    prepare(nodeWorld, physics);
    if (!(dt > 0.f))
    {
        return;
    }
    ++m_tick;
    m_time += dt;
    if (physics && m_autoPushers)
    {
        pushFromMovers(nodeWorld, *physics, dt);
    }
    FogFluidParams params;
    params.refillRate = m_refillRate;
    params.swirl = m_swirl;
    params.damping = m_damping;
    m_stepRemainder = std::min(m_stepRemainder + dt, kStepDt * static_cast<float>(kMaxStepsPerUpdate));
    bool stepped = false;
    while (m_stepRemainder >= kStepDt)
    {
        m_fluid.step(kStepDt, params);
        m_stepRemainder -= kStepDt;
        stepped = true;
    }
    if (stepped)
    {
        packTexels();
    }
}

void ReactiveFog::packTexels()
{
    const int width = m_fluid.width();
    const int height = m_fluid.height();
    m_texels.resize(static_cast<std::size_t>(width) * static_cast<std::size_t>(height) * 4u);
    const float span = 2.f * m_extents.y;
    for (int z = 0; z < height; ++z)
    {
        for (int x = 0; x < width; ++x)
        {
            const std::size_t cell = static_cast<std::size_t>(z) * width + x;
            const float d = std::clamp(m_fluid.density(x, z) * 0.5f, 0.f, 1.f);
            const float floorY = m_floor.empty() ? -m_extents.y : m_floor[cell];
            const float g = std::clamp((floorY + m_extents.y) / span, 0.f, 1.f);
            std::uint8_t* texel = &m_texels[cell * 4u];
            texel[0] = static_cast<std::uint8_t>(std::lround(d * 255.f));
            texel[1] = static_cast<std::uint8_t>(std::lround(g * 255.f));
            texel[2] = m_fluid.solid(x, z) ? 255 : 0;
            texel[3] = 255;
        }
    }
    ++m_fieldVersion;
}

void ReactiveFog::submit(RenderSystem& renderSystem, const Matrix4& nodeWorld) const
{
    if (m_texels.empty() || m_fluid.width() == 0)
    {
        return;
    }
    ReactiveFogDraw draw;
    draw.fogId = m_id;
    draw.world = nodeWorld.m;
    draw.extents[0] = m_extents.x;
    draw.extents[1] = m_extents.y;
    draw.extents[2] = m_extents.z;
    draw.fogHeight = m_fogHeight;
    draw.layerCount = m_layerCount;
    draw.color[0] = m_color.x;
    draw.color[1] = m_color.y;
    draw.color[2] = m_color.z;
    draw.density = m_density;
    draw.noiseScale = m_noiseScale;
    draw.noiseSpeed = m_noiseSpeed;
    draw.edgeFade = m_edgeFade;
    draw.time = m_time;
    draw.fieldWidth = m_fluid.width();
    draw.fieldHeight = m_fluid.height();
    draw.fieldTexels = m_texels.data();
    draw.fieldVersion = m_fieldVersion;
    renderSystem.drawReactiveFog(draw);
}

} // namespace mh
