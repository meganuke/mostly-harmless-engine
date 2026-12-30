#include "ProjectLibrary.h"

#include "ProjectFolder.h"

#include "MostlyHarmless/Config.h"
#include "MostlyHarmless/Localization.h"
#include "MostlyHarmless/Log.h"
#include "MostlyHarmless/Material.h"
#include "MostlyHarmless/Paths.h"
#include "MostlyHarmless/PhysicsWorld.h"
#include "MostlyHarmless/VisualStyle.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <fstream>
#include <stdexcept>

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

std::string ProjectLibrary::sanitizeId(std::string stem)
{
    for (char& c : stem)
    {
        if (!std::isalnum(static_cast<unsigned char>(c)) && c != '_')
        {
            c = '_';
        }
    }
    if (stem.empty())
    {
        stem = "asset";
    }
    if (std::isdigit(static_cast<unsigned char>(stem.front())))
    {
        stem = "a_" + stem;
    }
    return stem;
}

bool isGraphicsPlatform(const std::string& name)
{
    return name == "windows" || name == "mac" || name == "linux" || name == "web";
}

bool validMaxTextureSize(int size)
{
    return size == 0 || (size >= 16 && size <= 16384);
}

bool ProjectPlatformGraphics::empty() const
{
    const nlohmann::json values = nlohmann::json::parse(own, nullptr, false);
    return !values.is_object() || values.empty();
}

namespace
{

// A whole number of pixels, written as 2048 or as 2048.0.
bool wholeTextureSize(const nlohmann::json& value, int& size)
{
    if (!value.is_number())
    {
        return false;
    }
    const double number = value.get<double>();
    if (!(number >= 0.0 && number <= 16384.0) || std::floor(number) != number)
    {
        return false;
    }
    size = static_cast<int>(number);
    return validMaxTextureSize(size);
}

// Puts `from` over `into`: a value takes the place of the one there and null takes it out.
// The two blocks of values are gone over key by key, and one left with nothing goes.
void putOver(nlohmann::json& into, const nlohmann::json& from)
{
    for (auto it = from.begin(); it != from.end(); ++it)
    {
        const std::string& key = it.key();
        if (it.value().is_null())
        {
            into.erase(key);
        }
        else if ((key == "window" || key == "lod") && it.value().is_object())
        {
            nlohmann::json block = into.contains(key) && into[key].is_object() ? into[key] : nlohmann::json::object();
            for (auto part = it.value().begin(); part != it.value().end(); ++part)
            {
                if (part.value().is_null())
                {
                    block.erase(part.key());
                }
                else
                {
                    block[part.key()] = part.value();
                }
            }
            if (block.empty())
            {
                into.erase(key);
            }
            else
            {
                into[key] = std::move(block);
            }
        }
        else
        {
            into[key] = it.value();
        }
    }
}

// A platform's block as project.json has it, in two: what the editor takes of it, and what
// it leaves as it is written. Each value is judged alone, so one that is refused does not
// take the others with it.
void splitPlatformGraphics(const std::string& platform, const nlohmann::json& block, nlohmann::json& own, nlohmann::json& unread)
{
    own = nlohmann::json::object();
    unread = nlohmann::json::object();
    const auto taken = [&](const nlohmann::json& one, const std::string& where) {
        std::string error;
        if (checkPlatformGraphics(platform, one.dump(), error))
        {
            return true;
        }
        mh::logError(
            "project.json graphics.platforms.%s.%s is left as it is written, and the editor does not go by it: %s", platform.c_str(),
            where.c_str(), error.c_str());
        return false;
    };
    for (auto it = block.begin(); it != block.end(); ++it)
    {
        const std::string& key = it.key();
        if ((key == "window" || key == "lod") && it.value().is_object())
        {
            for (auto part = it.value().begin(); part != it.value().end(); ++part)
            {
                nlohmann::json one = nlohmann::json::object();
                one[key][part.key()] = part.value();
                (taken(one, key + "." + part.key()) ? own : unread)[key][part.key()] = part.value();
            }
            continue;
        }
        nlohmann::json one = nlohmann::json::object();
        one[key] = it.value();
        (taken(one, key) ? own : unread)[key] = it.value();
    }
}

} // namespace

std::string mergedPlatformGraphics(const std::string& own, const std::string& given)
{
    nlohmann::json merged = nlohmann::json::parse(own, nullptr, false);
    if (!merged.is_object())
    {
        merged = nlohmann::json::object();
    }
    const nlohmann::json values = nlohmann::json::parse(given, nullptr, false);
    if (values.is_object())
    {
        putOver(merged, values);
    }
    return merged.dump();
}

