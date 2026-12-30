#include "Editor.h"
#include "EditorDetail.h"
#include "EditorRemoteDebug.h"

#include "BehaviourModule.h"
#include "BlendImport.h"
#include "GameBuild.h"
#include "ImageCook.h"
#include "NativeDialog.h"
#include "PrimitiveMesh.h"
#include "ProjectFolder.h"
#include "UiAtlasPack.h"

#include "MostlyHarmless/AnimationClip.h"
#include "MostlyHarmless/Joint.h"
#include "MostlyHarmless/Animator.h"
#include "MostlyHarmless/Asset.h"
#include "MostlyHarmless/Camera.h"
#include "MostlyHarmless/CharacterController.h"
#include "MostlyHarmless/Collider.h"
#include "MostlyHarmless/Navigation.h"
#include "MostlyHarmless/DungeonBuilder.h"
#include "MostlyHarmless/CityBuilder.h"
#include "MostlyHarmless/ReactiveFog.h"
#include "MostlyHarmless/LiquidSurface.h"
#include "MostlyHarmless/LiquidVolume.h"
#include "MostlyHarmless/Swarm.h"
#include "MostlyHarmless/Layer.h"
#include "MostlyHarmless/Config.h"
#include "MostlyHarmless/GameObject.h"
#include "MostlyHarmless/VirtualGeometry.h"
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

void Editor::drawViewport()
{
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0.f, 0.f));
    ImGui::Begin("Viewport");
    drawPrefabEditBanner();
    drawPrefabEditDiscardPopup();
    drawPrefabEditScenePromptPopup();

    const ImVec2 avail = ImGui::GetContentRegionAvail();
    if (avail.x > 1.f && avail.y > 1.f)
    {
        m_viewportWidth = avail.x;
        m_viewportHeight = avail.y;
    }

    const ImVec2 contentMin = ImGui::GetCursorScreenPos();
    const ImVec2 contentMax(contentMin.x + avail.x, contentMin.y + avail.y);
    // Set again by updateTilemapPaint when the pointer has a tile map to paint, and by
    // updateTerrainBrush when it has a terrain to work on.
    m_tilemapPaintHot = false;
    m_terrainBrushHot = false;
    const std::uint64_t texture = renderer().compositeTextureHandle();
    // AddImage is not an ImGui item. Image()/InvisibleButton would block ImGuizmo drags.
    if (texture != 0 && avail.x > 1.f && avail.y > 1.f)
    {
        ImGui::GetWindowDrawList()->AddImage(
            static_cast<ImTextureID>(texture),
            contentMin,
            contentMax,
            ImVec2(0.f, 1.f),
            ImVec2(1.f, 0.f));
        if (remoteDebugShowsGameScene())
        {
            g_colliderHandleHot = false;
            ImGui::GetWindowDrawList()->AddText(
                ImVec2(contentMin.x + 8.f, contentMin.y + 8.f),
                IM_COL32(230, 230, 230, 220),
                "Viewport is the open scene");
        }
        else
        {
            drawGrid2d(contentMin, avail);
            if (m_showPhysicsWires)
            {
                drawPhysicsWireframes(contentMin, avail);
            }
            // Under the helper icons so the speaker glyph stays readable at the center.
            drawSoundGizmo(contentMin, avail);
            if (m_showHelperIcons)
            {
                drawHelperIcons(contentMin, avail);
            }
            drawParticleEmitterGizmo(contentMin, avail);
            drawLineRendererGizmo(contentMin, avail);
            drawReactiveFogGizmo(contentMin, avail);
            drawSwarmGizmo(contentMin, avail);
            drawLiquidGizmo(contentMin, avail);
            drawLightGizmo(contentMin, avail);
            drawCameraGizmo(contentMin, avail);
            drawColliderFacingGizmo(contentMin, avail);
            updateColliderHandles(contentMin, avail);
            drawGizmo(contentMin, avail);
            drawColliderHandles(contentMin, avail);
            updateTilemapPaint(contentMin, avail);
            updateTerrainBrush(contentMin, avail);
        }
        const mh::FrameStats& stats = renderer().lastFrameStats();
        char cullLine[96];
        std::snprintf(
            cullLine,
            sizeof(cullLine),
            "opaque %u   frustum %u   occluded %u",
            stats.drawsOpaque,
            stats.culledFrustum,
            stats.culledOcclusion);
        ImGui::GetWindowDrawList()->AddText(
            ImVec2(contentMin.x + 8.f, contentMax.y - 22.f),
            IM_COL32(230, 230, 230, 220),
            cullLine);
        // The virtual geometry of the view, while there is any: what compute drew, what
        // went to the rasterizer, what was behind something, and the pages on the GPU.
        const mh::VirtualGeometryStats virtualStats = scene().virtualGeometryStats();
        if (virtualStats.instances > 0)
        {
            char virtualLine[160];
            std::snprintf(
                virtualLine,
                sizeof(virtualLine),
                "virtual %u   clusters %u + %u   hidden %u   pages %u / %u   %.1f MB",
                virtualStats.instances,
                virtualStats.visibleClusters,
                virtualStats.hardwareClusters,
                virtualStats.hiddenClusters,
                virtualStats.pagesHere,
                virtualStats.pages,
                static_cast<double>(virtualStats.pageBytes) / (1024.0 * 1024.0));
            ImGui::GetWindowDrawList()->AddText(
                ImVec2(contentMin.x + 8.f, contentMax.y - 40.f),
                IM_COL32(230, 230, 230, 220),
                virtualLine);
        }
    }
    else
    {
        g_colliderHandleHot = false;
    }
    m_viewportHovered = ImGui::IsWindowHovered() && ImGui::IsMouseHoveringRect(contentMin, contentMax);
    if (m_viewportHovered &&
        ImGui::IsMouseClicked(ImGuiMouseButton_Left) &&
        !g_colliderHandleHot &&
        !m_tilemapPaintHot &&
        !m_terrainBrushHot &&
        !ImGuizmo::IsUsingAny() &&
        !ImGuizmo::IsOver())
    {
        pickViewport(contentMin, avail);
    }

    // Prefab DnD onto Viewport (InvisibleButton only while dragging MH_PREFAB).
    {
        const ImGuiPayload* hovering = ImGui::GetDragDropPayload();
        if (hovering && hovering->IsDataType("MH_PREFAB") && hovering->DataSize > 0 &&
            avail.x > 1.f && avail.y > 1.f)
        {
            ImGui::SetCursorScreenPos(contentMin);
            ImGui::InvisibleButton("##viewport_prefab_drop", avail);
            if (ImGui::BeginDragDropTarget())
            {
                // Accept only when peek says World (no green flash for UI prefabs).
                if (prefabDropKindMatches(hovering, false))
                {
                    if (const ImGuiPayload* payload = ImGui::AcceptDragDropPayload("MH_PREFAB"))
                    {
                        if (payload->IsDelivery() && payload->DataSize > 0)
                        {
                            const char* prefabId = static_cast<const char*>(payload->Data);
                            // Ray vs y=0 ground; fall back to orbit target.
                            mh::vector3 dropPos = m_target;
                            const ImVec2 mouse = ImGui::GetIO().MousePos;
                            const float ndcX = ((mouse.x - contentMin.x) / avail.x) * 2.f - 1.f;
                            const float ndcY = 1.f - ((mouse.y - contentMin.y) / avail.y) * 2.f;
                            const float aspect = avail.y > 0.f ? avail.x / avail.y : 1.f;
                            const mh::Matrix4 view =
                                mh::Matrix4::lookAt(editorEye(), m_target, {0.f, 1.f, 0.f});
                            const mh::Matrix4 projection =
                                editorProjection(aspect);
                            const mh::Matrix4 invViewProj = (projection * view).inverse();
                            const mh::vector3 nearPoint = unproject(invViewProj, ndcX, ndcY, -1.f);
                            const mh::vector3 farPoint = unproject(invViewProj, ndcX, ndcY, 1.f);
                            mh::vector3 dir = farPoint - nearPoint;
                            if (m_view2d)
                            {
                                // The 2D view sees the ground edge on: what is dropped lands on
                                // the XY plane, under the pointer.
                                if (std::fabs(dir.z) > 1.0e-6f)
                                {
                                    dropPos = nearPoint + dir * (-nearPoint.z / dir.z);
                                }
                                if (m_snap2d)
                                {
                                    dropPos.x = snapToGrid2d(dropPos.x);
                                    dropPos.y = snapToGrid2d(dropPos.y);
                                }
                            }
                            else if (dir.lengthSquared() > 1.0e-12f)
                            {
                                dir = dir.normalized();
                                const mh::vector3 eye = editorEye();
                                if (std::fabs(dir.y) > 1.0e-6f)
                                {
                                    const float t = -eye.y / dir.y;
                                    if (t > m_near && t < m_far)
                                    {
                                        dropPos = eye + dir * t;
                                    }
                                }
                            }
                            tryDropPrefab(prefabId, false, &scene().root(), &dropPos, -1);
                        }
                    }
                }
                ImGui::EndDragDropTarget();
            }
        }
    }

    const char* opName = "Move";
    if (m_gizmoOp == GizmoOp::Rotate)
    {
        opName = "Rotate";
    }
    else if (m_gizmoOp == GizmoOp::Scale)
    {
        opName = "Scale";
    }
    char status[128];
    std::snprintf(
        status,
        sizeof(status),
        m_view2d ? "%s  %.0f fps   %s (%s)   W/E/R  X local   2D: RMB pan, wheel zoom"
                 : "%s  %.0f fps   %s (%s)   W/E/R  X local   RMB orbit",
        renderer().name(),
        ImGui::GetIO().Framerate,
        opName,
        m_gizmoLocal ? "local" : "world");
    ImVec2 textPos = contentMin;
    textPos.x += 8.f;
    textPos.y += 8.f;
    ImGui::GetWindowDrawList()->AddText(textPos, IM_COL32(220, 220, 220, 200), status);
    if (!m_saveStatus.empty() && ImGui::GetTime() < m_saveStatusUntil)
    {
        ImVec2 savePos = textPos;
        savePos.y += 16.f;
        ImGui::GetWindowDrawList()->AddText(savePos, IM_COL32(180, 220, 140, 255), m_saveStatus.c_str());
    }
    if (!m_mcpStartError.empty())
    {
        // Until it listens or is stopped by hand: an agent does not reach this editor.
        ImVec2 mcpPos = textPos;
        mcpPos.y += 32.f;
        const std::string notice = "MCP is not listening: " + m_mcpStartError + "  (Project Settings > MCP)";
        ImGui::GetWindowDrawList()->AddText(mcpPos, IM_COL32(237, 194, 97, 255), notice.c_str());
    }

    ImGui::End();
    ImGui::PopStyleVar();
}

