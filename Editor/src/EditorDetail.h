#pragma once

// Helpers shared by the Editor translation units.

#include "Editor.h"

#include "MostlyHarmless/AnimationClip.h"
#include "MostlyHarmless/Animator.h"
#include "MostlyHarmless/Asset.h"
#include "MostlyHarmless/Audio.h"
#include "MostlyHarmless/Camera.h"
#include "MostlyHarmless/CharacterController.h"
#include "MostlyHarmless/Collider.h"
#include "MostlyHarmless/GameObject.h"
#include "MostlyHarmless/Image.h"
#include "MostlyHarmless/Light.h"
#include "MostlyHarmless/LineRenderer.h"
#include "MostlyHarmless/Material.h"
#include "MostlyHarmless/Matrix4.h"
#include "MostlyHarmless/Mesh.h"
#include "MostlyHarmless/Node.h"
#include "MostlyHarmless/ParticleEmitter.h"
#include "MostlyHarmless/Quaternion.h"
#include "MostlyHarmless/Scene.h"
#include "MostlyHarmless/Sound.h"
#include "MostlyHarmless/Sprite.h"
#include "MostlyHarmless/Terrain.h"
#include "MostlyHarmless/Tilemap.h"
#include "MostlyHarmless/UiDocument.h"

#include <imgui.h>

#include <cstdint>
#include <filesystem>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

namespace editor_detail
{

inline mh::vector3 transformPoint(const mh::Matrix4& m, const mh::vector3& p)
{
    return {
        m.m[0] * p.x + m.m[4] * p.y + m.m[8] * p.z + m.m[12],
        m.m[1] * p.x + m.m[5] * p.y + m.m[9] * p.z + m.m[13],
        m.m[2] * p.x + m.m[6] * p.y + m.m[10] * p.z + m.m[14]};
}

enum class ColliderHandleKind
{
    None,
    Offset,
    BoxFace,
    Radius,
    CapsuleEnd
};

struct ColliderHandleView
{
    mh::Collider* collider = nullptr;
    ColliderHandleKind kind = ColliderHandleKind::Offset;
    int axis = 0;
    float sign = 1.f;
    float stretch = 1.f;
    mh::vector3 axisOrigin{};
    mh::vector3 axisDir{1.f, 0.f, 0.f};
    mh::vector3 point{};
    mh::quaternion localRot{};
    ImU32 color = 0;
    bool arrow = false;
};

struct ColliderHandleDrag
{
    ColliderHandleKind kind = ColliderHandleKind::None;
    mh::Collider* collider = nullptr;
    int axis = 0;
    float sign = 1.f;
    float stretch = 1.f;
    float grab = 0.f;
    mh::vector3 axisOrigin{};
    mh::vector3 axisDir{1.f, 0.f, 0.f};
    mh::vector3 center{};
    mh::vector3 halfExtents{0.5f, 0.5f, 0.5f};
    float radius = 0.5f;
    float height = 1.8f;
    mh::quaternion localRot{};
};

extern ColliderHandleDrag g_colliderDrag;
extern bool g_colliderHandleHot;
extern int g_colliderHandleHotIndex;
extern std::vector<ColliderHandleView> g_colliderHandleViews;
extern unsigned int g_helperIconTex[4];
extern std::vector<std::unique_ptr<mh::Asset>> g_libraryPreviewAssets;

std::string foldAscii(std::string text);

float helperIconRadiusPx();

bool projectWorldToViewport(
    const mh::Matrix4& viewProj,
    const mh::vector3& world,
    const ImVec2& origin,
    const ImVec2& size,
    ImVec2& outScreen,
    float* outClipW = nullptr);

bool projectWorldSegmentToViewport(
    const mh::Matrix4& viewProj,
    mh::vector3 a,
    mh::vector3 b,
    const ImVec2& origin,
    const ImVec2& size,
    ImVec2& out0,
    ImVec2& out1);

enum class HelperIconKind
{
    None,
    Light,
    Sound,
    Particle,
    Camera,
    Fog
};

HelperIconKind helperIconKindForNode(const mh::Node& node);

const char* helperIconLetter(HelperIconKind kind);

ImU32 helperIconFill(HelperIconKind kind, bool selected);

ImU32 helperIconRing(bool selected);

ImU32 helperIconTint(HelperIconKind kind, bool selected);

void ensureHelperIconTextures();

void clearLibraryMeshPreviewCache();

void ensureLibraryPreviewMeshes(const LibraryAsset& asset, const std::filesystem::path& projectDir);

int helperIconTextureIndex(HelperIconKind kind);

void collectHelperIconNodes(mh::Node& node, std::vector<mh::Node*>& out);

void drawInsetSeparator();

struct ElementTitleBar
{
    bool open = true;
    bool remove = false;
};

ElementTitleBar drawElementTitleBar(const char* title, bool allowRemove = true);

mh::Animator* animatorOnNode(const mh::Node* node);

void collectPreviewMeshes(const mh::Animator& animator, std::vector<const mh::Mesh*>& out);

mh::Animator* findDirectChildAnimator(mh::Node* node);

float cameraAspect(const mh::Camera& camera);

bool colliderFacing(
    const mh::Collider& collider, mh::vector3& origin, mh::vector3& forward, float* zScaleOut = nullptr);

void appendWorldArrow(
    std::vector<std::pair<mh::vector3, mh::vector3>>& segs,
    const mh::vector3& origin,
    const mh::vector3& forward,
    float length);

void drawWorldSegments(
    const mh::Matrix4& viewProj,
    const ImVec2& origin,
    const ImVec2& size,
    const std::vector<std::pair<mh::vector3, mh::vector3>>& segs,
    ImU32 color,
    float thickness);

void appendWorldCircle(
    std::vector<std::pair<mh::vector3, mh::vector3>>& segs,
    const mh::vector3& center,
    const mh::vector3& axisU,
    const mh::vector3& axisV,
    float radius,
    int segments);

std::string lowerExtensionUtf8(const std::filesystem::path& path);

bool isImageFile(const std::filesystem::path& path);

bool isAudioFile(const std::filesystem::path& path);

bool isWavFile(const std::filesystem::path& path);

bool isLibraryBrowserType(const std::string& type);

std::string asciiLower(std::string text);

bool fieldNameEndsWith(const char* name, const char* suffix);

bool drawProjectImageField(const char* label, std::string& value, const std::filesystem::path& contentDir);

mh::ColorSpace colorSpaceForTextureSlot(const char* slot);

std::filesystem::path uniqueCookedPng(
    const std::filesystem::path& contentDir,
    const std::string& stem,
    const ProjectLibrary& library);

std::filesystem::path uniqueProjectAudio(
    const std::filesystem::path& projectDir,
    const std::string& stem,
    const std::string& extension,
    const ProjectLibrary& library);

bool assignImportedMap(
    LibraryAsset& material,
    const char* slot,
    const std::string& file,
    const std::string& source,
    mh::ColorSpace space);

std::string forwardSlashes(std::string text);

void rebindTerrainLayers(mh::Scene& scene, mh::Node& node, const std::string& key);

mh::vector3 unproject(const mh::Matrix4& invViewProj, float ndcX, float ndcY, float ndcZ);

void copyToEditBuffer(char* buf, std::size_t size, const std::string& value);

} // namespace editor_detail

using namespace editor_detail;