bool checkPlatformGraphics(const std::string& platform, const std::string& own, std::string& error)
{
    error.clear();
    if (!isGraphicsPlatform(platform))
    {
        error = "\"" + platform + "\" is not a platform: \"windows\", \"mac\", \"linux\" or \"web\"";
        return false;
    }
    const nlohmann::json values = nlohmann::json::parse(own, nullptr, false);
    if (!values.is_object())
    {
        error = "what a platform has of its own is an object";
        return false;
    }
    const auto oneOf = [&](const nlohmann::json& value, std::initializer_list<const char*> names) {
        if (!value.is_string())
        {
            return false;
        }
        const std::string text = value.get<std::string>();
        return std::any_of(names.begin(), names.end(), [&](const char* name) { return text == name; });
    };
    for (auto it = values.begin(); it != values.end(); ++it)
    {
        const std::string& key = it.key();
        const nlohmann::json& value = it.value();
        if (key == "renderer")
        {
            // The page of a web package always draws with WebGPU.
            if (platform == "web")
            {
                error = "renderer: the web draws with WebGPU, and has no renderer of its own to choose";
                return false;
            }
            if (!oneOf(value, {"opengl", "vulkan", "webgpu"}))
            {
                error = "renderer must be \"opengl\", \"vulkan\" or \"webgpu\"";
                return false;
            }
        }
        else if (key == "window")
        {
            if (!value.is_object())
            {
                error = "window must be an object";
                return false;
            }
            for (auto part = value.begin(); part != value.end(); ++part)
            {
                if (part.key() == "width" || part.key() == "height")
                {
                    if (!part.value().is_number_integer() || part.value().get<long long>() < 1 || part.value().get<long long>() > 16384)
                    {
                        error = "window." + part.key() + " must be a whole number from 1 to 16384";
                        return false;
                    }
                }
                else if (part.key() == "fullscreen")
                {
                    if (!part.value().is_boolean())
                    {
                        error = "window.fullscreen must be true or false";
                        return false;
                    }
                }
                else
                {
                    // The title is the game's, on every platform.
                    error = "window." + part.key() + " is not a value a platform has of its own";
                    return false;
                }
            }
        }
        else if (key == "indirectBounces" || key == "renderScale")
        {
            if (!value.is_number())
            {
                error = key + " must be a number";
                return false;
            }
        }
        else if (key == "textureCompression")
        {
            if (!oneOf(value, {"none", "bc7"}))
            {
                error = "textureCompression must be \"none\" or \"bc7\"";
                return false;
            }
        }
        else if (key == "maxTextureSize")
        {
            int size = 0;
            if (!wholeTextureSize(value, size))
            {
                error = "maxTextureSize must be 0 or a whole number from 16 to 16384";
                return false;
            }
        }
        else if (key == "compressedUiSheets")
        {
            if (!value.is_boolean())
            {
                error = "compressedUiSheets must be true or false";
                return false;
            }
        }
        else if (key == "antiAliasing")
        {
            if (!oneOf(value, {"smaa", "taa", "off"}))
            {
                error = "antiAliasing must be \"smaa\", \"taa\" or \"off\"";
                return false;
            }
        }
        else if (key == "shadowQuality")
        {
            if (!oneOf(value, {"low", "medium", "high"}))
            {
                error = "shadowQuality must be \"low\", \"medium\" or \"high\"";
                return false;
            }
        }
        else if (key == "lod")
        {
            if (!value.is_object())
            {
                error = "lod must be an object";
                return false;
            }
            for (auto part = value.begin(); part != value.end(); ++part)
            {
                const bool number = part.key() == "bias" || part.key() == "animationDistance" || part.key() == "animationStopDistance";
                if (number ? !part.value().is_number() : !(part.key() == "animation" && oneOf(part.value(), {"on", "off"})))
                {
                    error = "lod." + part.key() + (number ? " must be a number" : " is not \"animation\": \"on\" or \"off\"");
                    return false;
                }
            }
        }
        else
        {
            error = key + " is not a value a platform has of its own";
            return false;
        }
    }
    return true;
}

