#include "ProjectFileMove.h"

#include "ProjectFolder.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cctype>
#include <fstream>
#include <functional>
#include <map>
#include <sstream>
#include <system_error>
#include <utility>

namespace
{

namespace fs = std::filesystem;

std::string lowered(std::string text)
{
    for (char& c : text)
    {
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    }
    return text;
}

std::string utf8(const fs::path& path)
{
    return path.generic_u8string();
}

// One spelling for a file, however it was named: absolute, without "." and "..", in one case.
std::string keyOf(const fs::path& path)
{
    std::error_code ec;
    fs::path absolute = fs::absolute(path, ec);
    if (ec)
    {
        absolute = path;
    }
    return lowered(utf8(absolute.lexically_normal()));
}

// Whether a text is UTF-8 from end to end. One that is not (a name cut inside a character)
// is no path: a path made of it is refused by the system, in its own way on each.
bool validUtf8(const std::string& text)
{
    for (std::size_t i = 0; i < text.size();)
    {
        const unsigned char lead = static_cast<unsigned char>(text[i]);
        const int more = lead < 0x80 ? 0 : (lead >= 0xC2 && lead < 0xE0) ? 1 : (lead >= 0xE0 && lead < 0xF0) ? 2 : (lead >= 0xF0 && lead < 0xF5) ? 3 : -1;
        if (more < 0 || i + static_cast<std::size_t>(more) >= text.size() + (more == 0 ? 1u : 0u))
        {
            return false;
        }
        for (int k = 1; k <= more; ++k)
        {
            if ((static_cast<unsigned char>(text[i + static_cast<std::size_t>(k)]) & 0xC0) != 0x80)
            {
                return false;
            }
        }
        i += static_cast<std::size_t>(more) + 1;
    }
    return true;
}

// A path from the project's folder as it is kept here: forward slashes, no "." parts. False
// for one that is empty, absolute, leaves the folder or is not text.
bool cleaned(const std::string& given, std::string& out)
{
    if (!validUtf8(given) || given.find('\0') != std::string::npos)
    {
        return false;
    }
    std::string text = given;
    std::replace(text.begin(), text.end(), '\\', '/');
    std::vector<std::string> parts;
    std::stringstream stream(text);
    std::string part;
    while (std::getline(stream, part, '/'))
    {
        if (part.empty() || part == ".")
        {
            continue;
        }
        if (part == ".." || part.find(':') != std::string::npos)
        {
            return false;
        }
        // Windows takes a full stop or a blank at the end of a name away: "project.json."
        // would be project.json for the system, and another name for every check here.
        if (part.back() == '.' || part.back() == ' ')
        {
            return false;
        }
        parts.push_back(part);
    }
    if (parts.empty() || text.empty() || text[0] == '/')
    {
        return false;
    }
    out.clear();
    for (const std::string& each : parts)
    {
        out += (out.empty() ? "" : "/") + each;
    }
    return true;
}

// Folders of a project that hold what is built or imported, not what a game is made of, and
// those a tool keeps for itself.
// In any case of its letters: on a disk that does not tell them apart, source/ is Source/.
bool namedAs(const std::string& name, const char* folder)
{
    return lowered(name) == lowered(folder);
}

// A folder of the project's top that is not its content.
bool topReserved(const std::string& name)
{
    return namedAs(name, kProjectSourceFolder) || namedAs(name, kProjectBuildFolder) || namedAs(name, kProjectBehavioursFolder) ||
           namedAs(name, kProjectWebFolder);
}

bool inReserved(const std::string& relative)
{
    std::stringstream stream(relative);
    std::string part;
    std::vector<std::string> parts;
    while (std::getline(stream, part, '/'))
    {
        parts.push_back(part);
    }
    for (std::size_t i = 0; i + 1 < parts.size(); ++i)
    {
        // Source, Build, Behaviours and Web are the project's own, at its top; a hidden folder
        // is left alone wherever it is.
        if (parts[i][0] == '.' || (i == 0 && topReserved(parts[i])))
        {
            return true;
        }
    }
    return !parts.empty() && !parts.back().empty() && parts.back()[0] == '.';
}

// A file the engine opens by a name of its own, whatever a scene says (Files.cpp,
// engineReads): moved or renamed, the engine would no longer find it.
bool engineOpens(const std::string& relative)
{
    const std::string key = lowered(relative);
    return key == "project.json" || key == "input.json" || key == "scene.json" || key == "startup.txt" || key == "ui/pause.json" ||
           key == "ui/fonts/dejavusans.ttf" || key == "ui/fonts/default.fnt" || key.compare(0, 7, "locale/") == 0 ||
           key.compare(0, 8, "shaders/") == 0;
}

// The image a compressed copy stands for, when the name is one of a copy: its name without
// that ending, and the ending.
bool copyOf(const std::string& relative, std::string& image, std::string& ending)
{
    const std::string key = lowered(relative);
    for (const char* tail : {".bc7s.dds", ".bc7l.dds"})
    {
        const std::string end = tail;
        if (key.size() > end.size() && key.compare(key.size() - end.size(), end.size(), end) == 0)
        {
            image = relative.substr(0, relative.size() - end.size());
            ending = end;
            return true;
        }
    }
    return false;
}

std::string extensionOf(const std::string& relative)
{
    return lowered(utf8(fs::u8path(relative).extension()));
}

// The files that go where a file goes: an image's compressed copies, and the virtualized form
// of a mesh, which is found by the mesh's name.
std::vector<std::pair<std::string, std::string>> companions(const std::string& from, const std::string& to)
{
    std::vector<std::pair<std::string, std::string>> out;
    for (const char* tail : {".bc7s.dds", ".bc7l.dds"})
    {
        out.emplace_back(from + tail, to + tail);
    }
    if (extensionOf(from) == ".mhmesh")
    {
        const auto swapped = [](const std::string& file) {
            fs::path path = fs::u8path(file);
            path.replace_extension(".mhvmesh");
            return utf8(path);
        };
        out.emplace_back(swapped(from), swapped(to));
    }
    return out;
}

bool isFile(const fs::path& path)
{
    std::error_code ec;
    return fs::is_regular_file(path, ec);
}

bool readAll(const fs::path& file, std::string& out);

// Whether a JSON file names a file from its own folder that is not found from the project's:
// in another folder that name would point elsewhere. `named` is the first such name.
template <typename Json>
bool namesBeside(const Json& value, const fs::path& root, const fs::path& folder, std::string& named)
{
    if (value.is_string())
    {
        const std::string text = value.template get<std::string>();
        if (text.empty() || text.size() > 1024)
        {
            return false;
        }
        std::string slashed = text;
        std::replace(slashed.begin(), slashed.end(), '\\', '/');
        const fs::path name = fs::u8path(slashed);
        if (name.is_absolute() || !isFile(folder / name) || isFile(root / name))
        {
            return false;
        }
        named = text;
        return true;
    }
    if (value.is_structured())
    {
        for (const auto& item : value)
        {
            if (namesBeside(item, root, folder, named))
            {
                return true;
            }
        }
    }
    return false;
}

std::string refusal(const fs::path& root, const std::string& fromGiven, const std::string& toGiven, std::string& from, std::string& to)
{
    std::error_code ec;
    if (!fs::is_directory(root, ec))
    {
        return "the project's folder is not there";
    }
    if (!cleaned(fromGiven, from))
    {
        return "the file has to be a path inside the project's folder";
    }
    if (!cleaned(toGiven, to))
    {
        return "the new place has to be a path inside the project's folder";
    }
    if (inReserved(from) || inReserved(to))
    {
        return "files in Source, Build, Behaviours or Web of the project's folder, or in a hidden folder, are not moved";
    }
    // A compressed copy named: it is the texture, which the files of the project name by
    // its image. The image is what moves, with both its copies.
    {
        std::string fromImage;
        std::string fromEnding;
        std::string toImage;
        std::string toEnding;
        if (copyOf(from, fromImage, fromEnding))
        {
            if (!copyOf(to, toImage, toEnding) || toEnding != fromEnding)
            {
                return "a compressed copy keeps its ending (" + fromEnding + "): it is its image that is renamed";
            }
            from = fromImage;
            to = toImage;
        }
        else if (copyOf(to, toImage, toEnding))
        {
            return "a name that ends in " + toEnding + " is kept for the compressed copy of an image";
        }
    }
    if (engineOpens(from))
    {
        return from + " is found by its name by the engine, and stays where it is";
    }
    if (engineOpens(to))
    {
        return to + " is a name the engine keeps for a file of its own";
    }
    const fs::path fromPath = root / fs::u8path(from);
    const fs::path toPath = root / fs::u8path(to);
    if (!isFile(fromPath))
    {
        if (fs::is_directory(fromPath, ec))
        {
            return from + " is a folder: only a file is moved";
        }
        // An image that is only there as its compressed copies is there.
        bool copied = false;
        for (const auto& pair : companions(from, to))
        {
            std::string image;
            std::string ending;
            copied = copied || (copyOf(pair.first, image, ending) && isFile(root / fs::u8path(pair.first)));
        }
        if (!copied)
        {
            return from + " is not there";
        }
    }
    if (lowered(from) == lowered(to))
    {
        // The same file under the same name, or under one that differs by its letters' case:
        // nothing names it differently for that.
        return "the file is there already";
    }
    if (fs::exists(toPath, ec))
    {
        return to + " is taken";
    }
    if (!fs::is_directory(toPath.parent_path(), ec))
    {
        return "the folder of " + to + " is not there";
    }
    if (extensionOf(from) != extensionOf(to))
    {
        return "the name keeps its extension (" + extensionOf(from) + "): another would make it another kind of file";
    }
    // A JSON file may name what it uses from where it is (a UI document its sheet, a scene
    // its document): in another folder those names would point elsewhere, and which of its
    // strings are such names is not known for sure. A puppet names its atlas from the
    // project's folder, and goes where it is sent.
    if (extensionOf(from) == ".json" && keyOf(fromPath.parent_path()) != keyOf(toPath.parent_path()))
    {
        return "a JSON file (a scene, a prefab, a UI document) is renamed in its folder, not moved to another: it names its files from where it is";
    }
    if (extensionOf(from) == ".mhpuppet" && keyOf(fromPath.parent_path()) != keyOf(toPath.parent_path()) &&
        keyOf(fromPath.parent_path()) != keyOf(root))
    {
        // One written by hand may name its atlas from where it is all the same.
        std::string text;
        std::string named;
        if (readAll(fromPath, text))
        {
            const nlohmann::json parsed = nlohmann::json::parse(text, nullptr, false);
            if (!parsed.is_discarded() && namesBeside(parsed, root, fromPath.parent_path(), named))
            {
                return from + " names " + named + " from its own folder: it is renamed in its folder, not moved to another";
            }
        }
    }
    // What goes with a file is found by the file's name: at the new name there must be
    // none of another file's, whether or not this one has its own (a texture that is only
    // there as its compressed copies, a mesh's virtualized form).
    for (const auto& pair : companions(from, to))
    {
        if (fs::exists(root / fs::u8path(pair.second), ec))
        {
            return pair.second + " is taken";
        }
    }
    return std::string();
}

// Whether a file is one this reads for names: JSON, under one of the endings the engine
// writes it with (a puppet names its atlas, a clip the file it was taken from).
bool namesFiles(const fs::path& file)
{
    const std::string extension = lowered(utf8(file.extension()));
    return extension == ".json" || extension == ".mhpuppet" || extension == ".mhclip";
}

// The JSON files of a project, outside the folders that are not its content.
void jsonFiles(const fs::path& folder, bool top, std::vector<fs::path>& out)
{
    std::error_code ec;
    for (fs::directory_iterator it(folder, fs::directory_options::skip_permission_denied, ec), end; !ec && it != end; it.increment(ec))
    {
        const std::string name = utf8(it->path().filename());
        std::error_code typeEc;
        if (it->is_directory(typeEc))
        {
            const bool skipped = name.empty() || name[0] == '.' || (top && topReserved(name));
            if (!skipped)
            {
                jsonFiles(it->path(), false, out);
            }
        }
        else if (it->is_regular_file(typeEc) && namesFiles(it->path()))
        {
            out.push_back(it->path());
        }
    }
}

bool readAll(const fs::path& file, std::string& out)
{
    std::ifstream in(file, std::ios::binary);
    if (!in)
    {
        return false;
    }
    std::ostringstream text;
    text << in.rdbuf();
    out = text.str();
    return true;
}

bool writeAll(const fs::path& file, const std::string& text)
{
    // Beside the file first, so a write that fails leaves the file as it was.
    fs::path temporary = file;
    temporary += ".moving";
    bool written = false;
    {
        std::ofstream out(temporary, std::ios::binary | std::ios::trunc);
        out.write(text.data(), static_cast<std::streamsize>(text.size()));
        // Asked once it is closed: what is still to be written when it closes may fail too.
        out.close();
        written = !out.fail();
    }
    std::error_code ec;
    if (written)
    {
        // Over the file, which is whole until then: it is not taken away first.
        fs::rename(temporary, file, ec);
        written = !ec;
    }
    if (!written)
    {
        // Closed by now: a file that is open is not removed everywhere.
        fs::remove(temporary, ec);
    }
    return written;
}

// What a JSON file names the old file by, and what it names it by from now on: each string
// of it that is the old file's path, by the place it has in the file.
struct Place
{
    // Where the string is, as a JSON pointer ("/widgets/0/font").
    std::string pointer;
    std::string text;
    std::string renamed;
};

struct Naming
{
    std::vector<Place> places;
};

// What is asked of every string: where the project is, where the JSON file is and of what
// kind, the file that moves and where it goes.
struct Asked
{
    fs::path root;
    fs::path jsonFolder;
    // A UI document: it reads a name beside itself first.
    bool ui = false;
    std::string oldKey;
    fs::path newPath;
    // The extension of the file when it is a font's, which a UI document may leave out.
    std::string fontExtension;
};

// What a name means, read as the engine reads it. A UI document looks beside itself, then,
// for a bare file name, under ui/, then from the project's folder. Any other file of a
// project names what it uses from the project's folder, and beside itself only what is not
// there; but for what a scene names its own document by (`beside`). The first of those
// places that has a file is the one meant: 1 when it is the file that moves, 2 when it is
// another, 0 when there is none. `where` is the place: 0 beside the JSON file, 1 under ui/,
// 2 from the project's folder.
int meant(const fs::path& name, bool beside, const Asked& asked, int& where)
{
    const fs::path places[3] = {asked.jsonFolder / name, asked.root / "ui" / name, asked.root / name};
    static const int kUi[] = {0, 1, 2};
    static const int kBeside[] = {0, 2};
    static const int kProject[] = {2, 0};
    const int* order = asked.ui ? kUi : (beside ? kBeside : kProject);
    const int count = asked.ui ? 3 : 2;
    for (int i = 0; i < count; ++i)
    {
        const int place = order[i];
        if (place == 1 && name.has_parent_path())
        {
            continue;
        }
        const bool old = keyOf(places[place]) == asked.oldKey;
        if (old || isFile(places[place]))
        {
            where = place;
            return old ? 1 : 2;
        }
    }
    return 0;
}

// What a string of a JSON file names the old file by from now on, or empty when it does not
// name it.
std::string renamedString(const std::string& text, bool font, bool beside, const Asked& asked)
{
    if (text.empty() || text.size() > 1024)
    {
        return std::string();
    }
    std::string slashed = text;
    std::replace(slashed.begin(), slashed.end(), '\\', '/');
    const fs::path named = fs::u8path(slashed);
    if (named.is_absolute())
    {
        return keyOf(named) == asked.oldKey ? utf8(asked.newPath) : std::string();
    }
    const auto from = [&](int where) {
        if (where == 0)
        {
            return asked.newPath.lexically_relative(asked.jsonFolder);
        }
        // Under ui/ still: by its bare name, as it was. Elsewhere: from the project's folder.
        if (where == 1 && keyOf(asked.newPath.parent_path()) == keyOf(asked.root / "ui"))
        {
            return asked.newPath.filename();
        }
        return asked.newPath.lexically_relative(asked.root);
    };
    int where = 0;
    if (meant(named, beside, asked, where) == 1)
    {
        return utf8(from(where));
    }
    // A font named without its ending. The engine tries the endings a font's file has in
    // an order of its own, and reads the first that is a file: the name is this file's only
    // when that one is.
    const std::string ending = lowered(utf8(named.extension()));
    const bool whole = ending == ".ttf" || ending == ".otf" || ending == ".ttc" || ending == ".fnt";
    if (font && !asked.fontExtension.empty() && !whole)
    {
        for (const char* tried : {".ttf", ".otf", ".TTC", ".ttc", ".fnt"})
        {
            fs::path withEnding = named;
            withEnding += tried;
            const int found = meant(withEnding, beside, asked, where);
            if (found == 1)
            {
                fs::path without = from(where);
                without.replace_extension();
                return utf8(without);
            }
            if (found == 2)
            {
                break;
            }
        }
    }
    return std::string();
}

// A part of a JSON pointer: a key with its two signs written as the pointer wants them.
std::string pointerPart(const std::string& key)
{
    std::string out;
    for (const char letter : key)
    {
        if (letter == '~')
        {
            out += "~0";
        }
        else if (letter == '/')
        {
            out += "~1";
        }
        else
        {
            out.push_back(letter);
        }
    }
    return out;
}

template <typename Json>
void collect(const Json& value, bool font, bool beside, const std::string& pointer, const Asked& asked, Naming& naming)
{
    if (value.is_string())
    {
        const std::string text = value.template get<std::string>();
        const std::string replacement = renamedString(text, font, beside, asked);
        if (!replacement.empty() && replacement != text)
        {
            naming.places.push_back(Place{pointer, text, replacement});
        }
        return;
    }
    if (value.is_object())
    {
        for (auto it = value.begin(); it != value.end(); ++it)
        {
            const std::string key = lowered(it.key());
            collect(it.value(), key.find("font") != std::string::npos, key == "document", pointer + "/" + pointerPart(it.key()), asked, naming);
        }
    }
    else if (value.is_array())
    {
        std::size_t index = 0;
        for (const auto& item : value)
        {
            collect(item, font, beside, pointer + "/" + std::to_string(index), asked, naming);
            ++index;
        }
    }
}

std::size_t occurrences(const std::string& text, const std::string& what)
{
    std::size_t count = 0;
    for (std::size_t at = text.find(what); at != std::string::npos; at = text.find(what, at + what.size()))
    {
        ++count;
    }
    return count;
}

// The text of a JSON file with the old names turned into the new ones. A name is looked for
// as it is written, quotes and all, so nothing else of the file changes: but only when the
// file has that text nowhere else. When it has it as something that is no name of the file
// (a widget's own text, a key), or writes it another way (an escape this does not write),
// the places found are changed one by one and the whole file is written again from what was
// read.
bool renamedText(const std::string& text, const Naming& naming, std::string& out)
{
    std::map<std::string, std::pair<std::string, std::size_t>> byText;
    bool asWritten = true;
    for (const Place& place : naming.places)
    {
        const auto known = byText.emplace(place.text, std::make_pair(place.renamed, std::size_t{0})).first;
        asWritten = asWritten && known->second.first == place.renamed;
        ++known->second.second;
    }
    out = text;
    for (auto pair = byText.begin(); asWritten && pair != byText.end(); ++pair)
    {
        const std::string oldLiteral = nlohmann::json(pair->first).dump();
        const std::string newLiteral = nlohmann::json(pair->second.first).dump();
        if (occurrences(out, oldLiteral) != pair->second.second)
        {
            asWritten = false;
            break;
        }
        std::string next;
        std::size_t from = 0;
        for (std::size_t at = out.find(oldLiteral); at != std::string::npos; at = out.find(oldLiteral, from))
        {
            next.append(out, from, at - from);
            next += newLiteral;
            from = at + oldLiteral.size();
        }
        next.append(out, from, std::string::npos);
        out.swap(next);
    }
    if (asWritten)
    {
        return true;
    }
    nlohmann::ordered_json parsed = nlohmann::ordered_json::parse(text, nullptr, false);
    if (parsed.is_discarded())
    {
        return false;
    }
    try
    {
        for (const Place& place : naming.places)
        {
            parsed.at(nlohmann::ordered_json::json_pointer(place.pointer)) = place.renamed;
        }
    }
    catch (const std::exception&)
    {
        return false;
    }
    out = parsed.dump(2) + "\n";
    return true;
}

// What the system says of a file it would not move, as text a reply may carry: it comes in
// the system's own letters, which are not always the ones a reply is written in.
std::string said(const std::string& words)
{
    if (validUtf8(words))
    {
        return words;
    }
    std::string plain;
    for (const char letter : words)
    {
        plain.push_back(static_cast<unsigned char>(letter) < 0x80 ? letter : '?');
    }
    return plain;
}

// The behaviours' sources that have the old path in them, as it is or with backslashes.
void codeNaming(const fs::path& root, const std::string& from, std::vector<std::string>& out)
{
    const fs::path folder = root / kProjectBehavioursFolder;
    std::string backslashed = from;
    for (std::size_t at = backslashed.find('/'); at != std::string::npos; at = backslashed.find('/', at + 2))
    {
        backslashed.replace(at, 1, "\\\\");
    }
    std::error_code ec;
    for (fs::recursive_directory_iterator it(folder, fs::directory_options::skip_permission_denied, ec), end; !ec && it != end; it.increment(ec))
    {
        std::error_code typeEc;
        if (it->is_directory(typeEc))
        {
            // What was compiled is not read.
            if (utf8(it->path().filename()) == "build")
            {
                it.disable_recursion_pending();
            }
            continue;
        }
        const std::string extension = lowered(utf8(it->path().extension()));
        if (extension != ".cpp" && extension != ".h" && extension != ".hpp")
        {
            continue;
        }
        std::string text;
        if (readAll(it->path(), text) && (text.find(from) != std::string::npos || text.find(backslashed) != std::string::npos))
        {
            out.push_back(utf8(it->path().lexically_relative(root)));
        }
    }
    std::sort(out.begin(), out.end());
}

} // namespace

