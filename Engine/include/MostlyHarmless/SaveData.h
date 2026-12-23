#pragma once

#include "MostlyHarmless/Api.h"

#include <filesystem>
#include <string>
#include <vector>

// What a game keeps between one run and the next: named slots of text, JSON as a rule,
// kept for whoever plays wherever the game runs. A game that goes through here saves the
// same way on a desktop and in a browser.
//
//   Windows   %APPDATA%\<game>\saves\<slot>.sav
//   Linux     $XDG_DATA_HOME/<game>/saves/<slot>.sav, or ~/.local/share/<game>/saves
//   macOS     ~/Library/Application Support/<game>/saves/<slot>.sav
//   Browser   the page's localStorage, under the key "mh.save.<game>.<slot>"
//
// <game> is the name the project gives its executable (project.json "executable"), or the
// one setGameName gave. A browser keeps about five million characters for a whole site, and
// forgets them when whoever plays clears the site's data.
namespace mh::save
{

// A slot's name: 1 to 64 letters, digits, '-' and '_'.
MH_API bool validSlot(const std::string& slot);

// Keeps `text` in a slot, in place of what it held. On a desktop the file is written beside
// the old one and then put in its place, so a game closed halfway leaves the old save whole.
// False for a name that is not a slot's, or when it cannot be kept (a full disk, a browser
// that allows a page no storage): the reason is logged.
MH_API bool write(const std::string& slot, const std::string& text);
// What a slot holds. False when there is no such slot, and `text` is left as it was.
MH_API bool read(const std::string& slot, std::string& text);
MH_API bool exists(const std::string& slot);
// False when there was no such slot.
MH_API bool remove(const std::string& slot);
// The slots there are, in order of name.
MH_API std::vector<std::string> list();

// The name the saves are kept under. Letters, digits, spaces, '-', '_' and '.' are kept,
// anything else becomes '_', and an empty name is "game". Give it before the first save
// when two games must share saves, or a game must keep those of an older name.
MH_API void setGameName(const std::string& name);
MH_API std::string gameName();

// Keeps the saves in this folder, in place of the user's own: for tests, and for a game
// that carries its saves with it. An empty path goes back. A browser has no folders.
MH_API void setFolder(const std::filesystem::path& folder);
// Where the saves are: the folder, as UTF-8, or "localStorage" in a browser.
MH_API std::string location();

} // namespace mh::save
