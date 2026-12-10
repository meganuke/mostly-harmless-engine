#pragma once

#include "MostlyHarmless/Api.h"

#include <string>

namespace mh
{

enum class Key
{
    W,
    A,
    S,
    D,
    Up,
    Down,
    Left,
    Right,
    Escape,
    Space,
    P,
    F1,
    F6,
    F7,
    F8,
    F9,
    F10,
    F11,
    F12,
    LeftBracket,
    RightBracket,
    Backspace,
    Return,
    Delete,
    Count
};

enum class MouseButton
{
    Left,
    Right,
    Middle,
    Count
};

// A gamepad's buttons, in SDL's GameController order and with its names (gamepadButtonName):
// a, b, x, y, back, guide, start, leftstick, rightstick, leftshoulder, rightshoulder,
// dpup, dpdown, dpleft, dpright. A is the bottom face button whatever the pad prints on it.
enum class GamepadButton
{
    A,
    B,
    X,
    Y,
    Back,
    Guide,
    Start,
    LeftStick,
    RightStick,
    LeftShoulder,
    RightShoulder,
    DpadUp,
    DpadDown,
    DpadLeft,
    DpadRight,
    Count
};

// A gamepad's analog inputs (gamepadAxisName): leftx, lefty, rightx, righty, lefttrigger,
// righttrigger. Sticks run -1 to 1 with right and up positive (SDL's Y is flipped here, so
// up on a stick reads as a W key on a positive axis); triggers run 0 to 1.
enum class GamepadAxis
{
    LeftX,
    LeftY,
    RightX,
    RightY,
    LeftTrigger,
    RightTrigger,
    Count
};

// Below this a stick reads 0, and above it the rest of the travel is spread over 0 to 1.
constexpr float kGamepadStickDeadzone = 0.2f;
constexpr float kGamepadTriggerDeadzone = 0.1f;
// Past this a stick direction or a trigger counts as held, where it is bound as a button.
constexpr float kGamepadPressThreshold = 0.5f;

class MH_API Input
{
public:
    void beginFrame();
    void onKey(Key key, bool down);
    // Absolute cursor in window/client pixels (SDL: top-left origin) plus relative deltas.
    void onMouseMove(float x, float y, float dx, float dy);
    void onMouseButton(MouseButton button, bool down);
    // Positive Y is away from the user. Events in one frame add. beginFrame clears both.
    void onMouseWheel(float x, float y);
    // Append UTF-8 from SDL_TEXTINPUT (drained same frame by focused TextInput).
    void onTextInput(const char* utf8);
    // Moves queued text into out and clears the queue. Returns true if out non-empty.
    bool drainText(std::string& out);

    bool isDown(Key key) const;
    bool wasPressed(Key key) const;

    bool isMouseDown(MouseButton button) const;
    bool wasMousePressed(MouseButton button) const;
    float mouseX() const { return m_mouseX; }
    float mouseY() const { return m_mouseY; }
    float mouseDeltaX() const { return m_mouseDeltaX; }
    float mouseDeltaY() const { return m_mouseDeltaY; }
    float mouseWheelX() const { return m_mouseWheelX; }
    float mouseWheelY() const { return m_mouseWheelY; }

    // SDL_Scancode values. Keys outside the small Key enum still bind from input.json.
    static constexpr int kScancodeCount = 512;
    void onScancode(int scancode, bool down);
    bool isScancodeDown(int scancode) const;
    bool wasScancodePressed(int scancode) const;

    // Builds one sample without SDL. pressed is the edge for this frame.
    // Out of range is ignored.
    void setKeyState(Key key, bool down, bool pressed);
    void setScancodeState(int scancode, bool down, bool pressed);
    void setMouseButtonState(MouseButton button, bool down, bool pressed);

    // Sticky request. BaseGame applies it after the frame. Default off.
    void setRelativeCapture(bool enabled) { m_relativeCapture = enabled; }
    bool relativeCapture() const { return m_relativeCapture; }