void Editor::drawPhysicsWireframes(const ImVec2& origin, const ImVec2& size)
{
    if (size.x < 8.f || size.y < 8.f)
    {
        return;
    }

    const mh::Collider* highlightCollider = nullptr;
    const mh::CharacterController* highlightCharacter = nullptr;
    if (m_selected)
    {
        for (const auto& object : m_selected->objects())
        {
            if (!object)
            {
                continue;
            }
            if (!highlightCollider)
            {
                highlightCollider = object->asCollider();
            }
            if (!highlightCharacter)
            {
                highlightCharacter = object->asCharacterController();
            }
        }
    }

    const float aspect = size.y > 0.f ? size.x / size.y : 1.f;
    const mh::Matrix4 view = mh::Matrix4::lookAt(editorEye(), m_target, {0.f, 1.f, 0.f});
    const mh::Matrix4 projection = editorProjection(aspect);
    const mh::Matrix4 viewProj = projection * view;
    scene().physics().gatherDebugLines(editorEye(), highlightCollider, highlightCharacter);

    const float minX = origin.x;
    const float maxX = origin.x + size.x;
    const float minY = origin.y;
    const float maxY = origin.y + size.y;
    ImDrawList* drawList = ImGui::GetWindowDrawList();
    // The colliders' wires, and for the selected node what its Navigation measured and
    // what its DungeonBuilder planned.
    std::vector<mh::DebugLine> lines = scene().physics().debugLines();
    if (m_selected)
    {
        for (const auto& object : m_selected->objects())
        {
            if (const mh::Navigation* navigation = object ? object->asNavigation() : nullptr)
            {
                const mh::Matrix4& world = m_selected->worldMatrix();
                const mh::vector3 centre{world.m[12], world.m[13], world.m[14]};
                const float halfX = navigation->size().x * 0.5f;
                const float halfZ = navigation->size().y * 0.5f;
                const mh::vector3 area{0.9f, 0.8f, 0.2f};
                // Worked out as the grid has it, and put in the world at the end: on the XY
                // plane the two are not the same (Navigation::toWorld).
                const std::size_t firstNavLine = lines.size();
                const mh::vector3 middle = navigation->toGrid(centre);
                const mh::vector3 corners[4] = {
                    {middle.x - halfX, middle.y, middle.z - halfZ},
                    {middle.x + halfX, middle.y, middle.z - halfZ},
                    {middle.x + halfX, middle.y, middle.z + halfZ},
                    {middle.x - halfX, middle.y, middle.z + halfZ}};
                for (int i = 0; i < 4; ++i)
                {
                    lines.push_back({corners[i], corners[(i + 1) & 3], area, false});
                }
                // The edge of the walkable floor: every side of a walkable cell that a cell
                // it cannot step to is on. Capped: a huge grid would be all lines.
                const mh::NavGrid& grid = navigation->grid();
                const mh::vector3 edge{0.2f, 0.9f, 0.5f};
                const float size = grid.cellSize();
                const float lift = 0.05f;
                std::size_t drawn = 0;
                for (int z = 0; z < grid.rows() && drawn < 20000; ++z)
                {
                    for (int x = 0; x < grid.cols() && drawn < 20000; ++x)
                    {
                        if (!grid.walkable(x, z))
                        {
                            continue;
                        }
                        const float y = grid.floorY(x, z) + lift;
                        const float x0 = grid.origin().x + static_cast<float>(x) * size;
                        const float z0 = grid.origin().z + static_cast<float>(z) * size;
                        const auto closed = [&](int nx, int nz) {
                            return !grid.walkable(nx, nz) ||
                                   std::fabs(grid.floorY(nx, nz) - grid.floorY(x, z)) > grid.stepHeight();
                        };
                        if (closed(x - 1, z))
                        {
                            lines.push_back({{x0, y, z0}, {x0, y, z0 + size}, edge, false});
                            ++drawn;
                        }
                        if (closed(x + 1, z))
                        {
                            lines.push_back({{x0 + size, y, z0}, {x0 + size, y, z0 + size}, edge, false});
                            ++drawn;
                        }
                        if (closed(x, z - 1))
                        {
                            lines.push_back({{x0, y, z0}, {x0 + size, y, z0}, edge, false});
                            ++drawn;
                        }
                        if (closed(x, z + 1))
                        {
                            lines.push_back({{x0, y, z0 + size}, {x0 + size, y, z0 + size}, edge, false});
                            ++drawn;
                        }
                    }
                }
                if (navigation->usesMesh())
                {
                    // The mesh's polygons, and brighter the edge of the floor. Capped as the grid is.
                    std::vector<mh::vector3> inner;
                    std::vector<mh::vector3> outer;
                    navigation->mesh().outline(inner, &outer);
                    const mh::vector3 shared{0.15f, 0.5f, 0.35f};
                    const mh::vector3 up{0.f, lift, 0.f};
                    for (std::size_t k = 0; k + 1 < outer.size() && k < 40000; k += 2)
                    {
                        lines.push_back({outer[k] + up, outer[k + 1] + up, edge, false});
                    }
                    for (std::size_t k = 0; k + 1 < inner.size() && k < 40000; k += 2)
                    {
                        lines.push_back({inner[k] + up, inner[k + 1] + up, shared, false});
                    }
                }
                for (std::size_t i = firstNavLine; i < lines.size(); ++i)
                {
                    lines[i].a = navigation->toWorld(lines[i].a);
                    lines[i].b = navigation->toWorld(lines[i].b);
                }
            }
            if (const mh::CityBuilder* city = object ? object->asCityBuilder() : nullptr)
            {
                // Where it builds: the outline of its grid, and what it planned last (the
                // roads' cells and each building's footprint).
                const mh::Matrix4& world = m_selected->worldMatrix();
                const auto place = [&](float x, float z) {
                    const mh::vector3 local = city->cellPlace(x, z);
                    return mh::vector3{
                        world.m[0] * local.x + world.m[8] * local.z + world.m[12],
                        world.m[1] * local.x + world.m[9] * local.z + world.m[13] + 0.05f,
                        world.m[2] * local.x + world.m[10] * local.z + world.m[14]};
                };
                const auto box = [&](float x0, float z0, float x1, float z1, const mh::vector3& color) {
                    const mh::vector3 corners[4] = {place(x0, z0), place(x1, z0), place(x1, z1), place(x0, z1)};
                    for (int i = 0; i < 4; ++i)
                    {
                        lines.push_back({corners[i], corners[(i + 1) & 3], color, false});
                    }
                };
                box(0.f, 0.f, static_cast<float>(city->gridWidth()), static_cast<float>(city->gridDepth()), {1.f, 0.85f, 0.2f});
                // Each district's spot, a cross, and how far it reaches, a ring.
                for (const mh::CityDistrictEntry& district : city->districts())
                {
                    const mh::vector3 color{1.f, 0.4f, 0.9f};
                    const float cell = city->cellSize();
                    const float cx = district.x / cell + static_cast<float>(city->gridWidth()) * 0.5f;
                    const float cz = district.z / cell + static_cast<float>(city->gridDepth()) * 0.5f;
                    lines.push_back({place(cx - 0.5f, cz), place(cx + 0.5f, cz), color, false});
                    lines.push_back({place(cx, cz - 0.5f), place(cx, cz + 0.5f), color, false});
                    const float reach = district.radius / cell;
                    for (int i = 0; reach > 0.f && i < 48; ++i)
                    {
                        const float a = static_cast<float>(i) * (6.2831853f / 48.f);
                        const float b = static_cast<float>(i + 1) * (6.2831853f / 48.f);
                        lines.push_back({place(cx + std::cos(a) * reach, cz + std::sin(a) * reach),
                                         place(cx + std::cos(b) * reach, cz + std::sin(b) * reach), color, false});
                    }
                }
                const mh::CityPlan& plan = city->plan();
                if (plan.width == city->gridWidth() && plan.depth == city->gridDepth())
                {
                    for (const mh::CityLot& lot : plan.lots)
                    {
                        const float inset = 0.08f;
                        box(static_cast<float>(lot.x) + inset, static_cast<float>(lot.z) + inset,
                            static_cast<float>(lot.x + lot.width) - inset, static_cast<float>(lot.z + lot.depth) - inset,
                            lot.park ? mh::vector3{0.3f, 0.9f, 0.4f} : mh::vector3{0.4f, 0.7f, 1.f});
                    }
                    for (const mh::CityBlock& block : plan.blocks)
                    {
                        box(static_cast<float>(block.x), static_cast<float>(block.z), static_cast<float>(block.x + block.width),
                            static_cast<float>(block.z + block.depth), {0.55f, 0.55f, 0.55f});
                    }
                }
            }
            if (const mh::DungeonBuilder* builder = object ? object->asDungeonBuilder() : nullptr)
            {
                // Each room's cells as a rectangle on the floor: the start green, the end red.
                // The Tiles model has them on its tilemap's XY plane, a tile a cell.
                const mh::Tilemap* tiles = builder->onTilemap() ? builder->tilemap() : nullptr;
                if (builder->onTilemap() && (!tiles || !tiles->node()))
                {
                    continue;
                }
                const mh::Matrix4& world = tiles ? tiles->node()->worldMatrix() : m_selected->worldMatrix();
                const float cell = tiles ? tiles->tileSize() : builder->cellSize();
                const auto place = [&](float x, float z) {
                    if (tiles)
                    {
                        return mh::vector3{
                            world.m[0] * x + world.m[4] * z + world.m[12],
                            world.m[1] * x + world.m[5] * z + world.m[13],
                            world.m[2] * x + world.m[6] * z + world.m[14] + 0.05f};
                    }
                    return mh::vector3{
                        world.m[0] * x + world.m[8] * z + world.m[12],
                        world.m[1] * x + world.m[9] * z + world.m[13] + 0.05f,
                        world.m[2] * x + world.m[10] * z + world.m[14]};
                };
                for (const mh::DungeonRoom& room : builder->plan().rooms)
                {
                    const mh::vector3 color = room.role == mh::DungeonRole::Start
                                                  ? mh::vector3{0.3f, 1.f, 0.3f}
                                                  : (room.role == mh::DungeonRole::End ? mh::vector3{1.f, 0.3f, 0.3f}
                                                                                       : mh::vector3{0.4f, 0.7f, 1.f});
                    const float x0 = static_cast<float>(room.x) * cell;
                    const float z0 = static_cast<float>(room.z) * cell;
                    const float x1 = x0 + static_cast<float>(room.width) * cell;
                    const float z1 = z0 + static_cast<float>(room.depth) * cell;
                    const mh::vector3 corners[4] = {place(x0, z0), place(x1, z0), place(x1, z1), place(x0, z1)};
                    for (int i = 0; i < 4; ++i)
                    {
                        lines.push_back({corners[i], corners[(i + 1) & 3], color, false});
                    }
                }
            }
        }
    }
    for (const mh::DebugLine& line : lines)
    {
        const mh::vector3 points[2] = {line.a, line.b};
        float clip[2][4];
        bool inFront = true;
        for (int i = 0; i < 2; ++i)
        {
            const mh::vector3& p = points[i];
            clip[i][0] = viewProj.m[0] * p.x + viewProj.m[4] * p.y + viewProj.m[8] * p.z + viewProj.m[12];
            clip[i][1] = viewProj.m[1] * p.x + viewProj.m[5] * p.y + viewProj.m[9] * p.z + viewProj.m[13];
            clip[i][2] = viewProj.m[2] * p.x + viewProj.m[6] * p.y + viewProj.m[10] * p.z + viewProj.m[14];
            clip[i][3] = viewProj.m[3] * p.x + viewProj.m[7] * p.y + viewProj.m[11] * p.z + viewProj.m[15];
            if (clip[i][3] <= 0.f)
            {
                inFront = false;
            }
        }
        if (!inFront)
        {
            continue;
        }

        ImVec2 screen[2];
        for (int i = 0; i < 2; ++i)
        {
            const float invW = 1.f / clip[i][3];
            const float ndcX = clip[i][0] * invW;
            const float ndcY = clip[i][1] * invW;
            screen[i].x = origin.x + (ndcX + 1.f) * 0.5f * size.x;
            screen[i].y = origin.y + (1.f - ndcY) * 0.5f * size.y;
        }
        if ((screen[0].x < minX && screen[1].x < minX) ||
            (screen[0].x > maxX && screen[1].x > maxX) ||
            (screen[0].y < minY && screen[1].y < minY) ||
            (screen[0].y > maxY && screen[1].y > maxY))
        {
            continue;
        }
        drawList->AddLine(
            screen[0],
            screen[1],
            IM_COL32(
                static_cast<int>(line.color.x * 255.f),
                static_cast<int>(line.color.y * 255.f),
                static_cast<int>(line.color.z * 255.f),
                255),
            line.highlight ? 2.5f : 1.f);
    }
}


void Editor::drawHelperIcons(const ImVec2& origin, const ImVec2& size)
{
    if (size.x < 8.f || size.y < 8.f)
    {
        return;
    }

    const float aspect = size.y > 0.f ? size.x / size.y : 1.f;
    const mh::Matrix4 view = mh::Matrix4::lookAt(editorEye(), m_target, {0.f, 1.f, 0.f});
    const mh::Matrix4 projection = editorProjection(aspect);
    const mh::Matrix4 viewProj = projection * view;
    const float radius = helperIconRadiusPx();
    const float minX = origin.x - radius;
    const float maxX = origin.x + size.x + radius;
    const float minY = origin.y - radius;
    const float maxY = origin.y + size.y + radius;
    ImDrawList* drawList = ImGui::GetWindowDrawList();

    struct IconDraw
    {
        ImVec2 screen{};
        float clipW = 0.f;
        HelperIconKind kind = HelperIconKind::None;
        bool selected = false;
    };

    std::vector<mh::Node*> helpers;
    collectHelperIconNodes(scene().root(), helpers);
    std::vector<IconDraw> icons;
    icons.reserve(helpers.size());
    for (mh::Node* node : helpers)
    {
        if (!node)
        {
            continue;
        }
        const HelperIconKind kind = helperIconKindForNode(*node);
        if (kind == HelperIconKind::None)
        {
            continue;
        }
        const mh::Matrix4& world = node->worldMatrix();
        const mh::vector3 worldPos{world.m[12], world.m[13], world.m[14]};
        ImVec2 screen{};
        float clipW = 0.f;
        if (!projectWorldToViewport(viewProj, worldPos, origin, size, screen, &clipW))
        {
            continue;
        }
        if (screen.x < minX || screen.x > maxX || screen.y < minY || screen.y > maxY)
        {
            continue;
        }

        icons.push_back(IconDraw{screen, clipW, kind, node == m_selected});
    }

    // Far first so nearer icons paint on top and match pick (min clipW).
    std::sort(icons.begin(), icons.end(), [](const IconDraw& a, const IconDraw& b) {
        return a.clipW > b.clipW;
    });

    ensureHelperIconTextures();
    for (const IconDraw& icon : icons)
    {
        const ImU32 ring = helperIconRing(icon.selected);
        const float ringWidth = icon.selected ? 2.5f : 1.5f;
        const int texIndex = helperIconTextureIndex(icon.kind);
        const GLuint tex = texIndex >= 0 ? g_helperIconTex[texIndex] : 0;
        if (tex != 0)
        {
            drawList->AddCircleFilled(icon.screen, radius, IM_COL32(16, 18, 22, 180), 20);
            drawList->AddImage(
                static_cast<ImTextureID>(tex),
                ImVec2(icon.screen.x - radius, icon.screen.y - radius),
                ImVec2(icon.screen.x + radius, icon.screen.y + radius),
                ImVec2(0.f, 0.f),
                ImVec2(1.f, 1.f),
                helperIconTint(icon.kind, icon.selected));
        }
        else
        {
            drawList->AddCircleFilled(icon.screen, radius, helperIconFill(icon.kind, icon.selected), 20);
            const char* letter = helperIconLetter(icon.kind);
            const ImVec2 textSize = ImGui::CalcTextSize(letter);
            const ImVec2 textPos(icon.screen.x - textSize.x * 0.5f, icon.screen.y - textSize.y * 0.5f);
            drawList->AddText(textPos, IM_COL32(15, 15, 15, 255), letter);
        }
        drawList->AddCircle(icon.screen, radius, ring, 20, ringWidth);
    }
}

void Editor::drawLightGizmo(const ImVec2& origin, const ImVec2& size)
{
    if (!m_selected || size.x < 8.f || size.y < 8.f)
    {
        return;
    }

    const mh::Light* light = nullptr;
    for (const auto& object : m_selected->objects())
    {
        if (object && object->asLight())
        {
            light = object->asLight();
            break;
        }
    }
    if (!light)
    {
        return;
    }

    constexpr float kPi = 3.14159265358979323846f;
    constexpr float kEps = 1.0e-6f;

    const float aspect = size.y > 0.f ? size.x / size.y : 1.f;
    const mh::Matrix4 view = mh::Matrix4::lookAt(editorEye(), m_target, {0.f, 1.f, 0.f});
    const mh::Matrix4 projection = editorProjection(aspect);
    const mh::Matrix4 viewProj = projection * view;
    const mh::Matrix4& world = m_selected->worldMatrix();
    const mh::vector3 originW{world.m[12], world.m[13], world.m[14]};
    // Engine light forward is local -Z (Scene::collectLights).
    mh::vector3 forward{-world.m[8], -world.m[9], -world.m[10]};
    if (forward.lengthSquared() > kEps)
    {
        forward = forward.normalized();
    }
    else
    {
        forward = {0.f, 0.f, -1.f};
    }

    auto perpendicular = [](const mh::vector3& axis) {
        constexpr float eps = 1.0e-8f;
        mh::vector3 a = axis.normalized();
        mh::vector3 helper = (std::fabs(a.y) < 0.9f) ? mh::vector3{0.f, 1.f, 0.f} : mh::vector3{1.f, 0.f, 0.f};
        mh::vector3 t = mh::cross(a, helper);
        if (t.lengthSquared() < eps)
        {
            helper = {0.f, 0.f, 1.f};
            t = mh::cross(a, helper);
        }
        return t.normalized();
    };

    std::vector<std::pair<mh::vector3, mh::vector3>> segs;
    const float range = std::max(0.f, light->range());

    switch (light->type())
    {
    case mh::LightType::Directional:
    {
        const float arrowLen = 1.5f;
        const mh::vector3 arrowEnd = originW + forward * arrowLen;
        const mh::vector3 side = perpendicular(forward);
        const mh::vector3 bit = mh::cross(forward, side);
        const float head = 0.25f;
        segs.push_back({originW, arrowEnd});
        segs.push_back({arrowEnd, arrowEnd - forward * head + side * (head * 0.5f)});
        segs.push_back({arrowEnd, arrowEnd - forward * head - side * (head * 0.5f)});
        segs.push_back({arrowEnd, arrowEnd - forward * head + bit * (head * 0.5f)});
        segs.push_back({arrowEnd, arrowEnd - forward * head - bit * (head * 0.5f)});
        break;
    }
    case mh::LightType::Spot:
    {
        if (range > kEps)
        {
            // Clamp before tan(); JSON outerCone > ~89° blows up / goes infinite.
            constexpr float kMaxConeDeg = 89.f;
            const float outerDeg =
                std::min(std::max(0.f, light->outerCone()), kMaxConeDeg);
            const float outerRad = outerDeg * (kPi / 180.f);
            const float baseRadius = range * std::tan(outerRad);
            const mh::vector3 baseCenter = originW + forward * range;
            const mh::vector3 tangent = perpendicular(forward);
            const mh::vector3 bitangent = mh::cross(forward, tangent);
            constexpr int kSeg = 24;
            mh::vector3 prev = baseCenter + tangent * baseRadius;
            for (int i = 1; i <= kSeg; ++i)
            {
                const float a = (static_cast<float>(i) / static_cast<float>(kSeg)) * (2.f * kPi);
                const mh::vector3 cur =
                    baseCenter + tangent * (std::cos(a) * baseRadius) + bitangent * (std::sin(a) * baseRadius);
                segs.push_back({prev, cur});
                if ((i % 6) == 0 || i == kSeg)
                {
                    segs.push_back({originW, cur});
                }
                prev = cur;
            }
            segs.push_back({originW, baseCenter});

            const float innerDeg = std::min(std::max(0.f, light->innerCone()), kMaxConeDeg);
            if (innerDeg > kEps && innerDeg < outerDeg - kEps)
            {
                const float innerRad = innerDeg * (kPi / 180.f);
                const float innerR = range * std::tan(innerRad);
                mh::vector3 prevInner = baseCenter + tangent * innerR;
                for (int i = 1; i <= kSeg; ++i)
                {
                    const float a = (static_cast<float>(i) / static_cast<float>(kSeg)) * (2.f * kPi);
                    const mh::vector3 cur = baseCenter + tangent * (std::cos(a) * innerR) +
                                            bitangent * (std::sin(a) * innerR);
                    segs.push_back({prevInner, cur});
                    prevInner = cur;
                }
            }
        }
        break;
    }
    case mh::LightType::Point:
    default:
    {
        if (range > kEps)
        {
            constexpr int kSeg = 24;
            for (int ring = 0; ring < 3; ++ring)
            {
                const mh::vector3 u = (ring == 0)   ? mh::vector3{1.f, 0.f, 0.f}
                                       : (ring == 1) ? mh::vector3{0.f, 1.f, 0.f}
                                                     : mh::vector3{0.f, 0.f, 1.f};
                const mh::vector3 v = (ring == 0)   ? mh::vector3{0.f, 1.f, 0.f}
                                       : (ring == 1) ? mh::vector3{0.f, 0.f, 1.f}
                                                     : mh::vector3{1.f, 0.f, 0.f};
                mh::vector3 prev = originW + u * range;
                for (int i = 1; i <= kSeg; ++i)
                {
                    const float a = (static_cast<float>(i) / static_cast<float>(kSeg)) * (2.f * kPi);
                    const mh::vector3 cur =
                        originW + u * (std::cos(a) * range) + v * (std::sin(a) * range);
                    segs.push_back({prev, cur});
                    prev = cur;
                }
            }
        }
        break;
    }
    }

    const float minX = origin.x;
    const float maxX = origin.x + size.x;
    const float minY = origin.y;
    const float maxY = origin.y + size.y;
    ImDrawList* drawList = ImGui::GetWindowDrawList();
    const ImU32 color = IM_COL32(255, 220, 90, 230);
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
        drawList->AddLine(s0, s1, color, 1.5f);
    }
}

