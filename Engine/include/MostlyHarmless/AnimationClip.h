#pragma once

#include "MostlyHarmless/Api.h"
#include "MostlyHarmless/EventBus.h"
#include "MostlyHarmless/Quaternion.h"
#include "MostlyHarmless/Vector3.h"

#include <filesystem>
#include <string>
#include <vector>

namespace mh
{

// One channel sample. time is seconds from the start of the clip.
struct MH_API AnimVecKey
{
    float time = 0.f;
    vector3 value{};
};

struct MH_API AnimQuatKey
{
    float time = 0.f;
    quaternion value{};
};

// path is relative to the Animator node. Empty path is that node.
// "Arm/Hand" is a direct-child walk. A channel with no keys is left alone.
struct MH_API AnimTrack
{
    std::string path;
    std::vector<AnimVecKey> positions;
    std::vector<AnimQuatKey> rotations;
    std::vector<AnimVecKey> scales;
};

// message is published on the Animator node's mailbox when the clip passes time. args goes
// with it: in the clip file, "args": {"foot": "left", "volume": 0.8, "offset": [0, 0, 1]}
// (true or false, a number, a text, three numbers).
struct MH_API AnimEventKey
{
    float time = 0.f;
    std::string message;
    EventArgs args;
};

struct MH_API AnimFloatKey
{
    float time = 0.f;
    float value = 0.f;
};

// A number over time, for the parameter of that name on the character's ExpressionRig: a
// blend shape, a dial of a 2D puppet. Straight lines between the keys.
struct MH_API AnimParameterTrack
{
    std::string name;
    std::vector<AnimFloatKey> keys;
};

// Transform clip. A skinned mesh reads these paths from its bone list. The parameters go
// to the ExpressionRig the Animator finds (Animator.h), so one clip moves bones and face.
struct MH_API AnimationClip
{
    float duration = 0.f;
    std::vector<AnimTrack> tracks;
    std::vector<AnimEventKey> events;
    std::vector<AnimParameterTrack> parameters;
};

// The track's number at a time. False for a track with no keys.
MH_API bool sampleAnimParameter(const AnimParameterTrack& track, float time, float& out);

// JSON object: duration, tracks[{path, positions, rotations, scales}], events[{t, message}],
// parameters[{name, keys}]. Vector keys are {"t", "v":[x,y,z]}. Quaternion keys are
// {"t", "v":[x,y,z,w]}. Parameter keys are {"t", "v": number}.
MH_API bool loadAnimationClip(const std::filesystem::path& path, AnimationClip& out, std::string* error = nullptr);
// Drops the parsed copy so the next load reads the file. A clip already playing keeps its copy
// until its path changes.
MH_API void invalidateAnimationClip(const std::filesystem::path& path);

} // namespace mh
