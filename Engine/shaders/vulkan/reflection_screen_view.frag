#version 450
#extension GL_GOOGLE_include_directive : require
// WebGPU's screen reflection (reflectionPass): reflection_trace.glsl as reflection_screen.frag,
// added onto the lit picture after the indirect light. It reads the light pass's frame block
// (scene_light_frame.glsl), its sky picture and its cascade array, so the sky fallback it takes
// out where a ray hits is the one the Disney light pass put in, the sky occluder included. The
// G-buffer runs its rows top first, the lit picture the other way (MH_LIT_UV).
//
// Texture and sampler objects of their own keep their bindings through the WGSL compile:
// 0 the frame block, 1 the depth colour, 2 the cascade array, 3 a nearest sampler (the scene
// frame's), 4 the sky cube, 5 its sampler, 6 the albedo, 7 the normal, 8 the lit picture,
// 9 the view-projection.
#include "normal_pack.glsl"
#include "world_from_depth.glsl"

layout(set = 0, binding = 4) uniform textureCube uReflectSkyCube;
layout(set = 0, binding = 5) uniform sampler uReflectSkySampler;
#define MH_SKY_CUBE samplerCube(uReflectSkyCube, uReflectSkySampler)
#define MH_SCENE_FRAME_SEPARATE
#include "scene_light_frame.glsl"

layout(location = 0) in vec2 vUv;
layout(location = 0) out vec4 fragColor;

layout(set = 0, binding = 6) uniform texture2D uReflectAlbedo;
layout(set = 0, binding = 7) uniform texture2D uReflectNormal;
layout(set = 0, binding = 8) uniform texture2D uReflectLit;
layout(std140, set = 0, binding = 9) uniform ReflectBlock
{
    // The vulkanClip view-projection, the inverse of the frame block's.
    mat4 viewProj;
} uReflect;

// The names reflection_trace.glsl reads.
#define uDepth MH_SCENE_DEPTH
#define uAlbedo sampler2D(uReflectAlbedo, uSceneNearest)
#define uNormal sampler2D(uReflectNormal, uSceneNearest)
#define uLit sampler2D(uReflectLit, uSceneNearest)
#define MH_LIT_UV(uv) vec2((uv).x, 1.0 - (uv).y)
#define MH_REFLECT_SKY_VISIBILITY(worldPos, N) mhSkyOccluderVisibility(worldPos, N)
#include "reflection_fallback.glsl"
#include "reflection_trace.glsl"

void main()
{
    // The G-buffer pixel of this lit pixel, as the light pass reads it.
    vec2 gUv = vec2(vUv.x, 1.0 - vUv.y);
    fragColor = vec4(screenReflection(gUv, uFrame.invViewProj, uReflect.viewProj, uFrame.viewPos.xyz, 1), 0.0);
}
