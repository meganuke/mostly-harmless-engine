#include "Game.h"

#include "MostlyHarmless/BehaviourRegistry.h"
#include "MostlyHarmless/Ragdoll.h"
#include "MostlyHarmless/FramePass.h"
#include "MostlyHarmless/Localization.h"
#include "MostlyHarmless/Log.h"
#include "MostlyHarmless/Node.h"
#include "MostlyHarmless/NodeObject.h"
#include "MostlyHarmless/Scene.h"
#include "MostlyHarmless/Image.h"
#include "MostlyHarmless/ImageImporter.h"
#include "MostlyHarmless/Paths.h"
#include "MostlyHarmless/VideoPlayer.h"
#include "MostlyHarmless/Window.h"

#include <cctype>
#include <cstring>
#include <filesystem>
#include <functional>
#include <string>
#include <system_error>
#include <unordered_map>
#include <vector>

namespace
{

nlohmann::json fail(const char* message)
{
    return nlohmann::json{{"status", "error"}, {"message", message}};
}

const char* passName(mh::FramePassId id)
{
    switch (id)
    {
    case mh::FramePassId::Geometry:
        return "Geometry";
    case mh::FramePassId::Shadows:
        return "Shadows";
    case mh::FramePassId::Lighting:
        return "Lighting";
    case mh::FramePassId::Transparent:
        return "Transparent";
    case mh::FramePassId::Bloom:
        return "Bloom";
    case mh::FramePassId::Tonemap:
        return "Tonemap";
    case mh::FramePassId::DebugGBuffer:
        return "G-buffer";
    case mh::FramePassId::DebugOverdraw:
        return "Overdraw";
    }
    return "Pass";
}

const char* fieldKindName(mh::FieldKind kind)
{
    switch (kind)
    {
    case mh::FieldKind::Bool:
        return "bool";
    case mh::FieldKind::Int:
        return "int";
    case mh::FieldKind::Float:
        return "float";
    case mh::FieldKind::String:
        return "string";
    case mh::FieldKind::Vec3:
        return "vec3";
    case mh::FieldKind::Enum:
        return "enum";
    }
    return "float";
}

const char* objectKindName(mh::NodeObjectKind kind)
{
    switch (kind)
    {
    case mh::NodeObjectKind::GameObject:
        return "Mesh";
    case mh::NodeObjectKind::Light:
        return "Light";
    case mh::NodeObjectKind::Camera:
        return "Camera";
    case mh::NodeObjectKind::ParticleEmitter:
        return "Particles";
    case mh::NodeObjectKind::Sprite:
        return "Sprite";
    case mh::NodeObjectKind::Collider:
        return "Collider";
    case mh::NodeObjectKind::CharacterController:
        return "Character";
    case mh::NodeObjectKind::Sound:
        return "Sound";
    case mh::NodeObjectKind::Terrain:
        return "Terrain";
    case mh::NodeObjectKind::LineRenderer:
        return "Line";
    case mh::NodeObjectKind::Animator:
        return "Animator";
    case mh::NodeObjectKind::Tilemap:
        return "Tilemap";
    case mh::NodeObjectKind::ReactiveFog:
        return "Reactive Fog";
    case mh::NodeObjectKind::Cloth:
        return "Cloth";
    case mh::NodeObjectKind::Ragdoll:
        return "Ragdoll";
    case mh::NodeObjectKind::Joint:
        return "Joint";
    case mh::NodeObjectKind::Vehicle:
        return "Vehicle";
    case mh::NodeObjectKind::SoftBody:
        return "SoftBody";
    case mh::NodeObjectKind::Rope:
        return "Rope";
    case mh::NodeObjectKind::SpringBones:
        return "Spring Bones";
    case mh::NodeObjectKind::TailAnimator:
        return "Tail Animator";
    case mh::NodeObjectKind::Wind:
        return "Wind";
    case mh::NodeObjectKind::VideoPlayer:
        return "Video Player";
    case mh::NodeObjectKind::CameraScreen:
        return "Camera Screen";
    case mh::NodeObjectKind::MeshInstances:
        return "Mesh Instances";
    case mh::NodeObjectKind::Navigation:
        return "Navigation";
    case mh::NodeObjectKind::NavAgent:
        return "Nav Agent";
    case mh::NodeObjectKind::DungeonBuilder:
        return "Dungeon Builder";
    case mh::NodeObjectKind::CityBuilder:
        return "City Builder";
    default:
        break;
    }
    return "Object";
}

nlohmann::json nodeTransformJson(const mh::Node& node)
{
    const mh::vector3 position = node.position();
    const mh::vector3 euler = node.eulerDegrees();
    const mh::vector3 scale = node.scale();
    return nlohmann::json{
        {"active", node.active()},
        {"activeInHierarchy", node.activeInHierarchy()},
        {"position", nlohmann::json::array({position.x, position.y, position.z})},
        {"rotation", nlohmann::json::array({euler.x, euler.y, euler.z})},
        {"scale", nlohmann::json::array({scale.x, scale.y, scale.z})},
    };
}

bool readVec3(const nlohmann::json& value, mh::vector3& out)
{
    if (!value.is_array() || value.size() < 3 || !value[0].is_number() || !value[1].is_number() || !value[2].is_number())
    {
        return false;
    }
    out = mh::vector3{value[0].get<float>(), value[1].get<float>(), value[2].get<float>()};
    return true;
}

bool applyNodeEdit(mh::Node& node, const nlohmann::json& request, std::string& error)
{
    const bool hasActive = request.contains("active");
    const bool hasPosition = request.contains("position");
    const bool hasRotation = request.contains("rotation");
    const bool hasScale = request.contains("scale");
    if (!hasActive && !hasPosition && !hasRotation && !hasScale)
    {
        error = "bad_value";
        return false;
    }
    mh::vector3 position{};
    mh::vector3 euler{};
    mh::vector3 scale{};
    if (hasActive && !request["active"].is_boolean())
    {
        error = "bad_value";
        return false;
    }
    if (hasPosition && !readVec3(request["position"], position))
    {
        error = "bad_value";
        return false;
    }
    if (hasRotation && !readVec3(request["rotation"], euler))
    {
        error = "bad_value";
        return false;
    }
    if (hasScale && !readVec3(request["scale"], scale))
    {
        error = "bad_value";
        return false;
    }
    if (hasActive)
    {
        node.setActive(request["active"].get<bool>());
    }
    if (hasPosition)
    {
        node.setPosition(position);
    }
    if (hasRotation)
    {
        node.setEulerDegrees(euler);
    }
    if (hasScale)
    {
        node.setScale(scale);
    }
    return true;
}

std::string nodePath(const mh::Node& node)
{
    std::vector<const mh::Node*> chain;
    for (const mh::Node* current = &node; current; current = current->parent())
    {
        chain.push_back(current);
    }
    std::string path;
    for (auto it = chain.rbegin(); it != chain.rend(); ++it)
    {
        if (!path.empty())
        {
            path.push_back('/');
        }
        path += (*it)->name();
    }
    return path;
}

std::string sceneKeyOf(const mh::WorldEntry& entry)
{
    if (!entry.pathOrId.empty())
    {
        return entry.pathOrId;
    }
    if (entry.scene && !entry.scene->name().empty())
    {
        return entry.scene->name();
    }
    return "primary";
}

void eachBehaviour(
    mh::BehaviourSystem& primary,
    mh::SceneManager* scenes,
    const std::function<void(mh::Behaviour&)>& visit)
{
    primary.forEach(visit);
    if (!scenes)
    {
        return;
    }
    for (const mh::WorldEntry& entry : scenes->worlds())
    {
        if (entry.behaviours)
        {
            entry.behaviours->forEach(visit);
        }
    }
}

nlohmann::json behaviourJson(mh::Behaviour& behaviour)
{
    nlohmann::json item = nlohmann::json::object();
    item["type"] = behaviour.typeId();
    item["session"] = behaviour.scope() == mh::BehaviourScope::Session;
    const mh::BehaviourDesc* desc = mh::BehaviourRegistry::instance().find(behaviour.typeId().c_str());
    item["fields"] = desc ? mh::BehaviourRegistry::writeFields(behaviour, *desc) : nlohmann::json::object();
    nlohmann::json meta = nlohmann::json::array();
    if (desc && desc->fields)
    {
        for (std::size_t i = 0; i < desc->fieldCount; ++i)
        {
            const mh::FieldDesc& field = desc->fields[i];
            if (!field.name)
            {
                continue;
            }
            nlohmann::json one = nlohmann::json::object();
            one["name"] = field.name;
            one["kind"] = fieldKindName(field.kind);
            one["writable"] = field.setBool || field.setInt || field.setFloat || field.setString || field.setVec3;
            if (field.hasRange)
            {
                one["min"] = field.minValue;
                one["max"] = field.maxValue;
            }
            if (field.kind == mh::FieldKind::Enum && field.enumNames && field.enumCount > 0)
            {
                nlohmann::json names = nlohmann::json::array();
                for (int n = 0; n < field.enumCount; ++n)
                {
                    names.push_back(field.enumNames[n] ? field.enumNames[n] : "");
                }
                one["enums"] = std::move(names);
            }
            meta.push_back(std::move(one));
        }
    }
    item["meta"] = std::move(meta);
    return item;
}

bool applyField(mh::Behaviour& behaviour, const mh::FieldDesc& field, const nlohmann::json& value, std::string& error)
{
    switch (field.kind)
    {
    case mh::FieldKind::Bool:
        if (!field.setBool || !value.is_boolean())
        {
            error = field.setBool ? "bad_value" : "field_readonly";
            return false;
        }
        field.setBool(behaviour, value.get<bool>());
        return true;
    case mh::FieldKind::Int:
    case mh::FieldKind::Enum:
        if (!field.setInt || !value.is_number_integer())
        {
            error = field.setInt ? "bad_value" : "field_readonly";
            return false;
        }
        {
            int stored = value.get<int>();
            if (field.hasRange)
            {
                const int lo = static_cast<int>(field.minValue);
                const int hi = static_cast<int>(field.maxValue);
                if (stored < lo)
                {
                    stored = lo;
                }
                if (stored > hi)
                {
                    stored = hi;
                }
            }
            if (field.kind == mh::FieldKind::Enum && field.enumCount > 0)
            {
                if (stored < 0)
                {
                    stored = 0;
                }
                if (stored >= field.enumCount)
                {
                    stored = field.enumCount - 1;
                }
            }
            field.setInt(behaviour, stored);
        }
        return true;
    case mh::FieldKind::Float:
        if (!field.setFloat || !value.is_number())
        {
            error = field.setFloat ? "bad_value" : "field_readonly";
            return false;
        }
        {
            float stored = value.get<float>();
            if (field.hasRange)
            {
                if (stored < field.minValue)
                {
                    stored = field.minValue;
                }
                if (stored > field.maxValue)
                {
                    stored = field.maxValue;
                }
            }
            field.setFloat(behaviour, stored);
        }
        return true;
    case mh::FieldKind::String:
        if (!field.setString || !value.is_string())
        {
            error = field.setString ? "bad_value" : "field_readonly";
            return false;
        }
        field.setString(behaviour, value.get<std::string>());
        return true;
    case mh::FieldKind::Vec3:
        if (!field.setVec3 || !value.is_array() || value.size() < 3 || !value[0].is_number() || !value[1].is_number()
            || !value[2].is_number())
        {
            error = field.setVec3 ? "bad_value" : "field_readonly";
            return false;
        }
        field.setVec3(
            behaviour,
            mh::vector3{value[0].get<float>(), value[1].get<float>(), value[2].get<float>()});
        return true;
    }
    error = "bad_value";
    return false;
}

std::string genericPath(const std::filesystem::path& path)
{
    std::string text = mh::pathToUtf8(path.lexically_normal());
    for (char& ch : text)
    {
        if (ch == '\\')
        {
            ch = '/';
        }
    }
    return text;
}

bool pngExtension(const std::filesystem::path& file)
{
    std::string ext = file.extension().string();
    for (char& ch : ext)
    {
        ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
    }
    return ext == ".png";
}

} // namespace

