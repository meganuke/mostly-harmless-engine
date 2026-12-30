#pragma once

#include "MostlyHarmless/BaseGame.h"
#include "MostlyHarmless/BehaviourSystem.h"
#include "MostlyHarmless/ColorGrade.h"
#include "MostlyHarmless/Localization.h"
#include "MostlyHarmless/Lod.h"
#include "MostlyHarmless/SkyImage.h"
#include "MostlyHarmless/Image.h"
#include "MostlyHarmless/Matrix4.h"
#include "MostlyHarmless/Vector3.h"
#include "AgentPanel.h"
#include "BehaviourModule.h"
#include "McpHost.h"
#include "PrimitiveMesh.h"
#include "ProjectLibrary.h"
#include "VideoImport.h"

#include "MostlyHarmless/UiCanvas.h"
#include "MostlyHarmless/UiDocument.h"

#include <imgui.h>

#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <mutex>
#include <nlohmann/json.hpp>
#include <optional>
#include <string>
#include <thread>
#include <unordered_map>
#include <utility>
#include <vector>

struct ProjectFileMove;

namespace mh
{
class Animator;
class Camera;
class CharacterController;
class Collider;
class GameObject;
class Light;
class LineRenderer;
class Material;
class Node;
class ParticleEmitter;
class ReactiveFog;
class Cloth;
class Rope;
class Joint;
class Vehicle;
class SoftBody;
class Ragdoll;
class SpringBones;
class TailAnimator;
class Wind;
struct ChainSkinOptions;
class ExpressionRig;
class Puppet;
class LiquidEmitter;
class LiquidSurface;
class LiquidVolume;
class Swarm;
class MeshInstances;
class VirtualGeometry;
class Navigation;
class NavAgent;
class DungeonBuilder;
class CityBuilder;
class Destructible;
class SwarmSpawner;
class Sound;
class VideoPlayer;
class CameraScreen;
class Sprite;
class Terrain;
class Tilemap;
}

enum class UiPreviewDragMode
{
    None,
    Pending,
    Move,
    Resize
};

enum class UiPreviewHandle
{
    None = -1,
    Left = 0,
    Right,
    Bottom,
    Top,
    BottomLeft,
    BottomRight,
    TopLeft,
    TopRight
};

// What the puppet editor has open (EditorPuppet.cpp).
struct PuppetEditorState;

class Editor : public mh::BaseGame
{
public:
    Editor() = default;
    // This process only. Not written to the project, so two editors can listen at once.
    void setMcpPort(unsigned short port);

protected:
    bool onStart() override;
    bool onUpdate() override;
    void onDraw() override;
    void drawScene() override;
    void onOverlay() override;
    void onShutDown() override;
    void onEvent(const void* nativeEvent) override;
    bool captureRelativeMouse() const override { return false; }
    // The editor's window keeps the editor's icon, whatever the open project's is.
    bool wantsProjectWindowIcon() const override { return false; }
    bool wantsTextInput() const override;
    void configure(mh::EngineConfig& config) override;

private:
    void startMcpListen();
    void stopMcpListen();
    void flushMcp();
    nlohmann::json handleMcpRequest(const nlohmann::json& request);

