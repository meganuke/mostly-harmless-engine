#include "GameBuild.h"
#include "TextureCompress.h"

#include "ProjectFolder.h"

#include "MostlyHarmless/Config.h"
#include "MostlyHarmless/Log.h"
#include "MostlyHarmless/Files.h"
#include "MostlyHarmless/Image.h"
#include "MostlyHarmless/ImageImporter.h"
#include "MostlyHarmless/Paths.h"

#include <algorithm>
#include <cctype>
#include <cerrno>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <exception>
#include <fstream>
#include <system_error>
#include <vector>

#include <nlohmann/json.hpp>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <shellapi.h>
#include <shlobj.h>
#else
#include <fcntl.h>
#include <sys/wait.h>
#include <unistd.h>
#endif

namespace
{

// What a desktop package is made of on this platform: the files beside the engine's player in
// build/bin/Game/<Config>, and the folder under Build/ the package is written into.
#if defined(__APPLE__)
// macOS: the game is an application, Build/Mac/<name>.app. Everything a package has on the
// other systems sits beside the program in Contents/MacOS, where the engine looks for it, and
// Vulkan travels inside (the loader and MoltenVK). It is not signed with a developer identity.
const char* const kPackageFolder = "Mac";
const char* const kVulkanLoaderLibrary = "libvulkan.1.dylib";
const char* const kMoltenVkLibrary = "libMoltenVK.dylib";
const char* const kPackageLabel = "Replacing the Mac package";
const char* const kPlayerFile = "Game";
// A packaged game is <name>.arm64 or <name>.x86_64, after the processor it was built for.
#if defined(__aarch64__) || defined(__arm64__)
const char* const kExeSuffix = ".arm64";
#else
const char* const kExeSuffix = ".x86_64";
#endif
const char* const kEngineLibrary = "libMostlyHarmless.dylib";
const char* const kOpenAlLibrary = "libopenal.1.dylib";
const char* const kSdlLibrary = "libSDL2-2.0.0.dylib";
const char* const kSdlDebugLibrary = "libSDL2-2.0d.0.dylib";
const char* const kBehaviourLibrary = "libGameBehaviours.dylib";
#elif defined(__linux__)
const char* const kPackageFolder = "Linux";
const char* const kPackageLabel = "Replacing the Linux package";
const char* const kPlayerFile = "Game";
// A packaged game is <name>.x86_64: a name without an extension could be a project folder's.
const char* const kExeSuffix = ".x86_64";
const char* const kEngineLibrary = "libMostlyHarmless.so";
const char* const kOpenAlLibrary = "libopenal.so.1";
const char* const kSdlLibrary = "libSDL2-2.0.so.0";
const char* const kSdlDebugLibrary = "libSDL2-2.0d.so.0";
const char* const kBehaviourLibrary = "libGameBehaviours.so";
#else
const char* const kPackageFolder = kProjectWindowsFolder;
const char* const kPackageLabel = "Replacing the Windows package";
const char* const kPlayerFile = "Game.exe";
const char* const kExeSuffix = ".exe";
const char* const kEngineLibrary = "MostlyHarmless.dll";
const char* const kOpenAlLibrary = "OpenAL32.dll";
const char* const kSdlLibrary = "SDL2.dll";
const char* const kSdlDebugLibrary = "SDL2d.dll";
const char* const kBehaviourLibrary = "GameBehaviours.dll";
#endif

// The notices of the libraries a game carries, beside the player and in every package.
const char* const kThirdPartyFile = "THIRD_PARTY.md";
const char* const kLicensesFolder = "licenses";

// project.json "executable" is the stem. A missing key, a bad file, or a name Windows
// cannot use falls back to game.exe. The engine player in bin/Game stays Game.exe.
std::string packagedGameExeName(const std::filesystem::path& projectRoot)
{
    std::ifstream file(projectRoot / "project.json");
    if (!file)
    {
        return std::string("game") + kExeSuffix;
    }
    try
    {
        nlohmann::json json;
        file >> json;
        if (json.is_object() && json.contains("executable") && json["executable"].is_string())
        {
            std::string stem;
            std::string stemError;
            if (normalizeExecutableStem(json["executable"].get<std::string>(), stem, stemError))
            {
                return stem + kExeSuffix;
            }
        }
    }
    catch (const std::exception&)
    {
    }
    return std::string("game") + kExeSuffix;
}

std::string lowerUtf8(const std::filesystem::path& path)
{
    std::string text = mh::pathToUtf8(path);
    for (char& c : text)
    {
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    }
    return text;
}

bool skipTopLevel(const std::filesystem::path& name)
{
    const std::string utf8 = mh::pathToUtf8(name);
    if (utf8.empty() || utf8[0] == '.')
    {
        return true;
    }
    return name == kProjectSourceFolder || name == kProjectBuildFolder || name == kProjectBehavioursFolder
        || name == kProjectWebFolder;
}

// Authoring notes. Both packages read project.json for the startup scene.
// docs/ is handled apart: JSON data files in that folder are runtime data.
bool skipAuthoringNotes(const std::filesystem::path& name)
{
    // What the editor writes for AI agents (ensureAgentFiles). .mcp.json goes with the dot files.
    const std::string file = lowerUtf8(name.filename());
    if (file == "agents.md" || file == "claude.md")
    {
        return true;
    }
    // Backup copies of a scene or a prefab (scene.json.bak, scene.json.before_x.bak).
    if (file.find(".bak") != std::string::npos)
    {
        return true;
    }
    return lowerUtf8(name.stem()) == "startup";
}

bool webDocDataFile(const std::filesystem::path& name)
{
    const std::string file = lowerUtf8(name.filename());
    if (file.find(".bak") != std::string::npos)
    {
        return false;
    }
    return lowerUtf8(name.extension()) == ".json";
}

struct PackageNote
{
    PackageProgressFn fn = nullptr;
    void* user = nullptr;
    int files = 0;

    void note(float fraction, const char* label) const
    {
        if (fn)
        {
            fn(user, fraction, label);
        }
    }

