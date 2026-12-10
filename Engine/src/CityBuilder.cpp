#include "MostlyHarmless/CityBuilder.h"

#include "MostlyHarmless/Log.h"
#include "MostlyHarmless/Node.h"
#include "MostlyHarmless/Quaternion.h"
#include "MostlyHarmless/Scene.h"
#include "MostlyHarmless/Terrain.h"

#include <algorithm>
#include <chrono>
#include <cmath>

namespace mh
{

namespace
{

constexpr const char* kGeneratedName = "Generated";
constexpr int kMinGrid = 3;
constexpr int kMaxGrid = 256;

// The planner's own numbers: the same on every machine, whatever the standard library.
struct Random
{
    std::uint32_t state = 1;
    explicit Random(std::uint32_t seed) : state(seed == 0 ? 0x9e3779b9u : seed) {}
    std::uint32_t next()
    {
        state ^= state << 13;
        state ^= state >> 17;
        state ^= state << 5;
        return state;
    }
    // 0 to 1, 1 not included.
    float unit() { return static_cast<float>(next() >> 8) / 16777216.f; }
    // 0 to count - 1.
    int below(int count) { return count <= 1 ? 0 : static_cast<int>(next() % static_cast<std::uint32_t>(count)); }
};

struct Rect
{
    int x = 0;
    int z = 0;
    int w = 0;
    int d = 0;
};

vector3 transformPoint(const Matrix4& m, const vector3& p)
{
    return {
        m.m[0] * p.x + m.m[4] * p.y + m.m[8] * p.z + m.m[12],
        m.m[1] * p.x + m.m[5] * p.y + m.m[9] * p.z + m.m[13],
        m.m[2] * p.x + m.m[6] * p.y + m.m[10] * p.z + m.m[14]};
}

// Gives a node the place, turn and size a world matrix says, under whatever parent it has.
void placeWorld(Node& node, const Matrix4& world)
{
    const Node* parent = node.parent();
    const Matrix4 local = parent ? parent->worldMatrix().inverse() * world : world;
    vector3 axes[3];
    vector3 scale{1.f, 1.f, 1.f};
    for (int column = 0; column < 3; ++column)
    {
        axes[column] = {local.m[column * 4], local.m[column * 4 + 1], local.m[column * 4 + 2]};
    }
    scale = {axes[0].length(), axes[1].length(), axes[2].length()};
    Matrix4 turn = Matrix4::identity();
    for (int column = 0; column < 3; ++column)
    {
        const float length = column == 0 ? scale.x : (column == 1 ? scale.y : scale.z);
        const vector3 unit = length > 1.0e-8f ? axes[column] * (1.f / length)
                                              : vector3{column == 0 ? 1.f : 0.f, column == 1 ? 1.f : 0.f, column == 2 ? 1.f : 0.f};
        turn.m[column * 4] = unit.x;
        turn.m[column * 4 + 1] = unit.y;
        turn.m[column * 4 + 2] = unit.z;
    }
    node.setPosition({local.m[12], local.m[13], local.m[14]});
    node.setRotation(quaternion::fromMatrix(turn).normalized());
    node.setScale(scale);
}

Node* childNamed(const Node* parent, const std::string& name)
{
    if (!parent)
    {
        return nullptr;
    }
    for (const auto& child : parent->children())
    {
        if (child && child->name() == name)
        {
            return child.get();
        }
    }
    return nullptr;
}

// The children of `under` whose origin, seen from `frame`, is inside the rectangle.
std::vector<Node*> nodesInside(const Node& under, const Matrix4& frame, float minX, float minZ, float maxX, float maxZ)
{
    std::vector<Node*> inside;
    const Matrix4 toFrame = frame.inverse();
    for (const auto& child : under.children())
    {
        if (!child)
        {
            continue;
        }
        const Matrix4& placed = child->worldMatrix();
        const vector3 at = transformPoint(toFrame, {placed.m[12], placed.m[13], placed.m[14]});
        if (at.x >= minX && at.x <= maxX && at.z >= minZ && at.z <= maxZ)
        {
            inside.push_back(child.get());
        }
    }
    return inside;
}

void collectTerrains(const Node& node, std::vector<const Terrain*>& out)
{
    for (const auto& object : node.objects())
    {
        if (const Terrain* terrain = object ? object->asTerrain() : nullptr)
        {
            out.push_back(terrain);
        }
    }
    for (const auto& child : node.children())
    {
        if (child)
        {
            collectTerrains(*child, out);
        }
    }
}

// The height in the scene of the highest terrain under a point of the scene.
bool groundUnder(const std::vector<const Terrain*>& terrains, const vector3& at, float& height)
{
    bool found = false;
    for (const Terrain* terrain : terrains)
    {
        const Node* host = terrain->node();
        if (!host)
        {
            continue;
        }
        const vector3 local = transformPoint(host->worldMatrix().inverse(), at);
        float own = 0.f;
        if (!terrain->heightAt(local.x, local.z, own))
        {
            continue;
        }
        const float world = transformPoint(host->worldMatrix(), {local.x, own, local.z}).y;
        if (!found || world > height)
        {
            height = world;
            found = true;
        }
    }
    return found;
}

} // namespace

CityRoadPiece cityRoadPiece(int links, int& turns)
{
    turns = 0;
    links &= 15;
    // A quarter turn about +Y takes +z to +x, +x to -z, -z to -x and -x to +z.
    const auto turned = [](int mask, int times) {
        for (int i = 0; i < times; ++i)
        {
            int out = 0;
            for (int bit = 0; bit < 4; ++bit)
            {
                if (mask & (1 << bit))
                {
                    out |= 1 << ((bit + 3) & 3);
                }
            }
            mask = out;
        }
        return mask;
    };
    struct Base
    {
        CityRoadPiece piece;
        int mask;
    };
    const Base bases[5] = {
        {CityRoadPiece::Cross, 15},
        {CityRoadPiece::Tee, 2 | 4 | 8},
        {CityRoadPiece::Straight, 1 | 4},
        {CityRoadPiece::Corner, 4 | 2},
        {CityRoadPiece::End, 4},
    };
    for (const Base& base : bases)
    {
        for (int times = 0; times < 4; ++times)
        {
            if (turned(base.mask, times) == links)
            {
                turns = times;
                return base.piece;
            }
        }
    }
    return CityRoadPiece::Alone;
}

bool planCity(const std::vector<CityBuildingShape>& shapes, const CityPlanSettings& asked, CityPlan& out)
{
    out = CityPlan{};
    CityPlanSettings settings = asked;
    settings.width = std::min(settings.width, kMaxGrid);
    settings.depth = std::min(settings.depth, kMaxGrid);
    if (settings.width < kMinGrid || settings.depth < kMinGrid)
    {
        return false;
    }
    settings.blockMin = std::max(1, settings.blockMin);
    settings.blockMax = std::max(settings.blockMin, settings.blockMax);
    settings.avenueWidth = std::max(1, settings.avenueWidth);
    const int width = settings.width;
    const int depth = settings.depth;
    out.width = width;
    out.depth = depth;
    out.seed = settings.seed;
    out.cells.assign(static_cast<std::size_t>(width) * static_cast<std::size_t>(depth), CityCell::Empty);
    std::vector<std::uint8_t> avenue(out.cells.size(), 0);
    Random random(settings.seed);
    const auto index = [&](int x, int z) {
        return static_cast<std::size_t>(z) * static_cast<std::size_t>(width) + static_cast<std::size_t>(x);
    };
    const auto pave = [&](int x, int z, bool wide) {
        out.cells[index(x, z)] = CityCell::Road;
        avenue[index(x, z)] = wide ? 1 : avenue[index(x, z)];
    };

    // The rim, then the avenues: what is left between them are the pieces the streets cut.
    const int rim = settings.ringRoad ? 1 : 0;
    if (settings.ringRoad)
    {
        for (int x = 0; x < width; ++x)
        {
            pave(x, 0, false);
            pave(x, depth - 1, false);
        }
        for (int z = 0; z < depth; ++z)
        {
            pave(0, z, false);
            pave(width - 1, z, false);
        }
    }
    // Along one axis: where each stretch of land between two avenues starts and how long it is.
    const auto stretches = [&](int length, std::vector<int>& roads) {
        std::vector<std::pair<int, int>> land;
        int from = rim;
        const int end = length - rim;
        if (settings.avenueEvery > 0)
        {
            int at = rim + settings.avenueEvery;
            while (at + settings.avenueWidth + settings.blockMin <= end)
            {
                land.emplace_back(from, at - from);
                for (int i = 0; i < settings.avenueWidth; ++i)
                {
                    roads.push_back(at + i);
                }
                from = at + settings.avenueWidth;
                at = from + settings.avenueEvery;
            }
        }
        if (end > from)
        {
            land.emplace_back(from, end - from);
        }
        return land;
    };
    std::vector<int> avenueColumns;
    std::vector<int> avenueRows;
    const std::vector<std::pair<int, int>> landX = stretches(width, avenueColumns);
    const std::vector<std::pair<int, int>> landZ = stretches(depth, avenueRows);
    for (const int x : avenueColumns)
    {
        for (int z = 0; z < depth; ++z)
        {
            pave(x, z, true);
        }
    }
    for (const int z : avenueRows)
    {
        for (int x = 0; x < width; ++x)
        {
            pave(x, z, true);
        }
    }

    // Streets: a piece longer than a block may be is cut in two by a street, and each half
    // again, until none is. A cut leaves blockMin at least on each side, so a piece too
    // short to cut stays as it is.
    std::vector<Rect> pieces;
    for (const auto& alongZ : landZ)
    {
        for (const auto& alongX : landX)
        {
            pieces.push_back({alongX.first, alongZ.first, alongX.second, alongZ.second});
        }
    }
    std::vector<Rect> blocks;
    while (!pieces.empty())
    {
        const Rect piece = pieces.back();
        pieces.pop_back();
        const bool canX = piece.w > settings.blockMax && piece.w >= settings.blockMin * 2 + 1;
        const bool canZ = piece.d > settings.blockMax && piece.d >= settings.blockMin * 2 + 1;
        if (!canX && !canZ)
        {
            if (piece.w > 0 && piece.d > 0)
            {
                blocks.push_back(piece);
            }
            continue;
        }
        // Across its longer side; either when they are the same.
        const bool alongX = canX && (!canZ || piece.w > piece.d || (piece.w == piece.d && random.below(2) == 0));
        if (alongX)
        {
            const int cut = piece.x + settings.blockMin + random.below(piece.w - settings.blockMin * 2);
            for (int z = piece.z; z < piece.z + piece.d; ++z)
            {
                pave(cut, z, false);
            }
            pieces.push_back({piece.x, piece.z, cut - piece.x, piece.d});
            pieces.push_back({cut + 1, piece.z, piece.x + piece.w - cut - 1, piece.d});
        }
        else
        {
            const int cut = piece.z + settings.blockMin + random.below(piece.d - settings.blockMin * 2);
            for (int x = piece.x; x < piece.x + piece.w; ++x)
            {
                pave(x, cut, false);
            }
            pieces.push_back({piece.x, piece.z, piece.w, cut - piece.z});
            pieces.push_back({piece.x, cut + 1, piece.w, piece.z + piece.d - cut - 1});
        }
    }
    // In the order they lie, so the same plan numbers its blocks the same way.
    std::sort(blocks.begin(), blocks.end(), [](const Rect& a, const Rect& b) {
        return a.z != b.z ? a.z < b.z : a.x < b.x;
    });

    bool anyPark = false;
    for (const CityBuildingShape& shape : shapes)
    {
        anyPark = anyPark || (shape.park && shape.weight > 0.f);
    }
    const float parkChance = std::max(0.f, std::min(1.f, settings.parkChance));
    const float emptyChance = std::max(0.f, std::min(1.f, settings.emptyChance));
    const float halfW = static_cast<float>(width) * 0.5f;
    const float halfD = static_cast<float>(depth) * 0.5f;
    for (std::size_t b = 0; b < blocks.size(); ++b)
    {
        const Rect& rect = blocks[b];
        CityBlock block;
        block.x = rect.x;
        block.z = rect.z;
        block.width = rect.w;
        block.depth = rect.d;
        block.park = random.unit() < parkChance;
        const float cx = static_cast<float>(rect.x) + static_cast<float>(rect.w) * 0.5f;
        const float cz = static_cast<float>(rect.z) + static_cast<float>(rect.d) * 0.5f;
        // The nearest district that reaches the block's middle; the first listed when two
        // are as near.
        float nearest = 0.f;
        for (std::size_t d = 0; d < settings.districts.size(); ++d)
        {
            const CityDistrictSpot& spot = settings.districts[d];
            const float dx = cx - spot.x;
            const float dz = cz - spot.z;
            const float far = dx * dx + dz * dz;
            if (spot.radius > 0.f && far > spot.radius * spot.radius)
            {
                continue;
            }
            if (block.district < 0 || far < nearest)
            {
                block.district = static_cast<int>(d);
                nearest = far;
            }
        }
        const float center = std::min(1.f, std::max(std::fabs(cx - halfW) / halfW, std::fabs(cz - halfD) / halfD));
        out.blocks.push_back(block);
        if (block.park)
        {
            for (int z = rect.z; z < rect.z + rect.d; ++z)
            {
                for (int x = rect.x; x < rect.x + rect.w; ++x)
                {
                    out.cells[index(x, z)] = CityCell::Park;
                }
            }
            if (!anyPark)
            {
                continue;
            }
        }
        // Cell after cell: the shapes that fit there, each turned to face the block's
        // nearest edge (a road), one picked by weight.
        std::vector<std::uint8_t> taken(static_cast<std::size_t>(rect.w) * static_cast<std::size_t>(rect.d), 0);
        const auto used = [&](int x, int z) -> std::uint8_t& {
            return taken[static_cast<std::size_t>(z - rect.z) * static_cast<std::size_t>(rect.w) + static_cast<std::size_t>(x - rect.x)];
        };
        struct Fit
        {
            int shape;
            int turns;
            int w;
            int d;
            float weight;
        };
        std::vector<Fit> fits;
        for (int z = rect.z; z < rect.z + rect.d; ++z)
        {
            for (int x = rect.x; x < rect.x + rect.w; ++x)
            {
                if (used(x, z))
                {
                    continue;
                }
                if (!block.park && random.unit() < emptyChance)
                {
                    used(x, z) = 1;
                    continue;
                }
                fits.clear();
                float total = 0.f;
                for (std::size_t s = 0; s < shapes.size(); ++s)
                {
                    const CityBuildingShape& shape = shapes[s];
                    if (shape.park != block.park || shape.weight <= 0.f || shape.width < 1 || shape.depth < 1)
                    {
                        continue;
                    }
                    if (shape.district >= 0 && shape.district != block.district)
                    {
                        continue;
                    }
                    if (!block.park && (center < shape.centerMin - 1.0e-4f || center > shape.centerMax + 1.0e-4f))
                    {
                        continue;
                    }
                    // The turn that leaves its front nearest an edge of the block, of
                    // those that fit; the first found when two are as near.
                    int best = -1;
                    int bestGap = 0;
                    int bestW = 0;
                    int bestD = 0;
                    const int first = random.below(4);
                    for (int step = 0; step < 4; ++step)
                    {
                        const int turns = (first + step) & 3;
                        const int w = (turns & 1) ? shape.depth : shape.width;
                        const int d = (turns & 1) ? shape.width : shape.depth;
                        if (x + w > rect.x + rect.w || z + d > rect.z + rect.d)
                        {
                            continue;
                        }
                        bool free = true;
                        for (int dz = 0; dz < d && free; ++dz)
                        {
                            for (int dx = 0; dx < w && free; ++dx)
                            {
                                free = used(x + dx, z + dz) == 0;
                            }
                        }
                        if (!free)
                        {
                            continue;
                        }
                        // Turned 0 its front is at +z, 1 at +x, 2 at -z, 3 at -x.
                        const int gap = turns == 0   ? rect.z + rect.d - (z + d)
                                        : turns == 1 ? rect.x + rect.w - (x + w)
                                        : turns == 2 ? z - rect.z
                                                     : x - rect.x;
                        if (best < 0 || gap < bestGap)
                        {
                            best = turns;
                            bestGap = gap;
                            bestW = w;
                            bestD = d;
                        }
                    }
                    if (best >= 0)
                    {
                        fits.push_back({static_cast<int>(s), best, bestW, bestD, shape.weight});
                        total += shape.weight;
                    }
                }
                if (fits.empty())
                {
                    used(x, z) = 1;
                    continue;
                }
                float pick = random.unit() * total;
                std::size_t chosen = fits.size() - 1;
                for (std::size_t i = 0; i < fits.size(); ++i)
                {
                    pick -= fits[i].weight;
                    if (pick < 0.f)
                    {
                        chosen = i;
                        break;
                    }
                }
                const Fit& fit = fits[chosen];
                CityLot lot;
                lot.shape = fit.shape;
                lot.x = x;
                lot.z = z;
                lot.width = fit.w;
                lot.depth = fit.d;
                lot.turns = fit.turns;
                lot.block = static_cast<int>(b);
                lot.center = center;
                lot.park = block.park;
                out.lots.push_back(lot);
                for (int dz = 0; dz < fit.d; ++dz)
                {
                    for (int dx = 0; dx < fit.w; ++dx)
                    {
                        used(x + dx, z + dz) = 1;
                        if (!block.park)
                        {
                            out.cells[index(x + dx, z + dz)] = CityCell::Building;
                        }
                    }
                }
            }
        }
    }

    for (int z = 0; z < depth; ++z)
    {
        for (int x = 0; x < width; ++x)
        {
            if (out.cells[index(x, z)] != CityCell::Road)
            {
                continue;
            }
            CityRoad road;
            road.x = x;
            road.z = z;
            road.avenue = avenue[index(x, z)] != 0;
            road.links = (out.at(x, z - 1) == CityCell::Road ? 1 : 0) | (out.at(x + 1, z) == CityCell::Road ? 2 : 0) |
                         (out.at(x, z + 1) == CityCell::Road ? 4 : 0) | (out.at(x - 1, z) == CityCell::Road ? 8 : 0);
            out.roads.push_back(road);
        }
    }
    return true;
}

int stampBuilt(Scene& scene, Node& built, Node& map, const Matrix4& frame, float minX, float minZ, float maxX, float maxZ)
{
    int removed = 0;
    for (Node* old : nodesInside(map, frame, minX, minZ, maxX, maxZ))
    {
        removed += scene.destroyNode(old) ? 1 : 0;
    }
    std::vector<Node*> moving;
    for (const auto& child : built.children())
    {
        if (child)
        {
            moving.push_back(child.get());
        }
    }
    for (Node* child : moving)
    {
        const Matrix4 world = child->worldMatrix();
        std::unique_ptr<Node> owned = built.removeChild(child);
        if (!owned)
        {
            continue;
        }
        if (Node* attached = map.addChild(std::move(owned)))
        {
            placeWorld(*attached, world);
        }
        else if (owned)
        {
            // Not taken: back where it was.
            built.addChild(std::move(owned));
        }
    }
    return removed;
}

Node* stampMapNode(Scene& scene, const Node& owner, bool make)
{
    Node* beside = owner.parent() ? owner.parent() : &scene.root();
    const std::string name = owner.name() + " Map";
    if (Node* found = childNamed(beside, name))
    {
        return found;
    }
    return make ? scene.createEmptyNode(beside, name) : nullptr;
}

CityBuilder::CityBuilder()
    : NodeObject(NodeObjectKind::CityBuilder)
{
}

void CityBuilder::setCellSize(float metres)
{
    m_cellSize = std::max(0.1f, std::min(1000.f, metres));
}

void CityBuilder::setGrid(int width, int depth)
{
    m_settings.width = std::clamp(width, kMinGrid, kMaxGrid);
    m_settings.depth = std::clamp(depth, kMinGrid, kMaxGrid);
}

void CityBuilder::setAvenues(int every, int width)
{
    m_settings.avenueEvery = std::clamp(every, 0, kMaxGrid);
    m_settings.avenueWidth = std::clamp(width, 1, 8);
}

void CityBuilder::setBlockSize(int least, int most)
{
    m_settings.blockMin = std::clamp(least, 1, 64);
    m_settings.blockMax = std::clamp(most, m_settings.blockMin, 64);
}

void CityBuilder::setParkChance(float chance)
{
    m_settings.parkChance = std::max(0.f, std::min(1.f, chance));
}

void CityBuilder::setEmptyChance(float chance)
{
    m_settings.emptyChance = std::max(0.f, std::min(1.f, chance));
}

void CityBuilder::setBuildings(std::vector<CityBuildingEntry> buildings)
{
    for (CityBuildingEntry& entry : buildings)
    {
        entry.width = std::clamp(entry.width, 1, 64);
        entry.depth = std::clamp(entry.depth, 1, 64);
        entry.weight = std::max(0.f, entry.weight);
        entry.centerMin = std::max(0.f, std::min(1.f, entry.centerMin));
        entry.centerMax = std::max(entry.centerMin, std::min(1.f, entry.centerMax));
        entry.heightMin = std::max(0.01f, entry.heightMin);
        entry.heightMax = std::max(entry.heightMin, entry.heightMax);
    }
    m_buildings = std::move(buildings);
}

void CityBuilder::setDistricts(std::vector<CityDistrictEntry> districts)
{
    for (CityDistrictEntry& entry : districts)
    {
        entry.radius = std::max(0.f, entry.radius);
    }
    m_districts = std::move(districts);
}

std::uint32_t CityBuilder::pickSeed() const
{
    if (!m_randomSeed)
    {
        return m_seed;
    }
    const auto now = std::chrono::steady_clock::now().time_since_epoch().count();
    return static_cast<std::uint32_t>(now ^ (now >> 32));
}

bool CityBuilder::takeStart()
{
    if (m_started)
    {
        return false;
    }
    m_started = true;
    return m_generateOnStart;
}

vector3 CityBuilder::cellPlace(float x, float z) const
{
    return {
        (x - static_cast<float>(m_settings.width) * 0.5f) * m_cellSize, 0.f,
        (z - static_cast<float>(m_settings.depth) * 0.5f) * m_cellSize};
}

Node* CityBuilder::mapNode() const
{
    const Node* self = node();
    if (!self)
    {
        return nullptr;
    }
    if (!m_stamp)
    {
        return childNamed(self, kGeneratedName);
    }
    const Node* beside = self->parent();
    return beside ? childNamed(beside, self->name() + " Map") : nullptr;
}

Node* CityBuilder::outputNode(Scene& scene, bool make)
{
    Node* self = node();
    if (!self)
    {
        return nullptr;
    }
    if (m_stamp)
    {
        return stampMapNode(scene, *self, make);
    }
    Node* found = childNamed(self, kGeneratedName);
    return found ? found : (make ? scene.createEmptyNode(self, kGeneratedName) : nullptr);
}

int CityBuilder::clearInside(Scene& scene, Node& under)
{
    // A hair inside the rectangle, so a node on the edge of the next stamp is not taken.
    const float halfX = static_cast<float>(m_settings.width) * 0.5f * m_cellSize - 1.0e-3f;
    const float halfZ = static_cast<float>(m_settings.depth) * 0.5f * m_cellSize - 1.0e-3f;
    int removed = 0;
    for (Node* old : nodesInside(under, node()->worldMatrix(), -halfX, -halfZ, halfX, halfZ))
    {
        removed += scene.destroyNode(old) ? 1 : 0;
    }
    return removed;
}

void CityBuilder::clear(Scene& scene)
{
    m_removed = 0;
    if (!node())
    {
        return;
    }
    if (m_stamp)
    {
        if (Node* map = outputNode(scene, false))
        {
            m_removed = clearInside(scene, *map);
        }
    }
    else
    {
        while (Node* built = childNamed(node(), kGeneratedName))
        {
            m_removed += static_cast<int>(built->children().size());
            if (!scene.destroyNode(built))
            {
                break;
            }
        }
    }
    m_plan = CityPlan{};
    m_placed = 0;
}

bool CityBuilder::generate(Scene& scene)
{
    m_error.clear();
    m_placed = 0;
    m_removed = 0;
    Node* self = node();
    if (!self)
    {
        m_error = "the builder is not on a node";
        return false;
    }
    if (m_buildings.empty())
    {
        m_error = "no buildings are listed";
        return false;
    }
    std::vector<CityBuildingShape> shapes;
    for (const CityBuildingEntry& entry : m_buildings)
    {
        if (entry.prefab.empty() || !scene.prefabJson(entry.prefab))
        {
            m_error = "building prefab '" + entry.prefab + "' was not found";
            return false;
        }
        CityBuildingShape shape;
        shape.width = entry.width;
        shape.depth = entry.depth;
        shape.weight = entry.weight;
        shape.centerMin = entry.centerMin;
        shape.centerMax = entry.centerMax;
        shape.park = entry.park;
        if (!entry.district.empty())
        {
            for (std::size_t d = 0; d < m_districts.size() && shape.district < 0; ++d)
            {
                shape.district = m_districts[d].name == entry.district ? static_cast<int>(d) : -1;
            }
            if (shape.district < 0)
            {
                m_error = "building '" + entry.prefab + "' names the district '" + entry.district + "', which is not listed";
                return false;
            }
        }
        shapes.push_back(shape);
    }
    const std::string* roadPrefabs[6] = {&m_road, &m_roadStraight, &m_roadCorner, &m_roadTee, &m_roadCross, &m_roadEnd};
    for (const std::string* prefab : roadPrefabs)
    {
        if (!prefab->empty() && !scene.prefabJson(*prefab))
        {
            m_error = "road prefab '" + *prefab + "' was not found";
            return false;
        }
    }
    CityPlanSettings settings = m_settings;
    settings.seed = pickSeed();
    settings.districts.clear();
    for (const CityDistrictEntry& entry : m_districts)
    {
        // From metres about the node to cells from the grid's corner.
        CityDistrictSpot spot;
        spot.x = entry.x / m_cellSize + static_cast<float>(m_settings.width) * 0.5f;
        spot.z = entry.z / m_cellSize + static_cast<float>(m_settings.depth) * 0.5f;
        spot.radius = entry.radius / m_cellSize;
        settings.districts.push_back(spot);
    }
    if (!planCity(shapes, settings, m_plan))
    {
        m_error = "the grid is too small for a city";
        return false;
    }

    // What was there goes first: inside the rectangle with stamp, all of it without.
    if (m_stamp)
    {
        if (Node* map = outputNode(scene, false))
        {
            m_removed = clearInside(scene, *map);
        }
    }
    else
    {
        while (Node* old = childNamed(self, kGeneratedName))
        {
            m_removed += static_cast<int>(old->children().size());
            if (!scene.destroyNode(old))
            {
                break;
            }
        }
    }
    Node* under = outputNode(scene, true);
    if (!under)
    {
        m_error = "the scene could not make a node";
        return false;
    }

    // Its own numbers for what the plan does not say (the heights), from the plan's seed.
    Random random(m_plan.seed ^ 0x51f15eedu);
    const Matrix4& frame = self->worldMatrix();
    std::vector<const Terrain*> terrains;
    if (m_followTerrain)
    {
        collectTerrains(scene.root(), terrains);
    }
    const auto setDown = [&](const std::string& prefab, const vector3& local, int turns, float tall, const std::string& name) -> Node* {
        Node* made = scene.instantiate(prefab, under, transformPoint(frame, local));
        if (!made)
        {
            return nullptr;
        }
        // The prefab's own size, taller by `tall`, turned and placed in the builder's frame.
        const vector3 own = made->scale();
        Matrix4 world = frame * Matrix4::translation(local) * Matrix4::rotationY(90.f * static_cast<float>(turns)) *
                        Matrix4::scale({own.x, own.y * tall, own.z});
        float ground = 0.f;
        if (groundUnder(terrains, {world.m[12], world.m[13], world.m[14]}, ground))
        {
            world.m[13] = ground;
        }
        placeWorld(*made, world);
        made->setName(name);
        ++m_placed;
        return made;
    };
    int buildingNumber = 0;
    int parkNumber = 0;
    for (const CityLot& lot : m_plan.lots)
    {
        const CityBuildingEntry& entry = m_buildings[static_cast<std::size_t>(lot.shape)];
        const float tall = entry.heightMin + (entry.heightMax - entry.heightMin) * random.unit();
        const vector3 local = cellPlace(
            static_cast<float>(lot.x) + static_cast<float>(lot.width) * 0.5f,
            static_cast<float>(lot.z) + static_cast<float>(lot.depth) * 0.5f);
        const std::string name =
            lot.park ? "Park " + std::to_string(parkNumber++) : "Building " + std::to_string(buildingNumber++);
        setDown(entry.prefab, local, lot.turns, tall, name);
    }
    int roadNumber = 0;
    for (const CityRoad& road : m_plan.roads)
    {
        int turns = 0;
        const CityRoadPiece piece = cityRoadPiece(road.links, turns);
        const std::string* prefab = piece == CityRoadPiece::Straight ? &m_roadStraight
                                    : piece == CityRoadPiece::Corner ? &m_roadCorner
                                    : piece == CityRoadPiece::Tee    ? &m_roadTee
                                    : piece == CityRoadPiece::Cross  ? &m_roadCross
                                    : piece == CityRoadPiece::End    ? &m_roadEnd
                                                                     : &m_road;
        if (prefab->empty())
        {
            prefab = &m_road;
        }
        if (prefab->empty())
        {
            continue;
        }
        setDown(
            *prefab, cellPlace(static_cast<float>(road.x) + 0.5f, static_cast<float>(road.z) + 0.5f), turns, 1.f,
            "Road " + std::to_string(roadNumber++));
    }
    scene.requestNavigationBake();
    return true;
}

} // namespace mh
