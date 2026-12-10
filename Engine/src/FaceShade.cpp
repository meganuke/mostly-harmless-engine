#include "MostlyHarmless/FaceShade.h"

#include "MostlyHarmless/Animator.h"
#include "MostlyHarmless/Matrix4.h"
#include "MostlyHarmless/Mesh.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <initializer_list>
#include <map>
#include <mutex>
#include <string>
#include <tuple>
#include <unordered_map>
#include <vector>

namespace mh
{

namespace
{

struct FrameKey
{
    std::uint64_t mesh = 0;
    std::uint32_t version = 0;
    std::uint32_t offset = 0;
    std::uint32_t count = 0;

    bool operator==(const FrameKey& other) const
    {
        return mesh == other.mesh && version == other.version && offset == other.offset && count == other.count;
    }
};

struct FrameKeyHash
{
    std::size_t operator()(const FrameKey& key) const
    {
        std::uint64_t h = key.mesh * 0x9E3779B97F4A7C15ull;
        h ^= (static_cast<std::uint64_t>(key.version) << 32) ^ key.offset;
        h *= 0xBF58476D1CE4E5B9ull;
        h ^= key.count;
        return static_cast<std::size_t>(h ^ (h >> 31));
    }
};

// What a face's vertices add up to, in one space: their box, their normals and how many.
struct FaceStats
{
    vector3 low{};
    vector3 high{};
    vector3 normals{};
    std::uint32_t count = 0;
};

// One part of a face that shares its head with other parts (a range of one mesh).
struct MemberKey
{
    std::uint64_t mesh = 0;
    std::uint32_t offset = 0;
    std::uint32_t count = 0;

