#include "MostlyHarmless/InputMap.h"
#include "FilesJson.h"

#include "MostlyHarmless/Input.h"
#include "MostlyHarmless/Log.h"
#include "Platform.h"

#if defined(__EMSCRIPTEN__)
#include "WebSdlScancode.h"
#else
#include <SDL.h>
#endif

#include <fstream>
#include <system_error>

#include <nlohmann/json.hpp>

namespace mh
{
namespace
{

int scancodeFromName(const std::string& name, bool logUnknown)
{
#if defined(__EMSCRIPTEN__)
    const int code = webScancodeFromName(name);
    if (code < 0)
    {
        if (logUnknown)
        {
            logError("InputMap: unknown key '%s'", name.c_str());
        }
        return -1;
    }
    return code;
#else
    const SDL_Scancode code = SDL_GetScancodeFromName(name.c_str());
    if (code == SDL_SCANCODE_UNKNOWN)
    {
        if (logUnknown)
        {
            logError("InputMap: unknown key '%s'", name.c_str());
        }
        return -1;
    }
    return static_cast<int>(code);
#endif
}

const char* scancodeName(int code)
{
#if defined(__EMSCRIPTEN__)
    return webScancodeName(code);
#else
    return SDL_GetScancodeName(static_cast<SDL_Scancode>(code));
#endif
}

int mouseFromName(const std::string& name, bool logUnknown)
{
    if (name == "left")
    {
        return static_cast<int>(MouseButton::Left);
    }
    if (name == "right")
    {
        return static_cast<int>(MouseButton::Right);
    }
    if (name == "middle")
    {
        return static_cast<int>(MouseButton::Middle);
    }
    if (logUnknown)
    {
        logError("InputMap: unknown mouse button '%s'", name.c_str());
    }
    return -1;
}

const char* mouseToName(int mouse)
{
    switch (static_cast<MouseButton>(mouse))
    {
    case MouseButton::Left:
        return "left";
    case MouseButton::Right:
        return "right";
    case MouseButton::Middle:
        return "middle";
    default:
        return nullptr;
    }
}

bool writeAtomic(const std::filesystem::path& path, const std::string& text, std::string& error)
{
    const std::filesystem::path tmp = std::filesystem::path(path.string() + ".tmp");
    {
        std::ofstream file(tmp, std::ios::trunc | std::ios::binary);
        if (!file)
        {
            error = "could not write " + pathToUtf8(tmp);
            return false;
        }
        file << text;
        file.flush();
        if (!file)
        {
            error = "could not write " + pathToUtf8(tmp);
            return false;
        }
    }

    // Never delete the original before the new content is safely in place.
    // POSIX rename replaces atomically; Windows rename fails when dest exists —
    // then copy-overwrite and only remove tmp (original stays if copy fails).
    std::error_code ec;
    std::filesystem::rename(tmp, path, ec);
    if (!ec)
    {
        return true;
    }

    ec.clear();
    std::filesystem::copy_file(
        tmp,
        path,
        std::filesystem::copy_options::overwrite_existing,
        ec);
    {
        std::error_code rmEc;
        std::filesystem::remove(tmp, rmEc);
    }
    if (ec)
    {
        error = "could not replace " + pathToUtf8(path) + ": " + ec.message();
        return false;
    }
    return true;
}

// A gamepad input bound as a button: 0..14 a GamepadButton, 32 + axis * 2 a trigger or a
// stick pushed toward +, one more toward -. -1 for a name that is none of them.
constexpr int kPadDirectionBase = 32;

int padPressCode(const std::string& name)
{
    const GamepadButton button = gamepadButtonFromName(name);
    if (button != GamepadButton::Count)
    {
        return static_cast<int>(button);
    }
    const GamepadAxis trigger = gamepadAxisFromName(name);
    if (trigger == GamepadAxis::LeftTrigger || trigger == GamepadAxis::RightTrigger)
    {
        return kPadDirectionBase + static_cast<int>(trigger) * 2;
    }
    if (name.size() > 1 && (name.back() == '+' || name.back() == '-'))
    {
        const GamepadAxis stick = gamepadAxisFromName(name.substr(0, name.size() - 1));
        if (stick != GamepadAxis::Count && stick != GamepadAxis::LeftTrigger && stick != GamepadAxis::RightTrigger)
        {
            return kPadDirectionBase + static_cast<int>(stick) * 2 + (name.back() == '-' ? 1 : 0);
        }
    }
    return -1;
}

std::string padPressName(int code)
{
    if (code >= 0 && code < static_cast<int>(GamepadButton::Count))
    {
        return gamepadButtonName(static_cast<GamepadButton>(code));
    }
    const int rest = code - kPadDirectionBase;
    if (rest < 0 || rest >= static_cast<int>(GamepadAxis::Count) * 2)
    {
        return {};
    }
    const GamepadAxis axis = static_cast<GamepadAxis>(rest / 2);
    if (axis == GamepadAxis::LeftTrigger || axis == GamepadAxis::RightTrigger)
    {
        return gamepadAxisName(axis);
    }
    return std::string(gamepadAxisName(axis)) + ((rest % 2) != 0 ? "-" : "+");
}

// An analog axis of an axis action: 1 + GamepadAxis, negated for a "-" in front. 0 when unknown.
int padAxisCode(const std::string& name)
{
    const bool flip = !name.empty() && name[0] == '-';
    const GamepadAxis axis = gamepadAxisFromName(flip ? name.substr(1) : name);
    if (axis == GamepadAxis::Count)
    {
        return 0;
    }
    return flip ? -(1 + static_cast<int>(axis)) : 1 + static_cast<int>(axis);
}

std::string padAxisName(int code)
{
    const int index = (code < 0 ? -code : code) - 1;
    if (index < 0 || index >= static_cast<int>(GamepadAxis::Count))
    {
        return {};
    }
    return std::string(code < 0 ? "-" : "") + gamepadAxisName(static_cast<GamepadAxis>(index));
}

bool padPressDown(const Input& input, int code)
{
    if (code >= 0 && code < static_cast<int>(GamepadButton::Count))
    {
        return input.isGamepadDown(static_cast<GamepadButton>(code));
    }
    const int rest = code - kPadDirectionBase;
    if (rest < 0 || rest >= static_cast<int>(GamepadAxis::Count) * 2)
    {
        return false;
    }
    const float value = input.gamepadAxis(static_cast<GamepadAxis>(rest / 2));
    return (rest % 2) != 0 ? value <= -kGamepadPressThreshold : value >= kGamepadPressThreshold;
}

} // namespace

bool InputMap::pushScancode(int* dest, int& count, int cap, int scancode)
{
    if (scancode < 0 || count >= cap)
    {
        return false;
    }
    dest[count++] = scancode;
    return true;
}

bool InputMap::anyDown(const Input& input, const int* codes, int count)
{
    for (int i = 0; i < count; ++i)
    {
        if (input.isScancodeDown(codes[i]))
        {
            return true;
        }
    }
    return false;
}

bool InputMap::anyPressed(const Input& input, const int* codes, int count)
{
    for (int i = 0; i < count; ++i)
    {
        if (input.wasScancodePressed(codes[i]))
        {
            return true;
        }
    }
    return false;
}

bool InputMap::buildAction(const InputActionDesc& desc, Action& action, std::string& error)
{
    action = Action{};
    if (desc.name.empty())
    {
        error = "action name is empty";
        return false;
    }
    action.name = desc.name;
    action.axis = desc.axis;
    action.menu = desc.menu;
    action.yieldToText = desc.yieldToText;

    auto takeKeys = [&](const std::string* src, int srcCount, int* dest, int& destCount) -> bool {
        const int n = srcCount < kMaxKeys ? srcCount : kMaxKeys;
        for (int i = 0; i < n; ++i)
        {
            if (src[i].empty())
            {
                continue;
            }
            const int code = scancodeFromName(src[i], false);
            if (code < 0)
            {
                error = "unknown key '" + src[i] + "'";
                return false;
            }
            if (!pushScancode(dest, destCount, kMaxKeys, code))
            {
                break;
            }
        }
        return true;
    };

    auto takePads = [&](const std::string* src, int srcCount, int* dest, int& destCount) -> bool {
        const int n = srcCount < kMaxGamepad ? srcCount : kMaxGamepad;
        for (int i = 0; i < n; ++i)
        {
            if (src[i].empty())
            {
                continue;
            }
            const int code = padPressCode(src[i]);
            if (code < 0)
            {
                error = "unknown gamepad input '" + src[i] + "'";
                return false;
            }
            dest[destCount++] = code;
        }
        return true;
    };

    if (action.axis)
    {
        if (!takeKeys(desc.positive, desc.positiveCount, action.positive, action.positiveCount) ||
            !takeKeys(desc.negative, desc.negativeCount, action.negative, action.negativeCount) ||
            !takePads(desc.gamepadPositive, desc.gamepadPositiveCount, action.padPositive, action.padPositiveCount) ||
            !takePads(desc.gamepadNegative, desc.gamepadNegativeCount, action.padNegative, action.padNegativeCount))
        {
            return false;
        }
        const int n = desc.gamepadCount < kMaxGamepad ? desc.gamepadCount : kMaxGamepad;
        for (int i = 0; i < n; ++i)
        {
            if (desc.gamepad[i].empty())
            {
                continue;
            }
            const int code = padAxisCode(desc.gamepad[i]);
            if (code == 0)
            {
                error = "unknown gamepad axis '" + desc.gamepad[i] + "'";
                return false;
            }
            action.padAxes[action.padAxisCount++] = code;
        }
    }
    else
    {
        if (!takeKeys(desc.keys, desc.keyCount, action.keys, action.keyCount))
        {
            return false;
        }
        const int mouseN = desc.mouseCount < kMaxMice ? desc.mouseCount : kMaxMice;
        for (int i = 0; i < mouseN; ++i)
        {
            if (desc.mice[i].empty())
            {
                continue;
            }
            const int mouse = mouseFromName(desc.mice[i], false);
            if (mouse < 0)
            {
                error = "unknown mouse button '" + desc.mice[i] + "'";
                return false;
            }
            action.mice[action.mouseCount++] = mouse;
        }
        if (!takePads(desc.gamepad, desc.gamepadCount, action.pads, action.padCount))
        {
            return false;
        }
    }
    return true;
}

void InputMap::fillDesc(const Action& action, InputActionDesc& out)
{
    out = InputActionDesc{};
    out.name = action.name;
    out.axis = action.axis;
    out.menu = action.menu;
    out.yieldToText = action.yieldToText;
    if (action.axis)
    {
        for (int i = 0; i < action.positiveCount; ++i)
        {
            const char* name = scancodeName(action.positive[i]);
            if (name && name[0])
            {
                out.positive[out.positiveCount++] = name;
            }
        }
        for (int i = 0; i < action.negativeCount; ++i)
        {
            const char* name = scancodeName(action.negative[i]);
            if (name && name[0])
            {
                out.negative[out.negativeCount++] = name;
            }
        }
        for (int i = 0; i < action.padAxisCount; ++i)
        {
            out.gamepad[out.gamepadCount++] = padAxisName(action.padAxes[i]);
        }
        for (int i = 0; i < action.padPositiveCount; ++i)
        {
            out.gamepadPositive[out.gamepadPositiveCount++] = padPressName(action.padPositive[i]);
        }
        for (int i = 0; i < action.padNegativeCount; ++i)
        {
            out.gamepadNegative[out.gamepadNegativeCount++] = padPressName(action.padNegative[i]);
        }
    }
    else
    {
        for (int i = 0; i < action.keyCount; ++i)
        {
            const char* name = scancodeName(action.keys[i]);
            if (name && name[0])
            {
                out.keys[out.keyCount++] = name;
            }
        }
        for (int i = 0; i < action.mouseCount; ++i)
        {
            if (const char* name = mouseToName(action.mice[i]))
            {
                out.mice[out.mouseCount++] = name;
            }
        }
        for (int i = 0; i < action.padCount; ++i)
        {
            out.gamepad[out.gamepadCount++] = padPressName(action.pads[i]);
        }
    }
}

bool InputMap::load(const std::string& path, std::string& error)
{
    return load(std::filesystem::path(path), error);
}

bool InputMap::load(const std::filesystem::path& path, std::string& error)
{
    m_count = 0;
    const auto resolved = path.is_absolute() ? path : resolveResourcePath(path);
    mh::JsonFile file(resolved);
    if (!file)
    {
        error = "could not open " + pathToUtf8(resolved);
        return false;
    }

    nlohmann::json json;
    try
    {
        file >> json;
    }
    catch (const std::exception& ex)
    {
        error = ex.what();
        return false;
    }

    if (!json.contains("actions") || !json["actions"].is_array())
    {
        error = "input map needs an actions array";
        return false;
    }

    try
    {
    for (const auto& entry : json["actions"])
    {
        if (!entry.is_object() || m_count >= static_cast<int>(sizeof(m_actions) / sizeof(m_actions[0])))
        {
            continue;
        }
        if (!entry.contains("name") || !entry["name"].is_string())
        {
            continue;
        }
        Action action;
        action.name = entry["name"].get<std::string>();
        const std::string type = entry.value("type", "button");
        action.axis = type == "axis";
        const std::string context = entry.value("context", "gameplay");
        action.menu = context == "menu";
        action.yieldToText = entry.value("yieldToText", false);

        auto takeKeys = [&](const char* field, int* dest, int& count) {
            if (!entry.contains(field) || !entry[field].is_array())
            {
                return;
            }
            for (const auto& key : entry[field])
            {
                if (!key.is_string())
                {
                    continue;
                }
                pushScancode(dest, count, 8, scancodeFromName(key.get<std::string>(), true));
            }
        };

        // Gamepad lists: an unknown name is logged and left out, as an unknown key is.
        auto takePadList = [&](const char* field, bool analog, int* dest, int& count) {
            if (!entry.contains(field) || !entry[field].is_array())
            {
                return;
            }
            for (const auto& item : entry[field])
            {
                if (!item.is_string() || count >= kMaxGamepad)
                {
                    continue;
                }
                const std::string name = item.get<std::string>();
                const int code = analog ? padAxisCode(name) : padPressCode(name);
                if (analog ? code == 0 : code < 0)
                {
                    logError("InputMap: unknown gamepad %s '%s'", analog ? "axis" : "input", name.c_str());
                    continue;
                }
                dest[count++] = code;
            }
        };

        if (action.axis)
        {
            takeKeys("positive", action.positive, action.positiveCount);
            takeKeys("negative", action.negative, action.negativeCount);
            takePadList("gamepad", true, action.padAxes, action.padAxisCount);
            takePadList("gamepadPositive", false, action.padPositive, action.padPositiveCount);
            takePadList("gamepadNegative", false, action.padNegative, action.padNegativeCount);
        }
        else if (entry.contains("bindings") && entry["bindings"].is_array())
        {
            for (const auto& binding : entry["bindings"])
            {
                if (!binding.is_object())
                {
                    continue;
                }
                if (binding.contains("key") && binding["key"].is_string())
                {
                    pushScancode(
                        action.keys,
                        action.keyCount,
                        8,
                        scancodeFromName(binding["key"].get<std::string>(), true));
                }
                if (binding.contains("mouse") && binding["mouse"].is_string())
                {
                    const int mouse = mouseFromName(binding["mouse"].get<std::string>(), true);
                    if (mouse >= 0 && action.mouseCount < 4)
                    {
                        action.mice[action.mouseCount++] = mouse;
                    }
                }
                if (binding.contains("gamepad") && binding["gamepad"].is_string())
                {
                    const std::string name = binding["gamepad"].get<std::string>();
                    const int code = padPressCode(name);
                    if (code < 0)
                    {
                        logError("InputMap: unknown gamepad input '%s'", name.c_str());
                    }
                    else if (action.padCount < kMaxGamepad)
                    {
                        action.pads[action.padCount++] = code;
                    }
                }
            }
        }

        m_actions[m_count++] = action;
    }
    }
    catch (const std::exception& ex)
    {
        error = ex.what();
        return false;
    }

    if (m_count <= 0)
    {
        error = "input map has no actions";
        return false;
    }

    logInfo("InputMap: %d actions from %s", m_count, pathToUtf8(resolved).c_str());
    return true;
}

bool InputMap::save(const std::string& path, std::string* error) const
{
    return save(std::filesystem::path(path), error);
}

bool InputMap::save(const std::filesystem::path& path, std::string* error) const
{
    std::string localError;
    std::string& err = error ? *error : localError;
    err.clear();

    if (m_count <= 0)
    {
        err = "cannot save empty input map";
        return false;
    }

    nlohmann::json root = nlohmann::json::object();
    nlohmann::json actions = nlohmann::json::array();
    for (int i = 0; i < m_count; ++i)
    {
        const Action& action = m_actions[i];
        nlohmann::json entry = nlohmann::json::object();
        entry["name"] = action.name;
        entry["type"] = action.axis ? "axis" : "button";
        entry["context"] = action.menu ? "menu" : "gameplay";
        if (action.menu && action.yieldToText)
        {
            entry["yieldToText"] = true;
        }
        if (action.axis)
        {
            nlohmann::json positive = nlohmann::json::array();
            nlohmann::json negative = nlohmann::json::array();
            for (int k = 0; k < action.positiveCount; ++k)
            {
                const char* name = scancodeName(action.positive[k]);
                if (name && name[0])
                {
                    positive.push_back(name);
                }
            }
            for (int k = 0; k < action.negativeCount; ++k)
            {
                const char* name = scancodeName(action.negative[k]);
                if (name && name[0])
                {
                    negative.push_back(name);
                }
            }
            entry["positive"] = std::move(positive);
            entry["negative"] = std::move(negative);
            // Only once bound: a map with no gamepad writes no gamepad keys.
            if (action.padAxisCount > 0)
            {
                nlohmann::json axes = nlohmann::json::array();
                for (int k = 0; k < action.padAxisCount; ++k)
                {
                    axes.push_back(padAxisName(action.padAxes[k]));
                }
                entry["gamepad"] = std::move(axes);
            }
            if (action.padPositiveCount > 0)
            {
                nlohmann::json pads = nlohmann::json::array();
                for (int k = 0; k < action.padPositiveCount; ++k)
                {
                    pads.push_back(padPressName(action.padPositive[k]));
                }
                entry["gamepadPositive"] = std::move(pads);
            }
            if (action.padNegativeCount > 0)
            {
                nlohmann::json pads = nlohmann::json::array();
                for (int k = 0; k < action.padNegativeCount; ++k)
                {
                    pads.push_back(padPressName(action.padNegative[k]));
                }
                entry["gamepadNegative"] = std::move(pads);
            }
        }
        else
        {
            nlohmann::json bindings = nlohmann::json::array();
            for (int k = 0; k < action.keyCount; ++k)
            {
                const char* name = scancodeName(action.keys[k]);
                if (name && name[0])
                {
                    bindings.push_back({{"key", name}});
                }
            }
            for (int m = 0; m < action.mouseCount; ++m)
            {
                if (const char* name = mouseToName(action.mice[m]))
                {
                    bindings.push_back({{"mouse", name}});
                }
            }
            for (int g = 0; g < action.padCount; ++g)
            {
                bindings.push_back({{"gamepad", padPressName(action.pads[g])}});
            }
            entry["bindings"] = std::move(bindings);
        }
        actions.push_back(std::move(entry));
    }
    root["actions"] = std::move(actions);

    const std::string text = root.dump(2) + "\n";
    if (!writeAtomic(path, text, err))
    {
        return false;
    }
    logInfo("InputMap: saved %d actions to %s", m_count, pathToUtf8(path).c_str());
    return true;
}

bool InputMap::actionDescAt(std::size_t index, InputActionDesc& out) const
{
    if (index >= static_cast<std::size_t>(m_count))
    {
        return false;
    }
    fillDesc(m_actions[static_cast<int>(index)], out);
    return true;
}

bool InputMap::replaceActions(const InputActionDesc* actions, std::size_t count, std::string& error)
{
    error.clear();
    if (!actions && count > 0)
    {
        error = "null actions";
        return false;
    }
    if (count == 0)
    {
        error = "cannot replace with zero actions";
        return false;
    }
    if (count > static_cast<std::size_t>(kMaxActions))
    {
        error = "too many actions (max " + std::to_string(kMaxActions) + ")";
        return false;
    }

    Action built[kMaxActions]{};
    for (std::size_t i = 0; i < count; ++i)
    {
        if (!buildAction(actions[i], built[i], error))
        {
            return false;
        }
        for (std::size_t j = 0; j < i; ++j)
        {
            if (built[j].name == built[i].name)
            {
                error = "duplicate action name '" + built[i].name + "'";
                return false;
            }
        }
    }

    m_count = static_cast<int>(count);
    for (int i = 0; i < m_count; ++i)
    {
        m_actions[i] = built[i];
    }
    for (int i = m_count; i < kMaxActions; ++i)
    {
        m_actions[i] = Action{};
    }
    return true;
}

void InputMap::noteHeld(const Input& input)
{
    for (int i = 0; i < m_count; ++i)
    {
        Action& action = m_actions[i];
        action.gestureSuppressed = false;
        if (action.axis)
        {
            action.prevDown = false;
            continue;
        }
        bool down = anyDown(input, action.keys, action.keyCount);
        for (int m = 0; m < action.mouseCount; ++m)
        {
            const auto button = static_cast<MouseButton>(action.mice[m]);
            if (input.isMouseDown(button))
            {
                down = true;
            }
        }
        for (int g = 0; g < action.padCount; ++g)
        {
            action.padHeld[g] = padPressDown(input, action.pads[g]);
            down = down || action.padHeld[g];
        }
        action.prevDown = down;
    }
}

void InputMap::evaluate(const Input& input)
{
    for (int i = 0; i < m_count; ++i)
    {
        Action& action = m_actions[i];
        if (action.axis)
        {
            const float positive = anyDown(input, action.positive, action.positiveCount) ? 1.f : 0.f;
            const float negative = anyDown(input, action.negative, action.negativeCount) ? 1.f : 0.f;
            // The binding farthest from rest wins: keys and gamepad buttons are whole steps,
            // a stick or a trigger its value past the dead zone.
            float value = positive - negative;
            const auto consider = [&value](float candidate) {
                if ((candidate < 0.f ? -candidate : candidate) > (value < 0.f ? -value : value))
                {
                    value = candidate;
                }
            };
            float padStep = 0.f;
            for (int g = 0; g < action.padPositiveCount; ++g)
            {
                padStep += padPressDown(input, action.padPositive[g]) ? 1.f : 0.f;
            }
            for (int g = 0; g < action.padNegativeCount; ++g)
            {
                padStep -= padPressDown(input, action.padNegative[g]) ? 1.f : 0.f;
            }
            consider(padStep > 1.f ? 1.f : (padStep < -1.f ? -1.f : padStep));
            for (int g = 0; g < action.padAxisCount; ++g)
            {
                const int code = action.padAxes[g];
                const GamepadAxis axis = static_cast<GamepadAxis>((code < 0 ? -code : code) - 1);
                const float live = input.gamepadAxisDeadzoned(axis);
                consider(code < 0 ? -live : live);
            }
            action.axisValue = value;
            action.down = false;
            action.pressed = false;
            action.released = false;
            continue;
        }

        bool down = anyDown(input, action.keys, action.keyCount);
        bool pressed = anyPressed(input, action.keys, action.keyCount);
        for (int m = 0; m < action.mouseCount; ++m)
        {
            const auto button = static_cast<MouseButton>(action.mice[m]);
            if (input.isMouseDown(button))
            {
                down = true;
            }
            if (input.wasMousePressed(button))
            {
                pressed = true;
            }
        }
        for (int g = 0; g < action.padCount; ++g)
        {
            const bool held = padPressDown(input, action.pads[g]);
            // A button's own edge; a trigger or a stick direction crossing the threshold.
            const int code = action.pads[g];
            const bool edge = code < static_cast<int>(GamepadButton::Count)
                                  ? input.wasGamepadPressed(static_cast<GamepadButton>(code))
                                  : held && !action.padHeld[g];
            action.padHeld[g] = held;
            down = down || held;
            pressed = pressed || edge;
        }
        action.released = action.prevDown && !down;
        action.down = down;
        action.pressed = pressed;
        action.prevDown = down;
        action.axisValue = 0.f;
    }
}

void InputMap::applyCapture(bool textFocused, bool pointerCaptured)
{
    for (int i = 0; i < m_count; ++i)
    {
        Action& action = m_actions[i];
        if (action.axis)
        {
            const bool suppress = !action.menu && (textFocused || pointerCaptured);
            action.outAxis = suppress ? 0.f : action.axisValue;
            action.outDown = false;
            action.outPressed = false;
            action.outReleased = false;
            continue;
        }

        const bool suppressNow = action.menu ? (action.yieldToText && textFocused)
                                             : (textFocused || pointerCaptured);
        if (action.pressed)
        {
            action.gestureSuppressed = suppressNow;
        }

        if (action.gestureSuppressed)
        {
            action.outDown = false;
            action.outPressed = false;
            action.outReleased = false;
            action.outAxis = 0.f;
        }
        else
        {
            action.outDown = action.down;
            action.outPressed = action.pressed;
            action.outReleased = action.released;
            action.outAxis = action.axisValue;
        }

        if (!action.down)
        {
            action.gestureSuppressed = false;
        }
    }
}

void InputMap::silence()
{
    for (int i = 0; i < m_count; ++i)
    {
        Action& action = m_actions[i];
        if (!action.axis && action.down)
        {
            action.gestureSuppressed = true;
        }
        action.outDown = false;
        action.outPressed = false;
        action.outReleased = false;
        action.outAxis = 0.f;
    }
}

const InputMap::Action* InputMap::find(const char* name) const
{
    if (!name)
    {
        return nullptr;
    }
    for (int i = 0; i < m_count; ++i)
    {
        if (m_actions[i].name == name)
        {
            return &m_actions[i];
        }
    }
    return nullptr;
}

bool InputMap::down(const char* name) const
{
    const Action* action = find(name);
    return action && action->outDown;
}

bool InputMap::pressed(const char* name) const
{
    const Action* action = find(name);
    return action && action->outPressed;
}

bool InputMap::released(const char* name) const
{
    const Action* action = find(name);
    return action && action->outReleased;
}

float InputMap::axis(const char* name) const
{
    const Action* action = find(name);
    return action ? action->outAxis : 0.f;
}

} // namespace mh
