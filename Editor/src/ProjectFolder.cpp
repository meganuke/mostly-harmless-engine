#include "ProjectFolder.h"
#include "SelfExecutable.h"

#include "MostlyHarmless/Log.h"
#include "MostlyHarmless/Paths.h"
#include "MostlyHarmless/SceneManager.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <atomic>
#include <cctype>
#include <chrono>
#include <cstring>
#include <fstream>
#include <thread>
#include <iterator>
#include <string>
#include <system_error>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <knownfolders.h>
#include <shlobj.h>
#elif defined(__linux__) || defined(__APPLE__)
#include <cstdlib>
#include <sys/wait.h>
#include <unistd.h>
#endif

namespace
{

constexpr int kRecentCap = 8;

std::filesystem::path normalized(const std::filesystem::path& path)
{
    std::error_code ec;
    std::filesystem::path canon = std::filesystem::weakly_canonical(path, ec);
    if (ec)
    {
        canon = path.lexically_normal();
    }
    return canon;
}

bool directoryIsEmpty(const std::filesystem::path& path)
{
    std::error_code ec;
    if (!std::filesystem::exists(path, ec))
    {
        return true;
    }
    if (!std::filesystem::is_directory(path, ec))
    {
        return false;
    }
    return std::filesystem::directory_iterator(path, ec) == std::filesystem::directory_iterator();
}

bool isReservedWindowsName(std::string name)
{
    const auto dot = name.find('.');
    if (dot != std::string::npos)
    {
        name.resize(dot);
    }
    for (char& c : name)
    {
        c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
    }
    static const char* kReserved[] = {
        "CON", "PRN", "AUX", "NUL", "COM1", "COM2", "COM3", "COM4", "COM5", "COM6", "COM7", "COM8", "COM9",
        "LPT1", "LPT2", "LPT3", "LPT4", "LPT5", "LPT6", "LPT7", "LPT8", "LPT9"};
    for (const char* reserved : kReserved)
    {
        if (name == reserved)
        {
            return true;
        }
    }
    return false;
}

bool validProjectName(const std::string& name, std::string& error)
{
    if (name.empty() || name == "." || name == "..")
    {
        error = "Project name is empty";
        return false;
    }
    if (name.back() == ' ' || name.back() == '.')
    {
        error = "Project name cannot end with a space or a dot";
        return false;
    }
    constexpr const char* kForbidden = "<>:\"/\\|?*";
    for (unsigned char c : name)
    {
        if (c < 32 || std::strchr(kForbidden, static_cast<char>(c)) != nullptr)
        {
            error = "Project name contains a character folders cannot use";
            return false;
        }
    }
    if (isReservedWindowsName(name))
    {
        error = "That name is reserved by Windows";
        return false;
    }
    return true;
}

bool writeText(const std::filesystem::path& path, const std::string& text, std::string& error)
{
    std::ofstream file(path, std::ios::trunc | std::ios::binary);
    if (!file)
    {
        error = "Could not write " + pathToUtf8(path.filename());
        return false;
    }
    file << text;
    if (!file)
    {
        error = "Could not write " + pathToUtf8(path.filename());
        return false;
    }
    return true;
}

std::filesystem::path editorHubFile()
{
#ifdef _WIN32
    PWSTR raw = nullptr;
    if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_RoamingAppData, 0, nullptr, &raw)) && raw)
    {
        std::filesystem::path path(raw);
        CoTaskMemFree(raw);
        return path / "MostlyHarmless" / "editor.json";
    }
#elif defined(__APPLE__)
    // The user's settings folder on macOS, where the engine keeps its own cache too.
    if (const char* home = std::getenv("HOME"); home && home[0] == '/')
    {
        return std::filesystem::path(home) / "Library" / "Application Support" / "MostlyHarmless" / "editor.json";
    }
#elif defined(__linux__)
    // The user's settings folder: $XDG_CONFIG_HOME, or .config in the home folder.
    if (const char* config = std::getenv("XDG_CONFIG_HOME"); config && config[0] == '/')
    {
        return std::filesystem::path(config) / "MostlyHarmless" / "editor.json";
    }
    if (const char* home = std::getenv("HOME"); home && home[0] == '/')
    {
        return std::filesystem::path(home) / ".config" / "MostlyHarmless" / "editor.json";
    }
#endif
    return std::filesystem::current_path() / "editor-projects.json";
}

nlohmann::json readHubJson()
{
    const auto path = editorHubFile();
    std::ifstream file(path);
    if (!file)
    {
        return nlohmann::json::object();
    }
    try
    {
        nlohmann::json json;
        file >> json;
        if (!json.is_object())
        {
            return nlohmann::json::object();
        }
        return json;
    }
    catch (const std::exception& ex)
    {
        mh::logError("Editor project list: %s", ex.what());
        return nlohmann::json::object();
    }
}

// Writes a file of the user's whole: into another file beside it, which then takes its
// place. Editors that are open at once share these files, and each reads one before it
// writes it: one read while it was half written would come back empty, and what the others
// had in it would be lost with the next write.
bool writeUserFileWhole(const std::filesystem::path& path, const std::string& text)
{
    static std::atomic<unsigned> counter{0};
    std::error_code ec;
    std::filesystem::create_directories(path.parent_path(), ec);
    std::filesystem::path beside = path;
#ifdef _WIN32
    const unsigned long process = GetCurrentProcessId();
#else
    const unsigned long process = static_cast<unsigned long>(getpid());
#endif
    beside += ".writing-" + std::to_string(process) + "-" + std::to_string(counter.fetch_add(1));
    {
        std::ofstream file(beside, std::ios::trunc | std::ios::binary);
        if (!file)
        {
            return false;
        }
        file << text;
        file.close();
        if (file.fail())
        {
            std::filesystem::remove(beside, ec);
            return false;
        }
    }
    // Another editor may hold the file for the moment it reads it.
    for (int attempt = 0; attempt < 25; ++attempt)
    {
        std::filesystem::rename(beside, path, ec);
        if (!ec)
        {
            return true;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(8));
    }
    std::filesystem::remove(beside, ec);
    return false;
}

