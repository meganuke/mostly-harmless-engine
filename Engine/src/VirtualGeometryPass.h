#pragma once

#include "MostlyHarmless/Api.h"
#include "MostlyHarmless/GpuCompute.h"
#include "MostlyHarmless/Matrix4.h"
#include "MostlyHarmless/RenderSystem.h"
#include "MostlyHarmless/VirtualGeometry.h"

#include <cstdint>
#include <memory>
#include <unordered_map>
#include <vector>

namespace mh
{

// The virtualized geometry of a scene's frame, on the GPU (VirtualGeometry.h). The scene
// adds each instance in view; submit then queues the frame's compute work and hands the
// result to the renderer:
//
//   1. virtual_clear    no pixel has a depth
//      virtual_walk     the clusters of each instance the cull has to look at, the
//                       candidates: those of the pages its tree does not leave out
//   2. virtual_cull     of the candidates, the clusters each instance needs, into the visible
//                       list: those with small triangles in its first part, the others in
//                       its second
//   3. virtual_raster   the triangles of the first part, into a buffer of depths
//   4. virtual_raster   the depths of the second part's smaller triangles, for what they hide
//      virtual_pyramid  the farthest of those depths over larger and larger blocks
//   5. virtual_cull     again: the clusters step 2 set aside as hidden behind the last
//                       frame's pyramid, taken now unless this frame's hides them
//   6. virtual_raster   the depths of what step 5 took
//   7. virtual_raster   everything again, into a buffer of identifiers
//   8. RenderSystem::drawVirtualGeometry makes the G-buffer of the identifiers, and draws
//      the second part with the renderer's rasterizer
//
// Only what compute drew is in the pyramid: the large triangles of the clusters the
// rasterizer draws and the scene's other meshes hide nothing.
//
// The clusters of every mesh are in three buffers they share (vertices, clusters, links).
// The instances and their materials are written each frame. The layouts are in
// virtual_types.glsl.
//
// The pages of a mesh hang in a tree (VirtualPageTree), made when the mesh is first drawn and
// kept in a buffer every mesh shares. The walk goes through it for each instance, so a frame's
// work grows with what is drawn and not with the clusters the instances in view have: a mesh
// seen from afar costs a few tests, whatever its size. MH_VIRTUAL_HIERARCHY=0 leaves the walk
// out, and every cluster of every instance is then a candidate.
//
// The walk and the cull of what it lists go in parts, the spans of some instances in their
// order at a time (kWalkPartClusters clusters of theirs). When a frame's clusters are more
// than the visible list holds it is then the last instances' that are left out, as when the
// cull went over every cluster in dispatches that followed that order. The list of
// candidates is no limit: what a part lists past its room, the walk culls itself.
//
// The record of every cluster of a mesh is written when the mesh is first drawn. Its vertices
// and its links come by the page (VirtualMesh.h), into two buffers of a fixed size that the
// pages share (setMemory): page 0 with the mesh, the others when a view asks for them. The
// cull notes each page it draws of or would draw of; that comes back from the GPU a few
// frames later, and submit then reads the pages asked for that are not there, their parents
// first, up to kLoadBytes a frame, and when there is no room lets go of pages that the last
// kKeepAnswers answers of the GPU did not ask for and no other page needs. (Answers, not
// frames: how many frames one takes to come back is each renderer's own.) While a page is on its way the
// coarser clusters over it are drawn in its place. A page is read on the frame's thread.
// The w, in clip space, of a point on the near side of a view, from the matrix that takes
// the world to clip space and the depth the near side has there (1, 0 or -1). For a view in
// perspective that is the distance to the near side. 0 for a view with none.
MH_API float virtualGeometryNearW(const Matrix4& viewProj, float nearDepth);

// The pages of a mesh as a tree, in the words the GPU reads (virtual_types.glsl has the
// layout and why a page that fails its test takes everything under it along). A page hangs
// from one of its parents (VirtualPageLinks), one whose sphere holds its own and whose error
// is no smaller; with none like that it hangs from the root, page 0, as does a page whose
// clusters do not share one parent: such a page always passes. So whatever the data, the
// walk leaves out no cluster the cull would take.
struct VirtualPageTree
{
    std::vector<std::uint32_t> words;
    std::uint32_t spans = 0;
    std::uint32_t nodes = 0;
    // For span s, how many clusters the spans before it have: one more entry than spans.
    // Not on the GPU; the pass sizes the cull of a part of the spans with it.
    std::vector<std::uint32_t> spanClusters;
    // The most pages between a page and the root.
    std::uint32_t depth = 0;
};

// A part of a frame's walk: a run of spans, counted over every instance's in the order of
// the instances, and the clusters those spans have between them, which is the most the part
// can list.
struct VirtualWalkPart
{
    std::uint32_t spanFirst = 0;
    std::uint32_t spanCount = 0;
    std::uint64_t clusters = 0;
};

// Ranges of a buffer handed out and taken back: where the pages' vertices and links go.
struct VirtualRangePool
{
    static constexpr std::uint32_t kNone = 0xFFFFFFFFu;

