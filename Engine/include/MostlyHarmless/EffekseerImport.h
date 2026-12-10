#pragma once

#include "MostlyHarmless/Api.h"

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <string>
#include <vector>

namespace mh
{

class Mesh;
class Node;
class Scene;

// Reads an effect made with Effekseer (https://effekseer.github.io), a .efkproj or a
// .efkefc, and builds it out of our own emitters: an empty node with the effect's name and,
// under it, a particle node for each node of the effect, in the same tree. A node under
// another node is fed by the particles of the one above (ParticleEmitter::ParentParticles),
// as in Effekseer every instance of a node spawns the instances of its children.
//
// It is a translation, not Effekseer's runtime: what our emitter has is carried over and
// what it has not is left out and named in `notes`, one line a node and reason. Carried:
// how many are born, when and for how long; life; the place they are born (point, box,
// sphere, circle, line); a velocity and an acceleration each with their random range;
// size, fixed, random, moving or eased, and by curve; sprites (billboard, rotated, upright,
// flat on the ground), ribbons and tracks, rings; colour fixed, random, eased or by curve;
// fades in and out; blend; the texture and its sheet of frames or its scroll; gravity; the
// kill rules; soft particles and the alpha texture; rotation in three axes, fixed, moving,
// eased, about an axis or by curve (ParticleEmitter::Rotation3D), which a sprite or a ring
// "fixed" in space and a model stand by; a place that is eased or follows a curve
// (ParticleEmitter::PositionOverLifetime) and an acceleration with its random range; colour
// by gradient; models (.efkmodel), each made a mesh the particles draw. Not carried:
// sounds, materials made with the material editor, NURBS paths, procedural models, dynamic
// parameters and triggers, levels of detail.
//
// Effekseer counts time in frames of 1/60 s; here it is seconds.
struct EffekseerImportOptions
{
    // What one unit of the effect is in metres.
    float scale = 1.f;
    // Gives the texture file an emitter is to draw (ParticleEmitter::setTextureFile) for an
    // image the effect names, given with its whole path: the editor copies it into the
    // project here. Not set, the emitter gets the name as the effect has it. An empty
    // answer leaves the emitter without a texture.
    std::function<std::string(const std::filesystem::path& image)> texture;
    // Gives the mesh id an emitter is to draw (ParticleEmitter::setMeshId) for a model of
    // the effect, already read into a mesh: the editor writes it into the project and its
    // library here. `name` is the model file's name without its extension. Not set, or an
    // empty answer, the node draws nothing and a note says so.
    std::function<std::string(const Mesh& mesh, const std::string& name)> mesh;
};

struct EffekseerImportResult
{
    // Empty when it worked: file_not_found, not_an_effect, damaged_file, no_nodes.
    std::string error;
    // The effect's node, already in the scene under the parent given.
    Node* root = nullptr;
    int emitters = 0;
    // The version of Effekseer the file says it was made with.
    std::string toolVersion;
    std::vector<std::string> notes;
};

// Reads a model of Effekseer's (.efkmodel, versions 0 to 6) into a mesh: positions, normals,
// tangents, the first texture coordinate and the vertex colours of its first frame. `frames`
// gets how many frames the file has (an animated model has several). False when the bytes
// are not a model.
MH_API bool readEffekseerModel(const std::uint8_t* bytes, std::size_t size, Mesh& mesh, int* frames = nullptr);

MH_API EffekseerImportResult importEffekseer(
    const std::filesystem::path& file,
    Scene& scene,
    Node* parent,
    const std::string& name,
    const EffekseerImportOptions& options = {});

} // namespace mh
