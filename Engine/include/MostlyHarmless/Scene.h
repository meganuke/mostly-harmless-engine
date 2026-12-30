#pragma once

#include "MostlyHarmless/Api.h"
#include "MostlyHarmless/ColorGrade.h"
#include "MostlyHarmless/Fog.h"
#include "MostlyHarmless/LightShafts.h"
#include "MostlyHarmless/Sky.h"
#include "MostlyHarmless/SkyImage.h"
#include "MostlyHarmless/SoftToon.h"
#include "MostlyHarmless/Comic.h"
#include "MostlyHarmless/Pencil.h"
#include "MostlyHarmless/Watercolor.h"
#include "MostlyHarmless/BehaviourRegistry.h"
#include "MostlyHarmless/EventBus.h"
#include "MostlyHarmless/Light.h"
#include "MostlyHarmless/Matrix4.h"
#include "MostlyHarmless/Navigation.h"
#include "MostlyHarmless/Node.h"
#include "MostlyHarmless/PhysicsWorld.h"
#include "MostlyHarmless/Quaternion.h"
#include "MostlyHarmless/Texture.h"
#include "MostlyHarmless/UiCanvas.h"
#include "MostlyHarmless/UiDocument.h"
#include "MostlyHarmless/Vector2.h"
#include "MostlyHarmless/Vector3.h"
#include "MostlyHarmless/VisualStyle.h"

#include <cstdint>
#include <filesystem>
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

#include <nlohmann/json.hpp>

namespace mh
{

class Animator;
class Asset;
class BehaviourSystem;
class Camera;
class GameObject;
class Light;
class NodeObject;
class CharacterController;
class Collider;
class Sound;
class VideoPlayer;
class CameraScreen;
class Rope;
class Joint;
class Vehicle;
class SoftBody;
class VirtualGeometry;
class VirtualGeometryPass;
class Destructible;
class InstanceBatches;
class Rubble;
struct VirtualGeometryStats;
struct VirtualMeshData;
class TailAnimator;
struct SceneOnDemand;
struct TailFrame;
class Wind;
class Collider;
class Ragdoll;
class Terrain;
class Material;
class Mesh;
class RenderSystem;
class ExpressionRig;
class Puppet;
struct LightData;

enum class SceneKind
{
    World3d,
    Ui,
    World2d,
};

// Missing kind string is not handled here — callers treat absent kind as World3d.
// Unknown value ⇒ false (+ optional error).
MH_API bool parseSceneKindString(const std::string& value, SceneKind& out, std::string* error = nullptr);
MH_API const char* sceneKindToString(SceneKind kind);

struct SceneLighting
{
    vector3 ambient{0.08f, 0.08f, 0.08f};
    // Off by default: the camera background and the ambient above stay as they are.
    SkySettings sky;
    // A picture for that sky in place of its three colours (SkyImage.h). None by default.
    SkyImageSettings skyImage;
    // Read by the Soft toon style only.
    SoftToonSettings softToon;
    // The colour grade of this scene. No table by default.
    ColorGradeSettings grade;
    // Read by the Watercolor comic style only.
    WatercolorSettings watercolor;
    // Read by the Pencil comic style only.
    PencilSettings pencil;
    // Read by the Comic and Comic (no normal) styles only.
    ComicSettings comic;
    // Read by the Toon style only.
    ToonSettings toon;
    // The scene's fog (Fog.h). Off by default.
    FogSettings fog;
    // The sun's light shafts (LightShafts.h). Off by default.
    LightShaftSettings lightShafts;
};

// Authored scene pool. Applied on load, before startLoadedWorld. Limit 0 has no cap.
struct ScenePoolDesc
{
    std::string prefab;
    int warm = 0;
    int limit = 0;
};

// What an instance of a prefab holds that the prefab does not: a list of {"path", "value"}
// (set what is there, or add it) and {"path", "remove": true}, the path a JSON pointer into
// the node ("/children/0/objects/1/color"). Numbers that differ by rounding are the same. A
// list of plain values (a position, a colour) is one value; in a list of things (children,
// objects, behaviours) each is compared with the one at its place, what the instance has
// more is added at the end (a path that ends in "-"), and what it has fewer is removed from
// the end. The root's name,
// position, rotation, scale and active are not looked at: a scene file keeps those itself.
MH_API nlohmann::json prefabOverrides(const nlohmann::json& prefab, const nlohmann::json& instance);
// Gives a prefab's node those differences. One whose path the prefab no longer has is left out.
MH_API void applyPrefabOverrides(nlohmann::json& node, const nlohmann::json& overrides);

class MH_API Scene
{
public:
    Scene();
    ~Scene();

    Scene(const Scene&) = delete;
    Scene& operator=(const Scene&) = delete;

    const std::string& name() const { return m_name; }
    void setName(std::string name) { m_name = std::move(name); }
    SceneKind kind() const { return m_kind; }
    void setKind(SceneKind kind) { m_kind = kind; }
    SceneLighting& lighting() { return m_lighting; }
    const SceneLighting& lighting() const { return m_lighting; }

    Node& root() { return *m_root; }
    const Node& root() const { return *m_root; }

    Camera* camera() const;
    std::vector<Camera*> cameras() const;

    // A picture of the scene from one of its cameras, which need not be the active one: a
    // portrait, a photo. The game draws one frame more from that camera, with every pass
    // of a frame and no UI, which is not shown on the window, and keeps its picture. It
    // is as large as the window; the camera takes the window's shape for it. One at a
    // time: false while another is on its way, and for a camera that is not this scene's.
    // The scene has to be the one the game shows.
    bool requestCapture(Camera* camera);
    enum class CaptureState
    {
        None,
        // Asked for and not ready yet: the same frame on the desktop, a few later in a browser.
        Pending,
        Ready,
        // The renderer could not: takeCapture clears it.
        Failed
    };
    CaptureState captureState() const;
    // The picture once it is Ready (sRGB, top row first, as saveImage and
    // RenderSystem::createTexture take it), and the state back to None. False until then.
    bool takeCapture(Image& out);
    // The game's side (BaseGame): the frame of a capture asked for is drawn between
    // beginCaptureDraw, false when there is none to draw, and endCaptureDraw, and its
    // picture comes with finishCapture, an empty one when it could not be made.
    bool beginCaptureDraw();
    void endCaptureDraw();
    bool captureAwaited() const { return m_captureStage == CaptureStage::Awaited; }
    void finishCapture(Image&& image);
    void setMainCamera(Camera* camera);
    Camera* mainCamera() const { return m_mainCamera; }

