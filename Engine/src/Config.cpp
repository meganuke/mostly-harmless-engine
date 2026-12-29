#include "MostlyHarmless/Config.h"
#include "FilesJson.h"

#include "MostlyHarmless/Log.h"
#include "MostlyHarmless/Paths.h"
#include "MostlyHarmless/VisualStyle.h"
#include "Platform.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <fstream>

namespace mh
{
namespace
{

std::string toLower(std::string value)
{
    std::transform(value.begin(), value.end(), value.begin(), [](unsigned char c) {
        return static_cast<char>(std::tolower(c));
    });
    return value;
}

RendererType rendererFromName(const std::string& name)
{
    const std::string lower = toLower(name);
    if (lower == "opengl" || lower == "gl" || lower == "opengl3.3" || lower == "opengl3.3+")
    {
        return RendererType::OpenGL;
    }
    if (lower == "vulkan" || lower == "vk")
    {
        return RendererType::Vulkan;
    }
    if (lower == "webgpu")
    {
        return RendererType::WebGPU;
    }

    logError("Unknown renderer '%s', falling back to opengl", name.c_str());
    return RendererType::OpenGL;
}

const char* canonicalRendererName(RendererType type)
{
    switch (type)
    {
    case RendererType::Vulkan:
        return "vulkan";
    case RendererType::WebGPU:
        return "webgpu";
    case RendererType::OpenGL:
        return "opengl";
    }
    return "opengl";
}

} // namespace

bool shadowQualityFromText(const std::string& text, ShadowQuality& out)
{
    const std::string lower = toLower(text);
    if (lower == "low")
    {
        out = ShadowQuality::Low;
        return true;
    }
    if (lower == "medium")
    {
        out = ShadowQuality::Medium;
        return true;
    }
    if (lower == "high")
    {
        out = ShadowQuality::High;
        return true;
    }
    return false;
}

const char* shadowQualityText(ShadowQuality quality)
{
    switch (quality)
    {
    case ShadowQuality::Low:
        return "low";
    case ShadowQuality::Medium:
        return "medium";
    case ShadowQuality::High:
        return "high";
    }
    return "high";
}

EngineConfig loadEngineConfig()
{
    EngineConfig config;

    const auto path = executableDir() / "engine.json";
    mh::JsonFile file(path);
    if (!file)
    {
        logInfo("No engine.json next to the executable, using defaults");
        return config;
    }

    try
    {
        nlohmann::json json;
        file >> json;

        // Assign only after every field parses: json::value throws on a type
        // mismatch, and no field may be written before the rest are known good.
        EngineConfig loaded = config;
        loaded.rendererName = json.value("renderer", loaded.rendererName);
        loaded.renderer = rendererFromName(loaded.rendererName);
        loaded.debugGBuffer = json.value("debugGBuffer", loaded.debugGBuffer);

        if (json.contains("window") && json["window"].is_object())
        {
            const auto& window = json["window"];
            loaded.window.width = window.value("width", loaded.window.width);
            loaded.window.height = window.value("height", loaded.window.height);
            loaded.window.fullscreen = window.value("fullscreen", loaded.window.fullscreen);
        }
        config = loaded;
    }
    catch (const std::exception& ex)
    {
        logError("Failed to parse engine.json: %s", ex.what());
    }

    return config;
}

namespace
{

bool g_releaseSet = false;
std::string g_releaseTitle;

// build.json beside the executable: "prod", "dev", or empty when there is none.
const std::string& packagedConfiguration()
{
    static const std::string configuration = [] {
        std::string found;
        JsonFile file(executableDir() / "build.json");
        if (file)
        {
            try
            {
                const nlohmann::json json = file.parse();
                if (json.is_object())
                {
                    found = json.value("configuration", std::string("dev"));
                    if (found.empty())
                    {
                        found = "dev";
                    }
                }
            }
            catch (const std::exception&)
            {
                found = "dev";
            }
        }
        return found;
    }();
    return configuration;
}

} // namespace

bool packagedGame()
{
    return !packagedConfiguration().empty();
}

void setReleaseGame(const std::string& title)
{
    g_releaseSet = true;
    g_releaseTitle = title;
}

bool releaseGame()
{
    return g_releaseSet || packagedConfiguration() == "prod";
}

const std::string& releaseGameTitle()
{
    return g_releaseTitle;
}

void applyPlayerSettings(EngineConfig& config)
{
    JsonFile file(executableDir() / "engine.json");
    if (!file)
    {
        return;
    }
    try
    {
        const nlohmann::json json = file.parse();
        if (!json.is_object())
        {
            return;
        }
        if (json.contains("renderer") && json["renderer"].is_string())
        {
            config.renderer = rendererFromName(json["renderer"].get<std::string>());
            config.rendererName = canonicalRendererName(config.renderer);
        }
        if (json.contains("window") && json["window"].is_object())
        {
            const auto& window = json["window"];
            if (window.contains("width") && window["width"].is_number() && window["width"].get<int>() > 0)
            {
                config.window.width = window["width"].get<int>();
            }
            if (window.contains("height") && window["height"].is_number() && window["height"].get<int>() > 0)
            {
                config.window.height = window["height"].get<int>();
            }
            if (window.contains("fullscreen") && window["fullscreen"].is_boolean())
            {
                config.window.fullscreen = window["fullscreen"].get<bool>();
            }
        }
    }
    catch (const std::exception& ex)
    {
        logError("Failed to parse engine.json: %s", ex.what());
    }
}

bool savePlayerWindow(int width, int height, bool fullscreen)
{
    if (width <= 0 || height <= 0)
    {
        return false;
    }
    const std::filesystem::path path = executableDir() / "engine.json";
    nlohmann::json json = nlohmann::json::object();
    {
        JsonFile file(path);
        if (file)
        {
            try
            {
                nlohmann::json read = file.parse();
                if (read.is_object())
                {
                    json = std::move(read);
                }
            }
            catch (const std::exception&)
            {
                // A file that is not a document is replaced by one that is.
            }
        }
    }
    if (!json.contains("window") || !json["window"].is_object())
    {
        json["window"] = nlohmann::json::object();
    }
    json["window"]["width"] = width;
    json["window"]["height"] = height;
    json["window"]["fullscreen"] = fullscreen;

    std::ofstream out(path, std::ios::trunc);
    if (!out)
    {
        logError("engine.json could not be written: the window's settings were not saved");
        return false;
    }
    out << json.dump(2) << '\n';
    return static_cast<bool>(out);
}

const char* graphicsPlatform()
{
#if defined(__EMSCRIPTEN__)
    return "web";
#elif defined(_WIN32)
    return "windows";
#elif defined(__APPLE__)
    return "mac";
#else
    return "linux";
#endif
}

namespace
{

// graphics.platforms.<platform>: the values a platform has of its own go over the project's.
// A block of values (window, lod) is gone over key by key, so a platform that names a width
// keeps the project's title.
void overlayPlatformGraphics(nlohmann::json& graphics, const std::string& platform)
{
    nlohmann::json values;
    const auto platforms = graphics.find("platforms");
    if (platforms != graphics.end() && platforms->is_object())
    {
        const auto own = platforms->find(platform);
        if (own != platforms->end() && own->is_object())
        {
            values = *own;
        }
    }
    graphics.erase("platforms");
    if (!values.is_object())
    {
        return;
    }
    for (auto it = values.begin(); it != values.end(); ++it)
    {
        if (it.key() == "platforms")
        {
            continue;
        }
        nlohmann::json& target = graphics[it.key()];
        if (target.is_object() && it.value().is_object())
        {
            for (auto inner = it.value().begin(); inner != it.value().end(); ++inner)
            {
                target[inner.key()] = inner.value();
            }
        }
        else
        {
            target = it.value();
        }
    }
}

} // namespace

std::string platformGraphicsJson(const std::string& graphicsJson, const std::string& platform)
{
    nlohmann::json graphics = nlohmann::json::parse(graphicsJson, nullptr, false);
    if (!graphics.is_object())
    {
        return "{}";
    }
    overlayPlatformGraphics(graphics, platform);
    return graphics.dump();
}

bool applyProjectGraphics(EngineConfig& config, const std::filesystem::path& projectJsonPath)
{
    return applyProjectGraphics(config, projectJsonPath, graphicsPlatform());
}

bool applyProjectGraphics(EngineConfig& config, const std::filesystem::path& projectJsonPath, const std::string& platform)
{
    mh::JsonFile file(projectJsonPath);
    if (!file)
    {
        return false;
    }

    try
    {
        nlohmann::json json;
        file >> json;
        if (!json.contains("graphics") || !json["graphics"].is_object())
        {
            return false;
        }

        nlohmann::json graphics = json["graphics"];
        overlayPlatformGraphics(graphics, platform);
        if (graphics.contains("renderer") && graphics["renderer"].is_string())
        {
            const std::string raw = graphics["renderer"].get<std::string>();
            config.renderer = rendererFromName(raw);
            // Canonicalize so unknown strings are not kept while enum fell back to OpenGL.
            config.rendererName = canonicalRendererName(config.renderer);
        }

        if (graphics.contains("window") && graphics["window"].is_object())
        {
            const auto& window = graphics["window"];
            if (window.contains("width"))
            {
                if (window["width"].is_number())
                {
                    const int width = window["width"].get<int>();
                    if (width > 0)
                    {
                        config.window.width = width;
                    }
                    else
                    {
                        logError(
                            "project graphics window width must be > 0 (got %d); keeping %d",
                            width,
                            config.window.width);
                    }
                }
                else
                {
                    logError("project graphics window.width must be a number; keeping %d", config.window.width);
                }
            }
            if (window.contains("height"))
            {
                if (window["height"].is_number())
                {
                    const int height = window["height"].get<int>();
                    if (height > 0)
                    {
                        config.window.height = height;
                    }
                    else
                    {
                        logError(
                            "project graphics window height must be > 0 (got %d); keeping %d",
                            height,
                            config.window.height);
                    }
                }
                else
                {
                    logError("project graphics window.height must be a number; keeping %d", config.window.height);
                }
            }
            if (window.contains("title") && window["title"].is_string())
            {
                config.window.title = window["title"].get<std::string>();
            }
            if (window.contains("fullscreen") && window["fullscreen"].is_boolean())
            {
                config.window.fullscreen = window["fullscreen"].get<bool>();
            }
        }

        if (graphics.contains("indirectBounces"))
        {
            if (graphics["indirectBounces"].is_number())
            {
                const double raw = graphics["indirectBounces"].get<double>();
                const int rounded = static_cast<int>(raw >= 0.0 ? raw + 0.5 : raw - 0.5);
                config.indirectBounces = clampIndirectBounces(rounded);
            }
            else
            {
                logError(
                    "project graphics indirectBounces must be a number; keeping %d",
                    config.indirectBounces);
            }
        }

        if (graphics.contains("textureCompression"))
        {
            const std::string mode =
                graphics["textureCompression"].is_string() ? graphics["textureCompression"].get<std::string>() : "";
            if (mode == "bc7")
            {
                config.textureCompression = true;
            }
            else if (mode == "none")
            {
                config.textureCompression = false;
            }
            else
            {
                logError("project graphics textureCompression must be \"none\" or \"bc7\"; keeping none");
                config.textureCompression = false;
            }
        }

        if (graphics.contains("compressedUiSheets"))
        {
            if (graphics["compressedUiSheets"].is_boolean())
            {
                config.compressedUiSheets = graphics["compressedUiSheets"].get<bool>();
            }
            else
            {
                logError("project graphics compressedUiSheets must be true or false; keeping false");
                config.compressedUiSheets = false;
            }
        }

        if (graphics.contains("antiAliasing"))
        {
            const std::string mode =
                graphics["antiAliasing"].is_string() ? graphics["antiAliasing"].get<std::string>() : "";
            if (mode == "taa")
            {
                config.antiAliasing = AntiAliasing::Taa;
            }
            else if (mode == "smaa")
            {
                config.antiAliasing = AntiAliasing::Smaa;
            }
            else if (mode == "off")
            {
                config.antiAliasing = AntiAliasing::Off;
            }
            else
            {
                logError("project graphics antiAliasing must be \"smaa\", \"taa\" or \"off\"; keeping smaa");
                config.antiAliasing = AntiAliasing::Smaa;
            }
        }

        if (graphics.contains("renderScale"))
        {
            if (graphics["renderScale"].is_number())
            {
                config.renderScale = clampRenderScale(graphics["renderScale"].get<float>());
            }
            else
            {
                logError("project graphics renderScale must be a number from 0.5 to 1; keeping 1");
                config.renderScale = 1.f;
            }
        }

        if (graphics.contains("shadowQuality"))
        {
            ShadowQuality quality = ShadowQuality::High;
            if (graphics["shadowQuality"].is_string() &&
                shadowQualityFromText(graphics["shadowQuality"].get<std::string>(), quality))
            {
                config.shadowQuality = quality;
            }
            else
            {
                logError("project graphics shadowQuality must be \"low\", \"medium\" or \"high\"; keeping high");
                config.shadowQuality = ShadowQuality::High;
            }
        }

        if (graphics.contains("lod"))
        {
            if (graphics["lod"].is_object())
            {
                const auto& lod = graphics["lod"];
                LodSettings wanted = config.lod;
                const auto number = [&lod](const char* key, float& out) {
                    if (!lod.contains(key))
                    {
                        return;
                    }
                    if (lod[key].is_number())
                    {
                        out = lod[key].get<float>();
                    }
                    else
                    {
                        logError("project graphics lod.%s must be a number; keeping %g", key, static_cast<double>(out));
                    }
                };
                number("bias", wanted.bias);
                number("animationDistance", wanted.animationDistance);
                number("animationStopDistance", wanted.animationStopDistance);
                if (lod.contains("animation"))
                {
                    const std::string mode = lod["animation"].is_string() ? lod["animation"].get<std::string>() : "";
                    if (mode == "on" || mode == "off")
                    {
                        wanted.animation = mode == "on";
                    }
                    else
                    {
                        logError("project graphics lod.animation must be \"off\" or \"on\"; keeping off");
                        wanted.animation = false;
                    }
                }
                config.lod = sanitizeLod(wanted);
            }
            else
            {
                logError("project graphics lod must be an object; keeping the defaults");
            }
        }

        logInfo(
            "Applied project graphics from %s (renderer=%s %dx%d \"%s\" bounces=%d)",
            pathToUtf8(projectJsonPath).c_str(),
            config.rendererName.c_str(),
            config.window.width,
            config.window.height,
            config.window.title.c_str(),
            config.indirectBounces);
        return true;
    }
    catch (const std::exception& ex)
    {
        logError(
            "Failed to parse project graphics in %s: %s",
            pathToUtf8(projectJsonPath).c_str(),
            ex.what());
        return false;
    }
}

namespace
{

bool normalizeSceneRelative(std::string text, std::string& out)
{
    for (char& c : text)
    {
        if (c == '\\')
        {
            c = '/';
        }
    }
    while (!text.empty() && (text.back() == ' ' || text.back() == '\t' || text.back() == '\r'))
    {
        text.pop_back();
    }
    std::size_t start = 0;
    while (start < text.size() && (text[start] == ' ' || text[start] == '\t'))
    {
        ++start;
    }
    if (start > 0)
    {
        text.erase(0, start);
    }
    if (text.empty() || text.front() == '/' || text.find(':') != std::string::npos)
    {
        return false;
    }
    std::string built;
    std::size_t i = 0;
    while (i < text.size())
    {
        const std::size_t slash = text.find('/', i);
        const std::string part = text.substr(i, slash == std::string::npos ? std::string::npos : slash - i);
        if (part.empty() || part == "." || part == "..")
        {
            return false;
        }
        if (!built.empty())
        {
            built.push_back('/');
        }
        built += part;
        if (slash == std::string::npos)
        {
            break;
        }
        i = slash + 1;
        if (i >= text.size())
        {
            return false;
        }
    }
    out = std::move(built);
    return !out.empty();
}

} // namespace

ProjectSceneList loadProjectScenes(const std::filesystem::path& projectJsonPath)
{
    ProjectSceneList list;
    mh::JsonFile file(projectJsonPath);
    if (!file)
    {
        return list;
    }
    try
    {
        nlohmann::json json;
        file >> json;
        if (!json.contains("scenes") || !json["scenes"].is_array())
        {
            return list;
        }
        list.present = true;
        for (const auto& entry : json["scenes"])
        {
            if (!entry.is_string())
            {
                continue;
            }
            std::string relative;
            if (!normalizeSceneRelative(entry.get<std::string>(), relative))
            {
                continue;
            }
            if (std::find(list.scenes.begin(), list.scenes.end(), relative) == list.scenes.end())
            {
                list.scenes.push_back(std::move(relative));
            }
        }
        if (json.contains("startupScene") && json["startupScene"].is_string())
        {
            std::string relative;
            if (normalizeSceneRelative(json["startupScene"].get<std::string>(), relative)
                && std::find(list.scenes.begin(), list.scenes.end(), relative) != list.scenes.end())
            {
                list.startupScene = std::move(relative);
            }
        }
    }
    catch (const std::exception& ex)
    {
        logError("Failed to parse project scenes in %s: %s", pathToUtf8(projectJsonPath).c_str(), ex.what());
        return ProjectSceneList{};
    }
    return list;
}

bool isSessionScriptId(const std::string& id)
{
    if (id.empty() || id.size() > 63 || id == "RegisterGameBehaviours")
    {
        return false;
    }
    const unsigned char first = static_cast<unsigned char>(id[0]);
    if (!(std::isalpha(first) || id[0] == '_'))
    {
        return false;
    }
    for (const char c : id)
    {
        const unsigned char u = static_cast<unsigned char>(c);
        if (!(std::isalnum(u) || c == '_'))
        {
            return false;
        }
    }
    return true;
}

ProjectSessionScripts loadProjectSessionScripts(const std::filesystem::path& projectJsonPath)
{
    ProjectSessionScripts list;
    mh::JsonFile file(projectJsonPath);
    if (!file)
    {
        return list;
    }
    try
    {
        nlohmann::json json;
        file >> json;
        if (!json.contains("sessionScripts") || !json["sessionScripts"].is_array())
        {
            return list;
        }
        list.present = true;
        for (const auto& entry : json["sessionScripts"])
        {
            if (!entry.is_string())
            {
                continue;
            }
            std::string id = entry.get<std::string>();
            if (!isSessionScriptId(id))
            {
                continue;
            }
            if (std::find(list.scripts.begin(), list.scripts.end(), id) == list.scripts.end())
            {
                list.scripts.push_back(std::move(id));
            }
        }
    }
    catch (const std::exception& ex)
    {
        logError(
            "Failed to parse session scripts in %s: %s",
            pathToUtf8(projectJsonPath).c_str(),
            ex.what());
        return ProjectSessionScripts{};
    }
    return list;
}

namespace
{

bool splashImageExtension(const std::string& path)
{
    const std::size_t dot = path.rfind('.');
    if (dot == std::string::npos || dot + 1 >= path.size())
    {
        return false;
    }
    std::string ext = path.substr(dot);
    for (char& c : ext)
    {
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    }
    return ext == ".png" || ext == ".jpg" || ext == ".jpeg" || ext == ".bmp" || ext == ".tga" || ext == ".tif" ||
           ext == ".tiff";
}

} // namespace

bool normalizeSplashImage(std::string text, std::string& out)
{
    out.clear();
    for (char& c : text)
    {
        if (c == '\\')
        {
            c = '/';
        }
    }
    while (!text.empty() && (text.back() == ' ' || text.back() == '\t' || text.back() == '\r'))
    {
        text.pop_back();
    }
    std::size_t start = 0;
    while (start < text.size() && (text[start] == ' ' || text[start] == '\t'))
    {
        ++start;
    }
    if (start > 0)
    {
        text.erase(0, start);
    }
    if (text.empty())
    {
        return true;
    }
    std::string relative;
    if (!normalizeSceneRelative(text, relative) || !splashImageExtension(relative))
    {
        return false;
    }
    out = std::move(relative);
    return true;
}

int clampSplashSeconds(int seconds)
{
    if (seconds < 1)
    {
        return 1;
    }
    if (seconds > 4)
    {
        return 4;
    }
    return seconds;
}

float clampSplashTransitionSeconds(float seconds)
{
    if (!(seconds > 0.f))
    {
        return 0.f;
    }
    if (seconds > 4.f)
    {
        return 4.f;
    }
    return seconds;
}

float clampSplashSize(float size)
{
    if (!(size > 0.f))
    {
        return 0.f;
    }
    if (size > 1.f)
    {
        return 1.f;
    }
    return size;
}

void splashDrawSize(int frameW, int frameH, int imageW, int imageH, float size, float& outW, float& outH)
{
    const float imageWidth = static_cast<float>(std::max(imageW, 1));
    const float imageHeight = static_cast<float>(std::max(imageH, 1));
    const float fraction = clampSplashSize(size);
    if (fraction <= 0.f)
    {
        outW = imageWidth;
        outH = imageHeight;
        return;
    }
    const float boxW = static_cast<float>(std::max(frameW, 1)) * fraction;
    const float boxH = static_cast<float>(std::max(frameH, 1)) * fraction;
    const float scale = std::min(boxW / imageWidth, boxH / imageHeight);
    outW = imageWidth * scale;
    outH = imageHeight * scale;
}

const char* splashTransitionJsonId(SplashTransition type)
{
    return type == SplashTransition::FadeToBlack ? "fadeToBlack" : "none";
}

namespace
{

float splashFadeSpan(const SplashFade& fade)
{
    if (fade.type != SplashTransition::FadeToBlack)
    {
        return 0.f;
    }
    return clampSplashTransitionSeconds(fade.seconds);
}

SplashFade loadSplashFade(const nlohmann::json& object, const char* label)
{
    SplashFade fade;
    if (!object.is_object())
    {
        logError("project.json splash.%s must be an object", label);
        return fade;
    }
    if (object.contains("type"))
    {
        if (!object["type"].is_string())
        {
            logError("project.json splash.%s.type must be none or fadeToBlack", label);
        }
        else
        {
            const std::string type = toLower(object["type"].get<std::string>());
            if (type == "fadetoblack")
            {
                fade.type = SplashTransition::FadeToBlack;
            }
            else if (type != "none" && !type.empty())
            {
                logError("project.json splash.%s.type must be none or fadeToBlack", label);
            }
        }
    }
    if (object.contains("seconds"))
    {
        if (!object["seconds"].is_number())
        {
            logError("project.json splash.%s.seconds must be a number from 0 to 4", label);
        }
        else
        {
            fade.seconds = clampSplashTransitionSeconds(static_cast<float>(object["seconds"].get<double>()));
        }
    }
    return fade;
}

} // namespace

float splashDuration(const ProjectSplash& splash)
{
    return splashFadeSpan(splash.intro) + static_cast<float>(clampSplashSeconds(splash.seconds)) +
           splashFadeSpan(splash.outro);
}

float splashImageAlpha(const ProjectSplash& splash, float elapsed)
{
    if (!(elapsed > 0.f))
    {
        elapsed = 0.f;
    }
    const float intro = splashFadeSpan(splash.intro);
    if (elapsed < intro)
    {
        return intro > 0.f ? elapsed / intro : 1.f;
    }
    elapsed -= intro;
    const float hold = static_cast<float>(clampSplashSeconds(splash.seconds));
    if (elapsed < hold)
    {
        return 1.f;
    }
    elapsed -= hold;
    const float outro = splashFadeSpan(splash.outro);
    if (!(outro > 0.f))
    {
        return 1.f;
    }
    if (elapsed >= outro)
    {
        return 0.f;
    }
    return 1.f - elapsed / outro;
}

ProjectSplash loadProjectSplash(const std::filesystem::path& projectJsonPath)
{
    ProjectSplash splash;
    mh::JsonFile file(projectJsonPath);
    if (!file)
    {
        return splash;
    }
    try
    {
        nlohmann::json json;
        file >> json;
        if (!json.contains("splash"))
        {
            return splash;
        }
        if (!json["splash"].is_object())
        {
            logError("project.json splash must be an object");
            return splash;
        }
        splash.present = true;
        const auto& object = json["splash"];
        if (object.contains("image"))
        {
            if (!object["image"].is_string())
            {
                logError("project.json splash.image must be a string");
            }
            else
            {
                std::string image;
                const std::string raw = object["image"].get<std::string>();
                if (!normalizeSplashImage(raw, image))
                {
                    logError("Splash image '%s' is not a project image path", raw.c_str());
                }
                splash.image = std::move(image);
            }
        }
        if (object.contains("seconds"))
        {
            if (!object["seconds"].is_number())
            {
                logError("project.json splash.seconds must be a number from 1 to 4");
            }
            else
            {
                splash.seconds = clampSplashSeconds(
                    static_cast<int>(std::lround(object["seconds"].get<double>())));
            }
        }
        if (object.contains("size"))
        {
            if (!object["size"].is_number())
            {
                logError("project.json splash.size must be a number from 0 to 1");
            }
            else
            {
                splash.size = clampSplashSize(static_cast<float>(object["size"].get<double>()));
            }
        }
        if (object.contains("intro"))
        {
            splash.intro = loadSplashFade(object["intro"], "intro");
        }
        if (object.contains("outro"))
        {
            splash.outro = loadSplashFade(object["outro"], "outro");
        }
    }
    catch (const std::exception& ex)
    {
        logError("Failed to parse project splash in %s: %s", pathToUtf8(projectJsonPath).c_str(), ex.what());
        return ProjectSplash{};
    }
    return splash;
}

} // namespace mh
