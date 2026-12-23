#include "MostlyHarmless/SaveData.h"

#include "FilesJson.h"
#include "MostlyHarmless/Log.h"
#include "MostlyHarmless/Paths.h"
#include "Platform.h"

#include <algorithm>
#include <cstdlib>
#include <fstream>
#include <sstream>

#ifdef __EMSCRIPTEN__
#include <emscripten.h>
#endif

namespace mh::save
{

namespace
{

constexpr const char* kExtension = ".sav";

std::string& givenName()
{
    static std::string name;
    return name;
}

std::filesystem::path& givenFolder()
{
    static std::filesystem::path folder;
    return folder;
}

std::string tidyName(const std::string& name)
{
    std::string out;
    for (const char c : name)
    {
        const bool kept = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == ' ' || c == '-' || c == '_' || c == '.';
        out.push_back(kept ? c : '_');
    }
    while (!out.empty() && (out.back() == ' ' || out.back() == '.'))
    {
        out.pop_back();
    }
    while (!out.empty() && out.front() == ' ')
    {
        out.erase(out.begin());
    }
    if (out.size() > 64)
    {
        out.resize(64);
    }
    return out.empty() ? std::string("game") : out;
}

// The name the project gives its executable.
std::string projectName()
{
    JsonFile file(contentDir() / "project.json");
    if (!file)
    {
        return {};
    }
    try
    {
        nlohmann::json json;
        file >> json;
        if (json.is_object() && json.contains("executable") && json["executable"].is_string())
        {
            return json["executable"].get<std::string>();
        }
    }
    catch (const std::exception&)
    {
    }
    return {};
}

#ifdef __EMSCRIPTEN__

// localStorage throws when a page is allowed no storage, and when it is full.
EM_JS(int, mhSaveWrite, (const char* key, const char* text), {
    try {
        localStorage.setItem(UTF8ToString(key), UTF8ToString(text));
        return 1;
    } catch (e) {
        return 0;
    }
});

// The caller frees it. Null when there is no such key.
EM_JS(char*, mhSaveRead, (const char* key), {
    try {
        var value = localStorage.getItem(UTF8ToString(key));
        if (value === null) {
            return 0;
        }
        var size = lengthBytesUTF8(value) + 1;
        var out = _malloc(size);
        stringToUTF8(value, out, size);
        return out;
    } catch (e) {
        return 0;
    }
});

EM_JS(int, mhSaveRemove, (const char* key), {
    try {
        var name = UTF8ToString(key);
        if (localStorage.getItem(name) === null) {
            return 0;
        }
        localStorage.removeItem(name);
        return 1;
    } catch (e) {
        return 0;
    }
});

// The keys that start with a prefix, without it, a line each. The caller frees it.
EM_JS(char*, mhSaveList, (const char* prefix), {
    var names = [];
    try {
        var start = UTF8ToString(prefix);
        for (var i = 0; i < localStorage.length; ++i) {
            var key = localStorage.key(i);
            if (key !== null && key.indexOf(start) === 0) {
                names.push(key.substring(start.length));
            }
        }
    } catch (e) {
    }
    var text = names.join('\n');
    var size = lengthBytesUTF8(text) + 1;
    var out = _malloc(size);
    stringToUTF8(text, out, size);
    return out;
});

std::string keyOf(const std::string& slot)
{
    return "mh.save." + gameName() + "." + slot;
}

#else

std::filesystem::path userFolder()
{
#if defined(_WIN32)
    if (const wchar_t* base = _wgetenv(L"APPDATA"))
    {
        if (base[0] != L'\0')
        {
            return std::filesystem::path(base);
        }
    }
#elif defined(__APPLE__)
    if (const char* home = std::getenv("HOME"))
    {
        if (home[0] != '\0')
        {
            return std::filesystem::path(home) / "Library" / "Application Support";
        }
    }
#else
    if (const char* data = std::getenv("XDG_DATA_HOME"))
    {
        if (data[0] != '\0')
        {
            return std::filesystem::path(data);
        }
    }
    if (const char* home = std::getenv("HOME"))
    {
        if (home[0] != '\0')
        {
            return std::filesystem::path(home) / ".local" / "share";
        }
    }
#endif
    // No folder of the user's: beside the game.
    return executableDir();
}

std::filesystem::path folder()
{
    if (!givenFolder().empty())
    {
        return givenFolder();
    }
    return userFolder() / pathFromUtf8(gameName()) / "saves";
}

std::filesystem::path fileOf(const std::string& slot)
{
    return folder() / (slot + kExtension);
}

#endif

} // namespace

bool validSlot(const std::string& slot)
{
    if (slot.empty() || slot.size() > 64)
    {
        return false;
    }
    for (const char c : slot)
    {
        if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '-' || c == '_'))
        {
            return false;
        }
    }
    return true;
}