bool writeHubJson(const nlohmann::json& json)
{
    const auto path = editorHubFile();
    if (!writeUserFileWhole(path, json.dump(2, ' ', false, nlohmann::json::error_handler_t::replace) + "\n"))
    {
        mh::logError("Could not write %s", pathToUtf8(path).c_str());
        return false;
    }
    return true;
}

std::string defaultSceneJson(const std::string& name)
{
    return mh::emptyWorldSceneJson(name).dump(2) + "\n";
}

const char* kDefaultInputJson = R"({
  "actions": [
    {
      "name": "pause",
      "type": "button",
      "context": "menu",
      "yieldToText": true,
      "bindings": [{ "key": "Escape" }, { "key": "P" }]
    }
  ]
}
)";

std::string jsonEscape(const std::string& value)
{
    std::string out;
    out.reserve(value.size() + 8);
    for (char c : value)
    {
        switch (c)
        {
        case '\\': out += "\\\\"; break;
        case '"': out += "\\\""; break;
        case '\n': out += "\\n"; break;
        case '\r': out += "\\r"; break;
        case '\t': out += "\\t"; break;
        default: out += c; break;
        }
    }
    return out;
}

std::string defaultProjectJson(
    const std::string& name,
    bool withPausePrefab,
    const std::vector<std::string>& sessionScripts,
    bool withEngineSplash,
    bool withEngineIcon)
{
    const std::string title = name.empty() ? "Mostly Harmless" : name;
    std::string executable = "game";
    std::string stem;
    std::string stemError;
    if (normalizeExecutableStem(name, stem, stemError))
    {
        executable = std::move(stem);
    }
    std::string json = "{\n  \"executable\": \"" + jsonEscape(executable) + "\",\n"
        "  \"graphics\": {\n"
        "    \"renderer\": \"vulkan\",\n"
        "    \"window\": {\n"
        "      \"width\": 1280,\n"
        "      \"height\": 720,\n"
        "      \"title\": \"" + jsonEscape(title) + "\"\n"
        "    }\n"
        "  },\n";
    if (!sessionScripts.empty())
    {
        json += "  \"sessionScripts\": [";
        for (std::size_t i = 0; i < sessionScripts.size(); ++i)
        {
            if (i != 0)
            {
                json += ", ";
            }
            json += "\"" + jsonEscape(sessionScripts[i]) + "\"";
        }
        json += "],\n";
    }
    if (withEngineIcon)
    {
        json += "  \"build\": {\n"
            "    \"windows\": {\n"
            "      \"icon\": \"" + projectContentRelative(kEngineIconFile) + "\"\n"
            "    }\n"
            "  },\n";
    }
    if (withEngineSplash)
    {
        json += "  \"splash\": {\n"
            "    \"image\": \"" + projectContentRelative(kEngineSplashFile) + "\",\n"
            "    \"intro\": {\n"
            "      \"seconds\": 0.5,\n"
            "      \"type\": \"none\"\n"
            "    },\n"
            "    \"outro\": {\n"
            "      \"seconds\": 0.5,\n"
            "      \"type\": \"fadeToBlack\"\n"
            "    },\n"
            "    \"seconds\": 2,\n"
            "    \"size\": 0.5\n"
            "  },\n";
    }
    json += "  \"assets\": ";
    if (withPausePrefab)
    {
        json += "[\n"
            "    {\n"
            "      \"file\": \"ui/pause.json\",\n"
            "      \"id\": \"pause\",\n"
            "      \"name\": \"Pause\",\n"
            "      \"type\": \"prefab\"\n"
            "    }\n"
            "  ]\n}\n";
    }
    else
    {
        json += "[]\n}\n";
    }
    return json;
}

bool copyOneFile(const std::filesystem::path& from, const std::filesystem::path& to, std::string& error)
{
    std::error_code ec;
    std::filesystem::create_directories(to.parent_path(), ec);
    if (ec)
    {
        error = "Could not create " + pathToUtf8(to.parent_path());
        return false;
    }
    std::filesystem::copy_file(from, to, std::filesystem::copy_options::overwrite_existing, ec);
    if (ec)
    {
        error = "Could not copy " + pathToUtf8(to.filename());
        return false;
    }
    return true;
}

// Copies one of the engine's own pictures (Content/Content/<name> beside the input template)
// into the new project's Content folder. False with an empty error when the engine has none.
bool copyEngineContentFile(
    const std::filesystem::path& engineContent,
    const std::filesystem::path& projectRoot,
    const char* name,
    std::string& error)
{
    error.clear();
    std::error_code ec;
    const std::filesystem::path from = engineContent / kProjectContentFolder / name;
    if (!std::filesystem::is_regular_file(from, ec))
    {
        return false;
    }
    return copyOneFile(from, projectContentDir(projectRoot) / name, error);
}

