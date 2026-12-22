#pragma once

#include "MostlyHarmless/Api.h"
#include "MostlyHarmless/Frustum.h"
#include "MostlyHarmless/Mesh.h"
#include "MostlyHarmless/Types.h"

#include <cstdint>
#include <filesystem>
#include <memory>
#include <string>
#include <vector>

namespace mh
{

// Virtualized geometry: a mesh cut into clusters of triangles, with coarser clusters over
// them, so that a view draws each part of the mesh at the detail it needs and no more.
//
// The clusters form levels. The finest are the mesh itself, cut into pieces. Neighbouring
// clusters are put in a group, the group's triangles are simplified to about half with the
// group's border left as it is, and the result is cut into clusters again: those are the
// group's coarser form. The same is done with them, up to a few clusters for the whole mesh.
//
// A cluster carries two errors, in the mesh's own units: how far it is from the authored
// mesh (lodError), and how far the coarser clusters that replace it are (parentError). A view
// draws a cluster when its own error is small enough and its parent's is not. Every cluster
// made from one group has that group's error and sphere, and every cluster a group was made
// from has them as its parent's, so the clusters of a group are replaced together, and since
// a group's border is never simplified, what is drawn on its two sides always meets: there
// are no cracks, whatever each part's level.
//
// The clusters of a group are a page: what a view takes or leaves together. A page has its
// own vertices, so it can be on the GPU or not by itself, and a large mesh is on the GPU only
// as far as the views need it (VirtualGeometryPass.h). The record of every cluster is always
// in memory; the vertices and the triangles of a page are read from the file when a view asks
// for it.
//
// A vertex keeps the mesh's colour (Vertex::color), which tints its material as a mesh's
// does. The simplifier takes it for part of the surface, as it takes the normal, so the
// border between two painted areas holds its place at the coarser levels.
//
// This is what the editor's import cooks (buildVirtualMesh) and a `.mhvmesh` file holds.

// 48 bytes, twelve words: what a program on the GPU reads.
struct VirtualVertex
{
    float position[3];
    float normal[3];
    float uv[2];
    float tangent[3];
    // The sign of the bitangent and the vertex's colour (packVirtualShade).
    std::uint32_t shade;
};

// A vertex's last word. Its top bit is set when the bitangent's sign is negative. Under it is
// the vertex's colour, ten bits a channel with red lowest, each the square root of the
// channel so that dark colours keep their steps; a channel is held between 0 and 1. Bit 30 is
// the opposite of bit 29: read as a float the word is then an ordinary number of the
// bitangent's sign, never a NaN, an infinity or a number too small to be one, which a GPU
// may not hand on bit for bit out of a buffer of floats.
MH_API std::uint32_t packVirtualShade(float bitangentSign, const vector3& color);
MH_API void unpackVirtualShade(std::uint32_t shade, float& bitangentSign, vector3& color);

// 80 bytes, as a program on the GPU reads it. A sphere is its centre and its radius.
struct VirtualCluster
{
    // Around the cluster's own triangles: what is tested against the view.
    float bounds[4];
    // The sphere and the error of the group this cluster was made from. A cluster of the
    // authored mesh has its own sphere and an error of 0.
    float lodBounds[4];
    // Those of the group that replaces it. A cluster nothing replaces has an error of
    // kVirtualNoParent.
    float parentBounds[4];
    float lodError;
    float parentError;
    // Where its vertices start in clusterVertices, and its triangles in triangles: inside
    // the ranges of its page.
    std::uint32_t vertexOffset;
    std::uint32_t triangleOffset;
    std::uint32_t vertexCount;
    std::uint32_t triangleCount;
    // Which of the mesh's materials. A cluster has one.
    std::uint32_t material;
    // 0 for the authored mesh, one more for each time its triangles were simplified.
    std::uint32_t level;
};

inline constexpr float kVirtualNoParent = 3.0e38f;
// The most a cluster holds. A triangle names its vertices with eight bits each.
inline constexpr std::uint32_t kVirtualClusterTriangles = 128;
inline constexpr std::uint32_t kVirtualClusterVertices = 192;
// The page of a cluster that replaces none: one of the authored mesh.
inline constexpr std::uint32_t kVirtualNoPage = 0xFFFFFFFFu;

// A page: the clusters of one group, which the group's coarser form replaces together, and
// the ranges of the three arrays that are theirs alone. Page 0 holds the clusters nothing
// replaces: the coarsest of the mesh, always drawable. The pages come one after another in
// the arrays, in their order.
struct VirtualPage
{
    std::uint32_t clusterFirst = 0;
    std::uint32_t clusterCount = 0;
    std::uint32_t vertexFirst = 0;
    std::uint32_t vertexCount = 0;
    std::uint32_t clusterVertexFirst = 0;
    std::uint32_t clusterVertexCount = 0;
    std::uint32_t triangleFirst = 0;
    std::uint32_t triangleCount = 0;
};

// The vertices and the links of one page, as readVirtualPage gives them.
struct VirtualPageData
{
    std::vector<VirtualVertex> vertices;
    // For each cluster of the page, the vertices it uses: places in this page's vertices.
    std::vector<std::uint32_t> clusterVertices;
    std::vector<std::uint32_t> triangles;
};

// The open file of a mesh whose pages are read as they are asked for (openVirtualMesh).
struct VirtualPageFile;

struct VirtualMeshData
{
    // The material name of each sub-mesh of the authored mesh, in its order.
    std::vector<std::string> materials;
    // Every cluster, a page's after another's.
    std::vector<VirtualCluster> clusters;
    std::vector<VirtualPage> pages;
    // For each cluster, the page whose clusters it replaces: the group it was made from.
    // kVirtualNoPage for a cluster of the authored mesh.
    std::vector<std::uint32_t> clusterSource;
    // The vertices of every page, the vertices each cluster uses (places in vertices, within
    // its page's), and the triangles: three places in its cluster's list of vertices, the
    // first in the low eight bits, the second in the next eight, the third in the next. A
    // vertex two pages use is in both. Empty for a mesh whose pages stay in its file
    // (openVirtualMesh): readVirtualPage gives a page of either.
    std::vector<VirtualVertex> vertices;
    std::vector<std::uint32_t> clusterVertices;
    std::vector<std::uint32_t> triangles;
    std::shared_ptr<VirtualPageFile> file;
    // A coarse form of the whole mesh, with no cracks, for what cannot use the clusters: a
    // renderer that does not compute, a shadow map, a collider. Its own vertices, indices
    // into them, and a range for each material that has triangles in it.
    std::vector<VirtualVertex> proxyVertices;
    std::vector<std::uint32_t> proxyIndices;
    std::vector<SubMesh> proxySubMeshes;
    // How far the coarse form stands out of the authored mesh at most, in the mesh's units:
    // the farthest a vertex of the mesh lies under it. A twentieth of the mesh's size at most.
    // What casts a shadow with the coarse form is pushed back along the light by about this,
    // or the coarse form would shade the parts of the mesh that lie under it.
    float proxyError = 0.f;
    Aabb bounds;
    // How many triangles the authored mesh has.
    std::uint32_t sourceTriangles = 0;
};

struct VirtualMeshBuildOptions
{
    // How many clusters go into a group, about.
    std::uint32_t groupClusters = 8;
    // The most triangles the coarse form has. 0: a fiftieth of the mesh, a thousand at least.
    std::uint32_t proxyTriangles = 0;
};

// Cuts a mesh into clusters and builds the coarser levels. False, and a line in the log, for
// a mesh with a skin or with no triangles. The editor and the tests call this: it is not in
// the web player.
MH_API bool buildVirtualMesh(const Mesh& mesh, const VirtualMeshBuildOptions& options, VirtualMeshData& out);

// The `.mhvmesh` file. Reading goes through mh::files, so a packed file is found too. A file
// of the version before this one, whose vertices have no colour, is read as white.
// readVirtualMesh reads all of it. openVirtualMesh reads everything but the pages' vertices
// and links, and keeps the file open to read a page when it is asked for; where the file
// cannot be read a part at a time (a deflated entry of a pack) it reads all of it. A mesh to
// write has its pages in memory.
MH_API bool writeVirtualMesh(const VirtualMeshData& data, const std::filesystem::path& path);
MH_API bool readVirtualMesh(const std::filesystem::path& path, VirtualMeshData& out);
MH_API bool openVirtualMesh(const std::filesystem::path& path, VirtualMeshData& out);
// The most files openVirtualMesh keeps open at a time, among every mesh's. Past it the one
// read longest ago is closed, and opened again when a page of it is next asked for.
constexpr std::size_t kVirtualOpenFiles = 64;
// How many are open now.
MH_API std::size_t openVirtualPageFiles();
MH_API bool parseVirtualMesh(const std::vector<std::uint8_t>& bytes, VirtualMeshData& out);
// One page's vertices and links, from memory or from the file, checked. One thread at a time
// for a mesh whose pages stay in its file. False for a page the mesh does not have or that
// cannot be read.
MH_API bool readVirtualPage(const VirtualMeshData& data, std::uint32_t page, VirtualPageData& out);

// How the pages hang together, worked out from the clusters.
struct VirtualPageLinks
{
    // The page of each cluster.
    std::vector<std::uint32_t> pageOf;
    // For page p, parents[parentFirst[p]] to parents[parentFirst[p + 1]]: the pages that hold
    // the clusters that replace p's. They are drawable whenever p is.
    std::vector<std::uint32_t> parentFirst;
    std::vector<std::uint32_t> parents;
    // The same way, the clusters that replace p's (those whose clusterSource is p).
    std::vector<std::uint32_t> replacingFirst;
    std::vector<std::uint32_t> replacing;
};
MH_API void linkVirtualPages(const VirtualMeshData& data, VirtualPageLinks& out);

// The clusters to draw so that nothing is further than maxError from the authored mesh, the
// same everywhere: those whose own error is within it and whose parent's is not.
MH_API void selectVirtualClusters(const VirtualMeshData& data, float maxError, std::vector<std::uint32_t>& out);
// The same for a view: an error counts by how large it is seen. eye is in the mesh's own
// space, and an error e at a distance d from it counts as e / d * scale: with scale the
// height of the picture in pixels over twice the tangent of half the field of view, that is
// the error in pixels, and maxError how many pixels are let go. The distance is taken to the
// near side of the group's sphere, and no less than nearest.
MH_API void selectVirtualClusters(const VirtualMeshData& data, const vector3& eye, float scale, float nearest, float maxError,
                                  std::vector<std::uint32_t>& out);
// The same when only some pages can be drawn (present[p] not 0), as the GPU does it: a
// cluster of a page that is not there is left out, and a cluster whose finer form is not
// there is drawn in its place, however coarse it is seen. Nothing is drawn twice and nothing
// is missing as long as page 0 is present and every present page's parents are
// (VirtualPageLinks). wanted, when given, gets a 1 for each page the view would draw of had
// it all of them.
MH_API void selectVirtualClusters(const VirtualMeshData& data, const vector3& eye, float scale, float nearest, float maxError,
                                  const std::vector<unsigned char>& present, std::vector<std::uint32_t>& out,
                                  std::vector<unsigned char>* wanted = nullptr);

// The coarse form as a mesh of its own, for what takes a Mesh: a shadow map, a collider, a
// ray. Only the vertices it uses, and a sub-mesh for each material that has triangles in it.
// False when the data has no coarse form.
MH_API bool buildVirtualProxyMesh(const VirtualMeshData& data, Mesh& out);

// Checks what the rest relies on, for the tests and for a file that was just read: counts
// and offsets within their arrays, a cluster within its limits and within its page, an error
// that does not fall toward the root, and a parent's sphere that holds its cluster's. For a
// mesh whose pages stay in its file the vertices and links are checked page by page, as
// they are read. False, with why.
MH_API bool checkVirtualMesh(const VirtualMeshData& data, std::string& why);

} // namespace mh
