#include "MostlyHarmless/InputRouter.h"

#include "MostlyHarmless/Input.h"
#include "MostlyHarmless/UiCanvas.h"

#include <algorithm>

namespace mh
{

InputRouter::~InputRouter()
{
    clear();
}

void InputRouter::add(ui::Canvas* canvas, std::function<bool()> open)
{
    if (!canvas)
    {
        return;
    }
    canvas->attachRouter(this);
    Slot slot;
    slot.canvas = canvas;
    slot.open = std::move(open);
    m_slots.push_back(std::move(slot));
}

void InputRouter::remove(ui::Canvas* canvas)
{
    if (!canvas)
    {
        return;
    }
    canvas->detachRouter(this);
    eraseSlots(canvas);
}

void InputRouter::clear()
{
    for (Slot& slot : m_slots)
    {
        if (slot.canvas)
        {
            slot.canvas->detachRouter(this);
            slot.canvas = nullptr;
        }
    }
    m_slots.clear();
}

void InputRouter::eraseSlots(ui::Canvas* canvas)
{
    for (Slot& slot : m_slots)
    {
        if (slot.canvas == canvas)
        {
            // The predicate stays. Dropping it here would destroy a callback that is
            // still running when the canvas dies inside open(). The next route erases
            // the empty slot.
            slot.canvas = nullptr;
        }
    }
}

void InputRouter::retarget(ui::Canvas* from, ui::Canvas* to)
{
    if (!from || !to || from == to)
    {
        return;
    }
    for (Slot& slot : m_slots)
    {
        if (slot.canvas == from)
        {
            slot.canvas = to;
        }
    }
}

void InputRouter::route(Input& input, int screenW, int screenH, float dt)
{
    m_textFocusedAtStart = false;
    m_wantsText = false;
    bool captured = false;

    m_slots.erase(
        std::remove_if(
            m_slots.begin(),
            m_slots.end(),
            [](const Slot& slot) { return slot.canvas == nullptr; }),
        m_slots.end());

    for (std::size_t i = 0; i < m_slots.size(); ++i)
    {
        // open() may destroy this canvas or clear the router. Touch the canvas only
        // while the slot still holds it, and keep the predicate alive across that call.
        if (i >= m_slots.size() || !m_slots[i].canvas)
        {
            continue;
        }
        std::function<bool()> openFn = std::move(m_slots[i].open);
        const bool open = !openFn || openFn();
        if (i < m_slots.size())
        {
            m_slots[i].open = std::move(openFn);
        }
        if (i >= m_slots.size() || !open || !m_slots[i].canvas)
        {
            continue;
        }
        ui::Canvas* canvas = m_slots[i].canvas;
        canvas->setScreen(screenW, screenH);
        if (i >= m_slots.size() || !m_slots[i].canvas)
        {
            continue;
        }
        canvas = m_slots[i].canvas;
        if (canvas->wantsTextInput())
        {
            m_textFocusedAtStart = true;
        }
        // Sample modal and the held press before processPointer. Mouse-up clears
        // m_pressed before the hover refresh, which would drop capture on the release
        // frame of a widget drag that ends on empty space.
        const bool modal = canvas->modal;
        const bool overBefore = canvas->pointerOverWidget();
        canvas->processPointer(input);
        if (i >= m_slots.size() || !m_slots[i].canvas)
        {
            continue;
        }
        canvas = m_slots[i].canvas;
        canvas->processText(input, dt);
        if (i >= m_slots.size() || !m_slots[i].canvas)
        {
            continue;
        }
        canvas = m_slots[i].canvas;
        // A menu (a modal canvas) takes the gamepad and the arrow keys for its selection.
        if (modal)
        {
            canvas->processNavigation(input, dt);
            if (i >= m_slots.size() || !m_slots[i].canvas)
            {
                continue;
            }
            canvas = m_slots[i].canvas;
        }
        if (modal || overBefore || canvas->pointerOverWidget())
        {
            captured = true;
        }
        if (canvas->wantsTextInput())
        {
            m_wantsText = true;
        }
        if (modal)
        {
            break;
        }
    }

    m_pointer.x = input.mouseX();
    m_pointer.y = input.mouseY();
    m_pointer.captured = captured;
}

} // namespace mh