bool copyPauseUiFiles(const std::filesystem::path& engineContent, const std::filesystem::path& projectRoot, std::string& error)
{
    error.clear();
    std::error_code ec;
    const std::filesystem::path pause = engineContent / "ui" / "pause.json";
    if (!std::filesystem::is_regular_file(pause, ec))
    {
        return false;
    }
    if (!copyOneFile(pause, projectRoot / "ui" / "pause.json", error))
    {
        return false;
    }
    const std::filesystem::path atlas = engineContent / "ui" / "ui_atlas.png";
    if (std::filesystem::is_regular_file(atlas, ec) &&
        !copyOneFile(atlas, projectRoot / "ui" / "ui_atlas.png", error))
    {
        return false;
    }
    const char* fontFiles[] = {"default.fnt", "default.png"};
    for (const char* name : fontFiles)
    {
        const std::filesystem::path font = engineContent / "ui" / "fonts" / name;
        if (!std::filesystem::is_regular_file(font, ec))
        {
            continue;
        }
        if (!copyOneFile(font, projectRoot / "ui" / "fonts" / name, error))
        {
            return false;
        }
    }
    return true;
}

bool projectListsPausePrefab(const nlohmann::json& json)
{
    if (!json.contains("assets") || !json["assets"].is_array())
    {
        return false;
    }
    for (const auto& asset : json["assets"])
    {
        if (!asset.is_object() || !asset.contains("id") || !asset["id"].is_string() ||
            asset["id"].get<std::string>() != "pause")
        {
            continue;
        }
        if (asset.contains("type") && asset["type"].is_string() && asset["type"].get<std::string>() == "prefab")
        {
            return true;
        }
    }
    return false;
}


bool projectListsInputAsset(const nlohmann::json& json)
{
    if (!json.contains("assets") || !json["assets"].is_array())
    {
        return false;
    }
    for (const auto& asset : json["assets"])
    {
        if (!asset.is_object() || !asset.contains("type") || !asset["type"].is_string())
        {
            continue;
        }
        if (asset["type"].get<std::string>() == "input")
        {
            return true;
        }
    }
    return false;
}

enum class BehaviourCopy
{
    Missing,
    Copied,
    Failed
};

BehaviourCopy copyBehaviourPair(
    const std::filesystem::path& fromDir,
    const std::filesystem::path& toDir,
    const char* type,
    std::string& error)
{
    error.clear();
    const std::filesystem::path headerFrom = fromDir / (std::string(type) + ".h");
    const std::filesystem::path sourceFrom = fromDir / (std::string(type) + ".cpp");
    std::error_code ec;
    if (!std::filesystem::is_regular_file(headerFrom, ec) || !std::filesystem::is_regular_file(sourceFrom, ec))
    {
        return BehaviourCopy::Missing;
    }
    std::filesystem::copy_file(
        headerFrom, toDir / headerFrom.filename(), std::filesystem::copy_options::overwrite_existing, ec);
    if (!ec)
    {
        std::filesystem::copy_file(
            sourceFrom, toDir / sourceFrom.filename(), std::filesystem::copy_options::overwrite_existing, ec);
    }
    if (ec)
    {
        error = "Could not copy " + std::string(type);
        return BehaviourCopy::Failed;
    }
    return BehaviourCopy::Copied;
}

std::string behaviourDisplayName(const std::string& type)
{
    if (type == "PauseMenu")
    {
        return "Pause Menu";
    }
    if (type == "DevCommands")
    {
        return "Dev Commands";
    }
    return type;
}

bool writeProjectBehaviourFiles(
    const std::filesystem::path& root,
    const std::vector<std::string>& types,
    std::string& error)
{
    std::string cmake = "set(MH_BEHAVIOUR_SOURCES\n";
    std::string registry =
        "#include \"Behaviours/RegisterGameBehaviours.h\"\n"
        "\n";
    std::string factories;
    std::string registerBody;
    for (const std::string& type : types)
    {
        cmake += "    ${MH_PROJECT_DIR}/Behaviours/" + type + ".h\n";
        cmake += "    ${MH_PROJECT_DIR}/Behaviours/" + type + ".cpp\n";
        registry += "#include \"Behaviours/" + type + ".h\"\n";
        factories +=
            "mh::Behaviour* create" + type + "(const mh::BehaviourCreateContext& ctx)\n"
            "{\n"
            "    if (!ctx.session)\n"
            "    {\n"
            "        return nullptr;\n"
            "    }\n"
            "    return new " + type + "(*ctx.session);\n"
            "}\n"
            "\n";
        registerBody +=
            "    {\n"
            "        mh::BehaviourDesc desc;\n"
            "        desc.typeId = \"" + type + "\";\n"
            "        desc.displayName = \"" + behaviourDisplayName(type) + "\";\n"
            "        desc.create = create" + type + ";\n"
            "        desc.fields = nullptr;\n"
            "        desc.fieldCount = 0;\n"
            "        desc.sessionOnly = true;\n"
            "        mh::BehaviourRegistry::instance().registerType(desc);\n"
            "    }\n";
    }
    cmake +=
        "    # <mh-behaviour-sources>\n"
        "    ${MH_PROJECT_DIR}/Behaviours/RegisterGameBehaviours.cpp\n"
        ")\n";
    registry +=
        "// <mh-behaviour-includes>\n"
        "\n"
        "#include \"MostlyHarmless/BehaviourRegistry.h\"\n"
        "#include \"MostlyHarmless/Session.h\"\n"
        "\n"
        "namespace\n"
        "{\n"
        "\n" +
        factories +
        "// <mh-behaviour-factories>\n"
        "bool g_registered = false;\n"
        "\n"
        "} // namespace\n"
        "\n"
        "extern \"C\" void registerGameBehaviours()\n"
        "{\n"
        "    if (g_registered)\n"
        "    {\n"
        "        return;\n"
        "    }\n"
        "    g_registered = true;\n"
        "\n" +
        registerBody +
        "    // <mh-behaviour-register>\n"
        "}\n";
    const std::filesystem::path dir = root / "Behaviours";
    if (!writeText(dir / "sources.cmake", cmake, error) || !writeText(dir / "RegisterGameBehaviours.cpp", registry, error))
    {
        return false;
    }
    return true;
}

} // namespace