    void setPostProcessEnabled(bool enabled) { m_postProcessEnabled = enabled; }
    // Every particle emitter of the scene at once, for looking at the scene in the editor:
    // paused holds them as they are (still drawn), hidden draws none. Not saved.
    void setParticlesPaused(bool paused) { m_particlesPaused = paused; }
    bool particlesPaused() const { return m_particlesPaused; }
    void setParticlesHidden(bool hidden) { m_particlesHidden = hidden; }
    bool particlesHidden() const { return m_particlesHidden; }
    bool postProcessEnabled() const { return m_postProcessEnabled; }

    // Joined scenes return the shared world. A scene on its own returns localPhysics().
    PhysicsWorld& physics() { return m_sharedPhysics ? *m_sharedPhysics : *m_physics; }
    const PhysicsWorld& physics() const { return m_sharedPhysics ? *m_sharedPhysics : *m_physics; }
    PhysicsWorld& localPhysics() { return *m_physics; }
    const PhysicsWorld& localPhysics() const { return *m_physics; }
    // The startup scene passes its own world and only stops Scene::update from stepping.
    // A guest leaves its private world. When this scene simulates, its bodies are in
    // `shared` before this returns. The joined step is not moved.
    void attachToSharedPhysics(PhysicsWorld& shared);
    // Drops this scene's bodies. The startup scene keeps the world alive for the others.
    void detachFromSharedPhysics();
    // Bodies leave the joined world. The scene stays joined, so physics() is unchanged.
    // The next step that includes this root binds them again.
    void dropJoinedBodies();
    EventBus& events() { return m_events; }
    const EventBus& events() const { return m_events; }
    void setPhysicsEnabled(bool enabled) { m_physicsEnabled = enabled; }
    bool physicsEnabled() const { return m_physicsEnabled; }
    // Runtime only, not saved. The editor turns this off so editing does not integrate.
    void setPhysicsStepping(bool stepping) { m_physicsStepping = stepping; }
    bool physicsStepping() const { return m_physicsStepping; }

    // Session behaviour created by the game after this scene loads. Empty means none.
    void setLevelScript(std::string typeId) { m_levelScript = std::move(typeId); }
    const std::string& levelScript() const { return m_levelScript; }
    void setLevelScriptFields(nlohmann::json fields)
    {
        m_levelScriptFields = fields.is_object() ? std::move(fields) : nlohmann::json::object();
    }
    const nlohmann::json& levelScriptFields() const { return m_levelScriptFields; }

    // Stays false until a behaviour calls markWorldReady. Node onStart runs after the
    // load commits, so a mark there sticks. Listeners already alive get onWorldReady
    // immediately; ones added later get it after onStart.
    void markWorldReady();
    bool worldReady() const { return m_worldReady; }

    void setBehaviourSystem(BehaviourSystem* system) { m_behaviourSystem = system; }
    BehaviourSystem* behaviourSystem() const { return m_behaviourSystem; }
    void setBehaviourCreateContext(BehaviourCreateContext ctx) { m_behaviourCreateContext = std::move(ctx); }
    const BehaviourCreateContext& behaviourCreateContext() const { return m_behaviourCreateContext; }


    void setVisualStyle(VisualStyleId style) { m_visualStyle = style; }
    VisualStyleId visualStyle() const { return m_visualStyle; }
    // The Disney style's indirect gathers in this scene (globalLighting.disney.indirectBounces),
    // kIndirectBounceMin..kIndirectBounceMax; 0 draws no indirect light. -1: the scene names
    // none, and the renderer keeps the project's graphics.indirectBounces. A negative number
    // sets that.
    void setIndirectBounces(int bounces) { m_indirectBounces = bounces >= 0 ? clampIndirectBounces(bounces) : -1; }
    int indirectBounces() const { return m_indirectBounces; }

    Node* createEmptyNode(Node* parent, std::string name);
    Node* createMeshNode(Node* parent, std::string name);
    Node* createMeshNode(Node* parent, std::string name, const std::string& meshId, const std::string& materialId);
    nlohmann::json exportNode(const Node& node) const;
    // Each pose pointer is optional. A null pointer keeps that part of the file pose.
    // Local scale from the file is kept only when the world pose solves. A singular parent keeps the file pose.
    Node* instantiatePrefab(
        Node* parent,
        const nlohmann::json& nodeJson,
        float aspect,
        const vector3* worldPosition = nullptr,
        const vector3* worldEulerDegrees = nullptr);
    // True when json is a UI prefab (kind==ui or widgets without objects).
    bool prefabIsUi(const nlohmann::json& json) const;

