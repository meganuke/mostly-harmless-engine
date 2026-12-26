#include "MostlyHarmless/Mesh.h"

#include "MostlyHarmless/Animator.h"

#include "MostlyHarmless/DepthPrepass.h"
#include "MostlyHarmless/Matrix4.h"
#include "MostlyHarmless/SkinPalette.h"
#include "MostlyHarmless/Vector3.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <unordered_map>

namespace mh
{
namespace
{

std::uint64_t allocateGpuId()
{
    static std::atomic<std::uint64_t> next{1};
    return next.fetch_add(1, std::memory_order_relaxed);
}

} // namespace

Mesh::Mesh()
    : m_gpuId(allocateGpuId())
{
}

const Vertex* mhMeshVertices(const Mesh* mesh, std::uint32_t* count)
{
    if (!count)
    {
        return nullptr;
    }
    *count = 0;
    if (!mesh)
    {
        return nullptr;
    }
    *count = mesh->vertexCount();
    return mesh->vertices();
}

const std::uint32_t* mhMeshIndices(const Mesh* mesh, std::uint32_t* count)
{
    if (!count)
    {
        return nullptr;
    }
    *count = 0;
    if (!mesh)
    {
        return nullptr;
    }
    *count = mesh->indexCount();
    return mesh->indices();
}

const std::uint32_t* mhMeshCoarseIndices(const Mesh* mesh, std::uint32_t* count)
{
    if (!count)
    {
        return nullptr;
    }
    *count = 0;
    if (!mesh || mesh->coarseIndexCount() == 0)
    {
        return nullptr;
    }
    *count = mesh->coarseIndexCount();
    return mesh->coarseIndices();
}

void mhMeshBounds(const Mesh* mesh, Aabb* out)
{
    if (!out)
    {
        return;
    }
    *out = mesh ? mesh->bounds() : Aabb{};
}

void Mesh::bumpContent()
{
    ++m_contentVersion;
}

void Mesh::rebuildBounds()
{
    m_bounds = {};
    for (const Vertex& vertex : m_vertices)
    {
        expandAabb(m_bounds, vertex.position);
    }
    m_storedBounds = m_bounds;
    // A skinned mesh is drawn where its skin puts it. Most files store the vertices in that
    // bind pose already, but some store them in another space that the skin's offsets undo
    // (a glTF mesh under a bone, such as a character's eyes and mouth in centimetres under
    // a reference node; the importer warns "Skin bind pose does not match the static
    // mesh"). The stored positions' box is then somewhere else, and the frustum, occlusion
    // and shadow tests would use it. Take the drawn bind pose's box when the two disagree;
    // when they agree the stored box stays exactly as it is.
    if (!m_skin || m_bounds.empty)
    {
        return;
    }
    std::vector<Matrix4> palette;
    if (!poseSkin(*this, nullptr, 0.f, palette))
    {
        return;
    }
    std::vector<Vertex> posed;
    deformSkinnedMesh(*this, palette, posed);
    Aabb drawn;
    for (const Vertex& vertex : posed)
    {
        if (std::isfinite(vertex.position.x) && std::isfinite(vertex.position.y) && std::isfinite(vertex.position.z))
        {
            expandAabb(drawn, vertex.position);
        }
    }
    if (drawn.empty)
    {
        return;
    }
    const vector3 size = drawn.max - drawn.min;
    const float tolerance = 0.01f * std::sqrt(size.lengthSquared()) + 1e-4f;
    const bool apart = std::fabs(drawn.min.x - m_bounds.min.x) > tolerance ||
                       std::fabs(drawn.min.y - m_bounds.min.y) > tolerance ||
                       std::fabs(drawn.min.z - m_bounds.min.z) > tolerance ||
                       std::fabs(drawn.max.x - m_bounds.max.x) > tolerance ||
                       std::fabs(drawn.max.y - m_bounds.max.y) > tolerance ||
                       std::fabs(drawn.max.z - m_bounds.max.z) > tolerance;
    if (apart)
    {
        m_bounds = drawn;
    }
}

void Mesh::clearCoarse()
{
    m_coarseIndices.clear();
    m_coarseSpans.clear();
}

void Mesh::rebuildCoarse()
{
    constexpr std::uint32_t kMinSourceIndices = 144;
    constexpr std::uint32_t kMinCoarseIndices = 12;
    constexpr float kCellCount = 10.f;

    m_coarseIndices.clear();
    m_coarseSpans.assign(m_subMeshes.size(), {});
    if (!m_coarseLod || m_vertices.empty() || m_indices.size() < kMinSourceIndices)
    {
        return;
    }

    for (std::size_t submeshIndex = 0; submeshIndex < m_subMeshes.size(); ++submeshIndex)
    {
        const SubMesh& subMesh = m_subMeshes[submeshIndex];
        if (subMesh.indexCount < kMinSourceIndices || (subMesh.indexCount % 3u) != 0)
        {
            continue;
        }
        const std::uint64_t rangeEnd =
            static_cast<std::uint64_t>(subMesh.indexOffset) + subMesh.indexCount;
        if (rangeEnd > m_indices.size())
        {
            continue;
        }

        bool any = false;
        vector3 boxMin{};
        vector3 boxMax{};
        for (std::uint32_t cursor = 0; cursor < subMesh.indexCount; ++cursor)
        {
            const std::uint32_t index = m_indices[subMesh.indexOffset + cursor];
            if (index >= m_vertices.size())
            {
                continue;
            }
            const vector3& position = m_vertices[index].position;
            if (!any)
            {
                boxMin = boxMax = position;
                any = true;
                continue;
            }
            boxMin.x = std::min(boxMin.x, position.x);
            boxMin.y = std::min(boxMin.y, position.y);
            boxMin.z = std::min(boxMin.z, position.z);
            boxMax.x = std::max(boxMax.x, position.x);
            boxMax.y = std::max(boxMax.y, position.y);
            boxMax.z = std::max(boxMax.z, position.z);
        }
        if (!any)
        {
            continue;
        }
        const float longest = std::max(boxMax.x - boxMin.x, std::max(boxMax.y - boxMin.y, boxMax.z - boxMin.z));
        const float cell = longest / kCellCount;
        if (!(cell > 1.0e-6f))
        {
            continue;
        }

        // The first vertex met in each cell of the grid stands for the cell. A slot for each
        // cell and indices written by position: a scene's load reads its meshes on several
        // threads, and in a Debug build a map's lookup and a push_back each hold the
        // runtime's one lock for checked iterators.
        constexpr std::uint32_t kNone = 0xffffffffu;
        constexpr int kCells = 10;
        std::array<std::uint32_t, kCells * kCells * kCells> cellVertex;
        cellVertex.fill(kNone);
        const Vertex* const vertices = m_vertices.data();
        const std::size_t vertexCount = m_vertices.size();
        auto representative = [&](std::uint32_t index) -> std::uint32_t {
            if (index >= vertexCount)
            {
                return kNone;
            }
            const vector3& position = vertices[index].position;
            auto quantize = [&](float value, float origin) {
                int quantized = static_cast<int>(std::floor((value - origin) / cell));
                if (quantized < 0)
                {
                    quantized = 0;
                }
                if (quantized > kCells - 1)
                {
                    quantized = kCells - 1;
                }
                return quantized;
            };
            const int key = quantize(position.x, boxMin.x) + kCells * quantize(position.y, boxMin.y) +
                            kCells * kCells * quantize(position.z, boxMin.z);
            std::uint32_t& first = cellVertex[static_cast<std::size_t>(key)];
            if (first == kNone)
            {
                first = index;
            }
            return first;
        };

        const std::uint32_t* const source = m_indices.data() + subMesh.indexOffset;
        std::vector<std::uint32_t> kept(subMesh.indexCount);
        std::uint32_t* const out = kept.data();
        std::uint64_t produced = 0;
        for (std::uint32_t cursor = 0; cursor + 2 < subMesh.indexCount; cursor += 3)
        {
            const std::uint32_t i0 = representative(source[cursor]);
            const std::uint32_t i1 = representative(source[cursor + 1]);
            const std::uint32_t i2 = representative(source[cursor + 2]);
            if (i0 == kNone || i1 == kNone || i2 == kNone || i0 == i1 || i1 == i2 || i0 == i2)
            {
                continue;
            }
            out[produced] = i0;
            out[produced + 1] = i1;
            out[produced + 2] = i2;
            produced += 3;
        }

        if (produced < kMinCoarseIndices ||
            produced * 5ull > static_cast<std::uint64_t>(subMesh.indexCount) * 3ull)
        {
            continue;
        }
        const std::size_t coarseStart = m_coarseIndices.size();
        m_coarseIndices.insert(m_coarseIndices.end(), out, out + produced);
        CoarseSpan& span = m_coarseSpans[submeshIndex];
        span.indexOffset = static_cast<std::uint32_t>(coarseStart);
        span.indexCount = static_cast<std::uint32_t>(produced);
    }
}

void Mesh::copyGpuIndices(std::vector<std::uint32_t>& out) const
{
    out.clear();
    out.reserve(m_indices.size() + m_coarseIndices.size());
    out.insert(out.end(), m_indices.begin(), m_indices.end());
    out.insert(out.end(), m_coarseIndices.begin(), m_coarseIndices.end());
}

int Mesh::lodDraws(
    std::uint32_t indexOffset,
    std::uint32_t indexCount,
    float ndcExtent,
    bool allow,
    MeshLodDraw out[2]) const
{
    if (!out)
    {
        return 0;
    }
    out[0] = {};
    out[0].indexOffset = indexOffset;
    out[0].indexCount = indexCount;
    out[1] = {};
    if (!allow || indexCount == 0 || !(ndcExtent < kMeshLodFullExtent) || m_coarseSpans.size() != m_subMeshes.size())
    {
        return 1;
    }

    const CoarseSpan* span = nullptr;
    for (std::size_t i = 0; i < m_subMeshes.size(); ++i)
    {
        if (m_subMeshes[i].indexOffset == indexOffset && m_subMeshes[i].indexCount == indexCount &&
            m_coarseSpans[i].indexCount >= 12u)
        {
            span = &m_coarseSpans[i];
            break;
        }
    }
    if (!span)
    {
        return 1;
    }

    const std::uint64_t gpuOffset = static_cast<std::uint64_t>(m_indices.size()) + span->indexOffset;
    const std::uint64_t gpuEnd = gpuOffset + span->indexCount;
    if (gpuOffset > 0xffffffffull || gpuEnd > m_indices.size() + m_coarseIndices.size())
    {
        return 1;
    }
    const auto coarseOffset = static_cast<std::uint32_t>(gpuOffset);
    if (ndcExtent <= kMeshLodCoarseExtent)
    {
        out[0].indexOffset = coarseOffset;
        out[0].indexCount = span->indexCount;
        return 1;
    }

    const float fade = (kMeshLodFullExtent - ndcExtent) / (kMeshLodFullExtent - kMeshLodCoarseExtent);
    out[0].fade = fade;
    out[1].indexOffset = coarseOffset;
    out[1].indexCount = span->indexCount;
    out[1].fade = fade;
    out[1].invert = 1.f;
    return 2;
}

void Mesh::setCoarseLod(bool on)
{
    if (on == m_coarseLod)
    {
        return;
    }
    m_coarseLod = on;
    // The GPU's index buffer holds the coarse indices after the authored ones.
    rebuildCoarse();
    bumpContent();
}

void Mesh::setVertices(std::vector<Vertex> vertices)
{
    m_vertices = std::move(vertices);
    rebuildBounds();
    clearCoarse();
    bumpContent();
}

void Mesh::updateVertices(std::vector<Vertex> vertices)
{
    if (vertices.size() != m_vertices.size())
    {
        setVertices(std::move(vertices));
        return;
    }
    m_vertices = std::move(vertices);
    bumpContent();
}

void Mesh::setIndices(std::vector<std::uint32_t> indices)
{
    m_indices = std::move(indices);
    clearCoarse();
    bumpContent();
}

void Mesh::addSubMesh(SubMesh subMesh)
{
    m_subMeshes.push_back(std::move(subMesh));
    rebuildCoarse();
    bumpContent();
}

namespace
{

// The draw path's palette (skinning.inc.glsl): bindings past it are dropped.
constexpr std::size_t kDrawSkinBones = 128;

} // namespace

void compactMeshSkin(MeshSkin& skin)
{
    if (skin.bindings.empty() || skin.weights.size() != skin.joints.size())
    {
        return;
    }
    std::vector<std::uint8_t> used(skin.bindings.size(), 0);
    for (std::size_t i = 0; i < skin.joints.size(); ++i)
    {
        const std::uint16_t joint = skin.joints[i];
        if (joint != 0xFFFFu && joint < skin.bindings.size() && skin.weights[i] > 0.f)
        {
            used[joint] = 1;
        }
    }
    // The kept bindings stay in the order the file gave them.
    std::vector<int> remap(skin.bindings.size(), -1);
    std::vector<SkinBinding> kept;
    for (std::size_t joint = 0; joint < used.size(); ++joint)
    {
        if (used[joint])
        {
            remap[joint] = static_cast<int>(kept.size());
            kept.push_back(skin.bindings[joint]);
        }
    }
    if (kept.empty())
    {
        return;
    }
    for (std::size_t i = 0; i < skin.joints.size(); ++i)
    {
        const std::uint16_t joint = skin.joints[i];
        if (joint == 0xFFFFu || joint >= remap.size() || remap[joint] < 0 || !(skin.weights[i] > 0.f))
        {
            skin.joints[i] = 0xFFFFu;
            skin.weights[i] = 0.f;
            continue;
        }
        skin.joints[i] = static_cast<std::uint16_t>(remap[joint]);
    }
    skin.bindings = std::move(kept);
}

void Mesh::setSkin(MeshSkin skin)
{
    if (skin.bindings.empty() || skin.joints.size() != m_vertices.size() * 4 ||
        skin.weights.size() != skin.joints.size())
    {
        if (m_skin)
        {
            m_skin.reset();
            rebuildBounds();
            bumpContent();
        }
        return;
    }
    // A list the draw path already takes is left as it is.
    if (skin.bindings.size() > kDrawSkinBones)
    {
        compactMeshSkin(skin);
    }
    m_skin = std::make_unique<MeshSkin>(std::move(skin));
    // The box is the drawn bind pose's when the stored positions are somewhere else.
    rebuildBounds();
    // The skin stream is part of the GPU mesh. Bump so a cache that already
    // uploaded the bind vertices picks up joints and weights.
    bumpContent();
}

void packSkinInfluences(const Mesh& mesh, SkinInfluence* out, std::uint32_t count)
{
    if (!out || count == 0)
    {
        return;
    }
    for (std::uint32_t i = 0; i < count; ++i)
    {
        out[i] = {};
    }
    const MeshSkin* skin = mesh.skin();
    if (!skin || skin->joints.size() != static_cast<std::size_t>(count) * 4 ||
        skin->weights.size() != skin->joints.size())
    {
        return;
    }
    for (std::uint32_t i = 0; i < count; ++i)
    {
        const std::size_t base = static_cast<std::size_t>(i) * 4;
        for (int influence = 0; influence < 4; ++influence)
        {
            out[i].joints[influence] = skin->joints[base + static_cast<std::size_t>(influence)];
            out[i].weights[influence] = skin->weights[base + static_cast<std::size_t>(influence)];
        }
    }
}

void Mesh::setMorphs(std::vector<MeshMorph> morphs)
{
    std::vector<MeshMorph> kept;
    for (MeshMorph& morph : morphs)
    {
        if (morph.positions.size() != morph.vertices.size() || morph.normals.size() != morph.vertices.size())
        {
            continue;
        }
        bool inside = true;
        for (std::uint32_t vertex : morph.vertices)
        {
            inside = inside && vertex < m_vertices.size();
        }
        if (inside)
        {
            kept.push_back(std::move(morph));
        }
    }
    if (kept.empty())
    {
        m_morphs.reset();
    }
    else
    {
        m_morphs = std::make_unique<std::vector<MeshMorph>>(std::move(kept));
    }
}

std::uint32_t Mesh::morphCount() const
{
    return m_morphs ? static_cast<std::uint32_t>(m_morphs->size()) : 0u;
}

const MeshMorph* Mesh::morph(std::uint32_t index) const
{
    return m_morphs && index < m_morphs->size() ? &(*m_morphs)[index] : nullptr;
}

void blendMeshMorphs(const Mesh& mesh, const float* weights, std::size_t count, std::vector<Vertex>& out)
{
    blendMeshMorphs(mesh, weights, count, nullptr, nullptr, 0, out);
}

void blendMeshMorphs(
    const Mesh& mesh, const float* weights, std::size_t count, const MeshMorph* extra, const float* extraWeights,
    std::size_t extraCount, std::vector<Vertex>& out)
{
    out.assign(mesh.vertices(), mesh.vertices() + mesh.vertexCount());
    std::vector<std::uint8_t> turned;
    const auto mix = [&](const MeshMorph& morph, float weight) {
        if (turned.empty())
        {
            turned.assign(out.size(), 0);
        }
        const std::size_t moved = std::min({morph.vertices.size(), morph.positions.size(), morph.normals.size()});
        for (std::size_t i = 0; i < moved; ++i)
        {
            if (morph.vertices[i] >= out.size())
            {
                continue;
            }
            Vertex& vertex = out[morph.vertices[i]];
            vertex.position = vertex.position + morph.positions[i] * weight;
            vertex.normal = vertex.normal + morph.normals[i] * weight;
            turned[morph.vertices[i]] = 1;
        }
    };
    const std::uint32_t shapes = mesh.morphCount();
    for (std::uint32_t s = 0; s < shapes && s < count; ++s)
    {
        const float weight = weights ? weights[s] : 0.f;
        if (weight != 0.f)
        {
            mix(*mesh.morph(s), weight);
        }
    }
    for (std::size_t s = 0; extra && extraWeights && s < extraCount; ++s)
    {
        // Not a number is no weight.
        if (extraWeights[s] != 0.f && extraWeights[s] == extraWeights[s])
        {
            mix(extra[s], extraWeights[s]);
        }
    }
    for (std::size_t i = 0; i < turned.size(); ++i)
    {
        if (turned[i] == 0)
        {
            continue;
        }
        const float length = out[i].normal.length();
        if (length > 1.0e-6f)
        {
            out[i].normal = out[i].normal * (1.f / length);
        }
        else
        {
            out[i].normal = mesh.vertices()[i].normal;
        }
    }
}

void Mesh::clear()
{
    m_vertices.clear();
    m_indices.clear();
    m_subMeshes.clear();
    m_skin.reset();
    m_morphs.reset();
    m_bounds = {};
    m_storedBounds = {};
    clearCoarse();
    bumpContent();
}

void Mesh::recalculateNormalsAndTangents()
{
    recalculateMeshBasis(m_vertices, m_indices);
    bumpContent();
}

namespace
{

vector3 transformPoint(const Matrix4& m, const vector3& p)
{
    return {
        m.m[0] * p.x + m.m[4] * p.y + m.m[8] * p.z + m.m[12],
        m.m[1] * p.x + m.m[5] * p.y + m.m[9] * p.z + m.m[13],
        m.m[2] * p.x + m.m[6] * p.y + m.m[10] * p.z + m.m[14]};
}

vector3 transformVector(const Matrix4& m, const vector3& p)
{
    return {
        m.m[0] * p.x + m.m[4] * p.y + m.m[8] * p.z,
        m.m[1] * p.x + m.m[5] * p.y + m.m[9] * p.z,
        m.m[2] * p.x + m.m[6] * p.y + m.m[10] * p.z};
}

} // namespace

void deformSkinnedMesh(const Mesh& bind, const std::vector<Matrix4>& palette, std::vector<Vertex>& out)
{
    const std::uint32_t count = bind.vertexCount();
    out.assign(bind.vertices(), bind.vertices() + count);
    const MeshSkin* skin = bind.skin();
    if (!skin || palette.size() != skin->bindings.size() || skin->joints.size() != static_cast<std::size_t>(count) * 4)
    {
        return;
    }
    for (std::uint32_t i = 0; i < count; ++i)
    {
        const std::size_t base = static_cast<std::size_t>(i) * 4;
        vector3 position{};
        vector3 normal{};
        vector3 tangent{};
        float weightSum = 0.f;
        for (int influence = 0; influence < 4; ++influence)
        {
            const std::uint16_t joint = skin->joints[base + static_cast<std::size_t>(influence)];
            const float weight = skin->weights[base + static_cast<std::size_t>(influence)];
            if (joint == 0xFFFFu || !(weight > 0.f) || joint >= palette.size())
            {
                continue;
            }
            const Matrix4& pose = palette[joint];
            const Vertex& source = bind.vertices()[i];
            position += transformPoint(pose, source.position) * weight;
            normal += transformVector(pose, source.normal) * weight;
            tangent += transformVector(pose, source.tangent) * weight;
            weightSum += weight;
        }
        if (!(weightSum > 1.0e-8f))
        {
            continue;
        }
        const float inv = 1.f / weightSum;
        out[i].position = position * inv;
        if (normal.lengthSquared() > 1.0e-12f)
        {
            out[i].normal = (normal * inv).normalized();
        }
        if (tangent.lengthSquared() > 1.0e-12f)
        {
            out[i].tangent = (tangent * inv).normalized();
        }
    }
}

void computeHullNormals(const Mesh& mesh, std::vector<vector3>& out)
{
    const std::uint32_t count = mesh.vertexCount();
    const Vertex* vertices = mesh.vertices();
    out.resize(count);
    if (count == 0 || !vertices)
    {
        return;
    }
    vector3 low = vertices[0].position;
    vector3 high = low;
    for (std::uint32_t i = 0; i < count; ++i)
    {
        const vector3& p = vertices[i].position;
        low = {std::min(low.x, p.x), std::min(low.y, p.y), std::min(low.z, p.z)};
        high = {std::max(high.x, p.x), std::max(high.y, p.y), std::max(high.z, p.z)};
        out[i] = vertices[i].normal;
    }
    const float size = std::max({high.x - low.x, high.y - low.y, high.z - low.z});
    const float cell = std::isfinite(size) && size > 0.f ? size * 1.0e-6f : 1.0e-6f;
    const auto quantize = [&](float v, float origin) {
        return static_cast<std::int64_t>(std::llround(static_cast<double>(v - origin) / cell));
    };
    struct Place
    {
        std::int64_t x = 0;
        std::int64_t y = 0;
        std::int64_t z = 0;
        std::uint32_t vertex = 0;
    };
    std::vector<Place> places;
    places.reserve(count);
    for (std::uint32_t i = 0; i < count; ++i)
    {
        const vector3& p = vertices[i].position;
        if (!std::isfinite(p.x) || !std::isfinite(p.y) || !std::isfinite(p.z))
        {
            continue;
        }
        places.push_back(Place{quantize(p.x, low.x), quantize(p.y, low.y), quantize(p.z, low.z), i});
    }
    std::sort(places.begin(), places.end(), [](const Place& a, const Place& b) {
        if (a.x != b.x)
        {
            return a.x < b.x;
        }
        if (a.y != b.y)
        {
            return a.y < b.y;
        }
        if (a.z != b.z)
        {
            return a.z < b.z;
        }
        return a.vertex < b.vertex;
    });
    std::vector<vector3> distinct;
    for (std::size_t first = 0; first < places.size();)
    {
        std::size_t end = first + 1;
        while (end < places.size() && places[end].x == places[first].x && places[end].y == places[first].y &&
               places[end].z == places[first].z)
        {
            ++end;
        }
        if (end - first > 1)
        {
            // The different normals at this place, each once: a seam of the texture repeats
            // one normal and should not weigh it twice.
            distinct.clear();
            for (std::size_t k = first; k < end; ++k)
            {
                const vector3& n = vertices[places[k].vertex].normal;
                const float length = std::sqrt(n.lengthSquared());
                if (!(length > 1.0e-6f) || !std::isfinite(length))
                {
                    continue;
                }
                const vector3 unit = n * (1.f / length);
                const bool seen = std::any_of(distinct.begin(), distinct.end(), [&](const vector3& d) {
                    return dot(d, unit) > 0.9999f;
                });
                if (!seen)
                {
                    distinct.push_back(unit);
                }
            }
            vector3 sum{};
            for (const vector3& d : distinct)
            {
                sum = sum + d;
            }
            const float length = std::sqrt(sum.lengthSquared());
            // Normals that cancel (a sheet's two sides) leave each vertex its own.
            if (distinct.size() > 1 && length > 0.25f)
            {
                const vector3 smooth = sum * (1.f / length);
                for (std::size_t k = first; k < end; ++k)
                {
                    out[places[k].vertex] = smooth;
                }
            }
        }
        first = end;
    }
}

void mhMeshHullNormals(const Mesh* mesh, std::int8_t* out, std::uint32_t count)
{
    if (!mesh || !out || count == 0)
    {
        return;
    }
    std::vector<vector3> hull;
    computeHullNormals(*mesh, hull);
    const auto snorm8 = [](float v) {
        if (!(v == v))
        {
            return static_cast<std::int8_t>(0);
        }
        v = std::min(std::max(v, -1.f), 1.f);
        return v <= -1.f ? static_cast<std::int8_t>(-128) : static_cast<std::int8_t>(std::lround(v * 127.f));
    };
    for (std::uint32_t i = 0; i < count; ++i)
    {
        const vector3 n = i < hull.size() ? hull[i] : vector3{};
        out[i * 4u] = 0;
        out[i * 4u + 1u] = snorm8(n.x);
        out[i * 4u + 2u] = snorm8(n.y);
        out[i * 4u + 3u] = snorm8(n.z);
    }
}

void recalculateMeshBasis(
    std::vector<Vertex>& vertices,
    const std::vector<std::uint32_t>& indices,
    float smoothAngleDegrees)
{
    recalculateMeshBasis(vertices, indices, std::vector<std::uint8_t>{}, smoothAngleDegrees);
}

void recalculateMeshBasis(
    std::vector<Vertex>& vertices,
    const std::vector<std::uint32_t>& indices,
    const std::vector<std::uint8_t>& keepNormal,
    float smoothAngleDegrees)
{
    if (vertices.empty() || indices.size() < 3)
    {
        return;
    }

    std::vector<vector3> ownNormal(vertices.size(), vector3{});
    std::vector<vector3> tangents(vertices.size(), vector3{});
    std::vector<vector3> bitangents(vertices.size(), vector3{});

    for (std::size_t i = 0; i + 2 < indices.size(); i += 3)
    {
        const std::uint32_t i0 = indices[i];
        const std::uint32_t i1 = indices[i + 1];
        const std::uint32_t i2 = indices[i + 2];
        if (i0 >= vertices.size() || i1 >= vertices.size() || i2 >= vertices.size())
        {
            continue;
        }

        const vector3& p0 = vertices[i0].position;
        const vector3& p1 = vertices[i1].position;
        const vector3& p2 = vertices[i2].position;
        const vector3 e1 = p1 - p0;
        const vector3 e2 = p2 - p0;
        const vector3 faceNormal = cross(e1, e2);
        ownNormal[i0] += faceNormal;
        ownNormal[i1] += faceNormal;
        ownNormal[i2] += faceNormal;

        const vector2 uv0 = vertices[i0].texCoord;
        const vector2 uv1 = vertices[i1].texCoord;
        const vector2 uv2 = vertices[i2].texCoord;
        const float du1 = uv1.x - uv0.x;
        const float dv1 = uv1.y - uv0.y;
        const float du2 = uv2.x - uv0.x;
        const float dv2 = uv2.y - uv0.y;
        const float denom = du1 * dv2 - du2 * dv1;
        if (std::fabs(denom) < 1.0e-12f)
        {
            continue;
        }
        const float r = 1.f / denom;
        const vector3 tangent = (e1 * dv2 - e2 * dv1) * r;
        const vector3 bitangent = (e2 * du1 - e1 * du2) * r;
        tangents[i0] += tangent;
        tangents[i1] += tangent;
        tangents[i2] += tangent;
        bitangents[i0] += bitangent;
        bitangents[i1] += bitangent;
        bitangents[i2] += bitangent;
    }

    struct PosKey
    {
        int x = 0;
        int y = 0;
        int z = 0;
        bool operator==(const PosKey& other) const
        {
            return x == other.x && y == other.y && z == other.z;
        }
    };
    struct PosKeyHash
    {
        std::size_t operator()(const PosKey& key) const
        {
            return static_cast<std::size_t>(key.x) * 73856093u ^
                   static_cast<std::size_t>(key.y) * 19349663u ^
                   static_cast<std::size_t>(key.z) * 83492791u;
        }
    };

    auto quantize = [](const vector3& p) {
        constexpr float scale = 10000.f;
        PosKey key{};
        key.x = static_cast<int>(std::lround(p.x * scale));
        key.y = static_cast<int>(std::lround(p.y * scale));
        key.z = static_cast<int>(std::lround(p.z * scale));
        return key;
    };

    std::unordered_map<PosKey, std::vector<std::uint32_t>, PosKeyHash> groups;
    groups.reserve(vertices.size());
    for (std::uint32_t i = 0; i < static_cast<std::uint32_t>(vertices.size()); ++i)
    {
        groups[quantize(vertices[i].position)].push_back(i);
    }

    const float angle = smoothAngleDegrees < 0.f ? 0.f : (smoothAngleDegrees > 180.f ? 180.f : smoothAngleDegrees);
    const float minDot = std::cos(angle * 3.14159265358979323846f / 180.f);

    std::vector<vector3> smoothed(vertices.size(), {0.f, 1.f, 0.f});
    for (const auto& [_, members] : groups)
    {
        for (std::uint32_t i : members)
        {
            const float ilen = ownNormal[i].length();
            if (ilen <= 1.0e-8f)
            {
                continue;
            }
            const vector3 ni = ownNormal[i] / ilen;
            vector3 summed = ownNormal[i];
            for (std::uint32_t j : members)
            {
                if (j == i)
                {
                    continue;
                }
                const float jlen = ownNormal[j].length();
                if (jlen <= 1.0e-8f)
                {
                    continue;
                }
                const vector3 nj = ownNormal[j] / jlen;
                if (dot(ni, nj) >= minDot)
                {
                    summed += ownNormal[j];
                }
            }
            const float slen = summed.length();
            smoothed[i] = slen > 1.0e-8f ? summed / slen : ni;
        }
    }

    for (std::size_t i = 0; i < vertices.size(); ++i)
    {
        vector3 n = smoothed[i];
        if (i < keepNormal.size() && keepNormal[i] != 0)
        {
            const vector3 own = vertices[i].normal;
            const float len = own.length();
            if (std::isfinite(len) && len > 1.0e-6f)
            {
                n = own / len;
            }
        }
        vector3 t = tangents[i] - n * dot(n, tangents[i]);
        const float tlen = t.length();
        t = tlen > 1.0e-8f ? t / tlen : vector3{1.f, 0.f, 0.f};
        const float sign = dot(cross(n, t), bitangents[i]) < 0.f ? -1.f : 1.f;
        vertices[i].normal = n;
        vertices[i].tangent = t;
        vertices[i].bitangentSign = sign;
    }
}

} // namespace mh