    void file(float start, float end, const char* label)
    {
        ++files;
        if (!fn || (files % 12) != 0)
        {
            return;
        }
        const float seen = static_cast<float>(files);
        const float t = seen / (seen + 80.f);
        note(start + (end - start) * t, label);
    }
};

bool copyDocsRuntime(
    const std::filesystem::path& from,
    const std::filesystem::path& to,
    std::string& error,
    PackageNote* note,
    float noteStart,
    float noteEnd,
    const char* noteLabel)
{
    std::error_code ec;
    std::filesystem::directory_iterator it(from, ec);
    if (ec)
    {
        error = "Could not read " + mh::pathToUtf8(from);
        return false;
    }
    bool created = false;
    const std::filesystem::directory_iterator end;
    for (; !ec && it != end; it.increment(ec))
    {
        std::error_code entryEc;
        const bool link = it->is_symlink(entryEc);
        if (entryEc)
        {
            error = "Could not read " + mh::pathToUtf8(it->path());
            return false;
        }
        if (link || !it->is_regular_file(entryEc))
        {
            if (entryEc)
            {
                error = "Could not read " + mh::pathToUtf8(it->path());
                return false;
            }
            continue;
        }
        const std::filesystem::path name = it->path().filename();
        if (!webDocDataFile(name))
        {
            continue;
        }
        if (!created)
        {
            std::filesystem::create_directories(to, entryEc);
            if (entryEc)
            {
                error = "Could not create " + mh::pathToUtf8(to);
                return false;
            }
            created = true;
        }
        std::filesystem::copy_file(
            it->path(), to / name, std::filesystem::copy_options::overwrite_existing, entryEc);
        if (entryEc)
        {
            error = "Could not copy " + mh::pathToUtf8(it->path());
            return false;
        }
        if (note)
        {
            note->file(noteStart, noteEnd, noteLabel);
        }
    }
    if (ec)
    {
        error = "Could not read " + mh::pathToUtf8(from);
        return false;
    }
    return true;
}

bool copyTree(
    const std::filesystem::path& from,
    const std::filesystem::path& to,
    bool topLevel,
    std::string& error,
    PackageNote* note,
    float noteStart,
    float noteEnd,
    const char* noteLabel,
    bool skipNotes = false)
{
    std::error_code ec;
    std::filesystem::create_directories(to, ec);
    if (ec)
    {
        error = "Could not create " + mh::pathToUtf8(to);
        return false;
    }

    std::filesystem::directory_iterator it(from, ec);
    if (ec)
    {
        error = "Could not read " + mh::pathToUtf8(from);
        return false;
    }
    const std::filesystem::directory_iterator end;
    for (; !ec && it != end; it.increment(ec))
    {
        const std::filesystem::path name = it->path().filename();
        if (topLevel && skipNotes && lowerUtf8(name) == "docs")
        {
            if (!copyDocsRuntime(it->path(), to / name, error, note, noteStart, noteEnd, noteLabel))
            {
                return false;
            }
            continue;
        }
        if (topLevel && (skipTopLevel(name) || (skipNotes && skipAuthoringNotes(name))))
        {
            continue;
        }

        std::error_code entryEc;
        const bool link = it->is_symlink(entryEc);
        if (entryEc)
        {
            error = "Could not read " + mh::pathToUtf8(it->path());
            return false;
        }
        if (link)
        {
            continue;
        }

        const std::filesystem::path dest = to / name;
        if (it->is_directory(entryEc))
        {
            if (entryEc)
            {
                error = "Could not read " + mh::pathToUtf8(it->path());
                return false;
            }
            if (!copyTree(it->path(), dest, false, error, note, noteStart, noteEnd, noteLabel))
            {
                return false;
            }
            continue;
        }
        const bool regular = it->is_regular_file(entryEc);
        if (entryEc)
        {
            error = "Could not read " + mh::pathToUtf8(it->path());
            return false;
        }
        if (!regular)
        {
            continue;
        }
        std::filesystem::copy_file(
            it->path(), dest, std::filesystem::copy_options::overwrite_existing, entryEc);
        if (entryEc)
        {
            error = "Could not copy " + mh::pathToUtf8(it->path());
            return false;
        }
        if (note)
        {
            note->file(noteStart, noteEnd, noteLabel);
        }
    }
    if (ec)
    {
        error = "Could not read " + mh::pathToUtf8(from);
        return false;
    }
    return true;
}

bool endsWith(const std::string& text, const char* suffix)
{
    const std::size_t length = std::strlen(suffix);
    return text.size() >= length && text.compare(text.size() - length, length, suffix) == 0;
}

bool fileReady(const std::filesystem::path& path, std::string& error)
{
    std::error_code ec;
    if (!std::filesystem::is_regular_file(path, ec) || ec)
    {
        error = mh::pathToUtf8(path.filename()) + " was not found in " + mh::pathToUtf8(path.parent_path());
        return false;
    }
    return true;
}

bool copyRequiredFile(
    const std::filesystem::path& from,
    const std::filesystem::path& to,
    std::string& error);

// THIRD_PARTY.md and the licenses folder beside the player: the notices of the libraries every
// game carries. They go into the package root.
bool copyThirdPartyNotices(const std::filesystem::path& gameDir, const std::filesystem::path& outDir, std::string& error)
{
    if (!copyRequiredFile(gameDir / kThirdPartyFile, outDir / kThirdPartyFile, error))
    {
        return false;
    }
    const std::filesystem::path from = gameDir / kLicensesFolder;
    std::error_code ec;
    std::filesystem::directory_iterator it(from, ec);
    if (ec)
    {
        error = "Could not read " + mh::pathToUtf8(from);
        return false;
    }
    for (const std::filesystem::directory_entry& entry : it)
    {
        if (entry.is_regular_file(ec)
            && !copyRequiredFile(entry.path(), outDir / kLicensesFolder / entry.path().filename(), error))
        {
            return false;
        }
    }
    return true;
}

bool copyRequiredFile(
    const std::filesystem::path& from,
    const std::filesystem::path& to,
    std::string& error)
{
    if (!fileReady(from, error))
    {
        return false;
    }
    std::error_code ec;
    const std::filesystem::path parent = to.parent_path();
    if (!parent.empty())
    {
        std::filesystem::create_directories(parent, ec);
        if (ec)
        {
            error = "Could not create " + mh::pathToUtf8(parent);
            return false;
        }
    }
    std::filesystem::copy_file(from, to, std::filesystem::copy_options::overwrite_existing, ec);
    if (ec)
    {
        error = "Could not copy " + mh::pathToUtf8(from.filename());
        return false;
    }
    return true;
}

// Prod refuses a debug DLL (SDL2d.dll). d3dcompiler_47.dll does not match.
bool debugRuntimeDll(const std::string& lowerName)
{
#if defined(__APPLE__)
    // libSDL2-2.0d.0.dylib, libGameBehavioursd.dylib.
    return lowerName.find("d.0.dylib") != std::string::npos || lowerName.find("d.dylib") != std::string::npos;
#elif defined(__linux__)
    // libSDL2-2.0d.so.0, libGameBehavioursd.so.
    return lowerName.find("d.so") != std::string::npos;
#else
    return endsWith(lowerName, "d.dll");
#endif
}

// A file name that is one of the runtime's libraries.
bool runtimeLibraryName(const std::string& lowerName)
{
#if defined(__APPLE__)
    return lowerName.find(".dylib") != std::string::npos;
#elif defined(__linux__)
    return lowerName.find(".so") != std::string::npos;
#else
    return lowerName.size() >= 4 && lowerName.compare(lowerName.size() - 4, 4, ".dll") == 0;
#endif
}

// The Visual C++ runtime the player is built against, as the engine's build leaves it beside
// Game.exe (mh_copy_vc_runtime in the root CMakeLists): the release one only, the debug one may
// not be given away.
bool vcRuntimeDll(const std::string& lowerName)
{
    const bool named = lowerName.rfind("vcruntime140", 0) == 0 || lowerName.rfind("msvcp140", 0) == 0
        || lowerName.rfind("concrt140", 0) == 0;
    // Debug ones: vcruntime140d, vcruntime140_1d, msvcp140d_atomic_wait.
    return named && endsWith(lowerName, ".dll") && !endsWith(lowerName, "d.dll")
        && lowerName.find("140d") == std::string::npos;
}

std::string canonicalRendererName(std::string name)
{
    for (char& c : name)
    {
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    }
    if (name == "vulkan" || name == "vk")
    {
        return "vulkan";
    }
    if (name == "webgpu")
    {
        return "webgpu";
    }
    return "opengl";
}

// The "graphics" block of a project as the game reads it on one platform: what
// "graphics.platforms" has for that platform over the project's own values, put together as
// the engine does (mh::platformGraphicsJson). Null when the project has no such block.
nlohmann::json platformGraphicsOf(const std::filesystem::path& projectRoot, const std::string& platform)
{
    std::ifstream file(projectRoot / "project.json");
    if (!file)
    {
        return nullptr;
    }
    try
    {
        nlohmann::json json;
        file >> json;
        if (!json.is_object() || !json.contains("graphics") || !json["graphics"].is_object())
        {
            return nullptr;
        }
        return nlohmann::json::parse(mh::platformGraphicsJson(json["graphics"].dump(), platform));
    }
    catch (const std::exception&)
    {
        return nullptr;
    }
}

// The renderer a package for this platform starts with: the project's, or the platform's own.
std::string readRendererName(const std::filesystem::path& projectRoot, const std::filesystem::path& gameDir)
{
    auto fromFile = [](const std::filesystem::path& path) -> std::string {
        std::ifstream file(path);
        if (!file)
        {
            return {};
        }
        try
        {
            nlohmann::json json;
            file >> json;
            if (!json.is_object() || !json.contains("renderer") || !json["renderer"].is_string())
            {
                return {};
            }
            return json["renderer"].get<std::string>();
        }
        catch (const std::exception&)
        {
            return {};
        }
    };

    const nlohmann::json graphics = platformGraphicsOf(projectRoot, mh::graphicsPlatform());
    const std::string project =
        graphics.is_object() && graphics.contains("renderer") && graphics["renderer"].is_string() ? graphics["renderer"].get<std::string>() : std::string();
    if (!project.empty())
    {
        return canonicalRendererName(project);
    }
    const std::string engine = fromFile(gameDir / "engine.json");
    if (!engine.empty())
    {
        return canonicalRendererName(engine);
    }
    return "opengl";
}

// Empty icon is valid. A set icon has to be a PNG inside the project, outside
// Source, Build, and Web. The player loads that same relative path.
bool normalizePackageIcon(const std::string& raw, std::string& out, std::string& error)
{
    std::string trimmed = raw;
    while (!trimmed.empty() && std::isspace(static_cast<unsigned char>(trimmed.front())))
    {
        trimmed.erase(trimmed.begin());
    }
    while (!trimmed.empty() && std::isspace(static_cast<unsigned char>(trimmed.back())))
    {
        trimmed.pop_back();
    }
    if (trimmed.empty())
    {
        out.clear();
        return true;
    }
    const std::filesystem::path relative = mh::pathFromUtf8(trimmed);
    if (relative.is_absolute())
    {
        error = "Icon path has to stay inside the project";
        return false;
    }
    for (const std::filesystem::path& part : relative)
    {
        if (part == "..")
        {
            error = "Icon path has to stay inside the project";
            return false;
        }
    }
    std::string ext = lowerUtf8(relative.extension());
    if (ext != ".png")
    {
        error = "Icon has to be a PNG";
        return false;
    }
    if (isProjectSourceRelative(relative) || isProjectBuildRelative(relative) || isProjectWebRelative(relative))
    {
        error = "Icon has to be a project PNG, not a file in Source, Build, or Web";
        return false;
    }
    out = mh::pathToUtf8(relative.lexically_normal());
    for (char& c : out)
    {
        if (c == '\\')
        {
            c = '/';
        }
    }
    return true;
}

struct PackageInputs
{
    std::string renderer;
    std::string version;
    std::string icon;
    std::filesystem::path sdlDll;
};

bool readWindowsBuildFields(
    const std::filesystem::path& projectRoot,
    PackageInputs& inputs,
    std::string& error)
{
    inputs.version.clear();
    inputs.icon.clear();
    std::ifstream file(projectRoot / "project.json");
    if (!file)
    {
        return true;
    }
    try
    {
        nlohmann::json json;
        file >> json;
        if (!json.is_object() || !json.contains("build") || !json["build"].is_object())
        {
            return true;
        }
        const auto& build = json["build"];
        if (!build.contains("windows"))
        {
            return true;
        }
        if (!build["windows"].is_object())
        {
            error = "build.windows must be an object";
            return false;
        }
        const auto& windows = build["windows"];
        if (windows.contains("version"))
        {
            if (!windows["version"].is_string())
            {
                error = "build.windows.version must be a string";
                return false;
            }
            inputs.version = windows["version"].get<std::string>();
        }
        if (windows.contains("icon"))
        {
            if (!windows["icon"].is_string())
            {
                error = "build.windows.icon must be a string";
                return false;
            }
            if (!normalizePackageIcon(windows["icon"].get<std::string>(), inputs.icon, error))
            {
                return false;
            }
        }
    }
    catch (const std::exception& ex)
    {
        error = std::string("Could not read project.json: ") + ex.what();
        return false;
    }
    return true;
}

bool glslShadersReady(const std::filesystem::path& shaderDir, std::string& error)
{
    std::error_code ec;
    if (!std::filesystem::is_directory(shaderDir, ec) || ec)
    {
        error = "shaders were not found in " + mh::pathToUtf8(shaderDir);
        return false;
    }
    std::filesystem::recursive_directory_iterator it(
        shaderDir, std::filesystem::directory_options::skip_permission_denied, ec);
    if (ec)
    {
        error = "Could not read " + mh::pathToUtf8(shaderDir);
        return false;
    }
    const std::filesystem::recursive_directory_iterator end;
    for (; !ec && it != end; it.increment(ec))
    {
        const std::string dirName = lowerUtf8(it->path().filename());
        std::error_code entryEc;
        if (it->is_directory(entryEc) && !entryEc && (dirName == "vulkan" || dirName == "webgpu"))
        {
            it.disable_recursion_pending();
            continue;
        }
        if (!it->is_regular_file(entryEc) || entryEc)
        {
            continue;
        }
        const std::string name = lowerUtf8(it->path().filename());
        if (endsWith(name, ".pdb") || endsWith(name, ".ilk") || endsWith(name, ".spv"))
        {
            continue;
        }
        return true;
    }
    if (ec)
    {
        error = "Could not read " + mh::pathToUtf8(shaderDir);
        return false;
    }
    error = "shaders were not found in " + mh::pathToUtf8(shaderDir);
    return false;
}

bool vulkanShadersReady(const std::filesystem::path& gameDir, std::string& error)
{
    const std::filesystem::path dir = gameDir / "shaders" / "vulkan";
    std::error_code ec;
    if (!std::filesystem::is_directory(dir, ec) || ec)
    {
        error = "shaders/vulkan was not found in " + mh::pathToUtf8(gameDir);
        return false;
    }
    std::filesystem::directory_iterator it(dir, ec);
    if (ec)
    {
        error = "Could not read " + mh::pathToUtf8(dir);
        return false;
    }
    const std::filesystem::directory_iterator end;
    for (; !ec && it != end; it.increment(ec))
    {
        std::error_code entryEc;
        if (!it->is_regular_file(entryEc) || entryEc)
        {
            continue;
        }
        if (endsWith(lowerUtf8(it->path().filename()), ".spv"))
        {
            return true;
        }
    }
    if (ec)
    {
        error = "Could not read " + mh::pathToUtf8(dir);
        return false;
    }
    error = "shaders/vulkan was not found in " + mh::pathToUtf8(gameDir);
    return false;
}

bool preparePackageInputs(
    const std::filesystem::path& projectRoot,
    const std::filesystem::path& gameDir,
    bool dev,
    PackageInputs& inputs,
    std::string& error)
{
    inputs = PackageInputs{};
    inputs.renderer = readRendererName(projectRoot, gameDir);
    if (!readWindowsBuildFields(projectRoot, inputs, error))
    {
        return false;
    }
    if (!inputs.icon.empty())
    {
        const std::filesystem::path iconPath = projectRoot / mh::pathFromUtf8(inputs.icon);
        std::error_code ec;
        if (!std::filesystem::is_regular_file(iconPath, ec) || ec)
        {
            error = "Icon file was not found: " + inputs.icon;
            return false;
        }
    }

#if !defined(_WIN32) && !defined(__linux__)
    if (inputs.renderer == "webgpu")
    {
        error = "The WebGPU renderer is not in this platform's player. Set graphics.renderer to vulkan or opengl.";
        return false;
    }
#endif
    if (!fileReady(gameDir / kPlayerFile, error))
    {
        error += ". Build the Game target first.";
        return false;
    }
    if (!fileReady(gameDir / kEngineLibrary, error)
        || !fileReady(gameDir / kOpenAlLibrary, error) || !fileReady(gameDir / "LICENSE-OpenAL-Soft.txt", error)
        || !fileReady(gameDir / kThirdPartyFile, error) || !fileReady(gameDir / kLicensesFolder / "SDL2.txt", error)
        || !fileReady(gameDir / "engine.json", error))
    {
        return false;
    }
    const std::filesystem::path sdlDebug = gameDir / kSdlDebugLibrary;
    const std::filesystem::path sdlRelease = gameDir / kSdlLibrary;
    std::error_code ec;
    if (dev && std::filesystem::is_regular_file(sdlDebug, ec))
    {
        inputs.sdlDll = sdlDebug;
    }
    else if (std::filesystem::is_regular_file(sdlRelease, ec))
    {
        inputs.sdlDll = sdlRelease;
    }
    else if (dev)
    {
        error = std::string(kSdlLibrary) + " was not found in " + mh::pathToUtf8(gameDir) + ". Dev also looks for "
            + kSdlDebugLibrary + ".";
        return false;
    }
    else
    {
        error = std::string(kSdlLibrary) + " was not found in " + mh::pathToUtf8(gameDir);
        return false;
    }
    if (!dev && debugRuntimeDll(lowerUtf8(inputs.sdlDll.filename())))
    {
        error = std::string(kSdlLibrary) + " was not found in " + mh::pathToUtf8(gameDir);
        return false;
    }

    const std::filesystem::path fonts = gameDir / "ui" / "fonts";
    if (!fileReady(fonts / "DejaVuSans.ttf", error) || !fileReady(fonts / "DejaVuSans.LICENSE.txt", error))
    {
        return false;
    }

    // A desktop package carries the shaders of both Vulkan and OpenGL: whoever plays may
    // pick either in engine.json. WebGPU's go in only when the project is set to it.
    {
        if (!vulkanShadersReady(gameDir, error))
        {
            return false;
        }
    }
    if (inputs.renderer == "webgpu")
    {
        if (!glslShadersReady(gameDir / "shaders" / "webgpu", error))
        {
            if (error.compare(0, 14, "Could not read") != 0)
            {
                error = "shaders/webgpu was not found in " + mh::pathToUtf8(gameDir);
            }
            return false;
        }
#if defined(__linux__) || defined(__APPLE__)
        // Dawn draws through Vulkan here and needs no compiler library beside it.
#if defined(__APPLE__)
        const char* dlls[] = {"libMostlyHarmlessWebGpu.dylib"};
#else
        const char* dlls[] = {"libMostlyHarmlessWebGpu.so"};
#endif
#else
        const char* dlls[] = {
            "MostlyHarmlessWebGpu.dll", "dxcompiler.dll", "dxil.dll", "d3dcompiler_47.dll"};
#endif
        for (const char* name : dlls)
        {
            if (!fileReady(gameDir / name, error))
            {
                return false;
            }
        }
    }
    if (!glslShadersReady(gameDir / "shaders", error))
    {
        return false;
    }
    return true;
}

bool copyGlslShaders(
    const std::filesystem::path& from,
    const std::filesystem::path& to,
    std::string& error,
    PackageNote* note)
{
    std::error_code ec;
    std::filesystem::create_directories(to, ec);
    if (ec)
    {
        error = "Could not create " + mh::pathToUtf8(to);
        return false;
    }
    std::filesystem::directory_iterator it(from, ec);
    if (ec)
    {
        error = "Could not read " + mh::pathToUtf8(from);
        return false;
    }
    const std::filesystem::directory_iterator end;
    for (; !ec && it != end; it.increment(ec))
    {
        const std::string dirName = lowerUtf8(it->path().filename());
        std::error_code entryEc;
        if (it->is_directory(entryEc))
        {
            if (entryEc)
            {
                error = "Could not read " + mh::pathToUtf8(it->path());
                return false;
            }
            if (dirName == "vulkan" || dirName == "webgpu")
            {
                continue;
            }
            if (!copyGlslShaders(it->path(), to / it->path().filename(), error, note))
            {
                return false;
            }
            continue;
        }
        if (!it->is_regular_file(entryEc) || entryEc)
        {
            continue;
        }
        const std::string name = lowerUtf8(it->path().filename());
        if (endsWith(name, ".pdb") || endsWith(name, ".ilk") || endsWith(name, ".spv"))
        {
            continue;
        }
        std::filesystem::copy_file(
            it->path(),
            to / it->path().filename(),
            std::filesystem::copy_options::overwrite_existing,
            entryEc);
        if (entryEc)
        {
            error = "Could not copy " + mh::pathToUtf8(it->path().filename());
            return false;
        }
        if (note)
        {
            note->file(0.78f, 0.88f, "Copying the game");
        }
    }
    if (ec)
    {
        error = "Could not read " + mh::pathToUtf8(from);
        return false;
    }
    return true;
}

bool copyVulkanShaders(
    const std::filesystem::path& gameDir,
    const std::filesystem::path& outDir,
    std::string& error,
    PackageNote* note)
{
    const std::filesystem::path from = gameDir / "shaders" / "vulkan";
    const std::filesystem::path to = outDir / "shaders" / "vulkan";
    std::error_code ec;
    std::filesystem::create_directories(to, ec);
    if (ec)
    {
        error = "Could not create " + mh::pathToUtf8(to);
        return false;
    }
    std::filesystem::directory_iterator it(from, ec);
    if (ec)
    {
        error = "Could not read " + mh::pathToUtf8(from);
        return false;
    }
    int copied = 0;
    const std::filesystem::directory_iterator end;
    for (; !ec && it != end; it.increment(ec))
    {
        std::error_code entryEc;
        if (!it->is_regular_file(entryEc) || entryEc)
        {
            continue;
        }
        if (!endsWith(lowerUtf8(it->path().filename()), ".spv"))
        {
            continue;
        }
        std::filesystem::copy_file(
            it->path(),
            to / it->path().filename(),
            std::filesystem::copy_options::overwrite_existing,
            entryEc);
        if (entryEc)
        {
            error = "Could not copy " + mh::pathToUtf8(it->path().filename());
            return false;
        }
        ++copied;
        if (note)
        {
            note->file(0.78f, 0.88f, "Copying the game");
        }
    }
    if (ec)
    {
        error = "Could not read " + mh::pathToUtf8(from);
        return false;
    }
    if (copied == 0)
    {
        error = "shaders/vulkan was not found in " + mh::pathToUtf8(gameDir);
        return false;
    }
    return true;
}

bool copyRuntime(
    const std::filesystem::path& gameDir,
    const std::filesystem::path& outDir,
    const std::string& exeName,
    const PackageInputs& inputs,
    std::string& error,
    PackageNote* note)
{
    if (!copyRequiredFile(gameDir / kPlayerFile, outDir / exeName, error)
        || !copyRequiredFile(gameDir / kEngineLibrary, outDir / kEngineLibrary, error)
        || !copyRequiredFile(inputs.sdlDll, outDir / inputs.sdlDll.filename(), error)
        || !copyRequiredFile(gameDir / kOpenAlLibrary, outDir / kOpenAlLibrary, error)
        || !copyRequiredFile(gameDir / "LICENSE-OpenAL-Soft.txt", outDir / "LICENSE-OpenAL-Soft.txt", error)
        || !copyThirdPartyNotices(gameDir, outDir, error))
    {
        return false;
    }
#if defined(__APPLE__)
    // Vulkan goes with the game: the loader the engine is linked to, and MoltenVK.
    if (!copyRequiredFile(gameDir / kVulkanLoaderLibrary, outDir / kVulkanLoaderLibrary, error)
        || !copyRequiredFile(gameDir / kMoltenVkLibrary, outDir / kMoltenVkLibrary, error))
    {
        error += ". Build the Game target again; MoltenVK has to be installed where the engine is built.";
        return false;
    }
    for (const char* licence : {"LICENSE-MoltenVK.txt", "LICENSE-Vulkan-Loader.txt"})
    {
        std::error_code licenceEc;
        if (std::filesystem::is_regular_file(gameDir / licence, licenceEc))
        {
            std::filesystem::copy_file(
                gameDir / licence, outDir / licence, std::filesystem::copy_options::overwrite_existing, licenceEc);
        }
    }
#endif
    // With these beside it the game runs on a machine that has no Visual C++ runtime installed,
    // or an older one. A player folder without them still packages, and the game then needs
    // the runtime installed.
#if defined(_WIN32)
    {
        bool any = false;
        std::error_code ec;
        std::filesystem::directory_iterator it(gameDir, ec);
        const std::filesystem::directory_iterator end;
        for (; !ec && it != end; it.increment(ec))
        {
            std::error_code entryEc;
            if (!it->is_regular_file(entryEc) || entryEc || !vcRuntimeDll(lowerUtf8(it->path().filename())))
            {
                continue;
            }
            if (!copyRequiredFile(it->path(), outDir / it->path().filename(), error))
            {
                return false;
            }
            any = true;
        }
        if (!any)
        {
            mh::logWarn(
                "Build Game: the Visual C++ runtime DLLs are not beside Game.exe; the game will need "
                "the Visual C++ Redistributable installed where it runs");
        }
    }
#endif

    const std::filesystem::path fonts = gameDir / "ui" / "fonts";
    const std::filesystem::path fontDest = outDir / "ui" / "fonts";
    if (!copyRequiredFile(fonts / "DejaVuSans.ttf", fontDest / "DejaVuSans.ttf", error)
        || !copyRequiredFile(fonts / "DejaVuSans.LICENSE.txt", fontDest / "DejaVuSans.LICENSE.txt", error))
    {
        return false;
    }

    // Both desktop renderers' shaders, whichever the project is set to.
    {
        if (!copyVulkanShaders(gameDir, outDir, error, note))
        {
            return false;
        }
    }
    if (inputs.renderer == "webgpu")
    {
        if (!copyGlslShaders(gameDir / "shaders" / "webgpu", outDir / "shaders" / "webgpu", error, note))
        {
            return false;
        }
#if defined(__linux__) || defined(__APPLE__)
        // Dawn draws through Vulkan here and needs no compiler library beside it.
#if defined(__APPLE__)
        const char* dlls[] = {"libMostlyHarmlessWebGpu.dylib"};
#else
        const char* dlls[] = {"libMostlyHarmlessWebGpu.so"};
#endif
#else
        const char* dlls[] = {
            "MostlyHarmlessWebGpu.dll", "dxcompiler.dll", "dxil.dll", "d3dcompiler_47.dll"};
#endif
        for (const char* name : dlls)
        {
            if (!copyRequiredFile(gameDir / name, outDir / name, error))
            {
                return false;
            }
        }
    }
    {
        if (!copyGlslShaders(gameDir / "shaders", outDir / "shaders", error, note))
        {
            return false;
        }
        // The compute programs (GpuCompute.h) have one source for every backend, kept with
        // the Vulkan shaders: OpenGL reads it from there.
        const std::filesystem::path computeFrom = gameDir / "shaders" / "vulkan";
        const std::filesystem::path computeTo = outDir / "shaders" / "vulkan";
        std::error_code ec;
        std::filesystem::directory_iterator it(computeFrom, ec);
        const std::filesystem::directory_iterator end;
        for (; !ec && it != end; it.increment(ec))
        {
            std::error_code entryEc;
            if (!it->is_regular_file(entryEc) || entryEc || !endsWith(lowerUtf8(it->path().filename()), ".comp"))
            {
                continue;
            }
            std::filesystem::create_directories(computeTo, entryEc);
            std::filesystem::copy_file(
                it->path(),
                computeTo / it->path().filename(),
                std::filesystem::copy_options::overwrite_existing,
                entryEc);
            if (entryEc)
            {
                error = "Could not copy " + mh::pathToUtf8(it->path().filename());
                return false;
            }
        }
    }
    return true;
}

bool writeBuildManifest(
    const std::filesystem::path& outDir,
    bool dev,
    const std::string& version,
    std::string& error)
{
    const nlohmann::json json = {
        {"platform", "windows"},
        {"configuration", dev ? "dev" : "prod"},
        {"version", version},
    };
    std::ofstream file(outDir / "build.json", std::ios::binary);
    if (!file)
    {
        error = "Could not write build.json";
        return false;
    }
    file << json.dump(2) << '\n';
    if (!file)
    {
        error = "Could not write build.json";
        return false;
    }
    return true;
}

// What the project's graphics say of the window: the title for the executable, and the three
// things engine.json carries.
struct ProjectWindow
{
    std::string title;
    int width = 1280;
    int height = 720;
    bool fullscreen = false;
};

ProjectWindow readProjectWindow(const std::filesystem::path& projectRoot)
{
    ProjectWindow out;
    try
    {
        // As this platform has it: a size or a full screen of its own over the project's.
        const nlohmann::json graphics = platformGraphicsOf(projectRoot, mh::graphicsPlatform());
        if (!graphics.is_object() || !graphics.contains("window") || !graphics["window"].is_object())
        {
            return out;
        }
        const auto& window = graphics["window"];
        if (window.contains("title") && window["title"].is_string())
        {
            out.title = window["title"].get<std::string>();
        }
        if (window.contains("width") && window["width"].is_number() && window["width"].get<int>() > 0)
        {
            out.width = window["width"].get<int>();
        }
        if (window.contains("height") && window["height"].is_number() && window["height"].get<int>() > 0)
        {
            out.height = window["height"].get<int>();
        }
        if (window.contains("fullscreen") && window["fullscreen"].is_boolean())
        {
            out.fullscreen = window["fullscreen"].get<bool>();
        }
    }
    catch (const std::exception&)
    {
    }
    return out;
}

// engine.json of a package is what whoever plays may change: the renderer, the window's size
// and whether it fills the screen, starting from what the project says. The window's title
// is not in it (it is the game's), and the debug switch only in a development package.
bool writePlayerSettings(
    const std::filesystem::path& outDir,
    const std::string& renderer,
    const ProjectWindow& window,
    bool dev,
    std::string& error)
{
    nlohmann::ordered_json json;
    json["renderer"] = renderer;
    if (dev)
    {
        json["debugGBuffer"] = false;
    }
    json["window"] = nlohmann::ordered_json::object();
    json["window"]["width"] = window.width;
    json["window"]["height"] = window.height;
    json["window"]["fullscreen"] = window.fullscreen;
    std::ofstream file(outDir / "engine.json", std::ios::binary);
    if (file)
    {
        file << json.dump(2) << '\n';
    }
    if (!file)
    {
        error = "Could not write engine.json";
        return false;
    }
    return true;
}

// build.packPerScene of the project: false when it is missing.
bool readPackPerScene(const std::filesystem::path& projectRoot)
{
    std::ifstream file(projectRoot / "project.json");
    if (!file)
    {
        return false;
    }
    try
    {
        nlohmann::json json;
        file >> json;
        return json.is_object() && json.contains("build") && json["build"].is_object() &&
               json["build"].value("packPerScene", false);
    }
    catch (const std::exception&)
    {
        return false;
    }
}

// Build/left-out-files.txt: what the last optimized package left out because nothing names
// it, largest first, and how to keep a file. With nothing to list, an older file is removed.
void writeLeftOutFiles(const std::filesystem::path& projectRoot, const mh::files::PackFolderResult& packed)
{
    std::error_code ec;
    const std::filesystem::path file = projectRoot / kProjectBuildFolder / "left-out-files.txt";
    std::filesystem::remove(projectRoot / kProjectBuildFolder / "unnamed-files.txt", ec);
    if (packed.leftOut.empty())
    {
        std::filesystem::remove(file, ec);
        return;
    }
    std::vector<std::pair<std::string, std::uint64_t>> sorted = packed.leftOut;
    std::sort(sorted.begin(), sorted.end(), [](const auto& a, const auto& b) {
        return a.second != b.second ? a.second > b.second : a.first < b.first;
    });
    std::filesystem::create_directories(file.parent_path(), ec);
    std::ofstream out(file, std::ios::binary);
    if (!out)
    {
        return;
    }
    char line[64];
    std::snprintf(line, sizeof(line), "%.1f MB", static_cast<double>(packed.leftOutBytes) / (1024.0 * 1024.0));
    out << "The last optimized package left out " << sorted.size() << " files (" << line
        << ") that nothing names.\r\n\r\n"
        << "A file goes into the package when one of these names it, by its path or by the id of a library asset:\r\n"
        << "  - a scene of the project's list (Project Settings > General), directly or through a prefab, a UI\r\n"
        << "    document, a puppet or a font the scene names;\r\n"
        << "  - project.json outside its asset library (the splash, an icon);\r\n"
        << "  - a string in the sources of Behaviours/ (\"Content/rock.mhmesh\", or an asset id).\r\n"
        << "A string of the sources that is the start of a path with a folder in it (\"audio/sfx/\", for a name the\r\n"
        << "code finishes at run time) names every file that starts with it. A name built with no such start\r\n"
        << "(\"enemy_\" + number, or a folder read from a data file) is not seen. To keep one, add it to\r\n"
        << "\"build\": { \"keep\": [...] } in project.json: a path, or a folder ending in / (\"Content/enemies/\").\r\n"
        << "The development package leaves nothing out.\r\n\r\n";
    for (const auto& entry : sorted)
    {
        std::snprintf(line, sizeof(line), "%10.1f KB  ", static_cast<double>(entry.second) / 1024.0);
        out << line << entry.first << "\r\n";
    }
}

// Every string literal in the sources of the project's Behaviours/ (its build folder apart):
// what the game's code may name, a file by its path or a library asset by its id.
std::vector<std::string> behaviourStrings(const std::filesystem::path& projectRoot)
{
    std::vector<std::string> out;
    std::error_code ec;
    const std::filesystem::path folder = projectRoot / kProjectBehavioursFolder;
    std::filesystem::recursive_directory_iterator it(
        folder, std::filesystem::directory_options::skip_permission_denied, ec);
    const std::filesystem::recursive_directory_iterator end;
    for (; !ec && it != end; it.increment(ec))
    {
        std::error_code entryEc;
        if (it->is_directory(entryEc) && lowerUtf8(it->path().filename()) == "build")
        {
            it.disable_recursion_pending();
            continue;
        }
        const std::string extension = lowerUtf8(it->path().extension());
        if (!it->is_regular_file(entryEc) || (extension != ".cpp" && extension != ".h" && extension != ".hpp"))
        {
            continue;
        }
        std::ifstream file(it->path(), std::ios::binary);
        const std::string text((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
        std::size_t at = 0;
        while ((at = text.find('"', at)) != std::string::npos)
        {
            std::string literal;
            std::size_t i = at + 1;
            for (; i < text.size() && text[i] != '"' && text[i] != '\n'; ++i)
            {
                if (text[i] == '\\' && i + 1 < text.size())
                {
                    // An escaped character stands for itself: a path written with two
                    // backslashes names the file with one.
                    ++i;
                }
                literal.push_back(text[i]);
            }
            if (i < text.size() && text[i] == '"' && !literal.empty() && literal.size() <= 512)
            {
                out.push_back(literal);
            }
            at = i + 1;
        }
    }
    return out;
}

// build.keep of the project: files an optimized package carries whatever names them.
std::vector<std::string> readBuildKeep(const std::filesystem::path& projectRoot)
{
    std::vector<std::string> out;
    std::ifstream file(projectRoot / "project.json");
    if (!file)
    {
        return out;
    }
    try
    {
        nlohmann::json json;
        file >> json;
        if (json.is_object() && json.contains("build") && json["build"].is_object() && json["build"].contains("keep") &&
            json["build"]["keep"].is_array())
        {
            for (const auto& entry : json["build"]["keep"])
            {
                if (entry.is_string())
                {
                    out.push_back(entry.get<std::string>());
                }
            }
        }
    }
    catch (const std::exception&)
    {
    }
    return out;
}

// Deletes Build/Windows so the new package can replace it. Build/Web and every
// other child of Build stay. A running exe in that folder fails the replace.
bool replaceWindowsPackage(const std::filesystem::path& outDir, const std::string& exeName, std::string& error)
{
    std::error_code ec;
    if (!std::filesystem::exists(outDir, ec))
    {
        return true;
    }
    std::filesystem::remove_all(outDir, ec);
    if (ec)
    {
        error = "Could not replace " + mh::pathToUtf8(outDir) + ". Close " + exeName + " if it is running.";
        return false;
    }
    return true;
}

// A packaged DLL is replaced only when the source is newer than that copy and
// not newer than the packaged exe already written. A DLL past that exe stays
// out: the exe is not replaced, and a newer engine DLL breaks the heap.
// GameBehaviours.dll is copied from the game project and is not taken from here.
// DLLs that are not already in the package (assimp) stay out.
bool behaviourDllName(const std::string& name)
{
#if defined(__APPLE__)
    return name == "libgamebehaviours.dylib" || name == "libgamebehavioursd.dylib";
#elif defined(__linux__)
    return name == "libgamebehaviours.so" || name == "libgamebehavioursd.so";
#else
    return name == "gamebehaviours.dll" || name == "gamebehavioursd.dll";
#endif
}

bool overlayNewerDlls(
    const std::filesystem::path& sourceDir,
    const std::filesystem::path& outDir,
    const std::string& exeName,
    bool allowDebugDll,
    std::string& error)
{
    std::error_code ec;
    if (!std::filesystem::is_directory(sourceDir, ec))
    {
        return true;
    }
    const std::filesystem::path gameExe = outDir / exeName;
    std::error_code exeEc;
    const bool haveExe = std::filesystem::is_regular_file(gameExe, exeEc);
    const auto exeTime = haveExe ? std::filesystem::last_write_time(gameExe, exeEc) : std::filesystem::file_time_type{};
    const bool exeTimeOk = haveExe && !exeEc;
    std::filesystem::directory_iterator it(sourceDir, ec);
    if (ec)
    {
        return true;
    }
    const std::filesystem::directory_iterator end;
    for (; !ec && it != end; it.increment(ec))
    {
        std::error_code entryEc;
        if (!it->is_regular_file(entryEc) || entryEc)
        {
            continue;
        }
        const std::string name = lowerUtf8(it->path().filename());
        if (!runtimeLibraryName(name) || behaviourDllName(name))
        {
            continue;
        }
        if (!allowDebugDll && debugRuntimeDll(name))
        {
            continue;
        }
        const std::filesystem::path dest = outDir / it->path().filename();
        if (!std::filesystem::is_regular_file(dest, entryEc))
        {
            continue;
        }
        const auto sourceTime = std::filesystem::last_write_time(it->path(), entryEc);
        if (entryEc)
        {
            continue;
        }
        const auto destTime = std::filesystem::last_write_time(dest, entryEc);
        if (entryEc || sourceTime <= destTime)
        {
            continue;
        }
        const bool pastExe = !exeTimeOk || sourceTime > exeTime;
        if (pastExe)
        {
            if (exeTimeOk)
            {
                mh::logInfo(
                    "Build Game: kept %s; %s is newer than %s",
                    mh::pathToUtf8(dest.filename()).c_str(),
                    mh::pathToUtf8(it->path()).c_str(),
                    exeName.c_str());
            }
            else
            {
                mh::logInfo(
                    "Build Game: kept %s; %s time was not read",
                    mh::pathToUtf8(dest.filename()).c_str(),
                    exeName.c_str());
            }
            continue;
        }
        std::filesystem::copy_file(
            it->path(), dest, std::filesystem::copy_options::overwrite_existing, entryEc);
        if (entryEc)
        {
            error = "Could not copy " + mh::pathToUtf8(it->path().filename());
            return false;
        }
    }
    return true;
}

#if defined(__APPLE__)
std::string xmlText(const std::string& text)
{
    std::string out;
    for (const char c : text)
    {
        switch (c)
        {
        case '&': out += "&amp;"; break;
        case '<': out += "&lt;"; break;
        case '>': out += "&gt;"; break;
        default: out += c; break;
        }
    }
    return out;
}

// Runs a system tool and waits for it. False when it could not start or did not end with 0.
bool runTool(const std::vector<std::string>& arguments)
{
    const pid_t child = fork();
    if (child < 0)
    {
        return false;
    }
    if (child == 0)
    {
        const int nul = open("/dev/null", O_RDWR);
        if (nul >= 0)
        {
            dup2(nul, STDOUT_FILENO);
            dup2(nul, STDERR_FILENO);
        }
        std::vector<char*> argv;
        for (const std::string& argument : arguments)
        {
            argv.push_back(const_cast<char*>(argument.c_str()));
        }
        argv.push_back(nullptr);
        execvp(argv[0], argv.data());
        _exit(127);
    }
    int status = 0;
    waitpid(child, &status, 0);
    return WIFEXITED(status) && WEXITSTATUS(status) == 0;
}

// The application's icon from the project's PNG, with the system's own tools (sips, iconutil).
// False leaves the application with the system's plain icon.
bool writeMacIcon(const std::filesystem::path& png, const std::filesystem::path& icns)
{
    std::error_code ec;
    const std::filesystem::path set = std::filesystem::temp_directory_path(ec) / "mh-game-icon.iconset";
    std::filesystem::remove_all(set, ec);
    std::filesystem::create_directories(set, ec);
    if (ec)
    {
        return false;
    }
    const int sizes[] = {16, 32, 128, 256, 512};
    bool ok = true;
    for (const int size : sizes)
    {
        const std::string one = std::to_string(size);
        const std::string two = std::to_string(size * 2);
        ok = ok && runTool({"sips", "-z", one, one, png.string(), "--out",
                 (set / ("icon_" + one + "x" + one + ".png")).string()});
        ok = ok && runTool({"sips", "-z", two, two, png.string(), "--out",
                 (set / ("icon_" + one + "x" + one + "@2x.png")).string()});
    }
    ok = ok && runTool({"iconutil", "-c", "icns", set.string(), "-o", icns.string()});
    std::filesystem::remove_all(set, ec);
    return ok;
}

// What makes the folder an application: Contents/Info.plist, the icon, and the file that tells
// the Vulkan loader where MoltenVK is (the loader looks in the application's Resources).
bool writeMacBundle(
    const std::filesystem::path& appDir,
    const std::string& exeName,
    const std::string& stem,
    const std::string& title,
    const std::string& version,
    const std::filesystem::path& iconPng,
    std::string& error)
{
    std::error_code ec;
    const std::filesystem::path contents = appDir / "Contents";
    const std::filesystem::path resources = contents / "Resources";
    std::filesystem::create_directories(resources / "vulkan" / "icd.d", ec);
    if (ec)
    {
        error = "Could not create " + mh::pathToUtf8(resources);
        return false;
    }
    {
        std::ofstream icd(resources / "vulkan" / "icd.d" / "MoltenVK_icd.json", std::ios::binary);
        icd << "{\n"
               "    \"file_format_version\": \"1.0.0\",\n"
               "    \"ICD\": {\n"
               "        \"library_path\": \"../../../MacOS/" << kMoltenVkLibrary << "\",\n"
               "        \"api_version\": \"1.2.0\",\n"
               "        \"is_portability_driver\": true\n"
               "    }\n"
               "}\n";
        if (!icd)
        {
            error = "Could not write MoltenVK_icd.json";
            return false;
        }
    }
    bool hasIcon = false;
    if (!iconPng.empty())
    {
        hasIcon = writeMacIcon(iconPng, resources / "AppIcon.icns");
        if (!hasIcon)
        {
            mh::logWarn("Build Game: the icon could not be made from %s; the application keeps the plain icon",
                mh::pathToUtf8(iconPng.filename()).c_str());
        }
    }
    // The identifier the system knows the application by: letters, digits and hyphens.
    std::string identifier;
    for (const char c : stem)
    {
        const bool plain = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9');
        identifier += plain ? c : '-';
    }
    const std::string shown = title.empty() ? stem : title;
    const std::string number = version.empty() ? std::string("1.0") : version;
    std::ofstream plist(contents / "Info.plist", std::ios::binary);
    plist << "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
             "<!DOCTYPE plist PUBLIC \"-//Apple//DTD PLIST 1.0//EN\" "
             "\"http://www.apple.com/DTDs/PropertyList-1.0.dtd\">\n"
             "<plist version=\"1.0\">\n<dict>\n"
             "    <key>CFBundleExecutable</key><string>" << xmlText(exeName) << "</string>\n"
             "    <key>CFBundleIdentifier</key><string>games.mostlyharmless." << identifier << "</string>\n"
             "    <key>CFBundleName</key><string>" << xmlText(shown) << "</string>\n"
             "    <key>CFBundleDisplayName</key><string>" << xmlText(shown) << "</string>\n"
             "    <key>CFBundlePackageType</key><string>APPL</string>\n"
             "    <key>CFBundleInfoDictionaryVersion</key><string>6.0</string>\n"
             "    <key>CFBundleShortVersionString</key><string>" << xmlText(number) << "</string>\n"
             "    <key>CFBundleVersion</key><string>" << xmlText(number) << "</string>\n"
             "    <key>LSMinimumSystemVersion</key><string>11.0</string>\n"
             "    <key>LSApplicationCategoryType</key><string>public.app-category.games</string>\n"
             "    <key>NSHighResolutionCapable</key><true/>\n";
    if (hasIcon)
    {
        plist << "    <key>CFBundleIconFile</key><string>AppIcon</string>\n";
    }
    plist << "</dict>\n</plist>\n";
    if (!plist)
    {
        error = "Could not write Info.plist";
        return false;
    }
    return true;
}
#endif

// Defined with the web build's helpers, which it shares.
bool buildStandaloneGame(
    const std::filesystem::path& projectRoot,
    const std::filesystem::path& editorExecutableDir,
    const std::string& title,
    std::filesystem::path& exeOut,
    std::string& error);
// Makes an executable a Windows application in place of a console one. False when it is not
// an executable this can read.
bool markWindowsApplication(const std::filesystem::path& exe);

#if defined(_WIN32)
// One square picture of the icon, `size` pixels a side, from the project's PNG: every
// pixel is the average of the source pixels it covers, weighted by their alpha. A PNG that
// is not square is centred, with nothing drawn beside it.
std::vector<std::uint8_t> iconPicture(const mh::Image& source, int size)
{
    std::vector<std::uint8_t> out(static_cast<std::size_t>(size) * size * 4u, 0);
    const int longest = std::max(source.width, source.height);
    const double scale = static_cast<double>(longest) / size; // source pixels per icon pixel
    const double offsetX = (longest - source.width) * 0.5;
    const double offsetY = (longest - source.height) * 0.5;
    for (int y = 0; y < size; ++y)
    {
        for (int x = 0; x < size; ++x)
        {
            const double x0 = x * scale - offsetX;
            const double x1 = (x + 1) * scale - offsetX;
            const double y0 = y * scale - offsetY;
            const double y1 = (y + 1) * scale - offsetY;
            double sum[4] = {0.0, 0.0, 0.0, 0.0};
            double area = 0.0;
            if (scale <= 1.0)
            {
                // Enlarging: the nearest source pixel.
                const int sx = static_cast<int>(std::floor((x0 + x1) * 0.5));
                const int sy = static_cast<int>(std::floor((y0 + y1) * 0.5));
                if (sx >= 0 && sy >= 0 && sx < source.width && sy < source.height)
                {
                    const std::uint8_t* p =
                        source.pixels.data() + (static_cast<std::size_t>(sy) * source.width + sx) * 4u;
                    sum[0] = p[0] * (p[3] / 255.0);
                    sum[1] = p[1] * (p[3] / 255.0);
                    sum[2] = p[2] * (p[3] / 255.0);
                    sum[3] = p[3];
                }
                area = 1.0;
            }
            else
            {
                for (int sy = static_cast<int>(std::floor(y0)); sy < static_cast<int>(std::ceil(y1)); ++sy)
                {
                    const double coverY = std::min<double>(y1, sy + 1) - std::max<double>(y0, sy);
                    for (int sx = static_cast<int>(std::floor(x0)); sx < static_cast<int>(std::ceil(x1)); ++sx)
                    {
                        const double cover = coverY * (std::min<double>(x1, sx + 1) - std::max<double>(x0, sx));
                        if (cover <= 0.0)
                        {
                            continue;
                        }
                        area += cover;
                        if (sx < 0 || sy < 0 || sx >= source.width || sy >= source.height)
                        {
                            continue;
                        }
                        const std::uint8_t* p =
                            source.pixels.data() + (static_cast<std::size_t>(sy) * source.width + sx) * 4u;
                        const double alpha = p[3] / 255.0;
                        sum[0] += p[0] * alpha * cover;
                        sum[1] += p[1] * alpha * cover;
                        sum[2] += p[2] * alpha * cover;
                        sum[3] += p[3] * cover;
                    }
                }
            }
            if (area <= 0.0 || sum[3] <= 0.0)
            {
                continue;
            }
            const double alpha = sum[3] / area; // 0..255
            std::uint8_t* d = out.data() + (static_cast<std::size_t>(y) * size + x) * 4u;
            for (int c = 0; c < 3; ++c)
            {
                // sum holds colour times alpha: divided by the alpha it gives the colour back.
                const double colour = sum[c] / (sum[3] / 255.0);
                d[c] = static_cast<std::uint8_t>(std::clamp(colour + 0.5, 0.0, 255.0));
            }
            d[3] = static_cast<std::uint8_t>(std::clamp(alpha + 0.5, 0.0, 255.0));
        }
    }
    return out;
}

// One picture as an executable keeps it (an RT_ICON resource): a bitmap header whose height
// counts the picture and its mask, the pixels bottom row first as B, G, R, A, and a mask of
// one bit a pixel, left empty because the alpha says what shows.
std::vector<std::uint8_t> iconResource(const std::vector<std::uint8_t>& rgba, int size)
{
    const std::size_t maskRow = static_cast<std::size_t>((size + 31) / 32) * 4u;
    std::vector<std::uint8_t> out(sizeof(BITMAPINFOHEADER) + static_cast<std::size_t>(size) * size * 4u + maskRow * size, 0);
    BITMAPINFOHEADER header{};
    header.biSize = sizeof(BITMAPINFOHEADER);
    header.biWidth = size;
    header.biHeight = size * 2;
    header.biPlanes = 1;
    header.biBitCount = 32;
    header.biCompression = BI_RGB;
    header.biSizeImage = static_cast<DWORD>(static_cast<std::size_t>(size) * size * 4u);
    std::memcpy(out.data(), &header, sizeof(header));
    std::uint8_t* dest = out.data() + sizeof(header);
    for (int y = 0; y < size; ++y)
    {
        const std::uint8_t* row = rgba.data() + static_cast<std::size_t>(size - 1 - y) * size * 4u;
        for (int x = 0; x < size; ++x)
        {
            dest[0] = row[x * 4 + 2];
            dest[1] = row[x * 4 + 1];
            dest[2] = row[x * 4 + 0];
            dest[3] = row[x * 4 + 3];
            dest += 4;
        }
    }
    return out;
}

#pragma pack(push, 2)
struct IconGroupEntry
{
    BYTE width;
    BYTE height;
    BYTE colours;
    BYTE reserved;
    WORD planes;
    WORD bits;
    DWORD bytes;
    WORD id;
};
struct IconGroupHeader
{
    WORD reserved;
    WORD type;
    WORD count;
};
#pragma pack(pop)

// RT_ICON and RT_GROUP_ICON, for the wide-character calls.
const wchar_t* const kIconPictureType = MAKEINTRESOURCEW(3);
const wchar_t* const kIconGroupType = MAKEINTRESOURCEW(14);

struct ResourceName
{
    bool isNumber = true;
    WORD number = 0;
    std::wstring text;
    const wchar_t* get() const { return isNumber ? MAKEINTRESOURCEW(number) : text.c_str(); }
};

BOOL CALLBACK collectResourceName(HMODULE, LPCWSTR, LPWSTR name, LONG_PTR user)
{
    auto* names = reinterpret_cast<std::vector<ResourceName>*>(user);
    ResourceName one;
    if (IS_INTRESOURCE(name))
    {
        one.number = static_cast<WORD>(reinterpret_cast<ULONG_PTR>(name));
    }
    else
    {
        one.isNumber = false;
        one.text = name;
    }
    names->push_back(std::move(one));
    return TRUE;
}

BOOL CALLBACK collectResourceLanguage(HMODULE, LPCWSTR, LPCWSTR, WORD language, LONG_PTR user)
{
    reinterpret_cast<std::vector<WORD>*>(user)->push_back(language);
    return TRUE;
}

// Puts the project's icon in the executable, in place of the engine's: the file's icon in the
// file browser and on the taskbar. The executable's first icon group is replaced (the one the
// system shows), with pictures of the usual sizes made from the PNG. False with a reason
// leaves the executable as it was.
bool writeWindowsExeIcon(const std::filesystem::path& exe, const std::filesystem::path& png, std::string& error)
{
    mh::Image image;
    if (!mh::loadImage(png, image, mh::ColorSpace::sRGB) || image.empty() ||
        image.pixels.size() < static_cast<std::size_t>(image.width) * image.height * 4u)
    {
        error = "could not read the PNG";
        return false;
    }

    // What the executable has now: the group to replace, its language and its pictures.
    ResourceName group;
    group.number = 1;
    WORD groupLanguage = MAKELANGID(LANG_ENGLISH, SUBLANG_ENGLISH_US);
    std::vector<std::pair<WORD, WORD>> oldPictures; // id, language
    // Other groups' pictures keep their numbers: the new ones take numbers above every one.
    WORD nextId = 1;
    if (HMODULE module = LoadLibraryExW(exe.wstring().c_str(), nullptr, LOAD_LIBRARY_AS_DATAFILE | LOAD_LIBRARY_AS_IMAGE_RESOURCE))
    {
        std::vector<ResourceName> every;
        EnumResourceNamesW(module, kIconPictureType,collectResourceName, reinterpret_cast<LONG_PTR>(&every));
        for (const ResourceName& one : every)
        {
            if (one.isNumber && one.number >= nextId)
            {
                nextId = static_cast<WORD>(one.number + 1);
            }
        }
        std::vector<ResourceName> groups;
        EnumResourceNamesW(module, kIconGroupType,collectResourceName, reinterpret_cast<LONG_PTR>(&groups));
        if (!groups.empty())
        {
            group = groups.front();
            std::vector<WORD> languages;
            EnumResourceLanguagesW(module, kIconGroupType,group.get(), collectResourceLanguage, reinterpret_cast<LONG_PTR>(&languages));
            if (!languages.empty())
            {
                groupLanguage = languages.front();
            }
            if (HRSRC found = FindResourceExW(module, kIconGroupType,group.get(), groupLanguage))
            {
                const DWORD bytes = SizeofResource(module, found);
                HGLOBAL loaded = LoadResource(module, found);
                const auto* data = loaded ? static_cast<const std::uint8_t*>(LockResource(loaded)) : nullptr;
                if (data && bytes >= sizeof(IconGroupHeader))
                {
                    IconGroupHeader header{};
                    std::memcpy(&header, data, sizeof(header));
                    for (WORD i = 0; i < header.count; ++i)
                    {
                        const std::size_t at = sizeof(IconGroupHeader) + static_cast<std::size_t>(i) * sizeof(IconGroupEntry);
                        if (at + sizeof(IconGroupEntry) > bytes)
                        {
                            break;
                        }
                        IconGroupEntry entry{};
                        std::memcpy(&entry, data + at, sizeof(entry));
                        std::vector<WORD> pictureLanguages;
                        EnumResourceLanguagesW(
                            module, kIconPictureType,MAKEINTRESOURCEW(entry.id), collectResourceLanguage,
                            reinterpret_cast<LONG_PTR>(&pictureLanguages));
                        for (WORD language : pictureLanguages)
                        {
                            oldPictures.emplace_back(entry.id, language);
                        }
                    }
                }
            }
        }
        FreeLibrary(module);
    }
    else
    {
        error = "could not open the executable";
        return false;
    }

    const int sizes[] = {16, 24, 32, 48, 64, 128, 256};
    const int count = static_cast<int>(sizeof(sizes) / sizeof(sizes[0]));
    std::vector<std::vector<std::uint8_t>> pictures;
    std::vector<std::uint8_t> directory(sizeof(IconGroupHeader) + sizeof(IconGroupEntry) * count, 0);
    IconGroupHeader header{0, 1, static_cast<WORD>(count)};
    std::memcpy(directory.data(), &header, sizeof(header));
    for (int i = 0; i < count; ++i)
    {
        pictures.push_back(iconResource(iconPicture(image, sizes[i]), sizes[i]));
        IconGroupEntry entry{};
        entry.width = static_cast<BYTE>(sizes[i] >= 256 ? 0 : sizes[i]); // 0 stands for 256
        entry.height = entry.width;
        entry.planes = 1;
        entry.bits = 32;
        entry.bytes = static_cast<DWORD>(pictures.back().size());
        entry.id = static_cast<WORD>(nextId + i);
        std::memcpy(directory.data() + sizeof(IconGroupHeader) + sizeof(IconGroupEntry) * i, &entry, sizeof(entry));
    }

    HANDLE update = BeginUpdateResourceW(exe.wstring().c_str(), FALSE);
    if (update == nullptr)
    {
        error = "could not open the executable's resources";
        return false;
    }
    bool ok = true;
    for (const auto& [id, language] : oldPictures)
    {
        ok = ok && UpdateResourceW(update, kIconPictureType,MAKEINTRESOURCEW(id), language, nullptr, 0);
    }
    for (int i = 0; ok && i < count; ++i)
    {
        ok = UpdateResourceW(
            update, kIconPictureType,MAKEINTRESOURCEW(nextId + i), groupLanguage, pictures[static_cast<std::size_t>(i)].data(),
            static_cast<DWORD>(pictures[static_cast<std::size_t>(i)].size()));
    }
    ok = ok && UpdateResourceW(
                   update, kIconGroupType,group.get(), groupLanguage, directory.data(), static_cast<DWORD>(directory.size()));
    if (!ok)
    {
        EndUpdateResourceW(update, TRUE); // discard
        error = "could not write the icon into the executable";
        return false;
    }
    if (!EndUpdateResourceW(update, FALSE))
    {
        error = "could not save the executable";
        return false;
    }
    // The file browser keeps the icon it drew for this path before: tell it the file changed.
    SHChangeNotify(SHCNE_UPDATEITEM, SHCNF_PATHW | SHCNF_FLUSHNOWAIT, exe.wstring().c_str(), nullptr);
    return true;
}
#endif

} // namespace

bool packageGame(
    const std::filesystem::path& projectRoot,
    const std::filesystem::path& editorExecutableDir,
    std::filesystem::path& gameExeOut,
    std::string& error,
    PackageProgressFn progress,
    void* progressUser,
    const char* runtimeConfig)
{
    gameExeOut.clear();
    error.clear();
    PackageNote note{progress, progressUser};

    std::error_code ec;
    std::filesystem::path root = projectRoot;
    if (!mh::isProjectDirectory(root) && mh::isProjectDirectory(root / "Content"))
    {
        root = root / "Content";
    }
    if (!mh::isProjectDirectory(root) || !std::filesystem::is_regular_file(root / "scene.json", ec))
    {
        error = "Build Game needs a project folder with project.json and scene.json";
        return false;
    }

    // bin/Editor/<Config> and bin/Game/<Config> are siblings under bin/.
    // An optimized package names Release explicitly so the Debug editor stays put.
    const bool explicitConfig = runtimeConfig != nullptr && runtimeConfig[0] != '\0';
    const std::filesystem::path configName =
        explicitConfig ? std::filesystem::path(runtimeConfig) : editorExecutableDir.filename();
    const bool devPackage = lowerUtf8(configName) == "debug";
    const std::filesystem::path binDir = editorExecutableDir.parent_path().parent_path();
    const std::filesystem::path gameDir = binDir / "Game" / configName;
    PackageInputs inputs;
    if (!preparePackageInputs(root, gameDir, devPackage, inputs, error))
    {
        return false;
    }
    const std::filesystem::path behaviourBin = root / "Behaviours" / "build" / "bin" / configName;
    const std::filesystem::path behaviourDll = behaviourBin / kBehaviourLibrary;
    if (!std::filesystem::is_regular_file(behaviourDll, ec))
    {
        error = std::string(kBehaviourLibrary) + " was not found in " + mh::pathToUtf8(behaviourBin)
            + ". Compile the project's behaviour solution first.";
        return false;
    }

    const std::string exeName = packagedGameExeName(root);
#if defined(__APPLE__)
    // The package is Build/Mac/<name>.app, and what the other systems put in the package's
    // folder goes in its Contents/MacOS, beside the program.
    const std::filesystem::path packageDir = root / kProjectBuildFolder / kPackageFolder;
    const std::string appStem = exeName.substr(0, exeName.size() - std::strlen(kExeSuffix));
    const std::filesystem::path appDir = packageDir / (appStem + ".app");
    const std::filesystem::path outDir = appDir / "Contents" / "MacOS";
    note.note(0.02f, kPackageLabel);
    if (!replaceWindowsPackage(packageDir, exeName, error))
    {
        return false;
    }
#else
    const std::filesystem::path outDir = root / kProjectBuildFolder / kPackageFolder;
    note.note(0.02f, kPackageLabel);
    if (!replaceWindowsPackage(outDir, exeName, error))
    {
        return false;
    }
#endif

    // graphics.textureCompression "bc7": make sure every material texture has its compressed
    // copy before the project is copied. Copies that are current are left alone. A texture
    // that fails keeps loading as an image, so it does not stop the package.
    if (projectWantsTextureCompression(root))
    {
        note.note(0.02f, "Compressing textures");
        TextureCompressReport textures;
        // The texture pass takes the first tenth of the package bar, and names each file.
        compressProjectTextures(
            root,
            textures,
            [](void* user, float fraction, const char* label) {
                static_cast<PackageNote*>(user)->note(0.02f + 0.10f * fraction, label);
            },
            &note);
    }

    // Skip Build while copying so the new folder is not copied into itself.
    note.note(0.12f, "Copying the project");
    if (!copyTree(root, outDir, true, error, &note, 0.12f, 0.72f, "Copying the project", true))
    {
        return false;
    }
    if (std::filesystem::exists(outDir / kProjectSourceFolder, ec))
    {
        error = "Build copied Source/; that folder must stay out of the package";
        return false;
    }
    if (std::filesystem::exists(outDir / kProjectBehavioursFolder, ec))
    {
        error = "Build copied Behaviours/; that folder must stay out of the package";
        return false;
    }
    if (!std::filesystem::is_regular_file(outDir / "scene.json", ec))
    {
        error = "Build did not copy scene.json";
        return false;
    }
    // What this platform has of its own for the textures of materials (graphics.platforms,
    // graphics.maxTextureSize), in the copy: the project keeps its textures as they are. A
    // texture that fails stays as it was copied, so it does not stop the package.
    if (!packageTextureSettings(root, mh::graphicsPlatform()).asProject())
    {
        note.note(0.72f, "Preparing the textures");
        PackageTextureReport textures;
        applyPackageTextures(
            root,
            outDir,
            mh::graphicsPlatform(),
            behaviourStrings(root),
            textures,
            [](void* user, float fraction, const char* label) {
                static_cast<PackageNote*>(user)->note(0.72f + 0.03f * fraction, label);
            },
            &note);
    }
    note.note(0.75f, "Copying the game");
    if (!copyRuntime(gameDir, outDir, exeName, inputs, error, &note))
    {
        return false;
    }
    if (!inputs.icon.empty())
    {
        const std::filesystem::path iconSource = root / mh::pathFromUtf8(inputs.icon);
        const std::filesystem::path iconDest = outDir / mh::pathFromUtf8(inputs.icon);
        std::error_code iconEc;
        if (!std::filesystem::is_regular_file(iconSource, iconEc) || iconEc)
        {
            error = "Icon file was not found: " + inputs.icon;
            return false;
        }
        if (!copyRequiredFile(iconSource, iconDest, error))
        {
            return false;
        }
    }
    // An optimized package is one executable: the behaviours are compiled into it and no
    // GameBehaviours.dll is copied. When that executable cannot be built the package keeps the
    // player and the DLL, which work the same, and the log says why.
    bool behavioursInExe = false;
    if (!devPackage)
    {
        note.note(0.80f, "Compiling the game as one executable");
        std::filesystem::path standaloneExe;
        std::string standaloneError;
        const std::string gameTitle = readProjectWindow(root).title;
        if (buildStandaloneGame(root, editorExecutableDir, gameTitle, standaloneExe, standaloneError))
        {
            std::filesystem::copy_file(
                standaloneExe, outDir / exeName, std::filesystem::copy_options::overwrite_existing, ec);
            behavioursInExe = !ec;
            if (ec)
            {
                mh::logError("Build Game: could not copy the one-executable game; packaging GameBehaviours.dll");
                // The player copied before may be half overwritten: put it back.
                if (!copyRequiredFile(gameDir / kPlayerFile, outDir / exeName, error))
                {
                    return false;
                }
            }
        }
        else
        {
            mh::logError(
                "Build Game: the one-executable game was not built (%s); packaging GameBehaviours.dll",
                standaloneError.c_str());
        }
        // An optimized package is a Windows application: starting it opens no terminal. The
        // development package keeps its console, where the log is read while the game runs.
#if defined(_WIN32)
        if (!markWindowsApplication(outDir / exeName))
        {
            mh::logError("Build Game: could not mark %s as a Windows application; it will open a terminal", exeName.c_str());
        }
#endif
    }
#if defined(_WIN32)
    // The executable's own icon: what the file shows in the file browser and on the taskbar.
    // The window's is read from the PNG when the game starts.
    if (!inputs.icon.empty())
    {
        std::string iconError;
        if (!writeWindowsExeIcon(outDir / exeName, root / mh::pathFromUtf8(inputs.icon), iconError))
        {
            mh::logError(
                "Build Game: %s keeps the engine's icon (%s: %s)", exeName.c_str(), inputs.icon.c_str(), iconError.c_str());
        }
    }
#endif
    if (!behavioursInExe)
    {
        std::filesystem::copy_file(
            behaviourDll,
            outDir / behaviourDll.filename(),
            std::filesystem::copy_options::overwrite_existing,
            ec);
        if (ec)
        {
            error = std::string("Could not copy ") + kBehaviourLibrary;
            return false;
        }
    }

    std::error_code pauseEc;
    if (!std::filesystem::is_regular_file(outDir / "ui" / "pause.json", pauseEc))
    {
        std::filesystem::path engineContent;
        std::filesystem::path dir = editorExecutableDir;
        for (int i = 0; i < 8 && !dir.empty(); ++i)
        {
            if (std::filesystem::is_regular_file(dir / "Content" / "ui" / "pause.json", pauseEc))
            {
                engineContent = dir / "Content";
                break;
            }
            const std::filesystem::path parent = dir.parent_path();
            if (parent == dir)
            {
                break;
            }
            dir = parent;
        }
        if (!engineContent.empty() && !copyBuiltinPauseUi(engineContent, outDir, error) && !error.empty())
        {
            return false;
        }
    }
    if (!ensurePausePrefabAsset(outDir, error))
    {
        return false;
    }
    note.note(0.92f, "Finishing the package");
    if (!ensureInputAsset(outDir, error))
    {
        return false;
    }
    // bin/<Config> is where MostlyHarmless is linked. GameBehaviours.dll already
    // came from the project and is skipped here. The editor folder is Debug.
    // Overlaying it onto a Release package would replace the optimized DLL with
    // the one the editor is running. A DLL newer than the packaged exe is
    // left in place and named in the log.
    const std::filesystem::path engineBin = binDir / configName;
    if (!overlayNewerDlls(engineBin, outDir, exeName, devPackage, error))
    {
        return false;
    }
    // Dev may refresh an allowlisted DLL from the editor folder, when that editor is of the
    // package's configuration. The optimized editor makes a development package too, and its
    // own DLLs are Release ones: a Release MostlyHarmless.dll beside the Debug player asks
    // for an SDL2.dll the package does not carry. Prod stays on the Release player. A DLL
    // that was not copied above is not added here.
    const bool editorOfPackageConfig = lowerUtf8(editorExecutableDir.filename()) == lowerUtf8(configName);
    if (devPackage && editorOfPackageConfig && !overlayNewerDlls(editorExecutableDir, outDir, exeName, true, error))
    {
        return false;
    }
    if (!writeBuildManifest(outDir, devPackage, inputs.version, error))
    {
        return false;
    }
    if (!writePlayerSettings(outDir, inputs.renderer, readProjectWindow(root), devPackage, error))
    {
        return false;
    }

    // The optimized package carries its content in one pack, with its JSON in binary. The
    // development package keeps loose files: they can be read and changed in place.
    if (!devPackage)
    {
        note.note(0.96f, "Packing the content");
        mh::files::PackFolderOptions packOptions;
        packOptions.removePacked = true;
        packOptions.packPerScene = readPackPerScene(root);
        // An optimized package carries only what something names.
        packOptions.leaveOutUnnamed = true;
        packOptions.alsoNamed = behaviourStrings(root);
        packOptions.keep = readBuildKeep(root);
        // The notices stay beside the game, where a player can read them. The licenses
        // folder stays loose by its name.
        packOptions.keepLoose.push_back(kThirdPartyFile);
#if !defined(_WIN32)
        // The packer knows a program and its libraries by .exe and .dll. Here they are named.
        packOptions.keepLoose.push_back(exeName);
        packOptions.keepLoose.push_back(kEngineLibrary);
        packOptions.keepLoose.push_back(kOpenAlLibrary);
        packOptions.keepLoose.push_back(mh::pathToUtf8(inputs.sdlDll.filename()));
        packOptions.keepLoose.push_back(kBehaviourLibrary);
        packOptions.keepLoose.push_back("libMostlyHarmlessWebGpu.so");
#endif
#if defined(__APPLE__)
        packOptions.keepLoose.push_back("libMostlyHarmlessWebGpu.dylib");
        packOptions.keepLoose.push_back(kVulkanLoaderLibrary);
        packOptions.keepLoose.push_back(kMoltenVkLibrary);
#endif
        mh::files::PackFolderResult packed;
        if (!mh::files::packFolder(outDir, outDir / mh::files::kContentPackName, packOptions, packed))
        {
            error = "Could not pack the content: " + packed.error;
            return false;
        }
        writeLeftOutFiles(root, packed);
    }

#if defined(__APPLE__)
    note.note(0.98f, "Writing the application");
    if (!writeMacBundle(
            appDir,
            exeName,
            appStem,
            readProjectWindow(root).title,
            inputs.version,
            inputs.icon.empty() ? std::filesystem::path() : root / mh::pathFromUtf8(inputs.icon),
            error))
    {
        return false;
    }
#endif

    gameExeOut = outDir / exeName;
    if (!std::filesystem::is_regular_file(gameExeOut, ec))
    {
        error = "Build did not write " + exeName;
        gameExeOut.clear();
        return false;
    }
    return true;
}

void revealInFileExplorer(const std::filesystem::path& directory)
{
#ifdef _WIN32
    ShellExecuteW(nullptr, L"explore", directory.wstring().c_str(), nullptr, nullptr, SW_SHOWNORMAL);
#elif defined(__linux__) || defined(__APPLE__)
    // The desktop's own file browser. Not waited for: it outlives this call.
    const pid_t child = fork();
    if (child == 0)
    {
        const int nul = open("/dev/null", O_RDWR);
        if (nul >= 0)
        {
            dup2(nul, STDOUT_FILENO);
            dup2(nul, STDERR_FILENO);
        }
        // A second fork, so the browser is not this editor's child and leaves no zombie.
        if (fork() == 0)
        {
#if defined(__APPLE__)
            // A folder inside an application (its Contents/MacOS): Finder shows the application.
            std::filesystem::path shown = directory;
            for (std::filesystem::path up = directory; up.has_relative_path(); up = up.parent_path())
            {
                if (up.extension() == ".app")
                {
                    shown = up;
                    break;
                }
            }
            if (shown != directory)
            {
                execlp("open", "open", "-R", shown.c_str(), static_cast<char*>(nullptr));
            }
            execlp("open", "open", directory.c_str(), static_cast<char*>(nullptr));
#else
            execlp("xdg-open", "xdg-open", directory.c_str(), static_cast<char*>(nullptr));
#endif
        }
        _exit(0);
    }
    if (child > 0)
    {
        int status = 0;
        waitpid(child, &status, 0);
    }
#else
    (void)directory;
#endif
}

namespace
{

std::string cmakeQuote(const std::string& text)
{
    std::string out;
    out.reserve(text.size());
    for (char c : text)
    {
        if (c == '\\' || c == '"')
        {
            out.push_back('\\');
        }
        out.push_back(c);
    }
    return out;
}

std::string forwardPath(const std::filesystem::path& path)
{
    std::string text = mh::pathToUtf8(path);
    for (char& c : text)
    {
        if (c == '\\')
        {
            c = '/';
        }
    }
    return text;
}

std::string relativeForward(const std::filesystem::path& root, const std::filesystem::path& file)
{
    std::error_code ec;
    const std::filesystem::path relative = std::filesystem::relative(file, root, ec);
    if (ec)
    {
        return {};
    }
    return forwardPath(relative);
}

bool readWebPageFields(
    const std::filesystem::path& projectRoot,
    std::string& title,
    std::string& icon,
    std::string& version,
    int& width,
    int& height,
    std::string& error)
{
    title.clear();
    icon.clear();
    version.clear();
    width = 0;
    height = 0;
    std::ifstream file(projectRoot / "project.json");
    if (!file)
    {
        return true;
    }
    try
    {
        nlohmann::json json;
        file >> json;
        if (!json.is_object())
        {
            return true;
        }
        if (json.contains("graphics") && json["graphics"].is_object())
        {
            // As the web has it: a size of its own for the page's picture over the project's.
            const nlohmann::json graphics = nlohmann::json::parse(mh::platformGraphicsJson(json["graphics"].dump(), "web"));
            if (graphics.contains("window") && graphics["window"].is_object()
                && graphics["window"].contains("title") && graphics["window"]["title"].is_string())
            {
                title = graphics["window"]["title"].get<std::string>();
            }
            // The size of the frame the page shows while the game loads. The game reads the same two.
            if (graphics.contains("window") && graphics["window"].is_object())
            {
                const auto& window = graphics["window"];
                if (window.contains("width") && window["width"].is_number() && window["width"].get<int>() > 0)
                {
                    width = window["width"].get<int>();
                }
                if (window.contains("height") && window["height"].is_number() && window["height"].get<int>() > 0)
                {
                    height = window["height"].get<int>();
                }
            }
        }
        if (!json.contains("build") || !json["build"].is_object() || !json["build"].contains("web"))
        {
            return true;
        }
        if (!json["build"]["web"].is_object())
        {
            error = "build.web must be an object";
            return false;
        }
        const auto& web = json["build"]["web"];
        if (web.contains("title"))
        {
            if (!web["title"].is_string())
            {
                error = "build.web.title must be a string";
                return false;
            }
            const std::string webTitle = web["title"].get<std::string>();
            if (!webTitle.empty())
            {
                title = webTitle;
            }
        }
        if (web.contains("version"))
        {
            if (!web["version"].is_string())
            {
                error = "build.web.version must be a string";
                return false;
            }
            version = web["version"].get<std::string>();
        }
        if (web.contains("icon"))
        {
            if (!web["icon"].is_string())
            {
                error = "build.web.icon must be a string";
                return false;
            }
            if (!normalizePackageIcon(web["icon"].get<std::string>(), icon, error))
            {
                return false;
            }
        }
    }
    catch (const std::exception& ex)
    {
        error = std::string("Could not read project.json: ") + ex.what();
        return false;
    }
    return true;
}

bool forceWebGpuRenderer(const std::filesystem::path& projectJson, std::string& error)
{
    nlohmann::json json = nlohmann::json::object();
    {
        std::ifstream file(projectJson);
        if (file)
        {
            try
            {
                file >> json;
            }
            catch (const std::exception& ex)
            {
                error = std::string("Could not read project.json: ") + ex.what();
                return false;
            }
        }
    }
    if (!json.is_object())
    {
        json = nlohmann::json::object();
    }
    if (!json.contains("graphics") || !json["graphics"].is_object())
    {
        json["graphics"] = nlohmann::json::object();
    }
    json["graphics"]["renderer"] = "webgpu";
    // And nothing of the web's own says otherwise.
    {
        nlohmann::json& graphics = json["graphics"];
        if (graphics.contains("platforms") && graphics["platforms"].is_object() && graphics["platforms"].contains("web") &&
            graphics["platforms"]["web"].is_object())
        {
            graphics["platforms"]["web"].erase("renderer");
        }
    }
    std::ofstream out(projectJson, std::ios::binary | std::ios::trunc);
    if (!out)
    {
        error = "Could not write the web project.json";
        return false;
    }
    out << json.dump(2) << '\n';
    if (!out)
    {
        error = "Could not write the web project.json";
        return false;
    }
    return true;
}

// Where emsdk is: the EMSDK variable that its own emsdk_env sets, or an emsdk folder in the
// user's home. Empty when neither is there.
std::filesystem::path emsdkRoot()
{
    std::error_code ec;
#ifdef _WIN32
    for (const wchar_t* variable : {L"EMSDK", L"USERPROFILE"})
    {
        wchar_t value[MAX_PATH];
        const DWORD length = GetEnvironmentVariableW(variable, value, MAX_PATH);
        if (length == 0 || length >= MAX_PATH)
        {
            continue;
        }
        std::filesystem::path root = value;
        if (std::wstring(variable) == L"USERPROFILE")
        {
            root /= "emsdk";
        }
        if (std::filesystem::is_directory(root / "upstream" / "emscripten", ec))
        {
            return root;
        }
    }
#endif
    return {};
}

std::filesystem::path emsdkPythonDir()
{
    const std::filesystem::path root = emsdkRoot() / "python";
    std::error_code ec;
    if (!std::filesystem::is_directory(root, ec))
    {
        return {};
    }
    for (const std::filesystem::directory_entry& entry : std::filesystem::directory_iterator(root, ec))
    {
        if (entry.is_directory() && std::filesystem::is_regular_file(entry.path() / "python.exe", ec))
        {
            return entry.path();
        }
    }
    return {};
}

#if defined(_WIN32)
std::filesystem::path findOnPath(const wchar_t* fileName)
{
    wchar_t buffer[32768];
    const DWORD length = SearchPathW(nullptr, fileName, nullptr, 32768, buffer, nullptr);
    if (length == 0 || length >= 32768)
    {
        return {};
    }
    return std::filesystem::path(buffer);
}
#endif

std::filesystem::path engineCheckout(const std::filesystem::path& editorExecutableDir)
{
    std::filesystem::path dir = editorExecutableDir;
    std::error_code ec;
    for (int i = 0; i < 8 && !dir.empty(); ++i)
    {
        if (std::filesystem::is_regular_file(dir / "CMakePresets.json", ec)
            && std::filesystem::is_regular_file(dir / "Game" / "CMakeLists.txt", ec)
            && std::filesystem::is_regular_file(dir / "Web" / "CMakeLists.txt", ec))
        {
            return dir;
        }
        const std::filesystem::path parent = dir.parent_path();
        if (parent == dir)
        {
            break;
        }
        dir = parent;
    }
    return {};
}

std::string logTail(const std::filesystem::path& path)
{
    std::ifstream file(path, std::ios::binary);
    if (!file)
    {
        return {};
    }
    file.seekg(0, std::ios::end);
    const std::streamoff size = file.tellg();
    if (size <= 0)
    {
        return {};
    }
    const std::streamoff start = size > 600 ? size - 600 : 0;
    file.seekg(start);
    std::string text((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
    const std::size_t line = text.find('\n');
    if (start > 0 && line != std::string::npos && line + 1 < text.size())
    {
        text.erase(0, line + 1);
    }
    return text;
}

#if !defined(_WIN32)
// Runs a shell script with its output in logPath, and waits for it. On failure the error is the
// end of that log.
bool runLogged(const std::filesystem::path& script, const std::filesystem::path& logPath, std::string& error)
{
    const pid_t child = fork();
    if (child < 0)
    {
        error = "Could not start the build";
        return false;
    }
    if (child == 0)
    {
        const int log = open(logPath.c_str(), O_WRONLY | O_CREAT | O_TRUNC, 0644);
        const int nul = open("/dev/null", O_RDONLY);
        if (log < 0 || nul < 0)
        {
            _exit(126);
        }
        dup2(nul, STDIN_FILENO);
        dup2(log, STDOUT_FILENO);
        dup2(log, STDERR_FILENO);
        execl("/bin/sh", "sh", script.c_str(), static_cast<char*>(nullptr));
        _exit(127);
    }
    int status = 0;
    while (waitpid(child, &status, 0) < 0)
    {
        if (errno != EINTR)
        {
            error = "Could not wait for the build";
            return false;
        }
    }
    if (WIFEXITED(status) && WEXITSTATUS(status) == 0)
    {
        return true;
    }
    const std::string tail = logTail(logPath);
    error = tail.empty() ? "The build failed" : tail;
    return false;
}
#else
bool runLogged(const std::filesystem::path& bat, const std::filesystem::path& logPath, std::string& error)
{
    SECURITY_ATTRIBUTES security{};
    security.nLength = sizeof(security);
    security.bInheritHandle = TRUE;
    HANDLE log = CreateFileW(
        logPath.wstring().c_str(),
        GENERIC_WRITE,
        FILE_SHARE_READ,
        &security,
        CREATE_ALWAYS,
        FILE_ATTRIBUTE_NORMAL,
        nullptr);
    if (log == INVALID_HANDLE_VALUE)
    {
        error = "Could not open the web build log";
        return false;
    }
    HANDLE nul = CreateFileW(L"NUL", GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, &security, OPEN_EXISTING, 0, nullptr);
    STARTUPINFOW startup{};
    startup.cb = sizeof(startup);
    startup.dwFlags = STARTF_USESTDHANDLES;
    startup.hStdInput = nul;
    startup.hStdOutput = log;
    startup.hStdError = log;
    std::wstring command = L"cmd.exe /d /c \"" + bat.wstring() + L"\"";
    std::vector<wchar_t> buffer(command.begin(), command.end());
    buffer.push_back(L'\0');
    PROCESS_INFORMATION process{};
    const BOOL started = CreateProcessW(
        nullptr, buffer.data(), nullptr, nullptr, TRUE, CREATE_NO_WINDOW, nullptr, nullptr, &startup, &process);
    if (nul != INVALID_HANDLE_VALUE)
    {
        CloseHandle(nul);
    }
    CloseHandle(log);
    if (!started)
    {
        error = "Could not start the web player build (" + std::to_string(GetLastError()) + ")";
        return false;
    }
    WaitForSingleObject(process.hProcess, INFINITE);
    DWORD code = 1;
    GetExitCodeProcess(process.hProcess, &code);
    CloseHandle(process.hThread);
    CloseHandle(process.hProcess);
    if (code == 0)
    {
        return true;
    }
    const std::string tail = logTail(logPath);
    error = tail.empty() ? "The web player build failed" : tail;
    return false;
}
#endif

bool writeTextFile(const std::filesystem::path& path, const std::string& text, std::string& error)
{
    std::ofstream file(path, std::ios::binary | std::ios::trunc);
    if (!file)
    {
        error = "Could not write " + mh::pathToUtf8(path.filename());
        return false;
    }
    file << text;
    if (!file)
    {
        error = "Could not write " + mh::pathToUtf8(path.filename());
        return false;
    }
    return true;
}

bool copyOneFile(const std::filesystem::path& from, const std::filesystem::path& to, std::string& error)
{
    std::error_code ec;
    std::filesystem::create_directories(to.parent_path(), ec);
    std::filesystem::copy_file(from, to, std::filesystem::copy_options::overwrite_existing, ec);
    if (ec)
    {
        error = "Could not copy " + mh::pathToUtf8(from);
        return false;
    }
    return true;
}

void removeTree(const std::filesystem::path& path)
{
    std::error_code ec;
    std::filesystem::remove_all(path, ec);
}

// A build folder kept between builds remembers the source folder it was configured from. When
// the engine has since been moved, or another copy of it is building, CMake refuses that
// cache: the configure is then asked to start afresh. " --fresh" or nothing.
std::string freshFlagFor(const std::filesystem::path& buildDir, const std::filesystem::path& sourceDir)
{
    std::ifstream cache(buildDir / "CMakeCache.txt");
    if (!cache)
    {
        return {};
    }
    const std::string key = "CMAKE_HOME_DIRECTORY:INTERNAL=";
    std::string line;
    while (std::getline(cache, line))
    {
        if (line.compare(0, key.size(), key) != 0)
        {
            continue;
        }
        std::string was = line.substr(key.size());
        while (!was.empty() && (was.back() == '\r' || was.back() == ' ' || was.back() == '/'))
        {
            was.pop_back();
        }
        const std::string now = forwardPath(sourceDir);
        return lowerUtf8(mh::pathFromUtf8(was)) == lowerUtf8(mh::pathFromUtf8(now)) ? std::string() : std::string(" --fresh");
    }
    return {};
}

// The project's game as one executable: the player's sources and the project's behaviours
// compiled together (Game/Standalone), linked to the engine as it is built. The build folder
// is kept in the temp directory, so a second build only compiles what changed.
bool markWindowsApplication(const std::filesystem::path& exe)
{
    // The subsystem is a field of the executable's optional header: 3 is a console program,
    // 2 a Windows one. The entry point stays as it is (the C runtime's, which calls main), so
    // nothing else changes: the same program, started without a terminal.
    std::fstream file(exe, std::ios::binary | std::ios::in | std::ios::out);
    if (!file)
    {
        return false;
    }
    const auto read = [&](std::uint32_t at, char* bytes, int count) {
        file.seekg(at);
        file.read(bytes, count);
        return static_cast<bool>(file);
    };
    char mz[2];
    char offset[4];
    if (!read(0, mz, 2) || mz[0] != 'M' || mz[1] != 'Z' || !read(0x3c, offset, 4))
    {
        return false;
    }
    const std::uint32_t header = static_cast<std::uint8_t>(offset[0]) | (static_cast<std::uint8_t>(offset[1]) << 8) |
                                 (static_cast<std::uint8_t>(offset[2]) << 16) |
                                 (static_cast<std::uint32_t>(static_cast<std::uint8_t>(offset[3])) << 24);
    char signature[4];
    if (!read(header, signature, 4) || signature[0] != 'P' || signature[1] != 'E' || signature[2] != 0 || signature[3] != 0)
    {
        return false;
    }
    // After the signature (4) and the file header (20), 68 bytes into the optional header,
    // in a 32 bit executable and a 64 bit one alike.
    const std::uint32_t at = header + 4 + 20 + 68;
    char subsystem[2];
    if (!read(at, subsystem, 2))
    {
        return false;
    }
    if (subsystem[0] == 2 && subsystem[1] == 0)
    {
        return true;
    }
    if (subsystem[0] != 3 || subsystem[1] != 0)
    {
        return false;
    }
    subsystem[0] = 2;
    file.seekp(at);
    file.write(subsystem, 2);
    file.flush();
    return static_cast<bool>(file);
}

bool buildStandaloneGame(
    const std::filesystem::path& projectRoot,
    const std::filesystem::path& editorExecutableDir,
    const std::string& title,
    std::filesystem::path& exeOut,
    std::string& error)
{
    exeOut.clear();
#if defined(__linux__) || defined(__APPLE__)
    // The same build as on Windows below, with the system's cmake, make and compiler.
    std::error_code ec;
    std::filesystem::path engineRoot;
    {
        std::filesystem::path dir = editorExecutableDir;
        for (int i = 0; i < 8 && !dir.empty() && engineRoot.empty(); ++i)
        {
            if (std::filesystem::is_regular_file(dir / "Game" / "Standalone" / "CMakeLists.txt", ec))
            {
                engineRoot = dir;
            }
            const std::filesystem::path parent = dir.parent_path();
            if (parent == dir)
            {
                break;
            }
            dir = parent;
        }
    }
    if (engineRoot.empty())
    {
        error = "Game/Standalone was not found above this editor.";
        return false;
    }
    if (!std::filesystem::is_regular_file(projectRoot / "Behaviours" / "sources.cmake", ec))
    {
        error = "The project has no Behaviours/sources.cmake.";
        return false;
    }
    const std::filesystem::path temp = std::filesystem::temp_directory_path(ec);
    if (ec || temp.empty())
    {
        error = "Could not find the temp directory.";
        return false;
    }
    const std::filesystem::path buildDir = temp / "mh-game-standalone";
    std::filesystem::create_directories(buildDir, ec);
    if (ec)
    {
        error = "Could not create the build directory.";
        return false;
    }
    const std::filesystem::path engineBuild = editorExecutableDir.parent_path().parent_path().parent_path();
    const std::string cache = "set(MH_GAME_TITLE \"" + cmakeQuote(title) + "\" CACHE STRING \"\" FORCE)\n";
    const std::filesystem::path cacheFile = buildDir / "initial-cache.cmake";
    if (!writeTextFile(cacheFile, cache, error))
    {
        return false;
    }
    const auto quoted = [](const std::string& text) {
        std::string out = "'";
        for (char c : text)
        {
            if (c == '\'')
            {
                out += "'\\''";
            }
            else
            {
                out += c;
            }
        }
        return out + "'";
    };
    const std::string script = "set -e\ncmake -S " + quoted(mh::pathToUtf8(engineRoot / "Game" / "Standalone")) + " -B "
        + quoted(mh::pathToUtf8(buildDir)) + " -C " + quoted(mh::pathToUtf8(cacheFile))
        + freshFlagFor(buildDir, engineRoot / "Game" / "Standalone") + " -DCMAKE_BUILD_TYPE=Release "
        + quoted("-DMH_ENGINE_DIR=" + forwardPath(engineRoot)) + " " + quoted("-DMH_ENGINE_BUILD=" + forwardPath(engineBuild))
        + " " + quoted("-DMH_PROJECT_DIR=" + forwardPath(projectRoot)) + "\ncmake --build " + quoted(mh::pathToUtf8(buildDir))
        + " --target Game --parallel\n";
    const std::filesystem::path scriptFile = buildDir / "build-standalone.sh";
    if (!writeTextFile(scriptFile, script, error))
    {
        return false;
    }
    if (!runLogged(scriptFile, buildDir / "build.log", error))
    {
        return false;
    }
    const std::filesystem::path exe = buildDir / "bin" / "Game";
    if (!std::filesystem::is_regular_file(exe, ec))
    {
        error = "The one-executable game was not written.";
        return false;
    }
    exeOut = exe;
    return true;
#elif !defined(_WIN32)
    (void)projectRoot;
    (void)editorExecutableDir;
    (void)title;
    error = "The one-executable game is built on Windows only.";
    return false;
#else
    std::error_code ec;
    // The engine's folder is the one above this editor that has Game/Standalone. It need not be a
    // whole checkout: a distribution without the engine's sources still has that folder, Game/src
    // and the headers, which is all this build reads.
    std::filesystem::path engineRoot;
    {
        std::filesystem::path dir = editorExecutableDir;
        for (int i = 0; i < 8 && !dir.empty() && engineRoot.empty(); ++i)
        {
            if (std::filesystem::is_regular_file(dir / "Game" / "Standalone" / "CMakeLists.txt", ec))
            {
                engineRoot = dir;
            }
            const std::filesystem::path parent = dir.parent_path();
            if (parent == dir)
            {
                break;
            }
            dir = parent;
        }
    }
    if (engineRoot.empty())
    {
        error = "Game/Standalone was not found above this editor.";
        return false;
    }
    if (!std::filesystem::is_regular_file(projectRoot / "Behaviours" / "sources.cmake", ec))
    {
        error = "The project has no Behaviours/sources.cmake.";
        return false;
    }
    std::filesystem::path cmake = findOnPath(L"cmake.exe");
    const std::filesystem::path vsCmake =
        L"C:\\Program Files\\Microsoft Visual Studio\\18\\Community\\Common7\\IDE\\CommonExtensions\\Microsoft\\CMake\\CMake\\bin\\cmake.exe";
    if (cmake.empty() && std::filesystem::is_regular_file(vsCmake, ec))
    {
        cmake = vsCmake;
    }
    if (cmake.empty())
    {
        error = "cmake.exe was not found.";
        return false;
    }
    wchar_t tempChars[MAX_PATH];
    const DWORD tempLength = GetTempPathW(MAX_PATH, tempChars);
    if (tempLength == 0 || tempLength >= MAX_PATH)
    {
        error = "Could not find the temp directory.";
        return false;
    }
    const std::filesystem::path buildDir = std::filesystem::path(tempChars) / "mh-game-standalone";
    std::filesystem::create_directories(buildDir, ec);
    if (ec)
    {
        error = "Could not create the build directory.";
        return false;
    }
    // The engine's own build folder is where this editor runs from: <build>/bin/Editor/<Config>.
    const std::filesystem::path engineBuild = editorExecutableDir.parent_path().parent_path().parent_path();
    // The paths and the title go through a cache file: a title may have characters a command
    // line would mangle.
    const std::string cache = "set(MH_GAME_TITLE \"" + cmakeQuote(title) + "\" CACHE STRING \"\" FORCE)\n";
    const std::filesystem::path cacheFile = buildDir / "initial-cache.cmake";
    if (!writeTextFile(cacheFile, cache, error))
    {
        return false;
    }
    const std::string bat = "@echo off\r\n\"" + mh::pathToUtf8(cmake) + "\" -S \""
        + mh::pathToUtf8(engineRoot / "Game" / "Standalone") + "\" -B \"" + mh::pathToUtf8(buildDir)
        + "\" -C \"" + mh::pathToUtf8(cacheFile) + "\"" + freshFlagFor(buildDir, engineRoot / "Game" / "Standalone")
        + " -A x64 \"-DMH_ENGINE_DIR=" + forwardPath(engineRoot) + "\" \"-DMH_ENGINE_BUILD=" + forwardPath(engineBuild)
        + "\" \"-DMH_PROJECT_DIR=" + forwardPath(projectRoot) + "\"\r\n"
        + "if errorlevel 1 exit /b 1\r\n\"" + mh::pathToUtf8(cmake) + "\" --build \"" + mh::pathToUtf8(buildDir)
        + "\" --config Release --target Game\r\n"
        + "if errorlevel 1 exit /b 1\r\n";
    const std::filesystem::path batFile = buildDir / "build-standalone.bat";
    if (!writeTextFile(batFile, bat, error))
    {
        return false;
    }
    if (!runLogged(batFile, buildDir / "build.log", error))
    {
        return false;
    }
    const std::filesystem::path exe = buildDir / "bin" / "Release" / "Game.exe";
    if (!std::filesystem::is_regular_file(exe, ec))
    {
        error = "The one-executable game was not written.";
        return false;
    }
    exeOut = exe;
    return true;
#endif
}

} // namespace

// Web/EngineLib: the engine compiled once for the browser into build/web/lib, so that a
// project's web build can link it in place of compiling the engine (a distribution has no
// engine sources). The build folder is kept in the temp directory.
bool buildWebEngineLibrary(const std::filesystem::path& editorExecutableDir, std::string& error)
{
    error.clear();
#ifndef _WIN32
    (void)editorExecutableDir;
    error = "The engine library for the web is built on Windows only.";
    return false;
#else
    std::error_code ec;
    const std::filesystem::path engineRoot = engineCheckout(editorExecutableDir);
    if (engineRoot.empty() || !std::filesystem::is_regular_file(engineRoot / "Web" / "EngineLib" / "CMakeLists.txt", ec) ||
        !std::filesystem::is_regular_file(engineRoot / "Engine" / "src" / "Scene.cpp", ec))
    {
        error = "This needs the engine's sources (Engine/src and Web/EngineLib).";
        return false;
    }
    std::filesystem::path emcmake = findOnPath(L"emcmake.exe");
    if (emcmake.empty())
    {
        emcmake = findOnPath(L"emcmake.bat");
    }
    for (const char* name : {"emcmake.exe", "emcmake.bat"})
    {
        const std::filesystem::path candidate = emsdkRoot() / "upstream" / "emscripten" / name;
        if (emcmake.empty() && std::filesystem::is_regular_file(candidate, ec))
        {
            emcmake = candidate;
        }
    }
    if (emcmake.empty())
    {
        error = "Emscripten was not found. Install emsdk and either run its emsdk_env, set EMSDK to its folder, or keep it in an emsdk folder in your user folder.";
        return false;
    }
    std::filesystem::path cmake = findOnPath(L"cmake.exe");
    const std::filesystem::path vsCmake =
        L"C:\\Program Files\\Microsoft Visual Studio\\18\\Community\\Common7\\IDE\\CommonExtensions\\Microsoft\\CMake\\CMake\\bin\\cmake.exe";
    if (cmake.empty() && std::filesystem::is_regular_file(vsCmake, ec))
    {
        cmake = vsCmake;
    }
    if (cmake.empty())
    {
        error = "cmake.exe was not found.";
        return false;
    }
    std::filesystem::path ninja = findOnPath(L"ninja.exe");
    const std::filesystem::path vsNinja = cmake.parent_path().parent_path().parent_path() / "Ninja" / "ninja.exe";
    if (ninja.empty() && std::filesystem::is_regular_file(vsNinja, ec))
    {
        ninja = vsNinja;
    }
    if (ninja.empty())
    {
        error = "ninja.exe was not found.";
        return false;
    }
    wchar_t tempChars[MAX_PATH];
    const DWORD tempLength = GetTempPathW(MAX_PATH, tempChars);
    if (tempLength == 0 || tempLength >= MAX_PATH)
    {
        error = "Could not find the temp directory.";
        return false;
    }
    const std::filesystem::path buildDir = std::filesystem::path(tempChars) / "mh-web-engine";
    std::filesystem::create_directories(buildDir, ec);
    std::string pathPrefix = mh::pathToUtf8(cmake.parent_path()) + ";" + mh::pathToUtf8(ninja.parent_path()) + ";"
        + mh::pathToUtf8(emcmake.parent_path());
    const std::filesystem::path pythonDir = emsdkPythonDir();
    if (!pythonDir.empty())
    {
        pathPrefix = mh::pathToUtf8(pythonDir) + ";" + pathPrefix;
    }
    pathPrefix += ";%PATH%";
    const std::filesystem::path source = engineRoot / "Web" / "EngineLib";
    const std::string bat = "@echo off\r\nset \"PATH=" + pathPrefix + "\"\r\n\"" + mh::pathToUtf8(emcmake)
        + "\" cmake -G Ninja -S \"" + mh::pathToUtf8(source) + "\" -B \"" + mh::pathToUtf8(buildDir) + "\""
        + freshFlagFor(buildDir, source) + " \"-DMH_ENGINE_DIR=" + forwardPath(engineRoot) + "\"\r\n"
        + "if errorlevel 1 exit /b 1\r\n\"" + mh::pathToUtf8(cmake) + "\" --build \"" + mh::pathToUtf8(buildDir)
        + "\" --target MostlyHarmlessWeb\r\nif errorlevel 1 exit /b 1\r\n";
    const std::filesystem::path batFile = buildDir / "build-web-engine.bat";
    if (!writeTextFile(batFile, bat, error) || !runLogged(batFile, buildDir / "build.log", error))
    {
        return false;
    }
    const std::filesystem::path libDir = engineRoot / "build" / "web" / "lib";
    for (const char* name : {"libMostlyHarmlessWeb.a", "libJolt.a"})
    {
        if (!std::filesystem::is_regular_file(libDir / name, ec))
        {
            error = std::string("The build did not write ") + name + ".";
            return false;
        }
    }
    return true;
#endif
}

bool packageWebGame(
    const std::filesystem::path& projectRoot,
    const std::filesystem::path& editorExecutableDir,
    std::filesystem::path& indexOut,
    std::string& error,
    PackageProgressFn progress,
    void* progressUser,
    bool dev)
{
    indexOut.clear();
    error.clear();
    PackageNote note{progress, progressUser};
    note.note(0.02f, "Configuring the web player");

    std::error_code ec;
    std::filesystem::path root = projectRoot;
    if (!mh::isProjectDirectory(root) && mh::isProjectDirectory(root / "Content"))
    {
        root = root / "Content";
    }
    if (!mh::isProjectDirectory(root) || !std::filesystem::is_regular_file(root / "scene.json", ec))
    {
        error = "Build Web needs a project folder with project.json and scene.json";
        return false;
    }

    const std::filesystem::path engineRoot = engineCheckout(editorExecutableDir);
    if (engineRoot.empty())
    {
        error = "Could not find the engine checkout. Web/CMakeLists.txt has to sit next to CMakePresets.json. Build/Web was not written.";
        return false;
    }

    const std::filesystem::path binDir = editorExecutableDir.parent_path().parent_path();
    std::filesystem::path shaderDir;
    for (const char* config : {"Debug", "Release"})
    {
        const std::filesystem::path candidate = binDir / "Game" / config / "shaders" / "webgpu";
        std::string shaderError;
        if (glslShadersReady(candidate, shaderError))
        {
            shaderDir = candidate;
            break;
        }
    }
    if (shaderDir.empty())
    {
        error = "shaders/webgpu was not found. Build the Game target first.";
        return false;
    }
    const std::filesystem::path gameDir = shaderDir.parent_path().parent_path();
    const std::filesystem::path fonts = gameDir / "ui" / "fonts";
    if (!fileReady(fonts / "DejaVuSans.ttf", error) || !fileReady(fonts / "DejaVuSans.LICENSE.txt", error)
        || !fileReady(gameDir / kThirdPartyFile, error))
    {
        return false;
    }

    std::string pageTitle;
    std::string iconRelative;
    std::string version;
    int pageWidth = 0;
    int pageHeight = 0;
    if (!readWebPageFields(root, pageTitle, iconRelative, version, pageWidth, pageHeight, error))
    {
        return false;
    }
    if (pageTitle.empty())
    {
        pageTitle = mh::pathToUtf8(root.filename());
    }
    if (pageTitle.empty())
    {
        pageTitle = "Mostly Harmless";
    }
    std::filesystem::path iconSource;
    if (!iconRelative.empty())
    {
        iconSource = root / mh::pathFromUtf8(iconRelative);
        if (!std::filesystem::is_regular_file(iconSource, ec))
        {
            error = "Icon file was not found: " + iconRelative;
            return false;
        }
    }

#ifndef _WIN32
    (void)dev;
    error = "Emscripten was not found. Install emsdk and either run its emsdk_env, set EMSDK to its folder, or keep it in an emsdk folder in your user folder. Build/Web was not written.";
    return false;
#else
    std::filesystem::path emcmake = findOnPath(L"emcmake.exe");
    if (emcmake.empty())
    {
        emcmake = findOnPath(L"emcmake.bat");
    }
    for (const char* name : {"emcmake.exe", "emcmake.bat"})
    {
        const std::filesystem::path candidate = emsdkRoot() / "upstream" / "emscripten" / name;
        if (emcmake.empty() && std::filesystem::is_regular_file(candidate, ec))
        {
            emcmake = candidate;
        }
    }
    if (emcmake.empty())
    {
        error = "Emscripten was not found. Install emsdk and either run its emsdk_env, set EMSDK to its folder, or keep it in an emsdk folder in your user folder. Build/Web was not written.";
        return false;
    }

    std::filesystem::path cmake = findOnPath(L"cmake.exe");
    const std::filesystem::path vsCmake =
        L"C:\\Program Files\\Microsoft Visual Studio\\18\\Community\\Common7\\IDE\\CommonExtensions\\Microsoft\\CMake\\CMake\\bin\\cmake.exe";
    if (cmake.empty() && std::filesystem::is_regular_file(vsCmake, ec))
    {
        cmake = vsCmake;
    }
    if (cmake.empty())
    {
        error = "cmake.exe was not found. Build/Web was not written.";
        return false;
    }
    std::filesystem::path ninja = findOnPath(L"ninja.exe");
    const std::filesystem::path vsNinja = cmake.parent_path().parent_path().parent_path() / "Ninja" / "ninja.exe";
    if (ninja.empty() && std::filesystem::is_regular_file(vsNinja, ec))
    {
        ninja = vsNinja;
    }
    const std::filesystem::path knownNinja =
        L"C:\\Program Files\\Microsoft Visual Studio\\18\\Community\\Common7\\IDE\\CommonExtensions\\Microsoft\\CMake\\Ninja\\ninja.exe";
    if (ninja.empty() && std::filesystem::is_regular_file(knownNinja, ec))
    {
        ninja = knownNinja;
    }
    if (ninja.empty())
    {
        error = "ninja.exe was not found. Build/Web was not written.";
        return false;
    }

    wchar_t tempChars[MAX_PATH];
    const DWORD tempLength = GetTempPathW(MAX_PATH, tempChars);
    if (tempLength == 0 || tempLength >= MAX_PATH)
    {
        error = "Could not find the temp directory. Build/Web was not written.";
        return false;
    }
    const std::filesystem::path buildDir = std::filesystem::path(tempChars) / "mh-web-player";
    std::filesystem::create_directories(buildDir, ec);
    if (ec)
    {
        error = "Could not create the web build directory. Build/Web was not written.";
        return false;
    }

    const std::string cache = "set(MH_ENGINE_DIR \"" + cmakeQuote(forwardPath(engineRoot))
        + "\" CACHE PATH \"\" FORCE)\nset(MH_PROJECT_DIR \"" + cmakeQuote(forwardPath(root))
        + "\" CACHE PATH \"\" FORCE)\nset(MH_WEB_OPTIMIZE \"" + (dev ? std::string("dev") : std::string("prod"))
        + "\" CACHE STRING \"\" FORCE)\nset(MH_PAGE_TITLE \"" + cmakeQuote(pageTitle)
        + "\" CACHE STRING \"\" FORCE)\nset(MH_PAGE_ICON \""
        + (iconRelative.empty() ? std::string() : std::string("favicon.png"))
        + "\" CACHE STRING \"\" FORCE)\nset(MH_PAGE_WIDTH \""
        + (pageWidth > 0 ? std::to_string(pageWidth) : std::string())
        + "\" CACHE STRING \"\" FORCE)\nset(MH_PAGE_HEIGHT \""
        + (pageHeight > 0 ? std::to_string(pageHeight) : std::string()) + "\" CACHE STRING \"\" FORCE)\n";
    const std::filesystem::path cacheFile = buildDir / "initial-cache.cmake";
    if (!writeTextFile(cacheFile, cache, error))
    {
        error += " Build/Web was not written.";
        return false;
    }

    std::string pathPrefix = mh::pathToUtf8(cmake.parent_path()) + ";" + mh::pathToUtf8(ninja.parent_path()) + ";"
        + mh::pathToUtf8(emcmake.parent_path());
    const std::filesystem::path pythonDir = emsdkPythonDir();
    if (!pythonDir.empty())
    {
        pathPrefix = mh::pathToUtf8(pythonDir) + ";" + pathPrefix;
    }
    pathPrefix += ";%PATH%";
    // wasm-opt overflows the stack of its worker threads on this engine (it exits with an
    // access violation at link). One core runs it on the main thread, which has room.
    std::string bat = "@echo off\r\nset \"BINARYEN_CORES=1\"\r\nset \"PATH=" + pathPrefix + "\"\r\n\""
        + mh::pathToUtf8(emcmake) + "\" cmake -G Ninja -S \"" + mh::pathToUtf8(engineRoot / "Web")
        + "\" -B \"" + mh::pathToUtf8(buildDir) + "\" -C \"" + mh::pathToUtf8(cacheFile) + "\""
        + freshFlagFor(buildDir, engineRoot / "Web") + "\r\n"
        + "if errorlevel 1 exit /b 1\r\n\"" + mh::pathToUtf8(cmake) + "\" --build \""
        + mh::pathToUtf8(buildDir) + "\" --target Player --parallel 2\r\n"
        + "if errorlevel 1 exit /b 1\r\n";
    const std::filesystem::path batFile = buildDir / "build-web.bat";
    if (!writeTextFile(batFile, bat, error))
    {
        error += " Build/Web was not written.";
        return false;
    }

    note.note(0.15f, "Configuring the web player");
    const std::filesystem::path buildLog = buildDir / "build.log";
    if (!runLogged(batFile, buildLog, error))
    {
        if (error.find("Build/Web") == std::string::npos)
        {
            error += "\nBuild/Web was not written.";
        }
        return false;
    }

    for (const char* name : {"index.html", "index.js", "index.wasm"})
    {
        if (!std::filesystem::is_regular_file(buildDir / name, ec))
        {
            error = std::string("The web player did not write ") + name + ". Build/Web was not written.";
            return false;
        }
    }

    note.note(0.72f, "Copying the web package");
    const std::filesystem::path stage = std::filesystem::path(tempChars) / "mh-web-stage";
    removeTree(stage);
    if (!copyTree(root, stage, true, error, &note, 0.72f, 0.84f, "Copying the web package", true))
    {
        removeTree(stage);
        error += " Build/Web was not written.";
        return false;
    }
    // The web renderer loads the images. Compressed copies would only add to the download.
    removeCompressedTextures(stage);
    // What the web has of its own for the textures of materials (graphics.platforms.web,
    // graphics.maxTextureSize), in the copy: images in place of the compressed copies the
    // project is kept as, and none larger than the page is to download.
    if (!packageTextureSettings(root, "web").asProject())
    {
        note.note(0.84f, "Preparing the textures");
        PackageTextureReport textures;
        applyPackageTextures(
            root,
            stage,
            "web",
            behaviourStrings(root),
            textures,
            [](void* user, float fraction, const char* label) {
                static_cast<PackageNote*>(user)->note(0.84f + 0.02f * fraction, label);
            },
            &note);
    }
    for (const char* name : {"index.html", "index.js", "index.wasm"})
    {
        if (!copyOneFile(buildDir / name, stage / name, error))
        {
            removeTree(stage);
            error += " Build/Web was not written.";
            return false;
        }
    }
    if (std::filesystem::is_regular_file(buildDir / "index.wasm.map", ec))
    {
        if (!copyOneFile(buildDir / "index.wasm.map", stage / "index.wasm.map", error))
        {
            removeTree(stage);
            error += " Build/Web was not written.";
            return false;
        }
    }
    if (!copyTree(shaderDir, stage / "shaders" / "webgpu", false, error, nullptr, 0.f, 0.f, ""))
    {
        removeTree(stage);
        error += " Build/Web was not written.";
        return false;
    }
    if (!copyOneFile(fonts / "DejaVuSans.ttf", stage / "ui" / "fonts" / "DejaVuSans.ttf", error)
        || !copyOneFile(fonts / "DejaVuSans.LICENSE.txt", stage / "ui" / "fonts" / "DejaVuSans.LICENSE.txt", error)
        || !copyThirdPartyNotices(gameDir, stage, error))
    {
        removeTree(stage);
        error += " Build/Web was not written.";
        return false;
    }
    if (std::filesystem::is_regular_file(gameDir / "engine.json", ec))
    {
        if (!copyOneFile(gameDir / "engine.json", stage / "engine.json", error))
        {
            removeTree(stage);
            error += " Build/Web was not written.";
            return false;
        }
    }
    // The strip above the game: "made with" and the engine logo.
    if (!copyOneFile(engineRoot / "Web" / "made-with.png", stage / "made-with.png", error))
    {
        removeTree(stage);
        error += " Build/Web was not written.";
        return false;
    }
    if (!iconSource.empty() && !copyOneFile(iconSource, stage / "favicon.png", error))
    {
        removeTree(stage);
        error += " Build/Web was not written.";
        return false;
    }
    if (!forceWebGpuRenderer(stage / "project.json", error))
    {
        removeTree(stage);
        error += " Build/Web was not written.";
        return false;
    }
    const nlohmann::json manifest = {
        {"platform", "web"},
        {"configuration", dev ? "dev" : "prod"},
        {"version", version},
    };
    if (!writeTextFile(stage / "build.json", manifest.dump(2) + "\n", error))
    {
        removeTree(stage);
        error += " Build/Web was not written.";
        return false;
    }

    // The page's program is the largest thing it downloads. An optimized page carries it
    // deflated (index.wasm.z) and inflates it itself, so it is small whether or not the
    // server compresses what it sends.
    if (!dev)
    {
        note.note(0.86f, "Compressing the web player");
        std::ifstream wasmIn(stage / "index.wasm", std::ios::binary);
        const std::vector<char> wasmBytes((std::istreambuf_iterator<char>(wasmIn)), std::istreambuf_iterator<char>());
        wasmIn.close();
        const std::vector<std::uint8_t> packedWasm = mh::files::deflate(wasmBytes.data(), wasmBytes.size());
        std::ofstream wasmOut(stage / "index.wasm.z", std::ios::binary);
        if (!packedWasm.empty() && wasmOut)
        {
            wasmOut.write(reinterpret_cast<const char*>(packedWasm.data()), static_cast<std::streamsize>(packedWasm.size()));
        }
        wasmOut.close();
        if (packedWasm.empty() || !wasmOut)
        {
            removeTree(stage);
            error = "Could not compress index.wasm. Build/Web was not written.";
            return false;
        }
        std::filesystem::remove(stage / "index.wasm", ec);
    }

    // Packs of scenes other than the first: the page fetches each when its scene is loaded.
    std::vector<std::string> laterPacks;
    // The optimized page downloads one pack in place of every file: the page unpacks it into
    // the player's file system. The development page keeps the loose files.
    if (!dev)
    {
        note.note(0.88f, "Packing the content");
        mh::files::PackFolderOptions packOptions;
        packOptions.removePacked = true;
        packOptions.packEverythingElse = true;
        packOptions.packPerScene = readPackPerScene(root);
        // An optimized package carries only what something names.
        packOptions.leaveOutUnnamed = true;
        packOptions.alsoNamed = behaviourStrings(root);
        packOptions.keep = readBuildKeep(root);
        packOptions.keepLoose = {"index.html", "index.js", "index.wasm", "index.wasm.z", "index.wasm.map", "made-with.png",
                                 "favicon.png", "build.json", kThirdPartyFile};
        // The notices are served as files beside the page, not unpacked into the player.
        {
            std::error_code licenceEc;
            for (const std::filesystem::directory_entry& entry :
                 std::filesystem::directory_iterator(stage / kLicensesFolder, licenceEc))
            {
                packOptions.keepLoose.push_back(
                    std::string(kLicensesFolder) + "/" + mh::pathToUtf8(entry.path().filename()));
            }
        }
        mh::files::PackFolderResult packed;
        if (!mh::files::packFolder(stage, stage / mh::files::kContentPackName, packOptions, packed))
        {
            removeTree(stage);
            error = "Could not pack the content: " + packed.error + " Build/Web was not written.";
            return false;
        }
        writeLeftOutFiles(root, packed);
        for (const mh::files::PackFolderResult::ScenePack& scenePack : packed.scenePacks)
        {
            if (!scenePack.startup)
            {
                laterPacks.push_back(scenePack.pack);
            }
        }
    }

    std::vector<std::string> loose;
    std::filesystem::recursive_directory_iterator listed(
        stage, std::filesystem::directory_options::skip_permission_denied, ec);
    if (ec)
    {
        removeTree(stage);
        error = "Could not list the web package. Build/Web was not written.";
        return false;
    }
    const std::filesystem::recursive_directory_iterator listedEnd;
    for (; !ec && listed != listedEnd; listed.increment(ec))
    {
        std::error_code entryEc;
        if (!listed->is_regular_file(entryEc) || entryEc)
        {
            continue;
        }
        const std::string relative = relativeForward(stage, listed->path());
        if (relative.empty() || relative == "index.html" || relative == "index.js" || relative == "index.wasm"
            || relative == "index.wasm.z" || relative == "index.wasm.map" || relative == "files.json"
            || relative == "made-with.png")
        {
            continue;
        }
        if (std::find(laterPacks.begin(), laterPacks.end(), relative) != laterPacks.end())
        {
            continue;
        }
        loose.push_back(relative);
    }
    if (ec)
    {
        removeTree(stage);
        error = "Could not list the web package. Build/Web was not written.";
        return false;
    }
    std::sort(loose.begin(), loose.end());
    if (!writeTextFile(stage / "files.json", nlohmann::json(loose).dump(2) + "\n", error))
    {
        removeTree(stage);
        error += " Build/Web was not written.";
        return false;
    }

    note.note(0.9f, "Copying the web package");
    const std::filesystem::path webOut = root / kProjectBuildFolder / kProjectWebFolder;
    std::filesystem::create_directories(root / kProjectBuildFolder, ec);
    if (ec)
    {
        removeTree(stage);
        error = "Could not create Build/. Build/Web was not written.";
        return false;
    }
    removeTree(webOut);
    std::filesystem::rename(stage, webOut, ec);
    if (ec)
    {
        if (!copyTree(stage, webOut, false, error, nullptr, 0.f, 0.f, ""))
        {
            removeTree(webOut);
            removeTree(stage);
            error += " Build/Web was not written.";
            return false;
        }
        removeTree(stage);
    }
    indexOut = webOut / "index.html";
    if (!std::filesystem::is_regular_file(indexOut, ec))
    {
        removeTree(webOut);
        indexOut.clear();
        error = "Build/Web did not receive index.html";
        return false;
    }
    note.note(1.f, "Web player built");
    return true;
#endif
}
