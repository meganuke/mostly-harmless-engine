#include "MostlyHarmless/VirtualMesh.h"

#include "MostlyHarmless/Log.h"

#include <meshoptimizer.h>

#include <algorithm>
#include <cfloat>
#include <cmath>
#include <cstring>
#include <unordered_map>

// The cook of virtualized geometry (VirtualMesh.h): the mesh is cut into clusters, and then,
// level after level, neighbouring clusters are grouped, each group is simplified with its
// border held and cut into clusters again.

namespace mh
{

namespace
{

// The point of a triangle nearest to p.
vector3 nearestOnTriangle(const vector3& p, const vector3& a, const vector3& b, const vector3& c)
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
    if (va <= 0.f && d4 - d3 >= 0.f && d5 - d6 >= 0.f)
    {
        return b + (c - b) * ((d4 - d3) / ((d4 - d3) + (d5 - d6)));
    }
    const float denom = 1.f / (va + vb + vc);
    return a + ab * (vb * denom) + ac * (vc * denom);
}

// How far the coarse form stands out of the mesh at most: the largest distance from a vertex
// of the mesh to the coarse form, among the vertices that lie under it (behind the triangle
// nearest to them). Every vertex of every level is a vertex of the authored mesh, so those
// are the points to ask: points holds each of them once. Distances over reach are not looked
// for and count as reach.
float coarseFormRise(const std::vector<VirtualVertex>& points, const VirtualMeshData& data, float reach)
{
    const std::size_t triangleCount = data.proxyIndices.size() / 3;
    if (triangleCount == 0 || data.bounds.empty || reach <= 0.f)
    {
        return 0.f;
    }
    // A corner of the coarse form.
    const auto point = [&data](std::uint32_t vertex) {
        const float* p = data.proxyVertices[vertex].position;
        return vector3{p[0], p[1], p[2]};
    };
    // A grid over the mesh's box: each cell lists the triangles within reach of it.
    const vector3 low = data.bounds.min - vector3{reach, reach, reach};
    const vector3 size = data.bounds.max - data.bounds.min + vector3{reach, reach, reach} * 2.f;
    const float longest = std::max(size.x, std::max(size.y, size.z));
    const int across = std::clamp(static_cast<int>(std::cbrt(static_cast<float>(triangleCount) * 4.f)), 4, 64);
    const float cell = std::max(longest / static_cast<float>(across), 1.0e-9f);
    const int cells[3] = {
        std::max(1, static_cast<int>(std::ceil(size.x / cell))), std::max(1, static_cast<int>(std::ceil(size.y / cell))),
        std::max(1, static_cast<int>(std::ceil(size.z / cell)))};
    const auto cellOf = [&](float value, int axis) {
        const float from = axis == 0 ? low.x : (axis == 1 ? low.y : low.z);
        return std::clamp(static_cast<int>((value - from) / cell), 0, cells[axis] - 1);
    };
    std::vector<std::vector<std::uint32_t>> grid(static_cast<std::size_t>(cells[0]) * cells[1] * cells[2]);
    for (std::size_t t = 0; t < triangleCount; ++t)
    {
        const vector3 a = point(data.proxyIndices[t * 3]);
        const vector3 b = point(data.proxyIndices[t * 3 + 1]);
        const vector3 c = point(data.proxyIndices[t * 3 + 2]);
        const int x0 = cellOf(std::min(a.x, std::min(b.x, c.x)) - reach, 0);
        const int x1 = cellOf(std::max(a.x, std::max(b.x, c.x)) + reach, 0);
        const int y0 = cellOf(std::min(a.y, std::min(b.y, c.y)) - reach, 1);
        const int y1 = cellOf(std::max(a.y, std::max(b.y, c.y)) + reach, 1);
        const int z0 = cellOf(std::min(a.z, std::min(b.z, c.z)) - reach, 2);
        const int z1 = cellOf(std::max(a.z, std::max(b.z, c.z)) + reach, 2);
        for (int z = z0; z <= z1; ++z)
        {
            for (int y = y0; y <= y1; ++y)
            {
                for (int x = x0; x <= x1; ++x)
                {
                    grid[(static_cast<std::size_t>(z) * cells[1] + y) * cells[0] + x].push_back(static_cast<std::uint32_t>(t));
                }
            }
        }
    }
    float rise = 0.f;
    for (std::size_t v = 0; v < points.size(); ++v)
    {
        const vector3 p{points[v].position[0], points[v].position[1], points[v].position[2]};
        const std::vector<std::uint32_t>& near =
            grid[(static_cast<std::size_t>(cellOf(p.z, 2)) * cells[1] + cellOf(p.y, 1)) * cells[0] + cellOf(p.x, 0)];
        float best = reach * reach;
        bool under = true;
        for (const std::uint32_t t : near)
        {
            const vector3 a = point(data.proxyIndices[t * 3]);
            const vector3 b = point(data.proxyIndices[t * 3 + 1]);
            const vector3 c = point(data.proxyIndices[t * 3 + 2]);
            const vector3 toPoint = p - nearestOnTriangle(p, a, b, c);
            const float distance = toPoint.lengthSquared();
            if (distance < best)
            {
                best = distance;
                under = dot(cross(b - a, c - a), p - a) < 0.f;
            }
        }
        if (under)
        {
            rise = std::max(rise, std::sqrt(best));
        }
    }
    return rise;
}

struct BuildCluster
{
    std::vector<std::uint32_t> vertices;
    // Three places in vertices a triangle.
    std::vector<std::uint8_t> triangles;
    std::uint32_t material = 0;
    std::uint32_t level = 0;
    float bounds[4] = {};
    float lodBounds[4] = {};
    float lodError = 0.f;
    float parentBounds[4] = {};
    float parentError = kVirtualNoParent;
    // The group it is in when that group is replaced: its page. 0 for one nothing replaces.
    std::uint32_t page = 0;
    // The group it was made from: the page whose clusters it replaces.
    std::uint32_t source = kVirtualNoPage;
};

struct Builder
{
    std::vector<VirtualVertex> vertices;
    std::vector<std::uint32_t> vertexMaterial;
    // Vertices at one same place have one same number here: a seam of the texture or a hard
    // edge splits a vertex, and the surface is still one there.
    std::vector<std::uint32_t> place;
    std::vector<float> placePositions;
    std::vector<BuildCluster> clusters;
    // Scratch: where a vertex is in the list being made. ~0 outside a call.
    std::vector<std::uint32_t> localOf;

