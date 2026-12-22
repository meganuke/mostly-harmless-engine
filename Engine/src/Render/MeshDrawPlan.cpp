#include "Render/MeshDrawPlan.h"

#include "MostlyHarmless/SkinPalette.h"

#include "MostlyHarmless/Decal.h"
#include "MostlyHarmless/GameObject.h"
#include "MostlyHarmless/Lod.h"
#include "MostlyHarmless/Material.h"
#include "MostlyHarmless/Texture.h"

#include <cstring>

namespace mh
{

namespace
{

bool anyPositive(const vector3& v)
{
    return v.x > 0.f || v.y > 0.f || v.z > 0.f;
}

bool inView(const MeshDrawView& view, const Aabb& bounds)
{
    return !view.frustum || frustumContains(*view.frustum, bounds);
}

// The box a skinned mesh's vertices are in under a pose. A vertex goes where its bones'
// matrices put it, weighted, and each of them puts the bind box somewhere: the box around
// all of those holds every vertex. It is exact for a part that follows one node (an eye,
// a button) and loose for one spread over many bones.
Aabb posedBounds(const Aabb& local, const Matrix4* palette, std::uint32_t count)
{
    Aabb out;
    for (std::uint32_t i = 0; i < count; ++i)
    {
        const Aabb moved = transformAabb(palette[i], local);
        if (moved.empty)
        {
            continue;
        }
        if (out.empty)
        {
            out = moved;
            continue;
        }
        out.min = vector3{std::min(out.min.x, moved.min.x), std::min(out.min.y, moved.min.y), std::min(out.min.z, moved.min.z)};
        out.max = vector3{std::max(out.max.x, moved.max.x), std::max(out.max.y, moved.max.y), std::max(out.max.z, moved.max.z)};
    }
    return out;
}

// Skinned meshes are tested where their pose puts them. With no pose given they inflate
// their bind-pose box, so a rotated limb stays inside the test: a part that moved far from
// its place (a head bent forward) would be tested where it is not, and hidden.
Aabb drawBounds(const Mesh& mesh, const Matrix4& world, const Matrix4* palette = nullptr, std::uint32_t paletteCount = 0)
{
    // The palette moves the positions as stored, so it is their box that it moves: for a
    // mesh stored in another space than its bind pose (a character's eyes, in centimetres
    // under a node) bounds() is already the bind pose's box and would be moved twice.
    if (mesh.hasSkin() && palette && paletteCount > 0 && !mesh.storedBounds().empty)
    {
        const Aabb posed = posedBounds(mesh.storedBounds(), palette, std::min(paletteCount, kMaxSkinBones));
        if (!posed.empty)
        {
            return transformAabb(world, posed);
        }
    }
    const Aabb local = mesh.hasSkin() ? skinnedDrawBounds(mesh.bounds()) : mesh.bounds();
    return transformAabb(world, local);
}

MeshOverlayPass& addPass(MeshDrawPlan& plan)
{
    // kMaxPasses covers every pass a single route can add.
    return plan.passes[plan.passCount++];
}

void setColor(MeshOverlayPass& pass, float r, float g, float b, float a)
{
    pass.color[0] = r;
    pass.color[1] = g;
    pass.color[2] = b;
    pass.color[3] = a;
}

const char* surfaceShader(const Material& material, VisualStyleId style, bool terrainShader)
{
    const char* shaderName = material.shader().c_str();
    if (terrainShader)
    {
        return visualStyleTerrainShader(style);
    }
    if (const char* geometry = visualStyleGeometryShader(style))
    {
        // The style replaces every surface shader. A cutout material keeps its alpha test.
        const bool cutout = material.cutout() || shaderAlphaTested(shaderName);
        return resolveCutoutShader(geometry, cutout, style);
    }
    if (const char* base = fresnelBaseShader(shaderName))
    {
        shaderName = base;
    }
    return resolveCutoutShader(shaderName, material.cutout(), style);
}

} // namespace

MeshDrawPlan planMeshDraw(const MeshDrawInput& input, const MeshDrawView& view)
{
    MeshDrawPlan plan;
    if (!input.mesh || !input.material || input.indexCount == 0)
    {
        return plan;
    }
    const Mesh& mesh = *input.mesh;
    const Material& material = *input.material;
    // What only casts is a solid: a decal, water or a transparent material cast nothing.
    if (input.shadowOnly &&
        (isDecalShader(material.shader().c_str()) || (material.transparent() && !isTerrainShaderName(material.shader()))))
    {
        return plan;
    }

    // submit passes the GameObject as motionObject. Null draws with no mesh effect.
    const GameObject* effectObject = static_cast<const GameObject*>(input.motionObject);
    const bool meshFresnel = effectObject && effectObject->fresnel();
    const bool meshDecal = effectObject && effectObject->decal();

    if (meshDecal || isDecalShader(material.shader().c_str()))
    {
        const Aabb local = mesh.bounds();
        Matrix4 toWorld;
        Matrix4 inv;
        if (!decalToWorld(input.world, local, toWorld, inv))
        {
            return plan;
        }
        plan.route = MeshRoute::Decal;
        plan.decalLocal = local;
        plan.worldBounds = transformAabb(input.world, local);
        plan.visible = inView(view, plan.worldBounds);
        return plan;
    }

    // Water replaces the solid draw. It refracts the opaque scene and does not cast.
    if (input.water && input.dissolve < 1.f)
    {
        plan.route = MeshRoute::Overlay;
        plan.worldBounds = drawBounds(mesh, input.world, input.skinPalette, input.skinCount);
        plan.visible = inView(view, plan.worldBounds);
        if (plan.visible)
        {
            const float extent = lodBiasedExtent(lodScreenExtent(view.viewProj, plan.worldBounds, view.cameraPos), lodSettings().bias);
            plan.spanCount = mesh.lodDraws(input.indexOffset, input.indexCount, extent, true, plan.spans);
            const vector3 tint = input.waterColor ? *input.waterColor : vector3{0.15f, 0.45f, 0.55f};
            MeshOverlayPass& pass = addPass(plan);
            pass.blend = TransparentBlend::Alpha;
            setColor(pass, tint.x, tint.y, tint.z, 1.f);
            pass.shader = "water";
            pass.spans = MeshPassSpans::SpansNoInvert;
            pass.dissolve = input.dissolve;
            pass.dissolveStyle = input.dissolveStyle;
        }
        return plan;
    }

    // A transparent material blends its albedo color. No albedo map is required: white keeps
    // the color. It does not write the g-buffer or a shadow.
    if (material.transparent() && !isTerrainShaderName(material.shader()) && input.dissolve < 1.f)
    {
        plan.route = MeshRoute::Overlay;
        plan.worldBounds = drawBounds(mesh, input.world, input.skinPalette, input.skinCount);
        plan.visible = inView(view, plan.worldBounds);
        if (plan.visible && material.opacity() > 0.f)
        {
            const float extent = lodBiasedExtent(lodScreenExtent(view.viewProj, plan.worldBounds, view.cameraPos), lodSettings().bias);
            plan.spanCount = mesh.lodDraws(input.indexOffset, input.indexCount, extent, true, plan.spans);
            const vector3 tint = material.albedoColor();
            MeshOverlayPass& pass = addPass(plan);
            pass.blend = TransparentBlend::Alpha;
            pass.texture = MeshPassTexture::Albedo;
            setColor(pass, tint.x, tint.y, tint.z, material.opacity());
            pass.shader = "transparent";
            pass.spans = MeshPassSpans::SpansNoInvert;
            pass.dissolve = input.dissolve;
            pass.dissolveStyle = input.dissolveStyle;
        }
        return plan;
    }

    plan.route = MeshRoute::Surface;
    plan.ghost = effectObject ? effectObject->ghost() : 0.f;
    plan.solidAmount = input.dissolve;
    plan.solidStyle = input.dissolveStyle;
    ghostSolidClip(input.dissolve, input.dissolveStyle, plan.ghost, plan.solidAmount, plan.solidStyle);
    plan.ghosting = plan.ghost > 1.0e-5f;
    plan.solidGone = plan.solidAmount >= 1.f - 1.0e-5f;

    plan.terrainShader = isTerrainShaderName(material.shader());
    const bool legacyFresnel = fresnelBaseShader(material.shader().c_str()) != nullptr;
    plan.shaderName = surfaceShader(material, view.style, plan.terrainShader);
    plan.alphaTested = shaderAlphaTested(plan.shaderName);
    plan.skinShader = std::strcmp(plan.shaderName, "gbuffer_skin") == 0;
    // Only the Toon shaders bend a face: a Toon material keeps them under every style but
    // Watercolor comic, which draws every surface with its own.
    if (material.faceShade() > 0.f &&
        (std::strcmp(plan.shaderName, "gbuffer_toon") == 0 || std::strcmp(plan.shaderName, "gbuffer_toon_cutout") == 0))
    {
        plan.faceShade = buildFaceShadeBlock(
            meshFaceFrame(mesh, input.indexOffset, input.indexCount), material.faceShade(), material.faceFlat());
        // The face does not shade itself: its shadow-map draw goes, or clips by the mask.
        plan.faceShadow = faceShadowCast(plan.faceShade.v[0][3], material.faceMaskMap() != nullptr);
    }

    plan.worldBounds = drawBounds(mesh, input.world, input.skinPalette, input.skinCount);
    const float extent = lodBiasedExtent(lodScreenExtent(view.viewProj, plan.worldBounds, view.cameraPos), lodSettings().bias);
    plan.spanCount =
        mesh.lodDraws(input.indexOffset, input.indexCount, extent, !plan.terrainShader, plan.spans);
    plan.visible = inView(view, plan.worldBounds);
    if (input.shadowOnly)
    {
        // It is never seen, so its detail changes at once and not by a fade. A fade is a
        // number of each caster's own: the casters between the two levels would each be a
        // draw of their own in every shadow map, where the rest of a mesh's go in together.
        if (plan.spanCount == 2)
        {
            plan.spans[0] = plan.spans[plan.spans[0].fade >= 0.5f ? 1 : 0];
            plan.spans[0].fade = 0.f;
            plan.spans[0].invert = 0.f;
            plan.spans[1] = {};
            plan.spanCount = 1;
        }
        plan.shadowOnly = true;
        plan.visible = false;
        return plan;
    }
    plan.bucket = opaqueBucket(
        plan.alphaTested || material.doubleSided() || plan.solidAmount > 0.f,
        depthPrepassQualifies(plan.worldBounds, view.cameraPos, view.viewProj));
    // A camera inside the box, or right next to it, fails the query against this mesh's own
    // depth and the mesh flickers.
    plan.cameraInside = occlusionCameraTooClose(view.cameraPos, plan.worldBounds);
    plan.occlusionKey = makeOcclusionKey(
        input.motionObject, input.motionSlot, &mesh, input.world, input.indexOffset, input.indexCount);
    plan.requestOcclusion = !plan.worldBounds.empty && !plan.ghosting && !plan.cameraInside;

    // Emissive adds into HDR before bloom. A legacy fresnel shader still tints that add by the
    // view angle. A mesh fresnel effect is its own pass and leaves emissive as the flat glow.
    // Intensity 0 or a black color queues nothing.
    if (!plan.solidGone && material.emissiveIntensity() > 0.f)
    {
        const vector3 e = material.emissiveColor() * material.emissiveIntensity();
        if (anyPositive(e))
        {
            MeshOverlayPass& pass = addPass(plan);
            pass.blend = TransparentBlend::Emissive;
            setColor(pass, e.x, e.y, e.z, 1.f);
            pass.shader = (legacyFresnel && !meshFresnel) ? "fresnel" : "transparent";
            pass.spans = MeshPassSpans::Full;
            pass.dissolve = plan.solidAmount;
            pass.dissolveStyle = plan.solidStyle;
        }
    }

    if (!plan.solidGone && meshFresnel && effectObject->fresnelIntensity() > 0.f)
    {
        const vector3 e = effectObject->fresnelColor() * effectObject->fresnelIntensity();
        if (anyPositive(e))
        {
            MeshOverlayPass& pass = addPass(plan);
            pass.blend = TransparentBlend::Emissive;
            setColor(pass, e.x, e.y, e.z, 1.f);
            pass.shader = "fresnel";
            pass.spans = MeshPassSpans::Full;
            pass.dissolve = plan.solidAmount;
            pass.dissolveStyle = plan.solidStyle;
        }
    }

    // Edge, Sweep, and Noise draw the fringe. Amount 0 and 1 queue nothing. Chunks is 2 and
    // keeps the patches without this pass. A missing dissolve_edge shader skips the fringe.
    const bool drawFringe =
        (input.dissolveStyle >= 0.5f && input.dissolveStyle < 1.5f) || input.dissolveStyle >= 2.5f;
    if (!plan.solidGone && drawFringe && input.dissolve > 0.f && input.dissolve < 1.f)
    {
        const vector3 edge = input.dissolveEdge ? *input.dissolveEdge : vector3{1.f, 1.f, 1.f};
        if (anyPositive(edge))
        {
            MeshOverlayPass& pass = addPass(plan);
            pass.blend = TransparentBlend::Emissive;
            setColor(pass, edge.x, edge.y, edge.z, 1.f);
            pass.shader = "dissolve_edge";
            pass.spans = MeshPassSpans::Spans;
            pass.dissolve = input.dissolve;
            pass.dissolveStyle = input.dissolveStyle;
        }
    }

    // Highlight is its own view rim. Strength 0 or black queues nothing.
    if (!plan.solidGone && input.highlight > 0.f && input.dissolve < 1.f)
    {
        const vector3 base = input.highlightColor ? *input.highlightColor : vector3{1.f, 1.f, 1.f};
        const vector3 tint = base * input.highlight;
        if (anyPositive(tint))
        {
            MeshOverlayPass& pass = addPass(plan);
            pass.blend = TransparentBlend::Emissive;
            setColor(pass, tint.x, tint.y, tint.z, 1.f);
            pass.shader = "highlight";
            pass.spans = MeshPassSpans::Spans;
            pass.dissolve = plan.solidAmount;
            pass.dissolveStyle = plan.solidStyle;
        }
    }

    // Selection outline. The mask keeps the visible silhouette. Black still draws.
    if (!plan.solidGone && input.outline && input.dissolve < 1.f)
    {
        plan.outline = true;
        plan.outlineColor = input.outlineColor ? *input.outlineColor : vector3{1.f, 1.f, 1.f};
    }

    // The ink line of the Soft toon style: the mesh's back faces pushed out past its
    // silhouette, in the albedo darkened (outline_hull.glsl). A material has a line as far
    // as it is drawn as a cel: the scene's line width times its Cel, times its own line
    // width (Material::lineWidth, 1 the scene's, 0 none). Only a closed solid
    // surface has one. A cutout or a double-sided sheet would show the hull through its
    // holes and on its back, and the terrain has no silhouette to draw. Alpha here is
    // the width, in pixels of a picture 1080 lines high: the pass is opaque.
    if (!plan.solidGone && input.dissolve < 1.f && view.style == VisualStyleId::SoftToon && view.softToon &&
        std::strcmp(plan.shaderName, "gbuffer_toon") == 0 && !material.doubleSided())
    {
        const SoftToonSettings toon = sanitizeSoftToon(*view.softToon);
        const float cel = std::min(std::max(material.roughness(), 0.f), 1.f);
        const float width = toon.line * cel * material.lineWidth();
        if (width >= kSoftToonLineMin)
        {
            const vector3 tint = material.albedoColor();
            MeshOverlayPass& pass = addPass(plan);
            pass.blend = TransparentBlend::Alpha;
            pass.texture = MeshPassTexture::Albedo;
            setColor(pass, tint.x * toon.ink.x, tint.y * toon.ink.y, tint.z * toon.ink.z, width);
            pass.shader = "outline_hull";
            pass.spans = MeshPassSpans::SpansNoInvert;
            pass.dissolve = plan.solidAmount;
            pass.dissolveStyle = plan.solidStyle;
        }
    }

    // Ghost shell. The solid already left the g-buffer through the dissolve clip. Alpha is the
    // amount. The shadow keeps the real dissolve.
    if (plan.ghosting && input.dissolve < 1.f)
    {
        const vector3 rim = effectObject->ghostColor();
        MeshOverlayPass& pass = addPass(plan);
        pass.blend = TransparentBlend::Alpha;
        pass.texture = MeshPassTexture::Albedo;
        setColor(pass, rim.x, rim.y, rim.z, plan.ghost);
        pass.shader = "ghost";
        pass.spans = MeshPassSpans::SpansNoInvert;
        pass.dissolve = input.dissolve;
        pass.dissolveStyle = input.dissolveStyle;
    }
    return plan;
}

void runMeshOverlayPasses(
    RenderSystem& renderSystem,
    const MeshDrawPlan& plan,
    const MeshDrawInput& input,
    Texture* white,
    const Matrix4* skinPalette,
    std::uint32_t skinCount)
{
    if (!input.mesh || !input.material)
    {
        return;
    }
    for (int p = 0; p < plan.passCount; ++p)
    {
        const MeshOverlayPass& pass = plan.passes[p];
        Texture* texture = white;
        if (pass.texture == MeshPassTexture::Albedo && input.material->albedo())
        {
            texture = input.material->albedo();
        }
        if (pass.spans == MeshPassSpans::Full)
        {
            renderSystem.drawTransparent(
                *input.mesh,
                texture,
                input.world,
                input.indexOffset,
                input.indexCount,
                pass.blend,
                pass.color,
                pass.shader,
                skinPalette,
                skinCount,
                false,
                pass.dissolve,
                pass.dissolveStyle);
            continue;
        }
        for (int span = 0; span < plan.spanCount; ++span)
        {
            const MeshLodDraw& lod = plan.spans[span];
            if (lod.indexCount == 0 || (pass.spans == MeshPassSpans::SpansNoInvert && lod.invert))
            {
                continue;
            }
            renderSystem.drawTransparent(
                *input.mesh,
                texture,
                input.world,
                lod.indexOffset,
                lod.indexCount,
                pass.blend,
                pass.color,
                pass.shader,
                skinPalette,
                skinCount,
                false,
                pass.dissolve,
                pass.dissolveStyle);
        }
    }
}

} // namespace mh