    void drawDockspace();
    void drawHierarchy();
    void drawHierarchyNode(mh::Node& node);
    // The file of a prefab of the project by its id, as the scene read it; null when the
    // project has none. For what compares two states of the scene's nodes.
    const nlohmann::json* prefabFile(const std::string& id) const;
    void drawInspector();
    void drawLibraryAssetInspector();
    mh::Node* createParent();
    void queueCreateEmpty();
    void queueCreateLight();
    void queueCreateParticles();
    void queueCreateLine();
    void queueCreateReactiveFog();
    void queueCreateCloth();
    void queueCreateRope();
    void queueCreateSpringBones();
    void queueCreateTailAnimator();
    void queueCreateWind();
    void queueCreateExpressionRig();
    void queueCreateVideoPlayer();
    void queueCreateCameraScreen();
    void queueCreatePuppet();
    void queueCreateLiquidVolume();
    void queueCreateLiquidEmitter();
    void queueCreateLiquidSurface();
    void queueCreateSwarm();
    void queueCreateMeshInstances();
    void queueCreateVirtualGeometry();
    void queueCreateNavigation();
    void queueCreateNavAgent();
    void queueCreateDungeonBuilder();
    void queueCreateCityBuilder();
    void queueCreateDestructible();
    void queueCreateSwarmSpawner();
    void queueCreateSound();
    void queueCreateAnimator();
    void queueCreateSprite();
    void queueCreateTilemap();
    void queueCreateCollider();
    void queueCreateJoint();
    void queueCreateVehicle();
    void queueCreateSoftBody();
    void queueCreateRagdoll();
    void queueCreateCharacter();
    void queueCreateTerrain();
    void queueCreateBehaviour(const char* typeId);
    void queueCreatePrimitive(PrimitiveKind kind);
    void drawCreateMenuItems();
    void drawGameObjectsComponentsMenu();
    void drawProjectSettingsModal();
    void drawProjectSettingsGeneralTab();
    void drawProjectSettingsGraphicsTab();
    void drawProjectSettingsSplashTab();
    void drawProjectSettingsPhysicsTab();
    void drawProjectSettingsInputTab();
    void loadSplashSettingsEditModel();
    bool saveSplashSettingsEditModel();
    void loadPhysicsSettingsEditModel();
    bool savePhysicsSettingsEditModel();
    void loadGeneralSettingsEditModel();
    bool saveGeneralSettingsEditModel();
    void loadInputSettingsEditModel();
    bool saveInputSettingsEditModel();
    void loadGraphicsSettingsEditModel();
    bool saveGraphicsSettingsEditModel();
    // Project Settings > Localization: locale/<code>.json and project.json localization.
    void drawProjectSettingsLocalizationTab();
    void loadLocalizationEditModel();
    bool saveLocalizationEditModel();
    // Reads the saved language files into the strings the UI view shows. The preview keeps its
    // language when that language is still there.
    void reloadEditorLocalization();
    void drawInputDiscardConfirmPopup();
    void drawSceneSettingsModal();
    // The scene's visual style and, under it, the options of the style chosen.
    void drawSceneVisualStyleSection();
    void saveActiveDocuments();
    bool isSceneBoundUiDocument();
    void queueDeleteSelected();
    void queueReparent(mh::Node* source, mh::Node* target);
    void flushHierarchyEdits();
    bool canDelete(const mh::Node* node) const;
    void drawUiHierarchy();
    void drawUiInspector();
    void newUiDocument();
    void openUiDocument();
    void requestNewUiDocument();
    void requestOpenUiDocument();
    bool saveUiDocument();
    void drawUiDiscardConfirmPopup();
    void clearUiSelection();
    void selectUiWidget(int index);
    void ensureDefaultUiAtlas();
    void requestCreateUiAtlas(bool focusAndClearSelection = true);
    void requestCreateBlankSheetForSelectedAtlas();
    bool createUiAtlas(int width, int height, bool focusAndClearSelection = true);
    bool createBlankSheetForAtlas(mh::ui::DocumentAtlas& atlas, int width, int height);
    void drawNewUiAtlasPopup();
    bool addUiSpritePacked(mh::ui::DocumentAtlas& atlas);
    std::filesystem::path uiDocumentDirectory();
    std::filesystem::path uiAtlasSheetAbsolutePath(const mh::ui::DocumentAtlas& atlas);
    std::string uniqueUiWidgetId(const std::string& stem) const;
    std::string uniqueUiAtlasId(const std::string& stem) const;
    std::string uniqueUiSpriteName(const mh::ui::DocumentAtlas& atlas, const std::string& stem) const;
    void remapWidgetsAtlasId(const std::string& oldId, const std::string& newId);
    void remapWidgetsSpriteName(
        const std::string& atlasId, const std::string& oldName, const std::string& newName);
    // Rewrite inbound parentId + ScrollView content entries when a widget id is renamed.
    void remapWidgetsWidgetId(const std::string& oldId, const std::string& newId);
    // Clear dangling parentId / scrollContent refs to a deleted widget id (before erase).
    // Orphans: convert local->canvas via composeDocumentCanvasPose before clearing parentId.
    void scrubDeletedUiWidgetRefs(const std::string& deletedId);
    // scrollContent = direct children of ScrollView (document order).
    // preserveIfNoChildren (load only): leave existing content when Hierarchy has no kids.
    // Returns true if scrollContent changed.
    bool syncScrollContentFromChildren(const std::string& scrollViewId, bool preserveIfNoChildren = false);
    bool syncAllScrollContentFromChildren(bool preserveIfNoChildren = false);
    // Compose document-space canvas pose by summing x,y along parentId chain.
    bool composeDocumentCanvasPose(const std::string& widgetId, float& outX, float& outY) const;
    // Before applying parentId change: convert x,y so visual canvas pose stays put.
    // Returns false if compose failed - caller must abort reparent (do not assign parentId alone).
    bool convertUiWidgetPoseForReparent(mh::ui::DocumentWidget& w, const std::string& newParentId);
    // The size of what a widget is anchored to: its parent's, as the preview has it (a
    // layout or an anchor may give the parent another size than the document's), or the
    // canvas's for a root.
    void uiAnchorSpace(const mh::ui::DocumentWidget& w, float& outW, float& outH) const;
    // After an anchored widget's rectangle or parent was edited: puts back the size its
    // anchor fixes and works out the offsets that leave it where it is at the next bake.
    void syncUiAnchorOffsets(mh::ui::DocumentWidget& w) const;
    void drawUiAtlasAuthoring();
    void drawUiAtlasPanel();
    mh::ui::DocumentWidget makeUiTemplate(const std::string& type) const;
    void queueUiCreate(const std::string& type);
    void queueUiDelete();
    void queueUiReparent(int sourceIndex, int targetIndex);
    bool canReparentUiWidget(int sourceIndex, int targetIndex, const char** reasonOut = nullptr) const;
    void flushUiEdits();
    void markUiPreviewDirty();
    void rebuildUiPreview();
    void teardownUiPreview();
    void forgetUiPreviewTextures();
    void drawUiPreviewWindow();
    void pickUiPreview(const ImVec2& contentMin, const ImVec2& avail);
    void updateUiPreviewDrag(const ImVec2& contentMin, const ImVec2& avail);
    void applyUiPreviewRect(float x, float y, float w, float h);
    void endUiPreviewDrag();
    int mapRuntimeWidgetToDocumentIndex(const mh::ui::Widget* widget) const;
    bool uiSelectionActive() const;
    void drawViewport();
    void drawPhysicsWireframes(const ImVec2& origin, const ImVec2& size);
    void drawHelperIcons(const ImVec2& origin, const ImVec2& size);
    void drawLightGizmo(const ImVec2& origin, const ImVec2& size);
    void drawSoundGizmo(const ImVec2& origin, const ImVec2& size);
    void drawCameraGizmo(const ImVec2& origin, const ImVec2& size);
    void drawColliderFacingGizmo(const ImVec2& origin, const ImVec2& size);
    // The 2D view's grid: lines on the XY plane every m_grid2dSize units, fewer when the
    // view is far, over the picture and under everything else.
    void drawGrid2d(const ImVec2& origin, const ImVec2& size);
    // A length brought to the nearest line of the 2D grid.
    float snapToGrid2d(float value) const;
    void updateColliderHandles(const ImVec2& origin, const ImVec2& size);
    // Paints the selected node's tile map with the pointer while m_tilemapPaint is on, and
    // draws the cell, or the rectangle, the pointer is at.
    void updateTilemapPaint(const ImVec2& origin, const ImVec2& size);
    void updateTerrainBrush(const ImVec2& origin, const ImVec2& size);
    // The picture of a tile map's sheet as an image the inspector draws, 1024 pixels a side
    // at most: false when the file cannot be read.
    bool tileSheetPicture(const std::string& file, std::uint64_t& texture, int& width, int& height);
    void drawColliderHandles(const ImVec2& origin, const ImVec2& size);
    void drawParticleEmitterGizmo(const ImVec2& origin, const ImVec2& size);
    void drawLineRendererGizmo(const ImVec2& origin, const ImVec2& size);
    void drawReactiveFogGizmo(const ImVec2& origin, const ImVec2& size);
    // The box of a selected swarm, its goal and where its first agents appear; the box of a
    // selected spawner.
    void drawSwarmGizmo(const ImVec2& origin, const ImVec2& size);
    // The box of a selected liquid volume and the blocks it starts filled with; the box or
    // the reach of a selected emitter and where its stream goes; the rectangle of a
    // selected liquid surface.
    void drawLiquidGizmo(const ImVec2& origin, const ImVec2& size);
    void drawAssetLibrary();
    // The content browser (EditorContentBrowser.cpp): the project's folder as a tree and the
    // files of one folder. Off until View, Content browser turns it on.
    void drawContentBrowser();
    void refreshContentBrowser();
    // Moves a file of the project to another place in it, or gives it another name
    // (ProjectFileMove), and reads again what named it: the library, and the open scene, with
    // the view left where it was. Refused, with the reason in `error`, while a prefab is
    // edited and while the open scene has changes that are not saved: the files that name the
    // file are rewritten on disk, and the scene is read again from its own.
    bool moveContentFile(const std::string& from, const std::string& to, std::string& error, ProjectFileMove* done = nullptr);
    // Why such a move would be refused, or empty: asked before anything is changed.
    std::string contentMoveRefusal(const std::string& from, const std::string& to);
    // The picture of an image of the project, 128 pixels a side at most, for the content
    // browser: `stamp` is of the file as it was read (its size and date), so a file written
    // again gets a picture of its own. Two are made a frame at most; false until this one is,
    // and for a file that cannot be read as an image.
    bool contentThumbnail(const std::string& relative, const std::string& stamp, std::uint64_t& texture, int& width, int& height);
    // The picture of a file anywhere on the disk, for the agent panel: read once for the
    // file as it is (its size and the time it was written), 256 pixels at its longest.
    bool filePicture(const std::filesystem::path& file, std::uint64_t& texture, int& width, int& height);
    // The agent panel (EditorAgent.cpp, AgentPanel): a conversation with a coding agent that
    // works in the project's folder. Off until View, Agent turns it on.
    void setUpAgentPanel();
    void drawAgentPanel();
    // What the agent is told of the editor with a message: the open scene and the selection.
    std::string agentSelectionNote();
    // The editor's own MCP server as a session of the agent is given it; note says why not.
    std::vector<AgentClient::McpServer> agentMcpServers(std::string& note);
    // Opens a world scene of the project by its file, as File, Open Scene does after the dialog.
    void openScenePath(const std::filesystem::path& path);
    void drawPrefabsPanel();
    void drawBehaviourLibrary();
    std::filesystem::path engineRepoRoot();
    bool compileBehavioursForOpenProject(std::string& error);
    // Same compile as Behaviours → Reload, then load the new DLL. Blocks until cmake exits.
    bool reloadBehavioursNow(std::string& error);
    std::filesystem::path behaviourSourceFile(const char* typeId, const char* extension);
    void openBehaviourSource(const char* typeId, const char* extension, bool fallbackOther);
    void revealBehaviourSource(const char* typeId);
    bool scaffoldBehaviourClass(const std::string& typeId, std::string& error);
    void pollBehaviourReload();
    bool adoptCompiledBehaviours(std::string& error);
    void syncViewportSize();
    void initEditorCamera();
    void updateEditorCamera();
    mh::vector3 editorEye() const;
    // The viewport's projection: a perspective one, or with the 2D view on an orthographic
    // one that looks straight down -Z at the XY plane and shows the same height of the world
    // at the orbit target as the perspective view at that distance. The second is the one the
    // scene is drawn with (reverse depth).
    mh::Matrix4 editorProjection(float aspect) const;
    mh::Matrix4 editorProjectionReversed(float aspect) const;
    // How much of the world a pixel of the viewport covers at a point: the same everywhere in
    // the 2D view, growing with the distance to the eye otherwise.
    float editorWorldPerPixel(const mh::vector3& at, float viewportHeight) const;
    // Half the height of the world the 2D view shows.
    float editorHalfHeight2d() const;
    enum class BuildGameConfig
    {
        Development,
        Optimized
    };

