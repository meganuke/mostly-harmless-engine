#include "SwarmRagdoll.h"

#include "MostlyHarmless/Animator.h"
#include "MostlyHarmless/Mesh.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <initializer_list>

namespace mh
{

namespace
{

using Rig = SwarmRagdollRig;

// A turn: the upper 3x3 of a Matrix4, column-major.
struct Turn
{
    float m[9] = {1.f, 0.f, 0.f, 0.f, 1.f, 0.f, 0.f, 0.f, 1.f};
};

vector3 apply(const Turn& turn, const vector3& v)
{
    return {
        turn.m[0] * v.x + turn.m[3] * v.y + turn.m[6] * v.z,
        turn.m[1] * v.x + turn.m[4] * v.y + turn.m[7] * v.z,
        turn.m[2] * v.x + turn.m[5] * v.y + turn.m[8] * v.z};
}

Turn multiply(const Turn& a, const Turn& b)
{
    Turn out;
    for (int column = 0; column < 3; ++column)
    {
        const vector3 moved = apply(a, {b.m[column * 3], b.m[column * 3 + 1], b.m[column * 3 + 2]});
        out.m[column * 3] = moved.x;
        out.m[column * 3 + 1] = moved.y;
        out.m[column * 3 + 2] = moved.z;
    }
    return out;
}

Turn transposed(const Turn& turn)
{
    Turn out;
    for (int column = 0; column < 3; ++column)
    {
        for (int row = 0; row < 3; ++row)
        {
            out.m[column * 3 + row] = turn.m[row * 3 + column];
        }
    }
    return out;
}

vector3 unit(const vector3& v, const vector3& fallback)
{
    const float length = v.length();
    return length > 1.0e-6f ? v * (1.f / length) : fallback;
}

// A frame with Y along axis and X as near side as it can be.
Turn frame(const vector3& axis, const vector3& side)
{
    const vector3 y = unit(axis, {0.f, 1.f, 0.f});
    vector3 x = side - y * dot(side, y);
    if (x.length() < 1.0e-5f)
    {
        // side is along the axis: any direction across it.
        x = std::fabs(y.x) < 0.9f ? cross(y, vector3{1.f, 0.f, 0.f}) : cross(y, vector3{0.f, 0.f, 1.f});
    }
    x = unit(x, {1.f, 0.f, 0.f});
    const vector3 z = cross(x, y);
    Turn out;
    out.m[0] = x.x;
    out.m[1] = x.y;
    out.m[2] = x.z;
    out.m[3] = y.x;
    out.m[4] = y.y;
    out.m[5] = y.z;
    out.m[6] = z.x;
    out.m[7] = z.y;
    out.m[8] = z.z;
    return out;
}

// The shortest turn that takes the unit vector from to the unit vector to.
Turn arc(const vector3& from, const vector3& to)
{
    vector3 axis = cross(from, to);
    float w = 1.f + dot(from, to);
    if (w < 1.0e-5f)
    {
        // Opposite: half a turn about anything across.
        axis = std::fabs(from.x) < 0.9f ? cross(from, vector3{1.f, 0.f, 0.f}) : cross(from, vector3{0.f, 0.f, 1.f});
        w = 0.f;
    }
    const float length = std::sqrt(axis.x * axis.x + axis.y * axis.y + axis.z * axis.z + w * w);
    const float x = axis.x / length;
    const float y = axis.y / length;
    const float z = axis.z / length;
    w /= length;
    Turn out;
    out.m[0] = 1.f - 2.f * (y * y + z * z);
    out.m[1] = 2.f * (x * y + z * w);
    out.m[2] = 2.f * (x * z - y * w);
    out.m[3] = 2.f * (x * y - z * w);
    out.m[4] = 1.f - 2.f * (x * x + z * z);
    out.m[5] = 2.f * (y * z + x * w);
    out.m[6] = 2.f * (x * z + y * w);
    out.m[7] = 2.f * (y * z - x * w);
    out.m[8] = 1.f - 2.f * (x * x + y * y);
    return out;
}

// The turn about origin, as a matrix: what is at `rest` relative to the joint ends at
// `origin` plus the turn of it.
Matrix4 placed(const Turn& turn, const vector3& origin)
{
    Matrix4 out = Matrix4::identity();
    for (int column = 0; column < 3; ++column)
    {
        for (int row = 0; row < 3; ++row)
        {
            out.m[column * 4 + row] = turn.m[column * 3 + row];
        }
    }
    out.m[12] = origin.x;
    out.m[13] = origin.y;
    out.m[14] = origin.z;
    return out;
}

vector3 originOf(const Matrix4& matrix)
{
    return {matrix.m[12], matrix.m[13], matrix.m[14]};
}

// The last part of a node's path, lowered.
std::string nameOf(const SkinNode& node)
{
    const std::size_t slash = node.path.find_last_of('/');
    std::string name = slash == std::string::npos ? node.path : node.path.substr(slash + 1);
    for (char& c : name)
    {
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    }
    return name;
}

bool endsWith(const std::string& text, const std::string& tail)
{
    return text.size() >= tail.size() && text.compare(text.size() - tail.size(), tail.size(), tail) == 0;
}

bool isUnder(const MeshSkin& skin, int node, int ancestor)
{
    for (int at = skin.nodes[static_cast<std::size_t>(node)].parent; at >= 0;
         at = skin.nodes[static_cast<std::size_t>(at)].parent)
    {
        if (at == ancestor)
        {
            return true;
        }
    }
    return false;
}

// The first node under `under` (any node when it is -1) whose name ends with one of the
// tails, tails in order of preference: Ragdoll.cpp's findEnding, over a skin.
int findEnding(const MeshSkin& skin, int under, const std::vector<std::string>& names, std::initializer_list<std::string> tails)
{
    for (const std::string& tail : tails)
    {
        for (std::size_t i = 0; i < skin.nodes.size(); ++i)
        {
            if (endsWith(names[i], tail) && (under < 0 || isUnder(skin, static_cast<int>(i), under)))
            {
                return static_cast<int>(i);
            }
        }
    }
    return -1;
}

int firstChild(const MeshSkin& skin, int node)
{
    for (std::size_t i = 0; i < skin.nodes.size(); ++i)
    {
        if (skin.nodes[i].parent == node)
        {
            return static_cast<int>(i);
        }
    }
    return -1;
}

const SwarmRagdollSegment kSegments[Rig::kSegments] = {
    {Rig::Hips, Rig::Hips, Rig::Chest, -1},                              // Pelvis
    {Rig::Chest, Rig::Hips, Rig::Chest, -1},                             // Torso
    {Rig::Head, Rig::Chest, Rig::Head, Rig::Torso},                      // Skull
    {Rig::LeftShoulder, Rig::LeftShoulder, Rig::LeftElbow, Rig::Torso},  // LeftUpperArm
    {Rig::LeftElbow, Rig::LeftElbow, Rig::LeftHand, Rig::LeftUpperArm},  // LeftForeArm
    {Rig::RightShoulder, Rig::RightShoulder, Rig::RightElbow, Rig::Torso},
    {Rig::RightElbow, Rig::RightElbow, Rig::RightHand, Rig::RightUpperArm},
    {Rig::LeftHip, Rig::LeftHip, Rig::LeftKnee, Rig::Pelvis},            // LeftThigh
    {Rig::LeftKnee, Rig::LeftKnee, Rig::LeftFoot, Rig::LeftThigh},       // LeftShin
    {Rig::RightHip, Rig::RightHip, Rig::RightKnee, Rig::Pelvis},
    {Rig::RightKnee, Rig::RightKnee, Rig::RightFoot, Rig::RightThigh},
};

// How each segment is turned from the bind pose, with the points where they are. Parents
// are before their children in kSegments.
void segmentTurns(const Rig& rig, const vector3* particles, Turn turns[Rig::kSegments])
{
    const auto between = [](const vector3* points, int from, int to) { return points[to] - points[from]; };
    // The pelvis and the torso have three points each to tell their turn by: the spine and
    // the line across the hips, or across the shoulders.
    const auto framed = [&](int left, int right) {
        const Turn now = frame(between(particles, Rig::Hips, Rig::Chest), between(particles, left, right));
        const Turn bind = frame(between(rig.rest, Rig::Hips, Rig::Chest), between(rig.rest, left, right));
        return multiply(now, transposed(bind));
    };
    turns[Rig::Pelvis] = framed(Rig::LeftHip, Rig::RightHip);
    turns[Rig::Torso] = framed(Rig::LeftShoulder, Rig::RightShoulder);
    // A limb has only its direction: it turns with what carries it, and then the least that
    // points it where its two points say, so it never spins about itself on its own.
    for (int segment = Rig::Skull; segment < Rig::kSegments; ++segment)
    {
        const SwarmRagdollSegment& part = kSegments[segment];
        const Turn& carried = turns[part.parent];
        const vector3 was = unit(apply(carried, between(rig.rest, part.from, part.to)), {0.f, 1.f, 0.f});
        const vector3 is = unit(between(particles, part.from, part.to), was);
        turns[segment] = multiply(arc(was, is), carried);
    }
}

} // namespace

const SwarmRagdollSegment& swarmRagdollSegment(int segment)
{
    return kSegments[std::clamp(segment, 0, static_cast<int>(Rig::kSegments) - 1)];
}

bool buildSwarmRagdollRig(const Mesh& mesh, SwarmRagdollRig& rig, std::string* why)
{
    const auto fail = [&](const char* reason) {
        if (why)
        {
            *why = reason;
        }
        return false;
    };
    const MeshSkin* skin = mesh.skin();
    if (!skin || skin->bindings.empty() || skin->nodes.empty())
    {
        return fail("the mesh has no skin");
    }
    std::vector<std::string> names;
    names.reserve(skin->nodes.size());
    for (const SkinNode& node : skin->nodes)
    {
        names.push_back(nameOf(node));
    }
    rig = SwarmRagdollRig{};
    std::fill(std::begin(rig.node), std::end(rig.node), -1);
    const int hips = findEnding(*skin, -1, names, {"hips", "pelvis"});
    if (hips < 0)
    {
        return fail("no hips or pelvis bone");
    }
    rig.node[Rig::Hips] = hips;
    rig.node[Rig::Head] = findEnding(*skin, hips, names, {"head"});
    // What owns a segment: the bone itself. What hangs from it and owns none goes with it.
    std::vector<int> segmentOfNode(skin->nodes.size(), -1);
    const auto own = [&](int node, int segment) {
        if (node >= 0)
        {
            segmentOfNode[static_cast<std::size_t>(node)] = segment;
        }
    };
    struct Side
    {
        const char* name;
        int shoulder;
        int elbow;
        int hand;
        int hip;
        int knee;
        int foot;
        int upperArm;
        int foreArm;
        int thigh;
        int shin;
    };
    const Side sides[2] = {
        {"left", Rig::LeftShoulder, Rig::LeftElbow, Rig::LeftHand, Rig::LeftHip, Rig::LeftKnee, Rig::LeftFoot,
         Rig::LeftUpperArm, Rig::LeftForeArm, Rig::LeftThigh, Rig::LeftShin},
        {"right", Rig::RightShoulder, Rig::RightElbow, Rig::RightHand, Rig::RightHip, Rig::RightKnee, Rig::RightFoot,
         Rig::RightUpperArm, Rig::RightForeArm, Rig::RightThigh, Rig::RightShin},
    };
    for (const Side& side : sides)
    {
        const std::string s(side.name);
        // The side first ("LeftArm", as many humanoid rigs name them), or last ("UpperArm_L",
        // "upper_arm.L"). Parents are before their children, so of "arm_l" the upper arm is
        // found before the forearm; a "Shoulder_L" is the upper arm only where no bone is
        // named an arm (a rig of Clavicle_L, Shoulder_L, Elbow_L, Hand_L).
        const auto find = [&](int under, std::initializer_list<const char*> before, std::initializer_list<const char*> after) {
            for (const char* name : before)
            {
                const int found = findEnding(*skin, under, names, {s + name});
                if (found >= 0)
                {
                    return found;
                }
            }
            for (const char* name : after)
            {
                for (const char* joiner : {"_", ".", ""})
                {
                    const int found = findEnding(*skin, under, names, {std::string(name) + joiner + side.name[0]});
                    if (found >= 0)
                    {
                        return found;
                    }
                }
            }
            return -1;
        };
        const int upperArm = find(hips, {"arm", "upperarm"}, {"upperarm", "upper_arm", "arm", "shoulder"});
        const int foreArm = upperArm < 0 ? -1 : find(upperArm, {"forearm", "lowerarm"}, {"forearm", "lowerarm", "lower_arm", "elbow"});
        const int thigh = find(hips, {"upleg", "upperleg", "thigh"}, {"upleg", "upperleg", "upper_leg", "thigh"});
        const int shin = thigh < 0 ? -1 : find(thigh, {"leg", "lowerleg", "calf"}, {"lowerleg", "lower_leg", "calf", "shin", "knee", "leg"});
        if (upperArm < 0 || foreArm < 0 || thigh < 0 || shin < 0)
        {
            return fail("an arm or a leg has not the bones a humanoid is named with");
        }
        // The end of a limb: the hand or the foot, or whatever the forearm or the shin carries.
        int hand = find(foreArm, {"hand"}, {"hand", "wrist"});
        int foot = find(shin, {"foot"}, {"foot", "ankle"});
        hand = hand >= 0 ? hand : findEnding(*skin, foreArm, names, {"hand"});
        foot = foot >= 0 ? foot : findEnding(*skin, shin, names, {"foot"});
        hand = hand >= 0 ? hand : firstChild(*skin, foreArm);
        foot = foot >= 0 ? foot : firstChild(*skin, shin);
        if (hand < 0 || foot < 0)
        {
            return fail("a forearm or a shin has nothing at its end");
        }
        rig.node[side.shoulder] = upperArm;
        rig.node[side.elbow] = foreArm;
        rig.node[side.hand] = hand;
        rig.node[side.hip] = thigh;
        rig.node[side.knee] = shin;
        rig.node[side.foot] = foot;
        own(upperArm, side.upperArm);
        own(foreArm, side.foreArm);
        own(thigh, side.thigh);
        own(shin, side.shin);
    }
    const int head = rig.node[Rig::Head];
    if (head < 0)
    {
        return fail("no head bone");
    }
    // The chest: the last bone that carries both the head and an arm.
    int chest = rig.node[Rig::LeftShoulder];
    while (chest >= 0 && !isUnder(*skin, head, chest))
    {
        chest = skin->nodes[static_cast<std::size_t>(chest)].parent;
    }
    if (chest < 0 || chest == hips)
    {
        chest = skin->nodes[static_cast<std::size_t>(head)].parent;
    }
    if (chest < 0 || chest == hips || !isUnder(*skin, chest, hips))
    {
        return fail("nothing between the hips and the head");
    }
    rig.node[Rig::Chest] = chest;
    own(hips, Rig::Pelvis);
    own(head, Rig::Skull);
    // The spine, from the first bone above the hips to the chest.
    for (int at = chest; at >= 0 && at != hips; at = skin->nodes[static_cast<std::size_t>(at)].parent)
    {
        own(at, Rig::Torso);
    }
    for (std::size_t i = 0; i < skin->nodes.size(); ++i)
    {
        if (segmentOfNode[i] >= 0)
        {
            continue;
        }
        const int parent = skin->nodes[i].parent;
        segmentOfNode[i] = parent >= 0 && static_cast<std::size_t>(parent) < i
                               ? segmentOfNode[static_cast<std::size_t>(parent)]
                               : static_cast<int>(Rig::Pelvis);
    }

    std::vector<Matrix4> palette;
    std::vector<Matrix4> nodes;
    if (!poseSkinNodes(mesh, nullptr, 0.f, palette, nodes))
    {
        return fail("the skin has no bind pose");
    }
    for (int i = 0; i < Rig::kParticles; ++i)
    {
        rig.rest[i] = originOf(nodes[static_cast<std::size_t>(rig.node[i])]);
    }
    const auto distance = [&](int a, int b) { return (rig.rest[a] - rig.rest[b]).length(); };
    const float spine = distance(Rig::Hips, Rig::Head);
    if (spine < 1.0e-4f)
    {
        return fail("the head is where the hips are");
    }
    // An adult is about 0.6 m from hips to head.
    rig.radius = 0.07f * spine / 0.6f;
    const auto stick = [&](int a, int b) { rig.sticks.push_back({a, b, distance(a, b)}); };
    // The trunk is one piece: every pair of its six points.
    const int trunk[6] = {Rig::Hips, Rig::Chest, Rig::LeftShoulder, Rig::RightShoulder, Rig::LeftHip, Rig::RightHip};
    for (int i = 0; i < 6; ++i)
    {
        for (int j = i + 1; j < 6; ++j)
        {
            stick(trunk[i], trunk[j]);
        }
    }
    stick(Rig::Chest, Rig::Head);
    stick(Rig::Head, Rig::LeftShoulder);
    stick(Rig::Head, Rig::RightShoulder);
    for (const Side& side : sides)
    {
        stick(side.shoulder, side.elbow);
        stick(side.elbow, side.hand);
        stick(side.hip, side.knee);
        stick(side.knee, side.foot);
        // A limb does not fold flat on itself, nor into the trunk.
        const float arm = distance(side.shoulder, side.elbow) + distance(side.elbow, side.hand);
        const float leg = distance(side.hip, side.knee) + distance(side.knee, side.foot);
        rig.spacers.push_back({side.shoulder, side.hand, 0.35f * arm});
        rig.spacers.push_back({side.hip, side.foot, 0.35f * leg});
        rig.spacers.push_back({Rig::Hips, side.elbow, 0.5f * distance(Rig::Hips, Rig::Chest)});
        rig.spacers.push_back({Rig::Chest, side.knee, 0.6f * distance(Rig::Hips, Rig::Chest)});
    }
    rig.spacers.push_back({Rig::LeftKnee, Rig::RightKnee, 0.6f * distance(Rig::LeftHip, Rig::RightHip)});
    rig.spacers.push_back({Rig::LeftFoot, Rig::RightFoot, 0.6f * distance(Rig::LeftHip, Rig::RightHip)});

    rig.segmentOfBinding.resize(skin->bindings.size());
    rig.restOfBinding.resize(skin->bindings.size());
    for (std::size_t i = 0; i < skin->bindings.size(); ++i)
    {
        const int node = skin->bindings[i].node;
        const int segment = node >= 0 && static_cast<std::size_t>(node) < segmentOfNode.size()
                                ? segmentOfNode[static_cast<std::size_t>(node)]
                                : static_cast<int>(Rig::Pelvis);
        rig.segmentOfBinding[i] = segment;
        const vector3 joint = rig.rest[kSegments[segment].origin];
        rig.restOfBinding[i] = Matrix4::translation(joint * -1.f) * palette[i];
    }
    return true;
}

bool swarmRagdollPose(
    const Mesh& mesh,
    const SwarmRagdollRig& rig,
    const AnimationClip* clip,
    float time,
    vector3* particles)
{
    std::vector<Matrix4> palette;
    std::vector<Matrix4> nodes;
    if (!particles || !poseSkinNodes(mesh, clip, time, palette, nodes))
    {
        return false;
    }
    for (int i = 0; i < Rig::kParticles; ++i)
    {
        const int node = rig.node[i];
        if (node < 0 || static_cast<std::size_t>(node) >= nodes.size())
        {
            return false;
        }
        particles[i] = originOf(nodes[static_cast<std::size_t>(node)]);
    }
    return true;
}

void swarmRagdollPalette(const SwarmRagdollRig& rig, const vector3* particles, std::vector<Matrix4>& palette)
{
    Turn turns[Rig::kSegments];
    segmentTurns(rig, particles, turns);
    Matrix4 segments[Rig::kSegments];
    for (int segment = 0; segment < Rig::kSegments; ++segment)
    {
        segments[segment] = placed(turns[segment], particles[kSegments[segment].origin]);
    }
    palette.resize(rig.restOfBinding.size());
    for (std::size_t i = 0; i < palette.size(); ++i)
    {
        palette[i] = segments[rig.segmentOfBinding[i]] * rig.restOfBinding[i];
    }
}

void swarmRagdollSegments(const SwarmRagdollRig& rig, const vector3* particles, float size, Matrix4* segments)
{
    Turn turns[Rig::kSegments];
    segmentTurns(rig, particles, turns);
    for (int segment = 0; segment < Rig::kSegments; ++segment)
    {
        const int origin = kSegments[segment].origin;
        segments[segment] = placed(turns[segment], particles[origin]) * Matrix4::scale({size, size, size}) *
                            Matrix4::translation(rig.rest[origin] * -1.f);
    }
}

void swarmRagdollBindFrames(const SwarmRagdollRig& rig, float* frames)
{
    const vector3 spine = rig.rest[Rig::Chest] - rig.rest[Rig::Hips];
    const Turn pelvis = transposed(frame(spine, rig.rest[Rig::RightHip] - rig.rest[Rig::LeftHip]));
    const Turn torso = transposed(frame(spine, rig.rest[Rig::RightShoulder] - rig.rest[Rig::LeftShoulder]));
    std::copy(std::begin(pelvis.m), std::end(pelvis.m), frames);
    std::copy(std::begin(torso.m), std::end(torso.m), frames + 9);
}

bool buildSwarmRagdollMesh(const Mesh& mesh, const SwarmRagdollRig& rig, Mesh& out, SwarmRagdollCut& cut)
{
    cut = SwarmRagdollCut{};
    const MeshSkin* skin = mesh.skin();
    const std::uint32_t vertexCount = mesh.vertexCount();
    const std::uint32_t indexCount = mesh.indexCount() - mesh.indexCount() % 3u;
    if (!skin || vertexCount == 0 || indexCount == 0 || skin->joints.size() != static_cast<std::size_t>(vertexCount) * 4 ||
        skin->weights.size() != skin->joints.size() || rig.segmentOfBinding.size() != skin->bindings.size())
    {
        return false;
    }
    std::vector<Matrix4> palette;
    std::vector<Matrix4> nodes;
    if (!poseSkinNodes(mesh, nullptr, 0.f, palette, nodes))
    {
        return false;
    }
    std::vector<Vertex> vertices;
    deformSkinnedMesh(mesh, palette, vertices);
    // The segment most of a vertex's weight is on.
    std::vector<std::uint8_t> segmentOf(vertexCount, static_cast<std::uint8_t>(Rig::Pelvis));
    for (std::uint32_t v = 0; v < vertexCount; ++v)
    {
        float weightOn[Rig::kSegments] = {};
        for (std::size_t i = static_cast<std::size_t>(v) * 4; i < static_cast<std::size_t>(v) * 4 + 4; ++i)
        {
            const std::uint16_t joint = skin->joints[i];
            if (joint != 0xFFFFu && joint < rig.segmentOfBinding.size() && skin->weights[i] > 0.f)
            {
                weightOn[rig.segmentOfBinding[joint]] += skin->weights[i];
            }
        }
        int most = Rig::Pelvis;
        for (int segment = 0; segment < Rig::kSegments; ++segment)
        {
            most = weightOn[segment] > weightOn[most] ? segment : most;
        }
        segmentOf[v] = static_cast<std::uint8_t>(most);
    }
    std::vector<std::uint32_t> pieces[Rig::kSegments];
    const std::uint32_t* indices = mesh.indices();
    for (std::uint32_t i = 0; i < indexCount; i += 3)
    {
        const std::uint32_t corner[3] = {indices[i], indices[i + 1], indices[i + 2]};
        if (corner[0] >= vertexCount || corner[1] >= vertexCount || corner[2] >= vertexCount)
        {
            continue;
        }
        const int with[3] = {segmentOf[corner[0]], segmentOf[corner[1]], segmentOf[corner[2]]};
        for (int c = 0; c < 3; ++c)
        {
            // Once for each segment its corners are on.
            if ((c > 0 && with[c] == with[0]) || (c > 1 && with[c] == with[1]))
            {
                continue;
            }
            pieces[with[c]].insert(pieces[with[c]].end(), {corner[0], corner[1], corner[2]});
        }
    }
    std::vector<std::uint32_t> sorted;
    for (int segment = 0; segment < Rig::kSegments; ++segment)
    {
        cut.offset[segment] = static_cast<std::uint32_t>(sorted.size());
        cut.count[segment] = static_cast<std::uint32_t>(pieces[segment].size());
        sorted.insert(sorted.end(), pieces[segment].begin(), pieces[segment].end());
    }
    if (sorted.empty())
    {
        return false;
    }
    out.clear();
    out.setVertices(std::move(vertices));
    out.setIndices(std::move(sorted));
    for (int segment = 0; segment < Rig::kSegments; ++segment)
    {
        if (cut.count[segment] > 0)
        {
            out.addSubMesh({"", cut.offset[segment], cut.count[segment]});
        }
    }
    return true;
}

} // namespace mh
