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
#include "MostlyHarmless/Layer.h"
#include "MostlyHarmless/Config.h"
#include "MostlyHarmless/GameObject.h"
#include "MostlyHarmless/Image.h"
#include "MostlyHarmless/ImageImporter.h"
#include "MostlyHarmless/Light.h"
#include "MostlyHarmless/LineRenderer.h"
#include "MostlyHarmless/Localization.h"
#include "MostlyHarmless/UiVideo.h"
#include "MostlyHarmless/Video.h"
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

bool Editor::uiSelectionActive() const
{
    return m_uiDocumentOpen && m_selectedUiWidget >= 0 &&
           m_selectedUiWidget < static_cast<int>(m_uiDocument.widgets.size());
}

void Editor::clearUiSelection()
{
    endUiPreviewDrag();
    m_selectedUiWidget = -1;
    m_uiEditWidgetIndex = -1;
}

void Editor::selectUiWidget(int index)
{
    // Index change mid-Move/Resize must not apply the old start rect to a new widget.
    if (index != m_selectedUiWidget)
    {
        endUiPreviewDrag();
    }
    m_selected = nullptr;
    m_nameEditNode = nullptr;
    m_inspectAsset = false;
    m_selectedUiWidget = index;
}

void Editor::ensureDefaultUiAtlas()
{
    // New documents start with no atlas until Add atlas / Create -> UI -> Atlas.
    // Documents that already embed atlases load unchanged.
}

std::string Editor::uniqueUiAtlasId(const std::string& stem) const
{
    auto used = [&](const std::string& id) {
        for (const mh::ui::DocumentAtlas& a : m_uiDocument.atlases)
        {
            if (a.id == id)
            {
                return true;
            }
        }
        return false;
    };
    if (!used(stem))
    {
        return stem;
    }
    for (int i = 2; i < 10000; ++i)
    {
        const std::string id = stem + std::to_string(i);
        if (!used(id))
        {
            return id;
        }
    }
    return stem + "X";
}

std::string Editor::uniqueUiSpriteName(const mh::ui::DocumentAtlas& atlas, const std::string& stem) const
{
    auto used = [&](const std::string& name) {
        for (const mh::ui::SpriteData& s : atlas.sprites)
        {
            if (s.name == name)
            {
                return true;
            }
        }
        return false;
    };
    if (!used(stem))
    {
        return stem;
    }
    for (int i = 2; i < 10000; ++i)
    {
        const std::string name = stem + std::to_string(i);
        if (!used(name))
        {
            return name;
        }
    }
    return stem + "X";
}

void Editor::remapWidgetsAtlasId(const std::string& oldId, const std::string& newId)
{
    if (oldId.empty() || oldId == newId)
    {
        return;
    }
    for (mh::ui::DocumentWidget& w : m_uiDocument.widgets)
    {
        if (w.atlas == oldId)
        {
            w.atlas = newId;
        }
    }
}

void Editor::remapWidgetsSpriteName(
    const std::string& atlasId, const std::string& oldName, const std::string& newName)
{
    if (oldName.empty() || oldName == newName)
    {
        return;
    }
    auto remapField = [&](std::string& field) {
        if (field == oldName)
        {
            field = newName;
        }
    };
    for (mh::ui::DocumentWidget& w : m_uiDocument.widgets)
    {
        if (w.atlas != atlasId)
        {
            continue;
        }
        remapField(w.sprite);
        remapField(w.hoverSprite);
        remapField(w.pressedSprite);
        remapField(w.disabledSprite);
        remapField(w.onSprite);
        remapField(w.offSprite);
    }
}


void Editor::remapWidgetsWidgetId(const std::string& oldId, const std::string& newId)
{
    if (oldId.empty() || oldId == newId)
    {
        return;
    }
    for (mh::ui::DocumentWidget& w : m_uiDocument.widgets)
    {
        if (w.parentId == oldId)
        {
            w.parentId = newId;
        }
        for (std::string& entry : w.scrollContent)
        {
            if (entry == oldId)
            {
                entry = newId;
            }
        }
    }
}

void Editor::scrubDeletedUiWidgetRefs(const std::string& deletedId)
{
    if (deletedId.empty())
    {
        return;
    }
    for (mh::ui::DocumentWidget& w : m_uiDocument.widgets)
    {
        if (w.parentId == deletedId)
        {
            // Former children become roots: convert local->canvas via document parent
            // graph before clearing parentId so reinstate does not teleport.
            convertUiWidgetPoseForReparent(w, std::string{});
            w.parentId.clear();
        }
        w.scrollContent.erase(
            std::remove(w.scrollContent.begin(), w.scrollContent.end(), deletedId),
            w.scrollContent.end());
    }
}


bool Editor::syncScrollContentFromChildren(const std::string& scrollViewId, bool preserveIfNoChildren)
{
    if (scrollViewId.empty())
    {
        return false;
    }
    mh::ui::DocumentWidget* sv = nullptr;
    for (mh::ui::DocumentWidget& w : m_uiDocument.widgets)
    {
        if (w.id == scrollViewId)
        {
            sv = &w;
            break;
        }
    }
    if (!sv || sv->type != "scrollview")
    {
        return false;
    }
    std::vector<std::string> content;
    for (const mh::ui::DocumentWidget& w : m_uiDocument.widgets)
    {
        if (w.parentId == scrollViewId && !w.id.empty())
        {
            content.push_back(w.id);
        }
    }
    // Load path: flat documents (no parentId) keep their JSON content.
    if (preserveIfNoChildren && content.empty())
    {
        return false;
    }
    if (sv->scrollContent == content)
    {
        return false;
    }
    sv->scrollContent = std::move(content);
    return true;
}

bool Editor::syncAllScrollContentFromChildren(bool preserveIfNoChildren)
{
    std::vector<std::string> svIds;
    for (const mh::ui::DocumentWidget& w : m_uiDocument.widgets)
    {
        if (w.type == "scrollview" && !w.id.empty())
        {
            svIds.push_back(w.id);
        }
    }
    bool changed = false;
    for (const std::string& id : svIds)
    {
        if (syncScrollContentFromChildren(id, preserveIfNoChildren))
        {
            changed = true;
        }
    }
    return changed;
}

bool Editor::composeDocumentCanvasPose(const std::string& widgetId, float& outX, float& outY) const
{
    outX = 0.f;
    outY = 0.f;
    if (widgetId.empty())
    {
        return false;
    }
    std::unordered_map<std::string, const mh::ui::DocumentWidget*> byId;
    byId.reserve(m_uiDocument.widgets.size());
    for (const mh::ui::DocumentWidget& w : m_uiDocument.widgets)
    {
        if (!w.id.empty())
        {
            byId.emplace(w.id, &w);
        }
    }
    float sumX = 0.f;
    float sumY = 0.f;
    std::string cur = widgetId;
    int guard = 0;
    while (!cur.empty() && guard++ < 256)
    {
        const auto it = byId.find(cur);
        if (it == byId.end() || !it->second)
        {
            return false;
        }
        sumX += it->second->x;
        sumY += it->second->y;
        cur = it->second->parentId;
    }
    if (guard >= 256)
    {
        return false;
    }
    outX = sumX;
    outY = sumY;
    return true;
}

void Editor::uiAnchorSpace(const mh::ui::DocumentWidget& w, float& outW, float& outH) const
{
    outW = m_uiPreviewCanvas.canvasWidth();
    outH = m_uiPreviewCanvas.canvasHeight();
    if (w.parentId.empty())
    {
        return;
    }
    for (std::size_t i = 0; i < m_uiDocument.widgets.size(); ++i)
    {
        if (m_uiDocument.widgets[i].id != w.parentId)
        {
            continue;
        }
        const mh::ui::Widget* runtime =
            i < m_uiDocument.runtimeWidgets.size() ? m_uiDocument.runtimeWidgets[i].get() : nullptr;
        outW = runtime ? runtime->w : m_uiDocument.widgets[i].w;
        outH = runtime ? runtime->h : m_uiDocument.widgets[i].h;
        return;
    }
}

void Editor::syncUiAnchorOffsets(mh::ui::DocumentWidget& w) const
{
    mh::ui::Anchor anchor = mh::ui::Anchor::None;
    std::string anchorErr;
    mh::ui::parseAnchor(w.anchor, anchor, anchorErr);
    if (anchor == mh::ui::Anchor::None)
    {
        return;
    }
    float spaceW = 0.f;
    float spaceH = 0.f;
    uiAnchorSpace(w, spaceW, spaceH);
    // A stretched side follows what the widget is anchored to: a size typed for it does not stick.
    if (anchor == mh::ui::Anchor::Fill || anchor == mh::ui::Anchor::StretchTop || anchor == mh::ui::Anchor::StretchBottom)
    {
        w.w = std::max(spaceW - w.anchorMargin[0] - w.anchorMargin[2], 0.f);
    }
    if (anchor == mh::ui::Anchor::Fill || anchor == mh::ui::Anchor::StretchLeft || anchor == mh::ui::Anchor::StretchRight)
    {
        w.h = std::max(spaceH - w.anchorMargin[1] - w.anchorMargin[3], 0.f);
    }
    mh::ui::computeAnchorOffsets(anchor, w.x, w.y, w.w, w.h, spaceW, spaceH, w.anchorMargin, w.anchorOffsetX, w.anchorOffsetY);
}

bool Editor::convertUiWidgetPoseForReparent(mh::ui::DocumentWidget& w, const std::string& newParentId)
{
    if (w.parentId == newParentId)
    {
        return true;
    }

    float canvasX = 0.f;
    float canvasY = 0.f;
    float parentCanvasX = 0.f;
    float parentCanvasY = 0.f;

    // Always compose from authored local poses + parentId graph. Runtime canvasX/Y
    // bake ScrollView scroll and must not drive authoring convert (Parent combo / scrub).
    if (!composeDocumentCanvasPose(w.id, canvasX, canvasY))
    {
        return false;
    }
    if (!newParentId.empty())
    {
        if (!composeDocumentCanvasPose(newParentId, parentCanvasX, parentCanvasY))
        {
            return false;
        }
    }

    if (newParentId.empty())
    {
        w.x = canvasX;
        w.y = canvasY;
    }
    else
    {
        w.x = canvasX - parentCanvasX;
        w.y = canvasY - parentCanvasY;
    }
    return true;
}

std::filesystem::path Editor::uiDocumentDirectory()
{
    if (!m_uiDocumentPath.empty())
    {
        return m_uiDocumentPath.parent_path();
    }
    if (!m_uiDocument.sourceDirectory.empty())
    {
        return m_uiDocument.sourceDirectory;
    }
    return scene().sourcePath().parent_path() / "ui";
}

std::filesystem::path Editor::uiAtlasSheetAbsolutePath(const mh::ui::DocumentAtlas& atlas)
{
    if (atlas.image.empty())
    {
        return {};
    }
    const std::filesystem::path rel(atlas.image);
    if (rel.is_absolute())
    {
        return rel;
    }
    // Beside the document first. A bare name copied from ui/ is also found there,
    // so an old prefab can pack sprites before the path is rewritten on save.
    const std::filesystem::path docDir = uiDocumentDirectory();
    const std::string stored = mh::ui::atlasImagePathForDocument(atlas.image, docDir, docDir);
    return docDir / std::filesystem::path(stored);
}

void Editor::requestCreateUiAtlas(bool focusAndClearSelection)
{
    if (!m_uiDocumentOpen)
    {
        setStatus("Open or create a UI document first", 3.0);
        return;
    }
    m_newUiAtlasWidth = 2048;
    m_newUiAtlasHeight = 2048;
    m_newUiAtlasFocus = focusAndClearSelection;
    m_newUiAtlasBlankForSelected = false;
    m_openNewUiAtlasPopup = true;
}

void Editor::requestCreateBlankSheetForSelectedAtlas()
{
    if (!m_uiDocumentOpen)
    {
        setStatus("Open or create a UI document first", 3.0);
        return;
    }
    if (m_selectedUiAtlas < 0 || m_selectedUiAtlas >= static_cast<int>(m_uiDocument.atlases.size()))
    {
        setStatus("Select an atlas first", 3.0);
        return;
    }
    if (!m_uiDocument.atlases[static_cast<std::size_t>(m_selectedUiAtlas)].image.empty())
    {
        setStatus("Atlas already has a sheet", 3.0);
        return;
    }
    m_newUiAtlasWidth = 2048;
    m_newUiAtlasHeight = 2048;
    m_newUiAtlasFocus = false;
    m_newUiAtlasBlankForSelected = true;
    m_openNewUiAtlasPopup = true;
}

void Editor::drawNewUiAtlasPopup()
{
    if (m_openNewUiAtlasPopup)
    {
        ImGui::OpenPopup("New UI Atlas");
        m_openNewUiAtlasPopup = false;
    }
    if (!ImGui::BeginPopupModal("New UI Atlas", nullptr, ImGuiWindowFlags_AlwaysAutoResize))
    {
        return;
    }
    ImGui::TextUnformatted(
        m_newUiAtlasBlankForSelected ? "Blank sheet for selected atlas" : "Atlas sheet resolution");
    ImGui::DragInt("Width", &m_newUiAtlasWidth, 1.f, 64, 4096);
    ImGui::DragInt("Height", &m_newUiAtlasHeight, 1.f, 64, 4096);
    if (m_newUiAtlasWidth < 64)
    {
        m_newUiAtlasWidth = 64;
    }
    if (m_newUiAtlasWidth > 4096)
    {
        m_newUiAtlasWidth = 4096;
    }
    if (m_newUiAtlasHeight < 64)
    {
        m_newUiAtlasHeight = 64;
    }
    if (m_newUiAtlasHeight > 4096)
    {
        m_newUiAtlasHeight = 4096;
    }
    if (ImGui::Button("Create", ImVec2(120, 0)))
    {
        bool ok = false;
        if (m_newUiAtlasBlankForSelected)
        {
            if (m_selectedUiAtlas >= 0 &&
                m_selectedUiAtlas < static_cast<int>(m_uiDocument.atlases.size()))
            {
                ok = createBlankSheetForAtlas(
                    m_uiDocument.atlases[static_cast<std::size_t>(m_selectedUiAtlas)],
                    m_newUiAtlasWidth,
                    m_newUiAtlasHeight);
            }
            else
            {
                setStatus("Select an atlas first", 3.0);
            }
        }
        else
        {
            ok = createUiAtlas(m_newUiAtlasWidth, m_newUiAtlasHeight, m_newUiAtlasFocus);
        }
        if (ok)
        {
            m_newUiAtlasBlankForSelected = false;
            ImGui::CloseCurrentPopup();
        }
    }
    ImGui::SameLine();
    if (ImGui::Button("Cancel", ImVec2(120, 0)))
    {
        m_newUiAtlasBlankForSelected = false;
        ImGui::CloseCurrentPopup();
    }
    ImGui::EndPopup();
}

bool Editor::createUiAtlas(int width, int height, bool focusAndClearSelection)
{
    if (!m_uiDocumentOpen)
    {
        setStatus("Open or create a UI document first", 3.0);
        return false;
    }
    int w = width;
    int h = height;
    if (w < 64)
    {
        w = 64;
    }
    if (w > 4096)
    {
        w = 4096;
    }
    if (h < 64)
    {
        h = 64;
    }
    if (h > 4096)
    {
        h = 4096;
    }

    mh::ui::DocumentAtlas atlas;
    atlas.id = uniqueUiAtlasId("Atlas");
    atlas.image = atlas.id + ".png";

    const std::filesystem::path docDir = uiDocumentDirectory();
    std::error_code ec;
    std::filesystem::create_directories(docDir, ec);
    const std::filesystem::path sheetPath = docDir / atlas.image;
    mh::Image blank = mh::editor::makeBlankRgbaImage(w, h);
    if (blank.empty() || !mh::saveImage(sheetPath, blank))
    {
        setStatus("Failed to write blank atlas sheet " + sheetPath.filename().string(), 4.0);
        return false;
    }

    m_uiDocument.atlases.push_back(std::move(atlas));
    m_selectedUiAtlas = static_cast<int>(m_uiDocument.atlases.size()) - 1;
    m_selectedUiSprite = -1;
    m_uiEditAtlasIndex = -1;
    m_uiEditSpriteIndex = -1;
    if (focusAndClearSelection)
    {
        clearUiSelection();
        ImGui::SetWindowFocus("UI Atlas");
    }
    markUiPreviewDirty();
    m_uiDocumentDiskDirty = true;
    setStatus(
        "Added atlas '" + m_uiDocument.atlases[static_cast<std::size_t>(m_selectedUiAtlas)].id + "' (" +
            std::to_string(w) + "x" + std::to_string(h) + ")",
        3.0);
    return true;
}

bool Editor::createBlankSheetForAtlas(mh::ui::DocumentAtlas& atlas, int width, int height)
{
    if (!m_uiDocumentOpen)
    {
        setStatus("Open or create a UI document first", 3.0);
        return false;
    }
    if (!atlas.image.empty())
    {
        setStatus("Atlas already has a sheet", 3.0);
        return false;
    }
    int w = width;
    int h = height;
    if (w < 64)
    {
        w = 64;
    }
    if (w > 4096)
    {
        w = 4096;
    }
    if (h < 64)
    {
        h = 64;
    }
    if (h > 4096)
    {
        h = 4096;
    }

    if (atlas.id.empty())
    {
        atlas.id = uniqueUiAtlasId("Atlas");
    }
    const std::string sheetRel = atlas.id + ".png";

    const std::filesystem::path docDir = uiDocumentDirectory();
    std::error_code ec;
    std::filesystem::create_directories(docDir, ec);
    const std::filesystem::path sheetPath = docDir / sheetRel;
    mh::Image blank = mh::editor::makeBlankRgbaImage(w, h);
    if (blank.empty() || !mh::saveImage(sheetPath, blank))
    {
        setStatus("Failed to write blank atlas sheet " + sheetPath.filename().string(), 4.0);
        return false;
    }

    atlas.image = sheetRel;
    markUiPreviewDirty();
    m_uiDocumentDiskDirty = true;
    setStatus(
        "Created blank sheet '" + sheetRel + "' (" + std::to_string(w) + "x" + std::to_string(h) +
            ") for atlas '" + atlas.id + "'",
        3.0);
    return true;
}