    bool saveScene();
    void buildGame();
    void loadBuildGameForm();
    bool saveBuildGameForm();
    bool normalizeBuildIcon(const std::string& raw, std::string& out, std::string& error) const;
    void drawBuildGameWindow();
    void beginBuildGame(BuildGameConfig config);
    void beginBuildWeb(BuildGameConfig config);
    void tickBuildGame();
    void finishBuildGame(const std::string& text, bool ok, const std::filesystem::path& reveal = {});
    static void notePackageProgress(void* user, float fraction, const char* label);
    void openSceneDialog();
    void saveSceneAsDialog();
    bool projectSwitchBlocked();
    bool switchToProject(const std::filesystem::path& root);
    bool createProjectFromDialog();
    void applyProjectWindowTitle();
    // world2d uses the orthographic camera template. The default stays Camera + Sun.
    bool createNewWorld3dScene(const std::string& name, bool world2d = false);
    // After scene tree replaced (New/Open): drop dangling MH_NODE + pending hierarchy ops.
    void clearHierarchyInteractionAfterSceneReplace();
    void adoptSceneUi();
    bool saveSceneUiFile();
    bool loadWorld3dScene(const std::filesystem::path& path);
    // Shows "Loading <file>" in the window at once, before a scene is read.
    void presentLoadingMessage(const std::filesystem::path& file);
    void setStatus(std::string text, double seconds);
    void importModel();
    void importTexture();
    void importAudio();
    void importVideo();
    // Same cook as the Import Asset / Import Texture menus. No file dialog.
    // On failure, error is a short code or the cooker's message.
    // scale is baked into positions. fitOversized replaces it when the mesh exceeds 1000 units.
    // reuseMaterialId, when set, must already be a library material. The mesh records
    // that id and the cook does not extract maps or create a material.
    // vertexColors false leaves the file's vertex colours out, and every mesh the import
    // adds keeps that for its reimports.
    bool importModelFromPath(
        const std::filesystem::path& modelPath,
        nlohmann::json& out,
        std::string& error,
        float scale = 1.f,
        bool fitOversized = true,
        const std::string* reuseMaterialId = nullptr,
        bool vertexColors = true);
    bool importTextureFromPath(
        const std::filesystem::path& imagePath,
        mh::ColorSpace colorSpace,
        bool convertDirectXNormal,
        nlohmann::json& out,
        std::string& error);
    void importEffekseer();
    // An effect made with Effekseer (.efkefc, .efkproj) built out of our own emitters
    // (MostlyHarmless/EffekseerImport.h): an empty node named after the file, with a
    // particle node for each node of the effect, put in the scene and selected, and saved
    // as a prefab. Its textures are imported as Import Texture does. scale is what one unit
    // of the effect is in metres. out has name, prefabId, emitters, toolVersion and notes,
    // the list of what our emitters do not have and was left out.
    bool importEffekseerFromPath(
        const std::filesystem::path& effectPath, nlohmann::json& out, std::string& error, float scale = 1.f);
    // Copies .wav or .ogg into <project>/audio and archives the original in Source/audio.
    bool importAudioFromPath(
        const std::filesystem::path& audioPath, nlohmann::json& out, std::string& error);
    // A .mpg is copied into <project>/videos as it is. Another video (.mp4, .mov, .webm...) is
    // converted to one with ffmpeg (VideoImport.h), its original archived in Source/videos;
    // without ffmpeg it is refused with "ffmpeg_not_found". Waits for the conversion.
    bool importVideoFromPath(
        const std::filesystem::path& videoPath,
        nlohmann::json& out,
        std::string& error,
        const VideoConvertOptions& options = {});
    void reimportSelectedLibraryAsset();
    // scale null keeps the stored import scale. Textures and audio reject a scale.
    // restoreMaterials writes cooked shading back onto materials that already exist.
    // vertexColors null keeps what the mesh has stored; otherwise it is stored, and the
    // mesh is cooked with or without its file's vertex colours. Only a mesh takes it.
    bool reimportLibraryAsset(
        const std::string& id,
        const float* scale,
        nlohmann::json& out,
        std::string& error,
        bool restoreMaterials = false,
        const bool* vertexColors = nullptr);
    // Removes mesh, texture, audio, prefab or material from the library. Files stay on disk.
    // A material and a mesh go only when nothing names them (libraryMaterialUsers,
    // libraryMeshUsers), and leave the open scene's list too, which starts the undo history
    // again; refused with "material_in_use" or "mesh_in_use", `out` has who under "usedBy",
    // and with "scene_not_readable" the node that cannot be written under "node".
    bool deleteLibraryAssetById(const std::string& id, nlohmann::json& out, std::string& error);
    // Who names a material of the library, by kind: "nodes" (paths in the open scene),
    // "meshes" and "prefabs" (library ids), each only when it has some (AssetUse.h).
    // False when a node of the open scene cannot be written out to look at: `users` then
    // has its path under "node".
    bool libraryMaterialUsers(const std::string& id, nlohmann::json& users);
    // The same for a mesh of the library, by the ids it goes by (meshIdsOf): "nodes" and
    // "prefabs".
    bool libraryMeshUsers(const std::vector<std::string>& ids, nlohmann::json& users);
    // What the two above share: the nodes of the open scene, as it would be saved, and the
    // library's prefabs, as their files are, that `inNodes` finds a user in. False with the
    // path of the node the scene cannot write in `unwritable`.
    bool libraryUsersIn(
        const std::function<void(const nlohmann::json& node, const std::string& above, std::vector<std::string>& users)>& inNodes,
        std::vector<std::string>& nodes,
        std::vector<std::string>& prefabs,
        std::string& unwritable);
    // albedoTexture is a texture library id or a project-relative image path.
    // An empty shader uses the open scene style's first shader. The color map is
    // stored on that shader's color slot (baseColor on Disney, albedo otherwise).
    // normalTexture is optional. emissionRgb is optional (3 floats); intensity is
    // used only when writeEmission is set. Emission is a color, not a texture.
    // transparent and opacity are optional. Null leaves the defaults (off, 1).
    bool createLibraryMaterial(
        const std::string& id,
        const std::string& shader,
        const std::string& albedoTexture,
        const std::string& normalTexture,
        const float* emissionRgb,
        bool writeEmission,
        float emissionIntensity,
        nlohmann::json& out,
        std::string& error,
        const bool* transparent = nullptr,
        const float* opacity = nullptr,
        const bool* cutout = nullptr,
        const float* alphaCutoff = nullptr,
        const bool* doubleSided = nullptr);
    // textureId empty clears the slot. A library id or a project-relative image.
    bool setLibraryMaterialTexture(
        const std::string& id,
        const std::string& slot,
        const std::string& textureId,
        nlohmann::json& out,
        std::string& error);
    // Null leaves that field. At least one must be set. Writes project.json and,
    // when the id is already in the open scene, the catalog material. Does not
    // touch per-node copies.
    bool setLibraryMaterial(
        const std::string& id,
        const bool* transparent,
        const float* opacity,
        nlohmann::json& out,
        std::string& error,
        const bool* cutout = nullptr,
        const float* alphaCutoff = nullptr,
        const bool* doubleSided = nullptr);
    // shader is a shader id, or a style id (the style's base shader, not fresnel).
    // Moves the color texture onto that shader's color slot. Leaves normal,
    // scalars, and per-node copies. Writes project.json.
    bool setLibraryMaterialShader(
        const std::string& id,
        const std::string& shader,
        nlohmann::json& out,
        std::string& error);
    // path is a .png. Relative paths stay inside the project. Absolute paths are kept.
    bool captureViewport(const std::string& pathText, nlohmann::json& out, std::string& error);
    bool resolveLibraryTexture(
        const std::string& textureIdOrPath, std::string& fileOut, std::string& error);
    mh::Node* placeModelNodes(
        const std::vector<LibraryPart>& parts,
        const std::string& forcedMaterial,
        mh::Node* parent,
        std::vector<mh::Node*>* placed,
        std::string& error);
    void addLibraryAssetToScene();
    std::optional<bool> peekLibraryPrefabIsUi(const LibraryAsset& asset);
    bool prefabDropKindMatches(const ImGuiPayload* hovering, bool wantUi);
    bool instantiateLibraryPrefab(
        const LibraryAsset& asset,
        mh::Node* worldParent,
        const mh::vector3* worldPosition,
        int uiParentWidgetIndex);
    bool tryDropPrefab(
        const char* prefabId,
        bool targetIsUi,
        mh::Node* worldParent,
        const mh::vector3* worldPosition,
        int uiParentWidgetIndex);
    // Returns false on export/write/library failure. On success, optionally writes the new prefab id.
    bool saveSelectedAsPrefab(std::string* outPrefabId = nullptr);
    bool saveSelectedUiPrefab(std::string* outPrefabId = nullptr);
    // Replaces the file of a library prefab and keeps its id. asUi writes the selected widget.
    bool overwriteSelectedPrefab(const std::string& prefabId, bool asUi, std::string& error);
    void beginPrefabEdit();
    void enterPrefabEdit(const std::string& prefabId);
    void savePrefabEdit();
    void requestClosePrefabEdit();
    void closePrefabEdit(bool discard);
    bool prefabEditIsDirty();
    bool openSceneIsDirty();
    void captureSceneBaseline();