    // ---- Linked prefab instances (Node::prefabLink).
    // Builds, from its prefab and the differences it holds, every node under `under` that a
    // scene file brought as a linked instance and that is still empty (Node::prefabPending).
    // A prefab inside a prefab is built too. One whose prefab is not in the project is left
    // empty, and says so in the log. Loading a scene and instantiatePrefab do this; returns
    // how many were built. The node built takes the place of the empty one: a pointer to
    // that one is no longer good.
    int expandPrefabLinks(Node& under);
    // The same for one node. The node that took its place, or `stub` when it could not be
    // built. Its behaviours start once it is whole and in its place; null when one of them
    // destroyed it as it started. A mesh or a material the prefab names and the scene does
    // not list is added to the scene from the project's library (project.json "assets").
    Node* fillPrefabInstance(Node* stub);
    // Builds again every node of the scene linked to that prefab, from the prefab's file as
    // it is now: each keeps its place, its name and what it had changed. For the editor,
    // after the prefab's file was written. `replaced` is called for each with the node that
    // goes and the one that takes its place, before the first is destroyed. Returns how many.
    int refreshPrefabInstances(const std::string& prefabId, const std::function<void(Node* old, Node* fresh)>& replaced = {});
    // exportNode with the node itself written whole when it is a linked instance, and no
    // link: what a prefab's own file holds. What is under it keeps its links.
    nlohmann::json exportNodeWhole(const Node& node) const;
    // Builds a linked instance again as its prefab is, dropping what it had changed; it keeps
    // its name, its place and whether it is active. The node that takes its place, or null
    // when the node is not linked or its prefab is not in the project.
    Node* revertPrefabInstance(Node* node);
    // How many differences from its prefab a linked instance holds. 0 for any other node.
    int prefabOverrideCount(const Node& node) const;
    Node* createLightNode(Node* parent, std::string name);
    Node* createCameraNode(Node* parent, std::string name);
    Node* createParticleNode(Node* parent, std::string name);
    Node* createLineNode(Node* parent, std::string name);
    // A node with a ReactiveFog box (default 8 x 2 x 8 m, fog 0.6 m deep).
    Node* createReactiveFogNode(Node* parent, std::string name);
    // A node with a Cloth (a 2 x 2 m sheet pinned along its top) or a Rope (3 m, free end).
    Node* createClothNode(Node* parent, std::string name);
    Node* createRopeNode(Node* parent, std::string name);
    // A node with a SpringBones and no bones listed yet. Its parent is the character.
    Node* createSpringBonesNode(Node* parent, std::string name);
    // A node with a TailAnimator and no chain listed yet. Its parent is the character.
    Node* createTailAnimatorNode(Node* parent, std::string name);
    // A node with a Wind that blows the way the node points (-Z).
    Node* createWindNode(Node* parent, std::string name);
    // The wind of the scene at a place of the world: every active Wind, added up, in the units
    // of a TailAnimator's gravity. For anything of a game that the wind should move.
    vector3 windAt(const vector3& position) const;
    // What this scene's TailAnimators are given for one update (TailAnimator::update).
    TailFrame tailFrame();
    // A node with a Ragdoll whose bones are filled from the character's names when it is a
    // humanoid named the usual way. Its parent is the character.
    Node* createRagdollNode(Node* parent, std::string name);
    // A node with a Navigation (Navigation.h): a 40 x 40 m area around it, baked when the
    // scene starts.
    Node* createNavigationNode(Node* parent, std::string name);
    // A NavAgent on a node, or the one it already has. Null without a node.
    NavAgent* addNavAgent(Node* node);
    // The first active Navigation of the scene, or null.
    Navigation* navigation();
    // The Navigation an agent that wide walks on: of the active ones, the one made for the
    // narrowest agent at least as wide; when all are for narrower agents, the widest. Null
    // with none.
    Navigation* navigationFor(float agentRadius);
    // Asks every active Navigation to bake again (Navigation::requestBake). False with none.
    bool requestNavigationBake();
    // A path across that Navigation (NavGrid::findPath). False without one, or with no way.
    bool findPath(const vector3& from, const vector3& to, std::vector<vector3>& out);
    // A node with a DungeonBuilder (DungeonBuilder.h): no rooms listed yet.
    Node* createDungeonBuilderNode(Node* parent, std::string name);
    // A node with a CityBuilder (CityBuilder.h): no buildings listed yet.
    Node* createCityBuilderNode(Node* parent, std::string name);
    // The file of a prefab of the project, as instantiate reads it. Null when there is
    // none of that id.
    const nlohmann::json* prefabJson(const std::string& prefabId);
    // A node with a MeshInstances (MeshInstances.h): no mesh and no copies yet.
    Node* createMeshInstancesNode(Node* parent, std::string name);
    // A node with a Destructible (Destructible.h), made of the meshes put under it.
    Node* createDestructibleNode(Node* parent, std::string name);
    // Puts a Destructible on a node: the meshes under it become its blocks. The one already
    // there, if any.
    Destructible* addDestructible(Node* node);
    // The rubble of the scene (Rubble.h): the pieces what breaks turns into, moved and drawn
    // by the GPU. Made the first time it is asked for.
    Rubble& rubble();
    // The heap the scene's rubble comes to rest in is ground for the physics world
    // (Rubble::setHeapSolid): a character walks up it, a ray stops at it and a box rests
    // on it. Off by default: rubble is for the eye only. And the layer of that ground, one
    // bit (Layer.h), kLayerDefault unless set. A ray that hits the heap gives the scene's
    // root as its node and a compound for which rubble().isHeap says true. Saved with the
    // scene (`rubbleSolid`, and `rubbleLayer` when it is not the default) when on.
    void setRubbleSolid(bool solid);
    bool rubbleSolid() const;
    void setRubbleLayer(std::uint32_t layer);
    std::uint32_t rubbleLayer() const;
    // The scene's rubble comes to rest on what still stands of its destructibles
    // (Rubble::setFloors): on the slab of a storey, and falls again when the slab goes. Off
    // by default: rubble falls through what stands, to the ground. While it is on the scene
    // gives the rubble the tops of the standing blocks when they change, ten times a
    // second at most. Saved with the scene (`rubbleFloors`) when on.
    void setRubbleFloors(bool floors);
    bool rubbleFloors() const { return m_rubbleFloors; }
    // Damage at a point of the world to every Destructible of the scene it reaches
    // (Destructible::damage). Returns how many blocks it broke.
    int damage(const vector3& point, float radius, float amount, Node* by = nullptr);
    // A node with a VirtualGeometry (VirtualGeometry.h): no mesh yet.
    Node* createVirtualGeometryNode(Node* parent, std::string name);
    // What the virtualized geometry of the last frames came to (VirtualGeometry.h).
    VirtualGeometryStats virtualGeometryStats() const;
    // How much memory the pages of the scene's virtual meshes may take on the GPU, in
    // megabytes: 128 by default, from 8 to 160. A view that needs more than fits is drawn
    // coarser where it does not fit. Another size lets go of every page; they come back as
    // they are asked for. Saved with the scene (`virtualGeometryMemory`) when it is not 128.
    void setVirtualGeometryMemory(std::size_t megabytes);
    std::size_t virtualGeometryMemory() const { return m_virtualMemoryMb; }
    static constexpr std::size_t kDefaultVirtualGeometryMemory = 128;
    // The scene's other meshes hide the clusters of its virtual meshes: one behind a wall
    // that is a mesh is not drawn, as one behind other virtual geometry is not. The frame
    // then draws its meshes first, copies their depths and runs the virtual geometry's
    // compute programs after them. Off by default: only virtual geometry hides clusters.
    // Saved with the scene (`virtualGeometryMeshOcclusion`) when on.
    void setVirtualGeometryMeshOcclusion(bool on);
    bool virtualGeometryMeshOcclusion() const { return m_virtualMeshOcclusion; }
    // Lets go of what the scene read of a mesh's virtualized form, and closes its file, so
    // the file can be written again or removed: for a tool that cooks it while the scene is
    // open. Every VirtualGeometry of the mesh looks for the file again when it is next
    // drawn. A collider made of the coarse form keeps the one it has until its mesh is set
    // again.
    void forgetVirtualMesh(const std::string& meshId);
    // Where the virtualized form of a mesh of the scene's catalog is, or would be: beside
    // the mesh's own file, with the extension `.mhvmesh`. Empty for an id the catalog has no
    // mesh for. And the same for a mesh file, a relative one taken from the scene's folder.
    std::filesystem::path virtualMeshFile(const std::string& meshId) const;
    std::filesystem::path virtualMeshFileOf(const std::filesystem::path& meshFile) const;
    // The virtualized form of a library mesh, from the `.mhvmesh` beside its file: read the
    // first time it is asked for and shared by whoever asks after. Null when it has none.
    std::shared_ptr<const VirtualMeshData> virtualMeshData(const std::string& meshId);
    // The coarse form of a virtualized mesh as a mesh of its own (buildVirtualProxyMesh),
    // made once and the scene's: what casts a VirtualGeometry's shadow, and what a ray or a
    // collider can take in place of the authored mesh. Null when there is none.
    Mesh* virtualProxyMesh(const std::shared_ptr<const VirtualMeshData>& data);
    Mesh* virtualProxyMesh(const std::string& meshId);
    // That of a VirtualGeometry's mesh, read if it was not yet.
    Mesh* virtualProxyMesh(VirtualGeometry& object);
    // The mesh a mesh collider is made of: the authored one, or with coarse the coarse form
    // of its virtualized file (Collider::collisionMeshCoarse), the authored one again when
    // the mesh has no such file.
    Mesh* colliderMesh(const std::string& meshId, bool coarse);
    // A node with a Swarm: a 100 x 20 x 100 m box, no agents, its goal at the node.
    Node* createSwarmNode(Node* parent, std::string name);
    // A node with a SwarmSpawner. It feeds the swarm on a node above it, so parent is
    // that node or one under it.
    Node* createSwarmSpawnerNode(Node* parent, std::string name);
    // Puts an ExpressionRig on a node, the root of a character: the meshes on it and under
    // it that have blend shapes follow its parameters. The one already there, if any.
    ExpressionRig* addExpressionRig(Node* node);
    // A node with a Puppet and the ExpressionRig that moves it. Give the puppet its file.
    // Under a node that has a rig (a character's) it gets none: it follows that one.
    Node* createPuppetNode(Node* parent, std::string name);
    // A node with a LiquidSurface: a 20 x 20 m sheet of water at the node's height.
    Node* createLiquidSurfaceNode(Node* parent, std::string name);
    // A node with a LiquidVolume: an 8 x 6 x 8 m box, empty.
    Node* createLiquidVolumeNode(Node* parent, std::string name);
    // A node with a LiquidEmitter. It pours into the volume on a node above it, so parent
    // is that node or one under it.
    Node* createLiquidEmitterNode(Node* parent, std::string name);
    // Where a rope's far end is pinned now, in the world. False when it is free, or names a
    // node the scene does not have.
    bool ropeEndWorld(const Rope& rope, const Matrix4& world, vector3& out) const;
    Node* createSoundNode(Node* parent, std::string name);
    Sound* addSound(Node* node);
    // A VideoPlayer on the node (VideoPlayer.h), or the one it has.
    VideoPlayer* addVideoPlayer(Node* node);
    // A CameraScreen on the node (CameraScreen.h), or the one it has.
    CameraScreen* addCameraScreen(Node* node);
    // The game's side (BaseGame), for the scene it shows and while it runs. The screens a
    // picture is to be drawn for in this frame, four at most: the others wait their turn.
    void cameraScreensDue(std::vector<CameraScreen*>& out);
    // The frame of a screen is drawn between beginScreenDraw, false when its camera is not
    // in the scene, and endScreenDraw: the scene is seen through that camera meanwhile, in
    // the screen's shape (screenAspect: width over height, 0 when no screen is being drawn).
    bool beginScreenDraw(CameraScreen& screen);
    void endScreenDraw();
    float screenAspect() const { return m_screenAspect; }
    // The camera a CameraScreen names: the first camera on an active node of that name.
    // Null when there is none.
    Camera* cameraNamed(const std::string& name) const;
    // Whether a screen is still one of the scene's and active: for a picture that comes
    // some frames after it was drawn.
    bool hasCameraScreen(const CameraScreen* screen) const;
    // Expired once the scene is gone: what a node object keeps beside a pointer to the scene
    // it used, since a node taken out of its scene (Node::removeChild) may outlive it.
    std::weak_ptr<void> alive() const { return m_alive; }
    // Holds every VideoPlayer (picture and sound) while the world is paused, and lets them
    // go on after. The game calls it when its pause changes.
    void setVideosHeld(bool held);
    bool videosHeld() const { return m_videosHeld; }
    Node* createAnimatorNode(Node* parent, std::string name);
    Animator* addAnimator(Node* node);
    Node* createSpriteNode(Node* parent, std::string name);
    Node* createTilemapNode(Node* parent, std::string name);
    Node* createTerrainNode(Node* parent, std::string name);
    Collider* addCollider(Node* node);
    // A hinge on the node, tied to the world until its other node is named. The node needs a
    // collider for the joint to be made; a node may carry several joints.
    Joint* addJoint(Node* node);
    // The node's vehicle, made with four wheels at the corners of its box collider when it
    // has none yet. The node needs a dynamic Collider for it to work.
    Vehicle* addVehicle(Node* node);
    // The node's soft body, made when it has none: it simulates the mesh the node draws.
    SoftBody* addSoftBody(Node* node);
    Node* createCharacterNode(Node* parent, std::string name);
    CharacterController* addCharacter(Node* node);
    bool destroyNode(Node* node);
    // Queued. The object stays alive until flushDestroyed, after behaviours and UI.
    void destroy(Node* node);
    void destroy(ui::Widget* widget);
    void flushDestroyed();
    bool isLive(const Node* node, std::uint32_t generation) const;

