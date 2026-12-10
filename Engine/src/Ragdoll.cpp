#include "MostlyHarmless/Ragdoll.h"

#include "MostlyHarmless/Animator.h"
#include "MostlyHarmless/Log.h"
#include "MostlyHarmless/Matrix4.h"
#include "MostlyHarmless/Node.h"
#include "MostlyHarmless/PhysicsWorld.h"
#include "MostlyHarmless/Scene.h"
#include "MostlyHarmless/SoftBody.h"

#include <algorithm>
#include <cctype>
#include <cmath>

namespace mh
{

namespace
{

vector3 originOf(const Matrix4& world)
{
    return {world.m[12], world.m[13], world.m[14]};
}

// How a node is turned in the world, without its scale.
quaternion worldRotation(const Node& node)
{
    Matrix4 frame = softBodyFrame(node.worldMatrix());
    frame.m[12] = 0.f;
    frame.m[13] = 0.f;
    frame.m[14] = 0.f;
    return quaternion::fromMatrix(frame).normalized();
}

// The shortest turn that takes the direction from to the direction to. Both of length one.
quaternion turnFromTo(const vector3& from, const vector3& to)
{
    const float cosine = dot(from, to);
    if (cosine < -0.9999f)
    {
        vector3 axis = cross(from, std::fabs(from.x) < 0.9f ? vector3{1.f, 0.f, 0.f} : vector3{0.f, 1.f, 0.f});
        axis = axis.normalized();
        return quaternion{axis.x, axis.y, axis.z, 0.f};
    }
    const vector3 axis = cross(from, to);
    return quaternion{axis.x, axis.y, axis.z, 1.f + cosine}.normalized();
}

quaternion blend(const quaternion& a, const quaternion& b, float weight)
{
    const float sign = (a.x * b.x + a.y * b.y + a.z * b.z + a.w * b.w) < 0.f ? -1.f : 1.f;
    const float keep = 1.f - weight;
    return quaternion{
               a.x * keep + b.x * sign * weight,
               a.y * keep + b.y * sign * weight,
               a.z * keep + b.z * sign * weight,
               a.w * keep + b.w * sign * weight}
        .normalized();
}

bool sameRotation(const quaternion& a, const quaternion& b)
{
    return a.x == b.x && a.y == b.y && a.z == b.z && a.w == b.w;
}

Animator* animatorOn(Node& node)
{
    for (const auto& object : node.objects())
    {
        if (object && object->asAnimator())
        {
            return object->asAnimator();
        }
    }
    return nullptr;
}

float lengthOf(const vector3& v)
{
    return std::sqrt(dot(v, v));
}

int depthOf(const Node* node)
{
    int count = 0;
    for (; node; node = node->parent())
    {
        ++count;
    }
    return count;
}

std::string lowered(const std::string& text)
{
    std::string out = text;
    for (char& c : out)
    {
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    }
    return out;
}

bool endsWith(const std::string& text, const char* tail)
{
    const std::string end(tail);
    return text.size() >= end.size() && text.compare(text.size() - end.size(), end.size(), end) == 0;
}

// The first node under `node` whose lowered name ends with one of the tails, tails in order
// of preference.
Node* findEnding(Node& node, std::initializer_list<const char*> tails)
{
    struct Search
    {
        static Node* under(Node& at, const char* tail)
        {
            for (const auto& child : at.children())
            {
                if (!child)
                {
                    continue;
                }
                if (endsWith(lowered(child->name()), tail))
                {
                    return child.get();
                }
                if (Node* found = under(*child, tail))
                {
                    return found;
                }
            }
            return nullptr;
        }
    };
    for (const char* tail : tails)
    {
        if (Node* found = Search::under(node, tail))
        {
            return found;
        }
    }
    return nullptr;
}

} // namespace

Ragdoll::Ragdoll() : NodeObject(NodeObjectKind::Ragdoll) {}

Ragdoll::~Ragdoll()
{
    // The world may be gone before the scene's nodes: only a living world is asked.
    if (m_id != 0 && m_world && !m_worldAlive.expired())
    {
        m_world->destroyRagdoll(m_id);
    }
}

void Ragdoll::onDetached()
{
    stop();
}

void Ragdoll::setBones(std::vector<RagdollBone> bones)
{
    m_entries = std::move(bones);
    m_failed = false;
    stop();
}

void Ragdoll::setMass(float mass)
{
    m_mass = std::max(0.1f, mass);
}

void Ragdoll::setFriction(float friction)
{
    m_friction = std::max(0.f, friction);
}

void Ragdoll::setLayer(std::uint32_t layer)
{
    m_layer = layer;
}

void Ragdoll::setSelfCollide(bool selfCollide)
{
    m_selfCollide = selfCollide;
}

void Ragdoll::setBlendTime(float seconds)
{
    m_blendTime = std::max(0.f, seconds);
}

void Ragdoll::setActive(bool active)
{
    if (m_active == active)
    {
        return;
    }
    m_active = active;
    m_failed = false;
    if (!active)
    {
        // The next update gets the character up: it needs the world to find the ground.
        m_pendingPush = {};
    }
}

void Ragdoll::push(const vector3& velocity)
{
    if (simulating())
    {
        m_world->addRagdollVelocity(m_id, velocity);
    }
    else
    {
        m_pendingPush = m_pendingPush + velocity;
    }
}

bool Ragdoll::simulating() const
{
    return m_id != 0 && m_world && !m_worldAlive.expired() && m_world->ragdollAlive(m_id);
}

Node* Ragdoll::findCharacter(Animator*& animator) const
{
    animator = nullptr;
    Node* own = node();
    if (!own)
    {
        return nullptr;
    }
    // The nearest node, from this one up, that has an Animator on it or on one of its
    // children. With none, the bones are looked for under this node's parent.
    for (Node* level = own; level; level = level->parent())
    {
        if (Animator* found = animatorOn(*level))
        {
            animator = found;
            return level;
        }
        for (const auto& child : level->children())
        {
            if (child)
            {
                if (Animator* found = animatorOn(*child))
                {
                    animator = found;
                    return level;
                }
            }
        }
    }
    return own->parent() ? own->parent() : own;
}

int Ragdoll::fillHumanoid()
{
    Animator* animator = nullptr;
    Node* character = findCharacter(animator);
    if (!character)
    {
        return 0;
    }
    Node* hips = findEnding(*character, {"hips", "pelvis"});
    if (!hips)
    {
        return 0;
    }
    Node* head = findEnding(*hips, {"head"});
    // Radii are for an adult about 0.6 m from hips to head; another size takes its share.
    float size = 1.f;
    if (head)
    {
        size = lengthOf(originOf(head->worldMatrix()) - originOf(hips->worldMatrix())) / 0.6f;
        size = std::clamp(size, 0.1f, 5.f);
    }
    std::vector<RagdollBone> bones;
    // Returns the index of the bone added, or -1.
    const auto add = [&](Node* bone, float radius, float swing, float twist) {
        if (!bone)
        {
            return -1;
        }
        for (const RagdollBone& have : bones)
        {
            if (have.bone == bone->name())
            {
                return -1;
            }
        }
        RagdollBone made;
        made.bone = bone->name();
        made.radius = radius * size;
        made.swing = swing;
        made.twist = twist;
        bones.push_back(made);
        return static_cast<int>(bones.size()) - 1;
    };
    // Which way the character faces, from its own hips: forward is up across the line from
    // its left leg to its right one.
    vector3 forward{0.f, 0.f, 0.f};
    {
        Node* left = findEnding(*hips, {"leftupleg", "leftupperleg", "leftthigh"});
        Node* right = findEnding(*hips, {"rightupleg", "rightupperleg", "rightthigh"});
        if (left && right)
        {
            const vector3 across = originOf(right->worldMatrix()) - originOf(left->worldMatrix());
            const vector3 facing = cross(vector3{0.f, 1.f, 0.f}, across);
            if (lengthOf(facing) > 1.0e-5f)
            {
                forward = facing / lengthOf(facing);
            }
        }
    }
    // An elbow or a knee: a hinge across the limb, that opens toward `toward` and no other way.
    const auto hinge = [&](int index, Node* bone, const vector3& toward) {
        if (index < 0 || !bone || lengthOf(forward) < 0.5f)
        {
            return;
        }
        vector3 end = originOf(bone->worldMatrix());
        for (const auto& child : bone->children())
        {
            if (child)
            {
                end = originOf(child->worldMatrix());
                break;
            }
        }
        const vector3 along = end - originOf(bone->worldMatrix());
        if (lengthOf(along) < 1.0e-4f)
        {
            return;
        }
        // Turning by a positive angle around this axis takes the limb toward `toward`.
        const vector3 axis = cross(along / lengthOf(along), toward);
        if (lengthOf(axis) < 0.2f)
        {
            return;
        }
        RagdollBone& made = bones[static_cast<std::size_t>(index)];
        made.hinge = true;
        made.hingeAxis = worldRotation(*bone).conjugated().rotate(axis / lengthOf(axis));
        made.hingeMin = -5.f;
        made.hingeMax = 140.f;
    };
    add(hips, 0.12f, 40.f, 20.f);
    add(findEnding(*hips, {"spine"}), 0.11f, 20.f, 15.f);
    add(findEnding(*hips, {"spine2", "chest", "spine1"}), 0.12f, 20.f, 15.f);
    add(head, 0.10f, 35.f, 30.f);
    for (const char* side : {"left", "right"})
    {
        const std::string s(side);
        const std::string arm = s + "arm";
        const std::string upperArm = s + "upperarm";
        const std::string foreArm = s + "forearm";
        const std::string lowerArm = s + "lowerarm";
        const std::string upLeg = s + "upleg";
        const std::string upperLeg = s + "upperleg";
        const std::string thigh = s + "thigh";
        const std::string leg = s + "leg";
        const std::string lowerLeg = s + "lowerleg";
        const std::string calf = s + "calf";
        add(findEnding(*hips, {arm.c_str(), upperArm.c_str()}), 0.045f, 80.f, 40.f);
        // A forearm folds forward, a shin folds back.
        Node* foreArmBone = findEnding(*hips, {foreArm.c_str(), lowerArm.c_str()});
        hinge(add(foreArmBone, 0.04f, 70.f, 10.f), foreArmBone, forward);
        add(findEnding(*hips, {upLeg.c_str(), upperLeg.c_str(), thigh.c_str()}), 0.07f, 60.f, 20.f);
        Node* legBone = findEnding(*hips, {leg.c_str(), lowerLeg.c_str(), calf.c_str()});
        hinge(add(legBone, 0.055f, 60.f, 5.f), legBone, forward * -1.f);
    }
    const int count = static_cast<int>(bones.size());
    setBones(std::move(bones));
    return count;
}

bool Ragdoll::start(PhysicsWorld& world)
{
    m_parts.clear();
    if (m_entries.empty())
    {
        // Nothing listed: a humanoid named the usual way lists itself.
        fillHumanoid();
        m_failed = false;
    }
    Animator* animator = nullptr;
    Node* character = findCharacter(animator);
    if (!character)
    {
        return false;
    }
    struct Found
    {
        Node* node = nullptr;
        const RagdollBone* entry = nullptr;
    };
    std::vector<Found> found;
    for (const RagdollBone& entry : m_entries)
    {
        Node* bone = entry.bone.empty() ? nullptr : character->find(entry.bone);
        if (!bone)
        {
            continue;
        }
        bool twice = false;
        for (const Found& have : found)
        {
            twice = twice || have.node == bone;
        }
        if (!twice)
        {
            found.push_back({bone, &entry});
        }
    }
    if (found.empty())
    {
        logError("Ragdoll '%s': none of its bones is under the character", node() ? node()->name().c_str() : "");
        return false;
    }
    // Parents before children.
    std::stable_sort(found.begin(), found.end(), [](const Found& a, const Found& b) {
        return depthOf(a.node) < depthOf(b.node);
    });
    const auto indexOf = [&](const Node* bone) {
        for (std::size_t i = 0; i < found.size(); ++i)
        {
            if (found[i].node == bone)
            {
                return static_cast<int>(i);
            }
        }
        return -1;
    };
    const auto parentOf = [&](const Node* bone) {
        for (const Node* up = bone->parent(); up; up = up->parent())
        {
            const int index = indexOf(up);
            if (index >= 0)
            {
                return index;
            }
        }
        return -1;
    };

    RagdollDesc desc;
    desc.owner = character;
    desc.friction = m_friction;
    desc.layer = m_layer;
    desc.selfCollide = m_selfCollide;
    std::vector<float> volumes;
    float volumeSum = 0.f;
    for (std::size_t i = 0; i < found.size(); ++i)
    {
        Node* bone = found[i].node;
        const RagdollBone& entry = *found[i].entry;
        const float radius = std::max(entry.radius, 0.005f);
        const vector3 origin = originOf(bone->worldMatrix());
        const int parent = parentOf(bone);
        if (parent < 0 && i != 0)
        {
            logError("Ragdoll: bone '%s' is not under '%s'; it falls on its own", bone->name().c_str(),
                     found[0].node->name().c_str());
        }

        // Where the part ends: the one listed bone below it, or its first child bone.
        vector3 end = origin;
        bool hasEnd = false;
        int below = 0;
        for (std::size_t other = 0; other < found.size(); ++other)
        {
            if (parentOf(found[other].node) == static_cast<int>(i))
            {
                ++below;
                end = originOf(found[other].node->worldMatrix());
            }
        }
        if (below == 1)
        {
            hasEnd = true;
        }
        else if (below == 0)
        {
            for (const auto& child : bone->children())
            {
                if (child)
                {
                    end = originOf(child->worldMatrix());
                    hasEnd = true;
                    break;
                }
            }
        }
        vector3 along = end - origin;
        float length = hasEnd ? lengthOf(along) : 0.f;
        vector3 direction{0.f, 1.f, 0.f};
        if (length > radius * 0.5f)
        {
            direction = along / length;
        }
        else
        {
            // A ball: turned the way it comes out of its parent.
            length = 0.f;
            if (parent >= 0)
            {
                const vector3 from = origin - originOf(found[static_cast<std::size_t>(parent)].node->worldMatrix());
                const float fromLength = lengthOf(from);
                if (fromLength > 1.0e-4f)
                {
                    direction = from / fromLength;
                }
            }
        }

        RagdollPart part;
        part.radius = radius;
        part.halfHeight = std::max(0.f, length * 0.5f - radius);
        part.rotation = turnFromTo(vector3{0.f, 1.f, 0.f}, direction);
        part.position = origin + direction * (length * 0.5f);
        part.parent = parent;
        part.joint = origin;
        part.axis = direction;
        part.swing = entry.swing;
        part.twist = entry.twist;
        if (entry.hinge && parent >= 0 && lengthOf(entry.hingeAxis) > 1.0e-4f)
        {
            part.hinge = true;
            part.axis = worldRotation(*bone).rotate(entry.hingeAxis / lengthOf(entry.hingeAxis));
            part.hingeMin = std::min(entry.hingeMin, 0.f);
            part.hingeMax = std::max(entry.hingeMax, 0.f);
        }
        // The speed the bone had in the animation, when it was being followed.
        const std::size_t entryIndex = static_cast<std::size_t>(&entry - m_entries.data());
        if (m_trackedOnce && entryIndex < m_trackedVelocity.size())
        {
            vector3 speed = m_trackedVelocity[entryIndex];
            const float fast = lengthOf(speed);
            if (fast > 25.f)
            {
                speed = speed * (25.f / fast);
            }
            part.velocity = speed;
        }
        const float volume = 3.14159265f * radius * radius * (2.f * part.halfHeight) +
                             (4.f / 3.f) * 3.14159265f * radius * radius * radius;
        volumes.push_back(volume);
        volumeSum += volume;
        desc.parts.push_back(part);

        Part kept;
        kept.node = bone;
        const quaternion bodyInverse = part.rotation.conjugated();
        kept.boneFromBody = (bodyInverse * worldRotation(*bone)).normalized();
        kept.originFromBody = bodyInverse.rotate(origin - part.position);
        kept.animated = bone->rotation();
        kept.fallen = kept.animated;
        kept.written = kept.animated;
        m_parts.push_back(kept);
    }
    for (std::size_t i = 0; i < desc.parts.size(); ++i)
    {
        desc.parts[i].mass = std::max(0.05f, m_mass * volumes[i] / std::max(volumeSum, 1.0e-6f));
    }

    m_id = world.createRagdoll(desc);
    if (m_id == 0)
    {
        m_parts.clear();
        return false;
    }
    m_world = &world;
    m_worldAlive = world.softBodyOwner();
    m_character = character;
    m_animator = animator;
    m_blending = false;
    if (m_animator)
    {
        // The clip is held where it is: the bones that are no part still have a pose.
        m_animatorSpeed = m_animator->speed();
        m_animator->setSpeed(0.f);
    }
    if (dot(m_pendingPush, m_pendingPush) > 0.f)
    {
        world.addRagdollVelocity(m_id, m_pendingPush);
        m_pendingPush = {};
    }
    return true;
}

void Ragdoll::stop()
{
    if (m_id == 0 && !m_blending)
    {
        return;
    }
    if (m_world && !m_worldAlive.expired())
    {
        m_world->destroyRagdoll(m_id);
    }
    m_id = 0;
    m_world = nullptr;
    m_parts.clear();
    // The Animator is looked for again: the one kept may be gone with its node.
    Animator* animator = nullptr;
    findCharacter(animator);
    if (animator && animator == m_animator)
    {
        animator->setBoneRotations({});
        animator->setSpeed(m_animatorSpeed);
    }
    m_animator = nullptr;
    m_character = nullptr;
    m_blending = false;
}

void Ragdoll::track(float dt)
{
    Node* own = node();
    const Scene* scene = own ? own->scene() : nullptr;
    if (!own || !scene)
    {
        m_trackedOnce = false;
        return;
    }
    if (m_trackedScene != scene || m_trackedVersion != scene->structureVersion() ||
        m_trackedNodes.size() != m_entries.size())
    {
        m_trackedScene = scene;
        m_trackedVersion = scene->structureVersion();
        m_trackedNodes.assign(m_entries.size(), nullptr);
        m_trackedNow.assign(m_entries.size(), vector3{});
        m_trackedVelocity.assign(m_entries.size(), vector3{});
        m_trackedOnce = false;
        Animator* animator = nullptr;
        if (Node* character = findCharacter(animator))
        {
            for (std::size_t i = 0; i < m_entries.size(); ++i)
            {
                m_trackedNodes[i] = m_entries[i].bone.empty() ? nullptr : character->find(m_entries[i].bone);
            }
        }
    }
    for (std::size_t i = 0; i < m_trackedNodes.size(); ++i)
    {
        if (!m_trackedNodes[i])
        {
            continue;
        }
        const vector3 now = originOf(m_trackedNodes[i]->worldMatrix());
        if (m_trackedOnce && dt > 1.0e-5f)
        {
            m_trackedVelocity[i] = (now - m_trackedNow[i]) / dt;
        }
        m_trackedNow[i] = now;
    }
    m_trackedOnce = true;
}

void Ragdoll::beginGettingUp(PhysicsWorld& world)
{
    // Where the fall left each bone, and where the root is, before the bodies go.
    const vector3 root = m_parts.empty() ? vector3{} : originOf(m_parts[0].node->worldMatrix());
    for (Part& part : m_parts)
    {
        part.fallen = part.node->rotation();
        part.written = part.fallen;
    }
    if (m_world && !m_worldAlive.expired())
    {
        m_world->destroyRagdoll(m_id);
    }
    m_id = 0;
    if (m_animator)
    {
        m_animator->setSpeed(m_animatorSpeed);
    }
    // The character stands where the body lies: on the ground under its root.
    float ground = root.y;
    PhysicsHit hit;
    if (world.raycast(root + vector3{0.f, 0.3f, 0.f}, vector3{0.f, -1.f, 0.f}, 4.f, hit, kLayerAll, m_character, true))
    {
        ground = hit.point.y;
    }
    const vector3 target{root.x, ground, root.z};
    m_blendFrom = m_character->position();
    m_blendTo = target;
    if (const Node* above = m_character->parent())
    {
        const Matrix4 inverse = above->worldMatrix().inverse();
        m_blendTo = {
            inverse.m[0] * target.x + inverse.m[4] * target.y + inverse.m[8] * target.z + inverse.m[12],
            inverse.m[1] * target.x + inverse.m[5] * target.y + inverse.m[9] * target.z + inverse.m[13],
            inverse.m[2] * target.x + inverse.m[6] * target.y + inverse.m[10] * target.z + inverse.m[14]};
    }
    m_blending = true;
    m_blendClock = 0.f;
}

void Ragdoll::stepGettingUp(float dt)
{
    // A node may have been taken out of the scene since the fall.
    Animator* animator = nullptr;
    Node* character = findCharacter(animator);
    bool whole = character == m_character && animator == m_animator;
    for (const Part& part : m_parts)
    {
        whole = whole && character && character->find(part.node ? part.node->name() : std::string()) == part.node;
    }
    if (!whole)
    {
        m_blending = false;
        m_parts.clear();
        m_animator = nullptr;
        m_character = nullptr;
        return;
    }
    m_blendClock += dt;
    const float t = m_blendTime > 1.0e-4f ? std::min(m_blendClock / m_blendTime, 1.f) : 1.f;
    // Eased at both ends.
    const float s = t * t * (3.f - 2.f * t);
    std::vector<BoneRotation> overrides;
    overrides.reserve(m_parts.size());
    for (Part& part : m_parts)
    {
        // What the node holds that this object did not write is what the animation wrote.
        if (!sameRotation(part.node->rotation(), part.written))
        {
            part.animated = part.node->rotation();
        }
        part.node->setRotation(blend(part.fallen, part.animated, s));
        part.written = part.node->rotation();
        overrides.push_back({part.node->name(), part.written});
    }
    m_character->setPosition(m_blendFrom + (m_blendTo - m_blendFrom) * s);
    if (t < 1.f)
    {
        if (m_animator)
        {
            m_animator->setBoneRotations(overrides);
        }
        return;
    }
    for (Part& part : m_parts)
    {
        part.node->setRotation(part.animated);
    }
    if (m_animator)
    {
        m_animator->setBoneRotations({});
    }
    m_blending = false;
    m_parts.clear();
    m_animator = nullptr;
    m_character = nullptr;
}

void Ragdoll::update(float dt, PhysicsWorld* world, bool stepping)
{
    if (!world || !stepping)
    {
        stop();
        m_trackedOnce = false;
        return;
    }
    if (!m_active)
    {
        if (m_id != 0)
        {
            if (simulating() && m_character && !m_parts.empty())
            {
                beginGettingUp(*world);
            }
            else
            {
                stop();
            }
        }
        if (m_blending)
        {
            stepGettingUp(dt);
        }
        else
        {
            track(dt);
        }
        return;
    }
    if (m_blending)
    {
        // Knocked down again while getting up: it falls from the pose it has now.
        m_blending = false;
        m_parts.clear();
    }
    if (m_failed)
    {
        return;
    }
    if (m_id != 0 && !simulating())
    {
        // The world was reset under it.
        m_id = 0;
        m_parts.clear();
    }
    if (m_id == 0 && !start(*world))
    {
        m_failed = true;
        return;
    }
    // A node may have been taken out of the scene since the parts were made.
    Animator* animator = nullptr;
    Node* character = findCharacter(animator);
    if (character != m_character || animator != m_animator)
    {
        m_animator = nullptr;
        stop();
        m_failed = !start(*world);
        if (m_failed)
        {
            return;
        }
    }
    for (const Part& part : m_parts)
    {
        if (m_character->find(part.node ? part.node->name() : std::string()) != part.node)
        {
            stop();
            return;
        }
    }

    std::vector<vector3> positions;
    std::vector<quaternion> rotations;
    if (!m_world->ragdollPose(m_id, positions, rotations) || positions.size() != m_parts.size())
    {
        return;
    }
    std::vector<BoneRotation> overrides;
    overrides.reserve(m_parts.size());
    for (std::size_t i = 0; i < m_parts.size(); ++i)
    {
        const Part& part = m_parts[i];
        const quaternion world = (rotations[i] * part.boneFromBody).normalized();
        const Node* parent = part.node->parent();
        const quaternion local = parent ? (worldRotation(*parent).conjugated() * world).normalized() : world;
        part.node->setRotation(local);
        overrides.push_back({part.node->name(), part.node->rotation()});
        if (i == 0)
        {
            // The character's node goes where the root part is: the other bones only turn.
            const vector3 wanted = positions[0] + rotations[0].rotate(part.originFromBody);
            const vector3 now = originOf(part.node->worldMatrix());
            const vector3 delta = wanted - now;
            if (dot(delta, delta) > 1.0e-10f)
            {
                const vector3 target = originOf(m_character->worldMatrix()) + delta;
                vector3 placed = target;
                if (const Node* above = m_character->parent())
                {
                    const Matrix4 inverse = above->worldMatrix().inverse();
                    placed = {
                        inverse.m[0] * target.x + inverse.m[4] * target.y + inverse.m[8] * target.z + inverse.m[12],
                        inverse.m[1] * target.x + inverse.m[5] * target.y + inverse.m[9] * target.z + inverse.m[13],
                        inverse.m[2] * target.x + inverse.m[6] * target.y + inverse.m[10] * target.z + inverse.m[14]};
                }
                m_character->setPosition(placed);
            }
        }
    }
    if (m_animator)
    {
        // The skin is posed from the clip, not from the nodes: the Animator is told.
        m_animator->setBoneRotations(overrides);
    }
}

} // namespace mh
