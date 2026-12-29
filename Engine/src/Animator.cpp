#include "MostlyHarmless/Animator.h"

#include "MostlyHarmless/ExpressionRig.h"
#include "MostlyHarmless/Log.h"
#include "MostlyHarmless/Mesh.h"
#include "MostlyHarmless/Node.h"
#include "MostlyHarmless/Paths.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <filesystem>
#include <memory>
#include <mutex>
#include <unordered_map>
#include <unordered_set>

namespace mh
{
namespace
{

constexpr int kMaxLoopsPerUpdate = 32;

vector3 lerpVec(const vector3& a, const vector3& b, float u)
{
    return a * (1.f - u) + b * u;
}

float quatDot(const quaternion& a, const quaternion& b)
{
    return a.x * b.x + a.y * b.y + a.z * b.z + a.w * b.w;
}

quaternion slerpQuat(quaternion a, quaternion b, float u)
{
    a = a.normalized();
    b = b.normalized();
    float dot = quatDot(a, b);
    if (dot < 0.f)
    {
        b = {-b.x, -b.y, -b.z, -b.w};
        dot = -dot;
    }
    if (dot > 0.9995f)
    {
        quaternion mixed{
            a.x * (1.f - u) + b.x * u,
            a.y * (1.f - u) + b.y * u,
            a.z * (1.f - u) + b.z * u,
            a.w * (1.f - u) + b.w * u};
        return mixed.normalized();
    }
    dot = std::min(1.f, std::max(-1.f, dot));
    const float theta = std::acos(dot);
    const float sine = std::sin(theta);
    if (std::fabs(sine) <= 1.0e-6f)
    {
        return a;
    }
    const float w0 = std::sin((1.f - u) * theta) / sine;
    const float w1 = std::sin(u * theta) / sine;
    quaternion mixed{a.x * w0 + b.x * w1, a.y * w0 + b.y * w1, a.z * w0 + b.z * w1, a.w * w0 + b.w * w1};
    return mixed.normalized();
}

template <typename Key, typename Sample>
bool sampleKeys(const std::vector<Key>& keys, float time, Sample sample)
{
    if (keys.empty())
    {
        return false;
    }
    if (keys.size() == 1 || time <= keys.front().time)
    {
        sample(keys.front(), keys.front(), 0.f);
        return true;
    }
    if (time >= keys.back().time)
    {
        sample(keys.back(), keys.back(), 0.f);
        return true;
    }
    // Keys are stored in time order. A linear walk from 0 gets expensive once
    // several characters sample a dense clip on the same tick.
    std::size_t lo = 0;
    std::size_t hi = keys.size() - 1;
    while (hi > lo + 1)
    {
        const std::size_t mid = lo + (hi - lo) / 2;
        if (keys[mid].time <= time)
        {
            lo = mid;
        }
        else
        {
            hi = mid;
        }
    }
    const float t0 = keys[lo].time;
    const float t1 = keys[hi].time;
    const float u = (t1 > t0) ? ((time - t0) / (t1 - t0)) : 0.f;
    sample(keys[lo], keys[hi], u);
    return true;
}

Node* findDirectChild(Node& node, const std::string& name)
{
    for (const auto& child : node.children())
    {
        if (child && child->name() == name)
        {
            return child.get();
        }
    }
    return nullptr;
}

// Create > Animator adds a child of the selected node. On a skinned character
// that child sits beside the bones, so "Root/..." is not under the Animator.
// Keep the rig root when this node already owns the first segment.
Node* poseRootForClip(Node& animatorNode, const AnimationClip& clip)
{
    Node* parent = animatorNode.parent();
    if (!parent)
    {
        return &animatorNode;
    }
    for (const AnimTrack& track : clip.tracks)
    {
        std::string segment;
        for (char c : track.path)
        {
            if (c == '/' || c == '\\')
            {
                break;
            }
            segment.push_back(c);
        }
        if (segment.empty() || segment == ".")
        {
            continue;
        }
        if (findDirectChild(animatorNode, segment))
        {
            return &animatorNode;
        }
        if (findDirectChild(*parent, segment))
        {
            return parent;
        }
    }
    return &animatorNode;
}

Node* resolveTrackPath(Node& root, const std::string& path)
{
    if (path.empty())
    {
        return &root;
    }
    Node* current = &root;
    std::string segment;
    for (std::size_t i = 0; i <= path.size(); ++i)
    {
        const bool end = i == path.size();
        const char c = end ? '/' : path[i];
        if (c == '/' || c == '\\')
        {
            if (!segment.empty() && segment != ".")
            {
                current = findDirectChild(*current, segment);
                if (!current)
                {
                    return nullptr;
                }
            }
            segment.clear();
            continue;
        }
        segment.push_back(c);
    }
    return current;
}

bool eventInRange(float time, float from, float to, bool includeFrom)
{
    if (time > from && time <= to)
    {
        return true;
    }
    return includeFrom && std::fabs(time - from) <= 1.0e-5f && time <= to + 1.0e-5f;
}

struct SampledChannel
{
    bool position = false;
    bool rotation = false;
    bool scale = false;
    vector3 positionValue{};
    quaternion rotationValue{};
    vector3 scaleValue{1.f, 1.f, 1.f};
};

SampledChannel sampleTrack(const AnimTrack& track, float time)
{
    SampledChannel sampled;
    sampled.position = sampleKeys(track.positions, time, [&](const AnimVecKey& a, const AnimVecKey& b, float u) {
        sampled.positionValue = lerpVec(a.value, b.value, u);
    });
    sampled.rotation = sampleKeys(track.rotations, time, [&](const AnimQuatKey& a, const AnimQuatKey& b, float u) {
        sampled.rotationValue = slerpQuat(a.value, b.value, u);
    });
    sampled.scale = sampleKeys(track.scales, time, [&](const AnimVecKey& a, const AnimVecKey& b, float u) {
        sampled.scaleValue = lerpVec(a.value, b.value, u);
    });
    return sampled;
}

void writeSample(Node& target, const SampledChannel& from, const SampledChannel& to, float u)
{
    if (from.position && to.position)
    {
        target.setPosition(lerpVec(from.positionValue, to.positionValue, u));
    }
    else if (to.position && !(u < 1.f && from.position))
    {
        target.setPosition(to.positionValue);
    }
    else if (from.position)
    {
        target.setPosition(from.positionValue);
    }

    if (from.rotation && to.rotation)
    {
        target.setRotation(slerpQuat(from.rotationValue, to.rotationValue, u));
    }
    else if (to.rotation && !(u < 1.f && from.rotation))
    {
        target.setRotation(to.rotationValue);
    }
    else if (from.rotation)
    {
        target.setRotation(from.rotationValue);
    }

    if (from.scale && to.scale)
    {
        target.setScale(lerpVec(from.scaleValue, to.scaleValue, u));
    }
    else if (to.scale && !(u < 1.f && from.scale))
    {
        target.setScale(to.scaleValue);
    }
    else if (from.scale)
    {
        target.setScale(from.scaleValue);
    }
}

// First path wins. A later track with the same path stays unused, matching emplace.
void bindTracks(const AnimationClip* clip, const MeshSkin& skin, std::vector<int>& trackOfNode)
{
    trackOfNode.assign(skin.nodes.size(), -1);
    if (!clip)
    {
        return;
    }
    std::unordered_map<std::string, int> byPath;
    byPath.reserve(clip->tracks.size());
    for (int i = 0; i < static_cast<int>(clip->tracks.size()); ++i)
    {
        byPath.emplace(clip->tracks[static_cast<std::size_t>(i)].path, i);
    }
    for (std::size_t node = 0; node < skin.nodes.size(); ++node)
    {
        const auto found = byPath.find(skin.nodes[node].path);
        if (found != byPath.end())
        {
            trackOfNode[node] = found->second;
        }
    }
}

void bindSceneTracks(Node& animatorNode, const AnimationClip& clip, std::vector<Node*>& targets, int& hits)
{
    targets.assign(clip.tracks.size(), nullptr);
    hits = 0;
    Node* root = poseRootForClip(animatorNode, clip);
    for (std::size_t i = 0; i < clip.tracks.size(); ++i)
    {
        Node* target = resolveTrackPath(*root, clip.tracks[i].path);
        targets[i] = target;
        if (target)
        {
            ++hits;
        }
    }
}

void writeBoundClip(const std::vector<Node*>& targets, const AnimationClip& clip, float time)
{
    const std::size_t count = std::min(targets.size(), clip.tracks.size());
    for (std::size_t i = 0; i < count; ++i)
    {
        Node* target = targets[i];
        if (!target)
        {
            continue;
        }
        const SampledChannel sampled = sampleTrack(clip.tracks[i], time);
        writeSample(*target, sampled, SampledChannel{}, 0.f);
    }
}

struct JointLocal
{
    vector3 position{};
    quaternion rotation{};
    vector3 scale{1.f, 1.f, 1.f};
};

JointLocal jointLocal(const SkinNode& joint, const AnimTrack* track, float time)
{
    JointLocal local{joint.position, joint.rotation, joint.scale};
    if (!track)
    {
        return local;
    }
    const SampledChannel sampled = sampleTrack(*track, time);
    if (sampled.position)
    {
        local.position = sampled.positionValue;
    }
    if (sampled.rotation)
    {
        local.rotation = sampled.rotationValue;
    }
    if (sampled.scale)
    {
        local.scale = sampled.scaleValue;
    }
    return local;
}

JointLocal blendJoint(const JointLocal& from, const JointLocal& to, float u)
{
    return JointLocal{
        lerpVec(from.position, to.position, u),
        slerpQuat(from.rotation, to.rotation, u),
        lerpVec(from.scale, to.scale, u)};
}

const AnimTrack* trackAt(const AnimationClip* clip, int index)
{
    if (!clip || index < 0)
    {
        return nullptr;
    }
    const std::size_t slot = static_cast<std::size_t>(index);
    if (slot >= clip->tracks.size())
    {
        return nullptr;
    }
    return &clip->tracks[slot];
}

// blendU below 0 samples clip alone. The track tables come from bindTracks.
bool poseFromBinds(
    const MeshSkin& skin,
    const AnimationClip* clip,
    const std::vector<int>& trackOfNode,
    float time,
    const AnimationClip* fromClip,
    const std::vector<int>* fromTrackOfNode,
    float fromTime,
    float blendU,
    std::vector<Matrix4>& palette,
    const std::vector<int>* overrideOfNode = nullptr,
    const std::vector<BonePose>* overrides = nullptr,
    std::vector<Matrix4>* nodesOut = nullptr)
{
    const bool blend = blendU >= 0.f && fromTrackOfNode != nullptr;
    std::vector<Matrix4> global(skin.nodes.size(), Matrix4::identity());
    for (std::size_t i = 0; i < skin.nodes.size(); ++i)
    {
        const SkinNode& joint = skin.nodes[i];
        const int track = i < trackOfNode.size() ? trackOfNode[i] : -1;
        const int fromTrack = (blend && i < fromTrackOfNode->size()) ? (*fromTrackOfNode)[i] : -1;
        const JointLocal local = blend
                                     ? blendJoint(
                                           jointLocal(joint, trackAt(fromClip, fromTrack), fromTime),
                                           jointLocal(joint, trackAt(clip, track), time),
                                           blendU)
                                     : jointLocal(joint, trackAt(clip, track), time);
        JointLocal placed = local;
        if (overrideOfNode && i < overrideOfNode->size() && (*overrideOfNode)[i] >= 0)
        {
            const BonePose& pose = (*overrides)[static_cast<std::size_t>((*overrideOfNode)[i])];
            placed.rotation = pose.rotation;
            if (pose.hasPosition)
            {
                placed.position = pose.position;
            }
        }
        const Matrix4 jointMatrix =
            Matrix4::translation(placed.position) * Matrix4::rotation(placed.rotation) * Matrix4::scale(placed.scale);
        if (joint.parent >= 0 && static_cast<std::size_t>(joint.parent) < i)
        {
            global[i] = global[static_cast<std::size_t>(joint.parent)] * jointMatrix;
        }
        else
        {
            global[i] = jointMatrix;
        }
    }

    palette.resize(skin.bindings.size());
    for (std::size_t i = 0; i < skin.bindings.size(); ++i)
    {
        const SkinBinding& binding = skin.bindings[i];
        if (binding.node >= 0 && static_cast<std::size_t>(binding.node) < global.size())
        {
            palette[i] = global[static_cast<std::size_t>(binding.node)] * binding.offset;
        }
        else
        {
            palette[i] = binding.offset;
        }
    }
    if (nodesOut)
    {
        *nodesOut = std::move(global);
    }
    return true;
}

// One parsed clip per resolved path for this process. Later Animators share it.
// The file time is not checked again. invalidateAnimationClip drops an entry after a reimport.
std::mutex& clipCacheMutex()
{
    static std::mutex mutex;
    return mutex;
}

std::unordered_map<std::string, std::shared_ptr<const AnimationClip>>& clipCache()
{
    static std::unordered_map<std::string, std::shared_ptr<const AnimationClip>> cache;
    return cache;
}

const AnimationClip& clipOrEmpty(const std::shared_ptr<const AnimationClip>& clip)
{
    static const AnimationClip kEmpty;
    return clip ? *clip : kEmpty;
}

std::shared_ptr<const AnimationClip> cachedAnimationClip(
    const std::filesystem::path& resolved,
    std::string* error)
{
    const std::string key = resolved.generic_string();
    {
        std::lock_guard<std::mutex> lock(clipCacheMutex());
        const auto found = clipCache().find(key);
        if (found != clipCache().end() && found->second)
        {
            return found->second;
        }
    }

    AnimationClip loaded;
    if (!loadAnimationClip(resolved, loaded, error))
    {
        return nullptr;
    }
    auto held = std::make_shared<const AnimationClip>(std::move(loaded));
    std::lock_guard<std::mutex> lock(clipCacheMutex());
    std::shared_ptr<const AnimationClip>& slot = clipCache()[key];
    if (slot)
    {
        return slot;
    }
    slot = held;
    return held;
}

} // namespace

void invalidateAnimationClip(const std::filesystem::path& path)
{
    const std::filesystem::path resolved = resolveResourcePath(path);
    std::lock_guard<std::mutex> lock(clipCacheMutex());
    clipCache().erase(resolved.generic_string());
    clipCache().erase(path.generic_string());
}

Animator::Animator()
    : NodeObject(NodeObjectKind::Animator)
{
}

void Animator::setClip(std::string clip)
{
    if (m_clip == clip)
    {
        return;
    }
    m_clip = std::move(clip);
    m_loaded = false;
    m_loadFailed = false;
    m_clipData.reset();
    invalidateBinds();
}

void Animator::setSpeed(float speed)
{
    if (!(speed > 0.f))
    {
        m_speed = 0.f;
        return;
    }
    m_speed = speed;
}

void Animator::setPlaying(bool playing)
{
    m_playing = playing;
    if (!playing)
    {
        m_fireAtCursor = false;
        return;
    }
    if (m_time <= 1.0e-5f)
    {
        m_fireAtCursor = true;
    }
}

void Animator::setTime(float time)
{
    m_time = time > 0.f ? time : 0.f;
    m_fireAtCursor = false;
    if (m_loaded && m_clipData && m_clipData->duration > 0.f && m_time > m_clipData->duration)
    {
        m_time = m_clipData->duration;
    }
    if (node())
    {
        ensureLoaded();
        applyPose(m_time);
    }
}

void Animator::play()
{
    m_time = 0.f;
    m_playing = true;
    m_fireAtCursor = true;
    if (node())
    {
        ensureLoaded();
        applyPose(0.f);
    }
}

void Animator::stop()
{
    m_playing = false;
    m_fireAtCursor = false;
}

Node* Animator::poseRoot()
{
    Node* owner = node();
    if (!owner || !ensureLoaded() || !m_clipData)
    {
        return owner;
    }
    return poseRootForClip(*owner, *m_clipData);
}

bool Animator::ensureLoaded()
{
    if (m_loaded)
    {
        return true;
    }
    if (m_clip.empty() || m_loadFailed)
    {
        return false;
    }
    const std::filesystem::path resolved = resolveResourcePath(m_clip);
    std::string error;
    std::shared_ptr<const AnimationClip> loaded = cachedAnimationClip(resolved, &error);
    if (!loaded)
    {
        m_loadFailed = true;
        logError(
            "Animator: could not load clip '%s' (%s)",
            m_clip.c_str(),
            error.empty() ? "unreadable" : error.c_str());
        return false;
    }
    m_clipData = std::move(loaded);
    m_loaded = true;
    if (m_clipData->duration > 0.f && m_time > m_clipData->duration)
    {
        m_time = m_clipData->duration;
    }
    return true;
}

void Animator::clearBlend()
{
    m_blendActive = false;
    m_blendDuration = 0.f;
    m_blendElapsed = 0.f;
    m_blendFromTime = 0.f;
    m_blendFrom.reset();
}

void Animator::enterState(float blendSeconds)
{
    const auto found = m_graphStates.find(m_graph.state());
    if (found == m_graphStates.end())
    {
        clearBlend();
        return;
    }
    m_loop = found->second.loop;
    const std::string& clip = found->second.clip;
    const bool canBlend = blendSeconds > 0.f && m_loaded && m_clipData && !clip.empty() && clip != m_clip;
    if (canBlend)
    {
        m_blendFrom = m_clipData;
        m_blendFromTime = m_time;
        m_blendDuration = blendSeconds;
        m_blendElapsed = 0.f;
        m_blendActive = true;
    }
    else
    {
        clearBlend();
    }
    setClip(clip);
    play();
}

void Animator::addState(const std::string& state, const std::string& clip, bool loop)
{
    if (state.empty() || clip.empty())
    {
        return;
    }
    m_graphStates[state] = GraphState{clip, loop};
}

void Animator::addTransition(
    const std::string& from,
    const std::string& event,
    const std::string& to,
    float blendSeconds)
{
    m_graph.setRelation(from, event, to, blendSeconds);
}

void Animator::addAnyTransition(const std::string& event, const std::string& to, float blendSeconds)
{
    m_graph.setAnyRelation(event, to, blendSeconds);
}

void Animator::setState(const std::string& state)
{
    if (state.empty())
    {
        return;
    }
    m_graph.setState(state);
    enterState(0.f);
}

bool Animator::onEvent(const std::string& event)
{
    if (!m_graph.onEvent(event))
    {
        return false;
    }
    enterState(m_graph.edgeValue());
    return true;
}

void Animator::invalidateBinds()
{
    m_sceneReady = false;
    m_sceneHits = 0;
    m_blendHits = 0;
    m_sceneTargets.clear();
    m_blendSlots.clear();
    m_skinBinds.clear();
    m_paletteReady = false;
}

bool Animator::sceneHierarchySame() const
{
    if (!m_sceneReady)
    {
        return false;
    }
    const Node* animatorNode = node();
    if (!animatorNode)
    {
        return false;
    }
    const std::size_t parentChildren = animatorNode->parent() ? animatorNode->parent()->children().size() : 0;
    return animatorNode->children().size() == m_poseNodeChildren && parentChildren == m_poseParentChildren;
}

void Animator::rebuildSceneBind()
{
    m_sceneTargets.clear();
    m_blendSlots.clear();
    m_sceneHits = 0;
    m_blendHits = 0;
    m_sceneReady = true;
    Node* animatorNode = node();
    if (!animatorNode || !m_loaded)
    {
        return;
    }
    const AnimationClip& toClip = clipOrEmpty(m_clipData);
    bindSceneTracks(*animatorNode, toClip, m_sceneTargets, m_sceneHits);
    if (m_blendActive && m_blendDuration > 0.f)
    {
        const AnimationClip& fromClip = clipOrEmpty(m_blendFrom);
        std::unordered_map<std::string, int> fromTracks;
        std::unordered_map<std::string, int> toTracks;
        fromTracks.reserve(fromClip.tracks.size());
        toTracks.reserve(toClip.tracks.size());
        std::vector<std::string> paths;
        for (int i = 0; i < static_cast<int>(fromClip.tracks.size()); ++i)
        {
            const std::string& path = fromClip.tracks[static_cast<std::size_t>(i)].path;
            if (fromTracks.emplace(path, i).second)
            {
                paths.push_back(path);
            }
        }
        for (int i = 0; i < static_cast<int>(toClip.tracks.size()); ++i)
        {
            const std::string& path = toClip.tracks[static_cast<std::size_t>(i)].path;
            if (toTracks.emplace(path, i).second && fromTracks.find(path) == fromTracks.end())
            {
                paths.push_back(path);
            }
        }
        Node* fromRoot = poseRootForClip(*animatorNode, fromClip);
        Node* toRoot = poseRootForClip(*animatorNode, toClip);
        m_blendSlots.reserve(paths.size());
        for (const std::string& path : paths)
        {
            Node* target = resolveTrackPath(*toRoot, path);
            if (!target)
            {
                target = resolveTrackPath(*fromRoot, path);
            }
            PoseSlot slot;
            slot.node = target;
            const auto fromTrack = fromTracks.find(path);
            const auto toTrack = toTracks.find(path);
            slot.fromTrack = fromTrack == fromTracks.end() ? -1 : fromTrack->second;
            slot.toTrack = toTrack == toTracks.end() ? -1 : toTrack->second;
            if (target)
            {
                ++m_blendHits;
            }
            m_blendSlots.push_back(slot);
        }
    }
    m_poseNodeChildren = animatorNode->children().size();
    m_poseParentChildren = animatorNode->parent() ? animatorNode->parent()->children().size() : 0;
}

namespace
{

// The rig a clip's parameters go to: on the Animator's node, or on a node over it, or on
// one right under it. No further, so a character with no rig costs nothing to look for.
ExpressionRig* rigFor(Node& node)
{
    const auto on = [](Node& at) -> ExpressionRig* {
        for (const auto& object : at.objects())
        {
            if (ExpressionRig* rig = object ? object->asExpressionRig() : nullptr)
            {
                return rig;
            }
        }
        return nullptr;
    };
    for (Node* at = &node; at; at = at->parent())
    {
        if (ExpressionRig* rig = on(*at))
        {
            return rig;
        }
    }
    for (const auto& child : node.children())
    {
        if (ExpressionRig* rig = child ? on(*child) : nullptr)
        {
            return rig;
        }
    }
    return nullptr;
}

// The Animators whose last clip told a rig something, so the first clip with no
// parameters after it takes that back. Outside the object, so the class keeps its size.
std::mutex& parameterWritersMutex()
{
    static std::mutex mutex;
    return mutex;
}

std::unordered_set<const Animator*>& parameterWriters()
{
    static std::unordered_set<const Animator*> writers;
    return writers;
}

// from is the clip being left (null when none), u how far into the new one: 0 to 1.
void writeClipParameters(
    const Animator* animator, Node& node, const AnimationClip* from, float fromTime, const AnimationClip& to, float time, float u)
{
    const bool any = !to.parameters.empty() || (from && !from->parameters.empty());
    {
        std::lock_guard<std::mutex> lock(parameterWritersMutex());
        auto& writers = parameterWriters();
        if (!any)
        {
            if (writers.erase(animator) == 0)
            {
                return;
            }
        }
        else
        {
            writers.insert(animator);
        }
    }
    ExpressionRig* rig = rigFor(node);
    if (!rig)
    {
        return;
    }
    rig->beginClip();
    for (const AnimParameterTrack& track : to.parameters)
    {
        float value = 0.f;
        if (!sampleAnimParameter(track, time, value))
        {
            continue;
        }
        float weight = u;
        if (from)
        {
            for (const AnimParameterTrack& other : from->parameters)
            {
                float before = 0.f;
                if (other.name == track.name && sampleAnimParameter(other, fromTime, before))
                {
                    // In both: from one number to the other, all the way on.
                    value = before + (value - before) * u;
                    weight = 1.f;
                    break;
                }
            }
        }
        rig->setClipValue(track.name, value, weight);
    }
    if (from)
    {
        // Only in the clip being left: it lets go as the new one comes in.
        for (const AnimParameterTrack& track : from->parameters)
        {
            bool inBoth = false;
            for (const AnimParameterTrack& other : to.parameters)
            {
                inBoth = inBoth || other.name == track.name;
            }
            float value = 0.f;
            if (!inBoth && sampleAnimParameter(track, fromTime, value))
            {
                rig->setClipValue(track.name, value, 1.f - u);
            }
        }
    }
}

} // namespace

void Animator::applyPose(float time)
{
    Node* animatorNode = node();
    if (!animatorNode || !m_loaded)
    {
        return;
    }
    {
        const bool blending = m_blendActive && m_blendDuration > 0.f;
        const float u = blending ? std::min(std::max(m_blendElapsed / m_blendDuration, 0.f), 1.f) : 1.f;
        writeClipParameters(
            this, *animatorNode, blending ? m_blendFrom.get() : nullptr, m_blendFromTime, clipOrEmpty(m_clipData), time, u);
    }
    if (!sceneHierarchySame())
    {
        rebuildSceneBind();
    }
    if (m_blendActive && m_blendDuration > 0.f)
    {
        if (m_blendHits == 0)
        {
            return;
        }
        float u = m_blendElapsed / m_blendDuration;
        if (u < 0.f)
        {
            u = 0.f;
        }
        if (u > 1.f)
        {
            u = 1.f;
        }
        for (const PoseSlot& slot : m_blendSlots)
        {
            if (!slot.node)
            {
                continue;
            }
            SampledChannel fromSample;
            SampledChannel toSample;
            const AnimationClip& fromClip = clipOrEmpty(m_blendFrom);
            const AnimationClip& toClip = clipOrEmpty(m_clipData);
            if (slot.fromTrack >= 0 && static_cast<std::size_t>(slot.fromTrack) < fromClip.tracks.size())
            {
                fromSample = sampleTrack(fromClip.tracks[static_cast<std::size_t>(slot.fromTrack)], m_blendFromTime);
            }
            if (slot.toTrack >= 0 && static_cast<std::size_t>(slot.toTrack) < toClip.tracks.size())
            {
                toSample = sampleTrack(toClip.tracks[static_cast<std::size_t>(slot.toTrack)], time);
            }
            writeSample(*slot.node, fromSample, toSample, u);
        }
        return;
    }
    if (m_sceneHits == 0)
    {
        return;
    }
    writeBoundClip(m_sceneTargets, clipOrEmpty(m_clipData), time);
}

void Animator::publishRange(float from, float to, bool includeFrom)
{
    Node* root = node();
    if (!root)
    {
        return;
    }
    for (const AnimEventKey& event : clipOrEmpty(m_clipData).events)
    {
        if (eventInRange(event.time, from, to, includeFrom))
        {
            root->local().publish(event.message, event.args);
        }
    }
}

void Animator::update(float dt)
{
    if (m_blendActive)
    {
        if (dt > 0.f)
        {
            m_blendElapsed += dt;
        }
        if (m_blendElapsed >= m_blendDuration)
        {
            clearBlend();
        }
    }
    if (!m_playing || !ensureLoaded() || !m_clipData)
    {
        return;
    }
    const bool includeCursor = m_fireAtCursor;
    m_fireAtCursor = false;
    if (!(dt > 0.f) || !(m_speed > 0.f))
    {
        publishRange(m_time, m_time, includeCursor);
        if (!m_poseHeld)
        {
            applyPose(m_time);
        }
        return;
    }

    const float duration = m_clipData->duration;
    if (!(duration > 0.f))
    {
        publishRange(0.f, 0.f, includeCursor);
        if (!m_poseHeld)
        {
            applyPose(0.f);
        }
        return;
    }

    float from = m_time;
    bool includeFrom = includeCursor;
    float remaining = dt * m_speed;
    int loops = 0;
    if (m_loop)
    {
        while (from + remaining >= duration && loops < kMaxLoopsPerUpdate)
        {
            publishRange(from, duration, includeFrom);
            includeFrom = false;
            remaining -= (duration - from);
            from = 0.f;
            publishRange(0.f, 0.f, true);
            ++loops;
        }
        if (loops >= kMaxLoopsPerUpdate)
        {
            remaining = 0.f;
        }
        const float to = from + remaining;
        publishRange(from, to, includeFrom);
        m_time = to >= duration ? 0.f : to;
    }
    else
    {
        const float to = std::min(duration, from + remaining);
        publishRange(from, to, includeFrom);
        m_time = to;
        if (m_time >= duration && !onEvent("finished"))
        {
            m_playing = false;
        }
    }
    // Held (Lod.h): the time and the events went on, the pose waits.
    if (!m_poseHeld)
    {
        applyPose(m_time);
    }
}

bool poseSkin(const Mesh& mesh, const AnimationClip* clip, float time, std::vector<Matrix4>& palette)
{
    const MeshSkin* skin = mesh.skin();
    if (!skin || skin->bindings.empty() || skin->nodes.empty())
    {
        palette.clear();
        return false;
    }
    std::vector<int> trackOfNode;
    bindTracks(clip, *skin, trackOfNode);
    return poseFromBinds(*skin, clip, trackOfNode, time, nullptr, nullptr, 0.f, -1.f, palette);
}

bool poseSkinNodes(
    const Mesh& mesh,
    const AnimationClip* clip,
    float time,
    std::vector<Matrix4>& palette,
    std::vector<Matrix4>& nodes)
{
    const MeshSkin* skin = mesh.skin();
    if (!skin || skin->bindings.empty() || skin->nodes.empty())
    {
        palette.clear();
        nodes.clear();
        return false;
    }
    std::vector<int> trackOfNode;
    bindTracks(clip, *skin, trackOfNode);
    return poseFromBinds(*skin, clip, trackOfNode, time, nullptr, nullptr, 0.f, -1.f, palette, nullptr, nullptr, &nodes);
}

const Animator::SkinBind& Animator::skinBind(const MeshSkin& skin, bool blending)
{
    for (SkinBind& bind : m_skinBinds)
    {
        if (bind.skin != &skin)
        {
            continue;
        }
        if (blending && !bind.fromReady)
        {
            bindTracks(m_blendFrom.get(), skin, bind.fromTrackOfNode);
            bind.fromReady = true;
        }
        return bind;
    }
    SkinBind created;
    created.skin = &skin;
    bindTracks(m_loaded ? m_clipData.get() : nullptr, skin, created.trackOfNode);
    if (blending)
    {
        bindTracks(m_blendFrom.get(), skin, created.fromTrackOfNode);
        created.fromReady = true;
    }
    m_skinBinds.push_back(std::move(created));
    return m_skinBinds.back();
}

bool Animator::buildSkinPalette(const Mesh& mesh, std::vector<Matrix4>& palette)
{
    const std::vector<Matrix4>* posed = skinPalette(mesh);
    if (!posed)
    {
        palette.clear();
        return false;
    }
    palette = *posed;
    return true;
}

namespace
{

// Animator::setBoneRotations and setBonePoses. One entry an Animator that has any; found by
// its address. Written on the frame thread only; skinPalette, which may run on a pool thread,
// reads its own Animator's entry and writes nothing but that entry's index tables and its
// dropped flag.
struct BoneOverrides
{
    // setBoneRotations: one list, whoever gave it last.
    std::vector<BoneRotation> rotations;
    // setBonePoses: a list an owner.
    struct Owned
    {
        const void* owner = nullptr;
        std::vector<BonePose> poses;
    };
    std::vector<Owned> owned;
    // All of them in one list, which is what a palette is made with. Where a name comes
    // twice the first is the one used: the rotations, then the owners in the order they came.
    std::vector<BonePose> merged;
    // Changes when the names do: the tables below are made again.
    std::uint64_t names = 0;
    // An owner's list went without the Animator at hand (dropBonePoses): the palette the
    // Animator holds was made with it.
    bool dropped = false;
    struct SkinTable
    {
        std::uint64_t names = ~0ull;
        std::vector<int> overrideOfNode;
    };
    std::unordered_map<const void*, SkinTable> skins;