nlohmann::json Game::handleDebugInput(const nlohmann::json& request)
{
    if (m_replay.mode == ReplayMode::Playing || m_replay.arm == ReplayMode::Playing)
    {
        return fail("replay_playing");
    }

    bool scanDown[mh::Input::kScancodeCount]{};
    bool mouseDown[static_cast<int>(mh::MouseButton::Count)]{};
    bool hasX = false;
    bool hasY = false;
    float x = 0.f;
    float y = 0.f;
    float dx = 0.f;
    float dy = 0.f;
    float wheelX = 0.f;
    float wheelY = 0.f;
    std::string text;
    bool pad = false;
    bool padDown[static_cast<int>(mh::GamepadButton::Count)]{};
    float padAxis[static_cast<int>(mh::GamepadAxis::Count)]{};

    // A gamepad on slot 0: {"buttons": ["a", "dpdown"], "axes": {"leftx": 0.6}}, with the
    // names input.json uses. Sticks -1..1 with up positive, triggers 0..1.
    if (request.contains("gamepad"))
    {
        const nlohmann::json& gamepad = request["gamepad"];
        if (!gamepad.is_object())
        {
            return fail("bad_value");
        }
        pad = true;
        if (gamepad.contains("buttons"))
        {
            if (!gamepad["buttons"].is_array() || gamepad["buttons"].size() > 16)
            {
                return fail("bad_value");
            }
            for (const nlohmann::json& item : gamepad["buttons"])
            {
                const mh::GamepadButton button =
                    item.is_string() ? mh::gamepadButtonFromName(item.get<std::string>()) : mh::GamepadButton::Count;
                if (button == mh::GamepadButton::Count)
                {
                    return fail("bad_gamepad_button");
                }
                padDown[static_cast<int>(button)] = true;
            }
        }
        if (gamepad.contains("axes"))
        {
            if (!gamepad["axes"].is_object())
            {
                return fail("bad_value");
            }
            for (auto it = gamepad["axes"].begin(); it != gamepad["axes"].end(); ++it)
            {
                const mh::GamepadAxis axis = mh::gamepadAxisFromName(it.key());
                if (axis == mh::GamepadAxis::Count || !it.value().is_number())
                {
                    return fail("bad_gamepad_axis");
                }
                padAxis[static_cast<int>(axis)] = it.value().get<float>();
            }
        }
    }

    if (request.contains("down"))
    {
        if (!request["down"].is_array() || request["down"].size() > 64)
        {
            return fail("bad_value");
        }
        for (const nlohmann::json& item : request["down"])
        {
            if (!item.is_string())
            {
                return fail("bad_value");
            }
            const int code = mh::scancodeFromName(item.get<std::string>());
            if (code < 0)
            {
                return fail("bad_key");
            }
            scanDown[code] = true;
        }
    }
    if (request.contains("text"))
    {
        if (!request["text"].is_string() || request["text"].get<std::string>().size() > 1024)
        {
            return fail("bad_value");
        }
        text = request["text"].get<std::string>();
    }
    if (request.contains("mouse"))
    {
        if (!request["mouse"].is_object())
        {
            return fail("bad_value");
        }
        const nlohmann::json& mouse = request["mouse"];
        const auto number = [&](const char* key, float& dest, bool* present) {
            if (!mouse.contains(key))
            {
                return true;
            }
            if (!mouse[key].is_number())
            {
                return false;
            }
            dest = mouse[key].get<float>();
            if (present)
            {
                *present = true;
            }
            return true;
        };
        if (!number("x", x, &hasX) || !number("y", y, &hasY) || !number("dx", dx, nullptr) ||
            !number("dy", dy, nullptr) || !number("wheel", wheelY, nullptr) || !number("wheelX", wheelX, nullptr))
        {
            return fail("bad_value");
        }
        if (mouse.contains("buttons"))
        {
            if (!mouse["buttons"].is_array() || mouse["buttons"].size() > 3)
            {
                return fail("bad_value");
            }
            for (const nlohmann::json& item : mouse["buttons"])
            {
                if (!item.is_string())
                {
                    return fail("bad_value");
                }
                const std::string name = item.get<std::string>();
                int index = -1;
                if (name == "left")
                {
                    index = static_cast<int>(mh::MouseButton::Left);
                }
                else if (name == "right")
                {
                    index = static_cast<int>(mh::MouseButton::Right);
                }
                else if (name == "middle")
                {
                    index = static_cast<int>(mh::MouseButton::Middle);
                }
                if (index < 0)
                {
                    return fail("bad_button");
                }
                mouseDown[index] = true;
            }
        }
    }

    std::memcpy(m_debugDevice.scanDown, scanDown, sizeof(scanDown));
    std::memcpy(m_debugDevice.mouseDown, mouseDown, sizeof(mouseDown));
    m_debugDevice.hasX = hasX;
    m_debugDevice.hasY = hasY;
    m_debugDevice.x = x;
    m_debugDevice.y = y;
    m_debugDevice.dx = dx;
    m_debugDevice.dy = dy;
    m_debugDevice.wheelX = wheelX;
    m_debugDevice.wheelY = wheelY;
    m_debugDevice.text = std::move(text);
    m_debugDevice.pad = pad;
    std::memcpy(m_debugDevice.padDown, padDown, sizeof(padDown));
    std::memcpy(m_debugDevice.padAxis, padAxis, sizeof(padAxis));
    m_debugDevice.armed = true;
    return nlohmann::json{{"applied", "next_frame"}};
}

