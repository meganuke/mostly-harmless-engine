#version 450
#extension GL_GOOGLE_include_directive : require

#include "gt_tonemap.glsl"
#include "sprite_fx.glsl"
#include "transparent_block.glsl"

layout(location = 0) in vec2 vTexCoord;
layout(location = 1) in vec4 vColor;
layout(location = 0) out vec4 fragColor;

layout(location = 2) in vec3 vFogPos;
#include "fog.glsl"

layout(set = 1, binding = 0) uniform sampler2D uAlbedo;

void mhForwardMain()
{
    vec4 albedo = spriteFxApply(uAlbedo, vTexCoord, vColor, u.fxColor, u.fx0, u.fx1, u.fx2, u.pad.x);
    if (u.pad.y > 0.5)
    {
        vec3 factor = mix(vec3(1.0), clamp(albedo.rgb, 0.0, 1.0), clamp(albedo.a, 0.0, 1.0));
        fragColor = vec4(factor, 1.0);
        return;
    }
    vec3 rgb = gtTonemapInverse(max(albedo.rgb, vec3(0.0)));
    float alpha = clamp(albedo.a, 0.0, 1.0);
    fragColor = vec4(rgb * alpha, alpha);
}

void main()
{
    mhForwardMain();
    fragColor = mhFogForward(fragColor, vFogPos, MH_FOG_BLEND);
}
