#pragma once

// Browser input for the web player. Callbacks run on the page thread, which is
// the only thread. Poll them from the frame.

namespace mh
{
class Input;
}

struct WebFrameEvent
{
    enum class Kind
    {
        Key,
        Quit,
        Resize,
        MouseMove,
        MouseButton,
        Wheel,
        Text
    };

    Kind kind = Kind::Quit;
    bool down = false;
    bool repeat = false;
    int scancode = 0;
    int width = 0;
    int height = 0;
    float x = 0.f;
    float y = 0.f;
    float dx = 0.f;
    float dy = 0.f;
    float wheelX = 0.f;
    float wheelY = 0.f;
    // 0 left, 1 right, 2 middle.
    int button = 0;
    char text[32]{};
};

void webInstallInput();
void webSetCanvasSize(int width, int height, int& outWidth, int& outHeight);
bool webPollEvent(WebFrameEvent& out);
void webSetRelativeMouse(bool enabled);
bool webRelativeMouse();
void webSetTextInput(bool enabled);
// The browser's gamepads (the Gamepad API, sampled once a frame): pad i is the page's gamepad i,
// the first Input::kMaxGamepads of them, read through the standard mapping into Input's
// buttons and axes. A pad the page no longer lists is disconnected.
void webPollGamepads(mh::Input& input);
// Sends the rumble each pad was asked for (Input::rumble) through its vibrationActuator, where
// the browser has one.
void webApplyRumble(mh::Input& input);
