#include "MostlyHarmless/UiWidget.h"

#include "MostlyHarmless/Localization.h"
#include "MostlyHarmless/UiAtlas.h"
#include "MostlyHarmless/UiPanel.h"
#include "MostlyHarmless/UiCanvas.h"

#include <algorithm>
#include <cmath>

namespace mh::ui
{

std::string Widget::tooltipText() const
{
    return tooltipKey.empty() ? tooltip : localization().text(tooltipKey, tooltip);
}

Widget::~Widget()
{
    // Reparent children to null (do not destroy subtree). Clear first so setParent
    // does not mutate m_children while we walk it.
    std::vector<Widget*> kids = m_children;
    m_children.clear();
    for (Widget* c : kids)
    {
        if (c && c->m_parent == this)
        {
            c->m_parent = nullptr;
            c->markMovedCascade();
        }
    }
    if (m_parent)
    {
        Widget* p = m_parent;
        m_parent = nullptr;
        auto& sibs = p->m_children;
        sibs.erase(std::remove(sibs.begin(), sibs.end(), this), sibs.end());
    }
}

bool Widget::hitGates(bool ignoreRaycastTarget) const
{
    if (!visible || finalAlpha() <= 0.001f)
    {
        return false;
    }
    if (!ignoreRaycastTarget && !raycastTarget)
    {
        return false;
    }
    return true;
}

bool Widget::canvasToLocal(float cx, float cy, float& outX, float& outY) const
{
    const float s = scale;
    if (!std::isfinite(s) || std::fabs(s) < 1.0e-6f)
    {
        return false;
    }
    const float midX = w * 0.5f;
    const float midY = h * 0.5f;
    outX = midX + (cx - (m_canvasX + midX)) / s;
    outY = midY + (cy - (m_canvasY + midY)) / s;
    return std::isfinite(outX) && std::isfinite(outY);
}

void Widget::localToCanvas(float lx, float ly, float& outX, float& outY) const
{
    const float midX = w * 0.5f;
    const float midY = h * 0.5f;
    const float s = std::isfinite(scale) ? scale : 1.f;
    outX = m_canvasX + midX + (lx - midX) * s;
    outY = m_canvasY + midY + (ly - midY) * s;
}

bool Widget::hitTest(float cx, float cy, bool ignoreRaycastTarget) const
{
    if (!hitGates(ignoreRaycastTarget))
    {
        return false;
    }
    float lx = 0.f;
    float ly = 0.f;
    if (!canvasToLocal(cx, cy, lx, ly))
    {
        return false;
    }
    return lx >= 0.f && lx <= w && ly >= 0.f && ly <= h;
}

void Widget::visualRect(float& outX, float& outY, float& outW, float& outH) const
{
    float x0 = 0.f;
    float y0 = 0.f;
    float x1 = 0.f;
    float y1 = 0.f;
    float x2 = 0.f;
    float y2 = 0.f;
    float x3 = 0.f;
    float y3 = 0.f;
    localToCanvas(0.f, 0.f, x0, y0);
    localToCanvas(w, 0.f, x1, y1);
    localToCanvas(0.f, h, x2, y2);
    localToCanvas(w, h, x3, y3);
    const float minX = std::min(std::min(x0, x1), std::min(x2, x3));
    const float minY = std::min(std::min(y0, y1), std::min(y2, y3));
    const float maxX = std::max(std::max(x0, x1), std::max(x2, x3));
    const float maxY = std::max(std::max(y0, y1), std::max(y2, y3));
    outX = minX;
    outY = minY;
    outW = maxX - minX;
    outH = maxY - minY;
}

Texture* Widget::batchTexture() const
{
    if (atlas && atlas->texture())
    {
        return atlas->texture();
    }
    return texture;
}

void Widget::notifyPanelRebuild()
{
    if (m_panel)
    {
        m_panel->markRebuild();
    }
}

void Widget::markContentDirty()
{
    m_contentDirty = true;
}

void Widget::markMoved()
{
    m_movedDirty = true;
}

void Widget::markMovedCascade()
{
    markMoved();
    refreshCanvasPose(); // keep hitTest / SoftClip current before next updateGeometry
    for (Widget* c : m_children)
    {
        if (c)
        {
            c->markMovedCascade();
        }
    }
}

void Widget::markContentDirtyCascade()
{
    markContentDirty();
    for (Widget* c : m_children)
    {
        if (c)
        {
            c->markContentDirtyCascade();
        }
    }
}

float Widget::finalAlpha() const
{
    return (m_parent ? m_parent->finalAlpha() : 1.f) * alpha;
}

void Widget::refreshCanvasPose()
{
    // Sum ancestor locals so Panel flat update order does not matter.
    float ox = 0.f;
    float oy = 0.f;
    for (Widget* p = m_parent; p; p = p->m_parent)
    {
        ox += p->x;
        oy += p->y;
    }
    m_canvasX = ox + x;
    m_canvasY = oy + y;
}

void Widget::setParent(Widget* p)
{
    if (p == m_parent)
    {
        return;
    }
    if (p == this)
    {
        return;
    }
    // Reject cycles: p must not be this or a descendant of this.
    for (Widget* a = p; a; a = a->m_parent)
    {
        if (a == this)
        {
            return;
        }
    }

    if (m_parent)
    {
        auto& sibs = m_parent->m_children;
        sibs.erase(std::remove(sibs.begin(), sibs.end(), this), sibs.end());
    }
    m_parent = p;
    if (m_parent)
    {
        m_parent->m_children.push_back(this);
    }
    markMovedCascade();
    notifyPanelRebuild();
}

bool Widget::updateTweens(float dt)
{
    bool onceEnded = false;
    bool onceStillPlaying = false;
    for (Tween& tween : m_tweens)
    {
        const bool once = tween.style == TweenStyle::Once;
        const bool wasPlaying = tween.isPlaying();
        tween.update(dt);
        if (!once)
        {
            continue;
        }
        if (tween.isPlaying())
        {
            onceStillPlaying = true;
        }
        else if (wasPlaying)
        {
            onceEnded = true;
        }
    }
    return onceEnded && !onceStillPlaying;
}

void Widget::setPosition(float nx, float ny)
{
    if (x == nx && y == ny)
    {
        return;
    }
    x = nx;
    y = ny;
    markMovedCascade();
}

void Widget::setSize(float nw, float nh)
{
    if (w == nw && h == nh)
    {
        return;
    }
    w = nw;
    h = nh;
    markContentDirty();
}

void Widget::setDepth(int d)
{
    if (depth == d)
    {
        return;
    }
    depth = d;
    notifyPanelRebuild();
}

void Widget::setAtlas(Atlas* a)
{
    if (atlas == a)
    {
        return;
    }
    atlas = a;
    markContentDirty();
    notifyPanelRebuild();
}

void Widget::setTexture(Texture* t)
{
    if (texture == t)
    {
        return;
    }
    texture = t;
    markContentDirty();
    notifyPanelRebuild();
}

void Widget::setColor(const vector3& c)
{
    if (color.x == c.x && color.y == c.y && color.z == c.z)
    {
        return;
    }
    color = c;
    markContentDirty();
}

void Widget::setAlpha(float a)
{
    if (alpha == a)
    {
        return;
    }
    alpha = a;
    // Parent alpha multiplies into child verts after onFill; cascade content dirty.
    markContentDirtyCascade();
}

bool uiColorFxAllowed(SpriteFx id)
{
    switch (id)
    {
    case SpriteFx::None:
    case SpriteFx::Fade:
    case SpriteFx::Hue:
    case SpriteFx::Hit:
    case SpriteFx::Negative:
    case SpriteFx::Greyscale:
    case SpriteFx::Posterize:
    case SpriteFx::Flicker:
    case SpriteFx::Contrast:
    case SpriteFx::AlphaCutoff:
    case SpriteFx::AlphaRound:
    case SpriteFx::ChangeColor:
        return true;
    default:
        return false;
    }
}

bool Widget::setUiFx(int slot, SpriteFx id, float amount, float speed)
{
    if (slot < 0 || slot >= kMaxUiFx || !uiColorFxAllowed(id))
    {
        return false;
    }
    if (amount < 0.f)
    {
        amount = 0.f;
    }
    if (amount > 1.f)
    {
        amount = 1.f;
    }
    if (speed < 0.f)
    {
        speed = 0.f;
    }
    if (speed > 8.f)
    {
        speed = 8.f;
    }
    m_uiFx[slot].id = id;
    m_uiFx[slot].amount = amount;
    m_uiFx[slot].speed = speed;
    notifyPanelRebuild();
    return true;
}

void Widget::clearUiFx()
{
    for (SpriteFxOp& op : m_uiFx)
    {
        op = {};
        op.amount = 1.f;
        op.speed = 1.f;
    }
    m_uiFxColor = {1.f, 1.f, 1.f};
    notifyPanelRebuild();
}

const SpriteFxOp* Widget::uiFxAt(int slot) const
{
    if (slot < 0 || slot >= kMaxUiFx)
    {
        return nullptr;
    }
    return &m_uiFx[slot];
}

void Widget::setUiFxColor(const vector3& tint)
{
    m_uiFxColor = tint;
    notifyPanelRebuild();
}

bool Widget::hasUiFx() const
{
    for (const SpriteFxOp& op : m_uiFx)
    {
        if (op.id != SpriteFx::None && op.amount > 0.f && uiColorFxAllowed(op.id))
        {
            return true;
        }
    }
    return false;
}

SpriteFxBlock Widget::uiFxBlock() const
{
    SpriteFxBlock fx{};
    int count = 0;
    for (const SpriteFxOp& op : m_uiFx)
    {
        if (op.id == SpriteFx::None || op.amount <= 0.f || !uiColorFxAllowed(op.id) || count >= kMaxUiFx)
        {
            continue;
        }
        fx.op[count][0] = static_cast<float>(static_cast<int>(op.id));
        fx.op[count][1] = op.amount;
        fx.op[count][2] = op.speed;
        ++count;
    }
    if (count == 0)
    {
        return fx;
    }
    fx.color[0] = m_uiFxColor.x;
    fx.color[1] = m_uiFxColor.y;
    fx.color[2] = m_uiFxColor.z;
    fx.color[3] = static_cast<float>(count);
    return fx;
}

void Widget::setScale(float s)
{
    const float clamped = std::max(0.01f, s);
    if (scale == clamped)
    {
        return;
    }
    scale = clamped;
    markMoved();
}

void Widget::setSpriteName(const std::string& name)
{
    if (m_spriteName == name)
    {
        return;
    }
    m_spriteName = name;
    markContentDirty();
}


void Widget::setEnabled(bool e)
{
    if (enabled == e)
    {
        return;
    }
    enabled = e;
    // Drop canvas hover/press so mid-press onDrag stops and Button leaves hover/press tint.
    if (!enabled && m_panel)
    {
        if (Canvas* c = m_panel->canvas())
        {
            c->forgetWidget(this);
        }
    }
    onEnabledChanged();
}


namespace
{

// Snap point on canvas (ax,ay) and matching point on widget relative to bottom-left (px,py).
// Returns false for None / unknown (caller should no-op).
bool anchorSnapPoints(
    Anchor anchor,
    float cw,
    float ch,
    float ww,
    float hh,
    float& ax,
    float& ay,
    float& px,
    float& py)
{
    switch (anchor)
    {
    case Anchor::Center:
        ax = cw * 0.5f;
        ay = ch * 0.5f;
        px = ww * 0.5f;
        py = hh * 0.5f;
        return true;
    case Anchor::Left:
        ax = 0.f;
        ay = ch * 0.5f;
        px = 0.f;
        py = hh * 0.5f;
        return true;
    case Anchor::Right:
        ax = cw;
        ay = ch * 0.5f;
        px = ww;
        py = hh * 0.5f;
        return true;
    case Anchor::Top:
        ax = cw * 0.5f;
        ay = ch;
        px = ww * 0.5f;
        py = hh;
        return true;
    case Anchor::Bottom:
        ax = cw * 0.5f;
        ay = 0.f;
        px = ww * 0.5f;
        py = 0.f;
        return true;
    case Anchor::TopLeft:
        ax = 0.f;
        ay = ch;
        px = 0.f;
        py = hh;
        return true;
    case Anchor::TopRight:
        ax = cw;
        ay = ch;
        px = ww;
        py = hh;
        return true;
    case Anchor::BottomLeft:
        ax = 0.f;
        ay = 0.f;
        px = 0.f;
        py = 0.f;
        return true;
    case Anchor::BottomRight:
        ax = cw;
        ay = 0.f;
        px = ww;
        py = 0.f;
        return true;
    case Anchor::None:
    case Anchor::Fill:
    default:
        return false;
    }
}

} // namespace

void computeAnchorOffsets(
    Anchor anchor,
    float x,
    float y,
    float w,
    float h,
    float canvasW,
    float canvasH,
    float& outOx,
    float& outOy)
{
    if (anchor == Anchor::None)
    {
        outOx = 0.f;
        outOy = 0.f;
        return;
    }
    if (anchor == Anchor::Fill)
    {
        // Fill bakes x,y = offsets and w,h = canvas; size edits do not stick.
        outOx = x;
        outOy = y;
        return;
    }

    float ax = 0.f;
    float ay = 0.f;
    float px = 0.f;
    float py = 0.f;
    if (!anchorSnapPoints(anchor, canvasW, canvasH, w, h, ax, ay, px, py))
    {
        outOx = 0.f;
        outOy = 0.f;
        return;
    }
    // applyAnchor: setPosition(ax - px + ox, ay - py + oy)
    outOx = x - ax + px;
    outOy = y - ay + py;
}

void Widget::applyAnchor(float canvasW, float canvasH)
{
    if (anchor == Anchor::None)
    {
        return;
    }

    const float cw = canvasW;
    const float ch = canvasH;
    const float ox = anchorOffsetX;
    const float oy = anchorOffsetY;

    if (anchor == Anchor::Fill)
    {
        setSize(cw, ch);
        setPosition(ox, oy);
        return;
    }

    float ax = 0.f;
    float ay = 0.f;
    float px = 0.f;
    float py = 0.f;
    if (!anchorSnapPoints(anchor, cw, ch, w, h, ax, ay, px, py))
    {
        return;
    }

    setPosition(ax - px + ox, ay - py + oy);
}

void Widget::deriveAnchorOffsets(float canvasW, float canvasH)
{
    computeAnchorOffsets(anchor, x, y, w, h, canvasW, canvasH, anchorOffsetX, anchorOffsetY);
}

void Widget::updateGeometry()
{
    if (!visible)
    {
        return;
    }
    if (m_contentDirty)
    {
        m_geometry.clear();
        onFill(m_geometry);
        ++m_onFillCount;
        // onFill baked this->alpha; multiply by ancestor alphas for finalAlpha.
        if (m_parent)
        {
            const float parentA = m_parent->finalAlpha();
            if (parentA != 1.f)
            {
                for (float& a : m_geometry.alphas)
                {
                    a *= parentA;
                }
            }
        }
        m_contentDirty = false;
        m_movedDirty = true;
    }
    if (m_movedDirty)
    {
        refreshCanvasPose();
        Matrix4 widgetToCanvas = Matrix4::translation({m_canvasX, m_canvasY, 0.f});
        if (scale != 1.f)
        {
            const float cx = w * 0.5f;
            const float cy = h * 0.5f;
            widgetToCanvas = Matrix4::translation({m_canvasX + cx, m_canvasY + cy, 0.f})
                * Matrix4::scale({scale, scale, 1.f})
                * Matrix4::translation({-cx, -cy, 0.f});
        }
        m_geometry.applyTransform(widgetToCanvas);
        m_movedDirty = false;
    }
}

} // namespace mh::ui

