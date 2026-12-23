#pragma once

#include "MostlyHarmless/Api.h"
#include "MostlyHarmless/EventBus.h"
#include "MostlyHarmless/RenderSystem.h"
#include "MostlyHarmless/Sprite.h"
#include "MostlyHarmless/UiGeometry.h"
#include "MostlyHarmless/UiTween.h"
#include "MostlyHarmless/Vector3.h"

#include <cstdint>
#include <string>
#include <vector>

namespace mh
{
class Texture;
}

namespace mh::ui
{

class Atlas;
class Panel;

// True for none and the color-only effects that do not read a neighbor texel.
MH_API bool uiColorFxAllowed(SpriteFx id);

// Side-snap to the parent widget, or to the canvas for a root. Baked when the canvas
// metrics change, after instantiate, and when the parent's size changes (Canvas::update).
enum class Anchor : std::uint8_t
{
    None = 0,
    Center,
    Left,
    Right,
    Top,
    Bottom,
    TopLeft,
    TopRight,
    BottomLeft,
    BottomRight,
    // The parent's size, less Widget::anchorMargin.
    Fill,
    // As wide as the parent less the left and right margins, held to its top or bottom.
    StretchTop,
    StretchBottom,
    // As tall as the parent less the bottom and top margins, held to its left or right.
    StretchLeft,
    StretchRight
};

// How a widget arranges the children it holds (Widget::layout). A child that is not
// visible, or that has an anchor of its own, is left out of it.
enum class Layout : std::uint8_t
{
    None = 0,
    // One after another from the left.
    Row,
    // One under another from the top.
    Column,
    // Rows of Widget::layoutColumns cells from the top left, every cell as large as the
    // largest child.
    Grid
};

// Where a child goes across a row (Start is the top) or a column (Start is the left), and
// inside its cell of a grid (Start is the top left). Stretch gives it the whole of it.
enum class LayoutAlign : std::uint8_t
{
    Start = 0,
    Center,
    End,
    Stretch
};

// Scene2D-shaped parent tree. x,y are local to parent's bottom-left when parented;
// canvas-absolute when root. Panel stays flat for batch / SoftClip / pick. Not Scene3D Node.
class MH_API Widget
{
public:
    virtual ~Widget();

    int depth = 0;
    // Local pose when parented; canvas-absolute when root (parent()==nullptr).
    float x = 0.f;
    float y = 0.f;
    float w = 100.f;
    float h = 100.f;
    float alpha = 1.f;
    // Uniform draw scale about the widget center. SoftClip and hitTest use it.
    float scale = 1.f;
    vector3 color{1.f, 1.f, 1.f};
    Atlas* atlas = nullptr;
    Texture* texture = nullptr; // used when atlas is null
    bool visible = true;
    bool raycastTarget = true;
    // When false, Canvas skips hover/press/click; Button shows disabled visual.
    bool enabled = true;
    // Hover tip string. Empty = no tooltip.
    std::string tooltip;
    // A key into the project's language files (Localization.h). When set, the tip is that key's
    // text in the current language; tooltip shows when no language has the key.
    std::string tooltipKey;
    // What the tip shows: tooltipKey's text, else tooltip.
    std::string tooltipText() const;
    Anchor anchor = Anchor::None;
    float anchorOffsetX = 0.f;
    float anchorOffsetY = 0.f;
    // What Fill and the Stretch anchors leave free at each side of the parent: left, bottom,
    // right, top.
    float anchorMargin[4] = {0.f, 0.f, 0.f, 0.f};

    // How the children are arranged. The canvas arranges them when the document is made,
    // and again whenever what it depends on changes: this widget's size, a child added,
    // taken away, shown, hidden or resized, or one of these fields.
    Layout layout = Layout::None;
    // Between one child and the next.
    float layoutSpacing = 0.f;
    // Between this widget's edges and its children: left, bottom, right, top.
    float layoutPadding[4] = {0.f, 0.f, 0.f, 0.f};
    LayoutAlign layoutAlign = LayoutAlign::Start;
    // Grid: cells in a row.
    int layoutColumns = 2;
    // The widget takes the size its children need, padding included.
    bool layoutFit = false;