// A "graphics" block read into its values. Throws, with what is wrong, for a value of the
// wrong kind. What a platform has of its own is checked apart, value by value: one that is
// refused is kept as it is written (ProjectPlatformGraphics::unread), with the reason in the
// log, and the rest is read.
static ProjectGraphics parseGraphics(const nlohmann::json& graphics)
{
    ProjectGraphics parsed;
    parsed.present = true;
    if (graphics.contains("renderer"))
    {
        if (!graphics["renderer"].is_string())
        {
            throw std::runtime_error("graphics.renderer must be a string");
        }
        parsed.renderer = graphics["renderer"].get<std::string>();
    }
    if (graphics.contains("window") && graphics["window"].is_object())
    {
        const auto& window = graphics["window"];
        if (window.contains("width"))
        {
            if (!window["width"].is_number())
            {
                throw std::runtime_error("graphics.window.width must be a number");
            }
            parsed.width = window["width"].get<int>();
        }
        if (window.contains("height"))
        {
            if (!window["height"].is_number())
            {
                throw std::runtime_error("graphics.window.height must be a number");
            }
            parsed.height = window["height"].get<int>();
        }
        if (window.contains("title"))
        {
            if (!window["title"].is_string())
            {
                throw std::runtime_error("graphics.window.title must be a string");
            }
            parsed.title = window["title"].get<std::string>();
        }
        if (window.contains("fullscreen"))
        {
            if (!window["fullscreen"].is_boolean())
            {
                throw std::runtime_error("graphics.window.fullscreen must be true or false");
            }
            parsed.fullscreen = window["fullscreen"].get<bool>();
        }
    }
    if (graphics.contains("indirectBounces"))
    {
        if (!graphics["indirectBounces"].is_number())
        {
            throw std::runtime_error("graphics.indirectBounces must be a number");
        }
        const double raw = graphics["indirectBounces"].get<double>();
        const int rounded = static_cast<int>(raw >= 0.0 ? raw + 0.5 : raw - 0.5);
        parsed.indirectBounces = mh::clampIndirectBounces(rounded);
    }
    if (graphics.contains("textureCompression"))
    {
        if (!graphics["textureCompression"].is_string())
        {
            throw std::runtime_error("graphics.textureCompression must be \"none\" or \"bc7\"");
        }
        const std::string mode = graphics["textureCompression"].get<std::string>();
        if (mode != "none" && mode != "bc7")
        {
            throw std::runtime_error("graphics.textureCompression must be \"none\" or \"bc7\"");
        }
        parsed.textureCompression = mode;
    }
    if (graphics.contains("compressedUiSheets"))
    {
        if (!graphics["compressedUiSheets"].is_boolean())
        {
            throw std::runtime_error("graphics.compressedUiSheets must be true or false");
        }
        parsed.compressedUiSheets = graphics["compressedUiSheets"].get<bool>();
    }
    if (graphics.contains("normalMapCompression"))
    {
        if (!graphics["normalMapCompression"].is_string())
        {
            throw std::runtime_error("graphics.normalMapCompression must be \"bc7\" or \"bc5\"");
        }
        const std::string mode = graphics["normalMapCompression"].get<std::string>();
        if (mode != "bc7" && mode != "bc5")
        {
            throw std::runtime_error("graphics.normalMapCompression must be \"bc7\" or \"bc5\"");
        }
        parsed.normalMapCompression = mode;
    }
    if (graphics.contains("antiAliasing"))
    {
        if (!graphics["antiAliasing"].is_string())
        {
            throw std::runtime_error("graphics.antiAliasing must be \"smaa\", \"taa\" or \"off\"");
        }
        const std::string mode = graphics["antiAliasing"].get<std::string>();
        if (mode != "smaa" && mode != "taa" && mode != "off")
        {
            throw std::runtime_error("graphics.antiAliasing must be \"smaa\", \"taa\" or \"off\"");
        }
        parsed.antiAliasing = mode;
    }
    if (graphics.contains("renderScale"))
    {
        if (!graphics["renderScale"].is_number())
        {
            throw std::runtime_error("graphics.renderScale must be a number from 0.5 to 1");
        }
        parsed.renderScale = mh::clampRenderScale(graphics["renderScale"].get<float>());
    }
    if (graphics.contains("shadowQuality"))
    {
        mh::ShadowQuality quality = mh::ShadowQuality::High;
        if (!graphics["shadowQuality"].is_string() ||
            !mh::shadowQualityFromText(graphics["shadowQuality"].get<std::string>(), quality))
        {
            throw std::runtime_error("graphics.shadowQuality must be \"low\", \"medium\" or \"high\"");
        }
        parsed.shadowQuality = mh::shadowQualityText(quality);
    }
    if (graphics.contains("lod"))
    {
        const auto& lod = graphics["lod"];
        if (!lod.is_object())
        {
            throw std::runtime_error("graphics.lod must be an object");
        }
        const auto number = [&lod](const char* key, float& out) {
            if (!lod.contains(key))
            {
                return;
            }
            if (!lod[key].is_number())
            {
                throw std::runtime_error(std::string("graphics.lod.") + key + " must be a number");
            }
            out = lod[key].get<float>();
        };
        number("bias", parsed.lod.bias);
        number("animationDistance", parsed.lod.animationDistance);
        number("animationStopDistance", parsed.lod.animationStopDistance);
        if (lod.contains("animation"))
        {
            const std::string mode = lod["animation"].is_string() ? lod["animation"].get<std::string>() : "";
            if (mode != "on" && mode != "off")
            {
                throw std::runtime_error("graphics.lod.animation must be \"off\" or \"on\"");
            }
            parsed.lod.animation = mode == "on";
        }
        parsed.lod = mh::sanitizeLod(parsed.lod);
    }
    // A limit that cannot be read is no limit, and the rest of the block is kept: it is not
    // a reason to forget the renderer and the window.
    if (graphics.contains("maxTextureSize") && !wholeTextureSize(graphics["maxTextureSize"], parsed.maxTextureSize))
    {
        parsed.maxTextureSize = 0;
        mh::logError("project.json graphics.maxTextureSize must be 0 or a whole number from 16 to 16384: no limit is read");
    }
    if (graphics.contains("platforms") && graphics["platforms"].is_object())
    {
        nlohmann::json others = nlohmann::json::object();
        for (auto it = graphics["platforms"].begin(); it != graphics["platforms"].end(); ++it)
        {
            if (!isGraphicsPlatform(it.key()) || !it.value().is_object())
            {
                mh::logError(
                    "project.json graphics.platforms.%s is left as it is written: %s", it.key().c_str(),
                    isGraphicsPlatform(it.key()) ? "what a platform has of its own is an object"
                                                 : "it is not a platform (\"windows\", \"mac\", \"linux\" or \"web\")");
                others[it.key()] = it.value();
                continue;
            }
            nlohmann::json own;
            nlohmann::json unread;
            splitPlatformGraphics(it.key(), it.value(), own, unread);
            if (own.empty() && unread.empty())
            {
                continue;
            }
            ProjectPlatformGraphics& kept = parsed.platforms[it.key()];
            kept.own = own.empty() ? std::string() : own.dump();
            kept.unread = unread.empty() ? std::string() : unread.dump();
        }
        if (!others.empty())
        {
            parsed.otherPlatforms = others.dump();
        }
    }
    return parsed;
}

// The values of a "graphics" block as project.json has them. `asWritten`: with what the
// file had under "platforms" that the editor does not take, as it was. Without it, only what
// the editor goes by.
static nlohmann::json writeGraphics(const ProjectGraphics& from, bool asWritten = true)
{
    nlohmann::json graphics = nlohmann::json::object();
    graphics["renderer"] = from.renderer;
    graphics["window"] = nlohmann::json::object();
    graphics["window"]["width"] = from.width;
    graphics["window"]["height"] = from.height;
    graphics["window"]["title"] = from.title;
    // Omitted while it is false, so older projects save unchanged.
    if (from.fullscreen)
    {
        graphics["window"]["fullscreen"] = true;
    }
    graphics["indirectBounces"] = mh::clampIndirectBounces(from.indirectBounces);
    // Omitted while it is none, so older projects save unchanged.
    if (from.textureCompression == "bc7")
    {
        graphics["textureCompression"] = "bc7";
    }
    // Omitted while it is off, for the same reason.
    if (from.compressedUiSheets)
    {
        graphics["compressedUiSheets"] = true;
    }
    // Omitted while it is bc7, for the same reason.
    if (from.normalMapCompression == "bc5")
    {
        graphics["normalMapCompression"] = "bc5";
    }
    // Omitted while it is smaa, for the same reason.
    if (from.antiAliasing == "taa" || from.antiAliasing == "off")
    {
        graphics["antiAliasing"] = from.antiAliasing;
    }
    // Omitted while it is 1. Two decimals: what the slider shows.
    if (mh::clampRenderScale(from.renderScale) < 0.995f)
    {
        const float scale = mh::clampRenderScale(from.renderScale);
        graphics["renderScale"] = std::round(static_cast<double>(scale) * 100.0) / 100.0;
    }
    // Omitted while it is high.
    if (from.shadowQuality == "low" || from.shadowQuality == "medium")
    {
        graphics["shadowQuality"] = from.shadowQuality;
    }
    // Omitted while it is the engine's defaults. Two decimals for the bias and whole
    // metres for the distances: what the panel shows.
    {
        const mh::LodSettings lod = mh::sanitizeLod(from.lod);
        const mh::LodSettings defaults;
        const bool biased = std::fabs(lod.bias - defaults.bias) > 0.004f;
        if (biased || lod.animation)
        {
            nlohmann::json block = nlohmann::json::object();
            if (biased)
            {
                block["bias"] = std::round(static_cast<double>(lod.bias) * 100.0) / 100.0;
            }
            if (lod.animation)
            {
                block["animation"] = "on";
                block["animationDistance"] = std::round(static_cast<double>(lod.animationDistance));
                block["animationStopDistance"] = std::round(static_cast<double>(lod.animationStopDistance));
            }
            graphics["lod"] = std::move(block);
        }
    }
    // Omitted while there is no limit.
    if (from.maxTextureSize > 0 && validMaxTextureSize(from.maxTextureSize))
    {
        graphics["maxTextureSize"] = from.maxTextureSize;
    }
    // Only what a platform has of its own.
    nlohmann::json platforms = nlohmann::json::object();
    if (asWritten)
    {
        const nlohmann::json others = nlohmann::json::parse(from.otherPlatforms, nullptr, false);
        if (others.is_object())
        {
            platforms = others;
        }
    }
    for (const auto& entry : from.platforms)
    {
        std::string error;
        // What the editor does not take, as it was written, under what it does.
        nlohmann::json block = asWritten ? nlohmann::json::parse(entry.second.unread, nullptr, false) : nlohmann::json();
        if (!block.is_object())
        {
            block = nlohmann::json::object();
        }
        const nlohmann::json own = nlohmann::json::parse(entry.second.own, nullptr, false);
        if (own.is_object() && !own.empty() && checkPlatformGraphics(entry.first, entry.second.own, error))
        {
            putOver(block, own);
        }
        if (!block.empty())
        {
            platforms[entry.first] = std::move(block);
        }
    }
    if (!platforms.empty())
    {
        graphics["platforms"] = std::move(platforms);
    }
    return graphics;
}