    // Gamepads, up to kMaxGamepads, in the order they were plugged in (a pad that leaves frees
    // its slot for the next). The platform feeds them: SDL's GameController on the desktop
    // (SdlGamepads), the browser's Gamepad API on the web (webPollGamepads).
    static constexpr int kMaxGamepads = 4;
    void onGamepadConnected(int pad, bool connected);
    void onGamepadButton(int pad, GamepadButton button, bool down);
    // value as GamepadAxis says: sticks -1..1 with up positive, triggers 0..1. Raw, before the
    // dead zone.
    void onGamepadAxis(int pad, GamepadAxis axis, float value);
    // Builds one sample without a device. pressed is the edge for this frame. Out of range is
    // ignored; a button or axis set on a pad marks it connected.
    void setGamepadButtonState(int pad, GamepadButton button, bool down, bool pressed);

    bool gamepadConnected(int pad) const;
    bool anyGamepadConnected() const;
    // One pad, or any connected pad when pad is -1.
    bool isGamepadDown(GamepadButton button, int pad = -1) const;
    bool wasGamepadPressed(GamepadButton button, int pad = -1) const;
    // Raw value of one pad, or of any pad the one farthest from rest when pad is -1.
    float gamepadAxis(GamepadAxis axis, int pad = -1) const;
    // The same with the dead zone taken out: 0 under it, the rest spread over 0..1 (gamepadDeadzone).
    float gamepadAxisDeadzoned(GamepadAxis axis, int pad = -1) const;

    // Rumble: low is the heavy motor, high the light one, each 0..1, for seconds (held to
    // 0..10). pad -1 is every connected pad. A later request on a pad replaces the earlier one,
    // and 0, 0 stops it. A request, applied after the frame (BaseGame); a pad that cannot
    // rumble ignores it.
    void rumble(float low, float high, float seconds, int pad = -1);
    // The platform's half: true and the request when one is waiting for pad, which it clears.
    bool takeRumble(int pad, float& low, float& high, float& seconds);

private:
    bool m_down[static_cast<int>(Key::Count)]{};
    bool m_pressed[static_cast<int>(Key::Count)]{};
    bool m_mouseDown[static_cast<int>(MouseButton::Count)]{};
    bool m_mousePressed[static_cast<int>(MouseButton::Count)]{};
    float m_mouseX = 0.f;
    float m_mouseY = 0.f;
    float m_mouseDeltaX = 0.f;
    float m_mouseDeltaY = 0.f;
    float m_mouseWheelX = 0.f;
    float m_mouseWheelY = 0.f;
    bool m_scanDown[kScancodeCount]{};
    bool m_scanPressed[kScancodeCount]{};
    bool m_relativeCapture = false;
    std::string m_textQueue;
    bool m_padConnected[kMaxGamepads]{};
    bool m_padDown[kMaxGamepads][static_cast<int>(GamepadButton::Count)]{};
    bool m_padPressed[kMaxGamepads][static_cast<int>(GamepadButton::Count)]{};
    float m_padAxis[kMaxGamepads][static_cast<int>(GamepadAxis::Count)]{};
    struct RumbleRequest
    {
        bool waiting = false;
        float low = 0.f;
        float high = 0.f;
        float seconds = 0.f;
    };
    RumbleRequest m_rumble[kMaxGamepads]{};
};

// SDL scancode for a name from input.json. -1 when the name is unknown.
MH_API int scancodeFromName(const std::string& name);
// Key for that scancode. Key::Count when the scancode is outside the enum.
MH_API Key keyFromScancode(int scancode);

// Gamepad names as input.json and the debug server spell them (SDL's GameController
// strings). Count when the name is none of them, nullptr for Count.
MH_API GamepadButton gamepadButtonFromName(const std::string& name);
MH_API const char* gamepadButtonName(GamepadButton button);
MH_API GamepadAxis gamepadAxisFromName(const std::string& name);
MH_API const char* gamepadAxisName(GamepadAxis axis);
// A raw axis value with the dead zone taken out (kGamepadStickDeadzone for sticks,
// kGamepadTriggerDeadzone for triggers): 0 under it, the rest of the travel over 0..1.
MH_API float gamepadDeadzone(GamepadAxis axis, float value);

} // namespace mh