void Editor::drawSoundGizmo(const ImVec2& origin, const ImVec2& size)
{
    if (!m_selected || size.x < 8.f || size.y < 8.f)
    {
        return;
    }

    const float aspect = size.y > 0.f ? size.x / size.y : 1.f;
    const mh::Matrix4 view = mh::Matrix4::lookAt(editorEye(), m_target, {0.f, 1.f, 0.f});
    const mh::Matrix4 projection = editorProjection(aspect);
    const mh::Matrix4 viewProj = projection * view;
    const mh::Matrix4& world = m_selected->worldMatrix();
    const mh::vector3 center{world.m[12], world.m[13], world.m[14]};
    constexpr int kSegments = 48;
    const mh::vector3 axisX{1.f, 0.f, 0.f};
    const mh::vector3 axisY{0.f, 1.f, 0.f};
    const mh::vector3 axisZ{0.f, 0.f, 1.f};

    for (const auto& object : m_selected->objects())
    {
        const mh::Sound* sound = object ? object->asSound() : nullptr;
        if (!sound || !sound->spatial())
        {
            continue;
        }
        const float ref = std::max(0.f, sound->refDistance());
        const float maxDistance = std::max(ref, sound->maxDistance());
        if (maxDistance <= 1.0e-4f)
        {
            continue;
        }

        std::vector<std::pair<mh::vector3, mh::vector3>> outer;
        appendWorldCircle(outer, center, axisX, axisZ, maxDistance, kSegments);
        appendWorldCircle(outer, center, axisX, axisY, maxDistance, kSegments);
        drawWorldSegments(viewProj, origin, size, outer, IM_COL32(80, 220, 150, 220), 1.5f);

        if (ref + 0.05f < maxDistance)
        {
            std::vector<std::pair<mh::vector3, mh::vector3>> inner;
            appendWorldCircle(inner, center, axisX, axisZ, ref, kSegments);
            drawWorldSegments(viewProj, origin, size, inner, IM_COL32(180, 255, 210, 180), 1.f);
        }
    }
}

void Editor::drawCameraGizmo(const ImVec2& origin, const ImVec2& size)
{
    if (!m_selected || size.x < 8.f || size.y < 8.f)
    {
        return;
    }

    std::vector<const mh::Camera*> cameras;
    for (const auto& object : m_selected->objects())
    {
        if (object && object->asCamera())
        {
            cameras.push_back(object->asCamera());
        }
    }
    if (cameras.empty())
    {
        return;
    }

    const float aspect = size.y > 0.f ? size.x / size.y : 1.f;
    const mh::Matrix4 view = mh::Matrix4::lookAt(editorEye(), m_target, {0.f, 1.f, 0.f});
    const mh::Matrix4 projection = editorProjection(aspect);
    const mh::Matrix4 viewProj = projection * view;
    const mh::Matrix4 world = m_selected->worldMatrix();
    const mh::vector3 originW{world.m[12], world.m[13], world.m[14]};
    const mh::vector3 axisX{world.m[0], world.m[1], world.m[2]};
    const mh::vector3 axisY{world.m[4], world.m[5], world.m[6]};
    const mh::vector3 axisZ{world.m[8], world.m[9], world.m[10]};
    // Engine camera forward is local -Z (same basis as the listener and lights).
    mh::vector3 forward{-axisZ.x, -axisZ.y, -axisZ.z};
    if (forward.lengthSquared() <= 1.0e-8f)
    {
        return;
    }
    forward = forward.normalized();

    auto toWorld = [&](const mh::vector3& local) {
        return originW + axisX * local.x + axisY * local.y + axisZ * local.z;
    };

    constexpr float kDegToRad = 3.14159265358979323846f / 180.f;
    for (const mh::Camera* camera : cameras)
    {
        if (!camera)
        {
            continue;
        }
        float zNear = std::max(camera->nearPlane(), 1.0e-4f);
        float zFar = camera->farPlane();
        if (zFar <= zNear)
        {
            zFar = zNear + 0.01f;
        }
        const float fov = std::clamp(camera->fovY(), 1.f, 179.f);
        const float camAspect = cameraAspect(*camera);
        const float tanHalf = std::tan(fov * 0.5f * kDegToRad);

        auto plane = [&](float depth, mh::vector3 out[4]) {
            const float halfH = tanHalf * depth;
            const float halfW = halfH * camAspect;
            out[0] = toWorld({-halfW, -halfH, -depth});
            out[1] = toWorld({halfW, -halfH, -depth});
            out[2] = toWorld({halfW, halfH, -depth});
            out[3] = toWorld({-halfW, halfH, -depth});
        };

        mh::vector3 nearC[4];
        mh::vector3 farC[4];
        plane(zNear, nearC);
        plane(zFar, farC);

        std::vector<std::pair<mh::vector3, mh::vector3>> frustum;
        frustum.reserve(12);
        for (int i = 0; i < 4; ++i)
        {
            const int next = (i + 1) % 4;
            frustum.push_back({nearC[i], nearC[next]});
            frustum.push_back({farC[i], farC[next]});
            frustum.push_back({nearC[i], farC[i]});
        }

        const float zScale = std::max(axisZ.length(), 1.0e-4f);
        const float arrowLen = std::min(zFar * zScale, std::max(1.5f, zNear * zScale * 3.f));
        std::vector<std::pair<mh::vector3, mh::vector3>> arrow;
        appendWorldArrow(arrow, originW, forward, arrowLen);

        drawWorldSegments(viewProj, origin, size, frustum, IM_COL32(120, 186, 255, 230), 1.5f);
        drawWorldSegments(viewProj, origin, size, arrow, IM_COL32(255, 255, 255, 255), 2.f);
    }
}

void Editor::drawColliderFacingGizmo(const ImVec2& origin, const ImVec2& size)
{
    if (!m_showPhysicsWires || !m_selected || size.x < 8.f || size.y < 8.f)
    {
        return;
    }

    std::vector<std::pair<mh::vector3, mh::vector3>> arrow;
    for (const auto& object : m_selected->objects())
    {
        const mh::Collider* collider = object ? object->asCollider() : nullptr;
        if (!collider || collider->shape() == mh::ColliderShape::HeightField)
        {
            continue;
        }
        float along = 0.35f;
        if (collider->shape() == mh::ColliderShape::Box)
        {
            along = std::max(collider->halfExtents().z, 0.05f);
        }
        else if (collider->shape() == mh::ColliderShape::Sphere || collider->shape() == mh::ColliderShape::Capsule)
        {
            along = std::max(collider->radius(), 0.05f);
        }
        mh::vector3 originW;
        mh::vector3 forward;
        float zScale = 1.f;
        if (!colliderFacing(*collider, originW, forward, &zScale))
        {
            continue;
        }
        forward = forward.normalized();
        appendWorldArrow(arrow, originW, forward, along * zScale + 0.45f);
    }
    if (arrow.empty())
    {
        return;
    }

    const float aspect = size.y > 0.f ? size.x / size.y : 1.f;
    const mh::Matrix4 view = mh::Matrix4::lookAt(editorEye(), m_target, {0.f, 1.f, 0.f});
    const mh::Matrix4 projection = editorProjection(aspect);
    drawWorldSegments(projection * view, origin, size, arrow, IM_COL32(255, 214, 64, 255), 2.5f);
}

void Editor::drawLineRendererGizmo(const ImVec2& origin, const ImVec2& size)
{
    if (!m_selected || size.x < 8.f || size.y < 8.f)
    {
        return;
    }
    const mh::LineRenderer* line = nullptr;
    for (const auto& object : m_selected->objects())
    {
        if (object && object->asLineRenderer())
        {
            line = object->asLineRenderer();
            break;
        }
    }
    if (!line || line->positionCount() < 2)
    {
        return;
    }

    const mh::Matrix4& world = m_selected->worldMatrix();
    auto toWorld = [&](const mh::vector3& point) {
        return line->useWorldSpace() ? point : transformPoint(world, point);
    };
    const int count = line->positionCount();
    std::vector<std::pair<mh::vector3, mh::vector3>> segs;
    segs.reserve(static_cast<std::size_t>(count));
    for (int i = 1; i < count; ++i)
    {
        segs.push_back({toWorld(line->position(i - 1)), toWorld(line->position(i))});
    }
    if (line->loop() && count >= 3)
    {
        segs.push_back({toWorld(line->position(count - 1)), toWorld(line->position(0))});
    }

    const float aspect = size.y > 0.f ? size.x / size.y : 1.f;
    const mh::Matrix4 view = mh::Matrix4::lookAt(editorEye(), m_target, {0.f, 1.f, 0.f});
    const mh::Matrix4 projection = editorProjection(aspect);
    const mh::Matrix4 viewProj = projection * view;
    drawWorldSegments(viewProj, origin, size, segs, IM_COL32(255, 220, 80, 255), 2.f);

    ImDrawList* drawList = ImGui::GetWindowDrawList();
    for (int i = 0; i < count; ++i)
    {
        ImVec2 screen;
        if (!projectWorldToViewport(viewProj, toWorld(line->position(i)), origin, size, screen))
        {
            continue;
        }
        drawList->AddCircleFilled(screen, 3.5f, IM_COL32(255, 220, 80, 255));
    }
}

void Editor::drawReactiveFogGizmo(const ImVec2& origin, const ImVec2& size)
{
    if (!m_selected || size.x < 8.f || size.y < 8.f)
    {
        return;
    }
    const mh::ReactiveFog* fog = nullptr;
    for (const auto& object : m_selected->objects())
    {
        if (object && object->asReactiveFog())
        {
            fog = object->asReactiveFog();
            break;
        }
    }
    if (!fog)
    {
        return;
    }

    const mh::Matrix4& world = m_selected->worldMatrix();
    const mh::vector3 e = fog->extents();
    // The box the ground is searched in.
    mh::vector3 corners[8];
    for (int i = 0; i < 8; ++i)
    {
        const mh::vector3 local{(i & 1) ? e.x : -e.x, (i & 2) ? e.y : -e.y, (i & 4) ? e.z : -e.z};
        corners[i] = transformPoint(world, local);
    }
    static const int kEdges[12][2] = {
        {0, 1}, {2, 3}, {4, 5}, {6, 7}, {0, 2}, {1, 3}, {4, 6}, {5, 7}, {0, 4}, {1, 5}, {2, 6}, {3, 7}};
    std::vector<std::pair<mh::vector3, mh::vector3>> box;
    box.reserve(12);
    for (const auto& edge : kEdges)
    {
        box.push_back({corners[edge[0]], corners[edge[1]]});
    }
    // How thick the fog stands, drawn from the box floor.
    const float top = std::min(-e.y + fog->fogHeight(), e.y);
    const mh::vector3 ring[4] = {
        transformPoint(world, {-e.x, top, -e.z}),
        transformPoint(world, {e.x, top, -e.z}),
        transformPoint(world, {e.x, top, e.z}),
        transformPoint(world, {-e.x, top, e.z})};
    std::vector<std::pair<mh::vector3, mh::vector3>> level;
    for (int i = 0; i < 4; ++i)
    {
        level.push_back({ring[i], ring[(i + 1) % 4]});
    }

    const float aspect = size.y > 0.f ? size.x / size.y : 1.f;
    const mh::Matrix4 view = mh::Matrix4::lookAt(editorEye(), m_target, {0.f, 1.f, 0.f});
    const mh::Matrix4 projection = editorProjection(aspect);
    const mh::Matrix4 viewProj = projection * view;
    drawWorldSegments(viewProj, origin, size, box, IM_COL32(140, 200, 255, 255), 1.5f);
    drawWorldSegments(viewProj, origin, size, level, IM_COL32(140, 200, 255, 140), 1.f);
}

void Editor::drawLiquidGizmo(const ImVec2& origin, const ImVec2& size)
{
    if (!m_selected || size.x < 8.f || size.y < 8.f)
    {
        return;
    }
    const mh::LiquidVolume* liquid = nullptr;
    const mh::LiquidEmitter* emitter = nullptr;
    const mh::LiquidSurface* water = nullptr;
    for (const auto& object : m_selected->objects())
    {
        liquid = object && object->asLiquidVolume() ? object->asLiquidVolume() : liquid;
        emitter = object && object->asLiquidEmitter() ? object->asLiquidEmitter() : emitter;
        water = object && object->asLiquidSurface() ? object->asLiquidSurface() : water;
    }
    if (!liquid && !emitter && !water)
    {
        return;
    }
    static const int kEdges[12][2] = {
        {0, 1}, {2, 3}, {4, 5}, {6, 7}, {0, 2}, {1, 3}, {4, 6}, {5, 7}, {0, 4}, {1, 5}, {2, 6}, {3, 7}};
    // Axis-aligned boxes of the world: a liquid does not read its node's turn.
    const auto boxOf = [](const mh::vector3& center, const mh::vector3& half, std::vector<std::pair<mh::vector3, mh::vector3>>& out) {
        mh::vector3 corners[8];
        for (int i = 0; i < 8; ++i)
        {
            corners[i] = {center.x + ((i & 1) ? half.x : -half.x), center.y + ((i & 2) ? half.y : -half.y),
                          center.z + ((i & 4) ? half.z : -half.z)};
        }
        for (const auto& edge : kEdges)
        {
            out.push_back({corners[edge[0]], corners[edge[1]]});
        }
    };
    const mh::Matrix4& world = m_selected->worldMatrix();
    const mh::vector3 at{world.m[12], world.m[13], world.m[14]};
    std::vector<std::pair<mh::vector3, mh::vector3>> box;
    std::vector<std::pair<mh::vector3, mh::vector3>> marks;
    if (liquid)
    {
        boxOf(at, liquid->extents(), box);
        for (const mh::LiquidFill& block : liquid->initialFills())
        {
            boxOf(block.center, block.halfSize, marks);
        }
    }
    if (water)
    {
        // The sheet: its rectangle at the level, and a cross through its middle.
        const float x = water->halfX();
        const float z = water->halfZ();
        boxOf(at, {x, 0.f, z}, box);
        marks.push_back({{at.x - x, at.y, at.z}, {at.x + x, at.y, at.z}});
        marks.push_back({{at.x, at.y, at.z - z}, {at.x, at.y, at.z + z}});
    }
    if (emitter)
    {
        if (emitter->drain())
        {
            // Three rings: the sphere it takes liquid from.
            const float radius = emitter->radius();
            constexpr int kSteps = 24;
            for (int i = 0; i < kSteps; ++i)
            {
                const float a0 = 6.2831853f * static_cast<float>(i) / kSteps;
                const float a1 = 6.2831853f * static_cast<float>(i + 1) / kSteps;
                const float c0 = std::cos(a0) * radius;
                const float s0 = std::sin(a0) * radius;
                const float c1 = std::cos(a1) * radius;
                const float s1 = std::sin(a1) * radius;
                box.push_back({{at.x + c0, at.y, at.z + s0}, {at.x + c1, at.y, at.z + s1}});
                box.push_back({{at.x + c0, at.y + s0, at.z}, {at.x + c1, at.y + s1, at.z}});
                box.push_back({{at.x, at.y + c0, at.z + s0}, {at.x, at.y + c1, at.z + s1}});
            }
        }
        else
        {
            const mh::vector3 half = emitter->halfSize();
            boxOf(at, {std::max(half.x, 0.02f), std::max(half.y, 0.02f), std::max(half.z, 0.02f)}, box);
            // Where the stream goes: its velocity along the node's axes, for half a second.
            const mh::vector3 v = emitter->velocity();
            const mh::vector3 stream{
                world.m[0] * v.x + world.m[4] * v.y + world.m[8] * v.z,
                world.m[1] * v.x + world.m[5] * v.y + world.m[9] * v.z,
                world.m[2] * v.x + world.m[6] * v.y + world.m[10] * v.z};
            marks.push_back({at, {at.x + stream.x * 0.5f, at.y + stream.y * 0.5f, at.z + stream.z * 0.5f}});
        }
    }
    const float aspect = size.y > 0.f ? size.x / size.y : 1.f;
    const mh::Matrix4 view = mh::Matrix4::lookAt(editorEye(), m_target, {0.f, 1.f, 0.f});
    const mh::Matrix4 projection = editorProjection(aspect);
    const mh::Matrix4 viewProj = projection * view;
    drawWorldSegments(viewProj, origin, size, box, IM_COL32(90, 190, 255, 255), 1.5f);
    drawWorldSegments(viewProj, origin, size, marks, IM_COL32(150, 220, 255, 220), 1.5f);
}

