#pragma once

#include "MostlyHarmless/Api.h"
#include "MostlyHarmless/Matrix4.h"
#include "MostlyHarmless/NodeObject.h"
#include "MostlyHarmless/Quaternion.h"
#include "MostlyHarmless/Vector3.h"

#include <cstdint>
#include <string>
#include <vector>

namespace mh
{

class Animator;
class Node;

// One bone that swings, or a whole chain from it.
struct SpringBoneEntry
{
    // The bone's name: a node under the character.
    std::string bone;
    // True: every bone below it that has a child swings too (a strand of hair is one entry).
    bool chain = true;
    // Negative: the SpringBones' own value.
    float stiffness = -1.f;
    float drag = -1.f;
    float radius = -1.f;
    // How much of the SpringBones' force this bone takes: 0 for one gravity does not pull.
    float forceScale = 1.f;
};

// A ball the swinging bones stay out of, carried by a bone of the body.
struct SpringBoneCollider
{
    std::string bone;
    // From the bone's origin, in metres, along the bone's own axes (its scale is not applied).
    vector3 offset{};
    float radius = 0.1f;
};

// Secondary motion for bones a character already has: hair, tails, skirts, ribbons, sleeves.
// Each listed bone is a pendulum on a spring. After the animation has posed it, the bone is
// turned to point at a tip that lags behind, is pulled back toward the animated direction,
// keeps its distance from the bone and stays out of the collider balls. The mesh is the
// character's own: nothing new is drawn. (A Cloth or a Rope makes a mesh of its own.)
//
// It goes on a node of the character: the node that has the Animator, or a child of the
// character beside it. The bones are found by name under the character. It writes the
// bones' rotations to their nodes and hands them to the Animator, which poses the skin.
//
// stiffness, drag and force are per tick of 1/60 s, as in the SpringBone scripts common in
// Unity projects, so a rig made for one carries over: stiffness is how far (metres) the tip is pulled
// toward where the animation points the bone, drag the share of its speed it loses, force a
// push in the world (gravity is a small negative y). It needs no physics world and runs
// whenever the scene updates; in the editor, which does not update the scene, nothing swings.
class MH_API SpringBones : public NodeObject
{
public:
    SpringBones();
    ~SpringBones() override;

    void setStiffness(float stiffness) { m_stiffness = stiffness < 0.f ? 0.f : stiffness; }
    float stiffness() const { return m_stiffness; }
    void setDrag(float drag) { m_drag = drag < 0.f ? 0.f : (drag > 1.f ? 1.f : drag); }
    float drag() const { return m_drag; }
    void setForce(const vector3& force) { m_force = force; }
    const vector3& force() const { return m_force; }
    // How far a tip stays from a collider ball, on top of the ball's radius.
    void setRadius(float radius) { m_radius = radius < 0.f ? 0.f : radius; }
    float radius() const { return m_radius; }
    // 0 leaves the animation as it is, 1 is the full swing.
    void setWeight(float weight) { m_weight = weight < 0.f ? 0.f : (weight > 1.f ? 1.f : weight); }
    float weight() const { return m_weight; }

    void setBones(std::vector<SpringBoneEntry> bones);
    const std::vector<SpringBoneEntry>& bones() const { return m_entries; }
    void setColliders(std::vector<SpringBoneCollider> colliders);
    const std::vector<SpringBoneCollider>& colliders() const { return m_colliders; }

    // Scene::update, after the animation. Finds the bones when the scene's tree changed.
    void update(float dt);
    // Every tip back on its bone: the next update starts from the animated pose.
    void resetSimulation();
    // The bones that swing, after the last update: entries whose bone was found and has a
    // child, with the bones of their chains.
    int simulatedBoneCount() const { return static_cast<int>(m_bones.size()); }
    int resolvedColliderCount() const;
    // Where the tip of the bone called name is, in the world. False when it does not swing.
    bool tipPosition(const std::string& name, vector3& out) const;

protected:
    void onDetached() override;

private:
    struct Bone
    {
        Node* node = nullptr;
        Node* child = nullptr;
        float stiffness = 0.f;
        float drag = 0.f;
        float radius = 0.f;
        float forceScale = 1.f;
        // The rotation the animation gave it, and what this object last wrote over it.
        quaternion animated;
        quaternion written;
        bool hasWritten = false;
        vector3 tip{};
        vector3 previous{};
        bool started = false;
    };
    struct Ball
    {
        Node* node = nullptr;
        vector3 offset{};
        float radius = 0.f;
        vector3 centre{};
    };

    void bind();
    void addBone(Node& node, const SpringBoneEntry& entry, bool descend);
    void release();

    float m_stiffness = 0.01f;
    float m_drag = 0.4f;
    vector3 m_force{0.f, -0.0001f, 0.f};
    float m_radius = 0.05f;
    float m_weight = 1.f;
    std::vector<SpringBoneEntry> m_entries;
    std::vector<SpringBoneCollider> m_colliders;

    bool m_bound = false;
    const void* m_boundScene = nullptr;
    std::uint64_t m_boundVersion = ~0ull;
    Animator* m_animator = nullptr;
    std::vector<Bone> m_bones;
    std::vector<Ball> m_balls;
    float m_time = 0.f;
    vector3 m_origin{};
    bool m_hasOrigin = false;
};

} // namespace mh