    // One committed editor document. Playback fields stay in the snapshot and are
    // ignored by the compare, so a playing clip does not push a step per frame.
    struct EditorHistoryState
    {
        nlohmann::json nodes = nlohmann::json::array();
        bool physicsEnabled = true;
        mh::vector3 ambient{0.08f, 0.08f, 0.08f};
        mh::SkySettings sky;
        mh::SkyImageSettings skyImage;
        mh::SoftToonSettings softToon;
        mh::WatercolorSettings watercolor;
        mh::PencilSettings pencil;
        mh::ComicSettings comic;
        mh::ToonSettings toon;
        mh::FogSettings fog;
        mh::LightShaftSettings lightShafts;
        mh::ColorGradeSettings grade;
        mh::ColorGradeBlend gradeBlend;
        mh::VisualStyleId visualStyle = mh::VisualStyleId::Default;
        // Scene::indirectBounces: -1 while the scene names none.
        int indirectBounces = -1;
        // Scene::virtualGeometryMemory, in megabytes.
        std::size_t virtualMemoryMb = 128;
        // Scene::virtualGeometryMeshOcclusion.
        bool virtualMeshOcclusion = false;
        // Scene::rubbleSolid and Scene::rubbleLayer.
        bool rubbleSolid = false;
        std::uint32_t rubbleLayer = 1u;
        // Scene::rubbleFloors.
        bool rubbleFloors = false;
        std::string levelScript;
        nlohmann::json levelScriptFields = nlohmann::json::object();
        nlohmann::json scenePools = nlohmann::json::array();
        bool uiOpen = false;
        std::filesystem::path uiPath;
        bool uiDiskDirty = false;
        std::string uiName;
        std::string uiKind;
        int uiReferenceHeight = 720;
        bool uiModal = false;
        float uiDragThreshold = 8.f;
        float uiTooltipDelay = 0.5f;
        std::string uiTooltipAtlas;
        std::string uiTooltipSprite;
        bool uiClipping = false;
        bool uiClipOcclude = false;
        mh::vector2 uiClipCenter{};
        mh::vector2 uiClipSize{};
        mh::vector2 uiClipOffset{};
        std::vector<mh::ui::DocumentAtlas> uiAtlases;
        std::vector<mh::ui::DocumentWidget> uiWidgets;
        std::string selectedPath;
        int selectedUiWidget = -1;
        int selectedUiAtlas = -1;
        int selectedUiSprite = -1;
        // Which state of the scene this is. An edit of the scene (its nodes or its
        // settings) gives the state a new number. Playback folded into a state and a
        // change of the UI document alone leave it its number, and undo and redo bring
        // the number back with the state.
        std::uint64_t sceneRevision = 0;
    };

    EditorHistoryState captureEditorState();
    void resetEditorHistory();
    void rebaseEditorHistory();
    void commitEditorHistory();
    void undoEditorHistory();
    void redoEditorHistory();
    void applyEditorState(const EditorHistoryState& state);
    void restoreHistoryNodes(const EditorHistoryState& state);
    void restoreHistoryUi(const EditorHistoryState& state);
    void restoreHistorySelection(const EditorHistoryState& state);
    void pushEditorHistory(std::vector<EditorHistoryState>& stack, const EditorHistoryState& state);
    void notePlaybackHistory(const EditorHistoryState& now);
    bool historyGestureActive() const;
    bool historyDocumentSame(const EditorHistoryState& a, const EditorHistoryState& b) const;
    // The part of historyDocumentSame that is the scene: its nodes and its settings.
    bool historySceneSame(const EditorHistoryState& a, const EditorHistoryState& b) const;
    // True when the history holds an edit of the scene (or of the prefab being edited)
    // made since it was loaded or last saved, and not taken back by undo.
    bool sceneEditedSinceBaseline() const;
    // True when these nodes, the scene's as captureEditorState lists them, hold an edit that
    // is no step of the history yet: a field that is still being typed in, or what this
    // frame did so far.
    bool uncommittedNodeEdit(const nlohmann::json& nodes) const;
    // Makes a step of what was edited so far, in the middle of a gesture too: what the
    // gesture does after is another step. For a save, so the state that was saved has a
    // number of its own.
    void closeHistoryStep();
    // The inspector wrote the pose of this Animator's clip in this frame, which is no edit.
    void notePreviewPose(mh::Animator& animator);
    // What an MCP command answers as dirty. What the frame's earlier commands changed is
    // made a step of the history first: the history is what tells a moved node from one
    // that playback moves.
    bool mcpSceneDirty();
    bool mcpPrefabDirty();
    bool historyUiContentSame(const EditorHistoryState& a, const EditorHistoryState& b) const;
    void copyEditorSelection();
    void pasteEditorClipboard();
    bool canCopyEditorSelection() const;
    bool canPasteEditorClipboard() const;
    bool uiWidgetIsUnder(const std::string& id, const std::string& ancestorId) const;
    mh::Node* nodeFromPath(const std::string& path);
    std::string selectedNodePath() const;