    bool operator<(const MemberKey& other) const
    {
        return std::tie(mesh, offset, count) < std::tie(other.mesh, other.offset, other.count);
    }
};

// The parts of the faces on one head of one skeleton, and their one frame, in the
// skeleton's bind pose.
struct FaceGroup
{
    std::map<MemberKey, FaceStats> members;
    FaceFrame frame;
};

struct FrameEntry
{
    // The range's own frame, in the space the mesh stores its vertices in.
    FaceFrame frame;
    // The head the range shares, or empty when it shares none.
    std::string group;
    // From the skeleton's bind pose back to the mesh's stored space.
    Matrix4 fromBind = Matrix4::identity();
};

// Frames of meshes that are gone stay until the cache is full, then all go: each is a
// few hundred microseconds to make again.
constexpr std::size_t kFrameCacheLimit = 4096;

std::mutex g_frameMutex;
std::unordered_map<FrameKey, FrameEntry, FrameKeyHash> g_frames;
std::unordered_map<std::string, FaceGroup> g_groups;

bool contains(const std::string& text, const char* part)
{
    return text.find(part) != std::string::npos;
}

vector3 applyPoint(const Matrix4& m, const vector3& p)
{
    return {
        m.m[0] * p.x + m.m[4] * p.y + m.m[8] * p.z + m.m[12],
        m.m[1] * p.x + m.m[5] * p.y + m.m[9] * p.z + m.m[13],
        m.m[2] * p.x + m.m[6] * p.y + m.m[10] * p.z + m.m[14]};
}

vector3 applyDirection(const Matrix4& m, const vector3& v)
{
    return {
        m.m[0] * v.x + m.m[4] * v.y + m.m[8] * v.z,
        m.m[1] * v.x + m.m[5] * v.y + m.m[9] * v.z,
        m.m[2] * v.x + m.m[6] * v.y + m.m[10] * v.z};
}

void addVertex(FaceStats& stats, const vector3& position, const vector3& normal)
{
    if (stats.count == 0)
    {
        stats.low = position;
        stats.high = position;
    }
    else
    {
        stats.low = {std::min(stats.low.x, position.x), std::min(stats.low.y, position.y), std::min(stats.low.z, position.z)};
        stats.high = {std::max(stats.high.x, position.x), std::max(stats.high.y, position.y), std::max(stats.high.z, position.z)};
    }
    ++stats.count;
    const float length = std::sqrt(normal.lengthSquared());
    if (length > 1e-6f && std::isfinite(length))
    {
        stats.normals = stats.normals + normal * (1.f / length);
    }
}

void mergeStats(FaceStats& into, const FaceStats& from)
{
    if (from.count == 0)
    {
        return;
    }
    if (into.count == 0)
    {
        into = from;
        return;
    }
    into.low = {std::min(into.low.x, from.low.x), std::min(into.low.y, from.low.y), std::min(into.low.z, from.low.z)};
    into.high = {std::max(into.high.x, from.high.x), std::max(into.high.y, from.high.y), std::max(into.high.z, from.high.z)};
    into.normals = into.normals + from.normals;
    into.count += from.count;
}

// The centre is the middle of the box; forward is the mean normal where it is clear.
FaceFrame frameFromStats(const FaceStats& stats)
{
    FaceFrame frame;
    if (stats.count == 0)
    {
        return frame;
    }
    frame.center = (stats.low + stats.high) * 0.5f;
    frame.vertexCount = stats.count;
    const float clarity = std::sqrt(stats.normals.lengthSquared());
    if (clarity >= kFaceForwardClarity * static_cast<float>(stats.count) && clarity > 1e-6f)
    {
        frame.forward = stats.normals * (1.f / clarity);
        frame.forwardFromNormals = true;
    }
    return frame;
}

// The vertices the range's triangles use, each once.
std::vector<std::uint32_t> rangeVertices(const Mesh& mesh, std::uint32_t indexOffset, std::uint32_t indexCount)
{
    std::vector<std::uint32_t> used;
    const std::uint32_t vertexCount = mesh.vertexCount();
    const std::uint32_t total = mesh.indexCount();
    if (vertexCount == 0 || indexOffset >= total)
    {
        return used;
    }
    const std::uint32_t end = indexOffset + std::min(indexCount, total - indexOffset);
    const std::uint32_t* indices = mesh.indices();
    std::vector<std::uint8_t> seen(vertexCount, 0);
    for (std::uint32_t i = indexOffset; i < end; ++i)
    {
        const std::uint32_t v = indices[i];
        if (v < vertexCount && !seen[v])
        {
            seen[v] = 1;
            used.push_back(v);
        }
    }
    return used;
}

// True when node is ancestor or one of its descendants.
bool nodeUnder(const MeshSkin& skin, int node, int ancestor)
{
    for (std::size_t guard = 0; node >= 0 && static_cast<std::size_t>(node) < skin.nodes.size() && guard <= skin.nodes.size();
         ++guard)
    {
        if (node == ancestor)
        {
            return true;
        }
        node = skin.nodes[static_cast<std::size_t>(node)].parent;
    }
    return false;
}

// The head's vertices among a range's (FaceShade.h), the head's skeleton node, and the
// binding that holds most of their weight. No vertices when there is no head or too few
// of them are its.
struct HeadPick
{
    std::vector<std::uint32_t> vertices;
    int headNode = -1;
    int mainBinding = -1;
};

HeadPick pickHeadVertices(const Mesh& mesh, const std::vector<std::uint32_t>& used)
{
    HeadPick pick;
    const MeshSkin* skin = mesh.skin();
    const std::size_t vertexCount = mesh.vertexCount();
    if (!skin || skin->joints.size() < vertexCount * 4u || skin->weights.size() < vertexCount * 4u)
    {
        return pick;
    }
    // The head among the bound nodes; else among all of the skeleton's nodes, for a part
    // bound only to nodes under the head.
    int headNode = -1;
    const int headBinding = meshHeadBinding(mesh);
    if (headBinding >= 0)
    {
        headNode = skin->bindings[static_cast<std::size_t>(headBinding)].node;
    }
    else
    {
        int bestScore = 0;
        for (std::size_t n = 0; n < skin->nodes.size(); ++n)
        {
            const int score = faceHeadNameScore(skin->nodes[n].path);
            if (score > bestScore)
            {
                bestScore = score;
                headNode = static_cast<int>(n);
            }
        }
    }
    if (headNode < 0)
    {
        return pick;
    }
    // Per binding: 2 the head itself, 1 a node under it, 0 elsewhere.
    std::vector<int> reach(skin->bindings.size(), 0);
    for (std::size_t b = 0; b < skin->bindings.size(); ++b)
    {
        const int node = skin->bindings[b].node;
        if (node == headNode)
        {
            reach[b] = 2;
        }
        else if (node >= 0 && nodeUnder(*skin, node, headNode))
        {
            reach[b] = 1;
        }
    }
    // First the vertices on the head bone itself: one material over a whole character
    // keeps the hair, on bones under the head, out. When too few are, the head and what is
    // under it: a face cut into parts, each parented to its own node under the head.
    for (int level = 2; level >= 1; --level)
    {
        std::vector<std::uint32_t> picked;
        std::vector<float> bindingWeight(skin->bindings.size(), 0.f);
        for (const std::uint32_t v : used)
        {
            float weight = 0.f;
            for (int k = 0; k < 4; ++k)
            {
                const std::uint16_t joint = skin->joints[v * 4u + k];
                if (joint < reach.size() && reach[joint] >= level)
                {
                    weight += skin->weights[v * 4u + k];
                }
            }
            if (weight < 0.5f)
            {
                continue;
            }
            picked.push_back(v);
            for (int k = 0; k < 4; ++k)
            {
                const std::uint16_t joint = skin->joints[v * 4u + k];
                if (joint < reach.size() && reach[joint] >= level)
                {
                    bindingWeight[joint] += skin->weights[v * 4u + k];
                }
            }
        }
        if (picked.size() >= kFaceHeadMinVertices)
        {
            pick.vertices = std::move(picked);
            pick.headNode = headNode;
            pick.mainBinding =
                static_cast<int>(std::max_element(bindingWeight.begin(), bindingWeight.end()) - bindingWeight.begin());
            return pick;
        }
    }
    return pick;
}

// The range's frame in the space the mesh stores its vertices in.
FaceFrame storedFrame(const Mesh& mesh, const std::vector<std::uint32_t>& used, const HeadPick& pick)
{
    const std::vector<std::uint32_t>& face = pick.vertices.empty() ? used : pick.vertices;
    const Vertex* vertices = mesh.vertices();
    FaceStats stats;
    for (const std::uint32_t v : face)
    {
        addVertex(stats, vertices[v].position, vertices[v].normal);
    }
    FaceFrame frame = frameFromStats(stats);
    frame.head = !pick.vertices.empty();
    return frame;
}

// Which head of which skeleton: its path and the bind pose of the nodes from it to the
// root. The parts of one character, and every copy of it, give the same; two characters
// whose heads only share a name do not.
std::string headGroupKey(const MeshSkin& skin, int headNode)
{
    std::string key = skin.nodes[static_cast<std::size_t>(headNode)].path;
    int node = headNode;
    for (std::size_t guard = 0; node >= 0 && static_cast<std::size_t>(node) < skin.nodes.size() && guard <= skin.nodes.size();
         ++guard)
    {
        const SkinNode& bind = skin.nodes[static_cast<std::size_t>(node)];
        for (const float value : {bind.position.x, bind.position.y, bind.position.z, bind.rotation.x, bind.rotation.y,
                                  bind.rotation.z, bind.rotation.w, bind.scale.x, bind.scale.y, bind.scale.z})
        {
            key += ' ';
            key += std::isfinite(value) ? std::to_string(std::lround(static_cast<double>(value) * 10000.0)) : "x";
        }
        node = bind.parent;
    }
    return key;
}

// The frame a range draws with: its group's, taken back to the mesh's space, or its own.
// Called with g_frameMutex held.
FaceFrame entryFrame(const FrameEntry& entry)
{
    if (entry.group.empty())
    {
        return entry.frame;
    }
    const auto found = g_groups.find(entry.group);
    if (found == g_groups.end() || found->second.frame.vertexCount == 0)
    {
        return entry.frame;
    }
    const FaceFrame& shared = found->second.frame;
    FaceFrame frame = shared;
    frame.center = applyPoint(entry.fromBind, shared.center);
    const vector3 forward = applyDirection(entry.fromBind, shared.forward);
    const float length = std::sqrt(forward.lengthSquared());
    frame.forward = length > 1e-8f && std::isfinite(length) ? forward * (1.f / length) : entry.frame.forward;
    frame.head = true;
    return frame;
}

} // namespace

int faceHeadNameScore(const std::string& path)
{
    const std::size_t cut = path.find_last_of("/|:");
    std::string name = cut == std::string::npos ? path : path.substr(cut + 1);
    for (char& c : name)
    {
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    }
    if (!contains(name, "head"))
    {
        return 0;
    }
    for (const char* part : {"end", "top", "nub", "tip", "fore", "eye", "jaw"})
    {
        if (contains(name, part))
        {
            return 0;
        }
    }
    if (name == "head")
    {
        return 3;
    }
    if (name.size() > 4 && name.compare(name.size() - 4, 4, "head") == 0)
    {
        return 2;
    }
    return 1;
}

int meshHeadBinding(const Mesh& mesh)
{
    const MeshSkin* skin = mesh.skin();
    if (!skin)
    {
        return -1;
    }
    int best = -1;
    int bestScore = 0;
    for (std::size_t i = 0; i < skin->bindings.size(); ++i)
    {
        const int node = skin->bindings[i].node;
        if (node < 0 || static_cast<std::size_t>(node) >= skin->nodes.size())
        {
            continue;
        }
        const int score = faceHeadNameScore(skin->nodes[static_cast<std::size_t>(node)].path);
        if (score > bestScore)
        {
            bestScore = score;
            best = static_cast<int>(i);
        }
    }
    return best;
}

FaceFrame computeFaceFrame(const Mesh& mesh, std::uint32_t indexOffset, std::uint32_t indexCount)
{
    const std::vector<std::uint32_t> used = rangeVertices(mesh, indexOffset, indexCount);
    if (used.empty())
    {
        return FaceFrame{};
    }
    return storedFrame(mesh, used, pickHeadVertices(mesh, used));
}

FaceFrame meshFaceFrame(const Mesh& mesh, std::uint32_t indexOffset, std::uint32_t indexCount)
{
    const FrameKey key{mesh.gpuId(), mesh.contentVersion(), indexOffset, indexCount};
    {
        std::lock_guard<std::mutex> lock(g_frameMutex);
        const auto found = g_frames.find(key);
        if (found != g_frames.end())
        {
            return entryFrame(found->second);
        }
    }

    FrameEntry entry;
    FaceStats bindStats;
    const std::vector<std::uint32_t> used = rangeVertices(mesh, indexOffset, indexCount);
    if (!used.empty())
    {
        const HeadPick pick = pickHeadVertices(mesh, used);
        entry.frame = storedFrame(mesh, used, pick);
        // A face on a head: its share of the head's one frame, worked out in the skeleton's
        // bind pose, where every part of the character is in the same space.
        std::vector<Matrix4> palette;
        const MeshSkin* skin = mesh.skin();
        if (!pick.vertices.empty() && skin && poseSkin(mesh, nullptr, 0.f, palette) &&
            palette.size() == skin->bindings.size() && pick.mainBinding >= 0 &&
            static_cast<std::size_t>(pick.mainBinding) < palette.size())
        {
            std::vector<Vertex> posed;
            deformSkinnedMesh(mesh, palette, posed);
            for (const std::uint32_t v : pick.vertices)
            {
                if (v < posed.size())
                {
                    addVertex(bindStats, posed[v].position, posed[v].normal);
                }
            }
            if (bindStats.count > 0)
            {
                entry.group = headGroupKey(*skin, pick.headNode);
                entry.fromBind = palette[static_cast<std::size_t>(pick.mainBinding)].inverse();
            }
        }
    }

    std::lock_guard<std::mutex> lock(g_frameMutex);
    if (g_frames.size() >= kFrameCacheLimit)
    {
        g_frames.clear();
        g_groups.clear();
    }
    if (!entry.group.empty())
    {
        FaceGroup& group = g_groups[entry.group];
        group.members[MemberKey{key.mesh, indexOffset, indexCount}] = bindStats;
        FaceStats merged;
        for (const auto& member : group.members)
        {
            mergeStats(merged, member.second);
        }
        group.frame = frameFromStats(merged);
        group.frame.head = true;
    }
    const auto placed = g_frames.emplace(key, std::move(entry)).first;
    return entryFrame(placed->second);
}

} // namespace mh