bool Editor::addUiSpritePacked(mh::ui::DocumentAtlas& atlas)
{
    constexpr int kMaxAtlas = 4096;
    constexpr int kPadding = 1;

    if (atlas.image.empty())
    {
        setStatus("Atlas has no sheet - use Create blank sheet or Add atlas first", 3.0);
        return false;
    }

    std::filesystem::path picked;
    if (!openImageFileDialog(picked))
    {
        return false; // cancel: unchanged
    }

    mh::Image source;
    if (!mh::loadImage(picked, source, mh::ColorSpace::sRGB) || source.width <= 0 || source.height <= 0)
    {
        setStatus("Failed to load sprite image", 3.0);
        return false;
    }
    if (source.width > kMaxAtlas || source.height > kMaxAtlas)
    {
        setStatus(
            "Source image " + std::to_string(source.width) + "x" + std::to_string(source.height) +
                " exceeds max atlas " + std::to_string(kMaxAtlas),
            4.0);
        return false;
    }

    const std::filesystem::path sheetPath = uiAtlasSheetAbsolutePath(atlas);
    if (sheetPath.empty())
    {
        setStatus("Atlas sheet path invalid", 3.0);
        return false;
    }
    mh::Image sheet;
    if (!mh::loadImage(sheetPath, sheet, mh::ColorSpace::sRGB) || sheet.width <= 0 || sheet.height <= 0)
    {
        setStatus("Atlas sheet missing or unreadable: " + sheetPath.filename().string(), 4.0);
        return false;
    }

    std::vector<mh::editor::PackRect> occupied;
    occupied.reserve(atlas.sprites.size());
    for (const mh::ui::SpriteData& s : atlas.sprites)
    {
        mh::editor::PackRect r;
        r.x = s.x;
        r.y = s.y;
        r.w = s.w;
        r.h = s.h;
        occupied.push_back(r);
    }

    // Commit DocumentAtlas rects / append only after PNG save succeeds (no mutate-before-save).
    mh::editor::PackRect neuRect;
    mh::Image newSheet = sheet;
    bool repacked = false;
    std::vector<mh::editor::PackRect> placed;

    bool placedOne = mh::editor::shelfPackPlace(
        sheet.width, sheet.height, kPadding, occupied, source.width, source.height, neuRect);

    if (!placedOne)
    {
        // Shelf-place failed: try a full shelf-pack at the current size once, then grow.
        std::vector<mh::editor::PackRect> sizes;
        sizes.reserve(atlas.sprites.size() + 1);
        for (const mh::ui::SpriteData& s : atlas.sprites)
        {
            mh::editor::PackRect r;
            r.w = s.w;
            r.h = s.h;
            sizes.push_back(r);
        }
        {
            mh::editor::PackRect neu;
            neu.w = source.width;
            neu.h = source.height;
            sizes.push_back(neu);
        }

        int atlasW = sheet.width;
        int atlasH = sheet.height;
        bool packed = mh::editor::shelfPack(atlasW, atlasH, kPadding, sizes, placed);
        while (!packed)
        {
            const int next = mh::editor::nextAtlasSize(atlasW, atlasH, kMaxAtlas);
            if (next <= 0)
            {
                setStatus("Atlas full (max " + std::to_string(kMaxAtlas) + ")", 4.0);
                return false;
            }
            atlasW = next;
            atlasH = next;
            packed = mh::editor::shelfPack(atlasW, atlasH, kPadding, sizes, placed);
        }

        newSheet = mh::editor::makeBlankRgbaImage(atlasW, atlasH);
        for (std::size_t i = 0; i < atlas.sprites.size(); ++i)
        {
            const mh::ui::SpriteData& old = atlas.sprites[i];
            const mh::editor::PackRect& pr = placed[i];
            mh::editor::blitImageRect(newSheet, pr.x, pr.y, sheet, old.x, old.y, old.w, old.h);
        }
        neuRect = placed.back();
        repacked = true;
    }

    mh::editor::blitImage(newSheet, neuRect.x, neuRect.y, source);

    if (!mh::saveImage(sheetPath, newSheet))
    {
        // Memory DocumentAtlas rects untouched.
        setStatus("Failed to save atlas sheet", 4.0);
        return false;
    }

    // PNG OK - commit rect mutations + append new sprite.
    if (repacked)
    {
        for (std::size_t i = 0; i < atlas.sprites.size(); ++i)
        {
            const mh::editor::PackRect& pr = placed[i];
            atlas.sprites[i].x = pr.x;
            atlas.sprites[i].y = pr.y;
            atlas.sprites[i].w = pr.w;
            atlas.sprites[i].h = pr.h;
        }
    }

    const std::string stem = picked.stem().string();
    mh::ui::SpriteData spr;
    spr.name = uniqueUiSpriteName(atlas, stem.empty() ? "Sprite" : stem);
    spr.x = neuRect.x;
    spr.y = neuRect.y;
    spr.w = neuRect.w;
    spr.h = neuRect.h;
    atlas.sprites.push_back(std::move(spr));
    m_selectedUiSprite = static_cast<int>(atlas.sprites.size()) - 1;
    m_uiEditSpriteIndex = -1;
    markUiPreviewDirty();

    std::string status =
        "Packed '" + atlas.sprites[static_cast<std::size_t>(m_selectedUiSprite)].name + "' at (" +
        std::to_string(neuRect.x) + "," + std::to_string(neuRect.y) + ") " +
        std::to_string(neuRect.w) + "x" + std::to_string(neuRect.h) + " into " +
        std::to_string(newSheet.width) + "x" + std::to_string(newSheet.height);

    bool jsonSaved = false;
    if (repacked)
    {
        // Keep JSON xywh in sync with the written PNG layout.
        if (!m_uiDocumentPath.empty())
        {
            if (saveUiDocument())
            {
                status += " (UI saved)";
                jsonSaved = true;
                setStatus(status, 3.0);
            }
            else
            {
                // saveUiDocument already set an error status; memory still matches PNG.
                status += " - Save UI failed (in-memory JSON matches sheet; retry Save UI)";
                setStatus(status, 5.0);
            }
        }
        else
        {
            status += " - Save UI required (sheet grown; JSON unsaved)";
            setStatus(status, 5.0);
        }
    }
    else
    {
        setStatus(status, 3.0);
    }
    // PNG on disk may be ahead of JSON (no path, save failed, or pack without auto-save).
    if (!jsonSaved)
    {
        m_uiDocumentDiskDirty = true;
    }
    return true;
}

std::string Editor::uniqueUiWidgetId(const std::string& stem) const
{
    auto used = [&](const std::string& id) {
        for (const mh::ui::DocumentWidget& w : m_uiDocument.widgets)
        {
            if (w.id == id)
            {
                return true;
            }
        }
        return false;
    };
    if (!used(stem))
    {
        return stem;
    }
    for (int i = 1; i < 10000; ++i)
    {
        const std::string id = stem + "_" + std::to_string(i);
        if (!used(id))
        {
            return id;
        }
    }
    return stem + "_x";
}

mh::ui::DocumentWidget Editor::makeUiTemplate(const std::string& type) const
{
    mh::ui::DocumentWidget w;
    w.type = type;
    w.parentId.clear(); // root
    // Prefer above existing widgets so Create UI Input/ScrollView is not buried under
    // modal backdrops (authored depth often 100+) that win pick with raycastTarget.
    int nextDepth = 10;
    for (const mh::ui::DocumentWidget& existing : m_uiDocument.widgets)
    {
        const int candidate = existing.depth + 1;
        if (candidate > nextDepth)
        {
            nextDepth = candidate;
        }
    }
    w.depth = nextDepth;
    w.x = 100.f;
    w.y = 100.f;
    w.visible = true;
    w.raycastTarget = true;
    w.enabled = true;
    // Prefer first authored atlas/sprite; empty until Add atlas / Add sprite.
    if (!m_uiDocument.atlases.empty())
    {
        const mh::ui::DocumentAtlas& a = m_uiDocument.atlases.front();
        w.atlas = a.id;
        if (!a.sprites.empty())
        {
            w.sprite = a.sprites.front().name;
        }
    }
    if (type == "sprite")
    {
        w.id = uniqueUiWidgetId("Sprite");
        w.w = 100.f;
        w.h = 100.f;
        w.spriteType = "simple";
    }
    else if (type == "button")
    {
        w.id = uniqueUiWidgetId("Button");
        w.w = 220.f;
        w.h = 48.f;
        w.spriteType = "sliced";
        w.onClick.clear();
    }
    else if (type == "toggle")
    {
        w.id = uniqueUiWidgetId("Toggle");
        w.w = 48.f;
        w.h = 48.f;
        w.spriteType = "simple";
        w.value = false;
        w.onChanged.clear();
    }
    else if (type == "puppet")
    {
        w.id = uniqueUiWidgetId("Puppet");
        w.w = 300.f;
        w.h = 400.f;
        w.atlas.clear();
        w.sprite.clear();
        w.raycastTarget = false;
    }
    else if (type == "video")
    {
        w.id = uniqueUiWidgetId("Video");
        w.w = 320.f;
        w.h = 180.f;
        w.atlas.clear();
        w.sprite.clear();
        w.raycastTarget = false;
    }
    else if (type == "slider")
    {
        w.id = uniqueUiWidgetId("Slider");
        w.w = 160.f;
        w.h = 24.f;
        w.spriteType = "simple";
        w.sliderValue = 0.5f;
        w.onChanged.clear();
    }
    else if (type == "label")
    {
        w.id = uniqueUiWidgetId("Label");
        w.w = 220.f;
        w.h = 36.f;
        w.raycastTarget = false;
        w.atlas.clear();
        w.sprite.clear();
        w.spriteType.clear();
        w.text = "Label";
        w.font = "ui/fonts/default";
        w.fontSize = 28.f;
        w.align = "left";
        w.color = {1.f, 1.f, 1.f};
    }
    else if (type == "input")
    {
        w.id = uniqueUiWidgetId("Input");
        w.w = 220.f;
        w.h = 36.f;
        w.raycastTarget = true;
        w.atlas.clear();
        w.sprite.clear();
        w.spriteType.clear();
        w.text.clear();
        w.font = "ui/fonts/default";
        w.fontSize = 28.f;
        w.align = "left";
        w.characterLimit = 0;
        w.placeholder = "Type...";
        w.onSubmit.clear();
        w.color = {1.f, 1.f, 1.f};
    }
    else if (type == "group")
    {
        w.id = uniqueUiWidgetId("Group");
        w.w = 300.f;
        w.h = 200.f;
        w.raycastTarget = false;
        w.atlas.clear();
        w.sprite.clear();
        w.spriteType.clear();
    }
    else if (type == "scrollview")
    {
        w.id = uniqueUiWidgetId("ScrollView");
        w.w = 400.f;
        w.h = 300.f;
        w.raycastTarget = true;
        w.atlas.clear();
        w.sprite.clear();
        w.spriteType.clear();
        w.scrollMovement = "vertical";
        w.scrollContent.clear();
        w.restrictWithin = true;
    }
    else
    {
        w.id = uniqueUiWidgetId("Widget");
        w.w = 100.f;
        w.h = 100.f;
        w.spriteType = "simple";
    }
    return w;
}

void Editor::requestNewUiDocument()
{
    if (m_prefabEdit)
    {
        setStatus("Finish prefab edit (Save or Close) before New UI", 3.0);
        return;
    }
    if (m_uiDocumentDiskDirty)
    {
        m_uiDiscardPending = UiDiscardPending::New;
        m_openUiDiscardConfirmPopup = true;
        return;
    }
    newUiDocument();
}

void Editor::requestOpenUiDocument()
{
    if (m_prefabEdit)
    {
        setStatus("Finish prefab edit (Save or Close) before Open UI", 3.0);
        return;
    }
    if (m_uiDocumentDiskDirty)
    {
        m_uiDiscardPending = UiDiscardPending::Open;
        m_openUiDiscardConfirmPopup = true;
        return;
    }
    openUiDocument();
}

void Editor::drawUiDiscardConfirmPopup()
{
    if (m_openUiDiscardConfirmPopup)
    {
        ImGui::OpenPopup("Discard UI Changes");
        m_openUiDiscardConfirmPopup = false;
    }
    if (!ImGui::BeginPopupModal("Discard UI Changes", nullptr, ImGuiWindowFlags_AlwaysAutoResize))
    {
        return;
    }
    ImGui::TextUnformatted(
        "Atlas PNG on disk may be ahead of the UI JSON (unsaved Maker changes).");
    ImGui::TextUnformatted("Discard in-memory UI document and continue?");
    if (ImGui::Button("Discard", ImVec2(120, 0)))
    {
        const UiDiscardPending pending = m_uiDiscardPending;
        m_uiDiscardPending = UiDiscardPending::None;
        ImGui::CloseCurrentPopup();
        if (pending == UiDiscardPending::New)
        {
            newUiDocument();
        }
        else if (pending == UiDiscardPending::Open)
        {
            openUiDocument();
        }
    }
    ImGui::SameLine();
    if (ImGui::Button("Cancel", ImVec2(120, 0)))
    {
        m_uiDiscardPending = UiDiscardPending::None;
        ImGui::CloseCurrentPopup();
        setStatus("New/Open UI cancelled (unsaved atlas changes)", 3.0);
    }
    ImGui::EndPopup();
}

void Editor::newUiDocument()
{
    m_pendingUiOp = UiOp::None;
    m_pendingUiCreateType.clear();
    m_pendingUiDeleteIndex = -1;
    m_pendingUiReparentSource = -1;
    m_pendingUiReparentTarget = -1;
    m_selected = nullptr;
    m_nameEditNode = nullptr;
    teardownUiPreview();
    m_uiDocument.atlases.clear();
    m_uiDocument.widgets.clear();
    m_uiDocument.name = "untitled";
    m_uiDocument.referenceHeight = 720;
    m_uiDocument.modal = false;
    m_uiDocument.dragThreshold = 8.f;
    m_uiDocument.tooltipDelay = 0.5f;
    m_uiDocument.clipping = false;
    m_uiDocument.clipOcclude = false;
    m_uiDocument.clipCenter = {};
    m_uiDocument.clipSize = {};
    m_uiDocument.clipOffset = {};
    m_uiDocument.sourceDirectory.clear();
    ensureDefaultUiAtlas();
    m_uiDocumentOpen = true;
    m_uiDocumentPath.clear();
    clearUiSelection();
    m_selectedUiAtlas = -1;
    m_selectedUiSprite = -1;
    m_uiEditAtlasIndex = -1;
    m_uiEditSpriteIndex = -1;
    const std::string& name = m_uiDocument.name;
    const std::size_t n = name.size() < sizeof(m_uiDocNameEdit) - 1 ? name.size() : sizeof(m_uiDocNameEdit) - 1;
    name.copy(m_uiDocNameEdit, n);
    m_uiDocNameEdit[n] = '\0';
    markUiPreviewDirty();
    m_uiDocumentDiskDirty = false;
    setStatus("New UI document (unsaved)", 3.0);
}

