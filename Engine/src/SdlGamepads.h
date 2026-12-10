#pragma once

#include "MostlyHarmless/Api.h"
#include "MostlyHarmless/Input.h"

namespace mh
{

// The desktop's gamepads: SDL's GameController, so any pad SDL knows reads as the same
// buttons and axes (Input.h). BaseGame owns one, with SDL_INIT_GAMECONTROLLER on. A pad that
// is plugged in takes the first free slot of Input's kMaxGamepads and keeps it until it is
// unplugged. Not built into the web player, which reads the browser's pads (webPollGamepads).
class MH_API SdlGamepads
{
public:
    SdlGamepads();
    ~SdlGamepads();
    SdlGamepads(const SdlGamepads&) = delete;
    SdlGamepads& operator=(const SdlGamepads&) = delete;

    // Opens every pad already plugged in (SDL also announces them as events, which then find
    // them open). Call once SDL_INIT_GAMECONTROLLER is on.
    void openPresent(Input& input);
    // sdlEvent is an SDL_Event*. True when it was a controller event, which it feeds to input.
    bool handleEvent(const void* sdlEvent, Input& input);
    // Sends the rumble each pad was asked for this frame (Input::rumble).
    void applyRumble(Input& input);
    // Closes every pad and marks its slot disconnected.
    void closeAll(Input& input);

    // The slot of an SDL joystick instance, or -1.
    int slotOf(int instanceId) const;

private:
    void* m_controllers[Input::kMaxGamepads]{};
    int m_instance[Input::kMaxGamepads];
};

} // namespace mh
