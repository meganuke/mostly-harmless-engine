#version 450
#extension GL_GOOGLE_include_directive : require
// The ink line of the Soft toon style for WebGPU: the albedo of the surface under it,
// darkened, as in outline_hull.frag. No light reaches it.
#include "dissolve.glsl"
#include "transparent_block.glsl"

layout(location = 0) in vec2 vTexCoord;
layout(location = 1) in vec3 vObjectPos;
layout(location = 2) in vec3 vTint;
layout(location = 0) out vec4 fragColor;

layout(location = 3) in vec3 vFogPos;
#include "fog.glsl"

layout(set = 1, binding = 0) uniform sampler2D uAlbedo;

void mhForwardMain()
{
    // The sample comes before the clip: WGSL wants it in uniform control flow.
    vec3 albedo = texture(uAlbedo, vTexCoord).rgb;
    mhDissolveClip(vObjectPos, u.dissolve, u.dissolveStyle, u.sweepMinY, u.sweepHeight);
    fragColor = vec4(albedo * u.color.rgb * vTint, 1.0);
}

void main()
{
    mhForwardMain();
    fragColor = mhFogForward(fragColor, vFogPos, MH_FOG_BLEND);
}