    // Prefab id from project.json. Null parent is the scene root or the scene UI root.
    Node* instantiate(const std::string& prefabId, Node* parent, const vector3& position, bool active = true);
    ui::Widget* instantiate(
        const std::string& prefabId,
        ui::Widget* parent,
        const vector2& position,
        bool active = true);

    ui::Document& uiDocument();
    ui::Canvas& uiCanvas();
    ui::ActionMap& uiActions() { return m_uiActions; }
    const std::string& uiFile() const { return m_uiFile; }
    void setUiFile(std::string file) { m_uiFile = std::move(file); }

    void rememberNode(Node* node);
    void forgetNode(Node* node);
    void syncSubtreeActivity(Node* node);

    // Node reports tree changes here so the per-frame object lists know to rebuild.
    // Structure: an object attached, a child added, a node (de)activated.
    void noteStructureChanged() { ++m_structureVersion; }
    std::uint64_t structureVersion() const { return m_structureVersion; }
    // Removal: an object or subtree left the scene and may be freed. Loops that run
    // gameplay-facing updates re-check what is still live after one of these.
    void noteObjectsRemoved()
    {
        ++m_structureVersion;
        ++m_removalVersion;
    }

    bool removeObject(NodeObject* object);
    // The ids a GameObject's mesh and materials have in this scene's library, as a
    // MeshInstances takes them. False when the mesh or one of the materials has none (a
    // material instance, a mesh made in code).
    bool meshObjectIds(const GameObject& object, std::string& meshId, std::vector<std::string>& materialIds) const;
    void update(float dt);
    // Advances playing Animators. Game::update uses this. The editor scrubs from the inspector.
    void updateAnimation(float dt);
    Mesh* defaultParticleQuad(RenderSystem& renderSystem);
    Texture* defaultParticleTexture(RenderSystem& renderSystem);
    Texture* defaultWhiteTexture(RenderSystem& renderSystem);
    Texture* ensureFileTexture(const std::string& file, RenderSystem& renderSystem);
    // ClampNearest keeps a second copy so a crisp sprite does not retarget a mipmapped world material.
    Texture* ensureFileTexture(const std::string& file, RenderSystem& renderSystem, GpuSamplerMode sampler);
    // Drops the cached GPU image so the next lookup reads the file again. The old texture stays alive.
    void invalidateFileTexture(const std::string& file);
    // The table of lighting().grade, loaded the first time it is asked for. Null when the
    // scene names none, or when the file is missing or is not a strip (ColorGrade.h): the
    // reason is logged once for each file.
    Texture* gradeTexture(RenderSystem& renderSystem);
    // The second table the grade crosses to (ColorGrade.h), globalLighting.grade.blendLut
    // and .blend. A behaviour moves amount to cross from one look to the other.
    ColorGradeBlend& gradeBlend() { return m_gradeBlend; }
    const ColorGradeBlend& gradeBlend() const { return m_gradeBlend; }
    // Its table, read as gradeTexture reads the first. Null when it names none or fails.
    Texture* gradeBlendTexture(RenderSystem& renderSystem);
    // Forgets which tables were read, so the next frame reads the files again: after one
    // was edited or put in place. The textures already made stay until the scene unloads.
    void reloadGradeTextures() { m_gradeTextures.clear(); }
    // Hands the renderer this frame's sky picture: the cube of lighting().skyImage, built
    // the first time a picture is asked for, with its rotation. None while the sky is off,
    // names no picture, or the renderer draws none; a picture that fails is logged once and
    // the sky keeps its three colours. One cube is kept: naming another picture lets the
    // old one go.
    void applySkyImage(RenderSystem& renderSystem);
    // Lets the cube go, so the next frame reads the files again: after one was painted over.
    void reloadSkyImage(RenderSystem& renderSystem);
    // Edge of the cube's faces in texels, 0 when there is none.
    int skyImageSize() const { return m_skyCube ? m_skyCubeInfo.size : 0; }
    // Drop the latched prefab list so the next instantiate reads the current content directory.
    void clearPrefabCatalog();
    // Particle prefabs and sub-emitters. Save and the hierarchy skip these nodes.
    void noteRuntimeNode(Node* node);
    bool isRuntimeNode(const Node* node) const;

