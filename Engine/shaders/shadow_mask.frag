#version 400 core
#include "normal_pack.glsl"
#include "world_from_depth.glsl"

#include "light_block.glsl"
#define MAX_SHADOW_LIGHTS 16

in vec2 vUv;
uniform sampler2D uDepth;
uniform sampler2D uNormal;
uniform mat4 uInvViewProj;
uniform int uShadowMaskIndex;

#include "shadow_atlas_gl.glsl"
// The atlas as plain depth: this pass searches it for the sun's occluders.
// The sun's angular size: the tangent of its radius (LightData::angularDiameterDegrees).
#define MH_SHADOW_SUN_SPREAD uLightSpot[uShadowMaskIndex].w
#define MH_SHADOW_PCSS
uniform sampler2D uShadowAtlasDepth;
#include "directional_cascade.glsl"

out vec4 fragColor;

void main()
{
    if (uShadowMaskIndex < 0)
    {
        fragColor = vec4(1.0, 0.0, 0.0, 1.0);
        return;
    }
    float depth = texture(uDepth, vUv).r;
    if (isSkyDepth(depth))
    {
        fragColor = vec4(1.0, 0.0, 0.0, 1.0);
        return;
    }

    int index = uShadowMaskIndex;
    vec3 N = unpackNormal(texture(uNormal, vUv));
    vec3 worldPos = mhWorldFromDepthGl(vUv, depth, uInvViewProj);
    vec3 L = normalize(-uLightDirRange[index].xyz);
    int slot = int(uLightShadow[index].w);
    float lit = 1.0;
    if (slot >= 0)
    {
        lit = directionalCascadeShadow(
            slot * 6, uLightShadow[index].x, uLightShadow[index].z, worldPos, N, L, false);
    }
    fragColor = vec4(lit, 0.0, 0.0, 1.0);
}
