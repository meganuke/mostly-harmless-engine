#include "MostlyHarmless/UiPanel.h"

#include "MostlyHarmless/UiCanvas.h"

#include "MostlyHarmless/Texture.h"
#include "MostlyHarmless/Types.h"

#include <algorithm>
#include <cstdint>
#include <cstring>
#include <memory>
#include <utility>

namespace mh::ui
{
namespace
{

constexpr std::uint32_t kMaxUiVerts = 65000;

bool depthLess(const Widget* a, const Widget* b)
{
    // Depth only: equal depth keeps insert order via stable_sort (matches pick: later wins).
    return a->depth < b->depth;
}

void appendWidget(
    const Geometry& g,
    std::vector<Vertex>& verts,
    std::vector<std::uint32_t>& indices)
{
    const std::size_t count = g.rtp.size();
    if (count == 0 || g.uvs.size() != count || g.cols.size() != count)
    {
        return;
    }
    const std::uint32_t base = static_cast<std::uint32_t>(verts.size());
    for (std::size_t i = 0; i < count; ++i)
    {
        Vertex v{};
        v.position = g.rtp[i];
        v.texCoord = g.uvs[i];
        v.normal = {0.f, 0.f, 1.f};
        v.tangent = {1.f, 0.f, 0.f};
        v.bitangentSign = 1.f;
        v.color = g.cols[i];
        v.alpha = (i < g.alphas.size()) ? g.alphas[i] : 1.f;
        verts.push_back(v);
    }
    for (std::size_t i = 0; i + 3 < count; i += 4)
    {
        const std::uint32_t i0 = base + static_cast<std::uint32_t>(i);
        indices.push_back(i0);
        indices.push_back(i0 + 1);
        indices.push_back(i0 + 2);
        indices.push_back(i0);
        indices.push_back(i0 + 2);
        indices.push_back(i0 + 3);
    }
}

std::vector<Widget*> visibleSorted(const std::vector<Widget*>& widgets, const ClipAabb* clip)
{
    std::vector<Widget*> sorted;
    sorted.reserve(widgets.size());
    for (Widget* w : widgets)
    {
        if (!w || !w->visible || !w->batchTexture() || w->geometry().rtp.empty())
        {
            continue;
        }
        // Optional cull: skip widgets whose scaled draw (and a slider thumb) misses the clip.
        float vx = 0.f;
        float vy = 0.f;
        float vw = 0.f;
        float vh = 0.f;
        w->visualRect(vx, vy, vw, vh);
        if (clip && clip->valid() && !clip->intersects(vx, vy, vw, vh))
        {
            continue;
        }
        sorted.push_back(w);
    }
    std::stable_sort(sorted.begin(), sorted.end(), depthLess);
    return sorted;
}

bool sameUiFx(const SpriteFxBlock& a, const SpriteFxBlock& b)
{
    return std::memcmp(&a, &b, sizeof(SpriteFxBlock)) == 0;
}

struct UiRunKey
{
    Texture* texture = nullptr;
    SpriteFxBlock fx{};
};

std::vector<UiRunKey> textureRuns(const std::vector<Widget*>& sorted)
{
    std::vector<UiRunKey> keys;
    Texture* runTex = nullptr;
    SpriteFxBlock runFx{};
    std::uint32_t runVerts = 0;
    for (Widget* w : sorted)
    {
        Texture* tex = w->batchTexture();
        const SpriteFxBlock fx = w->uiFxBlock();
        const std::uint32_t addVerts = static_cast<std::uint32_t>(w->geometry().rtp.size());
        if (!runTex || tex != runTex || !sameUiFx(runFx, fx) || (runVerts + addVerts) > kMaxUiVerts)
        {
            keys.push_back(UiRunKey{tex, fx});
            runTex = tex;
            runFx = fx;
            runVerts = 0;
        }
        runVerts += addVerts;
    }
    return keys;
}

} // namespace


Panel::Panel(Panel&& other) noexcept
    : clipping(other.clipping)
    , clipOcclude(other.clipOcclude)
    , clipCenter(other.clipCenter)
    , clipSize(other.clipSize)
    , clipOffset(other.clipOffset)
    , m_canvas(other.m_canvas)
    , m_widgets(std::move(other.m_widgets))
    , m_drawCalls(std::move(other.m_drawCalls))
    , m_rebuild(other.m_rebuild)
    , m_drawnVisible(std::move(other.m_drawnVisible))
{
    for (Widget* w : m_widgets)
    {
        if (w)
        {
            w->setPanel(this);
        }
    }
    other.m_canvas = nullptr;
    other.m_rebuild = true;
}

Panel& Panel::operator=(Panel&& other) noexcept
{
    if (this == &other)
    {
        return *this;
    }
    for (Widget* w : m_widgets)
    {
        if (w && w->panel() == this)
        {
            w->setPanel(nullptr);
        }
    }
    clipping = other.clipping;
    clipOcclude = other.clipOcclude;
    clipCenter = other.clipCenter;
    clipSize = other.clipSize;
    clipOffset = other.clipOffset;
    m_canvas = other.m_canvas;
    m_widgets = std::move(other.m_widgets);
    m_drawCalls = std::move(other.m_drawCalls);
    m_rebuild = other.m_rebuild;
    m_drawnVisible = std::move(other.m_drawnVisible);
    for (Widget* w : m_widgets)
    {
        if (w)
        {
            w->setPanel(this);
        }
    }
    other.m_canvas = nullptr;
    other.m_widgets.clear();
    other.m_drawCalls.clear();
    other.m_drawnVisible.clear();
    other.m_rebuild = true;
    return *this;
}

ClipAabb Panel::clipAabb() const
{
    const float cx = clipCenter.x + clipOffset.x;
    const float cy = clipCenter.y + clipOffset.y;
    const float hx = clipSize.x * 0.5f;
    const float hy = clipSize.y * 0.5f;
    ClipAabb out;
    out.minX = cx - hx;
    out.minY = cy - hy;
    out.maxX = cx + hx;
    out.maxY = cy + hy;
    return out;
}

bool Panel::clipActive() const
{
    return clipping && clipSize.x > 0.f && clipSize.y > 0.f;
}

bool Panel::occludesOutside(float x, float y) const
{
    return clipOcclude && clipActive() && !clipAabb().contains(x, y);
}

void Panel::add(Widget* w)
{
    if (!w)
    {
        return;
    }
    if (std::find(m_widgets.begin(), m_widgets.end(), w) != m_widgets.end())
    {
        return;
    }
    m_widgets.push_back(w);
    w->setPanel(this);
    m_rebuild = true;
}

void Panel::remove(Widget* w)
{
    if (m_canvas && m_canvas->isUpdating())
    {
        m_canvas->deferRemove(w);
        return;
    }
    const auto it = std::find(m_widgets.begin(), m_widgets.end(), w);
    if (it == m_widgets.end())
    {
        return;
    }
    if ((*it)->m_panel == this)
    {
        (*it)->setPanel(nullptr);
    }
    m_widgets.erase(it);
    m_rebuild = true;
    if (m_canvas)
    {
        m_canvas->forgetWidget(w);
    }
}

void Panel::clear()
{
    for (Widget* w : m_widgets)
    {
        if (w)
        {
            w->setPanel(nullptr);
        }
        if (m_canvas)
        {
            m_canvas->forgetWidget(w);
        }
    }
    m_widgets.clear();
    m_rebuild = true;
}


void Panel::update()
{
    bool anyGeom = false;
    bool visibilityChanged = false;
    if (m_drawnVisible.size() != m_widgets.size())
    {
        m_drawnVisible.assign(m_widgets.size(), 0);
        visibilityChanged = true;
    }
    for (std::size_t i = 0; i < m_widgets.size(); ++i)
    {
        Widget* w = m_widgets[i];
        const unsigned char vis = (w && w->visible) ? 1 : 0;
        if (m_drawnVisible[i] != vis)
        {
            visibilityChanged = true;
            m_drawnVisible[i] = vis;
        }
        if (!vis)
        {
            continue;
        }
        w->prepareGeometryUpdate();
        if (w->needsGeometryUpdate())
        {
            anyGeom = true;
        }
        w->updateGeometry();
    }

    if (m_rebuild || visibilityChanged)
    {
        rebuildDrawCalls();
        m_rebuild = false;
    }
    else if (anyGeom)
    {
        writeDrawCallMeshes();
    }
}

void Panel::rebuildDrawCalls()
{
    const ClipAabb aabb = clipAabb();
    const ClipAabb* clip = clipActive() ? &aabb : nullptr;
    const std::vector<Widget*> sorted = visibleSorted(m_widgets, clip);
    const std::vector<UiRunKey> keys = textureRuns(sorted);

    // Reuse Mesh slots so GpuMeshCache entries stay owned across rebuilds.
    if (m_drawCalls.size() > keys.size())
    {
        m_drawCalls.resize(keys.size());
    }
    while (m_drawCalls.size() < keys.size())
    {
        m_drawCalls.push_back(DrawCall{});
    }
    for (std::size_t i = 0; i < keys.size(); ++i)
    {
        m_drawCalls[i].texture = keys[i].texture;
        m_drawCalls[i].fx = keys[i].fx;
    }

    writeDrawCallMeshes();
}

void Panel::writeDrawCallMeshes()
{
    const ClipAabb aabb = clipAabb();
    const ClipAabb* clip = clipActive() ? &aabb : nullptr;
    const std::vector<Widget*> sorted = visibleSorted(m_widgets, clip);
    const std::vector<UiRunKey> keys = textureRuns(sorted);
    if (keys.size() != m_drawCalls.size())
    {
        // Caller should have rebuilt; heal while keeping Mesh ownership.
        if (m_drawCalls.size() > keys.size())
        {
            m_drawCalls.resize(keys.size());
        }
        while (m_drawCalls.size() < keys.size())
        {
            m_drawCalls.push_back(DrawCall{});
        }
    }
    for (std::size_t i = 0; i < keys.size(); ++i)
    {
        m_drawCalls[i].texture = keys[i].texture;
        m_drawCalls[i].fx = keys[i].fx;
    }

    std::size_t dcIndex = 0;
    std::vector<Vertex> verts;
    std::vector<std::uint32_t> indices;
    Texture* runTex = nullptr;
    SpriteFxBlock runFx{};
    std::uint32_t runVerts = 0;

    auto flush = [&]() {
        if (dcIndex >= m_drawCalls.size())
        {
            return;
        }
        DrawCall& dc = m_drawCalls[dcIndex++];
        dc.texture = runTex;
        dc.fx = runFx;
        if (!dc.mesh)
        {
            dc.mesh = std::make_unique<Mesh>();
        }
        dc.mesh->setVertices(std::move(verts));
        dc.mesh->setIndices(std::move(indices));
        verts.clear();
        indices.clear();
        runVerts = 0;
        runTex = nullptr;
        runFx = {};
    };

    for (Widget* w : sorted)
    {
        Texture* tex = w->batchTexture();
        const SpriteFxBlock fx = w->uiFxBlock();
        const std::uint32_t addVerts = static_cast<std::uint32_t>(w->geometry().rtp.size());
        if (runTex && (tex != runTex || !sameUiFx(runFx, fx) || runVerts + addVerts > kMaxUiVerts))
        {
            flush();
        }
        if (!runTex)
        {
            runTex = tex;
            runFx = fx;
        }
        appendWidget(w->geometry(), verts, indices);
        runVerts += addVerts;
    }
    if (runTex)
    {
        flush();
    }
}

std::vector<Widget*> Panel::pickAll(float cx, float cy, bool ignoreRaycastTarget, bool ignoreClip) const
{
    // SoftClip pick gate. ignoreClip skips it for Editor authoring (select overhang).
    // Outside the rect, clipOcclude still hit-tests so the widget keeps the click.
    if (!ignoreClip && clipping)
    {
        if (!clipActive())
        {
            return {};
        }
        if (!clipAabb().contains(cx, cy) && !clipOcclude)
        {
            return {};
        }
    }

    // Thin Panel gates (visible / finalAlpha / raycastTarget); hitTest is AABB.
    std::vector<std::pair<int, Widget*>> hits;
    hits.reserve(m_widgets.size());
    for (int i = 0; i < static_cast<int>(m_widgets.size()); ++i)
    {
        Widget* w = m_widgets[static_cast<std::size_t>(i)];
        if (!w || !w->visible || w->finalAlpha() <= 0.001f)
        {
            continue;
        }
        if (!ignoreRaycastTarget && !w->raycastTarget)
        {
            continue;
        }
        if (!w->hitTest(cx, cy, ignoreRaycastTarget))
        {
            continue;
        }
        hits.push_back({i, w});
    }
    std::stable_sort(hits.begin(), hits.end(), [](const auto& a, const auto& b) {
        if (a.second->depth != b.second->depth)
        {
            return a.second->depth > b.second->depth; // frontmost first
        }
        return a.first > b.first; // equal depth: later insert order first
    });
    std::vector<Widget*> out;
    out.reserve(hits.size());
    for (const auto& h : hits)
    {
        out.push_back(h.second);
    }
    return out;
}

Widget* Panel::pick(float cx, float cy, bool ignoreRaycastTarget, bool ignoreClip) const
{
    const std::vector<Widget*> hits = pickAll(cx, cy, ignoreRaycastTarget, ignoreClip);
    return hits.empty() ? nullptr : hits.front();
}

} // namespace mh::ui