    void reset(std::uint32_t capacity)
    {
        m_free.clear();
        if (capacity > 0)
        {
            m_free.push_back({0, capacity});
        }
        m_capacity = capacity;
        m_used = 0;
    }
    // Where size items in a row are, the first place that holds them. kNone when none does.
    std::uint32_t take(std::uint32_t size)
    {
        for (std::size_t i = 0; i < m_free.size(); ++i)
        {
            if (m_free[i].size >= size)
            {
                const std::uint32_t at = m_free[i].first;
                m_free[i].first += size;
                m_free[i].size -= size;
                if (m_free[i].size == 0)
                {
                    m_free.erase(m_free.begin() + static_cast<std::ptrdiff_t>(i));
                }
                m_used += size;
                return at;
            }
        }
        return kNone;
    }
    bool fits(std::uint32_t size) const
    {
        for (const Range& range : m_free)
        {
            if (range.size >= size)
            {
                return true;
            }
        }
        return false;
    }
    // What take gave: free again, and one with the free ranges beside it.
    void give(std::uint32_t first, std::uint32_t size)
    {
        if (size == 0)
        {
            return;
        }
        std::size_t at = 0;
        while (at < m_free.size() && m_free[at].first < first)
        {
            ++at;
        }
        m_free.insert(m_free.begin() + static_cast<std::ptrdiff_t>(at), {first, size});
        if (at + 1 < m_free.size() && m_free[at].first + m_free[at].size == m_free[at + 1].first)
        {
            m_free[at].size += m_free[at + 1].size;
            m_free.erase(m_free.begin() + static_cast<std::ptrdiff_t>(at) + 1);
        }
        if (at > 0 && m_free[at - 1].first + m_free[at - 1].size == m_free[at].first)
        {
            m_free[at - 1].size += m_free[at].size;
            m_free.erase(m_free.begin() + static_cast<std::ptrdiff_t>(at));
        }
        m_used -= size;
    }
    std::uint32_t capacity() const { return m_capacity; }
    std::uint32_t used() const { return m_used; }

private:
    struct Range
    {
        std::uint32_t first;
        std::uint32_t size;
    };
    // By where they start.
    std::vector<Range> m_free;
    std::uint32_t m_capacity = 0;
    std::uint32_t m_used = 0;
};

// What an instance is drawn with besides its materials (VirtualGeometry's setters).
struct VirtualInstanceEffects
{
    float dissolve = 0.f;
    // DissolveStyle, as a number.
    float dissolveStyle = 0.f;
    vector3 dissolveEdge{1.f, 1.f, 1.f};
    // The bottom and the height of the mesh, for a dissolve that sweeps (dissolveSweepBounds).
    float sweepMinY = 0.f;
    float sweepHeight = 1.f;
    float highlight = 0.f;
    vector3 highlightColor{1.f, 1.f, 1.f};
    bool outline = false;
    vector3 outlineColor{1.f, 1.f, 1.f};
};

class VirtualGeometryPass
{
public:
    // The most clusters a frame draws in compute, and the most it hands to the rasterizer;
    // past either, clusters are left out.
    static constexpr std::uint32_t kVisibleCapacity = 131072;
    static constexpr std::uint32_t kHardwareCapacity = 32768;
    // The most clusters the first phase of the cull sets aside as hidden; past it they are
    // drawn.
    static constexpr std::uint32_t kAsideCapacity = 131072;
    // Of kVisibleCapacity, the places kept for the clusters the second phase takes: what
    // came into sight in the frame. Past them the rasterizer draws them.
    static constexpr std::uint32_t kSecondCapacity = 16384;
    static constexpr std::uint32_t kMaxPyramidLevels = 12;
    // The pages: how many bytes of them are read and sent to the GPU in a frame at most, how
    // many answers of the GPU a page none of them asks for is kept through, and the bits of a cluster's record on the
    // GPU that say its page, or the page of the clusters it replaces, is not there.
    static constexpr std::size_t kLoadBytes = 4u * 1024u * 1024u;
    static constexpr std::uint64_t kKeepAnswers = 2;
    static constexpr std::uint32_t kPageAway = 0x80000000u;
    static constexpr std::uint32_t kSourceAway = 0x40000000u;
    // The memory the pages' vertices and links have on the GPU, by default and at most (a
    // bound buffer holds 128 MB on WebGPU, and three quarters of it are the vertices').
    static constexpr std::size_t kDefaultMemory = 128u * 1024u * 1024u;
    static constexpr std::size_t kLeastMemory = 8u * 1024u * 1024u;
    static constexpr std::size_t kMostMemory = 160u * 1024u * 1024u;
    // The words before the first cluster of the visible list (virtual_types.glsl).
    static constexpr std::uint32_t kVisibleHeader = 8;
    // As virtual_types.glsl has them.
    static constexpr std::uint32_t kInstanceWords = 92;
    // The bits of a material's number in an instance's list: its texture cuts pixels out,
    // and it has two sides.
    static constexpr std::uint32_t kMaterialCuts = 0x80000000u;
    static constexpr std::uint32_t kMaterialTwoSided = 0x40000000u;
    // The tree of pages (virtual_types.glsl): the words of a mesh's header, of a span and of a
    // node, the most clusters a node has (a page with more takes several nodes), the most
    // nodes and clusters a span has, which is the work of one thread, and the most pages
    // between a page and the root; one further down hangs from the root.
    static constexpr std::uint32_t kTreeHeader = 4;
    static constexpr std::uint32_t kTreeSpanWords = 4;
    static constexpr std::uint32_t kTreeNodeWords = 8;
    static constexpr std::uint32_t kTreeNodeClusters = 64;
    static constexpr std::uint32_t kTreeSpanNodes = 64;
    static constexpr std::uint32_t kTreeSpanClusters = 512;
    static constexpr std::uint32_t kTreeDepth = 48;
    // The walk leaves a page out when its coarser form is seen this small or smaller; the
    // cull's own test is against 1.
    static constexpr float kWalkSlack = 0.999f;
    // The candidates' list (virtual_types.glsl): how many it holds, and the words before the
    // first, one for each part of a frame's walk. What a part lists past the list's room is
    // not left out: the walk culls it itself. And the most clusters the instances of a part
    // have between them: as many as a dispatch of the cull over every cluster took, so a
    // frame that fills the visible list leaves out the same instances' as that cull did. A
    // frame with more parts than there are words for is not walked: its cull takes every
    // cluster, as with no walk.
    static constexpr std::uint32_t kCandidateCapacity = 524288;
    static constexpr std::uint32_t kCandidatesHeader = 1024;
    static constexpr std::uint64_t kWalkPartClusters = 65535ull * 64ull;
    // How many frames back an instance's place is kept, for its motion vectors.
    static constexpr std::uint32_t kPastFrames = 4;

