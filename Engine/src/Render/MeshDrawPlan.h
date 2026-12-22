#pragma once

#include "MostlyHarmless/Api.h"
#include "MostlyHarmless/DepthPrepass.h"
#include "MostlyHarmless/FaceShade.h"
#include "MostlyHarmless/Frustum.h"
#include "MostlyHarmless/Matrix4.h"
#include "MostlyHarmless/Mesh.h"
#include "MostlyHarmless/Occlusion.h"
#include "MostlyHarmless/RenderSystem.h"
#include "MostlyHarmless/Vector3.h"
#include "MostlyHarmless/VisualStyle.h"

#include <cstdint>
#include <cstring>

namespace mh
{

class Material;
class Texture;

// The shared front half of RenderSystem::drawMesh, the same for every backend:
// which route a mesh takes, its bounds, frustum test, LOD spans, the G-buffer shader for the
// active style, the depth-prepass bucket, the occlusion key, and the overlay passes (emissive,
// fresnel, dissolve fringe, highlight, ink line, ghost, water, transparent). planMeshDraw decides; the
// backend only binds its own resources and queues what the plan says.

// A number from 0 to 1 that stays with an object for as long as it lives, and differs from
// one object to the next: the Watercolor comic style writes it in the G-buffer, so each
// object wavers and is redrawn by itself (watercolor.glsl). object is what drawMesh gets as
// motionObject; a draw with none takes its key from where it stands. The parts of one object
// share the key. 256 values: two neighbours seldom have the same.
inline float watercolorObjectKey(const void* object, const Matrix4& world)
{
    std::uint64_t bits = static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(object));
    if (!object)
    {
        for (float value : world.m)
        {
            std::uint32_t word = 0;
            std::memcpy(&word, &value, sizeof(word));
            bits = bits * 1099511628211ull + word;
        }
    }
    bits ^= bits >> 33;
    bits *= 0xff51afd7ed558ccdull;
    bits ^= bits >> 33;
    bits *= 0xc4ceb9fe1a85ec53ull;
    bits ^= bits >> 33;
    return static_cast<float>(bits & 0xffu) / 255.f;
}

// Everything drawMesh receives, as one value.
struct MeshDrawInput
{
    const Mesh* mesh = nullptr;
    const Material* material = nullptr;
    Matrix4 world = Matrix4::identity();
    std::uint32_t indexOffset = 0;
    std::uint32_t indexCount = 0;
    const void* motionObject = nullptr;
    std::uint32_t motionSlot = 0;
    float dissolve = 0.f;
    float dissolveStyle = 0.f;
    const vector3* dissolveEdge = nullptr;
    float highlight = 0.f;
    const vector3* highlightColor = nullptr;
    bool outline = false;
    const vector3* outlineColor = nullptr;
    bool water = false;
    const vector3* waterColor = nullptr;
    // The pose a skinned mesh is drawn in: its box for the frustum and the occlusion test is
    // where the pose puts it. Null for a mesh with no skin, or none given (the bind pose's
    // box, inflated).
    const Matrix4* skinPalette = nullptr;
    std::uint32_t skinCount = 0;
    // RenderSystem::drawShadowCaster: the mesh goes into the shadow maps and nowhere else.
    bool shadowOnly = false;
    // How far it casts pushed back along each light (drawShadowCaster). 0: where it is.
    float shadowPush = 0.f;
};

// The camera the backend set for this frame.
struct MeshDrawView
{
    const Frustum* frustum = nullptr; // null: no frustum test
    Matrix4 viewProj = Matrix4::identity();
    vector3 cameraPos{};
    VisualStyleId style = VisualStyleId::Default;
    // The scene's Soft toon settings, for the ink line. Null: this backend draws none.
    const SoftToonSettings* softToon = nullptr;
};

enum class MeshRoute
{
    Skip,    // nothing to draw (empty range, degenerate decal box)
    Decal,   // stamps the G-buffer (queue only when visible)
    Overlay, // water or transparent: only the overlay passes, no G-buffer, no shadow
    Surface, // the opaque G-buffer draw, its shadow, and the effect passes
};

// Which index ranges an overlay pass draws.
enum class MeshPassSpans
{
    Full,           // the whole submitted range (indexOffset, indexCount)
    Spans,          // each LOD span with indices
    SpansNoInvert,  // each LOD span with indices that is not the dithered-out half
};

enum class MeshPassTexture
{
    White,
    Albedo, // the material albedo, white when it has none
};

// One drawTransparent call per span.
struct MeshOverlayPass
{
    TransparentBlend blend = TransparentBlend::Alpha;
    MeshPassTexture texture = MeshPassTexture::White;
    float color[4]{1.f, 1.f, 1.f, 1.f};
    const char* shader = "transparent";
    MeshPassSpans spans = MeshPassSpans::Spans;
    float dissolve = 0.f;
    float dissolveStyle = 0.f;
};

struct MeshDrawPlan
{
    static constexpr int kMaxPasses = 6;

    MeshRoute route = MeshRoute::Skip;
    bool visible = false;
    // Not visible because it only casts (MeshDrawInput::shadowOnly), not because the view
    // leaves it out: it is not counted as culled.
    bool shadowOnly = false;
    Aabb worldBounds;

    // Decal
    Aabb decalLocal;

    // LOD spans (Overlay and Surface)
    MeshLodDraw spans[2];
    int spanCount = 0;

    // Surface
    const char* shaderName = nullptr;
    bool terrainShader = false;
    bool alphaTested = false;
    bool skinShader = false; // gbuffer_skin: skin stencil bit and the scatter pass
    float ghost = 0.f;
    bool ghosting = false;
    float solidAmount = 0.f;
    float solidStyle = 0.f;
    bool solidGone = false;
    OpaqueBucket bucket = OpaqueBucket::Small;
    // The camera is inside the mesh's box or within a metre of it: no occlusion test.
    bool cameraInside = false;
    OcclusionKey occlusionKey;
    bool requestOcclusion = false;
    bool outline = false;
    vector3 outlineColor{1.f, 1.f, 1.f};
    // The face shade for a Toon shader (FaceShade.h). All zero when the material has none.
    FaceShadeBlock faceShade;

    // Overlay passes. For Surface they run only when the mesh is visible and not occluded;
    // for Overlay only when visible.
    MeshOverlayPass passes[kMaxPasses];
    int passCount = 0;

    // How the face shade keeps this draw's face out of the shadow maps (FaceShade.h).
    FaceShadowCast faceShadow = FaceShadowCast::Full;
};

MH_API MeshDrawPlan planMeshDraw(const MeshDrawInput& input, const MeshDrawView& view);

// Queues the plan's overlay passes through renderSystem.drawTransparent, in plan order.
MH_API void runMeshOverlayPasses(
    RenderSystem& renderSystem,
    const MeshDrawPlan& plan,
    const MeshDrawInput& input,
    Texture* white,
    const Matrix4* skinPalette,
    std::uint32_t skinCount);

} // namespace mh