    mh::Node* prefabEditExportRoot();
    void drawPrefabEditBanner();
    void drawPrefabEditDiscardPopup();
    void drawPrefabEditScenePromptPopup();
    void clearPrefabEditUiDocument();
    // Disposable untitled path for prefab-edit shell - never the real return scene.
    std::filesystem::path disposablePrefabEditShellPath() const;
    bool loadEmptyPrefabEditShell();
    void clearPrefabEditState();
    void focusSelectedNode();
    void deleteSelectedLibraryAsset();
    void beginRenameSelectedLibraryAsset();
    bool renameSelectedLibraryAsset();
    bool remapOpenSceneAssetId(const std::string& oldId, const std::string& newId);
    void drawGizmo(const ImVec2& origin, const ImVec2& size);
    void pickViewport(const ImVec2& origin, const ImVec2& size);
    void applyWorldMatrix(mh::Node& node, const mh::Matrix4& world);
    const LibraryAsset* libraryAsset(const std::string& id, const char* type = nullptr) const;
    bool ensureMeshInScene(const std::string& id);
    bool ensureMaterialInScene(const std::string& id);
    bool ensurePrefabDependencies(const nlohmann::json& nodeJson, std::string& missing);
    void drawMeshObjectInspector(mh::GameObject& gameObject);
    void drawGameObjectMaterial(mh::GameObject& gameObject);
    void drawGameObjectEffects(mh::GameObject& gameObject);
    void drawLightInspector(mh::Light& light);
    void drawCameraInspector(mh::Camera& camera);
    void drawParticleInspector(mh::ParticleEmitter& emitter);
    void drawLineInspector(mh::LineRenderer& line);
    void drawReactiveFogInspector(mh::ReactiveFog& fog);
    void drawClothInspector(mh::Cloth& cloth);
    void drawRopeInspector(mh::Rope& rope);
    void drawJointInspector(mh::Joint& joint);
    void drawVehicleInspector(mh::Vehicle& vehicle);
    void drawSoftBodyInspector(mh::SoftBody& soft);
    void drawRagdollInspector(mh::Ragdoll& ragdoll);
    void drawSpringBonesInspector(mh::SpringBones& springs);
    void drawTailAnimatorInspector(mh::TailAnimator& tail);
    void drawWindInspector(mh::Wind& wind);
    void drawExpressionRigInspector(mh::ExpressionRig& rig);
    void drawPuppetInspector(mh::Puppet& puppet);
    // The puppet editor (EditorPuppet.cpp): a window to make a puppet's meshes, parameters
    // and forms. open reads the file (from the project's folder); the window draws while one is open.
    void openPuppetEditor(const std::string& file);
    void drawPuppetEditor();
    // True while the puppet editor is open on that file.
    bool puppetEditorHas(const std::string& file) const;
    // True while the puppet editor has changes that are not saved.
    bool puppetEditorChanged() const;
    // After a file of the project was moved (`from` to `to`, from the project's folder) and
    // the files that named it rewritten (`rewritten`): the puppets among them are read anew
    // by whoever draws them, and the puppet editor, when the one it has open is the file
    // that moved or names it, has it open as it is now.
    void puppetsAfterMove(const std::string& from, const std::string& to, const std::vector<std::string>& rewritten);
    // Every puppet of the scene that draws that file reads it again.
    void reloadPuppetFile(const std::string& file);
    // A picture for ImGui to draw, and letting it go.
    std::uint64_t uploadEditorTexture(const std::uint8_t* rgba, int width, int height);
    void releaseEditorTexture(std::uint64_t texture);
    std::shared_ptr<PuppetEditorState> m_puppetEditor;
    // The name typed for a new expression or parameter in that inspector.
    char m_expressionNameEdit[64] = {};
    char m_parameterNameEdit[64] = {};
    void drawLiquidVolumeInspector(mh::LiquidVolume& liquid);
    void drawLiquidEmitterInspector(mh::LiquidEmitter& emitter);
    void drawLiquidSurfaceInspector(mh::LiquidSurface& water);
    void drawSwarmInspector(mh::Swarm& swarm);
    void drawMeshInstancesInspector(mh::MeshInstances& copies);
    void drawVirtualGeometryInspector(mh::VirtualGeometry& object);
    void drawNavigationInspector(mh::Navigation& navigation);
    void drawNavAgentInspector(mh::NavAgent& agent);
    void drawDungeonBuilderInspector(mh::DungeonBuilder& builder);
    void drawCityBuilderInspector(mh::CityBuilder& builder);
    void drawDestructibleInspector(mh::Destructible& destructible);
    void drawDungeonPrefabRooms(mh::DungeonBuilder& builder);
    void drawDungeonSpawns(mh::DungeonBuilder& builder);
    // A combo of the project's prefabs with (none) first. True when another was chosen.
    bool drawPrefabIdCombo(const char* label, std::string& prefabId);
    void drawSwarmSpawnerInspector(mh::SwarmSpawner& spawner);
    // The library materials, with (untextured) first. True when another was chosen.
    bool drawSoftBodyMaterialCombo(std::string& materialId);
    void drawSoundInspector(mh::Sound& sound);
    void drawVideoPlayerInspector(mh::VideoPlayer& player);
    void drawCameraScreenInspector(mh::CameraScreen& screen);
    void drawAnimatorInspector(mh::Animator& animator);
    float previewClipDuration(const mh::Animator& animator);
    void renderAnimatorPreview();
    void drawSpriteInspector(mh::Sprite& sprite);
    void drawTilemapInspector(mh::Tilemap& map);
    void drawColliderInspector(mh::Collider& collider);
    void drawTerrainInspector(mh::Terrain& terrain);
    void drawTerrainMaterial(mh::Terrain& terrain);
    void drawCharacterInspector(mh::CharacterController& character);
    void drawBehavioursInspector(mh::Node& node);
    bool tryAddBehaviour(mh::Node* node, const char* typeId);
    void drawLayerCombo(const char* label, std::uint32_t& mask, bool singleBit);
    void drawMaterialSlots(mh::Material& material, bool editTextures = true);
    void drawNewMaterialPopup(mh::GameObject& gameObject);
    std::string uniqueMaterialId(std::string stem);
    bool importTextureToContent(
        std::filesystem::path& cookedRelative,
        std::string& sourceRelative,
        mh::ColorSpace colorSpace,
        bool convertDirectXNormal);
    // Library id, or empty when project.json could not be updated.
    std::string registerCookedTexture(
        const std::filesystem::path& cookedRelative,
        const std::string& sourceRelative,
        mh::ColorSpace colorSpace,
        bool convertDirectXNormal);
    // restoreMaterials writes cooked shading back onto materials that already exist. A mesh
    // with a virtualized form has it cooked again.
    bool refreshImportedMesh(
        const std::string& meshId, std::string* error = nullptr, bool restoreMaterials = false);
    bool reimportMeshFiles(const std::string& meshId, std::string* error, bool restoreMaterials);
    // The virtualized form of a library mesh (VirtualMesh.h): on cooks <file>.mhvmesh beside
    // the cooked mesh, from it, and records it in project.json; off removes the file. A mesh
    // with a skin is refused.
    bool setMeshVirtual(const std::string& id, bool on, nlohmann::json& out, std::string& error);
    bool cookVirtualMesh(const LibraryAsset& asset, nlohmann::json& out, std::string& error);
    // Removes the virtualized file beside a mesh's, if there is one, after the open scene
    // let go of it; what drew it is drawn whole after. False when the file is still there
    // (another program has it open).
    bool dropVirtualMeshFile(const std::string& meshId, const std::string& meshFile);
    // Adds to the library a mesh a model import just wrote, and notes its id
    // (m_importedMeshIds). A virtualized file beside its mesh file is of another model, left
    // by an asset that was deleted (its files are kept): it goes.
    bool addImportedMesh(LibraryAsset mesh);
    // The meshes the last importModelFromPath added.
    std::vector<std::string> m_importedMeshIds;
    // Why the last refreshImportedMesh could not cook the mesh's virtualized form again;
    // empty when it did, or when the mesh has none.
    std::string m_virtualRecookError;
    // The colliders of the open scene made of the coarse form of this mesh take the one
    // there is now: after its virtualized file was cooked or removed.
    void refreshCoarseColliders(const std::string& meshId);
    // The node's mesh object becomes a Virtual geometry of the same mesh and materials, and
    // back. False when the node has no such object or its mesh is not in the library.
    bool meshNodeToVirtual(mh::Node& node);
    bool virtualNodeToMesh(mh::Node& node);
    // Gives the mesh a node draws a chain of bones (TailSkin.h): cooks the skinned mesh into
    // the library, draws it in place of the other, makes the bones' nodes under the node, an
    // Animator on it when it has none in reach, and a Tail animator on the chain. axis: the
    // line the bones follow ("auto", "x", "-z"...), used when options has no line of its own.
    // False with an error code when it cannot.
    bool skinNodeMeshToChain(mh::Node& node, mh::ChainSkinOptions options, const std::string& axis, nlohmann::json& out, std::string& error);
    bool refreshImportedTexture(const std::string& textureId, std::string* error = nullptr);
    bool refreshImportedAudio(const std::string& audioId, std::string* error = nullptr);
    void drawLibrarySelectionPreview();
    void renderLibraryMeshPreview();
    void reimportMaterialSlot(mh::Material& material, const char* slot);
    // Drop the file-texture cache and reattach every catalog slot and terrain layer that names this file.
    void rebindFileTexture(const std::string& relativeFile);
    void syncLibraryMaterial(const mh::Material& material);