ProjectGraphics ProjectGraphics::forPlatform(const std::string& platform) const
{
    // As the game reads the block: the engine's own way of putting one over the other.
    ProjectGraphics merged = *this;
    try
    {
        // Of the platform's block, only what the editor takes: a value it refuses is not
        // one to judge the whole of the graphics by.
        merged = parseGraphics(nlohmann::json::parse(mh::platformGraphicsJson(writeGraphics(*this, false).dump(), platform)));
    }
    catch (const std::exception&)
    {
    }
    merged.present = present;
    merged.platforms.clear();
    merged.otherPlatforms.clear();
    return merged;
}

bool ProjectLibrary::load(const std::filesystem::path& path)
{
    std::ifstream file(path);
    if (!file)
    {
        // There and not to be opened now (another program has it, or it may not be read):
        // not a project with no library. Taken for one, it would be written over, empty.
        std::error_code existsEc;
        if (std::filesystem::exists(path, existsEc) || existsEc)
        {
            mh::logError("project.json is there and could not be opened: %s", mh::pathToUtf8(path).c_str());
            return false;
        }
        // Missing file: start an empty catalog and write it. A parse failure must not
        // get here — that path leaves the in-memory library pointed at the previous file.
        m_path = path;
        m_assets.clear();
        m_graphics = ProjectGraphics{};
        m_build = ProjectBuildSettings{};
        m_splash = mh::ProjectSplash{};
        m_physicsPresent = false;
        m_physics = mh::defaultCollisionLayers();
        mh::setCollisionLayers(m_physics);
        m_executablePresent = false;
        m_executable.clear();
        m_scenesPresent = false;
        m_scenes.clear();
        m_startupScene.clear();
        m_sessionScriptsPresent = false;
        m_sessionScripts.clear();
        m_defaultLanguage.clear();
        return save();
    }

    nlohmann::json json;
    try
    {
        file >> json;
    }
    catch (const std::exception& ex)
    {
        mh::logError("Failed to parse project.json: %s", ex.what());
        return false;
    }

    m_path = path;
    m_assets.clear();
    m_graphics = ProjectGraphics{};
    m_build = ProjectBuildSettings{};
    m_splash = mh::ProjectSplash{};
    m_physicsPresent = false;
    m_physics = mh::defaultCollisionLayers();
    m_executablePresent = false;
    m_executable.clear();
    m_scenesPresent = false;
    m_scenes.clear();
    m_startupScene.clear();
    m_sessionScriptsPresent = false;
    m_sessionScripts.clear();
    file.close();
    m_splash = mh::loadProjectSplash(path);
    m_defaultLanguage = mh::loadProjectDefaultLanguage(path);
    const mh::ProjectPhysics physics = mh::loadProjectPhysics(path);
    m_physicsPresent = physics.present;
    m_physics = physics.layers;
    m_physicsMaxBodies = physics.maxBodies;
    mh::setCollisionLayers(m_physics);
    mh::PhysicsWorld::setCapacity(m_physicsMaxBodies);
    const mh::ProjectSessionScripts sessionScripts = mh::loadProjectSessionScripts(path);
    m_sessionScriptsPresent = sessionScripts.present;
    m_sessionScripts = sessionScripts.scripts;
    if (json.contains("scenes") && json["scenes"].is_array())
    {
        m_scenesPresent = true;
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
            if (std::find(m_scenes.begin(), m_scenes.end(), relative) == m_scenes.end())
            {
                m_scenes.push_back(std::move(relative));
            }
        }
    }
    if (json.contains("executable") && json["executable"].is_string())
    {
        const std::string raw = json["executable"].get<std::string>();
        std::string stem;
        std::string stemError;
        if (normalizeExecutableStem(raw, stem, stemError))
        {
            m_executable = std::move(stem);
            m_executablePresent = true;
        }
        else if (!raw.empty())
        {
            m_executable = raw;
            m_executablePresent = true;
        }
    }
    if (json.contains("build") && json["build"].is_object())
    {
        try
        {
            const auto& build = json["build"];
            ProjectBuildSettings parsed;
            parsed.present = true;
            auto readString = [](const nlohmann::json& object, const char* key, std::string& out) {
                if (!object.contains(key))
                {
                    return;
                }
                if (!object[key].is_string())
                {
                    throw std::runtime_error(std::string("build.") + key + " must be a string");
                }
                out = object[key].get<std::string>();
            };
            if (build.contains("windows"))
            {
                if (!build["windows"].is_object())
                {
                    throw std::runtime_error("build.windows must be an object");
                }
                readString(build["windows"], "icon", parsed.windowsIcon);
                readString(build["windows"], "version", parsed.windowsVersion);
            }
            if (build.contains("web"))
            {
                if (!build["web"].is_object())
                {
                    throw std::runtime_error("build.web must be an object");
                }
                readString(build["web"], "title", parsed.webTitle);
                readString(build["web"], "icon", parsed.webIcon);
                readString(build["web"], "version", parsed.webVersion);
            }
            if (build.contains("packPerScene"))
            {
                if (!build["packPerScene"].is_boolean())
                {
                    throw std::runtime_error("build.packPerScene must be true or false");
                }
                parsed.packPerScene = build["packPerScene"].get<bool>();
            }
            m_build = std::move(parsed);
        }
        catch (const std::exception& ex)
        {
            mh::logError("Failed to parse project.json build: %s", ex.what());
            m_build = ProjectBuildSettings{};
        }
    }
    if (json.contains("startupScene") && json["startupScene"].is_string())
    {
        std::string relative;
        if (normalizeSceneRelative(json["startupScene"].get<std::string>(), relative)
            && std::find(m_scenes.begin(), m_scenes.end(), relative) != m_scenes.end())
        {
            m_startupScene = std::move(relative);
        }
    }
    if (json.contains("graphics") && json["graphics"].is_object())
    {
        // Guard typed reads: wrong JSON types throw type_error and must not abort load.
        try
        {
            m_graphics = parseGraphics(json["graphics"]);
        }
        catch (const std::exception& ex)
        {
            mh::logError("Failed to parse project.json graphics: %s", ex.what());
            m_graphics = ProjectGraphics{};
        }
    }

    if (!json.contains("assets") || !json["assets"].is_array())
    {
        return true;
    }

    for (const auto& entry : json["assets"])
    {
        LibraryAsset asset;
        asset.id = entry.value("id", "");
        asset.type = entry.value("type", "");
        asset.file = entry.value("file", "");
        asset.shader = entry.value("shader", "");
        asset.name = entry.value("name", asset.id);
        asset.source = entry.value("source", "");
        asset.axis = entry.value("axis", "");
        asset.colorSpace = entry.value("colorSpace", "");
        asset.directXNormal = entry.value("directXNormal", false);
        asset.materialId = entry.value("materialId", "");
        asset.sharedMaterial = entry.value("sharedMaterial", false);
        if (asset.type == "mesh")
        {
            asset.importScale = entry.value("importScale", 1.f);
            if (!(asset.importScale > 0.f))
            {
                asset.importScale = 1.f;
            }
            asset.virtualGeometry = entry.value("virtual", false);
            asset.vertexColors = entry.value("vertexColors", true);
            asset.sourceNode = entry.value("sourceNode", "");
            asset.sourceMaterial = entry.value("sourceMaterial", -1);
            if (entry.contains("materialIds") && entry["materialIds"].is_array())
            {
                for (const auto& idJson : entry["materialIds"])
                {
                    if (idJson.is_string())
                    {
                        const std::string id = idJson.get<std::string>();
                        if (!id.empty())
                        {
                            asset.materialIds.push_back(id);
                        }
                    }
                }
            }
            if (asset.sourceMaterial < 0)
            {
                asset.sourceMaterial = -1;
            }
        }
        if (entry.contains("textures") && entry["textures"].is_object())
        {
            for (auto it = entry["textures"].begin(); it != entry["textures"].end(); ++it)
            {
                if (it.value().is_string())
                {
                    asset.textures[it.key()] = it.value().get<std::string>();
                }
            }
        }
        auto readStringMap = [&](const char* key, std::map<std::string, std::string>& out) {
            if (!entry.contains(key) || !entry[key].is_object())
            {
                return;
            }
            for (auto it = entry[key].begin(); it != entry[key].end(); ++it)
            {
                if (it.value().is_string())
                {
                    out[it.key()] = it.value().get<std::string>();
                }
            }
        };
        readStringMap("textureSources", asset.textureSources);
        readStringMap("textureColorSpaces", asset.textureColorSpaces);
        if (entry.contains("textureDirectX") && entry["textureDirectX"].is_object())
        {
            for (auto it = entry["textureDirectX"].begin(); it != entry["textureDirectX"].end(); ++it)
            {
                if (it.value().is_boolean() && it.value().get<bool>())
                {
                    asset.textureDirectX[it.key()] = true;
                }
            }
        }
        if (asset.type == "material")
        {
            asset.metallic = entry.value("metallic", 0.f);
            asset.roughness = entry.value("roughness", 0.5f);
            auto readColor = [&](const char* key, float* out) {
                if (!entry.contains(key) || !entry[key].is_array() || entry[key].size() < 3)
                {
                    return false;
                }
                for (int i = 0; i < 3; ++i)
                {
                    if (!entry[key][i].is_number())
                    {
                        return false;
                    }
                    out[i] = entry[key][i].get<float>();
                }
                return true;
            };
            if (!readColor("albedoColor", asset.albedoColor))
            {
                readColor("color", asset.albedoColor);
            }
            readColor("emissive", asset.emissiveColor);
            asset.emissiveIntensity =
                std::clamp(entry.value("emissiveIntensity", 0.f), 0.f, 16.f);
            if (entry.contains("transparent") && entry["transparent"].is_boolean())
            {
                asset.transparent = entry["transparent"].get<bool>();
            }
            if (entry.contains("opacity") && entry["opacity"].is_number())
            {
                asset.opacity = std::clamp(entry["opacity"].get<float>(), 0.f, 1.f);
            }
            if (entry.contains("cutout") && entry["cutout"].is_boolean())
            {
                asset.cutout = entry["cutout"].get<bool>();
            }
            if (entry.contains("alphaCutoff") && entry["alphaCutoff"].is_number())
            {
                asset.alphaCutoff = std::clamp(entry["alphaCutoff"].get<float>(), 0.f, 1.f);
            }
            if (entry.contains("doubleSided") && entry["doubleSided"].is_boolean())
            {
                asset.doubleSided = entry["doubleSided"].get<bool>();
            }
            // The material's setters hold both to 0..1; a NaN becomes 0 there.
            if (entry.contains("faceShade") && entry["faceShade"].is_number())
            {
                asset.faceShade = std::clamp(entry["faceShade"].get<float>(), 0.f, 1.f);
            }
            if (entry.contains("faceFlat") && entry["faceFlat"].is_number())
            {
                asset.faceFlat = std::clamp(entry["faceFlat"].get<float>(), 0.f, 1.f);
            }
            if (entry.contains("lineWidth") && entry["lineWidth"].is_number())
            {
                asset.lineWidth =
                    std::clamp(entry["lineWidth"].get<float>(), 0.f, mh::Material::kMaterialLineWidthMax);
            }
        }
        if (entry.contains("parts") && entry["parts"].is_array())
        {
            for (const auto& partJson : entry["parts"])
            {
                if (!partJson.is_object())
                {
                    continue;
                }
                LibraryPart part;
                part.name = partJson.value("name", "");
                part.parent = partJson.value("parent", -1);
                part.meshId = partJson.value("meshId", "");
                part.meshFile = partJson.value("meshFile", "");
                part.materialId = partJson.value("materialId", "");
                part.sourceNode = partJson.value("sourceNode", "");
                part.sourceMaterial = partJson.value("sourceMaterial", -1);
                if (part.sourceMaterial < 0)
                {
                    part.sourceMaterial = -1;
                }
                auto readFloats = [&](const char* key, float* out, int count) {
                    if (!partJson.contains(key) || !partJson[key].is_array() ||
                        static_cast<int>(partJson[key].size()) < count)
                    {
                        return;
                    }
                    for (int i = 0; i < count; ++i)
                    {
                        if (partJson[key][i].is_number())
                        {
                            out[i] = partJson[key][i].get<float>();
                        }
                    }
                };
                readFloats("position", part.position, 3);
                readFloats("rotation", part.rotation, 4);
                readFloats("scale", part.scale, 3);
                if (part.name.empty() && part.meshId.empty())
                {
                    continue;
                }
                asset.parts.push_back(std::move(part));
            }
        }
        if (!asset.id.empty() && !asset.type.empty())
        {
            m_assets.push_back(std::move(asset));
        }
    }
    return true;
}