nlohmann::json Game::handleDebugScreenshot(const nlohmann::json& request)
{
    if (m_debugHost.hasDeferred())
    {
        return fail("screenshot_pending");
    }
    if (!request.contains("path") || !request["path"].is_string() || request["path"].get<std::string>().empty())
    {
        return fail("path_required");
    }
    std::filesystem::path file = mh::pathFromUtf8(request["path"].get<std::string>());
    if (!file.is_absolute())
    {
        const std::filesystem::path project = mh::contentDir().lexically_normal();
        file = (project / file).lexically_normal();
        const std::filesystem::path relative = file.lexically_relative(project);
        bool inside = !relative.empty();
        if (inside)
        {
            for (const std::filesystem::path& part : relative)
            {
                if (part == "..")
                {
                    inside = false;
                    break;
                }
            }
        }
        if (!inside)
        {
            return fail("path_outside_project");
        }
    }
    if (!pngExtension(file))
    {
        return fail("path_not_png");
    }
    const char* backend = renderer().name();
    const bool readable = backend && (std::strcmp(backend, "opengl") == 0 || std::strcmp(backend, "vulkan") == 0 ||
                                     std::strcmp(backend, "webgpu") == 0);
    if (!readable || !renderer().requestPresentedCapture())
    {
        return fail("screenshot_unsupported");
    }
    m_screenshotPath = mh::pathToUtf8(file.lexically_normal());
    return nlohmann::json{{"defer", true}};
}

