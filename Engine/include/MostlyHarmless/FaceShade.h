#pragma once

#include "MostlyHarmless/Api.h"
#include "MostlyHarmless/Types.h"

#include <cstdint>
#include <string>

namespace mh
{

class Mesh;

// The face shade of the Toon materials (Material::faceShade), for the Toon and Soft toon
// styles. Where a material marks a face, its G-buffer shader bends the surface's normal
// toward the normal of a simple shape before it writes it: a sphere round the face, or a
// plane facing forward. The light pass then lights the face as that shape, with one clean
// edge between light and shade, or one tone, and no shadow from the nose or the cheeks.
// Nothing new reaches the light pass, which has no G-buffer channel free for it: the light,
// the highlight, the rim and the reflections all read the bent normal and agree on it.
// The face casts into the shadow maps pushed back along the light where the shape lights
// it (FaceShadowCast, below), so its own nose and cheeks do not shade it and its chin still
// shades the neck; shadows cast by other things still fall on it.
//
// The shape is the mesh's, in the space of its bind pose, so a skinned face turns with the
// head:
//   - from the vertices the range's triangles use, or, when the mesh has a skeleton with a
//     head bone and at least kFaceHeadMinVertices of them are bound to it by half their
//     weight or more, from those only: one material for a whole character still gets the
//     head's shape. The head is the bound node meshHeadBinding finds, else the skeleton
//     node whose name scores best; when too few vertices are on the head itself, those on
//     the head or on nodes under it count (a face whose parts are each parented to their
//     own node under the head, an eyes-and-brow part and a mouth part for example);
//   - the centre is the middle of their bounding box;
//   - forward is their mean normal where it is clear, a face that is its own part;
//     otherwise +Z, the way a glTF, an FBX or a Unity character faces, since a closed
//     head's normals cancel out.
// The parts of one head share one shape (meshFaceFrame): every range on the same head of
// the same skeleton (its path and the bind pose of the nodes up to the root) adds its
// vertices, in the skeleton's bind pose where all parts are in one space, and each draws
// that shape taken back to its own mesh's space. Each part on its own would be lit as its
// own shape, and the tone would break where two parts meet. A part joins when it is first
// drawn, so the first frame after a load can show it on its own.
struct FaceFrame
{
    vector3 center{};
    vector3 forward{0.f, 0.f, 1.f};
    // Built from the vertices bound to the head, not from the whole range.
    bool head = false;
    // Forward is the vertices' mean normal, not +Z.
    bool forwardFromNormals = false;
    std::uint32_t vertexCount = 0;
};

constexpr std::uint32_t kFaceHeadMinVertices = 8;
// The mean normal is clear when its length is this share of the vertex count or more.
constexpr float kFaceForwardClarity = 0.2f;

// How much a skeleton node's name reads as the head: 0 none, 1 it holds "head", 2 it ends
// with it, 3 it is it. A name that also holds end, top, nub, tip, fore, eye or jaw is a
// bone of the head, not the head, and scores 0. Only the part after the last '/', '|' or
// ':' counts, without case.
MH_API int faceHeadNameScore(const std::string& path);
// The skin binding of the head: the best score, the first of equals. -1 when none scores.
MH_API int meshHeadBinding(const Mesh& mesh);
// The range's own frame, worked out on every call.
MH_API FaceFrame computeFaceFrame(const Mesh& mesh, std::uint32_t indexOffset, std::uint32_t indexCount);
// What a draw asks for each frame, kept per mesh, content and range: the frame its head
// shares with the other parts on it, in this mesh's space, or computeFaceFrame's when the
// range is on no head.
MH_API FaceFrame meshFaceFrame(const Mesh& mesh, std::uint32_t indexOffset, std::uint32_t indexCount);

// How a face casts into the shadow maps. The part of a face lit half or more by the shape
// (faceShade times the mask's red, kFaceShadowFree and up) casts pushed back along the
// light by kFaceShadowPush (faceShadowWorld, Render/ShadowMaps.h): its own nose, brow and
// cheeks, nearer than that to what they would shade, do not shade it, while its chin still
// shades the neck below and the face still shades the ground. Hair, a hat and everything
// else shade the face as any surface.
//   Full    casts as any surface: no face shade, or less than kFaceShadowFree of it.
//   Pushed  the whole range casts pushed back: a face with no mask.
//   Masked  two draws through the clipped shadow shader: the parts where faceShade times
//           the mask stays under kFaceShadowFree (an ear) cast as any surface, the face
//           pushed back. OpenGL and Vulkan, for the sun and a spot. A point light and
//           WebGPU draw no clipped shadow, so there the whole range casts pushed back.
enum class FaceShadowCast
{
    Full,
    Pushed,
    Masked,
};

constexpr float kFaceShadowFree = 0.5f;
// How far behind its place, along the light, a face casts: metres in the world, the size of
// a face's own relief (a nose stands one or two centimetres out of it), short of the space
// between a chin and the neck under it. In the world and not in the mesh's units, since a
// model in centimetres under a scale of 0.01 has the same face.
constexpr float kFaceShadowPush = 0.04f;

// faceShade is the draw's, 0 when the draw has no face shade (FaceShadeBlock v[0][3]).
inline FaceShadowCast faceShadowCast(float faceShade, bool masked)
{
    if (!(faceShade >= kFaceShadowFree))
    {
        return FaceShadowCast::Full;
    }
    return masked ? FaceShadowCast::Masked : FaceShadowCast::Pushed;
}

// What the G-buffer shaders read (face_shade.glsl), two vec4:
//   0  xyz = the centre, w = faceShade, 0 when off
//   1  xyz = forward, unit, w = faceFlat
struct FaceShadeBlock
{
    float v[2][4]{};
};

inline FaceShadeBlock buildFaceShadeBlock(const FaceFrame& frame, float shade, float flat)
{
    FaceShadeBlock block;
    if (!(shade > 0.f))
    {
        return block;
    }
    block.v[0][0] = frame.center.x;
    block.v[0][1] = frame.center.y;
    block.v[0][2] = frame.center.z;
    block.v[0][3] = shade > 1.f ? 1.f : shade;
    block.v[1][0] = frame.forward.x;
    block.v[1][1] = frame.forward.y;
    block.v[1][2] = frame.forward.z;
    block.v[1][3] = flat > 0.f ? (flat > 1.f ? 1.f : flat) : 0.f;
    return block;
}

} // namespace mh