void Editor::drawSwarmGizmo(const ImVec2& origin, const ImVec2& size)
{
    if (!m_selected || size.x < 8.f || size.y < 8.f)
    {
        return;
    }
    const mh::Swarm* swarm = nullptr;
    const mh::SwarmSpawner* spawner = nullptr;
    for (const auto& object : m_selected->objects())
    {
        swarm = object && object->asSwarm() ? object->asSwarm() : swarm;
        spawner = object && object->asSwarmSpawner() ? object->asSwarmSpawner() : spawner;
    }
    if (!swarm && !spawner)
    {
        return;
    }
    static const int kEdges[12][2] = {
        {0, 1}, {2, 3}, {4, 5}, {6, 7}, {0, 2}, {1, 3}, {4, 6}, {5, 7}, {0, 4}, {1, 5}, {2, 6}, {3, 7}};
    // An axis-aligned box of the world: a swarm does not read its node's turn.
    const auto boxOf = [](const mh::vector3& center, const mh::vector3& half, std::vector<std::pair<mh::vector3, mh::vector3>>& out) {
        mh::vector3 corners[8];
        for (int i = 0; i < 8; ++i)
        {
            corners[i] = {center.x + ((i & 1) ? half.x : -half.x), center.y + ((i & 2) ? half.y : -half.y),
                          center.z + ((i & 4) ? half.z : -half.z)};
        }
        for (const auto& edge : kEdges)
        {
            out.push_back({corners[edge[0]], corners[edge[1]]});
        }
    };
    const mh::Matrix4& world = m_selected->worldMatrix();
    const mh::vector3 at{world.m[12], world.m[13], world.m[14]};
    std::vector<std::pair<mh::vector3, mh::vector3>> box;
    std::vector<std::pair<mh::vector3, mh::vector3>> marks;
    if (swarm)
    {
        boxOf(at, swarm->extents(), box);
        // The goal: a cross on the ground and a post.
        const mh::vector3 goal = swarm->goal();
        marks.push_back({{goal.x - 1.5f, goal.y, goal.z}, {goal.x + 1.5f, goal.y, goal.z}});
        marks.push_back({{goal.x, goal.y, goal.z - 1.5f}, {goal.x, goal.y, goal.z + 1.5f}});
        marks.push_back({goal, {goal.x, goal.y + 3.f, goal.z}});
        for (const mh::SwarmSpawn& batch : swarm->initialSpawns())
        {
            boxOf(batch.center, {batch.halfSize.x, std::max(batch.halfSize.y, 0.05f), batch.halfSize.z}, marks);
        }
    }
    else
    {
        const mh::vector3 half = spawner->halfSize();
        boxOf(at, {half.x, std::max(half.y, 0.05f), half.z}, box);
    }
    const float aspect = size.y > 0.f ? size.x / size.y : 1.f;
    const mh::Matrix4 view = mh::Matrix4::lookAt(editorEye(), m_target, {0.f, 1.f, 0.f});
    const mh::Matrix4 projection = editorProjection(aspect);
    const mh::Matrix4 viewProj = projection * view;
    drawWorldSegments(viewProj, origin, size, box, IM_COL32(255, 170, 90, 255), 1.5f);
    drawWorldSegments(viewProj, origin, size, marks, IM_COL32(255, 220, 120, 220), 1.5f);
}

void Editor::drawParticleEmitterGizmo(const ImVec2& origin, const ImVec2& size)
{
    if (!m_selected || size.x < 8.f || size.y < 8.f)
    {
        return;
    }

    const mh::ParticleEmitter* emitter = nullptr;
    for (const auto& object : m_selected->objects())
    {
        if (object && object->asParticleEmitter())
        {
            emitter = object->asParticleEmitter();
            break;
        }
    }
    if (!emitter)
    {
        return;
    }

    constexpr float kPi = 3.14159265358979323846f;
    constexpr float kEps = 1.0e-6f;

    const float aspect = size.y > 0.f ? size.x / size.y : 1.f;
    const mh::Matrix4 view = mh::Matrix4::lookAt(editorEye(), m_target, {0.f, 1.f, 0.f});
    const mh::Matrix4 projection = editorProjection(aspect);
    const mh::Matrix4 viewProj = projection * view;
    const mh::Matrix4 world = m_selected->worldMatrix();
    const mh::vector3 originW{world.m[12], world.m[13], world.m[14]};
    const mh::vector3 axisX{world.m[0], world.m[1], world.m[2]};
    const mh::vector3 axisY{world.m[4], world.m[5], world.m[6]};
    const mh::vector3 axisZ{world.m[8], world.m[9], world.m[10]};

    auto toWorld = [&](const mh::vector3& local) {
        return originW + axisX * local.x + axisY * local.y + axisZ * local.z;
    };

    mh::vector3 aimLocal = emitter->velocity();
    if (aimLocal.lengthSquared() <= kEps)
    {
        aimLocal = {0.f, 1.f, 0.f};
    }
    else
    {
        aimLocal = aimLocal.normalized();
    }

    mh::vector3 aimWorld = axisX * aimLocal.x + axisY * aimLocal.y + axisZ * aimLocal.z;
    if (aimWorld.lengthSquared() > kEps)
    {
        aimWorld = aimWorld.normalized();
    }
    else
    {
        aimWorld = {0.f, 1.f, 0.f};
    }

    auto perpendicular = [](const mh::vector3& axis) {
        constexpr float eps = 1.0e-8f;
        mh::vector3 a = axis.normalized();
        mh::vector3 helper = (std::fabs(a.y) < 0.9f) ? mh::vector3{0.f, 1.f, 0.f} : mh::vector3{1.f, 0.f, 0.f};
        mh::vector3 t = mh::cross(a, helper);
        if (t.lengthSquared() < eps)
        {
            helper = {0.f, 0.f, 1.f};
            t = mh::cross(a, helper);
        }
        return t.normalized();
    };

    std::vector<std::pair<mh::vector3, mh::vector3>> shapeSegs;
    std::vector<std::pair<mh::vector3, mh::vector3>> spreadSegs;
    std::vector<std::pair<mh::vector3, mh::vector3>> aimSegs;

    switch (emitter->emissionShape())
    {
    case mh::EmissionShape::Sphere:
    {
        const float r = std::max(0.f, emitter->sphereRadius());
        if (r > kEps)
        {
            constexpr int kSeg = 24;
            for (int ring = 0; ring < 3; ++ring)
            {
                const mh::vector3 u = (ring == 0)   ? mh::vector3{1.f, 0.f, 0.f}
                                       : (ring == 1) ? mh::vector3{0.f, 1.f, 0.f}
                                                     : mh::vector3{0.f, 0.f, 1.f};
                const mh::vector3 v = (ring == 0)   ? mh::vector3{0.f, 1.f, 0.f}
                                       : (ring == 1) ? mh::vector3{0.f, 0.f, 1.f}
                                                     : mh::vector3{1.f, 0.f, 0.f};
                mh::vector3 prev = u * r;
                for (int i = 1; i <= kSeg; ++i)
                {
                    const float a = (static_cast<float>(i) / static_cast<float>(kSeg)) * (2.f * kPi);
                    const mh::vector3 cur = u * (std::cos(a) * r) + v * (std::sin(a) * r);
                    shapeSegs.push_back({toWorld(prev), toWorld(cur)});
                    prev = cur;
                }
            }
        }
        break;
    }
    case mh::EmissionShape::Box:
    {
        const mh::vector3 e = emitter->boxExtents();
        const float x = std::max(0.f, e.x);
        const float y = std::max(0.f, e.y);
        const float z = std::max(0.f, e.z);
        const mh::vector3 corners[8] = {
            {-x, -y, -z},
            {x, -y, -z},
            {x, y, -z},
            {-x, y, -z},
            {-x, -y, z},
            {x, -y, z},
            {x, y, z},
            {-x, y, z}};
        const int edges[12][2] = {
            {0, 1}, {1, 2}, {2, 3}, {3, 0}, {4, 5}, {5, 6},
            {6, 7}, {7, 4}, {0, 4}, {1, 5}, {2, 6}, {3, 7}};
        for (const auto& edge : edges)
        {
            shapeSegs.push_back({toWorld(corners[edge[0]]), toWorld(corners[edge[1]])});
        }
        break;
    }
    case mh::EmissionShape::Cone:
    {
        const float length = std::max(0.f, emitter->coneLength());
        float baseRadius = emitter->coneRadius();
        if (baseRadius <= kEps)
        {
            constexpr float kMaxConeDeg = 89.f;
            const float angleDeg = std::min(std::max(0.f, emitter->coneAngleDeg()), kMaxConeDeg);
            const float angleRad = angleDeg * (kPi / 180.f);
            baseRadius = length * std::tan(angleRad);
        }
        const mh::vector3 tip{0.f, 0.f, 0.f};
        const mh::vector3 baseCenter = aimLocal * length;
        const mh::vector3 tangent = perpendicular(aimLocal);
        const mh::vector3 bitangent = mh::cross(aimLocal, tangent);
        constexpr int kSeg = 20;
        mh::vector3 prev = baseCenter + tangent * baseRadius;
        for (int i = 1; i <= kSeg; ++i)
        {
            const float a = (static_cast<float>(i) / static_cast<float>(kSeg)) * (2.f * kPi);
            const mh::vector3 cur = baseCenter + tangent * (std::cos(a) * baseRadius) +
                                    bitangent * (std::sin(a) * baseRadius);
            shapeSegs.push_back({toWorld(prev), toWorld(cur)});
            if ((i % 5) == 0 || i == kSeg)
            {
                shapeSegs.push_back({toWorld(tip), toWorld(cur)});
            }
            prev = cur;
        }
        shapeSegs.push_back({toWorld(tip), toWorld(baseCenter)});
        break;
    }
    case mh::EmissionShape::Circle:
    {
        // Outer rim, inner rim (thickness < 1), and the arc ends, in the local XY plane.
        const float r = std::max(0.f, emitter->circleRadius());
        const float arc = std::max(0.f, std::min(360.f, emitter->arcDeg())) * (kPi / 180.f);
        const float inner = r * (1.f - std::max(0.f, std::min(1.f, emitter->radiusThickness())));
        if (r > kEps && arc > kEps)
        {
            constexpr int kSeg = 32;
            auto rim = [&](float radius) {
                mh::vector3 prev{radius, 0.f, 0.f};
                for (int i = 1; i <= kSeg; ++i)
                {
                    const float a = arc * (static_cast<float>(i) / static_cast<float>(kSeg));
                    const mh::vector3 cur{std::cos(a) * radius, std::sin(a) * radius, 0.f};
                    shapeSegs.push_back({toWorld(prev), toWorld(cur)});
                    prev = cur;
                }
            };
            rim(r);
            if (inner > kEps)
            {
                rim(inner);
            }
            if (arc < 2.f * kPi - 1.0e-3f)
            {
                const mh::vector3 endDir{std::cos(arc), std::sin(arc), 0.f};
                shapeSegs.push_back({toWorld(mh::vector3{inner, 0.f, 0.f}), toWorld(mh::vector3{r, 0.f, 0.f})});
                shapeSegs.push_back({toWorld(endDir * inner), toWorld(endDir * r)});
            }
        }
        break;
    }
    case mh::EmissionShape::Point:
    default:
        break;
    }

    // Aim + spread gizmos only for Point/Cone. Sphere/Box are radial - shape
    // bounds alone (Direction/Spread unused at emit time).
    const bool drawAimGizmo = emitter->emissionShape() == mh::EmissionShape::Point ||
                              emitter->emissionShape() == mh::EmissionShape::Cone;
    if (drawAimGizmo)
    {
        const float speedHint = std::max(emitter->speedMax(), emitter->speedMin());
        const float arrowLen = std::max(0.35f, std::min(2.5f, speedHint * 0.35f));
        const mh::vector3 arrowEnd = originW + aimWorld * arrowLen;
        const mh::vector3 arrowSide = perpendicular(aimWorld);
        const mh::vector3 arrowBit = mh::cross(aimWorld, arrowSide);
        const float head = std::min(0.2f, arrowLen * 0.25f);
        aimSegs.push_back({originW, arrowEnd});
        aimSegs.push_back({arrowEnd, arrowEnd - aimWorld * head + arrowSide * (head * 0.5f)});
        aimSegs.push_back({arrowEnd, arrowEnd - aimWorld * head - arrowSide * (head * 0.5f)});
        aimSegs.push_back({arrowEnd, arrowEnd - aimWorld * head + arrowBit * (head * 0.5f)});
        aimSegs.push_back({arrowEnd, arrowEnd - aimWorld * head - arrowBit * (head * 0.5f)});

        // Spread disk only for Point (Cone uses coneAngleDeg for the fan).
        if (emitter->emissionShape() == mh::EmissionShape::Point)
        {
            const float spread = std::max(0.f, emitter->spread());
            if (spread > 1.0e-4f)
            {
                const float diskR = spread * 0.75f;
                const mh::vector3 center = originW + aimWorld * std::max(arrowLen * 0.65f, 0.2f);
                const mh::vector3 t = perpendicular(aimWorld);
                const mh::vector3 b = mh::cross(aimWorld, t);
                constexpr int kSeg = 20;
                mh::vector3 prev = center + t * diskR;
                for (int i = 1; i <= kSeg; ++i)
                {
                    const float a = (static_cast<float>(i) / static_cast<float>(kSeg)) * (2.f * kPi);
                    const mh::vector3 cur =
                        center + t * (std::cos(a) * diskR) + b * (std::sin(a) * diskR);
                    spreadSegs.push_back({prev, cur});
                    prev = cur;
                }
                spreadSegs.push_back({originW, center + t * diskR});
                spreadSegs.push_back({originW, center - t * diskR});
                spreadSegs.push_back({originW, center + b * diskR});
                spreadSegs.push_back({originW, center - b * diskR});
            }
        }
    }

    const float minX = origin.x;
    const float maxX = origin.x + size.x;
    const float minY = origin.y;
    const float maxY = origin.y + size.y;
    ImDrawList* drawList = ImGui::GetWindowDrawList();

    auto flush = [&](const std::vector<std::pair<mh::vector3, mh::vector3>>& segs, ImU32 color) {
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
            drawList->AddLine(s0, s1, color, 1.5f);
        }
    };

    flush(shapeSegs, IM_COL32(80, 220, 255, 220));
    flush(spreadSegs, IM_COL32(255, 160, 64, 180));
    flush(aimSegs, IM_COL32(255, 210, 64, 255));
}

void Editor::syncViewportSize()
{
    const ImGuiIO& io = ImGui::GetIO();
    int frameWidth = static_cast<int>(m_viewportWidth * io.DisplayFramebufferScale.x + 0.5f);
    int frameHeight = static_cast<int>(m_viewportHeight * io.DisplayFramebufferScale.y + 0.5f);
    if (frameWidth < 1)
    {
        frameWidth = 1;
    }
    if (frameHeight < 1)
    {
        frameHeight = 1;
    }

    if (frameWidth != m_frameWidth || frameHeight != m_frameHeight)
    {
        renderer().resize(frameWidth, frameHeight);
        m_frameWidth = frameWidth;
        m_frameHeight = frameHeight;
    }
}

