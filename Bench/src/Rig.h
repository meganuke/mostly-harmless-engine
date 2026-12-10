#pragma once

#include "MostlyHarmless/AnimationClip.h"
#include "MostlyHarmless/Mesh.h"

#include <filesystem>
#include <memory>

namespace bench
{

struct Rig
{
    std::unique_ptr<mh::Mesh> mesh;
    mh::AnimationClip clip;
    std::filesystem::path clipFile;
};

// A grid of quads on XY with a bone chain and four influences per vertex.
// The last vertex has zero weight and is not indexed. quadCols * quadRows * 2 is the triangle count.
Rig makeCharacterRig(int quadCols, int quadRows, int bones, const std::filesystem::path& directory);

// A humanoid made of a box for each bone, named as humanoids are (Hips, Spine, LeftArm...),
// 1.8 m tall, facing +Z, with a walk of a second. For what finds a skeleton by its names.
Rig makeHumanoidRig(const std::filesystem::path& directory);

} // namespace bench