void Game::finishPresentedCapture()
{
    if (m_screenshotPath.empty())
    {
        return;
    }
    const std::filesystem::path file = mh::pathFromUtf8(m_screenshotPath);
    m_screenshotPath.clear();

    mh::Image image;
    const char* backend = renderer().name();
    const bool readable = backend && (std::strcmp(backend, "opengl") == 0 || std::strcmp(backend, "vulkan") == 0 ||
                                     std::strcmp(backend, "webgpu") == 0);
    if (!readable || !renderer().takePresentedCapture(image) || image.empty())
    {
        m_debugHost.completeDeferred(fail("screenshot_failed"));
        return;
    }
    std::error_code dirEc;
    if (!file.parent_path().empty())
    {
        std::filesystem::create_directories(file.parent_path(), dirEc);
    }
    if (!mh::saveImage(file, image))
    {
        m_debugHost.completeDeferred(fail("write_failed"));
        return;
    }
    m_debugHost.completeDeferred(nlohmann::json{
        {"path", genericPath(file)},
        {"width", image.width},
        {"height", image.height},
    });
}

// {"type":"language"} reports the languages; with "code" it switches to that one first.
nlohmann::json Game::handleDebugLanguage(const nlohmann::json& request)
{
    mh::Localization& loc = mh::localization();
    if (request.contains("code"))
    {
        if (!request["code"].is_string())
        {
            return fail("bad_value");
        }
        if (!loc.setLanguage(request["code"].get<std::string>()))
        {
            return fail("unknown_language");
        }
    }
    nlohmann::json list = nlohmann::json::array();
    for (const mh::Localization::Language& language : loc.languages())
    {
        list.push_back(nlohmann::json{{"code", language.code}, {"name", language.name}});
    }
    return nlohmann::json{
        {"language", loc.language()},
        {"defaultLanguage", loc.defaultLanguage()},
        {"languages", std::move(list)},
    };
}