std::string checkProjectFileMove(const std::filesystem::path& projectRoot, const std::string& from, const std::string& to)
{
    std::string cleanFrom;
    std::string cleanTo;
    try
    {
        return refusal(projectRoot, from, to, cleanFrom, cleanTo);
    }
    catch (const std::exception& failure)
    {
        // A name the system will not make a path of.
        return std::string("the name cannot be used: ") + failure.what();
    }
}

namespace
{
ProjectFileMove moveFile(const std::filesystem::path& projectRoot, const std::string& fromGiven, const std::string& toGiven, ProjectFileMove& result);
}

ProjectFileMove moveProjectFile(const std::filesystem::path& projectRoot, const std::string& fromGiven, const std::string& toGiven)
{
    ProjectFileMove result;
    try
    {
        return moveFile(projectRoot, fromGiven, toGiven, result);
    }
    catch (const std::exception& failure)
    {
        // What was done until then stands: `moved` says whether the file is where it was asked to go.
        result.ok = false;
        result.error = std::string(result.moved ? "the file was moved, and then: " : "the name cannot be used: ") + failure.what();
        return result;
    }
}

namespace
{
ProjectFileMove moveFile(const std::filesystem::path& projectRoot, const std::string& fromGiven, const std::string& toGiven, ProjectFileMove& result)
{
    std::string from;
    std::string to;
    result.error = refusal(projectRoot, fromGiven, toGiven, from, to);
    if (!result.error.empty())
    {
        return result;
    }
    result.from = from;
    result.to = to;
    const fs::path root = projectRoot;
    const fs::path fromPath = root / fs::u8path(from);
    const fs::path toPath = root / fs::u8path(to);
    const std::string oldKey = keyOf(fromPath);
    Asked asked;
    asked.root = root;
    asked.oldKey = oldKey;
    asked.newPath = toPath;
    {
        const std::string extension = extensionOf(from);
        if (extension == ".ttf" || extension == ".otf" || extension == ".ttc" || extension == ".fnt")
        {
            asked.fontExtension = extension;
        }
    }
    // What goes with the file and is there: a JSON file may name one of those by its own
    // name (a compressed copy), which changes with the file's.
    std::vector<std::pair<fs::path, fs::path>> beside;
    for (const auto& pair : companions(from, to))
    {
        if (isFile(root / fs::u8path(pair.first)))
        {
            beside.emplace_back(root / fs::u8path(pair.first), root / fs::u8path(pair.second));
        }
    }

    // What every JSON file would be, worked out before anything is touched: a file that
    // cannot be read as JSON names nothing.
    struct Rewrite
    {
        // The file as it is now, and as it is once the move is done (the file that moves
        // may name itself).
        fs::path file;
        fs::path target;
        fs::path temporary;
        std::string original;
        std::string text;
        int values = 0;
        bool placed = false;
    };
    std::vector<Rewrite> rewrites;
    std::vector<fs::path> files;
    jsonFiles(root, true, files);
    std::sort(files.begin(), files.end());
    for (const fs::path& file : files)
    {
        std::string text;
        if (!readAll(file, text))
        {
            // It may name the file: moved now, the file would be gone from under that name.
            result.error = utf8(file.lexically_relative(root)) + " cannot be read now, and may name the file: nothing was moved";
            return result;
        }
        const nlohmann::json parsed = nlohmann::json::parse(text, nullptr, false);
        if (parsed.is_discarded())
        {
            continue;
        }
        Naming naming;
        Asked each = asked;
        each.jsonFolder = file.parent_path();
        const auto widgets = parsed.is_object() ? parsed.find("widgets") : parsed.end();
        each.ui = parsed.is_object() && widgets != parsed.end() && widgets->is_array();
        collect(parsed, false, false, std::string(), each, naming);
        for (const auto& pair : beside)
        {
            Asked other = each;
            other.oldKey = keyOf(pair.first);
            other.newPath = pair.second;
            other.fontExtension.clear();
            collect(parsed, false, false, std::string(), other, naming);
        }
        if (naming.places.empty())
        {
            continue;
        }
        Rewrite rewrite;
        rewrite.file = file;
        rewrite.target = keyOf(file) == oldKey ? toPath : file;
        rewrite.original = text;
        rewrite.values = static_cast<int>(naming.places.size());
        if (!renamedText(text, naming, rewrite.text))
        {
            result.error = "could not work out " + utf8(file.lexically_relative(root)) + " with the new name";
            return result;
        }
        rewrites.push_back(std::move(rewrite));
    }

    // Done whole or not at all. First the new text of each JSON file, written beside the
    // place it will have: one that cannot be written stops it before anything moves.
    std::error_code ec;
    const auto dropTemporaries = [&]() {
        for (const Rewrite& rewrite : rewrites)
        {
            if (!rewrite.temporary.empty() && !rewrite.placed)
            {
                std::error_code gone;
                fs::remove(rewrite.temporary, gone);
            }
        }
    };
    for (Rewrite& rewrite : rewrites)
    {
        rewrite.temporary = rewrite.target;
        rewrite.temporary += ".moving";
        bool written = false;
        {
            std::ofstream out(rewrite.temporary, std::ios::binary | std::ios::trunc);
            out.write(rewrite.text.data(), static_cast<std::streamsize>(rewrite.text.size()));
            out.close();
            written = !out.fail();
        }
        if (!written)
        {
            dropTemporaries();
            result.error = utf8(rewrite.file.lexically_relative(root)) + " names the file and cannot be written: nothing was moved";
            return result;
        }
    }
    // Then the file and what goes with it. An image that is only there as its compressed
    // copies moves as those. One that does not move takes the others back.
    std::vector<std::pair<fs::path, fs::path>> moves;
    if (isFile(fromPath))
    {
        moves.emplace_back(fromPath, toPath);
    }
    moves.insert(moves.end(), beside.begin(), beside.end());
    std::size_t done = 0;
    const auto takeBack = [&]() {
        bool all = true;
        for (std::size_t i = done; i-- > 0;)
        {
            std::error_code back;
            fs::rename(moves[i].second, moves[i].first, back);
            all = all && !back;
        }
        return all;
    };
    for (; done < moves.size(); ++done)
    {
        fs::rename(moves[done].first, moves[done].second, ec);
        if (ec)
        {
            const std::string which = utf8(moves[done].first.lexically_relative(root));
            const std::string why = said(ec.message());
            dropTemporaries();
            if (takeBack())
            {
                result.error = "could not move " + which + ": " + why + ". Nothing was moved";
            }
            else
            {
                result.moved = true;
                result.error = "could not move " + which + ": " + why + ". What had moved before it could not be put back";
            }
            return result;
        }
    }
    // Then the names, each new text into its place. One of these files may be the file that
    // moved. One that cannot be put there takes all of it back: the texts as they were, and
    // the files where they were.
    for (std::size_t i = 0; i < rewrites.size(); ++i)
    {
        Rewrite& rewrite = rewrites[i];
        fs::rename(rewrite.temporary, rewrite.target, ec);
        if (!ec)
        {
            rewrite.placed = true;
            continue;
        }
        const std::string which = utf8(rewrite.target.lexically_relative(root));
        const std::string why = said(ec.message());
        bool restored = true;
        for (std::size_t back = 0; back < i; ++back)
        {
            restored = writeAll(rewrites[back].target, rewrites[back].original) && restored;
        }
        dropTemporaries();
        restored = takeBack() && restored;
        if (restored)
        {
            result.error = which + " could not be written (" + why + "): nothing was changed";
        }
        else
        {
            result.moved = true;
            result.error = "the file was moved, but " + which + " could not be written (" + why + ") and not all of it could be put back";
        }
        return result;
    }
    result.moved = !moves.empty();
    for (const auto& pair : beside)
    {
        result.alsoMoved.push_back(utf8(pair.second.lexically_relative(root)));
    }
    for (const Rewrite& rewrite : rewrites)
    {
        result.rewritten.push_back(utf8(rewrite.target.lexically_relative(root)));
        result.references += rewrite.values;
    }
    codeNaming(root, from, result.code);
    result.ok = true;
    return result;
}
} // namespace
