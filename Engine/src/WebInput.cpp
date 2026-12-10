#include "WebInput.h"

#include "MostlyHarmless/Input.h"

#include <emscripten.h>
#include <emscripten/html5.h>

#include <cstdio>
#include <cstring>
#include <deque>
#include <string>

namespace
{

std::deque<WebFrameEvent> g_events;
bool g_installed = false;
bool g_textInput = false;

void push(WebFrameEvent event)
{
    g_events.push_back(event);
}

void noteGesture()
{
    EM_ASM({ Module.mhAudioUnlock = true; });
}

int scancodeFromDomCode(const char* code)
{
    if (!code || !code[0])
    {
        return -1;
    }
    const std::string key(code);
    if (key.size() == 4 && key.compare(0, 3, "Key") == 0 && key[3] >= 'A' && key[3] <= 'Z')
    {
        return 4 + (key[3] - 'A');
    }
    if (key.size() == 6 && key.compare(0, 5, "Digit") == 0)
    {
        if (key[5] >= '1' && key[5] <= '9')
        {
            return 30 + (key[5] - '1');
        }
        if (key[5] == '0')
        {
            return 39;
        }
    }
    struct Named
    {
        const char* name;
        int scancode;
    };
    static constexpr Named kNamed[] = {
        {"Enter", 40},
        {"Escape", 41},
        {"Backspace", 42},
        {"Tab", 43},
        {"Space", 44},
        {"Minus", 45},
        {"Equal", 46},
        {"BracketLeft", 47},
        {"BracketRight", 48},
        {"Backslash", 49},
        {"Semicolon", 51},
        {"Quote", 52},
        {"Backquote", 53},
        {"Comma", 54},
        {"Period", 55},
        {"Slash", 56},
        {"CapsLock", 57},
        {"F1", 58},
        {"F2", 59},
        {"F3", 60},
        {"F4", 61},
        {"F5", 62},
        {"F6", 63},
        {"F7", 64},
        {"F8", 65},
        {"F9", 66},
        {"F10", 67},
        {"F11", 68},
        {"F12", 69},
        {"Delete", 76},
        {"ArrowRight", 79},
        {"ArrowLeft", 80},
        {"ArrowDown", 81},
        {"ArrowUp", 82},
        {"NumpadEnter", 88},
        {"ShiftLeft", 225},
        {"ControlLeft", 224},
        {"AltLeft", 226},
        {"MetaLeft", 227},
        {"ShiftRight", 229},
        {"ControlRight", 228},
        {"AltRight", 230},
        {"MetaRight", 231},
    };
    for (const Named& entry : kNamed)
    {
        if (key == entry.name)
        {
            return entry.scancode;
        }
    }
    return -1;
}

EM_BOOL onKey(int eventType, const EmscriptenKeyboardEvent* event, void*)
{
    noteGesture();
    WebFrameEvent frame;
    frame.kind = WebFrameEvent::Kind::Key;
    frame.down = eventType == EMSCRIPTEN_EVENT_KEYDOWN;
    frame.repeat = event->repeat != 0;
    frame.scancode = scancodeFromDomCode(event->code);
    if (frame.scancode >= 0)
    {
        push(frame);
    }
    if (g_textInput && frame.down && !event->ctrlKey && !event->altKey && !event->metaKey)
    {
        const char* text = event->key;
        if (text && std::strlen(text) == 1 && static_cast<unsigned char>(text[0]) >= 32)
        {
            WebFrameEvent typed;
            typed.kind = WebFrameEvent::Kind::Text;
            typed.text[0] = text[0];
            typed.text[1] = '\0';
            push(typed);
        }
    }
    return EM_TRUE;
}

// The pointer arrives in page pixels over the canvas. The page shows the canvas smaller when the
// browser window is smaller than the game, so the position is scaled to the canvas's own pixels.
void canvasPoint(const EmscriptenMouseEvent* event, float& x, float& y)
{
    x = static_cast<float>(event->targetX);
    y = static_cast<float>(event->targetY);
    double shownWidth = 0.0;
    double shownHeight = 0.0;
    int width = 0;
    int height = 0;
    if (emscripten_get_element_css_size("#canvas", &shownWidth, &shownHeight) != EMSCRIPTEN_RESULT_SUCCESS
        || emscripten_get_canvas_element_size("#canvas", &width, &height) != EMSCRIPTEN_RESULT_SUCCESS)
    {
        return;
    }
    if (shownWidth > 0.0 && shownHeight > 0.0 && width > 0 && height > 0)
    {
        x *= static_cast<float>(width / shownWidth);
        y *= static_cast<float>(height / shownHeight);
    }
}

EM_BOOL onMouse(int eventType, const EmscriptenMouseEvent* event, void*)
{
    noteGesture();
    if (eventType == EMSCRIPTEN_EVENT_MOUSEMOVE)
    {
        WebFrameEvent frame;
        frame.kind = WebFrameEvent::Kind::MouseMove;
        canvasPoint(event, frame.x, frame.y);
        frame.dx = static_cast<float>(event->movementX);
        frame.dy = static_cast<float>(event->movementY);
        push(frame);
        return EM_TRUE;
    }
    int button = -1;
    if (event->button == 0)
    {
        button = 0;
    }
    else if (event->button == 2)
    {
        button = 1;
    }
    else if (event->button == 1)
    {
        button = 2;
    }
    if (button < 0)
    {
        return EM_TRUE;
    }
    WebFrameEvent frame;
    frame.kind = WebFrameEvent::Kind::MouseButton;
    frame.button = button;
    frame.down = eventType == EMSCRIPTEN_EVENT_MOUSEDOWN;
    canvasPoint(event, frame.x, frame.y);
    push(frame);
    return EM_TRUE;
}

EM_BOOL onWheel(int, const EmscriptenWheelEvent* event, void*)
{
    noteGesture();
    float scale = 1.f;
    if (event->deltaMode == DOM_DELTA_PIXEL)
    {
        scale = 0.01f;
    }
    WebFrameEvent frame;
    frame.kind = WebFrameEvent::Kind::Wheel;
    frame.wheelX = static_cast<float>(-event->deltaX) * scale;
    frame.wheelY = static_cast<float>(-event->deltaY) * scale;
    push(frame);
    return EM_TRUE;
}

void applyCanvasSize(int width, int height)
{
    if (width < 1)
    {
        width = 1;
    }
    if (height < 1)
    {
        height = 1;
    }
    EM_ASM(
        {
            var canvas = document.getElementById("canvas");
            if (canvas)
            {
                canvas.width = $0;
                canvas.height = $1;
            }
        },
        width,
        height);
}

} // namespace

