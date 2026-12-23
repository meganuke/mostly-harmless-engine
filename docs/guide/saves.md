# Saved games

This topic covers `mh::save` (`MostlyHarmless/SaveData.h`): what a game keeps between one run and the next. There is no MCP tool for it; it is called from behaviours.

A save is a named slot of text. The same calls work in a desktop game and in a web game.

```cpp
#include "MostlyHarmless/SaveData.h"

// Keep.
nlohmann::json state = {{"level", 3}, {"coins", 120}};
if (!mh::save::write("slot1", state.dump()))
{
    // Could not be kept: the log has the reason.
}

// Bring back.
std::string text;
if (mh::save::read("slot1", text))
{
    const nlohmann::json state = nlohmann::json::parse(text, nullptr, false);
    if (state.is_object()) { level = state.value("level", 1); }
}
```

| Call | What it does |
| --- | --- |
| `write(slot, text)` | Keeps the text in the slot, in place of what it held. False when it could not. |
| `read(slot, text)` | Gives what the slot holds. False when there is no such slot, and `text` is left as it was. |
| `exists(slot)` | Whether there is such a slot. |
| `remove(slot)` | Deletes it. False when there was none. |
| `list()` | The names of the slots there are, in order of name. |
| `location()` | Where the saves are, for a message: the folder, or `localStorage` in a browser. |

## Slots

- A slot's name is 1 to 64 letters, digits, `-` and `_`. Any other name is refused: `write` logs it and every call answers false.
- The text is whatever the game writes, JSON as a rule. It cannot hold a zero byte: encode binary data as text.
- A game with several saves uses a slot each (`slot1`, `slot2`, `autosave`) and `list()` to show them. Settings go in a slot of their own (`settings`).

## Where they are kept

| Platform | Place |
| --- | --- |
| Windows | `%APPDATA%\<game>\saves\<slot>.sav` |
| Linux | `$XDG_DATA_HOME/<game>/saves/<slot>.sav`, or `~/.local/share/<game>/saves` |
| macOS | `~/Library/Application Support/<game>/saves/<slot>.sav` |
| Browser | The page's `localStorage`, under the key `mh.save.<game>.<slot>` |

- `<game>` is the name the project gives its executable (Project Settings, `executable` in `project.json`). Set it before shipping: every project that leaves it as `game` shares one folder.
- `mh::save::setGameName(name)`, called before the first save, gives another name: for two games that share saves, or a game that keeps those of an older name.
- On a desktop the file is written beside the old one and then put in its place, so a game closed halfway through a save leaves the old one whole.
- A browser keeps about five million characters for a whole site, saves of every game on it included, and forgets them when whoever plays clears the site's data. A page opened from another address (another host or port) has saves of its own. `write` answers false when the browser allows the page no storage or it is full.
- Running a project from the editor (Play) keeps the saves in the same place as the built game.

`mh::save::setFolder(path)` keeps the saves in a folder of your choice on a desktop, for a test or for a game that carries its saves with it. An empty path goes back to the user's folder.
