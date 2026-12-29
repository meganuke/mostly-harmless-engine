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

// A path from the project's folder as it is kept here: forward slashes, no "." parts. False
// for one that is empty, absolute or leaves the folder.
bool cleaned(const std::string& given, std::string& out)
{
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
bool reservedFolder(const std::string& name)
{
    return name.empty() || name[0] == '.' || name == kProjectSourceFolder || name == kProjectBuildFolder ||
           name == kProjectBehavioursFolder || name == kProjectWebFolder;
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
        // Source, Build and Behaviours are the project's own, at its top; a Web folder and a
        // hidden one are left alone wherever they are.
        if (parts[i][0] == '.' || parts[i] == kProjectWebFolder ||
            (i == 0 && (parts[i] == kProjectSourceFolder || parts[i] == kProjectBuildFolder || parts[i] == kProjectBehavioursFolder)))
        {
            return true;
        }
    }
    return !parts.empty() && !parts.back().empty() && parts.back()[0] == '.';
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
        return "files in Source, Build, Behaviours, a Web folder or a hidden folder are not moved";
    }
    const std::string fromKey = lowered(from);
    if (fromKey == "project.json" || fromKey == "input.json" || fromKey == "scene.json")
    {
        return from + " is found by its name in the project's folder, and stays there";
    }
    const std::string toKey = lowered(to);
    if (toKey == "project.json" || toKey == "input.json" || toKey == "scene.json")
    {
        return to + " is a name the project keeps for a file of its own";
    }
    const fs::path fromPath = root / fs::u8path(from);
    const fs::path toPath = root / fs::u8path(to);
    if (!isFile(fromPath))
    {
        return fs::is_directory(fromPath, ec) ? from + " is a folder: only a file is moved" : from + " is not there";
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
    // A JSON file names what it uses from where it is: in another folder those names would
    // point elsewhere, and which of its strings are such names is not known for sure.
    if (extensionOf(from) == ".json" && keyOf(fromPath.parent_path()) != keyOf(toPath.parent_path()))
    {
        return "a JSON file (a scene, a prefab, a UI document) is renamed in its folder, not moved to another: it names its files from where it is";
    }
    for (const auto& pair : companions(from, to))
    {
        if (isFile(root / fs::u8path(pair.first)) && fs::exists(root / fs::u8path(pair.second), ec))
        {
            return pair.second + " is taken";
        }
    }
    return std::string();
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
            const bool skipped = name.empty() || name[0] == '.' || name == kProjectWebFolder ||
                                 (top && (name == kProjectSourceFolder || name == kProjectBuildFolder || name == kProjectBehavioursFolder));
            if (!skipped)
            {
                jsonFiles(it->path(), false, out);
            }
        }
        else if (it->is_regular_file(typeEc) && lowered(utf8(it->path().extension())) == ".json")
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
    {
        std::ofstream out(temporary, std::ios::binary | std::ios::trunc);
        out.write(text.data(), static_cast<std::streamsize>(text.size()));
        if (!out)
        {
            std::error_code ec;
            fs::remove(temporary, ec);
            return false;
        }
    }
    std::error_code ec;
    fs::rename(temporary, file, ec);
    if (ec)
    {
        fs::remove(file, ec);
        ec.clear();
        fs::rename(temporary, file, ec);
    }
    return !ec;
}

// What a JSON file names the old file by, and what it names it by from now on: each string
// of it that is the old file's path from the JSON's own folder or from the project's.
struct Naming
{
    std::map<std::string, std::string> renamed;
    int values = 0;
};

template <typename Json>
void collect(const Json& value, const fs::path& jsonFolder, const fs::path& root, const std::string& oldKey, const fs::path& newPath, Naming& naming)
{
    if (value.is_string())
    {
        const std::string text = value.template get<std::string>();
        if (text.empty() || text.size() > 1024)
        {
            return;
        }
        std::string slashed = text;
        std::replace(slashed.begin(), slashed.end(), '\\', '/');
        const fs::path named = fs::u8path(slashed);
        std::string replacement;
        if (named.is_absolute())
        {
            if (keyOf(named) != oldKey)
            {
                return;
            }
            replacement = utf8(newPath);
        }
        else if (keyOf(jsonFolder / named) == oldKey)
        {
            replacement = utf8(newPath.lexically_relative(jsonFolder));
        }
        else if (keyOf(root / named) == oldKey)
        {
            replacement = utf8(newPath.lexically_relative(root));
        }
        else
        {
            return;
        }
        if (!replacement.empty())
        {
            naming.renamed[text] = replacement;
            ++naming.values;
        }
        return;
    }
    if (value.is_structured())
    {
        for (const auto& item : value)
        {
            collect(item, jsonFolder, root, oldKey, newPath, naming);
        }
    }
}

