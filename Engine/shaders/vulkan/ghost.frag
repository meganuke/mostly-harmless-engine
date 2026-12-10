#version 450
#extension GL_GOOGLE_include_directive : require
#include "dissolve.glsl"

layout(location = 0) in vec2 vTexCoord;
layout(location = 1) in vec3 vNormal;
layout(location = 2) in vec3 vWorldPos;
layout(location = 3) in vec3 vObjectPos;
layout(location = 0) out vec4 fragColor;

#include "fog_frame_vulkan.glsl"
#include "fog.glsl"

layout(set = 1, binding = 0) uniform sampler2D uAlbedo;

layout(push_constant) uniform PushConstants
{
    layout(offset = 128) vec4 color;
    layout(offset = 160) vec4 camera;
    layout(offset = 176) float dissolve;
    layout(offset = 180) float dissolveStyle;
    layout(offset = 184) float sweepMinY;
    layout(offset = 188) float sweepHeight;
} u;

void mhForwardMain()
{
    mhDissolveClip(vObjectPos, u.dissolve, u.dissolveStyle, u.sweepMinY, u.sweepHeight);
    vec3 toCamera = u.camera.xyz - vWorldPos;
    float viewLen2 = dot(toCamera, toCamera);
    vec3 view = viewLen2 > 1.0e-8 ? toCamera * inversesqrt(viewLen2) : vec3(0.0, 0.0, 1.0);
    float facing = clamp(abs(dot(normalize(vNormal), view)), 0.0, 1.0);
    float rim = pow(1.0 - facing, 4.0);
    vec3 albedo = texture(uAlbedo, vTexCoord).rgb;
    float alpha = u.color.a * mix(0.10, 1.0, rim);
    vec3 rgb = mix(albedo, u.color.rgb, rim);
    fragColor = vec4(rgb * alpha, alpha);
}

void main()
{
    mhForwardMain();
    fragColor = mhFogForward(fragColor, vWorldPos, MH_FOG_BLEND);
}