    ~VirtualGeometryPass();

    // The start of a frame's list.
    // side: the frame is another camera's and is not shown (VirtualGeometryTarget::side).
    void begin(bool side = false);
    // An instance: its clusters, where it is, a material for each of the mesh's (null draws
    // the untextured one the caller put there), and the error let go in pixels. key names
    // the instance from one frame to the next (its node object), so that one that moved has
    // motion vectors; null for one that has none.
    void add(
        const std::shared_ptr<const VirtualMeshData>& data,
        const Matrix4& world,
        const Material* const* materials,
        std::uint32_t materialCount,
        float pixelError,
        const void* key = nullptr,
        const VirtualInstanceEffects* effects = nullptr);
    bool empty() const { return m_frame.empty(); }
    // Queues the compute work and the draw. eye is the camera, in the world.
    void submit(RenderSystem& renderSystem, const VirtualGeometryTarget& target, const vector3& eye);
    // Gives the renderer its buffers back, before it goes.
    void releaseGpu();
    // How many bytes the pages' vertices and links may take on the GPU, between kLeastMemory
    // and kMostMemory. Another size lets go of every page: they come back as they are asked for.
    void setMemory(std::size_t bytes);
    std::size_t memory() const { return m_memory; }
    // The frame's other meshes hide clusters too, where the renderer can hand their depths
    // over (VirtualGeometryTarget::sceneDepth): the compute programs then run after those
    // meshes are drawn, and the pyramid of depths has them in it.
    void setMeshOcclusion(bool on) { m_meshOcclusion = on; }
    bool meshOcclusion() const { return m_meshOcclusion; }
    // How many floats a row of the buffer of scene depths has for a picture that wide: a
    // row is a multiple of 256 bytes, as a copy from a texture wants it on WebGPU.
    static std::uint32_t sceneDepthPitch(int width) { return (static_cast<std::uint32_t>(width > 0 ? width : 0) * 4u + 255u) / 256u * 64u; }
    // How many vertices and how many links of pages a memory of that many bytes holds:
    // three quarters of it for the vertices.
    MH_API static std::uint32_t pageVertexRoom(std::size_t memory);
    MH_API static std::uint32_t pageLinkRoom(std::size_t memory);
    // Lets go of every mesh and of its pages: a mesh drawn after this is taken as new, from
    // the data it comes with then. For when a mesh's file was written again.
    void forgetMeshes();
    const VirtualGeometryStats& stats() const { return m_stats; }