void replaceValues(nlohmann::ordered_json& value, const std::map<std::string, std::string>& renamed)
{
    if (value.is_string())
    {
        const auto found = renamed.find(value.get<std::string>());
        if (found != renamed.end())
        {
            value = found->second;
        }
        return;
    }
    if (value.is_structured())
    {
        for (auto& item : value)
        {
            replaceValues(item, renamed);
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

// The text of a JSON file with the old names turned into the new ones. Each is looked for as
// it is written, quotes and all, so nothing else of the file changes; when the file writes
// them another way (an escape this does not write, or an object's key with that text), the
// whole file is written again from what was read.
bool renamedText(const std::string& text, const Naming& naming, std::string& out)
{
    std::size_t found = 0;
    out = text;
    for (const auto& pair : naming.renamed)
    {
        const std::string oldLiteral = nlohmann::json(pair.first).dump();
        const std::string newLiteral = nlohmann::json(pair.second).dump();
        found += occurrences(out, oldLiteral);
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
    if (found == static_cast<std::size_t>(naming.values))
    {
        return true;
    }
    nlohmann::ordered_json parsed = nlohmann::ordered_json::parse(text, nullptr, false);
    if (parsed.is_discarded())
    {
        return false;
    }
    replaceValues(parsed, naming.renamed);
    out = parsed.dump(2) + "\n";
    return true;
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
    return refusal(projectRoot, from, to, cleanFrom, cleanTo);
}

ProjectFileMove moveProjectFile(const std::filesystem::path& projectRoot, const std::string& fromGiven, const std::string& toGiven)
{
    ProjectFileMove result;
    std::string from;
    std::string to;
    result.error = refusal(projectRoot, fromGiven, toGiven, from, to);
    if (!result.error.empty())
    {
        return result;
    }
    const fs::path root = projectRoot;
    const fs::path fromPath = root / fs::u8path(from);
    const fs::path toPath = root / fs::u8path(to);
    const std::string oldKey = keyOf(fromPath);

    // What every JSON file would be, worked out before anything is touched: a file that
    // cannot be read as JSON names nothing, and one that cannot be written again stops it all.
    struct Rewrite
    {
        fs::path file;
        std::string text;
        int values = 0;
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
            continue;
        }
        const nlohmann::json parsed = nlohmann::json::parse(text, nullptr, false);
        if (parsed.is_discarded())
        {
            continue;
        }
        Naming naming;
        collect(parsed, file.parent_path(), root, oldKey, toPath, naming);
        if (naming.values == 0)
        {
            continue;
        }
        Rewrite rewrite;
        rewrite.file = file;
        rewrite.values = naming.values;
        if (!renamedText(text, naming, rewrite.text))
        {
            result.error = "could not work out " + utf8(file.lexically_relative(root)) + " with the new name";
            return result;
        }
        rewrites.push_back(std::move(rewrite));
    }

    // The file, and what goes with it.
    std::error_code ec;
    fs::rename(fromPath, toPath, ec);
    if (ec)
    {
        result.error = "could not move " + from + ": " + ec.message();
        return result;
    }
    for (const auto& pair : companions(from, to))
    {
        const fs::path beside = root / fs::u8path(pair.first);
        if (!isFile(beside))
        {
            continue;
        }
        std::error_code besideEc;
        fs::rename(beside, root / fs::u8path(pair.second), besideEc);
        if (!besideEc)
        {
            result.alsoMoved.push_back(pair.second);
        }
    }
    // Then the names. One of these files may be the file that moved.
    for (const Rewrite& rewrite : rewrites)
    {
        const fs::path file = keyOf(rewrite.file) == oldKey ? toPath : rewrite.file;
        if (writeAll(file, rewrite.text))
        {
            result.rewritten.push_back(utf8(file.lexically_relative(root)));
            result.references += rewrite.values;
        }
        else if (result.error.empty())
        {
            result.error = "the file was moved, but " + utf8(file.lexically_relative(root)) + " could not be written and still has the old name";
        }
    }
    codeNaming(root, from, result.code);
    result.ok = result.error.empty();
    return result;
}