    virtual void onFill(Geometry& g) = 0;
    // Scaled rect in canvas space, about the widget center. ignoreRaycastTarget still hits decorative widgets.
    virtual bool hitTest(float cx, float cy, bool ignoreRaycastTarget = false) const;
    // Canvas AABB of what this widget draws. SoftClip cull uses it. Scale is about the center.
    virtual void visualRect(float& outX, float& outY, float& outW, float& outH) const;

    // Pointer events. Defaults are no-ops.
    virtual void onHover(bool /*enter*/) {}
    virtual void onPress(bool /*down*/) {}
    virtual void onClick() {}
    virtual void onDrag(float /*dx*/, float /*dy*/) {}
    // ScrollView overrides this so a position tween updates the drag base instead of fighting it.
    virtual void noteContentPose(Widget* /*moved*/) {}

    // Keyboard focus. Default: no focus / no SDL text input.
    virtual bool acceptsFocus() const { return false; }
    virtual bool wantsTextInput() const { return false; }
    virtual void onFocusChanged(bool /*focused*/) {}
    // Gamepad and keyboard navigation (Canvas::processNavigation): true for what the selection
    // can land on. Button, Toggle and Slider say yes.
    virtual bool acceptsNavigation() const { return false; }


    // Filled by Canvas::processPointer before event callbacks (canvas space).
    float eventX = 0.f;
    float eventY = 0.f;

    Texture* batchTexture() const;
    Geometry& geometry() { return m_geometry; }
    const Geometry& geometry() const { return m_geometry; }

    void setPosition(float nx, float ny);
    void setSize(float nw, float nh);
    // Bake position (and size for Fill and the Stretch anchors) from the size of what the
    // widget is anchored to, the parent's or the canvas's, + anchorOffset. No-op for None.
    void applyAnchor(float parentW, float parentH);
    // Inverse of applyAnchor using current x/y/w/h; no-op for None.
    void deriveAnchorOffsets(float parentW, float parentH);
    // The layout of this widget and of everything under it, in two steps. sizeToChildren
    // gives every widget that fits its children their size, the deepest first.
    // arrangeChildren places the children each layout arranges and anchors the others to
    // their parent, from this widget down; with `all` false only the widgets whose layout
    // went stale are done again. Canvas::applyAnchors and Canvas::update call both.
    void sizeToChildren();
    void arrangeChildren(bool all = true);
    // Whether what this widget's layout and its children's anchors depend on changed since
    // they were last arranged.
    bool layoutStale() const;
    void setDepth(int d);
    void setAtlas(Atlas* a);
    void setTexture(Texture* t);
    void setColor(const vector3& c);
    void setAlpha(float a);

    // Color-only effects. Same ids as a world sprite. A disallowed id changes nothing.
    // The panel rebuilds its draw list so a different stack is not batched with another.
    static constexpr int kMaxUiFx = Sprite::kMaxSpriteFx;
    bool setUiFx(int slot, SpriteFx id, float amount, float speed);
    void clearUiFx();
    const SpriteFxOp* uiFxAt(int slot) const;
    void setUiFxColor(const vector3& tint);
    const vector3& uiFxColor() const { return m_uiFxColor; }
    bool hasUiFx() const;
    // Live ops only. Count 0 leaves the default white block so plain widgets still batch.
    SpriteFxBlock uiFxBlock() const;
    void setScale(float s);
    void setSpriteName(const std::string& name); // for SpriteWidget; marks content dirty
    // Prefer over writing enabled: clears canvas hover/press for this widget and notifies subclasses.
    void setEnabled(bool e);