    // The words of one instance, for the tests: what submit writes for it.
    MH_API static void packInstance(
        std::uint32_t* words,
        const Matrix4& clip,
        const Matrix4& world,
        const vector3& eye,
        float pixelScale,
        float pixelError,
        float nearW,
        std::uint32_t clusterFirst,
        std::uint32_t clusterCount,
        std::uint32_t candidateFirst,
        std::uint32_t materialFirst);
    // The motion words of one instance, written after packInstance: whether it moved since
    // the history's frame and since the one shown last, and what took the mesh to the clip
    // space of each. A null matrix is an instance that did not move since then.
    MH_API static void packMotion(std::uint32_t* words, const Matrix4* historyClip, const Matrix4* shutterClip);
    // The effect words of one instance, written after packInstance. Returns its flags (word
    // 76 of virtual_types.glsl).
    MH_API static std::uint32_t packEffects(std::uint32_t* words, const VirtualInstanceEffects& effects);
    // The tree of a mesh's pages, from the mesh and how its pages hang together.
    MH_API static void buildPageTree(const VirtualMeshData& data, const VirtualPageLinks& links, VirtualPageTree& out);
    // What virtual_walk.comp does with a tree, for the tests: the clusters it hands over, as
    // numbers in the mesh, from an eye in the mesh's space (scale and nearest as
    // selectVirtualClusters takes them, for an error let go of 1). planes, when given, are
    // five planes in the mesh's space, as viewPlanes makes them. tests gets how many nodes
    // were tested.
    MH_API static void walkPageTree(
        const VirtualPageTree& tree,
        const vector3& eye,
        float scale,
        float nearest,
        const float (*planes)[4],
        std::vector<std::uint32_t>& clusters,
        std::uint32_t* tests = nullptr);
    // The spans of the next instance of a frame, put into the parts of its walk: open is the
    // part being filled, which takes spans until their clusters reach partClusters and then
    // goes into parts for a new one to start. A span is in one part; a part has one span at
    // least. After the last instance, open is the last part if it has any span.
    MH_API static void addWalkSpans(
        const VirtualPageTree& tree, std::uint32_t spans, std::uint64_t partClusters, VirtualWalkPart& open,
        std::vector<VirtualWalkPart>& parts);
    // The tree words of one instance, written after packInstance: where its mesh's tree is in
    // the tree's buffer, and how many spans of it are walked.
    MH_API static void packTree(std::uint32_t* words, std::uint32_t treeFirst, std::uint32_t spans);
    // The five planes of a view, for the tests: left, right, bottom, top and near, each a
    // unit normal and an offset, a point being in when the sum is not negative.
    MH_API static void viewPlanes(const Matrix4& viewProj, float planes[5][4]);
    // The pyramid of depths of a picture (virtual_pyramid.glsl): how many levels it has, the
    // first of half the picture's size and each of half the one before, and how many words
    // they take between them.
    MH_API static std::uint32_t pyramidLevels(int width, int height);
    MH_API static std::size_t pyramidWords(int width, int height, std::uint32_t levels);

private:
    struct PageState
    {
        // On the GPU, and where its vertices and its links are in their buffers.
        bool here = false;
        // It could not be read: not asked for again.
        bool broken = false;
        std::uint32_t vertexFirst = 0;
        std::uint32_t linkFirst = 0;
        // How many pages on the GPU have this one as a parent: it stays while there are any.
        std::uint32_t children = 0;
        // The last answer of the GPU that asked for it (m_answer then).
        std::uint64_t needed = 0;
    };
    struct MeshSlot
    {
        std::shared_ptr<const VirtualMeshData> data;
        std::uint32_t clusterFirst = 0;
        // Its first page among every mesh's, in the buffer of wanted pages.
        std::uint32_t pageFirst = 0;
        // Its clusters' records are in the buffer.
        bool placed = false;
        VirtualPageLinks links;
        // Its pages as a tree, and the first word of it in the tree's buffer.
        VirtualPageTree tree;
        std::uint32_t treeFirst = 0;
        std::vector<PageState> pages;
    };
    struct FrameInstance
    {
        std::uint32_t mesh = 0;
        Matrix4 world;
        float pixelError = 1.f;
        std::uint32_t materialFirst = 0;
        const void* key = nullptr;
        bool hasEffects = false;
        VirtualInstanceEffects effects;
    };
    // Where an instance was in the last frames: the world matrix it had in each, by the
    // frame's number.
    struct Past
    {
        Matrix4 world[kPastFrames];
        std::uint64_t frame[kPastFrames]{};
    };
    const Matrix4* worldAt(const Past& past, std::uint64_t frame) const;

