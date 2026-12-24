#include "MostlyHarmless/DungeonBuilder.h"

#include "MostlyHarmless/CityBuilder.h"

#include "MostlyHarmless/Collider.h"
#include "MostlyHarmless/GameObject.h"
#include "MostlyHarmless/Layer.h"
#include "MostlyHarmless/Material.h"
#include "MostlyHarmless/Mesh.h"
#include "MostlyHarmless/MeshInstances.h"
#include "MostlyHarmless/Log.h"
#include "MostlyHarmless/Matrix4.h"
#include "MostlyHarmless/Navigation.h"
#include "MostlyHarmless/Node.h"
#include "MostlyHarmless/Quaternion.h"
#include "MostlyHarmless/Scene.h"
#include "MostlyHarmless/Tilemap.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <functional>
#include <chrono>
#include <cmath>
#include <unordered_map>

namespace mh
{
namespace
{

constexpr const char* kContainerName = "Generated";
constexpr int kMaxRooms = 4096;
constexpr int kMaxRoomCells = 64;

// The same numbers from the same seed on every machine, which the standard distributions
// do not promise.
struct Random
{
    std::uint64_t state;

    explicit Random(std::uint32_t seed) : state(0x9E3779B97F4A7C15ull ^ (static_cast<std::uint64_t>(seed) << 1 | 1ull))
    {
        next();
        next();
    }
    std::uint32_t next()
    {
        state ^= state << 13;
        state ^= state >> 7;
        state ^= state << 17;
        return static_cast<std::uint32_t>(state >> 32);
    }
    // 0 to below count. count > 0.
    int below(int count) { return static_cast<int>(next() % static_cast<std::uint32_t>(count)); }
    // 0 to below 1.
    float unit() { return static_cast<float>(next() >> 8) * (1.f / 16777216.f); }
};

int dx(DungeonSide side)
{
    return side == DungeonSide::East ? 1 : (side == DungeonSide::West ? -1 : 0);
}

int dz(DungeonSide side)
{
    return side == DungeonSide::North ? 1 : (side == DungeonSide::South ? -1 : 0);
}

DungeonSide turned(DungeonSide side, int turns)
{
    return static_cast<DungeonSide>((static_cast<int>(side) + turns) & 3);
}

DungeonSide opposite(DungeonSide side)
{
    return turned(side, 2);
}

// A door of a shape once the room is turned: a quarter turn takes the cell (x, z) of a room
// w wide to (z, w - 1 - x), and each side to the next.
DungeonDoor turnedDoor(const DungeonRoomShape& shape, const DungeonDoor& door, int turns)
{
    DungeonDoor out = door;
    int width = shape.width;
    int depth = shape.depth;
    for (int i = 0; i < turns; ++i)
    {
        const int x = out.z;
        const int z = width - 1 - out.x;
        out.x = x;
        out.z = z;
        std::swap(width, depth);
    }
    out.side = turned(door.side, turns);
    return out;
}

std::uint64_t cellKey(int x, int z)
{
    return (static_cast<std::uint64_t>(static_cast<std::uint32_t>(x)) << 32) | static_cast<std::uint32_t>(z);
}

struct OpenDoor
{
    int room;
    // The cell of the room the door is on, in the level's grid, and its side.
    int x;
    int z;
    DungeonSide side;
    int kind;
};

struct Attempt
{
    DungeonPlan plan;
    std::unordered_map<std::uint64_t, int> taken;
    std::vector<OpenDoor> open;
};

bool fits(const Attempt& attempt, int x, int z, int width, int depth)
{
    for (int cz = 0; cz < depth; ++cz)
    {
        for (int cx = 0; cx < width; ++cx)
        {
            if (attempt.taken.count(cellKey(x + cx, z + cz)))
            {
                return false;
            }
        }
    }
    return true;
}

// Puts a room down and sorts out its doors: `entry` is the one it was entered by (none for
// the first room), a door facing another room's open door joins the two, a door facing a
// room with no door there is left to close, and the rest wait for a room.
int place(
    Attempt& attempt,
    const std::vector<DungeonRoomShape>& shapes,
    int shapeIndex,
    int turns,
    int x,
    int z,
    const DungeonDoor* entry,
    int from)
{
    const DungeonRoomShape& shape = shapes[static_cast<std::size_t>(shapeIndex)];
    DungeonRoom room;
    room.shape = shapeIndex;
    room.turns = turns;
    room.x = x;
    room.z = z;
    room.width = (turns & 1) ? shape.depth : shape.width;
    room.depth = (turns & 1) ? shape.width : shape.depth;
    const int index = static_cast<int>(attempt.plan.rooms.size());
    for (int cz = 0; cz < room.depth; ++cz)
    {
        for (int cx = 0; cx < room.width; ++cx)
        {
            attempt.taken[cellKey(x + cx, z + cz)] = index;
        }
    }
    if (from >= 0)
    {
        room.links.push_back(from);
        attempt.plan.rooms[static_cast<std::size_t>(from)].links.push_back(index);
        if (entry)
        {
            attempt.plan.doorways.push_back({index, from, x + entry->x, z + entry->z, entry->side, entry->kind});
        }
    }
    attempt.plan.rooms.push_back(room);

    for (const DungeonDoor& authored : shape.doors)
    {
        const DungeonDoor door = turnedDoor(shape, authored, turns);
        if (entry && door.x == entry->x && door.z == entry->z && door.side == entry->side)
        {
            continue;
        }
        const int cellX = x + door.x;
        const int cellZ = z + door.z;
        const int beyondX = cellX + dx(door.side);
        const int beyondZ = cellZ + dz(door.side);
        const auto beyond = attempt.taken.find(cellKey(beyondX, beyondZ));
        if (beyond == attempt.taken.end())
        {
            attempt.open.push_back({index, cellX, cellZ, door.side, door.kind});
            continue;
        }
        if (beyond->second == index)
        {
            // A door onto its own room: an authoring slip, closed like any other.
            attempt.plan.caps.push_back({cellX, cellZ, door.side, door.kind});
            continue;
        }
        bool joined = false;
        for (std::size_t i = 0; i < attempt.open.size(); ++i)
        {
            const OpenDoor& other = attempt.open[i];
            if (other.x == beyondX && other.z == beyondZ && other.side == opposite(door.side) && other.kind == door.kind)
            {
                const int neighbour = other.room;
                attempt.open.erase(attempt.open.begin() + static_cast<std::ptrdiff_t>(i));
                auto& mine = attempt.plan.rooms[static_cast<std::size_t>(index)].links;
                if (std::find(mine.begin(), mine.end(), neighbour) == mine.end())
                {
                    mine.push_back(neighbour);
                    attempt.plan.rooms[static_cast<std::size_t>(neighbour)].links.push_back(index);
                }
                attempt.plan.doorways.push_back({index, neighbour, cellX, cellZ, door.side, door.kind});
                joined = true;
                break;
            }
        }
        if (!joined)
        {
            attempt.plan.caps.push_back({cellX, cellZ, door.side, door.kind});
        }
    }
    return index;
}

// Every way a shape can be put behind an open door, tried in a random order: the first
// that fits is taken.
bool placeBehind(
    Attempt& attempt,
    const std::vector<DungeonRoomShape>& shapes,
    const OpenDoor& door,
    int onlyShape,
    int avoidShape,
    Random& random)
{
    struct Option
    {
        int shape;
        int turns;
        int door;
        float order;
    };
    std::vector<Option> options;
    const DungeonSide facing = opposite(door.side);
    for (int s = 0; s < static_cast<int>(shapes.size()); ++s)
    {
        const DungeonRoomShape& shape = shapes[static_cast<std::size_t>(s)];
        if ((onlyShape >= 0 && s != onlyShape) || (onlyShape < 0 && (!(shape.weight > 0.f) || s == avoidShape)))
        {
            continue;
        }
        for (int turns = 0; turns < 4; ++turns)
        {
            for (int d = 0; d < static_cast<int>(shape.doors.size()); ++d)
            {
                if (turned(shape.doors[static_cast<std::size_t>(d)].side, turns) != facing ||
                    shape.doors[static_cast<std::size_t>(d)].kind != door.kind)
                {
                    continue;
                }
                // A heavier shape tends to come earlier: the largest of `weight` draws.
                const float draw = std::pow(std::max(random.unit(), 1e-6f), 1.f / std::max(shape.weight, 1e-3f));
                options.push_back({s, turns, d, draw});
            }
        }
    }
    std::stable_sort(options.begin(), options.end(), [](const Option& a, const Option& b) { return a.order > b.order; });
    const int targetX = door.x + dx(door.side);
    const int targetZ = door.z + dz(door.side);
    for (const Option& option : options)
    {
        const DungeonRoomShape& shape = shapes[static_cast<std::size_t>(option.shape)];
        const DungeonDoor entry = turnedDoor(shape, shape.doors[static_cast<std::size_t>(option.door)], option.turns);
        const int x = targetX - entry.x;
        const int z = targetZ - entry.z;
        const int width = (option.turns & 1) ? shape.depth : shape.width;
        const int depth = (option.turns & 1) ? shape.width : shape.depth;
        if (!fits(attempt, x, z, width, depth))
        {
            continue;
        }
        place(attempt, shapes, option.shape, option.turns, x, z, &entry, door.room);
        return true;
    }
    return false;
}

void markSteps(DungeonPlan& plan)
{
    for (DungeonRoom& room : plan.rooms)
    {
        room.steps = -1;
    }
    if (plan.rooms.empty())
    {
        return;
    }
    std::vector<int> queue{0};
    plan.rooms[0].steps = 0;
    for (std::size_t at = 0; at < queue.size(); ++at)
    {
        const int room = queue[at];
        for (const int next : plan.rooms[static_cast<std::size_t>(room)].links)
        {
            DungeonRoom& other = plan.rooms[static_cast<std::size_t>(next)];
            if (other.steps < 0)
            {
                other.steps = plan.rooms[static_cast<std::size_t>(room)].steps + 1;
                queue.push_back(next);
            }
        }
    }
}

bool runAttempt(
    const std::vector<DungeonRoomShape>& shapes,
    const DungeonPlanSettings& settings,
    std::uint32_t seed,
    int roomCount,
    DungeonPlan& out)
{
    Random random(seed);
    Attempt attempt;
    attempt.plan.seed = seed;

    int first = settings.startShape;
    if (first < 0)
    {
        std::vector<int> usable;
        for (int s = 0; s < static_cast<int>(shapes.size()); ++s)
        {
            const DungeonRoomShape& shape = shapes[static_cast<std::size_t>(s)];
            if (shape.weight > 0.f && !shape.doors.empty() && s != settings.endShape)
            {
                usable.push_back(s);
            }
        }
        if (usable.empty())
        {
            return false;
        }
        first = usable[static_cast<std::size_t>(random.below(static_cast<int>(usable.size())))];
    }
    place(attempt, shapes, first, 0, 0, 0, nullptr, -1);

    // The end room is kept for last, so the others are placed first.
    const bool ending = settings.endShape >= 0 && roomCount > 1;
    const int before = ending ? roomCount - 1 : roomCount;
    while (static_cast<int>(attempt.plan.rooms.size()) < before && !attempt.open.empty())
    {
        const std::size_t pick = static_cast<std::size_t>(random.below(static_cast<int>(attempt.open.size())));
        const OpenDoor door = attempt.open[pick];
        attempt.open.erase(attempt.open.begin() + static_cast<std::ptrdiff_t>(pick));
        // The end room's shape is not used on the way.
        if (!placeBehind(attempt, shapes, door, -1, ending ? settings.endShape : -1, random))
        {
            attempt.plan.caps.push_back({door.x, door.z, door.side, door.kind});
        }
    }
    bool complete = static_cast<int>(attempt.plan.rooms.size()) >= before;
    if (ending && complete)
    {
        // Behind the open door that is farthest from the start.
        markSteps(attempt.plan);
        std::vector<std::size_t> order(attempt.open.size());
        for (std::size_t i = 0; i < order.size(); ++i)
        {
            order[i] = i;
        }
        std::stable_sort(order.begin(), order.end(), [&](std::size_t a, std::size_t b) {
            return attempt.plan.rooms[static_cast<std::size_t>(attempt.open[a].room)].steps >
                   attempt.plan.rooms[static_cast<std::size_t>(attempt.open[b].room)].steps;
        });
        bool placed = false;
        for (const std::size_t i : order)
        {
            const OpenDoor door = attempt.open[i];
            if (placeBehind(attempt, shapes, door, settings.endShape, -1, random))
            {
                // placeBehind may have joined and removed other doors: find this one again.
                for (std::size_t k = 0; k < attempt.open.size(); ++k)
                {
                    const OpenDoor& other = attempt.open[k];
                    if (other.room == door.room && other.x == door.x && other.z == door.z && other.side == door.side)
                    {
                        attempt.open.erase(attempt.open.begin() + static_cast<std::ptrdiff_t>(k));
                        break;
                    }
                }
                placed = true;
                break;
            }
        }
        complete = placed;
    }
    for (const OpenDoor& door : attempt.open)
    {
        attempt.plan.caps.push_back({door.x, door.z, door.side, door.kind});
    }

    markSteps(attempt.plan);
    DungeonPlan& plan = attempt.plan;
    plan.rooms[0].role = DungeonRole::Start;
    if (plan.rooms.size() > 1)
    {
        std::size_t end = plan.rooms.size() - 1;
        if (!(ending && complete))
        {
            // No end room of its own: the room farthest from the start is the end.
            for (std::size_t i = 1; i < plan.rooms.size(); ++i)
            {
                if (plan.rooms[i].steps > plan.rooms[end].steps)
                {
                    end = i;
                }
            }
        }
        plan.rooms[end].role = DungeonRole::End;
    }
    plan.complete = complete;
    out = std::move(plan);
    return true;
}

// The node of a prefab file and the nodes under it whose names start with the prefix, each
// with where it is in the room's own space.
void collectDoors(
    const nlohmann::json& node,
    const Matrix4& parent,
    bool root,
    const std::string& prefix,
    std::vector<vector3>& out,
    std::vector<std::string>& names)
{
    if (!node.is_object())
    {
        return;
    }
    const auto vec = [&](const char* key, const vector3& fallback) {
        if (node.contains(key) && node[key].is_array() && node[key].size() >= 3 && node[key][0].is_number() &&
            node[key][1].is_number() && node[key][2].is_number())
        {
            return vector3{node[key][0].get<float>(), node[key][1].get<float>(), node[key][2].get<float>()};
        }
        return fallback;
    };
    // The room's own pose is where the builder puts it: the doors are counted from its origin.
    Matrix4 world = parent;
    if (!root)
    {
        world = parent * Matrix4::translation(vec("position", vector3{})) *
                Matrix4::rotation(quaternion::fromEulerYXZ(vec("rotation", vector3{}))) *
                Matrix4::scale(vec("scale", vector3{1.f, 1.f, 1.f}));
        const std::string name = node.value("name", std::string());
        if (!prefix.empty() && name.compare(0, prefix.size(), prefix) == 0)
        {
            out.push_back(vector3{world.m[12], world.m[13], world.m[14]});
            names.push_back(name);
        }
    }
    if (node.contains("children") && node["children"].is_array())
    {
        for (const auto& child : node["children"])
        {
            collectDoors(child, world, false, prefix, out, names);
        }
    }
}

// The kind a door node's name gives, in square brackets right after the prefix
// ("Door[wide] N" is "wide"); empty when there are none.
std::string doorKindOf(const std::string& name, const std::string& prefix)
{
    if (name.size() <= prefix.size() || name[prefix.size()] != '[')
    {
        return std::string();
    }
    const std::size_t close = name.find(']', prefix.size());
    return close == std::string::npos ? std::string() : name.substr(prefix.size() + 1, close - prefix.size() - 1);
}

// The prefab for a door of a kind: "<prefab> <kind>" when the project has one, the plain
// prefab when it has not or the door has no kind.
std::string kindPrefab(Scene& scene, const std::string& prefab, int kind, const std::vector<std::string>& kinds)
{
    if (!prefab.empty() && kind >= 1 && kind <= static_cast<int>(kinds.size()))
    {
        const std::string own = prefab + " " + kinds[static_cast<std::size_t>(kind - 1)];
        if (scene.prefabJson(own))
        {
            return own;
        }
    }
    return prefab;
}

// Which cell and side of the room a door at this place is on: the edge it is nearest.
DungeonDoor doorAt(const vector3& place, int width, int depth, float cell)
{
    const float halfW = static_cast<float>(width) * cell * 0.5f;
    const float halfD = static_cast<float>(depth) * cell * 0.5f;
    const float toEdge[4] = {
        std::fabs(place.z - halfD), std::fabs(place.x - halfW), std::fabs(place.z + halfD), std::fabs(place.x + halfW)};
    int side = 0;
    for (int i = 1; i < 4; ++i)
    {
        side = toEdge[i] < toEdge[side] ? i : side;
    }
    const int alongX = std::clamp(static_cast<int>(std::floor((place.x + halfW) / cell)), 0, width - 1);
    const int alongZ = std::clamp(static_cast<int>(std::floor((place.z + halfD) / cell)), 0, depth - 1);
    DungeonDoor door;
    door.side = static_cast<DungeonSide>(side);
    switch (door.side)
    {
    case DungeonSide::North:
        door.x = alongX;
        door.z = depth - 1;
        break;
    case DungeonSide::South:
        door.x = alongX;
        door.z = 0;
        break;
    case DungeonSide::East:
        door.x = width - 1;
        door.z = alongZ;
        break;
    case DungeonSide::West:
        door.x = 0;
        door.z = alongZ;
        break;
    }
    return door;
}

vector3 toWorld(const Matrix4& world, const vector3& local)
{
    return vector3{
        world.m[0] * local.x + world.m[4] * local.y + world.m[8] * local.z + world.m[12],
        world.m[1] * local.x + world.m[5] * local.y + world.m[9] * local.z + world.m[13],
        world.m[2] * local.x + world.m[6] * local.y + world.m[10] * local.z + world.m[14]};
}

} // namespace

namespace
{

// A point of a room's own space, turned about +Y as the room is.
void turnedXZ(float x, float z, float yawDegrees, float& outX, float& outZ)
{
    const float angle = yawDegrees * 0.0174532925f;
    const float c = std::cos(angle);
    const float s = std::sin(angle);
    outX = c * x + s * z;
    outZ = -s * x + c * z;
}

float wrappedDegrees(float degrees)
{
    degrees = std::fmod(degrees, 360.f);
    return degrees < 0.f ? degrees + 360.f : degrees;
}

// True when the footprints of two free rooms overlap, each drawn in a little so two rooms
// that only touch along a wall do not count.
bool freeOverlap(const DungeonRoom& a, const DungeonRoom& b)
{
    constexpr float kIn = 0.05f;
    const DungeonRoom* rooms[2] = {&a, &b};
    float axes[4][2];
    for (int r = 0; r < 2; ++r)
    {
        turnedXZ(1.f, 0.f, rooms[r]->yaw, axes[r * 2][0], axes[r * 2][1]);
        turnedXZ(0.f, 1.f, rooms[r]->yaw, axes[r * 2 + 1][0], axes[r * 2 + 1][1]);
    }
    const float dx = b.px - a.px;
    const float dz = b.pz - a.pz;
    for (const auto& axis : axes)
    {
        float reach = 0.f;
        for (int r = 0; r < 2; ++r)
        {
            reach += std::max(0.f, rooms[r]->halfX - kIn) * std::fabs(axis[0] * axes[r * 2][0] + axis[1] * axes[r * 2][1]) +
                     std::max(0.f, rooms[r]->halfZ - kIn) * std::fabs(axis[0] * axes[r * 2 + 1][0] + axis[1] * axes[r * 2 + 1][1]);
        }
        if (std::fabs(dx * axis[0] + dz * axis[1]) >= reach)
        {
            return false;
        }
    }
    return true;
}

void runFreeAttempt(
    const std::vector<DungeonFreeShape>& shapes,
    const DungeonPlanSettings& settings,
    std::uint32_t seed,
    int roomCount,
    DungeonPlan& plan)
{
    Random random(seed);
    plan = DungeonPlan{};
    plan.seed = seed;
    const int count = static_cast<int>(shapes.size());
    // A shape by its weight; the end room's shape only when asked for, if there is another.
    const auto pick = [&](bool withEnd) {
        float total = 0.f;
        for (int i = 0; i < count; ++i)
        {
            total += (!withEnd && i == settings.endShape && count > 1) || shapes[static_cast<std::size_t>(i)].doors.empty()
                         ? 0.f
                         : std::max(0.f, shapes[static_cast<std::size_t>(i)].weight);
        }
        if (total <= 0.f)
        {
            return -1;
        }
        float at = random.unit() * total;
        int last = -1;
        for (int i = 0; i < count; ++i)
        {
            const float weight = (!withEnd && i == settings.endShape && count > 1) || shapes[static_cast<std::size_t>(i)].doors.empty()
                                     ? 0.f
                                     : std::max(0.f, shapes[static_cast<std::size_t>(i)].weight);
            if (weight <= 0.f)
            {
                continue;
            }
            last = i;
            if (at < weight)
            {
                return i;
            }
            at -= weight;
        }
        return last;
    };
    struct Open
    {
        int room;
        int door;
    };
    std::vector<std::vector<char>> used;
    std::vector<Open> open;
    const auto doorWorld = [&](int room, int door, float& x, float& z, float& yaw) {
        const DungeonRoom& at = plan.rooms[static_cast<std::size_t>(room)];
        const DungeonFreeDoor& local = shapes[static_cast<std::size_t>(at.shape)].doors[static_cast<std::size_t>(door)];
        turnedXZ(local.x, local.z, at.yaw, x, z);
        x += at.px;
        z += at.pz;
        yaw = wrappedDegrees(local.yaw + at.yaw);
    };
    const auto addRoom = [&](int shape, float px, float pz, float yaw) {
        DungeonRoom room;
        room.shape = shape;
        room.free = true;
        room.px = px;
        room.pz = pz;
        room.yaw = wrappedDegrees(yaw);
        room.halfX = shapes[static_cast<std::size_t>(shape)].halfX;
        room.halfZ = shapes[static_cast<std::size_t>(shape)].halfZ;
        plan.rooms.push_back(room);
        used.emplace_back(shapes[static_cast<std::size_t>(shape)].doors.size(), 0);
        return static_cast<int>(plan.rooms.size()) - 1;
    };
    const auto join = [&](int a, int doorA, int b, int doorB) {
        used[static_cast<std::size_t>(a)][static_cast<std::size_t>(doorA)] = 1;
        used[static_cast<std::size_t>(b)][static_cast<std::size_t>(doorB)] = 1;
        std::vector<int>& links = plan.rooms[static_cast<std::size_t>(a)].links;
        if (std::find(links.begin(), links.end(), b) == links.end())
        {
            links.push_back(b);
            plan.rooms[static_cast<std::size_t>(b)].links.push_back(a);
        }
        DungeonDoorway way;
        way.a = a;
        way.b = b;
        way.free = true;
        doorWorld(a, doorA, way.px, way.pz, way.yaw);
        way.kind = shapes[static_cast<std::size_t>(plan.rooms[static_cast<std::size_t>(a)].shape)].doors[static_cast<std::size_t>(doorA)].kind;
        plan.doorways.push_back(way);
    };

    const int first = settings.startShape >= 0 ? settings.startShape : pick(false);
    if (first < 0)
    {
        return;
    }
    addRoom(first, 0.f, 0.f, 0.f);
    for (std::size_t d = 0; d < shapes[static_cast<std::size_t>(first)].doors.size(); ++d)
    {
        open.push_back({0, static_cast<int>(d)});
    }
    while (static_cast<int>(plan.rooms.size()) < roomCount && !open.empty())
    {
        const int taken = random.below(static_cast<int>(open.size()));
        const Open from = open[static_cast<std::size_t>(taken)];
        open[static_cast<std::size_t>(taken)] = open.back();
        open.pop_back();
        if (used[static_cast<std::size_t>(from.room)][static_cast<std::size_t>(from.door)])
        {
            continue;
        }
        float doorX = 0.f;
        float doorZ = 0.f;
        float doorYaw = 0.f;
        doorWorld(from.room, from.door, doorX, doorZ, doorYaw);
        const int kind =
            shapes[static_cast<std::size_t>(plan.rooms[static_cast<std::size_t>(from.room)].shape)].doors[static_cast<std::size_t>(from.door)].kind;
        const bool last = static_cast<int>(plan.rooms.size()) + 1 == roomCount;
        for (int tries = 0; tries < 12; ++tries)
        {
            const int shape = last && settings.endShape >= 0 ? settings.endShape : pick(false);
            if (shape < 0)
            {
                break;
            }
            const std::vector<DungeonFreeDoor>& doors = shapes[static_cast<std::size_t>(shape)].doors;
            std::vector<int> fitting;
            for (std::size_t d = 0; d < doors.size(); ++d)
            {
                if (doors[d].kind == kind)
                {
                    fitting.push_back(static_cast<int>(d));
                }
            }
            if (fitting.empty())
            {
                continue;
            }
            const int door = fitting[static_cast<std::size_t>(random.below(static_cast<int>(fitting.size())))];
            // Turned so its door looks back at the one it meets, and moved so the two are one.
            DungeonRoom tried;
            tried.yaw = wrappedDegrees(doorYaw + 180.f - doors[static_cast<std::size_t>(door)].yaw);
            float offX = 0.f;
            float offZ = 0.f;
            turnedXZ(doors[static_cast<std::size_t>(door)].x, doors[static_cast<std::size_t>(door)].z, tried.yaw, offX, offZ);
            tried.px = doorX - offX;
            tried.pz = doorZ - offZ;
            tried.halfX = shapes[static_cast<std::size_t>(shape)].halfX;
            tried.halfZ = shapes[static_cast<std::size_t>(shape)].halfZ;
            const bool blocked = std::any_of(plan.rooms.begin(), plan.rooms.end(), [&](const DungeonRoom& other) {
                return freeOverlap(tried, other);
            });
            if (blocked)
            {
                continue;
            }
            const int made = addRoom(shape, tried.px, tried.pz, tried.yaw);
            join(from.room, from.door, made, door);
            // Its other doors: one that meets a door left open, face to face, is joined to
            // it, which makes a loop; the rest are open.
            for (std::size_t d = 0; d < doors.size(); ++d)
            {
                if (used[static_cast<std::size_t>(made)][d])
                {
                    continue;
                }
                float x = 0.f;
                float z = 0.f;
                float yaw = 0.f;
                doorWorld(made, static_cast<int>(d), x, z, yaw);
                bool met = false;
                for (int other = 0; other < made && !met; ++other)
                {
                    const std::vector<DungeonFreeDoor>& theirs = shapes[static_cast<std::size_t>(plan.rooms[static_cast<std::size_t>(other)].shape)].doors;
                    for (std::size_t o = 0; o < theirs.size() && !met; ++o)
                    {
                        if (used[static_cast<std::size_t>(other)][o] || theirs[o].kind != doors[d].kind)
                        {
                            continue;
                        }
                        float ox = 0.f;
                        float oz = 0.f;
                        float oyaw = 0.f;
                        doorWorld(other, static_cast<int>(o), ox, oz, oyaw);
                        const float facing = std::fabs(wrappedDegrees(oyaw - yaw) - 180.f);
                        if ((ox - x) * (ox - x) + (oz - z) * (oz - z) < 0.15f * 0.15f && facing < 5.f)
                        {
                            join(other, static_cast<int>(o), made, static_cast<int>(d));
                            met = true;
                        }
                    }
                }
                if (!met)
                {
                    open.push_back({made, static_cast<int>(d)});
                }
            }
            break;
        }
    }
    // The doors nothing was put behind are left to close.
    for (std::size_t r = 0; r < plan.rooms.size(); ++r)
    {
        const std::vector<DungeonFreeDoor>& doors = shapes[static_cast<std::size_t>(plan.rooms[r].shape)].doors;
        for (std::size_t d = 0; d < doors.size(); ++d)
        {
            if (!used[r][d])
            {
                DungeonCap cap;
                cap.free = true;
                cap.kind = doors[d].kind;
                doorWorld(static_cast<int>(r), static_cast<int>(d), cap.px, cap.pz, cap.yaw);
                plan.caps.push_back(cap);
            }
        }
    }
    markSteps(plan);
    plan.complete = static_cast<int>(plan.rooms.size()) >= roomCount;
    plan.rooms[0].role = DungeonRole::Start;
    if (plan.rooms.size() > 1)
    {
        std::size_t end = plan.rooms.size() - 1;
        if (!(settings.endShape >= 0 && plan.complete))
        {
            for (std::size_t i = 1; i < plan.rooms.size(); ++i)
            {
                end = plan.rooms[i].steps > plan.rooms[end].steps ? i : end;
            }
        }
        plan.rooms[end].role = DungeonRole::End;
    }
}

} // namespace

bool planFreeDungeon(
    const std::vector<DungeonFreeShape>& shapes,
    const DungeonPlanSettings& settings,
    DungeonPlan& out)
{
    out = DungeonPlan{};
    const int count = static_cast<int>(shapes.size());
    if (count == 0 || settings.startShape >= count || settings.endShape >= count)
    {
        return false;
    }
    bool doors = false;
    for (const DungeonFreeShape& shape : shapes)
    {
        if (!(shape.halfX > 0.f) || !(shape.halfZ > 0.f))
        {
            return false;
        }
        doors = doors || (!shape.doors.empty() && shape.weight > 0.f);
    }
    if (!doors && (settings.startShape < 0 || shapes[static_cast<std::size_t>(settings.startShape)].doors.empty()))
    {
        return false;
    }
    const int roomCount = std::clamp(settings.roomCount, 1, kMaxRooms);
    const int attempts = std::clamp(settings.attempts, 1, 1000);
    bool any = false;
    for (int i = 0; i < attempts; ++i)
    {
        DungeonPlan plan;
        runFreeAttempt(shapes, settings, settings.seed + static_cast<std::uint32_t>(i), roomCount, plan);
        if (plan.rooms.empty())
        {
            continue;
        }
        if (!any || plan.rooms.size() > out.rooms.size())
        {
            out = std::move(plan);
            any = true;
        }
        if (out.complete)
        {
            break;
        }
    }
    return any;
}

bool planDungeon(
    const std::vector<DungeonRoomShape>& shapes,
    const DungeonPlanSettings& settings,
    DungeonPlan& out)
{
    out = DungeonPlan{};
    const int count = static_cast<int>(shapes.size());
    if (count == 0 || settings.startShape >= count || settings.endShape >= count)
    {
        return false;
    }
    for (const DungeonRoomShape& shape : shapes)
    {
        if (shape.width < 1 || shape.depth < 1 || shape.width > kMaxRoomCells || shape.depth > kMaxRoomCells)
        {
            return false;
        }
        for (const DungeonDoor& door : shape.doors)
        {
            if (door.x < 0 || door.z < 0 || door.x >= shape.width || door.z >= shape.depth)
            {
                return false;
            }
        }
    }
    const int roomCount = std::clamp(settings.roomCount, 1, kMaxRooms);
    const int attempts = std::clamp(settings.attempts, 1, 1000);
    bool any = false;
    for (int i = 0; i < attempts; ++i)
    {
        DungeonPlan plan;
        if (!runAttempt(shapes, settings, settings.seed + static_cast<std::uint32_t>(i), roomCount, plan))
        {
            return false;
        }
        if (!any || plan.rooms.size() > out.rooms.size() || (plan.complete && !out.complete))
        {
            out = std::move(plan);
            any = true;
        }
        if (out.complete)
        {
            break;
        }
    }
    return any;
}

namespace
{

constexpr int kMinGrid = 8;
constexpr int kMaxGrid = 256;
constexpr int kMaxTiles = 4096;

// A wall on every empty tile that has floor beside it, corners counted.
void markTileWalls(DungeonTiles& tiles)
{
    for (int y = 0; y < tiles.height; ++y)
    {
        for (int x = 0; x < tiles.width; ++x)
        {
            DungeonTile& tile = tiles.cells[static_cast<std::size_t>(y) * static_cast<std::size_t>(tiles.width) + static_cast<std::size_t>(x)];
            if (tile != DungeonTile::Empty)
            {
                continue;
            }
            bool beside = false;
            for (int oy = -1; oy <= 1 && !beside; ++oy)
            {
                for (int ox = -1; ox <= 1 && !beside; ++ox)
                {
                    beside = tiles.at(x + ox, y + oy) == DungeonTile::Floor;
                }
            }
            if (beside)
            {
                tile = DungeonTile::Wall;
            }
        }
    }
}

// Room 0 is the start. The end is the room most rooms away from it; of two as far, the one
// farther on the grid. Sets every room's steps.
void markTileRoles(DungeonPlan& plan)
{
    markSteps(plan);
    const int count = static_cast<int>(plan.rooms.size());
    if (count == 0)
    {
        return;
    }
    const auto far = [&](int a, int b) {
        const DungeonRoom& one = plan.rooms[static_cast<std::size_t>(a)];
        const DungeonRoom& two = plan.rooms[static_cast<std::size_t>(b)];
        return std::abs(one.x + one.width / 2 - two.x - two.width / 2) + std::abs(one.z + one.depth / 2 - two.z - two.depth / 2);
    };
    plan.rooms[0].role = DungeonRole::Start;
    if (count > 1)
    {
        int end = 1;
        for (int i = 2; i < count; ++i)
        {
            const DungeonRoom& room = plan.rooms[static_cast<std::size_t>(i)];
            const DungeonRoom& best = plan.rooms[static_cast<std::size_t>(end)];
            if (room.steps > best.steps || (room.steps == best.steps && far(0, i) > far(0, end)))
            {
                end = i;
            }
        }
        plan.rooms[static_cast<std::size_t>(end)].role = DungeonRole::End;
    }
}

// One try at a level of tiles, from one seed.
void runTileAttempt(const DungeonTileSettings& settings, std::uint32_t seed, DungeonPlan& plan, DungeonTiles& tiles)
{
    Random random(seed);
    const int width = settings.width;
    const int height = settings.height;
    plan = DungeonPlan{};
    plan.seed = seed;
    tiles.width = width;
    tiles.height = height;
    tiles.cells.assign(static_cast<std::size_t>(width) * static_cast<std::size_t>(height), DungeonTile::Empty);
    tiles.doors.clear();
    // Which room a tile is in, or -1.
    std::vector<int> owner(tiles.cells.size(), -1);
    const auto at = [&](int x, int y) { return static_cast<std::size_t>(y) * static_cast<std::size_t>(width) + static_cast<std::size_t>(x); };

    // Rooms where they touch nothing: two tiles between any two, a wall each.
    const int least = std::min(settings.roomMin, std::min(width, height) - 2);
    const int most = std::max(least, settings.roomMax);
    for (int tries = 0; tries < settings.roomCount * 60 && static_cast<int>(plan.rooms.size()) < settings.roomCount; ++tries)
    {
        const int w = std::min(least + random.below(most - least + 1), width - 2);
        const int h = std::min(least + random.below(most - least + 1), height - 2);
        const int x = 1 + random.below(width - 1 - w);
        const int y = 1 + random.below(height - 1 - h);
        bool free = true;
        for (const DungeonRoom& other : plan.rooms)
        {
            if (x < other.x + other.width + 2 && other.x < x + w + 2 && y < other.z + other.depth + 2 && other.z < y + h + 2)
            {
                free = false;
                break;
            }
        }
        if (!free)
        {
            continue;
        }
        DungeonRoom room;
        room.shape = -1;
        room.x = x;
        room.z = y;
        room.width = w;
        room.depth = h;
        const int index = static_cast<int>(plan.rooms.size());
        for (int cy = y; cy < y + h; ++cy)
        {
            for (int cx = x; cx < x + w; ++cx)
            {
                tiles.cells[at(cx, cy)] = DungeonTile::Floor;
                owner[at(cx, cy)] = index;
            }
        }
        plan.rooms.push_back(std::move(room));
    }
    plan.complete = static_cast<int>(plan.rooms.size()) >= settings.roomCount;
    const int count = static_cast<int>(plan.rooms.size());
    if (count == 0)
    {
        return;
    }

    const auto middleX = [&](int room) { return plan.rooms[static_cast<std::size_t>(room)].x + plan.rooms[static_cast<std::size_t>(room)].width / 2; };
    const auto middleY = [&](int room) { return plan.rooms[static_cast<std::size_t>(room)].z + plan.rooms[static_cast<std::size_t>(room)].depth / 2; };
    const auto far = [&](int a, int b) { return std::abs(middleX(a) - middleX(b)) + std::abs(middleY(a) - middleY(b)); };
    const auto linked = [&](int a, int b) {
        const auto& links = plan.rooms[static_cast<std::size_t>(a)].links;
        return std::find(links.begin(), links.end(), b) != links.end();
    };
    const auto link = [&](int a, int b) {
        if (a != b && !linked(a, b))
        {
            plan.rooms[static_cast<std::size_t>(a)].links.push_back(b);
            plan.rooms[static_cast<std::size_t>(b)].links.push_back(a);
        }
    };
    // A corridor from the middle of one room to the middle of another, with one bend. The
    // rooms it crosses on the way are joined in the order it meets them.
    const int thick = settings.corridorWidth;
    const auto corridor = [&](int a, int b) {
        int x = middleX(a);
        int y = middleY(a);
        const int endX = middleX(b);
        const int endY = middleY(b);
        int inside = a;
        const auto dig = [&]() {
            for (int oy = 0; oy < thick; ++oy)
            {
                for (int ox = 0; ox < thick; ++ox)
                {
                    const int cx = std::clamp(x - thick / 2 + ox, 1, width - 2);
                    const int cy = std::clamp(y - thick / 2 + oy, 1, height - 2);
                    tiles.cells[at(cx, cy)] = DungeonTile::Floor;
                }
            }
            const int here = owner[at(x, y)];
            if (here >= 0 && here != inside)
            {
                link(inside, here);
                inside = here;
            }
        };
        // One tile on, along x or along y. Where that leaves a room or enters one, the
        // corridor tile outside the room is a door.
        const auto advance = [&](bool alongX) {
            const int fromX = x;
            const int fromY = y;
            if (alongX)
            {
                x += endX > x ? 1 : -1;
            }
            else
            {
                y += endY > y ? 1 : -1;
            }
            const int before = owner[at(fromX, fromY)];
            const int now = owner[at(x, y)];
            if ((before >= 0) != (now >= 0))
            {
                const int doorX = before >= 0 ? x : fromX;
                const int doorY = before >= 0 ? y : fromY;
                const bool known = std::any_of(tiles.doors.begin(), tiles.doors.end(), [&](const DungeonTileDoor& door) {
                    return door.x == doorX && door.y == doorY && door.alongX == alongX;
                });
                if (!known)
                {
                    tiles.doors.push_back({doorX, doorY, alongX, thick});
                }
            }
            dig();
        };
        const bool alongFirst = random.below(2) == 0;
        for (int leg = 0; leg < 2; ++leg)
        {
            if ((leg == 0) == alongFirst)
            {
                while (x != endX)
                {
                    advance(true);
                }
            }
            else
            {
                while (y != endY)
                {
                    advance(false);
                }
            }
        }
        link(inside, b);
    };

    // Every room joined to the nearest one already joined: the fewest corridors that reach
    // them all.
    std::vector<char> joined(static_cast<std::size_t>(count), 0);
    joined[0] = 1;
    for (int made = 1; made < count; ++made)
    {
        int bestFrom = -1;
        int bestTo = -1;
        for (int a = 0; a < count; ++a)
        {
            if (!joined[static_cast<std::size_t>(a)])
            {
                continue;
            }
            for (int b = 0; b < count; ++b)
            {
                if (!joined[static_cast<std::size_t>(b)] && (bestFrom < 0 || far(a, b) < far(bestFrom, bestTo)))
                {
                    bestFrom = a;
                    bestTo = b;
                }
            }
        }
        joined[static_cast<std::size_t>(bestTo)] = 1;
        // A corridor dug before may have joined them already.
        if (!linked(bestFrom, bestTo))
        {
            corridor(bestFrom, bestTo);
        }
    }
    // A few more, for loops.
    for (int a = 0; a < count && settings.loops > 0.f; ++a)
    {
        int nearest = -1;
        for (int b = 0; b < count; ++b)
        {
            if (b != a && !linked(a, b) && (nearest < 0 || far(a, b) < far(a, nearest)))
            {
                nearest = b;
            }
        }
        const bool wanted = random.unit() < settings.loops;
        if (nearest >= 0 && wanted)
        {
            corridor(a, nearest);
        }
    }

    markTileWalls(tiles);
    markTileRoles(plan);
}

// The largest square of floor a chamber may be: 2 * kMaxClear + 1 tiles a side.
constexpr int kMaxClear = 6;
// A part of a cave smaller than this is filled in instead of joined.
constexpr int kLeastCave = 9;

// The rooms of a level that has none of its own, a cave or a level learned from an example:
// its chambers, the widest open places of `open` (one piece of floor, 1 where it is floor,
// the outer ring never). Fills the plan's rooms, links, steps, roles and `complete`.
void planChambers(const std::vector<char>& open, int width, int height, int roomCount, DungeonPlan& plan)
{
    const std::size_t total = static_cast<std::size_t>(width) * static_cast<std::size_t>(height);
    const auto at = [&](int x, int y) { return static_cast<std::size_t>(y) * static_cast<std::size_t>(width) + static_cast<std::size_t>(x); };
    const auto inside = [&](int x, int y) { return x >= 1 && y >= 1 && x < width - 1 && y < height - 1; };
    const int stepX[4] = {1, -1, 0, 0};
    const int stepY[4] = {0, 0, 1, -1};
    plan.rooms.clear();
    // How wide it is round each tile: the half side of the largest square of floor with the
    // tile in its middle.
    std::vector<int> clear(total, -1);
    std::vector<int> order;
    for (int y = 1; y < height - 1; ++y)
    {
        for (int x = 1; x < width - 1; ++x)
        {
            if (!open[at(x, y)])
            {
                continue;
            }
            int reach = 0;
            for (bool grows = true; grows && reach < kMaxClear;)
            {
                const int r = reach + 1;
                for (int o = -r; o <= r && grows; ++o)
                {
                    grows = inside(x + o, y - r) && open[at(x + o, y - r)] && inside(x + o, y + r) && open[at(x + o, y + r)] &&
                            inside(x - r, y + o) && open[at(x - r, y + o)] && inside(x + r, y + o) && open[at(x + r, y + o)];
                }
                reach = grows ? r : reach;
            }
            clear[at(x, y)] = reach;
            order.push_back(static_cast<int>(at(x, y)));
        }
    }
    // The chambers. The first is the widest place of the cave. Each one after is the place
    // farthest from those taken, among the places at least half as wide as the widest, so
    // they spread over the cave instead of crowding its largest hall; from there it moves to
    // the widest tile beside it while there is one, to sit in the middle of its hall. When no
    // place that wide is left, narrower ones are taken, down to three tiles a side: a place
    // one tile wide is a tunnel, not a chamber (a cave with nothing wider has one all the
    // same). The squares of two chambers never touch.
    std::stable_sort(order.begin(), order.end(), [&](int a, int b) {
        return clear[static_cast<std::size_t>(a)] > clear[static_cast<std::size_t>(b)];
    });
    if (order.empty())
    {
        plan.complete = false;
        return;
    }
    std::vector<int> chambers;
    const auto apart = [&](int tile) {
        for (const int taken : chambers)
        {
            const int far = std::max(std::abs(tile % width - taken % width), std::abs(tile / width - taken / width));
            if (far <= clear[static_cast<std::size_t>(tile)] + clear[static_cast<std::size_t>(taken)] + 1)
            {
                return false;
            }
        }
        return true;
    };
    chambers.push_back(order.front());
    int need = std::max(1, clear[static_cast<std::size_t>(order.front())] / 2);
    while (static_cast<int>(chambers.size()) < roomCount && need >= 1)
    {
        int best = -1;
        int bestFar = -1;
        for (const int tile : order)
        {
            if (clear[static_cast<std::size_t>(tile)] < need)
            {
                break;
            }
            if (!apart(tile))
            {
                continue;
            }
            int nearest = width + height;
            for (const int taken : chambers)
            {
                nearest = std::min(nearest, std::max(std::abs(tile % width - taken % width), std::abs(tile / width - taken / width)));
            }
            if (nearest > bestFar)
            {
                bestFar = nearest;
                best = tile;
            }
        }
        if (best < 0)
        {
            --need;
            continue;
        }
        for (bool moved = true; moved;)
        {
            moved = false;
            for (int side = 0; side < 4 && !moved; ++side)
            {
                const int nx = best % width + stepX[side];
                const int ny = best / width + stepY[side];
                if (inside(nx, ny) && clear[at(nx, ny)] > clear[static_cast<std::size_t>(best)] && apart(static_cast<int>(at(nx, ny))))
                {
                    best = static_cast<int>(at(nx, ny));
                    moved = true;
                }
            }
        }
        chambers.push_back(best);
    }
    const int count = static_cast<int>(chambers.size());

    // Every floor tile to the chamber nearest by walking, and the chambers whose tiles touch
    // linked. Done twice: the first time to find a chamber at one end of the cave, which
    // then goes first, as the start.
    for (int round = 0; round < 2; ++round)
    {
        plan.rooms.clear();
        std::vector<int> owner(total, -1);
        std::vector<int> queue;
        for (int i = 0; i < count; ++i)
        {
            const int tile = chambers[static_cast<std::size_t>(i)];
            const int reach = clear[static_cast<std::size_t>(tile)];
            DungeonRoom room;
            room.shape = -1;
            room.x = tile % width - reach;
            room.z = tile / width - reach;
            room.width = 2 * reach + 1;
            room.depth = 2 * reach + 1;
            plan.rooms.push_back(std::move(room));
            owner[static_cast<std::size_t>(tile)] = i;
            queue.push_back(tile);
        }
        for (std::size_t i = 0; i < queue.size(); ++i)
        {
            const int cx = queue[i] % width;
            const int cy = queue[i] / width;
            for (int side = 0; side < 4; ++side)
            {
                const int nx = cx + stepX[side];
                const int ny = cy + stepY[side];
                if (inside(nx, ny) && open[at(nx, ny)] && owner[at(nx, ny)] < 0)
                {
                    owner[at(nx, ny)] = owner[static_cast<std::size_t>(queue[i])];
                    queue.push_back(static_cast<int>(at(nx, ny)));
                }
            }
        }
        for (int y = 1; y < height - 1; ++y)
        {
            for (int x = 1; x < width - 1; ++x)
            {
                const int a = owner[at(x, y)];
                for (int side = 0; side < 4 && a >= 0; side += 2)
                {
                    const int b = owner[at(x + stepX[side], y + stepY[side])];
                    std::vector<int>& links = plan.rooms[static_cast<std::size_t>(a)].links;
                    if (b >= 0 && b != a && std::find(links.begin(), links.end(), b) == links.end())
                    {
                        links.push_back(b);
                        plan.rooms[static_cast<std::size_t>(b)].links.push_back(a);
                    }
                }
            }
        }
        markSteps(plan);
        if (round == 0)
        {
            int end = 0;
            for (int i = 1; i < count; ++i)
            {
                if (plan.rooms[static_cast<std::size_t>(i)].steps > plan.rooms[static_cast<std::size_t>(end)].steps)
                {
                    end = i;
                }
            }
            if (end == 0)
            {
                break;
            }
            std::swap(chambers[0], chambers[static_cast<std::size_t>(end)]);
        }
    }
    plan.complete = count >= roomCount;
    markTileRoles(plan);
}

// One try at a cave, from one seed.
void runCaveAttempt(const DungeonCaveSettings& settings, std::uint32_t seed, DungeonPlan& plan, DungeonTiles& tiles)
{
    Random random(seed);
    const int width = settings.width;
    const int height = settings.height;
    plan = DungeonPlan{};
    plan.seed = seed;
    tiles.width = width;
    tiles.height = height;
    const std::size_t total = static_cast<std::size_t>(width) * static_cast<std::size_t>(height);
    tiles.cells.assign(total, DungeonTile::Empty);
    tiles.doors.clear();
    const auto at = [&](int x, int y) { return static_cast<std::size_t>(y) * static_cast<std::size_t>(width) + static_cast<std::size_t>(x); };
    const auto inside = [&](int x, int y) { return x >= 1 && y >= 1 && x < width - 1 && y < height - 1; };

    // Rock at random, then smoothed. Outside the grid, and its outer ring, is rock.
    std::vector<char> open(total, 0);
    for (int y = 1; y < height - 1; ++y)
    {
        for (int x = 1; x < width - 1; ++x)
        {
            open[at(x, y)] = random.unit() >= settings.fill ? 1 : 0;
        }
    }
    std::vector<char> next(total, 0);
    for (int pass = 0; pass < settings.smooth; ++pass)
    {
        for (int y = 1; y < height - 1; ++y)
        {
            for (int x = 1; x < width - 1; ++x)
            {
                int rock = 0;
                for (int oy = -1; oy <= 1; ++oy)
                {
                    for (int ox = -1; ox <= 1; ++ox)
                    {
                        if ((ox != 0 || oy != 0) && (!inside(x + ox, y + oy) || !open[at(x + ox, y + oy)]))
                        {
                            ++rock;
                        }
                    }
                }
                next[at(x, y)] = open[at(x, y)] ? (rock >= 5 ? 0 : 1) : (rock >= 4 ? 0 : 1);
            }
        }
        open.swap(next);
    }

    // The parts that came out apart: each tile gets the number of its part.
    const int stepX[4] = {1, -1, 0, 0};
    const int stepY[4] = {0, 0, 1, -1};
    std::vector<int> part(total, -1);
    std::vector<std::vector<int>> parts;
    for (int y = 1; y < height - 1; ++y)
    {
        for (int x = 1; x < width - 1; ++x)
        {
            if (!open[at(x, y)] || part[at(x, y)] >= 0)
            {
                continue;
            }
            const int number = static_cast<int>(parts.size());
            std::vector<int> found{static_cast<int>(at(x, y))};
            part[at(x, y)] = number;
            for (std::size_t i = 0; i < found.size(); ++i)
            {
                const int cx = found[i] % width;
                const int cy = found[i] / width;
                for (int side = 0; side < 4; ++side)
                {
                    const int nx = cx + stepX[side];
                    const int ny = cy + stepY[side];
                    if (inside(nx, ny) && open[at(nx, ny)] && part[at(nx, ny)] < 0)
                    {
                        part[at(nx, ny)] = number;
                        found.push_back(static_cast<int>(at(nx, ny)));
                    }
                }
            }
            parts.push_back(std::move(found));
        }
    }
    if (parts.empty())
    {
        return;
    }
    int largest = 0;
    for (int i = 1; i < static_cast<int>(parts.size()); ++i)
    {
        if (parts[static_cast<std::size_t>(i)].size() > parts[static_cast<std::size_t>(largest)].size())
        {
            largest = i;
        }
    }
    // The largest is the cave. Each other part is joined to it by a tunnel with one bend,
    // from its tile nearest the cave, or filled in when it is too small to be worth one.
    std::vector<int> cave = parts[static_cast<std::size_t>(largest)];
    const int thick = settings.tunnelWidth;
    for (int i = 0; i < static_cast<int>(parts.size()); ++i)
    {
        const std::vector<int>& other = parts[static_cast<std::size_t>(i)];
        if (i == largest)
        {
            continue;
        }
        if (static_cast<int>(other.size()) < kLeastCave)
        {
            for (const int tile : other)
            {
                open[static_cast<std::size_t>(tile)] = 0;
            }
            continue;
        }
        int from = other[0];
        int to = cave[0];
        int best = width + height;
        for (const int a : other)
        {
            for (const int b : cave)
            {
                const int far = std::abs(a % width - b % width) + std::abs(a / width - b / width);
                if (far < best)
                {
                    best = far;
                    from = a;
                    to = b;
                }
            }
        }
        int x = from % width;
        int y = from / width;
        const int endX = to % width;
        const int endY = to / width;
        const bool alongFirst = random.below(2) == 0;
        for (int leg = 0; leg < 2; ++leg)
        {
            const bool along = (leg == 0) == alongFirst;
            while (along ? x != endX : y != endY)
            {
                if (along)
                {
                    x += endX > x ? 1 : -1;
                }
                else
                {
                    y += endY > y ? 1 : -1;
                }
                for (int oy = 0; oy < thick; ++oy)
                {
                    for (int ox = 0; ox < thick; ++ox)
                    {
                        const int cx = std::clamp(x - thick / 2 + ox, 1, width - 2);
                        const int cy = std::clamp(y - thick / 2 + oy, 1, height - 2);
                        if (!open[at(cx, cy)])
                        {
                            open[at(cx, cy)] = 1;
                            cave.push_back(static_cast<int>(at(cx, cy)));
                        }
                    }
                }
            }
        }
        cave.insert(cave.end(), other.begin(), other.end());
    }

    for (std::size_t i = 0; i < total; ++i)
    {
        tiles.cells[i] = open[i] ? DungeonTile::Floor : DungeonTile::Empty;
    }
    markTileWalls(tiles);

    planChambers(open, width, height, settings.roomCount, plan);
}

} // namespace

bool planCaveDungeon(const DungeonCaveSettings& asked, DungeonPlan& plan, DungeonTiles& tiles)
{
    DungeonCaveSettings settings = asked;
    settings.width = std::clamp(settings.width, kMinGrid, kMaxGrid);
    settings.height = std::clamp(settings.height, kMinGrid, kMaxGrid);
    settings.roomCount = std::clamp(settings.roomCount, 1, kMaxRooms);
    settings.fill = std::clamp(settings.fill, 0.3f, 0.6f);
    settings.smooth = std::clamp(settings.smooth, 0, 8);
    settings.tunnelWidth = std::clamp(settings.tunnelWidth, 1, 4);
    const int attempts = std::clamp(settings.attempts, 1, 1000);
    plan = DungeonPlan{};
    tiles = DungeonTiles{};
    bool any = false;
    for (int i = 0; i < attempts; ++i)
    {
        DungeonPlan tried;
        DungeonTiles drawn;
        runCaveAttempt(settings, settings.seed + static_cast<std::uint32_t>(i), tried, drawn);
        if (!any || tried.rooms.size() > plan.rooms.size())
        {
            plan = std::move(tried);
            tiles = std::move(drawn);
            any = true;
        }
        if (plan.complete)
        {
            break;
        }
    }
    return !plan.rooms.empty();
}

bool planTileDungeon(const DungeonTileSettings& asked, DungeonPlan& plan, DungeonTiles& tiles)
{
    DungeonTileSettings settings = asked;
    settings.width = std::clamp(settings.width, kMinGrid, kMaxGrid);
    settings.height = std::clamp(settings.height, kMinGrid, kMaxGrid);
    settings.roomCount = std::clamp(settings.roomCount, 1, kMaxRooms);
    settings.roomMin = std::clamp(settings.roomMin, 2, kMaxRoomCells);
    settings.roomMax = std::clamp(settings.roomMax, settings.roomMin, kMaxRoomCells);
    settings.corridorWidth = std::clamp(settings.corridorWidth, 1, 4);
    settings.loops = settings.loops >= 0.f ? std::min(settings.loops, 1.f) : 0.f;
    const int attempts = std::clamp(settings.attempts, 1, 1000);
    plan = DungeonPlan{};
    tiles = DungeonTiles{};
    bool any = false;
    for (int i = 0; i < attempts; ++i)
    {
        DungeonPlan tried;
        DungeonTiles drawn;
        runTileAttempt(settings, settings.seed + static_cast<std::uint32_t>(i), tried, drawn);
        if (!any || tried.rooms.size() > plan.rooms.size())
        {
            plan = std::move(tried);
            tiles = std::move(drawn);
            any = true;
        }
        if (plan.complete)
        {
            break;
        }
    }
    return !plan.rooms.empty();
}

bool dungeonEdgeOpen(const std::string& edge)
{
    if (edge.empty())
    {
        return false;
    }
    const char wall[] = "wall";
    bool isWall = edge.size() >= 4;
    for (std::size_t i = 0; isWall && i < 4; ++i)
    {
        isWall = std::tolower(static_cast<unsigned char>(edge[i])) == wall[i];
    }
    return !isWall;
}

namespace
{

constexpr int kMinPieceGrid = 2;
constexpr int kMaxPieceGrid = 64;

// What a wave function collapse goes by: how many things a cell can be, how likely each is,
// which of them may stand on each side of each (a row of bits for every side and thing: bit b
// of fits[side][a] says b may be the neighbour of a on that side), and which may have the
// rim of the grid on each side.
struct WfcRules
{
    int count = 0;
    int words = 0;
    std::vector<float> weight;
    std::vector<std::uint64_t> fits[4];
    std::vector<char> rim[4];