// {"type":"cutscene"} reports the cutscene. With "clip" it plays that .mpg first (with
// "skippable", "pauseWorld" and "volume" as CutsceneOptions); with "stop": true it ends it.
nlohmann::json Game::handleDebugCutscene(const nlohmann::json& request)
{
    if (request.contains("stop") && request["stop"].is_boolean() && request["stop"].get<bool>())
    {
        m_cutscene.stop();
    }
    if (request.contains("clip"))
    {
        if (!request["clip"].is_string())
        {
            return fail("bad_value");
        }
        mh::CutsceneOptions options;
        if (request.contains("skippable"))
        {
            if (!request["skippable"].is_boolean())
            {
                return fail("bad_value");
            }
            options.skippable = request["skippable"].get<bool>();
        }
        if (request.contains("pauseWorld"))
        {
            if (!request["pauseWorld"].is_boolean())
            {
                return fail("bad_value");
            }
            options.pauseWorld = request["pauseWorld"].get<bool>();
        }
        if (request.contains("volume"))
        {
            if (!request["volume"].is_number())
            {
                return fail("bad_value");
            }
            options.volume = request["volume"].get<float>();
        }
        if (!m_cutscene.play(request["clip"].get<std::string>(), options))
        {
            return fail("video_unreadable");
        }
    }
    return nlohmann::json{
        {"playing", m_cutscene.playing()},
        {"clip", m_cutscene.playing() ? m_cutscene.clip() : std::string()},
        {"time", m_cutscene.time()},
        {"duration", m_cutscene.duration()},
        {"worldPaused", m_cutscene.pausesWorld()},
    };
}

// {"type":"video"} lists the VideoPlayers of the shown scene. With "node" and "action"
// (play, pause, stop, seek with "seconds") it drives that node's player first.
nlohmann::json Game::handleDebugVideo(const nlohmann::json& request)
{
    mh::Scene& shown = shownScene();
    if (request.contains("node"))
    {
        if (!request["node"].is_string() || !request.contains("action") || !request["action"].is_string())
        {
            return fail("bad_value");
        }
        mh::Node* node = shown.root().find(request["node"].get<std::string>());
        mh::VideoPlayer* player = nullptr;
        if (node)
        {
            for (const auto& object : node->objects())
            {
                player = player ? player : (object ? object->asVideoPlayer() : nullptr);
            }
        }
        if (!player)
        {
            return fail("no_video_player");
        }
        const std::string action = request["action"].get<std::string>();
        if (action == "play")
        {
            player->play();
        }
        else if (action == "pause")
        {
            player->pause();
        }
        else if (action == "stop")
        {
            player->stop();
        }
        else if (action == "seek")
        {
            if (!request.contains("seconds") || !request["seconds"].is_number())
            {
                return fail("bad_value");
            }
            player->seek(request["seconds"].get<double>());
        }
        else
        {
            return fail("unknown_action");
        }
    }
    nlohmann::json players = nlohmann::json::array();
    std::vector<const mh::Node*> stack{&shown.root()};
    while (!stack.empty())
    {
        const mh::Node* node = stack.back();
        stack.pop_back();
        for (const auto& object : node->objects())
        {
            const mh::VideoPlayer* player = object ? object->asVideoPlayer() : nullptr;
            if (!player)
            {
                continue;
            }
            players.push_back(nlohmann::json{
                {"node", node->name()},
                {"clip", player->clip()},
                {"open", player->stream().isOpen()},
                {"playing", player->playing()},
                {"held", player->held()},
                {"finished", player->finished()},
                {"time", player->time()},
                {"duration", player->duration()},
                {"frame", player->stream().frameSerial()},
            });
        }
        for (const auto& child : node->children())
        {
            if (child)
            {
                stack.push_back(child.get());
            }
        }
    }
    return nlohmann::json{{"players", std::move(players)}};
}

