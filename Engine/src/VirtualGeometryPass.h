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
//   2. virtual_cull     the clusters each instance needs, into the visible list: those with
//                       small triangles in its first part, the others in its second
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
    // How many frames back an instance's place is kept, for its motion vectors.
    static constexpr std::uint32_t kPastFrames = 4;

    ~VirtualGeometryPass();

    // The start of a frame's list.
    void begin();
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
    std::unordered_map<const void*, Past> m_past;
    GpuCompute* m_compute = nullptr;
    std::uint32_t m_programs[4]{};
    std::uint32_t m_vertices = 0;
    std::uint32_t m_clusters = 0;
    std::uint32_t m_links = 0;
    // How many records the clusters' buffer holds, and how many every mesh has.
    std::size_t m_clusterRoom = 0;
    std::size_t m_clusterCount = 0;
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
    int m_width = 0;
    int m_height = 0;
    std::uint32_t m_countTicket = 0;
    bool m_failedLogged = false;
    VirtualGeometryStats m_stats;
};

} // namespace mh
