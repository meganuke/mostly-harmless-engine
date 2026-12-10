#include "MostlyHarmless/SpringBones.h"

#include "MostlyHarmless/Animator.h"
#include "MostlyHarmless/Node.h"
#include "MostlyHarmless/Scene.h"
#include "MostlyHarmless/SoftBody.h"

#include <algorithm>
#include <cmath>

namespace mh
{

namespace
{

constexpr float kTick = 1.f / 60.f;
constexpr int kMaxTicks = 4;
// A character that moves further than this between two updates has jumped (a respawn):
// the tips go with it instead of being dragged across.
constexpr float kJump = 1.f;

vector3 originOf(const Matrix4& world)
{
    return {world.m[12], world.m[13], world.m[14]};
}

vector3 transformPoint(const Matrix4& m, const vector3& p)
{
    return {
        m.m[0] * p.x + m.m[4] * p.y + m.m[8] * p.z + m.m[12],
        m.m[1] * p.x + m.m[5] * p.y + m.m[9] * p.z + m.m[13],
        m.m[2] * p.x + m.m[6] * p.y + m.m[10] * p.z + m.m[14]};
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
        // Opposite: half a turn about any axis across from.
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

} // namespace

SpringBones::SpringBones() : NodeObject(NodeObjectKind::SpringBones) {}

SpringBones::~SpringBones() = default;

void SpringBones::onDetached()
{
    release();
}

void SpringBones::release()
{
    // The Animator may already be gone with its node: it is only told while this object is
    // bound to the tree it was found in (update binds again when the tree changes).
    m_bones.clear();
    m_balls.clear();
    m_animator = nullptr;
    m_bound = false;
    m_hasOrigin = false;
}

void SpringBones::setBones(std::vector<SpringBoneEntry> bones)
{
    m_entries = std::move(bones);
    m_bound = false;
}

void SpringBones::setColliders(std::vector<SpringBoneCollider> colliders)
{
    m_colliders = std::move(colliders);
    m_bound = false;
}

void SpringBones::resetSimulation()
{
    for (Bone& bone : m_bones)
    {
        bone.started = false;
    }
}

int SpringBones::resolvedColliderCount() const
{
    return static_cast<int>(m_balls.size());
}

bool SpringBones::tipPosition(const std::string& name, vector3& out) const
{
    for (const Bone& bone : m_bones)
    {
        if (bone.node && bone.node->name() == name && bone.started)
        {
            out = bone.tip;
            return true;
        }
    }
    return false;
}

void SpringBones::addBone(Node& node, const SpringBoneEntry& entry, bool descend)
{
    Node* child = nullptr;
    for (const auto& candidate : node.children())
    {
        if (candidate)
        {
            child = candidate.get();
            break;
        }
    }
    if (!child)
    {
        // The last bone of a chain: it is the tip of the one above.
        return;
    }
    const bool known =
        std::any_of(m_bones.begin(), m_bones.end(), [&](const Bone& bone) { return bone.node == &node; });
    if (!known)
    {
        Bone bone;
        bone.node = &node;
        bone.child = child;
        bone.stiffness = entry.stiffness >= 0.f ? entry.stiffness : m_stiffness;
        bone.drag = entry.drag >= 0.f ? std::min(entry.drag, 1.f) : m_drag;
        bone.radius = entry.radius >= 0.f ? entry.radius : m_radius;
        bone.forceScale = entry.forceScale;
        bone.animated = node.rotation();
        // Parents come before their children: a chain is walked from its root.
        m_bones.push_back(bone);
    }
    if (descend)
    {
        for (const auto& below : node.children())
        {
            if (below)
            {
                addBone(*below, entry, true);
            }
        }
    }
}

void SpringBones::bind()
{
    Animator* before = m_animator;
    m_bones.clear();
    m_balls.clear();
    m_animator = nullptr;
    Node* own = node();
    m_bound = true;
    if (!own)
    {
        return;
    }
    // The character: the nearest node, from this one up, that has an Animator on it or on
    // one of its children. With none, the bones are looked for under this node's parent.
    Node* character = nullptr;
    for (Node* level = own; level && !character; level = level->parent())
    {
        if (Animator* found = animatorOn(*level))
        {
            m_animator = found;
            character = level;
            break;
        }
        for (const auto& child : level->children())
        {
            if (child)
            {
                if (Animator* found = animatorOn(*child))
                {
                    m_animator = found;
                    character = level;
                    break;
                }
            }
        }
    }
    if (!character)
    {
        character = own->parent() ? own->parent() : own;
    }
    if (before && before != m_animator)
    {
        // Left as it is: before may be a pointer to an Animator that no longer exists.
    }
    for (const SpringBoneEntry& entry : m_entries)
    {
        if (entry.bone.empty())
        {
            continue;
        }
        if (Node* found = character->find(entry.bone))
        {
            addBone(*found, entry, entry.chain);
        }
    }
    // A chain listed after one of its own bones would put a child before its parent.
    std::stable_sort(m_bones.begin(), m_bones.end(), [](const Bone& a, const Bone& b) {
        const auto depth = [](const Node* node) {
            int count = 0;
            for (; node; node = node->parent())
            {
                ++count;
            }
            return count;
        };
        return depth(a.node) < depth(b.node);
    });
    for (const SpringBoneCollider& collider : m_colliders)
    {
        if (Node* found = collider.bone.empty() ? nullptr : character->find(collider.bone))
        {
            Ball ball;
            ball.node = found;
            ball.offset = collider.offset;
            ball.radius = std::max(collider.radius, 0.f);
            m_balls.push_back(ball);
        }
    }
    m_hasOrigin = false;
}

void SpringBones::update(float dt)
{
    Node* own = node();
    if (!own)
    {
        return;
    }
    const Scene* scene = own->scene();
    const std::uint64_t version = scene ? scene->structureVersion() : 0;
    if (!m_bound || m_boundScene != scene || m_boundVersion != version)
    {
        // The nodes kept may be gone: found again by name.
        bind();
        m_boundScene = scene;
        m_boundVersion = version;
    }
    if (m_bones.empty())
    {
        return;
    }

    m_time += std::max(dt, 0.f);
    int ticks = 0;
    while (m_time >= kTick && ticks < kMaxTicks)
    {
        m_time -= kTick;
        ++ticks;
    }
    if (m_time >= kTick)
    {
        // A long frame: the rest is dropped, not run later.
        m_time = std::fmod(m_time, kTick);
    }
    // Between two ticks the bones point part of the way from the last tip to this one.
    const float between = m_time / kTick;

    const vector3 origin = originOf(own->worldMatrix());
    vector3 jump{};
    if (m_hasOrigin && (origin - m_origin).lengthSquared() > kJump * kJump)
    {
        jump = origin - m_origin;
    }
    m_origin = origin;
    m_hasOrigin = true;

    for (Ball& ball : m_balls)
    {
        ball.centre = transformPoint(softBodyFrame(ball.node->worldMatrix()), ball.offset);
    }

    for (Bone& bone : m_bones)
    {
        // What the animation wants: the rotation someone else wrote this frame, or the one
        // it had when nobody has written since this object did.
        const quaternion current = bone.node->rotation();
        if (!bone.hasWritten || !sameRotation(current, bone.written))
        {
            bone.animated = current;
        }
        bone.node->setRotation(bone.animated);

        const vector3 base = originOf(bone.node->worldMatrix());
        const vector3 restTip = originOf(bone.child->worldMatrix());
        const float length = (restTip - base).length();
        if (length < 1.0e-6f)
        {
            continue;
        }
        const vector3 restDirection = (restTip - base) / length;
        if (!bone.started)
        {
            bone.tip = restTip;
            bone.previous = restTip;
            bone.started = true;
        }
        bone.tip += jump;
        bone.previous += jump;
        for (int tick = 0; tick < ticks; ++tick)
        {
            vector3 next =
                bone.tip + (bone.tip - bone.previous) * (1.f - bone.drag) + restDirection * bone.stiffness + m_force * bone.forceScale;
            const auto onLength = [&](const vector3& point) {
                const vector3 out = point - base;
                const float distance = out.length();
                return distance > 1.0e-9f ? base + out * (length / distance) : restTip;
            };
            next = onLength(next);
            for (const Ball& ball : m_balls)
            {
                const float reach = ball.radius + bone.radius;
                const vector3 away = next - ball.centre;
                const float distance = away.length();
                if (distance <= reach && distance > 1.0e-9f)
                {
                    next = onLength(ball.centre + away * (reach / distance));
                }
            }
            bone.previous = bone.tip;
            bone.tip = next;
        }

        vector3 aim = bone.previous + (bone.tip - bone.previous) * between - base;
        const float aimLength = aim.length();
        if (aimLength < 1.0e-9f)
        {
            continue;
        }
        aim = aim / aimLength;
        const quaternion animatedWorld = worldRotation(*bone.node);
        const quaternion swung = (turnFromTo(restDirection, aim) * animatedWorld).normalized();
        const quaternion world = blend(animatedWorld, swung, m_weight);
        const Node* parent = bone.node->parent();
        const quaternion local = parent ? (worldRotation(*parent).conjugated() * world).normalized() : world;
        bone.node->setRotation(local);
        // Read back: setRotation may store it another way than it was given.
        bone.written = bone.node->rotation();
        bone.hasWritten = true;
    }

    if (m_animator)
    {
        // The skin is posed from the clip, not from the nodes: the Animator is told.
        std::vector<BoneRotation> rotations;
        rotations.reserve(m_bones.size());
        for (const Bone& bone : m_bones)
        {
            rotations.push_back({bone.node->name(), bone.node->rotation()});
        }
        m_animator->setBoneRotations(rotations);
    }
}

} // namespace mh