    // Prefab pool. Call warm during loading, before markWorldReady.
    // onWorldReady is the frame the player sees; warming there hitches.
    Node* acquire(
        const std::string& prefabId,
        Node* parent,
        const vector3& position,
        const vector3* worldEulerDegrees = nullptr);
    void release(Node* node);
    void warm(const std::string& prefabId, int count);
    void setPoolLimit(const std::string& prefabId, int limit);
    int poolFree(const std::string& prefabId) const;
    int poolLive(const std::string& prefabId) const;
    int poolLimit(const std::string& prefabId) const;

    // Declaration saved as scene "pools". Editing it does not warm the open scene.
    const std::vector<ScenePoolDesc>& scenePools() const { return m_scenePools; }
    nlohmann::json scenePoolsJson() const;
    void setScenePools(std::vector<ScenePoolDesc> pools);
    void setScenePool(const std::string& prefabId, int warm, int limit);
    void clearScenePools();

    bool hasAsset(const std::string& id) const;
    std::vector<std::string> meshAssetIds() const;
    std::vector<std::string> materialAssetIds() const;
    std::string idOf(const Mesh* mesh) const;
    std::string idOf(const Material* material) const;
    Mesh* mesh(const std::string& id) const;
    Material* material(const std::string& id) const;
    Material* untexturedMaterial() const;
    /// Catalog material terrain_layered + the project's terrain/* albedos (gbuffer_terrain).
    Material* ensureTerrainLayeredMaterial();
    void resolveTerrainLayerTextures(class Terrain& terrain);
    bool addMeshAsset(const std::string& id, const std::filesystem::path& file);
    bool addMaterialAsset(
        const std::string& id,
        const std::string& shader,
        const std::map<std::string, std::string>& textures,
        RenderSystem& renderSystem,
        float metallic = 0.f,
        float roughness = 0.5f,
        const vector3& albedoColor = vector3{1.f, 1.f, 1.f},
        const vector3& emissiveColor = vector3{0.f, 0.f, 0.f},
        float emissiveIntensity = 0.f);
    bool createMaterialAsset(const std::string& id, const std::string& shader);
    bool setMaterialTexture(
        Material* material,
        const std::string& slot,
        const std::filesystem::path& file,
        RenderSystem& renderSystem);
    bool clearMaterialTexture(Material* material, const std::string& slot, RenderSystem& renderSystem);
    std::string materialTextureFile(const Material* material, const std::string& slot) const;
    bool removeAsset(const std::string& id, RenderSystem& renderSystem);
    bool renameAsset(const std::string& oldId, const std::string& newId);
    // Reads a catalog entry that was stored without its file. An id that is already live succeeds.
    bool realizeAsset(const std::string& id, RenderSystem* renderSystem);
    // Editor scene loads keep every assets entry and read a file only when a node or
    // levelScriptFields names that id. The game leaves this off.
    void setLoadReferencedAssetsOnly(bool enabled) { m_loadReferencedAssetsOnly = enabled; }
    bool loadReferencedAssetsOnly() const { return m_loadReferencedAssetsOnly; }
    // Before load. SceneLoadOptions::onDemand gives it to the scene of an async load.
    void setOnDemandNodes(std::vector<std::string> names) { m_onDemandNodes = std::move(names); }
    const std::vector<std::string>& onDemandNodes() const { return m_onDemandNodes; }
    // In a scene loaded on demand, the mesh objects below the named nodes have no mesh, and
    // the materials that only they use have no textures: those of the scene's file, and
    // those of the prefabs it links there or that are instantiated there later. This reads
    // what these objects draw and is not in memory, several files at a time, and comes back
    // when they can be drawn. It makes textures: call it where the scene's own can be made.
    // Any other object is left as it is. Returns how many files it read. An object stays one
    // of these when it is moved to another node (Node::detach, Node::attach).
    std::size_t bringMeshes(const std::vector<GameObject*>& objects, RenderSystem& renderSystem);
    // The way back: the objects are left without their mesh, and the meshes and textures that
    // nothing else needs leave the memory, the renderer's buffers with them. Hide them first.
    // A mesh or a texture that a behaviour gave to something else (another object, a
    // collider, another material, a terrain) stays until a release that finds it on nothing.
    // What a destroyed object had brought goes at the next release, of any objects or of none.
    // On the main thread. Returns how many meshes and textures went.
    std::size_t releaseMeshes(const std::vector<GameObject*>& objects, RenderSystem& renderSystem);
    // Whether bringMeshes and releaseMeshes do anything with it.
    bool meshOnDemand(const GameObject* object) const;

