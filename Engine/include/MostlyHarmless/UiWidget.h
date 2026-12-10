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

// Side-snap to the canvas. Baked on canvas metrics change / after instantiate --- not every frame.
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
    Fill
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
    // Bake position (and size for Fill) from canvas bounds + anchorOffset. No-op for None.
    // Parent-relative anchors are not supported: Canvas::applyAnchors skips parented widgets.
    void applyAnchor(float canvasW, float canvasH);
    // Inverse of applyAnchor using current x/y/w/h; no-op for None.
    void deriveAnchorOffsets(float canvasW, float canvasH);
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

} // namespace mh::ui

