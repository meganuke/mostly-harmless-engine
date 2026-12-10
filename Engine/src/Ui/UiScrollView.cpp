#include "MostlyHarmless/UiScrollView.h"

#include "MostlyHarmless/Log.h"
#include "MostlyHarmless/UiDocument.h"
#include "MostlyHarmless/UiPanel.h"

#include <algorithm>

namespace mh::ui
{

void ScrollView::setMovement(Movement m)
{
    movement = m;
}

void ScrollView::setRestrictWithin(bool v)
{
    restrictWithin = v;
    if (v)
    {
        clampScroll();
        applyToContent();
    }
}

void ScrollView::setContentNames(std::vector<std::string> names)
{
    contentNames = std::move(names);
    m_needRebind = true;
    m_bound.clear();
}

void ScrollView::bind(const Document& doc)
{
    m_bound.clear();
    m_needRebind = false;
    scroll = {};

    if (contentNames.empty())
    {
        return;
    }

    const std::size_t n = std::min(doc.widgets.size(), doc.runtimeWidgets.size());
    for (const std::string& name : contentNames)
    {
        if (name.empty())
        {
            continue;
        }
        Widget* found = nullptr;
        for (std::size_t i = 0; i < n; ++i)
        {
            if (doc.widgets[i].id == name)
            {
                found = doc.runtimeWidgets[i].get();
                break;
            }
        }
        if (!found)
        {
            logError("ui::ScrollView: content id '%s' not found; skipping", name.c_str());
            continue;
        }
        Bound b;
        b.widget = found;
        b.baseX = found->x;
        b.baseY = found->y;
        m_bound.push_back(b);
    }
}

namespace
{

// Union canvas AABB of w and descendants given w's canvas origin (local children compose).
void unionSubtreeCanvasAabb(
    Widget* w,
    float cx,
    float cy,
    float& minX,
    float& minY,
    float& maxX,
    float& maxY)
{
    if (!w)
    {
        return;
    }
    minX = std::min(minX, cx);
    minY = std::min(minY, cy);
    maxX = std::max(maxX, cx + w->w);
    maxY = std::max(maxY, cy + w->h);
    for (Widget* c : w->children())
    {
        if (c)
        {
            unionSubtreeCanvasAabb(c, cx + c->x, cy + c->y, minX, minY, maxX, maxY);
        }
    }
}

} // namespace

void ScrollView::clampScroll()
{
    if (m_bound.empty())
    {
        return;
    }

    // Content bounds at scroll=0: each bound root at base local, plus subtree.
    // Do not also list descendants in content when using a content parent id.
    auto initBoundBox = [](const Bound& b, float& minX, float& minY, float& maxX, float& maxY) {
        float parentCx = 0.f;
        float parentCy = 0.f;
        for (Widget* p = b.widget->parent(); p; p = p->parent())
        {
            parentCx += p->x;
            parentCy += p->y;
        }
        const float cx = parentCx + b.baseX;
        const float cy = parentCy + b.baseY;
        minX = cx;
        minY = cy;
        maxX = cx + b.widget->w;
        maxY = cy + b.widget->h;
        for (Widget* c : b.widget->children())
        {
            if (c)
            {
                unionSubtreeCanvasAabb(c, cx + c->x, cy + c->y, minX, minY, maxX, maxY);
            }
        }
    };

    float contentMinX = 0.f;
    float contentMinY = 0.f;
    float contentMaxX = 0.f;
    float contentMaxY = 0.f;
    initBoundBox(m_bound[0], contentMinX, contentMinY, contentMaxX, contentMaxY);
    for (std::size_t i = 1; i < m_bound.size(); ++i)
    {
        float minX = 0.f;
        float minY = 0.f;
        float maxX = 0.f;
        float maxY = 0.f;
        initBoundBox(m_bound[i], minX, minY, maxX, maxY);
        contentMinX = std::min(contentMinX, minX);
        contentMinY = std::min(contentMinY, minY);
        contentMaxX = std::max(contentMaxX, maxX);
        contentMaxY = std::max(contentMaxY, maxY);
    }

    // Content bounds above are canvas-space (sum of ancestor locals). The
    // scroll view's own x,y are local once it has a parent.
    float originX = x;
    float originY = y;
    for (Widget* ancestor = parent(); ancestor; ancestor = ancestor->parent())
    {
        originX += ancestor->x;
        originY += ancestor->y;
    }
    float clipMinX = originX;
    float clipMinY = originY;
    float clipMaxX = originX + w;
    float clipMaxY = originY + h;
    if (panel() && panel()->clipActive())
    {
        const ClipAabb aabb = panel()->clipAabb();
        clipMinX = aabb.minX;
        clipMinY = aabb.minY;
        clipMaxX = aabb.maxX;
        clipMaxY = aabb.maxY;
    }
    else if (!m_warnedNoSoftClip)
    {
        logWarn(
            "ui::ScrollView: SoftClip is off; clamping against ScrollView AABB. "
            "Enable Panel clipping for a fixed viewport hole.");
        m_warnedNoSoftClip = true;
    }

    auto clampAxis = [](float& scrollV, float clipMin, float clipMax, float contentMin, float contentMax) {
        const float minScroll = clipMax - contentMax;
        const float maxScroll = clipMin - contentMin;
        if (minScroll > maxScroll)
        {
            // Content fits the viewport: keep authored base (scroll 0), do not recenter.
            scrollV = 0.f;
        }
        else
        {
            scrollV = std::clamp(scrollV, minScroll, maxScroll);
        }
    };

    if (movement == Movement::Vertical)
    {
        scroll.x = 0.f;
        clampAxis(scroll.y, clipMinY, clipMaxY, contentMinY, contentMaxY);
    }
    else if (movement == Movement::Horizontal)
    {
        scroll.y = 0.f;
        clampAxis(scroll.x, clipMinX, clipMaxX, contentMinX, contentMaxX);
    }
    else
    {
        clampAxis(scroll.x, clipMinX, clipMaxX, contentMinX, contentMaxX);
        clampAxis(scroll.y, clipMinY, clipMaxY, contentMinY, contentMaxY);
    }
}

void ScrollView::noteContentPose(Widget* moved)
{
    if (!moved)
    {
        return;
    }
    for (Bound& b : m_bound)
    {
        if (b.widget == moved)
        {
            b.baseX = moved->x - scroll.x;
            b.baseY = moved->y - scroll.y;
        }
    }
}

void ScrollView::applyToContent()
{
    // setPosition on each bound root; descendants follow via canvas compose.
    for (const Bound& b : m_bound)
    {
        if (b.widget)
        {
            b.widget->setPosition(b.baseX + scroll.x, b.baseY + scroll.y);
        }
    }
}

void ScrollView::onDrag(float dx, float dy)
{
    if (m_needRebind || m_bound.empty())
    {
        return;
    }

    float adx = dx;
    float ady = dy;
    if (movement == Movement::Vertical)
    {
        adx = 0.f;
        scroll.x = 0.f;
    }
    else if (movement == Movement::Horizontal)
    {
        ady = 0.f;
        scroll.y = 0.f;
    }

    if (adx == 0.f && ady == 0.f)
    {
        return;
    }

    scroll.x += adx;
    scroll.y += ady;
    if (restrictWithin)
    {
        clampScroll();
    }
    else if (movement == Movement::Vertical)
    {
        scroll.x = 0.f;
    }
    else if (movement == Movement::Horizontal)
    {
        scroll.y = 0.f;
    }
    applyToContent();
}

} // namespace mh::ui