    bool m_imgui = false;
    mh::BehaviourSystem m_behaviours;
    McpHost m_mcp;
    bool m_mcpEnabled = true;
    // Why the MCP server does not listen, while it was asked to and could not. Shown over
    // the viewport and in Project Settings until it listens or is stopped by hand.
    std::string m_mcpStartError;
    unsigned short m_mcpPort = 1313;
    int m_mcpPortField = 1313;
    BehaviourModule m_behaviourModule;
    mh::Node* m_selected = nullptr;
    // A click in the viewport selected a node: the Hierarchy opens the nodes that hold it
    // and scrolls to it the next time it draws its tree.
    bool m_revealSelected = false;
    // Those nodes, while the Hierarchy draws its tree to show that node. Empty otherwise.
    std::vector<const mh::Node*> m_revealAbove;
    mh::Node* m_nameEditNode = nullptr;
    char m_nameEdit[128]{};
    // Changes with each node the Name field shows, so the field of one node is another widget
    // than the field of the next and text being typed does not pass from one to the other.
    int m_nameEditSerial = 0;
    char m_newMaterialId[128]{};
    bool m_importDirectXNormal = true;
    float m_viewportWidth = 1.f;
    float m_viewportHeight = 1.f;
    int m_frameWidth = 0;
    int m_frameHeight = 0;
    bool m_viewportHovered = false;
    bool m_orbiting = false;
    bool m_panning = false;
    // The 2D view: orthographic, straight at the XY plane, no orbit. Off by default.
    bool m_view2d = false;
    // In the 2D view: a grid drawn over the picture, and what the arrows move or the pointer
    // drops kept to its lines. Both off as the editor starts; none of the three is saved.
    bool m_grid2d = false;
    bool m_snap2d = false;
    float m_grid2dSize = 1.f;
    // Inspector transport. The viewport holds the current frame.
    bool m_clipPreview = false;
    mh::Animator* m_clipPreviewAnimator = nullptr;
    std::string m_clipPreviewPath;
    float m_clipPreviewDuration = 0.f;
    bool m_animPreview = false;
    float m_animPreviewYaw = 35.f;
    float m_animPreviewPitch = 18.f;

    mh::vector3 m_target{0.f, 0.f, 0.f};
    float m_distance = 4.2f;
    float m_yaw = 0.f;
    float m_pitch = 17.f;
    float m_fovY = 60.f;
    float m_near = 0.1f;
    float m_far = 100.f;
    std::string m_saveStatus;
    double m_saveStatusUntil = 0.0;
    std::filesystem::path m_scenePath{"scene.json"};

    bool m_openNewScenePopup = false;
    char m_newSceneName[128]{"Untitled"};
    bool m_openNewProjectPopup = false;
    bool m_openBuildGamePopup = false;
    bool m_openBuildGameChoice = false;
    // Chosen on the build window. Applied to m_buildGameConfig when Windows build starts.
    int m_buildPlatform = 0;
    bool m_buildForWeb = false;
    BuildGameConfig m_buildGameDraft = BuildGameConfig::Development;
    BuildGameConfig m_buildGameConfig = BuildGameConfig::Development;
    char m_buildExecutable[128]{};
    char m_buildTitle[256]{};
    char m_buildWindowsVersion[64]{};
    char m_buildWebTitle[256]{};
    char m_buildWebVersion[64]{};
    bool m_buildPackPerScene = false;
    std::string m_buildWindowsIcon;
    std::string m_buildWebIcon;
    std::string m_buildFormStatus;
    bool m_focusAssetLibrary = false;
    enum class BuildGamePhase
    {
        Idle,
        Saving,
        Compiling,
        CompilingGame,
        Packaging
    };
    struct BuildGamePackageState
    {
        std::mutex mutex;
        float fraction = 0.78f;
        std::string label;
        bool done = false;
        bool ok = false;
        std::string error;
        std::filesystem::path gameExe;
        std::thread thread;
    };
    BuildGamePhase m_buildGamePhase = BuildGamePhase::Idle;
    float m_buildGameProgress = 0.f;
    double m_buildGamePhaseStart = 0.0;
    std::string m_buildGameLabel;
    std::unique_ptr<BuildGamePackageState> m_buildGamePackage;
    bool m_buildGameOk = false;
    std::string m_buildGameMessage;
    char m_newProjectName[128]{"NewProject"};
    char m_newProjectParent[2048]{};
    bool m_recentMenuOpen = false;
    std::vector<std::filesystem::path> m_recentProjects;
    bool m_openNewBehaviourPopup = false;
    char m_newBehaviourName[64]{};
    bool m_openProjectSettings = false;
    bool m_reloadInputSettingsOnOpen = true;
    bool m_projectSettingsModalWasOpen = false;
    bool m_openSceneSettings = false;
    // Project Settings → Input tab edit model (independent of scene Save).
    std::vector<mh::InputActionDesc> m_inputEditActions;
    int m_inputSelected = -1;
    bool m_inputSettingsDirty = false;
    bool m_inputSettingsLoaded = false;
    bool m_openInputDiscardConfirm = false;
    bool m_closeProjectSettingsAfterDiscard = false;
    std::string m_inputStatus;
    char m_inputFreeKey[64]{};
    // Project Settings → General tab (packaged exe stem, scenes, startupScene).
    struct GeneralSceneEntry
    {
        std::string relative;
        bool included = false;
        bool missing = false;
    };
    bool m_generalSettingsDirty = false;
    bool m_generalSettingsLoaded = false;
    std::vector<GeneralSceneEntry> m_generalScenes;
    std::string m_generalStartup;
    std::string m_generalStatus;
    char m_generalExecutable[128]{"game"};
    // build.windows.icon and build.web.icon, the same two the Build Game window edits.
    std::string m_generalIcon;
    std::string m_generalWebIcon;
    // Project Settings → Graphics tab (project.json graphics → Game/Build).
    bool m_graphicsSettingsDirty = false;
    bool m_graphicsSettingsLoaded = false;
    int m_graphicsRendererIndex = 0; // 0=opengl, 1=vulkan
    int m_graphicsWidth = 1280;
    bool m_graphicsFullscreen = false;
    int m_graphicsHeight = 720;
    char m_graphicsTitle[256]{"Mostly Harmless"};
    int m_graphicsIndirectBounces = 2;
    // 0 none, 1 bc7.
    int m_graphicsTextureCompression = 0;
    bool m_graphicsCompressedUiSheets = false;
    bool m_graphicsNormalMapBc5 = false;
    // 0 for no limit, or the longest side in pixels of a material texture in a package.
    int m_graphicsMaxTextureSize = 0;
    // What each platform has of its own, as the settings show and change it.
    std::map<std::string, ProjectPlatformGraphics> m_graphicsPlatforms;
    void drawPlatformGraphicsSettings(const char* platform, const char* title);
    // 0 smaa, 1 taa.
    int m_graphicsAntiAliasing = 0;
    float m_graphicsRenderScale = 1.f;
    // graphics.shadowQuality: 0 low, 1 medium, 2 high.
    int m_graphicsShadowQuality = 2;
    // The project's level of detail as the panel edits it (Lod.h).
    mh::LodSettings m_graphicsLod;
    // The editor draws with the project's bias and poses every character: a far one that
    // stood still while being edited would only confuse.
    void applyEditorLod(const mh::LodSettings& project);
    std::string m_textureCompressStatus;
    std::string m_graphicsStatus;
    // Project Settings → Splash Screen (project.json splash → Game/Build).
    bool m_splashSettingsDirty = false;
    bool m_splashSettingsLoaded = false;
    std::string m_splashImage;
    int m_splashSeconds = 2;
    float m_splashSize = 0.f;
    int m_splashIntro = 0;
    float m_splashIntroSeconds = 0.5f;
    int m_splashOutro = 0;
    float m_splashOutroSeconds = 0.5f;
    std::string m_splashStatus;
    // Project Settings → Physics (project.json physics).
    bool m_physicsSettingsDirty = false;
    bool m_physicsSettingsLoaded = false;
    mh::CollisionLayerTable m_physicsEdit = mh::defaultCollisionLayers();
    char m_physicsNewName[32]{};
    std::string m_physicsStatus;
    // Project Settings > Localization. Save writes every language file, deletes the removed
    // ones, and writes the default language to project.json.
    bool m_localizationSettingsDirty = false;
    bool m_localizationSettingsLoaded = false;
    std::vector<mh::LocaleFile> m_locEditFiles;
    std::vector<std::string> m_locRemovedCodes;
    std::string m_locEditDefault;
    std::string m_locStatus;
    std::string m_locSelectedKey;
    char m_locFilter[128]{};
    char m_locNewCode[16]{};
    char m_locNewName[64]{};
    char m_locNewKey[129]{};
    char m_locNewKeyText[1024]{};
    char m_locRenameKey[129]{};
    char m_componentsFilter[128]{};
    bool m_behavioursDockPlaced = false;
    bool m_prefabsDockPlaced = false;
    bool m_uiAtlasDockPlaced = false;
    bool m_agentDockPlaced = false;
    // The file that says where the windows are. The interface keeps a pointer to this text.
    std::string m_layoutFile;
    AgentPanel m_agentPanel;
    // The files let go of over the editor's window since the agent panel was last drawn,
    // and where the pointer was, in the window.
    std::vector<std::filesystem::path> m_droppedFiles;
    float m_dropX = 0.f;
    float m_dropY = 0.f;
    // The font of the conversation; null when its file is not found.
    ImFont* m_agentFont = nullptr;
    int m_newSceneKind = 0; // 0=world3d, 1=world2d, 2=ui
    // Inspector brush for the open tilemap. Not saved.
    int m_tilemapBrush = 0;
    // What a click on a cell paints with: 0 the tile brush, 1 empties the cell and joins the
    // terrains round it, 2 and up the terrain of that place in the map's list. Not saved.
    int m_tilemapPaintWith = 0;
    // The layer the brush paints, and how its tile is laid (Tilemap::kFlipX and the others).
    int m_tilemapLayer = 0;
    int m_tilemapFlips = 0;
    // The pointer paints the selected node's tile map in the viewport (updateTilemapPaint).
    bool m_tilemapPaint = false;
    // The pointer sculpts or paints the selected node's terrain in the viewport
    // (updateTerrainBrush). The brush: 0 raise, 1 lower, 2 smooth, 3 flatten, 4 paint the
    // layer, 5 take paint away; its radius in metres of the terrain's own space, its strength
    // and its falloff, both 0 to 1. Not saved.
    bool m_terrainBrush = false;
    int m_terrainBrushMode = 0;
    int m_terrainBrushLayer = 2;
    float m_terrainBrushRadius = 4.f;
    float m_terrainBrushStrength = 0.5f;
    float m_terrainBrushFalloff = 0.5f;
    // While it does: the pointer is over the viewport with a terrain to work on, so a click
    // is no pick; a stroke is on (one step of the history); and the height a flattening
    // stroke began at.
    bool m_terrainBrushHot = false;
    bool m_terrainStroke = false;
    float m_terrainFlattenHeight = 0.f;
    // While it does: the pointer is over the viewport with a map to paint, so a click is no
    // pick; the last cell a drag painted; and a rectangle being dragged out, from its first cell.
    bool m_tilemapPaintHot = false;
    bool m_tilemapStroke = false;
    int m_tilemapLastCell[2] = {0, 0};
    bool m_tilemapRect = false;
    bool m_tilemapRectErase = false;
    int m_tilemapRectFrom[2] = {0, 0};
    // Draft name for a new terrain of the open tilemap. Not saved.
    char m_tilemapTerrainName[65]{};
    // Draft name for a new sprite clip. Not saved.
    char m_spriteClipName[65]{};
    int m_spriteClipStart = 0;
    int m_spriteClipCount = 1;