bool ProjectLibrary::save() const
{
    if (m_path.empty())
    {
        return false;
    }

    nlohmann::json json;
    if (m_executablePresent)
    {
        json["executable"] = m_executable;
    }
    if (m_build.present)
    {
        nlohmann::json build = nlohmann::json::object();
        auto writeTarget = [](nlohmann::json& object, const char* key, const std::string& value) {
            if (!value.empty())
            {
                object[key] = value;
            }
        };
        nlohmann::json windows = nlohmann::json::object();
        writeTarget(windows, "icon", m_build.windowsIcon);
        writeTarget(windows, "version", m_build.windowsVersion);
        if (!windows.empty())
        {
            build["windows"] = std::move(windows);
        }
        nlohmann::json web = nlohmann::json::object();
        writeTarget(web, "title", m_build.webTitle);
        writeTarget(web, "icon", m_build.webIcon);
        writeTarget(web, "version", m_build.webVersion);
        if (!web.empty())
        {
            build["web"] = std::move(web);
        }
        if (m_build.packPerScene)
        {
            build["packPerScene"] = true;
        }
        if (!build.empty())
        {
            json["build"] = std::move(build);
        }
    }
    if (m_graphics.present)
    {
        json["graphics"] = writeGraphics(m_graphics);
    }
    if (m_splash.present)
    {
        nlohmann::json splash = nlohmann::json::object();
        if (!m_splash.image.empty())
        {
            splash["image"] = m_splash.image;
        }
        splash["seconds"] = m_splash.seconds;
        if (m_splash.size > 0.f)
        {
            splash["size"] = m_splash.size;
        }
        auto writeFade = [](const mh::SplashFade& fade) {
            nlohmann::json object = nlohmann::json::object();
            object["type"] = mh::splashTransitionJsonId(fade.type);
            object["seconds"] = fade.seconds;
            return object;
        };
        splash["intro"] = writeFade(m_splash.intro);
        splash["outro"] = writeFade(m_splash.outro);
        json["splash"] = std::move(splash);
    }
    if (m_scenesPresent)
    {
        json["scenes"] = nlohmann::json::array();
        for (const std::string& scene : m_scenes)
        {
            json["scenes"].push_back(scene);
        }
        if (!m_startupScene.empty())
        {
            json["startupScene"] = m_startupScene;
        }
    }
    if (m_sessionScriptsPresent)
    {
        json["sessionScripts"] = nlohmann::json::array();
        for (const std::string& script : m_sessionScripts)
        {
            json["sessionScripts"].push_back(script);
        }
    }
    if (m_physicsPresent)
    {
        // The layers are this panel's; the project's own count of bodies is kept with them.
        nlohmann::json physics = nlohmann::json::parse(mh::collisionLayersToPhysicsJson(m_physics));
        if (m_physicsMaxBodies != 4096)
        {
            physics["maxBodies"] = m_physicsMaxBodies;
        }
        json["physics"] = std::move(physics);
    }
    if (!m_defaultLanguage.empty())
    {
        json["localization"] = nlohmann::json{{"defaultLanguage", m_defaultLanguage}};
    }
    json["assets"] = nlohmann::json::array();
    for (const auto& asset : m_assets)
    {
        nlohmann::json entry;
        entry["id"] = asset.id;
        entry["type"] = asset.type;
        if (!asset.file.empty())
        {
            entry["file"] = asset.file;
        }
        if (!asset.shader.empty())
        {
            entry["shader"] = asset.shader;
        }
        if (!asset.name.empty())
        {
            entry["name"] = asset.name;
        }
        if (!asset.source.empty())
        {
            entry["source"] = asset.source;
        }
        if (!asset.axis.empty())
        {
            entry["axis"] = asset.axis;
        }
        if (!asset.colorSpace.empty())
        {
            entry["colorSpace"] = asset.colorSpace;
        }
        if (asset.directXNormal)
        {
            entry["directXNormal"] = true;
        }
        if (!asset.materialId.empty())
        {
            entry["materialId"] = asset.materialId;
        }
        if (asset.sharedMaterial)
        {
            entry["sharedMaterial"] = true;
        }
        if (asset.type == "mesh" && std::fabs(asset.importScale - 1.f) > 1.0e-8f)
        {
            entry["importScale"] = asset.importScale;
        }
        if (asset.type == "mesh" && asset.virtualGeometry)
        {
            entry["virtual"] = true;
        }
        if (asset.type == "mesh" && !asset.vertexColors)
        {
            entry["vertexColors"] = false;
        }
        if (asset.type == "mesh" && !asset.sourceNode.empty())
        {
            entry["sourceNode"] = asset.sourceNode;
        }
        if (asset.type == "mesh" && asset.sourceMaterial >= 0)
        {
            entry["sourceMaterial"] = asset.sourceMaterial;
        }
        if (asset.type == "mesh" && asset.materialIds.size() > 1)
        {
            entry["materialIds"] = asset.materialIds;
        }
        if (!asset.parts.empty())
        {
            nlohmann::json parts = nlohmann::json::array();
            for (const LibraryPart& part : asset.parts)
            {
                nlohmann::json item;
                item["name"] = part.name;
                item["parent"] = part.parent;
                if (!part.meshId.empty())
                {
                    item["meshId"] = part.meshId;
                }
                if (!part.meshFile.empty())
                {
                    item["meshFile"] = part.meshFile;
                }
                if (!part.materialId.empty())
                {
                    item["materialId"] = part.materialId;
                }
                if (!part.sourceNode.empty())
                {
                    item["sourceNode"] = part.sourceNode;
                }
                if (part.sourceMaterial >= 0)
                {
                    item["sourceMaterial"] = part.sourceMaterial;
                }
                item["position"] = nlohmann::json::array({part.position[0], part.position[1], part.position[2]});
                item["rotation"] = nlohmann::json::array(
                    {part.rotation[0], part.rotation[1], part.rotation[2], part.rotation[3]});
                item["scale"] = nlohmann::json::array({part.scale[0], part.scale[1], part.scale[2]});
                parts.push_back(std::move(item));
            }
            entry["parts"] = std::move(parts);
        }
        if (asset.type == "material")
        {
            entry["metallic"] = asset.metallic;
            entry["roughness"] = asset.roughness;
            entry["albedoColor"] = nlohmann::json::array(
                {asset.albedoColor[0], asset.albedoColor[1], asset.albedoColor[2]});
            entry["emissive"] = nlohmann::json::array(
                {asset.emissiveColor[0], asset.emissiveColor[1], asset.emissiveColor[2]});
            entry["emissiveIntensity"] = asset.emissiveIntensity;
            if (asset.transparent)
            {
                entry["transparent"] = true;
                if (std::fabs(asset.opacity - 1.f) > 1.0e-4f)
                {
                    entry["opacity"] = asset.opacity;
                }
            }
            if (asset.cutout)
            {
                entry["cutout"] = true;
            }
            if (std::fabs(asset.alphaCutoff - 0.5f) > 1.0e-4f)
            {
                entry["alphaCutoff"] = asset.alphaCutoff;
            }
            if (asset.doubleSided)
            {
                entry["doubleSided"] = true;
            }
            if (asset.faceShade > 0.f)
            {
                entry["faceShade"] = asset.faceShade;
            }
            if (asset.faceFlat > 0.f)
            {
                entry["faceFlat"] = asset.faceFlat;
            }
            if (std::fabs(asset.lineWidth - 1.f) > 1e-6f)
            {
                entry["lineWidth"] = asset.lineWidth;
            }
        }
        if (!asset.textures.empty())
        {
            nlohmann::json textures = nlohmann::json::object();
            for (const auto& slot : asset.textures)
            {
                if (!slot.second.empty())
                {
                    textures[slot.first] = slot.second;
                }
            }
            if (!textures.empty())
            {
                entry["textures"] = std::move(textures);
            }
        }
        auto writeStringMap = [&](const char* key, const std::map<std::string, std::string>& values) {
            if (values.empty())
            {
                return;
            }
            nlohmann::json object = nlohmann::json::object();
            for (const auto& slot : values)
            {
                if (!slot.second.empty())
                {
                    object[slot.first] = slot.second;
                }
            }
            if (!object.empty())
            {
                entry[key] = std::move(object);
            }
        };
        writeStringMap("textureSources", asset.textureSources);
        writeStringMap("textureColorSpaces", asset.textureColorSpaces);
        if (!asset.textureDirectX.empty())
        {
            nlohmann::json flags = nlohmann::json::object();
            for (const auto& slot : asset.textureDirectX)
            {
                if (slot.second)
                {
                    flags[slot.first] = true;
                }
            }
            if (!flags.empty())
            {
                entry["textureDirectX"] = std::move(flags);
            }
        }
        json["assets"].push_back(std::move(entry));
    }

    std::error_code ec;
    std::filesystem::create_directories(m_path.parent_path(), ec);
    std::ofstream file(m_path, std::ios::trunc);
    if (!file)
    {
        mh::logError("Failed to write %s", mh::pathToUtf8(m_path).c_str());
        return false;
    }
    file << json.dump(2);
    return static_cast<bool>(file);
}

