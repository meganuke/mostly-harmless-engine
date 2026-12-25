#include "MostlyHarmless/VirtualGeometry.h"

#include "MostlyHarmless/Log.h"
#include "MostlyHarmless/Material.h"
#include "VirtualGeometryPass.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <iterator>

namespace mh
{

namespace
{

// virtual_params.glsl, as std140 lays it out.
struct Params
{
    float planes[5][4];
    float view[4];
    std::int32_t counts[4];
    std::int32_t more[4];
    std::int32_t split[4];
    float last[16];
    std::int32_t occlusion[4];
    std::int32_t stream[4];
};
static_assert(sizeof(Params) == 240, "the parameters of the virtual geometry programs are 240 bytes");
static_assert(sizeof(Params) <= ComputeDispatch::kMaxParamBytes, "they fit a dispatch");

// The most groups a dispatch has along an axis on every backend.
constexpr std::uint32_t kMaxGroups = 65535;

std::uint32_t groupsFor(std::uint64_t count, std::uint32_t groupSize)
{
    return static_cast<std::uint32_t>(std::max<std::uint64_t>(1, (count + groupSize - 1) / groupSize));
}

std::uint32_t floatWord(float value)
{
    std::uint32_t word = 0;
    std::memcpy(&word, &value, sizeof(word));
    return word;
}

// How large an error is seen from an eye, as virtualSeen of virtual_types.glsl.
float seenFrom(const float sphere[4], float error, const vector3& eye, float scale, float nearest)
{
    if (error >= kVirtualNoParent)
    {
        return kVirtualNoParent;
    }
    const float dx = sphere[0] - eye.x;
    const float dy = sphere[1] - eye.y;
    const float dz = sphere[2] - eye.z;
    return error * scale / std::max(std::sqrt(dx * dx + dy * dy + dz * dz) - sphere[3], nearest);
}

// A node and a span of a tree of pages, as virtual_types.glsl has them.
struct TreeNode
{
    float sphere[4];
    float error;
    std::uint32_t clusterFirst;
    std::uint32_t clusterCount;
    std::uint32_t skip;
};
static_assert(sizeof(TreeNode) == VirtualGeometryPass::kTreeNodeWords * sizeof(std::uint32_t), "a node of the tree is eight words");

struct TreeSpan
{
    std::uint32_t nodeFirst;
    std::uint32_t nodeCount;
    std::uint32_t aboveFirst;
    std::uint32_t aboveCount;
};
static_assert(sizeof(TreeSpan) == VirtualGeometryPass::kTreeSpanWords * sizeof(std::uint32_t), "a span of the tree is four words");

} // namespace

VirtualGeometry::VirtualGeometry() : NodeObject(NodeObjectKind::VirtualGeometry), m_wholeObject(std::make_unique<GameObject>()) {}

VirtualGeometry::~VirtualGeometry() = default;

void VirtualGeometry::setMeshId(std::string id)
{
    if (id != m_meshId)
    {
        m_meshId = std::move(id);
        // Another mesh has other clusters: the scene reads them when it is next drawn.
        m_data.reset();
        m_dataMissing = false;
    }
}

void VirtualGeometry::setPixelError(float pixels)
{
    m_pixelError = std::clamp(pixels, 0.25f, 64.f);
}

void VirtualGeometry::setData(std::shared_ptr<const VirtualMeshData> data)
{
    m_data = std::move(data);
    m_dataMissing = false;
}

VirtualGeometryPass::~VirtualGeometryPass() = default;

float virtualGeometryNearW(const Matrix4& viewProj, float nearDepth)
{
    // With no perspective a point's w does not depend on where it is.
    const float* m = viewProj.m;
    if (m[3] * m[3] + m[7] * m[7] + m[11] * m[11] < 1.0e-12f)
    {
        return 0.f;
    }
    // The point of the near side at the middle of the view, brought back to the world, comes
    // with one over its w: clip space is the world's point times w.
    const Matrix4 back = viewProj.inverse();
    const float inverseW = back.m[11] * nearDepth + back.m[15];
    return std::fabs(inverseW) > 1.0e-12f ? std::fabs(1.f / inverseW) : 0.f;
}

void VirtualGeometryPass::begin(bool side)
{
    // A frame another camera draws and nobody sees is not one of the frames motion is
    // measured between: it is not counted, and it keeps no place for the next to start from.
    m_side = side;
    if (!side)
    {
        ++m_frameNumber;
    }
    if (!side && m_frameNumber % 256 == 0)
    {
        // Whoever was not drawn in the last frames kept has no motion to speak of.
        for (auto it = m_past.begin(); it != m_past.end();)
        {
            std::uint64_t newest = 0;
            for (const std::uint64_t frame : it->second.frame)
            {
                newest = std::max(newest, frame);
            }
            it = newest + kPastFrames < m_frameNumber ? m_past.erase(it) : std::next(it);
        }
        // A mesh that nothing but this list holds was let go by whoever drew it (clusters
        // that code made, and replaced). The list is let go of, and what is drawn is taken
        // again as new: its pages come back as they are asked for.
        bool orphan = false;
        for (const MeshSlot& slot : m_meshes)
        {
            orphan = orphan || slot.data.use_count() == 1;
        }
        if (orphan)
        {
            forgetMeshes();
        }
    }
    m_frame.clear();
    m_frameMaterials.clear();
    m_materials.clear();
    m_materialOf.clear();
}

void VirtualGeometryPass::add(
    const std::shared_ptr<const VirtualMeshData>& data,
    const Matrix4& world,
    const Material* const* materials,
    std::uint32_t materialCount,
    float pixelError,
    const void* key,
    const VirtualInstanceEffects* effects)
{
    if (!data || data->clusters.empty() || data->materials.empty() || data->pages.empty())
    {
        return;
    }
    const auto known = m_meshOf.find(data.get());
    std::uint32_t mesh = 0;
    if (known != m_meshOf.end())
    {
        mesh = known->second;
    }
    else
    {
        mesh = static_cast<std::uint32_t>(m_meshes.size());
        MeshSlot slot;
        slot.data = data;
        linkVirtualPages(*data, slot.links);
        buildPageTree(*data, slot.links, slot.tree);
        slot.pages.resize(data->pages.size());
        m_meshes.push_back(std::move(slot));
        m_meshOf.emplace(data.get(), mesh);
        m_meshesDirty = true;
    }
    FrameInstance instance;
    instance.mesh = mesh;
    instance.world = world;
    instance.pixelError = pixelError;
    instance.key = key;
    if (effects)
    {
        instance.hasEffects = true;
        instance.effects = *effects;
    }
    instance.materialFirst = static_cast<std::uint32_t>(m_frameMaterials.size());
    for (std::size_t slot = 0; slot < data->materials.size(); ++slot)
    {
        const Material* material = slot < materialCount ? materials[slot] : (materialCount > 0 ? materials[0] : nullptr);
        const auto found = m_materialOf.find(material);
        std::uint32_t id = 0;
        if (found != m_materialOf.end())
        {
            id = found->second;
        }
        else
        {
            id = static_cast<std::uint32_t>(m_materials.size());
            m_materials.push_back(
                {material, id, material ? material->shader().c_str() : nullptr, material && material->cutout(),
                 material && material->doubleSided()});
            m_materialOf.emplace(material, id);
        }
        // A texture that cuts pixels out is read by the rasterizer's shader only. A material
        // with two sides has its triangles drawn whichever way they face.
        m_frameMaterials.push_back(
            id | (material && material->cutout() ? kMaterialCuts : 0u) | (material && material->doubleSided() ? kMaterialTwoSided : 0u));
    }
    m_frame.push_back(instance);
}

void VirtualGeometryPass::packInstance(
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
    std::uint32_t materialFirst)
{
    std::memset(words, 0, kInstanceWords * sizeof(std::uint32_t));
    std::memcpy(words, clip.m, 16 * sizeof(float));
    std::memcpy(words + 16, world.m, 16 * sizeof(float));
    // The eye in the mesh's own space, where its errors and spheres are.
    const Matrix4 back = world.inverse();
    const float local[3] = {
        back.m[0] * eye.x + back.m[4] * eye.y + back.m[8] * eye.z + back.m[12],
        back.m[1] * eye.x + back.m[5] * eye.y + back.m[9] * eye.z + back.m[13],
        back.m[2] * eye.x + back.m[6] * eye.y + back.m[10] * eye.z + back.m[14]};
    float scale = 0.f;
    for (int column = 0; column < 3; ++column)
    {
        const float* c = &world.m[column * 4];
        scale = std::max(scale, std::sqrt(c[0] * c[0] + c[1] * c[1] + c[2] * c[2]));
    }
    scale = std::max(scale, 1.0e-12f);
    words[32] = floatWord(local[0]);
    words[33] = floatWord(local[1]);
    words[34] = floatWord(local[2]);
    // An error over a distance, both in the mesh's units, is the same seen at any scale.
    words[35] = floatWord(pixelScale / std::max(pixelError, 1.0e-3f));
    words[36] = floatWord(std::max(nearW, 1.0e-4f) / scale);
    words[37] = floatWord(scale);
    words[38] = clusterFirst;
    words[39] = clusterCount;
    words[40] = candidateFirst;
    words[41] = materialFirst;
    words[42] = floatWord(pixelScale);
}

void VirtualGeometryPass::packMotion(std::uint32_t* words, const Matrix4* historyClip, const Matrix4* shutterClip)
{
    words[43] = (historyClip ? 1u : 0u) | (shutterClip ? 2u : 0u);
    if (historyClip)
    {
        std::memcpy(words + 44, historyClip->m, 16 * sizeof(float));
    }
    if (shutterClip)
    {
        std::memcpy(words + 60, shutterClip->m, 16 * sizeof(float));
    }
}

std::uint32_t VirtualGeometryPass::packEffects(std::uint32_t* words, const VirtualInstanceEffects& effects)
{
    const auto lit = [](const vector3& colour) { return colour.x > 0.f || colour.y > 0.f || colour.z > 0.f; };
    const bool dissolving = effects.dissolve > 0.f && effects.dissolve < 1.f;
    const bool highlighted = effects.highlight > 0.f && lit(effects.highlightColor);
    // The styles with an edge, as a mesh's (MeshDrawPlan.cpp): Edge, Sweep and Noise.
    const bool edged = dissolving && lit(effects.dissolveEdge) &&
                       ((effects.dissolveStyle >= 0.5f && effects.dissolveStyle < 1.5f) || effects.dissolveStyle >= 2.5f);
    std::uint32_t flags = 0;
    flags |= dissolving || highlighted || effects.outline ? 1u : 0u;
    flags |= highlighted ? 2u : 0u;
    flags |= effects.outline ? 4u : 0u;
    flags |= edged ? 8u : 0u;
    words[76] = flags;
    words[77] = floatWord(dissolving ? effects.dissolve : 0.f);
    words[78] = floatWord(effects.dissolveStyle);
    words[79] = floatWord(effects.sweepMinY);
    words[80] = floatWord(effects.sweepHeight);
    words[81] = floatWord(effects.dissolveEdge.x);
    words[82] = floatWord(effects.dissolveEdge.y);
    words[83] = floatWord(effects.dissolveEdge.z);
    words[84] = floatWord(effects.highlightColor.x * effects.highlight);
    words[85] = floatWord(effects.highlightColor.y * effects.highlight);
    words[86] = floatWord(effects.highlightColor.z * effects.highlight);
    words[87] = floatWord(effects.outlineColor.x);
    words[88] = floatWord(effects.outlineColor.y);
    words[89] = floatWord(effects.outlineColor.z);
    return flags;
}

const Matrix4* VirtualGeometryPass::worldAt(const Past& past, std::uint64_t frame) const
{
    const std::size_t slot = static_cast<std::size_t>(frame % kPastFrames);
    return frame != 0 && past.frame[slot] == frame ? &past.world[slot] : nullptr;
}

std::uint32_t VirtualGeometryPass::pyramidLevels(int width, int height)
{
    // Down to a level a cluster that covers much of the picture finds in a few texels.
    std::uint32_t levels = 0;
    for (int side = 2; levels < kMaxPyramidLevels; side *= 2)
    {
        ++levels;
        if ((std::max(width, height) + side - 1) / side <= 16)
        {
            break;
        }
    }
    return levels;
}

std::size_t VirtualGeometryPass::pyramidWords(int width, int height, std::uint32_t levels)
{
    std::size_t words = 0;
    int side = 2;
    for (std::uint32_t level = 0; level < levels; ++level, side *= 2)
    {
        words += static_cast<std::size_t>(std::max((width + side - 1) / side, 1)) * static_cast<std::size_t>(std::max((height + side - 1) / side, 1));
    }
    return words;
}

void VirtualGeometryPass::viewPlanes(const Matrix4& viewProj, float planes[5][4])
{
    // A row of the matrix is what a point's clip x, y or w is made of. Inside the view
    // -w <= x <= w and -w <= y <= w, and in front of the eye 0 <= w.
    const auto row = [&viewProj](int index, float out[4]) {
        out[0] = viewProj.m[index];
        out[1] = viewProj.m[4 + index];
        out[2] = viewProj.m[8 + index];
        out[3] = viewProj.m[12 + index];
    };
    float x[4];
    float y[4];
    float w[4];
    row(0, x);
    row(1, y);
    row(3, w);
    for (int i = 0; i < 4; ++i)
    {
        planes[0][i] = w[i] + x[i];
        planes[1][i] = w[i] - x[i];
        planes[2][i] = w[i] + y[i];
        planes[3][i] = w[i] - y[i];
        planes[4][i] = w[i];
    }
    for (int plane = 0; plane < 5; ++plane)
    {
        const float length =
            std::sqrt(planes[plane][0] * planes[plane][0] + planes[plane][1] * planes[plane][1] + planes[plane][2] * planes[plane][2]);
        if (length > 1.0e-20f)
        {
            for (int i = 0; i < 4; ++i)
            {
                planes[plane][i] /= length;
            }
        }
    }
}

void VirtualGeometryPass::buildPageTree(const VirtualMeshData& data, const VirtualPageLinks& links, VirtualPageTree& out)
{
    out = {};
    const std::uint32_t pageCount = static_cast<std::uint32_t>(std::min<std::size_t>(data.pages.size(), 0x0FFFFFFFu));
    if (pageCount == 0)
    {
        return;
    }
    const std::size_t clusterCount = data.clusters.size();
    // A page's clusters, kept within the mesh's.
    const auto clustersOf = [&](std::uint32_t page, std::uint32_t& first) {
        const VirtualPage& record = data.pages[page];
        first = record.clusterFirst;
        return record.clusterFirst < clusterCount
                   ? static_cast<std::uint32_t>(std::min<std::size_t>(record.clusterCount, clusterCount - record.clusterFirst))
                   : 0u;
    };

    // What each page is tested with: the sphere and the error its clusters share, those of the
    // coarser form that replaces them. Page 0 has none, and a page whose clusters do not share
    // them is not one a cook made: both always pass.
    struct Test
    {
        float sphere[4];
        float error;
    };
    std::vector<Test> tests(pageCount, Test{{0.f, 0.f, 0.f, -1.f}, kVirtualNoParent});
    for (std::uint32_t p = 1; p < pageCount; ++p)
    {
        std::uint32_t first = 0;
        const std::uint32_t count = clustersOf(p, first);
        if (count == 0)
        {
            continue;
        }
        const VirtualCluster& lead = data.clusters[first];
        bool shared = lead.parentError < kVirtualNoParent && lead.parentBounds[3] >= 0.f;
        for (std::uint32_t c = 1; shared && c < count; ++c)
        {
            const VirtualCluster& cluster = data.clusters[first + c];
            shared = cluster.parentError == lead.parentError &&
                     std::memcmp(cluster.parentBounds, lead.parentBounds, sizeof(lead.parentBounds)) == 0;
        }
        if (shared)
        {
            std::memcpy(tests[p].sphere, lead.parentBounds, sizeof(lead.parentBounds));
            tests[p].error = lead.parentError;
        }
    }
    const auto always = [&tests](std::uint32_t page) { return tests[page].error >= kVirtualNoParent; };
    // Whether a page that fails its test says the other fails too: its error is no smaller
    // and its sphere holds the other's, so it is never seen smaller.
    const auto holds = [&tests](std::uint32_t outer, std::uint32_t inner) {
        const Test& a = tests[outer];
        const Test& b = tests[inner];
        const float dx = a.sphere[0] - b.sphere[0];
        const float dy = a.sphere[1] - b.sphere[1];
        const float dz = a.sphere[2] - b.sphere[2];
        return a.error >= b.error && std::sqrt(dx * dx + dy * dy + dz * dz) + b.sphere[3] <= a.sphere[3];
    };

    // Each page hangs from one of its parents that holds it, the one with the least error (the
    // first to fail as the eye moves away), or from the root.
    std::vector<std::uint32_t> above(pageCount, 0u);
    if (links.parentFirst.size() == static_cast<std::size_t>(pageCount) + 1)
    {
        for (std::uint32_t p = 1; p < pageCount; ++p)
        {
            if (always(p))
            {
                continue;
            }
            float least = kVirtualNoParent;
            for (std::uint32_t i = links.parentFirst[p]; i < links.parentFirst[p + 1] && i < links.parents.size(); ++i)
            {
                const std::uint32_t parent = links.parents[i];
                if (parent == 0 || parent >= pageCount || parent == p || always(parent) || !holds(parent, p))
                {
                    continue;
                }
                if (tests[parent].error < least)
                {
                    least = tests[parent].error;
                    above[p] = parent;
                }
            }
        }
    }
    std::vector<std::uint32_t> childFirst(static_cast<std::size_t>(pageCount) + 1, 0u);
    for (std::uint32_t p = 1; p < pageCount; ++p)
    {
        ++childFirst[above[p] + 1];
    }
    for (std::uint32_t p = 0; p < pageCount; ++p)
    {
        childFirst[p + 1] += childFirst[p];
    }
    std::vector<std::uint32_t> children(pageCount - 1);
    {
        std::vector<std::uint32_t> next(childFirst.begin(), childFirst.end() - 1);
        for (std::uint32_t p = 1; p < pageCount; ++p)
        {
            children[next[above[p]]++] = p;
        }
    }

    // The order of a walk from the root that goes down before it goes across.
    std::vector<std::uint32_t> order;
    order.reserve(pageCount);
    std::vector<std::uint32_t> depthOf(pageCount, 0u);
    std::vector<unsigned char> met(pageCount, 0);
    std::vector<std::uint32_t> stack;
    std::vector<std::uint32_t> late;
    const auto descend = [&](std::uint32_t from) {
        stack.push_back(from);
        while (!stack.empty())
        {
            const std::uint32_t page = stack.back();
            stack.pop_back();
            if (met[page])
            {
                continue;
            }
            met[page] = 1;
            order.push_back(page);
            for (std::uint32_t i = childFirst[page + 1]; i-- > childFirst[page];)
            {
                const std::uint32_t child = children[i];
                if (met[child])
                {
                    continue;
                }
                if (depthOf[page] >= kTreeDepth)
                {
                    late.push_back(child);
                    continue;
                }
                depthOf[child] = depthOf[page] + 1;
                stack.push_back(child);
            }
        }
    };
    descend(0);
    // From the root as well: a page too far down, and one the walk did not reach, which is a
    // page of a ring of pages that hang from each other (never a cook's).
    const auto fromRoot = [&](std::uint32_t page) {
        if (!met[page])
        {
            above[page] = 0;
            depthOf[page] = 1;
            descend(page);
        }
    };
    std::size_t lateAt = 0;
    for (std::uint32_t p = 1; p <= pageCount; ++p)
    {
        for (; lateAt < late.size(); ++lateAt)
        {
            fromRoot(late[lateAt]);
        }
        if (p < pageCount)
        {
            fromRoot(p);
        }
    }

    // A page takes a node for every kTreeNodeClusters of its clusters, in a row, and what hangs
    // from it comes after them.
    std::vector<std::uint32_t> slices(pageCount, 1u);
    std::vector<std::uint32_t> under(pageCount, 1u);
    std::vector<std::uint32_t> nodeOf(pageCount, 0u);
    std::uint32_t nodeCount = 0;
    for (const std::uint32_t page : order)
    {
        std::uint32_t first = 0;
        const std::uint32_t count = clustersOf(page, first);
        slices[page] = std::max(1u, (count + kTreeNodeClusters - 1) / kTreeNodeClusters);
        under[page] = slices[page];
        nodeOf[page] = nodeCount;
        nodeCount += slices[page];
        out.depth = std::max(out.depth, depthOf[page]);
    }
    for (std::size_t i = order.size(); i-- > 1;)
    {
        under[above[order[i]]] += under[order[i]];
    }
    std::vector<TreeNode> nodes;
    nodes.reserve(nodeCount);
    std::vector<std::uint32_t> pageOfNode;
    pageOfNode.reserve(nodeCount);
    for (const std::uint32_t page : order)
    {
        std::uint32_t first = 0;
        const std::uint32_t count = clustersOf(page, first);
        for (std::uint32_t slice = 0; slice < slices[page]; ++slice)
        {
            TreeNode node;
            std::memcpy(node.sphere, tests[page].sphere, sizeof(node.sphere));
            node.error = tests[page].error;
            node.clusterFirst = first + slice * kTreeNodeClusters;
            node.clusterCount = count > slice * kTreeNodeClusters ? std::min(kTreeNodeClusters, count - slice * kTreeNodeClusters) : 0u;
            node.skip = under[page] - slice;
            nodes.push_back(node);
            pageOfNode.push_back(page);
        }
    }

    // The spans, each with the nodes its first node hangs from, the highest first.
    std::vector<TreeSpan> spans;
    std::vector<std::uint32_t> lists;
    std::vector<std::uint32_t> chain;
    for (std::uint32_t n = 0; n < nodeCount;)
    {
        TreeSpan span{n, 0u, static_cast<std::uint32_t>(lists.size()), 0u};
        std::uint32_t clusters = 0;
        while (n < nodeCount && span.nodeCount < kTreeSpanNodes &&
               (span.nodeCount == 0 || clusters + nodes[n].clusterCount <= kTreeSpanClusters))
        {
            clusters += nodes[n].clusterCount;
            ++span.nodeCount;
            ++n;
        }
        chain.clear();
        for (std::uint32_t page = above[pageOfNode[span.nodeFirst]]; page != 0 && chain.size() <= kTreeDepth; page = above[page])
        {
            chain.push_back(nodeOf[page]);
        }
        span.aboveCount = static_cast<std::uint32_t>(chain.size());
        lists.insert(lists.end(), chain.rbegin(), chain.rend());
        spans.push_back(span);
        if (out.spanClusters.empty())
        {
            out.spanClusters.push_back(0u);
        }
        out.spanClusters.push_back(out.spanClusters.back() + clusters);
    }

    out.spans = static_cast<std::uint32_t>(spans.size());
    out.nodes = nodeCount;
    const std::size_t nodesAt = kTreeHeader + spans.size() * kTreeSpanWords;
    const std::size_t listsAt = nodesAt + static_cast<std::size_t>(nodeCount) * kTreeNodeWords;
    out.words.assign(listsAt + lists.size(), 0u);
    out.words[0] = static_cast<std::uint32_t>(nodesAt);
    out.words[1] = static_cast<std::uint32_t>(listsAt);
    out.words[2] = out.spans;
    out.words[3] = out.nodes;
    std::memcpy(&out.words[kTreeHeader], spans.data(), spans.size() * sizeof(TreeSpan));
    std::memcpy(&out.words[nodesAt], nodes.data(), nodes.size() * sizeof(TreeNode));
    if (!lists.empty())
    {
        std::memcpy(&out.words[listsAt], lists.data(), lists.size() * sizeof(std::uint32_t));
    }
}

void VirtualGeometryPass::walkPageTree(
    const VirtualPageTree& tree,
    const vector3& eye,
    float scale,
    float nearest,
    const float (*planes)[4],
    std::vector<std::uint32_t>& clusters,
    std::uint32_t* tests)
{
    clusters.clear();
    std::uint32_t tested = 0;
    if (tree.words.size() >= kTreeHeader)
    {
        const std::uint32_t* words = tree.words.data();
        const std::uint32_t nodes = words[0];
        const std::uint32_t lists = words[1];
        const auto nodeAt = [&](std::uint32_t node) {
            TreeNode record;
            std::memcpy(&record, &words[nodes + node * kTreeNodeWords], sizeof(record));
            return record;
        };
        const auto passes = [&](const TreeNode& node) {
            ++tested;
            if (seenFrom(node.sphere, node.error, eye, scale, nearest) <= kWalkSlack)
            {
                return false;
            }
            if (node.sphere[3] < 0.f || !planes)
            {
                return true;
            }
            for (int plane = 0; plane < 5; ++plane)
            {
                if (planes[plane][0] * node.sphere[0] + planes[plane][1] * node.sphere[1] + planes[plane][2] * node.sphere[2] +
                        planes[plane][3] <
                    -node.sphere[3])
                {
                    return false;
                }
            }
            return true;
        };
        for (std::uint32_t s = 0; s < tree.spans; ++s)
        {
            TreeSpan span;
            std::memcpy(&span, &words[kTreeHeader + s * kTreeSpanWords], sizeof(span));
            std::uint32_t node = span.nodeFirst;
            const std::uint32_t end = span.nodeFirst + span.nodeCount;
            for (std::uint32_t i = 0; i < span.aboveCount; ++i)
            {
                const std::uint32_t over = words[lists + span.aboveFirst + i];
                const TreeNode record = nodeAt(over);
                if (!passes(record))
                {
                    node = std::max(node, over + record.skip);
                    break;
                }
            }
            while (node < end)
            {
                const TreeNode record = nodeAt(node);
                if (!passes(record))
                {
                    node += std::max(record.skip, 1u);
                    continue;
                }
                for (std::uint32_t c = 0; c < record.clusterCount; ++c)
                {
                    clusters.push_back(record.clusterFirst + c);
                }
                ++node;
            }
        }
    }
    if (tests)
    {
        *tests = tested;
    }
}

void VirtualGeometryPass::addWalkSpans(
    const VirtualPageTree& tree, std::uint32_t spans, std::uint64_t partClusters, VirtualWalkPart& open, std::vector<VirtualWalkPart>& parts)
{
    if (tree.spanClusters.size() != static_cast<std::size_t>(tree.spans) + 1)
    {
        return;
    }
    spans = std::min(spans, tree.spans);
    for (std::uint32_t done = 0; done < spans;)
    {
        // The spans from here that the part still has room for: one at least in a part that
        // has none yet.
        const std::uint64_t room = partClusters > open.clusters ? partClusters - open.clusters : 0u;
        const auto first = tree.spanClusters.begin() + done;
        const auto last = tree.spanClusters.begin() + spans;
        std::uint32_t taken = static_cast<std::uint32_t>(std::upper_bound(first, last + 1, *first + room) - first - 1);
        if (taken == 0 && open.spanCount == 0)
        {
            taken = 1;
        }
        open.clusters += tree.spanClusters[done + taken] - tree.spanClusters[done];
        open.spanCount += taken;
        done += taken;
        if (done < spans)
        {
            parts.push_back(open);
            open = VirtualWalkPart{open.spanFirst + open.spanCount, 0u, 0u};
        }
    }
}

void VirtualGeometryPass::packTree(std::uint32_t* words, std::uint32_t treeFirst, std::uint32_t spans)
{
    words[90] = treeFirst;
    words[91] = spans;
}

VirtualCluster VirtualGeometryPass::gpuCluster(const MeshSlot& slot, std::uint32_t index) const
{
    const VirtualMeshData& data = *slot.data;
    VirtualCluster cluster = data.clusters[index];
    const std::uint32_t page = slot.links.pageOf[index];
    const VirtualPage& record = data.pages[page];
    const PageState& state = slot.pages[page];
    std::uint32_t word = (slot.pageFirst + page) & 0x0FFFFFFFu;
    if (state.here)
    {
        // A page's links are its clusters' vertices, then its triangles.
        cluster.vertexOffset = state.linkFirst + (cluster.vertexOffset - record.clusterVertexFirst);
        cluster.triangleOffset = state.linkFirst + record.clusterVertexCount + (cluster.triangleOffset - record.triangleFirst);
    }
    else
    {
        cluster.vertexOffset = 0;
        cluster.triangleOffset = 0;
        word |= kPageAway;
    }
    const std::uint32_t source = data.clusterSource[index];
    if (source != kVirtualNoPage && !slot.pages[source].here)
    {
        word |= kSourceAway;
    }
    cluster.level = word;
    return cluster;
}

void VirtualGeometryPass::writeClusters(GpuCompute& compute, const MeshSlot& slot, std::uint32_t first, std::uint32_t count)
{
    if (!m_clusters || !slot.placed || count == 0)
    {
        return;
    }
    m_clusterWords.resize(count);
    for (std::uint32_t i = 0; i < count; ++i)
    {
        m_clusterWords[i] = gpuCluster(slot, first + i);
    }
    compute.writeBuffer(
        m_clusters, (static_cast<std::size_t>(slot.clusterFirst) + first) * sizeof(VirtualCluster), m_clusterWords.data(),
        static_cast<std::size_t>(count) * sizeof(VirtualCluster));
}

bool VirtualGeometryPass::loadPage(GpuCompute& compute, MeshSlot& slot, std::uint32_t page)
{
    const VirtualMeshData& data = *slot.data;
    const VirtualPage& record = data.pages[page];
    PageState& state = slot.pages[page];
    const std::uint32_t linkCount = record.clusterVertexCount + record.triangleCount;
    const std::uint32_t vertexFirst = m_vertexPool.take(record.vertexCount);
    if (vertexFirst == VirtualRangePool::kNone)
    {
        return false;
    }
    const std::uint32_t linkFirst = m_linkPool.take(linkCount);
    if (linkFirst == VirtualRangePool::kNone)
    {
        m_vertexPool.give(vertexFirst, record.vertexCount);
        return false;
    }
    if (!readVirtualPage(data, page, m_pageRead))
    {
        m_vertexPool.give(vertexFirst, record.vertexCount);
        m_linkPool.give(linkFirst, linkCount);
        state.broken = true;
        if (!m_pageFailedLogged)
        {
            m_pageFailedLogged = true;
            logError("Virtual geometry: a page of a mesh could not be read; that part of it stays coarse");
        }
        return false;
    }
    compute.writeBuffer(
        m_vertices, static_cast<std::size_t>(vertexFirst) * sizeof(VirtualVertex), m_pageRead.vertices.data(),
        m_pageRead.vertices.size() * sizeof(VirtualVertex));
    // The places its clusters name are the page's own: moved to where the page's vertices are.
    m_linkWords.clear();
    m_linkWords.reserve(linkCount);
    for (const std::uint32_t place : m_pageRead.clusterVertices)
    {
        m_linkWords.push_back(vertexFirst + place);
    }
    m_linkWords.insert(m_linkWords.end(), m_pageRead.triangles.begin(), m_pageRead.triangles.end());
    compute.writeBuffer(m_links, static_cast<std::size_t>(linkFirst) * sizeof(std::uint32_t), m_linkWords.data(), m_linkWords.size() * sizeof(std::uint32_t));

    state.here = true;
    state.vertexFirst = vertexFirst;
    state.linkFirst = linkFirst;
    for (std::uint32_t p = slot.links.parentFirst[page]; p < slot.links.parentFirst[page + 1]; ++p)
    {
        ++slot.pages[slot.links.parents[p]].children;
    }
    // Its clusters can be drawn, and those that stood in for them no longer do.
    writeClusters(compute, slot, record.clusterFirst, record.clusterCount);
    for (std::uint32_t r = slot.links.replacingFirst[page]; r < slot.links.replacingFirst[page + 1]; ++r)
    {
        writeClusters(compute, slot, slot.links.replacing[r], 1);
    }
    const std::size_t bytes = static_cast<std::size_t>(record.vertexCount) * sizeof(VirtualVertex) + static_cast<std::size_t>(linkCount) * sizeof(std::uint32_t);
    m_loadedBytes += bytes;
    m_stats.pagesHere += 1;
    m_stats.pageBytes += bytes;
    m_stats.pagesLoaded += 1;
    return true;
}

void VirtualGeometryPass::dropPage(GpuCompute& compute, MeshSlot& slot, std::uint32_t page)
{
    const VirtualPage& record = slot.data->pages[page];
    PageState& state = slot.pages[page];
    if (!state.here)
    {
        return;
    }
    const std::uint32_t linkCount = record.clusterVertexCount + record.triangleCount;
    m_vertexPool.give(state.vertexFirst, record.vertexCount);
    m_linkPool.give(state.linkFirst, linkCount);
    state.here = false;
    for (std::uint32_t p = slot.links.parentFirst[page]; p < slot.links.parentFirst[page + 1]; ++p)
    {
        PageState& parent = slot.pages[slot.links.parents[p]];
        parent.children = parent.children > 0 ? parent.children - 1 : 0;
    }
    writeClusters(compute, slot, record.clusterFirst, record.clusterCount);
    for (std::uint32_t r = slot.links.replacingFirst[page]; r < slot.links.replacingFirst[page + 1]; ++r)
    {
        writeClusters(compute, slot, slot.links.replacing[r], 1);
    }
    const std::size_t bytes = static_cast<std::size_t>(record.vertexCount) * sizeof(VirtualVertex) + static_cast<std::size_t>(linkCount) * sizeof(std::uint32_t);
    m_stats.pagesHere -= m_stats.pagesHere > 0 ? 1 : 0;
    m_stats.pageBytes -= std::min<std::uint64_t>(m_stats.pageBytes, bytes);
    m_stats.pagesDropped += 1;
}

bool VirtualGeometryPass::makeRoom(GpuCompute& compute, std::uint32_t vertices, std::uint32_t links)
{
    if (!m_spareListed)
    {
        // Every page that may go: not page 0, needed by no page that is here, and not asked
        // for by the GPU's last answers. The oldest go first.
        m_spareListed = true;
        m_spare.clear();
        m_spareAt = 0;
        for (std::size_t m = 0; m < m_meshes.size(); ++m)
        {
            const MeshSlot& slot = m_meshes[m];
            for (std::size_t p = 1; p < slot.pages.size(); ++p)
            {
                const PageState& state = slot.pages[p];
                if (state.here && state.children == 0 && state.needed + kKeepAnswers <= m_answer)
                {
                    m_spare.push_back({static_cast<std::uint32_t>(m), static_cast<std::uint32_t>(p), state.needed});
                }
            }
        }
        std::sort(m_spare.begin(), m_spare.end(), [](const Spare& a, const Spare& b) { return a.needed < b.needed; });
    }
    while (!(m_vertexPool.fits(vertices) && m_linkPool.fits(links)))
    {
        if (m_spareAt >= m_spare.size())
        {
            return false;
        }
        const Spare& spare = m_spare[m_spareAt++];
        MeshSlot& slot = m_meshes[spare.mesh];
        // Since it was listed it may have been asked for, or a page under it brought.
        const PageState& state = slot.pages[spare.page];
        if (state.here && state.children == 0 && state.needed + kKeepAnswers <= m_answer)
        {
            dropPage(compute, slot, spare.page);
        }
    }
    return true;
}

bool VirtualGeometryPass::bringPage(GpuCompute& compute, MeshSlot& slot, std::uint32_t page, int depth)
{
    PageState& state = slot.pages[page];
    // Asked for now, so making room for what hangs from it does not take it.
    state.needed = m_answer;
    if (state.here)
    {
        return true;
    }
    if (state.broken || depth > 64)
    {
        return false;
    }
    for (std::uint32_t p = slot.links.parentFirst[page]; p < slot.links.parentFirst[page + 1]; ++p)
    {
        if (!bringPage(compute, slot, slot.links.parents[p], depth + 1))
        {
            return false;
        }
    }
    // Page 0 is the mesh itself: it comes whatever the frame has read already.
    if (page != 0 && m_loadedBytes >= kLoadBytes)
    {
        return false;
    }
    if (loadPage(compute, slot, page))
    {
        return true;
    }
    const VirtualPage& record = slot.data->pages[page];
    return !state.broken && makeRoom(compute, record.vertexCount, record.clusterVertexCount + record.triangleCount) &&
           loadPage(compute, slot, page);
}

void VirtualGeometryPass::readWanted(GpuCompute& compute)
{
    if (m_wantedTicket == 0)
    {
        return;
    }
    m_wantedRead.assign(m_wantedTicketPages, 0u);
    if (m_wantedRead.empty() || !compute.takeReadback(m_wantedTicket, m_wantedRead.data(), m_wantedRead.size() * sizeof(std::uint32_t)))
    {
        return;
    }
    m_wantedTicket = 0;
    if (m_wantedStale)
    {
        m_wantedStale = false;
        return;
    }
    ++m_answer;
    // The coarser pages first (they were made last): what is seen gets finer step by step
    // when a frame cannot read everything.
    for (MeshSlot& slot : m_meshes)
    {
        if (!slot.placed)
        {
            continue;
        }
        for (std::size_t p = slot.pages.size(); p-- > 0;)
        {
            const std::size_t word = static_cast<std::size_t>(slot.pageFirst) + p;
            if (word >= m_wantedRead.size() || m_wantedRead[word] == 0u)
            {
                continue;
            }
            if (slot.pages[p].here)
            {
                slot.pages[p].needed = m_answer;
            }
            else
            {
                m_stats.pagesAsked += 1;
                bringPage(compute, slot, static_cast<std::uint32_t>(p), 0);
            }
        }
    }
}

void VirtualGeometryPass::forgetPages()
{
    for (MeshSlot& slot : m_meshes)
    {
        slot.placed = false;
        for (PageState& state : slot.pages)
        {
            state = PageState{};
        }
    }
    // Every range of the two buffers is free again; with no buffers there is none to give.
    const bool made = m_vertices != 0 && m_links != 0;
    m_vertexPool.reset(made ? pageVertexRoom(m_memory) : 0u);
    m_linkPool.reset(made ? pageLinkRoom(m_memory) : 0u);
    m_stats.pagesHere = 0;
    m_stats.pageBytes = 0;
    m_meshesDirty = !m_meshes.empty();
}

std::uint32_t VirtualGeometryPass::pageVertexRoom(std::size_t memory)
{
    return static_cast<std::uint32_t>(memory / 4 * 3 / sizeof(VirtualVertex));
}

std::uint32_t VirtualGeometryPass::pageLinkRoom(std::size_t memory)
{
    return static_cast<std::uint32_t>(memory / 4 / sizeof(std::uint32_t));
}

void VirtualGeometryPass::forgetMeshes()
{
    forgetPages();
    m_meshes.clear();
    m_meshOf.clear();
    m_meshesDirty = false;
    m_clusterCount = 0;
    m_pageCount = 0;
    m_stats.pages = 0;
    // What the frame listed names meshes by their place in the list that went.
    m_frame.clear();
    m_frameMaterials.clear();
    m_wantedStale = m_wantedTicket != 0;
}

void VirtualGeometryPass::setMemory(std::size_t bytes)
{
    bytes = std::clamp(bytes, kLeastMemory, kMostMemory);
    if (bytes == m_memory)
    {
        return;
    }
    m_memory = bytes;
    // The two buffers are made again at their new size, with nothing in them.
    if (m_compute)
    {
        for (std::uint32_t* buffer : {&m_vertices, &m_links})
        {
            if (*buffer)
            {
                m_compute->destroyBuffer(*buffer);
                *buffer = 0;
            }
        }
    }
    forgetPages();
}

void VirtualGeometryPass::placeMeshes(GpuCompute& compute)
{
    std::size_t clusterCount = 0;
    std::size_t pageCount = 0;
    std::size_t treeWords = 0;
    for (MeshSlot& slot : m_meshes)
    {
        slot.clusterFirst = static_cast<std::uint32_t>(clusterCount);
        slot.pageFirst = static_cast<std::uint32_t>(pageCount);
        slot.treeFirst = static_cast<std::uint32_t>(treeWords);
        clusterCount += slot.data->clusters.size();
        pageCount += slot.data->pages.size();
        treeWords += slot.tree.words.size();
    }
    m_clusterCount = clusterCount;
    m_pageCount = pageCount;
    if (clusterCount == 0 || clusterCount > 0x7FFFFFFFu / sizeof(VirtualCluster) || pageCount >= 0x0FFFFFFFu)
    {
        return;
    }
    if (!m_clusters || clusterCount > m_clusterRoom)
    {
        if (m_clusters)
        {
            compute.destroyBuffer(m_clusters);
        }
        m_clusterRoom = clusterCount + clusterCount / 2 + 256;
        m_clusters = compute.createBuffer(m_clusterRoom * sizeof(VirtualCluster));
    }
    if (!m_wanted || pageCount > m_wantedRoom)
    {
        // What was asked of the old one still comes back, and is read as far as it goes.
        if (m_wanted)
        {
            compute.destroyBuffer(m_wanted);
        }
        m_wantedRoom = pageCount + pageCount / 2 + 64;
        m_wanted = compute.createBuffer(m_wantedRoom * sizeof(std::uint32_t));
    }
    if (!m_clusters || !m_wanted)
    {
        return;
    }
    // The trees, one after another. With no buffer for them there is no walk, and the cull
    // takes every cluster.
    if (treeWords > 0 && treeWords < 0x7FFFFFFFu / sizeof(std::uint32_t) && (!m_tree || treeWords > m_treeRoom))
    {
        if (m_tree)
        {
            compute.destroyBuffer(m_tree);
        }
        m_treeRoom = treeWords + treeWords / 2 + 256;
        m_tree = compute.createBuffer(m_treeRoom * sizeof(std::uint32_t));
        if (!m_tree)
        {
            m_treeRoom = 0;
        }
    }
    else if (treeWords > m_treeRoom && m_tree)
    {
        compute.destroyBuffer(m_tree);
        m_tree = 0;
        m_treeRoom = 0;
    }
    for (MeshSlot& slot : m_meshes)
    {
        if (m_tree && !slot.tree.words.empty())
        {
            compute.writeBuffer(
                m_tree, static_cast<std::size_t>(slot.treeFirst) * sizeof(std::uint32_t), slot.tree.words.data(),
                slot.tree.words.size() * sizeof(std::uint32_t));
        }
        slot.placed = true;
        // The coarsest of a mesh is on the GPU as long as the mesh is drawn.
        if (!slot.pages.empty() && !slot.pages[0].here && !bringPage(compute, slot, 0, 0) && !m_pageFailedLogged)
        {
            m_pageFailedLogged = true;
            logError("Virtual geometry: the coarsest page of a mesh does not fit in the pages' memory; the mesh is not drawn");
        }
        writeClusters(compute, slot, 0, static_cast<std::uint32_t>(slot.data->clusters.size()));
    }
    std::size_t pages = 0;
    for (const MeshSlot& slot : m_meshes)
    {
        pages += slot.pages.size();
    }
    m_stats.pages = static_cast<std::uint32_t>(pages);
}

bool VirtualGeometryPass::ensureGpu(GpuCompute& compute, const VirtualGeometryTarget& target)
{
    if (m_compute && m_compute != &compute)
    {
        // Another renderer: what it gave is gone with it.
        m_vertices = m_clusters = m_links = m_instances = m_visible = m_depth = m_ids = m_pyramid = m_wanted = m_tree = m_candidates = m_sceneDepth = m_noSceneDepth = 0;
        m_programs[0] = m_programs[1] = m_programs[2] = m_programs[3] = m_programs[4] = 0;
        m_instanceWords = 0;
        m_clusterRoom = m_wantedRoom = m_treeRoom = 0;
        m_width = m_height = 0;
        m_countTicket = 0;
        m_candidateTicket = 0;
        m_wantedTicket = 0;
        forgetPages();
    }
    m_compute = &compute;
    if (!m_programs[0])
    {
        m_programs[0] = compute.program("virtual_clear");
        m_programs[1] = compute.program("virtual_cull");
        m_programs[2] = compute.program("virtual_raster");
        m_programs[3] = compute.program("virtual_pyramid");
        // Where this one does not build, the cull takes every cluster as before.
        m_programs[4] = compute.program("virtual_walk");
    }
    if (!m_programs[0] || !m_programs[1] || !m_programs[2] || !m_programs[3])
    {
        return false;
    }
    if (!m_vertices || !m_links)
    {
        // The pages' two buffers, of a size that does not change: three quarters of the
        // memory for the vertices, the rest for the links.
        for (std::uint32_t* buffer : {&m_vertices, &m_links})
        {
            if (*buffer)
            {
                compute.destroyBuffer(*buffer);
                *buffer = 0;
            }
        }
        const std::size_t vertexRoom = pageVertexRoom(m_memory);
        const std::size_t linkRoom = pageLinkRoom(m_memory);
        m_vertices = compute.createBuffer(vertexRoom * sizeof(VirtualVertex));
        m_links = compute.createBuffer(linkRoom * sizeof(std::uint32_t));
        // With the two made, their whole size is free to give out.
        forgetPages();
        m_stats.memoryBytes = m_memory;
    }
    if (!m_vertices || !m_links)
    {
        return false;
    }
    if (m_meshesDirty)
    {
        m_meshesDirty = false;
        placeMeshes(compute);
    }
    if (!m_visible)
    {
        m_visible = compute.createBuffer(
            (kVisibleHeader + (static_cast<std::size_t>(kVisibleCapacity) + kHardwareCapacity + kAsideCapacity) * 2) * sizeof(std::uint32_t));
    }
    if (!m_candidates)
    {
        m_candidates = compute.createBuffer((kCandidatesHeader + static_cast<std::size_t>(kCandidateCapacity) * 2) * sizeof(std::uint32_t));
    }
    if (target.width != m_width || target.height != m_height || !m_depth || !m_ids || !m_pyramid)
    {
        // A new pyramid is all zeros, which hides nothing.
        if (m_pyramid)
        {
            compute.destroyBuffer(m_pyramid);
        }
        m_pyramidLevels = pyramidLevels(target.width, target.height);
        m_pyramid = compute.createBuffer(pyramidWords(target.width, target.height, m_pyramidLevels) * sizeof(std::uint32_t));
        for (std::uint32_t* buffer : {&m_depth, &m_ids})
        {
            if (*buffer)
            {
                compute.destroyBuffer(*buffer);
            }
            *buffer = compute.createBuffer(static_cast<std::size_t>(target.width) * static_cast<std::size_t>(target.height) * sizeof(std::uint32_t));
        }
        if (m_sceneDepth)
        {
            compute.destroyBuffer(m_sceneDepth);
            m_sceneDepth = 0;
        }
        m_width = target.width;
        m_height = target.height;
    }
    if (!m_noSceneDepth)
    {
        m_noSceneDepth = compute.createBuffer(4 * sizeof(std::uint32_t));
    }
    // The depths of the other meshes: made when they are first asked for, let go when not.
    const bool sceneWanted = m_meshOcclusion && target.sceneDepth;
    if (sceneWanted && !m_sceneDepth)
    {
        m_sceneDepth = compute.createBuffer(
            static_cast<std::size_t>(sceneDepthPitch(target.width)) * static_cast<std::size_t>(target.height) * sizeof(float));
    }
    else if (!sceneWanted && m_sceneDepth)
    {
        compute.destroyBuffer(m_sceneDepth);
        m_sceneDepth = 0;
    }
    return m_clusters && m_wanted && m_visible && m_candidates && m_depth && m_ids && m_pyramid && m_noSceneDepth;
}

void VirtualGeometryPass::submit(RenderSystem& renderSystem, const VirtualGeometryTarget& target, const vector3& eye)
{
    GpuCompute* compute = renderSystem.compute();
    if (m_frame.empty() || !compute || target.width <= 0 || target.height <= 0)
    {
        return;
    }
    if (!ensureGpu(*compute, target))
    {
        if (!m_failedLogged)
        {
            m_failedLogged = true;
            logError("Virtual geometry: its programs or its buffers could not be made; nothing of it is drawn");
        }
        return;
    }

    // The pages the cull asked for some frames ago, before this frame's is queued.
    m_loadedBytes = 0;
    m_spareListed = false;
    readWanted(*compute);
    // A mesh whose coarsest page did not fit when it was placed has no cluster to draw, so
    // no answer of the GPU would ever ask for that page: it is tried again here.
    for (MeshSlot& slot : m_meshes)
    {
        if (slot.placed && !slot.pages.empty() && !slot.pages[0].here)
        {
            bringPage(*compute, slot, 0, 0);
        }
    }

    // The instances, each with where its candidates start, then the materials of each.
    Matrix4 viewProj;
    std::memcpy(viewProj.m, target.clip, sizeof(viewProj.m));
    const std::size_t instanceCount = m_frame.size();
    const std::size_t tableAt = instanceCount * kInstanceWords;
    m_words.assign(tableAt + m_frameMaterials.size(), 0u);
    // MH_VIRTUAL_HIERARCHY=0 leaves the walk of the trees out: every cluster of every instance
    // is then looked at by the cull, to see what the walk saves.
    static const bool hierarchyWanted = []() {
        const char* asked = std::getenv("MH_VIRTUAL_HIERARCHY");
        return !asked || std::atoi(asked) != 0;
    }();
    // A frame of more clusters than its parts have words to count in is not walked either.
    std::uint64_t frameClusters = 0;
    for (const FrameInstance& instance : m_frame)
    {
        const MeshSlot& mesh = m_meshes[instance.mesh];
        frameClusters += mesh.placed && !mesh.pages.empty() && mesh.pages[0].here ? mesh.data->clusters.size() : 0u;
    }
    const bool walk =
        hierarchyWanted && m_programs[4] != 0 && m_tree != 0 && frameClusters <= kWalkPartClusters * (kCandidatesHeader / 2);
    // The clusters the instances have between them, and the spans of their trees.
    std::uint64_t candidates = 0;
    std::uint64_t spans = 0;
    // The parts of the walk: in the order of the instances, each as many spans as have
    // kWalkPartClusters clusters between them, the last one what is left.
    m_walkParts.clear();
    VirtualWalkPart openPart;
    // MH_VIRTUAL_CANDIDATES=<n> gives the candidates' list room for n, to see the walk cull
    // by itself what does not fit: the picture and the counts are the same with any room.
    static const std::uint32_t candidateRoom = []() {
        const char* asked = std::getenv("MH_VIRTUAL_CANDIDATES");
        return asked ? static_cast<std::uint32_t>(std::clamp(std::atoi(asked), 1, static_cast<int>(kCandidateCapacity))) : kCandidateCapacity;
    }();
    // MH_VIRTUAL_MOTION=0 leaves the motion vectors out, to see what they do.
    static const bool motionWanted = []() {
        const char* asked = std::getenv("MH_VIRTUAL_MOTION");
        return !asked || std::atoi(asked) != 0;
    }();
    Matrix4 historyClip;
    Matrix4 shutterClip;
    std::memcpy(historyClip.m, target.historyClip, sizeof(historyClip.m));
    std::memcpy(shutterClip.m, target.shutterClip, sizeof(shutterClip.m));
    const bool side = m_side || target.side;
    const std::uint64_t historyFrame =
        !side && target.history && target.historyAge >= 1 && static_cast<std::uint32_t>(target.historyAge) < kPastFrames &&
                m_frameNumber > static_cast<std::uint64_t>(target.historyAge)
            ? m_frameNumber - static_cast<std::uint64_t>(target.historyAge)
            : 0;
    const std::uint64_t shutterFrame = !side && target.shutter && m_frameNumber > 1 ? m_frameNumber - 1 : 0;
    bool anyMoved = false;
    bool anyOverlay = false;
    bool anyOutline = false;
    for (std::size_t i = 0; i < instanceCount; ++i)
    {
        const FrameInstance& instance = m_frame[i];
        const MeshSlot& mesh = m_meshes[instance.mesh];
        // A mesh whose coarsest page is not on the GPU has nothing to draw.
        const bool drawn = mesh.placed && !mesh.pages.empty() && mesh.pages[0].here;
        const std::uint32_t clusterCount = drawn ? static_cast<std::uint32_t>(mesh.data->clusters.size()) : 0u;
        const std::uint32_t spanCount = drawn && walk ? mesh.tree.spans : 0u;
        std::uint32_t* words = &m_words[i * kInstanceWords];
        packInstance(
            words, viewProj * instance.world, instance.world, eye, target.pixelScale, instance.pixelError,
            target.nearW, mesh.clusterFirst, clusterCount,
            static_cast<std::uint32_t>(std::min<std::uint64_t>(walk ? spans : candidates, 0xFFFFFFFFu)),
            static_cast<std::uint32_t>(tableAt) + instance.materialFirst);
        packTree(words, mesh.treeFirst, spanCount);
        addWalkSpans(mesh.tree, spanCount, kWalkPartClusters, openPart, m_walkParts);
        candidates += clusterCount;
        spans += spanCount;
        if (instance.hasEffects)
        {
            const std::uint32_t flags = packEffects(words, instance.effects);
            anyOverlay = anyOverlay || (flags & (2u | 8u)) != 0;
            anyOutline = anyOutline || (flags & 4u) != 0;
        }
        if (!instance.key)
        {
            continue;
        }
        // Where it was in the frame each history holds. One that stands still is left to the
        // camera's own motion, as a mesh is.
        Past& past = m_past[instance.key];
        const auto movedSince = [&](std::uint64_t frame, const Matrix4& clip, Matrix4& out) {
            const Matrix4* was = motionWanted ? worldAt(past, frame) : nullptr;
            if (!was || std::memcmp(was->m, instance.world.m, sizeof(was->m)) == 0)
            {
                return false;
            }
            out = clip * *was;
            return true;
        };
        Matrix4 historyWas;
        Matrix4 shutterWas;
        const bool movedHistory = movedSince(historyFrame, historyClip, historyWas);
        const bool movedShutter = movedSince(shutterFrame, shutterClip, shutterWas);
        packMotion(words, movedHistory ? &historyWas : nullptr, movedShutter ? &shutterWas : nullptr);
        anyMoved = anyMoved || movedHistory || movedShutter;
        if (side)
        {
            continue;
        }
        const std::size_t slot = static_cast<std::size_t>(m_frameNumber % kPastFrames);
        past.world[slot] = instance.world;
        past.frame[slot] = m_frameNumber;
    }
    if (openPart.spanCount > 0)
    {
        m_walkParts.push_back(openPart);
    }
    candidates = std::min<std::uint64_t>(candidates, 0x7FFFFFFFu);
    spans = std::min<std::uint64_t>(spans, 0x7FFFFFFFu);
    std::copy(m_frameMaterials.begin(), m_frameMaterials.end(), m_words.begin() + static_cast<std::ptrdiff_t>(tableAt));
    if (m_words.size() > m_instanceWords || !m_instances)
    {
        if (m_instances)
        {
            compute->destroyBuffer(m_instances);
        }
        m_instanceWords = m_words.size() + m_words.size() / 2 + 256;
        m_instances = compute->createBuffer(m_instanceWords * sizeof(std::uint32_t));
        if (!m_instances)
        {
            m_instanceWords = 0;
            return;
        }
    }
    compute->writeBuffer(m_instances, 0, m_words.data(), m_words.size() * sizeof(std::uint32_t));
    // Nothing taken yet, and what an indirect draw of the rasterizer's part reads: every
    // triangle a cluster can hold, three vertices each, and no instance.
    const std::uint32_t header[kVisibleHeader] = {0, 0, 0, 0, kVirtualClusterTriangles * 3, 0, 0, 0};
    compute->writeBuffer(m_visible, 0, header, sizeof(header));

    Params params{};
    viewPlanes(viewProj, params.planes);
    params.view[0] = static_cast<float>(target.width);
    params.view[1] = static_cast<float>(target.height);
    params.view[2] = target.nearW;
    params.view[3] = target.rowsUp;
    params.counts[0] = static_cast<std::int32_t>(instanceCount);
    params.counts[2] = static_cast<std::int32_t>(kVisibleCapacity);
    params.more[0] = static_cast<std::int32_t>(candidates);
    params.more[1] = target.frontSign < 0.f ? -1 : 1;
    params.more[2] = target.nearestIsLargest ? 1 : 0;
    params.more[3] = static_cast<std::int32_t>(kHardwareCapacity);
    params.split[0] = std::max(target.hardwareSide, 0);
    params.split[1] = std::max(target.subpixelSteps, 1);
    // MH_VIRTUAL_OCCLUDER_BOX: the most pixels in the box of a triangle of the rasterizer's
    // clusters for compute to draw its depth too; 0 draws none.
    static const int occluderBox = []() {
        const char* asked = std::getenv("MH_VIRTUAL_OCCLUDER_BOX");
        return asked ? std::max(std::atoi(asked), 0) : 256;
    }();
    params.split[2] = occluderBox;
    // MH_VIRTUAL_OCCLUSION=0 draws every cluster in view, hidden or not, to see what leaving
    // them out saves. 2 leaves the second phase out, to see what it is for: what comes into
    // sight is then missing for a frame.
    static const int occlusionWanted = []() {
        const char* asked = std::getenv("MH_VIRTUAL_OCCLUSION");
        return asked ? std::atoi(asked) : 1;
    }();
    const bool occlusion = occlusionWanted != 0 && m_pyramidLevels > 0;
    // Where the world was in the frame the pyramid is of. A pyramid of another view only
    // makes the first phase set aside the wrong clusters, which the second phase takes back.
    std::memcpy(params.last, m_lastClip.m, sizeof(params.last));
    params.occlusion[0] = occlusion ? 1 : 0;
    params.occlusion[1] = static_cast<std::int32_t>(kAsideCapacity);
    params.occlusion[2] = static_cast<std::int32_t>(m_pyramidLevels);
    params.stream[0] = static_cast<std::int32_t>(m_pageCount);
    params.split[3] = occlusion ? static_cast<std::int32_t>(kSecondCapacity) : 0;
    m_lastClip = viewProj;
    // The frame's other meshes hide clusters too: the pyramid then has their depths in it,
    // which the renderer copies after it drew them. So everything from here on, the clear to
    // the readbacks, is kept for after those meshes, where the rest of the frame's compute
    // work runs before them.
    const bool sceneDepth = occlusion && m_meshOcclusion && target.sceneDepth && m_sceneDepth != 0;
    params.stream[3] = sceneDepth ? static_cast<std::int32_t>(sceneDepthPitch(target.width)) : 0;
    if (sceneDepth)
    {
        compute->beginAfterScene();
    }

    // A dispatch only holds so many groups along an axis. One with a thread a pixel passes
    // that at 16.7 million pixels: it is made in parts, each told where it starts (counts.y).
    const auto inParts = [&](ComputeDispatch& dispatch, std::uint64_t threads, std::uint32_t groupSize) {
        const std::uint64_t per = static_cast<std::uint64_t>(kMaxGroups) * groupSize;
        threads = std::max<std::uint64_t>(threads, 1);
        for (std::uint64_t first = 0; first < threads; first += per)
        {
            params.counts[1] = static_cast<std::int32_t>(first);
            dispatch.groupsX = groupsFor(std::min(per, threads - first), groupSize);
            compute->dispatch(dispatch);
        }
        params.counts[1] = 0;
    };

    ComputeDispatch clear;
    clear.program = m_programs[0];
    clear.buffers[0] = m_depth;
    clear.buffers[1] = m_ids;
    clear.buffers[2] = m_wanted;
    clear.params = &params;
    clear.paramBytes = sizeof(params);
    inParts(
        clear,
        std::max<std::uint64_t>(static_cast<std::uint64_t>(target.width) * static_cast<std::uint64_t>(target.height), m_pageCount),
        256);

    ComputeDispatch cull;
    cull.program = m_programs[1];
    cull.buffers[0] = m_clusters;
    cull.buffers[1] = m_instances;
    cull.buffers[2] = m_visible;
    cull.buffers[3] = m_pyramid;
    cull.buffers[4] = m_wanted;
    cull.buffers[5] = m_candidates;
    cull.params = &params;
    cull.paramBytes = sizeof(params);
    if (walk)
    {
        // The walk, a thread for each span of each instance's tree, lists the clusters of the
        // pages that may have one to draw, and the cull looks at those: a part of the spans
        // at a time, in the instances' order, each part's cull after its walk. No part's
        // count has anything in it yet.
        m_candidateRead.assign(std::max<std::size_t>(m_walkParts.size(), 1), 0u);
        compute->writeBuffer(m_candidates, 0, m_candidateRead.data(), m_candidateRead.size() * sizeof(std::uint32_t));
        params.stream[1] = static_cast<std::int32_t>(candidateRoom);
        ComputeDispatch go;
        // The cull's buffers and the tree: what its list has no room for, the walk culls.
        go.program = m_programs[4];
        go.buffers[0] = m_clusters;
        go.buffers[1] = m_instances;
        go.buffers[2] = m_visible;
        go.buffers[3] = m_pyramid;
        go.buffers[4] = m_wanted;
        go.buffers[5] = m_candidates;
        go.buffers[6] = m_tree;
        go.params = &params;
        go.paramBytes = sizeof(params);
        for (std::size_t p = 0; p < m_walkParts.size() && p < kCandidatesHeader; ++p)
        {
            const VirtualWalkPart& part = m_walkParts[p];
            params.stream[2] = static_cast<std::int32_t>(p);
            params.counts[1] = static_cast<std::int32_t>(part.spanFirst);
            params.more[0] = static_cast<std::int32_t>(part.spanFirst + part.spanCount);
            go.groupsX = groupsFor(part.spanCount, 64);
            compute->dispatch(go);
            // How many it listed is only known on the GPU: the cull has a thread for each
            // place the part may have filled, and those past the count leave at once.
            params.counts[1] = 0;
            params.more[0] = static_cast<std::int32_t>(candidates);
            cull.groupsX = groupsFor(std::min<std::uint64_t>(part.clusters, candidateRoom), 64);
            compute->dispatch(cull);
        }
        params.stream[2] = 0;
    }
    else
    {
        // Each cluster of each instance is a thread, and a dispatch only holds so many.
        const std::uint64_t perDispatch = static_cast<std::uint64_t>(kMaxGroups) * 64;
        for (std::uint64_t first = 0; first < candidates; first += perDispatch)
        {
            params.counts[1] = static_cast<std::int32_t>(first);
            cull.groupsX = groupsFor(std::min(perDispatch, candidates - first), 64);
            compute->dispatch(cull);
        }
    }
    params.counts[1] = 0;

    // How many clusters were taken is only known on the GPU: every place of the list has
    // its thread, and those past the count leave at once.
    const auto raster = [&](int what, std::uint32_t slots = kVisibleCapacity) {
        params.counts[3] = what;
        ComputeDispatch draw;
        draw.program = m_programs[2];
        draw.buffers[0] = m_vertices;
        draw.buffers[1] = m_clusters;
        draw.buffers[2] = m_links;
        draw.buffers[3] = m_instances;
        draw.buffers[4] = m_visible;
        draw.buffers[5] = m_depth;
        draw.buffers[6] = m_ids;
        draw.params = &params;
        draw.paramBytes = sizeof(params);
        draw.groupsX = groupsFor(slots, 8);
        draw.groupsY = groupsFor(kVirtualClusterTriangles, 16);
        compute->dispatch(draw);
    };
    raster(0);
    if (occlusion)
    {
        if (target.hardwareSide > 0 && occluderBox > 0)
        {
            raster(3, kHardwareCapacity);
        }
        // The depths of what the first phase took, as a pyramid: for the second phase now,
        // and for the first phase of the next frame.
        int side = 2;
        for (std::uint32_t level = 0; level < m_pyramidLevels; ++level, side *= 2)
        {
            params.occlusion[3] = static_cast<std::int32_t>(level);
            ComputeDispatch build;
            build.program = m_programs[3];
            build.buffers[0] = m_depth;
            build.buffers[1] = m_pyramid;
            build.buffers[2] = m_ids;
            build.buffers[3] = sceneDepth ? m_sceneDepth : m_noSceneDepth;
            build.params = &params;
            build.paramBytes = sizeof(params);
            inParts(
                build,
                static_cast<std::uint64_t>((target.width + side - 1) / side) * static_cast<std::uint64_t>((target.height + side - 1) / side),
                64);
        }
        params.occlusion[3] = 0;
    }
    if (occlusion && occlusionWanted != 2)
    {
        params.occlusion[0] = 2;
        ComputeDispatch again;
        again.program = m_programs[1];
        again.buffers[0] = m_clusters;
        again.buffers[1] = m_instances;
        again.buffers[2] = m_visible;
        again.buffers[3] = m_pyramid;
        again.buffers[4] = m_wanted;
        again.buffers[5] = m_candidates;
        again.params = &params;
        again.paramBytes = sizeof(params);
        again.groupsX = groupsFor(kAsideCapacity, 64);
        compute->dispatch(again);
        raster(2, kSecondCapacity);
    }
    raster(1);

    // The pages this frame drew of or would have: back in a few frames (readWanted).
    if (m_wantedTicket == 0 && m_pageCount > 0)
    {
        m_wantedTicketPages = m_pageCount;
        m_wantedTicket = compute->requestReadback(m_wanted, 0, m_pageCount * sizeof(std::uint32_t));
    }

    // The count, for whoever asks how much was drawn.
    if (m_countTicket != 0)
    {
        std::uint32_t taken[kVisibleHeader] = {};
        if (compute->takeReadback(m_countTicket, taken, sizeof(taken)))
        {
            m_countTicket = 0;
            // The second phase's are in the room kept for them.
            m_stats.visibleClusters = taken[0] + taken[1];
            m_stats.hardwareClusters = taken[5];
            m_stats.hiddenClusters = taken[3];
            m_stats.secondPhaseClusters = taken[2] >= taken[3] ? taken[2] - taken[3] : 0;
        }
    }
    if (m_countTicket == 0)
    {
        m_countTicket = compute->requestReadback(m_visible, 0, kVisibleHeader * sizeof(std::uint32_t));
    }
    // And how many clusters the walk listed: each part's count, added up.
    if (m_candidateTicket != 0)
    {
        m_candidateRead.assign(m_candidateTicketParts, 0u);
        if (!m_candidateRead.empty() &&
            compute->takeReadback(m_candidateTicket, m_candidateRead.data(), m_candidateRead.size() * sizeof(std::uint32_t)))
        {
            m_candidateTicket = 0;
            if (walk)
            {
                std::uint64_t listed = 0;
                for (const std::uint32_t count : m_candidateRead)
                {
                    listed += count;
                }
                m_stats.consideredClusters = static_cast<std::uint32_t>(std::min<std::uint64_t>(listed, 0xFFFFFFFFu));
            }
        }
    }
    if (walk && m_candidateTicket == 0 && !m_walkParts.empty())
    {
        m_candidateTicketParts = static_cast<std::uint32_t>(m_walkParts.size());
        m_candidateTicket = compute->requestReadback(m_candidates, 0, m_walkParts.size() * sizeof(std::uint32_t));
    }
    if (!walk)
    {
        m_stats.consideredClusters = static_cast<std::uint32_t>(candidates);
    }
    m_stats.instances = static_cast<std::uint32_t>(instanceCount);
    m_stats.candidates = static_cast<std::uint32_t>(candidates);
    m_stats.visibleCapacity = kVisibleCapacity;
    m_stats.materials = static_cast<std::uint32_t>(m_materials.size());
    if (sceneDepth)
    {
        compute->endAfterScene();
    }

    VirtualGeometryDraw draw;
    draw.vertices = m_vertices;
    draw.clusters = m_clusters;
    draw.links = m_links;
    draw.instances = m_instances;
    draw.visible = m_visible;
    draw.depth = m_depth;
    draw.ids = m_ids;
    draw.width = target.width;
    draw.height = target.height;
    draw.hardwareFirst = kVisibleHeader + kVisibleCapacity * 2;
    draw.hardwareArgs = 4 * sizeof(std::uint32_t);
    draw.materials = m_materials.data();
    draw.materialCount = static_cast<std::uint32_t>(m_materials.size());
    draw.motion = anyMoved;
    // The rasterizer is what draws them: with none, the instances are drawn plain.
    draw.overlays = anyOverlay && target.hardwareSide > 0;
    draw.outlines = anyOutline && target.hardwareSide > 0;
    draw.sceneDepth = sceneDepth ? m_sceneDepth : 0;
    draw.sceneDepthPitch = sceneDepth ? sceneDepthPitch(target.width) : 0;
    renderSystem.drawVirtualGeometry(draw);
}

void VirtualGeometryPass::releaseGpu()
{
    if (m_compute)
    {
        for (std::uint32_t* buffer :
             {&m_vertices, &m_clusters, &m_links, &m_instances, &m_visible, &m_depth, &m_ids, &m_pyramid, &m_wanted, &m_tree, &m_candidates,
              &m_sceneDepth, &m_noSceneDepth})
        {
            if (*buffer)
            {
                m_compute->destroyBuffer(*buffer);
            }
        }
    }
    m_vertices = m_clusters = m_links = m_instances = m_visible = m_depth = m_ids = m_pyramid = m_wanted = m_tree = m_candidates = m_sceneDepth = m_noSceneDepth = 0;
    m_programs[0] = m_programs[1] = m_programs[2] = m_programs[3] = m_programs[4] = 0;
    m_instanceWords = 0;
    m_clusterRoom = m_wantedRoom = m_treeRoom = 0;
    m_clusterCount = m_pageCount = 0;
    m_width = m_height = 0;
    m_countTicket = 0;
    m_candidateTicket = 0;
    m_wantedTicket = 0;
    m_vertexPool.reset(0);
    m_linkPool.reset(0);
    m_compute = nullptr;
    // The meshes are written again when one is next drawn.
    m_meshes.clear();
    m_meshOf.clear();
    m_meshesDirty = false;
    m_past.clear();
    m_stats = {};
}

} // namespace mh
