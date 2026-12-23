#include "MostlyHarmless/UiCanvas.h"
#include "MostlyHarmless/UiTooltip.h"

#include "MostlyHarmless/Input.h"
#include "MostlyHarmless/InputRouter.h"
#include "MostlyHarmless/UiInput.h"
#include "MostlyHarmless/UiLabel.h"
#include "MostlyHarmless/UiSlider.h"
#include "MostlyHarmless/RenderSystem.h"
#include "MostlyHarmless/UiDrawCall.h"

#include <algorithm>
#include <cmath>
#include <string>
#include <utility>

namespace mh::ui
{

Canvas::~Canvas()
{
    std::vector<InputRouter*> routers;
    routers.swap(m_routers);
    for (InputRouter* router : routers)
    {
        if (router)
        {
            router->eraseSlots(this);
        }
    }
}

Canvas::Canvas(Canvas&& other) noexcept
    : referenceHeight(other.referenceHeight)
    , modal(other.modal)
    , dragThreshold(other.dragThreshold)
    , tooltipDelay(other.tooltipDelay)
    , m_panel(std::move(other.m_panel))
    , m_tooltip(std::move(other.m_tooltip))
    , m_screenW(other.m_screenW)
    , m_screenH(other.m_screenH)
    , m_faceScreenH(other.m_faceScreenH)
    , m_faceRefH(other.m_faceRefH)
    , m_bakedCanvasW(other.m_bakedCanvasW)
    , m_bakedCanvasH(other.m_bakedCanvasH)
{
    m_panel.setCanvas(this);
    other.m_panel.setCanvas(nullptr);
    // Panel move retargets widget Panel*; Tooltip still held other.m_panel*.
    m_tooltip.retargetPanel(m_panel);
    takeRouters(other);
}

Canvas& Canvas::operator=(Canvas&& other) noexcept
{
    if (this != &other)
    {
        referenceHeight = other.referenceHeight;
        modal = other.modal;
        dragThreshold = other.dragThreshold;
        tooltipDelay = other.tooltipDelay;
        m_panel = std::move(other.m_panel);
        m_tooltip = std::move(other.m_tooltip);
        m_screenW = other.m_screenW;
        m_screenH = other.m_screenH;
        m_faceScreenH = other.m_faceScreenH;
        m_faceRefH = other.m_faceRefH;
        m_bakedCanvasW = other.m_bakedCanvasW;
        m_bakedCanvasH = other.m_bakedCanvasH;
        m_panel.setCanvas(this);
        other.m_panel.setCanvas(nullptr);
        m_tooltip.retargetPanel(m_panel);
        takeRouters(other);
        cancelPointer();
    }
    return *this;
}

void Canvas::attachRouter(InputRouter* router)
{
    if (!router)
    {
        return;
    }
    for (InputRouter* existing : m_routers)
    {
        if (existing == router)
        {
            return;
        }
    }
    m_routers.push_back(router);
}

void Canvas::detachRouter(InputRouter* router)
{
    m_routers.erase(std::remove(m_routers.begin(), m_routers.end(), router), m_routers.end());
}

void Canvas::takeRouters(Canvas& other)
{
    for (InputRouter* router : other.m_routers)
    {
        if (!router)
        {
            continue;
        }
        router->retarget(&other, this);
        bool found = false;
        for (InputRouter* existing : m_routers)
        {
            if (existing == router)
            {
                found = true;
                break;
            }
        }
        if (!found)
        {
            m_routers.push_back(router);
        }
    }
    other.m_routers.clear();
}

void Canvas::refreshFaceRaster()
{
    const float scale = canvasScale();
    auto scaleFont = [scale](Font* font) {
        if (font)
        {
            font->applyScreenScale(scale);
        }
    };
    for (Widget* widget : m_panel.widgets())
    {
        if (!widget)
        {
            continue;
        }
        if (auto* label = dynamic_cast<Label*>(widget))
        {
            scaleFont(label->font());
        }
        else if (auto* field = dynamic_cast<TextInput*>(widget))
        {
            scaleFont(field->font());
        }
    }
    scaleFont(m_tooltip.font());
}

void Canvas::setScreen(int pixelW, int pixelH)
{
    m_screenW = std::max(1, pixelW);
    m_screenH = std::max(1, pixelH);
    // Detect aspect / referenceHeight-driven canvas metric changes (not every identical call).
    const float cw = canvasWidth();
    const float ch = canvasHeight();
    if (cw != m_bakedCanvasW || ch != m_bakedCanvasH)
    {
        applyAnchors();
    }
    // Height sets the face raster. Width alone keeps the same texels.
    if (m_screenH != m_faceScreenH || referenceHeight != m_faceRefH)
    {
        refreshFaceRaster();
        m_faceScreenH = m_screenH;
        m_faceRefH = referenceHeight;
    }
}

void Canvas::applyAnchors()
{
    const float cw = canvasWidth();
    const float ch = canvasHeight();
    // A root is anchored to the canvas, and a child to its parent. A widget that fits its
    // children has its size before it is anchored, and gives it to the children it anchors.
    const std::vector<Widget*> widgets = m_panel.widgets();
    for (Widget* w : widgets)
    {
        if (w && w->parent() == nullptr)
        {
            w->sizeToChildren();
        }
    }
    for (Widget* w : widgets)
    {
        if (w && w->parent() == nullptr)
        {
            w->applyAnchor(cw, ch);
            w->arrangeChildren(true);
        }
    }
    m_bakedCanvasW = cw;
    m_bakedCanvasH = ch;
}

void Canvas::refreshLayouts()
{
    const std::vector<Widget*>& listed = m_panel.widgets();
    bool stale = false;
    for (const Widget* w : listed)
    {
        if (w && w->layoutStale())
        {
            stale = true;
            break;
        }
    }
    if (!stale)
    {
        return;
    }
    const float cw = canvasWidth();
    const float ch = canvasHeight();
    const std::vector<Widget*> widgets = listed;
    for (Widget* w : widgets)
    {
        if (!w || w->parent() != nullptr)
        {
            continue;
        }
        const float beforeW = w->w;
        const float beforeH = w->h;
        w->sizeToChildren();
        // A root that took another size is anchored again; one that did not stays where it
        // is, wherever the game moved it.
        if (w->w != beforeW || w->h != beforeH)
        {
            w->applyAnchor(cw, ch);
        }
        w->arrangeChildren(false);
    }
}

float Canvas::canvasScale() const
{
    return static_cast<float>(m_screenH) / static_cast<float>(std::max(1, referenceHeight));
}

float Canvas::canvasWidth() const
{
    const float aspect = static_cast<float>(m_screenW) / static_cast<float>(std::max(1, m_screenH));
    return static_cast<float>(referenceHeight) * aspect;
}

Matrix4 Canvas::projection() const
{
    // Y-up, origin bottom-left in canvas units.
    return Matrix4::ortho(0.f, canvasWidth(), 0.f, canvasHeight(), -1.f, 1.f);
}

vector2 Canvas::screenToCanvas(float mouseX, float mouseY) const
{
    const float sw = static_cast<float>(std::max(1, m_screenW));
    const float sh = static_cast<float>(std::max(1, m_screenH));
    const float cx = mouseX * canvasWidth() / sw;
    const float cy = (sh - mouseY) * static_cast<float>(referenceHeight) / sh;
    return {cx, cy};
}


void Canvas::setFocus(Widget* w)
{
    if (m_focused == w)
    {
        return;
    }
    if (m_focused)
    {
        m_focused->onFocusChanged(false);
    }
    m_focused = w;
    if (m_focused)
    {
        m_focused->onFocusChanged(true);
    }
}

void Canvas::blur()
{
    setFocus(nullptr);
}

bool Canvas::wantsTextInput() const
{
    return m_focused && m_focused->wantsTextInput();
}

void Canvas::processText(Input& input, float dt)
{
    if (input.wasPressed(Key::Escape) && m_focused)
    {
        blur();
        return;
    }
    if (auto* field = dynamic_cast<TextInput*>(m_focused))
    {
        field->processText(input, dt);
    }
    else if (m_focused == nullptr)
    {
        // Drop unused text so it does not leak into a later focus.
        std::string discard;
        input.drainText(discard);
    }
}

namespace
{

// Seconds a held stick direction waits before it steps again, and then between steps.
constexpr float kNavigationFirstRepeat = 0.4f;
constexpr float kNavigationRepeat = 0.12f;

void widgetCenter(const Widget* w, float& cx, float& cy)
{
    float x = 0.f;
    float y = 0.f;
    float width = 0.f;
    float height = 0.f;
    w->visualRect(x, y, width, height);
    cx = x + width * 0.5f;
    cy = y + height * 0.5f;
}

} // namespace

bool Canvas::navigable(const Widget* w) const
{
    if (!w || !w->acceptsNavigation() || !w->enabled || w->finalAlpha() <= 0.01f)
    {
        return false;
    }
    for (const Widget* up = w; up; up = up->parent())
    {
        if (!up->visible)
        {
            return false;
        }
    }
    const std::vector<Widget*>& all = m_panel.widgets();
    return std::find(all.begin(), all.end(), w) != all.end();
}

Widget* Canvas::firstNavigable() const
{
    // The top left: the highest top edge (the canvas is Y-up), then the leftmost.
    Widget* best = nullptr;
    float bestTop = 0.f;
    float bestLeft = 0.f;
    for (Widget* w : m_panel.widgets())
    {
        if (!navigable(w))
        {
            continue;
        }
        float x = 0.f;
        float y = 0.f;
        float width = 0.f;
        float height = 0.f;
        w->visualRect(x, y, width, height);
        const float top = y + height;
        if (!best || top > bestTop + 0.5f || (std::fabs(top - bestTop) <= 0.5f && x < bestLeft))
        {
            best = w;
            bestTop = top;
            bestLeft = x;
        }
    }
    return best;
}

Widget* Canvas::nearestNavigable(const Widget* from, int dx, int dy) const
{
    float fx = 0.f;
    float fy = 0.f;
    widgetCenter(from, fx, fy);
    Widget* best = nullptr;
    float bestScore = 0.f;
    for (Widget* w : m_panel.widgets())
    {
        if (w == from || !navigable(w))
        {
            continue;
        }
        float cx = 0.f;
        float cy = 0.f;
        widgetCenter(w, cx, cy);
        const float along = dx != 0 ? (cx - fx) * static_cast<float>(dx) : (cy - fy) * static_cast<float>(dy);
        const float across = dx != 0 ? std::fabs(cy - fy) : std::fabs(cx - fx);
        if (along <= 0.5f)
        {
            continue;
        }
        // Straight ahead first: a step to the side costs twice a step forward.
        const float score = along + across * 2.f;
        if (!best || score < bestScore)
        {
            best = w;
            bestScore = score;
        }
    }
    return best;
}

void Canvas::selectNavigation(Widget* w)
{
    if (w == m_navSelected)
    {
        return;
    }
    if (m_navSelected)
    {
        if (m_navPressing)
        {
            // Moving away lets go without a click.
            m_navSelected->onPress(false);
            m_navPressing = false;
        }
        if (m_navSelected != m_hovered)
        {
            m_navSelected->onHover(false);
        }
    }
    m_navSelected = w;
    if (m_navSelected)
    {
        m_navSelected->onHover(true);
    }
}

void Canvas::setNavigationSelected(Widget* w)
{
    if (w && !navigable(w))
    {
        return;
    }
    if (w && !m_navActive)
    {
        m_navActive = true;
        m_navPointerX = m_pointerX;
        m_navPointerY = m_pointerY;
        if (m_hovered && m_hovered != w)
        {
            m_hovered->onHover(false);
        }
        m_hovered = nullptr;
    }
    selectNavigation(w);
    if (!w)
    {
        m_navActive = false;
    }
}

void Canvas::processNavigation(Input& input, float dt)
{
    if (wantsTextInput())
    {
        return;
    }
    if (m_navSelected && !navigable(m_navSelected))
    {
        selectNavigation(nullptr);
    }

    // Edges of the d-pad and the arrows.
    int dx = 0;
    int dy = 0;
    if (input.wasGamepadPressed(GamepadButton::DpadUp) || input.wasPressed(Key::Up))
    {
        dy = 1;
    }
    else if (input.wasGamepadPressed(GamepadButton::DpadDown) || input.wasPressed(Key::Down))
    {
        dy = -1;
    }
    else if (input.wasGamepadPressed(GamepadButton::DpadLeft) || input.wasPressed(Key::Left))
    {
        dx = -1;
    }
    else if (input.wasGamepadPressed(GamepadButton::DpadRight) || input.wasPressed(Key::Right))
    {
        dx = 1;
    }
    // The left stick: one step when it is pushed, then again while it is held. The axis it
    // leans on most decides, so a diagonal does not step twice.
    const float sx = input.gamepadAxisDeadzoned(GamepadAxis::LeftX);
    const float sy = input.gamepadAxisDeadzoned(GamepadAxis::LeftY);
    int heldX = 0;
    int heldY = 0;
    if (std::fabs(sx) >= std::fabs(sy))
    {
        heldX = sx >= kGamepadPressThreshold ? 1 : (sx <= -kGamepadPressThreshold ? -1 : 0);
    }
    else
    {
        heldY = sy >= kGamepadPressThreshold ? 1 : (sy <= -kGamepadPressThreshold ? -1 : 0);
    }
    if (heldX != m_navHeldX || heldY != m_navHeldY)
    {
        m_navHeldX = heldX;
        m_navHeldY = heldY;
        m_navRepeat = kNavigationFirstRepeat;
        if ((heldX != 0 || heldY != 0) && dx == 0 && dy == 0)
        {
            dx = heldX;
            dy = heldY;
        }
    }
    else if (heldX != 0 || heldY != 0)
    {
        m_navRepeat -= dt;
        if (m_navRepeat <= 0.f)
        {
            m_navRepeat = kNavigationRepeat;
            if (dx == 0 && dy == 0)
            {
                dx = heldX;
                dy = heldY;
            }
        }
    }

    const bool submitPressed = input.wasGamepadPressed(GamepadButton::A) || input.wasPressed(Key::Return);
    const bool submitDown = input.isGamepadDown(GamepadButton::A) || input.isDown(Key::Return);
    bool justSelected = false;
    if (dx != 0 || dy != 0 || submitPressed)
    {
        if (!m_navActive)
        {
            // Navigation takes over from the pointer until it moves again.
            m_navActive = true;
            m_navPointerX = m_pointerX;
            m_navPointerY = m_pointerY;
            if (m_hovered && m_hovered != m_navSelected)
            {
                m_hovered->onHover(false);
            }
            m_hovered = nullptr;
            if (m_navSelected)
            {
                m_navSelected->onHover(true);
            }
        }
        if (!m_navSelected)
        {
            // The first move, or a press with nothing selected, only selects.
            selectNavigation(firstNavigable());
            justSelected = true;
        }
        else if (dx != 0 || dy != 0)
        {
            Slider* slider = dynamic_cast<Slider*>(m_navSelected);
            if (slider && dx != 0)
            {
                slider->setValue(slider->value + Slider::kNavigationStep * static_cast<float>(dx), true);
            }
            else if (Widget* next = nearestNavigable(m_navSelected, dx, dy))
            {
                selectNavigation(next);
            }
        }
    }

    // A press on the selection: down while A or Return is held, a click on release. A slider
    // is moved, not pressed: its press reads the pointer's place.
    if (m_navActive && m_navSelected && !justSelected && !dynamic_cast<Slider*>(m_navSelected))
    {
        if (submitPressed && !m_navPressing)
        {
            m_navPressing = true;
            m_navSelected->onPress(true);
        }
        else if (m_navPressing && !submitDown)
        {
            m_navPressing = false;
            Widget* clicked = m_navSelected;
            clicked->onPress(false);
            clicked->onClick();
        }
    }
    else if (m_navPressing && !submitDown)
    {
        m_navPressing = false;
    }
}

void Canvas::processPointer(Input& input)
{
    const vector2 pos = screenToCanvas(input.mouseX(), input.mouseY());
    processPointerAt(pos.x, pos.y, input.isMouseDown(MouseButton::Left));
}

void Canvas::processPointerAt(float canvasX, float canvasY, bool leftDown)
{
    const float cx = canvasX;
    const float cy = canvasY;
    // While navigation has the canvas, a pointer that stays put and a button that does not
    // change leave it alone; anything else hands back to the pointer.
    if (m_navActive)
    {
        const bool still = cx == m_navPointerX && cy == m_navPointerY && leftDown == m_leftWasDown;
        if (still)
        {
            return;
        }
        m_navActive = false;
        if (m_navPressing && m_navSelected)
        {
            m_navSelected->onPress(false);
        }
        m_navPressing = false;
        if (m_navSelected)
        {
            m_navSelected->onHover(false);
            m_navSelected = nullptr;
        }
    }
    m_pointerX = cx;
    m_pointerY = cy;
    m_tooltip.setPointer(cx, cy);
    Widget* underRaw = m_panel.pick(cx, cy);
    // Outside the SoftClip, clipOcclude keeps the click and does not run the widget.
    // Disabled widgets are found by pick and also do not receive hover/press/click.
    m_clipBlocked = underRaw != nullptr && m_panel.occludesOutside(cx, cy);
    Widget* under = (underRaw && underRaw->enabled && !m_clipBlocked) ? underRaw : nullptr;

    auto stamp = [&](Widget* w) {
        if (w)
        {
            w->eventX = cx;
            w->eventY = cy;
        }
    };

    const bool leftPressed = leftDown && !m_leftWasDown;
    const bool leftReleased = !leftDown && m_leftWasDown;

    // Hover enter/leave when not pressed. Hover runs only while idle.
    if (!m_pressed)
    {
        if (under != m_hovered)
        {
            if (m_hovered)
            {
                stamp(m_hovered);
                m_hovered->onHover(false);
            }
            m_hovered = under;
            if (m_hovered)
            {
                stamp(m_hovered);
                m_hovered->onHover(true);
            }
        }
    }

    if (leftPressed)
    {
        if (m_pressed && m_pressed != under)
        {
            stamp(m_pressed);
            m_pressed->onPress(false);
        }
        m_pressed = under;
        m_dragging = false;
        m_pressX = cx;
        m_pressY = cy;
        m_lastX = cx;
        m_lastY = cy;
        if (m_pressed)
        {
            stamp(m_pressed);
            m_pressed->onPress(true);
            if (m_pressed->acceptsFocus())
            {
                setFocus(m_pressed);
            }
            else
            {
                blur();
            }
        }
        else
        {
            blur();
        }
    }

    if (m_pressed && leftDown)
    {
        const float dx = cx - m_lastX;
        const float dy = cy - m_lastY;
        if (!m_dragging)
        {
            const float ox = cx - m_pressX;
            const float oy = cy - m_pressY;
            if ((ox * ox + oy * oy) >= (dragThreshold * dragThreshold))
            {
                m_dragging = true; // past threshold: release will not click
            }
        }
        // Deliver drag deltas whenever the pointer moves while pressed (sliders need
        // this before the click-cancel threshold). Click is still cancelled only if
        // m_dragging became true.
        if (dx != 0.f || dy != 0.f)
        {
            stamp(m_pressed);
            m_pressed->onDrag(dx, dy);
        }
        m_lastX = cx;
        m_lastY = cy;
    }

    if (leftReleased)
    {
        Widget* released = m_pressed;
        const bool click = released && released == under && !m_dragging;
        if (released)
        {
            stamp(released);
            released->onPress(false);
        }
        m_pressed = nullptr;
        m_dragging = false;
        if (click)
        {
            stamp(released);
            released->onClick();
        }
        // Refresh hover after release.
        if (under != m_hovered)
        {
            if (m_hovered)
            {
                stamp(m_hovered);
                m_hovered->onHover(false);
            }
            m_hovered = under;
            if (m_hovered)
            {
                stamp(m_hovered);
                m_hovered->onHover(true);
            }
        }
    }

    m_leftWasDown = leftDown;
}



void Canvas::cancelPointer()
{
    m_tooltip.hideImmediate();
    m_tooltipTimer = tooltipDelay;
    m_tooltipHover = nullptr;
    if (m_pressed)
    {
        m_pressed->onPress(false);
        m_pressed = nullptr;
    }
    if (m_hovered)
    {
        m_hovered->onHover(false);
        m_hovered = nullptr;
    }
    if (m_navSelected)
    {
        if (m_navPressing)
        {
            m_navSelected->onPress(false);
        }
        m_navSelected->onHover(false);
        m_navSelected = nullptr;
    }
    m_navActive = false;
    m_navPressing = false;
    m_dragging = false;
    m_clipBlocked = false;
    // Also drop focus so a cancelled modal/pointer cannot leave TextInput trapping keys.
    blur();
}

void Canvas::syncPointerButtons(Input& input)
{
    m_leftWasDown = input.isMouseDown(MouseButton::Left);
}

void Canvas::forgetWidget(Widget* w)
{
    if (!w)
    {
        return;
    }
    if (m_pressed == w)
    {
        m_pressed->onPress(false);
        m_pressed = nullptr;
        m_dragging = false;
    }
    if (m_hovered == w)
    {
        m_hovered->onHover(false);
        m_hovered = nullptr;
    }
    if (m_navSelected == w)
    {
        m_navSelected = nullptr;
        m_navPressing = false;
        m_navActive = false;
    }
    if (m_focused == w)
    {
        m_focused->onFocusChanged(false);
        m_focused = nullptr;
    }
    if (m_tooltipHover == w)
    {
        m_tooltipHover = nullptr;
        m_tooltipTimer = tooltipDelay;
        if (m_tooltip.isVisible())
        {
            m_tooltip.hide();
        }
    }
}

void Canvas::deferRemove(Widget* widget)
{
    if (!widget)
    {
        return;
    }
    if (std::find(m_deferredRemoves.begin(), m_deferredRemoves.end(), widget) == m_deferredRemoves.end())
    {
        m_deferredRemoves.push_back(widget);
    }
}

void Canvas::update(float dt)
{
    m_updating = true;
    const std::vector<Widget*> widgets = m_panel.widgets();
    std::vector<Widget*> finished;
    for (Widget* widget : widgets)
    {
        if (widget && widget->updateTweens(dt))
        {
            finished.push_back(widget);
        }
    }
    for (Widget* widget : finished)
    {
        if (widget && std::find(m_deferredRemoves.begin(), m_deferredRemoves.end(), widget) == m_deferredRemoves.end())
        {
            widget->local().publish("finished");
        }
    }
    m_updating = false;
    const std::vector<Widget*> deferred = std::move(m_deferredRemoves);
    m_deferredRemoves.clear();
    for (Widget* widget : deferred)
    {
        m_panel.remove(widget);
    }
    tickTooltip(dt);
    m_tooltip.update(dt, canvasWidth(), canvasHeight());
    refreshLayouts();
    m_panel.update();
}

void Canvas::showTooltip(const std::string& text)
{
    m_tooltip.show(text);
}

void Canvas::hideTooltip()
{
    m_tooltip.hide();
    m_tooltipTimer = tooltipDelay;
}

void Canvas::tickTooltip(float dt)
{
    Widget* tipHost = nullptr;
    if (m_hovered && m_hovered->enabled && (!m_hovered->tooltip.empty() || !m_hovered->tooltipKey.empty()))
    {
        tipHost = m_hovered;
    }

    if (m_pressed)
    {
        if (m_tooltip.isVisible())
        {
            hideTooltip();
        }
        m_tooltipHover = tipHost;
        m_tooltipTimer = tooltipDelay;
        m_hoverLastX = m_pointerX;
        m_hoverLastY = m_pointerY;
        return;
    }

    if (tipHost != m_tooltipHover)
    {
        m_tooltipHover = tipHost;
        m_tooltipTimer = tooltipDelay;
        m_hoverLastX = m_pointerX;
        m_hoverLastY = m_pointerY;
        if (m_tooltip.isVisible())
        {
            m_tooltip.hide();
        }
        return;
    }

    if (!m_tooltipHover || m_tooltip.isVisible())
    {
        return;
    }

    // Motion while waiting resets delay (hover-stable coords; not press/drag lastXY).
    const float mdx = m_pointerX - m_hoverLastX;
    const float mdy = m_pointerY - m_hoverLastY;
    if ((mdx * mdx + mdy * mdy) > 0.25f)
    {
        m_tooltipTimer = tooltipDelay;
        m_hoverLastX = m_pointerX;
        m_hoverLastY = m_pointerY;
    }

    // delay <= 0: show on this update tick (same frame when processPointer ran first).
    if (tooltipDelay <= 0.f)
    {
        m_tooltip.show(m_tooltipHover->tooltipText());
        return;
    }

    m_tooltipTimer -= dt > 0.f ? dt : 0.f;
    if (m_tooltipTimer <= 0.f)
    {
        m_tooltip.show(m_tooltipHover->tooltipText());
    }
}

void Canvas::submit(RenderSystem& renderSystem) const
{
    // clipping on with non-positive size: no draw (matches pick miss).
    if (m_panel.clipping && !m_panel.clipActive())
    {
        return;
    }

    const Matrix4 proj = projection();
    UiScissor scissor{};
    const UiScissor* scissorPtr = nullptr;
    if (m_panel.clipActive())
    {
        const ClipAabb aabb = m_panel.clipAabb();
        const float cw = std::max(canvasWidth(), 1e-6f);
        const float ch = std::max(canvasHeight(), 1e-6f);
        const float sw = static_cast<float>(std::max(1, m_screenW));
        const float sh = static_cast<float>(std::max(1, m_screenH));
        // Canvas Y-up bottom-left -> GL framebuffer pixels (same origin). Vulkan flips Y in drawUiPass.
        float x0 = aabb.minX / cw * sw;
        float y0 = aabb.minY / ch * sh;
        float x1 = aabb.maxX / cw * sw;
        float y1 = aabb.maxY / ch * sh;
        if (x0 > x1)
        {
            std::swap(x0, x1);
        }
        if (y0 > y1)
        {
            std::swap(y0, y1);
        }
        // Clamp to FB.
        x0 = std::clamp(x0, 0.f, sw);
        y0 = std::clamp(y0, 0.f, sh);
        x1 = std::clamp(x1, 0.f, sw);
        y1 = std::clamp(y1, 0.f, sh);
        const int ix = static_cast<int>(std::floor(x0));
        const int iy = static_cast<int>(std::floor(y0));
        const int iw = static_cast<int>(std::ceil(x1) - std::floor(x0));
        const int ih = static_cast<int>(std::ceil(y1) - std::floor(y0));
        if (iw <= 0 || ih <= 0)
        {
            return; // nothing visible
        }
        scissor.x = ix;
        scissor.y = iy;
        scissor.width = iw;
        scissor.height = ih;
        scissorPtr = &scissor;
    }

    for (const DrawCall& dc : m_panel.drawCalls())
    {
        if (!dc.mesh || dc.mesh->indexCount() == 0)
        {
            continue;
        }
        renderSystem.drawUi(*dc.mesh, dc.texture, proj, scissorPtr);
        if (dc.fx.color[3] > 0.f)
        {
            renderSystem.tagUiFx(dc.fx);
        }
    }
}

} // namespace mh::ui

