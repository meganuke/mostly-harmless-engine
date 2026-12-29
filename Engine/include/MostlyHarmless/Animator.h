#pragma once

#include "MostlyHarmless/AnimationClip.h"
#include "MostlyHarmless/Matrix4.h"
#include "MostlyHarmless/Quaternion.h"
#include "MostlyHarmless/NodeObject.h"
#include "MostlyHarmless/StateMachine.h"

#include <cstddef>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

namespace mh
{

class Node;

// Plays one AnimationClip onto this node and its descendants.
// Event keys publish on this node's local mailbox when the playhead crosses them.
class Mesh;
struct MeshSkin;

// Bind pose when clip is null. Track paths override position, rotation, and scale
// on the matching skin node. palette has one matrix per skin binding.
MH_API bool poseSkin(
    const Mesh& mesh,
    const AnimationClip* clip,
    float time,
    std::vector<Matrix4>& palette);

// The same, and where each node of the skin is under that pose (one matrix per SkinNode, in
// the space the palette moves the mesh in).
MH_API bool poseSkinNodes(
    const Mesh& mesh,
    const AnimationClip* clip,
    float time,
    std::vector<Matrix4>& palette,
    std::vector<Matrix4>& nodes);

// A bone's rotation in its parent, by the bone's name (the last part of its path).
struct BoneRotation
{
    std::string bone;
    quaternion rotation;
};

// A bone's place in its parent, by the bone's name: its rotation and, with hasPosition, where
// its origin is.
struct BonePose
{
    std::string bone;
    quaternion rotation;
    vector3 position{};
    bool hasPosition = false;
};

class MH_API Animator : public NodeObject
{
public:
    Animator();
    ~Animator() override;

    // Rotations that take the place of the clip's for the bones named, in every palette
    // this Animator works out from now on (skinPalette): how something that moves bones
    // after the animation (SpringBones) reaches the skin, which is posed from the clip and
    // not from the scene's nodes. Kept until set again; an empty list clears them. Kept
    // outside the object, so the size of the class does not change.
    void setBoneRotations(const std::vector<BoneRotation>& rotations);
    // The same for one owner among several (a TailAnimator each): every owner keeps a list of
    // its own, which takes the place of the one it gave before, and an empty list takes it
    // away. A pose may move the bone as well as turn it. A bone named in the list of
    // setBoneRotations too takes that one; one named by two owners takes the first's.
    void setBonePoses(const void* owner, const std::vector<BonePose>& poses);
    // Takes an owner's list away from whichever Animator has it, without the Animator at
    // hand: what an owner calls when it goes, since the Animator may be gone before it.
    static void dropBonePoses(const void* owner);

    void setClip(std::string clip);
    const std::string& clip() const { return m_clip; }

    void setLoop(bool loop) { m_loop = loop; }
    bool loop() const { return m_loop; }

    void setSpeed(float speed);
    float speed() const { return m_speed; }

    void setPlaying(bool playing);
    bool playing() const { return m_playing; }

    // Seek. Does not publish events that the playhead jumps over.
    void setTime(float time);
    float time() const { return m_time; }

    // Rewind to 0 and play. An event at time 0 fires on the next update.
    void play();
    void stop();

    // Clip graph. Empty until addState. setClip still plays one clip on its own.
    // A state name is not a clip path. loop false ends the clip and emits "finished".
    // blendSeconds 0 cuts. A positive blend mixes the pose just left behind.
    // A per-state edge wins over addAnyTransition for the same event.
    void addState(const std::string& state, const std::string& clip, bool loop = true);
    void addTransition(const std::string& from, const std::string& event, const std::string& to, float blendSeconds);
    void addAnyTransition(const std::string& event, const std::string& to, float blendSeconds);
    void setState(const std::string& state);
    const std::string& state() const { return m_graph.state(); }
    bool onEvent(const std::string& event);

    const AnimationClip* loadedClip() const { return m_loaded ? m_clipData.get() : nullptr; }
    // The node the clip's paths begin at, whose nodes below it the clip poses: this
    // Animator's node, or its parent when the Animator is a node beside the bones it moves
    // and the clip's first path names one of the parent's children. The Animator's node
    // while it has no clip. Reads the clip if it was not read yet.
    Node* poseRoot();