    bool load(const std::filesystem::path& path, RenderSystem& renderSystem, float aspect);
    // Already-parsed JSON (no second disk read). sourcePath is the resolved manifest path.
    bool load(const nlohmann::json& json, const std::filesystem::path& sourcePath, RenderSystem& renderSystem, float aspect);
    bool save() const;
    bool save(const std::filesystem::path& path) const;
    const std::filesystem::path& sourcePath() const { return m_sourcePath; }
    void setSourcePath(std::filesystem::path path) { m_sourcePath = std::move(path); }
    void destroyGpu(RenderSystem& renderSystem);
    void setRenderSystem(RenderSystem* renderSystem) { m_renderSystem = renderSystem; }
    void draw(RenderSystem& renderSystem);
    void draw(
        RenderSystem& renderSystem,
        const Matrix4& view,
        const Matrix4& projection,
        const vector3& cameraPosition);
    // Lights only. Does not select, clear, or call setLights.
    void appendLights(std::vector<LightData>& lights) const;
    // Same, plus one stable key per light for selectFrameLights.
    void appendLights(std::vector<LightData>& lights, std::vector<std::uint64_t>& keys) const;
    // Nodes and particles with a camera already set on the renderer. projection: that
    // camera's, for what the scene works out by what is in view (tailFrame).
    void submitGeometry(
        RenderSystem& renderSystem, const Matrix4& view, const vector3& cameraPosition, const Matrix4* projection = nullptr);

private:
    // Flat per-type lists of the objects a frame touches, in tree (depth-first) order.
    // Rebuilt in one walk, only when the tree changed.
    // Everything but cameras is limited to active subtrees; cameras keep every one.
    struct FrameLists
    {
        std::uint64_t version = ~0ull;
        const Node* root = nullptr;
        std::vector<GameObject*> renderables;
        std::vector<Light*> lights;
        std::vector<Camera*> cameras;
        std::vector<Animator*> animators;
        // Particle emitters, sprites, sounds, tilemaps, line renderers.
        std::vector<NodeObject*> effects;
    };
    void ensureFrameLists() const;
    void updateEffects(float dt);
    void submitEffects(RenderSystem& renderSystem);
    void submitRenderables(RenderSystem& renderSystem);

    mutable FrameLists m_lists;
    std::uint64_t m_structureVersion = 0;
    // The structure the dungeon builders were last looked over at (Scene::update).
    std::uint64_t m_dungeonsSeen = ~0ull;
    // The nav agents of this update as circles (updateEffects), for each to walk round the others.
    std::vector<NavObstacle> m_navAgents;
    std::uint64_t m_removalVersion = 0;
    // Reused copies for update loops that may change the tree while they run.
    std::vector<Animator*> m_animatorScratch;
    std::vector<NodeObject*> m_effectScratch;

    struct SaveCatalog
    {
        struct Asset
        {
            std::string id;
            std::string type;
            std::string file;
            std::string shader;
            std::string name;
            std::vector<std::pair<std::string, std::string>> textures;
            // False keeps source and does not own a mesh or material. Save writes source back.
            bool resident = true;
            nlohmann::json source;
        };

