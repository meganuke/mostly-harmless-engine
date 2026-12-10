#include "SdlGamepads.h"

#include "MostlyHarmless/Log.h"

#include <SDL.h>

namespace mh
{

namespace
{

// SDL's GameController buttons run in the order of GamepadButton for the first fifteen.
static_assert(SDL_CONTROLLER_BUTTON_A == 0 && SDL_CONTROLLER_BUTTON_DPAD_RIGHT == 14,
              "GamepadButton mirrors SDL's first fifteen controller buttons");
static_assert(SDL_CONTROLLER_AXIS_LEFTX == 0 && SDL_CONTROLLER_AXIS_TRIGGERRIGHT == 5,
              "GamepadAxis mirrors SDL's six controller axes");

// SDL's axis value to Input's: sticks -1..1 with up positive (SDL's Y grows downward),
// triggers 0..1.
float axisValue(int axis, Sint16 raw)
{
    const float unit = raw >= 0 ? static_cast<float>(raw) / 32767.f : static_cast<float>(raw) / 32768.f;
    if (axis == SDL_CONTROLLER_AXIS_LEFTY || axis == SDL_CONTROLLER_AXIS_RIGHTY)
    {
        return -unit;
    }
    return unit;
}

} // namespace

SdlGamepads::SdlGamepads()
{
    for (int& id : m_instance)
    {
        id = -1;
    }
}

SdlGamepads::~SdlGamepads()
{
    for (void*& controller : m_controllers)
    {
        if (controller)
        {
            SDL_GameControllerClose(static_cast<SDL_GameController*>(controller));
            controller = nullptr;
        }
    }
}

int SdlGamepads::slotOf(int instanceId) const
{
    for (int slot = 0; slot < Input::kMaxGamepads; ++slot)
    {
        if (m_controllers[slot] && m_instance[slot] == instanceId)
        {
            return slot;
        }
    }
    return -1;
}

void SdlGamepads::openPresent(Input& input)
{
    const int count = SDL_NumJoysticks();
    for (int index = 0; index < count; ++index)
    {
        if (SDL_IsGameController(index))
        {
            SDL_Event added{};
            added.type = SDL_CONTROLLERDEVICEADDED;
            added.cdevice.which = index;
            handleEvent(&added, input);
        }
    }
}

bool SdlGamepads::handleEvent(const void* sdlEvent, Input& input)
{
    const SDL_Event* event = static_cast<const SDL_Event*>(sdlEvent);
    if (!event)
    {
        return false;
    }
    switch (event->type)
    {
    case SDL_CONTROLLERDEVICEADDED:
    {
        // which is a device index here; SDL also sends one for each pad plugged in at start.
        SDL_GameController* controller = SDL_GameControllerOpen(event->cdevice.which);
        if (!controller)
        {
            logError("Gamepad could not be opened: %s", SDL_GetError());
            return true;
        }
        const int instance = SDL_JoystickInstanceID(SDL_GameControllerGetJoystick(controller));
        if (slotOf(instance) >= 0)
        {
            // Already open: SDL counts it once more.
            SDL_GameControllerClose(controller);
            return true;
        }
        int slot = -1;
        for (int i = 0; i < Input::kMaxGamepads && slot < 0; ++i)
        {
            if (!m_controllers[i])
            {
                slot = i;
            }
        }
        if (slot < 0)
        {
            logInfo("Gamepad ignored: %d are already in use", Input::kMaxGamepads);
            SDL_GameControllerClose(controller);
            return true;
        }
        m_controllers[slot] = controller;
        m_instance[slot] = instance;
        input.onGamepadConnected(slot, true);
        const char* name = SDL_GameControllerName(controller);
        logInfo("Gamepad %d: %s", slot, name ? name : "(unnamed)");
        return true;
    }
    case SDL_CONTROLLERDEVICEREMOVED:
    {
        const int slot = slotOf(event->cdevice.which);
        if (slot >= 0)
        {
            SDL_GameControllerClose(static_cast<SDL_GameController*>(m_controllers[slot]));
            m_controllers[slot] = nullptr;
            m_instance[slot] = -1;
            input.onGamepadConnected(slot, false);
            logInfo("Gamepad %d unplugged", slot);
        }
        return true;
    }
    case SDL_CONTROLLERBUTTONDOWN:
    case SDL_CONTROLLERBUTTONUP:
    {
        const int slot = slotOf(event->cbutton.which);
        const int button = event->cbutton.button;
        if (slot >= 0 && button >= 0 && button < static_cast<int>(GamepadButton::Count))
        {
            input.onGamepadButton(
                slot, static_cast<GamepadButton>(button), event->type == SDL_CONTROLLERBUTTONDOWN);
        }
        return true;
    }
    case SDL_CONTROLLERAXISMOTION:
    {
        const int slot = slotOf(event->caxis.which);
        const int axis = event->caxis.axis;
        if (slot >= 0 && axis >= 0 && axis < static_cast<int>(GamepadAxis::Count))
        {
            input.onGamepadAxis(slot, static_cast<GamepadAxis>(axis), axisValue(axis, event->caxis.value));
        }
        return true;
    }
    default:
        return false;
    }
}

void SdlGamepads::applyRumble(Input& input)
{
    for (int slot = 0; slot < Input::kMaxGamepads; ++slot)
    {
        float low = 0.f;
        float high = 0.f;
        float seconds = 0.f;
        if (!input.takeRumble(slot, low, high, seconds) || !m_controllers[slot])
        {
            continue;
        }
        const Uint32 ms = static_cast<Uint32>(seconds * 1000.f + 0.5f);
        // A pad with no motors answers -1: nothing to do.
        SDL_GameControllerRumble(
            static_cast<SDL_GameController*>(m_controllers[slot]),
            static_cast<Uint16>(low * 65535.f + 0.5f),
            static_cast<Uint16>(high * 65535.f + 0.5f),
            ms);
    }
}

void SdlGamepads::closeAll(Input& input)
{
    for (int slot = 0; slot < Input::kMaxGamepads; ++slot)
    {
        if (m_controllers[slot])
        {
            SDL_GameControllerClose(static_cast<SDL_GameController*>(m_controllers[slot]));
            m_controllers[slot] = nullptr;
            m_instance[slot] = -1;
            input.onGamepadConnected(slot, false);
        }
    }
}

} // namespace mh
