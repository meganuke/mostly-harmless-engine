#pragma once

#include "MostlyHarmless/Api.h"
#include "MostlyHarmless/Matrix4.h"
#include "MostlyHarmless/Vector3.h"

#include <cstdint>
#include <string>
#include <vector>

namespace mh
{

class Mesh;
struct AnimationClip;

// A dead agent of a Swarm as a rag doll the GPU can simulate by the hundred: not the bodies
// and joints of Ragdoll.h, but a few points held apart by sticks. This is what is worked out
// once for a model, on the CPU: which points, which sticks, where the points are in a pose,
// and how the skin follows the points. swarmRagdollPalette is the reference of what the
// shader does with them.
//
// The points are the joints of a humanoid, found by the names Ragdoll::fillHumanoid knows
// (hips or pelvis, head, left/right arm, forearm, hand, upleg or thigh, leg or calf, foot),
// or by the same with the side last (UpperArm_L, or Shoulder_L, Elbow_L, LowerLeg_L, Ankle_L),
// and the chest, which is where the arms and the head meet. A model that has not all of
// them has no rig, and its dead play the death clip.
struct SwarmRagdollRig
{
    enum Particle
    {
        Hips,
        Chest,
        Head,
        LeftShoulder,
        LeftElbow,
        LeftHand,
        RightShoulder,
        RightElbow,
        RightHand,
        LeftHip,
        LeftKnee,
        LeftFoot,
        RightHip,
        RightKnee,
        RightFoot,
        kParticles
    };
    // What the skin is cut into: every bone goes rigidly with one of these.
    enum Segment
    {
        Pelvis,
        Torso,
        Skull,
        LeftUpperArm,
        LeftForeArm,
        RightUpperArm,
        RightForeArm,
        LeftThigh,
        LeftShin,
        RightThigh,
        RightShin,
        kSegments
    };
    struct Stick
    {
        int a = 0;
        int b = 0;
        // Kept at this length; a spacer is only kept from getting shorter than it.
        float length = 0.f;
    };

    // The skin node each point sits on, and where the points are in the bind pose, in the
    // space a palette moves the mesh in.
    int node[kParticles] = {};
    vector3 rest[kParticles];
    std::vector<Stick> sticks;
    std::vector<Stick> spacers;
    // How thick a point is against the ground and the walls.
    float radius = 0.05f;
    // For each binding of the skin: the segment it goes with, and its matrix in the bind
    // pose about that segment's joint, so that its matrix in a rag doll is the segment's
    // turn and place times this.
    std::vector<int> segmentOfBinding;
    std::vector<Matrix4> restOfBinding;
};

// The joint a segment turns about, the two points its direction is from, and the segment
// its turn is carried by (-1 for the pelvis and the torso, which have a frame of their own).
struct SwarmRagdollSegment
{
    int origin;
    int from;
    int to;
    int parent;
};
MH_API const SwarmRagdollSegment& swarmRagdollSegment(int segment);

// False, with the reason in why, for a mesh with no skin or no humanoid in it.
MH_API bool buildSwarmRagdollRig(const Mesh& mesh, SwarmRagdollRig& rig, std::string* why = nullptr);

// Where the points are with the mesh in a pose of a clip (the bind pose with none):
// kParticles of them.
MH_API bool swarmRagdollPose(
    const Mesh& mesh,
    const SwarmRagdollRig& rig,
    const AnimationClip* clip,
    float time,
    vector3* particles);

// The palette that draws the mesh with its points where they are given: with the points of
// a pose it is close to that pose's palette (the same for the bind pose), since a segment
// keeps no bend of its own.
MH_API void swarmRagdollPalette(const SwarmRagdollRig& rig, const vector3* particles, std::vector<Matrix4>& palette);

// How a Swarm draws a doll: not with a palette for each (a draw has one pose for all its
// copies), but in pieces. The mesh is cut into its segments, each drawn rigid as a mesh of
// its own with one matrix a copy, so every renderer that draws copies draws dolls. A joint
// does not bend: where two segments meet, the triangles that reach across are drawn with
// both, and overlap when it folds.

// The matrix of each segment (kSegments of them) with the points where they are given, in
// the world, for a doll size times as large as its model: it takes the mesh in its bind
// pose (buildSwarmRagdollMesh) to where the segment is. What swarm_doll_draw.comp works out.
MH_API void swarmRagdollSegments(const SwarmRagdollRig& rig, const vector3* particles, float size, Matrix4* segments);

// What that program is given of a rig beside its points at rest: the frames of the pelvis
// and of the torso in the bind pose, each turned back (transposed), 9 floats a frame,
// column after column.
MH_API void swarmRagdollBindFrames(const SwarmRagdollRig& rig, float* frames);

// Where each segment's triangles are in the indices of a doll's mesh.
struct SwarmRagdollCut
{
    std::uint32_t offset[SwarmRagdollRig::kSegments] = {};
    std::uint32_t count[SwarmRagdollRig::kSegments] = {};
};

// The mesh a doll is drawn with: the model in its bind pose, with no skin, its triangles
// sorted by segment and a part of the mesh for each segment that has any. A triangle goes
// with the segment most of each corner's weight is on, with each of them when its corners
// differ. False for a mesh with no skin or no triangles.
MH_API bool buildSwarmRagdollMesh(const Mesh& mesh, const SwarmRagdollRig& rig, Mesh& out, SwarmRagdollCut& cut);

} // namespace mh
