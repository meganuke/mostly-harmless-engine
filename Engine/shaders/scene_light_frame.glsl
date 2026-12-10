// WebGPU scene lights. MAX_LIGHTS matches kMaxLights in Light.h. Same std140 prefix as the
// Vulkan frame block, and the shadows the desktop's: every map of the frame is a tile of one
// depth image, the shadow atlas (Render/ShadowAtlas.h, shadowPass), read through
// directional_cascade.glsl, cube_shadow.glsl and sky_visibility.glsl with a compare sampler,
// so each tap is the weighted compare of four texels.

#extension GL_EXT_samplerless_texture_functions : require

const int MAX_LIGHTS = 512;

layout(std140, set = 0, binding = 0) uniform Frame
{
    vec4 viewPos;
    vec4 lightCount;
    vec4 ambient;
    vec4 background;
    mat4 invViewProj;
    vec4 lightPosType[MAX_LIGHTS];
    vec4 lightColorIntensity[MAX_LIGHTS];
    vec4 lightDirRange[MAX_LIGHTS];
    vec4 lightSpot[MAX_LIGHTS];
    vec4 lightShadow[MAX_LIGHTS];
    // The matrix and the tile of each map of the atlas, slot * 6 + face, as the Vulkan frame
    // block's: the tile's xy corner and zw size in atlas uv, zw 0 for a map with no tile.
    mat4 shadowMatrix[96];
    vec4 shadowTile[96];
    // x: the number of the frame that turns the shadow filter under TAA, 0 without it.
    vec4 shadowParams;
    // The scene sky (Sky.h, sky.glsl).
    vec4 sky[20];
    // The scene's settings for the style in use: Soft toon (SoftToon.h, soft_toon.glsl) or
    // Watercolor comic (Watercolor.h, watercolor.glsl).
    vec4 style[4];
    // The scene's fog (Fog.h, fog.glsl).
    vec4 fog[19];
} uFrame;
#define MH_STYLE(i) uFrame.style[i]
#define MH_FOG(i) uFrame.fog[i]
#define MH_SHADOW_MATRIX(i) uFrame.shadowMatrix[i]
#define MH_SHADOW_TILE(i) uFrame.shadowTile[i]
#define MH_SHADOW_PHASE uFrame.shadowParams.x
#include "fog.glsl"

// The lighting passes include world_from_depth.glsl first. The fog passes do not unproject,
// so they get the sky functions without the background lookup.
#define MH_SKY(i) uFrame.sky[i]
#ifndef MH_SCENE_FRAME_SEPARATE
#define MH_SKY_WORLD(uv, depth) mhWorldFromDepthVk(uv, depth, uFrame.invViewProj)
// The sky's picture (SkyImage.h): a 1x1 cube when the sky has none. A texture and a sampler
// of their own, after every other binding.
layout(set = 0, binding = 8) uniform textureCube uSkyCubeTexture;
layout(set = 0, binding = 9) uniform sampler uSkyCubeSampler;
#define MH_SKY_CUBE samplerCube(uSkyCubeTexture, uSkyCubeSampler)
#endif
#include "sky.glsl"

#ifndef MH_SCENE_FRAME_SEPARATE
layout(set = 0, binding = 1) uniform sampler2D uAlbedo;
layout(set = 0, binding = 2) uniform sampler2D uNormal;
layout(set = 0, binding = 3) uniform sampler2D uDepth;
// The shadow atlas (a Depth32Float texture) and its compare sampler, objects of their own.
layout(set = 0, binding = 4) uniform texture2D uShadowAtlasTexture;
layout(set = 0, binding = 6) uniform samplerShadow uShadowCompare;
// The clustered light grid (LightClusters.h) as a texture, 1024 words per row. A texture-only
// binding: texelFetch needs no sampler.
layout(set = 0, binding = 5) uniform utexture2D uLightClusters;
#define MH_CLUSTER_WORD(index) texelFetch(uLightClusters, ivec2((index) % 1024, (index) / 1024), 0).r
#include "light_clusters.glsl"
#define MH_SCENE_DEPTH uDepth
// The screen masks of this pixel (screen_masks_view.frag): red the ambient occlusion and
// cavity, green the sun's contact shadow, 1 where off. Drawn by a full-screen pass of the
// same size, so the pixel is the same.
layout(set = 0, binding = 10) uniform texture2D uScreenMasks;
vec2 mhScreenMasks()
{
    return texelFetch(uScreenMasks, ivec2(gl_FragCoord.xy), 0).rg;
}
#else
// Separate texture and sampler objects keep their bindings exactly through the WGSL compile
// (combined samplers are renumbered by use): the depth colour, the shadow atlas, one nearest
// sampler, and the atlas's compare sampler after what the passes that include this declare.
layout(set = 0, binding = 1) uniform texture2D uSceneDepth;
layout(set = 0, binding = 2) uniform texture2D uShadowAtlasTexture;
layout(set = 0, binding = 3) uniform sampler uSceneNearest;
layout(set = 0, binding = 10) uniform samplerShadow uShadowCompare;
#define MH_SCENE_DEPTH sampler2D(uSceneDepth, uSceneNearest)
#endif