bool normalizeExecutableStem(std::string raw, std::string& stemOut, std::string& error)
{
    std::size_t begin = 0;
    while (begin < raw.size() && (raw[begin] == ' ' || raw[begin] == '\t'))
    {
        ++begin;
    }
    std::size_t end = raw.size();
    while (end > begin && (raw[end - 1] == ' ' || raw[end - 1] == '\t' || raw[end - 1] == '\r'))
    {
        --end;
    }
    raw = raw.substr(begin, end - begin);
    if (raw.size() >= 4)
    {
        const char* tail = raw.c_str() + raw.size() - 4;
        if (tail[0] == '.'
            && std::tolower(static_cast<unsigned char>(tail[1])) == 'e'
            && std::tolower(static_cast<unsigned char>(tail[2])) == 'x'
            && std::tolower(static_cast<unsigned char>(tail[3])) == 'e')
        {
            raw.resize(raw.size() - 4);
        }
    }
    if (raw.empty() || raw == "." || raw == "..")
    {
        error = "Executable name is empty";
        return false;
    }
    if (raw.size() > 120)
    {
        error = "Executable name is too long";
        return false;
    }
    if (raw.back() == ' ' || raw.back() == '.')
    {
        error = "Executable name cannot end with a space or a dot";
        return false;
    }
    constexpr const char* kForbidden = "<>:\"/\\|?*";
    for (unsigned char c : raw)
    {
        if (c < 32 || std::strchr(kForbidden, static_cast<char>(c)) != nullptr)
        {
            error = "Executable name contains a character files cannot use";
            return false;
        }
    }
    if (isReservedWindowsName(raw))
    {
        error = "That name is reserved by Windows";
        return false;
    }
    stemOut = std::move(raw);
    error.clear();
    return true;
}

std::string pathToUtf8(const std::filesystem::path& path)
{
    return mh::pathToUtf8(path);
}

std::filesystem::path pathFromUtf8(const std::string& text)
{
    return mh::pathFromUtf8(text);
}

bool pathIsInsideDirectory(const std::filesystem::path& child, const std::filesystem::path& parent)
{
    const std::filesystem::path childNorm = normalized(child);
    const std::filesystem::path parentNorm = normalized(parent);
    if (childNorm == parentNorm)
    {
        return true;
    }
    const std::filesystem::path relative = childNorm.lexically_relative(parentNorm);
    if (relative.empty() || relative.is_absolute())
    {
        return false;
    }
    for (const auto& part : relative)
    {
        if (part == "..")
        {
            return false;
        }
    }
    return true;
}

bool readEditorHub(std::filesystem::path& lastProject, std::vector<std::filesystem::path>& recent)
{
    lastProject.clear();
    recent.clear();
    const nlohmann::json json = readHubJson();
    if (json.empty())
    {
        return false;
    }

    bool dropped = false;
    bool statFailed = false;
    auto accept = [&](const nlohmann::json& entry) -> std::filesystem::path {
        if (!entry.is_string())
        {
            dropped = true;
            return {};
        }
        std::filesystem::path path = normalized(pathFromUtf8(entry.get<std::string>()));
        std::error_code ec;
        const bool regular = std::filesystem::is_regular_file(path / "project.json", ec);
        if (ec)
        {
            // A missing folder is gone. Permission and I/O errors keep the entry and skip the rewrite.
            if (ec == std::errc::no_such_file_or_directory)
            {
                dropped = true;
                return {};
            }
            statFailed = true;
            return path;
        }
        if (!regular)
        {
            dropped = true;
            return {};
        }
        return path;
    };

    if (json.contains("lastProject"))
    {
        lastProject = accept(json["lastProject"]);
    }
    if (json.contains("recent") && json["recent"].is_array())
    {
        for (const auto& entry : json["recent"])
        {
            std::filesystem::path path = accept(entry);
            if (!path.empty())
            {
                recent.push_back(std::move(path));
            }
        }
    }
    if (dropped && !statFailed)
    {
        nlohmann::json rewritten = nlohmann::json::object();
        if (!lastProject.empty())
        {
            rewritten["lastProject"] = pathToUtf8(lastProject);
        }
        rewritten["recent"] = nlohmann::json::array();
        for (const auto& path : recent)
        {
            rewritten["recent"].push_back(pathToUtf8(path));
        }
        writeHubJson(rewritten);
    }
    return !lastProject.empty() || !recent.empty();
}

std::filesystem::path editorUserFile(const char* name)
{
    return editorHubFile().parent_path() / name;
}

nlohmann::json readEditorUserFile(const char* name)
{
    std::ifstream file(editorUserFile(name));
    if (!file)
    {
        return nlohmann::json::object();
    }
    nlohmann::json json = nlohmann::json::parse(file, nullptr, false);
    return json.is_object() ? json : nlohmann::json::object();
}

bool writeEditorUserFile(const char* name, const nlohmann::json& json)
{
    return writeUserFileWhole(editorUserFile(name), json.dump(2, ' ', false, nlohmann::json::error_handler_t::replace) + "\n");
}

