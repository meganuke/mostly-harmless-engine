#pragma once

#include "MostlyHarmless/Api.h"

#include <functional>
#include <vector>

namespace mh
{

class Input;

namespace ui
{
class Canvas;
}

// Window pointer after the UI pass. captured means a modal canvas or a widget owns the click.
struct Pointer
{
    float x = 0.f;
    float y = 0.f;
    bool captured = false;
};

// Feeds registered canvases front-to-back. The editor UI Preview does not register;
// it feeds its canvas from ImGui.
// A canvas destructor drops its slot before the object is gone. route skips that slot
// before any call into the canvas.
class MH_API InputRouter
{
public:
    InputRouter() = default;
    ~InputRouter();
    InputRouter(const InputRouter&) = delete;
    InputRouter& operator=(const InputRouter&) = delete;

    void add(ui::Canvas* canvas, std::function<bool()> open);
    void remove(ui::Canvas* canvas);
    void clear();

    void route(Input& input, int screenW, int screenH, float dt);

    const Pointer& pointer() const { return m_pointer; }
    bool pointerCaptured() const { return m_pointer.captured; }
    // True when a text field was focused before processText ran (Escape blurs, does not also pause).
    bool textFocusedAtStart() const { return m_textFocusedAtStart; }
    bool wantsText() const { return m_wantsText; }

private:
    struct Slot
    {
        ui::Canvas* canvas = nullptr;
        std::function<bool()> open;
    };

    void eraseSlots(ui::Canvas* canvas);
    void retarget(ui::Canvas* from, ui::Canvas* to);

    std::vector<Slot> m_slots;
    Pointer m_pointer;
    bool m_textFocusedAtStart = false;
    bool m_wantsText = false;

    friend class ui::Canvas;
};

} // namespace mh