std::string ProjectLibrary::uniqueId(std::string stem) const
{
    stem = sanitizeId(std::move(stem));
    auto taken = [&](const std::string& id) {
        for (const auto& asset : m_assets)
        {
            if (asset.id == id)
            {
                return true;
            }
        }
        return false;
    };
    if (!taken(stem))
    {
        return stem;
    }
    for (int i = 2; i < 10000; ++i)
    {
        const std::string candidate = stem + "_" + std::to_string(i);
        if (!taken(candidate))
        {
            return candidate;
        }
    }
    return stem + "_x";
}

bool ProjectLibrary::setGraphics(ProjectGraphics graphics)
{
    assignGraphics(std::move(graphics));
    return save();
}

void ProjectLibrary::assignGraphics(ProjectGraphics graphics)
{
    m_graphics = std::move(graphics);
    m_graphics.present = true;
}

void ProjectLibrary::setBuildSettings(ProjectBuildSettings settings)
{
    m_build = std::move(settings);
    m_build.present = true;
}

bool ProjectLibrary::setPhysics(mh::CollisionLayerTable table)
{
    m_physics = mh::sanitizeCollisionLayers(std::move(table));
    m_physicsPresent = true;
    mh::setCollisionLayers(m_physics);
    return save();
}

bool ProjectLibrary::setDefaultLanguage(std::string code)
{
    if (!code.empty() && !mh::isLanguageCode(code))
    {
        return false;
    }
    m_defaultLanguage = std::move(code);
    return save();
}