bool relaunchEditor(
    const std::filesystem::path& projectRoot,
    unsigned short mcpPort,
    std::string& error)
{
    error.clear();
#if defined(__linux__) || defined(__APPLE__)
    std::error_code ec;
    const std::filesystem::path exe = selfExecutable(ec);
    if (ec || exe.empty())
    {
        error = "Could not find this editor's program";
        return false;
    }
    std::vector<std::string> arguments = {
        exe.string(), projectRoot.string(), "--wait-pid", std::to_string(static_cast<long>(getpid()))};
    if (mcpPort != 0)
    {
        arguments.push_back("--mcp-port");
        arguments.push_back(std::to_string(mcpPort));
    }
    const pid_t child = fork();
    if (child < 0)
    {
        error = "Could not start the editor";
        return false;
    }
    if (child == 0)
    {
        // A second fork: the new editor is not this one's child, so it outlives it cleanly.
        if (fork() == 0)
        {
            // The new editor must not inherit the listen socket. It waits for this process,
            // then binds the same port.
            const long limit = sysconf(_SC_OPEN_MAX);
            for (int fd = 3; fd < (limit > 0 ? limit : 1024); ++fd)
            {
                close(fd);
            }
            std::vector<char*> argv;
            for (std::string& argument : arguments)
            {
                argv.push_back(argument.data());
            }
            argv.push_back(nullptr);
            execv(argv[0], argv.data());
            _exit(127);
        }
        _exit(0);
    }
    int status = 0;
    waitpid(child, &status, 0);
    return true;
#elif !defined(_WIN32)
    (void)projectRoot;
    (void)mcpPort;
    error = "Reopening the editor is only implemented on Windows";
    return false;
#else
    wchar_t exe[MAX_PATH]{};
    const DWORD length = GetModuleFileNameW(nullptr, exe, MAX_PATH);
    if (length == 0 || length >= MAX_PATH)
    {
        error = "Could not find Editor.exe";
        return false;
    }

    auto appendArg = [](std::wstring& command, const std::wstring& arg) {
        if (!command.empty())
        {
            command.push_back(L' ');
        }
        if (arg.find_first_of(L" \t\"") == std::wstring::npos && !arg.empty())
        {
            command += arg;
            return;
        }
        command.push_back(L'"');
        std::size_t slashes = 0;
        for (const wchar_t c : arg)
        {
            if (c == L'\\')
            {
                ++slashes;
                continue;
            }
            if (c == L'"')
            {
                command.append(slashes * 2 + 1, L'\\');
                command.push_back(L'"');
                slashes = 0;
                continue;
            }
            command.append(slashes, L'\\');
            command.push_back(c);
            slashes = 0;
        }
        command.append(slashes * 2, L'\\');
        command.push_back(L'"');
    };

    std::wstring command;
    appendArg(command, exe);
    appendArg(command, projectRoot.wstring());
    appendArg(command, L"--wait-pid");
    appendArg(command, std::to_wstring(GetCurrentProcessId()));
    if (mcpPort != 0)
    {
        appendArg(command, L"--mcp-port");
        appendArg(command, std::to_wstring(mcpPort));
    }
    command.push_back(L'\0');

    STARTUPINFOW startup{};
    startup.cb = sizeof(startup);
    PROCESS_INFORMATION process{};
    // The child must not inherit the listen socket. It waits for this process, then binds the same port.
    const BOOL started = CreateProcessW(
        exe,
        &command[0],
        nullptr,
        nullptr,
        FALSE,
        0,
        nullptr,
        nullptr,
        &startup,
        &process);
    if (!started)
    {
        error = "Could not start Editor.exe (" + std::to_string(GetLastError()) + ")";
        return false;
    }
    CloseHandle(process.hThread);
    CloseHandle(process.hProcess);
    return true;
#endif
}

void rememberProject(const std::filesystem::path& root)
{
    const std::filesystem::path canon = normalized(root);
    std::filesystem::path last;
    std::vector<std::filesystem::path> recent;
    readEditorHub(last, recent);
    recent.erase(std::remove(recent.begin(), recent.end(), canon), recent.end());
    recent.insert(recent.begin(), canon);
    if (static_cast<int>(recent.size()) > kRecentCap)
    {
        recent.resize(static_cast<std::size_t>(kRecentCap));
    }

    nlohmann::json json = nlohmann::json::object();
    json["lastProject"] = pathToUtf8(canon);
    json["recent"] = nlohmann::json::array();
    for (const auto& path : recent)
    {
        json["recent"].push_back(pathToUtf8(path));
    }
    writeHubJson(json);
}