void Editor::initEditorCamera()
{
    m_target = {0.f, 0.f, 0.f};
    m_distance = 4.2f;
    m_yaw = 0.f;
    m_pitch = 17.f;
    m_fovY = 60.f;
    m_near = 0.1f;
    m_far = 100.f;

    mh::Camera* camera = scene().camera();
    if (!camera || !camera->node())
    {
        return;
    }

    m_fovY = camera->fovY();
    m_near = camera->nearPlane();
    m_far = camera->farPlane();

    const mh::vector3 eye = camera->worldPosition();
    const mh::vector3 offset = eye - m_target;
    const float length = offset.length();
    if (length < 0.1f)
    {
        return;
    }

    m_distance = length;
    constexpr float kRadToDeg = 180.f / 3.14159265358979323846f;
    m_pitch = std::asin(std::clamp(offset.y / length, -1.f, 1.f)) * kRadToDeg;
    m_yaw = std::atan2(offset.x, offset.z) * kRadToDeg;
}

float Editor::editorHalfHeight2d() const
{
    constexpr float kDegToRad = 3.14159265358979323846f / 180.f;
    return std::max(m_distance * std::tan(m_fovY * 0.5f * kDegToRad), 1.0e-4f);
}

mh::Matrix4 Editor::editorProjection(float aspect) const
{
    if (!m_view2d)
    {
        return mh::Matrix4::perspective(m_fovY, aspect, m_near, m_far);
    }
    const float halfHeight = editorHalfHeight2d();
    const float halfWidth = halfHeight * aspect;
    return mh::Matrix4::ortho(-halfWidth, halfWidth, -halfHeight, halfHeight, m_near, std::max(m_far, m_near + 1.f));
}

mh::Matrix4 Editor::editorProjectionReversed(float aspect) const
{
    if (!m_view2d)
    {
        return mh::Matrix4::perspectiveReversed(m_fovY, aspect, m_near, m_far);
    }
    const float halfHeight = editorHalfHeight2d();
    const float halfWidth = halfHeight * aspect;
    return mh::Matrix4::orthoReversed(-halfWidth, halfWidth, -halfHeight, halfHeight, m_near, std::max(m_far, m_near + 1.f));
}

float Editor::editorWorldPerPixel(const mh::vector3& at, float viewportHeight) const
{
    constexpr float kDegToRad = 3.14159265358979323846f / 180.f;
    if (m_view2d)
    {
        return 2.f * editorHalfHeight2d() / std::max(viewportHeight, 1.f);
    }
    const float distance = std::max(0.15f, (at - editorEye()).length());
    return (2.f * distance * std::tan(m_fovY * 0.5f * kDegToRad)) / std::max(viewportHeight, 1.f);
}

mh::vector3 Editor::editorEye() const
{
    // The 2D view looks straight down -Z from half the depth of the view back, so what is
    // in front of the plane and behind it, half that depth each way, is in it at any zoom.
    if (m_view2d)
    {
        return m_target + mh::vector3{0.f, 0.f, std::max(m_far, m_near + 1.f) * 0.5f};
    }
    constexpr float kDegToRad = 3.14159265358979323846f / 180.f;
    const float yaw = m_yaw * kDegToRad;
    const float pitch = m_pitch * kDegToRad;
    const float cosPitch = std::cos(pitch);
    return m_target + mh::vector3{
        std::sin(yaw) * cosPitch,
        std::sin(pitch),
        std::cos(yaw) * cosPitch} * m_distance;
}

void Editor::applyWorldMatrix(mh::Node& node, const mh::Matrix4& world)
{
    mh::Matrix4 local = world;
    if (node.parent())
    {
        local = node.parent()->worldMatrix().inverse() * world;
    }

    const mh::vector3 position{local.m[12], local.m[13], local.m[14]};
    mh::vector3 axisX{local.m[0], local.m[1], local.m[2]};
    mh::vector3 axisY{local.m[4], local.m[5], local.m[6]};
    mh::vector3 axisZ{local.m[8], local.m[9], local.m[10]};
    float sx = axisX.length();
    float sy = axisY.length();
    float sz = axisZ.length();
    if (sx < 0.0001f)
    {
        sx = 0.0001f;
    }
    if (sy < 0.0001f)
    {
        sy = 0.0001f;
    }
    if (sz < 0.0001f)
    {
        sz = 0.0001f;
    }
    axisX = axisX / sx;
    axisY = axisY / sy;
    axisZ = axisZ / sz;
    const float det = mh::dot(axisX, mh::cross(axisY, axisZ));
    if (det < 0.f)
    {
        sz = -sz;
        axisZ = -axisZ;
    }

    mh::Matrix4 rotation = mh::Matrix4::identity();
    rotation.m[0] = axisX.x;
    rotation.m[1] = axisX.y;
    rotation.m[2] = axisX.z;
    rotation.m[4] = axisY.x;
    rotation.m[5] = axisY.y;
    rotation.m[6] = axisY.z;
    rotation.m[8] = axisZ.x;
    rotation.m[9] = axisZ.y;
    rotation.m[10] = axisZ.z;

    node.setPosition(position);
    node.setRotation(mh::quaternion::fromMatrix(rotation));
    node.setScale({sx, sy, sz});
}

namespace editor_detail
{

float colliderComponent(const mh::vector3& value, int axis)
{
    if (axis == 0)
    {
        return value.x;
    }
    if (axis == 1)
    {
        return value.y;
    }
    return value.z;
}

void setColliderComponent(mh::vector3& value, int axis, float component)
{
    if (axis == 0)
    {
        value.x = component;
    }
    else if (axis == 1)
    {
        value.y = component;
    }
    else
    {
        value.z = component;
    }
}

mh::vector3 colliderBasisColumn(const mh::Matrix4& world, int axis)
{
    const int offset = axis * 4;
    return {world.m[offset], world.m[offset + 1], world.m[offset + 2]};
}

float colliderUniformScale(const mh::Matrix4& world)
{
    float scale = 0.f;
    for (int axis = 0; axis < 3; ++axis)
    {
        scale = std::max(scale, colliderBasisColumn(world, axis).length());
    }
    return scale;
}

mh::vector3 colliderCenterWorld(const mh::Matrix4& world, const mh::vector3& center)
{
    return {
        world.m[12] + world.m[0] * center.x + world.m[4] * center.y + world.m[8] * center.z,
        world.m[13] + world.m[1] * center.x + world.m[5] * center.y + world.m[9] * center.z,
        world.m[14] + world.m[2] * center.x + world.m[6] * center.y + world.m[10] * center.z};
}

mh::vector3 colliderLocalToWorld(
    const mh::Matrix4& world, const mh::quaternion& localRot, const mh::vector3& local)
{
    const mh::vector3 nodeLocal = localRot.rotate(local);
    return {
        world.m[0] * nodeLocal.x + world.m[4] * nodeLocal.y + world.m[8] * nodeLocal.z,
        world.m[1] * nodeLocal.x + world.m[5] * nodeLocal.y + world.m[9] * nodeLocal.z,
        world.m[2] * nodeLocal.x + world.m[6] * nodeLocal.y + world.m[10] * nodeLocal.z};
}

bool colliderUnitAxis(const mh::vector3& worldVec, mh::vector3& dir, float& stretch)
{
    stretch = worldVec.length();
    if (stretch < 1.0e-5f)
    {
        return false;
    }
    dir = worldVec / stretch;
    return true;
}

bool colliderAxisParameter(
    const mh::vector3& rayOrigin,
    const mh::vector3& rayDir,
    const mh::vector3& axisOrigin,
    const mh::vector3& axisDir,
    float& outT)
{
    const mh::vector3 offset = rayOrigin - axisOrigin;
    const float alongRay = mh::dot(axisDir, rayDir);
    const float denom = 1.f - alongRay * alongRay;
    if (std::fabs(denom) < 1.0e-4f)
    {
        return false;
    }
    outT = (mh::dot(offset, axisDir) - alongRay * mh::dot(offset, rayDir)) / denom;
    return true;
}

mh::Collider* livingCollider(mh::Node* node, mh::Collider* candidate)
{
    if (!node || !candidate)
    {
        return nullptr;
    }
    for (const auto& object : node->objects())
    {
        if (object && object.get() == candidate)
        {
            return object->asCollider();
        }
    }
    return nullptr;
}

void clearColliderDrag()
{
    g_colliderDrag.kind = ColliderHandleKind::None;
    g_colliderDrag.collider = nullptr;
}

bool colliderDragMatchesShape(const mh::Collider& collider)
{
    const mh::ColliderShape shape = collider.shape();
    switch (g_colliderDrag.kind)
    {
    case ColliderHandleKind::Offset:
        return shape != mh::ColliderShape::HeightField;
    case ColliderHandleKind::BoxFace:
        return shape == mh::ColliderShape::Box;
    case ColliderHandleKind::Radius:
        return shape == mh::ColliderShape::Sphere || shape == mh::ColliderShape::Capsule;
    case ColliderHandleKind::CapsuleEnd:
        return shape == mh::ColliderShape::Capsule;
    default:
        return false;
    }
}

void applyColliderDrag(mh::Collider& collider, float t)
{
    const float stretch = std::max(g_colliderDrag.stretch, 1.0e-5f);
    const float delta = t - g_colliderDrag.grab;
    if (g_colliderDrag.kind == ColliderHandleKind::Offset)
    {
        mh::vector3 center = g_colliderDrag.center;
        setColliderComponent(
            center,
            g_colliderDrag.axis,
            colliderComponent(g_colliderDrag.center, g_colliderDrag.axis) + delta / stretch);
        collider.setCenter(center);
        return;
    }
    if (g_colliderDrag.kind == ColliderHandleKind::Radius)
    {
        collider.setRadius(std::clamp(g_colliderDrag.radius + delta / stretch, 1.0e-4f, 1.0e4f));
        return;
    }
    if (g_colliderDrag.kind == ColliderHandleKind::BoxFace)
    {
        const float startHalf = colliderComponent(g_colliderDrag.halfExtents, g_colliderDrag.axis);
        float dh = (delta * 0.5f) / stretch;
        const float newHalf = std::clamp(startHalf + dh, 1.0e-4f, 1.0e4f);
        dh = newHalf - startHalf;
        mh::vector3 half = g_colliderDrag.halfExtents;
        setColliderComponent(half, g_colliderDrag.axis, newHalf);
        mh::vector3 local{};
        setColliderComponent(local, g_colliderDrag.axis, g_colliderDrag.sign * dh);
        collider.setHalfExtents(half);
        collider.setCenter(g_colliderDrag.center + g_colliderDrag.localRot.rotate(local));
        return;
    }
    if (g_colliderDrag.kind == ColliderHandleKind::CapsuleEnd)
    {
        const float minHeight = mh::capsuleMinTotalHeight(collider.radius());
        float dHeight = delta / stretch;
        const float newHeight = std::clamp(g_colliderDrag.height + dHeight, minHeight, 1.0e4f);
        dHeight = newHeight - g_colliderDrag.height;
        const mh::vector3 local{0.f, g_colliderDrag.sign * dHeight * 0.5f, 0.f};
        collider.setHeight(newHeight);
        collider.setCenter(g_colliderDrag.center + g_colliderDrag.localRot.rotate(local));
    }
}

float screenSegmentDistance(ImVec2 point, ImVec2 a, ImVec2 b)
{
    const float abx = b.x - a.x;
    const float aby = b.y - a.y;
    const float len2 = abx * abx + aby * aby;
    float u = 0.f;
    if (len2 > 1.f)
    {
        u = std::clamp(((point.x - a.x) * abx + (point.y - a.y) * aby) / len2, 0.f, 1.f);
    }
    const float dx = point.x - (a.x + abx * u);
    const float dy = point.y - (a.y + aby * u);
    return std::sqrt(dx * dx + dy * dy);
}

} // namespace

// Painting the selected node's tile map with the pointer (the inspector's "Paint in the
// viewport"). The pointer's ray meets the map's plane, its node's XY, in a cell: the left
// button lays what the inspector's "Paint with" says there, on the paint layer, and goes on
// laying it along a drag; with Shift it drags out a rectangle that is filled when the button
// is let go; Ctrl lays nothing in place of the brush; Alt takes the cell's tile as the brush.
// It works in either view, the 2D one being the one meant for it. Each drag is one step of
// the editor's history, as any other drag is.
void Editor::updateTilemapPaint(const ImVec2& origin, const ImVec2& size)
{
    m_tilemapPaintHot = false;
    mh::Tilemap* map = nullptr;
    if (m_tilemapPaint && m_selected)
    {
        for (const auto& object : m_selected->objects())
        {
            map = object && object->asTilemap() ? object->asTilemap() : map;
        }
    }
    if (!map || size.x < 8.f || size.y < 8.f)
    {
        m_tilemapStroke = false;
        m_tilemapRect = false;
        return;
    }
    const ImGuiIO& io = ImGui::GetIO();
    const float aspect = size.x / size.y;
    const mh::Matrix4 view = mh::Matrix4::lookAt(editorEye(), m_target, {0.f, 1.f, 0.f});
    const mh::Matrix4 projection = editorProjection(aspect);
    const mh::Matrix4 viewProj = projection * view;
    const mh::Matrix4 invViewProj = viewProj.inverse();
    const float ndcX = ((io.MousePos.x - origin.x) / size.x) * 2.f - 1.f;
    const float ndcY = 1.f - ((io.MousePos.y - origin.y) / size.y) * 2.f;
    const mh::vector3 nearPoint = unproject(invViewProj, ndcX, ndcY, -1.f);
    const mh::vector3 farPoint = unproject(invViewProj, ndcX, ndcY, 1.f);

    // Where the pointer's ray meets the map's plane, in the map's own space.
    const mh::Matrix4 world = m_selected->worldMatrix();
    const mh::Matrix4 toMap = world.inverse();
    const mh::vector3 from = transformPoint(toMap, nearPoint);
    const mh::vector3 along = transformPoint(toMap, farPoint) - from;
    const float tileSize = map->tileSize();
    bool onPlane = std::fabs(along.z) > 1.0e-9f && tileSize > 0.f;
    int cellX = 0;
    int cellY = 0;
    if (onPlane)
    {
        const float t = -from.z / along.z;
        onPlane = t >= 0.f && t <= 1.f;
        cellX = static_cast<int>(std::floor((from.x + along.x * t) / tileSize));
        cellY = static_cast<int>(std::floor((from.y + along.y * t) / tileSize));
    }
    const bool inside = onPlane && cellX >= 0 && cellY >= 0 && cellX < map->width() && cellY < map->height();
    const bool hovered =
        ImGui::IsWindowHovered() && ImGui::IsMouseHoveringRect(origin, ImVec2(origin.x + size.x, origin.y + size.y));
    // A click here paints, or does nothing: it picks no other node.
    m_tilemapPaintHot = hovered;

    const int layer = std::clamp(m_tilemapLayer, 0, map->layerCount() - 1);
    const int brush = m_tilemapBrush < 0 ? -1 : (m_tilemapBrush | m_tilemapFlips);
    const auto lay = [&](int x, int y, bool nothing) {
        if (m_tilemapPaintWith == 0)
        {
            map->setTile(layer, x, y, nothing ? -1 : brush);
        }
        else
        {
            // 1 is "nothing, joining the terrains", 2 and up a terrain.
            map->paintTerrain(layer, x, y, nothing ? -1 : m_tilemapPaintWith - 2);
        }
    };
    const bool left = ImGui::IsMouseDown(ImGuiMouseButton_Left);
    if (hovered && inside && ImGui::IsMouseClicked(ImGuiMouseButton_Left))
    {
        if (io.KeyAlt)
        {
            const int cell = map->tileAt(layer, cellX, cellY);
            m_tilemapBrush = mh::Tilemap::tileOf(cell);
            m_tilemapFlips = mh::Tilemap::flipsOf(cell);
            m_tilemapPaintWith = 0;
        }
        else if (io.KeyShift)
        {
            m_tilemapRect = true;
            m_tilemapRectErase = io.KeyCtrl;
            m_tilemapRectFrom[0] = cellX;
            m_tilemapRectFrom[1] = cellY;
        }
        else
        {
            m_tilemapStroke = true;
            m_tilemapLastCell[0] = cellX;
            m_tilemapLastCell[1] = cellY;
            lay(cellX, cellY, io.KeyCtrl);
        }
    }
    else if (m_tilemapStroke && left && inside && (cellX != m_tilemapLastCell[0] || cellY != m_tilemapLastCell[1]))
    {
        // Every cell between the last one and this, so a fast drag leaves no gap.
        int x = m_tilemapLastCell[0];
        int y = m_tilemapLastCell[1];
        const int dx = std::abs(cellX - x);
        const int dy = std::abs(cellY - y);
        const int stepX = x < cellX ? 1 : -1;
        const int stepY = y < cellY ? 1 : -1;
        int error = dx - dy;
        while (x != cellX || y != cellY)
        {
            const int twice = 2 * error;
            if (twice > -dy)
            {
                error -= dy;
                x += stepX;
            }
            if (twice < dx)
            {
                error += dx;
                y += stepY;
            }
            lay(x, y, io.KeyCtrl);
        }
        m_tilemapLastCell[0] = cellX;
        m_tilemapLastCell[1] = cellY;
    }
    // The rectangle being dragged out, or the cell under the pointer: what is outlined.
    int x0 = cellX;
    int y0 = cellY;
    int x1 = cellX;
    int y1 = cellY;
    if (m_tilemapRect)
    {
        const int toX = onPlane ? cellX : m_tilemapRectFrom[0];
        const int toY = onPlane ? cellY : m_tilemapRectFrom[1];
        x0 = std::clamp(std::min(m_tilemapRectFrom[0], toX), 0, map->width() - 1);
        y0 = std::clamp(std::min(m_tilemapRectFrom[1], toY), 0, map->height() - 1);
        x1 = std::clamp(std::max(m_tilemapRectFrom[0], toX), 0, map->width() - 1);
        y1 = std::clamp(std::max(m_tilemapRectFrom[1], toY), 0, map->height() - 1);
    }
    if (!left)
    {
        if (m_tilemapRect)
        {
            if (m_tilemapPaintWith == 0)
            {
                map->fillTiles(layer, x0, y0, x1 - x0 + 1, y1 - y0 + 1, m_tilemapRectErase ? -1 : brush);
            }
            else
            {
                map->fillTerrain(layer, x0, y0, x1 - x0 + 1, y1 - y0 + 1, m_tilemapRectErase ? -1 : m_tilemapPaintWith - 2);
            }
        }
        m_tilemapRect = false;
        m_tilemapStroke = false;
    }
    if (!m_tilemapRect && !(hovered && inside))
    {
        return;
    }
    const mh::vector3 corners[4] = {
        transformPoint(world, {static_cast<float>(x0) * tileSize, static_cast<float>(y0) * tileSize, 0.f}),
        transformPoint(world, {static_cast<float>(x1 + 1) * tileSize, static_cast<float>(y0) * tileSize, 0.f}),
        transformPoint(world, {static_cast<float>(x1 + 1) * tileSize, static_cast<float>(y1 + 1) * tileSize, 0.f}),
        transformPoint(world, {static_cast<float>(x0) * tileSize, static_cast<float>(y1 + 1) * tileSize, 0.f})};
    const bool nothing = m_tilemapRect ? m_tilemapRectErase : io.KeyCtrl;
    const ImU32 color = io.KeyAlt && !m_tilemapRect ? IM_COL32(120, 200, 255, 255) : (nothing ? IM_COL32(255, 110, 90, 255) : IM_COL32(255, 214, 64, 255));
    ImDrawList* draw = ImGui::GetWindowDrawList();
    draw->PushClipRect(origin, ImVec2(origin.x + size.x, origin.y + size.y), true);
    for (int side = 0; side < 4; ++side)
    {
        ImVec2 a;
        ImVec2 b;
        if (projectWorldSegmentToViewport(viewProj, corners[side], corners[(side + 1) % 4], origin, size, a, b))
        {
            draw->AddLine(a, b, color, 2.f);
        }
    }
    draw->PopClipRect();
}