    // Samples this clip onto the mesh skin. A missing clip leaves the bind pose.
    bool buildSkinPalette(const Mesh& mesh, std::vector<Matrix4>& palette);
    // Same pose without a copy: the animator's own cached palette, or null when there is
    // nothing to pose. Valid until the next call for another mesh or a new time.
    const std::vector<Matrix4>* skinPalette(const Mesh& mesh);
    // True when skinPalette(mesh) would hand back the palette it already holds, as it is.
    // False when it would work one out again, over the one it holds: an Animator keeps a
    // single palette, so asking for another skin's, or for this one at another time, writes
    // over whatever skinPalette returned before. A caller that kept that pointer (a mesh
    // batch, RenderSystem::beginMeshBatch) has to be done with it first.
    bool skinPaletteHeld(const Mesh& mesh) const;
    // What it worked out for each skin is kept by the skin's address. Whoever frees a mesh
    // that it posed and goes on (Scene::releaseMeshes) calls this: another mesh can be given
    // that address.
    void forgetSkins();

    // Plays the clip. Its parameter tracks (AnimationClip::parameters) go to the
    // ExpressionRig on this node, or on a node over it, or on one right under it, as what the
    // clip says of each parameter (ExpressionRig::setClipValue); in a blend between two
    // clips they go from one to the other like the bones.
    void update(float dt);

    // Level of detail (Lod.h, the project's "animation"): a character far from the camera
    // is posed less often or not at all. One that always animates is posed every frame
    // whatever the project says: the player, a character in a cutscene, one whose bones
    // carry something that must not stop.
    void setAlwaysAnimate(bool always) { m_alwaysAnimate = always; }
    bool alwaysAnimate() const { return m_alwaysAnimate; }
    // Scene::updateAnimation sets it before each update. While held, update moves the
    // clip's time and publishes its events but poses nothing: the bones stay where they
    // were, and a skin keeps the palette it has.
    void setPoseHeld(bool held) { m_poseHeld = held; }
    bool poseHeld() const { return m_poseHeld; }

private:
    struct GraphState
    {
        std::string clip;
        bool loop = true;
    };

    // One scene path during a blend. fromTrack and toTrack index the two clips.
    // -1 means that clip has no channel for the path.
    struct PoseSlot
    {
        Node* node = nullptr;
        int fromTrack = -1;
        int toTrack = -1;
    };

    // trackOfNode[skin node] is a track index into the loaded clip. -1 keeps
    // that joint on the bind pose. fromTrackOfNode is the clip being blended out.
    struct SkinBind
    {
        const void* skin = nullptr;
        std::vector<int> trackOfNode;
        std::vector<int> fromTrackOfNode;
        bool fromReady = false;
    };

    bool ensureLoaded();
    void applyPose(float time);
    void invalidateBinds();
    void rebuildSceneBind();
    bool sceneHierarchySame() const;
    const SkinBind& skinBind(const MeshSkin& skin, bool blending);
    void publishRange(float from, float to, bool includeFrom);
    void enterState(float blendSeconds);
    void clearBlend();

    std::string m_clip;
    bool m_loop = true;
    float m_speed = 1.f;
    bool m_playing = true;
    float m_time = 0.f;
    bool m_fireAtCursor = false;
    bool m_loaded = false;
    bool m_loadFailed = false;
    // Shared with the process cache. Sampling does not write the clip.
    std::shared_ptr<const AnimationClip> m_clipData;
    StateMachine m_graph;
    std::unordered_map<std::string, GraphState> m_graphStates;
    // The clip this state just left. Another shared handle, not a second parse.
    std::shared_ptr<const AnimationClip> m_blendFrom;
    float m_blendFromTime = 0.f;
    float m_blendDuration = 0.f;
    float m_blendElapsed = 0.f;
    bool m_blendActive = false;
    // Scene paths resolve to Node* once. A direct child added or removed on
    // this node or its parent rebuilds the table. Nested bones are part of the
    // first bind, which runs after the rig is mounted.
    bool m_sceneReady = false;
    int m_sceneHits = 0;
    int m_blendHits = 0;
    std::size_t m_poseNodeChildren = 0;
    std::size_t m_poseParentChildren = 0;
    std::vector<Node*> m_sceneTargets;
    std::vector<PoseSlot> m_blendSlots;
    std::vector<SkinBind> m_skinBinds;
    bool m_paletteReady = false;
    const void* m_paletteSkin = nullptr;
    float m_paletteTime = 0.f;
    float m_paletteBlendU = -1.f;
    float m_paletteFromTime = 0.f;
    std::vector<Matrix4> m_paletteCache;
    // Appended.
    bool m_alwaysAnimate = false;
    bool m_poseHeld = false;
};

} // namespace mh
