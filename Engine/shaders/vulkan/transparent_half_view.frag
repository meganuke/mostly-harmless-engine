#version 450
#extension GL_GOOGLE_include_directive : require
// WebGPU's plain transparent quad at half resolution, as transparent_half.frag, on the sprite
// vertex stage (sprite_fx_view.vert), faded by how far behind the scene's 2x2 depths it is
// (half_view.glsl). The albedo is sampled before the coverage test, which may discard.

layout(location = 0) in vec2 vTexCoord;
layout(location = 1) in vec4 vColor;
layout(location = 0) out vec4 fragColor;

#include "transparent_block.glsl"
layout(location = 2) in vec3 vFogPos;
// This pass is drawn at half size, as the fog's own picture is (fog.glsl).
#define MH_FOG_SHADE_SCALE 1.0
#include "fog.glsl"

layout(set = 1, binding = 0) uniform sampler2D uAlbedo;
#include "half_view.glsl"

void mhForwardMain()
{
    vec4 texel = texture(uAlbedo, vTexCoord);
    float cover = halfCoverage();
    float alpha = texel.a * vColor.a * cover;
    fragColor = vec4(texel.rgb * vColor.rgb * alpha, alpha);
}

void main()
{
    mhForwardMain();
    fragColor = mhFogForward(fragColor, vFogPos, MH_FOG_BLEND);
}