    bool ensureGpu(GpuCompute& compute, const VirtualGeometryTarget& target);
    // Gives every mesh its place in the clusters' buffer and among the pages, writes the
    // records, and brings page 0 of the meshes that are new.
    void placeMeshes(GpuCompute& compute);
    // A cluster's record as the GPU has it: its offsets where its page is, and its page's bits.
    VirtualCluster gpuCluster(const MeshSlot& slot, std::uint32_t cluster) const;
    void writeClusters(GpuCompute& compute, const MeshSlot& slot, std::uint32_t first, std::uint32_t count);
    // A page and, before it, the parents it needs. False when it is not on the GPU after.
    bool bringPage(GpuCompute& compute, MeshSlot& slot, std::uint32_t page, int depth);
    bool loadPage(GpuCompute& compute, MeshSlot& slot, std::uint32_t page);
    void dropPage(GpuCompute& compute, MeshSlot& slot, std::uint32_t page);
    // Lets go of pages nothing needs until both buffers have a place of these sizes.
    bool makeRoom(GpuCompute& compute, std::uint32_t vertices, std::uint32_t links);
    // What the cull asked for some frames ago: which pages are in use, and which to bring.
    void readWanted(GpuCompute& compute);
    void forgetPages();

    std::vector<MeshSlot> m_meshes;
    std::unordered_map<const VirtualMeshData*, std::uint32_t> m_meshOf;
    bool m_meshesDirty = false;

