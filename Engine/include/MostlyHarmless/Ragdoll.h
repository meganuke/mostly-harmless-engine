#pragma once

#include "MostlyHarmless/Api.h"
#include "MostlyHarmless/Layer.h"
#include "MostlyHarmless/NodeObject.h"
#include "MostlyHarmless/Quaternion.h"
#include "MostlyHarmless/Vector3.h"

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace mh
{

class Animator;
class Node;
class PhysicsWorld;

// One body of a ragdoll as the physics world takes it: a capsule along its own Y (a ball
// when halfHeight is 0), tied to its parent part by a joint. A cone joint swings inside a
// cone around `axis` and twists within its limits; a hinge turns around `axis` only, between
// `hingeMin` and `hingeMax` degrees from where it starts. Positions and directions are in
// the world.
struct RagdollPart
{
    vector3 position{};
    quaternion rotation{};
    float radius = 0.08f;
    float halfHeight = 0.f;
    float mass = 1.f;
    // Index of the part it hangs from, before it in the list. -1 for the first.
    int parent = -1;
    vector3 joint{};
    vector3 axis{0.f, 1.f, 0.f};
    // Degrees.
    float swing = 40.f;
    float twist = 20.f;
    bool hinge = false;
    float hingeMin = 0.f;
    float hingeMax = 0.f;
    // Metres per second it starts with.
    vector3 velocity{};
};

struct RagdollDesc
{
    std::vector<RagdollPart> parts;
    // The character's node: its own collider or character controller does not collide with
    // the parts.
    Node* owner = nullptr;
    float friction = 0.6f;
    std::uint32_t layer = kLayerDefault;
    // False: the parts pass through each other. True: all collide but a part and its parent.
    bool selfCollide = false;
};

// A bone the ragdoll turns into a body.
struct RagdollBone
{
    // The bone's name: a node under the character.
    std::string bone;
    // Half the thickness of its capsule, in metres.
    float radius = 0.08f;
    // A cone joint: how far it leans from where it starts, and how far it twists each way,
    // in degrees.
    float swing = 40.f;
    float twist = 20.f;
    // A hinge in place of the cone: an elbow, a knee. It turns only around `hingeAxis`, which
    // is in the bone's own space, from `hingeMin` to `hingeMax` degrees; 0 is the pose it has
    // when the character goes limp.
    bool hinge = false;
    vector3 hingeAxis{1.f, 0.f, 0.f};
    float hingeMin = -5.f;
    float hingeMax = 140.f;
};

// Makes a character fall limp: the bones listed become bodies tied by joints, and while it is
// active the physics moves them in place of the animation. It is a node's object, on the
// character or on a node under it, like SpringBones; the bones are found by name under the
// character (the nearest node up that has an Animator on it or on a child).
//
// Each part is a capsule from its bone to the next listed bone below it (or to the bone's
// first child); a bone with several listed bones below it, like the hips, is a ball. Its
// joint to the listed bone above it is a cone, or a hinge for an elbow or a knee. The first
// bone of the list that is found above all the others is the root: the character's node
// follows it, so the node is where the body ends up.
//
// Going limp, each part starts with the speed its bone had in the animation. While active the
// Animator's clip is held still and the skin is posed from the bodies, between physics ticks
// as smoothly as other bodies. Turning it off gets the character up: over `blendTime` seconds
// each bone goes from where the fall left it to where the animation has it, and the
// character's node goes to the ground under the body (a ray down from the root finds it).
// What plays meanwhile is the Animator's business: set a get-up clip before turning it off.
//
// The character's own collider or character controller does not collide with the parts, but
// it still collides with the world; the game turns it off if it should not.
class MH_API Ragdoll : public NodeObject
{
public:
    Ragdoll();
    ~Ragdoll() override;

    void setBones(std::vector<RagdollBone> bones);
    const std::vector<RagdollBone>& bones() const { return m_entries; }
    // Fills the list from the character's bone names, for a humanoid named the usual way
    // (Hips, Spine, Head, LeftArm, LeftForeArm, LeftUpLeg, LeftLeg..., with any prefix), with
    // hinges for the forearms and the lower legs that bend the way elbows and knees do.
    // Returns how many bones it found; the list is left alone when it finds no hips. A ragdoll
    // whose list is empty when it goes limp calls this itself.
    int fillHumanoid();

    // The whole body, in kilograms, shared among the parts by their size.
    void setMass(float mass);
    float mass() const { return m_mass; }
    void setFriction(float friction);
    float friction() const { return m_friction; }
    void setLayer(std::uint32_t layer);
    std::uint32_t layer() const { return m_layer; }
    void setSelfCollide(bool selfCollide);
    bool selfCollide() const { return m_selfCollide; }
    // Seconds it takes to go from the fallen pose back to the animation. 0 snaps.
    void setBlendTime(float seconds);
    float blendTime() const { return m_blendTime; }

    // Limp or animated. Saved with the scene: a ragdoll saved active starts limp.
    void setActive(bool active);
    bool active() const { return m_active; }
    // Metres per second added to every part: the blow that knocks it down. Before the bodies
    // exist it is kept and given when they are made.
    void push(const vector3& velocity);

    // Scene::update, after the animation and the spring bones.
    void update(float dt, PhysicsWorld* world, bool stepping);
    // The bodies exist and move the bones.
    bool simulating() const;
    // Getting up: the bodies are gone and the bones are on their way back to the animation.
    bool gettingUp() const { return m_blending; }
    // Parts made the last time it went limp.
    int partCount() const { return static_cast<int>(m_parts.size()); }

protected:
    void onDetached() override;

private:
    struct Part
    {
        Node* node = nullptr;
        // The bone's rotation in the body's space, and the bone's origin from the body's
        // centre in that space.
        quaternion boneFromBody{};
        vector3 originFromBody{};
        // Getting up: where the fall left the bone, where the animation has it, and what
        // this object last wrote to the node (to tell when the animation wrote over it).
        quaternion fallen{};
        quaternion animated{};
        quaternion written{};
    };

    Node* findCharacter(Animator*& animator) const;
    bool start(PhysicsWorld& world);
    void stop();
    void beginGettingUp(PhysicsWorld& world);
    void stepGettingUp(float dt);
    void track(float dt);

    std::vector<RagdollBone> m_entries;
    float m_mass = 70.f;
    float m_friction = 0.6f;
    std::uint32_t m_layer = kLayerDefault;
    bool m_selfCollide = false;
    bool m_active = false;
    float m_blendTime = 0.4f;

    std::uint32_t m_id = 0;
    PhysicsWorld* m_world = nullptr;
    std::weak_ptr<void> m_worldAlive;
    bool m_failed = false;
    Node* m_character = nullptr;
    Animator* m_animator = nullptr;
    float m_animatorSpeed = 1.f;
    std::vector<Part> m_parts;
    vector3 m_pendingPush{};

    // Getting up.
    bool m_blending = false;
    float m_blendClock = 0.f;
    vector3 m_blendFrom{};
    vector3 m_blendTo{};

    // The listed bones while animated, to know how fast each moves when it goes limp.
    const void* m_trackedScene = nullptr;
    std::uint64_t m_trackedVersion = ~0ull;
    std::vector<Node*> m_trackedNodes;
    std::vector<vector3> m_trackedNow;
    std::vector<vector3> m_trackedVelocity;
    bool m_trackedOnce = false;
};

} // namespace mh
