#version 450
#extension GL_GOOGLE_include_directive : require
// The ink line of the Soft toon style: the albedo of the surface under it, darkened, so
// the line on skin is brown and the line on blue cloth is dark blue. No light reaches it.
#include "dissolve.glsl"

layout(location = 0) in vec2 vTexCoord;
layout(location = 1) in vec3 vObjectPos;
layout(location = 2) in vec3 vTint;
layout(location = 0) out vec4 fragColor;

#include "fog_frame_vulkan.glsl"
layout(location = 3) in vec3 vFogPos;
#include "fog.glsl"

layout(set = 1, binding = 0) uniform sampler2D uAlbedo;

layout(push_constant) uniform PushConstants
{
    // rgb: the ink colour times the material's tint. a: the width of the line, for the vertex stage.
    layout(offset = 128) vec4 color;
    layout(offset = 176) float dissolve;
    layout(offset = 180) float dissolveStyle;
    layout(offset = 184) float sweepMinY;
    layout(offset = 188) float sweepHeight;
} u;

void mhForwardMain()
{
    mhDissolveClip(vObjectPos, u.dissolve, u.dissolveStyle, u.sweepMinY, u.sweepHeight);
    fragColor = vec4(texture(uAlbedo, vTexCoord).rgb * u.color.rgb * vTint, 1.0);
}

void main()
{
    mhForwardMain();
    fragColor = mhFogForward(fragColor, vFogPos, MH_FOG_BLEND);
}