    std::vector<FrameInstance> m_frame;
    // The materials of the frame's instances, a number for each of each instance's, and
    // each different material once with the number it was given.
    std::vector<std::uint32_t> m_frameMaterials;
    std::vector<VirtualGeometryMaterial> m_materials;
    std::unordered_map<const Material*, std::uint32_t> m_materialOf;
    std::vector<std::uint32_t> m_words;
    // Counted from 1 by begin. An instance not added for a while is forgotten.
    std::uint64_t m_frameNumber = 0;
    bool m_side = false;
    std::unordered_map<const void*, Past> m_past;
    GpuCompute* m_compute = nullptr;
    // clear, cull, raster, pyramid and walk. With no walk the cull takes every cluster.
    std::uint32_t m_programs[5]{};
    std::uint32_t m_vertices = 0;
    std::uint32_t m_clusters = 0;
    std::uint32_t m_links = 0;
    // How many records the clusters' buffer holds, and how many every mesh has.
    std::size_t m_clusterRoom = 0;
    std::size_t m_clusterCount = 0;
    // The trees of every mesh, one after another, and how many words the buffer holds.
    std::uint32_t m_tree = 0;
    std::size_t m_treeRoom = 0;
    // What the walk hands the cull, and the counts of it, a part's after another's, on their
    // way back from the GPU.
    std::uint32_t m_candidates = 0;
    std::uint32_t m_candidateTicket = 0;
    std::uint32_t m_candidateTicketParts = 0;
    std::vector<std::uint32_t> m_candidateRead;
    // The parts of the frame's walk.
    std::vector<VirtualWalkPart> m_walkParts;
    // The pages: their memory, the two buffers' free ranges, and the buffer the cull notes
    // the wanted ones in, a word for each page of each mesh.
    std::size_t m_memory = kDefaultMemory;
    VirtualRangePool m_vertexPool;
    VirtualRangePool m_linkPool;
    std::uint32_t m_wanted = 0;
    std::size_t m_wantedRoom = 0;
    std::size_t m_pageCount = 0;
    // How many answers came back so far, counted from 1.
    std::uint64_t m_answer = 1;
    std::uint32_t m_wantedTicket = 0;
    // The answer on its way is of meshes that were let go: it is read and not used.
    bool m_wantedStale = false;
    std::size_t m_wantedTicketPages = 0;
    std::vector<std::uint32_t> m_wantedRead;
    std::size_t m_loadedBytes = 0;
    // The pages that may go, oldest first, listed once a frame when room is first short.
    struct Spare
    {
        std::uint32_t mesh;
        std::uint32_t page;
        std::uint64_t needed;
    };
    std::vector<Spare> m_spare;
    std::size_t m_spareAt = 0;
    bool m_spareListed = false;
    VirtualPageData m_pageRead;
    std::vector<std::uint32_t> m_linkWords;
    std::vector<VirtualCluster> m_clusterWords;
    bool m_pageFailedLogged = false;
    std::uint32_t m_instances = 0;
    std::size_t m_instanceWords = 0;
    std::uint32_t m_visible = 0;
    std::uint32_t m_depth = 0;
    std::uint32_t m_ids = 0;
    // The pyramid of the depths the last frame's first phase drew, and what took the world
    // to that frame's clip space.
    std::uint32_t m_pyramid = 0;
    std::uint32_t m_pyramidLevels = 0;
    Matrix4 m_lastClip;
    // setMeshOcclusion's. The depths of the frame's other meshes, which the renderer fills,
    // and a buffer of one word that stands in the pyramid's program for it when there is none.
    bool m_meshOcclusion = false;
    std::uint32_t m_sceneDepth = 0;
    std::uint32_t m_noSceneDepth = 0;
    int m_width = 0;
    int m_height = 0;
    std::uint32_t m_countTicket = 0;
    bool m_failedLogged = false;
    VirtualGeometryStats m_stats;
};

} // namespace mh