void Editor::updateTerrainBrush(const ImVec2& origin, const ImVec2& size)
{
    m_terrainBrushHot = false;
    mh::Terrain* terrain = nullptr;
    if (m_terrainBrush && m_selected)
    {
        for (const auto& object : m_selected->objects())
        {
            terrain = object && object->asTerrain() ? object->asTerrain() : terrain;
        }
    }
    if (!terrain || size.x < 8.f || size.y < 8.f)
    {
        m_terrainStroke = false;
        return;
    }
    const ImGuiIO& io = ImGui::GetIO();
    const float aspect = size.x / size.y;
    const mh::Matrix4 view = mh::Matrix4::lookAt(editorEye(), m_target, {0.f, 1.f, 0.f});
    const mh::Matrix4 projection = editorProjection(aspect);
    const mh::Matrix4 viewProj = projection * view;
    const mh::Matrix4 invViewProj = viewProj.inverse();
    const float ndcX = ((io.MousePos.x - origin.x) / size.x) * 2.f - 1.f;
    const float ndcY = 1.f - ((io.MousePos.y - origin.y) / size.y) * 2.f;
    const mh::vector3 nearPoint = unproject(invViewProj, ndcX, ndcY, -1.f);
    const mh::vector3 farPoint = unproject(invViewProj, ndcX, ndcY, 1.f);

    // Where the pointer's ray meets the ground, in the terrain's own space. Looked for
    // while the pointer is over the viewport or a stroke goes on, and with a pointer that
    // is somewhere: out of the window its place is no number.
    const mh::Matrix4 world = m_selected->worldMatrix();
    const mh::Matrix4 toTerrain = world.inverse();
    const mh::vector3 from = transformPoint(toTerrain, nearPoint);
    const mh::vector3 along = transformPoint(toTerrain, farPoint) - from;
    const bool hovered =
        ImGui::IsWindowHovered() && ImGui::IsMouseHoveringRect(origin, ImVec2(origin.x + size.x, origin.y + size.y));
    const float reach = along.length();
    const bool pointed = ImGui::IsMousePosValid(&io.MousePos) && std::isfinite(reach) && std::isfinite(from.x) &&
                         std::isfinite(from.y) && std::isfinite(from.z);
    mh::vector3 at;
    const bool onGround = pointed && (hovered || m_terrainStroke) && terrain->rayHit(from, along, reach, at);
    // The brushes that paint work with a material that draws paint.
    const mh::Material* drawn = terrain->material();
    const bool paints = drawn && mh::isTerrainShaderName(drawn->shader());
    // A click here works on the ground, or does nothing: it picks no other node.
    m_terrainBrushHot = hovered;

    const bool left = ImGui::IsMouseDown(ImGuiMouseButton_Left);
    if (hovered && onGround && ImGui::IsMouseClicked(ImGuiMouseButton_Left))
    {
        m_terrainStroke = true;
        m_terrainFlattenHeight = at.y;
    }
    const float radius = std::max(m_terrainBrushRadius, 0.05f);
    if (m_terrainStroke && left && onGround)
    {
        // A touch a frame, as strong as the frame is long: the same stroke at any frame rate.
        const float time = std::min(io.DeltaTime, 0.1f);
        const float strength = std::clamp(m_terrainBrushStrength, 0.f, 1.f);
        const float share = std::clamp(strength * 10.f * time, 0.f, 1.f);
        // Ctrl turns a brush into its opposite: raise and lower, paint and take away.
        int mode = m_terrainBrushMode;
        if (io.KeyCtrl)
        {
            mode = mode == 0 ? 1 : (mode == 1 ? 0 : (mode == 4 ? 5 : (mode == 5 ? 4 : mode)));
        }
        if (mode >= 4 && !paints)
        {
            mode = -1;
        }
        switch (mode)
        {
        case -1:
            break;
        case 0:
            terrain->sculpt(mh::TerrainSculpt::Raise, at.x, at.z, radius, strength * 12.f * time, m_terrainBrushFalloff);
            break;
        case 1:
            terrain->sculpt(mh::TerrainSculpt::Lower, at.x, at.z, radius, strength * 12.f * time, m_terrainBrushFalloff);
            break;
        case 2:
            terrain->sculpt(mh::TerrainSculpt::Smooth, at.x, at.z, radius, share, m_terrainBrushFalloff);
            break;
        case 3:
            terrain->sculpt(mh::TerrainSculpt::Flatten, at.x, at.z, radius, share, m_terrainBrushFalloff, m_terrainFlattenHeight);
            break;
        case 4:
            terrain->paint(std::clamp(m_terrainBrushLayer, 0, mh::Terrain::kLayerCount - 1), at.x, at.z, radius, share, m_terrainBrushFalloff);
            break;
        default:
            terrain->paint(-1, at.x, at.z, radius, share, m_terrainBrushFalloff);
            break;
        }
    }
    if (!left && m_terrainStroke)
    {
        m_terrainStroke = false;
    }
    if (!m_terrainStroke && terrain->colliderStale())
    {
        // The stroke is over: what stands on the ground stands on the new one.
        terrain->rebuildCollider();
    }
    if (!(hovered && onGround))
    {
        return;
    }
    // The brush on the ground: its rim, and the rim of the part that has its whole strength.
    const ImU32 color = io.KeyCtrl ? IM_COL32(255, 110, 90, 255) : IM_COL32(255, 214, 64, 255);
    ImDrawList* draw = ImGui::GetWindowDrawList();
    draw->PushClipRect(origin, ImVec2(origin.x + size.x, origin.y + size.y), true);
    const float rings[2] = {radius, radius * (1.f - std::clamp(m_terrainBrushFalloff, 0.f, 1.f))};
    for (int ring = 0; ring < 2; ++ring)
    {
        if (rings[ring] < 0.02f || (ring == 1 && rings[1] > rings[0] - 0.02f))
        {
            continue;
        }
        constexpr int kSides = 48;
        mh::vector3 before;
        for (int i = 0; i <= kSides; ++i)
        {
            const float angle = static_cast<float>(i) * 6.2831853f / static_cast<float>(kSides);
            mh::vector3 local{at.x + std::cos(angle) * rings[ring], at.y, at.z + std::sin(angle) * rings[ring]};
            float height = at.y;
            if (terrain->heightAt(local.x, local.z, height))
            {
                local.y = height;
            }
            const mh::vector3 placed = transformPoint(world, local);
            ImVec2 a;
            ImVec2 b;
            if (i > 0 && projectWorldSegmentToViewport(viewProj, before, placed, origin, size, a, b))
            {
                draw->AddLine(a, b, color, ring == 0 ? 2.f : 1.f);
            }
            before = placed;
        }
    }
    draw->PopClipRect();
}

void Editor::updateColliderHandles(const ImVec2& origin, const ImVec2& size)
{
    g_colliderHandleViews.clear();
    g_colliderHandleHot = false;
    g_colliderHandleHotIndex = -1;
    if (!m_showPhysicsWires || !m_selected || size.x < 8.f || size.y < 8.f)
    {
        clearColliderDrag();
        return;
    }

    const float aspect = size.y > 0.f ? size.x / size.y : 1.f;
    const mh::Matrix4 view = mh::Matrix4::lookAt(editorEye(), m_target, {0.f, 1.f, 0.f});
    const mh::Matrix4 projection = editorProjection(aspect);
    const mh::Matrix4 viewProj = projection * view;
    const mh::Matrix4 invViewProj = viewProj.inverse();
    const ImVec2 mouse = ImGui::GetIO().MousePos;
    const float ndcX = ((mouse.x - origin.x) / size.x) * 2.f - 1.f;
    const float ndcY = 1.f - ((mouse.y - origin.y) / size.y) * 2.f;
    const mh::vector3 nearPoint = unproject(invViewProj, ndcX, ndcY, -1.f);
    const mh::vector3 farPoint = unproject(invViewProj, ndcX, ndcY, 1.f);
    mh::vector3 rayDir = farPoint - nearPoint;
    const bool rayOk = rayDir.lengthSquared() > 1.0e-12f;
    if (rayOk)
    {
        rayDir = rayDir.normalized();
    }
    // Where the pointer's ray starts: every ray of the 2D view is parallel, each from its own point.
    const mh::vector3 eye = m_view2d ? nearPoint : editorEye();

    mh::Collider* dragged = nullptr;
    if (g_colliderDrag.kind != ColliderHandleKind::None)
    {
        dragged = livingCollider(m_selected, g_colliderDrag.collider);
        if (!dragged || !colliderDragMatchesShape(*dragged) || !ImGui::IsMouseDown(ImGuiMouseButton_Left))
        {
            clearColliderDrag();
            dragged = nullptr;
        }
        else if (rayOk)
        {
            float t = 0.f;
            if (colliderAxisParameter(eye, rayDir, g_colliderDrag.axisOrigin, g_colliderDrag.axisDir, t))
            {
                applyColliderDrag(*dragged, t);
            }
        }
    }

    const mh::Matrix4 world = m_selected->worldMatrix();
    const float uniform = colliderUniformScale(world);
    const ImU32 axisColor[3] = {
        IM_COL32(220, 64, 64, 255),
        IM_COL32(64, 200, 96, 255),
        IM_COL32(64, 140, 235, 255)};
    constexpr ImU32 kSizeColor = IM_COL32(255, 214, 64, 255);

    for (const auto& object : m_selected->objects())
    {
        mh::Collider* collider = object ? object->asCollider() : nullptr;
        if (!collider || collider->shape() == mh::ColliderShape::HeightField)
        {
            continue;
        }
        const mh::quaternion localRot = collider->localRotation().normalized();
        const mh::vector3 center = colliderCenterWorld(world, collider->center());
        const float worldPerPx = editorWorldPerPixel(center, size.y);
        const float arrowLen = std::max(worldPerPx * 56.f, 0.05f);

        for (int axis = 0; axis < 3; ++axis)
        {
            mh::vector3 dir;
            float stretch = 0.f;
            if (!colliderUnitAxis(colliderBasisColumn(world, axis), dir, stretch))
            {
                continue;
            }
            ColliderHandleView handle;
            handle.collider = collider;
            handle.kind = ColliderHandleKind::Offset;
            handle.axis = axis;
            handle.stretch = stretch;
            handle.axisOrigin = center;
            handle.axisDir = dir;
            handle.point = center + dir * arrowLen;
            handle.localRot = localRot;
            handle.color = axisColor[axis];
            handle.arrow = true;
            g_colliderHandleViews.push_back(handle);
        }

        auto pushPoint = [&](ColliderHandleKind kind, int axis, float sign, const mh::vector3& dir, float stretch, const mh::vector3& point) {
            if (stretch < 1.0e-5f)
            {
                return;
            }
            ColliderHandleView handle;
            handle.collider = collider;
            handle.kind = kind;
            handle.axis = axis;
            handle.sign = sign;
            handle.stretch = stretch;
            handle.axisOrigin = center;
            handle.axisDir = dir;
            handle.point = point;
            handle.localRot = localRot;
            handle.color = kSizeColor;
            g_colliderHandleViews.push_back(handle);
        };

        if (collider->shape() == mh::ColliderShape::Box)
        {
            const mh::vector3 half = collider->halfExtents();
            for (int axis = 0; axis < 3; ++axis)
            {
                mh::vector3 unit{};
                setColliderComponent(unit, axis, 1.f);
                mh::vector3 dir;
                float stretch = 0.f;
                if (!colliderUnitAxis(colliderLocalToWorld(world, localRot, unit), dir, stretch))
                {
                    continue;
                }
                const float extent = colliderComponent(half, axis);
                pushPoint(ColliderHandleKind::BoxFace, axis, 1.f, dir, stretch, center + dir * (extent * stretch));
                pushPoint(ColliderHandleKind::BoxFace, axis, -1.f, -dir, stretch, center - dir * (extent * stretch));
            }
        }
        else if ((collider->shape() == mh::ColliderShape::Sphere || collider->shape() == mh::ColliderShape::Capsule)
            && uniform >= 1.0e-5f)
        {
            mh::vector3 xDir;
            float ignored = 0.f;
            if (colliderUnitAxis(colliderLocalToWorld(world, localRot, {1.f, 0.f, 0.f}), xDir, ignored))
            {
                pushPoint(
                    ColliderHandleKind::Radius,
                    0,
                    1.f,
                    xDir,
                    uniform,
                    center + xDir * (collider->radius() * uniform));
            }
            if (collider->shape() == mh::ColliderShape::Capsule)
            {
                mh::vector3 yDir;
                if (colliderUnitAxis(colliderLocalToWorld(world, localRot, {0.f, 1.f, 0.f}), yDir, ignored))
                {
                    const float halfHeight = collider->height() * 0.5f * uniform;
                    pushPoint(ColliderHandleKind::CapsuleEnd, 1, 1.f, yDir, uniform, center + yDir * halfHeight);
                    pushPoint(ColliderHandleKind::CapsuleEnd, 1, -1.f, -yDir, uniform, center - yDir * halfHeight);
                }
            }
        }
    }

    float bestDist = 9.f;
    int best = -1;
    for (int i = 0; i < static_cast<int>(g_colliderHandleViews.size()); ++i)
    {
        const ColliderHandleView& handle = g_colliderHandleViews[static_cast<std::size_t>(i)];
        ImVec2 screen;
        if (!projectWorldToViewport(viewProj, handle.point, origin, size, screen))
        {
            continue;
        }
        float dist = 0.f;
        if (handle.arrow)
        {
            const mh::vector3 from = handle.axisOrigin + (handle.point - handle.axisOrigin) * 0.4f;
            ImVec2 screenFrom;
            if (!projectWorldToViewport(viewProj, from, origin, size, screenFrom))
            {
                continue;
            }
            dist = screenSegmentDistance(mouse, screenFrom, screen);
        }
        else
        {
            const float dx = mouse.x - screen.x;
            const float dy = mouse.y - screen.y;
            dist = std::sqrt(dx * dx + dy * dy);
        }
        if (dist < bestDist)
        {
            bestDist = dist;
            best = i;
        }
    }
    g_colliderHandleHotIndex = best;

    const bool hovered = ImGui::IsWindowHovered() &&
        ImGui::IsMouseHoveringRect(origin, ImVec2(origin.x + size.x, origin.y + size.y));
    if (!dragged && hovered && best >= 0 && rayOk && ImGui::IsMouseClicked(ImGuiMouseButton_Left) &&
        !ImGuizmo::IsUsingAny())
    {
        const ColliderHandleView& handle = g_colliderHandleViews[static_cast<std::size_t>(best)];
        float grab = 0.f;
        if (handle.collider && colliderAxisParameter(eye, rayDir, handle.axisOrigin, handle.axisDir, grab))
        {
            g_colliderDrag.kind = handle.kind;
            g_colliderDrag.collider = handle.collider;
            g_colliderDrag.axis = handle.axis;
            g_colliderDrag.sign = handle.sign;
            g_colliderDrag.stretch = handle.stretch;
            g_colliderDrag.grab = grab;
            g_colliderDrag.axisOrigin = handle.axisOrigin;
            g_colliderDrag.axisDir = handle.axisDir;
            g_colliderDrag.center = handle.collider->center();
            g_colliderDrag.halfExtents = handle.collider->halfExtents();
            g_colliderDrag.radius = handle.collider->radius();
            g_colliderDrag.height = handle.collider->height();
            g_colliderDrag.localRot = handle.localRot;
            dragged = handle.collider;
        }
    }

    g_colliderHandleHot = dragged != nullptr || (hovered && best >= 0);
    if (!g_colliderHandleHot)
    {
        g_colliderHandleHotIndex = -1;
    }
    if (!g_colliderHandleHot || !hovered)
    {
        return;
    }

    const ColliderHandleKind kind = dragged ? g_colliderDrag.kind : g_colliderHandleViews[static_cast<std::size_t>(best)].kind;
    const int axis = dragged ? g_colliderDrag.axis : g_colliderHandleViews[static_cast<std::size_t>(best)].axis;
    const char axisName = "XYZ"[std::clamp(axis, 0, 2)];
    if (kind == ColliderHandleKind::Offset)
    {
        ImGui::SetTooltip("Center %c", axisName);
    }
    else if (kind == ColliderHandleKind::BoxFace)
    {
        ImGui::SetTooltip("Half extents %c", axisName);
    }
    else if (kind == ColliderHandleKind::Radius)
    {
        ImGui::SetTooltip("Radius");
    }
    else if (kind == ColliderHandleKind::CapsuleEnd)
    {
        ImGui::SetTooltip("Height");
    }
}

