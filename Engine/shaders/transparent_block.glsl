// The Vulkan transparent push block, as one std140 uniform. Offsets match
// TransparentPush: mvp 0, model 64, color 128, invResolution 144, time 152,
// multiply 156, camera 160, dissolve 176, fx color 192, ops 208, 224, 240.
layout(std140, set = 0, binding = 0) uniform TransparentBlock
{
    mat4 mvp;
    mat4 model;
    vec4 color;
    vec2 invResolution;
    vec2 pad;
    vec4 camera;
    float dissolve;
    float dissolveStyle;
    float sweepMinY;
    float sweepHeight;
    vec4 fxColor;
    vec4 fx0;
    vec4 fx1;
    vec4 fx2;
    // After the push block's 256 bytes: the scene's fog (Fog.h, fog.glsl), and in x how
    // this draw blends into what is behind it (Render/FogBlend.h). y and z: the LOD fade and
    // invert of the span a per-span pass draws (lod_dither.glsl), 0 for every other draw.
    vec4 fog[19];
    vec4 fogBlend;
    // The way back from a depth to the world (world_from_depth.glsl), for the soft particles.
    mat4 invViewProj;
} u;
#define MH_FOG(i) u.fog[i]
// The fog's own picture (fog.glsl, mhFogLit), read by the texel, so with no sampler. Only
// the shaders that fog a draw read it, and only their pipelines have the binding.
#extension GL_EXT_samplerless_texture_functions : require
layout(set = 0, binding = 6) uniform texture2D uFogShade;
#define MH_FOG_SHADE_TEXTURE uFogShade
// The lit picture these draws go onto runs its rows the other way from that picture's.
#define MH_FOG_SHADE_FLIP_Y
#define MH_FOG_BLEND int(u.fogBlend.x + 0.5)
