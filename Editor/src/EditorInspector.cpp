#include "Editor.h"
#include "EditorDetail.h"

#include "BehaviourModule.h"
#include "BlendImport.h"
#include "GameBuild.h"
#include "ImageCook.h"
#include "NativeDialog.h"
#include "PrimitiveMesh.h"
#include "ProjectFolder.h"
#include "UiAtlasPack.h"

#include "MostlyHarmless/AnimationClip.h"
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
#include "MostlyHarmless/PuppetAsset.h"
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
#include "MostlyHarmless/Material.h"
#include "MostlyHarmless/Mesh.h"
#include "MostlyHarmless/Log.h"
#include "MostlyHarmless/Paths.h"
#include "MostlyHarmless/InputMap.h"
#include "MostlyHarmless/Matrix4.h"
#include "MostlyHarmless/Quaternion.h"
#include "MostlyHarmless/Node.h"
#include "MostlyHarmless/NodeObject.h"
#include "MostlyHarmless/ParticleEmitter.h"
#include "MostlyHarmless/Audio.h"
#include "MostlyHarmless/Sound.h"
#include "MostlyHarmless/Video.h"
#include "MostlyHarmless/VideoPlayer.h"
#include "MostlyHarmless/CameraScreen.h"
#include "MostlyHarmless/Sprite.h"
#include "MostlyHarmless/Terrain.h"
#include "MostlyHarmless/Tilemap.h"
#include "MostlyHarmless/RenderSystem.h"
#include "MostlyHarmless/BehaviourRegistry.h"
#include "MostlyHarmless/Scene.h"
#include "MostlyHarmless/SceneManager.h"
#include "MostlyHarmless/VisualStyle.h"
#include "MostlyHarmless/UiDocument.h"
#include "MostlyHarmless/Texture.h"
#include "MostlyHarmless/Window.h"

#include <SDL.h>

#include <cmath>

// Five OpenGL 1.1 calls from opengl32. GL/gl.h requires windows.h (WINGDIAPI),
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

#include <imgui.h>
#include <imgui_impl_opengl3.h>
#include <imgui_impl_sdl2.h>
#include <imgui_internal.h>
#include <ImGuizmo.h>

#include <nlohmann/json.hpp>

#include <algorithm>
#include <exception>
#include <memory>
#include <optional>
#include <cctype>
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

void Editor::drawLightInspector(mh::Light& light)
{
    int type = static_cast<int>(light.type());
    const char* types[] = {"Point", "Directional", "Spot"};
    if (ImGui::Combo("Type", &type, types, 3))
    {
        light.setType(static_cast<mh::LightType>(type));
    }

    mh::vector3 color = light.color();
    float rgb[3] = {color.x, color.y, color.z};
    if (ImGui::ColorEdit3("Color", rgb))
    {
        light.setColor({rgb[0], rgb[1], rgb[2]});
    }

    float intensity = light.intensity();
    if (ImGui::DragFloat("Intensity", &intensity, 0.05f, 0.f, 100.f))
    {
        light.setIntensity(intensity);
    }

    bool castShadows = light.castShadows();
    if (ImGui::Checkbox("Cast Shadows", &castShadows))
    {
        light.setCastShadows(castShadows);
    }
    if (light.castShadows())
    {
        int shadowType = light.shadowType() == mh::ShadowType::Hard ? 0 : 1;
        const char* shadowTypes[] = {"Hard", "Soft"};
        if (ImGui::Combo("Shadow Type", &shadowType, shadowTypes, 2))
        {
            light.setShadowType(shadowType == 0 ? mh::ShadowType::Hard : mh::ShadowType::Soft);
        }
        float strength = light.shadowStrength();
        if (ImGui::SliderFloat("Shadow Strength", &strength, 0.f, 1.f))
        {
            light.setShadowStrength(strength);
        }
        if (light.shadowType() == mh::ShadowType::Soft)
        {
            int quality = static_cast<int>(light.shadowQuality());
            const char* qualities[] = {"Low", "Medium", "High"};
            if (ImGui::Combo("Shadow Quality", &quality, qualities, 3))
            {
                if (quality < 0)
                {
                    quality = 0;
                }
                if (quality > 2)
                {
                    quality = 2;
                }
                light.setShadowQuality(static_cast<mh::ShadowQuality>(quality));
            }
            // The sun's size in the sky: how fast its contact-hardening penumbra widens.
            if (light.type() == mh::LightType::Directional)
            {
                float diameter = light.angularDiameter();
                if (ImGui::SliderFloat(
                        "Angular Diameter", &diameter, 0.f, mh::kMaxLightAngularDiameter, "%.2f deg"))
                {
                    light.setAngularDiameter(diameter);
                }
                if (ImGui::IsItemHovered())
                {
                    ImGui::SetTooltip(
                        "How wide the light looks in the sky. Its penumbra widens with the\n"
                        "distance from the occluder (Shadow Quality High). The real sun is 0.53.");
                }
            }
        }
    }

    if (light.type() != mh::LightType::Directional)
    {
        float range = light.range();
        if (ImGui::DragFloat("Range", &range, 0.1f, 0.1f, 200.f))
        {
            light.setRange(range);
        }
        // How much of this light the air scatters (the scene's light shafts).
        float shafts = light.shafts();
        if (ImGui::SliderFloat("Light shafts", &shafts, 0.f, mh::kMaxLightShafts, "%.2f"))
        {
            light.setShafts(shafts);
        }
        if (ImGui::IsItemHovered())
        {
            ImGui::SetTooltip(
                "How much of this light the air scatters: a glow round it, cut into beams\n"
                "by what casts its shadow. The scene's light shafts have to be on\n"
                "(Environment). The six nearest lights of a frame do. 0: none.");
        }
    }

    if (light.type() == mh::LightType::Spot)
    {
        float inner = light.innerCone();
        float outer = light.outerCone();
        if (ImGui::DragFloat("Inner cone", &inner, 0.25f, 0.f, 89.f))
        {
            if (inner > outer)
            {
                outer = inner;
                light.setOuterCone(outer);
            }
            light.setInnerCone(inner);
        }
        if (ImGui::DragFloat("Outer cone", &outer, 0.25f, 0.f, 89.f))
        {
            if (outer < inner)
            {
                inner = outer;
                light.setInnerCone(inner);
            }
            light.setOuterCone(outer);
        }
    }
}

namespace editor_detail
{

constexpr float kOrientDegToRad = 3.14159265358979323846f / 180.f;

float cameraAspect(const mh::Camera& camera)
{
    // projection m[5]/m[0] is the stored aspect. Camera::aspect() is not exported.
    const mh::Matrix4 projection = camera.projectionMatrix();
    if (std::fabs(projection.m[0]) > 1.0e-8f && std::fabs(projection.m[5]) > 1.0e-8f)
    {
        const float aspect = projection.m[5] / projection.m[0];
        if (aspect > 0.01f && aspect < 100.f)
        {
            return aspect;
        }
    }
    return 16.f / 9.f;
}

bool worldForward(const mh::Node& node, mh::vector3& out)
{
    const mh::Matrix4 world = node.worldMatrix();
    const mh::vector3 forward{-world.m[8], -world.m[9], -world.m[10]};
    if (forward.lengthSquared() <= 1.0e-8f)
    {
        return false;
    }
    out = forward.normalized();
    return true;
}

bool colliderFacing(
    const mh::Collider& collider, mh::vector3& origin, mh::vector3& forward, float* zScaleOut)
{
    const mh::Node* node = collider.node();
    if (!node)
    {
        return false;
    }
    const mh::Matrix4 world = node->worldMatrix();
    const mh::vector3 axisX{world.m[0], world.m[1], world.m[2]};
    const mh::vector3 axisY{world.m[4], world.m[5], world.m[6]};
    const mh::vector3 axisZ{world.m[8], world.m[9], world.m[10]};
    const mh::vector3 nodeOrigin{world.m[12], world.m[13], world.m[14]};
    const mh::vector3 center = collider.center();
    origin = nodeOrigin + axisX * center.x + axisY * center.y + axisZ * center.z;
    const mh::quaternion facing = collider.localRotation();
    const mh::vector3 localForward = facing.rotate({0.f, 0.f, -1.f});
    forward = axisX * localForward.x + axisY * localForward.y + axisZ * localForward.z;
    if (zScaleOut)
    {
        const mh::vector3 localZ = facing.rotate({0.f, 0.f, 1.f});
        const mh::vector3 worldZ = axisX * localZ.x + axisY * localZ.y + axisZ * localZ.z;
        *zScaleOut = std::max(worldZ.length(), 1.0e-4f);
    }
    return forward.lengthSquared() > 1.0e-8f;
}

mh::vector3 gizmoPerpendicular(const mh::vector3& axis)
{
    constexpr float eps = 1.0e-8f;
    const mh::vector3 a = axis.normalized();
    mh::vector3 helper = (std::fabs(a.y) < 0.9f) ? mh::vector3{0.f, 1.f, 0.f} : mh::vector3{1.f, 0.f, 0.f};
    mh::vector3 tangent = mh::cross(a, helper);
    if (tangent.lengthSquared() < eps)
    {
        helper = {0.f, 0.f, 1.f};
        tangent = mh::cross(a, helper);
    }
    return tangent.normalized();
}

void appendWorldArrow(
    std::vector<std::pair<mh::vector3, mh::vector3>>& segs,
    const mh::vector3& origin,
    const mh::vector3& forward,
    float length)
{
    if (length <= 1.0e-4f || forward.lengthSquared() <= 1.0e-8f)
    {
        return;
    }
    const mh::vector3 dir = forward.normalized();
    const mh::vector3 tip = origin + dir * length;
    segs.push_back({origin, tip});
    const mh::vector3 side = gizmoPerpendicular(dir);
    const mh::vector3 bit = mh::cross(dir, side);
    const float head = std::min(0.22f, length * 0.28f);
    const float flare = head * 0.55f;
    segs.push_back({tip, tip - dir * head + side * flare});
    segs.push_back({tip, tip - dir * head - side * flare});
    segs.push_back({tip, tip - dir * head + bit * flare});
    segs.push_back({tip, tip - dir * head - bit * flare});
}

void drawWorldSegments(
    const mh::Matrix4& viewProj,
    const ImVec2& origin,
    const ImVec2& size,
    const std::vector<std::pair<mh::vector3, mh::vector3>>& segs,
    ImU32 color,
    float thickness)
{
    const float minX = origin.x;
    const float maxX = origin.x + size.x;
    const float minY = origin.y;
    const float maxY = origin.y + size.y;
    ImDrawList* drawList = ImGui::GetWindowDrawList();
    for (const auto& seg : segs)
    {
        ImVec2 s0;
        ImVec2 s1;
        if (!projectWorldSegmentToViewport(viewProj, seg.first, seg.second, origin, size, s0, s1))
        {
            continue;
        }
        if ((s0.x < minX && s1.x < minX) || (s0.x > maxX && s1.x > maxX) ||
            (s0.y < minY && s1.y < minY) || (s0.y > maxY && s1.y > maxY))
        {
            continue;
        }
        drawList->AddLine(s0, s1, color, thickness);
    }
}

// World-axis circle. Radius is meters, not node scale: OpenAL uses world distance.
void appendWorldCircle(
    std::vector<std::pair<mh::vector3, mh::vector3>>& segs,
    const mh::vector3& center,
    const mh::vector3& axisU,
    const mh::vector3& axisV,
    float radius,
    int segments)
{
    if (radius <= 1.0e-4f || segments < 3)
    {
        return;
    }
    constexpr float kPi = 3.14159265358979323846f;
    mh::vector3 prev = center + axisU * radius;
    for (int i = 1; i <= segments; ++i)
    {
        const float angle = (static_cast<float>(i) / static_cast<float>(segments)) * (2.f * kPi);
        const mh::vector3 cur =
            center + axisU * (std::cos(angle) * radius) + axisV * (std::sin(angle) * radius);
        segs.push_back({prev, cur});
        prev = cur;
    }
}

ImVec2 rotateScreen(float dx, float dy, float angle)
{
    const float c = std::cos(angle);
    const float s = std::sin(angle);
    return ImVec2(dx * c - dy * s, dx * s + dy * c);
}

void drawScreenArrow(ImDrawList* drawList, ImVec2 tail, ImVec2 tip, ImU32 color, float thickness)
{
    drawList->AddLine(tail, tip, color, thickness);
    const float hx = tip.x - tail.x;
    const float hy = tip.y - tail.y;
    const float length = std::sqrt(hx * hx + hy * hy);
    if (length < 1.f)
    {
        return;
    }
    const float ux = hx / length;
    const float uy = hy / length;
    const float head = std::min(11.f, length * 0.28f);
    const float flare = head * 0.55f;
    const ImVec2 back(tip.x - ux * head, tip.y - uy * head);
    drawList->AddLine(tip, ImVec2(back.x - uy * flare, back.y + ux * flare), color, thickness);
    drawList->AddLine(tip, ImVec2(back.x + uy * flare, back.y - ux * flare), color, thickness);
}

void drawFrustumWedge(
    ImDrawList* drawList,
    ImVec2 eye,
    float dx,
    float dy,
    float radius,
    const mh::Camera& camera,
    bool horizontal,
    ImU32 color)
{
    const float fov = std::clamp(camera.fovY(), 1.f, 179.f);
    float tanHalf = std::tan(fov * 0.5f * kOrientDegToRad);
    if (horizontal)
    {
        tanHalf *= cameraAspect(camera);
    }
    const float halfAngle = std::atan(std::max(0.f, tanHalf));
    const ImVec2 left = rotateScreen(dx, dy, halfAngle);
    const ImVec2 right = rotateScreen(dx, dy, -halfAngle);

    float zNear = std::max(camera.nearPlane(), 1.0e-4f);
    float zFar = camera.farPlane();
    if (zFar <= zNear)
    {
        zFar = zNear + 0.01f;
    }
    const float nearT = std::clamp(zNear / zFar, 0.05f, 0.92f);

    const ImVec2 farL(eye.x + left.x * radius, eye.y + left.y * radius);
    const ImVec2 farR(eye.x + right.x * radius, eye.y + right.y * radius);
    const ImVec2 nearL(eye.x + left.x * radius * nearT, eye.y + left.y * radius * nearT);
    const ImVec2 nearR(eye.x + right.x * radius * nearT, eye.y + right.y * radius * nearT);
    drawList->AddLine(nearL, farL, color, 1.5f);
    drawList->AddLine(nearR, farR, color, 1.5f);
    drawList->AddLine(nearL, nearR, color, 1.5f);
    drawList->AddLine(farL, farR, color, 1.5f);
}

// Top: world X right, world -Z up. Side: horizontal ground, +Y up. Forward is local -Z.
void drawOrientationWidget(const mh::Node* node, const mh::Camera* camera, const mh::Collider* collider = nullptr)
{
    if (!node && collider)
    {
        node = collider->node();
    }
    if (!node && !collider)
    {
        return;
    }

    mh::vector3 forward{0.f, 0.f, -1.f};
    if (collider)
    {
        mh::vector3 origin;
        if (!colliderFacing(*collider, origin, forward))
        {
            forward = {0.f, 0.f, -1.f};
        }
        else
        {
            forward = forward.normalized();
        }
    }
    else if (!node || !worldForward(*node, forward))
    {
        forward = {0.f, 0.f, -1.f};
    }

    const float width = std::max(48.f, ImGui::GetContentRegionAvail().x);
    const float height = camera ? 132.f : 100.f;
    const ImVec2 origin = ImGui::GetCursorScreenPos();
    ImGui::Dummy(ImVec2(width, height));

    ImDrawList* drawList = ImGui::GetWindowDrawList();
    const ImVec2 limit(origin.x + width, origin.y + height);
    drawList->AddRectFilled(origin, limit, IM_COL32(32, 36, 44, 255), 3.f);
    drawList->AddRect(origin, limit, IM_COL32(78, 86, 100, 255), 3.f);

    const float mid = origin.x + width * 0.5f;
    drawList->AddLine(
        ImVec2(mid, origin.y + 4.f),
        ImVec2(mid, limit.y - 4.f),
        IM_COL32(70, 78, 90, 255),
        1.f);

    drawList->PushClipRect(origin, limit, true);

    const ImU32 dim = IM_COL32(150, 158, 170, 255);
    const ImU32 arrow = IM_COL32(255, 244, 210, 255);
    const ImU32 wedge = IM_COL32(130, 196, 255, 230);
    drawList->AddText(ImVec2(origin.x + 6.f, origin.y + 3.f), dim, camera ? "Top  frustum" : "Top  forward");
    drawList->AddText(ImVec2(mid + 6.f, origin.y + 3.f), dim, camera ? "Side  frustum" : "Side  forward");

    const float paneTop = origin.y + 20.f;
    const float paneH = std::max(8.f, height - 28.f);
    const ImVec2 topEye(origin.x + width * 0.25f, paneTop + paneH * 0.55f);
    const ImVec2 sideEye(mid + 16.f, paneTop + paneH * 0.58f);
    const float topRadius = std::min(width * 0.20f, paneH * 0.40f);
    const float sideRadius = std::min(width * 0.42f, paneH * 0.70f);

    const ImU32 axis = IM_COL32(90, 98, 112, 255);
    const char* negZ = "-Z";
    const ImVec2 negZSize = ImGui::CalcTextSize(negZ);
    drawList->AddText(ImVec2(topEye.x - negZSize.x * 0.5f, paneTop), axis, negZ);
    drawList->AddText(ImVec2(mid - 18.f, topEye.y - 7.f), axis, "+X");
    drawList->AddText(ImVec2(sideEye.x, paneTop), axis, "+Y");
    drawList->AddLine(
        ImVec2(sideEye.x, sideEye.y),
        ImVec2(std::min(limit.x - 6.f, sideEye.x + sideRadius), sideEye.y),
        axis,
        1.f);

    const float xz2 = forward.x * forward.x + forward.z * forward.z;
    const float horiz = std::sqrt(xz2);
    if (horiz < 0.08f)
    {
        const char* label = forward.y >= 0.f ? "Up" : "Down";
        const ImVec2 textSize = ImGui::CalcTextSize(label);
        drawList->AddText(
            ImVec2(topEye.x - textSize.x * 0.5f, topEye.y - textSize.y * 0.5f),
            arrow,
            label);
    }
    else
    {
        const float dx = forward.x / horiz;
        const float dy = forward.z / horiz;
        const ImVec2 tip(topEye.x + dx * topRadius, topEye.y + dy * topRadius);
        const ImVec2 tail(topEye.x - dx * topRadius * 0.25f, topEye.y - dy * topRadius * 0.25f);
        if (camera)
        {
            drawFrustumWedge(drawList, topEye, dx, dy, topRadius, *camera, true, wedge);
        }
        drawScreenArrow(drawList, tail, tip, arrow, 2.f);
    }

    const float pitch = std::atan2(forward.y, std::max(horiz, 1.0e-4f));
    const float sideDx = std::cos(pitch);
    const float sideDy = -std::sin(pitch);
    const ImVec2 sideTip(sideEye.x + sideDx * sideRadius, sideEye.y + sideDy * sideRadius);
    const ImVec2 sideTail(
        sideEye.x - sideDx * sideRadius * 0.12f,
        sideEye.y - sideDy * sideRadius * 0.12f);
    if (camera)
    {
        drawFrustumWedge(drawList, sideEye, sideDx, sideDy, sideRadius, *camera, false, wedge);
    }
    drawScreenArrow(drawList, sideTail, sideTip, arrow, 2.f);

    drawList->PopClipRect();
}

bool materialStyleScalarsChanged(
    const mh::Material& material,
    const mh::vector3& albedo,
    const mh::vector3& emissive,
    float intensity,
    float metallic,
    float roughness)
{
    const mh::vector3 color = material.albedoColor();
    const mh::vector3 glow = material.emissiveColor();
    return color.x != albedo.x || color.y != albedo.y || color.z != albedo.z
        || glow.x != emissive.x || glow.y != emissive.y || glow.z != emissive.z
        || material.emissiveIntensity() != intensity
        || material.metallic() != metallic
        || material.roughness() != roughness;
}

void syncTerrainsUsingMaterial(mh::Node& node, const std::string& materialId)
{
    if (materialId.empty())
    {
        return;
    }
    for (const auto& object : node.objects())
    {
        mh::Terrain* terrain = object ? object->asTerrain() : nullptr;
        if (terrain && terrain->materialId() == materialId)
        {
            terrain->syncMaterial();
        }
    }
    for (const auto& child : node.children())
    {
        if (child)
        {
            syncTerrainsUsingMaterial(*child, materialId);
        }
    }
}

// Project-relative path of a cooked image. Skips Source, Build, and Behaviours.
std::string projectImageRelative(const std::filesystem::path& contentDir, const std::filesystem::path& file)
{
    if (!isImageFile(file))
    {
        return {};
    }
    std::error_code ec;
    const auto rel = std::filesystem::relative(file, contentDir, ec);
    if (ec || rel.empty() || isProjectSourceRelative(rel) || isProjectBuildRelative(rel))
    {
        return {};
    }
    if (*rel.begin() == kProjectBehavioursFolder)
    {
        return {};
    }
    return genericUtf8Path(rel);
}

} // namespace

void Editor::drawColliderInspector(mh::Collider& collider)
{
    if (collider.shape() == mh::ColliderShape::HeightField)
    {
        ImGui::TextUnformatted("Shape: HeightField (owned by Terrain)");
        ImGui::Text("Samples: %d x %d", collider.heightFieldSampleCount(), collider.heightFieldSampleCount());
        ImGui::Text("Spacing: %.4f", collider.heightFieldSampleSpacing());
        std::uint32_t layer = collider.layer();
        drawLayerCombo("Layer", layer, true);
        if (layer != collider.layer())
        {
            collider.setLayer(layer);
        }
        return;
    }

    const mh::ColliderShape shapeOptions[] = {
        mh::ColliderShape::Box,
        mh::ColliderShape::Sphere,
        mh::ColliderShape::Capsule,
        mh::ColliderShape::Mesh};
    int shapeIndex = 0;
    for (int i = 0; i < 4; ++i)
    {
        if (shapeOptions[i] == collider.shape())
        {
            shapeIndex = i;
        }
    }
    const char* shapes[] = {"Box", "Sphere", "Capsule", "Mesh"};
    if (ImGui::Combo("Shape", &shapeIndex, shapes, 4))
    {
        collider.setShape(shapeOptions[shapeIndex]);
    }

    if (collider.shape() == mh::ColliderShape::Box)
    {
        const mh::vector3 halfExtents = collider.halfExtents();
        float extents[3] = {halfExtents.x, halfExtents.y, halfExtents.z};
        if (ImGui::DragFloat3("Half extents", extents, 0.01f, 0.0001f, 10000.f))
        {
            collider.setHalfExtents({extents[0], extents[1], extents[2]});
        }
        ImGui::TextDisabled("Box size is half-extents (full size = 2x)");
        if (ImGui::Button("Fit box to mesh AABB"))
        {
            mh::Node* node = collider.node();
            const mh::Mesh* mesh = nullptr;
            mh::Matrix4 meshLocal = mh::Matrix4::identity();
            if (node)
            {
                for (const auto& object : node->objects())
                {
                    if (const mh::GameObject* go = object ? object->asGameObject() : nullptr)
                    {
                        if (go->mesh() && go->mesh()->vertexCount() > 0)
                        {
                            mesh = go->mesh();
                            break;
                        }
                    }
                }
                if (!mesh)
                {
                    for (const auto& childPtr : node->children())
                    {
                        mh::Node* child = childPtr.get();
                        if (!child)
                        {
                            continue;
                        }
                        for (const auto& object : child->objects())
                        {
                            if (const mh::GameObject* go = object ? object->asGameObject() : nullptr)
                            {
                                if (go->mesh() && go->mesh()->vertexCount() > 0)
                                {
                                    mesh = go->mesh();
                                    meshLocal = child->localMatrix();
                                    break;
                                }
                            }
                        }
                        if (mesh)
                        {
                            break;
                        }
                    }
                }
                // Create->Collider as child-under-mesh: walk parent once; transform into collider local.
                if (!mesh)
                {
                    if (mh::Node* parent = node->parent())
                    {
                        for (const auto& object : parent->objects())
                        {
                            if (const mh::GameObject* go = object ? object->asGameObject() : nullptr)
                            {
                                if (go->mesh() && go->mesh()->vertexCount() > 0)
                                {
                                    mesh = go->mesh();
                                    meshLocal = node->localMatrix().inverse();
                                    break;
                                }
                            }
                        }
                    }
                }
            }
            if (mesh)
            {
                const std::uint32_t count = mesh->vertexCount();
                // AABB in the collider's rotated frame, then store its center in node space.
                const mh::quaternion localRot = collider.localRotation().normalized();
                const mh::quaternion inv = localRot.conjugated();
                mh::vector3 qMin{};
                mh::vector3 qMax{};
                for (std::uint32_t i = 0; i < count; ++i)
                {
                    const mh::vector3 p = transformPoint(meshLocal, mesh->vertices()[i].position);
                    const mh::vector3 q = inv.rotate(p);
                    if (i == 0)
                    {
                        qMin = q;
                        qMax = q;
                        continue;
                    }
                    qMin.x = std::min(qMin.x, q.x);
                    qMin.y = std::min(qMin.y, q.y);
                    qMin.z = std::min(qMin.z, q.z);
                    qMax.x = std::max(qMax.x, q.x);
                    qMax.y = std::max(qMax.y, q.y);
                    qMax.z = std::max(qMax.z, q.z);
                }
                const mh::vector3 qCenter{
                    (qMin.x + qMax.x) * 0.5f,
                    (qMin.y + qMax.y) * 0.5f,
                    (qMin.z + qMax.z) * 0.5f};
                const mh::vector3 fitted{
                    std::max(0.0001f, (qMax.x - qMin.x) * 0.5f),
                    std::max(0.0001f, (qMax.y - qMin.y) * 0.5f),
                    std::max(0.0001f, (qMax.z - qMin.z) * 0.5f)};
                collider.setCenter(localRot.rotate(qCenter));
                collider.setHalfExtents(fitted);
            }
            else
            {
                setStatus("No mesh on this node, a direct child, or parent", 3.0);
            }
        }
    }
    else if (collider.shape() == mh::ColliderShape::Mesh)
    {
        const std::string current = collider.collisionMeshId();
        const char* preview = current.empty() ? "(none)" : current.c_str();
        if (ImGui::BeginCombo("Mesh", preview))
        {
            if (ImGui::Selectable("(none)", current.empty()))
            {
                collider.setCollisionMesh("", nullptr);
            }
            for (const auto& id : scene().meshAssetIds())
            {
                const bool selected = id == current;
                if (ImGui::Selectable(id.c_str(), selected))
                {
                    if (ensureMeshInScene(id))
                    {
                        collider.setCollisionMesh(id, scene().colliderMesh(id, collider.collisionMeshCoarse()));
                    }
                }
                if (selected)
                {
                    ImGui::SetItemDefaultFocus();
                }
            }
            for (const auto& asset : m_library.assets())
            {
                if (asset.type != "mesh" || scene().hasAsset(asset.id))
                {
                    continue;
                }
                const std::string label = asset.id + " (library)";
                if (ImGui::Selectable(label.c_str(), false))
                {
                    if (ensureMeshInScene(asset.id))
                    {
                        collider.setCollisionMesh(asset.id, scene().colliderMesh(asset.id, collider.collisionMeshCoarse()));
                    }
                }
            }
            ImGui::EndCombo();
        }
        // A mesh with clusters cooked has a coarse form, a few thousand triangles.
        const LibraryAsset* coarseAsset = current.empty() ? nullptr : libraryAsset(current, "mesh");
        bool coarse = collider.collisionMeshCoarse();
        ImGui::BeginDisabled(!coarse && !(coarseAsset && coarseAsset->virtualGeometry));
        if (ImGui::Checkbox("Coarse form", &coarse))
        {
            collider.setCollisionMeshCoarse(coarse);
            if (!current.empty())
            {
                collider.setCollisionMesh(current, scene().colliderMesh(current, coarse));
            }
        }
        ImGui::EndDisabled();
        if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
        {
            ImGui::SetTooltip(
                "The collider is made of the coarse form of the mesh's virtualized file, not of\n"
                "the authored mesh: for a dense mesh drawn as virtual geometry. The mesh has to\n"
                "be virtualized (its checkbox in the library).");
        }
        const mh::Mesh* mesh = collider.collisionMesh();
        if (mesh)
        {
            ImGui::Text("Triangles: %u", mesh->indexCount() / 3u);
        }
        else if (!current.empty())
        {
            ImGui::TextDisabled("Mesh '%s' is not in the scene", current.c_str());
        }
        ImGui::TextDisabled("Triangles are in this node's local space. The mesh stays static.");
        ImGui::TextDisabled("Cap is 100000 triangles.");
    }
    else if (collider.shape() == mh::ColliderShape::Sphere || collider.shape() == mh::ColliderShape::Capsule)
    {
        float radius = collider.radius();
        if (ImGui::DragFloat("Radius", &radius, 0.01f, 0.0001f, 10000.f))
        {
            // Capsule: Collider::setRadius raises height (if needed) before one rebuildBody.
            collider.setRadius(radius);
        }
        if (collider.shape() == mh::ColliderShape::Capsule)
        {
            float height = collider.height();
            const float minHeight = mh::capsuleMinTotalHeight(collider.radius());
            const bool heightInvalid = height < minHeight;
            if (heightInvalid)
            {
                ImGui::TextDisabled("Height >= 2 x radius + 2 x 0.001 (Jolt min half-cylinder)");
            }
            if (ImGui::DragFloat("Height (total incl. caps)", &height, 0.01f, 0.0001f, 10000.f))
            {
                if (height < minHeight)
                {
                    height = minHeight;
                }
                collider.setHeight(height);
            }
        }
        else
        {
            ImGui::TextDisabled("Sphere size is radius");
        }
    }

    int motion = static_cast<int>(collider.motionType());
    const char* motions[] = {"Static", "Kinematic", "Dynamic"};
    const bool meshShape = collider.shape() == mh::ColliderShape::Mesh;
    mh::vector3 center = collider.center();
    float centerEdit[3] = {center.x, center.y, center.z};
    if (ImGui::DragFloat3("Center", centerEdit, 0.01f))
    {
        collider.setCenter({centerEdit[0], centerEdit[1], centerEdit[2]});
    }
    mh::vector3 euler = collider.eulerDegrees();
    float rotationEdit[3] = {euler.x, euler.y, euler.z};
    if (ImGui::DragFloat3("Rotation", rotationEdit, 0.25f))
    {
        collider.setEulerDegrees({rotationEdit[0], rotationEdit[1], rotationEdit[2]});
    }
    ImGui::TextDisabled("Local to the node. Forward is -Z after this rotation.");
    if (meshShape)
    {
        ImGui::TextDisabled("Center arrows show with View > Physics wires. A triangle mesh is not resized here.");
    }
    else
    {
        ImGui::TextDisabled(
            "View > Physics wires shows the shape and its handles. The opposite side stays put.");
    }
    drawOrientationWidget(collider.node(), nullptr, &collider);

    if (meshShape)
    {
        ImGui::BeginDisabled();
    }
    if (ImGui::Combo("Motion", &motion, motions, 3))
    {
        collider.setMotionType(static_cast<mh::MotionType>(motion));
    }
    if (meshShape)
    {
        ImGui::EndDisabled();
        ImGui::TextDisabled("Triangle meshes are static.");
    }

    bool lockX = collider.lockRotation(0);
    bool lockY = collider.lockRotation(1);
    bool lockZ = collider.lockRotation(2);
    ImGui::TextUnformatted("Lock rotation");
    ImGui::SameLine();
    if (ImGui::Checkbox("X##lockRotX", &lockX))
    {
        collider.setLockRotation(0, lockX);
    }
    ImGui::SameLine();
    if (ImGui::Checkbox("Y##lockRotY", &lockY))
    {
        collider.setLockRotation(1, lockY);
    }
    ImGui::SameLine();
    if (ImGui::Checkbox("Z##lockRotZ", &lockZ))
    {
        collider.setLockRotation(2, lockZ);
    }
    ImGui::TextDisabled("World axes. The body still moves. A locked axis does not spin from a collision.");
    if (collider.motionType() != mh::MotionType::Dynamic)
    {
        ImGui::TextDisabled("Takes effect while Motion is Dynamic.");
    }

    bool planar = collider.planar();
    if (ImGui::Checkbox("Planar", &planar))
    {
        collider.setPlanar(planar);
    }
    ImGui::TextDisabled("A dynamic body stays on the XY plane. It moves in X and Y and spins around Z.");

    bool oneWay = collider.oneWay();
    if (ImGui::Checkbox("One way", &oneWay))
    {
        collider.setOneWay(oneWay);
    }
    ImGui::TextDisabled("Solid from above. A body or character coming from below passes through. A trigger ignores this.");

    bool trigger = collider.isTrigger();
    if (ImGui::Checkbox("Trigger", &trigger))
    {
        collider.setTrigger(trigger);
    }

    if (!collider.isTrigger())
    {
        float friction = collider.friction();
        if (ImGui::DragFloat("Friction", &friction, 0.01f, 0.f, 10.f))
        {
            collider.setFriction(friction);
        }
        float restitution = collider.restitution();
        if (ImGui::DragFloat("Restitution", &restitution, 0.01f, 0.f, 1.f))
        {
            collider.setRestitution(restitution);
        }
    }

    if (!meshShape)
    {
        bool overrideMass = collider.hasMassOverride();
        if (ImGui::Checkbox("Override mass", &overrideMass))
        {
            if (overrideMass)
            {
                const float currentMass = collider.massOverride() > 0.f ? collider.massOverride() : 1.f;
                collider.setMassOverride(currentMass);
            }
            else
            {
                collider.clearMassOverride();
            }
        }
        if (collider.hasMassOverride())
        {
            float mass = collider.massOverride();
            if (ImGui::DragFloat("Mass", &mass, 0.1f, 0.001f, 1000000.f))
            {
                collider.setMassOverride(mass);
            }
            if (collider.motionType() == mh::MotionType::Static)
            {
                ImGui::TextDisabled("Mass applies to kinematic and dynamic bodies.");
            }
        }
    }

    bool ccd = collider.ccd();
    const bool ccdAllowed = !meshShape && collider.motionType() == mh::MotionType::Dynamic;
    if (!ccdAllowed)
    {
        ImGui::BeginDisabled();
    }
    if (ImGui::Checkbox("CCD", &ccd))
    {
        collider.setCcd(ccd);
    }
    if (!ccdAllowed)
    {
        ImGui::EndDisabled();
    }
    if (!meshShape && collider.motionType() != mh::MotionType::Dynamic)
    {
        ImGui::TextDisabled("CCD applies to dynamic bodies.");
    }
    bool reports = collider.contactReports();
    if (ImGui::Checkbox("Contact reports", &reports))
    {
        collider.setContactReports(reports);
    }
    if (ImGui::IsItemHovered())
    {
        ImGui::SetTooltip("The game is told what this body meets, where and how hard\n(PhysicsWorld::contacts). A trigger tells none.");
    }

    std::uint32_t layer = collider.layer();
    drawLayerCombo("Layer", layer, true);
    if (layer != collider.layer())
    {
        collider.setLayer(layer);
    }
}


void Editor::drawTerrainInspector(mh::Terrain& terrain)
{
    bool needsRegen = false;

    int resolution = terrain.resolution();
    if (ImGui::DragInt("Resolution", &resolution, 1, mh::Terrain::kMinResolution, mh::Terrain::kMaxResolution))
    {
        terrain.setResolution(resolution);
    }
    if (ImGui::IsItemDeactivatedAfterEdit())
    {
        needsRegen = true;
    }
    ImGui::TextDisabled("Default %d; 4097^2 peaks multi-GB RAM", mh::Terrain::kDefaultResolution);

    float mapSize = terrain.mapSize();
    if (ImGui::DragFloat("Map size", &mapSize, 0.1f, 0.01f, 1.0e5f))
    {
        terrain.setMapSize(mapSize);
    }
    if (ImGui::IsItemDeactivatedAfterEdit())
    {
        needsRegen = true;
    }

    float maxHeight = terrain.maxHeight();
    if (ImGui::DragFloat("Max height", &maxHeight, 0.05f, 0.f, 1.0e4f))
    {
        terrain.setMaxHeight(maxHeight);
    }
    if (ImGui::IsItemDeactivatedAfterEdit())
    {
        needsRegen = true;
    }

    std::uint32_t seed = terrain.seed();
    if (ImGui::DragScalar("Seed", ImGuiDataType_U32, &seed, 1.f))
    {
        terrain.setSeed(seed);
    }
    if (ImGui::IsItemDeactivatedAfterEdit())
    {
        needsRegen = true;
    }

    float noiseScale = terrain.noiseScale();
    if (ImGui::DragFloat("Noise scale", &noiseScale, 0.05f, 0.0001f, 1.0e4f))
    {
        terrain.setNoiseScale(noiseScale);
    }
    if (ImGui::IsItemDeactivatedAfterEdit())
    {
        needsRegen = true;
    }
    ImGui::TextDisabled("Noise units across the map");

    int octaves = terrain.octaves();
    if (ImGui::DragInt("Octaves", &octaves, 1, 1, 16))
    {
        terrain.setOctaves(octaves);
    }
    if (ImGui::IsItemDeactivatedAfterEdit())
    {
        needsRegen = true;
    }

    float lacunarity = terrain.lacunarity();
    if (ImGui::DragFloat("Lacunarity", &lacunarity, 0.01f, 0.01f, 8.f))
    {
        terrain.setLacunarity(lacunarity);
    }
    if (ImGui::IsItemDeactivatedAfterEdit())
    {
        needsRegen = true;
    }

    float gain = terrain.gain();
    if (ImGui::DragFloat("Gain", &gain, 0.01f, 0.f, 1.f))
    {
        terrain.setGain(gain);
    }
    if (ImGui::IsItemDeactivatedAfterEdit())
    {
        needsRegen = true;
    }

    float uvTiles = terrain.uvTiles();
    if (ImGui::DragFloat("UV tiles", &uvTiles, 0.05f, 0.f, 1.0e4f))
    {
        terrain.setUvTiles(uvTiles);
    }
    if (ImGui::IsItemDeactivatedAfterEdit())
    {
        needsRegen = true;
    }

    drawInsetSeparator();
    std::uint32_t layer = terrain.layer() ? terrain.layer() : mh::kLayerEnvironment;
    drawLayerCombo("Layer", layer, true);
    if (layer != terrain.layer())
    {
        terrain.setLayer(layer);
        needsRegen = true;
    }

    if (ImGui::Button("Regenerate"))
    {
        needsRegen = true;
    }

    if (needsRegen)
    {
        terrain.regenerate();
        setStatus("Terrain regenerated", 2.0);
    }
}

void Editor::drawTerrainMaterial(mh::Terrain& terrain)
{
    bool needsRegen = false;
    std::string currentMaterial = terrain.materialId();
    if (currentMaterial.empty() && terrain.material())
    {
        currentMaterial = scene().idOf(terrain.material());
    }
    const ElementTitleBar materialBar = drawElementTitleBar("Material", !currentMaterial.empty());
    if (materialBar.remove)
    {
        terrain.setMaterialId({});
        terrain.setMaterial(scene().untexturedMaterial());
        currentMaterial.clear();
        needsRegen = true;
    }
    if (!materialBar.open)
    {
        if (needsRegen)
        {
            terrain.regenerate();
            setStatus("Terrain regenerated", 2.0);
        }
        return;
    }
    const char* materialPreview = currentMaterial.empty() ? "(untextured)" : currentMaterial.c_str();
    if (ImGui::BeginCombo("Material", materialPreview))
    {
        if (ImGui::Selectable("(untextured)", currentMaterial.empty()))
        {
            terrain.setMaterialId({});
            terrain.setMaterial(scene().untexturedMaterial());
            needsRegen = true;
        }
        for (const auto& id : scene().materialAssetIds())
        {
            const bool selected = (id == currentMaterial);
            if (ImGui::Selectable(id.c_str(), selected))
            {
                if (ensureMaterialInScene(id))
                {
                    if (mh::Material* material = scene().material(id))
                    {
                        terrain.setMaterialId(id);
                        terrain.setMaterial(material);
                        needsRegen = true;
                    }
                }
            }
            if (selected)
            {
                ImGui::SetItemDefaultFocus();
            }
        }
        ImGui::EndCombo();
    }
    mh::Material* material = currentMaterial.empty() ? nullptr : scene().material(currentMaterial);
    const bool terrainShader = material && mh::isTerrainShaderName(material->shader());
    mh::vector3 albedoBefore{};
    mh::vector3 emissiveBefore{};
    float intensityBefore = 0.f;
    float metallicBefore = 0.f;
    float roughnessBefore = 0.f;
    if (material && terrainShader)
    {
        albedoBefore = material->albedoColor();
        emissiveBefore = material->emissiveColor();
        intensityBefore = material->emissiveIntensity();
        metallicBefore = material->metallic();
        roughnessBefore = material->roughness();
    }
    if (material)
    {
        drawMaterialSlots(*material, !terrainShader);
    }
    if (material && terrainShader
        && materialStyleScalarsChanged(
            *material, albedoBefore, emissiveBefore, intensityBefore, metallicBefore, roughnessBefore))
    {
        syncTerrainsUsingMaterial(scene().root(), currentMaterial);
    }
    // The brush moves the ground under any material. Its paint is drawn by a terrain
    // material alone, so the two brushes that paint are offered with one.
    const auto brushControls = [&](bool paints) {
        ImGui::SeparatorText(paints ? "Sculpt and paint" : "Sculpt");
        ImGui::Checkbox("Brush in the viewport", &m_terrainBrush);
        if (ImGui::IsItemHovered())
        {
            ImGui::SetTooltip("With this node selected, the left button works on the ground under the pointer.\nCtrl turns a brush into its opposite: raise and lower, paint and take away.\nWhile it is on, a click in the viewport picks no node.");
        }
        if (!paints && m_terrainBrushMode > 3)
        {
            m_terrainBrushMode = 0;
        }
        ImGui::Combo("Brush", &m_terrainBrushMode, paints ? "Raise\0Lower\0Smooth\0Flatten\0Paint\0Take paint away\0" : "Raise\0Lower\0Smooth\0Flatten\0");
        if (ImGui::IsItemHovered())
        {
            ImGui::SetTooltip(
                paints ? "Raise and Lower move the ground. Smooth eases it. Flatten brings it to the height\nthe stroke began at. Paint lays a layer over the blend by height and slope."
                       : "Raise and Lower move the ground. Smooth eases it. Flatten brings it to the height\nthe stroke began at. The brushes that paint come with a terrain material.");
        }
        if (paints && m_terrainBrushMode == 4)
        {
            ImGui::Combo("Paint layer", &m_terrainBrushLayer, "Grass\0Dirt\0Rock\0Snow\0");
        }
        ImGui::DragFloat("Radius", &m_terrainBrushRadius, 0.1f, 0.25f, 500.f, "%.2f m");
        ImGui::SliderFloat("Strength", &m_terrainBrushStrength, 0.01f, 1.f);
        ImGui::SliderFloat("Falloff", &m_terrainBrushFalloff, 0.f, 1.f);
        if (ImGui::IsItemHovered())
        {
            ImGui::SetTooltip("How much of the radius the brush fades over, from its rim inward. 0: a hard rim.");
        }
        if (terrain.sculpted())
        {
            if (ImGui::Button("Clear sculpting"))
            {
                terrain.clearSculpt();
                setStatus("Terrain: the ground is the generated one again", 3.0);
            }
            if (terrain.painted())
            {
                ImGui::SameLine();
            }
        }
        if (terrain.painted() && ImGui::Button("Clear paint"))
        {
            terrain.clearPaint();
            setStatus("Terrain: its paint is gone", 3.0);
        }
        ImGui::TextDisabled(paints ? "Kept a sample of the grid each, saved with the scene." : "Kept a sample of the grid each, saved with the scene.\nPaint there is shows again with a terrain material.");
    };
    if (!terrainShader)
    {
        if (needsRegen)
        {
            terrain.regenerate();
            setStatus("Terrain regenerated", 2.0);
        }
        brushControls(false);
        return;
    }

    drawInsetSeparator();
    ImGui::TextDisabled("The four layers are albedos. Height and slope blend them in this shader.");
    ImGui::TextDisabled("Auto blend on regenerate; no paint");

    {
        bool blendEdited = false;
        float tiling = terrain.worldTiling();
        if (ImGui::DragFloat("World tiling", &tiling, 0.01f, 0.01f, 8.f))
        {
            terrain.setWorldTiling(tiling);
            blendEdited = true;
        }
        float hDirt = terrain.heightDirtStart();
        float hRock = terrain.heightRockStart();
        float hSnow = terrain.heightSnowStart();
        if (ImGui::DragFloat("Height dirt start", &hDirt, 0.01f, 0.f, 1.f))
        {
            terrain.setHeightDirtStart(hDirt);
            blendEdited = true;
        }
        if (ImGui::DragFloat("Height rock start", &hRock, 0.01f, 0.f, 1.f))
        {
            terrain.setHeightRockStart(hRock);
            blendEdited = true;
        }
        if (ImGui::DragFloat("Height snow start", &hSnow, 0.01f, 0.f, 1.f))
        {
            terrain.setHeightSnowStart(hSnow);
            blendEdited = true;
        }
        float slopeStart = terrain.slopeStart();
        float slopeFull = terrain.slopeFull();
        if (ImGui::DragFloat("Slope start", &slopeStart, 0.01f, 0.f, 1.f))
        {
            terrain.setSlopeStart(slopeStart);
            blendEdited = true;
        }
        if (ImGui::DragFloat("Slope full", &slopeFull, 0.01f, 0.f, 1.f))
        {
            terrain.setSlopeFull(slopeFull);
            blendEdited = true;
        }
        float tri = terrain.triplanarStrength();
        if (ImGui::DragFloat("Triplanar strength", &tri, 0.01f, 0.f, 1.f))
        {
            terrain.setTriplanarStrength(tri);
            blendEdited = true;
        }
        if (blendEdited)
        {
            terrain.syncMaterial();
        }
    }

    const auto contentDir = scene().sourcePath().parent_path();
    static const char* kLayerLabels[4] = {"Layer 0 grass", "Layer 1 dirt", "Layer 2 rock", "Layer 3 snow"};
    for (int layerIndex = 0; layerIndex < mh::Terrain::kLayerCount; ++layerIndex)
    {
        ImGui::PushID(layerIndex);
        const std::string current = terrain.layerAlbedoId(layerIndex);
        const char* preview = current.empty() ? "(default)" : current.c_str();
        if (ImGui::BeginCombo(kLayerLabels[layerIndex], preview))
        {
            if (ImGui::Selectable("(default)", current.empty()))
            {
                terrain.setLayerAlbedoId(layerIndex, mh::Terrain::defaultLayerAlbedoFile(layerIndex));
                scene().resolveTerrainLayerTextures(terrain);
                terrain.syncMaterial();
            }
            std::error_code ec;
            if (std::filesystem::exists(contentDir, ec))
            {
                for (const auto& entry : std::filesystem::recursive_directory_iterator(contentDir, ec))
                {
                    if (!entry.is_regular_file(ec) || !isImageFile(entry.path()))
                    {
                        continue;
                    }
                    const auto rel = std::filesystem::relative(entry.path(), contentDir, ec);
                    if (ec || rel.empty() || isProjectSourceRelative(rel) || isProjectBuildRelative(rel))
                    {
                        continue;
                    }
                    const std::string name = genericUtf8Path(rel);
                    const bool selected = (name == current);
                    if (ImGui::Selectable(name.c_str(), selected))
                    {
                        terrain.setLayerAlbedoId(layerIndex, name);
                        scene().resolveTerrainLayerTextures(terrain);
                        terrain.syncMaterial();
                    }
                    if (selected)
                    {
                        ImGui::SetItemDefaultFocus();
                    }
                }
            }
            ImGui::EndCombo();
        }
        ImGui::PopID();
    }

    if (needsRegen)
    {
        terrain.regenerate();
        setStatus("Terrain regenerated", 2.0);
    }

    brushControls(true);
}

void Editor::drawCharacterInspector(mh::CharacterController& character)
{
    float radius = character.radius();
    if (ImGui::DragFloat("Capsule radius", &radius, 0.01f, 0.0001f, 10000.f))
    {
        character.setRadius(radius);
    }
    float height = character.height();
    if (ImGui::DragFloat("Capsule height (total incl. caps)", &height, 0.01f, 0.0001f, 10000.f))
    {
        character.setHeight(height);
    }
    float slope = character.maxSlopeDegrees();
    if (ImGui::DragFloat("Max slope", &slope, 0.25f, 0.f, 89.f))
    {
        character.setMaxSlopeDegrees(slope);
    }
    std::uint32_t layer = character.layer();
    drawLayerCombo("Layer", layer, true);
    if (layer != character.layer())
    {
        character.setLayer(layer);
    }
    bool planar = character.planar();
    if (ImGui::Checkbox("Planar", &planar))
    {
        character.setPlanar(planar);
    }
    ImGui::TextDisabled("Moves in X and Y. Z stays on the node. Gravity still pulls down.");
}


bool Editor::tryAddBehaviour(mh::Node* node, const char* typeId)
{
    if (!node || !typeId || !typeId[0])
    {
        setStatus("Behaviour type missing", 3.0);
        return false;
    }
    const mh::BehaviourDesc* desc = mh::BehaviourRegistry::instance().find(typeId);
    const char* name = (desc && desc->displayName && desc->displayName[0]) ? desc->displayName : typeId;
    if (m_behaviours.hasType(node, typeId))
    {
        setStatus(std::string("Node already has ") + name, 3.0);
        mh::logError("Add Behaviour refused: node already has '%s'", typeId);
        return false;
    }
    mh::BehaviourCreateContext ctx = scene().behaviourCreateContext();
    ctx.input = &input;
    ctx.scene = &scene();
    if (!m_behaviours.addFromRegistry(typeId, node, ctx))
    {
        setStatus(std::string("Behaviour refused: ") + typeId, 4.0);
        mh::logError("Add Behaviour refused: addFromRegistry failed for '%s'", typeId);
        return false;
    }
    // Drop preserved unknown payloads of the same type so save does not keep both.
    for (int i = static_cast<int>(node->unknownBehaviours().size()) - 1; i >= 0; --i)
    {
        if (node->unknownBehaviours()[static_cast<std::size_t>(i)].value("type", "") == typeId)
        {
            node->removeUnknownBehaviourAt(static_cast<std::size_t>(i));
        }
    }
    setStatus(std::string("Added ") + name, 3.0);
    return true;
}

void Editor::drawBehavioursInspector(mh::Node& node)
{
    std::vector<mh::Behaviour*> attached = m_behaviours.behavioursForNode(&node);
    if (attached.empty() && node.unknownBehaviours().empty())
    {
        return;
    }
    std::sort(attached.begin(), attached.end(), [](const mh::Behaviour* a, const mh::Behaviour* b) {
        auto titleOf = [](const mh::Behaviour* behaviour) {
            if (!behaviour)
            {
                return std::string();
            }
            const mh::BehaviourDesc* desc = mh::BehaviourRegistry::instance().find(behaviour->typeId().c_str());
            const char* title = (desc && desc->displayName && desc->displayName[0])
                ? desc->displayName
                : behaviour->typeId().c_str();
            return foldAscii(title);
        };
        return titleOf(a) < titleOf(b);
    });

    // Each behaviour is its own Inspector section (label + Remove), same as Mesh/Light.
    // Create -> Behaviour adds types; no Add combo here.
    mh::Behaviour* toRemove = nullptr;
    for (mh::Behaviour* behaviour : attached)
    {
        if (!behaviour)
        {
            continue;
        }
        ImGui::PushID(behaviour);
        const std::string& typeId = behaviour->typeId();
        const mh::BehaviourDesc* desc = mh::BehaviourRegistry::instance().find(typeId.c_str());
        const char* title = (desc && desc->displayName) ? desc->displayName : typeId.c_str();
        const ElementTitleBar behaviourBar = drawElementTitleBar(title);
        if (behaviourBar.remove)
        {
            toRemove = behaviour;
        }
        if (!behaviourBar.open)
        {
            ImGui::PopID();
            ImGui::Separator();
            continue;
        }
        if (desc && desc->fields)
        {
            for (std::size_t f = 0; f < desc->fieldCount; ++f)
            {
                const mh::FieldDesc& field = desc->fields[f];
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
                        float value = field.getFloat(*behaviour);
                        const bool changed = field.hasRange
                            ? ImGui::DragFloat(field.name, &value, 0.05f, field.minValue, field.maxValue)
                            : ImGui::DragFloat(field.name, &value, 0.05f);
                        if (changed)
                        {
                            field.setFloat(*behaviour, value);
                        }
                    }
                    break;
                case mh::FieldKind::Bool:
                    if (field.getBool && field.setBool)
                    {
                        bool value = field.getBool(*behaviour);
                        if (ImGui::Checkbox(field.name, &value))
                        {
                            field.setBool(*behaviour, value);
                        }
                    }
                    break;
                case mh::FieldKind::Int:
                    if (field.getInt && field.setInt)
                    {
                        int value = field.getInt(*behaviour);
                        if (ImGui::DragInt(field.name, &value))
                        {
                            field.setInt(*behaviour, value);
                        }
                    }
                    break;
                case mh::FieldKind::Enum:
                    if (field.getInt && field.setInt && field.enumNames && field.enumCount > 0)
                    {
                        int value = field.getInt(*behaviour);
                        if (ImGui::Combo(field.name, &value, field.enumNames, field.enumCount))
                        {
                            field.setInt(*behaviour, value);
                        }
                    }
                    break;
                case mh::FieldKind::String:
                    if (field.getString && field.setString)
                    {
                        std::string value = field.getString(*behaviour);
                        if (fieldNameEndsWith(field.name, "Albedo"))
                        {
                            const std::filesystem::path contentDir = scene().sourcePath().parent_path();
                            if (drawProjectImageField(field.name, value, contentDir))
                            {
                                field.setString(*behaviour, value);
                            }
                            break;
                        }
                        char buf[256];
                        const std::size_t n = value.size() < sizeof(buf) - 1 ? value.size() : sizeof(buf) - 1;
                        value.copy(buf, n);
                        buf[n] = '\0';
                        if (ImGui::InputText(field.name, buf, sizeof(buf)))
                        {
                            field.setString(*behaviour, buf);
                        }
                    }
                    break;
                case mh::FieldKind::Vec3:
                    if (field.getVec3 && field.setVec3)
                    {
                        mh::vector3 value = field.getVec3(*behaviour);
                        float v[3] = {value.x, value.y, value.z};
                        if (ImGui::DragFloat3(field.name, v, 0.01f))
                        {
                            field.setVec3(*behaviour, mh::vector3{v[0], v[1], v[2]});
                        }
                    }
                    break;
                }
                ImGui::PopID();
            }
        }
        else
        {
            ImGui::TextDisabled("No FieldDesc for '%s'", typeId.c_str());
        }
        ImGui::PopID();
        ImGui::Separator();
    }
    if (toRemove)
    {
        m_behaviours.remove(toRemove);
    }

    int unknownRemove = -1;
    const auto& unknowns = node.unknownBehaviours();
    std::vector<int> unknownOrder;
    unknownOrder.reserve(unknowns.size());
    for (int i = 0; i < static_cast<int>(unknowns.size()); ++i)
    {
        unknownOrder.push_back(i);
    }
    std::sort(unknownOrder.begin(), unknownOrder.end(), [&](int a, int b) {
        const std::string aType = unknowns[static_cast<std::size_t>(a)].value("type", "unknown");
        const std::string bType = unknowns[static_cast<std::size_t>(b)].value("type", "unknown");
        return foldAscii(aType) < foldAscii(bType);
    });
    for (int i : unknownOrder)
    {
        const nlohmann::json& entry = unknowns[static_cast<std::size_t>(i)];
        ImGui::PushID(1000 + i);
        const std::string type = entry.value("type", "unknown");
        const std::string title = type + " (unknown)";
        const ElementTitleBar unknownBar = drawElementTitleBar(title.c_str());
        if (unknownBar.remove)
        {
            unknownRemove = i;
        }
        if (unknownBar.open)
        {
            ImGui::TextDisabled("Preserved on save.");
        }
        ImGui::PopID();
        ImGui::Separator();
    }
    if (unknownRemove >= 0)
    {
        node.removeUnknownBehaviourAt(static_cast<std::size_t>(unknownRemove));
    }
}


namespace
{

struct LayerComboEntry
{
    int index = 0;
    const char* label = "";
};

bool layerComboItem(void* data, int idx, const char** out)
{
    *out = static_cast<const LayerComboEntry*>(data)[idx].label;
    return true;
}

} // namespace

void Editor::drawLayerCombo(const char* label, std::uint32_t& mask, bool singleBit)
{
    const mh::CollisionLayerTable& table = mh::collisionLayers();
    if (singleBit)
    {
        int lowest = 0;
        bool foundBit = false;
        for (int i = 0; i < mh::kMaxCollisionLayers; ++i)
        {
            if ((mask & (1u << i)) != 0)
            {
                lowest = i;
                foundBit = true;
                break;
            }
        }
        LayerComboEntry items[mh::kMaxCollisionLayers + 1];
        int count = 0;
        char missing[32]{};
        for (int i = 0; i < table.count; ++i)
        {
            if (!table.used[i])
            {
                continue;
            }
            items[count++] = {i, table.name[i].c_str()};
        }
        int current = 0;
        bool listed = false;
        for (int n = 0; n < count; ++n)
        {
            if (items[n].index == lowest)
            {
                current = n;
                listed = true;
                break;
            }
        }
        if (foundBit && !listed)
        {
            std::snprintf(missing, sizeof(missing), "Layer %d", lowest);
            items[count] = {lowest, missing};
            current = count;
            ++count;
        }
        if (count == 0)
        {
            return;
        }
        if (ImGui::Combo(label, &current, layerComboItem, items, count))
        {
            mask = 1u << items[current].index;
        }
        return;
    }

    ImGui::TextUnformatted(label);
    for (int i = 0; i < table.count; ++i)
    {
        if (!table.used[i])
        {
            continue;
        }
        bool on = (mask & (1u << i)) != 0;
        ImGui::PushID(i);
        if (ImGui::Checkbox(table.name[i].c_str(), &on))
        {
            if (on)
            {
                mask |= 1u << i;
            }
            else
            {
                mask &= ~(1u << i);
            }
        }
        ImGui::PopID();
    }
}

namespace
{

// The curve drawn, with its keys to take hold of: drag a key to move it, double-click an
// empty place to add one, right-click a key to remove it. The key last touched is edited in
// the fields below the picture (how it goes on to the next key, and its slopes when Smooth).
// `other` is the second curve of "random between two curves", drawn dim behind this one.
void drawAnimCurveEditor(const char* id, mh::AnimCurve& curve, const mh::AnimCurve* other)
{
    ImGui::PushID(id);
    if (curve.keys.empty())
    {
        curve.keys.push_back({0.f, 1.f});
        curve.keys.push_back({1.f, 1.f});
    }
    ImGuiStorage* storage = ImGui::GetStateStorage();
    const ImGuiID selectedId = ImGui::GetID("selectedKey");
    const ImGuiID draggedId = ImGui::GetID("draggedKey");
    int selected = storage->GetInt(selectedId, 0);
    int dragged = storage->GetInt(draggedId, -1);
    selected = std::max(0, std::min(selected, static_cast<int>(curve.keys.size()) - 1));

    // The picture holds 0..1 and whatever the keys reach, with a margin.
    float low = 0.f;
    float high = 1.f;
    const auto reach = [&](const mh::AnimCurve& c) {
        for (const mh::AnimCurve::Key& key : c.keys)
        {
            low = std::min(low, key.v);
            high = std::max(high, key.v);
        }
    };
    reach(curve);
    if (other)
    {
        reach(*other);
    }
    const float margin = (high - low) * 0.12f;
    low -= margin;
    high += margin;

    const ImVec2 origin = ImGui::GetCursorScreenPos();
    const ImVec2 size(std::max(120.f, ImGui::GetContentRegionAvail().x), 120.f);
    ImGui::InvisibleButton("canvas", size);
    const bool hovered = ImGui::IsItemHovered();
    const bool active = ImGui::IsItemActive();
    ImDrawList* draw = ImGui::GetWindowDrawList();
    const auto toScreen = [&](float t, float v) {
        return ImVec2(origin.x + t * size.x, origin.y + (1.f - (v - low) / (high - low)) * size.y);
    };
    draw->AddRectFilled(origin, ImVec2(origin.x + size.x, origin.y + size.y), IM_COL32(28, 28, 32, 255));
    for (int i = 1; i < 4; ++i)
    {
        const float x = origin.x + size.x * 0.25f * static_cast<float>(i);
        draw->AddLine(ImVec2(x, origin.y), ImVec2(x, origin.y + size.y), IM_COL32(52, 52, 60, 255));
    }
    for (const float mark : {0.f, 1.f})
    {
        const float y = toScreen(0.f, mark).y;
        draw->AddLine(ImVec2(origin.x, y), ImVec2(origin.x + size.x, y), IM_COL32(70, 70, 82, 255));
    }
    const auto trace = [&](const mh::AnimCurve& c, ImU32 colour, float thickness) {
        const int samples = 96;
        ImVec2 before = toScreen(0.f, c.evaluate(0.f));
        for (int i = 1; i <= samples; ++i)
        {
            const float t = static_cast<float>(i) / static_cast<float>(samples);
            const ImVec2 here = toScreen(t, c.evaluate(t));
            draw->AddLine(before, here, colour, thickness);
            before = here;
        }
    };
    if (other)
    {
        trace(*other, IM_COL32(110, 130, 160, 160), 1.f);
    }
    trace(curve, IM_COL32(240, 200, 90, 255), 1.6f);

    const ImVec2 mouse = ImGui::GetIO().MousePos;
    int under = -1;
    for (int i = 0; i < static_cast<int>(curve.keys.size()); ++i)
    {
        const mh::AnimCurve::Key& key = curve.keys[static_cast<std::size_t>(i)];
        const ImVec2 at = toScreen(key.t, key.v);
        const float dx = mouse.x - at.x;
        const float dy = mouse.y - at.y;
        if (hovered && dx * dx + dy * dy <= 49.f)
        {
            under = i;
        }
        draw->AddCircleFilled(at, 4.5f, i == selected ? IM_COL32(255, 255, 255, 255) : IM_COL32(240, 200, 90, 255));
        draw->AddCircle(at, 4.5f, IM_COL32(20, 20, 20, 255));
    }
    const auto fromScreen = [&](mh::AnimCurve::Key& key) {
        key.t = std::max(0.f, std::min(1.f, (mouse.x - origin.x) / size.x));
        key.v = low + (1.f - (mouse.y - origin.y) / size.y) * (high - low);
    };
    if (hovered && ImGui::IsMouseClicked(ImGuiMouseButton_Left) && under >= 0)
    {
        selected = under;
        dragged = under;
    }
    else if (hovered && under < 0 &&
             (ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left) || ImGui::IsMouseClicked(ImGuiMouseButton_Right)))
    {
        // Where the mouse is, so the curve bends to the click and the new key is seen.
        mh::AnimCurve::Key key;
        fromScreen(key);
        // The new key goes on as the one before it does.
        for (const mh::AnimCurve::Key& existing : curve.keys)
        {
            if (existing.t <= key.t)
            {
                key.interp = existing.interp;
            }
        }
        curve.keys.push_back(key);
        curve.sortKeys();
        for (int i = 0; i < static_cast<int>(curve.keys.size()); ++i)
        {
            if (curve.keys[static_cast<std::size_t>(i)].t == key.t)
            {
                selected = i;
            }
        }
        dragged = -1;
    }
    else if (hovered && ImGui::IsMouseClicked(ImGuiMouseButton_Right) && under >= 0 && curve.keys.size() > 1)
    {
        curve.keys.erase(curve.keys.begin() + under);
        selected = std::max(0, std::min(selected, static_cast<int>(curve.keys.size()) - 1));
        dragged = -1;
    }
    if (!active)
    {
        dragged = -1;
    }
    else if (dragged >= 0 && dragged < static_cast<int>(curve.keys.size()) && ImGui::IsMouseDragging(ImGuiMouseButton_Left, 1.f))
    {
        // A key stays between its neighbours, so dragging never reorders them.
        mh::AnimCurve::Key& key = curve.keys[static_cast<std::size_t>(dragged)];
        const float before = dragged > 0 ? curve.keys[static_cast<std::size_t>(dragged) - 1].t : 0.f;
        const float after =
            dragged + 1 < static_cast<int>(curve.keys.size()) ? curve.keys[static_cast<std::size_t>(dragged) + 1].t : 1.f;
        fromScreen(key);
        key.t = std::max(before, std::min(after, key.t));
    }
    if (hovered && under < 0 && !active)
    {
        ImGui::SetTooltip(
            "Drag a key to move it. Double-click or right-click here to add one. Right-click a key to remove it.");
    }
    storage->SetInt(selectedId, selected);
    storage->SetInt(draggedId, dragged);

    if (ImGui::SmallButton("Add key"))
    {
        // In the middle of the widest gap, on the curve.
        float from = 0.f;
        float gap = curve.keys.front().t;
        mh::CurveInterp interp = curve.keys.front().interp;
        for (std::size_t i = 0; i < curve.keys.size(); ++i)
        {
            const float next = i + 1 < curve.keys.size() ? curve.keys[i + 1].t : 1.f;
            if (next - curve.keys[i].t > gap)
            {
                gap = next - curve.keys[i].t;
                from = curve.keys[i].t;
                interp = curve.keys[i].interp;
            }
        }
        mh::AnimCurve::Key added;
        added.t = from + gap * 0.5f;
        added.v = curve.evaluate(added.t);
        added.interp = interp;
        curve.keys.push_back(added);
        curve.sortKeys();
        for (int i = 0; i < static_cast<int>(curve.keys.size()); ++i)
        {
            if (curve.keys[static_cast<std::size_t>(i)].t == added.t)
            {
                selected = i;
            }
        }
        storage->SetInt(selectedId, selected);
    }
    ImGui::SameLine();
    ImGui::BeginDisabled(curve.keys.size() <= 1);
    if (ImGui::SmallButton("Remove key"))
    {
        curve.keys.erase(curve.keys.begin() + selected);
        selected = std::max(0, std::min(selected, static_cast<int>(curve.keys.size()) - 1));
        storage->SetInt(selectedId, selected);
    }
    ImGui::EndDisabled();
    ImGui::SameLine();
    ImGui::TextDisabled("key %d of %d", selected + 1, static_cast<int>(curve.keys.size()));
    mh::AnimCurve::Key& key = curve.keys[static_cast<std::size_t>(selected)];
    ImGui::SetNextItemWidth(70.f);
    ImGui::DragFloat("t", &key.t, 0.005f, 0.f, 1.f);
    ImGui::SameLine();
    ImGui::SetNextItemWidth(80.f);
    ImGui::DragFloat("v", &key.v, 0.01f);
    ImGui::SameLine();
    ImGui::SetNextItemWidth(140.f);
    if (ImGui::BeginCombo("to next", mh::curveInterpName(key.interp)))
    {
        for (int i = 0; i < static_cast<int>(mh::CurveInterp::Count); ++i)
        {
            const mh::CurveInterp interp = static_cast<mh::CurveInterp>(i);
            if (ImGui::Selectable(mh::curveInterpName(interp), interp == key.interp))
            {
                key.interp = interp;
            }
        }
        ImGui::EndCombo();
    }
    // The slopes matter where a Smooth segment touches this key: its own, or the one before.
    const bool smoothBefore =
        selected > 0 && curve.keys[static_cast<std::size_t>(selected) - 1].interp == mh::CurveInterp::Smooth;
    if (key.interp == mh::CurveInterp::Smooth || smoothBefore)
    {
        if (ImGui::Checkbox("Auto slope", &key.autoTangent) && !key.autoTangent)
        {
            // Start the handles from what the automatic slope was.
            key.inTangent = key.outTangent = curve.autoSlope(static_cast<std::size_t>(selected));
        }
        if (!key.autoTangent)
        {
            ImGui::SameLine();
            ImGui::SetNextItemWidth(80.f);
            ImGui::DragFloat("in", &key.inTangent, 0.02f);
            ImGui::SameLine();
            ImGui::SetNextItemWidth(80.f);
            ImGui::DragFloat("out", &key.outTangent, 0.02f);
        }
    }
    // Typing a t past a neighbour reorders; follow the key.
    const float keptT = key.t;
    const float keptV = key.v;
    curve.sortKeys();
    for (int i = 0; i < static_cast<int>(curve.keys.size()); ++i)
    {
        if (curve.keys[static_cast<std::size_t>(i)].t == keptT && curve.keys[static_cast<std::size_t>(i)].v == keptV)
        {
            storage->SetInt(selectedId, i);
            break;
        }
    }
    ImGui::PopID();
}

} // namespace

void Editor::drawParticleInspector(mh::ParticleEmitter& emitter)
{
    const mh::EmissionShape shapeKind = emitter.emissionShape();
    const bool radialVelocity =
        shapeKind == mh::EmissionShape::Sphere || shapeKind == mh::EmissionShape::Box;
    const bool showAim = !radialVelocity; // Point + Cone
    const bool showSpread = shapeKind == mh::EmissionShape::Point;

    auto drawMinMaxRow = [](const char* label, float* minValue, float* maxValue, float speed, float vMin,
                            float vMax, auto&& setMin, auto&& setMax) {
        ImGui::PushID(label);
        ImGui::AlignTextToFramePadding();
        ImGui::TextUnformatted(label);
        ImGui::SameLine();
        ImGui::SetNextItemWidth(80.f);
        if (ImGui::DragFloat("##min", minValue, speed, vMin, vMax))
        {
            setMin(*minValue);
        }
        ImGui::SameLine();
        ImGui::TextUnformatted("|");
        ImGui::SameLine();
        ImGui::SetNextItemWidth(80.f);
        if (ImGui::DragFloat("##max", maxValue, speed, vMin, vMax))
        {
            setMax(*maxValue);
        }
        ImGui::PopID();
    };

    // Whether an edit of a curve changed anything, for the modules kept by value.
    const auto sameFloatCurve = [](const mh::FloatCurve& a, const mh::FloatCurve& b) {
        const auto sameKeys = [](const mh::AnimCurve& p, const mh::AnimCurve& q) {
            if (p.keys.size() != q.keys.size())
            {
                return false;
            }
            for (std::size_t i = 0; i < p.keys.size(); ++i)
            {
                const mh::AnimCurve::Key& k = p.keys[i];
                const mh::AnimCurve::Key& l = q.keys[i];
                if (k.t != l.t || k.v != l.v || k.interp != l.interp || k.inTangent != l.inTangent ||
                    k.outTangent != l.outTangent || k.autoTangent != l.autoTangent)
                {
                    return false;
                }
            }
            return true;
        };
        return a.mode == b.mode && a.constant == b.constant && a.constantMax == b.constantMax &&
               sameKeys(a.curve, b.curve) && sameKeys(a.curveMax, b.curveMax);
    };
    auto drawFloatCurveEditor = [](mh::FloatCurve& curve, float previewMin, float previewMax) {
        int mode = static_cast<int>(curve.mode);
        const char* modes[] = {"Constant", "Curve", "Random between two constants", "Random between two curves"};
        if (ImGui::Combo("Mode", &mode, modes, 4))
        {
            const bool wasRandom = curve.random();
            curve.mode = static_cast<mh::CurveMode>(mode);
            if (!wasRandom && curve.random())
            {
                // The second end starts on the first: nothing changes until it is moved.
                curve.constantMax = curve.constant;
                if (curve.curveMax.keys.empty())
                {
                    curve.curveMax = curve.curve;
                }
            }
        }
        switch (curve.mode)
        {
        case mh::CurveMode::Constant:
            ImGui::DragFloat("Constant", &curve.constant, 0.01f, previewMin, previewMax);
            break;
        case mh::CurveMode::RandomConstants:
            ImGui::DragFloat("From", &curve.constant, 0.01f, previewMin, previewMax);
            ImGui::DragFloat("To", &curve.constantMax, 0.01f, previewMin, previewMax);
            break;
        case mh::CurveMode::Curve:
            drawAnimCurveEditor("curve", curve.curve, nullptr);
            break;
        case mh::CurveMode::RandomCurves:
            ImGui::TextDisabled("Each particle takes a curve between these two.");
            drawAnimCurveEditor("curve", curve.curve, &curve.curveMax);
            drawAnimCurveEditor("curveMax", curve.curveMax, &curve.curve);
            break;
        }
    };

    auto drawColorGradientEditor = [](mh::ColorGradient& gradient) {
        if (gradient.keys.empty())
        {
            gradient.keys.push_back({0.f, {1.f, 1.f, 1.f}});
            gradient.keys.push_back({1.f, {1.f, 1.f, 1.f}});
        }
        int removeIndex = -1;
        for (int i = 0; i < static_cast<int>(gradient.keys.size()); ++i)
        {
            ImGui::PushID(i);
            float t = gradient.keys[static_cast<std::size_t>(i)].t;
            float rgb[4] = {
                gradient.keys[static_cast<std::size_t>(i)].rgb.x,
                gradient.keys[static_cast<std::size_t>(i)].rgb.y,
                gradient.keys[static_cast<std::size_t>(i)].rgb.z,
                gradient.keys[static_cast<std::size_t>(i)].a};
            ImGui::SetNextItemWidth(70.f);
            if (ImGui::DragFloat("t", &t, 0.01f, 0.f, 1.f))
            {
                gradient.keys[static_cast<std::size_t>(i)].t = t;
            }
            ImGui::SameLine();
            // The alpha of a key multiplies the particle's alpha, with Alpha over Lifetime.
            if (ImGui::ColorEdit4("##rgb", rgb, ImGuiColorEditFlags_AlphaBar | ImGuiColorEditFlags_AlphaPreviewHalf))
            {
                gradient.keys[static_cast<std::size_t>(i)].rgb = {rgb[0], rgb[1], rgb[2]};
                gradient.keys[static_cast<std::size_t>(i)].a = rgb[3];
            }
            ImGui::SameLine();
            if (ImGui::SmallButton("X") && gradient.keys.size() > 1)
            {
                removeIndex = i;
            }
            ImGui::PopID();
        }
        if (removeIndex >= 0)
        {
            gradient.keys.erase(gradient.keys.begin() + removeIndex);
        }
        if (ImGui::Button("Add key"))
        {
            mh::ColorGradient::Key key;
            key.t = gradient.keys.empty() ? 0.f : std::min(1.f, gradient.keys.back().t + 0.1f);
            key.rgb = gradient.keys.empty() ? mh::vector3{1.f, 1.f, 1.f} : gradient.keys.back().rgb;
            gradient.keys.push_back(key);
        }
        gradient.sortKeys();
    };

    if (ImGui::CollapsingHeader("Main", ImGuiTreeNodeFlags_DefaultOpen))
    {
        bool playing = emitter.playing();
        if (ImGui::Checkbox("Playing", &playing))
        {
            emitter.setPlaying(playing);
        }
        ImGui::SameLine();
        if (ImGui::Button("Restart"))
        {
            emitter.restart();
        }
        ImGui::SameLine();
        {
            // Transient tool count (not serialized).
            static int s_emitOnceCount = 8;
            if (ImGui::Button("Emit once"))
            {
                // Auto: reseed-as-play so each click is a fresh stream.
                // Off: keep the Random Seed stream (emitBurst seeds once if needed).
                if (emitter.autoRandomSeed())
                {
                    emitter.reseedFromPolicy();
                }
                emitter.emitBurst(std::max(0, s_emitOnceCount));
            }
            if (ImGui::IsItemHovered())
            {
                ImGui::SetTooltip(
                    "Emit a burst now. Auto Random Seed reseeds first (each click differs). "
                    "Turn Auto off to keep one deterministic stream from Random Seed.");
            }
            ImGui::SameLine();
            ImGui::SetNextItemWidth(80.f);
            ImGui::DragInt("##emitOnceCount", &s_emitOnceCount, 1, 0, mh::ParticleEmitter::kMaxParticles);
            if (ImGui::IsItemHovered())
            {
                ImGui::SetTooltip("Emit once particle count (editor tool; not saved).");
            }
        }

        {
            // Looking at the effect: hold it as it is, go on a frame at a time, or slower.
            bool paused = emitter.paused();
            if (ImGui::Checkbox("Paused", &paused))
            {
                emitter.setPaused(paused);
            }
            if (ImGui::IsItemHovered())
            {
                ImGui::SetTooltip("Holds the particles as they are, still drawn. Not saved.");
            }
            ImGui::SameLine();
            ImGui::BeginDisabled(!paused);
            if (ImGui::Button("Step"))
            {
                emitter.stepPaused(1.f / 30.f);
            }
            ImGui::SameLine();
            if (ImGui::Button("Step x10"))
            {
                // One update takes at most 0.1 s; the rest is kept and done on the next ones.
                emitter.stepPaused(1.f / 3.f);
            }
            ImGui::EndDisabled();
            ImGui::SameLine();
            ImGui::TextDisabled("%d alive", emitter.particleCount());
            float speed = emitter.simulationSpeed();
            if (ImGui::DragFloat("Simulation Speed", &speed, 0.01f, 0.f, 10.f))
            {
                emitter.setSimulationSpeed(speed);
            }
            bool allPaused = scene().particlesPaused();
            if (ImGui::Checkbox("Pause all emitters", &allPaused))
            {
                scene().setParticlesPaused(allPaused);
            }
            ImGui::SameLine();
            bool allHidden = scene().particlesHidden();
            if (ImGui::Checkbox("Hide all emitters", &allHidden))
            {
                scene().setParticlesHidden(allHidden);
            }
            if (ImGui::IsItemHovered())
            {
                ImGui::SetTooltip("For working on the scene. Also in the View menu. Not saved.");
            }
        }

        {
            mh::vector3 low = emitter.velocityRangeMin();
            mh::vector3 high = emitter.velocityRangeMax();
            bool moved = ImGui::DragFloat3("Velocity Range Min", &low.x, 0.05f);
            if (ImGui::IsItemHovered())
            {
                ImGui::SetTooltip(
                    "A launch velocity of its own, whatever the shape: each particle adds one drawn between Min and "
                    "Max, axis by axis, in the node's space (m/s). With Speed at 0 it is the whole launch. Off at zero.");
            }
            moved |= ImGui::DragFloat3("Velocity Range Max", &high.x, 0.05f);
            if (moved)
            {
                emitter.setVelocityRange(low, high);
            }
        }
        {
            mh::vector3 low = emitter.accelerationRangeMin();
            mh::vector3 high = emitter.accelerationRangeMax();
            bool moved = ImGui::DragFloat3("Acceleration Range Min", &low.x, 0.05f);
            if (ImGui::IsItemHovered())
            {
                ImGui::SetTooltip(
                    "An acceleration of its own for each particle: one drawn between Min and Max, axis by axis, in "
                    "the node's space (m/s2). A force field pushes them all alike; this is each one's. Off at zero.");
            }
            moved |= ImGui::DragFloat3("Acceleration Range Max", &high.x, 0.05f);
            if (moved)
            {
                emitter.setAccelerationRange(low, high);
            }
        }
        float startDelay = emitter.startDelay();
        if (ImGui::DragFloat("Start Delay", &startDelay, 0.01f, 0.f, 600.f))
        {
            emitter.setStartDelay(startDelay);
        }
        if (ImGui::IsItemHovered())
        {
            ImGui::SetTooltip("Seconds from play to the first particle. Restart to see it.");
        }
        int playMode = (emitter.playMode() == mh::ParticlePlayMode::Once) ? 1 : 0;
        const char* playModeItems[] = {"Loop", "Once"};
        if (ImGui::Combo("Play Mode", &playMode, playModeItems, 2))
        {
            emitter.setPlayMode(playMode == 1 ? mh::ParticlePlayMode::Once : mh::ParticlePlayMode::Loop);
        }
        float duration = emitter.duration();
        if (ImGui::DragFloat("Duration", &duration, 0.05f, 0.f, 600.f))
        {
            emitter.setDuration(duration);
        }
        if (ImGui::IsItemHovered())
        {
            ImGui::SetTooltip(
                "Emission window (seconds). Loop + 0 = infinite. Once clamps to >= 0.01.");
        }

        bool autoRandomSeed = emitter.autoRandomSeed();
        if (ImGui::Checkbox("Auto Random Seed", &autoRandomSeed))
        {
            emitter.setAutoRandomSeed(autoRandomSeed);
        }
        if (ImGui::IsItemHovered())
        {
            ImGui::SetTooltip(
                "On: Play, Restart, spawn, and Emit once pick a new seed. "
                "Off: Random Seed is deterministic across Restart. "
                "Timed bursts stay on one stream per play.");
        }
        std::uint32_t randomSeed = emitter.randomSeed();
        if (ImGui::InputScalar("Random Seed", ImGuiDataType_U32, &randomSeed))
        {
            emitter.setRandomSeed(randomSeed);
        }
        if (ImGui::IsItemHovered())
        {
            ImGui::SetTooltip("Used when Auto Random Seed is off. 0 is treated as 1.");
        }

        bool localSpace = emitter.localSpace();
        if (ImGui::Checkbox("Local space", &localSpace))
        {
            // setLocalSpace clears live particles (keeps playing) when the value changes.
            emitter.setLocalSpace(localSpace);
        }

        float lifeMin = emitter.lifetimeMin();
        float lifeMax = emitter.lifetimeMax();
        drawMinMaxRow(
            "Lifetime",
            &lifeMin,
            &lifeMax,
            0.05f,
            0.05f,
            20.f,
            [&](float v) { emitter.setLifetimeMin(v); },
            [&](float v) { emitter.setLifetimeMax(v); });

        float rotationMin = emitter.rotationMin();
        float rotationMax = emitter.rotationMax();
        drawMinMaxRow(
            "Initial Rotation",
            &rotationMin,
            &rotationMax,
            1.f,
            -360.f,
            360.f,
            [&](float v) { emitter.setRotationMin(v); },
            [&](float v) { emitter.setRotationMax(v); });
        if (ImGui::IsItemHovered())
        {
            ImGui::SetTooltip(
                "Degrees. Each particle picks a random angle between the two values. "
                "Rotation over Lifetime spins from there.");
        }

        bool immortal = emitter.immortal();
        if (ImGui::Checkbox("Immortal", &immortal))
        {
            emitter.setImmortal(immortal);
        }
        if (ImGui::IsItemHovered())
        {
            ImGui::SetTooltip(
                "Particles are not removed when their life ends: they stay as they were at its end. A kill rule, "
                "dying with the parent's particle or Restart removes them.");
        }
        int maxParticles = emitter.maxParticles();
        if (ImGui::DragInt("Max particles", &maxParticles, 1, 1, mh::ParticleEmitter::kMaxParticles))
        {
            emitter.setMaxParticles(maxParticles);
        }
    }

    if (ImGui::CollapsingHeader("Physics"))
    {
        const bool prefabMode = emitter.renderMode() == mh::ParticleRenderMode::Prefab;
        if (prefabMode)
        {
            ImGui::TextDisabled("Prefab mode uses the prefab's collider. These controls stay off.");
            ImGui::BeginDisabled();
        }
        bool gravityEnabled = emitter.gravityEnabled();
        if (ImGui::Checkbox("Gravity", &gravityEnabled))
        {
            emitter.setGravityEnabled(gravityEnabled);
        }
        if (emitter.gravityEnabled())
        {
            float gravity = emitter.gravity();
            if (ImGui::DragFloat("Gravity strength", &gravity, 0.05f, -20.f, 20.f))
            {
                emitter.setGravity(gravity);
            }
            if (ImGui::IsItemHovered() && emitter.collide())
            {
                ImGui::SetTooltip(
                    "Unused while Use physics is on. Those particles use scene gravity.");
            }
        }

        bool collide = emitter.collide();
        if (ImGui::Checkbox("Use physics", &collide))
        {
            emitter.setCollide(collide);
        }
        if (ImGui::IsItemHovered())
        {
            ImGui::SetTooltip(
                "Add scene gravity to the launch velocity and collide with the physics world. "
                "Particles stay alive. Direction and Speed are the launch; gravity comes after. "
                "Scene gravity is (0, -9.81, 0): a launch of 1.8 m/s only rises about 0.16 m.");
        }

        float dampen = emitter.dampen();
        if (ImGui::DragFloat("Dampen", &dampen, 0.01f, 0.f, 1.f))
        {
            emitter.setDampen(dampen);
        }
        if (ImGui::IsItemHovered())
        {
            ImGui::SetTooltip(
                "Fraction of speed lost on impact. 0 keeps it, 1 stops. Used while Use physics is on.");
        }

        float bounce = emitter.bounce();
        if (ImGui::DragFloat("Bounce", &bounce, 0.01f, 0.f, 1.f))
        {
            emitter.setBounce(bounce);
        }
        if (ImGui::IsItemHovered())
        {
            ImGui::SetTooltip(
                "How much of the speed into the surface comes back along the normal. "
                "0 slides along the ground, 1 reflects. Smoke and vapor want Bounce and Dampen near 0. "
                "The collider's friction and restitution are not used.");
        }

        bool dieOnCollision = emitter.dieOnCollision();
        if (ImGui::Checkbox("Die on collision", &dieOnCollision))
        {
            emitter.setDieOnCollision(dieOnCollision);
        }
        if (ImGui::IsItemHovered())
        {
            ImGui::SetTooltip(
                "A particle dies where it first touches something: a raindrop. Used while Use physics is on. "
                "The Death sub-emitter fires there, and so does an emitter fed by these particles when they die.");
        }
        if (prefabMode)
        {
            ImGui::EndDisabled();
        }
    }

    if (ImGui::CollapsingHeader("Emission", ImGuiTreeNodeFlags_DefaultOpen))
    {
        float rate = emitter.rate();
        if (ImGui::DragFloat("Rate", &rate, 0.5f, 0.f, 500.f))
        {
            emitter.setRate(rate);
        }
        ImGui::TextUnformatted("Bursts");
        ImGui::TextDisabled("Empty = no auto burst. Restart / Playing on re-arms all entries.");
        {
            std::vector<mh::ParticleEmitter::Burst> bursts = emitter.bursts();
            bool changed = false;
            int removeIndex = -1;
            for (int i = 0; i < static_cast<int>(bursts.size()); ++i)
            {
                ImGui::PushID(i);
                mh::ParticleEmitter::Burst& row = bursts[static_cast<std::size_t>(i)];
                ImGui::SetNextItemWidth(70.f);
                if (ImGui::DragFloat("time", &row.time, 0.05f, 0.f, 120.f))
                {
                    changed = true;
                }
                ImGui::SameLine();
                ImGui::SetNextItemWidth(50.f);
                if (ImGui::DragInt("##countMin", &row.countMin, 1, 0, mh::ParticleEmitter::kMaxParticles))
                {
                    row.countMax = std::max(row.countMax, row.countMin);
                    changed = true;
                }
                ImGui::SameLine();
                ImGui::SetNextItemWidth(50.f);
                if (ImGui::DragInt("count##countMax", &row.countMax, 1, 0, mh::ParticleEmitter::kMaxParticles))
                {
                    row.countMin = std::min(row.countMax, row.countMin);
                    changed = true;
                }
                if (ImGui::IsItemHovered())
                {
                    ImGui::SetTooltip("Each cycle draws a count between these two, both included.");
                }
                ImGui::SameLine();
                if (ImGui::SmallButton("X"))
                {
                    removeIndex = i;
                }
                ImGui::Indent();
                ImGui::SetNextItemWidth(50.f);
                if (ImGui::DragInt("cycles", &row.cycles, 0.1f, 0, 1000))
                {
                    changed = true;
                }
                if (ImGui::IsItemHovered())
                {
                    ImGui::SetTooltip("0 repeats while playing.");
                }
                ImGui::SameLine();
                ImGui::SetNextItemWidth(60.f);
                if (ImGui::DragFloat("interval", &row.interval, 0.01f, 0.001f, 60.f))
                {
                    changed = true;
                }
                ImGui::SameLine();
                ImGui::SetNextItemWidth(50.f);
                if (ImGui::DragFloat("probability", &row.probability, 0.01f, 0.f, 1.f))
                {
                    changed = true;
                }
                ImGui::Unindent();
                ImGui::PopID();
            }
            if (removeIndex >= 0)
            {
                bursts.erase(bursts.begin() + removeIndex);
                changed = true;
            }
            if (ImGui::Button("Add burst"))
            {
                mh::ParticleEmitter::Burst row;
                if (!bursts.empty())
                {
                    row = bursts.back();
                }
                else
                {
                    row.countMin = 8;
                    row.countMax = 8;
                }
                bursts.push_back(row);
                changed = true;
            }
            if (changed)
            {
                emitter.setBursts(std::move(bursts));
            }
        }
    }

    if (ImGui::CollapsingHeader("Shape", ImGuiTreeNodeFlags_DefaultOpen))
    {
        int shape = 0;
        if (emitter.emissionShape() == mh::EmissionShape::Sphere)
        {
            shape = 1;
        }
        else if (emitter.emissionShape() == mh::EmissionShape::Box)
        {
            shape = 2;
        }
        else if (emitter.emissionShape() == mh::EmissionShape::Cone)
        {
            shape = 3;
        }
        else if (emitter.emissionShape() == mh::EmissionShape::Circle)
        {
            shape = 4;
        }
        else if (emitter.emissionShape() == mh::EmissionShape::Line)
        {
            shape = 5;
        }
        const char* shapes[] = {"Point", "Sphere", "Box", "Cone", "Circle", "Line"};
        if (emitter.emissionShape() == mh::EmissionShape::Line)
        {
            float lineLength = emitter.lineLength();
            if (ImGui::DragFloat("Line length", &lineLength, 0.02f, 0.f, 1000.f))
            {
                emitter.setLineLength(lineLength);
            }
            if (ImGui::IsItemHovered())
            {
                ImGui::SetTooltip("Along the node's X, centred on it. The launch is the velocity, as for Point.");
            }
        }
        if (ImGui::Combo("Emission shape", &shape, shapes, 6))
        {
            if (shape == 5)
            {
                emitter.setEmissionShape(mh::EmissionShape::Line);
            }
            else
            if (shape == 1)
            {
                emitter.setEmissionShape(mh::EmissionShape::Sphere);
            }
            else if (shape == 2)
            {
                emitter.setEmissionShape(mh::EmissionShape::Box);
            }
            else if (shape == 3)
            {
                emitter.setEmissionShape(mh::EmissionShape::Cone);
            }
            else if (shape == 4)
            {
                emitter.setEmissionShape(mh::EmissionShape::Circle);
            }
            else
            {
                emitter.setEmissionShape(mh::EmissionShape::Point);
            }
        }
        if (emitter.emissionShape() == mh::EmissionShape::Sphere)
        {
            float radius = emitter.sphereRadius();
            if (ImGui::DragFloat("Sphere radius", &radius, 0.01f, 0.f, 50.f))
            {
                emitter.setSphereRadius(radius);
            }
            ImGui::TextDisabled("Velocity is radial from shape center.");
        }
        else if (emitter.emissionShape() == mh::EmissionShape::Box)
        {
            mh::vector3 extents = emitter.boxExtents();
            float ext[3] = {extents.x, extents.y, extents.z};
            if (ImGui::DragFloat3("Box extents", ext, 0.01f, 0.f, 50.f))
            {
                emitter.setBoxExtents({ext[0], ext[1], ext[2]});
            }
            ImGui::TextDisabled("Velocity is radial from shape center.");
        }
        else if (emitter.emissionShape() == mh::EmissionShape::Cone)
        {
            float angle = emitter.coneAngleDeg();
            if (ImGui::DragFloat("Cone angle (deg) - velocity fan", &angle, 0.25f, 0.f, 89.f))
            {
                emitter.setConeAngleDeg(angle);
            }
            float coneRadius = emitter.coneRadius();
            if (ImGui::DragFloat("Cone base radius", &coneRadius, 0.01f, 0.f, 50.f))
            {
                emitter.setConeRadius(coneRadius);
            }
            float coneLength = emitter.coneLength();
            if (ImGui::DragFloat("Cone length", &coneLength, 0.01f, 0.f, 50.f))
            {
                emitter.setConeLength(coneLength);
            }
            ImGui::TextDisabled("Base radius 0 uses length * tan(angle).");
        }
        else if (emitter.emissionShape() == mh::EmissionShape::Circle)
        {
            float radius = emitter.circleRadius();
            if (ImGui::DragFloat("Circle radius", &radius, 0.01f, 0.f, 50.f))
            {
                emitter.setCircleRadius(radius);
            }
            float thickness = emitter.radiusThickness();
            if (ImGui::DragFloat("Radius thickness", &thickness, 0.01f, 0.f, 1.f))
            {
                emitter.setRadiusThickness(thickness);
            }
            if (ImGui::IsItemHovered())
            {
                ImGui::SetTooltip("0 spawns on the rim only. 1 fills the disc.");
            }
            float arc = emitter.arcDeg();
            if (ImGui::DragFloat("Arc (deg)", &arc, 1.f, 0.f, 360.f))
            {
                emitter.setArcDeg(arc);
            }
            int arcMode = static_cast<int>(emitter.arcMode());
            const char* arcModes[] = {"Random", "Loop", "PingPong", "Step"};
            if (ImGui::Combo("Arc mode", &arcMode, arcModes, 4))
            {
                emitter.setArcMode(static_cast<mh::CircleArcMode>(arcMode));
            }
            if (emitter.arcMode() == mh::CircleArcMode::Step)
            {
                int arcSteps = emitter.arcSteps();
                if (ImGui::DragInt("Arc steps", &arcSteps, 1, -4096, 4096))
                {
                    emitter.setArcSteps(arcSteps);
                }
                if (ImGui::IsItemHovered())
                {
                    ImGui::SetTooltip("Each particle takes the next of this many equal steps of the arc. Negative walks it backwards.");
                }
            }
            else if (emitter.arcMode() != mh::CircleArcMode::Random)
            {
                float arcSpeed = emitter.arcSpeed();
                if (ImGui::DragFloat("Arc speed", &arcSpeed, 0.05f, -20.f, 20.f))
                {
                    emitter.setArcSpeed(arcSpeed);
                }
                if (ImGui::IsItemHovered())
                {
                    ImGui::SetTooltip("Sweeps of the arc per second of emitter time.");
                }
            }
            ImGui::TextDisabled(
                "Node-local XY plane, from +X toward +Y. Velocity is radial from the center.\n"
                "Rotate the node -90 on X to lay it on the ground.");
        }
    }

    if (ImGui::CollapsingHeader("Velocity", ImGuiTreeNodeFlags_DefaultOpen))
    {
        mh::vector3 velocity = emitter.velocity();
        float vel[3] = {velocity.x, velocity.y, velocity.z};
        if (!showAim)
        {
            ImGui::BeginDisabled();
        }
        if (ImGui::DragFloat3("Initial velocity", vel, 0.05f))
        {
            const mh::vector3 value{vel[0], vel[1], vel[2]};
            emitter.setVelocity(value);
            // A longer vector is the launch speed when Speed is a single value.
            // Speed 0 is raised too, so typing (0, 12, 0) actually leaves at 12 m/s.
            if (showAim && std::fabs(emitter.speedMin() - emitter.speedMax()) <= 1.0e-4f)
            {
                const float len = value.length();
                if (len > emitter.speedMax())
                {
                    emitter.setSpeedMin(len);
                    emitter.setSpeedMax(len);
                }
            }
        }
        if (showAim)
        {
            ImGui::TextDisabled(
                "Local m/s. +Y is up. If this is longer than Speed and min equals max, "
                "the length is the launch. Speed 0 stays stopped until you edit this.");
        }
        else
        {
            ImGui::TextDisabled("Sphere/Box use radial velocity from spawn offset (Direction unused).");
        }
        if (!showAim)
        {
            ImGui::EndDisabled();
        }

        float speedMin = emitter.speedMin();
        float speedMax = emitter.speedMax();
        auto followLaunchSpeed = [&]() {
            if (!showAim)
            {
                return;
            }
            const float lo = emitter.speedMin();
            const float hi = emitter.speedMax();
            if (std::fabs(lo - hi) > 1.0e-4f || lo <= 1.0e-4f)
            {
                return;
            }
            mh::vector3 aim = emitter.velocity();
            const float len = aim.length();
            if (len > lo + 1.0e-3f)
            {
                emitter.setVelocity(aim * (lo / len));
            }
        };
        drawMinMaxRow(
            "Speed",
            &speedMin,
            &speedMax,
            0.05f,
            0.f,
            100.f,
            [&](float v) {
                emitter.setSpeedMin(v);
                followLaunchSpeed();
            },
            [&](float v) {
                emitter.setSpeedMax(v);
                followLaunchSpeed();
            });

        if (showSpread)
        {
            float spread = emitter.spread();
            if (ImGui::DragFloat("Spread", &spread, 0.05f, 0.f, 10.f))
            {
                emitter.setSpread(spread);
            }
            ImGui::TextDisabled("Anisotropic velocity noise (Y * 0.35).");
        }
        else if (shapeKind == mh::EmissionShape::Cone)
        {
            ImGui::TextDisabled("Cone uses angle for direction (not Spread).");
        }
        else
        {
            ImGui::BeginDisabled();
            float spread = emitter.spread();
            ImGui::DragFloat("Spread", &spread, 0.05f, 0.f, 10.f);
            ImGui::TextDisabled("Spread unused for Sphere/Box radial emit.");
            ImGui::EndDisabled();
        }
    }

    if (ImGui::CollapsingHeader("Color & Size", ImGuiTreeNodeFlags_DefaultOpen))
    {
        float sizeMin = emitter.sizeMin();
        float sizeMax = emitter.sizeMax();
        drawMinMaxRow(
            "Size",
            &sizeMin,
            &sizeMax,
            0.01f,
            0.f,
            5.f,
            [&](float v) { emitter.setSizeMin(v); },
            [&](float v) { emitter.setSizeMax(v); });
        bool size3D = emitter.size3D();
        if (ImGui::Checkbox("3D start size", &size3D))
        {
            if (size3D && !emitter.size3D())
            {
                emitter.setSize3DMin({emitter.sizeMin(), emitter.sizeMin(), emitter.sizeMin()});
                emitter.setSize3DMax({emitter.sizeMax(), emitter.sizeMax(), emitter.sizeMax()});
            }
            emitter.setSize3D(size3D);
        }
        if (emitter.size3D())
        {
            mh::vector3 lo = emitter.size3DMin();
            mh::vector3 hi = emitter.size3DMax();
            float loXyz[3] = {lo.x, lo.y, lo.z};
            float hiXyz[3] = {hi.x, hi.y, hi.z};
            if (ImGui::DragFloat3("Size min", loXyz, 0.01f, 0.f, 50.f))
            {
                emitter.setSize3DMin({loXyz[0], loXyz[1], loXyz[2]});
            }
            if (ImGui::DragFloat3("Size max", hiXyz, 0.01f, 0.f, 50.f))
            {
                emitter.setSize3DMax({hiXyz[0], hiXyz[1], hiXyz[2]});
            }
            ImGui::TextDisabled("Per axis. One random pick keeps the aspect. Billboards: X width, Y height.");
        }

        const bool prefabColor = emitter.renderMode() == mh::ParticleRenderMode::Prefab;
        if (prefabColor)
        {
            ImGui::TextDisabled(
                "Prefab mode keeps the prefab's material. Color and alpha stay off. Size still scales it.");
            ImGui::BeginDisabled();
        }
        mh::vector3 color = emitter.color();
        float rgb[3] = {color.x, color.y, color.z};
        if (ImGui::ColorEdit3("Color", rgb))
        {
            emitter.setColor({rgb[0], rgb[1], rgb[2]});
        }
        bool colorRandom = emitter.colorRandom();
        if (ImGui::Checkbox("Random between two colors", &colorRandom))
        {
            if (colorRandom && !emitter.colorRandom())
            {
                emitter.setColorMax(emitter.color());
            }
            emitter.setColorRandom(colorRandom);
        }
        if (colorRandom)
        {
            const mh::vector3 other = emitter.colorMax();
            float otherRgb[3] = {other.x, other.y, other.z};
            if (ImGui::ColorEdit3("Color B", otherRgb))
            {
                emitter.setColorMax({otherRgb[0], otherRgb[1], otherRgb[2]});
            }
        }
        {
            float pivot[2] = {emitter.pivotX(), emitter.pivotY()};
            if (ImGui::DragFloat2("Pivot", pivot, 0.01f, -10.f, 10.f))
            {
                emitter.setPivot(pivot[0], pivot[1]);
            }
            if (ImGui::IsItemHovered())
            {
                ImGui::SetTooltip(
                    "Where the card's centre is from the particle, in card sizes along its width and its height. "
                    "(0, 0.5) stands the card on the particle.");
            }
        }
        {
            float part[4] = {emitter.uvRect()[0], emitter.uvRect()[1], emitter.uvRect()[2], emitter.uvRect()[3]};
            if (ImGui::DragFloat4("Texture part", part, 0.005f, 0.f, 1.f))
            {
                emitter.setUvRect(part[0], part[1], part[2], part[3]);
            }
            if (ImGui::IsItemHovered())
            {
                ImGui::SetTooltip("The part of the texture drawn from: left, top, width, height, in shares of it. 0 0 1 1 is all.");
            }
            mh::ParticleEmitter::CardCorners corners = emitter.corners();
            bool cornersChanged = ImGui::Checkbox("Card corners", &corners.enabled);
            if (ImGui::IsItemHovered())
            {
                ImGui::SetTooltip("Each corner of the card with a place (in card sizes from its centre) and a colour of its own.");
            }
            if (corners.enabled)
            {
                const char* names[] = {"Lower left", "Lower right", "Upper right", "Upper left"};
                for (int c = 0; c < 4; ++c)
                {
                    ImGui::PushID(c);
                    cornersChanged |= ImGui::DragFloat2(names[c], corners.position[c], 0.01f, -10.f, 10.f);
                    cornersChanged |= ImGui::ColorEdit4("##cornerColor", corners.color[c], ImGuiColorEditFlags_AlphaBar);
                    ImGui::PopID();
                }
            }
            if (cornersChanged)
            {
                emitter.setCorners(corners);
            }
        }
        bool alphaRandom = emitter.alphaRandom();
        if (ImGui::Checkbox("Random between two alphas", &alphaRandom))
        {
            if (alphaRandom && !emitter.alphaRandom())
            {
                emitter.setAlphaMax(emitter.alphaStart());
            }
            emitter.setAlphaRandom(alphaRandom);
        }
        if (ImGui::IsItemHovered())
        {
            ImGui::SetTooltip("Each particle is born with an alpha between the start alpha and Alpha B.");
        }
        if (alphaRandom)
        {
            float alphaMax = emitter.alphaMax();
            if (ImGui::SliderFloat("Alpha B", &alphaMax, 0.f, 1.f))
            {
                emitter.setAlphaMax(alphaMax);
            }
        }
        float emission = emitter.emission();
        if (ImGui::DragFloat("Emission", &emission, 0.02f, 0.f, 15.9f))
        {
            emitter.setEmission(emission);
        }
        if (ImGui::IsItemHovered())
        {
            ImGui::SetTooltip("Multiplies the colour. Past 1 the card glows and the bloom takes it.");
        }
        float softDistance = emitter.softDistance();
        if (ImGui::DragFloat("Soft distance", &softDistance, 0.01f, 0.f, 100.f))
        {
            emitter.setSoftDistance(softDistance);
        }
        if (ImGui::IsItemHovered())
        {
            ImGui::SetTooltip(
                "Metres over which a card fades as it nears what is behind it, so it does not end in a line at the "
                "floor or a wall. 0 is off. Particle shader only.");
        }
        float cameraFade[2] = {emitter.cameraFadeNear(), emitter.cameraFadeFar()};
        if (ImGui::DragFloat2("Camera fade near / far", cameraFade, 0.02f, 0.f, 1000.f))
        {
            emitter.setCameraFade(cameraFade[0], cameraFade[1]);
        }
        if (ImGui::IsItemHovered())
        {
            ImGui::SetTooltip(
                "A particle is gone at 'near' metres in front of the camera and whole from 'far' on. Off while far "
                "is not past near.");
        }
        float alphaStart = emitter.alphaStart();
        if (ImGui::DragFloat("Alpha", &alphaStart, 0.01f, 0.f, 1.f))
        {
            emitter.setAlphaStart(alphaStart);
        }
        if (prefabColor)
        {
            ImGui::EndDisabled();
        }
    }

    {
        mh::FloatOverLifetimeModule& module = emitter.sizeOverLifetime();
        ImGui::Checkbox("##sizeOLEnabled", &module.enabled);
        ImGui::SameLine();
        const bool open = ImGui::CollapsingHeader("Size over Lifetime");
        if (open)
        {
            ImGui::PushID("sizeOL");
            bool separate = emitter.sizeSeparateAxes();
            if (ImGui::Checkbox("Separate axes", &separate))
            {
                emitter.setSizeSeparateAxes(separate);
            }
            if (emitter.sizeSeparateAxes())
            {
                ImGui::TextUnformatted("X");
            }
            drawFloatCurveEditor(module.curve, 0.f, 2.f);
            if (emitter.sizeSeparateAxes())
            {
                ImGui::PushID("sizeOLY");
                ImGui::TextUnformatted("Y");
                drawFloatCurveEditor(emitter.sizeOverLifetimeY().curve, 0.f, 2.f);
                ImGui::PopID();
                ImGui::PushID("sizeOLZ");
                ImGui::TextUnformatted("Z");
                drawFloatCurveEditor(emitter.sizeOverLifetimeZ().curve, 0.f, 2.f);
                ImGui::PopID();
            }
            ImGui::TextDisabled("Multiplies start size. Disabled => constant size.");
            ImGui::PopID();
        }
    }
    const bool prefabCurves = emitter.renderMode() == mh::ParticleRenderMode::Prefab;
    if (prefabCurves)
    {
        ImGui::BeginDisabled();
    }
    {
        mh::ColorOverLifetimeModule& module = emitter.colorOverLifetime();
        ImGui::Checkbox("##colorOLEnabled", &module.enabled);
        ImGui::SameLine();
        const bool open = ImGui::CollapsingHeader("Color over Lifetime");
        if (open)
        {
            ImGui::PushID("colorOL");
            drawColorGradientEditor(module.gradient);
            ImGui::TextDisabled("Multiplies start RGB. Alpha is a separate module.");
            ImGui::Checkbox("Random between two gradients", &module.random);
            if (ImGui::IsItemHovered())
            {
                ImGui::SetTooltip("Each particle takes a colour between this gradient and the one below, at a place drawn when it is born.");
            }
            if (module.random)
            {
                ImGui::PushID("max");
                if (module.gradientMax.keys.empty())
                {
                    module.gradientMax = module.gradient;
                }
                drawColorGradientEditor(module.gradientMax);
                ImGui::PopID();
            }
            ImGui::PopID();
        }
    }
    {
        mh::FloatOverLifetimeModule& module = emitter.alphaOverLifetime();
        ImGui::Checkbox("##alphaOLEnabled", &module.enabled);
        ImGui::SameLine();
        const bool open = ImGui::CollapsingHeader("Alpha over Lifetime");
        if (open)
        {
            ImGui::PushID("alphaOL");
            drawFloatCurveEditor(module.curve, 0.f, 1.f);
            ImGui::TextDisabled("Multiplies start alpha. Disabled => constant alpha.");
            ImGui::PopID();
        }
    }
    {
        mh::FloatOverLifetimeModule& module = emitter.velocityOverLifetime();
        ImGui::Checkbox("##velOLEnabled", &module.enabled);
        ImGui::SameLine();
        const bool open = ImGui::CollapsingHeader("Velocity over Lifetime");
        if (open)
        {
            ImGui::PushID("velOL");
            drawFloatCurveEditor(module.curve, 0.f, 2.f);
            ImGui::TextDisabled(
                emitter.collide()
                    ? "Skipped while Use physics is on, so a bounce is not reset. The launch velocity still applies."
                    : "Speed Modifier: |vel| = spawnSpeed * curve(t), then gravity.");
            ImGui::PopID();
        }
    }
    {
        mh::ParticleEmitter::LimitVelocitySettings& limit = emitter.limitVelocity();
        ImGui::Checkbox("##limitVelEnabled", &limit.enabled);
        ImGui::SameLine();
        const bool open = ImGui::CollapsingHeader("Limit Velocity over Lifetime");
        if (open)
        {
            ImGui::PushID("limitVel");
            drawFloatCurveEditor(limit.limit, 0.f, 50.f);
            ImGui::DragFloat("Dampen", &limit.dampen, 0.01f, 0.f, 1.f);
            ImGui::DragFloat("Drag", &limit.drag, 0.01f, 0.f, 50.f);
            limit.dampen = std::max(0.f, std::min(1.f, limit.dampen));
            limit.drag = std::max(0.f, limit.drag);
            ImGui::TextDisabled(
                "Past the speed limit, the velocity moves toward it by Dampen (per 1/30 s).\n"
                "Drag takes v *= 1 - drag * dt. With Velocity over Lifetime on, the dampen does not add up.");
            ImGui::PopID();
        }
    }
    {
        mh::FloatOverLifetimeModule& module = emitter.rotationOverLifetime();
        ImGui::Checkbox("##rotOLEnabled", &module.enabled);
        ImGui::SameLine();
        const bool open = ImGui::CollapsingHeader("Rotation over Lifetime");
        if (open)
        {
            ImGui::PushID("rotOL");
            drawFloatCurveEditor(module.curve, -720.f, 720.f);
            ImGui::TextDisabled(
                "Angular velocity deg/s. Billboard and Mesh spin around Z. Horizontal and Vertical spin around Y.");
            ImGui::PopID();
        }
    }
    {
        mh::ParticleEmitter::Rotation3D turn = emitter.rotation3D();
        bool changed = ImGui::Checkbox("##rot3DEnabled", &turn.enabled);
        ImGui::SameLine();
        if (ImGui::CollapsingHeader("Rotation 3D"))
        {
            ImGui::PushID("rot3D");
            ImGui::TextDisabled("Degrees about X, Y and Z. A Billboard card stops facing the camera and stands");
            ImGui::TextDisabled("in the frame of Render Alignment; a mesh turns in it. Other billboards ignore it.");
            changed |= ImGui::DragFloat3("Start Min", &turn.startMin.x, 1.f);
            changed |= ImGui::DragFloat3("Start Max", &turn.startMax.x, 1.f);
            changed |= ImGui::DragFloat3("Velocity Min (deg/s)", &turn.velocityMin.x, 1.f);
            changed |= ImGui::DragFloat3("Velocity Max (deg/s)", &turn.velocityMax.x, 1.f);
            changed |= ImGui::DragFloat3("Acceleration Min (deg/s2)", &turn.accelerationMin.x, 1.f);
            changed |= ImGui::DragFloat3("Acceleration Max (deg/s2)", &turn.accelerationMax.x, 1.f);
            changed |= ImGui::Checkbox("About one axis", &turn.aboutAxis);
            if (ImGui::IsItemHovered())
            {
                ImGui::SetTooltip(
                    "The turn is about one axis, drawn for each particle between the two below, and its angle is "
                    "the X of everything above.");
            }
            if (turn.aboutAxis)
            {
                changed |= ImGui::DragFloat3("Axis Min", &turn.axisMin.x, 0.01f);
                changed |= ImGui::DragFloat3("Axis Max", &turn.axisMax.x, 0.01f);
            }
            changed |= ImGui::Checkbox("Curves over the life", &turn.curves);
            if (ImGui::IsItemHovered())
            {
                ImGui::SetTooltip("Degrees over the particle's life, added to the start, the velocity and the acceleration.");
            }
            if (turn.curves)
            {
                const char* names[] = {"X", "Y", "Z"};
                mh::FloatCurve* curves[] = {&turn.x, &turn.y, &turn.z};
                for (int axis = 0; axis < 3; ++axis)
                {
                    ImGui::PushID(axis);
                    ImGui::TextUnformatted(names[axis]);
                    const mh::FloatCurve before = *curves[axis];
                    drawFloatCurveEditor(*curves[axis], -360.f, 360.f);
                    changed |= sameFloatCurve(before, *curves[axis]) == false;
                    ImGui::PopID();
                }
            }
            ImGui::PopID();
        }
        if (changed)
        {
            emitter.setRotation3D(turn);
        }
    }
    {
        mh::ParticleEmitter::PositionOverLifetime path = emitter.positionOverLifetime();
        bool changed = ImGui::Checkbox("##posOLEnabled", &path.enabled);
        ImGui::SameLine();
        if (ImGui::CollapsingHeader("Position over Lifetime"))
        {
            ImGui::PushID("posOL");
            ImGui::TextDisabled("Metres in the node's space, added to where the simulation has the particle.");
            const char* names[] = {"X", "Y", "Z"};
            mh::FloatCurve* curves[] = {&path.x, &path.y, &path.z};
            for (int axis = 0; axis < 3; ++axis)
            {
                ImGui::PushID(axis);
                ImGui::TextUnformatted(names[axis]);
                const mh::FloatCurve before = *curves[axis];
                drawFloatCurveEditor(*curves[axis], -5.f, 5.f);
                changed |= sameFloatCurve(before, *curves[axis]) == false;
                ImGui::PopID();
            }
            ImGui::PopID();
        }
        if (changed)
        {
            emitter.setPositionOverLifetime(path);
        }
    }
    if (prefabCurves)
    {
        ImGui::EndDisabled();
    }

    if (ImGui::CollapsingHeader("Renderer", ImGuiTreeNodeFlags_DefaultOpen))
    {
        const mh::ParticleRenderMode renderModes[] = {
            mh::ParticleRenderMode::Billboard,
            mh::ParticleRenderMode::Mesh,
            mh::ParticleRenderMode::None,
            mh::ParticleRenderMode::HorizontalBillboard,
            mh::ParticleRenderMode::VerticalBillboard,
            mh::ParticleRenderMode::Prefab,
            mh::ParticleRenderMode::StretchedBillboard};
        int renderMode = 0;
        for (int i = 0; i < 7; ++i)
        {
            if (renderModes[i] == emitter.renderMode())
            {
                renderMode = i;
            }
        }
        const char* renderModeLabels[] = {
            "Billboard", "Mesh", "None", "Horizontal Billboard", "Vertical Billboard", "Prefab", "Stretched Billboard"};
        if (ImGui::Combo("Render Mode", &renderMode, renderModeLabels, 7))
        {
            emitter.setRenderMode(renderModes[renderMode]);
        }
        if (emitter.renderMode() == mh::ParticleRenderMode::StretchedBillboard)
        {
            float lengthScale = emitter.lengthScale();
            if (ImGui::DragFloat("Length scale", &lengthScale, 0.05f, 0.f, 32.f))
            {
                emitter.setLengthScale(lengthScale);
            }
            float velocityScale = emitter.velocityScale();
            if (ImGui::DragFloat("Speed scale", &velocityScale, 0.005f, 0.f, 4.f))
            {
                emitter.setVelocityScale(velocityScale);
            }
            ImGui::TextDisabled(
                "Length = size * Length scale + speed * Speed scale. Width = size.\n"
                "The texture's U runs along the velocity, its right edge on the particle.");
        }
        if (emitter.renderMode() == mh::ParticleRenderMode::Mesh)
        {
            int alignment = static_cast<int>(emitter.renderAlignment());
            const char* alignments[] = {"Local", "World", "View", "Velocity"};
            if (ImGui::Combo("Render alignment", &alignment, alignments, 4))
            {
                emitter.setRenderAlignment(static_cast<mh::ParticleRenderAlignment>(alignment));
            }
            if (ImGui::IsItemHovered())
            {
                ImGui::SetTooltip(
                    "Local follows the node rotation. World keeps world axes while the node turns.\n"
                    "View faces the camera. Velocity points the mesh +Z along the travel.\n"
                    "Meshes with a collider are posed by physics and skip this.");
            }
        }
        const bool prefabDraw = emitter.renderMode() == mh::ParticleRenderMode::Prefab;
        ImGui::TextDisabled(
            "Billboard faces the camera. Horizontal lies on the ground and spins around Y.\n"
            "Vertical stands and yaws toward the camera. Those three draw the quad.\n"
            "Mesh draws the chosen mesh. An empty mesh draws the quad only when a texture or a custom shader is already saved, and no material is set.\n"
            "None draws no card. Prefab instantiates the prefab. Size multiplies the file scale. 1 keeps it.\n"
            "A dynamic body uses that prefab's collider. The editor shows the instance and leaves physics paused.");

        if (prefabDraw)
        {
            const std::string currentPrefab = emitter.prefabId();
            const char* prefabPreview = currentPrefab.empty() ? "(none)" : currentPrefab.c_str();
            if (ImGui::BeginCombo("Prefab", prefabPreview))
            {
                if (ImGui::Selectable("(none)", currentPrefab.empty()))
                {
                    emitter.setPrefabId("");
                }
                std::vector<std::string> prefabIds;
                for (const auto& asset : m_library.assets())
                {
                    if (asset.type == "prefab")
                    {
                        prefabIds.push_back(asset.id);
                    }
                }
                std::sort(prefabIds.begin(), prefabIds.end());
                prefabIds.erase(std::unique(prefabIds.begin(), prefabIds.end()), prefabIds.end());
                for (const std::string& id : prefabIds)
                {
                    const bool selected = (id == currentPrefab);
                    if (ImGui::Selectable(id.c_str(), selected))
                    {
                        emitter.setPrefabId(id);
                    }
                    if (selected)
                    {
                        ImGui::SetItemDefaultFocus();
                    }
                }
                ImGui::EndCombo();
            }
            if (ImGui::IsItemHovered())
            {
                ImGui::SetTooltip(
                    "Each particle is this prefab. Size multiplies the file scale. 1 keeps that scale.\n"
                    "A dynamic collider keeps the birth pose and the launch velocity. Jolt moves it in the game.\n"
                    "No collider, or a kinematic one, follows the particle until it dies.\n"
                    "The editor shows the instance and does not step physics, so a dynamic body stays at birth.\n"
                    "The same prefab does not spawn itself again.");
            }
            ImGui::BeginDisabled();
        }
        else
        {
            const std::string currentMaterial = emitter.materialId();
            const char* materialPreview = currentMaterial.empty() ? "(none)" : currentMaterial.c_str();
            if (ImGui::BeginCombo("Material", materialPreview))
            {
                if (ImGui::Selectable("(none)", currentMaterial.empty()))
                {
                    emitter.setMaterialId("");
                }
                std::vector<std::string> materialIds;
                for (const auto& id : scene().materialAssetIds())
                {
                    materialIds.push_back(id);
                }
                for (const auto& asset : m_library.assets())
                {
                    if (asset.type == "material" && !scene().hasAsset(asset.id))
                    {
                        materialIds.push_back(asset.id);
                    }
                }
                std::sort(materialIds.begin(), materialIds.end(), [](const std::string& a, const std::string& b) {
                    return foldAscii(a) < foldAscii(b);
                });
                materialIds.erase(std::unique(materialIds.begin(), materialIds.end()), materialIds.end());
                for (const std::string& id : materialIds)
                {
                    const bool selected = (id == currentMaterial);
                    if (ImGui::Selectable(id.c_str(), selected))
                    {
                        if (ensureMaterialInScene(id))
                        {
                            emitter.setMaterialId(id);
                        }
                    }
                    if (selected)
                    {
                        ImGui::SetItemDefaultFocus();
                    }
                }
                ImGui::EndCombo();
            }
            if (ImGui::IsItemHovered())
            {
                ImGui::SetTooltip(
                    "Shader and albedo come from this material. Shading still picks the blend.\n"
                    "particle_distortion and particle_distortion_additive ignore Shading.\n"
                    "An empty material keeps a saved texture and shader.");
            }
        }

        const std::string currentMesh = emitter.meshId();
        const char* meshPreview = currentMesh.empty() ? "(none)" : currentMesh.c_str();
        if (ImGui::BeginCombo("Mesh", meshPreview))
        {
            if (ImGui::Selectable("(none)", currentMesh.empty()))
            {
                emitter.setMeshId("");
            }
            for (const auto& id : scene().meshAssetIds())
            {
                const bool selected = (id == currentMesh);
                if (ImGui::Selectable(id.c_str(), selected))
                {
                    if (ensureMeshInScene(id))
                    {
                        emitter.setMeshId(id);
                    }
                }
                if (selected)
                {
                    ImGui::SetItemDefaultFocus();
                }
            }
            for (const auto& asset : m_library.assets())
            {
                if (asset.type != "mesh" || scene().hasAsset(asset.id))
                {
                    continue;
                }
                const std::string label = asset.id + " (library)";
                if (ImGui::Selectable(label.c_str(), false))
                {
                    if (ensureMeshInScene(asset.id))
                    {
                        emitter.setMeshId(asset.id);
                    }
                }
            }
            ImGui::EndCombo();
        }
        if (emitter.renderMode() == mh::ParticleRenderMode::Mesh)
        {
            const mh::ParticleMeshCollider colliders[] = {
                mh::ParticleMeshCollider::None,
                mh::ParticleMeshCollider::Sphere,
                mh::ParticleMeshCollider::Box,
                mh::ParticleMeshCollider::Capsule,
                mh::ParticleMeshCollider::Mesh};
            int colliderIndex = 0;
            for (int i = 0; i < 5; ++i)
            {
                if (colliders[i] == emitter.meshCollider())
                {
                    colliderIndex = i;
                }
            }
            const char* colliderLabels[] = {"None", "Sphere", "Box", "Capsule", "Mesh"};
            if (ImGui::Combo("Collider", &colliderIndex, colliderLabels, 5))
            {
                emitter.setMeshCollider(colliders[colliderIndex]);
            }
            const bool colliderHovered = ImGui::IsItemHovered();
            if (emitter.meshCollider() == mh::ParticleMeshCollider::Mesh)
            {
                ImGui::SameLine();
                ImGui::TextDisabled("Stays static.");
            }
            if (colliderHovered || ImGui::IsItemHovered())
            {
                ImGui::SetTooltip(
                    "None keeps the card.\n"
                    "Sphere, Box, and Capsule are dynamic. The mesh box times the particle size is the shape.\n"
                    "The capsule uses the longest axis of that box as its height.\n"
                    "A triangle mesh stays static.");
            }
            if (emitter.meshId().empty() && emitter.meshCollider() != mh::ParticleMeshCollider::None)
            {
                ImGui::TextDisabled("The collider needs a mesh.");
            }
        }
        ImGui::TextDisabled(
            "An empty mesh draws the quad when a texture or a custom shader is already saved and no material is set.");

        int shading = 0;
        if (emitter.shading() == mh::ParticleShading::Additive)
        {
            shading = 1;
        }
        else if (emitter.shading() == mh::ParticleShading::Opaque)
        {
            shading = 2;
        }
        else if (emitter.shading() == mh::ParticleShading::Multiply)
        {
            shading = 3;
        }
        else if (emitter.shading() == mh::ParticleShading::Subtract)
        {
            shading = 4;
        }
        const char* shadings[] = {"Alpha", "Additive", "Opaque", "Multiply", "Subtract"};
        if (ImGui::Combo("Shading", &shading, shadings, 5))
        {
            if (shading == 4)
            {
                emitter.setShading(mh::ParticleShading::Subtract);
            }
            else
            if (shading == 1)
            {
                emitter.setShading(mh::ParticleShading::Additive);
            }
            else if (shading == 2)
            {
                emitter.setShading(mh::ParticleShading::Opaque);
            }
            else if (shading == 3)
            {
                emitter.setShading(mh::ParticleShading::Multiply);
            }
            else
            {
                emitter.setShading(mh::ParticleShading::Alpha);
            }
        }
        if (emitter.shading() == mh::ParticleShading::Multiply)
        {
            ImGui::TextDisabled("Darkens the picture behind the particle. White leaves it unchanged.");
        }
        if (emitter.shading() == mh::ParticleShading::Subtract)
        {
            ImGui::TextDisabled("Takes the particle's colour away from the picture behind it. Particle shader only.");
        }
        if (prefabDraw)
        {
            ImGui::EndDisabled();
        }
    }

    if (ImGui::CollapsingHeader("Sub Emitters", ImGuiTreeNodeFlags_DefaultOpen))
    {
        auto prefabCombo = [&](const char* label, const std::string& current, auto assign) {
            const char* preview = current.empty() ? "(none)" : current.c_str();
            if (!ImGui::BeginCombo(label, preview))
            {
                return;
            }
            if (ImGui::Selectable("(none)", current.empty()))
            {
                assign("");
            }
            std::vector<std::string> prefabIds;
            for (const auto& asset : m_library.assets())
            {
                if (asset.type == "prefab")
                {
                    prefabIds.push_back(asset.id);
                }
            }
            std::sort(prefabIds.begin(), prefabIds.end());
            prefabIds.erase(std::unique(prefabIds.begin(), prefabIds.end()), prefabIds.end());
            for (const std::string& id : prefabIds)
            {
                const bool selected = (id == current);
                if (ImGui::Selectable(id.c_str(), selected))
                {
                    assign(id);
                }
                if (selected)
                {
                    ImGui::SetItemDefaultFocus();
                }
            }
            ImGui::EndCombo();
        };
        prefabCombo("Birth", emitter.birthPrefab(), [&](const std::string& id) {
            emitter.setBirthPrefab(id);
        });
        if (!emitter.birthPrefab().empty())
        {
            bool follow = emitter.birthFollow();
            if (ImGui::Checkbox("Birth copy follows the particle", &follow))
            {
                emitter.setBirthFollow(follow);
            }
        }
        prefabCombo("Collision", emitter.collisionPrefab(), [&](const std::string& id) {
            emitter.setCollisionPrefab(id);
        });
        prefabCombo("Death", emitter.deathPrefab(), [&](const std::string& id) {
            emitter.setDeathPrefab(id);
        });
        float inheritVelocity = emitter.subInheritVelocity();
        if (ImGui::DragFloat("Inherit velocity", &inheritVelocity, 0.01f, 0.f, 1.f))
        {
            emitter.setSubInheritVelocity(inheritVelocity);
        }
        bool inheritColor = emitter.subInheritColor();
        if (ImGui::Checkbox("Inherit color", &inheritColor))
        {
            emitter.setSubInheritColor(inheritColor);
        }
        int subLimit = emitter.subEmitterLimit();
        if (ImGui::DragInt("Most copies at once", &subLimit, 1.f, 1, mh::ParticleEmitter::kMaxSubEmitterLimit))
        {
            emitter.setSubEmitterLimit(subLimit);
        }
        if (ImGui::IsItemHovered())
        {
            ImGui::SetTooltip(
                "Each copy is a whole instance of the prefab, with its own draws. An event that comes while this "
                "many are out makes none.\nFor one effect on each of thousands of particles, use an emitter fed by "
                "them instead: Parent Particles, Emit on a collision or a death.");
        }
        ImGui::TextDisabled(
            "Birth spawns with each particle and stops emitting when the particle dies.\n"
            "Inherit velocity adds that share of the particle velocity to the copy's launches.\n"
            "Inherit color multiplies the copy's start color by the particle color.");
        ImGui::TextDisabled(
            "Spawns that prefab at the particle. A spawned emitter may spawn one more generation.\n"
            "The copy is removed when its emitters stop and have no particles.\n"
            "Collision fires on the first contact, then again after the particle leaves the surface.\n"
            "The editor spawns them too. Physics stays paused there, so a dynamic body holds its birth pose.\n"
            "Prefab mode skips the emitter collision module, so Collision does not fire. Death still fires.");
    }

    if (ImGui::CollapsingHeader("Texture Motion"))
    {
        float scroll[2] = {emitter.uvScrollU(), emitter.uvScrollV()};
        if (ImGui::DragFloat2("UV scroll per second", scroll, 0.01f))
        {
            emitter.setUvScroll(scroll[0], scroll[1]);
        }
        if (ImGui::IsItemHovered())
        {
            ImGui::SetTooltip("Slides the texture over the card as the particle ages. For a texture that repeats, not a sheet.");
        }
        float flip = emitter.flipU();
        if (ImGui::SliderFloat("Mirrored share", &flip, 0.f, 1.f))
        {
            emitter.setFlipU(flip);
        }
        if (ImGui::IsItemHovered())
        {
            ImGui::SetTooltip("The share of particles born with the texture mirrored left to right.");
        }
        bool frameBlend = emitter.frameBlend();
        if (ImGui::Checkbox("Blend between sheet frames", &frameBlend))
        {
            emitter.setFrameBlend(frameBlend);
        }
        if (ImGui::IsItemHovered())
        {
            ImGui::SetTooltip("A sheet fades from each frame into the next instead of jumping. Particle shader only.");
        }
    }

    if (ImGui::CollapsingHeader("Dissolve"))
    {
        mh::ParticleEmitter::CutoffSettings cutoff = emitter.cutoff();
        bool changed = ImGui::Checkbox("Enabled##cutoff", &cutoff.enabled);
        if (cutoff.enabled)
        {
            ImGui::TextDisabled("Cuts the card where the texture's alpha is under the threshold (0 nothing, 1 all).");
            ImGui::PushID("cutoff");
            const mh::FloatCurve before = cutoff.threshold;
            drawFloatCurveEditor(cutoff.threshold, 0.f, 1.f);
            const auto sameKeys = [](const mh::AnimCurve& a, const mh::AnimCurve& b) {
                if (a.keys.size() != b.keys.size())
                {
                    return false;
                }
                for (std::size_t k = 0; k < a.keys.size(); ++k)
                {
                    const mh::AnimCurve::Key& x = a.keys[k];
                    const mh::AnimCurve::Key& y = b.keys[k];
                    if (x.t != y.t || x.v != y.v || x.interp != y.interp || x.autoTangent != y.autoTangent ||
                        x.inTangent != y.inTangent || x.outTangent != y.outTangent)
                    {
                        return false;
                    }
                }
                return true;
            };
            changed |= before.mode != cutoff.threshold.mode || before.constant != cutoff.threshold.constant ||
                       before.constantMax != cutoff.threshold.constantMax ||
                       !sameKeys(before.curve, cutoff.threshold.curve) ||
                       !sameKeys(before.curveMax, cutoff.threshold.curveMax);
            ImGui::PopID();
            changed |= ImGui::DragFloat("Edge width", &cutoff.edgeWidth, 0.005f, 0.f, 0.5f);
            changed |= ImGui::ColorEdit3("Edge color", &cutoff.edgeColor.x);
            changed |= ImGui::DragFloat("Edge intensity", &cutoff.edgeIntensity, 0.02f, 0.f, 8.f);
        }
        if (changed)
        {
            emitter.setCutoff(cutoff);
        }
    }

    if (ImGui::CollapsingHeader("Kill Rule"))
    {
        mh::ParticleEmitter::KillRule rule = emitter.killRule();
        int shape = static_cast<int>(rule.shape);
        const char* shapes[] = {"None", "Box", "Sphere", "Plane"};
        bool changed = false;
        if (ImGui::Combo("Shape##kill", &shape, shapes, 4))
        {
            rule.shape = static_cast<mh::ParticleEmitter::KillShape>(shape);
            changed = true;
        }
        if (rule.shape != mh::ParticleEmitter::KillShape::None)
        {
            changed |= ImGui::DragFloat3("Center", &rule.center.x, 0.05f);
            if (rule.shape == mh::ParticleEmitter::KillShape::Box)
            {
                changed |= ImGui::DragFloat3("Half extents", &rule.size.x, 0.05f, 0.f, 10000.f);
            }
            else if (rule.shape == mh::ParticleEmitter::KillShape::Sphere)
            {
                changed |= ImGui::DragFloat("Radius", &rule.size.x, 0.05f, 0.f, 10000.f);
            }
            else
            {
                changed |= ImGui::DragFloat3("Normal", &rule.normal.x, 0.02f);
                ImGui::TextDisabled("A particle dies on the side the normal points away from.");
            }
            if (rule.shape != mh::ParticleEmitter::KillShape::Plane)
            {
                int inside = rule.killInside ? 1 : 0;
                const char* sides[] = {"Dies when it leaves", "Dies when it enters"};
                if (ImGui::Combo("When", &inside, sides, 2))
                {
                    rule.killInside = inside == 1;
                    changed = true;
                }
            }
            changed |= ImGui::Checkbox("World space##kill", &rule.worldSpace);
        }
        if (changed)
        {
            emitter.setKillRule(rule);
        }
    }

    if (ImGui::CollapsingHeader("Force Fields"))
    {
        // Edited on a copy and set back whole: the emitter checks the values.
        std::vector<mh::ParticleEmitter::ForceField> forces = emitter.forces();
        bool changed = false;
        int removeIndex = -1;
        const char* types[] = {"Directional (wind, gravity)", "Radial (push or pull)", "Vortex", "Turbulence", "Drag"};
        const char* falloffs[] = {"Everywhere", "Sphere", "Tube", "Cone"};
        for (int i = 0; i < static_cast<int>(forces.size()); ++i)
        {
            mh::ParticleEmitter::ForceField& field = forces[static_cast<std::size_t>(i)];
            ImGui::PushID(i);
            ImGui::Separator();
            changed |= ImGui::Checkbox("##on", &field.enabled);
            ImGui::SameLine();
            int type = static_cast<int>(field.type);
            ImGui::SetNextItemWidth(220.f);
            if (ImGui::Combo("##type", &type, types, 5))
            {
                field.type = static_cast<mh::ParticleForceType>(type);
                changed = true;
            }
            ImGui::SameLine();
            if (ImGui::SmallButton("Remove"))
            {
                removeIndex = i;
            }
            const bool vortex = field.type == mh::ParticleForceType::Vortex;
            const bool radial = field.type == mh::ParticleForceType::Radial;
            const bool directional = field.type == mh::ParticleForceType::Directional;
            changed |= ImGui::DragFloat(
                vortex ? "Degrees per second" : (radial ? "Strength (negative pulls)" : "Strength"), &field.strength, 0.05f);
            const bool usesAxis = directional || vortex || field.falloff == mh::ParticleForceFalloff::Tube ||
                                  field.falloff == mh::ParticleForceFalloff::Cone;
            const bool usesPosition = radial || vortex || field.falloff != mh::ParticleForceFalloff::None;
            if (usesPosition)
            {
                changed |= ImGui::DragFloat3("Position", &field.position.x, 0.05f);
            }
            if (usesAxis)
            {
                changed |= ImGui::DragFloat3(directional ? "Direction" : "Axis", &field.axis.x, 0.02f);
            }
            if (usesPosition || usesAxis)
            {
                changed |= ImGui::Checkbox("World space", &field.worldSpace);
                if (ImGui::IsItemHovered())
                {
                    ImGui::SetTooltip(
                        "Off: the field moves and turns with the emitter. On: a fixed place of the scene, "
                        "which a behaviour can move with setForcePosition.");
                }
            }
            if (field.type == mh::ParticleForceType::Turbulence)
            {
                changed |= ImGui::DragFloat("Frequency", &field.frequency, 0.01f, 0.001f, 20.f);
                changed |= ImGui::DragFloat("Scroll Speed", &field.scrollSpeed, 0.01f);
            }
            int falloff = static_cast<int>(field.falloff);
            if (ImGui::Combo("Reach", &falloff, falloffs, 4))
            {
                field.falloff = static_cast<mh::ParticleForceFalloff>(falloff);
                changed = true;
            }
            if (field.falloff != mh::ParticleForceFalloff::None)
            {
                changed |= ImGui::DragFloat("Radius", &field.radius, 0.05f, 0.f, 1000.f);
                changed |= ImGui::DragFloat("Full strength within", &field.minRadius, 0.05f, 0.f, 1000.f);
                changed |= ImGui::DragFloat("Fade power", &field.power, 0.01f, 0.01f, 8.f);
                if (field.falloff == mh::ParticleForceFalloff::Cone)
                {
                    changed |= ImGui::DragFloat("Cone angle", &field.coneAngle, 0.5f, 0.f, 180.f);
                }
            }
            else if (radial)
            {
                changed |= ImGui::DragFloat("Dead zone", &field.minRadius, 0.02f, 0.f, 1000.f);
                if (ImGui::IsItemHovered())
                {
                    ImGui::SetTooltip("Nearer than this the field does nothing, so pulled particles settle.");
                }
            }
            changed |= ImGui::Checkbox("Strength over lifetime", &field.overLifetime.enabled);
            if (field.overLifetime.enabled)
            {
                const mh::FloatCurve before = field.overLifetime.curve;
                drawFloatCurveEditor(field.overLifetime.curve, -10.f, 10.f);
                // The curve editor edits in place; any difference is a change.
                const mh::FloatCurve& after = field.overLifetime.curve;
                const auto sameKeys = [](const mh::AnimCurve& a, const mh::AnimCurve& b) {
                    if (a.keys.size() != b.keys.size())
                    {
                        return false;
                    }
                    for (std::size_t k = 0; k < a.keys.size(); ++k)
                    {
                        const mh::AnimCurve::Key& x = a.keys[k];
                        const mh::AnimCurve::Key& y = b.keys[k];
                        if (x.t != y.t || x.v != y.v || x.interp != y.interp || x.autoTangent != y.autoTangent ||
                            x.inTangent != y.inTangent || x.outTangent != y.outTangent)
                        {
                            return false;
                        }
                    }
                    return true;
                };
                changed |= before.mode != after.mode || before.constant != after.constant ||
                           before.constantMax != after.constantMax || !sameKeys(before.curve, after.curve) ||
                           !sameKeys(before.curveMax, after.curveMax);
            }
            ImGui::PopID();
        }
        if (removeIndex >= 0)
        {
            forces.erase(forces.begin() + removeIndex);
            changed = true;
        }
        ImGui::BeginDisabled(static_cast<int>(forces.size()) >= mh::ParticleEmitter::kMaxForces);
        if (ImGui::Button("Add force field"))
        {
            forces.emplace_back();
            changed = true;
        }
        ImGui::EndDisabled();
        if (changed)
        {
            emitter.setForces(std::move(forces));
        }
        if (emitter.renderMode() == mh::ParticleRenderMode::Prefab)
        {
            ImGui::TextDisabled("Prefab particles are not moved by force fields.");
        }
    }

    if (ImGui::CollapsingHeader("Level of Detail"))
    {
        mh::ParticleEmitter::LodSettings lod = emitter.lod();
        bool changed = ImGui::Checkbox("Enabled##lod", &lod.enabled);
        ImGui::SameLine();
        if (emitter.lodLevel() == 0)
        {
            ImGui::TextDisabled("now: whole");
        }
        else
        {
            ImGui::TextDisabled("now: level %d", emitter.lodLevel());
        }
        int removeIndex = -1;
        for (int i = 0; i < static_cast<int>(lod.levels.size()); ++i)
        {
            mh::ParticleEmitter::LodLevel& level = lod.levels[static_cast<std::size_t>(i)];
            ImGui::PushID(i);
            ImGui::SetNextItemWidth(90.f);
            // Sorted when the mouse lets go, not while a value is dragged past another.
            ImGui::DragFloat("from (m)", &level.distance, 0.25f, 0.f, 100000.f);
            changed |= ImGui::IsItemDeactivatedAfterEdit();
            ImGui::SameLine();
            ImGui::BeginDisabled(level.hidden && !level.emitWhileHidden);
            ImGui::SetNextItemWidth(70.f);
            changed |= ImGui::DragFloat("rate x", &level.rateScale, 0.01f, 0.f, 4.f);
            ImGui::EndDisabled();
            ImGui::SameLine();
            changed |= ImGui::Checkbox("hidden", &level.hidden);
            if (level.hidden)
            {
                ImGui::SameLine();
                changed |= ImGui::Checkbox("emits", &level.emitWhileHidden);
                if (ImGui::IsItemHovered())
                {
                    ImGui::SetTooltip("Not drawn, but it goes on emitting: whole the moment the camera comes back near.");
                }
            }
            ImGui::SameLine();
            if (ImGui::SmallButton("X"))
            {
                removeIndex = i;
            }
            ImGui::PopID();
        }
        if (removeIndex >= 0)
        {
            lod.levels.erase(lod.levels.begin() + removeIndex);
            changed = true;
        }
        ImGui::BeginDisabled(static_cast<int>(lod.levels.size()) >= mh::ParticleEmitter::kMaxLodLevels);
        if (ImGui::Button("Add level"))
        {
            mh::ParticleEmitter::LodLevel level;
            if (!lod.levels.empty())
            {
                level.distance = lod.levels.back().distance * 2.f;
                level.rateScale = lod.levels.back().rateScale * 0.5f;
            }
            lod.levels.push_back(level);
            changed = true;
        }
        ImGui::EndDisabled();
        ImGui::TextDisabled("Distance from the camera to this node. Rate x 0 lets the live particles finish.");
        if (changed)
        {
            emitter.setLod(std::move(lod));
        }
    }

    if (ImGui::CollapsingHeader("Noise", ImGuiTreeNodeFlags_DefaultOpen))
    {
        const bool prefabNoise = emitter.renderMode() == mh::ParticleRenderMode::Prefab;
        if (prefabNoise)
        {
            ImGui::TextDisabled("Prefab mode leaves noise off.");
            ImGui::BeginDisabled();
        }
        mh::ParticleEmitter::NoiseSettings noise = emitter.noise();
        bool changed = false;
        changed = ImGui::Checkbox("Enabled##particleNoise", &noise.enabled) || changed;
        const mh::ParticleNoiseQuality qualities[] = {
            mh::ParticleNoiseQuality::Low,
            mh::ParticleNoiseQuality::Medium,
            mh::ParticleNoiseQuality::High};
        int qualityIndex = 2;
        for (int i = 0; i < 3; ++i)
        {
            if (qualities[i] == noise.quality)
            {
                qualityIndex = i;
            }
        }
        const char* qualityLabels[] = {"Low (1D)", "Medium (2D)", "High (3D)"};
        if (ImGui::Combo("Quality##particleNoise", &qualityIndex, qualityLabels, 3))
        {
            noise.quality = qualities[qualityIndex];
            changed = true;
        }
        changed = ImGui::DragFloat("Strength##particleNoise", &noise.strength, 0.01f) || changed;
        changed = ImGui::DragFloat("Frequency##particleNoise", &noise.frequency, 0.01f, 0.01f, 8.f) || changed;
        changed = ImGui::DragFloat("Scroll Speed##particleNoise", &noise.scrollSpeed, 0.01f) || changed;
        changed = ImGui::DragInt("Octaves##particleNoise", &noise.octaves, 1.f, 1, 3) || changed;
        changed = ImGui::Checkbox("Damping##particleNoise", &noise.damping) || changed;
        changed = ImGui::DragFloat("Position Amount##particleNoise", &noise.positionAmount, 0.01f) || changed;
        changed = ImGui::DragFloat("Rotation Amount##particleNoise", &noise.rotationAmount, 0.01f) || changed;
        changed = ImGui::DragFloat("Size Amount##particleNoise", &noise.sizeAmount, 0.01f) || changed;
        if (changed)
        {
            emitter.setNoise(noise);
        }
        ImGui::TextDisabled(
            "Multiplies a Perlin sample into position, rotation, and size.\n"
            "Position Amount offsets the particle. Rotation Amount is degrees per second. Size Amount scales size by (1 + noise).\n"
            "Defaults are 1, 0, 0. Zero leaves that property alone. Strength scales all three.\n"
            "Damping divides strength by frequency. Scroll Speed moves the field along local Y.\n"
            "Quality: Low (1D) offsets X, Medium (2D) offsets X and Y, High (3D) offsets all three. Default is High.");
        if (prefabNoise)
        {
            ImGui::EndDisabled();
        }
    }

    if (ImGui::CollapsingHeader("Parent Particles"))
    {
        mh::ParticleEmitter::ParentParticles link = emitter.parentParticles();
        bool changed = ImGui::Checkbox("Emit from the parent's particles", &link.enabled);
        if (ImGui::IsItemHovered())
        {
            ImGui::SetTooltip(
                "Emitter tree: every live particle of the emitter on the parent node runs this emitter's whole "
                "emission of its own (rate, bursts, start delay, duration), from where that particle is. "
                "Put this node under the node of the emitter that feeds it.");
        }
        if (link.enabled)
        {
            if (emitter.parentEmitter())
            {
                ImGui::TextDisabled("Fed by the parent node's emitter: %d sources.", emitter.sourceCount());
            }
            else
            {
                ImGui::TextColored(
                    ImVec4(1.f, 0.7f, 0.3f, 1.f), "The parent node has no particle emitter: it emits as usual.");
            }
            const char* modes[] = {"Never", "At birth", "Always"};
            const auto combo = [&](const char* label, mh::ParticleEmitter::Inherit& value, const char* tip) {
                int index = static_cast<int>(value);
                if (ImGui::Combo(label, &index, modes, 3))
                {
                    value = static_cast<mh::ParticleEmitter::Inherit>(index);
                    changed = true;
                }
                if (ImGui::IsItemHovered())
                {
                    ImGui::SetTooltip("%s", tip);
                }
            };
            combo(
                "Position##parentParticles", link.position,
                "Never: born from this node. At birth: born where the parent's particle is, then on their own. "
                "Always: carried along with it.");
            combo(
                "Rotation##parentParticles", link.rotation,
                "The parent particle's angle, about the parent node's Z. Always carries the particles round it, "
                "with Position on Always.");
            combo(
                "Scale##parentParticles", link.scale,
                "How much the parent's particle has grown since it was born (its Size over Lifetime), on the "
                "offsets and on the size.");
            combo("Color##parentParticles", link.color, "The parent particle's colour and alpha, as drawn.");
            changed |= ImGui::SliderFloat("Inherit velocity##parentParticles", &link.inheritVelocity, 0.f, 1.f);
            const char* feeds[] = {"While it lives", "When it collides", "When it dies"};
            int feed = static_cast<int>(link.emitOn);
            if (ImGui::Combo("Emit##parentParticles", &feed, feeds, 3))
            {
                link.emitOn = static_cast<mh::ParticleEmitter::Feed>(feed);
                changed = true;
            }
            if (ImGui::IsItemHovered())
            {
                ImGui::SetTooltip(
                    "While it lives: each of the parent's particles emits for as long as it lives.\n"
                    "When it collides, When it dies: this emitter's emission runs once (start delay, rate and bursts "
                    "for the duration) where a particle of the parent's touched something, or died, and stays there. "
                    "Rain whose drops splash where they land.");
            }
            if (link.emitOn == mh::ParticleEmitter::Feed::Life)
            {
                changed |= ImGui::Checkbox("Die with the parent's particle", &link.dieWithParent);
            }
            else if (link.emitOn == mh::ParticleEmitter::Feed::Collision && emitter.parentEmitter() &&
                     !emitter.parentEmitter()->collide())
            {
                ImGui::TextColored(
                    ImVec4(1.f, 0.7f, 0.3f, 1.f), "The parent's emitter has Use physics off: its particles touch nothing.");
            }
            ImGui::TextDisabled("Simulated in the scene's space: Local Space is switched off.");
        }
        if (changed)
        {
            emitter.setParentParticles(link);
        }
    }

    if (ImGui::CollapsingHeader("Ring"))
    {
        mh::ParticleEmitter::RingSettings ring = emitter.ring();
        ImGui::Checkbox("Enabled##ring", &ring.enabled);
        if (ImGui::IsItemHovered())
        {
            ImGui::SetTooltip(
                "A ring in place of the card, for shock waves and auras. The particle's size is its outer diameter, "
                "and the billboard modes turn it: Horizontal Billboard lays it on the ground.");
        }
        if (ring.enabled)
        {
            ImGui::PushID("ring");
            ImGui::TextDisabled("Inner radius as a share of the outer, over the particle's life (0 a disc).");
            drawFloatCurveEditor(ring.inner, 0.f, 1.f);
            ImGui::SliderInt("Segments", &ring.segments, 3, 128);
            ImGui::DragFloat("Arc", &ring.arc, 1.f, 1.f, 360.f);
            if (ImGui::IsItemHovered())
            {
                ImGui::SetTooltip("Degrees drawn, centred on the card's up. Under 360 it is a crescent.");
            }
            ImGui::ColorEdit4("Inner colour", ring.innerColor, ImGuiColorEditFlags_AlphaBar);
            ImGui::ColorEdit4("Middle colour", ring.middleColor, ImGuiColorEditFlags_AlphaBar);
            ImGui::ColorEdit4("Outer colour", ring.outerColor, ImGuiColorEditFlags_AlphaBar);
            if (ImGui::IsItemHovered())
            {
                ImGui::SetTooltip("Each multiplies the particle's colour and alpha. A wave is usually clear, whole, clear.");
            }
            int ringColors = static_cast<int>(ring.colorMode);
            const char* ringColorModes[] = {"Fixed", "Over the life", "Random between two"};
            if (ImGui::Combo("Colours", &ringColors, ringColorModes, 3))
            {
                ring.colorMode = static_cast<mh::ParticleEmitter::RingColors>(ringColors);
            }
            if (ring.colorMode != mh::ParticleEmitter::RingColors::Fixed)
            {
                ImGui::ColorEdit4("Inner colour B", ring.innerColorEnd, ImGuiColorEditFlags_AlphaBar);
                ImGui::ColorEdit4("Middle colour B", ring.middleColorEnd, ImGuiColorEditFlags_AlphaBar);
                ImGui::ColorEdit4("Outer colour B", ring.outerColorEnd, ImGuiColorEditFlags_AlphaBar);
            }
            ImGui::SliderFloat("Middle at", &ring.middle, 0.f, 1.f);
            float heights[2] = {ring.innerHeight, ring.outerHeight};
            if (ImGui::DragFloat2("Height inner / outer", heights, 0.01f, -10.f, 10.f))
            {
                ring.innerHeight = heights[0];
                ring.outerHeight = heights[1];
            }
            if (ImGui::IsItemHovered())
            {
                ImGui::SetTooltip("Pushes each edge along the ring's axis, in outer radii: a cone or a crown.");
            }
            int uv = static_cast<int>(ring.uv);
            const char* uvModes[] = {"Planar", "Strip", "Across"};
            if (ImGui::Combo("Texture", &uv, uvModes, 3))
            {
                ring.uv = static_cast<mh::ParticleEmitter::RingUv>(uv);
            }
            if (ImGui::IsItemHovered())
            {
                ImGui::SetTooltip(
                    "Across: the texture's middle column from the inner edge to the outer (a soft band with the default "
                    "dot). Planar: laid flat as on the card. Strip: U round the arc, V from inner to outer.");
            }
            if (ring.uv == mh::ParticleEmitter::RingUv::Strip)
            {
                ImGui::DragFloat("Repeat round the arc", &ring.uvRepeat, 0.05f, 0.01f, 100.f);
            }
            ImGui::PopID();
        }
        emitter.setRing(ring);
    }

    if (ImGui::CollapsingHeader("Second texture"))
    {
        mh::ParticleEmitter::SecondTexture second = emitter.secondTexture();
        bool changed = false;
        const char* preview = second.file.empty() ? "(none)" : second.file.c_str();
        if (ImGui::BeginCombo("Texture##second", preview))
        {
            if (ImGui::Selectable("(none)", second.file.empty()))
            {
                second.file.clear();
                changed = true;
            }
            const auto contentDir = scene().sourcePath().parent_path();
            std::error_code ec;
            if (std::filesystem::exists(contentDir, ec))
            {
                for (const auto& entry : std::filesystem::recursive_directory_iterator(contentDir, ec))
                {
                    const std::string name = projectImageRelative(contentDir, entry.path());
                    if (name.empty())
                    {
                        continue;
                    }
                    const bool selected = (name == second.file);
                    if (ImGui::Selectable(name.c_str(), selected))
                    {
                        second.file = name;
                        changed = true;
                    }
                    if (selected)
                    {
                        ImGui::SetItemDefaultFocus();
                    }
                }
            }
            ImGui::EndCombo();
        }
        if (ImGui::IsItemHovered())
        {
            ImGui::SetTooltip(
                "A second texture mixed into the first: a mask, a noise that slides over it, or one that bends its "
                "coordinates. Particle shader only.");
        }
        if (!second.file.empty())
        {
            int mode = static_cast<int>(second.mode);
            const char* modes[] = {"Mask", "Multiply", "Add", "Subtract", "Blend", "Distort"};
            if (ImGui::Combo("Mode##second", &mode, modes, 6))
            {
                second.mode = static_cast<mh::ParticleEmitter::SecondTextureMode>(mode);
                changed = true;
            }
            if (ImGui::IsItemHovered())
            {
                ImGui::SetTooltip(
                    "Mask: alpha times its red and alpha. Multiply, Add, Subtract: on the colour. Blend: over the "
                    "first by its alpha. Distort: its red and green push the first texture's coordinates.");
            }
            changed |= ImGui::DragFloat("Strength##second", &second.strength, 0.005f, 0.f, 4.f);
            float scale[2] = {second.scaleU, second.scaleV};
            if (ImGui::DragFloat2("Scale##second", scale, 0.01f, -100.f, 100.f))
            {
                second.scaleU = scale[0];
                second.scaleV = scale[1];
                changed = true;
            }
            float scroll[2] = {second.scrollU, second.scrollV};
            if (ImGui::DragFloat2("Scroll per second##second", scroll, 0.01f, -100.f, 100.f))
            {
                second.scrollU = scroll[0];
                second.scrollV = scroll[1];
                changed = true;
            }
        }
        if (changed)
        {
            emitter.setSecondTexture(second);
        }
    }

    if (ImGui::CollapsingHeader("Ribbon"))
    {
        mh::ParticleEmitter::RibbonSettings ribbon = emitter.ribbon();
        bool changed = ImGui::Checkbox("Enabled##ribbon", &ribbon.enabled);
        if (ImGui::IsItemHovered())
        {
            ImGui::SetTooltip(
                "One strip through the live particles in the order they were born. The cards still draw: set Render "
                "Mode to None to see the ribbon alone.");
        }
        if (ribbon.enabled)
        {
            changed |= ImGui::DragFloat("Width##ribbon", &ribbon.width, 0.01f, 0.f, 100.f);
            changed |= ImGui::Checkbox("Size affects width##ribbon", &ribbon.sizeAffectsWidth);
            float taper[3] = {ribbon.widthTail, ribbon.widthMiddle, ribbon.widthHead};
            if (ImGui::DragFloat3("Width at tail / middle / head", taper, 0.01f, 0.f, 10.f))
            {
                ribbon.widthTail = taper[0];
                ribbon.widthMiddle = taper[1];
                ribbon.widthHead = taper[2];
                changed = true;
            }
            if (ImGui::IsItemHovered())
            {
                ImGui::SetTooltip("Multiplies the width at the oldest particle, half way, and the newest.");
            }
            int uv = static_cast<int>(ribbon.uv);
            const char* uvModes[] = {"Stretch", "Tile"};
            if (ImGui::Combo("Texture along it", &uv, uvModes, 2))
            {
                ribbon.uv = static_cast<mh::ParticleEmitter::RibbonUv>(uv);
                changed = true;
            }
            if (ribbon.uv == mh::ParticleEmitter::RibbonUv::Tile)
            {
                changed |= ImGui::DragFloat("Tile length", &ribbon.tileLength, 0.01f, 0.01f, 1000.f);
            }
            changed |= ImGui::SliderInt("Smooth", &ribbon.smooth, 0, 8);
            if (ImGui::IsItemHovered())
            {
                ImGui::SetTooltip("Points added between each two particles, on a curve through them.");
            }
            changed |= ImGui::DragFloat("Break distance", &ribbon.breakDistance, 0.05f, 0.f, 10000.f);
            if (ImGui::IsItemHovered())
            {
                ImGui::SetTooltip("Two particles farther apart than this are not joined. 0 joins them all.");
            }
            changed |= ImGui::Checkbox("Colors across the strip", &ribbon.colors);
            if (ImGui::IsItemHovered())
            {
                ImGui::SetTooltip(
                    "One edge, the middle line and the other edge, each with a colour at the ends of the strip and "
                    "another half way along. Each multiplies the particle's own colour and alpha.");
            }
            if (ribbon.colors)
            {
                changed |= ImGui::ColorEdit4("Left (ends)", ribbon.leftColor);
                changed |= ImGui::ColorEdit4("Center (ends)", ribbon.centerColor);
                changed |= ImGui::ColorEdit4("Right (ends)", ribbon.rightColor);
                changed |= ImGui::ColorEdit4("Left (middle)", ribbon.leftMiddleColor);
                changed |= ImGui::ColorEdit4("Center (middle)", ribbon.centerMiddleColor);
                changed |= ImGui::ColorEdit4("Right (middle)", ribbon.rightMiddleColor);
            }
        }
        if (changed)
        {
            emitter.setRibbon(ribbon);
        }
    }

    if (ImGui::CollapsingHeader("Trails", ImGuiTreeNodeFlags_DefaultOpen))
    {
        const bool prefabTrails = emitter.renderMode() == mh::ParticleRenderMode::Prefab;
        if (prefabTrails)
        {
            ImGui::TextDisabled("Prefab mode leaves the ribbon off.");
            ImGui::BeginDisabled();
        }
        mh::ParticleEmitter::TrailSettings trails = emitter.trails();
        bool changed = false;
        changed = ImGui::Checkbox("Enabled##particleTrails", &trails.enabled) || changed;
        changed = ImGui::DragFloat("Lifetime##particleTrails", &trails.lifetime, 0.01f, 0.01f, 10.f) || changed;
        changed = ImGui::DragFloat(
                      "Min Vertex Distance##particleTrails", &trails.minVertexDistance, 0.01f, 0.f, 10.f) ||
                  changed;
        changed = ImGui::DragFloat("Width##particleTrails", &trails.width, 0.01f, 0.f, 10.f) || changed;
        changed = ImGui::Checkbox("Die With Particles##particleTrails", &trails.dieWithParticles) || changed;
        changed = ImGui::Checkbox("Size Affects Width##particleTrails", &trails.sizeAffectsWidth) || changed;
        changed = ImGui::Checkbox("Inherit Color##particleTrails", &trails.inheritParticleColor) || changed;
        if (changed)
        {
            emitter.setTrails(trails);
        }
        ImGui::TextDisabled(
            "Each particle keeps up to 16 points and draws a camera-facing ribbon that fades at the tail.\n"
            "Width multiplies particle size, or is a world width when Size Affects Width is off.\n"
            "Die With Particles removes the ribbon on death. Off, the ribbon lives out Lifetime.");
        if (prefabTrails)
        {
            ImGui::EndDisabled();
        }
    }

    if (ImGui::CollapsingHeader("Sheet"))
    {
        const bool sheetOff = emitter.renderMode() == mh::ParticleRenderMode::Prefab ||
                              (emitter.renderMode() == mh::ParticleRenderMode::Mesh && !emitter.meshId().empty());
        if (sheetOff)
        {
            ImGui::BeginDisabled();
            ImGui::TextWrapped(
                "Sheet UVs apply to the billboard quads. Prefab mode and a Mesh with a mesh id skip them.");
        }
        int columns = emitter.columns();
        if (ImGui::DragInt("Columns##particleSheet", &columns, 1, 1, 64))
        {
            emitter.setColumns(columns);
        }
        int rows = emitter.rows();
        if (ImGui::DragInt("Rows##particleSheet", &rows, 1, 1, 64))
        {
            emitter.setRows(rows);
        }
        int startFrame = emitter.startFrame();
        int startFrameMax = emitter.startFrameMax();
        ImGui::SetNextItemWidth(80.f);
        if (ImGui::DragInt("##startFrameMin", &startFrame, 1, 0, 4096))
        {
            emitter.setStartFrameMin(startFrame);
            emitter.setStartFrameMax(std::max(startFrame, startFrameMax));
        }
        ImGui::SameLine();
        ImGui::SetNextItemWidth(80.f);
        if (ImGui::DragInt("Start frame##particleSheet", &startFrameMax, 1, 0, 4096))
        {
            emitter.setStartFrameMax(startFrameMax);
            emitter.setStartFrameMin(std::min(startFrame, startFrameMax));
        }
        if (ImGui::IsItemHovered())
        {
            ImGui::SetTooltip("Each particle draws a start frame between these two, both included.");
        }
        int frameCount = emitter.frameCount();
        if (ImGui::DragInt("Frame count##particleSheet", &frameCount, 1, 1, 4096))
        {
            emitter.setFrameCount(frameCount);
        }
        float fps = emitter.fps();
        if (ImGui::DragFloat("FPS##particleSheet", &fps, 0.25f, 0.f, 120.f))
        {
            emitter.setFps(fps);
        }
        bool sheetLoop = emitter.sheetLoop();
        if (ImGui::Checkbox("Sheet loop", &sheetLoop))
        {
            emitter.setSheetLoop(sheetLoop);
        }
        {
            mh::FloatOverLifetimeModule& frames = emitter.frameOverTime();
            ImGui::Checkbox("Frame over Time", &frames.enabled);
            if (frames.enabled)
            {
                ImGui::PushID("frameOT");
                drawFloatCurveEditor(frames.curve, 0.f, 1.f);
                float cycles = emitter.sheetCycles();
                if (ImGui::DragFloat("Cycles##particleSheet", &cycles, 0.05f, 0.f, 64.f))
                {
                    emitter.setSheetCycles(cycles);
                }
                ImGui::TextDisabled("0..1 over life picks the frame (x Frame count). Replaces FPS.");
                ImGui::PopID();
            }
        }
        if (sheetOff)
        {
            ImGui::EndDisabled();
        }
        else
        {
            ImGui::TextDisabled("1x1 / fps 0 = full texture (compat). Custom mesh stays unbatched.");
        }
    }
}

void Editor::drawLineInspector(mh::LineRenderer& line)
{
    int count = line.positionCount();
    if (ImGui::DragInt("Positions", &count, 0.15f, 0, 256))
    {
        line.setPositionCount(count);
    }
    ImGui::TextDisabled(line.useWorldSpace() ? "Positions are world units" : "Positions follow this node");
    for (int i = 0; i < line.positionCount(); ++i)
    {
        ImGui::PushID(i);
        const mh::vector3 point = line.position(i);
        float xyz[3] = {point.x, point.y, point.z};
        char label[32];
        std::snprintf(label, sizeof(label), "Point %d", i);
        if (ImGui::DragFloat3(label, xyz, 0.01f))
        {
            line.setPosition(i, {xyz[0], xyz[1], xyz[2]});
        }
        ImGui::PopID();
    }

    float startWidth = line.startWidth();
    if (ImGui::DragFloat("Start Width", &startWidth, 0.01f, 0.f, 100.f))
    {
        line.setStartWidth(startWidth);
    }
    float endWidth = line.endWidth();
    if (ImGui::DragFloat("End Width", &endWidth, 0.01f, 0.f, 100.f))
    {
        line.setEndWidth(endWidth);
    }

    const mh::vector3 startRgb = line.startColor();
    float startColor[4] = {startRgb.x, startRgb.y, startRgb.z, line.startAlpha()};
    if (ImGui::ColorEdit4("Start Color", startColor))
    {
        line.setStartColor({startColor[0], startColor[1], startColor[2]}, startColor[3]);
    }
    const mh::vector3 endRgb = line.endColor();
    float endColor[4] = {endRgb.x, endRgb.y, endRgb.z, line.endAlpha()};
    if (ImGui::ColorEdit4("End Color", endColor))
    {
        line.setEndColor({endColor[0], endColor[1], endColor[2]}, endColor[3]);
    }

    bool loop = line.loop();
    if (ImGui::Checkbox("Loop", &loop))
    {
        line.setLoop(loop);
    }
    bool worldSpace = line.useWorldSpace();
    if (ImGui::Checkbox("World Space", &worldSpace))
    {
        line.setUseWorldSpace(worldSpace);
    }
}

bool Editor::drawSoftBodyMaterialCombo(std::string& materialId)
{
    bool changed = false;
    const char* preview = materialId.empty() ? "(untextured)" : materialId.c_str();
    if (ImGui::BeginCombo("Material", preview))
    {
        if (ImGui::Selectable("(untextured)", materialId.empty()))
        {
            materialId.clear();
            changed = true;
        }
        for (const auto& id : scene().materialAssetIds())
        {
            if (ImGui::Selectable(id.c_str(), id == materialId) && ensureMaterialInScene(id))
            {
                materialId = id;
                changed = true;
            }
        }
        ImGui::EndCombo();
    }
    if (ImGui::IsItemHovered())
    {
        ImGui::SetTooltip("A double-sided material shows both faces of a cloth.");
    }
    return changed;
}

namespace
{

// Wind, drag and gust, the same three for a cloth and a rope.
template <typename Soft>
void drawSoftBodyAir(Soft& soft)
{
    ImGui::Separator();
    ImGui::TextDisabled("Air");
    const mh::vector3 wind = soft.wind();
    float xyz[3] = {wind.x, wind.y, wind.z};
    if (ImGui::DragFloat3("Wind", xyz, 0.05f, -50.f, 50.f))
    {
        soft.setWind({xyz[0], xyz[1], xyz[2]});
    }
    if (ImGui::IsItemHovered())
    {
        ImGui::SetTooltip("The air's velocity in the world, metres per second.");
    }
    float drag = soft.windDrag();
    if (ImGui::DragFloat("Air drag", &drag, 0.02f, 0.f, 20.f))
    {
        soft.setWindDrag(drag);
    }
    if (ImGui::IsItemHovered())
    {
        ImGui::SetTooltip("How hard the air pushes and slows it. 0 is no air at all.");
    }
    float gust = soft.gust();
    if (ImGui::SliderFloat("Gust", &gust, 0.f, 1.f))
    {
        soft.setGust(gust);
    }
}

// Damping, gravity, friction, solver passes: shared too. Changing one starts the body again.
template <typename Soft>
void drawSoftBodyBody(Soft& soft)
{
    float damping = soft.damping();
    if (ImGui::DragFloat("Damping", &damping, 0.01f, 0.f, 5.f))
    {
        soft.setDamping(damping);
    }
    float gravity = soft.gravityScale();
    if (ImGui::DragFloat("Gravity scale", &gravity, 0.01f, -4.f, 4.f))
    {
        soft.setGravityScale(gravity);
    }
    float friction = soft.friction();
    if (ImGui::DragFloat("Friction", &friction, 0.01f, 0.f, 2.f))
    {
        soft.setFriction(friction);
    }
    int iterations = soft.iterations();
    if (ImGui::SliderInt("Solver passes", &iterations, 1, 32))
    {
        soft.setIterations(iterations);
    }
    if (ImGui::IsItemHovered())
    {
        ImGui::SetTooltip("More keeps it from stretching and costs more CPU.");
    }
}

} // namespace

void Editor::drawClothInspector(mh::Cloth& cloth)
{
    ImGui::TextDisabled("Shape");
    int shape = cloth.tube() ? 1 : 0;
    if (ImGui::Combo("Shape", &shape, "Sheet\0Tube\0"))
    {
        cloth.setTube(shape == 1);
    }
    if (ImGui::IsItemHovered())
    {
        ImGui::SetTooltip("A sheet hangs from the node, facing +Z. A tube stands around it: a skirt.");
    }
    if (cloth.tube())
    {
        float top = cloth.topRadius();
        if (ImGui::DragFloat("Top radius", &top, 0.01f, 0.01f, 50.f))
        {
            cloth.setTopRadius(top);
        }
        float bottom = cloth.bottomRadius();
        if (ImGui::DragFloat("Bottom radius", &bottom, 0.01f, 0.01f, 50.f))
        {
            cloth.setBottomRadius(bottom);
        }
    }
    else
    {
        float width = cloth.width();
        if (ImGui::DragFloat("Width", &width, 0.01f, 0.01f, 100.f))
        {
            cloth.setWidth(width);
        }
    }
    float height = cloth.height();
    if (ImGui::DragFloat("Height", &height, 0.01f, 0.01f, 100.f))
    {
        cloth.setHeight(height);
    }
    int columns = cloth.columns();
    if (ImGui::SliderInt("Columns", &columns, cloth.tube() ? 3 : 1, 64))
    {
        cloth.setColumns(columns);
    }
    int rows = cloth.rows();
    if (ImGui::SliderInt("Rows", &rows, 1, 64))
    {
        cloth.setRows(rows);
    }
    if (ImGui::IsItemHovered())
    {
        ImGui::SetTooltip("Cells across and down. More folds finer and costs more CPU.");
    }
    int pin = static_cast<int>(cloth.pin());
    if (ImGui::Combo("Pinned", &pin, cloth.tube() ? "Nothing\0Top ring\0" : "Nothing\0Top edge\0Top corners\0Left edge\0"))
    {
        cloth.setPin(static_cast<mh::ClothPin>(pin));
    }
    if (ImGui::IsItemHovered())
    {
        ImGui::SetTooltip("The pinned points go with this node. Put the node under a bone for a cape or a skirt.");
    }

    ImGui::Separator();
    ImGui::TextDisabled("Cloth");
    float stiffness = cloth.stiffness();
    if (ImGui::SliderFloat("Stiffness", &stiffness, 0.f, 1.f))
    {
        cloth.setStiffness(stiffness);
    }
    if (ImGui::IsItemHovered())
    {
        ImGui::SetTooltip("1 does not stretch. Lower stretches like rubber.");
    }
    float bend = cloth.bendStiffness();
    if (ImGui::SliderFloat("Bend stiffness", &bend, 0.f, 1.f))
    {
        cloth.setBendStiffness(bend);
    }
    if (ImGui::IsItemHovered())
    {
        ImGui::SetTooltip("Low is silk, high is leather or cardboard.");
    }
    float thickness = cloth.thickness();
    if (ImGui::DragFloat("Thickness", &thickness, 0.001f, 0.f, 1.f, "%.3f"))
    {
        cloth.setThickness(thickness);
    }
    if (ImGui::IsItemHovered())
    {
        ImGui::SetTooltip("How far it stays from the colliders it touches.");
    }
    drawSoftBodyBody(cloth);
    std::uint32_t layer = cloth.layer();
    drawLayerCombo("Layer", layer, true);
    if (layer != cloth.layer())
    {
        cloth.setLayer(layer);
    }
    drawSoftBodyAir(cloth);

    ImGui::Separator();
    std::string material = cloth.materialId();
    if (drawSoftBodyMaterialCombo(material))
    {
        cloth.setMaterialId(material);
    }
    ImGui::TextDisabled("It moves in Play. Here it shows its rest shape.");
}

void Editor::drawPuppetInspector(mh::Puppet& puppet)
{
    ImGui::TextWrapped("A 2D character: a drawing cut in pieces that the expression rig on this node moves.");
    char file[512];
    std::snprintf(file, sizeof(file), "%s", puppet.file().c_str());
    if (ImGui::InputText("File", file, sizeof(file), ImGuiInputTextFlags_EnterReturnsTrue))
    {
        puppet.setFile(file);
    }
    if (ImGui::IsItemHovered())
    {
        ImGui::SetTooltip("The .mhpuppet, from the project's folder: Content/Hero.mhpuppet. Enter to load.");
    }
    if (const mh::PuppetAsset* asset = puppet.asset())
    {
        ImGui::TextDisabled("%d pieces, %d deformers, %d parameters, %d triangles", static_cast<int>(asset->pieces().size()),
            static_cast<int>(asset->deformers().size()), static_cast<int>(asset->parameters().size()), puppet.triangleCount());
        ImGui::TextDisabled("%.2f x %.2f m", puppet.worldWidth(), puppet.worldHeight());
        if (ImGui::SmallButton("Edit puppet"))
        {
            openPuppetEditor(puppet.file());
        }
        if (ImGui::IsItemHovered())
        {
            ImGui::SetTooltip("Opens the puppet editor on this file: its meshes, parameters, keys and forms.");
        }
        ImGui::SameLine();
        if (ImGui::SmallButton("Reload file"))
        {
            // Read again from disk, after the file was made again.
            const std::string again = puppet.file();
            mh::PuppetAsset::forget(again);
            puppet.setFile("");
            puppet.setFile(again);
        }
    }
    else if (!puppet.file().empty())
    {
        ImGui::TextColored(ImVec4(1.f, 0.5f, 0.4f, 1.f), "The file could not be read.");
    }
    float pixels = puppet.pixelsPerUnit();
    if (ImGui::DragFloat("Pixels a metre", &pixels, 1.f, 0.f, 100000.f, "%.0f"))
    {
        puppet.setPixelsPerUnit(pixels);
        // The mesh is made again at the new size.
        const std::string again = puppet.file();
        puppet.setFile("");
        puppet.setFile(again);
    }
    if (ImGui::IsItemHovered())
    {
        ImGui::SetTooltip("How many pixels of the drawing are a metre. 0: what the file says.");
    }
    mh::vector3 color = puppet.color();
    if (ImGui::ColorEdit3("Color", &color.x))
    {
        puppet.setColor(color);
    }
    float opacity = puppet.opacity();
    if (ImGui::SliderFloat("Opacity", &opacity, 0.f, 1.f, "%.2f"))
    {
        puppet.setOpacity(opacity);
    }
    bool flip = puppet.flipX();
    if (ImGui::Checkbox("Flip X", &flip))
    {
        puppet.setFlipX(flip);
    }
    int order = puppet.sortingOrder();
    if (ImGui::DragInt("Sorting order", &order, 1.f, -100000, 100000))
    {
        puppet.setSortingOrder(order);
    }
    bool lit = puppet.lit();
    if (ImGui::Checkbox("Lit", &lit))
    {
        puppet.setLit(lit);
    }
    if (ImGui::IsItemHovered())
    {
        ImGui::SetTooltip("Drawn with the scene's light, style, fog and shadows, and casting one.\nIts edges turn hard: the pieces are cut out at half opacity.");
    }
    float wrap[3] = {puppet.wrap().x, puppet.wrap().y, puppet.wrap().z};
    if (ImGui::DragFloat3("Wrap", wrap, 0.005f, 0.f, 100.f, "%.3f m"))
    {
        puppet.setWrap({wrap[0], wrap[1], wrap[2]});
    }
    if (ImGui::IsItemHovered())
    {
        ImGui::SetTooltip("Wraps the drawing over an ellipsoid of these half sizes, for a face on a 3D head:\nput the node under the head's bone, at the front of the face, facing out, and give\nthe head's half width, half height and half depth. 0 0 0 is flat.");
    }
    if (puppet.wrapped() && !puppet.lit())
    {
        ImGui::TextDisabled("Wrapped on a head it wants Lit, to take the head's light.");
    }
}

void Editor::drawExpressionRigInspector(mh::ExpressionRig& rig)
{
    ImGui::TextWrapped("The dials of a character and the faces made of them. The blend shapes of the meshes under "
                       "this node follow the parameter of their name.");
    ImGui::TextDisabled("%d parameters, %d meshes follow", rig.parameterCount(), rig.meshCount());

    ImGui::Separator();
    ImGui::TextDisabled("Parameters");
    std::string removeParameter;
    for (int i = 0; i < rig.parameterCount(); ++i)
    {
        const mh::ExpressionParameter parameter = *rig.parameterAt(i);
        ImGui::PushID(i);
        float value = parameter.base;
        ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x * 0.5f);
        if (ImGui::SliderFloat(parameter.name.c_str(), &value, parameter.minimum, parameter.maximum, "%.2f"))
        {
            rig.setParameter(parameter.name, value);
        }
        if (ImGui::IsItemHovered())
        {
            ImGui::SetTooltip("%s: %.2f to %.2f, rests at %.2f, drawn at %.2f.\nRight click to remove.",
                parameter.name.c_str(), parameter.minimum, parameter.maximum, parameter.rest, rig.valueAt(i));
        }
        if (ImGui::BeginPopupContextItem("parameter"))
        {
            if (ImGui::MenuItem("Remove"))
            {
                removeParameter = parameter.name;
            }
            ImGui::EndPopup();
        }
        ImGui::PopID();
    }
    if (!removeParameter.empty())
    {
        rig.removeParameter(removeParameter);
    }
    if (ImGui::SmallButton("Reset all"))
    {
        rig.reset();
    }
    ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x * 0.5f);
    ImGui::InputTextWithHint("##newParameter", "new parameter", m_parameterNameEdit, sizeof(m_parameterNameEdit));
    ImGui::SameLine();
    if (ImGui::SmallButton("Add") && m_parameterNameEdit[0] != '\0')
    {
        rig.addParameter(m_parameterNameEdit, 0.f, 1.f, 0.f);
        m_parameterNameEdit[0] = '\0';
    }

    // The soft parts: places of a face a parameter moves with no blend shape made for them.
    ImGui::Separator();
    ImGui::TextDisabled("Soft parts");
    if (ImGui::IsItemHovered())
    {
        ImGui::SetTooltip("A cheek that puffs out, a lip that pouts: every vertex within Radius of Center moves with\n"
                          "the parameter, most at the centre and none at the rim. Push is out along the surface, Shift\n"
                          "any way. All four are in the mesh's own space and units.");
    }
    {
        std::vector<mh::ExpressionDeformer> deformers = rig.deformers();
        bool deformersChanged = false;
        int removedDeformer = -1;
        for (std::size_t d = 0; d < deformers.size(); ++d)
        {
            mh::ExpressionDeformer& deformer = deformers[d];
            ImGui::PushID(3000 + static_cast<int>(d));
            if (ImGui::TreeNode("soft", "%s (%d vertices)", deformer.parameter.c_str(), rig.deformerVertices(static_cast<int>(d))))
            {
                if (ImGui::BeginCombo("Parameter", deformer.parameter.c_str()))
                {
                    for (int i = 0; i < rig.parameterCount(); ++i)
                    {
                        const std::string& name = rig.parameterAt(i)->name;
                        if (ImGui::Selectable(name.c_str(), name == deformer.parameter) && name != deformer.parameter)
                        {
                            deformer.parameter = name;
                            deformersChanged = true;
                        }
                    }
                    ImGui::EndCombo();
                }
                char meshName[128];
                std::snprintf(meshName, sizeof(meshName), "%s", deformer.mesh.c_str());
                if (ImGui::InputTextWithHint("Mesh node", "every mesh", meshName, sizeof(meshName)))
                {
                    deformer.mesh = meshName;
                    deformersChanged = true;
                }
                if (ImGui::IsItemHovered())
                {
                    ImGui::SetTooltip("The name of the node whose mesh it moves. Empty: every mesh under the rig that is there.");
                }
                float center[3] = {deformer.center.x, deformer.center.y, deformer.center.z};
                if (ImGui::DragFloat3("Center", center, 0.001f, 0.f, 0.f, "%.4f"))
                {
                    deformer.center = {center[0], center[1], center[2]};
                    deformersChanged = true;
                }
                deformersChanged |=
                    ImGui::DragFloat("Radius", &deformer.radius, 0.0005f, 0.0001f, 100000.f, "%.4f", ImGuiSliderFlags_AlwaysClamp);
                deformersChanged |= ImGui::DragFloat("Push", &deformer.push, 0.0002f, 0.f, 0.f, "%.4f");
                if (ImGui::IsItemHovered())
                {
                    ImGui::SetTooltip("How far out along the surface the centre goes with the parameter at 1. Under 0 it sinks.");
                }
                float shift[3] = {deformer.shift.x, deformer.shift.y, deformer.shift.z};
                if (ImGui::DragFloat3("Shift", shift, 0.0002f, 0.f, 0.f, "%.4f"))
                {
                    deformer.shift = {shift[0], shift[1], shift[2]};
                    deformersChanged = true;
                }
                if (ImGui::SmallButton("Remove"))
                {
                    removedDeformer = static_cast<int>(d);
                }
                ImGui::TreePop();
            }
            ImGui::PopID();
        }
        if (removedDeformer >= 0)
        {
            deformers.erase(deformers.begin() + removedDeformer);
            deformersChanged = true;
        }
        if (rig.parameterCount() > 0)
        {
            if (ImGui::SmallButton("Add soft part"))
            {
                // On the last parameter, the one just added; the combo changes it.
                mh::ExpressionDeformer made;
                made.parameter = rig.parameterAt(rig.parameterCount() - 1)->name;
                made.push = 0.01f;
                deformers.push_back(made);
                deformersChanged = true;
            }
        }
        else
        {
            ImGui::TextDisabled("Add a parameter first: a soft part moves with one.");
        }
        if (deformersChanged)
        {
            rig.setDeformers(std::move(deformers));
        }
    }

    // What it does by itself. Which parameters each part moves is set in the puppet's file
    // or over MCP; here, how it does it.
    if (rig.alive())
    {
        ImGui::Separator();
        ImGui::TextDisabled("By itself");
        mh::ExpressionLife life = rig.life();
        bool changed = false;
        if (!life.blink.empty())
        {
            changed |= ImGui::DragFloat("Blink every", &life.blinkInterval, 0.05f, 0.2f, 60.f, "%.1f s");
            if (ImGui::IsItemHovered())
            {
                ImGui::SetTooltip("About this often, never evenly. It shuts %d parameter(s).", static_cast<int>(life.blink.size()));
            }
        }
        if (!life.breathParameter.empty())
        {
            changed |= ImGui::DragFloat("Breath period", &life.breathPeriod, 0.05f, 0.1f, 60.f, "%.1f s");
            changed |= ImGui::DragFloat("Breath amount", &life.breathAmount, 0.01f, -100.f, 100.f, "%.2f");
            if (ImGui::IsItemHovered())
            {
                ImGui::SetTooltip("Added to '%s' at the top of each breath.", life.breathParameter.c_str());
            }
        }
        if (!life.gaze.empty())
        {
            changed |= ImGui::DragFloat("Look speed", &life.gazeSpeed, 0.1f, 0.f, 100.f, "%.1f / s");
            float look[2] = {rig.lookX(), rig.lookY()};
            if (ImGui::SliderFloat2("Look", look, -1.f, 1.f, "%.2f"))
            {
                rig.setLook(look[0], look[1]);
            }
            if (ImGui::IsItemHovered())
            {
                ImGui::SetTooltip("Where it looks: to its right, and up. It moves %d parameter(s).", static_cast<int>(life.gaze.size()));
            }
        }
        for (std::size_t s = 0; s < life.springs.size(); ++s)
        {
            mh::ExpressionSpring& spring = life.springs[s];
            ImGui::PushID(2000 + static_cast<int>(s));
            ImGui::TextDisabled("Swing: %s", spring.output.c_str());
            changed |= ImGui::DragFloat("Swings a second", &spring.frequency, 0.01f, 0.05f, 20.f, "%.2f");
            changed |= ImGui::DragFloat("Damping", &spring.damping, 0.005f, 0.f, 2.f, "%.2f");
            if (ImGui::IsItemHovered())
            {
                ImGui::SetTooltip("How fast the swings die: 0 never, 1 with no swing at all.");
            }
            changed |= ImGui::DragFloat("Amount", &spring.scale, 0.001f, -100.f, 100.f, "%.3f");
            ImGui::PopID();
        }
        if (!life.lipParameter.empty())
        {
            ImGui::TextDisabled("Mouth: %s", life.lipParameter.c_str());
            if (ImGui::IsItemHovered())
            {
                ImGui::SetTooltip("It opens with how loud the Sound on the character is. Open now: %.2f", rig.voice());
            }
            changed |= ImGui::DragFloat("Mouth gain", &life.lipGain, 0.05f, 0.f, 100.f, "%.2f");
            if (ImGui::IsItemHovered())
            {
                ImGui::SetTooltip("How fast it opens with loudness. Higher for a quiet voice.");
            }
            changed |= ImGui::DragFloat("Mouth floor", &life.lipFloor, 0.001f, 0.f, 1.f, "%.3f");
            if (ImGui::IsItemHovered())
            {
                ImGui::SetTooltip("Under this loudness it stays shut: the room's noise.");
            }
            changed |= ImGui::DragFloat("Mouth opens in", &life.lipAttack, 0.005f, 0.f, 2.f, "%.3f s");
            changed |= ImGui::DragFloat("Mouth shuts in", &life.lipRelease, 0.005f, 0.f, 2.f, "%.3f s");
        }
        if (changed)
        {
            rig.setLife(std::move(life));
        }
    }

    ImGui::Separator();
    ImGui::TextDisabled("Expressions");
    std::vector<mh::Expression> expressions = rig.expressions();
    int removed = -1;
    if (ImGui::RadioButton("None", rig.expression().empty()))
    {
        rig.setExpression("");
    }
    for (int i = 0; i < static_cast<int>(expressions.size()); ++i)
    {
        const mh::Expression& expression = expressions[static_cast<std::size_t>(i)];
        ImGui::PushID(1000 + i);
        if (ImGui::RadioButton(expression.name.c_str(), rig.expression() == expression.name))
        {
            rig.setExpression(expression.name);
        }
        if (ImGui::IsItemHovered())
        {
            std::string what;
            for (const mh::ExpressionEntry& entry : expression.entries)
            {
                char line[160];
                std::snprintf(line, sizeof(line), "%s %s %.2f\n", entry.parameter.c_str(),
                    entry.mode == mh::ExpressionMode::Add ? "+" : (entry.mode == mh::ExpressionMode::Multiply ? "x" : "="), entry.value);
                what += line;
            }
            ImGui::SetTooltip("%sRight click to remove.", what.c_str());
        }
        if (ImGui::BeginPopupContextItem("expression"))
        {
            if (ImGui::MenuItem("Remove"))
            {
                removed = i;
            }
            ImGui::EndPopup();
        }
        ImGui::PopID();
    }
    if (removed >= 0)
    {
        expressions.erase(expressions.begin() + removed);
        rig.setExpressions(std::move(expressions));
        expressions = rig.expressions();
    }
    ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x * 0.5f);
    ImGui::InputTextWithHint("##newExpression", "new expression", m_expressionNameEdit, sizeof(m_expressionNameEdit));
    ImGui::SameLine();
    if (ImGui::SmallButton("Save face") && m_expressionNameEdit[0] != '\0')
    {
        // The face as the dials are now: every parameter that is off its rest.
        mh::Expression made;
        made.name = m_expressionNameEdit;
        for (int i = 0; i < rig.parameterCount(); ++i)
        {
            const mh::ExpressionParameter& parameter = *rig.parameterAt(i);
            if (std::fabs(parameter.base - parameter.rest) > 1.0e-4f)
            {
                made.entries.push_back({parameter.name, parameter.base, mh::ExpressionMode::Set});
            }
        }
        bool replaced = false;
        for (mh::Expression& existing : expressions)
        {
            if (existing.name == made.name)
            {
                existing = made;
                replaced = true;
            }
        }
        if (!replaced)
        {
            expressions.push_back(made);
        }
        rig.setExpressions(std::move(expressions));
        // The dials go back to rest and the new face goes on, so it is seen as saved.
        rig.reset();
        rig.setExpression(m_expressionNameEdit, 0.f);
        m_expressionNameEdit[0] = '\0';
    }
    if (ImGui::IsItemHovered())
    {
        ImGui::SetTooltip("Keeps the parameters that are off their rest as an expression of that name,\nand puts the dials back to rest.");
    }
}

void Editor::drawLiquidVolumeInspector(mh::LiquidVolume& liquid)
{
    ImGui::TextWrapped("A liquid simulated on the GPU as particles: it pours, splashes and fills what holds it. "
                       "Static colliders are its ground; it never leaves its box. It runs in Play and in the game.");
    mh::vector3 extents = liquid.extents();
    if (ImGui::DragFloat3("Half size", &extents.x, 0.1f, 0.5f, 500.f, "%.1f"))
    {
        liquid.setExtents(extents);
    }
    if (ImGui::IsItemHovered())
    {
        ImGui::SetTooltip("The box it lives in, around the node. Rotation and scale are not read.");
    }
    float cell = liquid.cellSize();
    if (ImGui::DragFloat("Cell", &cell, 0.005f, 0.01f, 5.f, "%.3f m"))
    {
        liquid.setCellSize(cell);
    }
    if (ImGui::IsItemHovered())
    {
        ImGui::SetTooltip("The detail of the liquid. The box takes about two million cells at most:\na larger box takes larger cells.");
    }
    int capacity = liquid.capacity();
    if (ImGui::DragInt("Particles", &capacity, 1024.f, 1024, 1048576))
    {
        liquid.setCapacity(capacity);
    }
    if (ImGui::IsItemHovered())
    {
        const float cubic = static_cast<float>(liquid.capacity()) / liquid.restDensity() * cell * cell * cell;
        ImGui::SetTooltip("All the liquid there can be: %.1f cubic metres at this cell.", cubic);
    }

    ImGui::Separator();
    ImGui::TextDisabled("The liquid");
    float value = liquid.viscosity();
    if (ImGui::DragFloat("Viscosity", &value, 0.01f, 0.f, 4.f, "%.2f"))
    {
        liquid.setViscosity(value);
    }
    if (ImGui::IsItemHovered())
    {
        ImGui::SetTooltip("0 water, 1 and more honey. Higher also calms a pool sooner.");
    }
    value = liquid.stiffness();
    if (ImGui::DragFloat("Stiffness", &value, 0.05f, 0.1f, 12.f, "%.2f"))
    {
        liquid.setStiffness(value);
    }
    if (ImGui::IsItemHovered())
    {
        ImGui::SetTooltip("How hard it resists being squeezed. Higher is livelier; too high and it shakes.");
    }
    value = liquid.gravityScale();
    if (ImGui::DragFloat("Gravity", &value, 0.01f, -4.f, 4.f, "%.2f"))
    {
        liquid.setGravityScale(value);
    }
    value = liquid.spread();
    if (ImGui::DragFloat("Thin layers run", &value, 0.01f, 0.f, 2.f, "%.2f"))
    {
        liquid.setSpread(value);
    }
    if (ImGui::IsItemHovered())
    {
        ImGui::SetTooltip(
            "Liquid less than a cell deep cannot push itself apart: at 0 what lands on a flat stone stays there\n"
            "in a heap, as honey would. Above 0 it runs as a sheet of water does, to the edge and off it.\n"
            "1 is water. Not read by sand.");
    }
    bool granular = liquid.granular();
    if (ImGui::Checkbox("Granular (sand)", &granular))
    {
        liquid.setGranular(granular);
    }
    if (ImGui::IsItemHovered())
    {
        ImGui::SetTooltip(
            "Sand, gravel or earth instead of a liquid: it stands in a heap, a blade pushes it and a bucket\n"
            "carries it. Box colliders that move are met as the boxes they are. Drawn opaque, with a grain.");
    }
    if (granular)
    {
        value = liquid.frictionAngle();
        if (ImGui::DragFloat("Friction angle", &value, 0.25f, 5.f, 60.f, "%.1f deg"))
        {
            liquid.setFrictionAngle(value);
        }
        if (ImGui::IsItemHovered())
        {
            ImGui::SetTooltip("The slope a heap of it rests at. Dry sand 30 to 35, gravel 40.");
        }
        value = liquid.cohesion();
        if (ImGui::DragFloat("Cohesion", &value, 0.01f, 0.f, 4.f, "%.2f"))
        {
            liquid.setCohesion(value);
        }
        if (ImGui::IsItemHovered())
        {
            ImGui::SetTooltip("How it holds together with no weight on it, as wet sand does. 0 dry.");
        }
        bool cast = liquid.castShadows();
        if (ImGui::Checkbox("Cast shadows", &cast))
        {
            liquid.setCastShadows(cast);
        }
        if (ImGui::IsItemHovered())
        {
            ImGui::SetTooltip(
                "The heap shades the ground and what stands by it, under the sun and the spot lights (not the\n"
                "point lights). Their shadow maps are then drawn again every frame where the box reaches.");
        }
    }

    ImGui::Separator();
    ImGui::TextDisabled("Look");
    mh::vector3 color = liquid.color();
    if (ImGui::ColorEdit3("Color", &color.x))
    {
        liquid.setColor(color);
    }
    value = liquid.opacity();
    if (ImGui::DragFloat("Opacity", &value, 0.02f, 0.f, 50.f, "%.2f / m"))
    {
        liquid.setOpacity(value);
    }
    if (ImGui::IsItemHovered())
    {
        ImGui::SetTooltip("How fast it hides what is behind it: at 1.5, a metre of it lets a fifth through.");
    }
    value = liquid.refraction();
    if (ImGui::DragFloat("Refraction", &value, 0.01f, 0.f, 4.f, "%.2f"))
    {
        liquid.setRefraction(value);
    }
    {
        bool waves = liquid.waveRefraction();
        if (ImGui::Checkbox("Refract by waves only", &waves))
        {
            liquid.setWaveRefraction(waves);
        }
        if (ImGui::IsItemHovered())
        {
        ImGui::SetTooltip(
            "Only the waves bend what is seen through it. Still liquid shows what is under it where it is,\n"
            "and what floats on it leaves no outline of itself on the surface. Off: the whole view through it\n"
            "is shifted as well.");
        }
    }
    {
        bool lamps = liquid.localLights();
        if (ImGui::Checkbox("Light by each lamp", &lamps))
        {
            liquid.setLocalLights(lamps);
        }
        if (ImGui::IsItemHovered())
        {
        ImGui::SetTooltip(
            "The point and spot lights light it one by one: each where it reaches the liquid, as bright as it is\n"
            "there, and kept off by what casts its shadow. The six nearest that reach the liquid do.\n"
            "Off: they are taken together at the middle of its box, the same over the whole liquid.");
        }
    }
    value = liquid.reflection();
    if (ImGui::SliderFloat("Reflection", &value, 0.f, 1.f, "%.2f"))
    {
        liquid.setReflection(value);
    }
    if (ImGui::IsItemHovered())
    {
        ImGui::SetTooltip(
            "How much it mirrors what stands round it. 1 is water: a mirror at a low angle, clear from above.\n"
            "It mirrors what the picture shows; for the rest, the light from all round. 0: a sheen of that light only.");
    }
    value = liquid.surfaceLevel();
    if (ImGui::DragFloat("Surface", &value, 0.005f, 0.05f, 0.9f, "%.2f"))
    {
        liquid.setSurfaceLevel(value);
    }
    if (ImGui::IsItemHovered())
    {
        ImGui::SetTooltip("Where the surface is, as a part of the density at rest.\nLower is fatter and keeps thin sheets; higher is leaner.");
    }
    bool particles = liquid.drawParticles();
    if (ImGui::Checkbox("Draw particles", &particles))
    {
        liquid.setDrawParticles(particles);
    }
    if (ImGui::IsItemHovered())
    {
        ImGui::SetTooltip("Each particle as a small solid instead of the surface: to look at the simulation.");
    }

    ImGui::Separator();
    ImGui::TextDisabled("Buoyancy");
    bool floats = liquid.buoyancy();
    if (ImGui::Checkbox("Bodies float", &floats))
    {
        liquid.setBuoyancy(floats);
    }
    if (ImGui::IsItemHovered())
    {
        ImGui::SetTooltip("Dynamic bodies are lifted by the liquid they displace.\nA collider with no mass set is as dense as water: give what should float a mass.");
    }
    value = liquid.density();
    if (ImGui::DragFloat("Density", &value, 5.f, 1.f, 20000.f, "%.0f kg/m3"))
    {
        liquid.setDensity(value);
    }
    value = liquid.drag();
    if (ImGui::DragFloat("Drag", &value, 0.05f, 0.f, 60.f, "%.2f / s"))
    {
        liquid.setDrag(value);
    }

    ImGui::Separator();
    ImGui::TextDisabled("Filled at the start");
    std::vector<mh::LiquidFill> fills = liquid.initialFills();
    bool changed = false;
    int removed = -1;
    for (int i = 0; i < static_cast<int>(fills.size()); ++i)
    {
        ImGui::PushID(i);
        changed |= ImGui::DragFloat3("Center", &fills[static_cast<std::size_t>(i)].center.x, 0.05f);
        changed |= ImGui::DragFloat3("Half size", &fills[static_cast<std::size_t>(i)].halfSize.x, 0.05f, 0.f, 500.f);
        if (ImGui::SmallButton("Remove"))
        {
            removed = i;
        }
        ImGui::Separator();
        ImGui::PopID();
    }
    if (removed >= 0)
    {
        fills.erase(fills.begin() + removed);
        changed = true;
    }
    if (ImGui::SmallButton("Add block"))
    {
        mh::LiquidFill block;
        if (m_selected)
        {
            const mh::Matrix4& world = m_selected->worldMatrix();
            block.center = {world.m[12], world.m[13], world.m[14]};
        }
        fills.push_back(block);
        changed = true;
    }
    if (ImGui::IsItemHovered())
    {
        ImGui::SetTooltip("A block of the world full of liquid when the scene starts. For liquid that keeps\ncoming, add a Liquid emitter under this node.");
    }
    if (changed)
    {
        liquid.setInitialFills(std::move(fills));
    }
}

void Editor::drawLiquidEmitterInspector(mh::LiquidEmitter& emitter)
{
    ImGui::TextWrapped("A tap or a drain for the liquid volume on a node above this one.");
    bool drain = emitter.drain();
    if (ImGui::Checkbox("Drain", &drain))
    {
        emitter.setDrain(drain);
    }
    if (drain)
    {
        float radius = emitter.radius();
        if (ImGui::DragFloat("Radius", &radius, 0.01f, 0.01f, 100.f, "%.2f m"))
        {
            emitter.setRadius(radius);
        }
        if (ImGui::IsItemHovered())
        {
            ImGui::SetTooltip("The liquid within this of the node is taken away.");
        }
    }
    else
    {
        float rate = emitter.rate();
        if (ImGui::DragFloat("Per second", &rate, 10.f, 0.f, 1000000.f, "%.0f"))
        {
            emitter.setRate(rate);
        }
        if (ImGui::IsItemHovered())
        {
            ImGui::SetTooltip("Four particles fill a cell of the volume, by default.");
        }
        mh::vector3 half = emitter.halfSize();
        if (ImGui::DragFloat3("Half size", &half.x, 0.01f, 0.f, 100.f))
        {
            emitter.setHalfSize(half);
        }
        mh::vector3 velocity = emitter.velocity();
        if (ImGui::DragFloat3("Velocity", &velocity.x, 0.05f, -100.f, 100.f, "%.2f m/s"))
        {
            emitter.setVelocity(velocity);
        }
        if (ImGui::IsItemHovered())
        {
            ImGui::SetTooltip("Along the node's own axes: turn the node to aim the stream.");
        }
    }
    bool active = emitter.active();
    if (ImGui::Checkbox("Active", &active))
    {
        emitter.setActive(active);
    }
}

void Editor::drawLiquidSurfaceInspector(mh::LiquidSurface& water)
{
    ImGui::TextWrapped("A sheet of water with waves at the node's height: a lake, a pond, a puddle. What moves "
                       "through it leaves a wake, and where the ground stands over it is the shore. It runs in Play "
                       "and in the game.");
    float half[2] = {water.halfX(), water.halfZ()};
    if (ImGui::DragFloat2("Half X, Z", half, 0.1f, 0.5f, 5000.f, "%.1f"))
    {
        water.setExtents(half[0], half[1]);
    }
    if (ImGui::IsItemHovered())
    {
        ImGui::SetTooltip("The rectangle, around the node. Rotation and scale are not read.");
    }
    float value = water.cellSize();
    if (ImGui::DragFloat("Cell", &value, 0.005f, 0.02f, 10.f, "%.3f m"))
    {
        water.setCellSize(value);
    }
    if (ImGui::IsItemHovered())
    {
        ImGui::SetTooltip("The detail of the waves. 512 cells a side at most: a wider sheet takes larger cells.");
    }

    ImGui::Separator();
    ImGui::TextDisabled("Waves");
    value = water.waveSpeed();
    if (ImGui::DragFloat("Wave speed", &value, 0.05f, 0.1f, 50.f, "%.2f m/s"))
    {
        water.setWaveSpeed(value);
    }
    value = water.damping();
    if (ImGui::DragFloat("Damping", &value, 0.01f, 0.f, 20.f, "%.2f / s"))
    {
        water.setDamping(value);
    }
    if (ImGui::IsItemHovered())
    {
        ImGui::SetTooltip("How fast the waves die. 0: they go on for ever.");
    }
    value = water.maxWave();
    if (ImGui::DragFloat("Max wave", &value, 0.01f, 0.01f, 10.f, "%.2f m"))
    {
        water.setMaxWave(value);
    }
    value = water.push();
    if (ImGui::DragFloat("Push", &value, 0.1f, 0.f, 100.f, "%.1f"))
    {
        water.setPush(value);
    }
    if (ImGui::IsItemHovered())
    {
        ImGui::SetTooltip("How hard what moves through the water pushes it: the size of a wake.");
    }

    ImGui::Separator();
    ImGui::TextDisabled("Look");
    mh::vector3 color = water.color();
    if (ImGui::ColorEdit3("Color", &color.x))
    {
        water.setColor(color);
    }
    value = water.opacity();
    if (ImGui::DragFloat("Opacity", &value, 0.02f, 0.f, 50.f, "%.2f / m"))
    {
        water.setOpacity(value);
    }
    if (ImGui::IsItemHovered())
    {
        ImGui::SetTooltip("How fast it hides what is under it: the shallows stay clear and the deep takes the colour.");
    }
    value = water.refraction();
    if (ImGui::DragFloat("Refraction", &value, 0.01f, 0.f, 4.f, "%.2f"))
    {
        water.setRefraction(value);
    }
    {
        bool waves = water.waveRefraction();
        if (ImGui::Checkbox("Refract by waves only", &waves))
        {
            water.setWaveRefraction(waves);
        }
        if (ImGui::IsItemHovered())
        {
        ImGui::SetTooltip(
            "Only the waves bend what is seen through it. Still liquid shows what is under it where it is,\n"
            "and what floats on it leaves no outline of itself on the surface. Off: the whole view through it\n"
            "is shifted as well.");
        }
    }
    {
        bool lamps = water.localLights();
        if (ImGui::Checkbox("Light by each lamp", &lamps))
        {
            water.setLocalLights(lamps);
        }
        if (ImGui::IsItemHovered())
        {
        ImGui::SetTooltip(
            "The point and spot lights light it one by one: each where it reaches the liquid, as bright as it is\n"
            "there, and kept off by what casts its shadow. The six nearest that reach the liquid do.\n"
            "Off: they are taken together at the middle of its box, the same over the whole liquid.");
        }
    }
    value = water.reflection();
    if (ImGui::SliderFloat("Reflection", &value, 0.f, 1.f, "%.2f"))
    {
        water.setReflection(value);
    }
    if (ImGui::IsItemHovered())
    {
        ImGui::SetTooltip(
            "How much it mirrors what stands round it. 1 is water: a mirror at a low angle, clear from above.\n"
            "It mirrors what the picture shows; for the rest, the light from all round. 0: a sheen of that light only.");
    }

    ImGui::Separator();
    ImGui::TextDisabled("Buoyancy");
    bool floats = water.buoyancy();
    if (ImGui::Checkbox("Bodies float", &floats))
    {
        water.setBuoyancy(floats);
    }
    if (ImGui::IsItemHovered())
    {
        ImGui::SetTooltip("Dynamic bodies are lifted by the water they displace.\nA collider with no mass set is as dense as water: give what should float a mass.");
    }
    value = water.density();
    if (ImGui::DragFloat("Density", &value, 5.f, 1.f, 20000.f, "%.0f kg/m3"))
    {
        water.setDensity(value);
    }
    value = water.drag();
    if (ImGui::DragFloat("Drag", &value, 0.05f, 0.f, 60.f, "%.2f / s"))
    {
        water.setDrag(value);
    }
}

void Editor::drawVirtualGeometryInspector(mh::VirtualGeometry& object)
{
    ImGui::TextWrapped("A dense mesh drawn by clusters, at the detail each part of it needs from where it is seen. "
                       "It takes no pose, and its materials are not transparent.");
    const std::string meshId = object.meshId();
    const auto virtualized = [this](const std::string& id) {
        const LibraryAsset* asset = libraryAsset(id, "mesh");
        return asset && asset->virtualGeometry;
    };
    if (ImGui::BeginCombo("Mesh", meshId.empty() ? "(none)" : meshId.c_str()))
    {
        if (ImGui::Selectable("(none)", meshId.empty()))
        {
            object.setMeshId("");
        }
        // The meshes of the scene, then the rest of the library; the ones with clusters say so.
        for (const auto& id : scene().meshAssetIds())
        {
            const std::string label = virtualized(id) ? id + " (virtualized)" : id;
            if (ImGui::Selectable(label.c_str(), id == meshId) && ensureMeshInScene(id))
            {
                object.setMeshId(id);
            }
        }
        for (const auto& asset : m_library.assets())
        {
            if (asset.type != "mesh" || scene().hasAsset(asset.id))
            {
                continue;
            }
            const std::string label = asset.id + (asset.virtualGeometry ? " (library, virtualized)" : " (library)");
            if (ImGui::Selectable(label.c_str(), false) && ensureMeshInScene(asset.id))
            {
                object.setMeshId(asset.id);
            }
        }
        ImGui::EndCombo();
    }
    if (!meshId.empty())
    {
        if (const std::shared_ptr<const mh::VirtualMeshData>& data = object.data())
        {
            ImGui::TextDisabled(
                "%u triangles in %u clusters and %u pages; the coarse form has %u.",
                data->sourceTriangles,
                static_cast<unsigned>(data->clusters.size()),
                static_cast<unsigned>(data->pages.size()),
                static_cast<unsigned>(data->proxyIndices.size() / 3));
        }
        else if (!virtualized(meshId))
        {
            ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(1.f, 0.75f, 0.3f, 1.f));
            ImGui::TextWrapped("This mesh has no virtualized form: it is drawn whole, as a mesh object draws it.");
            ImGui::PopStyleColor();
            ImGui::BeginDisabled(m_prefabEdit);
            if (ImGui::Button("Virtualize mesh"))
            {
                nlohmann::json cooked;
                std::string why;
                setMeshVirtual(meshId, true, cooked, why);
            }
            ImGui::EndDisabled();
            if (ImGui::IsItemHovered())
            {
                ImGui::SetTooltip("Cooks the mesh's clusters beside its file, as the mesh's own\n"
                                  "\"Virtualized geometry\" checkbox in the library does.");
            }
        }
    }

    // A material for each part of the mesh, as a mesh node has them.
    const mh::Mesh* mesh = meshId.empty() ? nullptr : scene().mesh(meshId);
    const std::size_t slots = mesh && !mesh->subMeshes().empty() ? mesh->subMeshes().size() : 1;
    std::vector<std::string> materials = object.materialIds();
    bool materialsChanged = false;
    for (std::size_t slot = 0; slot < slots; ++slot)
    {
        const std::string current = slot < materials.size() ? materials[slot] : std::string();
        const char* none = slot == 0 ? "(untextured)" : "(as the first)";
        const std::string label = slots == 1 ? std::string("Material") : "Material " + std::to_string(slot);
        if (ImGui::BeginCombo(label.c_str(), current.empty() ? none : current.c_str()))
        {
            std::string chosen = current;
            bool picked = false;
            if (ImGui::Selectable(none, current.empty()))
            {
                chosen.clear();
                picked = true;
            }
            for (const auto& id : scene().materialAssetIds())
            {
                if (ImGui::Selectable(id.c_str(), id == current) && ensureMaterialInScene(id))
                {
                    chosen = id;
                    picked = true;
                }
            }
            for (const auto& asset : m_library.assets())
            {
                if (asset.type != "material" || scene().hasAsset(asset.id))
                {
                    continue;
                }
                const std::string entry = asset.id + " (library)";
                if (ImGui::Selectable(entry.c_str(), false) && ensureMaterialInScene(asset.id))
                {
                    chosen = asset.id;
                    picked = true;
                }
            }
            if (picked)
            {
                if (materials.size() <= slot)
                {
                    materials.resize(slot + 1);
                }
                materials[slot] = chosen;
                materialsChanged = true;
            }
            ImGui::EndCombo();
        }
    }
    if (ImGui::IsItemHovered())
    {
        ImGui::SetTooltip("Opaque or cutout, with one side or two. A transparent material is drawn solid.");
    }
    if (materialsChanged)
    {
        while (!materials.empty() && materials.back().empty())
        {
            materials.pop_back();
        }
        object.setMaterialIds(std::move(materials));
    }

    float pixelError = object.pixelError();
    if (ImGui::SliderFloat("Pixel error", &pixelError, 0.25f, 64.f, "%.2f px", ImGuiSliderFlags_Logarithmic))
    {
        object.setPixelError(pixelError);
    }
    if (ImGui::IsItemHovered())
    {
        ImGui::SetTooltip("How large an error is let go, in pixels on the screen. 1 by default;\na larger one draws fewer triangles.");
    }
    bool cast = object.castShadows();
    if (ImGui::Checkbox("Cast shadows", &cast))
    {
        object.setCastShadows(cast);
    }
    if (ImGui::IsItemHovered())
    {
        ImGui::SetTooltip("The coarse form of the mesh casts it.");
    }

    if (ImGui::TreeNode("Effects"))
    {
        float dissolve = object.dissolve();
        if (ImGui::SliderFloat("Dissolve", &dissolve, 0.f, 1.f))
        {
            object.setDissolve(dissolve);
        }
        int style = static_cast<int>(object.dissolveStyle());
        const char* styles[] = {"Points", "Edge", "Chunks", "Sweep", "Noise"};
        if (ImGui::Combo("Dissolve style", &style, styles, 5))
        {
            object.setDissolveStyle(static_cast<mh::DissolveStyle>(style));
        }
        if (object.dissolveStyle() == mh::DissolveStyle::Edge || object.dissolveStyle() == mh::DissolveStyle::Sweep ||
            object.dissolveStyle() == mh::DissolveStyle::Noise)
        {
            const mh::vector3 edge = object.dissolveEdgeColor();
            float rgb[3] = {edge.x, edge.y, edge.z};
            if (ImGui::ColorEdit3("Edge color", rgb))
            {
                object.setDissolveEdgeColor(mh::vector3{rgb[0], rgb[1], rgb[2]});
            }
        }
        float highlight = object.highlight();
        if (ImGui::SliderFloat("Highlight", &highlight, 0.f, 1.f))
        {
            object.setHighlight(highlight);
        }
        const mh::vector3 highlightColor = object.highlightColor();
        float highlightRgb[3] = {highlightColor.x, highlightColor.y, highlightColor.z};
        if (ImGui::ColorEdit3("Highlight color", highlightRgb))
        {
            object.setHighlightColor(mh::vector3{highlightRgb[0], highlightRgb[1], highlightRgb[2]});
        }
        bool outline = object.outline();
        if (ImGui::Checkbox("Outline", &outline))
        {
            object.setOutline(outline);
        }
        const mh::vector3 outlineColor = object.outlineColor();
        float outlineRgb[3] = {outlineColor.x, outlineColor.y, outlineColor.z};
        if (ImGui::ColorEdit3("Outline color", outlineRgb))
        {
            object.setOutlineColor(mh::vector3{outlineRgb[0], outlineRgb[1], outlineRgb[2]});
        }
        ImGui::TextDisabled("Saved on this node. While one is on, the rasterizer draws every cluster of it.");
        ImGui::TreePop();
    }

    ImGui::BeginDisabled(meshId.empty());
    if (ImGui::Button("Draw as a mesh"))
    {
        m_pendingOp = HierarchyOp::VirtualToMesh;
        m_pendingOpNode = object.node();
    }
    ImGui::EndDisabled();
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
    {
        ImGui::SetTooltip("Replaces this with a mesh object of the same mesh and materials, drawn whole.\n"
                          "It keeps the dissolve, the highlight and the outline; the pixel error is not kept.");
    }
}

void Editor::drawMeshInstancesInspector(mh::MeshInstances& copies)
{
    ImGui::TextWrapped("One mesh drawn many times in one call. The copies are not nodes: no collider, no "
                       "behaviour, no selection of their own, and all of them are drawn while the node is active.");
    const std::string meshId = copies.meshId();
    if (ImGui::BeginCombo("Mesh", meshId.empty() ? "(none)" : meshId.c_str()))
    {
        if (ImGui::Selectable("(none)", meshId.empty()))
        {
            copies.setMeshId("");
        }
        for (const auto& id : scene().meshAssetIds())
        {
            if (ImGui::Selectable(id.c_str(), id == meshId) && ensureMeshInScene(id))
            {
                copies.setMeshId(id);
            }
        }
        ImGui::EndCombo();
    }
    if (ImGui::IsItemHovered())
    {
        ImGui::SetTooltip("Drawn as authored: no pose and no level of detail.");
    }

    // A material for each part of the mesh, as a mesh node has them.
    const mh::Mesh* mesh = meshId.empty() ? nullptr : scene().mesh(meshId);
    const std::size_t slots = mesh && !mesh->subMeshes().empty() ? mesh->subMeshes().size() : 1;
    std::vector<std::string> materials = copies.materialIds();
    bool materialsChanged = false;
    for (std::size_t slot = 0; slot < slots; ++slot)
    {
        const std::string current = slot < materials.size() ? materials[slot] : std::string();
        const char* none = slot == 0 ? "(untextured)" : "(as the first)";
        const std::string label = slots == 1 ? std::string("Material") : "Material " + std::to_string(slot);
        if (ImGui::BeginCombo(label.c_str(), current.empty() ? none : current.c_str()))
        {
            std::string chosen = current;
            bool picked = false;
            if (ImGui::Selectable(none, current.empty()))
            {
                chosen.clear();
                picked = true;
            }
            for (const auto& id : scene().materialAssetIds())
            {
                if (ImGui::Selectable(id.c_str(), id == current) && ensureMaterialInScene(id))
                {
                    chosen = id;
                    picked = true;
                }
            }
            if (picked)
            {
                if (materials.size() <= slot)
                {
                    materials.resize(slot + 1);
                }
                materials[slot] = chosen;
                materialsChanged = true;
            }
            ImGui::EndCombo();
        }
    }
    if (ImGui::IsItemHovered())
    {
        ImGui::SetTooltip("Opaque materials only: a blended one is not drawn here.");
    }
    if (materialsChanged)
    {
        while (!materials.empty() && materials.back().empty())
        {
            materials.pop_back();
        }
        copies.setMaterialIds(std::move(materials));
    }
    bool cast = copies.castShadows();
    if (ImGui::Checkbox("Cast shadows", &cast))
    {
        copies.setCastShadows(cast);
    }

    ImGui::Separator();
    ImGui::Text("Copies: %d", copies.count());
    if (ImGui::Button("Add copy"))
    {
        // Beside the last, so it is seen and not under it.
        mh::MeshInstance added = copies.count() > 0 ? copies.instance(copies.count() - 1) : mh::MeshInstance{};
        if (copies.count() > 0)
        {
            added.position.x += 1.f;
        }
        copies.add(added);
    }
    ImGui::SameLine();
    if (ImGui::Button("Remove all") && copies.count() > 0)
    {
        copies.clear();
    }
    // By hand up to here; a long list is set by a script or by MCP (set_mesh_instances).
    constexpr int kListed = 64;
    if (copies.count() > kListed)
    {
        ImGui::TextDisabled("Lists of more than %d are edited by MCP (set_mesh_instances) or a behaviour.", kListed);
        return;
    }
    int removed = -1;
    for (int index = 0; index < copies.count(); ++index)
    {
        ImGui::PushID(index);
        if (ImGui::TreeNode("copy", "Copy %d", index))
        {
            mh::MeshInstance copy = copies.instance(index);
            bool changed = ImGui::DragFloat3("Position", &copy.position.x, 0.05f);
            mh::vector3 euler = copy.rotation.toEulerYXZ();
            if (ImGui::DragFloat3("Rotation", &euler.x, 0.5f))
            {
                copy.rotation = mh::quaternion::fromEulerYXZ(euler);
                changed = true;
            }
            changed = ImGui::DragFloat3("Scale", &copy.scale.x, 0.01f) || changed;
            if (changed)
            {
                copies.set(index, copy);
            }
            if (ImGui::Button("Remove"))
            {
                removed = index;
            }
            ImGui::TreePop();
        }
        ImGui::PopID();
    }
    if (removed >= 0)
    {
        copies.remove(removed);
    }
}

void Editor::drawSwarmInspector(mh::Swarm& swarm)
{
    ImGui::TextWrapped("A crowd simulated on the GPU: agents walk to the goal, pile up against walls and climb over. "
                       "Static colliders are its ground and its walls.");
    mh::vector3 extents = swarm.extents();
    if (ImGui::DragFloat3("Half size", &extents.x, 0.5f, 1.f, 2000.f, "%.1f"))
    {
        swarm.setExtents(extents);
    }
    if (ImGui::IsItemHovered())
    {
        ImGui::SetTooltip("The box they live in, around the node. Rotation and scale are not read.");
    }
    int capacity = swarm.capacity();
    if (ImGui::DragInt("Most agents", &capacity, 64.f, 64, 262144))
    {
        swarm.setCapacity(capacity);
    }
    int total = swarm.totalLimit();
    if (ImGui::DragInt("Total in the level", &total, 10.f, 0, 10000000))
    {
        swarm.setTotalLimit(total);
    }
    if (ImGui::IsItemHovered())
    {
        ImGui::SetTooltip(
            "How many there will ever be, the dead counted: once that many have come in, from every\n"
            "spawner together, no more come. 0 is without end. \"Most agents\" is how many at once.");
    }
    float cell = swarm.cellSize();
    if (ImGui::DragFloat("Map cell", &cell, 0.01f, 0.1f, 8.f, "%.2f m"))
    {
        swarm.setCellSize(cell);
    }
    mh::vector3 goal = swarm.goal();
    if (ImGui::DragFloat3("Goal", &goal.x, 0.1f))
    {
        swarm.setGoal(goal);
    }
    if (ImGui::IsItemHovered())
    {
        ImGui::SetTooltip("Where they go, in the world.");
    }

    ImGui::Separator();
    ImGui::TextDisabled("Agents");
    float value = swarm.agentRadius();
    if (ImGui::DragFloat("Radius", &value, 0.01f, 0.05f, 4.f, "%.2f m"))
    {
        swarm.setAgentRadius(value);
    }
    value = swarm.agentHeight();
    if (ImGui::DragFloat("Height", &value, 0.01f, 0.1f, 20.f, "%.2f m"))
    {
        swarm.setAgentHeight(value);
    }
    value = swarm.agentSpeed();
    if (ImGui::DragFloat("Speed", &value, 0.05f, 0.f, 30.f, "%.2f m/s"))
    {
        swarm.setAgentSpeed(value);
    }
    value = swarm.speedVariation();
    if (ImGui::SliderFloat("Speed variation", &value, 0.f, 0.9f))
    {
        swarm.setSpeedVariation(value);
    }
    value = swarm.agentHealth();
    if (ImGui::DragFloat("Health", &value, 1.f, 0.01f, 100000.f, "%.0f"))
    {
        swarm.setAgentHealth(value);
    }
    value = swarm.corpseSeconds();
    if (ImGui::DragFloat("Corpse lies", &value, 0.05f, 0.f, 60.f, "%.1f s"))
    {
        swarm.setCorpseSeconds(value);
    }
    {
        // The states the agents can be put in: a row each.
        if (ImGui::TreeNode("States##SwarmStatuses"))
        {
            ImGui::TextWrapped("What some agents can be put in: fire, ice, tar, poison. A behaviour puts them in one "
                               "(Swarm::applyStatus), or a node named \"SwarmStatus <name>\" with a trigger collider "
                               "does to whoever is inside it.");
            std::vector<mh::SwarmStatusType> types = swarm.statusTypes();
            bool changed = false;
            int removed = -1;
            for (std::size_t s = 0; s < types.size(); ++s)
            {
                ImGui::PushID(static_cast<int>(s));
                mh::SwarmStatusType& type = types[s];
                char name[48] = {};
                std::snprintf(name, sizeof(name), "%s", type.name.c_str());
                if (ImGui::InputText("Name", name, sizeof(name)))
                {
                    type.name = name;
                    changed = true;
                }
                changed = ImGui::DragFloat("Speed", &type.speed, 0.01f, 0.f, 4.f, "x %.2f") || changed;
                if (ImGui::IsItemHovered())
                {
                    ImGui::SetTooltip("The share of its speed an agent in this state walks at: 1 changes nothing, 0 stands still.");
                }
                changed = ImGui::DragFloat("Damage", &type.damage, 0.5f, 0.f, 100000.f, "%.1f / s") || changed;
                changed = ImGui::DragFloat("Lingers", &type.linger, 0.05f, 0.05f, 60.f, "%.2f s") || changed;
                if (ImGui::IsItemHovered())
                {
                    ImGui::SetTooltip("How long the state lasts on an agent after it leaves a zone that gave it.");
                }
                char emitter[64] = {};
                std::snprintf(emitter, sizeof(emitter), "%s", type.emitter.c_str());
                if (ImGui::InputText("Emitter", emitter, sizeof(emitter)))
                {
                    type.emitter = emitter;
                    changed = true;
                }
                if (ImGui::IsItemHovered())
                {
                    ImGui::SetTooltip("What shows the state: the name of a child of this node with a particle emitter,\n"
                                      "which puts particles out at each agent in the state. Give that emitter a rate of 0\n"
                                      "and world space; its Max particles is the most at once. Empty: nothing is shown.");
                }
                if (!type.emitter.empty())
                {
                    changed = ImGui::DragFloat("Rate", &type.rate, 0.1f, 0.f, 200.f, "%.1f / s an agent") || changed;
                }
                changed = ImGui::DragFloat("Attack", &type.attack, 0.01f, 0.f, 16.f, "x %.2f") || changed;
                if (ImGui::IsItemHovered())
                {
                    ImGui::SetTooltip("The share of its damage an agent in this state deals to a target: 0 none (frozen), 1 unchanged.");
                }
                bool spreads = type.spread > 0.f;
                if (ImGui::Checkbox("Spreads", &spreads))
                {
                    type.spread = spreads ? 1.f : 0.f;
                    changed = true;
                }
                if (ImGui::IsItemHovered())
                {
                    ImGui::SetTooltip("An agent that touches one in this state may catch it.");
                }
                if (spreads)
                {
                    changed = ImGui::DragFloat("Chance", &type.spread, 0.02f, 0.01f, 60.f, "%.2f / s") || changed;
                    changed = ImGui::DragFloat("Caught lasts", &type.spreadSeconds, 0.05f, 0.05f, 600.f, "%.2f s") || changed;
                }
                bool tinted = type.tintAmount > 0.f;
                if (ImGui::Checkbox("Tint", &tinted))
                {
                    type.tintAmount = tinted ? 0.6f : 0.f;
                    changed = true;
                }
                if (ImGui::IsItemHovered())
                {
                    ImGui::SetTooltip("An agent in this state is drawn with its material's colour moved towards this one.\n"
                                      "Each tinted state keeps one more set of draws. Rag dolls are not tinted.");
                }
                if (tinted)
                {
                    changed = ImGui::ColorEdit3("Colour", &type.tint.x) || changed;
                    changed = ImGui::SliderFloat("Amount", &type.tintAmount, 0.01f, 1.f, "%.2f") || changed;
                }
                if (ImGui::SmallButton("Remove"))
                {
                    removed = static_cast<int>(s);
                }
                ImGui::Separator();
                ImGui::PopID();
            }
            if (removed >= 0)
            {
                types.erase(types.begin() + removed);
                changed = true;
            }
            if (static_cast<int>(types.size()) < mh::Swarm::kMaxStatusTypes && ImGui::SmallButton("Add a state"))
            {
                mh::SwarmStatusType type;
                type.name = "state" + std::to_string(types.size() + 1);
                types.push_back(std::move(type));
                changed = true;
            }
            if (changed)
            {
                swarm.setStatusTypes(std::move(types));
            }
            ImGui::TreePop();
        }
        bool areas = swarm.navAreas();
        if (ImGui::Checkbox("Mind the navigation areas", &areas))
        {
            swarm.setNavAreas(areas);
        }
        if (ImGui::IsItemHovered())
        {
            ImGui::SetTooltip("Nodes named \"NavArea <cost> ...\" with a trigger box make the ground inside cost that\n"
                              "many times more on the crowd's way to its goal (0: avoided), as on a navigation mesh.");
        }
        bool navFloor = swarm.navMesh();
        if (ImGui::Checkbox("Keep to the navigation's floor", &navFloor))
        {
            swarm.setNavMesh(navFloor);
        }
        if (ImGui::IsItemHovered())
        {
            ImGui::SetTooltip("The crowd's way keeps to the floor of the scene's Navigation: ground that is not its floor\n"
                              "(beside a wall, a gap its agents do not fit through, under a low ceiling) is crossed only\n"
                              "where there is no other way. Read in the game, once the navigation is baked.");
        }
    }
    value = swarm.agentDamage();
    if (ImGui::DragFloat("Agent damage", &value, 0.1f, 0.f, 100000.f, "%.1f / s"))
    {
        swarm.setAgentDamage(value);
    }
    if (ImGui::IsItemHovered())
    {
        ImGui::SetTooltip("What each agent deals a second to a target it reaches. A target is something of the game's\n"
                          "that a behaviour tells the swarm about (Swarm::addTarget) and whose health is the game's:\n"
                          "the swarm adds up the damage (takeTargetDamage). 0: the agents hurt nothing.");
    }
    value = swarm.attackReach();
    if (ImGui::DragFloat("Attack reach", &value, 0.01f, 0.f, 10.f, "%.2f m"))
    {
        swarm.setAttackReach(value);
    }
    value = swarm.attackSeconds();
    if (ImGui::DragFloat("Attack takes", &value, 0.01f, 0.f, 60.f, "%.2f s"))
    {
        swarm.setAttackSeconds(value);
    }
    if (ImGui::IsItemHovered())
    {
        ImGui::SetTooltip("0: an agent hurts a target all the while it touches it, and walks on.\n"
                          "Above 0: an agent that reaches a target stops, turns to it and attacks once every this long,\n"
                          "drawn in the attack clip; each attack lands one blow worth Agent damage times this.");
    }
    if (swarm.attackSeconds() > 0.f)
    {
        value = swarm.attackStrike();
        if (ImGui::SliderFloat("Blow lands at", &value, 0.f, 1.f, "%.2f of the attack"))
        {
            swarm.setAttackStrike(value);
        }
        char attackClip[512];
        std::snprintf(attackClip, sizeof(attackClip), "%s", swarm.attackClip().c_str());
        if (ImGui::InputText("Attack clip", attackClip, sizeof(attackClip)))
        {
            swarm.setAttackClip(attackClip);
        }
        if (ImGui::IsItemHovered())
        {
            ImGui::SetTooltip("A clip file, as the walk clip: played once over each attack. With none, an attacking agent stands in its walk.");
        }
    }
    int ragdolls = swarm.ragdolls();
    if (ImGui::DragInt("Rag dolls", &ragdolls, 1.f, 0, mh::Swarm::kMaxRagdolls))
    {
        swarm.setRagdolls(ragdolls);
    }
    if (ImGui::IsItemHovered())
    {
        ImGui::SetTooltip(
            "How many of the dead can be a rag doll at a time (0: none, they play the death clip).\n"
            "The GPU throws them, tumbles them and stops them at the ground and the walls of the swarm's map.\n"
            "Humanoid models only, by the names of their bones. Shared in equal parts among the models.");
    }

    ImGui::Separator();
    ImGui::TextDisabled("Movement");
    value = swarm.acceleration();
    if (ImGui::DragFloat("Acceleration", &value, 0.1f, 0.f, 100.f))
    {
        swarm.setAcceleration(value);
    }
    value = swarm.stepHeight();
    if (ImGui::DragFloat("Step height", &value, 0.01f, 0.f, 5.f, "%.2f m"))
    {
        swarm.setStepHeight(value);
    }
    if (ImGui::IsItemHovered())
    {
        ImGui::SetTooltip("The tallest step an agent walks up by itself. Anything taller is a wall.");
    }
    value = swarm.climbSpeed();
    if (ImGui::DragFloat("Climb speed", &value, 0.05f, 0.f, 20.f, "%.2f m/s"))
    {
        swarm.setClimbSpeed(value);
    }
    if (ImGui::IsItemHovered())
    {
        ImGui::SetTooltip("How fast they climb over each other at a wall. 0: they never pile up.");
    }
    value = swarm.climbCost();
    if (ImGui::DragFloat("Climb cost", &value, 0.1f, 0.f, 1000.f))
    {
        swarm.setClimbCost(value);
    }
    if (ImGui::IsItemHovered())
    {
        ImGui::SetTooltip("Metres of walking a metre of wall is worth. High: they look for a gap. Low: straight at the wall.");
    }
    value = swarm.patience();
    if (ImGui::DragFloat("Patience", &value, 0.1f, 0.f, 600.f, "%.1f s"))
    {
        swarm.setPatience(value);
    }
    if (ImGui::IsItemHovered())
    {
        ImGui::SetTooltip("How long an agent stands held up in a jam before it takes another way: first the next gap\n"
                          "that is not jammed, and if it is held up there too, over the wall. 0: one way for all.");
    }
    if (swarm.patience() > 0.f)
    {
        value = swarm.crowdCost();
        if (ImGui::DragFloat("Crowd cost", &value, 0.1f, 0.f, 100.f))
        {
            swarm.setCrowdCost(value);
        }
        if (ImGui::IsItemHovered())
        {
            ImGui::SetTooltip("How many times more the ground packed with held up agents costs, to those looking for\n"
                              "another way. High: they leave for a far gap sooner.");
        }
        value = swarm.overClimbCost();
        if (ImGui::DragFloat("Climb cost, out of patience", &value, 0.1f, 0.f, 1000.f))
        {
            swarm.setOverClimbCost(value);
        }
        if (ImGui::IsItemHovered())
        {
            ImGui::SetTooltip("The climb cost for those held up at every gap: low, and they go straight over the wall.");
        }
    }
    value = swarm.pileSlope();
    if (ImGui::DragFloat("Pile slope", &value, 0.01f, 0.25f, 3.f))
    {
        swarm.setPileSlope(value);
    }
    if (ImGui::IsItemHovered())
    {
        ImGui::SetTooltip("Height of the pile for each metre from the wall. Low: a long ramp.");
    }

    ImGui::Separator();
    ImGui::TextDisabled("Drawn as");
    std::string meshId = swarm.meshId();
    if (ImGui::BeginCombo("Model", meshId.empty() ? "(capsule)" : meshId.c_str()))
    {
        if (ImGui::Selectable("(capsule)", meshId.empty()))
        {
            swarm.setModel("", swarm.walkClip(), swarm.deathClip());
        }
        for (const auto& id : scene().meshAssetIds())
        {
            if (ImGui::Selectable(id.c_str(), id == meshId) && ensureMeshInScene(id))
            {
                swarm.setModel(id, swarm.walkClip(), swarm.deathClip());
            }
        }
        ImGui::EndCombo();
    }
    if (ImGui::IsItemHovered())
    {
        ImGui::SetTooltip("A skinned mesh, with one material. A mesh with no skin draws capsules.");
    }
    char clip[512];
    std::snprintf(clip, sizeof(clip), "%s", swarm.walkClip().c_str());
    if (ImGui::InputText("Walk clip", clip, sizeof(clip)))
    {
        swarm.setModel(swarm.meshId(), clip, swarm.deathClip());
    }
    std::snprintf(clip, sizeof(clip), "%s", swarm.deathClip().c_str());
    if (ImGui::InputText("Death clip", clip, sizeof(clip)))
    {
        swarm.setModel(swarm.meshId(), swarm.walkClip(), clip);
    }
    if (ImGui::IsItemHovered())
    {
        ImGui::SetTooltip("Clip files, as an Animator's. With no death clip the dead are laid down where they fall.");
    }
    int poses = swarm.poseCount();
    if (ImGui::SliderInt("Poses", &poses, 1, 64))
    {
        swarm.setPoseCount(poses);
    }
    if (ImGui::IsItemHovered())
    {
        ImGui::SetTooltip("Steps each clip is drawn in. More is smoother and costs two draws each.");
    }
    value = swarm.modelScale();
    if (ImGui::DragFloat("Model scale", &value, 0.01f, 0.001f, 100.f))
    {
        swarm.setModelScale(value);
    }
    value = swarm.modelYaw();
    if (ImGui::DragFloat("Model turn", &value, 1.f, -360.f, 360.f, "%.0f deg"))
    {
        swarm.setModelYaw(value);
    }
    value = swarm.sizeVariation();
    if (ImGui::SliderFloat("Size variation", &value, 0.f, 0.5f))
    {
        swarm.setSizeVariation(value);
    }
    value = swarm.walkRate();
    if (ImGui::DragFloat("Walk rate", &value, 0.01f, 0.f, 10.f))
    {
        swarm.setWalkRate(value);
    }
    value = swarm.lodDistance();
    if (ImGui::DragFloat("Coarse beyond", &value, 0.5f, 0.f, 5000.f, "%.0f m"))
    {
        swarm.setLodDistance(value);
    }
    value = swarm.drawDistance();
    if (ImGui::DragFloat("Not drawn beyond", &value, 1.f, 1.f, 20000.f, "%.0f m"))
    {
        swarm.setDrawDistance(value);
    }
    bool shadows = swarm.castShadows();
    if (ImGui::Checkbox("Near agents cast shadows", &shadows))
    {
        swarm.setCastShadows(shadows);
    }
    ImGui::BeginDisabled(!shadows);
    value = swarm.shadowDistance();
    if (ImGui::DragFloat("Shadows up to", &value, 0.5f, 0.f, 5000.f, value > 0.f ? "%.0f m" : "as coarse"))
    {
        swarm.setShadowDistance(value);
    }
    ImGui::EndDisabled();
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
    {
        ImGui::SetTooltip(
            "Agents nearer than this cast shadows. 0: those drawn whole (Coarse beyond).\n"
            "Shadows cost as much as drawing them again: a short distance is the first thing to try.");
    }
    value = swarm.animationDistance();
    if (ImGui::DragFloat("Still beyond", &value, 0.5f, 0.f, 5000.f, value > 0.f ? "%.0f m" : "never"))
    {
        swarm.setAnimationDistance(value);
    }
    if (ImGui::IsItemHovered())
    {
        ImGui::SetTooltip(
            "Farther than this an agent does not walk through the poses: it stands in a still one.\n"
            "It still moves, is hurt and dies. 0: every agent walks. This saves draws, not work for\n"
            "each agent: where they walk, every model costs a draw for each pose; where they do not,\n"
            "Still poses + 1. Each different distance here (coarse, shadows, still) starts one more\n"
            "level with its own draws, so equal distances are cheaper.");
    }
    ImGui::BeginDisabled(!(swarm.animationDistance() > 0.f));
    int farPoses = swarm.farPoses();
    if (ImGui::SliderInt("Still poses", &farPoses, 1, 4))
    {
        swarm.setFarPoses(farPoses);
    }
    ImGui::EndDisabled();
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
    {
        ImGui::SetTooltip("How many poses of the walk the still agents are given, so they are not all one figure.");
    }
    ImGui::TextDisabled("Distances are multiplied by the project's LOD bias.");
    std::string material = swarm.materialId();
    if (drawSoftBodyMaterialCombo(material))
    {
        swarm.setMaterialId(material);
    }

    ImGui::Separator();
    ImGui::TextDisabled("More models");
    if (ImGui::IsItemHovered())
    {
        ImGui::SetTooltip(
            "Each agent is drawn as one of the models, Model and these, in equal shares.\n"
            "They share the clips, and each costs the draws of one: lower Poses as the list grows.");
    }
    std::vector<mh::SwarmVariant> variants = swarm.variants();
    bool variantsChanged = false;
    int removeVariant = -1;
    for (std::size_t i = 0; i < variants.size(); ++i)
    {
        ImGui::PushID(static_cast<int>(i) + 5000);
        if (ImGui::BeginCombo("Model", variants[i].meshId.c_str()))
        {
            for (const auto& id : scene().meshAssetIds())
            {
                if (ImGui::Selectable(id.c_str(), id == variants[i].meshId) && ensureMeshInScene(id))
                {
                    variants[i].meshId = id;
                    variantsChanged = true;
                }
            }
            ImGui::EndCombo();
        }
        if (ImGui::BeginCombo("Its material", variants[i].materialId.empty() ? "(the swarm's)" : variants[i].materialId.c_str()))
        {
            if (ImGui::Selectable("(the swarm's)", variants[i].materialId.empty()))
            {
                variants[i].materialId.clear();
                variantsChanged = true;
            }
            for (const auto& id : scene().materialAssetIds())
            {
                if (ImGui::Selectable(id.c_str(), id == variants[i].materialId) && ensureMaterialInScene(id))
                {
                    variants[i].materialId = id;
                    variantsChanged = true;
                }
            }
            ImGui::EndCombo();
        }
        if (ImGui::SmallButton("Remove model"))
        {
            removeVariant = static_cast<int>(i);
        }
        ImGui::PopID();
    }
    if (removeVariant >= 0)
    {
        variants.erase(variants.begin() + removeVariant);
        variantsChanged = true;
    }
    if (variants.size() < static_cast<std::size_t>(mh::Swarm::kMaxVariants) && ImGui::BeginCombo("Add model", "(choose a mesh)"))
    {
        for (const auto& id : scene().meshAssetIds())
        {
            if (ImGui::Selectable(id.c_str(), false) && ensureMeshInScene(id))
            {
                variants.push_back({id, {}});
                variantsChanged = true;
            }
        }
        ImGui::EndCombo();
    }
    if (variantsChanged)
    {
        swarm.setVariants(std::move(variants));
    }

    ImGui::Separator();
    ImGui::TextDisabled("There at the start");
    std::vector<mh::SwarmSpawn> spawns = swarm.initialSpawns();
    bool changed = false;
    int remove = -1;
    for (std::size_t i = 0; i < spawns.size(); ++i)
    {
        ImGui::PushID(static_cast<int>(i));
        changed = ImGui::DragFloat3("Centre", &spawns[i].center.x, 0.1f) || changed;
        changed = ImGui::DragFloat3("Half size", &spawns[i].halfSize.x, 0.1f, 0.f, 2000.f) || changed;
        changed = ImGui::DragInt("Agents", &spawns[i].count, 8.f, 0, 262144) || changed;
        if (ImGui::SmallButton("Remove"))
        {
            remove = static_cast<int>(i);
        }
        ImGui::Separator();
        ImGui::PopID();
    }
    if (remove >= 0)
    {
        spawns.erase(spawns.begin() + remove);
        changed = true;
    }
    if (ImGui::SmallButton("Add a batch"))
    {
        mh::SwarmSpawn batch;
        batch.center = swarm.goal();
        batch.halfSize = {5.f, 0.f, 5.f};
        batch.count = 100;
        spawns.push_back(batch);
        changed = true;
    }
    if (changed)
    {
        swarm.setInitialSpawns(std::move(spawns));
    }
    ImGui::TextDisabled("It runs in Play. Here it shows its box, goal and batches.");
}

void Editor::drawSwarmSpawnerInspector(mh::SwarmSpawner& spawner)
{
    ImGui::TextWrapped("Puts agents into the swarm on a node above this one, a few at a time.");
    float rate = spawner.rate();
    if (ImGui::DragFloat("Agents a second", &rate, 0.5f, 0.f, 100000.f, "%.1f"))
    {
        spawner.setRate(rate);
    }
    mh::vector3 half = spawner.halfSize();
    if (ImGui::DragFloat3("Half size", &half.x, 0.1f, 0.f, 2000.f))
    {
        spawner.setHalfSize(half);
    }
    int limit = spawner.limit();
    if (ImGui::DragInt("Limit", &limit, 8.f, 0, 10000000))
    {
        spawner.setLimit(limit);
    }
    if (ImGui::IsItemHovered())
    {
        ImGui::SetTooltip("How many in all. 0: without end.");
    }
    bool active = spawner.active();
    if (ImGui::Checkbox("Active", &active))
    {
        spawner.setActive(active);
    }
}

void Editor::drawNavigationInspector(mh::Navigation& navigation)
{
    ImGui::TextWrapped("The walkable floor around this node, measured from the colliders that stand still. "
                       "The node is the middle of the area and the height of its floor.");
    int plane = navigation.plane() == mh::NavPlane::XY ? 1 : 0;
    if (ImGui::Combo("Plane", &plane, "XZ (3D floor)\0XY (2D)\0"))
    {
        navigation.setPlane(plane == 1 ? mh::NavPlane::XY : mh::NavPlane::XZ);
    }
    if (ImGui::IsItemHovered())
    {
        ImGui::SetTooltip("XZ: the floor of a 3D world, found with a ray down each cell.\n"
                          "XY: a 2D world, at this node's z. No floor is looked for: a cell is walkable\n"
                          "when an agent's circle there touches no static collider.");
    }
    if (navigation.plane() == mh::NavPlane::XZ)
    {
        int method = navigation.method() == mh::NavMethod::Grid ? 1 : 0;
        if (ImGui::Combo("Method", &method, "Mesh (polygons)\0Grid (cells)\0"))
        {
            navigation.setMethod(method == 1 ? mh::NavMethod::Grid : mh::NavMethod::Mesh);
        }
        if (ImGui::IsItemHovered())
        {
            ImGui::SetTooltip("Mesh: the floor as polygons (Recast and Detour). It follows walls at any angle,\n"
                              "has ramps and floors one above another, and is measured from the colliders' triangles\n"
                              "between Probe down below the node and Probe up above it.\n"
                              "Grid: square cells, one height each, found with a ray down every cell.\n"
                              "With the mesh, a node named \"NavLink ...\" with a child is a way that is not floor\n"
                              "(a drop, a jump, a ladder; \"one way\" in the name for one direction), and a node named\n"
                              "\"NavArea <cost> ...\" with a trigger box makes the floor inside cost that much (0: no floor).");
        }
    }
    mh::vector2 size = navigation.size();
    if (ImGui::DragFloat2("Size", &size.x, 0.5f, 0.1f, 100000.f, "%.1f"))
    {
        navigation.setSize(size);
    }
    if (ImGui::IsItemHovered())
    {
        ImGui::SetTooltip("Width (x) and depth (z) of the area, in metres. It does not turn with the node.");
    }
    float cell = navigation.cellSize();
    if (ImGui::DragFloat("Cell size", &cell, 0.01f, 0.05f, 100.f, "%.2f"))
    {
        navigation.setCellSize(cell);
    }
    if (ImGui::IsItemHovered())
    {
        ImGui::SetTooltip("The side of a cell. Smaller follows walls closer and takes longer to bake:\n"
                          "about half the agent's radius to its whole radius is usual.\n"
                          "A mesh never uses a cell wider than half the agent's radius.");
    }
    float radius = navigation.agentRadius();
    if (ImGui::DragFloat("Agent radius", &radius, 0.01f, 0.01f, 100.f, "%.2f"))
    {
        navigation.setAgentRadius(radius);
    }
    float height = navigation.agentHeight();
    if (ImGui::DragFloat("Agent height", &height, 0.01f, 0.05f, 100.f, "%.2f"))
    {
        navigation.setAgentHeight(height);
    }
    float step = navigation.stepHeight();
    if (ImGui::DragFloat("Step height", &step, 0.01f, 0.f, 100.f, "%.2f"))
    {
        navigation.setStepHeight(step);
    }
    if (ImGui::IsItemHovered())
    {
        ImGui::SetTooltip("The highest step an agent walks up or down between two cells.");
    }
    float up = navigation.probeUp();
    if (ImGui::DragFloat("Probe up", &up, 0.05f, 0.05f, 10000.f, "%.2f"))
    {
        navigation.setProbeUp(up);
    }
    if (ImGui::IsItemHovered())
    {
        ImGui::SetTooltip("How far above the node the ray that looks for the floor starts.\n"
                          "Under a roof, keep it lower than the ceiling; on open ground with hills, raise it to their height.");
    }
    float down = navigation.probeDown();
    if (ImGui::DragFloat("Probe down", &down, 0.05f, 0.05f, 10000.f, "%.2f"))
    {
        navigation.setProbeDown(down);
    }
    if (ImGui::IsItemHovered())
    {
        ImGui::SetTooltip("How far below the node that ray reaches.");
    }
    std::uint32_t mask = navigation.layerMask();
    if (ImGui::TreeNode("Layers##Navigation"))
    {
        for (int i = 0; i < mh::kLayerCount; ++i)
        {
            bool on = (mask & (1u << i)) != 0;
            if (ImGui::Checkbox(mh::kLayerNames[i], &on))
            {
                mask = on ? (mask | (1u << i)) : (mask & ~(1u << i));
                navigation.setLayerMask(mask);
            }
        }
        ImGui::TreePop();
    }
    if (navigation.plane() == mh::NavPlane::XZ && navigation.method() == mh::NavMethod::Mesh)
    {
        bool aside = navigation.bakeInBackground();
        if (ImGui::Checkbox("Bake on another thread", &aside))
        {
            navigation.setBakeInBackground(aside);
        }
        if (ImGui::IsItemHovered())
        {
            ImGui::SetTooltip("While the game runs, the mesh is built on another thread and takes the place of the old\n"
                              "one when ready, so a large level does not hold a frame. Agents wait for the first one.");
        }
    }
    bool onStart = navigation.bakeOnStart();
    if (ImGui::Checkbox("Bake when the scene starts", &onStart))
    {
        navigation.setBakeOnStart(onStart);
    }
    if (ImGui::IsItemHovered())
    {
        ImGui::SetTooltip("The grid is not saved with the scene: the game measures it when it starts.\n"
                          "Off, a behaviour asks for it (requestBake), as after it builds a level.");
    }
    if (ImGui::Button("Bake now") && navigation.node())
    {
        navigation.bake(scene().physics(), navigation.node()->worldMatrix());
    }
    if (ImGui::IsItemHovered())
    {
        ImGui::SetTooltip("Measures the floor here in the editor, to look at it. Physics wires (View) shows the result.");
    }
    if (navigation.baked() && navigation.usesMesh())
    {
        ImGui::SameLine();
        ImGui::TextDisabled(
            "%d polygons in %d tiles, %.1f ms", navigation.mesh().polygonCount(), navigation.mesh().tileCount(),
            navigation.bakeMs());
    }
    else if (navigation.baked())
    {
        const mh::NavGrid& grid = navigation.grid();
        ImGui::SameLine();
        ImGui::TextDisabled(
            "%d x %d cells, %d walkable, %.1f ms", grid.cols(), grid.rows(), grid.walkableCount(), navigation.bakeMs());
    }
}

void Editor::drawNavAgentInspector(mh::NavAgent& agent)
{
    ImGui::TextWrapped("Walks this node to a destination along the scene's Navigation. A behaviour gives the "
                       "destination (setDestination). With a character controller on the node it moves through it.");
    float speed = agent.speed();
    if (ImGui::DragFloat("Speed", &speed, 0.05f, 0.f, 1000.f, "%.2f"))
    {
        agent.setSpeed(speed);
    }
    float stopping = agent.stoppingDistance();
    if (ImGui::DragFloat("Stopping distance", &stopping, 0.01f, 0.f, 1000.f, "%.2f"))
    {
        agent.setStoppingDistance(stopping);
    }
    float turn = agent.turnSpeed();
    if (ImGui::DragFloat("Turn speed", &turn, 5.f, 0.f, 100000.f, "%.0f"))
    {
        agent.setTurnSpeed(turn);
    }
    if (ImGui::IsItemHovered())
    {
        ImGui::SetTooltip("Degrees a second the node turns to face the way it walks (+Z forward). 0 leaves its rotation alone.");
    }
    bool avoidance = agent.avoidance();
    if (ImGui::Checkbox("Avoidance", &avoidance))
    {
        agent.setAvoidance(avoidance);
    }
    if (ImGui::IsItemHovered())
    {
        ImGui::SetTooltip("Walks round the other agents, the characters and the bodies that are not static. When "
                          "something that stands still blocks its way it looks for another one.");
    }
    float radius = agent.radius();
    if (ImGui::DragFloat("Radius", &radius, 0.01f, 0.01f, 100.f, "%.2f"))
    {
        agent.setRadius(radius);
    }
    if (ImGui::IsItemHovered())
    {
        ImGui::SetTooltip("How wide it is to the others. Where the floor is walkable is the Navigation's agent radius.");
    }
    if (avoidance)
    {
        std::uint32_t mask = agent.avoidLayers();
        if (ImGui::TreeNode("Avoided layers##NavAgent"))
        {
            for (int i = 0; i < mh::kLayerCount; ++i)
            {
                bool on = (mask & (1u << i)) != 0;
                if (ImGui::Checkbox(mh::kLayerNames[i], &on))
                {
                    mask = on ? (mask | (1u << i)) : (mask & ~(1u << i));
                    agent.setAvoidLayers(mask);
                }
            }
            ImGui::TreePop();
        }
    }
}

bool Editor::drawPrefabIdCombo(const char* label, std::string& prefabId)
{
    bool changed = false;
    if (ImGui::BeginCombo(label, prefabId.empty() ? "(none)" : prefabId.c_str()))
    {
        if (ImGui::Selectable("(none)", prefabId.empty()) && !prefabId.empty())
        {
            prefabId.clear();
            changed = true;
        }
        std::vector<std::string> prefabIds;
        for (const auto& asset : m_library.assets())
        {
            if (asset.type == "prefab")
            {
                prefabIds.push_back(asset.id);
            }
        }
        std::sort(prefabIds.begin(), prefabIds.end());
        prefabIds.erase(std::unique(prefabIds.begin(), prefabIds.end()), prefabIds.end());
        for (const std::string& id : prefabIds)
        {
            if (ImGui::Selectable(id.c_str(), id == prefabId) && id != prefabId)
            {
                prefabId = id;
                changed = true;
            }
        }
        ImGui::EndCombo();
    }
    return changed;
}

void Editor::drawDungeonBuilderInspector(mh::DungeonBuilder& builder)
{
    const bool tilesModel = builder.onTilemap();
    const bool cavesModel = builder.model() == mh::DungeonModel::Caves;
    const bool piecesModel = builder.model() == mh::DungeonModel::Pieces;
    const bool learnedModel = builder.model() == mh::DungeonModel::Learned;
    const bool freeModel = builder.model() == mh::DungeonModel::Free;
    int model = freeModel ? 5 : (learnedModel ? 4 : (piecesModel ? 3 : (cavesModel ? 2 : (tilesModel ? 1 : 0))));
    if (ImGui::Combo(
            "Model", &model,
            "Room prefabs\0Rooms and corridors on a tilemap\0Caves on a tilemap\0Pieces that fit by their sides\0Learned from a painted tilemap\0Room prefabs on no grid\0"))
    {
        builder.setModel(
            model == 5   ? mh::DungeonModel::Free
            : model == 4 ? mh::DungeonModel::Learned
            : model == 3 ? mh::DungeonModel::Pieces
            : model == 2 ? mh::DungeonModel::Caves
            : model == 1 ? mh::DungeonModel::Tiles
                         : mh::DungeonModel::Prefabs);
    }
    if (freeModel)
    {
        ImGui::TextWrapped("Rooms are set door to door on no grid: a room goes wherever its door meets an open one, at "
                           "whatever angle the doors give. A door node's +Z is the way out of the room; one that is not "
                           "turned opens straight out of the nearest side. A room's width and depth are only its "
                           "footprint, a box no other room may overlap.");
    }
    if (tilesModel)
    {
        bool flat = builder.tiles3d();
        if (ImGui::Checkbox("On the floor of a 3D world", &flat))
        {
            builder.setTiles3d(flat);
        }
        if (ImGui::IsItemHovered())
        {
            ImGui::SetTooltip("The level lies on the floor (the map's y is the world's z) and nothing is drawn on the\n"
                              "Tilemap: each floor tile gets the floor prefab and each wall tile the wall prefab,\n"
                              "upright, and the wall colliders rise from the floor by the wall thickness.\n"
                              "The grid may then be up to 256 a side.");
        }
        if (flat)
        {
            std::string floorPrefab = builder.floorPrefab();
            if (drawPrefabIdCombo("Floor prefab", floorPrefab))
            {
                builder.setFloorPrefab(floorPrefab);
            }
            std::string wallPrefab = builder.wallPrefab();
            if (drawPrefabIdCombo("Wall prefab", wallPrefab))
            {
                builder.setWallPrefab(wallPrefab);
            }
        }
    }
    if (!tilesModel || builder.tiles3d())
    {
        bool instanced = builder.instanced();
        if (ImGui::Checkbox("Draw repeats as copies", &instanced))
        {
            builder.setInstanced(instanced);
        }
        if (ImGui::IsItemHovered())
        {
            ImGui::SetTooltip("After the level is built, every mesh two or more of its nodes draw with the same\n"
                              "materials is drawn once, as copies (Mesh instances), and taken off those nodes, which\n"
                              "stay with their colliders. Not for skinned meshes, blended materials or effects.\n"
                              "Copies are not culled one by one and have no level of detail.");
        }
    }
    if (!tilesModel && !freeModel)
    {
        bool share = builder.shareWalls();
        if (ImGui::Checkbox("One wall where two rooms share an edge", &share))
        {
            builder.setShareWalls(share);
        }
        if (ImGui::IsItemHovered())
        {
            ImGui::SetTooltip("A node inside a room whose name starts with the wall prefix is a wall on the edge of\n"
                              "the cell it is nearest. Where two rooms have one on the same edge, the second is removed.");
        }
        if (share)
        {
            char prefix[64] = {};
            std::snprintf(prefix, sizeof(prefix), "%s", builder.wallPrefix().c_str());
            if (ImGui::InputText("Wall prefix", prefix, sizeof(prefix)))
            {
                builder.setWallPrefix(prefix);
            }
        }
    }
    if (!tilesModel && !freeModel && !piecesModel)
    {
        int floors = builder.floors();
        if (ImGui::DragInt("Floors", &floors, 0.05f, 1, 16))
        {
            builder.setFloors(floors);
        }
        if (ImGui::IsItemHovered())
        {
            ImGui::SetTooltip("Floors one above another, each planned on its own with Rooms rooms. The start room of a\n"
                              "floor stands right over the end room of the floor below, and the stairs prefab goes in\n"
                              "the middle of the lower one.");
        }
        if (floors > 1)
        {
            float height = builder.floorHeight();
            if (ImGui::DragFloat("Floor height", &height, 0.05f, 0.1f, 1000.f, "%.2f"))
            {
                builder.setFloorHeight(height);
            }
            std::string stairs = builder.stairs();
            if (drawPrefabIdCombo("Stairs", stairs))
            {
                builder.setStairs(stairs);
            }
        }
    }
    if (piecesModel)
    {
        ImGui::TextWrapped("The prefabs listed under Rooms are pieces, a cell each. A node inside one whose name starts "
                           "with the edge prefix names the side it is nearest (\"Edge road\"): two pieces stand side by "
                           "side only where those names are the same. A side named \"wall...\" or with no node is not "
                           "walked through. Rooms is the least cells to walk on the level should have.");
        int grid[2] = {builder.pieceWidth(), builder.pieceHeight()};
        if (ImGui::DragInt2("Grid (cells)", grid, 0.1f, 2, 64))
        {
            builder.setPieceGrid(grid[0], grid[1]);
        }
        char edge[64];
        std::snprintf(edge, sizeof(edge), "%s", builder.edgePrefix().c_str());
        if (ImGui::InputText("Edge prefix", edge, sizeof(edge)))
        {
            builder.setEdgePrefix(edge);
        }
        char rim[64];
        std::snprintf(rim, sizeof(rim), "%s", builder.borderEdge().c_str());
        if (ImGui::InputText("Rim side", rim, sizeof(rim)))
        {
            builder.setBorderEdge(rim);
        }
        if (ImGui::IsItemHovered())
        {
            ImGui::SetTooltip("What the sides on the rim of the grid must be. Empty: blank sides, a closed level.");
        }
        float emptyWeight = builder.emptyWeight();
        if (ImGui::DragFloat("Empty cells", &emptyWeight, 0.05f, 0.f, 1000.f, "%.2f"))
        {
            builder.setEmptyWeight(emptyWeight);
        }
        if (ImGui::IsItemHovered())
        {
            ImGui::SetTooltip("How often a cell is left with no piece, next to the pieces' weights. 0: every cell has one.");
        }
    }
    if (tilesModel)
    {
        ImGui::TextWrapped("Draws rooms and corridors onto the Tilemap of this node or of a child (one called "
                           "Tiles is made if there is none). Set the Tilemap's sheet and tile size there.");
    }
    else
    {
        ImGui::TextWrapped("Builds a level out of room prefabs, door to door. A room is a prefab a whole number of "
                           "cells wide and deep, its origin in the middle of its floor. A door is a node in it whose "
                           "name starts with the door prefix, placed on the edge of the room where the opening is.");
    }
    int seed = static_cast<int>(builder.seed());
    if (ImGui::InputInt("Seed", &seed))
    {
        builder.setSeed(static_cast<std::uint32_t>(seed));
    }
    if (ImGui::IsItemHovered())
    {
        ImGui::SetTooltip("The same seed, rooms and settings build the same level.");
    }
    bool random = builder.randomSeed();
    if (ImGui::Checkbox("Random seed", &random))
    {
        builder.setRandomSeed(random);
    }
    if (ImGui::IsItemHovered())
    {
        ImGui::SetTooltip("A new seed from the clock every time it generates, instead of the one above.");
    }
    if (!tilesModel)
    {
        float cell = builder.cellSize();
        if (ImGui::DragFloat("Cell size", &cell, 0.1f, 0.1f, 1000.f, "%.2f"))
        {
            builder.setCellSize(cell);
        }
        if (ImGui::IsItemHovered())
        {
            ImGui::SetTooltip("The side of a cell, in metres. Every room is a whole number of cells.");
        }
    }
    int count = builder.roomCount();
    if (ImGui::DragInt("Rooms", &count, 0.2f, 1, 4096))
    {
        builder.setRoomCount(count);
    }
    int attempts = builder.attempts();
    if (ImGui::DragInt("Attempts", &attempts, 0.2f, 1, 1000))
    {
        builder.setAttempts(attempts);
    }
    if (ImGui::IsItemHovered())
    {
        ImGui::SetTooltip("How many seeds to try, one after another, until a level has every room.");
    }
    if (!tilesModel)
    {
        bool stamp = builder.stamp();
        if (ImGui::Checkbox("Stamp into the scene", &stamp))
        {
            builder.setStamp(stamp);
        }
        if (ImGui::IsItemHovered())
        {
            ImGui::SetTooltip("For making a map by hand. What Generate builds is moved beside the builder, under a node\n"
                              "called \"<this node> Map\", in place of whatever of that map stood where the new level is.\n"
                              "The rest of the map stays: move the builder and generate again to add to it.\n"
                              "Off: the level stays under the builder and is replaced whole each time.");
        }
    }
    bool onStart = builder.generateOnStart();
    if (ImGui::Checkbox("Generate when the scene starts", &onStart))
    {
        builder.setGenerateOnStart(onStart);
    }
    if (ImGui::IsItemHovered())
    {
        ImGui::SetTooltip("Off: the game plays the level built here and saved with the scene.\n"
                          "On: the game builds it again when the scene starts, in place of the saved one.");
    }

    if (tilesModel)
    {
        ImGui::SeparatorText("Tiles");
        int grid[2] = {builder.gridWidth(), builder.gridHeight()};
        if (ImGui::DragInt2("Grid (tiles)", grid, 0.2f, 8, 256))
        {
            builder.setGridSize(grid[0], grid[1]);
        }
        if (ImGui::IsItemHovered())
        {
            ImGui::SetTooltip("The builder draws 4096 tiles at most: 64 x 64, 128 x 32...");
        }
        if (learnedModel)
        {
            ImGui::TextWrapped("Learns from a Tilemap you painted, on a child of this node: the level is made of the "
                               "three by three blocks of tiles that example has. Give the example a rim of what the "
                               "level's rim should be (empty tiles, or wall), and turn its node off so the game does "
                               "not draw it.");
            char sample[64];
            std::snprintf(sample, sizeof(sample), "%s", builder.sampleName().c_str());
            if (ImGui::InputText("Example node", sample, sizeof(sample)))
            {
                builder.setSampleName(sample);
            }
            if (!builder.sampleTilemap())
            {
                ImGui::TextColored(ImVec4(1.f, 0.6f, 0.3f, 1.f), "No child of that name with a Tilemap.");
            }
            std::string listed;
            for (const int tile : builder.walkableTiles())
            {
                listed += (listed.empty() ? "" : ", ") + std::to_string(tile);
            }
            char walkable[256];
            std::snprintf(walkable, sizeof(walkable), "%s", listed.c_str());
            if (ImGui::InputText("Walkable tiles", walkable, sizeof(walkable), ImGuiInputTextFlags_EnterReturnsTrue))
            {
                std::vector<int> tiles;
                for (const char* at = walkable; *at;)
                {
                    char* end = nullptr;
                    const long value = std::strtol(at, &end, 10);
                    if (end == at)
                    {
                        ++at;
                        continue;
                    }
                    tiles.push_back(static_cast<int>(value));
                    at = end;
                }
                builder.setWalkableTiles(std::move(tiles));
            }
            if (ImGui::IsItemHovered())
            {
                ImGui::SetTooltip("The sheet indices one can walk on, with commas between them (Enter to set).\n"
                                  "Empty: Floor tile, below. The other tiles are walls.");
            }
        }
        else if (cavesModel)
        {
            float fill = builder.caveFill();
            if (ImGui::SliderFloat("Rock", &fill, 0.3f, 0.6f, "%.2f"))
            {
                builder.setCaveFill(fill);
            }
            if (ImGui::IsItemHovered())
            {
                ImGui::SetTooltip("How much of the grid starts as rock. More: narrow, winding caves. Less: wide halls.");
            }
            int smooth = builder.caveSmooth();
            if (ImGui::SliderInt("Smoothing", &smooth, 0, 8))
            {
                builder.setCaveSmooth(smooth);
            }
            if (ImGui::IsItemHovered())
            {
                ImGui::SetTooltip("How many times the rock is smoothed. 0 leaves noise; 4 or 5 leave round walls.");
            }
            int tunnel = builder.corridorWidth();
            if (ImGui::SliderInt("Tunnel width", &tunnel, 1, 4))
            {
                builder.setCorridorWidth(tunnel);
            }
            if (ImGui::IsItemHovered())
            {
                ImGui::SetTooltip("The tunnels dug to join the parts of the cave that came out apart.\n"
                                  "Rooms (above) is how many chambers, the widest places, the plan names.");
            }
        }
        else
        {
            int roomSize[2] = {builder.roomMin(), builder.roomMax()};
            if (ImGui::DragInt2("Room size (least, most)", roomSize, 0.1f, 2, 64))
            {
                builder.setRoomSize(roomSize[0], roomSize[1]);
            }
            int corridor = builder.corridorWidth();
            if (ImGui::SliderInt("Corridor width", &corridor, 1, 4))
            {
                builder.setCorridorWidth(corridor);
            }
            float loops = builder.loops();
            if (ImGui::SliderFloat("Loops", &loops, 0.f, 1.f, "%.2f"))
            {
                builder.setLoops(loops);
            }
            if (ImGui::IsItemHovered())
            {
                ImGui::SetTooltip("How likely a room gets one corridor more than it needs. 0: one way between any two rooms.");
            }
        }
        int floorTile = builder.floorTile();
        if (ImGui::InputInt("Floor tile", &floorTile))
        {
            builder.setFloorTile(floorTile);
        }
        int wallTile = builder.wallTile();
        if (ImGui::InputInt("Wall tile", &wallTile))
        {
            builder.setWallTile(wallTile);
        }
        if (ImGui::IsItemHovered())
        {
            ImGui::SetTooltip("Indices into the Tilemap's sheet, counted from its top-left tile. -1 leaves those tiles empty.");
        }
        bool wallAuto = builder.wallAuto();
        if (ImGui::Checkbox("Walls by their neighbours", &wallAuto))
        {
            builder.setWallAuto(wallAuto);
        }
        if (ImGui::IsItemHovered())
        {
            ImGui::SetTooltip("A wall is drawn with Wall tile plus 0 to 15: 1 if the tile above is a wall too,\n"
                              "2 for the one to its right, 4 for the one below, 8 for the one to its left.\n"
                              "The sheet then has the sixteen wall tiles one after another from Wall tile.");
        }
        if (!cavesModel && !learnedModel)
        {
            int doorTile = builder.doorTile();
            if (ImGui::InputInt("Door tile", &doorTile))
            {
                builder.setDoorTile(doorTile);
            }
            if (ImGui::IsItemHovered())
            {
                ImGui::SetTooltip("Drawn where a corridor meets a room, across the corridor. -1: the floor, as everywhere else.");
            }
            std::string corridorDoor = builder.corridorDoor();
            if (drawPrefabIdCombo("Corridor door", corridorDoor))
            {
                builder.setCorridorDoor(corridorDoor);
            }
            if (ImGui::IsItemHovered())
            {
                ImGui::SetTooltip("A prefab put where a corridor meets a room, as \"Door n\": its origin in the middle of the\n"
                                  "corridor, made for a corridor that runs along y (turned a quarter where one runs along x).");
            }
        }
        bool colliders = builder.wallColliders();
        if (ImGui::Checkbox("Wall colliders", &colliders))
        {
            builder.setWallColliders(colliders);
        }
        if (colliders)
        {
            float thickness = builder.wallThickness();
            if (ImGui::DragFloat("Wall thickness", &thickness, 0.05f, 0.01f, 1000.f, "%.2f"))
            {
                builder.setWallThickness(thickness);
            }
            if (ImGui::IsItemHovered())
            {
                ImGui::SetTooltip("How thick the colliders are across the tilemap's plane, in metres.");
            }
        }
    }
    else
    {
        drawDungeonPrefabRooms(builder);
    }

    drawDungeonSpawns(builder);

    if (ImGui::Button("Generate"))
    {
        builder.generate(scene());
    }
    if (ImGui::IsItemHovered())
    {
        ImGui::SetTooltip(tilesModel ? "Draws the level onto the Tilemap, in place of what it held, with the wall colliders\n"
                                       "under a child of it called Generated. All of it is saved with the scene."
                                     : "Builds the level under a child node called Generated, in place of the one before.\n"
                                       "What it builds is ordinary nodes: they can be edited, and are saved with the scene.");
    }
    ImGui::SameLine();
    if (ImGui::Button("Clear"))
    {
        builder.clear(scene());
    }
    if (!builder.error().empty())
    {
        ImGui::TextColored(ImVec4(1.f, 0.45f, 0.4f, 1.f), "%s", builder.error().c_str());
    }
    const mh::DungeonPlan& plan = builder.plan();
    if (!plan.rooms.empty())
    {
        int farthest = 0;
        for (const mh::DungeonRoom& room : plan.rooms)
        {
            farthest = std::max(farthest, room.steps);
        }
        ImGui::TextDisabled(
            "%d rooms%s, %d doors closed, seed %u, %d rooms from start to the farthest",
            static_cast<int>(plan.rooms.size()),
            plan.complete ? "" : " (fewer than asked)",
            static_cast<int>(plan.caps.size()),
            plan.seed,
            farthest);
        if (!builder.points().empty())
        {
            ImGui::TextDisabled(
                "%d spawn points, %d taken", static_cast<int>(builder.points().size()),
                static_cast<int>(builder.spawned().size()));
        }
    }
}

void Editor::drawDestructibleInspector(mh::Destructible& destructible)
{
    ImGui::TextWrapped("Something that breaks: blocks that hold each other up, made when the game runs. Here the "
                       "meshes are what they are.");
    int source = destructible.source() == mh::DestructibleSource::Cut ? 1 : 0;
    const char* sources[] = {"The meshes under this node", "One mesh, cut"};
    if (ImGui::Combo("Blocks", &source, sources, 2))
    {
        destructible.setSource(source == 1 ? mh::DestructibleSource::Cut : mh::DestructibleSource::Pieces);
    }
    if (ImGui::IsItemHovered())
    {
        ImGui::SetTooltip("The meshes under this node: a building put together from the pieces of a kit, each mesh a block.\n"
                          "One mesh, cut: a finished model sliced along a grid, each cell's share a block.");
    }
    if (destructible.source() == mh::DestructibleSource::Pieces)
    {
        // What will be a block: every mesh on an active node under this one.
        int pieces = 0;
        if (const mh::Node* owner = destructible.node())
        {
            std::vector<const mh::Node*> stack;
            for (const auto& child : owner->children())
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
        ImGui::Text("Pieces: %d", pieces);
        if (ImGui::IsItemHovered())
        {
            ImGui::SetTooltip("The meshes on the active nodes under this one. Each is taken for a box: its mesh's box, where its node puts it.");
        }
    }
    else
    {
        const std::string meshId = destructible.meshId();
        if (ImGui::BeginCombo("Mesh", meshId.empty() ? "(none)" : meshId.c_str()))
        {
            if (ImGui::Selectable("(none)", meshId.empty()))
            {
                destructible.setMeshId("");
            }
            for (const auto& id : scene().meshAssetIds())
            {
                if (ImGui::Selectable(id.c_str(), id == meshId) && ensureMeshInScene(id))
                {
                    destructible.setMeshId(id);
                }
            }
            ImGui::EndCombo();
        }
        // A material for each part of the mesh, as a mesh node has them.
        const mh::Mesh* mesh = meshId.empty() ? nullptr : scene().mesh(meshId);
        const std::size_t slots = mesh && !mesh->subMeshes().empty() ? mesh->subMeshes().size() : 1;
        std::vector<std::string> materials = destructible.materialIds();
        bool materialsChanged = false;
        for (std::size_t slot = 0; slot < slots; ++slot)
        {
            const std::string current = slot < materials.size() ? materials[slot] : std::string();
            const char* none = slot == 0 ? "(untextured)" : "(as the first)";
            const std::string label = slots == 1 ? std::string("Material") : "Material " + std::to_string(slot);
            if (ImGui::BeginCombo(label.c_str(), current.empty() ? none : current.c_str()))
            {
                std::string chosen = current;
                bool picked = false;
                if (ImGui::Selectable(none, current.empty()))
                {
                    chosen.clear();
                    picked = true;
                }
                for (const auto& id : scene().materialAssetIds())
                {
                    if (ImGui::Selectable(id.c_str(), id == current) && ensureMaterialInScene(id))
                    {
                        chosen = id;
                        picked = true;
                    }
                }
                if (picked)
                {
                    if (materials.size() <= slot)
                    {
                        materials.resize(slot + 1);
                    }
                    materials[slot] = chosen;
                    materialsChanged = true;
                }
                ImGui::EndCombo();
            }
        }
        if (materialsChanged)
        {
            while (!materials.empty() && materials.back().empty())
            {
                materials.pop_back();
            }
            destructible.setMaterialIds(std::move(materials));
        }
        mh::vector3 cell = destructible.cell();
        float cellValues[3] = {cell.x, cell.y, cell.z};
        if (ImGui::DragFloat3("Cell", cellValues, 0.05f, 0.05f, 100.f, "%.2f"))
        {
            destructible.setCell({cellValues[0], cellValues[1], cellValues[2]});
        }
        if (ImGui::IsItemHovered())
        {
            ImGui::SetTooltip("The size of a cell of the grid the mesh is cut along, in this node's own space. Smaller cells are more blocks.");
        }
        if (mesh)
        {
            mh::Aabb box;
            mh::mhMeshBounds(mesh, &box);
            cell = destructible.cell();
            if (!box.empty && cell.x > 0.f && cell.y > 0.f && cell.z > 0.f)
            {
                const auto across = [](float from, float to, float size) { return std::max(1, static_cast<int>(std::ceil((to - from) / size))); };
                const int cells = across(box.min.x, box.max.x, cell.x) * across(box.min.y, box.max.y, cell.y) * across(box.min.z, box.max.z, cell.z);
                ImGui::Text("Cells: %d at most", cells);
                if (ImGui::IsItemHovered())
                {
                    ImGui::SetTooltip("The cells of the grid over the mesh's box. A cell with none of the mesh in it is no block.");
                }
            }
        }
    }

    ImGui::Separator();
    float health = destructible.blockHealth();
    if (ImGui::DragFloat("Block health", &health, 1.f, 1.f, 1.0e6f, "%.0f"))
    {
        destructible.setBlockHealth(health);
    }
    if (ImGui::IsItemHovered())
    {
        ImGui::SetTooltip("The damage a block takes before it breaks.");
    }
    float density = destructible.density();
    if (ImGui::DragFloat("Density", &density, 10.f, 1.f, 20000.f, "%.0f kg/m3"))
    {
        destructible.setDensity(density);
    }
    if (ImGui::IsItemHovered())
    {
        ImGui::SetTooltip("Kilograms a cubic metre of a block's box: what a block and a falling chunk weigh.");
    }
    int span = destructible.maxSpan();
    if (ImGui::DragInt("Max span", &span, 0.1f, 0, 64))
    {
        destructible.setMaxSpan(span);
    }
    if (ImGui::IsItemHovered())
    {
        ImGui::SetTooltip("The most steps sideways from what holds it that a block stands at. A block that rests on another is no step.\n"
                          "0: any number, so only what is cut off from the ground comes down.");
    }
    float anchor = destructible.anchorHeight();
    if (ImGui::DragFloat("Anchor height", &anchor, 0.01f, 0.f, 100.f, "%.2f m"))
    {
        destructible.setAnchorHeight(anchor);
    }
    if (ImGui::IsItemHovered())
    {
        ImGui::SetTooltip("A block whose underside is within this of the lowest underside stands on the ground.");
    }
    float floorHeight = destructible.floorHeight();
    if (ImGui::DragFloat("Floor height", &floorHeight, 0.05f, 0.1f, 100.f, "%.2f m"))
    {
        destructible.setFloorHeight(floorHeight);
    }
    if (ImGui::IsItemHovered())
    {
        ImGui::SetTooltip("How tall a storey is: which floor a block is in, for the event that says a floor fell.");
    }
    float share = destructible.destroyedShare();
    if (ImGui::SliderFloat("Destroyed share", &share, 0.f, 1.f, "%.2f"))
    {
        destructible.setDestroyedShare(share);
    }
    if (ImGui::IsItemHovered())
    {
        ImGui::SetTooltip("It counts as destroyed when what still stands weighs no more than this share of what it weighed whole.");
    }
    std::uint32_t layer = destructible.layer();
    drawLayerCombo("Layer", layer, true);
    if (layer != destructible.layer())
    {
        destructible.setLayer(layer);
    }

    ImGui::Separator();
    int fragments = destructible.fragments();
    if (ImGui::DragInt("Fragments", &fragments, 0.1f, 0, 64))
    {
        destructible.setFragments(fragments);
    }
    if (ImGui::IsItemHovered())
    {
        ImGui::SetTooltip("How many pieces a block breaks into. Under 2: it is not broken into pieces.");
    }
    {
        const std::string inside = destructible.insideMaterialId();
        if (ImGui::BeginCombo("Inside material", inside.empty() ? "(as the first)" : inside.c_str()))
        {
            if (ImGui::Selectable("(as the first)", inside.empty()))
            {
                destructible.setInsideMaterialId("");
            }
            for (const auto& id : scene().materialAssetIds())
            {
                if (ImGui::Selectable(id.c_str(), id == inside) && ensureMaterialInScene(id))
                {
                    destructible.setInsideMaterialId(id);
                }
            }
            ImGui::EndCombo();
        }
        if (ImGui::IsItemHovered())
        {
            ImGui::SetTooltip("What the inside is drawn with: the faces on the cuts of a mesh cut into blocks, and the faces\n"
                              "inside the pieces a block breaks into. Opaque materials only.");
        }
        float insideScale = destructible.insideUvScale();
        if (ImGui::DragFloat("Inside texture scale", &insideScale, 0.01f, 0.001f, 1000.f, "%.3f"))
        {
            destructible.setInsideUvScale(insideScale);
        }
        if (ImGui::IsItemHovered())
        {
            ImGui::SetTooltip("How many times a unit of length the inside material's texture repeats.");
        }
    }

    bool toRubble = destructible.rubble();
    if (ImGui::Checkbox("Rubble", &toRubble))
    {
        destructible.setRubble(toRubble);
    }
    if (ImGui::IsItemHovered())
    {
        ImGui::SetTooltip("A block that goes leaves its pieces as rubble: thrown, dropped and left lying by the GPU, for the eye only.\n"
                          "It needs two fragments or more, and a renderer that computes on the GPU.");
    }
    if (destructible.rubble())
    {
        float rubbleSpeed = destructible.rubbleSpeed();
        if (ImGui::DragFloat("Rubble speed", &rubbleSpeed, 0.1f, 0.f, 200.f, "%.1f m/s"))
        {
            destructible.setRubbleSpeed(rubbleSpeed);
        }
        if (ImGui::IsItemHovered())
        {
            ImGui::SetTooltip("About how fast the pieces of a block that breaks are thrown away from where the damage was.");
        }
    }

    ImGui::Separator();
    float warning = destructible.warning();
    if (ImGui::DragFloat("Warning", &warning, 0.05f, 0.f, 60.f, "%.2f s"))
    {
        destructible.setWarning(warning);
    }
    if (ImGui::IsItemHovered())
    {
        ImGui::SetTooltip("How long what has lost its supports still stands before it comes off. 0: at once.");
    }
    float chunk = destructible.chunkSize();
    if (ImGui::DragFloat("Chunk size", &chunk, 0.1f, 0.1f, 1000.f, "%.1f m"))
    {
        destructible.setChunkSize(chunk);
    }
    if (ImGui::IsItemHovered())
    {
        ImGui::SetTooltip("How large a part of it falls as one body. Smaller chunks are more bodies: the project has a limit of\n"
                          "chunks that fall at once (Destructible::setMaxMovingChunks), and what is over it crumbles where it is.");
    }
    std::uint32_t chunkLayer = destructible.chunkLayer();
    drawLayerCombo("Chunk layer", chunkLayer, true);
    if (chunkLayer != destructible.chunkLayer())
    {
        destructible.setChunkLayer(chunkLayer);
    }
    float smallMass = destructible.smallChunkMass();
    if (ImGui::DragFloat("Small chunk mass", &smallMass, 5.f, 0.f, 1.0e6f, "%.0f kg"))
    {
        destructible.setSmallChunkMass(smallMass);
    }
    if (ImGui::IsItemHovered())
    {
        ImGui::SetTooltip("A chunk lighter than this falls on its own layer and is no body once it lies. 0: none is.");
    }
    if (destructible.smallChunkMass() > 0.f)
    {
        std::uint32_t smallLayer = destructible.smallChunkLayer();
        drawLayerCombo("Small chunk layer", smallLayer, true);
        if (smallLayer != destructible.smallChunkLayer())
        {
            destructible.setSmallChunkLayer(smallLayer);
        }
    }
    ImGui::Separator();
    {
        // What is seen and heard: a prefab for each thing that happens.
        std::string broke = destructible.breakEffect();
        if (drawPrefabIdCombo("Break effect", broke))
        {
            destructible.setBreakEffect(broke);
        }
        if (ImGui::IsItemHovered())
        {
            ImGui::SetTooltip("A prefab (dust, a sound) put where a block breaks, taken from the scene's pool and given back after the effect's time.");
        }
        std::string collapsed = destructible.collapseEffect();
        if (drawPrefabIdCombo("Collapse effect", collapsed))
        {
            destructible.setCollapseEffect(collapsed);
        }
        std::string hit = destructible.impactEffect();
        if (drawPrefabIdCombo("Impact effect", hit))
        {
            destructible.setImpactEffect(hit);
        }
        if (ImGui::IsItemHovered())
        {
            ImGui::SetTooltip("Where a falling chunk hits something at 1.5 m/s or more.");
        }
        float effectSeconds = destructible.effectSeconds();
        if (ImGui::DragFloat("Effect time", &effectSeconds, 0.05f, 0.05f, 600.f, "%.2f s"))
        {
            destructible.setEffectSeconds(effectSeconds);
        }
        if (ImGui::IsItemHovered())
        {
            ImGui::SetTooltip("How long an effect is out before it goes back to its pool.");
        }
    }
    float shatter = destructible.shatterSpeed();
    if (ImGui::DragFloat("Shatter speed", &shatter, 0.1f, 0.f, 1000.f, "%.1f m/s"))
    {
        destructible.setShatterSpeed(shatter);
    }
    if (ImGui::IsItemHovered())
    {
        ImGui::SetTooltip("How fast a falling chunk has to hit something to break up: its blocks go, into rubble.\n0: a chunk stays whole whatever it hits.");
    }
    bool chunkDamage = destructible.chunkDamage();
    if (ImGui::Checkbox("Damage reaches chunks", &chunkDamage))
    {
        destructible.setChunkDamage(chunkDamage);
    }
    if (ImGui::IsItemHovered())
    {
        ImGui::SetTooltip("Damage also breaks the blocks of what has come off, falling or lying:\na slab in the way can be shot to rubble. Off: what has come off takes no damage.");
    }
}

void Editor::drawCityBuilderInspector(mh::CityBuilder& builder)
{
    ImGui::TextWrapped("A city seen from above. The grid is centred on this node, on its XZ plane; the outline in the "
                       "viewport is where it builds.");
    int seed = static_cast<int>(builder.seed());
    if (ImGui::DragInt("Seed", &seed, 1.f, 0, 1 << 30))
    {
        builder.setSeed(static_cast<std::uint32_t>(std::max(0, seed)));
    }
    bool randomSeed = builder.randomSeed();
    if (ImGui::Checkbox("New seed every time", &randomSeed))
    {
        builder.setRandomSeed(randomSeed);
    }
    int grid[2] = {builder.gridWidth(), builder.gridDepth()};
    if (ImGui::DragInt2("Cells (x, z)", grid, 0.2f, 3, 256))
    {
        builder.setGrid(grid[0], grid[1]);
    }
    float cell = builder.cellSize();
    if (ImGui::DragFloat("Cell size (m)", &cell, 0.1f, 0.1f, 1000.f, "%.2f"))
    {
        builder.setCellSize(cell);
    }
    if (ImGui::IsItemHovered())
    {
        ImGui::SetTooltip("The side of a cell. A road is a cell wide; a building takes the cells its row says.");
    }
    int avenues[2] = {builder.avenueEvery(), builder.avenueWidth()};
    if (ImGui::DragInt2("Avenue every, width", avenues, 0.1f, 0, 256))
    {
        builder.setAvenues(avenues[0], avenues[1]);
    }
    if (ImGui::IsItemHovered())
    {
        ImGui::SetTooltip("Avenues cross the whole city, one every so many cells (0: none), each so many cells wide.\n"
                          "Wider than 1, give the plain Road prefab only: the pieces would all be tees and crosses.");
    }
    int block[2] = {builder.blockMin(), builder.blockMax()};
    if (ImGui::DragInt2("Block min, max", block, 0.1f, 1, 64))
    {
        builder.setBlockSize(block[0], block[1]);
    }
    if (ImGui::IsItemHovered())
    {
        ImGui::SetTooltip("Streets cut what is between the avenues until no block is longer than max;\n"
                          "none comes out shorter than min.");
    }
    bool ring = builder.ringRoad();
    if (ImGui::Checkbox("Road round the rim", &ring))
    {
        builder.setRingRoad(ring);
    }
    float parks = builder.parkChance();
    if (ImGui::SliderFloat("Parks", &parks, 0.f, 1.f, "%.2f"))
    {
        builder.setParkChance(parks);
    }
    if (ImGui::IsItemHovered())
    {
        ImGui::SetTooltip("The share of the blocks that are parks: filled with the rows marked Park, or left open.");
    }
    float empty = builder.emptyChance();
    if (ImGui::SliderFloat("Empty lots", &empty, 0.f, 1.f, "%.2f"))
    {
        builder.setEmptyChance(empty);
    }

    ImGui::SeparatorText("Districts");
    ImGui::TextDisabled("Optional. Each block goes to the nearest district that reaches it.");
    {
        std::vector<mh::CityDistrictEntry> districts = builder.districts();
        bool districtsChanged = false;
        int removeDistrict = -1;
        for (std::size_t i = 0; i < districts.size(); ++i)
        {
            ImGui::PushID(1000 + static_cast<int>(i));
            char name[64];
            std::snprintf(name, sizeof(name), "%s", districts[i].name.c_str());
            if (ImGui::InputText("Name", name, sizeof(name)))
            {
                districts[i].name = name;
                districtsChanged = true;
            }
            float spot[2] = {districts[i].x, districts[i].z};
            if (ImGui::DragFloat2("Spot (x, z) m", spot, 0.5f))
            {
                districts[i].x = spot[0];
                districts[i].z = spot[1];
                districtsChanged = true;
            }
            if (ImGui::IsItemHovered())
            {
                ImGui::SetTooltip("In metres from this node, the middle of the city. Drawn in the viewport.");
            }
            districtsChanged |= ImGui::DragFloat("Reach (m)", &districts[i].radius, 0.5f, 0.f, 100000.f, "%.1f");
            if (ImGui::IsItemHovered())
            {
                ImGui::SetTooltip("How far from its spot it takes blocks. 0: as far as the city goes.");
            }
            if (ImGui::SmallButton("Remove district"))
            {
                removeDistrict = static_cast<int>(i);
            }
            ImGui::Separator();
            ImGui::PopID();
        }
        if (removeDistrict >= 0)
        {
            districts.erase(districts.begin() + removeDistrict);
            districtsChanged = true;
        }
        if (ImGui::Button("Add district"))
        {
            mh::CityDistrictEntry entry;
            entry.name = "District " + std::to_string(districts.size() + 1);
            districts.push_back(std::move(entry));
            districtsChanged = true;
        }
        if (districtsChanged)
        {
            builder.setDistricts(std::move(districts));
        }
    }

    ImGui::SeparatorText("Buildings");
    std::vector<mh::CityBuildingEntry> rows = builder.buildings();
    bool changed = false;
    int removeRow = -1;
    for (std::size_t i = 0; i < rows.size(); ++i)
    {
        ImGui::PushID(static_cast<int>(i));
        changed |= drawPrefabIdCombo("Prefab", rows[i].prefab);
        int cells[2] = {rows[i].width, rows[i].depth};
        if (ImGui::DragInt2("Cells (x, z)", cells, 0.1f, 1, 64))
        {
            rows[i].width = cells[0];
            rows[i].depth = cells[1];
            changed = true;
        }
        if (ImGui::IsItemHovered())
        {
            ImGui::SetTooltip("Its footprint as the prefab stands, front along +Z. Its origin is the middle of it, on the ground.");
        }
        changed |= ImGui::DragFloat("Weight", &rows[i].weight, 0.05f, 0.f, 1000.f, "%.2f");
        changed |= ImGui::Checkbox("Park", &rows[i].park);
        if (!builder.districts().empty() || !rows[i].district.empty())
        {
            if (ImGui::BeginCombo("District", rows[i].district.empty() ? "(any)" : rows[i].district.c_str()))
            {
                if (ImGui::Selectable("(any)", rows[i].district.empty()))
                {
                    rows[i].district.clear();
                    changed = true;
                }
                for (const mh::CityDistrictEntry& district : builder.districts())
                {
                    if (!district.name.empty() && ImGui::Selectable(district.name.c_str(), district.name == rows[i].district))
                    {
                        rows[i].district = district.name;
                        changed = true;
                    }
                }
                ImGui::EndCombo();
            }
            if (ImGui::IsItemHovered())
            {
                ImGui::SetTooltip("It stands only in the blocks of that district. (any): in every block.");
            }
        }
        if (!rows[i].park)
        {
            float where[2] = {rows[i].centerMin, rows[i].centerMax};
            if (ImGui::DragFloat2("From middle to rim", where, 0.01f, 0.f, 1.f, "%.2f"))
            {
                rows[i].centerMin = where[0];
                rows[i].centerMax = where[1];
                changed = true;
            }
            if (ImGui::IsItemHovered())
            {
                ImGui::SetTooltip("Where it may stand: 0 the middle of the city, 1 its rim. 0 to 0.3 makes a downtown.");
            }
        }
        float tall[2] = {rows[i].heightMin, rows[i].heightMax};
        if (ImGui::DragFloat2("Height x", tall, 0.01f, 0.01f, 100.f, "%.2f"))
        {
            rows[i].heightMin = tall[0];
            rows[i].heightMax = tall[1];
            changed = true;
        }
        if (ImGui::IsItemHovered())
        {
            ImGui::SetTooltip("Each one is made taller by a number drawn between the two. 1 and 1: as the prefab is.");
        }
        if (ImGui::SmallButton("Remove building"))
        {
            removeRow = static_cast<int>(i);
        }
        ImGui::Separator();
        ImGui::PopID();
    }
    if (removeRow >= 0)
    {
        rows.erase(rows.begin() + removeRow);
        changed = true;
    }
    if (ImGui::Button("Add building"))
    {
        rows.push_back(mh::CityBuildingEntry{});
        changed = true;
    }
    if (changed)
    {
        builder.setBuildings(std::move(rows));
    }

    ImGui::SeparatorText("Roads");
    ImGui::TextDisabled("Each a cell. None: the roads are the gaps between the buildings.");
    const auto road = [&](const char* label, const std::string& current, const char* tip, auto assign) {
        std::string id = current;
        if (drawPrefabIdCombo(label, id))
        {
            assign(id);
        }
        if (ImGui::IsItemHovered())
        {
            ImGui::SetTooltip("%s", tip);
        }
    };
    road("Road", builder.road(), "Used for any piece that has no prefab of its own below.",
         [&](const std::string& id) { builder.setRoad(id); });
    road("Straight", builder.roadStraight(), "Along Z.", [&](const std::string& id) { builder.setRoadStraight(id); });
    road("Corner", builder.roadCorner(), "Joins +Z and +X.", [&](const std::string& id) { builder.setRoadCorner(id); });
    road("Tee", builder.roadTee(), "Open to +X, +Z and -X: all but -Z.", [&](const std::string& id) { builder.setRoadTee(id); });
    road("Cross", builder.roadCross(), "Open to the four sides.", [&](const std::string& id) { builder.setRoadCross(id); });
    road("End", builder.roadEnd(), "Open to +Z only.", [&](const std::string& id) { builder.setRoadEnd(id); });

    ImGui::SeparatorText("Build");
    bool stamp = builder.stamp();
    if (ImGui::Checkbox("Stamp into the scene", &stamp))
    {
        builder.setStamp(stamp);
    }
    if (ImGui::IsItemHovered())
    {
        ImGui::SetTooltip("On: the city goes beside the builder, under a node called \"<this node> Map\", and only what\n"
                          "stood inside the outline is replaced. Move the builder and generate again to add to the map;\n"
                          "what you changed by hand outside the outline is never touched.\n"
                          "Off: under a child of the builder called Generated, replaced whole each time.");
    }
    bool follow = builder.followTerrain();
    if (ImGui::Checkbox("Follow the terrain", &follow))
    {
        builder.setFollowTerrain(follow);
    }
    if (ImGui::IsItemHovered())
    {
        ImGui::SetTooltip("Each building and road piece is set down at the height of the scene's terrain under it,\n"
                          "upright. Where there is no terrain under one it stays on the builder's plane.");
    }
    bool onStart = builder.generateOnStart();
    if (ImGui::Checkbox("Generate when the scene starts", &onStart))
    {
        builder.setGenerateOnStart(onStart);
    }
    if (ImGui::Button("Generate"))
    {
        builder.generate(scene());
    }
    if (ImGui::IsItemHovered())
    {
        ImGui::SetTooltip("What it builds is ordinary nodes: they can be edited, and are saved with the scene.");
    }
    ImGui::SameLine();
    if (ImGui::Button("Clear"))
    {
        builder.clear(scene());
    }
    if (ImGui::IsItemHovered())
    {
        ImGui::SetTooltip(builder.stamp() ? "Removes what stands inside the outline, and nothing else." : "Removes what it built.");
    }
    if (!builder.error().empty())
    {
        ImGui::TextColored(ImVec4(1.f, 0.45f, 0.4f, 1.f), "%s", builder.error().c_str());
    }
    const mh::CityPlan& plan = builder.plan();
    if (!plan.cells.empty())
    {
        ImGui::TextDisabled(
            "%d blocks, %d buildings and parks, %d cells of road, seed %u; %d nodes set down, %d removed",
            static_cast<int>(plan.blocks.size()), static_cast<int>(plan.lots.size()), static_cast<int>(plan.roads.size()),
            plan.seed, builder.placedCount(), builder.removedCount());
    }
}

void Editor::drawDungeonSpawns(mh::DungeonBuilder& builder)
{
    const bool tilesModel = builder.onTilemap();
    ImGui::SeparatorText("Spawns");
    if (ImGui::IsItemHovered())
    {
        ImGui::SetTooltip(tilesModel ? "Prefabs put in the rooms after the level is drawn: enemies, loot, props.\n"
                                       "Every room gets spawn points of its own, on tiles picked at random."
                                     : "Prefabs put in the rooms after the level is built: enemies, loot, props.\n"
                                       "A spawn point is a node inside a room prefab, named as a rule below asks.");
    }
    if (tilesModel)
    {
        int every = builder.spawnEvery();
        if (ImGui::DragInt("Tiles per spawn point", &every, 0.2f, 1, 4096))
        {
            builder.setSpawnEvery(every);
        }
        if (ImGui::IsItemHovered())
        {
            ImGui::SetTooltip("A room gets one spawn point for every so many tiles of its floor, and one at least.");
        }
    }
    float budget[2] = {builder.spawnBudget(), std::max(builder.spawnBudgetFar(), 0.f)};
    bool budgetByDistance = builder.spawnBudgetFar() >= 0.f;
    bool budgetChanged = ImGui::DragFloat("Room budget", &budget[0], 0.1f, 0.f, 100000.f, "%.1f");
    if (ImGui::IsItemHovered())
    {
        ImGui::SetTooltip("What a room has to spend on the rules below that have a cost: a rule takes no point\n"
                          "of a room that cannot pay for one more. 0: no budget, and costs are not looked at.");
    }
    if (budget[0] > 0.f)
    {
        budgetChanged |= ImGui::Checkbox("Budget changes with distance", &budgetByDistance);
        if (budgetByDistance)
        {
            budgetChanged |= ImGui::DragFloat("Budget at the farthest room", &budget[1], 0.1f, 0.f, 100000.f, "%.1f");
        }
    }
    if (budgetChanged)
    {
        builder.setSpawnBudget(budget[0], budgetByDistance ? budget[1] : -1.f);
    }
    std::vector<mh::DungeonSpawnRule> rules = builder.spawns();
    bool changed = false;
    int remove = -1;
    for (std::size_t i = 0; i < rules.size(); ++i)
    {
        mh::DungeonSpawnRule& rule = rules[i];
        ImGui::PushID(1000 + static_cast<int>(i));
        changed |= drawPrefabIdCombo("Prefab", rule.prefab);
        if (!tilesModel)
        {
            char point[64];
            std::snprintf(point, sizeof(point), "%s", rule.point.c_str());
            if (ImGui::InputText("Point", point, sizeof(point)))
            {
                rule.point = point;
                changed = true;
            }
            if (ImGui::IsItemHovered())
            {
                ImGui::SetTooltip("It takes the nodes of the room prefabs whose names start with this.\n"
                                  "Empty: any node another rule names.");
            }
        }
        int where = static_cast<int>(rule.where);
        if (ImGui::Combo("Rooms", &where, "Any\0Start only\0End only\0All but start and end\0All but start\0"))
        {
            rule.where = static_cast<mh::DungeonSpawnWhere>(where);
            changed = true;
        }
        int steps[2] = {rule.minSteps, rule.maxSteps};
        if (ImGui::DragInt2("Rooms from start (least, most)", steps, 0.1f, -1, 4096))
        {
            rule.minSteps = steps[0];
            rule.maxSteps = steps[1];
            changed = true;
        }
        if (ImGui::IsItemHovered())
        {
            ImGui::SetTooltip("How many rooms from the start a room must be. -1 as the most: no limit.");
        }
        changed |= ImGui::SliderFloat("Chance", &rule.chance, 0.f, 1.f, "%.2f");
        if (ImGui::IsItemHovered())
        {
            ImGui::SetTooltip("How likely a point it may take gets the prefab.");
        }
        bool byDistance = rule.chanceFar >= 0.f;
        if (ImGui::Checkbox("Chance changes with distance", &byDistance))
        {
            rule.chanceFar = byDistance ? rule.chance : -1.f;
            changed = true;
        }
        if (byDistance)
        {
            changed |= ImGui::SliderFloat("Chance at the farthest room", &rule.chanceFar, 0.f, 1.f, "%.2f");
            if (ImGui::IsItemHovered())
            {
                ImGui::SetTooltip("Chance is then for a room beside the start; the rooms between go from one to the other.");
            }
        }
        changed |= ImGui::DragFloat("Weight##spawn", &rule.weight, 0.05f, 0.f, 1000.f, "%.2f");
        if (ImGui::IsItemHovered())
        {
            ImGui::SetTooltip("Next to the other rules that may take the same point. 0 never.");
        }
        int limits[2] = {rule.maxCount, rule.perRoom};
        if (ImGui::DragInt2("Most (level, room)", limits, 0.1f, 0, 100000))
        {
            rule.maxCount = limits[0];
            rule.perRoom = limits[1];
            changed = true;
        }
        if (ImGui::IsItemHovered())
        {
            ImGui::SetTooltip("The most in the whole level and in one room. 0: no limit. A group counts as one.");
        }
        int group[2] = {rule.countMin, rule.countMax};
        if (ImGui::DragInt2("Group (least, most)", group, 0.1f, 1, 64))
        {
            rule.countMin = group[0];
            rule.countMax = std::max(group[0], group[1]);
            changed = true;
        }
        if (ImGui::IsItemHovered())
        {
            ImGui::SetTooltip("How many of the prefab a point it takes gets: one on the point, the rest in a ring round it.");
        }
        if (rule.countMax > 1)
        {
            changed |= ImGui::DragFloat("Group spread (m)", &rule.spread, 0.05f, 0.f, 1000.f, "%.2f");
        }
        changed |= ImGui::DragFloat("Keep apart (m)", &rule.apart, 0.1f, 0.f, 10000.f, "%.1f");
        if (ImGui::IsItemHovered())
        {
            ImGui::SetTooltip("Metres to keep from the others of this rule. 0: none.");
        }
        changed |= ImGui::DragFloat("Cost", &rule.cost, 0.1f, 0.f, 100000.f, "%.1f");
        if (ImGui::IsItemHovered())
        {
            ImGui::SetTooltip("What each one costs of its room's budget (Room budget, above). 0: free.");
        }
        if (!builder.locks().empty())
        {
            int zones[2] = {rule.minZone, rule.maxZone};
            if (ImGui::DragInt2("Zones (least, most)", zones, 0.1f, -1, 16))
            {
                rule.minZone = zones[0];
                rule.maxZone = zones[1];
                changed = true;
            }
            if (ImGui::IsItemHovered())
            {
                ImGui::SetTooltip("The zones of the mission a room must be in: 0 round the start, then one a key.\n"
                                  "-1 as the most: no limit.");
            }
        }
        if (ImGui::SmallButton("Remove spawn"))
        {
            remove = static_cast<int>(i);
        }
        ImGui::Separator();
        ImGui::PopID();
    }
    if (remove >= 0)
    {
        rules.erase(rules.begin() + remove);
        changed = true;
    }
    if (ImGui::Button("Add spawn"))
    {
        rules.push_back(mh::DungeonSpawnRule{});
        changed = true;
    }
    if (changed)
    {
        builder.setSpawns(std::move(rules));
    }

    ImGui::SeparatorText("Mission");
    if (ImGui::IsItemHovered())
    {
        ImGui::SetTooltip(tilesModel ? "Keys to find, in an order that can always be followed, the end room behind the last.\n"
                                       "Each is put in a room as a node \"Key n\". A level of tiles has no doors to lock:\n"
                                       "it gets the keys and the zones, which the spawn rules can ask for."
                                     : "Keys to find and the doors they open, in an order that can always be followed,\n"
                                       "the end room behind the last. Each key is put in a room as a node \"Key n\" and\n"
                                       "every door between two zones gets the door prefab as \"Lock n m\".");
    }
    std::vector<mh::DungeonLockEntry> locks = builder.locks();
    bool locksChanged = false;
    int removeLock = -1;
    for (std::size_t i = 0; i < locks.size(); ++i)
    {
        mh::DungeonLockEntry& lock = locks[i];
        ImGui::PushID(2000 + static_cast<int>(i));
        ImGui::Text("Key %d", static_cast<int>(i) + 1);
        locksChanged |= drawPrefabIdCombo("Key prefab", lock.key);
        if (!tilesModel)
        {
            locksChanged |= drawPrefabIdCombo("Door prefab", lock.door);
            char point[64];
            std::snprintf(point, sizeof(point), "%s", lock.point.c_str());
            if (ImGui::InputText("Key point", point, sizeof(point)))
            {
                lock.point = point;
                locksChanged = true;
            }
            if (ImGui::IsItemHovered())
            {
                ImGui::SetTooltip("The key goes on a node of its room whose name starts with this,\n"
                                  "on any spawn point of the room if there is none, or in its middle.");
            }
        }
        if (ImGui::SmallButton("Remove key"))
        {
            removeLock = static_cast<int>(i);
        }
        ImGui::Separator();
        ImGui::PopID();
    }
    if (removeLock >= 0)
    {
        locks.erase(locks.begin() + removeLock);
        locksChanged = true;
    }
    if (locks.size() < 16 && ImGui::Button("Add key"))
    {
        locks.push_back(mh::DungeonLockEntry{});
        locksChanged = true;
    }
    if (locksChanged)
    {
        builder.setLocks(std::move(locks));
    }
    if (!builder.plan().keyRooms.empty())
    {
        std::string where;
        for (std::size_t i = 0; i < builder.plan().keyRooms.size(); ++i)
        {
            where += (i ? ", " : "") + std::string("key ") + std::to_string(i + 1) + " in room " + std::to_string(builder.plan().keyRooms[i]);
        }
        ImGui::TextWrapped("Last level: %s.", where.c_str());
    }
}

void Editor::drawDungeonPrefabRooms(mh::DungeonBuilder& builder)
{
    ImGui::SeparatorText("Rooms");
    std::vector<mh::DungeonRoomEntry> rooms = builder.rooms();
    bool roomsChanged = false;
    int removeRoom = -1;
    for (std::size_t i = 0; i < rooms.size(); ++i)
    {
        ImGui::PushID(static_cast<int>(i));
        roomsChanged |= drawPrefabIdCombo("Prefab", rooms[i].prefab);
        int cells[2] = {rooms[i].width, rooms[i].depth};
        if (ImGui::DragInt2("Cells (x, z)", cells, 0.1f, 1, 64))
        {
            rooms[i].width = cells[0];
            rooms[i].depth = cells[1];
            roomsChanged = true;
        }
        roomsChanged |= ImGui::DragFloat("Weight", &rooms[i].weight, 0.05f, 0.f, 1000.f, "%.2f");
        if (ImGui::IsItemHovered())
        {
            ImGui::SetTooltip("How often it is picked next to the others. 0 never.");
        }
        if (ImGui::SmallButton("Remove room"))
        {
            removeRoom = static_cast<int>(i);
        }
        ImGui::Separator();
        ImGui::PopID();
    }
    if (removeRoom >= 0)
    {
        rooms.erase(rooms.begin() + removeRoom);
        roomsChanged = true;
    }
    if (ImGui::Button("Add room"))
    {
        rooms.push_back(mh::DungeonRoomEntry{});
        roomsChanged = true;
    }
    if (roomsChanged)
    {
        builder.setRooms(std::move(rooms));
    }

    std::string start = builder.startRoom();
    if (drawPrefabIdCombo("Start room", start))
    {
        builder.setStartRoom(start);
    }
    if (ImGui::IsItemHovered())
    {
        ImGui::SetTooltip("One of the rooms above, to start in. (none): any of them.");
    }
    std::string end = builder.endRoom();
    if (drawPrefabIdCombo("End room", end))
    {
        builder.setEndRoom(end);
    }
    if (ImGui::IsItemHovered())
    {
        ImGui::SetTooltip("One of the rooms above, placed last and as far from the start as the level allows,\n"
                          "and nowhere else. (none): the farthest room is the end.");
    }
    std::string doorway = builder.doorway();
    if (drawPrefabIdCombo("Doorway", doorway))
    {
        builder.setDoorway(doorway);
    }
    if (ImGui::IsItemHovered())
    {
        ImGui::SetTooltip("Put on every door two rooms share (an arch, a frame, a door that opens), placed like\n"
                          "the door cap. A door node named \"Door[wide] ...\" is of the kind \"wide\": it only joins\n"
                          "another of its kind, and gets the prefab \"<this> wide\" if there is one.");
    }
    std::string cap = builder.doorCap();
    if (drawPrefabIdCombo("Door cap", cap))
    {
        builder.setDoorCap(cap);
    }
    if (ImGui::IsItemHovered())
    {
        ImGui::SetTooltip("Closes a door that leads nowhere: its origin goes in the middle of the opening,\n"
                          "on the floor, its +Z out of the room. (none) leaves those doors open.");
    }
    char prefix[64];
    std::snprintf(prefix, sizeof(prefix), "%s", builder.doorPrefix().c_str());
    if (ImGui::InputText("Door prefix", prefix, sizeof(prefix)))
    {
        builder.setDoorPrefix(prefix);
    }
}

void Editor::drawSpringBonesInspector(mh::SpringBones& springs)
{
    ImGui::TextWrapped("Bones the character already has (hair, tail, skirt) swing after the animation. "
                       "Put this node under the character, beside its Animator.");
    float stiffness = springs.stiffness();
    if (ImGui::DragFloat("Stiffness", &stiffness, 0.0005f, 0.f, 1.f, "%.4f"))
    {
        springs.setStiffness(stiffness);
    }
    if (ImGui::IsItemHovered())
    {
        ImGui::SetTooltip("How far the tip is pulled back toward the animated pose each 1/60 s, in metres.");
    }
    float drag = springs.drag();
    if (ImGui::SliderFloat("Drag", &drag, 0.f, 1.f))
    {
        springs.setDrag(drag);
    }
    if (ImGui::IsItemHovered())
    {
        ImGui::SetTooltip("The share of its speed a tip loses each 1/60 s. Low swings long.");
    }
    const mh::vector3 force = springs.force();
    float xyz[3] = {force.x, force.y, force.z};
    if (ImGui::DragFloat3("Force", xyz, 0.00005f, -1.f, 1.f, "%.5f"))
    {
        springs.setForce({xyz[0], xyz[1], xyz[2]});
    }
    if (ImGui::IsItemHovered())
    {
        ImGui::SetTooltip("A push in the world each 1/60 s, in metres. Gravity is a small negative Y.");
    }
    float radius = springs.radius();
    if (ImGui::DragFloat("Radius", &radius, 0.001f, 0.f, 1.f, "%.3f"))
    {
        springs.setRadius(radius);
    }
    float weight = springs.weight();
    if (ImGui::SliderFloat("Weight", &weight, 0.f, 1.f))
    {
        springs.setWeight(weight);
    }

    ImGui::Separator();
    ImGui::TextDisabled("Bones (%d)", static_cast<int>(springs.bones().size()));
    std::vector<mh::SpringBoneEntry> bones = springs.bones();
    bool bonesChanged = false;
    int removeBone = -1;
    for (int i = 0; i < static_cast<int>(bones.size()); ++i)
    {
        ImGui::PushID(i);
        char name[128] = {};
        std::snprintf(name, sizeof(name), "%s", bones[static_cast<std::size_t>(i)].bone.c_str());
        ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x * 0.55f);
        if (ImGui::InputText("##bone", name, sizeof(name)))
        {
            bones[static_cast<std::size_t>(i)].bone = name;
            bonesChanged = true;
        }
        ImGui::SameLine();
        if (ImGui::Checkbox("Chain", &bones[static_cast<std::size_t>(i)].chain))
        {
            bonesChanged = true;
        }
        ImGui::SameLine();
        if (ImGui::SmallButton("x"))
        {
            removeBone = i;
        }
        ImGui::PopID();
    }
    if (removeBone >= 0)
    {
        bones.erase(bones.begin() + removeBone);
        bonesChanged = true;
    }
    if (ImGui::SmallButton("Add bone"))
    {
        bones.push_back({});
        bonesChanged = true;
    }
    if (ImGui::IsItemHovered())
    {
        ImGui::SetTooltip("The name of a bone node. With Chain, every bone below it swings too.");
    }
    if (bonesChanged)
    {
        springs.setBones(std::move(bones));
    }

    ImGui::Separator();
    ImGui::TextDisabled("Collider balls (%d)", static_cast<int>(springs.colliders().size()));
    std::vector<mh::SpringBoneCollider> colliders = springs.colliders();
    bool collidersChanged = false;
    int removeCollider = -1;
    for (int i = 0; i < static_cast<int>(colliders.size()); ++i)
    {
        ImGui::PushID(1000 + i);
        mh::SpringBoneCollider& collider = colliders[static_cast<std::size_t>(i)];
        char name[128] = {};
        std::snprintf(name, sizeof(name), "%s", collider.bone.c_str());
        if (ImGui::InputText("Bone", name, sizeof(name)))
        {
            collider.bone = name;
            collidersChanged = true;
        }
        float offset[3] = {collider.offset.x, collider.offset.y, collider.offset.z};
        if (ImGui::DragFloat3("Offset", offset, 0.005f))
        {
            collider.offset = {offset[0], offset[1], offset[2]};
            collidersChanged = true;
        }
        if (ImGui::DragFloat("Ball radius", &collider.radius, 0.005f, 0.f, 5.f))
        {
            collidersChanged = true;
        }
        if (ImGui::SmallButton("Remove"))
        {
            removeCollider = i;
        }
        ImGui::Separator();
        ImGui::PopID();
    }
    if (removeCollider >= 0)
    {
        colliders.erase(colliders.begin() + removeCollider);
        collidersChanged = true;
    }
    if (ImGui::SmallButton("Add ball"))
    {
        colliders.push_back({});
        collidersChanged = true;
    }
    if (collidersChanged)
    {
        springs.setColliders(std::move(colliders));
    }
    ImGui::TextDisabled("It swings in Play.");
}

void Editor::drawTailAnimatorInspector(mh::TailAnimator& tail)
{
    ImGui::TextWrapped("Chains of bones the character already has (a tail, ears, tentacles, hair) trail and wave "
                       "after the animation. Put this node under the character, beside its Animator.");
    mh::TailAnimatorSettings s = tail.settings();
    bool changed = false;
    const auto tip = [](const char* text) {
        if (text && ImGui::IsItemHovered())
        {
            ImGui::SetTooltip("%s", text);
        }
    };
    const auto slider = [&](const char* label, float& value, float low, float high, const char* text) {
        changed |= ImGui::SliderFloat(label, &value, low, high);
        tip(text);
    };
    const auto drag = [&](const char* label, float& value, float speed, float low, float high, const char* text) {
        changed |= ImGui::DragFloat(label, &value, speed, low, high);
        tip(text);
    };
    const auto vector = [&](const char* label, mh::vector3& value, float speed, const char* text) {
        float xyz[3] = {value.x, value.y, value.z};
        if (ImGui::DragFloat3(label, xyz, speed))
        {
            value = {xyz[0], xyz[1], xyz[2]};
            changed = true;
        }
        tip(text);
    };
    const auto flag = [&](const char* label, bool& value, const char* text) {
        changed |= ImGui::Checkbox(label, &value);
        tip(text);
    };
    // A value's curve along the chain: off is the same value for every bone.
    const auto along = [&](const char* id, mh::AnimCurve& curve) {
        ImGui::PushID(id);
        bool on = !curve.keys.empty();
        const std::vector<mh::AnimCurve::Key> before = curve.keys;
        if (ImGui::Checkbox("Along the chain", &on))
        {
            if (!on)
            {
                curve.keys.clear();
            }
            changed = true;
        }
        tip("A curve that multiplies the value: read at the left for the first bone, at the right for the tip.");
        if (on)
        {
            drawAnimCurveEditor("curve", curve, nullptr);
            bool same = before.size() == curve.keys.size();
            for (std::size_t k = 0; same && k < before.size(); ++k)
            {
                const mh::AnimCurve::Key& a = before[k];
                const mh::AnimCurve::Key& b = curve.keys[k];
                same = a.t == b.t && a.v == b.v && a.interp == b.interp && a.inTangent == b.inTangent &&
                       a.outTangent == b.outTangent && a.autoTangent == b.autoTangent;
            }
            changed |= !same;
        }
        ImGui::PopID();
    };

    ImGui::Separator();
    ImGui::TextDisabled("Chains (%d)", static_cast<int>(tail.chains().size()));
    std::vector<mh::TailChain> chains = tail.chains();
    bool chainsChanged = false;
    int removeChain = -1;
    for (int i = 0; i < static_cast<int>(chains.size()); ++i)
    {
        ImGui::PushID(i);
        mh::TailChain& chain = chains[static_cast<std::size_t>(i)];
        char first[128] = {};
        std::snprintf(first, sizeof(first), "%s", chain.start.c_str());
        ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x * 0.4f);
        if (ImGui::InputText("##start", first, sizeof(first)))
        {
            chain.start = first;
            chainsChanged = true;
        }
        tip("The first bone that moves: the name of a bone node.");
        ImGui::SameLine();
        char last[128] = {};
        std::snprintf(last, sizeof(last), "%s", chain.end.c_str());
        ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x * 0.6f);
        if (ImGui::InputTextWithHint("##end", "to the last bone", last, sizeof(last)))
        {
            chain.end = last;
            chainsChanged = true;
        }
        tip("The last bone. Empty: the first child of each bone is followed down to a bone with none.");
        ImGui::SameLine();
        if (ImGui::SmallButton("x"))
        {
            removeChain = i;
        }
        ImGui::PopID();
    }
    if (removeChain >= 0)
    {
        chains.erase(chains.begin() + removeChain);
        chainsChanged = true;
    }
    if (ImGui::SmallButton("Add chain"))
    {
        chains.push_back({});
        chainsChanged = true;
    }
    if (chainsChanged)
    {
        tail.setChains(std::move(chains));
    }
    // A mesh with no bones: it is given a chain of them, and this object is left as it is.
    mh::Node* holder = tail.node();
    mh::Node* owner = holder ? holder->parent() : nullptr;
    const mh::GameObject* plain = nullptr;
    if (owner)
    {
        for (const auto& object : owner->objects())
        {
            plain = plain ? plain : (object ? object->asGameObject() : nullptr);
        }
    }
    if (plain && plain->mesh() && !plain->mesh()->hasSkin() && ImGui::TreeNode("Give the parent's mesh bones"))
    {
        static int count = 8;
        static int axis = 0;
        static float smoothness = 0.8f;
        static const char* kAxes[] = {"auto", "x", "-x", "y", "-y", "z", "-z"};
        ImGui::TextWrapped("The mesh of %s has no bones. This makes a copy of it with a chain of bones along one of its "
                           "axes, draws that one in its place, and adds a Tail animator on the chain.", owner->name().c_str());
        ImGui::SliderInt("Bones", &count, 1, 64);
        ImGui::Combo("Along", &axis, "The longest side\0X\0-X\0Y\0-Y\0Z\0-Z\0");
        tip("The chain starts at the low end of the axis; with a minus, at the high end.");
        ImGui::SliderFloat("Smoothness", &smoothness, 0.f, 1.f);
        tip("How much two neighbouring bones share the mesh where they meet: 0 folds, 1 bends.");
        if (ImGui::Button("Give it bones"))
        {
            mh::ChainSkinOptions options;
            options.bones = count;
            options.smoothness = smoothness;
            nlohmann::json made;
            std::string error;
            // No name: the first one free in the character.
            options.name.clear();
            skinNodeMeshToChain(*owner, options, kAxes[axis], made, error);
        }
        ImGui::TreePop();
    }

    if (ImGui::CollapsingHeader("Motion", ImGuiTreeNodeFlags_DefaultOpen))
    {
        ImGui::PushID("motion");
        int firstBone = static_cast<int>(s.firstBone);
        if (ImGui::Combo("First bone", &firstBone, "Turns\0Stays\0Trails too\0"))
        {
            s.firstBone = static_cast<mh::TailFirstBone>(firstBone);
            changed = true;
        }
        tip("Turns: it turns, and its origin stays where the animation puts it.\nStays: it is as the animation has it, "
            "and the chain trails from its end.\nTrails too: its origin trails as well.");
        slider("Slithery", s.slithery, 0.f, 1.2f,
               "0: each bone holds to where the animation points it, like a branch.\n1: each bone follows the one "
               "before it, like a tentacle or an animal's tail.");
        along("slithery", s.slitheryCurve);
        slider("Curling", s.curling, 0.f, 1.f, "0: the bones hurry to their place. 1: they take their time and the chain curls more.");
        along("curling", s.curlingCurve);
        slider("Springiness", s.springiness, 0.f, 1.f, "How much of its speed a bone keeps: 0 settles at once, 1 bounces.");
        along("springiness", s.springinessCurve);
        slider("Reaction speed", s.reactionSpeed, 0.f, 1.f, "Under 1 the bones go to their place more slowly, as under water.");
        along("reaction", s.reactionSpeedCurve);
        slider("Rotation relevancy", s.rotationRelevancy, 0.f, 1.f, "Under 1 a turn travels down the chain more slowly.");
        along("rotation", s.rotationRelevancyCurve);
        int smoothing = static_cast<int>(s.smoothing);
        if (ImGui::Combo("Smoothing", &smoothing, "Quick\0Accelerating\0Linear\0"))
        {
            s.smoothing = static_cast<mh::TailSmoothing>(smoothing);
            changed = true;
        }
        tip("How a bone goes to its place when the two speeds above are under 1.");
        slider("Sustain", s.sustain, 0.f, 1.f, "Over 0 the chain goes on swinging for a while after a move.");
        slider("Unify bendiness", s.unifyBendiness, 0.f, 1.f,
               "Over 0, chains of few long bones and of many short ones bend about the same.");
        slider("Tangle", s.tangle, -1.f, 1.f,
               "Over 0 each bone makes more of the turn the one before gives it, and the chain knots.\nUnder 0 less, and a "
               "swing dies out along it.");
        slider("Roll lag", s.rollLag, 0.f, 1.f, "Over 0 a roll of the first bone travels down the chain as a twist.");
        slider("Weight", s.weight, 0.f, 1.f, "0 leaves the animation as it is, 1 is the whole motion.");
        along("weight", s.weightCurve);
        slider("Ignore animation", s.ignoreAnimation, 0.f, 1.f,
               "1: the bones are taken as they were when the scene started, whatever a clip does with them.");
        ImGui::PopID();
    }
    if (ImGui::CollapsingHeader("Limits"))
    {
        ImGui::PushID("limits");
        slider("Max stretching", s.maxStretching, 0.f, 1.f, "How far a bone may get longer: 0 not at all, 1 as far as it is pulled.");
        slider("Angle limit", s.angleLimit, 1.f, 181.f, "The most a bone turns from where the animation points it, in degrees. 181: no limit.");
        vector("Angle limit axis", s.angleLimitAxis, 0.01f, "Not zero: only the turn about this axis of the bone is limited.");
        float range[2] = {s.angleLimitRange.x, s.angleLimitRange.y};
        if (ImGui::DragFloat2("Angle range", range, 0.5f, -180.f, 180.f))
        {
            s.angleLimitRange = {range[0], range[1]};
            changed = true;
        }
        tip("With an axis: the least and the most it turns about it, in degrees. Two equal numbers: the angle limit both ways.");
        slider("Limit smoothing", s.limitSmoothing, 0.f, 1.f, "0 stops at the limit at once, 1 is brought back softly.");
        slider("Motion influence", s.motionInfluence, 0.f, 1.5f,
               "How much of the character's own movement the chain feels. 0: only turns move it.");
        slider("Motion influence Y", s.motionInfluenceY, 0.f, 1.f, "The same for the movement up and down, when the one above is not 1.");
        if (ImGui::Combo("Flat (2D)", &s.axis2D, "Off\0X\0Y\0Z\0"))
        {
            changed = true;
        }
        tip("The bones do not move along that axis of the bone before them.");
        flag("Bones only turn", s.rotationOnly, "The bones are never moved: they keep the length the animation gives them exactly.");
        ImGui::PopID();
    }
    if (ImGui::CollapsingHeader("Shape"))
    {
        ImGui::PushID("shape");
        vector("Rotation offset", s.rotationOffset, 0.5f, "Turns the first bone, in degrees.");
        vector("Curving", s.curving, 0.25f, "Turns each bone a little more than the one before, in degrees: a curl.");
        along("curving", s.curvingCurve);
        vector("Gravity", s.gravity, 0.02f, "A pull in the world. (0, -1, 0) bends a slack tail a little, (0, -10, 0) lets it hang.");
        along("gravity", s.gravityCurve);
        drag("Length", s.lengthMultiplier, 0.01f, 0.f, 10.f, "1 is the length the bones have.");
        along("length", s.lengthCurve);
        vector("End offset", s.endOffset, 0.005f,
               "Where the last bone ends, along its own axes. Zero: where its first child is, or as far as the bone before is long.");
        ImGui::PopID();
    }
    if (ImGui::CollapsingHeader("Waving"))
    {
        ImGui::PushID("waving");
        flag("Waving", s.waving, "The first bone swings by itself.");
        int wave = static_cast<int>(s.wave);
        if (ImGui::Combo("Wave", &wave, "Sine\0Noise\0"))
        {
            s.wave = static_cast<mh::TailWave>(wave);
            changed = true;
        }
        drag("Speed", s.wavingSpeed, 0.05f, 0.f, 50.f, nullptr);
        drag("Range", s.wavingRange, 0.01f, 0.f, 10.f, nullptr);
        vector("Axis", s.wavingAxis, 0.01f, "How much of the swing goes about each axis of the first bone.");
        flag("Second wave", s.wavingCosine, "Sine only: a second, slower wave on top.");
        drag("Cycle", s.wavingCycle, 0.05f, -1000.f, 1000.f,
             "0: each chain starts somewhere of its own. Another value: chains given the same number wave together.");
        drag("Alternate", s.wavingAlternate, 0.05f, -1000.f, 1000.f, "Noise only: another number, another wave.");
        ImGui::PopID();
    }
    if (ImGui::CollapsingHeader("Wind"))
    {
        ImGui::PushID("wind");
        vector("Wind", s.wind, 0.02f, "A push in the world, in the units of gravity.");
        slider("Gusts", s.windGusts, 0.f, 1.f, "How much its strength comes and goes.");
        drag("Turbulence", s.windTurbulence, 0.01f, 0.f, 10.f, "A push that keeps changing its way, as a share of the wind's strength.");
        drag("Speed", s.windSpeed, 0.02f, 0.f, 20.f, "How fast the gusts and the turbulence change.");
        drag("Scene wind", s.windInfluence, 0.01f, 0.f, 10.f, "How much of the wind of the scene's Wind nodes it takes, on top of its own.");
        ImGui::PopID();
    }
    if (ImGui::CollapsingHeader("Colliders"))
    {
        ImGui::PushID("colliders");
        drag("Bone radius", s.radius, 0.001f, 0.f, 5.f, "How far a bone's origin stays from a collider, in metres.");
        drag("Radius from length", s.radiusFromLength, 0.01f, 0.f, 10.f,
             "Over 0: the radius is this share of the length of the bone before, in place of the one above.");
        along("radius", s.radiusCurve);
        int held = static_cast<int>(s.collisionShape);
        if (ImGui::Combo("Held out", &held, "The bones' origins\0The whole bones\0"))
        {
            s.collisionShape = static_cast<mh::TailCollisionShape>(held);
            changed = true;
        }
        tip("The whole bones: a capsule from each origin to the next, so nothing thin passes between two of them.");
        slider("Slippery", s.slippery, 0.f, 1.f, "How much of its speed a bone that touches a collider keeps.");
        along("slippery", s.slipperyCurve);
        slider("Reflect", s.reflect, 0.f, 1.f, "0: a bone that touches a collider lies along it. 1: it bounces off.");
        along("reflect", s.reflectCurve);
        slider("Damping", s.collisionDamping, 0.f, 1.f,
               "Over 0 a touch comes and goes slowly and does not throw the bone off: a chain that shakes against a collider stops.");
        along("damping", s.collisionDampingCurve);
        flag("First collider only", s.cheapCollision, "A bone stops at the first collider that touches it. Cheaper; it shakes between two.");
        flag("Flat (2D game)", s.collide2D, "Everything is taken by its outline on the world's XY plane, whatever its depth.");
        flag("Its own chains", s.collideChains, "The chains of this object stay out of one another.");
        flag("The scene's colliders", s.collideWorld,
             "The bones stay out of the solid colliders of the scene's physics too. The character's own are passed through.");
        if (s.collideWorld)
        {
            if (ImGui::TreeNode("Layers##TailWorld"))
            {
                for (int i = 0; i < mh::kLayerCount; ++i)
                {
                    bool on = (s.worldLayers & (1u << i)) != 0;
                    if (ImGui::Checkbox(mh::kLayerNames[i], &on))
                    {
                        s.worldLayers = on ? (s.worldLayers | (1u << i)) : (s.worldLayers & ~(1u << i));
                        changed = true;
                    }
                }
                ImGui::TreePop();
            }
            std::string joined;
            for (const std::string& name : s.worldIgnore)
            {
                joined += (joined.empty() ? "" : ", ") + name;
            }
            char names[512] = {};
            std::snprintf(names, sizeof(names), "%s", joined.c_str());
            if (ImGui::InputText("Passed through", names, sizeof(names)))
            {
                s.worldIgnore.clear();
                std::string name;
                for (const char* c = names;; ++c)
                {
                    if (*c == ',' || *c == 0)
                    {
                        const std::size_t first = name.find_first_not_of(' ');
                        const std::size_t last = name.find_last_not_of(' ');
                        if (first != std::string::npos)
                        {
                            s.worldIgnore.push_back(name.substr(first, last - first + 1));
                        }
                        name.clear();
                        if (*c == 0)
                        {
                            break;
                        }
                    }
                    else
                    {
                        name += *c;
                    }
                }
                changed = true;
            }
            tip("Nodes whose colliders, and those of the nodes under them, are passed through: names with commas between.");
        }
        ImGui::TextDisabled("Its own colliders");
        std::vector<mh::TailCollider> colliders = tail.colliders();
        bool collidersChanged = false;
        int removeCollider = -1;
        for (int i = 0; i < static_cast<int>(colliders.size()); ++i)
        {
            ImGui::PushID(i);
            ImGui::Separator();
            mh::TailCollider& collider = colliders[static_cast<std::size_t>(i)];
            char name[128] = {};
            std::snprintf(name, sizeof(name), "%s", collider.node.c_str());
            if (ImGui::InputText("Node", name, sizeof(name)))
            {
                collider.node = name;
                collidersChanged = true;
            }
            tip("The node that carries it: looked for under the character, then in the whole scene.");
            int shape = static_cast<int>(collider.shape);
            if (ImGui::Combo("Shape", &shape, "Sphere\0Capsule\0Box\0Plane\0"))
            {
                collider.shape = static_cast<mh::TailColliderShape>(shape);
                collidersChanged = true;
            }
            float offset[3] = {collider.offset.x, collider.offset.y, collider.offset.z};
            if (ImGui::DragFloat3("Offset", offset, 0.005f))
            {
                collider.offset = {offset[0], offset[1], offset[2]};
                collidersChanged = true;
            }
            if (collider.shape == mh::TailColliderShape::Sphere || collider.shape == mh::TailColliderShape::Capsule)
            {
                collidersChanged |= ImGui::DragFloat("Radius", &collider.radius, 0.005f, 0.f, 50.f);
            }
            if (collider.shape == mh::TailColliderShape::Capsule)
            {
                collidersChanged |= ImGui::DragFloat("Height", &collider.height, 0.005f, 0.f, 50.f);
                tip("Between the two balls' centres, along the node's Y.");
            }
            if (collider.shape == mh::TailColliderShape::Box)
            {
                float half[3] = {collider.halfSize.x, collider.halfSize.y, collider.halfSize.z};
                if (ImGui::DragFloat3("Half size", half, 0.005f, 0.f, 100.f))
                {
                    collider.halfSize = {half[0], half[1], half[2]};
                    collidersChanged = true;
                }
            }
            if (ImGui::SmallButton("Remove"))
            {
                removeCollider = i;
            }
            ImGui::PopID();
        }
        if (removeCollider >= 0)
        {
            colliders.erase(colliders.begin() + removeCollider);
            collidersChanged = true;
        }
        if (ImGui::SmallButton("Add collider"))
        {
            colliders.push_back({});
            collidersChanged = true;
        }
        if (collidersChanged)
        {
            tail.setColliders(std::move(colliders));
        }
        ImGui::PopID();
    }
    if (ImGui::CollapsingHeader("Deflection"))
    {
        ImGui::PushID("deflection");
        slider("Deflection", s.deflection, 0.f, 1.f, "A chain bent by a collider straightens toward the bend.");
        slider("Start angle", s.deflectionAngle, 1.f, 89.f, "The bend, in degrees, it starts at.");
        slider("Smooth", s.deflectionSmooth, 0.f, 1.f, "0 at once, 1 comes and goes slowly.");
        flag("Only against colliders", s.deflectOnlyCollisions, "Off: any bend counts.");
        ImGui::TextDisabled("Falloff");
        along("falloff", s.deflectionFalloff);
        ImGui::PopID();
    }
    if (ImGui::CollapsingHeader("Reaching"))
    {
        ImGui::PushID("reaching");
        flag("Reach", s.ik, "The chain bends for its tip to touch a point.");
        char target[128] = {};
        std::snprintf(target, sizeof(target), "%s", s.ikTarget.c_str());
        if (ImGui::InputText("Target", target, sizeof(target)))
        {
            s.ikTarget = target;
            changed = true;
        }
        tip("The node it reaches for: looked for under the character, then in the whole scene.");
        slider("Blend", s.ikBlend, 0.f, 1.f, nullptr);
        changed |= ImGui::SliderInt("Iterations", &s.ikIterations, 1, 32);
        slider("Bone weight", s.ikWeight, 0.f, 1.f, "How much of each turn a bone takes: the first bone this much, the last about a quarter of it.");
        along("ikWeight", s.ikWeightCurve);
        slider("Angle limit##reach", s.ikAngleLimit, 0.f, 181.f, "The most a bone turns from the animation to reach, in degrees; the first bones less.");
        along("ikAngle", s.ikAngleLimitCurve);
        slider("Twist limit", s.ikTwistLimit, 0.f, 181.f, "The most a bone twists about itself to reach, in degrees. 181: no limit.");
        flag("From the first bone", s.ikInvert, "The bones are turned from the first to the last: the chain points at the target sooner and curls less.");
        flag("Goes on from the last bend", s.ikContinuous, "It starts each frame from the bend it had, not from the animation.");
        drag("Smoothing", s.ikSmoothing, 0.01f, 0.f, 10.f, "Over 0 the target is followed late.");
        drag("Stretch", s.ikStretch, 0.01f, 0.f, 5.f, "Over 0 the bones get longer for a target out of reach, each by up to this share of its length.");
        along("ikStretch", s.ikStretchCurve);
        slider("Align the end", s.ikAlignEnd, 0.f, 1.f, "1: the last bone turns as the target node is turned.");
        ImGui::PopID();
    }
    if (ImGui::CollapsingHeader("Running"))
    {
        ImGui::PushID("running");
        drag("Time scale", s.timeScale, 0.01f, 0.f, 10.f, "How fast time goes for the chain: 0.5 is slow motion, 0 holds it still.");
        drag("Update rate", s.updateRate, 1.f, 10.f, 240.f, "Ticks a second. The motion is tuned for 60.");
        changed |= ImGui::SliderInt("Most ticks a frame", &s.maxTicks, 1, 16);
        flag("Prewarm", s.prewarm, "It starts settled, as if it had been running for a second.");
        drag("Max distance", s.maxDistance, 0.5f, 0.f, 100000.f,
             "Over 0: further than this from the camera, in metres, it fades to the animation and stops working.");
        slider("Distance margin", s.distanceMargin, 0.f, 1.f, "Once near it stops only past the distance and this share of it.");
        char from[128] = {};
        std::snprintf(from, sizeof(from), "%s", s.distanceFrom.c_str());
        if (ImGui::InputText("Distance from", from, sizeof(from)))
        {
            s.distanceFrom = from;
            changed = true;
        }
        tip("The node the distance is measured from, in place of the camera.");
        flag("Distance on the ground", s.distanceFlat, "The distance is measured without the height.");
        drag("Fade time", s.fadeTime, 0.01f, 0.f, 10.f, "Seconds that fade takes.");
        flag("Only when in view", s.onlyWhenVisible, "It does nothing while the chain is out of the camera's view.");
        flag("To the skin only", s.skinOnly,
             "The motion goes to the skin alone and the bones' nodes stay as the animation has them.\nCheaper, for a chain nothing hangs from.");
        ImGui::PopID();
    }
    if (changed)
    {
        tail.setSettings(s);
    }
    ImGui::TextDisabled("It moves in Play.");
}

void Editor::drawWindInspector(mh::Wind& wind)
{
    ImGui::TextWrapped("The wind of the scene. It blows the way this node points (-Z), and the tail animators take it.");
    mh::WindSettings s = wind.settings();
    bool changed = false;
    const auto drag = [&](const char* label, float& value, float speed, float low, float high, const char* text) {
        changed |= ImGui::DragFloat(label, &value, speed, low, high);
        if (text && ImGui::IsItemHovered())
        {
            ImGui::SetTooltip("%s", text);
        }
    };
    drag("Strength", s.strength, 0.02f, 0.f, 100.f, "In the units of a tail animator's gravity: 1 leans a slack tail a little, 10 carries it flat.");
    drag("Wander", s.wander, 0.5f, 0.f, 180.f, "How far it turns away from where the node points, to each side, in degrees.");
    drag("Wander speed", s.wanderSpeed, 0.01f, 0.f, 20.f, nullptr);
    drag("Gusts", s.gusts, 0.01f, 0.f, 1.f, "How much the strength comes and goes: 0 steady, 1 from none to twice.");
    drag("Gust speed", s.gustSpeed, 0.01f, 0.f, 20.f, nullptr);
    drag("Turbulence", s.turbulence, 0.01f, 0.f, 10.f, "A push that keeps changing its way, as a share of the strength.");
    drag("Turbulence speed", s.turbulenceSpeed, 0.01f, 0.f, 20.f, nullptr);
    drag("Variation", s.variation, 0.01f, 0.f, 1.f, "How much the strength differs from place to place.");
    drag("Variation size", s.variationSize, 0.1f, 0.01f, 10000.f, "How far apart two places are, in metres, that have a wind of their own.");
    drag("Radius", s.radius, 0.1f, 0.f, 100000.f, "Over 0: it blows inside a ball of this radius round the node. 0: everywhere.");
    if (changed)
    {
        wind.setSettings(s);
    }
}

void Editor::drawRagdollInspector(mh::Ragdoll& ragdoll)
{
    bool active = ragdoll.active();
    if (ImGui::Checkbox("Limp", &active))
    {
        ragdoll.setActive(active);
    }
    if (ImGui::IsItemHovered())
    {
        ImGui::SetTooltip(
            "On: the physics moves the body in place of the animation (in Play).\n"
            "Saved with the scene. A script turns it on with setActive(true) and push().");
    }
    if (ragdoll.simulating())
    {
        ImGui::SameLine();
        ImGui::TextDisabled("%d parts", ragdoll.partCount());
    }
    else if (ragdoll.gettingUp())
    {
        ImGui::SameLine();
        ImGui::TextDisabled("getting up");
    }
    float mass = ragdoll.mass();
    if (ImGui::DragFloat("Mass (kg)", &mass, 0.5f, 0.1f, 10000.f))
    {
        ragdoll.setMass(mass);
    }
    float friction = ragdoll.friction();
    if (ImGui::SliderFloat("Friction", &friction, 0.f, 2.f))
    {
        ragdoll.setFriction(friction);
    }
    float blendTime = ragdoll.blendTime();
    if (ImGui::DragFloat("Get-up time (s)", &blendTime, 0.01f, 0.f, 5.f, "%.2f"))
    {
        ragdoll.setBlendTime(blendTime);
    }
    if (ImGui::IsItemHovered())
    {
        ImGui::SetTooltip(
            "Turned off, the bones take this long to go from the fallen pose to the animation,\n"
            "and the character's node goes to the ground under the body. 0 snaps.");
    }
    bool selfCollide = ragdoll.selfCollide();
    if (ImGui::Checkbox("Parts collide with each other", &selfCollide))
    {
        ragdoll.setSelfCollide(selfCollide);
    }
    if (ImGui::IsItemHovered())
    {
        ImGui::SetTooltip("Off: limbs pass through the body. On needs radii that do not overlap at rest.");
    }

    ImGui::Separator();
    if (ImGui::Button("Fill from bone names"))
    {
        const int found = ragdoll.fillHumanoid();
        setStatus(found > 0 ? "Ragdoll: bones found by name" : "Ragdoll: no humanoid bone names under the character", 4.0);
    }
    if (ImGui::IsItemHovered())
    {
        ImGui::SetTooltip("Looks under the character for Hips, Spine, Head, LeftArm, LeftForeArm, LeftUpLeg, LeftLeg...");
    }
    std::vector<mh::RagdollBone> bones = ragdoll.bones();
    bool changed = false;
    int removeIndex = -1;
    ImGui::TextDisabled("Bone, radius (m), swing and twist (deg); H: a hinge (elbow, knee), then its min and max");
    for (int i = 0; i < static_cast<int>(bones.size()); ++i)
    {
        ImGui::PushID(i);
        mh::RagdollBone& bone = bones[static_cast<std::size_t>(i)];
        char name[128] = {};
        std::snprintf(name, sizeof(name), "%s", bone.bone.c_str());
        ImGui::SetNextItemWidth(150.f);
        if (ImGui::InputText("##bone", name, sizeof(name)))
        {
            bone.bone = name;
            changed = true;
        }
        ImGui::SameLine();
        ImGui::SetNextItemWidth(55.f);
        changed = ImGui::DragFloat("##radius", &bone.radius, 0.002f, 0.005f, 2.f, "%.3f") || changed;
        ImGui::SameLine();
        ImGui::SetNextItemWidth(45.f);
        changed = ImGui::DragFloat("##swing", &bone.swing, 0.5f, 0.f, 180.f, "%.0f") || changed;
        ImGui::SameLine();
        ImGui::SetNextItemWidth(45.f);
        changed = ImGui::DragFloat("##twist", &bone.twist, 0.5f, 0.f, 180.f, "%.0f") || changed;
        ImGui::SameLine();
        changed = ImGui::Checkbox("H", &bone.hinge) || changed;
        if (ImGui::IsItemHovered())
        {
            ImGui::SetTooltip(
                "A hinge in place of the cone: the bone turns one way only, like an elbow or a knee.\n"
                "\"Fill from bone names\" sets the axis so that forearms fold forward and shins back.");
        }
        ImGui::SameLine();
        if (bone.hinge)
        {
            ImGui::SetNextItemWidth(45.f);
            changed = ImGui::DragFloat("##hingeMin", &bone.hingeMin, 0.5f, -180.f, 0.f, "%.0f") || changed;
            ImGui::SameLine();
            ImGui::SetNextItemWidth(45.f);
            changed = ImGui::DragFloat("##hingeMax", &bone.hingeMax, 0.5f, 0.f, 180.f, "%.0f") || changed;
            ImGui::SameLine();
        }
        if (ImGui::SmallButton("x"))
        {
            removeIndex = i;
        }
        ImGui::PopID();
    }
    if (removeIndex >= 0)
    {
        bones.erase(bones.begin() + removeIndex);
        changed = true;
    }
    if (ImGui::SmallButton("Add bone"))
    {
        bones.push_back({});
        changed = true;
    }
    if (changed)
    {
        ragdoll.setBones(std::move(bones));
    }
}

void Editor::drawSoftBodyInspector(mh::SoftBody& soft)
{
    mh::Node* node = soft.node();
    const char* problem = "";
    const bool ready = node && soft.prepare(*node, &problem);
    if (!ready)
    {
        const std::string reason = problem;
        ImGui::TextColored(
            ImVec4(1.f, 0.6f, 0.3f, 1.f), "%s",
            reason == "skinned_mesh" ? "A skinned mesh is not simulated."
            : reason == "mesh_has_no_size" ? "The mesh has no size."
                                           : "The node needs a mesh: it is what the body simulates.");
    }
    else
    {
        ImGui::TextDisabled("%d points in %d cells of %.2f m", soft.pointCount(), soft.cellCount(), soft.lattice().cell);
    }
    float mass = soft.mass();
    if (ImGui::DragFloat("Mass (kg)", &mass, 0.1f, 0.001f, 100000.f))
    {
        soft.setMass(mass);
    }
    float stiffness = soft.stiffness();
    if (ImGui::SliderFloat("Stiffness", &stiffness, 0.f, 1.f))
    {
        soft.setStiffness(stiffness);
    }
    if (ImGui::IsItemHovered())
    {
        ImGui::SetTooltip("How hard it keeps its shape. 0.5 is firm rubber, 0.4 jelly, 0.3 a cushion that sags, 0.2 a sack that slumps; from 0.65 up it is nearly rigid.");
    }
    float volume = soft.volumeStiffness();
    if (ImGui::SliderFloat("Volume stiffness", &volume, 0.f, 1.f))
    {
        soft.setVolumeStiffness(volume);
    }
    if (ImGui::IsItemHovered())
    {
        ImGui::SetTooltip("How hard it keeps its volume. High bulges where it is squashed; low flattens like a sponge.");
    }
    float damping = soft.damping();
    if (ImGui::DragFloat("Damping", &damping, 0.01f, 0.f, 10.f))
    {
        soft.setDamping(damping);
    }
    if (ImGui::IsItemHovered())
    {
        ImGui::SetTooltip("How fast it stops wobbling. 0 wobbles for a long time.");
    }
    float friction = soft.friction();
    if (ImGui::DragFloat("Friction", &friction, 0.01f, 0.f, 4.f))
    {
        soft.setFriction(friction);
    }
    float bounce = soft.bounce();
    if (ImGui::SliderFloat("Bounce", &bounce, 0.f, 1.f))
    {
        soft.setBounce(bounce);
    }
    float gravity = soft.gravityScale();
    if (ImGui::DragFloat("Gravity scale", &gravity, 0.01f, -10.f, 10.f))
    {
        soft.setGravityScale(gravity);
    }
    int resolution = soft.resolution();
    if (ImGui::SliderInt("Resolution", &resolution, 1, mh::SoftBody::kMaxResolution))
    {
        soft.setResolution(resolution);
    }
    if (ImGui::IsItemHovered())
    {
        ImGui::SetTooltip(
            "Cells along the longest side of the mesh. More follow the shape closer and fold\n"
            "finer, and cost more: the points grow with its cube.");
    }
    int iterations = soft.iterations();
    if (ImGui::SliderInt("Iterations", &iterations, 1, 32))
    {
        soft.setIterations(iterations);
    }
    if (ImGui::IsItemHovered())
    {
        ImGui::SetTooltip("Solver passes a step. More make a stiff body stiffer, and cost more.");
    }
    std::uint32_t layer = soft.layer();
    drawLayerCombo("Layer", layer, true);
    if (layer != soft.layer())
    {
        soft.setLayer(layer);
    }
    ImGui::TextDisabled("It moves in Play. A game pushes it with SoftBody::addImpulse.");
}

void Editor::drawVehicleInspector(mh::Vehicle& vehicle)
{
    const mh::Collider* chassis = nullptr;
    if (vehicle.node())
    {
        for (const auto& object : vehicle.node()->objects())
        {
            if (!chassis && object && object->asCollider())
            {
                chassis = object->asCollider();
            }
        }
    }
    if (!chassis)
    {
        ImGui::TextColored(ImVec4(1.f, 0.6f, 0.3f, 1.f), "The node needs a Collider: it is the chassis.");
    }
    else if (chassis->motionType() != mh::MotionType::Dynamic)
    {
        ImGui::TextColored(ImVec4(1.f, 0.6f, 0.3f, 1.f), "The Collider has to be Dynamic.");
    }
    ImGui::TextDisabled("Forward is -Z. A game drives it with Vehicle::setInput.");

    if (ImGui::TreeNodeEx("Engine and gear box", ImGuiTreeNodeFlags_DefaultOpen))
    {
        float torque = vehicle.maxTorque();
        if (ImGui::DragFloat("Max torque (N m)", &torque, 5.f, 0.f, 100000.f))
        {
            vehicle.setMaxTorque(torque);
        }
        float rpm[2] = {vehicle.minRpm(), vehicle.maxRpm()};
        if (ImGui::DragFloat2("Idle / top (rpm)", rpm, 10.f, 1.f, 30000.f))
        {
            vehicle.setMinRpm(rpm[0]);
            vehicle.setMaxRpm(rpm[1]);
        }
        bool automatic = vehicle.automatic();
        if (ImGui::Checkbox("Automatic", &automatic))
        {
            vehicle.setAutomatic(automatic);
        }
        if (ImGui::IsItemHovered())
        {
            ImGui::SetTooltip(
                "On: it changes gear by itself and reverses with a negative throttle.\n"
                "Off: the game calls Vehicle::setGear (-1 reverse, 0 neutral, 1 first).");
        }
        if (vehicle.automatic())
        {
            float shift[2] = {vehicle.shiftDownRpm(), vehicle.shiftUpRpm()};
            if (ImGui::DragFloat2("Shift down / up (rpm)", shift, 10.f, 1.f, 30000.f))
            {
                vehicle.setShiftDownRpm(shift[0]);
                vehicle.setShiftUpRpm(shift[1]);
            }
        }
        std::vector<float> ratios = vehicle.gearRatios();
        bool ratiosChanged = false;
        for (std::size_t i = 0; i < ratios.size(); ++i)
        {
            ImGui::PushID(static_cast<int>(i));
            char label[32];
            std::snprintf(label, sizeof(label), "Gear %d", static_cast<int>(i) + 1);
            ratiosChanged = ImGui::DragFloat(label, &ratios[i], 0.01f, 0.01f, 20.f) || ratiosChanged;
            ImGui::PopID();
        }
        if (ratios.size() < static_cast<std::size_t>(mh::Vehicle::kMaxGears) && ImGui::SmallButton("Add gear"))
        {
            ratios.push_back(std::max(0.1f, ratios.back() * 0.75f));
            ratiosChanged = true;
        }
        if (ratios.size() > 1)
        {
            ImGui::SameLine();
            if (ImGui::SmallButton("Remove gear"))
            {
                ratios.pop_back();
                ratiosChanged = true;
            }
        }
        if (ratiosChanged)
        {
            vehicle.setGearRatios(ratios);
        }
        float reverse = vehicle.reverseRatio();
        if (ImGui::DragFloat("Reverse", &reverse, 0.01f, 0.01f, 20.f))
        {
            vehicle.setReverseRatio(reverse);
        }
        float differential = vehicle.differentialRatio();
        if (ImGui::DragFloat("Differential", &differential, 0.01f, 0.01f, 20.f))
        {
            vehicle.setDifferentialRatio(differential);
        }
        if (ImGui::IsItemHovered())
        {
            ImGui::SetTooltip("Turns of the gear box per turn of the wheels. Higher pulls harder and tops out sooner.");
        }
        float slip = vehicle.limitedSlip();
        if (ImGui::DragFloat("Limited slip", &slip, 0.01f, 1.f, 100.f))
        {
            vehicle.setLimitedSlip(slip);
        }
        if (ImGui::IsItemHovered())
        {
            ImGui::SetTooltip(
                "How much faster one wheel of an axle may turn than the other before all the\n"
                "torque goes to the slower one. 1 locks them together; a large number lets one spin.");
        }
        ImGui::TreePop();
    }

    if (ImGui::TreeNodeEx("Body", ImGuiTreeNodeFlags_DefaultOpen))
    {
        mh::vector3 mass = vehicle.centerOfMass();
        float values[3] = {mass.x, mass.y, mass.z};
        if (ImGui::DragFloat3("Centre of mass", values, 0.01f))
        {
            vehicle.setCenterOfMass({values[0], values[1], values[2]});
        }
        if (ImGui::IsItemHovered())
        {
            ImGui::SetTooltip(
                "Metres from the middle of the collider, along the node's axes.\n"
                "A car that rolls over in corners wants it lower: 0, -0.3, 0.");
        }
        bool keepInertia = vehicle.keepInertia();
        if (ImGui::Checkbox("Keep the collider's inertia", &keepInertia))
        {
            vehicle.setKeepInertia(keepInertia);
        }
        if (ImGui::IsItemHovered())
        {
            ImGui::SetTooltip(
                "With the centre of mass moved, the body is harder to turn and its springs a little\n"
                "stiffer: it rests a few centimetres higher. With this on it rests as with the centre\n"
                "in the middle, and vehicles tied by a joint stand level whatever centre each has.");
        }
        float antiRoll = vehicle.antiRoll();
        if (ImGui::DragFloat("Anti-roll bar (N/m)", &antiRoll, 10.f, 0.f, 1.0e6f))
        {
            vehicle.setAntiRoll(antiRoll);
        }
        float tilt = vehicle.maxTilt();
        if (ImGui::SliderFloat("Max tilt (deg)", &tilt, 1.f, 180.f))
        {
            vehicle.setMaxTilt(tilt);
        }
        if (ImGui::IsItemHovered())
        {
            ImGui::SetTooltip("The most it may lean from upright. 180 lets it roll over.");
        }
        int cast = static_cast<int>(vehicle.wheelCast());
        if (ImGui::Combo("Wheel cast", &cast, "Ray\0Cylinder\0"))
        {
            vehicle.setWheelCast(static_cast<mh::Vehicle::WheelCast>(cast));
        }
        if (ImGui::IsItemHovered())
        {
            ImGui::SetTooltip(
                "How a wheel finds the ground. Ray: one ray down its middle, cheap.\n"
                "Cylinder: the wheel's own shape, which climbs kerbs and steps.");
        }
        ImGui::TreePop();
    }

    std::vector<mh::VehicleWheel> wheels = vehicle.wheels();
    bool wheelsChanged = false;
    int removeWheel = -1;
    char header[48];
    std::snprintf(header, sizeof(header), "Wheels (%d)###VehicleWheels", static_cast<int>(wheels.size()));
    if (ImGui::TreeNodeEx(header, ImGuiTreeNodeFlags_DefaultOpen))
    {
        for (std::size_t i = 0; i < wheels.size(); ++i)
        {
            mh::VehicleWheel& wheel = wheels[i];
            ImGui::PushID(static_cast<int>(i));
            char title[96];
            std::snprintf(
                title, sizeof(title), "%d  %s%s%s###Wheel", static_cast<int>(i),
                wheel.node.empty() ? "(no node)" : wheel.node.c_str(), wheel.steer > 0.f ? "  steers" : "",
                wheel.driven ? "  driven" : "");
            if (ImGui::TreeNode(title))
            {
                char nodeName[256] = {};
                std::snprintf(nodeName, sizeof(nodeName), "%s", wheel.node.c_str());
                if (ImGui::InputText("Node", nodeName, sizeof(nodeName)))
                {
                    wheel.node = nodeName;
                    wheelsChanged = true;
                }
                if (ImGui::IsItemHovered())
                {
                    ImGui::SetTooltip(
                        "The node that shows this wheel: its name, or a path from the scene root.\n"
                        "The vehicle moves and turns it in play. Empty shows nothing.");
                }
                if (!wheel.node.empty() && !vehicle.wheelNode(static_cast<int>(i)))
                {
                    ImGui::TextColored(ImVec4(1.f, 0.6f, 0.3f, 1.f), "No node with that name.");
                }
                float position[3] = {wheel.position.x, wheel.position.y, wheel.position.z};
                if (ImGui::DragFloat3("Centre", position, 0.01f))
                {
                    wheel.position = {position[0], position[1], position[2]};
                    wheelsChanged = true;
                }
                if (ImGui::IsItemHovered())
                {
                    ImGui::SetTooltip("Where the middle of the wheel is modelled, in the vehicle node's space.");
                }
                float size[2] = {wheel.radius, wheel.width};
                if (ImGui::DragFloat2("Radius / width (m)", size, 0.005f, 0.01f, 10.f))
                {
                    wheel.radius = size[0];
                    wheel.width = size[1];
                    wheelsChanged = true;
                }
                float travel[2] = {wheel.suspensionUp, wheel.suspensionDown};
                if (ImGui::DragFloat2("Travel up / down (m)", travel, 0.005f, 0.f, 5.f))
                {
                    wheel.suspensionUp = travel[0];
                    wheel.suspensionDown = travel[1];
                    wheelsChanged = true;
                }
                float spring[2] = {wheel.springFrequency, wheel.springDamping};
                if (ImGui::DragFloat2("Spring (Hz) / damping", spring, 0.01f, 0.f, 30.f))
                {
                    wheel.springFrequency = spring[0];
                    wheel.springDamping = spring[1];
                    wheelsChanged = true;
                }
                if (ImGui::IsItemHovered())
                {
                    ImGui::SetTooltip(
                        "Cycles per second: 1 to 2 is a road car, 3 and more a race car.\n"
                        "Damping: 0 keeps bouncing, 1 settles without overshooting.");
                }
                wheelsChanged = ImGui::SliderFloat("Steer (deg)", &wheel.steer, 0.f, 89.f) || wheelsChanged;
                wheelsChanged = ImGui::Checkbox("Driven by the engine", &wheel.driven) || wheelsChanged;
                float brakes[2] = {wheel.brakeTorque, wheel.handBrakeTorque};
                if (ImGui::DragFloat2("Brake / hand brake (N m)", brakes, 10.f, 0.f, 1.0e6f))
                {
                    wheel.brakeTorque = brakes[0];
                    wheel.handBrakeTorque = brakes[1];
                    wheelsChanged = true;
                }
                wheelsChanged = ImGui::DragFloat("Grip", &wheel.grip, 0.01f, 0.f, 10.f) || wheelsChanged;
                if (ImGui::IsItemHovered())
                {
                    ImGui::SetTooltip("Multiplies the tyre's friction. 1 is a road tyre; below 1 slides, as on ice.");
                }
                if (ImGui::SmallButton("Remove wheel"))
                {
                    removeWheel = static_cast<int>(i);
                }
                ImGui::TreePop();
            }
            ImGui::PopID();
        }
        if (removeWheel >= 0)
        {
            wheels.erase(wheels.begin() + removeWheel);
            wheelsChanged = true;
        }
        if (wheels.size() < static_cast<std::size_t>(mh::Vehicle::kMaxWheels) && ImGui::SmallButton("Add wheel"))
        {
            wheels.push_back(wheels.empty() ? mh::VehicleWheel{} : wheels.back());
            wheels.back().node.clear();
            wheelsChanged = true;
        }
        if (wheelsChanged)
        {
            vehicle.setWheels(wheels);
        }
        if (ImGui::SmallButton("Centres from the wheel nodes"))
        {
            const int moved = vehicle.wheelPositionsFromNodes();
            setStatus(moved > 0 ? "Wheel centres taken from their nodes" : "No wheel has a node to take its centre from",
                      4.0);
        }
        if (ImGui::IsItemHovered())
        {
            ImGui::SetTooltip("Puts every wheel that names a node where that node is now.");
        }
        if (chassis && chassis->shape() == mh::ColliderShape::Box)
        {
            ImGui::SameLine();
            if (ImGui::SmallButton("Four wheels from the collider"))
            {
                vehicle.fillCar(chassis->center(), chassis->halfExtents());
            }
            if (ImGui::IsItemHovered())
            {
                ImGui::SetTooltip("Replaces the wheels with four at the corners of the box collider.");
            }
        }
        ImGui::TreePop();
    }
}

void Editor::drawJointInspector(mh::Joint& joint)
{
    using Kind = mh::Joint::Kind;
    int kind = static_cast<int>(joint.kind());
    if (ImGui::Combo("Kind", &kind, "Fixed\0Hinge\0Ball\0Cone\0Slider\0Distance\0"))
    {
        joint.setKind(static_cast<Kind>(kind));
    }
    if (ImGui::IsItemHovered())
    {
        ImGui::SetTooltip(
            "Fixed: welded. Hinge: turns around the axis (door, wheel). Ball: turns freely (chain).\n"
            "Cone: a ball that swings inside a cone (shoulder). Slider: moves along the axis (piston).\n"
            "Distance: keeps two points within a distance (a rope that holds, a spring).");
    }
    const Kind now = joint.kind();
    const bool turns = now == Kind::Hinge || now == Kind::Slider;

    char other[256] = {};
    std::snprintf(other, sizeof(other), "%s", joint.other().c_str());
    if (ImGui::InputText("Other node", other, sizeof(other)))
    {
        joint.setOther(other);
    }
    if (ImGui::IsItemHovered())
    {
        ImGui::SetTooltip(
            "The node this one is tied to: its name, or a path from the scene root such as Car/Body.\n"
            "Empty ties it to the world. Both nodes need a Collider and one of them must be Dynamic.");
    }
    ImGui::SameLine();
    if (ImGui::SmallButton("Pick"))
    {
        ImGui::OpenPopup("PickJointOther");
    }
    if (ImGui::BeginPopup("PickJointOther"))
    {
        // Every other node that has a collider, by its path from the scene root.
        if (ImGui::Selectable("(the world)"))
        {
            joint.setOther("");
        }
        struct Walk
        {
            static void each(mh::Node& node, const std::string& path, mh::Joint& joint)
            {
                for (const auto& child : node.children())
                {
                    if (!child)
                    {
                        continue;
                    }
                    const std::string childPath = path.empty() ? child->name() : path + "/" + child->name();
                    bool hasCollider = false;
                    for (const auto& object : child->objects())
                    {
                        hasCollider = hasCollider || (object && object->asCollider());
                    }
                    if (hasCollider && child.get() != joint.node() && ImGui::Selectable(childPath.c_str()))
                    {
                        joint.setOther(childPath);
                    }
                    each(*child, childPath, joint);
                }
            }
        };
        Walk::each(scene().root(), std::string(), joint);
        ImGui::EndPopup();
    }

    const mh::vector3 anchor = joint.anchor();
    float anchorXyz[3] = {anchor.x, anchor.y, anchor.z};
    if (ImGui::DragFloat3("Anchor", anchorXyz, 0.01f))
    {
        joint.setAnchor({anchorXyz[0], anchorXyz[1], anchorXyz[2]});
    }
    if (ImGui::IsItemHovered())
    {
        ImGui::SetTooltip("Where the joint is, in this node's space. Show Physics debug to see it.");
    }
    bool moveAnchor = m_jointAnchorEdit == &joint;
    if (ImGui::Checkbox("Move the anchor in the viewport", &moveAnchor))
    {
        m_jointAnchorEdit = moveAnchor ? &joint : nullptr;
    }
    if (ImGui::IsItemHovered())
    {
        ImGui::SetTooltip("While on, the viewport's arrows move this joint's anchor and not the node.");
    }
    if (now == Kind::Distance)
    {
        const mh::vector3 point = joint.otherAnchor();
        float xyz[3] = {point.x, point.y, point.z};
        if (ImGui::DragFloat3("Other anchor", xyz, 0.01f))
        {
            joint.setOtherAnchor({xyz[0], xyz[1], xyz[2]});
        }
        if (ImGui::IsItemHovered())
        {
            ImGui::SetTooltip("The point on the other node, in its space. In the world when there is no other node.");
        }
    }
    if (turns || now == Kind::Cone)
    {
        const mh::vector3 axis = joint.axis();
        float xyz[3] = {axis.x, axis.y, axis.z};
        if (ImGui::DragFloat3("Axis", xyz, 0.01f, -1.f, 1.f))
        {
            joint.setAxis({xyz[0], xyz[1], xyz[2]});
        }
        if (ImGui::IsItemHovered())
        {
            ImGui::SetTooltip(
                now == Kind::Hinge ? "What it turns around, in this node's space."
                : (now == Kind::Slider ? "The direction it slides in, in this node's space."
                                       : "The middle of the cone, in this node's space."));
        }
    }

    if (now == Kind::Cone)
    {
        float swing = joint.swing();
        if (ImGui::SliderFloat("Swing", &swing, 0.f, 180.f, "%.0f deg"))
        {
            joint.setSwing(swing);
        }
        if (ImGui::IsItemHovered())
        {
            ImGui::SetTooltip("How far it leans away from the axis.");
        }
    }
    if (turns || now == Kind::Cone || now == Kind::Distance)
    {
        bool limits = joint.limits();
        const char* limitsLabel = now == Kind::Cone ? "Limit twist"
            : (now == Kind::Distance ? "Shortest and longest" : "Limits");
        if (ImGui::Checkbox(limitsLabel, &limits))
        {
            joint.setLimits(limits);
        }
        if (now == Kind::Distance && ImGui::IsItemHovered())
        {
            ImGui::SetTooltip("Off keeps the distance the two have when play starts.");
        }
        if (joint.limits())
        {
            const bool metres = now == Kind::Slider || now == Kind::Distance;
            float low = joint.limitMin();
            float high = joint.limitMax();
            if (ImGui::DragFloat(metres ? "Min (m)" : "Min (deg)", &low, metres ? 0.01f : 0.5f))
            {
                joint.setLimitMin(now == Kind::Distance ? std::max(0.f, low) : std::min(0.f, low));
            }
            if (ImGui::DragFloat(metres ? "Max (m)" : "Max (deg)", &high, metres ? 0.01f : 0.5f))
            {
                joint.setLimitMax(std::max(0.f, high));
            }
            if (now != Kind::Distance && ImGui::IsItemHovered())
            {
                ImGui::SetTooltip("Measured from the pose the two have when play starts, which is 0.");
            }
        }
    }
    if ((turns && joint.limits()) || now == Kind::Distance)
    {
        float hertz = joint.springFrequency();
        if (ImGui::DragFloat("Spring (Hz)", &hertz, 0.05f, 0.f, 30.f))
        {
            joint.setSpringFrequency(hertz);
        }
        if (ImGui::IsItemHovered())
        {
            ImGui::SetTooltip(
                now == Kind::Distance ? "0 is a rigid bar or rope. Above 0 it is a spring: cycles per second."
                                      : "0 is a hard stop. Above 0 the limits give: cycles per second.");
        }
        if (joint.springFrequency() > 0.f)
        {
            float damping = joint.springDamping();
            if (ImGui::SliderFloat("Spring damping", &damping, 0.f, 2.f))
            {
                joint.setSpringDamping(damping);
            }
            if (ImGui::IsItemHovered())
            {
                ImGui::SetTooltip("0 keeps bouncing, 1 settles without overshooting.");
            }
        }
    }
    if (turns || now == Kind::Cone)
    {
        float friction = joint.friction();
        if (ImGui::DragFloat(now == Kind::Slider ? "Friction (N)" : "Friction (N m)", &friction, 0.1f, 0.f, 100000.f))
        {
            joint.setFriction(friction);
        }
    }
    if (turns)
    {
        ImGui::Separator();
        int motor = static_cast<int>(joint.motor());
        if (ImGui::Combo("Motor", &motor, "Off\0Speed\0Position\0"))
        {
            joint.setMotor(static_cast<mh::Joint::Motor>(motor));
        }
        if (joint.motor() != mh::Joint::Motor::Off)
        {
            const bool speed = joint.motor() == mh::Joint::Motor::Velocity;
            const char* label = now == Kind::Hinge ? (speed ? "Target (deg/s)" : "Target (deg)")
                                                   : (speed ? "Target (m/s)" : "Target (m)");
            float target = joint.motorTarget();
            if (ImGui::DragFloat(label, &target, now == Kind::Hinge ? 1.f : 0.01f))
            {
                joint.setMotorTarget(target);
            }
            float force = joint.motorForce();
            if (ImGui::DragFloat(now == Kind::Hinge ? "Max torque (N m)" : "Max force (N)", &force, 1.f, 0.f, 1.0e7f))
            {
                joint.setMotorForce(force);
            }
            if (ImGui::IsItemHovered())
            {
                ImGui::SetTooltip("0 pushes as hard as it takes.");
            }
        }
    }
    ImGui::Separator();
    bool collide = joint.collide();
    if (ImGui::Checkbox("The two collide", &collide))
    {
        joint.setCollide(collide);
    }
    float breakForce = joint.breakForce();
    if (ImGui::DragFloat("Break force (N)", &breakForce, 10.f, 0.f, 1.0e8f))
    {
        joint.setBreakForce(breakForce);
    }
    if (ImGui::IsItemHovered())
    {
        ImGui::SetTooltip(
            "0 never breaks. Above it, the joint breaks when it has to hold more than this.\n"
            "A 10 kg body hanging still pulls with about 98 N.");
    }
    if (joint.broken())
    {
        ImGui::TextColored(ImVec4(1.f, 0.6f, 0.3f, 1.f), "Broken.");
        ImGui::SameLine();
        if (ImGui::SmallButton("Repair"))
        {
            joint.repair();
        }
    }

    bool hasCollider = false;
    if (joint.node())
    {
        for (const auto& object : joint.node()->objects())
        {
            hasCollider = hasCollider || (object && object->asCollider());
        }
    }
    if (!hasCollider)
    {
        ImGui::TextColored(ImVec4(1.f, 0.6f, 0.3f, 1.f), "This node has no Collider: the joint does nothing.");
    }
    else if (joint.built())
    {
        if (now == Kind::Hinge)
        {
            ImGui::TextDisabled("Angle now: %.1f deg", joint.value());
        }
        else if (now == Kind::Slider)
        {
            ImGui::TextDisabled("Travel now: %.2f m", joint.value());
        }
    }
}

void Editor::drawRopeInspector(mh::Rope& rope)
{
    float length = rope.length();
    if (ImGui::DragFloat("Length", &length, 0.01f, 0.05f, 500.f))
    {
        rope.setLength(length);
    }
    int segments = rope.segments();
    if (ImGui::SliderInt("Segments", &segments, 2, 128))
    {
        rope.setSegments(segments);
    }
    if (ImGui::IsItemHovered())
    {
        ImGui::SetTooltip("Pieces. More bends rounder and costs more CPU.");
    }
    float radius = rope.radius();
    if (ImGui::DragFloat("Radius", &radius, 0.001f, 0.001f, 1.f, "%.3f"))
    {
        rope.setRadius(radius);
    }
    int sides = rope.sides();
    if (ImGui::SliderInt("Sides", &sides, 3, 16))
    {
        rope.setSides(sides);
    }
    int end = static_cast<int>(rope.end());
    if (ImGui::Combo("Far end", &end, "Free\0Pinned to a point\0Pinned to a node\0"))
    {
        rope.setEnd(static_cast<mh::Rope::End>(end));
    }
    if (ImGui::IsItemHovered())
    {
        ImGui::SetTooltip("The rope starts at this node. Its far end hangs free or is pinned.");
    }
    if (rope.end() == mh::Rope::End::Point)
    {
        const mh::vector3 point = rope.endPoint();
        float xyz[3] = {point.x, point.y, point.z};
        if (ImGui::DragFloat3("End point", xyz, 0.01f))
        {
            rope.setEndPoint({xyz[0], xyz[1], xyz[2]});
        }
        if (ImGui::IsItemHovered())
        {
            ImGui::SetTooltip("In this node's space.");
        }
    }
    else if (rope.end() == mh::Rope::End::Node)
    {
        char path[256] = {};
        std::snprintf(path, sizeof(path), "%s", rope.endNode().c_str());
        if (ImGui::InputText("End node", path, sizeof(path)))
        {
            rope.setEndNode(path);
        }
        if (ImGui::IsItemHovered())
        {
            ImGui::SetTooltip("A path from the scene root, names joined by '/', for example Posts/PostB.");
        }
        mh::vector3 where;
        if (rope.node() && !scene().ropeEndWorld(rope, rope.node()->worldMatrix(), where))
        {
            ImGui::TextColored(ImVec4(1.f, 0.6f, 0.3f, 1.f), "No node at that path: the end hangs free.");
        }
    }

    ImGui::Separator();
    float stiffness = rope.stiffness();
    if (ImGui::SliderFloat("Stiffness", &stiffness, 0.f, 1.f))
    {
        rope.setStiffness(stiffness);
    }
    if (ImGui::IsItemHovered())
    {
        ImGui::SetTooltip("How it resists a bend: 0 is a thread, 1 a stiff cable.");
    }
    drawSoftBodyBody(rope);
    std::uint32_t layer = rope.layer();
    drawLayerCombo("Layer", layer, true);
    if (layer != rope.layer())
    {
        rope.setLayer(layer);
    }
    drawSoftBodyAir(rope);

    ImGui::Separator();
    std::string material = rope.materialId();
    if (drawSoftBodyMaterialCombo(material))
    {
        rope.setMaterialId(material);
    }
    ImGui::TextDisabled("It moves in Play. Here it shows a straight line.");
}

void Editor::drawReactiveFogInspector(mh::ReactiveFog& fog)
{
    ImGui::TextDisabled("Box");
    const mh::vector3 extents = fog.extents();
    float size[3] = {extents.x * 2.f, extents.y * 2.f, extents.z * 2.f};
    if (ImGui::DragFloat3("Size", size, 0.05f, 0.1f, 500.f))
    {
        fog.setExtents({size[0] * 0.5f, size[1] * 0.5f, size[2] * 0.5f});
    }
    if (ImGui::IsItemHovered())
    {
        ImGui::SetTooltip("The ground is searched inside this box; the fog spreads over its floor.");
    }
    float fogHeight = fog.fogHeight();
    if (ImGui::DragFloat("Fog Height", &fogHeight, 0.01f, 0.01f, 20.f))
    {
        fog.setFogHeight(fogHeight);
    }
    int resolution = fog.resolution();
    if (ImGui::SliderInt("Resolution", &resolution, 16, 256))
    {
        fog.setResolution(resolution);
    }
    if (ImGui::IsItemHovered())
    {
        ImGui::SetTooltip("Simulation cells along the longer side. More shows finer trails and costs more CPU.");
    }
    int layers = fog.layerCount();
    if (ImGui::SliderInt("Layers", &layers, 4, 64))
    {
        fog.setLayerCount(layers);
    }
    if (ImGui::IsItemHovered())
    {
        ImGui::SetTooltip("Stacked slices that draw the fog. More looks smoother up close and costs more GPU.");
    }

    ImGui::Separator();
    ImGui::TextDisabled("Look");
    const mh::vector3 rgb = fog.color();
    float color[3] = {rgb.x, rgb.y, rgb.z};
    if (ImGui::ColorEdit3("Color", color))
    {
        fog.setColor({color[0], color[1], color[2]});
    }
    float density = fog.density();
    if (ImGui::DragFloat("Density", &density, 0.01f, 0.f, 4.f))
    {
        fog.setDensity(density);
    }
    float noiseScale = fog.noiseScale();
    if (ImGui::DragFloat("Noise Scale", &noiseScale, 0.01f, 0.f, 10.f))
    {
        fog.setNoiseScale(noiseScale);
    }
    float noiseSpeed = fog.noiseSpeed();
    if (ImGui::DragFloat("Noise Speed", &noiseSpeed, 0.01f, -10.f, 10.f))
    {
        fog.setNoiseSpeed(noiseSpeed);
    }
    float edgeFade = fog.edgeFade();
    if (ImGui::DragFloat("Edge Fade", &edgeFade, 0.01f, 0.f, 50.f))
    {
        fog.setEdgeFade(edgeFade);
    }

    ImGui::Separator();
    ImGui::TextDisabled("Motion");
    float refill = fog.refillRate();
    if (ImGui::DragFloat("Refill Rate", &refill, 0.005f, 0.f, 5.f))
    {
        fog.setRefillRate(refill);
    }
    if (ImGui::IsItemHovered())
    {
        ImGui::SetTooltip("How fast cleared fog fills back in, per second. Low values keep trails longer.");
    }
    float push = fog.pushStrength();
    if (ImGui::DragFloat("Push Strength", &push, 0.01f, 0.f, 4.f))
    {
        fog.setPushStrength(push);
    }
    float swirl = fog.swirl();
    if (ImGui::DragFloat("Swirl", &swirl, 0.01f, 0.f, 20.f))
    {
        fog.setSwirl(swirl);
    }
    float damping = fog.damping();
    if (ImGui::DragFloat("Damping", &damping, 0.01f, 0.f, 10.f))
    {
        fog.setDamping(damping);
    }
    bool autoPushers = fog.autoPushers();
    if (ImGui::Checkbox("Characters and Bodies Push", &autoPushers))
    {
        fog.setAutoPushers(autoPushers);
    }

    ImGui::Separator();
    if (ImGui::Button("Find Ground"))
    {
        fog.requestGroundBake();
    }
    if (ImGui::IsItemHovered())
    {
        ImGui::SetTooltip("Search the ground again (after moving props under the fog).");
    }
    ImGui::SameLine();
    if (ImGui::Button("Refill"))
    {
        fog.resetFog();
    }
    ImGui::TextDisabled("%d x %d cells", fog.fieldWidth(), fog.fieldHeight());
}

float Editor::previewClipDuration(const mh::Animator& animator)
{
    if (const mh::AnimationClip* loaded = animator.loadedClip())
    {
        m_clipPreviewPath = animator.clip();
        m_clipPreviewDuration = loaded->duration;
        return loaded->duration;
    }
    if (animator.clip() != m_clipPreviewPath)
    {
        m_clipPreviewPath = animator.clip();
        m_clipPreviewDuration = 0.f;
        if (!m_clipPreviewPath.empty())
        {
            mh::AnimationClip clip;
            std::string error;
            if (mh::loadAnimationClip(mh::resolveResourcePath(m_clipPreviewPath), clip, &error))
            {
                m_clipPreviewDuration = clip.duration;
            }
        }
    }
    return m_clipPreviewDuration;
}

void Editor::renderLibraryMeshPreview()
{
    if (m_libraryPreviewMeshId.empty())
    {
        return;
    }
    const LibraryAsset* asset = m_library.findOfType(m_libraryPreviewMeshId, "mesh");
    if (!asset)
    {
        m_libraryPreviewMeshId.clear();
        clearLibraryMeshPreviewCache();
        return;
    }
    ensureLibraryPreviewMeshes(*asset, scene().sourcePath().parent_path());
    if (g_libraryPreviewAssets.empty())
    {
        return;
    }

    bool any = false;
    mh::vector3 lo{};
    mh::vector3 hi{};
    for (const std::unique_ptr<mh::Asset>& loaded : g_libraryPreviewAssets)
    {
        const mh::Mesh* mesh = loaded ? loaded->mesh() : nullptr;
        if (!mesh || !mesh->vertices())
        {
            continue;
        }
        const mh::Vertex* vertices = mesh->vertices();
        for (std::uint32_t i = 0; i < mesh->vertexCount(); ++i)
        {
            const mh::vector3& point = vertices[i].position;
            if (!any)
            {
                lo = point;
                hi = point;
                any = true;
                continue;
            }
            lo.x = std::min(lo.x, point.x);
            lo.y = std::min(lo.y, point.y);
            lo.z = std::min(lo.z, point.z);
            hi.x = std::max(hi.x, point.x);
            hi.y = std::max(hi.y, point.y);
            hi.z = std::max(hi.z, point.z);
        }
    }
    if (!any)
    {
        return;
    }
    const mh::vector3 center = (lo + hi) * 0.5f;
    float radius = (hi - lo).length() * 0.5f;
    if (radius < 0.05f)
    {
        radius = 0.05f;
    }
    constexpr float kDegToRad = 3.14159265f / 180.f;
    const float yaw = m_libraryPreviewYaw * kDegToRad;
    const float pitch = m_libraryPreviewPitch * kDegToRad;
    const float distance = radius * 2.6f;
    const mh::vector3 eye =
        center + mh::vector3{
                     std::cos(pitch) * std::sin(yaw) * distance,
                     std::sin(pitch) * distance,
                     std::cos(pitch) * std::cos(yaw) * distance};
    const mh::Matrix4 view = mh::Matrix4::lookAt(eye, center, {0.f, 1.f, 0.f});
    const mh::Matrix4 projection =
        mh::Matrix4::perspective(28.f, 1.f, radius * 0.02f, distance + radius * 6.f);
    bool first = true;
    for (const std::unique_ptr<mh::Asset>& loaded : g_libraryPreviewAssets)
    {
        const mh::Mesh* mesh = loaded ? loaded->mesh() : nullptr;
        if (!mesh || mesh->indexCount() == 0)
        {
            continue;
        }
        if (first)
        {
            renderer().renderMeshPreview(*mesh, view, projection, nullptr, 0);
            first = false;
        }
        else
        {
            renderer().continueMeshPreview(*mesh, view, projection, nullptr, 0);
        }
    }
}

void Editor::renderAnimatorPreview()
{
    if (!m_animPreview || !m_selected)
    {
        return;
    }
    mh::Animator* animator = animatorOnNode(m_selected);
    if (!animator)
    {
        animator = findDirectChildAnimator(m_selected);
    }
    if (!animator)
    {
        return;
    }
    std::vector<const mh::Mesh*> meshes;
    collectPreviewMeshes(*animator, meshes);
    if (meshes.empty())
    {
        return;
    }

    mh::vector3 lo = meshes[0]->vertices()[0].position;
    mh::vector3 hi = lo;
    for (const mh::Mesh* mesh : meshes)
    {
        const mh::Vertex* vertices = mesh->vertices();
        for (std::uint32_t i = 0; i < mesh->vertexCount(); ++i)
        {
            const mh::vector3& point = vertices[i].position;
            lo.x = std::min(lo.x, point.x);
            lo.y = std::min(lo.y, point.y);
            lo.z = std::min(lo.z, point.z);
            hi.x = std::max(hi.x, point.x);
            hi.y = std::max(hi.y, point.y);
            hi.z = std::max(hi.z, point.z);
        }
    }
    const mh::vector3 center = (lo + hi) * 0.5f;
    float radius = (hi - lo).length() * 0.5f;
    if (radius < 0.05f)
    {
        radius = 0.05f;
    }
    constexpr float kDegToRad = 3.14159265f / 180.f;
    const float yaw = m_animPreviewYaw * kDegToRad;
    const float pitch = m_animPreviewPitch * kDegToRad;
    const float distance = radius * 2.6f;
    const mh::vector3 eye =
        center + mh::vector3{
                     std::cos(pitch) * std::sin(yaw) * distance,
                     std::sin(pitch) * distance,
                     std::cos(pitch) * std::cos(yaw) * distance};
    const mh::Matrix4 view = mh::Matrix4::lookAt(eye, center, {0.f, 1.f, 0.f});
    const mh::Matrix4 projection =
        mh::Matrix4::perspective(28.f, 1.f, radius * 0.02f, distance + radius * 6.f);
    bool first = true;
    for (const mh::Mesh* mesh : meshes)
    {
        std::vector<mh::Matrix4> palette;
        const mh::Matrix4* skin = nullptr;
        std::uint32_t skinCount = 0;
        if (mesh->hasSkin() && animator->buildSkinPalette(*mesh, palette) && !palette.empty())
        {
            skin = palette.data();
            skinCount = static_cast<std::uint32_t>(palette.size());
        }
        if (first)
        {
            renderer().renderMeshPreview(*mesh, view, projection, skin, skinCount);
            first = false;
        }
        else
        {
            renderer().continueMeshPreview(*mesh, view, projection, skin, skinCount);
        }
    }
}

void Editor::drawAnimatorInspector(mh::Animator& animator)
{
    std::vector<const mh::Mesh*> previewMeshes;
    collectPreviewMeshes(animator, previewMeshes);
    m_animPreview = !previewMeshes.empty();
    const std::uint64_t previewTex = renderer().ensureMeshPreviewTexture();
    float side = ImGui::GetContentRegionAvail().x;
    if (side > 220.f)
    {
        side = 220.f;
    }
    if (side < 80.f)
    {
        side = 80.f;
    }
    if (previewTex != 0)
    {
        ImGui::InvisibleButton("##anim_preview", ImVec2(side, side));
        const ImVec2 previewMin = ImGui::GetItemRectMin();
        const ImVec2 previewMax = ImGui::GetItemRectMax();
        ImGui::GetWindowDrawList()->AddImage(
            static_cast<ImTextureID>(previewTex),
            previewMin,
            previewMax,
            ImVec2(0.f, 1.f),
            ImVec2(1.f, 0.f));
        if (ImGui::IsItemActive())
        {
            m_animPreviewYaw += ImGui::GetIO().MouseDelta.x * 0.45f;
            m_animPreviewPitch =
                std::clamp(m_animPreviewPitch - ImGui::GetIO().MouseDelta.y * 0.45f, -80.f, 80.f);
        }
        if (ImGui::IsItemHovered())
        {
            ImGui::SetTooltip("Drag to turn the preview.");
        }
    }

    const float duration = previewClipDuration(animator);
    const bool previewing = m_clipPreview && m_clipPreviewAnimator == &animator;
    if (previewing && duration > 0.f && animator.speed() > 0.f)
    {
        notePreviewPose(animator);
        float previewTime = animator.time() + ImGui::GetIO().DeltaTime * animator.speed();
        if (animator.loop())
        {
            previewTime = std::fmod(previewTime, duration);
        }
        else if (previewTime >= duration)
        {
            previewTime = duration;
            m_clipPreview = false;
        }
        animator.setTime(previewTime);
    }

    char clipBuf[256];
    std::snprintf(clipBuf, sizeof(clipBuf), "%s", animator.clip().c_str());
    if (ImGui::InputText("Clip", clipBuf, sizeof(clipBuf)))
    {
        animator.setClip(clipBuf);
        notePreviewPose(animator);
        animator.setTime(0.f);
        m_clipPreview = false;
    }
    if (ImGui::IsItemHovered())
    {
        ImGui::SetTooltip(
            "Project-relative .mhclip. A track path is a skin bone, like Root/Root_Cat. "
            "An empty path leaves the bind pose.");
    }

    const auto contentDir = scene().sourcePath().parent_path();
    std::vector<std::string> clips;
    std::error_code clipEc;
    if (std::filesystem::exists(contentDir, clipEc))
    {
        for (const auto& entry : std::filesystem::recursive_directory_iterator(contentDir, clipEc))
        {
            if (!entry.is_regular_file(clipEc))
            {
                continue;
            }
            std::string ext = genericUtf8Path(entry.path().extension());
            for (char& c : ext)
            {
                c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
            }
            if (ext != ".mhclip")
            {
                continue;
            }
            const std::string rel = projectRelativeUtf8(contentDir, entry.path());
            if (rel.empty() || rel.rfind("Source/", 0) == 0 || rel.rfind("Build/", 0) == 0 ||
                rel.rfind("Behaviours/", 0) == 0)
            {
                continue;
            }
            clips.push_back(rel);
        }
    }
    std::sort(clips.begin(), clips.end());
    if (clips.empty())
    {
        ImGui::TextDisabled("No .mhclip files in the project.");
    }
    else if (ImGui::BeginListBox(
                 "##clips", ImVec2(-FLT_MIN, ImGui::GetTextLineHeightWithSpacing() * 6.f)))
    {
        for (const std::string& rel : clips)
        {
            const bool selected = rel == animator.clip();
            if (ImGui::Selectable(rel.c_str(), selected))
            {
                if (!selected)
                {
                    animator.setClip(rel);
                    notePreviewPose(animator);
                    animator.setTime(0.f);
                    m_clipPreview = false;
                }
            }
            if (selected)
            {
                ImGui::SetItemDefaultFocus();
            }
        }
        ImGui::EndListBox();
    }

    if (duration > 0.f)
    {
        ImGui::TextDisabled("Duration %.3f s", duration);
    }
    else if (!animator.clip().empty())
    {
        ImGui::TextDisabled("Clip has no duration.");
    }

    ImGui::BeginDisabled(!(duration > 0.f));
    if (ImGui::Button(previewing ? "Pause" : "Play"))
    {
        const bool atEnd = animator.time() >= duration - 1.0e-4f;
        if (!previewing && !animator.loop() && atEnd)
        {
            notePreviewPose(animator);
            animator.setTime(0.f);
        }
        m_clipPreview = !previewing;
        m_clipPreviewAnimator = &animator;
    }
    ImGui::EndDisabled();
    ImGui::SameLine();
    if (ImGui::Button("Stop"))
    {
        m_clipPreview = false;
        notePreviewPose(animator);
        animator.setTime(0.f);
    }

    float playhead = animator.time();
    if (duration > 0.f)
    {
        if (ImGui::SliderFloat("Time", &playhead, 0.f, duration, "%.3f s"))
        {
            m_clipPreview = false;
            notePreviewPose(animator);
            animator.setTime(playhead);
        }
    }
    else
    {
        ImGui::BeginDisabled();
        float held = 0.f;
        ImGui::SliderFloat("Time", &held, 0.f, 1.f, "%.3f s");
        ImGui::EndDisabled();
    }

    float speed = animator.speed();
    if (ImGui::SliderFloat("Speed", &speed, 0.f, 2.f, "%.2fx"))
    {
        animator.setSpeed(speed);
    }
    if (ImGui::IsItemHovered())
    {
        ImGui::SetTooltip("Rate for this preview and for the game. 0.50 is half speed. 1 is the authored clip.");
    }

    bool loop = animator.loop();
    if (ImGui::Checkbox("Loop", &loop))
    {
        animator.setLoop(loop);
    }
    bool always = animator.alwaysAnimate();
    if (ImGui::Checkbox("Always animate", &always))
    {
        animator.setAlwaysAnimate(always);
    }
    if (ImGui::IsItemHovered())
    {
        ImGui::SetTooltip(
            "With the project's Animation LOD on (Project graphics), a character far from the camera\n"
            "is posed less often or not at all. Tick this for one that must never stop: the player,\n"
            "a character in a cutscene, one whose bones carry something.");
    }
    bool playing = animator.playing();
    if (ImGui::Checkbox("Play in game", &playing))
    {
        animator.setPlaying(playing);
    }
    if (ImGui::IsItemHovered())
    {
        ImGui::SetTooltip(
            "Saved for Game.exe. The viewport stays on the Time slider until you press Play here. "
            "A skinned mesh on this node, a child, a parent, or beside this animator follows the clip.");
    }
}

void Editor::drawCameraScreenInspector(mh::CameraScreen& screen)
{
    // The cameras of the scene, by the name of their nodes.
    const char* preview = screen.camera().empty() ? "(none)" : screen.camera().c_str();
    bool found = screen.camera().empty();
    if (ImGui::BeginCombo("Camera", preview))
    {
        if (ImGui::Selectable("(none)", screen.camera().empty()))
        {
            screen.setCamera("");
        }
        for (const mh::Camera* camera : scene().cameras())
        {
            const mh::Node* holder = camera ? camera->node() : nullptr;
            if (!holder)
            {
                continue;
            }
            const bool selected = holder->name() == screen.camera();
            if (ImGui::Selectable(holder->name().c_str(), selected))
            {
                screen.setCamera(holder->name());
            }
        }
        ImGui::EndCombo();
    }
    if (ImGui::IsItemHovered())
    {
        ImGui::SetTooltip("The node that carries the camera. It need not be the one the game is seen through:\nturn that camera off, or give it a priority after the main one's, and it only draws here.");
    }
    for (const mh::Camera* camera : scene().cameras())
    {
        found = found || (camera && camera->node() && camera->node()->name() == screen.camera());
    }
    if (!found)
    {
        ImGui::TextColored(ImVec4(1.f, 0.45f, 0.4f, 1.f), "No active node called '%s' has a camera", screen.camera().c_str());
    }
    int size[2] = {screen.width(), screen.height()};
    if (ImGui::DragInt2("Size", size, 1.f, 16, 4096, "%d px"))
    {
        screen.setSize(size[0], size[1]);
    }
    if (ImGui::IsItemHovered())
    {
        ImGui::SetTooltip("The picture's size. The camera takes that shape while it draws for the screen.");
    }
    int every = screen.every();
    if (ImGui::DragInt("Every", &every, 0.1f, 1, 600, every == 1 ? "every frame" : "every %d frames"))
    {
        screen.setEvery(every);
    }
    if (ImGui::IsItemHovered())
    {
        ImGui::SetTooltip("A picture is a whole frame of the scene drawn once more.\nA screen that need not be smooth draws fewer.");
    }
    bool whenVisible = screen.whenVisible();
    if (ImGui::Checkbox("Only when visible", &whenVisible))
    {
        screen.setWhenVisible(whenVisible);
    }
    if (ImGui::IsItemHovered())
    {
        ImGui::SetTooltip("No picture is drawn while the mesh is out of the game's view.");
    }
    int slot = screen.materialSlot();
    if (ImGui::DragInt("Material", &slot, 0.1f, -1, 64, slot < 0 ? "every one" : "slot %d"))
    {
        screen.setMaterialSlot(slot);
    }
    if (ImGui::IsItemHovered())
    {
        ImGui::SetTooltip("Which material of the mesh shows the picture. A material shared with other meshes\nshows it on all of them: give the screen one of its own.");
    }
    ImGui::TextDisabled("It draws in the game. Here the mesh shows its own material.");
}

void Editor::drawVideoPlayerInspector(mh::VideoPlayer& player)
{
    char clipBuf[512];
    std::snprintf(clipBuf, sizeof(clipBuf), "%s", player.clip().c_str());
    if (ImGui::InputText("Clip", clipBuf, sizeof(clipBuf), ImGuiInputTextFlags_EnterReturnsTrue))
    {
        player.setClip(clipBuf);
    }
    const char* clipPreview = player.clip().empty() ? "(none)" : player.clip().c_str();
    if (ImGui::BeginCombo("Clip (video)", clipPreview))
    {
        // Every .mpg of the project, a few hundred at most.
        const std::filesystem::path projectDir = scene().sourcePath().parent_path();
        std::error_code ec;
        int listed = 0;
        for (auto it = std::filesystem::recursive_directory_iterator(
                 projectDir, std::filesystem::directory_options::skip_permission_denied, ec);
             !ec && it != std::filesystem::recursive_directory_iterator() && listed < 300;
             it.increment(ec))
        {
            const std::string top = pathToUtf8(it->path().lexically_relative(projectDir).begin()->filename());
            if (it->is_directory(ec) && (top == "Source" || top == "Build" || top == "Behaviours"))
            {
                it.disable_recursion_pending();
                continue;
            }
            if (!it->is_regular_file(ec) || !mh::isVideoFile(pathToUtf8(it->path())))
            {
                continue;
            }
            ++listed;
            const std::string rel = pathToUtf8(it->path().lexically_relative(projectDir).generic_u8string());
            const bool selected = rel == player.clip();
            if (ImGui::Selectable(rel.c_str(), selected))
            {
                player.setClip(rel);
            }
        }
        if (listed == 0)
        {
            ImGui::TextDisabled("No .mpg in the project: File > Import Video...");
        }
        ImGui::EndCombo();
    }
    const mh::VideoStream& stream = player.stream();
    if (player.clip().empty())
    {
        ImGui::TextDisabled("Pick a .mpg (MPEG-1). Other videos: File > Import Video...");
    }
    else if (stream.isOpen())
    {
        ImGui::TextDisabled(
            "%d x %d, %.2f fps, %.1f s, %s",
            stream.width(),
            stream.height(),
            stream.frameRate(),
            stream.duration(),
            stream.hasAudio() ? "with sound" : "no sound");
    }
    else
    {
        ImGui::TextColored(ImVec4(1.f, 0.45f, 0.4f, 1.f), "Cannot be read: it has to be MPEG-1 in a .mpg");
    }

    bool loop = player.loop();
    if (ImGui::Checkbox("Loop", &loop))
    {
        player.setLoop(loop);
    }
    bool playOnLoad = player.playOnLoad();
    if (ImGui::Checkbox("Play On Load", &playOnLoad))
    {
        player.setPlayOnLoad(playOnLoad);
    }
    bool muted = player.muted();
    if (ImGui::Checkbox("Muted", &muted))
    {
        player.setMuted(muted);
    }
    float volume = player.volume();
    if (ImGui::SliderFloat("Volume", &volume, 0.f, 1.f, "%.2f"))
    {
        player.setVolume(volume);
    }
    int bus = player.bus() == mh::audio::Bus::Music ? 1 : 0;
    const char* buses[] = {"Sfx", "Music"};
    if (ImGui::Combo("Bus", &bus, buses, 2))
    {
        player.setBus(bus == 1 ? mh::audio::Bus::Music : mh::audio::Bus::Sfx);
    }

    // The materials of the mesh on the same node, by their library names.
    const mh::GameObject* gameObject = nullptr;
    if (player.node())
    {
        for (const auto& object : player.node()->objects())
        {
            gameObject = gameObject ? gameObject : (object ? object->asGameObject() : nullptr);
        }
    }
    if (!gameObject || gameObject->materials().empty())
    {
        ImGui::TextColored(
            ImVec4(1.f, 0.8f, 0.4f, 1.f), "This node has no mesh: put the player on the screen's node.");
        return;
    }
    const auto materialName = [&](const mh::Material* material) {
        for (const LibraryAsset& asset : m_library.assets())
        {
            if (asset.type == "material" && scene().material(asset.id) == material)
            {
                return asset.name.empty() ? asset.id : asset.name;
            }
        }
        return std::string("(unnamed)");
    };
    const std::vector<mh::Material*>& materials = gameObject->materials();
    const int slot = player.materialSlot();
    const std::string slotPreview = slot < 0 ? std::string("Every material")
                                    : slot < static_cast<int>(materials.size())
                                        ? std::to_string(slot) + ": " + materialName(materials[static_cast<std::size_t>(slot)])
                                        : std::to_string(slot) + ": (none)";
    if (ImGui::BeginCombo("Material", slotPreview.c_str()))
    {
        if (ImGui::Selectable("Every material", slot < 0))
        {
            player.setMaterialSlot(-1);
        }
        for (std::size_t i = 0; i < materials.size(); ++i)
        {
            const std::string label = std::to_string(i) + ": " + materialName(materials[i]);
            if (ImGui::Selectable(label.c_str(), slot == static_cast<int>(i)))
            {
                player.setMaterialSlot(static_cast<int>(i));
            }
        }
        ImGui::EndCombo();
    }
    ImGui::TextDisabled("The video replaces the albedo; a material shared with other meshes shows it there too.");
    if (stream.isOpen() && stream.duration() > 0.0)
    {
        // The picture the viewport shows; the game starts from the beginning.
        float at = static_cast<float>(stream.time());
        if (ImGui::SliderFloat("Preview at", &at, 0.f, static_cast<float>(stream.duration()), "%.1f s"))
        {
            player.seek(at);
        }
    }
}

void Editor::drawSoundInspector(mh::Sound& sound)
{
    bool playing = sound.playing();
    if (ImGui::Checkbox("Playing", &playing))
    {
        sound.setPlaying(playing);
    }
    if (ImGui::IsItemHovered())
    {
        ImGui::SetTooltip(
            "Saved with the scene: with it or Play On Load the sound starts when the game loads the scene.\n"
            "In the editor a sound is silent until it is played: Play below, or this box turned on.");
    }
    bool playOnLoad = sound.playOnLoad();
    if (ImGui::Checkbox("Play On Load", &playOnLoad))
    {
        sound.setPlayOnLoad(playOnLoad);
    }
    bool loop = sound.loop();
    if (ImGui::Checkbox("Loop", &loop))
    {
        sound.setLoop(loop);
    }
    bool mute = sound.mute();
    if (ImGui::Checkbox("Mute", &mute))
    {
        sound.setMute(mute);
    }
    bool spatial = sound.spatial();
    if (ImGui::Checkbox("Spatial (3D)", &spatial))
    {
        sound.setSpatial(spatial);
    }

    char clipBuf[256];
    std::snprintf(clipBuf, sizeof(clipBuf), "%s", sound.clip().c_str());
    if (ImGui::InputText("Clip", clipBuf, sizeof(clipBuf)))
    {
        sound.setClip(clipBuf);
    }
    const char* clipPreview = sound.clip().empty() ? "(none)" : sound.clip().c_str();
    if (ImGui::BeginCombo("Clip (audio)", clipPreview))
    {
        const auto audioDir = scene().sourcePath().parent_path() / "audio";
        std::error_code ec;
        if (std::filesystem::exists(audioDir, ec))
        {
            for (const auto& entry : std::filesystem::directory_iterator(audioDir, ec))
            {
                if (!entry.is_regular_file(ec) || !isWavFile(entry.path()))
                {
                    continue;
                }
                const std::string rel = std::string("audio/") + entry.path().filename().generic_string();
                const bool selected = (rel == sound.clip());
                if (ImGui::Selectable(rel.c_str(), selected))
                {
                    sound.setClip(rel);
                }
                if (selected)
                {
                    ImGui::SetItemDefaultFocus();
                }
            }
        }
        ImGui::EndCombo();
    }

    if (ImGui::Button("Add Clip"))
    {
        std::vector<std::string> clips = sound.clips();
        clips.push_back(sound.clip().empty() ? std::string("audio/beep.wav") : sound.clip());
        sound.setClips(std::move(clips));
    }
    if (sound.usesVariations())
    {
        ImGui::TextDisabled("Each play picks one clip. Loop picks another when it ends.");
    }
    else if (!sound.clips().empty())
    {
        ImGui::TextDisabled("Add another clip to pick at random.");
    }
    const auto audioDir = scene().sourcePath().parent_path() / "audio";
    for (int clipIndex = 0; clipIndex < static_cast<int>(sound.clips().size()); ++clipIndex)
    {
        ImGui::PushID(clipIndex);
        const std::string current = sound.clips()[static_cast<std::size_t>(clipIndex)];
        const char* rowPreview = current.empty() ? "(none)" : current.c_str();
        const float removeWidth = 70.f;
        ImGui::SetNextItemWidth(std::max(
            40.f, ImGui::GetContentRegionAvail().x - removeWidth - ImGui::GetStyle().ItemSpacing.x));
        bool changed = false;
        std::vector<std::string> next = sound.clips();
        if (ImGui::BeginCombo("##variation", rowPreview))
        {
            std::error_code ec;
            if (std::filesystem::exists(audioDir, ec))
            {
                for (const auto& entry : std::filesystem::directory_iterator(audioDir, ec))
                {
                    if (!entry.is_regular_file(ec) || !isWavFile(entry.path()))
                    {
                        continue;
                    }
                    const std::string rel = std::string("audio/") + entry.path().filename().generic_string();
                    const bool selected = (rel == current);
                    if (ImGui::Selectable(rel.c_str(), selected))
                    {
                        next[static_cast<std::size_t>(clipIndex)] = rel;
                        changed = true;
                    }
                    if (selected)
                    {
                        ImGui::SetItemDefaultFocus();
                    }
                }
            }
            ImGui::EndCombo();
        }
        ImGui::SameLine();
        if (ImGui::Button("Remove"))
        {
            next.erase(next.begin() + clipIndex);
            changed = true;
        }
        ImGui::PopID();
        if (changed)
        {
            sound.setClips(std::move(next));
            break;
        }
    }

    int bus = 0;
    if (sound.bus() == mh::audio::Bus::Music)
    {
        bus = 1;
    }
    else if (sound.bus() == mh::audio::Bus::Master)
    {
        bus = 2;
    }
    const char* buses[] = {"Sfx", "Music", "Master"};
    if (ImGui::Combo("Bus", &bus, buses, 3))
    {
        if (bus == 1)
        {
            sound.setBus(mh::audio::Bus::Music);
        }
        else if (bus == 2)
        {
            sound.setBus(mh::audio::Bus::Master);
        }
        else
        {
            sound.setBus(mh::audio::Bus::Sfx);
        }
    }

    float volume = sound.volume();
    if (ImGui::DragFloat("Volume", &volume, 0.01f, 0.f, 4.f))
    {
        sound.setVolume(volume);
    }
    float pitch = sound.pitch();
    if (ImGui::DragFloat("Pitch", &pitch, 0.01f, 0.01f, 4.f))
    {
        sound.setPitch(pitch);
    }

    if (sound.spatial())
    {
        float refDistance = sound.refDistance();
        if (ImGui::DragFloat("Ref Distance", &refDistance, 0.05f, 0.01f, 1000.f))
        {
            sound.setRefDistance(refDistance);
        }
        if (ImGui::IsItemHovered())
        {
            ImGui::SetTooltip(
                "Full volume inside this radius. The viewport draws it on the selected Sound.");
        }
        float maxDistance = sound.maxDistance();
        if (ImGui::DragFloat("Max Distance", &maxDistance, 0.5f, 0.01f, 10000.f))
        {
            sound.setMaxDistance(maxDistance);
        }
        if (ImGui::IsItemHovered())
        {
            ImGui::SetTooltip(
                "Attenuation stops changing past this radius. The viewport draws the outer ring.");
        }
    }

    if (ImGui::Button("Play"))
    {
        sound.play();
    }
    ImGui::SameLine();
    if (ImGui::Button("Stop"))
    {
        sound.stop();
    }
    ImGui::SameLine();
    if (ImGui::Button("Pause"))
    {
        sound.pause();
    }
}

void Editor::drawSpriteInspector(mh::Sprite& sprite)
{
    bool billboard = sprite.billboard();
    if (ImGui::Checkbox("Billboard", &billboard))
    {
        sprite.setBillboard(billboard);
    }
    bool playing = sprite.playing();
    if (ImGui::Checkbox("Playing", &playing))
    {
        sprite.setPlaying(playing);
    }

    const std::string currentTex = sprite.textureFile();
    const char* texPreview = currentTex.empty() ? "(default)" : currentTex.c_str();
    if (ImGui::BeginCombo("Texture", texPreview))
    {
        if (ImGui::Selectable("(default)", currentTex.empty()))
        {
            sprite.setTextureFile("");
        }
        const auto contentDir = scene().sourcePath().parent_path();
        std::error_code ec;
        if (std::filesystem::exists(contentDir, ec))
        {
            for (const auto& entry : std::filesystem::recursive_directory_iterator(contentDir, ec))
            {
                const std::string name = projectImageRelative(contentDir, entry.path());
                if (name.empty())
                {
                    continue;
                }
                const bool selected = (name == currentTex);
                if (ImGui::Selectable(name.c_str(), selected))
                {
                    sprite.setTextureFile(name);
                }
                if (selected)
                {
                    ImGui::SetItemDefaultFocus();
                }
            }
        }
        ImGui::EndCombo();
    }
    ImGui::SameLine();
    if (ImGui::Button("Import...##spriteTex"))
    {
        std::filesystem::path relative;
        std::string sourceRel;
        if (importTextureToContent(relative, sourceRel, mh::ColorSpace::sRGB, false))
        {
            const std::string name = genericUtf8Path(relative);
            sprite.setTextureFile(name);
            registerCookedTexture(relative, sourceRel, mh::ColorSpace::sRGB, false);
            setStatus("Imported " + name, 3.0);
        }
    }

    int shading = 0;
    if (sprite.shading() == mh::ParticleShading::Additive)
    {
        shading = 1;
    }
    else if (sprite.shading() == mh::ParticleShading::Opaque)
    {
        shading = 2;
    }
    else if (sprite.shading() == mh::ParticleShading::Multiply)
    {
        shading = 3;
    }
    const char* shadings[] = {"Alpha", "Additive", "Opaque", "Multiply"};
    if (ImGui::Combo("Shading", &shading, shadings, 4))
    {
        if (shading == 1)
        {
            sprite.setShading(mh::ParticleShading::Additive);
        }
        else if (shading == 2)
        {
            sprite.setShading(mh::ParticleShading::Opaque);
        }
        else if (shading == 3)
        {
            sprite.setShading(mh::ParticleShading::Multiply);
        }
        else
        {
            sprite.setShading(mh::ParticleShading::Alpha);
        }
    }
    if (sprite.shading() == mh::ParticleShading::Multiply)
    {
        ImGui::TextDisabled("Darkens the picture behind the sprite. White leaves it unchanged.");
    }

    float size = sprite.size();
    if (ImGui::DragFloat("Size", &size, 0.01f, 0.01f, 20.f))
    {
        sprite.setSize(size);
    }
    float pixelsPerUnit = sprite.pixelsPerUnit();
    if (ImGui::DragFloat("Pixels per unit", &pixelsPerUnit, 0.1f, 0.f, 256.f))
    {
        sprite.setPixelsPerUnit(pixelsPerUnit);
    }
    bool crisp = sprite.crisp();
    if (ImGui::Checkbox("Crisp", &crisp))
    {
        sprite.setCrisp(crisp);
    }
    ImGui::TextDisabled(
        "Pixels per unit sizes the sprite from the texture. 0 keeps Size. "
        "Crisp samples the nearest pixel. The UI atlas stays as it is.");
    mh::vector3 color = sprite.color();
    float rgb[3] = {color.x, color.y, color.z};
    if (ImGui::ColorEdit3("Color", rgb))
    {
        sprite.setColor({rgb[0], rgb[1], rgb[2]});
    }
    bool flipX = sprite.flipX();
    if (ImGui::Checkbox("Flip X", &flipX))
    {
        sprite.setFlipX(flipX);
    }
    ImGui::SameLine();
    bool flipY = sprite.flipY();
    if (ImGui::Checkbox("Flip Y", &flipY))
    {
        sprite.setFlipY(flipY);
    }
    float pivot[2] = {sprite.pivotX(), sprite.pivotY()};
    if (ImGui::DragFloat2("Pivot", pivot, 0.01f, -8.f, 9.f, "%.2f"))
    {
        sprite.setPivot(pivot[0], pivot[1]);
    }
    if (ImGui::IsItemHovered())
    {
        ImGui::SetTooltip("The point of the picture that is at the node: 0.5, 0.5 its middle, 0.5, 0 the middle of its bottom edge.");
    }

    int order = sprite.sortingOrder();
    if (ImGui::DragInt("Order", &order, 1.f, -100000, 100000))
    {
        sprite.setSortingOrder(order);
    }
    bool ySort = sprite.ySort();
    if (ImGui::Checkbox("Y sort", &ySort))
    {
        sprite.setYSort(ySort);
    }
    ImGui::TextDisabled(
        "Order 0 keeps camera distance. A higher order draws in front of other ordered sprites. "
        "Y sort draws a higher Y behind, inside the same order.");
    if (sprite.shading() == mh::ParticleShading::Opaque)
    {
        ImGui::TextDisabled("Opaque shading uses the depth buffer.");
    }

    drawInsetSeparator();
    ImGui::TextUnformatted("Effects");
    mh::vector3 fxColor = sprite.fxColor();
    float fxRgb[3] = {fxColor.x, fxColor.y, fxColor.z};
    if (ImGui::ColorEdit3("Effect color", fxRgb))
    {
        sprite.setFxColor({fxRgb[0], fxRgb[1], fxRgb[2]});
    }
    const char* fxNames[mh::Sprite::kFxCount];
    for (int nameIndex = 0; nameIndex < mh::Sprite::kFxCount; ++nameIndex)
    {
        fxNames[nameIndex] = mh::Sprite::fxName(static_cast<mh::SpriteFx>(nameIndex));
    }
    for (int slot = 0; slot < mh::Sprite::kMaxSpriteFx; ++slot)
    {
        const mh::SpriteFxOp* op = sprite.fxAt(slot);
        if (!op)
        {
            continue;
        }
        ImGui::PushID(slot);
        int fxId = static_cast<int>(op->id);
        const std::string effectLabel = "Effect " + std::to_string(slot + 1);
        if (ImGui::Combo(effectLabel.c_str(), &fxId, fxNames, mh::Sprite::kFxCount))
        {
            sprite.setFx(slot, static_cast<mh::SpriteFx>(fxId), op->amount, op->speed);
            op = sprite.fxAt(slot);
        }
        float amount = op ? op->amount : 1.f;
        if (ImGui::DragFloat("Amount", &amount, 0.01f, 0.f, 1.f) && op)
        {
            sprite.setFx(slot, op->id, amount, op->speed);
            op = sprite.fxAt(slot);
        }
        float speed = op ? op->speed : 1.f;
        if (ImGui::DragFloat("Speed", &speed, 0.01f, 0.f, 8.f) && op)
        {
            sprite.setFx(slot, op->id, op->amount, speed);
        }
        ImGui::PopID();
    }
    ImGui::TextDisabled(
        "Up to three effects, one pass, on this sprite texture. They share Effect color. "
        "A lit sprite, a mask, a color ramp, an overlay texture, fog, and a second outline mesh stay out. "
        "Outline and shadow draw on the transparent texels inside the quad.");

    drawInsetSeparator();
    ImGui::TextUnformatted("Sheet");
    int columns = sprite.columns();
    if (ImGui::DragInt("Columns", &columns, 1, 1, 64))
    {
        sprite.setColumns(columns);
    }
    int rows = sprite.rows();
    if (ImGui::DragInt("Rows", &rows, 1, 1, 64))
    {
        sprite.setRows(rows);
    }
    int startFrame = sprite.startFrame();
    if (ImGui::DragInt("Start frame", &startFrame, 1, 0, 4096))
    {
        sprite.setStartFrame(startFrame);
    }
    int frameCount = sprite.frameCount();
    if (ImGui::DragInt("Frame count", &frameCount, 1, 1, 4096))
    {
        sprite.setFrameCount(frameCount);
    }
    float fps = sprite.fps();
    if (ImGui::DragFloat("FPS", &fps, 0.25f, 0.f, 120.f))
    {
        sprite.setFps(fps);
    }
    bool loop = sprite.loop();
    if (ImGui::Checkbox("Loop", &loop))
    {
        sprite.setLoop(loop);
    }
    int frame = sprite.frame();
    if (ImGui::DragInt("Frame", &frame, 1, 0, 4096))
    {
        sprite.setFrame(frame);
    }

    drawInsetSeparator();
    ImGui::TextUnformatted("Clips");
    ImGui::TextDisabled(
        "A named range on this sheet, such as idle or run. Play copies that range into Start frame and Frame count. "
        "A clip plays at the sprite's FPS and Loop unless it has its own. Its events are messages it sends the node "
        "when it comes to a frame. The Animator still moves bones.");
    std::string removeClip;
    for (int i = 0; i < sprite.clipCount(); ++i)
    {
        const mh::SpriteClip* clip = sprite.clipAt(i);
        if (!clip)
        {
            continue;
        }
        ImGui::PushID(clip->name.c_str());
        ImGui::AlignTextToFramePadding();
        ImGui::TextUnformatted(clip->name.c_str());
        if (sprite.clip() == clip->name)
        {
            ImGui::SameLine();
            ImGui::TextDisabled("(playing)");
        }
        int start = clip->startFrame;
        ImGui::SetNextItemWidth(90.f);
        if (ImGui::DragInt("Start", &start, 1.f, 0, 4096))
        {
            sprite.setClip(clip->name, start, clip->frameCount);
        }
        int count = clip->frameCount;
        ImGui::SetNextItemWidth(90.f);
        if (ImGui::DragInt("Count", &count, 1.f, 1, 4096))
        {
            sprite.setClip(clip->name, clip->startFrame, count);
        }
        // Its own FPS and Loop, and the messages it sends. The clip is copied, changed and
        // set whole: setClip holds it to what a clip may be.
        clip = sprite.clipAt(i);
        mh::SpriteClip changed = *clip;
        bool clipChanged = false;
        ImGui::SetNextItemWidth(90.f);
        if (ImGui::DragFloat("FPS (0: sprite's)", &changed.fps, 0.25f, 0.f, 240.f, "%.2f"))
        {
            clipChanged = true;
        }
        int loopChoice = changed.loop < 0 ? 0 : (changed.loop != 0 ? 1 : 2);
        ImGui::SetNextItemWidth(120.f);
        if (ImGui::Combo("Loop##clip", &loopChoice, "Sprite's\0Loops\0Plays once\0"))
        {
            changed.loop = loopChoice == 0 ? -1 : (loopChoice == 1 ? 1 : 0);
            clipChanged = true;
        }
        int removeEvent = -1;
        for (std::size_t e = 0; e < changed.events.size(); ++e)
        {
            ImGui::PushID(static_cast<int>(e));
            ImGui::SetNextItemWidth(70.f);
            if (ImGui::DragInt("At frame", &changed.events[e].frame, 1.f, 0, std::max(changed.frameCount - 1, 0)))
            {
                clipChanged = true;
            }
            ImGui::SameLine();
            char message[mh::Sprite::kMaxClipName + 1];
            std::snprintf(message, sizeof(message), "%s", changed.events[e].message.c_str());
            ImGui::SetNextItemWidth(140.f);
            if (ImGui::InputText("Message", message, sizeof(message)) && message[0] != '\0')
            {
                changed.events[e].message = message;
                clipChanged = true;
            }
            ImGui::SameLine();
            if (ImGui::SmallButton("x"))
            {
                removeEvent = static_cast<int>(e);
            }
            ImGui::PopID();
        }
        if (removeEvent >= 0)
        {
            changed.events.erase(changed.events.begin() + removeEvent);
            clipChanged = true;
        }
        if (static_cast<int>(changed.events.size()) < mh::Sprite::kMaxClipEvents && ImGui::SmallButton("Add event"))
        {
            changed.events.push_back({0, "event"});
            clipChanged = true;
        }
        if (clipChanged)
        {
            // Not through the active clip's reset: it would start the clip over at each change.
            const bool clipPlaying = sprite.clip() == changed.name;
            const int clipFrame = sprite.frame();
            sprite.setClip(changed);
            if (clipPlaying)
            {
                sprite.setFrame(clipFrame);
            }
            clip = sprite.clipAt(i);
        }
        if (ImGui::SmallButton("Play"))
        {
            sprite.playClip(clip->name);
        }
        ImGui::SameLine();
        if (ImGui::SmallButton("Remove"))
        {
            removeClip = clip->name;
        }
        ImGui::PopID();
    }
    if (!removeClip.empty())
    {
        sprite.removeClip(removeClip);
    }
    ImGui::InputText("Name", m_spriteClipName, sizeof(m_spriteClipName));
    ImGui::SetNextItemWidth(90.f);
    ImGui::DragInt("Start##newClip", &m_spriteClipStart, 1.f, 0, 4096);
    ImGui::SetNextItemWidth(90.f);
    ImGui::DragInt("Count##newClip", &m_spriteClipCount, 1.f, 1, 4096);
    if (ImGui::Button("Add clip"))
    {
        if (sprite.setClip(m_spriteClipName, m_spriteClipStart, m_spriteClipCount))
        {
            m_spriteClipName[0] = '\0';
        }
    }
}

namespace
{

// A list of tile indices as text ("3, 4, 9"), and back: whatever is not a number parts them.
std::string tileListText(const std::vector<int>& tiles)
{
    std::string text;
    for (const int tile : tiles)
    {
        text += (text.empty() ? "" : ", ") + std::to_string(tile);
    }
    return text;
}

std::vector<int> tileListFromText(const char* text, std::size_t most)
{
    std::vector<int> tiles;
    long long value = -1;
    for (const char* at = text;; ++at)
    {
        if (*at >= '0' && *at <= '9')
        {
            value = std::min<long long>((value < 0 ? 0 : value) * 10 + (*at - '0'), 1000000);
            continue;
        }
        if (value >= 0 && tiles.size() < most)
        {
            tiles.push_back(static_cast<int>(value));
        }
        value = -1;
        if (*at == '\0')
        {
            break;
        }
    }
    return tiles;
}

// A field for a list of tiles. True when what was typed is another list than `tiles`,
// which then holds it. `sorted`: the list is a set, kept in order with no tile twice.
bool tileListField(const char* label, std::vector<int>& tiles, std::size_t most, bool sorted)
{
    // As long as the list is, with room to type more: a list read back from a field too
    // short for it would be cut.
    const std::string text = tileListText(tiles);
    std::vector<char> buffer(text.size() + 1024, '\0');
    std::memcpy(buffer.data(), text.data(), text.size());
    if (!ImGui::InputText(label, buffer.data(), buffer.size()))
    {
        return false;
    }
    std::vector<int> typed = tileListFromText(buffer.data(), most);
    if (sorted)
    {
        std::sort(typed.begin(), typed.end());
        typed.erase(std::unique(typed.begin(), typed.end()), typed.end());
    }
    if (typed == tiles)
    {
        return false;
    }
    tiles = std::move(typed);
    return true;
}

} // namespace

void Editor::drawTilemapInspector(mh::Tilemap& map)
{
    const std::string currentTex = map.textureFile();
    const char* texPreview = currentTex.empty() ? "(default)" : currentTex.c_str();
    if (ImGui::BeginCombo("Texture", texPreview))
    {
        if (ImGui::Selectable("(default)", currentTex.empty()))
        {
            map.setTextureFile("");
        }
        const auto contentDir = scene().sourcePath().parent_path();
        std::error_code ec;
        if (std::filesystem::exists(contentDir, ec))
        {
            for (const auto& entry : std::filesystem::recursive_directory_iterator(contentDir, ec))
            {
                const std::string name = projectImageRelative(contentDir, entry.path());
                if (name.empty())
                {
                    continue;
                }
                const bool selected = (name == currentTex);
                if (ImGui::Selectable(name.c_str(), selected))
                {
                    map.setTextureFile(name);
                }
                if (selected)
                {
                    ImGui::SetItemDefaultFocus();
                }
            }
        }
        ImGui::EndCombo();
    }
    ImGui::SameLine();
    if (ImGui::Button("Import...##tilemapTex"))
    {
        std::filesystem::path relative;
        std::string sourceRel;
        if (importTextureToContent(relative, sourceRel, mh::ColorSpace::sRGB, false))
        {
            const std::string name = genericUtf8Path(relative);
            map.setTextureFile(name);
            registerCookedTexture(relative, sourceRel, mh::ColorSpace::sRGB, false);
            setStatus("Imported " + name, 3.0);
        }
    }

    int columns = map.columns();
    if (ImGui::DragInt("Columns", &columns, 1.f, 1, 256))
    {
        map.setColumns(columns);
    }
    int rows = map.rows();
    if (ImGui::DragInt("Rows", &rows, 1.f, 1, 256))
    {
        map.setRows(rows);
    }
    float tileSize = map.tileSize();
    if (ImGui::DragFloat("Tile size", &tileSize, 0.01f, 0.01f, 64.f))
    {
        map.setTileSize(tileSize);
    }
    if (ImGui::SmallButton("2D grid of this size"))
    {
        m_grid2dSize = std::clamp(map.tileSize(), 0.01f, 1024.f);
        m_grid2d = true;
    }
    if (ImGui::IsItemHovered())
    {
        ImGui::SetTooltip("Shows the 2D view's grid with its lines a tile apart (View, 2D grid).");
    }
    bool crisp = map.crisp();
    if (ImGui::Checkbox("Crisp", &crisp))
    {
        map.setCrisp(crisp);
    }
    ImGui::TextDisabled("Crisp samples the nearest pixel. The UI atlas stays as it is.");
    int width = map.width();
    if (ImGui::DragInt("Width", &width, 1.f, 1, mh::Tilemap::kMaxEdge))
    {
        map.setMapSize(width, map.height());
    }
    int height = map.height();
    if (ImGui::DragInt("Height", &height, 1.f, 1, mh::Tilemap::kMaxEdge))
    {
        map.setMapSize(map.width(), height);
    }
    int order = map.sortingOrder();
    if (ImGui::DragInt("Order", &order, 1.f, -100000, 100000))
    {
        map.setSortingOrder(order);
    }
    int layers = map.layerCount();
    if (ImGui::InputInt("Layers", &layers, 1, 1, ImGuiInputTextFlags_EnterReturnsTrue))
    {
        map.setLayerCount(layers);
    }
    if (ImGui::IsItemHovered())
    {
        ImGui::SetTooltip(
            "How many layers the map has, 1 to 8: each a grid of its own, drawn over the one\n"
            "before, all of the same sheet. Fewer drops the upper ones with what they hold.");
    }
    m_tilemapLayer = std::clamp(m_tilemapLayer, 0, map.layerCount() - 1);
    // The layers, the upper ones first as they are drawn: the one the brush paints, whether
    // each is drawn, and its name.
    for (int layer = map.layerCount() - 1; layer >= 0; --layer)
    {
        ImGui::PushID(4000 + layer);
        if (ImGui::RadioButton("##paintLayer", m_tilemapLayer == layer))
        {
            m_tilemapLayer = layer;
        }
        if (ImGui::IsItemHovered())
        {
            ImGui::SetTooltip("The layer the brush paints.");
        }
        ImGui::SameLine();
        bool visible = map.layerVisible(layer);
        if (ImGui::Checkbox("##layerVisible", &visible))
        {
            map.setLayerVisible(layer, visible);
        }
        if (ImGui::IsItemHovered())
        {
            ImGui::SetTooltip("Drawn. A layer that is not drawn is not drawn in the game either, and its tiles stop what\n"
                              "they stop all the same: a way to draw the collision by hand, or to see the layer under it.");
        }
        ImGui::SameLine();
        char name[mh::Tilemap::kMaxLayerName + 1];
        std::snprintf(name, sizeof(name), "%s", map.layerName(layer).c_str());
        char label[32];
        std::snprintf(label, sizeof(label), "Layer %d", layer);
        ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x * 0.55f);
        if (ImGui::InputText(label, name, sizeof(name)))
        {
            map.setLayerName(layer, name);
        }
        ImGui::PopID();
    }

    const long long sheet64 =
        static_cast<long long>(std::max(1, map.columns())) * static_cast<long long>(std::max(1, map.rows()));
    const int sheet = sheet64 > 1000000 ? 1000000 : static_cast<int>(sheet64);
    if (m_tilemapBrush > sheet - 1)
    {
        m_tilemapBrush = sheet - 1;
    }
    if (m_tilemapBrush < -1)
    {
        m_tilemapBrush = -1;
    }
    if (ImGui::DragInt("Brush", &m_tilemapBrush, 1.f, -1, sheet - 1))
    {
        if (m_tilemapBrush > sheet - 1)
        {
            m_tilemapBrush = sheet - 1;
        }
        if (m_tilemapBrush < -1)
        {
            m_tilemapBrush = -1;
        }
    }
    ImGui::TextDisabled("Cell (0, 0) is the bottom-left corner. -1 is empty. Tile 0 is the top-left of the sheet.");

    // The sheet, to take the brush from: a click on a tile.
    {
        std::uint64_t sheetTexture = 0;
        int sheetWidth = 0;
        int sheetHeight = 0;
        const int columns = std::max(1, map.columns());
        const int rows = std::max(1, map.rows());
        if (columns <= 64 && rows <= 64 && tileSheetPicture(map.textureFile(), sheetTexture, sheetWidth, sheetHeight))
        {
            const float across = std::min(ImGui::GetContentRegionAvail().x, 384.f);
            const float cell = std::max(4.f, across / static_cast<float>(columns));
            const ImVec2 extent(cell * static_cast<float>(columns), cell * static_cast<float>(rows));
            ImGui::InvisibleButton("##tilePalette", extent);
            const ImVec2 from = ImGui::GetItemRectMin();
            const ImVec2 to = ImGui::GetItemRectMax();
            ImDrawList* draw = ImGui::GetWindowDrawList();
            draw->AddRectFilled(from, to, IM_COL32(32, 32, 36, 255));
            // The sheet as its file has it, the top row at the top: tile 0 is its top-left
            // cell (Tilemap.h), and the rows are counted from the top here below.
            draw->AddImage(static_cast<ImTextureID>(sheetTexture), from, to, ImVec2(0.f, 0.f), ImVec2(1.f, 1.f));
            for (int column = 1; column < columns; ++column)
            {
                const float x = from.x + cell * static_cast<float>(column);
                draw->AddLine(ImVec2(x, from.y), ImVec2(x, to.y), IM_COL32(255, 255, 255, 40));
            }
            for (int row = 1; row < rows; ++row)
            {
                const float y = from.y + cell * static_cast<float>(row);
                draw->AddLine(ImVec2(from.x, y), ImVec2(to.x, y), IM_COL32(255, 255, 255, 40));
            }
            if (m_tilemapBrush >= 0 && m_tilemapBrush < columns * rows)
            {
                const ImVec2 corner(
                    from.x + cell * static_cast<float>(m_tilemapBrush % columns), from.y + cell * static_cast<float>(m_tilemapBrush / columns));
                draw->AddRect(corner, ImVec2(corner.x + cell, corner.y + cell), IM_COL32(255, 214, 64, 255), 0.f, 0, 2.f);
            }
            if (ImGui::IsItemClicked(ImGuiMouseButton_Left))
            {
                const ImVec2 mouse = ImGui::GetIO().MousePos;
                const int column = std::clamp(static_cast<int>((mouse.x - from.x) / cell), 0, columns - 1);
                const int row = std::clamp(static_cast<int>((mouse.y - from.y) / cell), 0, rows - 1);
                m_tilemapBrush = row * columns + column;
                m_tilemapPaintWith = 0;
            }
        }
    }
    // How the brush tile is laid in its cell.
    {
        bool flipX = (m_tilemapFlips & mh::Tilemap::kFlipX) != 0;
        bool flipY = (m_tilemapFlips & mh::Tilemap::kFlipY) != 0;
        bool diagonal = (m_tilemapFlips & mh::Tilemap::kFlipDiagonal) != 0;
        ImGui::Checkbox("Flip X##tileBrush", &flipX);
        ImGui::SameLine();
        ImGui::Checkbox("Flip Y##tileBrush", &flipY);
        ImGui::SameLine();
        ImGui::Checkbox("Diagonal##tileBrush", &diagonal);
        if (ImGui::IsItemHovered())
        {
            ImGui::SetTooltip("Turned over across its diagonal: the top right and the bottom left change places.");
        }
        m_tilemapFlips = (flipX ? mh::Tilemap::kFlipX : 0) | (flipY ? mh::Tilemap::kFlipY : 0) | (diagonal ? mh::Tilemap::kFlipDiagonal : 0);
        ImGui::SameLine();
        if (ImGui::Button("Turn##tileBrush"))
        {
            m_tilemapFlips = mh::Tilemap::flipsOf(mh::Tilemap::turnedClockwise(m_tilemapFlips));
        }
        if (ImGui::IsItemHovered())
        {
            ImGui::SetTooltip("A quarter turn clockwise.");
        }
    }
    ImGui::Checkbox("Paint in the viewport", &m_tilemapPaint);
    if (ImGui::IsItemHovered())
    {
        ImGui::SetTooltip(
            "While this node is selected, the left button paints the cells under the pointer with what\n"
            "Paint with says, on the paint layer. Shift and drag fills a rectangle. Ctrl empties.\n"
            "Alt takes the tile under the pointer as the brush. The node's arrows are put away\n"
            "meanwhile. Best in the 2D view (View, 2D view).");
    }

    // What the map stops.
    int collision = map.collision() == mh::TilemapCollision::Solid ? 1 : 0;
    const char* collisions[] = {"None", "Solid tiles"};
    if (ImGui::Combo("Collision", &collision, collisions, 2))
    {
        map.setCollision(collision == 1 ? mh::TilemapCollision::Solid : mh::TilemapCollision::None);
    }
    if (collision == 1)
    {
        std::vector<int> solid = map.solidTiles();
        if (tileListField("Solid tiles", solid, mh::Tilemap::kMaxListedTiles, true))
        {
            map.setSolidTiles(std::move(solid));
        }
        if (ImGui::IsItemHovered())
        {
            ImGui::SetTooltip("The tiles that stop what moves, as indices into the sheet: 3, 4, 9.\nLeft empty, every tile does but the one-way ones.");
        }
        std::vector<int> oneWay = map.oneWayTiles();
        if (tileListField("One-way tiles", oneWay, mh::Tilemap::kMaxListedTiles, true))
        {
            map.setOneWayTiles(std::move(oneWay));
        }
        if (ImGui::IsItemHovered())
        {
            ImGui::SetTooltip("Platforms: solid from above only, jumped up through from below.");
        }
        float depth = map.collisionDepth();
        if (ImGui::DragFloat("Collision depth", &depth, 0.01f, 0.f, 64.f))
        {
            map.setCollisionDepth(depth);
        }
        if (ImGui::IsItemHovered())
        {
            ImGui::SetTooltip("How thick the solid tiles are across the map, along its z. 0 is one tile.");
        }
        ImGui::TextDisabled(
            "The solid tiles are a Collider on this node, and the one-way ones a Collider on a node under it "
            "called One way. Both follow the tiles; set their layer and friction on them.");
        // Tiles that are slopes.
        if (ImGui::TreeNode("Slopes"))
        {
            std::vector<mh::TilemapSlope> slopes = map.slopes();
            bool changed = false;
            int removed = -1;
            for (std::size_t i = 0; i < slopes.size(); ++i)
            {
                ImGui::PushID(static_cast<int>(i));
                ImGui::Text("Tile %d", slopes[i].tile);
                ImGui::SameLine();
                if (ImGui::SmallButton("Remove"))
                {
                    removed = static_cast<int>(i);
                }
                mh::TilemapSlope edited = slopes[i];
                float heights[2] = {edited.left, edited.right};
                bool touched = ImGui::SliderFloat2("Left, right", heights, 0.f, 1.f, "%.2f");
                if (ImGui::IsItemHovered())
                {
                    ImGui::SetTooltip("How high the slope's line is at the tile's left side and at its right one:\n"
                                      "0 the tile's bottom, 1 its top. 0 and 1 rises to the right; 0.5 and 0.5 is a slab.");
                }
                touched = ImGui::Checkbox("Solid over the line", &edited.ceiling) || touched;
                if (ImGui::IsItemHovered())
                {
                    ImGui::SetTooltip("Off: the tile is solid under its line, a floor. On: over it, a ceiling.");
                }
                edited.left = std::clamp(heights[0], 0.f, 1.f);
                edited.right = std::clamp(heights[1], 0.f, 1.f);
                // A line that leaves nothing solid is no slope: the tile keeps the one it had.
                const bool nothing = edited.ceiling ? (edited.left >= 1.f && edited.right >= 1.f) : (edited.left <= 0.f && edited.right <= 0.f);
                if (touched && !nothing)
                {
                    slopes[i] = edited;
                    changed = true;
                }
                ImGui::PopID();
            }
            if (removed >= 0)
            {
                slopes.erase(slopes.begin() + removed);
                changed = true;
            }
            bool taken = m_tilemapBrush < 0 || slopes.size() >= static_cast<std::size_t>(mh::Tilemap::kMaxSlopes);
            for (const mh::TilemapSlope& slope : slopes)
            {
                taken = taken || slope.tile == m_tilemapBrush;
            }
            ImGui::BeginDisabled(taken);
            if (ImGui::Button("Make the brush tile a slope"))
            {
                mh::TilemapSlope slope;
                slope.tile = m_tilemapBrush;
                slopes.push_back(slope);
                changed = true;
            }
            ImGui::EndDisabled();
            if (changed)
            {
                map.setSlopes(std::move(slopes));
            }
            ImGui::TextDisabled(
                "A slope is solid under a line from its left side to its right one, as the tile is on the sheet: "
                "a cell that lays it flipped or turned turns the slope with it. A slope tile is neither solid nor one-way.");
            ImGui::TreePop();
        }
    }

    // Tiles that join by themselves.
    if (ImGui::TreeNode("Terrains"))
    {
        std::vector<mh::TilemapTerrain> terrains = map.terrains();
        bool changed = false;
        int removed = -1;
        for (std::size_t i = 0; i < terrains.size(); ++i)
        {
            ImGui::PushID(static_cast<int>(i));
            ImGui::TextUnformatted(terrains[i].name.c_str());
            ImGui::SameLine();
            if (ImGui::SmallButton("Remove"))
            {
                removed = static_cast<int>(i);
            }
            if (ImGui::DragInt("First tile", &terrains[i].firstTile, 1.f, 0, std::max(0, sheet - 1)))
            {
                terrains[i].firstTile = std::max(0, terrains[i].firstTile);
                changed = true;
            }
            int kind = terrains[i].tiles == 47 ? 1 : 0;
            const char* kinds[] = {"16 tiles (sides)", "47 tiles (sides and corners)"};
            if (ImGui::Combo("Set", &kind, kinds, 2))
            {
                terrains[i].tiles = kind == 1 ? 47 : 16;
                changed = true;
            }
            ImGui::PopID();
        }
        if (removed >= 0)
        {
            terrains.erase(terrains.begin() + removed);
            changed = true;
        }
        ImGui::InputText("Name##terrain", m_tilemapTerrainName, sizeof(m_tilemapTerrainName));
        ImGui::SameLine();
        const bool canAdd = m_tilemapTerrainName[0] != '\0' && map.findTerrain(m_tilemapTerrainName) < 0 &&
                            terrains.size() < static_cast<std::size_t>(mh::Tilemap::kMaxTerrains);
        ImGui::BeginDisabled(!canAdd);
        if (ImGui::Button("Add terrain"))
        {
            mh::TilemapTerrain terrain;
            terrain.name = m_tilemapTerrainName;
            terrain.firstTile = std::max(0, m_tilemapBrush);
            terrains.push_back(std::move(terrain));
            m_tilemapTerrainName[0] = '\0';
            changed = true;
        }
        ImGui::EndDisabled();
        if (changed)
        {
            // The cells stay as they are: a terrain that is new, or was moved on the sheet,
            // covers tiles that may have been painted by hand.
            map.setTerrains(std::move(terrains));
        }
        ImGui::BeginDisabled(map.terrains().empty());
        if (ImGui::Button("Join all cells again"))
        {
            map.retile();
        }
        ImGui::EndDisabled();
        if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
        {
            ImGui::SetTooltip("Gives every cell whose tile is one of a terrain's the tile its neighbours call for.\n"
                              "It rewrites cells painted by hand with those tiles. Use it after changing a terrain's\n"
                              "set or its first tile.");
        }
        ImGui::TextDisabled(
            "A terrain is 16 or 47 tiles that follow each other on the sheet from First tile. Painted with it, "
            "a cell takes the tile its neighbours call for. Changing this list leaves the cells as they are.");
        ImGui::TreePop();
    }

    // Tiles that change by themselves.
    if (ImGui::TreeNode("Animated tiles"))
    {
        std::vector<mh::TilemapAnimation> animations = map.animations();
        bool changed = false;
        int removed = -1;
        for (std::size_t i = 0; i < animations.size(); ++i)
        {
            ImGui::PushID(static_cast<int>(i));
            ImGui::Text("Tile %d", animations[i].tile);
            ImGui::SameLine();
            if (ImGui::SmallButton("Remove"))
            {
                removed = static_cast<int>(i);
            }
            std::vector<int> frames = animations[i].frames;
            if (tileListField("Frames", frames, mh::Tilemap::kMaxAnimationFrames, false) && !frames.empty())
            {
                animations[i].frames = std::move(frames);
                changed = true;
            }
            if (ImGui::DragFloat("FPS", &animations[i].fps, 0.1f, 0.1f, 60.f))
            {
                animations[i].fps = std::max(0.1f, animations[i].fps);
                changed = true;
            }
            ImGui::PopID();
        }
        if (removed >= 0)
        {
            animations.erase(animations.begin() + removed);
            changed = true;
        }
        bool taken = m_tilemapBrush < 0 || animations.size() >= static_cast<std::size_t>(mh::Tilemap::kMaxAnimations);
        for (const mh::TilemapAnimation& animation : animations)
        {
            taken = taken || animation.tile == m_tilemapBrush;
        }
        ImGui::BeginDisabled(taken);
        if (ImGui::Button("Animate the brush tile"))
        {
            mh::TilemapAnimation animation;
            animation.tile = m_tilemapBrush;
            animation.frames = {m_tilemapBrush, std::min(m_tilemapBrush + 1, std::max(0, sheet - 1))};
            animations.push_back(std::move(animation));
            changed = true;
        }
        ImGui::EndDisabled();
        if (changed)
        {
            map.setAnimations(std::move(animations));
        }
        ImGui::TextDisabled("Every cell with the tile shows the frames one after another. The cell keeps its tile.");
        ImGui::TreePop();
    }

    // What a click on a cell paints with.
    {
        const std::vector<mh::TilemapTerrain>& terrains = map.terrains();
        if (m_tilemapPaintWith < 0 || m_tilemapPaintWith > static_cast<int>(terrains.size()) + 1)
        {
            m_tilemapPaintWith = 0;
        }
        const std::string preview = m_tilemapPaintWith == 0   ? std::string("The brush tile")
                                    : m_tilemapPaintWith == 1 ? std::string("Nothing, joining the terrains")
                                                              : "Terrain " + terrains[static_cast<std::size_t>(m_tilemapPaintWith - 2)].name;
        if (ImGui::BeginCombo("Paint with", preview.c_str()))
        {
            if (ImGui::Selectable("The brush tile", m_tilemapPaintWith == 0))
            {
                m_tilemapPaintWith = 0;
            }
            if (ImGui::Selectable("Nothing, joining the terrains", m_tilemapPaintWith == 1))
            {
                m_tilemapPaintWith = 1;
            }
            for (std::size_t i = 0; i < terrains.size(); ++i)
            {
                const std::string label = "Terrain " + terrains[i].name;
                if (ImGui::Selectable(label.c_str(), m_tilemapPaintWith == static_cast<int>(i) + 2))
                {
                    m_tilemapPaintWith = static_cast<int>(i) + 2;
                }
            }
            ImGui::EndCombo();
        }
    }

    const int cellCount = map.width() * map.height();
    if (cellCount > 256)
    {
        ImGui::TextDisabled("This map has more than 256 cells. Paint it in the viewport, or edit cells with set_tilemap.");
    }
    else
    {
        for (int y = map.height() - 1; y >= 0; --y)
        {
            for (int x = 0; x < map.width(); ++x)
            {
                if (x > 0)
                {
                    ImGui::SameLine();
                }
                ImGui::PushID(y * map.width() + x);
                const int cell = map.tileAt(m_tilemapLayer, x, y);
                char label[16];
                if (cell < 0)
                {
                    std::snprintf(label, sizeof(label), "-");
                }
                else
                {
                    // The tile, and a mark when it is laid another way.
                    std::snprintf(label, sizeof(label), mh::Tilemap::flipsOf(cell) != 0 ? "%d'" : "%d", mh::Tilemap::tileOf(cell));
                }
                if (ImGui::Button(label, ImVec2(28.f, 28.f)))
                {
                    if (m_tilemapPaintWith == 0)
                    {
                        map.setTile(m_tilemapLayer, x, y, m_tilemapBrush < 0 ? -1 : (m_tilemapBrush | m_tilemapFlips));
                    }
                    else
                    {
                        map.paintTerrain(m_tilemapLayer, x, y, m_tilemapPaintWith - 2);
                    }
                }
                ImGui::PopID();
            }
        }
    }
}

void Editor::drawCameraInspector(mh::Camera& camera)
{
    bool enabled = camera.enabled();
    if (ImGui::Checkbox("Enabled", &enabled))
    {
        camera.setEnabled(enabled);
    }
    int priority = camera.priority();
    if (ImGui::DragInt("Priority", &priority, 1.f, -8, 32))
    {
        camera.setPriority(priority);
    }
    ImGui::TextDisabled("Lower priority wins. Main camera is 0 (or -1).");
    if (ImGui::Button("Make main"))
    {
        camera.setPriority(0);
        scene().setMainCamera(&camera);
    }

    int projection = camera.orthographic() ? 1 : 0;
    const char* projections[] = {"Perspective", "Orthographic"};
    if (ImGui::Combo("Projection", &projection, projections, 2))
    {
        camera.setOrthographic(projection == 1);
    }
    if (camera.orthographic())
    {
        float size = camera.orthoSize();
        if (ImGui::DragFloat("Size", &size, 0.05f, 0.05f, 500.f))
        {
            camera.setOrthoSize(size);
        }
        float pixelsPerUnit = camera.pixelsPerUnit();
        if (ImGui::DragFloat("Pixels per unit", &pixelsPerUnit, 0.1f, 0.f, 256.f))
        {
            camera.setPixelsPerUnit(pixelsPerUnit);
        }
        if (camera.pixelsPerUnit() >= 1.f)
        {
            int zoom = camera.integerZoom();
            if (ImGui::DragInt("Zoom", &zoom, 0.1f, 1, 16))
            {
                camera.setIntegerZoom(zoom);
            }
        }
        ImGui::TextDisabled(
            "Pixels per unit is how many art pixels make one world unit. "
            "Zoom is a whole number of screen pixels per art pixel. "
            "Size is used when pixels per unit is 0. "
            "The editor view stays perspective. The game uses this camera.");
    }
    else
    {
        float fov = camera.fovY();
        if (ImGui::DragFloat("FOV", &fov, 0.25f, 1.f, 170.f))
        {
            camera.setFovY(fov);
        }
    }
    float zNear = camera.nearPlane();
    float zFar = camera.farPlane();
    if (ImGui::DragFloat("Near", &zNear, 0.01f, 0.001f, 100.f))
    {
        camera.setNearPlane(zNear);
    }
    if (ImGui::DragFloat("Far", &zFar, 0.5f, 0.1f, 10000.f))
    {
        camera.setFarPlane(zFar);
    }
    bool toFar = camera.drawToFarPlane();
    if (ImGui::Checkbox("Draw to the far plane", &toFar))
    {
        camera.setDrawToFarPlane(toFar);
    }
    if (ImGui::IsItemHovered())
    {
        ImGui::SetTooltip(
            "Off, the picture ends a little before the far plane: with planes of 0.1 and 100 at 91,\n"
            "with a far plane of 1000 at 500, and what is farther gets the background.\n"
            "On, everything up to the far plane is drawn, lit, fogged and mirrored.");
    }
    drawOrientationWidget(camera.node(), &camera);

    mh::vector3 background = camera.background();
    float rgb[3] = {background.x, background.y, background.z};
    if (ImGui::ColorEdit3("Background", rgb))
    {
        camera.setBackground({rgb[0], rgb[1], rgb[2]});
    }

    std::uint32_t mask = camera.cullingMask();
    drawLayerCombo("Culling mask", mask, false);
    camera.setCullingMask(mask);

    drawInsetSeparator();
    bool stackOn = camera.postProcess().enabled();
    if (ImGui::Checkbox("Post-process stack", &stackOn))
    {
        camera.postProcess().setEnabled(stackOn);
    }
    ImGui::SameLine();
    ImGui::TextDisabled(scene().postProcessEnabled() ? "(scene on)" : "(scene off)");
    auto hasPass = [&](const char* name) {
        for (const auto& pass : camera.postProcess().passes())
        {
            if (pass.name == name)
            {
                return true;
            }
        }
        return false;
    };
    if (camera.postProcess().empty())
    {
        ImGui::TextUnformatted(
            "No passes. Add bloom, tonemap, ambient occlusion, cavity, contact shadows,\n"
            "depth of field, or vignette.");
    }
    else
    {
        int passIndex = 0;
        for (auto& pass : camera.postProcess().passes())
        {
            ImGui::PushID(passIndex++);
            ImGui::Checkbox("##en", &pass.enabled);
            ImGui::SameLine();
            ImGui::TextUnformatted(pass.name.c_str());
            ImGui::PopID();
        }
    }
    if (!hasPass("bloom") && ImGui::Button("Add bloom"))
    {
        camera.postProcess().add("bloom");
    }
    if (!hasPass("tonemap"))
    {
        if (!hasPass("bloom"))
        {
            ImGui::SameLine();
        }
        if (ImGui::Button("Add tonemap"))
        {
            camera.postProcess().add("tonemap");
        }
    }
    if (!hasPass("ambientOcclusion") && ImGui::Button("Add ambient occlusion"))
    {
        camera.postProcess().add("ambientOcclusion");
        camera.postProcess().passes().back().mode = "ssao";
    }
    if (!hasPass("cavity"))
    {
        if (!hasPass("ambientOcclusion"))
        {
            ImGui::SameLine();
        }
        if (ImGui::Button("Add cavity"))
        {
            camera.postProcess().add("cavity");
        }
    }
    if (!hasPass("contactShadows"))
    {
        if (!hasPass("ambientOcclusion") || !hasPass("cavity"))
        {
            ImGui::SameLine();
        }
        if (ImGui::Button("Add contact shadows"))
        {
            camera.postProcess().add("contactShadows");
        }
    }
    if (!hasPass("depthOfField") && ImGui::Button("Add depth of field"))
    {
        camera.postProcess().add("depthOfField");
    }
    if (!hasPass("vignette"))
    {
        if (!hasPass("depthOfField"))
        {
            ImGui::SameLine();
        }
        if (ImGui::Button("Add vignette"))
        {
            camera.postProcess().add("vignette");
        }
    }
    for (auto& pass : camera.postProcess().passes())
    {
        if (pass.name != "ambientOcclusion")
        {
            continue;
        }
        int mode = 0;
        if (pass.mode == "hbao")
        {
            mode = 1;
        }
        else if (pass.mode == "gtao")
        {
            mode = 2;
        }
        const char* labels[] = {"SSAO", "HBAO", "GTAO"};
        if (ImGui::Combo("AO mode", &mode, labels, 3))
        {
            pass.mode = mode == 1 ? "hbao" : mode == 2 ? "gtao" : "ssao";
        }
        break;
    }
    if (hasPass("bloom"))
    {
        drawInsetSeparator();
        ImGui::TextUnformatted("Bloom");
        mh::BloomSettings bloom = camera.bloomSettings();
        bool changed = false;
        changed |= ImGui::DragFloat("Strength", &bloom.strength, 0.005f, 0.f, 1.f);
        changed |= ImGui::DragFloat("Threshold", &bloom.threshold, 0.01f, 0.f, 4.f);
        changed |= ImGui::DragFloat("Knee", &bloom.knee, 0.01f, 0.f, 1.f);
        changed |= ImGui::DragFloat("Clamp", &bloom.clamp, 0.25f, 1.f, 100.f);
        if (changed)
        {
            camera.setBloomSettings(bloom);
        }
    }
    if (hasPass("depthOfField"))
    {
        drawInsetSeparator();
        ImGui::TextUnformatted("Depth of field");
        mh::DepthOfFieldSettings focus = camera.depthOfField();
        bool changed = false;
        changed |= ImGui::DragFloat("Focus distance (m)", &focus.focusDistance, 0.05f, 0.f, 1000.f);
        if (ImGui::IsItemHovered())
        {
            ImGui::SetTooltip("How far along the view the sharp part of the picture is.");
        }
        changed |= ImGui::DragFloat("Sharp either side (m)", &focus.focusRange, 0.05f, 0.f, 1000.f);
        changed |= ImGui::DragFloat("Blur grows over (m)", &focus.blurRange, 0.05f, 0.01f, 1000.f);
        if (ImGui::IsItemHovered())
        {
            ImGui::SetTooltip("Past the sharp band, the metres over which the blur reaches its widest.");
        }
        changed |= ImGui::DragFloat("In front, over (m)", &focus.nearBlurRange, 0.05f, 0.f, 1000.f);
        if (ImGui::IsItemHovered())
        {
            ImGui::SetTooltip(
                "The same for what is nearer than the sharp band. 0: as Blur grows over.\n"
                "A shorter range is the wide blur of something close to the lens.");
        }
        char focusNode[256];
        std::snprintf(focusNode, sizeof(focusNode), "%s", camera.focusNode().c_str());
        if (ImGui::InputText("Focus follows", focusNode, sizeof(focusNode)))
        {
            camera.setFocusNode(focusNode);
        }
        if (ImGui::IsItemHovered())
        {
            ImGui::SetTooltip(
                "A node, by name or path: the focus stays on it wherever it and the camera go.\n"
                "Focus distance is used while no node of that name is in the scene. Empty: none.");
        }
        changed |= ImGui::DragFloat("Widest blur (px)", &focus.maxBlur, 0.1f, 0.f, mh::kDepthOfFieldMaxBlur);
        if (ImGui::IsItemHovered())
        {
            ImGui::SetTooltip(
                "Radius of the widest blur, in pixels of a picture 1080 lines high. The pass\n"
                "costs more the wider it is. A perspective camera only. OpenGL and Vulkan.");
        }
        if (changed)
        {
            camera.setDepthOfField(focus);
        }
    }
    if (hasPass("vignette"))
    {
        drawInsetSeparator();
        ImGui::TextUnformatted("Vignette");
        mh::VignetteSettings vignette = camera.vignette();
        if (ImGui::SliderFloat("Corner loss", &vignette.strength, 0.f, 1.f, "%.2f"))
        {
            camera.setVignette(vignette);
        }
        if (ImGui::IsItemHovered())
        {
            ImGui::SetTooltip("The share of the light lost in a corner of the picture. OpenGL and Vulkan.");
        }
    }
}

void Editor::drawMeshObjectInspector(mh::GameObject& gameObject)
{
    std::uint32_t layer = gameObject.layer();
    drawLayerCombo("Layer", layer, true);
    gameObject.setLayer(layer);

    const std::string currentMesh = scene().idOf(gameObject.mesh());
    const char* meshPreview = currentMesh.empty() ? "(none)" : currentMesh.c_str();
    if (ImGui::BeginCombo("Mesh", meshPreview))
    {
        for (const auto& id : scene().meshAssetIds())
        {
            const bool selected = (id == currentMesh);
            if (ImGui::Selectable(id.c_str(), selected))
            {
                if (ensureMeshInScene(id))
                {
                    if (mh::Mesh* mesh = scene().mesh(id))
                    {
                        gameObject.setMesh(mesh);
                        if (!gameObject.materials().empty())
                        {
                            gameObject.setMaterial(gameObject.materials().front());
                        }
                    }
                }
            }
            if (selected)
            {
                ImGui::SetItemDefaultFocus();
            }
        }
        for (const auto& asset : m_library.assets())
        {
            if (asset.type != "mesh" || scene().hasAsset(asset.id))
            {
                continue;
            }
            const std::string label = asset.id + " (library)";
            if (ImGui::Selectable(label.c_str(), false))
            {
                if (ensureMeshInScene(asset.id))
                {
                    if (mh::Mesh* mesh = scene().mesh(asset.id))
                    {
                        gameObject.setMesh(mesh);
                    }
                }
            }
        }
        ImGui::EndCombo();
    }
    // A mesh with clusters cooked can be drawn by them.
    const LibraryAsset* meshAsset = currentMesh.empty() ? nullptr : libraryAsset(currentMesh, "mesh");
    if (meshAsset && meshAsset->virtualGeometry)
    {
        if (ImGui::Button("Draw as virtual geometry"))
        {
            m_pendingOp = HierarchyOp::MeshToVirtual;
            m_pendingOpNode = gameObject.node();
        }
        if (ImGui::IsItemHovered())
        {
            ImGui::SetTooltip(
                "Replaces this mesh object with a Virtual geometry of the same mesh and materials:\n"
                "drawn by clusters, at the detail the view needs. It keeps the dissolve, the\n"
                "highlight and the outline. Levels of detail, the layer, this node's own material\n"
                "values and the other effects are not kept.");
        }
    }
}

void Editor::drawGameObjectEffects(mh::GameObject& gameObject)
{
    const auto colorIs = [](const mh::vector3& color, float r, float g, float b) {
        return std::fabs(color.x - r) < 1.0e-4f && std::fabs(color.y - g) < 1.0e-4f &&
               std::fabs(color.z - b) < 1.0e-4f;
    };
    const bool dissolveOn = gameObject.dissolve() > 1.0e-5f ||
                            gameObject.dissolveStyle() != mh::DissolveStyle::Points ||
                            !colorIs(gameObject.dissolveEdgeColor(), 1.f, 1.f, 1.f);
    const bool highlightOn = gameObject.highlight() > 1.0e-5f || !colorIs(gameObject.highlightColor(), 1.f, 1.f, 1.f);
    const bool ghostOn =
        gameObject.ghost() > 1.0e-5f || !colorIs(gameObject.ghostColor(), 1.f, 1.f, 1.f);
    const bool anyEffect = dissolveOn || gameObject.fresnel() || gameObject.decal() || highlightOn ||
                           gameObject.outline() || gameObject.water() || ghostOn;

    const ElementTitleBar bar = drawElementTitleBar("Visual effects", anyEffect);
    if (bar.remove)
    {
        gameObject.setDissolve(0.f);
        gameObject.setDissolveStyle(mh::DissolveStyle::Points);
        gameObject.setDissolveEdgeColor(mh::vector3{1.f, 1.f, 1.f});
        gameObject.setFresnel(false);
        gameObject.setDecal(false);
        gameObject.setHighlight(0.f);
        gameObject.setHighlightColor(mh::vector3{1.f, 1.f, 1.f});
        gameObject.setOutline(false);
        gameObject.setWater(false);
        gameObject.setGhost(0.f);
        gameObject.setGhostColor(mh::vector3{1.f, 1.f, 1.f});
        return;
    }
    if (!bar.open)
    {
        return;
    }

    ImGui::TextDisabled("Saved on this mesh. A behaviour calls the setters on the mesh.");

    if (!anyEffect)
    {
        ImGui::TextUnformatted("No effects.");
    }

    if (dissolveOn)
    {
        ImGui::PushID("fx-dissolve");
        float dissolve = gameObject.dissolve();
        if (ImGui::SliderFloat("Dissolve", &dissolve, 0.f, 1.f))
        {
            gameObject.setDissolve(dissolve);
        }
        int style = static_cast<int>(gameObject.dissolveStyle());
        const char* styles[] = {"Points", "Edge", "Chunks", "Sweep", "Noise"};
        if (ImGui::Combo("Dissolve style", &style, styles, 5))
        {
            gameObject.setDissolveStyle(static_cast<mh::DissolveStyle>(style));
        }
        if (gameObject.dissolveStyle() == mh::DissolveStyle::Edge ||
            gameObject.dissolveStyle() == mh::DissolveStyle::Sweep ||
            gameObject.dissolveStyle() == mh::DissolveStyle::Noise)
        {
            mh::vector3 edge = gameObject.dissolveEdgeColor();
            float rgb[3] = {edge.x, edge.y, edge.z};
            if (ImGui::ColorEdit3("Edge color", rgb))
            {
                gameObject.setDissolveEdgeColor(mh::vector3{rgb[0], rgb[1], rgb[2]});
            }
        }
        ImGui::TextDisabled("0 is solid. Noise eats soft islands. Edge, Sweep, and Noise draw the fringe in Edge color.");
        if (ImGui::SmallButton("Remove"))
        {
            gameObject.setDissolve(0.f);
            gameObject.setDissolveStyle(mh::DissolveStyle::Points);
            gameObject.setDissolveEdgeColor(mh::vector3{1.f, 1.f, 1.f});
        }
        ImGui::PopID();
    }

    if (gameObject.fresnel())
    {
        ImGui::PushID("fx-fresnel");
        mh::vector3 fresnelColor = gameObject.fresnelColor();
        float fresnelRgb[3] = {fresnelColor.x, fresnelColor.y, fresnelColor.z};
        if (ImGui::ColorEdit3("Fresnel color", fresnelRgb))
        {
            gameObject.setFresnelColor(mh::vector3{fresnelRgb[0], fresnelRgb[1], fresnelRgb[2]});
        }
        float fresnelIntensity = gameObject.fresnelIntensity();
        if (ImGui::DragFloat("Fresnel intensity", &fresnelIntensity, 0.05f, 0.f, 16.f))
        {
            gameObject.setFresnelIntensity(fresnelIntensity);
        }
        ImGui::TextDisabled("Edge glow on this mesh. Intensity 0 draws nothing. Emissive on the material stays a flat glow.");
        if (ImGui::SmallButton("Remove"))
        {
            gameObject.setFresnel(false);
        }
        ImGui::PopID();
    }

    if (gameObject.decal())
    {
        ImGui::PushID("fx-decal");
        ImGui::TextUnformatted("Decal");
        ImGui::TextDisabled(
            "The mesh is not drawn. Its box stamps the material onto surfaces inside it. "
            "Aim local +Z along the surface normal. Texture alpha is the mask. "
            "A normal map bends the lighting inside the stamp.");
        if (ImGui::SmallButton("Remove"))
        {
            gameObject.setDecal(false);
        }
        ImGui::PopID();
    }

    if (highlightOn)
    {
        ImGui::PushID("fx-highlight");
        float highlight = gameObject.highlight();
        if (ImGui::SliderFloat("Highlight", &highlight, 0.f, 1.f))
        {
            gameObject.setHighlight(highlight);
        }
        mh::vector3 highlightColor = gameObject.highlightColor();
        float highlightRgb[3] = {highlightColor.x, highlightColor.y, highlightColor.z};
        if (ImGui::ColorEdit3("Highlight color", highlightRgb))
        {
            gameObject.setHighlightColor(mh::vector3{highlightRgb[0], highlightRgb[1], highlightRgb[2]});
        }
        ImGui::TextDisabled("0 is off. The rim uses Highlight color and leaves emissive alone.");
        if (ImGui::SmallButton("Remove"))
        {
            gameObject.setHighlight(0.f);
            gameObject.setHighlightColor(mh::vector3{1.f, 1.f, 1.f});
        }
        ImGui::PopID();
    }

    if (gameObject.outline())
    {
        ImGui::PushID("fx-outline");
        mh::vector3 outlineColor = gameObject.outlineColor();
        float outlineRgb[3] = {outlineColor.x, outlineColor.y, outlineColor.z};
        if (ImGui::ColorEdit3("Outline color", outlineRgb))
        {
            gameObject.setOutlineColor(mh::vector3{outlineRgb[0], outlineRgb[1], outlineRgb[2]});
        }
        ImGui::TextDisabled("A few pixels outside the silhouette. A behaviour calls setOutline.");
        if (ImGui::SmallButton("Remove"))
        {
            gameObject.setOutline(false);
        }
        ImGui::PopID();
    }

    if (gameObject.water())
    {
        ImGui::PushID("fx-water");
        mh::vector3 waterColor = gameObject.waterColor();
        float waterRgb[3] = {waterColor.x, waterColor.y, waterColor.z};
        if (ImGui::ColorEdit3("Water color", waterRgb))
        {
            gameObject.setWaterColor(mh::vector3{waterRgb[0], waterRgb[1], waterRgb[2]});
        }
        ImGui::TextDisabled("Replaces the surface with refracted water. A behaviour calls setWater.");
        if (ImGui::SmallButton("Remove"))
        {
            gameObject.setWater(false);
        }
        ImGui::PopID();
    }

    if (ghostOn)
    {
        ImGui::PushID("fx-ghost");
        float ghost = gameObject.ghost();
        if (ImGui::SliderFloat("Ghost", &ghost, 0.f, 1.f))
        {
            gameObject.setGhost(ghost);
        }
        mh::vector3 ghostColor = gameObject.ghostColor();
        float ghostRgb[3] = {ghostColor.x, ghostColor.y, ghostColor.z};
        if (ImGui::ColorEdit3("Ghost color", ghostRgb))
        {
            gameObject.setGhostColor(mh::vector3{ghostRgb[0], ghostRgb[1], ghostRgb[2]});
        }
        ImGui::TextDisabled(
            "0 is the solid mesh. 1 drops it from the view and draws a shell. "
            "The center stays faint and the rim marks the silhouette. The shadow stays.");
        if (ImGui::SmallButton("Remove"))
        {
            gameObject.setGhost(0.f);
            gameObject.setGhostColor(mh::vector3{1.f, 1.f, 1.f});
        }
        ImGui::PopID();
    }

    if (!dissolveOn && ImGui::Button("Add dissolve"))
    {
        gameObject.setDissolve(0.35f);
    }
    if (!gameObject.fresnel())
    {
        if (!dissolveOn)
        {
            ImGui::SameLine();
        }
        if (ImGui::Button("Add fresnel"))
        {
            if (gameObject.fresnelIntensity() <= 0.f)
            {
                gameObject.setFresnelIntensity(1.f);
            }
            gameObject.setFresnel(true);
        }
    }
    if (!gameObject.decal())
    {
        ImGui::SameLine();
        if (ImGui::Button("Add decal"))
        {
            gameObject.setDecal(true);
        }
    }
    if (!highlightOn && ImGui::Button("Add highlight"))
    {
        gameObject.setHighlight(1.f);
    }
    if (!gameObject.outline())
    {
        if (!highlightOn)
        {
            ImGui::SameLine();
        }
        if (ImGui::Button("Add outline"))
        {
            gameObject.setOutline(true);
        }
    }
    if (!gameObject.water())
    {
        ImGui::SameLine();
        if (ImGui::Button("Add water"))
        {
            gameObject.setWater(true);
        }
    }
    if (!ghostOn)
    {
        ImGui::SameLine();
        if (ImGui::Button("Add ghost"))
        {
            gameObject.setGhost(1.f);
        }
    }
}

void Editor::drawGameObjectMaterial(mh::GameObject& gameObject)
{
    std::string currentMaterial;
    if (!gameObject.materials().empty())
    {
        currentMaterial = scene().idOf(gameObject.materials().front());
    }
    const ElementTitleBar materialBar = drawElementTitleBar("Material", !currentMaterial.empty());
    if (materialBar.remove)
    {
        gameObject.setMaterial(scene().untexturedMaterial());
        currentMaterial.clear();
    }
    if (!materialBar.open)
    {
        return;
    }
    const std::string currentMesh = scene().idOf(gameObject.mesh());
    const char* materialPreview = currentMaterial.empty() ? "(untextured)" : currentMaterial.c_str();
    if (ImGui::BeginCombo("Material", materialPreview))
    {
        const bool untexturedSelected = currentMaterial.empty();
        if (ImGui::Selectable("(untextured)", untexturedSelected))
        {
            gameObject.setMaterial(scene().untexturedMaterial());
        }
        if (untexturedSelected)
        {
            ImGui::SetItemDefaultFocus();
        }
        for (const auto& id : scene().materialAssetIds())
        {
            const bool selected = (id == currentMaterial);
            if (ImGui::Selectable(id.c_str(), selected))
            {
                if (ensureMaterialInScene(id))
                {
                    if (mh::Material* material = scene().material(id))
                    {
                        gameObject.setMaterial(material);
                    }
                }
            }
            if (selected)
            {
                ImGui::SetItemDefaultFocus();
            }
        }
        for (const auto& asset : m_library.assets())
        {
            if (asset.type != "material" || scene().hasAsset(asset.id))
            {
                continue;
            }
            const std::string label = asset.id + " (library)";
            if (ImGui::Selectable(label.c_str(), false))
            {
                if (ensureMaterialInScene(asset.id))
                {
                    if (mh::Material* material = scene().material(asset.id))
                    {
                        gameObject.setMaterial(material);
                    }
                }
            }
        }
        ImGui::EndCombo();
    }
    ImGui::SameLine();
    if (ImGui::Button("New..."))
    {
        const std::string stem = currentMesh.empty() ? "material" : currentMesh + "_mat";
        const std::string id = uniqueMaterialId(stem);
        const std::size_t n = id.size() < sizeof(m_newMaterialId) - 1 ? id.size() : sizeof(m_newMaterialId) - 1;
        id.copy(m_newMaterialId, n);
        m_newMaterialId[n] = '\0';
        ImGui::OpenPopup("New Material");
    }
    drawNewMaterialPopup(gameObject);

    if (!currentMaterial.empty())
    {
        if (mh::Material* material = scene().material(currentMaterial))
        {
            const bool terrainShader = mh::isTerrainShaderName(material->shader());
            const mh::vector3 albedoBefore = material->albedoColor();
            const mh::vector3 emissiveBefore = material->emissiveColor();
            const float intensityBefore = material->emissiveIntensity();
            const float metallicBefore = material->metallic();
            const float roughnessBefore = material->roughness();
            drawMaterialSlots(*material);
            if (terrainShader
                && materialStyleScalarsChanged(
                    *material, albedoBefore, emissiveBefore, intensityBefore, metallicBefore, roughnessBefore))
            {
                syncTerrainsUsingMaterial(scene().root(), currentMaterial);
            }
        }
    }
}

namespace editor_detail
{

const char* slotLabel(const char* slot)
{
    if (std::strcmp(slot, "albedo") == 0 || std::strcmp(slot, "baseColor") == 0)
    {
        return "Albedo";
    }
    if (std::strcmp(slot, "normal") == 0)
    {
        return "Normal";
    }
    if (std::strcmp(slot, "metallic") == 0)
    {
        return "Metallic";
    }
    if (std::strcmp(slot, "roughness") == 0)
    {
        return "Roughness";
    }
    return slot;
}

std::string lowerExtensionUtf8(const std::filesystem::path& path)
{
    std::string ext = pathToUtf8(path.extension());
    for (char& c : ext)
    {
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    }
    return ext;
}

bool isImageFile(const std::filesystem::path& path)
{
    const std::string ext = lowerExtensionUtf8(path);
    return ext == ".png" || ext == ".jpg" || ext == ".jpeg" || ext == ".bmp" || ext == ".tga" || ext == ".tif" ||
           ext == ".tiff";
}

bool isAudioFile(const std::filesystem::path& path)
{
    const std::string ext = lowerExtensionUtf8(path);
    return ext == ".wav" || ext == ".ogg";
}

bool isWavFile(const std::filesystem::path& path)
{
    return lowerExtensionUtf8(path) == ".wav";
}

bool isLibraryBrowserType(const std::string& type)
{
    return type == "mesh" || type == "texture" || type == "audio";
}

std::string asciiLower(std::string text)
{
    for (char& c : text)
    {
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    }
    return text;
}

bool fieldNameEndsWith(const char* name, const char* suffix)
{
    if (!name || !suffix)
    {
        return false;
    }
    const std::size_t nameLen = std::strlen(name);
    const std::size_t suffixLen = std::strlen(suffix);
    if (suffixLen == 0 || nameLen < suffixLen)
    {
        return false;
    }
    return std::strcmp(name + (nameLen - suffixLen), suffix) == 0;
}

// String fields whose name ends in "Albedo" pick a project image (terrain layers).
bool drawProjectImageField(const char* label, std::string& value, const std::filesystem::path& contentDir)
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
    if (std::filesystem::exists(contentDir, ec))
    {
        for (const auto& entry : std::filesystem::recursive_directory_iterator(contentDir, ec))
        {
            if (!entry.is_regular_file(ec) || !isImageFile(entry.path()))
            {
                continue;
            }
            const auto rel = std::filesystem::relative(entry.path(), contentDir, ec);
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

mh::ColorSpace colorSpaceForTextureSlot(const char* slot)
{
    if (slot &&
        (std::strcmp(slot, "albedo") == 0 || std::strcmp(slot, "diffuse") == 0 || std::strcmp(slot, "baseColor") == 0))
    {
        return mh::ColorSpace::sRGB;
    }
    return mh::ColorSpace::Linear;
}

std::filesystem::path uniqueCookedPng(
    const std::filesystem::path& contentDir,
    const std::string& stem,
    const ProjectLibrary& library)
{
    const std::string base = ProjectLibrary::sanitizeId(stem);
    for (int i = 0; i < 10000; ++i)
    {
        const std::string id = (i == 0) ? base : (base + "_" + std::to_string(i + 1));
        if (library.find(id))
        {
            continue;
        }
        const std::filesystem::path dest = projectContentDir(contentDir) / (id + ".png");
        std::error_code ec;
        if (std::filesystem::exists(dest, ec))
        {
            continue;
        }
        return dest;
    }
    return {};
}

std::filesystem::path uniqueProjectAudio(
    const std::filesystem::path& projectDir,
    const std::string& stem,
    const std::string& extension,
    const ProjectLibrary& library)
{
    std::error_code ec;
    std::filesystem::create_directories(projectDir / "audio", ec);
    if (ec)
    {
        return {};
    }
    const std::string base = ProjectLibrary::sanitizeId(stem);
    for (int i = 0; i < 10000; ++i)
    {
        const std::string id = (i == 0) ? base : (base + "_" + std::to_string(i + 1));
        if (library.find(id))
        {
            continue;
        }
        const std::filesystem::path dest = projectDir / "audio" / pathFromUtf8(id + extension);
        if (std::filesystem::exists(dest, ec))
        {
            continue;
        }
        return dest;
    }
    return {};
}

void forgetMaterialSlotSource(ProjectLibrary& library, const std::string& materialId, const char* slot)
{
    LibraryAsset* asset = library.findOfType(materialId, "material");
    if (!asset || !slot)
    {
        return;
    }
    asset->textureSources.erase(slot);
    asset->textureColorSpaces.erase(slot);
    asset->textureDirectX.erase(slot);
    library.save();
}

bool assignImportedMap(
    LibraryAsset& material,
    const char* slot,
    const std::string& file,
    const std::string& source,
    mh::ColorSpace space)
{
    if (!slot || file.empty())
    {
        return false;
    }
    bool dirty = false;
    if (material.textures[slot] != file)
    {
        material.textures[slot] = file;
        dirty = true;
    }
    const std::string spaceId = colorSpaceJsonId(space);
    if (material.textureColorSpaces[slot] != spaceId)
    {
        material.textureColorSpaces[slot] = spaceId;
        dirty = true;
    }
    if (source.empty())
    {
        if (material.textureSources.erase(slot) > 0)
        {
            dirty = true;
        }
    }
    else if (material.textureSources[slot] != source)
    {
        material.textureSources[slot] = source;
        dirty = true;
    }
    if (material.textureDirectX.erase(slot) > 0)
    {
        dirty = true;
    }
    return dirty;
}

std::string forwardSlashes(std::string text)
{
    for (char& c : text)
    {
        if (c == '\\')
        {
            c = '/';
        }
    }
    return text;
}

void rebindTerrainLayers(mh::Scene& scene, mh::Node& node, const std::string& key)
{
    for (const auto& object : node.objects())
    {
        mh::Terrain* terrain = object ? object->asTerrain() : nullptr;
        if (!terrain)
        {
            continue;
        }
        bool match = false;
        for (int i = 0; i < mh::Terrain::kLayerCount; ++i)
        {
            if (forwardSlashes(terrain->layerAlbedoId(i)) == key)
            {
                match = true;
                break;
            }
        }
        if (match)
        {
            scene.resolveTerrainLayerTextures(*terrain);
            terrain->syncMaterial();
        }
    }
    for (const auto& child : node.children())
    {
        if (child)
        {
            rebindTerrainLayers(scene, *child, key);
        }
    }
}

} // namespace

void Editor::drawNewMaterialPopup(mh::GameObject& gameObject)
{
    if (!ImGui::BeginPopupModal("New Material", nullptr, ImGuiWindowFlags_AlwaysAutoResize))
    {
        return;
    }
    ImGui::InputText("Id", m_newMaterialId, sizeof(m_newMaterialId));
    const mh::VisualStyleDesc& style = mh::visualStyleDesc(scene().visualStyle());
    int implementedCount = 0;
    const char* shaderIds[4]{};
    for (int i = 0; i < style.shaderCount && implementedCount < 4; ++i)
    {
        if (style.shaders[i].implemented && style.shaders[i].id &&
            !mh::fresnelBaseShader(style.shaders[i].id))
        {
            shaderIds[implementedCount++] = style.shaders[i].id;
        }
    }
    int shader = 0;
    if (implementedCount == 0)
    {
        ImGui::TextDisabled("No shaders for style '%s' yet.", style.displayName);
    }
    else
    {
        ImGui::Combo("Shader", &shader, shaderIds, implementedCount);
    }
    ImGui::BeginDisabled(implementedCount == 0);
    if (ImGui::Button("Create"))
    {
        const std::string id = m_newMaterialId;
        const char* shaderId = implementedCount > 0 ? shaderIds[shader] : "";
        if (!id.empty() && shaderId[0] != '\0' && !scene().hasAsset(id) &&
            scene().createMaterialAsset(id, shaderId))
        {
            if (mh::Material* material = scene().material(id))
            {
                gameObject.setMaterial(material);
                LibraryAsset asset;
                asset.id = id;
                asset.type = "material";
                asset.shader = shaderId;
                asset.name = id;
                m_library.add(std::move(asset));
            }
            ImGui::CloseCurrentPopup();
        }
        else
        {
            setStatus("Could not create material id", 2.5);
        }
    }
    ImGui::EndDisabled();
    ImGui::SameLine();
    if (ImGui::Button("Cancel"))
    {
        ImGui::CloseCurrentPopup();
    }
    ImGui::EndPopup();
}

void Editor::drawMaterialSlots(mh::Material& material, bool editTextures)
{
    const bool terrainMaterial = mh::isTerrainShaderName(material.shader());
    const mh::VisualStyleId style = scene().visualStyle();
    if (terrainMaterial)
    {
        ImGui::Text("Shader: %s", mh::visualStyleTerrainShader(style));
    }
    else
    {
        ImGui::Text("Shader: %s", material.shader().c_str());
        if (material.shader() == "gbuffer_skin")
        {
            ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));
            ImGui::TextWrapped(
                "Diffuse light on this mesh spreads a few pixels. Specular stays sharp. "
                "Save the scene before Play.");
            ImGui::PopStyleColor();
            if (ImGui::Button("Stop skin"))
            {
                material.setShader("gbuffer_disney");
                material.setCutout(false);
                syncLibraryMaterial(material);
            }
        }
        else if (material.shader() == "gbuffer_disney" && style == mh::VisualStyleId::Disney)
        {
            if (ImGui::Button("Mark as skin"))
            {
                material.setShader("gbuffer_skin");
                material.setCutout(false);
                syncLibraryMaterial(material);
                setStatus("Skin blurs only the diffuse light. Save the scene before Play.", 5.0);
            }
        }
    }
    {
        mh::vector3 albedo = material.albedoColor();
        float rgb[3] = {albedo.x, albedo.y, albedo.z};
        if (ImGui::ColorEdit3("Albedo Color", rgb))
        {
            material.setAlbedoColor({rgb[0], rgb[1], rgb[2]});
            syncLibraryMaterial(material);
        }
        if (!terrainMaterial && material.shader() != "decal")
        {
            bool transparent = material.transparent();
            if (ImGui::Checkbox("Transparent", &transparent))
            {
                material.setTransparent(transparent);
                syncLibraryMaterial(material);
            }
            if (transparent)
            {
                float opacity = material.opacity();
                if (ImGui::SliderFloat("Opacity", &opacity, 0.f, 1.f))
                {
                    material.setOpacity(opacity);
                    syncLibraryMaterial(material);
                }
                ImGui::TextDisabled(
                    "Blends this color over the picture. A texture is optional. "
                    "The solid shader, shadows, and glow stay off.");
            }
            bool cutout = material.cutout();
            if (ImGui::Checkbox("Cutout", &cutout))
            {
                material.setCutout(cutout);
                if (const char* shader = mh::storedCutoutShader(
                        material.shader().c_str(), cutout, scene().visualStyle()))
                {
                    if (material.shader() != shader)
                    {
                        material.setShader(shader);
                    }
                }
                syncLibraryMaterial(material);
            }
            if (cutout)
            {
                float cutoff = material.alphaCutoff();
                if (ImGui::SliderFloat("Alpha Cutoff", &cutoff, 0.f, 1.f))
                {
                    material.setAlphaCutoff(cutoff);
                    syncLibraryMaterial(material);
                }
            }
            bool doubleSided = material.doubleSided();
            if (ImGui::Checkbox("Double Sided", &doubleSided))
            {
                material.setDoubleSided(doubleSided);
                syncLibraryMaterial(material);
            }
        }
        mh::vector3 emissive = material.emissiveColor();
        float emissiveRgb[3] = {emissive.x, emissive.y, emissive.z};
        if (ImGui::ColorEdit3("Emissive Color", emissiveRgb))
        {
            material.setEmissiveColor({emissiveRgb[0], emissiveRgb[1], emissiveRgb[2]});
            syncLibraryMaterial(material);
        }
        float intensity = material.emissiveIntensity();
        if (ImGui::DragFloat("Emissive Intensity", &intensity, 0.05f, 0.f, 16.f))
        {
            material.setEmissiveIntensity(intensity);
            syncLibraryMaterial(material);
        }
        if (mh::fresnelBaseShader(material.shader().c_str()))
        {
            ImGui::TextDisabled(
                "Edge color for this Fresnel material. Intensity 0 leaves the surface unchanged.");
        }
        else
        {
            ImGui::TextDisabled("Self-bright for bloom; does not light other objects.");
        }
    }
    std::string shade = material.shader();
    if (const char* fresnelBase = mh::fresnelBaseShader(shade.c_str()))
    {
        shade = fresnelBase;
    }
    // The plain cutout draws with the style's cutout under Toon and Comic: show that shader's sliders.
    if (shade == "gbuffer_cutout")
    {
        shade = mh::resolveCutoutShader(shade.c_str(), true, style);
    }
    if (mh::visualStyleIsPainted(style) || shade == "gbuffer_watercolor")
    {
        float outline = material.roughness();
        if (ImGui::DragFloat("Outline", &outline, 0.01f, 0.f, 1.f))
        {
            material.setRoughness(outline);
            syncLibraryMaterial(material);
        }
    }
    else if (shade == "gbuffer_disney" || shade == "gbuffer_skin" ||
             (terrainMaterial && style == mh::VisualStyleId::Disney))
    {
        float metallic = material.metallic();
        if (ImGui::DragFloat("Metallic", &metallic, 0.01f, 0.f, 1.f))
        {
            material.setMetallic(metallic);
            syncLibraryMaterial(material);
        }
        float roughness = material.roughness();
        if (ImGui::DragFloat("Roughness", &roughness, 0.01f, 0.04f, 1.f))
        {
            material.setRoughness(roughness);
            syncLibraryMaterial(material);
        }
    }
    else if (shade == "gbuffer_toon" || shade == "gbuffer_toon_cutout" ||
             (terrainMaterial && (style == mh::VisualStyleId::Toon || style == mh::VisualStyleId::SoftToon)))
    {
        // A map in the Specular or the Cel slot replaces its value, per texel (red channel),
        // on every backend. The Toon terrain has no such slots.
        const bool specularMap = !terrainMaterial && material.metallicMap() != nullptr;
        const bool celMap = !terrainMaterial && material.roughnessMap() != nullptr;
        float specular = material.metallic();
        ImGui::BeginDisabled(specularMap);
        if (ImGui::DragFloat("Specular", &specular, 0.01f, 0.f, 1.f))
        {
            material.setMetallic(specular);
            syncLibraryMaterial(material);
        }
        ImGui::EndDisabled();
        if (specularMap && ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
        {
            ImGui::SetTooltip("The Specular map sets it, texel by texel (its red channel).");
        }
        // One value, two readings: the Toon style lights the rim of the surface by it,
        // and the Soft toon style takes it as how drawn the surface is.
        const bool softToon = style == mh::VisualStyleId::SoftToon;
        float rim = material.roughness();
        // Under Toon a Rim map leaves the value nothing to do; under Soft toon the value
        // still sets the ink line's width.
        ImGui::BeginDisabled(celMap && !softToon);
        if (ImGui::DragFloat(softToon ? "Cel" : "Rim", &rim, 0.01f, 0.f, 1.f))
        {
            material.setRoughness(rim);
            syncLibraryMaterial(material);
        }
        ImGui::EndDisabled();
        if (softToon && ImGui::IsItemHovered())
        {
            ImGui::SetTooltip(
                "0: lit like any matte surface, for ground, walls and props.\n"
                "1: two flat tones with a soft edge, a rim and an ink line, for characters.\n"
                "The line is the scene's line width times this, times Line width.%s",
                celMap ? "\nWith a Cel map the map shades the surface texel by texel; this value\n"
                         "still sets the width of the ink line, which is one per material."
                       : "");
        }
        else if (celMap && ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
        {
            ImGui::SetTooltip("The Rim map sets it, texel by texel (its red channel).");
        }
        // The material's own share of the ink line. The terrain draws no line.
        if (softToon && !terrainMaterial && shade == "gbuffer_toon")
        {
            float line = material.lineWidth();
            if (ImGui::DragFloat("Line width", &line, 0.01f, 0.f, mh::Material::kMaterialLineWidthMax, "%.2f"))
            {
                material.setLineWidth(line);
                syncLibraryMaterial(material);
            }
            if (ImGui::IsItemHovered())
            {
                ImGui::SetTooltip(
                    "This material's ink line as a share of the scene's (Scene Settings > Soft toon > Line):\n"
                    "1 the scene's, 0 none, up to 4. The line is also as wide as the Cel says.");
            }
        }
        // The face shade (FaceShade.h). Not for the terrain, which draws with its own shader.
        if (!terrainMaterial)
        {
            float face = material.faceShade();
            if (ImGui::DragFloat("Face shade", &face, 0.01f, 0.f, 1.f))
            {
                material.setFaceShade(face);
                syncLibraryMaterial(material);
            }
            if (ImGui::IsItemHovered())
            {
                ImGui::SetTooltip(
                    "How much of the surface takes the light by a simple shape instead of its own\n"
                    "normals, so a face keeps no shadow of its nose or cheeks. 0: off.\n"
                    "The Face mask texture, when there is one, says which part is the face (red).\n"
                    "From 0.5 the face casts its shadow 4 cm back along the light, so its nose and\n"
                    "cheeks do not shade it while its chin still shades the neck, and it still\n"
                    "shades the ground; hair and other things shade it as before.");
            }
            if (face > 0.f)
            {
                float flat = material.faceFlat();
                if (ImGui::DragFloat("Face flat", &flat, 0.01f, 0.f, 1.f))
                {
                    material.setFaceFlat(flat);
                    syncLibraryMaterial(material);
                }
                if (ImGui::IsItemHovered())
                {
                    ImGui::SetTooltip(
                        "0: the face is lit as a sphere round it, one clean edge between light and shade.\n"
                        "1: as a plane facing forward, the whole face one tone.");
                }
            }
        }
    }
    else if (shade == "gbuffer_comic" || shade == "gbuffer_comic_nonormal" ||
             shade == "gbuffer_comic_cutout" || shade == "gbuffer_comic_nonormal_cutout" ||
             (terrainMaterial &&
              (style == mh::VisualStyleId::Comic || style == mh::VisualStyleId::ComicNoNormal)))
    {
        float specular = material.metallic();
        if (ImGui::DragFloat("Specular", &specular, 0.01f, 0.f, 1.f))
        {
            material.setMetallic(specular);
            syncLibraryMaterial(material);
        }
        float ink = material.roughness();
        if (ImGui::DragFloat("Ink", &ink, 0.01f, 0.f, 1.f))
        {
            material.setRoughness(ink);
            syncLibraryMaterial(material);
        }
    }
    if (!editTextures)
    {
        return;
    }
    const mh::VisualStyleShader* desc = mh::visualStyleShader(material.shader());
    if (mh::visualStyleIsPainted(scene().visualStyle()))
    {
        desc = mh::visualStyleShader("gbuffer_watercolor");
    }
    else if (scene().visualStyle() == mh::VisualStyleId::SoftToon && desc)
    {
        // The Toon shaders are Soft toon's too, where the roughness map is the Cel: take
        // that style's own entry for its labels (visualStyleShader finds Toon's first).
        const mh::VisualStyleDesc& softToon = mh::visualStyleDesc(mh::VisualStyleId::SoftToon);
        for (int i = 0; i < softToon.shaderCount; ++i)
        {
            if (softToon.shaders[i].id && material.shader() == softToon.shaders[i].id)
            {
                desc = &softToon.shaders[i];
            }
        }
    }
    const mh::VisualStyleSlot terrainSlots[] = {
        {"albedo", "Layer 0 grass"},
        {"normal", "Layer 1 dirt"},
        {"metallic", "Layer 2 rock"},
        {"roughness", "Layer 3 snow"},
    };
    if (terrainMaterial)
    {
        if (style == mh::VisualStyleId::Default)
        {
            ImGui::TextDisabled("Layer slots are albedos. Default keeps flat g-buffer channels.");
        }
        else
        {
            ImGui::TextDisabled(
                "Layer slots are albedos. Metallic and roughness feed this style's g-buffer channels.");
        }
    }
    const mh::VisualStyleSlot fallbackSlots[] = {{"albedo", "Albedo"}, {"normal", "Normal"}};
    const mh::VisualStyleSlot* slots = fallbackSlots;
    int slotCount = 2;
    if (terrainMaterial)
    {
        slots = terrainSlots;
        slotCount = 4;
    }
    else if (desc && desc->slotCount > 0)
    {
        slots = desc->slots;
        slotCount = desc->slotCount;
    }
    const auto contentDir = scene().sourcePath().parent_path();
    for (int slotIndex = 0; slotIndex < slotCount; ++slotIndex)
    {
        const char* slot = slots[slotIndex].name;
        if (!slot)
        {
            continue;
        }
        ImGui::PushID(slot);
        const std::string current = scene().materialTextureFile(&material, slot);
        const char* preview = current.empty() ? "(none)" : current.c_str();
        const char* label = slots[slotIndex].label ? slots[slotIndex].label : slotLabel(slot);
        if (ImGui::BeginCombo(label, preview))
        {
            if (ImGui::Selectable("(none)", current.empty()))
            {
                scene().clearMaterialTexture(&material, slot, renderer());
                syncLibraryMaterial(material);
                forgetMaterialSlotSource(m_library, scene().idOf(&material), slot);
            }
            std::error_code ec;
            if (std::filesystem::exists(contentDir, ec))
            {
                for (const auto& entry : std::filesystem::recursive_directory_iterator(contentDir, ec))
                {
                    const std::string name = projectImageRelative(contentDir, entry.path());
                    if (name.empty())
                    {
                        continue;
                    }
                    const bool selected = (name == current);
                    if (ImGui::Selectable(name.c_str(), selected))
                    {
                        if (scene().setMaterialTexture(&material, slot, name, renderer()))
                        {
                            syncLibraryMaterial(material);
                            forgetMaterialSlotSource(m_library, scene().idOf(&material), slot);
                        }
                        else
                        {
                            setStatus("Failed to load " + name, 2.5);
                        }
                    }
                    if (selected)
                    {
                        ImGui::SetItemDefaultFocus();
                    }
                }
            }
            ImGui::EndCombo();
        }
        ImGui::SameLine();
        if (ImGui::Button("Import..."))
        {
            const mh::ColorSpace space = colorSpaceForTextureSlot(slot);
            const bool convertDx = (std::strcmp(slot, "normal") == 0) && m_importDirectXNormal;
            std::filesystem::path relative;
            std::string sourceRel;
            if (importTextureToContent(relative, sourceRel, space, convertDx))
            {
                const std::string name = genericUtf8Path(relative);
                if (scene().setMaterialTexture(&material, slot, name, renderer()))
                {
                    syncLibraryMaterial(material);
                    if (LibraryAsset* asset = m_library.findOfType(scene().idOf(&material), "material"))
                    {
                        if (!sourceRel.empty())
                        {
                            asset->textureSources[slot] = sourceRel;
                        }
                        asset->textureColorSpaces[slot] = colorSpaceJsonId(space);
                        if (convertDx)
                        {
                            asset->textureDirectX[slot] = true;
                        }
                        else
                        {
                            asset->textureDirectX.erase(slot);
                        }
                        m_library.save();
                    }
                }
                else
                {
                    setStatus("Failed to load texture", 2.5);
                }
            }
        }
        if (LibraryAsset* libMaterial = m_library.findOfType(scene().idOf(&material), "material"))
        {
            const auto sourceIt = libMaterial->textureSources.find(slot);
            if (sourceIt != libMaterial->textureSources.end() && !sourceIt->second.empty())
            {
                ImGui::SameLine();
                if (ImGui::Button("Reimport"))
                {
                    reimportMaterialSlot(material, slot);
                }
            }
        }
        if (std::strcmp(slot, "normal") == 0)
        {
            ImGui::TextDisabled("Linear tangent-space map, not sRGB.");
            ImGui::Checkbox("DirectX (convert to OpenGL)", &m_importDirectXNormal);
        }
        ImGui::PopID();
    }
}

std::string Editor::uniqueMaterialId(std::string stem)
{
    std::string id = m_library.uniqueId(std::move(stem));
    if (!scene().hasAsset(id))
    {
        return id;
    }
    for (int i = 2; i < 10000; ++i)
    {
        const std::string candidate = m_library.uniqueId(id + "_" + std::to_string(i));
        if (!scene().hasAsset(candidate))
        {
            return candidate;
        }
    }
    return id + "_x";
}

bool Editor::importTextureToContent(
    std::filesystem::path& cookedRelative,
    std::string& sourceRelative,
    mh::ColorSpace colorSpace,
    bool convertDirectXNormal)
{
    cookedRelative.clear();
    sourceRelative.clear();
    std::filesystem::path source;
    if (!openImageFileDialog(source))
    {
        return false;
    }
    if (!isImageFile(source))
    {
        mh::logError("Rejected non-image texture import: %s", pathToUtf8(source).c_str());
        setStatus("Failed to import texture", 3.0);
        return false;
    }
    const auto contentDir = scene().sourcePath().parent_path();
    if (contentDir.empty())
    {
        setStatus("Failed to import texture", 3.0);
        return false;
    }
    std::string error;
    if (!archiveProjectSource(contentDir, source, source.filename(), sourceRelative, error))
    {
        mh::logError("%s", error.c_str());
        setStatus(error.empty() ? "Failed to import texture" : error, 4.0);
        return false;
    }
    const std::filesystem::path dest = uniqueCookedPng(contentDir, pathToUtf8(source.stem()), m_library);
    if (dest.empty() || !cookImageFile(source, dest, colorSpace, convertDirectXNormal, error))
    {
        mh::logError("%s", error.c_str());
        setStatus(error.empty() ? "Failed to import texture" : error, 4.0);
        return false;
    }
    std::error_code relEc;
    const std::filesystem::path relative = std::filesystem::relative(dest, contentDir, relEc);
    cookedRelative = (!relEc && !relative.empty()) ? relative : dest.filename();
    return true;
}

std::string Editor::registerCookedTexture(
    const std::filesystem::path& cookedRelative,
    const std::string& sourceRelative,
    mh::ColorSpace colorSpace,
    bool convertDirectXNormal)
{
    const std::string file = genericUtf8Path(cookedRelative);
    if (file.empty())
    {
        return {};
    }
    for (const auto& existing : m_library.assets())
    {
        if (existing.type == "texture" && existing.file == file)
        {
            return existing.id;
        }
    }
    LibraryAsset asset;
    asset.id = m_library.uniqueId(pathToUtf8(cookedRelative.stem()));
    asset.type = "texture";
    asset.file = file;
    asset.name = asset.id;
    asset.source = sourceRelative;
    asset.colorSpace = colorSpaceJsonId(colorSpace);
    asset.directXNormal = convertDirectXNormal;
    const std::string id = asset.id;
    if (!m_library.add(std::move(asset)))
    {
        setStatus("Failed to update project.json", 4.0);
        return {};
    }
    return id;
}

void Editor::syncLibraryMaterial(const mh::Material& material)
{
    const std::string id = scene().idOf(&material);
    if (id.empty())
    {
        return;
    }
    LibraryAsset* asset = m_library.findOfType(id, "material");
    if (!asset)
    {
        return;
    }
    asset->shader = material.shader();
    asset->metallic = material.metallic();
    asset->roughness = material.roughness();
    asset->albedoColor[0] = material.albedoColor().x;
    asset->albedoColor[1] = material.albedoColor().y;
    asset->albedoColor[2] = material.albedoColor().z;
    asset->emissiveColor[0] = material.emissiveColor().x;
    asset->emissiveColor[1] = material.emissiveColor().y;
    asset->emissiveColor[2] = material.emissiveColor().z;
    asset->emissiveIntensity = material.emissiveIntensity();
    asset->transparent = material.transparent();
    asset->opacity = material.opacity();
    asset->cutout = material.cutout();
    asset->alphaCutoff = material.alphaCutoff();
    asset->doubleSided = material.doubleSided();
    asset->faceShade = material.faceShade();
    asset->faceFlat = material.faceFlat();
    asset->lineWidth = material.lineWidth();
    asset->textures.clear();
    const mh::VisualStyleShader* desc = mh::visualStyleShader(material.shader());
    const mh::VisualStyleSlot terrainSlots[] = {
        {"albedo", "Layer 0 grass"},
        {"normal", "Layer 1 dirt"},
        {"metallic", "Layer 2 rock"},
        {"roughness", "Layer 3 snow"},
    };
    const mh::VisualStyleSlot fallbackSlots[] = {{"albedo", "Albedo"}, {"normal", "Normal"}};
    const mh::VisualStyleSlot* slots = fallbackSlots;
    int slotCount = 2;
    if (mh::isTerrainShaderName(material.shader()))
    {
        slots = terrainSlots;
        slotCount = 4;
    }
    else if (desc && desc->slotCount > 0)
    {
        slots = desc->slots;
        slotCount = desc->slotCount;
    }
    for (int i = 0; i < slotCount; ++i)
    {
        const char* slot = slots[i].name;
        if (!slot)
        {
            continue;
        }
        const std::string file = scene().materialTextureFile(&material, slot);
        if (!file.empty())
        {
            asset->textures[slot] = file;
        }
    }
    m_library.save();
}

