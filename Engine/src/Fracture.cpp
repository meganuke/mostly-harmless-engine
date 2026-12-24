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
    // An end that is on the plane is the point, as it is: worked out from the other end it
    // would come out a digit off, and differently for each edge that meets there.
    if (sp == 0.f)
    {
        return p;
    }
    if (sq == 0.f)
    {
        return q;
    }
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
            const float near2 = tiny;
            const auto same = [near2](const Point2& a, const Point2& b) { return (a.x - b.x) * (a.x - b.x) + (a.y - b.y) * (a.y - b.y) <= near2; };
            for (std::size_t k = 0; k < count && !holds; ++k)
            {
                const int other = order[k];
                if (other == prev || other == here || other == next)
                {
                    continue;
                }
                const Point2& p = points[other];
                // A point where a corner of the ear is (a line to a hollow passes its ends
                // twice) is not in the way.
                if (same(p, points[prev]) || same(p, points[here]) || same(p, points[next]))
                {
                    continue;
                }
                // A corner that turns inward, or does not turn, is in the way when it is on
                // the ear's own sides as well as inside it: the line of a hollow that lies
                // along the cut the ear would make. One that turns outward only when inside.
                const bool outward = cross2(points[order[(k + count - 1) % count]], p, points[order[(k + 1) % count]]) > tiny;
                const float within = outward ? tiny : -tiny;
                holds = cross2(points[prev], points[here], p) > within && cross2(points[here], points[next], p) > within &&
                        cross2(points[next], points[prev], p) > within;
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

// A line round a hollow (clockwise) joined to the line round the solid it is in
// (counter-clockwise), so that the two are one line that ears can be cut off: from the
// hollow's point farthest along x straight on to the outer line, where a point is put for
// it; round the hollow; and back. Nothing is in the way of that, the nearest thing along a
// ray being what it is drawn to, and no two hollows are joined at one point. False when
// the ray meets no outer line.
bool bridge(std::vector<Point2>& points, std::vector<vector3>& places, std::vector<int>& outer, const std::vector<int>& given)
{
    if (given.size() < 3 || outer.size() < 3)
    {
        return false;
    }
    std::size_t start = 0;
    for (std::size_t i = 1; i < given.size(); ++i)
    {
        if (points[static_cast<std::size_t>(given[i])].x > points[static_cast<std::size_t>(given[start])].x)
        {
            start = i;
        }
    }
    // The way along x from that point may run through a corner of the outer line, or along
    // a stretch of it: two hollows whose sides are in one line, the second already joined.
    // What the way meets there cannot be told, so it starts a little along one of the two
    // sides of the hollow that meet at the point instead, from where it is clear.
    float lowX = points[static_cast<std::size_t>(outer[0])].x;
    float highX = lowX;
    float lowY = points[static_cast<std::size_t>(outer[0])].y;
    float highY = lowY;
    for (const int index : outer)
    {
        const Point2& point = points[static_cast<std::size_t>(index)];
        lowX = std::min(lowX, point.x);
        highX = std::max(highX, point.x);
        lowY = std::min(lowY, point.y);
        highY = std::max(highY, point.y);
    }
    const float touch = std::max(highX - lowX, highY - lowY) * 1.0e-5f;
    const auto clear = [&](const Point2& at, std::size_t onSide) {
        for (const int index : outer)
        {
            const Point2& point = points[static_cast<std::size_t>(index)];
            if (point.x >= at.x - touch && std::fabs(point.y - at.y) <= touch)
            {
                return false;
            }
        }
        // Nor may it cross the hollow itself (onSide: the side it starts on, none for a corner).
        for (std::size_t i = 0; i < given.size(); ++i)
        {
            if (i == onSide)
            {
                continue;
            }
            const Point2& a = points[static_cast<std::size_t>(given[i])];
            const Point2& b = points[static_cast<std::size_t>(given[(i + 1) % given.size()])];
            if ((a.y > at.y) == (b.y > at.y))
            {
                continue;
            }
            if (a.x + (at.y - a.y) / (b.y - a.y) * (b.x - a.x) > at.x + touch)
            {
                return false;
            }
        }
        return true;
    };
    std::vector<int> hole = given;
    Point2 from = points[static_cast<std::size_t>(given[start])];
    if (!clear(from, given.size()))
    {
        bool moved = false;
        for (const float share : {0.5f, 0.25f, 0.75f, 0.1f})
        {
            for (const bool forward : {true, false})
            {
                // Once it has a place to start from, `start` is a place in `hole`, not in `given`.
                if (moved)
                {
                    continue;
                }
                // The side from the point to the next corner, or from the corner before to it.
                const std::size_t side = forward ? start : (start + given.size() - 1) % given.size();
                const std::size_t a = static_cast<std::size_t>(given[start]);
                const std::size_t b = static_cast<std::size_t>(given[forward ? (start + 1) % given.size() : side]);
                if (std::fabs(points[b].y - points[a].y) <= touch)
                {
                    continue;
                }
                const Point2 at{points[a].x + (points[b].x - points[a].x) * share, points[a].y + (points[b].y - points[a].y) * share};
                if (!clear(at, side))
                {
                    continue;
                }
                const int made = static_cast<int>(points.size());
                points.push_back(at);
                places.push_back(places[a] + (places[b] - places[a]) * share);
                hole.insert(hole.begin() + static_cast<std::ptrdiff_t>(side + 1), made);
                start = side + 1;
                from = at;
                moved = true;
            }
        }
    }
    const std::size_t count = outer.size();
    std::size_t edge = count;
    float nearest = 3.0e38f;
    float along = 0.f;
    for (std::size_t i = 0; i < count; ++i)
    {
        const Point2& a = points[static_cast<std::size_t>(outer[i])];
        const Point2& b = points[static_cast<std::size_t>(outer[(i + 1) % count])];
        if ((a.y > from.y) == (b.y > from.y))
        {
            continue;
        }
        const float t = (from.y - a.y) / (b.y - a.y);
        const float x = a.x + t * (b.x - a.x);
        if (x >= from.x && x < nearest)
        {
            nearest = x;
            edge = i;
            along = t;
        }
    }
    if (edge == count)
    {
        return false;
    }
    const std::size_t a = static_cast<std::size_t>(outer[edge]);
    const std::size_t b = static_cast<std::size_t>(outer[(edge + 1) % count]);
    const int met = static_cast<int>(points.size());
    points.push_back({nearest, from.y});
    places.push_back(places[a] + (places[b] - places[a]) * along);
    std::vector<int> joined;
    joined.reserve(count + hole.size() + 3);
    for (std::size_t i = 0; i <= edge; ++i)
    {
        joined.push_back(outer[i]);
    }
    joined.push_back(met);
    for (std::size_t i = 0; i <= hole.size(); ++i)
    {
        joined.push_back(hole[(start + i) % hole.size()]);
    }
    joined.push_back(met);
    for (std::size_t i = edge + 1; i < count; ++i)
    {
        joined.push_back(outer[i]);
    }
    outer.swap(joined);
    return true;
}

// The lines the source's triangles leave on a plane, each from one point to the next with
// the inside of the solid on its left as seen from where the normal points, joined into
// closed loops; and what is inside them filled. A loop that runs counter-clockwise is round
// the solid, one that runs clockwise is round a hollow in it: the face is what is between a
// loop and the hollows in it. Appends the faces, which look along the normal.
//
// The ends of the lines are joined when they are next to nothing apart, not only when they
// are the same to the bit: a mesh that was itself cut (a block, with the faces of its cuts)
// has corners that were worked out two ways and are a digit apart, and edges that end
// part of the way along another.
int section(const FractureSource& source, const Plane& plane, float uvScale, std::vector<Vertex>& out)
{
    struct Segment
    {
        vector3 from;
        vector3 to;
        bool used = false;
    };
    std::vector<Segment> segments;
    vector3 low;
    vector3 high;
    // The edges of the triangles that lie in the plane and look along its normal, by their
    // two ends: where the solid under the plane ends at the plane, with a face of its own.
    struct LidKey
    {
        PointKey a;
        PointKey b;
        bool operator==(const LidKey& other) const { return a == other.a && b == other.b; }
    };
    struct LidKeyHash
    {
        std::size_t operator()(const LidKey& key) const { return PointKeyHash{}(key.a) * 31u + PointKeyHash{}(key.b); }
    };
    // How many of those triangles have the edge, the way the last of them runs along it,
    // and whether a line of the cut ran along it.
    struct Lid
    {
        int count = 0;
        vector3 from;
        vector3 to;
        bool met = false;
    };
    std::unordered_map<LidKey, Lid, LidKeyHash> lids;
    const auto lidKey = [](const vector3& a, const vector3& b) { return before(a, b) ? LidKey{keyOf(a), keyOf(b)} : LidKey{keyOf(b), keyOf(a)}; };
    for (std::size_t i = 0; i + 2 < source.indexCount; i += 3)
    {
        const std::uint32_t corner[3] = {source.indices[i], source.indices[i + 1], source.indices[i + 2]};
        if (corner[0] >= source.vertexCount || corner[1] >= source.vertexCount || corner[2] >= source.vertexCount)
        {
            continue;
        }
        const vector3 p[3] = {source.vertices[corner[0]].position, source.vertices[corner[1]].position, source.vertices[corner[2]].position};
        const float s[3] = {dot(plane.normal, p[0]) - plane.offset, dot(plane.normal, p[1]) - plane.offset, dot(plane.normal, p[2]) - plane.offset};
        if (s[0] == 0.f && s[1] == 0.f && s[2] == 0.f && dot(cross(p[1] - p[0], p[2] - p[0]), plane.normal) > 0.f)
        {
            for (int edge = 0; edge < 3; ++edge)
            {
                Lid& lid = lids[lidKey(p[edge], p[(edge + 1) % 3])];
                ++lid.count;
                lid.from = p[edge];
                lid.to = p[(edge + 1) % 3];
            }
        }
    }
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
        // An edge of the triangle that lies in the plane, with a face of the mesh in the
        // plane beside it: that face closes the solid there already, and the line is none
        // of the cut's. It is the outer edge of that face, run the same way.
        if (!lids.empty() && static_cast<int>(s[0] == 0.f) + static_cast<int>(s[1] == 0.f) + static_cast<int>(s[2] == 0.f) == 2)
        {
            const auto found = lids.find(lidKey(ends[0], ends[1]));
            if (found != lids.end() && found->second.count == 1 && keyOf(found->second.from) == keyOf(segment.from))
            {
                found->second.met = true;
                continue;
            }
        }
        segments.push_back(segment);
    }
    // The rest of the outer edges of the faces in the plane, run backwards: with them the
    // lines close round what the solid has under the plane less what those faces cover, so
    // a step at the height of the cut leaves the face of what stands on it and no more.
    for (const auto& entry : lids)
    {
        const Lid& lid = entry.second;
        if (lid.count == 1 && !lid.met && !segments.empty())
        {
            Segment segment;
            segment.from = lid.to;
            segment.to = lid.from;
            segments.push_back(segment);
        }
    }
    if (segments.size() < 3)
    {
        return 0;
    }
    low = segments[0].from;
    high = segments[0].from;
    for (const Segment& segment : segments)
    {
        for (const vector3& point : {segment.from, segment.to})
        {
            low = {std::min(low.x, point.x), std::min(low.y, point.y), std::min(low.z, point.z)};
            high = {std::max(high.x, point.x), std::max(high.y, point.y), std::max(high.z, point.z)};
        }
    }
    // Ends nearer than this are one point: a share of how wide the cut is, and no less than
    // a few steps of the numbers themselves, which far from the origin are coarser than
    // that. A line shorter than half of it adds no point to its loop, but is still followed:
    // several of them in a row are a stretch that has to be crossed.
    const vector3 span = high - low;
    const float widest = std::max(span.x, std::max(span.y, span.z));
    const float farthest = std::max(
        std::max(std::fabs(low.x), std::max(std::fabs(low.y), std::fabs(low.z))), std::max(std::fabs(high.x), std::max(std::fabs(high.y), std::fabs(high.z))));
    const float weld = std::max(std::max(widest * 2.0e-5f, farthest * 4.0e-6f), 1.0e-7f);
    // The beginnings of the lines by where they are, in cells twice that wide: a point's
    // neighbours are in its cell or in one beside it.
    const float grid = weld * 2.f;
    const auto cellOf = [&low, grid](const vector3& point) {
        PointKey key;
        key.x = static_cast<std::uint32_t>(static_cast<std::int32_t>(std::floor((point.x - low.x) / grid)));
        key.y = static_cast<std::uint32_t>(static_cast<std::int32_t>(std::floor((point.y - low.y) / grid)));
        key.z = static_cast<std::uint32_t>(static_cast<std::int32_t>(std::floor((point.z - low.z) / grid)));
        return key;
    };
    std::unordered_multimap<PointKey, std::size_t, PointKeyHash> starts;
    starts.reserve(segments.size());
    for (std::size_t i = 0; i < segments.size(); ++i)
    {
        starts.emplace(cellOf(segments[i].from), i);
    }
    const auto following = [&](const vector3& point) {
        std::size_t best = segments.size();
        float nearest = weld * weld;
        const PointKey middle = cellOf(point);
        for (int dx = -1; dx <= 1; ++dx)
        {
            for (int dy = -1; dy <= 1; ++dy)
            {
                for (int dz = -1; dz <= 1; ++dz)
                {
                    PointKey key;
                    key.x = middle.x + static_cast<std::uint32_t>(dx);
                    key.y = middle.y + static_cast<std::uint32_t>(dy);
                    key.z = middle.z + static_cast<std::uint32_t>(dz);
                    const auto range = starts.equal_range(key);
                    for (auto it = range.first; it != range.second; ++it)
                    {
                        const Segment& candidate = segments[it->second];
                        const float distance = (candidate.from - point).lengthSquared();
                        if (!candidate.used && distance <= nearest)
                        {
                            nearest = distance;
                            best = it->second;
                        }
                    }
                }
            }
        }
        return best;
    };
    vector3 u;
    vector3 v;
    planeAxes(plane.normal, u, v);
    // Every loop that closes: its points on the plane, in the order it runs, without those
    // that lie on the line between their neighbours.
    struct Ring
    {
        std::vector<int> order;
        float area = 0.f;
        float farthest = 0.f;
        int within = -1;
    };
    std::vector<Ring> rings;
    std::vector<vector3> places;
    std::vector<Point2> flat;
    std::vector<vector3> loop;
    for (std::size_t first = 0; first < segments.size(); ++first)
    {
        if (segments[first].used)
        {
            continue;
        }
        loop.clear();
        const vector3 home = segments[first].from;
        std::size_t at = first;
        bool closed = false;
        std::size_t walked = 0;
        while (true)
        {
            segments[at].used = true;
            ++walked;
            if (loop.empty() || (segments[at].from - loop.back()).lengthSquared() > weld * weld * 0.25f)
            {
                loop.push_back(segments[at].from);
            }
            const vector3 end = segments[at].to;
            if (walked >= 3 && (end - home).lengthSquared() <= weld * weld)
            {
                closed = true;
                break;
            }
            const std::size_t next = following(end);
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
        const std::size_t base = flat.size();
        float reach = 0.f;
        for (const vector3& point : loop)
        {
            places.push_back(point);
            flat.push_back({dot(point, u), dot(point, v)});
            reach = std::max(reach, std::max(std::fabs(flat.back().x - flat[base].x), std::fabs(flat.back().y - flat[base].y)));
        }
        const float tiny = reach * reach * 1.0e-7f;
        Ring ring;
        for (std::size_t i = 0; i < loop.size(); ++i)
        {
            ring.order.push_back(static_cast<int>(base + i));
        }
        bool dropped = true;
        while (dropped && ring.order.size() > 3)
        {
            dropped = false;
            for (std::size_t i = 0; i < ring.order.size() && ring.order.size() > 3; ++i)
            {
                const std::size_t count = ring.order.size();
                const Point2& a = flat[static_cast<std::size_t>(ring.order[(i + count - 1) % count])];
                const Point2& b = flat[static_cast<std::size_t>(ring.order[i])];
                const Point2& c = flat[static_cast<std::size_t>(ring.order[(i + 1) % count])];
                // On the line, and between the two: a point that turns back is kept.
                if (std::fabs(cross2(a, b, c)) <= tiny && (b.x - a.x) * (c.x - b.x) + (b.y - a.y) * (c.y - b.y) >= 0.f)
                {
                    ring.order.erase(ring.order.begin() + static_cast<std::ptrdiff_t>(i));
                    dropped = true;
                    --i;
                }
            }
        }
        if (ring.order.size() < 3)
        {
            continue;
        }
        ring.farthest = flat[static_cast<std::size_t>(ring.order[0])].x;
        for (std::size_t i = 0; i < ring.order.size(); ++i)
        {
            const Point2& a = flat[static_cast<std::size_t>(ring.order[i])];
            const Point2& b = flat[static_cast<std::size_t>(ring.order[(i + 1) % ring.order.size()])];
            ring.area += a.x * b.y - b.x * a.y;
            ring.farthest = std::max(ring.farthest, a.x);
        }
        if (std::fabs(ring.area) <= tiny)
        {
            continue;
        }
        rings.push_back(std::move(ring));
    }
    if (rings.empty())
    {
        return 0;
    }
    // A hollow belongs to the smallest loop round a solid that it is in.
    const auto holds = [&flat](const Ring& ring, const Point2& point) {
        bool in = false;
        for (std::size_t i = 0; i < ring.order.size(); ++i)
        {
            const Point2& a = flat[static_cast<std::size_t>(ring.order[i])];
            const Point2& b = flat[static_cast<std::size_t>(ring.order[(i + 1) % ring.order.size()])];
            if ((a.y > point.y) != (b.y > point.y) && point.x < a.x + (point.y - a.y) * (b.x - a.x) / (b.y - a.y))
            {
                in = !in;
            }
        }
        return in;
    };
    for (Ring& hollow : rings)
    {
        if (hollow.area > 0.f)
        {
            continue;
        }
        const Point2& point = flat[static_cast<std::size_t>(hollow.order[0])];
        for (std::size_t i = 0; i < rings.size(); ++i)
        {
            if (rings[i].area > 0.f && holds(rings[i], point) && (hollow.within < 0 || rings[i].area < rings[static_cast<std::size_t>(hollow.within)].area))
            {
                hollow.within = static_cast<int>(i);
            }
        }
    }
    const float tinyAll = std::max(widest * widest * 1.0e-9f, 1.0e-14f);
    int added = 0;
    std::vector<int> order;
    std::vector<int> triangles;
    std::vector<const Ring*> hollows;
    for (std::size_t i = 0; i < rings.size(); ++i)
    {
        if (rings[i].area <= 0.f)
        {
            continue;
        }
        order = rings[i].order;
        // Its hollows, the one farthest along x first: its way to the outer line crosses
        // no other.
        hollows.clear();
        for (const Ring& ring : rings)
        {
            if (ring.area < 0.f && ring.within == static_cast<int>(i))
            {
                hollows.push_back(&ring);
            }
        }
        std::sort(hollows.begin(), hollows.end(), [](const Ring* a, const Ring* b) { return a->farthest > b->farthest; });
        for (const Ring* hollow : hollows)
        {
            // One that finds no way to the outer line is filled over.
            bridge(flat, places, order, hollow->order);
        }
        triangles.clear();
        triangulate(flat, order, triangles, tinyAll);
        for (const int index : triangles)
        {
            Vertex vertex;
            vertex.position = places[static_cast<std::size_t>(index)];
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

bool isSolid(const FractureSource& source)
{
    if (!source.vertices || !source.indices || source.indexCount < 3)
    {
        return false;
    }
    // An edge and the one that runs back along it cancel: in a solid nothing is left.
    struct EdgeKey
    {
        PointKey from;
        PointKey to;
        bool operator==(const EdgeKey& other) const { return from == other.from && to == other.to; }
    };
    struct EdgeKeyHash
    {
        std::size_t operator()(const EdgeKey& key) const { return PointKeyHash{}(key.from) * 31u + PointKeyHash{}(key.to); }
    };
    std::unordered_map<EdgeKey, int, EdgeKeyHash> edges;
    edges.reserve(source.indexCount);
    for (std::size_t i = 0; i + 2 < source.indexCount; i += 3)
    {
        const std::uint32_t corner[3] = {source.indices[i], source.indices[i + 1], source.indices[i + 2]};
        if (corner[0] >= source.vertexCount || corner[1] >= source.vertexCount || corner[2] >= source.vertexCount)
        {
            continue;
        }
        for (int k = 0; k < 3; ++k)
        {
            const vector3& point = source.vertices[corner[k]].position;
            const vector3& next = source.vertices[corner[(k + 1) % 3]].position;
            if (keyOf(point) == keyOf(next))
            {
                continue;
            }
            if (before(point, next))
            {
                ++edges[EdgeKey{keyOf(point), keyOf(next)}];
            }
            else
            {
                --edges[EdgeKey{keyOf(next), keyOf(point)}];
            }
        }
    }
    bool solid = !edges.empty();
    for (const auto& edge : edges)
    {
        solid = solid && edge.second == 0;
    }
    return solid;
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

namespace
{

// Whether a point is inside a solid: a line from it leaves through the surface an odd
// number of times. The line runs along no axis, so not along the face of a box.
bool insideSolid(const FractureSource& source, const vector3& point)
{
    const vector3 along{0.8017837f, 0.5345225f, 0.2672612f};
    int crossings = 0;
    for (std::size_t i = 0; i + 2 < source.indexCount; i += 3)
    {
        if (source.indices[i] >= source.vertexCount || source.indices[i + 1] >= source.vertexCount || source.indices[i + 2] >= source.vertexCount)
        {
            continue;
        }
        const vector3& a = source.vertices[source.indices[i]].position;
        const vector3 e1 = source.vertices[source.indices[i + 1]].position - a;
        const vector3 e2 = source.vertices[source.indices[i + 2]].position - a;
        const vector3 h = cross(along, e2);
        const float det = dot(e1, h);
        if (std::fabs(det) < 1.0e-12f)
        {
            continue;
        }
        const vector3 s = point - a;
        const float u = dot(s, h) / det;
        const vector3 q = cross(s, e1);
        const float v = dot(along, q) / det;
        if (u < 0.f || v < 0.f || u + v > 1.f)
        {
            continue;
        }
        crossings += dot(e2, q) / det > 0.f ? 1 : 0;
    }
    return (crossings & 1) != 0;
}

// The share of a mesh's surface that is on closed parts of it: parts joined edge to edge in
// which every edge has one that runs back along it.
float closedShare(const FractureSource& source)
{
    struct EdgeKey
    {
        PointKey from;
        PointKey to;
        bool operator==(const EdgeKey& other) const { return from == other.from && to == other.to; }
    };
    struct EdgeKeyHash
    {
        std::size_t operator()(const EdgeKey& key) const { return PointKeyHash{}(key.from) * 31u + PointKeyHash{}(key.to); }
    };
    struct Edge
    {
        std::uint32_t triangle = 0;
        int balance = 0;
    };
    const std::size_t count = source.indexCount / 3;
    std::vector<std::uint32_t> parent(count);
    for (std::size_t i = 0; i < count; ++i)
    {
        parent[i] = static_cast<std::uint32_t>(i);
    }
    const auto root = [&parent](std::uint32_t at) {
        while (parent[at] != at)
        {
            parent[at] = parent[parent[at]];
            at = parent[at];
        }
        return at;
    };
    std::unordered_map<EdgeKey, Edge, EdgeKeyHash> edges;
    edges.reserve(source.indexCount);
    std::vector<float> area(count, 0.f);
    for (std::size_t triangle = 0; triangle < count; ++triangle)
    {
        const std::uint32_t corner[3] = {source.indices[triangle * 3], source.indices[triangle * 3 + 1], source.indices[triangle * 3 + 2]};
        if (corner[0] >= source.vertexCount || corner[1] >= source.vertexCount || corner[2] >= source.vertexCount)
        {
            continue;
        }
        const vector3 p[3] = {source.vertices[corner[0]].position, source.vertices[corner[1]].position, source.vertices[corner[2]].position};
        area[triangle] = cross(p[1] - p[0], p[2] - p[0]).length() * 0.5f;
        for (int k = 0; k < 3; ++k)
        {
            const vector3& point = p[k];
            const vector3& next = p[(k + 1) % 3];
            if (keyOf(point) == keyOf(next))
            {
                continue;
            }
            const bool forward = before(point, next);
            const EdgeKey key = forward ? EdgeKey{keyOf(point), keyOf(next)} : EdgeKey{keyOf(next), keyOf(point)};
            const auto found = edges.find(key);
            if (found == edges.end())
            {
                edges.emplace(key, Edge{static_cast<std::uint32_t>(triangle), forward ? 1 : -1});
            }
            else
            {
                found->second.balance += forward ? 1 : -1;
                parent[root(static_cast<std::uint32_t>(triangle))] = root(found->second.triangle);
            }
        }
    }
    std::vector<char> open(count, 0);
    for (const auto& edge : edges)
    {
        if (edge.second.balance != 0)
        {
            open[root(edge.second.triangle)] = 1;
        }
    }
    float all = 0.f;
    float closed = 0.f;
    for (std::size_t triangle = 0; triangle < count; ++triangle)
    {
        all += area[triangle];
        closed += open[root(static_cast<std::uint32_t>(triangle))] ? 0.f : area[triangle];
    }
    return all > 0.f ? closed / all : 0.f;
}

} // namespace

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
    for (const FractureRange& part : parts)
    {
        for (std::uint32_t i = part.offset; i + 2 < part.offset + part.count; i += 3)
        {
            const std::uint32_t corner[3] = {source.indices[i], source.indices[i + 1], source.indices[i + 2]};
            if (corner[0] >= source.vertexCount || corner[1] >= source.vertexCount || corner[2] >= source.vertexCount)
            {
                continue;
            }
            for (const std::uint32_t index : corner)
            {
                const vector3& point = source.vertices[index].position;
                if (!any)
                {
                    low = point;
                    high = point;
                    any = true;
                }
                low = {std::min(low.x, point.x), std::min(low.y, point.y), std::min(low.z, point.z)};
                high = {std::max(high.x, point.x), std::max(high.y, point.y), std::max(high.z, point.z)};
            }
        }
    }
    if (!any)
    {
        return false;
    }
    const bool solid = source.solid >= 0 ? source.solid != 0 : isSolid(source);
    // The sides of the box the pieces are kept in, when there is one.
    std::vector<Plane> walls;
    // The triangles that have something to give: all of them, or those with a part in the
    // box. Each by its first index and its part.
    struct Candidate
    {
        std::uint32_t first = 0;
        std::size_t part = 0;
    };
    std::vector<Candidate> candidates;
    std::vector<Vertex> polygon;
    std::vector<Vertex> scratch;
    if (settings.within)
    {
        for (int axis = 0; axis < 3; ++axis)
        {
            vector3 along;
            (axis == 0 ? along.x : (axis == 1 ? along.y : along.z)) = 1.f;
            walls.push_back(Plane{along, dot(along, settings.withinMax)});
            walls.push_back(Plane{along * -1.f, -dot(along, settings.withinMin)});
        }
        // The pieces are spread over what the mesh has in the box, not over the box: a
        // thin wall along one side of a cell is broken across, as a thin wall is.
        bool inBox = false;
        for (std::size_t p = 0; p < parts.size(); ++p)
        {
            for (std::uint32_t i = parts[p].offset; i + 2 < parts[p].offset + parts[p].count; i += 3)
            {
                const std::uint32_t corner[3] = {source.indices[i], source.indices[i + 1], source.indices[i + 2]};
                if (corner[0] >= source.vertexCount || corner[1] >= source.vertexCount || corner[2] >= source.vertexCount)
                {
                    continue;
                }
                const vector3& a = source.vertices[corner[0]].position;
                const vector3& b = source.vertices[corner[1]].position;
                const vector3& c = source.vertices[corner[2]].position;
                if (std::max(a.x, std::max(b.x, c.x)) < settings.withinMin.x || std::min(a.x, std::min(b.x, c.x)) > settings.withinMax.x ||
                    std::max(a.y, std::max(b.y, c.y)) < settings.withinMin.y || std::min(a.y, std::min(b.y, c.y)) > settings.withinMax.y ||
                    std::max(a.z, std::max(b.z, c.z)) < settings.withinMin.z || std::min(a.z, std::min(b.z, c.z)) > settings.withinMax.z)
                {
                    continue;
                }
                polygon.assign({source.vertices[corner[0]], source.vertices[corner[1]], source.vertices[corner[2]]});
                for (std::size_t w = 0; w < walls.size() && polygon.size() >= 3; ++w)
                {
                    keep(polygon, scratch, walls[w]);
                }
                if (!hasArea(polygon))
                {
                    continue;
                }
                candidates.push_back({i, p});
                for (const Vertex& vertex : polygon)
                {
                    const vector3& point = vertex.position;
                    if (!inBox)
                    {
                        low = point;
                        high = point;
                        inBox = true;
                    }
                    low = {std::min(low.x, point.x), std::min(low.y, point.y), std::min(low.z, point.z)};
                    high = {std::max(high.x, point.x), std::max(high.y, point.y), std::max(high.z, point.z)};
                }
            }
        }
        if (!inBox)
        {
            // None of the surface is in the box: the box is outside the mesh, or all of it
            // inside a solid, and then the box itself is what breaks.
            if (!solid || !insideSolid(source, (settings.withinMin + settings.withinMax) * 0.5f))
            {
                return false;
            }
            low = {std::min(settings.withinMin.x, settings.withinMax.x), std::min(settings.withinMin.y, settings.withinMax.y),
                   std::min(settings.withinMin.z, settings.withinMax.z)};
            high = {std::max(settings.withinMin.x, settings.withinMax.x), std::max(settings.withinMin.y, settings.withinMax.y),
                    std::max(settings.withinMin.z, settings.withinMax.z)};
        }
    }
    else
    {
        for (std::size_t p = 0; p < parts.size(); ++p)
        {
            for (std::uint32_t i = parts[p].offset; i + 2 < parts[p].offset + parts[p].count; i += 3)
            {
                if (source.indices[i] < source.vertexCount && source.indices[i + 1] < source.vertexCount && source.indices[i + 2] < source.vertexCount)
                {
                    candidates.push_back({i, p});
                }
            }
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
    const auto addPolygon = [&](std::vector<Vertex>& list) {
        for (std::size_t k = 1; k + 1 < polygon.size(); ++k)
        {
            list.push_back(polygon[0]);
            list.push_back(polygon[k]);
            list.push_back(polygon[k + 1]);
        }
    };
    std::vector<Vertex> kept;
    for (const Candidate& candidate : candidates)
    {
        // What the triangle has in the box, once; then what each piece has of that.
        kept.assign({source.vertices[source.indices[candidate.first]], source.vertices[source.indices[candidate.first + 1]],
                     source.vertices[source.indices[candidate.first + 2]]});
        for (std::size_t w = 0; w < walls.size() && kept.size() >= 3; ++w)
        {
            keep(kept, scratch, walls[w]);
        }
        if (kept.size() < 3)
        {
            continue;
        }
        for (std::size_t piece = 0; piece < count; ++piece)
        {
            polygon = kept;
            for (std::size_t k = 0; k < planes[piece].size() && polygon.size() >= 3; ++k)
            {
                keep(polygon, scratch, planes[piece][k]);
            }
            if (hasArea(polygon))
            {
                addPolygon(made[piece][candidate.part]);
            }
        }
    }

    // The faces inside: between each two pieces, the section of the source by the plane
    // between them, kept by each to its own cell and seen by each from its own side. The
    // section is what the source's own lines close on that plane, whether or not all of it
    // is a solid: a sheet in the same mesh takes nothing from the solid beside it. Where a
    // source that is no solid closes no line at all the section is its box's. It is its
    // box's too where most of the source's surface is open and what it closes on the plane
    // is under a quarter of what the box would: the lines of a small closed part of it (a
    // bolt on a shell) would close that part and leave the rest of the piece open.
    const bool boxed = !solid && std::min(size.x, std::min(size.y, size.z)) >= 0.02f;
    const bool mostlyOpen = boxed && closedShare(source) < 0.5f;
    const auto areaOf = [](const std::vector<Vertex>& triangles) {
        float area = 0.f;
        for (std::size_t t = 0; t + 2 < triangles.size(); t += 3)
        {
            area += cross(triangles[t + 1].position - triangles[t].position, triangles[t + 2].position - triangles[t].position).length() * 0.5f;
        }
        return area;
    };
    {
        std::vector<Vertex> faces;
        std::vector<Vertex> back;
        for (std::size_t i = 0; i < count; ++i)
        {
            for (std::size_t j = i + 1; j < count; ++j)
            {
                const Plane& plane = planes[i][planeAt(i, j)];
                faces.clear();
                const int cut = section(source, plane, settings.uvScale, faces);
                if (boxed && (cut == 0 || mostlyOpen))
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
                        std::vector<Vertex> ofBox;
                        addPolygon(ofBox);
                        if (cut == 0 || areaOf(faces) < 0.25f * areaOf(ofBox))
                        {
                            faces.swap(ofBox);
                        }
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
        for (std::size_t w = 0; w < walls.size(); ++w)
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
