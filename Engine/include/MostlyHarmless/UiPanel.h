#pragma once

#include "MostlyHarmless/Api.h"
#include "MostlyHarmless/UiDrawCall.h"
#include "MostlyHarmless/UiWidget.h"
#include "MostlyHarmless/Vector2.h"

#include <vector>

namespace mh::ui
{

class Canvas;

// Axis-aligned clip rect in canvas space (Y-up, origin bottom-left).
struct MH_API ClipAabb
{
    float minX = 0.f;
    float minY = 0.f;
    float maxX = 0.f;
    float maxY = 0.f;

    bool valid() const { return (maxX - minX) > 0.f && (maxY - minY) > 0.f; }

    bool contains(float x, float y) const
    {
        return x >= minX && x <= maxX && y >= minY && y <= maxY;
    }

    // True if widget rect [x,x+w] x [y,y+h] overlaps this AABB (inclusive edges).
    bool intersects(float x, float y, float w, float h) const
    {
        return !(x + w < minX || x > maxX || y + h < minY || y > maxY);
    }
};

class MH_API Panel
{
public:
    Panel() = default;
    Panel(const Panel&) = delete;
    Panel& operator=(const Panel&) = delete;
    Panel(Panel&& other) noexcept;
    Panel& operator=(Panel&& other) noexcept;

    void setCanvas(Canvas* canvas) { m_canvas = canvas; }
    Canvas* canvas() const { return m_canvas; }
    void add(Widget* w);
    void remove(Widget* w);
    void clear();
    void markRebuild() { m_rebuild = true; }
    void update();
    const std::vector<DrawCall>& drawCalls() const { return m_drawCalls; }
    const std::vector<Widget*>& widgets() const { return m_widgets; }

    // SoftClip hard-rect. Default off = full-canvas behaviour.
    bool clipping = false;
    // When clipping is active, a widget outside the rect keeps the click and does not run it.
    // Default off: that click falls through. Editor authoring pick still passes ignoreClip.
    bool clipOcclude = false;
    vector2 clipCenter{};
    vector2 clipSize{};
    vector2 clipOffset{}; // optional AABB nudge; applied in clipAabb(). Scroll uses content setPosition, not clipOffset dual-move.

    ClipAabb clipAabb() const;
    // clipping on and clipSize > 0 on both axes.
    bool clipActive() const;
    // True when clipOcclude should swallow a point outside the rect.
    bool occludesOutside(float x, float y) const;

    // Highest depth among visible, alpha>ε widgets that hitTest.
    // Default requires raycastTarget (Game). ignoreRaycastTarget=true is Editor authoring pick.
    // Tie-break: later insert order wins (stable; matches walk order when depths equal).
    // Panel re-checks visible/finalAlpha/raycastTarget as thin gates; hitTest is the scaled rect.
    // When clipActive() and !ignoreClip, hits outside clipAabb miss unless clipOcclude.
    // clipOcclude still returns the widget so the click is kept. ignoreClip skips the gate.
    Widget* pick(float cx, float cy, bool ignoreRaycastTarget = false, bool ignoreClip = false) const;

    // All hits under (cx,cy), frontmost first (depth desc; equal depth: later insert order first).
    // Same gates as pick; pick() is the first element (or null).
    std::vector<Widget*> pickAll(float cx, float cy, bool ignoreRaycastTarget = false, bool ignoreClip = false) const;

private:
    void rebuildDrawCalls();
    void writeDrawCallMeshes();

    Canvas* m_canvas = nullptr;
    std::vector<Widget*> m_widgets;
    std::vector<DrawCall> m_drawCalls;
    bool m_rebuild = true;
    // Last update's visible flag per widget. A public visible write does not
    // mark geometry dirty, so the draw list would keep the previous quads.
    std::vector<unsigned char> m_drawnVisible;
};

} // namespace mh::ui
