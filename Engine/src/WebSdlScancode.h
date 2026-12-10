#pragma once

// SDL USB HID scancode numbers for the web player. The desktop player gets these
// from SDL.h. input.json names stay the SDL names ("W", "Left Shift", "Escape").

#include <cctype>
#include <string>

// Desktop tests include SDL first. The web player has no SDL headers.
#ifndef SDL_scancode_h_
enum SDL_Scancode
{
    SDL_SCANCODE_UNKNOWN = 0,
    SDL_SCANCODE_A = 4,
    SDL_SCANCODE_D = 7,
    SDL_SCANCODE_P = 19,
    SDL_SCANCODE_S = 22,
    SDL_SCANCODE_W = 26,
    SDL_SCANCODE_RETURN = 40,
    SDL_SCANCODE_ESCAPE = 41,
    SDL_SCANCODE_BACKSPACE = 42,
    SDL_SCANCODE_SPACE = 44,
    SDL_SCANCODE_LEFTBRACKET = 47,
    SDL_SCANCODE_RIGHTBRACKET = 48,
    SDL_SCANCODE_F1 = 58,
    SDL_SCANCODE_F2 = 59,
    SDL_SCANCODE_F6 = 63,
    SDL_SCANCODE_F7 = 64,
    SDL_SCANCODE_F8 = 65,
    SDL_SCANCODE_F9 = 66,
    SDL_SCANCODE_F10 = 67,
    SDL_SCANCODE_F11 = 68,
    SDL_SCANCODE_F12 = 69,
    SDL_SCANCODE_DELETE = 76,
    SDL_SCANCODE_RIGHT = 79,
    SDL_SCANCODE_LEFT = 80,
    SDL_SCANCODE_DOWN = 81,
    SDL_SCANCODE_UP = 82,
    SDL_SCANCODE_KP_ENTER = 88,
};
#endif

inline int webScancodeFromName(const std::string& name)
{
    std::string key;
    key.reserve(name.size());
    for (unsigned char c : name)
    {
        if (c == '-' || c == '_')
        {
            c = ' ';
        }
        key.push_back(static_cast<char>(std::tolower(c)));
    }
    while (!key.empty() && key.front() == ' ')
    {
        key.erase(key.begin());
    }
    while (!key.empty() && key.back() == ' ')
    {
        key.pop_back();
    }
    if (key.size() == 1 && key[0] >= 'a' && key[0] <= 'z')
    {
        return 4 + (key[0] - 'a');
    }
    if (key.size() == 1 && key[0] >= '1' && key[0] <= '9')
    {
        return 30 + (key[0] - '1');
    }
    if (key == "0")
    {
        return 39;
    }
    // SDL_GetScancodeName uses these characters. input.json stores the same strings.
    if (key.size() == 1)
    {
        switch (key[0])
        {
        case '=': return 46;
        case '[': return 47;
        case ']': return 48;
        case '\\': return 49;
        case '#': return 50;
        case ';': return 51;
        case '\'': return 52;
        case '`': return 53;
        case ',': return 54;
        case '.': return 55;
        case '/': return 56;
        default: break;
        }
    }

    struct Named
    {
        const char* name;
        int code;
    };
    static constexpr Named kNamed[] = {
        {"return", 40},
        {"enter", 40},
        {"escape", 41},
        {"backspace", 42},
        {"tab", 43},
        {"space", 44},
        {"minus", 45},
        {"equals", 46},
        {"left bracket", 47},
        {"right bracket", 48},
        {"backslash", 49},
        {"semicolon", 51},
        {"apostrophe", 52},
        {"grave", 53},
        {"comma", 54},
        {"period", 55},
        {"slash", 56},
        {"capslock", 57},
        {"caps lock", 57},
        {"f1", 58},
        {"f2", 59},
        {"f3", 60},
        {"f4", 61},
        {"f5", 62},
        {"f6", 63},
        {"f7", 64},
        {"f8", 65},
        {"f9", 66},
        {"f10", 67},
        {"f11", 68},
        {"f12", 69},
        {"printscreen", 70},
        {"scrolllock", 71},
        {"pause", 72},
        {"insert", 73},
        {"home", 74},
        {"pageup", 75},
        {"page up", 75},
        {"delete", 76},
        {"end", 77},
        {"pagedown", 78},
        {"page down", 78},
        {"right", 79},
        {"left", 80},
        {"down", 81},
        {"up", 82},
        {"numlock", 83},
        {"kp divide", 84},
        {"kp multiply", 85},
        {"kp minus", 86},
        {"kp plus", 87},
        {"kp enter", 88},
        {"keypad enter", 88},
        {"kp 1", 89},
        {"kp 2", 90},
        {"kp 3", 91},
        {"kp 4", 92},
        {"kp 5", 93},
        {"kp 6", 94},
        {"kp 7", 95},
        {"kp 8", 96},
        {"kp 9", 97},
        {"kp 0", 98},
        {"kp period", 99},
        {"left ctrl", 224},
        {"left shift", 225},
        {"left alt", 226},
        {"left gui", 227},
        {"right ctrl", 228},
        {"right shift", 229},
        {"right alt", 230},
        {"right gui", 231},
        {"lctrl", 224},
        {"lshift", 225},
        {"lalt", 226},
        {"lgui", 227},
        {"rctrl", 228},
        {"rshift", 229},
        {"ralt", 230},
        {"rgui", 231},
    };
    for (const Named& entry : kNamed)
    {
        if (key == entry.name)
        {
            return entry.code;
        }
    }
    return -1;
}