    // Cuts triangles of one material into clusters. The indices are into vertices.
    void clusterize(const std::vector<std::uint32_t>& indices, std::uint32_t material, std::uint32_t level, const float* lodBounds,
                    float lodError, std::uint32_t source, std::vector<std::uint32_t>* made)
    {
        if (indices.empty())
        {
            return;
        }
        // Only the vertices these triangles use: the cutter's work grows with the vertices
        // it is given, and a group is a small part of the mesh.
        std::vector<std::uint32_t> used;
        std::vector<std::uint32_t> local(indices.size());
        for (std::size_t i = 0; i < indices.size(); ++i)
        {
            std::uint32_t& at = localOf[indices[i]];
            if (at == ~0u)
            {
                at = static_cast<std::uint32_t>(used.size());
                used.push_back(indices[i]);
            }
            local[i] = at;
        }
        std::vector<float> positions(used.size() * 3);
        for (std::size_t i = 0; i < used.size(); ++i)
        {
            std::memcpy(&positions[i * 3], vertices[used[i]].position, 3 * sizeof(float));
            localOf[used[i]] = ~0u;
        }

        const std::size_t bound = meshopt_buildMeshletsBound(local.size(), kVirtualClusterVertices, kVirtualClusterTriangles);
        std::vector<meshopt_Meshlet> meshlets(bound);
        std::vector<unsigned int> meshletVertices(bound * kVirtualClusterVertices);
        std::vector<unsigned char> meshletTriangles(bound * kVirtualClusterTriangles * 3);
        const std::size_t count = meshopt_buildMeshlets(
            meshlets.data(), meshletVertices.data(), meshletTriangles.data(), local.data(), local.size(), positions.data(), used.size(),
            3 * sizeof(float), kVirtualClusterVertices, kVirtualClusterTriangles, 0.f);
        for (std::size_t m = 0; m < count; ++m)
        {
            const meshopt_Meshlet& meshlet = meshlets[m];
            if (meshlet.triangle_count == 0)
            {
                continue;
            }
            BuildCluster cluster;
            cluster.material = material;
            cluster.level = level;
            cluster.lodError = lodError;
            cluster.source = source;
            cluster.vertices.resize(meshlet.vertex_count);
            for (unsigned int v = 0; v < meshlet.vertex_count; ++v)
            {
                cluster.vertices[v] = used[meshletVertices[meshlet.vertex_offset + v]];
            }
            cluster.triangles.assign(
                meshletTriangles.begin() + meshlet.triangle_offset,
                meshletTriangles.begin() + meshlet.triangle_offset + static_cast<std::size_t>(meshlet.triangle_count) * 3);
            const meshopt_Bounds around = meshopt_computeMeshletBounds(
                &meshletVertices[meshlet.vertex_offset], &meshletTriangles[meshlet.triangle_offset], meshlet.triangle_count,
                positions.data(), used.size(), 3 * sizeof(float));
            cluster.bounds[0] = around.center[0];
            cluster.bounds[1] = around.center[1];
            cluster.bounds[2] = around.center[2];
            cluster.bounds[3] = around.radius;
            std::memcpy(cluster.lodBounds, lodBounds ? lodBounds : cluster.bounds, sizeof(cluster.lodBounds));
            if (made)
            {
                made->push_back(static_cast<std::uint32_t>(clusters.size()));
            }
            clusters.push_back(std::move(cluster));
        }
    }

