#include "MostlyHarmless/SoftBody.h"

#include "MostlyHarmless/GameObject.h"
#include "MostlyHarmless/Mesh.h"
#include "MostlyHarmless/Node.h"
#include "MostlyHarmless/PhysicsWorld.h"

#include <algorithm>
#include <cmath>
#include <unordered_set>

namespace mh
{

namespace
{

float axisOf(const vector3& v, int axis)
{
    return axis == 0 ? v.x : (axis == 1 ? v.y : v.z);
}

vector3 transformPoint(const Matrix4& m, const vector3& p)
{
    return {
        m.m[0] * p.x + m.m[4] * p.y + m.m[8] * p.z + m.m[12],
        m.m[1] * p.x + m.m[5] * p.y + m.m[9] * p.z + m.m[13],
        m.m[2] * p.x + m.m[6] * p.y + m.m[10] * p.z + m.m[14]};
}

vector3 column(const Matrix4& m, int index)
{
    return {m.m[index * 4], m.m[index * 4 + 1], m.m[index * 4 + 2]};
}

// The point of a triangle nearest to p.
vector3 closestOnTriangle(const vector3& p, const vector3& a, const vector3& b, const vector3& c)
{
    const vector3 ab = b - a;
    const vector3 ac = c - a;
    const vector3 ap = p - a;
    const float d1 = dot(ab, ap);
    const float d2 = dot(ac, ap);
    if (d1 <= 0.f && d2 <= 0.f)
    {
        return a;
    }
    const vector3 bp = p - b;
    const float d3 = dot(ab, bp);
    const float d4 = dot(ac, bp);
    if (d3 >= 0.f && d4 <= d3)
    {
        return b;
    }
    const float vc = d1 * d4 - d3 * d2;
    if (vc <= 0.f && d1 >= 0.f && d3 <= 0.f)
    {
        return a + ab * (d1 / (d1 - d3));
    }
    const vector3 cp = p - c;
    const float d5 = dot(ab, cp);
    const float d6 = dot(ac, cp);
    if (d6 >= 0.f && d5 <= d6)
    {
        return c;
    }
    const float vb = d5 * d2 - d1 * d6;
    if (vb <= 0.f && d2 >= 0.f && d6 <= 0.f)
    {
        return a + ac * (d2 / (d2 - d6));
    }
    const float va = d3 * d6 - d5 * d4;
    if (va <= 0.f && (d4 - d3) >= 0.f && (d5 - d6) >= 0.f)
    {
        return b + (c - b) * ((d4 - d3) / ((d4 - d3) + (d5 - d6)));
    }
    const float sum = va + vb + vc;
    if (std::fabs(sum) < 1.0e-30f)
    {
        return a;
    }
    return a + ab * (vb / sum) + ac * (vc / sum);
}

// How much each of the eight points of a cell counts for a place in it.
void cellWeights(const vector3& u, float out[8])
{
    for (int k = 0; k < 8; ++k)
    {
        out[k] = ((k & 1) ? u.x : 1.f - u.x) * ((k & 2) ? u.y : 1.f - u.y) * ((k & 4) ? u.z : 1.f - u.z);
    }
}

// How a cell is laid at a place in it: where a step along each of its three sides leads.
void cellAxes(const std::vector<vector3>& points, const std::uint32_t* corners, const vector3& u, vector3 out[3])
{
    out[0] = out[1] = out[2] = vector3{};
    for (int k = 0; k < 8; ++k)
    {
        const float fx = (k & 1) ? u.x : 1.f - u.x;
        const float fy = (k & 2) ? u.y : 1.f - u.y;
        const float fz = (k & 4) ? u.z : 1.f - u.z;
        const vector3& p = points[corners[k]];
        out[0] += p * (((k & 1) ? 1.f : -1.f) * fy * fz);
        out[1] += p * (fx * ((k & 2) ? 1.f : -1.f) * fz);
        out[2] += p * (fx * fy * ((k & 4) ? 1.f : -1.f));
    }
}

bool sameMatrix(const Matrix4& a, const Matrix4& b)
{
    for (int i = 0; i < 16; ++i)
    {
        const float tolerance = 1.0e-4f + 1.0e-5f * std::max(std::fabs(a.m[i]), std::fabs(b.m[i]));
        if (std::fabs(a.m[i] - b.m[i]) > tolerance)
        {
            return false;
        }
    }
    return true;
}

Matrix4 rotationOnly(Matrix4 frame)
{
    frame.m[12] = 0.f;
    frame.m[13] = 0.f;
    frame.m[14] = 0.f;
    return frame;
}

// Puts a node at a place of the world, turned as given, whatever is above it.
void placeNode(Node& node, const vector3& position, const quaternion& rotation)
{
    const Node* parent = node.parent();
    if (!parent)
    {
        node.setPosition(position);
        node.setRotation(rotation);
        return;
    }
    const Matrix4& above = parent->worldMatrix();
    node.setPosition(transformPoint(above.inverse(), position));
    const quaternion aboveTurn = quaternion::fromMatrix(rotationOnly(softBodyFrame(above))).normalized();
    node.setRotation((aboveTurn.conjugated() * rotation).normalized());
}

// Stiffness, 0 to 1, to the compliance of the sides of a solid's cells for points of one
// kilogram: 1 is rigid, 0.5 gives a hundredth under its own weight, 0.3 a sixth.
float solidCompliance(float stiffness)
{
    stiffness = std::clamp(stiffness, 0.f, 1.f);
    return stiffness >= 1.f ? 0.f : std::pow(10.f, -4.5f + 5.f * (1.f - stiffness));
}

GameObject* drawnObject(Node& node)
{
    for (const auto& object : node.objects())
    {
        if (GameObject* drawn = object ? object->asGameObject() : nullptr)
        {
            return drawn;
        }
    }
    return nullptr;
}

} // namespace

bool buildSoftLattice(
    const vector3* positions,
    std::uint32_t count,
    const std::uint32_t* indices,
    std::uint32_t indexCount,
    int resolution,
    SoftLattice& out)
{
    out = SoftLattice{};
    if (!positions || count == 0)
    {
        return false;
    }
    resolution = std::clamp(resolution, 1, SoftBody::kMaxResolution);
    vector3 low = positions[0];
    vector3 high = positions[0];
    for (std::uint32_t i = 1; i < count; ++i)
    {
        const vector3& p = positions[i];
        low = {std::min(low.x, p.x), std::min(low.y, p.y), std::min(low.z, p.z)};
        high = {std::max(high.x, p.x), std::max(high.y, p.y), std::max(high.z, p.z)};
    }
    const vector3 extent = high - low;
    const float longest = std::max(extent.x, std::max(extent.y, extent.z));
    if (!(longest > 1.0e-5f))
    {
        return false;
    }
    const float cell = longest / static_cast<float>(resolution);
    int n[3];
    for (int a = 0; a < 3; ++a)
    {
        n[a] = std::clamp(static_cast<int>(std::ceil(axisOf(extent, a) / cell - 1.0e-3f)), 1, resolution);
    }
    const vector3 origin =
        (low + high) * 0.5f - vector3{static_cast<float>(n[0]), static_cast<float>(n[1]), static_cast<float>(n[2])} * (cell * 0.5f);
    const int cellTotal = n[0] * n[1] * n[2];
    const auto cellIndex = [&](int x, int y, int z) { return x + n[0] * (y + n[1] * z); };
    const auto cellOf = [&](const vector3& p, int at[3]) {
        for (int a = 0; a < 3; ++a)
        {
            at[a] = std::clamp(
                static_cast<int>(std::floor((axisOf(p, a) - axisOf(origin, a)) / cell)), 0, n[a] - 1);
        }
    };

    // The triangles that name three different vertices of the mesh.
    std::vector<std::uint32_t> triangles;
    for (std::uint32_t t = 0; indices && t + 2 < indexCount; t += 3)
    {
        const std::uint32_t a = indices[t];
        const std::uint32_t b = indices[t + 1];
        const std::uint32_t c = indices[t + 2];
        if (a < count && b < count && c < count && a != b && b != c && a != c)
        {
            triangles.insert(triangles.end(), {a, b, c});
        }
    }

    // Inside: a line through the middle of a cell crosses the surface an odd number of times
    // before it gets there. Asked along the three axes, and two have to agree, so a small
    // hole in the mesh does not empty a whole row.
    std::vector<std::uint8_t> votes(static_cast<std::size_t>(cellTotal), 0);
    std::vector<float> hits;
    for (int a = 0; a < 3; ++a)
    {
        const int b = (a + 1) % 3;
        const int c = (a + 2) % 3;
        for (int ic = 0; ic < n[c]; ++ic)
        {
            for (int ib = 0; ib < n[b]; ++ib)
            {
                // A little off the middle: the middle is where the edges of a regular mesh are.
                const float pb = axisOf(origin, b) + (static_cast<float>(ib) + 0.5137f) * cell;
                const float pc = axisOf(origin, c) + (static_cast<float>(ic) + 0.5071f) * cell;
                hits.clear();
                for (std::size_t t = 0; t + 2 < triangles.size(); t += 3)
                {
                    const vector3& va = positions[triangles[t]];
                    const vector3& vb = positions[triangles[t + 1]];
                    const vector3& vc = positions[triangles[t + 2]];
                    const float ab = axisOf(va, b), ac = axisOf(va, c);
                    const float bb = axisOf(vb, b), bc = axisOf(vb, c);
                    const float cb = axisOf(vc, b), cc = axisOf(vc, c);
                    if ((pb < ab && pb < bb && pb < cb) || (pb > ab && pb > bb && pb > cb) ||
                        (pc < ac && pc < bc && pc < cc) || (pc > ac && pc > bc && pc > cc))
                    {
                        continue;
                    }
                    const float d1 = (bb - ab) * (pc - ac) - (bc - ac) * (pb - ab);
                    const float d2 = (cb - bb) * (pc - bc) - (cc - bc) * (pb - bb);
                    const float d3 = (ab - cb) * (pc - cc) - (ac - cc) * (pb - cb);
                    const bool inside = (d1 >= 0.f && d2 >= 0.f && d3 >= 0.f) || (d1 <= 0.f && d2 <= 0.f && d3 <= 0.f);
                    const float area = d1 + d2 + d3;
                    if (!inside || std::fabs(area) < 1.0e-20f)
                    {
                        continue;
                    }
                    hits.push_back((axisOf(va, a) * d2 + axisOf(vb, a) * d3 + axisOf(vc, a) * d1) / area);
                }
                if (hits.empty())
                {
                    continue;
                }
                std::sort(hits.begin(), hits.end());
                for (int ia = 0; ia < n[a]; ++ia)
                {
                    const float middle = axisOf(origin, a) + (static_cast<float>(ia) + 0.5f) * cell;
                    const std::size_t before =
                        static_cast<std::size_t>(std::lower_bound(hits.begin(), hits.end(), middle) - hits.begin());
                    if (before % 2 == 1)
                    {
                        int at[3];
                        at[a] = ia;
                        at[b] = ib;
                        at[c] = ic;
                        ++votes[static_cast<std::size_t>(cellIndex(at[0], at[1], at[2]))];
                    }
                }
            }
        }
    }

    // The cells the surface goes through.
    std::vector<std::uint8_t> touched(static_cast<std::size_t>(cellTotal), 0);
    const auto touch = [&](const vector3& p) {
        int at[3];
        cellOf(p, at);
        touched[static_cast<std::size_t>(cellIndex(at[0], at[1], at[2]))] = 1;
    };
    for (std::uint32_t i = 0; i < count; ++i)
    {
        touch(positions[i]);
    }
    for (std::size_t t = 0; t + 2 < triangles.size(); t += 3)
    {
        const vector3& va = positions[triangles[t]];
        const vector3 ab = positions[triangles[t + 1]] - va;
        const vector3 ac = positions[triangles[t + 2]] - va;
        const float side = std::max(ab.length(), std::max(ac.length(), (ac - ab).length()));
        const int steps = std::clamp(static_cast<int>(std::ceil(side / (cell * 0.5f))), 1, 24);
        for (int i = 0; i <= steps; ++i)
        {
            for (int j = 0; i + j <= steps; ++j)
            {
                touch(va + ab * (static_cast<float>(i) / static_cast<float>(steps)) +
                      ac * (static_cast<float>(j) / static_cast<float>(steps)));
            }
        }
    }

    std::vector<std::uint8_t> filled(static_cast<std::size_t>(cellTotal), 0);
    int filledCount = 0;
    for (int i = 0; i < cellTotal; ++i)
    {
        filled[static_cast<std::size_t>(i)] = votes[static_cast<std::size_t>(i)] >= 2 ? 1 : 0;
        filledCount += filled[static_cast<std::size_t>(i)];
    }
    // With an inside, the outer points go onto the surface. Without one (an open mesh, or one
    // thinner than a cell) the cells the surface goes through are the body, as they are.
    const bool onSurface = filledCount > 0 && !triangles.empty();
    if (filledCount == 0)
    {
        filled = touched;
    }
    else
    {
        // A part too thin to hold the middle of a cell (an ear, a handle) still gets cells.
        std::vector<int> thin;
        for (int z = 0; z < n[2]; ++z)
        {
            for (int y = 0; y < n[1]; ++y)
            {
                for (int x = 0; x < n[0]; ++x)
                {
                    const int index = cellIndex(x, y, z);
                    if (!touched[static_cast<std::size_t>(index)] || filled[static_cast<std::size_t>(index)])
                    {
                        continue;
                    }
                    bool beside = false;
                    for (int dz = -1; dz <= 1 && !beside; ++dz)
                    {
                        for (int dy = -1; dy <= 1 && !beside; ++dy)
                        {
                            for (int dx = -1; dx <= 1 && !beside; ++dx)
                            {
                                const int ox = x + dx, oy = y + dy, oz = z + dz;
                                beside = ox >= 0 && oy >= 0 && oz >= 0 && ox < n[0] && oy < n[1] && oz < n[2] &&
                                       filled[static_cast<std::size_t>(cellIndex(ox, oy, oz))];
                            }
                        }
                    }
                    if (!beside)
                    {
                        thin.push_back(index);
                    }
                }
            }
        }
        for (const int index : thin)
        {
            filled[static_cast<std::size_t>(index)] = 1;
        }
    }
    const auto isFilled = [&](int x, int y, int z) {
        return x >= 0 && y >= 0 && z >= 0 && x < n[0] && y < n[1] && z < n[2] &&
               filled[static_cast<std::size_t>(cellIndex(x, y, z))] != 0;
    };

    // A point for every corner of a filled cell.
    const int gx = n[0] + 1;
    const int gy = n[1] + 1;
    const auto gridIndex = [&](int x, int y, int z) { return x + gx * (y + gy * z); };
    std::vector<std::int32_t> pointAt(static_cast<std::size_t>(gx) * gy * (n[2] + 1), -1);
    std::vector<vector3> grid;
    std::vector<std::uint8_t> outer;
    // Eight points a filled cell, and where each cell's are (-1: not filled).
    std::vector<std::uint32_t> cellPoints;
    std::vector<std::int32_t> cellSlot(static_cast<std::size_t>(cellTotal), -1);
    for (int z = 0; z < n[2]; ++z)
    {
        for (int y = 0; y < n[1]; ++y)
        {
            for (int x = 0; x < n[0]; ++x)
            {
                if (!isFilled(x, y, z))
                {
                    continue;
                }
                cellSlot[static_cast<std::size_t>(cellIndex(x, y, z))] = static_cast<std::int32_t>(cellPoints.size() / 8);
                for (int k = 0; k < 8; ++k)
                {
                    const int px = x + (k & 1), py = y + ((k >> 1) & 1), pz = z + ((k >> 2) & 1);
                    std::int32_t& slot = pointAt[static_cast<std::size_t>(gridIndex(px, py, pz))];
                    if (slot < 0)
                    {
                        slot = static_cast<std::int32_t>(grid.size());
                        grid.push_back(
                            origin + vector3{static_cast<float>(px), static_cast<float>(py), static_cast<float>(pz)} * cell);
                        int around = 0;
                        for (int j = 0; j < 8; ++j)
                        {
                            around += isFilled(px - 1 + (j & 1), py - 1 + ((j >> 1) & 1), pz - 1 + ((j >> 2) & 1)) ? 1 : 0;
                        }
                        outer.push_back(around < 8 ? 1 : 0);
                    }
                    cellPoints.push_back(static_cast<std::uint32_t>(slot));
                }
            }
        }
    }
    if (grid.size() < 8)
    {
        return false;
    }
    out.points = grid;
    out.cell = cell;
    out.cells = static_cast<int>(cellPoints.size() / 8);

    if (onSurface)
    {
        const std::size_t triangleCount = triangles.size() / 3;
        std::vector<vector3> boxLow(triangleCount), boxHigh(triangleCount);
        for (std::size_t t = 0; t < triangleCount; ++t)
        {
            const vector3& a = positions[triangles[t * 3]];
            const vector3& b = positions[triangles[t * 3 + 1]];
            const vector3& c = positions[triangles[t * 3 + 2]];
            boxLow[t] = {std::min(a.x, std::min(b.x, c.x)), std::min(a.y, std::min(b.y, c.y)), std::min(a.z, std::min(b.z, c.z))};
            boxHigh[t] = {std::max(a.x, std::max(b.x, c.x)), std::max(a.y, std::max(b.y, c.y)), std::max(a.z, std::max(b.z, c.z))};
        }
        for (std::size_t i = 0; i < grid.size(); ++i)
        {
            if (!outer[i])
            {
                continue;
            }
            const vector3& p = grid[i];
            float best = 1.0e30f;
            vector3 nearest = p;
            for (std::size_t t = 0; t < triangleCount; ++t)
            {
                const float dx = std::max(0.f, std::max(boxLow[t].x - p.x, p.x - boxHigh[t].x));
                const float dy = std::max(0.f, std::max(boxLow[t].y - p.y, p.y - boxHigh[t].y));
                const float dz = std::max(0.f, std::max(boxLow[t].z - p.z, p.z - boxHigh[t].z));
                if (dx * dx + dy * dy + dz * dz >= best)
                {
                    continue;
                }
                const vector3 q = closestOnTriangle(
                    p, positions[triangles[t * 3]], positions[triangles[t * 3 + 1]], positions[triangles[t * 3 + 2]]);
                const float distance = (q - p).lengthSquared();
                if (distance < best)
                {
                    best = distance;
                    nearest = q;
                }
            }
            out.points[i] = nearest;
        }
        // Two points that ended up on top of each other go part of the way back.
        const float tooClose = cell * 0.3f;
        for (int pass = 0; pass < 4; ++pass)
        {
            bool any = false;
            for (int z = 0; z <= n[2]; ++z)
            {
                for (int y = 0; y < gy; ++y)
                {
                    for (int x = 0; x < gx; ++x)
                    {
                        const std::int32_t here = pointAt[static_cast<std::size_t>(gridIndex(x, y, z))];
                        if (here < 0)
                        {
                            continue;
                        }
                        const int next[3][3] = {{x + 1, y, z}, {x, y + 1, z}, {x, y, z + 1}};
                        for (const auto& step : next)
                        {
                            if (step[0] >= gx || step[1] >= gy || step[2] > n[2])
                            {
                                continue;
                            }
                            const std::int32_t there = pointAt[static_cast<std::size_t>(gridIndex(step[0], step[1], step[2]))];
                            if (there < 0 || (out.points[static_cast<std::size_t>(here)] - out.points[static_cast<std::size_t>(there)]).length() >= tooClose)
                            {
                                continue;
                            }
                            for (const std::int32_t index : {here, there})
                            {
                                vector3& point = out.points[static_cast<std::size_t>(index)];
                                point = (point + grid[static_cast<std::size_t>(index)]) * 0.5f;
                            }
                            any = true;
                        }
                    }
                }
            }
            if (!any)
            {
                break;
            }
        }
    }

    // Lengths: every pair of the eight points of a cell (its sides and its diagonals), once.
    std::unordered_set<std::uint64_t> seen;
    static const int kTetrahedra[5][4] = {{1, 2, 4, 7}, {0, 1, 2, 4}, {3, 1, 2, 7}, {5, 1, 4, 7}, {6, 2, 4, 7}};
    const float smallest = cell * cell * cell * 0.25f;
    for (std::size_t slot = 0; slot + 7 < cellPoints.size(); slot += 8)
    {
        const std::uint32_t* corner = &cellPoints[slot];
        for (int i = 0; i < 8; ++i)
        {
            for (int j = i + 1; j < 8; ++j)
            {
                const std::uint32_t a = std::min(corner[i], corner[j]);
                const std::uint32_t b = std::max(corner[i], corner[j]);
                if (seen.insert((static_cast<std::uint64_t>(a) << 32) | b).second)
                {
                    out.edges.insert(out.edges.end(), {a, b});
                    // Corners are numbered x + 2 y + 4 z: a side joins two that differ in one.
                    const int differ = i ^ j;
                    out.edgeDiagonal.push_back(differ == 1 || differ == 2 || differ == 4 ? 0 : 1);
                }
            }
        }
        for (const auto& four : kTetrahedra)
        {
            const vector3& a = out.points[corner[four[0]]];
            const vector3& b = out.points[corner[four[1]]];
            const vector3& c = out.points[corner[four[2]]];
            const vector3& d = out.points[corner[four[3]]];
            // One the move onto the surface left flat, or nearly, has no volume to keep: a
            // small push would turn it inside out.
            if (std::fabs(dot(cross(b - a, c - a), d - a)) >= smallest)
            {
                out.tetrahedra.insert(
                    out.tetrahedra.end(), {corner[four[0]], corner[four[1]], corner[four[2]], corner[four[3]]});
            }
        }
    }

    // The outside: the faces of filled cells with nothing filled beyond them.
    for (int z = 0; z < n[2]; ++z)
    {
        for (int y = 0; y < n[1]; ++y)
        {
            for (int x = 0; x < n[0]; ++x)
            {
                const std::int32_t slot = cellSlot[static_cast<std::size_t>(cellIndex(x, y, z))];
                if (slot < 0)
                {
                    continue;
                }
                const std::uint32_t* corner = &cellPoints[static_cast<std::size_t>(slot) * 8];
                for (int a = 0; a < 3; ++a)
                {
                    const int b = (a + 1) % 3;
                    const int c = (a + 2) % 3;
                    for (int side = 0; side < 2; ++side)
                    {
                        int beyond[3] = {x, y, z};
                        beyond[a] += side ? 1 : -1;
                        if (isFilled(beyond[0], beyond[1], beyond[2]))
                        {
                            continue;
                        }
                        const int base = side << a;
                        const std::uint32_t q0 = corner[base];
                        const std::uint32_t q1 = corner[base | (1 << b)];
                        const std::uint32_t q2 = corner[base | (1 << b) | (1 << c)];
                        const std::uint32_t q3 = corner[base | (1 << c)];
                        if (side)
                        {
                            out.triangles.insert(out.triangles.end(), {q0, q1, q2, q0, q2, q3});
                        }
                        else
                        {
                            out.triangles.insert(out.triangles.end(), {q0, q2, q1, q0, q3, q2});
                        }
                    }
                }
            }
        }
    }

    // Every vertex of the mesh goes with the filled cell it is in, or the nearest one.
    out.corners.resize(static_cast<std::size_t>(count) * 8);
    out.coords.resize(count);
    const int reach = std::max(n[0], std::max(n[1], n[2]));
    for (std::uint32_t i = 0; i < count; ++i)
    {
        int at[3];
        cellOf(positions[i], at);
        if (!isFilled(at[0], at[1], at[2]))
        {
            const vector3 local = (positions[i] - origin) / cell;
            float best = 1.0e30f;
            int found[3] = {-1, -1, -1};
            for (int r = 1; r <= reach && found[0] < 0; ++r)
            {
                for (int z = at[2] - r; z <= at[2] + r; ++z)
                {
                    for (int y = at[1] - r; y <= at[1] + r; ++y)
                    {
                        for (int x = at[0] - r; x <= at[0] + r; ++x)
                        {
                            if (!isFilled(x, y, z))
                            {
                                continue;
                            }
                            const vector3 middle{static_cast<float>(x) + 0.5f, static_cast<float>(y) + 0.5f, static_cast<float>(z) + 0.5f};
                            const float distance = (middle - local).lengthSquared();
                            if (distance < best)
                            {
                                best = distance;
                                found[0] = x;
                                found[1] = y;
                                found[2] = z;
                            }
                        }
                    }
                }
            }
            at[0] = found[0];
            at[1] = found[1];
            at[2] = found[2];
        }
        const std::int32_t slot = cellSlot[static_cast<std::size_t>(cellIndex(at[0], at[1], at[2]))];
        const std::uint32_t* corner = &cellPoints[static_cast<std::size_t>(slot) * 8];
        std::copy(corner, corner + 8, &out.corners[static_cast<std::size_t>(i) * 8]);
        const vector3 inCell =
            (positions[i] - origin) / cell - vector3{static_cast<float>(at[0]), static_cast<float>(at[1]), static_cast<float>(at[2])};
        out.coords[i] = {std::clamp(inCell.x, -1.f, 2.f), std::clamp(inCell.y, -1.f, 2.f), std::clamp(inCell.z, -1.f, 2.f)};
    }
    return true;
}

SoftBody::SoftBody() : NodeObject(NodeObjectKind::SoftBody) {}

SoftBody::~SoftBody()
{
    releaseBody();
}

void SoftBody::onAttached(Node* node)
{
    m_owner = node;
}

void SoftBody::onDetached()
{
    releaseBody();
    if (m_owner)
    {
        if (GameObject* drawn = drawnObject(*m_owner))
        {
            drawn->clearDeformedVertices();
        }
    }
    m_owner = nullptr;
}

void SoftBody::releaseBody()
{
    // The world may be gone before the body's owner (a scene taken down): then so is the body.
    if (m_body != 0 && m_world && !m_worldAlive.expired())
    {
        m_world->destroySoftBody(m_body);
    }
    m_body = 0;
}

void SoftBody::changed()
{
    releaseBody();
}

void SoftBody::resetSimulation()
{
    releaseBody();
}

bool SoftBody::simulating() const
{
    return m_body != 0 && m_world && !m_worldAlive.expired() && m_world->softBodyAlive(m_body);
}

void SoftBody::setMass(float mass)
{
    m_mass = std::max(mass, 0.001f);
    changed();
}

void SoftBody::setStiffness(float stiffness)
{
    m_stiffness = std::clamp(stiffness, 0.f, 1.f);
    changed();
}

void SoftBody::setVolumeStiffness(float stiffness)
{
    m_volumeStiffness = std::clamp(stiffness, 0.f, 1.f);
    changed();
}

void SoftBody::setDamping(float damping)
{
    m_damping = std::max(damping, 0.f);
    changed();
}

void SoftBody::setFriction(float friction)
{
    m_friction = std::max(friction, 0.f);
    changed();
}

void SoftBody::setBounce(float bounce)
{
    m_bounce = std::clamp(bounce, 0.f, 1.f);
    changed();
}

void SoftBody::setGravityScale(float scale)
{
    m_gravityScale = scale;
    changed();
}

void SoftBody::setResolution(int resolution)
{
    m_resolution = std::clamp(resolution, 1, kMaxResolution);
    changed();
}

void SoftBody::setIterations(int iterations)
{
    m_iterations = std::clamp(iterations, 1, 32);
    changed();
}

void SoftBody::setLayer(std::uint32_t layer)
{
    m_layer = layer;
    changed();
}

void SoftBody::addImpulse(const vector3& impulse)
{
    if (simulating())
    {
        m_world->addSoftBodyVelocity(m_body, impulse / m_mass);
    }
}

void SoftBody::setVelocity(const vector3& velocity)
{
    if (simulating())
    {
        m_world->addSoftBodyVelocity(m_body, velocity - m_world->softBodyVelocity(m_body));
    }
}

vector3 SoftBody::velocity() const
{
    return simulating() ? m_world->softBodyVelocity(m_body) : vector3{};
}

void SoftBody::currentPoints(std::vector<vector3>& out) const
{
    if (simulating() && m_world->softBodyPoints(m_body, out) && out.size() == m_lattice.points.size())
    {
        return;
    }
    out.resize(m_lattice.points.size());
    const Matrix4 frame = m_owner ? softBodyFrame(m_owner->worldMatrix()) : Matrix4::identity();
    for (std::size_t i = 0; i < out.size(); ++i)
    {
        out[i] = transformPoint(frame, m_lattice.points[i]);
    }
}

vector3 SoftBody::center() const
{
    std::vector<vector3> points;
    if (simulating() && m_world->softBodyPoints(m_body, points) && !points.empty())
    {
        vector3 sum{};
        for (const vector3& point : points)
        {
            sum += point;
        }
        return sum / static_cast<float>(points.size());
    }
    if (m_owner)
    {
        const Matrix4& world = m_owner->worldMatrix();
        return {world.m[12], world.m[13], world.m[14]};
    }
    return {};
}

bool SoftBody::prepare(Node& node, const char** problem)
{
    const auto fail = [&](const char* reason) {
        if (problem)
        {
            *problem = reason;
        }
        releaseBody();
        m_lattice = SoftLattice{};
        m_mesh = nullptr;
        return false;
    };
    if (problem)
    {
        *problem = "";
    }
    GameObject* drawn = drawnObject(node);
    const Mesh* mesh = drawn ? drawn->mesh() : nullptr;
    if (!mesh || mesh->vertexCount() == 0)
    {
        return fail("no_mesh");
    }
    if (mesh->hasSkin())
    {
        return fail("skinned_mesh");
    }
    const Matrix4& world = node.worldMatrix();
    const vector3 scale{column(world, 0).length(), column(world, 1).length(), column(world, 2).length()};
    const bool sameScale = (scale - m_meshScale).length() <= 1.0e-4f * std::max(1.f, scale.length());
    if (mesh == m_mesh && mesh->contentVersion() == m_meshVersion && sameScale && m_latticeResolution == m_resolution &&
        !m_lattice.points.empty())
    {
        return true;
    }
    releaseBody();
    // In metres, whatever the scale of the node: the mesh as the node draws it, not turned.
    const std::uint32_t count = mesh->vertexCount();
    std::vector<vector3> positions(count);
    for (std::uint32_t i = 0; i < count; ++i)
    {
        const vector3& p = mesh->vertices()[i].position;
        positions[i] = {p.x * scale.x, p.y * scale.y, p.z * scale.z};
    }
    if (!buildSoftLattice(positions.data(), count, mesh->indices(), mesh->indexCount(), m_resolution, m_lattice))
    {
        return fail("mesh_has_no_size");
    }
    m_mesh = mesh;
    m_meshVersion = mesh->contentVersion();
    m_meshScale = scale;
    m_latticeResolution = m_resolution;
    m_restCenter = vector3{};
    for (const vector3& point : m_lattice.points)
    {
        m_restCenter += point;
    }
    m_restCenter /= static_cast<float>(m_lattice.points.size());

    m_offsets.resize(count);
    m_restInverse.assign(static_cast<std::size_t>(count) * 9, 0.f);
    for (std::uint32_t i = 0; i < count; ++i)
    {
        const std::uint32_t* corner = &m_lattice.corners[static_cast<std::size_t>(i) * 8];
        float weight[8];
        cellWeights(m_lattice.coords[i], weight);
        vector3 given{};
        for (int k = 0; k < 8; ++k)
        {
            given += m_lattice.points[corner[k]] * weight[k];
        }
        m_offsets[i] = positions[i] - given;
        vector3 axes[3];
        cellAxes(m_lattice.points, corner, m_lattice.coords[i], axes);
        const float volume = dot(cross(axes[0], axes[1]), axes[2]);
        const float whole = m_lattice.cell * m_lattice.cell * m_lattice.cell;
        if (volume > whole * 0.02f)
        {
            // The rows of the inverse.
            const vector3 rows[3] = {cross(axes[1], axes[2]) / volume, cross(axes[2], axes[0]) / volume, cross(axes[0], axes[1]) / volume};
            float* inverse = &m_restInverse[static_cast<std::size_t>(i) * 9];
            for (int r = 0; r < 3; ++r)
            {
                inverse[r * 3] = rows[r].x;
                inverse[r * 3 + 1] = rows[r].y;
                inverse[r * 3 + 2] = rows[r].z;
            }
        }
    }
    return true;
}

void SoftBody::rest(Node& node)
{
    if (m_body != 0)
    {
        releaseBody();
    }
    GameObject* drawn = drawnObject(node);
    if (drawn && drawn->deformed())
    {
        drawn->clearDeformedVertices();
    }
}

void SoftBody::update(Node& node, PhysicsWorld& physics)
{
    if (m_world != &physics || m_worldAlive.expired())
    {
        releaseBody();
        m_world = &physics;
        m_worldAlive = physics.softBodyOwner();
    }
    if (!prepare(node))
    {
        rest(node);
        return;
    }
    GameObject* drawn = drawnObject(node);
    const Matrix4 world = node.worldMatrix();
    const Matrix4 frame = softBodyFrame(world);
    const std::size_t pointCount = m_lattice.points.size();
    if (m_body == 0 || !physics.softBodyAlive(m_body))
    {
        const float pointMass = m_mass / static_cast<float>(pointCount);
        SoftBodyDesc desc;
        desc.points.reserve(pointCount);
        for (const vector3& point : m_lattice.points)
        {
            desc.points.push_back(transformPoint(frame, point));
        }
        desc.inverseMass.assign(pointCount, 1.f / pointMass);
        desc.triangles = m_lattice.triangles;
        desc.trianglesMakeLengths = false;
        desc.limitStretch = false;
        desc.edges = m_lattice.edges;
        // The same stiffness feels the same whatever the body weighs. The diagonals of the
        // cells are stiffer than their sides, the more so the higher the volume stiffness:
        // they make a squashed cell bulge sideways and keep it from folding flat.
        const float side = solidCompliance(m_stiffness) / pointMass;
        const float diagonal = side * std::pow(10.f, -2.f * std::clamp(m_volumeStiffness, 0.f, 1.f));
        desc.edgeCompliance.resize(m_lattice.edges.size() / 2);
        for (std::size_t i = 0; i < desc.edgeCompliance.size(); ++i)
        {
            desc.edgeCompliance[i] = i < m_lattice.edgeDiagonal.size() && m_lattice.edgeDiagonal[i] ? diagonal : side;
        }
        desc.tetrahedra = m_lattice.tetrahedra;
        const float cell = m_lattice.cell;
        // The volume of each cell is pulled back after every step, which is what opens a cell
        // again after it has been pressed flat.
        desc.volumeCompliance =
            std::pow(10.f, -5.2f + 5.f * (1.f - std::clamp(m_volumeStiffness, 0.f, 1.f))) / pointMass * cell * cell * cell * cell;
        desc.damping = m_damping;
        desc.gravityScale = m_gravityScale;
        desc.friction = m_friction;
        desc.restitution = m_bounce;
        desc.pointRadius = 0.005f;
        desc.iterations = m_iterations;
        desc.layer = m_layer;
        m_body = physics.createSoftBody(desc);
        m_rotation = quaternion::fromMatrix(rotationOnly(frame)).normalized();
        m_written = world;
        if (drawn)
        {
            drawn->clearDeformedVertices();
        }
        return;
    }
    if (!sameMatrix(world, m_written))
    {
        // The game moved the node: the body goes there in one piece.
        const Matrix4 delta = frame * softBodyFrame(m_written).inverse();
        physics.moveSoftBody(m_body, delta);
        m_rotation = (quaternion::fromMatrix(rotationOnly(softBodyFrame(delta))).normalized() * m_rotation).normalized();
    }
    if (!physics.softBodyPoints(m_body, m_points) || m_points.size() != pointCount)
    {
        return;
    }

    // Where the body is and how it is turned: the turn that best lays its rest shape over
    // its points ("A robust method to extract the rotational part of deformations", Mueller
    // et al.), started from last frame's.
    vector3 center{};
    for (const vector3& point : m_points)
    {
        center += point;
    }
    center /= static_cast<float>(pointCount);
    vector3 spread[3] = {};
    for (std::size_t i = 0; i < pointCount; ++i)
    {
        const vector3 now = m_points[i] - center;
        const vector3 was = m_lattice.points[i] - m_restCenter;
        spread[0] += now * was.x;
        spread[1] += now * was.y;
        spread[2] += now * was.z;
    }
    for (int pass = 0; pass < 12; ++pass)
    {
        const Matrix4 turn = m_rotation.toMatrix();
        const vector3 axes[3] = {column(turn, 0), column(turn, 1), column(turn, 2)};
        const vector3 twist = cross(axes[0], spread[0]) + cross(axes[1], spread[1]) + cross(axes[2], spread[2]);
        const float along = std::fabs(dot(axes[0], spread[0]) + dot(axes[1], spread[1]) + dot(axes[2], spread[2])) + 1.0e-9f;
        const vector3 omega = twist / along;
        const float angle = omega.length();
        if (!(angle > 1.0e-6f) || angle != angle)
        {
            break;
        }
        m_rotation = (quaternion::fromAxisAngle(omega / angle, angle * 57.29578f) * m_rotation).normalized();
    }
    placeNode(node, center - m_rotation.rotate(m_restCenter), m_rotation);
    m_written = node.worldMatrix();
    if (drawn)
    {
        deform(node, *drawn, m_points);
    }
}

void SoftBody::deform(Node& node, GameObject& drawn, const std::vector<vector3>& points)
{
    const Mesh* mesh = drawn.mesh();
    if (!mesh || mesh != m_mesh || mesh->vertexCount() != m_offsets.size())
    {
        return;
    }
    const Matrix4& world = node.worldMatrix();
    const Matrix4 toLocal = world.inverse();
    const Matrix4 turn = m_rotation.toMatrix();
    const vector3 turned[3] = {column(turn, 0), column(turn, 1), column(turn, 2)};
    const vector3 worldAxes[3] = {column(world, 0), column(world, 1), column(world, 2)};
    const vector3 scale = m_meshScale;
    const std::uint32_t count = mesh->vertexCount();
    std::vector<Vertex> vertices(mesh->vertices(), mesh->vertices() + count);
    for (std::uint32_t i = 0; i < count; ++i)
    {
        Vertex& vertex = vertices[i];
        const std::uint32_t* corner = &m_lattice.corners[static_cast<std::size_t>(i) * 8];
        float weight[8];
        cellWeights(m_lattice.coords[i], weight);
        vector3 place{};
        for (int k = 0; k < 8; ++k)
        {
            place += points[corner[k]] * weight[k];
        }
        place += m_rotation.rotate(m_offsets[i]);
        vertex.position = transformPoint(toLocal, place);

        // How the cell around the vertex is now against how it was: that turns and squashes
        // the normal. A cell that was flat at rest only turns with the body.
        vector3 change[3] = {turned[0], turned[1], turned[2]};
        const float* inverse = &m_restInverse[static_cast<std::size_t>(i) * 9];
        if (inverse[0] != 0.f || inverse[1] != 0.f || inverse[2] != 0.f)
        {
            vector3 axes[3];
            cellAxes(points, corner, m_lattice.coords[i], axes);
            for (int j = 0; j < 3; ++j)
            {
                change[j] = axes[0] * inverse[j] + axes[1] * inverse[3 + j] + axes[2] * inverse[6 + j];
            }
        }
        const vector3 normal = vector3{vertex.normal.x / scale.x, vertex.normal.y / scale.y, vertex.normal.z / scale.z};
        const vector3 normalWorld =
            cross(change[1], change[2]) * normal.x + cross(change[2], change[0]) * normal.y + cross(change[0], change[1]) * normal.z;
        const vector3 normalLocal{dot(worldAxes[0], normalWorld), dot(worldAxes[1], normalWorld), dot(worldAxes[2], normalWorld)};
        if (normalLocal.lengthSquared() > 1.0e-20f)
        {
            vertex.normal = normalLocal.normalized();
        }
        const vector3 tangent{vertex.tangent.x * scale.x, vertex.tangent.y * scale.y, vertex.tangent.z * scale.z};
        const vector3 tangentWorld = change[0] * tangent.x + change[1] * tangent.y + change[2] * tangent.z;
        const vector3 tangentLocal{
            toLocal.m[0] * tangentWorld.x + toLocal.m[4] * tangentWorld.y + toLocal.m[8] * tangentWorld.z,
            toLocal.m[1] * tangentWorld.x + toLocal.m[5] * tangentWorld.y + toLocal.m[9] * tangentWorld.z,
            toLocal.m[2] * tangentWorld.x + toLocal.m[6] * tangentWorld.y + toLocal.m[10] * tangentWorld.z};
        if (tangentLocal.lengthSquared() > 1.0e-20f)
        {
            vertex.tangent = tangentLocal.normalized();
        }
    }
    drawn.setDeformedVertices(std::move(vertices));
}

} // namespace mh