        std::vector<Asset> assets;
        std::unordered_map<const Mesh*, std::string> meshIds;
        std::unordered_map<const Material*, std::string> materialIds;
    };

    void invalidateInstantiateLookup();
    void ensureInstantiateLookup();
    const nlohmann::json& cachedPrefabJson(const std::string& file);

    SaveCatalog::Asset* materialRecord(Material* material);
    const SaveCatalog::Asset* materialRecord(const Material* material) const;
    void dropUnusedTexture(Texture* texture, RenderSystem& renderSystem);

    std::string m_name;
    SceneKind m_kind = SceneKind::World3d;
    SceneLighting m_lighting;
    std::unique_ptr<PhysicsWorld> m_physics;
    EventBus m_events;
    std::unique_ptr<Node> m_root;
    bool m_physicsEnabled = true;
    bool m_physicsStepping = true;
    bool m_worldReady = false;
    std::string m_levelScript;
    nlohmann::json m_levelScriptFields = nlohmann::json::object();
    BehaviourSystem* m_behaviourSystem = nullptr;
    BehaviourCreateContext m_behaviourCreateContext;
    std::vector<std::unique_ptr<Asset>> m_meshAssets;
    std::vector<std::unique_ptr<Material>> m_materials;
    std::vector<std::unique_ptr<Texture>> m_textures;
    std::unique_ptr<Material> m_untexturedMaterial;
    std::unique_ptr<SaveCatalog> m_catalog;
    // id -> asset, filled by mesh() and material(). Every hit is checked against the catalog
    // (pointer still there with the same id), so an erase or rename never returns a stale one.
    mutable std::unordered_map<std::string, const Mesh*> m_meshById;
    mutable std::unordered_map<std::string, const Material*> m_materialById;
    std::filesystem::path m_sourcePath;
    Camera* m_mainCamera = nullptr;
    enum class CaptureStage
    {
        None,
        Asked,
        Drawing,
        Awaited,
        Ready,
        Failed
    };
    CaptureStage m_captureStage = CaptureStage::None;
    Camera* m_captureCamera = nullptr;
    Image m_captureImage;
    bool m_postProcessEnabled = true;
    bool m_particlesPaused = false;
    bool m_particlesHidden = false;
    VisualStyleId m_visualStyle = VisualStyleId::Default;
    Matrix4 m_drawView = Matrix4::identity();
    vector3 m_drawCameraPos;
    // Reused by submitFrame every frame.
    std::vector<LightData> m_frameLights;
    std::vector<std::uint64_t> m_frameLightKeys;
    LightSelectionState m_lightSelection;
    std::unique_ptr<Texture> m_particleSprite;
    std::unique_ptr<Texture> m_whiteTexture;
    std::unique_ptr<Mesh> m_particleQuad;
    std::unordered_map<std::string, Texture*> m_fileTextures;
    std::unordered_map<std::string, Texture*> m_crispFileTextures;
    // Colour grade tables by file. They are read as plain numbers, not as sRGB colour, so
    // they have a cache of their own. A null entry is a file that failed.
    std::unordered_map<std::string, Texture*> m_gradeTextures;
    // The sky picture's cube and the files it was made from (SkyImageSettings::key). A key
    // with no cube is a picture that failed.
    std::unique_ptr<Texture> m_skyCube;
    std::string m_skyCubeKey;
    SkyImageInfo m_skyCubeInfo;
    std::unordered_map<Node*, std::uint32_t> m_liveNodes;
    std::vector<Node*> m_destroyNodes;
    std::vector<ui::Widget*> m_destroyWidgets;
    struct PrefabRecord
    {
        std::string id;
        std::string file;
    };
    std::vector<PrefabRecord> m_prefabs;
    bool m_prefabsLoaded = false;
    std::unordered_map<std::string, nlohmann::json> m_prefabJson;
    std::unordered_map<std::string, Mesh*> m_prefabMeshes;
    std::unordered_map<std::string, Material*> m_prefabMaterials;
    bool m_prefabLookupReady = false;
    std::unique_ptr<ui::Document> m_uiDocument;
    std::unique_ptr<ui::Canvas> m_uiCanvas;
    ui::ActionMap m_uiActions;
    std::string m_uiFile;
    RenderSystem* m_renderSystem = nullptr;
    // Non-owning. Set while this scene's colliders live in the startup scene's world.
    PhysicsWorld* m_sharedPhysics = nullptr;
    // The game sets this so Scene::update does not step. The editor leaves it false.
    bool m_externalPhysicsStep = false;
    bool m_loadReferencedAssetsOnly = false;
    std::unordered_set<Node*> m_runtimeNodes;

    struct PoolEntry
    {
        std::string prefabId;
        bool free = true;
        std::uint32_t generation = 0;
        vector3 fileScale{1.f, 1.f, 1.f};
        quaternion fileRotation{};
    };
    struct PrefabPool
    {
        int limit = 0;
        std::vector<Node*> nodes;
    };
    std::vector<ScenePoolDesc> m_scenePools;
    std::unordered_map<std::string, PrefabPool> m_pools;
    std::unordered_map<Node*, PoolEntry> m_poolEntries;
    Node* m_poolRoot = nullptr;
    // Appended, so the members a behaviour built on an older header reads stay where they were.
    int m_indirectBounces = -1;
    // Appended for the same reason (ColorGrade.h).
    ColorGradeBlend m_gradeBlend;

    PhysicsWorld* boundPhysics() { return m_sharedPhysics ? m_sharedPhysics : m_physics.get(); }
    // A grade strip by its file, read once (gradeTexture, gradeBlendTexture).
    Texture* gradeTableTexture(const std::string& file, RenderSystem& renderSystem);
    Node* ensurePoolRoot();
    void clearPools();
    void applyScenePools();
    void sweepPool(PrefabPool& pool);
    Node* createPooled(const std::string& prefabId);