void Editor::drawColliderHandles(const ImVec2& origin, const ImVec2& size)
{
    if (g_colliderHandleViews.empty() || size.x < 8.f || size.y < 8.f)
    {
        return;
    }
    const float aspect = size.y > 0.f ? size.x / size.y : 1.f;
    const mh::Matrix4 view = mh::Matrix4::lookAt(editorEye(), m_target, {0.f, 1.f, 0.f});
    const mh::Matrix4 projection = editorProjection(aspect);
    const mh::Matrix4 viewProj = projection * view;
    ImDrawList* drawList = ImGui::GetWindowDrawList();
    for (int i = 0; i < static_cast<int>(g_colliderHandleViews.size()); ++i)
    {
        const ColliderHandleView& handle = g_colliderHandleViews[static_cast<std::size_t>(i)];
        const bool active = g_colliderDrag.kind != ColliderHandleKind::None &&
            handle.collider == g_colliderDrag.collider && handle.kind == g_colliderDrag.kind &&
            handle.axis == g_colliderDrag.axis && handle.sign == g_colliderDrag.sign;
        const bool hot = active || i == g_colliderHandleHotIndex;
        ImVec2 screen;
        if (!projectWorldToViewport(viewProj, handle.point, origin, size, screen))
        {
            continue;
        }
        if (handle.arrow)
        {
            const mh::vector3 from = handle.axisOrigin + (handle.point - handle.axisOrigin) * 0.4f;
            ImVec2 screenFrom;
            if (!projectWorldToViewport(viewProj, from, origin, size, screenFrom))
            {
                continue;
            }
            drawList->AddLine(screenFrom, screen, handle.color, hot ? 3.5f : 2.2f);
            drawList->AddCircleFilled(screen, hot ? 6.5f : 4.5f, handle.color);
        }
        else
        {
            const float half = hot ? 6.f : 4.5f;
            const ImVec2 min(screen.x - half, screen.y - half);
            const ImVec2 max(screen.x + half, screen.y + half);
            drawList->AddRectFilled(min, max, handle.color);
            drawList->AddRect(min, max, IM_COL32(20, 20, 20, 230));
        }
    }
}

void Editor::drawGizmo(const ImVec2& origin, const ImVec2& size)
{
    if (!m_selected || size.x < 8.f || size.y < 8.f)
    {
        return;
    }
    // While the pointer paints this node's tile map its arrows are put away: they would be
    // in the way of the cells under them.
    if (m_tilemapPaint)
    {
        for (const auto& object : m_selected->objects())
        {
            if (object && object->asTilemap())
            {
                return;
            }
        }
    }
    // The same while it works on this node's terrain.
    if (m_terrainBrush)
    {
        for (const auto& object : m_selected->objects())
        {
            if (object && object->asTerrain())
            {
                return;
            }
        }
    }

    const float aspect = size.y > 0.f ? size.x / size.y : 1.f;
    const mh::Matrix4 view = mh::Matrix4::lookAt(editorEye(), m_target, {0.f, 1.f, 0.f});
    const mh::Matrix4 projection = editorProjection(aspect);
    mh::Matrix4 world = m_selected->worldMatrix();

    ImGuizmo::SetDrawlist(ImGui::GetWindowDrawList());
    ImGuizmo::SetRect(origin.x, origin.y, size.x, size.y);
    ImGuizmo::SetOrthographic(m_view2d);
    ImGuizmo::Enable(!g_colliderHandleHot);

    // A joint's anchor in place of the node: the arrows sit on the anchor, and what they are
    // dragged to goes back into the node's space.
    mh::Joint* anchorJoint = nullptr;
    for (const auto& object : m_selected->objects())
    {
        if (object && object->asJoint() == m_jointAnchorEdit && m_jointAnchorEdit)
        {
            anchorJoint = m_jointAnchorEdit;
        }
    }
    if (!anchorJoint)
    {
        m_jointAnchorEdit = nullptr;
    }
    else
    {
        const mh::vector3 anchor = anchorJoint->anchor();
        mh::Matrix4 atAnchor = world;
        atAnchor.m[12] = world.m[0] * anchor.x + world.m[4] * anchor.y + world.m[8] * anchor.z + world.m[12];
        atAnchor.m[13] = world.m[1] * anchor.x + world.m[5] * anchor.y + world.m[9] * anchor.z + world.m[13];
        atAnchor.m[14] = world.m[2] * anchor.x + world.m[6] * anchor.y + world.m[10] * anchor.z + world.m[14];
        ImGuizmo::PushID(anchorJoint);
        const bool moved = ImGuizmo::Manipulate(view.m, projection.m, ImGuizmo::TRANSLATE, ImGuizmo::LOCAL, atAnchor.m);
        if (moved)
        {
            const mh::Matrix4 inverse = world.inverse();
            const mh::vector3 at{atAnchor.m[12], atAnchor.m[13], atAnchor.m[14]};
            anchorJoint->setAnchor({
                inverse.m[0] * at.x + inverse.m[4] * at.y + inverse.m[8] * at.z + inverse.m[12],
                inverse.m[1] * at.x + inverse.m[5] * at.y + inverse.m[9] * at.z + inverse.m[13],
                inverse.m[2] * at.x + inverse.m[6] * at.y + inverse.m[10] * at.z + inverse.m[14]});
        }
        ImGuizmo::PopID();
        return;
    }

    ImGuizmo::OPERATION op = ImGuizmo::TRANSLATE;
    if (m_gizmoOp == GizmoOp::Rotate)
    {
        op = ImGuizmo::ROTATE;
    }
    else if (m_gizmoOp == GizmoOp::Scale)
    {
        op = ImGuizmo::SCALE;
    }
    const ImGuizmo::MODE mode =
        (m_gizmoOp == GizmoOp::Scale || m_gizmoLocal) ? ImGuizmo::LOCAL : ImGuizmo::WORLD;

    ImGuizmo::PushID(m_selected);
    const mh::vector3 before{world.m[12], world.m[13], world.m[14]};
    const bool changed = ImGuizmo::Manipulate(view.m, projection.m, op, mode, world.m);
    if (changed || ImGuizmo::IsUsing())
    {
        // In the 2D view with the snap on, a node that is moved keeps to the grid's lines:
        // along x when it moved along x, along y when it moved along y, so an arrow that
        // moves it one way leaves where it is the other way alone. The arrows give where the
        // pointer has it each frame, so this holds all along a drag.
        if (m_view2d && m_snap2d && op == ImGuizmo::TRANSLATE)
        {
            if (std::fabs(world.m[12] - before.x) > 1.0e-6f)
            {
                world.m[12] = snapToGrid2d(world.m[12]);
            }
            if (std::fabs(world.m[13] - before.y) > 1.0e-6f)
            {
                world.m[13] = snapToGrid2d(world.m[13]);
            }
        }
        applyWorldMatrix(*m_selected, world);
    }
    ImGuizmo::PopID();
}

float Editor::snapToGrid2d(float value) const
{
    const float step = std::max(m_grid2dSize, 1.0e-3f);
    return std::round(value / step) * step;
}

void Editor::drawGrid2d(const ImVec2& origin, const ImVec2& size)
{
    if (!m_view2d || !m_grid2d || size.x < 8.f || size.y < 8.f)
    {
        return;
    }
    // The 2D view looks straight at the XY plane with m_target in its middle, so a place of
    // the plane is a place of the picture with no more than a scale.
    const double halfHeight = editorHalfHeight2d();
    const double halfWidth = halfHeight * size.x / size.y;
    const double perPixel = 2.0 * halfHeight / size.y;
    if (!(perPixel > 0.0) || !std::isfinite(perPixel))
    {
        return;
    }
    const double left = static_cast<double>(m_target.x) - halfWidth;
    const double right = static_cast<double>(m_target.x) + halfWidth;
    const double bottom = static_cast<double>(m_target.y) - halfHeight;
    const double top = static_cast<double>(m_target.y) + halfHeight;
    // Lines no closer than eight pixels: every second one, every fourth and so on from far.
    double step = std::max(m_grid2dSize, 1.0e-3f);
    while (step / perPixel < 8.0)
    {
        step *= 2.0;
    }
    if (!std::isfinite(step))
    {
        return;
    }
    const ImU32 line = IM_COL32(255, 255, 255, 26);
    const ImU32 axis = IM_COL32(255, 255, 255, 96);
    ImDrawList* draw = ImGui::GetWindowDrawList();
    draw->PushClipRect(origin, ImVec2(origin.x + size.x, origin.y + size.y), true);
    // The lines of a stretch are counted first and then drawn by their number: far from the
    // origin one more does not change a line's number kept as a float, and a loop that waits
    // for it to pass the far side never ends. A count that is no number, or more than any
    // picture has room for, draws nothing.
    const auto lines = [&](double from, double to, bool upright) {
        const double first = std::ceil(from / step);
        const double count = std::floor(to / step) - first + 1.0;
        if (!(count >= 1.0) || !(count <= 8192.0))
        {
            return;
        }
        for (int i = 0; i < static_cast<int>(count); ++i)
        {
            const double k = first + static_cast<double>(i);
            const ImU32 colour = k == 0.0 ? axis : line;
            if (upright)
            {
                const float x = origin.x + static_cast<float>((k * step - left) / perPixel);
                draw->AddLine(ImVec2(x, origin.y), ImVec2(x, origin.y + size.y), colour);
            }
            else
            {
                const float y = origin.y + static_cast<float>((top - k * step) / perPixel);
                draw->AddLine(ImVec2(origin.x, y), ImVec2(origin.x + size.x, y), colour);
            }
        }
    };
    lines(left, right, true);
    lines(bottom, top, false);
    draw->PopClipRect();
}