inline const char* webScancodeName(int code)
{
    if (code >= 4 && code <= 29)
    {
        static char letters[26][2] = {};
        for (int i = 0; i < 26; ++i)
        {
            letters[i][0] = static_cast<char>('A' + i);
        }
        return letters[code - 4];
    }
    if (code >= 30 && code <= 38)
    {
        static char digits[9][2] = {};
        for (int i = 0; i < 9; ++i)
        {
            digits[i][0] = static_cast<char>('1' + i);
        }
        return digits[code - 30];
    }
    switch (code)
    {
    case 39: return "0";
    case 40: return "Return";
    case 41: return "Escape";
    case 42: return "Backspace";
    case 43: return "Tab";
    case 44: return "Space";
    case 45: return "-";
    case 46: return "=";
    case 47: return "[";
    case 48: return "]";
    case 49: return "\\";
    case 50: return "#";
    case 51: return ";";
    case 52: return "'";
    case 53: return "`";
    case 54: return ",";
    case 55: return ".";
    case 56: return "/";
    case 57: return "CapsLock";
    case 58: return "F1";
    case 59: return "F2";
    case 60: return "F3";
    case 61: return "F4";
    case 62: return "F5";
    case 63: return "F6";
    case 64: return "F7";
    case 65: return "F8";
    case 66: return "F9";
    case 67: return "F10";
    case 68: return "F11";
    case 69: return "F12";
    case 70: return "PrintScreen";
    case 71: return "ScrollLock";
    case 72: return "Pause";
    case 73: return "Insert";
    case 74: return "Home";
    case 75: return "PageUp";
    case 76: return "Delete";
    case 77: return "End";
    case 78: return "PageDown";
    case 79: return "Right";
    case 80: return "Left";
    case 81: return "Down";
    case 82: return "Up";
    case 83: return "Numlock";
    case 84: return "Keypad /";
    case 85: return "Keypad *";
    case 86: return "Keypad -";
    case 87: return "Keypad +";
    case 88: return "Keypad Enter";
    case 89: return "Keypad 1";
    case 90: return "Keypad 2";
    case 91: return "Keypad 3";
    case 92: return "Keypad 4";
    case 93: return "Keypad 5";
    case 94: return "Keypad 6";
    case 95: return "Keypad 7";
    case 96: return "Keypad 8";
    case 97: return "Keypad 9";
    case 98: return "Keypad 0";
    case 99: return "Keypad .";
    case 224: return "Left Ctrl";
    case 225: return "Left Shift";
    case 226: return "Left Alt";
    case 227: return "Left GUI";
    case 228: return "Right Ctrl";
    case 229: return "Right Shift";
    case 230: return "Right Alt";
    case 231: return "Right GUI";
    default: return "";
    }
}
