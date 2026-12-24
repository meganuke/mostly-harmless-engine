#include "MostlyHarmless/Fracture.h"

#include "MostlyHarmless/Mesh.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <unordered_map>

namespace mh
{
namespace
{

// What is kept of a cut is where dot(normal, p) <= offset.
struct Plane
{
    vector3 normal;
    float offset = 0.f;
};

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

// Keeps what a polygon has on the kept side of a plane.
void keep(std::vector<Vertex>& polygon, std::vector<Vertex>& scratch, const Plane& plane)
{
    scratch.clear();
    const std::size_t count = polygon.size();
    for (std::size_t i = 0; i < count; ++i)
    {
        const Vertex& a = polygon[i];
        const Vertex& b = polygon[(i + 1) % count];
        const float da = plane.offset - dot(plane.normal, a.position);
        const float db = plane.offset - dot(plane.normal, b.position);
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

bool hasArea(const std::vector<Vertex>& polygon)
{
    if (polygon.size() < 3)
    {
        return false;
    }
    vector3 area;
    for (std::size_t k = 1; k + 1 < polygon.size(); ++k)
    {
        area = area + cross(polygon[k].position - polygon[0].position, polygon[k + 1].position - polygon[0].position);
    }
    return area.lengthSquared() >= 1.0e-14f;
}

// A point by its bits, so that the same point found from two triangles is one key.
struct PointKey
{
    std::uint32_t x = 0;
    std::uint32_t y = 0;
    std::uint32_t z = 0;
    bool operator==(const PointKey& other) const { return x == other.x && y == other.y && z == other.z; }
};

struct PointKeyHash
{
    std::size_t operator()(const PointKey& key) const
    {
        std::uint64_t hash = 0x9E3779B97F4A7C15ull;
        for (const std::uint32_t word : {key.x, key.y, key.z})
        {
            hash = (hash ^ word) * 0x9E3779B97F4A7C15ull;
            hash ^= hash >> 32;
        }
        return static_cast<std::size_t>(hash);
    }
};

PointKey keyOf(const vector3& point)
{
    PointKey key;
    // Adding 0 turns a negative zero into zero: the two are one point.
    const float values[3] = {point.x + 0.f, point.y + 0.f, point.z + 0.f};
    std::memcpy(&key.x, &values[0], 4);
    std::memcpy(&key.y, &values[1], 4);
    std::memcpy(&key.z, &values[2], 4);
    return key;
}

bool before(const vector3& a, const vector3& b)
{
    if (a.x != b.x)
    {
        return a.x < b.x;
    }
    if (a.y != b.y)
    {
        return a.y < b.y;
    }
    return a.z < b.z;
}

// Where an edge crosses the plane, worked out from its two ends in one order whichever
// triangle asks, so that two triangles that share the edge get the same point to the bit.
vector3 crossing(const vector3& p, float sp, const vector3& q, float sq)
{
    if (before(q, p))
    {
        return q + (p - q) * (sq / (sq - sp));
    }
    return p + (q - p) * (sp / (sp - sq));
}

struct Point2
{
    float x = 0.f;
    float y = 0.f;
};

float cross2(const Point2& a, const Point2& b, const Point2& c)
{
    return (b.x - a.x) * (c.y - a.y) - (b.y - a.y) * (c.x - a.x);
}

// Two directions across the normal that, with it, are a right-handed set: seen from where
// the normal points, a turn from the first to the second is counter-clockwise.
void planeAxes(const vector3& normal, vector3& u, vector3& v)
{
    const vector3 other = std::fabs(normal.y) < 0.9f ? vector3{0.f, 1.f, 0.f} : vector3{1.f, 0.f, 0.f};
    u = cross(other, normal).normalized();
    v = cross(normal, u);
}

// The triangles of a polygon that is counter-clockwise and does not cross itself, by
// cutting off its ears. What cannot be cut that way is given as a fan.
void triangulate(const std::vector<Point2>& points, std::vector<int>& order, std::vector<int>& triangles, float tiny)
{
    while (order.size() > 3)
    {
        bool cut = false;
        const std::size_t count = order.size();
        for (std::size_t i = 0; i < count && !cut; ++i)
        {
            const int prev = order[(i + count - 1) % count];
            const int here = order[i];
            const int next = order[(i + 1) % count];
            if (cross2(points[prev], points[here], points[next]) <= tiny)
            {
                continue;
            }
            bool holds = false;
            for (std::size_t k = 0; k < count && !holds; ++k)
            {
                const int other = order[k];
                if (other == prev || other == here || other == next)
                {
                    continue;
                }
                const Point2& p = points[other];
                holds = cross2(points[prev], points[here], p) > tiny && cross2(points[here], points[next], p) > tiny &&
                        cross2(points[next], points[prev], p) > tiny;
            }
            if (holds)
            {
                continue;
            }
            triangles.insert(triangles.end(), {prev, here, next});
            order.erase(order.begin() + static_cast<std::ptrdiff_t>(i));
            cut = true;
        }
        if (!cut)
        {
            break;
        }
    }
    for (std::size_t k = 1; k + 1 < order.size(); ++k)
    {
        triangles.insert(triangles.end(), {order[0], order[k], order[k + 1]});
    }
}

// The lines the source's triangles leave on a plane, each from one point to the next with
// the inside of the solid on its left as seen from where the normal points, joined into
// closed loops; and those loops filled. Appends the faces, which look along the normal.
int section(const FractureSource& source, const Plane& plane, float uvScale, std::vector<Vertex>& out)
{
    struct Segment
    {
        vector3 from;
        vector3 to;
        bool used = false;
    };
    std::vector<Segment> segments;
    for (std::size_t i = 0; i + 2 < source.indexCount; i += 3)
    {
        const std::uint32_t corner[3] = {source.indices[i], source.indices[i + 1], source.indices[i + 2]};
        if (corner[0] >= source.vertexCount || corner[1] >= source.vertexCount || corner[2] >= source.vertexCount)
        {
            continue;
        }
        const vector3 p[3] = {source.vertices[corner[0]].position, source.vertices[corner[1]].position, source.vertices[corner[2]].position};
        const float s[3] = {dot(plane.normal, p[0]) - plane.offset, dot(plane.normal, p[1]) - plane.offset, dot(plane.normal, p[2]) - plane.offset};
        const bool over[3] = {s[0] >= 0.f, s[1] >= 0.f, s[2] >= 0.f};
        if (over[0] == over[1] && over[1] == over[2])
        {
            continue;
        }
        vector3 ends[2];
        int found = 0;
        for (int edge = 0; edge < 3 && found < 2; ++edge)
        {
            const int a = edge;
            const int b = (edge + 1) % 3;
            if (over[a] != over[b])
            {
                ends[found++] = crossing(p[a], s[a], p[b], s[b]);
            }
        }
        if (found < 2)
        {
            continue;
        }
        const vector3 facing = cross(p[1] - p[0], p[2] - p[0]);
        Segment segment;
        segment.from = ends[0];
        segment.to = ends[1];
        if (dot(segment.to - segment.from, cross(plane.normal, facing)) < 0.f)
        {
            std::swap(segment.from, segment.to);
        }
        if (!(keyOf(segment.from) == keyOf(segment.to)))
        {
            segments.push_back(segment);
        }
    }
    if (segments.size() < 3)
    {
        return 0;
    }
    std::unordered_multimap<PointKey, std::size_t, PointKeyHash> starts;
    starts.reserve(segments.size());
    for (std::size_t i = 0; i < segments.size(); ++i)
    {
        starts.emplace(keyOf(segments[i].from), i);
    }
    vector3 u;
    vector3 v;
    planeAxes(plane.normal, u, v);
    int added = 0;
    std::vector<vector3> loop;
    std::vector<Point2> flat;
    std::vector<int> order;
    std::vector<int> triangles;
    for (std::size_t first = 0; first < segments.size(); ++first)
    {
        if (segments[first].used)
        {
            continue;
        }
        loop.clear();
        const PointKey home = keyOf(segments[first].from);
        std::size_t at = first;
        bool closed = false;
        while (true)
        {
            segments[at].used = true;
            loop.push_back(segments[at].from);
            const PointKey end = keyOf(segments[at].to);
            if (end == home)
            {
                closed = true;
                break;
            }
            std::size_t next = segments.size();
            const auto range = starts.equal_range(end);
            for (auto it = range.first; it != range.second; ++it)
            {
                if (!segments[it->second].used)
                {
                    next = it->second;
                    break;
                }
            }
            if (next == segments.size())
            {
                break;
            }
            at = next;
        }
        if (!closed || loop.size() < 3)
        {
            continue;
        }
        // On the plane, without the points that lie on the line between their neighbours.
        flat.clear();
        float reach = 0.f;
        for (const vector3& point : loop)
        {
            flat.push_back({dot(point, u), dot(point, v)});
        }
        for (const Point2& point : flat)
        {
            reach = std::max(reach, std::max(std::fabs(point.x - flat[0].x), std::fabs(point.y - flat[0].y)));
        }
        const float tiny = reach * reach * 1.0e-7f;
        order.clear();
        for (std::size_t i = 0; i < flat.size(); ++i)
        {
            order.push_back(static_cast<int>(i));
        }
        bool dropped = true;
        while (dropped && order.size() > 3)
        {
            dropped = false;
            for (std::size_t i = 0; i < order.size() && order.size() > 3; ++i)
            {
                const std::size_t count = order.size();
                const Point2& a = flat[order[(i + count - 1) % count]];
                const Point2& b = flat[order[i]];
                const Point2& c = flat[order[(i + 1) % count]];
                // On the line, and between the two: a point that turns back is kept.
                if (std::fabs(cross2(a, b, c)) <= tiny && (b.x - a.x) * (c.x - b.x) + (b.y - a.y) * (c.y - b.y) >= 0.f)
                {
                    order.erase(order.begin() + static_cast<std::ptrdiff_t>(i));
                    dropped = true;
                    --i;
                }
            }
        }
        if (order.size() < 3)
        {
            continue;
        }
        float area = 0.f;
        for (std::size_t i = 0; i < order.size(); ++i)
        {
            const Point2& a = flat[order[i]];
            const Point2& b = flat[order[(i + 1) % order.size()]];
            area += a.x * b.y - b.x * a.y;
        }
        // A loop that goes the other way round is the edge of a hollow: filled over by the
        // loop it is in.
        if (area <= tiny)
        {
            continue;
        }
        triangles.clear();
        triangulate(flat, order, triangles, tiny);
        for (const int index : triangles)
        {
            Vertex vertex;
            vertex.position = loop[static_cast<std::size_t>(index)];
            vertex.normal = plane.normal;
            vertex.tangent = u;
            vertex.bitangentSign = 1.f;
            vertex.texCoord = {flat[static_cast<std::size_t>(index)].x * uvScale, flat[static_cast<std::size_t>(index)].y * uvScale};
            out.push_back(vertex);
        }
        added += static_cast<int>(triangles.size() / 3);
    }
    return added;
}

// The same face seen from the other side.
void turned(const std::vector<Vertex>& faces, std::vector<Vertex>& out)
{
    out.clear();
    out.reserve(faces.size());
    for (std::size_t i = 0; i + 2 < faces.size(); i += 3)
    {
        for (const std::size_t k : {i, i + 2, i + 1})
        {
            Vertex vertex = faces[k];
            vertex.normal = vertex.normal * -1.f;
            vertex.bitangentSign = -vertex.bitangentSign;
            out.push_back(vertex);
        }
    }
}

std::uint32_t nextRandom(std::uint32_t& state)
{
    state ^= state << 13;
    state ^= state >> 17;
    state ^= state << 5;
    return state;
}

float unitRandom(std::uint32_t& state)
{
    return static_cast<float>(nextRandom(state) >> 8) / 16777216.f;
}

} // namespace

int meshSection(const FractureSource& source, const vector3& normal, float offset, float uvScale, std::vector<Vertex>& triangles)
{
    if (!source.vertices || !source.indices || source.indexCount < 3 || normal.lengthSquared() < 1.0e-12f)
    {
        return 0;
    }
    const float length = normal.length();
    Plane plane;
    plane.normal = normal * (1.f / length);
    plane.offset = offset / length;
    return section(source, plane, uvScale, triangles);
}

float enclosedVolume(const Vertex* vertices, const std::uint32_t* indices, std::size_t indexCount)
{
    if (!vertices || !indices || indexCount < 3)
    {
        return 0.f;
    }
    // From one of its own points, so that a small solid far from the origin keeps its digits.
    const vector3 from = vertices[indices[0]].position;
    double sum = 0.0;
    for (std::size_t i = 0; i + 2 < indexCount; i += 3)
    {
        const vector3 a = vertices[indices[i]].position - from;
        const vector3 b = vertices[indices[i + 1]].position - from;
        const vector3 c = vertices[indices[i + 2]].position - from;
        sum += static_cast<double>(dot(a, cross(b, c)));
    }
    return static_cast<float>(sum / 6.0);
}

bool fracture(const FractureSource& source, const FractureSettings& settings, Fractured& out)
{
    out = Fractured{};
    if (!source.vertices || !source.indices || source.indexCount < 3 || source.vertexCount < 3)
    {
        return false;
    }
    // The parts, and the box round what they use.
    std::vector<FractureRange> parts;
    for (int p = 0; p < source.partCount && source.parts; ++p)
    {
        FractureRange range = source.parts[p];
        range.offset = static_cast<std::uint32_t>(std::min<std::size_t>(range.offset, source.indexCount));
        range.count = static_cast<std::uint32_t>(std::min<std::size_t>(range.count, source.indexCount - range.offset));
        parts.push_back(range);
    }
    if (parts.empty())
    {
        parts.push_back({0, static_cast<std::uint32_t>(source.indexCount)});
    }
    vector3 low;
    vector3 high;
    bool any = false;
    // An edge and the one that runs back along it cancel: in a solid nothing is left.
    struct EdgeKey
    {
        PointKey from;
        PointKey to;
        bool operator==(const EdgeKey& other) const { return from == other.from && to == other.to; }
    };
    struct EdgeKeyHash
    {
        std::size_t operator()(const EdgeKey& key) const
        {
            return PointKeyHash{}(key.from) * 31u + PointKeyHash{}(key.to);
        }
    };
    std::unordered_map<EdgeKey, int, EdgeKeyHash> edges;
    const auto edgeKey = [](const vector3& a, const vector3& b) { return EdgeKey{keyOf(a), keyOf(b)}; };
    for (const FractureRange& part : parts)
    {
        for (std::uint32_t i = part.offset; i + 2 < part.offset + part.count; i += 3)
        {
            const std::uint32_t corner[3] = {source.indices[i], source.indices[i + 1], source.indices[i + 2]};
            if (corner[0] >= source.vertexCount || corner[1] >= source.vertexCount || corner[2] >= source.vertexCount)
            {
                continue;
            }
            for (int k = 0; k < 3; ++k)
            {
                const vector3& point = source.vertices[corner[k]].position;
                if (!any)
                {
                    low = point;
                    high = point;
                    any = true;
                }
                low = {std::min(low.x, point.x), std::min(low.y, point.y), std::min(low.z, point.z)};
                high = {std::max(high.x, point.x), std::max(high.y, point.y), std::max(high.z, point.z)};
                const vector3& next = source.vertices[corner[(k + 1) % 3]].position;
                if (keyOf(point) == keyOf(next))
                {
                    continue;
                }
                if (before(point, next))
                {
                    ++edges[edgeKey(point, next)];
                }
                else
                {
                    --edges[edgeKey(next, point)];
                }
            }
        }
    }
    if (!any)
    {
        return false;
    }
    bool solid = !edges.empty();
    for (const auto& edge : edges)
    {
        solid = solid && edge.second == 0;
    }
    // The sides of the box the pieces are kept in, when there is one.
    std::vector<Plane> walls;
    if (settings.within)
    {
        low = {std::max(low.x, settings.withinMin.x), std::max(low.y, settings.withinMin.y), std::max(low.z, settings.withinMin.z)};
        high = {std::min(high.x, settings.withinMax.x), std::min(high.y, settings.withinMax.y), std::min(high.z, settings.withinMax.z)};
        if (high.x < low.x || high.y < low.y || high.z < low.z)
        {
            return false;
        }
        for (int axis = 0; axis < 3; ++axis)
        {
            vector3 along;
            (axis == 0 ? along.x : (axis == 1 ? along.y : along.z)) = 1.f;
            walls.push_back(Plane{along, dot(along, settings.withinMax)});
            walls.push_back(Plane{along * -1.f, -dot(along, settings.withinMin)});
        }
    }
    const vector3 size = high - low;
    const float sizes[3] = {std::max(size.x, 1.0e-4f), std::max(size.y, 1.0e-4f), std::max(size.z, 1.0e-4f)};

    // The points: one in each of as many cells of a grid over the box, the cells as near
    // cubes as the box lets them be, so the pieces are of a size and a thin wall breaks
    // across and not into leaves.
    const int wanted = std::clamp(settings.pieces, 2, 64);
    int cells[3] = {1, 1, 1};
    while (cells[0] * cells[1] * cells[2] < wanted)
    {
        int widest = 0;
        for (int axis = 1; axis < 3; ++axis)
        {
            if (sizes[axis] / static_cast<float>(cells[axis]) > sizes[widest] / static_cast<float>(cells[widest]))
            {
                widest = axis;
            }
        }
        ++cells[widest];
    }
    std::uint32_t state = settings.seed * 2654435761u + 0x9E3779B9u;
    state = state != 0 ? state : 1u;
    const int total = cells[0] * cells[1] * cells[2];
    std::vector<int> picked(static_cast<std::size_t>(total));
    for (int i = 0; i < total; ++i)
    {
        picked[static_cast<std::size_t>(i)] = i;
    }
    for (int i = total - 1; i > 0; --i)
    {
        std::swap(picked[static_cast<std::size_t>(i)], picked[nextRandom(state) % static_cast<std::uint32_t>(i + 1)]);
    }
    std::vector<vector3> seeds;
    for (int i = 0; i < wanted; ++i)
    {
        const int cell = picked[static_cast<std::size_t>(i)];
        const int at[3] = {cell % cells[0], (cell / cells[0]) % cells[1], cell / (cells[0] * cells[1])};
        float where[3];
        for (int axis = 0; axis < 3; ++axis)
        {
            const float step = sizes[axis] / static_cast<float>(cells[axis]);
            where[axis] = (static_cast<float>(at[axis]) + 0.5f + (unitRandom(state) - 0.5f) * 0.8f) * step;
        }
        seeds.push_back(low + vector3{where[0], where[1], where[2]});
    }

    // Each piece: what is nearer its point than any other.
    const std::size_t count = seeds.size();
    std::vector<std::vector<Plane>> planes(count);
    for (std::size_t i = 0; i < count; ++i)
    {
        for (std::size_t j = 0; j < count; ++j)
        {
            if (i == j)
            {
                continue;
            }
            const vector3 toward = seeds[j] - seeds[i];
            Plane plane;
            plane.normal = toward.normalized();
            plane.offset = dot(plane.normal, (seeds[i] + seeds[j]) * 0.5f);
            planes[i].push_back(plane);
        }
    }
    // The plane between i and j is planes[i] at this place.
    const auto planeAt = [](std::size_t i, std::size_t j) { return j < i ? j : j - 1; };
    const std::size_t lists = parts.size() + 1;
    std::vector<std::vector<std::vector<Vertex>>> made(count, std::vector<std::vector<Vertex>>(lists));
    std::vector<Vertex> polygon;
    std::vector<Vertex> scratch;
    const auto addPolygon = [&](std::vector<Vertex>& list) {
        for (std::size_t k = 1; k + 1 < polygon.size(); ++k)
        {
            list.push_back(polygon[0]);
            list.push_back(polygon[k]);
            list.push_back(polygon[k + 1]);
        }
    };
    for (std::size_t p = 0; p < parts.size(); ++p)
    {
        for (std::uint32_t i = parts[p].offset; i + 2 < parts[p].offset + parts[p].count; i += 3)
        {
            const std::uint32_t corner[3] = {source.indices[i], source.indices[i + 1], source.indices[i + 2]};
            if (corner[0] >= source.vertexCount || corner[1] >= source.vertexCount || corner[2] >= source.vertexCount)
            {
                continue;
            }
            for (std::size_t piece = 0; piece < count; ++piece)
            {
                polygon.assign({source.vertices[corner[0]], source.vertices[corner[1]], source.vertices[corner[2]]});
                for (const Plane& wall : walls)
                {
                    keep(polygon, scratch, wall);
                    if (polygon.size() < 3)
                    {
                        break;
                    }
                }
                for (std::size_t k = 0; k < planes[piece].size() && polygon.size() >= 3; ++k)
                {
                    keep(polygon, scratch, planes[piece][k]);
                }
                if (hasArea(polygon))
                {
                    addPolygon(made[piece][p]);
                }
            }
        }
    }

    // The faces inside: between each two pieces, the section of the solid by the plane
    // between them, kept by each to its own cell and seen by each from its own side. Of a
    // source that is no solid, the section of its box.
    const bool boxed = !solid && std::min(size.x, std::min(size.y, size.z)) >= 0.02f;
    if (solid || boxed)
    {
        std::vector<Vertex> faces;
        std::vector<Vertex> back;
        for (std::size_t i = 0; i < count; ++i)
        {
            for (std::size_t j = i + 1; j < count; ++j)
            {
                const Plane& plane = planes[i][planeAt(i, j)];
                faces.clear();
                if (solid)
                {
                    section(source, plane, settings.uvScale, faces);
                }
                else
                {
                    // A square on the plane wider than the box, cut down to it.
                    vector3 u;
                    vector3 v;
                    planeAxes(plane.normal, u, v);
                    const float reach = size.length() * 2.f + 1.f;
                    const vector3 middle = (low + high) * 0.5f;
                    const vector3 onPlane = middle + plane.normal * (plane.offset - dot(plane.normal, middle));
                    polygon.clear();
                    for (const auto& corner : {std::pair<float, float>{-1.f, -1.f}, {1.f, -1.f}, {1.f, 1.f}, {-1.f, 1.f}})
                    {
                        Vertex vertex;
                        vertex.position = onPlane + u * (corner.first * reach) + v * (corner.second * reach);
                        vertex.normal = plane.normal;
                        vertex.tangent = u;
                        vertex.texCoord = {dot(vertex.position, u) * settings.uvScale, dot(vertex.position, v) * settings.uvScale};
                        polygon.push_back(vertex);
                    }
                    for (int axis = 0; axis < 3 && polygon.size() >= 3; ++axis)
                    {
                        vector3 along;
                        (axis == 0 ? along.x : (axis == 1 ? along.y : along.z)) = 1.f;
                        keep(polygon, scratch, Plane{along, dot(along, high)});
                        if (polygon.size() >= 3)
                        {
                            keep(polygon, scratch, Plane{along * -1.f, -dot(along, low)});
                        }
                    }
                    if (hasArea(polygon))
                    {
                        addPolygon(faces);
                    }
                }
                if (faces.empty())
                {
                    continue;
                }
                turned(faces, back);
                for (int side = 0; side < 2; ++side)
                {
                    const std::size_t piece = side == 0 ? i : j;
                    const std::size_t other = side == 0 ? j : i;
                    const std::vector<Vertex>& seen = side == 0 ? faces : back;
                    const std::size_t skip = planeAt(piece, other);
                    for (std::size_t t = 0; t + 2 < seen.size(); t += 3)
                    {
                        polygon.assign({seen[t], seen[t + 1], seen[t + 2]});
                        for (std::size_t k = 0; k < walls.size() && polygon.size() >= 3; ++k)
                        {
                            keep(polygon, scratch, walls[k]);
                        }
                        for (std::size_t k = 0; k < planes[piece].size() && polygon.size() >= 3; ++k)
                        {
                            if (k != skip)
                            {
                                keep(polygon, scratch, planes[piece][k]);
                            }
                        }
                        if (hasArea(polygon))
                        {
                            addPolygon(made[piece][parts.size()]);
                        }
                    }
                }
            }
        }
        // And where the sides of the box go through the solid: the section there, shared
        // out among the pieces that reach it.
        for (std::size_t w = 0; solid && w < walls.size(); ++w)
        {
            faces.clear();
            if (section(source, walls[w], settings.uvScale, faces) == 0)
            {
                continue;
            }
            for (std::size_t piece = 0; piece < count; ++piece)
            {
                for (std::size_t t = 0; t + 2 < faces.size(); t += 3)
                {
                    polygon.assign({faces[t], faces[t + 1], faces[t + 2]});
                    for (std::size_t k = 0; k < walls.size() && polygon.size() >= 3; ++k)
                    {
                        if (k != w)
                        {
                            keep(polygon, scratch, walls[k]);
                        }
                    }
                    for (std::size_t k = 0; k < planes[piece].size() && polygon.size() >= 3; ++k)
                    {
                        keep(polygon, scratch, planes[piece][k]);
                    }
                    if (hasArea(polygon))
                    {
                        addPolygon(made[piece][parts.size()]);
                    }
                }
            }
        }
    }

    out.parts = static_cast<int>(parts.size());
    out.solid = solid;
    for (std::size_t piece = 0; piece < count; ++piece)
    {
        std::size_t triangles = 0;
        for (std::size_t list = 0; list < lists; ++list)
        {
            triangles += made[piece][list].size();
        }
        // A cell with nothing of the mesh in it.
        if (triangles == 0)
        {
            continue;
        }
        FracturePiece record;
        const std::size_t firstIndex = out.indices.size();
        vector3 lowest;
        vector3 highest;
        bool started = false;
        for (std::size_t list = 0; list < lists; ++list)
        {
            FractureRange range;
            range.offset = static_cast<std::uint32_t>(out.indices.size());
            for (const Vertex& vertex : made[piece][list])
            {
                out.indices.push_back(static_cast<std::uint32_t>(out.vertices.size()));
                out.vertices.push_back(vertex);
                if (!started)
                {
                    lowest = vertex.position;
                    highest = vertex.position;
                    started = true;
                }
                lowest = {std::min(lowest.x, vertex.position.x), std::min(lowest.y, vertex.position.y), std::min(lowest.z, vertex.position.z)};
                highest = {std::max(highest.x, vertex.position.x), std::max(highest.y, vertex.position.y), std::max(highest.z, vertex.position.z)};
            }
            range.count = static_cast<std::uint32_t>(out.indices.size()) - range.offset;
            record.ranges.push_back(range);
        }
        record.centre = (lowest + highest) * 0.5f;
        record.halfExtents = (highest - lowest) * 0.5f;
        record.volume = solid ? enclosedVolume(out.vertices.data(), out.indices.data() + firstIndex, out.indices.size() - firstIndex) : 0.f;
        out.pieces.push_back(std::move(record));
    }
    return !out.pieces.empty();
}

bool fractureMesh(const Mesh& mesh, const FractureSettings& settings, Fractured& out)
{
    std::vector<FractureRange> parts;
    for (const SubMesh& sub : mesh.subMeshes())
    {
        parts.push_back({sub.indexOffset, sub.indexCount});
    }
    FractureSource source;
    source.vertices = mesh.vertices();
    source.vertexCount = mesh.vertexCount();
    source.indices = mesh.indices();
    source.indexCount = mesh.indexCount();
    source.parts = parts.empty() ? nullptr : parts.data();
    source.partCount = static_cast<int>(parts.size());
    return fracture(source, settings, out);
}

} // namespace mh