void webInstallInput()
{
    if (g_installed)
    {
        return;
    }
    g_installed = true;
    const char* target = "#canvas";
    // A canvas does not take keyboard focus from a click. Keys are read on the
    // window, the same place a physical key arrives. The pointer stays on the
    // canvas so the coordinates are the element's.
    emscripten_set_keydown_callback(EMSCRIPTEN_EVENT_TARGET_WINDOW, nullptr, true, onKey);
    emscripten_set_keyup_callback(EMSCRIPTEN_EVENT_TARGET_WINDOW, nullptr, true, onKey);
    emscripten_set_mousedown_callback(target, nullptr, true, onMouse);
    emscripten_set_mouseup_callback(target, nullptr, true, onMouse);
    emscripten_set_mousemove_callback(target, nullptr, true, onMouse);
    emscripten_set_wheel_callback(target, nullptr, true, onWheel);
    // The browser window's size is not followed: the canvas keeps the project's resolution and
    // the page shows it smaller when it does not fit.
}

void webSetCanvasSize(int width, int height, int& outWidth, int& outHeight)
{
    applyCanvasSize(width, height);
    outWidth = width < 1 ? 1 : width;
    outHeight = height < 1 ? 1 : height;
}

bool webPollEvent(WebFrameEvent& out)
{
    if (g_events.empty())
    {
        return false;
    }
    out = g_events.front();
    g_events.pop_front();
    return true;
}

void webSetRelativeMouse(bool enabled)
{
    if (enabled)
    {
        emscripten_request_pointerlock("#canvas", true);
    }
    else
    {
        emscripten_exit_pointerlock();
    }
}

bool webRelativeMouse()
{
    EmscriptenPointerlockChangeEvent status{};
    if (emscripten_get_pointerlock_status(&status) != EMSCRIPTEN_RESULT_SUCCESS)
    {
        return false;
    }
    return status.isActive != 0;
}

