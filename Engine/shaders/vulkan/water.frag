#version 450
#extension GL_GOOGLE_include_directive : require

#include "gt_tonemap.glsl"
#include "dissolve.glsl"
#include "water_surface.glsl"

layout(origin_upper_left) in vec4 gl_FragCoord;

layout(location = 0) in vec3 vNormal;
layout(location = 1) in vec3 vWorldPos;
layout(location = 2) in vec3 vObjectPos;
layout(location = 0) out vec4 fragColor;

#include "fog_frame_vulkan.glsl"
#include "fog.glsl"

layout(set = 1, binding = 1) uniform sampler2D uScene;

layout(push_constant) uniform PushConstants
{
    layout(offset = 128) vec4 color;
    layout(offset = 144) vec2 invResolution;
    layout(offset = 152) float time;
    layout(offset = 160) vec4 camera;
    layout(offset = 176) float dissolve;
    layout(offset = 180) float dissolveStyle;
    layout(offset = 184) float sweepMinY;
    layout(offset = 188) float sweepHeight;
} u;

void mhForwardMain()
{
    mhDissolveClip(vObjectPos, u.dissolve, u.dissolveStyle, u.sweepMinY, u.sweepHeight);
    vec2 fragUv = gl_FragCoord.xy * u.invResolution;
    vec2 uv = mhWaterUv(vObjectPos, fragUv, u.time, -1.0);
    vec3 sceneColor = texture(uScene, uv).rgb;
    vec3 rgb = mhWaterColor(vNormal, vWorldPos, vObjectPos, u.color.rgb, u.camera.xyz, sceneColor, u.time);
    fragColor = vec4(rgb, 1.0);
}

void main()
{
    mhForwardMain();
    fragColor = mhFogForward(fragColor, vWorldPos, MH_FOG_BLEND);
}