    enum class HierarchyOp
    {
        None,
        // Builds the node, a linked prefab instance, again as its prefab is.
        RevertPrefab,
        CreateEmpty,
        CreateLight,
        CreateParticles,
        CreateLine,
        CreateReactiveFog,
        CreateCloth,
        CreateRope,
        CreateSpringBones,
        CreateTailAnimator,
        CreateWind,
        CreateExpressionRig,
        CreateVideoPlayer,
        CreateCameraScreen,
        CreatePuppet,
        CreateLiquidVolume,
        CreateLiquidEmitter,
        CreateLiquidSurface,
        CreateSwarm,
        CreateMeshInstances,
        CreateVirtualGeometry,
        // The node's mesh object becomes a Virtual geometry of the same mesh, and back.
        MeshToVirtual,
        VirtualToMesh,
        CreateNavigation,
        CreateNavAgent,
        CreateDungeonBuilder,
        CreateCityBuilder,
        CreateDestructible,
        CreateSwarmSpawner,
        CreateSound,
        CreateAnimator,
        CreateSprite,
        CreateTilemap,
        CreateCollider,
        CreateJoint,
        CreateVehicle,
        CreateSoftBody,
        CreateRagdoll,
        CreateCharacter,
        CreateTerrain,
        CreateBehaviour,
        CreatePrimitive,
        Delete,
        Reparent
    };
    HierarchyOp m_pendingOp = HierarchyOp::None;
    mh::Node* m_pendingOpNode = nullptr;
    mh::Node* m_pendingReparentTarget = nullptr;
    std::string m_pendingBehaviourTypeId;
    PrimitiveKind m_pendingPrimitive = PrimitiveKind::Cube;

    ProjectLibrary m_library;
    int m_selectedLibrary = -1;
    // Sticky: Asset Library selection keeps the inspector on that asset until a node or UI widget is chosen.
    bool m_inspectAsset = false;
    // In-progress mesh Scale field. The library value stays the last baked scale until the edit commits.
    std::string m_importScaleEditId;
    float m_importScaleEdit = 1.f;
    char m_prefabFilter[128]{};
    // Content browser. What it read of the disk is kept until a folder is chosen or Refresh.
    struct ContentFile
    {
        std::string name;
        // From the project's folder, with forward slashes.
        std::string relative;
        std::string kind;
        std::uintmax_t size = 0;
        // The id of the library's asset that is this file, or empty. Not its place in the
        // library: that changes when an asset is deleted or added after the folder was read.
        std::string libraryId;
        // Its size and when it was written, as text: what its picture is kept under.
        std::string stamp;
        // An image the editor can read: it has a picture.
        bool picture = false;
    };
    // The place in the library of the asset with that id now, or -1.
    int contentLibraryIndex(const std::string& id) const;
    bool m_showContentBrowser = false;
    bool m_contentStale = true;
    std::string m_contentRoot;
    // The folder shown, from the project's folder; "" is the project's folder itself.
    std::string m_contentFolder;
    std::string m_contentSelected;
    std::vector<std::string> m_contentFolders;
    std::vector<ContentFile> m_contentFiles;
    char m_contentFilter[128]{};
    // Whether the images are shown with their pictures.
    bool m_contentPictures = true;
    // The file a window asks about (Rename, Move to), what is written in it, and what the
    // last try answered.
    std::string m_contentRenaming;
    std::string m_contentMoving;
    // A file's name is 255 characters at most, each of up to four bytes.
    char m_contentNewName[1024]{};
    std::string m_contentMoveError;
    // Moves the file and says how it went in the status line. False when it was refused.
    bool moveContentFileSaying(const std::string& from, const std::string& to);
    // Asset Library display. The stored vector stays in project.json order.
    char m_libraryNameFilter[128]{};
    int m_libraryTypeFilter = 0; // 0 all, 1 mesh, 2 texture, 3 audio, 4 material
    std::string m_libraryPreviewMeshId;
    float m_libraryPreviewYaw = 35.f;
    float m_libraryPreviewPitch = 18.f;
    mutable std::unordered_map<std::string, bool> m_prefabIsUiCache;
    bool m_openDeleteAssetPopup = false;
    bool m_openRenameAssetPopup = false;
    char m_renameAssetId[128]{};