// The desktop's shadow functions over the atlas. A compare reads level 0 explicitly (WGSL
// allows an implicit-level compare only in uniform control flow), and the PCSS search loads
// the stored depth from the same texture.
#define uShadowAtlas sampler2DShadow(uShadowAtlasTexture, uShadowCompare)
#define MH_SHADOW_COMPARE(uv, depth) textureLod(uShadowAtlas, vec3((uv), (depth)), 0.0)
#define MH_SHADOW_DEPTH(uv) texelFetch(uShadowAtlasTexture, ivec2((uv) * vec2(textureSize(uShadowAtlasTexture, 0))), 0).r
// The PCSS is the sun's alone, as on the desktop, where only the pass of its mask has it.
bool mhSunPenumbra = false;
#define MH_SHADOW_PCSS_ON mhSunPenumbra
#define MH_SHADOW_PCSS
// The sun's angular size: the tangent of its radius (LightData::angularDiameterDegrees).
#define MH_SHADOW_SUN_SPREAD uFrame.lightSpot[int(uFrame.lightCount.z)].w
#include "directional_cascade.glsl"
#include "cube_shadow.glsl"
#define MH_SKY_VULKAN_DEPTH true
#include "sky_visibility.glsl"

// Set by mhPrepareCascades for the shadow lookups.
vec3 mhShadowWorldPos = vec3(0.0);

// Where this pixel's shadows are read. The lighting shaders call it once before any light.
void mhPrepareCascades(vec3 worldPos)
{
    mhShadowWorldPos = worldPos;
}

#ifndef MH_SCENE_FRAME_SEPARATE
// The scene's fog over what a lighting pass wrote for this pixel, the background too. The
// lighting shaders call it last: here the light is one pass, so the fog is not a pass of
// its own as on OpenGL and Vulkan (distance_fog.frag). The depth is read at level 0, with
// no derivatives, so this may follow any return of the shader's own work.
vec3 mhSceneFog(vec2 uv, vec3 color)
{
    if (!mhFogOn())
    {
        return color;
    }
    vec2 gUv = vec2(uv.x, 1.0 - uv.y);
    float depth = textureLod(uDepth, gUv, 0.0).r;
    bool background = isSkyDepth(depth);
    vec3 worldPos;
    if (background)
    {
        vec3 ray = mhWorldFromDepthVk(gUv, 0.25, uFrame.invViewProj) - mhWorldFromDepthVk(gUv, 0.75, uFrame.invViewProj);
        float len = length(ray);
        worldPos = MH_FOG(3).xyz + (len > 0.000001 ? ray / len : MH_FOG(4).xyz);
    }
    else
    {
        worldPos = mhWorldFromDepthVk(gUv, depth, uFrame.invViewProj);
    }
    return mhFogApply(color, worldPos, background);
}
#endif

// How much of the sky a surface sees, 0..1, as the desktop's (sky_visibility.glsl): the sky
// occluder's map, the scene seen from above over 256 m, a tile of the atlas.
float mhSkyOccluderVisibility(vec3 worldPos, vec3 N)
{
    return mhSkyVisibility(worldPos, N);
}

// One light's shadow at this pixel, as the desktop's lightShadow (light_shadow_vulkan.glsl):
// the three cascades of a directional light, the six faces of a point light, the map of a
// spot. uFrame.lightShadow[i].w is the light's slot, its maps slot * 6 + face, or -1. The
// sun, the light of the desktop's screen mask, has the PCSS and the contact shadow (the
// screen masks' green).
float mhSceneShadow(int index, vec3 N, vec3 L)
{
    float slot = uFrame.lightShadow[index].w;
    if (slot < -10000.0)
    {
        return 0.0;
    }
    float strength = clamp(uFrame.lightShadow[index].y, 0.0, 1.0);
    if (uFrame.lightSpot[index].z < 0.5 || slot < 0.0 || strength <= 0.0)
    {
        return 1.0;
    }
    int base = int(slot + 0.5) * 6;
    int type = int(uFrame.lightPosType[index].w);
    float soft = uFrame.lightShadow[index].x;
    float quality = uFrame.lightShadow[index].z;
    float lit = 1.0;
    if (type == 1)
    {
        bool sun = index == int(uFrame.lightCount.z);
#ifndef MH_SCENE_FRAME_SEPARATE
        mhSunPenumbra = sun;
#endif
        lit = directionalCascadeShadow(base, soft, quality, mhShadowWorldPos, N, L, true);
        mhSunPenumbra = false;
#ifndef MH_SCENE_FRAME_SEPARATE
        if (sun)
        {
            lit *= mhScreenMasks().g;
        }
#endif
    }
    else if (type == 0)
    {
        lit = mhCubeShadow(
            mhShadowWorldPos,
            N,
            L,
            uFrame.lightPosType[index].xyz,
            uFrame.lightDirRange[index].w,
            soft,
            quality,
            base);
    }
    else
    {
        lit = spotProjectiveShadow(MH_SHADOW_MATRIX(base), MH_SHADOW_TILE(base), soft, quality, mhShadowWorldPos, N, L, true);
    }
    return mix(1.0, lit, strength);
}