namespace editor_detail
{


mh::vector3 unproject(const mh::Matrix4& invViewProj, float ndcX, float ndcY, float ndcZ)
{
    const float x = ndcX;
    const float y = ndcY;
    const float z = ndcZ;
    const float w = 1.f;
    mh::vector3 out{
        invViewProj.m[0] * x + invViewProj.m[4] * y + invViewProj.m[8] * z + invViewProj.m[12] * w,
        invViewProj.m[1] * x + invViewProj.m[5] * y + invViewProj.m[9] * z + invViewProj.m[13] * w,
        invViewProj.m[2] * x + invViewProj.m[6] * y + invViewProj.m[10] * z + invViewProj.m[14] * w};
    const float ow =
        invViewProj.m[3] * x + invViewProj.m[7] * y + invViewProj.m[11] * z + invViewProj.m[15] * w;
    if (std::fabs(ow) > 1.0e-8f)
    {
        out = out / ow;
    }
    return out;
}

bool rayAabb(
    const mh::vector3& origin,
    const mh::vector3& invDir,
    const mh::vector3& bmin,
    const mh::vector3& bmax,
    float& tHit)
{
    float tmin = 0.f;
    float tmax = 1.0e30f;
    const float* o = &origin.x;
    const float* i = &invDir.x;
    const float* mn = &bmin.x;
    const float* mx = &bmax.x;
    for (int a = 0; a < 3; ++a)
    {
        const float t1 = (mn[a] - o[a]) * i[a];
        const float t2 = (mx[a] - o[a]) * i[a];
        tmin = std::max(tmin, std::min(t1, t2));
        tmax = std::min(tmax, std::max(t1, t2));
    }
    if (tmax >= tmin)
    {
        tHit = tmin;
        return true;
    }
    return false;
}

bool rayTriangle(
    const mh::vector3& origin,
    const mh::vector3& dir,
    const mh::vector3& v0,
    const mh::vector3& v1,
    const mh::vector3& v2,
    float& tHit)
{
    const mh::vector3 e1 = v1 - v0;
    const mh::vector3 e2 = v2 - v0;
    const mh::vector3 p = mh::cross(dir, e2);
    const float det = mh::dot(e1, p);
    if (std::fabs(det) < 1.0e-8f)
    {
        return false;
    }
    const float inv = 1.f / det;
    const mh::vector3 tvec = origin - v0;
    const float u = mh::dot(tvec, p) * inv;
    if (u < 0.f || u > 1.f)
    {
        return false;
    }
    const mh::vector3 q = mh::cross(tvec, e1);
    const float v = mh::dot(dir, q) * inv;
    if (v < 0.f || u + v > 1.f)
    {
        return false;
    }
    const float t = mh::dot(e2, q) * inv;
    if (t <= 0.f)
    {
        return false;
    }
    tHit = t;
    return true;
}

bool raySphere(const mh::vector3& origin, const mh::vector3& dir, const mh::vector3& center, float radius, float& tHit)
{
    const mh::vector3 oc = origin - center;
    const float b = mh::dot(oc, dir);
    const float c = mh::dot(oc, oc) - radius * radius;
    const float disc = b * b - c;
    if (disc < 0.f)
    {
        return false;
    }
    const float s = std::sqrt(disc);
    const float t0 = -b - s;
    const float t1 = -b + s;
    if (t0 > 0.f)
    {
        tHit = t0;
        return true;
    }
    if (t1 > 0.f)
    {
        tHit = t1;
        return true;
    }
    return false;
}

bool raySegmentRadius(
    const mh::vector3& origin,
    const mh::vector3& dir,
    const mh::vector3& a,
    const mh::vector3& b,
    float radius,
    float& tHit)
{
    const mh::vector3 ab = b - a;
    const float abLen2 = mh::dot(ab, ab);
    const mh::vector3 w = origin - a;
    const float dDot = mh::dot(dir, dir);
    const float dAb = mh::dot(dir, ab);
    const float dW = mh::dot(dir, w);
    const float abW = mh::dot(ab, w);
    const float denom = dDot * abLen2 - dAb * dAb;

    float u = 0.f;
    float t = 0.f;
    if (abLen2 < 1.0e-12f || std::fabs(denom) < 1.0e-8f)
    {
        u = abLen2 > 1.0e-12f ? std::clamp(abW / abLen2, 0.f, 1.f) : 0.f;
        t = dDot > 1.0e-12f ? (dAb * u - dW) / dDot : 0.f;
    }
    else
    {
        t = (dAb * abW - abLen2 * dW) / denom;
        u = (dDot * abW - dAb * dW) / denom;
        if (u < 0.f || u > 1.f)
        {
            u = std::clamp(u, 0.f, 1.f);
            t = dDot > 1.0e-12f ? (dAb * u - dW) / dDot : 0.f;
        }
    }
    if (t <= 0.f)
    {
        return false;
    }
    const mh::vector3 closestRay = origin + dir * t;
    const mh::vector3 closestSeg = a + ab * u;
    if ((closestRay - closestSeg).lengthSquared() > radius * radius)
    {
        return false;
    }
    tHit = t;
    return true;
}

void pickNode(
    mh::Scene& scene,
    mh::Node& node,
    const mh::vector3& origin,
    const mh::vector3& dir,
    const mh::vector3& invDir,
    float& bestT,
    mh::Node*& best)
{
    const mh::Matrix4& world = node.worldMatrix();
    const mh::vector3 nodePos{world.m[12], world.m[13], world.m[14]};

    for (const auto& object : node.objects())
    {
        if (!object)
        {
            continue;
        }
        // Light / Camera / ParticleEmitter / Sound use screen-space helper icons.
        // Colliders are picked by PhysicsWorld::raycast in pickViewport.
        // Keep the fixed sphere only for kinds without icons or a physics shape.
        if (object->asLight() || object->asCamera() || object->asParticleEmitter() || object->asSound() ||
            object->asReactiveFog() ||
            object->asCollider())
        {
            continue;
        }
        if (object->asSprite() || object->asCharacterController())
        {
            float t = 0.f;
            if (raySphere(origin, dir, nodePos, 0.2f, t) && t < bestT)
            {
                bestT = t;
                best = &node;
            }
            continue;
        }
        if (const mh::Tilemap* map = object->asTilemap())
        {
            const float extentX = static_cast<float>(map->width()) * map->tileSize();
            const float extentY = static_cast<float>(map->height()) * map->tileSize();
            constexpr float halfZ = 0.025f;
            const mh::vector3 corners[8] = {
                {0.f, 0.f, -halfZ},
                {extentX, 0.f, -halfZ},
                {0.f, extentY, -halfZ},
                {extentX, extentY, -halfZ},
                {0.f, 0.f, halfZ},
                {extentX, 0.f, halfZ},
                {0.f, extentY, halfZ},
                {extentX, extentY, halfZ},
            };
            mh::vector3 bmin{1.0e30f, 1.0e30f, 1.0e30f};
            mh::vector3 bmax{-1.0e30f, -1.0e30f, -1.0e30f};
            for (const mh::vector3& local : corners)
            {
                const mh::vector3 p = transformPoint(world, local);
                bmin.x = std::min(bmin.x, p.x);
                bmin.y = std::min(bmin.y, p.y);
                bmin.z = std::min(bmin.z, p.z);
                bmax.x = std::max(bmax.x, p.x);
                bmax.y = std::max(bmax.y, p.y);
                bmax.z = std::max(bmax.z, p.z);
            }
            float t = 0.f;
            if (rayAabb(origin, invDir, bmin, bmax, t) && t < bestT)
            {
                bestT = t;
                best = &node;
            }
            continue;
        }
        if (const mh::LineRenderer* line = object->asLineRenderer())
        {
            const int count = line->positionCount();
            if (count >= 2)
            {
                float widthScale = 1.f;
                if (!line->useWorldSpace())
                {
                    auto axisLen = [&](int column) {
                        const int o = column * 4;
                        const mh::vector3 axis{world.m[o], world.m[o + 1], world.m[o + 2]};
                        return axis.length();
                    };
                    widthScale = std::max(axisLen(0), std::max(axisLen(1), axisLen(2)));
                    if (widthScale < 1.0e-5f)
                    {
                        widthScale = 1.f;
                    }
                }
                const float radius = std::max(
                    0.05f, std::max(line->startWidth(), line->endWidth()) * widthScale * 0.5f);
                auto pointAt = [&](int index) {
                    const mh::vector3 local = line->position(index);
                    return line->useWorldSpace() ? local : transformPoint(world, local);
                };
                const int segments = (line->loop() && count >= 3) ? count : count - 1;
                for (int s = 0; s < segments; ++s)
                {
                    float t = 0.f;
                    if (raySegmentRadius(origin, dir, pointAt(s), pointAt((s + 1) % count), radius, t) &&
                        t < bestT)
                    {
                        bestT = t;
                        best = &node;
                    }
                }
            }
            continue;
        }
        const mh::Mesh* picked = nullptr;
        if (mh::VirtualGeometry* virtualGeometry = object->asVirtualGeometry())
        {
            // The coarse form of its mesh: the authored one may be millions of triangles.
            picked = scene.virtualProxyMesh(*virtualGeometry);
            if (!picked)
            {
                picked = scene.mesh(virtualGeometry->meshId());
            }
        }
        else if (mh::GameObject* gameObject = object->asGameObject())
        {
            picked = gameObject->mesh();
        }
        if (!picked)
        {
            continue;
        }
        const mh::Mesh& mesh = *picked;
        if (mesh.vertexCount() == 0 || mesh.indexCount() < 3)
        {
            continue;
        }

        mh::vector3 bmin{1.0e30f, 1.0e30f, 1.0e30f};
        mh::vector3 bmax{-1.0e30f, -1.0e30f, -1.0e30f};
        const mh::Vertex* verts = mesh.vertices();
        for (std::uint32_t i = 0; i < mesh.vertexCount(); ++i)
        {
            const mh::vector3 p = transformPoint(world, verts[i].position);
            bmin.x = std::min(bmin.x, p.x);
            bmin.y = std::min(bmin.y, p.y);
            bmin.z = std::min(bmin.z, p.z);
            bmax.x = std::max(bmax.x, p.x);
            bmax.y = std::max(bmax.y, p.y);
            bmax.z = std::max(bmax.z, p.z);
        }
        float tBox = 0.f;
        if (!rayAabb(origin, invDir, bmin, bmax, tBox) || tBox > bestT)
        {
            continue;
        }

        const std::uint32_t* indices = mesh.indices();
        for (std::uint32_t i = 0; i + 2 < mesh.indexCount(); i += 3)
        {
            const mh::vector3 v0 = transformPoint(world, verts[indices[i]].position);
            const mh::vector3 v1 = transformPoint(world, verts[indices[i + 1]].position);
            const mh::vector3 v2 = transformPoint(world, verts[indices[i + 2]].position);
            float t = 0.f;
            if (rayTriangle(origin, dir, v0, v1, v2, t) && t < bestT)
            {
                bestT = t;
                best = &node;
            }
        }
    }

    for (const auto& child : node.children())
    {
        if (child)
        {
            pickNode(scene, *child, origin, dir, invDir, bestT, best);
        }
    }
}

} // namespace

void Editor::pickViewport(const ImVec2& origin, const ImVec2& size)
{
    if (size.x < 8.f || size.y < 8.f)
    {
        return;
    }

    const ImVec2 mouse = ImGui::GetIO().MousePos;
    const float ndcX = ((mouse.x - origin.x) / size.x) * 2.f - 1.f;
    const float ndcY = 1.f - ((mouse.y - origin.y) / size.y) * 2.f;
    const float aspect = size.y > 0.f ? size.x / size.y : 1.f;
    const mh::Matrix4 view = mh::Matrix4::lookAt(editorEye(), m_target, {0.f, 1.f, 0.f});
    const mh::Matrix4 projection = editorProjection(aspect);
    const mh::Matrix4 viewProj = projection * view;

    // Helper icon disks win over mesh when the pointer is inside the drawn radius.
    if (m_showHelperIcons)
    {
        const float radius = helperIconRadiusPx();
        // Expand slightly so the ring stroke (up to 2.5px, half outside) is pickable.
        constexpr float kMaxRingHalfThickness = 1.25f;
        const float pickRadius = radius + kMaxRingHalfThickness;
        const float radiusSq = pickRadius * pickRadius;
        std::vector<mh::Node*> helpers;
        collectHelperIconNodes(scene().root(), helpers);
        mh::Node* iconBest = nullptr;
        float iconBestDepth = 1.0e30f;
        for (mh::Node* node : helpers)
        {
            if (!node)
            {
                continue;
            }
            const mh::Matrix4& world = node->worldMatrix();
            const mh::vector3 worldPos{world.m[12], world.m[13], world.m[14]};
            ImVec2 screen{};
            float clipW = 0.f;
            if (!projectWorldToViewport(viewProj, worldPos, origin, size, screen, &clipW))
            {
                continue;
            }
            const float dx = mouse.x - screen.x;
            const float dy = mouse.y - screen.y;
            if (dx * dx + dy * dy > radiusSq)
            {
                continue;
            }
            if (clipW < iconBestDepth)
            {
                iconBestDepth = clipW;
                iconBest = node;
            }
        }
        if (iconBest)
        {
            clearUiSelection();
            m_selected = iconBest;
            m_inspectAsset = false;
            // The Hierarchy opens down to it and scrolls to it.
            m_revealSelected = true;
            return;
        }
    }

    const mh::Matrix4 invViewProj = viewProj.inverse();
    const mh::vector3 nearPoint = unproject(invViewProj, ndcX, ndcY, -1.f);
    const mh::vector3 farPoint = unproject(invViewProj, ndcX, ndcY, 1.f);
    mh::vector3 dir = farPoint - nearPoint;
    if (dir.lengthSquared() < 1.0e-12f)
    {
        return;
    }
    dir = dir.normalized();
    const mh::vector3 eye = m_view2d ? nearPoint : editorEye();
    const mh::vector3 invDir{
        std::fabs(dir.x) > 1.0e-12f ? 1.f / dir.x : (dir.x >= 0.f ? 1.0e12f : -1.0e12f),
        std::fabs(dir.y) > 1.0e-12f ? 1.f / dir.y : (dir.y >= 0.f ? 1.0e12f : -1.0e12f),
        std::fabs(dir.z) > 1.0e-12f ? 1.f / dir.z : (dir.z >= 0.f ? 1.0e12f : -1.0e12f)};

    float bestT = m_far;
    mh::Node* best = nullptr;
    pickNode(scene(), scene().root(), eye, dir, invDir, bestT, best);
    mh::PhysicsHit physicsHit;
    if (scene().physics().raycast(eye, dir, m_far, physicsHit) && physicsHit.node && physicsHit.t > 0.f &&
        physicsHit.t < bestT)
    {
        bestT = physicsHit.t;
        best = physicsHit.node;
    }
    clearUiSelection();
    m_selected = best;
    m_inspectAsset = false;
    // The Hierarchy opens down to it and scrolls to it.
    m_revealSelected = best != nullptr;
}

void Editor::updateEditorCamera()
{
    if (ImGuizmo::IsUsingAny() || g_colliderDrag.kind != ColliderHandleKind::None)
    {
        return;
    }

    const ImGuiIO& io = ImGui::GetIO();
    const bool right = ImGui::IsMouseDown(ImGuiMouseButton_Right);
    const bool middle = ImGui::IsMouseDown(ImGuiMouseButton_Middle);

    if (m_viewportHovered && ImGui::IsMouseClicked(ImGuiMouseButton_Right))
    {
        m_panning = io.KeyShift;
        m_orbiting = !io.KeyShift;
    }
    if (m_viewportHovered && ImGui::IsMouseClicked(ImGuiMouseButton_Middle))
    {
        m_panning = true;
        m_orbiting = false;
    }
    if (!right)
    {
        m_orbiting = false;
    }
    if (!middle && !(right && io.KeyShift))
    {
        m_panning = false;
    }

    if (m_view2d)
    {
        // No orbit: either button drags the picture, by exactly what the pointer moved.
        if (m_orbiting || m_panning)
        {
            const float perPixel = editorWorldPerPixel(m_target, m_viewportHeight);
            m_target += mh::vector3{-io.MouseDelta.x * perPixel, io.MouseDelta.y * perPixel, 0.f};
        }
        if (m_viewportHovered && io.MouseWheel != 0.f)
        {
            m_distance *= std::exp(-io.MouseWheel * 0.15f);
            m_distance = std::clamp(m_distance, 0.05f, 2000.f);
        }
        return;
    }

    if (m_orbiting)
    {
        m_yaw += io.MouseDelta.x * 0.35f;
        m_pitch -= io.MouseDelta.y * 0.35f;
        m_pitch = std::clamp(m_pitch, -89.f, 89.f);
    }

    if (m_panning)
    {
        const mh::vector3 eye = editorEye();
        mh::vector3 forward = m_target - eye;
        if (forward.lengthSquared() <= 0.0001f)
        {
            forward = {0.f, 0.f, -1.f};
        }
        else
        {
            forward = forward.normalized();
        }
        mh::vector3 rightVec = mh::cross(forward, {0.f, 1.f, 0.f});
        if (rightVec.lengthSquared() <= 0.0001f)
        {
            rightVec = {1.f, 0.f, 0.f};
        }
        else
        {
            rightVec = rightVec.normalized();
        }
        const mh::vector3 up = mh::cross(rightVec, forward).normalized();
        const float pan = m_distance * 0.0015f;
        m_target += rightVec * (-io.MouseDelta.x * pan) + up * (io.MouseDelta.y * pan);
    }

    if (m_viewportHovered && io.MouseWheel != 0.f)
    {
        m_distance *= std::exp(-io.MouseWheel * 0.15f);
        m_distance = std::clamp(m_distance, 0.2f, 200.f);
    }
}

void Editor::drawScene()
{
    const float aspect = m_viewportHeight > 0.f ? m_viewportWidth / m_viewportHeight : 1.f;
    const mh::vector3 eye = editorEye();
    const mh::Matrix4 view = mh::Matrix4::lookAt(eye, m_target, {0.f, 1.f, 0.f});
    // The camera G-buffer is reverse-Z (clear 0, greater-or-equal). perspective()
    // puts the near plane at window depth 0, so the far side wins and near
    // fragments are treated as sky.
    const mh::Matrix4 projection = editorProjectionReversed(aspect);
    // The view has the planes of the scene's camera (initEditorCamera), and draws to the
    // far one when that camera does.
    const mh::Camera* sceneCamera = scene().camera();
    renderer().setDrawToFarPlane(sceneCamera && sceneCamera->drawToFarPlane());
    scene().draw(renderer(), view, projection, eye);
}