    // Unload open scene, edit prefab alone, reload scene on Close.
    bool m_prefabEdit = false;
    bool m_prefabEditIsUi = false;
    std::string m_prefabEditId;
    std::filesystem::path m_prefabEditFile;
    std::filesystem::path m_prefabEditReturnScenePath;
    // True if return scene was disk-synced when edit began (safe to reload on Close).
    bool m_prefabEditReturnSceneSynced = false;
    nlohmann::json m_prefabEditBaseline;
    bool m_openPrefabEditDiscardPopup = false;
    bool m_openPrefabEditScenePrompt = false;
    std::string m_prefabEditPendingId;
    nlohmann::json m_sceneBaselineNodes = nlohmann::json::array();
    // Scene Settings fields not covered by node export (physics, ambient, level script).
    bool m_sceneBaselinePhysicsEnabled = true;
    mh::vector3 m_sceneBaselineAmbient{0.08f, 0.08f, 0.08f};
    mh::SkySettings m_sceneBaselineSky;
    mh::SkyImageSettings m_sceneBaselineSkyImage;
    mh::SoftToonSettings m_sceneBaselineSoftToon;
    mh::WatercolorSettings m_sceneBaselineWatercolor;
    mh::PencilSettings m_sceneBaselinePencil;
    mh::ComicSettings m_sceneBaselineComic;
    mh::ToonSettings m_sceneBaselineToon;
    mh::FogSettings m_sceneBaselineFog;
    mh::LightShaftSettings m_sceneBaselineLightShafts;
    mh::ColorGradeSettings m_sceneBaselineGrade;
    mh::ColorGradeBlend m_sceneBaselineGradeBlend;
    mh::VisualStyleId m_sceneBaselineVisualStyle = mh::VisualStyleId::Default;
    int m_sceneBaselineIndirectBounces = -1;
    std::size_t m_sceneBaselineVirtualMemoryMb = 128;
    bool m_sceneBaselineVirtualMeshOcclusion = false;
    bool m_sceneBaselineRubbleSolid = false;
    std::uint32_t m_sceneBaselineRubbleLayer = 1u;
    bool m_sceneBaselineRubbleFloors = false;
    std::string m_sceneBaselineLevelScript;
    nlohmann::json m_sceneBaselineLevelScriptFields = nlohmann::json::object();
    nlohmann::json m_sceneBaselinePools = nlohmann::json::array();
    // False after New Scene / disposable shell until a successful Save or Open.
    bool m_sceneDiskSynced = true;
    // The number the next state of the scene takes (EditorHistoryState::sceneRevision),
    // and the one of the state that was loaded or last saved.
    std::uint64_t m_sceneRevisionNext = 1;
    std::uint64_t m_sceneBaselineRevision = 0;

    EditorHistoryState m_historyCurrent;
    std::vector<EditorHistoryState> m_historyUndo;
    std::vector<EditorHistoryState> m_historyRedo;
    EditorHistoryState m_historyGestureBefore;
    bool m_historyReady = false;
    bool m_historyGesture = false;
    // A gizmo, collider handle, or inspector transform drag. Playback is not folded in.
    bool m_historyGestureTransform = false;
    bool m_applyingHistory = false;
    // Set when this frame's inspector writes an animator pose (preview, scrub, stop), with
    // the way to that Animator's node in the scene's export, from a top node down: at each
    // step which of the children that are written. The poses under that node are the ones
    // the frame wrote. Empty when the node is not written.
    bool m_historyPoseWrite = false;
    std::vector<std::size_t> m_historyPoseChain;
    // True from the frame's rebaseEditorHistory to the end of the frame's interface: while
    // the history's states are the scene as the frame found it, so what differs from them
    // is an edit. Between frames the scene plays on and they are not.
    bool m_historyInFrame = false;
    // Node JSON around scene playback, so a text edit does not swallow the clip pose.
    nlohmann::json m_historyFrameStartNodes = nlohmann::json::array();
    nlohmann::json m_historyFrameEndNodes = nlohmann::json::array();
    bool m_historyFrameEndValid = false;
    enum class EditorClipboardKind
    {
        None,
        Node,
        UiWidgets
    };
    EditorClipboardKind m_clipboardKind = EditorClipboardKind::None;
    nlohmann::json m_clipboardNode;
    std::vector<mh::ui::DocumentWidget> m_clipboardWidgets;

    enum class GizmoOp
    {
        Translate,
        Rotate,
        Scale
    };
    GizmoOp m_gizmoOp = GizmoOp::Translate;
    bool m_gizmoLocal = false;
    // The joint whose anchor the viewport gizmo moves in place of the node, or null. Only used
    // while it is still an object of the selected node.
    mh::Joint* m_jointAnchorEdit = nullptr;
    bool m_showPhysicsWires = false;
    bool m_showHelperIcons = true;

    mh::ui::Document m_uiDocument;
    bool m_uiDocumentOpen = false;
    std::filesystem::path m_uiDocumentPath;
    int m_selectedUiWidget = -1;
    // A click in the UI preview selected a widget: the UI Hierarchy opens the widgets that
    // hold it and scrolls to it the next time it draws its tree.
    bool m_revealSelectedUi = false;
    int m_uiEditWidgetIndex = -1;
    char m_uiIdEdit[128]{};
    char m_uiOnClickEdit[128]{};
    char m_uiOnChangedEdit[128]{};
    char m_uiGroupEdit[128]{};
    char m_uiTextEdit[256]{};
    char m_uiFontEdit[256]{};
    char m_uiPlaceholderEdit[256]{};
    char m_uiOnSubmitEdit[128]{};
    char m_uiDocNameEdit[128]{};
    char m_uiTooltipEdit[256]{};
    char m_uiTextKeyEdit[129]{};
    char m_uiPlaceholderKeyEdit[129]{};
    char m_uiTooltipKeyEdit[129]{};

    int m_selectedUiAtlas = -1;
    int m_selectedUiSprite = -1;
    int m_uiEditAtlasIndex = -1;
    int m_uiEditSpriteIndex = -1;
    char m_uiAtlasIdEdit[128]{};
    char m_uiSpriteNameEdit[128]{};

    bool m_openNewUiAtlasPopup = false;
    bool m_newUiAtlasFocus = true;
    bool m_newUiAtlasBlankForSelected = false;
    int m_newUiAtlasWidth = 2048;
    int m_newUiAtlasHeight = 2048;

    // PNG written (Maker pack/blank sheet) but UI JSON not confirmed on disk.
    bool m_uiDocumentDiskDirty = false;
    bool m_openUiDiscardConfirmPopup = false;
    enum class UiDiscardPending
    {
        None,
        New,
        Open
    };
    UiDiscardPending m_uiDiscardPending = UiDiscardPending::None;

    enum class UiOp
    {
        None,
        Create,
        Delete,
        Reparent
    };
    UiOp m_pendingUiOp = UiOp::None;
    std::string m_pendingUiCreateType;
    int m_pendingUiDeleteIndex = -1;
    int m_pendingUiReparentSource = -1;
    int m_pendingUiReparentTarget = -1;

    mh::ui::Canvas m_uiPreviewCanvas;
    bool m_uiPreviewReady = false;
    bool m_uiPreviewDirty = false;
    // When true, UI Preview feeds Canvas::processPointerAt/processText (type/scroll);
    // authoring move/resize is disabled for that session.
    bool m_uiPreviewInteract = false;
    std::string m_uiPreviewError;
    int m_uiPreviewFbW = 0;
    int m_uiPreviewFbH = 0;

    // Preview body-drag move + 8 resize knobs (select-first).
    UiPreviewDragMode m_uiPreviewDrag = UiPreviewDragMode::None;
    UiPreviewHandle m_uiPreviewHandle = UiPreviewHandle::None;
    ImVec2 m_uiPreviewDragPressScreen{0.f, 0.f};
    float m_uiPreviewDragPressCanvasX = 0.f;
    float m_uiPreviewDragPressCanvasY = 0.f;
    float m_uiPreviewDragStartX = 0.f;
    float m_uiPreviewDragStartY = 0.f;
    float m_uiPreviewDragStartW = 0.f;
    float m_uiPreviewDragStartH = 0.f;
};