    void resize(int things)
    {
        count = things;
        words = (things + 63) / 64;
        weight.assign(static_cast<std::size_t>(things), 1.f);
        for (int side = 0; side < 4; ++side)
        {
            fits[side].assign(static_cast<std::size_t>(things) * static_cast<std::size_t>(words), 0);
            rim[side].assign(static_cast<std::size_t>(things), 0);
        }
    }
    void allow(int side, int a, int b)
    {
        fits[side][static_cast<std::size_t>(a) * static_cast<std::size_t>(words) + static_cast<std::size_t>(b / 64)] |= 1ull << (b % 64);
    }
};

// Every cell starts able to be anything; the cell with the fewest left is given one, by
// weight, and its neighbours lose what no longer fits beside it, and theirs in turn. `out`
// is what each cell came to be, row after row. False when a cell is left with nothing.
bool solveWfc(const WfcRules& rules, int width, int height, Random& random, std::vector<int>& out)
{
    const int cells = width * height;
    const int count = rules.count;
    const std::size_t words = static_cast<std::size_t>(rules.words);
    // What each cell can still be, a row of bits a cell.
    std::vector<std::uint64_t> can(static_cast<std::size_t>(cells) * words, 0);
    for (int cell = 0; cell < cells; ++cell)
    {
        for (int v = 0; v < count; ++v)
        {
            can[static_cast<std::size_t>(cell) * words + static_cast<std::size_t>(v / 64)] |= 1ull << (v % 64);
        }
    }
    std::vector<int> left(static_cast<std::size_t>(cells), count);
    std::vector<int> queue;
    std::vector<char> queued(static_cast<std::size_t>(cells), 0);
    const auto may = [&](int cell, int v) {
        return (can[static_cast<std::size_t>(cell) * words + static_cast<std::size_t>(v / 64)] >> (v % 64) & 1ull) != 0;
    };
    const auto ban = [&](int cell, int v) {
        if (may(cell, v))
        {
            can[static_cast<std::size_t>(cell) * words + static_cast<std::size_t>(v / 64)] &= ~(1ull << (v % 64));
            --left[static_cast<std::size_t>(cell)];
            if (!queued[static_cast<std::size_t>(cell)])
            {
                queued[static_cast<std::size_t>(cell)] = 1;
                queue.push_back(cell);
            }
        }
    };
    std::vector<std::uint64_t> shown(words, 0);
    const auto settle = [&]() {
        while (!queue.empty())
        {
            const int cell = queue.back();
            queue.pop_back();
            queued[static_cast<std::size_t>(cell)] = 0;
            if (left[static_cast<std::size_t>(cell)] == 0)
            {
                return false;
            }
            for (int side = 0; side < 4; ++side)
            {
                const int nx = cell % width + dx(static_cast<DungeonSide>(side));
                const int nz = cell / width + dz(static_cast<DungeonSide>(side));
                if (nx < 0 || nz < 0 || nx >= width || nz >= height)
                {
                    continue;
                }
                // What may stand on that side of anything the cell can still be.
                std::fill(shown.begin(), shown.end(), 0ull);
                for (int v = 0; v < count; ++v)
                {
                    if (may(cell, v))
                    {
                        const std::uint64_t* row = &rules.fits[side][static_cast<std::size_t>(v) * words];
                        for (std::size_t w = 0; w < words; ++w)
                        {
                            shown[w] |= row[w];
                        }
                    }
                }
                const int next = nz * width + nx;
                for (int v = 0; v < count; ++v)
                {
                    if (may(next, v) && !(shown[static_cast<std::size_t>(v / 64)] >> (v % 64) & 1ull))
                    {
                        ban(next, v);
                    }
                }
                if (left[static_cast<std::size_t>(next)] == 0)
                {
                    return false;
                }
            }
        }
        return true;
    };

    // The rim of the grid.
    for (int cell = 0; cell < cells; ++cell)
    {
        for (int side = 0; side < 4; ++side)
        {
            const int nx = cell % width + dx(static_cast<DungeonSide>(side));
            const int nz = cell / width + dz(static_cast<DungeonSide>(side));
            if (nx >= 0 && nz >= 0 && nx < width && nz < height)
            {
                continue;
            }
            for (int v = 0; v < count; ++v)
            {
                if (!rules.rim[side][static_cast<std::size_t>(v)])
                {
                    ban(cell, v);
                }
            }
        }
        if (left[static_cast<std::size_t>(cell)] == 0)
        {
            return false;
        }
    }
    if (!settle())
    {
        return false;
    }
    for (;;)
    {
        // The cell with the fewest left to choose from; of several, one at random.
        int best = -1;
        int ties = 0;
        for (int cell = 0; cell < cells; ++cell)
        {
            const int has = left[static_cast<std::size_t>(cell)];
            if (has <= 1)
            {
                continue;
            }
            if (best < 0 || has < left[static_cast<std::size_t>(best)])
            {
                best = cell;
                ties = 1;
            }
            else if (has == left[static_cast<std::size_t>(best)] && random.below(++ties) == 0)
            {
                best = cell;
            }
        }
        if (best < 0)
        {
            break;
        }
        float sum = 0.f;
        for (int v = 0; v < count; ++v)
        {
            sum += may(best, v) ? rules.weight[static_cast<std::size_t>(v)] : 0.f;
        }
        float pick = random.unit() * sum;
        int taken = -1;
        for (int v = 0; v < count; ++v)
        {
            if (!may(best, v))
            {
                continue;
            }
            taken = v;
            pick -= rules.weight[static_cast<std::size_t>(v)];
            if (pick < 0.f)
            {
                break;
            }
        }
        for (int v = 0; v < count; ++v)
        {
            if (v != taken)
            {
                ban(best, v);
            }
        }
        if (!settle())
        {
            return false;
        }
    }
    out.assign(static_cast<std::size_t>(cells), 0);
    for (int cell = 0; cell < cells; ++cell)
    {
        for (int v = 0; v < count; ++v)
        {
            if (may(cell, v))
            {
                out[static_cast<std::size_t>(cell)] = v;
                break;
            }
        }
    }
    return true;
}

// A piece at a turn: what is on each side of the cell, as numbers of side names.
struct PieceVariant
{
    int piece;
    int turns;
    int side[4];
    float weight;
};

// One try at a level of pieces, from one seed. False when a cell is left with no piece that
// fits, or the level has no cell to walk on.
bool runPieceAttempt(
    const std::vector<PieceVariant>& variants,
    const std::vector<char>& open,
    int border,
    const DungeonPieceSettings& settings,
    std::uint32_t seed,
    DungeonPlan& plan,
    DungeonPieces& out)
{
    Random random(seed);
    const int width = settings.width;
    const int height = settings.height;
    const int cells = width * height;
    const int count = static_cast<int>(variants.size());
    plan = DungeonPlan{};
    plan.seed = seed;
    out.width = width;
    out.height = height;
    out.cells.assign(static_cast<std::size_t>(cells), DungeonPieceCell{});

    // Two variants may stand side by side where the sides that touch have the same name.
    WfcRules rules;
    rules.resize(count);
    for (int a = 0; a < count; ++a)
    {
        rules.weight[static_cast<std::size_t>(a)] = variants[static_cast<std::size_t>(a)].weight;
        for (int side = 0; side < 4; ++side)
        {
            rules.rim[side][static_cast<std::size_t>(a)] = variants[static_cast<std::size_t>(a)].side[side] == border ? 1 : 0;
            for (int b = 0; b < count; ++b)
            {
                if (variants[static_cast<std::size_t>(a)].side[side] == variants[static_cast<std::size_t>(b)].side[(side + 2) & 3])
                {
                    rules.allow(side, a, b);
                }
            }
        }
    }
    std::vector<int> made;
    if (!solveWfc(rules, width, height, random, made))
    {
        return false;
    }

    // What came out, and which sides of each cell can be walked through.
    for (int cell = 0; cell < cells; ++cell)
    {
        const PieceVariant& variant = variants[static_cast<std::size_t>(made[static_cast<std::size_t>(cell)])];
        out.cells[static_cast<std::size_t>(cell)].piece = variant.piece;
        out.cells[static_cast<std::size_t>(cell)].turns = variant.turns;
    }
    const auto through = [&](int cell, int side) {
        const int nx = cell % width + dx(static_cast<DungeonSide>(side));
        const int nz = cell / width + dz(static_cast<DungeonSide>(side));
        const PieceVariant& variant = variants[static_cast<std::size_t>(made[static_cast<std::size_t>(cell)])];
        return nx >= 0 && nz >= 0 && nx < width && nz < height && open[static_cast<std::size_t>(variant.side[side])] ? nz * width + nx : -1;
    };
    // The groups of cells one can walk between, and the largest of them.
    std::vector<int> group(static_cast<std::size_t>(cells), -1);
    std::vector<int> main;
    int groups = 0;
    for (int cell = 0; cell < cells; ++cell)
    {
        if (group[static_cast<std::size_t>(cell)] >= 0 || out.cells[static_cast<std::size_t>(cell)].piece < 0)
        {
            continue;
        }
        std::vector<int> found{cell};
        group[static_cast<std::size_t>(cell)] = groups;
        for (std::size_t i = 0; i < found.size(); ++i)
        {
            for (int side = 0; side < 4; ++side)
            {
                const int next = through(found[i], side);
                if (next >= 0 && group[static_cast<std::size_t>(next)] < 0)
                {
                    group[static_cast<std::size_t>(next)] = groups;
                    found.push_back(next);
                }
            }
        }
        ++groups;
        // A piece alone with no way out of it is scenery, not somewhere to walk.
        const bool walkable = found.size() > 1 || std::any_of(std::begin(variants[static_cast<std::size_t>(made[static_cast<std::size_t>(cell)])].side),
                                                             std::end(variants[static_cast<std::size_t>(made[static_cast<std::size_t>(cell)])].side),
                                                             [&](int name) { return open[static_cast<std::size_t>(name)] != 0; });
        if (walkable && found.size() > main.size())
        {
            main = std::move(found);
        }
    }
    if (main.empty())
    {
        return false;
    }
    // How far every cell of the group is from one of them, walking.
    const auto walk = [&](int from, std::vector<int>& order) {
        std::vector<int> far(static_cast<std::size_t>(cells), -1);
        order.assign(1, from);
        far[static_cast<std::size_t>(from)] = 0;
        for (std::size_t i = 0; i < order.size(); ++i)
        {
            for (int side = 0; side < 4; ++side)
            {
                const int next = through(order[i], side);
                if (next >= 0 && far[static_cast<std::size_t>(next)] < 0)
                {
                    far[static_cast<std::size_t>(next)] = far[static_cast<std::size_t>(order[i])] + 1;
                    order.push_back(next);
                }
            }
        }
        return far;
    };
    // The start: the start piece if the group has one, at an end of the group either way.
    std::vector<int> order;
    const std::vector<int> fromFirst = walk(main.front(), order);
    int start = -1;
    for (int pass = 0; pass < 2 && start < 0; ++pass)
    {
        for (const int cell : order)
        {
            const bool wanted = pass == 1 || out.cells[static_cast<std::size_t>(cell)].piece == settings.startPiece;
            if (wanted && (start < 0 || fromFirst[static_cast<std::size_t>(cell)] > fromFirst[static_cast<std::size_t>(start)]))
            {
                start = cell;
            }
        }
    }
    walk(start, order);
    for (std::size_t i = 0; i < order.size(); ++i)
    {
        const int cell = order[i];
        out.cells[static_cast<std::size_t>(cell)].room = static_cast<int>(i);
        DungeonRoom room;
        room.shape = out.cells[static_cast<std::size_t>(cell)].piece;
        room.turns = out.cells[static_cast<std::size_t>(cell)].turns;
        room.x = cell % width;
        room.z = cell / width;
        plan.rooms.push_back(std::move(room));
    }
    for (std::size_t i = 0; i < order.size(); ++i)
    {
        for (int side = 0; side < 4; ++side)
        {
            const int next = through(order[i], side);
            if (next < 0)
            {
                continue;
            }
            const int other = out.cells[static_cast<std::size_t>(next)].room;
            plan.rooms[i].links.push_back(other);
            if (other > static_cast<int>(i))
            {
                plan.doorways.push_back({static_cast<int>(i), other, order[i] % width, order[i] / width, static_cast<DungeonSide>(side), 0});
            }
        }
    }
    markSteps(plan);
    plan.rooms[0].role = DungeonRole::Start;
    if (plan.rooms.size() > 1)
    {
        // The end: the farthest room, or the farthest that is the end piece.
        std::size_t end = 0;
        for (int pass = 0; pass < 2 && end == 0; ++pass)
        {
            for (std::size_t i = 1; i < plan.rooms.size(); ++i)
            {
                const bool wanted = pass == 1 || plan.rooms[i].shape == settings.endPiece;
                if (wanted && (end == 0 || plan.rooms[i].steps > plan.rooms[end].steps))
                {
                    end = i;
                }
            }
        }
        plan.rooms[end].role = DungeonRole::End;
    }
    plan.complete = static_cast<int>(plan.rooms.size()) >= settings.roomCount;
    return true;
}

} // namespace

bool planPieceDungeon(
    const std::vector<DungeonPiece>& pieces,
    const DungeonPieceSettings& asked,
    DungeonPlan& plan,
    DungeonPieces& out)
{
    DungeonPieceSettings settings = asked;
    settings.width = std::clamp(settings.width, kMinPieceGrid, kMaxPieceGrid);
    settings.height = std::clamp(settings.height, kMinPieceGrid, kMaxPieceGrid);
    settings.roomCount = std::clamp(settings.roomCount, 1, kMaxRooms);
    const int attempts = std::clamp(settings.attempts, 1, 1000);
    plan = DungeonPlan{};
    out = DungeonPieces{};

    // The names of sides as numbers: 0 is the blank one.
    std::vector<std::string> names{std::string()};
    const auto number = [&](const std::string& name) {
        const auto found = std::find(names.begin(), names.end(), name);
        if (found != names.end())
        {
            return static_cast<int>(found - names.begin());
        }
        names.push_back(name);
        return static_cast<int>(names.size()) - 1;
    };
    // Each piece at each turn that looks different: a quarter turn takes each side to the next.
    std::vector<PieceVariant> variants;
    for (std::size_t p = 0; p < pieces.size(); ++p)
    {
        const DungeonPiece& piece = pieces[p];
        if (!(piece.weight > 0.f))
        {
            continue;
        }
        const std::size_t first = variants.size();
        for (int turns = 0; turns < 4; ++turns)
        {
            PieceVariant variant{static_cast<int>(p), turns, {0, 0, 0, 0}, 0.f};
            for (int side = 0; side < 4; ++side)
            {
                variant.side[(side + turns) & 3] = number(piece.edges[side]);
            }
            bool twice = false;
            for (std::size_t v = first; v < variants.size(); ++v)
            {
                twice = twice || std::equal(std::begin(variant.side), std::end(variant.side), std::begin(variants[v].side));
            }
            if (!twice)
            {
                variants.push_back(variant);
            }
        }
        for (std::size_t v = first; v < variants.size(); ++v)
        {
            variants[v].weight = piece.weight / static_cast<float>(variants.size() - first);
        }
    }
    if (variants.empty())
    {
        return false;
    }
    if (settings.emptyWeight > 0.f)
    {
        variants.push_back(PieceVariant{-1, 0, {0, 0, 0, 0}, settings.emptyWeight});
    }
    const int border = number(settings.border);
    std::vector<char> open(names.size(), 0);
    for (std::size_t i = 0; i < names.size(); ++i)
    {
        open[i] = dungeonEdgeOpen(names[i]) ? 1 : 0;
    }

    bool any = false;
    for (int i = 0; i < attempts; ++i)
    {
        DungeonPlan tried;
        DungeonPieces drawn;
        if (!runPieceAttempt(variants, open, border, settings, settings.seed + static_cast<std::uint32_t>(i), tried, drawn))
        {
            continue;
        }
        if (!any || tried.rooms.size() > plan.rooms.size())
        {
            plan = std::move(tried);
            out = std::move(drawn);
            any = true;
        }
        if (plan.complete)
        {
            break;
        }
    }
    return any;
}

bool planLearnedDungeon(
    const std::vector<int>& sample,
    int sampleWidth,
    int sampleHeight,
    const DungeonLearnSettings& asked,
    DungeonPlan& plan,
    DungeonTiles& tiles,
    std::vector<int>& cells)
{
    // The side of a pattern, in tiles.
    constexpr int kPattern = 3;
    plan = DungeonPlan{};
    tiles = DungeonTiles{};
    cells.clear();
    if (sampleWidth < kPattern || sampleHeight < kPattern ||
        sample.size() != static_cast<std::size_t>(sampleWidth) * static_cast<std::size_t>(sampleHeight))
    {
        return false;
    }
    DungeonLearnSettings settings = asked;
    settings.width = std::clamp(settings.width, kMinGrid, kMaxGrid);
    settings.height = std::clamp(settings.height, kMinGrid, kMaxGrid);
    settings.roomCount = std::clamp(settings.roomCount, 1, kMaxRooms);
    const int attempts = std::clamp(settings.attempts, 1, 1000);

    // Every block of three by three tiles of the example is a pattern, each kept once with
    // how often it comes up, and whether it lies against each side of the example.
    struct Pattern
    {
        int tile[kPattern * kPattern];
        float times = 0.f;
        bool rim[4] = {false, false, false, false};
    };
    std::vector<Pattern> patterns;
    for (int y = 0; y + kPattern <= sampleHeight; ++y)
    {
        for (int x = 0; x + kPattern <= sampleWidth; ++x)
        {
            Pattern made;
            for (int py = 0; py < kPattern; ++py)
            {
                for (int px = 0; px < kPattern; ++px)
                {
                    const int value = sample[static_cast<std::size_t>(y + py) * static_cast<std::size_t>(sampleWidth) + static_cast<std::size_t>(x + px)];
                    made.tile[py * kPattern + px] = value < -1 ? -1 : value;
                }
            }
            auto found = std::find_if(patterns.begin(), patterns.end(), [&](const Pattern& other) {
                return std::equal(std::begin(made.tile), std::end(made.tile), std::begin(other.tile));
            });
            if (found == patterns.end())
            {
                patterns.push_back(made);
                found = patterns.end() - 1;
            }
            found->times += 1.f;
            found->rim[static_cast<int>(DungeonSide::West)] |= x == 0;
            found->rim[static_cast<int>(DungeonSide::East)] |= x + kPattern == sampleWidth;
            found->rim[static_cast<int>(DungeonSide::South)] |= y == 0;
            found->rim[static_cast<int>(DungeonSide::North)] |= y + kPattern == sampleHeight;
        }
    }
    // A pattern may stand one tile to a side of another where the two say the same of the
    // tiles they share. North is up the map (+y), east to the right (+x).
    const int count = static_cast<int>(patterns.size());
    WfcRules rules;
    rules.resize(count);
    for (int a = 0; a < count; ++a)
    {
        rules.weight[static_cast<std::size_t>(a)] = patterns[static_cast<std::size_t>(a)].times;
        for (int side = 0; side < 4; ++side)
        {
            rules.rim[side][static_cast<std::size_t>(a)] = patterns[static_cast<std::size_t>(a)].rim[side] ? 1 : 0;
            const int ox = dx(static_cast<DungeonSide>(side));
            const int oy = dz(static_cast<DungeonSide>(side));
            for (int b = 0; b < count; ++b)
            {
                bool agree = true;
                for (int py = 0; py < kPattern && agree; ++py)
                {
                    for (int px = 0; px < kPattern && agree; ++px)
                    {
                        // The tile of a at (px, py) is the tile of b at (px - ox, py - oy).
                        const int bx = px - ox;
                        const int by = py - oy;
                        if (bx >= 0 && by >= 0 && bx < kPattern && by < kPattern)
                        {
                            agree = patterns[static_cast<std::size_t>(a)].tile[py * kPattern + px] ==
                                    patterns[static_cast<std::size_t>(b)].tile[by * kPattern + bx];
                        }
                    }
                }
                if (agree)
                {
                    rules.allow(side, a, b);
                }
            }
        }
    }

    const int width = settings.width;
    const int height = settings.height;
    // A pattern for every tile but the last two of a row and of a column, which the
    // patterns before them cover.
    const int across = width - kPattern + 1;
    const int up = height - kPattern + 1;
    const std::size_t total = static_cast<std::size_t>(width) * static_cast<std::size_t>(height);
    // A cell's number says how its tile is laid as well (Tilemap::kFlipX and the others): a
    // floor tile turned round is floor all the same, and so is one listed with those bits.
    const auto walkable = [&](int value) {
        const int tile = Tilemap::tileOf(value);
        return tile >= 0 && std::any_of(settings.walkable.begin(), settings.walkable.end(), [tile](int listed) {
                   return Tilemap::tileOf(listed) == tile;
               });
    };
    bool any = false;
    for (int i = 0; i < attempts; ++i)
    {
        const std::uint32_t seed = settings.seed + static_cast<std::uint32_t>(i);
        Random random(seed);
        std::vector<int> made;
        if (!solveWfc(rules, across, up, random, made))
        {
            continue;
        }
        std::vector<int> drawn(total, -1);
        for (int y = 0; y < height; ++y)
        {
            for (int x = 0; x < width; ++x)
            {
                const int px = std::min(x, across - 1);
                const int py = std::min(y, up - 1);
                const Pattern& pattern = patterns[static_cast<std::size_t>(made[static_cast<std::size_t>(py * across + px)])];
                drawn[static_cast<std::size_t>(y * width + x)] = pattern.tile[(y - py) * kPattern + (x - px)];
            }
        }
        // The largest piece of floor, off the outer ring: that is where the rooms are.
        std::vector<char> seen(total, 0);
        std::vector<int> largest;
        for (int y = 1; y < height - 1; ++y)
        {
            for (int x = 1; x < width - 1; ++x)
            {
                const int first = y * width + x;
                if (!walkable(drawn[static_cast<std::size_t>(first)]) || seen[static_cast<std::size_t>(first)])
                {
                    continue;
                }
                std::vector<int> found{first};
                seen[static_cast<std::size_t>(first)] = 1;
                for (std::size_t k = 0; k < found.size(); ++k)
                {
                    const int cx = found[k] % width;
                    const int cy = found[k] / width;
                    const int around[4][2] = {{cx + 1, cy}, {cx - 1, cy}, {cx, cy + 1}, {cx, cy - 1}};
                    for (const auto& to : around)
                    {
                        const int next = to[1] * width + to[0];
                        if (to[0] >= 1 && to[1] >= 1 && to[0] < width - 1 && to[1] < height - 1 &&
                            walkable(drawn[static_cast<std::size_t>(next)]) && !seen[static_cast<std::size_t>(next)])
                        {
                            seen[static_cast<std::size_t>(next)] = 1;
                            found.push_back(next);
                        }
                    }
                }
                if (found.size() > largest.size())
                {
                    largest = std::move(found);
                }
            }
        }
        if (largest.empty())
        {
            continue;
        }
        std::vector<char> open(total, 0);
        for (const int tile : largest)
        {
            open[static_cast<std::size_t>(tile)] = 1;
        }
        DungeonPlan tried;
        tried.seed = seed;
        planChambers(open, width, height, settings.roomCount, tried);
        if (tried.rooms.empty() || (any && tried.rooms.size() <= plan.rooms.size()))
        {
            continue;
        }
        plan = std::move(tried);
        any = true;
        tiles.width = width;
        tiles.height = height;
        tiles.doors.clear();
        tiles.cells.assign(total, DungeonTile::Empty);
        cells = drawn;
        for (std::size_t t = 0; t < total; ++t)
        {
            tiles.cells[t] = walkable(cells[t]) ? DungeonTile::Floor : (cells[t] >= 0 ? DungeonTile::Wall : DungeonTile::Empty);
        }
        if (plan.complete)
        {
            break;
        }
    }
    return any;
}

void planDungeonMission(DungeonPlan& plan, int locks, std::uint32_t seed)
{
    plan.locks.clear();
    plan.keyRooms.clear();
    int farthest = 0;
    for (DungeonRoom& room : plan.rooms)
    {
        room.zone = 0;
        farthest = std::max(farthest, room.steps);
    }
    const int keys = std::clamp(locks, 0, farthest);
    if (keys == 0)
    {
        return;
    }
    const int count = static_cast<int>(plan.rooms.size());
    // Bands of steps, as even as they come: every zone has a room, since there is a room at
    // every number of steps up to the farthest.
    for (DungeonRoom& room : plan.rooms)
    {
        room.zone = room.steps <= 0 ? 0 : std::min(keys, room.steps * (keys + 1) / (farthest + 1));
        if (room.role == DungeonRole::End)
        {
            room.zone = keys;
        }
    }
    for (int i = 0; i < count; ++i)
    {
        const DungeonRoom& room = plan.rooms[static_cast<std::size_t>(i)];
        for (const int other : room.links)
        {
            const int zone = plan.rooms[static_cast<std::size_t>(other)].zone;
            if (other > i && zone != room.zone)
            {
                plan.locks.push_back({i, other, std::max(zone, room.zone)});
            }
        }
    }

    Random random(seed ^ 0xA5A5F00Du);
    for (int key = 1; key <= keys; ++key)
    {
        // The rooms the keys before this one reach, and of them the zone nearest the lock
        // that has any (moving the end room may have emptied one).
        int zone = 0;
        for (const DungeonRoom& room : plan.rooms)
        {
            zone = room.zone < key ? std::max(zone, room.zone) : zone;
        }
        // How far each of those rooms is, through those rooms, from a way this key opens.
        std::vector<int> far(static_cast<std::size_t>(count), -1);
        std::vector<int> queue;
        for (const DungeonLock& lock : plan.locks)
        {
            if (lock.key != key)
            {
                continue;
            }
            const int near = plan.rooms[static_cast<std::size_t>(lock.a)].zone < key ? lock.a : lock.b;
            if (plan.rooms[static_cast<std::size_t>(near)].zone < key && far[static_cast<std::size_t>(near)] < 0)
            {
                far[static_cast<std::size_t>(near)] = 0;
                queue.push_back(near);
            }
        }
        for (std::size_t i = 0; i < queue.size(); ++i)
        {
            for (const int next : plan.rooms[static_cast<std::size_t>(queue[i])].links)
            {
                if (plan.rooms[static_cast<std::size_t>(next)].zone < key && far[static_cast<std::size_t>(next)] < 0)
                {
                    far[static_cast<std::size_t>(next)] = far[static_cast<std::size_t>(queue[i])] + 1;
                    queue.push_back(next);
                }
            }
        }
        std::vector<int> best;
        int bestScore = 0;
        for (int i = 0; i < count; ++i)
        {
            const DungeonRoom& room = plan.rooms[static_cast<std::size_t>(i)];
            if (room.zone != zone)
            {
                continue;
            }
            int ways = 0;
            for (const int other : room.links)
            {
                ways += plan.rooms[static_cast<std::size_t>(other)].zone < key ? 1 : 0;
            }
            const int score = std::max(far[static_cast<std::size_t>(i)], 0) * 4 + (ways <= 1 ? 2 : 0) -
                              (room.role == DungeonRole::Start ? 1000 : 0);
            if (best.empty() || score > bestScore)
            {
                best.clear();
                bestScore = score;
            }
            if (score == bestScore)
            {
                best.push_back(i);
            }
        }
        plan.keyRooms.push_back(best.empty() ? 0 : best[static_cast<std::size_t>(random.below(static_cast<int>(best.size())))]);
    }
}

DungeonBuilder::DungeonBuilder() : NodeObject(NodeObjectKind::DungeonBuilder) {}

void DungeonBuilder::setCellSize(float metres)
{
    m_cellSize = metres >= 0.1f ? std::min(metres, 1000.f) : (metres < 0.1f ? 0.1f : 4.f);
}

void DungeonBuilder::setRoomCount(int count)
{
    m_roomCount = std::clamp(count, 1, kMaxRooms);
}

void DungeonBuilder::setAttempts(int attempts)
{
    m_attempts = std::clamp(attempts, 1, 1000);
}

void DungeonBuilder::setRooms(std::vector<DungeonRoomEntry> rooms)
{
    for (DungeonRoomEntry& room : rooms)
    {
        room.width = std::clamp(room.width, 1, kMaxRoomCells);
        room.depth = std::clamp(room.depth, 1, kMaxRoomCells);
        room.weight = room.weight >= 0.f ? std::min(room.weight, 1000.f) : 0.f;
    }
    m_rooms = std::move(rooms);
}

void DungeonBuilder::setFloors(int floors)
{
    m_floors = std::clamp(floors, 1, 16);
}

void DungeonBuilder::setFloorHeight(float metres)
{
    m_floorHeight = metres > 0.1f && metres < 1000.f ? metres : 4.f;
}

void DungeonBuilder::setWallPrefix(std::string prefix)
{
    m_wallPrefix = prefix.empty() ? "Wall" : std::move(prefix);
}

void DungeonBuilder::setDoorPrefix(std::string prefix)
{
    m_doorPrefix = prefix.empty() ? "Door" : std::move(prefix);
}

namespace
{

// The child of a node that holds what a builder made there, or null.
Node* generatedUnder(const Node* parent)
{
    if (!parent)
    {
        return nullptr;
    }
    for (const auto& child : parent->children())
    {
        if (child && child->name() == kContainerName)
        {
            return child.get();
        }
    }
    return nullptr;
}

} // namespace

Node* DungeonBuilder::container() const
{
    return generatedUnder(node());
}

void DungeonBuilder::setGridSize(int width, int height)
{
    m_gridWidth = std::clamp(width, kMinGrid, kMaxGrid);
    // A Tilemap holds so many tiles and no more.
    m_gridHeight = std::clamp(height, kMinGrid, m_tiles3d ? kMaxGrid : std::min(kMaxGrid, kMaxTiles / m_gridWidth));
}

void DungeonBuilder::setRoomSize(int least, int most)
{
    m_roomMin = std::clamp(least, 2, kMaxRoomCells);
    m_roomMax = std::clamp(most, m_roomMin, kMaxRoomCells);
}

void DungeonBuilder::setCorridorWidth(int tiles)
{
    m_corridorWidth = std::clamp(tiles, 1, 4);
}

void DungeonBuilder::setLoops(float chance)
{
    m_loops = chance >= 0.f ? std::min(chance, 1.f) : 0.f;
}

void DungeonBuilder::setCaveFill(float fill)
{
    m_caveFill = std::clamp(fill, 0.3f, 0.6f);
}

void DungeonBuilder::setCaveSmooth(int passes)
{
    m_caveSmooth = std::clamp(passes, 0, 8);
}

void DungeonBuilder::setSampleName(std::string name)
{
    m_sampleName = name.empty() ? "Sample" : std::move(name);
}

void DungeonBuilder::setWalkableTiles(std::vector<int> tiles)
{
    tiles.erase(std::remove_if(tiles.begin(), tiles.end(), [](int tile) { return tile < 0; }), tiles.end());
    if (tiles.size() > 256)
    {
        tiles.resize(256);
    }
    m_walkable = std::move(tiles);
}

Tilemap* DungeonBuilder::sampleTilemap() const
{
    const Node* self = node();
    if (!self)
    {
        return nullptr;
    }
    for (const auto& child : self->children())
    {
        if (!child || child->name() != m_sampleName)
        {
            continue;
        }
        for (const auto& object : child->objects())
        {
            if (Tilemap* map = object ? object->asTilemap() : nullptr)
            {
                return map;
            }
        }
    }
    return nullptr;
}

void DungeonBuilder::setPieceGrid(int width, int height)
{
    m_pieceWidth = std::clamp(width, kMinPieceGrid, kMaxPieceGrid);
    m_pieceHeight = std::clamp(height, kMinPieceGrid, kMaxPieceGrid);
}

void DungeonBuilder::setEdgePrefix(std::string prefix)
{
    m_edgePrefix = prefix.empty() ? "Edge" : std::move(prefix);
}

void DungeonBuilder::setEmptyWeight(float weight)
{
    m_emptyWeight = weight >= 0.f ? std::min(weight, 1000.f) : 0.f;
}

void DungeonBuilder::setWallThickness(float metres)
{
    m_wallThickness = metres >= 0.01f ? std::min(metres, 1000.f) : (metres < 0.01f ? 0.01f : 1.f);
}

Tilemap* DungeonBuilder::tilemap() const
{
    const Node* self = node();
    if (!self)
    {
        return nullptr;
    }
    for (const auto& object : self->objects())
    {
        if (Tilemap* map = object ? object->asTilemap() : nullptr)
        {
            return map;
        }
    }
    for (const auto& child : self->children())
    {
        // The example the Learned model reads is not what it draws on.
        if (!child || (m_model == DungeonModel::Learned && child->name() == m_sampleName))
        {
            continue;
        }
        for (const auto& object : child->objects())
        {
            if (Tilemap* map = object ? object->asTilemap() : nullptr)
            {
                return map;
            }
        }
    }
    return nullptr;
}

std::uint32_t DungeonBuilder::pickSeed() const
{
    if (!m_randomSeed)
    {
        return m_seed;
    }
    const auto now = std::chrono::steady_clock::now().time_since_epoch().count();
    return static_cast<std::uint32_t>(now ^ (now >> 32));
}

void DungeonBuilder::clear(Scene& scene)
{
    // What the Tiles model built is under the tilemap's node, which may be a child.
    const Tilemap* map = tilemap();
    const Node* parents[2] = {node(), map ? map->node() : nullptr};
    for (const Node* parent : parents)
    {
        while (Node* built = generatedUnder(parent))
        {
            if (!scene.destroyNode(built))
            {
                break;
            }
        }
    }
    if (onTilemap() && map)
    {
        // The tiles it drew go too; the map keeps its size and its sheet.
        Tilemap* drawn = tilemap();
        drawn->setCells(std::vector<int>(drawn->cells().size(), -1));
    }
    m_plan = DungeonPlan{};
    m_tiles = DungeonTiles{};
    m_pieces = DungeonPieces{};
    m_points.clear();
    m_spawned.clear();
}

namespace
{

// A node of a room prefab that may be a spawn point: its name, where it is in the room's own
// space and the way its +Z points.
struct Marker
{
    std::string name;
    vector3 position;
    float yaw = 0.f;
};

void collectMarkers(const nlohmann::json& node, const Matrix4& parent, bool root, std::vector<Marker>& out)
{
    if (!node.is_object())
    {
        return;
    }
    const auto vec = [&](const char* key, const vector3& fallback) {
        if (node.contains(key) && node[key].is_array() && node[key].size() >= 3 && node[key][0].is_number() &&
            node[key][1].is_number() && node[key][2].is_number())
        {
            return vector3{node[key][0].get<float>(), node[key][1].get<float>(), node[key][2].get<float>()};
        }
        return fallback;
    };
    Matrix4 world = parent;
    if (!root)
    {
        world = parent * Matrix4::translation(vec("position", vector3{})) *
                Matrix4::rotation(quaternion::fromEulerYXZ(vec("rotation", vector3{}))) *
                Matrix4::scale(vec("scale", vector3{1.f, 1.f, 1.f}));
        Marker marker;
        marker.name = node.value("name", std::string());
        marker.position = vector3{world.m[12], world.m[13], world.m[14]};
        marker.yaw = std::atan2(world.m[8], world.m[10]) * 57.2957795f;
        out.push_back(std::move(marker));
    }
    if (node.contains("children") && node["children"].is_array())
    {
        for (const auto& child : node["children"])
        {
            collectMarkers(child, world, false, out);
        }
    }
}

bool startsWith(const std::string& text, const std::string& prefix)
{
    return text.size() >= prefix.size() && text.compare(0, prefix.size(), prefix) == 0;
}

} // namespace

void populateDungeon(
    const DungeonPlan& plan,
    const std::vector<DungeonPoint>& points,
    const std::vector<DungeonSpawnRule>& rules,
    std::uint32_t seed,
    std::vector<DungeonSpawn>& out,
    const DungeonPopulateOptions& options)
{
    out.clear();
    if (plan.rooms.empty() || points.empty() || rules.empty())
    {
        return;
    }
    // Its own run of numbers, so what is put in a level never changes the level.
    Random random(seed ^ 0x51ED270Bu);
    int farthest = 0;
    for (const DungeonRoom& room : plan.rooms)
    {
        farthest = std::max(farthest, room.steps);
    }
    std::vector<int> order(points.size());
    for (std::size_t i = 0; i < order.size(); ++i)
    {
        order[i] = static_cast<int>(i);
    }
    for (std::size_t i = order.size() - 1; i > 0; --i)
    {
        std::swap(order[i], order[static_cast<std::size_t>(random.below(static_cast<int>(i) + 1))]);
    }
    std::vector<int> total(rules.size(), 0);
    std::unordered_map<std::uint64_t, int> inRoom;
    std::vector<int> may;
    std::vector<char> held(points.size(), 0);
    for (const int index : options.taken)
    {
        if (index >= 0 && index < static_cast<int>(points.size()))
        {
            held[static_cast<std::size_t>(index)] = 1;
        }
    }
    // What each room has left to spend, worked out when a rule first asks.
    const bool budgeted = options.budget > 0.f;
    std::vector<float> purses(plan.rooms.size(), -1.f);
    const auto leftIn = [&](int room) -> float& {
        float& value = purses[static_cast<std::size_t>(room)];
        if (value < 0.f)
        {
            value = options.budget;
            if (options.budgetFar >= 0.f && farthest > 0)
            {
                value += (options.budgetFar - options.budget) * static_cast<float>(plan.rooms[static_cast<std::size_t>(room)].steps) /
                         static_cast<float>(farthest);
            }
            value = std::max(value, 0.f);
        }
        return value;
    };
    // Where each rule has put its prefab so far, for the rules that keep theirs apart.
    std::vector<std::vector<vector3>> put(rules.size());
    for (const int index : order)
    {
        const DungeonPoint& point = points[static_cast<std::size_t>(index)];
        // Two numbers a point, drawn whether or not a rule wants it: taking a rule away
        // then leaves the other points as they were.
        const float pick = random.unit();
        const float luck = random.unit();
        if (point.room < 0 || point.room >= static_cast<int>(plan.rooms.size()) || held[static_cast<std::size_t>(index)])
        {
            continue;
        }
        const DungeonRoom& room = plan.rooms[static_cast<std::size_t>(point.room)];
        may.clear();
        float sum = 0.f;
        for (std::size_t r = 0; r < rules.size(); ++r)
        {
            const DungeonSpawnRule& rule = rules[r];
            if (rule.prefab.empty() || !(rule.weight > 0.f))
            {
                continue;
            }
            if (!point.name.empty() && !rule.point.empty() && !startsWith(point.name, rule.point))
            {
                continue;
            }
            const bool start = room.role == DungeonRole::Start;
            const bool end = room.role == DungeonRole::End;
            if ((rule.where == DungeonSpawnWhere::Start && !start) || (rule.where == DungeonSpawnWhere::End && !end) ||
                (rule.where == DungeonSpawnWhere::Between && (start || end)) ||
                (rule.where == DungeonSpawnWhere::NotStart && start))
            {
                continue;
            }
            if (room.steps < rule.minSteps || (rule.maxSteps >= 0 && room.steps > rule.maxSteps))
            {
                continue;
            }
            if (room.zone < rule.minZone || (rule.maxZone >= 0 && room.zone > rule.maxZone))
            {
                continue;
            }
            if (rule.maxCount > 0 && total[r] >= rule.maxCount)
            {
                continue;
            }
            if (budgeted && rule.cost > 0.f && leftIn(point.room) < rule.cost)
            {
                continue;
            }
            if (rule.apart > 0.f)
            {
                bool close = false;
                for (const vector3& other : put[r])
                {
                    const vector3 gap = point.position - other;
                    close = close || gap.x * gap.x + gap.y * gap.y + gap.z * gap.z < rule.apart * rule.apart;
                }
                if (close)
                {
                    continue;
                }
            }
            if (rule.perRoom > 0)
            {
                const auto found = inRoom.find((static_cast<std::uint64_t>(r) << 32) | static_cast<std::uint32_t>(point.room));
                if (found != inRoom.end() && found->second >= rule.perRoom)
                {
                    continue;
                }
            }
            may.push_back(static_cast<int>(r));
            sum += rule.weight;
        }
        if (may.empty())
        {
            continue;
        }
        int chosen = may.back();
        float left = pick * sum;
        for (const int r : may)
        {
            left -= rules[static_cast<std::size_t>(r)].weight;
            if (left < 0.f)
            {
                chosen = r;
                break;
            }
        }
        const DungeonSpawnRule& rule = rules[static_cast<std::size_t>(chosen)];
        float chance = rule.chance;
        if (rule.chanceFar >= 0.f && farthest > 0)
        {
            chance += (rule.chanceFar - rule.chance) * static_cast<float>(room.steps) / static_cast<float>(farthest);
        }
        if (luck < chance)
        {
            // How many, for a group: from the same number as the luck, so that no rule
            // draws more numbers than another and the points after stay as they were.
            const int least = std::max(rule.countMin, 1);
            const int most = std::max(rule.countMax, least);
            const float spin = luck * 7919.37f;
            int many = least + std::min(most - least, static_cast<int>((spin - std::floor(spin)) * static_cast<float>(most - least + 1)));
            if (budgeted && rule.cost > 0.f)
            {
                float& purse = leftIn(point.room);
                many = std::max(1, std::min(many, static_cast<int>(purse / rule.cost)));
                purse -= rule.cost * static_cast<float>(many);
            }
            out.push_back({chosen, index, many});
            put[static_cast<std::size_t>(chosen)].push_back(point.position);
            ++total[static_cast<std::size_t>(chosen)];
            ++inRoom[(static_cast<std::uint64_t>(chosen) << 32) | static_cast<std::uint32_t>(point.room)];
        }
    }
    // In the order of the points, which is the order of the rooms.
    std::sort(out.begin(), out.end(), [](const DungeonSpawn& a, const DungeonSpawn& b) { return a.point < b.point; });
}

void DungeonBuilder::setSpawns(std::vector<DungeonSpawnRule> rules)
{
    for (DungeonSpawnRule& rule : rules)
    {
        rule.minSteps = std::max(0, rule.minSteps);
        rule.maxSteps = rule.maxSteps < 0 ? -1 : rule.maxSteps;
        rule.chance = rule.chance >= 0.f ? std::min(rule.chance, 1.f) : 0.f;
        rule.chanceFar = rule.chanceFar >= 0.f ? std::min(rule.chanceFar, 1.f) : -1.f;
        rule.weight = rule.weight >= 0.f ? std::min(rule.weight, 1000.f) : 0.f;
        rule.maxCount = std::max(0, rule.maxCount);
        rule.perRoom = std::max(0, rule.perRoom);
        rule.minZone = std::max(0, rule.minZone);
        rule.maxZone = rule.maxZone < 0 ? -1 : rule.maxZone;
        rule.countMin = std::clamp(rule.countMin, 1, 64);
        rule.countMax = std::clamp(rule.countMax, rule.countMin, 64);
        rule.spread = rule.spread >= 0.f ? std::min(rule.spread, 1000.f) : 0.f;
        rule.apart = rule.apart >= 0.f ? std::min(rule.apart, 10000.f) : 0.f;
        rule.cost = rule.cost >= 0.f ? rule.cost : 0.f;
    }
    m_spawns = std::move(rules);
}

void DungeonBuilder::setSpawnBudget(float near, float far)
{
    m_spawnBudget = near > 0.f ? near : 0.f;
    m_spawnBudgetFar = far >= 0.f ? far : -1.f;
}

void DungeonBuilder::setLocks(std::vector<DungeonLockEntry> locks)
{
    if (locks.size() > 16)
    {
        locks.resize(16);
    }
    m_locks = std::move(locks);
}

// What goes on the doors rooms share, each placed like a door cap: on a door between rooms of
// two zones, the door prefab of the key that opens it ("Lock n m"); on every other, the
// doorway prefab ("Doorway m"), which a locked door with no prefab of its own gets too.
void DungeonBuilder::placeLocks(Scene& scene)
{
    if (onTilemap())
    {
        placeTileLocks(scene);
        return;
    }
    Node* built = container();
    if (!built)
    {
        return;
    }
    const Matrix4& world = built->worldMatrix();
    int number = 0;
    int plain = 0;
    for (const DungeonDoorway& way : m_plan.doorways)
    {
        if (way.a < 0 || way.b < 0 || way.a >= static_cast<int>(m_plan.rooms.size()) || way.b >= static_cast<int>(m_plan.rooms.size()))
        {
            continue;
        }
        const int zoneA = m_plan.rooms[static_cast<std::size_t>(way.a)].zone;
        const int zoneB = m_plan.rooms[static_cast<std::size_t>(way.b)].zone;
        const int key = std::max(zoneA, zoneB);
        const bool locked = zoneA != zoneB && key >= 1 && key <= static_cast<int>(m_locks.size()) &&
                            !m_locks[static_cast<std::size_t>(key - 1)].door.empty();
        const std::string prefab =
            kindPrefab(scene, locked ? m_locks[static_cast<std::size_t>(key - 1)].door : m_doorway, way.kind, m_doorKinds);
        if (prefab.empty())
        {
            continue;
        }
        if (!scene.prefabJson(prefab))
        {
            logError("DungeonBuilder: %s prefab '%s' was not found", locked ? "lock" : "doorway", prefab.c_str());
            continue;
        }
        const vector3 local = way.free ? vector3{way.px, 0.f, way.pz}
                                       : vector3{
                                             (static_cast<float>(way.x) + 0.5f + 0.5f * static_cast<float>(dx(way.side))) * m_cellSize,
                                             static_cast<float>(way.floor) * m_floorHeight,
                                             (static_cast<float>(way.z) + 0.5f + 0.5f * static_cast<float>(dz(way.side))) * m_cellSize};
        Node* made = scene.instantiate(prefab, built, toWorld(world, local));
        if (!made)
        {
            continue;
        }
        made->setPosition(local);
        made->setEulerDegrees(vector3{0.f, way.free ? way.yaw : 90.f * static_cast<float>(static_cast<int>(way.side)), 0.f});
        made->setName(locked ? "Lock " + std::to_string(key) + " " + std::to_string(number++) : "Doorway " + std::to_string(plain++));
    }
}

void DungeonBuilder::placeTileLocks(Scene& scene)
{
    // A corridor may fork before it reaches a room, so a way between two rooms cannot be
    // shut at one door. The rooms are: every way into a room of zone n takes the lock of
    // key n. A room of a zone is reached from the start through rooms of no later zone, and
    // the key of a zone lies in the zone before, so the level can be played. The ways in are
    // read from the tiles, not from the list of corridor doors: every run of floor along
    // the outside of a room's rim, whatever dug it.
    const Tilemap* map = tilemap();
    Node* under = map ? map->node() : nullptr;
    if (!under || m_plan.locks.empty())
    {
        return;
    }
    Node* built = generatedUnder(under);
    const float tile = map->tileSize();
    int number = 0;
    for (const DungeonRoom& room : m_plan.rooms)
    {
        const int zone = room.zone;
        if (zone < 1 || zone > static_cast<int>(m_locks.size()) || m_locks[static_cast<std::size_t>(zone - 1)].door.empty())
        {
            continue;
        }
        const std::string& prefab = m_locks[static_cast<std::size_t>(zone - 1)].door;
        if (!scene.prefabJson(prefab))
        {
            logError("DungeonBuilder: lock prefab '%s' was not found", prefab.c_str());
            continue;
        }
        // The four sides: the row or the column just outside, and the run of it along the room.
        for (int side = 0; side < 4; ++side)
        {
            const bool column = side >= 2;
            const int fixed = side == 0 ? room.z - 1 : (side == 1 ? room.z + room.depth : (side == 2 ? room.x - 1 : room.x + room.width));
            const int first = column ? room.z : room.x;
            const int count = column ? room.depth : room.width;
            for (int i = 0; i < count;)
            {
                const auto floorAt = [&](int k) {
                    return m_tiles.at(column ? fixed : first + k, column ? first + k : fixed) == DungeonTile::Floor;
                };
                if (!floorAt(i))
                {
                    ++i;
                    continue;
                }
                int end = i;
                while (end < count && floorAt(end))
                {
                    ++end;
                }
                built = built ? built : scene.createEmptyNode(under, kContainerName);
                if (!built)
                {
                    return;
                }
                // In place of the plain corridor doors that stand on this run.
                for (std::size_t d = 0; d < m_tiles.doors.size(); ++d)
                {
                    const DungeonTileDoor& door = m_tiles.doors[d];
                    const int along = column ? door.y : door.x;
                    if ((column ? door.x : door.y) != fixed || along < first + i || along >= first + end)
                    {
                        continue;
                    }
                    const std::string plain = "Door " + std::to_string(d);
                    for (const auto& child : built->children())
                    {
                        if (child && child->name() == plain)
                        {
                            scene.destroyNode(child.get());
                            break;
                        }
                    }
                }
                const float middle = static_cast<float>(first) + static_cast<float>(i + end) * 0.5f;
                const vector3 local{
                    (column ? static_cast<float>(fixed) + 0.5f : middle) * tile,
                    (column ? middle : static_cast<float>(fixed) + 0.5f) * tile,
                    0.f};
                if (Node* made = scene.instantiate(prefab, built, toWorld(built->worldMatrix(), local)))
                {
                    made->setPosition(local);
                    made->setEulerDegrees(vector3{0.f, 0.f, column ? 90.f : 0.f});
                    standUp(*made, column ? 90.f : 0.f);
                    made->setName("Lock " + std::to_string(zone) + " " + std::to_string(number++));
                }
                i = end;
            }
        }
    }
}

namespace
{
bool ownMaterial(const GameObject& drawn);
} // namespace

void DungeonBuilder::instanceRepeats(Scene& scene, Node* built)
{
    if (!m_instanced || !built)
    {
        return;
    }
    struct Group
    {
        std::string mesh;
        std::vector<std::string> materials;
        std::uint32_t layer = kLayerDefault;
        std::vector<GameObject*> objects;
        std::vector<MeshInstance> copies;
    };
    std::vector<Group> groups;
    const Matrix4 toBuilt = built->worldMatrix().inverse();
    const std::function<void(Node&)> visit = [&](Node& node) {
        if (!node.activeInHierarchy())
        {
            return;
        }
        for (const auto& object : node.objects())
        {
            GameObject* drawn = object ? object->asGameObject() : nullptr;
            const Mesh* mesh = drawn ? drawn->mesh() : nullptr;
            if (!mesh || mesh->hasSkin() || ownMaterial(*drawn) || drawn->dissolve() > 0.f ||
                drawn->highlight() > 0.f || drawn->ghost() > 0.f || drawn->outline() || drawn->water() || drawn->decal() ||
                drawn->fresnel() || drawn->morphed())
            {
                continue;
            }
            bool blended = false;
            for (const Material* material : drawn->materials())
            {
                blended = blended || (material && material->transparent());
            }
            std::string meshId;
            std::vector<std::string> materialIds;
            if (blended || !scene.meshObjectIds(*drawn, meshId, materialIds))
            {
                continue;
            }
            auto group = std::find_if(groups.begin(), groups.end(), [&](const Group& other) {
                return other.mesh == meshId && other.materials == materialIds && other.layer == drawn->layer();
            });
            if (group == groups.end())
            {
                groups.emplace_back();
                group = groups.end() - 1;
                group->mesh = meshId;
                group->materials = materialIds;
                group->layer = drawn->layer();
            }
            group->objects.push_back(drawn);
            group->copies.push_back(meshInstanceFrom(toBuilt * node.worldMatrix()));
        }
        for (const auto& child : node.children())
        {
            if (child)
            {
                visit(*child);
            }
        }
    };
    visit(*built);
    for (Group& group : groups)
    {
        if (group.objects.size() < 2)
        {
            continue;
        }
        Node* holder = scene.createMeshInstancesNode(built, "Instances " + group.mesh);
        MeshInstances* copies = nullptr;
        if (holder)
        {
            for (const auto& object : holder->objects())
            {
                copies = object && object->asMeshInstances() ? object->asMeshInstances() : copies;
            }
        }
        if (!copies)
        {
            continue;
        }
        copies->setMeshId(group.mesh);
        copies->setMaterialIds(group.materials);
        copies->setInstances(std::move(group.copies));
        for (GameObject* drawn : group.objects)
        {
            scene.removeObject(drawn);
        }
        m_instancedCount += static_cast<int>(group.objects.size());
    }
}

namespace
{

// True when a mesh is drawn with a material of its own (a copy made for it), which no
// library id names: such a mesh cannot be a copy of a MeshInstances.
bool ownMaterial(const GameObject& drawn)
{
    for (std::size_t i = 0; i < drawn.materialInstanceCount(); ++i)
    {
        if (drawn.usingMaterialInstance(i))
        {
            return true;
        }
    }
    return false;
}

} // namespace

bool DungeonBuilder::tileCopies(Scene& scene, Node* built, const std::string& prefab, const std::vector<Matrix4>& places)
{
    if (!built || places.empty())
    {
        return false;
    }
    // One of it, to see what it is made of: copies can stand for it when it is nothing but
    // meshes that can be drawn as copies.
    Node* sample = scene.instantiate(prefab, built, vector3{});
    if (!sample)
    {
        return false;
    }
    sample->setPosition(vector3{});
    struct Part
    {
        std::string mesh;
        std::vector<std::string> materials;
        Matrix4 place;
    };
    std::vector<Part> parts;
    bool plain = true;
    const Matrix4 toSample = sample->worldMatrix().inverse();
    const std::function<void(Node&)> visit = [&](Node& node) {
        for (const auto& object : node.objects())
        {
            GameObject* drawn = object ? object->asGameObject() : nullptr;
            const Mesh* mesh = drawn ? drawn->mesh() : nullptr;
            Part part;
            bool blended = false;
            if (drawn)
            {
                for (const Material* material : drawn->materials())
                {
                    blended = blended || (material && material->transparent());
                }
            }
            if (!mesh || mesh->hasSkin() || blended || ownMaterial(*drawn) || drawn->dissolve() > 0.f ||
                drawn->highlight() > 0.f || drawn->ghost() > 0.f || drawn->outline() || drawn->water() || drawn->decal() ||
                drawn->fresnel() || drawn->morphed() || !scene.meshObjectIds(*drawn, part.mesh, part.materials))
            {
                plain = false;
                return;
            }
            part.place = toSample * node.worldMatrix();
            parts.push_back(std::move(part));
        }
        for (const auto& child : node.children())
        {
            if (child && plain)
            {
                visit(*child);
            }
        }
    };
    visit(*sample);
    scene.destroyNode(sample);
    if (!plain || parts.empty())
    {
        return false;
    }
    for (const Part& part : parts)
    {
        Node* holder = scene.createMeshInstancesNode(built, "Instances " + part.mesh);
        MeshInstances* copies = nullptr;
        if (holder)
        {
            for (const auto& object : holder->objects())
            {
                copies = object && object->asMeshInstances() ? object->asMeshInstances() : copies;
            }
        }
        if (!copies)
        {
            continue;
        }
        std::vector<MeshInstance> list;
        list.reserve(places.size());
        for (const Matrix4& place : places)
        {
            list.push_back(meshInstanceFrom(place * part.place));
        }
        copies->setMeshId(part.mesh);
        copies->setMaterialIds(part.materials);
        copies->setInstances(std::move(list));
        m_instancedCount += static_cast<int>(places.size());
    }
    return true;
}

void DungeonBuilder::standUp(Node& made, float yawDegrees) const
{
    if (!m_tiles3d)
    {
        return;
    }
    // The map's plane lies on the floor (its node is turned a quarter about x), so what is
    // put on it would lie down: turned back, and about what is then up.
    made.setRotation(quaternion::fromAxisAngle(vector3{0.f, 0.f, 1.f}, -yawDegrees) * quaternion::fromAxisAngle(vector3{1.f, 0.f, 0.f}, -90.f));
}

Matrix4 DungeonBuilder::roomPlace(const DungeonRoom& room) const
{
    if (room.free)
    {
        return Matrix4::translation(vector3{room.px, 0.f, room.pz}) * Matrix4::rotation(quaternion::fromEulerYXZ(vector3{0.f, room.yaw, 0.f}));
    }
    return Matrix4::translation(vector3{
               (static_cast<float>(room.x) + static_cast<float>(room.width) * 0.5f) * m_cellSize,
               static_cast<float>(room.floor) * m_floorHeight,
               (static_cast<float>(room.z) + static_cast<float>(room.depth) * 0.5f) * m_cellSize}) *
           Matrix4::rotation(quaternion::fromEulerYXZ(vector3{0.f, 90.f * static_cast<float>(room.turns), 0.f}));
}

bool DungeonBuilder::generateFree(Scene& scene)
{
    Node* self = node();
    if (m_rooms.empty())
    {
        m_error = "no rooms are listed";
        return false;
    }
    m_doorKinds.clear();
    std::vector<DungeonFreeShape> shapes;
    DungeonPlanSettings settings;
    for (std::size_t i = 0; i < m_rooms.size(); ++i)
    {
        const DungeonRoomEntry& entry = m_rooms[i];
        const nlohmann::json* file = scene.prefabJson(entry.prefab);
        if (!file)
        {
            m_error = "room prefab '" + entry.prefab + "' was not found";
            return false;
        }
        DungeonFreeShape shape;
        shape.halfX = static_cast<float>(entry.width) * m_cellSize * 0.5f;
        shape.halfZ = static_cast<float>(entry.depth) * m_cellSize * 0.5f;
        shape.weight = entry.weight;
        std::vector<Marker> markers;
        collectMarkers(*file, Matrix4::identity(), true, markers);
        for (const Marker& marker : markers)
        {
            if (!startsWith(marker.name, m_doorPrefix))
            {
                continue;
            }
            DungeonFreeDoor door;
            door.x = marker.position.x;
            door.z = marker.position.z;
            door.yaw = marker.yaw;
            // The way out is the node's +Z. One that does not look away from the middle of
            // the room was not turned: straight out of the side it is nearest, then.
            const float far = std::sqrt(door.x * door.x + door.z * door.z);
            const float angle = door.yaw * 0.0174532925f;
            if (far > 1e-4f && (std::sin(angle) * door.x + std::cos(angle) * door.z) / far < 0.5f)
            {
                door.yaw = std::fabs(door.x) / shape.halfX > std::fabs(door.z) / shape.halfZ ? (door.x > 0.f ? 90.f : 270.f)
                                                                                           : (door.z > 0.f ? 0.f : 180.f);
            }
            const std::string kind = doorKindOf(marker.name, m_doorPrefix);
            if (!kind.empty())
            {
                auto known = std::find(m_doorKinds.begin(), m_doorKinds.end(), kind);
                if (known == m_doorKinds.end())
                {
                    m_doorKinds.push_back(kind);
                    known = m_doorKinds.end() - 1;
                }
                door.kind = static_cast<int>(known - m_doorKinds.begin()) + 1;
            }
            shape.doors.push_back(door);
        }
        if (shape.doors.empty())
        {
            logError(
                "DungeonBuilder: room prefab '%s' has no node whose name starts with '%s', so nothing connects to it",
                entry.prefab.c_str(), m_doorPrefix.c_str());
        }
        settings.startShape = !m_startRoom.empty() && entry.prefab == m_startRoom && settings.startShape < 0 ? static_cast<int>(i) : settings.startShape;
        settings.endShape = !m_endRoom.empty() && entry.prefab == m_endRoom && settings.endShape < 0 ? static_cast<int>(i) : settings.endShape;
        shapes.push_back(std::move(shape));
    }
    if ((!m_startRoom.empty() && settings.startShape < 0) || (!m_endRoom.empty() && settings.endShape < 0))
    {
        m_error = "the start room or the end room is not in the list of rooms";
        return false;
    }
    settings.seed = pickSeed();
    settings.roomCount = m_roomCount;
    settings.attempts = m_attempts;
    DungeonPlan plan;
    if (!planFreeDungeon(shapes, settings, plan))
    {
        m_error = "no room with a door to start from";
        return false;
    }
    clear(scene);
    m_plan = std::move(plan);
    Node* built = scene.createEmptyNode(self, kContainerName);
    if (!built)
    {
        m_error = "the scene could not make a node";
        return false;
    }
    const Matrix4& world = built->worldMatrix();
    for (std::size_t i = 0; i < m_plan.rooms.size(); ++i)
    {
        const DungeonRoom& room = m_plan.rooms[i];
        const vector3 local{room.px, 0.f, room.pz};
        Node* made = scene.instantiate(m_rooms[static_cast<std::size_t>(room.shape)].prefab, built, toWorld(world, local));
        if (!made)
        {
            continue;
        }
        made->setPosition(local);
        made->setEulerDegrees(vector3{0.f, room.yaw, 0.f});
        const char* role = room.role == DungeonRole::Start ? " Start" : (room.role == DungeonRole::End ? " End" : "");
        made->setName("Room " + std::to_string(i) + role);
    }
    if (!m_doorCap.empty())
    {
        int number = 0;
        for (const DungeonCap& cap : m_plan.caps)
        {
            const vector3 local{cap.px, 0.f, cap.pz};
            Node* made = scene.instantiate(kindPrefab(scene, m_doorCap, cap.kind, m_doorKinds), built, toWorld(world, local));
            if (!made)
            {
                break;
            }
            made->setPosition(local);
            made->setEulerDegrees(vector3{0.f, cap.yaw, 0.f});
            made->setName("Cap " + std::to_string(number++));
        }
    }
    return true;
}

void DungeonBuilder::removeDoubleWalls(Scene& scene, Node* built)
{
    if (!m_shareWalls || !built)
    {
        return;
    }
    // Every wall node of every room, by the edge of a cell it stands on: the cell with the
    // least coordinates of the two the edge is between, and whether the edge runs along x.
    struct Edge
    {
        int x;
        int z;
        int floor;
        bool alongX;
        const Node* room;
    };
    std::vector<Edge> kept;
    std::vector<Node*> doomed;
    const Matrix4 toBuilt = built->worldMatrix().inverse();
    const std::function<void(Node&, const Node&)> visit = [&](Node& node, const Node& room) {
        if (node.name().compare(0, m_wallPrefix.size(), m_wallPrefix) == 0 && &node != &room)
        {
            const Matrix4& world = node.worldMatrix();
            const vector3 at = toWorld(toBuilt, vector3{world.m[12], world.m[13], world.m[14]});
            const int cx = static_cast<int>(std::floor(at.x / m_cellSize));
            const int cz = static_cast<int>(std::floor(at.z / m_cellSize));
            // How far from the middle of its cell, each way: the larger says which edge.
            const float ox = at.x / m_cellSize - (static_cast<float>(cx) + 0.5f);
            const float oz = at.z / m_cellSize - (static_cast<float>(cz) + 0.5f);
            Edge edge;
            edge.floor = static_cast<int>(std::lround(at.y / m_floorHeight));
            edge.alongX = std::fabs(oz) > std::fabs(ox);
            edge.x = edge.alongX ? cx : (ox > 0.f ? cx + 1 : cx);
            edge.z = edge.alongX ? (oz > 0.f ? cz + 1 : cz) : cz;
            edge.room = &room;
            const auto same = std::find_if(kept.begin(), kept.end(), [&](const Edge& other) {
                return other.x == edge.x && other.z == edge.z && other.floor == edge.floor && other.alongX == edge.alongX &&
                       other.room != edge.room;
            });
            if (same != kept.end())
            {
                doomed.push_back(&node);
            }
            else
            {
                kept.push_back(edge);
            }
            return;
        }
        for (const auto& child : node.children())
        {
            if (child)
            {
                visit(*child, room);
            }
        }
    };
    for (const auto& room : built->children())
    {
        if (room && (room->name().compare(0, 5, "Room ") == 0 || room->name().compare(0, 6, "Piece ") == 0))
        {
            visit(*room, *room);
        }
    }
    for (Node* wall : doomed)
    {
        scene.destroyNode(wall);
    }
}

void DungeonBuilder::setSpawnEvery(int tiles)
{
    m_spawnEvery = std::clamp(tiles, 1, kMaxTiles);
}

void DungeonBuilder::populate(Scene& scene, Node* parent)
{
    m_points.clear();
    m_spawned.clear();
    if ((m_spawns.empty() && m_plan.keyRooms.empty()) || !parent)
    {
        return;
    }
    // A rule whose prefab is not there is told once and left out.
    std::vector<DungeonSpawnRule> rules = m_spawns;
    for (DungeonSpawnRule& rule : rules)
    {
        if (!rule.prefab.empty() && !scene.prefabJson(rule.prefab))
        {
            logError("DungeonBuilder: spawn prefab '%s' was not found", rule.prefab.c_str());
            rule.weight = 0.f;
        }
    }

    if (onTilemap())
    {
        const Tilemap* map = tilemap();
        const float tile = map ? map->tileSize() : 1.f;
        for (std::size_t i = 0; i < m_plan.rooms.size(); ++i)
        {
            const DungeonRoom& room = m_plan.rooms[i];
            // Every tile of the room but the middle one, some of them picked.
            std::vector<int> free;
            const int middle = (room.depth / 2) * room.width + room.width / 2;
            for (int t = 0; t < room.width * room.depth; ++t)
            {
                if (t != middle)
                {
                    free.push_back(t);
                }
            }
            Random random((m_plan.seed ^ 0x7F4A7C15u) + static_cast<std::uint32_t>(i) * 2654435761u);
            const int wanted = std::clamp(room.width * room.depth / m_spawnEvery, 1, static_cast<int>(free.size()));
            for (int k = 0; k < wanted; ++k)
            {
                const int at = k + random.below(static_cast<int>(free.size()) - k);
                std::swap(free[static_cast<std::size_t>(k)], free[static_cast<std::size_t>(at)]);
                const int t = free[static_cast<std::size_t>(k)];
                DungeonPoint point;
                point.room = static_cast<int>(i);
                point.position = vector3{
                    (static_cast<float>(room.x + t % room.width) + 0.5f) * tile,
                    (static_cast<float>(room.z + t / room.width) + 0.5f) * tile,
                    0.f};
                m_points.push_back(std::move(point));
            }
        }
    }
    else
    {
        // The nodes of each room prefab that a rule names, read once a prefab.
        std::unordered_map<int, std::vector<Marker>> known;
        for (std::size_t i = 0; i < m_plan.rooms.size(); ++i)
        {
            const DungeonRoom& room = m_plan.rooms[i];
            if (room.shape < 0 || room.shape >= static_cast<int>(m_rooms.size()))
            {
                continue;
            }
            auto found = known.find(room.shape);
            if (found == known.end())
            {
                std::vector<Marker> all;
                if (const nlohmann::json* file = scene.prefabJson(m_rooms[static_cast<std::size_t>(room.shape)].prefab))
                {
                    collectMarkers(*file, Matrix4::identity(), true, all);
                }
                std::vector<Marker> named;
                for (Marker& marker : all)
                {
                    const bool asked = std::any_of(rules.begin(), rules.end(), [&](const DungeonSpawnRule& rule) {
                        return !rule.point.empty() && startsWith(marker.name, rule.point);
                    });
                    const bool forKey = std::any_of(m_locks.begin(), m_locks.end(), [&](const DungeonLockEntry& lock) {
                        return !lock.point.empty() && startsWith(marker.name, lock.point);
                    });
                    if (asked || forKey)
                    {
                        named.push_back(std::move(marker));
                    }
                }
                found = known.emplace(room.shape, std::move(named)).first;
            }
            const Matrix4 placed = roomPlace(room);
            for (const Marker& marker : found->second)
            {
                DungeonPoint point;
                point.room = static_cast<int>(i);
                point.name = marker.name;
                point.position = toWorld(placed, marker.position);
                point.yaw = marker.yaw + (room.free ? room.yaw : 90.f * static_cast<float>(room.turns));
                m_points.push_back(std::move(point));
            }
        }
    }

    const Matrix4& world = parent->worldMatrix();
    // The keys of the mission first, each on a point of its room, which no rule then takes.
    DungeonPopulateOptions options;
    options.budget = m_spawnBudget;
    options.budgetFar = m_spawnBudgetFar;
    for (std::size_t k = 0; k < m_plan.keyRooms.size() && k < m_locks.size(); ++k)
    {
        const DungeonLockEntry& lock = m_locks[k];
        const int room = m_plan.keyRooms[k];
        if (lock.key.empty() || room < 0 || room >= static_cast<int>(m_plan.rooms.size()))
        {
            continue;
        }
        if (!scene.prefabJson(lock.key))
        {
            logError("DungeonBuilder: key prefab '%s' was not found", lock.key.c_str());
            continue;
        }
        // A point named for keys if the room has one, any point of the room if not.
        std::vector<int> named;
        std::vector<int> any;
        for (std::size_t p = 0; p < m_points.size(); ++p)
        {
            const bool free = std::find(options.taken.begin(), options.taken.end(), static_cast<int>(p)) == options.taken.end();
            if (m_points[p].room != room || !free)
            {
                continue;
            }
            any.push_back(static_cast<int>(p));
            if (!lock.point.empty() && startsWith(m_points[p].name, lock.point))
            {
                named.push_back(static_cast<int>(p));
            }
        }
        const std::vector<int>& from = named.empty() ? any : named;
        Random random((m_plan.seed ^ 0x3C6EF372u) + static_cast<std::uint32_t>(k) * 2246822519u);
        const DungeonRoom& at = m_plan.rooms[static_cast<std::size_t>(room)];
        vector3 place;
        float yaw = 0.f;
        if (!from.empty())
        {
            const int taken = from[static_cast<std::size_t>(random.below(static_cast<int>(from.size())))];
            options.taken.push_back(taken);
            place = m_points[static_cast<std::size_t>(taken)].position;
            yaw = m_points[static_cast<std::size_t>(taken)].yaw;
        }
        else if (onTilemap())
        {
            const Tilemap* map = tilemap();
            const float tile = map ? map->tileSize() : 1.f;
            place = vector3{(static_cast<float>(at.x + at.width / 2) + 0.5f) * tile, (static_cast<float>(at.z + at.depth / 2) + 0.5f) * tile, 0.f};
        }
        else
        {
            place = vector3{
                (static_cast<float>(at.x) + static_cast<float>(at.width) * 0.5f) * m_cellSize,
                0.f,
                (static_cast<float>(at.z) + static_cast<float>(at.depth) * 0.5f) * m_cellSize};
        }
        Node* node = scene.instantiate(lock.key, parent, toWorld(world, place));
        if (!node)
        {
            continue;
        }
        node->setPosition(place);
        standUp(*node, 0.f);
        if (!onTilemap())
        {
            node->setEulerDegrees(vector3{0.f, yaw, 0.f});
        }
        node->setName("Key " + std::to_string(k + 1));
    }

    populateDungeon(m_plan, m_points, rules, m_plan.seed, m_spawned, options);
    std::vector<DungeonSpawn> made;
    int number = 0;
    for (const DungeonSpawn& spawn : m_spawned)
    {
        const DungeonPoint& point = m_points[static_cast<std::size_t>(spawn.point)];
        const DungeonSpawnRule& rule = rules[static_cast<std::size_t>(spawn.rule)];
        // A group: one on the point and the rest in a ring round it, turned by the point's
        // number so two groups do not look alike.
        int built = 0;
        for (int copy = 0; copy < spawn.count; ++copy)
        {
            vector3 place = point.position;
            if (copy > 0)
            {
                const float angle = 6.2831853f * (static_cast<float>(copy - 1) / static_cast<float>(spawn.count - 1)) +
                                    static_cast<float>(spawn.point) * 2.3999632f;
                const float along = std::cos(angle) * rule.spread;
                const float across = std::sin(angle) * rule.spread;
                place = onTilemap() ? vector3{place.x + along, place.y + across, place.z} : vector3{place.x + along, place.y, place.z + across};
            }
            Node* node = scene.instantiate(rule.prefab, parent, toWorld(world, place));
            if (!node)
            {
                continue;
            }
            node->setPosition(place);
            standUp(*node, 0.f);
            if (!onTilemap())
            {
                node->setEulerDegrees(vector3{0.f, point.yaw, 0.f});
            }
            // Numbered, and named after what it is, so a game can tell them apart.
            node->setName("Spawn " + std::to_string(number++) + " " + rule.prefab);
            ++built;
        }
        if (built > 0)
        {
            DungeonSpawn kept = spawn;
            kept.count = built;
            made.push_back(kept);
        }
    }
    m_spawned = std::move(made);
    logInfo(
        "DungeonBuilder: %d spawn points, %d taken", static_cast<int>(m_points.size()), static_cast<int>(m_spawned.size()));
}

bool DungeonBuilder::generate(Scene& scene)
{
    m_error.clear();
    m_instancedCount = 0;
    if (!node())
    {
        m_error = "the builder is not on a node";
        return false;
    }
    const bool built = onTilemap() ? generateTiles(scene)
                       : (m_model == DungeonModel::Pieces ? generatePieces(scene)
                          : (m_model == DungeonModel::Free ? generateFree(scene) : generatePrefabs(scene)));
    if (!built)
    {
        return false;
    }
    // The mission, over the plan either model made.
    if (!m_locks.empty())
    {
        planDungeonMission(m_plan, static_cast<int>(m_locks.size()), m_plan.seed);
    }
    placeLocks(scene);
    if (!m_spawns.empty() || !m_plan.keyRooms.empty())
    {
        Node* parent = container();
        if (onTilemap())
        {
            // Beside the walls, under the tilemap's node; made here when there are no walls.
            const Tilemap* map = tilemap();
            Node* under = map ? map->node() : nullptr;
            parent = generatedUnder(under);
            parent = parent ? parent : (under ? scene.createEmptyNode(under, kContainerName) : nullptr);
        }
        populate(scene, parent);
    }
    if (!m_plan.complete)
    {
        logError(
            "DungeonBuilder: %d of %d rooms after %d attempts; there is no place for more",
            static_cast<int>(m_plan.rooms.size()), m_roomCount, m_attempts);
    }
    if (!onTilemap())
    {
        instanceRepeats(scene, container());
    }
    else if (m_tiles3d)
    {
        const Tilemap* drawn = tilemap();
        instanceRepeats(scene, drawn ? generatedUnder(drawn->node()) : nullptr);
    }
    if (m_stamp && !onTilemap())
    {
        // As a stamp: what was built goes beside the builder, in place of what stood in the
        // rectangle it takes, which is the box of its nodes grown by half the widest room.
        Node* built = container();
        Node* map = built ? stampMapNode(scene, *node(), true) : nullptr;
        if (built && map && !built->children().empty())
        {
            const Matrix4& frame = node()->worldMatrix();
            const Matrix4 toFrame = frame.inverse();
            float minX = 0.f;
            float minZ = 0.f;
            float maxX = 0.f;
            float maxZ = 0.f;
            bool any = false;
            for (const auto& child : built->children())
            {
                const Matrix4& placed = child->worldMatrix();
                const float wx = placed.m[12];
                const float wy = placed.m[13];
                const float wz = placed.m[14];
                const float x = toFrame.m[0] * wx + toFrame.m[4] * wy + toFrame.m[8] * wz + toFrame.m[12];
                const float z = toFrame.m[2] * wx + toFrame.m[6] * wy + toFrame.m[10] * wz + toFrame.m[14];
                minX = any ? std::min(minX, x) : x;
                maxX = any ? std::max(maxX, x) : x;
                minZ = any ? std::min(minZ, z) : z;
                maxZ = any ? std::max(maxZ, z) : z;
                any = true;
            }
            int widest = 1;
            for (const DungeonRoom& room : m_plan.rooms)
            {
                widest = std::max(widest, std::max(room.width, room.depth));
            }
            const float grow = m_cellSize * 0.5f * static_cast<float>(widest) - 1.0e-3f;
            stampBuilt(scene, *built, *map, frame, minX - grow, minZ - grow, maxX + grow, maxZ + grow);
            scene.destroyNode(built);
        }
    }
    scene.requestNavigationBake();
    return true;
}

bool DungeonBuilder::generateTiles(Scene& scene)
{
    Node* self = node();
    DungeonTileSettings settings;
    settings.seed = pickSeed();
    settings.width = m_gridWidth;
    settings.height = m_gridHeight;
    settings.roomCount = m_roomCount;
    settings.roomMin = m_roomMin;
    settings.roomMax = m_roomMax;
    settings.corridorWidth = m_corridorWidth;
    settings.loops = m_loops;
    settings.attempts = m_attempts;
    DungeonPlan plan;
    DungeonTiles tiles;
    // The Learned model's tiles, in the indices of the example's sheet.
    std::vector<int> learned;
    const Tilemap* sample = m_model == DungeonModel::Learned ? sampleTilemap() : nullptr;
    if (m_model == DungeonModel::Learned)
    {
        if (!sample)
        {
            m_error = "no child called '" + m_sampleName + "' with a Tilemap to learn from";
            return false;
        }
        DungeonLearnSettings learn;
        learn.seed = settings.seed;
        learn.width = m_gridWidth;
        learn.height = m_gridHeight;
        learn.roomCount = m_roomCount;
        learn.attempts = m_attempts;
        learn.walkable = m_walkable;
        if (learn.walkable.empty() && m_floorTile >= 0)
        {
            learn.walkable.push_back(m_floorTile);
        }
        if (!planLearnedDungeon(sample->cells(), sample->width(), sample->height(), learn, plan, tiles, learned))
        {
            m_error = "nothing could be made from the example: it needs two tiles a side at least, tiles that may stand "
                      "on its rim, and walkable tiles in it";
            return false;
        }
    }
    else if (m_model == DungeonModel::Caves)
    {
        DungeonCaveSettings cave;
        cave.seed = settings.seed;
        cave.width = m_gridWidth;
        cave.height = m_gridHeight;
        cave.roomCount = m_roomCount;
        cave.fill = m_caveFill;
        cave.smooth = m_caveSmooth;
        cave.tunnelWidth = m_corridorWidth;
        cave.attempts = m_attempts;
        if (!planCaveDungeon(cave, plan, tiles))
        {
            m_error = "the cave came out all rock: lower caveFill";
            return false;
        }
    }
    else if (!planTileDungeon(settings, plan, tiles))
    {
        m_error = "the grid has no place for a room";
        return false;
    }

    clear(scene);
    Tilemap* map = tilemap();
    if (!map)
    {
        Node* made = scene.createTilemapNode(self, "Tiles");
        for (const auto& object : made ? made->objects() : self->objects())
        {
            map = map ? map : (object ? object->asTilemap() : nullptr);
        }
        // A map made for a learned level draws with the example's sheet.
        if (map && sample)
        {
            map->setTextureFile(sample->textureFile());
            map->setColumns(sample->columns());
            map->setRows(sample->rows());
            map->setTileSize(sample->tileSize());
            map->setCrisp(sample->crisp());
        }
    }
    if (!map || !map->node())
    {
        m_error = "the scene could not make a tilemap";
        return false;
    }
    if (m_tiles3d && map->node() != self)
    {
        // Onto the floor: the map's y is the world's z.
        map->node()->setEulerDegrees(vector3{90.f, 0.f, 0.f});
    }
    if (!m_tiles3d)
    {
        map->setMapSize(tiles.width, tiles.height);
    }
    if (!m_tiles3d && (map->width() != tiles.width || map->height() != tiles.height))
    {
        m_error = "the tilemap does not hold a grid this large";
        return false;
    }
    std::vector<int> cells(tiles.cells.size(), -1);
    for (std::size_t i = 0; i < cells.size(); ++i)
    {
        cells[i] = tiles.cells[i] == DungeonTile::Floor ? m_floorTile : (tiles.cells[i] == DungeonTile::Wall ? m_wallTile : -1);
    }
    if (m_model == DungeonModel::Learned)
    {
        cells = learned;
    }
    else if (m_wallAuto && m_wallTile >= 0)
    {
        // Each wall by which of the four tiles beside it are walls too.
        for (int y = 0; y < tiles.height; ++y)
        {
            for (int x = 0; x < tiles.width; ++x)
            {
                if (tiles.at(x, y) != DungeonTile::Wall)
                {
                    continue;
                }
                const int mask = (tiles.at(x, y + 1) == DungeonTile::Wall ? 1 : 0) | (tiles.at(x + 1, y) == DungeonTile::Wall ? 2 : 0) |
                                 (tiles.at(x, y - 1) == DungeonTile::Wall ? 4 : 0) | (tiles.at(x - 1, y) == DungeonTile::Wall ? 8 : 0);
                cells[static_cast<std::size_t>(y) * static_cast<std::size_t>(tiles.width) + static_cast<std::size_t>(x)] = m_wallTile + mask;
            }
        }
    }
    if (m_doorTile >= 0 && m_model != DungeonModel::Learned)
    {
        for (const DungeonTileDoor& door : tiles.doors)
        {
            for (int o = 0; o < door.width; ++o)
            {
                const int x = door.alongX ? door.x : door.x - door.width / 2 + o;
                const int y = door.alongX ? door.y - door.width / 2 + o : door.y;
                if (tiles.at(x, y) == DungeonTile::Floor)
                {
                    cells[static_cast<std::size_t>(y) * static_cast<std::size_t>(tiles.width) + static_cast<std::size_t>(x)] = m_doorTile;
                }
            }
        }
    }
    if (!m_tiles3d)
    {
        map->setCells(cells);
    }
    m_plan = std::move(plan);
    m_tiles = std::move(tiles);
    const bool tilePrefabs = m_tiles3d && (!m_floorPrefab.empty() || !m_wallPrefab.empty());

    const bool doorNodes = !m_corridorDoor.empty() && !m_tiles.doors.empty();
    if (doorNodes && !scene.prefabJson(m_corridorDoor))
    {
        logError("DungeonBuilder: corridor door prefab '%s' was not found", m_corridorDoor.c_str());
    }
    Node* built = nullptr;
    if (m_wallColliders || tilePrefabs || (doorNodes && scene.prefabJson(m_corridorDoor)))
    {
        built = scene.createEmptyNode(map->node(), kContainerName);
        if (!built)
        {
            m_error = "the scene could not make a node";
            return false;
        }
    }
    if (built && tilePrefabs)
    {
        for (const std::string* prefab : {&m_floorPrefab, &m_wallPrefab})
        {
            if (!prefab->empty() && !scene.prefabJson(*prefab))
            {
                logError("DungeonBuilder: tile prefab '%s' was not found", prefab->c_str());
            }
        }
        const float tile = map->tileSize();
        const Matrix4& world = built->worldMatrix();
        int number = 0;
        // Drawn as copies, a tile prefab that is only meshes needs no node a tile: where
        // every tile of a kind stands, upright, and one "Instances" node for all of them.
        bool copied[2] = {false, false};
        if (m_instanced)
        {
            const Matrix4 upright = Matrix4::rotation(quaternion::fromAxisAngle(vector3{1.f, 0.f, 0.f}, -90.f));
            for (int which = 0; which < 2; ++which)
            {
                const std::string& prefab = which == 0 ? m_floorPrefab : m_wallPrefab;
                if (prefab.empty() || !scene.prefabJson(prefab))
                {
                    continue;
                }
                std::vector<Matrix4> places;
                for (int y = 0; y < m_tiles.height; ++y)
                {
                    for (int x = 0; x < m_tiles.width; ++x)
                    {
                        if (m_tiles.at(x, y) == (which == 0 ? DungeonTile::Floor : DungeonTile::Wall))
                        {
                            places.push_back(
                                Matrix4::translation(vector3{(static_cast<float>(x) + 0.5f) * tile, (static_cast<float>(y) + 0.5f) * tile, 0.f}) * upright);
                        }
                    }
                }
                copied[which] = tileCopies(scene, built, prefab, places);
            }
        }
        for (int y = 0; y < m_tiles.height; ++y)
        {
            for (int x = 0; x < m_tiles.width; ++x)
            {
                const DungeonTile kind = m_tiles.at(x, y);
                const std::string& prefab = kind == DungeonTile::Floor ? m_floorPrefab : m_wallPrefab;
                if (kind == DungeonTile::Empty || prefab.empty() || !scene.prefabJson(prefab) || copied[kind == DungeonTile::Floor ? 0 : 1])
                {
                    continue;
                }
                const vector3 local{(static_cast<float>(x) + 0.5f) * tile, (static_cast<float>(y) + 0.5f) * tile, 0.f};
                if (Node* made = scene.instantiate(prefab, built, toWorld(world, local)))
                {
                    made->setPosition(local);
                    standUp(*made, 0.f);
                    made->setName("Tile " + std::to_string(number++));
                }
            }
        }
    }
    if (built && doorNodes && scene.prefabJson(m_corridorDoor))
    {
        const float tile = map->tileSize();
        const Matrix4& world = built->worldMatrix();
        int number = 0;
        for (const DungeonTileDoor& door : m_tiles.doors)
        {
            // The middle of the strip across the corridor.
            const float across = static_cast<float>(-(door.width / 2)) + static_cast<float>(door.width) * 0.5f;
            const vector3 local{
                (static_cast<float>(door.x) + (door.alongX ? 0.5f : across)) * tile,
                (static_cast<float>(door.y) + (door.alongX ? across : 0.5f)) * tile,
                0.f};
            Node* made = scene.instantiate(m_corridorDoor, built, toWorld(world, local));
            if (!made)
            {
                continue;
            }
            made->setPosition(local);
            made->setEulerDegrees(vector3{0.f, 0.f, door.alongX ? 90.f : 0.f});
            standUp(*made, door.alongX ? 90.f : 0.f);
            made->setName("Door " + std::to_string(number++));
        }
    }
    if (m_wallColliders)
    {
        // As few boxes as cover the walls: each row cut into runs, and a run that the row
        // above repeats exactly is the same box, taller.
        struct Box
        {
            int x;
            int y;
            int width;
            int height;
            bool open;
        };
        std::vector<Box> boxes;
        for (int y = 0; y < m_tiles.height; ++y)
        {
            for (Box& box : boxes)
            {
                box.open = box.open && box.y + box.height == y;
            }
            for (int x = 0; x < m_tiles.width;)
            {
                if (m_tiles.at(x, y) != DungeonTile::Wall)
                {
                    ++x;
                    continue;
                }
                int end = x;
                while (m_tiles.at(end, y) == DungeonTile::Wall)
                {
                    ++end;
                }
                bool grown = false;
                for (Box& box : boxes)
                {
                    if (box.open && box.x == x && box.width == end - x && box.y + box.height == y)
                    {
                        ++box.height;
                        grown = true;
                        break;
                    }
                }
                if (!grown)
                {
                    boxes.push_back({x, y, end - x, 1, true});
                }
                x = end;
            }
            // A box no run of this row went on with is finished.
            for (Box& box : boxes)
            {
                box.open = box.open && box.y + box.height == y + 1;
            }
        }
        const float tile = map->tileSize();
        int number = 0;
        for (const Box& box : boxes)
        {
            Node* wall = scene.createEmptyNode(built, "Wall " + std::to_string(number++));
            if (!wall)
            {
                break;
            }
            wall->setPosition(vector3{
                (static_cast<float>(box.x) + static_cast<float>(box.width) * 0.5f) * tile,
                (static_cast<float>(box.y) + static_cast<float>(box.height) * 0.5f) * tile,
                // On the floor of a 3D world the walls rise from it: the map's -z is up.
                m_tiles3d ? -m_wallThickness * 0.5f : 0.f});
            if (Collider* body = scene.addCollider(wall))
            {
                body->setHalfExtents(vector3{
                    static_cast<float>(box.width) * tile * 0.5f,
                    static_cast<float>(box.height) * tile * 0.5f,
                    m_wallThickness * 0.5f});
            }
        }
    }
    return true;
}

bool DungeonBuilder::generatePrefabs(Scene& scene)
{
    Node* self = node();
    if (m_rooms.empty())
    {
        m_error = "no rooms are listed";
        return false;
    }

    // What each room prefab is: its cells and where its doors are.
    m_doorKinds.clear();
    std::vector<DungeonRoomShape> shapes;
    DungeonPlanSettings settings;
    for (std::size_t i = 0; i < m_rooms.size(); ++i)
    {
        const DungeonRoomEntry& entry = m_rooms[i];
        const nlohmann::json* file = scene.prefabJson(entry.prefab);
        if (!file)
        {
            m_error = "room prefab '" + entry.prefab + "' was not found";
            return false;
        }
        DungeonRoomShape shape;
        shape.width = entry.width;
        shape.depth = entry.depth;
        shape.weight = entry.weight;
        std::vector<vector3> places;
        std::vector<std::string> names;
        collectDoors(*file, Matrix4::identity(), true, m_doorPrefix, places, names);
        for (std::size_t d = 0; d < places.size(); ++d)
        {
            DungeonDoor door = doorAt(places[d], entry.width, entry.depth, m_cellSize);
            const std::string kind = doorKindOf(names[d], m_doorPrefix);
            if (!kind.empty())
            {
                auto known = std::find(m_doorKinds.begin(), m_doorKinds.end(), kind);
                if (known == m_doorKinds.end())
                {
                    m_doorKinds.push_back(kind);
                    known = m_doorKinds.end() - 1;
                }
                door.kind = static_cast<int>(known - m_doorKinds.begin()) + 1;
            }
            const bool twice = std::any_of(shape.doors.begin(), shape.doors.end(), [&](const DungeonDoor& other) {
                return other.x == door.x && other.z == door.z && other.side == door.side;
            });
            if (!twice)
            {
                shape.doors.push_back(door);
            }
        }
        if (shape.doors.empty())
        {
            logError(
                "DungeonBuilder: room prefab '%s' has no node whose name starts with '%s', so nothing connects to it",
                entry.prefab.c_str(), m_doorPrefix.c_str());
        }
        if (!m_startRoom.empty() && entry.prefab == m_startRoom && settings.startShape < 0)
        {
            settings.startShape = static_cast<int>(i);
        }
        if (!m_endRoom.empty() && entry.prefab == m_endRoom && settings.endShape < 0)
        {
            settings.endShape = static_cast<int>(i);
        }
        shapes.push_back(std::move(shape));
    }
    if (!m_startRoom.empty() && settings.startShape < 0)
    {
        m_error = "the start room '" + m_startRoom + "' is not in the list of rooms";
        return false;
    }
    if (!m_endRoom.empty() && settings.endShape < 0)
    {
        m_error = "the end room '" + m_endRoom + "' is not in the list of rooms";
        return false;
    }

    settings.seed = pickSeed();
    settings.roomCount = m_roomCount;
    settings.attempts = m_attempts;
    DungeonPlan plan;
    if (!planDungeon(shapes, settings, plan))
    {
        m_error = "no room with a door to start from";
        return false;
    }
    // The floors above: each planned on its own, moved so its start room's corner is over
    // the corner of the end room of the floor below, and linked to it.
    for (int floor = 1; floor < m_floors; ++floor)
    {
        DungeonPlanSettings above = settings;
        above.seed = plan.seed + 7919u * static_cast<std::uint32_t>(floor);
        DungeonPlan next;
        if (!planDungeon(shapes, above, next) || next.rooms.empty())
        {
            break;
        }
        int below = -1;
        for (std::size_t i = 0; i < plan.rooms.size(); ++i)
        {
            if (plan.rooms[i].floor == floor - 1 && plan.rooms[i].role == DungeonRole::End)
            {
                below = static_cast<int>(i);
            }
        }
        if (below < 0)
        {
            break;
        }
        const int offset = static_cast<int>(plan.rooms.size());
        const int shiftX = plan.rooms[static_cast<std::size_t>(below)].x - next.rooms[0].x;
        const int shiftZ = plan.rooms[static_cast<std::size_t>(below)].z - next.rooms[0].z;
        plan.rooms[static_cast<std::size_t>(below)].role = DungeonRole::Room;
        plan.rooms[static_cast<std::size_t>(below)].links.push_back(offset);
        for (DungeonRoom room : next.rooms)
        {
            room.x += shiftX;
            room.z += shiftZ;
            room.floor = floor;
            for (int& link : room.links)
            {
                link += offset;
            }
            if (room.role == DungeonRole::Start)
            {
                room.role = DungeonRole::Room;
            }
            plan.rooms.push_back(std::move(room));
        }
        plan.rooms[static_cast<std::size_t>(offset)].links.push_back(below);
        for (DungeonCap cap : next.caps)
        {
            cap.x += shiftX;
            cap.z += shiftZ;
            cap.floor = floor;
            plan.caps.push_back(cap);
        }
        for (DungeonDoorway way : next.doorways)
        {
            way.a += offset;
            way.b += offset;
            way.x += shiftX;
            way.z += shiftZ;
            way.floor = floor;
            plan.doorways.push_back(way);
        }
        plan.complete = plan.complete && next.complete;
    }
    if (m_floors > 1)
    {
        markSteps(plan);
    }

    clear(scene);
    m_plan = std::move(plan);
    Node* built = scene.createEmptyNode(self, kContainerName);
    if (!built)
    {
        m_error = "the scene could not make a node";
        return false;
    }
    const Matrix4& world = built->worldMatrix();
    for (std::size_t i = 0; i < m_plan.rooms.size(); ++i)
    {
        const DungeonRoom& room = m_plan.rooms[i];
        const DungeonRoomEntry& entry = m_rooms[static_cast<std::size_t>(room.shape)];
        const vector3 local{
            (static_cast<float>(room.x) + static_cast<float>(room.width) * 0.5f) * m_cellSize,
            static_cast<float>(room.floor) * m_floorHeight,
            (static_cast<float>(room.z) + static_cast<float>(room.depth) * 0.5f) * m_cellSize};
        Node* made = scene.instantiate(entry.prefab, built, toWorld(world, local));
        if (!made)
        {
            continue;
        }
        made->setPosition(local);
        made->setEulerDegrees(vector3{0.f, 90.f * static_cast<float>(room.turns), 0.f});
        const char* role = room.role == DungeonRole::Start ? " Start" : (room.role == DungeonRole::End ? " End" : "");
        made->setName("Room " + std::to_string(i) + role);
        // Where this floor leads up to the next: the stairs, in the middle of the room.
        const bool up = std::any_of(room.links.begin(), room.links.end(), [&](int other) {
            return m_plan.rooms[static_cast<std::size_t>(other)].floor > room.floor;
        });
        if (up && !m_stairs.empty())
        {
            if (Node* stairs = scene.instantiate(m_stairs, built, toWorld(world, local)))
            {
                stairs->setPosition(local);
                stairs->setName("Stairs " + std::to_string(room.floor));
            }
            else
            {
                logError("DungeonBuilder: stairs prefab '%s' was not found", m_stairs.c_str());
            }
        }
    }
    removeDoubleWalls(scene, built);
    if (!m_doorCap.empty())
    {
        int number = 0;
        for (const DungeonCap& cap : m_plan.caps)
        {
            // The middle of the cell's edge on that side.
            const vector3 local{
                (static_cast<float>(cap.x) + 0.5f + 0.5f * static_cast<float>(dx(cap.side))) * m_cellSize,
                static_cast<float>(cap.floor) * m_floorHeight,
                (static_cast<float>(cap.z) + 0.5f + 0.5f * static_cast<float>(dz(cap.side))) * m_cellSize};
            Node* made = scene.instantiate(kindPrefab(scene, m_doorCap, cap.kind, m_doorKinds), built, toWorld(world, local));
            if (!made)
            {
                break;
            }
            made->setPosition(local);
            made->setEulerDegrees(vector3{0.f, 90.f * static_cast<float>(static_cast<int>(cap.side)), 0.f});
            made->setName("Cap " + std::to_string(number++));
        }
    }
    return true;
}

bool DungeonBuilder::generatePieces(Scene& scene)
{
    Node* self = node();
    if (m_rooms.empty())
    {
        m_error = "no pieces are listed";
        return false;
    }
    // What each piece prefab has on its four sides: the nodes named for it, each on the side
    // it is nearest.
    m_doorKinds.clear();
    std::vector<DungeonPiece> pieces;
    DungeonPieceSettings settings;
    for (std::size_t i = 0; i < m_rooms.size(); ++i)
    {
        const DungeonRoomEntry& entry = m_rooms[i];
        const nlohmann::json* file = scene.prefabJson(entry.prefab);
        if (!file)
        {
            m_error = "piece prefab '" + entry.prefab + "' was not found";
            return false;
        }
        DungeonPiece piece;
        piece.weight = entry.weight;
        std::vector<vector3> places;
        std::vector<std::string> names;
        collectDoors(*file, Matrix4::identity(), true, m_edgePrefix, places, names);
        for (std::size_t d = 0; d < places.size(); ++d)
        {
            std::string name = names[d].substr(m_edgePrefix.size());
            const std::size_t from = name.find_first_not_of(" \t");
            const std::size_t to = name.find_last_not_of(" \t");
            name = from == std::string::npos ? std::string() : name.substr(from, to - from + 1);
            piece.edges[static_cast<int>(doorAt(places[d], 1, 1, m_cellSize).side)] = name;
        }
        if (!m_startRoom.empty() && entry.prefab == m_startRoom && settings.startPiece < 0)
        {
            settings.startPiece = static_cast<int>(i);
        }
        if (!m_endRoom.empty() && entry.prefab == m_endRoom && settings.endPiece < 0)
        {
            settings.endPiece = static_cast<int>(i);
        }
        pieces.push_back(std::move(piece));
    }
    settings.seed = pickSeed();
    settings.width = m_pieceWidth;
    settings.height = m_pieceHeight;
    settings.roomCount = m_roomCount;
    settings.attempts = m_attempts;
    settings.border = m_borderEdge;
    settings.emptyWeight = m_emptyWeight;
    DungeonPlan plan;
    DungeonPieces cells;
    if (!planPieceDungeon(pieces, settings, plan, cells))
    {
        m_error = "the pieces do not fit together in this grid, or none can be walked through: check the nodes that "
                  "name their sides, the side asked of the rim, and whether cells may be left empty";
        return false;
    }

    clear(scene);
    m_plan = std::move(plan);
    m_pieces = std::move(cells);
    Node* built = scene.createEmptyNode(self, kContainerName);
    if (!built)
    {
        m_error = "the scene could not make a node";
        return false;
    }
    const Matrix4& world = built->worldMatrix();
    int scenery = 0;
    for (int cell = 0; cell < m_pieces.width * m_pieces.height; ++cell)
    {
        const DungeonPieceCell& at = m_pieces.cells[static_cast<std::size_t>(cell)];
        if (at.piece < 0)
        {
            continue;
        }
        const vector3 local{
            (static_cast<float>(cell % m_pieces.width) + 0.5f) * m_cellSize,
            0.f,
            (static_cast<float>(cell / m_pieces.width) + 0.5f) * m_cellSize};
        Node* made = scene.instantiate(m_rooms[static_cast<std::size_t>(at.piece)].prefab, built, toWorld(world, local));
        if (!made)
        {
            continue;
        }
        made->setPosition(local);
        made->setEulerDegrees(vector3{0.f, 90.f * static_cast<float>(at.turns), 0.f});
        if (at.room >= 0)
        {
            const DungeonRole role = m_plan.rooms[static_cast<std::size_t>(at.room)].role;
            made->setName("Room " + std::to_string(at.room) + (role == DungeonRole::Start ? " Start" : (role == DungeonRole::End ? " End" : "")));
        }
        else
        {
            made->setName("Piece " + std::to_string(scenery++));
        }
    }
    removeDoubleWalls(scene, built);
    return true;
}

Node* DungeonBuilder::roomNode(int room) const
{
    const Node* built = container();
    if (!built || room < 0)
    {
        return nullptr;
    }
    const std::string prefix = "Room " + std::to_string(room);
    for (const auto& child : built->children())
    {
        if (!child)
        {
            continue;
        }
        const std::string& name = child->name();
        if (name == prefix || (name.size() > prefix.size() && name.compare(0, prefix.size(), prefix) == 0 && name[prefix.size()] == ' '))
        {
            return child.get();
        }
    }
    return nullptr;
}

int DungeonBuilder::roomAt(const vector3& world) const
{
    const Node* self = node();
    if (!self)
    {
        return -1;
    }
    int x = 0;
    int z = 0;
    int floor = 0;
    if (onTilemap())
    {
        // A tile is a cell, on the tilemap's XY plane.
        const Tilemap* map = tilemap();
        if (!map || !map->node())
        {
            return -1;
        }
        const vector3 local = toWorld(map->node()->worldMatrix().inverse(), world);
        x = static_cast<int>(std::floor(local.x / map->tileSize()));
        z = static_cast<int>(std::floor(local.y / map->tileSize()));
    }
    else
    {
        const vector3 local = toWorld(self->worldMatrix().inverse(), world);
        x = static_cast<int>(std::floor(local.x / m_cellSize));
        z = static_cast<int>(std::floor(local.z / m_cellSize));
        // The floor whose height the point is nearest above: a little under a floor (a foot
        // in a step) is still that floor.
        floor = std::max(0, static_cast<int>(std::floor((local.y + m_floorHeight * 0.25f) / m_floorHeight)));
    }
    for (std::size_t i = 0; i < m_plan.rooms.size(); ++i)
    {
        const DungeonRoom& room = m_plan.rooms[i];
        if (room.free)
        {
            // Inside its footprint, as the room is turned.
            const vector3 local = toWorld(self->worldMatrix().inverse(), world);
            float ox = 0.f;
            float oz = 0.f;
            turnedXZ(local.x - room.px, local.z - room.pz, -room.yaw, ox, oz);
            if (std::fabs(ox) <= room.halfX && std::fabs(oz) <= room.halfZ)
            {
                return static_cast<int>(i);
            }
            continue;
        }
        if (room.floor == floor && x >= room.x && z >= room.z && x < room.x + room.width && z < room.z + room.depth)
        {
            return static_cast<int>(i);
        }
    }
    return -1;
}

vector3 DungeonBuilder::roomCenter(int room) const
{
    const Node* self = node();
    if (!self || room < 0 || room >= static_cast<int>(m_plan.rooms.size()))
    {
        return vector3{};
    }
    const DungeonRoom& at = m_plan.rooms[static_cast<std::size_t>(room)];
    if (onTilemap())
    {
        const Tilemap* map = tilemap();
        if (!map || !map->node())
        {
            return vector3{};
        }
        return toWorld(
            map->node()->worldMatrix(),
            vector3{
                (static_cast<float>(at.x) + static_cast<float>(at.width) * 0.5f) * map->tileSize(),
                (static_cast<float>(at.z) + static_cast<float>(at.depth) * 0.5f) * map->tileSize(),
                0.f});
    }
    const Matrix4 place = roomPlace(at);
    return toWorld(self->worldMatrix(), vector3{place.m[12], place.m[13], place.m[14]});
}

bool DungeonBuilder::takeStart()
{
    if (m_started)
    {
        return false;
    }
    m_started = true;
    return m_generateOnStart;
}

} // namespace mh
