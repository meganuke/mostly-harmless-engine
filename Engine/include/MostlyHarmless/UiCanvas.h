#pragma once

#include "MostlyHarmless/Api.h"
#include "MostlyHarmless/Matrix4.h"
#include "MostlyHarmless/UiPanel.h"
#include "MostlyHarmless/UiTooltip.h"
#include "MostlyHarmless/Vector2.h"

#include <string>
#include <vector>

namespace mh
{
class Input;
class InputRouter;
class RenderSystem;
}

namespace mh::ui
{

// Screen-space UI root. Canvas is Y-up with origin at bottom-left (matches Matrix4::ortho).
// Mouse (SDL, Y-down from top-left) converts via screenToCanvas:
//   cx = mouseX * canvasWidth  / screenW
//   cy = (screenH - mouseY) * referenceHeight / screenH
class MH_API Canvas
{
public:
    Canvas() { m_panel.setCanvas(this); }
    ~Canvas();
    Canvas(const Canvas&) = delete;
    Canvas& operator=(const Canvas&) = delete;
    Canvas(Canvas&& other) noexcept;
    Canvas& operator=(Canvas&& other) noexcept;

    int referenceHeight = 720;
    // When true, Game should release relative mouse (free cursor) for this canvas.
    bool modal = false;
    // Pointer travel in canvas units before a press becomes a drag (cancels click).
    float dragThreshold = 8.f;
    // Seconds of idle hover before Show(widget->tooltip). 0 = immediate.
    float tooltipDelay = 0.5f;

    void setScreen(int pixelW, int pixelH);
    int screenWidth() const { return m_screenW; }
    int screenHeight() const { return m_screenH; }

    // Recompute anchored widget x,y (and w,h for Fill and the Stretch anchors) from current
    // canvas metrics, for a root, and from its parent's size, for a child; and arrange the
    // children of every widget with a layout.
    // Called from setScreen when aspect/size changes, and once after instantiate.
    void applyAnchors();
    // The same for the widgets whose layout went stale, and no others (Widget::layoutStale):
    // a root keeps where it was put unless its own size changed. update() calls it.
    void refreshLayouts();

    float canvasWidth() const;
    float canvasHeight() const { return static_cast<float>(referenceHeight); }
    float canvasScale() const; // screenH / referenceHeight
    Matrix4 projection() const; // ortho in canvas units

    vector2 screenToCanvas(float mouseX, float mouseY) const;

    Panel& panel() { return m_panel; }
    const Panel& panel() const { return m_panel; }

    bool wantsCursor() const { return modal; }

    // One-pointer hover / press / drag / click. Call after setScreen with fresh Input.
    void processPointer(Input& input);
    // Same as processPointer but with canvas-space coords + explicit button (Editor UI Preview Interact).
    void processPointerAt(float canvasX, float canvasY, bool leftDown);
    // Drain text / edit keys into the focused TextInput (call after processPointer).
    void processText(Input& input, float dt);
    // Drop hover/press/focus without firing onClick (e.g. closing a modal while LMB held).
    void cancelPointer();
    // Align edge detection to the current button state (call when re-enabling processPointer).
    void syncPointerButtons(Input& input);
    // Called when a widget leaves the panel so dangling hover/press pointers are cleared.
    void forgetWidget(Widget* w);

    // Gamepad and keyboard navigation. InputRouter runs it on the front modal canvas, after the
    // pointer and the text. The d-pad, the left stick (stepping again while held) and the arrow
    // keys move a selection between the enabled, visible buttons, toggles and sliders, to the
    // nearest in that direction; the first move picks the one at the top left. A on a gamepad,
    // or Return, presses the selection: down while held, a click on release. On a selected
    // slider left and right move its value by Slider::kNavigationStep. The selection shows as
    // the widget's hover. Moving the mouse or pressing its button hands back to the pointer.
    // Nothing moves while a text field has the keys.
    void processNavigation(Input& input, float dt);
    Widget* navigationSelected() const { return m_navSelected; }
    // A behaviour can put the selection somewhere (null clears it). It shows at once.
    void setNavigationSelected(Widget* w);
    bool navigating() const { return m_navActive; }

    Widget* focused() const { return m_focused; }
    void setFocus(Widget* w);
    void blur();
    bool wantsTextInput() const;
    // True after processPointer when the cursor is on an enabled widget, a press is held,
    // or a SoftClip occluder outside the rect is keeping the click.
    bool pointerOverWidget() const
    {
        return m_hovered != nullptr || m_pressed != nullptr || m_clipBlocked;
    }

    void update(float dt = 0.f);
    bool isUpdating() const { return m_updating; }
    // Panel::remove during update is queued and applied after tweens publish "finished".
    void deferRemove(Widget* widget);

    Tooltip& tooltip() { return m_tooltip; }
    const Tooltip& tooltip() const { return m_tooltip; }
    void showTooltip(const std::string& text);
    void hideTooltip();
    void submit(RenderSystem& renderSystem) const;

private:
    Panel m_panel;
    void refreshFaceRaster();

    int m_screenW = 1280;
    int m_screenH = 720;
    // Last height pair applied to TTF faces. 0 forces the first setScreen to run.
    int m_faceScreenH = 0;
    int m_faceRefH = 0;
    // Last canvas size used for applyAnchors (-1 = never baked).
    float m_bakedCanvasW = -1.f;
    float m_bakedCanvasH = -1.f;

    Widget* m_hovered = nullptr;
    Widget* m_pressed = nullptr;
    // SoftClip occluder under the cursor. The widget does not receive the event.
    bool m_clipBlocked = false;
    Widget* m_focused = nullptr;
    bool m_dragging = false;
    bool m_leftWasDown = false;
    float m_pressX = 0.f;
    float m_pressY = 0.f;
    float m_lastX = 0.f;
    float m_lastY = 0.f;
    float m_pointerX = 0.f;
    float m_pointerY = 0.f;

    // Navigation: the selection, whether it has the canvas (not the pointer), A held on it,
    // the stick's held direction and the time to its next step, and where the pointer was
    // when navigation took over.
    Widget* m_navSelected = nullptr;
    bool m_navActive = false;
    bool m_navPressing = false;
    int m_navHeldX = 0;
    int m_navHeldY = 0;
    float m_navRepeat = 0.f;
    float m_navPointerX = 0.f;
    float m_navPointerY = 0.f;
    bool navigable(const Widget* w) const;
    Widget* firstNavigable() const;
    Widget* nearestNavigable(const Widget* from, int dx, int dy) const;
    void selectNavigation(Widget* w);

    bool m_updating = false;
    std::vector<Widget*> m_deferredRemoves;
    Tooltip m_tooltip;
    Widget* m_tooltipHover = nullptr;
    float m_tooltipTimer = 0.f;
    // Hover-settle sample (not press/drag lastXY) so click/drag does not reset delay.
    float m_hoverLastX = 0.f;
    float m_hoverLastY = 0.f;

    void tickTooltip(float dt);
    void attachRouter(InputRouter* router);
    void detachRouter(InputRouter* router);
    void takeRouters(Canvas& other);
    // Routers that hold this address. The destructor clears their slots first.
    std::vector<InputRouter*> m_routers;

    friend class mh::InputRouter;
};

} // namespace mh::ui


