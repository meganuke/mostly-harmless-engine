#pragma once

#include "MostlyHarmless/Api.h"
#include "MostlyHarmless/Vector3.h"

#include <string>
#include <vector>

namespace mh
{

class Mesh;
struct MeshSkin;
class Node;

// How a mesh with no bones is given a chain of them.
struct ChainSkinOptions
{
    // How many bones, 1 to 128, of the same length along the line from `from` to `to`, in the
    // mesh's own space. chainSkinLine gives the line of a mesh.
    int bones = 8;
    vector3 from{};
    vector3 to{};
    // In place of those three: a bent line, with a bone from each point to the next.
    std::vector<vector3> points;
    // How much of two neighbours is shared where they meet: 0 none, a hard fold; 1 up to the
    // middle of each.
    float smoothness = 0.8f;
    // The bones are named with this and a number: Tail0, Tail1, ...
    std::string name = "Tail";
};

// The line through the middle of a mesh's box along an axis: "x", "-x", "y", "-y", "z", "-z",
// the sign being the way the chain goes, or "auto", which is the longest side and its
// positive way. False for another word or a mesh with no vertices.
MH_API bool chainSkinLine(const Mesh& mesh, const std::string& axis, vector3& from, vector3& to);

// Makes `out` a copy of `source` with a chain of bones in it: its vertices, triangles,
// materials and blend shapes, and a skin in which each vertex follows the bone it is nearest
// to, and near a joint both. False, with `out` as it was and a word in `error`, when the
// source has a skin already ("already_skinned") or no vertices ("empty_mesh"), the line is
// no line ("bad_line"), or the last bone's path, which holds the names of all the bones
// before it, is over the 1024 bytes a mesh file keeps ("bone_paths_too_long": fewer bones or
// a shorter name).
MH_API bool skinMeshToChain(const Mesh& source, const ChainSkinOptions& options, Mesh& out, std::string* error = nullptr);

// Makes a node under `parent` for each node of a skin, in its bind pose, so that a
// TailAnimator, a clip or a behaviour can move them. The mesh is drawn by an object of
// `parent`, with an Animator on it. Returns the first.
MH_API Node* addSkinNodes(Node& parent, const MeshSkin& skin);

} // namespace mh
