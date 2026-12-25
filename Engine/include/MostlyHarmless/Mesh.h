#pragma once

#include "MostlyHarmless/Api.h"
#include "MostlyHarmless/Frustum.h"
#include "MostlyHarmless/Matrix4.h"
#include "MostlyHarmless/Quaternion.h"
#include "MostlyHarmless/Types.h"

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace mh
{

struct SubMesh
{
    std::string material;
    std::uint32_t indexOffset = 0;
    std::uint32_t indexCount = 0;
};

// One camera or shadow draw. indexCount() is still the authored range.
// A coarse draw uses indices that sit after that range in the GPU buffer.
struct MeshLodDraw
{
    std::uint32_t indexOffset = 0;
    std::uint32_t indexCount = 0;
    float fade = 0.f;
    float invert = 0.f;
};

// One node in the bind hierarchy. path matches an AnimationClip track
// ("Armature/Root/Head"). Empty path is the imported root. Parents are stored
// earlier in the array.
struct SkinNode
{
    std::string path;
    std::int32_t parent = -1;
    vector3 position{};
    quaternion rotation{};
    vector3 scale{1.f, 1.f, 1.f};
};

// Palette entry. node indexes SkinNode. offset is the inverse bind for this
// mesh-space influence (identity for a rigid mesh parented to that node).
struct SkinBinding
{
    std::int32_t node = -1;
    Matrix4 offset{};
};

struct MeshSkin
{
    std::vector<SkinNode> nodes;
    std::vector<SkinBinding> bindings;
    // vertexCount * 4. Unused slots are joint 0xFFFF and weight 0.
    std::vector<std::uint16_t> joints;
    std::vector<float> weights;
};

// A blend shape (a morph target): where some of the mesh's vertices go, and how their
// normals turn, when the shape is fully on. Only the vertices it moves are kept. A face
// has one for a smile, one for each closed eye, one for each vowel; ExpressionRig mixes
// them (ExpressionRig.h).
struct MeshMorph
{
    std::string name;
    // Which vertices, and for each what is added to its position and to its normal.
    std::vector<std::uint32_t> vertices;
    std::vector<vector3> positions;
    std::vector<vector3> normals;
};

class MH_API Mesh
{
public:
    Mesh();
    ~Mesh() = default;

    Mesh(const Mesh&) = delete;
    Mesh& operator=(const Mesh&) = delete;

    std::uint64_t gpuId() const { return m_gpuId; }
    std::uint32_t contentVersion() const { return m_contentVersion; }

    void setVertices(std::vector<Vertex> vertices);
    // The same vertices with other colours, texture coordinates or normals: as many as there
    // are, none of them moved. The coarse form, which is made of their places, is kept.
    // With another count it is setVertices.
    void updateVertices(std::vector<Vertex> vertices);
    void setIndices(std::vector<std::uint32_t> indices);
    void addSubMesh(SubMesh subMesh);
    void setSkin(MeshSkin skin);
    // The mesh's blend shapes. A shape that names a vertex the mesh does not have, or whose
    // lists differ in length, is dropped.
    void setMorphs(std::vector<MeshMorph> morphs);
    std::uint32_t morphCount() const;
    // Null past the end.
    const MeshMorph* morph(std::uint32_t index) const;
    void clear();

    const Vertex* vertices() const { return m_vertices.data(); }
    std::uint32_t vertexCount() const { return static_cast<std::uint32_t>(m_vertices.size()); }

    const std::uint32_t* indices() const { return m_indices.data(); }
    std::uint32_t indexCount() const { return static_cast<std::uint32_t>(m_indices.size()); }

    // Authored indices, then any coarse ranges. Physics, UI, and the mesh preview
    // keep using indexCount() and indices().
    std::uint32_t coarseIndexCount() const { return static_cast<std::uint32_t>(m_coarseIndices.size()); }
    const std::uint32_t* coarseIndices() const { return m_coarseIndices.data(); }
    void copyGpuIndices(std::vector<std::uint32_t>& out) const;

    // 1 or 2 draws. allow is false for terrain. ndcExtent >= 0.12 stays authored.
    int lodDraws(
        std::uint32_t indexOffset,
        std::uint32_t indexCount,
        float ndcExtent,
        bool allow,
        MeshLodDraw out[2]) const;

    // Whether the mesh has a coarse form. It is made by joining the vertices that are near
    // each other, which closes what is thin (a drawn line, a lash): a mesh of such parts
    // turns it off and is drawn as authored at every size. On by default; clear() keeps it.
    void setCoarseLod(bool on);
    bool coarseLod() const { return m_coarseLod; }

    const std::vector<SubMesh>& subMeshes() const { return m_subMeshes; }

    const MeshSkin* skin() const { return m_skin ? m_skin.get() : nullptr; }
    bool hasSkin() const { return m_skin && !m_skin->bindings.empty(); }

    // Bind-pose positions. Empty until setVertices. Skinned draws inflate this
    // with skinnedDrawBounds so a rotated limb stays inside the test. A skinned mesh whose
    // stored positions are in another space than its drawn bind pose (the skin's offsets
    // undo it) gets the drawn bind pose's box instead.
    const Aabb& bounds() const { return m_bounds; }
    // The box of the positions as stored, in the space the skin's offsets take them from: what
    // a pose's palette moves (a skinned draw's box under its pose). The same as bounds() for a
    // mesh whose stored positions are its bind pose.
    const Aabb& storedBounds() const { return m_storedBounds; }

    void recalculateNormalsAndTangents();

private:
    void bumpContent();
    void rebuildBounds();
    void clearCoarse();
    void rebuildCoarse();

    struct CoarseSpan
    {
        std::uint32_t indexOffset = 0;
        std::uint32_t indexCount = 0;
    };

    std::uint64_t m_gpuId = 0;
    std::uint32_t m_contentVersion = 0;
    std::vector<Vertex> m_vertices;
    std::vector<std::uint32_t> m_indices;
    std::vector<SubMesh> m_subMeshes;
    std::unique_ptr<MeshSkin> m_skin;
    Aabb m_bounds;
    // Parallel to m_subMeshes. Offsets are into m_coarseIndices, not the GPU buffer.
    std::vector<CoarseSpan> m_coarseSpans;
    std::vector<std::uint32_t> m_coarseIndices;
    // Appended. Null for a mesh with no blend shapes.
    std::unique_ptr<std::vector<MeshMorph>> m_morphs;
    // Appended: storedBounds().
    Aabb m_storedBounds;
    // Appended: setCoarseLod().
    bool m_coarseLod = true;
};

// palette[binding] transforms a bind vertex. A short palette leaves the mesh posed as stored.
// The draw path uploads this palette (128 bones). deformSkinnedMesh stays for tests and cooks.
// Defined in the engine DLL. A backend built with another CRT must not call
// vertices() or indices() itself.
MH_API const Vertex* mhMeshVertices(const Mesh* mesh, std::uint32_t* count);
MH_API const std::uint32_t* mhMeshIndices(const Mesh* mesh, std::uint32_t* count);
// The coarse LOD indices that follow the authored ones in a GPU index buffer. Null when there are none.
MH_API const std::uint32_t* mhMeshCoarseIndices(const Mesh* mesh, std::uint32_t* count);
// Same rule for bounds(): the member sits after the vectors, so its offset depends on the CRT.
MH_API void mhMeshBounds(const Mesh* mesh, Aabb* out);

// Keeps only the bindings the vertices use (a weight above 0), in their order, and
// renumbers the joints to match. The draw path takes 128 bindings, and setSkin compacts a
// longer list this way.
MH_API void compactMeshSkin(MeshSkin& skin);

// The normals the Soft toon ink line pushes its hull along (outline_hull.glsl), one per
// vertex. Where a mesh has a hard edge its vertices are split, one per face, each with its
// face's normal, and a hull pushed along those opens at the edge: a cube's line would break
// at its corners. Here every vertex takes the sum of the different normals at its place,
// normalised: the same normal on a smooth surface (a seam of the texture splits a vertex
// without turning it), the corner's mean on a hard edge. Where they cancel (the two sides
// of a sheet) a vertex keeps its own. Places are matched to a millionth of the mesh's size.
MH_API void computeHullNormals(const Mesh& mesh, std::vector<vector3>& out);
// The same as four snorm8 per vertex, 0 then x, y, z: what the ink line reads on location
// 8 (outline_hull.glsl, yzw). Plain memory, for a backend built with another CRT. out holds
// 4 * count bytes; count is the mesh's vertex count.
MH_API void mhMeshHullNormals(const Mesh* mesh, std::int8_t* out, std::uint32_t count);

// The mesh with its blend shapes mixed in: out is the mesh's vertices, each moved by the
// sum of weight times shape over the shapes whose weight is not 0, its normal turned the
// same way and made unit again. weights holds one number for each shape, in the mesh's
// order; missing ones are 0. A weight may pass 1 or be negative.
MH_API void blendMeshMorphs(const Mesh& mesh, const float* weights, std::size_t count, std::vector<Vertex>& out);
// The same with shapes that are not the mesh's own mixed in as well: extraCount of them
// at extra, of the mesh's vertices, each by its weight in extraWeights. A vertex such a
// shape names that the mesh does not have is left out.
MH_API void blendMeshMorphs(
    const Mesh& mesh, const float* weights, std::size_t count, const MeshMorph* extra, const float* extraWeights,
    std::size_t extraCount, std::vector<Vertex>& out);

MH_API void deformSkinnedMesh(
    const Mesh& bind,
    const std::vector<Matrix4>& palette,
    std::vector<Vertex>& out);

MH_API void recalculateMeshBasis(
    std::vector<Vertex>& vertices,
    const std::vector<std::uint32_t>& indices,
    float smoothAngleDegrees = 80.f);

// Same, except that a vertex whose keepNormal entry is non-zero keeps the normal it already has
// (the one its file brought) and only gets its tangent rebuilt around it. A kept normal that is
// zero or not finite is smoothed like the others. Vertices past the end of keepNormal are smoothed.
MH_API void recalculateMeshBasis(
    std::vector<Vertex>& vertices,
    const std::vector<std::uint32_t>& indices,
    const std::vector<std::uint8_t>& keepNormal,
    float smoothAngleDegrees = 80.f);

} // namespace mh