    // projection is null when this scene has no camera. A null frustum keeps every
    // local light and still submits at most kMaxLights.
    void submitFrame(RenderSystem& renderSystem, const Matrix4* projection);
    void ensurePrefabsLoaded();
    Node* instantiatePrefabNamed(
        Node* parent,
        const nlohmann::json& nodeJson,
        float aspect,
        const vector3* worldPosition,
        const vector3* worldEulerDegrees,
        bool uniqueName);
    // A node's JSON as writeNode gave it, with every linked instance in it turned into what
    // a scene file keeps of one. `whole`: but not the node itself.
    void collapsePrefabLinks(nlohmann::json& nodeJson, bool whole) const;
    // How deep fillPrefabInstance is in prefabs that hold prefabs.
    int m_prefabDepth = 0;
    const PrefabRecord* findPrefab(const std::string& prefabId) const;
    // Appended, so earlier members keep their place for behaviours built before it.
    bool m_videosHeld = false;
    // Appended. The camera of the last frame drawn, for the animation's level of detail
    // (updateAnimation, Lod.h), and a count of the updates.
    Matrix4 m_poseViewProj = Matrix4::identity();
    bool m_poseViewValid = false;
    std::uint32_t m_poseFrame = 0;
    // False when the project's level of detail says this Animator is not posed this update.
    bool posedThisUpdate(const Animator& animator) const;
    // Appended. The virtualized geometry of the frame (VirtualGeometryPass.h), made when the
    // first VirtualGeometry is drawn.
    std::unique_ptr<VirtualGeometryPass> m_virtualPass;
    void submitVirtualGeometry(RenderSystem& renderSystem, VirtualGeometry& object, Node& node, bool drawn);
    // Appended. The virtualized meshes read so far and their coarse forms.
    struct VirtualMeshes;
    std::unique_ptr<VirtualMeshes> m_virtualMeshes;
    void ensureVirtualData(VirtualGeometry& object, const char* nodeName);
    // Frees the coarse forms that nothing can ask for again and no collider is made of.
    void sweepVirtualProxies();
    // Appended. setVirtualGeometryMemory's.
    std::size_t m_virtualMemoryMb = 128;
    // Appended. setVirtualGeometryMeshOcclusion's.
    bool m_virtualMeshOcclusion = false;
    // Appended. The meshes and materials of the project's library (project.json "assets"),
    // by id, read with the prefab list: a mesh as its file, a material as its whole entry.
    std::unordered_map<std::string, nlohmann::json> m_libraryAssets;
    // Adds to the scene, from the project's library, the meshes and materials `json` names
    // that the scene does not list. A linked instance is built from its prefab's file as it
    // is now, which may name what the scene was never told of.
    void addLibraryAssets(const nlohmann::json& json);
    // Appended. By prefab file: what an untouched instance of the prefab differs from that
    // file in when both are written (prefabNoise), by the path of each difference.
    std::unordered_map<std::string, std::unordered_multimap<std::string, nlohmann::json>> m_prefabNoise;
    // Works it out the first time, from a copy of the prefab built aside, in no scene.
    const std::unordered_multimap<std::string, nlohmann::json>& prefabNoise(const std::string& file, const nlohmann::json& base);
    // The prefabs a node was found linked to that are not in the project: each is said once.
    std::unordered_set<std::string> m_prefabMissingSaid;
    // Appended. The pieces of every destructible, drawn a list for each kind of piece in the
    // scene (InstanceBatch.h), made when the first one is drawn.
    std::unique_ptr<InstanceBatches> m_pieceBatches;
    // Appended. rubble()'s.
    std::unique_ptr<Rubble> m_rubbleSystem;
    // Appended. The active TailAnimators, in the order they are updated in: by waves, each
    // m_tailWaves[i] long, one that moves something another reads in a wave before it. Made
    // again when the tree changes. And the active Winds, the same way.
    std::vector<TailAnimator*> m_tails;
    std::vector<std::size_t> m_tailWaves;
    std::uint64_t m_tailsVersion = ~0ull;
    mutable std::vector<Wind*> m_winds;
    mutable std::uint64_t m_windsVersion = ~0ull;
    void updateTails(float dt);
    void orderTails();
    const std::vector<Wind*>& activeWinds() const;
    // Appended. The view another scene's camera last drew this one with (SceneManager, with
    // several scenes running): what its TailAnimators are measured against.
    Matrix4 m_givenViewProj = Matrix4::identity();
    vector3 m_givenEye;
    bool m_givenView = false;
    // Appended. The camera of the CameraScreen whose frame is being drawn, the shape it
    // takes, and whose turn it is when more screens are due than a frame draws.
    Camera* m_screenCamera = nullptr;
    float m_screenAspect = 0.f;
    std::size_t m_screenTurn = 0;
    // Appended. Gone when the scene is: for whoever keeps a pointer to the scene and may
    // outlive it (alive).
    std::shared_ptr<void> m_alive = std::make_shared<char>('s');
    // Appended. The lights chosen for the frames of each camera that is not the one the
    // game is seen through (lightSelection).
    std::vector<std::pair<const Camera*, LightSelectionState>> m_sideLightSelection;
    LightSelectionState& lightSelection();
    // Appended. What a scene loaded on demand left on disk (bringMeshes); null in any other.
    std::vector<std::string> m_onDemandNodes;
    std::unique_ptr<SceneOnDemand> m_onDemand;
    // The object is leaving the scene: what it had brought has one user fewer.
    void forgetOnDemand(const GameObject* object);
    // In a scene loaded on demand. An asset that was left on disk because no node named it
    // starts to wait: a mesh keeps its path, a material is made without its textures.
    bool waitAsset(const std::string& id);
    // The textures of a material that waits are read to stay: something that is not a mesh
    // object draws with it.
    void keepOnDemandMaterial(const std::string& id);
    // Appended. setRubbleSolid's and setRubbleLayer's, for the rubble that is not made yet.
    bool m_rubbleSolid = false;
    std::uint32_t m_rubbleLayer = 1u;
    // Appended. What the destructibles that stood were when the rubble was last given its
    // floors (Rubble::setFloors): 0 when it has none.
    std::uint64_t m_rubbleFloorsSeen = 0;
    // Appended. setRubbleFloors, and the time since the rubble was last given its floors.
    bool m_rubbleFloors = false;
    float m_rubbleFloorsSince = 1.0e9f;
};

} // namespace mh