nlohmann::json Game::handleDebugRequest(const nlohmann::json& request)
{
    if (!request.is_object() || !request.contains("type") || !request["type"].is_string())
    {
        return fail("bad_command");
    }
    const std::string type = request["type"].get<std::string>();

    if (type == "ping")
    {
        return nlohmann::json{{"port", m_debugHost.port()}, {"paused", m_session.paused}, {"step", m_debugStepFrames}};
    }
    if (type == "pause")
    {
        m_session.paused = true;
        return nlohmann::json{{"paused", true}};
    }
    if (type == "resume")
    {
        m_session.paused = false;
        m_debugStepFrames = 0;
        return nlohmann::json{{"paused", false}};
    }
    if (type == "step")
    {
        if (!m_session.paused)
        {
            return fail("not_paused");
        }
        ++m_debugStepFrames;
        return nlohmann::json{{"paused", true}, {"step", m_debugStepFrames}};
    }
    if (type == "frame" || type == "set_frame")
    {
        if (type == "set_frame")
        {
            const bool hasGBuffer = request.contains("gbuffer");
            const bool hasOverdraw = request.contains("overdraw");
            if (!hasGBuffer && !hasOverdraw)
            {
                return fail("bad_value");
            }
            if (hasGBuffer && !request["gbuffer"].is_boolean())
            {
                return fail("bad_value");
            }
            if (hasOverdraw && !request["overdraw"].is_boolean())
            {
                return fail("bad_value");
            }
            if (hasGBuffer)
            {
                renderer().setDebugGBuffer(request["gbuffer"].get<bool>());
            }
            if (hasOverdraw)
            {
                renderer().setDebugOverdraw(request["overdraw"].get<bool>());
            }
        }
        const mh::FrameStats& stats = renderer().lastFrameStats();
        nlohmann::json passes = nlohmann::json::array();
        for (mh::FramePassId id : renderer().framePasses().passes())
        {
            passes.push_back(passName(id));
        }
        // Vulkan and WebGPU time the GPU; an adapter without timestamps leaves the buckets at 0.
        const std::string rendererName = renderer().name();
        const bool timed = rendererName == "vulkan" || rendererName == "webgpu";
        nlohmann::json gpu = nlohmann::json::array();
        const auto bucket = [&](const char* name, float ms) {
            gpu.push_back(nlohmann::json{{"name", name}, {"ms", ms}});
        };
        // Geometry time includes the transparent meshes. Post includes tonemap and UI.
        // OpenGL leaves every bucket at 0.
        bucket("Geometry + transparent", stats.gpuGeometryMs);
        bucket("Shadows", stats.gpuShadowMs);
        bucket("Lighting", stats.gpuLightMs);
        bucket("Bloom", stats.gpuBloomMs);
        bucket("Post", stats.gpuPostMs);
        return nlohmann::json{
            {"renderer", renderer().name()},
            {"timestamps", timed},
            {"gbuffer", renderer().debugGBuffer()},
            {"overdraw", renderer().debugOverdraw()},
            {"bloom", renderer().bloomEnabled()},
            {"passes", std::move(passes)},
            {"gpu", std::move(gpu)},
            {"drawsOpaque", stats.drawsOpaque},
            {"drawsTransparent", stats.drawsTransparent},
            {"drawsShadow", stats.drawsShadow},
            {"drawsUi", stats.drawsUi},
            {"drawsPass", stats.drawsPass},
        };
    }
    if (type == "stats")
    {
        const mh::FrameStats& stats = renderer().lastFrameStats();
        return nlohmann::json{
            {"paused", m_session.paused},
            {"step", m_debugStepFrames},
            {"text", debugStatsText()},
            {"renderer", renderer().name()},
            {"width", window().width()},
            {"height", window().height()},
            {"fps", stats.fpsSmoothed},
            {"frameMs", stats.dtSeconds * 1000.f},
            {"draws", stats.drawCalls},
            {"triangles", stats.triangles},
            {"lights", stats.lights},
            {"frustum", stats.culledFrustum},
            {"occluded", stats.culledOcclusion},
        };
    }
    if (type == "log")
    {
        std::uint64_t after = 0;
        if (request.contains("after") && request["after"].is_number_unsigned())
        {
            after = request["after"].get<std::uint64_t>();
        }
        else if (request.contains("after") && request["after"].is_number_integer() && request["after"].get<int>() > 0)
        {
            after = static_cast<std::uint64_t>(request["after"].get<int>());
        }
        mh::LogLine lines[256];
        const int count = mh::copyLogLines(after, lines, 256);
        nlohmann::json listed = nlohmann::json::array();
        bool gap = false;
        std::uint64_t next = after;
        for (int i = 0; i < count; ++i)
        {
            if (i == 0 && lines[0].sequence > after + 1)
            {
                gap = true;
            }
            listed.push_back(nlohmann::json{
                {"seq", lines[i].sequence},
                {"level", lines[i].level},
                {"text", lines[i].text},
            });
            next = lines[i].sequence;
        }
        return nlohmann::json{{"lines", std::move(listed)}, {"next", next}, {"gap", gap}};
    }
    if (type == "list_nodes")
    {
        nlohmann::json nodes = nlohmann::json::array();
        if (m_scenes)
        {
            for (const mh::WorldEntry& entry : m_scenes->worlds())
            {
                if (!entry.scene)
                {
                    continue;
                }
                const std::string key = sceneKeyOf(entry);
                std::unordered_map<std::string, int> seenPath;
                const std::function<void(mh::Node&, const std::string&, int)> walk =
                    [&](mh::Node& node, const std::string& parentPath, int parentIndex) {
                        const std::string path = nodePath(node);
                        const int index = seenPath[path]++;
                        nlohmann::json item = nodeTransformJson(node);
                        item["scene"] = key;
                        item["path"] = path;
                        item["index"] = index;
                        item["parent"] = parentPath;
                        item["parentIndex"] = parentIndex;
                        item["name"] = node.name();
                        item["runtime"] = entry.scene->isRuntimeNode(&node);
                        nlohmann::json objects = nlohmann::json::array();
                        for (const std::unique_ptr<mh::NodeObject>& object : node.objects())
                        {
                            if (object)
                            {
                                objects.push_back(objectKindName(object->kind()));
                            }
                        }
                        item["objects"] = std::move(objects);
                        nodes.push_back(std::move(item));
                        for (const std::unique_ptr<mh::Node>& child : node.children())
                        {
                            if (child)
                            {
                                walk(*child, path, index);
                            }
                        }
                    };
                walk(entry.scene->root(), "", -1);
            }
        }
        return nlohmann::json{{"nodes", std::move(nodes)}};
    }

    // Commands that do not target a node. They run before the node lookup below, which
    // reads "path" as a node path: screenshot also takes "path" (the PNG file).
    if (type == "reload_behaviours")
    {
        return reloadGameBehaviours();
    }
    if (type == "reload_scene")
    {
        // The scene named, or the one the game shows, read again from its file once the
        // commands of this frame are answered: what the editor saved a moment ago. It starts
        // over. The game answers nothing more until the scene is loaded.
        if (request.contains("scene") && !request["scene"].is_string())
        {
            return fail("bad_scene");
        }
        std::string relative = request.value("scene", "");
        if (relative.empty())
        {
            const std::filesystem::path shown = shownScene().sourcePath();
            std::error_code ec;
            const std::filesystem::path inProject = std::filesystem::relative(shown, mh::contentDir(), ec);
            if (!shown.empty() && !ec && !inProject.empty() && *inProject.begin() != "..")
            {
                relative = inProject.generic_string();
            }
        }
        if (relative.empty())
        {
            return fail("no_scene");
        }
        // What each scene read of the project's prefabs and library is from before: a prefab's
        // file may have been written since, and a prefab made since is not in that list.
        scene().clearPrefabCatalog();
        if (m_scenes)
        {
            for (const mh::WorldEntry& entry : m_scenes->worlds())
            {
                if (entry.scene)
                {
                    entry.scene->clearPrefabCatalog();
                }
            }
        }
        m_pendingScene = relative;
        return nlohmann::json{{"reloading", relative}};
    }
    if (type == "replay")
    {
        return handleReplay(request);
    }
    if (type == "input")
    {
        return handleDebugInput(request);
    }
    if (type == "cutscene")
    {
        return handleDebugCutscene(request);
    }
    if (type == "video")
    {
        return handleDebugVideo(request);
    }
    if (type == "language")
    {
        return handleDebugLanguage(request);
    }
    if (type == "screenshot")
    {
        return handleDebugScreenshot(request);
    }
    if (type != "set_node" && type != "behaviours" && type != "set_field" && type != "ragdoll")
    {
        return fail("unknown_command");
    }

    const bool session = request.contains("session") && request["session"].is_boolean() && request["session"].get<bool>();
    std::string path;
    std::string sceneId;
    if (request.contains("path") && request["path"].is_string())
    {
        path = request["path"].get<std::string>();
    }
    if (request.contains("scene") && request["scene"].is_string())
    {
        sceneId = request["scene"].get<std::string>();
    }

    mh::Node* node = nullptr;
    if (!session)
    {
        int nodeIndex = 0;
        if (request.contains("nodeIndex") && request["nodeIndex"].is_number_integer())
        {
            nodeIndex = request["nodeIndex"].get<int>();
        }
        int seen = 0;
        if (m_scenes && nodeIndex >= 0)
        {
            for (const mh::WorldEntry& entry : m_scenes->worlds())
            {
                if (!entry.scene || node)
                {
                    continue;
                }
                if (!sceneId.empty() && sceneKeyOf(entry) != sceneId)
                {
                    continue;
                }
                const std::function<void(mh::Node&)> walk = [&](mh::Node& current) {
                    if (node)
                    {
                        return;
                    }
                    if (nodePath(current) == path)
                    {
                        if (seen == nodeIndex)
                        {
                            node = &current;
                        }
                        ++seen;
                    }
                    for (const std::unique_ptr<mh::Node>& child : current.children())
                    {
                        if (child)
                        {
                            walk(*child);
                        }
                    }
                };
                walk(entry.scene->root());
            }
        }
        if (!node)
        {
            return fail("node_not_found");
        }
    }

    if (type == "set_node")
    {
        if (!node)
        {
            return fail("node_not_found");
        }
        std::string error;
        if (!applyNodeEdit(*node, request, error))
        {
            return fail(error.c_str());
        }
        return nodeTransformJson(*node);
    }

    if (type == "ragdoll")
    {
        // {"type": "ragdoll", "path": <node>, "active"?: bool, "push"?: [x, y, z]}: the node's
        // Ragdoll, set and then told. A fall and a getting up can be watched from the panel.
        mh::Ragdoll* ragdoll = nullptr;
        if (node)
        {
            for (const std::unique_ptr<mh::NodeObject>& object : node->objects())
            {
                ragdoll = object && object->asRagdoll() ? object->asRagdoll() : ragdoll;
            }
        }
        if (!ragdoll)
        {
            return fail("no_ragdoll_on_node");
        }
        if (request.contains("active") && request["active"].is_boolean())
        {
            ragdoll->setActive(request["active"].get<bool>());
        }
        if (request.contains("push") && request["push"].is_array() && request["push"].size() == 3 &&
            request["push"][0].is_number() && request["push"][1].is_number() && request["push"][2].is_number())
        {
            ragdoll->push({request["push"][0].get<float>(), request["push"][1].get<float>(), request["push"][2].get<float>()});
        }
        return nlohmann::json{{"active", ragdoll->active()},
                              {"simulating", ragdoll->simulating()},
                              {"gettingUp", ragdoll->gettingUp()},
                              {"parts", ragdoll->partCount()},
                              {"bones", static_cast<int>(ragdoll->bones().size())}};
    }

    auto matchesTarget = [&](mh::Behaviour& behaviour) {
        if (session)
        {
            return behaviour.scope() == mh::BehaviourScope::Session;
        }
        return behaviour.node() == node;
    };

    if (type == "behaviours")
    {
        nlohmann::json listed = nlohmann::json::array();
        eachBehaviour(m_behaviours, m_scenes.get(), [&](mh::Behaviour& behaviour) {
            if (matchesTarget(behaviour))
            {
                listed.push_back(behaviourJson(behaviour));
            }
        });
        return nlohmann::json{{"behaviours", std::move(listed)}};
    }

    if (type == "set_field")
    {
        if (!request.contains("behaviour") || !request["behaviour"].is_string() || request["behaviour"].get<std::string>().empty())
        {
            return fail("behaviour_required");
        }
        if (!request.contains("field") || !request["field"].is_string())
        {
            return fail("field_required");
        }
        if (!request.contains("value"))
        {
            return fail("value_required");
        }
        const std::string behaviourType = request["behaviour"].get<std::string>();
        const std::string fieldName = request["field"].get<std::string>();
        int index = 0;
        if (request.contains("index") && request["index"].is_number_integer())
        {
            index = request["index"].get<int>();
        }
        if (index < 0)
        {
            return fail("behaviour_not_found");
        }
        mh::Behaviour* target = nullptr;
        int seen = 0;
        eachBehaviour(m_behaviours, m_scenes.get(), [&](mh::Behaviour& behaviour) {
            if (target || !matchesTarget(behaviour) || behaviour.typeId() != behaviourType)
            {
                return;
            }
            if (seen == index)
            {
                target = &behaviour;
            }
            ++seen;
        });
        if (!target)
        {
            return fail("behaviour_not_found");
        }
        const mh::BehaviourDesc* desc = mh::BehaviourRegistry::instance().find(target->typeId().c_str());
        if (!desc || !desc->fields)
        {
            return fail("field_not_found");
        }
        const mh::FieldDesc* field = nullptr;
        for (std::size_t i = 0; i < desc->fieldCount; ++i)
        {
            if (desc->fields[i].name && fieldName == desc->fields[i].name)
            {
                field = &desc->fields[i];
                break;
            }
        }
        if (!field)
        {
            return fail("field_not_found");
        }
        std::string error;
        if (!applyField(*target, *field, request["value"], error))
        {
            return fail(error.c_str());
        }
        return behaviourJson(*target);
    }

    return fail("unknown_command");
}