void Editor::openUiDocument()
{
    std::filesystem::path path;
    if (!openUiJsonFileDialog(path))
    {
        // Same as Blend import: dialog cancel / non-Windows stub = no open (never force pause.json).
        setStatus("Open UI cancelled", 2.0);
        return;
    }

    mh::ui::Document loaded;
    std::string error;
    if (!mh::ui::loadDocument(path.string(), loaded, error))
    {
        setStatus(error.empty() ? "Failed to open UI document" : error, 5.0);
        mh::logError("%s", error.c_str());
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
    m_uiDocumentPath = path;
    clearUiSelection();
    m_selectedUiAtlas = -1;
    m_selectedUiSprite = -1;
    m_uiEditAtlasIndex = -1;
    m_uiEditSpriteIndex = -1;
    const std::string& name = m_uiDocument.name;
    const std::size_t n = name.size() < sizeof(m_uiDocNameEdit) - 1 ? name.size() : sizeof(m_uiDocNameEdit) - 1;
    name.copy(m_uiDocNameEdit, n);
    m_uiDocNameEdit[n] = '\0';
    // Repair ScrollView content from hierarchy on load; preserve JSON content when no kids (flat docs).
    const bool repaired = syncAllScrollContentFromChildren(/*preserveIfNoChildren=*/true);
    markUiPreviewDirty();
    m_uiDocumentDiskDirty = repaired;
    if (repaired)
    {
        setStatus(
            "Opened " + path.filename().string() + " - Save UI to persist repaired content", 5.0);
    }
    else
    {
        setStatus("Opened " + path.filename().string(), 3.0);
    }
}

bool Editor::saveUiDocument()
{
    if (!m_uiDocumentOpen)
    {
        return false;
    }

    std::filesystem::path path = m_uiDocumentPath;
    if (path.empty())
    {
        const auto contentUi = scene().sourcePath().parent_path() / "ui";
        std::error_code ec;
        std::filesystem::create_directories(contentUi, ec);
        std::string fileName = m_uiDocument.name.empty() ? "untitled" : m_uiDocument.name;
        for (char& c : fileName)
        {
            if (c == '/' || c == '\\' || c == ':' || c == '*' || c == '?' || c == '"' || c == '<' ||
                c == '>' || c == '|')
            {
                c = '_';
            }
        }
        path = contentUi / (fileName + ".json");
        if (!saveUiJsonFileDialog(path, path))
        {
            // Dialog cancel / non-Windows stub: never silently overwrite Content/ui/<name>.json.
            setStatus("Save UI cancelled", 2.0);
            return false;
        }
    }

    std::error_code ec;
    std::filesystem::create_directories(path.parent_path(), ec);

    std::string error;
    if (!mh::ui::saveDocument(path.string(), m_uiDocument, error))
    {
        setStatus(error.empty() ? "Save UI failed" : error, 5.0);
        mh::logError("%s", error.c_str());
        return false;
    }

    m_uiDocumentPath = path;
    m_uiDocument.sourceDirectory = pathToUtf8(path.parent_path());
    m_uiDocumentDiskDirty = false;
    setStatus("Saved UI " + path.filename().string(), 3.0);
    return true;
}

void Editor::queueUiCreate(const std::string& type)
{
    if (!m_uiDocumentOpen)
    {
        setStatus("Open or create a UI document first", 3.0);
        return;
    }
    m_pendingUiOp = UiOp::Create;
    m_pendingUiCreateType = type;
    m_pendingUiDeleteIndex = -1;
    m_pendingUiReparentSource = -1;
    m_pendingUiReparentTarget = -1;
}

void Editor::queueUiDelete()
{
    if (!uiSelectionActive())
    {
        return;
    }
    m_pendingUiOp = UiOp::Delete;
    m_pendingUiDeleteIndex = m_selectedUiWidget;
    m_pendingUiCreateType.clear();
    m_pendingUiReparentSource = -1;
    m_pendingUiReparentTarget = -1;
}

// Move source widget in document widgets[] so it becomes the last sibling under
// parentIdForOrder (empty = roots). When no current siblings and parentWidgetId
// is set, insert immediately after the parent widget. Returns new index.
int moveUiWidgetAfterLastSibling(
    std::vector<mh::ui::DocumentWidget>& widgets,
    int sourceIndex,
    const std::string& parentIdForOrder,
    const std::string& parentWidgetId)
{
    if (sourceIndex < 0 || sourceIndex >= static_cast<int>(widgets.size()))
    {
        return sourceIndex;
    }
    mh::ui::DocumentWidget moved = std::move(widgets[static_cast<std::size_t>(sourceIndex)]);
    widgets.erase(widgets.begin() + sourceIndex);

    int lastSibling = -1;
    for (int i = 0; i < static_cast<int>(widgets.size()); ++i)
    {
        if (widgets[static_cast<std::size_t>(i)].parentId == parentIdForOrder)
        {
            lastSibling = i;
        }
    }
    int insertAt = static_cast<int>(widgets.size());
    if (lastSibling >= 0)
    {
        insertAt = lastSibling + 1;
    }
    else if (!parentWidgetId.empty())
    {
        for (int i = 0; i < static_cast<int>(widgets.size()); ++i)
        {
            if (widgets[static_cast<std::size_t>(i)].id == parentWidgetId)
            {
                insertAt = i + 1;
                break;
            }
        }
    }
    widgets.insert(widgets.begin() + insertAt, std::move(moved));
    return insertAt;
}

bool Editor::canReparentUiWidget(int sourceIndex, int targetIndex, const char** reasonOut) const
{
    if (reasonOut)
    {
        *reasonOut = nullptr;
    }
    if (!m_uiDocumentOpen)
    {
        if (reasonOut)
        {
            *reasonOut = "No UI document open";
        }
        return false;
    }
    const int n = static_cast<int>(m_uiDocument.widgets.size());
    if (sourceIndex < 0 || sourceIndex >= n)
    {
        if (reasonOut)
        {
            *reasonOut = "Reparent widgets not in document";
        }
        return false;
    }
    // targetIndex < 0 => unparent to root (drop on empty hierarchy background).
    if (targetIndex < 0)
    {
        const mh::ui::DocumentWidget& source =
            m_uiDocument.widgets[static_cast<std::size_t>(sourceIndex)];
        if (source.parentId.empty())
        {
            if (reasonOut)
            {
                *reasonOut = "Already a root";
            }
            return false;
        }
        return true;
    }
    if (targetIndex >= n)
    {
        if (reasonOut)
        {
            *reasonOut = "Reparent widgets not in document";
        }
        return false;
    }
    if (sourceIndex == targetIndex)
    {
        if (reasonOut)
        {
            *reasonOut = "Cannot reparent onto self";
        }
        return false;
    }
    const mh::ui::DocumentWidget& source = m_uiDocument.widgets[static_cast<std::size_t>(sourceIndex)];
    const mh::ui::DocumentWidget& target = m_uiDocument.widgets[static_cast<std::size_t>(targetIndex)];
    if (target.id.empty())
    {
        if (reasonOut)
        {
            *reasonOut = "Target widget has no id";
        }
        return false;
    }
    if (source.parentId == target.id)
    {
        if (reasonOut)
        {
            *reasonOut = "Already a child of target";
        }
        return false;
    }
    // Reject if target is a descendant of source (would cycle), same as Parent combo.
    if (!source.id.empty())
    {
        std::string cur = target.parentId;
        int guard = 0;
        while (!cur.empty() && guard++ < 256)
        {
            if (cur == source.id)
            {
                if (reasonOut)
                {
                    *reasonOut = "Cannot reparent onto descendant";
                }
                return false;
            }
            std::string next;
            for (const auto& cand : m_uiDocument.widgets)
            {
                if (cand.id == cur)
                {
                    next = cand.parentId;
                    break;
                }
            }
            cur = next;
        }
    }
    return true;
}

void Editor::queueUiReparent(int sourceIndex, int targetIndex)
{
    const char* reason = nullptr;
    if (!canReparentUiWidget(sourceIndex, targetIndex, &reason))
    {
        setStatus(reason ? reason : "Cannot reparent", 3.0);
        return;
    }
    m_pendingUiOp = UiOp::Reparent;
    m_pendingUiReparentSource = sourceIndex;
    m_pendingUiReparentTarget = targetIndex;
    m_pendingUiCreateType.clear();
    m_pendingUiDeleteIndex = -1;
}

void Editor::flushUiEdits()
{
    const UiOp op = m_pendingUiOp;
    const std::string createType = m_pendingUiCreateType;
    const int deleteIndex = m_pendingUiDeleteIndex;
    const int reparentSource = m_pendingUiReparentSource;
    const int reparentTarget = m_pendingUiReparentTarget;
    m_pendingUiOp = UiOp::None;
    m_pendingUiCreateType.clear();
    m_pendingUiDeleteIndex = -1;
    m_pendingUiReparentSource = -1;
    m_pendingUiReparentTarget = -1;

    if (op == UiOp::None || !m_uiDocumentOpen)
    {
        return;
    }

    if (op == UiOp::Create)
    {
        ensureDefaultUiAtlas();
        mh::ui::DocumentWidget w = makeUiTemplate(createType);
        // Scene createParent parity: parent new widget under current UI selection when possible.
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
        m_uiDocument.widgets.push_back(std::move(w));
        const std::string parentAfter = m_uiDocument.widgets.back().parentId;
        selectUiWidget(static_cast<int>(m_uiDocument.widgets.size()) - 1);
        // Create under ScrollView fills content from direct children.
        syncScrollContentFromChildren(parentAfter);
        markUiPreviewDirty();
        return;
    }

    if (op == UiOp::Delete)
    {
        if (deleteIndex < 0 || deleteIndex >= static_cast<int>(m_uiDocument.widgets.size()))
        {
            return;
        }
        // End/cancel drag before erase - clearUiSelection after erase can apply the
        // rounded rect to the widget that slid into the deleted index.
        if (m_selectedUiWidget == deleteIndex)
        {
            m_uiPreviewDrag = UiPreviewDragMode::None;
            m_uiPreviewHandle = UiPreviewHandle::None;
        }
        // Scrub inbound parentId + ScrollView content before erase so save validateDocument
        // does not fail on unknown parentId / dangling content ids.
        const std::string deletedId = m_uiDocument.widgets[static_cast<std::size_t>(deleteIndex)].id;
        scrubDeletedUiWidgetRefs(deletedId);
        m_uiDocument.widgets.erase(m_uiDocument.widgets.begin() + deleteIndex);
        if (m_selectedUiWidget == deleteIndex)
        {
            m_selectedUiWidget = -1;
        }
        else if (m_selectedUiWidget > deleteIndex)
        {
            --m_selectedUiWidget;
        }
        m_uiEditWidgetIndex = -1;
        ImGui::ClearDragDrop();
        // ScrollView content: scrub removed dangling ids; rebuild survivors from hierarchy.
        syncAllScrollContentFromChildren();
        markUiPreviewDirty();
        return;
    }

    if (op == UiOp::Reparent)
    {
        const char* reason = nullptr;
        if (!canReparentUiWidget(reparentSource, reparentTarget, &reason))
        {
            setStatus(reason ? reason : "Cannot reparent", 3.0);
            return;
        }
        mh::ui::DocumentWidget& w =
            m_uiDocument.widgets[static_cast<std::size_t>(reparentSource)];
        const bool unparent = reparentTarget < 0;
        const std::string newParentId =
            unparent ? std::string{}
                     : m_uiDocument.widgets[static_cast<std::size_t>(reparentTarget)].id;
        const std::string parentWidgetId = newParentId; // stable id for array move
        if (!convertUiWidgetPoseForReparent(w, newParentId))
        {
            setStatus("Reparent pose convert failed", 3.0);
            return;
        }
        // Pose convert + parentId + sibling order in one flush (stable ids / careful move).
        const std::string oldParentId = w.parentId;
        w.parentId = newParentId;
        // An anchored widget is now anchored to something else: its offsets are worked out
        // again so it stays where it was dropped.
        syncUiAnchorOffsets(w);
        const int newIndex = moveUiWidgetAfterLastSibling(
            m_uiDocument.widgets, reparentSource, newParentId, parentWidgetId);
        selectUiWidget(newIndex);
        // DnD / queue reparent - refresh content on old and new ScrollView parents.
        syncScrollContentFromChildren(oldParentId);
        syncScrollContentFromChildren(newParentId);
        markUiPreviewDirty();
    }
}


namespace
{

// A UI widget's key into the language files: the key, a list of the project's keys to pick
// from, and the text it shows in the preview language. Returns true when target changed.
bool drawUiLocaleKeyField(const char* label, char* buffer, std::size_t size, std::string& target)
{
    bool changed = false;
    ImGui::PushID(label);
    const float spacing = ImGui::GetStyle().ItemInnerSpacing.x;
    ImGui::SetNextItemWidth(std::max(60.f, ImGui::CalcItemWidth() - ImGui::GetFrameHeight() - spacing));
    if (ImGui::InputTextWithHint("##key", "none", buffer, size))
    {
        const std::string typed = buffer;
        if (typed.empty() || mh::isLocaleKey(typed))
        {
            target = typed;
            changed = true;
        }
    }
    ImGui::SameLine(0.f, spacing);
    if (ImGui::BeginCombo("##pick", nullptr, ImGuiComboFlags_NoPreview | ImGuiComboFlags_PopupAlignLeft))
    {
        const std::vector<std::string> keys = mh::localization().keys();
        if (ImGui::Selectable("(none)", target.empty()))
        {
            target.clear();
            buffer[0] = '\0';
            changed = true;
        }
        if (keys.empty())
        {
            ImGui::TextDisabled("No keys saved. Add them in Project Settings > Localization.");
        }
        for (const std::string& key : keys)
        {
            if (ImGui::Selectable(key.c_str(), key == target))
            {
                target = key;
                std::snprintf(buffer, size, "%s", key.c_str());
                changed = true;
            }
        }
        ImGui::EndCombo();
    }
    ImGui::SameLine(0.f, spacing);
    ImGui::TextUnformatted(label);
    const std::string typed = buffer;
    if (!typed.empty() && !mh::isLocaleKey(typed))
    {
        ImGui::TextColored(ImVec4(1.f, 0.45f, 0.4f, 1.f), "Not a key: letters, digits, '.', '_' and '-'.");
    }
    else if (!target.empty())
    {
        const std::string language = mh::localization().language();
        std::string shown;
        if (language.empty())
        {
            ImGui::TextDisabled("No language saved yet (Project Settings > Localization).");
        }
        else if (mh::localization().lookup(target, shown))
        {
            ImGui::TextDisabled("%s: %s", language.c_str(), shown.c_str());
        }
        else
        {
            ImGui::TextDisabled("%s: no language has this key; the text above shows.", language.c_str());
        }
    }
    ImGui::PopID();
    return changed;
}

} // namespace

void Editor::markUiPreviewDirty()
{
    m_uiPreviewDirty = true;
}

void Editor::forgetUiPreviewTextures()
{
    for (auto& entry : m_uiDocument.runtimeAtlases)
    {
        if (entry.second)
        {
            if (mh::Texture* t = entry.second->texture())
            {
                renderer().forgetTexture(t);
            }
        }
    }
    for (auto& entry : m_uiDocument.runtimeFonts)
    {
        if (entry.second)
        {
            if (mh::Texture* t = entry.second->texture())
            {
                renderer().forgetTexture(t);
            }
        }
    }
}

void Editor::teardownUiPreview()
{
    renderer().setUiPassToTexture(false);
    if (!m_uiDocument.runtimeWidgets.empty() || !m_uiDocument.runtimeAtlases.empty() ||
        !m_uiDocument.runtimeFonts.empty())
    {
        renderer().waitIdle();
        forgetUiPreviewTextures();
        m_uiDocument.clearRuntime();
    }
    m_uiPreviewCanvas.cancelPointer();
    m_uiPreviewReady = false;
    m_uiPreviewError.clear();
    m_uiPreviewDirty = false;
    endUiPreviewDrag();
}

void Editor::rebuildUiPreview()
{
    m_uiPreviewDirty = false;

    if (!m_uiDocumentOpen)
    {
        teardownUiPreview();
        return;
    }

    // Drop prior GPU atlas refs before instantiate replaces runtime (same order as Game pause teardown).
    renderer().waitIdle();
    forgetUiPreviewTextures();

    if (!m_uiDocumentPath.empty())
    {
        m_uiDocument.sourceDirectory = pathToUtf8(m_uiDocumentPath.parent_path());
    }

    mh::ui::ActionMap actions;
    for (const mh::ui::DocumentWidget& w : m_uiDocument.widgets)
    {
        if (!w.onClick.empty())
        {
            const std::string id = w.onClick;
            actions.bind(id, [id]() { mh::logInfo("UI Preview stub onClick '%s'", id.c_str()); });
        }
        if (!w.onSubmit.empty())
        {
            const std::string id = w.onSubmit;
            actions.bind(id, [id]() { mh::logInfo("UI Preview stub onSubmit '%s'", id.c_str()); });
        }
        if (!w.onChanged.empty())
        {
            const std::string id = w.onChanged;
            const std::string type = w.type;
            if (type == "toggle")
            {
                actions.bindBool(id, [id](bool v) {
                    mh::logInfo("UI Preview stub onChanged '%s' bool=%d", id.c_str(), v ? 1 : 0);
                });
            }
            else if (type == "slider")
            {
                actions.bindFloat(id, [id](float v) {
                    mh::logInfo("UI Preview stub onChanged '%s' float=%.3f", id.c_str(), v);
                });
            }
            else
            {
                // Fallback: bind both so instantiate warnings stay quiet if type is atypical.
                actions.bindBool(id, [id](bool) {
                    mh::logInfo("UI Preview stub onChanged '%s' (bool)", id.c_str());
                });
                actions.bindFloat(id, [id](float) {
                    mh::logInfo("UI Preview stub onChanged '%s' (float)", id.c_str());
                });
            }
        }
    }

    if (!mh::ui::instantiate(m_uiDocument, m_uiPreviewCanvas, actions, renderer()))
    {
        m_uiPreviewError = "UI Preview: instantiate failed (check atlas/image paths and widget fields)";
        setStatus(m_uiPreviewError, 5.0);
        m_uiPreviewReady = false;
        // instantiate may have forgotten mid-build without clearing prior/current runtime.
        if (!m_uiDocument.runtimeWidgets.empty() || !m_uiDocument.runtimeAtlases.empty() ||
        !m_uiDocument.runtimeFonts.empty())
        {
            renderer().waitIdle();
            forgetUiPreviewTextures();
            m_uiDocument.clearRuntime();
        }
        m_uiPreviewCanvas.cancelPointer();
        return;
    }

    // Videos play in the preview, without sound: it would play over the editor.
    for (const auto& widget : m_uiDocument.runtimeWidgets)
    {
        if (auto* video = dynamic_cast<mh::ui::VideoWidget*>(widget.get()))
        {
            video->stream().setMuted(true);
        }
    }

    // Preview must not steal editor input.
    m_uiPreviewCanvas.modal = false;
    for (auto& owned : m_uiDocument.runtimeWidgets)
    {
        if (owned)
        {
            owned->visible = true;
        }
    }
    m_uiPreviewCanvas.panel().markRebuild();

    m_uiPreviewReady = true;
    m_uiPreviewError.clear();
}

namespace editor_detail
{

constexpr float kUiPreviewDragThresholdPx = 3.f;
constexpr float kUiPreviewKnobHalfPx = 4.f;
constexpr float kUiPreviewKnobHitPx = 8.f;
constexpr float kUiPreviewMinSize = 2.f;

struct UiPreviewMap
{
    ImVec2 contentMin{};
    ImVec2 avail{};
    float canvasW = 1.f;
    float canvasH = 1.f;
};

ImVec2 uiCanvasToPreview(const UiPreviewMap& map, float canvasX, float canvasY)
{
    // Canvas Y-up (origin bottom-left) -> ImGui Y-down over the preview blit.
    return ImVec2(
        map.contentMin.x + (canvasX / map.canvasW) * map.avail.x,
        map.contentMin.y + (1.f - canvasY / map.canvasH) * map.avail.y);
}

void uiPreviewToCanvas(
    const UiPreviewMap& map,
    const mh::ui::Canvas& canvas,
    float screenX,
    float screenY,
    float& outCanvasX,
    float& outCanvasY)
{
    const float u = (screenX - map.contentMin.x) / map.avail.x;
    const float v = (screenY - map.contentMin.y) / map.avail.y;
    const float sw = static_cast<float>(std::max(1, canvas.screenWidth()));
    const float sh = static_cast<float>(std::max(1, canvas.screenHeight()));
    const mh::vector2 canvasPos = canvas.screenToCanvas(u * sw, v * sh);
    outCanvasX = canvasPos.x;
    outCanvasY = canvasPos.y;
}

void uiPreviewWidgetScreenRect(
    const UiPreviewMap& map, float x, float y, float w, float h, ImVec2& outMin, ImVec2& outMax)
{
    const ImVec2 bl = uiCanvasToPreview(map, x, y);
    const ImVec2 tr = uiCanvasToPreview(map, x + w, y + h);
    outMin = ImVec2(std::min(bl.x, tr.x), std::min(bl.y, tr.y));
    outMax = ImVec2(std::max(bl.x, tr.x), std::max(bl.y, tr.y));
}

ImVec2 uiPreviewHandleCenter(
    const UiPreviewMap& map, float x, float y, float w, float h, UiPreviewHandle handle)
{
    float cx = x;
    float cy = y;
    switch (handle)
    {
    case UiPreviewHandle::Left:
        cx = x;
        cy = y + h * 0.5f;
        break;
    case UiPreviewHandle::Right:
        cx = x + w;
        cy = y + h * 0.5f;
        break;
    case UiPreviewHandle::Bottom:
        cx = x + w * 0.5f;
        cy = y;
        break;
    case UiPreviewHandle::Top:
        cx = x + w * 0.5f;
        cy = y + h;
        break;
    case UiPreviewHandle::BottomLeft:
        cx = x;
        cy = y;
        break;
    case UiPreviewHandle::BottomRight:
        cx = x + w;
        cy = y;
        break;
    case UiPreviewHandle::TopLeft:
        cx = x;
        cy = y + h;
        break;
    case UiPreviewHandle::TopRight:
        cx = x + w;
        cy = y + h;
        break;
    case UiPreviewHandle::None:
    default:
        break;
    }
    return uiCanvasToPreview(map, cx, cy);
}

UiPreviewHandle uiPreviewHitHandle(
    const UiPreviewMap& map, float x, float y, float w, float h, const ImVec2& mouse)
{
    static constexpr UiPreviewHandle kOrder[] = {
        UiPreviewHandle::TopLeft,
        UiPreviewHandle::TopRight,
        UiPreviewHandle::BottomLeft,
        UiPreviewHandle::BottomRight,
        UiPreviewHandle::Top,
        UiPreviewHandle::Bottom,
        UiPreviewHandle::Left,
        UiPreviewHandle::Right,
    };
    const float hitR2 = kUiPreviewKnobHitPx * kUiPreviewKnobHitPx;
    UiPreviewHandle best = UiPreviewHandle::None;
    float bestD2 = hitR2;
    for (UiPreviewHandle handle : kOrder)
    {
        const ImVec2 c = uiPreviewHandleCenter(map, x, y, w, h, handle);
        const float dx = mouse.x - c.x;
        const float dy = mouse.y - c.y;
        const float d2 = dx * dx + dy * dy;
        // Strict < so earlier entries (corners) win ties over edges.
        if (d2 < bestD2)
        {
            bestD2 = d2;
            best = handle;
        }
    }
    return best;
}

void uiPreviewResizeFromHandle(
    UiPreviewHandle handle,
    float startX,
    float startY,
    float startW,
    float startH,
    float dx,
    float dy,
    bool aspectLock,
    float& outX,
    float& outY,
    float& outW,
    float& outH)
{
    float left = startX;
    float right = startX + startW;
    float bottom = startY;
    float top = startY + startH;

    switch (handle)
    {
    case UiPreviewHandle::Left:
    case UiPreviewHandle::TopLeft:
    case UiPreviewHandle::BottomLeft:
        left = startX + dx;
        break;
    case UiPreviewHandle::Right:
    case UiPreviewHandle::TopRight:
    case UiPreviewHandle::BottomRight:
        right = startX + startW + dx;
        break;
    default:
        break;
    }

    switch (handle)
    {
    case UiPreviewHandle::Bottom:
    case UiPreviewHandle::BottomLeft:
    case UiPreviewHandle::BottomRight:
        bottom = startY + dy;
        break;
    case UiPreviewHandle::Top:
    case UiPreviewHandle::TopLeft:
    case UiPreviewHandle::TopRight:
        top = startY + startH + dy;
        break;
    default:
        break;
    }

    // Min-size clamp with the opposite edge fixed. No pivot.
    if (right - left < kUiPreviewMinSize)
    {
        if (handle == UiPreviewHandle::Left || handle == UiPreviewHandle::TopLeft ||
            handle == UiPreviewHandle::BottomLeft)
        {
            left = right - kUiPreviewMinSize;
        }
        else
        {
            right = left + kUiPreviewMinSize;
        }
    }
    if (top - bottom < kUiPreviewMinSize)
    {
        if (handle == UiPreviewHandle::Bottom || handle == UiPreviewHandle::BottomLeft ||
            handle == UiPreviewHandle::BottomRight)
        {
            bottom = top - kUiPreviewMinSize;
        }
        else
        {
            top = bottom + kUiPreviewMinSize;
        }
    }

    // Shift = aspect lock on corner knobs (cheap); edges stay free.
    const bool isCorner = handle == UiPreviewHandle::TopLeft ||
                          handle == UiPreviewHandle::TopRight ||
                          handle == UiPreviewHandle::BottomLeft ||
                          handle == UiPreviewHandle::BottomRight;
    if (aspectLock && isCorner && startW > 0.f && startH > 0.f)
    {
        const float aspect = startW / startH;
        float w = right - left;
        float h = top - bottom;
        const float relW = std::abs(w - startW) / std::max(startW, 1.f);
        const float relH = std::abs(h - startH) / std::max(startH, 1.f);
        if (relW >= relH)
        {
            h = w / aspect;
            if (handle == UiPreviewHandle::TopLeft || handle == UiPreviewHandle::TopRight)
            {
                top = bottom + h;
            }
            else
            {
                bottom = top - h;
            }
        }
        else
        {
            w = h * aspect;
            if (handle == UiPreviewHandle::TopLeft || handle == UiPreviewHandle::BottomLeft)
            {
                left = right - w;
            }
            else
            {
                right = left + w;
            }
        }
        // Min-size again with opposite edge fixed (mid-recenter would nudge the fixed corner).
        if (right - left < kUiPreviewMinSize)
        {
            if (handle == UiPreviewHandle::Left || handle == UiPreviewHandle::TopLeft ||
                handle == UiPreviewHandle::BottomLeft)
            {
                left = right - kUiPreviewMinSize;
            }
            else
            {
                right = left + kUiPreviewMinSize;
            }
        }
        if (top - bottom < kUiPreviewMinSize)
        {
            if (handle == UiPreviewHandle::Bottom || handle == UiPreviewHandle::BottomLeft ||
                handle == UiPreviewHandle::BottomRight)
            {
                bottom = top - kUiPreviewMinSize;
            }
            else
            {
                top = bottom + kUiPreviewMinSize;
            }
        }
    }

    outX = left;
    outY = bottom;
    outW = right - left;
    outH = top - bottom;
}

} // namespace

void Editor::drawUiPreviewWindow()
{

    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0.f, 0.f));
    ImGui::Begin("UI Preview");
    if (m_prefabEdit && m_prefabEditIsUi)
    {
        drawPrefabEditBanner();
        drawPrefabEditDiscardPopup();
    }

    // Thin toolbar (restore padding) - Interact feeds runtime pointer/text into the preview canvas.
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(8.f, 6.f));
    ImGui::BeginChild("UiPreviewToolbar", ImVec2(0.f, 28.f), false, ImGuiWindowFlags_NoScrollbar);
    {
        bool interact = m_uiPreviewInteract;
        if (ImGui::Checkbox("Interact", &interact))
        {
            if (m_uiPreviewInteract && !interact)
            {
                m_uiPreviewCanvas.cancelPointer();
            }
            m_uiPreviewInteract = interact;
            if (m_uiPreviewInteract)
            {
                endUiPreviewDrag();
                // Align edge detection so the enabling click cannot spuriously leftPressed.
                m_uiPreviewCanvas.syncPointerButtons(input);
            }
        }
        ImGui::SameLine();
        ImGui::TextDisabled(m_uiPreviewInteract
            ? "Click/drag/type in preview (move/resize off)"
            : "Authoring move/resize - enable to test Input/ScrollView");
    }
    ImGui::EndChild();
    ImGui::PopStyleVar();

    const ImVec2 avail = ImGui::GetContentRegionAvail();
    const ImGuiIO& io = ImGui::GetIO();
    int fbW = static_cast<int>(avail.x * io.DisplayFramebufferScale.x + 0.5f);
    int fbH = static_cast<int>(avail.y * io.DisplayFramebufferScale.y + 0.5f);
    if (fbW < 1)
    {
        fbW = 1;
    }
    if (fbH < 1)
    {
        fbH = 1;
    }
    if (avail.x > 1.f && avail.y > 1.f)
    {
        m_uiPreviewFbW = fbW;
        m_uiPreviewFbH = fbH;
    }

    if (!m_uiDocumentOpen)
    {
        ImGui::Dummy(ImVec2(8.f, 8.f));
        ImGui::TextUnformatted("Open or New UI Document to preview.");
    }
    else if (!m_uiPreviewError.empty())
    {
        ImGui::Dummy(ImVec2(8.f, 8.f));
        ImGui::TextColored(ImVec4(1.f, 0.35f, 0.35f, 1.f), "%s", m_uiPreviewError.c_str());
    }
    else if (!m_uiPreviewReady)
    {
        ImGui::Dummy(ImVec2(8.f, 8.f));
        ImGui::TextUnformatted("Building preview...");
    }
    else
    {
        const std::uint64_t texture = renderer().uiPassTextureHandle();
        const ImVec2 contentMin = ImGui::GetCursorScreenPos();
        const ImVec2 contentMax(contentMin.x + avail.x, contentMin.y + avail.y);
        if (texture != 0 && avail.x > 1.f && avail.y > 1.f)
        {
            ImDrawList* drawList = ImGui::GetWindowDrawList();
            // UV flip matches Viewport (GL texture origin is bottom-left).
            drawList->AddImage(
                static_cast<ImTextureID>(texture),
                contentMin,
                contentMax,
                ImVec2(0.f, 1.f),
                ImVec2(1.f, 0.f));

            // Editor-only selection outline + 8 resize knobs (does not mutate runtime style).
            if (uiSelectionActive() &&
                m_selectedUiWidget < static_cast<int>(m_uiDocument.runtimeWidgets.size()))
            {
                const mh::ui::Widget* sel =
                    m_uiDocument.runtimeWidgets[static_cast<std::size_t>(m_selectedUiWidget)].get();
                if (sel)
                {
                    const float cw = m_uiPreviewCanvas.canvasWidth();
                    const float ch = m_uiPreviewCanvas.canvasHeight();
                    if (cw > 0.f && ch > 0.f)
                    {
                        const UiPreviewMap map{contentMin, avail, cw, ch};
                        ImVec2 rmin;
                        ImVec2 rmax;
                        uiPreviewWidgetScreenRect(
                            map, sel->canvasX(), sel->canvasY(), sel->w, sel->h, rmin, rmax);
                        drawList->PushClipRect(contentMin, contentMax, true);
                        drawList->AddRect(
                            rmin, rmax, IM_COL32(80, 180, 255, 255), 0.f, 0, 2.f);

                        static constexpr UiPreviewHandle kKnobs[] = {
                            UiPreviewHandle::Left,
                            UiPreviewHandle::Right,
                            UiPreviewHandle::Bottom,
                            UiPreviewHandle::Top,
                            UiPreviewHandle::BottomLeft,
                            UiPreviewHandle::BottomRight,
                            UiPreviewHandle::TopLeft,
                            UiPreviewHandle::TopRight,
                        };
                        for (UiPreviewHandle handle : kKnobs)
                        {
                            const ImVec2 c = uiPreviewHandleCenter(
                                map, sel->canvasX(), sel->canvasY(), sel->w, sel->h, handle);
                            const ImVec2 kmin(c.x - kUiPreviewKnobHalfPx, c.y - kUiPreviewKnobHalfPx);
                            const ImVec2 kmax(c.x + kUiPreviewKnobHalfPx, c.y + kUiPreviewKnobHalfPx);
                            drawList->AddRectFilled(kmin, kmax, IM_COL32(80, 180, 255, 255));
                            drawList->AddRect(kmin, kmax, IM_COL32(20, 40, 80, 255), 0.f, 0, 1.f);
                        }
                        drawList->PopClipRect();
                    }
                }
            }

            updateUiPreviewDrag(contentMin, avail);
        }
        else
        {
            ImGui::Dummy(ImVec2(8.f, 8.f));
            ImGui::TextUnformatted("Waiting for UI pass texture...");
        }
    }

    ImGui::End();
    ImGui::PopStyleVar();
}