    void clusterIndices(const BuildCluster& cluster, std::vector<std::uint32_t>& out) const
    {
        for (const std::uint8_t corner : cluster.triangles)
        {
            out.push_back(cluster.vertices[corner]);
        }
    }
};

std::uint32_t floatBits(float value)
{
    // The two zeros are one place.
    if (value == 0.f)
    {
        value = 0.f;
    }
    std::uint32_t bits = 0;
    std::memcpy(&bits, &value, sizeof(bits));
    return bits;
}

struct PlaceKey
{
    std::uint32_t x;
    std::uint32_t y;
    std::uint32_t z;
    bool operator==(const PlaceKey& other) const { return x == other.x && y == other.y && z == other.z; }
};

struct PlaceHash
{
    std::size_t operator()(const PlaceKey& key) const
    {
        std::uint64_t h = key.x * 0x9E3779B97F4A7C15ull;
        h ^= (key.y + 0x7F4A7C15ull) * 0xC2B2AE3D27D4EB4Full;
        h ^= (key.z + 0x165667B1ull) * 0x9E3779B185EBCA87ull;
        return static_cast<std::size_t>(h ^ (h >> 29));
    }
};

// The open edges of some triangles: those an odd number of them use, by the places of their
// two ends. And how many separate rims those edges make.
struct Rim
{
    std::unordered_map<std::uint64_t, unsigned char> edges;
    std::size_t loops = 0;
};

Rim rimOf(const std::vector<std::uint32_t>& indices, const std::vector<std::uint32_t>& place)
{
    Rim rim;
    for (std::size_t i = 0; i + 2 < indices.size(); i += 3)
    {
        for (int e = 0; e < 3; ++e)
        {
            const std::uint32_t a = place[indices[i + e]];
            const std::uint32_t b = place[indices[i + (e + 1) % 3]];
            if (a != b)
            {
                rim.edges[(static_cast<std::uint64_t>(std::min(a, b)) << 32) | std::max(a, b)] ^= 1;
            }
        }
    }
    std::unordered_map<std::uint32_t, std::uint32_t> parent;
    const auto root = [&parent](std::uint32_t at) {
        while (true)
        {
            const auto found = parent.emplace(at, at).first;
            if (found->second == at)
            {
                return at;
            }
            at = found->second;
        }
    };
    for (auto edge = rim.edges.begin(); edge != rim.edges.end();)
    {
        if (edge->second == 0)
        {
            edge = rim.edges.erase(edge);
            continue;
        }
        const std::uint32_t a = root(static_cast<std::uint32_t>(edge->first >> 32));
        const std::uint32_t b = root(static_cast<std::uint32_t>(edge->first & 0xFFFFFFFFu));
        if (a != b)
        {
            parent[a] = b;
        }
        ++edge;
    }
    for (const auto& entry : parent)
    {
        rim.loops += entry.second == entry.first ? 1 : 0;
    }
    return rim;
}

// True when what a group became has a hole the group did not have: an open edge between
// two places of the group's border with other groups is gone, or there is one more rim.
// Folding edges never does either; taking a piece out can.
bool tornBy(const std::vector<std::uint32_t>& before, const std::vector<std::uint32_t>& after, const std::vector<std::uint32_t>& place,
            const std::vector<unsigned char>& placeShared)
{
    const Rim was = rimOf(before, place);
    const Rim is = rimOf(after, place);
    if (is.loops > was.loops)
    {
        return true;
    }
    for (const auto& edge : was.edges)
    {
        if (placeShared[edge.first >> 32] && placeShared[edge.first & 0xFFFFFFFFu] && is.edges.find(edge.first) == is.edges.end())
        {
            return true;
        }
    }
    return false;
}

} // namespace

