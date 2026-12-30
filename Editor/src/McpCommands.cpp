#include "Editor.h"
#include "EditorRemoteDebug.h"

#include "ImageCook.h"
#include "PrimitiveMesh.h"
#include "ProjectFileMove.h"
#include "ProjectFolder.h"

#include "MostlyHarmless/Audio.h"
#include "MostlyHarmless/ImageImporter.h"
#include "MostlyHarmless/Behaviour.h"
#include "MostlyHarmless/BehaviourRegistry.h"
#include "MostlyHarmless/AnimCurve.h"
#include "MostlyHarmless/Animator.h"
#include "MostlyHarmless/LineRenderer.h"
#include "MostlyHarmless/Camera.h"
#include "MostlyHarmless/CharacterController.h"
#include "MostlyHarmless/Collider.h"
#include "MostlyHarmless/ReactiveFog.h"
#include "MostlyHarmless/Cloth.h"
#include "MostlyHarmless/ExpressionRig.h"
#include "MostlyHarmless/LiquidSurface.h"
#include "MostlyHarmless/Puppet.h"
#include "MostlyHarmless/PuppetAsset.h"
#include "PuppetEdit.h"
#include "InochiImport.h"
#include "PuppetImport.h"
#include "MostlyHarmless/LiquidVolume.h"
#include "MostlyHarmless/Swarm.h"
#include "MostlyHarmless/Rope.h"
#include "MostlyHarmless/Joint.h"
#include "MostlyHarmless/Vehicle.h"
#include "MostlyHarmless/Ragdoll.h"
#include "MostlyHarmless/SpringBones.h"
#include "MostlyHarmless/TailAnimator.h"
#include "MostlyHarmless/TailSkin.h"
#include "MostlyHarmless/Wind.h"
#include "MostlyHarmless/GameObject.h"
#include "MostlyHarmless/Layer.h"
#include "MostlyHarmless/Light.h"
#include "MostlyHarmless/Localization.h"
#include "MostlyHarmless/Material.h"
#include "MostlyHarmless/VisualStyle.h"
#include "MostlyHarmless/Mesh.h"
#include "MostlyHarmless/Node.h"
#include "MostlyHarmless/Paths.h"
#include "MostlyHarmless/ParticleEmitter.h"
#include "MostlyHarmless/Scene.h"
#include "MostlyHarmless/Sound.h"
#include "MostlyHarmless/UiVideo.h"
#include "MostlyHarmless/Video.h"
#include "MostlyHarmless/VideoPlayer.h"
#include "MostlyHarmless/CameraScreen.h"
#include "MostlyHarmless/MeshInstances.h"
#include "MostlyHarmless/VirtualGeometry.h"
#include "MostlyHarmless/Navigation.h"
#include "MostlyHarmless/DungeonBuilder.h"
#include "MostlyHarmless/CityBuilder.h"
#include "MostlyHarmless/Destructible.h"
#include "MostlyHarmless/Sprite.h"
#include "MostlyHarmless/Terrain.h"
#include "MostlyHarmless/Tilemap.h"
#include "MostlyHarmless/UiDocument.h"
#include "MostlyHarmless/Window.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cctype>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <set>
#include <string>
#include <vector>

namespace
{
nlohmann::json okResult(const nlohmann::json& request, nlohmann::json result)
{
    nlohmann::json out = nlohmann::json::object();
    if (request.contains("id"))
    {
        out["id"] = request["id"];
    }
    out["status"] = "ok";
    out["result"] = std::move(result);
    return out;
}

nlohmann::json errResult(const nlohmann::json& request, const std::string& message)
{
    nlohmann::json out = nlohmann::json::object();
    if (request.contains("id"))
    {
        out["id"] = request["id"];
    }
    out["status"] = "error";
    out["message"] = message;
    return out;
}

const nlohmann::json& paramsOf(const nlohmann::json& request)
{
    static const nlohmann::json kEmpty = nlohmann::json::object();
    if (request.contains("params") && request["params"].is_object())
    {
        return request["params"];
    }
    return kEmpty;
}

// Empty string means the fields parsed. transparent is a bool, or a number
// (0.5 and above is on). opacity is clamped to 0..1. Absent keys stay unset.
std::string readMaterialSurface(
    const nlohmann::json& params,
    bool& hasTransparent,
    bool& transparent,
    bool& hasOpacity,
    float& opacity)
{
    hasTransparent = false;
    hasOpacity = false;
    transparent = false;
    opacity = 1.f;
    const nlohmann::json* transparentJson = nullptr;
    if (params.contains("transparent"))
    {
        transparentJson = &params["transparent"];
    }
    else if (params.contains("Transparent"))
    {
        transparentJson = &params["Transparent"];
    }
    if (transparentJson)
    {
        if (transparentJson->is_boolean())
        {
            transparent = transparentJson->get<bool>();
        }
        else if (transparentJson->is_number())
        {
            transparent = transparentJson->get<float>() >= 0.5f;
        }
        else
        {
            return "transparent_invalid";
        }
        hasTransparent = true;
    }
    const nlohmann::json* opacityJson = nullptr;
    if (params.contains("opacity"))
    {
        opacityJson = &params["opacity"];
    }
    else if (params.contains("Opacity"))
    {
        opacityJson = &params["Opacity"];
    }
    else if (params.contains("_Opacity"))
    {
        opacityJson = &params["_Opacity"];
    }
    if (opacityJson)
    {
        if (!opacityJson->is_number())
        {
            return "opacity_invalid";
        }
        opacity = opacityJson->get<float>();
        if (opacity < 0.f)
        {
            opacity = 0.f;
        }
        if (opacity > 1.f)
        {
            opacity = 1.f;
        }
        hasOpacity = true;
    }
    return {};
}

std::string readMaterialFlags(
    const nlohmann::json& params,
    bool& hasCutout,
    bool& cutout,
    bool& hasCutoff,
    float& alphaCutoff,
    bool& hasDoubleSided,
    bool& doubleSided)
{
    hasCutout = false;
    hasCutoff = false;
    hasDoubleSided = false;
    cutout = false;
    alphaCutoff = 0.5f;
    doubleSided = false;
    auto readBool = [&](const char* key, bool& has, bool& out, const char* invalid) -> std::string {
        if (!params.contains(key))
        {
            return {};
        }
        const nlohmann::json& value = params[key];
        if (value.is_boolean())
        {
            out = value.get<bool>();
        }
        else if (value.is_number())
        {
            out = value.get<float>() >= 0.5f;
        }
        else
        {
            return invalid;
        }
        has = true;
        return {};
    };
    if (const std::string error = readBool("cutout", hasCutout, cutout, "cutout_invalid"); !error.empty())
    {
        return error;
    }
    if (const std::string error = readBool("doubleSided", hasDoubleSided, doubleSided, "double_sided_invalid");
        !error.empty())
    {
        return error;
    }
    if (params.contains("alphaCutoff"))
    {
        const nlohmann::json& value = params["alphaCutoff"];
        if (!value.is_number())
        {
            return "alpha_cutoff_invalid";
        }
        alphaCutoff = value.get<float>();
        if (alphaCutoff < 0.f)
        {
            alphaCutoff = 0.f;
        }
        if (alphaCutoff > 1.f)
        {
            alphaCutoff = 1.f;
        }
        hasCutoff = true;
    }
    return {};
}

bool parseVec3(const nlohmann::json& value, mh::vector3& out)
{
    if (!value.is_array() || value.size() != 3)
    {
        return false;
    }
    if (!value[0].is_number() || !value[1].is_number() || !value[2].is_number())
    {
        return false;
    }
    out = mh::vector3{value[0].get<float>(), value[1].get<float>(), value[2].get<float>()};
    return true;
}

bool parseColor3(const nlohmann::json& value, mh::vector3& out)
{
    if (value.is_array() && (value.size() == 3 || value.size() == 4))
    {
        if (!value[0].is_number() || !value[1].is_number() || !value[2].is_number())
        {
            return false;
        }
        out = mh::vector3{value[0].get<float>(), value[1].get<float>(), value[2].get<float>()};
        return true;
    }
    if (value.is_object() && value.contains("r") && value.contains("g") && value.contains("b") &&
        value["r"].is_number() && value["g"].is_number() && value["b"].is_number())
    {
        out = mh::vector3{value["r"].get<float>(), value["g"].get<float>(), value["b"].get<float>()};
        return true;
    }
    return false;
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

nlohmann::json vec3Json(const mh::vector3& v)
{
    return nlohmann::json::array({v.x, v.y, v.z});
}

int findInputAction(const std::vector<mh::InputActionDesc>& actions, const std::string& name)
{
    for (int i = 0; i < static_cast<int>(actions.size()); ++i)
    {
        if (actions[static_cast<std::size_t>(i)].name == name)
        {
            return i;
        }
    }
    return -1;
}

nlohmann::json inputActionJson(const mh::InputActionDesc& action)
{
    nlohmann::json entry = nlohmann::json::object();
    entry["name"] = action.name;
    entry["type"] = action.axis ? "axis" : "button";
    entry["context"] = action.menu ? "menu" : "gameplay";
    if (action.menu && action.yieldToText)
    {
        entry["yieldToText"] = true;
    }
    if (action.axis)
    {
        nlohmann::json positive = nlohmann::json::array();
        nlohmann::json negative = nlohmann::json::array();
        for (int i = 0; i < action.positiveCount; ++i)
        {
            positive.push_back(action.positive[i]);
        }
        for (int i = 0; i < action.negativeCount; ++i)
        {
            negative.push_back(action.negative[i]);
        }
        entry["positive"] = std::move(positive);
        entry["negative"] = std::move(negative);
        const auto list = [](const std::string* names, int count) {
            nlohmann::json out = nlohmann::json::array();
            for (int i = 0; i < count; ++i)
            {
                out.push_back(names[i]);
            }
            return out;
        };
        entry["gamepad"] = list(action.gamepad, action.gamepadCount);
        entry["gamepadPositive"] = list(action.gamepadPositive, action.gamepadPositiveCount);
        entry["gamepadNegative"] = list(action.gamepadNegative, action.gamepadNegativeCount);
    }
    else
    {
        nlohmann::json bindings = nlohmann::json::array();
        for (int i = 0; i < action.keyCount; ++i)
        {
            bindings.push_back({{"key", action.keys[i]}});
        }
        for (int i = 0; i < action.mouseCount; ++i)
        {
            bindings.push_back({{"mouse", action.mice[i]}});
        }
        for (int i = 0; i < action.gamepadCount; ++i)
        {
            bindings.push_back({{"gamepad", action.gamepad[i]}});
        }
        entry["bindings"] = std::move(bindings);
    }
    return entry;
}

nlohmann::json inputActionsJson(const std::vector<mh::InputActionDesc>& actions)
{
    nlohmann::json list = nlohmann::json::array();
    for (const mh::InputActionDesc& action : actions)
    {
        list.push_back(inputActionJson(action));
    }
    return list;
}

std::string inputValidateCode(const std::string& error)
{
    if (error.find("unknown key") != std::string::npos)
    {
        return "key_invalid";
    }
    if (error.find("unknown mouse") != std::string::npos)
    {
        return "mouse_invalid";
    }
    if (error.find("unknown gamepad") != std::string::npos)
    {
        return "gamepad_invalid";
    }
    if (error.find("duplicate") != std::string::npos)
    {
        return "duplicate_name";
    }
    if (error.find("too many") != std::string::npos)
    {
        return "too_many_actions";
    }
    if (error.find("empty") != std::string::npos)
    {
        return "name_required";
    }
    return "input_invalid";
}

bool readKeyNames(const nlohmann::json& value, std::string* dest, int& count, std::string& error)
{
    if (!value.is_array())
    {
        error = "keys_invalid";
        return false;
    }
    if (value.size() > static_cast<std::size_t>(mh::InputMap::kMaxKeys))
    {
        error = "too_many_keys";
        return false;
    }
    count = 0;
    for (const auto& item : value)
    {
        if (!item.is_string() || item.get<std::string>().empty())
        {
            error = "key_invalid";
            return false;
        }
        dest[count++] = item.get<std::string>();
    }
    return true;
}

bool readInputBindings(const nlohmann::json& value, mh::InputActionDesc& action, std::string& error)
{
    if (!value.is_array())
    {
        error = "bindings_invalid";
        return false;
    }
    action.keyCount = 0;
    action.mouseCount = 0;
    action.gamepadCount = 0;
    for (const auto& item : value)
    {
        if (item.is_string())
        {
            if (item.get<std::string>().empty())
            {
                error = "key_invalid";
                return false;
            }
            if (action.keyCount >= mh::InputMap::kMaxKeys)
            {
                error = "too_many_keys";
                return false;
            }
            action.keys[action.keyCount++] = item.get<std::string>();
            continue;
        }
        if (!item.is_object())
        {
            error = "bindings_invalid";
            return false;
        }
        const bool hasKey = item.contains("key");
        const bool hasMouse = item.contains("mouse");
        const bool hasGamepad = item.contains("gamepad");
        if (static_cast<int>(hasKey) + static_cast<int>(hasMouse) + static_cast<int>(hasGamepad) != 1)
        {
            error = "bindings_invalid";
            return false;
        }
        if (hasGamepad)
        {
            if (!item["gamepad"].is_string() || item["gamepad"].get<std::string>().empty())
            {
                error = "gamepad_invalid";
                return false;
            }
            if (action.gamepadCount >= mh::InputMap::kMaxGamepad)
            {
                error = "too_many_gamepad";
                return false;
            }
            action.gamepad[action.gamepadCount++] = item["gamepad"].get<std::string>();
            continue;
        }
        if (hasKey)
        {
            if (!item["key"].is_string() || item["key"].get<std::string>().empty())
            {
                error = "key_invalid";
                return false;
            }
            if (action.keyCount >= mh::InputMap::kMaxKeys)
            {
                error = "too_many_keys";
                return false;
            }
            action.keys[action.keyCount++] = item["key"].get<std::string>();
            continue;
        }
        if (!item["mouse"].is_string() || item["mouse"].get<std::string>().empty())
        {
            error = "mouse_invalid";
            return false;
        }
        if (action.mouseCount >= mh::InputMap::kMaxMice)
        {
            error = "too_many_mice";
            return false;
        }
        action.mice[action.mouseCount++] = item["mouse"].get<std::string>();
    }
    return true;
}


bool pathIsUnderRoot(const std::filesystem::path& path, const std::filesystem::path& root)
{
    const std::filesystem::path rel = path.lexically_relative(root);
    if (rel.empty() || rel.is_absolute())
    {
        return false;
    }
    for (const auto& part : rel)
    {
        if (part == "..")
        {
            return false;
        }
    }
    return true;
}

// Resolve pathStr under Content (scene source parent). Relative paths join onto Content.
// Rejects paths that escape Content after weakly_canonical / lexically_normal.
bool resolveUnderContent(
    const std::filesystem::path& contentRoot,
    const std::string& pathStr,
    std::filesystem::path& outResolved,
    std::string& errorCode)
{
    if (contentRoot.empty())
    {
        errorCode = "no_scene_path";
        return false;
    }
    std::filesystem::path path(pathStr);
    if (!path.is_absolute())
    {
        path = contentRoot / path;
    }
    std::error_code ec;
    std::filesystem::path contentCanon = std::filesystem::weakly_canonical(contentRoot, ec);
    if (ec)
    {
        contentCanon = contentRoot.lexically_normal();
    }
    std::filesystem::path resolved = std::filesystem::weakly_canonical(path, ec);
    if (ec)
    {
        resolved = path.lexically_normal();
    }
    if (!pathIsUnderRoot(resolved, contentCanon))
    {
        errorCode = "path_outside_content";
        return false;
    }
    outResolved = std::move(resolved);
    return true;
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
    return "unknown";
}

std::string applyBehaviourFieldValue(
    mh::Behaviour& behaviour, const mh::FieldDesc& field, const nlohmann::json& value)
{
    switch (field.kind)
    {
    case mh::FieldKind::Float:
        if (!value.is_number() || !field.setFloat)
        {
            return "bad_float";
        }
        field.setFloat(behaviour, value.get<float>());
        return {};
    case mh::FieldKind::Bool:
        if (!value.is_boolean() || !field.setBool)
        {
            return "bad_bool";
        }
        field.setBool(behaviour, value.get<bool>());
        return {};
    case mh::FieldKind::Int:
    case mh::FieldKind::Enum:
        if (!value.is_number_integer() || !field.setInt)
        {
            return "bad_int";
        }
        field.setInt(behaviour, value.get<int>());
        return {};
    case mh::FieldKind::String:
        if (!value.is_string() || !field.setString)
        {
            return "bad_string";
        }
        field.setString(behaviour, value.get<std::string>());
        return {};
    case mh::FieldKind::Vec3:
    {
        mh::vector3 vec{};
        if (!parseVec3(value, vec) || !field.setVec3)
        {
            return "bad_vec3";
        }
        field.setVec3(behaviour, vec);
        return {};
    }
    }
    return {};
}

std::unique_ptr<mh::Behaviour> createEditableBehaviour(mh::Scene& scene, const char* typeId)
{
    mh::BehaviourCreateContext ctx = scene.behaviourCreateContext();
    ctx.scene = &scene;
    return std::unique_ptr<mh::Behaviour>(mh::BehaviourRegistry::instance().create(typeId, ctx));
}

nlohmann::json levelScriptFieldsJson(const mh::Scene& scene)
{
    return scene.levelScriptFields().is_object() ? scene.levelScriptFields() : nlohmann::json::object();
}

void appendObjectKinds(const mh::Node& node, nlohmann::json& kinds)
{
    for (const auto& object : node.objects())
    {
        if (!object)
        {
            continue;
        }
        if (object->asGameObject())
        {
            kinds.push_back("mesh");
        }
        else if (object->asLight())
        {
            kinds.push_back("light");
        }
        else if (object->asCamera())
        {
            kinds.push_back("camera");
        }
        else if (object->asParticleEmitter())
        {
            kinds.push_back("particles");
        }
        else if (object->asSprite())
        {
            kinds.push_back("sprite");
        }
        else if (object->asTilemap())
        {
            kinds.push_back("tilemap");
        }
        else if (object->asCollider())
        {
            kinds.push_back("collider");
        }
        else if (object->asCharacterController())
        {
            kinds.push_back("character");
        }
        else if (object->asSound())
        {
            kinds.push_back("sound");
        }
        else if (object->asTerrain())
        {
            kinds.push_back("terrain");
        }
        else if (object->asLineRenderer())
        {
            kinds.push_back("line");
        }
        else if (object->asAnimator())
        {
            kinds.push_back("animator");
        }
        else if (object->asReactiveFog())
        {
            kinds.push_back("reactiveFog");
        }
        else if (object->asCloth())
        {
            kinds.push_back("cloth");
        }
        else if (object->asRope())
        {
            kinds.push_back("rope");
        }
        else if (object->asJoint())
        {
            kinds.push_back("joint");
        }
        else if (object->asVehicle())
        {
            kinds.push_back("vehicle");
        }
        else if (object->asSoftBody())
        {
            kinds.push_back("softBody");
        }
        else if (object->asRagdoll())
        {
            kinds.push_back("ragdoll");
        }
        else if (object->asSpringBones())
        {
            kinds.push_back("springBones");
        }
        else if (object->asTailAnimator())
        {
            kinds.push_back("tailAnimator");
        }
        else if (object->asWind())
        {
            kinds.push_back("wind");
        }
        else if (object->asSwarm())
        {
            kinds.push_back("swarm");
        }
        else if (object->asMeshInstances())
        {
            kinds.push_back("meshInstances");
        }
        else if (object->asVirtualGeometry())
        {
            kinds.push_back("virtualGeometry");
        }
        else if (object->asNavigation())
        {
            kinds.push_back("navigation");
        }
        else if (object->asNavAgent())
        {
            kinds.push_back("navAgent");
        }
        else if (object->asDungeonBuilder())
        {
            kinds.push_back("dungeonBuilder");
        }
        else if (object->asCityBuilder())
        {
            kinds.push_back("cityBuilder");
        }
        else if (object->asDestructible())
        {
            kinds.push_back("destructible");
        }
        else if (object->asSwarmSpawner())
        {
            kinds.push_back("swarmSpawner");
        }
        else if (object->asExpressionRig())
        {
            kinds.push_back("expressionRig");
        }
        else if (object->asPuppet())
        {
            kinds.push_back("puppet");
        }
        else if (object->asVideoPlayer())
        {
            kinds.push_back("videoPlayer");
        }
        else if (object->asCameraScreen())
        {
            kinds.push_back("cameraScreen");
        }
        else if (object->asLiquidVolume())
        {
            kinds.push_back("liquidVolume");
        }
        else if (object->asLiquidEmitter())
        {
            kinds.push_back("liquidEmitter");
        }
        else if (object->asLiquidSurface())
        {
            kinds.push_back("liquidSurface");
        }
    }
}

void collectNodes(const mh::Node& node, const std::string& path, nlohmann::json& out)
{
    nlohmann::json entry = nlohmann::json::object();
    entry["name"] = node.name();
    entry["path"] = path;
    entry["parent"] = node.parent() ? nlohmann::json(node.parent()->name()) : nlohmann::json(nullptr);
    nlohmann::json kinds = nlohmann::json::array();
    appendObjectKinds(node, kinds);
    entry["objects"] = std::move(kinds);
    out.push_back(std::move(entry));

    for (const auto& child : node.children())
    {
        if (!child)
        {
            continue;
        }
        const std::string childPath = path.empty() ? child->name() : (path + "/" + child->name());
        collectNodes(*child, childPath, out);
    }
}

void collectNodesNamed(mh::Node& node, const std::string& name, std::vector<mh::Node*>& out)
{
    if (node.name() == name)
    {
        out.push_back(&node);
    }
    for (const auto& child : node.children())
    {
        if (child)
        {
            collectNodesNamed(*child, name, out);
        }
    }
}

mh::Node* findChildNamed(mh::Node& parent, const std::string& name)
{
    for (const auto& child : parent.children())
    {
        if (child && child->name() == name)
        {
            return child.get();
        }
    }
    return nullptr;
}

// Resolve by path when path-like (contains '/'); bare name OK if unique, else ambiguous_name.
mh::Node* resolveNode(mh::Scene& scene, const std::string& nameOrPath, std::string* errorOut)
{
    if (errorOut)
    {
        errorOut->clear();
    }
    if (nameOrPath.empty())
    {
        if (errorOut)
        {
            *errorOut = "node_not_found";
        }
        return nullptr;
    }

    const bool pathLike = nameOrPath.find('/') != std::string::npos;
    if (pathLike)
    {
        std::vector<std::string> parts;
        std::string current;
        for (char ch : nameOrPath)
        {
            if (ch == '/')
            {
                if (!current.empty())
                {
                    parts.push_back(current);
                    current.clear();
                }
            }
            else
            {
                current.push_back(ch);
            }
        }
        if (!current.empty())
        {
            parts.push_back(current);
        }
        if (parts.empty())
        {
            if (errorOut)
            {
                *errorOut = "node_not_found";
            }
            return nullptr;
        }

        mh::Node* node = &scene.root();
        std::size_t index = 0;
        if (parts[0] == node->name())
        {
            index = 1;
        }
        for (; index < parts.size(); ++index)
        {
            node = findChildNamed(*node, parts[index]);
            if (!node)
            {
                if (errorOut)
                {
                    *errorOut = "node_not_found";
                }
                return nullptr;
            }
        }
        return node;
    }

    std::vector<mh::Node*> matches;
    collectNodesNamed(scene.root(), nameOrPath, matches);
    if (matches.empty())
    {
        if (errorOut)
        {
            *errorOut = "node_not_found";
        }
        return nullptr;
    }
    if (matches.size() > 1)
    {
        if (errorOut)
        {
            *errorOut = "ambiguous_name";
        }
        return nullptr;
    }
    return matches.front();
}

mh::Light* firstLight(mh::Node& node)
{
    for (const auto& object : node.objects())
    {
        if (object)
        {
            if (mh::Light* light = object->asLight())
            {
                return light;
            }
        }
    }
    return nullptr;
}

mh::Camera* firstCamera(mh::Node& node)
{
    for (const auto& object : node.objects())
    {
        if (object)
        {
            if (mh::Camera* camera = object->asCamera())
            {
                return camera;
            }
        }
    }
    return nullptr;
}

mh::GameObject* firstGameObject(mh::Node& node)
{
    for (const auto& object : node.objects())
    {
        if (object)
        {
            if (mh::GameObject* go = object->asGameObject())
            {
                return go;
            }
        }
    }
    return nullptr;
}

mh::Terrain* firstTerrain(mh::Node& node)
{
    for (const auto& object : node.objects())
    {
        if (object)
        {
            if (mh::Terrain* terrain = object->asTerrain())
            {
                return terrain;
            }
        }
    }
    return nullptr;
}

mh::ParticleEmitter* firstParticle(mh::Node& node)
{
    for (const auto& object : node.objects())
    {
        if (object)
        {
            if (mh::ParticleEmitter* emitter = object->asParticleEmitter())
            {
                return emitter;
            }
        }
    }
    return nullptr;
}

mh::Sound* firstSound(mh::Node& node)
{
    for (const auto& object : node.objects())
    {
        if (object)
        {
            if (mh::Sound* sound = object->asSound())
            {
                return sound;
            }
        }
    }
    return nullptr;
}

mh::Collider* firstCollider(mh::Node& node)
{
    for (const auto& object : node.objects())
    {
        if (object)
        {
            if (mh::Collider* collider = object->asCollider())
            {
                return collider;
            }
        }
    }
    return nullptr;
}


std::string toLowerCopy(std::string s)
{
    for (char& ch : s)
    {
        ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
    }
    return s;
}

bool parseLayerMask(const nlohmann::json& value, std::uint32_t& out)
{
    if (value.is_number_integer())
    {
        const int raw = value.get<int>();
        if (raw >= 0 && raw < mh::kMaxCollisionLayers && mh::collisionLayers().used[raw])
        {
            out = 1u << raw;
            return true;
        }
        if (raw > 0)
        {
            out = static_cast<std::uint32_t>(raw);
            return true;
        }
        return false;
    }
    if (!value.is_string())
    {
        return false;
    }
    const int index = mh::findCollisionLayer(value.get<std::string>());
    if (index < 0)
    {
        return false;
    }
    out = 1u << index;
    return true;
}

const char* layerMaskName(std::uint32_t mask)
{
    for (int i = 0; i < mh::kMaxCollisionLayers; ++i)
    {
        if (mask == (1u << i))
        {
            return mh::collisionLayerName(i);
        }
    }
    return "Custom";
}

nlohmann::json floatOverLifetimeJson(const mh::FloatOverLifetimeModule& module);

nlohmann::json axisCurveJson(const mh::FloatCurve& curve)
{
    mh::FloatOverLifetimeModule module;
    module.enabled = true;
    module.curve = curve;
    nlohmann::json blob = floatOverLifetimeJson(module);
    blob.erase("enabled");
    return blob;
}

nlohmann::json positionOverLifetimeJson(const mh::ParticleEmitter::PositionOverLifetime& path)
{
    return {
        {"enabled", path.enabled},
        {"x", axisCurveJson(path.x)},
        {"y", axisCurveJson(path.y)},
        {"z", axisCurveJson(path.z)},
    };
}

nlohmann::json rotation3DJson(const mh::ParticleEmitter::Rotation3D& turn)
{
    const auto axes = [](const mh::vector3& v) { return nlohmann::json::array({v.x, v.y, v.z}); };
    return {
        {"enabled", turn.enabled},
        {"startMin", axes(turn.startMin)},
        {"startMax", axes(turn.startMax)},
        {"velocityMin", axes(turn.velocityMin)},
        {"velocityMax", axes(turn.velocityMax)},
        {"accelerationMin", axes(turn.accelerationMin)},
        {"accelerationMax", axes(turn.accelerationMax)},
        {"curves", turn.curves},
        {"x", axisCurveJson(turn.x)},
        {"y", axisCurveJson(turn.y)},
        {"z", axisCurveJson(turn.z)},
        {"aboutAxis", turn.aboutAxis},
        {"axisMin", axes(turn.axisMin)},
        {"axisMax", axes(turn.axisMax)},
    };
}

bool applyFloatOverLifetime(const nlohmann::json& blob, mh::FloatOverLifetimeModule& module)
{
    if (!blob.is_object())
    {
        return false;
    }
    if (blob.contains("enabled") && blob["enabled"].is_boolean())
    {
        module.enabled = blob["enabled"].get<bool>();
    }
    if (blob.contains("mode") && blob["mode"].is_string())
    {
        mh::curveModeFromName(blob["mode"].get<std::string>(), module.curve.mode);
    }
    if (blob.contains("constant") && blob["constant"].is_number())
    {
        module.curve.constant = blob["constant"].get<float>();
    }
    if (blob.contains("constantMax") && blob["constantMax"].is_number())
    {
        module.curve.constantMax = blob["constantMax"].get<float>();
    }
    const auto readKeys = [&blob](const char* name, mh::AnimCurve& curve) {
        if (!blob.contains(name) || !blob[name].is_array())
        {
            return;
        }
        curve.keys.clear();
        for (const auto& entry : blob[name])
        {
            if (!entry.is_object())
            {
                continue;
            }
            mh::AnimCurve::Key keyframe;
            keyframe.t = entry.value("t", 0.f);
            keyframe.v = entry.value("v", 1.f);
            if (entry.contains("interp") && entry["interp"].is_string())
            {
                mh::curveInterpFromName(entry["interp"].get<std::string>(), keyframe.interp);
            }
            if (entry.contains("in") && entry["in"].is_number() && entry.contains("out") && entry["out"].is_number())
            {
                keyframe.inTangent = entry["in"].get<float>();
                keyframe.outTangent = entry["out"].get<float>();
                keyframe.autoTangent = false;
            }
            curve.keys.push_back(keyframe);
        }
        curve.sortKeys();
    };
    readKeys("keys", module.curve.curve);
    readKeys("keysMax", module.curve.curveMax);
    return true;
}

bool applyColorOverLifetime(const nlohmann::json& blob, mh::ColorOverLifetimeModule& module)
{
    if (!blob.is_object())
    {
        return false;
    }
    if (blob.contains("enabled") && blob["enabled"].is_boolean())
    {
        module.enabled = blob["enabled"].get<bool>();
    }
    if (blob.contains("keys") && blob["keys"].is_array())
    {
        module.gradient.keys.clear();
        for (const auto& entry : blob["keys"])
        {
            if (!entry.is_object())
            {
                continue;
            }
            mh::ColorGradient::Key keyframe;
            keyframe.t = entry.value("t", 0.f);
            if (entry.contains("rgb") && entry["rgb"].is_array() && entry["rgb"].size() >= 3
                && entry["rgb"][0].is_number() && entry["rgb"][1].is_number()
                && entry["rgb"][2].is_number())
            {
                keyframe.rgb = {
                    entry["rgb"][0].get<float>(),
                    entry["rgb"][1].get<float>(),
                    entry["rgb"][2].get<float>()};
            }
            else
            {
                keyframe.rgb = {
                    entry.value("r", 1.f),
                    entry.value("g", 1.f),
                    entry.value("b", 1.f)};
            }
            keyframe.a = entry.value("a", 1.f);
            module.gradient.keys.push_back(keyframe);
        }
        module.gradient.sortKeys();
    }
    return true;
}

nlohmann::json floatOverLifetimeJson(const mh::FloatOverLifetimeModule& module)
{
    nlohmann::json blob = nlohmann::json::object();
    blob["enabled"] = module.enabled;
    blob["mode"] = mh::curveModeName(module.curve.mode);
    blob["constant"] = module.curve.constant;
    const auto keysJson = [](const mh::AnimCurve& curve) {
        nlohmann::json keys = nlohmann::json::array();
        for (const mh::AnimCurve::Key& key : curve.keys)
        {
            nlohmann::json entry = {{"t", key.t}, {"v", key.v}, {"interp", mh::curveInterpName(key.interp)}};
            if (!key.autoTangent)
            {
                entry["in"] = key.inTangent;
                entry["out"] = key.outTangent;
            }
            keys.push_back(std::move(entry));
        }
        return keys;
    };
    blob["keys"] = keysJson(module.curve.curve);
    if (module.curve.random())
    {
        blob["constantMax"] = module.curve.constantMax;
        blob["keysMax"] = keysJson(module.curve.curveMax);
    }
    return blob;
}

nlohmann::json colorOverLifetimeJson(const mh::ColorOverLifetimeModule& module)
{
    nlohmann::json blob = nlohmann::json::object();
    blob["enabled"] = module.enabled;
    nlohmann::json keys = nlohmann::json::array();
    for (const mh::ColorGradient::Key& key : module.gradient.keys)
    {
        keys.push_back({{"t", key.t}, {"rgb", vec3Json(key.rgb)}, {"a", key.a}});
    }
    blob["keys"] = std::move(keys);
    blob["random"] = module.random;
    nlohmann::json keysMax = nlohmann::json::array();
    for (const mh::ColorGradient::Key& key : module.gradientMax.keys)
    {
        keysMax.push_back({{"t", key.t}, {"rgb", vec3Json(key.rgb)}, {"a", key.a}});
    }
    blob["keysMax"] = std::move(keysMax);
    return blob;
}

// The random mode of Color over Lifetime: "random" and "keysMax", the other gradient,
// given as "keys" is.
bool applyColorOverLifetimeRandom(const nlohmann::json& blob, mh::ColorOverLifetimeModule& module)
{
    if (!blob.is_object())
    {
        return false;
    }
    if (blob.contains("keysMax"))
    {
        if (!blob["keysMax"].is_array())
        {
            return false;
        }
        mh::ColorOverLifetimeModule other;
        nlohmann::json keys = nlohmann::json::object();
        keys["keys"] = blob["keysMax"];
        if (!applyColorOverLifetime(keys, other))
        {
            return false;
        }
        module.gradientMax = other.gradient;
    }
    if (blob.contains("random"))
    {
        if (!blob["random"].is_boolean())
        {
            return false;
        }
        module.random = blob["random"].get<bool>();
    }
    return true;
}

mh::Sprite* firstSprite(mh::Node& node)
{
    for (const auto& object : node.objects())
    {
        if (object)
        {
            if (mh::Sprite* sprite = object->asSprite())
            {
                return sprite;
            }
        }
    }
    return nullptr;
}

mh::Tilemap* firstTilemap(mh::Node& node)
{
    for (const auto& object : node.objects())
    {
        if (object)
        {
            if (mh::Tilemap* map = object->asTilemap())
            {
                return map;
            }
        }
    }
    return nullptr;
}

mh::CharacterController* firstCharacter(mh::Node& node)
{
    for (const auto& object : node.objects())
    {
        if (object)
        {
            if (mh::CharacterController* character = object->asCharacterController())
            {
                return character;
            }
        }
    }
    return nullptr;
}

bool applyTweenDesc(const nlohmann::json& entry, mh::ui::DocumentWidget::TweenDesc& tween)
{
    if (!entry.is_object())
    {
        return false;
    }
    if (entry.contains("property") && entry["property"].is_string())
    {
        tween.property = entry["property"].get<std::string>();
    }
    if (entry.contains("style") && entry["style"].is_string())
    {
        tween.style = entry["style"].get<std::string>();
    }
    if (entry.contains("ease") && entry["ease"].is_string())
    {
        tween.ease = entry["ease"].get<std::string>();
    }
    if (entry.contains("duration") && entry["duration"].is_number())
    {
        tween.duration = entry["duration"].get<float>();
    }
    if (entry.contains("fromX") && entry["fromX"].is_number())
    {
        tween.fromX = entry["fromX"].get<float>();
    }
    if (entry.contains("fromY") && entry["fromY"].is_number())
    {
        tween.fromY = entry["fromY"].get<float>();
    }
    if (entry.contains("toX") && entry["toX"].is_number())
    {
        tween.toX = entry["toX"].get<float>();
    }
    if (entry.contains("toY") && entry["toY"].is_number())
    {
        tween.toY = entry["toY"].get<float>();
    }
    if (entry.contains("from") && entry["from"].is_number())
    {
        tween.from = entry["from"].get<float>();
    }
    if (entry.contains("to") && entry["to"].is_number())
    {
        tween.to = entry["to"].get<float>();
    }
    if (entry.contains("playOnStart") && entry["playOnStart"].is_boolean())
    {
        tween.playOnStart = entry["playOnStart"].get<bool>();
    }
    return true;
}

nlohmann::json tweenDescJson(const mh::ui::DocumentWidget::TweenDesc& tween)
{
    return nlohmann::json{
        {"property", tween.property},
        {"style", tween.style},
        {"ease", tween.ease},
        {"duration", tween.duration},
        {"fromX", tween.fromX},
        {"fromY", tween.fromY},
        {"toX", tween.toX},
        {"toY", tween.toY},
        {"from", tween.from},
        {"to", tween.to},
        {"playOnStart", tween.playOnStart},
    };
}

void appendNodeDetailProps(const mh::Scene& scene, const mh::Node& node, nlohmann::json& entry)
{
    // A linked instance of a prefab says which.
    if (!node.prefabLink().empty())
    {
        entry["prefab"] = node.prefabLink();
    }
    nlohmann::json kinds = nlohmann::json::array();
    std::string video;
    std::string meshId;
    std::string materialId;
    std::string clip;
    std::string textureFile;
    for (const auto& object : node.objects())
    {
        if (!object)
        {
            continue;
        }
        if (const mh::GameObject* go = object->asGameObject())
        {
            kinds.push_back("mesh");
            if (meshId.empty())
            {
                if (go->ghost() > 1.0e-5f)
                {
                    entry["ghost"] = go->ghost();
                }
                const mh::vector3& rim = go->ghostColor();
                const bool whiteRim = rim.x > 1.f - 1.0e-4f && rim.x < 1.f + 1.0e-4f &&
                                       rim.y > 1.f - 1.0e-4f && rim.y < 1.f + 1.0e-4f &&
                                       rim.z > 1.f - 1.0e-4f && rim.z < 1.f + 1.0e-4f;
                if (!whiteRim)
                {
                    entry["ghostColor"] = vec3Json(rim);
                }
                meshId = scene.idOf(go->mesh());
                if (!go->materials().empty())
                {
                    materialId = scene.idOf(go->materials().front());
                }
            }
        }
        else if (object->asLight())
        {
            kinds.push_back("light");
        }
        else if (object->asCamera())
        {
            kinds.push_back("camera");
        }
        else if (object->asParticleEmitter())
        {
            kinds.push_back("particles");
        }
        else if (const mh::Sprite* sprite = object->asSprite())
        {
            kinds.push_back("sprite");
            if (textureFile.empty())
            {
                textureFile = sprite->textureFile();
            }
        }
        else if (const mh::Tilemap* map = object->asTilemap())
        {
            kinds.push_back("tilemap");
            if (textureFile.empty())
            {
                textureFile = map->textureFile();
            }
        }
        else if (object->asCollider())
        {
            kinds.push_back("collider");
        }
        else if (object->asCharacterController())
        {
            kinds.push_back("character");
        }
        else if (const mh::Sound* sound = object->asSound())
        {
            kinds.push_back("sound");
            if (clip.empty())
            {
                clip = sound->clip();
            }
            if (!entry.contains("clips") && !sound->clips().empty())
            {
                nlohmann::json clips = nlohmann::json::array();
                for (const std::string& path : sound->clips())
                {
                    clips.push_back(path);
                }
                entry["clips"] = std::move(clips);
            }
        }
        else if (object->asTerrain())
        {
            kinds.push_back("terrain");
        }
        else if (object->asLineRenderer())
        {
            kinds.push_back("line");
        }
        else if (object->asAnimator())
        {
            kinds.push_back("animator");
        }
        else if (object->asReactiveFog())
        {
            kinds.push_back("reactiveFog");
        }
        else if (object->asCloth())
        {
            kinds.push_back("cloth");
        }
        else if (object->asRope())
        {
            kinds.push_back("rope");
        }
        else if (object->asJoint())
        {
            kinds.push_back("joint");
        }
        else if (object->asVehicle())
        {
            kinds.push_back("vehicle");
        }
        else if (object->asSoftBody())
        {
            kinds.push_back("softBody");
        }
        else if (object->asRagdoll())
        {
            kinds.push_back("ragdoll");
        }
        else if (object->asSpringBones())
        {
            kinds.push_back("springBones");
        }
        else if (object->asTailAnimator())
        {
            kinds.push_back("tailAnimator");
        }
        else if (object->asWind())
        {
            kinds.push_back("wind");
        }
        else if (object->asSwarm())
        {
            kinds.push_back("swarm");
        }
        else if (object->asMeshInstances())
        {
            kinds.push_back("meshInstances");
        }
        else if (object->asVirtualGeometry())
        {
            kinds.push_back("virtualGeometry");
        }
        else if (object->asNavigation())
        {
            kinds.push_back("navigation");
        }
        else if (object->asNavAgent())
        {
            kinds.push_back("navAgent");
        }
        else if (object->asDungeonBuilder())
        {
            kinds.push_back("dungeonBuilder");
        }
        else if (object->asCityBuilder())
        {
            kinds.push_back("cityBuilder");
        }
        else if (object->asDestructible())
        {
            kinds.push_back("destructible");
        }
        else if (object->asSwarmSpawner())
        {
            kinds.push_back("swarmSpawner");
        }
        else if (object->asExpressionRig())
        {
            kinds.push_back("expressionRig");
        }
        else if (object->asPuppet())
        {
            kinds.push_back("puppet");
        }
        else if (const mh::VideoPlayer* player = object->asVideoPlayer())
        {
            kinds.push_back("videoPlayer");
            video = player->clip();
        }
        else if (object->asCameraScreen())
        {
            kinds.push_back("cameraScreen");
        }
        else if (object->asLiquidVolume())
        {
            kinds.push_back("liquidVolume");
        }
        else if (object->asLiquidEmitter())
        {
            kinds.push_back("liquidEmitter");
        }
        else if (object->asLiquidSurface())
        {
            kinds.push_back("liquidSurface");
        }
    }
    entry["objects"] = std::move(kinds);
    if (!meshId.empty())
    {
        entry["meshId"] = meshId;
    }
    if (!materialId.empty())
    {
        entry["materialId"] = materialId;
    }
    if (!clip.empty())
    {
        entry["clip"] = clip;
    }
    if (!textureFile.empty())
    {
        entry["textureFile"] = textureFile;
    }
    if (!video.empty())
    {
        entry["video"] = video;
    }
}

void collectNodesDetailed(const mh::Scene& scene, const mh::Node& node, const std::string& path, nlohmann::json& out)
{
    nlohmann::json entry = nlohmann::json::object();
    entry["name"] = node.name();
    entry["path"] = path;
    entry["parent"] = node.parent() ? nlohmann::json(node.parent()->name()) : nlohmann::json(nullptr);
    appendNodeDetailProps(scene, node, entry);
    out.push_back(std::move(entry));

    for (const auto& child : node.children())
    {
        if (!child)
        {
            continue;
        }
        const std::string childPath = path.empty() ? child->name() : (path + "/" + child->name());
        collectNodesDetailed(scene, *child, childPath, out);
    }
}

std::string nodePathOf(const mh::Node& node)
{
    std::vector<std::string> parts;
    for (const mh::Node* cur = &node; cur; cur = cur->parent())
    {
        parts.push_back(cur->name());
    }
    std::string path;
    for (auto it = parts.rbegin(); it != parts.rend(); ++it)
    {
        if (!path.empty())
        {
            path += "/";
        }
        path += *it;
    }
    return path;
}

int findUiWidgetIndexById(const mh::ui::Document& doc, const std::string& id)
{
    if (id.empty())
    {
        return -1;
    }
    for (int i = 0; i < static_cast<int>(doc.widgets.size()); ++i)
    {
        if (doc.widgets[static_cast<std::size_t>(i)].id == id)
        {
            return i;
        }
    }
    return -1;
}

int findUiAtlasIndexById(const mh::ui::Document& doc, const std::string& id)
{
    if (id.empty())
    {
        return -1;
    }
    for (int i = 0; i < static_cast<int>(doc.atlases.size()); ++i)
    {
        if (doc.atlases[static_cast<std::size_t>(i)].id == id)
        {
            return i;
        }
    }
    return -1;
}

nlohmann::json uiColorFxJson(const mh::ui::DocumentWidget& w)
{
    nlohmann::json list = nlohmann::json::array();
    for (const mh::SpriteFxOp& op : w.uiFx)
    {
        if (op.id == mh::SpriteFx::None || op.amount <= 0.f || !mh::ui::uiColorFxAllowed(op.id))
        {
            continue;
        }
        list.push_back({
            {"name", mh::Sprite::fxName(op.id)},
            {"amount", op.amount},
            {"speed", op.speed},
        });
    }
    return list;
}

nlohmann::json uiWidgetSummaryJson(const mh::ui::DocumentWidget& w)
{
    return nlohmann::json{
        {"id", w.id},
        {"type", w.type},
        {"parentId", w.parentId.empty() ? nlohmann::json(nullptr) : nlohmann::json(w.parentId)},
        {"x", w.x},
        {"y", w.y},
        {"w", w.w},
        {"h", w.h},
        {"text", w.text},
        {"textKey", w.textKey},
        {"placeholder", w.placeholder},
        {"placeholderKey", w.placeholderKey},
        {"tooltip", w.tooltip},
        {"tooltipKey", w.tooltipKey},
        {"visible", w.visible},
        {"enabled", w.enabled},
        {"alpha", w.alpha},
        {"depth", w.depth},
        {"atlas", w.atlas},
        {"sprite", w.sprite},
        {"puppet", w.puppet},
        {"expression", w.puppetExpression},
        {"video", w.video},
        {"loop", w.videoLoop},
        {"autoplay", w.videoAutoplay},
        {"volume", w.videoVolume},
        {"muted", w.videoMuted},
        {"fit", w.videoFit},
        {"anchor", w.anchor},
        {"anchorOffsetX", w.anchorOffsetX},
        {"anchorOffsetY", w.anchorOffsetY},
        {"anchorMargin", nlohmann::json::array({w.anchorMargin[0], w.anchorMargin[1], w.anchorMargin[2], w.anchorMargin[3]})},
        {"layout", w.layout.empty() ? std::string("none") : w.layout},
        {"layoutSpacing", w.layoutSpacing},
        {"layoutPadding", nlohmann::json::array({w.layoutPadding[0], w.layoutPadding[1], w.layoutPadding[2], w.layoutPadding[3]})},
        {"layoutAlign", w.layoutAlign.empty() ? std::string("start") : w.layoutAlign},
        {"layoutColumns", w.layoutColumns},
        {"layoutFit", w.layoutFit},
        {"color", nlohmann::json::array({w.color.x, w.color.y, w.color.z})},
        {"onClick", w.onClick},
        {"raycastTarget", w.raycastTarget},
        {"uiFx", uiColorFxJson(w)},
        {"uiFxColor", nlohmann::json::array({w.uiFxColor.x, w.uiFxColor.y, w.uiFxColor.z})},
    };
}

// The anchor and layout fields of ui_create and ui_set (anchor, anchorMargin, layout,
// layoutSpacing, layoutPadding, layoutAlign, layoutColumns, layoutFit) onto w. Refused with a
// code and w unchanged on a bad value.
bool applyUiLayoutParams(const nlohmann::json& params, mh::ui::DocumentWidget& w, std::string& error)
{
    const auto sides = [&params](const char* key, float out[4]) {
        if (!params.contains(key))
        {
            return true;
        }
        const nlohmann::json& value = params[key];
        if (!value.is_array() || value.size() != 4)
        {
            return false;
        }
        for (std::size_t side = 0; side < 4; ++side)
        {
            if (!value[side].is_number())
            {
                return false;
            }
        }
        for (std::size_t side = 0; side < 4; ++side)
        {
            out[side] = value[side].get<float>();
        }
        return true;
    };
    mh::ui::DocumentWidget next = w;
    std::string parseError;
    if (params.contains("anchor"))
    {
        mh::ui::Anchor anchor = mh::ui::Anchor::None;
        if (!params["anchor"].is_string() || !mh::ui::parseAnchor(params["anchor"].get<std::string>(), anchor, parseError))
        {
            error = "bad_anchor";
            return false;
        }
        next.anchor = mh::ui::anchorToString(anchor);
    }
    if (!sides("anchorMargin", next.anchorMargin))
    {
        error = "bad_anchor_margin";
        return false;
    }
    if (params.contains("layout"))
    {
        mh::ui::Layout layout = mh::ui::Layout::None;
        if (!params["layout"].is_string() || !mh::ui::parseLayout(params["layout"].get<std::string>(), layout, parseError))
        {
            error = "bad_layout";
            return false;
        }
        next.layout = layout == mh::ui::Layout::None ? std::string() : mh::ui::layoutToString(layout);
    }
    if (params.contains("layoutAlign"))
    {
        mh::ui::LayoutAlign align = mh::ui::LayoutAlign::Start;
        if (!params["layoutAlign"].is_string() || !mh::ui::parseLayoutAlign(params["layoutAlign"].get<std::string>(), align, parseError))
        {
            error = "bad_layout_align";
            return false;
        }
        next.layoutAlign = align == mh::ui::LayoutAlign::Start ? std::string() : mh::ui::layoutAlignToString(align);
    }
    if (params.contains("layoutSpacing"))
    {
        if (!params["layoutSpacing"].is_number())
        {
            error = "bad_layout_spacing";
            return false;
        }
        next.layoutSpacing = params["layoutSpacing"].get<float>();
    }
    if (!sides("layoutPadding", next.layoutPadding))
    {
        error = "bad_layout_padding";
        return false;
    }
    if (params.contains("layoutColumns"))
    {
        if (!params["layoutColumns"].is_number_integer() || params["layoutColumns"].get<int>() < 1 || params["layoutColumns"].get<int>() > 64)
        {
            error = "bad_layout_columns";
            return false;
        }
        next.layoutColumns = params["layoutColumns"].get<int>();
    }
    if (params.contains("layoutFit"))
    {
        if (!params["layoutFit"].is_boolean())
        {
            error = "bad_layout_fit";
            return false;
        }
        next.layoutFit = params["layoutFit"].get<bool>();
    }
    w = std::move(next);
    return true;
}

// The video fields of ui_create and ui_set (video, loop, autoplay, volume, muted, fit) onto w.
// They belong to video widgets only. Refused with a code and w unchanged on a bad value.
bool applyUiVideoParams(const nlohmann::json& params, mh::ui::DocumentWidget& w, std::string& error)
{
    static const char* kKeys[] = {"video", "loop", "autoplay", "volume", "muted", "fit"};
    bool any = false;
    for (const char* key : kKeys)
    {
        any = any || params.contains(key);
    }
    if (!any)
    {
        return true;
    }
    if (w.type != "video")
    {
        error = "video_fields_video_only";
        return false;
    }
    mh::ui::DocumentWidget next = w;
    if (params.contains("video"))
    {
        if (!params["video"].is_string() || params["video"].get<std::string>().empty())
        {
            error = "bad_video";
            return false;
        }
        next.video = params["video"].get<std::string>();
    }
    const auto flag = [&](const char* key, bool& out) {
        if (!params.contains(key))
        {
            return true;
        }
        if (!params[key].is_boolean())
        {
            error = std::string("bad_") + key;
            return false;
        }
        out = params[key].get<bool>();
        return true;
    };
    if (!flag("loop", next.videoLoop) || !flag("autoplay", next.videoAutoplay) || !flag("muted", next.videoMuted))
    {
        return false;
    }
    if (params.contains("volume"))
    {
        if (!params["volume"].is_number() || params["volume"].get<float>() < 0.f || params["volume"].get<float>() > 1.f)
        {
            error = "bad_volume";
            return false;
        }
        next.videoVolume = params["volume"].get<float>();
    }
    if (params.contains("fit"))
    {
        mh::ui::VideoFit fit = mh::ui::VideoFit::Contain;
        if (!params["fit"].is_string() || !mh::ui::parseVideoFit(params["fit"].get<std::string>(), fit))
        {
            error = "bad_fit";
            return false;
        }
        next.videoFit = params["fit"].get<std::string>();
    }
    w = std::move(next);
    return true;
}

nlohmann::json atlasSpriteJson(const mh::ui::SpriteData& s)
{
    return nlohmann::json{
        {"name", s.name},
        {"x", s.x},
        {"y", s.y},
        {"w", s.w},
        {"h", s.h},
        {"borderL", s.borderL},
        {"borderR", s.borderR},
        {"borderT", s.borderT},
        {"borderB", s.borderB},
    };
}

bool parsePrimitiveKind(const std::string& kind, PrimitiveKind& out)
{
    if (kind == "cube")
    {
        out = PrimitiveKind::Cube;
        return true;
    }
    if (kind == "pyramid")
    {
        out = PrimitiveKind::Pyramid;
        return true;
    }
    if (kind == "sphere")
    {
        out = PrimitiveKind::Sphere;
        return true;
    }
    if (kind == "cone")
    {
        out = PrimitiveKind::Cone;
        return true;
    }
    return false;
}

// Absolute path, or a path relative to the project folder (the scene file's parent).
// The source may live outside the project: Import copies it into Source/.
std::filesystem::path resolveImportSource(
    const std::string& pathStr,
    const std::filesystem::path& projectDir,
    std::string& errorCode)
{
    errorCode.clear();
    if (pathStr.empty())
    {
        errorCode = "path_required";
        return {};
    }
    std::filesystem::path raw = mh::pathFromUtf8(pathStr);
    if (raw.empty())
    {
        errorCode = "path_required";
        return {};
    }
    if (!raw.is_absolute())
    {
        if (projectDir.empty())
        {
            errorCode = "no_scene_path";
            return {};
        }
        raw = projectDir / raw;
    }
    std::error_code ec;
    if (!std::filesystem::is_regular_file(raw, ec))
    {
        errorCode = "file_not_found";
        return {};
    }
    return raw;
}
// What each platform has of its own in the project's graphics, and what the game goes by
// there with it: for get_project_info and set_build_settings.
nlohmann::json platformGraphicsAnswer(const ProjectGraphics& graphics)
{
    nlohmann::json platforms = nlohmann::json::object();
    for (const char* platform : {"windows", "mac", "linux", "web"})
    {
        nlohmann::json own = nlohmann::json::object();
        // What project.json has for the platform that the editor does not take: the values
        // given here are without it, and the game reads the file as it is.
        nlohmann::json unread = nlohmann::json::object();
        const auto kept = graphics.platforms.find(platform);
        if (kept != graphics.platforms.end())
        {
            nlohmann::json parsed = nlohmann::json::parse(kept->second.own, nullptr, false);
            if (parsed.is_object())
            {
                own = std::move(parsed);
            }
            parsed = nlohmann::json::parse(kept->second.unread, nullptr, false);
            if (parsed.is_object())
            {
                unread = std::move(parsed);
            }
        }
        const ProjectGraphics there = graphics.forPlatform(platform);
        platforms[platform] = {{"own", std::move(own)},
                               {"unread", std::move(unread)},
                               // The page of a web package draws with WebGPU whatever the project says.
                               {"renderer", std::string(platform) == "web" ? std::string("webgpu") : there.renderer},
                               {"width", there.width},
                               {"height", there.height},
                               {"fullscreen", there.fullscreen},
                               {"antiAliasing", there.antiAliasing},
                               {"renderScale", there.renderScale},
                               {"shadowQuality", there.shadowQuality},
                               {"lodBias", there.lod.bias},
                               {"textureCompression", there.textureCompression},
                               {"maxTextureSize", there.maxTextureSize}};
    }
    return platforms;
}

} // namespace

nlohmann::json Editor::handleMcpRequest(const nlohmann::json& request)
{
    const std::string type = request.value("type", "");
    const nlohmann::json& params = paramsOf(request);

    if (type.empty())
    {
        return errResult(request, "missing_type");
    }

    if (type == "ping")
    {
        return okResult(
            request,
            {
                {"pong", true},
                {"listening", m_mcp.listening()},
                {"port", m_mcp.port()},
            });
    }

    if (type == "list_nodes")
    {
        nlohmann::json nodes = nlohmann::json::array();
        collectNodesDetailed(scene(), scene().root(), scene().root().name(), nodes);
        return okResult(request, {{"nodes", std::move(nodes)}});
    }

    if (type == "get_selection")
    {
        if (!m_selected)
        {
            return okResult(request, {{"selected", nullptr}});
        }
        return okResult(request, {{"selected", m_selected->name()}});
    }

    if (type == "select_node")
    {
        std::string nodeResolveError;

        mh::Node* node = resolveNode(scene(), params.value("name", ""), &nodeResolveError);

        if (!node)

        {

            return errResult(request, nodeResolveError.empty() ? "node_not_found" : nodeResolveError);

        }
        clearUiSelection();
        m_selected = node;
        return okResult(request, {{"selected", node->name()}});
    }

    if (type == "set_editor_view")
    {
        // The viewport's own camera: the 2D view or the orbit one, where it looks and how far.
        bool view2d = m_view2d;
        if (params.contains("mode"))
        {
            const std::string mode = params["mode"].is_string() ? params["mode"].get<std::string>() : std::string("?");
            if (mode == "2d")
            {
                view2d = true;
            }
            else if (mode == "3d")
            {
                view2d = false;
            }
            else
            {
                return errResult(request, "bad_mode");
            }
        }
        mh::vector3 target = m_target;
        if (params.contains("target") && !parseVec3(params["target"], target))
        {
            return errResult(request, "bad_target");
        }
        float distance = m_distance;
        if (params.contains("distance"))
        {
            if (!params["distance"].is_number() || !(params["distance"].get<float>() > 0.f))
            {
                return errResult(request, "bad_distance");
            }
            distance = params["distance"].get<float>();
        }
        // In the 2D view, how much of the world's height is shown, in place of a distance.
        float height = 0.f;
        if (params.contains("height"))
        {
            if (!params["height"].is_number() || !(params["height"].get<float>() > 0.f))
            {
                return errResult(request, "bad_height");
            }
            height = params["height"].get<float>();
        }
        // The 2D view's grid, how far apart its lines are, and whether what is moved keeps to them.
        if (params.contains("grid") && !params["grid"].is_boolean())
        {
            return errResult(request, "bad_grid");
        }
        if (params.contains("snap") && !params["snap"].is_boolean())
        {
            return errResult(request, "bad_snap");
        }
        if (params.contains("gridSize") && (!params["gridSize"].is_number() || !(params["gridSize"].get<float>() > 0.f)))
        {
            return errResult(request, "bad_grid_size");
        }
        if (params.contains("grid"))
        {
            m_grid2d = params["grid"].get<bool>();
        }
        if (params.contains("snap"))
        {
            m_snap2d = params["snap"].get<bool>();
        }
        if (params.contains("gridSize"))
        {
            m_grid2dSize = std::clamp(params["gridSize"].get<float>(), 0.01f, 1024.f);
        }
        m_view2d = view2d;
        m_target = target;
        m_distance = std::clamp(distance, 0.05f, 2000.f);
        if (height > 0.f)
        {
            constexpr float kDegToRad = 3.14159265358979323846f / 180.f;
            m_distance = std::clamp(height * 0.5f / std::max(std::tan(m_fovY * 0.5f * kDegToRad), 1.0e-4f), 0.05f, 2000.f);
        }
        m_orbiting = false;
        m_panning = false;
        return okResult(
            request,
            {{"mode", m_view2d ? "2d" : "3d"},
             {"target", vec3Json(m_target)},
             {"distance", m_distance},
             {"height", 2.f * editorHalfHeight2d()},
             {"grid", m_grid2d},
             {"gridSize", m_grid2dSize},
             {"snap", m_snap2d}});
    }

    if (type == "frame_node")
    {
        std::string nodeResolveError;
        mh::Node* node = resolveNode(scene(), params.value("name", params.value("path", "")), &nodeResolveError);
        if (!node)
        {
            return errResult(request, nodeResolveError.empty() ? "node_not_found" : nodeResolveError);
        }
        clearUiSelection();
        m_selected = node;
        m_inspectAsset = false;
        focusSelectedNode();
        return okResult(
            request,
            {{"name", node->name()},
             {"path", nodePathOf(*node)},
             {"target", vec3Json(m_target)},
             {"distance", m_distance}});
    }

    if (type == "create_node")
    {
        const std::string kind = params.value("kind", "empty");
        const std::string name = params.value("name", "");
        const std::string parentName = params.value("parent", "");
        mh::Node* parent = nullptr;
        if (parentName.empty())
        {
            parent = createParent();
        }
        else
        {
            std::string parentResolveError;
            parent = resolveNode(scene(), parentName, &parentResolveError);
            if (!parent)
            {
                return errResult(
                    request,
                    parentResolveError == "ambiguous_name" ? "ambiguous_name" : "parent_not_found");
            }
        }
        if (!parent)
        {
            return errResult(request, "parent_not_found");
        }

        mh::Node* created = nullptr;
        if (kind == "empty")
        {
            created = scene().createEmptyNode(parent, name.empty() ? "Node" : name);
        }
        else if (kind == "light")
        {
            created = scene().createLightNode(parent, name.empty() ? "Light" : name);
        }
        else if (kind == "camera")
        {
            created = scene().createCameraNode(parent, name.empty() ? "Camera" : name);
        }
        else if (kind == "particles")
        {
            created = scene().createParticleNode(parent, name.empty() ? "Particles" : name);
        }
        else if (kind == "line")
        {
            created = scene().createLineNode(parent, name.empty() ? "Line" : name);
        }
        else if (kind == "reactiveFog" || kind == "reactivefog" || kind == "fog")
        {
            created = scene().createReactiveFogNode(parent, name.empty() ? "Reactive Fog" : name);
        }
        else if (kind == "cloth")
        {
            created = scene().createClothNode(parent, name.empty() ? "Cloth" : name);
        }
        else if (kind == "rope")
        {
            created = scene().createRopeNode(parent, name.empty() ? "Rope" : name);
        }
        else if (kind == "ragdoll")
        {
            created = scene().createRagdollNode(parent, name.empty() ? "Ragdoll" : name);
        }
        else if (kind == "springBones" || kind == "springbones")
        {
            created = scene().createSpringBonesNode(parent, name.empty() ? "Spring Bones" : name);
        }
        else if (kind == "tailAnimator" || kind == "tailanimator")
        {
            created = scene().createTailAnimatorNode(parent, name.empty() ? "Tail Animator" : name);
        }
        else if (kind == "wind")
        {
            created = scene().createWindNode(parent, name.empty() ? "Wind" : name);
        }
        else if (kind == "liquidVolume" || kind == "liquidvolume")
        {
            created = scene().createLiquidVolumeNode(parent, name.empty() ? "Liquid Volume" : name);
        }
        else if (kind == "liquidEmitter" || kind == "liquidemitter")
        {
            created = scene().createLiquidEmitterNode(parent, name.empty() ? "Liquid Emitter" : name);
        }
        else if (kind == "liquidSurface" || kind == "liquidsurface")
        {
            created = scene().createLiquidSurfaceNode(parent, name.empty() ? "Liquid Surface" : name);
        }
        else if (kind == "swarm")
        {
            created = scene().createSwarmNode(parent, name.empty() ? "Swarm" : name);
        }
        else if (kind == "meshInstances" || kind == "meshinstances")
        {
            created = scene().createMeshInstancesNode(parent, name.empty() ? "Mesh Instances" : name);
        }
        else if (kind == "virtualGeometry" || kind == "virtualgeometry")
        {
            created = scene().createVirtualGeometryNode(parent, name.empty() ? "Virtual Geometry" : name);
        }
        else if (kind == "navigation")
        {
            created = scene().createNavigationNode(parent, name.empty() ? "Navigation" : name);
        }
        else if (kind == "cityBuilder" || kind == "citybuilder")
        {
            created = scene().createCityBuilderNode(parent, name.empty() ? "City Builder" : name);
        }
        else if (kind == "destructible")
        {
            // On the parent itself: the node the pieces of the building are under, which the
            // call has to name.
            if (parentName.empty() || parent == &scene().root() || !scene().addDestructible(parent))
            {
                return errResult(request, "destructible_refused");
            }
            created = parent;
        }
        else if (kind == "dungeonBuilder" || kind == "dungeonbuilder")
        {
            created = scene().createDungeonBuilderNode(parent, name.empty() ? "Dungeon Builder" : name);
        }
        else if (kind == "swarmSpawner" || kind == "swarmspawner")
        {
            created = scene().createSwarmSpawnerNode(parent, name.empty() ? "Swarm Spawner" : name);
        }
        else if (kind == "terrain")
        {
            created = scene().createTerrainNode(parent, name.empty() ? "Terrain" : name);
        }
        else if (kind == "sound")
        {
            created = scene().createSoundNode(parent, name.empty() ? "Sound" : name);
        }
        else if (kind == "animator")
        {
            created = scene().createAnimatorNode(parent, name.empty() ? "Animator" : name);
        }
        else if (kind == "sprite")
        {
            created = scene().createSpriteNode(parent, name.empty() ? "Sprite" : name);
        }
        else if (kind == "tilemap")
        {
            created = scene().createTilemapNode(parent, name.empty() ? "Tilemap" : name);
        }
        else if (kind == "puppet")
        {
            created = scene().createPuppetNode(parent, name.empty() ? "Puppet" : name);
        }
        else if (kind == "videoPlayer" || kind == "videoplayer" || kind == "video")
        {
            // On the parent itself: the node with the screen's mesh.
            if (!scene().addVideoPlayer(parent))
            {
                return errResult(request, "video_player_refused");
            }
            created = parent;
        }
        else if (kind == "cameraScreen" || kind == "camerascreen")
        {
            // On the parent itself: the node with the screen's mesh.
            if (!scene().addCameraScreen(parent))
            {
                return errResult(request, "camera_screen_refused");
            }
            created = parent;
        }
        else if (kind == "expressionRig" || kind == "expressionrig")
        {
            // On the parent itself: the root of a character.
            if (!scene().addExpressionRig(parent))
            {
                return errResult(request, "expression_rig_refused");
            }
            created = parent;
        }
        else if (kind == "collider")
        {
            if (!scene().addCollider(parent))
            {
                return errResult(request, "collider_refused");
            }
            created = parent;
        }
        else if (kind == "character")
        {
            if (!scene().addCharacter(parent))
            {
                return errResult(request, "character_refused");
            }
            created = parent;
        }
        else
        {
            PrimitiveKind prim{};
            const bool isPrimitive = parsePrimitiveKind(kind, prim);
            std::string meshId = params.value("meshId", "");
            std::string materialId = params.value("materialId", "");

            if (isPrimitive)
            {
                if (meshId.empty())
                {
                    meshId = primitiveId(prim);
                }
                if (scene().hasAsset(meshId))
                {
                    if (!scene().mesh(meshId) && !scene().realizeAsset(meshId, &renderer()))
                    {
                        return errResult(request, "mesh_asset_failed");
                    }
                }
                else
                {
                    const auto contentDir = scene().sourcePath().parent_path();
                    const std::string relativeFile = projectContentRelative(primitiveFileName(prim));
                    const auto meshPath = projectCookedPath(contentDir, primitiveFileName(prim));
                    std::error_code ec;
                    std::filesystem::create_directories(meshPath.parent_path(), ec);
                    if (!std::filesystem::exists(meshPath, ec))
                    {
                        if (!writePrimitiveMesh(meshPath, prim))
                        {
                            return errResult(request, "primitive_write_failed");
                        }
                    }
                    if (!scene().addMeshAsset(meshId, relativeFile))
                    {
                        return errResult(request, "mesh_asset_failed");
                    }
                }
            }
            else if (kind == "mesh")
            {
                if (meshId.empty())
                {
                    return errResult(request, "meshId_required");
                }
                if (!ensureMeshInScene(meshId))
                {
                    return errResult(request, "mesh_not_found");
                }
            }
            else
            {
                return errResult(request, "unknown_kind");
            }

            if (!materialId.empty() && !ensureMaterialInScene(materialId))
            {
                return errResult(request, "material_not_found");
            }

            created = scene().createMeshNode(
                parent, name.empty() ? meshId : name, meshId, materialId);
        }

        if (!created)
        {
            return errResult(request, "create_failed");
        }
        clearUiSelection();
        m_selected = created;
        return okResult(request, {{"name", created->name()}});
    }

    if (type == "create_nodes")
    {
        if (m_prefabEdit)
        {
            return errResult(request, "prefab_edit_active");
        }
        if (!params.contains("nodes") || !params["nodes"].is_array())
        {
            return errResult(request, "nodes_required");
        }
        const nlohmann::json& list = params["nodes"];
        if (list.size() > 2048)
        {
            return errResult(request, "batch_too_large");
        }

        nlohmann::json results = nlohmann::json::array();
        int createdCount = 0;
        int failed = 0;
        mh::Node* last = nullptr;
        for (const nlohmann::json& spec : list)
        {
            if (!spec.is_object())
            {
                results.push_back({{"error", "bad_node"}});
                ++failed;
                continue;
            }
            const std::string name = spec.value("name", "");
            const std::string kind = spec.value("kind", "mesh");
            const std::string meshId = spec.value("meshId", spec.value("mesh", ""));
            const std::string materialId = spec.value("materialId", spec.value("material", ""));
            const std::string parentName = spec.value("parent", "");
            if (kind != "mesh")
            {
                results.push_back({{"error", "unknown_kind"}, {"name", name}});
                ++failed;
                continue;
            }
            if (meshId.empty())
            {
                results.push_back({{"error", "meshId_required"}, {"name", name}});
                ++failed;
                continue;
            }

            const nlohmann::json& xform =
                (spec.contains("transform") && spec["transform"].is_object()) ? spec["transform"] : spec;
            mh::vector3 position{};
            const bool hasPosition = xform.contains("position");
            if (hasPosition && !parseVec3(xform["position"], position))
            {
                results.push_back({{"error", "bad_position"}, {"name", name}});
                ++failed;
                continue;
            }
            mh::vector3 euler{};
            const bool hasEuler = xform.contains("euler") || xform.contains("rotation");
            if (hasEuler)
            {
                const nlohmann::json& eulerJson =
                    xform.contains("euler") ? xform["euler"] : xform["rotation"];
                if (!parseVec3(eulerJson, euler))
                {
                    results.push_back({{"error", "bad_euler"}, {"name", name}});
                    ++failed;
                    continue;
                }
            }
            mh::vector3 scale{};
            const bool hasScale = xform.contains("scale");
            if (hasScale && !parseVec3(xform["scale"], scale))
            {
                results.push_back({{"error", "bad_scale"}, {"name", name}});
                ++failed;
                continue;
            }

            mh::Node* parent = nullptr;
            if (parentName.empty())
            {
                parent = createParent();
            }
            else
            {
                std::string parentError;
                parent = resolveNode(scene(), parentName, &parentError);
                if (!parent)
                {
                    results.push_back(
                        {{"error", parentError == "ambiguous_name" ? "ambiguous_name" : "parent_not_found"},
                         {"name", name}});
                    ++failed;
                    continue;
                }
            }
            if (!parent)
            {
                results.push_back({{"error", "parent_not_found"}, {"name", name}});
                ++failed;
                continue;
            }
            if (!ensureMeshInScene(meshId))
            {
                results.push_back({{"error", "mesh_not_found"}, {"name", name}, {"meshId", meshId}});
                ++failed;
                continue;
            }
            if (!materialId.empty() && !ensureMaterialInScene(materialId))
            {
                results.push_back(
                    {{"error", "material_not_found"}, {"name", name}, {"materialId", materialId}});
                ++failed;
                continue;
            }

            mh::Node* created =
                scene().createMeshNode(parent, name.empty() ? meshId : name, meshId, materialId);
            if (!created)
            {
                results.push_back({{"error", "create_failed"}, {"name", name}});
                ++failed;
                continue;
            }
            if (hasPosition)
            {
                created->setPosition(position);
            }
            if (hasEuler)
            {
                created->setEulerDegrees(euler);
            }
            if (hasScale)
            {
                created->setScale(scale);
            }
            last = created;
            ++createdCount;
            results.push_back({{"name", created->name()}, {"path", nodePath(*created)}});
        }
        if (last)
        {
            clearUiSelection();
            m_selected = last;
        }
        return okResult(
            request,
            {{"created", createdCount}, {"failed", failed}, {"nodes", std::move(results)}});
    }

    if (type == "delete_node")
    {
        const std::string name = params.value("name", "");
        std::string nodeResolveError;

        mh::Node* node = resolveNode(scene(), name, &nodeResolveError);

        if (!node)

        {

            return errResult(request, nodeResolveError.empty() ? "node_not_found" : nodeResolveError);

        }
        if (!canDelete(node))
        {
            return errResult(request, "cannot_delete");
        }
        mh::Node* parent = node->parent();
        if (m_nameEditNode == node)
        {
            m_nameEditNode = nullptr;
        }
        for (mh::Node* selected = m_selected; selected; selected = selected->parent())
        {
            if (selected == node)
            {
                clearUiSelection();
                m_selected = parent;
                break;
            }
        }
        if (!scene().destroyNode(node))
        {
            return errResult(request, "destroy_failed");
        }
        return okResult(request, {{"deleted", name}});
    }

    if (type == "set_transform")
    {
        std::string nodeResolveError;

        mh::Node* node = resolveNode(scene(), params.value("name", ""), &nodeResolveError);

        if (!node)

        {

            return errResult(request, nodeResolveError.empty() ? "node_not_found" : nodeResolveError);

        }
        if (params.contains("position"))
        {
            mh::vector3 position{};
            if (!parseVec3(params["position"], position))
            {
                return errResult(request, "bad_position");
            }
            node->setPosition(position);
        }
        if (params.contains("euler") || params.contains("rotation"))
        {
            const nlohmann::json& eulerJson =
                params.contains("euler") ? params["euler"] : params["rotation"];
            mh::vector3 euler{};
            if (!parseVec3(eulerJson, euler))
            {
                return errResult(request, "bad_euler");
            }
            node->setEulerDegrees(euler);
        }
        if (params.contains("scale"))
        {
            mh::vector3 scale{};
            if (!parseVec3(params["scale"], scale))
            {
                return errResult(request, "bad_scale");
            }
            node->setScale(scale);
        }
        return okResult(
            request,
            {
                {"name", node->name()},
                {"position", vec3Json(node->position())},
                {"euler", vec3Json(node->eulerDegrees())},
                {"scale", vec3Json(node->scale())},
            });
    }

    if (type == "set_light")
    {
        std::string nodeResolveError;

        mh::Node* node = resolveNode(scene(), params.value("name", ""), &nodeResolveError);

        if (!node)

        {

            return errResult(request, nodeResolveError.empty() ? "node_not_found" : nodeResolveError);

        }
        mh::Light* light = firstLight(*node);
        if (!light)
        {
            return errResult(request, "no_light_on_node");
        }
        const std::string lightType = params.value("lightType", params.value("type", ""));
        if (!lightType.empty())
        {
            if (lightType == "point" || lightType == "Point")
            {
                light->setType(mh::LightType::Point);
            }
            else if (lightType == "directional" || lightType == "Directional")
            {
                light->setType(mh::LightType::Directional);
            }
            else if (lightType == "spot" || lightType == "Spot")
            {
                light->setType(mh::LightType::Spot);
                light->setCastShadows(false);
            }
            else
            {
                return errResult(request, "bad_light_type");
            }
        }
        if (params.contains("color"))
        {
            mh::vector3 color{};
            if (!parseVec3(params["color"], color))
            {
                return errResult(request, "bad_color");
            }
            light->setColor(color);
        }
        if (params.contains("intensity") && params["intensity"].is_number())
        {
            light->setIntensity(params["intensity"].get<float>());
        }
        if (params.contains("range") && params["range"].is_number())
        {
            light->setRange(params["range"].get<float>());
        }
        if (params.contains("innerCone") && params["innerCone"].is_number())
        {
            light->setInnerCone(params["innerCone"].get<float>());
        }
        if (params.contains("outerCone") && params["outerCone"].is_number())
        {
            light->setOuterCone(params["outerCone"].get<float>());
        }
        if (params.contains("castShadows") && params["castShadows"].is_boolean())
        {
            light->setCastShadows(params["castShadows"].get<bool>());
        }
        if (params.contains("shadowType") && params["shadowType"].is_string())
        {
            const std::string shadowType = params["shadowType"].get<std::string>();
            if (shadowType == "hard" || shadowType == "Hard")
            {
                light->setShadowType(mh::ShadowType::Hard);
            }
            else if (shadowType == "soft" || shadowType == "Soft")
            {
                light->setShadowType(mh::ShadowType::Soft);
            }
            else
            {
                return errResult(request, "bad_shadow_type");
            }
        }
        if (params.contains("shadowStrength") && params["shadowStrength"].is_number())
        {
            light->setShadowStrength(params["shadowStrength"].get<float>());
        }
        if (params.contains("shadowQuality") && params["shadowQuality"].is_string())
        {
            const std::string quality = params["shadowQuality"].get<std::string>();
            if (quality == "low" || quality == "Low")
            {
                light->setShadowQuality(mh::ShadowQuality::Low);
            }
            else if (quality == "medium" || quality == "Medium" || quality == "mid" || quality == "Mid")
            {
                light->setShadowQuality(mh::ShadowQuality::Medium);
            }
            else if (quality == "high" || quality == "High")
            {
                light->setShadowQuality(mh::ShadowQuality::High);
            }
            else
            {
                return errResult(request, "bad_shadow_quality");
            }
        }
        if (params.contains("angularDiameter"))
        {
            if (!params["angularDiameter"].is_number())
            {
                return errResult(request, "bad_angular_diameter");
            }
            light->setAngularDiameter(params["angularDiameter"].get<float>());
        }
        if (params.contains("shafts"))
        {
            if (!params["shafts"].is_number())
            {
                return errResult(request, "bad_shafts");
            }
            light->setShafts(params["shafts"].get<float>());
        }
        return okResult(request, {{"name", node->name()}});
    }

    if (type == "set_camera")
    {
        std::string nodeResolveError;

        mh::Node* node = resolveNode(scene(), params.value("name", ""), &nodeResolveError);

        if (!node)

        {

            return errResult(request, nodeResolveError.empty() ? "node_not_found" : nodeResolveError);

        }
        mh::Camera* camera = firstCamera(*node);
        if (!camera)
        {
            return errResult(request, "no_camera_on_node");
        }
        if (params.contains("pixelsPerUnit") && !params["pixelsPerUnit"].is_number())
        {
            return errResult(request, "bad_pixels_per_unit");
        }
        if (params.contains("integerZoom") && !params["integerZoom"].is_number_integer())
        {
            return errResult(request, "bad_integer_zoom");
        }
        // The lens passes: depth of field and vignette. Each is an object whose fields
        // are all optional, and both are checked before anything on the camera changes.
        mh::DepthOfFieldSettings focus = camera->depthOfField();
        bool focusOn = camera->postProcess().isPassEnabled("depthOfField");
        const bool hasFocus = params.contains("depthOfField");
        if (hasFocus)
        {
            const nlohmann::json& json = params["depthOfField"];
            if (!json.is_object())
            {
                return errResult(request, "bad_depth_of_field");
            }
            focusOn = true;
            if (json.contains("enabled"))
            {
                if (!json["enabled"].is_boolean())
                {
                    return errResult(request, "bad_depth_of_field");
                }
                focusOn = json["enabled"].get<bool>();
            }
            const std::pair<const char*, float*> numbers[] = {
                {"focusDistance", &focus.focusDistance},
                {"focusRange", &focus.focusRange},
                {"blurRange", &focus.blurRange},
                {"maxBlur", &focus.maxBlur},
                {"nearBlurRange", &focus.nearBlurRange}};
            if (json.contains("focusNode") && !json["focusNode"].is_string())
            {
                return errResult(request, "bad_depth_of_field");
            }
            for (const auto& entry : numbers)
            {
                if (!json.contains(entry.first))
                {
                    continue;
                }
                if (!json[entry.first].is_number())
                {
                    return errResult(request, "bad_depth_of_field");
                }
                *entry.second = json[entry.first].get<float>();
            }
            focus = mh::sanitizeDepthOfField(focus);
        }
        mh::VignetteSettings corner = camera->vignette();
        bool cornerOn = camera->postProcess().isPassEnabled("vignette");
        const bool hasCorner = params.contains("vignette");
        if (hasCorner)
        {
            const nlohmann::json& json = params["vignette"];
            if (!json.is_object())
            {
                return errResult(request, "bad_vignette");
            }
            cornerOn = true;
            if (json.contains("enabled"))
            {
                if (!json["enabled"].is_boolean())
                {
                    return errResult(request, "bad_vignette");
                }
                cornerOn = json["enabled"].get<bool>();
            }
            if (json.contains("strength"))
            {
                if (!json["strength"].is_number())
                {
                    return errResult(request, "bad_vignette");
                }
                corner.strength = mh::clampVignette(json["strength"].get<float>());
            }
        }
        // Puts a pass on the camera's stack when it is missing, and sets whether it runs.
        const auto setPass = [camera](const char* name, bool enabled) {
            bool found = false;
            for (auto& pass : camera->postProcess().passes())
            {
                if (pass.name == name)
                {
                    pass.enabled = enabled;
                    found = true;
                }
            }
            if (!found)
            {
                camera->postProcess().add(name);
                camera->postProcess().passes().back().enabled = enabled;
            }
        };
        if (hasFocus)
        {
            camera->setDepthOfField(focus);
            if (params["depthOfField"].contains("focusNode"))
            {
                camera->setFocusNode(params["depthOfField"]["focusNode"].get<std::string>());
            }
            setPass("depthOfField", focusOn);
        }
        if (hasCorner)
        {
            camera->setVignette(corner);
            setPass("vignette", cornerOn);
        }
        if (params.contains("fov") && params["fov"].is_number())
        {
            camera->setFovY(params["fov"].get<float>());
        }
        if (params.contains("near") && params["near"].is_number())
        {
            camera->setNearPlane(params["near"].get<float>());
        }
        if (params.contains("far") && params["far"].is_number())
        {
            camera->setFarPlane(params["far"].get<float>());
        }
        if (params.contains("drawToFarPlane") && params["drawToFarPlane"].is_boolean())
        {
            camera->setDrawToFarPlane(params["drawToFarPlane"].get<bool>());
        }
        if (params.contains("priority") && params["priority"].is_number_integer())
        {
            camera->setPriority(params["priority"].get<int>());
        }
        if (params.contains("enabled") && params["enabled"].is_boolean())
        {
            camera->setEnabled(params["enabled"].get<bool>());
        }
        if (params.contains("cullingMask") && params["cullingMask"].is_number_unsigned())
        {
            camera->setCullingMask(params["cullingMask"].get<std::uint32_t>());
        }
        if (params.contains("background"))
        {
            mh::vector3 background{};
            if (!parseVec3(params["background"], background))
            {
                return errResult(request, "bad_background");
            }
            camera->setBackground(background);
        }
        if (params.contains("projection") && params["projection"].is_string())
        {
            const std::string projection = params["projection"].get<std::string>();
            if (projection == "orthographic" || projection == "ortho")
            {
                camera->setOrthographic(true);
            }
            else if (projection == "perspective")
            {
                camera->setOrthographic(false);
            }
            else if (!projection.empty())
            {
                return errResult(request, "bad_projection");
            }
        }
        if (params.contains("orthoSize") && params["orthoSize"].is_number())
        {
            camera->setOrthoSize(params["orthoSize"].get<float>());
        }
        if (params.contains("pixelsPerUnit"))
        {
            camera->setPixelsPerUnit(params["pixelsPerUnit"].get<float>());
        }
        if (params.contains("integerZoom"))
        {
            camera->setIntegerZoom(params["integerZoom"].get<int>());
        }
        if (params.value("makeMain", false))
        {
            scene().setMainCamera(camera);
        }
        return okResult(
            request,
            {
                {"name", node->name()},
                {"projection", camera->orthographic() ? "orthographic" : "perspective"},
                {"orthoSize", camera->orthoSize()},
                {"pixelsPerUnit", camera->pixelsPerUnit()},
                {"integerZoom", camera->integerZoom()},
                {"drawToFarPlane", camera->drawToFarPlane()},
                {"depthOfField",
                 {{"enabled", camera->postProcess().isPassEnabled("depthOfField")},
                  {"focusDistance", camera->depthOfField().focusDistance},
                  {"focusRange", camera->depthOfField().focusRange},
                  {"blurRange", camera->depthOfField().blurRange},
                  {"maxBlur", camera->depthOfField().maxBlur},
                  {"nearBlurRange", camera->depthOfField().nearBlurRange},
                  {"focusNode", camera->focusNode()}}},
                {"vignette",
                 {{"enabled", camera->postProcess().isPassEnabled("vignette")},
                  {"strength", camera->vignette().strength}}},
            });
    }

    if (type == "assign_mesh_material")
    {
        std::string nodeResolveError;

        mh::Node* node = resolveNode(scene(), params.value("name", ""), &nodeResolveError);

        if (!node)

        {

            return errResult(request, nodeResolveError.empty() ? "node_not_found" : nodeResolveError);

        }
        mh::GameObject* go = firstGameObject(*node);
        if (!go)
        {
            return errResult(request, "no_mesh_object");
        }
        if (params.contains("meshId"))
        {
            const std::string meshId = params.value("meshId", "");
            if (!meshId.empty())
            {
                if (!ensureMeshInScene(meshId))
                {
                    return errResult(request, "mesh_not_found");
                }
                go->setMesh(scene().mesh(meshId));
            }
        }
        if (params.contains("materialId"))
        {
            const std::string materialId = params.value("materialId", "");
            if (materialId.empty())
            {
                go->setMaterial(nullptr);
            }
            else
            {
                if (!ensureMaterialInScene(materialId))
                {
                    return errResult(request, "material_not_found");
                }
                go->setMaterial(scene().material(materialId));
            }
        }
        return okResult(
            request,
            {
                {"name", node->name()},
                {"meshId", scene().idOf(go->mesh())},
                {"materialId",
                 go->materials().empty() ? "" : scene().idOf(go->materials().front())},
            });
    }

    if (type == "set_ghost")
    {
        std::string nodeResolveError;
        mh::Node* node = resolveNode(scene(), params.value("name", ""), &nodeResolveError);
        if (!node)
        {
            return errResult(request, nodeResolveError.empty() ? "node_not_found" : nodeResolveError);
        }
        mh::GameObject* go = firstGameObject(*node);
        if (!go)
        {
            return errResult(request, "no_mesh_object");
        }
        // Validate both fields before writing, so a bad color leaves the amount alone.
        float nextAmount = go->ghost();
        bool setAmount = false;
        if (params.contains("amount"))
        {
            if (!params["amount"].is_number())
            {
                return errResult(request, "bad_ghost");
            }
            nextAmount = params["amount"].get<float>();
            setAmount = true;
        }
        mh::vector3 nextColor = go->ghostColor();
        bool setColor = false;
        if (params.contains("color"))
        {
            if (!parseVec3(params["color"], nextColor))
            {
                return errResult(request, "bad_color");
            }
            setColor = true;
        }
        if (setAmount)
        {
            go->setGhost(nextAmount);
        }
        if (setColor)
        {
            go->setGhostColor(nextColor);
        }
        return okResult(
            request,
            {
                {"name", node->name()},
                {"path", nodePathOf(*node)},
                {"ghost", go->ghost()},
                {"ghostColor", vec3Json(go->ghostColor())},
            });
    }

    if (type == "save_scene")
    {
        if (scene().sourcePath().empty() && m_scenePath.empty())
        {
            return errResult(request, "no_scene_path");
        }
        saveScene();
        if (scene().sourcePath().empty())
        {
            return errResult(request, "save_failed");
        }
        // The scene's UI document is written with it; a widget it cannot write (a sprite with no
        // atlas) leaves it unsaved, and the log says why.
        if (m_uiDocumentOpen && m_uiDocumentDiskDirty && isSceneBoundUiDocument())
        {
            return errResult(request, "ui_not_saved: the scene was saved, its UI document " + scene().uiFile() + " was not (see the log)");
        }
        return okResult(request, {{"path", scene().sourcePath().generic_string()}});
    }

    if (type == "list_behaviour_types")
    {
        nlohmann::json types = nlohmann::json::array();
        for (const mh::BehaviourDesc* desc : mh::BehaviourRegistry::instance().listTypes())
        {
            if (!desc || !desc->typeId)
            {
                continue;
            }
            nlohmann::json entry = nlohmann::json::object();
            entry["typeId"] = desc->typeId;
            entry["displayName"] = desc->displayName ? desc->displayName : desc->typeId;
            entry["sessionOnly"] = desc->sessionOnly;
            nlohmann::json fields = nlohmann::json::array();
            for (std::size_t i = 0; i < desc->fieldCount; ++i)
            {
                const mh::FieldDesc& field = desc->fields[i];
                if (!field.name)
                {
                    continue;
                }
                fields.push_back({{"name", field.name}, {"kind", fieldKindName(field.kind)}});
            }
            entry["fields"] = std::move(fields);
            types.push_back(std::move(entry));
        }
        return okResult(request, {{"types", std::move(types)}});
    }

    if (type == "list_node_behaviours")
    {
        std::string nodeResolveError;

        mh::Node* node = resolveNode(scene(), params.value("name", ""), &nodeResolveError);

        if (!node)

        {

            return errResult(request, nodeResolveError.empty() ? "node_not_found" : nodeResolveError);

        }
        nlohmann::json behaviours = nlohmann::json::array();
        for (mh::Behaviour* behaviour : m_behaviours.behavioursForNode(node))
        {
            if (!behaviour)
            {
                continue;
            }
            nlohmann::json entry = nlohmann::json::object();
            entry["typeId"] = behaviour->typeId();
            entry["unknown"] = false;
            if (const mh::BehaviourDesc* desc =
                    mh::BehaviourRegistry::instance().find(behaviour->typeId().c_str()))
            {
                entry["fields"] = mh::BehaviourRegistry::writeFields(*behaviour, *desc);
            }
            behaviours.push_back(std::move(entry));
        }
        for (const nlohmann::json& unknown : node->unknownBehaviours())
        {
            nlohmann::json entry = unknown;
            entry["unknown"] = true;
            behaviours.push_back(std::move(entry));
        }
        return okResult(request, {{"name", node->name()}, {"behaviours", std::move(behaviours)}});
    }

    if (type == "attach_behaviour")
    {
        const std::string typeId = params.value("typeId", "");
        std::string nodeResolveError;

        mh::Node* node = resolveNode(scene(), params.value("name", ""), &nodeResolveError);

        if (!node)

        {

            return errResult(request, nodeResolveError.empty() ? "node_not_found" : nodeResolveError);

        }
        if (!tryAddBehaviour(node, typeId.c_str()))
        {
            return errResult(request, "attach_failed");
        }
        if (params.contains("fields") && params["fields"].is_object())
        {
            if (mh::Behaviour* behaviour = m_behaviours.findByType(node, typeId.c_str()))
            {
                if (const mh::BehaviourDesc* desc =
                        mh::BehaviourRegistry::instance().find(typeId.c_str()))
                {
                    mh::BehaviourRegistry::applyFields(*behaviour, *desc, params["fields"]);
                }
            }
        }
        clearUiSelection();
        m_selected = node;
        return okResult(request, {{"name", node->name()}, {"typeId", typeId}});
    }

    if (type == "remove_behaviour")
    {
        const std::string typeId = params.value("typeId", "");
        std::string nodeResolveError;

        mh::Node* node = resolveNode(scene(), params.value("name", ""), &nodeResolveError);

        if (!node)

        {

            return errResult(request, nodeResolveError.empty() ? "node_not_found" : nodeResolveError);

        }
        if (mh::Behaviour* behaviour = m_behaviours.findByType(node, typeId.c_str()))
        {
            if (!m_behaviours.remove(behaviour))
            {
                return errResult(request, "remove_failed");
            }
            return okResult(request, {{"removed", typeId}});
        }
        for (int i = static_cast<int>(node->unknownBehaviours().size()) - 1; i >= 0; --i)
        {
            if (node->unknownBehaviours()[static_cast<std::size_t>(i)].value("type", "") == typeId)
            {
                node->removeUnknownBehaviourAt(static_cast<std::size_t>(i));
                return okResult(request, {{"removed", typeId}, {"unknown", true}});
            }
        }
        return errResult(request, "behaviour_not_found");
    }

    if (type == "set_behaviour_field")
    {
        const std::string typeId = params.value("typeId", "");
        const std::string fieldName = params.value("field", "");
        std::string nodeResolveError;

        mh::Node* node = resolveNode(scene(), params.value("name", ""), &nodeResolveError);

        if (!node)

        {

            return errResult(request, nodeResolveError.empty() ? "node_not_found" : nodeResolveError);

        }
        mh::Behaviour* behaviour = m_behaviours.findByType(node, typeId.c_str());
        if (!behaviour)
        {
            return errResult(request, "behaviour_not_found");
        }
        const mh::BehaviourDesc* desc = mh::BehaviourRegistry::instance().find(typeId.c_str());
        if (!desc || !desc->fields)
        {
            return errResult(request, "no_field_desc");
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
            return errResult(request, "field_not_found");
        }
        if (!params.contains("value"))
        {
            return errResult(request, "value_required");
        }
        const std::string valueError = applyBehaviourFieldValue(*behaviour, *field, params["value"]);
        if (!valueError.empty())
        {
            return errResult(request, valueError);
        }
        return okResult(
            request, {{"name", node->name()}, {"typeId", typeId}, {"field", fieldName}});
    }

    if (type == "get_level_script")
    {
        if (m_prefabEdit)
        {
            return errResult(request, "prefab_edit_active");
        }
        const std::string typeId = scene().levelScript();
        nlohmann::json fields = levelScriptFieldsJson(scene());
        bool loaded = false;
        if (!typeId.empty())
        {
            if (const mh::BehaviourDesc* desc = mh::BehaviourRegistry::instance().find(typeId.c_str()))
            {
                std::unique_ptr<mh::Behaviour> edit = createEditableBehaviour(scene(), typeId.c_str());
                if (edit && desc->fields)
                {
                    edit->setSourceJson(fields);
                    mh::BehaviourRegistry::applyFields(*edit, *desc, fields);
                    fields = mh::BehaviourRegistry::writeFields(*edit, *desc);
                    loaded = true;
                }
                else if (edit)
                {
                    loaded = true;
                }
            }
        }
        return okResult(
            request, {{"typeId", typeId}, {"fields", std::move(fields)}, {"loaded", loaded}});
    }

    if (type == "set_level_script")
    {
        if (m_prefabEdit)
        {
            return errResult(request, "prefab_edit_active");
        }
        if (!params.contains("typeId") || !params["typeId"].is_string())
        {
            return errResult(request, "type_required");
        }
        const std::string typeId = params["typeId"].get<std::string>();
        if (typeId.empty())
        {
            if (params.contains("fields"))
            {
                return errResult(request, "fields_invalid");
            }
            scene().setLevelScript({});
            scene().setLevelScriptFields(nlohmann::json::object());
            setStatus("Level script cleared", 3.0);
            return okResult(request, {{"typeId", ""}, {"fields", nlohmann::json::object()}});
        }
        const mh::BehaviourDesc* desc = mh::BehaviourRegistry::instance().find(typeId.c_str());
        if (!desc || !desc->create)
        {
            return errResult(request, "type_not_found");
        }
        if (params.contains("fields") && !params["fields"].is_object())
        {
            return errResult(request, "fields_invalid");
        }
        const bool same = typeId == scene().levelScript();
        if (same && !params.contains("fields"))
        {
            return okResult(
                request, {{"typeId", typeId}, {"fields", levelScriptFieldsJson(scene())}});
        }
        std::unique_ptr<mh::Behaviour> edit = createEditableBehaviour(scene(), typeId.c_str());
        if (!edit)
        {
            return errResult(request, "behaviour_not_loaded");
        }
        nlohmann::json fields = nlohmann::json::object();
        if (same)
        {
            fields = levelScriptFieldsJson(scene());
            edit->setSourceJson(fields);
            mh::BehaviourRegistry::applyFields(*edit, *desc, fields);
        }
        if (params.contains("fields"))
        {
            mh::BehaviourRegistry::applyFields(*edit, *desc, params["fields"]);
        }
        fields = mh::BehaviourRegistry::writeFields(*edit, *desc);
        scene().setLevelScript(typeId);
        scene().setLevelScriptFields(fields);
        setStatus("Level script: " + typeId, 3.0);
        return okResult(request, {{"typeId", typeId}, {"fields", std::move(fields)}});
    }

    if (type == "set_level_script_field")
    {
        if (m_prefabEdit)
        {
            return errResult(request, "prefab_edit_active");
        }
        const std::string fieldName = params.value("field", "");
        if (fieldName.empty())
        {
            return errResult(request, "field_required");
        }
        if (!params.contains("value"))
        {
            return errResult(request, "value_required");
        }
        const std::string typeId = scene().levelScript();
        if (typeId.empty())
        {
            return errResult(request, "level_script_required");
        }
        const mh::BehaviourDesc* desc = mh::BehaviourRegistry::instance().find(typeId.c_str());
        if (!desc || !desc->create)
        {
            return errResult(request, "behaviour_not_loaded");
        }
        if (!desc->fields)
        {
            return errResult(request, "no_field_desc");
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
            return errResult(request, "field_not_found");
        }
        std::unique_ptr<mh::Behaviour> edit = createEditableBehaviour(scene(), typeId.c_str());
        if (!edit)
        {
            return errResult(request, "behaviour_not_loaded");
        }
        const nlohmann::json stored = levelScriptFieldsJson(scene());
        edit->setSourceJson(stored);
        mh::BehaviourRegistry::applyFields(*edit, *desc, stored);
        const std::string valueError = applyBehaviourFieldValue(*edit, *field, params["value"]);
        if (!valueError.empty())
        {
            return errResult(request, valueError);
        }
        nlohmann::json fields = mh::BehaviourRegistry::writeFields(*edit, *desc);
        scene().setLevelScriptFields(fields);
        setStatus("Level script " + typeId + " " + fieldName, 2.5);
        return okResult(
            request, {{"typeId", typeId}, {"field", fieldName}, {"fields", std::move(fields)}});
    }

    if (type == "get_session_scripts")
    {
        nlohmann::json scripts = nlohmann::json::array();
        for (const std::string& id : m_library.sessionScripts())
        {
            scripts.push_back(id);
        }
        return okResult(
            request,
            {{"scripts", std::move(scripts)}, {"present", m_library.sessionScriptsPresent()}});
    }

    if (type == "set_session_scripts")
    {
        if (!params.contains("scripts") || !params["scripts"].is_array())
        {
            return errResult(request, "scripts_required");
        }
        std::vector<std::string> scripts;
        for (const auto& entry : params["scripts"])
        {
            if (!entry.is_string())
            {
                return errResult(request, "script_invalid");
            }
            const std::string id = entry.get<std::string>();
            if (!mh::isSessionScriptId(id))
            {
                return errResult(request, "script_invalid");
            }
            if (std::find(scripts.begin(), scripts.end(), id) != scripts.end())
            {
                return errResult(request, "script_duplicate");
            }
            if (const mh::BehaviourDesc* desc = mh::BehaviourRegistry::instance().find(id.c_str()))
            {
                if (!desc->sessionOnly)
                {
                    return errResult(request, "not_session");
                }
            }
            scripts.push_back(id);
        }
        if (!m_library.setSessionScripts(std::move(scripts)))
        {
            return errResult(request, "library_update_failed");
        }
        nlohmann::json saved = nlohmann::json::array();
        for (const std::string& id : m_library.sessionScripts())
        {
            saved.push_back(id);
        }
        setStatus("Session scripts saved", 2.5);
        return okResult(request, {{"scripts", std::move(saved)}, {"present", true}});
    }


    if (type == "set_terrain")
    {
        std::string nodeResolveError;
        mh::Node* node = resolveNode(scene(), params.value("name", ""), &nodeResolveError);
        if (!node)
        {
            return errResult(request, nodeResolveError.empty() ? "node_not_found" : nodeResolveError);
        }
        mh::Terrain* terrain = firstTerrain(*node);
        if (!terrain)
        {
            return errResult(request, "no_terrain_on_node");
        }
        // The brush's touches are read whole before anything changes: a call with a bad one
        // changes nothing.
        struct Touch
        {
            int mode = 0;
            float x = 0.f;
            float z = 0.f;
            float radius = 1.f;
            float amount = 0.f;
            float falloff = 0.5f;
            float height = 0.f;
        };
        std::vector<Touch> sculpts;
        std::vector<Touch> paints;
        const auto readTouch = [](const nlohmann::json& item, Touch& out) {
            if (!item.is_object() || !item.contains("at") || !item["at"].is_array() || item["at"].size() != 2 ||
                !item["at"][0].is_number() || !item["at"][1].is_number())
            {
                return false;
            }
            out.x = item["at"][0].get<float>();
            out.z = item["at"][1].get<float>();
            // A number too large for a place is none.
            if (!std::isfinite(out.x) || !std::isfinite(out.z))
            {
                return false;
            }
            if (item.contains("radius"))
            {
                if (!item["radius"].is_number() || !(item["radius"].get<float>() > 0.f) || item["radius"].get<float>() > 10000.f)
                {
                    return false;
                }
                out.radius = item["radius"].get<float>();
            }
            if (item.contains("falloff"))
            {
                if (!item["falloff"].is_number() || item["falloff"].get<float>() < 0.f || item["falloff"].get<float>() > 1.f)
                {
                    return false;
                }
                out.falloff = item["falloff"].get<float>();
            }
            return true;
        };
        if (params.contains("sculpt"))
        {
            if (!params["sculpt"].is_array() || params["sculpt"].size() > 4096)
            {
                return errResult(request, "bad_sculpt");
            }
            for (const auto& item : params["sculpt"])
            {
                Touch touch;
                const std::string mode = item.is_object() && item.contains("mode") && item["mode"].is_string() ? item["mode"].get<std::string>() : "raise";
                touch.mode = mode == "raise" ? 0 : (mode == "lower" ? 1 : (mode == "smooth" ? 2 : (mode == "flatten" ? 3 : -1)));
                if (touch.mode < 0 || !readTouch(item, touch))
                {
                    return errResult(request, "bad_sculpt");
                }
                touch.amount = 1.f;
                if (item.contains("amount"))
                {
                    const bool share = touch.mode >= 2;
                    if (!item["amount"].is_number() || item["amount"].get<float>() < 0.f || item["amount"].get<float>() > (share ? 1.f : 10000.f))
                    {
                        return errResult(request, "bad_sculpt");
                    }
                    touch.amount = item["amount"].get<float>();
                }
                if (item.contains("height"))
                {
                    if (!item["height"].is_number() || !std::isfinite(item["height"].get<float>()))
                    {
                        return errResult(request, "bad_sculpt");
                    }
                    touch.height = item["height"].get<float>();
                }
                else if (touch.mode == 3)
                {
                    return errResult(request, "bad_sculpt");
                }
                sculpts.push_back(touch);
            }
        }
        if (params.contains("paint"))
        {
            if (!params["paint"].is_array() || params["paint"].size() > 4096)
            {
                return errResult(request, "bad_paint");
            }
            for (const auto& item : params["paint"])
            {
                Touch touch;
                const std::string layer = item.is_object() && item.contains("layer") && item["layer"].is_string() ? item["layer"].get<std::string>() : "";
                touch.mode = layer == "grass" ? 0 : (layer == "dirt" ? 1 : (layer == "rock" ? 2 : (layer == "snow" ? 3 : (layer == "none" ? -1 : -2))));
                if (touch.mode < -1 || !readTouch(item, touch))
                {
                    return errResult(request, "bad_paint");
                }
                touch.amount = 1.f;
                if (item.contains("opacity"))
                {
                    if (!item["opacity"].is_number() || item["opacity"].get<float>() < 0.f || item["opacity"].get<float>() > 1.f)
                    {
                        return errResult(request, "bad_paint");
                    }
                    touch.amount = item["opacity"].get<float>();
                }
                paints.push_back(touch);
            }
        }
        for (const char* key : {"clearSculpt", "clearPaint"})
        {
            if (params.contains(key) && !params[key].is_boolean())
            {
                return errResult(request, std::string("bad_") + key);
            }
        }
        if (params.contains("read") &&
            (!params["read"].is_array() || params["read"].size() > 4096 ||
             !std::all_of(params["read"].begin(), params["read"].end(), [](const nlohmann::json& item) {
                 return item.is_array() && item.size() == 2 && item[0].is_number() && item[1].is_number() &&
                        std::isfinite(item[0].get<float>()) && std::isfinite(item[1].get<float>());
             })))
        {
            return errResult(request, "bad_read");
        }
        // What can refuse the call is settled before anything is set: a refused call changes
        // nothing. The touches are given in the world: x and z of a place, a radius, the
        // metres a raise or a lower moves the ground, and a height for flatten.
        const mh::Matrix4 terrainWorld = node->worldMatrix();
        const mh::Matrix4 toTerrain = terrainWorld.inverse();
        const float across = std::max(mh::vector3{terrainWorld.m[0], terrainWorld.m[1], terrainWorld.m[2]}.length(), 1.0e-6f);
        const float upward = std::max(mh::vector3{terrainWorld.m[4], terrainWorld.m[5], terrainWorld.m[6]}.length(), 1.0e-6f);
        // No more samples under all the brushes of a call than the editor works through in
        // a few seconds, on the grid the call leaves.
        {
            // As setResolution and setMapSize keep what they are given.
            const int side = params.contains("resolution") && params["resolution"].is_number_integer()
                ? std::clamp(params["resolution"].get<int>(), mh::Terrain::kMinResolution, mh::Terrain::kMaxResolution)
                : terrain->resolution();
            const float mapSize = params.contains("mapSize") && params["mapSize"].is_number()
                ? std::max(params["mapSize"].get<float>(), 0.01f)
                : terrain->mapSize();
            const float spacing = mapSize / static_cast<float>(std::max(side - 1, 1));
            double samples = 0.0;
            const auto under = [&](const Touch& touch, double cost) {
                const double wide = std::min(2.0 * static_cast<double>(touch.radius / across) / static_cast<double>(spacing) + 2.0, static_cast<double>(side));
                samples += wide * wide * cost;
            };
            for (const Touch& touch : sculpts)
            {
                // Smoothing reads the samples round each one.
                under(touch, touch.mode == 2 ? 4.0 : 1.0);
            }
            for (const Touch& touch : paints)
            {
                under(touch, 1.0);
            }
            if (samples > 64.0e6)
            {
                return errResult(request, "too_many_samples");
            }
        }
        const bool setsMaterial = params.contains("materialId");
        const std::string materialId = setsMaterial ? params.value("materialId", "") : std::string{};
        mh::Material* givenMaterial = nullptr;
        if (!materialId.empty())
        {
            givenMaterial = ensureMaterialInScene(materialId) ? scene().material(materialId) : nullptr;
            if (!givenMaterial)
            {
                return errResult(request, "material_not_found");
            }
        }
        bool needsRegen = false;
        if (params.contains("resolution") && params["resolution"].is_number_integer())
        {
            terrain->setResolution(params["resolution"].get<int>());
            needsRegen = true;
        }
        if (params.contains("mapSize") && params["mapSize"].is_number())
        {
            terrain->setMapSize(params["mapSize"].get<float>());
            needsRegen = true;
        }
        if (params.contains("maxHeight") && params["maxHeight"].is_number())
        {
            terrain->setMaxHeight(params["maxHeight"].get<float>());
            needsRegen = true;
        }
        if (params.contains("noiseScale") && params["noiseScale"].is_number())
        {
            terrain->setNoiseScale(params["noiseScale"].get<float>());
            needsRegen = true;
        }
        if (params.contains("seed") && params["seed"].is_number_unsigned())
        {
            terrain->setSeed(params["seed"].get<std::uint32_t>());
            needsRegen = true;
        }
        else if (params.contains("seed") && params["seed"].is_number_integer())
        {
            terrain->setSeed(static_cast<std::uint32_t>(params["seed"].get<int>()));
            needsRegen = true;
        }
        if (params.contains("octaves") && params["octaves"].is_number_integer())
        {
            terrain->setOctaves(params["octaves"].get<int>());
            needsRegen = true;
        }
        if (params.contains("lacunarity") && params["lacunarity"].is_number())
        {
            terrain->setLacunarity(params["lacunarity"].get<float>());
            needsRegen = true;
        }
        if (params.contains("gain") && params["gain"].is_number())
        {
            terrain->setGain(params["gain"].get<float>());
            needsRegen = true;
        }
        if (params.contains("uvTiles") && params["uvTiles"].is_number())
        {
            terrain->setUvTiles(params["uvTiles"].get<float>());
            needsRegen = true;
        }
        bool blendOnly = false;
        if (params.contains("worldTiling") && params["worldTiling"].is_number())
        {
            terrain->setWorldTiling(params["worldTiling"].get<float>());
            blendOnly = true;
        }
        if (params.contains("heightDirtStart") && params["heightDirtStart"].is_number())
        {
            terrain->setHeightDirtStart(params["heightDirtStart"].get<float>());
            blendOnly = true;
        }
        if (params.contains("heightRockStart") && params["heightRockStart"].is_number())
        {
            terrain->setHeightRockStart(params["heightRockStart"].get<float>());
            blendOnly = true;
        }
        if (params.contains("heightSnowStart") && params["heightSnowStart"].is_number())
        {
            terrain->setHeightSnowStart(params["heightSnowStart"].get<float>());
            blendOnly = true;
        }
        if (params.contains("slopeStart") && params["slopeStart"].is_number())
        {
            terrain->setSlopeStart(params["slopeStart"].get<float>());
            blendOnly = true;
        }
        if (params.contains("slopeFull") && params["slopeFull"].is_number())
        {
            terrain->setSlopeFull(params["slopeFull"].get<float>());
            blendOnly = true;
        }
        if (params.contains("triplanarStrength") && params["triplanarStrength"].is_number())
        {
            terrain->setTriplanarStrength(params["triplanarStrength"].get<float>());
            blendOnly = true;
        }
        if (blendOnly)
        {
            terrain->syncMaterial();
        }
        if (setsMaterial)
        {
            terrain->setMaterialId(materialId);
            terrain->setMaterial(givenMaterial ? givenMaterial : scene().untexturedMaterial());
            needsRegen = true;
        }
        const bool forceRegen = params.value("regenerate", false);
        if (needsRegen || forceRegen)
        {
            terrain->regenerate();
        }
        if (params.value("clearSculpt", false))
        {
            terrain->clearSculpt();
        }
        if (params.value("clearPaint", false))
        {
            terrain->clearPaint();
        }
        const auto inTerrain = [&](float x, float y, float z) {
            return mh::vector3{
                toTerrain.m[0] * x + toTerrain.m[4] * y + toTerrain.m[8] * z + toTerrain.m[12],
                toTerrain.m[1] * x + toTerrain.m[5] * y + toTerrain.m[9] * z + toTerrain.m[13],
                toTerrain.m[2] * x + toTerrain.m[6] * y + toTerrain.m[10] * z + toTerrain.m[14]};
        };
        int touched = 0;
        // The mesh is made once for all the touches of the call.
        terrain->beginTouches();
        for (const Touch& touch : sculpts)
        {
            const mh::vector3 at = inTerrain(touch.x, touch.height, touch.z);
            const mh::TerrainSculpt mode = touch.mode == 0 ? mh::TerrainSculpt::Raise
                                                           : (touch.mode == 1 ? mh::TerrainSculpt::Lower
                                                                              : (touch.mode == 2 ? mh::TerrainSculpt::Smooth : mh::TerrainSculpt::Flatten));
            // Metres of the world for a raise or a lower; a share of the way for the others.
            const float amount = touch.mode <= 1 ? touch.amount / upward : touch.amount;
            touched += terrain->sculpt(mode, at.x, at.z, touch.radius / across, amount, touch.falloff, at.y) ? 1 : 0;
        }
        for (const Touch& touch : paints)
        {
            const mh::vector3 at = inTerrain(touch.x, 0.f, touch.z);
            touched += terrain->paint(touch.mode, at.x, at.z, touch.radius / across, touch.amount, touch.falloff) ? 1 : 0;
        }
        terrain->endTouches();
        if (terrain->colliderStale())
        {
            terrain->rebuildCollider();
        }
        nlohmann::json result = {
            {"name", node->name()},
            {"resolution", terrain->resolution()},
            {"mapSize", terrain->mapSize()},
            {"maxHeight", terrain->maxHeight()},
            {"noiseScale", terrain->noiseScale()},
            {"seed", terrain->seed()},
            {"materialId", terrain->materialId()},
            {"sculpted", terrain->sculpted()},
            {"painted", terrain->painted()},
        };
        if (!sculpts.empty() || !paints.empty())
        {
            result["touched"] = touched;
        }
        if (params.contains("read"))
        {
            // The ground's height in the world at each place, null off the terrain.
            nlohmann::json heights = nlohmann::json::array();
            for (const auto& item : params["read"])
            {
                const mh::vector3 at = inTerrain(item[0].get<float>(), 0.f, item[1].get<float>());
                float height = 0.f;
                if (terrain->heightAt(at.x, at.z, height))
                {
                    heights.push_back(
                        terrainWorld.m[1] * at.x + terrainWorld.m[5] * height + terrainWorld.m[9] * at.z + terrainWorld.m[13]);
                }
                else
                {
                    heights.push_back(nullptr);
                }
            }
            result["heights"] = std::move(heights);
        }
        return okResult(request, result);
    }

    if (type == "set_spring_bones")
    {
        std::string nodeResolveError;
        mh::Node* node = resolveNode(scene(), params.value("name", ""), &nodeResolveError);
        if (!node)
        {
            return errResult(request, nodeResolveError.empty() ? "node_not_found" : nodeResolveError);
        }
        mh::SpringBones* springs = nullptr;
        for (const auto& object : node->objects())
        {
            if (object && object->asSpringBones())
            {
                springs = object->asSpringBones();
            }
        }
        if (!springs)
        {
            return errResult(request, "no_spring_bones_on_node");
        }
        auto vec3Of = [](const nlohmann::json& value, mh::vector3& out) {
            if (!value.is_array() || value.size() != 3 || !value[0].is_number() || !value[1].is_number() ||
                !value[2].is_number())
            {
                return false;
            }
            out = {value[0].get<float>(), value[1].get<float>(), value[2].get<float>()};
            return true;
        };
        // Parsed whole before anything is set: a refused call changes nothing.
        std::vector<mh::SpringBoneEntry> bones;
        const bool hasBones = params.contains("bones");
        if (hasBones)
        {
            if (!params["bones"].is_array())
            {
                return errResult(request, "bad_bones");
            }
            for (const auto& item : params["bones"])
            {
                mh::SpringBoneEntry entry;
                if (item.is_string())
                {
                    entry.bone = item.get<std::string>();
                }
                else if (item.is_object() && item.contains("bone") && item["bone"].is_string())
                {
                    entry.bone = item["bone"].get<std::string>();
                    entry.chain = item.value("chain", true);
                    entry.stiffness = item.value("stiffness", -1.f);
                    entry.drag = item.value("drag", -1.f);
                    entry.radius = item.value("radius", -1.f);
                    entry.forceScale = item.value("forceScale", 1.f);
                }
                if (entry.bone.empty())
                {
                    return errResult(request, "bad_bones");
                }
                bones.push_back(std::move(entry));
            }
        }
        std::vector<mh::SpringBoneCollider> colliders;
        const bool hasColliders = params.contains("colliders");
        if (hasColliders)
        {
            if (!params["colliders"].is_array())
            {
                return errResult(request, "bad_colliders");
            }
            for (const auto& item : params["colliders"])
            {
                mh::SpringBoneCollider collider;
                if (!item.is_object() || !item.contains("bone") || !item["bone"].is_string() ||
                    item["bone"].get<std::string>().empty() ||
                    (item.contains("offset") && !vec3Of(item["offset"], collider.offset)) ||
                    (item.contains("radius") && !item["radius"].is_number()))
                {
                    return errResult(request, "bad_colliders");
                }
                collider.bone = item["bone"].get<std::string>();
                collider.radius = item.value("radius", collider.radius);
                colliders.push_back(std::move(collider));
            }
        }
        mh::vector3 force;
        const bool hasForce = params.contains("force");
        if (hasForce && !vec3Of(params["force"], force))
        {
            return errResult(request, "bad_force");
        }
        if (params.contains("stiffness") && params["stiffness"].is_number())
        {
            springs->setStiffness(params["stiffness"].get<float>());
        }
        if (params.contains("drag") && params["drag"].is_number())
        {
            springs->setDrag(params["drag"].get<float>());
        }
        if (hasForce)
        {
            springs->setForce(force);
        }
        if (params.contains("radius") && params["radius"].is_number())
        {
            springs->setRadius(params["radius"].get<float>());
        }
        if (params.contains("weight") && params["weight"].is_number())
        {
            springs->setWeight(params["weight"].get<float>());
        }
        if (hasBones)
        {
            springs->setBones(std::move(bones));
        }
        if (hasColliders)
        {
            springs->setColliders(std::move(colliders));
        }
        // Which names the scene has no node for, looked for under the node's parent: the
        // character. (In Play the bones are looked for under the nearest node with an Animator.)
        mh::Node* character = node->parent() ? node->parent() : node;
        nlohmann::json missing = nlohmann::json::array();
        nlohmann::json boneList = nlohmann::json::array();
        for (const mh::SpringBoneEntry& entry : springs->bones())
        {
            boneList.push_back(entry.bone);
            if (!character->find(entry.bone))
            {
                missing.push_back(entry.bone);
            }
        }
        for (const mh::SpringBoneCollider& collider : springs->colliders())
        {
            if (!character->find(collider.bone))
            {
                missing.push_back(collider.bone);
            }
        }
        const mh::vector3 now = springs->force();
        return okResult(
            request,
            {{"name", node->name()},
             {"path", nodePath(*node)},
             {"stiffness", springs->stiffness()},
             {"drag", springs->drag()},
             {"force", {now.x, now.y, now.z}},
             {"radius", springs->radius()},
             {"weight", springs->weight()},
             {"bones", boneList},
             {"colliderCount", static_cast<int>(springs->colliders().size())},
             {"missing", missing}});
    }

    if (type == "set_tail_animator")
    {
        std::string nodeResolveError;
        mh::Node* node = resolveNode(scene(), params.value("name", ""), &nodeResolveError);
        if (!node)
        {
            return errResult(request, nodeResolveError.empty() ? "node_not_found" : nodeResolveError);
        }
        mh::TailAnimator* tail = nullptr;
        for (const auto& object : node->objects())
        {
            if (object && object->asTailAnimator())
            {
                tail = object->asTailAnimator();
            }
        }
        if (!tail)
        {
            return errResult(request, "no_tail_animator_on_node");
        }
        // Parsed whole before anything is set: a refused call changes nothing.
        std::vector<mh::TailChain> chains;
        const bool hasChains = params.contains("chains");
        if (hasChains && !mh::readTailChains(params["chains"], chains))
        {
            return errResult(request, "bad_chains");
        }
        std::vector<mh::TailCollider> colliders;
        const bool hasColliders = params.contains("colliders");
        if (hasColliders && !mh::readTailColliders(params["colliders"], colliders))
        {
            return errResult(request, "bad_colliders");
        }
        mh::TailAnimatorSettings settings = tail->settings();
        const std::string bad = mh::readTailAnimatorSettings(params, settings);
        if (!bad.empty())
        {
            // "slitheryCurve" is refused as bad_slithery_curve.
            std::string code = "bad_";
            for (const char c : bad)
            {
                if (c >= 'A' && c <= 'Z')
                {
                    code += '_';
                    code += static_cast<char>(c - 'A' + 'a');
                }
                else
                {
                    code += c;
                }
            }
            return errResult(request, code);
        }
        tail->setSettings(settings);
        if (hasChains)
        {
            tail->setChains(std::move(chains));
        }
        if (hasColliders)
        {
            tail->setColliders(std::move(colliders));
        }
        // Which names the scene has no node for. The bones are looked for under the node's
        // parent: the character. (In Play they are looked for under the nearest node with an
        // Animator.) A collider's node and the one reached for may be anywhere in the scene.
        mh::Node* character = node->parent() ? node->parent() : node;
        nlohmann::json missing = nlohmann::json::array();
        for (const mh::TailChain& chain : tail->chains())
        {
            mh::Node* first = character->find(chain.start);
            if (!first)
            {
                missing.push_back(chain.start);
            }
            else if (!chain.end.empty() && !first->find(chain.end))
            {
                missing.push_back(chain.end);
            }
        }
        const auto anywhere = [&](const std::string& name) {
            return character->find(name) != nullptr || scene().root().find(name) != nullptr;
        };
        for (const mh::TailCollider& collider : tail->colliders())
        {
            if (!anywhere(collider.node))
            {
                missing.push_back(collider.node);
            }
        }
        if (!tail->settings().ikTarget.empty() && !anywhere(tail->settings().ikTarget))
        {
            missing.push_back(tail->settings().ikTarget);
        }
        return okResult(
            request,
            {{"name", node->name()},
             {"path", nodePath(*node)},
             {"chains", mh::writeTailChains(tail->chains())},
             {"colliders", mh::writeTailColliders(tail->colliders())},
             {"settings", mh::writeTailAnimatorSettings(tail->settings())},
             {"missing", missing}});
    }

    if (type == "set_wind")
    {
        std::string nodeResolveError;
        mh::Node* node = resolveNode(scene(), params.value("name", ""), &nodeResolveError);
        if (!node)
        {
            return errResult(request, nodeResolveError.empty() ? "node_not_found" : nodeResolveError);
        }
        mh::Wind* wind = nullptr;
        for (const auto& object : node->objects())
        {
            if (object && object->asWind())
            {
                wind = object->asWind();
            }
        }
        if (!wind)
        {
            return errResult(request, "no_wind_on_node");
        }
        mh::WindSettings settings = wind->settings();
        const std::string bad = mh::readWindSettings(params, settings);
        if (!bad.empty())
        {
            std::string code = "bad_";
            for (const char c : bad)
            {
                if (c >= 'A' && c <= 'Z')
                {
                    code += '_';
                    code += static_cast<char>(c - 'A' + 'a');
                }
                else
                {
                    code += c;
                }
            }
            return errResult(request, code);
        }
        wind->setSettings(settings);
        nlohmann::json result = mh::writeWindSettings(wind->settings());
        result["name"] = node->name();
        result["path"] = nodePath(*node);
        return okResult(request, result);
    }

    if (type == "skin_mesh_chain")
    {
        std::string nodeResolveError;
        mh::Node* node = resolveNode(scene(), params.value("name", ""), &nodeResolveError);
        if (!node)
        {
            return errResult(request, nodeResolveError.empty() ? "node_not_found" : nodeResolveError);
        }
        const auto vec3Of = [](const nlohmann::json& value, mh::vector3& out) {
            if (!value.is_array() || value.size() != 3 || !value[0].is_number() || !value[1].is_number() || !value[2].is_number())
            {
                return false;
            }
            out = {value[0].get<float>(), value[1].get<float>(), value[2].get<float>()};
            return true;
        };
        mh::ChainSkinOptions options;
        if (params.contains("bones") && !params["bones"].is_number_integer())
        {
            return errResult(request, "bad_bones");
        }
        options.bones = params.value("bones", options.bones);
        if (options.bones < 1 || options.bones > 128)
        {
            return errResult(request, "bad_bones");
        }
        if (params.contains("smoothness") && !params["smoothness"].is_number())
        {
            return errResult(request, "bad_smoothness");
        }
        options.smoothness = params.value("smoothness", options.smoothness);
        if (params.contains("boneName") && (!params["boneName"].is_string() || params["boneName"].get<std::string>().empty()))
        {
            return errResult(request, "bad_bone_name");
        }
        // Left out, the editor takes the first name no bone of the character has.
        options.name = params.value("boneName", std::string());
        if (params.contains("axis") && !params["axis"].is_string())
        {
            return errResult(request, "bad_axis");
        }
        const std::string axis = params.value("axis", std::string("auto"));
        if (params.contains("from") != params.contains("to") ||
            (params.contains("from") && (!vec3Of(params["from"], options.from) || !vec3Of(params["to"], options.to))))
        {
            return errResult(request, "bad_line");
        }
        if (params.contains("points"))
        {
            if (!params["points"].is_array() || params["points"].size() < 2)
            {
                return errResult(request, "bad_points");
            }
            for (const auto& item : params["points"])
            {
                mh::vector3 point;
                if (!vec3Of(item, point))
                {
                    return errResult(request, "bad_points");
                }
                options.points.push_back(point);
            }
        }
        nlohmann::json made;
        std::string error;
        if (!skinNodeMeshToChain(*node, options, axis, made, error))
        {
            return errResult(request, error.empty() ? "skin_failed" : error);
        }
        made["name"] = node->name();
        made["path"] = nodePath(*node);
        return okResult(request, made);
    }

    if (type == "import_puppet")
    {
        const std::string pathStr = params.value("path", "");
        const std::string name = params.value("name", "");
        if (pathStr.empty())
        {
            return errResult(request, "path_required");
        }
        // The name is a file's: letters, digits, _ and -.
        bool plain = !name.empty() && name.size() <= 64;
        for (char c : name)
        {
            plain = plain && (std::isalnum(static_cast<unsigned char>(c)) || c == '_' || c == '-');
        }
        if (!plain)
        {
            return errResult(request, "bad_name");
        }
        float pixelsPerUnit = 0.f;
        if (params.contains("pixelsPerUnit"))
        {
            if (!params["pixelsPerUnit"].is_number() || !(params["pixelsPerUnit"].get<float>() > 0.f))
            {
                return errResult(request, "bad_pixels_per_unit");
            }
            pixelsPerUnit = params["pixelsPerUnit"].get<float>();
        }
        // A puppet of that name that is there gives the new one its rig, unless keepRig is false.
        const bool keepRig = !params.contains("keepRig") || !params["keepRig"].is_boolean() || params["keepRig"].get<bool>();
        // A folder of pictures, one for each part, or a layered .psd.
        std::error_code folderError;
        // As import_asset: a relative path is from the project's folder.
        std::filesystem::path source = mh::pathFromUtf8(pathStr);
        if (source.is_relative())
        {
            source = scene().sourcePath().parent_path() / source;
        }
        // An Inochi2D model (.inp, .inx) comes with its rig: nothing to keep.
        const mh::editor::PuppetImportResult made =
            std::filesystem::is_directory(source, folderError)
                ? mh::editor::importPuppetFromFolder(source, mh::contentDir(), name, pixelsPerUnit, keepRig)
                : mh::editor::isInochiPuppetFile(source)
                      ? mh::editor::importPuppetFromInochi(source, mh::contentDir(), name, pixelsPerUnit)
                      : mh::editor::importPuppetFromPsd(source, mh::contentDir(), name, pixelsPerUnit, keepRig);
        if (!made.error.empty())
        {
            return errResult(request, made.error);
        }
        nlohmann::json pieces = nlohmann::json::array();
        for (const mh::editor::PuppetImportPiece& piece : made.pieces)
        {
            pieces.push_back(
                {{"name", piece.name},
                 {"rect", {piece.left, piece.top, piece.width, piece.height}},
                 {"triangles", piece.triangles}});
        }
        return okResult(
            request,
            {{"file", made.puppetFile},
             {"texture", made.textureFile},
             {"width", made.width},
             {"height", made.height},
             {"atlasSize", made.atlasSize},
             {"pieces", pieces},
             {"rigKept", made.merged},
             {"kept", made.kept},
             {"remeshed", made.remeshed},
             {"added", made.added},
             {"dropped", made.dropped}});
    }

    if (type == "puppet_edit")
    {
        // Changes to a puppet's file, all of them or none; with no changes, what it has.
        const std::string file = params.value("file", "");
        if (file.empty())
        {
            return errResult(request, "file_required");
        }
        const std::filesystem::path path = mh::contentDir() / mh::pathFromUtf8(file);
        nlohmann::json puppet;
        std::string error;
        // create: a puppet with no picture, for shapes alone, where there is no file yet.
        const bool creating = params.contains("create");
        // What this call writes is in the project and nowhere else, a new file (and the
        // folders it needs) as one that is there: an absolute path or one with ".." would
        // write wherever it says. Looking at a file, with no ops, is as it was.
        const bool changing = params.contains("ops") && params["ops"].is_array() && !params["ops"].empty();
        if (creating || changing)
        {
            std::filesystem::path inside;
            std::string outside;
            if (!resolveUnderContent(mh::contentDir(), file, inside, outside))
            {
                return errResult(request, "bad_file: a puppet's file is inside the project");
            }
        }
        if (creating)
        {
            const nlohmann::json& create = params["create"];
            std::error_code there;
            if (std::filesystem::exists(path, there))
            {
                return errResult(request, "puppet_exists");
            }
            if (path.extension() != ".mhpuppet")
            {
                return errResult(request, "bad_file: a puppet's file ends in .mhpuppet");
            }
            const auto positive = [&](const char* key) {
                return create.is_object() && create.contains(key) && create[key].is_number() && create[key].get<float>() > 0.f;
            };
            if (!positive("width") || !positive("height") || (create.contains("pixelsPerUnit") && !positive("pixelsPerUnit")))
            {
                return errResult(request, "bad_create");
            }
            const float width = create["width"].get<float>();
            const float height = create["height"].get<float>();
            nlohmann::json origin = {width * 0.5f, height};
            if (create.contains("origin"))
            {
                const nlohmann::json& given = create["origin"];
                if (!given.is_array() || given.size() != 2 || !given[0].is_number() || !given[1].is_number())
                {
                    return errResult(request, "bad_create");
                }
                origin = given;
            }
            puppet = {{"version", 1},
                      {"width", width},
                      {"height", height},
                      {"origin", origin},
                      {"pixelsPerUnit", create.contains("pixelsPerUnit") ? create["pixelsPerUnit"].get<float>() : 1000.f},
                      {"parameters", nlohmann::json::array()},
                      {"deformers", nlohmann::json::array()},
                      {"pieces", nlohmann::json::array()}};
        }
        else if (!mh::editor::loadPuppetFile(path, puppet, error))
        {
            return errResult(request, "puppet_not_read: " + error);
        }
        const nlohmann::json ops = params.value("ops", nlohmann::json::array());
        if (!ops.is_array())
        {
            return errResult(request, "bad_ops");
        }
        if (!ops.empty() || creating)
        {
            mh::editor::PuppetAtlas atlas;
            std::string atlasError;
            const bool hasAtlas = mh::editor::loadPuppetAtlas(mh::contentDir(), puppet, atlas, atlasError);
            for (std::size_t i = 0; i < ops.size(); ++i)
            {
                if (!mh::editor::applyPuppetOp(puppet, hasAtlas ? &atlas : nullptr, ops[i], error))
                {
                    return errResult(request, "op " + std::to_string(i) + ": " + error);
                }
            }
            if (creating)
            {
                std::error_code made;
                std::filesystem::create_directories(path.parent_path(), made);
            }
            if (!mh::editor::savePuppetFile(path, puppet, error))
            {
                return errResult(request, "puppet_not_written: " + error);
            }
            reloadPuppetFile(file);
        }
        // The puppet editor shows the file as it is now, when it has it open or is asked to.
        if (params.value("open", false) || (!ops.empty() && puppetEditorHas(file)))
        {
            openPuppetEditor(file);
        }
        nlohmann::json state = mh::editor::describePuppet(puppet);
        state["file"] = file;
        state["changes"] = ops.size();
        const std::string pieceName = params.value("piece", "");
        if (!pieceName.empty())
        {
            const int index = mh::editor::findPuppetPiece(puppet, pieceName);
            if (index < 0)
            {
                return errResult(request, "piece_not_found");
            }
            state["piece"] = puppet["pieces"][static_cast<std::size_t>(index)];
        }
        return okResult(request, state);
    }

    if (type == "set_puppet")
    {
        std::string nodeResolveError;
        mh::Node* node = resolveNode(scene(), params.value("name", ""), &nodeResolveError);
        if (!node)
        {
            return errResult(request, nodeResolveError.empty() ? "node_not_found" : nodeResolveError);
        }
        mh::Puppet* puppet = nullptr;
        for (const auto& object : node->objects())
        {
            puppet = object && object->asPuppet() ? object->asPuppet() : puppet;
        }
        if (!puppet)
        {
            return errResult(request, "no_puppet_on_node");
        }
        if (params.contains("file") && !params["file"].is_string())
        {
            return errResult(request, "bad_file");
        }
        for (const char* key : {"pixelsPerUnit", "opacity"})
        {
            if (params.contains(key) && !params[key].is_number())
            {
                return errResult(request, "bad_number");
            }
        }
        mh::vector3 wrap = puppet->wrap();
        if (params.contains("wrap"))
        {
            const auto& value = params["wrap"];
            if (!value.is_array() || value.size() != 3 || !value[0].is_number() || !value[1].is_number() || !value[2].is_number())
            {
                return errResult(request, "bad_wrap");
            }
            wrap = {value[0].get<float>(), value[1].get<float>(), value[2].get<float>()};
        }
        mh::vector3 color = puppet->color();
        if (params.contains("color"))
        {
            const auto& value = params["color"];
            if (!value.is_array() || value.size() != 3 || !value[0].is_number() || !value[1].is_number() || !value[2].is_number())
            {
                return errResult(request, "bad_color");
            }
            color = {value[0].get<float>(), value[1].get<float>(), value[2].get<float>()};
        }
        if (params.contains("file") || params.value("reload", false))
        {
            // Read from disk again, also when the name is the same: the file may be new.
            const std::string file = params.contains("file") ? params["file"].get<std::string>() : puppet->file();
            mh::PuppetAsset::forget(mh::pathFromUtf8(file));
            puppet->setFile("");
            puppet->setFile(file);
        }
        if (params.contains("pixelsPerUnit"))
        {
            puppet->setPixelsPerUnit(params["pixelsPerUnit"].get<float>());
            const std::string file = puppet->file();
            puppet->setFile("");
            puppet->setFile(file);
        }
        puppet->setColor(color);
        if (params.contains("opacity")) { puppet->setOpacity(params["opacity"].get<float>()); }
        if (params.contains("flipX") && params["flipX"].is_boolean()) { puppet->setFlipX(params["flipX"].get<bool>()); }
        if (params.contains("sortingOrder") && params["sortingOrder"].is_number()) { puppet->setSortingOrder(params["sortingOrder"].get<int>()); }
        if (params.contains("lit") && params["lit"].is_boolean()) { puppet->setLit(params["lit"].get<bool>()); }
        puppet->setWrap(wrap);
        puppet->update(0.f, *node);
        const mh::PuppetAsset* asset = puppet->asset();
        // The node of the rig it follows: its own, or one over it.
        std::string rigPath;
        for (mh::Node* at = node; at && rigPath.empty(); at = at->parent())
        {
            for (const auto& object : at->objects())
            {
                if (object && object->asExpressionRig() == puppet->rig() && puppet->rig())
                {
                    rigPath = nodePath(*at);
                }
            }
        }
        return okResult(
            request,
            {{"name", node->name()},
             {"path", nodePath(*node)},
             {"file", puppet->file()},
             {"loaded", asset != nullptr},
             {"pieces", asset ? static_cast<int>(asset->pieces().size()) : 0},
             {"deformers", asset ? static_cast<int>(asset->deformers().size()) : 0},
             {"parameters", asset ? static_cast<int>(asset->parameters().size()) : 0},
             {"triangles", puppet->triangleCount()},
             {"size", {puppet->worldWidth(), puppet->worldHeight()}},
             {"pixelsPerUnit", puppet->pixelsPerUnit()},
             {"color", {puppet->color().x, puppet->color().y, puppet->color().z}},
             {"opacity", puppet->opacity()},
             {"flipX", puppet->flipX()},
             {"sortingOrder", puppet->sortingOrder()},
             {"lit", puppet->lit()},
             {"wrap", {puppet->wrap().x, puppet->wrap().y, puppet->wrap().z}},
             {"rig", rigPath}});
    }

    if (type == "set_expression_rig")
    {
        std::string nodeResolveError;
        mh::Node* node = resolveNode(scene(), params.value("name", ""), &nodeResolveError);
        if (!node)
        {
            return errResult(request, nodeResolveError.empty() ? "node_not_found" : nodeResolveError);
        }
        mh::ExpressionRig* rig = nullptr;
        for (const auto& object : node->objects())
        {
            rig = object && object->asExpressionRig() ? object->asExpressionRig() : rig;
        }
        if (!rig)
        {
            return errResult(request, "no_expression_rig_on_node");
        }
        // Refusals first, so a call that is refused changes nothing.
        struct NewParameter
        {
            std::string name;
            float minimum = 0.f;
            float maximum = 1.f;
            float rest = 0.f;
        };
        std::vector<NewParameter> newParameters;
        if (params.contains("parameters"))
        {
            if (!params["parameters"].is_array())
            {
                return errResult(request, "bad_parameters");
            }
            for (const auto& entry : params["parameters"])
            {
                if (!entry.is_object() || !entry.contains("name") || !entry["name"].is_string() ||
                    entry["name"].get<std::string>().empty())
                {
                    return errResult(request, "bad_parameters");
                }
                NewParameter made;
                made.name = entry["name"].get<std::string>();
                for (const char* key : {"min", "max", "rest"})
                {
                    if (entry.contains(key) && !entry[key].is_number())
                    {
                        return errResult(request, "bad_parameters");
                    }
                }
                made.minimum = entry.value("min", 0.f);
                made.maximum = entry.value("max", 1.f);
                made.rest = entry.value("rest", 0.f);
                newParameters.push_back(made);
            }
        }
        std::vector<std::string> removeParameters;
        if (params.contains("removeParameters"))
        {
            if (!params["removeParameters"].is_array())
            {
                return errResult(request, "bad_remove_parameters");
            }
            for (const auto& entry : params["removeParameters"])
            {
                if (!entry.is_string())
                {
                    return errResult(request, "bad_remove_parameters");
                }
                removeParameters.push_back(entry.get<std::string>());
            }
        }
        // The deformers are tried on a rig of their own, so a bad list changes nothing.
        std::string deformersText;
        std::vector<std::string> deformerParameters;
        const bool hasDeformers = params.contains("deformers");
        if (hasDeformers)
        {
            mh::ExpressionRig trial;
            std::string deformersError;
            deformersText = params["deformers"].dump();
            if (!trial.setDeformersJson(deformersText, deformersError))
            {
                return errResult(request, "bad_deformers: " + deformersError);
            }
            for (const mh::ExpressionDeformer& deformer : trial.deformers())
            {
                deformerParameters.push_back(deformer.parameter);
            }
        }
        // A value may name a parameter this same call adds, or one a deformer of it makes.
        auto known = [&](const std::string& parameter) {
            if (rig->findParameter(parameter) >= 0 ||
                std::find(deformerParameters.begin(), deformerParameters.end(), parameter) != deformerParameters.end())
            {
                return true;
            }
            for (const NewParameter& made : newParameters)
            {
                if (made.name == parameter)
                {
                    return true;
                }
            }
            return false;
        };
        std::vector<std::pair<std::string, float>> values;
        if (params.contains("values"))
        {
            if (!params["values"].is_object())
            {
                return errResult(request, "bad_values");
            }
            for (auto it = params["values"].begin(); it != params["values"].end(); ++it)
            {
                if (!it.value().is_number())
                {
                    return errResult(request, "bad_values");
                }
                if (!known(it.key()))
                {
                    return errResult(request, "unknown_parameter");
                }
                values.push_back({it.key(), it.value().get<float>()});
            }
        }
        std::vector<mh::Expression> expressions;
        const bool hasExpressions = params.contains("expressions");
        if (hasExpressions)
        {
            if (!params["expressions"].is_array())
            {
                return errResult(request, "bad_expressions");
            }
            for (const auto& item : params["expressions"])
            {
                if (!item.is_object() || !item.contains("name") || !item["name"].is_string() ||
                    item["name"].get<std::string>().empty() || !item.contains("entries") || !item["entries"].is_array())
                {
                    return errResult(request, "bad_expressions");
                }
                mh::Expression expression;
                expression.name = item["name"].get<std::string>();
                for (const auto& entry : item["entries"])
                {
                    if (!entry.is_object() || !entry.contains("parameter") || !entry["parameter"].is_string() ||
                        !entry.contains("value") || !entry["value"].is_number())
                    {
                        return errResult(request, "bad_expressions");
                    }
                    mh::ExpressionEntry made;
                    made.parameter = entry["parameter"].get<std::string>();
                    made.value = entry["value"].get<float>();
                    const std::string mode = entry.value("mode", "set");
                    if (mode != "set" && mode != "add" && mode != "multiply")
                    {
                        return errResult(request, "bad_expression_mode");
                    }
                    made.mode = mode == "add" ? mh::ExpressionMode::Add
                                              : (mode == "multiply" ? mh::ExpressionMode::Multiply : mh::ExpressionMode::Set);
                    expression.entries.push_back(made);
                }
                expressions.push_back(std::move(expression));
            }
        }
        std::string wanted;
        const bool hasExpression = params.contains("expression");
        if (hasExpression)
        {
            if (!params["expression"].is_string())
            {
                return errResult(request, "bad_expression");
            }
            wanted = params["expression"].get<std::string>();
            bool there = wanted.empty();
            if (hasExpressions)
            {
                for (const mh::Expression& expression : expressions)
                {
                    there = there || expression.name == wanted;
                }
            }
            else
            {
                there = there || rig->findExpression(wanted) >= 0;
            }
            if (!there)
            {
                return errResult(request, "unknown_expression");
            }
        }
        // The life is tried on a rig of its own, so a bad one changes nothing.
        std::string lifeText;
        const bool hasLife = params.contains("life");
        if (hasLife)
        {
            mh::ExpressionRig trial;
            std::string lifeError;
            lifeText = params["life"].dump();
            if (!trial.setLifeJson(lifeText, lifeError))
            {
                return errResult(request, "bad_life: " + lifeError);
            }
        }
        float look[2] = {0.f, 0.f};
        const bool hasLook = params.contains("look");
        if (hasLook)
        {
            const auto& value = params["look"];
            if (!value.is_array() || value.size() != 2 || !value[0].is_number() || !value[1].is_number())
            {
                return errResult(request, "bad_look");
            }
            look[0] = value[0].get<float>();
            look[1] = value[1].get<float>();
        }
        mh::vector3 lookPoint;
        const bool hasLookAt = params.contains("lookAt");
        if (hasLookAt)
        {
            const auto& value = params["lookAt"];
            if (!value.is_array() || value.size() != 3 || !value[0].is_number() || !value[1].is_number() || !value[2].is_number())
            {
                return errResult(request, "bad_look_at");
            }
            lookPoint = {value[0].get<float>(), value[1].get<float>(), value[2].get<float>()};
        }
        // A number holds the voice there; null gives it back to the Sound.
        const bool hasVoice = params.contains("voice");
        if (hasVoice && !params["voice"].is_number() && !params["voice"].is_null())
        {
            return errResult(request, "bad_voice");
        }
        float fade = 0.25f;
        if (params.contains("fade"))
        {
            if (!params["fade"].is_number())
            {
                return errResult(request, "bad_fade");
            }
            fade = std::max(0.f, params["fade"].get<float>());
        }

        for (const std::string& gone : removeParameters)
        {
            rig->removeParameter(gone);
        }
        for (const NewParameter& made : newParameters)
        {
            rig->addParameter(made.name, made.minimum, made.maximum, made.rest);
        }
        if (hasDeformers)
        {
            std::string deformersError;
            rig->setDeformersJson(deformersText, deformersError);
        }
        if (params.value("reset", false))
        {
            rig->reset();
        }
        for (const auto& value : values)
        {
            rig->setParameter(value.first, value.second);
        }
        if (hasExpressions)
        {
            rig->setExpressions(std::move(expressions));
        }
        if (hasExpression)
        {
            rig->setExpression(wanted, fade);
        }
        if (hasLife)
        {
            std::string lifeError;
            rig->setLifeJson(lifeText, lifeError);
        }
        if (hasLook)
        {
            rig->setLook(look[0], look[1]);
        }
        if (hasLookAt)
        {
            rig->lookAt(lookPoint);
        }
        if (hasVoice)
        {
            if (params["voice"].is_number())
            {
                rig->setVoice(params["voice"].get<float>());
            }
            else
            {
                rig->clearVoice();
            }
        }
        // So the answer has this call's values, not the last frame's.
        rig->update(0.f, *node);
        nlohmann::json parameters = nlohmann::json::array();
        for (int i = 0; i < rig->parameterCount(); ++i)
        {
            const mh::ExpressionParameter& parameter = *rig->parameterAt(i);
            parameters.push_back(
                {{"name", parameter.name},
                 {"min", parameter.minimum},
                 {"max", parameter.maximum},
                 {"rest", parameter.rest},
                 {"value", parameter.base},
                 {"drawn", rig->valueAt(i)}});
        }
        nlohmann::json list = nlohmann::json::array();
        for (const mh::Expression& expression : rig->expressions())
        {
            nlohmann::json entries = nlohmann::json::array();
            for (const mh::ExpressionEntry& entry : expression.entries)
            {
                entries.push_back(
                    {{"parameter", entry.parameter},
                     {"value", entry.value},
                     {"mode", entry.mode == mh::ExpressionMode::Add ? "add"
                                                                      : (entry.mode == mh::ExpressionMode::Multiply ? "multiply" : "set")}});
            }
            list.push_back({{"name", expression.name}, {"entries", entries}});
        }
        // Each deformer with how many vertices it moves: 0 is one that reaches no mesh.
        nlohmann::json deformers = nlohmann::json::parse(rig->deformersJson(), nullptr, false);
        for (std::size_t i = 0; deformers.is_array() && i < deformers.size(); ++i)
        {
            deformers[i]["vertices"] = rig->deformerVertices(static_cast<int>(i));
        }
        return okResult(
            request,
            {{"name", node->name()},
             {"path", nodePath(*node)},
             {"meshes", rig->meshCount()},
             {"parameters", parameters},
             {"expressions", list},
             {"expression", rig->expression()},
             {"deformers", deformers},
             {"life", nlohmann::json::parse(rig->lifeJson(), nullptr, false)},
             {"look", {rig->lookX(), rig->lookY()}},
             {"voice", rig->voice()}});
    }

    if (type == "set_liquid_volume" || type == "set_liquid_emitter" || type == "set_liquid_surface")
    {
        std::string nodeResolveError;
        mh::Node* node = resolveNode(scene(), params.value("name", ""), &nodeResolveError);
        if (!node)
        {
            return errResult(request, nodeResolveError.empty() ? "node_not_found" : nodeResolveError);
        }
        mh::LiquidVolume* liquid = nullptr;
        mh::LiquidEmitter* emitter = nullptr;
        mh::LiquidSurface* water = nullptr;
        for (const auto& object : node->objects())
        {
            liquid = object && object->asLiquidVolume() ? object->asLiquidVolume() : liquid;
            emitter = object && object->asLiquidEmitter() ? object->asLiquidEmitter() : emitter;
            water = object && object->asLiquidSurface() ? object->asLiquidSurface() : water;
        }
        auto readVector = [&](const nlohmann::json& from, const char* key, mh::vector3& out) {
            if (!from.contains(key) || !from[key].is_array() || from[key].size() != 3)
            {
                return false;
            }
            for (const auto& value : from[key])
            {
                if (!value.is_number())
                {
                    return false;
                }
            }
            out = {from[key][0].get<float>(), from[key][1].get<float>(), from[key][2].get<float>()};
            return true;
        };
        auto number = [&](const char* key, float& out) {
            if (params.contains(key) && params[key].is_number())
            {
                out = params[key].get<float>();
                return true;
            }
            return false;
        };
        auto flag = [&](const char* key, bool& out) {
            if (params.contains(key) && params[key].is_boolean())
            {
                out = params[key].get<bool>();
                return true;
            }
            return false;
        };
        mh::vector3 vector;
        float value = 0.f;
        bool on = false;
        const auto triple = [](const mh::vector3& v) { return nlohmann::json::array({v.x, v.y, v.z}); };
        if (type == "set_liquid_emitter")
        {
            if (!emitter)
            {
                return errResult(request, "no_liquid_emitter_on_node");
            }
            if (number("rate", value)) { emitter->setRate(value); }
            if (readVector(params, "halfSize", vector)) { emitter->setHalfSize(vector); }
            if (readVector(params, "velocity", vector)) { emitter->setVelocity(vector); }
            if (flag("drain", on)) { emitter->setDrain(on); }
            if (number("radius", value)) { emitter->setRadius(value); }
            if (flag("active", on)) { emitter->setActive(on); }
            return okResult(
                request,
                {{"name", node->name()},
                 {"path", nodePath(*node)},
                 {"rate", emitter->rate()},
                 {"halfSize", triple(emitter->halfSize())},
                 {"velocity", triple(emitter->velocity())},
                 {"drain", emitter->drain()},
                 {"radius", emitter->radius()},
                 {"active", emitter->active()}});
        }
        if (type == "set_liquid_surface")
        {
            if (!water)
            {
                return errResult(request, "no_liquid_surface_on_node");
            }
            float halfX = water->halfX();
            float halfZ = water->halfZ();
            const bool sized = number("halfX", halfX) | number("halfZ", halfZ);
            if (sized) { water->setExtents(halfX, halfZ); }
            if (number("cellSize", value)) { water->setCellSize(value); }
            if (number("waveSpeed", value)) { water->setWaveSpeed(value); }
            if (number("damping", value)) { water->setDamping(value); }
            if (number("maxWave", value)) { water->setMaxWave(value); }
            if (number("push", value)) { water->setPush(value); }
            if (readVector(params, "color", vector)) { water->setColor(vector); }
            if (number("opacity", value)) { water->setOpacity(value); }
            if (number("refraction", value)) { water->setRefraction(value); }
            if (flag("waveRefraction", on)) { water->setWaveRefraction(on); }
            if (number("reflection", value)) { water->setReflection(value); }
            if (flag("localLights", on)) { water->setLocalLights(on); }
            if (flag("buoyancy", on)) { water->setBuoyancy(on); }
            if (number("density", value)) { water->setDensity(value); }
            if (number("drag", value)) { water->setDrag(value); }
            return okResult(
                request,
                {{"name", node->name()},
                 {"path", nodePath(*node)},
                 {"halfX", water->halfX()},
                 {"halfZ", water->halfZ()},
                 {"cellSize", water->cellSize()},
                 {"waveSpeed", water->waveSpeed()},
                 {"damping", water->damping()},
                 {"maxWave", water->maxWave()},
                 {"push", water->push()},
                 {"color", triple(water->color())},
                 {"opacity", water->opacity()},
                 {"refraction", water->refraction()},
                 {"waveRefraction", water->waveRefraction()},
                 {"reflection", water->reflection()},
                 {"localLights", water->localLights()},
                 {"buoyancy", water->buoyancy()},
                 {"density", water->density()},
                 {"drag", water->drag()}});
        }
        if (!liquid)
        {
            return errResult(request, "no_liquid_volume_on_node");
        }
        // Refusals first, so a call that is refused changes nothing.
        std::string material;
        const bool hasMaterial = params.contains("material");
        if (hasMaterial)
        {
            if (!params["material"].is_string())
            {
                return errResult(request, "bad_material");
            }
            material = params["material"].get<std::string>();
            if (!material.empty() && !ensureMaterialInScene(material))
            {
                return errResult(request, "unknown_material");
            }
        }
        std::vector<mh::LiquidFill> fills;
        const bool hasFills = params.contains("fill");
        if (hasFills)
        {
            if (!params["fill"].is_array())
            {
                return errResult(request, "bad_fill");
            }
            for (const auto& entry : params["fill"])
            {
                mh::LiquidFill block;
                if (!entry.is_object() || !readVector(entry, "center", block.center) ||
                    !readVector(entry, "halfSize", block.halfSize))
                {
                    return errResult(request, "bad_fill");
                }
                fills.push_back(block);
            }
        }
        int capacity = 0;
        const bool hasCapacity = params.contains("capacity") && params["capacity"].is_number();
        if (hasCapacity)
        {
            capacity = params["capacity"].get<int>();
        }
        if (readVector(params, "extents", vector)) { liquid->setExtents(vector); }
        if (number("cellSize", value)) { liquid->setCellSize(value); }
        if (hasCapacity) { liquid->setCapacity(capacity); }
        if (number("stiffness", value)) { liquid->setStiffness(value); }
        if (number("restDensity", value)) { liquid->setRestDensity(value); }
        if (number("viscosity", value)) { liquid->setViscosity(value); }
        if (number("gravityScale", value)) { liquid->setGravityScale(value); }
        if (number("spread", value)) { liquid->setSpread(value); }
        if (flag("granular", on)) { liquid->setGranular(on); }
        if (number("frictionAngle", value)) { liquid->setFrictionAngle(value); }
        if (number("cohesion", value)) { liquid->setCohesion(value); }
        if (flag("castShadows", on)) { liquid->setCastShadows(on); }
        if (readVector(params, "color", vector)) { liquid->setColor(vector); }
        if (number("opacity", value)) { liquid->setOpacity(value); }
        if (number("refraction", value)) { liquid->setRefraction(value); }
        if (flag("waveRefraction", on)) { liquid->setWaveRefraction(on); }
        if (number("reflection", value)) { liquid->setReflection(value); }
        if (flag("localLights", on)) { liquid->setLocalLights(on); }
        if (number("surfaceLevel", value)) { liquid->setSurfaceLevel(value); }
        if (flag("drawParticles", on)) { liquid->setDrawParticles(on); }
        if (flag("buoyancy", on)) { liquid->setBuoyancy(on); }
        if (number("density", value)) { liquid->setDensity(value); }
        if (number("drag", value)) { liquid->setDrag(value); }
        if (hasMaterial) { liquid->setMaterialId(material); }
        if (hasFills) { liquid->setInitialFills(std::move(fills)); }
        nlohmann::json blocks = nlohmann::json::array();
        for (const mh::LiquidFill& block : liquid->initialFills())
        {
            blocks.push_back({{"center", triple(block.center)}, {"halfSize", triple(block.halfSize)}});
        }
        return okResult(
            request,
            {{"name", node->name()},
             {"path", nodePath(*node)},
             {"extents", triple(liquid->extents())},
             {"cellSize", liquid->cellSize()},
             {"capacity", liquid->capacity()},
             {"stiffness", liquid->stiffness()},
             {"restDensity", liquid->restDensity()},
             {"viscosity", liquid->viscosity()},
             {"gravityScale", liquid->gravityScale()},
             {"spread", liquid->spread()},
             {"granular", liquid->granular()},
             {"frictionAngle", liquid->frictionAngle()},
             {"cohesion", liquid->cohesion()},
             {"castShadows", liquid->castShadows()},
             {"color", triple(liquid->color())},
             {"opacity", liquid->opacity()},
             {"refraction", liquid->refraction()},
             {"waveRefraction", liquid->waveRefraction()},
             {"reflection", liquid->reflection()},
             {"localLights", liquid->localLights()},
             {"surfaceLevel", liquid->surfaceLevel()},
             {"drawParticles", liquid->drawParticles()},
             {"buoyancy", liquid->buoyancy()},
             {"density", liquid->density()},
             {"drag", liquid->drag()},
             {"material", liquid->materialId()},
             {"fill", blocks}});
    }

    if (type == "set_swarm" || type == "set_swarm_spawner")
    {
        std::string nodeResolveError;
        mh::Node* node = resolveNode(scene(), params.value("name", ""), &nodeResolveError);
        if (!node)
        {
            return errResult(request, nodeResolveError.empty() ? "node_not_found" : nodeResolveError);
        }
        mh::Swarm* swarm = nullptr;
        mh::SwarmSpawner* spawner = nullptr;
        for (const auto& object : node->objects())
        {
            swarm = object && object->asSwarm() ? object->asSwarm() : swarm;
            spawner = object && object->asSwarmSpawner() ? object->asSwarmSpawner() : spawner;
        }
        auto readVector = [&](const nlohmann::json& from, const char* key, mh::vector3& out) {
            if (!from.contains(key) || !from[key].is_array() || from[key].size() != 3)
            {
                return false;
            }
            for (const auto& value : from[key])
            {
                if (!value.is_number())
                {
                    return false;
                }
            }
            out = {from[key][0].get<float>(), from[key][1].get<float>(), from[key][2].get<float>()};
            return true;
        };
        auto number = [&](const char* key, float& out) {
            if (params.contains(key) && params[key].is_number())
            {
                out = params[key].get<float>();
                return true;
            }
            return false;
        };
        auto integer = [&](const char* key, int& out) {
            if (params.contains(key) && params[key].is_number())
            {
                out = params[key].get<int>();
                return true;
            }
            return false;
        };
        auto text = [&](const char* key, std::string& out) {
            if (params.contains(key) && params[key].is_string())
            {
                out = params[key].get<std::string>();
                return true;
            }
            return false;
        };
        auto flag = [&](const char* key, bool& out) {
            if (params.contains(key) && params[key].is_boolean())
            {
                out = params[key].get<bool>();
                return true;
            }
            return false;
        };
        mh::vector3 vector;
        float value = 0.f;
        int count = 0;
        bool on = false;
        std::string word;
        const auto triple = [](const mh::vector3& v) { return nlohmann::json::array({v.x, v.y, v.z}); };
        if (type == "set_swarm_spawner")
        {
            if (!spawner)
            {
                return errResult(request, "no_swarm_spawner_on_node");
            }
            if (number("rate", value)) { spawner->setRate(value); }
            if (readVector(params, "halfSize", vector)) { spawner->setHalfSize(vector); }
            if (integer("limit", count)) { spawner->setLimit(count); }
            if (flag("active", on)) { spawner->setActive(on); }
            return okResult(
                request,
                {{"name", node->name()},
                 {"path", nodePath(*node)},
                 {"rate", spawner->rate()},
                 {"halfSize", triple(spawner->halfSize())},
                 {"limit", spawner->limit()},
                 {"active", spawner->active()}});
        }
        if (!swarm)
        {
            return errResult(request, "no_swarm_on_node");
        }
        // Refusals first, so a call that is refused changes nothing.
        std::string material;
        const bool hasMaterial = params.contains("material");
        if (hasMaterial)
        {
            if (!params["material"].is_string())
            {
                return errResult(request, "bad_material");
            }
            material = params["material"].get<std::string>();
            if (!material.empty() && !ensureMaterialInScene(material))
            {
                return errResult(request, "unknown_material");
            }
        }
        std::string mesh = swarm->meshId();
        if (params.contains("mesh"))
        {
            if (!params["mesh"].is_string())
            {
                return errResult(request, "bad_mesh");
            }
            mesh = params["mesh"].get<std::string>();
            if (!mesh.empty() && !ensureMeshInScene(mesh))
            {
                return errResult(request, "unknown_mesh");
            }
        }
        // More models: a mesh id, or {"mesh", "material"}. The list replaces the one before.
        std::vector<mh::SwarmVariant> variants;
        const bool hasVariants = params.contains("variants");
        if (hasVariants)
        {
            if (!params["variants"].is_array() ||
                params["variants"].size() > static_cast<std::size_t>(mh::Swarm::kMaxVariants))
            {
                return errResult(request, "bad_variants");
            }
            for (const auto& entry : params["variants"])
            {
                mh::SwarmVariant variant;
                if (entry.is_string())
                {
                    variant.meshId = entry.get<std::string>();
                }
                else if (entry.is_object() && entry.contains("mesh") && entry["mesh"].is_string() &&
                         (!entry.contains("material") || entry["material"].is_string()))
                {
                    variant.meshId = entry["mesh"].get<std::string>();
                    variant.materialId = entry.value("material", "");
                }
                else
                {
                    return errResult(request, "bad_variants");
                }
                if (variant.meshId.empty())
                {
                    return errResult(request, "bad_variants");
                }
                if (!ensureMeshInScene(variant.meshId))
                {
                    return errResult(request, "unknown_mesh");
                }
                if (!variant.materialId.empty() && !ensureMaterialInScene(variant.materialId))
                {
                    return errResult(request, "unknown_material");
                }
                variants.push_back(std::move(variant));
            }
        }
        std::vector<mh::SwarmSpawn> spawns;
        const bool hasSpawns = params.contains("spawn");
        if (hasSpawns)
        {
            if (!params["spawn"].is_array())
            {
                return errResult(request, "bad_spawn");
            }
            for (const auto& entry : params["spawn"])
            {
                mh::SwarmSpawn batch;
                if (!entry.is_object() || !readVector(entry, "center", batch.center) || !entry.contains("count") ||
                    !entry["count"].is_number())
                {
                    return errResult(request, "bad_spawn");
                }
                readVector(entry, "halfSize", batch.halfSize);
                batch.count = entry["count"].get<int>();
                spawns.push_back(batch);
            }
        }

        if (readVector(params, "extents", vector)) { swarm->setExtents(vector); }
        if (number("cellSize", value)) { swarm->setCellSize(value); }
        if (integer("capacity", count)) { swarm->setCapacity(count); }
        if (integer("totalLimit", count)) { swarm->setTotalLimit(count); }
        if (readVector(params, "goal", vector)) { swarm->setGoal(vector); }
        if (number("agentRadius", value)) { swarm->setAgentRadius(value); }
        if (number("agentHeight", value)) { swarm->setAgentHeight(value); }
        if (number("agentSpeed", value)) { swarm->setAgentSpeed(value); }
        if (number("speedVariation", value)) { swarm->setSpeedVariation(value); }
        if (number("agentHealth", value)) { swarm->setAgentHealth(value); }
        if (number("corpseSeconds", value)) { swarm->setCorpseSeconds(value); }
        if (integer("ragdolls", count)) { swarm->setRagdolls(count); }
        if (number("agentDamage", value)) { swarm->setAgentDamage(value); }
        if (number("attackReach", value)) { swarm->setAttackReach(value); }
        if (number("attackSeconds", value)) { swarm->setAttackSeconds(value); }
        if (number("attackStrike", value)) { swarm->setAttackStrike(value); }
        if (params.contains("attackClip") && params["attackClip"].is_string()) { swarm->setAttackClip(params["attackClip"].get<std::string>()); }
        if (params.contains("statuses") && params["statuses"].is_array())
        {
            std::vector<mh::SwarmStatusType> types;
            for (const auto& entry : params["statuses"])
            {
                if (!entry.is_object() || !entry.contains("name") || !entry["name"].is_string())
                {
                    return errResult(request, "bad_statuses");
                }
                mh::SwarmStatusType type;
                type.name = entry["name"].get<std::string>();
                type.speed = entry.contains("speed") && entry["speed"].is_number() ? entry["speed"].get<float>() : 1.f;
                type.damage = entry.contains("damage") && entry["damage"].is_number() ? entry["damage"].get<float>() : 0.f;
                type.linger = entry.contains("linger") && entry["linger"].is_number() ? entry["linger"].get<float>() : 0.5f;
                type.emitter = entry.contains("emitter") && entry["emitter"].is_string() ? entry["emitter"].get<std::string>() : std::string();
                type.rate = entry.contains("rate") && entry["rate"].is_number() ? entry["rate"].get<float>() : 8.f;
                type.spread = entry.contains("spread") && entry["spread"].is_number() ? entry["spread"].get<float>() : 0.f;
                type.spreadSeconds = entry.contains("spreadSeconds") && entry["spreadSeconds"].is_number() ? entry["spreadSeconds"].get<float>() : 3.f;
                type.tintAmount = entry.contains("tintAmount") && entry["tintAmount"].is_number() ? entry["tintAmount"].get<float>() : 0.f;
                type.attack = entry.contains("attack") && entry["attack"].is_number() ? entry["attack"].get<float>() : 1.f;
                if (entry.contains("tint"))
                {
                    if (!readVector(entry, "tint", type.tint))
                    {
                        return errResult(request, "bad_statuses");
                    }
                }
                types.push_back(std::move(type));
            }
            if (static_cast<int>(types.size()) > mh::Swarm::kMaxStatusTypes)
            {
                return errResult(request, "too_many_statuses");
            }
            swarm->setStatusTypes(std::move(types));
        }
        if (flag("navAreas", on)) { swarm->setNavAreas(on); }
        if (flag("navMesh", on)) { swarm->setNavMesh(on); }
        if (number("acceleration", value)) { swarm->setAcceleration(value); }
        if (number("stepHeight", value)) { swarm->setStepHeight(value); }
        if (number("climbSpeed", value)) { swarm->setClimbSpeed(value); }
        if (number("climbCost", value)) { swarm->setClimbCost(value); }
        if (number("patience", value)) { swarm->setPatience(value); }
        if (number("crowdCost", value)) { swarm->setCrowdCost(value); }
        if (number("overClimbCost", value)) { swarm->setOverClimbCost(value); }
        if (number("pileSlope", value)) { swarm->setPileSlope(value); }
        std::string walk = swarm->walkClip();
        std::string death = swarm->deathClip();
        const bool clips = text("walkClip", walk) | text("deathClip", death);
        if (clips || mesh != swarm->meshId())
        {
            swarm->setModel(mesh, walk, death);
        }
        if (integer("poseCount", count)) { swarm->setPoseCount(count); }
        if (number("modelScale", value)) { swarm->setModelScale(value); }
        if (number("modelYaw", value)) { swarm->setModelYaw(value); }
        if (number("sizeVariation", value)) { swarm->setSizeVariation(value); }
        if (number("walkRate", value)) { swarm->setWalkRate(value); }
        if (number("lodDistance", value)) { swarm->setLodDistance(value); }
        if (number("drawDistance", value)) { swarm->setDrawDistance(value); }
        if (flag("castShadows", on)) { swarm->setCastShadows(on); }
        if (number("animationDistance", value)) { swarm->setAnimationDistance(value); }
        if (integer("farPoses", count)) { swarm->setFarPoses(count); }
        if (number("shadowDistance", value)) { swarm->setShadowDistance(value); }
        if (hasMaterial) { swarm->setMaterialId(material); }
        if (hasVariants) { swarm->setVariants(std::move(variants)); }
        if (hasSpawns) { swarm->setInitialSpawns(std::move(spawns)); }
        nlohmann::json models = nlohmann::json::array();
        for (const mh::SwarmVariant& variant : swarm->variants())
        {
            models.push_back({{"mesh", variant.meshId}, {"material", variant.materialId}});
        }
        nlohmann::json batches = nlohmann::json::array();
        for (const mh::SwarmSpawn& batch : swarm->initialSpawns())
        {
            batches.push_back({{"center", triple(batch.center)}, {"halfSize", triple(batch.halfSize)}, {"count", batch.count}});
        }
        nlohmann::json statusesJson = nlohmann::json::array();
        for (const mh::SwarmStatusType& type : swarm->statusTypes())
        {
            statusesJson.push_back({{"name", type.name}, {"speed", type.speed}, {"damage", type.damage}, {"linger", type.linger}, {"emitter", type.emitter}, {"rate", type.rate}, {"spread", type.spread}, {"spreadSeconds", type.spreadSeconds}, {"tint", triple(type.tint)}, {"tintAmount", type.tintAmount}, {"attack", type.attack}});
        }
        return okResult(
            request,
            {{"name", node->name()},
             {"path", nodePath(*node)},
             {"extents", triple(swarm->extents())},
             {"cellSize", swarm->cellSize()},
             {"capacity", swarm->capacity()},
             {"totalLimit", swarm->totalLimit()},
             {"goal", triple(swarm->goal())},
             {"agentRadius", swarm->agentRadius()},
             {"agentHeight", swarm->agentHeight()},
             {"agentSpeed", swarm->agentSpeed()},
             {"speedVariation", swarm->speedVariation()},
             {"agentHealth", swarm->agentHealth()},
             {"corpseSeconds", swarm->corpseSeconds()},
             {"ragdolls", swarm->ragdolls()},
             {"agentDamage", swarm->agentDamage()},
             {"attackReach", swarm->attackReach()},
             {"attackSeconds", swarm->attackSeconds()},
             {"attackStrike", swarm->attackStrike()},
             {"attackClip", swarm->attackClip()},
             {"statuses", statusesJson},
             {"sceneStatusZones", swarm->sceneStatusZones()},
             {"navAreas", swarm->navAreas()},
             {"navMesh", swarm->navMesh()},
             {"acceleration", swarm->acceleration()},
             {"stepHeight", swarm->stepHeight()},
             {"climbSpeed", swarm->climbSpeed()},
             {"climbCost", swarm->climbCost()},
             {"patience", swarm->patience()},
             {"crowdCost", swarm->crowdCost()},
             {"overClimbCost", swarm->overClimbCost()},
             {"pileSlope", swarm->pileSlope()},
             {"mesh", swarm->meshId()},
             {"walkClip", swarm->walkClip()},
             {"deathClip", swarm->deathClip()},
             {"poseCount", swarm->poseCount()},
             {"modelScale", swarm->modelScale()},
             {"modelYaw", swarm->modelYaw()},
             {"sizeVariation", swarm->sizeVariation()},
             {"walkRate", swarm->walkRate()},
             {"lodDistance", swarm->lodDistance()},
             {"drawDistance", swarm->drawDistance()},
             {"castShadows", swarm->castShadows()},
             {"animationDistance", swarm->animationDistance()},
             {"farPoses", swarm->farPoses()},
             {"shadowDistance", swarm->shadowDistance()},
             {"material", swarm->materialId()},
             {"variants", models},
             {"spawn", batches}});
    }

    if (type == "set_ragdoll")
    {
        std::string nodeResolveError;
        mh::Node* node = resolveNode(scene(), params.value("name", ""), &nodeResolveError);
        if (!node)
        {
            return errResult(request, nodeResolveError.empty() ? "node_not_found" : nodeResolveError);
        }
        mh::Ragdoll* ragdoll = nullptr;
        for (const auto& object : node->objects())
        {
            if (object && object->asRagdoll())
            {
                ragdoll = object->asRagdoll();
            }
        }
        if (!ragdoll)
        {
            return errResult(request, "no_ragdoll_on_node");
        }
        // Refusals first, so a call that is refused changes nothing.
        for (const char* key : {"mass", "friction", "blendTime"})
        {
            if (params.contains(key) && !params[key].is_number())
            {
                return errResult(request, std::string("bad_") + key);
            }
        }
        for (const char* key : {"selfCollide", "active", "humanoid"})
        {
            if (params.contains(key) && !params[key].is_boolean())
            {
                return errResult(request, std::string("bad_") + key);
            }
        }
        std::vector<mh::RagdollBone> bones;
        const bool hasBones = params.contains("bones");
        if (hasBones)
        {
            if (!params["bones"].is_array())
            {
                return errResult(request, "bad_bones");
            }
            for (const auto& item : params["bones"])
            {
                mh::RagdollBone bone;
                if (item.is_string())
                {
                    bone.bone = item.get<std::string>();
                }
                else if (item.is_object() && item.contains("bone") && item["bone"].is_string())
                {
                    bone.bone = item["bone"].get<std::string>();
                    for (const char* key : {"radius", "swing", "twist", "min", "max"})
                    {
                        if (item.contains(key) && !item[key].is_number())
                        {
                            return errResult(request, "bad_bones");
                        }
                    }
                    bone.radius = item.value("radius", bone.radius);
                    bone.swing = item.value("swing", bone.swing);
                    bone.twist = item.value("twist", bone.twist);
                    if (item.contains("hinge"))
                    {
                        if (!item["hinge"].is_boolean())
                        {
                            return errResult(request, "bad_bones");
                        }
                        bone.hinge = item["hinge"].get<bool>();
                    }
                    if (item.contains("axis"))
                    {
                        const auto& axis = item["axis"];
                        if (!axis.is_array() || axis.size() != 3 || !axis[0].is_number() || !axis[1].is_number() ||
                            !axis[2].is_number())
                        {
                            return errResult(request, "bad_bones");
                        }
                        bone.hingeAxis = {axis[0].get<float>(), axis[1].get<float>(), axis[2].get<float>()};
                    }
                    bone.hingeMin = item.value("min", bone.hingeMin);
                    bone.hingeMax = item.value("max", bone.hingeMax);
                }
                else
                {
                    return errResult(request, "bad_bones");
                }
                if (bone.bone.empty())
                {
                    return errResult(request, "bad_bones");
                }
                bones.push_back(std::move(bone));
            }
        }
        mh::vector3 push;
        const bool hasPush = params.contains("push");
        if (hasPush)
        {
            if (!params["push"].is_array() || params["push"].size() != 3 || !params["push"][0].is_number() ||
                !params["push"][1].is_number() || !params["push"][2].is_number())
            {
                return errResult(request, "bad_push");
            }
            push = {params["push"][0].get<float>(), params["push"][1].get<float>(), params["push"][2].get<float>()};
        }

        int humanoidFound = -1;
        if (params.value("humanoid", false))
        {
            humanoidFound = ragdoll->fillHumanoid();
        }
        if (hasBones) { ragdoll->setBones(std::move(bones)); }
        if (params.contains("mass")) { ragdoll->setMass(params["mass"].get<float>()); }
        if (params.contains("friction")) { ragdoll->setFriction(params["friction"].get<float>()); }
        if (params.contains("blendTime")) { ragdoll->setBlendTime(params["blendTime"].get<float>()); }
        if (params.contains("selfCollide")) { ragdoll->setSelfCollide(params["selfCollide"].get<bool>()); }
        if (params.contains("active")) { ragdoll->setActive(params["active"].get<bool>()); }
        if (hasPush) { ragdoll->push(push); }

        nlohmann::json listed = nlohmann::json::array();
        for (const mh::RagdollBone& bone : ragdoll->bones())
        {
            nlohmann::json item = {
                {"bone", bone.bone}, {"radius", bone.radius}, {"swing", bone.swing}, {"twist", bone.twist}};
            if (bone.hinge)
            {
                item["hinge"] = true;
                item["axis"] = {bone.hingeAxis.x, bone.hingeAxis.y, bone.hingeAxis.z};
                item["min"] = bone.hingeMin;
                item["max"] = bone.hingeMax;
            }
            listed.push_back(std::move(item));
        }
        nlohmann::json result = {{"name", node->name()},
                                 {"path", nodePath(*node)},
                                 {"mass", ragdoll->mass()},
                                 {"friction", ragdoll->friction()},
                                 {"selfCollide", ragdoll->selfCollide()},
                                 {"blendTime", ragdoll->blendTime()},
                                 {"gettingUp", ragdoll->gettingUp()},
                                 {"active", ragdoll->active()},
                                 {"simulating", ragdoll->simulating()},
                                 {"parts", ragdoll->partCount()},
                                 {"bones", listed}};
        if (humanoidFound >= 0)
        {
            result["humanoidFound"] = humanoidFound;
        }
        return okResult(request, result);
    }

    if (type == "set_joint")
    {
        std::string nodeResolveError;
        mh::Node* node = resolveNode(scene(), params.value("name", ""), &nodeResolveError);
        if (!node)
        {
            return errResult(request, nodeResolveError.empty() ? "node_not_found" : nodeResolveError);
        }
        std::vector<mh::Joint*> joints;
        bool hasCollider = false;
        for (const auto& object : node->objects())
        {
            if (object && object->asJoint())
            {
                joints.push_back(object->asJoint());
            }
            hasCollider = hasCollider || (object && object->asCollider());
        }
        int index = 0;
        if (params.contains("index"))
        {
            if (!params["index"].is_number_integer() || params["index"].get<int>() < 0)
            {
                return errResult(request, "bad_index");
            }
            index = params["index"].get<int>();
        }
        // The index one past the last adds a joint; any further is refused.
        if (index > static_cast<int>(joints.size()))
        {
            return errResult(request, "bad_index");
        }
        auto readVector = [&](const char* key, mh::vector3& out, bool& present) {
            present = params.contains(key);
            if (!present)
            {
                return true;
            }
            if (!params[key].is_array() || params[key].size() != 3)
            {
                return false;
            }
            for (const auto& value : params[key])
            {
                if (!value.is_number())
                {
                    return false;
                }
            }
            out = {params[key][0].get<float>(), params[key][1].get<float>(), params[key][2].get<float>()};
            return true;
        };
        // Refusals first, so a call that is refused changes nothing.
        mh::Joint::Kind kind = mh::Joint::Kind::Hinge;
        const bool hasKind = params.contains("kind");
        if (hasKind && (!params["kind"].is_string() ||
                        !mh::Joint::kindFromName(params["kind"].get<std::string>().c_str(), kind)))
        {
            return errResult(request, "bad_kind");
        }
        mh::Joint::Motor motor = mh::Joint::Motor::Off;
        const bool hasMotor = params.contains("motor");
        if (hasMotor && (!params["motor"].is_string() ||
                         !mh::Joint::motorFromName(params["motor"].get<std::string>().c_str(), motor)))
        {
            return errResult(request, "bad_motor");
        }
        if (params.contains("other") && !params["other"].is_string())
        {
            return errResult(request, "bad_other");
        }
        mh::vector3 anchor;
        mh::vector3 otherAnchor;
        mh::vector3 axis;
        bool hasAnchor = false;
        bool hasOtherAnchor = false;
        bool hasAxis = false;
        if (!readVector("anchor", anchor, hasAnchor) || !readVector("otherAnchor", otherAnchor, hasOtherAnchor) ||
            !readVector("axis", axis, hasAxis))
        {
            return errResult(request, "bad_vector");
        }
        for (const char* key : {"limitMin", "limitMax", "swing", "springFrequency", "springDamping", "friction",
                                "motorTarget", "motorForce", "breakForce"})
        {
            if (params.contains(key) && !params[key].is_number())
            {
                return errResult(request, std::string("bad_") + key);
            }
        }
        for (const char* key : {"limits", "collide", "remove"})
        {
            if (params.contains(key) && !params[key].is_boolean())
            {
                return errResult(request, std::string("bad_") + key);
            }
        }

        if (params.value("remove", false))
        {
            if (index >= static_cast<int>(joints.size()))
            {
                return errResult(request, "no_joint_on_node");
            }
            node->detach(joints[static_cast<std::size_t>(index)]);
            return okResult(
                request,
                {{"name", node->name()}, {"path", nodePath(*node)}, {"removed", true},
                 {"joints", static_cast<int>(joints.size()) - 1}});
        }
        mh::Joint* joint = nullptr;
        if (index == static_cast<int>(joints.size()))
        {
            joint = scene().addJoint(node);
            if (!joint)
            {
                return errResult(request, "joint_refused");
            }
            joints.push_back(joint);
        }
        else
        {
            joint = joints[static_cast<std::size_t>(index)];
        }
        if (hasKind) { joint->setKind(kind); }
        if (params.contains("other")) { joint->setOther(params["other"].get<std::string>()); }
        if (hasAnchor) { joint->setAnchor(anchor); }
        if (hasOtherAnchor) { joint->setOtherAnchor(otherAnchor); }
        if (hasAxis) { joint->setAxis(axis); }
        if (params.contains("limits")) { joint->setLimits(params["limits"].get<bool>()); }
        if (params.contains("limitMin")) { joint->setLimitMin(params["limitMin"].get<float>()); }
        if (params.contains("limitMax")) { joint->setLimitMax(params["limitMax"].get<float>()); }
        if (params.contains("swing")) { joint->setSwing(params["swing"].get<float>()); }
        if (params.contains("springFrequency")) { joint->setSpringFrequency(params["springFrequency"].get<float>()); }
        if (params.contains("springDamping")) { joint->setSpringDamping(params["springDamping"].get<float>()); }
        if (params.contains("friction")) { joint->setFriction(params["friction"].get<float>()); }
        if (hasMotor) { joint->setMotor(motor); }
        if (params.contains("motorTarget")) { joint->setMotorTarget(params["motorTarget"].get<float>()); }
        if (params.contains("motorForce")) { joint->setMotorForce(params["motorForce"].get<float>()); }
        if (params.contains("collide")) { joint->setCollide(params["collide"].get<bool>()); }
        if (params.contains("breakForce")) { joint->setBreakForce(params["breakForce"].get<float>()); }

        // What would keep the joint from being made in play, said now.
        std::string problem;
        if (!hasCollider)
        {
            problem = "node_has_no_collider";
        }
        else if (!joint->other().empty())
        {
            std::string otherError;
            mh::Node* otherNode = resolveNode(scene(), joint->other(), &otherError);
            bool otherCollider = false;
            if (otherNode)
            {
                for (const auto& object : otherNode->objects())
                {
                    otherCollider = otherCollider || (object && object->asCollider());
                }
            }
            if (!otherNode)
            {
                problem = "other_not_found";
            }
            else if (otherNode == node)
            {
                problem = "other_is_this_node";
            }
            else if (!otherCollider)
            {
                problem = "other_has_no_collider";
            }
        }
        const mh::vector3 a = joint->anchor();
        const mh::vector3 b = joint->otherAnchor();
        const mh::vector3 x = joint->axis();
        return okResult(
            request,
            {{"name", node->name()},
             {"path", nodePath(*node)},
             {"index", index},
             {"joints", static_cast<int>(joints.size())},
             {"kind", mh::Joint::kindName(joint->kind())},
             {"other", joint->other()},
             {"anchor", {a.x, a.y, a.z}},
             {"otherAnchor", {b.x, b.y, b.z}},
             {"axis", {x.x, x.y, x.z}},
             {"limits", joint->limits()},
             {"limitMin", joint->limitMin()},
             {"limitMax", joint->limitMax()},
             {"swing", joint->swing()},
             {"springFrequency", joint->springFrequency()},
             {"springDamping", joint->springDamping()},
             {"friction", joint->friction()},
             {"motor", mh::Joint::motorName(joint->motor())},
             {"motorTarget", joint->motorTarget()},
             {"motorForce", joint->motorForce()},
             {"collide", joint->collide()},
             {"breakForce", joint->breakForce()},
             {"broken", joint->broken()},
             {"built", joint->built()},
             {"value", joint->value()},
             {"problem", problem}});
    }

    if (type == "set_soft_body")
    {
        std::string nodeResolveError;
        mh::Node* node = resolveNode(scene(), params.value("name", ""), &nodeResolveError);
        if (!node)
        {
            return errResult(request, nodeResolveError.empty() ? "node_not_found" : nodeResolveError);
        }
        mh::SoftBody* soft = nullptr;
        for (const auto& object : node->objects())
        {
            if (object && object->asSoftBody())
            {
                soft = object->asSoftBody();
            }
        }
        // Refusals first, so a call that is refused changes nothing.
        for (const char* key : {"mass", "stiffness", "volumeStiffness", "damping", "friction", "bounce", "gravityScale"})
        {
            if (params.contains(key) && !params[key].is_number())
            {
                return errResult(request, std::string("bad_") + key);
            }
        }
        for (const char* key : {"resolution", "iterations"})
        {
            if (params.contains(key) && !params[key].is_number_integer())
            {
                return errResult(request, std::string("bad_") + key);
            }
        }
        if (params.contains("mass") && params["mass"].get<float>() <= 0.f)
        {
            return errResult(request, "bad_mass");
        }
        if (params.contains("remove") && !params["remove"].is_boolean())
        {
            return errResult(request, "bad_remove");
        }
        std::uint32_t layer = 0;
        const bool hasLayer = params.contains("layer");
        if (hasLayer && (!parseLayerMask(params["layer"], layer) || layer == 0 || (layer & (layer - 1)) != 0))
        {
            return errResult(request, "bad_layer");
        }
        if (params.value("remove", false))
        {
            if (!soft)
            {
                return errResult(request, "no_soft_body_on_node");
            }
            node->detach(soft);
            return okResult(request, {{"name", node->name()}, {"path", nodePath(*node)}, {"removed", true}});
        }
        const bool created = soft == nullptr;
        if (!soft)
        {
            soft = scene().addSoftBody(node);
            if (!soft)
            {
                return errResult(request, "soft_body_refused");
            }
        }
        if (params.contains("mass")) { soft->setMass(params["mass"].get<float>()); }
        if (params.contains("stiffness")) { soft->setStiffness(params["stiffness"].get<float>()); }
        if (params.contains("volumeStiffness")) { soft->setVolumeStiffness(params["volumeStiffness"].get<float>()); }
        if (params.contains("damping")) { soft->setDamping(params["damping"].get<float>()); }
        if (params.contains("friction")) { soft->setFriction(params["friction"].get<float>()); }
        if (params.contains("bounce")) { soft->setBounce(params["bounce"].get<float>()); }
        if (params.contains("gravityScale")) { soft->setGravityScale(params["gravityScale"].get<float>()); }
        if (params.contains("resolution")) { soft->setResolution(params["resolution"].get<int>()); }
        if (params.contains("iterations")) { soft->setIterations(params["iterations"].get<int>()); }
        if (hasLayer) { soft->setLayer(layer); }
        // What would keep the body from being made in play, said now.
        const char* problem = "";
        soft->prepare(*node, &problem);
        return okResult(
            request,
            {{"name", node->name()},
             {"path", nodePath(*node)},
             {"created", created},
             {"mass", soft->mass()},
             {"stiffness", soft->stiffness()},
             {"volumeStiffness", soft->volumeStiffness()},
             {"damping", soft->damping()},
             {"friction", soft->friction()},
             {"bounce", soft->bounce()},
             {"gravityScale", soft->gravityScale()},
             {"resolution", soft->resolution()},
             {"iterations", soft->iterations()},
             {"layer", soft->layer()},
             {"points", soft->pointCount()},
             {"cells", soft->cellCount()},
             {"cellSize", soft->lattice().cell},
             {"problem", std::string(problem)}});
    }

    if (type == "set_vehicle")
    {
        std::string nodeResolveError;
        mh::Node* node = resolveNode(scene(), params.value("name", ""), &nodeResolveError);
        if (!node)
        {
            return errResult(request, nodeResolveError.empty() ? "node_not_found" : nodeResolveError);
        }
        mh::Vehicle* vehicle = nullptr;
        for (const auto& object : node->objects())
        {
            if (object && object->asVehicle())
            {
                vehicle = object->asVehicle();
            }
        }
        // Refusals first, so a call that is refused changes nothing.
        for (const char* key : {"maxTorque", "minRpm", "maxRpm", "reverseRatio", "shiftUpRpm", "shiftDownRpm",
                                "differentialRatio", "limitedSlip", "antiRoll", "maxTilt"})
        {
            if (params.contains(key) && !params[key].is_number())
            {
                return errResult(request, std::string("bad_") + key);
            }
        }
        for (const char* key : {"automatic", "remove", "fillCar", "positionsFromNodes"})
        {
            if (params.contains(key) && !params[key].is_boolean())
            {
                return errResult(request, std::string("bad_") + key);
            }
        }
        auto isVector = [](const nlohmann::json& value) {
            if (!value.is_array() || value.size() != 3)
            {
                return false;
            }
            for (const auto& item : value)
            {
                if (!item.is_number())
                {
                    return false;
                }
            }
            return true;
        };
        if (params.contains("centerOfMass") && !isVector(params["centerOfMass"]))
        {
            return errResult(request, "bad_vector");
        }
        if (params.contains("keepInertia") && !params["keepInertia"].is_boolean())
        {
            return errResult(request, "keepInertia_invalid: true or false");
        }
        mh::Vehicle::WheelCast cast = mh::Vehicle::WheelCast::Cylinder;
        const bool hasCast = params.contains("wheelCast");
        if (hasCast && (!params["wheelCast"].is_string() ||
                        !mh::Vehicle::wheelCastFromName(params["wheelCast"].get<std::string>().c_str(), cast)))
        {
            return errResult(request, "bad_wheelCast");
        }
        std::vector<float> ratios;
        if (params.contains("gearRatios"))
        {
            const auto& list = params["gearRatios"];
            if (!list.is_array() || list.empty() || list.size() > static_cast<std::size_t>(mh::Vehicle::kMaxGears))
            {
                return errResult(request, "bad_gearRatios");
            }
            for (const auto& ratio : list)
            {
                if (!ratio.is_number() || ratio.get<float>() <= 0.f)
                {
                    return errResult(request, "bad_gearRatios");
                }
                ratios.push_back(ratio.get<float>());
            }
        }
        if (params.contains("wheels"))
        {
            const auto& list = params["wheels"];
            if (!list.is_array() || list.size() > static_cast<std::size_t>(mh::Vehicle::kMaxWheels))
            {
                return errResult(request, "bad_wheels");
            }
            for (const auto& item : list)
            {
                if (!item.is_object())
                {
                    return errResult(request, "bad_wheels");
                }
                if (item.contains("node") && !item["node"].is_string())
                {
                    return errResult(request, "bad_wheel_node");
                }
                if (item.contains("position") && !isVector(item["position"]))
                {
                    return errResult(request, "bad_vector");
                }
                if (item.contains("driven") && !item["driven"].is_boolean())
                {
                    return errResult(request, "bad_wheel_driven");
                }
                for (const char* key : {"radius", "width", "suspensionUp", "suspensionDown", "springFrequency",
                                        "springDamping", "steer", "brakeTorque", "handBrakeTorque", "grip"})
                {
                    if (item.contains(key) && !item[key].is_number())
                    {
                        return errResult(request, std::string("bad_wheel_") + key);
                    }
                }
            }
        }

        if (params.value("remove", false))
        {
            if (!vehicle)
            {
                return errResult(request, "no_vehicle_on_node");
            }
            node->detach(vehicle);
            return okResult(request, {{"name", node->name()}, {"path", nodePath(*node)}, {"removed", true}});
        }
        const bool created = vehicle == nullptr;
        if (!vehicle)
        {
            vehicle = scene().addVehicle(node);
            if (!vehicle)
            {
                return errResult(request, "vehicle_refused");
            }
        }
        else if (params.value("fillCar", false))
        {
            mh::vector3 center{0.f, 0.f, 0.f};
            mh::vector3 halfExtents{0.9f, 0.4f, 2.f};
            for (const auto& object : node->objects())
            {
                const mh::Collider* collider = object ? object->asCollider() : nullptr;
                if (collider && collider->shape() == mh::ColliderShape::Box)
                {
                    center = collider->center();
                    halfExtents = collider->halfExtents();
                    break;
                }
            }
            vehicle->fillCar(center, halfExtents);
        }
        if (params.contains("maxTorque")) { vehicle->setMaxTorque(params["maxTorque"].get<float>()); }
        if (params.contains("minRpm")) { vehicle->setMinRpm(params["minRpm"].get<float>()); }
        if (params.contains("maxRpm")) { vehicle->setMaxRpm(params["maxRpm"].get<float>()); }
        if (params.contains("automatic")) { vehicle->setAutomatic(params["automatic"].get<bool>()); }
        if (!ratios.empty()) { vehicle->setGearRatios(ratios); }
        if (params.contains("reverseRatio")) { vehicle->setReverseRatio(params["reverseRatio"].get<float>()); }
        if (params.contains("shiftUpRpm")) { vehicle->setShiftUpRpm(params["shiftUpRpm"].get<float>()); }
        if (params.contains("shiftDownRpm")) { vehicle->setShiftDownRpm(params["shiftDownRpm"].get<float>()); }
        if (params.contains("differentialRatio")) { vehicle->setDifferentialRatio(params["differentialRatio"].get<float>()); }
        if (params.contains("limitedSlip")) { vehicle->setLimitedSlip(params["limitedSlip"].get<float>()); }
        if (params.contains("antiRoll")) { vehicle->setAntiRoll(params["antiRoll"].get<float>()); }
        if (params.contains("maxTilt")) { vehicle->setMaxTilt(params["maxTilt"].get<float>()); }
        if (params.contains("centerOfMass"))
        {
            const auto& value = params["centerOfMass"];
            vehicle->setCenterOfMass({value[0].get<float>(), value[1].get<float>(), value[2].get<float>()});
        }
        if (params.contains("keepInertia")) { vehicle->setKeepInertia(params["keepInertia"].get<bool>()); }
        if (hasCast) { vehicle->setWheelCast(cast); }
        if (params.contains("wheels"))
        {
            // The list replaces the wheels. A wheel keeps what the wheel of its index had
            // for every key the call leaves out; a new index starts from the defaults.
            const std::vector<mh::VehicleWheel> before = vehicle->wheels();
            std::vector<mh::VehicleWheel> wheels;
            std::size_t index = 0;
            for (const auto& item : params["wheels"])
            {
                mh::VehicleWheel wheel = index < before.size() ? before[index] : mh::VehicleWheel{};
                ++index;
                if (item.contains("node")) { wheel.node = item["node"].get<std::string>(); }
                if (item.contains("position"))
                {
                    const auto& value = item["position"];
                    wheel.position = {value[0].get<float>(), value[1].get<float>(), value[2].get<float>()};
                }
                if (item.contains("radius")) { wheel.radius = item["radius"].get<float>(); }
                if (item.contains("width")) { wheel.width = item["width"].get<float>(); }
                if (item.contains("suspensionUp")) { wheel.suspensionUp = item["suspensionUp"].get<float>(); }
                if (item.contains("suspensionDown")) { wheel.suspensionDown = item["suspensionDown"].get<float>(); }
                if (item.contains("springFrequency")) { wheel.springFrequency = item["springFrequency"].get<float>(); }
                if (item.contains("springDamping")) { wheel.springDamping = item["springDamping"].get<float>(); }
                if (item.contains("steer")) { wheel.steer = item["steer"].get<float>(); }
                if (item.contains("driven")) { wheel.driven = item["driven"].get<bool>(); }
                if (item.contains("brakeTorque")) { wheel.brakeTorque = item["brakeTorque"].get<float>(); }
                if (item.contains("handBrakeTorque")) { wheel.handBrakeTorque = item["handBrakeTorque"].get<float>(); }
                if (item.contains("grip")) { wheel.grip = item["grip"].get<float>(); }
                wheels.push_back(std::move(wheel));
            }
            vehicle->setWheels(std::move(wheels));
        }
        int moved = 0;
        if (params.value("positionsFromNodes", false))
        {
            moved = vehicle->wheelPositionsFromNodes();
        }

        // What would keep the vehicle from being made in play, said now.
        std::string problem;
        const mh::Collider* chassis = nullptr;
        for (const auto& object : node->objects())
        {
            if (!chassis && object && object->asCollider())
            {
                chassis = object->asCollider();
            }
        }
        if (!chassis)
        {
            problem = "node_has_no_collider";
        }
        else if (chassis->motionType() != mh::MotionType::Dynamic)
        {
            problem = "collider_not_dynamic";
        }
        else if (vehicle->wheels().empty())
        {
            problem = "no_wheels";
        }
        nlohmann::json wheelList = nlohmann::json::array();
        bool anyDriven = false;
        for (std::size_t i = 0; i < vehicle->wheels().size(); ++i)
        {
            const mh::VehicleWheel& wheel = vehicle->wheels()[i];
            anyDriven = anyDriven || wheel.driven;
            const bool found = wheel.node.empty() || vehicle->wheelNode(static_cast<int>(i)) != nullptr;
            if (!found && problem.empty())
            {
                problem = "wheel_node_not_found";
            }
            wheelList.push_back(
                {{"node", wheel.node},
                 {"nodeFound", !wheel.node.empty() && found},
                 {"position", {wheel.position.x, wheel.position.y, wheel.position.z}},
                 {"radius", wheel.radius},
                 {"width", wheel.width},
                 {"suspensionUp", wheel.suspensionUp},
                 {"suspensionDown", wheel.suspensionDown},
                 {"springFrequency", wheel.springFrequency},
                 {"springDamping", wheel.springDamping},
                 {"steer", wheel.steer},
                 {"driven", wheel.driven},
                 {"brakeTorque", wheel.brakeTorque},
                 {"handBrakeTorque", wheel.handBrakeTorque},
                 {"grip", wheel.grip}});
        }
        if (problem.empty() && !anyDriven)
        {
            problem = "no_driven_wheel";
        }
        const mh::vector3 mass = vehicle->centerOfMass();
        return okResult(
            request,
            {{"name", node->name()},
             {"path", nodePath(*node)},
             {"created", created},
             {"maxTorque", vehicle->maxTorque()},
             {"minRpm", vehicle->minRpm()},
             {"maxRpm", vehicle->maxRpm()},
             {"automatic", vehicle->automatic()},
             {"gearRatios", vehicle->gearRatios()},
             {"reverseRatio", vehicle->reverseRatio()},
             {"shiftUpRpm", vehicle->shiftUpRpm()},
             {"shiftDownRpm", vehicle->shiftDownRpm()},
             {"differentialRatio", vehicle->differentialRatio()},
             {"limitedSlip", vehicle->limitedSlip()},
             {"antiRoll", vehicle->antiRoll()},
             {"maxTilt", vehicle->maxTilt()},
             {"centerOfMass", {mass.x, mass.y, mass.z}},
             {"keepInertia", vehicle->keepInertia()},
             {"wheelCast", mh::Vehicle::wheelCastName(vehicle->wheelCast())},
             {"wheels", wheelList},
             {"positionsMoved", moved},
             {"problem", problem}});
    }

    if (type == "set_cloth" || type == "set_rope")
    {
        const bool wantCloth = type == "set_cloth";
        std::string nodeResolveError;
        mh::Node* node = resolveNode(scene(), params.value("name", ""), &nodeResolveError);
        if (!node)
        {
            return errResult(request, nodeResolveError.empty() ? "node_not_found" : nodeResolveError);
        }
        mh::Cloth* cloth = nullptr;
        mh::Rope* rope = nullptr;
        for (const auto& object : node->objects())
        {
            if (object && object->asCloth())
            {
                cloth = object->asCloth();
            }
            if (object && object->asRope())
            {
                rope = object->asRope();
            }
        }
        if (wantCloth && !cloth)
        {
            return errResult(request, "no_cloth_on_node");
        }
        if (!wantCloth && !rope)
        {
            return errResult(request, "no_rope_on_node");
        }
        auto readVector = [&](const char* key, mh::vector3& out) {
            if (!params.contains(key) || !params[key].is_array() || params[key].size() != 3)
            {
                return false;
            }
            for (const auto& value : params[key])
            {
                if (!value.is_number())
                {
                    return false;
                }
            }
            out = {params[key][0].get<float>(), params[key][1].get<float>(), params[key][2].get<float>()};
            return true;
        };
        auto number = [&](const char* key, float& out) {
            if (params.contains(key) && params[key].is_number())
            {
                out = params[key].get<float>();
                return true;
            }
            return false;
        };
        auto integer = [&](const char* key, int& out) {
            if (params.contains(key) && params[key].is_number())
            {
                out = params[key].get<int>();
                return true;
            }
            return false;
        };
        // Refusals first, so a call that is refused changes nothing.
        mh::ClothPin pin = mh::ClothPin::Top;
        const bool hasPin = wantCloth && params.contains("pin");
        if (hasPin && (!params["pin"].is_string() ||
                       !mh::clothPinFromName(params["pin"].get<std::string>().c_str(), pin)))
        {
            return errResult(request, "bad_pin");
        }
        bool tube = false;
        const bool hasShape = wantCloth && params.contains("shape");
        if (hasShape)
        {
            const std::string shape = params["shape"].is_string() ? params["shape"].get<std::string>() : "";
            if (shape != "sheet" && shape != "tube")
            {
                return errResult(request, "bad_shape");
            }
            tube = shape == "tube";
        }
        mh::Rope::End end = mh::Rope::End::Free;
        const bool hasEnd = !wantCloth && params.contains("end");
        if (hasEnd && (!params["end"].is_string() ||
                       !mh::Rope::endFromName(params["end"].get<std::string>().c_str(), end)))
        {
            return errResult(request, "bad_end");
        }
        std::uint32_t layer = 0;
        const bool hasLayer = params.contains("layer");
        if (hasLayer && (!parseLayerMask(params["layer"], layer) || layer == 0 || (layer & (layer - 1)) != 0))
        {
            return errResult(request, "bad_layer");
        }
        std::string material;
        const bool hasMaterial = params.contains("material");
        if (hasMaterial)
        {
            if (!params["material"].is_string())
            {
                return errResult(request, "bad_material");
            }
            material = params["material"].get<std::string>();
            if (!material.empty() && !ensureMaterialInScene(material))
            {
                return errResult(request, "unknown_material");
            }
        }

        mh::vector3 vector;
        float value = 0.f;
        int count = 0;
        if (wantCloth)
        {
            if (hasShape) { cloth->setTube(tube); }
            if (number("width", value)) { cloth->setWidth(value); }
            if (number("height", value)) { cloth->setHeight(value); }
            if (number("topRadius", value)) { cloth->setTopRadius(value); }
            if (number("bottomRadius", value)) { cloth->setBottomRadius(value); }
            if (integer("columns", count)) { cloth->setColumns(count); }
            if (integer("rows", count)) { cloth->setRows(count); }
            if (hasPin) { cloth->setPin(pin); }
            if (number("stiffness", value)) { cloth->setStiffness(value); }
            if (number("bendStiffness", value)) { cloth->setBendStiffness(value); }
            if (number("damping", value)) { cloth->setDamping(value); }
            if (number("gravityScale", value)) { cloth->setGravityScale(value); }
            if (number("friction", value)) { cloth->setFriction(value); }
            if (number("thickness", value)) { cloth->setThickness(value); }
            if (integer("iterations", count)) { cloth->setIterations(count); }
            if (hasLayer) { cloth->setLayer(layer); }
            if (readVector("wind", vector)) { cloth->setWind(vector); }
            if (number("windDrag", value)) { cloth->setWindDrag(value); }
            if (number("gust", value)) { cloth->setGust(value); }
            if (hasMaterial) { cloth->setMaterialId(material); }
            const mh::vector3 wind = cloth->wind();
            return okResult(
                request,
                {{"name", node->name()},
                 {"path", nodePath(*node)},
                 {"shape", cloth->tube() ? "tube" : "sheet"},
                 {"width", cloth->width()},
                 {"height", cloth->height()},
                 {"topRadius", cloth->topRadius()},
                 {"bottomRadius", cloth->bottomRadius()},
                 {"columns", cloth->columns()},
                 {"rows", cloth->rows()},
                 {"pin", mh::clothPinName(cloth->pin())},
                 {"stiffness", cloth->stiffness()},
                 {"bendStiffness", cloth->bendStiffness()},
                 {"damping", cloth->damping()},
                 {"gravityScale", cloth->gravityScale()},
                 {"friction", cloth->friction()},
                 {"thickness", cloth->thickness()},
                 {"iterations", cloth->iterations()},
                 {"layer", cloth->layer()},
                 {"wind", {wind.x, wind.y, wind.z}},
                 {"windDrag", cloth->windDrag()},
                 {"gust", cloth->gust()},
                 {"material", cloth->materialId()}});
        }
        if (number("length", value)) { rope->setLength(value); }
        if (integer("segments", count)) { rope->setSegments(count); }
        if (number("radius", value)) { rope->setRadius(value); }
        if (integer("sides", count)) { rope->setSides(count); }
        if (hasEnd) { rope->setEnd(end); }
        if (readVector("endPoint", vector)) { rope->setEndPoint(vector); }
        if (params.contains("endNode") && params["endNode"].is_string())
        {
            rope->setEndNode(params["endNode"].get<std::string>());
        }
        if (number("stiffness", value)) { rope->setStiffness(value); }
        if (number("damping", value)) { rope->setDamping(value); }
        if (number("gravityScale", value)) { rope->setGravityScale(value); }
        if (number("friction", value)) { rope->setFriction(value); }
        if (integer("iterations", count)) { rope->setIterations(count); }
        if (hasLayer) { rope->setLayer(layer); }
        if (readVector("wind", vector)) { rope->setWind(vector); }
        if (number("windDrag", value)) { rope->setWindDrag(value); }
        if (number("gust", value)) { rope->setGust(value); }
        if (hasMaterial) { rope->setMaterialId(material); }
        const mh::vector3 wind = rope->wind();
        const mh::vector3 endPoint = rope->endPoint();
        mh::vector3 endWorld;
        // False for a free end, and for an endNode path the scene has no node at.
        const bool endPinned = scene().ropeEndWorld(*rope, node->worldMatrix(), endWorld);
        return okResult(
            request,
            {{"name", node->name()},
             {"path", nodePath(*node)},
             {"length", rope->length()},
             {"segments", rope->segments()},
             {"radius", rope->radius()},
             {"sides", rope->sides()},
             {"end", mh::Rope::endName(rope->end())},
             {"endPoint", {endPoint.x, endPoint.y, endPoint.z}},
             {"endNode", rope->endNode()},
             {"endPinned", endPinned},
             {"stiffness", rope->stiffness()},
             {"damping", rope->damping()},
             {"gravityScale", rope->gravityScale()},
             {"friction", rope->friction()},
             {"iterations", rope->iterations()},
             {"layer", rope->layer()},
             {"wind", {wind.x, wind.y, wind.z}},
             {"windDrag", rope->windDrag()},
             {"gust", rope->gust()},
             {"material", rope->materialId()}});
    }

    if (type == "set_reactive_fog")
    {
        std::string nodeResolveError;
        mh::Node* node = resolveNode(scene(), params.value("name", ""), &nodeResolveError);
        if (!node)
        {
            return errResult(request, nodeResolveError.empty() ? "node_not_found" : nodeResolveError);
        }
        mh::ReactiveFog* fog = nullptr;
        for (const auto& object : node->objects())
        {
            if (object && object->asReactiveFog())
            {
                fog = object->asReactiveFog();
                break;
            }
        }
        if (!fog)
        {
            return errResult(request, "no_reactive_fog_on_node");
        }
        auto readVector = [&](const char* key, mh::vector3& out) {
            if (!params.contains(key) || !params[key].is_array() || params[key].size() != 3)
            {
                return false;
            }
            for (const auto& value : params[key])
            {
                if (!value.is_number())
                {
                    return false;
                }
            }
            out = {params[key][0].get<float>(), params[key][1].get<float>(), params[key][2].get<float>()};
            return true;
        };
        auto number = [&](const char* key, float& out) {
            if (params.contains(key) && params[key].is_number())
            {
                out = params[key].get<float>();
                return true;
            }
            return false;
        };
        mh::vector3 vector;
        float value = 0.f;
        // size is the full box; extents are half sizes. Either works.
        if (readVector("size", vector))
        {
            fog->setExtents(vector * 0.5f);
        }
        if (readVector("extents", vector))
        {
            fog->setExtents(vector);
        }
        if (number("fogHeight", value))
        {
            fog->setFogHeight(value);
        }
        if (params.contains("resolution") && params["resolution"].is_number())
        {
            fog->setResolution(params["resolution"].get<int>());
        }
        // layerCount, or its alias slices.
        for (const char* key : {"layerCount", "slices"})
        {
            if (params.contains(key) && params[key].is_number())
            {
                fog->setLayerCount(params[key].get<int>());
            }
        }
        if (readVector("color", vector))
        {
            fog->setColor(vector);
        }
        if (number("density", value))
        {
            fog->setDensity(value);
        }
        if (number("refillRate", value))
        {
            fog->setRefillRate(value);
        }
        if (number("pushStrength", value))
        {
            fog->setPushStrength(value);
        }
        if (number("swirl", value))
        {
            fog->setSwirl(value);
        }
        if (number("damping", value))
        {
            fog->setDamping(value);
        }
        if (number("noiseScale", value))
        {
            fog->setNoiseScale(value);
        }
        if (number("noiseSpeed", value))
        {
            fog->setNoiseSpeed(value);
        }
        if (number("edgeFade", value))
        {
            fog->setEdgeFade(value);
        }
        if (params.contains("autoPushers") && params["autoPushers"].is_boolean())
        {
            fog->setAutoPushers(params["autoPushers"].get<bool>());
        }
        if (params.value("findGround", false))
        {
            fog->requestGroundBake();
        }
        if (params.value("refill", false))
        {
            fog->resetFog();
        }
        const mh::vector3 extents = fog->extents();
        const mh::vector3 color = fog->color();
        return okResult(
            request,
            {
                {"name", node->name()},
                {"size", {extents.x * 2.f, extents.y * 2.f, extents.z * 2.f}},
                {"fogHeight", fog->fogHeight()},
                {"resolution", fog->resolution()},
                {"layerCount", fog->layerCount()},
                {"color", {color.x, color.y, color.z}},
                {"density", fog->density()},
                {"refillRate", fog->refillRate()},
                {"pushStrength", fog->pushStrength()},
                {"swirl", fog->swirl()},
                {"damping", fog->damping()},
                {"noiseScale", fog->noiseScale()},
                {"noiseSpeed", fog->noiseSpeed()},
                {"edgeFade", fog->edgeFade()},
                {"autoPushers", fog->autoPushers()},
                {"cells", {fog->fieldWidth(), fog->fieldHeight()}},
            });
    }

    if (type == "set_particle")
    {
        std::string nodeResolveError;
        mh::Node* node = resolveNode(scene(), params.value("name", ""), &nodeResolveError);
        if (!node)
        {
            return errResult(request, nodeResolveError.empty() ? "node_not_found" : nodeResolveError);
        }
        mh::ParticleEmitter* emitter = firstParticle(*node);
        if (!emitter)
        {
            return errResult(request, "no_particles_on_node");
        }
        if (params.contains("rate") && params["rate"].is_number())
        {
            emitter->setRate(params["rate"].get<float>());
        }
        if (params.contains("lifetime") && params["lifetime"].is_number())
        {
            emitter->setLifetime(params["lifetime"].get<float>());
        }
        if (params.contains("lifetimeMin") && params["lifetimeMin"].is_number())
        {
            emitter->setLifetimeMin(params["lifetimeMin"].get<float>());
        }
        if (params.contains("lifetimeMax") && params["lifetimeMax"].is_number())
        {
            emitter->setLifetimeMax(params["lifetimeMax"].get<float>());
        }
        if (params.contains("size") && params["size"].is_number())
        {
            emitter->setSize(params["size"].get<float>());
        }
        if (params.contains("sizeMin") && params["sizeMin"].is_number())
        {
            emitter->setSizeMin(params["sizeMin"].get<float>());
        }
        if (params.contains("sizeMax") && params["sizeMax"].is_number())
        {
            emitter->setSizeMax(params["sizeMax"].get<float>());
        }
        if (params.contains("size3D") && params["size3D"].is_boolean())
        {
            emitter->setSize3D(params["size3D"].get<bool>());
        }
        if (params.contains("size3DMin"))
        {
            mh::vector3 value{};
            if (!parseVec3(params["size3DMin"], value))
            {
                return errResult(request, "bad_size3d");
            }
            emitter->setSize3DMin(value);
        }
        if (params.contains("size3DMax"))
        {
            mh::vector3 value{};
            if (!parseVec3(params["size3DMax"], value))
            {
                return errResult(request, "bad_size3d");
            }
            emitter->setSize3DMax(value);
        }
        if (params.contains("lengthScale") && params["lengthScale"].is_number())
        {
            emitter->setLengthScale(params["lengthScale"].get<float>());
        }
        if (params.contains("velocityScale") && params["velocityScale"].is_number())
        {
            emitter->setVelocityScale(params["velocityScale"].get<float>());
        }
        if (params.contains("renderAlignment"))
        {
            mh::ParticleRenderAlignment alignment = emitter->renderAlignment();
            if (!params["renderAlignment"].is_string() ||
                !mh::particleRenderAlignmentFromName(params["renderAlignment"].get<std::string>(), alignment))
            {
                return errResult(request, "bad_render_alignment");
            }
            emitter->setRenderAlignment(alignment);
        }
        if (params.contains("birthPrefab") && params["birthPrefab"].is_string())
        {
            emitter->setBirthPrefab(params["birthPrefab"].get<std::string>());
        }
        if (params.contains("birthFollow") && params["birthFollow"].is_boolean())
        {
            emitter->setBirthFollow(params["birthFollow"].get<bool>());
        }
        if (params.contains("inheritVelocity") && params["inheritVelocity"].is_number())
        {
            emitter->setSubInheritVelocity(params["inheritVelocity"].get<float>());
        }
        if (params.contains("inheritColor") && params["inheritColor"].is_boolean())
        {
            emitter->setSubInheritColor(params["inheritColor"].get<bool>());
        }
        if (params.contains("circleRadius") && params["circleRadius"].is_number())
        {
            emitter->setCircleRadius(params["circleRadius"].get<float>());
        }
        if (params.contains("radiusThickness") && params["radiusThickness"].is_number())
        {
            emitter->setRadiusThickness(params["radiusThickness"].get<float>());
        }
        if (params.contains("arc") && params["arc"].is_number())
        {
            emitter->setArcDeg(params["arc"].get<float>());
        }
        if (params.contains("arcSteps"))
        {
            if (!params["arcSteps"].is_number_integer() || params["arcSteps"].get<int>() == 0)
            {
                return errResult(request, "bad_arcSteps");
            }
            emitter->setArcSteps(params["arcSteps"].get<int>());
        }
        if (params.contains("pivot"))
        {
            const nlohmann::json& list = params["pivot"];
            if (!list.is_array() || list.size() != 2 || !list[0].is_number() || !list[1].is_number())
            {
                return errResult(request, "bad_pivot");
            }
            emitter->setPivot(list[0].get<float>(), list[1].get<float>());
        }
        if (params.contains("arcSpeed") && params["arcSpeed"].is_number())
        {
            emitter->setArcSpeed(params["arcSpeed"].get<float>());
        }
        if (params.contains("arcMode"))
        {
            mh::CircleArcMode arcMode = emitter->arcMode();
            if (!params["arcMode"].is_string() ||
                !mh::circleArcModeFromName(params["arcMode"].get<std::string>(), arcMode))
            {
                return errResult(request, "bad_arc_mode");
            }
            emitter->setArcMode(arcMode);
        }
        if (params.contains("sizeSeparateAxes") && params["sizeSeparateAxes"].is_boolean())
        {
            emitter->setSizeSeparateAxes(params["sizeSeparateAxes"].get<bool>());
        }
        if (params.contains("sizeOverLifetimeY"))
        {
            mh::FloatOverLifetimeModule module = emitter->sizeOverLifetimeY();
            if (!applyFloatOverLifetime(params["sizeOverLifetimeY"], module))
            {
                return errResult(request, "bad_size_over_lifetime");
            }
            emitter->setSizeOverLifetimeY(std::move(module));
        }
        if (params.contains("sizeOverLifetimeZ"))
        {
            mh::FloatOverLifetimeModule module = emitter->sizeOverLifetimeZ();
            if (!applyFloatOverLifetime(params["sizeOverLifetimeZ"], module))
            {
                return errResult(request, "bad_size_over_lifetime");
            }
            emitter->setSizeOverLifetimeZ(std::move(module));
        }
        if (params.contains("limitVelocity"))
        {
            const nlohmann::json& blob = params["limitVelocity"];
            mh::ParticleEmitter::LimitVelocitySettings limit = emitter->limitVelocity();
            mh::FloatOverLifetimeModule shape;
            shape.enabled = limit.enabled;
            shape.curve = limit.limit;
            if (!applyFloatOverLifetime(blob, shape))
            {
                return errResult(request, "bad_limit_velocity");
            }
            limit.enabled = shape.enabled;
            limit.limit = shape.curve;
            if (blob.contains("limit") && blob["limit"].is_number())
            {
                limit.limit.mode = mh::CurveMode::Constant;
                limit.limit.constant = blob["limit"].get<float>();
            }
            if (blob.contains("dampen") && blob["dampen"].is_number())
            {
                limit.dampen = blob["dampen"].get<float>();
            }
            if (blob.contains("drag") && blob["drag"].is_number())
            {
                limit.drag = blob["drag"].get<float>();
            }
            emitter->setLimitVelocity(limit);
        }
        if (params.contains("frameOverTime"))
        {
            mh::FloatOverLifetimeModule module = emitter->frameOverTime();
            if (!applyFloatOverLifetime(params["frameOverTime"], module))
            {
                return errResult(request, "bad_frame_over_time");
            }
            emitter->setFrameOverTime(std::move(module));
        }
        if (params.contains("sheetCycles") && params["sheetCycles"].is_number())
        {
            emitter->setSheetCycles(params["sheetCycles"].get<float>());
        }
        if (params.contains("rotationMin") && params["rotationMin"].is_number())
        {
            emitter->setRotationMin(params["rotationMin"].get<float>());
        }
        if (params.contains("rotationMax") && params["rotationMax"].is_number())
        {
            emitter->setRotationMax(params["rotationMax"].get<float>());
        }
        if (params.contains("speedMin") && params["speedMin"].is_number())
        {
            emitter->setSpeedMin(params["speedMin"].get<float>());
        }
        if (params.contains("speedMax") && params["speedMax"].is_number())
        {
            emitter->setSpeedMax(params["speedMax"].get<float>());
        }
        if (params.contains("spread") && params["spread"].is_number())
        {
            emitter->setSpread(params["spread"].get<float>());
        }
        if (params.contains("gravity") && params["gravity"].is_number())
        {
            emitter->setGravity(params["gravity"].get<float>());
        }
        if (params.contains("gravityEnabled") && params["gravityEnabled"].is_boolean())
        {
            emitter->setGravityEnabled(params["gravityEnabled"].get<bool>());
        }
        if (params.contains("collide") && params["collide"].is_boolean())
        {
            emitter->setCollide(params["collide"].get<bool>());
        }
        if (params.contains("dampen") && params["dampen"].is_number())
        {
            emitter->setDampen(params["dampen"].get<float>());
        }
        if (params.contains("bounce") && params["bounce"].is_number())
        {
            emitter->setBounce(params["bounce"].get<float>());
        }
        if (params.contains("dieOnCollision") && params["dieOnCollision"].is_boolean())
        {
            emitter->setDieOnCollision(params["dieOnCollision"].get<bool>());
        }
        mh::ParticleRenderMode requestedMode = emitter->renderMode();
        bool hasRenderMode = false;
        if (params.contains("renderMode"))
        {
            if (!params["renderMode"].is_string() ||
                !mh::particleRenderModeFromName(params["renderMode"].get<std::string>(), requestedMode))
            {
                return errResult(request, "bad_render_mode");
            }
            hasRenderMode = true;
        }
        if (params.contains("billboard") && params["billboard"].is_boolean())
        {
            emitter->setBillboard(params["billboard"].get<bool>());
        }
        if (hasRenderMode)
        {
            emitter->setRenderMode(requestedMode);
        }
        if (params.contains("localSpace") && params["localSpace"].is_boolean())
        {
            emitter->setLocalSpace(params["localSpace"].get<bool>());
        }
        if (params.contains("maxParticles") && params["maxParticles"].is_number_integer())
        {
            emitter->setMaxParticles(params["maxParticles"].get<int>());
        }
        if (params.contains("duration") && params["duration"].is_number())
        {
            emitter->setDuration(params["duration"].get<float>());
        }
        if (params.contains("playing") && params["playing"].is_boolean())
        {
            emitter->setPlaying(params["playing"].get<bool>());
        }
        if (params.contains("meshId") && params["meshId"].is_string())
        {
            const std::string meshId = params["meshId"].get<std::string>();
            if (!meshId.empty() && !ensureMeshInScene(meshId))
            {
                return errResult(request, "mesh_not_found");
            }
            emitter->setMeshId(meshId);
        }
        if (params.contains("meshCollider") && params["meshCollider"].is_string())
        {
            const std::string name = params["meshCollider"].get<std::string>();
            if (name.empty())
            {
                emitter->setMeshCollider(mh::ParticleMeshCollider::None);
            }
            else
            {
                mh::ParticleMeshCollider collider = emitter->meshCollider();
                if (!mh::particleMeshColliderFromName(name, collider))
                {
                    return errResult(request, "bad_mesh_collider");
                }
                emitter->setMeshCollider(collider);
            }
        }
        if (params.contains("prefabId") && params["prefabId"].is_string())
        {
            emitter->setPrefabId(params["prefabId"].get<std::string>());
        }
        if (params.contains("collisionPrefab") && params["collisionPrefab"].is_string())
        {
            emitter->setCollisionPrefab(params["collisionPrefab"].get<std::string>());
        }
        if (params.contains("deathPrefab") && params["deathPrefab"].is_string())
        {
            emitter->setDeathPrefab(params["deathPrefab"].get<std::string>());
        }
        if (params.contains("subEmitterLimit"))
        {
            if (!params["subEmitterLimit"].is_number_integer() || params["subEmitterLimit"].get<long long>() < 1)
            {
                return errResult(request, "bad_subEmitterLimit");
            }
            emitter->setSubEmitterLimit(
                static_cast<int>(std::min<long long>(params["subEmitterLimit"].get<long long>(), mh::ParticleEmitter::kMaxSubEmitterLimit)));
        }
        if (params.contains("textureFile") && params["textureFile"].is_string())
        {
            emitter->setTextureFile(params["textureFile"].get<std::string>());
        }
        if (params.contains("materialId") && params["materialId"].is_string())
        {
            const std::string materialId = params["materialId"].get<std::string>();
            if (materialId.empty())
            {
                emitter->setMaterialId("");
            }
            else if (!ensureMaterialInScene(materialId))
            {
                return errResult(request, "material_not_found");
            }
            else
            {
                emitter->setMaterialId(materialId);
            }
        }
        if (params.contains("color"))
        {
            mh::vector3 color{};
            if (!parseVec3(params["color"], color))
            {
                return errResult(request, "bad_color");
            }
            emitter->setColor(color);
        }
        if (params.contains("velocity"))
        {
            mh::vector3 velocity{};
            if (!parseVec3(params["velocity"], velocity))
            {
                return errResult(request, "bad_velocity");
            }
            emitter->setVelocity(velocity);
        }
        if (params.contains("shape") || params.contains("emissionShape"))
        {
            const std::string shape =
                params.contains("shape") ? params.value("shape", "") : params.value("emissionShape", "");
            if (shape == "point" || shape == "Point")
            {
                emitter->setEmissionShape(mh::EmissionShape::Point);
            }
            else if (shape == "sphere" || shape == "Sphere")
            {
                emitter->setEmissionShape(mh::EmissionShape::Sphere);
            }
            else if (shape == "box" || shape == "Box")
            {
                emitter->setEmissionShape(mh::EmissionShape::Box);
            }
            else if (shape == "cone" || shape == "Cone")
            {
                emitter->setEmissionShape(mh::EmissionShape::Cone);
            }
            else if (shape == "circle" || shape == "Circle")
            {
                emitter->setEmissionShape(mh::EmissionShape::Circle);
            }
            else if (shape == "line" || shape == "Line")
            {
                emitter->setEmissionShape(mh::EmissionShape::Line);
            }
            else if (!shape.empty())
            {
                return errResult(request, "bad_shape");
            }
        }
        if (params.contains("sphereRadius") && params["sphereRadius"].is_number())
        {
            emitter->setSphereRadius(params["sphereRadius"].get<float>());
        }
        if (params.contains("boxExtents"))
        {
            mh::vector3 extents{};
            if (!parseVec3(params["boxExtents"], extents))
            {
                return errResult(request, "bad_box_extents");
            }
            emitter->setBoxExtents(extents);
        }
        if (params.contains("coneAngleDeg") && params["coneAngleDeg"].is_number())
        {
            emitter->setConeAngleDeg(params["coneAngleDeg"].get<float>());
        }
        if (params.contains("coneRadius") && params["coneRadius"].is_number())
        {
            emitter->setConeRadius(params["coneRadius"].get<float>());
        }
        if (params.contains("coneLength") && params["coneLength"].is_number())
        {
            emitter->setConeLength(params["coneLength"].get<float>());
        }
        if (params.contains("playMode"))
        {
            const std::string mode = params.value("playMode", "");
            if (mode == "loop" || mode == "Loop")
            {
                emitter->setPlayMode(mh::ParticlePlayMode::Loop);
            }
            else if (mode == "once" || mode == "Once")
            {
                emitter->setPlayMode(mh::ParticlePlayMode::Once);
            }
            else if (!mode.empty())
            {
                return errResult(request, "bad_play_mode");
            }
        }
        if (params.contains("shading"))
        {
            const std::string shading = params.value("shading", "");
            if (shading == "alpha" || shading == "Alpha")
            {
                emitter->setShading(mh::ParticleShading::Alpha);
            }
            else if (shading == "additive" || shading == "Additive")
            {
                emitter->setShading(mh::ParticleShading::Additive);
            }
            else if (shading == "opaque" || shading == "Opaque")
            {
                emitter->setShading(mh::ParticleShading::Opaque);
            }
            else if (shading == "multiply" || shading == "Multiply")
            {
                emitter->setShading(mh::ParticleShading::Multiply);
            }
            else if (shading == "subtract" || shading == "Subtract")
            {
                emitter->setShading(mh::ParticleShading::Subtract);
            }
            else if (!shading.empty())
            {
                return errResult(request, "bad_shading");
            }
        }
        if (params.contains("bursts") && params["bursts"].is_array())
        {
            std::vector<mh::ParticleEmitter::Burst> bursts;
            for (const auto& entry : params["bursts"])
            {
                if (!entry.is_object())
                {
                    return errResult(request, "bad_burst");
                }
                mh::ParticleEmitter::Burst burst;
                if (entry.contains("time") && entry["time"].is_number())
                {
                    burst.time = entry["time"].get<float>();
                }
                if (entry.contains("count") && entry["count"].is_number_integer())
                {
                    burst.countMin = entry["count"].get<int>();
                    burst.countMax = burst.countMin;
                }
                if (entry.contains("countMin") && entry["countMin"].is_number_integer())
                {
                    burst.countMin = entry["countMin"].get<int>();
                    if (!entry.contains("countMax"))
                    {
                        burst.countMax = std::max(burst.countMax, burst.countMin);
                    }
                }
                if (entry.contains("countMax") && entry["countMax"].is_number_integer())
                {
                    burst.countMax = entry["countMax"].get<int>();
                }
                if (entry.contains("cycles") && entry["cycles"].is_number_integer())
                {
                    burst.cycles = entry["cycles"].get<int>();
                }
                if (entry.contains("interval") && entry["interval"].is_number())
                {
                    burst.interval = entry["interval"].get<float>();
                }
                if (entry.contains("probability") && entry["probability"].is_number())
                {
                    burst.probability = entry["probability"].get<float>();
                }
                bursts.push_back(burst);
            }
            emitter->setBursts(std::move(bursts));
        }

        if (params.contains("alphaStart") && params["alphaStart"].is_number())
        {
            emitter->setAlphaStart(params["alphaStart"].get<float>());
        }
        if (params.contains("sizeOverLifetime"))
        {
            mh::FloatOverLifetimeModule module = emitter->sizeOverLifetime();
            if (!applyFloatOverLifetime(params["sizeOverLifetime"], module))
            {
                return errResult(request, "bad_size_over_lifetime");
            }
            emitter->setSizeOverLifetime(std::move(module));
        }
        if (params.contains("colorOverLifetime"))
        {
            mh::ColorOverLifetimeModule module = emitter->colorOverLifetime();
            if (!applyColorOverLifetime(params["colorOverLifetime"], module) ||
                !applyColorOverLifetimeRandom(params["colorOverLifetime"], module))
            {
                return errResult(request, "bad_color_over_lifetime");
            }
            emitter->setColorOverLifetime(std::move(module));
        }
        if (params.contains("alphaOverLifetime"))
        {
            mh::FloatOverLifetimeModule module = emitter->alphaOverLifetime();
            if (!applyFloatOverLifetime(params["alphaOverLifetime"], module))
            {
                return errResult(request, "bad_alpha_over_lifetime");
            }
            emitter->setAlphaOverLifetime(std::move(module));
        }
        if (params.contains("velocityOverLifetime"))
        {
            mh::FloatOverLifetimeModule module = emitter->velocityOverLifetime();
            if (!applyFloatOverLifetime(params["velocityOverLifetime"], module))
            {
                return errResult(request, "bad_velocity_over_lifetime");
            }
            emitter->setVelocityOverLifetime(std::move(module));
        }
        if (params.contains("rotationOverLifetime"))
        {
            mh::FloatOverLifetimeModule module = emitter->rotationOverLifetime();
            if (!applyFloatOverLifetime(params["rotationOverLifetime"], module))
            {
                return errResult(request, "bad_rotation_over_lifetime");
            }
            emitter->setRotationOverLifetime(std::move(module));
        }
        if (params.contains("columns") && params["columns"].is_number_integer())
        {
            emitter->setColumns(params["columns"].get<int>());
        }
        if (params.contains("rows") && params["rows"].is_number_integer())
        {
            emitter->setRows(params["rows"].get<int>());
        }
        if (params.contains("startFrame") && params["startFrame"].is_number_integer())
        {
            emitter->setStartFrame(params["startFrame"].get<int>());
        }
        if (params.contains("startFrameMax") && params["startFrameMax"].is_number_integer())
        {
            emitter->setStartFrameMax(params["startFrameMax"].get<int>());
        }
        if (params.contains("frameCount") && params["frameCount"].is_number_integer())
        {
            emitter->setFrameCount(params["frameCount"].get<int>());
        }
        if (params.contains("fps") && params["fps"].is_number())
        {
            emitter->setFps(params["fps"].get<float>());
        }
        if (params.contains("sheetLoop") && params["sheetLoop"].is_boolean())
        {
            emitter->setSheetLoop(params["sheetLoop"].get<bool>());
        }
        if (params.contains("shader") && params["shader"].is_string())
        {
            emitter->setShader(params["shader"].get<std::string>());
        }
        if (params.contains("uvRect"))
        {
            const nlohmann::json& list = params["uvRect"];
            if (!list.is_array() || list.size() != 4 || !list[0].is_number() || !list[1].is_number() ||
                !list[2].is_number() || !list[3].is_number())
            {
                return errResult(request, "bad_uvRect");
            }
            emitter->setUvRect(list[0].get<float>(), list[1].get<float>(), list[2].get<float>(), list[3].get<float>());
        }
        if (params.contains("corners"))
        {
            const nlohmann::json& blob = params["corners"];
            mh::ParticleEmitter::CardCorners corners = emitter->corners();
            bool ok = blob.is_object() && (!blob.contains("enabled") || blob["enabled"].is_boolean());
            const auto rows = [&](const char* key, std::size_t width) {
                if (!ok || !blob.contains(key))
                {
                    return;
                }
                const nlohmann::json& list = blob[key];
                ok = list.is_array() && list.size() == 4;
                for (std::size_t c = 0; ok && c < 4; ++c)
                {
                    ok = list[c].is_array() && list[c].size() == width;
                    for (std::size_t i = 0; ok && i < width; ++i)
                    {
                        ok = list[c][i].is_number();
                    }
                }
            };
            rows("positions", 2);
            rows("colors", 4);
            if (!ok)
            {
                return errResult(request, "bad_corners");
            }
            corners.enabled = blob.value("enabled", corners.enabled);
            for (std::size_t c = 0; c < 4; ++c)
            {
                if (blob.contains("positions"))
                {
                    corners.position[c][0] = blob["positions"][c][0].get<float>();
                    corners.position[c][1] = blob["positions"][c][1].get<float>();
                }
                if (blob.contains("colors"))
                {
                    for (std::size_t i = 0; i < 4; ++i)
                    {
                        corners.color[c][i] = blob["colors"][c][i].get<float>();
                    }
                }
            }
            emitter->setCorners(corners);
        }
        if (params.contains("immortal"))
        {
            if (!params["immortal"].is_boolean())
            {
                return errResult(request, "bad_immortal");
            }
            emitter->setImmortal(params["immortal"].get<bool>());
        }
        if (params.contains("alphaRandom") && params["alphaRandom"].is_boolean())
        {
            emitter->setAlphaRandom(params["alphaRandom"].get<bool>());
        }
        if (params.contains("alphaMax"))
        {
            if (!params["alphaMax"].is_number())
            {
                return errResult(request, "bad_alphaMax");
            }
            emitter->setAlphaMax(params["alphaMax"].get<float>());
        }
        if (params.contains("colorRandom") && params["colorRandom"].is_boolean())
        {
            emitter->setColorRandom(params["colorRandom"].get<bool>());
        }
        if (params.contains("colorMax"))
        {
            mh::vector3 other;
            if (!parseVec3(params["colorMax"], other))
            {
                return errResult(request, "bad_colorMax");
            }
            emitter->setColorMax(other);
        }
        {
            const auto number = [&params](const char* name, float& out) {
                if (params.contains(name) && params[name].is_number())
                {
                    out = params[name].get<float>();
                    return true;
                }
                return false;
            };
            float value = 0.f;
            if (number("lineLength", value))
            {
                emitter->setLineLength(value);
            }
            if (number("startDelay", value))
            {
                emitter->setStartDelay(value);
            }
            if (params.contains("velocityRange"))
            {
                const nlohmann::json& blob = params["velocityRange"];
                mh::vector3 low = emitter->velocityRangeMin();
                mh::vector3 high = emitter->velocityRangeMax();
                const auto axes = [&](const char* key, mh::vector3& out) {
                    if (!blob.contains(key))
                    {
                        return true;
                    }
                    const nlohmann::json& list = blob[key];
                    if (!list.is_array() || list.size() != 3 || !list[0].is_number() || !list[1].is_number() ||
                        !list[2].is_number())
                    {
                        return false;
                    }
                    out = {list[0].get<float>(), list[1].get<float>(), list[2].get<float>()};
                    return true;
                };
                if (!blob.is_object() || !axes("min", low) || !axes("max", high))
                {
                    return errResult(request, "bad_velocity_range");
                }
                emitter->setVelocityRange(low, high);
            }
            // Three numbers under a key of a blob; absent leaves `out` as it is.
            const auto axesOf = [](const nlohmann::json& blob, const char* key, mh::vector3& out) {
                if (!blob.contains(key))
                {
                    return true;
                }
                const nlohmann::json& list = blob[key];
                if (!list.is_array() || list.size() != 3 || !list[0].is_number() || !list[1].is_number() ||
                    !list[2].is_number())
                {
                    return false;
                }
                out = {list[0].get<float>(), list[1].get<float>(), list[2].get<float>()};
                return true;
            };
            // A curve under a key of a blob, given as the over-lifetime modules are.
            const auto curveOf = [](const nlohmann::json& blob, const char* key, mh::FloatCurve& out) {
                if (!blob.contains(key))
                {
                    return true;
                }
                mh::FloatOverLifetimeModule module;
                module.curve = out;
                if (!applyFloatOverLifetime(blob[key], module))
                {
                    return false;
                }
                out = module.curve;
                return true;
            };
            if (params.contains("accelerationRange"))
            {
                const nlohmann::json& blob = params["accelerationRange"];
                mh::vector3 low = emitter->accelerationRangeMin();
                mh::vector3 high = emitter->accelerationRangeMax();
                if (!blob.is_object() || !axesOf(blob, "min", low) || !axesOf(blob, "max", high))
                {
                    return errResult(request, "bad_acceleration_range");
                }
                emitter->setAccelerationRange(low, high);
            }
            if (params.contains("positionOverLifetime"))
            {
                const nlohmann::json& blob = params["positionOverLifetime"];
                mh::ParticleEmitter::PositionOverLifetime path = emitter->positionOverLifetime();
                if (!blob.is_object() || (blob.contains("enabled") && !blob["enabled"].is_boolean()) ||
                    !curveOf(blob, "x", path.x) || !curveOf(blob, "y", path.y) || !curveOf(blob, "z", path.z))
                {
                    return errResult(request, "bad_position_over_lifetime");
                }
                path.enabled = blob.value("enabled", path.enabled);
                emitter->setPositionOverLifetime(path);
            }
            if (params.contains("rotation3D"))
            {
                const nlohmann::json& blob = params["rotation3D"];
                mh::ParticleEmitter::Rotation3D turn = emitter->rotation3D();
                const auto flagOf = [&](const char* key) { return !blob.contains(key) || blob[key].is_boolean(); };
                if (!blob.is_object() || !flagOf("enabled") || !flagOf("curves") || !flagOf("aboutAxis") ||
                    !axesOf(blob, "startMin", turn.startMin) || !axesOf(blob, "startMax", turn.startMax) ||
                    !axesOf(blob, "velocityMin", turn.velocityMin) || !axesOf(blob, "velocityMax", turn.velocityMax) ||
                    !axesOf(blob, "accelerationMin", turn.accelerationMin) ||
                    !axesOf(blob, "accelerationMax", turn.accelerationMax) || !axesOf(blob, "axisMin", turn.axisMin) ||
                    !axesOf(blob, "axisMax", turn.axisMax) || !curveOf(blob, "x", turn.x) ||
                    !curveOf(blob, "y", turn.y) || !curveOf(blob, "z", turn.z))
                {
                    return errResult(request, "bad_rotation_3d");
                }
                // One end given alone is both ends.
                const auto alone = [&](const char* low, const char* high, mh::vector3& a, mh::vector3& b) {
                    if (blob.contains(low) && !blob.contains(high))
                    {
                        b = a;
                    }
                    else if (blob.contains(high) && !blob.contains(low))
                    {
                        a = b;
                    }
                };
                alone("startMin", "startMax", turn.startMin, turn.startMax);
                alone("velocityMin", "velocityMax", turn.velocityMin, turn.velocityMax);
                alone("accelerationMin", "accelerationMax", turn.accelerationMin, turn.accelerationMax);
                alone("axisMin", "axisMax", turn.axisMin, turn.axisMax);
                turn.enabled = blob.value("enabled", turn.enabled);
                turn.curves = blob.value("curves", turn.curves);
                turn.aboutAxis = blob.value("aboutAxis", turn.aboutAxis);
                emitter->setRotation3D(turn);
            }
            if (number("flipU", value))
            {
                emitter->setFlipU(value);
            }
            if (number("emission", value))
            {
                emitter->setEmission(value);
            }
            if (number("softDistance", value))
            {
                emitter->setSoftDistance(value);
            }
            if (params.contains("cameraFade") && params["cameraFade"].is_array() && params["cameraFade"].size() >= 2 &&
                params["cameraFade"][0].is_number() && params["cameraFade"][1].is_number())
            {
                emitter->setCameraFade(params["cameraFade"][0].get<float>(), params["cameraFade"][1].get<float>());
            }
        }
        if (params.contains("frameBlend") && params["frameBlend"].is_boolean())
        {
            emitter->setFrameBlend(params["frameBlend"].get<bool>());
        }
        if (params.contains("uvScroll"))
        {
            const nlohmann::json& scroll = params["uvScroll"];
            if (!scroll.is_array() || scroll.size() < 2 || !scroll[0].is_number() || !scroll[1].is_number())
            {
                return errResult(request, "bad_uvScroll");
            }
            emitter->setUvScroll(scroll[0].get<float>(), scroll[1].get<float>());
        }
        if (params.contains("cutoff"))
        {
            const nlohmann::json& blob = params["cutoff"];
            mh::ParticleEmitter::CutoffSettings cutoff = emitter->cutoff();
            mh::FloatOverLifetimeModule shape;
            shape.enabled = cutoff.enabled;
            shape.curve = cutoff.threshold;
            if (!applyFloatOverLifetime(blob, shape))
            {
                return errResult(request, "bad_cutoff");
            }
            cutoff.enabled = shape.enabled;
            cutoff.threshold = shape.curve;
            if (blob.contains("edgeWidth") && blob["edgeWidth"].is_number())
            {
                cutoff.edgeWidth = blob["edgeWidth"].get<float>();
            }
            if (blob.contains("edgeIntensity") && blob["edgeIntensity"].is_number())
            {
                cutoff.edgeIntensity = blob["edgeIntensity"].get<float>();
            }
            if (blob.contains("edgeColor") && !parseVec3(blob["edgeColor"], cutoff.edgeColor))
            {
                return errResult(request, "bad_cutoff");
            }
            emitter->setCutoff(cutoff);
        }
        if (params.contains("killRule"))
        {
            const nlohmann::json& blob = params["killRule"];
            if (!blob.is_object())
            {
                return errResult(request, "bad_killRule");
            }
            mh::ParticleEmitter::KillRule rule = emitter->killRule();
            if (blob.contains("shape") &&
                (!blob["shape"].is_string() ||
                 !mh::ParticleEmitter::killShapeFromName(blob["shape"].get<std::string>(), rule.shape)))
            {
                return errResult(request, "bad_killRule");
            }
            if ((blob.contains("center") && !parseVec3(blob["center"], rule.center)) ||
                (blob.contains("size") && !parseVec3(blob["size"], rule.size)) ||
                (blob.contains("normal") && !parseVec3(blob["normal"], rule.normal)))
            {
                return errResult(request, "bad_killRule");
            }
            rule.killInside = blob.value("killInside", rule.killInside);
            rule.worldSpace = blob.value("worldSpace", rule.worldSpace);
            emitter->setKillRule(rule);
        }
        if (params.contains("simulationSpeed") && params["simulationSpeed"].is_number())
        {
            emitter->setSimulationSpeed(params["simulationSpeed"].get<float>());
        }
        if (params.contains("paused") && params["paused"].is_boolean())
        {
            emitter->setPaused(params["paused"].get<bool>());
        }
        if (params.contains("step") && params["step"].is_number())
        {
            emitter->stepPaused(params["step"].get<float>());
        }
        if (params.contains("forces"))
        {
            if (!params["forces"].is_array())
            {
                return errResult(request, "bad_forces");
            }
            std::vector<mh::ParticleEmitter::ForceField> forces;
            for (const auto& entry : params["forces"])
            {
                if (!entry.is_object())
                {
                    return errResult(request, "bad_forces");
                }
                mh::ParticleEmitter::ForceField field;
                field.enabled = entry.value("enabled", true);
                if (entry.contains("type") &&
                    (!entry["type"].is_string() ||
                     !mh::particleForceTypeFromName(entry["type"].get<std::string>(), field.type)))
                {
                    return errResult(request, "bad_force_type");
                }
                if (entry.contains("falloff") &&
                    (!entry["falloff"].is_string() ||
                     !mh::particleForceFalloffFromName(entry["falloff"].get<std::string>(), field.falloff)))
                {
                    return errResult(request, "bad_force_falloff");
                }
                if ((entry.contains("position") && !parseVec3(entry["position"], field.position)) ||
                    (entry.contains("axis") && !parseVec3(entry["axis"], field.axis)))
                {
                    return errResult(request, "bad_forces");
                }
                const auto number = [&entry](const char* name, float& out) {
                    if (entry.contains(name) && entry[name].is_number())
                    {
                        out = entry[name].get<float>();
                    }
                };
                number("strength", field.strength);
                number("radius", field.radius);
                number("minRadius", field.minRadius);
                number("power", field.power);
                number("coneAngle", field.coneAngle);
                number("frequency", field.frequency);
                number("scrollSpeed", field.scrollSpeed);
                field.worldSpace = entry.value("worldSpace", false);
                if (entry.contains("overLifetime"))
                {
                    field.overLifetime.enabled = true;
                    if (!applyFloatOverLifetime(entry["overLifetime"], field.overLifetime))
                    {
                        return errResult(request, "bad_forces");
                    }
                }
                forces.push_back(std::move(field));
            }
            emitter->setForces(std::move(forces));
        }
        if (params.contains("lod"))
        {
            if (!params["lod"].is_object())
            {
                return errResult(request, "bad_lod");
            }
            const nlohmann::json& blob = params["lod"];
            mh::ParticleEmitter::LodSettings lod = emitter->lod();
            lod.enabled = blob.value("enabled", lod.enabled);
            if (blob.contains("levels"))
            {
                if (!blob["levels"].is_array())
                {
                    return errResult(request, "bad_lod");
                }
                lod.levels.clear();
                for (const auto& entry : blob["levels"])
                {
                    if (!entry.is_object())
                    {
                        return errResult(request, "bad_lod");
                    }
                    mh::ParticleEmitter::LodLevel level;
                    level.distance = entry.value("distance", level.distance);
                    level.rateScale = entry.value("rateScale", level.rateScale);
                    level.hidden = entry.value("hidden", false);
                    level.emitWhileHidden = entry.value("emitWhileHidden", false);
                    lod.levels.push_back(level);
                }
            }
            emitter->setLod(std::move(lod));
        }
        if (params.contains("noise"))
        {
            if (!params["noise"].is_object())
            {
                return errResult(request, "bad_noise");
            }
            const nlohmann::json& blob = params["noise"];
            mh::ParticleEmitter::NoiseSettings noise = emitter->noise();
            if (blob.contains("enabled"))
            {
                if (!blob["enabled"].is_boolean())
                {
                    return errResult(request, "bad_noise");
                }
                noise.enabled = blob["enabled"].get<bool>();
            }
            if (blob.contains("strength"))
            {
                if (!blob["strength"].is_number())
                {
                    return errResult(request, "bad_noise");
                }
                noise.strength = blob["strength"].get<float>();
            }
            if (blob.contains("frequency"))
            {
                if (!blob["frequency"].is_number())
                {
                    return errResult(request, "bad_noise");
                }
                noise.frequency = blob["frequency"].get<float>();
            }
            if (blob.contains("scrollSpeed"))
            {
                if (!blob["scrollSpeed"].is_number())
                {
                    return errResult(request, "bad_noise");
                }
                noise.scrollSpeed = blob["scrollSpeed"].get<float>();
            }
            if (blob.contains("octaves"))
            {
                if (!blob["octaves"].is_number())
                {
                    return errResult(request, "bad_noise");
                }
                noise.octaves = blob["octaves"].get<int>();
            }
            if (blob.contains("damping"))
            {
                if (!blob["damping"].is_boolean())
                {
                    return errResult(request, "bad_noise");
                }
                noise.damping = blob["damping"].get<bool>();
            }
            if (blob.contains("positionAmount"))
            {
                if (!blob["positionAmount"].is_number())
                {
                    return errResult(request, "bad_noise");
                }
                noise.positionAmount = blob["positionAmount"].get<float>();
            }
            if (blob.contains("rotationAmount"))
            {
                if (!blob["rotationAmount"].is_number())
                {
                    return errResult(request, "bad_noise");
                }
                noise.rotationAmount = blob["rotationAmount"].get<float>();
            }
            if (blob.contains("sizeAmount"))
            {
                if (!blob["sizeAmount"].is_number())
                {
                    return errResult(request, "bad_noise");
                }
                noise.sizeAmount = blob["sizeAmount"].get<float>();
            }
            if (blob.contains("quality"))
            {
                if (!blob["quality"].is_string() ||
                    !mh::particleNoiseQualityFromName(blob["quality"].get<std::string>(), noise.quality))
                {
                    return errResult(request, "bad_noise");
                }
            }
            emitter->setNoise(noise);
        }
        if (params.contains("parentParticles"))
        {
            const nlohmann::json& blob = params["parentParticles"];
            if (!blob.is_object())
            {
                return errResult(request, "bad_parent_particles");
            }
            mh::ParticleEmitter::ParentParticles link = emitter->parentParticles();
            bool bad = false;
            const auto inherit = [&](const char* key, mh::ParticleEmitter::Inherit& out) {
                if (blob.contains(key))
                {
                    bad = bad || !blob[key].is_string() ||
                          !mh::ParticleEmitter::inheritFromName(blob[key].get<std::string>(), out);
                }
            };
            inherit("position", link.position);
            inherit("rotation", link.rotation);
            inherit("scale", link.scale);
            inherit("color", link.color);
            if (blob.contains("enabled"))
            {
                bad = bad || !blob["enabled"].is_boolean();
                link.enabled = bad ? link.enabled : blob["enabled"].get<bool>();
            }
            if (blob.contains("dieWithParent"))
            {
                bad = bad || !blob["dieWithParent"].is_boolean();
                link.dieWithParent = bad ? link.dieWithParent : blob["dieWithParent"].get<bool>();
            }
            if (blob.contains("inheritVelocity"))
            {
                bad = bad || !blob["inheritVelocity"].is_number();
                link.inheritVelocity = bad ? link.inheritVelocity : blob["inheritVelocity"].get<float>();
            }
            if (blob.contains("emitOn"))
            {
                bad = bad || !blob["emitOn"].is_string() ||
                      !mh::ParticleEmitter::feedFromName(blob["emitOn"].get<std::string>(), link.emitOn);
            }
            if (bad)
            {
                return errResult(request, "bad_parent_particles");
            }
            emitter->setParentParticles(link);
        }
        if (params.contains("ring"))
        {
            const nlohmann::json& blob = params["ring"];
            mh::ParticleEmitter::RingSettings ring = emitter->ring();
            mh::FloatOverLifetimeModule shape;
            shape.enabled = ring.enabled;
            shape.curve = ring.inner;
            if (!blob.is_object() || !applyFloatOverLifetime(blob, shape))
            {
                return errResult(request, "bad_ring");
            }
            ring.enabled = shape.enabled;
            ring.inner = shape.curve;
            bool bad = false;
            const auto amount = [&](const char* key, float& out) {
                if (blob.contains(key))
                {
                    bad = bad || !blob[key].is_number();
                    out = blob[key].is_number() ? blob[key].get<float>() : out;
                }
            };
            const auto color = [&](const char* key, float* out) {
                if (blob.contains(key))
                {
                    bool ok = blob[key].is_array() && blob[key].size() >= 4;
                    for (std::size_t channel = 0; ok && channel < 4; ++channel)
                    {
                        ok = blob[key][channel].is_number();
                    }
                    bad = bad || !ok;
                    for (std::size_t channel = 0; ok && channel < 4; ++channel)
                    {
                        out[channel] = blob[key][channel].get<float>();
                    }
                }
            };
            amount("arc", ring.arc);
            amount("middle", ring.middle);
            amount("innerHeight", ring.innerHeight);
            amount("outerHeight", ring.outerHeight);
            amount("uvRepeat", ring.uvRepeat);
            color("innerColor", ring.innerColor);
            color("middleColor", ring.middleColor);
            color("outerColor", ring.outerColor);
            color("innerColorEnd", ring.innerColorEnd);
            color("middleColorEnd", ring.middleColorEnd);
            color("outerColorEnd", ring.outerColorEnd);
            if (blob.contains("colorMode"))
            {
                bad = bad || !blob["colorMode"].is_string() ||
                      !mh::ParticleEmitter::ringColorsFromName(blob["colorMode"].get<std::string>(), ring.colorMode);
            }
            if (blob.contains("segments"))
            {
                bad = bad || !blob["segments"].is_number_integer();
                ring.segments = blob["segments"].is_number_integer() ? blob["segments"].get<int>() : ring.segments;
            }
            if (blob.contains("uv"))
            {
                bad = bad || !blob["uv"].is_string() ||
                      !mh::ParticleEmitter::ringUvFromName(blob["uv"].get<std::string>(), ring.uv);
            }
            if (bad)
            {
                return errResult(request, "bad_ring");
            }
            emitter->setRing(ring);
        }
        if (params.contains("secondTexture"))
        {
            if (!params["secondTexture"].is_object())
            {
                return errResult(request, "bad_second_texture");
            }
            const nlohmann::json& blob = params["secondTexture"];
            mh::ParticleEmitter::SecondTexture second = emitter->secondTexture();
            bool bad = false;
            const auto pair = [&](const char* key, float& a, float& b) {
                if (blob.contains(key))
                {
                    const bool ok = blob[key].is_array() && blob[key].size() >= 2 && blob[key][0].is_number() &&
                                    blob[key][1].is_number();
                    bad = bad || !ok;
                    if (ok)
                    {
                        a = blob[key][0].get<float>();
                        b = blob[key][1].get<float>();
                    }
                }
            };
            if (blob.contains("file"))
            {
                bad = bad || !blob["file"].is_string();
                second.file = blob["file"].is_string() ? blob["file"].get<std::string>() : second.file;
            }
            if (blob.contains("mode"))
            {
                bad = bad || !blob["mode"].is_string() ||
                      !mh::ParticleEmitter::secondTextureModeFromName(blob["mode"].get<std::string>(), second.mode);
            }
            if (blob.contains("strength"))
            {
                bad = bad || !blob["strength"].is_number();
                second.strength = blob["strength"].is_number() ? blob["strength"].get<float>() : second.strength;
            }
            pair("scale", second.scaleU, second.scaleV);
            pair("scroll", second.scrollU, second.scrollV);
            if (bad)
            {
                return errResult(request, "bad_second_texture");
            }
            emitter->setSecondTexture(second);
        }
        if (params.contains("ribbon"))
        {
            if (!params["ribbon"].is_object())
            {
                return errResult(request, "bad_ribbon");
            }
            const nlohmann::json& blob = params["ribbon"];
            mh::ParticleEmitter::RibbonSettings ribbon = emitter->ribbon();
            bool bad = false;
            const auto flag = [&](const char* key, bool& out) {
                if (blob.contains(key))
                {
                    bad = bad || !blob[key].is_boolean();
                    out = blob[key].is_boolean() ? blob[key].get<bool>() : out;
                }
            };
            const auto amount = [&](const char* key, float& out) {
                if (blob.contains(key))
                {
                    bad = bad || !blob[key].is_number();
                    out = blob[key].is_number() ? blob[key].get<float>() : out;
                }
            };
            flag("enabled", ribbon.enabled);
            flag("sizeAffectsWidth", ribbon.sizeAffectsWidth);
            amount("width", ribbon.width);
            amount("widthHead", ribbon.widthHead);
            amount("widthMiddle", ribbon.widthMiddle);
            amount("widthTail", ribbon.widthTail);
            amount("tileLength", ribbon.tileLength);
            amount("breakDistance", ribbon.breakDistance);
            if (blob.contains("colors"))
            {
                const nlohmann::json& tints = blob["colors"];
                bad = bad || !tints.is_object();
                if (tints.is_object())
                {
                    if (tints.contains("enabled"))
                    {
                        bad = bad || !tints["enabled"].is_boolean();
                        ribbon.colors = tints["enabled"].is_boolean() ? tints["enabled"].get<bool>() : ribbon.colors;
                    }
                    const auto tint = [&](const char* key, float* out) {
                        if (!tints.contains(key))
                        {
                            return;
                        }
                        const nlohmann::json& list = tints[key];
                        if (!list.is_array() || list.size() != 4 || !list[0].is_number() || !list[1].is_number() ||
                            !list[2].is_number() || !list[3].is_number())
                        {
                            bad = true;
                            return;
                        }
                        for (int i = 0; i < 4; ++i)
                        {
                            out[i] = list[static_cast<std::size_t>(i)].get<float>();
                        }
                    };
                    tint("left", ribbon.leftColor);
                    tint("center", ribbon.centerColor);
                    tint("right", ribbon.rightColor);
                    tint("leftMiddle", ribbon.leftMiddleColor);
                    tint("centerMiddle", ribbon.centerMiddleColor);
                    tint("rightMiddle", ribbon.rightMiddleColor);
                }
            }
            if (blob.contains("smooth"))
            {
                bad = bad || !blob["smooth"].is_number_integer();
                ribbon.smooth = blob["smooth"].is_number_integer() ? blob["smooth"].get<int>() : ribbon.smooth;
            }
            if (blob.contains("uv"))
            {
                bad = bad || !blob["uv"].is_string() ||
                      !mh::ParticleEmitter::ribbonUvFromName(blob["uv"].get<std::string>(), ribbon.uv);
            }
            if (bad)
            {
                return errResult(request, "bad_ribbon");
            }
            emitter->setRibbon(ribbon);
        }
        if (params.contains("trails"))
        {
            if (!params["trails"].is_object())
            {
                return errResult(request, "bad_trails");
            }
            const nlohmann::json& blob = params["trails"];
            mh::ParticleEmitter::TrailSettings trails = emitter->trails();
            if (blob.contains("enabled"))
            {
                if (!blob["enabled"].is_boolean())
                {
                    return errResult(request, "bad_trails");
                }
                trails.enabled = blob["enabled"].get<bool>();
            }
            if (blob.contains("lifetime"))
            {
                if (!blob["lifetime"].is_number())
                {
                    return errResult(request, "bad_trails");
                }
                trails.lifetime = blob["lifetime"].get<float>();
            }
            if (blob.contains("minVertexDistance"))
            {
                if (!blob["minVertexDistance"].is_number())
                {
                    return errResult(request, "bad_trails");
                }
                trails.minVertexDistance = blob["minVertexDistance"].get<float>();
            }
            if (blob.contains("width"))
            {
                if (!blob["width"].is_number())
                {
                    return errResult(request, "bad_trails");
                }
                trails.width = blob["width"].get<float>();
            }
            if (blob.contains("dieWithParticles"))
            {
                if (!blob["dieWithParticles"].is_boolean())
                {
                    return errResult(request, "bad_trails");
                }
                trails.dieWithParticles = blob["dieWithParticles"].get<bool>();
            }
            if (blob.contains("sizeAffectsWidth"))
            {
                if (!blob["sizeAffectsWidth"].is_boolean())
                {
                    return errResult(request, "bad_trails");
                }
                trails.sizeAffectsWidth = blob["sizeAffectsWidth"].get<bool>();
            }
            if (blob.contains("inheritParticleColor"))
            {
                if (!blob["inheritParticleColor"].is_boolean())
                {
                    return errResult(request, "bad_trails");
                }
                trails.inheritParticleColor = blob["inheritParticleColor"].get<bool>();
            }
            emitter->setTrails(trails);
        }
        if (params.value("restart", false))
        {
            emitter->restart();
        }
        const char* shapeName = "point";
        switch (emitter->emissionShape())
        {
        case mh::EmissionShape::Sphere:
            shapeName = "sphere";
            break;
        case mh::EmissionShape::Box:
            shapeName = "box";
            break;
        case mh::EmissionShape::Cone:
            shapeName = "cone";
            break;
        case mh::EmissionShape::Circle:
            shapeName = "circle";
            break;
        case mh::EmissionShape::Line:
            shapeName = "line";
            break;
        case mh::EmissionShape::Point:
        default:
            shapeName = "point";
            break;
        }
        nlohmann::json burstsOut = nlohmann::json::array();
        for (const mh::ParticleEmitter::Burst& burst : emitter->bursts())
        {
            burstsOut.push_back({
                {"time", burst.time},
                {"countMin", burst.countMin},
                {"countMax", burst.countMax},
                {"cycles", burst.cycles},
                {"interval", burst.interval},
                {"probability", burst.probability},
            });
        }
        mh::FloatOverLifetimeModule limitShape;
        limitShape.enabled = emitter->limitVelocity().enabled;
        limitShape.curve = emitter->limitVelocity().limit;
        nlohmann::json limitOut = floatOverLifetimeJson(limitShape);
        nlohmann::json forcesOut = nlohmann::json::array();
        for (const mh::ParticleEmitter::ForceField& field : emitter->forces())
        {
            nlohmann::json entry = {
                {"enabled", field.enabled},
                {"type", mh::particleForceTypeName(field.type)},
                {"strength", field.strength},
                {"position", vec3Json(field.position)},
                {"axis", vec3Json(field.axis)},
                {"worldSpace", field.worldSpace},
                {"falloff", mh::particleForceFalloffName(field.falloff)},
                {"radius", field.radius},
                {"minRadius", field.minRadius},
                {"power", field.power},
                {"coneAngle", field.coneAngle},
                {"frequency", field.frequency},
                {"scrollSpeed", field.scrollSpeed},
            };
            if (field.overLifetime.enabled)
            {
                entry["overLifetime"] = floatOverLifetimeJson(field.overLifetime);
            }
            forcesOut.push_back(std::move(entry));
        }
        mh::FloatOverLifetimeModule cutoffShape;
        cutoffShape.enabled = emitter->cutoff().enabled;
        cutoffShape.curve = emitter->cutoff().threshold;
        nlohmann::json cutoffOut = floatOverLifetimeJson(cutoffShape);
        mh::FloatOverLifetimeModule ringShape;
        ringShape.enabled = emitter->ring().enabled;
        ringShape.curve = emitter->ring().inner;
        nlohmann::json ringOut = floatOverLifetimeJson(ringShape);
        {
            const mh::ParticleEmitter::RingSettings& ring = emitter->ring();
            ringOut["segments"] = ring.segments;
            ringOut["arc"] = ring.arc;
            ringOut["middle"] = ring.middle;
            ringOut["innerHeight"] = ring.innerHeight;
            ringOut["outerHeight"] = ring.outerHeight;
            ringOut["innerColor"] = {ring.innerColor[0], ring.innerColor[1], ring.innerColor[2], ring.innerColor[3]};
            ringOut["middleColor"] = {ring.middleColor[0], ring.middleColor[1], ring.middleColor[2], ring.middleColor[3]};
            ringOut["outerColor"] = {ring.outerColor[0], ring.outerColor[1], ring.outerColor[2], ring.outerColor[3]};
            ringOut["colorMode"] = mh::ParticleEmitter::ringColorsName(ring.colorMode);
            ringOut["innerColorEnd"] = {ring.innerColorEnd[0], ring.innerColorEnd[1], ring.innerColorEnd[2], ring.innerColorEnd[3]};
            ringOut["middleColorEnd"] = {ring.middleColorEnd[0], ring.middleColorEnd[1], ring.middleColorEnd[2], ring.middleColorEnd[3]};
            ringOut["outerColorEnd"] = {ring.outerColorEnd[0], ring.outerColorEnd[1], ring.outerColorEnd[2], ring.outerColorEnd[3]};
            ringOut["uv"] = mh::ParticleEmitter::ringUvName(ring.uv);
            ringOut["uvRepeat"] = ring.uvRepeat;
        }
        cutoffOut["edgeWidth"] = emitter->cutoff().edgeWidth;
        cutoffOut["edgeColor"] = vec3Json(emitter->cutoff().edgeColor);
        cutoffOut["edgeIntensity"] = emitter->cutoff().edgeIntensity;
        nlohmann::json killOut = {
            {"shape", mh::ParticleEmitter::killShapeName(emitter->killRule().shape)},
            {"center", vec3Json(emitter->killRule().center)},
            {"size", vec3Json(emitter->killRule().size)},
            {"normal", vec3Json(emitter->killRule().normal)},
            {"killInside", emitter->killRule().killInside},
            {"worldSpace", emitter->killRule().worldSpace},
        };
        nlohmann::json lodLevels = nlohmann::json::array();
        for (const mh::ParticleEmitter::LodLevel& level : emitter->lod().levels)
        {
            lodLevels.push_back(
                {{"distance", level.distance},
                 {"rateScale", level.rateScale},
                 {"hidden", level.hidden},
                 {"emitWhileHidden", level.emitWhileHidden}});
        }
        nlohmann::json lodOut = {{"enabled", emitter->lod().enabled}, {"levels", std::move(lodLevels)}};
        limitOut["dampen"] = emitter->limitVelocity().dampen;
        limitOut["drag"] = emitter->limitVelocity().drag;
        const char* playModeName =
            emitter->playMode() == mh::ParticlePlayMode::Once ? "once" : "loop";
        return okResult(
            request,
            {
                {"name", node->name()},
                {"rate", emitter->rate()},
                {"shape", shapeName},
                {"playMode", playModeName},
                {"duration", emitter->duration()},
                {"playing", emitter->playing()},
                {"alphaStart", emitter->alphaStart()},
                {"rotationMin", emitter->rotationMin()},
                {"rotationMax", emitter->rotationMax()},
                {"columns", emitter->columns()},
                {"rows", emitter->rows()},
                {"startFrame", emitter->startFrame()},
                {"startFrameMax", emitter->startFrameMax()},
                {"frameCount", emitter->frameCount()},
                {"frameOverTime", floatOverLifetimeJson(emitter->frameOverTime())},
                {"sheetCycles", emitter->sheetCycles()},
                {"bursts", std::move(burstsOut)},
                {"size3D", emitter->size3D()},
                {"size3DMin", {emitter->size3DMin().x, emitter->size3DMin().y, emitter->size3DMin().z}},
                {"size3DMax", {emitter->size3DMax().x, emitter->size3DMax().y, emitter->size3DMax().z}},
                {"sizeSeparateAxes", emitter->sizeSeparateAxes()},
                {"sizeOverLifetimeY", floatOverLifetimeJson(emitter->sizeOverLifetimeY())},
                {"sizeOverLifetimeZ", floatOverLifetimeJson(emitter->sizeOverLifetimeZ())},
                {"limitVelocity", std::move(limitOut)},
                {"forces", std::move(forcesOut)},
                {"lod", std::move(lodOut)},
                {"lodLevel", emitter->lodLevel()},
                {"cutoff", std::move(cutoffOut)},
                {"ring", std::move(ringOut)},
                {"parentParticles",
                 {{"enabled", emitter->parentParticles().enabled},
                  {"position", mh::ParticleEmitter::inheritName(emitter->parentParticles().position)},
                  {"rotation", mh::ParticleEmitter::inheritName(emitter->parentParticles().rotation)},
                  {"scale", mh::ParticleEmitter::inheritName(emitter->parentParticles().scale)},
                  {"color", mh::ParticleEmitter::inheritName(emitter->parentParticles().color)},
                  {"inheritVelocity", emitter->parentParticles().inheritVelocity},
                  {"dieWithParent", emitter->parentParticles().dieWithParent},
                  {"emitOn", mh::ParticleEmitter::feedName(emitter->parentParticles().emitOn)},
                  {"fed", emitter->parentEmitter() != nullptr},
                  {"sources", emitter->sourceCount()}}},
                {"killRule", std::move(killOut)},
                {"uvScroll", {emitter->uvScrollU(), emitter->uvScrollV()}},
                {"flipU", emitter->flipU()},
                {"frameBlend", emitter->frameBlend()},
                {"emission", emitter->emission()},
                {"softDistance", emitter->softDistance()},
                {"cameraFade", {emitter->cameraFadeNear(), emitter->cameraFadeFar()}},
                {"startDelay", emitter->startDelay()},
                {"accelerationRange",
                 {{"min",
                   {emitter->accelerationRangeMin().x, emitter->accelerationRangeMin().y,
                    emitter->accelerationRangeMin().z}},
                  {"max",
                   {emitter->accelerationRangeMax().x, emitter->accelerationRangeMax().y,
                    emitter->accelerationRangeMax().z}}}},
                {"positionOverLifetime", positionOverLifetimeJson(emitter->positionOverLifetime())},
                {"rotation3D", rotation3DJson(emitter->rotation3D())},
                {"velocityRange",
                 {{"min",
                   {emitter->velocityRangeMin().x, emitter->velocityRangeMin().y, emitter->velocityRangeMin().z}},
                  {"max",
                   {emitter->velocityRangeMax().x, emitter->velocityRangeMax().y, emitter->velocityRangeMax().z}}}},
                {"lineLength", emitter->lineLength()},
                {"immortal", emitter->immortal()},
                {"uvRect", {emitter->uvRect()[0], emitter->uvRect()[1], emitter->uvRect()[2], emitter->uvRect()[3]}},
                {"corners",
                 {{"enabled", emitter->corners().enabled},
                  {"positions", emitter->corners().position},
                  {"colors", emitter->corners().color}}},
                {"alphaRandom", emitter->alphaRandom()},
                {"alphaMax", emitter->alphaMax()},
                {"colorRandom", emitter->colorRandom()},
                {"colorMax", vec3Json(emitter->colorMax())},
                {"simulationSpeed", emitter->simulationSpeed()},
                {"paused", emitter->paused()},
                {"lengthScale", emitter->lengthScale()},
                {"velocityScale", emitter->velocityScale()},
                {"renderAlignment", mh::particleRenderAlignmentName(emitter->renderAlignment())},
                {"birthPrefab", emitter->birthPrefab()},
                {"birthFollow", emitter->birthFollow()},
                {"inheritVelocity", emitter->subInheritVelocity()},
                {"inheritColor", emitter->subInheritColor()},
                {"circleRadius", emitter->circleRadius()},
                {"radiusThickness", emitter->radiusThickness()},
                {"arc", emitter->arcDeg()},
                {"arcMode", mh::circleArcModeName(emitter->arcMode())},
                {"arcSpeed", emitter->arcSpeed()},
                {"arcSteps", emitter->arcSteps()},
                {"pivot", {emitter->pivotX(), emitter->pivotY()}},
                {"shader", emitter->shader().empty() ? "particle" : emitter->shader()},
                {"materialId", emitter->materialId()},
                {"meshCollider", mh::particleMeshColliderName(emitter->meshCollider())},
                {"prefabId", emitter->prefabId()},
                {"collisionPrefab", emitter->collisionPrefab()},
                {"deathPrefab", emitter->deathPrefab()},
                {"subEmitterLimit", emitter->subEmitterLimit()},
                {"dieOnCollision", emitter->dieOnCollision()},
                {"renderMode", mh::particleRenderModeName(emitter->renderMode())},
                {"sizeOverLifetime", floatOverLifetimeJson(emitter->sizeOverLifetime())},
                {"colorOverLifetime", colorOverLifetimeJson(emitter->colorOverLifetime())},
                {"alphaOverLifetime", floatOverLifetimeJson(emitter->alphaOverLifetime())},
                {"velocityOverLifetime", floatOverLifetimeJson(emitter->velocityOverLifetime())},
                {"rotationOverLifetime", floatOverLifetimeJson(emitter->rotationOverLifetime())},
                {"noise",
                 {
                     {"enabled", emitter->noise().enabled},
                     {"strength", emitter->noise().strength},
                     {"frequency", emitter->noise().frequency},
                     {"scrollSpeed", emitter->noise().scrollSpeed},
                     {"octaves", emitter->noise().octaves},
                     {"damping", emitter->noise().damping},
                     {"positionAmount", emitter->noise().positionAmount},
                     {"rotationAmount", emitter->noise().rotationAmount},
                     {"sizeAmount", emitter->noise().sizeAmount},
                     {"quality", mh::particleNoiseQualityName(emitter->noise().quality)},
                 }},
                {"secondTexture",
                 {
                     {"file", emitter->secondTexture().file},
                     {"mode", mh::ParticleEmitter::secondTextureModeName(emitter->secondTexture().mode)},
                     {"strength", emitter->secondTexture().strength},
                     {"scale", {emitter->secondTexture().scaleU, emitter->secondTexture().scaleV}},
                     {"scroll", {emitter->secondTexture().scrollU, emitter->secondTexture().scrollV}},
                 }},
                {"ribbon",
                 {
                     {"enabled", emitter->ribbon().enabled},
                     {"width", emitter->ribbon().width},
                     {"sizeAffectsWidth", emitter->ribbon().sizeAffectsWidth},
                     {"widthHead", emitter->ribbon().widthHead},
                     {"widthMiddle", emitter->ribbon().widthMiddle},
                     {"widthTail", emitter->ribbon().widthTail},
                     {"uv", mh::ParticleEmitter::ribbonUvName(emitter->ribbon().uv)},
                     {"tileLength", emitter->ribbon().tileLength},
                     {"smooth", emitter->ribbon().smooth},
                     {"breakDistance", emitter->ribbon().breakDistance},
                     {"colors",
                      {{"enabled", emitter->ribbon().colors},
                       {"left", emitter->ribbon().leftColor},
                       {"center", emitter->ribbon().centerColor},
                       {"right", emitter->ribbon().rightColor},
                       {"leftMiddle", emitter->ribbon().leftMiddleColor},
                       {"centerMiddle", emitter->ribbon().centerMiddleColor},
                       {"rightMiddle", emitter->ribbon().rightMiddleColor}}},
                 }},
                {"trails",
                 {
                     {"enabled", emitter->trails().enabled},
                     {"lifetime", emitter->trails().lifetime},
                     {"minVertexDistance", emitter->trails().minVertexDistance},
                     {"width", emitter->trails().width},
                     {"dieWithParticles", emitter->trails().dieWithParticles},
                     {"sizeAffectsWidth", emitter->trails().sizeAffectsWidth},
                     {"inheritParticleColor", emitter->trails().inheritParticleColor},
                 }},
            });
    }

    if (type == "set_mesh_instances")
    {
        std::string nodeResolveError;
        mh::Node* node = resolveNode(scene(), params.value("name", ""), &nodeResolveError);
        if (!node)
        {
            return errResult(request, nodeResolveError.empty() ? "node_not_found" : nodeResolveError);
        }
        mh::MeshInstances* copies = nullptr;
        for (const auto& object : node->objects())
        {
            copies = copies ? copies : (object ? object->asMeshInstances() : nullptr);
        }
        if (!copies)
        {
            return errResult(request, "no_mesh_instances_on_node");
        }
        // Refusals first, so a call that is refused changes nothing.
        std::string meshId = copies->meshId();
        std::vector<std::string> materials = copies->materialIds();
        if (params.contains("like"))
        {
            // The mesh and the materials of a mesh node, so a prop set out once is copied.
            std::string likeError;
            mh::Node* like = params["like"].is_string() ? resolveNode(scene(), params["like"].get<std::string>(), &likeError) : nullptr;
            if (!like)
            {
                return errResult(request, "like_not_found");
            }
            const mh::GameObject* source = nullptr;
            for (const auto& object : like->objects())
            {
                source = source ? source : (object ? object->asGameObject() : nullptr);
            }
            if (!source || !source->mesh() || scene().idOf(source->mesh()).empty())
            {
                return errResult(request, "like_has_no_mesh");
            }
            meshId = scene().idOf(source->mesh());
            materials.clear();
            for (const mh::Material* material : source->materials())
            {
                materials.push_back(material ? scene().idOf(material) : std::string());
            }
        }
        if (params.contains("mesh"))
        {
            if (!params["mesh"].is_string())
            {
                return errResult(request, "bad_mesh");
            }
            meshId = params["mesh"].get<std::string>();
        }
        if (params.contains("materials"))
        {
            if (!params["materials"].is_array())
            {
                return errResult(request, "bad_materials");
            }
            materials.clear();
            for (const auto& entry : params["materials"])
            {
                if (!entry.is_string())
                {
                    return errResult(request, "bad_materials");
                }
                materials.push_back(entry.get<std::string>());
            }
        }
        if (params.contains("castShadows") && !params["castShadows"].is_boolean())
        {
            return errResult(request, "bad_castShadows");
        }
        // A copy: {"position": [x, y, z], "rotation": [x, y, z] in degrees, "scale": [x, y, z] or one number}.
        const auto readCopies = [](const nlohmann::json& list, std::vector<mh::MeshInstance>& out) {
            if (!list.is_array())
            {
                return false;
            }
            const auto readVector = [](const nlohmann::json& value, mh::vector3& vector) {
                if (!value.is_array() || value.size() != 3 || !value[0].is_number() || !value[1].is_number() ||
                    !value[2].is_number())
                {
                    return false;
                }
                vector = {value[0].get<float>(), value[1].get<float>(), value[2].get<float>()};
                return true;
            };
            out.reserve(out.size() + list.size());
            for (const auto& entry : list)
            {
                if (!entry.is_object())
                {
                    return false;
                }
                mh::MeshInstance copy;
                if (entry.contains("position") && !readVector(entry["position"], copy.position))
                {
                    return false;
                }
                if (entry.contains("rotation"))
                {
                    mh::vector3 euler;
                    if (!readVector(entry["rotation"], euler))
                    {
                        return false;
                    }
                    copy.rotation = mh::quaternion::fromEulerYXZ(euler);
                }
                if (entry.contains("scale"))
                {
                    if (entry["scale"].is_number())
                    {
                        const float uniform = entry["scale"].get<float>();
                        copy.scale = {uniform, uniform, uniform};
                    }
                    else if (!readVector(entry["scale"], copy.scale))
                    {
                        return false;
                    }
                }
                out.push_back(copy);
            }
            return true;
        };
        std::vector<mh::MeshInstance> list = copies->instances();
        if (params.contains("instances"))
        {
            list.clear();
            if (!readCopies(params["instances"], list))
            {
                return errResult(request, "bad_instances");
            }
        }
        if (params.contains("add") && !readCopies(params["add"], list))
        {
            return errResult(request, "bad_add");
        }
        if (!meshId.empty() && !ensureMeshInScene(meshId))
        {
            return errResult(request, "mesh_not_found");
        }
        for (const std::string& id : materials)
        {
            if (!id.empty() && !ensureMaterialInScene(id))
            {
                return errResult(request, "material_not_found");
            }
        }
        copies->setMeshId(meshId);
        copies->setMaterialIds(materials);
        if (params.contains("castShadows"))
        {
            copies->setCastShadows(params["castShadows"].get<bool>());
        }
        if (params.contains("instances") || params.contains("add"))
        {
            copies->setInstances(std::move(list));
        }
        const mh::Mesh* mesh = meshId.empty() ? nullptr : scene().mesh(meshId);
        return okResult(
            request,
            {{"name", node->name()},
             {"mesh", copies->meshId()},
             {"materials", copies->materialIds()},
             {"parts", mesh ? static_cast<int>(mesh->subMeshes().empty() ? 1 : mesh->subMeshes().size()) : 0},
             {"castShadows", copies->castShadows()},
             {"count", copies->count()}});
    }

    if (type == "set_destructible")
    {
        std::string nodeResolveError;
        mh::Node* node = resolveNode(scene(), params.value("name", ""), &nodeResolveError);
        if (!node)
        {
            return errResult(request, nodeResolveError.empty() ? "node_not_found" : nodeResolveError);
        }
        mh::Destructible* destructible = nullptr;
        for (const auto& object : node->objects())
        {
            destructible = destructible ? destructible : (object ? object->asDestructible() : nullptr);
        }
        if (!destructible)
        {
            return errResult(request, "no_destructible_on_node");
        }
        // Refusals first, so a call that is refused changes nothing.
        mh::DestructibleSource source = destructible->source();
        if (params.contains("source"))
        {
            const std::string named = params["source"].is_string() ? params["source"].get<std::string>() : std::string();
            if (named != "pieces" && named != "cut")
            {
                return errResult(request, "bad_source");
            }
            source = named == "cut" ? mh::DestructibleSource::Cut : mh::DestructibleSource::Pieces;
        }
        std::string meshId = destructible->meshId();
        std::vector<std::string> materials = destructible->materialIds();
        if (params.contains("like"))
        {
            // The mesh and the materials of a mesh node: the model that is cut.
            std::string likeError;
            mh::Node* like = params["like"].is_string() ? resolveNode(scene(), params["like"].get<std::string>(), &likeError) : nullptr;
            if (!like)
            {
                return errResult(request, "like_not_found");
            }
            const mh::GameObject* model = nullptr;
            for (const auto& object : like->objects())
            {
                model = model ? model : (object ? object->asGameObject() : nullptr);
            }
            if (!model || !model->mesh() || scene().idOf(model->mesh()).empty())
            {
                return errResult(request, "like_has_no_mesh");
            }
            meshId = scene().idOf(model->mesh());
            materials.clear();
            for (const mh::Material* material : model->materials())
            {
                materials.push_back(material ? scene().idOf(material) : std::string());
            }
        }
        if (params.contains("mesh"))
        {
            if (!params["mesh"].is_string())
            {
                return errResult(request, "bad_mesh");
            }
            meshId = params["mesh"].get<std::string>();
        }
        if (params.contains("materials"))
        {
            if (!params["materials"].is_array())
            {
                return errResult(request, "bad_materials");
            }
            materials.clear();
            for (const auto& entry : params["materials"])
            {
                if (!entry.is_string())
                {
                    return errResult(request, "bad_materials");
                }
                materials.push_back(entry.get<std::string>());
            }
        }
        mh::vector3 cell = destructible->cell();
        if (params.contains("cell") && (!parseVec3(params["cell"], cell) || !(cell.x >= 0.05f && cell.y >= 0.05f && cell.z >= 0.05f) ||
                                        cell.x > 1000.f || cell.y > 1000.f || cell.z > 1000.f))
        {
            return errResult(request, "bad_cell");
        }
        // A number of the call within what the setting takes, or the setting as it is.
        std::string refused;
        const auto number = [&](const char* key, float low, float high, float now) {
            if (!params.contains(key))
            {
                return now;
            }
            const float value = params[key].is_number() ? params[key].get<float>() : low - 1.f;
            if (!(value >= low && value <= high))
            {
                refused = refused.empty() ? std::string("bad_") + key : refused;
                return now;
            }
            return value;
        };
        const float blockHealth = number("blockHealth", 1.f, 1.0e9f, destructible->blockHealth());
        const float density = number("density", 1.f, 100000.f, destructible->density());
        const float anchorHeight = number("anchorHeight", 0.f, 1000.f, destructible->anchorHeight());
        const float floorHeight = number("floorHeight", 0.1f, 1000.f, destructible->floorHeight());
        const float destroyedShare = number("destroyedShare", 0.f, 1.f, destructible->destroyedShare());
        const float warning = number("warning", 0.f, 60.f, destructible->warning());
        const float chunkSize = number("chunkSize", 0.1f, 1000.f, destructible->chunkSize());
        const float smallChunkMass = number("smallChunkMass", 0.f, 1.0e9f, destructible->smallChunkMass());
        const float insideUvScale = number("insideUvScale", 0.001f, 1000.f, destructible->insideUvScale());
        const float rubbleSpeed = number("rubbleSpeed", 0.f, 200.f, destructible->rubbleSpeed());
        const float shatterSpeed = number("shatterSpeed", 0.f, 1000.f, destructible->shatterSpeed());
        if (params.contains("rubble") && !params["rubble"].is_boolean())
        {
            return errResult(request, "bad_rubble");
        }
        if (params.contains("chunkDamage") && !params["chunkDamage"].is_boolean())
        {
            return errResult(request, "bad_chunkDamage");
        }
        const float effectSeconds = number("effectSeconds", 0.05f, 600.f, destructible->effectSeconds());
        for (const char* key : {"breakEffect", "collapseEffect", "impactEffect"})
        {
            if (params.contains(key) && !params[key].is_string())
            {
                return errResult(request, std::string("bad_") + key);
            }
        }
        std::string insideMaterial = destructible->insideMaterialId();
        if (params.contains("insideMaterial"))
        {
            if (!params["insideMaterial"].is_string())
            {
                return errResult(request, "bad_insideMaterial");
            }
            insideMaterial = params["insideMaterial"].get<std::string>();
        }
        int fragments = destructible->fragments();
        if (params.contains("fragments"))
        {
            if (!params["fragments"].is_number_integer() || params["fragments"].get<int>() < 0 || params["fragments"].get<int>() > 64)
            {
                refused = refused.empty() ? "bad_fragments" : refused;
            }
            else
            {
                fragments = params["fragments"].get<int>();
            }
        }
        int maxSpan = destructible->maxSpan();
        if (params.contains("maxSpan"))
        {
            if (!params["maxSpan"].is_number_integer() || params["maxSpan"].get<int>() < 0 || params["maxSpan"].get<int>() > 1000)
            {
                refused = refused.empty() ? "bad_maxSpan" : refused;
            }
            else
            {
                maxSpan = params["maxSpan"].get<int>();
            }
        }
        std::uint32_t layer = destructible->layer();
        std::uint32_t chunkLayer = destructible->chunkLayer();
        std::uint32_t smallChunkLayer = destructible->smallChunkLayer();
        const auto layerOf = [&](const char* key, std::uint32_t& out) {
            if (params.contains(key) && (!parseLayerMask(params[key], out) || std::string(layerMaskName(out)) == "Custom"))
            {
                refused = refused.empty() ? std::string("bad_") + key : refused;
            }
        };
        layerOf("layer", layer);
        layerOf("chunkLayer", chunkLayer);
        layerOf("smallChunkLayer", smallChunkLayer);
        if (!refused.empty())
        {
            return errResult(request, refused);
        }
        if (!meshId.empty() && !ensureMeshInScene(meshId))
        {
            return errResult(request, "mesh_not_found");
        }
        for (const std::string& id : materials)
        {
            if (!id.empty() && !ensureMaterialInScene(id))
            {
                return errResult(request, "material_not_found");
            }
        }
        if (!insideMaterial.empty() && !ensureMaterialInScene(insideMaterial))
        {
            return errResult(request, "material_not_found");
        }
        destructible->setInsideMaterialId(insideMaterial);
        destructible->setInsideUvScale(insideUvScale);
        destructible->setFragments(fragments);
        if (params.contains("rubble"))
        {
            destructible->setRubble(params["rubble"].get<bool>());
        }
        destructible->setRubbleSpeed(rubbleSpeed);
        destructible->setShatterSpeed(shatterSpeed);
        if (params.contains("chunkDamage"))
        {
            destructible->setChunkDamage(params["chunkDamage"].get<bool>());
        }
        destructible->setEffectSeconds(effectSeconds);
        if (params.contains("breakEffect"))
        {
            destructible->setBreakEffect(params["breakEffect"].get<std::string>());
        }
        if (params.contains("collapseEffect"))
        {
            destructible->setCollapseEffect(params["collapseEffect"].get<std::string>());
        }
        if (params.contains("impactEffect"))
        {
            destructible->setImpactEffect(params["impactEffect"].get<std::string>());
        }
        destructible->setSource(source);
        destructible->setMeshId(meshId);
        destructible->setMaterialIds(materials);
        destructible->setCell(cell);
        destructible->setBlockHealth(blockHealth);
        destructible->setDensity(density);
        destructible->setAnchorHeight(anchorHeight);
        destructible->setFloorHeight(floorHeight);
        destructible->setDestroyedShare(destroyedShare);
        destructible->setMaxSpan(maxSpan);
        destructible->setLayer(layer);
        destructible->setWarning(warning);
        destructible->setChunkSize(chunkSize);
        destructible->setChunkLayer(chunkLayer);
        destructible->setSmallChunkMass(smallChunkMass);
        destructible->setSmallChunkLayer(smallChunkLayer);
        // What will be a block when the game runs: every mesh on an active node under this
        // one, or the cells of the grid over the mesh's box.
        int pieces = 0;
        {
            std::vector<const mh::Node*> stack;
            for (const auto& child : node->children())
            {
                if (child)
                {
                    stack.push_back(child.get());
                }
            }
            while (!stack.empty())
            {
                const mh::Node* at = stack.back();
                stack.pop_back();
                if (!at->active())
                {
                    continue;
                }
                for (const auto& child : at->children())
                {
                    if (child)
                    {
                        stack.push_back(child.get());
                    }
                }
                for (const auto& object : at->objects())
                {
                    const mh::GameObject* piece = object ? object->asGameObject() : nullptr;
                    if (piece && piece->mesh() && piece->mesh()->indexCount() >= 3)
                    {
                        ++pieces;
                        break;
                    }
                }
            }
        }
        int cells = 0;
        if (const mh::Mesh* mesh = meshId.empty() ? nullptr : scene().mesh(meshId))
        {
            mh::Aabb box;
            mh::mhMeshBounds(mesh, &box);
            if (!box.empty)
            {
                // As the engine cuts: a cell of 0.05 at least, 64 of them along an axis at most.
                const auto across = [](float from, float to, float size) {
                    const float wanted = std::max(to - from, 1.0e-4f) / std::max(size, 0.05f) - 1.0e-4f;
                    return static_cast<int>(std::min(std::max(std::ceil(wanted), 1.f), 64.f));
                };
                const mh::vector3 size = destructible->cell();
                cells = across(box.min.x, box.max.x, size.x) * across(box.min.y, box.max.y, size.y) * across(box.min.z, box.max.z, size.z);
            }
        }
        const bool cut = destructible->source() == mh::DestructibleSource::Cut;
        return okResult(
            request,
            {{"name", node->name()},
             {"source", cut ? "cut" : "pieces"},
             {"mesh", destructible->meshId()},
             {"materials", destructible->materialIds()},
             {"cell", {destructible->cell().x, destructible->cell().y, destructible->cell().z}},
             {"pieces", pieces},
             {"cells", cells},
             {"blockHealth", destructible->blockHealth()},
             {"density", destructible->density()},
             {"maxSpan", destructible->maxSpan()},
             {"anchorHeight", destructible->anchorHeight()},
             {"floorHeight", destructible->floorHeight()},
             {"destroyedShare", destructible->destroyedShare()},
             {"layer", layerMaskName(destructible->layer())},
             {"fragments", destructible->fragments()},
             {"insideMaterial", destructible->insideMaterialId()},
             {"insideUvScale", destructible->insideUvScale()},
             {"rubble", destructible->rubble()},
             {"rubbleSpeed", destructible->rubbleSpeed()},
             {"shatterSpeed", destructible->shatterSpeed()},
             {"chunkDamage", destructible->chunkDamage()},
             {"breakEffect", destructible->breakEffect()},
             {"collapseEffect", destructible->collapseEffect()},
             {"impactEffect", destructible->impactEffect()},
             {"effectSeconds", destructible->effectSeconds()},
             {"warning", destructible->warning()},
             {"chunkSize", destructible->chunkSize()},
             {"chunkLayer", layerMaskName(destructible->chunkLayer())},
             {"smallChunkMass", destructible->smallChunkMass()},
             {"smallChunkLayer", layerMaskName(destructible->smallChunkLayer())}});
    }

    if (type == "set_virtual_geometry")
    {
        std::string nodeResolveError;
        mh::Node* node = resolveNode(scene(), params.value("name", ""), &nodeResolveError);
        if (!node)
        {
            return errResult(request, nodeResolveError.empty() ? "node_not_found" : nodeResolveError);
        }
        mh::VirtualGeometry* drawn = nullptr;
        for (const auto& object : node->objects())
        {
            drawn = drawn ? drawn : (object ? object->asVirtualGeometry() : nullptr);
        }
        if (!drawn)
        {
            return errResult(request, "no_virtual_geometry_on_node");
        }
        // Refusals first, so a call that is refused changes nothing.
        std::string meshId = drawn->meshId();
        std::vector<std::string> materials = drawn->materialIds();
        if (params.contains("like"))
        {
            // The mesh and the materials of a mesh node, so a model set out as a mesh is taken.
            std::string likeError;
            mh::Node* like = params["like"].is_string() ? resolveNode(scene(), params["like"].get<std::string>(), &likeError) : nullptr;
            if (!like)
            {
                return errResult(request, "like_not_found");
            }
            const mh::GameObject* source = nullptr;
            for (const auto& object : like->objects())
            {
                source = source ? source : (object ? object->asGameObject() : nullptr);
            }
            if (!source || !source->mesh() || scene().idOf(source->mesh()).empty())
            {
                return errResult(request, "like_has_no_mesh");
            }
            meshId = scene().idOf(source->mesh());
            materials.clear();
            for (const mh::Material* material : source->materials())
            {
                materials.push_back(material ? scene().idOf(material) : std::string());
            }
        }
        if (params.contains("mesh"))
        {
            if (!params["mesh"].is_string())
            {
                return errResult(request, "bad_mesh");
            }
            meshId = params["mesh"].get<std::string>();
        }
        if (params.contains("materials"))
        {
            if (!params["materials"].is_array())
            {
                return errResult(request, "bad_materials");
            }
            materials.clear();
            for (const auto& entry : params["materials"])
            {
                if (!entry.is_string())
                {
                    return errResult(request, "bad_materials");
                }
                materials.push_back(entry.get<std::string>());
            }
        }
        for (const char* key : {"pixelError", "dissolve", "highlight"})
        {
            if (params.contains(key) && !params[key].is_number())
            {
                return errResult(request, std::string("bad_") + key);
            }
        }
        for (const char* key : {"castShadows", "outline"})
        {
            if (params.contains(key) && !params[key].is_boolean())
            {
                return errResult(request, std::string("bad_") + key);
            }
        }
        mh::DissolveStyle dissolveStyle = drawn->dissolveStyle();
        if (params.contains("dissolveStyle"))
        {
            const std::string style = params["dissolveStyle"].is_string() ? params["dissolveStyle"].get<std::string>() : std::string();
            if (style == "points")
            {
                dissolveStyle = mh::DissolveStyle::Points;
            }
            else if (style == "edge")
            {
                dissolveStyle = mh::DissolveStyle::Edge;
            }
            else if (style == "chunks")
            {
                dissolveStyle = mh::DissolveStyle::Chunks;
            }
            else if (style == "sweep")
            {
                dissolveStyle = mh::DissolveStyle::Sweep;
            }
            else if (style == "noise")
            {
                dissolveStyle = mh::DissolveStyle::Noise;
            }
            else
            {
                return errResult(request, "bad_dissolveStyle");
            }
        }
        mh::vector3 dissolveEdgeColor = drawn->dissolveEdgeColor();
        mh::vector3 highlightColor = drawn->highlightColor();
        mh::vector3 outlineColor = drawn->outlineColor();
        const std::pair<const char*, mh::vector3*> colors[] = {
            {"dissolveEdgeColor", &dissolveEdgeColor}, {"highlightColor", &highlightColor}, {"outlineColor", &outlineColor}};
        for (const auto& entry : colors)
        {
            if (params.contains(entry.first) && !parseColor3(params[entry.first], *entry.second))
            {
                return errResult(request, std::string("bad_") + entry.first);
            }
        }
        // It takes no pose: a mesh with a skin is refused, as its cook is.
        const LibraryAsset* meshAsset = meshId.empty() ? nullptr : libraryAsset(meshId, "mesh");
        if (meshAsset && !meshAsset->parts.empty())
        {
            return errResult(request, "skinned_mesh");
        }
        if (!meshId.empty() && !ensureMeshInScene(meshId))
        {
            return errResult(request, "mesh_not_found");
        }
        for (const std::string& id : materials)
        {
            if (!id.empty() && !ensureMaterialInScene(id))
            {
                return errResult(request, "material_not_found");
            }
        }
        while (!materials.empty() && materials.back().empty())
        {
            materials.pop_back();
        }
        if (drawn->meshId() != meshId)
        {
            drawn->setMeshId(meshId);
        }
        drawn->setMaterialIds(materials);
        if (params.contains("pixelError"))
        {
            drawn->setPixelError(params["pixelError"].get<float>());
        }
        if (params.contains("castShadows"))
        {
            drawn->setCastShadows(params["castShadows"].get<bool>());
        }
        if (params.contains("dissolve"))
        {
            drawn->setDissolve(params["dissolve"].get<float>());
        }
        drawn->setDissolveStyle(dissolveStyle);
        drawn->setDissolveEdgeColor(dissolveEdgeColor);
        if (params.contains("highlight"))
        {
            drawn->setHighlight(params["highlight"].get<float>());
        }
        drawn->setHighlightColor(highlightColor);
        if (params.contains("outline"))
        {
            drawn->setOutline(params["outline"].get<bool>());
        }
        drawn->setOutlineColor(outlineColor);
        const mh::Mesh* mesh = meshId.empty() ? nullptr : scene().mesh(meshId);
        const char* styleName = drawn->dissolveStyle() == mh::DissolveStyle::Edge     ? "edge"
                                : drawn->dissolveStyle() == mh::DissolveStyle::Chunks ? "chunks"
                                : drawn->dissolveStyle() == mh::DissolveStyle::Sweep  ? "sweep"
                                : drawn->dissolveStyle() == mh::DissolveStyle::Noise  ? "noise"
                                                                                      : "points";
        return okResult(
            request,
            {{"name", node->name()},
             {"mesh", drawn->meshId()},
             {"materials", drawn->materialIds()},
             {"parts", mesh ? static_cast<int>(mesh->subMeshes().empty() ? 1 : mesh->subMeshes().size()) : 0},
             // Whether the mesh has its clusters cooked: without them it is drawn whole.
             {"virtual", meshAsset != nullptr && meshAsset->virtualGeometry},
             {"pixelError", drawn->pixelError()},
             {"castShadows", drawn->castShadows()},
             {"dissolve", drawn->dissolve()},
             {"dissolveStyle", styleName},
             {"dissolveEdgeColor", vec3Json(drawn->dissolveEdgeColor())},
             {"highlight", drawn->highlight()},
             {"highlightColor", vec3Json(drawn->highlightColor())},
             {"outline", drawn->outline()},
             {"outlineColor", vec3Json(drawn->outlineColor())}});
    }

    if (type == "set_navigation")
    {
        std::string nodeResolveError;
        mh::Node* node = resolveNode(scene(), params.value("name", ""), &nodeResolveError);
        if (!node)
        {
            return errResult(request, nodeResolveError.empty() ? "node_not_found" : nodeResolveError);
        }
        mh::Navigation* navigation = nullptr;
        for (const auto& object : node->objects())
        {
            navigation = navigation ? navigation : (object ? object->asNavigation() : nullptr);
        }
        if (!navigation)
        {
            return errResult(request, "no_navigation_on_node");
        }
        // Refusals first, so a call that is refused changes nothing.
        const auto point = [](const nlohmann::json& value, mh::vector3& out) {
            if (!value.is_array() || value.size() != 3 || !value[0].is_number() || !value[1].is_number() ||
                !value[2].is_number())
            {
                return false;
            }
            out = {value[0].get<float>(), value[1].get<float>(), value[2].get<float>()};
            return true;
        };
        if (params.contains("size") &&
            (!params["size"].is_array() || params["size"].size() != 2 || !params["size"][0].is_number() ||
             !params["size"][1].is_number()))
        {
            return errResult(request, "bad_size");
        }
        for (const char* key : {"cellSize", "agentRadius", "agentHeight", "stepHeight", "probeUp", "probeDown"})
        {
            if (params.contains(key) && !params[key].is_number())
            {
                return errResult(request, std::string("bad_") + key);
            }
        }
        if (params.contains("layerMask") && !params["layerMask"].is_number_unsigned())
        {
            return errResult(request, "bad_layerMask");
        }
        if (params.contains("plane") &&
            (!params["plane"].is_string() || (params["plane"].get<std::string>() != "xz" && params["plane"].get<std::string>() != "xy")))
        {
            return errResult(request, "bad_plane");
        }
        if (params.contains("method") &&
            (!params["method"].is_string() || (params["method"].get<std::string>() != "mesh" && params["method"].get<std::string>() != "grid")))
        {
            return errResult(request, "bad_method");
        }
        for (const char* key : {"bakeOnStart", "bake", "background"})
        {
            if (params.contains(key) && !params[key].is_boolean())
            {
                return errResult(request, std::string("bad_") + key);
            }
        }
        mh::vector3 pathFrom;
        mh::vector3 pathTo;
        const bool wantsPath = params.contains("pathFrom") || params.contains("pathTo");
        if (wantsPath && (!params.contains("pathFrom") || !params.contains("pathTo") ||
                          !point(params["pathFrom"], pathFrom) || !point(params["pathTo"], pathTo)))
        {
            return errResult(request, "bad_path");
        }
        if (params.contains("plane"))
        {
            navigation->setPlane(params["plane"].get<std::string>() == "xy" ? mh::NavPlane::XY : mh::NavPlane::XZ);
        }
        if (params.contains("method"))
        {
            navigation->setMethod(params["method"].get<std::string>() == "grid" ? mh::NavMethod::Grid : mh::NavMethod::Mesh);
        }
        if (params.contains("size"))
        {
            navigation->setSize({params["size"][0].get<float>(), params["size"][1].get<float>()});
        }
        if (params.contains("cellSize"))
        {
            navigation->setCellSize(params["cellSize"].get<float>());
        }
        if (params.contains("agentRadius"))
        {
            navigation->setAgentRadius(params["agentRadius"].get<float>());
        }
        if (params.contains("agentHeight"))
        {
            navigation->setAgentHeight(params["agentHeight"].get<float>());
        }
        if (params.contains("stepHeight"))
        {
            navigation->setStepHeight(params["stepHeight"].get<float>());
        }
        if (params.contains("probeUp"))
        {
            navigation->setProbeUp(params["probeUp"].get<float>());
        }
        if (params.contains("probeDown"))
        {
            navigation->setProbeDown(params["probeDown"].get<float>());
        }
        if (params.contains("layerMask"))
        {
            navigation->setLayerMask(params["layerMask"].get<std::uint32_t>());
        }
        if (params.contains("bakeOnStart"))
        {
            navigation->setBakeOnStart(params["bakeOnStart"].get<bool>());
        }
        if (params.contains("background"))
        {
            navigation->setBakeInBackground(params["background"].get<bool>());
        }
        if (params.value("bake", false))
        {
            navigation->bake(scene().physics(), node->worldMatrix());
        }
        nlohmann::json result = {
            {"name", node->name()},
            {"plane", navigation->plane() == mh::NavPlane::XY ? "xy" : "xz"},
            {"method", navigation->usesMesh() ? "mesh" : "grid"},
            {"size", {navigation->size().x, navigation->size().y}},
            {"cellSize", navigation->cellSize()},
            {"agentRadius", navigation->agentRadius()},
            {"agentHeight", navigation->agentHeight()},
            {"stepHeight", navigation->stepHeight()},
            {"probeUp", navigation->probeUp()},
            {"probeDown", navigation->probeDown()},
            {"layerMask", navigation->layerMask()},
            {"bakeOnStart", navigation->bakeOnStart()},
            {"background", navigation->bakeInBackground()},
            {"baked", navigation->baked()}};
        if (navigation->baked() && navigation->usesMesh())
        {
            result["polygons"] = navigation->mesh().polygonCount();
            result["tiles"] = navigation->mesh().tileCount();
            result["bakeMs"] = navigation->bakeMs();
        }
        else if (navigation->baked())
        {
            const mh::NavGrid& grid = navigation->grid();
            result["cols"] = grid.cols();
            result["rows"] = grid.rows();
            result["walkable"] = grid.walkableCount();
            result["bakeMs"] = navigation->bakeMs();
        }
        if (wantsPath)
        {
            std::vector<mh::vector3> found;
            const bool way = navigation->baked() && navigation->findPath(pathFrom, pathTo, found);
            nlohmann::json points = nlohmann::json::array();
            for (const mh::vector3& at : found)
            {
                points.push_back({at.x, at.y, at.z});
            }
            result["pathFound"] = way;
            result["path"] = std::move(points);
        }
        return okResult(request, std::move(result));
    }

    if (type == "set_nav_agent")
    {
        std::string nodeResolveError;
        mh::Node* node = resolveNode(scene(), params.value("name", ""), &nodeResolveError);
        if (!node)
        {
            return errResult(request, nodeResolveError.empty() ? "node_not_found" : nodeResolveError);
        }
        for (const char* key : {"speed", "stoppingDistance", "turnSpeed", "radius"})
        {
            if (params.contains(key) && !params[key].is_number())
            {
                return errResult(request, std::string("bad_") + key);
            }
        }
        if (params.contains("avoidance") && !params["avoidance"].is_boolean())
        {
            return errResult(request, "bad_avoidance");
        }
        if (params.contains("avoidLayers") && !params["avoidLayers"].is_number_unsigned())
        {
            return errResult(request, "bad_avoidLayers");
        }
        mh::NavAgent* agent = nullptr;
        for (const auto& object : node->objects())
        {
            agent = agent ? agent : (object ? object->asNavAgent() : nullptr);
        }
        if (!agent && params.value("attach", false))
        {
            agent = scene().addNavAgent(node);
        }
        if (!agent)
        {
            return errResult(request, "no_nav_agent_on_node");
        }
        if (params.contains("speed"))
        {
            agent->setSpeed(params["speed"].get<float>());
        }
        if (params.contains("stoppingDistance"))
        {
            agent->setStoppingDistance(params["stoppingDistance"].get<float>());
        }
        if (params.contains("turnSpeed"))
        {
            agent->setTurnSpeed(params["turnSpeed"].get<float>());
        }
        if (params.contains("radius"))
        {
            agent->setRadius(params["radius"].get<float>());
        }
        if (params.contains("avoidance"))
        {
            agent->setAvoidance(params["avoidance"].get<bool>());
        }
        if (params.contains("avoidLayers"))
        {
            agent->setAvoidLayers(params["avoidLayers"].get<std::uint32_t>());
        }
        return okResult(
            request,
            {{"name", node->name()},
             {"speed", agent->speed()},
             {"stoppingDistance", agent->stoppingDistance()},
             {"turnSpeed", agent->turnSpeed()},
             {"radius", agent->radius()},
             {"avoidance", agent->avoidance()},
             {"avoidLayers", agent->avoidLayers()}});
    }

    if (type == "set_city_builder")
    {
        std::string nodeResolveError;
        mh::Node* node = resolveNode(scene(), params.value("name", ""), &nodeResolveError);
        if (!node)
        {
            return errResult(request, nodeResolveError.empty() ? "node_not_found" : nodeResolveError);
        }
        mh::CityBuilder* city = nullptr;
        for (const auto& object : node->objects())
        {
            city = city ? city : (object ? object->asCityBuilder() : nullptr);
        }
        if (!city)
        {
            return errResult(request, "no_city_builder_on_node");
        }
        // Refusals first, so a call that is refused changes nothing.
        for (const char* key : {"seed", "avenueEvery", "avenueWidth", "blockMin", "blockMax"})
        {
            if (params.contains(key) && (!params[key].is_number_integer() || params[key].get<int>() < 0))
            {
                return errResult(request, std::string("bad_") + key);
            }
        }
        for (const char* key : {"cellSize", "parkChance", "emptyChance"})
        {
            if (params.contains(key) && !params[key].is_number())
            {
                return errResult(request, std::string("bad_") + key);
            }
        }
        for (const char* key : {"randomSeed", "ringRoad", "generateOnStart", "stamp", "followTerrain", "generate", "clear"})
        {
            if (params.contains(key) && !params[key].is_boolean())
            {
                return errResult(request, std::string("bad_") + key);
            }
        }
        std::vector<mh::CityDistrictEntry> districts = city->districts();
        if (params.contains("districts"))
        {
            if (!params["districts"].is_array())
            {
                return errResult(request, "bad_districts");
            }
            districts.clear();
            for (const auto& row : params["districts"])
            {
                bool good = row.is_object() && row.contains("name") && row["name"].is_string() &&
                            !row["name"].get<std::string>().empty();
                for (const char* key : {"x", "z", "radius"})
                {
                    good = good && (!row.contains(key) || row[key].is_number());
                }
                if (!good)
                {
                    return errResult(request, "bad_districts");
                }
                mh::CityDistrictEntry entry;
                entry.name = row["name"].get<std::string>();
                entry.x = row.value("x", 0.f);
                entry.z = row.value("z", 0.f);
                entry.radius = row.value("radius", 0.f);
                districts.push_back(std::move(entry));
            }
        }
        for (const char* key : {"road", "roadStraight", "roadCorner", "roadTee", "roadCross", "roadEnd"})
        {
            if (params.contains(key) && !params[key].is_string())
            {
                return errResult(request, std::string("bad_") + key);
            }
        }
        if (params.contains("grid") &&
            (!params["grid"].is_array() || params["grid"].size() != 2 || !params["grid"][0].is_number_integer() ||
             !params["grid"][1].is_number_integer() || params["grid"][0].get<int>() < 3 || params["grid"][1].get<int>() < 3))
        {
            return errResult(request, "bad_grid");
        }
        std::vector<mh::CityBuildingEntry> buildings = city->buildings();
        if (params.contains("buildings"))
        {
            if (!params["buildings"].is_array())
            {
                return errResult(request, "bad_buildings");
            }
            buildings.clear();
            for (const auto& row : params["buildings"])
            {
                bool good = row.is_object() && row.contains("prefab") && row["prefab"].is_string();
                for (const char* key : {"width", "depth"})
                {
                    good = good && (!row.contains(key) || (row[key].is_number_integer() && row[key].get<int>() >= 1));
                }
                for (const char* key : {"weight", "centerMin", "centerMax", "heightMin", "heightMax"})
                {
                    good = good && (!row.contains(key) || row[key].is_number());
                }
                good = good && (!row.contains("park") || row["park"].is_boolean());
                good = good && (!row.contains("district") || row["district"].is_string());
                if (!good)
                {
                    return errResult(request, "bad_buildings");
                }
                mh::CityBuildingEntry entry;
                entry.prefab = row["prefab"].get<std::string>();
                entry.width = row.value("width", 1);
                entry.depth = row.value("depth", 1);
                entry.weight = row.value("weight", 1.f);
                entry.centerMin = row.value("centerMin", 0.f);
                entry.centerMax = row.value("centerMax", 1.f);
                entry.park = row.value("park", false);
                entry.heightMin = row.value("heightMin", 1.f);
                entry.heightMax = row.value("heightMax", entry.heightMin);
                entry.district = row.value("district", "");
                buildings.push_back(std::move(entry));
            }
        }
        if (params.contains("seed"))
        {
            city->setSeed(static_cast<std::uint32_t>(params["seed"].get<int>()));
        }
        if (params.contains("randomSeed"))
        {
            city->setRandomSeed(params["randomSeed"].get<bool>());
        }
        if (params.contains("cellSize"))
        {
            city->setCellSize(params["cellSize"].get<float>());
        }
        if (params.contains("grid"))
        {
            city->setGrid(params["grid"][0].get<int>(), params["grid"][1].get<int>());
        }
        if (params.contains("avenueEvery") || params.contains("avenueWidth"))
        {
            city->setAvenues(params.value("avenueEvery", city->avenueEvery()), params.value("avenueWidth", city->avenueWidth()));
        }
        if (params.contains("blockMin") || params.contains("blockMax"))
        {
            city->setBlockSize(params.value("blockMin", city->blockMin()), params.value("blockMax", city->blockMax()));
        }
        if (params.contains("ringRoad"))
        {
            city->setRingRoad(params["ringRoad"].get<bool>());
        }
        if (params.contains("parkChance"))
        {
            city->setParkChance(params["parkChance"].get<float>());
        }
        if (params.contains("emptyChance"))
        {
            city->setEmptyChance(params["emptyChance"].get<float>());
        }
        if (params.contains("generateOnStart"))
        {
            city->setGenerateOnStart(params["generateOnStart"].get<bool>());
        }
        if (params.contains("stamp"))
        {
            city->setStamp(params["stamp"].get<bool>());
        }
        if (params.contains("buildings"))
        {
            city->setBuildings(std::move(buildings));
        }
        if (params.contains("districts"))
        {
            city->setDistricts(std::move(districts));
        }
        if (params.contains("followTerrain"))
        {
            city->setFollowTerrain(params["followTerrain"].get<bool>());
        }
        if (params.contains("road"))
        {
            city->setRoad(params["road"].get<std::string>());
        }
        if (params.contains("roadStraight"))
        {
            city->setRoadStraight(params["roadStraight"].get<std::string>());
        }
        if (params.contains("roadCorner"))
        {
            city->setRoadCorner(params["roadCorner"].get<std::string>());
        }
        if (params.contains("roadTee"))
        {
            city->setRoadTee(params["roadTee"].get<std::string>());
        }
        if (params.contains("roadCross"))
        {
            city->setRoadCross(params["roadCross"].get<std::string>());
        }
        if (params.contains("roadEnd"))
        {
            city->setRoadEnd(params["roadEnd"].get<std::string>());
        }
        bool generated = false;
        std::string generateError;
        if (params.value("clear", false))
        {
            city->clear(scene());
        }
        if (params.value("generate", false))
        {
            generated = city->generate(scene());
            generateError = city->error();
        }
        if (m_selected && !scene().isLive(m_selected, m_selected->generation()))
        {
            m_selected = node;
        }
        nlohmann::json rows = nlohmann::json::array();
        for (const mh::CityBuildingEntry& entry : city->buildings())
        {
            rows.push_back({
                {"prefab", entry.prefab},
                {"width", entry.width},
                {"depth", entry.depth},
                {"weight", entry.weight},
                {"centerMin", entry.centerMin},
                {"centerMax", entry.centerMax},
                {"park", entry.park},
                {"heightMin", entry.heightMin},
                {"heightMax", entry.heightMax},
                {"district", entry.district},
            });
        }
        nlohmann::json districtRows = nlohmann::json::array();
        for (const mh::CityDistrictEntry& entry : city->districts())
        {
            districtRows.push_back({{"name", entry.name}, {"x", entry.x}, {"z", entry.z}, {"radius", entry.radius}});
        }
        const mh::CityPlan& plan = city->plan();
        int parks = 0;
        for (const mh::CityBlock& block : plan.blocks)
        {
            parks += block.park ? 1 : 0;
        }
        const mh::Node* map = city->mapNode();
        nlohmann::json out = {
            {"name", node->name()},
            {"seed", city->seed()},
            {"randomSeed", city->randomSeed()},
            {"cellSize", city->cellSize()},
            {"grid", {city->gridWidth(), city->gridDepth()}},
            {"avenueEvery", city->avenueEvery()},
            {"avenueWidth", city->avenueWidth()},
            {"blockMin", city->blockMin()},
            {"blockMax", city->blockMax()},
            {"ringRoad", city->ringRoad()},
            {"parkChance", city->parkChance()},
            {"emptyChance", city->emptyChance()},
            {"generateOnStart", city->generateOnStart()},
            {"stamp", city->stamp()},
            {"buildings", rows},
            {"districts", districtRows},
            {"followTerrain", city->followTerrain()},
            {"road", city->road()},
            {"roadStraight", city->roadStraight()},
            {"roadCorner", city->roadCorner()},
            {"roadTee", city->roadTee()},
            {"roadCross", city->roadCross()},
            {"roadEnd", city->roadEnd()},
            {"map", map ? map->name() : std::string()},
            {"plan",
             {{"seed", plan.seed},
              {"blocks", plan.blocks.size()},
              {"parks", parks},
              {"lots", plan.lots.size()},
              {"roads", plan.roads.size()}}},
            {"placed", city->placedCount()},
            {"removed", city->removedCount()},
        };
        if (params.value("generate", false))
        {
            out["generated"] = generated;
            if (!generated)
            {
                out["error"] = generateError;
            }
        }
        return okResult(request, out);
    }

    if (type == "set_dungeon_builder")
    {
        std::string nodeResolveError;
        mh::Node* node = resolveNode(scene(), params.value("name", ""), &nodeResolveError);
        if (!node)
        {
            return errResult(request, nodeResolveError.empty() ? "node_not_found" : nodeResolveError);
        }
        mh::DungeonBuilder* builder = nullptr;
        for (const auto& object : node->objects())
        {
            builder = builder ? builder : (object ? object->asDungeonBuilder() : nullptr);
        }
        if (!builder)
        {
            return errResult(request, "no_dungeon_builder_on_node");
        }
        // Refusals first, so a call that is refused changes nothing.
        for (const char* key : {"seed", "roomCount", "attempts", "corridorWidth", "floorTile", "wallTile", "caveSmooth", "doorTile"})
        {
            if (params.contains(key) && !params[key].is_number_integer())
            {
                return errResult(request, std::string("bad_") + key);
            }
        }
        if (params.contains("model") &&
            (!params["model"].is_string() || (params["model"].get<std::string>() != "prefabs" && params["model"].get<std::string>() != "tiles" &&
                                              params["model"].get<std::string>() != "caves" && params["model"].get<std::string>() != "pieces" &&
                                              params["model"].get<std::string>() != "learned" && params["model"].get<std::string>() != "free")))
        {
            return errResult(request, "bad_model");
        }
        if (params.contains("caveFill") && !params["caveFill"].is_number())
        {
            return errResult(request, "bad_caveFill");
        }
        if (params.contains("emptyWeight") && !params["emptyWeight"].is_number())
        {
            return errResult(request, "bad_emptyWeight");
        }
        if (params.contains("walkable"))
        {
            bool good = params["walkable"].is_array() && params["walkable"].size() <= 256;
            for (const auto& tile : good ? params["walkable"] : nlohmann::json::array())
            {
                good = good && tile.is_number_integer() && tile.get<int>() >= 0;
            }
            if (!good)
            {
                return errResult(request, "bad_walkable");
            }
        }
        for (const char* key : {"edgePrefix", "borderEdge", "sample"})
        {
            if (params.contains(key) && !params[key].is_string())
            {
                return errResult(request, std::string("bad_") + key);
            }
        }
        for (const char* key : {"grid", "roomSize", "pieceGrid"})
        {
            if (params.contains(key) &&
                (!params[key].is_array() || params[key].size() != 2 || !params[key][0].is_number_integer() ||
                 !params[key][1].is_number_integer()))
            {
                return errResult(request, std::string("bad_") + key);
            }
        }
        for (const char* key : {"loops", "wallThickness"})
        {
            if (params.contains(key) && !params[key].is_number())
            {
                return errResult(request, std::string("bad_") + key);
            }
        }
        if (params.contains("seed") && params["seed"].get<std::int64_t>() < 0)
        {
            return errResult(request, "bad_seed");
        }
        if (params.contains("cellSize") && !params["cellSize"].is_number())
        {
            return errResult(request, "bad_cellSize");
        }
        for (const char* key : {"randomSeed", "generateOnStart", "generate", "clear", "wallColliders", "wallAuto", "shareWalls", "instanced", "tiles3d", "stamp"})
        {
            if (params.contains(key) && !params[key].is_boolean())
            {
                return errResult(request, std::string("bad_") + key);
            }
        }
        for (const char* key : {"startRoom", "endRoom", "doorCap", "doorPrefix", "doorway", "corridorDoor", "stairs", "wallPrefix", "floorPrefab", "wallPrefab"})
        {
            if (params.contains(key) && !params[key].is_string())
            {
                return errResult(request, std::string("bad_") + key);
            }
        }
        if (params.contains("floors") && (!params["floors"].is_number_integer() || params["floors"].get<int>() < 1 || params["floors"].get<int>() > 16))
        {
            return errResult(request, "bad_floors");
        }
        if (params.contains("floorHeight") && (!params["floorHeight"].is_number() || !(params["floorHeight"].get<float>() > 0.1f)))
        {
            return errResult(request, "bad_floorHeight");
        }
        if (params.contains("spawnEvery") && !params["spawnEvery"].is_number_integer())
        {
            return errResult(request, "bad_spawnEvery");
        }
        std::vector<mh::DungeonSpawnRule> spawns = builder->spawns();
        if (params.contains("spawns"))
        {
            if (!params["spawns"].is_array())
            {
                return errResult(request, "bad_spawns");
            }
            spawns.clear();
            for (const auto& entry : params["spawns"])
            {
                bool good = entry.is_object() && entry.contains("prefab") && entry["prefab"].is_string();
                for (const char* key : {"minSteps", "maxSteps", "max", "perRoom", "minZone", "maxZone", "countMin", "countMax"})
                {
                    good = good && (!entry.contains(key) || entry[key].is_number_integer());
                }
                for (const char* key : {"chance", "chanceFar", "weight", "spread", "apart", "cost"})
                {
                    good = good && (!entry.contains(key) || entry[key].is_number());
                }
                for (const char* key : {"point", "where"})
                {
                    good = good && (!entry.contains(key) || entry[key].is_string());
                }
                if (!good)
                {
                    return errResult(request, "bad_spawns");
                }
                mh::DungeonSpawnRule rule;
                rule.prefab = entry["prefab"].get<std::string>();
                rule.point = entry.value("point", "Spawn");
                const std::string where = entry.value("where", "any");
                if (where == "any")
                {
                    rule.where = mh::DungeonSpawnWhere::Any;
                }
                else if (where == "start")
                {
                    rule.where = mh::DungeonSpawnWhere::Start;
                }
                else if (where == "end")
                {
                    rule.where = mh::DungeonSpawnWhere::End;
                }
                else if (where == "between")
                {
                    rule.where = mh::DungeonSpawnWhere::Between;
                }
                else if (where == "notStart")
                {
                    rule.where = mh::DungeonSpawnWhere::NotStart;
                }
                else
                {
                    return errResult(request, "bad_spawns");
                }
                rule.minSteps = entry.value("minSteps", 0);
                rule.maxSteps = entry.value("maxSteps", -1);
                rule.chance = entry.value("chance", 1.f);
                rule.chanceFar = entry.value("chanceFar", -1.f);
                rule.weight = entry.value("weight", 1.f);
                rule.maxCount = entry.value("max", 0);
                rule.perRoom = entry.value("perRoom", 0);
                rule.minZone = entry.value("minZone", 0);
                rule.maxZone = entry.value("maxZone", -1);
                rule.countMin = entry.value("countMin", 1);
                rule.countMax = entry.value("countMax", rule.countMin);
                rule.spread = entry.value("spread", 1.f);
                rule.apart = entry.value("apart", 0.f);
                rule.cost = entry.value("cost", 0.f);
                if (!scene().prefabJson(rule.prefab))
                {
                    return errResult(request, "prefab_not_found");
                }
                spawns.push_back(std::move(rule));
            }
        }
        for (const char* key : {"spawnBudget", "spawnBudgetFar"})
        {
            if (params.contains(key) && !params[key].is_number())
            {
                return errResult(request, std::string("bad_") + key);
            }
        }
        std::vector<mh::DungeonLockEntry> locks = builder->locks();
        if (params.contains("locks"))
        {
            if (!params["locks"].is_array() || params["locks"].size() > 16)
            {
                return errResult(request, "bad_locks");
            }
            locks.clear();
            for (const auto& entry : params["locks"])
            {
                bool good = entry.is_object() && entry.contains("key") && entry["key"].is_string();
                for (const char* key : {"door", "point"})
                {
                    good = good && (!entry.contains(key) || entry[key].is_string());
                }
                if (!good)
                {
                    return errResult(request, "bad_locks");
                }
                mh::DungeonLockEntry lock;
                lock.key = entry["key"].get<std::string>();
                lock.door = entry.value("door", "");
                lock.point = entry.value("point", "Spawn Key");
                if ((!lock.key.empty() && !scene().prefabJson(lock.key)) || (!lock.door.empty() && !scene().prefabJson(lock.door)))
                {
                    return errResult(request, "prefab_not_found");
                }
                locks.push_back(std::move(lock));
            }
        }
        std::vector<mh::DungeonRoomEntry> rooms = builder->rooms();
        if (params.contains("rooms"))
        {
            if (!params["rooms"].is_array())
            {
                return errResult(request, "bad_rooms");
            }
            rooms.clear();
            for (const auto& entry : params["rooms"])
            {
                if (!entry.is_object() || !entry.contains("prefab") || !entry["prefab"].is_string() ||
                    (entry.contains("width") && !entry["width"].is_number_integer()) ||
                    (entry.contains("depth") && !entry["depth"].is_number_integer()) ||
                    (entry.contains("weight") && !entry["weight"].is_number()))
                {
                    return errResult(request, "bad_rooms");
                }
                mh::DungeonRoomEntry room;
                room.prefab = entry["prefab"].get<std::string>();
                room.width = entry.value("width", 1);
                room.depth = entry.value("depth", 1);
                room.weight = entry.value("weight", 1.f);
                if (!scene().prefabJson(room.prefab))
                {
                    return errResult(request, "prefab_not_found");
                }
                rooms.push_back(std::move(room));
            }
        }
        for (const char* key : {"startRoom", "endRoom", "doorCap", "doorway", "corridorDoor", "stairs", "floorPrefab", "wallPrefab"})
        {
            if (params.contains(key) && !params[key].get<std::string>().empty() &&
                !scene().prefabJson(params[key].get<std::string>()))
            {
                return errResult(request, "prefab_not_found");
            }
        }
        if (params.contains("model"))
        {
            const std::string model = params["model"].get<std::string>();
            builder->setModel(
                model == "tiles"    ? mh::DungeonModel::Tiles
                : model == "caves"  ? mh::DungeonModel::Caves
                : model == "pieces" ? mh::DungeonModel::Pieces
                : model == "learned" ? mh::DungeonModel::Learned
                : model == "free"   ? mh::DungeonModel::Free
                                    : mh::DungeonModel::Prefabs);
        }
        // Before the grid: on the floor of a 3D world it may be larger.
        if (params.contains("tiles3d"))
        {
            builder->setTiles3d(params["tiles3d"].get<bool>());
        }
        if (params.contains("floorPrefab"))
        {
            builder->setFloorPrefab(params["floorPrefab"].get<std::string>());
        }
        if (params.contains("wallPrefab"))
        {
            builder->setWallPrefab(params["wallPrefab"].get<std::string>());
        }
        if (params.contains("stamp"))
        {
            builder->setStamp(params["stamp"].get<bool>());
        }
        if (params.contains("instanced"))
        {
            builder->setInstanced(params["instanced"].get<bool>());
        }
        if (params.contains("shareWalls"))
        {
            builder->setShareWalls(params["shareWalls"].get<bool>());
        }
        if (params.contains("wallPrefix"))
        {
            builder->setWallPrefix(params["wallPrefix"].get<std::string>());
        }
        if (params.contains("floors"))
        {
            builder->setFloors(params["floors"].get<int>());
        }
        if (params.contains("floorHeight"))
        {
            builder->setFloorHeight(params["floorHeight"].get<float>());
        }
        if (params.contains("stairs"))
        {
            builder->setStairs(params["stairs"].get<std::string>());
        }
        if (params.contains("sample"))
        {
            builder->setSampleName(params["sample"].get<std::string>());
        }
        if (params.contains("walkable"))
        {
            builder->setWalkableTiles(params["walkable"].get<std::vector<int>>());
        }
        if (params.contains("pieceGrid"))
        {
            builder->setPieceGrid(params["pieceGrid"][0].get<int>(), params["pieceGrid"][1].get<int>());
        }
        if (params.contains("edgePrefix"))
        {
            builder->setEdgePrefix(params["edgePrefix"].get<std::string>());
        }
        if (params.contains("borderEdge"))
        {
            builder->setBorderEdge(params["borderEdge"].get<std::string>());
        }
        if (params.contains("emptyWeight"))
        {
            builder->setEmptyWeight(params["emptyWeight"].get<float>());
        }
        if (params.contains("caveFill"))
        {
            builder->setCaveFill(params["caveFill"].get<float>());
        }
        if (params.contains("caveSmooth"))
        {
            builder->setCaveSmooth(params["caveSmooth"].get<int>());
        }
        if (params.contains("grid"))
        {
            builder->setGridSize(params["grid"][0].get<int>(), params["grid"][1].get<int>());
        }
        if (params.contains("roomSize"))
        {
            builder->setRoomSize(params["roomSize"][0].get<int>(), params["roomSize"][1].get<int>());
        }
        if (params.contains("corridorWidth"))
        {
            builder->setCorridorWidth(params["corridorWidth"].get<int>());
        }
        if (params.contains("loops"))
        {
            builder->setLoops(params["loops"].get<float>());
        }
        if (params.contains("floorTile"))
        {
            builder->setFloorTile(params["floorTile"].get<int>());
        }
        if (params.contains("wallTile"))
        {
            builder->setWallTile(params["wallTile"].get<int>());
        }
        if (params.contains("wallColliders"))
        {
            builder->setWallColliders(params["wallColliders"].get<bool>());
        }
        if (params.contains("wallThickness"))
        {
            builder->setWallThickness(params["wallThickness"].get<float>());
        }
        if (params.contains("seed"))
        {
            builder->setSeed(params["seed"].get<std::uint32_t>());
        }
        if (params.contains("randomSeed"))
        {
            builder->setRandomSeed(params["randomSeed"].get<bool>());
        }
        if (params.contains("cellSize"))
        {
            builder->setCellSize(params["cellSize"].get<float>());
        }
        if (params.contains("roomCount"))
        {
            builder->setRoomCount(params["roomCount"].get<int>());
        }
        if (params.contains("attempts"))
        {
            builder->setAttempts(params["attempts"].get<int>());
        }
        if (params.contains("generateOnStart"))
        {
            builder->setGenerateOnStart(params["generateOnStart"].get<bool>());
        }
        if (params.contains("rooms"))
        {
            builder->setRooms(std::move(rooms));
        }
        if (params.contains("spawns"))
        {
            builder->setSpawns(std::move(spawns));
        }
        if (params.contains("spawnEvery"))
        {
            builder->setSpawnEvery(params["spawnEvery"].get<int>());
        }
        if (params.contains("spawnBudget") || params.contains("spawnBudgetFar"))
        {
            builder->setSpawnBudget(
                params.value("spawnBudget", builder->spawnBudget()), params.value("spawnBudgetFar", builder->spawnBudgetFar()));
        }
        if (params.contains("locks"))
        {
            builder->setLocks(std::move(locks));
        }
        if (params.contains("startRoom"))
        {
            builder->setStartRoom(params["startRoom"].get<std::string>());
        }
        if (params.contains("endRoom"))
        {
            builder->setEndRoom(params["endRoom"].get<std::string>());
        }
        if (params.contains("doorCap"))
        {
            builder->setDoorCap(params["doorCap"].get<std::string>());
        }
        if (params.contains("doorway"))
        {
            builder->setDoorway(params["doorway"].get<std::string>());
        }
        if (params.contains("corridorDoor"))
        {
            builder->setCorridorDoor(params["corridorDoor"].get<std::string>());
        }
        if (params.contains("wallAuto"))
        {
            builder->setWallAuto(params["wallAuto"].get<bool>());
        }
        if (params.contains("doorTile"))
        {
            builder->setDoorTile(params["doorTile"].get<int>());
        }
        if (params.contains("doorPrefix"))
        {
            builder->setDoorPrefix(params["doorPrefix"].get<std::string>());
        }
        bool generated = false;
        std::string generateError;
        if (params.value("clear", false))
        {
            builder->clear(scene());
        }
        if (params.value("generate", false))
        {
            generated = builder->generate(scene());
            generateError = builder->error();
            if (m_selected && !scene().isLive(m_selected, m_selected->generation()))
            {
                m_selected = node;
            }
        }
        nlohmann::json roomList = nlohmann::json::array();
        for (const mh::DungeonRoomEntry& room : builder->rooms())
        {
            roomList.push_back({{"prefab", room.prefab}, {"width", room.width}, {"depth", room.depth}, {"weight", room.weight}});
        }
        const mh::DungeonPlan& plan = builder->plan();
        nlohmann::json planRooms = nlohmann::json::array();
        for (std::size_t i = 0; i < plan.rooms.size(); ++i)
        {
            const mh::DungeonRoom& room = plan.rooms[i];
            const mh::Node* made = builder->roomNode(static_cast<int>(i));
            const bool known = room.shape >= 0 && room.shape < static_cast<int>(builder->rooms().size());
            planRooms.push_back(
                {{"index", static_cast<int>(i)},
                 {"prefab", known ? builder->rooms()[static_cast<std::size_t>(room.shape)].prefab : std::string()},
                 {"node", made ? made->name() : std::string()},
                 {"cell", {room.x, room.z}},
                 {"cells", {room.width, room.depth}},
                 {"turns", room.turns},
                 {"role", room.role == mh::DungeonRole::Start ? "start" : (room.role == mh::DungeonRole::End ? "end" : "room")},
                 {"steps", room.steps},
                 {"zone", room.zone},
                 {"links", room.links}});
        }
        nlohmann::json lockList = nlohmann::json::array();
        for (const mh::DungeonLockEntry& lock : builder->locks())
        {
            lockList.push_back({{"key", lock.key}, {"door", lock.door}, {"point", lock.point}});
        }
        nlohmann::json lockedWays = nlohmann::json::array();
        for (const mh::DungeonLock& lock : plan.locks)
        {
            lockedWays.push_back({{"rooms", {lock.a, lock.b}}, {"key", lock.key}});
        }
        static const char* const kWhere[] = {"any", "start", "end", "between", "notStart"};
        nlohmann::json spawnList = nlohmann::json::array();
        for (std::size_t i = 0; i < builder->spawns().size(); ++i)
        {
            const mh::DungeonSpawnRule& rule = builder->spawns()[i];
            int placed = 0;
            for (const mh::DungeonSpawn& spawn : builder->spawned())
            {
                placed += spawn.rule == static_cast<int>(i) ? spawn.count : 0;
            }
            spawnList.push_back(
                {{"prefab", rule.prefab},
                 {"point", rule.point},
                 {"where", kWhere[static_cast<int>(rule.where)]},
                 {"minSteps", rule.minSteps},
                 {"maxSteps", rule.maxSteps},
                 {"chance", rule.chance},
                 {"chanceFar", rule.chanceFar},
                 {"weight", rule.weight},
                 {"max", rule.maxCount},
                 {"perRoom", rule.perRoom},
                 {"minZone", rule.minZone},
                 {"maxZone", rule.maxZone},
                 {"countMin", rule.countMin},
                 {"countMax", rule.countMax},
                 {"spread", rule.spread},
                 {"apart", rule.apart},
                 {"cost", rule.cost},
                 {"placed", placed}});
        }
        nlohmann::json result = {
            {"name", node->name()},
            {"spawns", std::move(spawnList)},
            {"spawnEvery", builder->spawnEvery()},
            {"spawnBudget", builder->spawnBudget()},
            {"spawnBudgetFar", builder->spawnBudgetFar()},
            {"locks", std::move(lockList)},
            {"spawnPoints", static_cast<int>(builder->points().size())},
            {"seed", builder->seed()},
            {"randomSeed", builder->randomSeed()},
            {"cellSize", builder->cellSize()},
            {"roomCount", builder->roomCount()},
            {"attempts", builder->attempts()},
            {"generateOnStart", builder->generateOnStart()},
            {"model",
             builder->model() == mh::DungeonModel::Caves    ? "caves"
             : builder->model() == mh::DungeonModel::Tiles  ? "tiles"
             : builder->model() == mh::DungeonModel::Pieces ? "pieces"
             : builder->model() == mh::DungeonModel::Learned ? "learned"
             : builder->model() == mh::DungeonModel::Free    ? "free"
                                                            : "prefabs"},
            {"sample", builder->sampleName()},
            {"walkable", builder->walkableTiles()},
            {"pieceGrid", {builder->pieceWidth(), builder->pieceHeight()}},
            {"edgePrefix", builder->edgePrefix()},
            {"borderEdge", builder->borderEdge()},
            {"emptyWeight", builder->emptyWeight()},
            {"caveFill", builder->caveFill()},
            {"caveSmooth", builder->caveSmooth()},
            {"grid", {builder->gridWidth(), builder->gridHeight()}},
            {"roomSize", {builder->roomMin(), builder->roomMax()}},
            {"corridorWidth", builder->corridorWidth()},
            {"loops", builder->loops()},
            {"floorTile", builder->floorTile()},
            {"wallTile", builder->wallTile()},
            {"wallColliders", builder->wallColliders()},
            {"wallThickness", builder->wallThickness()},
            {"tilemap", builder->tilemap() && builder->tilemap()->node() ? builder->tilemap()->node()->name() : std::string()},
            {"rooms", std::move(roomList)},
            {"startRoom", builder->startRoom()},
            {"endRoom", builder->endRoom()},
            {"doorCap", builder->doorCap()},
            {"doorway", builder->doorway()},
            {"floors", builder->floors()},
            {"floorHeight", builder->floorHeight()},
            {"stairs", builder->stairs()},
            {"shareWalls", builder->shareWalls()},
            {"wallPrefix", builder->wallPrefix()},
            {"instanced", builder->instanced()},
            {"stamp", builder->stamp()},
            {"instancedCount", builder->instancedCount()},
            {"tiles3d", builder->tiles3d()},
            {"floorPrefab", builder->floorPrefab()},
            {"wallPrefab", builder->wallPrefab()},
            {"doorKinds", builder->doorKinds()},
            {"wallAuto", builder->wallAuto()},
            {"doorTile", builder->doorTile()},
            {"corridorDoor", builder->corridorDoor()},
            {"corridorDoors", static_cast<int>(builder->tiles().doors.size())},
            {"doorPrefix", builder->doorPrefix()},
            {"plan",
             {{"seed", plan.seed},
              {"complete", plan.complete},
              {"rooms", std::move(planRooms)},
              {"locks", std::move(lockedWays)},
              {"keyRooms", plan.keyRooms},
              {"doorsShared", static_cast<int>(plan.doorways.size())},
              {"doorsClosed", static_cast<int>(plan.caps.size())}}}};
        if (params.value("generate", false))
        {
            result["generated"] = generated;
            if (!generateError.empty())
            {
                result["error"] = generateError;
            }
        }
        return okResult(request, std::move(result));
    }

    if (type == "set_camera_screen")
    {
        std::string nodeResolveError;
        mh::Node* node = resolveNode(scene(), params.value("name", ""), &nodeResolveError);
        if (!node)
        {
            return errResult(request, nodeResolveError.empty() ? "node_not_found" : nodeResolveError);
        }
        mh::CameraScreen* screen = nullptr;
        const mh::GameObject* gameObject = nullptr;
        for (const auto& object : node->objects())
        {
            screen = screen ? screen : (object ? object->asCameraScreen() : nullptr);
            gameObject = gameObject ? gameObject : (object ? object->asGameObject() : nullptr);
        }
        if (!screen)
        {
            return errResult(request, "no_camera_screen_on_node");
        }
        // Refusals first, so a call that is refused changes nothing.
        if (params.contains("camera") && !params["camera"].is_string())
        {
            return errResult(request, "bad_camera");
        }
        const auto whole = [&](const char* key, int low, int high) {
            return !params.contains(key) ||
                   (params[key].is_number_integer() && params[key].get<int>() >= low && params[key].get<int>() <= high);
        };
        if (!whole("width", 16, 4096))
        {
            return errResult(request, "bad_width");
        }
        if (!whole("height", 16, 4096))
        {
            return errResult(request, "bad_height");
        }
        if (!whole("every", 1, 600))
        {
            return errResult(request, "bad_every");
        }
        if (!whole("materialSlot", -1, 1024))
        {
            return errResult(request, "bad_material_slot");
        }
        if (params.contains("whenVisible") && !params["whenVisible"].is_boolean())
        {
            return errResult(request, "bad_whenVisible");
        }
        if (params.contains("camera"))
        {
            screen->setCamera(params["camera"].get<std::string>());
        }
        if (params.contains("width") || params.contains("height"))
        {
            screen->setSize(params.value("width", screen->width()), params.value("height", screen->height()));
        }
        if (params.contains("every"))
        {
            screen->setEvery(params["every"].get<int>());
        }
        if (params.contains("whenVisible"))
        {
            screen->setWhenVisible(params["whenVisible"].get<bool>());
        }
        if (params.contains("materialSlot"))
        {
            screen->setMaterialSlot(params["materialSlot"].get<int>());
        }
        // Whether the game will find the camera, asked the way the game asks.
        const bool cameraFound = scene().cameraNamed(screen->camera()) != nullptr;
        return okResult(
            request,
            {{"name", node->name()},
             {"camera", screen->camera()},
             {"width", screen->width()},
             {"height", screen->height()},
             {"every", screen->every()},
             {"whenVisible", screen->whenVisible()},
             {"materialSlot", screen->materialSlot()},
             {"materials", gameObject ? static_cast<int>(gameObject->materials().size()) : 0},
             {"hasMesh", gameObject != nullptr && gameObject->mesh() != nullptr},
             {"cameraFound", cameraFound}});
    }

    if (type == "set_video_player")
    {
        std::string nodeResolveError;
        mh::Node* node = resolveNode(scene(), params.value("name", ""), &nodeResolveError);
        if (!node)
        {
            return errResult(request, nodeResolveError.empty() ? "node_not_found" : nodeResolveError);
        }
        mh::VideoPlayer* player = nullptr;
        const mh::GameObject* gameObject = nullptr;
        for (const auto& object : node->objects())
        {
            player = player ? player : (object ? object->asVideoPlayer() : nullptr);
            gameObject = gameObject ? gameObject : (object ? object->asGameObject() : nullptr);
        }
        if (!player)
        {
            return errResult(request, "no_video_player_on_node");
        }
        // Refusals first, so a call that is refused changes nothing.
        if (params.contains("clip") && !params["clip"].is_string())
        {
            return errResult(request, "bad_clip");
        }
        for (const char* key : {"loop", "playOnLoad", "muted"})
        {
            if (params.contains(key) && !params[key].is_boolean())
            {
                return errResult(request, std::string("bad_") + key);
            }
        }
        if (params.contains("volume") &&
            (!params["volume"].is_number() || params["volume"].get<float>() < 0.f || params["volume"].get<float>() > 1.f))
        {
            return errResult(request, "bad_volume");
        }
        std::string busName;
        if (params.contains("bus"))
        {
            busName = params["bus"].is_string() ? params["bus"].get<std::string>() : std::string();
            if (busName != "music" && busName != "sfx")
            {
                return errResult(request, "bad_bus");
            }
        }
        if (params.contains("materialSlot") &&
            (!params["materialSlot"].is_number_integer() || params["materialSlot"].get<int>() < -1))
        {
            return errResult(request, "bad_material_slot");
        }
        if (params.contains("clip"))
        {
            player->setClip(params["clip"].get<std::string>());
        }
        if (params.contains("loop"))
        {
            player->setLoop(params["loop"].get<bool>());
        }
        if (params.contains("playOnLoad"))
        {
            player->setPlayOnLoad(params["playOnLoad"].get<bool>());
        }
        if (params.contains("muted"))
        {
            player->setMuted(params["muted"].get<bool>());
        }
        if (params.contains("volume"))
        {
            player->setVolume(params["volume"].get<float>());
        }
        if (!busName.empty())
        {
            player->setBus(busName == "music" ? mh::audio::Bus::Music : mh::audio::Bus::Sfx);
        }
        if (params.contains("materialSlot"))
        {
            player->setMaterialSlot(params["materialSlot"].get<int>());
        }
        // The clip is read now, so the reply says whether the game will be able to.
        mh::VideoStream probe;
        const bool readable = !player->clip().empty() && probe.open(player->clip());
        nlohmann::json result = {
            {"name", node->name()},
            {"clip", player->clip()},
            {"loop", player->loop()},
            {"playOnLoad", player->playOnLoad()},
            {"muted", player->muted()},
            {"volume", player->volume()},
            {"bus", player->bus() == mh::audio::Bus::Music ? "music" : "sfx"},
            {"materialSlot", player->materialSlot()},
            {"materials", gameObject ? static_cast<int>(gameObject->materials().size()) : 0},
            {"readable", readable},
        };
        if (readable)
        {
            result["width"] = probe.width();
            result["height"] = probe.height();
            result["frameRate"] = probe.frameRate();
            result["duration"] = probe.duration();
            result["hasAudio"] = probe.hasAudio();
        }
        return okResult(request, std::move(result));
    }

    if (type == "import_effekseer")
    {
        if (m_prefabEdit)
        {
            return errResult(request, "prefab_edit_active");
        }
        const std::filesystem::path projectDir = scene().sourcePath().parent_path();
        std::string pathError;
        const std::filesystem::path source = resolveImportSource(params.value("path", ""), projectDir, pathError);
        if (!pathError.empty())
        {
            return errResult(request, pathError);
        }
        float scale = 1.f;
        if (params.contains("scale"))
        {
            if (!params["scale"].is_number() || !(params["scale"].get<float>() > 1.0e-6f) ||
                params["scale"].get<float>() > 1000.f)
            {
                return errResult(request, "scale_invalid");
            }
            scale = params["scale"].get<float>();
        }
        nlohmann::json imported;
        std::string error;
        if (!importEffekseerFromPath(source, imported, error, scale))
        {
            return errResult(request, error.empty() ? "import_failed" : error);
        }
        return okResult(request, std::move(imported));
    }

    if (type == "import_video")
    {
        if (m_prefabEdit)
        {
            return errResult(request, "prefab_edit_active");
        }
        const std::filesystem::path projectDir = scene().sourcePath().parent_path();
        std::string pathError;
        const std::filesystem::path source = resolveImportSource(params.value("path", ""), projectDir, pathError);
        if (!pathError.empty())
        {
            return errResult(request, pathError);
        }
        VideoConvertOptions options;
        for (const char* key : {"frameRate", "maxWidth", "quality"})
        {
            if (params.contains(key) && !params[key].is_number_integer())
            {
                return errResult(request, std::string("bad_") + key);
            }
        }
        options.frameRate = params.value("frameRate", options.frameRate);
        options.maxWidth = params.value("maxWidth", options.maxWidth);
        options.quality = params.value("quality", options.quality);
        if (options.quality < 2 || options.quality > 31)
        {
            return errResult(request, "bad_quality");
        }
        if (options.maxWidth < 16 || options.maxWidth > 4094)
        {
            return errResult(request, "bad_maxWidth");
        }
        nlohmann::json imported;
        std::string error;
        if (!importVideoFromPath(source, imported, error, options))
        {
            return errResult(request, error.empty() ? "import_failed" : error);
        }
        return okResult(request, std::move(imported));
    }

    if (type == "set_sound")
    {
        std::string nodeResolveError;
        mh::Node* node = resolveNode(scene(), params.value("name", ""), &nodeResolveError);
        if (!node)
        {
            return errResult(request, nodeResolveError.empty() ? "node_not_found" : nodeResolveError);
        }
        mh::Sound* sound = firstSound(*node);
        if (!sound)
        {
            return errResult(request, "no_sound_on_node");
        }
        if (params.contains("clip") || params.contains("clipId"))
        {
            const std::string clip =
                params.contains("clip") ? params.value("clip", "") : params.value("clipId", "");
            sound->setClip(clip);
        }
        if (params.contains("clips"))
        {
            if (!params["clips"].is_array())
            {
                return errResult(request, "bad_clips");
            }
            std::vector<std::string> clips;
            for (const nlohmann::json& item : params["clips"])
            {
                if (!item.is_string())
                {
                    return errResult(request, "bad_clips");
                }
                clips.push_back(item.get<std::string>());
            }
            sound->setClips(std::move(clips));
        }
        if (params.contains("volume") && params["volume"].is_number())
        {
            sound->setVolume(params["volume"].get<float>());
        }
        if (params.contains("pitch") && params["pitch"].is_number())
        {
            sound->setPitch(params["pitch"].get<float>());
        }
        if (params.contains("loop") && params["loop"].is_boolean())
        {
            sound->setLoop(params["loop"].get<bool>());
        }
        if (params.contains("spatial") && params["spatial"].is_boolean())
        {
            sound->setSpatial(params["spatial"].get<bool>());
        }
        if (params.contains("mute") && params["mute"].is_boolean())
        {
            sound->setMute(params["mute"].get<bool>());
        }
        if (params.contains("playing") && params["playing"].is_boolean())
        {
            sound->setPlaying(params["playing"].get<bool>());
        }
        if (params.contains("playOnLoad") && params["playOnLoad"].is_boolean())
        {
            sound->setPlayOnLoad(params["playOnLoad"].get<bool>());
        }
        if (params.contains("refDistance") && params["refDistance"].is_number())
        {
            sound->setRefDistance(params["refDistance"].get<float>());
        }
        if (params.contains("maxDistance") && params["maxDistance"].is_number())
        {
            sound->setMaxDistance(params["maxDistance"].get<float>());
        }
        if (params.contains("bus") && params["bus"].is_string())
        {
            const std::string bus = params.value("bus", "");
            if (bus == "sfx" || bus == "Sfx" || bus == "SFX")
            {
                sound->setBus(mh::audio::Bus::Sfx);
            }
            else if (bus == "music" || bus == "Music")
            {
                sound->setBus(mh::audio::Bus::Music);
            }
            else if (bus == "master" || bus == "Master")
            {
                sound->setBus(mh::audio::Bus::Master);
            }
            else if (!bus.empty())
            {
                return errResult(request, "bad_bus");
            }
        }
        nlohmann::json clips = nlohmann::json::array();
        for (const std::string& clip : sound->clips())
        {
            clips.push_back(clip);
        }
        return okResult(
            request,
            {
                {"name", node->name()},
                {"clip", sound->clip()},
                {"clips", std::move(clips)},
                {"volume", sound->volume()},
                {"loop", sound->loop()},
                {"spatial", sound->spatial()},
                {"playing", sound->playing()},
            });
    }

    if (type == "set_collider")
    {
        std::string nodeResolveError;
        mh::Node* node = resolveNode(scene(), params.value("name", ""), &nodeResolveError);
        if (!node)
        {
            return errResult(request, nodeResolveError.empty() ? "node_not_found" : nodeResolveError);
        }
        mh::Collider* collider = firstCollider(*node);
        if (!collider)
        {
            return errResult(request, "no_collider_on_node");
        }
        if (collider->shape() == mh::ColliderShape::HeightField)
        {
            return errResult(request, "heightfield_owned_by_terrain");
        }
        if (params.contains("shape") && params["shape"].is_string())
        {
            const std::string shape = params.value("shape", "");
            if (shape == "box" || shape == "Box")
            {
                collider->setShape(mh::ColliderShape::Box);
            }
            else if (shape == "sphere" || shape == "Sphere")
            {
                collider->setShape(mh::ColliderShape::Sphere);
            }
            else if (shape == "capsule" || shape == "Capsule")
            {
                collider->setShape(mh::ColliderShape::Capsule);
            }
            else if (shape == "mesh" || shape == "Mesh")
            {
                collider->setShape(mh::ColliderShape::Mesh);
            }
            else if (shape == "heightfield" || shape == "HeightField")
            {
                return errResult(request, "heightfield_owned_by_terrain");
            }
            else if (!shape.empty())
            {
                return errResult(request, "bad_shape");
            }
        }
        if (params.contains("meshCoarse"))
        {
            if (!params["meshCoarse"].is_boolean())
            {
                return errResult(request, "bad_mesh_coarse");
            }
            collider->setCollisionMeshCoarse(params["meshCoarse"].get<bool>());
            // The mesh it has is taken again, in the form asked for.
            const std::string meshId = collider->collisionMeshId();
            if (!meshId.empty() && !(params.contains("mesh") && params["mesh"].is_string()))
            {
                collider->setCollisionMesh(meshId, scene().colliderMesh(meshId, collider->collisionMeshCoarse()));
            }
        }
        if (params.contains("mesh") && params["mesh"].is_string())
        {
            const std::string meshId = params["mesh"].get<std::string>();
            if (!meshId.empty() && !ensureMeshInScene(meshId))
            {
                return errResult(request, "unknown_mesh");
            }
            collider->setCollisionMesh(meshId, scene().colliderMesh(meshId, collider->collisionMeshCoarse()));
        }
        if (params.contains("mass"))
        {
            if (params["mass"].is_null())
            {
                collider->clearMassOverride();
            }
            else if (params["mass"].is_number())
            {
                const float mass = params["mass"].get<float>();
                if (mass > 0.f)
                {
                    collider->setMassOverride(mass);
                }
                else
                {
                    collider->clearMassOverride();
                }
            }
            else
            {
                return errResult(request, "bad_mass");
            }
        }
        if (params.contains("ccd") && params["ccd"].is_boolean())
        {
            collider->setCcd(params["ccd"].get<bool>());
        }
        if (params.contains("contactReports") && params["contactReports"].is_boolean())
        {
            collider->setContactReports(params["contactReports"].get<bool>());
        }
        const char* lockKeys[] = {"lockRotationX", "lockRotationY", "lockRotationZ"};
        for (int axis = 0; axis < 3; ++axis)
        {
            if (!params.contains(lockKeys[axis]))
            {
                continue;
            }
            if (!params[lockKeys[axis]].is_boolean())
            {
                return errResult(request, "bad_lock_rotation");
            }
            collider->setLockRotation(axis, params[lockKeys[axis]].get<bool>());
        }
        if (params.contains("halfExtents") || params.contains("size"))
        {
            const nlohmann::json& sizeJson =
                params.contains("halfExtents") ? params["halfExtents"] : params["size"];
            mh::vector3 halfExtents{};
            if (!parseVec3(sizeJson, halfExtents))
            {
                return errResult(request, "bad_half_extents");
            }
            collider->setHalfExtents(halfExtents);
        }
        if (params.contains("radius") && params["radius"].is_number())
        {
            collider->setRadius(params["radius"].get<float>());
        }
        if (params.contains("height") && params["height"].is_number())
        {
            collider->setHeight(params["height"].get<float>());
        }
        if (params.contains("trigger") && params["trigger"].is_boolean())
        {
            collider->setTrigger(params["trigger"].get<bool>());
        }
        if (params.contains("motionType") && params["motionType"].is_string())
        {
            const std::string motion = params.value("motionType", "");
            if (motion == "static" || motion == "Static")
            {
                collider->setMotionType(mh::MotionType::Static);
            }
            else if (motion == "kinematic" || motion == "Kinematic")
            {
                collider->setMotionType(mh::MotionType::Kinematic);
            }
            else if (motion == "dynamic" || motion == "Dynamic")
            {
                collider->setMotionType(mh::MotionType::Dynamic);
            }
            else if (!motion.empty())
            {
                return errResult(request, "bad_motion_type");
            }
        }
        if (params.contains("friction") && params["friction"].is_number())
        {
            collider->setFriction(params["friction"].get<float>());
        }
        if (params.contains("restitution") && params["restitution"].is_number())
        {
            collider->setRestitution(params["restitution"].get<float>());
        }
        if (params.contains("planar") && params["planar"].is_boolean())
        {
            collider->setPlanar(params["planar"].get<bool>());
        }
        if (params.contains("oneWay") && params["oneWay"].is_boolean())
        {
            collider->setOneWay(params["oneWay"].get<bool>());
        }
        if (params.contains("layer"))
        {
            std::uint32_t layer = collider->layer();
            if (!parseLayerMask(params["layer"], layer))
            {
                return errResult(request, "bad_layer");
            }
            collider->setLayer(layer);
        }
        if (params.contains("center"))
        {
            mh::vector3 center{};
            if (!parseVec3(params["center"], center))
            {
                return errResult(request, "bad_center");
            }
            collider->setCenter(center);
        }
        if (params.contains("rotation") || params.contains("euler"))
        {
            const nlohmann::json& eulerJson =
                params.contains("rotation") ? params["rotation"] : params["euler"];
            mh::vector3 euler{};
            if (!parseVec3(eulerJson, euler))
            {
                return errResult(request, "bad_rotation");
            }
            collider->setEulerDegrees(euler);
        }
        const char* shapeName = "box";
        switch (collider->shape())
        {
        case mh::ColliderShape::Sphere:
            shapeName = "sphere";
            break;
        case mh::ColliderShape::Capsule:
            shapeName = "capsule";
            break;
        case mh::ColliderShape::HeightField:
            shapeName = "heightfield";
            break;
        case mh::ColliderShape::Mesh:
            shapeName = "mesh";
            break;
        case mh::ColliderShape::Box:
        default:
            shapeName = "box";
            break;
        }
        nlohmann::json mass = nullptr;
        if (collider->hasMassOverride())
        {
            mass = collider->massOverride();
        }
        return okResult(
            request,
            {
                {"name", node->name()},
                {"shape", shapeName},
                {"halfExtents", vec3Json(collider->halfExtents())},
                {"radius", collider->radius()},
                {"height", collider->height()},
                {"trigger", collider->isTrigger()},
                {"center", vec3Json(collider->center())},
                {"rotation", vec3Json(collider->eulerDegrees())},
                {"mesh", collider->collisionMeshId()},
                {"meshCoarse", collider->collisionMeshCoarse()},
                {"mass", mass},
                {"ccd", collider->ccd()},
                {"contactReports", collider->contactReports()},
                {"lockRotationX", collider->lockRotation(0)},
                {"lockRotationY", collider->lockRotation(1)},
                {"lockRotationZ", collider->lockRotation(2)},
                {"planar", collider->planar()},
                {"oneWay", collider->oneWay()},
                {"layer", layerMaskName(collider->layer())},
                {"layerMask", collider->layer()},
            });
    }

    if (type == "list_assets")
    {
        const std::string filterType = params.value("type", "");
        nlohmann::json assets = nlohmann::json::array();
        if (filterType == "clip")
        {
            if (!scene().sourcePath().empty())
            {
                const auto audioDir = scene().sourcePath().parent_path() / "audio";
                std::error_code ec;
                if (std::filesystem::exists(audioDir, ec))
                {
                    for (const auto& entry : std::filesystem::directory_iterator(audioDir, ec))
                    {
                        if (!entry.is_regular_file(ec))
                        {
                            continue;
                        }
                        std::string ext = entry.path().extension().string();
                        for (char& c : ext)
                        {
                            c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
                        }
                        if (ext != ".wav" && ext != ".ogg")
                        {
                            continue;
                        }
                        const std::string rel =
                            std::string("audio/") + entry.path().filename().generic_string();
                        assets.push_back(
                            {{"id", rel}, {"type", "clip"}, {"file", rel}, {"name", entry.path().stem().string()}});
                    }
                }
            }
        }
        else
        {
            for (const LibraryAsset& asset : m_library.assets())
            {
                if (!filterType.empty() && asset.type != filterType)
                {
                    continue;
                }
                assets.push_back(
                    {{"id", asset.id},
                     {"type", asset.type},
                     {"file", asset.file},
                     {"name", asset.name.empty() ? asset.id : asset.name}});
            }
        }
        return okResult(request, {{"assets", std::move(assets)}});
    }

    if (type == "list_prefabs" || type == "list_meshes" || type == "list_materials" || type == "list_clips")
    {
        std::string filterType;
        if (type == "list_prefabs")
        {
            filterType = "prefab";
        }
        else if (type == "list_meshes")
        {
            filterType = "mesh";
        }
        else if (type == "list_materials")
        {
            filterType = "material";
        }
        else
        {
            filterType = "clip";
        }
        nlohmann::json assets = nlohmann::json::array();
        if (filterType == "clip")
        {
            if (!scene().sourcePath().empty())
            {
                const auto audioDir = scene().sourcePath().parent_path() / "audio";
                std::error_code ec;
                if (std::filesystem::exists(audioDir, ec))
                {
                    for (const auto& entry : std::filesystem::directory_iterator(audioDir, ec))
                    {
                        if (!entry.is_regular_file(ec))
                        {
                            continue;
                        }
                        std::string ext = entry.path().extension().string();
                        for (char& c : ext)
                        {
                            c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
                        }
                        if (ext != ".wav" && ext != ".ogg")
                        {
                            continue;
                        }
                        const std::string rel =
                            std::string("audio/") + entry.path().filename().generic_string();
                        assets.push_back(
                            {{ "id", rel},
                             {"type", "clip"},
                             {"file", rel},
                             {"name", entry.path().stem().string()}});
                    }
                }
            }
        }
        else
        {
            for (const LibraryAsset& asset : m_library.assets())
            {
                if (asset.type != filterType)
                {
                    continue;
                }
                assets.push_back(
                    {{ "id", asset.id},
                     {"type", asset.type},
                     {"file", asset.file},
                     {"name", asset.name.empty() ? asset.id : asset.name}});
            }
        }
        return okResult(request, {{"assets", std::move(assets)}});
    }

    if (type == "instantiate_prefab")
    {
        const std::string prefabId = params.value("prefabId", params.value("id", ""));
        if (prefabId.empty())
        {
            return errResult(request, "prefabId_required");
        }
        const LibraryAsset* asset = m_library.findOfType(prefabId, "prefab");
        if (!asset)
        {
            // findOfType is non-const; fall back to find + type check
            LibraryAsset* found = m_library.find(prefabId);
            if (!found || found->type != "prefab")
            {
                return errResult(request, "prefab_not_found");
            }
            asset = found;
        }
        mh::Node* parent = nullptr;
        const std::string parentName = params.value("parent", "");
        if (!parentName.empty())
        {
            std::string parentResolveError;
            parent = resolveNode(scene(), parentName, &parentResolveError);
            if (!parent)
            {
                return errResult(
                    request,
                    parentResolveError == "ambiguous_name" ? "ambiguous_name" : "parent_not_found");
            }
        }
        mh::vector3 position{};
        const mh::vector3* positionPtr = nullptr;
        if (params.contains("position"))
        {
            if (!parseVec3(params["position"], position))
            {
                return errResult(request, "bad_position");
            }
            positionPtr = &position;
        }
        // linked: the instance stays linked to the prefab. World prefabs only.
        if (params.contains("linked") && !params["linked"].is_boolean())
        {
            return errResult(request, "bad_linked");
        }
        const bool linked = params.value("linked", false);
        if (linked)
        {
            const auto kind = peekLibraryPrefabIsUi(*asset);
            if (kind.has_value() && *kind)
            {
                return errResult(request, "prefab_is_ui");
            }
        }
        mh::Node* selectedBefore = m_selected;
        if (!instantiateLibraryPrefab(*asset, parent, positionPtr, -1))
        {
            const auto kind = peekLibraryPrefabIsUi(*asset);
            if (kind.has_value() && *kind && !m_uiDocumentOpen)
            {
                return errResult(request, "ui_document_required");
            }
            return errResult(request, "instantiate_failed");
        }
        if (m_selected)
        {
            if (linked && m_selected != selectedBefore)
            {
                m_selected->setPrefabLink(prefabId);
            }
            return okResult(
                request,
                {{"name", m_selected->name()}, {"prefabId", prefabId}, {"linked", m_selected->prefabLink() == prefabId}});
        }
        if (uiSelectionActive())
        {
            const mh::ui::DocumentWidget& w =
                m_uiDocument.widgets[static_cast<std::size_t>(m_selectedUiWidget)];
            return okResult(request, {{"widgetId", w.id}, {"prefabId", prefabId}, {"ui", true}});
        }
        return okResult(request, {{"prefabId", prefabId}});
    }

    if (type == "set_prefab_link")
    {
        std::string nodeResolveError;
        mh::Node* node = resolveNode(scene(), params.value("name", ""), &nodeResolveError);
        if (!node)
        {
            return errResult(request, nodeResolveError.empty() ? "node_not_found" : nodeResolveError);
        }
        if (node->parent() == nullptr)
        {
            return errResult(request, "node_not_found");
        }
        for (const char* key : {"unlink", "revert"})
        {
            if (params.contains(key) && !params[key].is_boolean())
            {
                return errResult(request, "bad_flag");
            }
        }
        const bool unlink = params.value("unlink", false);
        const bool revert = params.value("revert", false);
        const std::string prefabId = params.contains("prefabId") && params["prefabId"].is_string() ? params["prefabId"].get<std::string>() : std::string();
        if ((unlink ? 1 : 0) + (revert ? 1 : 0) + (prefabId.empty() ? 0 : 1) > 1)
        {
            return errResult(request, "one_action");
        }
        if (!prefabId.empty())
        {
            LibraryAsset* found = m_library.find(prefabId);
            if (!found || found->type != "prefab")
            {
                return errResult(request, "prefab_not_found");
            }
            const auto kind = peekLibraryPrefabIsUi(*found);
            if (kind.has_value() && *kind)
            {
                return errResult(request, "prefab_is_ui");
            }
            // The prefab open for editing cannot be an instance of itself.
            if (m_prefabEdit && m_prefabEditId == prefabId)
            {
                return errResult(request, "prefab_edit_active");
            }
            if (node->prefabPending())
            {
                // An instance that was never built (its prefab was not in the project) holds
                // nothing but its link and its changes: it is built from the prefab named,
                // with those changes, and takes the empty node's place.
                const std::string before = node->prefabLink();
                bool selectedInside = false;
                for (mh::Node* selected = m_selected; selected; selected = selected->parent())
                {
                    selectedInside = selectedInside || selected == node;
                }
                const bool naming = m_nameEditNode == node;
                node->setPrefabLink(prefabId);
                mh::Node* built = scene().fillPrefabInstance(node);
                if (!built || built->prefabPending())
                {
                    if (built)
                    {
                        built->setPrefabLink(before);
                    }
                    return errResult(request, "prefab_build_failed");
                }
                if (naming)
                {
                    m_nameEditNode = nullptr;
                }
                if (selectedInside)
                {
                    m_selected = built;
                }
                node = built;
            }
            else
            {
                node->setPrefabLink(prefabId);
            }
        }
        else if (unlink)
        {
            node->setPrefabLink("");
            node->setPrefabPending(false);
        }
        else if (revert)
        {
            if (node->prefabLink().empty())
            {
                return errResult(request, "not_linked");
            }
            bool selectedInside = false;
            for (mh::Node* selected = m_selected; selected; selected = selected->parent())
            {
                selectedInside = selectedInside || selected == node;
            }
            mh::Node* fresh = scene().revertPrefabInstance(node);
            if (!fresh)
            {
                return errResult(request, "prefab_not_found");
            }
            m_nameEditNode = nullptr;
            if (selectedInside)
            {
                m_selected = fresh;
            }
            node = fresh;
        }
        return okResult(
            request,
            {{"name", node->name()},
             {"path", nodePathOf(*node)},
             {"prefab", node->prefabLink()},
             {"linked", !node->prefabLink().empty()},
             {"overrides", scene().prefabOverrideCount(*node)}});
    }

    if (type == "save_as_prefab" || type == "save_prefab")
    {
        std::string nodeResolveError;
        const std::string name = params.value("name", "");
        const std::string widgetId = params.value("widgetId", "");
        mh::Node* node = nullptr;
        if (!name.empty())
        {
            node = resolveNode(scene(), name, &nodeResolveError);
            if (!node)
            {
                return errResult(request, nodeResolveError.empty() ? "node_not_found" : nodeResolveError);
            }
            clearUiSelection();
            m_selected = node;
        }
        // UI subtree prefab: explicit widgetId, or current UI selection when no world node named.
        if (!node && (uiSelectionActive() || !widgetId.empty()))
        {
            if (!m_uiDocumentOpen)
            {
                return errResult(request, "ui_document_required");
            }
            if (!widgetId.empty())
            {
                const int index = findUiWidgetIndexById(m_uiDocument, widgetId);
                if (index < 0)
                {
                    return errResult(request, "widget_not_found");
                }
                selectUiWidget(index);
            }
            if (!uiSelectionActive())
            {
                return errResult(request, "select_ui_widget_required");
            }
            const std::string overwriteId = params.value("prefabId", "");
            if (!overwriteId.empty())
            {
                std::string error;
                if (!overwriteSelectedPrefab(overwriteId, true, error))
                {
                    return errResult(request, error.empty() ? "save_prefab_failed" : error);
                }
                const LibraryAsset* saved = libraryAsset(overwriteId, "prefab");
                const mh::ui::DocumentWidget& w =
                    m_uiDocument.widgets[static_cast<std::size_t>(m_selectedUiWidget)];
                nlohmann::json result = {
                    {"prefabId", overwriteId}, {"widgetId", w.id}, {"ui", true}, {"overwritten", true}};
                if (saved)
                {
                    result["file"] = saved->file;
                }
                return okResult(request, std::move(result));
            }
            std::string prefabId;
            if (!saveSelectedUiPrefab(&prefabId) || prefabId.empty())
            {
                return errResult(request, "save_prefab_failed");
            }
            const LibraryAsset* saved = libraryAsset(prefabId, "prefab");
            const mh::ui::DocumentWidget& w =
                m_uiDocument.widgets[static_cast<std::size_t>(m_selectedUiWidget)];
            nlohmann::json result = {{ "prefabId", prefabId}, {"widgetId", w.id}, {"ui", true}};
            if (saved)
            {
                result["file"] = saved->file;
            }
            return okResult(request, std::move(result));
        }
        if (!m_selected || m_selected->parent() == nullptr)
        {
            return errResult(request, "select_node_required");
        }
        if (scene().sourcePath().empty())
        {
            return errResult(request, "no_scene_path");
        }
        const std::string overwriteId = params.value("prefabId", "");
        if (!overwriteId.empty())
        {
            std::string error;
            if (!overwriteSelectedPrefab(overwriteId, false, error))
            {
                return errResult(request, error.empty() ? "save_prefab_failed" : error);
            }
            const LibraryAsset* saved = libraryAsset(overwriteId, "prefab");
            if (!saved)
            {
                return errResult(request, "save_prefab_failed");
            }
            return okResult(
                request,
                {{"prefabId", saved->id},
                 {"file", saved->file},
                 {"name", m_selected->name()},
                 {"overwritten", true}});
        }
        std::string prefabId;
        if (!saveSelectedAsPrefab(&prefabId) || prefabId.empty())
        {
            return errResult(request, "save_prefab_failed");
        }
        const LibraryAsset* saved = libraryAsset(prefabId, "prefab");
        if (!saved)
        {
            return errResult(request, "save_prefab_failed");
        }
        return okResult(
            request,
            {{"prefabId", saved->id}, {"file", saved->file}, {"name", m_selected->name()}});
    }

    if (type == "ui_new" || type == "ui_new_document")
    {
        if (m_prefabEdit)
        {
            return errResult(request, "prefab_edit_active");
        }
        const bool forceDiscard =
            params.contains("force") && params["force"].is_boolean() && params["force"].get<bool>();
        if (m_uiDocumentDiskDirty && !forceDiscard)
        {
            return errResult(request, "ui_document_dirty");
        }
        newUiDocument();
        return okResult(
            request,
            {{"open", true}, {"name", m_uiDocument.name}, {"path", nullptr}});
    }

    if (type == "ui_open" || type == "ui_open_document")
    {
        if (m_prefabEdit)
        {
            return errResult(request, "prefab_edit_active");
        }
        const bool forceDiscard =
            params.contains("force") && params["force"].is_boolean() && params["force"].get<bool>();
        if (m_uiDocumentDiskDirty && !forceDiscard)
        {
            return errResult(request, "ui_document_dirty");
        }
        const std::string pathStr = params.value("path", "");
        if (pathStr.empty())
        {
            return errResult(request, "path_required");
        }
        std::filesystem::path path;
        std::string pathError;
        if (!resolveUnderContent(scene().sourcePath().parent_path(), pathStr, path, pathError))
        {
            return errResult(request, pathError);
        }
        mh::ui::Document loaded;
        std::string error;
        if (!mh::ui::loadDocument(path.string(), loaded, error))
        {
            return errResult(request, error.empty() ? "ui_open_failed" : error);
        }
        m_pendingUiOp = UiOp::None;
        m_pendingUiCreateType.clear();
        m_pendingUiDeleteIndex = -1;
        m_pendingUiReparentSource = -1;
        m_pendingUiReparentTarget = -1;
        m_selected = nullptr;
        m_nameEditNode = nullptr;
        teardownUiPreview();
        m_uiDocument = std::move(loaded);
        m_uiDocumentOpen = true;
        m_uiDocumentPath = path;
        clearUiSelection();
        m_selectedUiAtlas = -1;
        m_selectedUiSprite = -1;
        m_uiEditAtlasIndex = -1;
        m_uiEditSpriteIndex = -1;
        const std::string& docName = m_uiDocument.name;
        const std::size_t n =
            docName.size() < sizeof(m_uiDocNameEdit) - 1 ? docName.size() : sizeof(m_uiDocNameEdit) - 1;
        docName.copy(m_uiDocNameEdit, n);
        m_uiDocNameEdit[n] = '\0';
        markUiPreviewDirty();
        m_uiDocumentDiskDirty = false;
        return okResult(
            request,
            {{"open", true},
             {"name", m_uiDocument.name},
             {"path", m_uiDocumentPath.generic_string()},
             {"widgets", static_cast<int>(m_uiDocument.widgets.size())}});
    }

    if (type == "ui_save" || type == "ui_save_document")
    {
        if (!m_uiDocumentOpen)
        {
            return errResult(request, "ui_document_required");
        }
        const std::string pathStr = params.value("path", "");
        if (!pathStr.empty())
        {
            std::filesystem::path path;
            std::string pathError;
            if (!resolveUnderContent(scene().sourcePath().parent_path(), pathStr, path, pathError))
            {
                return errResult(request, pathError);
            }
            std::string error;
            if (!mh::ui::saveDocument(path.string(), m_uiDocument, error))
            {
                return errResult(request, error.empty() ? "ui_save_failed" : error);
            }
            m_uiDocumentPath = path;
            m_uiDocument.sourceDirectory = mh::pathToUtf8(path.parent_path());
            m_uiDocumentDiskDirty = false;
            return okResult(request, {{"path", m_uiDocumentPath.generic_string()}});
        }
        if (!saveUiDocument())
        {
            if (m_uiDocumentPath.empty())
            {
                return errResult(request, "path_required");
            }
            return errResult(request, "ui_save_failed");
        }
        return okResult(request, {{"path", m_uiDocumentPath.generic_string()}});
    }

    if (type == "ui_list_widgets")
    {
        if (!m_uiDocumentOpen)
        {
            return errResult(request, "ui_document_required");
        }
        nlohmann::json widgets = nlohmann::json::array();
        for (const mh::ui::DocumentWidget& w : m_uiDocument.widgets)
        {
            widgets.push_back(
                {{"id", w.id},
                 {"type", w.type},
                 {"parentId", w.parentId.empty() ? nlohmann::json(nullptr) : nlohmann::json(w.parentId)},
                 {"x", w.x},
                 {"y", w.y},
                 {"w", w.w},
                 {"h", w.h},
                 {"text", w.text},
                 {"visible", w.visible}});
        }
        nlohmann::json selected = nullptr;
        if (uiSelectionActive())
        {
            selected = m_uiDocument.widgets[static_cast<std::size_t>(m_selectedUiWidget)].id;
        }
        return okResult(
            request,
            {{"open", true},
             {"path", m_uiDocumentPath.empty() ? nlohmann::json(nullptr)
                                              : nlohmann::json(m_uiDocumentPath.generic_string())},
             {"selected", std::move(selected)},
             {"widgets", std::move(widgets)}});
    }

    if (type == "ui_create")
    {
        if (!m_uiDocumentOpen)
        {
            return errResult(request, "ui_document_required");
        }
        const std::string widgetType = params.value("kind", params.value("type", ""));
        if (widgetType.empty())
        {
            return errResult(request, "type_required");
        }
        static const char* kUiTypes[] = {
            "sprite", "button", "toggle", "slider", "label", "scrollview", "input", "puppet", "video", "group"};
        bool known = false;
        for (const char* t : kUiTypes)
        {
            if (widgetType == t)
            {
                known = true;
                break;
            }
        }
        if (!known)
        {
            return errResult(request, "unknown_ui_type");
        }
        const std::string parentId = params.value("parentId", params.value("parent", ""));
        if (!parentId.empty())
        {
            int parentIndex = -1;
            for (int i = 0; i < static_cast<int>(m_uiDocument.widgets.size()); ++i)
            {
                if (m_uiDocument.widgets[static_cast<std::size_t>(i)].id == parentId)
                {
                    parentIndex = i;
                    break;
                }
            }
            if (parentIndex < 0)
            {
                return errResult(request, "parent_not_found");
            }
            selectUiWidget(parentIndex);
        }
        ensureDefaultUiAtlas();
        mh::ui::DocumentWidget w = makeUiTemplate(widgetType);
        if (m_selectedUiWidget >= 0 &&
            m_selectedUiWidget < static_cast<int>(m_uiDocument.widgets.size()))
        {
            const mh::ui::DocumentWidget& parent =
                m_uiDocument.widgets[static_cast<std::size_t>(m_selectedUiWidget)];
            if (!parent.id.empty())
            {
                w.parentId = parent.id;
            }
        }
        if (params.contains("x") && params["x"].is_number())
        {
            w.x = params["x"].get<float>();
        }
        if (params.contains("y") && params["y"].is_number())
        {
            w.y = params["y"].get<float>();
        }
        if (params.contains("w") && params["w"].is_number())
        {
            w.w = params["w"].get<float>();
        }
        if (params.contains("h") && params["h"].is_number())
        {
            w.h = params["h"].get<float>();
        }
        if (params.contains("text") && params["text"].is_string())
        {
            w.text = params["text"].get<std::string>();
        }
        if (params.contains("puppet") && params["puppet"].is_string())
        {
            w.puppet = params["puppet"].get<std::string>();
        }
        if (params.contains("expression") && params["expression"].is_string())
        {
            w.puppetExpression = params["expression"].get<std::string>();
        }
        {
            std::string videoError;
            if (!applyUiVideoParams(params, w, videoError))
            {
                return errResult(request, videoError);
            }
            std::string layoutError;
            if (!applyUiLayoutParams(params, w, layoutError))
            {
                return errResult(request, layoutError);
            }
        }
        if (params.contains("textKey"))
        {
            if (!params["textKey"].is_string()
                || (!params["textKey"].get<std::string>().empty()
                    && !mh::isLocaleKey(params["textKey"].get<std::string>())))
            {
                return errResult(request, "bad_locale_key");
            }
            if (widgetType != "label" && !params["textKey"].get<std::string>().empty())
            {
                return errResult(request, "text_key_label_only");
            }
            w.textKey = params["textKey"].get<std::string>();
        }
        if (params.contains("id") && params["id"].is_string())
        {
            const std::string requested = params["id"].get<std::string>();
            if (!requested.empty())
            {
                bool taken = false;
                for (const mh::ui::DocumentWidget& existing : m_uiDocument.widgets)
                {
                    if (existing.id == requested)
                    {
                        taken = true;
                        break;
                    }
                }
                if (!taken)
                {
                    w.id = requested;
                }
            }
        }
        m_uiDocument.widgets.push_back(std::move(w));
        const std::string parentAfter = m_uiDocument.widgets.back().parentId;
        selectUiWidget(static_cast<int>(m_uiDocument.widgets.size()) - 1);
        syncScrollContentFromChildren(parentAfter);
        markUiPreviewDirty();
        m_uiDocumentDiskDirty = true;
        const mh::ui::DocumentWidget& created = m_uiDocument.widgets.back();
        return okResult(
            request,
            {{"id", created.id},
             {"type", created.type},
             {"parentId",
              created.parentId.empty() ? nlohmann::json(nullptr) : nlohmann::json(created.parentId)}});
    }

    if (type == "ui_set" || type == "ui_set_widget")
    {
        if (!m_uiDocumentOpen)
        {
            return errResult(request, "ui_document_required");
        }
        const std::string widgetId = params.value("id", params.value("name", ""));
        if (widgetId.empty())
        {
            return errResult(request, "id_required");
        }
        mh::ui::DocumentWidget* widget = nullptr;
        for (mh::ui::DocumentWidget& w : m_uiDocument.widgets)
        {
            if (w.id == widgetId)
            {
                widget = &w;
                break;
            }
        }
        if (!widget)
        {
            return errResult(request, "widget_not_found");
        }
        // Checked before anything is changed: a refused call changes nothing.
        {
            mh::ui::DocumentWidget probe = *widget;
            std::string videoError;
            if (!applyUiVideoParams(params, probe, videoError))
            {
                return errResult(request, videoError);
            }
            std::string layoutError;
            if (!applyUiLayoutParams(params, probe, layoutError))
            {
                return errResult(request, layoutError);
            }
        }
        struct ParsedUiFx
        {
            mh::SpriteFx id = mh::SpriteFx::None;
            float amount = 1.f;
            float speed = 1.f;
        };
        std::vector<ParsedUiFx> parsedUiFx;
        bool replaceUiFx = false;
        if (params.contains("uiFx"))
        {
            if (!params["uiFx"].is_array() ||
                params["uiFx"].size() > static_cast<std::size_t>(mh::Sprite::kMaxSpriteFx))
            {
                return errResult(request, "bad_ui_fx");
            }
            for (const auto& entry : params["uiFx"])
            {
                if (!entry.is_object() || !entry.contains("name") || !entry["name"].is_string())
                {
                    return errResult(request, "bad_ui_fx");
                }
                const std::string fxName = entry["name"].get<std::string>();
                if (fxName.empty())
                {
                    return errResult(request, "bad_ui_fx");
                }
                const mh::SpriteFx fxId = mh::Sprite::fxFromName(fxName.c_str());
                if ((fxId == mh::SpriteFx::None && fxName != "none") || !mh::ui::uiColorFxAllowed(fxId))
                {
                    return errResult(request, "bad_ui_fx");
                }
                float amount = 1.f;
                float speed = 1.f;
                if (entry.contains("amount"))
                {
                    if (!entry["amount"].is_number())
                    {
                        return errResult(request, "bad_ui_fx");
                    }
                    amount = entry["amount"].get<float>();
                }
                if (entry.contains("speed"))
                {
                    if (!entry["speed"].is_number())
                    {
                        return errResult(request, "bad_ui_fx");
                    }
                    speed = entry["speed"].get<float>();
                }
                parsedUiFx.push_back({fxId, amount, speed});
            }
            replaceUiFx = true;
        }
        bool hasUiFxColor = false;
        mh::vector3 parsedUiFxColor{};
        if (params.contains("uiFxColor"))
        {
            if (!parseVec3(params["uiFxColor"], parsedUiFxColor))
            {
                return errResult(request, "bad_ui_fx_color");
            }
            hasUiFxColor = true;
        }
        for (const char* field : {"textKey", "placeholderKey", "tooltipKey"})
        {
            if (!params.contains(field))
            {
                continue;
            }
            const nlohmann::json& value = params[field];
            if (!value.is_string() || (!value.get<std::string>().empty() && !mh::isLocaleKey(value.get<std::string>())))
            {
                return errResult(request, "bad_locale_key");
            }
        }
        if (params.contains("textKey") && !params["textKey"].get<std::string>().empty() && widget->type != "label")
        {
            return errResult(request, "text_key_label_only");
        }
        if (params.contains("placeholderKey") && !params["placeholderKey"].get<std::string>().empty()
            && widget->type != "input")
        {
            return errResult(request, "placeholder_key_input_only");
        }
        if (params.contains("x") && params["x"].is_number())
        {
            widget->x = params["x"].get<float>();
        }
        if (params.contains("y") && params["y"].is_number())
        {
            widget->y = params["y"].get<float>();
        }
        if (params.contains("w") && params["w"].is_number())
        {
            widget->w = params["w"].get<float>();
        }
        if (params.contains("h") && params["h"].is_number())
        {
            widget->h = params["h"].get<float>();
        }
        if (params.contains("text") && params["text"].is_string())
        {
            widget->text = params["text"].get<std::string>();
        }
        if (params.contains("textKey"))
        {
            widget->textKey = params["textKey"].get<std::string>();
        }
        if (params.contains("placeholderKey"))
        {
            widget->placeholderKey = params["placeholderKey"].get<std::string>();
        }
        if (params.contains("tooltipKey"))
        {
            widget->tooltipKey = params["tooltipKey"].get<std::string>();
        }
        if (params.contains("visible") && params["visible"].is_boolean())
        {
            widget->visible = params["visible"].get<bool>();
        }
        if (params.contains("enabled") && params["enabled"].is_boolean())
        {
            widget->enabled = params["enabled"].get<bool>();
        }
        if (params.contains("alpha") && params["alpha"].is_number())
        {
            widget->alpha = params["alpha"].get<float>();
        }
        if (params.contains("depth") && params["depth"].is_number_integer())
        {
            widget->depth = params["depth"].get<int>();
        }
        if (params.contains("atlas") && params["atlas"].is_string())
        {
            widget->atlas = params["atlas"].get<std::string>();
        }
        if (params.contains("sprite") && params["sprite"].is_string())
        {
            widget->sprite = params["sprite"].get<std::string>();
        }
        if (params.contains("puppet") && params["puppet"].is_string())
        {
            widget->puppet = params["puppet"].get<std::string>();
        }
        if (params.contains("expression") && params["expression"].is_string())
        {
            widget->puppetExpression = params["expression"].get<std::string>();
        }
        {
            std::string videoError;
            applyUiVideoParams(params, *widget, videoError);
        }
        if (params.contains("font") && params["font"].is_string())
        {
            widget->font = params["font"].get<std::string>();
        }
        if (params.contains("fontSize") && params["fontSize"].is_number())
        {
            widget->fontSize = params["fontSize"].get<float>();
        }
        if (params.contains("align") && params["align"].is_string())
        {
            widget->align = params["align"].get<std::string>();
        }
        if (params.contains("placeholder") && params["placeholder"].is_string())
        {
            widget->placeholder = params["placeholder"].get<std::string>();
        }
        if (params.contains("value") && params["value"].is_boolean())
        {
            widget->value = params["value"].get<bool>();
        }
        if (params.contains("sliderValue") && params["sliderValue"].is_number())
        {
            widget->sliderValue = params["sliderValue"].get<float>();
        }
        if (params.contains("color"))
        {
            mh::vector3 color{};
            if (!parseVec3(params["color"], color))
            {
                return errResult(request, "bad_color");
            }
            widget->color = color;
        }
        if (params.contains("parentId") && params["parentId"].is_string())
        {
            widget->parentId = params["parentId"].get<std::string>();
        }

        if (params.contains("raycastTarget") && params["raycastTarget"].is_boolean())
        {
            widget->raycastTarget = params["raycastTarget"].get<bool>();
        }
        {
            // Checked above: anchor, its margins and the layout fields.
            std::string layoutError;
            applyUiLayoutParams(params, *widget, layoutError);
        }
        if (params.contains("anchorOffsetX") && params["anchorOffsetX"].is_number())
        {
            widget->anchorOffsetX = params["anchorOffsetX"].get<float>();
        }
        if (params.contains("anchorOffsetY") && params["anchorOffsetY"].is_number())
        {
            widget->anchorOffsetY = params["anchorOffsetY"].get<float>();
        }
        if (params.contains("anchorOffset") && params["anchorOffset"].is_array()
            && params["anchorOffset"].size() >= 2 && params["anchorOffset"][0].is_number()
            && params["anchorOffset"][1].is_number())
        {
            widget->anchorOffsetX = params["anchorOffset"][0].get<float>();
            widget->anchorOffsetY = params["anchorOffset"][1].get<float>();
        }
        if (params.contains("spriteType") && params["spriteType"].is_string())
        {
            widget->spriteType = params["spriteType"].get<std::string>();
        }
        if (params.contains("fillAmount") && params["fillAmount"].is_number())
        {
            widget->fillAmount = params["fillAmount"].get<float>();
        }
        if (params.contains("fillDirection") && params["fillDirection"].is_string())
        {
            widget->fillDirection = params["fillDirection"].get<std::string>();
        }
        if (params.contains("fillInvert") && params["fillInvert"].is_boolean())
        {
            widget->fillInvert = params["fillInvert"].get<bool>();
        }
        if (params.contains("flip") && params["flip"].is_string())
        {
            widget->flip = params["flip"].get<std::string>();
        }
        if (params.contains("normalColor"))
        {
            mh::vector3 color{};
            if (!parseVec3(params["normalColor"], color))
            {
                return errResult(request, "bad_normal_color");
            }
            widget->normalColor = color;
        }
        if (params.contains("hoverColor"))
        {
            mh::vector3 color{};
            if (!parseVec3(params["hoverColor"], color))
            {
                return errResult(request, "bad_hover_color");
            }
            widget->hoverColor = color;
        }
        if (params.contains("pressedColor"))
        {
            mh::vector3 color{};
            if (!parseVec3(params["pressedColor"], color))
            {
                return errResult(request, "bad_pressed_color");
            }
            widget->pressedColor = color;
        }
        if (params.contains("disabledColor"))
        {
            mh::vector3 color{};
            if (!parseVec3(params["disabledColor"], color))
            {
                return errResult(request, "bad_disabled_color");
            }
            widget->disabledColor = color;
        }
        if (params.contains("hoverSprite") && params["hoverSprite"].is_string())
        {
            widget->hoverSprite = params["hoverSprite"].get<std::string>();
        }
        if (params.contains("pressedSprite") && params["pressedSprite"].is_string())
        {
            widget->pressedSprite = params["pressedSprite"].get<std::string>();
        }
        if (params.contains("disabledSprite") && params["disabledSprite"].is_string())
        {
            widget->disabledSprite = params["disabledSprite"].get<std::string>();
        }
        if (params.contains("onClick") && params["onClick"].is_string())
        {
            widget->onClick = params["onClick"].get<std::string>();
        }
        if (params.contains("offColor"))
        {
            mh::vector3 color{};
            if (!parseVec3(params["offColor"], color))
            {
                return errResult(request, "bad_off_color");
            }
            widget->offColor = color;
        }
        if (params.contains("onColor"))
        {
            mh::vector3 color{};
            if (!parseVec3(params["onColor"], color))
            {
                return errResult(request, "bad_on_color");
            }
            widget->onColor = color;
        }
        if (params.contains("onSprite") && params["onSprite"].is_string())
        {
            widget->onSprite = params["onSprite"].get<std::string>();
        }
        if (params.contains("offSprite") && params["offSprite"].is_string())
        {
            widget->offSprite = params["offSprite"].get<std::string>();
        }
        if (params.contains("group") && params["group"].is_string())
        {
            widget->group = params["group"].get<std::string>();
        }
        if (params.contains("onChanged") && params["onChanged"].is_string())
        {
            widget->onChanged = params["onChanged"].get<std::string>();
        }
        if (params.contains("trackColor"))
        {
            mh::vector3 color{};
            if (!parseVec3(params["trackColor"], color))
            {
                return errResult(request, "bad_track_color");
            }
            widget->trackColor = color;
        }
        if (params.contains("fillColor"))
        {
            mh::vector3 color{};
            if (!parseVec3(params["fillColor"], color))
            {
                return errResult(request, "bad_fill_color");
            }
            widget->fillColor = color;
        }
        if (params.contains("thumb") && params["thumb"].is_string())
        {
            widget->thumb = params["thumb"].get<std::string>();
        }
        if (params.contains("thumbSize") && params["thumbSize"].is_number())
        {
            widget->thumbSize = params["thumbSize"].get<float>();
        }
        if (params.contains("thumbColor"))
        {
            mh::vector3 color{};
            if (!parseVec3(params["thumbColor"], color))
            {
                return errResult(request, "bad_thumb_color");
            }
            widget->thumbColor = color;
        }
        if (params.contains("effect") && params["effect"].is_string())
        {
            widget->effect = params["effect"].get<std::string>();
        }
        if (params.contains("effectColor"))
        {
            mh::vector3 color{};
            if (!parseVec3(params["effectColor"], color))
            {
                return errResult(request, "bad_effect_color");
            }
            widget->effectColor = color;
        }
        if (params.contains("effectDistance") && params["effectDistance"].is_number())
        {
            widget->effectDistance = params["effectDistance"].get<float>();
        }
        if (params.contains("maxWidth") && params["maxWidth"].is_number())
        {
            widget->maxWidth = params["maxWidth"].get<float>();
        }
        if (params.contains("characterLimit") && params["characterLimit"].is_number_integer())
        {
            widget->characterLimit = params["characterLimit"].get<int>();
        }
        if (params.contains("onSubmit") && params["onSubmit"].is_string())
        {
            widget->onSubmit = params["onSubmit"].get<std::string>();
        }
        if (params.contains("scrollMovement") && params["scrollMovement"].is_string())
        {
            widget->scrollMovement = params["scrollMovement"].get<std::string>();
        }
        else if (params.contains("movement") && params["movement"].is_string())
        {
            widget->scrollMovement = params["movement"].get<std::string>();
        }
        if (params.contains("scrollContent") || params.contains("content"))
        {
            const nlohmann::json& contentJson =
                params.contains("scrollContent") ? params["scrollContent"] : params["content"];
            if (!contentJson.is_array())
            {
                return errResult(request, "bad_scroll_content");
            }
            widget->scrollContent.clear();
            for (const auto& entry : contentJson)
            {
                if (!entry.is_string())
                {
                    return errResult(request, "bad_scroll_content");
                }
                widget->scrollContent.push_back(entry.get<std::string>());
            }
        }
        if (params.contains("restrictWithin") && params["restrictWithin"].is_boolean())
        {
            widget->restrictWithin = params["restrictWithin"].get<bool>();
        }
        if (params.contains("tooltip") && params["tooltip"].is_string())
        {
            widget->tooltip = params["tooltip"].get<std::string>();
        }
        if (params.contains("tweens"))
        {
            if (!params["tweens"].is_array())
            {
                return errResult(request, "bad_tweens");
            }
            widget->tweens.clear();
            for (const auto& entry : params["tweens"])
            {
                mh::ui::DocumentWidget::TweenDesc tween;
                if (!applyTweenDesc(entry, tween))
                {
                    return errResult(request, "bad_tween");
                }
                widget->tweens.push_back(std::move(tween));
            }
        }
        if (replaceUiFx)
        {
            const mh::vector3 keptColor = widget->uiFxColor;
            for (mh::SpriteFxOp& op : widget->uiFx)
            {
                op = {};
                op.amount = 1.f;
                op.speed = 1.f;
            }
            widget->uiFxColor = keptColor;
            for (int slot = 0; slot < static_cast<int>(parsedUiFx.size()); ++slot)
            {
                float amount = parsedUiFx[static_cast<std::size_t>(slot)].amount;
                float speed = parsedUiFx[static_cast<std::size_t>(slot)].speed;
                if (amount < 0.f)
                {
                    amount = 0.f;
                }
                if (amount > 1.f)
                {
                    amount = 1.f;
                }
                if (speed < 0.f)
                {
                    speed = 0.f;
                }
                if (speed > 8.f)
                {
                    speed = 8.f;
                }
                widget->uiFx[slot].id = parsedUiFx[static_cast<std::size_t>(slot)].id;
                widget->uiFx[slot].amount = amount;
                widget->uiFx[slot].speed = speed;
            }
        }
        if (hasUiFxColor)
        {
            widget->uiFxColor = parsedUiFxColor;
        }
        markUiPreviewDirty();
        m_uiDocumentDiskDirty = true;
        nlohmann::json tweensJson = nlohmann::json::array();
        for (const mh::ui::DocumentWidget::TweenDesc& tween : widget->tweens)
        {
            tweensJson.push_back(tweenDescJson(tween));
        }
        return okResult(
            request,
            {{"id", widget->id},
             {"type", widget->type},
             {"x", widget->x},
             {"y", widget->y},
             {"w", widget->w},
             {"h", widget->h},
             {"text", widget->text},
             {"textKey", widget->textKey},
             {"placeholderKey", widget->placeholderKey},
             {"tooltipKey", widget->tooltipKey},
             {"anchor", widget->anchor},
             {"anchorOffsetX", widget->anchorOffsetX},
             {"anchorOffsetY", widget->anchorOffsetY},
             {"anchorMargin",
              nlohmann::json::array({widget->anchorMargin[0], widget->anchorMargin[1], widget->anchorMargin[2], widget->anchorMargin[3]})},
             {"layout", widget->layout.empty() ? std::string("none") : widget->layout},
             {"layoutSpacing", widget->layoutSpacing},
             {"layoutPadding",
              nlohmann::json::array({widget->layoutPadding[0], widget->layoutPadding[1], widget->layoutPadding[2], widget->layoutPadding[3]})},
             {"layoutAlign", widget->layoutAlign.empty() ? std::string("start") : widget->layoutAlign},
             {"layoutColumns", widget->layoutColumns},
             {"layoutFit", widget->layoutFit},
             {"onClick", widget->onClick},
             {"scrollMovement", widget->scrollMovement},
             {"restrictWithin", widget->restrictWithin},
             {"scrollContent", widget->scrollContent},
             {"tweens", std::move(tweensJson)},
             {"uiFx", uiColorFxJson(*widget)},
             {"uiFxColor", nlohmann::json::array({widget->uiFxColor.x, widget->uiFxColor.y, widget->uiFxColor.z})}});
    }

    if (type == "ui_set_doc" || type == "ui_set_document")
    {
        if (!m_uiDocumentOpen)
        {
            return errResult(request, "ui_document_required");
        }
        if (params.contains("name") && params["name"].is_string())
        {
            m_uiDocument.name = params["name"].get<std::string>();
        }
        if (params.contains("referenceHeight") && params["referenceHeight"].is_number_integer())
        {
            m_uiDocument.referenceHeight = params["referenceHeight"].get<int>();
        }
        if (params.contains("modal") && params["modal"].is_boolean())
        {
            m_uiDocument.modal = params["modal"].get<bool>();
        }
        if (params.contains("clipping") && params["clipping"].is_boolean())
        {
            m_uiDocument.clipping = params["clipping"].get<bool>();
        }
        if (params.contains("clipOcclude") && params["clipOcclude"].is_boolean())
        {
            m_uiDocument.clipOcclude = params["clipOcclude"].get<bool>();
        }
        if (params.contains("dragThreshold") && params["dragThreshold"].is_number())
        {
            m_uiDocument.dragThreshold = params["dragThreshold"].get<float>();
        }
        if (params.contains("tooltipDelay") && params["tooltipDelay"].is_number())
        {
            m_uiDocument.tooltipDelay = params["tooltipDelay"].get<float>();
        }
        if (params.contains("tooltipAtlas") && params["tooltipAtlas"].is_string())
        {
            m_uiDocument.tooltipAtlas = params["tooltipAtlas"].get<std::string>();
        }
        if (params.contains("tooltipSprite") && params["tooltipSprite"].is_string())
        {
            m_uiDocument.tooltipSprite = params["tooltipSprite"].get<std::string>();
        }
        markUiPreviewDirty();
        m_uiDocumentDiskDirty = true;
        return okResult(
            request,
            {{"name", m_uiDocument.name},
             {"referenceHeight", m_uiDocument.referenceHeight},
             {"modal", m_uiDocument.modal},
             {"clipping", m_uiDocument.clipping},
             {"clipOcclude", m_uiDocument.clipOcclude},
             {"dragThreshold", m_uiDocument.dragThreshold},
             {"tooltipDelay", m_uiDocument.tooltipDelay},
             {"tooltipAtlas", m_uiDocument.tooltipAtlas},
             {"tooltipSprite", m_uiDocument.tooltipSprite}});
    }

    if (type == "ui_create_atlas")
    {
        if (!m_uiDocumentOpen)
        {
            return errResult(request, "ui_document_required");
        }
        const int width = params.value("width", 2048);
        const int height = params.value("height", 2048);
        if (!createUiAtlas(width, height, true))
        {
            return errResult(request, "atlas_create_failed");
        }
        const mh::ui::DocumentAtlas& atlas =
            m_uiDocument.atlases[static_cast<std::size_t>(m_selectedUiAtlas)];
        m_uiDocumentDiskDirty = true;
        return okResult(
            request, {{"id", atlas.id}, {"image", atlas.image}, {"width", width}, {"height", height}});
    }


    if (type == "set_sprite")
    {
        std::string nodeResolveError;
        mh::Node* node = resolveNode(scene(), params.value("name", ""), &nodeResolveError);
        if (!node)
        {
            return errResult(request, nodeResolveError.empty() ? "node_not_found" : nodeResolveError);
        }
        mh::Sprite* sprite = firstSprite(*node);
        if (!sprite)
        {
            return errResult(request, "no_sprite_on_node");
        }
        if (params.contains("pixelsPerUnit") && !params["pixelsPerUnit"].is_number())
        {
            return errResult(request, "bad_pixels_per_unit");
        }
        if (params.contains("crisp") && !params["crisp"].is_boolean())
        {
            return errResult(request, "bad_crisp");
        }
        struct ParsedSpriteFx
        {
            mh::SpriteFx id = mh::SpriteFx::None;
            float amount = 1.f;
            float speed = 1.f;
        };
        std::vector<ParsedSpriteFx> parsedFx;
        bool replaceFx = false;
        if (params.contains("spriteFx"))
        {
            if (!params["spriteFx"].is_array() ||
                params["spriteFx"].size() > static_cast<std::size_t>(mh::Sprite::kMaxSpriteFx))
            {
                return errResult(request, "bad_sprite_fx");
            }
            for (const auto& entry : params["spriteFx"])
            {
                if (!entry.is_object() || !entry.contains("name") || !entry["name"].is_string())
                {
                    return errResult(request, "bad_sprite_fx");
                }
                const std::string fxName = entry["name"].get<std::string>();
                if (fxName.empty())
                {
                    return errResult(request, "bad_sprite_fx");
                }
                const mh::SpriteFx fxId = mh::Sprite::fxFromName(fxName.c_str());
                if (fxId == mh::SpriteFx::None && fxName != "none")
                {
                    return errResult(request, "bad_sprite_fx");
                }
                float amount = 1.f;
                float speed = 1.f;
                if (entry.contains("amount"))
                {
                    if (!entry["amount"].is_number())
                    {
                        return errResult(request, "bad_sprite_fx");
                    }
                    amount = entry["amount"].get<float>();
                }
                if (entry.contains("speed"))
                {
                    if (!entry["speed"].is_number())
                    {
                        return errResult(request, "bad_sprite_fx");
                    }
                    speed = entry["speed"].get<float>();
                }
                parsedFx.push_back({fxId, amount, speed});
            }
            replaceFx = true;
        }
        bool hasFxColor = false;
        mh::vector3 parsedFxColor{};
        if (params.contains("fxColor"))
        {
            if (!parseVec3(params["fxColor"], parsedFxColor))
            {
                return errResult(request, "bad_fx_color");
            }
            hasFxColor = true;
        }
        std::vector<mh::SpriteClip> parsedClips;
        bool replaceClips = false;
        if (params.contains("clips"))
        {
            if (!params["clips"].is_array() || params["clips"].size() > static_cast<std::size_t>(mh::Sprite::kMaxClips))
            {
                return errResult(request, "bad_clips");
            }
            for (const auto& entry : params["clips"])
            {
                if (!entry.is_object() || !entry.contains("name") || !entry["name"].is_string())
                {
                    return errResult(request, "bad_clips");
                }
                const std::string clipName = entry["name"].get<std::string>();
                if (clipName.empty() || static_cast<int>(clipName.size()) > mh::Sprite::kMaxClipName)
                {
                    return errResult(request, "bad_clips");
                }
                if (!entry.contains("startFrame") || !entry["startFrame"].is_number_integer()
                    || !entry.contains("frameCount") || !entry["frameCount"].is_number_integer())
                {
                    return errResult(request, "bad_clips");
                }
                for (const mh::SpriteClip& existing : parsedClips)
                {
                    if (existing.name == clipName)
                    {
                        return errResult(request, "bad_clips");
                    }
                }
                mh::SpriteClip clip;
                clip.name = clipName;
                clip.startFrame = entry["startFrame"].get<int>();
                clip.frameCount = entry["frameCount"].get<int>();
                // Its own fps and loop: left out, the sprite's.
                if (entry.contains("fps"))
                {
                    if (!entry["fps"].is_number() || !(entry["fps"].get<float>() >= 0.f))
                    {
                        return errResult(request, "bad_clips: a clip's fps is a number from 0 up (0 is the sprite's)");
                    }
                    clip.fps = entry["fps"].get<float>();
                }
                if (entry.contains("loop"))
                {
                    if (!entry["loop"].is_boolean())
                    {
                        return errResult(request, "bad_clips: a clip's loop is true or false");
                    }
                    clip.loop = entry["loop"].get<bool>() ? 1 : 0;
                }
                if (entry.contains("events"))
                {
                    if (!entry["events"].is_array() || entry["events"].size() > static_cast<std::size_t>(mh::Sprite::kMaxClipEvents))
                    {
                        return errResult(request, "bad_clips: a clip's events are a list of at most 16");
                    }
                    for (const auto& event : entry["events"])
                    {
                        const bool whole = event.is_object() && event.contains("frame") && event["frame"].is_number_integer() &&
                                           event.contains("message") && event["message"].is_string();
                        const int frame = whole ? event["frame"].get<int>() : -1;
                        const std::string message = whole ? event["message"].get<std::string>() : std::string();
                        if (!whole || frame < 0 || frame >= std::max(clip.frameCount, 1) || message.empty() ||
                            static_cast<int>(message.size()) > mh::Sprite::kMaxClipName)
                        {
                            return errResult(
                                request, "bad_clips: an event is {\"frame\", \"message\"}, the frame counted from the clip's first and inside it");
                        }
                        clip.events.push_back({frame, message});
                    }
                }
                parsedClips.push_back(std::move(clip));
            }
            replaceClips = true;
        }
        bool hasPivot = false;
        float pivot[2] = {0.5f, 0.5f};
        if (params.contains("pivot"))
        {
            const nlohmann::json& given = params["pivot"];
            if (!given.is_array() || given.size() != 2 || !given[0].is_number() || !given[1].is_number())
            {
                return errResult(request, "bad_pivot");
            }
            pivot[0] = given[0].get<float>();
            pivot[1] = given[1].get<float>();
            hasPivot = true;
        }
        bool hasClip = false;
        bool clearClip = false;
        std::string playName;
        if (params.contains("clip"))
        {
            if (!params["clip"].is_string())
            {
                return errResult(request, "bad_clip");
            }
            hasClip = true;
            playName = params["clip"].get<std::string>();
            if (playName.empty())
            {
                clearClip = true;
            }
            else
            {
                bool found = false;
                if (replaceClips)
                {
                    for (const mh::SpriteClip& clip : parsedClips)
                    {
                        found = found || clip.name == playName;
                    }
                }
                else
                {
                    for (int i = 0; i < sprite->clipCount(); ++i)
                    {
                        const mh::SpriteClip* clip = sprite->clipAt(i);
                        found = found || (clip && clip->name == playName);
                    }
                }
                if (!found)
                {
                    return errResult(request, "bad_clip");
                }
            }
        }
        if (params.contains("textureFile") && params["textureFile"].is_string())
        {
            sprite->setTextureFile(params["textureFile"].get<std::string>());
        }
        if (params.contains("color"))
        {
            mh::vector3 color{};
            if (!parseVec3(params["color"], color))
            {
                return errResult(request, "bad_color");
            }
            sprite->setColor(color);
        }
        if (params.contains("size") && params["size"].is_number())
        {
            sprite->setSize(params["size"].get<float>());
        }
        if (params.contains("pixelsPerUnit"))
        {
            sprite->setPixelsPerUnit(params["pixelsPerUnit"].get<float>());
        }
        if (params.contains("crisp"))
        {
            sprite->setCrisp(params["crisp"].get<bool>());
        }
        if (replaceFx)
        {
            const mh::vector3 keptColor = sprite->fxColor();
            sprite->clearFx();
            sprite->setFxColor(keptColor);
            for (int i = 0; i < static_cast<int>(parsedFx.size()); ++i)
            {
                sprite->setFx(i, parsedFx[static_cast<std::size_t>(i)].id, parsedFx[static_cast<std::size_t>(i)].amount,
                    parsedFx[static_cast<std::size_t>(i)].speed);
            }
        }
        if (hasFxColor)
        {
            sprite->setFxColor(parsedFxColor);
        }
        if (params.contains("billboard") && params["billboard"].is_boolean())
        {
            sprite->setBillboard(params["billboard"].get<bool>());
        }
        if (params.contains("flipX") && params["flipX"].is_boolean())
        {
            sprite->setFlipX(params["flipX"].get<bool>());
        }
        if (params.contains("flipY") && params["flipY"].is_boolean())
        {
            sprite->setFlipY(params["flipY"].get<bool>());
        }
        if (hasPivot)
        {
            sprite->setPivot(pivot[0], pivot[1]);
        }
        if (params.contains("shading"))
        {
            const std::string shading = params.value("shading", "");
            if (shading == "alpha" || shading == "Alpha")
            {
                sprite->setShading(mh::ParticleShading::Alpha);
            }
            else if (shading == "additive" || shading == "Additive")
            {
                sprite->setShading(mh::ParticleShading::Additive);
            }
            else if (shading == "opaque" || shading == "Opaque")
            {
                sprite->setShading(mh::ParticleShading::Opaque);
            }
            else if (shading == "multiply" || shading == "Multiply")
            {
                sprite->setShading(mh::ParticleShading::Multiply);
            }
            else if (!shading.empty())
            {
                return errResult(request, "bad_shading");
            }
        }
        if (params.contains("columns") && params["columns"].is_number_integer())
        {
            sprite->setColumns(params["columns"].get<int>());
        }
        if (params.contains("rows") && params["rows"].is_number_integer())
        {
            sprite->setRows(params["rows"].get<int>());
        }
        if (params.contains("startFrame") && params["startFrame"].is_number_integer())
        {
            sprite->setStartFrame(params["startFrame"].get<int>());
        }
        if (params.contains("frameCount") && params["frameCount"].is_number_integer())
        {
            sprite->setFrameCount(params["frameCount"].get<int>());
        }
        if (params.contains("fps") && params["fps"].is_number())
        {
            sprite->setFps(params["fps"].get<float>());
        }
        if (params.contains("loop") && params["loop"].is_boolean())
        {
            sprite->setLoop(params["loop"].get<bool>());
        }
        if (params.contains("playing") && params["playing"].is_boolean())
        {
            sprite->setPlaying(params["playing"].get<bool>());
        }
        if (params.contains("frame") && params["frame"].is_number_integer())
        {
            sprite->setFrame(params["frame"].get<int>());
        }
        if (params.contains("sortingOrder"))
        {
            if (!params["sortingOrder"].is_number_integer())
            {
                return errResult(request, "bad_sorting_order");
            }
            sprite->setSortingOrder(params["sortingOrder"].get<int>());
        }
        if (params.contains("ySort") && params["ySort"].is_boolean())
        {
            sprite->setYSort(params["ySort"].get<bool>());
        }
        if (replaceClips)
        {
            sprite->setClips(std::move(parsedClips));
        }
        if (clearClip)
        {
            sprite->clearActiveClip();
        }
        else if (hasClip)
        {
            sprite->playClip(playName);
        }
        nlohmann::json spriteFxJson = nlohmann::json::array();
        for (int i = 0; i < mh::Sprite::kMaxSpriteFx; ++i)
        {
            const mh::SpriteFxOp* fx = sprite->fxAt(i);
            if (!fx || fx->id == mh::SpriteFx::None || fx->amount <= 0.f)
            {
                continue;
            }
            spriteFxJson.push_back({
                {"name", mh::Sprite::fxName(fx->id)},
                {"amount", fx->amount},
                {"speed", fx->speed},
            });
        }
        nlohmann::json clipsJson = nlohmann::json::array();
        for (int i = 0; i < sprite->clipCount(); ++i)
        {
            const mh::SpriteClip* clip = sprite->clipAt(i);
            if (!clip)
            {
                continue;
            }
            nlohmann::json clipJson = {
                {"name", clip->name},
                {"startFrame", clip->startFrame},
                {"frameCount", clip->frameCount},
            };
            if (clip->fps > 0.f)
            {
                clipJson["fps"] = clip->fps;
            }
            if (clip->loop >= 0)
            {
                clipJson["loop"] = clip->loop != 0;
            }
            if (!clip->events.empty())
            {
                nlohmann::json events = nlohmann::json::array();
                for (const mh::SpriteClipEvent& event : clip->events)
                {
                    events.push_back({{"frame", event.frame}, {"message", event.message}});
                }
                clipJson["events"] = std::move(events);
            }
            clipsJson.push_back(std::move(clipJson));
        }
        const char* shadingName = "alpha";
        switch (sprite->shading())
        {
        case mh::ParticleShading::Additive:
            shadingName = "additive";
            break;
        case mh::ParticleShading::Opaque:
            shadingName = "opaque";
            break;
        case mh::ParticleShading::Multiply:
            shadingName = "multiply";
            break;
        case mh::ParticleShading::Alpha:
        default:
            shadingName = "alpha";
            break;
        }
        return okResult(
            request,
            {
                {"name", node->name()},
                {"textureFile", sprite->textureFile()},
                {"size", sprite->size()},
                {"pixelsPerUnit", sprite->pixelsPerUnit()},
                {"crisp", sprite->crisp()},
                {"color", vec3Json(sprite->color())},
                {"billboard", sprite->billboard()},
                {"shading", shadingName},
                {"flipX", sprite->flipX()},
                {"flipY", sprite->flipY()},
                {"pivot", {sprite->pivotX(), sprite->pivotY()}},
                {"columns", sprite->columns()},
                {"rows", sprite->rows()},
                {"startFrame", sprite->startFrame()},
                {"frameCount", sprite->frameCount()},
                {"fps", sprite->fps()},
                {"loop", sprite->loop()},
                {"playing", sprite->playing()},
                {"frame", sprite->frame()},
                {"sortingOrder", sprite->sortingOrder()},
                {"ySort", sprite->ySort()},
                {"clip", sprite->clip()},
                {"clips", std::move(clipsJson)},
                {"spriteFx", std::move(spriteFxJson)},
                {"fxColor", vec3Json(sprite->fxColor())},
            });
    }

    if (type == "set_tilemap")
    {
        std::string nodeResolveError;
        mh::Node* node = resolveNode(scene(), params.value("name", ""), &nodeResolveError);
        if (!node)
        {
            return errResult(request, nodeResolveError.empty() ? "node_not_found" : nodeResolveError);
        }
        mh::Tilemap* map = firstTilemap(*node);
        if (!map)
        {
            return errResult(request, "no_tilemap_on_node");
        }
        if (params.contains("sortingOrder") && !params["sortingOrder"].is_number_integer())
        {
            return errResult(request, "bad_sorting_order");
        }
        if (params.contains("crisp") && !params["crisp"].is_boolean())
        {
            return errResult(request, "bad_crisp");
        }
        // How many layers the map is to have, and the one the cells, the edits and the read
        // of this call are of.
        int nextLayers = map->layerCount();
        const bool hasLayers = params.contains("layers");
        if (hasLayers)
        {
            if (!params["layers"].is_number_integer() || params["layers"].get<int>() < 1 ||
                params["layers"].get<int>() > mh::Tilemap::kMaxLayers)
            {
                return errResult(request, "bad_layers");
            }
            nextLayers = params["layers"].get<int>();
        }
        int layer = 0;
        if (params.contains("layer"))
        {
            if (!params["layer"].is_number_integer() || params["layer"].get<int>() < 0 || params["layer"].get<int>() >= nextLayers)
            {
                return errResult(request, "bad_layer");
            }
            layer = params["layer"].get<int>();
        }
        // That layer's name, and whether it is drawn.
        if (params.contains("layerName") &&
            (!params["layerName"].is_string() || params["layerName"].get<std::string>().size() > static_cast<std::size_t>(mh::Tilemap::kMaxLayerName)))
        {
            return errResult(request, "bad_layer_name");
        }
        if (params.contains("layerVisible") && !params["layerVisible"].is_boolean())
        {
            return errResult(request, "bad_layer_visible");
        }

        std::vector<int> cells;
        const bool hasCells = params.contains("cells");
        if (hasCells)
        {
            if (!params["cells"].is_array())
            {
                return errResult(request, "bad_cells");
            }
            cells.reserve(params["cells"].size());
            for (const auto& entry : params["cells"])
            {
                if (!entry.is_number_integer())
                {
                    return errResult(request, "bad_cells");
                }
                cells.push_back(entry.get<int>());
            }
        }

        int nextWidth = map->width();
        int nextHeight = map->height();
        const bool resize = (params.contains("width") && params["width"].is_number_integer()) ||
                            (params.contains("height") && params["height"].is_number_integer());
        if (params.contains("width") && params["width"].is_number_integer())
        {
            nextWidth = params["width"].get<int>();
        }
        if (params.contains("height") && params["height"].is_number_integer())
        {
            nextHeight = params["height"].get<int>();
        }
        if (nextWidth < 1)
        {
            nextWidth = 1;
        }
        if (nextHeight < 1)
        {
            nextHeight = 1;
        }
        if (nextWidth > mh::Tilemap::kMaxEdge)
        {
            nextWidth = mh::Tilemap::kMaxEdge;
        }
        if (nextHeight > mh::Tilemap::kMaxEdge)
        {
            nextHeight = mh::Tilemap::kMaxEdge;
        }
        while (nextWidth * nextHeight > mh::Tilemap::kMaxCells && nextHeight > 1)
        {
            --nextHeight;
        }
        while (nextWidth * nextHeight > mh::Tilemap::kMaxCells && nextWidth > 1)
        {
            --nextWidth;
        }
        if (hasCells && static_cast<int>(cells.size()) != nextWidth * nextHeight)
        {
            return errResult(request, "bad_cells");
        }

        // Everything is read before anything is changed, so a call that is refused changes nothing.
        const auto integers = [](const nlohmann::json& value, std::size_t count, int* out) {
            if (!value.is_array() || value.size() != count)
            {
                return false;
            }
            for (std::size_t i = 0; i < count; ++i)
            {
                if (!value[i].is_number_integer())
                {
                    return false;
                }
                out[i] = value[i].get<int>();
            }
            return true;
        };
        const auto tileList = [&params](const char* key, std::vector<int>& out) {
            if (!params.contains(key))
            {
                return true;
            }
            const nlohmann::json& list = params[key];
            if (!list.is_array() || list.size() > static_cast<std::size_t>(mh::Tilemap::kMaxListedTiles))
            {
                return false;
            }
            for (const auto& entry : list)
            {
                if (!entry.is_number_integer() || entry.get<int>() < 0)
                {
                    return false;
                }
                out.push_back(entry.get<int>());
            }
            return true;
        };
        std::vector<int> solid;
        std::vector<int> oneWay;
        if (!tileList("solid", solid))
        {
            return errResult(request, "bad_solid");
        }
        if (!tileList("oneWay", oneWay))
        {
            return errResult(request, "bad_one_way");
        }
        mh::TilemapCollision collision = map->collision();
        if (params.contains("collision"))
        {
            const std::string text = params["collision"].is_string() ? params["collision"].get<std::string>() : std::string("?");
            if (text == "none")
            {
                collision = mh::TilemapCollision::None;
            }
            else if (text == "solid")
            {
                collision = mh::TilemapCollision::Solid;
            }
            else
            {
                return errResult(request, "bad_collision");
            }
        }
        if (params.contains("collisionDepth") && (!params["collisionDepth"].is_number() || params["collisionDepth"].get<float>() < 0.f))
        {
            return errResult(request, "bad_collision_depth");
        }
        // The tiles that are slopes: each with its tile and the heights of its line at the
        // tile's two sides, from 0 to 1.
        std::vector<mh::TilemapSlope> slopes;
        if (params.contains("slopes"))
        {
            const nlohmann::json& list = params["slopes"];
            if (!list.is_array() || list.size() > static_cast<std::size_t>(mh::Tilemap::kMaxSlopes))
            {
                return errResult(request, "bad_slopes");
            }
            for (const auto& entry : list)
            {
                const auto height = [&entry](const char* key, float& out) {
                    if (!entry.contains(key))
                    {
                        return true;
                    }
                    if (!entry[key].is_number() || entry[key].get<float>() < 0.f || entry[key].get<float>() > 1.f)
                    {
                        return false;
                    }
                    out = entry[key].get<float>();
                    return true;
                };
                mh::TilemapSlope slope;
                if (!entry.is_object() || !entry.contains("tile") || !entry["tile"].is_number_integer() || entry["tile"].get<int>() < 0 ||
                    entry["tile"].get<int>() > mh::Tilemap::kTileMask || !height("left", slope.left) || !height("right", slope.right) ||
                    (entry.contains("ceiling") && !entry["ceiling"].is_boolean()))
                {
                    return errResult(request, "bad_slopes");
                }
                slope.tile = entry["tile"].get<int>();
                slope.ceiling = entry.value("ceiling", false);
                // A tile has one slope, and a line that leaves nothing solid is none.
                const bool nothing = slope.ceiling ? (slope.left >= 1.f && slope.right >= 1.f) : (slope.left <= 0.f && slope.right <= 0.f);
                const bool twice =
                    std::any_of(slopes.begin(), slopes.end(), [&slope](const mh::TilemapSlope& other) { return other.tile == slope.tile; });
                if (nothing || twice)
                {
                    return errResult(request, "bad_slopes");
                }
                slopes.push_back(slope);
            }
        }

        std::vector<mh::TilemapTerrain> terrains = map->terrains();
        if (params.contains("terrains"))
        {
            terrains.clear();
            const nlohmann::json& list = params["terrains"];
            if (!list.is_array() || list.size() > static_cast<std::size_t>(mh::Tilemap::kMaxTerrains))
            {
                return errResult(request, "bad_terrains");
            }
            for (const auto& entry : list)
            {
                if (!entry.is_object() || !entry.contains("name") || !entry["name"].is_string() || entry["name"].get<std::string>().empty() ||
                    !entry.contains("firstTile") || !entry["firstTile"].is_number_integer() || entry["firstTile"].get<int>() < 0)
                {
                    return errResult(request, "bad_terrains");
                }
                mh::TilemapTerrain terrain;
                terrain.name = entry["name"].get<std::string>();
                terrain.firstTile = entry["firstTile"].get<int>();
                if (entry.contains("tiles"))
                {
                    if (!entry["tiles"].is_number_integer() || (entry["tiles"].get<int>() != 16 && entry["tiles"].get<int>() != 47))
                    {
                        return errResult(request, "bad_terrains");
                    }
                    terrain.tiles = entry["tiles"].get<int>();
                }
                for (const mh::TilemapTerrain& other : terrains)
                {
                    if (other.name == terrain.name)
                    {
                        return errResult(request, "bad_terrains");
                    }
                }
                terrains.push_back(std::move(terrain));
            }
        }

        std::vector<mh::TilemapAnimation> animations;
        if (params.contains("animations"))
        {
            const nlohmann::json& list = params["animations"];
            if (!list.is_array() || list.size() > static_cast<std::size_t>(mh::Tilemap::kMaxAnimations))
            {
                return errResult(request, "bad_animations");
            }
            for (const auto& entry : list)
            {
                if (!entry.is_object() || !entry.contains("tile") || !entry["tile"].is_number_integer() || entry["tile"].get<int>() < 0 ||
                    !entry.contains("frames") || !entry["frames"].is_array() || entry["frames"].empty() ||
                    entry["frames"].size() > static_cast<std::size_t>(mh::Tilemap::kMaxAnimationFrames))
                {
                    return errResult(request, "bad_animations");
                }
                mh::TilemapAnimation animation;
                animation.tile = entry["tile"].get<int>();
                for (const auto& frame : entry["frames"])
                {
                    if (!frame.is_number_integer() || frame.get<int>() < 0)
                    {
                        return errResult(request, "bad_animations");
                    }
                    animation.frames.push_back(frame.get<int>());
                }
                if (entry.contains("fps"))
                {
                    if (!entry["fps"].is_number() || !(entry["fps"].get<float>() > 0.f))
                    {
                        return errResult(request, "bad_animations");
                    }
                    animation.fps = entry["fps"].get<float>();
                }
                for (const mh::TilemapAnimation& other : animations)
                {
                    if (other.tile == animation.tile)
                    {
                        return errResult(request, "bad_animations");
                    }
                }
                animations.push_back(std::move(animation));
            }
        }

        // Edits of part of the map: rectangles, single cells, and terrain that joins by itself.
        struct TileFill
        {
            int values[5] = {};
        };
        std::vector<TileFill> fills;
        if (params.contains("fill"))
        {
            if (!params["fill"].is_array())
            {
                return errResult(request, "bad_fill");
            }
            for (const auto& entry : params["fill"])
            {
                TileFill fill;
                if (!integers(entry, 5, fill.values) || fill.values[2] < 1 || fill.values[3] < 1 || fill.values[4] < -1)
                {
                    return errResult(request, "bad_fill");
                }
                fills.push_back(fill);
            }
        }
        struct TileSet
        {
            int values[3] = {};
        };
        std::vector<TileSet> setTiles;
        if (params.contains("setTiles"))
        {
            if (!params["setTiles"].is_array())
            {
                return errResult(request, "bad_set_tiles");
            }
            for (const auto& entry : params["setTiles"])
            {
                TileSet cell;
                if (!integers(entry, 3, cell.values) || cell.values[0] < 0 || cell.values[1] < 0 || cell.values[0] >= nextWidth ||
                    cell.values[1] >= nextHeight || cell.values[2] < -1)
                {
                    return errResult(request, "bad_set_tiles");
                }
                setTiles.push_back(cell);
            }
        }
        struct TerrainPaint
        {
            int terrain = -1;
            bool whole = false;
            int rect[4] = {};
            std::vector<std::pair<int, int>> cells;
        };
        std::vector<TerrainPaint> paints;
        if (params.contains("paintTerrain"))
        {
            if (!params["paintTerrain"].is_array())
            {
                return errResult(request, "bad_paint_terrain");
            }
            for (const auto& entry : params["paintTerrain"])
            {
                if (!entry.is_object() || !entry.contains("terrain") || !entry["terrain"].is_string() ||
                    entry.contains("rect") == entry.contains("cells"))
                {
                    return errResult(request, "bad_paint_terrain");
                }
                TerrainPaint paint;
                const std::string name = entry["terrain"].get<std::string>();
                if (!name.empty())
                {
                    for (std::size_t i = 0; i < terrains.size(); ++i)
                    {
                        paint.terrain = terrains[i].name == name ? static_cast<int>(i) : paint.terrain;
                    }
                    if (paint.terrain < 0)
                    {
                        return errResult(request, "unknown_terrain");
                    }
                }
                if (entry.contains("rect"))
                {
                    paint.whole = true;
                    if (!integers(entry["rect"], 4, paint.rect) || paint.rect[2] < 1 || paint.rect[3] < 1)
                    {
                        return errResult(request, "bad_paint_terrain");
                    }
                }
                else
                {
                    if (!entry["cells"].is_array())
                    {
                        return errResult(request, "bad_paint_terrain");
                    }
                    for (const auto& cell : entry["cells"])
                    {
                        int at[2] = {};
                        if (!integers(cell, 2, at) || at[0] < 0 || at[1] < 0 || at[0] >= nextWidth || at[1] >= nextHeight)
                        {
                            return errResult(request, "bad_paint_terrain");
                        }
                        paint.cells.emplace_back(at[0], at[1]);
                    }
                }
                paints.push_back(std::move(paint));
            }
        }
        if (params.contains("retile") && !params["retile"].is_boolean())
        {
            return errResult(request, "bad_retile");
        }
        // The tiles of a rectangle, given back: what is inside the map, 4096 cells at most.
        int read[4] = {};
        const bool hasRead = params.contains("read");
        if (hasRead)
        {
            if (!integers(params["read"], 4, read))
            {
                return errResult(request, "bad_read");
            }
            const int right = std::min(read[0] + read[2], nextWidth);
            const int top = std::min(read[1] + read[3], nextHeight);
            read[0] = std::max(read[0], 0);
            read[1] = std::max(read[1], 0);
            read[2] = right - read[0];
            read[3] = top - read[1];
            if (read[2] < 1 || read[3] < 1 || read[2] * read[3] > 4096)
            {
                return errResult(request, "bad_read");
            }
        }

        if (params.contains("textureFile") && params["textureFile"].is_string())
        {
            map->setTextureFile(params["textureFile"].get<std::string>());
        }
        if (params.contains("columns") && params["columns"].is_number_integer())
        {
            map->setColumns(params["columns"].get<int>());
        }
        if (params.contains("rows") && params["rows"].is_number_integer())
        {
            map->setRows(params["rows"].get<int>());
        }
        if (params.contains("tileSize") && params["tileSize"].is_number())
        {
            map->setTileSize(params["tileSize"].get<float>());
        }
        if (resize)
        {
            map->setMapSize(nextWidth, nextHeight);
        }
        if (hasLayers)
        {
            map->setLayerCount(nextLayers);
        }
        if (params.contains("layerName"))
        {
            map->setLayerName(layer, params["layerName"].get<std::string>());
        }
        if (params.contains("layerVisible"))
        {
            map->setLayerVisible(layer, params["layerVisible"].get<bool>());
        }
        if (hasCells && !map->setLayerCells(layer, cells))
        {
            return errResult(request, "bad_cells");
        }
        if (params.contains("terrains"))
        {
            map->setTerrains(terrains);
        }
        if (params.contains("animations"))
        {
            map->setAnimations(std::move(animations));
        }
        // How many cells of the map the edits went over: a rectangle counts for what of it is inside.
        int painted = 0;
        const auto inside = [map](int x, int y, int width, int height) {
            const int across = std::min(x + width, map->width()) - std::max(x, 0);
            const int up = std::min(y + height, map->height()) - std::max(y, 0);
            return across > 0 && up > 0 ? across * up : 0;
        };
        for (const TileFill& fill : fills)
        {
            map->fillTiles(layer, fill.values[0], fill.values[1], fill.values[2], fill.values[3], fill.values[4]);
            painted += inside(fill.values[0], fill.values[1], fill.values[2], fill.values[3]);
        }
        for (const TileSet& cell : setTiles)
        {
            painted += map->setTile(layer, cell.values[0], cell.values[1], cell.values[2]) ? 1 : 0;
        }
        for (const TerrainPaint& paint : paints)
        {
            if (paint.whole)
            {
                map->fillTerrain(layer, paint.rect[0], paint.rect[1], paint.rect[2], paint.rect[3], paint.terrain);
                painted += inside(paint.rect[0], paint.rect[1], paint.rect[2], paint.rect[3]);
            }
            for (const auto& cell : paint.cells)
            {
                painted += map->paintTerrain(layer, cell.first, cell.second, paint.terrain) ? 1 : 0;
            }
        }
        if (params.value("retile", false))
        {
            map->retile();
        }
        if (params.contains("solid"))
        {
            map->setSolidTiles(std::move(solid));
        }
        if (params.contains("oneWay"))
        {
            map->setOneWayTiles(std::move(oneWay));
        }
        if (params.contains("slopes"))
        {
            map->setSlopes(std::move(slopes));
        }
        if (params.contains("collisionDepth"))
        {
            map->setCollisionDepth(params["collisionDepth"].get<float>());
        }
        map->setCollision(collision);
        if (params.contains("sortingOrder"))
        {
            map->setSortingOrder(params["sortingOrder"].get<int>());
        }
        if (params.contains("crisp"))
        {
            map->setCrisp(params["crisp"].get<bool>());
        }
        nlohmann::json terrainsJson = nlohmann::json::array();
        for (const mh::TilemapTerrain& terrain : map->terrains())
        {
            terrainsJson.push_back({{"name", terrain.name}, {"firstTile", terrain.firstTile}, {"tiles", terrain.tiles}});
        }
        nlohmann::json animationsJson = nlohmann::json::array();
        for (const mh::TilemapAnimation& animation : map->animations())
        {
            animationsJson.push_back({{"tile", animation.tile}, {"frames", animation.frames}, {"fps", animation.fps}});
        }
        nlohmann::json layerInfo = nlohmann::json::array();
        for (int i = 0; i < map->layerCount(); ++i)
        {
            layerInfo.push_back({{"name", map->layerName(i)}, {"visible", map->layerVisible(i)}});
        }
        nlohmann::json slopesJson = nlohmann::json::array();
        for (const mh::TilemapSlope& slope : map->slopes())
        {
            slopesJson.push_back({{"tile", slope.tile}, {"left", slope.left}, {"right", slope.right}, {"ceiling", slope.ceiling}});
        }
        nlohmann::json reply = {
            {"name", node->name()},
            {"textureFile", map->textureFile()},
            {"columns", map->columns()},
            {"rows", map->rows()},
            {"tileSize", map->tileSize()},
            {"width", map->width()},
            {"height", map->height()},
            {"sortingOrder", map->sortingOrder()},
            {"crisp", map->crisp()},
            {"cellCount", static_cast<int>(map->cells().size())},
            {"layers", map->layerCount()},
            {"layerInfo", std::move(layerInfo)},
            {"collision", map->collision() == mh::TilemapCollision::Solid ? "solid" : "none"},
            {"solid", map->solidTiles()},
            {"oneWay", map->oneWayTiles()},
            {"slopes", std::move(slopesJson)},
            {"collisionDepth", map->collisionDepth()},
            {"terrains", std::move(terrainsJson)},
            {"animations", std::move(animationsJson)},
        };
        if (!fills.empty() || !setTiles.empty() || !paints.empty())
        {
            reply["painted"] = painted;
        }
        if (hasRead)
        {
            // Rows from the bottom one up, each from left to right.
            nlohmann::json tiles = nlohmann::json::array();
            for (int y = read[1]; y < read[1] + read[3]; ++y)
            {
                for (int x = read[0]; x < read[0] + read[2]; ++x)
                {
                    tiles.push_back(map->tileAt(layer, x, y));
                }
            }
            reply["read"] = {read[0], read[1], read[2], read[3]};
            reply["tiles"] = std::move(tiles);
        }
        return okResult(request, std::move(reply));
    }

    if (type == "set_character")
    {
        std::string nodeResolveError;
        mh::Node* node = resolveNode(scene(), params.value("name", ""), &nodeResolveError);
        if (!node)
        {
            return errResult(request, nodeResolveError.empty() ? "node_not_found" : nodeResolveError);
        }
        mh::CharacterController* character = firstCharacter(*node);
        if (!character)
        {
            return errResult(request, "no_character_on_node");
        }
        if (params.contains("radius") && params["radius"].is_number())
        {
            character->setRadius(params["radius"].get<float>());
        }
        if (params.contains("height") && params["height"].is_number())
        {
            character->setHeight(params["height"].get<float>());
        }
        if (params.contains("maxSlope") && params["maxSlope"].is_number())
        {
            character->setMaxSlopeDegrees(params["maxSlope"].get<float>());
        }
        else if (params.contains("maxSlopeDegrees") && params["maxSlopeDegrees"].is_number())
        {
            character->setMaxSlopeDegrees(params["maxSlopeDegrees"].get<float>());
        }
        if (params.contains("layer"))
        {
            std::uint32_t layer = character->layer();
            if (!parseLayerMask(params["layer"], layer))
            {
                return errResult(request, "bad_layer");
            }
            character->setLayer(layer);
        }
        if (params.contains("planar") && params["planar"].is_boolean())
        {
            character->setPlanar(params["planar"].get<bool>());
        }
        return okResult(
            request,
            {
                {"name", node->name()},
                {"radius", character->radius()},
                {"height", character->height()},
                {"maxSlope", character->maxSlopeDegrees()},
                {"layer", layerMaskName(character->layer())},
                {"layerMask", character->layer()},
                {"planar", character->planar()},
            });
    }

    if (type == "set_material_property")
    {
        std::string nodeResolveError;
        mh::Node* node = resolveNode(scene(), params.value("name", ""), &nodeResolveError);
        if (!node)
        {
            return errResult(request, nodeResolveError.empty() ? "node_not_found" : nodeResolveError);
        }
        mh::GameObject* go = firstGameObject(*node);
        if (!go)
        {
            return errResult(request, "no_mesh_object");
        }
        const std::size_t index = static_cast<std::size_t>(params.value("index", 0));
        const bool instance = params.value("instance", true);
        const bool ensureInstance = params.value("ensure_instance", params.value("ensureInstance", true));
        const std::string property = params.value("property", params.value("nameProp", ""));
        if (property.empty())
        {
            return errResult(request, "property_required");
        }
        mh::Material* mat = nullptr;
        bool usedInstance = false;
        if (instance)
        {
            if (ensureInstance)
            {
                // Default / safe flash path: fork shared→instance so catalog materials are not mutated.
                mat = go->ensureMaterialInstance(index);
                if (!mat)
                {
                    return errResult(request, "material_missing");
                }
                usedInstance = true;
            }
            else
            {
                // ensure_instance:false — edit an existing instance only; never clone.
                if (!go->usingMaterialInstance(index))
                {
                    return errResult(request, "no_material_instance");
                }
                mat = go->material(index); // existing instance; ensureMaterialInstance will not clone
                usedInstance = true;
            }
        }
        else
        {
            mat = go->sharedMaterial(index);
            usedInstance = false;
        }
        if (!mat)
        {
            return errResult(request, "material_missing");
        }
        if (!mat->hasProperty(property.c_str()))
        {
            return errResult(request, "unknown_property");
        }
        if (params.contains("color"))
        {
            mh::vector3 color{};
            if (!parseVec3(params["color"], color))
            {
                return errResult(request, "bad_color");
            }
            if (!mat->setColor(property.c_str(), color))
            {
                return errResult(request, "set_color_failed");
            }
        }
        else if (params.contains("value") && params["value"].is_number())
        {
            if (!mat->setFloat(property.c_str(), params["value"].get<float>()))
            {
                return errResult(request, "set_float_failed");
            }
            if (property == "cutout")
            {
                if (const char* aligned = mh::storedCutoutShader(
                        mat->shader().c_str(), mat->cutout(), scene().visualStyle()))
                {
                    if (mat->shader() != aligned)
                    {
                        mat->setShader(aligned);
                    }
                }
            }
        }
        else
        {
            return errResult(request, "color_or_value_required");
        }
        // A per-node copy draws until reload and is not written to scene.json.
        // The shared catalog material is what Save writes, and what project.json keeps.
        if (!usedInstance)
        {
            syncLibraryMaterial(*mat);
            m_sceneDiskSynced = false;
        }
        nlohmann::json result = {
            {"name", node->name()},
            {"index", static_cast<int>(index)},
            {"property", property},
            {"instance", usedInstance},
            {"shared", !usedInstance},
            {"persisted", !usedInstance},
        };
        mh::vector3 colorOut{};
        float floatOut = 0.f;
        if (mat->getColor(property.c_str(), colorOut))
        {
            result["color"] = vec3Json(colorOut);
            result["kind"] = "color";
        }
        else if (mat->getFloat(property.c_str(), floatOut))
        {
            result["value"] = floatOut;
            result["kind"] = "float";
            if (property == "cutout")
            {
                result["shader"] = mat->shader();
            }
        }
        return okResult(request, std::move(result));
    }

    if (type == "get_material_property")
    {
        std::string nodeResolveError;
        mh::Node* node = resolveNode(scene(), params.value("name", ""), &nodeResolveError);
        if (!node)
        {
            return errResult(request, nodeResolveError.empty() ? "node_not_found" : nodeResolveError);
        }
        mh::GameObject* go = firstGameObject(*node);
        if (!go)
        {
            return errResult(request, "no_mesh_object");
        }
        const std::size_t index = static_cast<std::size_t>(params.value("index", 0));
        const bool instance = params.value("instance", true);
        const std::string property = params.value("property", "");
        if (property.empty())
        {
            return errResult(request, "property_required");
        }
        // Read without cloning: never call ensureMaterialInstance/material when no instance exists.
        mh::Material* mat = nullptr;
        bool usedInstance = false;
        if (instance && go->usingMaterialInstance(index))
        {
            mat = go->material(index); // existing instance only — will not clone
            usedInstance = true;
        }
        else
        {
            // instance:false, or instance:true with shared catalog only
            mat = go->sharedMaterial(index);
            usedInstance = false;
        }
        if (!mat)
        {
            return errResult(request, "material_missing");
        }
        if (!mat->hasProperty(property.c_str()))
        {
            return errResult(request, "unknown_property");
        }
        nlohmann::json result = {
            {"name", node->name()},
            {"index", static_cast<int>(index)},
            {"property", property},
            {"instance", usedInstance},
            {"shared", !usedInstance},
            {"hasProperty", true},
        };
        mh::vector3 colorOut{};
        float floatOut = 0.f;
        if (mat->getColor(property.c_str(), colorOut))
        {
            result["color"] = vec3Json(colorOut);
            result["kind"] = "color";
        }
        else if (mat->getFloat(property.c_str(), floatOut))
        {
            result["value"] = floatOut;
            result["kind"] = "float";
        }
        else
        {
            return errResult(request, "get_failed");
        }
        return okResult(request, std::move(result));
    }

    if (type == "using_material_instance")
    {
        std::string nodeResolveError;
        mh::Node* node = resolveNode(scene(), params.value("name", ""), &nodeResolveError);
        if (!node)
        {
            return errResult(request, nodeResolveError.empty() ? "node_not_found" : nodeResolveError);
        }
        mh::GameObject* go = firstGameObject(*node);
        if (!go)
        {
            return errResult(request, "no_mesh_object");
        }
        const std::size_t index = static_cast<std::size_t>(params.value("index", 0));
        const bool ensureInstance = params.value("ensure_instance", params.value("ensureInstance", false));
        if (ensureInstance)
        {
            if (!go->ensureMaterialInstance(index))
            {
                return errResult(request, "material_missing");
            }
        }
        return okResult(
            request,
            {
                {"name", node->name()},
                {"index", static_cast<int>(index)},
                {"instance", go->usingMaterialInstance(index)},
                {"shared", !go->usingMaterialInstance(index)},
            });
    }

    if (type == "ui_delete")
    {
        if (!m_uiDocumentOpen)
        {
            return errResult(request, "ui_document_required");
        }
        const std::string widgetId = params.value("id", params.value("name", ""));
        int index = -1;
        if (!widgetId.empty())
        {
            index = findUiWidgetIndexById(m_uiDocument, widgetId);
            if (index < 0)
            {
                return errResult(request, "widget_not_found");
            }
        }
        else if (uiSelectionActive())
        {
            index = m_selectedUiWidget;
        }
        else
        {
            return errResult(request, "id_required");
        }
        if (index < 0 || index >= static_cast<int>(m_uiDocument.widgets.size()))
        {
            return errResult(request, "widget_not_found");
        }
        if (m_selectedUiWidget == index)
        {
            m_uiPreviewDrag = UiPreviewDragMode::None;
            m_uiPreviewHandle = UiPreviewHandle::None;
        }
        const std::string deletedId = m_uiDocument.widgets[static_cast<std::size_t>(index)].id;
        scrubDeletedUiWidgetRefs(deletedId);
        m_uiDocument.widgets.erase(m_uiDocument.widgets.begin() + index);
        if (m_selectedUiWidget == index)
        {
            m_selectedUiWidget = -1;
        }
        else if (m_selectedUiWidget > index)
        {
            --m_selectedUiWidget;
        }
        m_uiEditWidgetIndex = -1;
        syncAllScrollContentFromChildren();
        markUiPreviewDirty();
        m_uiDocumentDiskDirty = true;
        return okResult(request, {{"deleted", deletedId}});
    }

    if (type == "ui_select")
    {
        if (!m_uiDocumentOpen)
        {
            return errResult(request, "ui_document_required");
        }
        const std::string widgetId = params.value("id", params.value("name", ""));
        if (widgetId.empty())
        {
            clearUiSelection();
            return okResult(request, {{"selected", nullptr}});
        }
        const int index = findUiWidgetIndexById(m_uiDocument, widgetId);
        if (index < 0)
        {
            return errResult(request, "widget_not_found");
        }
        selectUiWidget(index);
        return okResult(request, {{"selected", widgetId}});
    }

    if (type == "ui_get")
    {
        if (!m_uiDocumentOpen)
        {
            return errResult(request, "ui_document_required");
        }
        const std::string widgetId = params.value("id", params.value("name", ""));
        int index = -1;
        if (!widgetId.empty())
        {
            index = findUiWidgetIndexById(m_uiDocument, widgetId);
        }
        else if (uiSelectionActive())
        {
            index = m_selectedUiWidget;
        }
        if (index < 0 || index >= static_cast<int>(m_uiDocument.widgets.size()))
        {
            return errResult(request, "widget_not_found");
        }
        return okResult(
            request, {{"widget", uiWidgetSummaryJson(m_uiDocument.widgets[static_cast<std::size_t>(index)])}});
    }

    if (type == "ui_list_atlases")
    {
        if (!m_uiDocumentOpen)
        {
            return errResult(request, "ui_document_required");
        }
        nlohmann::json atlases = nlohmann::json::array();
        for (const mh::ui::DocumentAtlas& atlas : m_uiDocument.atlases)
        {
            nlohmann::json sprites = nlohmann::json::array();
            for (const mh::ui::SpriteData& s : atlas.sprites)
            {
                sprites.push_back(atlasSpriteJson(s));
            }
            atlases.push_back({{"id", atlas.id}, {"image", atlas.image}, {"sprites", std::move(sprites)}});
        }
        nlohmann::json selectedAtlas = nullptr;
        nlohmann::json selectedSprite = nullptr;
        if (m_selectedUiAtlas >= 0 && m_selectedUiAtlas < static_cast<int>(m_uiDocument.atlases.size()))
        {
            selectedAtlas = m_uiDocument.atlases[static_cast<std::size_t>(m_selectedUiAtlas)].id;
            const auto& sprites = m_uiDocument.atlases[static_cast<std::size_t>(m_selectedUiAtlas)].sprites;
            if (m_selectedUiSprite >= 0 && m_selectedUiSprite < static_cast<int>(sprites.size()))
            {
                selectedSprite = sprites[static_cast<std::size_t>(m_selectedUiSprite)].name;
            }
        }
        return okResult(
            request,
            {{"atlases", std::move(atlases)},
             {"selectedAtlas", std::move(selectedAtlas)},
             {"selectedSprite", std::move(selectedSprite)}});
    }

    if (type == "ui_atlas_set")
    {
        if (!m_uiDocumentOpen)
        {
            return errResult(request, "ui_document_required");
        }
        const std::string atlasId = params.value("atlas", params.value("id", ""));
        if (atlasId.empty())
        {
            return errResult(request, "atlas_required");
        }
        const int index = findUiAtlasIndexById(m_uiDocument, atlasId);
        if (index < 0)
        {
            return errResult(request, "atlas_not_found");
        }
        mh::ui::DocumentAtlas& atlas = m_uiDocument.atlases[static_cast<std::size_t>(index)];
        if (params.contains("newId") && params["newId"].is_string())
        {
            const std::string newId = params["newId"].get<std::string>();
            if (newId.empty())
            {
                return errResult(request, "bad_atlas_id");
            }
            if (newId != atlas.id)
            {
                if (findUiAtlasIndexById(m_uiDocument, newId) >= 0)
                {
                    return errResult(request, "atlas_id_taken");
                }
                remapWidgetsAtlasId(atlas.id, newId);
                atlas.id = newId;
            }
        }
        if (params.contains("image") && params["image"].is_string())
        {
            atlas.image = params["image"].get<std::string>();
        }
        m_selectedUiAtlas = index;
        markUiPreviewDirty();
        m_uiDocumentDiskDirty = true;
        return okResult(request, {{"id", atlas.id}, {"image", atlas.image}});
    }

    if (type == "ui_atlas_set_sprite" || type == "ui_set_atlas_region")
    {
        if (!m_uiDocumentOpen)
        {
            return errResult(request, "ui_document_required");
        }
        const std::string atlasId = params.value("atlas", params.value("atlasId", ""));
        if (atlasId.empty())
        {
            return errResult(request, "atlas_required");
        }
        const int atlasIndex = findUiAtlasIndexById(m_uiDocument, atlasId);
        if (atlasIndex < 0)
        {
            return errResult(request, "atlas_not_found");
        }
        mh::ui::DocumentAtlas& atlas = m_uiDocument.atlases[static_cast<std::size_t>(atlasIndex)];
        const std::string spriteName = params.value("sprite", params.value("name", ""));
        if (spriteName.empty())
        {
            return errResult(request, "sprite_required");
        }
        int spriteIndex = -1;
        for (int i = 0; i < static_cast<int>(atlas.sprites.size()); ++i)
        {
            if (atlas.sprites[static_cast<std::size_t>(i)].name == spriteName)
            {
                spriteIndex = i;
                break;
            }
        }
        const bool creating = spriteIndex < 0;
        const std::string currentName =
            creating ? spriteName : atlas.sprites[static_cast<std::size_t>(spriteIndex)].name;

        // Validate all mutating inputs before any write (no partial push_back / dirty on error).
        std::string pendingNewName;
        bool applyNewName = false;
        if (params.contains("newName") && params["newName"].is_string())
        {
            pendingNewName = params["newName"].get<std::string>();
            if (pendingNewName.empty())
            {
                return errResult(request, "bad_sprite_name");
            }
            if (pendingNewName != currentName)
            {
                for (const mh::ui::SpriteData& other : atlas.sprites)
                {
                    if (other.name == pendingNewName)
                    {
                        return errResult(request, "sprite_name_taken");
                    }
                }
                applyNewName = true;
            }
        }

        bool applyRectArray = false;
        int rectVals[4] = {};
        if (params.contains("rect") && params["rect"].is_array() && params["rect"].size() >= 4)
        {
            for (int i = 0; i < 4; ++i)
            {
                if (!params["rect"][static_cast<std::size_t>(i)].is_number())
                {
                    return errResult(request, "bad_rect");
                }
                rectVals[i] = params["rect"][static_cast<std::size_t>(i)].get<int>();
            }
            applyRectArray = true;
        }

        bool applyBorderArray = false;
        int borderVals[4] = {};
        if (params.contains("border") && params["border"].is_array() && params["border"].size() >= 4)
        {
            for (int i = 0; i < 4; ++i)
            {
                if (!params["border"][static_cast<std::size_t>(i)].is_number())
                {
                    return errResult(request, "bad_border");
                }
                borderVals[i] = params["border"][static_cast<std::size_t>(i)].get<int>();
            }
            applyBorderArray = true;
        }

        // Commit only after validation succeeded.
        if (creating)
        {
            mh::ui::SpriteData spr;
            spr.name = spriteName;
            atlas.sprites.push_back(std::move(spr));
            spriteIndex = static_cast<int>(atlas.sprites.size()) - 1;
        }
        mh::ui::SpriteData& spr = atlas.sprites[static_cast<std::size_t>(spriteIndex)];
        if (applyNewName)
        {
            remapWidgetsSpriteName(atlas.id, spr.name, pendingNewName);
            spr.name = pendingNewName;
        }
        if (applyRectArray)
        {
            spr.x = rectVals[0];
            spr.y = rectVals[1];
            spr.w = rectVals[2];
            spr.h = rectVals[3];
        }
        else
        {
            if (params.contains("x") && params["x"].is_number())
            {
                spr.x = params["x"].get<int>();
            }
            if (params.contains("y") && params["y"].is_number())
            {
                spr.y = params["y"].get<int>();
            }
            if (params.contains("w") && params["w"].is_number())
            {
                spr.w = params["w"].get<int>();
            }
            if (params.contains("h") && params["h"].is_number())
            {
                spr.h = params["h"].get<int>();
            }
        }
        if (applyBorderArray)
        {
            spr.borderL = borderVals[0];
            spr.borderR = borderVals[1];
            spr.borderT = borderVals[2];
            spr.borderB = borderVals[3];
        }
        else
        {
            if (params.contains("borderL") && params["borderL"].is_number())
            {
                spr.borderL = params["borderL"].get<int>();
            }
            if (params.contains("borderR") && params["borderR"].is_number())
            {
                spr.borderR = params["borderR"].get<int>();
            }
            if (params.contains("borderT") && params["borderT"].is_number())
            {
                spr.borderT = params["borderT"].get<int>();
            }
            if (params.contains("borderB") && params["borderB"].is_number())
            {
                spr.borderB = params["borderB"].get<int>();
            }
        }
        m_selectedUiAtlas = atlasIndex;
        m_selectedUiSprite = spriteIndex;
        markUiPreviewDirty();
        m_uiDocumentDiskDirty = true;
        return okResult(
            request,
            {{"atlas", atlas.id},
             {"created", creating},
             {"sprite", atlasSpriteJson(spr)}});
    }

    if (type == "ui_atlas_delete_sprite")
    {
        if (!m_uiDocumentOpen)
        {
            return errResult(request, "ui_document_required");
        }
        const std::string atlasId = params.value("atlas", params.value("atlasId", ""));
        const std::string spriteName = params.value("sprite", params.value("name", ""));
        if (atlasId.empty())
        {
            return errResult(request, "atlas_required");
        }
        if (spriteName.empty())
        {
            return errResult(request, "sprite_required");
        }
        const int atlasIndex = findUiAtlasIndexById(m_uiDocument, atlasId);
        if (atlasIndex < 0)
        {
            return errResult(request, "atlas_not_found");
        }
        mh::ui::DocumentAtlas& atlas = m_uiDocument.atlases[static_cast<std::size_t>(atlasIndex)];
        int spriteIndex = -1;
        for (int i = 0; i < static_cast<int>(atlas.sprites.size()); ++i)
        {
            if (atlas.sprites[static_cast<std::size_t>(i)].name == spriteName)
            {
                spriteIndex = i;
                break;
            }
        }
        if (spriteIndex < 0)
        {
            return errResult(request, "sprite_not_found");
        }
        atlas.sprites.erase(atlas.sprites.begin() + static_cast<std::ptrdiff_t>(spriteIndex));
        if (m_selectedUiAtlas == atlasIndex)
        {
            m_selectedUiSprite = -1;
            m_uiEditSpriteIndex = -1;
        }
        markUiPreviewDirty();
        m_uiDocumentDiskDirty = true;
        return okResult(request, {{"atlas", atlas.id}, {"deleted", spriteName}});
    }

    if (type == "save_ui_prefab")
    {
        const std::string widgetId = params.value("id", params.value("widgetId", params.value("name", "")));
        if (!m_uiDocumentOpen)
        {
            return errResult(request, "ui_document_required");
        }
        if (!widgetId.empty())
        {
            const int index = findUiWidgetIndexById(m_uiDocument, widgetId);
            if (index < 0)
            {
                return errResult(request, "widget_not_found");
            }
            selectUiWidget(index);
        }
        if (!uiSelectionActive())
        {
            return errResult(request, "select_ui_widget_required");
        }
        std::string prefabId;
        if (!saveSelectedUiPrefab(&prefabId) || prefabId.empty())
        {
            return errResult(request, "save_prefab_failed");
        }
        const LibraryAsset* saved = libraryAsset(prefabId, "prefab");
        const mh::ui::DocumentWidget& w =
            m_uiDocument.widgets[static_cast<std::size_t>(m_selectedUiWidget)];
        nlohmann::json result = {{"prefabId", prefabId}, {"widgetId", w.id}, {"ui", true}};
        if (saved)
        {
            result["file"] = saved->file;
        }
        return okResult(request, std::move(result));
    }

    if (type == "set_active")
    {
        // A node on or off, as the Active box of the inspector: off, it and what is under it
        // are out of the world (not drawn, not updated), and the scene keeps it.
        std::string nodeResolveError;
        mh::Node* node = resolveNode(scene(), params.value("name", params.value("path", "")), &nodeResolveError);
        if (!node)
        {
            return errResult(request, nodeResolveError.empty() ? "node_not_found" : nodeResolveError);
        }
        if (node->parent() == nullptr)
        {
            return errResult(request, "cannot_change_root");
        }
        if (!params.contains("active") || !params["active"].is_boolean())
        {
            return errResult(request, "active_required");
        }
        node->setActive(params["active"].get<bool>());
        return okResult(
            request,
            {{"name", node->name()}, {"path", nodePathOf(*node)}, {"active", node->active()}, {"activeInHierarchy", node->activeInHierarchy()}});
    }

    if (type == "rename_node")
    {
        std::string nodeResolveError;
        mh::Node* node = resolveNode(scene(), params.value("name", params.value("path", "")), &nodeResolveError);
        if (!node)
        {
            return errResult(request, nodeResolveError.empty() ? "node_not_found" : nodeResolveError);
        }
        if (node->parent() == nullptr)
        {
            return errResult(request, "cannot_rename_root");
        }
        const std::string newName = params.value("newName", params.value("to", ""));
        if (newName.empty())
        {
            return errResult(request, "newName_required");
        }
        node->setName(newName);
        if (m_nameEditNode == node)
        {
            const std::size_t n =
                newName.size() < sizeof(m_nameEdit) - 1 ? newName.size() : sizeof(m_nameEdit) - 1;
            newName.copy(m_nameEdit, n);
            m_nameEdit[n] = '\0';
        }
        clearUiSelection();
        m_selected = node;
        return okResult(request, {{"name", node->name()}, {"path", nodePathOf(*node)}});
    }

    if (type == "reparent_node")
    {
        std::string nodeResolveError;
        mh::Node* node = resolveNode(scene(), params.value("name", params.value("path", "")), &nodeResolveError);
        if (!node)
        {
            return errResult(request, nodeResolveError.empty() ? "node_not_found" : nodeResolveError);
        }
        std::string parentResolveError;
        const std::string parentName = params.value("parent", params.value("newParent", ""));
        if (parentName.empty())
        {
            return errResult(request, "parent_required");
        }
        mh::Node* target = resolveNode(scene(), parentName, &parentResolveError);
        if (!target)
        {
            return errResult(
                request,
                parentResolveError == "ambiguous_name" ? "ambiguous_name" : "parent_not_found");
        }
        queueReparent(node, target);
        flushHierarchyEdits();
        if (node->parent() != target)
        {
            return errResult(request, "reparent_failed");
        }
        clearUiSelection();
        m_selected = node;
        return okResult(
            request,
            {{"name", node->name()}, {"path", nodePathOf(*node)}, {"parent", target->name()}});
    }

    if (type == "duplicate_node")
    {
        std::string nodeResolveError;
        mh::Node* node = resolveNode(scene(), params.value("name", params.value("path", "")), &nodeResolveError);
        if (!node)
        {
            return errResult(request, nodeResolveError.empty() ? "node_not_found" : nodeResolveError);
        }
        if (node->parent() == nullptr)
        {
            return errResult(request, "cannot_duplicate_root");
        }
        const nlohmann::json nodeJson = scene().exportNode(*node);
        if (!nodeJson.is_object() || nodeJson.empty())
        {
            return errResult(request, "export_failed");
        }
        mh::Node* parent = node->parent();
        mh::Node* created =
            scene().instantiatePrefab(parent, nodeJson, window().aspect(), nullptr, nullptr);
        if (!created)
        {
            return errResult(request, "duplicate_failed");
        }
        clearUiSelection();
        m_selected = created;
        return okResult(request, {{"name", created->name()}, {"path", nodePathOf(*created)}});
    }

    if (type == "get_node")
    {
        std::string nodeResolveError;
        mh::Node* node = resolveNode(scene(), params.value("name", params.value("path", "")), &nodeResolveError);
        if (!node)
        {
            return errResult(request, nodeResolveError.empty() ? "node_not_found" : nodeResolveError);
        }
        nlohmann::json entry = nlohmann::json::object();
        entry["name"] = node->name();
        entry["path"] = nodePathOf(*node);
        entry["parent"] = node->parent() ? nlohmann::json(node->parent()->name()) : nlohmann::json(nullptr);
        entry["active"] = node->active();
        entry["position"] = vec3Json(node->position());
        entry["euler"] = vec3Json(node->eulerDegrees());
        entry["scale"] = vec3Json(node->scale());
        appendNodeDetailProps(scene(), *node, entry);
        return okResult(request, {{"node", std::move(entry)}});
    }

    if (type == "load_scene")
    {
        if (m_prefabEdit)
        {
            return errResult(request, "prefab_edit_active");
        }
        const bool forceDiscard =
            params.contains("force") && params["force"].is_boolean() && params["force"].get<bool>();
        if (mcpSceneDirty() && !forceDiscard)
        {
            return errResult(request, "scene_dirty");
        }
        const std::string pathStr = params.value("path", "");
        if (pathStr.empty())
        {
            return errResult(request, "path_required");
        }
        std::filesystem::path path;
        std::string pathError;
        if (!resolveUnderContent(scene().sourcePath().parent_path().empty()
                                     ? m_scenePath.parent_path()
                                     : scene().sourcePath().parent_path(),
                                 pathStr,
                                 path,
                                 pathError))
        {
            // Fall back: allow absolute under Content via empty content root error path.
            if (pathError == "no_scene_path")
            {
                std::filesystem::path raw(pathStr);
                if (!raw.is_absolute())
                {
                    return errResult(request, "no_scene_path");
                }
                path = raw;
            }
            else
            {
                return errResult(request, pathError);
            }
        }
        if (!loadWorld3dScene(path))
        {
            return errResult(request, "load_failed");
        }
        return okResult(
            request,
            {{"path", scene().sourcePath().generic_string()}, {"name", scene().name()}});
    }

    if (type == "new_scene")
    {
        if (m_prefabEdit)
        {
            return errResult(request, "prefab_edit_active");
        }
        const bool forceDiscard =
            params.contains("force") && params["force"].is_boolean() && params["force"].get<bool>();
        if (mcpSceneDirty() && !forceDiscard)
        {
            return errResult(request, "scene_dirty");
        }
        const std::string name = params.value("name", "Untitled");
        const std::string effectiveName = name.empty() ? "Untitled" : name;
        // Single path segment only — absolute / ".." must not escape Content on save.
        const std::filesystem::path namePath(effectiveName);
        if (namePath.is_absolute() || namePath != namePath.filename() || effectiveName == "."
            || effectiveName == "..")
        {
            return errResult(request, "path_outside_content");
        }
        bool world2d = false;
        if (params.contains("kind"))
        {
            if (!params["kind"].is_string())
            {
                return errResult(request, "bad_scene_kind");
            }
            const std::string kind = params["kind"].get<std::string>();
            if (kind == "world2d")
            {
                world2d = true;
            }
            else if (kind != "world3d" && !kind.empty())
            {
                return errResult(request, "bad_scene_kind");
            }
        }
        if (!createNewWorld3dScene(effectiveName, world2d))
        {
            return errResult(request, "new_scene_failed");
        }
        return okResult(
            request,
            {{"name", scene().name()},
             {"path", scene().sourcePath().generic_string()},
             {"kind", scene().kind() == mh::SceneKind::World2d ? "world2d" : "world3d"},
             {"saved", false}});
    }

    if (type == "import_asset" || type == "import_texture")
    {
        if (m_prefabEdit)
        {
            return errResult(request, "prefab_edit_active");
        }
        const std::string pathStr = params.value("path", "");
        const std::filesystem::path projectDir = scene().sourcePath().parent_path();
        std::string pathError;
        const std::filesystem::path source = resolveImportSource(pathStr, projectDir, pathError);
        if (!pathError.empty())
        {
            return errResult(request, pathError);
        }
        nlohmann::json imported;
        std::string error;
        if (type == "import_asset")
        {
            float scale = 1.f;
            bool fitOversized = true;
            if (params.contains("scale"))
            {
                if (!params["scale"].is_number())
                {
                    return errResult(request, "scale_invalid");
                }
                scale = params["scale"].get<float>();
                if (!(scale > 1.0e-6f) || scale > 1000.f)
                {
                    return errResult(request, "scale_invalid");
                }
                fitOversized = false;
            }
            const std::string* reuseMaterial = nullptr;
            std::string reuseMaterialId;
            if (params.contains("materialId"))
            {
                if (!params["materialId"].is_string())
                {
                    return errResult(request, "material_invalid");
                }
                reuseMaterialId = params["materialId"].get<std::string>();
                reuseMaterial = &reuseMaterialId;
            }
            if (params.contains("virtual") && !params["virtual"].is_boolean())
            {
                return errResult(request, "virtual_invalid");
            }
            if (params.contains("vertexColors") && !params["vertexColors"].is_boolean())
            {
                return errResult(request, "vertex_colors_invalid");
            }
            const bool vertexColors = params.value("vertexColors", true);
            if (!importModelFromPath(source, imported, error, scale, fitOversized, reuseMaterial, vertexColors))
            {
                return errResult(request, error.empty() ? "import_failed" : error);
            }
            if (params.value("virtual", false))
            {
                // Every mesh this import added that has no skin: not the ones an earlier
                // import of the same file left in the library.
                std::vector<std::string> ids;
                for (const std::string& added : m_importedMeshIds)
                {
                    const LibraryAsset* asset = m_library.findOfType(added, "mesh");
                    if (asset && asset->parts.empty())
                    {
                        ids.push_back(added);
                    }
                }
                nlohmann::json made = nlohmann::json::array();
                for (const std::string& id : ids)
                {
                    nlohmann::json cooked;
                    std::string why;
                    if (setMeshVirtual(id, true, cooked, why))
                    {
                        made.push_back(std::move(cooked));
                    }
                    else
                    {
                        made.push_back({{"id", id}, {"virtual", false}, {"error", why}});
                    }
                }
                imported["virtual"] = std::move(made);
            }
        }
        else
        {
            std::string spaceId = params.value("colorSpace", "srgb");
            if (spaceId.empty())
            {
                spaceId = "srgb";
            }
            for (char& c : spaceId)
            {
                c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
            }
            if (spaceId != "srgb" && spaceId != "linear")
            {
                return errResult(request, "color_space_invalid");
            }
            bool directX = false;
            if (params.contains("directX"))
            {
                if (!params["directX"].is_boolean())
                {
                    return errResult(request, "directx_invalid");
                }
                directX = params["directX"].get<bool>();
            }
            if (!importTextureFromPath(
                    source, colorSpaceFromJsonId(spaceId), directX, imported, error))
            {
                return errResult(request, error.empty() ? "import_failed" : error);
            }
        }
        return okResult(request, std::move(imported));
    }

    if (type == "set_mesh_virtual")
    {
        if (m_prefabEdit)
        {
            return errResult(request, "prefab_edit_active");
        }
        if (!params.contains("virtual") || !params["virtual"].is_boolean())
        {
            return errResult(request, "virtual_invalid");
        }
        nlohmann::json cooked;
        std::string error;
        if (!setMeshVirtual(params.value("id", ""), params["virtual"].get<bool>(), cooked, error))
        {
            return errResult(request, error.empty() ? "virtual_failed" : error);
        }
        return okResult(request, std::move(cooked));
    }

    if (type == "delete_asset")
    {
        const std::string id = params.value("id", "");
        nlohmann::json removed;
        std::string error;
        if (!deleteLibraryAssetById(id, removed, error))
        {
            nlohmann::json refused = errResult(request, error.empty() ? "delete_failed" : error);
            // What a refusal says besides its name: who uses a material or a mesh in use
            // (`usedBy`), the node the scene could not write (`node`).
            for (const char* key : {"usedBy", "node"})
            {
                if (removed.is_object() && removed.contains(key))
                {
                    refused[key] = std::move(removed[key]);
                }
            }
            return refused;
        }
        return okResult(request, std::move(removed));
    }

    if (type == "reimport_asset")
    {
        const std::string id = params.value("id", "");
        const float* scalePtr = nullptr;
        float scale = 1.f;
        if (params.contains("scale"))
        {
            if (!params["scale"].is_number())
            {
                return errResult(request, "scale_invalid");
            }
            scale = params["scale"].get<float>();
            if (!(scale > 1.0e-6f) || scale > 1000.f)
            {
                return errResult(request, "scale_invalid");
            }
            scalePtr = &scale;
        }
        nlohmann::json imported;
        std::string error;
        bool restoreMaterials = false;
        if (params.contains("restoreMaterials"))
        {
            const nlohmann::json& restore = params["restoreMaterials"];
            if (restore.is_boolean())
            {
                restoreMaterials = restore.get<bool>();
            }
            else if (restore.is_number())
            {
                restoreMaterials = restore.get<float>() >= 0.5f;
            }
            else
            {
                return errResult(request, "restore_materials_invalid");
            }
        }
        const bool* coloursPtr = nullptr;
        bool colours = true;
        if (params.contains("vertexColors"))
        {
            if (!params["vertexColors"].is_boolean())
            {
                return errResult(request, "vertex_colors_invalid");
            }
            colours = params["vertexColors"].get<bool>();
            coloursPtr = &colours;
        }
        m_virtualRecookError.clear();
        if (!reimportLibraryAsset(id, scalePtr, imported, error, restoreMaterials, coloursPtr))
        {
            return errResult(request, error.empty() ? "reimport_failed" : error);
        }
        // A mesh says whether it still has its virtualized form, and why not when the cook
        // of the reimported mesh failed: it is then drawn whole.
        if (const LibraryAsset* reimported = m_library.findOfType(id, "mesh"); reimported && imported.is_object())
        {
            imported["virtual"] = reimported->virtualGeometry;
            if (!m_virtualRecookError.empty())
            {
                imported["virtualError"] = m_virtualRecookError;
            }
        }
        return okResult(request, std::move(imported));
    }

    if (type == "create_material")
    {
        const std::string id = params.value("id", "");
        const std::string albedo = params.value("albedoTexture", params.value("albedo", ""));
        const std::string shader = params.value("shader", "");
        const std::string normal = params.value("normalTexture", params.value("normal", ""));
        const nlohmann::json* emissionJson = nullptr;
        if (params.contains("emission"))
        {
            emissionJson = &params["emission"];
        }
        else if (params.contains("emissive"))
        {
            emissionJson = &params["emissive"];
        }
        if (emissionJson && emissionJson->is_string())
        {
            return errResult(request, "emission_texture_unsupported");
        }
        float emissionRgb[3] = {};
        const float* emissionPtr = nullptr;
        if (emissionJson)
        {
            mh::vector3 emission{};
            if (!parseColor3(*emissionJson, emission))
            {
                return errResult(request, "bad_emission");
            }
            emissionRgb[0] = emission.x;
            emissionRgb[1] = emission.y;
            emissionRgb[2] = emission.z;
            emissionPtr = emissionRgb;
        }
        bool hasIntensity = false;
        float intensity = 1.f;
        if (params.contains("emissionIntensity") || params.contains("emissiveIntensity"))
        {
            const nlohmann::json& intensityJson = params.contains("emissionIntensity")
                                                      ? params["emissionIntensity"]
                                                      : params["emissiveIntensity"];
            if (!intensityJson.is_number())
            {
                return errResult(request, "emission_intensity_invalid");
            }
            intensity = intensityJson.get<float>();
            hasIntensity = true;
        }
        bool hasTransparent = false;
        bool transparent = false;
        bool hasOpacity = false;
        float opacity = 1.f;
        const std::string surfaceError =
            readMaterialSurface(params, hasTransparent, transparent, hasOpacity, opacity);
        if (!surfaceError.empty())
        {
            return errResult(request, surfaceError);
        }
        bool hasCutout = false;
        bool cutout = false;
        bool hasCutoff = false;
        float alphaCutoff = 0.5f;
        bool hasDoubleSided = false;
        bool doubleSided = false;
        const std::string flagError =
            readMaterialFlags(params, hasCutout, cutout, hasCutoff, alphaCutoff, hasDoubleSided, doubleSided);
        if (!flagError.empty())
        {
            return errResult(request, flagError);
        }
        nlohmann::json created;
        std::string error;
        if (!createLibraryMaterial(
                id,
                shader,
                albedo,
                normal,
                emissionPtr,
                emissionPtr != nullptr || hasIntensity,
                intensity,
                created,
                error,
                hasTransparent ? &transparent : nullptr,
                hasOpacity ? &opacity : nullptr,
                hasCutout ? &cutout : nullptr,
                hasCutoff ? &alphaCutoff : nullptr,
                hasDoubleSided ? &doubleSided : nullptr))
        {
            return errResult(request, error.empty() ? "create_failed" : error);
        }
        return okResult(request, std::move(created));
    }

    if (type == "set_library_material")
    {
        const std::string id = params.value("id", "");
        bool hasTransparent = false;
        bool transparent = false;
        bool hasOpacity = false;
        float opacity = 1.f;
        const std::string surfaceError =
            readMaterialSurface(params, hasTransparent, transparent, hasOpacity, opacity);
        if (!surfaceError.empty())
        {
            return errResult(request, surfaceError);
        }
        bool hasCutout = false;
        bool cutout = false;
        bool hasCutoff = false;
        float alphaCutoff = 0.5f;
        bool hasDoubleSided = false;
        bool doubleSided = false;
        const std::string flagError =
            readMaterialFlags(params, hasCutout, cutout, hasCutoff, alphaCutoff, hasDoubleSided, doubleSided);
        if (!flagError.empty())
        {
            return errResult(request, flagError);
        }
        nlohmann::json updated;
        std::string error;
        if (!setLibraryMaterial(
                id,
                hasTransparent ? &transparent : nullptr,
                hasOpacity ? &opacity : nullptr,
                updated,
                error,
                hasCutout ? &cutout : nullptr,
                hasCutoff ? &alphaCutoff : nullptr,
                hasDoubleSided ? &doubleSided : nullptr))
        {
            return errResult(request, error.empty() ? "update_failed" : error);
        }
        return okResult(request, std::move(updated));
    }

    if (type == "set_material_shader")
    {
        const std::string id = params.value("id", "");
        std::string shader = params.value("shader", "");
        if (shader.empty())
        {
            shader = params.value("style", "");
        }
        nlohmann::json updated;
        std::string error;
        if (!setLibraryMaterialShader(id, shader, updated, error))
        {
            return errResult(request, error.empty() ? "shader_failed" : error);
        }
        return okResult(request, std::move(updated));
    }

    if (type == "set_material_texture")
    {
        const std::string id = params.value("id", "");
        const std::string slot = params.value("slot", "");
        if (!params.contains("textureId") && !params.contains("texture"))
        {
            return errResult(request, "texture_required");
        }
        const std::string textureId = params.value("textureId", params.value("texture", ""));
        nlohmann::json updated;
        std::string error;
        if (!setLibraryMaterialTexture(id, slot, textureId, updated, error))
        {
            return errResult(request, error.empty() ? "texture_failed" : error);
        }
        return okResult(request, std::move(updated));
    }

    if (type == "set_visual_style")
    {
        if (m_prefabEdit)
        {
            return errResult(request, "prefab_edit_active");
        }
        const std::string styleId = params.value("style", params.value("id", ""));
        if (styleId.empty())
        {
            return errResult(request, "style_required");
        }
        bool matched = false;
        mh::VisualStyleId style = mh::VisualStyleId::Default;
        for (int i = 0; i < mh::kVisualStyleCount; ++i)
        {
            const auto candidate = static_cast<mh::VisualStyleId>(i);
            if (styleId == mh::visualStyleJsonId(candidate))
            {
                style = candidate;
                matched = true;
                break;
            }
        }
        if (!matched)
        {
            return errResult(request, "style_invalid");
        }
        // The style is the open scene's: project.json and the other scenes keep theirs.
        scene().setVisualStyle(style);
        renderer().setVisualStyle(style);
        setStatus(std::string("Visual style: ") + mh::visualStyleDisplayName(style) + " (save the scene for the Game)", 4.0);
        return okResult(
            request,
            {{"style", mh::visualStyleJsonId(style)}, {"name", mh::visualStyleDisplayName(style)}});
    }

    if (type == "set_scene_settings" || type == "set_environment")
    {
        if (m_prefabEdit)
        {
            return errResult(request, "prefab_edit_active");
        }
        // The scene's own UI document. A file that is not there yet starts empty and is written
        // with the scene. Done first and alone, since it changes what the UI tools work on.
        if (params.contains("uiFile"))
        {
            if (!params["uiFile"].is_string() || params["uiFile"].get<std::string>().empty())
            {
                return errResult(request, "bad_ui_file");
            }
            const std::string uiFile = params["uiFile"].get<std::string>();
            std::filesystem::path resolved;
            std::string pathError;
            if (!resolveUnderContent(scene().sourcePath().parent_path(), uiFile, resolved, pathError))
            {
                return errResult(request, pathError);
            }
            std::error_code missing;
            scene().setUiFile(uiFile);
            if (std::filesystem::exists(resolved, missing))
            {
                adoptSceneUi();
            }
            else
            {
                teardownUiPreview();
                m_uiDocument.name = "scene";
                m_uiDocument.widgets.clear();
                m_uiDocument.atlases.clear();
                m_uiDocument.clearRuntime();
                m_uiDocumentOpen = true;
                m_uiDocumentPath = uiFile;
                m_uiDocumentDiskDirty = true;
                markUiPreviewDirty();
            }
            return okResult(request, {{"uiFile", scene().uiFile()}, {"created", !std::filesystem::exists(resolved, missing)}});
        }
        const bool hasAmbient = params.contains("ambient");
        const bool hasPhysics = params.contains("physicsEnabled");
        const nlohmann::json* backgroundJson = nullptr;
        if (params.contains("background"))
        {
            backgroundJson = &params["background"];
        }
        else if (params.contains("backgroundColor"))
        {
            backgroundJson = &params["backgroundColor"];
        }
        else if (params.contains("sky") && !params["sky"].is_object())
        {
            // A colour here is the older spelling of background. An object is the scene sky.
            backgroundJson = &params["sky"];
        }
        else if (params.contains("skyColor"))
        {
            backgroundJson = &params["skyColor"];
        }
        const bool hasFog = params.contains("fog") || params.contains("fogColor") ||
                            params.contains("fogDensity") || params.contains("fogEnabled");
        const bool hasSky = params.contains("sky") && params["sky"].is_object();
        const bool hasSoftToon = params.contains("softToon");
        const bool hasWatercolor = params.contains("watercolor");
        const bool hasPencil = params.contains("pencil");
        const bool hasComic = params.contains("comic");
        const bool hasToon = params.contains("toon");
        const bool hasGrade = params.contains("grade");
        const bool hasDisney = params.contains("disney");
        const bool hasShafts = params.contains("lightShafts");
        const bool hasVirtualMemory = params.contains("virtualGeometryMemory");
        const bool hasVirtualMeshOcclusion = params.contains("virtualGeometryMeshOcclusion");
        const bool hasRubbleSolid = params.contains("rubbleSolid");
        const bool hasRubbleLayer = params.contains("rubbleLayer");
        const bool hasRubbleFloors = params.contains("rubbleFloors");
        if (!hasAmbient && !hasPhysics && !backgroundJson && !hasFog && !hasSky && !hasSoftToon && !hasWatercolor &&
            !hasPencil && !hasComic && !hasToon && !hasGrade && !hasDisney && !hasShafts && !hasVirtualMemory &&
            !hasVirtualMeshOcclusion && !hasRubbleSolid && !hasRubbleLayer && !hasRubbleFloors)
        {
            return errResult(request, "settings_required");
        }
        if (hasRubbleFloors && !params["rubbleFloors"].is_boolean())
        {
            return errResult(request, "bad_rubble_floors");
        }
        if (hasRubbleSolid && !params["rubbleSolid"].is_boolean())
        {
            return errResult(request, "bad_rubble_solid");
        }
        // One layer, by its name or its number, as a collider's.
        std::uint32_t rubbleLayer = scene().rubbleLayer();
        if (hasRubbleLayer &&
            (!parseLayerMask(params["rubbleLayer"], rubbleLayer) || std::string(layerMaskName(rubbleLayer)) == "Custom"))
        {
            return errResult(request, "bad_rubble_layer");
        }
        if (hasVirtualMeshOcclusion && !params["virtualGeometryMeshOcclusion"].is_boolean())
        {
            return errResult(request, "bad_virtual_geometry_mesh_occlusion");
        }
        if (hasVirtualMemory && !params["virtualGeometryMemory"].is_number())
        {
            return errResult(request, "bad_virtual_geometry_memory");
        }

        mh::vector3 ambient{};
        if (hasAmbient && !parseColor3(params["ambient"], ambient))
        {
            return errResult(request, "bad_ambient");
        }
        if (hasPhysics && !params["physicsEnabled"].is_boolean())
        {
            return errResult(request, "physics_invalid");
        }
        mh::vector3 background{};
        if (backgroundJson && !parseColor3(*backgroundJson, background))
        {
            return errResult(request, "bad_background");
        }
        // Every field of sky is optional and is checked before anything is written.
        mh::SkySettings sky = scene().lighting().sky;
        if (hasSky)
        {
            const nlohmann::json& skyJson = params["sky"];
            if (skyJson.contains("enabled"))
            {
                if (!skyJson["enabled"].is_boolean())
                {
                    return errResult(request, "bad_sky");
                }
                sky.enabled = skyJson["enabled"].get<bool>();
            }
            if (skyJson.contains("occlusion"))
            {
                if (!skyJson["occlusion"].is_boolean())
                {
                    return errResult(request, "bad_sky");
                }
                sky.occlusion = skyJson["occlusion"].get<bool>();
            }
            const std::pair<const char*, mh::vector3*> skyColors[] = {
                {"zenith", &sky.zenith}, {"horizon", &sky.horizon}, {"ground", &sky.ground}};
            for (const auto& entry : skyColors)
            {
                if (skyJson.contains(entry.first) && !parseColor3(skyJson[entry.first], *entry.second))
                {
                    return errResult(request, "bad_sky");
                }
            }
            const std::pair<const char*, float*> skyNumbers[] = {
                {"intensity", &sky.intensity},
                {"ambientIntensity", &sky.ambientIntensity},
                {"sunSize", &sky.sunSize}};
            for (const auto& entry : skyNumbers)
            {
                if (!skyJson.contains(entry.first))
                {
                    continue;
                }
                if (!skyJson[entry.first].is_number())
                {
                    return errResult(request, "bad_sky");
                }
                *entry.second = skyJson[entry.first].get<float>();
            }
            sky.intensity = std::max(0.f, sky.intensity);
            sky.ambientIntensity = std::max(0.f, sky.ambientIntensity);
            sky.sunSize = std::clamp(sky.sunSize, 0.f, 45.f);
        }
        // The sky's picture (SkyImage.h): panorama, faces by their slot names, rotation.
        // An empty string clears a name. Checked before anything is written, like the rest.
        mh::SkyImageSettings skyImage = scene().lighting().skyImage;
        if (hasSky)
        {
            const nlohmann::json& skyJson = params["sky"];
            if (skyJson.contains("panorama"))
            {
                if (!skyJson["panorama"].is_string())
                {
                    return errResult(request, "bad_sky");
                }
                skyImage.panorama = skyJson["panorama"].get<std::string>();
            }
            if (skyJson.contains("faces"))
            {
                const nlohmann::json& facesJson = skyJson["faces"];
                if (!facesJson.is_object())
                {
                    return errResult(request, "bad_sky");
                }
                for (auto it = facesJson.begin(); it != facesJson.end(); ++it)
                {
                    int slot = -1;
                    for (int face = 0; face < mh::kSkyFaceCount; ++face)
                    {
                        if (it.key() == mh::skyFaceName(face))
                        {
                            slot = face;
                        }
                    }
                    if (slot < 0 || !it.value().is_string())
                    {
                        return errResult(request, "bad_sky");
                    }
                    skyImage.faces[slot] = it.value().get<std::string>();
                }
            }
            if (skyJson.contains("rotation"))
            {
                if (!skyJson["rotation"].is_number() || !std::isfinite(skyJson["rotation"].get<float>()))
                {
                    return errResult(request, "bad_sky");
                }
                skyImage.rotation = skyJson["rotation"].get<float>();
            }
        }
        // The Soft toon style's settings: every field optional, all checked before any is written.
        mh::SoftToonSettings softToon = scene().lighting().softToon;
        if (hasSoftToon)
        {
            const nlohmann::json& toonJson = params["softToon"];
            if (!toonJson.is_object())
            {
                return errResult(request, "bad_soft_toon");
            }
            if (toonJson.contains("shade") && !parseColor3(toonJson["shade"], softToon.shade))
            {
                return errResult(request, "bad_soft_toon");
            }
            if (toonJson.contains("ink") && !parseColor3(toonJson["ink"], softToon.ink))
            {
                return errResult(request, "bad_soft_toon");
            }
            const std::pair<const char*, float*> toonNumbers[] = {
                {"threshold", &softToon.threshold},
                {"edge", &softToon.edge},
                {"rim", &softToon.rim},
                {"line", &softToon.line}};
            for (const auto& entry : toonNumbers)
            {
                if (!toonJson.contains(entry.first))
                {
                    continue;
                }
                if (!toonJson[entry.first].is_number())
                {
                    return errResult(request, "bad_soft_toon");
                }
                *entry.second = toonJson[entry.first].get<float>();
            }
            softToon = mh::sanitizeSoftToon(softToon);
        }
        // The Watercolor comic style's settings: every field optional, all checked before any is written.
        mh::WatercolorSettings watercolor = scene().lighting().watercolor;
        if (hasWatercolor)
        {
            const nlohmann::json& watercolorJson = params["watercolor"];
            if (!watercolorJson.is_object())
            {
                return errResult(request, "bad_watercolor");
            }
            if (watercolorJson.contains("surface") &&
                (!watercolorJson["surface"].is_string() ||
                 !mh::watercolorSurfaceFromId(
                     watercolorJson["surface"].get<std::string>().c_str(), watercolor.surface)))
            {
                return errResult(request, "bad_watercolor");
            }
            if (watercolorJson.contains("shade") && !parseColor3(watercolorJson["shade"], watercolor.shade))
            {
                return errResult(request, "bad_watercolor");
            }
            if (watercolorJson.contains("ink") && !parseColor3(watercolorJson["ink"], watercolor.ink))
            {
                return errResult(request, "bad_watercolor");
            }
            const std::pair<const char*, float*> watercolorNumbers[] = {
                {"vignette", &watercolor.vignette},
                {"hatchInterval", &watercolor.hatchInterval},
                {"fadeDistance", &watercolor.fadeDistance},
                {"hatch", &watercolor.hatch},
                {"line", &watercolor.line},
                {"boil", &watercolor.boil},
                {"paperInterval", &watercolor.paperInterval}};
            for (const auto& entry : watercolorNumbers)
            {
                if (!watercolorJson.contains(entry.first))
                {
                    continue;
                }
                if (!watercolorJson[entry.first].is_number())
                {
                    return errResult(request, "bad_watercolor");
                }
                *entry.second = watercolorJson[entry.first].get<float>();
            }
            watercolor = mh::sanitizeWatercolor(watercolor);
        }
        // The Pencil comic style's settings: every field optional, all checked before any is written.
        mh::PencilSettings pencil = scene().lighting().pencil;
        if (hasPencil)
        {
            const nlohmann::json& pencilJson = params["pencil"];
            if (!pencilJson.is_object())
            {
                return errResult(request, "bad_pencil");
            }
            if (pencilJson.contains("surface") &&
                (!pencilJson["surface"].is_string() ||
                 !mh::watercolorSurfaceFromId(pencilJson["surface"].get<std::string>().c_str(), pencil.surface)))
            {
                return errResult(request, "bad_pencil");
            }
            if (pencilJson.contains("shade") && !parseColor3(pencilJson["shade"], pencil.shade))
            {
                return errResult(request, "bad_pencil");
            }
            if (pencilJson.contains("ink") && !parseColor3(pencilJson["ink"], pencil.ink))
            {
                return errResult(request, "bad_pencil");
            }
            if (pencilJson.contains("tones"))
            {
                if (!pencilJson["tones"].is_number())
                {
                    return errResult(request, "bad_pencil");
                }
                pencil.tones = static_cast<int>(pencilJson["tones"].get<float>());
            }
            const std::pair<const char*, float*> pencilNumbers[] = {
                {"line", &pencil.line},
                {"boil", &pencil.boil},
                {"redrawInterval", &pencil.redrawInterval},
                {"fadeDistance", &pencil.fadeDistance},
                {"clouds", &pencil.clouds}};
            for (const auto& entry : pencilNumbers)
            {
                if (!pencilJson.contains(entry.first))
                {
                    continue;
                }
                if (!pencilJson[entry.first].is_number())
                {
                    return errResult(request, "bad_pencil");
                }
                *entry.second = pencilJson[entry.first].get<float>();
            }
            pencil = mh::sanitizePencil(pencil);
        }
        // The Comic styles' settings: every field optional, all checked before any is written.
        mh::ComicSettings comic = scene().lighting().comic;
        if (hasComic)
        {
            const nlohmann::json& comicJson = params["comic"];
            if (!comicJson.is_object())
            {
                return errResult(request, "bad_comic");
            }
            if (comicJson.contains("shade") && !parseColor3(comicJson["shade"], comic.shade))
            {
                return errResult(request, "bad_comic");
            }
            if (comicJson.contains("ink") && !parseColor3(comicJson["ink"], comic.ink))
            {
                return errResult(request, "bad_comic");
            }
            const std::pair<const char*, float*> comicNumbers[] = {
                {"threshold", &comic.threshold},
                {"line", &comic.line},
                {"detail", &comic.detail},
                {"highlight", &comic.highlight},
                {"highlightSize", &comic.highlightSize},
                {"inkFadeStart", &comic.inkFadeStart},
                {"inkFadeEnd", &comic.inkFadeEnd},
                {"halftone", &comic.halftone},
                {"halftoneSize", &comic.halftoneSize}};
            for (const auto& entry : comicNumbers)
            {
                if (!comicJson.contains(entry.first))
                {
                    continue;
                }
                if (!comicJson[entry.first].is_number())
                {
                    return errResult(request, "bad_comic");
                }
                *entry.second = comicJson[entry.first].get<float>();
            }
            if (comicJson.contains("lineRelative"))
            {
                if (!comicJson["lineRelative"].is_boolean())
                {
                    return errResult(request, "bad_comic");
                }
                comic.lineRelative = comicJson["lineRelative"].get<bool>();
            }
            comic = mh::sanitizeComic(comic);
        }
        // The Toon style's settings: every field optional, all checked before any is written.
        mh::ToonSettings toon = scene().lighting().toon;
        if (hasToon)
        {
            const nlohmann::json& toonJson = params["toon"];
            if (!toonJson.is_object())
            {
                return errResult(request, "bad_toon");
            }
            if (toonJson.contains("shade") && !parseColor3(toonJson["shade"], toon.shade))
            {
                return errResult(request, "bad_toon");
            }
            const std::pair<const char*, float*> toonNumbers[] = {
                {"litThreshold", &toon.litThreshold},
                {"midThreshold", &toon.midThreshold},
                {"midTone", &toon.midTone},
                {"brightness", &toon.brightness},
                {"highlight", &toon.highlight},
                {"rim", &toon.rim},
                {"highlightSize", &toon.highlightSize},
                {"rimWidth", &toon.rimWidth}};
            for (const auto& entry : toonNumbers)
            {
                if (!toonJson.contains(entry.first))
                {
                    continue;
                }
                if (!toonJson[entry.first].is_number())
                {
                    return errResult(request, "bad_toon");
                }
                *entry.second = toonJson[entry.first].get<float>();
            }
            toon = mh::sanitizeToon(toon);
        }
        // The Disney style's own: indirectBounces 0..4 (more is 4; 0 draws no indirect light),
        // or null for none, so the scene takes the project's graphics.indirectBounces again.
        int indirectBounces = scene().indirectBounces();
        if (hasDisney)
        {
            const nlohmann::json& disneyJson = params["disney"];
            if (!disneyJson.is_object())
            {
                return errResult(request, "bad_disney");
            }
            if (disneyJson.contains("indirectBounces"))
            {
                const nlohmann::json& value = disneyJson["indirectBounces"];
                if (value.is_null())
                {
                    indirectBounces = -1;
                }
                else
                {
                    if (!value.is_number())
                    {
                        return errResult(request, "bad_disney");
                    }
                    const double raw = value.get<double>();
                    if (!std::isfinite(raw) || raw < 0.0)
                    {
                        return errResult(request, "bad_disney");
                    }
                    const int rounded = static_cast<int>(raw + 0.5);
                    indirectBounces = mh::clampIndirectBounces(rounded);
                }
            }
        }
        // The scene's fog (Fog.h): an object with every field optional, or the flat keys
        // fogEnabled, fogColor and fogDensity. All checked before anything is written.
        mh::FogSettings fog = scene().lighting().fog;
        if (hasFog)
        {
            if (params.contains("fog"))
            {
                const nlohmann::json& fogJson = params["fog"];
                if (!fogJson.is_object())
                {
                    return errResult(request, "bad_fog");
                }
                const std::pair<const char*, bool*> fogFlags[] = {
                    {"enabled", &fog.enabled}, {"skyColor", &fog.skyColor}};
                for (const auto& entry : fogFlags)
                {
                    if (!fogJson.contains(entry.first))
                    {
                        continue;
                    }
                    if (!fogJson[entry.first].is_boolean())
                    {
                        return errResult(request, "bad_fog");
                    }
                    *entry.second = fogJson[entry.first].get<bool>();
                }
                if (fogJson.contains("mode") &&
                    (!fogJson["mode"].is_string() ||
                     !mh::fogModeFromId(fogJson["mode"].get<std::string>().c_str(), fog.mode)))
                {
                    return errResult(request, "bad_fog");
                }
                if (fogJson.contains("color") && !parseColor3(fogJson["color"], fog.color))
                {
                    return errResult(request, "bad_fog");
                }
                const std::pair<const char*, float*> fogNumbers[] = {
                    {"density", &fog.density},
                    {"start", &fog.start},
                    {"end", &fog.end},
                    {"height", &fog.height},
                    {"heightFalloff", &fog.heightFalloff},
                    {"maxOpacity", &fog.maxOpacity},
                    {"sunGlow", &fog.sunGlow},
                    {"sunGlowFocus", &fog.sunGlowFocus},
                    {"shadow", &fog.shadow},
                    {"lightGlow", &fog.lightGlow}};
                for (const auto& entry : fogNumbers)
                {
                    if (!fogJson.contains(entry.first))
                    {
                        continue;
                    }
                    if (!fogJson[entry.first].is_number() || !std::isfinite(fogJson[entry.first].get<float>()))
                    {
                        return errResult(request, "bad_fog");
                    }
                    *entry.second = fogJson[entry.first].get<float>();
                }
            }
            if (params.contains("fogEnabled"))
            {
                if (!params["fogEnabled"].is_boolean())
                {
                    return errResult(request, "bad_fog");
                }
                fog.enabled = params["fogEnabled"].get<bool>();
            }
            if (params.contains("fogColor") && !parseColor3(params["fogColor"], fog.color))
            {
                return errResult(request, "bad_fog");
            }
            if (params.contains("fogDensity"))
            {
                if (!params["fogDensity"].is_number() || !std::isfinite(params["fogDensity"].get<float>()))
                {
                    return errResult(request, "bad_fog");
                }
                fog.density = params["fogDensity"].get<float>();
            }
            fog = mh::sanitizeFog(fog);
        }
        // The sun's light shafts (LightShafts.h): an object with every field optional, checked
        // before anything is written.
        mh::LightShaftSettings shafts = scene().lighting().lightShafts;
        if (hasShafts)
        {
            const nlohmann::json& shaftsJson = params["lightShafts"];
            if (!shaftsJson.is_object())
            {
                return errResult(request, "bad_light_shafts");
            }
            if (shaftsJson.contains("enabled"))
            {
                if (!shaftsJson["enabled"].is_boolean())
                {
                    return errResult(request, "bad_light_shafts");
                }
                shafts.enabled = shaftsJson["enabled"].get<bool>();
            }
            const std::pair<const char*, float*> shaftNumbers[] = {
                {"intensity", &shafts.intensity},
                {"density", &shafts.density},
                {"distance", &shafts.distance},
                {"anisotropy", &shafts.anisotropy}};
            for (const auto& entry : shaftNumbers)
            {
                if (!shaftsJson.contains(entry.first))
                {
                    continue;
                }
                if (!shaftsJson[entry.first].is_number() || !std::isfinite(shaftsJson[entry.first].get<float>()))
                {
                    return errResult(request, "bad_light_shafts");
                }
                *entry.second = shaftsJson[entry.first].get<float>();
            }
            shafts = mh::sanitizeLightShafts(shafts);
        }
        // The scene's colour grade: a table of the project and how much of it shows. The
        // file is read here, so a wrong one is refused and not left for the frame to log.
        mh::ColorGradeSettings grade = scene().lighting().grade;
        // And the second table it crosses to (ColorGrade.h): blendLut and blend.
        mh::ColorGradeBlend gradeBlend = scene().gradeBlend();
        if (hasGrade)
        {
            const nlohmann::json& gradeJson = params["grade"];
            if (!gradeJson.is_object())
            {
                return errResult(request, "bad_grade");
            }
            const std::pair<const char*, std::string*> files[] = {{"lut", &grade.lut}, {"blendLut", &gradeBlend.lut}};
            for (const auto& entry : files)
            {
                if (!gradeJson.contains(entry.first))
                {
                    continue;
                }
                if (!gradeJson[entry.first].is_string())
                {
                    return errResult(request, "bad_grade");
                }
                *entry.second = gradeJson[entry.first].get<std::string>();
            }
            const std::pair<const char*, float*> amounts[] = {{"strength", &grade.strength}, {"blend", &gradeBlend.amount}};
            for (const auto& entry : amounts)
            {
                if (!gradeJson.contains(entry.first))
                {
                    continue;
                }
                if (!gradeJson[entry.first].is_number())
                {
                    return errResult(request, "bad_grade");
                }
                *entry.second = mh::clampGradeStrength(gradeJson[entry.first].get<float>());
            }
            for (const std::string* named : {&grade.lut, &gradeBlend.lut})
            {
                if (named->empty())
                {
                    continue;
                }
                std::filesystem::path file = mh::pathFromUtf8(*named);
                if (file.is_relative())
                {
                    file = scene().sourcePath().parent_path() / file;
                }
                mh::Image strip;
                if (!mh::loadImage(file, strip, mh::ColorSpace::Linear))
                {
                    return errResult(request, "grade_lut_missing");
                }
                if (mh::gradeLutLattice(strip.width, strip.height) == 0)
                {
                    return errResult(request, "grade_lut_not_a_strip");
                }
            }
        }
        mh::Camera* camera = backgroundJson ? scene().camera() : nullptr;
        if (backgroundJson && !camera && !hasAmbient && !hasPhysics && !hasSky && !hasSoftToon && !hasWatercolor &&
            !hasPencil && !hasGrade && !hasFog)
        {
            return errResult(request, "background_no_camera");
        }

        nlohmann::json result = nlohmann::json::object();
        if (hasAmbient)
        {
            scene().lighting().ambient = ambient;
            renderer().setAmbient(ambient);
        }
        if (hasSky)
        {
            const bool samePicture = scene().lighting().skyImage.key() == skyImage.key();
            scene().lighting().sky = sky;
            scene().lighting().skyImage = skyImage;
            renderer().setSky(sky);
            if (samePicture && (params["sky"].contains("panorama") || params["sky"].contains("faces")))
            {
                // Named again: the files may have been painted over since they were read.
                scene().reloadSkyImage(renderer());
            }
        }
        if (hasSoftToon)
        {
            scene().lighting().softToon = softToon;
            renderer().setSoftToon(softToon);
        }
        if (hasWatercolor)
        {
            scene().lighting().watercolor = watercolor;
            renderer().setWatercolor(watercolor);
        }
        if (hasPencil)
        {
            scene().lighting().pencil = pencil;
            renderer().setPencil(pencil);
        }
        if (hasComic)
        {
            scene().lighting().comic = comic;
            renderer().setComic(comic);
        }
        if (hasToon)
        {
            scene().lighting().toon = toon;
            renderer().setToon(toon);
        }
        if (hasDisney)
        {
            // The scene hands it to the renderer every frame.
            scene().setIndirectBounces(indirectBounces);
        }
        if (hasVirtualMemory)
        {
            // In megabytes; the scene keeps it between 8 and 160.
            const double megabytes = params["virtualGeometryMemory"].get<double>();
            scene().setVirtualGeometryMemory(megabytes > 0.0 ? static_cast<std::size_t>(std::min(megabytes, 4096.0) + 0.5) : 0);
        }
        if (hasVirtualMeshOcclusion)
        {
            scene().setVirtualGeometryMeshOcclusion(params["virtualGeometryMeshOcclusion"].get<bool>());
        }
        if (hasRubbleLayer)
        {
            scene().setRubbleLayer(rubbleLayer);
        }
        if (hasRubbleSolid)
        {
            scene().setRubbleSolid(params["rubbleSolid"].get<bool>());
        }
        if (hasRubbleFloors)
        {
            scene().setRubbleFloors(params["rubbleFloors"].get<bool>());
        }
        if (hasGrade)
        {
            scene().lighting().grade = grade;
            scene().gradeBlend() = gradeBlend;
            // The files may have changed since the scene last read them.
            scene().reloadGradeTextures();
        }
        if (hasPhysics)
        {
            scene().setPhysicsEnabled(params["physicsEnabled"].get<bool>());
        }
        if (backgroundJson)
        {
            if (!camera)
            {
                result["background"] = "no_camera";
            }
            else
            {
                camera->setBackground(background);
                renderer().setClearColor(background);
                result["background"] = vec3Json(camera->background());
            }
        }
        if (hasFog)
        {
            scene().lighting().fog = fog;
            renderer().setFog(fog);
        }
        if (hasShafts)
        {
            scene().lighting().lightShafts = shafts;
            renderer().setLightShafts(shafts);
        }
        {
            const mh::LightShaftSettings& live = scene().lighting().lightShafts;
            result["lightShafts"] = {
                {"enabled", live.enabled},
                {"intensity", live.intensity},
                {"density", live.density},
                {"distance", live.distance},
                {"anisotropy", live.anisotropy}};
        }
        {
            const mh::FogSettings& live = scene().lighting().fog;
            nlohmann::json fogOut = nlohmann::json::object();
            fogOut["enabled"] = live.enabled;
            fogOut["mode"] = mh::fogModeId(live.mode);
            fogOut["color"] = vec3Json(live.color);
            fogOut["skyColor"] = live.skyColor;
            fogOut["density"] = live.density;
            fogOut["start"] = live.start;
            fogOut["end"] = live.end;
            fogOut["height"] = live.height;
            fogOut["heightFalloff"] = live.heightFalloff;
            fogOut["maxOpacity"] = live.maxOpacity;
            fogOut["sunGlow"] = live.sunGlow;
            fogOut["sunGlowFocus"] = live.sunGlowFocus;
            fogOut["shadow"] = live.shadow;
            fogOut["lightGlow"] = live.lightGlow;
            result["fog"] = fogOut;
        }
        result["physicsEnabled"] = scene().physicsEnabled();
        result["virtualGeometryMemory"] = scene().virtualGeometryMemory();
        result["virtualGeometryMeshOcclusion"] = scene().virtualGeometryMeshOcclusion();
        result["rubbleSolid"] = scene().rubbleSolid();
        result["rubbleLayer"] = layerMaskName(scene().rubbleLayer());
        result["rubbleFloors"] = scene().rubbleFloors();
        result["ambient"] = vec3Json(scene().lighting().ambient);
        {
            const mh::SkySettings& live = scene().lighting().sky;
            nlohmann::json skyOut = nlohmann::json::object();
            skyOut["enabled"] = live.enabled;
            skyOut["zenith"] = vec3Json(live.zenith);
            skyOut["horizon"] = vec3Json(live.horizon);
            skyOut["ground"] = vec3Json(live.ground);
            skyOut["intensity"] = live.intensity;
            skyOut["ambientIntensity"] = live.ambientIntensity;
            skyOut["sunSize"] = live.sunSize;
            skyOut["occlusion"] = live.occlusion;
            const mh::SkyImageSettings& picture = scene().lighting().skyImage;
            skyOut["panorama"] = picture.panorama;
            nlohmann::json facesOut = nlohmann::json::object();
            for (int face = 0; face < mh::kSkyFaceCount; ++face)
            {
                facesOut[mh::skyFaceName(face)] = picture.faces[face];
            }
            skyOut["faces"] = facesOut;
            skyOut["rotation"] = picture.rotation;
            // The cube is built on the next frame the editor draws; this is the last one's.
            skyOut["pictureSize"] = scene().skyImageSize();
            result["sky"] = skyOut;
        }
        {
            const mh::SoftToonSettings& live = scene().lighting().softToon;
            nlohmann::json toonOut = nlohmann::json::object();
            toonOut["shade"] = vec3Json(live.shade);
            toonOut["threshold"] = live.threshold;
            toonOut["edge"] = live.edge;
            toonOut["rim"] = live.rim;
            toonOut["ink"] = vec3Json(live.ink);
            toonOut["line"] = live.line;
            result["softToon"] = toonOut;
        }
        {
            const mh::WatercolorSettings& live = scene().lighting().watercolor;
            nlohmann::json watercolorOut = nlohmann::json::object();
            watercolorOut["vignette"] = live.vignette;
            watercolorOut["hatchInterval"] = live.hatchInterval;
            watercolorOut["fadeDistance"] = live.fadeDistance;
            watercolorOut["shade"] = vec3Json(live.shade);
            watercolorOut["hatch"] = live.hatch;
            watercolorOut["line"] = live.line;
            watercolorOut["ink"] = vec3Json(live.ink);
            watercolorOut["boil"] = live.boil;
            watercolorOut["paperInterval"] = live.paperInterval;
            watercolorOut["surface"] = mh::watercolorSurfaceId(live.surface);
            result["watercolor"] = watercolorOut;
        }
        {
            const mh::PencilSettings& live = scene().lighting().pencil;
            nlohmann::json pencilOut = nlohmann::json::object();
            pencilOut["tones"] = live.tones;
            pencilOut["shade"] = vec3Json(live.shade);
            pencilOut["line"] = live.line;
            pencilOut["ink"] = vec3Json(live.ink);
            pencilOut["boil"] = live.boil;
            pencilOut["redrawInterval"] = live.redrawInterval;
            pencilOut["fadeDistance"] = live.fadeDistance;
            pencilOut["clouds"] = live.clouds;
            pencilOut["surface"] = mh::watercolorSurfaceId(live.surface);
            result["pencil"] = pencilOut;
        }
        {
            const mh::ComicSettings& live = scene().lighting().comic;
            nlohmann::json comicOut = nlohmann::json::object();
            comicOut["threshold"] = live.threshold;
            comicOut["shade"] = vec3Json(live.shade);
            comicOut["ink"] = vec3Json(live.ink);
            comicOut["line"] = live.line;
            comicOut["detail"] = live.detail;
            comicOut["highlight"] = live.highlight;
            comicOut["lineRelative"] = live.lineRelative;
            comicOut["highlightSize"] = live.highlightSize;
            comicOut["inkFadeStart"] = live.inkFadeStart;
            comicOut["inkFadeEnd"] = live.inkFadeEnd;
            comicOut["halftone"] = live.halftone;
            comicOut["halftoneSize"] = live.halftoneSize;
            result["comic"] = comicOut;
        }
        {
            const mh::ToonSettings& live = scene().lighting().toon;
            nlohmann::json toonOut = nlohmann::json::object();
            toonOut["litThreshold"] = live.litThreshold;
            toonOut["midThreshold"] = live.midThreshold;
            toonOut["midTone"] = live.midTone;
            toonOut["brightness"] = live.brightness;
            toonOut["shade"] = vec3Json(live.shade);
            toonOut["highlight"] = live.highlight;
            toonOut["rim"] = live.rim;
            toonOut["highlightSize"] = live.highlightSize;
            toonOut["rimWidth"] = live.rimWidth;
            result["toon"] = toonOut;
        }
        {
            // indirectBounces is the scene's own (null: none); drawnBounces what the view uses.
            const int projectBounces = mh::clampIndirectBounces(m_library.graphics().indirectBounces);
            nlohmann::json disneyOut = nlohmann::json::object();
            disneyOut["indirectBounces"] =
                scene().indirectBounces() >= 0 ? nlohmann::json(scene().indirectBounces()) : nlohmann::json(nullptr);
            disneyOut["projectIndirectBounces"] = projectBounces;
            disneyOut["drawnBounces"] = scene().indirectBounces() >= 0 ? scene().indirectBounces() : projectBounces;
            result["disney"] = disneyOut;
        }
        {
            const mh::ColorGradeSettings& live = scene().lighting().grade;
            nlohmann::json gradeOut = nlohmann::json::object();
            gradeOut["lut"] = live.lut;
            gradeOut["strength"] = live.strength;
            gradeOut["blendLut"] = scene().gradeBlend().lut;
            gradeOut["blend"] = scene().gradeBlend().amount;
            result["grade"] = gradeOut;
        }
        return okResult(request, std::move(result));
    }

    if (type == "get_mesh_bounds")
    {
        const std::string id = params.value("id", "");
        if (id.empty())
        {
            return errResult(request, "id_required");
        }
        if (!ensureMeshInScene(id))
        {
            return errResult(request, "mesh_not_found");
        }
        mh::Mesh* mesh = scene().mesh(id);
        if (!mesh)
        {
            return errResult(request, "mesh_not_found");
        }
        const mh::Aabb& box = mesh->bounds();
        const mh::vector3 size = box.empty
                                     ? mh::vector3{}
                                     : mh::vector3{box.max.x - box.min.x, box.max.y - box.min.y, box.max.z - box.min.z};
        return okResult(
            request,
            {{"id", id},
             {"min", vec3Json(box.min)},
             {"max", vec3Json(box.max)},
             {"size", vec3Json(size)},
             {"empty", box.empty},
             {"space", "local"}});
    }

    if (type == "set_scene_pool")
    {
        if (m_prefabEdit)
        {
            return errResult(request, "prefab_edit_active");
        }
        if (!params.contains("prefabId") || !params["prefabId"].is_string())
        {
            return errResult(request, "bad_pool");
        }
        const std::string prefabId = params["prefabId"].get<std::string>();
        if (prefabId.empty())
        {
            scene().clearScenePools();
            return okResult(request, {{"prefabId", ""}, {"pools", scene().scenePoolsJson()}});
        }
        if (!params.contains("warm") || !params["warm"].is_number_integer() || !params.contains("limit")
            || !params["limit"].is_number_integer())
        {
            return errResult(request, "bad_pool");
        }
        scene().setScenePool(prefabId, params["warm"].get<int>(), params["limit"].get<int>());
        int warm = 0;
        int limit = 0;
        for (const mh::ScenePoolDesc& desc : scene().scenePools())
        {
            if (desc.prefab == prefabId)
            {
                warm = desc.warm;
                limit = desc.limit;
                break;
            }
        }
        return okResult(
            request,
            {{"prefabId", prefabId},
             {"warm", warm},
             {"limit", limit},
             {"pools", scene().scenePoolsJson()}});
    }

    if (type == "get_project_info")
    {
        // What an agent would otherwise piece together from project.json and the scene files.
        const ProjectGraphics& graphics = m_library.graphics();
        nlohmann::json game = nlohmann::json::object();
        game["renderer"] = graphics.renderer;
        game["width"] = graphics.width;
        game["height"] = graphics.height;
        game["title"] = graphics.title;
        game["antiAliasing"] = graphics.antiAliasing;
        game["renderScale"] = graphics.renderScale;
        game["shadowQuality"] = graphics.shadowQuality;
        game["lod"] = {{"bias", graphics.lod.bias},
                       {"animation", graphics.lod.animation ? "on" : "off"},
                       {"animationDistance", graphics.lod.animationDistance},
                       {"animationStopDistance", graphics.lod.animationStopDistance}};
        game["textureCompression"] = graphics.textureCompression;
        game["compressedUiSheets"] = graphics.compressedUiSheets;
        game["normalMapCompression"] = graphics.normalMapCompression;
        game["maxTextureSize"] = graphics.maxTextureSize;
        game["platforms"] = platformGraphicsAnswer(graphics);
        game["indirectBounces"] = graphics.indirectBounces;
        if (m_library.executablePresent())
        {
            game["executable"] = m_library.executable();
        }
        nlohmann::json counts = nlohmann::json::object();
        for (const auto& asset : m_library.assets())
        {
            const std::string kind = asset.type.empty() ? "other" : asset.type;
            counts[kind] = counts.value(kind, 0) + 1;
        }
        nlohmann::json styles = nlohmann::json::array();
        for (int i = 0; i < mh::kVisualStyleCount; ++i)
        {
            styles.push_back(mh::visualStyleJsonId(static_cast<mh::VisualStyleId>(i)));
        }
        std::string openPath;
        if (!scene().sourcePath().empty())
        {
            openPath = genericUtf8Path(scene().sourcePath());
        }
        const std::filesystem::path projectDir = mh::contentDir();
        return okResult(
            request,
            {{"projectDir", genericUtf8Path(projectDir)},
             {"name", mh::pathToUtf8(projectDir.filename())},
             {"engineDir", genericUtf8Path(engineRepoRoot())},
             {"mcpPort", static_cast<int>(m_mcp.port())},
             {"editorRenderer", renderer().name()},
             {"game", game},
             {"build",
              {{"icon", m_library.buildSettings().windowsIcon},
               {"version", m_library.buildSettings().windowsVersion},
               {"webTitle", m_library.buildSettings().webTitle},
               {"webIcon", m_library.buildSettings().webIcon},
               {"webVersion", m_library.buildSettings().webVersion}}},
             {"scenes", m_library.scenes()},
             {"startupScene", m_library.startupScene()},
             {"sessionScripts", m_library.sessionScripts()},
             {"assetCounts", counts},
             {"visualStyles", styles},
             {"openScene",
              {{"path", openPath},
               {"dirty", mcpSceneDirty()},
               {"prefabEdit", m_prefabEdit},
               {"visualStyle", mh::visualStyleJsonId(scene().visualStyle())}}}});
    }

    if (type == "set_build_settings")
    {
        // The fields of project.json's build block, each one optional: what is not given stays.
        if (m_library.path().empty())
        {
            return errResult(request, "no_project");
        }
        ProjectBuildSettings build = m_library.buildSettings();
        bool any = false;
        const std::pair<const char*, std::string*> icons[] = {
            {"icon", &build.windowsIcon}, {"webIcon", &build.webIcon}};
        for (const auto& [key, target] : icons)
        {
            if (!params.contains(key))
            {
                continue;
            }
            if (!params[key].is_string())
            {
                return errResult(request, std::string(key) + "_invalid: has to be a string");
            }
            std::string iconError;
            if (!normalizeBuildIcon(params[key].get<std::string>(), *target, iconError))
            {
                return errResult(request, std::string(key) + "_invalid: " + iconError);
            }
            any = true;
        }
        const std::pair<const char*, std::string*> texts[] = {
            {"version", &build.windowsVersion},
            {"webTitle", &build.webTitle},
            {"webVersion", &build.webVersion}};
        for (const auto& [key, target] : texts)
        {
            if (!params.contains(key))
            {
                continue;
            }
            if (!params[key].is_string())
            {
                return errResult(request, std::string(key) + "_invalid: has to be a string");
            }
            const std::string text = params[key].get<std::string>();
            bool plain = text.size() <= 127;
            for (unsigned char c : text)
            {
                plain = plain && c >= 32;
            }
            if (!plain)
            {
                return errResult(request, std::string(key) + "_invalid: one line, 127 bytes at most");
            }
            *target = text;
            any = true;
        }
        // What a package does with the textures of materials: the project's limit, and what
        // each platform has of its own (project.json "graphics").
        ProjectGraphics graphics = m_library.graphics();
        bool texturesSet = false;
        if (params.contains("maxTextureSize"))
        {
            if (!params["maxTextureSize"].is_number_integer() || !validMaxTextureSize(params["maxTextureSize"].get<int>()))
            {
                return errResult(request, "maxTextureSize_invalid: 0 for no limit, or a whole number from 16 to 16384");
            }
            graphics.maxTextureSize = params["maxTextureSize"].get<int>();
            texturesSet = true;
        }
        if (params.contains("platforms"))
        {
            if (!params["platforms"].is_object())
            {
                return errResult(request, "platforms_invalid: an object with a platform's name for each key");
            }
            for (auto it = params["platforms"].begin(); it != params["platforms"].end(); ++it)
            {
                const std::string where = "platforms_invalid: " + it.key();
                if (!isGraphicsPlatform(it.key()))
                {
                    return errResult(request, where + " is not a platform: windows, mac, linux or web");
                }
                // null: the platform has nothing of its own any more, of what the editor takes.
                // What project.json has there that it does not take (a key written by hand)
                // is not the editor's to take away, and stays as it was written.
                if (it.value().is_null())
                {
                    const auto had = graphics.platforms.find(it.key());
                    if (had != graphics.platforms.end())
                    {
                        had->second.own.clear();
                        if (had->second.unread.empty())
                        {
                            graphics.platforms.erase(had);
                        }
                    }
                    texturesSet = true;
                    continue;
                }
                if (!it.value().is_object())
                {
                    return errResult(request, where + " has to be an object, or null to clear it");
                }
                // Over what it has, as the engine puts a platform's values over the
                // project's: a value given takes the place of the one there, null takes it
                // out, back to the project's, and window and lod are gone over key by key.
                const auto had = graphics.platforms.find(it.key());
                const std::string own =
                    mergedPlatformGraphics(had != graphics.platforms.end() ? had->second.own : std::string(), it.value().dump());
                std::string refused;
                if (!checkPlatformGraphics(it.key(), own, refused))
                {
                    return errResult(request, where + ": " + refused);
                }
                ProjectPlatformGraphics& kept = graphics.platforms[it.key()];
                kept.own = own == "{}" ? std::string() : own;
                if (kept.own.empty() && kept.unread.empty())
                {
                    graphics.platforms.erase(it.key());
                }
                texturesSet = true;
            }
        }
        if (texturesSet && !graphics.present)
        {
            // Writing the block would also write a renderer and a window the project never chose.
            return errResult(request, "no_graphics_block: save Project Settings > Graphics once first");
        }
        if (!any && !texturesSet)
        {
            return errResult(request, "nothing_to_set");
        }
        const ProjectBuildSettings before = m_library.buildSettings();
        const ProjectGraphics graphicsBefore = m_library.graphics();
        m_library.setBuildSettings(build);
        if (texturesSet)
        {
            m_library.assignGraphics(graphics);
        }
        if (!m_library.save())
        {
            m_library.setBuildSettings(before);
            if (texturesSet)
            {
                m_library.assignGraphics(graphicsBefore);
            }
            return errResult(request, "library_update_failed");
        }
        // The two windows that show these fields.
        m_generalIcon = build.windowsIcon;
        m_generalWebIcon = build.webIcon;
        loadBuildGameForm();
        // What Project Settings > Graphics shows of them: the values this call gave, and no
        // other. What is being edited there and is not saved yet stays as it is.
        if (params.contains("maxTextureSize"))
        {
            m_graphicsMaxTextureSize = graphics.maxTextureSize;
        }
        if (params.contains("platforms"))
        {
            for (auto it = params["platforms"].begin(); it != params["platforms"].end(); ++it)
            {
                if (it.value().is_null())
                {
                    m_graphicsPlatforms.erase(it.key());
                    continue;
                }
                const auto shown = m_graphicsPlatforms.find(it.key());
                const std::string own =
                    mergedPlatformGraphics(shown != m_graphicsPlatforms.end() ? shown->second.own : std::string(), it.value().dump());
                ProjectPlatformGraphics& kept = m_graphicsPlatforms[it.key()];
                kept.own = own == "{}" ? std::string() : own;
                const auto saved = graphics.platforms.find(it.key());
                kept.unread = saved != graphics.platforms.end() ? saved->second.unread : std::string();
                if (kept.own.empty() && kept.unread.empty())
                {
                    m_graphicsPlatforms.erase(it.key());
                }
            }
        }
        setStatus("Build settings saved", 2.5);
        nlohmann::json platforms = platformGraphicsAnswer(graphics);
        return okResult(
            request,
            {{"icon", build.windowsIcon},
             {"version", build.windowsVersion},
             {"webTitle", build.webTitle},
             {"webIcon", build.webIcon},
             {"webVersion", build.webVersion},
             {"maxTextureSize", graphics.maxTextureSize},
             {"platforms", std::move(platforms)}});
    }

    if (type == "move_file")
    {
        // A file of the project to another place in it, or under another name, with the JSON
        // files that name it rewritten (ProjectFileMove) and the library and the scene read again.
        if (!params.contains("file") || !params["file"].is_string() || !params.contains("to") || !params["to"].is_string())
        {
            return errResult(request, "file_and_to_required");
        }
        const std::string from = params["file"].get<std::string>();
        const std::string to = params["to"].get<std::string>();
        ProjectFileMove done;
        std::string error;
        if (!moveContentFile(from, to, error, &done))
        {
            return errResult(request, error);
        }
        // As it was moved: the image, when one of its compressed copies was named.
        return okResult(
            request,
            {{"file", done.from.empty() ? from : done.from},
             {"to", done.to.empty() ? to : done.to},
             {"alsoMoved", done.alsoMoved},
             {"rewritten", done.rewritten},
             {"references", done.references},
             {"code", done.code}});
    }

    if (type == "get_scene_state")
    {
        std::string path;
        if (!scene().sourcePath().empty())
        {
            path = genericUtf8Path(scene().sourcePath());
        }
        // What the view's virtual geometry came to in the last frames (VirtualGeometryStats).
        const mh::VirtualGeometryStats virtualStats = scene().virtualGeometryStats();
        return okResult(
            request,
            {{"dirty", mcpSceneDirty()},
             {"path", path},
             {"prefabEdit", m_prefabEdit},
             {"visualStyle", mh::visualStyleJsonId(scene().visualStyle())},
             {"levelScript", scene().levelScript()},
             {"pools", scene().scenePoolsJson()},
             {"rubble",
              {{"solid", scene().rubbleSolid()}, {"layer", layerMaskName(scene().rubbleLayer())}, {"floors", scene().rubbleFloors()}}},
             {"virtualGeometry",
              {{"memory", scene().virtualGeometryMemory()},
               {"meshOcclusion", scene().virtualGeometryMeshOcclusion()},
               {"instances", virtualStats.instances},
               {"clusters", virtualStats.visibleClusters},
               {"rasterizerClusters", virtualStats.hardwareClusters},
               {"hiddenClusters", virtualStats.hiddenClusters},
               {"pages", virtualStats.pages},
               {"pagesHere", virtualStats.pagesHere},
               {"pageBytes", virtualStats.pageBytes}}}});
    }

    if (type == "get_asset")
    {
        const std::string id = params.value("id", "");
        if (id.empty())
        {
            return errResult(request, "id_required");
        }
        const LibraryAsset* asset = m_library.find(id);
        if (!asset)
        {
            return errResult(request, "asset_not_found");
        }
        nlohmann::json textures = nlohmann::json::object();
        for (const auto& entry : asset->textures)
        {
            textures[entry.first] = entry.second;
        }
        nlohmann::json result = {
            {"id", asset->id},
            {"type", asset->type},
            {"file", asset->file},
            {"name", asset->name.empty() ? asset->id : asset->name},
            {"source", asset->source},
            {"importScale", asset->importScale},
            {"virtual", asset->virtualGeometry},
            {"vertexColors", asset->vertexColors},
            {"materialId", asset->materialId},
            {"axis", asset->axis},
            {"shader", asset->shader},
            {"colorSpace", asset->colorSpace},
            {"textures", std::move(textures)},
            {"emission", nlohmann::json::array(
                             {asset->emissiveColor[0], asset->emissiveColor[1], asset->emissiveColor[2]})},
            {"emissionIntensity", asset->emissiveIntensity},
            {"sourceNode", asset->sourceNode},
            {"sourceMaterial", asset->sourceMaterial},
        };
        if (!asset->parts.empty())
        {
            nlohmann::json parts = nlohmann::json::array();
            for (const LibraryPart& part : asset->parts)
            {
                parts.push_back({
                    {"name", part.name},
                    {"parent", part.parent},
                    {"meshId", part.meshId},
                    {"meshFile", part.meshFile},
                    {"materialId", part.materialId},
                });
            }
            result["parts"] = std::move(parts);
        }
        if (asset->materialIds.size() > 1)
        {
            result["materialIds"] = asset->materialIds;
        }
        if (asset->type == "material")
        {
            result["transparent"] = asset->transparent;
            result["opacity"] = asset->opacity;
            result["cutout"] = asset->cutout;
            result["alphaCutoff"] = asset->alphaCutoff;
            result["doubleSided"] = asset->doubleSided;
            result["lineWidth"] = asset->lineWidth;
        }
        return okResult(request, std::move(result));
    }

    if (type == "capture_viewport")
    {
        const std::string path = params.value("path", "");
        nlohmann::json captured;
        std::string error;
        if (!captureViewport(path, captured, error))
        {
            return errResult(request, error.empty() ? "capture_failed" : error);
        }
        return okResult(request, std::move(captured));
    }

    auto inputReady = [&](std::string& error) -> bool {
        if (!m_inputSettingsLoaded)
        {
            loadInputSettingsEditModel();
        }
        if (m_inputStatus.rfind("Load failed:", 0) == 0)
        {
            error = "input_load_failed";
            return false;
        }
        return true;
    };
    auto inputPathText = [&]() -> std::string {
        const std::filesystem::path path = mh::contentDir() / "input.json";
        std::string text = genericUtf8Path(path);
        if (text.empty())
        {
            text = path.generic_string();
        }
        return text;
    };
    auto commitInput = [&](std::vector<mh::InputActionDesc> next, int selected, std::string& error) -> bool {
        std::string validateError;
        mh::InputMap probe;
        if (!probe.replaceActions(next.data(), next.size(), validateError))
        {
            error = inputValidateCode(validateError);
            return false;
        }
        const std::vector<mh::InputActionDesc> previous = m_inputEditActions;
        const int previousSelected = m_inputSelected;
        const bool previousDirty = m_inputSettingsDirty;
        m_inputEditActions = std::move(next);
        m_inputSelected = selected;
        m_inputSettingsDirty = true;
        if (!saveInputSettingsEditModel())
        {
            m_inputEditActions = previous;
            m_inputSelected = previousSelected;
            m_inputSettingsDirty = previousDirty;
            error = "input_save_failed";
            return false;
        }
        return true;
    };

    if (type == "list_input_actions")
    {
        std::string error;
        if (!inputReady(error))
        {
            return errResult(request, error);
        }
        return okResult(
            request, {{"path", inputPathText()}, {"actions", inputActionsJson(m_inputEditActions)}});
    }

    // Localization: the same edit model as Project Settings > Localization, saved on each change.
    // With no unsaved edits in that tab the model is read again first, so a file changed on disk
    // is not written back stale.
    auto localizationReady = [&]() {
        if (!m_localizationSettingsLoaded || !m_localizationSettingsDirty)
        {
            loadLocalizationEditModel();
        }
    };
    auto localizationJson = [&](const std::string& language, const std::string& key) -> nlohmann::json {
        std::set<std::string> all;
        for (const mh::LocaleFile& file : m_locEditFiles)
        {
            for (const auto& entry : file.strings)
            {
                all.insert(entry.first);
            }
        }
        nlohmann::json languages = nlohmann::json::array();
        for (const mh::LocaleFile& file : m_locEditFiles)
        {
            languages.push_back(
                {{"code", file.code},
                 {"name", file.name},
                 {"file", std::string(mh::kLocaleFolder) + "/" + file.code + ".json"},
                 {"strings", file.strings.size()},
                 {"missing", all.size() - file.strings.size()}});
        }
        const std::string preview = mh::localization().language();
        nlohmann::json out{
            {"folder", genericUtf8Path(mh::contentDir() / mh::kLocaleFolder)},
            {"defaultLanguage", m_locEditDefault.empty() ? nlohmann::json(nullptr) : nlohmann::json(m_locEditDefault)},
            {"previewLanguage", preview.empty() ? nlohmann::json(nullptr) : nlohmann::json(preview)},
            {"unsaved", m_localizationSettingsDirty},
            {"languages", std::move(languages)},
            {"keys", std::vector<std::string>(all.begin(), all.end())},
        };
        for (const mh::LocaleFile& file : m_locEditFiles)
        {
            if (file.code != language)
            {
                continue;
            }
            nlohmann::json strings = nlohmann::json::object();
            for (const auto& entry : file.strings)
            {
                strings[entry.first] = entry.second;
            }
            nlohmann::json missing = nlohmann::json::array();
            for (const std::string& k : all)
            {
                if (!file.strings.count(k))
                {
                    missing.push_back(k);
                }
            }
            out["strings"] = std::move(strings);
            out["missing"] = std::move(missing);
        }
        if (!key.empty())
        {
            nlohmann::json values = nlohmann::json::object();
            for (const mh::LocaleFile& file : m_locEditFiles)
            {
                const auto it = file.strings.find(key);
                values[file.code] = it == file.strings.end() ? nlohmann::json(nullptr) : nlohmann::json(it->second);
            }
            out["key"] = key;
            out["values"] = std::move(values);
        }
        return out;
    };
    auto findEditLocale = [&](const std::string& code) -> mh::LocaleFile* {
        for (mh::LocaleFile& file : m_locEditFiles)
        {
            if (file.code == code)
            {
                return &file;
            }
        }
        return nullptr;
    };
    // Saves the model; on failure puts the previous one back.
    auto commitLocalization = [&](std::vector<mh::LocaleFile> previousFiles,
                                  std::vector<std::string> previousRemoved,
                                  std::string previousDefault,
                                  bool previousDirty,
                                  std::string& error) -> bool {
        m_localizationSettingsDirty = true;
        if (!saveLocalizationEditModel())
        {
            error = m_locStatus;
            m_locEditFiles = std::move(previousFiles);
            m_locRemovedCodes = std::move(previousRemoved);
            m_locEditDefault = std::move(previousDefault);
            m_localizationSettingsDirty = previousDirty;
            return false;
        }
        return true;
    };

    if (type == "get_localization")
    {
        localizationReady();
        const std::string language = params.value("language", "");
        const std::string key = params.value("key", "");
        if (!language.empty() && !findEditLocale(language))
        {
            return errResult(request, mh::isLanguageCode(language) ? "unknown_language" : "bad_language_code");
        }
        if (!key.empty() && !mh::isLocaleKey(key))
        {
            return errResult(request, "bad_key");
        }
        return okResult(request, localizationJson(language, key));
    }

    if (type == "set_localization")
    {
        localizationReady();
        const std::string language = params.value("language", "");
        const bool hasName = params.contains("name");
        const bool hasStrings = params.contains("strings");
        const bool hasRemove = params.contains("remove");
        const bool hasDefault = params.contains("defaultLanguage");
        const bool hasPreview = params.contains("previewLanguage");
        if ((hasName || hasStrings) && language.empty())
        {
            return errResult(request, "language_required");
        }
        if (!language.empty() && !mh::isLanguageCode(language))
        {
            return errResult(request, "bad_language_code");
        }
        if (hasName && !params["name"].is_string())
        {
            return errResult(request, "bad_name");
        }
        // Check everything before the model changes.
        std::vector<std::pair<std::string, std::string>> sets;
        std::vector<std::string> removes;
        if (hasStrings)
        {
            if (!params["strings"].is_object())
            {
                return errResult(request, "bad_strings");
            }
            for (auto it = params["strings"].begin(); it != params["strings"].end(); ++it)
            {
                if (!mh::isLocaleKey(it.key()))
                {
                    return errResult(request, "bad_key");
                }
                if (it.value().is_null())
                {
                    removes.push_back(it.key());
                    continue;
                }
                if (!it.value().is_string())
                {
                    return errResult(request, "bad_text");
                }
                const std::string text = it.value().get<std::string>();
                if (text.empty())
                {
                    removes.push_back(it.key());
                }
                else
                {
                    sets.emplace_back(it.key(), text);
                }
            }
        }
        std::vector<std::string> removeEverywhere;
        if (hasRemove)
        {
            if (!params["remove"].is_array())
            {
                return errResult(request, "bad_remove");
            }
            for (const auto& entry : params["remove"])
            {
                if (!entry.is_string() || !mh::isLocaleKey(entry.get<std::string>()))
                {
                    return errResult(request, "bad_key");
                }
                (language.empty() ? removeEverywhere : removes).push_back(entry.get<std::string>());
            }
        }
        const bool creating = !language.empty() && !findEditLocale(language);
        if (creating)
        {
            std::error_code ec;
            if (std::filesystem::exists(mh::localeFilePath(mh::contentDir(), language), ec)
                && std::find(m_locRemovedCodes.begin(), m_locRemovedCodes.end(), language) == m_locRemovedCodes.end())
            {
                // On disk but not loaded: it did not parse. Writing it would lose what is there.
                return errResult(request, "locale_file_unreadable");
            }
        }
        std::string nextDefault = m_locEditDefault;
        if (hasDefault)
        {
            if (params["defaultLanguage"].is_null())
            {
                nextDefault.clear();
            }
            else if (!params["defaultLanguage"].is_string())
            {
                return errResult(request, "bad_language_code");
            }
            else
            {
                nextDefault = params["defaultLanguage"].get<std::string>();
                if (!nextDefault.empty() && !findEditLocale(nextDefault) && nextDefault != language)
                {
                    return errResult(request, mh::isLanguageCode(nextDefault) ? "unknown_language" : "bad_language_code");
                }
            }
        }
        std::string preview;
        if (hasPreview)
        {
            if (!params["previewLanguage"].is_string())
            {
                return errResult(request, "bad_language_code");
            }
            preview = params["previewLanguage"].get<std::string>();
            if (!findEditLocale(preview) && preview != language)
            {
                return errResult(request, mh::isLanguageCode(preview) ? "unknown_language" : "bad_language_code");
            }
        }

        std::vector<mh::LocaleFile> previousFiles = m_locEditFiles;
        std::vector<std::string> previousRemoved = m_locRemovedCodes;
        const std::string previousDefault = m_locEditDefault;
        const bool previousDirty = m_localizationSettingsDirty;
        if (creating)
        {
            mh::LocaleFile file;
            file.code = language;
            m_locEditFiles.push_back(std::move(file));
            std::sort(m_locEditFiles.begin(), m_locEditFiles.end(), [](const mh::LocaleFile& a, const mh::LocaleFile& b) {
                return a.code < b.code;
            });
            m_locRemovedCodes.erase(
                std::remove(m_locRemovedCodes.begin(), m_locRemovedCodes.end(), language), m_locRemovedCodes.end());
            if (nextDefault.empty() && !hasDefault)
            {
                nextDefault = language;
            }
        }
        if (mh::LocaleFile* file = language.empty() ? nullptr : findEditLocale(language))
        {
            if (hasName)
            {
                file->name = params["name"].get<std::string>();
            }
            for (const auto& [k, text] : sets)
            {
                file->strings[k] = text;
            }
            for (const std::string& k : removes)
            {
                file->strings.erase(k);
            }
        }
        for (const std::string& k : removeEverywhere)
        {
            for (mh::LocaleFile& file : m_locEditFiles)
            {
                file.strings.erase(k);
            }
        }
        m_locEditDefault = nextDefault;
        std::string error;
        if (!commitLocalization(std::move(previousFiles), std::move(previousRemoved), previousDefault, previousDirty, error))
        {
            return errResult(request, "localization_save_failed: " + error);
        }
        if (hasPreview)
        {
            mh::localization().setLanguage(preview);
            markUiPreviewDirty();
        }
        nlohmann::json out = localizationJson(language, "");
        out["created"] = creating;
        return okResult(request, std::move(out));
    }

    if (type == "remove_language")
    {
        localizationReady();
        const std::string language = params.value("language", "");
        if (language.empty())
        {
            return errResult(request, "language_required");
        }
        if (!findEditLocale(language))
        {
            return errResult(request, mh::isLanguageCode(language) ? "unknown_language" : "bad_language_code");
        }
        std::vector<mh::LocaleFile> previousFiles = m_locEditFiles;
        std::vector<std::string> previousRemoved = m_locRemovedCodes;
        const std::string previousDefault = m_locEditDefault;
        const bool previousDirty = m_localizationSettingsDirty;
        m_locEditFiles.erase(
            std::remove_if(m_locEditFiles.begin(), m_locEditFiles.end(), [&](const mh::LocaleFile& f) {
                return f.code == language;
            }),
            m_locEditFiles.end());
        m_locRemovedCodes.push_back(language);
        if (m_locEditDefault == language)
        {
            m_locEditDefault = m_locEditFiles.empty() ? std::string{} : m_locEditFiles.front().code;
        }
        std::string error;
        if (!commitLocalization(std::move(previousFiles), std::move(previousRemoved), previousDefault, previousDirty, error))
        {
            return errResult(request, "localization_save_failed: " + error);
        }
        nlohmann::json out = localizationJson("", "");
        out["removed"] = language;
        return okResult(request, std::move(out));
    }

    if (type == "remove_input_action")
    {
        const std::string name = params.value("name", "");
        if (name.empty())
        {
            return errResult(request, "name_required");
        }
        std::string error;
        if (!inputReady(error))
        {
            return errResult(request, error);
        }
        const int index = findInputAction(m_inputEditActions, name);
        if (index < 0)
        {
            return errResult(request, "action_not_found");
        }
        if (m_inputEditActions.size() <= 1)
        {
            return errResult(request, "last_action");
        }
        std::vector<mh::InputActionDesc> next = m_inputEditActions;
        next.erase(next.begin() + index);
        int selected = m_inputSelected;
        if (selected >= static_cast<int>(next.size()))
        {
            selected = static_cast<int>(next.size()) - 1;
        }
        if (!commitInput(std::move(next), selected, error))
        {
            return errResult(request, error);
        }
        return okResult(
            request,
            {{"removed", name},
             {"path", inputPathText()},
             {"actions", inputActionsJson(m_inputEditActions)}});
    }

    if (type == "set_input_action")
    {
        const std::string name = params.value("name", "");
        if (name.empty())
        {
            return errResult(request, "name_required");
        }
        std::string error;
        if (!inputReady(error))
        {
            return errResult(request, error);
        }
        const int index = findInputAction(m_inputEditActions, name);
        const bool create = index < 0;
        if (create && params.contains("newName"))
        {
            return errResult(request, "action_not_found");
        }
        if (create && static_cast<int>(m_inputEditActions.size()) >= mh::InputMap::kMaxActions)
        {
            return errResult(request, "too_many_actions");
        }

        mh::InputActionDesc desc = create ? mh::InputActionDesc{} : m_inputEditActions[static_cast<std::size_t>(index)];
        if (create)
        {
            desc.name = name;
        }
        if (params.contains("type"))
        {
            if (!params["type"].is_string())
            {
                return errResult(request, "type_invalid");
            }
            const std::string typeName = params["type"].get<std::string>();
            const bool axis = typeName == "axis";
            if (!axis && typeName != "button")
            {
                return errResult(request, "type_invalid");
            }
            if (axis != desc.axis)
            {
                desc.axis = axis;
                // The gamepad list means buttons for one kind and analog axes for the other.
                desc.gamepadCount = 0;
                if (axis)
                {
                    desc.keyCount = 0;
                    desc.mouseCount = 0;
                }
                else
                {
                    desc.positiveCount = 0;
                    desc.negativeCount = 0;
                    desc.gamepadPositiveCount = 0;
                    desc.gamepadNegativeCount = 0;
                }
            }
        }
        else if (create)
        {
            desc.axis = false;
        }
        if (create && !desc.axis && !params.contains("bindings"))
        {
            desc.keys[0] = "Space";
            desc.keyCount = 1;
        }
        if (params.contains("newName"))
        {
            if (!params["newName"].is_string())
            {
                return errResult(request, "name_required");
            }
            const std::string renamed = params["newName"].get<std::string>();
            if (renamed.empty())
            {
                return errResult(request, "name_required");
            }
            const int taken = findInputAction(m_inputEditActions, renamed);
            if (taken >= 0 && taken != index)
            {
                return errResult(request, "duplicate_name");
            }
            desc.name = renamed;
        }
        if (params.contains("context"))
        {
            if (!params["context"].is_string())
            {
                return errResult(request, "context_invalid");
            }
            const std::string context = params["context"].get<std::string>();
            if (context != "gameplay" && context != "menu")
            {
                return errResult(request, "context_invalid");
            }
            desc.menu = context == "menu";
            if (!desc.menu)
            {
                desc.yieldToText = false;
            }
        }
        if (params.contains("yieldToText"))
        {
            if (!params["yieldToText"].is_boolean())
            {
                return errResult(request, "yield_invalid");
            }
            if (!desc.menu)
            {
                return errResult(request, "yield_needs_menu");
            }
            desc.yieldToText = params["yieldToText"].get<bool>();
        }
        if (params.contains("bindings"))
        {
            if (desc.axis)
            {
                return errResult(request, "bindings_for_button");
            }
            if (!readInputBindings(params["bindings"], desc, error))
            {
                return errResult(request, error);
            }
        }
        if (params.contains("positive") || params.contains("negative"))
        {
            if (!desc.axis)
            {
                return errResult(request, "axis_keys");
            }
            if (params.contains("positive") &&
                !readKeyNames(params["positive"], desc.positive, desc.positiveCount, error))
            {
                return errResult(request, error);
            }
            if (params.contains("negative") &&
                !readKeyNames(params["negative"], desc.negative, desc.negativeCount, error))
            {
                return errResult(request, error);
            }
        }
        // An axis's gamepad lists: analog axes (gamepad), and what pushes it to +1 and -1. The
        // names are checked with the rest when the map is replaced (gamepad_invalid).
        const std::pair<const char*, std::pair<std::string*, int*>> padLists[] = {
            {"gamepad", {desc.gamepad, &desc.gamepadCount}},
            {"gamepadPositive", {desc.gamepadPositive, &desc.gamepadPositiveCount}},
            {"gamepadNegative", {desc.gamepadNegative, &desc.gamepadNegativeCount}}};
        for (const auto& entry : padLists)
        {
            if (!params.contains(entry.first))
            {
                continue;
            }
            if (!desc.axis)
            {
                return errResult(request, "axis_gamepad");
            }
            const nlohmann::json& names = params[entry.first];
            if (!names.is_array() || names.size() > static_cast<std::size_t>(mh::InputMap::kMaxGamepad))
            {
                return errResult(request, "gamepad_invalid");
            }
            int count = 0;
            for (const auto& item : names)
            {
                if (!item.is_string() || item.get<std::string>().empty())
                {
                    return errResult(request, "gamepad_invalid");
                }
                entry.second.first[count++] = item.get<std::string>();
            }
            *entry.second.second = count;
        }

        std::vector<mh::InputActionDesc> next = m_inputEditActions;
        int selected = index;
        if (create)
        {
            next.push_back(desc);
            selected = static_cast<int>(next.size()) - 1;
        }
        else
        {
            next[static_cast<std::size_t>(index)] = desc;
        }
        if (!commitInput(std::move(next), selected, error))
        {
            return errResult(request, error);
        }
        return okResult(
            request,
            {{"created", create},
             {"path", inputPathText()},
             {"action", inputActionJson(m_inputEditActions[static_cast<std::size_t>(selected)])},
             {"actions", inputActionsJson(m_inputEditActions)}});
    }

    if (type == "undo" || type == "redo")
    {
        if (!m_historyReady)
        {
            return errResult(request, "no_history");
        }
        if (historyGestureActive())
        {
            // Someone is dragging a handle or typing in a field: the step is not closed yet.
            return errResult(request, "gesture_active");
        }
        if (params.contains("steps") && (!params["steps"].is_number_integer() || params["steps"].get<int>() < 1))
        {
            return errResult(request, "bad_steps");
        }
        // What earlier commands of this frame changed becomes a step of its own first, so
        // this call takes back the last change and not the one before it.
        commitEditorHistory();
        const bool redo = type == "redo";
        const int steps = std::min(params.value("steps", 1), 64);
        int done = 0;
        for (int i = 0; i < steps; ++i)
        {
            if ((redo ? m_historyRedo : m_historyUndo).empty())
            {
                break;
            }
            if (redo)
            {
                redoEditorHistory();
            }
            else
            {
                undoEditorHistory();
            }
            ++done;
        }
        return okResult(
            request,
            {{"done", done},
             {"undoSteps", static_cast<int>(m_historyUndo.size())},
             {"redoSteps", static_cast<int>(m_historyRedo.size())},
             {"dirty", m_prefabEdit ? prefabEditIsDirty() : openSceneIsDirty()}});
    }

    if (type == "edit_prefab")
    {
        if (m_prefabEdit)
        {
            return errResult(request, "prefab_edit_active");
        }
        const std::string id = params.value("id", "");
        if (id.empty())
        {
            return errResult(request, "id_required");
        }
        if (!m_library.findOfType(id, "prefab"))
        {
            return errResult(request, "prefab_not_found");
        }
        if (params.contains("saveScene") && !params["saveScene"].is_boolean())
        {
            return errResult(request, "bad_saveScene");
        }
        if ((!scene().sourcePath().empty() ? scene().sourcePath() : m_scenePath).empty())
        {
            return errResult(request, "no_scene_path");
        }
        if (mcpSceneDirty())
        {
            // The scene is unloaded while the prefab is open and read again from its file after.
            if (!params.contains("saveScene"))
            {
                return errResult(request, "scene_dirty");
            }
            if (params["saveScene"].get<bool>())
            {
                saveScene();
                if (m_uiDocumentDiskDirty)
                {
                    saveUiDocument();
                }
                if (mcpSceneDirty())
                {
                    return errResult(request, "scene_save_failed");
                }
            }
        }
        enterPrefabEdit(id);
        if (!m_prefabEdit)
        {
            return errResult(request, "prefab_edit_failed");
        }
        return okResult(
            request,
            {{"id", m_prefabEditId},
             {"ui", m_prefabEditIsUi},
             {"file", genericUtf8Path(m_prefabEditFile)},
             {"root", m_selected ? m_selected->name() : std::string{}}});
    }

    if (type == "save_prefab_edit")
    {
        if (!m_prefabEdit)
        {
            return errResult(request, "not_editing_prefab");
        }
        // What earlier commands of this frame changed becomes a step first: the prefab is
        // then as saved at that step, and not one step before what its file holds.
        commitEditorHistory();
        savePrefabEdit();
        if (mcpPrefabDirty())
        {
            // A world prefab is one node with what hangs from it: no node, or two beside each
            // other under the root, cannot be written.
            return errResult(request, m_prefabEditIsUi ? "prefab_save_failed" : "prefab_needs_one_root");
        }
        return okResult(request, {{"id", m_prefabEditId}, {"ui", m_prefabEditIsUi}, {"file", genericUtf8Path(m_prefabEditFile)}});
    }

    if (type == "close_prefab_edit")
    {
        if (!m_prefabEdit)
        {
            return errResult(request, "not_editing_prefab");
        }
        if (params.contains("discard") && !params["discard"].is_boolean())
        {
            return errResult(request, "bad_discard");
        }
        const bool discard = params.value("discard", false);
        if (mcpPrefabDirty() && !discard)
        {
            return errResult(request, "prefab_dirty");
        }
        const std::string id = m_prefabEditId;
        closePrefabEdit(discard);
        std::string path;
        if (!scene().sourcePath().empty())
        {
            path = genericUtf8Path(scene().sourcePath());
        }
        return okResult(request, {{"id", id}, {"path", path}, {"sceneReloaded", m_sceneDiskSynced}});
    }

    if (type == "play_game" || type == "stop_game" || type == "get_game_state")
    {
        if (type == "play_game")
        {
            if (params.contains("port") &&
                (!params["port"].is_number_integer() || params["port"].get<int>() < 1 || params["port"].get<int>() > 65535))
            {
                return errResult(request, "bad_port");
            }
            if (!mh::isProjectDirectory(mh::contentDir()))
            {
                return errResult(request, "no_project");
            }
            if (params.contains("livePreview"))
            {
                if (!params["livePreview"].is_boolean())
                {
                    return errResult(request, "bad_livePreview");
                }
                remoteDebugLivePreview() = params["livePreview"].get<bool>();
            }
            remoteDebugPlay(params.value("port", 0));
        }
        else if (type == "stop_game")
        {
            remoteDebugStop();
        }
        return okResult(request, remoteDebugState());
    }

    if (type == "game_command")
    {
        if (!params.contains("command") || !params["command"].is_object())
        {
            return errResult(request, "command_required");
        }
        const nlohmann::json& command = params["command"];
        const std::string what = command.value("type", "");
        // What the game's own port takes. Named here so a new command there is a choice here.
        static const std::set<std::string> kGameCommands = {
            "ping", "stats", "log", "frame", "set_frame", "list_nodes", "behaviours", "set_node", "set_field",
            "pause", "resume", "step", "input", "screenshot", "language", "cutscene", "video", "ragdoll",
            "replay", "reload_behaviours", "reload_scene"};
        if (kGameCommands.count(what) == 0)
        {
            return errResult(request, "bad_command_type");
        }
        if (params.contains("timeoutMs") && !params["timeoutMs"].is_number_integer())
        {
            return errResult(request, "bad_timeoutMs");
        }
        // The host waits 35 s for this command, and the sidecar 40.
        const int timeoutMs = std::clamp(params.value("timeoutMs", what == "reload_behaviours" ? 8000 : 3000), 100, 30000);
        nlohmann::json response;
        std::string error;
        if (!remoteDebugRequest(command, response, error, timeoutMs))
        {
            return errResult(request, error.empty() ? "game_request_failed" : error);
        }
        response.erase("id");
        return okResult(request, {{"response", std::move(response)}});
    }

    if (type == "set_animator")
    {
        std::string nodeResolveError;
        mh::Node* node = resolveNode(scene(), params.value("name", ""), &nodeResolveError);
        if (!node)
        {
            return errResult(request, nodeResolveError.empty() ? "node_not_found" : nodeResolveError);
        }
        if (params.contains("clip") && !params["clip"].is_string())
        {
            return errResult(request, "bad_clip");
        }
        for (const char* key : {"speed", "time"})
        {
            if (params.contains(key) && !params[key].is_number())
            {
                return errResult(request, std::string("bad_") + key);
            }
        }
        for (const char* key : {"loop", "playing", "alwaysAnimate", "attach", "play"})
        {
            if (params.contains(key) && !params[key].is_boolean())
            {
                return errResult(request, std::string("bad_") + key);
            }
        }
        mh::Animator* animator = nullptr;
        for (const auto& object : node->objects())
        {
            animator = animator ? animator : (object ? object->asAnimator() : nullptr);
        }
        if (!animator && params.value("attach", false))
        {
            animator = scene().addAnimator(node);
        }
        if (!animator)
        {
            return errResult(request, "no_animator_on_node");
        }
        if (params.contains("clip"))
        {
            animator->setClip(params["clip"].get<std::string>());
        }
        if (params.contains("loop"))
        {
            animator->setLoop(params["loop"].get<bool>());
        }
        if (params.contains("speed"))
        {
            animator->setSpeed(params["speed"].get<float>());
        }
        if (params.contains("alwaysAnimate"))
        {
            animator->setAlwaysAnimate(params["alwaysAnimate"].get<bool>());
        }
        if (params.contains("playing"))
        {
            animator->setPlaying(params["playing"].get<bool>());
        }
        if (params.contains("time"))
        {
            animator->setTime(params["time"].get<float>());
        }
        if (params.value("play", false))
        {
            animator->play();
        }
        return okResult(
            request,
            {{"name", node->name()},
             {"clip", animator->clip()},
             {"loop", animator->loop()},
             {"speed", animator->speed()},
             {"playing", animator->playing()},
             {"time", animator->time()},
             {"alwaysAnimate", animator->alwaysAnimate()}});
    }

    if (type == "set_line")
    {
        std::string nodeResolveError;
        mh::Node* node = resolveNode(scene(), params.value("name", ""), &nodeResolveError);
        if (!node)
        {
            return errResult(request, nodeResolveError.empty() ? "node_not_found" : nodeResolveError);
        }
        mh::LineRenderer* line = nullptr;
        for (const auto& object : node->objects())
        {
            line = line ? line : (object ? object->asLineRenderer() : nullptr);
        }
        if (!line)
        {
            return errResult(request, "no_line_on_node");
        }
        // Refusals first, so a call that is refused changes nothing.
        for (const char* key : {"startWidth", "endWidth", "width"})
        {
            if (params.contains(key) && (!params[key].is_number() || params[key].get<float>() < 0.f))
            {
                return errResult(request, std::string("bad_") + key);
            }
        }
        for (const char* key : {"loop", "useWorldSpace"})
        {
            if (params.contains(key) && !params[key].is_boolean())
            {
                return errResult(request, std::string("bad_") + key);
            }
        }
        const auto colour = [](const nlohmann::json& value, mh::vector3& rgb, float& alpha) {
            if (!value.is_array() || (value.size() != 3 && value.size() != 4))
            {
                return false;
            }
            for (const nlohmann::json& part : value)
            {
                if (!part.is_number())
                {
                    return false;
                }
            }
            rgb = {value[0].get<float>(), value[1].get<float>(), value[2].get<float>()};
            alpha = value.size() == 4 ? value[3].get<float>() : 1.f;
            return true;
        };
        mh::vector3 startRgb{};
        mh::vector3 endRgb{};
        float startAlpha = 1.f;
        float endAlpha = 1.f;
        for (const char* key : {"startColor", "endColor", "color"})
        {
            mh::vector3 rgb{};
            float alpha = 1.f;
            if (params.contains(key) && !colour(params[key], rgb, alpha))
            {
                return errResult(request, std::string("bad_") + key);
            }
        }
        std::vector<mh::vector3> positions;
        if (params.contains("positions"))
        {
            if (!params["positions"].is_array() || params["positions"].size() > 256)
            {
                return errResult(request, "bad_positions");
            }
            positions.reserve(params["positions"].size());
            for (const nlohmann::json& entry : params["positions"])
            {
                mh::vector3 point{};
                if (!parseVec3(entry, point))
                {
                    return errResult(request, "bad_positions");
                }
                positions.push_back(point);
            }
        }
        if (params.contains("width"))
        {
            line->setStartWidth(params["width"].get<float>());
            line->setEndWidth(params["width"].get<float>());
        }
        if (params.contains("startWidth"))
        {
            line->setStartWidth(params["startWidth"].get<float>());
        }
        if (params.contains("endWidth"))
        {
            line->setEndWidth(params["endWidth"].get<float>());
        }
        if (params.contains("color") && colour(params["color"], startRgb, startAlpha))
        {
            line->setStartColor(startRgb, startAlpha);
            line->setEndColor(startRgb, startAlpha);
        }
        if (params.contains("startColor") && colour(params["startColor"], startRgb, startAlpha))
        {
            line->setStartColor(startRgb, startAlpha);
        }
        if (params.contains("endColor") && colour(params["endColor"], endRgb, endAlpha))
        {
            line->setEndColor(endRgb, endAlpha);
        }
        if (params.contains("loop"))
        {
            line->setLoop(params["loop"].get<bool>());
        }
        if (params.contains("useWorldSpace"))
        {
            line->setUseWorldSpace(params["useWorldSpace"].get<bool>());
        }
        if (params.contains("positions"))
        {
            line->setPositions(std::move(positions));
        }
        const mh::vector3& startNow = line->startColor();
        const mh::vector3& endNow = line->endColor();
        return okResult(
            request,
            {{"name", node->name()},
             {"positionCount", static_cast<int>(line->positions().size())},
             {"startWidth", line->startWidth()},
             {"endWidth", line->endWidth()},
             {"startColor", {startNow.x, startNow.y, startNow.z, line->startAlpha()}},
             {"endColor", {endNow.x, endNow.y, endNow.z, line->endAlpha()}},
             {"loop", line->loop()},
             {"useWorldSpace", line->useWorldSpace()}});
    }

    if (type == "get_physics_layers" || type == "set_physics_layers")
    {
        const auto live = [](const mh::CollisionLayerTable& table, int index) {
            return index >= 0 && index < table.count && (index < mh::kBuiltinLayerCount || table.used[index]);
        };
        const auto layersJson = [&live](const mh::CollisionLayerTable& table) {
            nlohmann::json layers = nlohmann::json::array();
            for (int i = 0; i < table.count; ++i)
            {
                if (!live(table, i))
                {
                    continue;
                }
                nlohmann::json hits = nlohmann::json::array();
                for (int j = 0; j < table.count; ++j)
                {
                    if (live(table, j) && table.collide[i][j])
                    {
                        hits.push_back(table.name[j]);
                    }
                }
                layers.push_back(
                    {{"index", i}, {"name", table.name[i]}, {"builtin", i < mh::kBuiltinLayerCount}, {"collides", std::move(hits)}});
            }
            return layers;
        };
        mh::CollisionLayerTable table = m_library.physicsPresent() ? m_library.physics() : mh::defaultCollisionLayers();
        if (type == "get_physics_layers")
        {
            return okResult(request, {{"saved", m_library.physicsPresent()}, {"layers", layersJson(table)}});
        }
        if (m_library.path().empty())
        {
            return errResult(request, "no_project");
        }
        const auto fold = [](std::string text) {
            std::transform(text.begin(), text.end(), text.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
            return text;
        };
        const auto layerOf = [&](const nlohmann::json& value) {
            if (value.is_number_integer())
            {
                const int index = value.get<int>();
                return live(table, index) ? index : -1;
            }
            if (!value.is_string())
            {
                return -1;
            }
            const std::string want = fold(value.get<std::string>());
            for (int i = 0; i < table.count; ++i)
            {
                if (live(table, i) && fold(table.name[i]) == want)
                {
                    return i;
                }
            }
            return -1;
        };
        for (const char* key : {"remove", "add", "rename", "pairs"})
        {
            if (params.contains(key) && !params[key].is_array())
            {
                return errResult(request, std::string("bad_") + key);
            }
        }
        // All of it on a copy: a call that is refused changes nothing.
        if (params.contains("remove"))
        {
            for (const nlohmann::json& entry : params["remove"])
            {
                const int index = layerOf(entry);
                if (index < 0)
                {
                    return errResult(request, "bad_layer");
                }
                if (index < mh::kBuiltinLayerCount)
                {
                    return errResult(request, "builtin_layer");
                }
                mh::collisionLayersRemove(table, index);
            }
        }
        if (params.contains("add"))
        {
            for (const nlohmann::json& entry : params["add"])
            {
                std::string error;
                if (!entry.is_string() || !mh::collisionLayersAdd(table, entry.get<std::string>(), error))
                {
                    return errResult(request, error.empty() ? "bad_add" : error);
                }
            }
        }
        if (params.contains("rename"))
        {
            for (const nlohmann::json& entry : params["rename"])
            {
                if (!entry.is_object() || !entry.contains("layer") || !entry.contains("name") || !entry["name"].is_string())
                {
                    return errResult(request, "bad_rename");
                }
                const int index = layerOf(entry["layer"]);
                if (index < 0)
                {
                    return errResult(request, "bad_layer");
                }
                if (index < mh::kBuiltinLayerCount)
                {
                    return errResult(request, "builtin_layer");
                }
                table.name[index] = entry["name"].get<std::string>();
            }
        }
        if (params.contains("pairs"))
        {
            for (const nlohmann::json& entry : params["pairs"])
            {
                if (!entry.is_object() || !entry.contains("a") || !entry.contains("b") || !entry.contains("collide") ||
                    !entry["collide"].is_boolean())
                {
                    return errResult(request, "bad_pairs");
                }
                const int a = layerOf(entry["a"]);
                const int b = layerOf(entry["b"]);
                if (a < 0 || b < 0)
                {
                    return errResult(request, "bad_layer");
                }
                mh::collisionLayersSetPair(table, a, b, entry["collide"].get<bool>());
            }
        }
        const std::string reject = mh::collisionLayersRejectReason(table);
        if (!reject.empty())
        {
            return errResult(request, reject);
        }
        if (!m_library.setPhysics(table))
        {
            return errResult(request, "save_failed");
        }
        // The Physics tab of Project Settings shows what is saved now, not what it had read.
        if (m_physicsSettingsLoaded)
        {
            loadPhysicsSettingsEditModel();
        }
        return okResult(request, {{"saved", true}, {"layers", layersJson(m_library.physics())}});
    }

    if (type == "reload_behaviours")
    {
        std::string error;
        if (!reloadBehavioursNow(error))
        {
            return errResult(request, error.empty() ? "reload_failed" : error);
        }
        int attached = 0;
        const std::string marker = "Behaviours reloaded (";
        if (error.compare(0, marker.size(), marker) == 0)
        {
            for (std::size_t i = marker.size(); i < error.size() && error[i] >= '0' && error[i] <= '9'; ++i)
            {
                attached = attached * 10 + (error[i] - '0');
            }
        }
        nlohmann::json types = nlohmann::json::array();
        for (const mh::BehaviourDesc* desc : mh::BehaviourRegistry::instance().listTypes())
        {
            if (!desc || !desc->typeId)
            {
                continue;
            }
            types.push_back(desc->typeId);
        }
        return okResult(
            request, {{"reloaded", true}, {"attached", attached}, {"types", std::move(types)}});
    }

    return errResult(request, "unknown_type");
}
