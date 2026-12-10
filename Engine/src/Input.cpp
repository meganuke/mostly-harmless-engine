#include "MostlyHarmless/Input.h"

#if defined(__EMSCRIPTEN__)
#include "WebSdlScancode.h"
#else
#include <SDL.h>
#endif

namespace mh
{

void Input::beginFrame()
{
    for (int i = 0; i < static_cast<int>(Key::Count); ++i)
    {
        m_pressed[i] = false;
    }
    for (int i = 0; i < static_cast<int>(MouseButton::Count); ++i)
    {
        m_mousePressed[i] = false;
    }
    m_mouseDeltaX = 0.f;
    m_mouseDeltaY = 0.f;
    m_mouseWheelX = 0.f;
    m_mouseWheelY = 0.f;
    for (int i = 0; i < Input::kScancodeCount; ++i)
    {
        m_scanPressed[i] = false;
    }
    m_textQueue.clear();
    for (int pad = 0; pad < kMaxGamepads; ++pad)
    {
        for (int b = 0; b < static_cast<int>(GamepadButton::Count); ++b)
        {
            m_padPressed[pad][b] = false;
        }
    }
}

void Input::onKey(Key key, bool down)
{
    const int index = static_cast<int>(key);
    if (index < 0 || index >= static_cast<int>(Key::Count))
    {
        return;
    }

    // Every down notification pulses wasPressed (cleared in beginFrame). Rising-edge
    // alone would ignore SDL key-repeat while the key stays held (TextInput edit keys).
    if (down)
    {
        m_pressed[index] = true;
    }
    m_down[index] = down;
}

void Input::onMouseMove(float x, float y, float dx, float dy)
{
    m_mouseX = x;
    m_mouseY = y;
    m_mouseDeltaX += dx;
    m_mouseDeltaY += dy;
}

void Input::onMouseWheel(float x, float y)
{
    m_mouseWheelX += x;
    m_mouseWheelY += y;
}

void Input::onMouseButton(MouseButton button, bool down)
{
    const int index = static_cast<int>(button);
    if (index < 0 || index >= static_cast<int>(MouseButton::Count))
    {
        return;
    }

    if (down && !m_mouseDown[index])
    {
        m_mousePressed[index] = true;
    }
    m_mouseDown[index] = down;
}

void Input::onTextInput(const char* utf8)
{
    if (!utf8 || !utf8[0])
    {
        return;
    }
    m_textQueue += utf8;
}

bool Input::drainText(std::string& out)
{
    out = std::move(m_textQueue);
    m_textQueue.clear();
    return !out.empty();
}

bool Input::isDown(Key key) const
{
    return m_down[static_cast<int>(key)];
}

bool Input::wasPressed(Key key) const
{
    return m_pressed[static_cast<int>(key)];
}

bool Input::isMouseDown(MouseButton button) const
{
    return m_mouseDown[static_cast<int>(button)];
}

bool Input::wasMousePressed(MouseButton button) const
{
    return m_mousePressed[static_cast<int>(button)];
}

void Input::onScancode(int scancode, bool down)
{
    if (scancode < 0 || scancode >= kScancodeCount)
    {
        return;
    }
    if (down && !m_scanDown[scancode])
    {
        m_scanPressed[scancode] = true;
    }
    m_scanDown[scancode] = down;
}

bool Input::isScancodeDown(int scancode) const
{
    if (scancode < 0 || scancode >= kScancodeCount)
    {
        return false;
    }
    return m_scanDown[scancode];
}

bool Input::wasScancodePressed(int scancode) const
{
    if (scancode < 0 || scancode >= kScancodeCount)
    {
        return false;
    }
    return m_scanPressed[scancode];
}

void Input::setKeyState(Key key, bool down, bool pressed)
{
    const int index = static_cast<int>(key);
    if (index < 0 || index >= static_cast<int>(Key::Count))
    {
        return;
    }
    m_down[index] = down;
    m_pressed[index] = pressed;
}

void Input::setScancodeState(int scancode, bool down, bool pressed)
{
    if (scancode < 0 || scancode >= kScancodeCount)
    {
        return;
    }
    m_scanDown[scancode] = down;
    m_scanPressed[scancode] = pressed;
}

void Input::setMouseButtonState(MouseButton button, bool down, bool pressed)
{
    const int index = static_cast<int>(button);
    if (index < 0 || index >= static_cast<int>(MouseButton::Count))
    {
        return;
    }
    m_mouseDown[index] = down;
    m_mousePressed[index] = pressed;
}

namespace
{

constexpr int kPadButtons = static_cast<int>(GamepadButton::Count);
constexpr int kPadAxes = static_cast<int>(GamepadAxis::Count);

const char* const kPadButtonNames[kPadButtons] = {
    "a", "b", "x", "y", "back", "guide", "start", "leftstick", "rightstick", "leftshoulder", "rightshoulder",
    "dpup", "dpdown", "dpleft", "dpright"};
const char* const kPadAxisNames[kPadAxes] = {"leftx", "lefty", "rightx", "righty", "lefttrigger", "righttrigger"};

bool padInRange(int pad)
{
    return pad >= 0 && pad < Input::kMaxGamepads;
}

float clampAxis(GamepadAxis axis, float value)
{
    if (!(value == value))
    {
        return 0.f;
    }
    const bool trigger = axis == GamepadAxis::LeftTrigger || axis == GamepadAxis::RightTrigger;
    const float low = trigger ? 0.f : -1.f;
    return value < low ? low : (value > 1.f ? 1.f : value);
}

} // namespace

void Input::onGamepadConnected(int pad, bool connected)
{
    if (!padInRange(pad))
    {
        return;
    }
    m_padConnected[pad] = connected;
    if (!connected)
    {
        // A pad that leaves lets go of everything it held, and its rumble.
        for (int b = 0; b < kPadButtons; ++b)
        {
            m_padDown[pad][b] = false;
            m_padPressed[pad][b] = false;
        }
        for (int a = 0; a < kPadAxes; ++a)
        {
            m_padAxis[pad][a] = 0.f;
        }
        m_rumble[pad] = RumbleRequest{};
    }
}

void Input::onGamepadButton(int pad, GamepadButton button, bool down)
{
    const int index = static_cast<int>(button);
    if (!padInRange(pad) || index < 0 || index >= kPadButtons)
    {
        return;
    }
    m_padConnected[pad] = true;
    if (down && !m_padDown[pad][index])
    {
        m_padPressed[pad][index] = true;
    }
    m_padDown[pad][index] = down;
}

void Input::onGamepadAxis(int pad, GamepadAxis axis, float value)
{
    const int index = static_cast<int>(axis);
    if (!padInRange(pad) || index < 0 || index >= kPadAxes)
    {
        return;
    }
    m_padConnected[pad] = true;
    m_padAxis[pad][index] = clampAxis(axis, value);
}

void Input::setGamepadButtonState(int pad, GamepadButton button, bool down, bool pressed)
{
    const int index = static_cast<int>(button);
    if (!padInRange(pad) || index < 0 || index >= kPadButtons)
    {
        return;
    }
    m_padConnected[pad] = true;
    m_padDown[pad][index] = down;
    m_padPressed[pad][index] = pressed;
}

bool Input::gamepadConnected(int pad) const
{
    return padInRange(pad) && m_padConnected[pad];
}

bool Input::anyGamepadConnected() const
{
    for (int pad = 0; pad < kMaxGamepads; ++pad)
    {
        if (m_padConnected[pad])
        {
            return true;
        }
    }
    return false;
}

bool Input::isGamepadDown(GamepadButton button, int pad) const
{
    const int index = static_cast<int>(button);
    if (index < 0 || index >= kPadButtons)
    {
        return false;
    }
    if (pad >= 0)
    {
        return padInRange(pad) && m_padDown[pad][index];
    }
    for (int p = 0; p < kMaxGamepads; ++p)
    {
        if (m_padDown[p][index])
        {
            return true;
        }
    }
    return false;
}

bool Input::wasGamepadPressed(GamepadButton button, int pad) const
{
    const int index = static_cast<int>(button);
    if (index < 0 || index >= kPadButtons)
    {
        return false;
    }
    if (pad >= 0)
    {
        return padInRange(pad) && m_padPressed[pad][index];
    }
    for (int p = 0; p < kMaxGamepads; ++p)
    {
        if (m_padPressed[p][index])
        {
            return true;
        }
    }
    return false;
}

float Input::gamepadAxis(GamepadAxis axis, int pad) const
{
    const int index = static_cast<int>(axis);
    if (index < 0 || index >= kPadAxes)
    {
        return 0.f;
    }
    if (pad >= 0)
    {
        return padInRange(pad) ? m_padAxis[pad][index] : 0.f;
    }
    float best = 0.f;
    for (int p = 0; p < kMaxGamepads; ++p)
    {
        const float value = m_padAxis[p][index];
        if ((value < 0.f ? -value : value) > (best < 0.f ? -best : best))
        {
            best = value;
        }
    }
    return best;
}

float Input::gamepadAxisDeadzoned(GamepadAxis axis, int pad) const
{
    return gamepadDeadzone(axis, gamepadAxis(axis, pad));
}

void Input::rumble(float low, float high, float seconds, int pad)
{
    const auto unit = [](float v) { return v == v ? (v < 0.f ? 0.f : (v > 1.f ? 1.f : v)) : 0.f; };
    RumbleRequest request;
    request.waiting = true;
    request.low = unit(low);
    request.high = unit(high);
    request.seconds = seconds == seconds ? (seconds < 0.f ? 0.f : (seconds > 10.f ? 10.f : seconds)) : 0.f;
    for (int p = 0; p < kMaxGamepads; ++p)
    {
        if (pad < 0 ? m_padConnected[p] : p == pad)
        {
            m_rumble[p] = request;
        }
    }
}

bool Input::takeRumble(int pad, float& low, float& high, float& seconds)
{
    if (!padInRange(pad) || !m_rumble[pad].waiting)
    {
        return false;
    }
    low = m_rumble[pad].low;
    high = m_rumble[pad].high;
    seconds = m_rumble[pad].seconds;
    m_rumble[pad] = RumbleRequest{};
    return true;
}

GamepadButton gamepadButtonFromName(const std::string& name)
{
    for (int b = 0; b < kPadButtons; ++b)
    {
        if (name == kPadButtonNames[b])
        {
            return static_cast<GamepadButton>(b);
        }
    }
    return GamepadButton::Count;
}

const char* gamepadButtonName(GamepadButton button)
{
    const int index = static_cast<int>(button);
    return index >= 0 && index < kPadButtons ? kPadButtonNames[index] : nullptr;
}

GamepadAxis gamepadAxisFromName(const std::string& name)
{
    for (int a = 0; a < kPadAxes; ++a)
    {
        if (name == kPadAxisNames[a])
        {
            return static_cast<GamepadAxis>(a);
        }
    }
    return GamepadAxis::Count;
}

const char* gamepadAxisName(GamepadAxis axis)
{
    const int index = static_cast<int>(axis);
    return index >= 0 && index < kPadAxes ? kPadAxisNames[index] : nullptr;
}

float gamepadDeadzone(GamepadAxis axis, float value)
{
    const bool trigger = axis == GamepadAxis::LeftTrigger || axis == GamepadAxis::RightTrigger;
    const float zone = trigger ? kGamepadTriggerDeadzone : kGamepadStickDeadzone;
    const float magnitude = value < 0.f ? -value : value;
    if (!(magnitude > zone))
    {
        return 0.f;
    }
    const float spread = (magnitude - zone) / (1.f - zone);
    const float held = spread > 1.f ? 1.f : spread;
    return value < 0.f ? -held : held;
}

int scancodeFromName(const std::string& name)
{
#if defined(__EMSCRIPTEN__)
    const int code = webScancodeFromName(name);
    if (code < 0 || code >= Input::kScancodeCount)
    {
        return -1;
    }
    return code;
#else
    const SDL_Scancode code = SDL_GetScancodeFromName(name.c_str());
    if (code == SDL_SCANCODE_UNKNOWN || code < 0 || code >= Input::kScancodeCount)
    {
        return -1;
    }
    return static_cast<int>(code);
#endif
}

Key keyFromScancode(int scancode)
{
    switch (static_cast<SDL_Scancode>(scancode))
    {
    case SDL_SCANCODE_W:
        return Key::W;
    case SDL_SCANCODE_A:
        return Key::A;
    case SDL_SCANCODE_S:
        return Key::S;
    case SDL_SCANCODE_D:
        return Key::D;
    case SDL_SCANCODE_UP:
        return Key::Up;
    case SDL_SCANCODE_DOWN:
        return Key::Down;
    case SDL_SCANCODE_LEFT:
        return Key::Left;
    case SDL_SCANCODE_RIGHT:
        return Key::Right;
    case SDL_SCANCODE_ESCAPE:
        return Key::Escape;
    case SDL_SCANCODE_SPACE:
        return Key::Space;
    case SDL_SCANCODE_P:
        return Key::P;
    case SDL_SCANCODE_F1:
        return Key::F1;
    case SDL_SCANCODE_F6:
        return Key::F6;
    case SDL_SCANCODE_F7:
        return Key::F7;
    case SDL_SCANCODE_F8:
        return Key::F8;
    case SDL_SCANCODE_F9:
        return Key::F9;
    case SDL_SCANCODE_F10:
        return Key::F10;
    case SDL_SCANCODE_F11:
        return Key::F11;
    case SDL_SCANCODE_F12:
        return Key::F12;
    case SDL_SCANCODE_LEFTBRACKET:
        return Key::LeftBracket;
    case SDL_SCANCODE_RIGHTBRACKET:
        return Key::RightBracket;
    case SDL_SCANCODE_BACKSPACE:
        return Key::Backspace;
    case SDL_SCANCODE_RETURN:
    case SDL_SCANCODE_KP_ENTER:
        return Key::Return;
    case SDL_SCANCODE_DELETE:
        return Key::Delete;
    default:
        return Key::Count;
    }
}

} // namespace mh
