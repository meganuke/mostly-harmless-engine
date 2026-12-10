#version 450
#extension GL_GOOGLE_include_directive : require
#include "dissolve.glsl"
#include "transparent_block.glsl"

layout(location = 1) in vec3 vNormal;
layout(location = 2) in vec3 vWorldPos;
layout(location = 3) in vec3 vObjectPos;
layout(location = 0) out vec4 fragColor;

#include "fog.glsl"
#include "lod_dither.glsl"

// The view rim of fresnel.frag and highlight.frag, which are the same picture.
void mhForwardMain()
{
    lodDither(u.fogBlend.y, u.fogBlend.z);
    mhDissolveClip(vObjectPos, u.dissolve, u.dissolveStyle, u.sweepMinY, u.sweepHeight);
    vec3 toCamera = u.camera.xyz - vWorldPos;
    float viewLen2 = dot(toCamera, toCamera);
    vec3 view = viewLen2 > 1.0e-8 ? toCamera * inversesqrt(viewLen2) : vec3(0.0, 0.0, 1.0);
    float facing = clamp(dot(normalize(vNormal), view), 0.0, 1.0);
    float rim = pow(1.0 - facing, 5.0);
    fragColor = vec4(u.color.rgb * rim, 1.0);
}

void main()
{
    mhForwardMain();
    fragColor = mhFogForward(fragColor, vWorldPos, MH_FOG_BLEND);
}