int Editor::mapRuntimeWidgetToDocumentIndex(const mh::ui::Widget* widget) const
{
    if (!widget)
    {
        return -1;
    }
    for (int i = 0; i < static_cast<int>(m_uiDocument.runtimeWidgets.size()); ++i)
    {
        if (m_uiDocument.runtimeWidgets[static_cast<std::size_t>(i)].get() == widget)
        {
            return i;
        }
    }
    return -1;
}

void Editor::applyUiPreviewRect(float x, float y, float w, float h)
{
    if (!uiSelectionActive())
    {
        return;
    }
    mh::ui::DocumentWidget& doc = m_uiDocument.widgets[static_cast<std::size_t>(m_selectedUiWidget)];

    // When anchored, keep offsets in sync with the edited rect so the next applyAnchors
    // bake preserves the pose. Fill always rebakes w/h to canvas.
    mh::ui::Anchor anchor = mh::ui::Anchor::None;
    {
        std::string anchorErr;
        mh::ui::parseAnchor(doc.anchor, anchor, anchorErr);
    }
    // A size drag along a side the anchor stretches is futile: syncUiAnchorOffsets puts the
    // size back, and the offsets carry the position.
    doc.x = x;
    doc.y = y;
    doc.w = w;
    doc.h = h;
    if (anchor != mh::ui::Anchor::None)
    {
        syncUiAnchorOffsets(doc);
    }
    const float applyX = doc.x;
    const float applyY = doc.y;
    const float applyW = doc.w;
    const float applyH = doc.h;
    if (m_selectedUiWidget < static_cast<int>(m_uiDocument.runtimeWidgets.size()))
    {
        mh::ui::Widget* runtime =
            m_uiDocument.runtimeWidgets[static_cast<std::size_t>(m_selectedUiWidget)].get();
        if (runtime)
        {
            runtime->anchorOffsetX = doc.anchorOffsetX;
            runtime->anchorOffsetY = doc.anchorOffsetY;
            runtime->setPosition(applyX, applyY);
            runtime->setSize(applyW, applyH);
        }
    }
}

void Editor::endUiPreviewDrag()
{
    if (m_uiPreviewDrag == UiPreviewDragMode::Move || m_uiPreviewDrag == UiPreviewDragMode::Resize)
    {
        if (uiSelectionActive())
        {
            mh::ui::DocumentWidget& doc =
                m_uiDocument.widgets[static_cast<std::size_t>(m_selectedUiWidget)];
            if (m_uiPreviewDrag == UiPreviewDragMode::Move)
            {
                const float rx = std::round(doc.x);
                const float ry = std::round(doc.y);
                const float rw = std::max(kUiPreviewMinSize, std::round(doc.w));
                const float rh = std::max(kUiPreviewMinSize, std::round(doc.h));
                applyUiPreviewRect(rx, ry, rw, rh);
            }
            else
            {
                // Round moved edges only so opposite-fixed edges do not drift by 1px on release.
                float left = doc.x;
                float right = doc.x + doc.w;
                float bottom = doc.y;
                float top = doc.y + doc.h;
                const UiPreviewHandle handle = m_uiPreviewHandle;
                const bool moveLeft = handle == UiPreviewHandle::Left ||
                                      handle == UiPreviewHandle::TopLeft ||
                                      handle == UiPreviewHandle::BottomLeft;
                const bool moveRight = handle == UiPreviewHandle::Right ||
                                       handle == UiPreviewHandle::TopRight ||
                                       handle == UiPreviewHandle::BottomRight;
                const bool moveBottom = handle == UiPreviewHandle::Bottom ||
                                        handle == UiPreviewHandle::BottomLeft ||
                                        handle == UiPreviewHandle::BottomRight;
                const bool moveTop = handle == UiPreviewHandle::Top ||
                                     handle == UiPreviewHandle::TopLeft ||
                                     handle == UiPreviewHandle::TopRight;
                if (moveLeft)
                {
                    left = std::round(left);
                }
                if (moveRight)
                {
                    right = std::round(right);
                }
                if (moveBottom)
                {
                    bottom = std::round(bottom);
                }
                if (moveTop)
                {
                    top = std::round(top);
                }
                if (right - left < kUiPreviewMinSize)
                {
                    if (moveLeft)
                    {
                        left = right - kUiPreviewMinSize;
                    }
                    else
                    {
                        right = left + kUiPreviewMinSize;
                    }
                }
                if (top - bottom < kUiPreviewMinSize)
                {
                    if (moveBottom)
                    {
                        bottom = top - kUiPreviewMinSize;
                    }
                    else
                    {
                        top = bottom + kUiPreviewMinSize;
                    }
                }
                applyUiPreviewRect(left, bottom, right - left, top - bottom);
            }
        }
    }
    m_uiPreviewDrag = UiPreviewDragMode::None;
    m_uiPreviewHandle = UiPreviewHandle::None;
}