    void markContentDirty();
    void markMoved();
    // markMoved on self and every descendant (canvas cache refresh).
    void markMovedCascade();
    bool contentDirty() const { return m_contentDirty; }
    bool movedDirty() const { return m_movedDirty; }
    bool needsGeometryUpdate() const { return m_contentDirty || m_movedDirty; }

    // Called by Panel before needsGeometryUpdate (e.g. Font atlas serial -> content dirty).
    virtual void prepareGeometryUpdate() {}

    void updateGeometry();
    std::uint32_t onFillCount() const { return m_onFillCount; }
    void resetOnFillCount() { m_onFillCount = 0; }

    void setPanel(Panel* panel) { m_panel = panel; }
    Panel* panel() const { return m_panel; }

    EventBus& local() { return m_local; }
    const EventBus& local() const { return m_local; }
    std::vector<Tween>& tweens() { return m_tweens; }
    const std::vector<Tween>& tweens() const { return m_tweens; }
    // True when every Once tween has stopped and at least one Once tween ended this tick.
    bool updateTweens(float dt);

    Widget* parent() const { return m_parent; }
    const std::vector<Widget*>& children() const { return m_children; }
    // Unlink from old parent, append to new (or become root if p==nullptr). Rejects cycles.
    // Cascades markMoved; marks panel rebuild when membership of a panel tree changes.
    void setParent(Widget* p);

    // Composed canvas origin (bottom-left). Updated in refreshCanvasPose / updateGeometry.
    float canvasX() const { return m_canvasX; }
    float canvasY() const { return m_canvasY; }
    // parent.finalAlpha * alpha (roots: alpha). Used to scale verts after onFill when parented.
    float finalAlpha() const;

protected:
    friend class Panel;
    // Button overrides to syncVisual after enable changes.
    virtual void onEnabledChanged() {}
    bool hitGates(bool ignoreRaycastTarget) const;
    // Inverse of the draw scale about the center. False when the factor is ~0.
    bool canvasToLocal(float cx, float cy, float& outX, float& outY) const;
    void localToCanvas(float lx, float ly, float& outX, float& outY) const;
    Geometry m_geometry;
    bool m_contentDirty = true;
    bool m_movedDirty = true;
    std::uint32_t m_onFillCount = 0;
    Panel* m_panel = nullptr;
    EventBus m_local;
    std::vector<Tween> m_tweens;
    std::string m_spriteName; // shared storage for sprite widgets

    Widget* m_parent = nullptr;
    std::vector<Widget*> m_children;
    float m_canvasX = 0.f;
    float m_canvasY = 0.f;
    SpriteFxOp m_uiFx[kMaxUiFx]{};
    vector3 m_uiFxColor{1.f, 1.f, 1.f};
    // What the children were last arranged for (layoutStale). 0: never.
    std::uint64_t m_layoutSeen = 0;

    std::uint64_t layoutSignature() const;
    void notifyPanelRebuild();
    void refreshCanvasPose();
    void markContentDirtyCascade();
};

// Inverse of Widget::applyAnchor: offsets that reproduce (x,y) given canvas metrics.
// Fill: outOx/outOy = (x,y); size is always canvas on bake (callers may ignore w/h).
MH_API void computeAnchorOffsets(
    Anchor anchor,
    float x,
    float y,
    float w,
    float h,
    float canvasW,
    float canvasH,
    float& outOx,
    float& outOy);
// The same against a parent's size, with the margins Fill and the Stretch anchors leave
// free (left, bottom, right, top).
MH_API void computeAnchorOffsets(
    Anchor anchor,
    float x,
    float y,
    float w,
    float h,
    float parentW,
    float parentH,
    const float margin[4],
    float& outOx,
    float& outOy);

// A widget that draws nothing and is never picked: something to hold other widgets, lay
// them out and move them together.
class MH_API Group : public Widget
{
public:
    void onFill(Geometry& g) override;
    bool hitTest(float cx, float cy, bool ignoreRaycastTarget = false) const override;
};

} // namespace mh::ui