bool ensureBehaviourSolution(const std::filesystem::path& projectRoot, std::string& error)
{
    error.clear();
    if (projectRoot.empty())
    {
        error = "Open a project before compiling behaviours";
        return false;
    }
    const std::filesystem::path dir = projectRoot / kProjectBehavioursFolder;
    std::error_code ec;
    std::filesystem::create_directories(dir, ec);
    if (ec)
    {
        error = "Could not create " + pathToUtf8(dir);
        return false;
    }
    const std::filesystem::path cmakePath = dir / "CMakeLists.txt";
    if (std::filesystem::is_regular_file(cmakePath, ec))
    {
        return true;
    }
    static constexpr const char* kSolution = R"cmake(cmake_minimum_required(VERSION 3.20)
project(GameBehaviours LANGUAGES CXX)

# This solution belongs to the game project. It links an engine that is already built.
# It does not configure MostlyHarmlessEngine.

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

if (NOT MH_ENGINE_DIR)
    message(FATAL_ERROR "MH_ENGINE_DIR must point at the MostlyHarmlessEngine checkout")
endif()
if (NOT MH_ENGINE_BUILD)
    set(MH_ENGINE_BUILD "${MH_ENGINE_DIR}/build")
endif()
file(TO_CMAKE_PATH "${MH_ENGINE_DIR}" MH_ENGINE_DIR)
file(TO_CMAKE_PATH "${MH_ENGINE_BUILD}" MH_ENGINE_BUILD)

get_filename_component(MH_PROJECT_DIR "${CMAKE_CURRENT_SOURCE_DIR}/.." ABSOLUTE)
file(TO_CMAKE_PATH "${MH_PROJECT_DIR}" MH_PROJECT_DIR)

set(_mh_host "${MH_ENGINE_BUILD}/mh-behaviour-host.cmake")
if (NOT EXISTS "${_mh_host}")
    message(FATAL_ERROR "Build the engine before this solution. Missing ${_mh_host}")
endif()
include("${_mh_host}")

include("${CMAKE_CURRENT_SOURCE_DIR}/sources.cmake")

add_library(GameBehaviours SHARED ${MH_BEHAVIOUR_SOURCES})
target_include_directories(GameBehaviours PRIVATE
    "${MH_ENGINE_DIR}/Engine/include"
    "${MH_ENGINE_DIR}/Game/src"
    "${MH_PROJECT_DIR}"
    ${MH_BEHAVIOUR_INCLUDES}
)
target_compile_definitions(GameBehaviours PRIVATE
    GAME_BEHAVIOURS_BUILD
    NOMINMAX
    WIN32_LEAN_AND_MEAN
)
target_link_libraries(GameBehaviours PRIVATE MostlyHarmless)
if (MSVC)
    target_compile_options(GameBehaviours PRIVATE /W4 /wd4251 /wd4275 /utf-8)
endif()
set_target_properties(GameBehaviours PROPERTIES
    RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin"
    LIBRARY_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin"
    ARCHIVE_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/lib"
)
)cmake";
    std::ofstream out(cmakePath, std::ios::binary | std::ios::trunc);
    if (!out)
    {
        error = "Could not write Behaviours/CMakeLists.txt";
        return false;
    }
    out << kSolution;
    return static_cast<bool>(out);
}

bool createProjectFolder(
    const std::filesystem::path& parent,
    const std::string& name,
    std::filesystem::path& outRoot,
    std::string& error,
    const std::filesystem::path& inputTemplate)
{
    outRoot.clear();
    if (!validProjectName(name, error))
    {
        return false;
    }
    std::error_code ec;
    if (parent.empty() || !std::filesystem::is_directory(parent, ec))
    {
        error = "Choose a location folder that already exists";
        return false;
    }

    const std::filesystem::path root = parent / pathFromUtf8(name);
    const bool existed = std::filesystem::exists(root, ec);
    if (existed && !directoryIsEmpty(root))
    {
        if (std::filesystem::is_regular_file(root / "project.json", ec))
        {
            error = "A project already exists there";
        }
        else
        {
            error = "That folder is not empty";
        }
        return false;
    }

    std::filesystem::create_directories(root / "ui", ec);
    if (!ec)
    {
        std::filesystem::create_directories(root / "audio", ec);
    }
    if (!ec)
    {
        std::filesystem::create_directories(root / "prefabs", ec);
    }
    if (!ec)
    {
        std::filesystem::create_directories(root / kProjectSourceFolder, ec);
    }
    if (!ec)
    {
        std::filesystem::create_directories(root / kProjectBehavioursFolder, ec);
    }
    if (!ec)
    {
        std::filesystem::create_directories(root / kProjectContentFolder, ec);
    }
    if (ec)
    {
        error = "Could not create the project folder";
        if (!existed)
        {
            std::filesystem::remove_all(root, ec);
        }
        return false;
    }

    auto fail = [&](const std::string& message) {
        error = message;
        if (!existed)
        {
            std::error_code removeEc;
            std::filesystem::remove_all(root, removeEc);
        }
        return false;
    };

    bool withPausePrefab = false;
    if (!inputTemplate.empty())
    {
        std::string pauseError;
        if (copyPauseUiFiles(inputTemplate.parent_path(), root, pauseError))
        {
            withPausePrefab = true;
        }
        else if (!pauseError.empty())
        {
            return fail(pauseError);
        }
    }
    std::vector<std::string> behaviourTypes;
    if (!inputTemplate.empty())
    {
        const std::filesystem::path sample = inputTemplate.parent_path() / kProjectBehavioursFolder;
        for (const char* type : {"PauseMenu"})
        {
            std::string copyError;
            const BehaviourCopy copied = copyBehaviourPair(sample, root / kProjectBehavioursFolder, type, copyError);
            if (copied == BehaviourCopy::Failed)
            {
                return fail(copyError);
            }
            if (copied == BehaviourCopy::Copied)
            {
                behaviourTypes.emplace_back(type);
            }
        }
    }
    bool withEngineSplash = false;
    bool withEngineIcon = false;
    if (!inputTemplate.empty())
    {
        std::string copyError;
        withEngineSplash = copyEngineContentFile(inputTemplate.parent_path(), root, kEngineSplashFile, copyError);
        if (!withEngineSplash && !copyError.empty())
        {
            return fail(copyError);
        }
        withEngineIcon = copyEngineContentFile(inputTemplate.parent_path(), root, kEngineIconFile, copyError);
        if (!withEngineIcon && !copyError.empty())
        {
            return fail(copyError);
        }
    }
    std::string projectJson =
        defaultProjectJson(name, withPausePrefab, behaviourTypes, withEngineSplash, withEngineIcon);
    if (!writeText(root / "project.json", projectJson, error))
    {
        return fail(error);
    }
    if (!writeText(root / "scene.json", defaultSceneJson(name), error))
    {
        return fail(error);
    }
    if (!writeText(root / "input.json", kDefaultInputJson, error))
    {
        return fail(error);
    }

    if (!writeProjectBehaviourFiles(root, behaviourTypes, error))
    {
        return fail(error);
    }
    if (!ensureBehaviourSolution(root, error))
    {
        return fail(error);
    }
    if (!inputTemplate.empty())
    {
        // The engine folder is the one that holds the template's Content folder.
        const std::filesystem::path engineRoot = inputTemplate.parent_path().parent_path();
        std::string agentError;
        if (!ensureAgentFiles(root, engineRoot, kDefaultMcpPort, agentError) && !agentError.empty())
        {
            return fail(agentError);
        }
    }

    outRoot = normalized(root);
    return true;
}

