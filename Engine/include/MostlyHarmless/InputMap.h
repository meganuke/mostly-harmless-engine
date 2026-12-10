#pragma once

#include "MostlyHarmless/Api.h"

#include <cstddef>
#include <filesystem>
#include <string>

namespace mh
{

class Input;

// Edit / serialize descriptor for one action. Engine owns the on-disk schema;
// unknown JSON keys are dropped on save (faithful rewrite of known fields only).
struct InputActionDesc
{
    std::string name;
    bool axis = false;
    bool menu = false; // context "menu"; otherwise "gameplay"
    bool yieldToText = false;
    std::string keys[8]{};
    int keyCount = 0;
    std::string mice[4]{}; // "left" | "right" | "middle"
    int mouseCount = 0;
    std::string positive[8]{};
    int positiveCount = 0;
    std::string negative[8]{};
    int negativeCount = 0;
    // Gamepad (Input.h names). A button action: buttons, lefttrigger and righttrigger, and stick
    // directions leftx+ leftx- lefty+ lefty- rightx+ rightx- righty+ righty- (a trigger or a
    // direction is held past kGamepadPressThreshold). An axis action: analog axes, leftx to
    // righttrigger, each with a "-" in front to flip it.
    std::string gamepad[8]{};
    int gamepadCount = 0;
    // An axis action: what pushes it to +1 and to -1, named as a button action's gamepad.
    std::string gamepadPositive[8]{};
    int gamepadPositiveCount = 0;
    std::string gamepadNegative[8]{};
    int gamepadNegativeCount = 0;
};

// Named buttons and axes evaluated once per frame from the device snapshot: keys, mouse
// buttons, and any connected gamepad. An axis is the binding farthest from rest: a key or a
// gamepad button is -1, 0 or 1, a stick or a trigger its value past the dead zone.
// Bindings live in Content/input.json. Gameplay actions go quiet while UI has
// the pointer or keyboard. Menu actions stay live, except those marked yieldToText
// on a frame that began with a focused text field.
// A gameplay button latches that decision for the whole hold: a press swallowed
// by UI swallows the matching release, and a press that was delivered still
// releases if the cursor later moves onto a widget.
class MH_API InputMap
{
public:
    static constexpr int kMaxActions = 100;
    static constexpr int kMaxKeys = 8;
    static constexpr int kMaxMice = 4;
    static constexpr int kMaxGamepad = 8;

    bool load(const std::filesystem::path& path, std::string& error);
    bool load(const std::string& path, std::string& error);
    bool load(const char* path, std::string& error)
    {
        return load(std::string(path ? path : ""), error);
    }

    // Writes the same schema load reads (known fields only; unknown keys dropped).
    // Refuses empty maps. Atomic-enough: temp next to path, then rename/replace
    // without deleting the prior file until the new bytes are in place.
    bool save(const std::filesystem::path& path, std::string* error = nullptr) const;
    bool save(const std::string& path, std::string* error = nullptr) const;

    // Copy action i into out (string key/mouse names via SDL). Returns false if OOB.
    bool actionDescAt(std::size_t index, InputActionDesc& out) const;

    // Replace all actions from descs. Rejects count==0 and duplicate names.
    // Validates key/mouse names first; on failure the map is unchanged.
    // Caps: kMaxActions; <=kMaxKeys keys / <=kMaxMice mice / <=kMaxGamepad of each gamepad list.
    bool replaceActions(const InputActionDesc* actions, std::size_t count, std::string& error);

    void evaluate(const Input& input);
    // Latch held buttons from this snapshot and clear the UI gesture latch.
    // The next evaluate emits no release carried in from before the snapshot.
    // Replay calls it on the first taped frame so record and play start together.
    void noteHeld(const Input& input);
    void applyCapture(bool textFocused, bool pointerCaptured);
    // After applyCapture: every action reads as idle this frame, and a button held now stays
    // idle until it is let go (a cutscene took the input, Cutscene.h).
    void silence();

    bool down(const char* name) const;
    bool pressed(const char* name) const;
    bool released(const char* name) const;
    float axis(const char* name) const;

    std::size_t size() const { return static_cast<std::size_t>(m_count); }

private:
    struct Action;

    const Action* find(const char* name) const;
    static bool buildAction(const InputActionDesc& desc, Action& out, std::string& error);
    static void fillDesc(const Action& action, InputActionDesc& out);

    struct Action
    {
        std::string name;
        bool axis = false;
        bool menu = false;
        bool yieldToText = false;
        int keys[8]{};
        int keyCount = 0;
        int mice[4]{};
        int mouseCount = 0;
        int positive[8]{};
        int positiveCount = 0;
        int negative[8]{};
        int negativeCount = 0;
        // Gamepad press codes (padPressCode) of a button action, or that push an axis.
        int pads[8]{};
        int padCount = 0;
        bool padHeld[8]{};
        int padPositive[8]{};
        int padPositiveCount = 0;
        int padNegative[8]{};
        int padNegativeCount = 0;
        // An axis action's analog axes: 1 + GamepadAxis, negative when flipped.
        int padAxes[8]{};
        int padAxisCount = 0;
        bool down = false;
        bool pressed = false;
        bool released = false;
        bool prevDown = false;
        // Set on the down edge. Stays until the button is up so release matches press.
        bool gestureSuppressed = false;
        float axisValue = 0.f;
        bool outDown = false;
        bool outPressed = false;
        bool outReleased = false;
        float outAxis = 0.f;
    };

    static bool pushScancode(int* dest, int& count, int cap, int scancode);
    static bool anyDown(const Input& input, const int* codes, int count);
    static bool anyPressed(const Input& input, const int* codes, int count);

    Action m_actions[kMaxActions]{};
    int m_count = 0;
};

} // namespace mh
