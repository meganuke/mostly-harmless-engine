#include "Editor.h"
#include "TextureCompress.h"
#include "EditorDetail.h"
#include "EditorRemoteDebug.h"

#include "BehaviourModule.h"
#include "BlendImport.h"
#include "GameBuild.h"
#include "ImageCook.h"
#include "AssetUse.h"
#include "NativeDialog.h"
#include "PrimitiveMesh.h"
#include "ProjectFolder.h"
#include "UiAtlasPack.h"

#include "MostlyHarmless/AnimationClip.h"
#include "MostlyHarmless/Video.h"
#include "MostlyHarmless/VideoPlayer.h"
#include "MostlyHarmless/CameraScreen.h"
#include "MostlyHarmless/Animator.h"
#include "MostlyHarmless/Asset.h"
#include "MostlyHarmless/Camera.h"
#include "MostlyHarmless/CharacterController.h"
#include "MostlyHarmless/Collider.h"
#include "MostlyHarmless/ReactiveFog.h"
#include "MostlyHarmless/Cloth.h"
#include "MostlyHarmless/ExpressionRig.h"
#include "MostlyHarmless/LiquidSurface.h"
#include "MostlyHarmless/Puppet.h"
#include "MostlyHarmless/LiquidVolume.h"
#include "MostlyHarmless/Swarm.h"
#include "MostlyHarmless/MeshInstances.h"
#include "MostlyHarmless/VirtualGeometry.h"
#include "MostlyHarmless/Navigation.h"
#include "MostlyHarmless/DungeonBuilder.h"
#include "MostlyHarmless/CityBuilder.h"
#include "MostlyHarmless/Destructible.h"
#include "MostlyHarmless/Rope.h"
#include "MostlyHarmless/Joint.h"
#include "MostlyHarmless/Vehicle.h"
#include "MostlyHarmless/Ragdoll.h"
#include "MostlyHarmless/SpringBones.h"
#include "MostlyHarmless/TailAnimator.h"
#include "MostlyHarmless/TailSkin.h"
#include "MostlyHarmless/Wind.h"
#include "MostlyHarmless/Layer.h"

#include <cstdio>
#include "MostlyHarmless/Config.h"
#include "MostlyHarmless/GameObject.h"
#include "MostlyHarmless/Image.h"
#include "MostlyHarmless/ImageImporter.h"
#include "MostlyHarmless/Light.h"
#include "MostlyHarmless/LineRenderer.h"
#include "MostlyHarmless/Localization.h"
#include "MostlyHarmless/Material.h"
#include "MostlyHarmless/Mesh.h"
#include "MostlyHarmless/Log.h"
#include "MostlyHarmless/Paths.h"
#include "MostlyHarmless/VirtualMesh.h"
#include "MostlyHarmless/InputMap.h"
#include "MostlyHarmless/Matrix4.h"
#include "MostlyHarmless/Quaternion.h"
#include "MostlyHarmless/Node.h"
#include "MostlyHarmless/NodeObject.h"
#include "MostlyHarmless/EffekseerImport.h"
#include "MostlyHarmless/ParticleEmitter.h"
#include "MostlyHarmless/Audio.h"
#include "MostlyHarmless/Sound.h"
#include "MostlyHarmless/Sprite.h"
#include "MostlyHarmless/Terrain.h"
#include "MostlyHarmless/Tilemap.h"
#include "MostlyHarmless/RenderSystem.h"
#include "MostlyHarmless/BehaviourRegistry.h"
#include "MostlyHarmless/Scene.h"
#include "MostlyHarmless/SceneManager.h"
#include "MostlyHarmless/VisualStyle.h"
#include "MostlyHarmless/DepthPrepass.h"
#include "MostlyHarmless/UiDocument.h"
#include "MostlyHarmless/Texture.h"
#include "MostlyHarmless/Window.h"

#include <SDL.h>

#include <cmath>
#include <set>

// Six OpenGL 1.1 calls from opengl32. GL/gl.h requires windows.h (WINGDIAPI),
// and windows.h's near/far macros collide with headers included below.
using GLenum = unsigned int;
using GLuint = unsigned int;
using GLint = int;
using GLsizei = int;
#if defined(_WIN32)
#ifndef APIENTRY
#define APIENTRY __stdcall
#endif
#define MH_GL_IMPORT __declspec(dllimport)
#else
// Linux: the same calls from libGL, with the platform's own calling convention.
#ifndef APIENTRY
#define APIENTRY
#endif
#define MH_GL_IMPORT
#endif
extern "C"
{
MH_GL_IMPORT void APIENTRY glGenTextures(GLsizei n, GLuint* textures);
MH_GL_IMPORT void APIENTRY glDeleteTextures(GLsizei n, const GLuint* textures);
MH_GL_IMPORT void APIENTRY glBindTexture(GLenum target, GLuint texture);
MH_GL_IMPORT void APIENTRY glTexParameteri(GLenum target, GLenum pname, GLint param);
MH_GL_IMPORT void APIENTRY glGetIntegerv(GLenum pname, GLint* data);
MH_GL_IMPORT void APIENTRY glTexImage2D(
    GLenum target,
    GLint level,
    GLint internalformat,
    GLsizei width,
    GLsizei height,
    GLint border,
    GLenum format,
    GLenum type,
    const void* pixels);
}
constexpr GLenum GL_TEXTURE_2D = 0x0DE1;
constexpr GLenum GL_TEXTURE_MIN_FILTER = 0x2801;
constexpr GLenum GL_TEXTURE_MAG_FILTER = 0x2800;
constexpr GLenum GL_LINEAR = 0x2601;
constexpr GLenum GL_TEXTURE_WRAP_S = 0x2802;
constexpr GLenum GL_TEXTURE_WRAP_T = 0x2803;
constexpr GLenum GL_CLAMP_TO_EDGE = 0x812F;
constexpr GLint GL_RGBA8 = 0x8058;
constexpr GLenum GL_RGBA = 0x1908;
constexpr GLenum GL_UNSIGNED_BYTE = 0x1401;
constexpr GLenum GL_FRAMEBUFFER = 0x8D40;
constexpr GLenum GL_FRAMEBUFFER_BINDING = 0x8CA6;

#include <imgui.h>
#include <imgui_impl_opengl3.h>
#include <imgui_impl_sdl2.h>
#include <imgui_internal.h>
#include <ImGuizmo.h>

#include <nlohmann/json.hpp>

#include <algorithm>
#include <array>
#include <exception>
#include <map>
#include <memory>
#include <optional>
#include <cctype>
#include <chrono>
#include <cmath>
#include <utility>
#include <vector>
#include <functional>
#include <unordered_set>
#include <unordered_map>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>

namespace
{

// graphics.antiAliasing as the Graphics settings combo lists it. The index is also the
// value of mh::AntiAliasing.
const char* const kAntiAliasingNames[] = {"smaa", "taa", "off"};

int antiAliasingIndex(const std::string& name)
{
    return name == "taa" ? 1 : (name == "off" ? 2 : 0);
}

mh::AntiAliasing antiAliasingOfIndex(int index)
{
    return index == 1 ? mh::AntiAliasing::Taa : (index == 2 ? mh::AntiAliasing::Off : mh::AntiAliasing::Smaa);
}

} // namespace


namespace editor_detail
{

mh::vector3 unproject(const mh::Matrix4& invViewProj, float ndcX, float ndcY, float ndcZ);

// Face/radius/height handles resize the selected primitive collider.
// Arrows at the shape center move Collider::center in node-local space.

ColliderHandleDrag g_colliderDrag;
bool g_colliderHandleHot = false;
int g_colliderHandleHotIndex = -1;
std::vector<ColliderHandleView> g_colliderHandleViews;

bool isImageFile(const std::filesystem::path& path);
bool isAudioFile(const std::filesystem::path& path);
bool isWavFile(const std::filesystem::path& path);

std::string foldAscii(std::string text)
{
    for (char& c : text)
    {
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    }
    return text;
}
bool isLibraryBrowserType(const std::string& type);
bool fieldNameEndsWith(const char* name, const char* suffix);
bool drawProjectImageField(const char* label, std::string& value, const std::filesystem::path& contentDir);
bool ensureBehaviourProjectFiles(const std::filesystem::path& project, std::string& error);


// Reads the file of a prefab of the project by its id, or null when there is none.
using PrefabReader = std::function<const nlohmann::json*(const std::string&)>;

// A linked instance of a prefab is written as its link and what was changed in it, each
// change with the path of what it changes (Scene::collapsePrefabLinks). What such a path
// is: 1 the position, rotation or scale of a node under the instance, 2 the time of an
// Animator on the instance or under it (the only object that writes "time"), 3 whether an
// object on the instance or under it is playing, 0 anything else.
int poseOverrideKind(const nlohmann::json& op)
{
    if (!op.is_object() || !op.contains("path") || !op["path"].is_string())
    {
        return 0;
    }
    const std::string& path = op["path"].get_ref<const std::string&>();
    std::vector<std::string> parts;
    for (std::size_t at = 0; at < path.size();)
    {
        const std::size_t next = path.find('/', at + 1);
        parts.push_back(path.substr(at + 1, next == std::string::npos ? std::string::npos : next - at - 1));
        at = next == std::string::npos ? path.size() : next;
    }
    const auto index = [](const std::string& part) {
        return !part.empty() && part.find_first_not_of("0123456789") == std::string::npos;
    };
    std::size_t at = 0;
    while (at + 1 < parts.size() && parts[at] == "children" && index(parts[at + 1]))
    {
        at += 2;
    }
    if (at + 1 == parts.size() && (parts[at] == "position" || parts[at] == "rotation" || parts[at] == "scale"))
    {
        return 1;
    }
    if (at + 3 == parts.size() && parts[at] == "objects" && index(parts[at + 1]) && parts[at + 2] == "time")
    {
        return 2;
    }
    if (at + 3 == parts.size() && parts[at] == "objects" && index(parts[at + 1]) && parts[at + 2] == "playing")
    {
        return 3;
    }
    return 0;
}

// True for the change of a linked instance that says whether a particle emitter is playing.
// Sprites, Animators and sounds have a "playing" too, so the object's type is read from the
// instance's prefab, where the change's path leads.
bool particlesPlayingOverride(const nlohmann::json& instance, const nlohmann::json& op, const PrefabReader& reader)
{
    if (poseOverrideKind(op) != 3 || !reader || !instance.contains("prefab") || !instance["prefab"].is_string())
    {
        return false;
    }
    const nlohmann::json* prefab = reader(instance["prefab"].get_ref<const std::string&>());
    if (!prefab)
    {
        return false;
    }
    const std::string& path = op["path"].get_ref<const std::string&>();
    try
    {
        const nlohmann::json::json_pointer at(path.substr(0, path.rfind('/')));
        if (!prefab->contains(at))
        {
            return false;
        }
        const nlohmann::json& object = prefab->at(at);
        return object.is_object() && object.value("type", "") == "particles";
    }
    catch (const std::exception&)
    {
        return false;
    }
}

// True for the change of a linked instance that says which frame a sprite shows. Read from
// the instance's prefab as above: "frame" is a sprite's when the object there is one.
bool spriteFrameOverride(const nlohmann::json& instance, const nlohmann::json& op, const PrefabReader& reader)
{
    if (!reader || !op.is_object() || !op.contains("path") || !op["path"].is_string()
        || !instance.contains("prefab") || !instance["prefab"].is_string())
    {
        return false;
    }
    const std::string& path = op["path"].get_ref<const std::string&>();
    constexpr const char* kEnd = "/frame";
    constexpr std::size_t kEndLength = 6;
    if (path.size() <= kEndLength || path.compare(path.size() - kEndLength, kEndLength, kEnd) != 0)
    {
        return false;
    }
    const nlohmann::json* prefab = reader(instance["prefab"].get_ref<const std::string&>());
    if (!prefab)
    {
        return false;
    }
    try
    {
        const nlohmann::json::json_pointer at(path.substr(0, path.size() - kEndLength));
        if (!prefab->contains(at))
        {
            return false;
        }
        const nlohmann::json& object = prefab->at(at);
        return object.is_object() && object.value("type", "") == "sprite";
    }
    catch (const std::exception&)
    {
        return false;
    }
}

// Takes out of a linked instance's changes those that are not edits: whether a particle
// emitter is playing and, with `playback`, all that playback moves: the poses under the
// instance, the time of an Animator, whether an object is playing and a sprite's frame.
void eraseInstanceTransients(nlohmann::json& node, const PrefabReader& reader, bool playback)
{
    if (!node.contains("prefab") || !node.contains("overrides") || !node["overrides"].is_array())
    {
        return;
    }
    nlohmann::json kept = nlohmann::json::array();
    for (auto& op : node["overrides"])
    {
        if ((playback && (poseOverrideKind(op) != 0 || spriteFrameOverride(node, op, reader)))
            || particlesPlayingOverride(node, op, reader))
        {
            continue;
        }
        kept.push_back(std::move(op));
    }
    if (kept.empty())
    {
        node.erase("overrides");
    }
    else
    {
        node["overrides"] = std::move(kept);
    }
}

void eraseParticlesPlaying(nlohmann::json& node, const PrefabReader& reader)
{
    if (!node.is_object())
    {
        return;
    }
    // A linked instance holds no objects: an emitter of its own is among its changes.
    eraseInstanceTransients(node, reader, false);
    if (node.contains("objects") && node["objects"].is_array())
    {
        for (auto& object : node["objects"])
        {
            if (object.is_object() && object.value("type", "") == "particles")
            {
                object.erase("playing");
            }
        }
    }
    if (node.contains("children") && node["children"].is_array())
    {
        for (auto& child : node["children"])
        {
            eraseParticlesPlaying(child, reader);
        }
    }
}

// Takes out of a node's export what playback moves in the editor while nothing is edited:
// the pose of every node, the time of an Animator, the frame of a sprite, and whether an
// Animator, a sprite, a sound or a particle emitter is playing. For asking whether the
// scene differs from the one that was saved: an edit of one of these is told by the
// history (Editor::sceneEditedSinceBaseline), and a scene with an Animator that plays is
// never twice the same in them.
void erasePlayback(nlohmann::json& node, const PrefabReader& reader)
{
    if (!node.is_object())
    {
        return;
    }
    node.erase("position");
    node.erase("rotation");
    node.erase("scale");
    eraseInstanceTransients(node, reader, true);
    if (node.contains("objects") && node["objects"].is_array())
    {
        for (auto& object : node["objects"])
        {
            if (!object.is_object())
            {
                continue;
            }
            const std::string type = object.value("type", "");
            if (type == "particles" || type == "sound")
            {
                object.erase("playing");
            }
            else if (type == "animator")
            {
                object.erase("playing");
                object.erase("time");
            }
            else if (type == "sprite")
            {
                object.erase("playing");
                object.erase("frame");
            }
        }
    }
    if (node.contains("children") && node["children"].is_array())
    {
        for (auto& child : node["children"])
        {
            erasePlayback(child, reader);
        }
    }
}

// The history holds two exports as the same when they differ only in the time of an
// Animator and in whether a particle emitter is playing: playback moves both, and the
// snapshots it keeps have them so a restore does not restart a clip at frame 0 or force
// particles back on. In a linked instance the two are among its changes.

// The key of one of a node's objects that the history leaves out, or null.
const char* historyTransientKey(const nlohmann::json& object)
{
    const auto type = object.find("type");
    if (type == object.end() || !type->is_string())
    {
        return nullptr;
    }
    const std::string& name = type->get_ref<const std::string&>();
    if (name == "particles")
    {
        return "playing";
    }
    return name == "animator" ? "time" : nullptr;
}

// Whether two of a node's objects are the same but for that key.
bool historyObjectSame(const nlohmann::json& a, const nlohmann::json& b)
{
    if (!a.is_object() || !b.is_object())
    {
        return a == b;
    }
    const char* dropA = historyTransientKey(a);
    const char* dropB = historyTransientKey(b);
    std::size_t kept = 0;
    for (auto it = a.begin(); it != a.end(); ++it)
    {
        if (dropA && it.key() == dropA)
        {
            continue;
        }
        ++kept;
        if (dropB && it.key() == dropB)
        {
            return false;
        }
        const auto other = b.find(it.key());
        if (other == b.end() || *other != it.value())
        {
            return false;
        }
    }
    return kept == b.size() - ((dropB && b.contains(dropB)) ? 1u : 0u);
}

// What the history compares under a node's "overrides": the changes of a linked instance
// that are edits, or what the node has there when it is no instance's list.
struct HistoryOverrides
{
    bool present = false;
    bool instance = false;
    std::vector<const nlohmann::json*> kept;
    const nlohmann::json* raw = nullptr;
};

HistoryOverrides historyOverrides(const nlohmann::json& node, const PrefabReader& reader)
{
    HistoryOverrides out;
    const auto list = node.find("overrides");
    if (list == node.end())
    {
        return out;
    }
    if (!node.contains("prefab") || !list->is_array())
    {
        out.present = true;
        out.raw = &*list;
        return out;
    }
    out.instance = true;
    for (const auto& op : *list)
    {
        if (poseOverrideKind(op) != 2 && !particlesPlayingOverride(node, op, reader))
        {
            out.kept.push_back(&op);
        }
    }
    out.present = !out.kept.empty();
    return out;
}

// Whether two nodes are the same for the history. It compares them as they are: a copy
// of the scene to take the keys out of costs about what the frame's whole export does, and
// this is asked in every frame in which playback moved something.
bool historyNodeSame(const nlohmann::json& a, const nlohmann::json& b, const PrefabReader& reader)
{
    if (!a.is_object() || !b.is_object())
    {
        return a == b;
    }
    std::size_t others = 0;
    for (auto it = a.begin(); it != a.end(); ++it)
    {
        const std::string& key = it.key();
        if (key == "overrides")
        {
            continue;
        }
        ++others;
        const auto found = b.find(key);
        if (found == b.end())
        {
            return false;
        }
        const nlohmann::json& left = it.value();
        const nlohmann::json& right = *found;
        const bool objects = key == "objects";
        if ((objects || key == "children") && (left.is_array() || right.is_array()))
        {
            if (!left.is_array() || !right.is_array() || left.size() != right.size())
            {
                return false;
            }
            for (std::size_t i = 0; i < left.size(); ++i)
            {
                if (!(objects ? historyObjectSame(left[i], right[i]) : historyNodeSame(left[i], right[i], reader)))
                {
                    return false;
                }
            }
            continue;
        }
        if (left != right)
        {
            return false;
        }
    }
    if (others != b.size() - (b.contains("overrides") ? 1u : 0u))
    {
        return false;
    }
    const HistoryOverrides mine = historyOverrides(a, reader);
    const HistoryOverrides theirs = historyOverrides(b, reader);
    if (mine.present != theirs.present)
    {
        return false;
    }
    if (!mine.present)
    {
        return true;
    }
    if (!mine.instance || !theirs.instance)
    {
        // One of them at least is no instance's list. Both as they are, or the two differ:
        // an instance's list is an array on a node with a link, and the other is not that.
        return !mine.instance && !theirs.instance && *mine.raw == *theirs.raw;
    }
    if (mine.kept.size() != theirs.kept.size())
    {
        return false;
    }
    for (std::size_t i = 0; i < mine.kept.size(); ++i)
    {
        if (*mine.kept[i] != *theirs.kept[i])
        {
            return false;
        }
    }
    return true;
}

// Whether two lists of nodes are the same for the history.
bool historyNodesSame(const nlohmann::json& a, const nlohmann::json& b, const PrefabReader& reader)
{
    if (a == b)
    {
        return true;
    }
    // Not two lists: nothing is taken out of either, and they are not the same.
    if (!a.is_array() || !b.is_array() || a.size() != b.size())
    {
        return false;
    }
    for (std::size_t i = 0; i < a.size(); ++i)
    {
        if (!historyNodeSame(a[i], b[i], reader))
        {
            return false;
        }
    }
    return true;
}

void copyPoseFields(const nlohmann::json& from, nlohmann::json& to)
{
    if (!from.is_object() || !to.is_object())
    {
        return;
    }
    if (from.contains("position"))
    {
        to["position"] = from["position"];
    }
    else
    {
        to.erase("position");
    }
    if (from.contains("rotation"))
    {
        to["rotation"] = from["rotation"];
    }
    else
    {
        to.erase("rotation");
    }
    if (from.contains("scale"))
    {
        to["scale"] = from["scale"];
    }
    else
    {
        to.erase("scale");
    }
    // A linked instance holds no nodes, only what was changed in it: the poses under it and
    // the time of its Animators are among those changes. `to` takes those of `from` and
    // keeps its others. With the same others it ends as `from` is, in the same order.
    if (from.contains("prefab") && to.contains("prefab") && from["prefab"] == to["prefab"])
    {
        nlohmann::json others = nlohmann::json::array();
        if (to.contains("overrides") && to["overrides"].is_array())
        {
            for (const auto& op : to["overrides"])
            {
                if (poseOverrideKind(op) == 0)
                {
                    others.push_back(op);
                }
            }
        }
        nlohmann::json fromOthers = nlohmann::json::array();
        nlohmann::json fromPoses = nlohmann::json::array();
        const bool fromHas = from.contains("overrides") && from["overrides"].is_array();
        if (fromHas)
        {
            for (const auto& op : from["overrides"])
            {
                (poseOverrideKind(op) == 0 ? fromOthers : fromPoses).push_back(op);
            }
        }
        nlohmann::json merged;
        if (others == fromOthers)
        {
            merged = fromHas ? from["overrides"] : nlohmann::json::array();
        }
        else
        {
            merged = std::move(others);
            for (auto& op : fromPoses)
            {
                merged.push_back(std::move(op));
            }
        }
        if (merged.empty())
        {
            to.erase("overrides");
        }
        else
        {
            to["overrides"] = std::move(merged);
        }
        return;
    }
    if (from.contains("objects") && to.contains("objects") && from["objects"].is_array()
        && to["objects"].is_array() && from["objects"].size() == to["objects"].size())
    {
        for (std::size_t i = 0; i < to["objects"].size(); ++i)
        {
            nlohmann::json& toObject = to["objects"][i];
            const nlohmann::json& fromObject = from["objects"][i];
            if (!toObject.is_object() || !fromObject.is_object())
            {
                continue;
            }
            if (toObject.value("type", "") == "animator" && fromObject.value("type", "") == "animator")
            {
                if (fromObject.contains("time"))
                {
                    toObject["time"] = fromObject["time"];
                }
                else
                {
                    toObject.erase("time");
                }
            }
        }
    }
    if (!from.contains("children") || !to.contains("children") || !from["children"].is_array()
        || !to["children"].is_array() || from["children"].size() != to["children"].size())
    {
        return;
    }
    for (std::size_t i = 0; i < to["children"].size(); ++i)
    {
        copyPoseFields(from["children"][i], to["children"][i]);
    }
}

void copyPoseFieldsArray(const nlohmann::json& from, nlohmann::json& to)
{
    if (!from.is_array() || !to.is_array() || from.size() != to.size())
    {
        return;
    }
    for (std::size_t i = 0; i < to.size(); ++i)
    {
        copyPoseFields(from[i], to[i]);
    }
}

// The poses that `from` has under one node, put on `to`: those of the nodes below it and
// the time of its Animators. `chain` is the way to the node from a top node down: at each
// step, which of the nodes in the list. The node's own position, rotation and scale stay as
// `to` has them. Where the way leads into a linked instance, the poses are among that
// instance's changes and all of them are taken. Nothing is copied when the two lists do
// not hold the same node at that place: another count of nodes on the way, or another name.
void copyPoseFieldsUnder(const nlohmann::json& from, nlohmann::json& to, const std::vector<std::size_t>& chain)
{
    const auto sameName = [](const nlohmann::json& a, const nlohmann::json& b) {
        if (!a.is_object() || !b.is_object())
        {
            return false;
        }
        const auto mine = a.find("name");
        const auto theirs = b.find("name");
        return (mine == a.end() && theirs == b.end()) || (mine != a.end() && theirs != b.end() && *mine == *theirs);
    };
    const nlohmann::json* fromList = &from;
    nlohmann::json* toList = &to;
    for (std::size_t depth = 0; depth < chain.size(); ++depth)
    {
        if (!fromList->is_array() || !toList->is_array() || fromList->size() != toList->size())
        {
            return;
        }
        const std::size_t at = chain[depth];
        if (at >= toList->size() || !sameName((*fromList)[at], (*toList)[at]))
        {
            return;
        }
        const nlohmann::json& fromNode = (*fromList)[at];
        nlohmann::json& toNode = (*toList)[at];
        const bool instance = fromNode.contains("prefab") && toNode.contains("prefab") && fromNode["prefab"] == toNode["prefab"];
        if (instance || depth + 1 == chain.size())
        {
            nlohmann::json own = nlohmann::json::object();
            for (const char* key : {"position", "rotation", "scale"})
            {
                if (toNode.contains(key))
                {
                    own[key] = toNode[key];
                }
            }
            copyPoseFields(fromNode, toNode);
            for (const char* key : {"position", "rotation", "scale"})
            {
                if (own.contains(key))
                {
                    toNode[key] = own[key];
                }
                else
                {
                    toNode.erase(key);
                }
            }
            return;
        }
        if (!fromNode.contains("children") || !toNode.contains("children"))
        {
            return;
        }
        fromList = &fromNode["children"];
        toList = &toNode["children"];
    }
}

bool sameVec3(const mh::vector3& a, const mh::vector3& b)
{
    return a.x == b.x && a.y == b.y && a.z == b.z;
}

bool sameSky(const mh::SkySettings& a, const mh::SkySettings& b)
{
    return a.enabled == b.enabled && sameVec3(a.zenith, b.zenith) && sameVec3(a.horizon, b.horizon) &&
           sameVec3(a.ground, b.ground) && a.intensity == b.intensity &&
           a.ambientIntensity == b.ambientIntensity && a.sunSize == b.sunSize && a.occlusion == b.occlusion;
}

bool sameSoftToon(const mh::SoftToonSettings& a, const mh::SoftToonSettings& b)
{
    return sameVec3(a.shade, b.shade) && a.threshold == b.threshold && a.edge == b.edge && a.rim == b.rim &&
           sameVec3(a.ink, b.ink) && a.line == b.line;
}

bool sameWatercolor(const mh::WatercolorSettings& a, const mh::WatercolorSettings& b)
{
    return a.vignette == b.vignette && a.hatchInterval == b.hatchInterval && a.fadeDistance == b.fadeDistance &&
           sameVec3(a.shade, b.shade) && a.hatch == b.hatch && a.line == b.line && sameVec3(a.ink, b.ink) &&
           a.boil == b.boil && a.paperInterval == b.paperInterval && a.surface == b.surface;
}

bool samePencil(const mh::PencilSettings& a, const mh::PencilSettings& b)
{
    return a.tones == b.tones && sameVec3(a.shade, b.shade) && a.line == b.line && sameVec3(a.ink, b.ink) &&
           a.boil == b.boil && a.redrawInterval == b.redrawInterval && a.fadeDistance == b.fadeDistance &&
           a.clouds == b.clouds && a.surface == b.surface;
}

bool sameComic(const mh::ComicSettings& a, const mh::ComicSettings& b)
{
    return a.threshold == b.threshold && sameVec3(a.shade, b.shade) && sameVec3(a.ink, b.ink) && a.line == b.line &&
           a.detail == b.detail && a.highlight == b.highlight && a.lineRelative == b.lineRelative &&
           a.highlightSize == b.highlightSize && a.inkFadeStart == b.inkFadeStart && a.inkFadeEnd == b.inkFadeEnd &&
           a.halftone == b.halftone && a.halftoneSize == b.halftoneSize;
}

bool sameToon(const mh::ToonSettings& a, const mh::ToonSettings& b)
{
    return a.litThreshold == b.litThreshold && a.midThreshold == b.midThreshold && a.midTone == b.midTone &&
           a.brightness == b.brightness && sameVec3(a.shade, b.shade) && a.highlight == b.highlight && a.rim == b.rim &&
           a.highlightSize == b.highlightSize && a.rimWidth == b.rimWidth;
}

bool sameFog(const mh::FogSettings& a, const mh::FogSettings& b)
{
    return a.enabled == b.enabled && a.mode == b.mode && sameVec3(a.color, b.color) && a.skyColor == b.skyColor &&
           a.density == b.density && a.start == b.start && a.end == b.end && a.height == b.height &&
           a.heightFalloff == b.heightFalloff && a.maxOpacity == b.maxOpacity && a.sunGlow == b.sunGlow &&
           a.sunGlowFocus == b.sunGlowFocus && a.shadow == b.shadow && a.lightGlow == b.lightGlow;
}

bool sameLightShafts(const mh::LightShaftSettings& a, const mh::LightShaftSettings& b)
{
    return a.enabled == b.enabled && a.intensity == b.intensity && a.density == b.density &&
           a.distance == b.distance && a.anisotropy == b.anisotropy;
}

bool sameGrade(const mh::ColorGradeSettings& a, const mh::ColorGradeSettings& b)
{
    return a.lut == b.lut && a.strength == b.strength;
}

bool sameGradeBlend(const mh::ColorGradeBlend& a, const mh::ColorGradeBlend& b)
{
    return a.lut == b.lut && a.amount == b.amount;
}

bool sameSkyImage(const mh::SkyImageSettings& a, const mh::SkyImageSettings& b)
{
    for (int face = 0; face < mh::kSkyFaceCount; ++face)
    {
        if (a.faces[face] != b.faces[face])
        {
            return false;
        }
    }
    return a.panorama == b.panorama && a.rotation == b.rotation;
}

// The folder of a project where colour grade tables are looked for.
const char* const kGradeFolder = "luts";
// The folder of a project where the sky's pictures are looked for.
const char* const kSkyFolder = "skies";

// The pictures in a project's skies folder, as the scene names them: "skies/<file>".
std::vector<std::string> listSkyPictures(const std::filesystem::path& folder)
{
    std::vector<std::string> files;
    std::error_code ec;
    if (!std::filesystem::is_directory(folder, ec))
    {
        return files;
    }
    for (const auto& entry : std::filesystem::directory_iterator(folder, ec))
    {
        std::string ext = genericUtf8Path(entry.path().extension());
        for (char& c : ext)
        {
            c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        }
        if (!entry.is_regular_file(ec) ||
            (ext != ".png" && ext != ".jpg" && ext != ".jpeg" && ext != ".tga" && ext != ".bmp"))
        {
            continue;
        }
        files.push_back(std::string(kSkyFolder) + "/" + genericUtf8Path(entry.path().filename()));
    }
    std::sort(files.begin(), files.end());
    return files;
}

// Sets of six faces among those pictures, found by the names of the files: a common start
// and _Right, _Left, _Up, _Down, _Front, _Back (any case, any of _ - or space before it).
// Each set is its start and the six files in face order.
std::vector<std::pair<std::string, std::array<std::string, 6>>> skyFaceSets(const std::vector<std::string>& files)
{
    std::map<std::string, std::array<std::string, 6>> found;
    for (const std::string& file : files)
    {
        const std::size_t slash = file.rfind('/');
        const std::size_t dot = file.rfind('.');
        const std::string stem = file.substr(slash + 1, dot == std::string::npos ? std::string::npos : dot - slash - 1);
        std::string lower = stem;
        for (char& c : lower)
        {
            c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        }
        for (int face = 0; face < mh::kSkyFaceCount; ++face)
        {
            const std::string suffix = mh::skyFaceName(face);
            if (lower.size() < suffix.size() || lower.compare(lower.size() - suffix.size(), suffix.size(), suffix) != 0)
            {
                continue;
            }
            std::string start = stem.substr(0, stem.size() - suffix.size());
            while (!start.empty() && (start.back() == '_' || start.back() == '-' || start.back() == ' '))
            {
                start.pop_back();
            }
            found[start][static_cast<std::size_t>(face)] = file;
            break;
        }
    }
    std::vector<std::pair<std::string, std::array<std::string, 6>>> sets;
    for (const auto& entry : found)
    {
        bool whole = true;
        for (const std::string& face : entry.second)
        {
            whole = whole && !face.empty();
        }
        if (whole)
        {
            sets.emplace_back(entry.first, entry.second);
        }
    }
    return sets;
}

bool sameVec2(const mh::vector2& a, const mh::vector2& b)
{
    return a.x == b.x && a.y == b.y;
}

bool sameTween(const mh::ui::DocumentWidget::TweenDesc& a, const mh::ui::DocumentWidget::TweenDesc& b)
{
    return a.property == b.property && a.style == b.style && a.ease == b.ease && a.duration == b.duration
        && a.fromX == b.fromX && a.fromY == b.fromY && a.toX == b.toX && a.toY == b.toY && a.from == b.from
        && a.to == b.to && a.playOnStart == b.playOnStart;
}

bool sameWidget(const mh::ui::DocumentWidget& a, const mh::ui::DocumentWidget& b)
{
    if (a.tweens.size() != b.tweens.size() || a.scrollContent != b.scrollContent)
    {
        return false;
    }
    for (std::size_t i = 0; i < a.tweens.size(); ++i)
    {
        if (!sameTween(a.tweens[i], b.tweens[i]))
        {
            return false;
        }
    }
    // The margins of a stretched anchor, and how the widget lays out its children.
    for (int side = 0; side < 4; ++side)
    {
        if (a.anchorMargin[side] != b.anchorMargin[side] || a.layoutPadding[side] != b.layoutPadding[side])
        {
            return false;
        }
    }
    if (a.layout != b.layout || a.layoutSpacing != b.layoutSpacing || a.layoutAlign != b.layoutAlign ||
        a.layoutColumns != b.layoutColumns || a.layoutFit != b.layoutFit)
    {
        return false;
    }
    // Its colour effects and their tint.
    for (int slot = 0; slot < mh::Sprite::kMaxSpriteFx; ++slot)
    {
        if (a.uiFx[slot].id != b.uiFx[slot].id || a.uiFx[slot].amount != b.uiFx[slot].amount ||
            a.uiFx[slot].speed != b.uiFx[slot].speed)
        {
            return false;
        }
    }
    if (!sameVec3(a.uiFxColor, b.uiFxColor))
    {
        return false;
    }
    return a.id == b.id && a.type == b.type && a.parentId == b.parentId && a.depth == b.depth && a.x == b.x
        && a.y == b.y && a.w == b.w && a.h == b.h && a.alpha == b.alpha && sameVec3(a.color, b.color)
        && a.visible == b.visible && a.raycastTarget == b.raycastTarget && a.enabled == b.enabled
        && a.anchor == b.anchor && a.anchorOffsetX == b.anchorOffsetX && a.anchorOffsetY == b.anchorOffsetY
        && a.atlas == b.atlas && a.sprite == b.sprite && a.spriteType == b.spriteType
        && a.fillAmount == b.fillAmount && a.fillDirection == b.fillDirection && a.fillInvert == b.fillInvert
        && a.flip == b.flip && sameVec3(a.normalColor, b.normalColor) && sameVec3(a.hoverColor, b.hoverColor)
        && sameVec3(a.pressedColor, b.pressedColor) && sameVec3(a.disabledColor, b.disabledColor)
        && a.hoverSprite == b.hoverSprite && a.pressedSprite == b.pressedSprite
        && a.disabledSprite == b.disabledSprite && a.onClick == b.onClick && a.value == b.value
        && sameVec3(a.offColor, b.offColor) && sameVec3(a.onColor, b.onColor) && a.onSprite == b.onSprite
        && a.offSprite == b.offSprite && a.group == b.group && a.onChanged == b.onChanged
        && a.sliderValue == b.sliderValue && sameVec3(a.trackColor, b.trackColor)
        && sameVec3(a.fillColor, b.fillColor) && a.thumb == b.thumb && a.thumbSize == b.thumbSize
        && sameVec3(a.thumbColor, b.thumbColor) && a.text == b.text && a.font == b.font
        && a.fontSize == b.fontSize && a.align == b.align && a.effect == b.effect
        && sameVec3(a.effectColor, b.effectColor) && a.effectDistance == b.effectDistance
        && a.maxWidth == b.maxWidth && a.characterLimit == b.characterLimit && a.placeholder == b.placeholder
        && a.onSubmit == b.onSubmit && a.scrollMovement == b.scrollMovement && a.restrictWithin == b.restrictWithin
        && a.tooltip == b.tooltip && a.textKey == b.textKey && a.placeholderKey == b.placeholderKey
        && a.tooltipKey == b.tooltipKey && a.puppet == b.puppet && a.puppetExpression == b.puppetExpression
        && a.video == b.video && a.videoLoop == b.videoLoop && a.videoAutoplay == b.videoAutoplay
        && a.videoVolume == b.videoVolume && a.videoMuted == b.videoMuted && a.videoFit == b.videoFit;
}

bool sameWidgets(const std::vector<mh::ui::DocumentWidget>& a, const std::vector<mh::ui::DocumentWidget>& b)
{
    if (a.size() != b.size())
    {
        return false;
    }
    for (std::size_t i = 0; i < a.size(); ++i)
    {
        if (!sameWidget(a[i], b[i]))
        {
            return false;
        }
    }
    return true;
}

bool sameSprite(const mh::ui::SpriteData& a, const mh::ui::SpriteData& b)
{
    return a.name == b.name && a.x == b.x && a.y == b.y && a.w == b.w && a.h == b.h && a.borderL == b.borderL
        && a.borderR == b.borderR && a.borderT == b.borderT && a.borderB == b.borderB;
}

bool sameAtlases(const std::vector<mh::ui::DocumentAtlas>& a, const std::vector<mh::ui::DocumentAtlas>& b)
{
    if (a.size() != b.size())
    {
        return false;
    }
    for (std::size_t i = 0; i < a.size(); ++i)
    {
        if (a[i].id != b[i].id || a[i].image != b[i].image || a[i].sprites.size() != b[i].sprites.size())
        {
            return false;
        }
        for (std::size_t s = 0; s < a[i].sprites.size(); ++s)
        {
            if (!sameSprite(a[i].sprites[s], b[i].sprites[s]))
            {
                return false;
            }
        }
    }
    return true;
}

bool nodeUnderRoot(const mh::Node* node, const mh::Node* root)
{
    if (!node || !root)
    {
        return false;
    }
    for (const mh::Node* current = node; current; current = current->parent())
    {
        if (current == root)
        {
            return true;
        }
    }
    return false;
}

bool canReparentNode(
    const mh::Node* source,
    const mh::Node* target,
    const mh::Node* sceneRoot,
    const char** reasonOut)
{
    if (reasonOut)
    {
        *reasonOut = nullptr;
    }
    if (!source || !target || !sceneRoot)
    {
        if (reasonOut)
        {
            *reasonOut = "Invalid reparent";
        }
        return false;
    }
    // Reject dangling Node* (Delete / scene reload mid-drag).
    if (!nodeUnderRoot(source, sceneRoot) || !nodeUnderRoot(target, sceneRoot))
    {
        if (reasonOut)
        {
            *reasonOut = "Reparent nodes not in scene";
        }
        return false;
    }
    if (source->parent() == nullptr)
    {
        if (reasonOut)
        {
            *reasonOut = "Cannot reparent root";
        }
        return false;
    }
    if (source == target)
    {
        if (reasonOut)
        {
            *reasonOut = "Cannot reparent onto self";
        }
        return false;
    }
    for (const mh::Node* ancestor = target->parent(); ancestor; ancestor = ancestor->parent())
    {
        if (ancestor == source)
        {
            if (reasonOut)
            {
                *reasonOut = "Cannot reparent onto descendant";
            }
            return false;
        }
    }
    if (source->parent() == target)
    {
        if (reasonOut)
        {
            *reasonOut = "Already a child of target";
        }
        return false;
    }
    if (source->scene() != target->scene())
    {
        if (reasonOut)
        {
            *reasonOut = "Cannot reparent across scenes";
        }
        return false;
    }
    return true;
}

constexpr float kHelperIconRadiusPx = 12.f;
constexpr float kHelperIconRadiusMinPx = 8.f;
constexpr float kHelperIconRadiusMaxPx = 14.f;
constexpr float kFrontEps = 1.0e-4f;

float helperIconRadiusPx()
{
    return std::clamp(kHelperIconRadiusPx, kHelperIconRadiusMinPx, kHelperIconRadiusMaxPx);
}

float clipWOf(const mh::Matrix4& viewProj, const mh::vector3& world)
{
    return viewProj.m[3] * world.x + viewProj.m[7] * world.y + viewProj.m[11] * world.z +
           viewProj.m[15];
}

bool projectWorldToViewport(
    const mh::Matrix4& viewProj,
    const mh::vector3& world,
    const ImVec2& origin,
    const ImVec2& size,
    ImVec2& outScreen,
    float* outClipW)
{
    const float clipX =
        viewProj.m[0] * world.x + viewProj.m[4] * world.y + viewProj.m[8] * world.z + viewProj.m[12];
    const float clipY =
        viewProj.m[1] * world.x + viewProj.m[5] * world.y + viewProj.m[9] * world.z + viewProj.m[13];
    const float clipZ =
        viewProj.m[2] * world.x + viewProj.m[6] * world.y + viewProj.m[10] * world.z + viewProj.m[14];
    const float clipW = clipWOf(viewProj, world);
    (void)clipZ;
    if (clipW < kFrontEps)
    {
        return false;
    }
    const float invW = 1.f / clipW;
    outScreen.x = origin.x + (clipX * invW + 1.f) * 0.5f * size.x;
    outScreen.y = origin.y + (1.f - clipY * invW) * 0.5f * size.y;
    if (outClipW)
    {
        *outClipW = clipW;
    }
    return true;
}

// Project a world-space segment; clip to the camera plane if one endpoint is behind.
// Skip only when both endpoints are behind (clipW < kFrontEps).
bool projectWorldSegmentToViewport(
    const mh::Matrix4& viewProj,
    mh::vector3 a,
    mh::vector3 b,
    const ImVec2& origin,
    const ImVec2& size,
    ImVec2& out0,
    ImVec2& out1)
{
    float wa = clipWOf(viewProj, a);
    float wb = clipWOf(viewProj, b);
    if (wa < kFrontEps && wb < kFrontEps)
    {
        return false;
    }
    if (wa < kFrontEps)
    {
        const float t = (kFrontEps - wa) / (wb - wa);
        a = {a.x + (b.x - a.x) * t, a.y + (b.y - a.y) * t, a.z + (b.z - a.z) * t};
    }
    else if (wb < kFrontEps)
    {
        const float t = (kFrontEps - wb) / (wa - wb);
        b = {b.x + (a.x - b.x) * t, b.y + (a.y - b.y) * t, b.z + (a.z - b.z) * t};
    }
    return projectWorldToViewport(viewProj, a, origin, size, out0) &&
           projectWorldToViewport(viewProj, b, origin, size, out1);
}


HelperIconKind helperIconKindForNode(const mh::Node& node)
{
    HelperIconKind kind = HelperIconKind::None;
    for (const auto& object : node.objects())
    {
        if (!object)
        {
            continue;
        }
        if (object->asLight())
        {
            return HelperIconKind::Light;
        }
        if (object->asCamera())
        {
            kind = HelperIconKind::Camera;
        }
        else if (object->asParticleEmitter() && kind != HelperIconKind::Camera)
        {
            kind = HelperIconKind::Particle;
        }
        else if (object->asSound() && kind == HelperIconKind::None)
        {
            kind = HelperIconKind::Sound;
        }
        else if (object->asReactiveFog() && kind == HelperIconKind::None)
        {
            kind = HelperIconKind::Fog;
        }
    }
    return kind;
}

const char* helperIconLetter(HelperIconKind kind)
{
    switch (kind)
    {
    case HelperIconKind::Light:
        return "L";
    case HelperIconKind::Sound:
        return "S";
    case HelperIconKind::Particle:
        return "P";
    case HelperIconKind::Camera:
        return "C";
    case HelperIconKind::Fog:
        return "F";
    default:
        return "?";
    }
}

ImU32 helperIconFill(HelperIconKind kind, bool selected)
{
    switch (kind)
    {
    case HelperIconKind::Light:
        return selected ? IM_COL32(255, 230, 90, 230) : IM_COL32(240, 200, 60, 170);
    case HelperIconKind::Sound:
        return selected ? IM_COL32(90, 230, 160, 230) : IM_COL32(60, 200, 130, 170);
    case HelperIconKind::Particle:
        return selected ? IM_COL32(120, 220, 255, 230) : IM_COL32(80, 180, 230, 170);
    case HelperIconKind::Camera:
        return selected ? IM_COL32(180, 180, 255, 230) : IM_COL32(140, 140, 230, 170);
    case HelperIconKind::Fog:
        return selected ? IM_COL32(210, 225, 240, 230) : IM_COL32(170, 190, 210, 170);
    default:
        return IM_COL32(200, 200, 200, 170);
    }
}

ImU32 helperIconRing(bool selected)
{
    return selected ? IM_COL32(255, 255, 255, 255) : IM_COL32(20, 20, 20, 220);
}

ImU32 helperIconTint(HelperIconKind kind, bool selected)
{
    // Glyph alpha comes from the texture. Force an opaque tint.
    return (helperIconFill(kind, selected) & 0x00FFFFFFu) | 0xFF000000u;
}

// 32x32 white glyphs. Row 0 is the top. Uploaded so ImGui's default UV shows them upright.
struct HelperGlyph
{
    static constexpr int kSize = 32;
    std::uint8_t alpha[kSize * kSize]{};

    void cover(int x, int y, float coverage)
    {
        if (x < 0 || y < 0 || x >= kSize || y >= kSize)
        {
            return;
        }
        const int value = static_cast<int>(std::clamp(coverage, 0.f, 1.f) * 255.f + 0.5f);
        std::uint8_t& dst = alpha[y * kSize + x];
        if (value > static_cast<int>(dst))
        {
            dst = static_cast<std::uint8_t>(value);
        }
    }

    void disc(float cx, float cy, float radius)
    {
        const int x0 = static_cast<int>(std::floor(cx - radius - 1.f));
        const int y0 = static_cast<int>(std::floor(cy - radius - 1.f));
        const int x1 = static_cast<int>(std::ceil(cx + radius + 1.f));
        const int y1 = static_cast<int>(std::ceil(cy + radius + 1.f));
        for (int y = y0; y <= y1; ++y)
        {
            for (int x = x0; x <= x1; ++x)
            {
                const float dx = static_cast<float>(x) + 0.5f - cx;
                const float dy = static_cast<float>(y) + 0.5f - cy;
                cover(x, y, radius + 0.5f - std::sqrt(dx * dx + dy * dy));
            }
        }
    }

    void clearDisc(float cx, float cy, float radius)
    {
        const int x0 = static_cast<int>(std::floor(cx - radius - 1.f));
        const int y0 = static_cast<int>(std::floor(cy - radius - 1.f));
        const int x1 = static_cast<int>(std::ceil(cx + radius + 1.f));
        const int y1 = static_cast<int>(std::ceil(cy + radius + 1.f));
        const float r2 = radius * radius;
        for (int y = y0; y <= y1; ++y)
        {
            for (int x = x0; x <= x1; ++x)
            {
                if (x < 0 || y < 0 || x >= kSize || y >= kSize)
                {
                    continue;
                }
                const float dx = static_cast<float>(x) + 0.5f - cx;
                const float dy = static_cast<float>(y) + 0.5f - cy;
                if (dx * dx + dy * dy <= r2)
                {
                    alpha[y * kSize + x] = 0;
                }
            }
        }
    }

    void stroke(float x0, float y0, float x1, float y1, float radius)
    {
        const float dx = x1 - x0;
        const float dy = y1 - y0;
        const float len = std::sqrt(dx * dx + dy * dy);
        const int steps = std::max(1, static_cast<int>(std::ceil(len * 2.f)));
        for (int i = 0; i <= steps; ++i)
        {
            const float t = static_cast<float>(i) / static_cast<float>(steps);
            disc(x0 + dx * t, y0 + dy * t, radius);
        }
    }
};

void bakeLightGlyph(HelperGlyph& g)
{
    g.disc(16.f, 16.f, 5.4f);
    for (int i = 0; i < 8; ++i)
    {
        const float angle = static_cast<float>(i) * (3.14159265f / 4.f);
        const float c = std::cos(angle);
        const float s = std::sin(angle);
        g.stroke(16.f + c * 8.2f, 16.f + s * 8.2f, 16.f + c * 13.4f, 16.f + s * 13.4f, 1.15f);
    }
}

void bakeSoundGlyph(HelperGlyph& g)
{
    for (int y = 11; y <= 21; ++y)
    {
        for (int x = 5; x <= 11; ++x)
        {
            g.cover(x, y, 1.f);
        }
    }
    for (int y = 8; y <= 24; ++y)
    {
        const float t = (static_cast<float>(y) - 8.f) / 16.f;
        const float bulge = 1.f - std::fabs(t * 2.f - 1.f);
        const int x1 = 12 + static_cast<int>(bulge * 7.f + 0.5f);
        for (int x = 11; x <= x1; ++x)
        {
            g.cover(x, y, 1.f);
        }
    }
    for (int ring = 0; ring < 2; ++ring)
    {
        const float radius = ring == 0 ? 6.2f : 9.0f;
        for (int i = 0; i <= 14; ++i)
        {
            const float angle = -1.05f + (2.1f * static_cast<float>(i) / 14.f);
            g.disc(19.5f + std::cos(angle) * radius, 16.f + std::sin(angle) * radius, 1.05f);
        }
    }
}

void bakeParticleGlyph(HelperGlyph& g)
{
    g.disc(16.f, 16.f, 2.5f);
    g.disc(8.f, 9.f, 1.7f);
    g.disc(23.f, 8.f, 1.5f);
    g.disc(25.f, 18.f, 1.9f);
    g.disc(19.f, 25.f, 1.6f);
    g.disc(8.f, 22.f, 1.6f);
    g.disc(14.f, 6.f, 1.25f);
}

void bakeCameraGlyph(HelperGlyph& g)
{
    for (int y = 12; y <= 23; ++y)
    {
        for (int x = 5; x <= 26; ++x)
        {
            g.cover(x, y, 1.f);
        }
    }
    for (int y = 8; y <= 12; ++y)
    {
        for (int x = 11; x <= 18; ++x)
        {
            g.cover(x, y, 1.f);
        }
    }
    g.disc(16.f, 17.5f, 5.1f);
    g.clearDisc(16.f, 17.5f, 2.7f);
}

GLuint g_helperIconTex[4] = {};
bool g_helperIconsReady = false;

GLuint uploadHelperGlyph(const HelperGlyph& glyph)
{
    std::uint8_t pixels[HelperGlyph::kSize * HelperGlyph::kSize * 4];
    for (int i = 0; i < HelperGlyph::kSize * HelperGlyph::kSize; ++i)
    {
        pixels[i * 4 + 0] = 255;
        pixels[i * 4 + 1] = 255;
        pixels[i * 4 + 2] = 255;
        pixels[i * 4 + 3] = glyph.alpha[i];
    }
    GLuint id = 0;
    glGenTextures(1, &id);
    if (id == 0)
    {
        return 0;
    }
    glBindTexture(GL_TEXTURE_2D, id);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glTexImage2D(
        GL_TEXTURE_2D,
        0,
        GL_RGBA8,
        HelperGlyph::kSize,
        HelperGlyph::kSize,
        0,
        GL_RGBA,
        GL_UNSIGNED_BYTE,
        pixels);
    glBindTexture(GL_TEXTURE_2D, 0);
    return id;
}

void ensureHelperIconTextures()
{
    if (g_helperIconsReady)
    {
        return;
    }
    g_helperIconsReady = true;
    HelperGlyph glyphs[4];
    bakeLightGlyph(glyphs[0]);
    bakeSoundGlyph(glyphs[1]);
    bakeParticleGlyph(glyphs[2]);
    bakeCameraGlyph(glyphs[3]);
    for (int i = 0; i < 4; ++i)
    {
        g_helperIconTex[i] = uploadHelperGlyph(glyphs[i]);
    }
}

struct LibraryThumb
{
    GLuint texture = 0;
    int width = 0;
    int height = 0;
    bool failed = false;
};

struct LibraryThumbView
{
    GLuint texture = 0;
    int width = 0;
    int height = 0;
};

std::unordered_map<std::string, LibraryThumb> g_libraryThumbs;

// When each tile sheet's file was last written, as it was when its picture was made, and
// when that was last looked at (ImGui's clock). No file: not there.
struct TileSheetSeen
{
    std::filesystem::file_time_type written{};
    bool there = false;
    double looked = -1.0;
};
std::unordered_map<std::string, TileSheetSeen> g_tileSheetSeen;
std::string g_libraryPreviewLoadedId;
std::vector<std::unique_ptr<mh::Asset>> g_libraryPreviewAssets;

void destroyLibraryThumbs()
{
    for (auto& entry : g_libraryThumbs)
    {
        if (entry.second.texture != 0)
        {
            glDeleteTextures(1, &entry.second.texture);
        }
    }
    g_libraryThumbs.clear();
    g_tileSheetSeen.clear();
}

// The name the picture of a tile map's sheet is kept under (Editor::tileSheetPicture): the
// file's, marked, since the library keeps a smaller picture of the same file.
std::string tileSheetThumbKey(const std::string& file)
{
    return "tilesheet:" + file;
}

void forgetLibraryThumbEntry(const std::string& key)
{
    const auto it = g_libraryThumbs.find(key);
    if (it == g_libraryThumbs.end())
    {
        return;
    }
    if (it->second.texture != 0)
    {
        glDeleteTextures(1, &it->second.texture);
    }
    g_libraryThumbs.erase(it);
}

// Forgets the pictures made of a file: the library's and the tile palette's.
void forgetLibraryThumb(const std::string& key)
{
    forgetLibraryThumbEntry(key);
    forgetLibraryThumbEntry(tileSheetThumbKey(key));
}


void clearLibraryMeshPreviewCache()
{
    g_libraryPreviewLoadedId.clear();
    g_libraryPreviewAssets.clear();
}

GLuint uploadRgbaTexture(const std::uint8_t* pixels, int width, int height)
{
    if (!pixels || width <= 0 || height <= 0)
    {
        return 0;
    }
    GLuint id = 0;
    glGenTextures(1, &id);
    if (id == 0)
    {
        return 0;
    }
    glBindTexture(GL_TEXTURE_2D, id);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, width, height, 0, GL_RGBA, GL_UNSIGNED_BYTE, pixels);
    glBindTexture(GL_TEXTURE_2D, 0);
    return id;
}

} // namespace

std::uint64_t Editor::uploadEditorTexture(const std::uint8_t* rgba, int width, int height)
{
    return uploadRgbaTexture(rgba, width, height);
}

void Editor::releaseEditorTexture(std::uint64_t texture)
{
    if (texture != 0)
    {
        const GLuint id = static_cast<GLuint>(texture);
        glDeleteTextures(1, &id);
    }
}

namespace editor_detail
{

void boxDownsample(const mh::Image& src, int maxEdge, std::vector<std::uint8_t>& out, int& outW, int& outH)
{
    outW = src.width;
    outH = src.height;
    const int longest = std::max(outW, outH);
    if (longest > maxEdge && maxEdge > 0)
    {
        const float scale = static_cast<float>(maxEdge) / static_cast<float>(longest);
        outW = std::max(1, static_cast<int>(std::lround(static_cast<float>(src.width) * scale)));
        outH = std::max(1, static_cast<int>(std::lround(static_cast<float>(src.height) * scale)));
    }
    out.assign(static_cast<std::size_t>(outW) * static_cast<std::size_t>(outH) * 4u, 0);
    for (int y = 0; y < outH; ++y)
    {
        int y0 = y * src.height / outH;
        int y1 = (y + 1) * src.height / outH;
        if (y1 <= y0)
        {
            y1 = y0 + 1;
        }
        if (y1 > src.height)
        {
            y1 = src.height;
        }
        for (int x = 0; x < outW; ++x)
        {
            int x0 = x * src.width / outW;
            int x1 = (x + 1) * src.width / outW;
            if (x1 <= x0)
            {
                x1 = x0 + 1;
            }
            if (x1 > src.width)
            {
                x1 = src.width;
            }
            int acc[4] = {};
            int count = 0;
            for (int sy = y0; sy < y1; ++sy)
            {
                const std::uint8_t* row = src.pixels.data() + (static_cast<std::size_t>(sy) * static_cast<std::size_t>(src.width) + static_cast<std::size_t>(x0)) * 4u;
                for (int sx = x0; sx < x1; ++sx)
                {
                    acc[0] += row[0];
                    acc[1] += row[1];
                    acc[2] += row[2];
                    acc[3] += row[3];
                    row += 4;
                    ++count;
                }
            }
            std::uint8_t* dst = out.data() + (static_cast<std::size_t>(y) * static_cast<std::size_t>(outW) + static_cast<std::size_t>(x)) * 4u;
            if (count > 0)
            {
                dst[0] = static_cast<std::uint8_t>(acc[0] / count);
                dst[1] = static_cast<std::uint8_t>(acc[1] / count);
                dst[2] = static_cast<std::uint8_t>(acc[2] / count);
                dst[3] = static_cast<std::uint8_t>(acc[3] / count);
            }
        }
    }
}

LibraryThumbView libraryTextureThumb(
    const std::string& key, const std::filesystem::path& absolute, mh::ColorSpace colorSpace, int maxEdge = 128)
{
    const auto it = g_libraryThumbs.find(key);
    if (it != g_libraryThumbs.end())
    {
        if (it->second.failed)
        {
            return {};
        }
        return {it->second.texture, it->second.width, it->second.height};
    }
    LibraryThumb stored;
    mh::Image image;
    if (key.empty() || absolute.empty() || !mh::loadImage(absolute, image, colorSpace) || image.empty())
    {
        stored.failed = true;
        g_libraryThumbs.emplace(key, stored);
        return {};
    }
    std::vector<std::uint8_t> pixels;
    boxDownsample(image, maxEdge, pixels, stored.width, stored.height);
    stored.texture = uploadRgbaTexture(pixels.data(), stored.width, stored.height);
    stored.failed = stored.texture == 0;
    LibraryThumbView view;
    if (!stored.failed)
    {
        view.texture = stored.texture;
        view.width = stored.width;
        view.height = stored.height;
    }
    g_libraryThumbs.emplace(key, stored);
    return view;
}

void ensureLibraryPreviewMeshes(const LibraryAsset& asset, const std::filesystem::path& projectDir)
{
    if (g_libraryPreviewLoadedId == asset.id)
    {
        return;
    }
    g_libraryPreviewAssets.clear();
    g_libraryPreviewLoadedId = asset.id;
    std::vector<std::string> files;
    for (const LibraryPart& part : asset.parts)
    {
        if (part.meshFile.empty())
        {
            continue;
        }
        if (std::find(files.begin(), files.end(), part.meshFile) == files.end())
        {
            files.push_back(part.meshFile);
        }
    }
    if (files.empty() && !asset.file.empty())
    {
        files.push_back(asset.file);
    }
    for (const std::string& file : files)
    {
        std::filesystem::path path = pathFromUtf8(file);
        if (path.is_relative())
        {
            path = projectDir / path;
        }
        std::unique_ptr<mh::Asset> loaded = mh::Asset::load(path);
        const mh::Mesh* mesh = loaded ? loaded->mesh() : nullptr;
        if (!mesh || mesh->vertexCount() == 0 || mesh->indexCount() == 0)
        {
            continue;
        }
        g_libraryPreviewAssets.push_back(std::move(loaded));
    }
}

void destroyHelperIconTextures()
{
    destroyLibraryThumbs();
    clearLibraryMeshPreviewCache();
    for (GLuint& id : g_helperIconTex)
    {
        if (id != 0)
        {
            glDeleteTextures(1, &id);
            id = 0;
        }
    }
    g_helperIconsReady = false;
}

int helperIconTextureIndex(HelperIconKind kind)
{
    switch (kind)
    {
    case HelperIconKind::Light:
        return 0;
    case HelperIconKind::Sound:
        return 1;
    case HelperIconKind::Particle:
        return 2;
    case HelperIconKind::Camera:
        return 3;
    default:
        return -1;
    }
}

void collectHelperIconNodes(mh::Node& node, std::vector<mh::Node*>& out)
{
    if (helperIconKindForNode(node) != HelperIconKind::None)
    {
        out.push_back(&node);
    }
    for (const auto& child : node.children())
    {
        if (child)
        {
            collectHelperIconNodes(*child, out);
        }
    }
}

// Grouping line inside one element. Shorter than the content width.
void drawInsetSeparator()
{
    const float span = ImGui::GetContentRegionAvail().x;
    const float width = span * 0.62f;
    const ImVec2 origin = ImGui::GetCursorScreenPos();
    const float y = origin.y + ImGui::GetStyle().ItemSpacing.y * 0.35f;
    ImGui::GetWindowDrawList()->AddLine(
        ImVec2(origin.x, y),
        ImVec2(origin.x + width, y),
        ImGui::GetColorU32(ImGuiCol_Separator));
    ImGui::Dummy(ImVec2(0.0f, ImGui::GetStyle().ItemSpacing.y));
}

// Title bar for one inspector element. The arrow collapses the body. The close icon removes it.

ElementTitleBar drawElementTitleBar(const char* title, bool allowRemove)
{
    const ImGuiStyle& style = ImGui::GetStyle();
    const float width = std::max(1.0f, ImGui::GetContentRegionAvail().x);
    const float height = ImGui::GetFrameHeight();
    const ImVec2 origin = ImGui::GetCursorScreenPos();
    ImDrawList* draw = ImGui::GetWindowDrawList();
    const ImVec4 bg = ImGui::GetStyleColorVec4(ImGuiCol_WindowBg);
    constexpr float kLift = 0.22f;
    const ImVec4 tint(
        bg.x + (1.f - bg.x) * kLift,
        bg.y + (1.f - bg.y) * kLift,
        bg.z + (1.f - bg.z) * kLift,
        1.f);
    draw->AddRectFilled(origin, ImVec2(origin.x + width, origin.y + height), ImGui::GetColorU32(tint));

    const float buttonSize = height;
    const float edge = style.FramePadding.x * 0.5f;
    const ImVec2 buttonMin(origin.x + width - buttonSize - edge, origin.y);
    const float toggleWidth = std::max(1.f, buttonMin.x - origin.x);

    ImGui::PushID(title);
    ImGuiStorage* storage = ImGui::GetStateStorage();
    const ImGuiID openId = ImGui::GetID("##section_open");
    bool open = storage->GetInt(openId, 1) != 0;

    ImGui::SetCursorScreenPos(origin);
    if (ImGui::InvisibleButton("##toggle", ImVec2(toggleWidth, height)))
    {
        open = !open;
        storage->SetInt(openId, open ? 1 : 0);
    }
    const bool headerHot = ImGui::IsItemHovered() || ImGui::IsItemActive();
    if (headerHot)
    {
        draw->AddRectFilled(
            origin,
            ImVec2(origin.x + toggleWidth, origin.y + height),
            ImGui::GetColorU32(ImGui::IsItemActive() ? ImGuiCol_HeaderActive : ImGuiCol_HeaderHovered));
    }

    const float arrow = ImGui::GetFontSize();
    ImGui::RenderArrow(
        draw,
        ImVec2(origin.x + style.FramePadding.x, origin.y + (height - arrow) * 0.5f),
        ImGui::GetColorU32(ImGuiCol_Text),
        open ? ImGuiDir_Down : ImGuiDir_Right,
        0.70f);

    const ImVec2 textSize = ImGui::CalcTextSize(title);
    const float textX = origin.x + style.FramePadding.x + arrow;
    const float clipRight = std::max(textX, buttonMin.x - style.ItemInnerSpacing.x);
    draw->PushClipRect(ImVec2(textX, origin.y), ImVec2(clipRight, origin.y + height), true);
    draw->AddText(
        ImVec2(textX, origin.y + (height - textSize.y) * 0.5f),
        ImGui::GetColorU32(ImGuiCol_Text),
        title);
    draw->PopClipRect();

    ImGui::SetCursorScreenPos(buttonMin);
    ImGui::BeginDisabled(!allowRemove);
    const bool pressed = ImGui::InvisibleButton("##close", ImVec2(buttonSize, buttonSize));
    const bool hovered = allowRemove && ImGui::IsItemHovered();
    const bool active = allowRemove && ImGui::IsItemActive();
    const ImVec2 bmin = ImGui::GetItemRectMin();
    const ImVec2 bmax = ImGui::GetItemRectMax();
    ImGui::EndDisabled();
    ImGui::PopID();

    const ImVec2 center((bmin.x + bmax.x) * 0.5f, (bmin.y + bmax.y) * 0.5f);
    if (hovered || active)
    {
        draw->AddCircleFilled(
            center,
            buttonSize * 0.38f,
            ImGui::GetColorU32(active ? ImGuiCol_ButtonActive : ImGuiCol_ButtonHovered),
            16);
    }
    const float arm = buttonSize * 0.20f;
    const ImU32 cross = ImGui::GetColorU32(allowRemove ? ImGuiCol_Text : ImGuiCol_TextDisabled);
    draw->AddLine(
        ImVec2(center.x - arm, center.y - arm), ImVec2(center.x + arm, center.y + arm), cross, 1.35f);
    draw->AddLine(
        ImVec2(center.x + arm, center.y - arm), ImVec2(center.x - arm, center.y + arm), cross, 1.35f);

    ImGui::SetCursorScreenPos(ImVec2(origin.x, origin.y + height + style.ItemSpacing.y));
    return {open, allowRemove && pressed};
}

bool drawNodeObjectSectionHeader(const char* label, mh::NodeObject* object, mh::NodeObject*& toRemove)
{
    const ElementTitleBar bar = drawElementTitleBar(label);
    if (bar.remove)
    {
        toRemove = object;
    }
    return bar.open;
}

mh::Animator* animatorOnNode(const mh::Node* node)
{
    if (!node)
    {
        return nullptr;
    }
    for (const auto& object : node->objects())
    {
        if (mh::Animator* animator = object ? object->asAnimator() : nullptr)
        {
            return animator;
        }
    }
    return nullptr;
}

mh::GameObject* gameObjectOnNode(const mh::Node* node)
{
    if (!node)
    {
        return nullptr;
    }
    for (const auto& object : node->objects())
    {
        if (mh::GameObject* gameObject = object ? object->asGameObject() : nullptr)
        {
            return gameObject;
        }
    }
    return nullptr;
}

void collectSkinnedMeshes(const mh::Node* node, std::vector<const mh::Mesh*>& out)
{
    if (!node)
    {
        return;
    }
    if (mh::GameObject* object = gameObjectOnNode(node))
    {
        const mh::Mesh* mesh = object->mesh();
        if (mesh && mesh->hasSkin() && mesh->vertexCount() > 0 && mesh->indexCount() > 0)
        {
            out.push_back(mesh);
        }
    }
    for (const auto& child : node->children())
    {
        collectSkinnedMeshes(child.get(), out);
    }
}

// The body, head, and the other pieces are separate meshes. The preview draws
// every one. An Animator child of the character does not contain them; they
// sit under that character, beside the Animator.
void collectPreviewMeshes(const mh::Animator& animator, std::vector<const mh::Mesh*>& out)
{
    out.clear();
    mh::Node* node = animator.node();
    if (!node)
    {
        return;
    }
    collectSkinnedMeshes(node, out);
    if (!out.empty())
    {
        return;
    }
    mh::Node* parent = node->parent();
    if (parent && parent->parent())
    {
        collectSkinnedMeshes(parent, out);
    }
}

mh::Animator* findDirectChildAnimator(mh::Node* node)
{
    if (!node)
    {
        return nullptr;
    }
    for (const auto& child : node->children())
    {
        if (child)
        {
            if (mh::Animator* animator = animatorOnNode(child.get()))
            {
                return animator;
            }
        }
    }
    return nullptr;
}

} // namespace

namespace
{

// Draws a dark picture with one line of text in the middle of the window and, with `show`,
// puts it on the screen at once. For what stops the editor for seconds, a scene being read:
// the window would show nothing new until it ends. It is drawn with a list of its own and
// starts no frame of the interface, so it can be called in the middle of one, where a panel
// or a command asks for a scene, and before the first one. False when nothing was drawn: a
// window with no size, or no font yet.
bool presentMessage(SDL_Window* window, const std::string& text, bool show = true)
{
    if (!window || text.empty() || !ImGui::GetCurrentContext())
    {
        return false;
    }
    int width = 0;
    int height = 0;
    int pixelsWide = 0;
    int pixelsHigh = 0;
    SDL_GetWindowSize(window, &width, &height);
    SDL_GL_GetDrawableSize(window, &pixelsWide, &pixelsHigh);
    if (width <= 0 || height <= 0 || pixelsWide <= 0 || pixelsHigh <= 0)
    {
        return false;
    }
    // The shader and the picture of the fonts, when no frame made them yet.
    ImGui_ImplOpenGL3_NewFrame();
    ImGuiIO& io = ImGui::GetIO();
    ImFont* font = io.Fonts->Fonts.empty() ? nullptr : io.Fonts->Fonts[0];
    if (!font || !font->IsLoaded())
    {
        return false;
    }

    const ImVec2 size(static_cast<float>(width), static_cast<float>(height));
    // What a list reads of the interface, given by hand: the interface's own is filled by a
    // frame, and there may have been none.
    ImDrawListSharedData shared;
    shared.TexUvWhitePixel = io.Fonts->TexUvWhitePixel;
    shared.TexUvLines = io.Fonts->TexUvLines;
    shared.Font = font;
    shared.FontSize = font->FontSize;
    shared.FontScale = 1.f;
    shared.CurveTessellationTol = 1.25f;
    shared.SetCircleTessellationMaxError(0.3f);
    shared.ClipRectFullscreen = ImVec4(0.f, 0.f, size.x, size.y);
    ImDrawList list(&shared);
    list._ResetForNewFrame();
    list.PushTextureID(io.Fonts->TexID);
    list.PushClipRectFullScreen();

    // The whole window is painted: what the back buffer holds between two frames is not known.
    list.AddRectFilled(ImVec2(0.f, 0.f), size, IM_COL32(26, 26, 30, 255));
    const float textHeight = font->FontSize * 2.f;
    const ImVec2 textSize = font->CalcTextSizeA(textHeight, FLT_MAX, 0.f, text.c_str());
    const ImVec2 textAt(std::floor((size.x - textSize.x) * 0.5f), std::floor((size.y - textSize.y) * 0.5f));
    const ImVec2 margin(28.f, 18.f);
    const ImVec2 boxMin(textAt.x - margin.x, textAt.y - margin.y);
    const ImVec2 boxMax(textAt.x + textSize.x + margin.x, textAt.y + textSize.y + margin.y);
    list.AddRectFilled(boxMin, boxMax, IM_COL32(48, 48, 54, 255));
    list.AddRect(boxMin, boxMax, IM_COL32(96, 96, 104, 255));
    list.AddText(font, textHeight, textAt, IM_COL32(235, 235, 235, 255), text.c_str());

    ImDrawData data;
    data.Valid = true;
    data.DisplayPos = ImVec2(0.f, 0.f);
    data.DisplaySize = size;
    data.FramebufferScale = ImVec2(static_cast<float>(pixelsWide) / size.x, static_cast<float>(pixelsHigh) / size.y);
    data.AddDrawList(&list);
    if (data.CmdListsCount == 0)
    {
        return false;
    }

    // Into the window's own framebuffer, whatever the renderer left bound, and that put back.
    using BindFramebuffer = void(APIENTRY*)(GLenum, GLuint);
    const auto bindFramebuffer = reinterpret_cast<BindFramebuffer>(SDL_GL_GetProcAddress("glBindFramebuffer"));
    GLint bound = 0;
    if (bindFramebuffer)
    {
        glGetIntegerv(GL_FRAMEBUFFER_BINDING, &bound);
        bindFramebuffer(GL_FRAMEBUFFER, 0);
    }
    ImGui_ImplOpenGL3_RenderDrawData(&data);
    if (show)
    {
        SDL_GL_SwapWindow(window);
    }
    if (bindFramebuffer)
    {
        bindFramebuffer(GL_FRAMEBUFFER, static_cast<GLuint>(bound));
    }
    return true;
}

} // namespace

void Editor::presentLoadingMessage(const std::filesystem::path& file)
{
    if (!m_imgui)
    {
        return;
    }
    presentMessage(window().native(), "Loading " + pathToUtf8(file.filename()) + " ...");
}

void Editor::configure(mh::EngineConfig& config)
{
    // Editor always stays OpenGL for ImGui. BaseGame may have overlaid project.json
    // graphics (Game/Build only); reset size so the Editor window is not driven by
    // packaged game resolution. Title stays project-folder named.
    config.renderer = mh::RendererType::OpenGL;
    config.rendererName = "opengl";
    config.window.width = 1280;
    config.window.height = 720;
    config.window.title = "Mostly Harmless - " + pathToUtf8(mh::contentDir().filename());
    // The editor edits the images and always shows them, never their compressed copies.
    config.textureCompression = false;
    config.compressedUiSheets = false;
}

bool Editor::onStart()
{
    // The editor shows and saves behaviours; it never starts them. A behaviour's onStart
    // changing the scene (a spawned prefab, a node switched off) would be saved with it.
    mh::BehaviourSystem::setEditOnly(true);
    // Nor does a sound start by itself here: a scene with music and ambience in it would
    // play them for as long as it is open. A sound is heard when it is played by hand.
    mh::Sound::setAutoPlay(false);
    scene().setBehaviourSystem(&m_behaviours);
    scene().setRenderSystem(&renderer());
    scene().setLoadReferencedAssetsOnly(true);
    {
        mh::BehaviourCreateContext ctx;
        ctx.input = &input;
        ctx.scene = &scene();
        scene().setBehaviourCreateContext(std::move(ctx));
    }

    std::string behaviourError;
    const std::filesystem::path behaviourRepo = engineRepoRoot();
    const std::filesystem::path behaviourProject = mh::contentDir();
    if (!ensureBehaviourProjectFiles(behaviourProject, behaviourError))
    {
        mh::logError("Behaviour module: %s", behaviourError.c_str());
    }
    else
    {
        m_behaviourModule.watchProject(behaviourProject, kEditorBehaviourPreset);
        if (m_behaviourModule.hasBuiltDll() && m_behaviourModule.load(behaviourProject, behaviourError))
        {
            mh::logInfo("Behaviours: %s", pathToUtf8(behaviourProject).c_str());
        }
        else if (!m_behaviourModule.startCompile(behaviourRepo, behaviourProject, behaviourError))
        {
            mh::logError("Behaviour module: %s", behaviourError.c_str());
        }
        else
        {
            mh::logInfo("Compiling behaviours for %s", pathToUtf8(behaviourProject).c_str());
        }
    }

    // The interface is made before the scene is read: the window says what it is reading.
    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    ImGuiIO& io = ImGui::GetIO();
    io.ConfigFlags |= ImGuiConfigFlags_DockingEnable;
    io.ConfigWindowsMoveFromTitleBarOnly = true;
    // Where the windows are is the user's, and is kept with their other editor files: the
    // folder the editor runs from is replaced whole by each new copy of the editor. The
    // interface does not make the folder, and writes nothing when it is not there.
    {
        const std::filesystem::path layout = editorUserFile("layout.ini");
        std::error_code ec;
        std::filesystem::create_directories(layout.parent_path(), ec);
        m_layoutFile = pathToUtf8(layout);
    }
    io.IniFilename = m_layoutFile.c_str();
    ImGui::StyleColorsDark();
    setUpAgentPanel();
    ImGui_ImplSDL2_InitForOpenGL(window().native(), SDL_GL_GetCurrentContext());
    if (!ImGui_ImplOpenGL3_Init("#version 330"))
    {
        mh::logError("ImGui OpenGL3 init failed");
        return false;
    }
    m_imgui = true;

    bool openedFallback = false;
    presentLoadingMessage(mh::contentDir() / "scene.json");
    if (!scene().load(mh::contentDir() / "scene.json", renderer(), window().aspect()))
    {
        if (mh::contentDirOverridden())
        {
            mh::logError(
                "Could not open the last project's scene.json in %s",
                pathToUtf8(mh::contentDir()).c_str());
            mh::clearContentDirOverride();
            presentLoadingMessage(mh::contentDir() / "scene.json");
            if (!scene().load(mh::contentDir() / "scene.json", renderer(), window().aspect()))
            {
                mh::logError("Could not load Content/scene.json");
                return false;
            }
            openedFallback = true;
            mh::logInfo("Opened %s instead", pathToUtf8(mh::contentDir()).c_str());
        }
        else
        {
            mh::logError("Could not load Content/scene.json");
            return false;
        }
    }
    // After the fallback above settles the project: keyed labels in the UI view show the
    // project's default language until Project Settings > Localization previews another.
    mh::localization().loadProject(
        mh::contentDir(), mh::loadProjectDefaultLanguage(mh::contentDir() / "project.json"));
    adoptSceneUi();
    m_scenePath = scene().sourcePath().empty() ? std::filesystem::path("scene.json") : scene().sourcePath();
    // physicsEnabled stays as authored for the game. The editor does not integrate.
    scene().setPhysicsStepping(false);
    m_sceneDiskSynced = true;
    captureSceneBaseline();

    renderer().setCompositeToTexture(true);
    initEditorCamera();
    const auto projectPath = scene().sourcePath().parent_path() / "project.json";
    if (!m_library.load(projectPath))
    {
        mh::logError("Could not load or create %s", pathToUtf8(projectPath).c_str());
    }
    // The scene keeps the visual style its file names: the style is the scene's, not the project's.
    renderer().setIndirectBounces(m_library.graphics().indirectBounces);
    renderer().setAntiAliasing(
        antiAliasingOfIndex(antiAliasingIndex(m_library.graphics().antiAliasing)));
    renderer().setRenderScale(m_library.graphics().renderScale);
    {
        mh::ShadowQuality quality = mh::ShadowQuality::High;
        mh::shadowQualityFromText(m_library.graphics().shadowQuality, quality);
        renderer().setShadowQuality(quality);
    }
    applyEditorLod(m_library.graphics().lod);
    m_graphicsSettingsLoaded = false;
    if (m_mcpEnabled)
    {
        startMcpListen();
    }
    applyProjectWindowTitle();
    // A failed project must stay the last one: the fallback Content folder is not remembered.
    if (!openedFallback && mh::isProjectDirectory(mh::contentDir()))
    {
        rememberProject(mh::contentDir());
    }
    return true;
}

bool Editor::wantsTextInput() const
{
    // ImGui Inspector InputText needs SDL_TEXTINPUT; UI preview TextInput too.
    return ImGui::GetIO().WantTextInput || m_uiPreviewCanvas.wantsTextInput();
}

bool Editor::onUpdate()
{
    if (!m_imgui)
    {
        return true;
    }

    tickBuildGame();
    if (m_buildGamePhase != BuildGamePhase::Compiling && m_buildGamePhase != BuildGamePhase::CompilingGame)
    {
        pollBehaviourReload();
    }

    ImGui_ImplOpenGL3_NewFrame();
    ImGui_ImplSDL2_NewFrame();
    ImGui::NewFrame();
    ImGuizmo::BeginFrame();
    rebaseEditorHistory();

    if (m_buildGamePhase == BuildGamePhase::Idle && ImGui::GetIO().KeyCtrl &&
        ImGui::IsKeyPressed(ImGuiKey_S, false))
    {
        saveActiveDocuments();
    }
    if (!wantsTextInput() && ImGui::IsKeyPressed(ImGuiKey_Delete, false))
    {
        if (uiSelectionActive())
        {
            queueUiDelete();
        }
        else
        {
            queueDeleteSelected();
        }
    }
    const ImGuiIO& io = ImGui::GetIO();
    if (!wantsTextInput() && io.KeyCtrl && !io.KeyAlt)
    {
        if (ImGui::IsKeyPressed(ImGuiKey_Z, false))
        {
            if (io.KeyShift)
            {
                redoEditorHistory();
            }
            else
            {
                undoEditorHistory();
            }
        }
        else if (ImGui::IsKeyPressed(ImGuiKey_Y, false))
        {
            redoEditorHistory();
        }
        // Not when the key is the agent panel's: text of its conversation is selected.
        if (ImGui::IsKeyPressed(ImGuiKey_C, false) && !m_agentPanel.wantsCopyKey())
        {
            copyEditorSelection();
        }
        if (ImGui::IsKeyPressed(ImGuiKey_V, false))
        {
            pasteEditorClipboard();
        }
    }
    if (!wantsTextInput() && !io.KeyCtrl && !ImGuizmo::IsUsingAny())
    {
        if (ImGui::IsKeyPressed(ImGuiKey_W, false))
        {
            m_gizmoOp = GizmoOp::Translate;
        }
        if (ImGui::IsKeyPressed(ImGuiKey_E, false))
        {
            m_gizmoOp = GizmoOp::Rotate;
        }
        if (ImGui::IsKeyPressed(ImGuiKey_R, false))
        {
            m_gizmoOp = GizmoOp::Scale;
        }
        if (ImGui::IsKeyPressed(ImGuiKey_X, false))
        {
            m_gizmoLocal = !m_gizmoLocal;
        }
        if (ImGui::IsKeyPressed(ImGuiKey_F, false))
        {
            focusSelectedNode();
        }
    }

    drawDockspace();
    drawHierarchy();
    drawUiHierarchy();
    drawUiAtlasPanel();
    drawUiPreviewWindow();
    drawAssetLibrary();
    drawContentBrowser();
    drawPuppetEditor();
    drawPrefabsPanel();
    drawBehaviourLibrary();
    drawInspector();
    drawRemoteDebugWindow();
    drawAgentPanel();
    drawViewport();
    flushHierarchyEdits();
    flushUiEdits();
    if (m_uiPreviewDirty)
    {
        rebuildUiPreview();
    }
    syncViewportSize();
    updateEditorCamera();
    flushMcp();
    commitEditorHistory();
    // The scene plays on from here to the next frame's rebase.
    m_historyInFrame = false;

    return true;
}

void Editor::drawDockspace()
{
    const ImGuiViewport* viewport = ImGui::GetMainViewport();
    ImGui::SetNextWindowPos(viewport->WorkPos);
    ImGui::SetNextWindowSize(viewport->WorkSize);
    ImGui::SetNextWindowViewport(viewport->ID);

    constexpr ImGuiWindowFlags hostFlags = ImGuiWindowFlags_NoDocking | ImGuiWindowFlags_NoTitleBar |
                                           ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoResize |
                                           ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoBringToFrontOnFocus |
                                           ImGuiWindowFlags_NoNavFocus | ImGuiWindowFlags_NoBackground |
                                           ImGuiWindowFlags_MenuBar;

    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 0.f);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.f);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0.f, 0.f));
    ImGui::Begin("EditorDockHost", nullptr, hostFlags);
    ImGui::PopStyleVar(3);

    if (ImGui::BeginMenuBar())
    {
        if (ImGui::BeginMenu("File"))
        {
            ImGui::TextDisabled("%s", pathToUtf8(mh::contentDir()).c_str());
            ImGui::Separator();
            if (ImGui::MenuItem("New Project..."))
            {
                if (!projectSwitchBlocked())
                {
                    const std::string parent = pathToUtf8(mh::contentDir().parent_path());
                    if (parent.size() >= sizeof(m_newProjectParent))
                    {
                        m_newProjectParent[0] = '\0';
                    }
                    else
                    {
                        std::memcpy(m_newProjectParent, parent.data(), parent.size());
                        m_newProjectParent[parent.size()] = '\0';
                    }
                    std::snprintf(m_newProjectName, sizeof(m_newProjectName), "NewProject");
                    m_openNewProjectPopup = true;
                }
            }
            if (ImGui::MenuItem("Open Project..."))
            {
                if (!projectSwitchBlocked())
                {
                    std::filesystem::path folder;
                    if (!pickFolderDialog(folder, L"Open project"))
                    {
                        setStatus("Open Project cancelled", 2.0);
                    }
                    else
                    {
                        std::filesystem::path root = folder;
                        if (!mh::isProjectDirectory(root) && mh::isProjectDirectory(folder / "Content"))
                        {
                            root = folder / "Content";
                        }
                        switchToProject(root);
                    }
                }
            }
            if (ImGui::BeginMenu("Open Recent"))
            {
                if (!m_recentMenuOpen)
                {
                    std::filesystem::path last;
                    readEditorHub(last, m_recentProjects);
                    m_recentMenuOpen = true;
                }
                if (m_recentProjects.empty())
                {
                    ImGui::MenuItem("No recent projects", nullptr, false, false);
                }
                for (const auto& path : m_recentProjects)
                {
                    const std::string label = pathToUtf8(path.filename()) + "##" + pathToUtf8(path);
                    const bool current = pathIsInsideDirectory(path, mh::contentDir()) && pathIsInsideDirectory(mh::contentDir(), path);
                    if (ImGui::MenuItem(label.c_str(), nullptr, current))
                    {
                        switchToProject(path);
                    }
                    if (ImGui::IsItemHovered())
                    {
                        ImGui::SetTooltip("%s", pathToUtf8(path).c_str());
                    }
                }
                ImGui::EndMenu();
            }
            else
            {
                m_recentMenuOpen = false;
            }
            ImGui::Separator();
            if (ImGui::MenuItem("New Scene..."))
            {
                if (m_prefabEdit)
                {
                    setStatus("Finish prefab edit (Save or Close) before New Scene", 3.0);
                }
                else
                {
                    std::snprintf(m_newSceneName, sizeof(m_newSceneName), "%s", "Untitled");
                    m_newSceneKind = 0;
                    m_openNewScenePopup = true;
                }
            }
            if (ImGui::MenuItem("Open Scene..."))
            {
                if (m_prefabEdit)
                {
                    setStatus("Finish prefab edit (Save or Close) before Open Scene", 3.0);
                }
                else
                {
                    openSceneDialog();
                }
            }
            if (ImGui::MenuItem("Save", "Ctrl+S"))
            {
                saveActiveDocuments();
            }
            if (ImGui::MenuItem("Save As Scene..."))
            {
                if (m_prefabEdit)
                {
                    setStatus("Save As is unavailable while editing a prefab - use Save or Close", 3.0);
                }
                else
                {
                    saveSceneAsDialog();
                }
            }
            if (ImGui::MenuItem(
                    "Build Game",
                    nullptr,
                    false,
                    !m_prefabEdit && m_buildGamePhase == BuildGamePhase::Idle))
            {
                buildGame();
            }
            ImGui::EndMenu();
        }
        if (ImGui::BeginMenu("Edit"))
        {
            if (ImGui::MenuItem("Undo", "Ctrl+Z", false, !m_historyUndo.empty()))
            {
                undoEditorHistory();
            }
            if (ImGui::MenuItem("Redo", "Ctrl+Y", false, !m_historyRedo.empty()))
            {
                redoEditorHistory();
            }
            ImGui::Separator();
            if (ImGui::MenuItem("Copy", "Ctrl+C", false, canCopyEditorSelection()))
            {
                copyEditorSelection();
            }
            if (ImGui::MenuItem("Paste", "Ctrl+V", false, canPasteEditorClipboard()))
            {
                pasteEditorClipboard();
            }
            ImGui::EndMenu();
        }
        if (ImGui::BeginMenu("Settings"))
        {
            if (ImGui::MenuItem("Project Settings..."))
            {
                m_openProjectSettings = true;
            }
            if (ImGui::MenuItem("Scene Settings..."))
            {
                m_openSceneSettings = true;
            }
            if (ImGui::MenuItem("Agents..."))
            {
                m_agentPanel.openSettings();
            }
            if (ImGui::IsItemHovered())
            {
                ImGui::SetTooltip("The coding agents you work with and how each is started. Kept for you on this\n"
                                  "computer, not in the project.");
            }
            ImGui::EndMenu();
        }
        if (ImGui::BeginMenu("UI"))
        {
            if (ImGui::MenuItem("New UI Document"))
            {
                if (m_prefabEdit)
                {
                    setStatus("Finish prefab edit (Save or Close) before New UI", 3.0);
                }
                else
                {
                    requestNewUiDocument();
                }
            }
            if (ImGui::MenuItem("Open UI..."))
            {
                if (m_prefabEdit)
                {
                    setStatus("Finish prefab edit (Save or Close) before Open UI", 3.0);
                }
                else
                {
                    requestOpenUiDocument();
                }
            }
            ImGui::EndMenu();
        }
        if (ImGui::BeginMenu("Assets"))
        {
            if (ImGui::MenuItem("Import Asset...", nullptr, false, !m_prefabEdit))
            {
                importModel();
            }
            if (ImGui::MenuItem("Import Texture...", nullptr, false, !m_prefabEdit))
            {
                importTexture();
            }
            if (ImGui::MenuItem("Import Audio...", nullptr, false, !m_prefabEdit))
            {
                importAudio();
            }
            if (ImGui::MenuItem("Import Video...", nullptr, false, !m_prefabEdit))
            {
                importVideo();
            }
            if (ImGui::MenuItem("Import Effekseer Effect...", nullptr, false, !m_prefabEdit))
            {
                importEffekseer();
            }
            if (ImGui::MenuItem("New Behaviour Class..."))
            {
                m_newBehaviourName[0] = '\0';
                m_openNewBehaviourPopup = true;
            }
            if (ImGui::MenuItem("Manage Assets"))
            {
                m_focusAssetLibrary = true;
                ImGui::SetWindowFocus("Asset Library");
            }
            ImGui::EndMenu();
        }
        if (ImGui::BeginMenu("Game Objects"))
        {
            if (ImGui::BeginMenu("Create"))
            {
                drawCreateMenuItems();
                ImGui::EndMenu();
            }
            ImGui::BeginDisabled(m_selected == nullptr);
            if (ImGui::BeginMenu("Components"))
            {
                drawGameObjectsComponentsMenu();
                ImGui::EndMenu();
            }
            ImGui::EndDisabled();
            ImGui::EndMenu();
        }
        if (ImGui::BeginMenu("View"))
        {
            bool post = scene().postProcessEnabled();
            if (ImGui::MenuItem("Post-process", nullptr, post))
            {
                scene().setPostProcessEnabled(!post);
            }
            ImGui::MenuItem("Content browser", nullptr, &m_showContentBrowser);
            if (ImGui::IsItemHovered())
            {
                ImGui::SetTooltip("The project's folder as a tree, and the files of a folder: open a scene, add a prefab,\n"
                                  "select what the library holds, reveal a file.");
            }
            ImGui::MenuItem("Agent", nullptr, &m_agentPanel.open);
            if (ImGui::IsItemHovered())
            {
                ImGui::SetTooltip("A conversation with a coding agent that works in the project's folder and uses the\n"
                                  "editor's tools. Settings, Agents says which agents there are.");
            }
            ImGui::MenuItem("Live preview", nullptr, &remoteDebugLivePreview());
            if (ImGui::IsItemHovered())
            {
                ImGui::SetTooltip("With the game started from the editor (Play): each save of the scene makes the game\n"
                                  "load it again, so a change shows on the game's window a moment later.");
            }
            ImGui::MenuItem("2D view", nullptr, &m_view2d);
            if (ImGui::IsItemHovered())
            {
                ImGui::SetTooltip("Looks straight at the XY plane with no perspective: for 2D scenes.\n"
                                  "The right button drags the picture and the wheel zooms.");
            }
            ImGui::MenuItem("2D grid", nullptr, &m_grid2d);
            if (ImGui::IsItemHovered())
            {
                ImGui::SetTooltip("In the 2D view: lines on the XY plane every Grid size units, fewer when the view is far.");
            }
            ImGui::MenuItem("Snap to the 2D grid", nullptr, &m_snap2d);
            if (ImGui::IsItemHovered())
            {
                ImGui::SetTooltip("In the 2D view: a node moved with the arrows keeps to the grid's lines, along the ways\n"
                                  "it is moved, and a prefab dropped on the viewport lands on them.");
            }
            ImGui::SetNextItemWidth(90.f);
            if (ImGui::DragFloat("Grid size", &m_grid2dSize, 0.01f, 0.01f, 1024.f, "%.3f"))
            {
                m_grid2dSize = std::clamp(m_grid2dSize, 0.01f, 1024.f);
            }
            if (ImGui::IsItemHovered())
            {
                ImGui::SetTooltip("How far apart the 2D grid's lines are, in the scene's units. A tile map's Inspector\n"
                                  "has a button that takes its tile size.");
            }
            ImGui::MenuItem("Physics wires", nullptr, &m_showPhysicsWires);
            ImGui::MenuItem("Helper icons", nullptr, &m_showHelperIcons);
            if (ImGui::MenuItem("Pause particles", nullptr, scene().particlesPaused()))
            {
                scene().setParticlesPaused(!scene().particlesPaused());
            }
            if (ImGui::MenuItem("Hide particles", nullptr, scene().particlesHidden()))
            {
                scene().setParticlesHidden(!scene().particlesHidden());
            }
            if (ImGui::MenuItem("Puppet editor"))
            {
                openPuppetEditor("");
            }
            drawRemoteDebugMenuItem();
            ImGui::EndMenu();
        }
        if (ImGui::BeginMenu("Transform"))
        {
            if (ImGui::MenuItem("Move", "W", m_gizmoOp == GizmoOp::Translate))
            {
                m_gizmoOp = GizmoOp::Translate;
            }
            if (ImGui::MenuItem("Rotate", "E", m_gizmoOp == GizmoOp::Rotate))
            {
                m_gizmoOp = GizmoOp::Rotate;
            }
            if (ImGui::MenuItem("Scale", "R", m_gizmoOp == GizmoOp::Scale))
            {
                m_gizmoOp = GizmoOp::Scale;
            }
            if (ImGui::MenuItem("Local space", "X", m_gizmoLocal))
            {
                m_gizmoLocal = !m_gizmoLocal;
            }
            ImGui::EndMenu();
        }
        ImGui::Separator();
        drawRemoteDebugPlayControls();
        ImGui::EndMenuBar();
    }

    drawProjectSettingsModal();
    drawSceneSettingsModal();

    if (m_openNewScenePopup)
    {
        ImGui::OpenPopup("New Scene");
        m_openNewScenePopup = false;
    }
    if (ImGui::BeginPopupModal("New Scene", nullptr, ImGuiWindowFlags_AlwaysAutoResize))
    {
        ImGui::InputText("Name", m_newSceneName, sizeof(m_newSceneName));
        const char* kinds[] = {"world3d", "world2d", "ui"};
        ImGui::Combo("Kind", &m_newSceneKind, kinds, 3);
        if (ImGui::Button("Create", ImVec2(120, 0)))
        {
            const std::string name = m_newSceneName[0] ? std::string(m_newSceneName) : "Untitled";
            if (m_newSceneKind != 2)
            {
                const bool world2d = m_newSceneKind == 1;
                if (createNewWorld3dScene(name, world2d))
                {
                    setStatus(
                        std::string("New ") + (world2d ? "world2d" : "world3d")
                            + " scene '" + name + "' (unsaved - use Save As Scene...)",
                        4.0);
                    ImGui::CloseCurrentPopup();
                }
                else
                {
                    setStatus("New Scene failed", 4.0);
                }
            }
            else
            {
                std::filesystem::path path;
                const auto hint = m_scenePath.parent_path().empty()
                    ? std::filesystem::path(name + "_ui.json")
                    : m_scenePath.parent_path() / (name + "_ui.json");
                if (!saveSceneJsonFileDialog(path, hint))
                {
                    setStatus("New UI scene cancelled", 2.0);
                }
                else
                {
                    nlohmann::json manifest = {
                        {"name", name},
                        {"kind", "ui"},
                        {"document", "ui/pause.json"},
                    };
                    std::ofstream out(path);
                    if (!out)
                    {
                        setStatus("Could not write " + path.filename().string(), 4.0);
                    }
                    else
                    {
                        out << manifest.dump(2) << '\n';
                        setStatus(
                            "Wrote UI scene manifest " + path.filename().string()
                                + " - open via Open Scene... or Open UI...",
                            5.0);
                        ImGui::CloseCurrentPopup();
                    }
                }
            }
        }
        ImGui::SameLine();
        if (ImGui::Button("Cancel", ImVec2(120, 0)))
        {
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndPopup();
    }

    if (m_openNewProjectPopup)
    {
        ImGui::OpenPopup("New Project");
        m_openNewProjectPopup = false;
    }
    if (ImGui::BeginPopupModal("New Project", nullptr, ImGuiWindowFlags_AlwaysAutoResize))
    {
        ImGui::InputText("Name", m_newProjectName, sizeof(m_newProjectName));
        ImGui::SetNextItemWidth(420.f);
        ImGui::InputText("Location", m_newProjectParent, sizeof(m_newProjectParent));
        ImGui::SameLine();
        if (ImGui::Button("Browse"))
        {
            std::filesystem::path folder;
            if (pickFolderDialog(folder, L"Project location"))
            {
                const std::string utf8 = pathToUtf8(folder);
                if (utf8.size() >= sizeof(m_newProjectParent))
                {
                    setStatus("That location path is too long", 4.0);
                }
                else
                {
                    std::memcpy(m_newProjectParent, utf8.data(), utf8.size());
                    m_newProjectParent[utf8.size()] = '\0';
                }
            }
        }
        ImGui::TextUnformatted("Creates the folder and reopens the editor on it. It starts with the pause menu.");
        if (ImGui::Button("Create", ImVec2(120, 0)))
        {
            if (createProjectFromDialog())
            {
                ImGui::CloseCurrentPopup();
            }
        }
        ImGui::SameLine();
        if (ImGui::Button("Cancel", ImVec2(120, 0)))
        {
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndPopup();
    }

    if (m_openBuildGameChoice)
    {
        loadBuildGameForm();
        ImGui::OpenPopup("Build Game");
        m_openBuildGameChoice = false;
    }
    if (ImGui::BeginPopupModal("Build Game", nullptr, ImGuiWindowFlags_AlwaysAutoResize))
    {
        drawBuildGameWindow();
        ImGui::EndPopup();
    }

    {
        // Play compresses first when the project asks for it. Most runs find every copy up
        // to date and end at once, so the window only opens for one that takes a moment.
        const TextureCompressProgress compressing = textureCompressionProgress();
        const bool showCompress =
            compressing.running && compressing.owner == kTextureCompressFromPlay && compressing.seconds > 0.25;
        if (showCompress)
        {
            ImGui::OpenPopup("Compressing Textures");
        }
        if (ImGui::BeginPopupModal("Compressing Textures", nullptr, ImGuiWindowFlags_AlwaysAutoResize))
        {
            if (!showCompress)
            {
                ImGui::CloseCurrentPopup();
            }
            else
            {
                ImGui::TextUnformatted(compressing.label.empty() ? "Reading the project" : compressing.label.c_str());
                ImGui::ProgressBar(compressing.fraction, ImVec2(440.f, 0.f));
                ImGui::TextDisabled("The game starts when this ends.");
            }
            ImGui::EndPopup();
        }
    }

    if (m_buildGamePhase != BuildGamePhase::Idle)
    {
        ImGui::OpenPopup("Build Game Progress");
    }
    if (ImGui::BeginPopupModal("Build Game Progress", nullptr, ImGuiWindowFlags_AlwaysAutoResize))
    {
        if (m_buildGamePhase == BuildGamePhase::Idle)
        {
            ImGui::CloseCurrentPopup();
        }
        else
        {
            ImGui::TextUnformatted(m_buildGameLabel.c_str());
            ImGui::ProgressBar(m_buildGameProgress, ImVec2(440.f, 0.f));
        }
        ImGui::EndPopup();
    }

    if (m_openBuildGamePopup)
    {
        ImGui::OpenPopup("Build Game Result");
        m_openBuildGamePopup = false;
    }
    if (ImGui::BeginPopupModal("Build Game Result", nullptr, ImGuiWindowFlags_AlwaysAutoResize))
    {
        ImGui::PushTextWrapPos(520.f);
        if (m_buildGameOk)
        {
            ImGui::TextWrapped(
                m_buildGameConfig == BuildGameConfig::Optimized
                    ? "optimized game built:"
                    : "development game built:");
        }
        ImGui::TextWrapped("%s", m_buildGameMessage.c_str());
        ImGui::PopTextWrapPos();
        if (ImGui::Button("OK", ImVec2(120, 0)))
        {
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndPopup();
    }

    drawUiDiscardConfirmPopup();

    const ImGuiID dockId = ImGui::GetID("EditorDock");
    if (ImGui::DockBuilderGetNode(dockId) == nullptr)
    {
        ImGui::DockBuilderRemoveNode(dockId);
        ImGui::DockBuilderAddNode(dockId, ImGuiDockNodeFlags_DockSpace);
        ImGui::DockBuilderSetNodeSize(dockId, viewport->WorkSize);

        ImGuiID dockMain = dockId;
        const ImGuiID dockLeft = ImGui::DockBuilderSplitNode(dockMain, ImGuiDir_Left, 0.22f, nullptr, &dockMain);
        const ImGuiID dockRight = ImGui::DockBuilderSplitNode(dockMain, ImGuiDir_Right, 0.28f, nullptr, &dockMain);
        ImGuiID dockBottomLeft = dockLeft;
        const ImGuiID dockTopLeft = ImGui::DockBuilderSplitNode(dockBottomLeft, ImGuiDir_Up, 0.55f, nullptr, &dockBottomLeft);
        ImGui::DockBuilderDockWindow("Hierarchy", dockTopLeft);
        ImGui::DockBuilderDockWindow("UI Hierarchy", dockTopLeft);
        ImGui::DockBuilderDockWindow("UI Atlas", dockTopLeft);
        ImGui::DockBuilderDockWindow("Asset Library", dockBottomLeft);
        ImGui::DockBuilderDockWindow("Prefabs", dockBottomLeft);
        ImGui::DockBuilderDockWindow("Behaviours", dockBottomLeft);
        ImGui::DockBuilderDockWindow("Inspector", dockRight);
        ImGui::DockBuilderDockWindow("Viewport", dockMain);
        ImGui::DockBuilderFinish(dockId);
    }

    ImGui::DockSpace(dockId, ImVec2(0.f, 0.f));
    if (!m_behavioursDockPlaced)
    {
        if (ImGuiWindow* asset = ImGui::FindWindowByName("Asset Library"))
        {
            if (asset->DockId != 0)
            {
                ImGuiWindow* behaviours = ImGui::FindWindowByName("Behaviours");
                if (!behaviours || behaviours->DockId == 0)
                {
                    ImGui::DockBuilderDockWindow("Behaviours", asset->DockId);
                }
                m_behavioursDockPlaced = true;
            }
        }
    }
    if (!m_prefabsDockPlaced)
    {
        if (ImGuiWindow* asset = ImGui::FindWindowByName("Asset Library"))
        {
            if (asset->DockId != 0)
            {
                ImGuiWindow* prefabs = ImGui::FindWindowByName("Prefabs");
                if (!prefabs || prefabs->DockId == 0)
                {
                    ImGui::DockBuilderDockWindow("Prefabs", asset->DockId);
                }
                m_prefabsDockPlaced = true;
            }
        }
    }
    // The first time the agent panel is shown it goes beside the Inspector. Where the user
    // put it since is kept with the rest of the layout.
    if (!m_agentDockPlaced && m_agentPanel.open)
    {
        m_agentDockPlaced = true;
        const ImGuiWindow* inspector = ImGui::FindWindowByName("Inspector");
        if (inspector && inspector->DockId != 0 && !ImGui::FindWindowByName("Agent") &&
            !ImGui::FindWindowSettingsByID(ImHashStr("Agent")))
        {
            ImGui::DockBuilderDockWindow("Agent", inspector->DockId);
        }
    }
    if (!m_uiAtlasDockPlaced)
    {
        if (ImGuiWindow* uiHier = ImGui::FindWindowByName("UI Hierarchy"))
        {
            if (uiHier->DockId != 0)
            {
                ImGuiWindow* atlas = ImGui::FindWindowByName("UI Atlas");
                if (!atlas || atlas->DockId == 0)
                {
                    ImGui::DockBuilderDockWindow("UI Atlas", uiHier->DockId);
                }
                m_uiAtlasDockPlaced = true;
            }
        }
    }
    ImGui::End();
}

namespace
{

// The nodes from `node` down to the one that holds `target`, when `target` is under `node`.
// Looked for from the root, so a pointer to a node that is gone finds nothing.
bool hierarchyPathTo(const mh::Node& node, const mh::Node* target, std::vector<const mh::Node*>& above)
{
    for (const auto& child : node.children())
    {
        if (!child)
        {
            continue;
        }
        if (child.get() == target || hierarchyPathTo(*child, target, above))
        {
            above.push_back(&node);
            return true;
        }
    }
    return false;
}

} // namespace

void Editor::drawHierarchy()
{
    const bool shown = ImGui::Begin("Hierarchy");
    if (remoteDebugShowsGameScene())
    {
        m_revealSelected = false;
        drawRemoteGameHierarchy();
        ImGui::End();
        return;
    }
    if (m_prefabEdit && m_prefabEditIsUi)
    {
        m_revealSelected = false;
        ImGui::TextDisabled("Editing a UI prefab - use UI Hierarchy.");
        ImGui::End();
        return;
    }
    if (ImGui::Button("Empty"))
    {
        queueCreateEmpty();
    }
    ImGui::SameLine();
    if (ImGui::Button("Light"))
    {
        queueCreateLight();
    }
    ImGui::SameLine();
    ImGui::BeginDisabled(!canDelete(m_selected));
    if (ImGui::Button("Delete"))
    {
        queueDeleteSelected();
    }
    ImGui::EndDisabled();
    ImGui::Separator();
    // The node a click in the viewport selected is shown in the tree: the nodes that hold
    // it are opened, and the tree scrolls to it. While the panel is hidden (another tab
    // over it) the tree is not drawn: nothing is opened then, since what is asked of the
    // next item would go to another panel's, and this waits until the tree is drawn.
    m_revealAbove.clear();
    if (m_revealSelected && (!m_selected || !hierarchyPathTo(scene().root(), m_selected, m_revealAbove)))
    {
        m_revealSelected = false;
    }
    if (!shown)
    {
        m_revealAbove.clear();
    }
    drawHierarchyNode(scene().root());
    if (shown)
    {
        m_revealSelected = false;
    }
    m_revealAbove.clear();
    ImGui::End();
}

bool isRuntimeHierarchyNode(const mh::Node& node)
{
    const mh::Scene* scene = node.scene();
    return scene && scene->isRuntimeNode(&node);
}

bool authoredHierarchyChild(const mh::Node& node)
{
    for (const auto& child : node.children())
    {
        if (!child || isRuntimeHierarchyNode(*child))
        {
            continue;
        }
        return true;
    }
    return false;
}

void Editor::drawHierarchyNode(mh::Node& node)
{
    const char* label = node.name().empty() ? "(unnamed)" : node.name().c_str();
    ImGuiTreeNodeFlags flags = ImGuiTreeNodeFlags_OpenOnArrow | ImGuiTreeNodeFlags_SpanAvailWidth;
    if (!authoredHierarchyChild(node))
    {
        flags |= ImGuiTreeNodeFlags_Leaf | ImGuiTreeNodeFlags_NoTreePushOnOpen;
    }
    if (&node == m_selected)
    {
        flags |= ImGuiTreeNodeFlags_Selected;
    }
    if (node.parent() == nullptr)
    {
        flags |= ImGuiTreeNodeFlags_DefaultOpen;
    }

    const bool dimmed = !node.activeInHierarchy();
    if (dimmed)
    {
        ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));
    }
    // One of the nodes that hold the node to show (drawHierarchy lists them): opened,
    // whatever it was.
    const bool revealing = !m_revealAbove.empty();
    if (revealing && std::find(m_revealAbove.begin(), m_revealAbove.end(), &node) != m_revealAbove.end())
    {
        ImGui::SetNextItemOpen(true);
    }
    const bool open = ImGui::TreeNodeEx(static_cast<void*>(&node), flags, "%s", label);
    if (dimmed)
    {
        ImGui::PopStyleColor();
    }
    // The node to show itself: brought into view when it is outside what the panel shows.
    if (revealing && &node == m_selected && !ImGui::IsItemVisible())
    {
        ImGui::SetScrollHereY(0.5f);
    }
    if (ImGui::IsItemClicked())
    {
        clearUiSelection();
        m_selected = &node;
        m_inspectAsset = false;
    }
    if (ImGui::IsItemHovered() && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left))
    {
        clearUiSelection();
        m_selected = &node;
        m_inspectAsset = false;
        focusSelectedNode();
    }

    // Hierarchy DnD: drop-on = reparent as last child. Mutate only via flush.
    if (node.parent() != nullptr && ImGui::BeginDragDropSource())
    {
        mh::Node* payloadNode = &node;
        ImGui::SetDragDropPayload("MH_NODE", &payloadNode, sizeof(payloadNode));
        ImGui::TextUnformatted(label);
        ImGui::EndDragDropSource();
    }
    if (ImGui::BeginDragDropTarget())
    {
        // Green preview only when canReparentNode; invalid targets get no Accept highlight.
        const ImGuiPayload* hovering = ImGui::GetDragDropPayload();
        bool allowDrop = false;
        mh::Node* source = nullptr;
        if (hovering && hovering->IsDataType("MH_NODE") && hovering->DataSize == sizeof(mh::Node*))
        {
            source = *static_cast<mh::Node* const*>(hovering->Data);
            allowDrop = canReparentNode(source, &node, &scene().root(), nullptr);
        }
        if (allowDrop)
        {
            if (const ImGuiPayload* payload = ImGui::AcceptDragDropPayload("MH_NODE"))
            {
                if (payload->IsDelivery() && payload->DataSize == sizeof(mh::Node*))
                {
                    source = *static_cast<mh::Node* const*>(payload->Data);
                    queueReparent(source, &node);
                }
            }
        }
        // Prefab instantiate under this node - Accept only when peek says World.
        if (prefabDropKindMatches(hovering, false))
        {
            if (const ImGuiPayload* payload = ImGui::AcceptDragDropPayload("MH_PREFAB"))
            {
                if (payload->IsDelivery() && payload->DataSize > 0)
                {
                    const char* prefabId = static_cast<const char*>(payload->Data);
                    tryDropPrefab(prefabId, false, &node, nullptr, -1);
                }
            }
        }
        ImGui::EndDragDropTarget();
    }

    if (ImGui::BeginPopupContextItem())
    {
        clearUiSelection();
        m_selected = &node;
        m_inspectAsset = false;
        drawCreateMenuItems();
        if (node.parent() != nullptr && ImGui::MenuItem("Save as Prefab"))
        {
            m_selected = &node;
            saveSelectedAsPrefab();
        }
        if (canDelete(&node) && ImGui::MenuItem("Delete"))
        {
            m_selected = &node;
            queueDeleteSelected();
        }
        ImGui::EndPopup();
    }

    if (open && authoredHierarchyChild(node))
    {
        for (const auto& child : node.children())
        {
            if (!child)
            {
                continue;
            }
            if (isRuntimeHierarchyNode(*child))
            {
                continue;
            }
            drawHierarchyNode(*child);
        }
        ImGui::TreePop();
    }
}

bool isTerrainManagedGameObject(const mh::Node& node, const mh::GameObject& gameObject)
{
    bool hasTerrain = false;
    const mh::GameObject* renderable = nullptr;
    for (const auto& object : node.objects())
    {
        if (!object)
        {
            continue;
        }
        if (object->asTerrain())
        {
            hasTerrain = true;
        }
        if (!renderable)
        {
            renderable = object->asGameObject();
        }
    }
    return hasTerrain && renderable == &gameObject;
}

void Editor::drawInspector()
{
    m_animPreview = false;
    ImGui::Begin("Inspector");
    if (remoteDebugShowsGameScene())
    {
        drawRemoteGameInspector();
        ImGui::End();
        return;
    }
    if (uiSelectionActive())
    {
        m_nameEditNode = nullptr;
        drawUiInspector();
        ImGui::End();
        return;
    }
    if (m_inspectAsset)
    {
        const bool libraryValid =
            m_selectedLibrary >= 0 && m_selectedLibrary < static_cast<int>(m_library.assets().size());
        if (libraryValid)
        {
            const std::string& assetType =
                m_library.assets()[static_cast<std::size_t>(m_selectedLibrary)].type;
            if (assetType == "mesh" || assetType == "texture" || assetType == "audio" || assetType == "material")
            {
                m_nameEditNode = nullptr;
                drawLibraryAssetInspector();
                ImGui::End();
                return;
            }
        }
        m_inspectAsset = false;
    }
    if (m_uiDocumentOpen && !m_selected)
    {
        m_nameEditNode = nullptr;
        drawUiInspector();
        ImGui::End();
        return;
    }
    if (!m_selected)
    {
        m_nameEditNode = nullptr;
        ImGui::TextUnformatted("Nothing selected.");
        ImGui::End();
        return;
    }

    if (m_nameEditNode != m_selected)
    {
        m_nameEditNode = m_selected;
        ++m_nameEditSerial;
        const std::string& name = m_selected->name();
        const std::size_t n = name.size() < sizeof(m_nameEdit) - 1 ? name.size() : sizeof(m_nameEdit) - 1;
        name.copy(m_nameEdit, n);
        m_nameEdit[n] = '\0';
    }

    const ElementTitleBar nodeBar = drawElementTitleBar("Node", canDelete(m_selected));
    if (nodeBar.remove)
    {
        queueDeleteSelected();
    }

    if (nodeBar.open)
    {
        ImGui::PushID(m_nameEditSerial);
        if (ImGui::InputText("Name", m_nameEdit, sizeof(m_nameEdit)))
        {
            m_selected->setName(m_nameEdit);
        }
        ImGui::PopID();
        bool nodeActive = m_selected->active();
        if (ImGui::Checkbox("Active", &nodeActive))
        {
            m_selected->setActive(nodeActive);
        }
        // A linked instance of a prefab: it follows the prefab but for what was changed here.
        if (!m_selected->prefabLink().empty())
        {
            ImGui::Text("Linked to prefab %s", m_selected->prefabLink().c_str());
            if (ImGui::IsItemHovered())
            {
                ImGui::SetTooltip("The scene keeps this node as a link to the prefab, its name, its place and what was\n"
                                  "changed in it here. Editing the prefab changes it too.");
            }
            if (m_selected->prefabPending())
            {
                ImGui::TextColored(ImVec4(1.f, 0.6f, 0.3f, 1.f), "The prefab is not in the project: the node is empty.");
            }
            if (ImGui::SmallButton("Unlink"))
            {
                m_selected->setPrefabLink("");
                m_selected->setPrefabPending(false);
            }
            if (ImGui::IsItemHovered())
            {
                ImGui::SetTooltip(
                    m_selected->prefabPending()
                        ? "Makes it a node of its own. It was never built: it stays empty, and what it had\n"
                          "changed in the prefab is dropped."
                        : "Keeps the node as it is, as a copy that no longer follows the prefab.");
            }
            ImGui::SameLine();
            ImGui::BeginDisabled(m_selected->prefabPending());
            if (ImGui::SmallButton("Revert to prefab"))
            {
                m_pendingOp = HierarchyOp::RevertPrefab;
                m_pendingOpNode = m_selected;
            }
            ImGui::EndDisabled();
            if (ImGui::IsItemHovered())
            {
                ImGui::SetTooltip("Drops what was changed in this instance: it is built again as the prefab is.");
            }
        }
    }

    mh::Animator* clipAnimator = animatorOnNode(m_selected);
    if (!clipAnimator)
    {
        clipAnimator = findDirectChildAnimator(m_selected);
    }
    mh::NodeObject* toRemove = nullptr;
    if (clipAnimator)
    {
        ImGui::Separator();
        const bool onThisNode = clipAnimator->node() == m_selected;
        bool animationOpen = true;
        if (onThisNode)
        {
            const ElementTitleBar animationBar = drawElementTitleBar("Animation");
            animationOpen = animationBar.open;
            if (animationBar.remove)
            {
                toRemove = clipAnimator;
            }
        }
        else
        {
            const char* host = clipAnimator->node() && !clipAnimator->node()->name().empty()
                                   ? clipAnimator->node()->name().c_str()
                                   : "child";
            const std::string label = std::string("Animation on ") + host;
            animationOpen = drawElementTitleBar(label.c_str(), false).open;
        }
        if (animationOpen)
        {
            ImGui::PushID(clipAnimator);
            drawAnimatorInspector(*clipAnimator);
            ImGui::PopID();
        }
    }

    if (nodeBar.open)
    {
        if (m_selected->parent())
        {
            const char* parentName =
                m_selected->parent()->name().empty() ? "(unnamed)" : m_selected->parent()->name().c_str();
            ImGui::Text("Parent: %s", parentName);
        }
        else
        {
            ImGui::TextUnformatted("Parent: (root)");
        }

        mh::vector3 position = m_selected->position();
        float pos[3] = {position.x, position.y, position.z};
        if (ImGui::DragFloat3("Position", pos, 0.01f))
        {
            m_selected->setPosition({pos[0], pos[1], pos[2]});
        }

        mh::vector3 euler = m_selected->eulerDegrees();
        float rot[3] = {euler.x, euler.y, euler.z};
        if (ImGui::DragFloat3("Rotation", rot, 0.25f))
        {
            m_selected->setEulerDegrees({rot[0], rot[1], rot[2]});
        }

        mh::vector3 scale = m_selected->scale();
        float scl[3] = {scale.x, scale.y, scale.z};
        if (ImGui::DragFloat3("Scale", scl, 0.01f))
        {
            m_selected->setScale({scl[0], scl[1], scl[2]});
        }
    }

    ImGui::Separator();
    int objectIndex = 0;
    bool anyObject = clipAnimator != nullptr;
    for (const auto& object : m_selected->objects())
    {
        if (!object || object->asCollider())
        {
            continue;
        }
        ImGui::PushID(objectIndex++);
        bool drew = false;
        if (mh::GameObject* gameObject = object->asGameObject())
        {
            // Terrain regenerates this object and owns its mesh, material, and layers.
            if (m_selected && isTerrainManagedGameObject(*m_selected, *gameObject))
            {
                ImGui::PopID();
                continue;
            }
            drew = true;
            if (drawNodeObjectSectionHeader("Mesh object", object.get(), toRemove))
            {
                drawMeshObjectInspector(*gameObject);
                ImGui::Separator();
            }
            drawGameObjectMaterial(*gameObject);
            drawGameObjectEffects(*gameObject);
        }
        else if (mh::Light* light = object->asLight())
        {
            drew = true;
            if (drawNodeObjectSectionHeader("Light", object.get(), toRemove))
            {
                drawLightInspector(*light);
            }
        }
        else if (mh::Camera* camera = object->asCamera())
        {
            drew = true;
            if (drawNodeObjectSectionHeader("Camera", object.get(), toRemove))
            {
                drawCameraInspector(*camera);
            }
        }
        else if (mh::ParticleEmitter* emitter = object->asParticleEmitter())
        {
            drew = true;
            if (drawNodeObjectSectionHeader("Particle emitter", object.get(), toRemove))
            {
                drawParticleInspector(*emitter);
            }
        }
        else if (mh::LineRenderer* line = object->asLineRenderer())
        {
            drew = true;
            if (drawNodeObjectSectionHeader("Line", object.get(), toRemove))
            {
                drawLineInspector(*line);
            }
        }
        else if (mh::ReactiveFog* fog = object->asReactiveFog())
        {
            drew = true;
            if (drawNodeObjectSectionHeader("Reactive fog", object.get(), toRemove))
            {
                drawReactiveFogInspector(*fog);
            }
        }
        else if (mh::Cloth* cloth = object->asCloth())
        {
            drew = true;
            if (drawNodeObjectSectionHeader("Cloth", object.get(), toRemove))
            {
                drawClothInspector(*cloth);
            }
        }
        else if (mh::Ragdoll* ragdoll = object->asRagdoll())
        {
            drew = true;
            if (drawNodeObjectSectionHeader("Ragdoll", object.get(), toRemove))
            {
                drawRagdollInspector(*ragdoll);
            }
        }
        else if (mh::Joint* joint = object->asJoint())
        {
            drew = true;
            if (drawNodeObjectSectionHeader("Joint", object.get(), toRemove))
            {
                drawJointInspector(*joint);
            }
        }
        else if (mh::Vehicle* vehicle = object->asVehicle())
        {
            drew = true;
            if (drawNodeObjectSectionHeader("Vehicle", object.get(), toRemove))
            {
                drawVehicleInspector(*vehicle);
            }
        }
        else if (mh::SoftBody* soft = object->asSoftBody())
        {
            drew = true;
            if (drawNodeObjectSectionHeader("Soft Body", object.get(), toRemove))
            {
                drawSoftBodyInspector(*soft);
            }
        }
        else if (mh::Rope* rope = object->asRope())
        {
            drew = true;
            if (drawNodeObjectSectionHeader("Rope", object.get(), toRemove))
            {
                drawRopeInspector(*rope);
            }
        }
        else if (mh::SpringBones* springs = object->asSpringBones())
        {
            drew = true;
            if (drawNodeObjectSectionHeader("Spring bones", object.get(), toRemove))
            {
                drawSpringBonesInspector(*springs);
            }
        }
        else if (mh::TailAnimator* tail = object->asTailAnimator())
        {
            drew = true;
            if (drawNodeObjectSectionHeader("Tail animator", object.get(), toRemove))
            {
                drawTailAnimatorInspector(*tail);
            }
        }
        else if (mh::Wind* wind = object->asWind())
        {
            drew = true;
            if (drawNodeObjectSectionHeader("Wind", object.get(), toRemove))
            {
                drawWindInspector(*wind);
            }
        }
        else if (mh::Puppet* puppet = object->asPuppet())
        {
            drew = true;
            if (drawNodeObjectSectionHeader("Puppet", object.get(), toRemove))
            {
                drawPuppetInspector(*puppet);
            }
        }
        else if (mh::ExpressionRig* expressionRig = object->asExpressionRig())
        {
            drew = true;
            if (drawNodeObjectSectionHeader("Expression rig", object.get(), toRemove))
            {
                drawExpressionRigInspector(*expressionRig);
            }
        }
        else if (mh::LiquidVolume* liquid = object->asLiquidVolume())
        {
            drew = true;
            if (drawNodeObjectSectionHeader("Liquid volume", object.get(), toRemove))
            {
                drawLiquidVolumeInspector(*liquid);
            }
        }
        else if (mh::LiquidEmitter* liquidEmitter = object->asLiquidEmitter())
        {
            drew = true;
            if (drawNodeObjectSectionHeader("Liquid emitter", object.get(), toRemove))
            {
                drawLiquidEmitterInspector(*liquidEmitter);
            }
        }
        else if (mh::LiquidSurface* water = object->asLiquidSurface())
        {
            drew = true;
            if (drawNodeObjectSectionHeader("Liquid surface", object.get(), toRemove))
            {
                drawLiquidSurfaceInspector(*water);
            }
        }
        else if (mh::Swarm* swarm = object->asSwarm())
        {
            drew = true;
            if (drawNodeObjectSectionHeader("Swarm", object.get(), toRemove))
            {
                drawSwarmInspector(*swarm);
            }
        }
        else if (mh::MeshInstances* copies = object->asMeshInstances())
        {
            drew = true;
            if (drawNodeObjectSectionHeader("Mesh instances", object.get(), toRemove))
            {
                drawMeshInstancesInspector(*copies);
            }
        }
        else if (mh::VirtualGeometry* virtualGeometry = object->asVirtualGeometry())
        {
            drew = true;
            if (drawNodeObjectSectionHeader("Virtual geometry", object.get(), toRemove))
            {
                drawVirtualGeometryInspector(*virtualGeometry);
            }
        }
        else if (mh::Navigation* navigation = object->asNavigation())
        {
            drew = true;
            if (drawNodeObjectSectionHeader("Navigation", object.get(), toRemove))
            {
                drawNavigationInspector(*navigation);
            }
        }
        else if (mh::NavAgent* agent = object->asNavAgent())
        {
            drew = true;
            if (drawNodeObjectSectionHeader("Nav agent", object.get(), toRemove))
            {
                drawNavAgentInspector(*agent);
            }
        }
        else if (mh::DungeonBuilder* builder = object->asDungeonBuilder())
        {
            drew = true;
            if (drawNodeObjectSectionHeader("Dungeon builder", object.get(), toRemove))
            {
                drawDungeonBuilderInspector(*builder);
            }
        }
        else if (mh::CityBuilder* city = object->asCityBuilder())
        {
            drew = true;
            if (drawNodeObjectSectionHeader("City builder", object.get(), toRemove))
            {
                drawCityBuilderInspector(*city);
            }
        }
        else if (mh::Destructible* destructible = object->asDestructible())
        {
            drew = true;
            if (drawNodeObjectSectionHeader("Destructible", object.get(), toRemove))
            {
                drawDestructibleInspector(*destructible);
            }
        }
        else if (mh::SwarmSpawner* spawner = object->asSwarmSpawner())
        {
            drew = true;
            if (drawNodeObjectSectionHeader("Swarm spawner", object.get(), toRemove))
            {
                drawSwarmSpawnerInspector(*spawner);
            }
        }
        else if (mh::Sound* sound = object->asSound())
        {
            drew = true;
            if (drawNodeObjectSectionHeader("Sound", object.get(), toRemove))
            {
                drawSoundInspector(*sound);
            }
        }
        else if (mh::VideoPlayer* player = object->asVideoPlayer())
        {
            drew = true;
            if (drawNodeObjectSectionHeader("Video player", object.get(), toRemove))
            {
                drawVideoPlayerInspector(*player);
            }
        }
        else if (mh::CameraScreen* screen = object->asCameraScreen())
        {
            drew = true;
            if (drawNodeObjectSectionHeader("Camera screen", object.get(), toRemove))
            {
                drawCameraScreenInspector(*screen);
            }
        }
        else if (mh::Animator* animator = object->asAnimator())
        {
            if (animator == clipAnimator)
            {
                ImGui::PopID();
                continue;
            }
            drew = true;
            if (drawNodeObjectSectionHeader("Animator", object.get(), toRemove))
            {
                drawAnimatorInspector(*animator);
            }
        }
        else if (mh::Sprite* sprite = object->asSprite())
        {
            drew = true;
            if (drawNodeObjectSectionHeader("Sprite", object.get(), toRemove))
            {
                drawSpriteInspector(*sprite);
            }
        }
        else if (mh::Tilemap* map = object->asTilemap())
        {
            drew = true;
            if (drawNodeObjectSectionHeader("Tilemap", object.get(), toRemove))
            {
                drawTilemapInspector(*map);
            }
        }
        else if (mh::Terrain* terrain = object->asTerrain())
        {
            drew = true;
            if (drawNodeObjectSectionHeader("Terrain", object.get(), toRemove))
            {
                drawTerrainInspector(*terrain);
                ImGui::Separator();
            }
            drawTerrainMaterial(*terrain);
        }
        if (drew)
        {
            anyObject = true;
            ImGui::Separator();
        }
        ImGui::PopID();
    }
    for (const auto& object : m_selected->objects())
    {
        mh::Collider* collider = object ? object->asCollider() : nullptr;
        if (!collider)
        {
            continue;
        }
        anyObject = true;
        ImGui::PushID(objectIndex++);
        if (drawNodeObjectSectionHeader("Collider", object.get(), toRemove))
        {
            drawColliderInspector(*collider);
        }
        ImGui::Separator();
        ImGui::PopID();
    }
    for (const auto& object : m_selected->objects())
    {
        mh::CharacterController* character = object ? object->asCharacterController() : nullptr;
        if (!character)
        {
            continue;
        }
        anyObject = true;
        ImGui::PushID(objectIndex++);
        if (drawNodeObjectSectionHeader("Character", object.get(), toRemove))
        {
            drawCharacterInspector(*character);
        }
        ImGui::Separator();
        ImGui::PopID();
    }
    if (toRemove)
    {
        scene().removeObject(toRemove);
    }
    if (!anyObject)
    {
        ImGui::TextUnformatted("Objects: (none)");
    }

    if (m_selected)
    {
        drawBehavioursInspector(*m_selected);
    }

    ImGui::End();
}

const LibraryAsset* Editor::libraryAsset(const std::string& id, const char* type) const
{
    for (const auto& asset : m_library.assets())
    {
        if (asset.id != id)
        {
            continue;
        }
        if (type && asset.type != type)
        {
            continue;
        }
        return &asset;
    }
    return nullptr;
}

bool Editor::ensureMeshInScene(const std::string& id)
{
    if (scene().mesh(id))
    {
        return true;
    }
    if (scene().hasAsset(id))
    {
        return scene().realizeAsset(id, &renderer()) && scene().mesh(id) != nullptr;
    }
    const LibraryAsset* asset = libraryAsset(id, "mesh");
    if (!asset)
    {
        return false;
    }
    return scene().addMeshAsset(asset->id, asset->file);
}

bool Editor::ensureMaterialInScene(const std::string& id)
{
    if (id.empty())
    {
        return true;
    }
    if (scene().material(id))
    {
        return true;
    }
    if (scene().hasAsset(id))
    {
        return scene().realizeAsset(id, &renderer()) && scene().material(id) != nullptr;
    }
    const LibraryAsset* asset = libraryAsset(id, "material");
    if (!asset)
    {
        return false;
    }
    if (!scene().addMaterialAsset(
            asset->id,
            asset->shader.empty() ? "gbuffer" : asset->shader,
            asset->textures,
            renderer(),
            asset->metallic,
            asset->roughness,
            mh::vector3{asset->albedoColor[0], asset->albedoColor[1], asset->albedoColor[2]},
            mh::vector3{asset->emissiveColor[0], asset->emissiveColor[1], asset->emissiveColor[2]},
            asset->emissiveIntensity))
    {
        return false;
    }
    if (mh::Material* live = scene().material(asset->id))
    {
        live->setTransparent(asset->transparent);
        live->setOpacity(asset->opacity);
        live->setCutout(asset->cutout);
        live->setAlphaCutoff(asset->alphaCutoff);
        live->setDoubleSided(asset->doubleSided);
        live->setFaceShade(asset->faceShade);
        live->setFaceFlat(asset->faceFlat);
        live->setLineWidth(asset->lineWidth);
    }
    return true;
}

mh::Node* Editor::createParent()
{
    if (m_selected)
    {
        return m_selected;
    }
    if (m_prefabEdit && !m_prefabEditIsUi)
    {
        // Parent under the prefab root so Create does not add sibling export roots.
        if (mh::Node* exportRoot = prefabEditExportRoot())
        {
            return exportRoot;
        }
    }
    return &scene().root();
}

void Editor::drawGameObjectsComponentsMenu()
{
    ImGui::SetNextItemWidth(-1.f);
    ImGui::InputTextWithHint("##componentsFilter", "Search behaviours...", m_componentsFilter, sizeof(m_componentsFilter));

    const std::string filter = m_componentsFilter;
    auto matchesFilter = [&](const char* name, const char* typeId) -> bool {
        if (filter.empty())
        {
            return true;
        }
        auto containsCi = [](const char* hay, const std::string& needle) -> bool {
            if (!hay || !*hay)
            {
                return false;
            }
            const std::string h = hay;
            auto it = std::search(
                h.begin(),
                h.end(),
                needle.begin(),
                needle.end(),
                [](char a, char b) {
                    return std::tolower(static_cast<unsigned char>(a))
                        == std::tolower(static_cast<unsigned char>(b));
                });
            return it != h.end();
        };
        return containsCi(name, filter) || containsCi(typeId, filter);
    };

    std::vector<const mh::BehaviourDesc*> types = mh::BehaviourRegistry::instance().listTypes();
    std::sort(types.begin(), types.end(), [](const mh::BehaviourDesc* a, const mh::BehaviourDesc* b) {
        const char* aName = (a && a->displayName && a->displayName[0]) ? a->displayName : (a && a->typeId ? a->typeId : "");
        const char* bName = (b && b->displayName && b->displayName[0]) ? b->displayName : (b && b->typeId ? b->typeId : "");
        const std::string aKey = foldAscii(aName);
        const std::string bKey = foldAscii(bName);
        if (aKey != bKey)
        {
            return aKey < bKey;
        }
        const char* aId = (a && a->typeId) ? a->typeId : "";
        const char* bId = (b && b->typeId) ? b->typeId : "";
        return foldAscii(aId) < foldAscii(bId);
    });
    bool any = false;
    for (const mh::BehaviourDesc* desc : types)
    {
        if (!desc || !desc->typeId || desc->sessionOnly)
        {
            continue;
        }
        const char* name = (desc->displayName && desc->displayName[0]) ? desc->displayName : desc->typeId;
        if (!matchesFilter(name, desc->typeId))
        {
            continue;
        }
        any = true;
        if (ImGui::MenuItem(name))
        {
            queueCreateBehaviour(desc->typeId);
        }
    }
    if (!any)
    {
        ImGui::TextDisabled(filter.empty() ? "No behaviour types" : "No matching behaviours");
    }
}

void Editor::drawProjectSettingsModal()
{
    if (m_openProjectSettings)
    {
        ImGui::OpenPopup("Project Settings");
        m_openProjectSettings = false;
        if (m_reloadInputSettingsOnOpen)
        {
            loadInputSettingsEditModel();
            loadGraphicsSettingsEditModel();
            loadGeneralSettingsEditModel();
            loadSplashSettingsEditModel();
            loadPhysicsSettingsEditModel();
            loadLocalizationEditModel();
        }
        m_reloadInputSettingsOnOpen = true;
    }

    ImGui::SetNextWindowSize(ImVec2(720.f, 480.f), ImGuiCond_FirstUseEver);
    bool settingsOpen = true;
    if (!ImGui::BeginPopupModal("Project Settings", &settingsOpen, ImGuiWindowFlags_NoDocking))
    {
        // X / p_open close already dismissed the popup this frame. Reopen + confirm if dirty.
        const bool projectSettingsDirty =
            m_inputSettingsDirty || m_graphicsSettingsDirty || m_generalSettingsDirty || m_splashSettingsDirty
            || m_physicsSettingsDirty || m_localizationSettingsDirty;
        if (m_projectSettingsModalWasOpen && !settingsOpen && projectSettingsDirty)
        {
            m_reloadInputSettingsOnOpen = false;
            m_openProjectSettings = true;
            m_openInputDiscardConfirm = true;
        }
        m_projectSettingsModalWasOpen = false;
        return;
    }
    m_projectSettingsModalWasOpen = true;

    if (ImGui::BeginTabBar("##ProjectSettingsTabs"))
    {
        if (ImGui::BeginTabItem("General"))
        {
            drawProjectSettingsGeneralTab();
            ImGui::EndTabItem();
        }
        if (ImGui::BeginTabItem("Graphics"))
        {
            drawProjectSettingsGraphicsTab();
            ImGui::EndTabItem();
        }
        if (ImGui::BeginTabItem("Splash Screen"))
        {
            drawProjectSettingsSplashTab();
            ImGui::EndTabItem();
        }
        // The visual style is the scene's: Scene Settings chooses it and shows its options.
        if (ImGui::BeginTabItem("MCP"))
        {
            ImGui::SetNextItemWidth(160.f);
            if (ImGui::InputInt("Port", &m_mcpPortField))
            {
                if (m_mcpPortField < 1)
                {
                    m_mcpPortField = 1;
                }
                if (m_mcpPortField > 65535)
                {
                    m_mcpPortField = 65535;
                }
                m_mcpPort = static_cast<unsigned short>(m_mcpPortField);
            }
            if (ImGui::IsItemHovered())
            {
                ImGui::SetTooltip(
                    "Loopback only. Each editor instance needs its own port.\n"
                    "At launch: --mcp-port, else the project's .mcp.json,\n"
                    "else MH_EDITOR_PORT, else 1313.\n"
                    "Start MCP / Apply port writes it to the project's .mcp.json,\n"
                    "so the project opens on it next time.");
            }
            const bool mcpListening = m_mcp.listening();
            if (mcpListening)
            {
                ImGui::Text(
                    "Listening on 127.0.0.1:%u", static_cast<unsigned>(m_mcp.port()));
                ImGui::TextColored(ImVec4(0.4f, 0.9f, 0.4f, 1.f), "Status: listening");
                if (m_mcp.port() != m_mcpPort && ImGui::Button("Apply port"))
                {
                    stopMcpListen();
                    m_mcpEnabled = true;
                    startMcpListen();
                }
                if (ImGui::Button("Stop MCP"))
                {
                    m_mcpEnabled = false;
                    stopMcpListen();
                    setStatus("MCP stopped", 2.0);
                }
            }
            else
            {
                ImGui::TextDisabled("Status: stopped");
                if (!m_mcpStartError.empty())
                {
                    // It was asked to listen and could not: an agent does not reach this editor.
                    ImGui::PushTextWrapPos(0.f);
                    ImGui::TextColored(
                        ImVec4(0.93f, 0.76f, 0.38f, 1.f),
                        "It could not listen: %s. With another editor on the port, choose another port here or close that "
                        "editor, then press Start MCP.",
                        m_mcpStartError.c_str());
                    ImGui::PopTextWrapPos();
                }
                ImGui::Text("Next listen: 127.0.0.1:%u", static_cast<unsigned>(m_mcpPort));
                if (ImGui::Button("Start MCP"))
                {
                    m_mcpEnabled = true;
                    startMcpListen();
                }
            }
            ImGui::EndTabItem();
        }
        if (ImGui::BeginTabItem("Input"))
        {
            drawProjectSettingsInputTab();
            ImGui::EndTabItem();
        }
        if (ImGui::BeginTabItem("Physics"))
        {
            drawProjectSettingsPhysicsTab();
            ImGui::EndTabItem();
        }
        if (ImGui::BeginTabItem("Localization"))
        {
            drawProjectSettingsLocalizationTab();
            ImGui::EndTabItem();
        }
        ImGui::EndTabBar();
    }

    ImGui::Separator();
    const bool discardConfirmOpen = ImGui::IsPopupOpen("Discard Project Settings");
    bool requestClose = false;
    if (ImGui::Button("Close", ImVec2(120, 0)))
    {
        requestClose = true;
    }
    // Modals do not auto-close on Escape in this ImGui build; match Close / X.
    if (!discardConfirmOpen && ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows)
        && ImGui::IsKeyPressed(ImGuiKey_Escape, false))
    {
        requestClose = true;
    }
    if (requestClose)
    {
        if (m_inputSettingsDirty || m_graphicsSettingsDirty || m_generalSettingsDirty || m_splashSettingsDirty
            || m_physicsSettingsDirty || m_localizationSettingsDirty)
        {
            m_openInputDiscardConfirm = true;
        }
        else
        {
            m_projectSettingsModalWasOpen = false;
            ImGui::CloseCurrentPopup();
        }
    }
    drawInputDiscardConfirmPopup();
    if (m_closeProjectSettingsAfterDiscard)
    {
        m_closeProjectSettingsAfterDiscard = false;
        m_projectSettingsModalWasOpen = false;
        ImGui::CloseCurrentPopup();
    }
    ImGui::EndPopup();
}

namespace editor_detail
{

const char* kCuratedScancodeNames[] = {
    "A", "B", "C", "D", "E", "F", "G", "H", "I", "J", "K", "L", "M",
    "N", "O", "P", "Q", "R", "S", "T", "U", "V", "W", "X", "Y", "Z",
    "1", "2", "3", "4", "5", "6", "7", "8", "9", "0",
    "Return", "Escape", "Backspace", "Tab", "Space",
    "Minus", "Equals", "Left Bracket", "Right Bracket", "Backslash",
    "Semicolon", "Apostrophe", "Grave", "Comma", "Period", "Slash",
    "CapsLock",
    "F1", "F2", "F3", "F4", "F5", "F6", "F7", "F8", "F9", "F10", "F11", "F12",
    "PrintScreen", "ScrollLock", "Pause", "Insert", "Home", "PageUp", "Delete", "End", "PageDown",
    "Right", "Left", "Down", "Up",
    "Numlock", "Keypad Divide", "Keypad Multiply", "Keypad Minus", "Keypad Plus", "Keypad Enter",
    "Keypad 1", "Keypad 2", "Keypad 3", "Keypad 4", "Keypad 5", "Keypad 6", "Keypad 7", "Keypad 8",
    "Keypad 9", "Keypad 0", "Keypad Period",
    "Left Ctrl", "Left Shift", "Left Alt", "Left GUI",
    "Right Ctrl", "Right Shift", "Right Alt", "Right GUI",
};

const char* kMouseNames[] = {"left", "right", "middle"};

// Gamepad names for the Input tab (Input.h, InputMap.h): what a button action, or an axis's
// positive and negative, can bind; and the analog axes of an axis action, flipped with a "-".
const char* const kGamepadPressNames[] = {
    "a", "b", "x", "y", "back", "guide", "start", "leftstick", "rightstick", "leftshoulder", "rightshoulder",
    "dpup", "dpdown", "dpleft", "dpright", "lefttrigger", "righttrigger", "leftx+", "leftx-", "lefty+", "lefty-",
    "rightx+", "rightx-", "righty+", "righty-"};
const char* const kGamepadAxisNames[] = {
    "leftx", "-leftx", "lefty", "-lefty", "rightx", "-rightx", "righty", "-righty", "lefttrigger", "-lefttrigger",
    "righttrigger", "-righttrigger"};

void drawNameCombo(const char* id, std::string& value, const char* const* names, int count, bool* dirty)
{
    if (ImGui::BeginCombo(id, value.empty() ? "(pick)" : value.c_str()))
    {
        for (int i = 0; i < count; ++i)
        {
            const bool selected = value == names[i];
            if (ImGui::Selectable(names[i], selected))
            {
                value = names[i];
                if (dirty)
                {
                    *dirty = true;
                }
            }
            if (selected)
            {
                ImGui::SetItemDefaultFocus();
            }
        }
        ImGui::EndCombo();
    }
}

// One list of gamepad names with a remove button on each and an add button under them.
void drawGamepadList(
    const char* title,
    std::string* values,
    int& count,
    const char* const* names,
    int nameCount,
    const char* added,
    int idBase,
    bool* dirty)
{
    ImGui::TextUnformatted(title);
    for (int i = 0; i < count; ++i)
    {
        ImGui::PushID(idBase + i);
        drawNameCombo("##pad", values[i], names, nameCount, dirty);
        ImGui::SameLine();
        ImGui::TextDisabled("gamepad");
        ImGui::SameLine();
        if (ImGui::SmallButton("X"))
        {
            for (int j = i + 1; j < count; ++j)
            {
                values[j - 1] = values[j];
            }
            --count;
            if (dirty)
            {
                *dirty = true;
            }
            ImGui::PopID();
            break;
        }
        ImGui::PopID();
    }
    ImGui::PushID(idBase + 100);
    ImGui::BeginDisabled(count >= mh::InputMap::kMaxGamepad);
    if (ImGui::Button("Add gamepad"))
    {
        values[count++] = added;
        if (dirty)
        {
            *dirty = true;
        }
    }
    ImGui::EndDisabled();
    ImGui::PopID();
}

bool scancodeNameOk(const char* name)
{
    if (!name || !name[0])
    {
        return false;
    }
    return SDL_GetScancodeFromName(name) != SDL_SCANCODE_UNKNOWN;
}

int findCuratedIndex(const std::string& name)
{
    for (int i = 0; i < static_cast<int>(sizeof(kCuratedScancodeNames) / sizeof(kCuratedScancodeNames[0])); ++i)
    {
        if (name == kCuratedScancodeNames[i])
        {
            return i;
        }
    }
    return -1;
}

void drawKeyCombo(const char* id, std::string& keyName, bool* dirty)
{
    const int curated = findCuratedIndex(keyName);
    const char* preview = keyName.empty() ? "(pick key)" : keyName.c_str();
    if (ImGui::BeginCombo(id, preview))
    {
        for (int i = 0; i < static_cast<int>(sizeof(kCuratedScancodeNames) / sizeof(kCuratedScancodeNames[0])); ++i)
        {
            const bool selected = (curated == i);
            if (ImGui::Selectable(kCuratedScancodeNames[i], selected))
            {
                keyName = kCuratedScancodeNames[i];
                if (dirty)
                {
                    *dirty = true;
                }
            }
            if (selected)
            {
                ImGui::SetItemDefaultFocus();
            }
        }
        ImGui::EndCombo();
    }
}

bool generalSceneScanSkipped(const std::filesystem::path& relative)
{
    if (relative.empty())
    {
        return true;
    }
    const std::filesystem::path first = *relative.begin();
    const std::string name = genericUtf8Path(first);
    if (name.empty() || name[0] == '.')
    {
        return true;
    }
    return first == kProjectSourceFolder || first == kProjectBuildFolder || first == kProjectBehavioursFolder;
}

bool jsonSceneExtension(const std::filesystem::path& path)
{
    std::string ext = genericUtf8Path(path.extension());
    for (char& c : ext)
    {
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    }
    return ext == ".json";
}

bool fileIsWorld3dScene(const std::filesystem::path& path)
{
    std::ifstream in(path);
    if (!in)
    {
        return false;
    }
    try
    {
        nlohmann::json json;
        in >> json;
        if (!json.contains("kind") || !json["kind"].is_string())
        {
            return false;
        }
        const std::string kind = json["kind"].get<std::string>();
        return kind == "world3d" || kind == "world2d";
    }
    catch (const std::exception&)
    {
        return false;
    }
}

// Root world3d files first, then nested paths. Skips Source/, Build/, Behaviours/, and dot folders.
std::vector<std::string> discoverWorld3dScenes(const std::filesystem::path& root)
{
    std::vector<std::string> found;
    std::error_code ec;
    if (!std::filesystem::is_directory(root, ec))
    {
        return found;
    }
    std::filesystem::recursive_directory_iterator it(
        root,
        std::filesystem::directory_options::skip_permission_denied,
        ec);
    if (ec)
    {
        return found;
    }
    const std::filesystem::recursive_directory_iterator end;
    while (it != end)
    {
        const std::filesystem::path rel = std::filesystem::relative(it->path(), root, ec);
        if (ec)
        {
            ec.clear();
        }
        else if (generalSceneScanSkipped(rel))
        {
            std::error_code dirEc;
            if (it->is_directory(dirEc))
            {
                it.disable_recursion_pending();
            }
        }
        else if (it->is_regular_file(ec) && jsonSceneExtension(it->path()) && fileIsWorld3dScene(it->path()))
        {
            const std::string relative = projectRelativeUtf8(root, it->path());
            if (!relative.empty() && relative.find("..") == std::string::npos)
            {
                found.push_back(relative);
            }
        }
        ec.clear();
        it.increment(ec);
        if (ec)
        {
            ec.clear();
        }
    }
    std::sort(found.begin(), found.end(), [](const std::string& a, const std::string& b) {
        const bool aRoot = a.find('/') == std::string::npos;
        const bool bRoot = b.find('/') == std::string::npos;
        if (aRoot != bRoot)
        {
            return aRoot;
        }
        return a < b;
    });
    found.erase(std::unique(found.begin(), found.end()), found.end());
    return found;
}

std::string trimStartupMarkerLine(std::string text)
{
    while (!text.empty() && (text.back() == '\r' || text.back() == ' ' || text.back() == '\t'))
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
    for (char& c : text)
    {
        if (c == '\\')
        {
            c = '/';
        }
    }
    return text;
}

std::string firstStartupMarkerLine(const std::filesystem::path& marker)
{
    std::ifstream in(marker);
    if (!in)
    {
        return {};
    }
    std::string line;
    while (std::getline(in, line))
    {
        line = trimStartupMarkerLine(std::move(line));
        if (line.empty() || line[0] == '#')
        {
            continue;
        }
        return line;
    }
    return {};
}

bool sceneFileExists(const std::filesystem::path& root, const std::string& relative)
{
    std::error_code ec;
    return std::filesystem::is_regular_file(root / mh::pathFromUtf8(relative), ec);
}

bool writeStartupMarker(const std::filesystem::path& marker, const std::string& startup)
{
    std::error_code ec;
    if (startup.empty())
    {
        if (!std::filesystem::exists(marker, ec))
        {
            return !ec;
        }
        std::filesystem::remove(marker, ec);
        return !ec;
    }
    std::ofstream out(marker, std::ios::trunc);
    if (!out)
    {
        return false;
    }
    out << "# First scene Game.exe loads. The editor still opens the scene you had open.\n";
    out << startup << '\n';
    return static_cast<bool>(out);
}

} // namespace

namespace
{
// Defined with the Build Game window, further down.
bool drawBuildPngField(const char* label, std::string& value, const std::filesystem::path& projectRoot);
} // namespace

void Editor::loadGeneralSettingsEditModel()
{
    m_generalSettingsDirty = false;
    m_generalSettingsLoaded = false;
    m_generalScenes.clear();
    m_generalStartup.clear();
    m_generalStatus.clear();
    std::snprintf(m_generalExecutable, sizeof(m_generalExecutable), "%s", "game");
    m_generalIcon = m_library.buildSettings().windowsIcon;
    m_generalWebIcon = m_library.buildSettings().webIcon;

    const std::filesystem::path root = mh::contentDir();
    const std::vector<std::string> discovered = discoverWorld3dScenes(root);
    auto listed = [&](const std::string& relative) {
        for (const GeneralSceneEntry& entry : m_generalScenes)
        {
            if (entry.relative == relative)
            {
                return true;
            }
        }
        return false;
    };
    auto included = [&](const std::string& relative) {
        for (const GeneralSceneEntry& entry : m_generalScenes)
        {
            if (entry.relative == relative && entry.included)
            {
                return true;
            }
        }
        return false;
    };

    if (m_library.scenesPresent())
    {
        for (const std::string& saved : m_library.scenes())
        {
            GeneralSceneEntry entry;
            entry.relative = saved;
            entry.included = true;
            entry.missing = !sceneFileExists(root, saved);
            m_generalScenes.push_back(std::move(entry));
        }
        for (const std::string& found : discovered)
        {
            if (listed(found))
            {
                continue;
            }
            GeneralSceneEntry entry;
            entry.relative = found;
            entry.included = false;
            entry.missing = false;
            m_generalScenes.push_back(std::move(entry));
        }
    }
    else
    {
        for (const std::string& found : discovered)
        {
            GeneralSceneEntry entry;
            entry.relative = found;
            entry.included = true;
            entry.missing = false;
            m_generalScenes.push_back(std::move(entry));
        }
    }

    if (!m_library.startupScene().empty() && included(m_library.startupScene()))
    {
        m_generalStartup = m_library.startupScene();
    }
    else
    {
        const std::string marker = firstStartupMarkerLine(root / "startup.txt");
        if (!marker.empty() && included(marker))
        {
            m_generalStartup = marker;
        }
        else if (included("scene.json"))
        {
            m_generalStartup = "scene.json";
        }
        else
        {
            for (const GeneralSceneEntry& entry : m_generalScenes)
            {
                if (entry.included)
                {
                    m_generalStartup = entry.relative;
                    break;
                }
            }
        }
    }

    if (m_library.executablePresent() && !m_library.executable().empty())
    {
        std::snprintf(
            m_generalExecutable,
            sizeof(m_generalExecutable),
            "%s",
            m_library.executable().c_str());
    }

    if (!m_library.scenesPresent())
    {
        m_generalStatus = "No scenes list in project.json yet. Game still uses startup.txt until you save.";
    }
    else
    {
        m_generalStatus = "Loaded from project.json.";
    }
    m_generalSettingsLoaded = true;
}

bool Editor::saveGeneralSettingsEditModel()
{
    if (m_library.path().empty())
    {
        m_generalStatus = "Save blocked: no project.json loaded";
        return false;
    }

    std::string stem;
    std::string stemError;
    if (!normalizeExecutableStem(m_generalExecutable, stem, stemError))
    {
        m_generalStatus = stemError;
        setStatus(stemError, 4.0);
        return false;
    }
    // Checked before the library is touched: a rejected icon leaves project.json as it was.
    std::string icon;
    std::string webIcon;
    std::string iconError;
    if (!normalizeBuildIcon(m_generalIcon, icon, iconError) ||
        !normalizeBuildIcon(m_generalWebIcon, webIcon, iconError))
    {
        m_generalStatus = iconError;
        setStatus(iconError, 4.0);
        return false;
    }
    std::snprintf(m_generalExecutable, sizeof(m_generalExecutable), "%s", stem.c_str());
    m_library.setExecutable(stem);
    {
        const ProjectBuildSettings& saved = m_library.buildSettings();
        if (saved.windowsIcon != icon || saved.webIcon != webIcon)
        {
            ProjectBuildSettings build = saved;
            build.windowsIcon = icon;
            build.webIcon = webIcon;
            m_library.setBuildSettings(std::move(build));
        }
        m_generalIcon = icon;
        m_generalWebIcon = webIcon;
        m_buildWindowsIcon = icon;
        m_buildWebIcon = webIcon;
    }

    std::vector<std::string> included;
    included.reserve(m_generalScenes.size());
    for (const GeneralSceneEntry& entry : m_generalScenes)
    {
        if (entry.included)
        {
            included.push_back(entry.relative);
        }
    }
    std::string startup = m_generalStartup;
    if (std::find(included.begin(), included.end(), startup) == included.end())
    {
        startup.clear();
    }
    if (!m_library.setScenes(std::move(included), std::move(startup)))
    {
        m_generalStatus = "Save failed: could not write project.json";
        setStatus("Project scenes save failed", 4.0);
        return false;
    }
    m_generalStartup = m_library.startupScene();
    m_generalSettingsDirty = false;

    const bool markerOk = writeStartupMarker(m_library.path().parent_path() / "startup.txt", m_generalStartup);
    if (!markerOk)
    {
        m_generalStatus = "Saved scenes to project.json. Could not update startup.txt; Game uses project.json.";
    }
    else
    {
        m_generalStatus = "Saved. Game loads the startup scene. The editor still opens the scene you had open.";
    }
    setStatus("Project scenes saved", 3.0);
    return true;
}

void Editor::drawProjectSettingsGeneralTab()
{
    if (!m_generalSettingsLoaded)
    {
        loadGeneralSettingsEditModel();
    }

    ImGui::TextWrapped("Game loads the startup scene. The editor still opens the scene you had open.");
    ImGui::TextDisabled("%s", m_generalStatus.c_str());
    ImGui::Separator();

    if (ImGui::InputText("Executable", m_generalExecutable, sizeof(m_generalExecutable)))
    {
        m_generalSettingsDirty = true;
    }
#if defined(__APPLE__)
    ImGui::TextWrapped(
        "Application name. File > Build Game writes Build/Mac/<name>.app. "
        "A project with no saved name still writes game.app. The engine player stays Game. "
        "The window caption is the Title field on the Graphics tab.");
#elif defined(__linux__)
    ImGui::TextWrapped(
        "Packaged player file name, without its extension. File > Build Game writes Build/Linux/<name>.x86_64. "
        "A project with no saved name still writes game.x86_64. The engine player stays Game. "
        "The window caption is the Title field on the Graphics tab.");
#else
    ImGui::TextWrapped(
        "Packaged player file name, without .exe. File > Build Game writes Build/Windows/<name>.exe. "
        "A project with no saved name still writes game.exe. The engine player stays Game.exe. "
        "The window caption is the Title field on the Graphics tab.");
#endif
    if (drawBuildPngField("Icon", m_generalIcon, mh::contentDir()))
    {
        m_generalSettingsDirty = true;
    }
    if (drawBuildPngField("Web icon", m_generalWebIcon, mh::contentDir()))
    {
        m_generalSettingsDirty = true;
    }
    ImGui::TextWrapped(
        "A PNG in the project. Icon is the game window's and the packaged player's; empty leaves "
        "the engine's. Web icon is the page's. The Build Game window edits the same two.");
    ImGui::Separator();

    const char* preview = m_generalStartup.empty() ? "(none)" : m_generalStartup.c_str();
    if (ImGui::BeginCombo("Startup scene", preview))
    {
        if (ImGui::Selectable("(none)", m_generalStartup.empty()))
        {
            if (!m_generalStartup.empty())
            {
                m_generalStartup.clear();
                m_generalSettingsDirty = true;
            }
        }
        for (const GeneralSceneEntry& entry : m_generalScenes)
        {
            if (!entry.included)
            {
                continue;
            }
            const std::string label = entry.missing ? entry.relative + " (missing)" : entry.relative;
            const bool selected = m_generalStartup == entry.relative;
            if (ImGui::Selectable(label.c_str(), selected))
            {
                if (m_generalStartup != entry.relative)
                {
                    m_generalStartup = entry.relative;
                    m_generalSettingsDirty = true;
                }
            }
            if (selected)
            {
                ImGui::SetItemDefaultFocus();
            }
        }
        ImGui::EndCombo();
    }

    ImGui::TextUnformatted("Included");
    ImGui::BeginChild("##GeneralSceneList", ImVec2(0.f, -ImGui::GetFrameHeightWithSpacing() * 3.f), true);
    if (m_generalScenes.empty())
    {
        ImGui::TextDisabled("No world scenes found in this project.");
    }
    for (int i = 0; i < static_cast<int>(m_generalScenes.size()); ++i)
    {
        GeneralSceneEntry& entry = m_generalScenes[static_cast<std::size_t>(i)];
        ImGui::PushID(i);
        bool checked = entry.included;
        const std::string label = entry.missing ? entry.relative + " (missing)" : entry.relative;
        if (ImGui::Checkbox(label.c_str(), &checked))
        {
            entry.included = checked;
            m_generalSettingsDirty = true;
            if (!checked && m_generalStartup == entry.relative)
            {
                m_generalStartup.clear();
                const int count = static_cast<int>(m_generalScenes.size());
                for (int step = 1; step < count; ++step)
                {
                    const GeneralSceneEntry& other =
                        m_generalScenes[static_cast<std::size_t>((i + step) % count)];
                    if (other.included)
                    {
                        m_generalStartup = other.relative;
                        break;
                    }
                }
            }
            else if (checked && m_generalStartup.empty())
            {
                m_generalStartup = entry.relative;
            }
        }
        ImGui::PopID();
    }
    ImGui::EndChild();

    const bool canSave = !m_library.path().empty();
    if (ImGui::Button(m_generalSettingsDirty ? "Save General*" : "Save General") && canSave)
    {
        saveGeneralSettingsEditModel();
    }
    if (!canSave)
    {
        ImGui::SameLine();
        ImGui::TextDisabled("Open a project with project.json first.");
    }
}

void Editor::loadGraphicsSettingsEditModel()
{
    m_graphicsSettingsDirty = false;
    m_graphicsSettingsLoaded = false;
    m_graphicsStatus.clear();

    const ProjectGraphics& graphics = m_library.graphics();
    if (graphics.present)
    {
        std::string lower = graphics.renderer;
        for (char& c : lower)
        {
            c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        }
        const bool knownVulkan = (lower == "vulkan" || lower == "vk");
        const bool knownOpenGl =
            (lower == "opengl" || lower == "gl" || lower == "opengl3.3" || lower == "opengl3.3+");
        m_graphicsRendererIndex = knownVulkan ? 1 : 0;
        m_graphicsWidth = graphics.width > 0 ? graphics.width : 1280;
        m_graphicsFullscreen = graphics.fullscreen;
        m_graphicsHeight = graphics.height > 0 ? graphics.height : 720;
        std::snprintf(
            m_graphicsTitle,
            sizeof(m_graphicsTitle),
            "%s",
            graphics.title.empty() ? "Mostly Harmless" : graphics.title.c_str());
        m_graphicsIndirectBounces = mh::clampIndirectBounces(graphics.indirectBounces);
        m_graphicsTextureCompression = graphics.textureCompression == "bc7" ? 1 : 0;
        m_graphicsCompressedUiSheets = graphics.compressedUiSheets;
        m_graphicsNormalMapBc5 = graphics.normalMapCompression == "bc5";
        m_graphicsMaxTextureSize = graphics.maxTextureSize;
        m_graphicsPlatforms = graphics.platforms;
        m_graphicsAntiAliasing = antiAliasingIndex(graphics.antiAliasing);
        m_graphicsRenderScale = mh::clampRenderScale(graphics.renderScale);
        {
            mh::ShadowQuality quality = mh::ShadowQuality::High;
            mh::shadowQualityFromText(graphics.shadowQuality, quality);
            m_graphicsShadowQuality = static_cast<int>(quality);
        }
        m_graphicsLod = mh::sanitizeLod(graphics.lod);
        if (!knownVulkan && !knownOpenGl)
        {
            m_graphicsStatus =
                "Loaded from project.json graphics (unknown renderer '" + graphics.renderer
                + "' - combo shows OpenGL; Save will write opengl or vulkan)";
        }
        else
        {
            m_graphicsStatus = "Loaded from project.json graphics";
        }
    }
    else
    {
        // Seed edit model with sensible defaults; Save will write the graphics block.
        // Title matches New Project (folder name), not a fixed product string.
        m_graphicsRendererIndex = 1; // vulkan (matches Game/engine.json ship default)
        m_graphicsWidth = 1280;
        m_graphicsFullscreen = false;
        m_graphicsHeight = 720;
        const std::string seedTitle = pathToUtf8(mh::contentDir().filename());
        std::snprintf(
            m_graphicsTitle,
            sizeof(m_graphicsTitle),
            "%s",
            seedTitle.empty() ? "Mostly Harmless" : seedTitle.c_str());
        m_graphicsIndirectBounces = 2;
        m_graphicsTextureCompression = 0;
        m_graphicsCompressedUiSheets = false;
        m_graphicsNormalMapBc5 = false;
        m_graphicsMaxTextureSize = 0;
        m_graphicsPlatforms.clear();
        m_graphicsAntiAliasing = 0;
        m_graphicsRenderScale = 1.f;
        m_graphicsShadowQuality = 2;
        m_graphicsLod = mh::LodSettings{};
        m_graphicsStatus = "No graphics block yet - defaults shown; Save writes project.json";
    }
    applyEditorLod(m_graphicsLod);
    renderer().setIndirectBounces(m_graphicsIndirectBounces);
    renderer().setAntiAliasing(antiAliasingOfIndex(m_graphicsAntiAliasing));
    renderer().setRenderScale(m_graphicsRenderScale);
    renderer().setShadowQuality(static_cast<mh::ShadowQuality>(m_graphicsShadowQuality));
    m_graphicsSettingsLoaded = true;
}

void Editor::applyEditorLod(const mh::LodSettings& project)
{
    mh::LodSettings shown = mh::sanitizeLod(project);
    shown.animation = false;
    mh::setLodSettings(shown);
}

bool Editor::saveGraphicsSettingsEditModel()
{
    if (m_library.path().empty())
    {
        m_graphicsStatus = "Save blocked: no project.json loaded";
        return false;
    }
    if (m_graphicsWidth < 1 || m_graphicsHeight < 1)
    {
        m_graphicsStatus = "Save blocked: width and height must be >= 1";
        return false;
    }

    ProjectGraphics graphics;
    graphics.present = true;
    graphics.renderer = (m_graphicsRendererIndex == 1) ? "vulkan" : "opengl";
    graphics.width = m_graphicsWidth;
    graphics.fullscreen = m_graphicsFullscreen;
    graphics.height = m_graphicsHeight;
    graphics.title = m_graphicsTitle;
    graphics.indirectBounces = mh::clampIndirectBounces(m_graphicsIndirectBounces);
    graphics.textureCompression = m_graphicsTextureCompression == 1 ? "bc7" : "none";
    graphics.compressedUiSheets = m_graphicsCompressedUiSheets;
    graphics.normalMapCompression = m_graphicsNormalMapBc5 ? "bc5" : "bc7";
    graphics.maxTextureSize = m_graphicsMaxTextureSize;
    graphics.platforms = m_graphicsPlatforms;
    // What project.json has under "platforms" that is no platform's block stays as written.
    graphics.otherPlatforms = m_library.graphics().otherPlatforms;
    graphics.antiAliasing =
        kAntiAliasingNames[m_graphicsAntiAliasing >= 0 && m_graphicsAntiAliasing < 3 ? m_graphicsAntiAliasing : 0];
    graphics.renderScale = mh::clampRenderScale(m_graphicsRenderScale);
    graphics.shadowQuality = mh::shadowQualityText(static_cast<mh::ShadowQuality>(m_graphicsShadowQuality));
    m_graphicsLod = mh::sanitizeLod(m_graphicsLod);
    graphics.lod = m_graphicsLod;
    m_graphicsIndirectBounces = graphics.indirectBounces;
    if (!m_library.setGraphics(std::move(graphics)))
    {
        m_graphicsStatus = "Save failed: could not write project.json";
        setStatus("Project graphics save failed", 4.0);
        return false;
    }
    m_graphicsSettingsDirty = false;
    renderer().setIndirectBounces(m_graphicsIndirectBounces);
    renderer().setAntiAliasing(antiAliasingOfIndex(m_graphicsAntiAliasing));
    renderer().setRenderScale(m_graphicsRenderScale);
    renderer().setShadowQuality(static_cast<mh::ShadowQuality>(m_graphicsShadowQuality));
    m_graphicsStatus =
        "Saved to project.json. Renderer and size need Game restart / relaunch Build output. "
        "Title applies on next Game start (Editor window title stays project-named).";
    setStatus("Project graphics saved", 3.0);
    return true;
}

namespace
{
// The sizes a package's textures can be held to, as the settings offer them.
constexpr int kTextureSizeChoices[] = {0, 256, 512, 1024, 2048, 4096, 8192};

std::string textureSizeLabel(int size)
{
    return size <= 0 ? std::string("no limit") : std::to_string(size) + " pixels";
}
} // namespace

void Editor::drawPlatformGraphicsSettings(const char* platform, const char* title)
{
    // What the platform has of its own, as project.json has it: keys of the graphics block.
    nlohmann::json own = nlohmann::json::object();
    const auto found = m_graphicsPlatforms.find(platform);
    if (found != m_graphicsPlatforms.end())
    {
        nlohmann::json kept = nlohmann::json::parse(found->second.own, nullptr, false);
        if (kept.is_object())
        {
            own = std::move(kept);
        }
    }
    const bool web = std::string(platform) == "web";
    bool changed = false;
    ImGui::PushID(platform);
    ImGui::SeparatorText(title);
    // A value the platform has of its own is ticked. One that is not ticked shows the
    // project's, greyed. `has` comes back as the tick box is left.
    const auto tick = [&](const char* id, bool has) {
        bool ticked = has;
        ImGui::Checkbox(id, &ticked);
        if (ImGui::IsItemHovered())
        {
            ImGui::SetTooltip("Ticked: this platform has a value of its own.\nNot ticked: it goes by the project's, shown here.");
        }
        ImGui::SameLine();
        return ticked;
    };
    const auto text = [](const nlohmann::json& object, const char* key) {
        return object.contains(key) && object[key].is_string() ? object[key].get<std::string>() : std::string();
    };
    if (!own.contains("window") || !own["window"].is_object())
    {
        own.erase("window");
    }
    const auto ownWindow = [&](const char* key) { return own.contains("window") && own["window"].contains(key); };

    if (!web)
    {
        const bool has = own.contains("renderer");
        const bool ticked = tick("##ownRenderer", has);
        // A renderer the list does not offer (webgpu, written by hand) is kept until one is chosen.
        const std::string named = text(own, "renderer");
        int index = has ? (named == "vulkan" ? 1 : 0) : m_graphicsRendererIndex;
        const char* rendererItems[] = {"opengl", "vulkan"};
        const std::string shown = has && named != "opengl" && named != "vulkan" ? named : rendererItems[index];
        ImGui::BeginDisabled(!ticked);
        if (ImGui::BeginCombo("Renderer", shown.c_str()))
        {
            for (int i = 0; i < 2; ++i)
            {
                if (ImGui::Selectable(rendererItems[i], shown == rendererItems[i]))
                {
                    own["renderer"] = rendererItems[i];
                    changed = true;
                }
            }
            ImGui::EndCombo();
        }
        ImGui::EndDisabled();
        if (ticked != has)
        {
            if (ticked)
            {
                own["renderer"] = rendererItems[index];
            }
            else
            {
                own.erase("renderer");
            }
            changed = true;
        }
    }
    {
        const bool has = ownWindow("width") || ownWindow("height");
        const bool ticked = tick("##ownSize", has);
        int size[2] = {
            ownWindow("width") && own["window"]["width"].is_number_integer() ? own["window"]["width"].get<int>() : m_graphicsWidth,
            ownWindow("height") && own["window"]["height"].is_number_integer() ? own["window"]["height"].get<int>() : m_graphicsHeight};
        ImGui::BeginDisabled(!ticked);
        const bool edited = ImGui::InputInt2(web ? "Size of the page's picture" : "Window size", size);
        ImGui::EndDisabled();
        if (ticked && (edited || !has))
        {
            own["window"]["width"] = std::clamp(size[0], 1, 16384);
            own["window"]["height"] = std::clamp(size[1], 1, 16384);
            changed = true;
        }
        else if (!ticked && has)
        {
            own["window"].erase("width");
            own["window"].erase("height");
            changed = true;
        }
    }
    if (!web)
    {
        const bool has = ownWindow("fullscreen");
        const bool ticked = tick("##ownFullscreen", has);
        bool fullscreen = has && own["window"]["fullscreen"].is_boolean() ? own["window"]["fullscreen"].get<bool>() : m_graphicsFullscreen;
        ImGui::BeginDisabled(!ticked);
        const bool edited = ImGui::Checkbox("Fullscreen", &fullscreen);
        ImGui::EndDisabled();
        if (ticked && (edited || !has))
        {
            own["window"]["fullscreen"] = fullscreen;
            changed = true;
        }
        else if (!ticked && has)
        {
            own["window"].erase("fullscreen");
            changed = true;
        }
    }
    if (own.contains("window") && own["window"].empty())
    {
        own.erase("window");
    }
    {
        const bool has = own.contains("antiAliasing");
        const bool ticked = tick("##ownAntiAliasing", has);
        int index = has ? antiAliasingIndex(text(own, "antiAliasing")) : m_graphicsAntiAliasing;
        ImGui::BeginDisabled(!ticked);
        const bool edited = ImGui::Combo("Anti-aliasing", &index, kAntiAliasingNames, 3);
        ImGui::EndDisabled();
        if (ticked && (edited || !has))
        {
            own["antiAliasing"] = kAntiAliasingNames[index >= 0 && index < 3 ? index : 0];
            changed = true;
        }
        else if (!ticked && has)
        {
            own.erase("antiAliasing");
            changed = true;
        }
    }
    {
        const bool has = own.contains("renderScale");
        const bool ticked = tick("##ownRenderScale", has);
        float scale = has && own["renderScale"].is_number() ? mh::clampRenderScale(own["renderScale"].get<float>()) : m_graphicsRenderScale;
        ImGui::BeginDisabled(!ticked);
        const bool edited = ImGui::SliderFloat("Render scale", &scale, mh::kRenderScaleMin, mh::kRenderScaleMax, "%.2f");
        ImGui::EndDisabled();
        if (ticked && (edited || !has))
        {
            // Two decimals: what the slider shows.
            own["renderScale"] = std::round(static_cast<double>(mh::clampRenderScale(scale)) * 100.0) / 100.0;
            changed = true;
        }
        else if (!ticked && has)
        {
            own.erase("renderScale");
            changed = true;
        }
    }
    {
        const bool has = own.contains("shadowQuality");
        const bool ticked = tick("##ownShadowQuality", has);
        mh::ShadowQuality quality = static_cast<mh::ShadowQuality>(m_graphicsShadowQuality);
        if (has)
        {
            mh::shadowQualityFromText(text(own, "shadowQuality"), quality);
        }
        int index = static_cast<int>(quality);
        const char* shadowQualityItems[] = {"low", "medium", "high"};
        ImGui::BeginDisabled(!ticked);
        const bool edited = ImGui::Combo("Shadow quality", &index, shadowQualityItems, 3);
        ImGui::EndDisabled();
        if (ticked && (edited || !has))
        {
            own["shadowQuality"] = mh::shadowQualityText(static_cast<mh::ShadowQuality>(index >= 0 && index < 3 ? index : 2));
            changed = true;
        }
        else if (!ticked && has)
        {
            own.erase("shadowQuality");
            changed = true;
        }
    }
    {
        if (!own.contains("lod") || !own["lod"].is_object())
        {
            own.erase("lod");
        }
        const bool has = own.contains("lod") && own["lod"].contains("bias");
        const bool ticked = tick("##ownLodBias", has);
        float bias = has && own["lod"]["bias"].is_number() ? own["lod"]["bias"].get<float>() : m_graphicsLod.bias;
        ImGui::BeginDisabled(!ticked);
        const bool edited = ImGui::SliderFloat("LOD bias", &bias, mh::kLodBiasMin, mh::kLodBiasMax, "%.2f", ImGuiSliderFlags_Logarithmic);
        ImGui::EndDisabled();
        if (ticked && (edited || !has))
        {
            own["lod"]["bias"] = std::round(static_cast<double>(std::clamp(bias, mh::kLodBiasMin, mh::kLodBiasMax)) * 100.0) / 100.0;
            changed = true;
        }
        else if (!ticked && has)
        {
            own["lod"].erase("bias");
            changed = true;
        }
        if (own.contains("lod") && own["lod"].empty())
        {
            own.erase("lod");
        }
    }
    {
        // The first choice of each of these two is the project's own value, named beside it.
        const std::string projectCompression = std::string("as the project (") + (m_graphicsTextureCompression == 1 ? "bc7" : "none") + ")";
        const char* compressionItems[] = {projectCompression.c_str(), "none", "bc7"};
        const std::string named = text(own, "textureCompression");
        int compression = named == "none" ? 1 : (named == "bc7" ? 2 : 0);
        if (ImGui::Combo("Texture compression", &compression, compressionItems, 3))
        {
            if (compression == 0)
            {
                own.erase("textureCompression");
            }
            else
            {
                own["textureCompression"] = compression == 1 ? "none" : "bc7";
            }
            changed = true;
        }
        const int ownSize = own.contains("maxTextureSize") && own["maxTextureSize"].is_number_integer() ? own["maxTextureSize"].get<int>() : -1;
        const std::string projectSize = "as the project (" + textureSizeLabel(m_graphicsMaxTextureSize) + ")";
        const std::string shown = ownSize < 0 ? projectSize : textureSizeLabel(ownSize);
        if (ImGui::BeginCombo("Largest texture", shown.c_str()))
        {
            if (ImGui::Selectable(projectSize.c_str(), ownSize < 0))
            {
                own.erase("maxTextureSize");
                changed = true;
            }
            for (const int size : kTextureSizeChoices)
            {
                if (ImGui::Selectable(textureSizeLabel(size).c_str(), ownSize == size))
                {
                    own["maxTextureSize"] = size;
                    changed = true;
                }
            }
            ImGui::EndCombo();
        }
    }
    ImGui::PopID();
    if (changed)
    {
        // What project.json has there that the editor does not take stays with it.
        ProjectPlatformGraphics& kept = m_graphicsPlatforms[platform];
        kept.own = own.empty() ? std::string() : own.dump();
        if (kept.own.empty() && kept.unread.empty())
        {
            m_graphicsPlatforms.erase(platform);
        }
        m_graphicsSettingsDirty = true;
    }
}

void Editor::drawProjectSettingsGraphicsTab()
{
    if (!m_graphicsSettingsLoaded)
    {
        loadGraphicsSettingsEditModel();
    }

    ImGui::TextWrapped(
        "Game / Build window and renderer. The Editor process always stays OpenGL for ImGui. "
        "Post-process remains under View.");
    ImGui::TextDisabled("%s", m_graphicsStatus.c_str());
    ImGui::Separator();

    const char* rendererItems[] = {"opengl", "vulkan"};
    if (ImGui::Combo("Renderer", &m_graphicsRendererIndex, rendererItems, 2))
    {
        m_graphicsSettingsDirty = true;
    }
    ImGui::TextDisabled("Requires restarting Game / relaunching Build output. No hot-swap.");

    if (ImGui::InputInt("Width", &m_graphicsWidth))
    {
        m_graphicsSettingsDirty = true;
    }
    if (ImGui::InputInt("Height", &m_graphicsHeight))
    {
        m_graphicsSettingsDirty = true;
    }
    ImGui::TextDisabled("Size Apply is restart-only in v1.");
    if (ImGui::Checkbox("Fullscreen", &m_graphicsFullscreen))
    {
        m_graphicsSettingsDirty = true;
    }
    if (ImGui::IsItemHovered())
    {
        ImGui::SetTooltip(
            "The game starts filling the screen, at the desktop's resolution and without a border.\n"
            "A built game writes this, the size and the renderer to engine.json beside its exe,\n"
            "where whoever plays can change them.");
    }

    if (ImGui::InputText("Title", m_graphicsTitle, sizeof(m_graphicsTitle)))
    {
        m_graphicsSettingsDirty = true;
    }

    // Disney's indirect bounces are the scene's: Scene Settings > Visual style. An older
    // project.json value is kept on save as the one for scenes that name none.

    if (ImGui::Combo("Anti-aliasing", &m_graphicsAntiAliasing, kAntiAliasingNames, 3))
    {
        m_graphicsSettingsDirty = true;
        renderer().setAntiAliasing(antiAliasingOfIndex(m_graphicsAntiAliasing));
    }
    ImGui::TextDisabled(
        "smaa: edges are smoothed inside each frame. taa: the camera shifts by part of a pixel\n"
        "every frame and the frames are blended, which also calms the shimmer inside surfaces\n"
        "and in the distance. off: no smoothing at all, the cheapest.\n"
        "This view updates immediately. Save, then start the game again, to keep it there.");

    ImGui::BeginDisabled(m_graphicsAntiAliasing != 1);
    if (ImGui::SliderFloat(
            "Render scale", &m_graphicsRenderScale, mh::kRenderScaleMin, mh::kRenderScaleMax, "%.2f"))
    {
        m_graphicsRenderScale = mh::clampRenderScale(m_graphicsRenderScale);
        m_graphicsSettingsDirty = true;
        renderer().setRenderScale(m_graphicsRenderScale);
    }
    ImGui::EndDisabled();
    ImGui::TextDisabled(
        "taa only. The scene is drawn at this share of the window's width and height and taa\n"
        "brings it up to the window: 0.75 draws a little over half the pixels, 0.5 a quarter.\n"
        "Edges stay sharp. Textures get a little softer, and the UI is not affected.\n"
        "This view updates immediately. Save, then start the game again, to keep it there.");

    const char* shadowQualityItems[] = {"low", "medium", "high"};
    if (ImGui::Combo("Shadow quality", &m_graphicsShadowQuality, shadowQualityItems, 3))
    {
        m_graphicsShadowQuality = std::clamp(m_graphicsShadowQuality, 0, 2);
        m_graphicsSettingsDirty = true;
        renderer().setShadowQuality(static_cast<mh::ShadowQuality>(m_graphicsShadowQuality));
    }
    ImGui::TextDisabled(
        "high: every shadow map of a frame is a tile of one 8192 x 4096 image (128 MB), and a\n"
        "directional light draws three cascades, 16 m, 64 m and 256 m. medium: half that image\n"
        "on each side (32 MB) and every map in it, a quarter of the texels to draw; edges are a\n"
        "little softer. low: medium with two cascades, so the sun's shadow fades out about 50 m\n"
        "ahead of the camera. Each light's own quality still picks its map inside that.\n"
        "All three renderers. This view updates immediately. Save, then start the game again.");

    ImGui::SeparatorText("Level of detail");
    if (ImGui::SliderFloat("LOD bias", &m_graphicsLod.bias, mh::kLodBiasMin, mh::kLodBiasMax, "%.2f", ImGuiSliderFlags_Logarithmic))
    {
        m_graphicsLod = mh::sanitizeLod(m_graphicsLod);
        m_graphicsSettingsDirty = true;
        applyEditorLod(m_graphicsLod);
    }
    ImGui::TextDisabled(
        "Multiplies every distance of detail. Above 1 the detail lasts farther: a mesh keeps its\n"
        "own triangles while smaller on screen, and a swarm's distances (coarse triangles, shadows,\n"
        "standing still, not drawn) grow. Below 1 detail is dropped sooner. 1 is the engine as made.\n"
        "A game can change it while it runs (mh::setLodSettings). This view updates immediately.");
    if (ImGui::Checkbox("Animation LOD", &m_graphicsLod.animation))
    {
        m_graphicsSettingsDirty = true;
    }
    ImGui::BeginDisabled(!m_graphicsLod.animation);
    if (ImGui::DragFloat("Pose every frame up to (m)", &m_graphicsLod.animationDistance, 1.f, 0.f, 10000.f, "%.0f"))
    {
        m_graphicsLod = mh::sanitizeLod(m_graphicsLod);
        m_graphicsSettingsDirty = true;
    }
    if (ImGui::DragFloat("Stop posing beyond (m)", &m_graphicsLod.animationStopDistance, 1.f, 0.f, 10000.f, "%.0f"))
    {
        m_graphicsLod.animationStopDistance = std::max(m_graphicsLod.animationStopDistance, m_graphicsLod.animationDistance);
        m_graphicsLod = mh::sanitizeLod(m_graphicsLod);
        m_graphicsSettingsDirty = true;
    }
    ImGui::EndDisabled();
    ImGui::TextDisabled(
        "Characters with an Animator. Between the two distances a character the camera sees is\n"
        "posed one frame in three; one it does not see, or beyond the second distance, is not posed.\n"
        "Its clip's time and events go on all the same. An Animator with Always animate is left\n"
        "alone. Off: every character is posed every frame. Only the game does this: the editor\n"
        "always poses them. Save, then start the game again.");

    const char* compressionItems[] = {"none", "bc7"};
    if (ImGui::Combo("Texture compression", &m_graphicsTextureCompression, compressionItems, 2))
    {
        m_graphicsSettingsDirty = true;
    }
    ImGui::TextDisabled(
        "bc7: Build Game and Play write a compressed copy next to every material texture\n"
        "(.bc7s.dds for colour, .bc7l.dds for data) and the game loads it: a quarter of the\n"
        "video memory, mips included. The image is then deleted from the project unless\n"
        "something that is not a material uses it, so it is not packaged twice. Restore\n"
        "images brings back the ones that have an original in Source. Sprites, tilemaps, particles,\n"
        "and UI are never compressed. The editor and the web build read the compressed copy\n"
        "of an image that is gone.");
    if (ImGui::Checkbox("Normal maps as BC5", &m_graphicsNormalMapBc5))
    {
        m_graphicsSettingsDirty = true;
    }
    ImGui::TextDisabled(
        "On, with bc7 above: the compressed copy of a normal map is BC5, which keeps its x and\n"
        "its y apart, eight values each in a block, where BC7 as written here keeps sixteen\n"
        "colours on one line. For normal maps with fine grain. The same size on disk and in\n"
        "video memory. Only for an image no other data slot (metallic, roughness) uses. A copy\n"
        "already made is made again at the next Build Game or Play while its image is there:\n"
        "Restore images first for those whose image was removed.");
    if (ImGui::Checkbox("UI sheets from compressed copies", &m_graphicsCompressedUiSheets))
    {
        m_graphicsSettingsDirty = true;
    }
    ImGui::TextDisabled(
        "On: the game loads <atlas image>.bc7s.dds in place of a UI atlas's image when that\n"
        "copy was made from the image, or the image is gone. The editor writes such a copy only\n"
        "for an image that a material uses too; another tool can write the others. The editor\n"
        "always shows the image.");
    {
        const std::string shown = textureSizeLabel(m_graphicsMaxTextureSize);
        if (ImGui::BeginCombo("Largest texture in a package", shown.c_str()))
        {
            for (const int size : kTextureSizeChoices)
            {
                if (ImGui::Selectable(textureSizeLabel(size).c_str(), m_graphicsMaxTextureSize == size))
                {
                    m_graphicsMaxTextureSize = size;
                    m_graphicsSettingsDirty = true;
                }
            }
            ImGui::EndCombo();
        }
    }
    ImGui::TextDisabled(
        "A material's texture with a longer side than this is halved in the package until it\n"
        "fits: an image that is a PNG, and a compressed copy, which loses its first levels. The\n"
        "project keeps its textures as they are, and Play shows them whole. An image that a\n"
        "sprite, a tile map, a particle emitter or the UI names too is left as it is.");
    ImGui::SeparatorText("For each platform");
    ImGui::TextDisabled(
        "What the game has of its own on one platform, over what is set above: ticked, it is\n"
        "that platform's own; not ticked, the project's. The first is the platform this editor\n"
        "runs on: Play goes by it, and so does Build Game. A size of the page's picture, for the\n"
        "web, is the picture the page shows the game in.\n"
        "Texture compression none: the package carries the images in place of the compressed\n"
        "copies, cooked again from Source where there is an original and decoded from the copy\n"
        "where there is not. bc7: it carries the copies, made in the package when the project is\n"
        "not compressed. A browser cannot sample a compressed copy and decodes each one whole,\n"
        "so for the web a limit on the largest texture is what lowers the download and the memory.");
    {
        const std::string here = mh::graphicsPlatform();
        const std::string title = (here == "windows" ? "Windows" : (here == "mac" ? "macOS" : "Linux")) + std::string(" (Play and Build Game)");
        drawPlatformGraphicsSettings(here.c_str(), title.c_str());
    }
    drawPlatformGraphicsSettings("web", "Web");
    {
        // The run is on a worker thread. This tab shows its bar and collects its result.
        TextureCompressReport textures;
        bool compressOk = false;
        if (takeTextureCompressionResult(kTextureCompressFromSettings, textures, compressOk))
        {
            if (compressOk)
            {
                m_textureCompressStatus = textures.summary();
                if (!textures.firstError.empty())
                {
                    m_textureCompressStatus += ". " + textures.firstError;
                }
            }
            else
            {
                m_textureCompressStatus = "Could not read the project folder";
            }
        }
        const TextureCompressProgress compressing = textureCompressionProgress();
        ImGui::BeginDisabled(compressing.running);
        if (ImGui::Button("Compress textures now"))
        {
            if (startTextureCompression(mh::contentDir(), kTextureCompressFromSettings))
            {
                m_textureCompressStatus.clear();
            }
            else
            {
                m_textureCompressStatus = "A compression is already running";
            }
        }
        ImGui::SameLine();
        if (ImGui::Button("Restore images from Source"))
        {
            // Writes back every image an earlier compression removed.
            if (startTextureCompression(mh::contentDir(), kTextureCompressFromSettings, true))
            {
                m_textureCompressStatus.clear();
            }
            else
            {
                m_textureCompressStatus = "A compression is already running";
            }
        }
        if (ImGui::IsItemHovered())
        {
            ImGui::SetTooltip(
                "Recooks from Source every image that project.json records an original for and\n"
                "that is missing. An image deleted with no original there cannot be restored.\n"
                "With bc7 selected, the next Build Game or Play removes them\n"
                "again: choose none and save first to keep them.");
        }
        ImGui::EndDisabled();
        if (compressing.running)
        {
            ImGui::ProgressBar(compressing.fraction, ImVec2(440.f, 0.f));
            ImGui::TextDisabled("%s", compressing.label.empty() ? "Reading the project" : compressing.label.c_str());
        }
        else if (!m_textureCompressStatus.empty())
        {
            ImGui::TextWrapped("%s", m_textureCompressStatus.c_str());
        }
    }

    ImGui::Separator();
    const bool canSave = !m_library.path().empty();
    if (ImGui::Button(m_graphicsSettingsDirty ? "Save Graphics*" : "Save Graphics") && canSave)
    {
        saveGraphicsSettingsEditModel();
    }
    if (!canSave)
    {
        ImGui::SameLine();
        ImGui::TextDisabled("Open a project with project.json first.");
    }
}

void Editor::loadSplashSettingsEditModel()
{
    m_splashSettingsDirty = false;
    m_splashSettingsLoaded = false;
    m_splashStatus.clear();

    const mh::ProjectSplash& splash = m_library.splash();
    m_splashImage = splash.image;
    m_splashSeconds = mh::clampSplashSeconds(splash.seconds);
    m_splashSize = mh::clampSplashSize(splash.size);
    m_splashIntro = splash.intro.type == mh::SplashTransition::FadeToBlack ? 1 : 0;
    m_splashIntroSeconds = splash.intro.seconds;
    m_splashOutro = splash.outro.type == mh::SplashTransition::FadeToBlack ? 1 : 0;
    m_splashOutroSeconds = splash.outro.seconds;
    if (splash.present)
    {
        m_splashStatus = splash.image.empty()
            ? "Splash is saved with no image. The game will not wait."
            : "Loaded from project.json splash";
    }
    else
    {
        m_splashStatus = "No splash block yet. An empty image saves a splash the game skips.";
    }
    m_splashSettingsLoaded = true;
}

bool Editor::saveSplashSettingsEditModel()
{
    if (m_library.path().empty())
    {
        m_splashStatus = "Save blocked: no project.json loaded";
        return false;
    }

    mh::ProjectSplash splash;
    splash.image = m_splashImage;
    splash.seconds = m_splashSeconds;
    splash.size = m_splashSize;
    splash.intro.type = m_splashIntro == 1 ? mh::SplashTransition::FadeToBlack : mh::SplashTransition::None;
    splash.intro.seconds = m_splashIntroSeconds;
    splash.outro.type = m_splashOutro == 1 ? mh::SplashTransition::FadeToBlack : mh::SplashTransition::None;
    splash.outro.seconds = m_splashOutroSeconds;
    if (!m_library.setSplash(std::move(splash)))
    {
        m_splashStatus = "Save failed: image must be a project image path, or empty";
        setStatus("Splash screen save failed", 4.0);
        return false;
    }
    m_splashImage = m_library.splash().image;
    m_splashSeconds = m_library.splash().seconds;
    m_splashSize = m_library.splash().size;
    m_splashIntro = m_library.splash().intro.type == mh::SplashTransition::FadeToBlack ? 1 : 0;
    m_splashIntroSeconds = m_library.splash().intro.seconds;
    m_splashOutro = m_library.splash().outro.type == mh::SplashTransition::FadeToBlack ? 1 : 0;
    m_splashOutroSeconds = m_library.splash().outro.seconds;
    m_splashSettingsDirty = false;
    m_splashStatus = m_splashImage.empty()
        ? "Saved with no image. The game will not show a splash."
        : "Saved to project.json. The splash shows the next time the game starts.";
    setStatus("Splash screen saved", 3.0);
    return true;
}

void Editor::drawProjectSettingsSplashTab()
{
    if (!m_splashSettingsLoaded)
    {
        loadSplashSettingsEditModel();
    }

    ImGui::TextWrapped(
        "First image the game shows, before the startup scene loads. The picture stays centered. "
        "Size 0 keeps its pixel size; any other size fits it inside that fraction of the window, "
        "keeping its shape. Seconds are the hold, from 1 to 4. Intro plays before "
        "that hold and outro after it. Fade to black blends the image with the black background. "
        "Each fade is 0 to 4 seconds and starts at 0.5. An empty image skips the splash.");
    ImGui::TextDisabled("%s", m_splashStatus.c_str());
    ImGui::Separator();

    if (drawProjectImageField("Image", m_splashImage, mh::contentDir()))
    {
        m_splashSettingsDirty = true;
    }
    if (ImGui::SliderInt("Seconds", &m_splashSeconds, 1, 4))
    {
        m_splashSettingsDirty = true;
    }
    if (ImGui::SliderFloat("Size", &m_splashSize, 0.f, 1.f, m_splashSize > 0.f ? "%.2f of the window" : "pixel size"))
    {
        m_splashSize = mh::clampSplashSize(m_splashSize);
        m_splashSettingsDirty = true;
    }
    if (ImGui::Combo("Intro", &m_splashIntro, "None\0Fade to black\0"))
    {
        m_splashSettingsDirty = true;
    }
    if (ImGui::SliderFloat("Intro seconds", &m_splashIntroSeconds, 0.f, 4.f, "%.2f"))
    {
        m_splashSettingsDirty = true;
    }
    if (ImGui::Combo("Outro", &m_splashOutro, "None\0Fade to black\0"))
    {
        m_splashSettingsDirty = true;
    }
    if (ImGui::SliderFloat("Outro seconds", &m_splashOutroSeconds, 0.f, 4.f, "%.2f"))
    {
        m_splashSettingsDirty = true;
    }

    ImGui::Separator();
    const bool canSave = !m_library.path().empty();
    if (ImGui::Button(m_splashSettingsDirty ? "Save Splash*" : "Save Splash") && canSave)
    {
        saveSplashSettingsEditModel();
    }
    if (!canSave)
    {
        ImGui::SameLine();
        ImGui::TextDisabled("Open a project with project.json first.");
    }
}

void Editor::loadPhysicsSettingsEditModel()
{
    m_physicsSettingsDirty = false;
    m_physicsSettingsLoaded = false;
    m_physicsStatus.clear();
    m_physicsNewName[0] = '\0';
    m_physicsEdit = m_library.physicsPresent() ? m_library.physics() : mh::defaultCollisionLayers();
    m_physicsStatus = m_library.physicsPresent()
        ? "Loaded from project.json."
        : "No physics block yet. Save writes the matrix into project.json.";
    m_physicsSettingsLoaded = true;
}

bool Editor::savePhysicsSettingsEditModel()
{
    if (m_library.path().empty())
    {
        m_physicsStatus = "Save blocked: no project.json loaded";
        return false;
    }
    const std::string error = mh::collisionLayersRejectReason(m_physicsEdit);
    if (!error.empty())
    {
        m_physicsStatus = error;
        setStatus("Physics layers were not saved", 4.0);
        return false;
    }
    if (!m_library.setPhysics(m_physicsEdit))
    {
        m_physicsStatus = "Save failed";
        setStatus("Physics layers were not saved", 4.0);
        return false;
    }
    m_physicsEdit = m_library.physics();
    m_physicsSettingsDirty = false;
    m_physicsStatus = "Saved to project.json. The game reads this the next time it opens the project.";
    setStatus("Physics layers saved", 3.0);
    return true;
}

void Editor::drawProjectSettingsPhysicsTab()
{
    if (!m_physicsSettingsLoaded)
    {
        loadPhysicsSettingsEditModel();
    }

    ImGui::TextWrapped(
        "Default, Environment, Characters, UI, and Hidden stay. A new layer is added at the end. "
        "A check is shared by both sides, including a layer with itself. Removing a custom layer "
        "leaves that number empty, so a saved scene does not move onto another layer.");
    ImGui::TextDisabled("%s", m_physicsStatus.c_str());
    ImGui::Separator();

    int indices[mh::kMaxCollisionLayers];
    int indexCount = 0;
    for (int i = 0; i < m_physicsEdit.count; ++i)
    {
        if (m_physicsEdit.used[i])
        {
            indices[indexCount++] = i;
        }
    }

    std::string headers[mh::kMaxCollisionLayers];
    const ImGuiTableFlags tableFlags = ImGuiTableFlags_Borders | ImGuiTableFlags_RowBg | ImGuiTableFlags_ScrollX
        | ImGuiTableFlags_ScrollY;
    if (indexCount > 0
        && ImGui::BeginTable("##physicsMatrix", indexCount + 1, tableFlags, ImVec2(0.f, 280.f)))
    {
        ImGui::TableSetupScrollFreeze(1, 1);
        ImGui::TableSetupColumn("Layer", ImGuiTableColumnFlags_WidthFixed, 220.f);
        for (int column = 0; column < indexCount; ++column)
        {
            headers[column] = m_physicsEdit.name[indices[column]];
            ImGui::TableSetupColumn(headers[column].c_str(), ImGuiTableColumnFlags_WidthFixed, 88.f);
        }
        ImGui::TableHeadersRow();
        for (int row = 0; row < indexCount; ++row)
        {
            const int layer = indices[row];
            ImGui::TableNextRow();
            ImGui::TableSetColumnIndex(0);
            ImGui::PushID(layer);
            if (layer < mh::kBuiltinLayerCount)
            {
                ImGui::AlignTextToFramePadding();
                ImGui::TextUnformatted(m_physicsEdit.name[layer].c_str());
            }
            else
            {
                char buf[32]{};
                const std::string& current = m_physicsEdit.name[layer];
                const std::size_t copied = std::min(current.size(), sizeof(buf) - 1);
                std::memcpy(buf, current.data(), copied);
                ImGui::SetNextItemWidth(150.f);
                if (ImGui::InputText("##name", buf, sizeof(buf)))
                {
                    m_physicsEdit.name[layer] = buf;
                    m_physicsSettingsDirty = true;
                }
                ImGui::SameLine();
                if (ImGui::SmallButton("X"))
                {
                    mh::collisionLayersRemove(m_physicsEdit, layer);
                    m_physicsSettingsDirty = true;
                }
                if (ImGui::IsItemHovered())
                {
                    ImGui::SetTooltip("Remove this layer. Its number stays empty.");
                }
            }
            ImGui::PopID();
            for (int column = 0; column < indexCount; ++column)
            {
                ImGui::TableSetColumnIndex(column + 1);
                const int other = indices[column];
                ImGui::PushID(layer * mh::kMaxCollisionLayers + other);
                bool on = m_physicsEdit.collide[layer][other];
                if (ImGui::Checkbox("##hit", &on))
                {
                    mh::collisionLayersSetPair(m_physicsEdit, layer, other, on);
                    m_physicsSettingsDirty = true;
                }
                ImGui::PopID();
            }
        }
        ImGui::EndTable();
    }

    ImGui::Separator();
    ImGui::SetNextItemWidth(180.f);
    ImGui::InputTextWithHint("##newLayer", "New layer", m_physicsNewName, sizeof(m_physicsNewName));
    ImGui::SameLine();
    if (ImGui::Button("Add layer"))
    {
        std::string error;
        if (!mh::collisionLayersAdd(m_physicsEdit, m_physicsNewName, error))
        {
            m_physicsStatus = error;
        }
        else
        {
            m_physicsNewName[0] = '\0';
            m_physicsSettingsDirty = true;
            m_physicsStatus = "The new layer collides with Default, Environment, and Characters.";
        }
    }

    ImGui::Separator();
    const bool canSave = !m_library.path().empty();
    if (ImGui::Button(m_physicsSettingsDirty ? "Save Physics*" : "Save Physics") && canSave)
    {
        savePhysicsSettingsEditModel();
    }
    if (!canSave)
    {
        ImGui::SameLine();
        ImGui::TextDisabled("Open a project with project.json first.");
    }
}

void Editor::loadInputSettingsEditModel()
{
    m_inputEditActions.clear();
    m_inputSelected = -1;
    m_inputSettingsDirty = false;
    m_inputSettingsLoaded = false;
    m_inputStatus.clear();
    m_inputFreeKey[0] = '\0';

    const std::filesystem::path path = mh::contentDir() / "input.json";
    std::string error;
    mh::InputMap map;
    if (!map.load(path, error))
    {
        // Keep disk file untouched. Empty edit model is not save-ready (Save refuses
        // zero actions / stays disabled) so a failed load cannot clobber input.json.
        m_inputStatus = "Load failed: " + (error.empty() ? "unknown error" : error)
            + " (" + pathToUtf8(path) + "). Disk file left unchanged; Save disabled until actions exist.";
        m_inputSettingsLoaded = true;
        return;
    }

    m_inputEditActions.resize(map.size());
    for (std::size_t i = 0; i < map.size(); ++i)
    {
        map.actionDescAt(i, m_inputEditActions[i]);
    }
    if (!m_inputEditActions.empty())
    {
        m_inputSelected = 0;
    }
    m_inputStatus = pathToUtf8(path) + " (" + std::to_string(m_inputEditActions.size()) + " actions)";
    m_inputSettingsLoaded = true;

    std::string ensureError;
    if (!ensureInputAsset(mh::contentDir(), ensureError) && !ensureError.empty())
    {
        m_inputStatus += " | catalog: " + ensureError;
    }
}

bool Editor::saveInputSettingsEditModel()
{
    const std::filesystem::path path = mh::contentDir() / "input.json";
    std::string error;
    mh::InputMap map;
    if (m_inputEditActions.empty())
    {
        m_inputStatus = "Save blocked: cannot save empty input map";
        return false;
    }
    if (!map.replaceActions(m_inputEditActions.data(), m_inputEditActions.size(), error))
    {
        m_inputStatus = "Save blocked: " + error;
        return false;
    }

    // Snapshot prior disk bytes so a post-write verify failure can restore them.
    std::string priorBytes;
    bool havePrior = false;
    {
        std::ifstream priorFile(path, std::ios::binary);
        if (priorFile)
        {
            priorBytes.assign(
                std::istreambuf_iterator<char>(priorFile),
                std::istreambuf_iterator<char>());
            havePrior = true;
        }
    }

    if (!map.save(path, &error))
    {
        m_inputStatus = "Save failed: " + error;
        return false;
    }

    // Round-trip validate via Engine load.
    mh::InputMap verify;
    std::string verifyError;
    if (!verify.load(path, verifyError))
    {
        bool restored = false;
        if (havePrior)
        {
            std::ofstream restoreFile(path, std::ios::trunc | std::ios::binary);
            if (restoreFile)
            {
                restoreFile.write(priorBytes.data(), static_cast<std::streamsize>(priorBytes.size()));
                restoreFile.flush();
                restored = static_cast<bool>(restoreFile);
            }
        }
        m_inputStatus = std::string("Save verify failed")
            + (restored ? " (restored prior file)" : (havePrior ? " (restore failed)" : ""))
            + ": " + (verifyError.empty() ? "unknown error" : verifyError);
        // Keep dirty so the user can retry or discard intentionally.
        return false;
    }

    // Warm the Editor BaseGame map for play mode.
    std::string warmError;
    inputMap.load(path, warmError);

    std::string ensureError;
    if (!ensureInputAsset(mh::contentDir(), ensureError) && !ensureError.empty())
    {
        m_inputStatus = pathToUtf8(path) + " saved (" + std::to_string(verify.size())
            + " actions) | catalog: " + ensureError;
    }
    else
    {
        m_inputStatus = pathToUtf8(path) + " saved (" + std::to_string(verify.size()) + " actions)";
    }
    m_inputSettingsDirty = false;
    setStatus("Input map saved", 3.0);
    return true;
}

namespace
{

// A table cell shows a newline as the two characters \n, and reads them back as one.
std::string localeCellText(const std::string& text)
{
    std::string out;
    out.reserve(text.size());
    for (char c : text)
    {
        if (c == '\n')
        {
            out += "\\n";
        }
        else
        {
            out += c;
        }
    }
    return out;
}

std::string localeTextFromCell(const char* cell)
{
    std::string out;
    for (const char* p = cell; *p; ++p)
    {
        if (p[0] == '\\' && p[1] == 'n')
        {
            out += '\n';
            ++p;
        }
        else
        {
            out += *p;
        }
    }
    return out;
}

std::string localeFold(std::string text)
{
    for (char& c : text)
    {
        if (c >= 'A' && c <= 'Z')
        {
            c = static_cast<char>(c - 'A' + 'a');
        }
    }
    return text;
}

mh::LocaleFile* findLocaleFile(std::vector<mh::LocaleFile>& files, const std::string& code)
{
    for (mh::LocaleFile& file : files)
    {
        if (file.code == code)
        {
            return &file;
        }
    }
    return nullptr;
}

} // namespace

void Editor::reloadEditorLocalization()
{
    // The preview keeps its language while that file is there; else it shows the default.
    const std::string preview = mh::localization().language();
    std::error_code ec;
    const bool previewSaved =
        !preview.empty() && std::filesystem::exists(mh::localeFilePath(mh::contentDir(), preview), ec);
    mh::localization().loadProject(
        mh::contentDir(),
        previewSaved ? preview : mh::loadProjectDefaultLanguage(mh::contentDir() / "project.json"));
    markUiPreviewDirty();
}

void Editor::loadLocalizationEditModel()
{
    m_locRemovedCodes.clear();
    m_locSelectedKey.clear();
    m_locRenameKey[0] = '\0';
    m_localizationSettingsDirty = false;
    m_localizationSettingsLoaded = true;
    std::vector<std::string> errors;
    m_locEditFiles = mh::loadProjectLocales(mh::contentDir(), &errors);
    m_locEditDefault = m_library.defaultLanguage();
    std::size_t keys = 0;
    for (const mh::LocaleFile& file : m_locEditFiles)
    {
        keys = std::max(keys, file.strings.size());
    }
    m_locStatus = pathToUtf8(mh::contentDir() / mh::kLocaleFolder) + " (" + std::to_string(m_locEditFiles.size())
        + (m_locEditFiles.size() == 1 ? " language)" : " languages)");
    if (!errors.empty())
    {
        // A file that did not load stays on disk untouched; Save only writes the ones shown.
        m_locStatus += " | not loaded: " + errors.front();
        if (errors.size() > 1)
        {
            m_locStatus += " (and " + std::to_string(errors.size() - 1) + " more)";
        }
    }
}

bool Editor::saveLocalizationEditModel()
{
    const std::filesystem::path root = mh::contentDir();
    for (const std::string& code : m_locRemovedCodes)
    {
        if (findLocaleFile(m_locEditFiles, code))
        {
            continue;
        }
        std::error_code ec;
        std::filesystem::remove(mh::localeFilePath(root, code), ec);
        if (ec)
        {
            m_locStatus = "Save failed: could not delete locale/" + code + ".json";
            return false;
        }
    }
    m_locRemovedCodes.clear();
    for (const mh::LocaleFile& file : m_locEditFiles)
    {
        std::string error;
        if (!mh::saveLocaleFile(mh::localeFilePath(root, file.code), file, error))
        {
            m_locStatus = "Save failed: locale/" + file.code + ".json: " + error;
            return false;
        }
    }
    if (!m_locEditDefault.empty() && !findLocaleFile(m_locEditFiles, m_locEditDefault))
    {
        m_locEditDefault.clear();
    }
    if (m_library.defaultLanguage() != m_locEditDefault && !m_library.setDefaultLanguage(m_locEditDefault))
    {
        m_locStatus = "Save failed: could not write the default language to project.json";
        return false;
    }
    m_localizationSettingsDirty = false;
    reloadEditorLocalization();
    m_locStatus = pathToUtf8(root / mh::kLocaleFolder) + " saved (" + std::to_string(m_locEditFiles.size())
        + (m_locEditFiles.size() == 1 ? " language)" : " languages)");
    setStatus("Localization saved", 3.0);
    return true;
}

void Editor::drawProjectSettingsLocalizationTab()
{
    if (!m_localizationSettingsLoaded)
    {
        loadLocalizationEditModel();
    }
    ImGui::TextDisabled("%s", m_locStatus.c_str());
    ImGui::Separator();

    // Languages: one file each.
    int removeIndex = -1;
    if (m_locEditFiles.empty())
    {
        ImGui::TextDisabled("No languages yet. Add one with a code such as es, en or pt-BR: it becomes locale/<code>.json.");
    }
    else if (ImGui::BeginTable("##LocLanguages", 4, ImGuiTableFlags_SizingFixedFit | ImGuiTableFlags_RowBg))
    {
        ImGui::TableSetupColumn("Code");
        ImGui::TableSetupColumn("Name", ImGuiTableColumnFlags_WidthStretch);
        ImGui::TableSetupColumn("Default");
        ImGui::TableSetupColumn("");
        ImGui::TableHeadersRow();
        for (int i = 0; i < static_cast<int>(m_locEditFiles.size()); ++i)
        {
            mh::LocaleFile& file = m_locEditFiles[static_cast<std::size_t>(i)];
            ImGui::TableNextRow();
            ImGui::PushID(i);
            ImGui::TableSetColumnIndex(0);
            ImGui::TextUnformatted(file.code.c_str());
            ImGui::TableSetColumnIndex(1);
            char name[128];
            std::snprintf(name, sizeof(name), "%s", file.name.c_str());
            ImGui::SetNextItemWidth(-FLT_MIN);
            if (ImGui::InputTextWithHint("##name", "name a language menu shows", name, sizeof(name)))
            {
                file.name = name;
                m_localizationSettingsDirty = true;
            }
            ImGui::TableSetColumnIndex(2);
            if (ImGui::RadioButton("##default", m_locEditDefault == file.code))
            {
                m_locEditDefault = file.code;
                m_localizationSettingsDirty = true;
            }
            if (ImGui::IsItemHovered())
            {
                ImGui::SetTooltip("A key this language lacks shows the default language's text.");
            }
            ImGui::TableSetColumnIndex(3);
            if (ImGui::SmallButton("Remove"))
            {
                removeIndex = i;
            }
            ImGui::PopID();
        }
        ImGui::EndTable();
    }
    if (removeIndex >= 0)
    {
        const std::string code = m_locEditFiles[static_cast<std::size_t>(removeIndex)].code;
        m_locEditFiles.erase(m_locEditFiles.begin() + removeIndex);
        m_locRemovedCodes.push_back(code);
        if (m_locEditDefault == code)
        {
            m_locEditDefault = m_locEditFiles.empty() ? std::string{} : m_locEditFiles.front().code;
        }
        m_localizationSettingsDirty = true;
    }

    {
        ImGui::SetNextItemWidth(90.f);
        ImGui::InputTextWithHint("##LocNewCode", "code: es", m_locNewCode, sizeof(m_locNewCode));
        ImGui::SameLine();
        ImGui::SetNextItemWidth(170.f);
        ImGui::InputTextWithHint("##LocNewName", "name: Español", m_locNewName, sizeof(m_locNewName));
        ImGui::SameLine();
        const std::string code = m_locNewCode;
        const bool removedHere =
            std::find(m_locRemovedCodes.begin(), m_locRemovedCodes.end(), code) != m_locRemovedCodes.end();
        std::error_code ec;
        const bool listed = findLocaleFile(m_locEditFiles, code) != nullptr;
        const bool unreadOnDisk = !listed && !removedHere && mh::isLanguageCode(code)
            && std::filesystem::exists(mh::localeFilePath(mh::contentDir(), code), ec);
        const bool canAdd = mh::isLanguageCode(code) && !listed && !unreadOnDisk;
        ImGui::BeginDisabled(!canAdd);
        if (ImGui::Button("Add language"))
        {
            mh::LocaleFile file;
            file.code = code;
            file.name = m_locNewName;
            m_locEditFiles.push_back(std::move(file));
            std::sort(m_locEditFiles.begin(), m_locEditFiles.end(), [](const mh::LocaleFile& a, const mh::LocaleFile& b) {
                return a.code < b.code;
            });
            m_locRemovedCodes.erase(
                std::remove(m_locRemovedCodes.begin(), m_locRemovedCodes.end(), code), m_locRemovedCodes.end());
            if (m_locEditDefault.empty())
            {
                m_locEditDefault = code;
            }
            m_locNewCode[0] = '\0';
            m_locNewName[0] = '\0';
            m_localizationSettingsDirty = true;
        }
        ImGui::EndDisabled();
        if (!code.empty() && !canAdd)
        {
            ImGui::SameLine();
            ImGui::TextDisabled(
                listed ? "already listed"
                       : (unreadOnDisk ? "that file exists and did not load; fix it on disk"
                                       : "a code is 2-3 lowercase letters, then -parts: es, pt-BR"));
        }
    }

    // What the UI view shows. Only saved files reach it.
    {
        const std::vector<mh::Localization::Language> saved = mh::localization().languages();
        const std::string current = mh::localization().language();
        ImGui::SetNextItemWidth(200.f);
        if (ImGui::BeginCombo("Preview language", current.empty() ? "(none saved)" : current.c_str()))
        {
            for (const mh::Localization::Language& language : saved)
            {
                const std::string label = language.code + "  " + language.name;
                if (ImGui::Selectable(label.c_str(), language.code == current))
                {
                    mh::localization().setLanguage(language.code);
                    markUiPreviewDirty();
                }
            }
            ImGui::EndCombo();
        }
        if (ImGui::IsItemHovered())
        {
            ImGui::SetTooltip(
                "The language keyed labels show in the UI view. Editor only: the game picks the\n"
                "player's system language when it has it, else the default.");
        }
    }
    ImGui::Separator();

    // Strings: every key any language has, one column per language.
    std::vector<std::string> keys;
    {
        std::set<std::string> all;
        for (const mh::LocaleFile& file : m_locEditFiles)
        {
            for (const auto& entry : file.strings)
            {
                all.insert(entry.first);
            }
        }
        keys.assign(all.begin(), all.end());
    }
    ImGui::SetNextItemWidth(260.f);
    ImGui::InputTextWithHint("##LocFilter", "filter keys and text", m_locFilter, sizeof(m_locFilter));
    ImGui::SameLine();
    ImGui::TextDisabled("%d keys. An empty cell is missing: the game shows the default language there.",
        static_cast<int>(keys.size()));
    const std::string filter = localeFold(m_locFilter);
    std::vector<const std::string*> shown;
    for (const std::string& key : keys)
    {
        bool match = filter.empty() || localeFold(key).find(filter) != std::string::npos;
        for (std::size_t j = 0; !match && j < m_locEditFiles.size(); ++j)
        {
            const auto it = m_locEditFiles[j].strings.find(key);
            match = it != m_locEditFiles[j].strings.end() && localeFold(it->second).find(filter) != std::string::npos;
        }
        if (match)
        {
            shown.push_back(&key);
        }
    }

    const int columns = 1 + static_cast<int>(m_locEditFiles.size());
    const float tableHeight =
        std::max(120.f, ImGui::GetContentRegionAvail().y - 3.f * ImGui::GetFrameHeightWithSpacing() - 44.f);
    if (!m_locEditFiles.empty()
        && ImGui::BeginTable(
            "##LocStrings",
            columns,
            ImGuiTableFlags_ScrollY | ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerV | ImGuiTableFlags_Resizable,
            ImVec2(0.f, tableHeight)))
    {
        ImGui::TableSetupScrollFreeze(1, 1);
        ImGui::TableSetupColumn("Key", ImGuiTableColumnFlags_WidthFixed, 190.f);
        std::vector<std::string> headers;
        for (const mh::LocaleFile& file : m_locEditFiles)
        {
            const int missing = static_cast<int>(keys.size()) - static_cast<int>(file.strings.size());
            std::string header = file.code;
            if (file.code == m_locEditDefault)
            {
                header += " (default)";
            }
            if (missing > 0)
            {
                header += " - " + std::to_string(missing) + " missing";
            }
            headers.push_back(header);
        }
        for (const std::string& header : headers)
        {
            ImGui::TableSetupColumn(header.c_str(), ImGuiTableColumnFlags_WidthStretch);
        }
        ImGui::TableHeadersRow();
        ImGuiListClipper clipper;
        clipper.Begin(static_cast<int>(shown.size()));
        while (clipper.Step())
        {
            for (int row = clipper.DisplayStart; row < clipper.DisplayEnd; ++row)
            {
                const std::string& key = *shown[static_cast<std::size_t>(row)];
                ImGui::TableNextRow();
                ImGui::PushID(key.c_str());
                ImGui::TableSetColumnIndex(0);
                if (ImGui::Selectable(key.c_str(), m_locSelectedKey == key))
                {
                    m_locSelectedKey = key;
                    std::snprintf(m_locRenameKey, sizeof(m_locRenameKey), "%s", key.c_str());
                }
                for (int j = 0; j < static_cast<int>(m_locEditFiles.size()); ++j)
                {
                    mh::LocaleFile& file = m_locEditFiles[static_cast<std::size_t>(j)];
                    ImGui::TableSetColumnIndex(1 + j);
                    ImGui::PushID(j);
                    const auto it = file.strings.find(key);
                    const bool has = it != file.strings.end();
                    char cell[2048];
                    std::snprintf(cell, sizeof(cell), "%s", has ? localeCellText(it->second).c_str() : "");
                    ImGui::SetNextItemWidth(-FLT_MIN);
                    if (!has)
                    {
                        ImGui::PushStyleColor(ImGuiCol_FrameBg, ImVec4(0.42f, 0.16f, 0.16f, 0.6f));
                    }
                    const bool changed = ImGui::InputTextWithHint("##cell", "missing", cell, sizeof(cell));
                    if (!has)
                    {
                        ImGui::PopStyleColor();
                    }
                    if (has && ImGui::IsItemHovered() && !ImGui::IsItemActive() && it->second.size() > 32)
                    {
                        ImGui::SetTooltip("%s", it->second.c_str());
                    }
                    if (changed)
                    {
                        std::string text = localeTextFromCell(cell);
                        if (text.empty())
                        {
                            file.strings.erase(key);
                        }
                        else
                        {
                            file.strings[key] = std::move(text);
                        }
                        m_localizationSettingsDirty = true;
                    }
                    ImGui::PopID();
                }
                ImGui::PopID();
            }
        }
        ImGui::EndTable();
    }

    // The selected key: rename it in every language, or delete it.
    const bool selectedListed = std::binary_search(keys.begin(), keys.end(), m_locSelectedKey);
    if (selectedListed)
    {
        ImGui::AlignTextToFramePadding();
        ImGui::TextUnformatted("Selected");
        ImGui::SameLine();
        ImGui::SetNextItemWidth(220.f);
        ImGui::InputText("##LocRename", m_locRenameKey, sizeof(m_locRenameKey));
        ImGui::SameLine();
        const std::string renamed = m_locRenameKey;
        const bool canRename = renamed != m_locSelectedKey && mh::isLocaleKey(renamed)
            && !std::binary_search(keys.begin(), keys.end(), renamed);
        ImGui::BeginDisabled(!canRename);
        if (ImGui::Button("Rename"))
        {
            for (mh::LocaleFile& file : m_locEditFiles)
            {
                const auto it = file.strings.find(m_locSelectedKey);
                if (it != file.strings.end())
                {
                    std::string text = std::move(it->second);
                    file.strings.erase(it);
                    file.strings[renamed] = std::move(text);
                }
            }
            m_locSelectedKey = renamed;
            m_localizationSettingsDirty = true;
        }
        ImGui::EndDisabled();
        if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
        {
            ImGui::SetTooltip("Widgets and behaviours that use the old key are not changed.");
        }
        ImGui::SameLine();
        if (ImGui::Button("Delete key"))
        {
            for (mh::LocaleFile& file : m_locEditFiles)
            {
                file.strings.erase(m_locSelectedKey);
            }
            m_locSelectedKey.clear();
            m_locRenameKey[0] = '\0';
            m_localizationSettingsDirty = true;
        }
    }
    else
    {
        ImGui::TextDisabled("Select a key to rename or delete it.");
    }

    // A new key starts with its text in the default language.
    {
        mh::LocaleFile* target = findLocaleFile(m_locEditFiles, m_locEditDefault);
        if (!target && !m_locEditFiles.empty())
        {
            target = &m_locEditFiles.front();
        }
        ImGui::SetNextItemWidth(190.f);
        ImGui::InputTextWithHint("##LocNewKey", "new key: menu.play", m_locNewKey, sizeof(m_locNewKey));
        ImGui::SameLine();
        const std::string hint = target ? "text in " + target->code : std::string("add a language first");
        ImGui::SetNextItemWidth(280.f);
        ImGui::InputTextWithHint("##LocNewKeyText", hint.c_str(), m_locNewKeyText, sizeof(m_locNewKeyText));
        ImGui::SameLine();
        const std::string newKey = m_locNewKey;
        const bool canAddKey = target && mh::isLocaleKey(newKey) && m_locNewKeyText[0] != '\0'
            && !std::binary_search(keys.begin(), keys.end(), newKey);
        ImGui::BeginDisabled(!canAddKey);
        if (ImGui::Button("Add key"))
        {
            target->strings[newKey] = localeTextFromCell(m_locNewKeyText);
            m_locSelectedKey = newKey;
            std::snprintf(m_locRenameKey, sizeof(m_locRenameKey), "%s", newKey.c_str());
            m_locNewKey[0] = '\0';
            m_locNewKeyText[0] = '\0';
            m_localizationSettingsDirty = true;
        }
        ImGui::EndDisabled();
        if (!newKey.empty() && !mh::isLocaleKey(newKey))
        {
            ImGui::SameLine();
            ImGui::TextDisabled("letters, digits, '.', '_' and '-'");
        }
        else if (std::binary_search(keys.begin(), keys.end(), newKey))
        {
            ImGui::SameLine();
            ImGui::TextDisabled("already a key");
        }
    }

    if (ImGui::Button(m_localizationSettingsDirty ? "Save Localization*" : "Save Localization"))
    {
        saveLocalizationEditModel();
    }
    ImGui::SameLine();
    if (ImGui::Button(m_localizationSettingsDirty ? "Discard and reload" : "Reload from disk"))
    {
        loadLocalizationEditModel();
        reloadEditorLocalization();
    }
}

void Editor::drawInputDiscardConfirmPopup()
{
    if (m_openInputDiscardConfirm)
    {
        ImGui::OpenPopup("Discard Project Settings");
        m_openInputDiscardConfirm = false;
    }
    if (!ImGui::BeginPopupModal("Discard Project Settings", nullptr, ImGuiWindowFlags_AlwaysAutoResize))
    {
        return;
    }
    ImGui::TextUnformatted("Discard unsaved Project Settings edits?");
    if (ImGui::Button("Discard", ImVec2(120, 0)))
    {
        m_inputSettingsDirty = false;
        m_graphicsSettingsDirty = false;
        m_generalSettingsDirty = false;
        m_splashSettingsDirty = false;
        m_physicsSettingsDirty = false;
        m_localizationSettingsDirty = false;
        loadInputSettingsEditModel();
        loadGraphicsSettingsEditModel();
        loadGeneralSettingsEditModel();
        loadSplashSettingsEditModel();
        loadPhysicsSettingsEditModel();
        loadLocalizationEditModel();
        m_closeProjectSettingsAfterDiscard = true;
        ImGui::CloseCurrentPopup();
    }
    ImGui::SameLine();
    if (ImGui::Button("Cancel", ImVec2(120, 0)))
    {
        ImGui::CloseCurrentPopup();
    }
    ImGui::EndPopup();
}

void Editor::drawProjectSettingsInputTab()
{
    if (!m_inputSettingsLoaded)
    {
        loadInputSettingsEditModel();
    }

    ImGui::TextDisabled("%s", m_inputStatus.c_str());
    ImGui::Separator();

    const float listWidth = 220.f;
    ImGui::BeginChild("##InputActionList", ImVec2(listWidth, -60.f), true);
    for (int i = 0; i < static_cast<int>(m_inputEditActions.size()); ++i)
    {
        const mh::InputActionDesc& action = m_inputEditActions[static_cast<std::size_t>(i)];
        const char* badge = action.axis ? "axis" : "btn";
        char label[160];
        std::snprintf(label, sizeof(label), "%s  [%s]##act%d",
            action.name.empty() ? "(unnamed)" : action.name.c_str(),
            badge,
            i);
        if (ImGui::Selectable(label, m_inputSelected == i))
        {
            m_inputSelected = i;
            m_inputFreeKey[0] = '\0';
        }
    }
    ImGui::EndChild();

    ImGui::SameLine();
    ImGui::BeginChild("##InputActionDetail", ImVec2(0.f, -60.f), true);
    if (m_inputSelected >= 0 && m_inputSelected < static_cast<int>(m_inputEditActions.size()))
    {
        mh::InputActionDesc& action = m_inputEditActions[static_cast<std::size_t>(m_inputSelected)];
        char nameBuf[128];
        std::snprintf(nameBuf, sizeof(nameBuf), "%s", action.name.c_str());
        if (ImGui::InputText("Name", nameBuf, sizeof(nameBuf)))
        {
            action.name = nameBuf;
            m_inputSettingsDirty = true;
        }

        int type = action.axis ? 1 : 0;
        if (ImGui::RadioButton("Button", type == 0))
        {
            if (action.axis)
            {
                action.axis = false;
                action.positiveCount = 0;
                action.negativeCount = 0;
                action.gamepadCount = 0;
                action.gamepadPositiveCount = 0;
                action.gamepadNegativeCount = 0;
                m_inputSettingsDirty = true;
            }
        }
        ImGui::SameLine();
        if (ImGui::RadioButton("Axis", type == 1))
        {
            if (!action.axis)
            {
                action.axis = true;
                action.keyCount = 0;
                action.mouseCount = 0;
                action.gamepadCount = 0;
                m_inputSettingsDirty = true;
            }
        }

        int ctx = action.menu ? 1 : 0;
        if (ImGui::RadioButton("Gameplay", ctx == 0))
        {
            if (action.menu)
            {
                action.menu = false;
                action.yieldToText = false;
                m_inputSettingsDirty = true;
            }
        }
        ImGui::SameLine();
        if (ImGui::RadioButton("Menu", ctx == 1))
        {
            if (!action.menu)
            {
                action.menu = true;
                m_inputSettingsDirty = true;
            }
        }
        if (action.menu)
        {
            if (ImGui::Checkbox("Yield to text", &action.yieldToText))
            {
                m_inputSettingsDirty = true;
            }
        }

        if (action.axis)
        {
            ImGui::Separator();
            ImGui::TextUnformatted("Positive keys");
            for (int i = 0; i < action.positiveCount; ++i)
            {
                ImGui::PushID(1000 + i);
                drawKeyCombo("##pos", action.positive[i], &m_inputSettingsDirty);
                ImGui::SameLine();
                if (ImGui::SmallButton("X"))
                {
                    for (int j = i + 1; j < action.positiveCount; ++j)
                    {
                        action.positive[j - 1] = action.positive[j];
                    }
                    --action.positiveCount;
                    m_inputSettingsDirty = true;
                    ImGui::PopID();
                    break;
                }
                ImGui::PopID();
            }
            if (action.positiveCount < mh::InputMap::kMaxKeys)
            {
                if (ImGui::Button("Add positive"))
                {
                    action.positive[action.positiveCount++] = "W";
                    m_inputSettingsDirty = true;
                }
            }
            else
            {
                ImGui::BeginDisabled();
                ImGui::Button("Add positive");
                ImGui::EndDisabled();
            }

            ImGui::TextUnformatted("Negative keys");
            for (int i = 0; i < action.negativeCount; ++i)
            {
                ImGui::PushID(2000 + i);
                drawKeyCombo("##neg", action.negative[i], &m_inputSettingsDirty);
                ImGui::SameLine();
                if (ImGui::SmallButton("X"))
                {
                    for (int j = i + 1; j < action.negativeCount; ++j)
                    {
                        action.negative[j - 1] = action.negative[j];
                    }
                    --action.negativeCount;
                    m_inputSettingsDirty = true;
                    ImGui::PopID();
                    break;
                }
                ImGui::PopID();
            }
            if (action.negativeCount < mh::InputMap::kMaxKeys)
            {
                if (ImGui::Button("Add negative"))
                {
                    action.negative[action.negativeCount++] = "S";
                    m_inputSettingsDirty = true;
                }
            }
            else
            {
                ImGui::BeginDisabled();
                ImGui::Button("Add negative");
                ImGui::EndDisabled();
            }

            ImGui::Separator();
            const int axisNames = static_cast<int>(sizeof(kGamepadAxisNames) / sizeof(kGamepadAxisNames[0]));
            const int pressNames = static_cast<int>(sizeof(kGamepadPressNames) / sizeof(kGamepadPressNames[0]));
            drawGamepadList("Gamepad axes", action.gamepad, action.gamepadCount, kGamepadAxisNames, axisNames, "leftx", 5000, &m_inputSettingsDirty);
            ImGui::TextDisabled("A stick or trigger past its dead zone. Up is positive; \"-\" flips it.");
            drawGamepadList("Gamepad positive", action.gamepadPositive, action.gamepadPositiveCount, kGamepadPressNames, pressNames, "dpright", 6000, &m_inputSettingsDirty);
            drawGamepadList("Gamepad negative", action.gamepadNegative, action.gamepadNegativeCount, kGamepadPressNames, pressNames, "dpleft", 7000, &m_inputSettingsDirty);
        }
        else
        {
            ImGui::Separator();
            ImGui::TextUnformatted("Bindings");
            for (int i = 0; i < action.keyCount; ++i)
            {
                ImGui::PushID(3000 + i);
                drawKeyCombo("##key", action.keys[i], &m_inputSettingsDirty);
                ImGui::SameLine();
                if (ImGui::SmallButton("X"))
                {
                    for (int j = i + 1; j < action.keyCount; ++j)
                    {
                        action.keys[j - 1] = action.keys[j];
                    }
                    --action.keyCount;
                    m_inputSettingsDirty = true;
                    ImGui::PopID();
                    break;
                }
                ImGui::PopID();
            }
            for (int i = 0; i < action.mouseCount; ++i)
            {
                ImGui::PushID(4000 + i);
                const char* preview = action.mice[i].c_str();
                if (ImGui::BeginCombo("##mouse", preview))
                {
                    for (const char* mouseName : kMouseNames)
                    {
                        const bool selected = (action.mice[i] == mouseName);
                        if (ImGui::Selectable(mouseName, selected))
                        {
                            action.mice[i] = mouseName;
                            m_inputSettingsDirty = true;
                        }
                    }
                    ImGui::EndCombo();
                }
                ImGui::SameLine();
                ImGui::TextDisabled("mouse");
                ImGui::SameLine();
                if (ImGui::SmallButton("X"))
                {
                    for (int j = i + 1; j < action.mouseCount; ++j)
                    {
                        action.mice[j - 1] = action.mice[j];
                    }
                    --action.mouseCount;
                    m_inputSettingsDirty = true;
                    ImGui::PopID();
                    break;
                }
                ImGui::PopID();
            }

            if (action.keyCount < mh::InputMap::kMaxKeys)
            {
                if (ImGui::Button("Add key"))
                {
                    action.keys[action.keyCount++] = "Space";
                    m_inputSettingsDirty = true;
                }
            }
            else
            {
                ImGui::BeginDisabled();
                ImGui::Button("Add key");
                ImGui::EndDisabled();
            }
            ImGui::SameLine();
            if (action.mouseCount < mh::InputMap::kMaxMice)
            {
                if (ImGui::Button("Add mouse"))
                {
                    action.mice[action.mouseCount++] = "left";
                    m_inputSettingsDirty = true;
                }
            }
            else
            {
                ImGui::BeginDisabled();
                ImGui::Button("Add mouse");
                ImGui::EndDisabled();
            }

            ImGui::Separator();
            drawGamepadList(
                "Gamepad",
                action.gamepad,
                action.gamepadCount,
                kGamepadPressNames,
                static_cast<int>(sizeof(kGamepadPressNames) / sizeof(kGamepadPressNames[0])),
                "a",
                8000,
                &m_inputSettingsDirty);
            ImGui::TextDisabled("Buttons, triggers, or a stick pushed one way (leftx+ ... righty-).");

            ImGui::Separator();
            ImGui::TextUnformatted("Free-text key (SDL name)");
            ImGui::SetNextItemWidth(180.f);
            ImGui::InputText("##freekey", m_inputFreeKey, sizeof(m_inputFreeKey));
            ImGui::SameLine();
            const bool canAddFree = action.keyCount < mh::InputMap::kMaxKeys && m_inputFreeKey[0] != '\0';
            if (!canAddFree)
            {
                ImGui::BeginDisabled();
            }
            if (ImGui::Button("Add free-text") && canAddFree)
            {
                if (!scancodeNameOk(m_inputFreeKey))
                {
                    m_inputStatus = std::string("Invalid key name: ") + m_inputFreeKey;
                }
                else
                {
                    action.keys[action.keyCount++] = m_inputFreeKey;
                    m_inputFreeKey[0] = '\0';
                    m_inputSettingsDirty = true;
                }
            }
            if (!canAddFree)
            {
                ImGui::EndDisabled();
            }
        }
    }
    else
    {
        ImGui::TextDisabled("Select an action, or Add one.");
    }
    ImGui::EndChild();

    const bool atCap = static_cast<int>(m_inputEditActions.size()) >= mh::InputMap::kMaxActions;
    if (atCap)
    {
        ImGui::BeginDisabled();
    }
    if (ImGui::Button("Add") && !atCap)
    {
        mh::InputActionDesc desc;
        desc.name = "action" + std::to_string(m_inputEditActions.size() + 1);
        desc.keys[0] = "Space";
        desc.keyCount = 1;
        m_inputEditActions.push_back(desc);
        m_inputSelected = static_cast<int>(m_inputEditActions.size()) - 1;
        m_inputSettingsDirty = true;
    }
    if (atCap)
    {
        ImGui::EndDisabled();
    }
    ImGui::SameLine();
    const bool canRemove = m_inputSelected >= 0 && m_inputSelected < static_cast<int>(m_inputEditActions.size());
    if (!canRemove)
    {
        ImGui::BeginDisabled();
    }
    if (ImGui::Button("Remove") && canRemove)
    {
        m_inputEditActions.erase(m_inputEditActions.begin() + m_inputSelected);
        if (m_inputSelected >= static_cast<int>(m_inputEditActions.size()))
        {
            m_inputSelected = static_cast<int>(m_inputEditActions.size()) - 1;
        }
        m_inputSettingsDirty = true;
    }
    if (!canRemove)
    {
        ImGui::EndDisabled();
    }
    ImGui::SameLine();
    const bool canDup = canRemove && !atCap;
    if (!canDup)
    {
        ImGui::BeginDisabled();
    }
    if (ImGui::Button("Duplicate") && canDup)
    {
        mh::InputActionDesc copy = m_inputEditActions[static_cast<std::size_t>(m_inputSelected)];
        copy.name += "_copy";
        m_inputEditActions.insert(m_inputEditActions.begin() + m_inputSelected + 1, copy);
        m_inputSelected += 1;
        m_inputSettingsDirty = true;
    }
    if (!canDup)
    {
        ImGui::EndDisabled();
    }
    ImGui::SameLine();
    const bool canSave = !m_inputEditActions.empty();
    if (!canSave)
    {
        ImGui::BeginDisabled();
    }
    if (ImGui::Button(m_inputSettingsDirty ? "Save Input Map*" : "Save Input Map") && canSave)
    {
        saveInputSettingsEditModel();
    }
    if (!canSave)
    {
        ImGui::EndDisabled();
    }
}

namespace editor_detail
{

bool drawBehaviourFields(mh::Behaviour& behaviour, const mh::BehaviourDesc& desc, const std::filesystem::path& contentDir)
{
    if (!desc.fields || desc.fieldCount == 0)
    {
        ImGui::TextDisabled("This behaviour has no fields.");
        return false;
    }
    bool changed = false;
    for (std::size_t f = 0; f < desc.fieldCount; ++f)
    {
        const mh::FieldDesc& field = desc.fields[f];
        if (!field.name)
        {
            continue;
        }
        ImGui::PushID(static_cast<int>(f));
        switch (field.kind)
        {
        case mh::FieldKind::Float:
            if (field.getFloat && field.setFloat)
            {
                float value = field.getFloat(behaviour);
                const bool edited = field.hasRange
                    ? ImGui::DragFloat(field.name, &value, 0.05f, field.minValue, field.maxValue)
                    : ImGui::DragFloat(field.name, &value, 0.05f);
                if (edited)
                {
                    field.setFloat(behaviour, value);
                    changed = true;
                }
            }
            break;
        case mh::FieldKind::Bool:
            if (field.getBool && field.setBool)
            {
                bool value = field.getBool(behaviour);
                if (ImGui::Checkbox(field.name, &value))
                {
                    field.setBool(behaviour, value);
                    changed = true;
                }
            }
            break;
        case mh::FieldKind::Int:
            if (field.getInt && field.setInt)
            {
                int value = field.getInt(behaviour);
                if (ImGui::DragInt(field.name, &value))
                {
                    field.setInt(behaviour, value);
                    changed = true;
                }
            }
            break;
        case mh::FieldKind::Enum:
            if (field.getInt && field.setInt && field.enumNames && field.enumCount > 0)
            {
                int value = field.getInt(behaviour);
                if (ImGui::Combo(field.name, &value, field.enumNames, field.enumCount))
                {
                    field.setInt(behaviour, value);
                    changed = true;
                }
            }
            break;
        case mh::FieldKind::String:
            if (field.getString && field.setString)
            {
                std::string value = field.getString(behaviour);
                if (fieldNameEndsWith(field.name, "Albedo"))
                {
                    if (drawProjectImageField(field.name, value, contentDir))
                    {
                        field.setString(behaviour, value);
                        changed = true;
                    }
                    break;
                }
                char buf[256];
                const std::size_t n = value.size() < sizeof(buf) - 1 ? value.size() : sizeof(buf) - 1;
                value.copy(buf, n);
                buf[n] = '\0';
                if (ImGui::InputText(field.name, buf, sizeof(buf)))
                {
                    field.setString(behaviour, buf);
                    changed = true;
                }
            }
            break;
        case mh::FieldKind::Vec3:
            if (field.getVec3 && field.setVec3)
            {
                mh::vector3 value = field.getVec3(behaviour);
                float v[3] = {value.x, value.y, value.z};
                if (ImGui::DragFloat3(field.name, v, 0.01f))
                {
                    field.setVec3(behaviour, mh::vector3{v[0], v[1], v[2]});
                    changed = true;
                }
            }
            break;
        }
        ImGui::PopID();
    }
    return changed;
}

} // namespace

void Editor::drawSceneVisualStyleSection()
{
    ImGui::TextUnformatted("Visual style");
    const mh::VisualStyleId current = scene().visualStyle();
    if (ImGui::BeginCombo("Style##SceneStyle", mh::visualStyleDisplayName(current)))
    {
        for (int i = 0; i < mh::kVisualStyleCount; ++i)
        {
            const auto id = static_cast<mh::VisualStyleId>(i);
            if (ImGui::Selectable(mh::visualStyleDisplayName(id), id == current) && id != current)
            {
                // The scene hands its style to the renderer every frame; this shows it now.
                scene().setVisualStyle(id);
                renderer().setVisualStyle(id);
                setStatus(
                    std::string("Visual style: ") + mh::visualStyleDisplayName(id) + " (save the scene for the Game)",
                    4.0);
            }
            if (id == current)
            {
                ImGui::SetItemDefaultFocus();
            }
        }
        ImGui::EndCombo();
    }
    if (ImGui::IsItemHovered())
    {
        ImGui::SetTooltip(
            "How this scene is drawn: its lighting and what its surfaces keep of their\n"
            "materials. Each scene has its own, saved in its file, and the Game draws the\n"
            "scene with it. Materials are the project's and keep their shader.");
    }

    if (scene().visualStyle() == mh::VisualStyleId::SoftToon)
    {
        mh::SoftToonSettings& toon = scene().lighting().softToon;
        bool toonChanged = false;
        float shade[3] = {toon.shade.x, toon.shade.y, toon.shade.z};
        if (ImGui::ColorEdit3("Shade##SoftToon", shade, ImGuiColorEditFlags_Float))
        {
            toon.shade = mh::vector3{shade[0], shade[1], shade[2]};
            toonChanged = true;
        }
        if (ImGui::IsItemHovered())
        {
            ImGui::SetTooltip(
                "What a surface out of a directional light is multiplied by: the colour of\n"
                "shade. A white surface in shade is this colour, and nothing goes to black.");
        }
        toonChanged |= ImGui::SliderFloat("Threshold##SoftToon", &toon.threshold, 0.f, 1.f, "%.2f");
        if (ImGui::IsItemHovered())
        {
            ImGui::SetTooltip(
                "Where the two tones meet on a material whose Cel is 1. 0.5 is where the\n"
                "light grazes the surface. Lower lights more of it.");
        }
        toonChanged |= ImGui::SliderFloat("Edge##SoftToon", &toon.edge, 0.001f, 0.5f, "%.3f");
        if (ImGui::IsItemHovered())
        {
            ImGui::SetTooltip("How wide the edge between the two tones is on a material whose Cel is 1.");
        }
        toonChanged |= ImGui::SliderFloat("Rim##SoftToon", &toon.rim, 0.f, 2.f, "%.2f");
        if (ImGui::IsItemHovered())
        {
            ImGui::SetTooltip("Light where a Cel 1 surface turns away from the camera.");
        }
        toonChanged |= ImGui::SliderFloat("Line (px)##SoftToon", &toon.line, 0.f, 8.f, "%.1f");
        if (ImGui::IsItemHovered())
        {
            ImGui::SetTooltip(
                "The ink line around a drawn surface, in pixels of a picture 1080 lines high.\n"
                "A material's line is this times its Cel. 0 turns every line off.");
        }
        float ink[3] = {toon.ink.x, toon.ink.y, toon.ink.z};
        if (ImGui::ColorEdit3("Ink##SoftToon", ink, ImGuiColorEditFlags_Float))
        {
            toon.ink = mh::vector3{ink[0], ink[1], ink[2]};
            toonChanged = true;
        }
        if (ImGui::IsItemHovered())
        {
            ImGui::SetTooltip(
                "What the albedo under the line is multiplied by: the line takes the colour\n"
                "of what it outlines, darkened.");
        }
        ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));
        ImGui::TextWrapped(
            "Each material has a Cel, 0 to 1: 0 is lit like any matte surface (ground, walls), "
            "1 has the two flat tones of a drawn character and its ink line.");
        ImGui::PopStyleColor();
        if (toonChanged)
        {
            toon = mh::sanitizeSoftToon(toon);
            renderer().setSoftToon(toon);
        }
    }

    if (scene().visualStyle() == mh::VisualStyleId::WatercolorComic)
    {
        mh::WatercolorSettings& watercolor = scene().lighting().watercolor;
        bool watercolorChanged = false;
        watercolorChanged |= ImGui::SliderFloat("Vignette##Watercolor", &watercolor.vignette, 0.f, 2.f, "%.2f");
        if (ImGui::IsItemHovered())
        {
            ImGui::SetTooltip(
                "How much of the sheet is left unpainted around the picture. 1 is a border\n"
                "of about 7 % of the height of the screen. 0 paints up to the edge.");
        }
        watercolorChanged |=
            ImGui::SliderFloat("Hatch interval (s)##Watercolor", &watercolor.hatchInterval, 0.f, 2.f, "%.2f");
        if (ImGui::IsItemHovered())
        {
            ImGui::SetTooltip(
                "The pencil strokes in the shade are drawn again every this many seconds.\n"
                "0 keeps the same strokes, and every border where it is.");
        }
        watercolorChanged |= ImGui::SliderFloat("Boil##Watercolor", &watercolor.boil, 0.f, 4.f, "%.2f");
        if (ImGui::IsItemHovered())
        {
            ImGui::SetTooltip(
                "How far each new drawing lands from the last one. 1 is about half a pixel\n"
                "either way. 0 keeps every border where it is.");
        }
        {
            // What is done to the colour of every surface before the light.
            const char* surfaces[] = {"None", "Watercolor filter"};
            int surface = static_cast<int>(watercolor.surface);
            if (ImGui::Combo("Surface##Watercolor", &surface, surfaces, 2))
            {
                watercolor.surface = static_cast<mh::WatercolorSurface>(surface);
                watercolorChanged = true;
            }
            if (ImGui::IsItemHovered())
            {
                ImGui::SetTooltip(
                    "None: textures as painted. Watercolor filter: for textures with detail; it does nothing to flat colours.");
            }
        }
        watercolorChanged |=
            ImGui::SliderFloat("Paper interval (s)##Watercolor", &watercolor.paperInterval, 0.f, 10.f, "%.1f");
        if (ImGui::IsItemHovered())
        {
            ImGui::SetTooltip(
                "The picture is taken to a new sheet of paper every this many seconds: another\n"
                "grain and another brush along the border. 0 keeps the same sheet.");
        }
        watercolorChanged |= ImGui::DragFloat(
            "Fade distance (m)##Watercolor", &watercolor.fadeDistance, 1.f, 0.f, 100000.f, "%.0f");
        if (ImGui::IsItemHovered())
        {
            ImGui::SetTooltip(
                "A far surface fades into the sheet: at this distance about half of it is\n"
                "gone. 0 fades nothing.");
        }
        float washShade[3] = {watercolor.shade.x, watercolor.shade.y, watercolor.shade.z};
        if (ImGui::ColorEdit3("Shade##Watercolor", washShade, ImGuiColorEditFlags_Float))
        {
            watercolor.shade = mh::vector3{washShade[0], washShade[1], washShade[2]};
            watercolorChanged = true;
        }
        if (ImGui::IsItemHovered())
        {
            ImGui::SetTooltip(
                "What a surface out of the light is washed with: the colour of shade. A\n"
                "white surface in shade is this colour, and nothing goes to black.");
        }
        watercolorChanged |= ImGui::SliderFloat("Hatch##Watercolor", &watercolor.hatch, 0.f, 2.f, "%.2f");
        if (ImGui::IsItemHovered())
        {
            ImGui::SetTooltip("The weight of the pencil strokes in the shade. 0 draws none.");
        }
        watercolorChanged |= ImGui::SliderFloat("Line##Watercolor", &watercolor.line, 0.f, 4.f, "%.2f");
        if (ImGui::IsItemHovered())
        {
            ImGui::SetTooltip(
                "The width of the ink line, as a multiple of the usual one. 0 draws no line.\n"
                "A material's roughness is its own line: 0 none, 0.4 and up a full one.");
        }
        float washInk[3] = {watercolor.ink.x, watercolor.ink.y, watercolor.ink.z};
        if (ImGui::ColorEdit3("Ink##Watercolor", washInk, ImGuiColorEditFlags_Float))
        {
            watercolor.ink = mh::vector3{washInk[0], washInk[1], washInk[2]};
            watercolorChanged = true;
        }
        if (ImGui::IsItemHovered())
        {
            ImGui::SetTooltip("The colour of the ink. The line keeps some of the colour under it.");
        }
        if (watercolorChanged)
        {
            watercolor = mh::sanitizeWatercolor(watercolor);
            renderer().setWatercolor(watercolor);
        }
    }

    if (scene().visualStyle() == mh::VisualStyleId::PencilComic)
    {
        mh::PencilSettings& pencil = scene().lighting().pencil;
        bool pencilChanged = false;
        pencilChanged |= ImGui::SliderInt("Tones##Pencil", &pencil.tones, 2, 5);
        if (ImGui::IsItemHovered())
        {
            ImGui::SetTooltip(
                "How many flat tones a surface has from the shade to the full light.\n"
                "The border between two tones is a brushed one and stays on the surface.");
        }
        float pencilShade[3] = {pencil.shade.x, pencil.shade.y, pencil.shade.z};
        if (ImGui::ColorEdit3("Shade##Pencil", pencilShade, ImGuiColorEditFlags_Float))
        {
            pencil.shade = mh::vector3{pencilShade[0], pencilShade[1], pencilShade[2]};
            pencilChanged = true;
        }
        if (ImGui::IsItemHovered())
        {
            ImGui::SetTooltip("What a surface out of the light keeps of that light: its albedo washed with this colour.");
        }
        pencilChanged |= ImGui::SliderFloat("Line##Pencil", &pencil.line, 0.f, 4.f, "%.2f");
        if (ImGui::IsItemHovered())
        {
            ImGui::SetTooltip(
                "The width of the pencil line: 1 is about a pixel of a picture 1080 lines high. 0 draws no line.\n"
                "A material's Outline at 0 leaves that material without one.");
        }
        float pencilInk[3] = {pencil.ink.x, pencil.ink.y, pencil.ink.z};
        if (ImGui::ColorEdit3("Pencil##Pencil", pencilInk, ImGuiColorEditFlags_Float))
        {
            pencil.ink = mh::vector3{pencilInk[0], pencilInk[1], pencilInk[2]};
            pencilChanged = true;
        }
        if (ImGui::IsItemHovered())
        {
            ImGui::SetTooltip("The colour of the pencil. The line keeps a little of the colour under it.");
        }
        pencilChanged |= ImGui::SliderFloat("Boil##Pencil", &pencil.boil, 0.f, 4.f, "%.2f");
        if (ImGui::IsItemHovered())
        {
            ImGui::SetTooltip(
                "How far each new drawing lands from the last one, as a picture redrawn by hand.\n"
                "1 is about half a pixel either way. 0 keeps every border where it is.");
        }
        pencilChanged |=
            ImGui::SliderFloat("Redraw interval (s)##Pencil", &pencil.redrawInterval, 0.f, 2.f, "%.2f");
        if (ImGui::IsItemHovered())
        {
            ImGui::SetTooltip("The drawing is done again every this many seconds. 0 keeps the same one.");
        }
        pencilChanged |=
            ImGui::DragFloat("Fade distance (m)##Pencil", &pencil.fadeDistance, 1.f, 0.f, 100000.f, "%.0f");
        if (ImGui::IsItemHovered())
        {
            ImGui::SetTooltip(
                "A far surface goes pale, as the air does it: the distance at which about half of\n"
                "its colour is gone. 0 fades nothing.");
        }
        pencilChanged |= ImGui::SliderFloat("Clouds##Pencil", &pencil.clouds, 0.f, 1.f, "%.2f");
        if (ImGui::IsItemHovered())
        {
            ImGui::SetTooltip(
                "How much of the sky the painted clouds cover. 0 paints none.\n"
                "They are drawn over the scene's sky or the camera's background, and not over one close to black.");
        }
        {
            // What is done to the colour of every surface before the light.
            const char* surfaces[] = {"None", "Watercolor filter"};
            int surface = static_cast<int>(pencil.surface);
            if (ImGui::Combo("Surface##Pencil", &surface, surfaces, 2))
            {
                pencil.surface = static_cast<mh::WatercolorSurface>(surface);
                pencilChanged = true;
            }
            if (ImGui::IsItemHovered())
            {
                ImGui::SetTooltip(
                    "None: textures as painted. Watercolor filter: for textures with detail; it does nothing to flat colours.");
            }
        }
        if (pencilChanged)
        {
            pencil = mh::sanitizePencil(pencil);
            renderer().setPencil(pencil);
        }
    }

    if (mh::visualStyleIsComic(scene().visualStyle()))
    {
        mh::ComicSettings& comic = scene().lighting().comic;
        bool comicChanged = false;
        comicChanged |= ImGui::SliderFloat("Threshold##Comic", &comic.threshold, 0.f, 1.f, "%.2f");
        if (ImGui::IsItemHovered())
        {
            ImGui::SetTooltip(
                "Where the light tone meets the shade: 0 is a surface facing away from the light,\n"
                "1 one facing it. Higher puts more of each surface in the shade.");
        }
        float comicShade[3] = {comic.shade.x, comic.shade.y, comic.shade.z};
        if (ImGui::ColorEdit3("Shade##Comic", comicShade, ImGuiColorEditFlags_Float))
        {
            comic.shade = mh::vector3{comicShade[0], comicShade[1], comicShade[2]};
            comicChanged = true;
        }
        if (ImGui::IsItemHovered())
        {
            ImGui::SetTooltip("What a surface out of the light keeps of that light: its albedo times this colour.");
        }
        float comicInk[3] = {comic.ink.x, comic.ink.y, comic.ink.z};
        if (ImGui::ColorEdit3("Ink##Comic", comicInk, ImGuiColorEditFlags_Float))
        {
            comic.ink = mh::vector3{comicInk[0], comicInk[1], comicInk[2]};
            comicChanged = true;
        }
        if (ImGui::IsItemHovered())
        {
            ImGui::SetTooltip("The colour of the ink line.");
        }
        comicChanged |= ImGui::SliderFloat("Line##Comic", &comic.line, 0.f, 4.f, "%.2f");
        if (ImGui::IsItemHovered())
        {
            ImGui::SetTooltip(
                "The width of the ink line, as a multiple of the usual one (one to two pixels,\n"
                "by the material's roughness). 0 draws no line.");
        }
        comicChanged |= ImGui::SliderFloat("Detail##Comic", &comic.detail, 0.1f, 4.f, "%.2f");
        if (ImGui::IsItemHovered())
        {
            ImGui::SetTooltip(
                "How readily a crease or a step in depth gets a line. 1 is the usual;\n"
                "higher draws more lines, lower keeps only the silhouettes.");
        }
        comicChanged |= ImGui::SliderFloat("Highlight##Comic", &comic.highlight, 0.f, 4.f, "%.2f");
        if (ImGui::IsItemHovered())
        {
            ImGui::SetTooltip("How bright the hard highlight is, times the material's specular. 0 draws none.");
        }
        comicChanged |= ImGui::SliderFloat("Highlight size##Comic", &comic.highlightSize, 0.1f, 8.f, "%.2f");
        if (ImGui::IsItemHovered())
        {
            ImGui::SetTooltip("How large the hard highlight is, as a multiple of the usual one.");
        }
        comicChanged |= ImGui::DragFloat("Ink fades from##Comic", &comic.inkFadeStart, 0.5f, 0.f, 100000.f, "%.1f m");
        if (ImGui::IsItemHovered())
        {
            ImGui::SetTooltip(
                "From how many metres the ink line starts to fade. 0: it never fades.\n"
                "A line of fixed width on a far crowd turns it black; this lets the far ones go without.");
        }
        if (comic.inkFadeStart > 0.f)
        {
            comicChanged |= ImGui::DragFloat("Ink gone at##Comic", &comic.inkFadeEnd, 0.5f, 0.f, 100000.f, "%.1f m");
            if (ImGui::IsItemHovered())
            {
                ImGui::SetTooltip("From how many metres the line is gone. Held at or past where the fade starts.");
            }
        }
        comicChanged |= ImGui::SliderFloat("Halftone##Comic", &comic.halftone, 0.f, 1.f, "%.2f");
        if (ImGui::IsItemHovered())
        {
            ImGui::SetTooltip(
                "Dots in the shade, as a print's: 0 is the flat shade colour, 1 dots of the lit tone on it,\n"
                "large where the shade meets the light and gone where no light arrives.");
        }
        if (comic.halftone > 0.f)
        {
            comicChanged |= ImGui::SliderFloat("Dot size##Comic", &comic.halftoneSize, 2.f, 64.f, "%.1f px");
            if (ImGui::IsItemHovered())
            {
                ImGui::SetTooltip("The side of a dot's cell, in pixels (of a picture 1080 high with Line follows the screen).");
            }
        }
        comicChanged |= ImGui::Checkbox("Line follows the screen##Comic", &comic.lineRelative);
        if (ImGui::IsItemHovered())
        {
            ImGui::SetTooltip(
                "Off: the line's width is in pixels, a thinner part of the picture at 4K than at 1080p.\n"
                "On: it is that many pixels of a picture 1080 high, as wide a part of the screen at every size.");
        }
        if (ImGui::Button("Reset##Comic"))
        {
            comic = mh::ComicSettings{};
            comicChanged = true;
        }
        if (comicChanged)
        {
            comic = mh::sanitizeComic(comic);
            renderer().setComic(comic);
        }
    }

    if (scene().visualStyle() == mh::VisualStyleId::Toon)
    {
        mh::ToonSettings& toon = scene().lighting().toon;
        bool toonChanged = false;
        toonChanged |= ImGui::SliderFloat("Lit threshold##Toon", &toon.litThreshold, 0.f, 1.f, "%.2f");
        if (ImGui::IsItemHovered())
        {
            ImGui::SetTooltip(
                "How much light a surface must take to be in the full band: 0 is none,\n"
                "1 a surface that faces a light with nothing in the way.");
        }
        toonChanged |= ImGui::SliderFloat("Mid threshold##Toon", &toon.midThreshold, 0.f, 1.f, "%.2f");
        if (ImGui::IsItemHovered())
        {
            ImGui::SetTooltip("The same for the middle band, below the full one. Under it a surface is in the shade.");
        }
        toonChanged |= ImGui::SliderFloat("Mid tone##Toon", &toon.midTone, 0.f, 1.f, "%.2f");
        if (ImGui::IsItemHovered())
        {
            ImGui::SetTooltip("What the middle band keeps of the full one. The same as the full one: two tones, lit and shade.");
        }
        toonChanged |= ImGui::SliderFloat("Brightness##Toon", &toon.brightness, 0.f, 4.f, "%.2f");
        if (ImGui::IsItemHovered())
        {
            ImGui::SetTooltip("How bright the lit bands are, over all.");
        }
        float toonShade[3] = {toon.shade.x, toon.shade.y, toon.shade.z};
        if (ImGui::ColorEdit3("Shade##Toon", toonShade, ImGuiColorEditFlags_Float))
        {
            toon.shade = mh::vector3{toonShade[0], toonShade[1], toonShade[2]};
            toonChanged = true;
        }
        if (ImGui::IsItemHovered())
        {
            ImGui::SetTooltip(
                "What a surface in the shade keeps of each light: its albedo times this colour.\n"
                "Black: the shade is as dark as the ambient light leaves it.");
        }
        toonChanged |= ImGui::SliderFloat("Highlight##Toon", &toon.highlight, 0.f, 4.f, "%.2f");
        if (ImGui::IsItemHovered())
        {
            ImGui::SetTooltip("How bright the hard highlight is, times the material's specular. 0 draws none.");
        }
        toonChanged |= ImGui::SliderFloat("Rim##Toon", &toon.rim, 0.f, 4.f, "%.2f");
        if (ImGui::IsItemHovered())
        {
            ImGui::SetTooltip("How bright the rim along the silhouette is, times the material's own. 0 draws none.");
        }
        toonChanged |= ImGui::SliderFloat("Highlight size##Toon", &toon.highlightSize, 0.1f, 8.f, "%.2f");
        if (ImGui::IsItemHovered())
        {
            ImGui::SetTooltip("How large the hard highlight is, as a multiple of the usual one.");
        }
        toonChanged |= ImGui::SliderFloat("Rim width##Toon", &toon.rimWidth, 0.1f, 8.f, "%.2f");
        if (ImGui::IsItemHovered())
        {
            ImGui::SetTooltip("How far the rim reaches in from the silhouette, as a multiple of the usual one.");
        }
        if (ImGui::Button("Reset##Toon"))
        {
            toon = mh::ToonSettings{};
            toonChanged = true;
        }
        if (toonChanged)
        {
            toon = mh::sanitizeToon(toon);
            renderer().setToon(toon);
        }
    }

    const mh::VisualStyleId style = scene().visualStyle();
    if (style == mh::VisualStyleId::Disney)
    {
        // A scene that names none draws with the project's value (an older project.json key).
        const int projectBounces = mh::clampIndirectBounces(m_library.graphics().indirectBounces);
        int bounces = scene().indirectBounces() >= 0 ? scene().indirectBounces() : projectBounces;
        if (ImGui::SliderInt("Indirect bounces##Disney", &bounces, mh::kIndirectBounceMin, mh::kIndirectBounceMax))
        {
            // The scene hands its value to the renderer every frame.
            scene().setIndirectBounces(bounces);
        }
        if (ImGui::IsItemHovered())
        {
            ImGui::SetTooltip(
                "Indirect light gathers in one frame. 0 adds none; 1 gathers the direct light once;\n"
                "each extra pass bounces the last one again. Saved in this scene; the Game uses\n"
                "each scene's own.");
        }
        if (scene().indirectBounces() < 0)
        {
            ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));
            ImGui::TextWrapped(
                "The scene names none, so it takes the project's %d (graphics.indirectBounces in "
                "project.json). Moving the slider keeps the value in the scene.",
                projectBounces);
            ImGui::PopStyleColor();
        }
    }
    else if (style != mh::VisualStyleId::SoftToon && !mh::visualStyleIsPainted(style))
    {
        ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));
        ImGui::TextWrapped("No options of its own: the lights and the materials set its look.");
        ImGui::PopStyleColor();
    }
}

void Editor::drawSceneSettingsModal()
{
    if (m_openSceneSettings)
    {
        ImGui::OpenPopup("Scene Settings");
        m_openSceneSettings = false;
    }

    ImGui::SetNextWindowSize(ImVec2(460.f, 560.f), ImGuiCond_FirstUseEver);
    if (!ImGui::BeginPopupModal("Scene Settings", nullptr, ImGuiWindowFlags_NoDocking))
    {
        return;
    }

    ImGui::TextWrapped(
        "The scene's visual style, simulation, lighting, and the level script. Physics wires and helper "
        "icons stay under View. Save the scene to persist these values.");
    ImGui::Separator();
    drawSceneVisualStyleSection();

    ImGui::Separator();
    bool physics = scene().physicsEnabled();
    if (ImGui::Checkbox("Physics simulation", &physics))
    {
        scene().setPhysicsEnabled(physics);
    }
    ImGui::TextDisabled("Saved for the game. The editor does not simulate physics.");

    ImGui::Separator();
    ImGui::TextUnformatted("Virtual geometry");
    int virtualMemory = static_cast<int>(scene().virtualGeometryMemory());
    // Typed and entered, or stepped: every other size lets go of every page.
    if (ImGui::InputInt("Page memory (MB)##Virtual", &virtualMemory, 8, 32, ImGuiInputTextFlags_EnterReturnsTrue))
    {
        scene().setVirtualGeometryMemory(static_cast<std::size_t>(std::max(virtualMemory, 1)));
    }
    if (ImGui::IsItemHovered())
    {
        ImGui::SetTooltip(
            "How much GPU memory the pages of this scene's virtual meshes may take, from 8 to\n"
            "160 MB. A view that needs more is drawn coarser where it does not fit. Another size\n"
            "lets go of every page; they come back as they are asked for. Saved in this scene.");
    }
    {
        bool meshOcclusion = scene().virtualGeometryMeshOcclusion();
        if (ImGui::Checkbox("Meshes hide clusters##Virtual", &meshOcclusion))
        {
            scene().setVirtualGeometryMeshOcclusion(meshOcclusion);
        }
        if (ImGui::IsItemHovered())
        {
            ImGui::SetTooltip(
                "The scene's other meshes hide the clusters of its virtual meshes: one behind a wall\n"
                "that is a mesh is not drawn. The frame then draws its meshes first and copies their\n"
                "depths, which costs a little every frame and saves what is hidden. Off: only virtual\n"
                "geometry hides clusters. Saved in this scene.");
        }
    }
    {
        const mh::VirtualGeometryStats virtualStats = scene().virtualGeometryStats();
        if (virtualStats.pages > 0)
        {
            ImGui::TextDisabled(
                "%u of %u pages on the GPU: %.1f of %.0f MB.",
                virtualStats.pagesHere,
                virtualStats.pages,
                static_cast<double>(virtualStats.pageBytes) / (1024.0 * 1024.0),
                static_cast<double>(virtualStats.memoryBytes) / (1024.0 * 1024.0));
        }
        else
        {
            ImGui::TextDisabled("No virtual geometry was drawn in this scene yet.");
        }
    }

    ImGui::Separator();
    ImGui::TextUnformatted("Rubble");
    {
        bool rubbleSolid = scene().rubbleSolid();
        if (ImGui::Checkbox("Heap is solid ground##Rubble", &rubbleSolid))
        {
            scene().setRubbleSolid(rubbleSolid);
        }
        if (ImGui::IsItemHovered())
        {
            ImGui::SetTooltip(
                "The heap the rubble of this scene's destructibles comes to rest in is ground for the\n"
                "game's physics: a character walks up it, a ray stops at it, a box rests on it. Only\n"
                "where rubble lies 10 cm deep or more; nothing is added anywhere else. Off: rubble is\n"
                "for the eye only. Saved in this scene.");
        }
        bool rubbleFloors = scene().rubbleFloors();
        if (ImGui::Checkbox("Rests on what still stands##Rubble", &rubbleFloors))
        {
            scene().setRubbleFloors(rubbleFloors);
        }
        if (ImGui::IsItemHovered())
        {
            ImGui::SetTooltip(
                "The rubble of this scene's destructibles comes to rest on the blocks that still stand:\n"
                "on the slab of a storey, and falls again when the slab goes. It heaps on the ground\n"
                "only. Off: rubble falls through what stands, to the ground. Saved in this scene.");
        }
        if (scene().rubbleSolid())
        {
            std::uint32_t rubbleLayer = scene().rubbleLayer();
            drawLayerCombo("Heap layer##Rubble", rubbleLayer, true);
            if (rubbleLayer != scene().rubbleLayer())
            {
                scene().setRubbleLayer(rubbleLayer);
            }
            if (ImGui::IsItemHovered())
            {
                ImGui::SetTooltip("The collision layer the heap's ground is on.");
            }
        }
    }

    ImGui::Separator();
    ImGui::TextUnformatted("Ambient");
    float ambient[3] = {
        scene().lighting().ambient.x,
        scene().lighting().ambient.y,
        scene().lighting().ambient.z};
    if (ImGui::ColorEdit3("##SceneAmbient", ambient))
    {
        scene().lighting().ambient = mh::vector3{ambient[0], ambient[1], ambient[2]};
        renderer().setAmbient(scene().lighting().ambient);
    }
    if (scene().lighting().sky.enabled)
    {
        // With the sky on this colour is only the light under cover: the sky's Scene light
        // lights everything open to it, so taking this to black leaves the scene lit.
        ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));
        ImGui::TextWrapped(
            "The scene sky is on: it lights whatever is open to it (Scene light, under Sky), and "
            "this colour lights only what is covered.");
        ImGui::PopStyleColor();
    }

    ImGui::Separator();
    ImGui::TextUnformatted("Sky");
    mh::SkySettings& sky = scene().lighting().sky;
    mh::SkyImageSettings& skyPicture = scene().lighting().skyImage;
    bool skyChanged = ImGui::Checkbox("Scene sky", &sky.enabled);
    ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));
    ImGui::TextWrapped(
        "Three colours or a picture. Replaces the camera background, the ambient colour above "
        "(Scene light sets how much it lights), and the reflections. The sun is the first "
        "directional light.");
    ImGui::PopStyleColor();
    if (sky.enabled)
    {
        const auto skyColor = [&skyChanged](const char* label, mh::vector3& value) {
            float rgb[3] = {value.x, value.y, value.z};
            if (ImGui::ColorEdit3(label, rgb, ImGuiColorEditFlags_Float | ImGuiColorEditFlags_HDR))
            {
                value = mh::vector3{rgb[0], rgb[1], rgb[2]};
                skyChanged = true;
            }
        };
        // A picture has colours of its own: the three are kept for when it goes.
        ImGui::BeginDisabled(skyPicture.named());
        skyColor("Zenith##Sky", sky.zenith);
        skyColor("Horizon##Sky", sky.horizon);
        skyColor("Ground##Sky", sky.ground);
        ImGui::EndDisabled();
        skyChanged |= ImGui::SliderFloat("Intensity##Sky", &sky.intensity, 0.f, 4.f, "%.2f");
        skyChanged |= ImGui::SliderFloat("Scene light##Sky", &sky.ambientIntensity, 0.f, 4.f, "%.2f");
        if (ImGui::IsItemHovered())
        {
            ImGui::SetTooltip(
                "How much of the sky lights the scene: ambient and reflections. With the sky on\n"
                "this, not the Ambient colour, lights what is open to the sky; 0 leaves only the\n"
                "lights. It does not change the sky the camera sees.");
        }
        skyChanged |= ImGui::SliderFloat("Sun size (deg)##Sky", &sky.sunSize, 0.f, 10.f, "%.1f");
        skyChanged |= ImGui::Checkbox("Blocked from above##Sky", &sky.occlusion);
        if (ImGui::IsItemHovered())
        {
            ImGui::SetTooltip(
                "A surface with something over it does not see the sky: under a roof the\n"
                "ambient colour above is used and the sky reflection goes. It costs one shadow\n"
                "slot and one shadow map of the scene from above. OpenGL and Vulkan.");
        }

        // The picture: the scene builds its cube the first frame it is named (SkyImage.h).
        const std::vector<std::string> pictures =
            listSkyPictures(scene().sourcePath().parent_path() / kSkyFolder);
        const auto pictureCombo = [&pictures](const char* label, std::string& value) {
            bool changed = false;
            if (ImGui::BeginCombo(label, value.empty() ? "(none)" : value.c_str()))
            {
                if (ImGui::Selectable("(none)", value.empty()))
                {
                    value.clear();
                    changed = true;
                }
                for (const std::string& file : pictures)
                {
                    if (ImGui::Selectable(file.c_str(), file == value))
                    {
                        value = file;
                        changed = true;
                    }
                }
                ImGui::EndCombo();
            }
            return changed;
        };
        pictureCombo("Panorama##Sky", skyPicture.panorama);
        if (ImGui::IsItemHovered())
        {
            ImGui::SetTooltip(
                "One equirectangular picture, twice as wide as high, from the project's\n"
                "skies folder. The top row is straight up and the centre column looks\n"
                "toward -X. It wins over the six faces.");
        }
        if (ImGui::TreeNode("Six faces##Sky"))
        {
            const auto sets = skyFaceSets(pictures);
            if (ImGui::BeginCombo("Set##SkyFaces", "(fill the six from a set)"))
            {
                for (const auto& set : sets)
                {
                    if (ImGui::Selectable(set.first.empty() ? "(unnamed)" : set.first.c_str()))
                    {
                        for (int face = 0; face < mh::kSkyFaceCount; ++face)
                        {
                            skyPicture.faces[face] = set.second[static_cast<std::size_t>(face)];
                        }
                    }
                }
                if (sets.empty())
                {
                    ImGui::TextDisabled("No set: name files <start>_Right ... <start>_Back");
                }
                ImGui::EndCombo();
            }
            if (ImGui::IsItemHovered())
            {
                ImGui::SetTooltip(
                    "Six pictures in the skies folder that share a start and end in _Right,\n"
                    "_Left, _Up, _Down, _Front and _Back: one for each face.");
            }
            static const char* const kFaceLabels[mh::kSkyFaceCount] = {
                "Right (+X)##SkyFace", "Left (-X)##SkyFace", "Up (+Y)##SkyFace",
                "Down (-Y)##SkyFace", "Front (+Z)##SkyFace", "Back (-Z)##SkyFace"};
            for (int face = 0; face < mh::kSkyFaceCount; ++face)
            {
                pictureCombo(kFaceLabels[face], skyPicture.faces[face]);
            }
            ImGui::TextDisabled(
                "Square pictures of one size, each seen from inside, upright.\n"
                "Used when no panorama is named.");
            ImGui::TreePop();
        }
        ImGui::SliderFloat("Rotation (deg)##Sky", &skyPicture.rotation, -180.f, 180.f, "%.0f");
        if (ImGui::IsItemHovered())
        {
            ImGui::SetTooltip("Turns the picture about the vertical: at 90 the right face shows toward -Z.");
        }
        if (skyPicture.named())
        {
            if (ImGui::Button("Reload##SkyPicture"))
            {
                // The files may have been painted over since they were read.
                scene().reloadSkyImage(renderer());
            }
            ImGui::SameLine();
            if (scene().skyImageSize() > 0)
            {
                ImGui::TextDisabled("Cube faces of %d texels", scene().skyImageSize());
            }
            else
            {
                ImGui::TextDisabled("Not loaded: see the log");
            }
        }
    }
    if (skyChanged)
    {
        renderer().setSky(sky);
    }

    ImGui::Separator();
    ImGui::TextUnformatted("Fog");
    {
        // The scene hands it to the renderer every frame (Fog.h).
        mh::FogSettings& fog = scene().lighting().fog;
        bool fogChanged = ImGui::Checkbox("Scene fog", &fog.enabled);
        ImGui::TextDisabled(
            "Far things fade into a colour: surfaces, transparents, particles, water.\n"
            "Height fog reaches the background too; the other three modes leave it clear.");
        if (fog.enabled)
        {
            static const char* const kModes[] = {"Height", "Linear", "Exponential", "Exponential squared"};
            static const mh::FogMode kModeValues[] = {mh::FogMode::Height, mh::FogMode::Linear,
                                                      mh::FogMode::Exponential, mh::FogMode::ExponentialSquared};
            int current = 0;
            for (int i = 0; i < 4; ++i)
            {
                current = kModeValues[i] == fog.mode ? i : current;
            }
            if (ImGui::Combo("Mode##Fog", &current, kModes, 4))
            {
                fog.mode = kModeValues[current];
                fogChanged = true;
            }
            if (ImGui::IsItemHovered())
            {
                ImGui::SetTooltip(
                    "Height: thick below Height, thinning above it, from Start on, over the\n"
                    "horizon too. Linear, Exponential and Exponential squared measure the\n"
                    "depth along the view and leave the background clear.");
            }
            float color[3] = {fog.color.x, fog.color.y, fog.color.z};
            if (ImGui::ColorEdit3("Colour##Fog", color, ImGuiColorEditFlags_Float | ImGuiColorEditFlags_HDR))
            {
                fog.color = mh::vector3{color[0], color[1], color[2]};
                fogChanged = true;
            }
            fogChanged |= ImGui::Checkbox("Colour of the sky##Fog", &fog.skyColor);
            if (ImGui::IsItemHovered())
            {
                ImGui::SetTooltip(
                    "With the scene sky on, the fog takes the sky's colour along each direction\n"
                    "(the picture blurred, or the three colours) times Colour, so the horizon\n"
                    "melts into the sky. Off, or with no sky, Colour alone.");
            }
            if (fog.mode == mh::FogMode::Linear)
            {
                fogChanged |= ImGui::DragFloat("Start (m)##Fog", &fog.start, 0.5f, 0.f, 100000.f, "%.1f");
                fogChanged |= ImGui::DragFloat("End (m)##Fog", &fog.end, 0.5f, 0.f, 100000.f, "%.1f");
            }
            else
            {
                fogChanged |= ImGui::DragFloat("Density##Fog", &fog.density, 0.0005f, 0.f, 10.f, "%.4f");
                if (ImGui::IsItemHovered())
                {
                    ImGui::SetTooltip("Per metre. 0.02 hides about two thirds of what is 50 m away.");
                }
            }
            if (fog.mode == mh::FogMode::Height)
            {
                fogChanged |= ImGui::DragFloat("Start (m)##FogHeight", &fog.start, 0.5f, 0.f, 100000.f, "%.1f");
                if (ImGui::IsItemHovered())
                {
                    ImGui::SetTooltip("No fog nearer than this.");
                }
                fogChanged |= ImGui::DragFloat("Height (m)##Fog", &fog.height, 0.1f, -100000.f, 100000.f, "%.1f");
                if (ImGui::IsItemHovered())
                {
                    ImGui::SetTooltip("The world height where the fog has its Density.");
                }
                fogChanged |= ImGui::DragFloat("Falloff##Fog", &fog.heightFalloff, 0.005f, 0.f, 10.f, "%.3f");
                if (ImGui::IsItemHovered())
                {
                    ImGui::SetTooltip(
                        "How fast the fog thins upward, per metre: 0.1 halves it every 7 m.\n"
                        "0 keeps it the same at every height, and then the sky is all fog.");
                }
            }
            fogChanged |= ImGui::SliderFloat("Max opacity##Fog", &fog.maxOpacity, 0.f, 1.f, "%.2f");
            fogChanged |= ImGui::SliderFloat("Sun glow##Fog", &fog.sunGlow, 0.f, 4.f, "%.2f");
            if (ImGui::IsItemHovered())
            {
                ImGui::SetTooltip("Looking toward the first directional light the fog brightens with its colour.");
            }
            ImGui::BeginDisabled(fog.sunGlow <= 0.f);
            fogChanged |= ImGui::SliderFloat("Sun glow focus##Fog", &fog.sunGlowFocus, 1.f, 64.f, "%.0f");
            ImGui::EndDisabled();
            fogChanged |= ImGui::SliderFloat("Shadow##Fog", &fog.shadow, 0.f, 1.f, "%.2f");
            if (ImGui::IsItemHovered())
            {
                ImGui::SetTooltip(
                    "How much of its light the fog loses where that light does not reach:\n"
                    "the sun's glow where the sun is hidden (the sun has to cast a shadow), and\n"
                    "the rest where the sky is blocked (the sky's occlusion has to be on).\n"
                    "As far from the camera as the light shafts' distance. 0: the fog has its\n"
                    "colour everywhere.");
            }
            fogChanged |= ImGui::SliderFloat("Light glow##Fog", &fog.lightGlow, 0.f, 8.f, "%.2f");
            if (ImGui::IsItemHovered())
            {
                ImGui::SetTooltip(
                    "How much of the light of the point and spot lights the fog takes round them,\n"
                    "each with its own shadow: a lamp in the fog has a glow about it. The six\n"
                    "nearest lights, as far from the camera as the light shafts' distance.\n"
                    "0: none.");
            }
        }
        if (fogChanged)
        {
            fog = mh::sanitizeFog(fog);
            renderer().setFog(fog);
        }
    }

    ImGui::Separator();
    ImGui::TextUnformatted("Light shafts");
    {
        // The scene hands them to the renderer every frame (LightShafts.h).
        mh::LightShaftSettings& shafts = scene().lighting().lightShafts;
        bool shaftsChanged = ImGui::Checkbox("Light shafts", &shafts.enabled);
        ImGui::TextDisabled(
            "The sun lights the air, in beams where it passes between what casts a shadow,\n"
            "also with the sun behind the camera. Needs a directional light that casts.");
        if (shafts.enabled)
        {
            shaftsChanged |= ImGui::SliderFloat("Intensity##Shafts", &shafts.intensity, 0.f, 4.f, "%.2f");
            if (ImGui::IsItemHovered())
            {
                ImGui::SetTooltip("How much of the sun's light the air scatters, times the sun's own colour and intensity.");
            }
            shaftsChanged |= ImGui::DragFloat("Density##Shafts", &shafts.density, 0.0005f, 0.f, 1.f, "%.4f");
            if (ImGui::IsItemHovered())
            {
                ImGui::SetTooltip(
                    "How thick the air is, per metre. Under a height fog it follows the fog's\n"
                    "height: thicker below, thinner above.");
            }
            shaftsChanged |= ImGui::DragFloat("Distance (m)##Shafts", &shafts.distance, 0.5f, 1.f, 500.f, "%.0f");
            if (ImGui::IsItemHovered())
            {
                ImGui::SetTooltip("The farthest from the camera the air is lit.");
            }
            shaftsChanged |= ImGui::SliderFloat("Toward the sun##Shafts", &shafts.anisotropy, 0.f, 0.95f, "%.2f");
            if (ImGui::IsItemHovered())
            {
                ImGui::SetTooltip("How much brighter the air is looking toward the sun than across it. 0: the same every way.");
            }
        }
        if (shaftsChanged)
        {
            shafts = mh::sanitizeLightShafts(shafts);
            renderer().setLightShafts(shafts);
        }
    }

    ImGui::Separator();
    ImGui::TextUnformatted("Colour grade");
    {
        mh::ColorGradeSettings& grade = scene().lighting().grade;
        mh::ColorGradeBlend& gradeBlend = scene().gradeBlend();
        const std::filesystem::path contentDir = scene().sourcePath().parent_path();
        const std::filesystem::path lutDir = contentDir / kGradeFolder;
        // A table of the luts folder, or none.
        const auto lutCombo = [&](const char* label, std::string& value) {
            const char* preview = value.empty() ? "(none)" : value.c_str();
            if (!ImGui::BeginCombo(label, preview))
            {
                return;
            }
            if (ImGui::Selectable("(none)", value.empty()))
            {
                value.clear();
            }
            std::error_code ec;
            if (std::filesystem::is_directory(lutDir, ec))
            {
                for (const auto& entry : std::filesystem::directory_iterator(lutDir, ec))
                {
                    std::string ext = genericUtf8Path(entry.path().extension());
                    for (char& c : ext)
                    {
                        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
                    }
                    if (!entry.is_regular_file(ec) || (ext != ".png" && ext != ".tga" && ext != ".bmp"))
                    {
                        continue;
                    }
                    const std::string name =
                        std::string(kGradeFolder) + "/" + genericUtf8Path(entry.path().filename());
                    if (ImGui::Selectable(name.c_str(), name == value))
                    {
                        value = name;
                        // The file may have been painted over since it was last read.
                        scene().reloadGradeTextures();
                    }
                }
            }
            ImGui::EndCombo();
        };
        lutCombo("Table##Grade", grade.lut);
        if (ImGui::IsItemHovered())
        {
            ImGui::SetTooltip(
                "A lookup table every colour of the finished picture goes through: an image\n"
                "in the project's luts folder, a strip of N slices of N x N (256 x 16, 1024 x 32).");
        }
        ImGui::BeginDisabled(grade.lut.empty() && gradeBlend.lut.empty());
        ImGui::SliderFloat("Strength##Grade", &grade.strength, 0.f, 1.f, "%.2f");
        ImGui::SameLine();
        if (ImGui::Button("Reload##Grade"))
        {
            scene().reloadGradeTextures();
        }
        ImGui::EndDisabled();
        // The second table the grade crosses to (ColorGrade.h).
        lutCombo("Cross to##Grade", gradeBlend.lut);
        if (ImGui::IsItemHovered())
        {
            ImGui::SetTooltip(
                "A second table the grade crosses to: Blend 0 is the first table, 1 this one.\n"
                "A game moves Blend to go from one look to the other without the ungraded\n"
                "picture between. With no first table it crosses from the picture itself.");
        }
        ImGui::BeginDisabled(gradeBlend.lut.empty());
        ImGui::SliderFloat("Blend##Grade", &gradeBlend.amount, 0.f, 1.f, "%.2f");
        ImGui::EndDisabled();
        if (ImGui::Button("New neutral table##Grade"))
        {
            // The strip that changes nothing: the one to grade in a paint program.
            std::error_code ec;
            std::filesystem::create_directories(lutDir, ec);
            const std::filesystem::path file = lutDir / "neutral.png";
            if (std::filesystem::exists(file, ec))
            {
                setStatus("luts/neutral.png is already there", 3.0);
            }
            else if (!contentDir.empty() && mh::saveImage(file, mh::makeNeutralGradeLut(32)))
            {
                setStatus("Wrote luts/neutral.png (1024 x 32). Grade a copy of it with a capture.", 5.0);
            }
            else
            {
                setStatus("Could not write luts/neutral.png", 3.0);
            }
        }
        if (ImGui::IsItemHovered())
        {
            ImGui::SetTooltip(
                "Writes luts/neutral.png, the table that changes nothing. Open it with a capture\n"
                "of the game in a paint program, give both the same adjustments, save the\n"
                "strip under another name in luts, and pick it here.");
        }
    }

    ImGui::Separator();
    ImGui::TextUnformatted("Level script");
    ImGui::TextWrapped(
        "One session behaviour, created when the game loads this scene. It has no node. "
        "Pause and dev commands stay global.");

    const std::vector<const mh::BehaviourDesc*> types = mh::BehaviourRegistry::instance().listTypes();
    std::vector<std::string> typeIds;
    std::vector<std::string> labels;
    typeIds.emplace_back();
    labels.emplace_back("(None)");
    for (const mh::BehaviourDesc* desc : types)
    {
        if (!desc || !desc->typeId || !desc->typeId[0])
        {
            continue;
        }
        typeIds.emplace_back(desc->typeId);
        const char* display = (desc->displayName && desc->displayName[0]) ? desc->displayName : desc->typeId;
        labels.emplace_back(std::string(display) + " (" + desc->typeId + ")");
    }
    if (typeIds.size() > 2)
    {
        std::vector<int> order;
        order.reserve(typeIds.size() - 1);
        for (int i = 1; i < static_cast<int>(typeIds.size()); ++i)
        {
            order.push_back(i);
        }
        std::sort(order.begin(), order.end(), [&](int a, int b) {
            const std::string aKey = foldAscii(labels[static_cast<std::size_t>(a)]);
            const std::string bKey = foldAscii(labels[static_cast<std::size_t>(b)]);
            return aKey < bKey;
        });
        std::vector<std::string> sortedIds;
        std::vector<std::string> sortedLabels;
        sortedIds.reserve(typeIds.size());
        sortedLabels.reserve(labels.size());
        sortedIds.push_back(std::move(typeIds[0]));
        sortedLabels.push_back(std::move(labels[0]));
        for (int index : order)
        {
            sortedIds.push_back(std::move(typeIds[static_cast<std::size_t>(index)]));
            sortedLabels.push_back(std::move(labels[static_cast<std::size_t>(index)]));
        }
        typeIds = std::move(sortedIds);
        labels = std::move(sortedLabels);
    }
    const std::string& current = scene().levelScript();
    int currentIndex = 0;
    bool known = current.empty();
    for (int i = 1; i < static_cast<int>(typeIds.size()); ++i)
    {
        if (typeIds[static_cast<std::size_t>(i)] == current)
        {
            currentIndex = i;
            known = true;
            break;
        }
    }
    if (!known)
    {
        typeIds.push_back(current);
        labels.push_back(current + " (not loaded)");
        currentIndex = static_cast<int>(typeIds.size()) - 1;
    }
    std::vector<const char*> itemPtrs;
    itemPtrs.reserve(labels.size());
    for (const std::string& label : labels)
    {
        itemPtrs.push_back(label.c_str());
    }
    if (ImGui::Combo("##LevelScript", &currentIndex, itemPtrs.data(), static_cast<int>(itemPtrs.size())))
    {
        const std::string next = typeIds[static_cast<std::size_t>(currentIndex)];
        scene().setLevelScript(next);
        nlohmann::json fields = nlohmann::json::object();
        if (!next.empty())
        {
            if (const mh::BehaviourDesc* desc = mh::BehaviourRegistry::instance().find(next.c_str()))
            {
                mh::BehaviourCreateContext ctx = scene().behaviourCreateContext();
                ctx.input = &input;
                ctx.scene = &scene();
                std::unique_ptr<mh::Behaviour> fresh(mh::BehaviourRegistry::instance().create(next.c_str(), ctx));
                if (fresh)
                {
                    fields = mh::BehaviourRegistry::writeFields(*fresh, *desc);
                }
            }
        }
        scene().setLevelScriptFields(std::move(fields));
    }
    ImGui::TextDisabled("Stored as levelScript in scene.json. Empty runs nothing.");

    if (!scene().levelScript().empty())
    {
        const mh::BehaviourDesc* desc = mh::BehaviourRegistry::instance().find(scene().levelScript().c_str());
        if (!desc || !desc->create)
        {
            ImGui::TextDisabled("Behaviour '%s' is not loaded.", scene().levelScript().c_str());
        }
        else
        {
            mh::BehaviourCreateContext ctx = scene().behaviourCreateContext();
            ctx.input = &input;
            ctx.scene = &scene();
            std::unique_ptr<mh::Behaviour> edit(desc->create(ctx));
            if (!edit)
            {
                ImGui::TextDisabled("Could not create '%s' to edit its fields.", scene().levelScript().c_str());
            }
            else
            {
                edit->setSourceJson(scene().levelScriptFields());
                mh::BehaviourRegistry::applyFields(*edit, *desc, scene().levelScriptFields());
                if (ImGui::BeginChild("LevelScriptFields", ImVec2(0.f, 320.f), true))
                {
                    if (drawBehaviourFields(*edit, *desc, scene().sourcePath().parent_path()))
                    {
                        scene().setLevelScriptFields(mh::BehaviourRegistry::writeFields(*edit, *desc));
                    }
                }
                ImGui::EndChild();
            }
        }
    }

    ImGui::Separator();
    ImGui::TextUnformatted("Pools");
    ImGui::TextWrapped(
        "Prefab instances created when this scene loads, before the world is ready. "
        "Limit 0 is no cap. Save the scene to keep them.");
    std::vector<mh::ScenePoolDesc> pools = scene().scenePools();
    bool poolsChanged = false;
    int removePool = -1;
    std::vector<std::string> prefabIds;
    for (const auto& asset : m_library.assets())
    {
        if (asset.type == "prefab")
        {
            prefabIds.push_back(asset.id);
        }
    }
    std::sort(prefabIds.begin(), prefabIds.end(), [](const std::string& a, const std::string& b) {
        return foldAscii(a) < foldAscii(b);
    });
    prefabIds.erase(std::unique(prefabIds.begin(), prefabIds.end()), prefabIds.end());
    for (int row = 0; row < static_cast<int>(pools.size()); ++row)
    {
        ImGui::PushID(row);
        std::vector<std::string> rowIds;
        rowIds.emplace_back("(none)");
        for (const std::string& id : prefabIds)
        {
            bool used = false;
            for (int other = 0; other < static_cast<int>(pools.size()); ++other)
            {
                if (other != row && pools[static_cast<std::size_t>(other)].prefab == id)
                {
                    used = true;
                    break;
                }
            }
            if (!used)
            {
                rowIds.push_back(id);
            }
        }
        if (!pools[static_cast<std::size_t>(row)].prefab.empty()
            && std::find(rowIds.begin(), rowIds.end(), pools[static_cast<std::size_t>(row)].prefab) == rowIds.end())
        {
            rowIds.push_back(pools[static_cast<std::size_t>(row)].prefab);
        }
        int poolIndex = 0;
        for (int i = 1; i < static_cast<int>(rowIds.size()); ++i)
        {
            if (rowIds[static_cast<std::size_t>(i)] == pools[static_cast<std::size_t>(row)].prefab)
            {
                poolIndex = i;
                break;
            }
        }
        std::vector<const char*> poolItems;
        poolItems.reserve(rowIds.size());
        for (const std::string& id : rowIds)
        {
            poolItems.push_back(id.c_str());
        }
        if (ImGui::Combo("Prefab", &poolIndex, poolItems.data(), static_cast<int>(poolItems.size())))
        {
            if (poolIndex <= 0)
            {
                removePool = row;
            }
            else
            {
                pools[static_cast<std::size_t>(row)].prefab = rowIds[static_cast<std::size_t>(poolIndex)];
                poolsChanged = true;
            }
        }
        int warm = pools[static_cast<std::size_t>(row)].warm;
        if (ImGui::InputInt("Warm", &warm))
        {
            if (warm < 0)
            {
                warm = 0;
            }
            pools[static_cast<std::size_t>(row)].warm = warm;
            poolsChanged = true;
        }
        int limit = pools[static_cast<std::size_t>(row)].limit;
        if (ImGui::InputInt("Limit", &limit))
        {
            if (limit < 0)
            {
                limit = 0;
            }
            pools[static_cast<std::size_t>(row)].limit = limit;
            poolsChanged = true;
        }
        if (pools[static_cast<std::size_t>(row)].limit == 0)
        {
            ImGui::SameLine();
            ImGui::TextDisabled("No cap");
        }
        if (ImGui::SmallButton("Remove"))
        {
            removePool = row;
        }
        ImGui::PopID();
    }
    if (removePool >= 0)
    {
        pools.erase(pools.begin() + removePool);
        poolsChanged = true;
    }
    std::string addId;
    for (const std::string& id : prefabIds)
    {
        bool used = false;
        for (const mh::ScenePoolDesc& desc : pools)
        {
            if (desc.prefab == id)
            {
                used = true;
                break;
            }
        }
        if (!used)
        {
            addId = id;
            break;
        }
    }
    if (!addId.empty())
    {
        if (ImGui::Button("Add pool"))
        {
            pools.push_back(mh::ScenePoolDesc{addId, 0, 0});
            poolsChanged = true;
        }
    }
    else if (prefabIds.empty())
    {
        ImGui::TextDisabled("No prefabs in the project.");
    }
    else
    {
        ImGui::TextDisabled("Every prefab already has a pool.");
    }
    if (poolsChanged)
    {
        scene().setScenePools(std::move(pools));
    }

    ImGui::Separator();
    if (ImGui::Button("Close", ImVec2(120, 0)))
    {
        ImGui::CloseCurrentPopup();
    }
    ImGui::EndPopup();
}

bool Editor::isSceneBoundUiDocument()
{
    if (!m_uiDocumentOpen || m_uiDocumentPath.empty() || scene().uiFile().empty())
    {
        return false;
    }

    const std::filesystem::path docPath = m_uiDocumentPath;
    const std::filesystem::path sceneUi(scene().uiFile());
    if (docPath == sceneUi)
    {
        return true;
    }

    auto resolve = [](const std::filesystem::path& p) -> std::filesystem::path {
        std::error_code ec;
        if (p.is_absolute())
        {
            return std::filesystem::weakly_canonical(p, ec);
        }
        const std::filesystem::path viaContent = std::filesystem::weakly_canonical(mh::contentDir() / p, ec);
        if (!ec)
        {
            return viaContent;
        }
        return std::filesystem::weakly_canonical(p, ec);
    };

    const std::filesystem::path a = resolve(docPath);
    const std::filesystem::path b = resolve(sceneUi);
    return !a.empty() && !b.empty() && a == b;
}

void Editor::saveActiveDocuments()
{
    if (m_prefabEdit)
    {
        savePrefabEdit();
        return;
    }

    std::vector<std::string> savedParts;
    std::vector<std::string> failedParts;
    bool uiSaveAttempted = false;
    bool uiSaveOk = false;

    if (m_uiDocumentOpen && !isSceneBoundUiDocument())
    {
        uiSaveAttempted = true;
        uiSaveOk = saveUiDocument();
        if (uiSaveOk && !m_uiDocumentPath.empty())
        {
            savedParts.push_back(m_uiDocumentPath.filename().string());
        }
        else if (!uiSaveOk)
        {
            failedParts.push_back(
                m_uiDocumentPath.empty() ? "UI" : m_uiDocumentPath.filename().string());
        }
    }

    // Scene path (and scene-bound UI via saveScene -> saveSceneUiFile).
    const bool hadScenePath = !scene().sourcePath().empty() || !m_scenePath.empty();
    if (!hadScenePath)
    {
        // saveScene will open Save As; do not invent a composed status here.
        const bool sceneOk = saveScene();
        // Save As cancel must not hide a successful standalone UI write.
        if (!sceneOk && uiSaveOk && !m_uiDocumentPath.empty())
        {
            const std::string msg = "Saved " + m_uiDocumentPath.filename().string();
            setStatus(msg, 3.0);
            m_saveStatus = msg;
            m_saveStatusUntil = ImGui::GetTime() + 3.0;
        }
        return;
    }

    const bool sceneBoundUi = isSceneBoundUiDocument() && !scene().uiFile().empty();
    const std::string sceneBoundUiName =
        sceneBoundUi ? std::filesystem::path(scene().uiFile()).filename().string() : std::string();
    const std::filesystem::path sceneBefore =
        scene().sourcePath().empty() ? m_scenePath : scene().sourcePath();

    // Explicit scene success — do not infer from m_saveStatus "Saved " prefix.
    const bool sceneOk = saveScene();

    // Only claim scene-bound UI saved when the write cleared dirty (or kept it clean).
    const bool sceneBoundUiOk = !sceneBoundUi || !m_uiDocumentDiskDirty;
    if (sceneOk)
    {
        savedParts.push_back(sceneBefore.filename().string());
    }
    else
    {
        failedParts.push_back(sceneBefore.filename().string());
    }
    if (sceneBoundUi)
    {
        if (sceneBoundUiOk)
        {
            bool already = false;
            for (const std::string& part : savedParts)
            {
                if (part == sceneBoundUiName)
                {
                    already = true;
                    break;
                }
            }
            if (!already)
            {
                savedParts.push_back(sceneBoundUiName);
            }
        }
        else
        {
            failedParts.push_back(sceneBoundUiName.empty() ? "UI" : sceneBoundUiName);
        }
    }

    auto joinParts = [](const std::vector<std::string>& parts) {
        std::string msg;
        for (std::size_t i = 0; i < parts.size(); ++i)
        {
            if (i != 0)
            {
                msg += " + ";
            }
            msg += parts[i];
        }
        return msg;
    };

    // Never overwrite a failed half with a partial "Saved ..." status.
    const bool anyFailure = (uiSaveAttempted && !uiSaveOk) || !sceneOk || (sceneBoundUi && !sceneBoundUiOk);
    if (anyFailure)
    {
        std::string msg;
        if (!savedParts.empty() && !failedParts.empty())
        {
            msg = "Saved " + joinParts(savedParts) + "; failed " + joinParts(failedParts);
        }
        else if (!failedParts.empty())
        {
            msg = "Save failed: " + joinParts(failedParts);
        }
        else
        {
            msg = "Save failed";
        }
        setStatus(msg, 4.0);
        m_saveStatus = msg;
        m_saveStatusUntil = ImGui::GetTime() + 4.0;
    }
    else if (!savedParts.empty())
    {
        const std::string msg = "Saved " + joinParts(savedParts);
        setStatus(msg, 3.0);
        m_saveStatus = msg;
        m_saveStatusUntil = ImGui::GetTime() + 3.0;
    }
    else if (uiSaveAttempted && !uiSaveOk)
    {
        // saveUiDocument already set a status (cancel/fail).
    }
}

void Editor::drawCreateMenuItems()
{
    if (ImGui::BeginMenu("3D Primitive"))
    {
        if (ImGui::MenuItem("Cube"))
        {
            queueCreatePrimitive(PrimitiveKind::Cube);
        }
        if (ImGui::MenuItem("Pyramid"))
        {
            queueCreatePrimitive(PrimitiveKind::Pyramid);
        }
        if (ImGui::MenuItem("Sphere"))
        {
            queueCreatePrimitive(PrimitiveKind::Sphere);
        }
        if (ImGui::MenuItem("Cone"))
        {
            queueCreatePrimitive(PrimitiveKind::Cone);
        }
        ImGui::EndMenu();
    }
    if (ImGui::MenuItem("Empty node"))
    {
        queueCreateEmpty();
    }
    if (ImGui::MenuItem("Light"))
    {
        queueCreateLight();
    }
    if (ImGui::MenuItem("Particle system"))
    {
        queueCreateParticles();
    }
    if (ImGui::MenuItem("Line"))
    {
        queueCreateLine();
    }
    if (ImGui::MenuItem("Reactive fog"))
    {
        queueCreateReactiveFog();
    }
    if (ImGui::MenuItem("Cloth"))
    {
        queueCreateCloth();
    }
    if (ImGui::MenuItem("Rope"))
    {
        queueCreateRope();
    }
    if (ImGui::MenuItem("Spring bones"))
    {
        queueCreateSpringBones();
    }
    if (ImGui::MenuItem("Tail animator"))
    {
        queueCreateTailAnimator();
    }
    if (ImGui::MenuItem("Wind"))
    {
        queueCreateWind();
    }
    if (ImGui::MenuItem("Expression rig"))
    {
        queueCreateExpressionRig();
    }
    if (ImGui::IsItemHovered())
    {
        ImGui::SetTooltip("On the selected node, the root of a character: the blend shapes of the meshes under it follow its parameters.");
    }
    if (ImGui::MenuItem("Video player"))
    {
        queueCreateVideoPlayer();
    }
    if (ImGui::IsItemHovered())
    {
        ImGui::SetTooltip("On the selected node: a video (.mpg) on the materials of its mesh, a television or a screen.");
    }
    if (ImGui::MenuItem("Camera screen"))
    {
        queueCreateCameraScreen();
    }
    if (ImGui::IsItemHovered())
    {
        ImGui::SetTooltip("On the selected node: what another camera of the scene sees, on the materials of its mesh.\nA monitor, a mirror, a map from above. It draws in the game.");
    }
    if (ImGui::MenuItem("Puppet"))
    {
        queueCreatePuppet();
    }
    if (ImGui::IsItemHovered())
    {
        ImGui::SetTooltip("A 2D character from a puppet file, with the expression rig that moves it.");
    }
    if (ImGui::MenuItem("Liquid volume"))
    {
        queueCreateLiquidVolume();
    }
    if (ImGui::MenuItem("Liquid emitter"))
    {
        queueCreateLiquidEmitter();
    }
    if (ImGui::MenuItem("Liquid surface"))
    {
        queueCreateLiquidSurface();
    }
    if (ImGui::MenuItem("Swarm"))
    {
        queueCreateSwarm();
    }
    if (ImGui::MenuItem("Mesh instances"))
    {
        queueCreateMeshInstances();
    }
    if (ImGui::MenuItem("Virtual geometry"))
    {
        queueCreateVirtualGeometry();
    }
    if (ImGui::IsItemHovered())
    {
        ImGui::SetTooltip("A dense mesh drawn by clusters, at the detail the view needs. Its mesh has to be virtualized.");
    }
    if (ImGui::MenuItem("Navigation"))
    {
        queueCreateNavigation();
    }
    if (ImGui::IsItemHovered())
    {
        ImGui::SetTooltip("The walkable floor of the scene, measured from its colliders, for paths and nav agents.");
    }
    if (ImGui::MenuItem("Nav agent"))
    {
        queueCreateNavAgent();
    }
    if (ImGui::IsItemHovered())
    {
        ImGui::SetTooltip("On the selected node: it walks to a destination a behaviour gives it, along the Navigation.");
    }
    if (ImGui::MenuItem("Dungeon builder"))
    {
        queueCreateDungeonBuilder();
    }
    if (ImGui::IsItemHovered())
    {
        ImGui::SetTooltip("Builds a level out of room prefabs, door to door, from a seed.");
    }
    if (ImGui::MenuItem("City builder"))
    {
        queueCreateCityBuilder();
    }
    if (ImGui::IsItemHovered())
    {
        ImGui::SetTooltip("Builds a city seen from above out of building prefabs: roads, blocks and buildings.\n"
                          "A stamp: what it builds is saved as nodes of the scene.");
    }
    if (ImGui::MenuItem("Destructible"))
    {
        queueCreateDestructible();
    }
    if (ImGui::IsItemHovered())
    {
        ImGui::SetTooltip("On the selected node: the meshes under it become the blocks of something that breaks,\n"
                          "or one mesh is cut into blocks. With no node selected, on a new one.");
    }
    if (ImGui::MenuItem("Swarm spawner"))
    {
        queueCreateSwarmSpawner();
    }
    if (ImGui::MenuItem("Sound"))
    {
        queueCreateSound();
    }
    if (ImGui::MenuItem("Animator"))
    {
        queueCreateAnimator();
    }
    if (ImGui::MenuItem("Sprite"))
    {
        queueCreateSprite();
    }
    if (ImGui::MenuItem("Tilemap"))
    {
        queueCreateTilemap();
    }
    if (ImGui::MenuItem("Terrain"))
    {
        queueCreateTerrain();
    }
    if (ImGui::BeginMenu("Physics"))
    {
        if (ImGui::MenuItem("Collider"))
        {
            queueCreateCollider();
        }
        if (ImGui::MenuItem("Character"))
        {
            queueCreateCharacter();
        }
        if (ImGui::MenuItem("Ragdoll"))
        {
            queueCreateRagdoll();
        }
        if (ImGui::IsItemHovered())
        {
            ImGui::SetTooltip("Under the selected character: lets it fall limp. Bones are found by their names.");
        }
        if (ImGui::MenuItem("Soft Body"))
        {
            queueCreateSoftBody();
        }
        if (ImGui::IsItemHovered())
        {
            ImGui::SetTooltip("On the selected node: its mesh falls, squashes and bounces in play.");
        }
        if (ImGui::MenuItem("Vehicle"))
        {
            queueCreateVehicle();
        }
        if (ImGui::IsItemHovered())
        {
            ImGui::SetTooltip("Makes the selected node a car: its dynamic collider is the chassis, on four wheels.");
        }
        if (ImGui::MenuItem("Joint"))
        {
            queueCreateJoint();
        }
        if (ImGui::IsItemHovered())
        {
            ImGui::SetTooltip("Ties the selected node's collider to another node's, or to the world.");
        }
        ImGui::EndMenu();
    }
}

void Editor::queueCreateEmpty()
{
    m_pendingOp = HierarchyOp::CreateEmpty;
    m_pendingOpNode = createParent();
}

void Editor::queueCreateLight()
{
    m_pendingOp = HierarchyOp::CreateLight;
    m_pendingOpNode = createParent();
}

void Editor::queueCreateParticles()
{
    m_pendingOp = HierarchyOp::CreateParticles;
    m_pendingOpNode = createParent();
}

void Editor::queueCreateLine()
{
    m_pendingOp = HierarchyOp::CreateLine;
    m_pendingOpNode = createParent();
}

void Editor::queueCreateReactiveFog()
{
    m_pendingOp = HierarchyOp::CreateReactiveFog;
    m_pendingOpNode = createParent();
}

void Editor::queueCreateCloth()
{
    m_pendingOp = HierarchyOp::CreateCloth;
    m_pendingOpNode = createParent();
}

void Editor::queueCreateRope()
{
    m_pendingOp = HierarchyOp::CreateRope;
    m_pendingOpNode = createParent();
}

void Editor::queueCreateSpringBones()
{
    m_pendingOp = HierarchyOp::CreateSpringBones;
    m_pendingOpNode = createParent();
}

void Editor::queueCreateTailAnimator()
{
    m_pendingOp = HierarchyOp::CreateTailAnimator;
    m_pendingOpNode = createParent();
}

void Editor::queueCreateWind()
{
    m_pendingOp = HierarchyOp::CreateWind;
    m_pendingOpNode = createParent();
}

void Editor::queueCreateExpressionRig()
{
    m_pendingOp = HierarchyOp::CreateExpressionRig;
    m_pendingOpNode = m_selected ? m_selected : createParent();
}

void Editor::queueCreateVideoPlayer()
{
    m_pendingOp = HierarchyOp::CreateVideoPlayer;
    m_pendingOpNode = m_selected ? m_selected : createParent();
}

void Editor::queueCreateCameraScreen()
{
    m_pendingOp = HierarchyOp::CreateCameraScreen;
    m_pendingOpNode = m_selected ? m_selected : createParent();
}

void Editor::queueCreatePuppet()
{
    m_pendingOp = HierarchyOp::CreatePuppet;
    m_pendingOpNode = createParent();
}

void Editor::queueCreateLiquidVolume()
{
    m_pendingOp = HierarchyOp::CreateLiquidVolume;
    m_pendingOpNode = createParent();
}

void Editor::queueCreateLiquidEmitter()
{
    m_pendingOp = HierarchyOp::CreateLiquidEmitter;
    m_pendingOpNode = createParent();
}

void Editor::queueCreateLiquidSurface()
{
    m_pendingOp = HierarchyOp::CreateLiquidSurface;
    m_pendingOpNode = createParent();
}

void Editor::queueCreateSwarm()
{
    m_pendingOp = HierarchyOp::CreateSwarm;
    m_pendingOpNode = createParent();
}

void Editor::queueCreateMeshInstances()
{
    m_pendingOp = HierarchyOp::CreateMeshInstances;
    m_pendingOpNode = createParent();
}

void Editor::queueCreateVirtualGeometry()
{
    m_pendingOp = HierarchyOp::CreateVirtualGeometry;
    m_pendingOpNode = createParent();
}

void Editor::queueCreateNavigation()
{
    m_pendingOp = HierarchyOp::CreateNavigation;
    m_pendingOpNode = createParent();
}

void Editor::queueCreateNavAgent()
{
    m_pendingOp = HierarchyOp::CreateNavAgent;
    m_pendingOpNode = m_selected;
}

void Editor::queueCreateDungeonBuilder()
{
    m_pendingOp = HierarchyOp::CreateDungeonBuilder;
    m_pendingOpNode = createParent();
}

void Editor::queueCreateCityBuilder()
{
    m_pendingOp = HierarchyOp::CreateCityBuilder;
    m_pendingOpNode = createParent();
}

void Editor::queueCreateDestructible()
{
    m_pendingOp = HierarchyOp::CreateDestructible;
    m_pendingOpNode = m_selected ? m_selected : createParent();
}

void Editor::queueCreateSwarmSpawner()
{
    m_pendingOp = HierarchyOp::CreateSwarmSpawner;
    m_pendingOpNode = createParent();
}

void Editor::queueCreateSound()
{
    m_pendingOp = HierarchyOp::CreateSound;
    m_pendingOpNode = createParent();
}

void Editor::queueCreateAnimator()
{
    m_pendingOp = HierarchyOp::CreateAnimator;
    m_pendingOpNode = createParent();
}

void Editor::queueCreateSprite()
{
    m_pendingOp = HierarchyOp::CreateSprite;
    m_pendingOpNode = createParent();
}

bool Editor::contentThumbnail(const std::string& relative, const std::string& stamp, std::uint64_t& texture, int& width, int& height)
{
    texture = 0;
    width = 0;
    height = 0;
    if (relative.empty())
    {
        return false;
    }
    // Kept with the library's pictures, under the file's name as the content browser has it
    // and what the file was when it was read.
    const std::string key = "content:" + relative + "|" + stamp;
    if (g_libraryThumbs.find(key) == g_libraryThumbs.end())
    {
        // Reading an image takes a while: two a frame, so a folder of large ones fills in
        // over a few frames and does not stop the editor.
        static int frame = -1;
        static int made = 0;
        if (ImGui::GetFrameCount() != frame)
        {
            frame = ImGui::GetFrameCount();
            made = 0;
        }
        if (made >= 2)
        {
            return false;
        }
        ++made;
    }
    const LibraryThumbView picture = libraryTextureThumb(key, mh::contentDir() / pathFromUtf8(relative), mh::ColorSpace::sRGB, 128);
    if (picture.texture == 0 || picture.width <= 0 || picture.height <= 0)
    {
        return false;
    }
    texture = picture.texture;
    width = picture.width;
    height = picture.height;
    return true;
}

bool Editor::filePicture(const std::filesystem::path& file, std::uint64_t& texture, int& width, int& height)
{
    texture = 0;
    width = 0;
    height = 0;
    std::error_code ec;
    const std::uintmax_t size = std::filesystem::file_size(file, ec);
    if (ec)
    {
        return false;
    }
    const auto written = std::filesystem::last_write_time(file, ec);
    // Kept with the library's pictures, under the file's whole name and what it was when read.
    const std::string key = "file:" + pathToUtf8(file) + "|" + std::to_string(size) + "|" +
                            std::to_string(ec ? 0 : static_cast<long long>(written.time_since_epoch().count()));
    const LibraryThumbView picture = libraryTextureThumb(key, file, mh::ColorSpace::sRGB, 256);
    if (picture.texture == 0 || picture.width <= 0 || picture.height <= 0)
    {
        return false;
    }
    texture = picture.texture;
    width = picture.width;
    height = picture.height;
    return true;
}

bool Editor::tileSheetPicture(const std::string& file, std::uint64_t& texture, int& width, int& height)
{
    texture = 0;
    width = 0;
    height = 0;
    if (file.empty() || scene().sourcePath().empty())
    {
        return false;
    }
    // Kept with the library's pictures, under a name of its own: larger than a thumbnail.
    const std::string key = tileSheetThumbKey(file);
    std::filesystem::path path = pathFromUtf8(file);
    if (path.is_relative())
    {
        path = scene().sourcePath().parent_path() / path;
    }
    // A file written again, or one that was not there and now is, is read again: the
    // picture is of the file as it is. Looked at once a second, not every frame.
    {
        TileSheetSeen& seen = g_tileSheetSeen[key];
        const double now = ImGui::GetTime();
        if (seen.looked < 0.0 || now - seen.looked >= 1.0)
        {
            std::error_code ec;
            const std::filesystem::file_time_type written = std::filesystem::last_write_time(path, ec);
            const bool there = !ec;
            if (seen.looked >= 0.0 && (there != seen.there || (there && written != seen.written)))
            {
                // The map in the viewport draws with the scene's texture of the same file:
                // it is read again too, or the palette would show one sheet and the map another.
                forgetLibraryThumbEntry(key);
                rebindFileTexture(file);
            }
            seen.written = there ? written : std::filesystem::file_time_type{};
            seen.there = there;
            seen.looked = now;
        }
    }
    const LibraryThumbView picture = libraryTextureThumb(key, path, mh::ColorSpace::sRGB, 1024);
    if (picture.texture == 0 || picture.width <= 0 || picture.height <= 0)
    {
        return false;
    }
    texture = picture.texture;
    width = picture.width;
    height = picture.height;
    return true;
}

void Editor::queueCreateTilemap()
{
    m_pendingOp = HierarchyOp::CreateTilemap;
    m_pendingOpNode = createParent();
}

void Editor::queueCreateCollider()
{
    m_pendingOp = HierarchyOp::CreateCollider;
    m_pendingOpNode = createParent();
}

void Editor::queueCreateRagdoll()
{
    m_pendingOp = HierarchyOp::CreateRagdoll;
}

void Editor::queueCreateJoint()
{
    m_pendingOp = HierarchyOp::CreateJoint;
}

void Editor::queueCreateVehicle()
{
    m_pendingOp = HierarchyOp::CreateVehicle;
}

void Editor::queueCreateSoftBody()
{
    m_pendingOp = HierarchyOp::CreateSoftBody;
}

void Editor::queueCreateCharacter()
{
    m_pendingOp = HierarchyOp::CreateCharacter;
    m_pendingOpNode = createParent();
}

void Editor::queueCreateTerrain()
{
    m_pendingOp = HierarchyOp::CreateTerrain;
    m_pendingOpNode = createParent();
}

void Editor::queueCreateBehaviour(const char* typeId)
{
    if (!m_selected)
    {
        setStatus("Select a node to add a Behaviour", 3.0);
        return;
    }
    if (!typeId || !typeId[0])
    {
        setStatus("Behaviour type missing", 3.0);
        return;
    }
    m_pendingOp = HierarchyOp::CreateBehaviour;
    m_pendingOpNode = m_selected;
    m_pendingBehaviourTypeId = typeId;
}

void Editor::queueCreatePrimitive(PrimitiveKind kind)
{
    m_pendingOp = HierarchyOp::CreatePrimitive;
    m_pendingOpNode = createParent();
    m_pendingPrimitive = kind;
}

void Editor::queueDeleteSelected()
{
    if (!canDelete(m_selected))
    {
        return;
    }
    m_pendingOp = HierarchyOp::Delete;
    m_pendingOpNode = m_selected;
}

void Editor::queueReparent(mh::Node* source, mh::Node* target)
{
    const char* reason = nullptr;
    if (!canReparentNode(source, target, &scene().root(), &reason))
    {
        setStatus(reason ? reason : "Cannot reparent", 3.0);
        return;
    }
    m_pendingOp = HierarchyOp::Reparent;
    m_pendingOpNode = source;
    m_pendingReparentTarget = target;
}

bool Editor::canDelete(const mh::Node* node) const
{
    if (!node || node->parent() == nullptr)
    {
        return false;
    }
    if (m_prefabEdit && !m_prefabEditIsUi)
    {
        // Keep the prefab top node (direct child of scene root) so Save has an export root.
        if (node->parent() && node->parent()->parent() == nullptr)
        {
            return false;
        }
    }
    return true;
}

void Editor::flushHierarchyEdits()
{
    const HierarchyOp op = m_pendingOp;
    mh::Node* node = m_pendingOpNode;
    mh::Node* reparentTarget = m_pendingReparentTarget;
    const std::string behaviourTypeId = std::move(m_pendingBehaviourTypeId);
    m_pendingOp = HierarchyOp::None;
    m_pendingOpNode = nullptr;
    m_pendingReparentTarget = nullptr;
    m_pendingBehaviourTypeId.clear();
    if (op == HierarchyOp::None || !node)
    {
        return;
    }
    if (op != HierarchyOp::Reparent)
    {
        m_inspectAsset = false;
    }

    switch (op)
    {
    case HierarchyOp::CreateEmpty:
        if (mh::Node* created = scene().createEmptyNode(node, "Node"))
        {
            clearUiSelection();
            m_selected = created;
        }
        break;
    case HierarchyOp::CreateLight:
        if (mh::Node* created = scene().createLightNode(node, "Light"))
        {
            clearUiSelection();
            m_selected = created;
        }
        break;
    case HierarchyOp::CreateParticles:
        if (mh::Node* created = scene().createParticleNode(node, "Particles"))
        {
            clearUiSelection();
            m_selected = created;
        }
        break;
    case HierarchyOp::CreateLine:
        if (mh::Node* created = scene().createLineNode(node, "Line"))
        {
            clearUiSelection();
            m_selected = created;
        }
        break;
    case HierarchyOp::CreateReactiveFog:
        if (mh::Node* created = scene().createReactiveFogNode(node, "Reactive Fog"))
        {
            clearUiSelection();
            m_selected = created;
        }
        break;
    case HierarchyOp::CreateCloth:
        if (mh::Node* created = scene().createClothNode(node, "Cloth"))
        {
            clearUiSelection();
            m_selected = created;
        }
        break;
    case HierarchyOp::CreateRope:
        if (mh::Node* created = scene().createRopeNode(node, "Rope"))
        {
            clearUiSelection();
            m_selected = created;
        }
        break;
    case HierarchyOp::CreateSpringBones:
        if (mh::Node* created = scene().createSpringBonesNode(node, "Spring Bones"))
        {
            clearUiSelection();
            m_selected = created;
        }
        break;
    case HierarchyOp::CreateTailAnimator:
        if (mh::Node* created = scene().createTailAnimatorNode(node, "Tail Animator"))
        {
            clearUiSelection();
            m_selected = created;
        }
        break;
    case HierarchyOp::CreateWind:
        if (mh::Node* created = scene().createWindNode(node, "Wind"))
        {
            clearUiSelection();
            m_selected = created;
        }
        break;
    case HierarchyOp::CreateExpressionRig:
        // It goes on the node itself: the character's root.
        if (node && scene().addExpressionRig(node))
        {
            clearUiSelection();
            m_selected = node;
        }
        break;
    case HierarchyOp::CreateVideoPlayer:
        // On the node itself: the one with the screen's mesh.
        if (node && scene().addVideoPlayer(node))
        {
            clearUiSelection();
            m_selected = node;
        }
        break;
    case HierarchyOp::CreateCameraScreen:
        // On the node itself: the one with the screen's mesh.
        if (node && scene().addCameraScreen(node))
        {
            clearUiSelection();
            m_selected = node;
        }
        break;
    case HierarchyOp::CreatePuppet:
        if (mh::Node* created = scene().createPuppetNode(node, "Puppet"))
        {
            clearUiSelection();
            m_selected = created;
        }
        break;
    case HierarchyOp::CreateLiquidVolume:
        if (mh::Node* created = scene().createLiquidVolumeNode(node, "Liquid Volume"))
        {
            clearUiSelection();
            m_selected = created;
        }
        break;
    case HierarchyOp::CreateLiquidEmitter:
        if (mh::Node* created = scene().createLiquidEmitterNode(node, "Liquid Emitter"))
        {
            clearUiSelection();
            m_selected = created;
        }
        break;
    case HierarchyOp::CreateLiquidSurface:
        if (mh::Node* created = scene().createLiquidSurfaceNode(node, "Liquid Surface"))
        {
            clearUiSelection();
            m_selected = created;
        }
        break;
    case HierarchyOp::CreateSwarm:
        if (mh::Node* created = scene().createSwarmNode(node, "Swarm"))
        {
            clearUiSelection();
            m_selected = created;
        }
        break;
    case HierarchyOp::CreateMeshInstances:
        if (mh::Node* created = scene().createMeshInstancesNode(node, "Mesh Instances"))
        {
            clearUiSelection();
            m_selected = created;
        }
        break;
    case HierarchyOp::CreateVirtualGeometry:
        if (mh::Node* created = scene().createVirtualGeometryNode(node, "Virtual Geometry"))
        {
            clearUiSelection();
            m_selected = created;
        }
        break;
    case HierarchyOp::MeshToVirtual:
        if (!meshNodeToVirtual(*node))
        {
            setStatus("Could not draw " + node->name() + " as virtual geometry", 3.0);
        }
        break;
    case HierarchyOp::VirtualToMesh:
        if (!virtualNodeToMesh(*node))
        {
            setStatus("Could not draw " + node->name() + " as a mesh", 3.0);
        }
        break;
    case HierarchyOp::CreateNavigation:
        if (mh::Node* created = scene().createNavigationNode(node, "Navigation"))
        {
            clearUiSelection();
            m_selected = created;
        }
        break;
    case HierarchyOp::CreateNavAgent:
        // On the node itself: the one that walks.
        if (node && scene().addNavAgent(node))
        {
            clearUiSelection();
            m_selected = node;
        }
        break;
    case HierarchyOp::CreateDungeonBuilder:
        if (mh::Node* created = scene().createDungeonBuilderNode(node, "Dungeon Builder"))
        {
            clearUiSelection();
            m_selected = created;
        }
        break;
    case HierarchyOp::CreateCityBuilder:
        if (mh::Node* created = scene().createCityBuilderNode(node, "City Builder"))
        {
            clearUiSelection();
            m_selected = created;
        }
        break;
    case HierarchyOp::CreateDestructible:
        // On the node itself: the one the pieces of the building are under. With no node
        // chosen, on a new one.
        if (node && node != &scene().root())
        {
            if (scene().addDestructible(node))
            {
                clearUiSelection();
                m_selected = node;
            }
        }
        else if (mh::Node* created = scene().createDestructibleNode(node ? node : &scene().root(), "Destructible"))
        {
            clearUiSelection();
            m_selected = created;
        }
        break;
    case HierarchyOp::CreateSwarmSpawner:
        if (mh::Node* created = scene().createSwarmSpawnerNode(node, "Swarm Spawner"))
        {
            clearUiSelection();
            m_selected = created;
        }
        break;
    case HierarchyOp::CreateSound:
        if (mh::Node* created = scene().createSoundNode(node, "Sound"))
        {
            clearUiSelection();
            m_selected = created;
        }
        break;
    case HierarchyOp::CreateAnimator:
        if (mh::Node* created = scene().createAnimatorNode(node, "Animator"))
        {
            clearUiSelection();
            m_selected = created;
        }
        break;
    case HierarchyOp::CreateSprite:
        if (mh::Node* created = scene().createSpriteNode(node, "Sprite"))
        {
            clearUiSelection();
            m_selected = created;
        }
        break;
    case HierarchyOp::CreateTilemap:
        if (mh::Node* created = scene().createTilemapNode(node, "Tilemap"))
        {
            clearUiSelection();
            m_selected = created;
        }
        break;
    case HierarchyOp::CreateCollider:
    {
        mh::Collider* existing = nullptr;
        bool hasCharacter = false;
        for (const auto& object : node->objects())
        {
            if (!object)
            {
                continue;
            }
            if (mh::Collider* collider = object->asCollider())
            {
                existing = collider;
            }
            if (object->asCharacterController())
            {
                hasCharacter = true;
            }
        }
        if (existing)
        {
            clearUiSelection();
            m_selected = node;
            setStatus("Node already has Collider", 3.0);
            break;
        }
        if (hasCharacter)
        {
            setStatus("Collider refused (Character already present)", 4.0);
            break;
        }
        if (scene().addCollider(node))
        {
            clearUiSelection();
            m_selected = node;
            setStatus("Collider added on selected node", 3.0);
        }
        else
        {
            setStatus("Collider refused", 4.0);
        }
        break;
    }
    case HierarchyOp::CreateRagdoll:
        if (mh::Node* created = scene().createRagdollNode(node, "Ragdoll"))
        {
            clearUiSelection();
            m_selected = created;
            const mh::Ragdoll* made = created->objects().empty() ? nullptr : created->objects()[0]->asRagdoll();
            setStatus(made && !made->bones().empty()
                          ? "Ragdoll added: bones found by name"
                          : "Ragdoll added. No humanoid bones found: list them in the inspector",
                      4.0);
        }
        break;
    case HierarchyOp::CreateJoint:
    {
        bool hasCollider = false;
        for (const auto& object : node->objects())
        {
            hasCollider = hasCollider || (object && object->asCollider());
        }
        if (scene().addJoint(node))
        {
            clearUiSelection();
            m_selected = node;
            setStatus(hasCollider ? "Joint added on selected node"
                                  : "Joint added. The node needs a Collider for it to work",
                      4.0);
        }
        break;
    }
    case HierarchyOp::CreateSoftBody:
    {
        if (mh::SoftBody* soft = scene().addSoftBody(node))
        {
            clearUiSelection();
            m_selected = node;
            const char* problem = "";
            soft->prepare(*node, &problem);
            setStatus(problem[0] == 0 ? "Soft body added on selected node"
                                      : "Soft body added. The node needs a mesh without a skin for it to work",
                      4.0);
        }
        break;
    }
    case HierarchyOp::CreateVehicle:
    {
        bool dynamicCollider = false;
        for (const auto& object : node->objects())
        {
            const mh::Collider* collider = object ? object->asCollider() : nullptr;
            dynamicCollider = dynamicCollider || (collider && collider->motionType() == mh::MotionType::Dynamic);
        }
        if (scene().addVehicle(node))
        {
            clearUiSelection();
            m_selected = node;
            setStatus(dynamicCollider ? "Vehicle added on selected node"
                                      : "Vehicle added. The node needs a Dynamic Collider for it to work",
                      4.0);
        }
        break;
    }
    case HierarchyOp::CreateCharacter:
    {
        mh::CharacterController* existing = nullptr;
        for (const auto& object : node->objects())
        {
            if (object)
            {
                existing = object->asCharacterController();
                if (existing)
                {
                    break;
                }
            }
        }
        if (existing)
        {
            clearUiSelection();
            m_selected = node;
            setStatus("Node already has Character", 3.0);
            break;
        }
        if (scene().addCharacter(node))
        {
            clearUiSelection();
            m_selected = node;
            if (node->parent() == nullptr)
            {
                setStatus("Character added on root. Prefer a mesh child named Player for Game WASD.", 4.0);
            }
            else if (node->name() != "Player")
            {
                setStatus("Character added on selected node. Rename to Player for Game WASD.", 4.0);
            }
            else
            {
                setStatus("Character added on Player", 3.0);
            }
        }
        else
        {
            setStatus("Character refused (Collider already present)", 4.0);
        }
        break;
    }
    case HierarchyOp::CreateTerrain:
    {
        if (mh::Node* created = scene().createTerrainNode(node, "Terrain"))
        {
            clearUiSelection();
            m_selected = created;
            setStatus("Terrain created", 3.0);
        }
        else
        {
            setStatus("Terrain create failed", 4.0);
        }
        break;
    }
    case HierarchyOp::CreateBehaviour:
    {
        if (tryAddBehaviour(node, behaviourTypeId.c_str()))
        {
            clearUiSelection();
            m_selected = node;
        }
        break;
    }
    case HierarchyOp::CreatePrimitive:
    {
        const char* id = primitiveId(m_pendingPrimitive);
        const char* fileName = primitiveFileName(m_pendingPrimitive);
        if (scene().hasAsset(id))
        {
            if (!scene().mesh(id))
            {
                scene().realizeAsset(id, &renderer());
            }
        }
        else
        {
            const auto contentDir = scene().sourcePath().parent_path();
            const std::string relativeFile = projectContentRelative(fileName);
            const auto meshPath = projectCookedPath(contentDir, fileName);
            std::error_code ec;
            std::filesystem::create_directories(meshPath.parent_path(), ec);
            if (!std::filesystem::exists(meshPath, ec))
            {
                if (!writePrimitiveMesh(meshPath, m_pendingPrimitive))
                {
                    mh::logError("Failed to write primitive '%s'", meshPath.string().c_str());
                    break;
                }
            }
            if (!scene().addMeshAsset(id, relativeFile))
            {
                mh::logError("Failed to add primitive '%s' to the scene", id);
                break;
            }
        }
        if (mh::Node* created = scene().createMeshNode(node, id, id, {}))
        {
            clearUiSelection();
            m_selected = created;
        }
        break;
    }
    case HierarchyOp::RevertPrefab:
    {
        const bool wasSelected = m_selected == node;
        bool selectedInside = false;
        for (mh::Node* selected = m_selected; selected; selected = selected->parent())
        {
            selectedInside = selectedInside || selected == node;
        }
        const std::string name = node->name();
        mh::Node* fresh = scene().revertPrefabInstance(node);
        if (!fresh)
        {
            setStatus("Could not revert '" + name + "': its prefab is not in the project", 4.0);
            break;
        }
        // The node is another one now: nothing may keep the old one.
        m_nameEditNode = nullptr;
        if (wasSelected || selectedInside)
        {
            clearUiSelection();
            m_selected = fresh;
        }
        ImGui::ClearDragDrop();
        setStatus("Reverted '" + name + "' to its prefab", 3.0);
        break;
    }
    case HierarchyOp::Delete:
    {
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
        scene().destroyNode(node);
        ImGui::ClearDragDrop();
        break;
    }
    case HierarchyOp::Reparent:
    {
        const char* reason = nullptr;
        if (!canReparentNode(node, reparentTarget, &scene().root(), &reason) || !reparentTarget)
        {
            setStatus(reason ? reason : "Cannot reparent", 3.0);
            break;
        }
        mh::Node* oldParent = node->parent();
        const mh::Matrix4 worldBefore = node->worldMatrix();
        std::unique_ptr<mh::Node> owned = oldParent->removeChild(node);
        if (!owned)
        {
            setStatus("Reparent remove failed", 3.0);
            break;
        }
        mh::Node* attached = reparentTarget->addChild(std::move(owned));
        if (!attached)
        {
            // addChild rejects without taking ownership - put the subtree back.
            mh::Node* restored = oldParent->addChild(std::move(owned));
            setStatus("Reparent addChild failed", 3.0);
            if (restored)
            {
                applyWorldMatrix(*restored, worldBefore);
                clearUiSelection();
                m_selected = restored;
            }
            else if (m_selected == node)
            {
                m_selected = nullptr;
            }
            break;
        }
        applyWorldMatrix(*attached, worldBefore);
        clearUiSelection();
        m_selected = attached;
        break;
    }
    default:
        break;
    }
}


namespace editor_detail
{

bool isBehaviourIdentifier(const std::string& name)
{
    if (name.empty() || name.size() > 63)
    {
        return false;
    }
    const unsigned char first = static_cast<unsigned char>(name[0]);
    if (!(std::isalpha(first) || name[0] == '_'))
    {
        return false;
    }
    for (const char c : name)
    {
        const unsigned char u = static_cast<unsigned char>(c);
        if (!(std::isalnum(u) || c == '_'))
        {
            return false;
        }
    }
    return name != "RegisterGameBehaviours";
}

std::string behaviourDisplayName(const std::string& typeId)
{
    std::string out;
    for (std::size_t i = 0; i < typeId.size(); ++i)
    {
        const unsigned char c = static_cast<unsigned char>(typeId[i]);
        if (i > 0 && std::isupper(c) && std::islower(static_cast<unsigned char>(typeId[i - 1])))
        {
            out.push_back(' ');
        }
        out.push_back(typeId[i]);
    }
    return out;
}

std::string cppQuote(const std::string& text)
{
    std::string out = "\"";
    for (const char c : text)
    {
        if (c == '\\' || c == '"')
        {
            out.push_back('\\');
        }
        out.push_back(c);
    }
    out.push_back('"');
    return out;
}

bool readWholeFile(const std::filesystem::path& path, std::string& text)
{
    std::ifstream in(path);
    if (!in)
    {
        return false;
    }
    text.assign(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
    return true;
}

bool writeWholeFile(const std::filesystem::path& path, const std::string& text)
{
    std::ofstream out(path, std::ios::trunc);
    if (!out)
    {
        return false;
    }
    out << text;
    return static_cast<bool>(out);
}

bool insertBeforeMarker(std::string& text, const char* marker, const std::string& block)
{
    const auto pos = text.find(marker);
    if (pos == std::string::npos)
    {
        return false;
    }
    text.insert(pos, block);
    return true;
}

bool pathsEquivalent(const std::filesystem::path& a, const std::filesystem::path& b)
{
    if (a.empty() || b.empty())
    {
        return false;
    }
    std::error_code ec;
    if (std::filesystem::equivalent(a, b, ec) && !ec)
    {
        return true;
    }
    std::filesystem::path left = std::filesystem::weakly_canonical(a, ec);
    if (ec)
    {
        left = a.lexically_normal();
    }
    std::filesystem::path right = std::filesystem::weakly_canonical(b, ec);
    if (ec)
    {
        right = b.lexically_normal();
    }
    return left == right;
}

const char* kBehaviourSourcesSkeleton =
    "set(MH_BEHAVIOUR_SOURCES\n"
    "    # <mh-behaviour-sources>\n"
    "    ${MH_PROJECT_DIR}/Behaviours/RegisterGameBehaviours.cpp\n"
    ")\n";

const char* kBehaviourRegisterSkeleton =
    "#include \"Behaviours/RegisterGameBehaviours.h\"\n"
    "\n"
    "// <mh-behaviour-includes>\n"
    "\n"
    "#include \"MostlyHarmless/BehaviourRegistry.h\"\n"
    "\n"
    "namespace\n"
    "{\n"
    "\n"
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
    "\n"
    "    // <mh-behaviour-register>\n"
    "}\n";

bool ensureBehaviourProjectFiles(const std::filesystem::path& project, std::string& error)
{
    if (project.empty())
    {
        error = "Open a project before compiling behaviours";
        return false;
    }
    const std::filesystem::path dir = project / "Behaviours";
    std::error_code ec;
    std::filesystem::create_directories(dir, ec);
    if (ec)
    {
        error = "Could not create " + pathToUtf8(dir);
        return false;
    }
    const std::filesystem::path cmakePath = dir / "sources.cmake";
    if (!std::filesystem::is_regular_file(cmakePath, ec))
    {
        if (!writeWholeFile(cmakePath, kBehaviourSourcesSkeleton))
        {
            error = "Could not write Behaviours/sources.cmake";
            return false;
        }
    }
    const std::filesystem::path registerPath = dir / "RegisterGameBehaviours.cpp";
    if (!std::filesystem::is_regular_file(registerPath, ec))
    {
        if (!writeWholeFile(registerPath, kBehaviourRegisterSkeleton))
        {
            error = "Could not write Behaviours/RegisterGameBehaviours.cpp";
            return false;
        }
    }
    return ensureBehaviourSolution(project, error);
}

} // namespace

std::filesystem::path Editor::engineRepoRoot()
{
    const auto find = [](std::filesystem::path dir) -> std::filesystem::path {
        std::error_code ec;
        for (int i = 0; i < 8 && !dir.empty(); ++i)
        {
            if (std::filesystem::is_regular_file(dir / "CMakePresets.json", ec) &&
                std::filesystem::is_regular_file(dir / "Game" / "CMakeLists.txt", ec))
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
    };

    std::filesystem::path start = scene().sourcePath();
    if (start.empty())
    {
        start = m_scenePath;
    }
    std::error_code ec;
    if (!start.empty() && start.is_relative())
    {
        start = std::filesystem::absolute(start, ec);
    }
    if (const std::filesystem::path fromScene = find(start.parent_path()); !fromScene.empty())
    {
        return fromScene;
    }
    return find(BehaviourModule::editorExecutableDirectory());
}

bool Editor::compileBehavioursForOpenProject(std::string& error)
{
    const std::filesystem::path project = mh::contentDir();
    if (!ensureBehaviourProjectFiles(project, error))
    {
        return false;
    }
    return m_behaviourModule.startCompile(engineRepoRoot(), project, error);
}

bool Editor::reloadBehavioursNow(std::string& error)
{
    error.clear();
    if (m_behaviourModule.compiling())
    {
        error = "already_compiling";
        return false;
    }
    const std::filesystem::path project = mh::contentDir();
    if (!ensureBehaviourProjectFiles(project, error))
    {
        if (error.empty() || error == "Open a project before compiling behaviours")
        {
            error = "no_behaviour_project";
        }
        return false;
    }
    if (!m_behaviourModule.compileNow(engineRepoRoot(), project, error))
    {
        if (error.empty())
        {
            error = "compile_failed";
        }
        else if (error == "Behaviours are already compiling")
        {
            error = "already_compiling";
        }
        else if (error == "The project has no Behaviours/sources.cmake")
        {
            error = "no_behaviour_project";
        }
        else if (error == "Could not start cmake. It needs to be on PATH.")
        {
            error = "cmake_not_found";
        }
        setStatus(error, 8.0);
        return false;
    }
    if (!pathsEquivalent(m_behaviourModule.compiledProject(), project))
    {
        error = "project_mismatch";
        setStatus(error, 6.0);
        return false;
    }
    if (!m_behaviourModule.stageReload(error))
    {
        if (error.empty())
        {
            error = "reload_failed";
        }
        setStatus(error, 6.0);
        return false;
    }
    if (!adoptCompiledBehaviours(error))
    {
        if (error.empty())
        {
            error = "reload_failed";
        }
        setStatus(error, 6.0);
        return false;
    }
    setStatus(error.empty() ? "Behaviours reloaded" : error, 6.0);
    return true;
}

std::filesystem::path Editor::behaviourSourceFile(const char* typeId, const char* extension)
{
    if (!typeId || !typeId[0] || !extension)
    {
        return {};
    }
    const std::filesystem::path project = mh::contentDir();
    if (project.empty())
    {
        return {};
    }
    return project / "Behaviours" / (std::string(typeId) + extension);
}

void Editor::openBehaviourSource(const char* typeId, const char* extension, bool fallbackOther)
{
    const char* label = (typeId && typeId[0]) ? typeId : "behaviour";
    std::filesystem::path path = behaviourSourceFile(typeId, extension);
    std::error_code ec;
    if (path.empty() || !std::filesystem::is_regular_file(path, ec))
    {
        if (fallbackOther && extension)
        {
            const char* other = (std::string(extension) == ".cpp") ? ".h" : ".cpp";
            const std::filesystem::path alternate = behaviourSourceFile(typeId, other);
            if (!alternate.empty() && std::filesystem::is_regular_file(alternate, ec))
            {
                path = alternate;
            }
        }
    }
    if (path.empty())
    {
        setStatus(std::string("Could not find Behaviours for ") + label, 4.0);
        return;
    }
    if (!std::filesystem::is_regular_file(path, ec))
    {
        setStatus(std::string("No source file for ") + label, 4.0);
        return;
    }
    if (!openPathInDefaultApp(path))
    {
        setStatus("Could not open " + path.filename().string(), 4.0);
    }
}

void Editor::revealBehaviourSource(const char* typeId)
{
    const char* label = (typeId && typeId[0]) ? typeId : "behaviour";
    std::error_code ec;
    std::filesystem::path path = behaviourSourceFile(typeId, ".cpp");
    if (path.empty() || !std::filesystem::is_regular_file(path, ec))
    {
        path = behaviourSourceFile(typeId, ".h");
    }
    if (path.empty())
    {
        setStatus(std::string("Could not find Behaviours for ") + label, 4.0);
        return;
    }
    if (!std::filesystem::is_regular_file(path, ec))
    {
        setStatus(std::string("No source file for ") + label, 4.0);
        return;
    }
    if (!revealPathInFileManager(path))
    {
        setStatus("Could not reveal " + path.filename().string(), 4.0);
    }
}

bool Editor::scaffoldBehaviourClass(const std::string& typeId, std::string& error)
{
    if (!isBehaviourIdentifier(typeId))
    {
        error = "Class name must be a C++ identifier";
        return false;
    }
    for (const mh::BehaviourDesc* desc : mh::BehaviourRegistry::instance().listTypes())
    {
        if (desc && desc->typeId && typeId == desc->typeId)
        {
            error = typeId + " is already registered. Rebuild if you just created it.";
            return false;
        }
    }

    const std::filesystem::path project = mh::contentDir();
    if (!mh::isProjectDirectory(project))
    {
        error = "Open a project before creating a behaviour";
        return false;
    }
    if (!ensureBehaviourProjectFiles(project, error))
    {
        return false;
    }
    const std::filesystem::path headerPath = project / "Behaviours" / (typeId + ".h");
    const std::filesystem::path sourcePath = project / "Behaviours" / (typeId + ".cpp");
    const std::filesystem::path cmakePath = project / "Behaviours" / "sources.cmake";
    const std::filesystem::path registerPath = project / "Behaviours" / "RegisterGameBehaviours.cpp";
    std::error_code ec;
    if (std::filesystem::exists(headerPath, ec) || std::filesystem::exists(sourcePath, ec))
    {
        error = typeId + " source already exists";
        return false;
    }

    std::string cmake;
    std::string registry;
    if (!readWholeFile(cmakePath, cmake) || !readWholeFile(registerPath, registry))
    {
        error = "Could not read Behaviours/sources.cmake or RegisterGameBehaviours.cpp";
        return false;
    }
    const std::string cmakeOriginal = cmake;
    const std::string registryOriginal = registry;
    const std::string display = behaviourDisplayName(typeId);

    const std::string cmakeBlock =
        "    ${MH_PROJECT_DIR}/Behaviours/" + typeId + ".h\n"
        "    ${MH_PROJECT_DIR}/Behaviours/" + typeId + ".cpp\n";
    const std::string includeBlock = "#include \"Behaviours/" + typeId + ".h\"\n";
    const std::string factoryBlock =
        "mh::Behaviour* create" + typeId + "(const mh::BehaviourCreateContext& ctx)\n"
        "{\n"
        "    (void)ctx;\n"
        "    return new " + typeId + "();\n"
        "}\n"
        "\n"
        "const mh::FieldDesc* k" + typeId + "Fields = nullptr;\n"
        "\n";
    const std::string registerBlock =
        "    {\n"
        "        mh::BehaviourDesc desc;\n"
        "        desc.typeId = " + cppQuote(typeId) + ";\n"
        "        desc.displayName = " + cppQuote(display) + ";\n"
        "        desc.create = create" + typeId + ";\n"
        "        desc.fields = k" + typeId + "Fields;\n"
        "        desc.fieldCount = 0;\n"
        "        mh::BehaviourRegistry::instance().registerType(desc);\n"
        "    }\n";

    if (!insertBeforeMarker(cmake, "    # <mh-behaviour-sources>", cmakeBlock) ||
        !insertBeforeMarker(registry, "// <mh-behaviour-includes>", includeBlock) ||
        !insertBeforeMarker(registry, "// <mh-behaviour-factories>", factoryBlock) ||
        !insertBeforeMarker(registry, "    // <mh-behaviour-register>", registerBlock))
    {
        error = "Behaviour scaffold markers are missing from sources.cmake or RegisterGameBehaviours.cpp";
        return false;
    }

    const std::string headerText =
        "#pragma once\n"
        "\n"
        "#include \"MostlyHarmless/Behaviour.h\"\n"
        "\n"
        "class " + typeId + " : public mh::Behaviour\n"
        "{\n"
        "public:\n"
        "    void onUpdate(float dt) override;\n"
        "};\n";
    const std::string sourceText =
        "#include \"Behaviours/" + typeId + ".h\"\n"
        "\n"
        "void " + typeId + "::onUpdate(float dt)\n"
        "{\n"
        "    (void)dt;\n"
        "}\n";

    bool wroteHeader = writeWholeFile(headerPath, headerText);
    bool wroteSource = wroteHeader && writeWholeFile(sourcePath, sourceText);
    bool wroteCmake = wroteSource && writeWholeFile(cmakePath, cmake);
    bool wroteRegistry = wroteCmake && writeWholeFile(registerPath, registry);
    if (!wroteRegistry)
    {
        if (wroteCmake)
        {
            writeWholeFile(cmakePath, cmakeOriginal);
        }
        if (wroteSource || wroteHeader)
        {
            std::filesystem::remove(sourcePath, ec);
            std::filesystem::remove(headerPath, ec);
        }
        if (wroteCmake && !wroteRegistry)
        {
            writeWholeFile(registerPath, registryOriginal);
        }
        error = "Could not write the behaviour class";
        return false;
    }
    return true;
}

bool Editor::adoptCompiledBehaviours(std::string& error)
{
    struct Snapshot
    {
        mh::Node* node = nullptr;
        std::string typeId;
        nlohmann::json entry;
    };
    std::vector<Snapshot> snapshots;
    const auto collect = [this, &snapshots](auto&& self, mh::Node& node) -> void {
        for (mh::Behaviour* behaviour : m_behaviours.behavioursForNode(&node))
        {
            if (!behaviour)
            {
                continue;
            }
            Snapshot snap;
            snap.node = &node;
            snap.typeId = behaviour->typeId();
            snap.entry = behaviour->sourceJson().is_object() ? behaviour->sourceJson() : nlohmann::json::object();
            snap.entry["type"] = snap.typeId;
            if (const mh::BehaviourDesc* desc = mh::BehaviourRegistry::instance().find(snap.typeId.c_str()))
            {
                const nlohmann::json fields = mh::BehaviourRegistry::writeFields(*behaviour, *desc);
                for (auto it = fields.begin(); it != fields.end(); ++it)
                {
                    snap.entry[it.key()] = it.value();
                }
            }
            snapshots.push_back(std::move(snap));
        }
        for (const auto& child : node.children())
        {
            if (child)
            {
                self(self, *child);
            }
        }
    };
    collect(collect, scene().root());

    m_behaviours.clear();
    mh::BehaviourRegistry::instance().clear();
    std::string commitError;
    const bool committed = m_behaviourModule.commitReload(commitError);
    // What the scene worked out about each prefab was with the behaviours as they were: a
    // field one of them has now is not a change made to an instance (Scene::prefabNoise).
    scene().clearPrefabCatalog();

    mh::BehaviourCreateContext ctx = scene().behaviourCreateContext();
    ctx.input = &input;
    ctx.scene = &scene();
    int restored = 0;
    for (const Snapshot& snap : snapshots)
    {
        if (!snap.node || snap.typeId.empty())
        {
            continue;
        }
        if (!committed || !mh::BehaviourRegistry::instance().find(snap.typeId.c_str()) ||
            !m_behaviours.addFromRegistry(snap.typeId.c_str(), snap.node, ctx, snap.entry))
        {
            snap.node->addUnknownBehaviour(snap.entry);
            continue;
        }
        ++restored;
    }
    if (!committed)
    {
        error = commitError.empty() ? "Behaviour DLL reload failed" : commitError;
        return false;
    }
    const auto promote = [this, &ctx, &restored](auto&& self, mh::Node& node) -> void {
        const std::vector<nlohmann::json> pending = node.unknownBehaviours();
        if (!pending.empty())
        {
            node.clearUnknownBehaviours();
            for (const nlohmann::json& entry : pending)
            {
                const std::string typeId = entry.value("type", "");
                if (!typeId.empty() && mh::BehaviourRegistry::instance().find(typeId.c_str()) &&
                    m_behaviours.addFromRegistry(typeId.c_str(), &node, ctx, entry))
                {
                    ++restored;
                    continue;
                }
                node.addUnknownBehaviour(entry);
            }
        }
        // onStart can add siblings and reallocate this child list. Keep the Node
        // addresses from before that, or the next step walks a freed entry.
        std::vector<mh::Node*> children;
        children.reserve(node.children().size());
        for (const auto& child : node.children())
        {
            if (child)
            {
                children.push_back(child.get());
            }
        }
        for (mh::Node* child : children)
        {
            self(self, *child);
        }
    };
    promote(promote, scene().root());
    error = "Behaviours reloaded (" + std::to_string(restored) + " attached)";
    return true;
}

void Editor::pollBehaviourReload()
{
    std::string detail;
    const BehaviourModule::CompileEvent event = m_behaviourModule.poll(detail);
    if (event == BehaviourModule::CompileEvent::Failed)
    {
        setStatus(detail.empty() ? "Behaviour compile failed" : detail, 8.0);
        return;
    }
    if (event != BehaviourModule::CompileEvent::Succeeded)
    {
        return;
    }
    if (!pathsEquivalent(m_behaviourModule.compiledProject(), mh::contentDir()))
    {
        std::string compileError;
        if (compileBehavioursForOpenProject(compileError))
        {
            setStatus("Compiling behaviours for " + pathToUtf8(mh::contentDir().filename()) + "...", 8.0);
        }
        else
        {
            setStatus(compileError.empty() ? "Could not compile behaviours" : compileError, 6.0);
        }
        return;
    }
    std::string error;
    if (!m_behaviourModule.stageReload(error))
    {
        setStatus(error.empty() ? "Could not load the new behaviour DLL" : error, 6.0);
        return;
    }
    adoptCompiledBehaviours(error);
    setStatus(error.empty() ? "Behaviours reloaded" : error, 6.0);
}

void Editor::drawBehaviourLibrary()
{
    ImGui::Begin("Behaviours");
    if (ImGui::Button("New..."))
    {
        m_newBehaviourName[0] = '\0';
        m_openNewBehaviourPopup = true;
    }
    ImGui::SameLine();
    ImGui::BeginDisabled(m_behaviourModule.compiling());
    if (ImGui::Button("Reload"))
    {
        std::string compileError;
        if (compileBehavioursForOpenProject(compileError))
        {
            setStatus("Compiling behaviours...", 8.0);
        }
        else
        {
            setStatus(compileError.empty() ? "Could not compile behaviours" : compileError, 6.0);
        }
    }
    ImGui::EndDisabled();
    ImGui::SameLine();
    if (m_behaviourModule.compiling())
    {
        ImGui::TextDisabled("Compiling...");
    }
    else
    {
        ImGui::TextDisabled("Double-click opens source. Session scripts in project.json start with the game.");
    }

    if (m_openNewBehaviourPopup)
    {
        ImGui::OpenPopup("New Behaviour Class");
        m_openNewBehaviourPopup = false;
    }
    if (ImGui::BeginPopupModal("New Behaviour Class", nullptr, ImGuiWindowFlags_AlwaysAutoResize))
    {
        ImGui::InputText("Class", m_newBehaviourName, sizeof(m_newBehaviourName));
        const std::string typeId = m_newBehaviourName;
        std::string nameError;
        const bool nameOk = isBehaviourIdentifier(typeId);
        if (!typeId.empty() && !nameOk)
        {
            nameError = "Use a C++ identifier (letters, digits, underscore).";
        }
        ImGui::BeginDisabled(!nameOk);
        if (ImGui::Button("Create", ImVec2(120, 0)))
        {
            std::string error;
            if (scaffoldBehaviourClass(typeId, error))
            {
                openPathInDefaultApp(behaviourSourceFile(typeId.c_str(), ".cpp"));
                std::string compileError;
                if (compileBehavioursForOpenProject(compileError))
                {
                    setStatus("Compiling " + typeId + "...", 8.0);
                }
                else
                {
                    setStatus(compileError.empty() ? "Could not compile behaviours" : compileError, 6.0);
                }
                m_newBehaviourName[0] = '\0';
                ImGui::CloseCurrentPopup();
            }
            else
            {
                setStatus(error.empty() ? "Could not create behaviour class" : error, 5.0);
            }
        }
        ImGui::EndDisabled();
        ImGui::SameLine();
        if (ImGui::Button("Cancel", ImVec2(120, 0)))
        {
            ImGui::CloseCurrentPopup();
        }
        if (!nameError.empty())
        {
            ImGui::TextWrapped("%s", nameError.c_str());
        }
        ImGui::EndPopup();
    }

    struct BehaviourRow
    {
        std::string typeId;
        std::string displayName;
        bool registered = false;
        bool sessionOnly = false;
    };
    std::vector<BehaviourRow> rows;
    std::vector<std::string> registeredIds;
    for (const mh::BehaviourDesc* desc : mh::BehaviourRegistry::instance().listTypes())
    {
        if (!desc || !desc->typeId || !desc->typeId[0])
        {
            continue;
        }
        BehaviourRow row;
        row.typeId = desc->typeId;
        row.displayName = (desc->displayName && desc->displayName[0]) ? desc->displayName : desc->typeId;
        row.registered = true;
        row.sessionOnly = desc->sessionOnly;
        registeredIds.push_back(row.typeId);
        rows.push_back(std::move(row));
    }

    std::error_code ec;
    const std::filesystem::path behaviourDir = mh::contentDir() / "Behaviours";
    if (std::filesystem::is_directory(behaviourDir, ec))
    {
        std::vector<BehaviourRow> pending;
        for (const auto& entry : std::filesystem::directory_iterator(behaviourDir, ec))
        {
            if (!entry.is_regular_file(ec) || entry.path().extension() != ".h")
            {
                continue;
            }
            const std::string stem = entry.path().stem().string();
            if (!isBehaviourIdentifier(stem))
            {
                continue;
            }
            if (std::find(registeredIds.begin(), registeredIds.end(), stem) != registeredIds.end())
            {
                continue;
            }
            BehaviourRow row;
            row.typeId = stem;
            row.displayName = behaviourDisplayName(stem);
            pending.push_back(std::move(row));
        }
        rows.insert(rows.end(), pending.begin(), pending.end());
    }
    std::sort(rows.begin(), rows.end(), [](const BehaviourRow& a, const BehaviourRow& b) {
        const std::string aKey = foldAscii(a.displayName.empty() ? a.typeId : a.displayName);
        const std::string bKey = foldAscii(b.displayName.empty() ? b.typeId : b.displayName);
        if (aKey != bKey)
        {
            return aKey < bKey;
        }
        return foldAscii(a.typeId) < foldAscii(b.typeId);
    });

    if (rows.empty())
    {
        ImGui::TextUnformatted("No behaviour types.");
    }
    for (const BehaviourRow& row : rows)
    {
        const char* pending = m_behaviourModule.compiling() ? "    (compiling)" : "    (not loaded)";
        const bool sessionRunning = row.sessionOnly
            && std::find(
                   m_library.sessionScripts().begin(),
                   m_library.sessionScripts().end(),
                   row.typeId)
                != m_library.sessionScripts().end();
        const std::string label = !row.registered ? (row.displayName + "    " + row.typeId + pending)
                                  : row.sessionOnly
                ? (row.displayName + "    " + row.typeId + (sessionRunning ? "    session, running" : "    session"))
                : (row.displayName + "    " + row.typeId);
        ImGui::PushID(row.typeId.c_str());
        ImGui::Selectable(label.c_str(), false, ImGuiSelectableFlags_AllowDoubleClick);
        if (ImGui::IsItemHovered() && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left))
        {
            openBehaviourSource(row.typeId.c_str(), ".cpp", true);
        }
        if (ImGui::BeginPopupContextItem())
        {
            if (ImGui::MenuItem("Open .cpp"))
            {
                openBehaviourSource(row.typeId.c_str(), ".cpp", false);
            }
            if (ImGui::MenuItem("Open .h"))
            {
                openBehaviourSource(row.typeId.c_str(), ".h", false);
            }
            if (ImGui::MenuItem("Reveal in Explorer"))
            {
                revealBehaviourSource(row.typeId.c_str());
            }
            ImGui::Separator();
            if (row.registered && row.sessionOnly)
            {
                if (ImGui::MenuItem("Run with the game", nullptr, sessionRunning))
                {
                    std::vector<std::string> next = m_library.sessionScripts();
                    const auto it = std::find(next.begin(), next.end(), row.typeId);
                    if (it == next.end())
                    {
                        next.push_back(row.typeId);
                    }
                    else
                    {
                        next.erase(it);
                    }
                    if (!m_library.setSessionScripts(std::move(next)))
                    {
                        setStatus("Failed to update project.json", 4.0);
                    }
                    else
                    {
                        setStatus("Session scripts saved", 2.5);
                    }
                }
            }
            if (row.registered && !row.sessionOnly)
            {
                if (ImGui::MenuItem("Add to selected node"))
                {
                    queueCreateBehaviour(row.typeId.c_str());
                }
            }
            else
            {
                ImGui::BeginDisabled();
                ImGui::MenuItem("Add to selected node");
                ImGui::EndDisabled();
            }
            ImGui::EndPopup();
        }
        ImGui::PopID();
    }
    ImGui::End();
}

void Editor::setStatus(std::string text, double seconds)
{
    m_saveStatus = std::move(text);
    m_saveStatusUntil = ImGui::GetTime() + seconds;
}

void Editor::drawLibraryAssetInspector()
{
    if (m_selectedLibrary < 0 || m_selectedLibrary >= static_cast<int>(m_library.assets().size()))
    {
        return;
    }
    const LibraryAsset& asset = m_library.assets()[static_cast<std::size_t>(m_selectedLibrary)];
    if (asset.type == "material")
    {
        // What the library holds of it, to read.
        if (!drawElementTitleBar("Material", false).open)
        {
            return;
        }
        ImGui::Text("Id: %s", asset.id.c_str());
        ImGui::Text("Type: %s", asset.type.c_str());
        ImGui::Text("Shader: %s", asset.shader.empty() ? "gbuffer" : asset.shader.c_str());
        if (asset.textures.empty())
        {
            ImGui::TextDisabled("No textures");
        }
        for (const auto& [slot, textureFile] : asset.textures)
        {
            ImGui::TextWrapped("%s: %s", slot.c_str(), textureFile.c_str());
        }
        ImGui::ColorButton(
            "Colour##libraryMaterial",
            ImVec4(asset.albedoColor[0], asset.albedoColor[1], asset.albedoColor[2], 1.f),
            ImGuiColorEditFlags_NoAlpha | ImGuiColorEditFlags_NoDragDrop);
        ImGui::SameLine();
        ImGui::TextUnformatted("Colour");
        if (asset.emissiveIntensity > 0.f)
        {
            ImGui::ColorButton(
                "Emission##libraryMaterial",
                ImVec4(asset.emissiveColor[0], asset.emissiveColor[1], asset.emissiveColor[2], 1.f),
                ImGuiColorEditFlags_NoAlpha | ImGuiColorEditFlags_NoDragDrop);
            ImGui::SameLine();
            ImGui::Text("Emission x %.2f", asset.emissiveIntensity);
        }
        ImGui::Text("Metallic: %.2f   Roughness: %.2f", asset.metallic, asset.roughness);
        if (asset.transparent)
        {
            ImGui::Text("Transparent, opacity %.2f", asset.opacity);
        }
        if (asset.cutout)
        {
            ImGui::Text("Cutout, below %.2f", asset.alphaCutoff);
        }
        if (asset.doubleSided)
        {
            ImGui::TextUnformatted("Double-sided");
        }
        ImGui::TextDisabled("Delete removes it when no node, mesh or prefab uses it.");
        return;
    }
    const bool isMesh = asset.type == "mesh";
    const bool isAudio = asset.type == "audio";
    const std::string id = asset.id;
    const std::string file = asset.file;
    const std::string source = asset.source;
    const std::string axis = asset.axis;
    const std::string materialId = asset.materialId;
    const std::string colorSpace = asset.colorSpace;
    const int nodeCount = static_cast<int>(asset.parts.size());
    const float storedScale = asset.importScale > 0.f ? asset.importScale : 1.f;
    const char* title = isMesh ? "Mesh" : (isAudio ? "Audio" : "Texture");

    if (!drawElementTitleBar(title, false).open)
    {
        return;
    }
    ImGui::Text("Id: %s", id.c_str());
    ImGui::Text("Type: %s", asset.type.c_str());
    ImGui::TextWrapped("File: %s", file.empty() ? "(none)" : file.c_str());
    if (source.empty())
    {
        ImGui::TextDisabled("Source: No source file; this asset is cooked only");
    }
    else
    {
        ImGui::TextWrapped("Source: %s", source.c_str());
    }
    if (isMesh)
    {
        ImGui::Text("Axis: %s", axis.empty() ? "yup" : axis.c_str());
        ImGui::Text("Material: %s", materialId.empty() ? "(none)" : materialId.c_str());
        if (nodeCount > 0)
        {
            ImGui::Text("Nodes: %d", nodeCount);
            ImGui::TextDisabled("Add to Scene places the whole node tree.");
        }
        ImGui::TextDisabled("Scale is baked into the mesh on reimport. Then set the node scale back to 1 and refit the collider.");
        if (m_importScaleEditId != id)
        {
            m_importScaleEditId = id;
            m_importScaleEdit = storedScale;
        }
        const bool canBake = !source.empty() && !m_prefabEdit;
        ImGui::BeginDisabled(!canBake);
        ImGui::DragFloat("Scale", &m_importScaleEdit, 0.001f, 1.0e-6f, 1000.f, "%.4f");
        const bool scaleCommitted = ImGui::IsItemDeactivatedAfterEdit();
        bool bakedNow = false;
        if (ImGui::Button("Fit scale"))
        {
            float maxAbs = 0.f;
            const mh::Mesh* cooked = scene().mesh(id);
            std::unique_ptr<mh::Asset> loaded;
            if (!cooked || cooked->vertexCount() == 0)
            {
                std::filesystem::path meshPath = pathFromUtf8(file);
                if (meshPath.is_relative())
                {
                    meshPath = scene().sourcePath().parent_path() / meshPath;
                }
                loaded = mh::Asset::load(meshPath);
                cooked = loaded ? loaded->mesh() : nullptr;
            }
            if (cooked && cooked->vertices())
            {
                for (std::uint32_t i = 0; i < cooked->vertexCount(); ++i)
                {
                    const mh::vector3& position = cooked->vertices()[i].position;
                    maxAbs = std::max(maxAbs, std::fabs(position.x));
                    maxAbs = std::max(maxAbs, std::fabs(position.y));
                    maxAbs = std::max(maxAbs, std::fabs(position.z));
                }
            }
            const float baked = storedScale > 0.f ? storedScale : 1.f;
            if (!(maxAbs > 0.f))
            {
                setStatus("Could not read the cooked mesh", 3.0);
            }
            else
            {
                const float fitted = reasonableImportScale(maxAbs / baked);
                if (std::fabs(fitted - baked) <= 1.0e-6f)
                {
                    setStatus("Scale already fits", 2.0);
                }
                else if (LibraryAsset* live = m_library.findOfType(id, "mesh"))
                {
                    live->importScale = fitted;
                    m_importScaleEdit = fitted;
                    m_library.save();
                    refreshImportedMesh(id);
                    bakedNow = true;
                }
            }
        }
        ImGui::SameLine();
        if (ImGui::Button("Reimport"))
        {
            if (LibraryAsset* live = m_library.findOfType(id, "mesh"))
            {
                live->importScale = m_importScaleEdit > 0.f ? m_importScaleEdit : 1.f;
            }
            m_library.save();
            refreshImportedMesh(id);
            bakedNow = true;
        }
        ImGui::EndDisabled();
        if (scaleCommitted && canBake && !bakedNow)
        {
            if (LibraryAsset* live = m_library.findOfType(id, "mesh"))
            {
                live->importScale = m_importScaleEdit > 0.f ? m_importScaleEdit : 1.f;
            }
            m_library.save();
            refreshImportedMesh(id);
            bakedNow = true;
        }
        if (bakedNow)
        {
            if (const LibraryAsset* live = m_library.findOfType(id, "mesh"))
            {
                m_importScaleEdit = live->importScale > 0.f ? live->importScale : 1.f;
            }
        }
        // The vertex colours of the source file, which every style multiplies the albedo by.
        // Off cooks the mesh without them: a model made for another engine may keep masks
        // there, and comes out dark with them.
        bool keepColours = true;
        if (const LibraryAsset* live = m_library.findOfType(id, "mesh"))
        {
            keepColours = live->vertexColors;
        }
        ImGui::BeginDisabled(!canBake);
        if (ImGui::Checkbox("Vertex colours", &keepColours))
        {
            if (LibraryAsset* live = m_library.findOfType(id, "mesh"))
            {
                live->vertexColors = keepColours;
            }
            m_library.save();
            refreshImportedMesh(id);
        }
        ImGui::EndDisabled();
        if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
        {
            ImGui::SetTooltip("Off cooks the mesh without the vertex colours of its file.\nEvery style multiplies the albedo by them.");
        }
        // A virtualized form beside the mesh, cut into clusters with levels of detail.
        bool virtualized = false;
        if (const LibraryAsset* live = m_library.findOfType(id, "mesh"))
        {
            virtualized = live->virtualGeometry;
        }
        ImGui::BeginDisabled(nodeCount > 0 || m_prefabEdit);
        if (ImGui::Checkbox("Virtualized geometry", &virtualized))
        {
            nlohmann::json cooked;
            std::string why;
            setMeshVirtual(id, virtualized, cooked, why);
        }
        ImGui::EndDisabled();
        if (nodeCount > 0)
        {
            ImGui::TextDisabled("A mesh with a skin cannot be virtualized.");
        }
    }
    else if (isAudio)
    {
        if (ImGui::Button("Play"))
        {
            if (file.empty() || !mh::audio::playOneShot(file))
            {
                setStatus(file.empty() ? "Could not play clip" : "Could not play " + file, 3.0);
            }
        }
        ImGui::SameLine();
        const bool canReimport = !source.empty() && !m_prefabEdit;
        ImGui::BeginDisabled(!canReimport);
        if (ImGui::Button("Reimport"))
        {
            refreshImportedAudio(id);
        }
        ImGui::EndDisabled();
    }
    else
    {
        ImGui::Text("Color space: %s", colorSpace.empty() ? "srgb" : colorSpace.c_str());
        const bool canReimport = !source.empty() && !m_prefabEdit;
        ImGui::BeginDisabled(!canReimport);
        if (ImGui::Button("Reimport"))
        {
            refreshImportedTexture(id);
        }
        ImGui::EndDisabled();
    }
}

void Editor::drawLibrarySelectionPreview()
{
    const bool valid =
        m_selectedLibrary >= 0 && m_selectedLibrary < static_cast<int>(m_library.assets().size());
    const LibraryAsset* asset =
        valid ? &m_library.assets()[static_cast<std::size_t>(m_selectedLibrary)] : nullptr;
    if (!asset || !isLibraryBrowserType(asset->type))
    {
        m_libraryPreviewMeshId.clear();
        return;
    }

    const std::string type = asset->type;
    const std::string id = asset->id;
    const std::string file = asset->file;
    const std::string source = asset->source;
    const std::string colorSpace = asset->colorSpace;
    if (type == "mesh")
    {
        m_libraryPreviewMeshId = id;
    }
    else
    {
        m_libraryPreviewMeshId.clear();
    }

    float side = ImGui::GetContentRegionAvail().x;
    if (side > 180.f)
    {
        side = 180.f;
    }
    if (side < 72.f)
    {
        side = 72.f;
    }

    if (type == "texture")
    {
        std::filesystem::path path = pathFromUtf8(file);
        if (!file.empty() && path.is_relative())
        {
            path = scene().sourcePath().parent_path() / path;
        }
        const LibraryThumbView thumb = file.empty()
                                           ? LibraryThumbView{}
                                           : libraryTextureThumb(file, path, colorSpaceFromJsonId(colorSpace));
        if (thumb.texture != 0)
        {
            float drawW = side;
            float drawH = side;
            if (thumb.width > 0 && thumb.height > 0)
            {
                const float aspect = static_cast<float>(thumb.width) / static_cast<float>(thumb.height);
                if (aspect >= 1.f)
                {
                    drawH = std::max(1.f, side / aspect);
                }
                else
                {
                    drawW = std::max(1.f, side * aspect);
                }
            }
            // An image read from a file has its top row first, and so has its texture:
            // drawn as it is. What the renderer drew (the mesh preview below) is the other
            // way up, and is turned over.
            ImGui::Image(
                static_cast<ImTextureID>(thumb.texture),
                ImVec2(drawW, drawH),
                ImVec2(0.f, 0.f),
                ImVec2(1.f, 1.f));
        }
        else
        {
            ImGui::TextDisabled("No image preview");
        }
    }
    else if (type == "audio")
    {
        ensureHelperIconTextures();
        if (g_helperIconTex[1] != 0)
        {
            ImGui::Image(static_cast<ImTextureID>(g_helperIconTex[1]), ImVec2(48.f, 48.f));
        }
        if (ImGui::Button("Play##libraryPreview"))
        {
            if (file.empty() || !mh::audio::playOneShot(file))
            {
                setStatus(file.empty() ? "Could not play clip" : "Could not play " + file, 3.0);
            }
        }
    }
    else if (!m_animPreview)
    {
        ensureLibraryPreviewMeshes(*asset, scene().sourcePath().parent_path());
        const bool ready = g_libraryPreviewLoadedId == id && !g_libraryPreviewAssets.empty();
        if (ready)
        {
            ImGui::InvisibleButton("##libraryMeshPreview", ImVec2(side, side));
            const ImVec2 previewMin = ImGui::GetItemRectMin();
            const ImVec2 previewMax = ImGui::GetItemRectMax();
            const std::uint64_t previewTex = renderer().ensureMeshPreviewTexture();
            if (previewTex != 0)
            {
                ImGui::GetWindowDrawList()->AddImage(
                    static_cast<ImTextureID>(previewTex),
                    previewMin,
                    previewMax,
                    ImVec2(0.f, 1.f),
                    ImVec2(1.f, 0.f));
            }
            if (ImGui::IsItemActive())
            {
                m_libraryPreviewYaw += ImGui::GetIO().MouseDelta.x * 0.45f;
                m_libraryPreviewPitch = std::clamp(
                    m_libraryPreviewPitch - ImGui::GetIO().MouseDelta.y * 0.45f, -80.f, 80.f);
            }
            if (ImGui::IsItemHovered())
            {
                ImGui::SetTooltip("Drag to turn the preview.");
            }
        }
        else
        {
            ImGui::TextDisabled("Could not read the mesh");
        }
    }
    else
    {
        ImGui::TextDisabled("Mesh preview is in the Animator inspector.");
    }

    if (!file.empty())
    {
        ImGui::TextWrapped("%s", file.c_str());
    }
    if (source.empty())
    {
        ImGui::TextDisabled("No source file; this asset is cooked only");
    }
    else
    {
        ImGui::TextDisabled("%s", source.c_str());
    }
}

void Editor::drawAssetLibrary()
{
    ImGui::Begin("Asset Library");
    if (m_focusAssetLibrary)
    {
        ImGui::SetWindowFocus();
        m_focusAssetLibrary = false;
    }
    // What the list shows and Delete takes: what is imported, and the materials.
    const auto listedType = [](const std::string& type) {
        return isLibraryBrowserType(type) || type == "material";
    };
    if (m_openDeleteAssetPopup)
    {
        const bool assetSelected =
            m_selectedLibrary >= 0 && m_selectedLibrary < static_cast<int>(m_library.assets().size())
            && listedType(m_library.assets()[static_cast<std::size_t>(m_selectedLibrary)].type);
        if (assetSelected)
        {
            ImGui::OpenPopup("Delete Asset");
            m_openDeleteAssetPopup = false;
        }
    }
    if (m_openRenameAssetPopup)
    {
        const bool assetSelected =
            m_selectedLibrary >= 0 && m_selectedLibrary < static_cast<int>(m_library.assets().size())
            && isLibraryBrowserType(m_library.assets()[static_cast<std::size_t>(m_selectedLibrary)].type);
        if (assetSelected)
        {
            ImGui::OpenPopup("Rename Asset");
            m_openRenameAssetPopup = false;
        }
    }
    bool meshSelection = false;
    bool rowSelection = false;
    bool deletableSelection = false;
    bool canReimport = false;
    if (m_selectedLibrary >= 0 && m_selectedLibrary < static_cast<int>(m_library.assets().size()))
    {
        const LibraryAsset& selected = m_library.assets()[static_cast<std::size_t>(m_selectedLibrary)];
        meshSelection = selected.type == "mesh";
        rowSelection = isLibraryBrowserType(selected.type);
        deletableSelection = listedType(selected.type);
        canReimport = rowSelection && !selected.source.empty() && !m_prefabEdit;
    }
    ImGui::BeginDisabled(m_prefabEdit);
    if (ImGui::Button("Import Mesh..."))
    {
        importModel();
    }
    ImGui::SameLine();
    if (ImGui::Button("Import Texture..."))
    {
        importTexture();
    }
    ImGui::SameLine();
    if (ImGui::Button("Import Audio..."))
    {
        importAudio();
    }
    ImGui::SameLine();
    if (ImGui::Button("Import Video..."))
    {
        importVideo();
    }
    ImGui::EndDisabled();
    ImGui::BeginDisabled(!meshSelection || m_prefabEdit);
    if (ImGui::Button("Add to Scene"))
    {
        addLibraryAssetToScene();
    }
    ImGui::EndDisabled();
    ImGui::SameLine();
    ImGui::BeginDisabled(!canReimport);
    if (ImGui::Button("Reimport"))
    {
        reimportSelectedLibraryAsset();
    }
    ImGui::EndDisabled();
    ImGui::SameLine();
    ImGui::BeginDisabled(!rowSelection || m_prefabEdit);
    if (ImGui::Button("Rename...##library"))
    {
        beginRenameSelectedLibraryAsset();
    }
    ImGui::EndDisabled();
    ImGui::SameLine();
    ImGui::BeginDisabled(!deletableSelection || m_prefabEdit);
    if (ImGui::Button("Delete##library"))
    {
        m_openDeleteAssetPopup = true;
    }
    ImGui::EndDisabled();

    if (rowSelection && !m_prefabEdit
        && ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows)
        && !ImGui::GetIO().WantTextInput && ImGui::IsKeyPressed(ImGuiKey_F2, false))
    {
        beginRenameSelectedLibraryAsset();
    }

    if (ImGui::BeginPopupModal("Delete Asset", nullptr, ImGuiWindowFlags_AlwaysAutoResize))
    {
        const bool valid =
            m_selectedLibrary >= 0 && m_selectedLibrary < static_cast<int>(m_library.assets().size())
            && listedType(m_library.assets()[static_cast<std::size_t>(m_selectedLibrary)].type);
        const LibraryAsset* selected =
            valid ? &m_library.assets()[static_cast<std::size_t>(m_selectedLibrary)] : nullptr;
        const std::string id = selected ? selected->id : "";
        ImGui::Text("Remove '%s' from the project?", id.c_str());
        if (selected && selected->type == "mesh" && scene().hasAsset(id))
        {
            ImGui::TextUnformatted("It is in the open scene. Objects using it will drop the mesh/material.");
        }
        if (selected && selected->type == "material")
        {
            ImGui::TextUnformatted("A material that a node, a mesh or a prefab uses stays: the status line says who.");
        }
        ImGui::TextUnformatted("Files on disk are kept.");
        if (ImGui::Button("Delete##confirm"))
        {
            deleteSelectedLibraryAsset();
            ImGui::CloseCurrentPopup();
        }
        ImGui::SameLine();
        if (ImGui::Button("Cancel"))
        {
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndPopup();
    }
    if (ImGui::BeginPopupModal("Rename Asset", nullptr, ImGuiWindowFlags_AlwaysAutoResize))
    {
        ImGui::TextUnformatted("New id:");
        ImGui::SetNextItemWidth(280.f);
        if (ImGui::IsWindowAppearing())
        {
            ImGui::SetKeyboardFocusHere();
        }
        const bool enter = ImGui::InputText(
            "##renameAssetId",
            m_renameAssetId,
            sizeof(m_renameAssetId),
            ImGuiInputTextFlags_EnterReturnsTrue | ImGuiInputTextFlags_AutoSelectAll);
        if (ImGui::Button("Rename##confirm") || enter)
        {
            if (renameSelectedLibraryAsset())
            {
                ImGui::CloseCurrentPopup();
            }
        }
        ImGui::SameLine();
        if (ImGui::Button("Cancel##rename"))
        {
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndPopup();
    }
    ImGui::Separator();
    if (m_libraryTypeFilter < 0 || m_libraryTypeFilter > 4)
    {
        m_libraryTypeFilter = 0;
    }
    const float typeWidth = 120.f;
    float nameWidth = ImGui::GetContentRegionAvail().x - typeWidth - ImGui::GetStyle().ItemSpacing.x;
    if (nameWidth < 40.f)
    {
        nameWidth = -1.f;
    }
    ImGui::SetNextItemWidth(nameWidth);
    ImGui::InputTextWithHint("##libraryName", "Filter by name...", m_libraryNameFilter, sizeof(m_libraryNameFilter));
    if (nameWidth > 0.f)
    {
        ImGui::SameLine();
    }
    ImGui::SetNextItemWidth(typeWidth);
    ImGui::Combo("##libraryType", &m_libraryTypeFilter, "All\0Mesh\0Texture\0Audio\0Material\0");
    ImGui::Separator();
    drawLibrarySelectionPreview();
    ImGui::Separator();

    const char* typeWant = nullptr;
    if (m_libraryTypeFilter == 1)
    {
        typeWant = "mesh";
    }
    else if (m_libraryTypeFilter == 2)
    {
        typeWant = "texture";
    }
    else if (m_libraryTypeFilter == 3)
    {
        typeWant = "audio";
    }
    else if (m_libraryTypeFilter == 4)
    {
        typeWant = "material";
    }
    const std::string nameFilter = asciiLower(m_libraryNameFilter);
    bool anyBrowser = false;
    struct ListedAsset
    {
        int index = 0;
        std::string key;
    };
    std::vector<ListedAsset> listed;
    listed.reserve(m_library.assets().size());
    for (int i = 0; i < static_cast<int>(m_library.assets().size()); ++i)
    {
        const LibraryAsset& asset = m_library.assets()[static_cast<std::size_t>(i)];
        if (!listedType(asset.type))
        {
            continue;
        }
        anyBrowser = true;
        if (typeWant && asset.type != typeWant)
        {
            continue;
        }
        if (!nameFilter.empty())
        {
            const std::string hay = asciiLower(asset.id + " " + asset.name);
            if (hay.find(nameFilter) == std::string::npos)
            {
                continue;
            }
        }
        listed.push_back({i, asciiLower(asset.id)});
    }
    std::stable_sort(listed.begin(), listed.end(), [](const ListedAsset& a, const ListedAsset& b) {
        if (a.key != b.key)
        {
            return a.key < b.key;
        }
        return a.index < b.index;
    });

    if (listed.empty())
    {
        ImGui::TextUnformatted(anyBrowser ? "No assets match the filter." : "No assets.");
    }
    else
    {
        // False while the panel is collapsed or is a tab behind another: its rows are still
        // inside its clip rectangle then, and none of them is in view.
        const bool listShown = ImGui::BeginChild("##assetLibraryList", ImVec2(0.f, 0.f), false);
        ensureHelperIconTextures();
        // The picture of a texture reads its whole image, and a project can list thousands:
        // only the rows in view get one, and new ones take a few milliseconds of each frame
        // (one at least, however long it takes to read).
        constexpr double kPictureSeconds = 0.008;
        double pictureSeconds = 0.0;
        for (const ListedAsset& row : listed)
        {
            const int i = row.index;
            const LibraryAsset& asset = m_library.assets()[static_cast<std::size_t>(i)];
            const bool isMesh = asset.type == "mesh";
            const bool isAudio = asset.type == "audio";
            const bool isMaterial = asset.type == "material";
            const bool hasSource = !asset.source.empty();
            std::string label = asset.id;
            if (!isMesh)
            {
                label += isAudio ? "    [audio]" : (isMaterial ? "    [material]" : "    [texture]");
            }
            const bool selected = (i == m_selectedLibrary);
            const float rowH = 40.f;
            const ImVec2 rowPos = ImGui::GetCursorScreenPos();
            const float rowW = ImGui::GetContentRegionAvail().x;
            ImGui::PushID(i);
            if (ImGui::Selectable(
                    "##row", selected, ImGuiSelectableFlags_AllowDoubleClick, ImVec2(rowW, rowH)))
            {
                clearUiSelection();
                m_selectedLibrary = i;
                m_inspectAsset = true;
            }
            const bool doubleClicked = ImGui::IsItemHovered() && ImGui::IsMouseDoubleClicked(0);
            if (doubleClicked)
            {
                m_selectedLibrary = i;
                if (isMesh)
                {
                    addLibraryAssetToScene();
                }
                else if (isAudio)
                {
                    clearUiSelection();
                    m_inspectAsset = true;
                    if (asset.file.empty() || !mh::audio::playOneShot(asset.file))
                    {
                        setStatus(
                            asset.file.empty() ? "Could not play clip" : "Could not play " + asset.file, 3.0);
                    }
                }
                else
                {
                    clearUiSelection();
                    m_inspectAsset = true;
                }
            }
            if (ImGui::BeginPopupContextItem())
            {
                clearUiSelection();
                m_selectedLibrary = i;
                m_inspectAsset = true;
                if (isMesh && ImGui::MenuItem("Add to Scene", nullptr, false, !m_prefabEdit))
                {
                    addLibraryAssetToScene();
                }
                // A material is not imported from a file, and is not renamed here.
                if (!isMaterial)
                {
                    if (ImGui::MenuItem("Reimport", nullptr, false, hasSource && !m_prefabEdit))
                    {
                        reimportSelectedLibraryAsset();
                    }
                    if (!hasSource)
                    {
                        ImGui::TextDisabled("No source file; this asset is cooked only");
                    }
                    if (ImGui::MenuItem("Rename...", nullptr, false, !m_prefabEdit))
                    {
                        beginRenameSelectedLibraryAsset();
                    }
                }
                if (ImGui::MenuItem("Delete", nullptr, false, !m_prefabEdit))
                {
                    m_openDeleteAssetPopup = true;
                }
                ImGui::EndPopup();
            }
            ImGui::PopID();

            ImDrawList* drawList = ImGui::GetWindowDrawList();
            const ImVec2 thumbMin(rowPos.x + 4.f, rowPos.y + 4.f);
            const ImVec2 thumbMax(thumbMin.x + 32.f, thumbMin.y + 32.f);
            bool drewThumb = false;
            // The picture of a texture is its image; a material's is its colour texture. Looked
            // for only on a row in view.
            const std::string* pictureFile = nullptr;
            if (listShown && ImGui::IsRectVisible(thumbMin, thumbMax))
            {
                if (asset.type == "texture")
                {
                    pictureFile = &asset.file;
                }
                else if (isMaterial)
                {
                    for (const char* slot : {"baseColor", "albedo", "diffuse"})
                    {
                        const auto found = asset.textures.find(slot);
                        if (found != asset.textures.end() && !found->second.empty())
                        {
                            pictureFile = &found->second;
                            break;
                        }
                    }
                }
            }
            if (pictureFile && !pictureFile->empty()
                && (pictureSeconds < kPictureSeconds || g_libraryThumbs.count(*pictureFile) != 0))
            {
                std::filesystem::path path = pathFromUtf8(*pictureFile);
                if (path.is_relative())
                {
                    path = scene().sourcePath().parent_path() / path;
                }
                const auto pictureStart = std::chrono::steady_clock::now();
                const LibraryThumbView thumb = libraryTextureThumb(
                    *pictureFile, path, isMaterial ? mh::ColorSpace::sRGB : colorSpaceFromJsonId(asset.colorSpace));
                pictureSeconds += std::chrono::duration<double>(std::chrono::steady_clock::now() - pictureStart).count();
                if (thumb.texture != 0)
                {
                    // The image's first row is its top: drawn as it is.
                    drawList->AddImage(
                        static_cast<ImTextureID>(thumb.texture),
                        thumbMin,
                        thumbMax,
                        ImVec2(0.f, 0.f),
                        ImVec2(1.f, 1.f));
                    drewThumb = true;
                }
            }
            else if (isAudio && g_helperIconTex[1] != 0)
            {
                drawList->AddRectFilled(thumbMin, thumbMax, IM_COL32(32, 36, 42, 255), 3.f);
                drawList->AddImage(static_cast<ImTextureID>(g_helperIconTex[1]), thumbMin, thumbMax);
                drewThumb = true;
            }
            if (!drewThumb && isMaterial)
            {
                // No picture: a square of the material's own colour.
                const auto channel = [](float value) {
                    return static_cast<int>(std::clamp(value, 0.f, 1.f) * 255.f + 0.5f);
                };
                drawList->AddRectFilled(
                    thumbMin,
                    thumbMax,
                    IM_COL32(channel(asset.albedoColor[0]), channel(asset.albedoColor[1]), channel(asset.albedoColor[2]), 255),
                    3.f);
                drawList->AddRect(thumbMin, thumbMax, IM_COL32(20, 20, 24, 255), 3.f);
                drewThumb = true;
            }
            if (!drewThumb)
            {
                const ImU32 fill = isMesh ? IM_COL32(58, 96, 148, 255)
                                          : (isAudio ? IM_COL32(148, 104, 58, 255) : IM_COL32(70, 120, 90, 255));
                drawList->AddRectFilled(thumbMin, thumbMax, fill, 3.f);
                const char* letter = isMesh ? "M" : (isAudio ? "A" : "T");
                const ImVec2 textSize = ImGui::CalcTextSize(letter);
                drawList->AddText(
                    ImVec2(
                        (thumbMin.x + thumbMax.x - textSize.x) * 0.5f,
                        (thumbMin.y + thumbMax.y - textSize.y) * 0.5f),
                    IM_COL32(240, 240, 240, 255),
                    letter);
            }
            drawList->PushClipRect(
                ImVec2(thumbMax.x + 8.f, rowPos.y), ImVec2(rowPos.x + rowW - 4.f, rowPos.y + rowH), true);
            drawList->AddText(
                ImVec2(thumbMax.x + 8.f, rowPos.y + (rowH - ImGui::GetTextLineHeight()) * 0.5f),
                ImGui::GetColorU32(ImGuiCol_Text),
                label.c_str());
            drawList->PopClipRect();
        }
        ImGui::EndChild();
    }
    ImGui::End();
}

void Editor::drawPrefabsPanel()
{
    ImGui::Begin("Prefabs");
    if (m_openDeleteAssetPopup)
    {
        const bool prefabSelected =
            m_selectedLibrary >= 0 && m_selectedLibrary < static_cast<int>(m_library.assets().size())
            && m_library.assets()[static_cast<std::size_t>(m_selectedLibrary)].type == "prefab";
        if (prefabSelected)
        {
            ImGui::OpenPopup("Delete Prefab");
            m_openDeleteAssetPopup = false;
        }
    }
    if (m_openRenameAssetPopup)
    {
        const bool prefabSelected =
            m_selectedLibrary >= 0 && m_selectedLibrary < static_cast<int>(m_library.assets().size())
            && m_library.assets()[static_cast<std::size_t>(m_selectedLibrary)].type == "prefab";
        if (prefabSelected)
        {
            ImGui::OpenPopup("Rename Prefab");
            m_openRenameAssetPopup = false;
        }
    }

    const bool prefabSelection = [this]() {
        if (m_selectedLibrary < 0 || m_selectedLibrary >= static_cast<int>(m_library.assets().size()))
        {
            return false;
        }
        return m_library.assets()[static_cast<std::size_t>(m_selectedLibrary)].type == "prefab";
    }();
    ImGui::BeginDisabled(!prefabSelection || m_prefabEdit);
    if (ImGui::Button("Add to Scene"))
    {
        addLibraryAssetToScene();
    }
    ImGui::SameLine();
    if (ImGui::Button("Edit##prefab"))
    {
        beginPrefabEdit();
    }
    ImGui::SameLine();
    if (ImGui::Button("Rename...##prefab"))
    {
        beginRenameSelectedLibraryAsset();
    }
    ImGui::SameLine();
    if (ImGui::Button("Delete##prefab"))
    {
        m_openDeleteAssetPopup = true;
    }
    ImGui::EndDisabled();

    if (prefabSelection && !m_prefabEdit
        && ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows)
        && !ImGui::GetIO().WantTextInput && ImGui::IsKeyPressed(ImGuiKey_F2, false))
    {
        beginRenameSelectedLibraryAsset();
    }

    if (ImGui::BeginPopupModal("Delete Prefab", nullptr, ImGuiWindowFlags_AlwaysAutoResize))
    {
        const bool valid =
            m_selectedLibrary >= 0 && m_selectedLibrary < static_cast<int>(m_library.assets().size())
            && m_library.assets()[static_cast<std::size_t>(m_selectedLibrary)].type == "prefab";
        const std::string id = valid ? m_library.assets()[static_cast<std::size_t>(m_selectedLibrary)].id : "";
        ImGui::Text("Remove '%s' from the project?", id.c_str());
        ImGui::TextUnformatted("Content files on disk are kept.");
        if (ImGui::Button("Delete##prefabConfirm"))
        {
            deleteSelectedLibraryAsset();
            ImGui::CloseCurrentPopup();
        }
        ImGui::SameLine();
        if (ImGui::Button("Cancel##prefabDelete"))
        {
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndPopup();
    }
    if (ImGui::BeginPopupModal("Rename Prefab", nullptr, ImGuiWindowFlags_AlwaysAutoResize))
    {
        ImGui::TextUnformatted("New id:");
        ImGui::SetNextItemWidth(280.f);
        if (ImGui::IsWindowAppearing())
        {
            ImGui::SetKeyboardFocusHere();
        }
        const bool enter = ImGui::InputText(
            "##renamePrefabId",
            m_renameAssetId,
            sizeof(m_renameAssetId),
            ImGuiInputTextFlags_EnterReturnsTrue | ImGuiInputTextFlags_AutoSelectAll);
        if (ImGui::Button("Rename##prefabConfirm") || enter)
        {
            if (renameSelectedLibraryAsset())
            {
                ImGui::CloseCurrentPopup();
            }
        }
        ImGui::SameLine();
        if (ImGui::Button("Cancel##prefabRename"))
        {
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndPopup();
    }

    ImGui::SetNextItemWidth(-1.f);
    ImGui::InputTextWithHint("##prefabFilter", "Search prefabs...", m_prefabFilter, sizeof(m_prefabFilter));
    ImGui::Separator();

    std::string filter = m_prefabFilter;
    for (char& c : filter)
    {
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    }

    std::vector<int> prefabOrder;
    for (int i = 0; i < static_cast<int>(m_library.assets().size()); ++i)
    {
        if (m_library.assets()[static_cast<std::size_t>(i)].type == "prefab")
        {
            prefabOrder.push_back(i);
        }
    }
    std::sort(prefabOrder.begin(), prefabOrder.end(), [this](int a, int b) {
        const auto& assetA = m_library.assets()[static_cast<std::size_t>(a)];
        const auto& assetB = m_library.assets()[static_cast<std::size_t>(b)];
        const std::string aKey = foldAscii(assetA.name.empty() ? assetA.id : assetA.name);
        const std::string bKey = foldAscii(assetB.name.empty() ? assetB.id : assetB.name);
        if (aKey != bKey)
        {
            return aKey < bKey;
        }
        return foldAscii(assetA.id) < foldAscii(assetB.id);
    });

    bool anyListed = false;
    for (int i : prefabOrder)
    {
        const auto& asset = m_library.assets()[static_cast<std::size_t>(i)];
        const std::string display = asset.name.empty() ? asset.id : asset.name;
        if (!filter.empty())
        {
            std::string hay = display + " " + asset.id;
            for (char& c : hay)
            {
                c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
            }
            if (hay.find(filter) == std::string::npos)
            {
                continue;
            }
        }
        anyListed = true;
        const bool selected = (i == m_selectedLibrary);
        const auto kind = peekLibraryPrefabIsUi(asset);
        const std::string badge =
            !kind.has_value() ? "?" : (*kind ? "UI" : "World");
        const std::string label = display + "  |  " + asset.id + "    [" + badge + "]";
        ImGui::PushID(i);
        if (ImGui::Selectable(label.c_str(), selected, ImGuiSelectableFlags_AllowDoubleClick))
        {
            m_selectedLibrary = i;
            m_inspectAsset = false;
        }
        if (ImGui::IsItemHovered() && ImGui::IsMouseDoubleClicked(0))
        {
            m_selectedLibrary = i;
            m_inspectAsset = false;
            addLibraryAssetToScene();
        }
        if (ImGui::BeginDragDropSource())
        {
            ImGui::SetDragDropPayload("MH_PREFAB", asset.id.c_str(), asset.id.size() + 1);
            ImGui::Text("%s (%s)", display.c_str(), badge.c_str());
            ImGui::EndDragDropSource();
        }
        if (ImGui::BeginPopupContextItem("##prefabCtx"))
        {
            m_inspectAsset = false;
            m_selectedLibrary = i;
            if (ImGui::MenuItem("Add to Scene", nullptr, false, !m_prefabEdit))
            {
                addLibraryAssetToScene();
            }
            if (ImGui::MenuItem("Edit", nullptr, false, !m_prefabEdit))
            {
                beginPrefabEdit();
            }
            if (ImGui::MenuItem("Rename...", nullptr, false, !m_prefabEdit))
            {
                beginRenameSelectedLibraryAsset();
            }
            if (ImGui::MenuItem("Delete", nullptr, false, !m_prefabEdit))
            {
                m_openDeleteAssetPopup = true;
            }
            ImGui::EndPopup();
        }
        ImGui::PopID();
    }

    if (!anyListed)
    {
        ImGui::TextUnformatted(filter.empty() ? "No prefab assets." : "No prefabs match the filter.");
    }
    ImGui::End();
}

namespace editor_detail
{
LibraryPart libraryPartFromImport(const ImportedPart& part)
{
    LibraryPart out;
    out.name = part.name;
    out.parent = part.parent;
    out.meshId = part.meshId;
    out.meshFile = part.meshFile;
    out.materialId = part.materialId;
    out.sourceNode = part.sourceNode;
    out.sourceMaterial = part.sourceMaterial;
    out.position[0] = part.position[0];
    out.position[1] = part.position[1];
    out.position[2] = part.position[2];
    out.rotation[0] = part.rotation[0];
    out.rotation[1] = part.rotation[1];
    out.rotation[2] = part.rotation[2];
    out.rotation[3] = part.rotation[3];
    out.scale[0] = part.scale[0];
    out.scale[1] = part.scale[1];
    out.scale[2] = part.scale[2];
    return out;
}

void replaceLiveMesh(mh::Scene& scene, const std::string& id, const std::filesystem::path& cookedMesh)
{
    mh::Mesh* live = scene.mesh(id);
    if (!live)
    {
        return;
    }
    const auto loaded = mh::Asset::load(cookedMesh);
    if (!loaded)
    {
        return;
    }
    const mh::Mesh* cooked = loaded->mesh();
    if (!cooked)
    {
        return;
    }
    std::vector<mh::Vertex> vertices;
    if (cooked->vertexCount() > 0 && cooked->vertices())
    {
        vertices.assign(cooked->vertices(), cooked->vertices() + cooked->vertexCount());
    }
    std::vector<std::uint32_t> indices;
    if (cooked->indexCount() > 0 && cooked->indices())
    {
        indices.assign(cooked->indices(), cooked->indices() + cooked->indexCount());
    }
    live->clear();
    live->setVertices(std::move(vertices));
    live->setIndices(std::move(indices));
    for (const mh::SubMesh& sub : cooked->subMeshes())
    {
        live->addSubMesh(sub);
    }
    if (cooked->skin())
    {
        live->setSkin(*cooked->skin());
    }
}
} // namespace

void Editor::importModel()
{
    if (m_prefabEdit)
    {
        setStatus("Finish prefab edit (Save or Close) before importing assets", 3.0);
        return;
    }
    std::filesystem::path modelPath;
    if (!openModelFileDialog(modelPath))
    {
        return;
    }
    nlohmann::json imported;
    std::string error;
    importModelFromPath(modelPath, imported, error);
    (void)imported;
    (void)error;
}

// An imported material takes the surface shader of the open scene's style.
std::string importShaderFor(mh::VisualStyleId style, bool cutout)
{
    const char* name = cutout ? mh::surfaceCutoutShader(style) : mh::visualStyleSurfaceShader(style);
    return name ? std::string(name) : std::string("gbuffer");
}

const char* importColorSlot(const std::string& shader)
{
    const mh::VisualStyleShader* desc = mh::visualStyleShader(shader);
    if (!desc)
    {
        return "albedo";
    }
    const char* fallback = "albedo";
    for (int i = 0; i < desc->slotCount; ++i)
    {
        const char* name = desc->slots[i].name;
        if (!name)
        {
            continue;
        }
        if (std::strcmp(name, "baseColor") == 0)
        {
            return name;
        }
        if (std::strcmp(name, "albedo") == 0 || std::strcmp(name, "diffuse") == 0)
        {
            fallback = name;
        }
    }
    return fallback;
}

void storeImportedMaterial(LibraryAsset& asset, const ImportedMaterial& mat, mh::VisualStyleId style)
{
    asset.shader = importShaderFor(style, mat.cutout);
    asset.albedoColor[0] = mat.albedoColor[0];
    asset.albedoColor[1] = mat.albedoColor[1];
    asset.albedoColor[2] = mat.albedoColor[2];
    asset.metallic = mat.metallic;
    asset.roughness = mat.roughness;
    asset.transparent = mat.transparent;
    asset.opacity = mat.opacity;
    asset.cutout = mat.cutout;
    asset.alphaCutoff = mat.alphaCutoff;
    asset.doubleSided = mat.doubleSided;
    assignImportedMap(asset, importColorSlot(asset.shader), mat.albedoFile, mat.albedoSource, mh::ColorSpace::sRGB);
    assignImportedMap(asset, "normal", mat.normalFile, mat.normalSource, mh::ColorSpace::Linear);
    // A Toon material reads those two slots as its Specular and its Cel (or Rim), not as a
    // metal and a roughness: a model's PBR maps there would shade it by the wrong values.
    // Its sliders keep the imported numbers, and the slots stay free for maps of its own.
    const bool toon = asset.shader.rfind("gbuffer_toon", 0) == 0;
    if (!toon)
    {
        assignImportedMap(asset, "metallic", mat.metallicFile, {}, mh::ColorSpace::Linear);
        assignImportedMap(asset, "roughness", mat.roughnessFile, {}, mh::ColorSpace::Linear);
    }
}

void copyLibrarySurface(mh::Material& live, const LibraryAsset& asset)
{
    live.setTransparent(asset.transparent);
    live.setOpacity(asset.opacity);
    live.setCutout(asset.cutout);
    live.setAlphaCutoff(asset.alphaCutoff);
    live.setDoubleSided(asset.doubleSided);
    live.setFaceShade(asset.faceShade);
    live.setFaceFlat(asset.faceFlat);
    live.setLineWidth(asset.lineWidth);
}

void fillPlacedMaterials(mh::Scene& scene, mh::Node* node, const std::vector<std::string>& materialIds)
{
    if (!node || materialIds.size() <= 1)
    {
        return;
    }
    mh::GameObject* object = gameObjectOnNode(node);
    if (!object)
    {
        return;
    }
    for (std::size_t i = 0; i < materialIds.size(); ++i)
    {
        if (mh::Material* material = scene.material(materialIds[i]))
        {
            object->setSharedMaterial(i, material);
        }
    }
}

bool Editor::importModelFromPath(
    const std::filesystem::path& modelPath,
    nlohmann::json& out,
    std::string& error,
    float scale,
    bool fitOversized,
    const std::string* reuseMaterialId,
    bool vertexColors)
{
    out = nlohmann::json::object();
    m_importedMeshIds.clear();
    error.clear();
    if (m_prefabEdit)
    {
        error = "prefab_edit_active";
        setStatus("Finish prefab edit (Save or Close) before importing assets", 3.0);
        return false;
    }
    std::error_code existsEc;
    if (modelPath.empty() || !std::filesystem::is_regular_file(modelPath, existsEc))
    {
        error = "file_not_found";
        setStatus("Import failed", 4.0);
        return false;
    }

    const auto contentDir = scene().sourcePath().parent_path();
    if (contentDir.empty())
    {
        error = "no_scene_path";
        setStatus("Import failed", 4.0);
        return false;
    }
    const bool reuseMaterial = reuseMaterialId != nullptr;
    std::string reusedId;
    if (reuseMaterial)
    {
        reusedId = *reuseMaterialId;
        if (reusedId.empty())
        {
            error = "material_required";
            setStatus("Import failed", 4.0);
            return false;
        }
        if (!m_library.findOfType(reusedId, "material"))
        {
            error = "material_not_found";
            setStatus("Import failed", 4.0);
            return false;
        }
    }
    const std::string meshId = m_library.uniqueId(pathToUtf8(modelPath.stem()));
    const std::string materialId = reuseMaterial ? std::string{} : m_library.uniqueId(meshId + "_mat");
    const bool blender = lowerExtensionUtf8(modelPath) == ".blend";

    ModelImportRequest request;
    request.modelPath = modelPath;
    request.contentDir = contentDir;
    request.meshId = meshId;
    request.materialId = materialId;
    request.axis = blender ? ModelAxis::BlenderZUp : ModelAxis::Yup;
    request.archiveSource = true;
    request.scale = scale > 0.f ? scale : 1.f;
    request.fitOversized = fitOversized;
    request.extractMaps = !reuseMaterial;
    request.vertexColors = vertexColors;

    const ModelImportResult imported = importModelFile(request);
    if (!imported.ok)
    {
        error = imported.error.empty() ? "import_failed" : imported.error;
        setStatus(imported.error.empty() ? "Import failed" : imported.error, 5.0);
        mh::logError("%s", error.c_str());
        return false;
    }

    if (!imported.parts.empty())
    {
        const std::string axisId = blender ? "blender" : "yup";
        const float bakedScale = imported.importScale > 0.f ? imported.importScale : 1.f;
        std::vector<LibraryPart> modelParts;
        modelParts.reserve(imported.parts.size());
        for (const ImportedPart& part : imported.parts)
        {
            modelParts.push_back(libraryPartFromImport(part));
        }
        for (const ImportedMaterial& mat : imported.materials)
        {
            if (m_library.find(mat.id))
            {
                error = "library_update_failed";
                setStatus("Import failed: " + mat.id + " is already in the library", 5.0);
                return false;
            }
        }
        if (imported.skinned)
        {
            // One library mesh. Piece files stay out of the asset list.
            // A previous import may already have registered those piece ids.
            if (m_library.find(imported.meshId))
            {
                error = "library_update_failed";
                setStatus("Import failed: " + imported.meshId + " is already in the library", 5.0);
                return false;
            }
            LibraryAsset mesh;
            mesh.id = imported.meshId;
            mesh.type = "mesh";
            mesh.file = imported.meshFile;
            mesh.name = imported.meshId;
            mesh.source = imported.sourceFile;
            mesh.axis = axisId;
            mesh.importScale = bakedScale;
            mesh.vertexColors = vertexColors;
            mesh.parts = modelParts;
            if (reuseMaterial)
            {
                mesh.materialId = reusedId;
                mesh.sharedMaterial = true;
            }
            else if (!imported.materialId.empty())
            {
                mesh.materialId = imported.materialId;
            }
            if (!addImportedMesh(std::move(mesh)))
            {
                error = "library_update_failed";
                setStatus("Failed to update project.json", 4.0);
                return false;
            }
        }
        else
        {
            for (const ImportedPart& part : imported.parts)
            {
                if (part.meshId.empty())
                {
                    continue;
                }
                if (m_library.find(part.meshId))
                {
                    error = "library_update_failed";
                    setStatus("Import failed: " + part.meshId + " is already in the library", 5.0);
                    return false;
                }
            }

            for (const ImportedPart& part : imported.parts)
            {
                if (part.meshId.empty())
                {
                    continue;
                }
                LibraryAsset mesh;
                mesh.id = part.meshId;
                mesh.type = "mesh";
                mesh.file = part.meshFile;
                mesh.name = part.meshId;
                mesh.source = imported.sourceFile;
                mesh.axis = axisId;
                mesh.importScale = bakedScale;
                mesh.vertexColors = vertexColors;
                mesh.sourceNode = part.sourceNode;
                if (part.sourceMaterial >= 0)
                {
                    mesh.sourceMaterial = part.sourceMaterial;
                }
                if (part.materialIds.size() > 1)
                {
                    mesh.materialIds = part.materialIds;
                }
                const ImportedMaterial* partMaterial = nullptr;
                for (const ImportedMaterial& mat : imported.materials)
                {
                    if (mat.id == part.materialId)
                    {
                        partMaterial = &mat;
                        break;
                    }
                }
                if (reuseMaterial)
                {
                    mesh.materialId = reusedId;
                    mesh.sharedMaterial = true;
                }
                else if (!part.materialId.empty())
                {
                    mesh.materialId = part.materialId;
                }
                if (partMaterial)
                {
                    if (!partMaterial->albedoSource.empty())
                    {
                        mesh.textureSources["albedo"] = partMaterial->albedoSource;
                    }
                    if (!partMaterial->normalSource.empty())
                    {
                        mesh.textureSources["normal"] = partMaterial->normalSource;
                    }
                }
                if (!addImportedMesh(std::move(mesh)))
                {
                    error = "library_update_failed";
                    setStatus("Failed to update project.json", 4.0);
                    return false;
                }
            }
        }

        for (const ImportedMaterial& mat : imported.materials)
        {
            LibraryAsset material;
            material.id = mat.id;
            material.type = "material";
            material.name = mat.id;
            storeImportedMaterial(material, mat, scene().visualStyle());
            if (!m_library.add(std::move(material)))
            {
                error = "library_update_failed";
                setStatus("Failed to update project.json", 4.0);
                return false;
            }
        }

        std::string materialWarning;
        if (reuseMaterial && !ensureMaterialInScene(reusedId))
        {
            materialWarning = "Material was not added to the scene";
        }
        for (const ImportedMaterial& mat : imported.materials)
        {
            if (!ensureMaterialInScene(mat.id))
            {
                materialWarning = "Material was not added to the scene";
            }
        }
        std::string placeError;
        std::vector<mh::Node*> placed;
        mh::Node* rootNode = placeModelNodes(
            modelParts,
            reuseMaterial ? reusedId : std::string{},
            &scene().root(),
            &placed,
            placeError);
        for (std::size_t i = 0; i < imported.parts.size() && i < placed.size(); ++i)
        {
            fillPlacedMaterials(scene(), placed[i], imported.parts[i].materialIds);
        }
        if (!rootNode || placed.size() != imported.parts.size())
        {
            error = placeError == "Could not add mesh to the scene catalog" ? "mesh_asset_failed" : "import_failed";
            setStatus(placeError.empty() ? "Import failed" : placeError, 4.0);
            return false;
        }
        clearUiSelection();
        m_selected = rootNode;
        m_inspectAsset = false;

        int meshCount = 0;
        nlohmann::json nodes = nlohmann::json::array();
        for (std::size_t i = 0; i < imported.parts.size(); ++i)
        {
            const ImportedPart& part = imported.parts[i];
            if (!part.meshId.empty())
            {
                ++meshCount;
            }
            std::string parentName;
            if (placed[i] && placed[i]->parent() && placed[i]->parent() != &scene().root())
            {
                parentName = placed[i]->parent()->name();
            }
            nlohmann::json nodeJson = {
                {"name", placed[i]->name()},
                {"parent", parentName},
                {"meshId", part.meshId},
                {"meshFile", part.meshFile},
                {"materialId", reuseMaterial ? reusedId : part.materialId},
                {"sourceNode", part.sourceNode},
                {"position", nlohmann::json::array({part.position[0], part.position[1], part.position[2]})},
                {"rotation", nlohmann::json::array(
                                 {part.rotation[0], part.rotation[1], part.rotation[2], part.rotation[3]})},
                {"scale", nlohmann::json::array({part.scale[0], part.scale[1], part.scale[2]})},
            };
            if (part.materialIds.size() > 1)
            {
                nodeJson["materialIds"] = part.materialIds;
            }
            nodes.push_back(std::move(nodeJson));
        }

        std::string status = "Imported " + std::to_string(meshCount) + " pieces under " + rootNode->name();
        if (std::fabs(bakedScale - 1.f) > 1.0e-6f)
        {
            char scaleText[64];
            std::snprintf(scaleText, sizeof(scaleText), " at scale %.4g", bakedScale);
            status += scaleText;
        }
        if (reuseMaterial)
        {
            status += " using " + reusedId;
        }
        else if (imported.materials.size() > 1)
        {
            status += " with " + std::to_string(imported.materials.size()) + " materials";
        }
        if (!imported.warning.empty())
        {
            status += " (" + imported.warning + ")";
        }
        if (!imported.clipFiles.empty())
        {
            status += " + " + std::to_string(imported.clipFiles.size()) +
                      (imported.clipFiles.size() == 1 ? " clip" : " clips");
        }
        if (imported.skinned)
        {
            status += " + skin, one asset";
        }
        if (!materialWarning.empty())
        {
            status += " (" + materialWarning + ")";
        }
        setStatus(status, imported.warning.empty() && materialWarning.empty() ? 3.0 : 5.0);
        nlohmann::json clips = nlohmann::json::array();
        for (const std::string& clip : imported.clipFiles)
        {
            clips.push_back(clip);
        }
        nlohmann::json materials = nlohmann::json::array();
        for (const ImportedMaterial& mat : imported.materials)
        {
            materials.push_back({
                {"id", mat.id},
                {"albedo", mat.albedoFile},
                {"normal", mat.normalFile},
                {"albedoColor", nlohmann::json::array({mat.albedoColor[0], mat.albedoColor[1], mat.albedoColor[2]})},
                {"metallic", mat.metallic},
                {"roughness", mat.roughness},
                {"transparent", mat.transparent},
                {"opacity", mat.opacity},
                {"metallicFile", mat.metallicFile},
                {"roughnessFile", mat.roughnessFile},
                {"cutout", mat.cutout},
                {"alphaCutoff", mat.alphaCutoff},
                {"doubleSided", mat.doubleSided},
            });
        }
        const std::string topMaterial = reuseMaterial
                                            ? reusedId
                                            : (imported.materials.empty() ? imported.materialId : imported.materials.front().id);
        out = {
            {"meshId", rootNode->name()},
            {"meshFile", imported.meshFile},
            {"materialId", topMaterial},
            {"source", imported.sourceFile},
            {"axis", axisId},
            {"importScale", bakedScale},
            {"albedo", imported.albedoFile},
            {"normal", imported.normalFile},
            {"clips", std::move(clips)},
            {"skinned", imported.skinned},
            {"oneAsset", imported.skinned},
            {"warning", imported.warning},
            {"nodes", std::move(nodes)},
            {"materials", std::move(materials)},
        };
        return true;
    }

    LibraryAsset mesh;
    mesh.id = imported.meshId;
    mesh.type = "mesh";
    mesh.file = imported.meshFile;
    mesh.name = imported.meshId;
    mesh.source = imported.sourceFile;
    mesh.axis = blender ? "blender" : "yup";
    mesh.importScale = imported.importScale > 0.f ? imported.importScale : 1.f;
    mesh.vertexColors = vertexColors;
    if (reuseMaterial)
    {
        mesh.materialId = reusedId;
        mesh.sharedMaterial = true;
    }
    else if (!imported.materialId.empty())
    {
        mesh.materialId = imported.materialId;
    }
    if (!imported.albedoSource.empty())
    {
        mesh.textureSources["albedo"] = imported.albedoSource;
    }
    if (!imported.normalSource.empty())
    {
        mesh.textureSources["normal"] = imported.normalSource;
    }
    if (!addImportedMesh(std::move(mesh)))
    {
        error = "library_update_failed";
        setStatus("Failed to update project.json", 4.0);
        return false;
    }

    if (!imported.materials.empty())
    {
        for (const ImportedMaterial& mat : imported.materials)
        {
            LibraryAsset material;
            material.id = mat.id.empty() ? imported.materialId : mat.id;
            material.type = "material";
            material.name = material.id;
            storeImportedMaterial(material, mat, scene().visualStyle());
            m_library.add(std::move(material));
        }
    }
    else if (!imported.materialId.empty())
    {
        LibraryAsset material;
        material.id = imported.materialId;
        material.type = "material";
        material.shader = importShaderFor(scene().visualStyle(), false);
        material.name = imported.materialId;
        const char* colorSlot = importColorSlot(material.shader);
        assignImportedMap(material, colorSlot, imported.albedoFile, imported.albedoSource, mh::ColorSpace::sRGB);
        assignImportedMap(material, "normal", imported.normalFile, imported.normalSource, mh::ColorSpace::Linear);
        m_library.add(std::move(material));
    }

    m_selectedLibrary = static_cast<int>(m_library.assets().size()) - (imported.materialId.empty() ? 1 : 2);
    if (m_selectedLibrary < 0)
    {
        m_selectedLibrary = static_cast<int>(m_library.assets().size()) - 1;
    }
    clearUiSelection();
    m_inspectAsset = true;
    std::string status = "Imported " + imported.meshFile;
    const float bakedScale = imported.importScale > 0.f ? imported.importScale : 1.f;
    if (std::fabs(bakedScale - 1.f) > 1.0e-6f)
    {
        char scaleText[64];
        std::snprintf(scaleText, sizeof(scaleText), " at scale %.4g", bakedScale);
        status += scaleText;
    }
    if (!imported.clipFiles.empty())
    {
        status += " + " + std::to_string(imported.clipFiles.size()) +
                  (imported.clipFiles.size() == 1 ? " clip" : " clips");
    }
    if (imported.skinned)
    {
        status += " + skin";
    }
    if (reuseMaterial)
    {
        status += " using " + reusedId;
    }
    if (!imported.warning.empty())
    {
        status += " (" + imported.warning + ")";
    }
    setStatus(status, imported.warning.empty() ? 3.0 : 5.0);
    nlohmann::json clips = nlohmann::json::array();
    for (const std::string& clip : imported.clipFiles)
    {
        clips.push_back(clip);
    }
    out = {
        {"meshId", imported.meshId},
        {"meshFile", imported.meshFile},
        {"materialId", reuseMaterial ? reusedId : imported.materialId},
        {"source", imported.sourceFile},
        {"axis", blender ? "blender" : "yup"},
        {"importScale", imported.importScale > 0.f ? imported.importScale : 1.f},
        {"albedo", imported.albedoFile},
        {"normal", imported.normalFile},
        {"clips", std::move(clips)},
        {"skinned", imported.skinned},
        {"warning", imported.warning},
    };
    return true;
}

void Editor::importTexture()
{
    if (m_prefabEdit)
    {
        setStatus("Finish prefab edit (Save or Close) before importing textures", 3.0);
        return;
    }
    std::filesystem::path source;
    if (!openImageFileDialog(source))
    {
        return;
    }
    nlohmann::json imported;
    std::string error;
    importTextureFromPath(source, mh::ColorSpace::sRGB, false, imported, error);
    (void)imported;
    (void)error;
}

bool Editor::importTextureFromPath(
    const std::filesystem::path& imagePath,
    mh::ColorSpace colorSpace,
    bool convertDirectXNormal,
    nlohmann::json& out,
    std::string& error)
{
    out = nlohmann::json::object();
    error.clear();
    if (m_prefabEdit)
    {
        error = "prefab_edit_active";
        setStatus("Finish prefab edit (Save or Close) before importing textures", 3.0);
        return false;
    }
    std::error_code existsEc;
    if (imagePath.empty() || !std::filesystem::is_regular_file(imagePath, existsEc))
    {
        error = "file_not_found";
        setStatus("Failed to import texture", 3.0);
        return false;
    }
    if (!isImageFile(imagePath))
    {
        error = "not_an_image";
        mh::logError("Rejected non-image texture import: %s", pathToUtf8(imagePath).c_str());
        setStatus("Failed to import texture", 3.0);
        return false;
    }
    const auto contentDir = scene().sourcePath().parent_path();
    if (contentDir.empty())
    {
        error = "no_scene_path";
        setStatus("Failed to import texture", 3.0);
        return false;
    }
    std::string sourceRelative;
    std::string archiveError;
    if (!archiveProjectSource(contentDir, imagePath, imagePath.filename(), sourceRelative, archiveError))
    {
        error = archiveError.empty() ? "import_failed" : archiveError;
        mh::logError("%s", error.c_str());
        setStatus(error, 4.0);
        return false;
    }
    const std::filesystem::path dest = uniqueCookedPng(contentDir, pathToUtf8(imagePath.stem()), m_library);
    std::string cookError;
    if (dest.empty() || !cookImageFile(imagePath, dest, colorSpace, convertDirectXNormal, cookError))
    {
        error = cookError.empty() ? "import_failed" : cookError;
        mh::logError("%s", error.c_str());
        setStatus(error.empty() ? "Failed to import texture" : error, 4.0);
        return false;
    }
    std::error_code relEc;
    const std::filesystem::path relative = std::filesystem::relative(dest, contentDir, relEc);
    const std::filesystem::path cookedRelative = (!relEc && !relative.empty()) ? relative : dest.filename();
    const std::string id =
        registerCookedTexture(cookedRelative, sourceRelative, colorSpace, convertDirectXNormal);
    if (id.empty())
    {
        error = "library_update_failed";
        return false;
    }
    const std::string file = genericUtf8Path(cookedRelative);
    out = {
        {"id", id},
        {"file", file},
        {"source", sourceRelative},
        {"colorSpace", colorSpaceJsonId(colorSpace)},
        {"directX", convertDirectXNormal},
    };
    setStatus("Imported " + file, 3.0);
    return true;
}

void Editor::importAudio()
{
    if (m_prefabEdit)
    {
        setStatus("Finish prefab edit (Save or Close) before importing audio", 3.0);
        return;
    }
    std::filesystem::path source;
    if (!openAudioFileDialog(source))
    {
        return;
    }
    nlohmann::json imported;
    std::string error;
    importAudioFromPath(source, imported, error);
    (void)imported;
    (void)error;
}

bool Editor::importAudioFromPath(
    const std::filesystem::path& audioPath, nlohmann::json& out, std::string& error)
{
    out = nlohmann::json::object();
    error.clear();
    if (m_prefabEdit)
    {
        error = "prefab_edit_active";
        setStatus("Finish prefab edit (Save or Close) before importing audio", 3.0);
        return false;
    }
    std::error_code existsEc;
    if (audioPath.empty() || !std::filesystem::is_regular_file(audioPath, existsEc))
    {
        error = "file_not_found";
        setStatus("Failed to import audio", 3.0);
        return false;
    }
    if (!isAudioFile(audioPath))
    {
        error = "not_audio";
        mh::logError("Rejected non-audio import: %s", pathToUtf8(audioPath).c_str());
        setStatus("Failed to import audio", 3.0);
        return false;
    }
    const auto projectDir = scene().sourcePath().parent_path();
    if (projectDir.empty())
    {
        error = "no_scene_path";
        setStatus("Failed to import audio", 3.0);
        return false;
    }
    std::string sourceRelative;
    std::string archiveError;
    const std::filesystem::path underSource = std::filesystem::path("audio") / audioPath.filename();
    if (!archiveProjectSource(projectDir, audioPath, underSource, sourceRelative, archiveError))
    {
        error = archiveError.empty() ? "import_failed" : archiveError;
        mh::logError("%s", error.c_str());
        setStatus(error, 4.0);
        return false;
    }
    const std::string extension = lowerExtensionUtf8(audioPath);
    const std::filesystem::path dest =
        uniqueProjectAudio(projectDir, pathToUtf8(audioPath.stem()), extension, m_library);
    if (dest.empty())
    {
        error = "import_failed";
        setStatus("Failed to import audio", 4.0);
        return false;
    }
    std::filesystem::copy_file(audioPath, dest, std::filesystem::copy_options::overwrite_existing, existsEc);
    if (existsEc)
    {
        error = "import_failed";
        mh::logError("Could not copy audio into the project: %s", pathToUtf8(dest).c_str());
        setStatus("Failed to import audio", 4.0);
        return false;
    }
    const std::string id = pathToUtf8(dest.stem());
    const std::string file = std::string("audio/") + pathToUtf8(dest.filename());
    LibraryAsset asset;
    asset.id = id;
    asset.type = "audio";
    asset.file = file;
    asset.name = id;
    asset.source = sourceRelative;
    if (!m_library.add(std::move(asset)))
    {
        error = "library_update_failed";
        setStatus("Failed to update project.json", 4.0);
        return false;
    }
    m_selectedLibrary = static_cast<int>(m_library.assets().size()) - 1;
    m_inspectAsset = true;
    clearUiSelection();
    out = {{"id", id}, {"file", file}, {"source", sourceRelative}, {"type", "audio"}};
    setStatus("Imported " + file, 3.0);
    return true;
}

void Editor::importEffekseer()
{
    if (m_prefabEdit)
    {
        setStatus("Finish prefab edit (Save or Close) before importing an effect", 3.0);
        return;
    }
    std::filesystem::path source;
    if (!openEffekseerFileDialog(source))
    {
        return;
    }
    nlohmann::json imported;
    std::string error;
    importEffekseerFromPath(source, imported, error);
}

bool Editor::importEffekseerFromPath(
    const std::filesystem::path& effectPath, nlohmann::json& out, std::string& error, float scale)
{
    out = nlohmann::json::object();
    error.clear();
    const auto fail = [&](const std::string& code, const std::string& status) {
        error = code;
        setStatus(status, 6.0);
        return false;
    };
    if (m_prefabEdit)
    {
        return fail("prefab_edit_active", "Finish prefab edit (Save or Close) before importing an effect");
    }
    if (scene().sourcePath().empty())
    {
        return fail("no_scene_path", "Save the scene before importing an effect");
    }
    mh::EffekseerImportOptions options;
    options.scale = scale;
    options.texture = [this](const std::filesystem::path& image) {
        nlohmann::json texture;
        std::string textureError;
        if (!importTextureFromPath(image, mh::ColorSpace::sRGB, false, texture, textureError))
        {
            return std::string();
        }
        return texture.value("file", std::string());
    };
    options.mesh = [this](const mh::Mesh& model, const std::string& wanted) {
        // A model of the effect: cooked as it was read and kept in the library as a mesh
        // with no source file (Effekseer's own format is not one the model importer reads).
        std::string stem = wanted.empty() ? std::string("efk_model") : wanted;
        for (char& c : stem)
        {
            if (!(std::isalnum(static_cast<unsigned char>(c)) || c == '_' || c == '-'))
            {
                c = '_';
            }
        }
        const std::string id = m_library.uniqueId(stem);
        const std::string fileName = id + ".mhmesh";
        const auto contentDir = scene().sourcePath().parent_path();
        const auto meshPath = projectCookedPath(contentDir, fileName);
        std::error_code ec;
        std::filesystem::create_directories(meshPath.parent_path(), ec);
        if (!mh::writeMeshBinary(model, meshPath))
        {
            mh::logError("Effekseer import: failed to write '%s'", mh::pathToUtf8(meshPath).c_str());
            return std::string();
        }
        LibraryAsset asset;
        asset.id = id;
        asset.type = "mesh";
        asset.file = projectContentRelative(fileName);
        asset.name = id;
        if (!m_library.add(std::move(asset)) || !ensureMeshInScene(id))
        {
            mh::logError("Effekseer import: failed to add mesh '%s' to the library", id.c_str());
            return std::string();
        }
        return id;
    };
    std::string name = pathToUtf8(effectPath.stem());
    for (char& c : name)
    {
        if (!(std::isalnum(static_cast<unsigned char>(c)) || c == '_' || c == '-' || c == ' '))
        {
            c = '_';
        }
    }
    const mh::EffekseerImportResult made = mh::importEffekseer(effectPath, scene(), nullptr, name, options);
    if (!made.error.empty() || !made.root)
    {
        return fail(made.error.empty() ? "import_failed" : made.error, "Failed to import the effect: " + made.error);
    }
    clearUiSelection();
    m_inspectAsset = false;
    m_selected = made.root;
    std::string prefabId;
    saveSelectedAsPrefab(&prefabId);
    for (const std::string& line : made.notes)
    {
        mh::logInfo("Effekseer import, %s", line.c_str());
    }
    out = {
        {"name", made.root->name()},
        {"prefabId", prefabId},
        {"emitters", made.emitters},
        {"toolVersion", made.toolVersion},
        {"notes", made.notes},
    };
    setStatus(
        "Imported " + made.root->name() + ": " + std::to_string(made.emitters) + " emitters" +
            (made.notes.empty() ? std::string() : ", " + std::to_string(made.notes.size()) + " things left out (see the log)"),
        6.0);
    return true;
}

void Editor::importVideo()
{
    if (m_prefabEdit)
    {
        setStatus("Finish prefab edit (Save or Close) before importing video", 3.0);
        return;
    }
    std::filesystem::path source;
    if (!openVideoFileDialog(source))
    {
        return;
    }
    nlohmann::json imported;
    std::string error;
    importVideoFromPath(source, imported, error);
}

bool Editor::importVideoFromPath(
    const std::filesystem::path& videoPath,
    nlohmann::json& out,
    std::string& error,
    const VideoConvertOptions& options)
{
    out = nlohmann::json::object();
    error.clear();
    const auto fail = [&](const std::string& code, const std::string& status) {
        error = code;
        setStatus(status, 6.0);
        return false;
    };
    if (m_prefabEdit)
    {
        return fail("prefab_edit_active", "Finish prefab edit (Save or Close) before importing video");
    }
    std::error_code ec;
    if (videoPath.empty() || !std::filesystem::is_regular_file(videoPath, ec))
    {
        return fail("file_not_found", "Failed to import video: no such file");
    }
    const bool mpeg = isMpegVideoFile(videoPath);
    if (!mpeg && !isConvertibleVideoFile(videoPath))
    {
        return fail("not_video", "Not a video: .mpg, or .mp4, .mov, .webm, .avi, .mkv, .m4v, .wmv to convert");
    }
    const auto projectDir = scene().sourcePath().parent_path();
    if (projectDir.empty())
    {
        return fail("no_scene_path", "Failed to import video");
    }
    std::filesystem::path ffmpeg;
    if (!mpeg)
    {
        ffmpeg = findFfmpeg();
        if (ffmpeg.empty())
        {
            return fail(
                "ffmpeg_not_found",
                "Converting a video needs ffmpeg (ffmpeg.org) on the PATH, or convert it to .mpg yourself (docs/video.md)");
        }
    }
    std::filesystem::create_directories(projectDir / "videos", ec);
    const std::string base = ProjectLibrary::sanitizeId(pathToUtf8(videoPath.stem()));
    std::filesystem::path dest;
    std::string id;
    for (int i = 0; i < 10000 && dest.empty(); ++i)
    {
        const std::string candidate = i == 0 ? base : base + "_" + std::to_string(i + 1);
        const std::filesystem::path path = projectDir / "videos" / pathFromUtf8(candidate + ".mpg");
        if (!m_library.find(candidate) && !std::filesystem::exists(path, ec))
        {
            dest = path;
            id = candidate;
        }
    }
    if (dest.empty())
    {
        return fail("import_failed", "Failed to import video");
    }
    std::string sourceRelative;
    if (mpeg)
    {
        std::filesystem::copy_file(videoPath, dest, std::filesystem::copy_options::overwrite_existing, ec);
        if (ec)
        {
            return fail("import_failed", "Could not copy the video into the project");
        }
    }
    else
    {
        std::string archiveError;
        const std::filesystem::path underSource = std::filesystem::path("videos") / videoPath.filename();
        if (!archiveProjectSource(projectDir, videoPath, underSource, sourceRelative, archiveError))
        {
            return fail(archiveError.empty() ? "import_failed" : archiveError, "Failed to import video");
        }
        std::string convertError;
        if (!convertVideoToMpeg1(ffmpeg, videoPath, dest, options, convertError))
        {
            mh::logError("Video import: %s", convertError.c_str());
            return fail(convertError.empty() ? "convert_failed" : convertError, "Failed to convert the video");
        }
    }
    // What the game will read: it has to open as MPEG-1.
    mh::VideoStream check;
    if (!check.open(pathToUtf8(dest)))
    {
        std::filesystem::remove(dest, ec);
        return fail("not_mpeg1", "Not MPEG-1 video in an MPEG program stream: convert it (docs/video.md)");
    }
    const std::string file = std::string("videos/") + pathToUtf8(dest.filename());
    LibraryAsset asset;
    asset.id = id;
    asset.type = "video";
    asset.file = file;
    asset.name = id;
    asset.source = sourceRelative;
    if (!m_library.add(std::move(asset)))
    {
        return fail("library_update_failed", "Failed to update project.json");
    }
    out = {
        {"id", id},
        {"file", file},
        {"source", sourceRelative},
        {"type", "video"},
        {"converted", !mpeg},
        {"width", check.width()},
        {"height", check.height()},
        {"frameRate", check.frameRate()},
        {"duration", check.duration()},
        {"hasAudio", check.hasAudio()},
    };
    setStatus("Imported " + file, 3.0);
    return true;
}

void Editor::reimportSelectedLibraryAsset()
{
    if (m_prefabEdit)
    {
        setStatus("Finish prefab edit (Save or Close) before reimporting", 3.0);
        return;
    }
    if (m_selectedLibrary < 0 || m_selectedLibrary >= static_cast<int>(m_library.assets().size()))
    {
        return;
    }
    const LibraryAsset& selected = m_library.assets()[static_cast<std::size_t>(m_selectedLibrary)];
    if (selected.source.empty())
    {
        setStatus("No source file; this asset is cooked only", 4.0);
        return;
    }
    if (selected.type == "mesh")
    {
        refreshImportedMesh(selected.id);
    }
    else if (selected.type == "texture")
    {
        refreshImportedTexture(selected.id);
    }
    else if (selected.type == "audio")
    {
        refreshImportedAudio(selected.id);
    }
}

bool Editor::reimportLibraryAsset(
    const std::string& id,
    const float* scale,
    nlohmann::json& out,
    std::string& error,
    bool restoreMaterials,
    const bool* vertexColors)
{
    out = nlohmann::json::object();
    error.clear();
    if (m_prefabEdit)
    {
        error = "prefab_edit_active";
        setStatus("Finish prefab edit (Save or Close) before reimporting", 3.0);
        return false;
    }
    if (id.empty())
    {
        error = "id_required";
        return false;
    }
    LibraryAsset* asset = m_library.find(id);
    if (!asset)
    {
        error = "asset_not_found";
        return false;
    }
    if (vertexColors && asset->type != "mesh")
    {
        error = "vertex_colors_invalid";
        return false;
    }
    if (asset->type == "mesh")
    {
        const float scaleBefore = asset->importScale;
        const bool colorsBefore = asset->vertexColors;
        if (scale || vertexColors)
        {
            if (scale)
            {
                asset->importScale = *scale;
                if (m_importScaleEditId == id)
                {
                    m_importScaleEdit = *scale;
                }
            }
            if (vertexColors)
            {
                asset->vertexColors = *vertexColors;
            }
            if (!m_library.save())
            {
                error = "library_update_failed";
                setStatus("Failed to update project.json", 4.0);
                return false;
            }
        }
        // When each cooked file was last written, to tell after a reimport that fails whether
        // it had written them by then.
        const auto writtenAt = [this](const std::string& file) {
            std::filesystem::path path = pathFromUtf8(file);
            if (path.is_relative())
            {
                path = scene().sourcePath().parent_path() / path;
            }
            std::error_code missing;
            const std::filesystem::file_time_type at = std::filesystem::last_write_time(path, missing);
            return missing ? std::filesystem::file_time_type::min() : at;
        };
        std::vector<std::pair<std::string, std::filesystem::file_time_type>> cookedBefore;
        if (!asset->file.empty())
        {
            cookedBefore.emplace_back(asset->file, writtenAt(asset->file));
        }
        for (const LibraryPart& part : asset->parts)
        {
            if (!part.meshFile.empty())
            {
                cookedBefore.emplace_back(part.meshFile, writtenAt(part.meshFile));
            }
        }
        if (!refreshImportedMesh(id, &error, restoreMaterials))
        {
            if (error.empty())
            {
                error = "reimport_failed";
            }
            bool rewritten = false;
            for (const auto& cooked : cookedBefore)
            {
                rewritten = rewritten || writtenAt(cooked.first) != cooked.second;
            }
            // The library says what the cooked files are. Still the ones they were: what it
            // said of them. Written before the reimport failed: what they were written with,
            // which it already says.
            asset = m_library.findOfType(id, "mesh");
            if (asset && !rewritten && (scale || vertexColors) &&
                (asset->importScale != scaleBefore || asset->vertexColors != colorsBefore))
            {
                asset->importScale = scaleBefore;
                asset->vertexColors = colorsBefore;
                if (m_importScaleEditId == id)
                {
                    m_importScaleEdit = scaleBefore > 0.f ? scaleBefore : 1.f;
                }
                m_library.save();
            }
            return false;
        }
        asset = m_library.findOfType(id, "mesh");
        out = {
            {"id", id},
            {"type", "mesh"},
            {"file", asset ? asset->file : ""},
            {"source", asset ? asset->source : ""},
            {"importScale", asset && asset->importScale > 0.f ? asset->importScale : 1.f},
            {"vertexColors", asset ? asset->vertexColors : true},
            {"materialId", asset ? asset->materialId : ""},
        };
        return true;
    }
    if (asset->type == "texture")
    {
        if (scale)
        {
            error = "scale_invalid";
            return false;
        }
        if (!refreshImportedTexture(id, &error))
        {
            if (error.empty())
            {
                error = "reimport_failed";
            }
            return false;
        }
        asset = m_library.findOfType(id, "texture");
        out = {
            {"id", id},
            {"type", "texture"},
            {"file", asset ? asset->file : ""},
            {"source", asset ? asset->source : ""},
            {"colorSpace", asset && !asset->colorSpace.empty() ? asset->colorSpace : "srgb"},
            {"directX", asset ? asset->directXNormal : false},
        };
        return true;
    }
    if (asset->type == "audio")
    {
        if (scale)
        {
            error = "scale_invalid";
            return false;
        }
        if (!refreshImportedAudio(id, &error))
        {
            if (error.empty())
            {
                error = "reimport_failed";
            }
            return false;
        }
        asset = m_library.findOfType(id, "audio");
        out = {
            {"id", id},
            {"type", "audio"},
            {"file", asset ? asset->file : ""},
            {"source", asset ? asset->source : ""},
        };
        return true;
    }
    error = "asset_not_reimportable";
    return false;
}

bool Editor::refreshImportedMesh(const std::string& meshId, std::string* error, bool restoreMaterials)
{
    if (!reimportMeshFiles(meshId, error, restoreMaterials))
    {
        return false;
    }
    m_virtualRecookError.clear();
    LibraryAsset* asset = m_library.findOfType(meshId, "mesh");
    if (!asset)
    {
        return true;
    }
    if (!asset->virtualGeometry)
    {
        // A file left beside the mesh is of the mesh as it was.
        dropVirtualMeshFile(asset->id, asset->file);
        return true;
    }
    nlohmann::json cooked;
    std::string why;
    if (!cookVirtualMesh(*asset, cooked, why))
    {
        // The clusters there are of the mesh as it was: they go, and the mesh is drawn whole
        // until it is virtualized again. If the file cannot be removed either, the record
        // stays as it is, since the file is still what a scene draws.
        m_virtualRecookError = why.empty() ? "virtual_failed" : why;
        if (dropVirtualMeshFile(asset->id, asset->file))
        {
            asset->virtualGeometry = false;
            m_library.save();
        }
        setStatus(
            "Reimported " + meshId + ", but its virtualized form could not be cooked again (" + m_virtualRecookError +
                "): it is drawn whole",
            6.0);
    }
    return true;
}

bool Editor::dropVirtualMeshFile(const std::string& meshId, const std::string& meshFile)
{
    if (meshFile.empty())
    {
        return true;
    }
    const std::filesystem::path virtualPath = scene().virtualMeshFileOf(pathFromUtf8(meshFile));
    std::error_code ignored;
    if (virtualPath.empty() || !std::filesystem::exists(virtualPath, ignored))
    {
        return true;
    }
    // The open scene may hold the file open: it lets go of it first.
    scene().forgetVirtualMesh(meshId);
    std::filesystem::remove(virtualPath, ignored);
    const bool left = std::filesystem::exists(virtualPath, ignored);
    refreshCoarseColliders(meshId);
    return !left;
}

bool Editor::addImportedMesh(LibraryAsset mesh)
{
    const std::string id = mesh.id;
    const std::string file = mesh.file;
    if (!m_library.add(std::move(mesh)))
    {
        return false;
    }
    m_importedMeshIds.push_back(id);
    dropVirtualMeshFile(id, file);
    return true;
}

bool Editor::cookVirtualMesh(const LibraryAsset& asset, nlohmann::json& out, std::string& error)
{
    out = nlohmann::json::object();
    error.clear();
    if (asset.file.empty())
    {
        error = "mesh_file_missing";
        return false;
    }
    if (!asset.parts.empty())
    {
        error = "skinned_mesh";
        return false;
    }
    std::filesystem::path meshPath = pathFromUtf8(asset.file);
    if (meshPath.is_relative())
    {
        meshPath = scene().sourcePath().parent_path() / meshPath;
    }
    const std::unique_ptr<mh::Asset> loaded = mh::Asset::load(meshPath);
    const mh::Mesh* mesh = loaded ? loaded->mesh() : nullptr;
    if (!mesh || mesh->indexCount() < 3)
    {
        error = "mesh_load_failed";
        return false;
    }
    if (mesh->hasSkin())
    {
        error = "skinned_mesh";
        return false;
    }
    mh::VirtualMeshData data;
    if (!mh::buildVirtualMesh(*mesh, {}, data))
    {
        error = "virtual_build_failed";
        return false;
    }
    const std::filesystem::path virtualPath = scene().virtualMeshFileOf(pathFromUtf8(asset.file));
    // The open scene may be drawing the file there is: it lets go of it, and its nodes
    // read the new one when they are next drawn.
    scene().forgetVirtualMesh(asset.id);
    const bool written = mh::writeVirtualMesh(data, virtualPath);
    refreshCoarseColliders(asset.id);
    if (!written)
    {
        error = "virtual_write_failed";
        return false;
    }
    std::uint32_t levels = 0;
    std::uint64_t triangles = 0;
    for (const mh::VirtualCluster& cluster : data.clusters)
    {
        levels = std::max(levels, cluster.level + 1);
        triangles += cluster.triangleCount;
    }
    std::filesystem::path relative = pathFromUtf8(asset.file);
    relative.replace_extension(".mhvmesh");
    std::error_code sizeError;
    const std::uintmax_t bytes = std::filesystem::file_size(virtualPath, sizeError);
    out = {
        {"id", asset.id},
        {"virtual", true},
        {"file", mh::pathToUtf8(relative)},
        {"sourceTriangles", data.sourceTriangles},
        {"clusters", data.clusters.size()},
        {"levels", levels},
        {"triangles", triangles},
        {"proxyTriangles", data.proxyIndices.size() / 3},
        {"bytes", sizeError ? 0 : bytes},
    };
    return true;
}

bool Editor::setMeshVirtual(const std::string& id, bool on, nlohmann::json& out, std::string& error)
{
    out = nlohmann::json::object();
    error.clear();
    if (id.empty())
    {
        error = "id_required";
        return false;
    }
    LibraryAsset* asset = m_library.findOfType(id, "mesh");
    if (!asset)
    {
        error = "asset_not_found";
        return false;
    }
    if (on)
    {
        if (!cookVirtualMesh(*asset, out, error))
        {
            setStatus("Could not virtualize " + id + ": " + error, 4.0);
            return false;
        }
        setStatus(
            "Virtualized " + id + ": " + std::to_string(out.value("clusters", 0)) + " clusters over " +
                std::to_string(out.value("sourceTriangles", 0)) + " triangles",
            4.0);
    }
    else
    {
        if (!dropVirtualMeshFile(id, asset->file))
        {
            // Something else has it open (a game that is running): nothing changes.
            error = "virtual_remove_failed";
            setStatus("Could not remove the virtualized form of " + id + ": its file is in use", 4.0);
            return false;
        }
        out = {{"id", id}, {"virtual", false}};
        setStatus(id + " is no longer virtualized", 3.0);
    }
    if (asset->virtualGeometry != on)
    {
        asset->virtualGeometry = on;
        if (!m_library.save())
        {
            error = "library_update_failed";
            setStatus("Failed to update project.json", 4.0);
            return false;
        }
    }
    return true;
}

void Editor::refreshCoarseColliders(const std::string& meshId)
{
    std::vector<mh::Node*> stack{&scene().root()};
    while (!stack.empty())
    {
        mh::Node* node = stack.back();
        stack.pop_back();
        for (const auto& object : node->objects())
        {
            mh::Collider* collider = object ? object->asCollider() : nullptr;
            if (collider && collider->collisionMeshCoarse() && collider->collisionMeshId() == meshId)
            {
                collider->setCollisionMesh(meshId, scene().colliderMesh(meshId, true));
            }
        }
        for (const auto& child : node->children())
        {
            if (child)
            {
                stack.push_back(child.get());
            }
        }
    }
}

bool Editor::meshNodeToVirtual(mh::Node& node)
{
    mh::GameObject* mesh = nullptr;
    for (const auto& object : node.objects())
    {
        mh::GameObject* candidate = object ? object->asGameObject() : nullptr;
        if (candidate && !isTerrainManagedGameObject(node, *candidate))
        {
            mesh = mesh ? mesh : candidate;
        }
    }
    const std::string meshId = mesh ? scene().idOf(mesh->mesh()) : std::string();
    if (meshId.empty() || (mesh->mesh() && mesh->mesh()->hasSkin()))
    {
        return false;
    }
    auto drawn = std::make_unique<mh::VirtualGeometry>();
    drawn->setMeshId(meshId);
    std::vector<std::string> materials;
    for (const mh::Material* material : mesh->materials())
    {
        materials.push_back(material ? scene().idOf(material) : std::string());
    }
    while (!materials.empty() && materials.back().empty())
    {
        materials.pop_back();
    }
    drawn->setMaterialIds(std::move(materials));
    drawn->setDissolve(mesh->dissolve());
    drawn->setDissolveStyle(mesh->dissolveStyle());
    drawn->setDissolveEdgeColor(mesh->dissolveEdgeColor());
    drawn->setHighlight(mesh->highlight());
    drawn->setHighlightColor(mesh->highlightColor());
    drawn->setOutline(mesh->outline());
    drawn->setOutlineColor(mesh->outlineColor());
    if (!scene().removeObject(mesh))
    {
        return false;
    }
    node.attach(std::move(drawn));
    return true;
}

bool Editor::skinNodeMeshToChain(
    mh::Node& node, mh::ChainSkinOptions options, const std::string& axis, nlohmann::json& out, std::string& error)
{
    out = nlohmann::json::object();
    error.clear();
    const auto fail = [&](const char* code, const std::string& status) {
        error = code;
        setStatus(status, 6.0);
        return false;
    };
    if (m_prefabEdit)
    {
        return fail("prefab_edit_active", "Finish prefab edit (Save or Close) before giving a mesh bones");
    }
    if (scene().sourcePath().empty())
    {
        return fail("no_scene_path", "Save the scene before giving a mesh bones");
    }
    mh::GameObject* drawn = nullptr;
    for (const auto& object : node.objects())
    {
        drawn = drawn ? drawn : (object ? object->asGameObject() : nullptr);
    }
    mh::Mesh* source = drawn ? drawn->mesh() : nullptr;
    if (!source)
    {
        return fail("no_mesh_on_node", "The node draws no mesh");
    }
    // A tail animator finds its bones by name under the character, which may be a node over
    // this one: the nearest, from this node up, that has an Animator on it or on a child.
    // Over this node, a child with an Animator and a tree of its own is another creature,
    // and is passed by, as the tail animator passes it. Two meshes of one character cannot
    // both have a Tail0; two characters can.
    const auto animatorOn = [](const mh::Node& where) {
        for (const auto& object : where.objects())
        {
            if (object && object->asAnimator())
            {
                return true;
            }
        }
        return false;
    };
    mh::Node* character = &node;
    for (mh::Node* level = &node; level; level = level->parent())
    {
        bool animated = animatorOn(*level);
        for (const auto& child : level->children())
        {
            animated = animated || (child && animatorOn(*child) && (level == &node || child->children().empty()));
        }
        if (animated)
        {
            character = level;
            break;
        }
    }
    if (options.name.empty())
    {
        // The first that is free: Tail, TailB, TailC...
        options.name = "Tail";
        for (char letter = 'B'; letter <= 'Z' && character->find(options.name + "0"); ++letter)
        {
            options.name = std::string("Tail") + letter;
        }
    }
    if (character->find(options.name + "0"))
    {
        return fail("bones_exist", "The character already has a bone called " + options.name + "0");
    }
    if (options.points.empty() && (options.from - options.to).lengthSquared() < 1.0e-12f &&
        !mh::chainSkinLine(*source, axis.empty() ? std::string("auto") : axis, options.from, options.to))
    {
        return fail("bad_axis", "The axis is one of auto, x, -x, y, -y, z, -z");
    }
    mh::Mesh skinned;
    std::string why;
    if (!mh::skinMeshToChain(*source, options, skinned, &why))
    {
        return fail(why.empty() ? "skin_failed" : why.c_str(), "The mesh could not be given bones: " + why);
    }
    std::string stem = scene().idOf(source);
    stem = (stem.empty() ? node.name() : stem) + "_chain";
    for (char& c : stem)
    {
        if (!(std::isalnum(static_cast<unsigned char>(c)) || c == '_' || c == '-'))
        {
            c = '_';
        }
    }
    const std::string id = m_library.uniqueId(stem);
    const std::string fileName = id + ".mhmesh";
    const auto contentDir = scene().sourcePath().parent_path();
    const auto meshPath = projectCookedPath(contentDir, fileName);
    std::error_code ec;
    std::filesystem::create_directories(meshPath.parent_path(), ec);
    if (!mh::writeMeshBinary(skinned, meshPath))
    {
        return fail("write_failed", "Failed to write " + pathToUtf8(meshPath));
    }
    LibraryAsset asset;
    asset.id = id;
    asset.type = "mesh";
    asset.file = projectContentRelative(fileName);
    asset.name = id;
    if (!m_library.add(std::move(asset)) || !ensureMeshInScene(id) || !scene().mesh(id) || !scene().mesh(id)->skin())
    {
        return fail("library_failed", "Failed to add the mesh " + id + " to the library");
    }
    mh::Mesh* cooked = scene().mesh(id);
    drawn->setMesh(cooked);
    mh::addSkinNodes(node, *cooked->skin());
    // The skin is posed by an Animator on the node, over it or right under it.
    bool posed = false;
    for (const mh::Node* above = &node; above && !posed; above = above->parent())
    {
        for (const auto& object : above->objects())
        {
            posed = posed || (object && object->asAnimator());
        }
    }
    if (!posed)
    {
        scene().addAnimator(&node);
    }
    const std::size_t bones = cooked->skin()->bindings.size();
    const std::string first = options.name + "0";
    const std::string last = options.name + std::to_string(bones - 1);
    mh::Node* holder = scene().createTailAnimatorNode(&node, "Tail Animator");
    for (const auto& object : holder ? holder->objects() : node.objects())
    {
        if (mh::TailAnimator* tail = object ? object->asTailAnimator() : nullptr)
        {
            tail->setChains({{first, bones > 1 ? last : first}});
        }
    }
    out = {
        {"meshId", id},
        {"bones", static_cast<int>(bones)},
        {"firstBone", first},
        {"lastBone", last},
        {"tailAnimator", holder ? holder->name() : std::string()},
    };
    setStatus("Gave " + node.name() + " a chain of " + std::to_string(bones) + " bones", 4.0);
    return true;
}

bool Editor::virtualNodeToMesh(mh::Node& node)
{
    mh::VirtualGeometry* drawn = nullptr;
    for (const auto& object : node.objects())
    {
        drawn = drawn ? drawn : (object ? object->asVirtualGeometry() : nullptr);
    }
    if (!drawn || drawn->meshId().empty() || !ensureMeshInScene(drawn->meshId()))
    {
        return false;
    }
    mh::Mesh* mesh = scene().mesh(drawn->meshId());
    if (!mesh)
    {
        return false;
    }
    auto object = std::make_unique<mh::GameObject>();
    object->setMesh(mesh);
    for (const std::string& id : drawn->materialIds())
    {
        // One for each part, so every part keeps its place: a part with none takes the
        // first, and the first with none is untextured, as the virtual geometry drew them.
        mh::Material* material = !id.empty() && ensureMaterialInScene(id) ? scene().material(id) : nullptr;
        if (!material)
        {
            material = object->materials().empty() ? scene().untexturedMaterial() : object->materials().front();
        }
        if (!material)
        {
            return false;
        }
        object->addMaterial(material);
    }
    object->setDissolve(drawn->dissolve());
    object->setDissolveStyle(drawn->dissolveStyle());
    object->setDissolveEdgeColor(drawn->dissolveEdgeColor());
    object->setHighlight(drawn->highlight());
    object->setHighlightColor(drawn->highlightColor());
    object->setOutline(drawn->outline());
    object->setOutlineColor(drawn->outlineColor());
    if (!scene().removeObject(drawn))
    {
        return false;
    }
    node.attach(std::move(object));
    return true;
}

bool Editor::reimportMeshFiles(const std::string& meshId, std::string* error, bool restoreMaterials)
{
    if (error)
    {
        error->clear();
    }
    if (g_libraryPreviewLoadedId == meshId)
    {
        clearLibraryMeshPreviewCache();
    }
    LibraryAsset* asset = m_library.findOfType(meshId, "mesh");
    if (!asset)
    {
        if (error)
        {
            *error = "asset_not_found";
        }
        return false;
    }
    if (asset->source.empty())
    {
        if (error)
        {
            *error = "no_source";
        }
        setStatus("No source file; this asset is cooked only", 4.0);
        return false;
    }
    const auto contentDir = scene().sourcePath().parent_path();
    const std::filesystem::path sourcePath = contentDir / pathFromUtf8(asset->source);
    std::error_code ec;
    if (!std::filesystem::is_regular_file(sourcePath, ec))
    {
        if (error)
        {
            *error = "source_missing";
        }
        setStatus("Source file is missing: " + asset->source, 5.0);
        return false;
    }

    ModelAxis axis = ModelAxis::Yup;
    if (asset->axis == "blender")
    {
        axis = ModelAxis::BlenderZUp;
    }
    else if (asset->axis != "yup" && lowerExtensionUtf8(sourcePath) == ".blend")
    {
        axis = ModelAxis::BlenderZUp;
    }
    if (asset->axis.empty())
    {
        asset->axis = (axis == ModelAxis::BlenderZUp) ? "blender" : "yup";
        m_library.save();
    }

    const std::string materialId = asset->materialId.empty() ? asset->id + "_mat" : asset->materialId;
    const std::string meshFile = asset->file;
    const bool modelAsset = !asset->parts.empty();

    ModelImportRequest request;
    request.modelPath = sourcePath;
    request.contentDir = contentDir;
    request.meshId = meshId;
    request.materialId = materialId;
    request.axis = axis;
    request.archiveSource = false;
    request.fitOversized = false;
    request.scale = asset->importScale > 0.f ? asset->importScale : 1.f;
    request.extractMaps = !asset->sharedMaterial;
    request.vertexColors = asset->vertexColors;
    if (modelAsset)
    {
        // A set mesh output flattens the character back into that one file.
        request.sourceNode.clear();
        request.sourceMaterial = -1;
    }
    else
    {
        request.sourceNode = asset->sourceNode;
        request.sourceMaterial = asset->sourceMaterial;
        if (!meshFile.empty())
        {
            std::filesystem::path meshPath = pathFromUtf8(meshFile);
            if (meshPath.is_relative())
            {
                meshPath = contentDir / meshPath;
            }
            request.meshOutput = meshPath;
        }
    }

    auto storedSource = [&](const char* slot) -> std::filesystem::path {
        const auto it = asset->textureSources.find(slot);
        if (it == asset->textureSources.end() || it->second.empty())
        {
            return {};
        }
        std::filesystem::path path = pathFromUtf8(it->second);
        if (path.is_relative())
        {
            path = contentDir / path;
        }
        return path;
    };
    request.albedoSourceFile = storedSource("albedo");
    request.normalSourceFile = storedSource("normal");
    if (!modelAsset && !asset->sourceNode.empty())
    {
        if (const LibraryAsset* mat = m_library.findOfType(materialId, "material"))
        {
            auto cookedSlot = [&](const char* slot) -> std::filesystem::path {
                const auto found = mat->textures.find(slot);
                if (found == mat->textures.end() || found->second.empty())
                {
                    return {};
                }
                std::filesystem::path path = pathFromUtf8(found->second);
                if (path.is_relative())
                {
                    path = contentDir / path;
                }
                return path;
            };
            request.albedoOutput = cookedSlot("albedo");
            request.normalOutput = cookedSlot("normal");
        }
    }

    const ModelImportResult imported = importModelFile(request);
    if (!imported.ok)
    {
        if (error)
        {
            *error = imported.error.empty() ? "reimport_failed" : imported.error;
        }
        setStatus(imported.error.empty() ? "Reimport failed" : imported.error, 5.0);
        if (!imported.error.empty())
        {
            mh::logError("%s", imported.error.c_str());
        }
        return false;
    }

    if (modelAsset)
    {
        if (imported.parts.empty())
        {
            if (error)
            {
                *error = "reimport_failed";
            }
            setStatus("Reimport did not keep the node tree", 5.0);
            return false;
        }
        std::vector<LibraryPart> nextParts;
        nextParts.reserve(imported.parts.size());
        for (const ImportedPart& part : imported.parts)
        {
            nextParts.push_back(libraryPartFromImport(part));
        }
        LibraryAsset* meshAsset = m_library.findOfType(meshId, "mesh");
        if (!meshAsset)
        {
            if (error)
            {
                *error = "asset_not_found";
            }
            return false;
        }
        // A mesh the library had somewhere else than where the importer writes it (moved or
        // renamed since it was brought in, with the content browser or move_file) goes back
        // there: the scenes and the prefabs name it by that file.
        // A cooked file may be asked about twice (a part of the model and the model itself):
        // the second time it is where the first put it.
        std::map<std::string, std::string> placed;
        const auto keepPlace = [&](const std::string& was, const std::string& cooked) -> std::string {
            if (was.empty() || cooked.empty())
            {
                return cooked;
            }
            const auto absolute = [&](const std::string& file) {
                std::filesystem::path path = pathFromUtf8(file);
                return (path.is_relative() ? contentDir / path : path).lexically_normal();
            };
            const std::filesystem::path wasPath = absolute(was);
            const std::filesystem::path cookedPath = absolute(cooked);
            std::error_code ec;
            const auto key = [](const std::filesystem::path& path) {
                std::string text = pathToUtf8(path);
                std::transform(text.begin(), text.end(), text.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
                return text;
            };
            if (const auto already = placed.find(key(cookedPath)); already != placed.end())
            {
                return already->second;
            }
            if (key(wasPath) == key(cookedPath) || !std::filesystem::is_regular_file(cookedPath, ec))
            {
                return cooked;
            }
            std::filesystem::create_directories(wasPath.parent_path(), ec);
            ec.clear();
            std::filesystem::rename(cookedPath, wasPath, ec);
            if (ec)
            {
                return cooked;
            }
            placed[key(cookedPath)] = was;
            // Its virtualized form is found beside it, by its name.
            std::filesystem::path cookedVirtual = cookedPath;
            std::filesystem::path wasVirtual = wasPath;
            cookedVirtual.replace_extension(".mhvmesh");
            wasVirtual.replace_extension(".mhvmesh");
            if (std::filesystem::is_regular_file(cookedVirtual, ec))
            {
                std::filesystem::rename(cookedVirtual, wasVirtual, ec);
            }
            return was;
        };
        for (LibraryPart& part : nextParts)
        {
            for (const LibraryPart& had : meshAsset->parts)
            {
                if (!part.meshId.empty() && had.meshId == part.meshId)
                {
                    part.meshFile = keepPlace(had.meshFile, part.meshFile);
                    break;
                }
            }
        }
        meshAsset->parts = nextParts;
        meshAsset->file = keepPlace(meshAsset->file, imported.meshFile);
        meshAsset->importScale = imported.importScale > 0.f ? imported.importScale : 1.f;
        if (!m_library.save())
        {
            if (error)
            {
                *error = "library_update_failed";
            }
            setStatus("Failed to update project.json", 4.0);
            return false;
        }
        for (const LibraryPart& part : nextParts)
        {
            if (part.meshId.empty() || part.meshFile.empty())
            {
                continue;
            }
            std::filesystem::path partPath = pathFromUtf8(part.meshFile);
            if (partPath.is_relative())
            {
                partPath = contentDir / partPath;
            }
            replaceLiveMesh(scene(), part.meshId, partPath);
        }
        std::string status = "Reimported " + meshId;
        if (std::fabs(imported.importScale - 1.f) > 1.0e-6f)
        {
            char scaleText[64];
            std::snprintf(scaleText, sizeof(scaleText), " at scale %.4g", imported.importScale);
            status += scaleText;
        }
        if (!imported.clipFiles.empty())
        {
            status += " + " + std::to_string(imported.clipFiles.size()) +
                      (imported.clipFiles.size() == 1 ? " clip" : " clips");
        }
        if (imported.skinned)
        {
            status += " + skin, one asset";
        }
        if (!imported.warning.empty())
        {
            status += " (" + imported.warning + ")";
        }
        setStatus(status, imported.warning.empty() ? 3.0 : 5.0);
        return true;
    }

    const std::filesystem::path cookedMesh = request.meshOutput.empty()
        ? projectCookedPath(contentDir, meshId + ".mhmesh")
        : request.meshOutput;
    replaceLiveMesh(scene(), meshId, cookedMesh);

    bool libraryDirty = false;
    if (LibraryAsset* meshAsset = m_library.findOfType(meshId, "mesh"))
    {
        if (meshAsset->materialId.empty() && (!imported.albedoFile.empty() || !imported.normalFile.empty()))
        {
            meshAsset->materialId = imported.materialId.empty() ? materialId : imported.materialId;
            libraryDirty = true;
        }
        if (!imported.albedoSource.empty() && meshAsset->textureSources["albedo"] != imported.albedoSource)
        {
            meshAsset->textureSources["albedo"] = imported.albedoSource;
            libraryDirty = true;
        }
        if (!imported.normalSource.empty() && meshAsset->textureSources["normal"] != imported.normalSource)
        {
            meshAsset->textureSources["normal"] = imported.normalSource;
            libraryDirty = true;
        }
        const float baked = imported.importScale > 0.f ? imported.importScale : 1.f;
        if (std::fabs(meshAsset->importScale - baked) > 1.0e-6f)
        {
            meshAsset->importScale = baked;
            libraryDirty = true;
        }
    }
    if (!imported.materials.empty())
    {
        if (LibraryAsset* meshAsset = m_library.findOfType(meshId, "mesh"))
        {
            const std::vector<std::string> ids =
                imported.parts.empty() ? std::vector<std::string>{} : imported.parts.front().materialIds;
            if (ids.size() > 1 && meshAsset->materialIds != ids)
            {
                meshAsset->materialIds = ids;
                libraryDirty = true;
            }
            if (meshAsset->materialId.empty() && !ids.empty())
            {
                meshAsset->materialId = ids.front();
                libraryDirty = true;
            }
        }
        for (const ImportedMaterial& mat : imported.materials)
        {
            LibraryAsset* existing = m_library.findOfType(mat.id, "material");
            if (!existing || restoreMaterials)
            {
                if (!existing)
                {
                    LibraryAsset created;
                    created.id = mat.id;
                    created.type = "material";
                    created.name = mat.id;
                    storeImportedMaterial(created, mat, scene().visualStyle());
                    m_library.add(std::move(created));
                }
                else
                {
                    storeImportedMaterial(*existing, mat, scene().visualStyle());
                }
                libraryDirty = true;
                if (mh::Material* live = scene().material(mat.id))
                {
                    const LibraryAsset* stored = m_library.findOfType(mat.id, "material");
                    const std::string shader = importShaderFor(scene().visualStyle(), mat.cutout);
                    live->setShader(shader);
                    live->setAlbedoColor({mat.albedoColor[0], mat.albedoColor[1], mat.albedoColor[2]});
                    live->setMetallic(mat.metallic);
                    live->setRoughness(mat.roughness);
                    if (stored)
                    {
                        copyLibrarySurface(*live, *stored);
                    }
                    const char* colorSlot = importColorSlot(shader);
                    if (!mat.albedoFile.empty())
                    {
                        scene().setMaterialTexture(live, colorSlot, mat.albedoFile, renderer());
                    }
                    if (!mat.normalFile.empty())
                    {
                        scene().setMaterialTexture(live, "normal", mat.normalFile, renderer());
                    }
                    if (!mat.metallicFile.empty())
                    {
                        scene().setMaterialTexture(live, "metallic", mat.metallicFile, renderer());
                    }
                    if (!mat.roughnessFile.empty())
                    {
                        scene().setMaterialTexture(live, "roughness", mat.roughnessFile, renderer());
                    }
                }
            }
            else
            {
                const char* colorSlot = importColorSlot(existing->shader);
                if (assignImportedMap(
                        *existing, colorSlot, mat.albedoFile, mat.albedoSource, mh::ColorSpace::sRGB))
                {
                    libraryDirty = true;
                }
                if (assignImportedMap(
                        *existing, "normal", mat.normalFile, mat.normalSource, mh::ColorSpace::Linear))
                {
                    libraryDirty = true;
                }
                if (mh::Material* live = scene().material(mat.id))
                {
                    const char* liveSlot = importColorSlot(live->shader());
                    if (!mat.albedoFile.empty())
                    {
                        scene().setMaterialTexture(live, liveSlot, mat.albedoFile, renderer());
                    }
                    if (!mat.normalFile.empty())
                    {
                        scene().setMaterialTexture(live, "normal", mat.normalFile, renderer());
                    }
                }
            }
            if (!mat.albedoFile.empty())
            {
                rebindFileTexture(mat.albedoFile);
            }
            if (!mat.normalFile.empty())
            {
                rebindFileTexture(mat.normalFile);
            }
            if (!mat.metallicFile.empty())
            {
                rebindFileTexture(mat.metallicFile);
            }
            if (!mat.roughnessFile.empty())
            {
                rebindFileTexture(mat.roughnessFile);
            }
        }
    }
    else if (!imported.albedoFile.empty() || !imported.normalFile.empty())
    {
        LibraryAsset* mat = m_library.findOfType(materialId, "material");
        if (!mat && !imported.materialId.empty())
        {
            LibraryAsset created;
            created.id = imported.materialId;
            created.type = "material";
            created.shader = "gbuffer";
            created.name = imported.materialId;
            assignImportedMap(created, "albedo", imported.albedoFile, imported.albedoSource, mh::ColorSpace::sRGB);
            assignImportedMap(created, "normal", imported.normalFile, imported.normalSource, mh::ColorSpace::Linear);
            m_library.add(std::move(created));
        }
        else if (mat)
        {
            if (assignImportedMap(*mat, "albedo", imported.albedoFile, imported.albedoSource, mh::ColorSpace::sRGB))
            {
                libraryDirty = true;
            }
            if (assignImportedMap(*mat, "normal", imported.normalFile, imported.normalSource, mh::ColorSpace::Linear))
            {
                libraryDirty = true;
            }
        }
        if (mh::Material* liveMat = scene().material(materialId))
        {
            if (!imported.albedoFile.empty())
            {
                scene().setMaterialTexture(liveMat, "albedo", imported.albedoFile, renderer());
            }
            if (!imported.normalFile.empty())
            {
                scene().setMaterialTexture(liveMat, "normal", imported.normalFile, renderer());
            }
        }
    }
    if (libraryDirty)
    {
        m_library.save();
    }
    if (!imported.albedoFile.empty())
    {
        rebindFileTexture(imported.albedoFile);
    }
    if (!imported.normalFile.empty())
    {
        rebindFileTexture(imported.normalFile);
    }

    std::string status = "Reimported " + meshId;
    if (std::fabs(imported.importScale - 1.f) > 1.0e-6f)
    {
        char scaleText[64];
        std::snprintf(scaleText, sizeof(scaleText), " at scale %.4g", imported.importScale);
        status += scaleText;
    }
    if (!imported.clipFiles.empty())
    {
        status += " + " + std::to_string(imported.clipFiles.size()) +
                  (imported.clipFiles.size() == 1 ? " clip" : " clips");
    }
    if (imported.skinned)
    {
        status += " + skin";
    }
    if (!imported.warning.empty())
    {
        status += " (" + imported.warning + ")";
    }
    setStatus(status, imported.warning.empty() ? 3.0 : 5.0);
    return true;
}

void Editor::rebindFileTexture(const std::string& relativeFile)
{
    if (relativeFile.empty())
    {
        return;
    }
    const std::string key = forwardSlashes(relativeFile);
    scene().invalidateFileTexture(relativeFile);
    if (key != relativeFile)
    {
        scene().invalidateFileTexture(key);
    }
    const char* slots[] = {"albedo", "diffuse", "baseColor", "normal", "metallic", "roughness", "faceMask"};
    for (const std::string& matId : scene().materialAssetIds())
    {
        mh::Material* material = scene().material(matId);
        if (!material)
        {
            continue;
        }
        for (const char* slot : slots)
        {
            const std::string current = scene().materialTextureFile(material, slot);
            if (!current.empty() && forwardSlashes(current) == key)
            {
                scene().setMaterialTexture(material, slot, current, renderer());
            }
        }
    }
    rebindTerrainLayers(scene(), scene().root(), key);
}

bool Editor::refreshImportedTexture(const std::string& textureId, std::string* error)
{
    if (error)
    {
        error->clear();
    }
    LibraryAsset* asset = m_library.findOfType(textureId, "texture");
    if (!asset)
    {
        if (error)
        {
            *error = "asset_not_found";
        }
        return false;
    }
    if (asset->source.empty())
    {
        if (error)
        {
            *error = "no_source";
        }
        setStatus("No source file; this asset is cooked only", 4.0);
        return false;
    }
    const auto contentDir = scene().sourcePath().parent_path();
    const std::filesystem::path sourcePath = contentDir / pathFromUtf8(asset->source);
    std::error_code ec;
    if (!std::filesystem::is_regular_file(sourcePath, ec))
    {
        if (error)
        {
            *error = "source_missing";
        }
        setStatus("Source file is missing: " + asset->source, 5.0);
        return false;
    }
    if (asset->file.empty())
    {
        if (error)
        {
            *error = "reimport_failed";
        }
        setStatus("Reimport failed", 4.0);
        return false;
    }
    forgetLibraryThumb(asset->file);
    std::filesystem::path dest = pathFromUtf8(asset->file);
    if (dest.is_relative())
    {
        dest = contentDir / dest;
    }
    const std::string fileName = asset->file;
    const mh::ColorSpace space = colorSpaceFromJsonId(asset->colorSpace);
    const bool directX = asset->directXNormal;
    std::string cookError;
    if (!cookImageFile(sourcePath, dest, space, directX, cookError))
    {
        if (error)
        {
            *error = cookError.empty() ? "reimport_failed" : cookError;
        }
        setStatus(cookError.empty() ? "Reimport failed" : cookError, 4.0);
        return false;
    }
    const std::string cookedName = genericUtf8Path(dest.filename());
    rebindFileTexture(fileName);
    if (cookedName != fileName)
    {
        rebindFileTexture(cookedName);
    }
    setStatus("Reimported " + textureId, 3.0);
    return true;
}

bool Editor::refreshImportedAudio(const std::string& audioId, std::string* error)
{
    if (error)
    {
        error->clear();
    }
    LibraryAsset* asset = m_library.findOfType(audioId, "audio");
    if (!asset)
    {
        if (error)
        {
            *error = "asset_not_found";
        }
        return false;
    }
    if (asset->source.empty())
    {
        if (error)
        {
            *error = "no_source";
        }
        setStatus("No source file; this asset is cooked only", 4.0);
        return false;
    }
    const auto projectDir = scene().sourcePath().parent_path();
    const std::filesystem::path sourcePath = projectDir / pathFromUtf8(asset->source);
    std::error_code ec;
    if (!std::filesystem::is_regular_file(sourcePath, ec))
    {
        if (error)
        {
            *error = "source_missing";
        }
        setStatus("Source file is missing: " + asset->source, 5.0);
        return false;
    }
    if (asset->file.empty())
    {
        if (error)
        {
            *error = "reimport_failed";
        }
        setStatus("Reimport failed", 4.0);
        return false;
    }
    if (lowerExtensionUtf8(sourcePath) != lowerExtensionUtf8(pathFromUtf8(asset->file)))
    {
        if (error)
        {
            *error = "reimport_failed";
        }
        setStatus("Source extension does not match the clip", 4.0);
        return false;
    }
    std::filesystem::path dest = pathFromUtf8(asset->file);
    if (dest.is_relative())
    {
        dest = projectDir / dest;
    }
    std::filesystem::create_directories(dest.parent_path(), ec);
    std::filesystem::copy_file(sourcePath, dest, std::filesystem::copy_options::overwrite_existing, ec);
    if (ec)
    {
        if (error)
        {
            *error = "reimport_failed";
        }
        setStatus("Reimport failed", 4.0);
        return false;
    }
    setStatus("Reimported " + audioId, 3.0);
    return true;
}

void Editor::reimportMaterialSlot(mh::Material& material, const char* slot)
{
    if (!slot)
    {
        return;
    }
    const std::string id = scene().idOf(&material);
    LibraryAsset* asset = m_library.findOfType(id, "material");
    if (!asset)
    {
        setStatus("No source file; this asset is cooked only", 4.0);
        return;
    }
    const auto sourceIt = asset->textureSources.find(slot);
    if (sourceIt == asset->textureSources.end() || sourceIt->second.empty())
    {
        setStatus("No source file; this asset is cooked only", 4.0);
        return;
    }
    const std::string sourceRel = sourceIt->second;
    const auto contentDir = scene().sourcePath().parent_path();
    const std::filesystem::path sourcePath = contentDir / pathFromUtf8(sourceRel);
    std::error_code ec;
    if (!std::filesystem::is_regular_file(sourcePath, ec))
    {
        setStatus("Source file is missing: " + sourceRel, 5.0);
        return;
    }
    std::string cooked = scene().materialTextureFile(&material, slot);
    if (cooked.empty())
    {
        const auto tex = asset->textures.find(slot);
        if (tex != asset->textures.end())
        {
            cooked = tex->second;
        }
    }
    if (cooked.empty())
    {
        cooked = ProjectLibrary::sanitizeId(id + "_" + slot) + ".png";
    }
    std::filesystem::path dest = pathFromUtf8(cooked);
    if (dest.is_relative())
    {
        dest = contentDir / dest;
    }
    mh::ColorSpace space = colorSpaceForTextureSlot(slot);
    const auto spaceIt = asset->textureColorSpaces.find(slot);
    if (spaceIt != asset->textureColorSpaces.end())
    {
        space = colorSpaceFromJsonId(spaceIt->second);
    }
    bool directX = false;
    const auto dxIt = asset->textureDirectX.find(slot);
    if (dxIt != asset->textureDirectX.end())
    {
        directX = dxIt->second;
    }
    std::string error;
    if (!cookImageFile(sourcePath, dest, space, directX, error))
    {
        setStatus(error.empty() ? "Reimport failed" : error, 4.0);
        return;
    }
    const std::string cookedRel = forwardSlashes(cooked);
    const std::string cookedName = genericUtf8Path(dest.filename());
    if (!scene().setMaterialTexture(&material, slot, cookedRel, renderer()))
    {
        setStatus("Failed to load texture", 2.5);
        return;
    }
    syncLibraryMaterial(material);
    rebindFileTexture(cookedRel);
    if (cookedName != cookedRel)
    {
        rebindFileTexture(cookedName);
    }
    setStatus("Reimported " + cookedRel, 3.0);
}

void Editor::beginRenameSelectedLibraryAsset()
{
    if (m_prefabEdit)
    {
        setStatus("Finish prefab edit (Save or Close) before renaming library assets", 3.0);
        return;
    }
    if (m_selectedLibrary < 0 || m_selectedLibrary >= static_cast<int>(m_library.assets().size()))
    {
        return;
    }
    const LibraryAsset& selected = m_library.assets()[static_cast<std::size_t>(m_selectedLibrary)];
    if (selected.type != "mesh" && selected.type != "prefab" && selected.type != "texture"
        && selected.type != "audio")
    {
        return;
    }
    std::snprintf(m_renameAssetId, sizeof(m_renameAssetId), "%s", selected.id.c_str());
    m_openRenameAssetPopup = true;
}

namespace editor_detail
{

bool isPrimitiveAssetId(const std::string& id)
{
    return id == primitiveId(PrimitiveKind::Cube) || id == primitiveId(PrimitiveKind::Pyramid) ||
           id == primitiveId(PrimitiveKind::Sphere) || id == primitiveId(PrimitiveKind::Cone);
}

PrimitiveKind primitiveKindForId(const std::string& id)
{
    if (id == primitiveId(PrimitiveKind::Pyramid))
    {
        return PrimitiveKind::Pyramid;
    }
    if (id == primitiveId(PrimitiveKind::Sphere))
    {
        return PrimitiveKind::Sphere;
    }
    if (id == primitiveId(PrimitiveKind::Cone))
    {
        return PrimitiveKind::Cone;
    }
    return PrimitiveKind::Cube;
}

} // namespace

bool Editor::remapOpenSceneAssetId(const std::string& oldId, const std::string& newId)
{
    if (oldId.empty() || newId.empty() || oldId == newId)
    {
        return true;
    }
    if (!scene().hasAsset(oldId))
    {
        return true;
    }
    if (!scene().renameAsset(oldId, newId))
    {
        mh::logError("Failed to remap open-scene asset '%s' -> '%s'", oldId.c_str(), newId.c_str());
        return false;
    }
    return true;
}

bool Editor::renameSelectedLibraryAsset()
{
    if (m_selectedLibrary < 0 || m_selectedLibrary >= static_cast<int>(m_library.assets().size()))
    {
        return false;
    }
    const LibraryAsset& selected = m_library.assets()[static_cast<std::size_t>(m_selectedLibrary)];
    if (selected.type != "mesh" && selected.type != "prefab" && selected.type != "texture"
        && selected.type != "audio")
    {
        return false;
    }
    const bool prefab = selected.type == "prefab";
    const bool libraryOnly = prefab || selected.type == "texture" || selected.type == "audio";
    const std::string oldId = selected.id;
    const std::string requested = m_renameAssetId;
    if (requested.empty())
    {
        setStatus("Rename rejected: empty id", 3.0);
        return false;
    }
    const std::string newId = ProjectLibrary::sanitizeId(requested);
    if (newId == oldId)
    {
        setStatus("Id unchanged", 2.0);
        return true;
    }
    // Clash-check library AND open scene before any write (scene-only catalog
    // ids like cube/pyramid/rock must block a library rename onto them).
    if (m_library.find(newId) || scene().hasAsset(newId) || isPrimitiveAssetId(newId))
    {
        setStatus("Rename rejected: id already in use (or invalid)", 3.5);
        return false;
    }

    // Scene-first: in-memory remap before project.json write. On library failure,
    // roll the scene back so we never claim success with a skewed catalog.
    // Prefab ids are project.json only; instances in the scene keep their node names.
    const bool sceneHadAsset = !libraryOnly && scene().hasAsset(oldId);
    if (!libraryOnly && !remapOpenSceneAssetId(oldId, newId))
    {
        setStatus("Rename failed: could not remap open scene", 4.0);
        return false;
    }
    if (!m_library.rename(oldId, newId))
    {
        if (sceneHadAsset && !remapOpenSceneAssetId(newId, oldId))
        {
            mh::logError(
                "Failed to roll back open-scene remap '%s' -> '%s' after library rename failed",
                newId.c_str(),
                oldId.c_str());
            setStatus("Rename failed; reload scene (catalog may be skewed)", 5.0);
            return false;
        }
        setStatus("Rename failed", 3.0);
        return false;
    }
    if (prefab)
    {
        const auto it = m_prefabIsUiCache.find(oldId);
        if (it != m_prefabIsUiCache.end())
        {
            const bool isUi = it->second;
            m_prefabIsUiCache.erase(it);
            m_prefabIsUiCache[newId] = isUi;
        }
        // The nodes of the open scene linked to it follow the new id, and the scene reads
        // the project's prefabs again. The files of other scenes keep the old id.
        const std::function<void(mh::Node&)> relink = [&](mh::Node& node) {
            if (node.prefabLink() == oldId)
            {
                node.setPrefabLink(newId);
            }
            for (const auto& child : node.children())
            {
                if (child)
                {
                    relink(*child);
                }
            }
        };
        relink(scene().root());
        scene().clearPrefabCatalog();
    }
    m_contentStale = true;
    setStatus("Renamed '" + oldId + "' to '" + newId + "'", 3.0);
    return true;
}

namespace editor_detail
{

// optional: the meshes the prefab goes in without, their object drawing nothing: those of a
// list of copies and of a virtual geometry.
void collectPrefabAssets(
    const nlohmann::json& node,
    std::vector<std::string>& meshes,
    std::vector<std::string>& materials,
    std::vector<std::string>& optional)
{
    if (!node.is_object())
    {
        return;
    }
    if (node.contains("objects") && node["objects"].is_array())
    {
        for (const auto& object : node["objects"])
        {
            if (!object.is_object())
            {
                continue;
            }
            std::string type;
            if (object.contains("type") && object["type"].is_string())
            {
                type = object["type"].get<std::string>();
            }
            if (type == "mesh" && object.contains("id") && object["id"].is_string())
            {
                const std::string id = object["id"].get<std::string>();
                if (!id.empty())
                {
                    meshes.push_back(id);
                }
            }
            // Particles drawn as a mesh, a list of copies of a mesh and a virtual geometry name
            // theirs under `mesh`.
            if ((type == "particles" || type == "meshInstances" || type == "virtualGeometry")
                && object.contains("mesh") && object["mesh"].is_string())
            {
                const std::string mesh = object["mesh"].get<std::string>();
                if (!mesh.empty())
                {
                    (type == "particles" ? meshes : optional).push_back(mesh);
                }
            }
            // A destructible: the mesh it is cut from and the material of its inside. Its
            // other materials are under `materials`, as a mesh's are.
            if (type == "destructible")
            {
                if (object.contains("mesh") && object["mesh"].is_string() && !object["mesh"].get<std::string>().empty())
                {
                    meshes.push_back(object["mesh"].get<std::string>());
                }
                if (object.contains("insideMaterial") && object["insideMaterial"].is_string() && !object["insideMaterial"].get<std::string>().empty())
                {
                    materials.push_back(object["insideMaterial"].get<std::string>());
                }
            }
            if (object.contains("material") && object["material"].is_string())
            {
                const std::string id = object["material"].get<std::string>();
                if (!id.empty())
                {
                    materials.push_back(id);
                }
            }
            if (object.contains("materials") && object["materials"].is_array())
            {
                for (const auto& material : object["materials"])
                {
                    if (material.is_string() && !material.get<std::string>().empty())
                    {
                        materials.push_back(material.get<std::string>());
                    }
                }
            }
        }
    }
    if (node.contains("children") && node["children"].is_array())
    {
        for (const auto& child : node["children"])
        {
            collectPrefabAssets(child, meshes, materials, optional);
        }
    }
}

} // namespace

bool Editor::ensurePrefabDependencies(const nlohmann::json& nodeJson, std::string& missing)
{
    std::vector<std::string> meshes;
    std::vector<std::string> materials;
    std::vector<std::string> optional;
    collectPrefabAssets(nodeJson, meshes, materials, optional);
    const auto bringMesh = [this](const std::string& id) {
        if (scene().mesh(id) || ensureMeshInScene(id))
        {
            return true;
        }
        if (!isPrimitiveAssetId(id))
        {
            return false;
        }
        const PrimitiveKind kind = primitiveKindForId(id);
        const auto contentDir = scene().sourcePath().parent_path();
        const std::string relativeFile = projectContentRelative(primitiveFileName(kind));
        const auto meshPath = projectCookedPath(contentDir, primitiveFileName(kind));
        std::error_code ec;
        std::filesystem::create_directories(meshPath.parent_path(), ec);
        if (!std::filesystem::exists(meshPath, ec) && !writePrimitiveMesh(meshPath, kind))
        {
            return false;
        }
        return scene().addMeshAsset(id, relativeFile);
    };
    for (const std::string& id : meshes)
    {
        if (!bringMesh(id))
        {
            missing = "mesh '" + id + "'";
            return false;
        }
    }
    // Brought when the library has them; without, the prefab goes in and that object draws
    // nothing.
    for (const std::string& id : optional)
    {
        bringMesh(id);
    }
    for (const std::string& id : materials)
    {
        if (scene().material(id) || ensureMaterialInScene(id))
        {
            continue;
        }
        missing = "material '" + id + "'";
        return false;
    }
    return true;
}

bool buildSelectedUiPrefab(
    const mh::ui::Document& source, int rootIndex, mh::ui::Document& prefab)
{
    const auto& widgets = source.widgets;
    if (rootIndex < 0 || rootIndex >= static_cast<int>(widgets.size()))
    {
        return false;
    }
    std::vector<int> order;
    std::vector<char> seen(widgets.size(), 0);
    std::function<void(int)> walk = [&](int index) {
        if (index < 0 || index >= static_cast<int>(widgets.size()) || seen[static_cast<std::size_t>(index)])
        {
            return;
        }
        seen[static_cast<std::size_t>(index)] = 1;
        order.push_back(index);
        const std::string& id = widgets[static_cast<std::size_t>(index)].id;
        if (!id.empty())
        {
            for (int i = 0; i < static_cast<int>(widgets.size()); ++i)
            {
                if (widgets[static_cast<std::size_t>(i)].parentId == id)
                {
                    walk(i);
                }
            }
        }
        for (const std::string& contentId : widgets[static_cast<std::size_t>(index)].scrollContent)
        {
            if (contentId.empty())
            {
                continue;
            }
            for (int i = 0; i < static_cast<int>(widgets.size()); ++i)
            {
                if (widgets[static_cast<std::size_t>(i)].id == contentId)
                {
                    walk(i);
                }
            }
        }
    };
    walk(rootIndex);

    prefab = mh::ui::Document{};
    prefab.kind = "ui";
    prefab.name = widgets[static_cast<std::size_t>(rootIndex)].id;
    prefab.referenceHeight = source.referenceHeight;
    std::unordered_set<std::string> atlasIds;
    for (int index : order)
    {
        mh::ui::DocumentWidget copy = widgets[static_cast<std::size_t>(index)];
        if (index == rootIndex)
        {
            copy.parentId.clear();
        }
        if (!copy.atlas.empty())
        {
            atlasIds.insert(copy.atlas);
        }
        prefab.widgets.push_back(std::move(copy));
    }
    for (const mh::ui::DocumentAtlas& atlas : source.atlases)
    {
        if (atlasIds.count(atlas.id) != 0)
        {
            prefab.atlases.push_back(atlas);
        }
    }
    return true;
}

bool Editor::saveSelectedUiPrefab(std::string* outPrefabId)
{
    if (outPrefabId)
    {
        outPrefabId->clear();
    }
    if (!uiSelectionActive())
    {
        setStatus("Select a UI widget to save as a prefab", 3.0);
        return false;
    }
    std::filesystem::path contentDir;
    if (!scene().sourcePath().empty())
    {
        contentDir = scene().sourcePath().parent_path();
    }
    else if (!m_uiDocumentPath.empty())
    {
        contentDir = m_uiDocumentPath.parent_path().parent_path();
    }
    if (contentDir.empty())
    {
        setStatus("Save a scene or UI document before creating a prefab", 4.0);
        return false;
    }

    mh::ui::Document prefab;
    if (!buildSelectedUiPrefab(m_uiDocument, m_selectedUiWidget, prefab))
    {
        setStatus("Select a UI widget to save as a prefab", 3.0);
        return false;
    }

    const std::string stem = prefab.name.empty() ? "UiPrefab" : prefab.name;
    std::string id = ProjectLibrary::sanitizeId(stem);
    for (int i = 2; m_library.find(id) || scene().hasAsset(id) || isPrimitiveAssetId(id); ++i)
    {
        id = ProjectLibrary::sanitizeId(stem) + "_" + std::to_string(i);
        if (i > 10000)
        {
            id += "_x";
            break;
        }
    }
    const std::string relative = "prefabs/" + id + ".json";
    const std::filesystem::path path = contentDir / "prefabs" / (id + ".json");
    std::error_code ec;
    std::filesystem::create_directories(path.parent_path(), ec);
    const std::filesystem::path fromDir = uiDocumentDirectory();
    for (mh::ui::DocumentAtlas& atlas : prefab.atlases)
    {
        atlas.image = mh::ui::atlasImagePathForDocument(atlas.image, fromDir, path.parent_path());
    }
    std::string saveError;
    if (!mh::ui::saveDocument(path.string(), prefab, saveError))
    {
        setStatus(saveError.empty() ? "Could not write " + relative : saveError, 5.0);
        return false;
    }

    LibraryAsset asset;
    asset.id = id;
    asset.type = "prefab";
    asset.file = relative;
    asset.name = prefab.name.empty() ? id : prefab.name;
    if (!m_library.add(std::move(asset)))
    {
        setStatus("Prefab file written, but project.json was not updated", 5.0);
        return false;
    }
    for (int i = 0; i < static_cast<int>(m_library.assets().size()); ++i)
    {
        if (m_library.assets()[static_cast<std::size_t>(i)].id == id)
        {
            m_selectedLibrary = i;
            break;
        }
    }
    setStatus("Saved UI prefab " + relative, 3.0);

    if (outPrefabId)
    {
        *outPrefabId = id;
    }
    return true;
}

bool Editor::overwriteSelectedPrefab(const std::string& prefabId, bool asUi, std::string& error)
{
    error.clear();
    if (prefabId.empty() || m_library.path().empty())
    {
        error = "prefab_not_found";
        return false;
    }
    LibraryAsset* asset = m_library.find(prefabId);
    if (!asset || asset->type != "prefab" || asset->file.empty())
    {
        error = "prefab_not_found";
        return false;
    }

    const std::filesystem::path project = m_library.path().parent_path().lexically_normal();
    const std::filesystem::path path = (project / asset->file).lexically_normal();
    const std::string relativeToProject = path.lexically_relative(project).generic_string();
    if (relativeToProject.empty() || relativeToProject == ".."
        || relativeToProject.rfind("../", 0) == 0)
    {
        error = "prefab_path";
        return false;
    }

    const std::optional<bool> catalogIsUi = peekLibraryPrefabIsUi(*asset);
    if (asUi)
    {
        if (catalogIsUi && !*catalogIsUi)
        {
            error = "prefab_is_world";
            return false;
        }
        if (!m_uiDocumentOpen)
        {
            error = "ui_document_required";
            return false;
        }
        if (!uiSelectionActive())
        {
            error = "select_ui_widget_required";
            return false;
        }
        mh::ui::Document prefab;
        if (!buildSelectedUiPrefab(m_uiDocument, m_selectedUiWidget, prefab))
        {
            error = "select_ui_widget_required";
            return false;
        }
        std::error_code ec;
        std::filesystem::create_directories(path.parent_path(), ec);
        const std::filesystem::path fromDir = uiDocumentDirectory();
        for (mh::ui::DocumentAtlas& atlas : prefab.atlases)
        {
            atlas.image = mh::ui::atlasImagePathForDocument(atlas.image, fromDir, path.parent_path());
        }
        std::string saveError;
        if (!mh::ui::saveDocument(path.string(), prefab, saveError))
        {
            error = "save_prefab_failed";
            return false;
        }
        m_prefabIsUiCache[prefabId] = true;
        scene().clearPrefabCatalog();
        setStatus("Saved UI prefab " + asset->file, 3.0);
        return true;
    }

    if (catalogIsUi && *catalogIsUi)
    {
        error = "prefab_is_ui";
        return false;
    }
    if (!m_selected || m_selected->parent() == nullptr)
    {
        error = "select_node_required";
        return false;
    }
    // Whole, with no link of its own: a prefab's file is not an instance of itself.
    nlohmann::json nodeJson = scene().exportNodeWhole(*m_selected);
    if (!nodeJson.is_object() || nodeJson.empty())
    {
        error = "save_prefab_failed";
        return false;
    }
    eraseParticlesPlaying(nodeJson, [this](const std::string& id) { return prefabFile(id); });
    // The prefab as it was, read before its file is written: the instances linked to it are
    // built again below, and what each had changed is worked out against this.
    scene().prefabJson(prefabId);
    std::error_code ec;
    std::filesystem::create_directories(path.parent_path(), ec);
    std::ofstream out(path, std::ios::trunc);
    if (!out)
    {
        error = "save_prefab_failed";
        return false;
    }
    out << nodeJson.dump(2);
    // Closed here: the instances are built again from this file a few lines below, and an
    // open stream may still hold what was written.
    out.close();
    if (!out)
    {
        error = "save_prefab_failed";
        return false;
    }
    m_prefabIsUiCache[prefabId] = false;
    {
        // The node the prefab was saved from is the prefab now: it is not built again, and
        // holds no difference. The other instances of the open scene follow the new file.
        mh::Node* source = m_selected;
        const bool sourceLinked = source->prefabLink() == prefabId;
        if (sourceLinked)
        {
            source->setPrefabLink("");
        }
        scene().refreshPrefabInstances(prefabId, [this](mh::Node* old, mh::Node* fresh) {
            if (m_nameEditNode == old)
            {
                m_nameEditNode = nullptr;
            }
            for (mh::Node* selected = m_selected; selected; selected = selected->parent())
            {
                if (selected == old)
                {
                    m_selected = fresh;
                    break;
                }
            }
        });
        if (sourceLinked)
        {
            source->setPrefabLink(prefabId);
        }
    }
    scene().clearPrefabCatalog();
    if (m_prefabEdit && !m_prefabEditIsUi && m_prefabEditId == prefabId)
    {
        // What was saved is the state as it is now, a field that is still being typed in
        // included: it takes its number here, not when the field is let go.
        closeHistoryStep();
        m_prefabEditBaseline = nodeJson;
        m_sceneBaselineRevision = m_historyCurrent.sceneRevision;
    }
    for (int i = 0; i < static_cast<int>(m_library.assets().size()); ++i)
    {
        if (m_library.assets()[static_cast<std::size_t>(i)].id == prefabId)
        {
            m_selectedLibrary = i;
            break;
        }
    }
    setStatus("Saved prefab " + asset->file, 3.0);
    return true;
}

bool Editor::saveSelectedAsPrefab(std::string* outPrefabId)
{
    if (!m_selected || m_selected->parent() == nullptr)
    {
        setStatus("Select a node to save as a prefab", 3.0);
        return false;
    }
    if (scene().sourcePath().empty())
    {
        setStatus("Save the scene before creating a prefab", 4.0);
        return false;
    }

    // Whole: a node that is a linked instance of another prefab gives the new one all it holds.
    const nlohmann::json nodeJson = scene().exportNodeWhole(*m_selected);
    if (!nodeJson.is_object() || nodeJson.empty())
    {
        setStatus("Could not export the node", 4.0);
        return false;
    }

    const std::string stem = m_selected->name().empty() ? "Prefab" : m_selected->name();
    std::string id = ProjectLibrary::sanitizeId(stem);
    for (int i = 2; m_library.find(id) || scene().hasAsset(id) || isPrimitiveAssetId(id); ++i)
    {
        id = ProjectLibrary::sanitizeId(stem) + "_" + std::to_string(i);
        if (i > 10000)
        {
            id += "_x";
            break;
        }
    }
    const std::string relative = "prefabs/" + id + ".json";
    const std::filesystem::path contentDir = scene().sourcePath().parent_path();
    const std::filesystem::path path = contentDir / "prefabs" / (id + ".json");
    std::error_code ec;
    std::filesystem::create_directories(path.parent_path(), ec);
    std::ofstream out(path, std::ios::trunc);
    if (!out)
    {
        setStatus("Could not write " + relative, 4.0);
        return false;
    }
    out << nodeJson.dump(2);
    out.close();
    if (!out)
    {
        setStatus("Could not write " + relative, 4.0);
        return false;
    }

    LibraryAsset asset;
    asset.id = id;
    asset.type = "prefab";
    asset.file = relative;
    asset.name = m_selected->name().empty() ? id : m_selected->name();
    if (!m_library.add(std::move(asset)))
    {
        setStatus("Prefab file written, but project.json was not updated", 5.0);
        return false;
    }
    // The scene's list of the project's prefabs is from before this one: read again, so a
    // node can be linked to it now.
    scene().clearPrefabCatalog();
    for (int i = 0; i < static_cast<int>(m_library.assets().size()); ++i)
    {
        if (m_library.assets()[static_cast<std::size_t>(i)].id == id)
        {
            m_selectedLibrary = i;
            break;
        }
    }
    if (outPrefabId)
    {
        *outPrefabId = id;
    }
    setStatus("Saved prefab " + relative, 3.0);
    return true;
}


const nlohmann::json* Editor::prefabFile(const std::string& id) const
{
    // Reading a prefab's file fills a cache of the scene's and changes nothing else.
    return const_cast<Editor*>(this)->scene().prefabJson(id);
}

void Editor::focusSelectedNode()
{
    // Focus is for 3D world nodes only (UI Hierarchy / widgets are a no-op).
    if (uiSelectionActive() || !m_selected)
    {
        return;
    }
    const mh::Matrix4& world = m_selected->worldMatrix();
    m_target = {world.m[12], world.m[13], world.m[14]};
    m_distance = 5.f;
}

mh::Node* Editor::prefabEditExportRoot()
{
    if (!m_prefabEdit || m_prefabEditIsUi)
    {
        return nullptr;
    }
    for (const auto& child : scene().root().children())
    {
        if (child && !isRuntimeHierarchyNode(*child))
        {
            return child.get();
        }
    }
    return nullptr;
}

bool Editor::openSceneIsDirty()
{
    if (m_uiDocumentDiskDirty)
    {
        return true;
    }
    // New Scene may reuse a path that already exists on disk; memory baseline alone
    // would report clean and Close would reload the stale file.
    if (!m_sceneDiskSynced)
    {
        return true;
    }
    const std::filesystem::path path =
        !scene().sourcePath().empty() ? scene().sourcePath() : m_scenePath;
    if (path.empty())
    {
        return true;
    }
    std::error_code ec;
    if (!std::filesystem::exists(path, ec))
    {
        // New / unsaved scene never written to disk.
        return true;
    }

    // An edit the history holds and undo has not taken back.
    if (sceneEditedSinceBaseline())
    {
        return true;
    }
    nlohmann::json now = nlohmann::json::array();
    for (const auto& child : scene().root().children())
    {
        if (child && !isRuntimeHierarchyNode(*child))
        {
            now.push_back(scene().exportNode(*child));
        }
    }
    // And one that is no step yet. The comparison below leaves the poses out.
    if (uncommittedNodeEdit(now))
    {
        return true;
    }
    nlohmann::json baseline = m_sceneBaselineNodes;
    // And anything else that is not as it was saved, but for what playback moves: an
    // Animator that plays in the editor moves its time and the bones it drives in every
    // frame, so with those in the scene would never be as saved. An edit of one of them
    // is a step of the history, asked above.
    for (auto& node : now)
    {
        erasePlayback(node, [this](const std::string& id) { return prefabFile(id); });
    }
    for (auto& node : baseline)
    {
        erasePlayback(node, [this](const std::string& id) { return prefabFile(id); });
    }
    if (now != baseline)
    {
        return true;
    }
    if (scene().physicsEnabled() != m_sceneBaselinePhysicsEnabled)
    {
        return true;
    }
    if (scene().levelScript() != m_sceneBaselineLevelScript
        || scene().levelScriptFields() != m_sceneBaselineLevelScriptFields)
    {
        return true;
    }
    if (scene().scenePoolsJson() != m_sceneBaselinePools)
    {
        return true;
    }
    if (scene().visualStyle() != m_sceneBaselineVisualStyle ||
        scene().indirectBounces() != m_sceneBaselineIndirectBounces ||
        scene().virtualGeometryMemory() != m_sceneBaselineVirtualMemoryMb ||
        scene().virtualGeometryMeshOcclusion() != m_sceneBaselineVirtualMeshOcclusion ||
        scene().rubbleSolid() != m_sceneBaselineRubbleSolid || scene().rubbleLayer() != m_sceneBaselineRubbleLayer ||
        scene().rubbleFloors() != m_sceneBaselineRubbleFloors)
    {
        return true;
    }
    const mh::vector3& ambient = scene().lighting().ambient;
    if (!sameSky(scene().lighting().sky, m_sceneBaselineSky) ||
        !sameSkyImage(scene().lighting().skyImage, m_sceneBaselineSkyImage))
    {
        return true;
    }
    if (!sameWatercolor(scene().lighting().watercolor, m_sceneBaselineWatercolor) ||
        !samePencil(scene().lighting().pencil, m_sceneBaselinePencil) ||
        !sameComic(scene().lighting().comic, m_sceneBaselineComic) ||
        !sameToon(scene().lighting().toon, m_sceneBaselineToon))
    {
        return true;
    }
    if (!sameFog(scene().lighting().fog, m_sceneBaselineFog))
    {
        return true;
    }
    if (!sameLightShafts(scene().lighting().lightShafts, m_sceneBaselineLightShafts))
    {
        return true;
    }
    if (!sameSoftToon(scene().lighting().softToon, m_sceneBaselineSoftToon))
    {
        return true;
    }
    if (!sameGrade(scene().lighting().grade, m_sceneBaselineGrade) ||
        !sameGradeBlend(scene().gradeBlend(), m_sceneBaselineGradeBlend))
    {
        return true;
    }
    return ambient.x != m_sceneBaselineAmbient.x || ambient.y != m_sceneBaselineAmbient.y
        || ambient.z != m_sceneBaselineAmbient.z;
}

void Editor::captureSceneBaseline()
{
    m_sceneBaselineNodes = nlohmann::json::array();
    for (const auto& child : scene().root().children())
    {
        if (child && !isRuntimeHierarchyNode(*child))
        {
            m_sceneBaselineNodes.push_back(scene().exportNode(*child));
        }
    }
    m_sceneBaselinePhysicsEnabled = scene().physicsEnabled();
    m_sceneBaselineAmbient = scene().lighting().ambient;
    m_sceneBaselineSky = scene().lighting().sky;
    m_sceneBaselineSkyImage = scene().lighting().skyImage;
    m_sceneBaselineSoftToon = scene().lighting().softToon;
    m_sceneBaselineWatercolor = scene().lighting().watercolor;
    m_sceneBaselinePencil = scene().lighting().pencil;
    m_sceneBaselineComic = scene().lighting().comic;
    m_sceneBaselineToon = scene().lighting().toon;
    m_sceneBaselineFog = scene().lighting().fog;
    m_sceneBaselineLightShafts = scene().lighting().lightShafts;
    m_sceneBaselineGrade = scene().lighting().grade;
    m_sceneBaselineGradeBlend = scene().gradeBlend();
    m_sceneBaselineVisualStyle = scene().visualStyle();
    m_sceneBaselineIndirectBounces = scene().indirectBounces();
    m_sceneBaselineVirtualMemoryMb = scene().virtualGeometryMemory();
    m_sceneBaselineVirtualMeshOcclusion = scene().virtualGeometryMeshOcclusion();
    m_sceneBaselineRubbleSolid = scene().rubbleSolid();
    m_sceneBaselineRubbleLayer = scene().rubbleLayer();
    m_sceneBaselineRubbleFloors = scene().rubbleFloors();
    m_sceneBaselineLevelScript = scene().levelScript();
    m_sceneBaselineLevelScriptFields = scene().levelScriptFields();
    m_sceneBaselinePools = scene().scenePoolsJson();
    resetEditorHistory();
    m_sceneBaselineRevision = m_historyCurrent.sceneRevision;
}

bool Editor::sceneEditedSinceBaseline() const
{
    return m_historyReady && m_historyCurrent.sceneRevision != m_sceneBaselineRevision;
}

bool Editor::uncommittedNodeEdit(const nlohmann::json& nodes) const
{
    // Asked between frames (a build that saves before the frame begins), the scene has
    // played on since the history last looked: nothing can be told from the difference,
    // and no edit is made there.
    if (!m_historyReady || m_applyingHistory || !m_historyInFrame)
    {
        return false;
    }
    // What the history has as the scene before the edit: where the open gesture began, or
    // where this frame did.
    const nlohmann::json& before = m_historyGesture ? m_historyGestureBefore.nodes : m_historyCurrent.nodes;
    const PrefabReader reader = [this](const std::string& id) { return prefabFile(id); };
    if (!m_historyPoseWrite)
    {
        return !historyNodesSame(nodes, before, reader);
    }
    // But for what the frame's preview of a clip wrote.
    nlohmann::json held = nodes;
    copyPoseFieldsUnder(before, held, m_historyPoseChain);
    return !historyNodesSame(held, before, reader);
}

void Editor::notePreviewPose(mh::Animator& animator)
{
    m_historyPoseWrite = true;
    m_historyPoseChain.clear();
    // From the node the clip poses from up to the root, then down: at each step, which of
    // the children the scene's export writes (Scene::exportNode leaves the runtime ones
    // out). That node is the Animator's, or its parent when the Animator was made beside
    // the bones it moves: the bones are then its siblings, not under it.
    std::vector<const mh::Node*> up;
    for (const mh::Node* node = animator.poseRoot(); node && node->parent(); node = node->parent())
    {
        up.push_back(node);
    }
    for (auto step = up.rbegin(); step != up.rend(); ++step)
    {
        std::size_t index = 0;
        bool found = false;
        for (const auto& child : (*step)->parent()->children())
        {
            if (!child || isRuntimeHierarchyNode(*child))
            {
                continue;
            }
            if (child.get() == *step)
            {
                found = true;
                break;
            }
            ++index;
        }
        if (!found)
        {
            // Not written: no pose of it is in the export to be left out.
            m_historyPoseChain.clear();
            return;
        }
        m_historyPoseChain.push_back(index);
    }
}

void Editor::closeHistoryStep()
{
    if (!m_historyReady || m_applyingHistory)
    {
        return;
    }
    EditorHistoryState now = captureEditorState();
    now.sceneRevision = m_historyCurrent.sceneRevision;
    if (!m_historyInFrame)
    {
        // Between frames there is no edit to make a step of: what differs is what played.
        notePlaybackHistory(now);
        return;
    }
    const EditorHistoryState before = m_historyGesture ? m_historyGestureBefore : m_historyCurrent;
    const bool transformTool = ImGuizmo::IsUsingAny() || g_colliderDrag.kind != ColliderHandleKind::None;
    EditorHistoryState held = now;
    if (m_historyPoseWrite && !transformTool)
    {
        copyPoseFieldsUnder(before.nodes, held.nodes, m_historyPoseChain);
    }
    if (!historyDocumentSame(held, before))
    {
        pushEditorHistory(m_historyUndo, before);
        m_historyRedo.clear();
        if (!historySceneSame(held, before))
        {
            now.sceneRevision = m_sceneRevisionNext++;
        }
    }
    m_historyCurrent = std::move(now);
    if (m_historyGesture)
    {
        // What the gesture does from here is held against this.
        m_historyGestureBefore = m_historyCurrent;
    }
}

bool Editor::mcpSceneDirty()
{
    commitEditorHistory();
    return openSceneIsDirty();
}

bool Editor::mcpPrefabDirty()
{
    commitEditorHistory();
    return prefabEditIsDirty();
}

Editor::EditorHistoryState Editor::captureEditorState()
{
    EditorHistoryState state;
    for (const auto& child : scene().root().children())
    {
        if (child && !isRuntimeHierarchyNode(*child))
        {
            state.nodes.push_back(scene().exportNode(*child));
        }
    }
    state.physicsEnabled = scene().physicsEnabled();
    state.ambient = scene().lighting().ambient;
    state.sky = scene().lighting().sky;
    state.skyImage = scene().lighting().skyImage;
    state.softToon = scene().lighting().softToon;
    state.watercolor = scene().lighting().watercolor;
    state.pencil = scene().lighting().pencil;
    state.comic = scene().lighting().comic;
    state.toon = scene().lighting().toon;
    state.fog = scene().lighting().fog;
    state.lightShafts = scene().lighting().lightShafts;
    state.grade = scene().lighting().grade;
    state.gradeBlend = scene().gradeBlend();
    state.visualStyle = scene().visualStyle();
    state.indirectBounces = scene().indirectBounces();
    state.virtualMemoryMb = scene().virtualGeometryMemory();
    state.virtualMeshOcclusion = scene().virtualGeometryMeshOcclusion();
    state.rubbleSolid = scene().rubbleSolid();
    state.rubbleLayer = scene().rubbleLayer();
    state.rubbleFloors = scene().rubbleFloors();
    state.levelScript = scene().levelScript();
    state.levelScriptFields = scene().levelScriptFields();
    state.scenePools = scene().scenePoolsJson();
    state.uiOpen = m_uiDocumentOpen;
    state.uiPath = m_uiDocumentPath;
    state.uiDiskDirty = m_uiDocumentDiskDirty;
    state.uiName = m_uiDocument.name;
    state.uiKind = m_uiDocument.kind;
    state.uiReferenceHeight = m_uiDocument.referenceHeight;
    state.uiModal = m_uiDocument.modal;
    state.uiDragThreshold = m_uiDocument.dragThreshold;
    state.uiTooltipDelay = m_uiDocument.tooltipDelay;
    state.uiTooltipAtlas = m_uiDocument.tooltipAtlas;
    state.uiTooltipSprite = m_uiDocument.tooltipSprite;
    state.uiClipping = m_uiDocument.clipping;
    state.uiClipOcclude = m_uiDocument.clipOcclude;
    state.uiClipCenter = m_uiDocument.clipCenter;
    state.uiClipSize = m_uiDocument.clipSize;
    state.uiClipOffset = m_uiDocument.clipOffset;
    state.uiAtlases = m_uiDocument.atlases;
    state.uiWidgets = m_uiDocument.widgets;
    state.selectedPath = selectedNodePath();
    state.selectedUiWidget = m_uiDocumentOpen ? m_selectedUiWidget : -1;
    state.selectedUiAtlas = m_selectedUiAtlas;
    state.selectedUiSprite = m_selectedUiSprite;
    return state;
}

void Editor::resetEditorHistory()
{
    m_historyUndo.clear();
    m_historyRedo.clear();
    m_historyGesture = false;
    m_historyGestureTransform = false;
    m_historyPoseWrite = false;
    m_historyCurrent = captureEditorState();
    m_historyCurrent.sceneRevision = m_sceneRevisionNext++;
    m_historyFrameStartNodes = m_historyCurrent.nodes;
    m_historyFrameEndNodes = m_historyCurrent.nodes;
    m_historyFrameEndValid = true;
    m_historyReady = true;
}

void Editor::pushEditorHistory(std::vector<EditorHistoryState>& stack, const EditorHistoryState& state)
{
    constexpr std::size_t kMaxHistory = 64;
    stack.push_back(state);
    if (stack.size() > kMaxHistory)
    {
        stack.erase(stack.begin());
    }
}

void Editor::notePlaybackHistory(const EditorHistoryState& now)
{
    if (m_historyCurrent.nodes != now.nodes)
    {
        m_historyCurrent.nodes = now.nodes;
    }
    m_historyCurrent.selectedPath = now.selectedPath;
    m_historyCurrent.selectedUiWidget = now.selectedUiWidget;
    m_historyCurrent.selectedUiAtlas = now.selectedUiAtlas;
    m_historyCurrent.selectedUiSprite = now.selectedUiSprite;
}

bool Editor::historyUiContentSame(const EditorHistoryState& a, const EditorHistoryState& b) const
{
    return a.uiName == b.uiName && a.uiKind == b.uiKind && a.uiReferenceHeight == b.uiReferenceHeight
        && a.uiModal == b.uiModal && a.uiDragThreshold == b.uiDragThreshold
        && a.uiTooltipDelay == b.uiTooltipDelay && a.uiClipping == b.uiClipping
        && a.uiClipOcclude == b.uiClipOcclude && sameVec2(a.uiClipCenter, b.uiClipCenter)
        && sameVec2(a.uiClipSize, b.uiClipSize) && sameVec2(a.uiClipOffset, b.uiClipOffset)
        && sameAtlases(a.uiAtlases, b.uiAtlases) && sameWidgets(a.uiWidgets, b.uiWidgets);
}

bool Editor::historyDocumentSame(const EditorHistoryState& a, const EditorHistoryState& b) const
{
    return historySceneSame(a, b) && a.uiOpen == b.uiOpen && a.uiPath == b.uiPath
        && a.uiDiskDirty == b.uiDiskDirty && historyUiContentSame(a, b);
}

bool Editor::historySceneSame(const EditorHistoryState& a, const EditorHistoryState& b) const
{
    return historyNodesSame(a.nodes, b.nodes, [this](const std::string& id) { return prefabFile(id); }) && a.physicsEnabled == b.physicsEnabled
        && sameVec3(a.ambient, b.ambient) && sameSky(a.sky, b.sky) && sameSkyImage(a.skyImage, b.skyImage)
        && sameSoftToon(a.softToon, b.softToon) && sameWatercolor(a.watercolor, b.watercolor)
        && samePencil(a.pencil, b.pencil) && sameComic(a.comic, b.comic) && sameToon(a.toon, b.toon)
        && sameFog(a.fog, b.fog) && sameLightShafts(a.lightShafts, b.lightShafts)
        && sameGrade(a.grade, b.grade) && sameGradeBlend(a.gradeBlend, b.gradeBlend)
        && a.visualStyle == b.visualStyle && a.indirectBounces == b.indirectBounces
        && a.virtualMemoryMb == b.virtualMemoryMb && a.virtualMeshOcclusion == b.virtualMeshOcclusion
        && a.rubbleSolid == b.rubbleSolid && a.rubbleLayer == b.rubbleLayer && a.rubbleFloors == b.rubbleFloors
        && a.levelScript == b.levelScript
        && a.levelScriptFields == b.levelScriptFields && a.scenePools == b.scenePools;
}

bool Editor::historyGestureActive() const
{
    if (m_uiPreviewDrag != UiPreviewDragMode::None)
    {
        return true;
    }
    if (g_colliderDrag.kind != ColliderHandleKind::None)
    {
        return true;
    }
    if (ImGuizmo::IsUsingAny())
    {
        return true;
    }
    // A drag that paints a tile map in the viewport is one step, not one for each frame of it.
    if (m_tilemapStroke || m_tilemapRect)
    {
        return true;
    }
    // And so is a stroke of the terrain's brush.
    if (m_terrainStroke)
    {
        return true;
    }
    return ImGui::GetCurrentContext() != nullptr && ImGui::IsAnyItemActive();
}

void Editor::rebaseEditorHistory()
{
    // A new frame: the inspector has written no pose in it yet.
    m_historyPoseWrite = false;
    m_historyInFrame = false;
    if (!m_historyReady || m_applyingHistory)
    {
        return;
    }
    m_historyInFrame = true;
    EditorHistoryState now = captureEditorState();
    // Playback is no edit: the state it is folded into keeps its number.
    now.sceneRevision = m_historyCurrent.sceneRevision;
    // Scene playback landed after the previous frame. Fold that pose into an
    // open text or UI gesture so releasing the field does not undo the clip.
    if (m_historyGesture && !m_historyGestureTransform && m_historyFrameEndValid)
    {
        nlohmann::json hidden = now.nodes;
        copyPoseFieldsArray(m_historyFrameEndNodes, hidden);
        if (historyNodesSame(hidden, m_historyFrameEndNodes, [this](const std::string& id) { return prefabFile(id); }))
        {
            nlohmann::json posed = m_historyGestureBefore.nodes;
            copyPoseFieldsArray(now.nodes, posed);
            m_historyGestureBefore.nodes = std::move(posed);
        }
    }
    // The frame's first nodes are `now`'s: taken from it where the history does not keep
    // it, since a copy of the scene's export costs about what the export does.
    if (m_historyGesture)
    {
        m_historyFrameStartNodes = std::move(now.nodes);
        return;
    }
    if (!historyDocumentSame(now, m_historyCurrent))
    {
        m_historyFrameStartNodes = now.nodes;
        m_historyCurrent = std::move(now);
        return;
    }
    notePlaybackHistory(now);
    m_historyFrameStartNodes = std::move(now.nodes);
}

void Editor::commitEditorHistory()
{
    if (!m_historyReady || m_applyingHistory)
    {
        m_historyPoseWrite = false;
        return;
    }

    EditorHistoryState now = captureEditorState();
    now.sceneRevision = m_historyCurrent.sceneRevision;
    // The frame's last nodes (m_historyFrameEndNodes) are `now`'s. They are taken from it
    // on the way out, where the history does not keep it, and copied where it does.
    m_historyFrameEndValid = true;

    const bool gesture = historyGestureActive();
    const bool transformTool = ImGuizmo::IsUsingAny() || g_colliderDrag.kind != ColliderHandleKind::None;
    // The flag stays for the rest of the frame: an MCP command that asks whether the scene
    // has changes closes the step here and then asks, in the same frame.
    const bool ignorePose = m_historyPoseWrite && !transformTool;

    // What the frame left, to hold against `baseline`: `now` itself, or `now` with the
    // poses of `baseline` where the frame wrote poses that are no edit: under the node
    // whose clip is previewed. A pose changed anywhere else in such a frame is an edit.
    // Only that case copies it.
    EditorHistoryState posed;
    const auto against = [&](const EditorHistoryState& baseline) -> const EditorHistoryState& {
        if (!ignorePose)
        {
            return now;
        }
        posed = now;
        copyPoseFieldsUnder(baseline.nodes, posed.nodes, m_historyPoseChain);
        return posed;
    };
    // `now` becomes the current state after an edit. It takes a new number when the edit
    // changed the scene, `held` being what the frame left and `baseline` what it had.
    const auto keep = [&](const EditorHistoryState& held, const EditorHistoryState& baseline) {
        if (!historySceneSame(held, baseline))
        {
            now.sceneRevision = m_sceneRevisionNext++;
        }
        m_historyFrameEndNodes = now.nodes;
        m_historyCurrent = std::move(now);
    };

    if (gesture)
    {
        if (!m_historyGesture)
        {
            m_historyGestureBefore = m_historyCurrent;
            m_historyGesture = true;
            m_historyGestureTransform = false;
        }
        nlohmann::json hidden = now.nodes;
        copyPoseFieldsArray(m_historyFrameStartNodes, hidden);
        const bool nonPose = !historyNodesSame(hidden, m_historyFrameStartNodes, [this](const std::string& id) { return prefabFile(id); });
        // Whether the frame changed a node, the poses a preview wrote left aside.
        bool anyNode = false;
        if (ignorePose)
        {
            nlohmann::json edited = now.nodes;
            copyPoseFieldsUnder(m_historyFrameStartNodes, edited, m_historyPoseChain);
            anyNode = !historyNodesSame(edited, m_historyFrameStartNodes, [this](const std::string& id) { return prefabFile(id); });
        }
        else
        {
            anyNode = !historyNodesSame(now.nodes, m_historyFrameStartNodes, [this](const std::string& id) { return prefabFile(id); });
        }
        if (transformTool || (anyNode && !nonPose))
        {
            m_historyGestureTransform = true;
        }
        if (historyDocumentSame(against(m_historyGestureBefore), m_historyGestureBefore))
        {
            notePlaybackHistory(now);
        }
        m_historyFrameEndNodes = std::move(now.nodes);
        return;
    }

    if (m_historyGesture)
    {
        const EditorHistoryState& held = against(m_historyGestureBefore);
        const bool same = historyDocumentSame(held, m_historyGestureBefore);
        m_historyGesture = false;
        m_historyGestureTransform = false;
        if (!same)
        {
            pushEditorHistory(m_historyUndo, m_historyGestureBefore);
            m_historyRedo.clear();
            keep(held, m_historyGestureBefore);
            return;
        }
        notePlaybackHistory(now);
        m_historyFrameEndNodes = std::move(now.nodes);
        return;
    }

    const EditorHistoryState& held = against(m_historyCurrent);
    if (!historyDocumentSame(held, m_historyCurrent))
    {
        pushEditorHistory(m_historyUndo, m_historyCurrent);
        m_historyRedo.clear();
        keep(held, m_historyCurrent);
        return;
    }
    notePlaybackHistory(now);
    m_historyFrameEndNodes = std::move(now.nodes);
}

void Editor::restoreHistoryNodes(const EditorHistoryState& state)
{
    m_selected = nullptr;
    m_nameEditNode = nullptr;
    m_clipPreview = false;
    m_clipPreviewAnimator = nullptr;
    g_colliderDrag = {};
    g_colliderHandleHot = false;
    g_colliderHandleHotIndex = -1;
    clearHierarchyInteractionAfterSceneReplace();

    std::vector<mh::Node*> children;
    children.reserve(scene().root().children().size());
    for (const auto& child : scene().root().children())
    {
        if (child)
        {
            children.push_back(child.get());
        }
    }
    for (mh::Node* child : children)
    {
        scene().destroyNode(child);
    }

    const float aspect = m_viewportHeight > 0.f ? m_viewportWidth / m_viewportHeight : (16.f / 9.f);
    for (const nlohmann::json& nodeJson : state.nodes)
    {
        if (!nodeJson.is_object())
        {
            continue;
        }
        scene().instantiatePrefab(&scene().root(), nodeJson, aspect, nullptr, nullptr);
    }
    scene().setPhysicsStepping(false);
}

void Editor::restoreHistoryUi(const EditorHistoryState& state)
{
    const bool contentChanged = m_uiDocumentOpen != state.uiOpen || m_uiDocument.name != state.uiName
        || m_uiDocument.kind != state.uiKind || m_uiDocument.referenceHeight != state.uiReferenceHeight
        || m_uiDocument.modal != state.uiModal || m_uiDocument.dragThreshold != state.uiDragThreshold
        || m_uiDocument.tooltipDelay != state.uiTooltipDelay
        || m_uiDocument.tooltipAtlas != state.uiTooltipAtlas || m_uiDocument.tooltipSprite != state.uiTooltipSprite || m_uiDocument.clipping != state.uiClipping
        || m_uiDocument.clipOcclude != state.uiClipOcclude || !sameVec2(m_uiDocument.clipCenter, state.uiClipCenter)
        || !sameVec2(m_uiDocument.clipSize, state.uiClipSize)
        || !sameVec2(m_uiDocument.clipOffset, state.uiClipOffset)
        || !sameAtlases(m_uiDocument.atlases, state.uiAtlases)
        || !sameWidgets(m_uiDocument.widgets, state.uiWidgets);

    m_uiDocument.name = state.uiName;
    m_uiDocument.kind = state.uiKind;
    m_uiDocument.referenceHeight = state.uiReferenceHeight;
    m_uiDocument.modal = state.uiModal;
    m_uiDocument.dragThreshold = state.uiDragThreshold;
    m_uiDocument.tooltipDelay = state.uiTooltipDelay;
    m_uiDocument.tooltipAtlas = state.uiTooltipAtlas;
    m_uiDocument.tooltipSprite = state.uiTooltipSprite;
    m_uiDocument.clipping = state.uiClipping;
    m_uiDocument.clipOcclude = state.uiClipOcclude;
    m_uiDocument.clipCenter = state.uiClipCenter;
    m_uiDocument.clipSize = state.uiClipSize;
    m_uiDocument.clipOffset = state.uiClipOffset;
    m_uiDocument.atlases = state.uiAtlases;
    m_uiDocument.widgets = state.uiWidgets;
    m_uiDocumentOpen = state.uiOpen;
    m_uiDocumentPath = state.uiPath;
    m_uiDocumentDiskDirty = state.uiDiskDirty;
    if (m_uiDocumentPath.empty())
    {
        m_uiDocument.sourceDirectory.clear();
    }
    else
    {
        m_uiDocument.sourceDirectory = pathToUtf8(m_uiDocumentPath.parent_path());
    }
    copyToEditBuffer(m_uiDocNameEdit, sizeof(m_uiDocNameEdit), m_uiDocument.name);
    m_pendingUiOp = UiOp::None;
    m_pendingUiCreateType.clear();
    m_pendingUiDeleteIndex = -1;
    m_pendingUiReparentSource = -1;
    m_pendingUiReparentTarget = -1;
    if (contentChanged)
    {
        m_uiEditWidgetIndex = -1;
        m_uiEditAtlasIndex = -1;
        m_uiEditSpriteIndex = -1;
        markUiPreviewDirty();
    }
}

void Editor::restoreHistorySelection(const EditorHistoryState& state)
{
    m_nameEditNode = nullptr;
    m_inspectAsset = false;
    m_selected = nullptr;
    clearUiSelection();
    if (state.selectedUiWidget >= 0 && m_uiDocumentOpen
        && state.selectedUiWidget < static_cast<int>(m_uiDocument.widgets.size()))
    {
        selectUiWidget(state.selectedUiWidget);
    }
    else
    {
        mh::Node* node = nodeFromPath(state.selectedPath);
        if (node && node != &scene().root())
        {
            m_selected = node;
        }
    }
    if (state.selectedUiAtlas >= 0 && state.selectedUiAtlas < static_cast<int>(m_uiDocument.atlases.size()))
    {
        m_selectedUiAtlas = state.selectedUiAtlas;
        const mh::ui::DocumentAtlas& atlas = m_uiDocument.atlases[static_cast<std::size_t>(m_selectedUiAtlas)];
        if (state.selectedUiSprite >= 0 && state.selectedUiSprite < static_cast<int>(atlas.sprites.size()))
        {
            m_selectedUiSprite = state.selectedUiSprite;
        }
        else
        {
            m_selectedUiSprite = -1;
        }
    }
    else
    {
        m_selectedUiAtlas = -1;
        m_selectedUiSprite = -1;
    }
    m_uiEditWidgetIndex = -1;
    m_uiEditAtlasIndex = -1;
    m_uiEditSpriteIndex = -1;
}

void Editor::applyEditorState(const EditorHistoryState& state)
{
    m_applyingHistory = true;
    m_historyGesture = false;
    endUiPreviewDrag();
    m_pendingUiOp = UiOp::None;

    const EditorHistoryState live = captureEditorState();
    if (!historyNodesSame(live.nodes, state.nodes, [this](const std::string& id) { return prefabFile(id); }))
    {
        restoreHistoryNodes(state);
    }
    if (live.physicsEnabled != state.physicsEnabled || !sameVec3(live.ambient, state.ambient) || !sameSky(live.sky, state.sky)
        || !sameSkyImage(live.skyImage, state.skyImage)
        || !sameSoftToon(live.softToon, state.softToon) || !sameGrade(live.grade, state.grade)
        || !sameGradeBlend(live.gradeBlend, state.gradeBlend)
        || !sameWatercolor(live.watercolor, state.watercolor) || !samePencil(live.pencil, state.pencil)
        || !sameComic(live.comic, state.comic) || !sameToon(live.toon, state.toon)
        || !sameFog(live.fog, state.fog) || !sameLightShafts(live.lightShafts, state.lightShafts)
        || live.visualStyle != state.visualStyle || live.indirectBounces != state.indirectBounces
        || live.virtualMemoryMb != state.virtualMemoryMb || live.virtualMeshOcclusion != state.virtualMeshOcclusion
        || live.rubbleSolid != state.rubbleSolid || live.rubbleLayer != state.rubbleLayer
        || live.rubbleFloors != state.rubbleFloors
        || live.levelScript != state.levelScript
        || live.levelScriptFields != state.levelScriptFields || live.scenePools != state.scenePools)
    {
        scene().setPhysicsEnabled(state.physicsEnabled);
        scene().setPhysicsStepping(false);
        scene().lighting().ambient = state.ambient;
        scene().lighting().sky = state.sky;
        scene().lighting().skyImage = state.skyImage;
        scene().lighting().softToon = state.softToon;
        scene().lighting().watercolor = state.watercolor;
        scene().lighting().pencil = state.pencil;
        scene().lighting().comic = state.comic;
        scene().lighting().toon = state.toon;
        scene().lighting().fog = state.fog;
        scene().lighting().lightShafts = state.lightShafts;
        scene().lighting().grade = state.grade;
        scene().gradeBlend() = state.gradeBlend;
        scene().setVisualStyle(state.visualStyle);
        scene().setIndirectBounces(state.indirectBounces);
        scene().setVirtualGeometryMemory(state.virtualMemoryMb);
        scene().setVirtualGeometryMeshOcclusion(state.virtualMeshOcclusion);
        scene().setRubbleLayer(state.rubbleLayer);
        scene().setRubbleSolid(state.rubbleSolid);
        scene().setRubbleFloors(state.rubbleFloors);
        scene().setLevelScript(state.levelScript);
        scene().setLevelScriptFields(state.levelScriptFields);
        std::vector<mh::ScenePoolDesc> restored;
        if (state.scenePools.is_array())
        {
            for (const auto& entry : state.scenePools)
            {
                if (!entry.is_object())
                {
                    continue;
                }
                mh::ScenePoolDesc desc;
                desc.prefab = entry.value("prefab", "");
                desc.warm = entry.value("warm", 0);
                desc.limit = entry.value("limit", 0);
                restored.push_back(std::move(desc));
            }
        }
        scene().setScenePools(std::move(restored));
    }
    if (live.uiOpen != state.uiOpen || live.uiPath != state.uiPath || live.uiDiskDirty != state.uiDiskDirty
        || !historyUiContentSame(live, state))
    {
        restoreHistoryUi(state);
    }
    restoreHistorySelection(state);
    m_historyCurrent = state;
    m_applyingHistory = false;
}

void Editor::undoEditorHistory()
{
    if (!m_historyReady || m_historyUndo.empty() || m_applyingHistory)
    {
        return;
    }
    pushEditorHistory(m_historyRedo, m_historyCurrent);
    EditorHistoryState target = std::move(m_historyUndo.back());
    m_historyUndo.pop_back();
    applyEditorState(target);
}

void Editor::redoEditorHistory()
{
    if (!m_historyReady || m_historyRedo.empty() || m_applyingHistory)
    {
        return;
    }
    pushEditorHistory(m_historyUndo, m_historyCurrent);
    EditorHistoryState target = std::move(m_historyRedo.back());
    m_historyRedo.pop_back();
    applyEditorState(target);
}

std::string Editor::selectedNodePath() const
{
    if (!m_selected)
    {
        return {};
    }
    std::vector<std::string> parts;
    for (const mh::Node* cur = m_selected; cur; cur = cur->parent())
    {
        parts.push_back(cur->name());
    }
    std::string path;
    for (auto it = parts.rbegin(); it != parts.rend(); ++it)
    {
        if (!path.empty())
        {
            path += '/';
        }
        path += *it;
    }
    return path;
}

mh::Node* Editor::nodeFromPath(const std::string& path)
{
    if (path.empty())
    {
        return nullptr;
    }
    mh::Node* current = &scene().root();
    std::size_t start = 0;
    bool first = true;
    while (start <= path.size())
    {
        const std::size_t slash = path.find('/', start);
        const std::size_t end = slash == std::string::npos ? path.size() : slash;
        const std::string part = path.substr(start, end - start);
        if (first)
        {
            if (current->name() != part)
            {
                return nullptr;
            }
            first = false;
        }
        else
        {
            mh::Node* next = nullptr;
            for (const auto& child : current->children())
            {
                if (child && child->name() == part)
                {
                    next = child.get();
                    break;
                }
            }
            if (!next)
            {
                return nullptr;
            }
            current = next;
        }
        if (end == path.size())
        {
            break;
        }
        start = end + 1;
    }
    return current;
}

bool Editor::uiWidgetIsUnder(const std::string& id, const std::string& ancestorId) const
{
    if (id.empty() || ancestorId.empty() || id == ancestorId)
    {
        return false;
    }
    std::string cur = id;
    for (int guard = 0; guard < 256; ++guard)
    {
        std::string parent;
        bool found = false;
        for (const mh::ui::DocumentWidget& widget : m_uiDocument.widgets)
        {
            if (widget.id == cur)
            {
                parent = widget.parentId;
                found = true;
                break;
            }
        }
        if (!found)
        {
            return false;
        }
        if (parent == ancestorId)
        {
            return true;
        }
        if (parent.empty() || parent == cur)
        {
            return false;
        }
        cur = std::move(parent);
    }
    return false;
}

bool Editor::canCopyEditorSelection() const
{
    if (uiSelectionActive())
    {
        return true;
    }
    return m_selected != nullptr && m_selected->parent() != nullptr;
}

bool Editor::canPasteEditorClipboard() const
{
    if (m_clipboardKind == EditorClipboardKind::Node)
    {
        return m_clipboardNode.is_object();
    }
    if (m_clipboardKind == EditorClipboardKind::UiWidgets)
    {
        return m_uiDocumentOpen && !m_clipboardWidgets.empty();
    }
    return false;
}

void Editor::copyEditorSelection()
{
    if (uiSelectionActive())
    {
        const std::string rootId = m_uiDocument.widgets[static_cast<std::size_t>(m_selectedUiWidget)].id;
        m_clipboardWidgets.clear();
        for (const mh::ui::DocumentWidget& widget : m_uiDocument.widgets)
        {
            if (widget.id == rootId || uiWidgetIsUnder(widget.id, rootId))
            {
                m_clipboardWidgets.push_back(widget);
            }
        }
        if (m_clipboardWidgets.empty())
        {
            m_clipboardKind = EditorClipboardKind::None;
            return;
        }
        m_clipboardKind = EditorClipboardKind::UiWidgets;
        m_clipboardNode = nlohmann::json();
        return;
    }
    if (!m_selected || m_selected->parent() == nullptr)
    {
        setStatus("Select a node or a UI widget to copy", 2.0);
        return;
    }
    nlohmann::json node = scene().exportNode(*m_selected);
    if (!node.is_object() || node.empty())
    {
        setStatus("Could not copy the selection", 2.0);
        return;
    }
    m_clipboardNode = std::move(node);
    m_clipboardWidgets.clear();
    m_clipboardKind = EditorClipboardKind::Node;
}

void Editor::pasteEditorClipboard()
{
    if (m_clipboardKind == EditorClipboardKind::UiWidgets)
    {
        if (!m_uiDocumentOpen || m_clipboardWidgets.empty())
        {
            setStatus("Open a UI document to paste", 2.0);
            return;
        }
        std::string pasteParentId;
        if (uiSelectionActive())
        {
            pasteParentId = m_uiDocument.widgets[static_cast<std::size_t>(m_selectedUiWidget)].id;
        }

        std::vector<std::string> newIds;
        newIds.reserve(m_clipboardWidgets.size());
        auto idUsed = [&](const std::string& id) {
            if (id.empty())
            {
                return true;
            }
            for (const mh::ui::DocumentWidget& widget : m_uiDocument.widgets)
            {
                if (widget.id == id)
                {
                    return true;
                }
            }
            for (const std::string& reserved : newIds)
            {
                if (reserved == id)
                {
                    return true;
                }
            }
            return false;
        };
        for (const mh::ui::DocumentWidget& src : m_clipboardWidgets)
        {
            std::string stem = src.id.empty() ? std::string("Widget") : src.id;
            std::string id = stem;
            if (idUsed(id))
            {
                for (int i = 1; i < 10000; ++i)
                {
                    id = stem + "_" + std::to_string(i);
                    if (!idUsed(id))
                    {
                        break;
                    }
                }
            }
            newIds.push_back(std::move(id));
        }

        int maxDepth = 0;
        for (const mh::ui::DocumentWidget& widget : m_uiDocument.widgets)
        {
            if (widget.depth > maxDepth)
            {
                maxDepth = widget.depth;
            }
        }
        int minDepth = m_clipboardWidgets.front().depth;
        for (const mh::ui::DocumentWidget& widget : m_clipboardWidgets)
        {
            if (widget.depth < minDepth)
            {
                minDepth = widget.depth;
            }
        }
        const int shift = std::max(0, (maxDepth + 1) - minDepth);
        const int firstIndex = static_cast<int>(m_uiDocument.widgets.size());
        for (std::size_t i = 0; i < m_clipboardWidgets.size(); ++i)
        {
            const mh::ui::DocumentWidget& src = m_clipboardWidgets[i];
            mh::ui::DocumentWidget widget = src;
            widget.id = newIds[i];
            widget.depth += shift;
            widget.parentId = pasteParentId;
            if (!src.parentId.empty())
            {
                for (std::size_t p = 0; p < m_clipboardWidgets.size(); ++p)
                {
                    if (m_clipboardWidgets[p].id == src.parentId)
                    {
                        widget.parentId = newIds[p];
                        break;
                    }
                }
            }
            for (std::string& contentId : widget.scrollContent)
            {
                for (std::size_t p = 0; p < m_clipboardWidgets.size(); ++p)
                {
                    if (m_clipboardWidgets[p].id == contentId)
                    {
                        contentId = newIds[p];
                        break;
                    }
                }
            }
            m_uiDocument.widgets.push_back(std::move(widget));
        }
        syncScrollContentFromChildren(pasteParentId);
        for (std::size_t i = 0; i < m_clipboardWidgets.size(); ++i)
        {
            std::string type = m_clipboardWidgets[i].type;
            for (char& c : type)
            {
                c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
            }
            if (type == "scrollview")
            {
                syncScrollContentFromChildren(newIds[i]);
            }
        }
        selectUiWidget(firstIndex);
        m_inspectAsset = false;
        markUiPreviewDirty();
        return;
    }

    if (m_clipboardKind != EditorClipboardKind::Node || !m_clipboardNode.is_object())
    {
        setStatus("Nothing to paste", 2.0);
        return;
    }
    mh::Node* parent = createParent();
    if (!parent)
    {
        parent = &scene().root();
    }
    const float aspect = m_viewportHeight > 0.f ? m_viewportWidth / m_viewportHeight : (16.f / 9.f);
    mh::Node* created = scene().instantiatePrefab(parent, m_clipboardNode, aspect, nullptr, nullptr);
    if (!created)
    {
        setStatus("Could not paste", 3.0);
        return;
    }
    clearUiSelection();
    m_inspectAsset = false;
    m_nameEditNode = nullptr;
    m_selected = created;
}

void Editor::clearPrefabEditUiDocument()
{
    teardownUiPreview();
    m_uiDocument.clearRuntime();
    m_uiDocument = mh::ui::Document{};
    m_uiDocumentOpen = false;
    m_uiDocumentPath.clear();
    m_uiDocumentDiskDirty = false;
    clearUiSelection();
    m_selectedUiAtlas = -1;
    m_selectedUiSprite = -1;
}

std::filesystem::path Editor::disposablePrefabEditShellPath() const
{
    // Prefer editor path members (const-safe); avoid non-const scene().
    std::filesystem::path parent = m_scenePath.parent_path();
    if (parent.empty() && !m_prefabEditReturnScenePath.empty())
    {
        parent = m_prefabEditReturnScenePath.parent_path();
    }
    if (parent.empty())
    {
        return std::filesystem::path("UntitledPrefabEdit.json");
    }
    return parent / "UntitledPrefabEdit.json";
}

void Editor::clearPrefabEditState()
{
    m_prefabEdit = false;
    m_prefabEditIsUi = false;
    m_prefabEditId.clear();
    m_prefabEditFile.clear();
    m_prefabEditBaseline = nlohmann::json();
    m_prefabEditReturnScenePath.clear();
    m_prefabEditReturnSceneSynced = false;
    m_prefabEditPendingId.clear();
}

bool Editor::loadEmptyPrefabEditShell()
{
    // Bind empty shell to a disposable untitled path - never the real return scene.
    const std::filesystem::path shellPath = disposablePrefabEditShellPath();
    nlohmann::json json = nlohmann::json::object();
    json["name"] = "PrefabEdit";
    json["kind"] = "world3d";
    json["assets"] = nlohmann::json::array();
    json["nodes"] = nlohmann::json::array();
    // The prefab is shown in the style of the scene it was opened from, with its bounces.
    json["visualStyle"] = mh::visualStyleJsonId(scene().visualStyle());
    if (scene().indirectBounces() >= 0)
    {
        json["globalLighting"] = {{"disney", {{"indirectBounces", scene().indirectBounces()}}}};
    }
    if (!scene().load(json, shellPath, renderer(), window().aspect()))
    {
        return false;
    }
    scene().setPhysicsEnabled(false);
    scene().setPhysicsStepping(false);
    m_scenePath = shellPath;
    m_sceneDiskSynced = false;
    m_selected = nullptr;
    m_nameEditNode = nullptr;
    clearHierarchyInteractionAfterSceneReplace();
    clearPrefabEditUiDocument();
    return true;
}

bool Editor::prefabEditIsDirty()
{
    if (!m_prefabEdit)
    {
        return false;
    }
    if (m_prefabEditIsUi)
    {
        return m_uiDocumentDiskDirty;
    }
    mh::Node* root = prefabEditExportRoot();
    if (!root)
    {
        return true;
    }
    if (sceneEditedSinceBaseline())
    {
        return true;
    }
    // An edit that is no step yet (a field that is still being typed in): the comparison
    // below leaves the poses out.
    nlohmann::json nodes = nlohmann::json::array();
    for (const auto& child : scene().root().children())
    {
        if (child && !isRuntimeHierarchyNode(*child))
        {
            nodes.push_back(scene().exportNode(*child));
        }
    }
    if (uncommittedNodeEdit(nodes))
    {
        return true;
    }
    nlohmann::json now = scene().exportNode(*root);
    nlohmann::json baseline = m_prefabEditBaseline;
    // As Editor::openSceneIsDirty: what playback moves is left out of both. An emitter
    // that played out and a clip that plays would have the prefab never as saved.
    erasePlayback(now, [this](const std::string& id) { return prefabFile(id); });
    erasePlayback(baseline, [this](const std::string& id) { return prefabFile(id); });
    return now != baseline;
}

void Editor::drawPrefabEditBanner()
{
    if (!m_prefabEdit)
    {
        return;
    }
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(8.f, 6.f));
    ImGui::PushStyleColor(ImGuiCol_ChildBg, ImVec4(0.15f, 0.25f, 0.4f, 0.95f));
    ImGui::BeginChild("##prefabEditBanner", ImVec2(0.f, 36.f), true, ImGuiWindowFlags_NoScrollbar);
    ImGui::AlignTextToFramePadding();
    ImGui::Text("Editing prefab: %s", m_prefabEditId.c_str());
    ImGui::SameLine();
    if (ImGui::Button("Save##prefabEdit"))
    {
        savePrefabEdit();
    }
    ImGui::SameLine();
    if (ImGui::Button("Close##prefabEdit"))
    {
        requestClosePrefabEdit();
    }
    ImGui::EndChild();
    ImGui::PopStyleColor();
    ImGui::PopStyleVar();
}

void Editor::drawPrefabEditDiscardPopup()
{
    if (m_openPrefabEditDiscardPopup)
    {
        ImGui::OpenPopup("Unsaved Prefab Edits");
        m_openPrefabEditDiscardPopup = false;
    }
    if (ImGui::BeginPopupModal("Unsaved Prefab Edits", nullptr, ImGuiWindowFlags_AlwaysAutoResize))
    {
        ImGui::TextUnformatted("Prefab has unsaved changes.");
        if (ImGui::Button("Save##prefabEditCloseSave", ImVec2(120, 0)))
        {
            savePrefabEdit();
            if (!prefabEditIsDirty())
            {
                closePrefabEdit(false);
            }
            ImGui::CloseCurrentPopup();
        }
        ImGui::SameLine();
        if (ImGui::Button("Don't Save##prefabEditCloseDiscard", ImVec2(120, 0)))
        {
            closePrefabEdit(true);
            ImGui::CloseCurrentPopup();
        }
        ImGui::SameLine();
        if (ImGui::Button("Cancel##prefabEditCloseCancel", ImVec2(120, 0)))
        {
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndPopup();
    }
}

void Editor::drawPrefabEditScenePromptPopup()
{
    if (m_openPrefabEditScenePrompt)
    {
        ImGui::OpenPopup("Save Scene Before Prefab Edit");
        m_openPrefabEditScenePrompt = false;
    }
    if (ImGui::BeginPopupModal("Save Scene Before Prefab Edit", nullptr, ImGuiWindowFlags_AlwaysAutoResize))
    {
        ImGui::TextUnformatted("Scene has unsaved changes. Save before editing prefab?");
        if (ImGui::Button("Save##prefabEditSceneSave", ImVec2(120, 0)))
        {
            const std::string pending = m_prefabEditPendingId;
            m_prefabEditPendingId.clear();
            saveScene();
            // saveSceneUiFile alone does not clear m_uiDocumentDiskDirty.
            if (m_uiDocumentDiskDirty)
            {
                saveUiDocument();
            }
            if (!openSceneIsDirty())
            {
                enterPrefabEdit(pending);
            }
            else
            {
                setStatus("Save the scene (or Save As) before editing the prefab", 4.0);
            }
            ImGui::CloseCurrentPopup();
        }
        ImGui::SameLine();
        if (ImGui::Button("Don't Save##prefabEditSceneDiscard", ImVec2(120, 0)))
        {
            const std::string pending = m_prefabEditPendingId;
            m_prefabEditPendingId.clear();
            enterPrefabEdit(pending);
            ImGui::CloseCurrentPopup();
        }
        ImGui::SameLine();
        if (ImGui::Button("Cancel##prefabEditSceneCancel", ImVec2(120, 0)))
        {
            m_prefabEditPendingId.clear();
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndPopup();
    }
}

void Editor::beginPrefabEdit()
{
    if (m_prefabEdit)
    {
        setStatus("Already editing a prefab - Save or Close first", 3.0);
        return;
    }
    if (m_selectedLibrary < 0 || m_selectedLibrary >= static_cast<int>(m_library.assets().size()))
    {
        setStatus("Select a prefab to edit", 3.0);
        return;
    }
    const LibraryAsset& selected = m_library.assets()[static_cast<std::size_t>(m_selectedLibrary)];
    if (selected.type != "prefab")
    {
        setStatus("Select a prefab to edit", 3.0);
        return;
    }
    const std::filesystem::path returnPath =
        !scene().sourcePath().empty() ? scene().sourcePath() : m_scenePath;
    if (returnPath.empty())
    {
        setStatus("Open a scene before editing prefabs", 4.0);
        return;
    }

    if (openSceneIsDirty())
    {
        m_prefabEditPendingId = selected.id;
        m_openPrefabEditScenePrompt = true;
        return;
    }
    enterPrefabEdit(selected.id);
}

void Editor::enterPrefabEdit(const std::string& prefabId)
{
    if (m_prefabEdit || prefabId.empty())
    {
        return;
    }
    const LibraryAsset* selected = m_library.findOfType(prefabId, "prefab");
    if (!selected)
    {
        setStatus("Select a prefab to edit", 3.0);
        return;
    }

    const std::filesystem::path returnPath =
        !scene().sourcePath().empty() ? scene().sourcePath() : m_scenePath;
    if (returnPath.empty())
    {
        setStatus("Open a scene before editing prefabs", 4.0);
        return;
    }

    const auto contentDir = returnPath.parent_path().empty()
                                ? std::filesystem::path(".")
                                : returnPath.parent_path();
    const std::filesystem::path file = contentDir / selected->file;
    std::ifstream in(file);
    if (!in)
    {
        setStatus("Could not open " + selected->file, 4.0);
        return;
    }
    nlohmann::json nodeJson;
    try
    {
        in >> nodeJson;
    }
    catch (const std::exception& ex)
    {
        setStatus(std::string("Prefab JSON is invalid: ") + ex.what(), 5.0);
        return;
    }

    bool uiPrefab = false;
    try
    {
        uiPrefab = scene().prefabIsUi(nodeJson);
        m_prefabIsUiCache[selected->id] = uiPrefab;
    }
    catch (const std::exception& ex)
    {
        setStatus(std::string("Prefab JSON is invalid: ") + ex.what(), 5.0);
        return;
    }

    m_selected = nullptr;
    m_nameEditNode = nullptr;
    clearHierarchyInteractionAfterSceneReplace();
    clearUiSelection();

    // Remember where to return, then unload into a disposable shell.
    m_prefabEditReturnScenePath = returnPath;
    m_prefabEditReturnSceneSynced = m_sceneDiskSynced;
    if (!loadEmptyPrefabEditShell())
    {
        m_prefabEditReturnScenePath.clear();
        m_prefabEditReturnSceneSynced = false;
        setStatus("Could not unload scene for prefab edit", 5.0);
        return;
    }

    if (uiPrefab)
    {
        mh::ui::Document loaded;
        std::string error;
        if (!mh::ui::loadDocument(file.string(), loaded, error))
        {
            // Best-effort restore; on miss/failure keep disposable shell.
            const std::filesystem::path restore = m_prefabEditReturnScenePath;
            const bool restoreSynced = m_prefabEditReturnSceneSynced;
            m_prefabEditReturnScenePath.clear();
            m_prefabEditReturnSceneSynced = false;
            bool restored = false;
            if (restoreSynced && !restore.empty() && std::filesystem::exists(restore))
            {
                restored = loadWorld3dScene(restore);
            }
            if (!restored)
            {
                // Shell already bound to disposable untitled path.
                m_sceneDiskSynced = false;
            }
            setStatus(error.empty() ? "Could not load UI prefab" : error, 5.0);
            return;
        }

        m_pendingUiOp = UiOp::None;
        m_uiDocument = std::move(loaded);
        m_uiDocumentOpen = true;
        m_uiDocumentPath = file;
        m_uiDocumentDiskDirty = false;
        clearUiSelection();
        m_selectedUiAtlas = -1;
        m_selectedUiSprite = -1;
        markUiPreviewDirty();

        m_prefabEdit = true;
        m_prefabEditIsUi = true;
        m_prefabEditId = selected->id;
        m_prefabEditFile = file;
        m_prefabEditBaseline = nlohmann::json();
        initEditorCamera();
        captureSceneBaseline();
        setStatus("Editing UI prefab " + selected->id, 3.0);
        return;
    }

    std::string missing;
    if (!ensurePrefabDependencies(nodeJson, missing))
    {
        const std::filesystem::path restore = m_prefabEditReturnScenePath;
        const bool restoreSynced = m_prefabEditReturnSceneSynced;
        m_prefabEditReturnScenePath.clear();
        m_prefabEditReturnSceneSynced = false;
        bool restored = false;
        if (restoreSynced && !restore.empty() && std::filesystem::exists(restore))
        {
            restored = loadWorld3dScene(restore);
        }
        if (!restored)
        {
            m_sceneDiskSynced = false;
        }
        setStatus("Prefab needs " + (missing.empty() ? std::string("an asset") : missing), 5.0);
        return;
    }

    const float aspect = m_viewportHeight > 0.f ? m_viewportWidth / m_viewportHeight : (16.f / 9.f);
    mh::Node* created = scene().instantiatePrefab(&scene().root(), nodeJson, aspect, nullptr, nullptr);
    if (!created)
    {
        const std::filesystem::path restore = m_prefabEditReturnScenePath;
        const bool restoreSynced = m_prefabEditReturnSceneSynced;
        m_prefabEditReturnScenePath.clear();
        m_prefabEditReturnSceneSynced = false;
        bool restored = false;
        if (restoreSynced && !restore.empty() && std::filesystem::exists(restore))
        {
            restored = loadWorld3dScene(restore);
        }
        if (!restored)
        {
            m_sceneDiskSynced = false;
        }
        setStatus("Could not instantiate " + selected->id + " for edit", 4.0);
        return;
    }

    m_prefabEdit = true;
    m_prefabEditIsUi = false;
    m_prefabEditId = selected->id;
    m_prefabEditFile = file;
    m_prefabEditBaseline = scene().exportNode(*created);
    clearUiSelection();
    m_selected = created;
    initEditorCamera();
    captureSceneBaseline();
    setStatus("Editing world prefab " + selected->id, 3.0);
}

void Editor::savePrefabEdit()
{
    if (!m_prefabEdit)
    {
        return;
    }
    if (m_prefabEditIsUi)
    {
        if (!m_uiDocumentOpen)
        {
            setStatus("No UI prefab document to save", 3.0);
            return;
        }
        std::error_code ec;
        std::filesystem::create_directories(m_prefabEditFile.parent_path(), ec);
        const std::filesystem::path fromDir = uiDocumentDirectory();
        for (mh::ui::DocumentAtlas& atlas : m_uiDocument.atlases)
        {
            atlas.image = mh::ui::atlasImagePathForDocument(atlas.image, fromDir, m_prefabEditFile.parent_path());
        }
        std::string error;
        if (!mh::ui::saveDocument(m_prefabEditFile.string(), m_uiDocument, error))
        {
            setStatus(error.empty() ? "Could not save UI prefab" : error, 5.0);
            return;
        }
        m_uiDocumentPath = m_prefabEditFile;
        m_uiDocument.sourceDirectory = pathToUtf8(m_prefabEditFile.parent_path());
        m_uiDocumentDiskDirty = false;
        m_prefabIsUiCache[m_prefabEditId] = true;
        setStatus("Saved UI prefab " + m_prefabEditId, 3.0);
        return;
    }

    std::size_t exportChildCount = 0;
    for (const auto& child : scene().root().children())
    {
        if (child && !isRuntimeHierarchyNode(*child))
        {
            ++exportChildCount;
        }
    }
    if (exportChildCount != 1)
    {
        setStatus(
            exportChildCount == 0
                ? "Prefab edit tree is empty - nothing to save"
                : "Prefab edit has multiple root children - delete extras or reparent before Save",
            4.0);
        return;
    }
    mh::Node* root = prefabEditExportRoot();
    if (!root)
    {
        setStatus("Prefab edit tree is empty - nothing to save", 4.0);
        return;
    }
    nlohmann::json nodeJson = scene().exportNode(*root);
    if (!nodeJson.is_object() || nodeJson.empty())
    {
        setStatus("Could not export prefab", 4.0);
        return;
    }
    // Do not persist transient particles.playing on prefab Save.
    eraseParticlesPlaying(nodeJson, [this](const std::string& id) { return prefabFile(id); });
    std::error_code ec;
    std::filesystem::create_directories(m_prefabEditFile.parent_path(), ec);
    std::ofstream out(m_prefabEditFile, std::ios::trunc);
    if (!out)
    {
        setStatus("Could not write " + m_prefabEditFile.filename().string(), 4.0);
        return;
    }
    out << nodeJson.dump(2);
    out.close();
    if (!out)
    {
        setStatus("Could not write " + m_prefabEditFile.filename().string(), 4.0);
        return;
    }
    // As where a prefab is saved from a node: the state that was saved takes its number here.
    closeHistoryStep();
    m_prefabEditBaseline = nodeJson;
    m_sceneBaselineRevision = m_historyCurrent.sceneRevision;
    m_prefabIsUiCache[m_prefabEditId] = false;
    // The scene keeps what it read of each prefab's file. Without this the scene loaded when
    // the edit closes would build its linked instances from the file as it was.
    scene().clearPrefabCatalog();
    setStatus("Saved prefab " + m_prefabEditId, 3.0);
}

void Editor::requestClosePrefabEdit()
{
    if (!m_prefabEdit)
    {
        return;
    }
    if (prefabEditIsDirty())
    {
        m_openPrefabEditDiscardPopup = true;
        return;
    }
    closePrefabEdit(false);
}

void Editor::closePrefabEdit(bool discard)
{
    (void)discard;
    if (!m_prefabEdit)
    {
        return;
    }

    const std::filesystem::path returnPath = m_prefabEditReturnScenePath;
    const bool returnSynced = m_prefabEditReturnSceneSynced;

    // Keep gates on until we either reload successfully or rebind to disposable untitled.
    // Shell content must never sit on the real return path with gates off.
    if (scene().sourcePath() == returnPath || m_scenePath == returnPath)
    {
        const auto shellPath = disposablePrefabEditShellPath();
        scene().setSourcePath(shellPath);
        m_scenePath = shellPath;
        m_sceneDiskSynced = false;
    }

    m_selected = nullptr;
    m_nameEditNode = nullptr;
    clearHierarchyInteractionAfterSceneReplace();
    clearPrefabEditUiDocument();

    // Drop edit flags only after the shell is confirmed off the real return path.
    clearPrefabEditState();

    std::error_code ec;
    // Reload only a disk-synced return path that still exists.
    if (returnSynced && !returnPath.empty() && std::filesystem::exists(returnPath, ec))
    {
        if (!loadWorld3dScene(returnPath))
        {
            // Stay on disposable empty shell - never leave prefab content on the real path.
            if (!loadEmptyPrefabEditShell())
            {
                const auto shellPath = disposablePrefabEditShellPath();
                scene().setSourcePath(shellPath);
                m_scenePath = shellPath;
                m_sceneDiskSynced = false;
            }
            captureSceneBaseline();
            initEditorCamera();
            setStatus("Closed prefab edit but failed to reload " + returnPath.filename().string(), 5.0);
            return;
        }
        setStatus("Closed prefab edit", 2.0);
        return;
    }

    // Missing / unsynced return - untitled empty shell, not bound to the real path.
    if (!loadEmptyPrefabEditShell())
    {
        const auto shellPath = disposablePrefabEditShellPath();
        scene().setSourcePath(shellPath);
        m_scenePath = shellPath;
        m_sceneDiskSynced = false;
    }
    captureSceneBaseline();
    initEditorCamera();
    setStatus(
        returnPath.empty() || !returnSynced
            ? "Closed prefab edit; previous scene was unsaved"
            : "Closed prefab edit; previous scene file was missing",
        4.0);
}


std::optional<bool> Editor::peekLibraryPrefabIsUi(const LibraryAsset& asset)
{
    if (asset.type != "prefab")
    {
        return std::nullopt;
    }
    const auto cached = m_prefabIsUiCache.find(asset.id);
    if (cached != m_prefabIsUiCache.end())
    {
        return cached->second;
    }
    if (m_library.path().empty() || asset.file.empty())
    {
        return std::nullopt;
    }
    const std::filesystem::path file = m_library.path().parent_path() / asset.file;
    std::ifstream in(file);
    if (!in)
    {
        // Do not poison the cache on open failure.
        return std::nullopt;
    }
    try
    {
        nlohmann::json json;
        in >> json;
        if (!json.is_object())
        {
            return std::nullopt;
        }
        const bool isUi = scene().prefabIsUi(json);
        m_prefabIsUiCache[asset.id] = isUi;
        return isUi;
    }
    catch (const std::exception&)
    {
        // Do not poison the cache on parse failure.
        return std::nullopt;
    }
}

bool Editor::prefabDropKindMatches(const ImGuiPayload* hovering, bool wantUi)
{
    if (!hovering || !hovering->IsDataType("MH_PREFAB") || hovering->DataSize <= 0)
    {
        return false;
    }
    const char* prefabId = static_cast<const char*>(hovering->Data);
    if (!prefabId || prefabId[0] == '\0')
    {
        return false;
    }
    const LibraryAsset* asset = m_library.findOfType(prefabId, "prefab");
    if (!asset)
    {
        return false;
    }
    const auto kind = peekLibraryPrefabIsUi(*asset);
    return kind.has_value() && (*kind == wantUi);
}

bool Editor::instantiateLibraryPrefab(
    const LibraryAsset& selected,
    mh::Node* worldParent,
    const mh::vector3* worldPosition,
    int uiParentWidgetIndex)
{
    if (selected.type != "prefab")
    {
        return false;
    }
    if (scene().sourcePath().empty())
    {
        setStatus("Open a scene before instantiating prefabs", 4.0);
        return false;
    }
    const auto contentDir = scene().sourcePath().parent_path();
    const std::filesystem::path file = contentDir / selected.file;
    std::ifstream in(file);
    if (!in)
    {
        setStatus("Could not open " + selected.file, 4.0);
        return false;
    }
    nlohmann::json nodeJson;
    try
    {
        in >> nodeJson;
    }
    catch (const std::exception& ex)
    {
        setStatus(std::string("Prefab JSON is invalid: ") + ex.what(), 5.0);
        return false;
    }
    bool uiPrefab = false;
    float canvasX = 0.f;
    float canvasY = 0.f;
    int uiJsonRootCount = 0;
    try
    {
        uiPrefab = scene().prefabIsUi(nodeJson);
        m_prefabIsUiCache[selected.id] = uiPrefab;
        const bool hasWidgets =
            nodeJson.is_object() && nodeJson.contains("widgets") && nodeJson["widgets"].is_array();
        if (uiPrefab && hasWidgets)
        {
            for (const auto& widget : nodeJson["widgets"])
            {
                if (!widget.is_object())
                {
                    continue;
                }
                std::string parentId;
                if (widget.contains("parentId") && widget["parentId"].is_string())
                {
                    parentId = widget["parentId"].get<std::string>();
                }
                if (!parentId.empty())
                {
                    continue;
                }
                ++uiJsonRootCount;
                if (uiJsonRootCount == 1)
                {
                    if (widget.contains("x") && widget["x"].is_number())
                    {
                        canvasX = widget["x"].get<float>();
                    }
                    if (widget.contains("y") && widget["y"].is_number())
                    {
                        canvasY = widget["y"].get<float>();
                    }
                }
            }
        }
    }
    catch (const std::exception& ex)
    {
        setStatus(std::string("Prefab JSON is invalid: ") + ex.what(), 5.0);
        return false;
    }
    if (uiPrefab)
    {
        if (!m_uiDocumentOpen)
        {
            setStatus("Open a UI document to place this prefab", 4.0);
            return false;
        }
        // Drop-on-widget reparents a single root; multi-root would break layout (e.g. pause).
        if (uiParentWidgetIndex >= 0 && uiJsonRootCount > 1)
        {
            setStatus(
                "UI prefab has multiple roots; drop on canvas root or use a single-root prefab",
                5.0);
            return false;
        }
        const int beforeCount = static_cast<int>(m_uiDocument.widgets.size());
        mh::ui::ActionMap actions;
        std::string prefabError;
        mh::ui::Widget* created = mh::ui::instantiateUiPrefab(
            m_uiDocument,
            m_uiPreviewCanvas,
            file,
            canvasX,
            canvasY,
            actions,
            renderer(),
            prefabError);
        if (!created)
        {
            setStatus(prefabError.empty() ? "Could not instantiate " + selected.id : prefabError, 5.0);
            return false;
        }
        if (uiParentWidgetIndex >= 0
            && uiParentWidgetIndex < beforeCount
            && uiParentWidgetIndex < static_cast<int>(m_uiDocument.widgets.size()))
        {
            const std::string newParentId =
                m_uiDocument.widgets[static_cast<std::size_t>(uiParentWidgetIndex)].id;
            int rootIndex = -1;
            for (int i = beforeCount; i < static_cast<int>(m_uiDocument.widgets.size()); ++i)
            {
                if (m_uiDocument.widgets[static_cast<std::size_t>(i)].parentId.empty())
                {
                    if (rootIndex >= 0)
                    {
                        // Defensive: instantiate produced unexpected multi-root; leave as canvas.
                        rootIndex = -1;
                        break;
                    }
                    rootIndex = i;
                }
            }
            if (rootIndex >= 0)
            {
                mh::ui::DocumentWidget& w =
                    m_uiDocument.widgets[static_cast<std::size_t>(rootIndex)];
                if (convertUiWidgetPoseForReparent(w, newParentId))
                {
                    mh::ui::Anchor parsed = mh::ui::Anchor::None;
                    std::string anchorErr;
                    if (mh::ui::parseAnchor(w.anchor, parsed, anchorErr)
                        && parsed != mh::ui::Anchor::None)
                    {
                        w.anchor = mh::ui::anchorToString(mh::ui::Anchor::None);
                        w.anchorOffsetX = 0.f;
                        w.anchorOffsetY = 0.f;
                    }
                    w.parentId = newParentId;
                    syncScrollContentFromChildren(newParentId);
                }
            }
        }
        int createdIndex = static_cast<int>(m_uiDocument.widgets.size()) - 1;
        for (int i = 0; i < static_cast<int>(m_uiDocument.runtimeWidgets.size()); ++i)
        {
            if (m_uiDocument.runtimeWidgets[static_cast<std::size_t>(i)].get() == created)
            {
                createdIndex = i;
                break;
            }
        }
        // Prefer a document root of the new prefab for selection when available.
        for (int i = beforeCount; i < static_cast<int>(m_uiDocument.widgets.size()); ++i)
        {
            if (m_uiDocument.widgets[static_cast<std::size_t>(i)].parentId.empty()
                || (uiParentWidgetIndex >= 0
                    && m_uiDocument.widgets[static_cast<std::size_t>(i)].parentId
                        == m_uiDocument.widgets[static_cast<std::size_t>(uiParentWidgetIndex)].id))
            {
                createdIndex = i;
                break;
            }
        }
        selectUiWidget(createdIndex);
        markUiPreviewDirty();
        setStatus("Instantiated UI prefab " + selected.id, 3.0);
        return true;
    }

    std::string missing;
    if (!ensurePrefabDependencies(nodeJson, missing))
    {
        setStatus("Prefab needs " + (missing.empty() ? std::string("an asset") : missing), 5.0);
        return false;
    }
    const float aspect = m_viewportHeight > 0.f ? m_viewportWidth / m_viewportHeight : (16.f / 9.f);
    mh::Node* parent = worldParent ? worldParent : createParent();
    mh::Node* created = scene().instantiatePrefab(parent, nodeJson, aspect, worldPosition, nullptr);
    if (!created)
    {
        setStatus("Could not instantiate " + selected.id, 4.0);
        return false;
    }
    clearUiSelection();
    m_selected = created;
    setStatus("Instantiated " + selected.id, 3.0);
    return true;
}

bool Editor::tryDropPrefab(
    const char* prefabId,
    bool targetIsUi,
    mh::Node* worldParent,
    const mh::vector3* worldPosition,
    int uiParentWidgetIndex)
{
    if (m_prefabEdit)
    {
        setStatus("Finish prefab edit (Save or Close) before dropping prefabs into the scene", 3.0);
        return false;
    }

    if (!prefabId || prefabId[0] == '\0')
    {
        return false;
    }
    const LibraryAsset* asset = m_library.findOfType(prefabId, "prefab");
    if (!asset)
    {
        setStatus(std::string("Prefab '") + prefabId + "' was not found", 4.0);
        return false;
    }
    const auto kind = peekLibraryPrefabIsUi(*asset);
    if (!kind.has_value())
    {
        setStatus(std::string("Could not read prefab kind for '") + prefabId + "'", 4.0);
        return false;
    }
    const bool isUi = *kind;
    if (targetIsUi && !isUi)
    {
        setStatus("World prefab cannot drop on UI Hierarchy - use Hierarchy or Viewport", 4.0);
        return false;
    }
    if (!targetIsUi && isUi)
    {
        setStatus("UI prefab cannot drop on Hierarchy/Viewport - use UI Hierarchy", 4.0);
        return false;
    }
    for (int i = 0; i < static_cast<int>(m_library.assets().size()); ++i)
    {
        if (m_library.assets()[static_cast<std::size_t>(i)].id == asset->id)
        {
            m_selectedLibrary = i;
            break;
        }
    }
    return instantiateLibraryPrefab(*asset, worldParent, worldPosition, uiParentWidgetIndex);
}

namespace editor_detail
{
mh::Node* mountImportedSkeleton(mh::Scene& scene, mh::Node* modelRoot, const mh::MeshSkin& skin);
const mh::MeshSkin* loadFirstImportedSkin(
    const mh::Scene& scene,
    const std::vector<LibraryPart>& parts,
    std::unique_ptr<mh::Asset>& held);
} // namespace

mh::Node* Editor::placeModelNodes(
    const std::vector<LibraryPart>& parts,
    const std::string& forcedMaterial,
    mh::Node* parent,
    std::vector<mh::Node*>* placed,
    std::string& error)
{
    if (parts.empty())
    {
        error = "Import failed";
        return nullptr;
    }
    if (!parent)
    {
        parent = &scene().root();
    }
    std::unique_ptr<mh::Asset> skinHeld;
    const mh::MeshSkin* skin = loadFirstImportedSkin(scene(), parts, skinHeld);
    mh::Node* meshMount = nullptr;
    std::vector<mh::Node*> local(parts.size(), nullptr);
    for (std::size_t i = 0; i < parts.size(); ++i)
    {
        const LibraryPart& part = parts[i];
        if (!part.meshId.empty())
        {
            if (!scene().addMeshAsset(part.meshId, part.meshFile))
            {
                error = "Could not add mesh to the scene catalog";
                return nullptr;
            }
        }
        mh::Node* nodeParent = parent;
        if (part.parent >= 0)
        {
            if (part.parent >= static_cast<int>(i) || !local[static_cast<std::size_t>(part.parent)])
            {
                error = "Import failed";
                return nullptr;
            }
            nodeParent = local[static_cast<std::size_t>(part.parent)];
        }
        if (meshMount && nodeParent == local[0])
        {
            nodeParent = meshMount;
        }
        std::string nodeMaterial = forcedMaterial.empty() ? part.materialId : forcedMaterial;
        if (!nodeMaterial.empty() && !scene().material(nodeMaterial))
        {
            if (!ensureMaterialInScene(nodeMaterial))
            {
                nodeMaterial.clear();
            }
        }
        mh::Node* node = part.meshId.empty()
                             ? scene().createEmptyNode(nodeParent, part.name)
                             : scene().createMeshNode(nodeParent, part.name, part.meshId, nodeMaterial);
        if (!node)
        {
            error = "Could not create scene node";
            return nullptr;
        }
        node->setPosition(mh::vector3{part.position[0], part.position[1], part.position[2]});
        node->setRotation(mh::quaternion{
            part.rotation[0], part.rotation[1], part.rotation[2], part.rotation[3]});
        node->setScale(mh::vector3{part.scale[0], part.scale[1], part.scale[2]});
        local[i] = node;
        if (i == 0 && skin)
        {
            meshMount = mountImportedSkeleton(scene(), node, *skin);
        }
    }
    if (placed)
    {
        *placed = local;
    }
    return local.front();
}

namespace editor_detail
{
std::string skinBoneName(const std::string& path)
{
    const auto slash = path.find_last_of("/\\");
    if (slash == std::string::npos)
    {
        return path;
    }
    return path.substr(slash + 1);
}

// Bone nodes are created before the mesh pieces so a shared name (Root, Head)
// resolves to the bone. Create > Animator puts the clip on a child of the
// character, beside these bones. The meshes stay under Meshes with an identity
// transform; the skin on each piece still deforms.
mh::Node* mountImportedSkeleton(mh::Scene& scene, mh::Node* modelRoot, const mh::MeshSkin& skin)
{
    if (!modelRoot || skin.nodes.empty())
    {
        return nullptr;
    }
    const std::size_t count = skin.nodes.size();
    std::vector<int> order;
    order.reserve(count);
    std::vector<char> ready(count, 0);
    bool progressed = true;
    while (progressed)
    {
        progressed = false;
        for (std::size_t i = 0; i < count; ++i)
        {
            if (ready[i])
            {
                continue;
            }
            const int parent = skin.nodes[i].parent;
            if (parent >= 0 && (static_cast<std::size_t>(parent) >= count || !ready[static_cast<std::size_t>(parent)]))
            {
                continue;
            }
            ready[i] = 1;
            order.push_back(static_cast<int>(i));
            progressed = true;
        }
    }
    for (std::size_t i = 0; i < count; ++i)
    {
        if (!ready[i])
        {
            order.push_back(static_cast<int>(i));
        }
    }

    std::vector<mh::Node*> bones(count, nullptr);
    for (int index : order)
    {
        const mh::SkinNode& joint = skin.nodes[static_cast<std::size_t>(index)];
        std::string name = skinBoneName(joint.path);
        if (name.empty())
        {
            continue;
        }
        mh::Node* boneParent = modelRoot;
        if (joint.parent >= 0 && static_cast<std::size_t>(joint.parent) < count)
        {
            if (mh::Node* parentBone = bones[static_cast<std::size_t>(joint.parent)])
            {
                boneParent = parentBone;
            }
        }
        mh::Node* bone = scene.createEmptyNode(boneParent, name);
        if (!bone)
        {
            continue;
        }
        bone->setPosition(joint.position);
        bone->setRotation(joint.rotation);
        bone->setScale(joint.scale);
        bones[static_cast<std::size_t>(index)] = bone;
    }
    return scene.createEmptyNode(modelRoot, "Meshes");
}

const mh::MeshSkin* loadFirstImportedSkin(
    const mh::Scene& scene,
    const std::vector<LibraryPart>& parts,
    std::unique_ptr<mh::Asset>& held)
{
    const auto contentDir = scene.sourcePath().parent_path();
    for (const LibraryPart& part : parts)
    {
        if (part.meshFile.empty())
        {
            continue;
        }
        std::filesystem::path meshPath = pathFromUtf8(part.meshFile);
        if (meshPath.is_relative())
        {
            meshPath = contentDir / meshPath;
        }
        auto loaded = mh::Asset::load(meshPath);
        if (!loaded || !loaded->mesh() || !loaded->mesh()->skin() || loaded->mesh()->skin()->nodes.empty())
        {
            continue;
        }
        held = std::move(loaded);
        return held->mesh()->skin();
    }
    return nullptr;
}
} // namespace

void Editor::addLibraryAssetToScene()
{
    if (m_prefabEdit)
    {
        setStatus("Finish prefab edit (Save or Close) before adding to the scene", 3.0);
        return;
    }
    if (m_selectedLibrary < 0 || m_selectedLibrary >= static_cast<int>(m_library.assets().size()))
    {
        return;
    }

    const LibraryAsset* meshAsset = nullptr;
    const LibraryAsset* materialAsset = nullptr;
    const LibraryAsset& selected = m_library.assets()[static_cast<std::size_t>(m_selectedLibrary)];
    if (selected.type == "mesh" && !selected.parts.empty())
    {
        const std::string id = selected.id;
        const std::vector<LibraryPart> parts = selected.parts;
        const std::string forced = selected.sharedMaterial ? selected.materialId : std::string{};
        std::string placeError;
        mh::Node* created = placeModelNodes(parts, forced, createParent(), nullptr, placeError);
        if (!created)
        {
            setStatus(placeError.empty() ? "Could not create scene node" : placeError, 4.0);
            return;
        }
        clearUiSelection();
        m_selected = created;
        m_inspectAsset = false;
        setStatus("Added " + id + " to the scene", 3.0);
        return;
    }

    if (selected.type == "mesh")
    {
        meshAsset = &selected;
        const std::string matId = selected.materialId.empty() ? selected.id + "_mat" : selected.materialId;
        for (const auto& asset : m_library.assets())
        {
            if (asset.type == "material" && asset.id == matId)
            {
                materialAsset = &asset;
                break;
            }
        }
    }
    else if (selected.type == "material")
    {
        materialAsset = &selected;
        setStatus("Select a mesh to add to the scene", 3.0);
        return;
    }
    else if (selected.type == "prefab")
    {
        instantiateLibraryPrefab(selected, nullptr, nullptr, -1);
        return;
    }
    else
    {
        return;
    }

    if (!scene().addMeshAsset(meshAsset->id, meshAsset->file))
    {
        setStatus("Could not add mesh to the scene catalog", 4.0);
        return;
    }

    std::string materialId;
    if (materialAsset)
    {
        if (!scene().addMaterialAsset(
                materialAsset->id,
                materialAsset->shader.empty() ? "gbuffer" : materialAsset->shader,
                materialAsset->textures,
                renderer(),
                materialAsset->metallic,
                materialAsset->roughness,
                mh::vector3{
                    materialAsset->albedoColor[0],
                    materialAsset->albedoColor[1],
                    materialAsset->albedoColor[2]},
                mh::vector3{
                    materialAsset->emissiveColor[0],
                    materialAsset->emissiveColor[1],
                    materialAsset->emissiveColor[2]},
                materialAsset->emissiveIntensity))
        {
            setStatus("Could not add material to the scene catalog", 4.0);
            return;
        }
        if (mh::Material* live = scene().material(materialAsset->id))
        {
            copyLibrarySurface(*live, *materialAsset);
        }
        materialId = materialAsset->id;
    }

    mh::Node* parent = createParent();
    mh::Node* created = scene().createMeshNode(parent, meshAsset->id, meshAsset->id, materialId);
    if (!created)
    {
        setStatus("Could not create scene node", 4.0);
        return;
    }
    if (mh::GameObject* object = gameObjectOnNode(created))
    {
        if (meshAsset->materialIds.size() > 1)
        {
            for (std::size_t i = 0; i < meshAsset->materialIds.size(); ++i)
            {
                const std::string& slotId = meshAsset->materialIds[i];
                if (!ensureMaterialInScene(slotId))
                {
                    continue;
                }
                if (mh::Material* slot = scene().material(slotId))
                {
                    object->setSharedMaterial(i, slot);
                }
            }
        }
        else if (mh::Material* live = scene().material(materialId))
        {
            object->setMaterial(live);
        }
    }
    clearUiSelection();
    m_selected = created;
    m_inspectAsset = false;
    setStatus("Added " + meshAsset->id + " to the scene", 3.0);
}

void Editor::deleteSelectedLibraryAsset()
{
    if (m_prefabEdit)
    {
        setStatus("Finish prefab edit (Save or Close) before deleting library assets", 3.0);
        return;
    }
    if (m_selectedLibrary < 0 || m_selectedLibrary >= static_cast<int>(m_library.assets().size()))
    {
        return;
    }
    const LibraryAsset& selected = m_library.assets()[static_cast<std::size_t>(m_selectedLibrary)];
    if (selected.type != "mesh" && selected.type != "prefab" && selected.type != "texture"
        && selected.type != "audio" && selected.type != "material")
    {
        m_selectedLibrary = -1;
        return;
    }
    nlohmann::json removed;
    std::string error;
    deleteLibraryAssetById(selected.id, removed, error);
    (void)removed;
    (void)error;
}

namespace
{

// "2 nodes (Root/A, Root/B), 1 mesh (rock)": who uses a material or a mesh, for the status
// line. Three names of each kind at most.
std::string assetUsersText(const nlohmann::json& users)
{
    std::string text;
    const auto add = [&](const char* key, const char* one, const char* many) {
        if (!users.contains(key) || !users[key].is_array() || users[key].empty())
        {
            return;
        }
        const nlohmann::json& list = users[key];
        if (!text.empty())
        {
            text += ", ";
        }
        text += std::to_string(list.size()) + " " + (list.size() == 1 ? one : many) + " (";
        const std::size_t shown = std::min<std::size_t>(list.size(), 3);
        for (std::size_t i = 0; i < shown; ++i)
        {
            text += (i > 0 ? ", " : "") + (list[i].is_string() ? list[i].get<std::string>() : std::string());
        }
        text += list.size() > shown ? ", ...)" : ")";
    };
    add("nodes", "node", "nodes");
    add("meshes", "mesh", "meshes");
    add("prefabs", "prefab", "prefabs");
    return text;
}

// The node from `node` down that the scene cannot write, as its path: the deepest one whose
// children can all be written. `node` itself cannot; `path` is its path.
std::string unwritableNode(const mh::Scene& scene, const mh::Node& node, const std::string& path)
{
    for (const auto& child : node.children())
    {
        if (child && !scene.isRuntimeNode(child.get()) && !scene.exportNode(*child).is_object())
        {
            return unwritableNode(scene, *child, path.empty() ? child->name() : path + "/" + child->name());
        }
    }
    return path;
}

// The nodes from `node` down whose mesh or terrain holds the material itself, each added
// to `users` as its path when it is not there yet. `path` is the path of `node`, written as
// materialUsersInNodes writes one: names joined by '/', with none before the first.
void liveMaterialUsers(
    const mh::Node& node,
    const mh::Material* material,
    const std::string& path,
    std::vector<std::string>& users)
{
    bool holds = false;
    for (const auto& object : node.objects())
    {
        if (!object)
        {
            continue;
        }
        if (const mh::GameObject* mesh = object->asGameObject())
        {
            const std::vector<mh::Material*>& slots = mesh->materials();
            holds = holds || std::find(slots.begin(), slots.end(), material) != slots.end();
        }
        if (const mh::Terrain* terrain = object->asTerrain())
        {
            holds = holds || terrain->material() == material;
        }
    }
    if (holds && std::find(users.begin(), users.end(), path) == users.end())
    {
        users.push_back(path);
    }
    for (const auto& child : node.children())
    {
        if (child)
        {
            liveMaterialUsers(*child, material, path.empty() ? child->name() : path + "/" + child->name(), users);
        }
    }
}

// The same for the nodes that draw one of the meshes.
void liveMeshUsers(
    const mh::Node& node,
    const std::vector<const mh::Mesh*>& meshes,
    const std::string& path,
    std::vector<std::string>& users)
{
    bool draws = false;
    for (const auto& object : node.objects())
    {
        const mh::GameObject* drawn = object ? object->asGameObject() : nullptr;
        draws = draws || (drawn && drawn->mesh() && std::find(meshes.begin(), meshes.end(), drawn->mesh()) != meshes.end());
    }
    if (draws && std::find(users.begin(), users.end(), path) == users.end())
    {
        users.push_back(path);
    }
    for (const auto& child : node.children())
    {
        if (child)
        {
            liveMeshUsers(*child, meshes, path.empty() ? child->name() : path + "/" + child->name(), users);
        }
    }
}

} // namespace

bool Editor::libraryUsersIn(
    const std::function<void(const nlohmann::json& node, const std::string& above, std::vector<std::string>& users)>& inNodes,
    std::vector<std::string>& nodes,
    std::vector<std::string>& prefabs,
    std::string& unwritable)
{
    // The open scene as it would be saved: every component writes the ids of what it uses.
    // A linked instance of a prefab writes what it changed; the rest is in its prefab.
    for (const auto& child : scene().root().children())
    {
        if (!child || isRuntimeHierarchyNode(*child))
        {
            continue;
        }
        const nlohmann::json written = scene().exportNode(*child);
        if (!written.is_object())
        {
            const std::string& root = scene().root().name();
            unwritable = unwritableNode(scene(), *child, root.empty() ? child->name() : root + "/" + child->name());
            return false;
        }
        inNodes(written, scene().root().name(), nodes);
    }
    // A prefab's file names its materials and meshes by id, and the scene it is put in takes
    // them from the library. Read as the file is now: a file that cannot be read names nothing.
    for (const LibraryAsset& asset : m_library.assets())
    {
        if (asset.type != "prefab" || asset.file.empty())
        {
            continue;
        }
        std::ifstream in(mh::contentDir() / pathFromUtf8(asset.file));
        if (!in)
        {
            continue;
        }
        const nlohmann::json file = nlohmann::json::parse(in, nullptr, false);
        std::vector<std::string> found;
        inNodes(file, std::string(), found);
        if (!found.empty())
        {
            prefabs.push_back(asset.id);
        }
    }
    return true;
}

bool Editor::libraryMaterialUsers(const std::string& id, nlohmann::json& users)
{
    users = nlohmann::json::object();
    std::vector<std::string> nodes;
    std::vector<std::string> prefabs;
    std::string unwritable;
    const auto inNodes = [&id](const nlohmann::json& node, const std::string& above, std::vector<std::string>& found) {
        materialUsersInNodes(node, id, above, found);
    };
    if (!libraryUsersIn(inNodes, nodes, prefabs, unwritable))
    {
        users["node"] = unwritable;
        return false;
    }
    // And the nodes as they are now: the nodes of a linked instance are not written above,
    // and a mesh or a terrain among them holds the material itself.
    if (const mh::Material* live = scene().material(id))
    {
        liveMaterialUsers(scene().root(), live, scene().root().name(), nodes);
    }
    if (!nodes.empty())
    {
        users["nodes"] = std::move(nodes);
    }
    std::vector<std::string> meshes = materialUsersInLibrary(m_library.assets(), id);
    if (!meshes.empty())
    {
        users["meshes"] = std::move(meshes);
    }
    if (!prefabs.empty())
    {
        users["prefabs"] = std::move(prefabs);
    }
    return true;
}

bool Editor::libraryMeshUsers(const std::vector<std::string>& ids, nlohmann::json& users)
{
    users = nlohmann::json::object();
    std::vector<std::string> nodes;
    std::vector<std::string> prefabs;
    std::string unwritable;
    const auto inNodes = [&ids](const nlohmann::json& node, const std::string& above, std::vector<std::string>& found) {
        meshUsersInNodes(node, ids, above, found);
    };
    if (!libraryUsersIn(inNodes, nodes, prefabs, unwritable))
    {
        users["node"] = unwritable;
        return false;
    }
    // And the nodes as they are now: those of a linked instance are not written above, and
    // one of them may draw the mesh itself.
    std::vector<const mh::Mesh*> live;
    for (const std::string& id : ids)
    {
        if (const mh::Mesh* mesh = scene().mesh(id))
        {
            live.push_back(mesh);
        }
    }
    if (!live.empty())
    {
        liveMeshUsers(scene().root(), live, scene().root().name(), nodes);
    }
    if (!nodes.empty())
    {
        users["nodes"] = std::move(nodes);
    }
    if (!prefabs.empty())
    {
        users["prefabs"] = std::move(prefabs);
    }
    return true;
}

bool Editor::deleteLibraryAssetById(const std::string& asked, nlohmann::json& out, std::string& error)
{
    // A copy: the caller's may be the id inside the library's own list, which names the next
    // asset, or nothing, once this one is out of it.
    const std::string id = asked;
    out = nlohmann::json::object();
    error.clear();
    if (m_prefabEdit)
    {
        error = "prefab_edit_active";
        setStatus("Finish prefab edit (Save or Close) before deleting library assets", 3.0);
        return false;
    }
    if (id.empty())
    {
        error = "id_required";
        return false;
    }
    int index = -1;
    std::string wantType;
    const int count = static_cast<int>(m_library.assets().size());
    for (int i = 0; i < count; ++i)
    {
        const LibraryAsset& asset = m_library.assets()[static_cast<std::size_t>(i)];
        if (asset.id == id)
        {
            index = i;
            wantType = asset.type;
            break;
        }
    }
    if (index < 0)
    {
        error = "asset_not_found";
        return false;
    }
    if (wantType != "mesh" && wantType != "prefab" && wantType != "texture" && wantType != "audio"
        && wantType != "material")
    {
        error = "asset_not_deletable";
        return false;
    }
    if (wantType == "material")
    {
        // A material goes only when nothing names it. Who does is the answer.
        nlohmann::json users;
        if (!libraryMaterialUsers(id, users))
        {
            // A node the scene cannot write, one left without its mesh for one: `users` has
            // its path.
            const std::string node = users.value("node", "");
            error = "scene_not_readable";
            setStatus("Who uses '" + id + "' cannot be told: the node '" + node +
                      "' cannot be written (a mesh object with no mesh?). Give it a mesh or delete it.", 8.0);
            out["node"] = node;
            return false;
        }
        if (!users.empty())
        {
            error = "material_in_use";
            setStatus("'" + id + "' is in use: " + assetUsersText(users), 6.0);
            out["usedBy"] = std::move(users);
            return false;
        }
    }
    // The ids a scene names a mesh by: its own, and those of the pieces of a model.
    std::vector<std::string> meshIds;
    if (wantType == "mesh")
    {
        meshIds = meshIdsOf(m_library.assets()[static_cast<std::size_t>(index)]);
        // A mesh goes only when nothing names it either: a node left without the mesh it
        // drew cannot be written, and its scene cannot be saved.
        nlohmann::json users;
        if (!libraryMeshUsers(meshIds, users))
        {
            const std::string node = users.value("node", "");
            error = "scene_not_readable";
            setStatus("Who uses '" + id + "' cannot be told: the node '" + node +
                      "' cannot be written (a mesh object with no mesh?). Give it a mesh or delete it.", 8.0);
            out["node"] = node;
            return false;
        }
        if (!users.empty())
        {
            error = "mesh_in_use";
            setStatus("'" + id + "' is in use: " + assetUsersText(users), 6.0);
            out["usedBy"] = std::move(users);
            return false;
        }
    }
    // The open scene may still list a mesh nothing names: its copy goes with it.
    bool unassigned = false;
    for (const std::string& meshId : meshIds)
    {
        if (!scene().hasAsset(meshId))
        {
            continue;
        }
        if (scene().removeAsset(meshId, renderer()))
        {
            unassigned = true;
        }
        else
        {
            mh::logError("Failed to take the mesh '%s' out of the open scene", meshId.c_str());
        }
    }
    if (!m_library.remove(id))
    {
        error = "library_update_failed";
        setStatus("Could not remove '" + id + "' from the project", 4.0);
        mh::logError("Failed to remove '%s' from project.json", id.c_str());
        return false;
    }
    if (wantType == "prefab")
    {
        m_prefabIsUiCache.erase(id);
    }
    // The scene keeps a copy of the project's library and reads it again after this: an
    // instance of a linked prefab is filled from that copy, and what has just gone could
    // come back from it. Of a prefab that is gone: a node of the open scene still linked to
    // it is written as a node of its own, and the log says so.
    scene().clearPrefabCatalog();
    // The open scene may still list a material nothing names: its copy goes with it.
    bool sceneCopyRemoved = false;
    if (wantType == "material")
    {
        const std::vector<std::string> listed = scene().materialAssetIds();
        if (std::find(listed.begin(), listed.end(), id) != listed.end())
        {
            sceneCopyRemoved = scene().removeAsset(id, renderer());
            if (!sceneCopyRemoved)
            {
                mh::logError("Failed to take the material '%s' out of the open scene", id.c_str());
            }
        }
    }
    if (sceneCopyRemoved || unassigned)
    {
        // Undo rebuilds the nodes of an earlier state, and one that named this material or
        // this mesh could no longer be built: its whole tree would be gone. The history
        // starts again here, with the scene as changed since it was saved.
        resetEditorHistory();
    }
    // The content browser shows which files the library holds.
    m_contentStale = true;
    if (m_selectedLibrary == index)
    {
        int nextSel = -1;
        for (int i = index; i < static_cast<int>(m_library.assets().size()); ++i)
        {
            if (m_library.assets()[static_cast<std::size_t>(i)].type == wantType)
            {
                nextSel = i;
                break;
            }
        }
        if (nextSel < 0)
        {
            for (int i = index - 1; i >= 0; --i)
            {
                if (m_library.assets()[static_cast<std::size_t>(i)].type == wantType)
                {
                    nextSel = i;
                    break;
                }
            }
        }
        m_selectedLibrary = nextSel;
    }
    else if (m_selectedLibrary > index)
    {
        --m_selectedLibrary;
    }
    setStatus("Removed " + id + " from the project", 3.0);
    out = {{"id", id}, {"type", wantType}, {"unassigned", unassigned}, {"filesKept", true}};
    if (wantType == "material")
    {
        out["sceneCopyRemoved"] = sceneCopyRemoved;
    }
    return true;
}

namespace editor_detail
{

bool materialSlotSupported(const std::string& shaderId, const std::string& slot)
{
    if (slot != "albedo" && slot != "diffuse" && slot != "baseColor" && slot != "normal" &&
        slot != "metallic" && slot != "roughness" && slot != "faceMask")
    {
        return false;
    }
    if (mh::isTerrainShaderName(shaderId))
    {
        return slot == "albedo" || slot == "normal" || slot == "metallic" || slot == "roughness";
    }
    const mh::VisualStyleShader* desc = mh::visualStyleShader(shaderId);
    if (!desc)
    {
        // The face mask belongs to the Toon shaders, which list it.
        return slot != "faceMask";
    }
    for (int i = 0; i < desc->slotCount; ++i)
    {
        if (desc->slots[i].name && slot == desc->slots[i].name)
        {
            return true;
        }
    }
    return false;
}

std::string materialColorSlot(const std::string& shaderId)
{
    const mh::VisualStyleShader* desc = mh::visualStyleShader(shaderId);
    if (!desc)
    {
        return "albedo";
    }
    for (int i = 0; i < desc->slotCount; ++i)
    {
        const char* name = desc->slots[i].name;
        if (!name)
        {
            continue;
        }
        if (std::strcmp(name, "baseColor") == 0 || std::strcmp(name, "albedo") == 0 ||
            std::strcmp(name, "diffuse") == 0)
        {
            return name;
        }
    }
    return "albedo";
}

// Style ids select that style's base shader. Fresnel and skin stay explicit ids.
std::string resolveMaterialShaderRequest(const std::string& requested, std::string& error)
{
    error.clear();
    if (requested.empty())
    {
        error = "shader_required";
        return {};
    }
    std::string shaderId = requested;
    if (requested == "default")
    {
        shaderId = "gbuffer";
    }
    else if (requested == "disney")
    {
        shaderId = "gbuffer_disney";
    }
    else if (requested == "toon")
    {
        shaderId = "gbuffer_toon";
    }
    else if (requested == "comic")
    {
        shaderId = "gbuffer_comic";
    }
    else if (requested == "comic_no_normal")
    {
        shaderId = "gbuffer_comic_nonormal";
    }
    else if (requested == "watercolor_comic" || requested == "pencil_comic")
    {
        // Pencil comic has no surface shader of its own: it draws the Watercolor materials.
        shaderId = "gbuffer_watercolor";
    }
    else if (requested == "soft_toon")
    {
        // Soft toon has no surface shader of its own: it draws the Toon materials.
        shaderId = "gbuffer_toon";
    }
    const mh::VisualStyleShader* desc = mh::visualStyleShader(shaderId);
    if (!desc || !desc->implemented || mh::isTerrainShaderName(shaderId))
    {
        error = mh::isTerrainShaderName(shaderId) ? "terrain_shader" : "shader_invalid";
        return {};
    }
    return shaderId;
}

std::string colorTextureKey(const std::map<std::string, std::string>& values, const std::string& slot)
{
    const char* names[] = {slot.c_str(), "albedo", "diffuse", "baseColor"};
    for (const char* name : names)
    {
        if (!name || name[0] == '\0')
        {
            continue;
        }
        const auto it = values.find(name);
        if (it != values.end() && !it->second.empty())
        {
            return it->first;
        }
    }
    return {};
}

template <typename Map>
void keepColorEntry(Map& map, const std::string& from, const std::string& to)
{
    using Mapped = typename Map::mapped_type;
    bool has = false;
    Mapped kept{};
    if (!from.empty())
    {
        const auto it = map.find(from);
        if (it != map.end())
        {
            kept = it->second;
            has = true;
        }
    }
    map.erase("albedo");
    map.erase("diffuse");
    map.erase("baseColor");
    if (has)
    {
        map.emplace(to, std::move(kept));
    }
}

void stampFresnelOnMaterial(mh::Node& node, mh::Material* live, const mh::vector3& color, float intensity)
{
    for (const auto& object : node.objects())
    {
        mh::GameObject* mesh = object ? object->asGameObject() : nullptr;
        if (!mesh)
        {
            continue;
        }
        const std::vector<mh::Material*>& slots = mesh->materials();
        for (std::size_t index = 0; index < slots.size(); ++index)
        {
            if (slots[index] != live || mesh->usingMaterialInstance(index))
            {
                continue;
            }
            mesh->setFresnel(true);
            mesh->setFresnelColor(color);
            mesh->setFresnelIntensity(intensity);
            break;
        }
    }
    for (const auto& child : node.children())
    {
        if (child)
        {
            stampFresnelOnMaterial(*child, live, color, intensity);
        }
    }
}

} // namespace

bool Editor::resolveLibraryTexture(
    const std::string& textureIdOrPath, std::string& fileOut, std::string& error)
{
    fileOut.clear();
    error.clear();
    if (textureIdOrPath.empty())
    {
        error = "texture_required";
        return false;
    }
    const auto projectDir = scene().sourcePath().parent_path();
    if (projectDir.empty())
    {
        error = "no_scene_path";
        return false;
    }

    std::string file;
    if (const LibraryAsset* texture = m_library.findOfType(textureIdOrPath, "texture"))
    {
        file = texture->file;
    }
    else
    {
        for (const LibraryAsset& asset : m_library.assets())
        {
            if (asset.type == "texture" && asset.file == textureIdOrPath)
            {
                file = asset.file;
                break;
            }
        }
    }
    if (file.empty())
    {
        std::filesystem::path raw = pathFromUtf8(textureIdOrPath);
        if (!raw.is_absolute())
        {
            raw = projectDir / raw;
        }
        std::error_code relEc;
        const std::filesystem::path relative = std::filesystem::relative(raw, projectDir, relEc);
        bool inside = !relEc && !relative.empty();
        if (inside)
        {
            for (const auto& part : relative)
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
            error = "path_outside_content";
            return false;
        }
        std::error_code existsEc;
        if (!std::filesystem::is_regular_file(raw, existsEc) || !isImageFile(raw))
        {
            error = "texture_not_found";
            return false;
        }
        file = genericUtf8Path(relative);
    }
    else
    {
        std::filesystem::path cooked = pathFromUtf8(file);
        if (cooked.is_relative())
        {
            cooked = projectDir / cooked;
        }
        std::error_code existsEc;
        if (!std::filesystem::is_regular_file(cooked, existsEc) || !isImageFile(cooked))
        {
            error = "texture_not_found";
            return false;
        }
    }
    fileOut = file;
    return true;
}

bool Editor::createLibraryMaterial(
    const std::string& id,
    const std::string& shader,
    const std::string& albedoTexture,
    const std::string& normalTexture,
    const float* emissionRgb,
    bool writeEmission,
    float emissionIntensity,
    nlohmann::json& out,
    std::string& error,
    const bool* transparent,
    const float* opacity,
    const bool* cutout,
    const float* alphaCutoff,
    const bool* doubleSided)
{
    out = nlohmann::json::object();
    error.clear();
    if (m_prefabEdit)
    {
        error = "prefab_edit_active";
        setStatus("Finish prefab edit (Save or Close) before creating materials", 3.0);
        return false;
    }
    if (id.empty())
    {
        error = "id_required";
        return false;
    }
    if (ProjectLibrary::sanitizeId(id) != id)
    {
        error = "id_invalid";
        return false;
    }
    if (m_library.find(id) || scene().hasAsset(id))
    {
        error = "id_in_use";
        return false;
    }
    if (albedoTexture.empty())
    {
        error = "albedo_required";
        return false;
    }

    std::string albedoFile;
    if (!resolveLibraryTexture(albedoTexture, albedoFile, error))
    {
        return false;
    }

    std::string shaderId = shader;
    if (shaderId.empty())
    {
        const mh::VisualStyleDesc& style = mh::visualStyleDesc(scene().visualStyle());
        for (int i = 0; i < style.shaderCount; ++i)
        {
            if (style.shaders[i].implemented && style.shaders[i].id)
            {
                shaderId = style.shaders[i].id;
                break;
            }
        }
    }
    if (shaderId.empty())
    {
        shaderId = "gbuffer";
    }
    const mh::VisualStyleShader* requested = mh::visualStyleShader(shaderId);
    if (!requested || !requested->implemented)
    {
        error = "shader_invalid";
        return false;
    }
    const bool cutoutOn = cutout ? *cutout : mh::shaderAlphaTested(shaderId.c_str());
    if (const char* aligned =
            mh::storedCutoutShader(shaderId.c_str(), cutoutOn, scene().visualStyle()))
    {
        shaderId = aligned;
    }
    const mh::VisualStyleShader* desc = mh::visualStyleShader(shaderId);
    if (!desc || !desc->implemented)
    {
        error = "shader_invalid";
        return false;
    }
    const char* colorSlot = "albedo";
    for (int i = 0; i < desc->slotCount; ++i)
    {
        const char* name = desc->slots[i].name;
        if (!name)
        {
            continue;
        }
        if (std::strcmp(name, "baseColor") == 0 || std::strcmp(name, "albedo") == 0 ||
            std::strcmp(name, "diffuse") == 0)
        {
            colorSlot = name;
            break;
        }
    }

    std::string normalFile;
    if (!normalTexture.empty())
    {
        if (!materialSlotSupported(shaderId, "normal"))
        {
            error = "normal_unsupported";
            return false;
        }
        if (!resolveLibraryTexture(normalTexture, normalFile, error))
        {
            return false;
        }
    }

    mh::vector3 emissive{0.f, 0.f, 0.f};
    float intensity = 0.f;
    if (writeEmission)
    {
        if (emissionRgb)
        {
            emissive = {emissionRgb[0], emissionRgb[1], emissionRgb[2]};
        }
        intensity = std::clamp(emissionIntensity, 0.f, 16.f);
    }

    const bool transparentOn = transparent ? *transparent : false;
    float opacityValue = opacity ? *opacity : 1.f;
    if (opacityValue < 0.f)
    {
        opacityValue = 0.f;
    }
    if (opacityValue > 1.f)
    {
        opacityValue = 1.f;
    }

    LibraryAsset asset;
    asset.id = id;
    asset.type = "material";
    asset.shader = shaderId;
    asset.name = id;
    asset.transparent = transparentOn;
    asset.opacity = opacityValue;
    float cutoffValue = 0.5f;
    if (alphaCutoff)
    {
        cutoffValue = *alphaCutoff;
        if (cutoffValue < 0.f)
        {
            cutoffValue = 0.f;
        }
        if (cutoffValue > 1.f)
        {
            cutoffValue = 1.f;
        }
    }
    const bool doubleOn = doubleSided ? *doubleSided : false;
    asset.cutout = cutoutOn;
    asset.alphaCutoff = cutoffValue;
    asset.doubleSided = doubleOn;
    asset.textures[colorSlot] = albedoFile;
    if (!normalFile.empty())
    {
        asset.textures["normal"] = normalFile;
    }
    if (writeEmission)
    {
        asset.emissiveColor[0] = emissive.x;
        asset.emissiveColor[1] = emissive.y;
        asset.emissiveColor[2] = emissive.z;
        asset.emissiveIntensity = intensity;
    }
    if (!m_library.add(std::move(asset)))
    {
        error = "library_update_failed";
        setStatus("Failed to update project.json", 4.0);
        return false;
    }
    std::map<std::string, std::string> textures;
    textures[colorSlot] = albedoFile;
    if (!normalFile.empty())
    {
        textures["normal"] = normalFile;
    }
    if (!scene().addMaterialAsset(
            id,
            shaderId,
            textures,
            renderer(),
            0.f,
            0.5f,
            mh::vector3{1.f, 1.f, 1.f},
            emissive,
            intensity))
    {
        m_library.remove(id);
        error = "create_failed";
        setStatus("Could not create material id", 2.5);
        return false;
    }
    mh::Material* created = scene().material(id);
    const bool albedoOk = created && scene().materialTextureFile(created, colorSlot) == albedoFile;
    const bool normalOk =
        normalFile.empty() || (created && scene().materialTextureFile(created, "normal") == normalFile);
    if (!albedoOk || !normalOk)
    {
        scene().removeAsset(id, renderer());
        m_library.remove(id);
        error = "texture_not_found";
        setStatus("Failed to load " + (albedoOk ? normalFile : albedoFile), 2.5);
        return false;
    }
    created->setTransparent(transparentOn);
    created->setOpacity(opacityValue);
    created->setCutout(cutoutOn);
    created->setAlphaCutoff(cutoffValue);
    created->setDoubleSided(doubleOn);

    const int count = static_cast<int>(m_library.assets().size());
    for (int i = 0; i < count; ++i)
    {
        if (m_library.assets()[static_cast<std::size_t>(i)].id == id)
        {
            m_selectedLibrary = i;
            break;
        }
    }
    clearUiSelection();
    // The new material is the library's selected row. The Inspector stays on the scene: this
    // is a command's doing, and nobody clicked on the material.
    m_inspectAsset = false;
    setStatus("Created material " + id, 3.0);
    out = {
        {"id", id},
        {"shader", shaderId},
        {"slot", colorSlot},
        {"albedo", albedoFile},
        {"transparent", transparentOn},
        {"opacity", opacityValue},
        {"cutout", cutoutOn},
        {"alphaCutoff", cutoffValue},
        {"doubleSided", doubleOn},
    };
    if (!normalFile.empty())
    {
        out["normal"] = normalFile;
    }
    if (writeEmission)
    {
        out["emission"] = nlohmann::json::array({emissive.x, emissive.y, emissive.z});
        out["emissionIntensity"] = intensity;
    }
    return true;
}

bool Editor::setLibraryMaterialTexture(
    const std::string& id,
    const std::string& slot,
    const std::string& textureId,
    nlohmann::json& out,
    std::string& error)
{
    out = nlohmann::json::object();
    error.clear();
    if (m_prefabEdit)
    {
        error = "prefab_edit_active";
        setStatus("Finish prefab edit (Save or Close) before editing materials", 3.0);
        return false;
    }
    if (id.empty())
    {
        error = "id_required";
        return false;
    }
    if (slot.empty())
    {
        error = "slot_required";
        return false;
    }
    if (slot == "emission" || slot == "emissive" || slot == "emissiveMap")
    {
        error = "emission_texture_unsupported";
        return false;
    }

    mh::Material* live = scene().material(id);
    const LibraryAsset* library = m_library.findOfType(id, "material");
    if (!live && !library)
    {
        error = "material_not_found";
        return false;
    }
    const std::string shaderId =
        live ? live->shader() : (library->shader.empty() ? std::string("gbuffer") : library->shader);
    std::string resolvedSlot = slot;
    if ((slot == "albedo" || slot == "diffuse" || slot == "baseColor") &&
        !materialSlotSupported(shaderId, slot))
    {
        resolvedSlot = materialColorSlot(shaderId);
    }
    if (!materialSlotSupported(shaderId, resolvedSlot))
    {
        error = "slot_unsupported";
        return false;
    }
    if (!live)
    {
        if (!ensureMaterialInScene(id))
        {
            error = "material_not_found";
            return false;
        }
        live = scene().material(id);
    }
    if (!live)
    {
        error = "material_not_found";
        return false;
    }

    if (textureId.empty())
    {
        if (!scene().clearMaterialTexture(live, resolvedSlot, renderer()))
        {
            error = "clear_failed";
            return false;
        }
        syncLibraryMaterial(*live);
        out = {{"id", id}, {"slot", resolvedSlot}, {"texture", ""}};
        setStatus("Cleared " + resolvedSlot + " on " + id, 2.5);
        return true;
    }

    std::string file;
    if (!resolveLibraryTexture(textureId, file, error))
    {
        return false;
    }
    if (!scene().setMaterialTexture(live, resolvedSlot, pathFromUtf8(file), renderer()) ||
        scene().materialTextureFile(live, resolvedSlot) != file)
    {
        error = "texture_not_found";
        setStatus("Failed to load " + file, 2.5);
        return false;
    }
    syncLibraryMaterial(*live);
    out = {{"id", id}, {"slot", resolvedSlot}, {"texture", file}};
    setStatus("Set " + resolvedSlot + " on " + id, 2.5);
    return true;
}

bool Editor::setLibraryMaterial(
    const std::string& id,
    const bool* transparent,
    const float* opacity,
    nlohmann::json& out,
    std::string& error,
    const bool* cutout,
    const float* alphaCutoff,
    const bool* doubleSided)
{
    out = nlohmann::json::object();
    error.clear();
    if (m_prefabEdit)
    {
        error = "prefab_edit_active";
        setStatus("Finish prefab edit (Save or Close) before editing materials", 3.0);
        return false;
    }
    if (id.empty())
    {
        error = "id_required";
        return false;
    }
    if (!transparent && !opacity && !cutout && !alphaCutoff && !doubleSided)
    {
        error = "property_required";
        return false;
    }

    LibraryAsset* asset = m_library.findOfType(id, "material");
    if (!asset)
    {
        error = "material_not_found";
        return false;
    }

    const bool previousTransparent = asset->transparent;
    const float previousOpacity = asset->opacity;
    const bool previousCutout = asset->cutout;
    const float previousCutoff = asset->alphaCutoff;
    const bool previousDouble = asset->doubleSided;
    const std::string previousShader = asset->shader;
    if (transparent)
    {
        asset->transparent = *transparent;
    }
    if (opacity)
    {
        float value = *opacity;
        if (value < 0.f)
        {
            value = 0.f;
        }
        if (value > 1.f)
        {
            value = 1.f;
        }
        asset->opacity = value;
    }
    if (cutout)
    {
        asset->cutout = *cutout;
        if (const char* aligned =
                mh::storedCutoutShader(asset->shader.c_str(), asset->cutout, scene().visualStyle()))
        {
            asset->shader = aligned;
        }
    }
    if (alphaCutoff)
    {
        float value = *alphaCutoff;
        if (value < 0.f)
        {
            value = 0.f;
        }
        if (value > 1.f)
        {
            value = 1.f;
        }
        asset->alphaCutoff = value;
    }
    if (doubleSided)
    {
        asset->doubleSided = *doubleSided;
    }

    mh::Material* live = scene().material(id);
    const bool liveWasTransparent = live && live->transparent();
    const float liveWasOpacity = live ? live->opacity() : 1.f;
    const bool liveWasCutout = live && live->cutout();
    const float liveWasCutoff = live ? live->alphaCutoff() : 0.5f;
    const bool liveWasDouble = live && live->doubleSided();
    const std::string liveWasShader = live ? live->shader() : std::string{};
    if (live)
    {
        live->setTransparent(asset->transparent);
        live->setOpacity(asset->opacity);
        live->setCutout(asset->cutout);
        live->setAlphaCutoff(asset->alphaCutoff);
        live->setDoubleSided(asset->doubleSided);
        live->setShader(asset->shader);
    }
    if (!m_library.save())
    {
        asset->transparent = previousTransparent;
        asset->opacity = previousOpacity;
        asset->cutout = previousCutout;
        asset->alphaCutoff = previousCutoff;
        asset->doubleSided = previousDouble;
        asset->shader = previousShader;
        if (live)
        {
            live->setTransparent(liveWasTransparent);
            live->setOpacity(liveWasOpacity);
            live->setCutout(liveWasCutout);
            live->setAlphaCutoff(liveWasCutoff);
            live->setDoubleSided(liveWasDouble);
            live->setShader(liveWasShader);
        }
        error = "library_update_failed";
        setStatus("Failed to update project.json", 4.0);
        return false;
    }
    if (live)
    {
        // Catalog fields are not in the node baseline. Mark the scene dirty so
        // Close asks for a save and scene.json keeps transparent and opacity.
        m_sceneDiskSynced = false;
    }

    out = {
        {"id", id},
        {"transparent", asset->transparent},
        {"opacity", asset->opacity},
        {"cutout", asset->cutout},
        {"alphaCutoff", asset->alphaCutoff},
        {"doubleSided", asset->doubleSided},
        {"shader", asset->shader},
        {"persisted", true},
        {"inScene", live != nullptr},
    };
    setStatus("Updated material " + id, 2.5);
    return true;
}

bool Editor::setLibraryMaterialShader(
    const std::string& id,
    const std::string& shader,
    nlohmann::json& out,
    std::string& error)
{
    out = nlohmann::json::object();
    error.clear();
    if (m_prefabEdit)
    {
        error = "prefab_edit_active";
        setStatus("Finish prefab edit (Save or Close) before editing materials", 3.0);
        return false;
    }
    if (id.empty())
    {
        error = "id_required";
        return false;
    }

    LibraryAsset* asset = m_library.findOfType(id, "material");
    if (!asset)
    {
        error = "material_not_found";
        return false;
    }
    mh::Material* live = scene().material(id);
    if (mh::isTerrainShaderName(asset->shader) || (live && mh::isTerrainShaderName(live->shader())))
    {
        error = "terrain_shader";
        return false;
    }

    const std::string resolvedShader = resolveMaterialShaderRequest(shader, error);
    if (resolvedShader.empty())
    {
        return false;
    }
    // A fresnel id enables the mesh effect and stores the surface shader.
    const char* fresnelBase = mh::fresnelBaseShader(resolvedShader.c_str());
    const bool enableFresnel = fresnelBase != nullptr;
    const std::string shaderId = enableFresnel ? std::string(fresnelBase) : resolvedShader;
    const std::string colorSlot = materialColorSlot(shaderId);

    const std::string previousShader = asset->shader;
    const bool previousCutout = asset->cutout;
    const float previousEmissiveIntensity = asset->emissiveIntensity;
    const auto previousTextures = asset->textures;
    const auto previousSources = asset->textureSources;
    const auto previousSpaces = asset->textureColorSpaces;
    const auto previousDirectX = asset->textureDirectX;
    const std::string previousLiveShader = live ? live->shader() : std::string{};
    const bool previousLiveCutout = live && live->cutout();
    const std::string previousAlbedo = live ? scene().materialTextureFile(live, "albedo") : std::string{};
    const std::string previousDiffuse = live ? scene().materialTextureFile(live, "diffuse") : std::string{};
    const std::string previousBase = live ? scene().materialTextureFile(live, "baseColor") : std::string{};

    std::string colorFrom = colorTextureKey(asset->textures, colorSlot);
    if (colorFrom.empty())
    {
        colorFrom = colorTextureKey(asset->textureSources, colorSlot);
    }
    asset->shader = shaderId;
    asset->cutout = mh::shaderAlphaTested(shaderId.c_str());
    keepColorEntry(asset->textures, colorFrom, colorSlot);
    keepColorEntry(asset->textureSources, colorFrom, colorSlot);
    keepColorEntry(asset->textureColorSpaces, colorFrom, colorSlot);
    keepColorEntry(asset->textureDirectX, colorFrom, colorSlot);

    auto restoreLibrary = [&]() {
        asset->shader = previousShader;
        asset->cutout = previousCutout;
        asset->textures = previousTextures;
        asset->textureSources = previousSources;
        asset->textureColorSpaces = previousSpaces;
        asset->textureDirectX = previousDirectX;
        asset->emissiveIntensity = previousEmissiveIntensity;
    };
    auto putLiveColor = [&](const char* slot, const std::string& file) {
        if (!live || file.empty())
        {
            return true;
        }
        return scene().setMaterialTexture(live, slot, pathFromUtf8(file), renderer());
    };
    auto clearLiveColors = [&]() {
        if (!live)
        {
            return true;
        }
        for (const char* slot : {"albedo", "diffuse", "baseColor"})
        {
            if (scene().materialTextureFile(live, slot).empty())
            {
                continue;
            }
            if (!scene().clearMaterialTexture(live, slot, renderer()))
            {
                return false;
            }
        }
        return true;
    };
    auto restoreLive = [&](bool colors) {
        if (!live)
        {
            return;
        }
        live->setShader(previousLiveShader);
        live->setCutout(previousLiveCutout);
        if (!colors)
        {
            return;
        }
        clearLiveColors();
        putLiveColor("albedo", previousAlbedo);
        putLiveColor("diffuse", previousDiffuse);
        putLiveColor("baseColor", previousBase);
    };

    bool liveColorsMoved = false;
    if (live)
    {
        live->setShader(shaderId);
        live->setCutout(asset->cutout);
        bool extraColor = false;
        for (const char* slot : {"albedo", "diffuse", "baseColor"})
        {
            if (colorSlot != slot && !scene().materialTextureFile(live, slot).empty())
            {
                extraColor = true;
                break;
            }
        }
        if (extraColor)
        {
            std::string liveFile;
            const char* order[] = {colorSlot.c_str(), "albedo", "diffuse", "baseColor"};
            for (const char* slot : order)
            {
                if (!slot || slot[0] == '\0')
                {
                    continue;
                }
                const std::string file = scene().materialTextureFile(live, slot);
                if (!file.empty())
                {
                    liveFile = file;
                    break;
                }
            }
            liveColorsMoved = true;
            if (!clearLiveColors() || !putLiveColor(colorSlot.c_str(), liveFile))
            {
                restoreLibrary();
                restoreLive(true);
                error = "texture_not_found";
                setStatus("Failed to move the color texture on " + id, 3.0);
                return false;
            }
        }
    }

    if (enableFresnel)
    {
        asset->emissiveIntensity = 0.f;
    }

    if (!m_library.save())
    {
        restoreLibrary();
        restoreLive(liveColorsMoved);
        error = "library_update_failed";
        setStatus("Failed to update project.json", 4.0);
        return false;
    }
    if (live && enableFresnel)
    {
        const mh::vector3 edge = live->emissiveColor();
        const float edgeIntensity = live->emissiveIntensity();
        stampFresnelOnMaterial(scene().root(), live, edge, edgeIntensity);
        live->setEmissiveIntensity(0.f);
    }
    if (live && (previousLiveShader != shaderId || liveColorsMoved || enableFresnel))
    {
        // The catalog shader is not in the node baseline. Fresnel flags are, on the mesh.
        m_sceneDiskSynced = false;
    }

    std::string colorFile;
    const auto colorIt = asset->textures.find(colorSlot);
    if (colorIt != asset->textures.end())
    {
        colorFile = colorIt->second;
    }
    out = {
        {"id", id},
        {"shader", shaderId},
        {"cutout", asset->cutout},
        {"slot", colorSlot},
        {"texture", colorFile},
        {"persisted", true},
        {"inScene", live != nullptr},
    };
    if (enableFresnel)
    {
        out["fresnel"] = true;
        if (live)
        {
            setStatus("Fresnel is on meshes that use " + id + ". Stored shader is " + shaderId, 3.5);
        }
        else
        {
            setStatus("Stored shader for " + id + " is " + shaderId + ". No open-scene mesh uses it.", 3.5);
        }
    }
    else
    {
        setStatus("Shader " + id + " is " + shaderId, 2.5);
    }
    return true;
}

bool Editor::captureViewport(const std::string& pathText, nlohmann::json& out, std::string& error)
{
    out = nlohmann::json::object();
    error.clear();
    if (pathText.empty())
    {
        error = "path_required";
        return false;
    }

    std::filesystem::path file = pathFromUtf8(pathText);
    const auto projectDir = scene().sourcePath().parent_path();
    if (!file.is_absolute())
    {
        if (projectDir.empty())
        {
            error = "no_scene_path";
            return false;
        }
        file = projectDir / file;
        std::error_code relEc;
        const std::filesystem::path relative = std::filesystem::relative(file, projectDir, relEc);
        bool inside = !relEc && !relative.empty();
        if (inside)
        {
            for (const auto& part : relative)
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
            error = "path_outside_project";
            return false;
        }
    }

    std::string ext = file.extension().string();
    for (char& ch : ext)
    {
        ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
    }
    if (ext != ".png")
    {
        error = "path_not_png";
        return false;
    }

    mh::Image image;
    if (!renderer().readCompositeImage(image))
    {
        error = "capture_unavailable";
        return false;
    }
    std::error_code dirEc;
    if (!file.parent_path().empty())
    {
        std::filesystem::create_directories(file.parent_path(), dirEc);
    }
    if (!mh::saveImage(file, image))
    {
        error = "write_failed";
        return false;
    }
    out = {{"path", genericUtf8Path(file)}, {"width", image.width}, {"height", image.height}};
    setStatus("Saved viewport " + genericUtf8Path(file), 3.0);
    return true;
}

void Editor::finishBuildGame(const std::string& text, bool ok, const std::filesystem::path& reveal)
{
    m_buildForWeb = false;
    m_buildGamePhase = BuildGamePhase::Idle;
    // Build Game may have compiled the other configuration's behaviours; what this editor
    // loads is always its own.
    m_behaviourModule.watchProject(mh::contentDir(), kEditorBehaviourPreset);
    m_buildGameOk = ok;
    m_buildGameMessage = text;
    m_openBuildGamePopup = true;
    setStatus(text, 8.0);
    if (!ok)
    {
        mh::logError("Build Game: %s", text.c_str());
        return;
    }
    mh::logInfo("Build Game: %s", text.c_str());
    if (!reveal.empty())
    {
        revealInFileExplorer(reveal);
    }
}

namespace
{

std::string trimBuildField(std::string text)
{
    std::size_t begin = 0;
    while (begin < text.size() && (text[begin] == ' ' || text[begin] == '\t'))
    {
        ++begin;
    }
    std::size_t end = text.size();
    while (end > begin && (text[end - 1] == ' ' || text[end - 1] == '\t' || text[end - 1] == '\r'))
    {
        --end;
    }
    return text.substr(begin, end - begin);
}

bool buildFieldTextOk(const std::string& text, std::size_t limit, const char* label, std::string& error)
{
    if (text.size() > limit)
    {
        error = std::string(label) + " is too long";
        return false;
    }
    for (unsigned char c : text)
    {
        if (c < 32)
        {
            error = std::string(label) + " cannot contain a line break";
            return false;
        }
    }
    error.clear();
    return true;
}

void copyBuildField(char* dest, std::size_t destSize, const std::string& text)
{
    if (destSize == 0)
    {
        return;
    }
    std::snprintf(dest, destSize, "%s", text.c_str());
}

bool drawBuildPngField(const char* label, std::string& value, const std::filesystem::path& projectRoot)
{
    bool changed = false;
    const char* preview = value.empty() ? "(none)" : value.c_str();
    if (!ImGui::BeginCombo(label, preview))
    {
        return false;
    }
    if (ImGui::Selectable("(none)", value.empty()))
    {
        if (!value.empty())
        {
            value.clear();
            changed = true;
        }
    }
    std::error_code ec;
    if (std::filesystem::exists(projectRoot, ec))
    {
        for (const auto& entry : std::filesystem::recursive_directory_iterator(projectRoot, ec))
        {
            if (!entry.is_regular_file(ec))
            {
                continue;
            }
            std::string ext = genericUtf8Path(entry.path().extension());
            for (char& c : ext)
            {
                c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
            }
            if (ext != ".png")
            {
                continue;
            }
            const auto rel = std::filesystem::relative(entry.path(), projectRoot, ec);
            if (ec || rel.empty() || isProjectSourceRelative(rel) || isProjectBuildRelative(rel))
            {
                continue;
            }
            const std::string name = genericUtf8Path(rel);
            const bool selected = (name == value);
            if (ImGui::Selectable(name.c_str(), selected))
            {
                if (value != name)
                {
                    value = name;
                    changed = true;
                }
            }
            if (selected)
            {
                ImGui::SetItemDefaultFocus();
            }
        }
    }
    ImGui::EndCombo();
    return changed;
}

} // namespace

void Editor::loadBuildGameForm()
{
    m_buildFormStatus.clear();
    const std::string stem = m_library.executablePresent() ? m_library.executable() : std::string();
    copyBuildField(m_buildExecutable, sizeof(m_buildExecutable), stem);

    const ProjectGraphics& graphics = m_library.graphics();
    std::string title = graphics.present ? graphics.title : std::string();
    if (title.empty())
    {
        title = pathToUtf8(mh::contentDir().filename());
    }
    if (title.empty())
    {
        title = "Mostly Harmless";
    }
    copyBuildField(m_buildTitle, sizeof(m_buildTitle), title);

    const ProjectBuildSettings& build = m_library.buildSettings();
    m_buildWindowsIcon = build.windowsIcon;
    copyBuildField(m_buildWindowsVersion, sizeof(m_buildWindowsVersion), build.windowsVersion);
    m_buildWebIcon = build.webIcon;
    copyBuildField(m_buildWebTitle, sizeof(m_buildWebTitle), build.webTitle);
    copyBuildField(m_buildWebVersion, sizeof(m_buildWebVersion), build.webVersion);
    m_buildPackPerScene = build.packPerScene;
}

bool Editor::normalizeBuildIcon(const std::string& raw, std::string& out, std::string& error) const
{
    const std::string trimmed = trimBuildField(raw);
    if (trimmed.empty())
    {
        out.clear();
        error.clear();
        return true;
    }
    const std::filesystem::path relative = pathFromUtf8(trimmed);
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
    std::string ext = genericUtf8Path(relative.extension());
    for (char& c : ext)
    {
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    }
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
    const std::filesystem::path full = mh::contentDir() / relative.lexically_normal();
    std::error_code ec;
    if (!std::filesystem::is_regular_file(full, ec))
    {
        error = "Icon file was not found";
        return false;
    }
    const std::filesystem::path under = std::filesystem::relative(full, mh::contentDir(), ec);
    if (ec || under.empty() || *under.begin() == "..")
    {
        error = "Icon path has to stay inside the project";
        return false;
    }
    out = genericUtf8Path(relative.lexically_normal());
    error.clear();
    return true;
}

bool Editor::saveBuildGameForm()
{
    if (m_library.path().empty())
    {
        m_buildFormStatus = "Save blocked: no project.json loaded";
        return false;
    }

    // Validate every field before touching the library. A rejected field
    // leaves project.json and the in-memory library as they were.
    const std::string stemRaw = trimBuildField(m_buildExecutable);
    std::string stem;
    if (!stemRaw.empty())
    {
        std::string stemError;
        if (!normalizeExecutableStem(stemRaw, stem, stemError))
        {
            m_buildFormStatus = stemError;
            return false;
        }
    }

    std::string title = trimBuildField(m_buildTitle);
    if (title.empty())
    {
        title = pathToUtf8(mh::contentDir().filename());
    }
    if (title.empty())
    {
        title = "Mostly Harmless";
    }
    std::string windowsVersion = trimBuildField(m_buildWindowsVersion);
    std::string webTitle = trimBuildField(m_buildWebTitle);
    std::string webVersion = trimBuildField(m_buildWebVersion);
    if (!buildFieldTextOk(title, sizeof(m_buildTitle) - 1, "Window title", m_buildFormStatus) ||
        !buildFieldTextOk(windowsVersion, sizeof(m_buildWindowsVersion) - 1, "Version", m_buildFormStatus) ||
        !buildFieldTextOk(webTitle, sizeof(m_buildWebTitle) - 1, "Page title", m_buildFormStatus) ||
        !buildFieldTextOk(webVersion, sizeof(m_buildWebVersion) - 1, "Version", m_buildFormStatus))
    {
        return false;
    }

    std::string windowsIcon;
    std::string webIcon;
    if (!normalizeBuildIcon(m_buildWindowsIcon, windowsIcon, m_buildFormStatus) ||
        !normalizeBuildIcon(m_buildWebIcon, webIcon, m_buildFormStatus))
    {
        return false;
    }

    if (stem.empty())
    {
        m_library.clearExecutable();
    }
    else
    {
        m_library.setExecutable(stem);
    }

    ProjectGraphics graphics = m_library.graphics();
    if (!graphics.present)
    {
        graphics.renderer = "vulkan";
        graphics.width = 1280;
        graphics.height = 720;
        graphics.indirectBounces = 2;
    }
    graphics.title = title;
    graphics.present = true;
    m_library.assignGraphics(std::move(graphics));

    ProjectBuildSettings build;
    build.windowsIcon = windowsIcon;
    build.windowsVersion = windowsVersion;
    build.webTitle = webTitle;
    build.webIcon = webIcon;
    build.webVersion = webVersion;
    build.packPerScene = m_buildPackPerScene;
    m_library.setBuildSettings(std::move(build));
    if (!m_library.save())
    {
        m_buildFormStatus = "Could not write project.json";
        return false;
    }

    copyBuildField(m_buildExecutable, sizeof(m_buildExecutable), stem);
    copyBuildField(m_buildTitle, sizeof(m_buildTitle), title);
    copyBuildField(m_buildWindowsVersion, sizeof(m_buildWindowsVersion), windowsVersion);
    copyBuildField(m_buildWebTitle, sizeof(m_buildWebTitle), webTitle);
    copyBuildField(m_buildWebVersion, sizeof(m_buildWebVersion), webVersion);
    m_buildWindowsIcon = windowsIcon;
    m_buildWebIcon = webIcon;
    m_generalIcon = windowsIcon;
    m_generalWebIcon = webIcon;
    // General settings always shows a stem. An empty build field clears the
    // key; the loaded general buffer stays on the fallback name.
    copyBuildField(m_generalExecutable, sizeof(m_generalExecutable), stem.empty() ? "game" : stem);
    copyBuildField(m_graphicsTitle, sizeof(m_graphicsTitle), title);
    m_buildFormStatus = "Saved.";
    setStatus("Build settings saved", 3.0);
    return true;
}

void Editor::drawBuildGameWindow()
{
    ImGui::TextUnformatted("development is the debug player, with Vulkan validation.");
    ImGui::TextUnformatted("optimized is the Release player, with no debug keys. Both compile the game.");
    ImGui::Separator();

    const bool dev = m_buildGameDraft == BuildGameConfig::Development;
    if (ImGui::RadioButton("development", dev))
    {
        m_buildGameDraft = BuildGameConfig::Development;
    }
    ImGui::SameLine();
    if (ImGui::RadioButton("optimized", m_buildGameDraft == BuildGameConfig::Optimized))
    {
        m_buildGameDraft = BuildGameConfig::Optimized;
    }

    ImGui::Separator();
    if (ImGui::BeginTabBar("##BuildPlatformTabs"))
    {
        // The desktop package is of the system the editor runs on.
#if defined(__APPLE__)
        if (ImGui::BeginTabItem("Mac"))
#elif defined(__linux__)
        if (ImGui::BeginTabItem("Linux"))
#else
        if (ImGui::BeginTabItem("Windows"))
#endif
        {
            m_buildPlatform = 0;
            ImGui::PushItemWidth(360.f);
            ImGui::InputText("Executable", m_buildExecutable, sizeof(m_buildExecutable));
#if defined(__APPLE__)
            ImGui::TextDisabled("Application name, without .app. Empty uses game.");
#elif defined(__linux__)
            ImGui::TextDisabled("File name without its extension. Empty uses game.x86_64.");
#else
            ImGui::TextDisabled("File name without .exe. Empty uses game.exe.");
#endif
            ImGui::InputText("Window title", m_buildTitle, sizeof(m_buildTitle));
            drawBuildPngField("Icon", m_buildWindowsIcon, mh::contentDir());
            ImGui::TextDisabled("A PNG in the project. Empty leaves the player icon unchanged.");
            ImGui::InputText("Version", m_buildWindowsVersion, sizeof(m_buildWindowsVersion));
            ImGui::PopItemWidth();
            ImGui::EndTabItem();
        }
        if (ImGui::BeginTabItem("Web"))
        {
            m_buildPlatform = 1;
            ImGui::PushItemWidth(360.f);
            ImGui::InputText("Page title", m_buildWebTitle, sizeof(m_buildWebTitle));
            ImGui::TextDisabled("Empty uses the window title.");
            drawBuildPngField("Icon", m_buildWebIcon, mh::contentDir());
            ImGui::TextDisabled("A PNG in the project. It becomes the page icon.");
            ImGui::InputText("Version", m_buildWebVersion, sizeof(m_buildWebVersion));
            ImGui::PopItemWidth();
            ImGui::EndTabItem();
        }
        ImGui::EndTabBar();
    }
    ImGui::Checkbox("One pack per scene (optimized)", &m_buildPackPerScene);
    if (ImGui::IsItemHovered())
    {
        ImGui::SetTooltip(
            "Off: an optimized package carries everything in content.mhpack.\n"
            "On: the files only one scene uses go into that scene's own pack. A web page then\n"
            "downloads the first scene's pack at start and each other scene's when it is loaded.\n"
            "On Windows every pack is opened at start, so it changes nothing there but the files.\n"
            "A file that a scene's code loads without the scene naming it stays in the shared pack.");
    }

    if (!m_buildFormStatus.empty())
    {
        ImGui::PushTextWrapPos(520.f);
        ImGui::TextWrapped("%s", m_buildFormStatus.c_str());
        ImGui::PopTextWrapPos();
    }

    if (ImGui::Button("Save", ImVec2(120.f, 0.f)))
    {
        saveBuildGameForm();
    }
    ImGui::SameLine();
    if (ImGui::Button("Build", ImVec2(120.f, 0.f)))
    {
        if (saveBuildGameForm())
        {
            if (m_buildPlatform == 0)
            {
                beginBuildGame(m_buildGameDraft);
                ImGui::CloseCurrentPopup();
            }
            else
            {
                beginBuildWeb(m_buildGameDraft);
                ImGui::CloseCurrentPopup();
            }
        }
    }
    ImGui::SameLine();
    if (ImGui::Button("Cancel", ImVec2(120.f, 0.f)))
    {
        ImGui::CloseCurrentPopup();
    }
}

void Editor::buildGame()
{
    if (m_buildGamePhase != BuildGamePhase::Idle)
    {
        return;
    }
    if (m_prefabEdit)
    {
        finishBuildGame("Finish prefab edit (Save or Close) before Build Game", false);
        return;
    }
    if (!mh::isProjectDirectory(mh::contentDir()))
    {
        finishBuildGame("Build Game needs an open project", false);
        return;
    }
    if (m_behaviourModule.compiling())
    {
        finishBuildGame("Behaviours are already compiling", false);
        return;
    }
    m_openBuildGameChoice = true;
}

void Editor::beginBuildWeb(BuildGameConfig config)
{
    beginBuildGame(config);
    m_buildForWeb = true;
}

void Editor::beginBuildGame(BuildGameConfig config)
{
    m_buildForWeb = false;
    m_buildGameConfig = config;
    m_buildGamePhase = BuildGamePhase::Saving;
    m_buildGameProgress = 0.04f;
    m_buildGameLabel = "Saving the project";
    m_buildGamePhaseStart = ImGui::GetTime();
}

void Editor::notePackageProgress(void* user, float fraction, const char* label)
{
    auto* state = static_cast<BuildGamePackageState*>(user);
    std::lock_guard<std::mutex> lock(state->mutex);
    state->fraction = 0.78f + 0.22f * fraction;
    if (label)
    {
        state->label = label;
    }
}

void Editor::tickBuildGame()
{
    if (m_buildGamePhase == BuildGamePhase::Idle)
    {
        return;
    }

    if (m_buildGamePhase == BuildGamePhase::Saving)
    {
        if (openSceneIsDirty())
        {
            // Same unify path as Ctrl+S / File->Save (standalone UI + scene).
            saveActiveDocuments();
            if (openSceneIsDirty())
            {
                const bool needUi = m_uiDocumentDiskDirty;
                const bool uiFlag = m_uiDocumentDiskDirty;
                m_uiDocumentDiskDirty = false;
                const bool needScene = openSceneIsDirty();
                m_uiDocumentDiskDirty = uiFlag;
                if (needUi && needScene)
                {
                    finishBuildGame("Build Game needs the UI and scene saved", false);
                }
                else if (needUi)
                {
                    finishBuildGame("Build Game needs the UI saved", false);
                }
                else
                {
                    finishBuildGame("Build Game needs the scene saved", false);
                }
                return;
            }
        }
        if (!m_library.save())
        {
            finishBuildGame("Could not write project.json", false);
            return;
        }

        const std::filesystem::path editorDir = BehaviourModule::editorExecutableDirectory();
        if (editorDir.empty())
        {
            finishBuildGame("Could not find this Editor.exe", false);
            return;
        }
        std::string error;
        if (!ensureBehaviourProjectFiles(mh::contentDir(), error))
        {
            finishBuildGame(error.empty() ? "Could not prepare behaviours" : error, false);
            return;
        }
        const bool optimized = m_buildGameConfig == BuildGameConfig::Optimized;
        if (m_buildForWeb)
        {
            const std::filesystem::path project = mh::contentDir();
            m_buildGamePackage = std::make_unique<BuildGamePackageState>();
            BuildGamePackageState* state = m_buildGamePackage.get();
            state->fraction = 0.12f;
            state->label = "Configuring the web player";
            state->thread = std::thread([state, project, editorDir, optimized]() {
                std::string webError;
                std::filesystem::path indexHtml;
                bool ok = false;
                try
                {
                    ok = packageWebGame(
                        project,
                        editorDir,
                        indexHtml,
                        webError,
                        &Editor::notePackageProgress,
                        state,
                        !optimized);
                }
                catch (const std::exception& ex)
                {
                    ok = false;
                    webError = ex.what();
                }
                std::lock_guard<std::mutex> lock(state->mutex);
                state->ok = ok;
                state->error = std::move(webError);
                state->gameExe = std::move(indexHtml);
                state->done = true;
                if (ok)
                {
                    state->fraction = 1.f;
                    state->label = "Web player built";
                }
            });
            m_buildGamePhase = BuildGamePhase::Packaging;
            m_buildGameProgress = 0.12f;
            m_buildGameLabel = "Configuring the web player";
            return;
        }
        if (!m_behaviourModule.startCompile(
                engineRepoRoot(),
                mh::contentDir(),
                error,
                optimized ? "release" : "debug",
                "GameBehaviours"))
        {
            finishBuildGame(error.empty() ? "Could not compile behaviours" : error, false);
            return;
        }
        m_buildGamePhase = BuildGamePhase::Compiling;
        m_buildGameProgress = 0.12f;
        m_buildGameLabel = "Compiling behaviours";
        m_buildGamePhaseStart = ImGui::GetTime();
        return;
    }

    if (m_buildGamePhase == BuildGamePhase::Compiling || m_buildGamePhase == BuildGamePhase::CompilingGame)
    {
        const bool gameTarget = m_buildGamePhase == BuildGamePhase::CompilingGame;
        const float elapsed = static_cast<float>(ImGui::GetTime() - m_buildGamePhaseStart);
        const float ease = elapsed / (elapsed + 8.f);
        if (gameTarget)
        {
            m_buildGameProgress = 0.42f + 0.32f * ease;
            m_buildGameLabel = m_buildGameConfig == BuildGameConfig::Optimized
                                   ? "Compiling the optimized game"
                                   : "Compiling the development game";
        }
        else
        {
            m_buildGameProgress = 0.12f + 0.28f * ease;
            m_buildGameLabel = "Compiling behaviours";
        }
        std::string detail;
        const BehaviourModule::CompileEvent event = m_behaviourModule.poll(detail);
        if (event == BehaviourModule::CompileEvent::Running)
        {
            return;
        }
        if (event == BehaviourModule::CompileEvent::Idle)
        {
            finishBuildGame(gameTarget ? "Game compile did not start" : "Behaviour compile did not start", false);
            return;
        }
        if (event == BehaviourModule::CompileEvent::Failed)
        {
            finishBuildGame(
                detail.empty() ? (gameTarget ? "Game compile failed" : "Behaviour compile failed") : detail, false);
            return;
        }
        // The engine's own Game target is rebuilt only where the engine's sources are. A
        // distribution has the player already built, so it goes straight to packaging.
        std::error_code sourcesEc;
        const bool engineSources =
            std::filesystem::is_regular_file(engineRepoRoot() / "Engine" / "src" / "Scene.cpp", sourcesEc);
        if (!gameTarget && engineSources)
        {
            const bool optimized = m_buildGameConfig == BuildGameConfig::Optimized;
            std::string error;
            if (!m_behaviourModule.startCompile(
                    engineRepoRoot(),
                    mh::contentDir(),
                    error,
                    optimized ? "release" : "debug",
                    "Game"))
            {
                finishBuildGame(
                    error.empty()
                        ? (optimized ? "Could not compile the optimized game" : "Could not compile the game")
                        : error,
                    false);
                return;
            }
            m_buildGamePhase = BuildGamePhase::CompilingGame;
            m_buildGameProgress = 0.42f;
            m_buildGameLabel = optimized ? "Compiling the optimized game" : "Compiling the development game";
            m_buildGamePhaseStart = ImGui::GetTime();
            return;
        }

        const std::filesystem::path editorDir = BehaviourModule::editorExecutableDirectory();
        const std::filesystem::path project = mh::contentDir();
        const bool optimized = m_buildGameConfig == BuildGameConfig::Optimized;
        m_buildGamePackage = std::make_unique<BuildGamePackageState>();
        BuildGamePackageState* state = m_buildGamePackage.get();
        state->fraction = 0.78f;
        state->label = "Packaging the game";
        state->thread = std::thread([state, project, editorDir, optimized]() {
            std::string error;
            std::filesystem::path gameExe;
            bool ok = false;
            try
            {
                ok = packageGame(
                    project,
                    editorDir,
                    gameExe,
                    error,
                    &Editor::notePackageProgress,
                    state,
                    optimized ? "Release" : "Debug");
            }
            catch (const std::exception& ex)
            {
                ok = false;
                error = ex.what();
            }
            std::lock_guard<std::mutex> lock(state->mutex);
            state->ok = ok;
            state->error = std::move(error);
            state->gameExe = std::move(gameExe);
            state->done = true;
            if (ok)
            {
                state->fraction = 1.f;
                state->label = "Game built";
            }
        });
        m_buildGamePhase = BuildGamePhase::Packaging;
        m_buildGameProgress = 0.78f;
        m_buildGameLabel = "Packaging the game";
        return;
    }

    if (!m_buildGamePackage)
    {
        finishBuildGame("Could not package the game", false);
        return;
    }

    bool done = false;
    bool ok = false;
    float fraction = m_buildGameProgress;
    std::string label;
    std::string error;
    std::filesystem::path gameExe;
    {
        std::lock_guard<std::mutex> lock(m_buildGamePackage->mutex);
        done = m_buildGamePackage->done;
        fraction = m_buildGamePackage->fraction;
        label = m_buildGamePackage->label;
        if (done)
        {
            ok = m_buildGamePackage->ok;
            error = m_buildGamePackage->error;
            gameExe = m_buildGamePackage->gameExe;
        }
    }
    if (!label.empty())
    {
        m_buildGameLabel = label;
    }
    m_buildGameProgress = fraction;
    if (!done)
    {
        return;
    }
    if (m_buildGamePackage->thread.joinable())
    {
        m_buildGamePackage->thread.join();
    }
    m_buildGamePackage.reset();
    if (!ok)
    {
        finishBuildGame(error.empty() ? "Could not package the game" : error, false);
        return;
    }
    mh::logInfo("Build Game: %s", pathToUtf8(gameExe).c_str());
    finishBuildGame(pathToUtf8(gameExe), true, gameExe.parent_path());
}

bool Editor::saveScene()
{
    if (m_prefabEdit)
    {
        savePrefabEdit();
        return !openSceneIsDirty();
    }
    if (scene().sourcePath().empty())
    {
        if (!m_scenePath.empty())
        {
            scene().setSourcePath(m_scenePath);
        }
        else
        {
            saveSceneAsDialog();
            return m_sceneDiskSynced && !scene().sourcePath().empty();
        }
    }
    // Only persist scene-bound UI here. Standalone Open UI / New UI use saveUiDocument
    // via saveActiveDocuments so we never overwrite scene HUD with a different document.
    if (isSceneBoundUiDocument())
    {
        (void)saveSceneUiFile();
    }
    if (scene().save())
    {
        m_scenePath = scene().sourcePath();
        m_sceneDiskSynced = true;
        m_saveStatus = "Saved " + scene().sourcePath().filename().string();
        m_saveStatusUntil = ImGui::GetTime() + 3.0;
        captureSceneBaseline();
        // Live preview: the running game reads what was just written. Not while a prefab is
        // open for editing: what is saved then is the prefab, not a scene the game can load.
        if (remoteDebugLivePreview() && !m_prefabEdit)
        {
            std::error_code ec;
            const std::filesystem::path inProject = std::filesystem::relative(scene().sourcePath(), mh::contentDir(), ec);
            if (!ec && !inProject.empty() && *inProject.begin() != ".." && remoteDebugReloadScene(inProject.generic_string()))
            {
                m_saveStatus += ", reloaded in the game";
            }
        }
        return true;
    }

    m_saveStatus = "Save failed";
    m_saveStatusUntil = ImGui::GetTime() + 4.0;
    return false;
}

void Editor::clearHierarchyInteractionAfterSceneReplace()
{
    m_pendingOp = HierarchyOp::None;
    m_pendingOpNode = nullptr;
    m_pendingReparentTarget = nullptr;
    ImGui::ClearDragDrop();
}

bool Editor::createNewWorld3dScene(const std::string& name, bool world2d)
{
    if (m_prefabEdit)
    {
        setStatus("Finish prefab edit (Save or Close) before New Scene", 3.0);
        return false;
    }
    // Single path segment only — absolute paths and ".." must not escape Content.
    const std::filesystem::path namePath = pathFromUtf8(name);
    if (name.empty() || namePath.is_absolute() || namePath != namePath.filename() || name == "."
        || name == "..")
    {
        setStatus("Scene name must be a single path segment", 3.0);
        return false;
    }
    const std::string safeName = name;

    nlohmann::json json = world2d ? mh::emptyWorld2dSceneJson(safeName) : mh::emptyWorldSceneJson(safeName);
    // A new scene starts in the style of the scene that was open, and with its Disney
    // bounces when it named its own; Scene Settings changes them.
    json["visualStyle"] = mh::visualStyleJsonId(scene().visualStyle());
    if (scene().indirectBounces() >= 0)
    {
        if (!json.contains("globalLighting") || !json["globalLighting"].is_object())
        {
            json["globalLighting"] = nlohmann::json::object();
        }
        json["globalLighting"]["disney"] = {{"indirectBounces", scene().indirectBounces()}};
    }

    const std::filesystem::path contentRoot = m_scenePath.parent_path();
    const std::filesystem::path fileName = pathFromUtf8(safeName + ".json");
    const std::filesystem::path unsaved = contentRoot.empty() ? fileName : contentRoot / fileName;
    if (!contentRoot.empty())
    {
        std::error_code ec;
        std::filesystem::path contentCanon = std::filesystem::weakly_canonical(contentRoot, ec);
        if (ec)
        {
            contentCanon = contentRoot.lexically_normal();
        }
        std::filesystem::path resolved = std::filesystem::weakly_canonical(unsaved, ec);
        if (ec)
        {
            resolved = unsaved.lexically_normal();
        }
        const std::filesystem::path rel = resolved.lexically_relative(contentCanon);
        bool underContent = !rel.empty() && !rel.is_absolute();
        if (underContent)
        {
            for (const auto& part : rel)
            {
                if (part == "..")
                {
                    underContent = false;
                    break;
                }
            }
        }
        if (!underContent)
        {
            setStatus("Scene path would leave the project folder", 3.0);
            return false;
        }
    }
    if (!scene().load(json, unsaved, renderer(), window().aspect()))
    {
        mh::logError("Editor: New Scene %s load failed", world2d ? "world2d" : "world3d");
        return false;
    }
    scene().setPhysicsEnabled(false);
    scene().setPhysicsStepping(false);
    scene().setName(safeName);
    m_scenePath = unsaved;
    m_sceneDiskSynced = false;
    m_selected = nullptr;
    m_nameEditNode = nullptr;
    clearHierarchyInteractionAfterSceneReplace();
    initEditorCamera();
    adoptSceneUi();
    captureSceneBaseline();
    return true;
}

bool Editor::loadWorld3dScene(const std::filesystem::path& path)
{
    if (m_prefabEdit)
    {
        setStatus("Finish prefab edit (Save or Close) before opening a scene", 3.0);
        return false;
    }
    presentLoadingMessage(path);
    if (!scene().load(path, renderer(), window().aspect()))
    {
        return false;
    }
    // physicsEnabled stays as authored. Stepping stays off for the whole editor session.
    scene().setPhysicsStepping(false);
    m_scenePath = scene().sourcePath().empty() ? path : scene().sourcePath();
    m_sceneDiskSynced = true;
    m_selected = nullptr;
    m_nameEditNode = nullptr;
    clearHierarchyInteractionAfterSceneReplace();
    initEditorCamera();
    adoptSceneUi();
    // The scene keeps the visual style its file names.
    captureSceneBaseline();
    return true;
}

void Editor::adoptSceneUi()
{
    // Tear down before loadDocument clears runtime state, so GPU texture refs are forgotten safely.
    teardownUiPreview();

    std::string error;
    if (!scene().uiFile().empty())
    {
        if (!mh::ui::loadDocument(scene().uiFile(), m_uiDocument, error))
        {
            mh::logError("Scene UI load: %s", error.c_str());
            setStatus(error.empty() ? "Scene UI failed to load" : error, 6.0);
            m_uiDocumentOpen = false;
            m_uiDocumentDiskDirty = false;
            return;
        }
        m_uiDocumentOpen = true;
        m_uiDocumentPath = scene().uiFile();
        m_uiDocumentDiskDirty = false;
        markUiPreviewDirty();
        return;
    }

    const std::string fallback = "ui/scene_hud.json";
    if (mh::ui::loadDocument(fallback, m_uiDocument, error))
    {
        scene().setUiFile(fallback);
        m_uiDocumentOpen = true;
        m_uiDocumentPath = fallback;
        m_uiDocumentDiskDirty = false;
        markUiPreviewDirty();
        return;
    }
    if (error.find("Could not open") == std::string::npos)
    {
        mh::logError("Scene UI load: %s", error.c_str());
        setStatus(error, 6.0);
        m_uiDocumentOpen = false;
        return;
    }
    scene().setUiFile(fallback);
    m_uiDocument.name = "scene";
    m_uiDocument.widgets.clear();
    m_uiDocument.atlases.clear();
    m_uiDocument.clearRuntime();
    m_uiDocumentOpen = true;
    m_uiDocumentPath = fallback;
    m_uiDocumentDiskDirty = false;
    markUiPreviewDirty();
}

bool Editor::saveSceneUiFile()
{
    if (!m_uiDocumentOpen)
    {
        return true;
    }
    if (scene().uiFile().empty())
    {
        scene().setUiFile("ui/scene_hud.json");
    }
    std::string error;
    if (!mh::ui::saveDocument(scene().uiFile(), m_uiDocument, error))
    {
        mh::logError("Scene UI save: %s", error.c_str());
        // Keep dirty so unified Save / Build Game do not claim UI success.
        m_uiDocumentDiskDirty = true;
        return false;
    }
    // Keep openSceneIsDirty / enterPrefabEdit prompt in sync after File Save.
    m_uiDocumentDiskDirty = false;
    m_uiDocumentPath = scene().uiFile();
    return true;
}

bool Editor::projectSwitchBlocked()
{
    if (m_prefabEdit)
    {
        setStatus("Finish prefab edit (Save or Close) before changing projects", 3.0);
        return true;
    }
    if (!m_sceneDiskSynced || m_uiDocumentDiskDirty)
    {
        setStatus("Save the open scene before changing projects", 4.0);
        return true;
    }
    if (m_buildGamePhase != BuildGamePhase::Idle)
    {
        setStatus("Wait for Build Game to finish before changing projects", 4.0);
        return true;
    }
    if (m_behaviourModule.compiling())
    {
        setStatus("Wait for the behaviour compile to finish before changing projects", 4.0);
        return true;
    }
    return false;
}

void Editor::applyProjectWindowTitle()
{
    if (!window().native())
    {
        return;
    }
    const std::string title = "Mostly Harmless - " + pathToUtf8(mh::contentDir().filename());
    SDL_SetWindowTitle(window().native(), title.c_str());
}

bool Editor::switchToProject(const std::filesystem::path& rootIn)
{
    std::error_code ec;
    std::filesystem::path root = std::filesystem::weakly_canonical(rootIn, ec);
    if (ec)
    {
        root = rootIn.lexically_normal();
    }
    std::filesystem::path current = std::filesystem::weakly_canonical(mh::contentDir(), ec);
    if (ec)
    {
        current = mh::contentDir().lexically_normal();
    }
    if (root == current)
    {
        setStatus("Project already open", 2.0);
        return true;
    }
    if (projectSwitchBlocked())
    {
        return false;
    }
    if (!mh::isProjectDirectory(root))
    {
        setStatus("That folder has no project.json", 4.0);
        return false;
    }
    const auto scenePath = root / "scene.json";
    if (!std::filesystem::is_regular_file(scenePath, ec))
    {
        setStatus("Project has no scene.json", 4.0);
        return false;
    }

    // This process keeps the behaviour DLL it already loaded. Reopen so the
    // panel lists the project on disk. No port: the new project's .mcp.json gives it.
    std::string relaunchError;
    if (!relaunchEditor(root, 0, relaunchError))
    {
        setStatus(relaunchError.empty() ? "Could not reopen the editor" : relaunchError, 6.0);
        return false;
    }
    rememberProject(root);
    SDL_Event quit{};
    quit.type = SDL_QUIT;
    SDL_PushEvent(&quit);
    mh::logInfo("Reopening project: %s", pathToUtf8(root).c_str());
    setStatus("Reopening " + pathToUtf8(root.filename()), 4.0);
    return true;
}

bool Editor::createProjectFromDialog()
{
    if (projectSwitchBlocked())
    {
        return false;
    }
    const std::filesystem::path parent = pathFromUtf8(m_newProjectParent);
    const std::string name = m_newProjectName[0] ? std::string(m_newProjectName) : std::string("NewProject");
    const std::filesystem::path candidate = parent / pathFromUtf8(name);
    if (pathIsInsideDirectory(candidate, mh::contentDir()))
    {
        setStatus("Choose a location outside the open project", 4.0);
        return false;
    }
    std::string error;
    std::filesystem::path root;
    if (!createProjectFolder(parent, name, root, error, engineRepoRoot() / "Content" / "input.json"))
    {
        setStatus(error.empty() ? "Could not create the project" : error, 5.0);
        return false;
    }
    return switchToProject(root);
}

void Editor::openSceneDialog()
{
    if (m_prefabEdit)
    {
        setStatus("Finish prefab edit (Save or Close) before Open Scene", 3.0);
        return;
    }
    std::filesystem::path path;
    // On the open project's folder, where its scenes are.
    if (!openSceneJsonFileDialog(path, mh::contentDir()))
    {
        setStatus("Open Scene cancelled", 2.0);
        return;
    }

    mh::SceneKind kind = mh::SceneKind::World3d;
    std::string error;
    if (!mh::peekSceneKind(path, kind, error))
    {
        setStatus("Open Scene failed: " + error, 5.0);
        return;
    }

    if (kind == mh::SceneKind::Ui)
    {
        try
        {
            std::ifstream file(path);
            nlohmann::json json;
            file >> json;
            std::filesystem::path doc = json.value("document", "");
            if (!doc.empty() && !doc.is_absolute())
            {
                doc = path.parent_path() / doc;
            }
            const std::filesystem::path toOpen = doc.empty() ? path : doc;
            mh::ui::Document loaded;
            std::string loadError;
            if (!mh::ui::loadDocument(toOpen.string(), loaded, loadError))
            {
                setStatus(loadError.empty() ? "Open UI scene failed" : loadError, 5.0);
                return;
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
            m_uiDocumentPath = toOpen;
            clearUiSelection();
            markUiPreviewDirty();
            setStatus("Opened UI scene " + path.filename().string(), 3.0);
            return;
        }
        catch (const std::exception& ex)
        {
            setStatus(std::string("Open UI scene failed: ") + ex.what(), 5.0);
            return;
        }
    }

    if (!loadWorld3dScene(path))
    {
        setStatus("Open Scene failed: " + path.filename().string(), 5.0);
        return;
    }
    setStatus("Opened " + path.filename().string(), 3.0);
}

void Editor::saveSceneAsDialog()
{
    if (m_prefabEdit)
    {
        setStatus("Save As is unavailable while editing a prefab - use Save or Close", 3.0);
        return;
    }
    std::filesystem::path path;
    const auto hint = scene().sourcePath().empty() ? m_scenePath : scene().sourcePath();
    if (!saveSceneJsonFileDialog(path, hint))
    {
        setStatus("Save As cancelled", 2.0);
        return;
    }
    if (isSceneBoundUiDocument())
    {
        saveSceneUiFile();
    }
    if (!scene().save(path))
    {
        setStatus("Save As failed", 4.0);
        return;
    }
    scene().setSourcePath(path);
    m_scenePath = path;
    m_sceneDiskSynced = true;
    m_saveStatus = "Saved " + path.filename().string();
    m_saveStatusUntil = ImGui::GetTime() + 3.0;
    captureSceneBaseline();
    setStatus(m_saveStatus, 3.0);
}

void Editor::onDraw()
{
    if (m_uiDocumentOpen && m_uiPreviewReady)
    {
        // Divert UI draws into the dedicated preview texture (not the Viewport composite).
        const int pw = m_uiPreviewFbW > 0 ? m_uiPreviewFbW : 1;
        const int ph = m_uiPreviewFbH > 0 ? m_uiPreviewFbH : 1;
        renderer().setUiPassToTexture(true);
        renderer().resizeUiPassTexture(pw, ph);
        m_uiPreviewCanvas.setScreen(pw, ph);
        m_uiPreviewCanvas.update(ImGui::GetIO().DeltaTime);
        m_uiPreviewCanvas.submit(renderer());
    }
    else
    {
        renderer().setUiPassToTexture(false);
    }
}

void Editor::onOverlay()
{
    if (!m_imgui)
    {
        return;
    }
    if (m_animPreview)
    {
        renderAnimatorPreview();
    }
    else
    {
        renderLibraryMeshPreview();
    }
    ImGui::Render();
    ImGui_ImplOpenGL3_RenderDrawData(ImGui::GetDrawData());
}

void Editor::onEvent(const void* nativeEvent)
{
    if (m_imgui && nativeEvent)
    {
        const SDL_Event* event = static_cast<const SDL_Event*>(nativeEvent);
        ImGui_ImplSDL2_ProcessEvent(event);
        if (event->type == SDL_DROPFILE && event->drop.file)
        {
            // A file let go of over the window: kept for the panel it was let go of over
            // (the agent's). Where: the pointer as the system has it now, since the
            // window is told nothing of it while something is dragged over it.
            m_droppedFiles.push_back(pathFromUtf8(event->drop.file));
            int pointerX = 0;
            int pointerY = 0;
            int windowX = 0;
            int windowY = 0;
            SDL_GetGlobalMouseState(&pointerX, &pointerY);
            SDL_GetWindowPosition(window().native(), &windowX, &windowY);
            m_dropX = static_cast<float>(pointerX - windowX);
            m_dropY = static_cast<float>(pointerY - windowY);
            // The name is the event's to give away, and whoever takes the event frees it.
            SDL_free(event->drop.file);
        }
    }
}

void Editor::onShutDown()
{
    m_agentPanel.shutdown();
    shutdownRemoteDebug();
    waitTextureCompression();
    if (m_buildGamePackage && m_buildGamePackage->thread.joinable())
    {
        m_buildGamePackage->thread.join();
    }
    destroyHelperIconTextures();
    stopMcpListen();
    m_behaviours.clear();
    mh::BehaviourRegistry::instance().clear();
    m_behaviourModule.shutdown();
    teardownUiPreview();
    renderer().setUiPassToTexture(false);
    if (m_imgui)
    {
        ImGui_ImplOpenGL3_Shutdown();
        ImGui_ImplSDL2_Shutdown();
        ImGui::DestroyContext();
        m_imgui = false;
    }
    m_selected = nullptr;
    m_nameEditNode = nullptr;
    renderer().setCompositeToTexture(false);
    scene().destroyGpu(renderer());
}

void Editor::setMcpPort(unsigned short port)
{
    if (port < 1)
    {
        return;
    }
    m_mcpPort = port;
    m_mcpPortField = static_cast<int>(port);
}

void Editor::startMcpListen()
{
    if (m_mcp.listening())
    {
        return;
    }
    std::string error;
    if (!m_mcp.start(m_mcpPort, error))
    {
        mh::logError("MCP start failed: %s", error.c_str());
        setStatus(std::string("MCP start failed: ") + error, 4.0);
        m_mcpEnabled = false;
        m_mcpStartError = error;
        return;
    }
    m_mcpStartError.clear();
    setStatus("MCP listening on 127.0.0.1:" + std::to_string(m_mcpPort), 3.0);
    // An agent started in the project folder finds this editor through the project's
    // .mcp.json, which carries the port just opened.
    std::string agentError;
    if (!ensureAgentFiles(mh::contentDir(), engineRepoRoot(), m_mcpPort, agentError) && !agentError.empty())
    {
        mh::logError("Agent files: %s", agentError.c_str());
    }
}

void Editor::stopMcpListen()
{
    // Stopped by hand, or about to be started again: what kept it from listening is told
    // anew if it still does.
    m_mcpStartError.clear();
    if (!m_mcp.listening())
    {
        return;
    }
    m_mcp.stop();
}

void Editor::flushMcp()
{
    if (!m_mcp.listening())
    {
        return;
    }
    m_mcp.flush([this](const nlohmann::json& request) { return handleMcpRequest(request); });
}