bool copyBuiltinPauseUi(
    const std::filesystem::path& engineContent,
    const std::filesystem::path& projectRoot,
    std::string& error)
{
    return copyPauseUiFiles(engineContent, projectRoot, error);
}

bool ensurePausePrefabAsset(const std::filesystem::path& projectRoot, std::string& error)
{
    error.clear();
    std::error_code ec;
    if (!std::filesystem::is_regular_file(projectRoot / "ui" / "pause.json", ec))
    {
        return true;
    }

    const std::filesystem::path path = projectRoot / "project.json";
    std::ifstream file(path);
    if (!file)
    {
        error = "Could not open " + pathToUtf8(path.filename());
        return false;
    }
    nlohmann::json json;
    try
    {
        file >> json;
    }
    catch (const std::exception& ex)
    {
        error = std::string("project.json: ") + ex.what();
        return false;
    }
    file.close();
    if (projectListsPausePrefab(json))
    {
        return true;
    }
    if (!json.is_object())
    {
        error = "project.json is not an object";
        return false;
    }
    if (!json.contains("assets") || !json["assets"].is_array())
    {
        json["assets"] = nlohmann::json::array();
    }
    nlohmann::json asset = nlohmann::json::object();
    asset["file"] = "ui/pause.json";
    asset["id"] = "pause";
    asset["name"] = "Pause";
    asset["type"] = "prefab";
    json["assets"].push_back(std::move(asset));
    return writeText(path, json.dump(2) + "\n", error);
}

bool ensureInputAsset(const std::filesystem::path& projectRoot, std::string& error)
{
    error.clear();
    std::error_code ec;
    if (!std::filesystem::is_regular_file(projectRoot / "input.json", ec))
    {
        return true;
    }

    const std::filesystem::path path = projectRoot / "project.json";
    std::ifstream file(path);
    if (!file)
    {
        error = "Could not open " + pathToUtf8(path.filename());
        return false;
    }
    nlohmann::json json;
    try
    {
        file >> json;
    }
    catch (const std::exception& ex)
    {
        error = std::string("project.json: ") + ex.what();
        return false;
    }
    file.close();
    if (projectListsInputAsset(json))
    {
        return true;
    }
    if (!json.is_object())
    {
        error = "project.json is not an object";
        return false;
    }
    if (!json.contains("assets") || !json["assets"].is_array())
    {
        json["assets"] = nlohmann::json::array();
    }
    nlohmann::json asset = nlohmann::json::object();
    asset["file"] = "input.json";
    asset["id"] = "game_input";
    asset["name"] = "Input";
    asset["type"] = "input";
    json["assets"].push_back(std::move(asset));
    return writeText(path, json.dump(2) + "\n", error);
}

namespace
{

constexpr const char* kAgentNotes = R"md(# Mostly Harmless Engine project

This folder is a game project of the Mostly Harmless Engine. The editor wrote this file the
first time it opened the project. It is yours to change: the editor does not write it again.

## Work through the editor

- `.mcp.json` in this folder starts the editor's MCP server, `mostly-harmless-editor`. It
  talks to the editor that has this project open, so the editor has to be running. A tool
  that answers `not_connected` means it is not.
- Call the `guide` tool first. It returns how to work with the editor and a list of topics;
  `guide(topic="ui")` returns one topic (the engine, rendering, UI, physics, behaviours,
  building the game and so on). Read the topic of what you are about to change. Then
  `get_project_info`: the project's scenes, its settings and the scene that is open, in one
  call.
- Change scenes, materials, prefabs and UI with the tools, not by editing their JSON files.
  The editor holds the open scene in memory and saves over the file.
- Look at the result with `capture_viewport` before you say something is done.

## What is where

- `project.json`: the asset catalog, the project settings and the startup scene.
- The other `.json` files beside it are scenes. `prefabs/`, `ui/`, `audio/` and
  `input.json` hold what their names say.
- `Content/`: cooked meshes, textures and clips. The editor's import writes them. Do not
  edit them by hand.
- `Source/`: the originals that were imported.
- `Behaviours/`: the gameplay code, C++ (`.h` and `.cpp`), compiled into
  `GameBehaviours.dll`. After a change call `reload_behaviours`. `Behaviours/build/` is
  generated.
- `Build/`: player packages from File > Build Game. Generated.

## Docs

The engine's docs are in `docs/` of the engine folder. The `--directory` path in
`.mcp.json` is `tools/mh_editor_mcp` of that folder. `llms.txt` is the index of the docs,
`guide/` is what `guide` returns, `editor-mcp.md` lists every tool, and
`game-behaviours.md`, `ui.md`, `scene-management.md`, `physics.md`, `audio.md` and
`terrain.md` cover their subjects.
)md";