void Editor::updateUiPreviewDrag(const ImVec2& contentMin, const ImVec2& avail)
{
    if (!m_uiPreviewReady || avail.x <= 1.f || avail.y <= 1.f)
    {
        return;
    }

    if (m_uiPreviewInteract)
    {
        // Runtime interaction path (TextInput focus/type, ScrollView drag).
        if (m_uiPreviewDrag != UiPreviewDragMode::None)
        {
            endUiPreviewDrag();
        }
        const ImGuiIO& io = ImGui::GetIO();
        const ImVec2 contentMax(contentMin.x + avail.x, contentMin.y + avail.y);
        const bool previewHovered =
            ImGui::IsWindowHovered() && ImGui::IsMouseHoveringRect(contentMin, contentMax);
        const float cw = m_uiPreviewCanvas.canvasWidth();
        const float ch = m_uiPreviewCanvas.canvasHeight();
        if (cw > 0.f && ch > 0.f)
        {
            const UiPreviewMap map{contentMin, avail, cw, ch};
            float cx = -1.0e8f;
            float cy = -1.0e8f;
            bool leftDown = false;
            if (previewHovered)
            {
                uiPreviewToCanvas(map, m_uiPreviewCanvas, io.MousePos.x, io.MousePos.y, cx, cy);
                leftDown = ImGui::IsMouseDown(ImGuiMouseButton_Left);
            }
            m_uiPreviewCanvas.processPointerAt(cx, cy, leftDown);
            m_uiPreviewCanvas.processText(input, time.deltaTime());
        }
        return;
    }

    const ImGuiIO& io = ImGui::GetIO();
    const ImVec2 contentMax(contentMin.x + avail.x, contentMin.y + avail.y);
    const bool previewHovered =
        ImGui::IsWindowHovered() && ImGui::IsMouseHoveringRect(contentMin, contentMax);
    const float cw = m_uiPreviewCanvas.canvasWidth();
    const float ch = m_uiPreviewCanvas.canvasHeight();
    if (cw <= 0.f || ch <= 0.f)
    {
        return;
    }
    const UiPreviewMap map{contentMin, avail, cw, ch};

    if (m_uiPreviewDrag != UiPreviewDragMode::None)
    {
        if (!ImGui::IsMouseDown(ImGuiMouseButton_Left))
        {
            endUiPreviewDrag();
            return;
        }

        float canvasX = 0.f;
        float canvasY = 0.f;
        uiPreviewToCanvas(map, m_uiPreviewCanvas, io.MousePos.x, io.MousePos.y, canvasX, canvasY);
        const float dx = canvasX - m_uiPreviewDragPressCanvasX;
        const float dy = canvasY - m_uiPreviewDragPressCanvasY;

        if (m_uiPreviewDrag == UiPreviewDragMode::Pending)
        {
            const float sdx = io.MousePos.x - m_uiPreviewDragPressScreen.x;
            const float sdy = io.MousePos.y - m_uiPreviewDragPressScreen.y;
            if ((sdx * sdx + sdy * sdy) <
                (kUiPreviewDragThresholdPx * kUiPreviewDragThresholdPx))
            {
                return;
            }
            m_uiPreviewDrag = UiPreviewDragMode::Move;
        }

        if (m_uiPreviewDrag == UiPreviewDragMode::Move)
        {
            applyUiPreviewRect(
                m_uiPreviewDragStartX + dx,
                m_uiPreviewDragStartY + dy,
                m_uiPreviewDragStartW,
                m_uiPreviewDragStartH);
            return;
        }

        if (m_uiPreviewDrag == UiPreviewDragMode::Resize)
        {
            float nx = m_uiPreviewDragStartX;
            float ny = m_uiPreviewDragStartY;
            float nw = m_uiPreviewDragStartW;
            float nh = m_uiPreviewDragStartH;
            uiPreviewResizeFromHandle(
                m_uiPreviewHandle,
                m_uiPreviewDragStartX,
                m_uiPreviewDragStartY,
                m_uiPreviewDragStartW,
                m_uiPreviewDragStartH,
                dx,
                dy,
                io.KeyShift,
                nx,
                ny,
                nw,
                nh);
            applyUiPreviewRect(nx, ny, nw, nh);
        }
        return;
    }

    if (!previewHovered || !ImGui::IsMouseClicked(ImGuiMouseButton_Left))
    {
        return;
    }

    // Alt+click keeps cycle-select; do not start move/resize.
    if (io.KeyAlt)
    {
        pickUiPreview(contentMin, avail);
        return;
    }

    if (uiSelectionActive() &&
        m_selectedUiWidget < static_cast<int>(m_uiDocument.runtimeWidgets.size()))
    {
        mh::ui::Widget* sel =
            m_uiDocument.runtimeWidgets[static_cast<std::size_t>(m_selectedUiWidget)].get();
        mh::ui::DocumentWidget& doc =
            m_uiDocument.widgets[static_cast<std::size_t>(m_selectedUiWidget)];
        if (sel)
        {
            const UiPreviewHandle handle = uiPreviewHitHandle(
                map, sel->canvasX(), sel->canvasY(), sel->w, sel->h, io.MousePos);
            float pressCx = 0.f;
            float pressCy = 0.f;
            uiPreviewToCanvas(
                map, m_uiPreviewCanvas, io.MousePos.x, io.MousePos.y, pressCx, pressCy);

            auto beginDrag = [&](UiPreviewDragMode mode, UiPreviewHandle h) {
                m_uiPreviewDrag = mode;
                m_uiPreviewHandle = h;
                m_uiPreviewDragPressScreen = io.MousePos;
                m_uiPreviewDragPressCanvasX = pressCx;
                m_uiPreviewDragPressCanvasY = pressCy;
                m_uiPreviewDragStartX = doc.x;
                m_uiPreviewDragStartY = doc.y;
                m_uiPreviewDragStartW = doc.w;
                m_uiPreviewDragStartH = doc.h;
            };

            if (handle != UiPreviewHandle::None)
            {
                beginDrag(UiPreviewDragMode::Resize, handle);
                return;
            }

            ImVec2 rmin;
            ImVec2 rmax;
            uiPreviewWidgetScreenRect(
                map, sel->canvasX(), sel->canvasY(), sel->w, sel->h, rmin, rmax);
            if (io.MousePos.x >= rmin.x && io.MousePos.x <= rmax.x && io.MousePos.y >= rmin.y &&
                io.MousePos.y <= rmax.y)
            {
                // Select-first: body drag only if press is on the already-selected widget.
                beginDrag(UiPreviewDragMode::Pending, UiPreviewHandle::None);
                // A click on it shows it in the UI Hierarchy, as a click that selects does.
                m_revealSelectedUi = true;
                return;
            }
        }
    }

    pickUiPreview(contentMin, avail);
}

void Editor::pickUiPreview(const ImVec2& contentMin, const ImVec2& avail)
{
    if (!m_uiPreviewReady || avail.x <= 1.f || avail.y <= 1.f)
    {
        clearUiSelection();
        return;
    }

    const ImVec2 mouse = ImGui::GetIO().MousePos;
    const float cw = m_uiPreviewCanvas.canvasWidth();
    const float ch = m_uiPreviewCanvas.canvasHeight();
    if (cw <= 0.f || ch <= 0.f)
    {
        clearUiSelection();
        return;
    }

    const UiPreviewMap map{contentMin, avail, cw, ch};
    float cx = 0.f;
    float cy = 0.f;
    uiPreviewToCanvas(map, m_uiPreviewCanvas, mouse.x, mouse.y, cx, cy);
    const float u = (mouse.x - contentMin.x) / avail.x;
    const float v = (mouse.y - contentMin.y) / avail.y;
    if (u < 0.f || u > 1.f || v < 0.f || v > 1.f)
    {
        clearUiSelection();
        return;
    }

    // Authoring exceptions: pick decorative sprites; ignore SoftClip so overhang is selectable.
    constexpr bool kIgnoreRaycastTarget = true;
    constexpr bool kIgnoreClip = true;

    // Shared walk: Panel::pickAll (gates + hitTest), frontmost first.
    const std::vector<mh::ui::Widget*> stacked =
        m_uiPreviewCanvas.panel().pickAll(cx, cy, kIgnoreRaycastTarget, kIgnoreClip);
    std::vector<int> hits;
    hits.reserve(stacked.size());
    for (mh::ui::Widget* w : stacked)
    {
        const int index = mapRuntimeWidgetToDocumentIndex(w);
        if (index >= 0)
        {
            hits.push_back(index);
        }
    }
    if (hits.empty())
    {
        clearUiSelection();
        return;
    }

    const bool altCycle = ImGui::GetIO().KeyAlt;
    if (altCycle)
    {
        // Cycle past current selection among overlapping hits.
        int start = 0;
        if (m_selectedUiWidget >= 0)
        {
            for (int i = 0; i < static_cast<int>(hits.size()); ++i)
            {
                if (hits[static_cast<std::size_t>(i)] == m_selectedUiWidget)
                {
                    start = (i + 1) % static_cast<int>(hits.size());
                    break;
                }
            }
        }
        selectUiWidget(hits[static_cast<std::size_t>(start)]);
        // The UI Hierarchy opens down to it and scrolls to it.
        m_revealSelectedUi = true;
        return;
    }

    selectUiWidget(hits.front());
    m_revealSelectedUi = true;
}

void Editor::drawUiHierarchy()
{
    const bool shown = ImGui::Begin("UI Hierarchy");
    if (m_prefabEdit && !m_prefabEditIsUi)
    {
        m_revealSelectedUi = false;
        ImGui::TextDisabled("Editing a world prefab - use Hierarchy.");
        ImGui::End();
        return;
    }
    if (!m_uiDocumentOpen)
    {
        m_revealSelectedUi = false;
        ImGui::TextUnformatted("No UI document open.");
        ImGui::TextDisabled("File -> New UI Document / Open UI...");
        ImGui::End();
        return;
    }

    const std::string title = m_prefabEdit && m_prefabEditIsUi
                                  ? ("Editing prefab: " + m_prefabEditId)
                                  : (m_uiDocumentPath.empty()
                                         ? (m_uiDocument.name.empty() ? "(unsaved)" : m_uiDocument.name)
                                         : m_uiDocumentPath.filename().string());
    ImGui::TextUnformatted(title.c_str());
    ImGui::SameLine();
    if (ImGui::Button("Sprite"))
    {
        queueUiCreate("sprite");
    }
    ImGui::SameLine();
    if (ImGui::Button("Button"))
    {
        queueUiCreate("button");
    }
    ImGui::SameLine();
    if (ImGui::Button("Input"))
    {
        queueUiCreate("input");
    }
    ImGui::SameLine();
    if (ImGui::Button("Group"))
    {
        queueUiCreate("group");
    }
    if (ImGui::IsItemHovered())
    {
        ImGui::SetTooltip("Draws nothing: holds other widgets, lays them out and moves them together.");
    }
    ImGui::SameLine();
    ImGui::BeginDisabled(m_selectedUiWidget < 0);
    if (ImGui::Button("Delete"))
    {
        queueUiDelete();
    }
    ImGui::EndDisabled();
    ImGui::Separator();

    // Tree by parentId (document order among siblings). Flat when no parentIds.
    // Scene-parity TreeNode flags / DnD / Create+Delete context.
    {
        const int n = static_cast<int>(m_uiDocument.widgets.size());
        std::unordered_map<std::string, int> idToIndex;
        idToIndex.reserve(static_cast<std::size_t>(n));
        for (int i = 0; i < n; ++i)
        {
            const std::string& id = m_uiDocument.widgets[static_cast<std::size_t>(i)].id;
            if (!id.empty())
            {
                idToIndex.emplace(id, i);
            }
        }
        std::vector<std::vector<int>> children(static_cast<std::size_t>(n));
        std::vector<int> roots;
        roots.reserve(static_cast<std::size_t>(n));
        for (int i = 0; i < n; ++i)
        {
            const mh::ui::DocumentWidget& w = m_uiDocument.widgets[static_cast<std::size_t>(i)];
            if (w.parentId.empty())
            {
                roots.push_back(i);
                continue;
            }
            const auto it = idToIndex.find(w.parentId);
            if (it == idToIndex.end() || it->second == i)
            {
                roots.push_back(i); // missing/self -> show as root
            }
            else
            {
                children[static_cast<std::size_t>(it->second)].push_back(i);
            }
        }

        // The widget a click in the preview selected is shown in the tree: the widgets that
        // hold it are opened, and the tree scrolls to it. While the panel is hidden (another
        // tab over it) the tree is not drawn: nothing is opened then, since what is asked
        // of the next item would go to another panel's, and this waits until it is drawn.
        const bool revealing = shown && m_revealSelectedUi && m_selectedUiWidget >= 0 && m_selectedUiWidget < n;
        std::vector<char> holdsSelected(static_cast<std::size_t>(n), 0);
        if (revealing)
        {
            // Up through the parents, as the tree above was made. No more steps than there
            // are widgets: parents that name each other in a ring end there.
            int at = m_selectedUiWidget;
            for (int step = 0; step < n; ++step)
            {
                const std::string& parentId = m_uiDocument.widgets[static_cast<std::size_t>(at)].parentId;
                const auto parent = parentId.empty() ? idToIndex.end() : idToIndex.find(parentId);
                if (parent == idToIndex.end() || parent->second == at)
                {
                    break;
                }
                at = parent->second;
                holdsSelected[static_cast<std::size_t>(at)] = 1;
            }
        }
        if (!m_revealSelectedUi || m_selectedUiWidget < 0 || m_selectedUiWidget >= n)
        {
            m_revealSelectedUi = false;
        }

        std::function<void(int, bool)> drawNode = [&](int index, bool isRoot) {
            const mh::ui::DocumentWidget& w = m_uiDocument.widgets[static_cast<std::size_t>(index)];
            const bool selected = (index == m_selectedUiWidget);
            const bool hasKids = !children[static_cast<std::size_t>(index)].empty();
            ImGuiTreeNodeFlags flags = ImGuiTreeNodeFlags_OpenOnArrow | ImGuiTreeNodeFlags_SpanAvailWidth;
            if (!hasKids)
            {
                flags |= ImGuiTreeNodeFlags_Leaf | ImGuiTreeNodeFlags_NoTreePushOnOpen;
            }
            if (selected)
            {
                flags |= ImGuiTreeNodeFlags_Selected;
            }
            // Scene: DefaultOpen only on roots (not every parent).
            if (isRoot)
            {
                flags |= ImGuiTreeNodeFlags_DefaultOpen;
            }
            const char* label = w.id.empty() ? "(unnamed)" : w.id.c_str();
            // One of the widgets that hold the widget to show: opened, whatever it was.
            if (revealing && holdsSelected[static_cast<std::size_t>(index)])
            {
                ImGui::SetNextItemOpen(true);
            }
            const bool open = ImGui::TreeNodeEx(
                reinterpret_cast<void*>(static_cast<intptr_t>(index + 1)), flags, "%s", label);
            // The widget to show itself: brought into view when it is outside what the panel shows.
            if (revealing && selected && !ImGui::IsItemVisible())
            {
                ImGui::SetScrollHereY(0.5f);
            }
            if (ImGui::IsItemClicked())
            {
                selectUiWidget(index);
            }

            // DnD reparent: drop-on = reparent as last child. Mutate via flush.
            if (ImGui::BeginDragDropSource())
            {
                ImGui::SetDragDropPayload("MH_UI_WIDGET", &index, sizeof(index));
                ImGui::TextUnformatted(label);
                ImGui::EndDragDropSource();
            }
            if (ImGui::BeginDragDropTarget())
            {
                // Green preview only when canReparentUiWidget; invalid targets get no Accept highlight.
                const ImGuiPayload* hovering = ImGui::GetDragDropPayload();
                bool allowDrop = false;
                int sourceIndex = -1;
                if (hovering && hovering->IsDataType("MH_UI_WIDGET") &&
                    hovering->DataSize == sizeof(int))
                {
                    sourceIndex = *static_cast<const int*>(hovering->Data);
                    allowDrop = canReparentUiWidget(sourceIndex, index, nullptr);
                }
                if (allowDrop)
                {
                    if (const ImGuiPayload* payload = ImGui::AcceptDragDropPayload("MH_UI_WIDGET"))
                    {
                        if (payload->IsDelivery() && payload->DataSize == sizeof(int))
                        {
                            sourceIndex = *static_cast<const int*>(payload->Data);
                            queueUiReparent(sourceIndex, index);
                        }
                    }
                }
                // Accept only when peek says UI.
                if (prefabDropKindMatches(hovering, true))
                {
                    if (const ImGuiPayload* payload = ImGui::AcceptDragDropPayload("MH_PREFAB"))
                    {
                        if (payload->IsDelivery() && payload->DataSize > 0)
                        {
                            const char* prefabId = static_cast<const char*>(payload->Data);
                            tryDropPrefab(prefabId, true, nullptr, nullptr, index);
                        }
                    }
                }
                ImGui::EndDragDropTarget();
            }

            if (ImGui::BeginPopupContextItem())
            {
                selectUiWidget(index);
                if (ImGui::BeginMenu("Create"))
                {
                    if (ImGui::MenuItem("Sprite"))
                    {
                        queueUiCreate("sprite");
                    }
                    if (ImGui::MenuItem("Button"))
                    {
                        queueUiCreate("button");
                    }
                    if (ImGui::MenuItem("Toggle"))
                    {
                        queueUiCreate("toggle");
                    }
                    if (ImGui::MenuItem("Slider"))
                    {
                        queueUiCreate("slider");
                    }
                    if (ImGui::MenuItem("Puppet"))
                    {
                        queueUiCreate("puppet");
                    }
                    if (ImGui::MenuItem("Video"))
                    {
                        queueUiCreate("video");
                    }
                    if (ImGui::MenuItem("Label"))
                    {
                        queueUiCreate("label");
                    }
                    if (ImGui::MenuItem("ScrollView"))
                    {
                        queueUiCreate("scrollview");
                    }
                    if (ImGui::MenuItem("Input"))
                    {
                        queueUiCreate("input");
                    }
                    if (ImGui::MenuItem("Group"))
                    {
                        queueUiCreate("group");
                    }
                    ImGui::EndMenu();
                }
                if (ImGui::MenuItem("Save as Prefab"))
                {
                    saveSelectedUiPrefab();
                }
                if (ImGui::MenuItem("Delete"))
                {
                    queueUiDelete();
                }
                ImGui::EndPopup();
            }

            if (hasKids && open)
            {
                for (int child : children[static_cast<std::size_t>(index)])
                {
                    drawNode(child, false);
                }
                ImGui::TreePop();
            }
        };

        for (int root : roots)
        {
            drawNode(root, true);
        }
        if (shown)
        {
            m_revealSelectedUi = false;
        }

        // Drop-to-root: Scene Hierarchy has no empty-background unparent; UI Hierarchy
        // accepts MH_UI_WIDGET on trailing empty zone => clear parentId (last among roots).
        {
            const ImGuiPayload* hovering = ImGui::GetDragDropPayload();
            const bool showHint =
                hovering
                && ((hovering->IsDataType("MH_UI_WIDGET") && hovering->DataSize == sizeof(int))
                    || (hovering->IsDataType("MH_PREFAB") && hovering->DataSize > 0));
            if (showHint)
            {
                if (hovering->IsDataType("MH_PREFAB"))
                {
                    ImGui::TextDisabled("Drop UI prefab here (canvas root)");
                }
                else
                {
                    ImGui::TextDisabled("Drop here to unparent (root)");
                }
            }
            const float dropH = ImMax(28.0f, ImGui::GetContentRegionAvail().y);
            ImGui::InvisibleButton("##ui_hier_root_drop", ImVec2(-1.0f, dropH));
            if (ImGui::BeginDragDropTarget())
            {
                bool allowDrop = false;
                int sourceIndex = -1;
                if (hovering && hovering->IsDataType("MH_UI_WIDGET") &&
                    hovering->DataSize == sizeof(int))
                {
                    sourceIndex = *static_cast<const int*>(hovering->Data);
                    allowDrop = canReparentUiWidget(sourceIndex, -1, nullptr);
                }
                if (allowDrop)
                {
                    if (const ImGuiPayload* payload =
                            ImGui::AcceptDragDropPayload("MH_UI_WIDGET"))
                    {
                        if (payload->IsDelivery() && payload->DataSize == sizeof(int))
                        {
                            sourceIndex = *static_cast<const int*>(payload->Data);
                            queueUiReparent(sourceIndex, -1);
                        }
                    }
                }
                // Accept only when peek says UI.
                if (prefabDropKindMatches(hovering, true))
                {
                    if (const ImGuiPayload* payload = ImGui::AcceptDragDropPayload("MH_PREFAB"))
                    {
                        if (payload->IsDelivery() && payload->DataSize > 0)
                        {
                            const char* prefabId = static_cast<const char*>(payload->Data);
                            tryDropPrefab(prefabId, true, nullptr, nullptr, -1);
                        }
                    }
                }
                ImGui::EndDragDropTarget();
            }
        }
    }
    ImGui::End();
}