void setGameName(const std::string& name)
{
    givenName() = name.empty() ? std::string() : tidyName(name);
}

std::string gameName()
{
    return givenName().empty() ? tidyName(projectName()) : givenName();
}

void setFolder(const std::filesystem::path& folder)
{
    givenFolder() = folder;
}

#ifdef __EMSCRIPTEN__

std::string location()
{
    return "localStorage";
}

bool write(const std::string& slot, const std::string& text)
{
    if (!validSlot(slot))
    {
        logError("Save: '%s' is not a slot's name (1 to 64 letters, digits, '-' and '_')", slot.c_str());
        return false;
    }
    if (text.find('\0') != std::string::npos)
    {
        logError("Save '%s': a save is text, and this one has a zero byte in it", slot.c_str());
        return false;
    }
    if (mhSaveWrite(keyOf(slot).c_str(), text.c_str()) == 0)
    {
        logError("Save '%s': the browser did not keep it (no storage for this page, or it is full)", slot.c_str());
        return false;
    }
    return true;
}

bool read(const std::string& slot, std::string& text)
{
    if (!validSlot(slot))
    {
        return false;
    }
    char* found = mhSaveRead(keyOf(slot).c_str());
    if (!found)
    {
        return false;
    }
    text = found;
    std::free(found);
    return true;
}

bool exists(const std::string& slot)
{
    std::string text;
    return read(slot, text);
}

bool remove(const std::string& slot)
{
    return validSlot(slot) && mhSaveRemove(keyOf(slot).c_str()) != 0;
}

std::vector<std::string> list()
{
    std::vector<std::string> slots;
    char* found = mhSaveList(keyOf(std::string()).c_str());
    if (!found)
    {
        return slots;
    }
    std::istringstream lines(found);
    std::free(found);
    std::string line;
    while (std::getline(lines, line))
    {
        if (validSlot(line))
        {
            slots.push_back(line);
        }
    }
    std::sort(slots.begin(), slots.end());
    return slots;
}

#else

std::string location()
{
    return pathToUtf8(folder());
}

bool write(const std::string& slot, const std::string& text)
{
    if (!validSlot(slot))
    {
        logError("Save: '%s' is not a slot's name (1 to 64 letters, digits, '-' and '_')", slot.c_str());
        return false;
    }
    if (text.find('\0') != std::string::npos)
    {
        logError("Save '%s': a save is text, and this one has a zero byte in it", slot.c_str());
        return false;
    }
    const std::filesystem::path file = fileOf(slot);
    std::error_code ec;
    std::filesystem::create_directories(file.parent_path(), ec);
    // Beside the old one first, then in its place: a game closed halfway leaves the old save.
    std::filesystem::path fresh = file;
    fresh += ".tmp";
    {
        std::ofstream out(fresh, std::ios::binary | std::ios::trunc);
        out.write(text.data(), static_cast<std::streamsize>(text.size()));
        out.flush();
        if (!out)
        {
            out.close();
            std::filesystem::remove(fresh, ec);
            logError("Save '%s': could not write '%s'", slot.c_str(), pathToUtf8(file).c_str());
            return false;
        }
    }
    std::filesystem::rename(fresh, file, ec);
    if (ec)
    {
        std::filesystem::remove(fresh, ec);
        logError("Save '%s': could not write '%s'", slot.c_str(), pathToUtf8(file).c_str());
        return false;
    }
    return true;
}

bool read(const std::string& slot, std::string& text)
{
    if (!validSlot(slot))
    {
        return false;
    }
    std::ifstream in(fileOf(slot), std::ios::binary);
    if (!in)
    {
        return false;
    }
    std::ostringstream held;
    held << in.rdbuf();
    text = held.str();
    return true;
}

bool exists(const std::string& slot)
{
    std::error_code ec;
    return validSlot(slot) && std::filesystem::is_regular_file(fileOf(slot), ec);
}

bool remove(const std::string& slot)
{
    std::error_code ec;
    return validSlot(slot) && std::filesystem::remove(fileOf(slot), ec);
}

std::vector<std::string> list()
{
    std::vector<std::string> slots;
    std::error_code ec;
    for (std::filesystem::directory_iterator it(folder(), ec), end; !ec && it != end; it.increment(ec))
    {
        if (it->is_regular_file(ec) && it->path().extension() == kExtension)
        {
            const std::string slot = pathToUtf8(it->path().stem());
            if (validSlot(slot))
            {
                slots.push_back(slot);
            }
        }
    }
    std::sort(slots.begin(), slots.end());
    return slots;
}

#endif

} // namespace mh::save