// The editor's MCP tools that change nothing and write no file. capture_viewport is not
// here: it writes a PNG where the caller says.
constexpr const char* kProjectReadOnlyTools[] = {
    "guide",
    "ping",
    "get_project_info",
    "get_scene_state",
    "list_nodes",
    "get_node",
    "get_selection",
    "list_assets",
    "get_asset",
    "list_meshes",
    "list_materials",
    "list_prefabs",
    "list_clips",
    "get_mesh_bounds",
    "get_material_property",
    "list_behaviour_types",
    "list_node_behaviours",
    "get_level_script",
    "get_session_scripts",
    "list_input_actions",
    "ui_get",
    "ui_list_widgets",
    "ui_list_atlases",
};

bool readWholeText(const std::filesystem::path& path, std::string& out)
{
    std::ifstream file(path, std::ios::binary);
    if (!file)
    {
        return false;
    }
    out.assign(std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>());
    return true;
}

std::string forwardSlashes(const std::filesystem::path& path)
{
    std::string text = pathToUtf8(path);
    for (char& c : text)
    {
        if (c == '\\')
        {
            c = '/';
        }
    }
    return text;
}

} // namespace

bool ensureAgentFiles(
    const std::filesystem::path& projectRoot,
    const std::filesystem::path& engineRoot,
    unsigned short mcpPort,
    std::string& error)
{
    error.clear();
    std::error_code ec;
    if (projectRoot.empty() || !std::filesystem::is_directory(projectRoot, ec))
    {
        return false;
    }

    const std::filesystem::path notes = projectRoot / "AGENTS.md";
    if (!std::filesystem::exists(notes, ec) && !writeText(notes, kAgentNotes, error))
    {
        return false;
    }
    const std::filesystem::path claude = projectRoot / "CLAUDE.md";
    if (!std::filesystem::exists(claude, ec) && !writeText(claude, "@AGENTS.md\n", error))
    {
        return false;
    }

    const std::filesystem::path settings = projectRoot / ".claude" / "settings.json";
    if (!std::filesystem::exists(settings, ec))
    {
        std::filesystem::create_directories(settings.parent_path(), ec);
        nlohmann::json allow = nlohmann::json::array();
        for (const char* tool : kProjectReadOnlyTools)
        {
            allow.push_back(std::string("mcp__") + kProjectMcpServerName + "__" + tool);
        }
        nlohmann::json json = nlohmann::json::object();
        json["permissions"]["allow"] = std::move(allow);
        if (!writeText(settings, json.dump(2) + "\n", error))
        {
            return false;
        }
    }

    const std::filesystem::path sidecar = engineRoot / "tools" / "mh_editor_mcp";
    if (engineRoot.empty() || !std::filesystem::is_directory(sidecar, ec))
    {
        // No checkout to point at: the notes are still of use.
        return true;
    }
    // Relative inside the checkout, so a sample project's file does not name this machine.
    std::filesystem::path directory = sidecar;
    if (pathIsInsideDirectory(projectRoot, engineRoot))
    {
        const std::filesystem::path relative = std::filesystem::relative(sidecar, projectRoot, ec);
        if (!ec && !relative.empty())
        {
            directory = relative;
        }
    }

    const std::filesystem::path mcpPath = projectRoot / ".mcp.json";
    std::string before;
    nlohmann::json json = nlohmann::json::object();
    if (readWholeText(mcpPath, before))
    {
        json = nlohmann::json::parse(before, nullptr, false);
        if (!json.is_object() || (json.contains("mcpServers") && !json["mcpServers"].is_object()))
        {
            error = ".mcp.json is not a JSON object with mcpServers; left as it is";
            return false;
        }
    }
    nlohmann::json server = nlohmann::json::object();
    server["command"] = "uv";
    server["args"] = {"run", "--directory", forwardSlashes(directory), "python", "-m", "mh_editor_mcp"};
    server["env"] = {{"MH_EDITOR_HOST", "127.0.0.1"}, {"MH_EDITOR_PORT", std::to_string(mcpPort)}};
    json["mcpServers"][kProjectMcpServerName] = std::move(server);
    const std::string after = json.dump(2) + "\n";
    if (after == before)
    {
        return true;
    }
    return writeText(mcpPath, after, error);
}

unsigned short projectMcpPort(const std::filesystem::path& projectRoot)
{
    std::string text;
    if (projectRoot.empty() || !readWholeText(projectRoot / ".mcp.json", text))
    {
        return 0;
    }
    const nlohmann::json json = nlohmann::json::parse(text, nullptr, false);
    if (!json.is_object() || !json.contains("mcpServers") || !json["mcpServers"].is_object())
    {
        return 0;
    }
    const nlohmann::json& servers = json["mcpServers"];
    if (!servers.contains(kProjectMcpServerName) || !servers[kProjectMcpServerName].is_object())
    {
        return 0;
    }
    const nlohmann::json& server = servers[kProjectMcpServerName];
    if (!server.contains("env") || !server["env"].is_object() || !server["env"].contains("MH_EDITOR_PORT"))
    {
        return 0;
    }
    const nlohmann::json& value = server["env"]["MH_EDITOR_PORT"];
    long port = 0;
    if (value.is_number_integer())
    {
        port = value.get<long>();
    }
    else if (value.is_string())
    {
        const std::string digits = value.get<std::string>();
        if (digits.empty() || digits.size() > 5 ||
            !std::all_of(digits.begin(), digits.end(), [](unsigned char c) { return std::isdigit(c) != 0; }))
        {
            return 0;
        }
        port = std::stol(digits);
    }
    if (port < 1 || port > 65535)
    {
        return 0;
    }
    return static_cast<unsigned short>(port);
}