namespace editor_detail
{
void copyToEditBuffer(char* buf, std::size_t size, const std::string& value)
{
    const std::size_t n = value.size() < size - 1 ? value.size() : size - 1;
    value.copy(buf, n);
    buf[n] = '\0';
}

bool editColor3(const char* label, mh::vector3& color)
{
    float rgb[3] = {color.x, color.y, color.z};
    if (ImGui::ColorEdit3(label, rgb))
    {
        color = {rgb[0], rgb[1], rgb[2]};
        return true;
    }
    return false;
}
} // namespace

void Editor::drawUiAtlasAuthoring()
{
    ImGui::TextUnformatted("Atlases");
    ImGui::Text("Count: %d", static_cast<int>(m_uiDocument.atlases.size()));

    if (ImGui::Button("Add atlas"))
    {
        requestCreateUiAtlas(false);
    }
    ImGui::SameLine();
    const bool atlasSelected =
        m_selectedUiAtlas >= 0 && m_selectedUiAtlas < static_cast<int>(m_uiDocument.atlases.size());
    ImGui::BeginDisabled(!atlasSelected);
    if (ImGui::Button("Delete atlas") && atlasSelected)
    {
        const std::string removedId = m_uiDocument.atlases[static_cast<std::size_t>(m_selectedUiAtlas)].id;
        int refs = 0;
        for (const mh::ui::DocumentWidget& w : m_uiDocument.widgets)
        {
            if (w.atlas == removedId)
            {
                ++refs;
            }
        }
        m_uiDocument.atlases.erase(
            m_uiDocument.atlases.begin() + static_cast<std::ptrdiff_t>(m_selectedUiAtlas));
        m_selectedUiAtlas = -1;
        m_selectedUiSprite = -1;
        m_uiEditAtlasIndex = -1;
        m_uiEditSpriteIndex = -1;
        markUiPreviewDirty();
        if (refs > 0)
        {
            setStatus(
                "Deleted atlas '" + removedId + "' (" + std::to_string(refs) +
                    " widgets still reference it)",
                4.0);
        }
        else
        {
            setStatus("Deleted atlas '" + removedId + "'", 3.0);
        }
    }
    ImGui::EndDisabled();

    const bool atlasOk =
        m_selectedUiAtlas >= 0 && m_selectedUiAtlas < static_cast<int>(m_uiDocument.atlases.size());

    ImGui::BeginChild("UiAtlasList", ImVec2(0.f, 100.f), true);
    for (int i = 0; i < static_cast<int>(m_uiDocument.atlases.size()); ++i)
    {
        const mh::ui::DocumentAtlas& a = m_uiDocument.atlases[static_cast<std::size_t>(i)];
        const bool selected = (i == m_selectedUiAtlas);
        const std::string label = a.id.empty() ? "(unnamed)" : a.id;
        if (ImGui::Selectable((label + "##i" + std::to_string(i)).c_str(), selected))
        {
            m_selectedUiAtlas = i;
            m_selectedUiSprite = -1;
            m_uiEditAtlasIndex = -1;
            m_uiEditSpriteIndex = -1;
        }
    }
    ImGui::EndChild();

    if (!atlasOk)
    {
        ImGui::TextDisabled("Select an atlas to edit image and sprites.");
        return;
    }

    mh::ui::DocumentAtlas& atlas = m_uiDocument.atlases[static_cast<std::size_t>(m_selectedUiAtlas)];
    if (m_uiEditAtlasIndex != m_selectedUiAtlas)
    {
        m_uiEditAtlasIndex = m_selectedUiAtlas;
        copyToEditBuffer(m_uiAtlasIdEdit, sizeof(m_uiAtlasIdEdit), atlas.id);
        m_uiEditSpriteIndex = -1;
    }

    if (ImGui::InputText("Atlas id", m_uiAtlasIdEdit, sizeof(m_uiAtlasIdEdit)))
    {
        // Apply live only when unique; otherwise wait for deactivate restore.
        const std::string candidate = m_uiAtlasIdEdit;
        bool clash = candidate.empty();
        if (!clash)
        {
            for (int i = 0; i < static_cast<int>(m_uiDocument.atlases.size()); ++i)
            {
                if (i == m_selectedUiAtlas)
                {
                    continue;
                }
                if (m_uiDocument.atlases[static_cast<std::size_t>(i)].id == candidate)
                {
                    clash = true;
                    break;
                }
            }
        }
        if (!clash && candidate != atlas.id)
        {
            const std::string oldId = atlas.id;
            atlas.id = candidate;
            remapWidgetsAtlasId(oldId, candidate);
            markUiPreviewDirty();
        }
    }
    if (ImGui::IsItemDeactivatedAfterEdit())
    {
        const std::string candidate = m_uiAtlasIdEdit;
        bool clash = candidate.empty();
        if (!clash)
        {
            for (int i = 0; i < static_cast<int>(m_uiDocument.atlases.size()); ++i)
            {
                if (i == m_selectedUiAtlas)
                {
                    continue;
                }
                if (m_uiDocument.atlases[static_cast<std::size_t>(i)].id == candidate)
                {
                    clash = true;
                    break;
                }
            }
        }
        if (clash)
        {
            copyToEditBuffer(m_uiAtlasIdEdit, sizeof(m_uiAtlasIdEdit), atlas.id);
            setStatus(
                candidate.empty() ? "Atlas id cannot be empty" : ("Atlas id '" + candidate + "' already used"),
                3.0);
        }
        else if (candidate != atlas.id)
        {
            const std::string oldId = atlas.id;
            atlas.id = candidate;
            remapWidgetsAtlasId(oldId, candidate);
            markUiPreviewDirty();
        }
    }

    ImGui::Text("Sheet: %s", atlas.image.empty() ? "(none)" : atlas.image.c_str());
    if (atlas.image.empty())
    {
        if (ImGui::Button("Create blank sheet..."))
        {
            requestCreateBlankSheetForSelectedAtlas();
        }
    }
    {
        int texW = 0;
        int texH = 0;
        const auto atlasIt = m_uiDocument.runtimeAtlases.find(atlas.id);
        if (atlasIt != m_uiDocument.runtimeAtlases.end() && atlasIt->second)
        {
            texW = atlasIt->second->textureWidth();
            texH = atlasIt->second->textureHeight();
        }
        if (texW <= 0 || texH <= 0)
        {
            const std::filesystem::path sheetPath = uiAtlasSheetAbsolutePath(atlas);
            mh::Image probe;
            if (!sheetPath.empty() && mh::loadImage(sheetPath, probe, mh::ColorSpace::sRGB))
            {
                texW = probe.width;
                texH = probe.height;
            }
        }
        if (texW > 0 && texH > 0)
        {
            ImGui::TextDisabled("Size: %dx%d", texW, texH);
        }
        else
        {
            ImGui::TextDisabled("Size: unknown (sheet not loaded)");
        }
    }

    ImGui::Separator();
    ImGui::TextUnformatted("Sprites");
    ImGui::BeginDisabled(atlas.image.empty());
    if (ImGui::Button("Add sprite"))
    {
        addUiSpritePacked(atlas);
    }
    ImGui::EndDisabled();
    ImGui::SameLine();
    const bool spriteSelected =
        m_selectedUiSprite >= 0 && m_selectedUiSprite < static_cast<int>(atlas.sprites.size());
    ImGui::BeginDisabled(!spriteSelected);
    if (ImGui::Button("Delete sprite") && spriteSelected)
    {
        const std::string removed = atlas.sprites[static_cast<std::size_t>(m_selectedUiSprite)].name;
        int refs = 0;
        for (const mh::ui::DocumentWidget& w : m_uiDocument.widgets)
        {
            if (w.atlas != atlas.id)
            {
                continue;
            }
            if (w.sprite == removed || w.hoverSprite == removed || w.pressedSprite == removed ||
                w.disabledSprite == removed || w.onSprite == removed || w.offSprite == removed)
            {
                ++refs;
            }
        }
        atlas.sprites.erase(atlas.sprites.begin() + static_cast<std::ptrdiff_t>(m_selectedUiSprite));
        m_selectedUiSprite = -1;
        m_uiEditSpriteIndex = -1;
        markUiPreviewDirty();
        if (refs > 0)
        {
            setStatus(
                "Deleted sprite '" + removed + "' (" + std::to_string(refs) +
                    " widgets still reference it)",
                4.0);
        }
    }
    ImGui::EndDisabled();

    const bool spriteOk =
        m_selectedUiSprite >= 0 && m_selectedUiSprite < static_cast<int>(atlas.sprites.size());

    ImGui::BeginChild("UiSpriteList", ImVec2(0.f, 120.f), true);
    for (int i = 0; i < static_cast<int>(atlas.sprites.size()); ++i)
    {
        const mh::ui::SpriteData& s = atlas.sprites[static_cast<std::size_t>(i)];
        const bool selected = (i == m_selectedUiSprite);
        const std::string label = s.name.empty() ? "(unnamed)" : s.name;
        if (ImGui::Selectable((label + "##spr" + std::to_string(i)).c_str(), selected))
        {
            m_selectedUiSprite = i;
            m_uiEditSpriteIndex = -1;
        }
    }
    ImGui::EndChild();

    if (!spriteOk)
    {
        ImGui::TextDisabled("Select a sprite to edit rect and borders.");
        return;
    }

    mh::ui::SpriteData& spr = atlas.sprites[static_cast<std::size_t>(m_selectedUiSprite)];
    if (m_uiEditSpriteIndex != m_selectedUiSprite)
    {
        m_uiEditSpriteIndex = m_selectedUiSprite;
        copyToEditBuffer(m_uiSpriteNameEdit, sizeof(m_uiSpriteNameEdit), spr.name);
    }

    if (ImGui::InputText("Sprite name", m_uiSpriteNameEdit, sizeof(m_uiSpriteNameEdit)))
    {
        const std::string candidate = m_uiSpriteNameEdit;
        bool clash = candidate.empty();
        if (!clash)
        {
            for (int i = 0; i < static_cast<int>(atlas.sprites.size()); ++i)
            {
                if (i == m_selectedUiSprite)
                {
                    continue;
                }
                if (atlas.sprites[static_cast<std::size_t>(i)].name == candidate)
                {
                    clash = true;
                    break;
                }
            }
        }
        if (!clash && candidate != spr.name)
        {
            const std::string oldName = spr.name;
            spr.name = candidate;
            remapWidgetsSpriteName(atlas.id, oldName, candidate);
            markUiPreviewDirty();
        }
    }
    if (ImGui::IsItemDeactivatedAfterEdit())
    {
        const std::string candidate = m_uiSpriteNameEdit;
        bool clash = candidate.empty();
        if (!clash)
        {
            for (int i = 0; i < static_cast<int>(atlas.sprites.size()); ++i)
            {
                if (i == m_selectedUiSprite)
                {
                    continue;
                }
                if (atlas.sprites[static_cast<std::size_t>(i)].name == candidate)
                {
                    clash = true;
                    break;
                }
            }
        }
        if (clash)
        {
            copyToEditBuffer(m_uiSpriteNameEdit, sizeof(m_uiSpriteNameEdit), spr.name);
            setStatus(
                candidate.empty() ? "Sprite name cannot be empty"
                                  : ("Sprite name '" + candidate + "' already used in this atlas"),
                3.0);
        }
        else if (candidate != spr.name)
        {
            const std::string oldName = spr.name;
            spr.name = candidate;
            remapWidgetsSpriteName(atlas.id, oldName, candidate);
            markUiPreviewDirty();
        }
    }

    int rect[4] = {spr.x, spr.y, spr.w, spr.h};
    if (ImGui::DragInt4("Rect (x,y,w,h)", rect, 1.f, 0, 16384))
    {
        spr.x = rect[0];
        spr.y = rect[1];
        spr.w = rect[2];
        spr.h = rect[3];
        markUiPreviewDirty();
    }
    int borders[4] = {spr.borderL, spr.borderR, spr.borderT, spr.borderB};
    if (ImGui::DragInt4("Border (L,R,T,B)", borders, 1.f, 0, 16384))
    {
        spr.borderL = borders[0];
        spr.borderR = borders[1];
        spr.borderT = borders[2];
        spr.borderB = borders[3];
        markUiPreviewDirty();
    }

    // Read-only derived UVs matching runtime spriteUv (unflipped stb->GPU; v=0 = image top). Storage stays int xywh.
    int texW = 0;
    int texH = 0;
    const auto atlasIt = m_uiDocument.runtimeAtlases.find(atlas.id);
    if (atlasIt != m_uiDocument.runtimeAtlases.end() && atlasIt->second)
    {
        texW = atlasIt->second->textureWidth();
        texH = atlasIt->second->textureHeight();
    }
    if (texW > 0 && texH > 0)
    {
        const float tw = static_cast<float>(texW);
        const float th = static_cast<float>(texH);
        const float u0 = static_cast<float>(spr.x) / tw;
        const float u1 = static_cast<float>(spr.x + spr.w) / tw;
        const float v1 = static_cast<float>(spr.y) / th;
        const float v0 = static_cast<float>(spr.y + spr.h) / th;
        ImGui::TextDisabled("UV (derived): u0=%.4f v0=%.4f u1=%.4f v1=%.4f  [%dx%d]", u0, v0, u1, v1, texW, texH);
    }
    else
    {
        ImGui::TextDisabled("UV (derived): unavailable (sheet size unknown until preview loads)");
    }
}

void Editor::drawUiAtlasPanel()
{
    ImGui::Begin("UI Atlas");
    if (!m_uiDocumentOpen)
    {
        ImGui::TextUnformatted("No UI document open.");
        ImGui::TextDisabled("File -> New UI Document / Open UI...");
        drawNewUiAtlasPopup();
        ImGui::End();
        return;
    }
    drawUiAtlasAuthoring();
    drawNewUiAtlasPopup();
    ImGui::End();
}