bool ProjectLibrary::setSplash(mh::ProjectSplash splash)
{
    std::string image;
    if (!mh::normalizeSplashImage(std::move(splash.image), image))
    {
        return false;
    }
    splash.image = std::move(image);
    splash.seconds = mh::clampSplashSeconds(splash.seconds);
    splash.size = mh::clampSplashSize(splash.size);
    splash.intro.seconds = mh::clampSplashTransitionSeconds(splash.intro.seconds);
    splash.outro.seconds = mh::clampSplashTransitionSeconds(splash.outro.seconds);
    if (splash.intro.type != mh::SplashTransition::FadeToBlack)
    {
        splash.intro.type = mh::SplashTransition::None;
    }
    if (splash.outro.type != mh::SplashTransition::FadeToBlack)
    {
        splash.outro.type = mh::SplashTransition::None;
    }
    splash.present = true;
    m_splash = std::move(splash);
    return save();
}

void ProjectLibrary::setExecutable(std::string stem)
{
    m_executable = std::move(stem);
    m_executablePresent = true;
}

void ProjectLibrary::clearExecutable()
{
    m_executable.clear();
    m_executablePresent = false;
}

bool ProjectLibrary::setScenes(std::vector<std::string> included, std::string startup)
{
    std::vector<std::string> scenes;
    for (std::string& entry : included)
    {
        std::string relative;
        if (!normalizeSceneRelative(std::move(entry), relative))
        {
            continue;
        }
        if (std::find(scenes.begin(), scenes.end(), relative) == scenes.end())
        {
            scenes.push_back(std::move(relative));
        }
    }
    std::string startupRelative;
    if (!startup.empty() && normalizeSceneRelative(std::move(startup), startupRelative)
        && std::find(scenes.begin(), scenes.end(), startupRelative) == scenes.end())
    {
        startupRelative.clear();
    }
    m_scenesPresent = true;
    m_scenes = std::move(scenes);
    m_startupScene = std::move(startupRelative);
    return save();
}

