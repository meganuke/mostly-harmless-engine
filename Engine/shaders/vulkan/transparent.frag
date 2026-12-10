#version 450
#extension GL_GOOGLE_include_directive : require
#include "dissolve.glsl"

layout(location = 0) in vec2 vTexCoord;
layout(location = 1) in vec4 vColor;
layout(location = 2) in vec3 vObjectPos;
layout(location = 0) out vec4 fragColor;

#include "fog_frame_vulkan.glsl"
layout(location = 3) in vec3 vFogPos;
#include "fog.glsl"

layout(set = 1, binding = 0) uniform sampler2D uAlbedo;

layout(push_constant) uniform PushConstants
{
    layout(offset = 176) float dissolve;
    layout(offset = 180) float dissolveStyle;
    layout(offset = 184) float sweepMinY;
    layout(offset = 188) float sweepHeight;
} u;

void mhForwardMain()
{
    mhDissolveClip(vObjectPos, u.dissolve, u.dissolveStyle, u.sweepMinY, u.sweepHeight);
    vec4 texel = texture(uAlbedo, vTexCoord);
    float alpha = texel.a * vColor.a;
    fragColor = vec4(texel.rgb * vColor.rgb * alpha, alpha);
}

void main()
{
    mhForwardMain();
    fragColor = mhFogForward(fragColor, vFogPos, MH_FOG_BLEND);
}