void webSetTextInput(bool enabled)
{
    g_textInput = enabled;
}

namespace
{

// The pad's vibrationActuator, where the browser has one: a dual rumble, or a stop for 0, 0.
EM_JS(void, mhWebRumble, (int index, float low, float high, int ms), {
    var pads = navigator.getGamepads ? navigator.getGamepads() : [];
    var pad = pads && pads[index];
    var actuator = pad && pad.vibrationActuator;
    if (!actuator)
    {
        return;
    }
    try
    {
        if (ms <= 0 || (low <= 0 && high <= 0))
        {
            if (actuator.reset)
            {
                actuator.reset();
            }
            return;
        }
        if (actuator.playEffect)
        {
            var done = actuator.playEffect('dual-rumble', {startDelay: 0, duration: ms, strongMagnitude: low, weakMagnitude: high});
            if (done && done.catch)
            {
                done.catch(function() {});
            }
        }
    }
    catch (e)
    {
    }
});

// The standard mapping's button index for each GamepadButton.
const int kStandardButton[static_cast<int>(mh::GamepadButton::Count)] = {
    0, 1, 2, 3, 8, 16, 9, 10, 11, 4, 5, 12, 13, 14, 15};

bool g_nonStandardLogged = false;

} // namespace

void webPollGamepads(mh::Input& input)
{
    bool seen[mh::Input::kMaxGamepads]{};
    if (emscripten_sample_gamepad_data() == EMSCRIPTEN_RESULT_SUCCESS)
    {
        const int count = emscripten_get_num_gamepads();
        for (int index = 0; index < count && index < mh::Input::kMaxGamepads; ++index)
        {
            EmscriptenGamepadEvent state;
            if (emscripten_get_gamepad_status(index, &state) != EMSCRIPTEN_RESULT_SUCCESS || !state.connected)
            {
                continue;
            }
            seen[index] = true;
            if (!input.gamepadConnected(index))
            {
                input.onGamepadConnected(index, true);
                std::printf("[mh] Gamepad %d: %s\n", index, state.id);
            }
            if (std::strcmp(state.mapping, "standard") != 0 && !g_nonStandardLogged)
            {
                // Read as if it were standard: most pads that are not still put A first.
                g_nonStandardLogged = true;
                std::printf("[mh] Gamepad %d has no standard mapping; its buttons may be out of place\n", index);
            }
            for (int b = 0; b < static_cast<int>(mh::GamepadButton::Count); ++b)
            {
                const int k = kStandardButton[b];
                const bool down = k < state.numButtons && state.digitalButton[k] != 0;
                input.onGamepadButton(index, static_cast<mh::GamepadButton>(b), down);
            }
            // Sticks: the page's Y grows downward, Input's upward.
            const auto axis = [&](int k) { return k < state.numAxes ? static_cast<float>(state.axis[k]) : 0.f; };
            const auto analog = [&](int k) { return k < state.numButtons ? static_cast<float>(state.analogButton[k]) : 0.f; };
            input.onGamepadAxis(index, mh::GamepadAxis::LeftX, axis(0));
            input.onGamepadAxis(index, mh::GamepadAxis::LeftY, -axis(1));
            input.onGamepadAxis(index, mh::GamepadAxis::RightX, axis(2));
            input.onGamepadAxis(index, mh::GamepadAxis::RightY, -axis(3));
            input.onGamepadAxis(index, mh::GamepadAxis::LeftTrigger, analog(6));
            input.onGamepadAxis(index, mh::GamepadAxis::RightTrigger, analog(7));
        }
    }
    for (int index = 0; index < mh::Input::kMaxGamepads; ++index)
    {
        if (!seen[index] && input.gamepadConnected(index))
        {
            input.onGamepadConnected(index, false);
            std::printf("[mh] Gamepad %d unplugged\n", index);
        }
    }
}

void webApplyRumble(mh::Input& input)
{
    for (int index = 0; index < mh::Input::kMaxGamepads; ++index)
    {
        float low = 0.f;
        float high = 0.f;
        float seconds = 0.f;
        if (input.takeRumble(index, low, high, seconds))
        {
            mhWebRumble(index, low, high, static_cast<int>(seconds * 1000.f + 0.5f));
        }
    }
}