    void merge()
    {
        merged.clear();
        for (const BoneRotation& rotation : rotations)
        {
            BonePose pose;
            pose.bone = rotation.bone;
            pose.rotation = rotation.rotation;
            merged.push_back(std::move(pose));
        }
        for (const Owned& each : owned)
        {
            merged.insert(merged.end(), each.poses.begin(), each.poses.end());
        }
    }
};

std::unordered_map<const Animator*, BoneOverrides>& boneOverrides()
{
    static std::unordered_map<const Animator*, BoneOverrides> entries;
    return entries;
}

const char* boneNameOf(const std::string& path)
{
    const std::size_t slash = path.find_last_of('/');
    return slash == std::string::npos ? path.c_str() : path.c_str() + slash + 1;
}

} // namespace

Animator::~Animator()
{
    // Another Animator made at this address would take these for its own.
    boneOverrides().erase(this);
}

void Animator::setBoneRotations(const std::vector<BoneRotation>& rotations)
{
    auto& entries = boneOverrides();
    if (rotations.empty())
    {
        const auto found = entries.find(this);
        if (found == entries.end() || found->second.rotations.empty())
        {
            return;
        }
        if (found->second.owned.empty())
        {
            entries.erase(found);
        }
        else
        {
            found->second.rotations.clear();
            ++found->second.names;
            found->second.merge();
        }
        m_paletteReady = false;
        return;
    }
    BoneOverrides& entry = entries[this];
    bool sameNames = entry.rotations.size() == rotations.size();
    for (std::size_t i = 0; sameNames && i < rotations.size(); ++i)
    {
        sameNames = entry.rotations[i].bone == rotations[i].bone;
    }
    entry.rotations = rotations;
    if (!sameNames)
    {
        ++entry.names;
    }
    entry.merge();
    // The palette held was made with the rotations before.
    m_paletteReady = false;
}

void Animator::setBonePoses(const void* owner, const std::vector<BonePose>& poses)
{
    auto& entries = boneOverrides();
    const auto found = entries.find(this);
    if (poses.empty())
    {
        if (found == entries.end())
        {
            return;
        }
        BoneOverrides& entry = found->second;
        const auto slot = std::find_if(entry.owned.begin(), entry.owned.end(), [owner](const BoneOverrides::Owned& each) {
            return each.owner == owner;
        });
        if (slot == entry.owned.end())
        {
            return;
        }
        entry.owned.erase(slot);
        if (entry.owned.empty() && entry.rotations.empty())
        {
            entries.erase(found);
        }
        else
        {
            ++entry.names;
            entry.merge();
        }
        m_paletteReady = false;
        return;
    }
    BoneOverrides& entry = found == entries.end() ? entries[this] : found->second;
    auto slot = std::find_if(entry.owned.begin(), entry.owned.end(), [owner](const BoneOverrides::Owned& each) {
        return each.owner == owner;
    });
    if (slot == entry.owned.end())
    {
        entry.owned.push_back({owner, {}});
        slot = entry.owned.end() - 1;
    }
    bool sameNames = slot->poses.size() == poses.size();
    for (std::size_t i = 0; sameNames && i < poses.size(); ++i)
    {
        sameNames = slot->poses[i].bone == poses[i].bone;
    }
    slot->poses = poses;
    if (!sameNames)
    {
        ++entry.names;
    }
    entry.merge();
    m_paletteReady = false;
}

void Animator::dropBonePoses(const void* owner)
{
    for (auto& [animator, entry] : boneOverrides())
    {
        (void)animator;
        const auto slot = std::find_if(entry.owned.begin(), entry.owned.end(), [owner](const BoneOverrides::Owned& each) {
            return each.owner == owner;
        });
        if (slot == entry.owned.end())
        {
            continue;
        }
        // The entry stays, empty or not: its Animator is the one that takes it away.
        entry.owned.erase(slot);
        ++entry.names;
        entry.merge();
        entry.dropped = true;
    }
}

bool Animator::skinPaletteHeld(const Mesh& mesh) const
{
    const MeshSkin* skin = mesh.skin();
    {
        const auto& entries = boneOverrides();
        const auto found = entries.empty() ? entries.end() : entries.find(this);
        if (found != entries.end() && found->second.dropped)
        {
            return false;
        }
    }
    if (skin && m_poseHeld && m_paletteReady && m_paletteSkin == skin)
    {
        return true;
    }
    if (!skin || !m_paletteReady || m_paletteSkin != skin || m_paletteTime != m_time ||
        m_paletteFromTime != m_blendFromTime)
    {
        return false;
    }
    float blendU = -1.f;
    if (m_blendActive && m_blendDuration > 0.f && m_loaded)
    {
        blendU = std::min(std::max(m_blendElapsed / m_blendDuration, 0.f), 1.f);
    }
    return m_paletteBlendU == blendU;
}

void Animator::forgetSkins()
{
    m_skinBinds.clear();
    m_paletteReady = false;
    m_paletteSkin = nullptr;
    auto& entries = boneOverrides();
    const auto found = entries.find(this);
    if (found != entries.end())
    {
        found->second.skins.clear();
    }
}

const std::vector<Matrix4>* Animator::skinPalette(const Mesh& mesh)
{
    ensureLoaded();
    const MeshSkin* skin = mesh.skin();
    if (!skin || skin->bindings.empty() || skin->nodes.empty())
    {
        return nullptr;
    }
    float blendU = -1.f;
    if (m_blendActive && m_blendDuration > 0.f && m_loaded)
    {
        blendU = m_blendElapsed / m_blendDuration;
        if (blendU < 0.f)
        {
            blendU = 0.f;
        }
        if (blendU > 1.f)
        {
            blendU = 1.f;
        }
    }
    BoneOverrides* overridden = nullptr;
    {
        auto& entries = boneOverrides();
        const auto found = entries.empty() ? entries.end() : entries.find(this);
        if (found != entries.end())
        {
            overridden = &found->second;
            if (overridden->dropped)
            {
                overridden->dropped = false;
                m_paletteReady = false;
            }
        }
    }
    // Held: the pose it has, whatever the time is now.
    if (m_poseHeld && m_paletteReady && m_paletteSkin == skin)
    {
        return m_paletteCache.empty() ? nullptr : &m_paletteCache;
    }
    // The main view and each shadow cascade submit the same mesh. Sample once.
    if (m_paletteReady && m_paletteSkin == skin && m_paletteTime == m_time && m_paletteBlendU == blendU &&
        m_paletteFromTime == m_blendFromTime)
    {
        return m_paletteCache.empty() ? nullptr : &m_paletteCache;
    }
    const bool blending = blendU >= 0.f;
    const SkinBind& bind = skinBind(*skin, blending);
    const std::vector<int>* overrideOfNode = nullptr;
    const std::vector<BonePose>* overrides = nullptr;
    if (overridden && !overridden->merged.empty())
    {
        BoneOverrides& entry = *overridden;
        BoneOverrides::SkinTable& table = entry.skins[skin];
        if (table.names != entry.names)
        {
            table.overrideOfNode.assign(skin->nodes.size(), -1);
            for (std::size_t n = 0; n < skin->nodes.size(); ++n)
            {
                const char* name = boneNameOf(skin->nodes[n].path);
                for (std::size_t r = 0; r < entry.merged.size(); ++r)
                {
                    if (entry.merged[r].bone == name)
                    {
                        table.overrideOfNode[n] = static_cast<int>(r);
                        break;
                    }
                }
            }
            table.names = entry.names;
        }
        overrideOfNode = &table.overrideOfNode;
        overrides = &entry.merged;
    }
    const bool posed = poseFromBinds(
        *skin,
        m_loaded ? m_clipData.get() : nullptr,
        bind.trackOfNode,
        m_time,
        blending ? m_blendFrom.get() : nullptr,
        blending ? &bind.fromTrackOfNode : nullptr,
        m_blendFromTime,
        blending ? blendU : -1.f,
        m_paletteCache,
        overrideOfNode,
        overrides);
    if (!posed)
    {
        m_paletteReady = false;
        return nullptr;
    }
    m_paletteReady = true;
    m_paletteSkin = skin;
    m_paletteTime = m_time;
    m_paletteBlendU = blendU;
    m_paletteFromTime = m_blendFromTime;
    return m_paletteCache.empty() ? nullptr : &m_paletteCache;
}

} // namespace mh