bool buildVirtualMesh(const Mesh& mesh, const VirtualMeshBuildOptions& options, VirtualMeshData& out)
{
    out = {};
    if (mesh.hasSkin())
    {
        logError("Virtual mesh: a mesh with a skin cannot be virtualized");
        return false;
    }
    if (mesh.indexCount() < 3 || mesh.vertexCount() < 3)
    {
        logError("Virtual mesh: the mesh has no triangles");
        return false;
    }

    std::vector<SubMesh> subMeshes = mesh.subMeshes();
    if (subMeshes.empty())
    {
        subMeshes.push_back({"", 0, mesh.indexCount()});
    }
    const Vertex* sourceVertices = mesh.vertices();
    const std::uint32_t* sourceIndices = mesh.indices();
    const std::uint32_t sourceVertexCount = mesh.vertexCount();

    Builder builder;
    // A vertex belongs to one material: one that two sub-meshes use is made twice. A
    // triangle's material is then its vertices', through every simplification, since an
    // edge is only ever folded onto a vertex of a triangle that has it.
    std::vector<std::uint32_t> firstMaterial(sourceVertexCount, ~0u);
    std::vector<std::uint32_t> firstVertex(sourceVertexCount, ~0u);
    std::unordered_map<std::uint64_t, std::uint32_t> otherVertex;
    std::unordered_map<PlaceKey, std::uint32_t, PlaceHash> places;
    // Some vertex has a colour that is not white.
    bool painted = false;
    const auto vertexFor = [&](std::uint32_t source, std::uint32_t material) {
        std::uint32_t* slot = nullptr;
        if (firstMaterial[source] == ~0u || firstMaterial[source] == material)
        {
            firstMaterial[source] = material;
            slot = &firstVertex[source];
        }
        else
        {
            slot = &otherVertex.emplace((static_cast<std::uint64_t>(material) << 32) | source, ~0u).first->second;
        }
        if (*slot == ~0u)
        {
            const Vertex& from = sourceVertices[source];
            VirtualVertex made{};
            made.position[0] = from.position.x;
            made.position[1] = from.position.y;
            made.position[2] = from.position.z;
            made.normal[0] = from.normal.x;
            made.normal[1] = from.normal.y;
            made.normal[2] = from.normal.z;
            made.uv[0] = from.texCoord.x;
            made.uv[1] = from.texCoord.y;
            made.tangent[0] = from.tangent.x;
            made.tangent[1] = from.tangent.y;
            made.tangent[2] = from.tangent.z;
            made.shade = packVirtualShade(from.bitangentSign, from.color);
            *slot = static_cast<std::uint32_t>(builder.vertices.size());
            builder.vertices.push_back(made);
            painted = painted || from.color.x != 1.f || from.color.y != 1.f || from.color.z != 1.f;
            builder.vertexMaterial.push_back(material);
            const PlaceKey key{floatBits(made.position[0]), floatBits(made.position[1]), floatBits(made.position[2])};
            const auto found = places.emplace(key, static_cast<std::uint32_t>(places.size()));
            if (found.second)
            {
                builder.placePositions.insert(builder.placePositions.end(), made.position, made.position + 3);
            }
            builder.place.push_back(found.first->second);
        }
        return *slot;
    };

    std::vector<std::vector<std::uint32_t>> materialIndices(subMeshes.size());
    for (std::size_t s = 0; s < subMeshes.size(); ++s)
    {
        out.materials.push_back(subMeshes[s].material);
        const SubMesh& subMesh = subMeshes[s];
        const std::uint64_t end = static_cast<std::uint64_t>(subMesh.indexOffset) + subMesh.indexCount;
        if (end > mesh.indexCount())
        {
            logError("Virtual mesh: a sub-mesh runs past the mesh's indices");
            out = {};
            return false;
        }
        for (std::uint32_t i = subMesh.indexOffset; i + 2 < end; i += 3)
        {
            const std::uint32_t a = sourceIndices[i];
            const std::uint32_t b = sourceIndices[i + 1];
            const std::uint32_t c = sourceIndices[i + 2];
            if (a >= sourceVertexCount || b >= sourceVertexCount || c >= sourceVertexCount)
            {
                logError("Virtual mesh: an index names a vertex the mesh does not have");
                out = {};
                return false;
            }
            const std::uint32_t va = vertexFor(a, static_cast<std::uint32_t>(s));
            const std::uint32_t vb = vertexFor(b, static_cast<std::uint32_t>(s));
            const std::uint32_t vc = vertexFor(c, static_cast<std::uint32_t>(s));
            // A triangle with two corners at one place covers nothing.
            if (builder.place[va] == builder.place[vb] || builder.place[vb] == builder.place[vc] ||
                builder.place[va] == builder.place[vc])
            {
                continue;
            }
            materialIndices[s].push_back(va);
            materialIndices[s].push_back(vb);
            materialIndices[s].push_back(vc);
            ++out.sourceTriangles;
        }
    }
    if (out.sourceTriangles == 0)
    {
        logError("Virtual mesh: the mesh has no triangles");
        out = {};
        return false;
    }
    const std::size_t vertexCount = builder.vertices.size();
    const std::size_t placeCount = builder.placePositions.size() / 3;
    builder.localOf.assign(vertexCount, ~0u);

    // The authored mesh, cut.
    std::vector<std::uint32_t> pending;
    for (std::size_t s = 0; s < subMeshes.size(); ++s)
    {
        builder.clusterize(materialIndices[s], static_cast<std::uint32_t>(s), 0, nullptr, 0.f, kVirtualNoPage, &pending);
        materialIndices[s] = {};
    }

    const float* positions = builder.vertices[0].position;
    // What the simplifier holds beside where a vertex is: its normal, and on a painted mesh
    // its colour, so an edge is not folded across the border of two colours while there is
    // another to fold. An unpainted mesh is simplified by its normals alone, as ever.
    const std::size_t attributeCount = painted ? 6 : 3;
    std::vector<float> attributes(vertexCount * attributeCount);
    for (std::size_t v = 0; v < vertexCount; ++v)
    {
        float* to = &attributes[v * attributeCount];
        std::memcpy(to, builder.vertices[v].normal, 3 * sizeof(float));
        if (painted)
        {
            float handed = 1.f;
            vector3 colour;
            unpackVirtualShade(builder.vertices[v].shade, handed, colour);
            to[3] = colour.x;
            to[4] = colour.y;
            to[5] = colour.z;
        }
    }
    const float attributeWeights[6] = {0.5f, 0.5f, 0.5f, 0.5f, 0.5f, 0.5f};
    std::vector<unsigned char> lock(vertexCount, 0);
    std::vector<std::uint32_t> placeGroup(placeCount);
    std::vector<unsigned char> placeShared(placeCount);
    const std::size_t groupSize = std::max<std::uint32_t>(options.groupClusters, 2);
    // A place where two materials meet.
    std::vector<unsigned char> placeMixed(placeCount, 0);
    {
        std::vector<std::uint32_t> placeMaterial(placeCount, ~0u);
        for (std::size_t v = 0; v < vertexCount; ++v)
        {
            std::uint32_t& material = placeMaterial[builder.place[v]];
            if (material == ~0u)
            {
                material = builder.vertexMaterial[v];
            }
            else if (material != builder.vertexMaterial[v])
            {
                placeMixed[builder.place[v]] = 1;
            }
        }
    }

    // Page 0 is for the clusters nothing replaces; each group that is replaced is a page.
    std::uint32_t pageCount = 1;
    for (int level = 0; level < 64 && pending.size() > 1; ++level)
    {
        // A cluster has one material, so there are never fewer clusters than materials:
        // with one each, this is the root.
        std::vector<std::uint32_t> materialsLeft;
        for (const std::uint32_t id : pending)
        {
            if (std::find(materialsLeft.begin(), materialsLeft.end(), builder.clusters[id].material) == materialsLeft.end())
            {
                materialsLeft.push_back(builder.clusters[id].material);
            }
        }
        if (pending.size() <= materialsLeft.size())
        {
            break;
        }

        // Which clusters go together: those that share the most of their border.
        std::vector<std::uint32_t> groupOf(pending.size(), 0);
        std::size_t groupCount = 1;
        if (pending.size() > groupSize)
        {
            std::vector<unsigned int> clusterPlaces;
            std::vector<unsigned int> clusterCounts(pending.size());
            for (std::size_t c = 0; c < pending.size(); ++c)
            {
                const BuildCluster& cluster = builder.clusters[pending[c]];
                clusterCounts[c] = static_cast<unsigned int>(cluster.triangles.size());
                for (const std::uint8_t corner : cluster.triangles)
                {
                    clusterPlaces.push_back(builder.place[cluster.vertices[corner]]);
                }
            }
            groupCount = meshopt_partitionClusters(
                groupOf.data(), clusterPlaces.data(), clusterPlaces.size(), clusterCounts.data(), pending.size(),
                builder.placePositions.data(), placeCount, 3 * sizeof(float), groupSize);
        }
        std::vector<std::vector<std::uint32_t>> groups(groupCount);
        for (std::size_t c = 0; c < pending.size(); ++c)
        {
            groups[groupOf[c]].push_back(pending[c]);
        }

        // A place that two groups touch is on a border, and stays where it is: what each
        // side becomes still meets the other there.
        std::fill(placeGroup.begin(), placeGroup.end(), ~0u);
        std::fill(placeShared.begin(), placeShared.end(), static_cast<unsigned char>(0));
        for (std::size_t g = 0; g < groups.size(); ++g)
        {
            for (const std::uint32_t id : groups[g])
            {
                for (const std::uint32_t vertex : builder.clusters[id].vertices)
                {
                    std::uint32_t& owner = placeGroup[builder.place[vertex]];
                    if (owner == ~0u)
                    {
                        owner = static_cast<std::uint32_t>(g);
                    }
                    else if (owner != g)
                    {
                        placeShared[builder.place[vertex]] = 1;
                    }
                }
            }
        }

        std::vector<std::uint32_t> next;
        bool progress = false;
        std::vector<std::uint32_t> merged;
        std::vector<std::uint32_t> simplified;
        for (const std::vector<std::uint32_t>& group : groups)
        {
            if (group.empty())
            {
                continue;
            }
            merged.clear();
            float error = 0.f;
            std::uint32_t deepest = 0;
            for (const std::uint32_t id : group)
            {
                const BuildCluster& cluster = builder.clusters[id];
                builder.clusterIndices(cluster, merged);
                error = std::max(error, cluster.lodError);
                deepest = std::max(deepest, cluster.level);
                for (const std::uint32_t vertex : cluster.vertices)
                {
                    const std::uint32_t at = builder.place[vertex];
                    lock[vertex] = static_cast<unsigned char>(
                        (placeShared[at] ? meshopt_SimplifyVertex_Lock : 0) | (placeMixed[at] ? meshopt_SimplifyVertex_Protect : 0));
                }
            }
            const std::size_t target = (merged.size() / 6) * 3;
            float added = 0.f;
            // A faceted mesh has a vertex for each face at every corner, and a model made of
            // loose pieces has thousands of small islands: held to the letter, neither could
            // lose a triangle. So an edge may be folded across a seam of the normals or of
            // the texture (never across two materials: those places are protected), and a
            // piece that has become too small to matter goes whole.
            const unsigned int folding = meshopt_SimplifySparse | meshopt_SimplifyErrorAbsolute | meshopt_SimplifyPermissive;
            const auto simplify = [&](unsigned int how) {
                simplified.resize(merged.size());
                const std::size_t left = meshopt_simplifyWithAttributes(
                    simplified.data(), merged.data(), merged.size(), positions, vertexCount, sizeof(VirtualVertex), attributes.data(),
                    attributeCount * sizeof(float), attributeWeights, attributeCount, lock.data(), target, FLT_MAX, how, &added);
                simplified.resize(left);
                return left;
            };
            std::size_t kept = simplify(folding | meshopt_SimplifyPrune);
            // Taking pieces out looks at this group alone, and takes for a loose piece what
            // is joined to another group, or to another material across a protected place:
            // that would open a hole. Then the group is simplified again with nothing taken.
            if (kept == 0 || tornBy(merged, simplified, builder.place, placeShared))
            {
                kept = simplify(folding);
            }
            if (kept == 0 || kept > merged.size() * 85 / 100)
            {
                // Its border holds too much of it. It waits for the next level, where its
                // neighbours have changed and the groups are others.
                next.insert(next.end(), group.begin(), group.end());
                continue;
            }
            progress = true;
            error += added;
            const std::uint32_t page = pageCount++;

            // One sphere over those of everything under the group.
            std::vector<float> spheres(group.size() * 4);
            for (std::size_t i = 0; i < group.size(); ++i)
            {
                std::memcpy(&spheres[i * 4], builder.clusters[group[i]].lodBounds, 4 * sizeof(float));
            }
            const meshopt_Bounds over =
                meshopt_computeSphereBounds(spheres.data(), group.size(), 4 * sizeof(float), spheres.data() + 3, 4 * sizeof(float));
            float sphere[4] = {over.center[0], over.center[1], over.center[2], over.radius};
            for (std::size_t i = 0; i < group.size(); ++i)
            {
                const float dx = spheres[i * 4] - sphere[0];
                const float dy = spheres[i * 4 + 1] - sphere[1];
                const float dz = spheres[i * 4 + 2] - sphere[2];
                sphere[3] = std::max(sphere[3], std::sqrt(dx * dx + dy * dy + dz * dz) + spheres[i * 4 + 3]);
            }
            sphere[3] = sphere[3] * 1.00001f + 1.0e-7f;
            for (const std::uint32_t id : group)
            {
                BuildCluster& cluster = builder.clusters[id];
                cluster.parentError = error;
                cluster.page = page;
                std::memcpy(cluster.parentBounds, sphere, sizeof(sphere));
            }

            // Cut again, each material by itself.
            std::vector<std::uint32_t> materialsHere;
            for (std::size_t i = 0; i < simplified.size(); i += 3)
            {
                const std::uint32_t material = builder.vertexMaterial[simplified[i]];
                if (std::find(materialsHere.begin(), materialsHere.end(), material) == materialsHere.end())
                {
                    materialsHere.push_back(material);
                }
            }
            std::vector<std::uint32_t> part;
            for (const std::uint32_t material : materialsHere)
            {
                part.clear();
                for (std::size_t i = 0; i < simplified.size(); i += 3)
                {
                    if (builder.vertexMaterial[simplified[i]] == material)
                    {
                        part.insert(part.end(), simplified.begin() + i, simplified.begin() + i + 3);
                    }
                }
                builder.clusterize(part, material, deepest + 1, sphere, error, page, &next);
            }
        }
        if (!progress)
        {
            break;
        }
        pending.swap(next);
    }

    // What the file holds: the clusters a page after another, and each page with vertices of
    // its own, so a vertex two pages use is made once for each.
    std::vector<std::vector<std::uint32_t>> pageClusters(pageCount);
    for (std::size_t i = 0; i < builder.clusters.size(); ++i)
    {
        pageClusters[builder.clusters[i].page].push_back(static_cast<std::uint32_t>(i));
    }
    // For each vertex made, the vertex of the mesh it is.
    std::vector<std::uint32_t> madeFrom;
    out.clusters.reserve(builder.clusters.size());
    out.clusterSource.reserve(builder.clusters.size());
    out.pages.reserve(pageCount);
    std::vector<std::uint32_t> used;
    for (std::uint32_t p = 0; p < pageCount; ++p)
    {
        VirtualPage page;
        page.clusterFirst = static_cast<std::uint32_t>(out.clusters.size());
        page.vertexFirst = static_cast<std::uint32_t>(out.vertices.size());
        page.clusterVertexFirst = static_cast<std::uint32_t>(out.clusterVertices.size());
        page.triangleFirst = static_cast<std::uint32_t>(out.triangles.size());
        used.clear();
        for (const std::uint32_t id : pageClusters[p])
        {
            const BuildCluster& from = builder.clusters[id];
            VirtualCluster cluster{};
            std::memcpy(cluster.bounds, from.bounds, sizeof(cluster.bounds));
            std::memcpy(cluster.lodBounds, from.lodBounds, sizeof(cluster.lodBounds));
            std::memcpy(cluster.parentBounds, from.parentBounds, sizeof(cluster.parentBounds));
            cluster.lodError = from.lodError;
            cluster.parentError = from.parentError;
            cluster.vertexOffset = static_cast<std::uint32_t>(out.clusterVertices.size());
            cluster.triangleOffset = static_cast<std::uint32_t>(out.triangles.size());
            cluster.vertexCount = static_cast<std::uint32_t>(from.vertices.size());
            cluster.triangleCount = static_cast<std::uint32_t>(from.triangles.size() / 3);
            cluster.material = from.material;
            cluster.level = from.level;
            for (const std::uint32_t vertex : from.vertices)
            {
                std::uint32_t& at = builder.localOf[vertex];
                if (at == ~0u)
                {
                    at = static_cast<std::uint32_t>(out.vertices.size());
                    out.vertices.push_back(builder.vertices[vertex]);
                    madeFrom.push_back(vertex);
                    used.push_back(vertex);
                }
                out.clusterVertices.push_back(at);
            }
            for (std::size_t t = 0; t + 2 < from.triangles.size(); t += 3)
            {
                out.triangles.push_back(
                    from.triangles[t] | (static_cast<std::uint32_t>(from.triangles[t + 1]) << 8) |
                    (static_cast<std::uint32_t>(from.triangles[t + 2]) << 16));
            }
            out.clusters.push_back(cluster);
            out.clusterSource.push_back(from.source);
        }
        for (const std::uint32_t vertex : used)
        {
            builder.localOf[vertex] = ~0u;
        }
        page.clusterCount = static_cast<std::uint32_t>(out.clusters.size()) - page.clusterFirst;
        page.vertexCount = static_cast<std::uint32_t>(out.vertices.size()) - page.vertexFirst;
        page.clusterVertexCount = static_cast<std::uint32_t>(out.clusterVertices.size()) - page.clusterVertexFirst;
        page.triangleCount = static_cast<std::uint32_t>(out.triangles.size()) - page.triangleFirst;
        out.pages.push_back(page);
    }
    out.bounds.empty = false;
    out.bounds.min = {out.vertices[0].position[0], out.vertices[0].position[1], out.vertices[0].position[2]};
    out.bounds.max = out.bounds.min;
    for (const VirtualVertex& vertex : builder.vertices)
    {
        out.bounds.min.x = std::min(out.bounds.min.x, vertex.position[0]);
        out.bounds.min.y = std::min(out.bounds.min.y, vertex.position[1]);
        out.bounds.min.z = std::min(out.bounds.min.z, vertex.position[2]);
        out.bounds.max.x = std::max(out.bounds.max.x, vertex.position[0]);
        out.bounds.max.y = std::max(out.bounds.max.y, vertex.position[1]);
        out.bounds.max.z = std::max(out.bounds.max.z, vertex.position[2]);
    }

    // The coarse form: the finest level, the same everywhere, that fits in its triangles.
    // The triangles of a level fall as its error grows, so the errors are tried in order.
    const std::uint32_t most =
        options.proxyTriangles > 0 ? options.proxyTriangles : std::max<std::uint32_t>(1000u, out.sourceTriangles / 50u);
    std::vector<float> errors;
    for (const VirtualCluster& cluster : out.clusters)
    {
        errors.push_back(cluster.lodError);
    }
    std::sort(errors.begin(), errors.end());
    errors.erase(std::unique(errors.begin(), errors.end()), errors.end());
    float chosen = errors.back();
    for (const float error : errors)
    {
        std::uint64_t triangles = 0;
        for (const VirtualCluster& cluster : out.clusters)
        {
            if (cluster.lodError <= error && cluster.parentError > error)
            {
                triangles += cluster.triangleCount;
            }
        }
        if (triangles <= most)
        {
            chosen = error;
            break;
        }
    }
    std::vector<std::uint32_t> coarse;
    selectVirtualClusters(out, chosen, coarse);
    // Its vertices are its own, each vertex of the mesh once whatever pages it came from.
    const auto proxyVertex = [&](std::uint32_t made) {
        std::uint32_t& at = builder.localOf[madeFrom[made]];
        if (at == ~0u)
        {
            at = static_cast<std::uint32_t>(out.proxyVertices.size());
            out.proxyVertices.push_back(out.vertices[made]);
        }
        return at;
    };
    for (std::uint32_t material = 0; material < out.materials.size(); ++material)
    {
        SubMesh range;
        range.material = out.materials[material];
        range.indexOffset = static_cast<std::uint32_t>(out.proxyIndices.size());
        for (const std::uint32_t id : coarse)
        {
            const VirtualCluster& cluster = out.clusters[id];
            if (cluster.material != material)
            {
                continue;
            }
            for (std::uint32_t t = 0; t < cluster.triangleCount; ++t)
            {
                const std::uint32_t triangle = out.triangles[cluster.triangleOffset + t];
                out.proxyIndices.push_back(proxyVertex(out.clusterVertices[cluster.vertexOffset + (triangle & 0xFFu)]));
                out.proxyIndices.push_back(proxyVertex(out.clusterVertices[cluster.vertexOffset + ((triangle >> 8) & 0xFFu)]));
                out.proxyIndices.push_back(proxyVertex(out.clusterVertices[cluster.vertexOffset + ((triangle >> 16) & 0xFFu)]));
            }
        }
        range.indexCount = static_cast<std::uint32_t>(out.proxyIndices.size()) - range.indexOffset;
        if (range.indexCount > 0)
        {
            out.proxySubMeshes.push_back(range);
        }
    }
    // What a shadow cast by the coarse form has to stay clear of. The level's own error is
    // what its clusters may be off by at worst, many times what they are.
    const vector3 extent = out.bounds.max - out.bounds.min;
    out.proxyError = coarseFormRise(builder.vertices, out, std::min(chosen, 0.05f * extent.length()));
    return true;
}

} // namespace mh