void Editor::drawUiInspector()
{
    if (!m_uiDocumentOpen)
    {
        ImGui::TextUnformatted("No UI document open.");
        return;
    }

    auto markPreviewIfEdited = [this]() {
        if (ImGui::IsItemDeactivatedAfterEdit())
        {
            markUiPreviewDirty();
        }
    };

    if (!uiSelectionActive())
    {
        if (!drawElementTitleBar("UI Document", false).open)
        {
            return;
        }
        if (ImGui::InputText("Name", m_uiDocNameEdit, sizeof(m_uiDocNameEdit)))
        {
            m_uiDocument.name = m_uiDocNameEdit;
        }
        markPreviewIfEdited();
        ImGui::DragInt("Reference height", &m_uiDocument.referenceHeight, 1, 1, 8192);
        markPreviewIfEdited();
        if (ImGui::Checkbox("Modal", &m_uiDocument.modal))
        {
            markUiPreviewDirty();
        }
        ImGui::DragFloat("Drag threshold", &m_uiDocument.dragThreshold, 0.25f, 0.f, 64.f);
        markPreviewIfEdited();
        ImGui::DragFloat("Tooltip delay", &m_uiDocument.tooltipDelay, 0.01f, 0.f, 10.f);
        markPreviewIfEdited();
        ImGui::TextDisabled("0 = show tip same frame after pointer (UiTip1).");
        // The tip's box: a sprite of one of the document's atlases (none = text alone).
        {
            const char* atlasPreview = m_uiDocument.tooltipAtlas.empty() ? "(none)" : m_uiDocument.tooltipAtlas.c_str();
            if (ImGui::BeginCombo("Tooltip atlas", atlasPreview))
            {
                if (ImGui::Selectable("(none)", m_uiDocument.tooltipAtlas.empty()))
                {
                    m_uiDocument.tooltipAtlas.clear();
                    m_uiDocument.tooltipSprite.clear();
                    markUiPreviewDirty();
                }
                for (const mh::ui::DocumentAtlas& a : m_uiDocument.atlases)
                {
                    if (ImGui::Selectable(a.id.c_str(), a.id == m_uiDocument.tooltipAtlas) && a.id != m_uiDocument.tooltipAtlas)
                    {
                        m_uiDocument.tooltipAtlas = a.id;
                        m_uiDocument.tooltipSprite = a.sprites.empty() ? "" : a.sprites.front().name;
                        markUiPreviewDirty();
                    }
                }
                ImGui::EndCombo();
            }
            const mh::ui::DocumentAtlas* tipAtlas = nullptr;
            for (const mh::ui::DocumentAtlas& a : m_uiDocument.atlases)
            {
                if (a.id == m_uiDocument.tooltipAtlas)
                {
                    tipAtlas = &a;
                }
            }
            if (tipAtlas)
            {
                const char* spritePreview = m_uiDocument.tooltipSprite.empty() ? "(none)" : m_uiDocument.tooltipSprite.c_str();
                if (ImGui::BeginCombo("Tooltip sprite", spritePreview))
                {
                    for (const mh::ui::SpriteData& s : tipAtlas->sprites)
                    {
                        if (ImGui::Selectable(s.name.c_str(), s.name == m_uiDocument.tooltipSprite) && s.name != m_uiDocument.tooltipSprite)
                        {
                            m_uiDocument.tooltipSprite = s.name;
                            markUiPreviewDirty();
                        }
                    }
                    ImGui::EndCombo();
                }
            }
        }
        ImGui::Separator();
        if (ImGui::Checkbox("Clipping", &m_uiDocument.clipping))
        {
            markUiPreviewDirty();
        }
        float clipCenter[2] = {m_uiDocument.clipCenter.x, m_uiDocument.clipCenter.y};
        if (ImGui::DragFloat2("Clip center", clipCenter, 1.f))
        {
            m_uiDocument.clipCenter.x = clipCenter[0];
            m_uiDocument.clipCenter.y = clipCenter[1];
        }
        markPreviewIfEdited();
        float clipSize[2] = {m_uiDocument.clipSize.x, m_uiDocument.clipSize.y};
        if (ImGui::DragFloat2("Clip size", clipSize, 1.f, 0.f, 8192.f))
        {
            m_uiDocument.clipSize.x = clipSize[0];
            m_uiDocument.clipSize.y = clipSize[1];
        }
        markPreviewIfEdited();
        float clipOffset[2] = {m_uiDocument.clipOffset.x, m_uiDocument.clipOffset.y};
        if (ImGui::DragFloat2("Clip offset", clipOffset, 1.f))
        {
            m_uiDocument.clipOffset.x = clipOffset[0];
            m_uiDocument.clipOffset.y = clipOffset[1];
        }
        markPreviewIfEdited();
        if (m_uiDocument.clipping)
        {
            if (ImGui::Checkbox("Occlude outside clicks", &m_uiDocument.clipOcclude))
            {
                markUiPreviewDirty();
            }
            ImGui::TextDisabled("A widget outside the rect keeps the click and does not run it.");
        }
        ImGui::TextDisabled("Hard-rect SoftClip (GPU scissor + pick). Size <= 0 disables draw/pick while on.");
        ImGui::Separator();
        ImGui::Text("Widgets: %d", static_cast<int>(m_uiDocument.widgets.size()));
        if (m_uiDocumentPath.empty())
        {
            ImGui::TextDisabled("Path: (unsaved)");
        }
        else
        {
            ImGui::TextWrapped("Path: %s", m_uiDocumentPath.string().c_str());
        }
        ImGui::Separator();
        ImGui::TextDisabled("Atlas / sprite authoring lives in the UI Atlas panel.");
        return;
    }

    mh::ui::DocumentWidget& w = m_uiDocument.widgets[static_cast<std::size_t>(m_selectedUiWidget)];
    if (m_uiEditWidgetIndex != m_selectedUiWidget)
    {
        m_uiEditWidgetIndex = m_selectedUiWidget;
        copyToEditBuffer(m_uiIdEdit, sizeof(m_uiIdEdit), w.id);
        copyToEditBuffer(m_uiOnClickEdit, sizeof(m_uiOnClickEdit), w.onClick);
        copyToEditBuffer(m_uiOnChangedEdit, sizeof(m_uiOnChangedEdit), w.onChanged);
        copyToEditBuffer(m_uiGroupEdit, sizeof(m_uiGroupEdit), w.group);
        copyToEditBuffer(m_uiTextEdit, sizeof(m_uiTextEdit), w.text);
        copyToEditBuffer(m_uiFontEdit, sizeof(m_uiFontEdit), w.font);
        copyToEditBuffer(m_uiPlaceholderEdit, sizeof(m_uiPlaceholderEdit), w.placeholder);
        copyToEditBuffer(m_uiOnSubmitEdit, sizeof(m_uiOnSubmitEdit), w.onSubmit);
        copyToEditBuffer(m_uiTooltipEdit, sizeof(m_uiTooltipEdit), w.tooltip);
        copyToEditBuffer(m_uiTextKeyEdit, sizeof(m_uiTextKeyEdit), w.textKey);
        copyToEditBuffer(m_uiPlaceholderKeyEdit, sizeof(m_uiPlaceholderKeyEdit), w.placeholderKey);
        copyToEditBuffer(m_uiTooltipKeyEdit, sizeof(m_uiTooltipKeyEdit), w.tooltipKey);
    }

    ImGui::PushID(m_selectedUiWidget);
    const bool widgetOpen =
        drawElementTitleBar(w.type.empty() ? "Widget" : w.type.c_str(), false).open;
    ImGui::PopID();
    if (!widgetOpen)
    {
        return;
    }
    if (ImGui::InputText("Id", m_uiIdEdit, sizeof(m_uiIdEdit)))
    {
        // Apply live only when unique; remap inbound parentId / ScrollView content.
        const std::string candidate = m_uiIdEdit;
        bool clash = candidate.empty();
        if (!clash)
        {
            for (int i = 0; i < static_cast<int>(m_uiDocument.widgets.size()); ++i)
            {
                if (i == m_selectedUiWidget)
                {
                    continue;
                }
                if (m_uiDocument.widgets[static_cast<std::size_t>(i)].id == candidate)
                {
                    clash = true;
                    break;
                }
            }
        }
        if (!clash && candidate != w.id)
        {
            const std::string oldId = w.id;
            w.id = candidate;
            remapWidgetsWidgetId(oldId, candidate);
            markUiPreviewDirty();
        }
    }
    if (ImGui::IsItemDeactivatedAfterEdit())
    {
        const std::string candidate = m_uiIdEdit;
        bool clash = candidate.empty();
        if (!clash)
        {
            for (int i = 0; i < static_cast<int>(m_uiDocument.widgets.size()); ++i)
            {
                if (i == m_selectedUiWidget)
                {
                    continue;
                }
                if (m_uiDocument.widgets[static_cast<std::size_t>(i)].id == candidate)
                {
                    clash = true;
                    break;
                }
            }
        }
        if (clash)
        {
            copyToEditBuffer(m_uiIdEdit, sizeof(m_uiIdEdit), w.id);
            setStatus(
                candidate.empty() ? "Widget id cannot be empty"
                                  : ("Widget id '" + candidate + "' already used"),
                3.0);
        }
        else if (candidate != w.id)
        {
            const std::string oldId = w.id;
            w.id = candidate;
            remapWidgetsWidgetId(oldId, candidate);
            markUiPreviewDirty();
        }
    }
    // Parent combo: None + other widget ids; reject self/cycle.
    {
        const char* preview = w.parentId.empty() ? "(None)" : w.parentId.c_str();
        if (ImGui::BeginCombo("Parent", preview))
        {
            const bool noneSelected = w.parentId.empty();
            if (ImGui::Selectable("(None)", noneSelected))
            {
                if (!w.parentId.empty())
                {
                    if (!convertUiWidgetPoseForReparent(w, std::string{}))
                    {
                        setStatus("Reparent pose convert failed", 3.0);
                    }
                    else
                    {
                        const std::string oldParentId = w.parentId;
                        w.parentId.clear();
                        syncUiAnchorOffsets(w);
                        // Parent combo unparent - refresh old ScrollView content.
                        syncScrollContentFromChildren(oldParentId);
                        markUiPreviewDirty();
                    }
                }
            }
            if (noneSelected)
            {
                ImGui::SetItemDefaultFocus();
            }
            for (std::size_t i = 0; i < m_uiDocument.widgets.size(); ++i)
            {
                const mh::ui::DocumentWidget& other = m_uiDocument.widgets[i];
                if (other.id.empty() || static_cast<int>(i) == m_selectedUiWidget)
                {
                    continue;
                }
                // Reject if other is a descendant of w (would cycle).
                bool wouldCycle = false;
                {
                    std::string cur = other.parentId;
                    int guard = 0;
                    while (!cur.empty() && guard++ < 256)
                    {
                        if (cur == w.id)
                        {
                            wouldCycle = true;
                            break;
                        }
                        std::string next;
                        for (const auto& cand : m_uiDocument.widgets)
                        {
                            if (cand.id == cur)
                            {
                                next = cand.parentId;
                                break;
                            }
                        }
                        cur = next;
                    }
                }
                if (wouldCycle)
                {
                    continue;
                }
                const bool sel = (w.parentId == other.id);
                if (ImGui::Selectable(other.id.c_str(), sel))
                {
                    if (w.parentId != other.id)
                    {
                        if (!convertUiWidgetPoseForReparent(w, other.id))
                        {
                            setStatus("Reparent pose convert failed", 3.0);
                        }
                        else
                        {
                            const std::string oldParentId = w.parentId;
                            w.parentId = other.id;
                            syncUiAnchorOffsets(w);
                            // Parent combo - refresh old and new ScrollView content.
                            syncScrollContentFromChildren(oldParentId);
                            syncScrollContentFromChildren(other.id);
                            markUiPreviewDirty();
                        }
                    }
                }
                if (sel)
                {
                    ImGui::SetItemDefaultFocus();
                }
            }
            ImGui::EndCombo();
        }
        ImGui::TextDisabled("x,y local to parent when parented; canvas-absolute when root.");
    }
    ImGui::DragInt("Depth", &w.depth, 1, -1000, 1000);
    markPreviewIfEdited();
    float rect[4] = {w.x, w.y, w.w, w.h};
    if (ImGui::DragFloat4("Rect (x,y,w,h)", rect, 1.f))
    {
        w.x = rect[0];
        w.y = rect[1];
        w.w = rect[2];
        w.h = rect[3];
        // Keep anchor offsets coherent with Rect edits (same as preview drag).
        syncUiAnchorOffsets(w);
    }
    markPreviewIfEdited();
    ImGui::DragFloat("Alpha", &w.alpha, 0.01f, 0.f, 1.f);
    markPreviewIfEdited();
    // Button/Toggle/Slider drive tint from state colors; ScrollView has empty onFill.
    if (w.type != "button" && w.type != "toggle" && w.type != "slider" && w.type != "scrollview")
    {
        if (editColor3("Color", w.color))
        {
            markUiPreviewDirty();
        }
    }
    else if (w.type == "scrollview")
    {
        ImGui::TextDisabled("Color: ScrollView has no fill (backdrop/content hold tint).");
    }
    else
    {
        ImGui::TextDisabled("Color: use state colors below (Normal/Hover/...).");
    }
    if (ImGui::Checkbox("Visible", &w.visible))
    {
        markUiPreviewDirty();
    }
    if (ImGui::Checkbox("Raycast", &w.raycastTarget))
    {
        markUiPreviewDirty();
    }
    if (ImGui::Checkbox("Enabled", &w.enabled))
    {
        markUiPreviewDirty();
    }
    if (ImGui::InputText("Tooltip", m_uiTooltipEdit, sizeof(m_uiTooltipEdit)))
    {
        w.tooltip = m_uiTooltipEdit;
        markUiPreviewDirty();
    }
    markPreviewIfEdited();
    if (drawUiLocaleKeyField("Tooltip key", m_uiTooltipKeyEdit, sizeof(m_uiTooltipKeyEdit), w.tooltipKey))
    {
        markUiPreviewDirty();
    }

    {
        ImGui::Separator();
        ImGui::TextUnformatted("Color effects");
        float tint[3] = {w.uiFxColor.x, w.uiFxColor.y, w.uiFxColor.z};
        if (ImGui::ColorEdit3("Tint", tint))
        {
            w.uiFxColor = {tint[0], tint[1], tint[2]};
            markUiPreviewDirty();
        }
        struct UiFxChoice
        {
            const char* name;
            mh::SpriteFx id;
        };
        const UiFxChoice choices[] = {
            {"none", mh::SpriteFx::None},
            {"fade", mh::SpriteFx::Fade},
            {"hue", mh::SpriteFx::Hue},
            {"hit", mh::SpriteFx::Hit},
            {"negative", mh::SpriteFx::Negative},
            {"greyscale", mh::SpriteFx::Greyscale},
            {"posterize", mh::SpriteFx::Posterize},
            {"flicker", mh::SpriteFx::Flicker},
            {"contrast", mh::SpriteFx::Contrast},
            {"alphaCutoff", mh::SpriteFx::AlphaCutoff},
            {"alphaRound", mh::SpriteFx::AlphaRound},
            {"changeColor", mh::SpriteFx::ChangeColor},
        };
        const char* labels[] = {
            "none", "fade", "hue", "hit", "negative", "greyscale", "posterize",
            "flicker", "contrast", "alphaCutoff", "alphaRound", "changeColor",
        };
        constexpr int choiceCount = static_cast<int>(sizeof(choices) / sizeof(choices[0]));
        for (int slot = 0; slot < mh::Sprite::kMaxSpriteFx; ++slot)
        {
            ImGui::PushID(slot + 700);
            int index = 0;
            for (int choice = 0; choice < choiceCount; ++choice)
            {
                if (choices[choice].id == w.uiFx[slot].id)
                {
                    index = choice;
                    break;
                }
            }
            const std::string effectLabel = "Color effect " + std::to_string(slot + 1);
            if (ImGui::Combo(effectLabel.c_str(), &index, labels, choiceCount))
            {
                w.uiFx[slot].id = choices[index].id;
                markUiPreviewDirty();
            }
            ImGui::DragFloat("Amount", &w.uiFx[slot].amount, 0.01f, 0.f, 1.f);
            markPreviewIfEdited();
            ImGui::DragFloat("Speed", &w.uiFx[slot].speed, 0.01f, 0.f, 8.f);
            markPreviewIfEdited();
            ImGui::PopID();
        }
        ImGui::TextDisabled(
            "Up to three color effects on this widget, in screen color. They share Tint. "
            "Outline, glow, blur, and UV effects stay on world sprites. "
            "A label Effect still offsets glyphs.");
    }

    if (ImGui::CollapsingHeader("Tweens"))
    {
        ImGui::TextDisabled("Style once publishes \"finished\" on this widget when the tween ends.");
        if (ImGui::Button("Add tween"))
        {
            mh::ui::DocumentWidget::TweenDesc tween;
            tween.property = "position";
            tween.style = "once";
            tween.ease = "linear";
            tween.duration = 1.f;
            tween.fromX = w.x;
            tween.fromY = w.y;
            tween.toX = w.x;
            tween.toY = w.y + 50.f;
            tween.from = 0.f;
            tween.to = 1.f;
            tween.playOnStart = true;
            w.tweens.push_back(std::move(tween));
            markUiPreviewDirty();
        }
        for (int tweenIndex = 0; tweenIndex < static_cast<int>(w.tweens.size()); ++tweenIndex)
        {
            mh::ui::DocumentWidget::TweenDesc& tween = w.tweens[static_cast<std::size_t>(tweenIndex)];
            ImGui::PushID(tweenIndex);
            const char* properties[] = {"position", "alpha", "scale"};
            int property = tween.property == "alpha" ? 1 : tween.property == "scale" ? 2 : 0;
            if (ImGui::Combo("Property", &property, properties, 3))
            {
                tween.property = properties[property];
                markUiPreviewDirty();
            }
            const char* styles[] = {"once", "loop", "pingpong"};
            int style = tween.style == "loop" ? 1 : tween.style == "pingpong" ? 2 : 0;
            if (ImGui::Combo("Style", &style, styles, 3))
            {
                tween.style = styles[style];
                markUiPreviewDirty();
            }
            const char* eases[] = {
                "linear", "easeIn", "easeOut", "easeInOut", "bounceIn", "bounceOut", "bounceInOut"};
            int ease = 0;
            if (tween.ease == "easeIn")
            {
                ease = 1;
            }
            else if (tween.ease == "easeOut")
            {
                ease = 2;
            }
            else if (tween.ease == "easeInOut")
            {
                ease = 3;
            }
            else if (tween.ease == "bounceIn")
            {
                ease = 4;
            }
            else if (tween.ease == "bounceOut" || tween.ease == "bounce")
            {
                ease = 5;
            }
            else if (tween.ease == "bounceInOut")
            {
                ease = 6;
            }
            if (ImGui::Combo("Ease", &ease, eases, 7))
            {
                tween.ease = eases[ease];
                markUiPreviewDirty();
            }
            ImGui::DragFloat("Duration", &tween.duration, 0.01f, 0.01f, 60.f);
            markPreviewIfEdited();
            if (property == 0)
            {
                float fromPos[2] = {tween.fromX, tween.fromY};
                float toPos[2] = {tween.toX, tween.toY};
                if (ImGui::DragFloat2("From", fromPos))
                {
                    tween.fromX = fromPos[0];
                    tween.fromY = fromPos[1];
                }
                markPreviewIfEdited();
                if (ImGui::DragFloat2("To", toPos))
                {
                    tween.toX = toPos[0];
                    tween.toY = toPos[1];
                }
                markPreviewIfEdited();
            }
            else
            {
                ImGui::DragFloat("From", &tween.from, 0.01f);
                markPreviewIfEdited();
                ImGui::DragFloat("To", &tween.to, 0.01f);
                markPreviewIfEdited();
            }
            if (ImGui::Checkbox("Play on start", &tween.playOnStart))
            {
                markUiPreviewDirty();
            }
            if (ImGui::Button("Remove tween"))
            {
                w.tweens.erase(w.tweens.begin() + tweenIndex);
                markUiPreviewDirty();
                ImGui::PopID();
                break;
            }
            ImGui::Separator();
            ImGui::PopID();
        }
    }

    {
        const char* anchors[] = {
            "none", "center", "left", "right", "top", "bottom",
            "tl", "tr", "bl", "br", "fill",
            "stretchTop", "stretchBottom", "stretchLeft", "stretchRight"};
        const int anchorCount = static_cast<int>(sizeof(anchors) / sizeof(anchors[0]));
        // Normalize aliases (topleft/top-left) so combo shows the live runtime anchor.
        {
            mh::ui::Anchor parsed = mh::ui::Anchor::None;
            std::string normErr;
            if (mh::ui::parseAnchor(w.anchor, parsed, normErr))
            {
                w.anchor = mh::ui::anchorToString(parsed);
            }
        }
        const bool parented = !w.parentId.empty();
        int anchorIndex = 0;
        const std::string a = w.anchor;
        for (int i = 0; i < anchorCount; ++i)
        {
            if (a == anchors[i])
            {
                anchorIndex = i;
                break;
            }
        }
        if (ImGui::Combo("Anchor", &anchorIndex, anchors, anchorCount))
        {
            w.anchor = anchors[anchorIndex];
            markUiPreviewDirty();
        }
        float offs[2] = {w.anchorOffsetX, w.anchorOffsetY};
        if (ImGui::DragFloat2("Anchor offset", offs, 1.f))
        {
            w.anchorOffsetX = offs[0];
            w.anchorOffsetY = offs[1];
        }
        markPreviewIfEdited();
        if (anchorIndex >= 10)
        {
            ImGui::DragFloat4("Anchor margin (l,b,r,t)", w.anchorMargin, 1.f);
            markPreviewIfEdited();
        }
        if (a != "none" && !a.empty())
        {
            ImGui::TextDisabled(
                parented ? "Anchored to its parent: Rect/drag updates offsets so pose sticks after bake. "
                           "A stretched side follows the parent, less the margins."
                         : "Anchored to the canvas: Rect/drag updates offsets so pose sticks after bake. "
                           "A stretched side follows the canvas, less the margins.");
        }
    }

    // How the widget arranges its children.
    {
        const char* layouts[] = {"none", "row", "column", "grid"};
        mh::ui::Layout layout = mh::ui::Layout::None;
        std::string layoutErr;
        mh::ui::parseLayout(w.layout, layout, layoutErr);
        int layoutIndex = static_cast<int>(layout);
        if (ImGui::Combo("Layout", &layoutIndex, layouts, 4))
        {
            w.layout = layoutIndex == 0 ? std::string() : std::string(layouts[layoutIndex]);
            markUiPreviewDirty();
        }
        if (layoutIndex != 0)
        {
            ImGui::DragFloat("Spacing", &w.layoutSpacing, 1.f);
            markPreviewIfEdited();
            ImGui::DragFloat4("Padding (l,b,r,t)", w.layoutPadding, 1.f);
            markPreviewIfEdited();
            const char* aligns[] = {"start", "center", "end", "stretch"};
            mh::ui::LayoutAlign align = mh::ui::LayoutAlign::Start;
            mh::ui::parseLayoutAlign(w.layoutAlign, align, layoutErr);
            int alignIndex = static_cast<int>(align);
            if (ImGui::Combo("Align children", &alignIndex, aligns, 4))
            {
                w.layoutAlign = alignIndex == 0 ? std::string() : std::string(aligns[alignIndex]);
                markUiPreviewDirty();
            }
            if (layoutIndex == 3)
            {
                if (ImGui::DragInt("Columns", &w.layoutColumns, 0.1f, 1, 64))
                {
                    w.layoutColumns = std::max(1, w.layoutColumns);
                }
                markPreviewIfEdited();
            }
            if (ImGui::Checkbox("Fit to children", &w.layoutFit))
            {
                markUiPreviewDirty();
            }
            ImGui::TextDisabled(
                "Places the visible children that have no anchor, in their order in the list: a row from the left, "
                "a column from the top, a grid from the top left. Their x and y are the layout's to set.");
        }
    }

    if (w.type == "label")
    {
        if (ImGui::InputText("Text", m_uiTextEdit, sizeof(m_uiTextEdit)))
        {
            w.text = m_uiTextEdit;
        }
        markPreviewIfEdited();
        if (drawUiLocaleKeyField("Text key", m_uiTextKeyEdit, sizeof(m_uiTextKeyEdit), w.textKey))
        {
            markUiPreviewDirty();
        }
        if (ImGui::InputText("Font", m_uiFontEdit, sizeof(m_uiFontEdit)))
        {
            w.font = m_uiFontEdit;
        }
        markPreviewIfEdited();
        ImGui::DragFloat("Font size", &w.fontSize, 0.5f, 1.f, 256.f);
        markPreviewIfEdited();
        const char* aligns[] = {"left", "center", "right"};
        int alignIndex = 0;
        const std::string alignLower = w.align;
        if (alignLower == "center")
        {
            alignIndex = 1;
        }
        else if (alignLower == "right")
        {
            alignIndex = 2;
        }
        if (ImGui::Combo("Align", &alignIndex, aligns, 3))
        {
            w.align = aligns[alignIndex];
            markUiPreviewDirty();
        }
        const char* effects[] = {"none", "shadow", "outline"};
        int effectIndex = 0;
        const std::string effectLower = w.effect;
        if (effectLower == "shadow")
        {
            effectIndex = 1;
        }
        else if (effectLower == "outline")
        {
            effectIndex = 2;
        }
        if (ImGui::Combo("Effect", &effectIndex, effects, 3))
        {
            w.effect = effects[effectIndex];
            markUiPreviewDirty();
        }
        if (effectIndex != 0)
        {
            float ec[3] = {w.effectColor.x, w.effectColor.y, w.effectColor.z};
            if (ImGui::ColorEdit3("Effect color", ec))
            {
                w.effectColor = {ec[0], ec[1], ec[2]};
                markUiPreviewDirty();
            }
            if (ImGui::DragFloat("Effect distance", &w.effectDistance, 0.1f, 0.f, 32.f))
            {
                markUiPreviewDirty();
            }
        }
        if (ImGui::DragFloat("Max width", &w.maxWidth, 1.f, 0.f, 4096.f))
        {
            markUiPreviewDirty();
        }
        if (ImGui::IsItemHovered())
        {
            ImGui::SetTooltip("0 = no wrap (single line). >0 wraps at this width.");
        }
    }
    else if (w.type == "input")
    {
        if (ImGui::InputText("Text", m_uiTextEdit, sizeof(m_uiTextEdit)))
        {
            w.text = m_uiTextEdit;
        }
        markPreviewIfEdited();
        if (ImGui::InputText("Placeholder", m_uiPlaceholderEdit, sizeof(m_uiPlaceholderEdit)))
        {
            w.placeholder = m_uiPlaceholderEdit;
        }
        markPreviewIfEdited();
        if (drawUiLocaleKeyField(
                "Placeholder key", m_uiPlaceholderKeyEdit, sizeof(m_uiPlaceholderKeyEdit), w.placeholderKey))
        {
            markUiPreviewDirty();
        }
        if (ImGui::InputText("Font", m_uiFontEdit, sizeof(m_uiFontEdit)))
        {
            w.font = m_uiFontEdit;
        }
        markPreviewIfEdited();
        ImGui::DragFloat("Font size", &w.fontSize, 0.5f, 1.f, 256.f);
        markPreviewIfEdited();
        const char* aligns[] = {"left", "center", "right"};
        int alignIndex = 0;
        const std::string alignLower = w.align;
        if (alignLower == "center")
        {
            alignIndex = 1;
        }
        else if (alignLower == "right")
        {
            alignIndex = 2;
        }
        if (ImGui::Combo("Align", &alignIndex, aligns, 3))
        {
            w.align = aligns[alignIndex];
            markUiPreviewDirty();
        }
        ImGui::DragInt("Character limit", &w.characterLimit, 1, 0, 1024);
        if (ImGui::IsItemDeactivatedAfterEdit())
        {
            markUiPreviewDirty();
        }
        ImGui::TextDisabled("0 = unlimited");
        if (ImGui::InputText("On Submit", m_uiOnSubmitEdit, sizeof(m_uiOnSubmitEdit)))
        {
            w.onSubmit = m_uiOnSubmitEdit;
        }
        markPreviewIfEdited();
    }
    else if (w.type == "scrollview")
    {
        const char* movements[] = {"vertical", "horizontal", "both"};
        int movIndex = 0;
        const std::string mov = w.scrollMovement;
        if (mov == "horizontal" || mov == "horz" || mov == "h")
        {
            movIndex = 1;
        }
        else if (mov == "both" || mov == "unrestricted")
        {
            movIndex = 2;
        }
        if (ImGui::Combo("Movement", &movIndex, movements, 3))
        {
            w.scrollMovement = movements[movIndex];
            markUiPreviewDirty();
        }
        if (ImGui::Checkbox("Restrict within", &w.restrictWithin))
        {
            markUiPreviewDirty();
        }
        ImGui::TextDisabled("Content = direct children (Hierarchy).");
        ImGui::TextDisabled("Prefer Anchor::None on content. SoftClip clips the viewport.");
        ImGui::TextDisabled("Drag on Button/Slider steals scroll; backdrop ScrollView drag works.");
        markPreviewIfEdited();
    }
    else if (w.type == "group")
    {
        ImGui::TextDisabled("A group draws nothing and is never picked. It holds other widgets: Layout arranges them.");
    }
    else
    {
        const char* atlasPreview = w.atlas.empty() ? "(none)" : w.atlas.c_str();
        if (ImGui::BeginCombo("Atlas", atlasPreview))
        {
            for (const mh::ui::DocumentAtlas& a : m_uiDocument.atlases)
            {
                const bool selected = (a.id == w.atlas);
                if (ImGui::Selectable(a.id.c_str(), selected))
                {
                    if (w.atlas != a.id)
                    {
                        w.atlas = a.id;
                        // Prefer first sprite of the new atlas when current name missing.
                        bool spriteOk = false;
                        for (const mh::ui::SpriteData& s : a.sprites)
                        {
                            if (s.name == w.sprite)
                            {
                                spriteOk = true;
                                break;
                            }
                        }
                        if (!spriteOk)
                        {
                            w.sprite = a.sprites.empty() ? "" : a.sprites.front().name;
                        }
                        markUiPreviewDirty();
                    }
                }
                if (selected)
                {
                    ImGui::SetItemDefaultFocus();
                }
            }
            ImGui::EndCombo();
        }

        {
            const mh::ui::DocumentAtlas* atlasPtr = nullptr;
            for (const mh::ui::DocumentAtlas& a : m_uiDocument.atlases)
            {
                if (a.id == w.atlas)
                {
                    atlasPtr = &a;
                    break;
                }
            }
            const char* spritePreview = w.sprite.empty() ? "(none)" : w.sprite.c_str();
            if (ImGui::BeginCombo("Sprite", spritePreview))
            {
                if (atlasPtr == nullptr || atlasPtr->sprites.empty())
                {
                    ImGui::TextDisabled("No sprites in atlas");
                }
                else
                {
                    for (const mh::ui::SpriteData& s : atlasPtr->sprites)
                    {
                        const bool selected = (s.name == w.sprite);
                        if (ImGui::Selectable(s.name.c_str(), selected))
                        {
                            if (w.sprite != s.name)
                            {
                                w.sprite = s.name;
                                markUiPreviewDirty();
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
        }

        const char* spriteTypes[] = {"simple", "sliced", "tiled", "filled"};
        int spriteTypeIndex = 0;
        if (w.spriteType == "sliced")
        {
            spriteTypeIndex = 1;
        }
        else if (w.spriteType == "tiled")
        {
            spriteTypeIndex = 2;
        }
        else if (w.spriteType == "filled")
        {
            spriteTypeIndex = 3;
        }
        if (ImGui::Combo("Sprite type", &spriteTypeIndex, spriteTypes, 4))
        {
            w.spriteType = spriteTypes[spriteTypeIndex];
            markUiPreviewDirty();
        }
        if (w.spriteType == "filled")
        {
            if (ImGui::SliderFloat("Fill amount", &w.fillAmount, 0.f, 1.f, "%.3f"))
            {
                markUiPreviewDirty();
            }
            const char* fillDirs[] = {"horizontal", "vertical", "radial90", "radial180", "radial360"};
            int fillDirIndex = 0;
            for (int i = 0; i < 5; ++i)
            {
                if (w.fillDirection == fillDirs[i])
                {
                    fillDirIndex = i;
                }
            }
            if (ImGui::Combo("Fill direction", &fillDirIndex, fillDirs, 5))
            {
                w.fillDirection = fillDirs[fillDirIndex];
                markUiPreviewDirty();
            }
            if (ImGui::Checkbox("Fill invert", &w.fillInvert))
            {
                markUiPreviewDirty();
            }
        }
        const char* flips[] = {"none", "horizontal", "vertical", "both"};
        int flipIndex = 0;
        for (int i = 0; i < 4; ++i)
        {
            if (w.flip == flips[i])
            {
                flipIndex = i;
            }
        }
        if (ImGui::Combo("Flip", &flipIndex, flips, 4))
        {
            w.flip = flipIndex == 0 ? std::string{} : flips[flipIndex];
            markUiPreviewDirty();
        }
    } // non-label atlas/sprite fields

    auto editOptionalSprite = [&](const char* label, std::string& field) {
        const mh::ui::DocumentAtlas* atlasPtr = nullptr;
        for (const mh::ui::DocumentAtlas& a : m_uiDocument.atlases)
        {
            if (a.id == w.atlas)
            {
                atlasPtr = &a;
                break;
            }
        }
        const char* preview = field.empty() ? "(none)" : field.c_str();
        if (ImGui::BeginCombo(label, preview))
        {
            if (ImGui::Selectable("(none)", field.empty()))
            {
                if (!field.empty())
                {
                    field.clear();
                    markUiPreviewDirty();
                }
            }
            if (field.empty())
            {
                ImGui::SetItemDefaultFocus();
            }
            if (atlasPtr != nullptr)
            {
                for (const mh::ui::SpriteData& s : atlasPtr->sprites)
                {
                    const bool selected = (s.name == field);
                    if (ImGui::Selectable(s.name.c_str(), selected))
                    {
                        if (field != s.name)
                        {
                            field = s.name;
                            markUiPreviewDirty();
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
    };

    if (w.type == "button")
    {
        if (editColor3("Normal", w.normalColor))
        {
            markUiPreviewDirty();
        }
        if (editColor3("Hover", w.hoverColor))
        {
            markUiPreviewDirty();
        }
        if (editColor3("Pressed", w.pressedColor))
        {
            markUiPreviewDirty();
        }
        if (editColor3("Disabled", w.disabledColor))
        {
            markUiPreviewDirty();
        }
        editOptionalSprite("Hover sprite", w.hoverSprite);
        editOptionalSprite("Pressed sprite", w.pressedSprite);
        editOptionalSprite("Disabled sprite", w.disabledSprite);
        if (ImGui::InputText("On click", m_uiOnClickEdit, sizeof(m_uiOnClickEdit)))
        {
            w.onClick = m_uiOnClickEdit;
        }
        markPreviewIfEdited();
    }
    else if (w.type == "toggle")
    {
        if (ImGui::Checkbox("Value", &w.value))
        {
            markUiPreviewDirty();
        }
        if (editColor3("Off color", w.offColor))
        {
            markUiPreviewDirty();
        }
        if (editColor3("On color", w.onColor))
        {
            markUiPreviewDirty();
        }
        editOptionalSprite("Off sprite", w.offSprite);
        editOptionalSprite("On sprite", w.onSprite);
        if (ImGui::InputText("Group", m_uiGroupEdit, sizeof(m_uiGroupEdit)))
        {
            w.group = m_uiGroupEdit;
        }
        markPreviewIfEdited();
        if (ImGui::InputText("On changed", m_uiOnChangedEdit, sizeof(m_uiOnChangedEdit)))
        {
            w.onChanged = m_uiOnChangedEdit;
        }
        markPreviewIfEdited();
    }
    else if (w.type == "video")
    {
        char videoBuf[512];
        std::snprintf(videoBuf, sizeof(videoBuf), "%s", w.video.c_str());
        if (ImGui::InputText("Video", videoBuf, sizeof(videoBuf), ImGuiInputTextFlags_EnterReturnsTrue))
        {
            w.video = videoBuf;
            markUiPreviewDirty();
        }
        if (ImGui::BeginCombo("Video (.mpg)", w.video.empty() ? "(none)" : w.video.c_str()))
        {
            const std::filesystem::path projectDir = mh::contentDir();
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
                if (ImGui::Selectable(rel.c_str(), rel == w.video))
                {
                    w.video = rel;
                    markUiPreviewDirty();
                }
            }
            if (listed == 0)
            {
                ImGui::TextDisabled("No .mpg in the project: File > Import Video...");
            }
            ImGui::EndCombo();
        }
        if (w.video.empty())
        {
            ImGui::TextColored(ImVec4(1.f, 0.8f, 0.4f, 1.f), "Pick a .mpg: the document is not saved without one.");
        }
        if (ImGui::Checkbox("Loop", &w.videoLoop))
        {
            markUiPreviewDirty();
        }
        if (ImGui::Checkbox("Autoplay", &w.videoAutoplay))
        {
            markUiPreviewDirty();
        }
        if (ImGui::Checkbox("Muted", &w.videoMuted))
        {
            markUiPreviewDirty();
        }
        ImGui::SliderFloat("Volume", &w.videoVolume, 0.f, 1.f, "%.2f");
        markPreviewIfEdited();
        const char* fits[] = {"stretch", "contain", "cover"};
        int fit = w.videoFit == "stretch" ? 0 : (w.videoFit == "cover" ? 2 : 1);
        if (ImGui::Combo("Fit", &fit, fits, 3))
        {
            w.videoFit = fits[fit];
            markUiPreviewDirty();
        }
        ImGui::TextDisabled("The preview plays it without sound.");
    }
    else if (w.type == "slider")
    {
        ImGui::DragFloat("Value", &w.sliderValue, 0.01f, 0.f, 1.f);
        markPreviewIfEdited();
        if (editColor3("Track", w.trackColor))
        {
            markUiPreviewDirty();
        }
        if (editColor3("Fill", w.fillColor))
        {
            markUiPreviewDirty();
        }
        editOptionalSprite("Thumb", w.thumb);
        if (!w.thumb.empty())
        {
            ImGui::DragFloat("Thumb size", &w.thumbSize, 0.5f, 0.f, 512.f);
            markPreviewIfEdited();
            if (w.thumbSize <= 0.f)
            {
                ImGui::TextDisabled("0 uses the bar height.");
            }
            if (editColor3("Thumb color", w.thumbColor))
            {
                markUiPreviewDirty();
            }
        }
        if (ImGui::InputText("On changed", m_uiOnChangedEdit, sizeof(m_uiOnChangedEdit)))
        {
            w.onChanged = m_uiOnChangedEdit;
        }
        markPreviewIfEdited();
    }
}


