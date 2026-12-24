#version 450
#extension GL_GOOGLE_include_directive : require

layout(origin_upper_left) in vec4 gl_FragCoord;

layout(location = 0) in vec2 vTexCoord;
layout(location = 1) in vec4 vColor;
layout(location = 0) out vec4 fragColor;

// This pass is drawn at half size, as the fog's own picture is (fog.glsl).
#define MH_FOG_SHADE_SCALE 1.0
#include "fog_frame_vulkan.glsl"
layout(location = 2) in vec3 vFogPos;
#include "fog.glsl"

layout(set = 1, binding = 0) uniform sampler2D uAlbedo;
layout(set = 1, binding = 2) uniform sampler2D uMinMax;
#include "half_coverage.glsl"

void mhForwardMain()
{
    float cover = halfCoverage();
    vec4 texel = texture(uAlbedo, vTexCoord);
    float alpha = texel.a * vColor.a * cover;
    fragColor = vec4(texel.rgb * vColor.rgb * alpha, alpha);
}

void main()
{
    mhForwardMain();
    fragColor = mhFogForward(fragColor, vFogPos, MH_FOG_BLEND);
}