bool ProjectLibrary::setSessionScripts(std::vector<std::string> scripts)
{
    std::vector<std::string> clean;
    for (std::string& id : scripts)
    {
        if (!mh::isSessionScriptId(id))
        {
            return false;
        }
        if (std::find(clean.begin(), clean.end(), id) != clean.end())
        {
            return false;
        }
        clean.push_back(std::move(id));
    }
    const bool previousPresent = m_sessionScriptsPresent;
    const std::vector<std::string> previous = m_sessionScripts;
    m_sessionScriptsPresent = true;
    m_sessionScripts = std::move(clean);
    if (!save())
    {
        m_sessionScriptsPresent = previousPresent;
        m_sessionScripts = previous;
        return false;
    }
    return true;
}

bool ProjectLibrary::add(LibraryAsset asset)
{
    if (asset.id.empty() || asset.type.empty())
    {
        return false;
    }
    for (const auto& existing : m_assets)
    {
        if (existing.id == asset.id)
        {
            return false;
        }
    }
    m_assets.push_back(std::move(asset));
    return save();
}

bool ProjectLibrary::remove(const std::string& id)
{
    if (id.empty())
    {
        return false;
    }
    const auto before = m_assets.size();
    m_assets.erase(
        std::remove_if(
            m_assets.begin(),
            m_assets.end(),
            [&id](const LibraryAsset& asset) { return asset.id == id; }),
        m_assets.end());
    if (m_assets.size() == before)
    {
        return false;
    }
    return save();
}

bool ProjectLibrary::rename(const std::string& oldId, const std::string& newId)
{
    if (oldId.empty() || newId.empty())
    {
        return false;
    }
    LibraryAsset* asset = find(oldId);
    if (!asset)
    {
        return false;
    }
    const std::string sanitized = sanitizeId(newId);
    if (sanitized == oldId)
    {
        return true;
    }
    for (const auto& existing : m_assets)
    {
        if (existing.id == sanitized)
        {
            return false;
        }
    }
    const std::string previousName = asset->name;
    if (asset->name == oldId || asset->name.empty())
    {
        asset->name = sanitized;
    }
    asset->id = sanitized;
    if (!save())
    {
        // Keep RAM aligned with disk (still oldId) so Editor scene rollback
        // cannot leave the library catalog skewed until reload.
        asset->id = oldId;
        asset->name = previousName;
        return false;
    }
    return true;
}

LibraryAsset* ProjectLibrary::find(const std::string& id)
{
    for (auto& asset : m_assets)
    {
        if (asset.id == id)
        {
            return &asset;
        }
    }
    return nullptr;
}

const LibraryAsset* ProjectLibrary::find(const std::string& id) const
{
    for (const auto& asset : m_assets)
    {
        if (asset.id == id)
        {
            return &asset;
        }
    }
    return nullptr;
}

LibraryAsset* ProjectLibrary::findOfType(const std::string& id, const std::string& type)
{
    for (auto& asset : m_assets)
    {
        if (asset.id == id && asset.type == type)
        {
            return &asset;
        }
    }
    return nullptr;
}
