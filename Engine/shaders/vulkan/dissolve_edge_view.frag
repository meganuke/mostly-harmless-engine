#version 450
#extension GL_GOOGLE_include_directive : require
#include "dissolve.glsl"
#include "transparent_block.glsl"

layout(location = 2) in vec3 vWorldPos;
layout(location = 3) in vec3 vObjectPos;
layout(location = 0) out vec4 fragColor;

#include "fog.glsl"
#include "lod_dither.glsl"

void mhForwardMain()
{
    lodDither(u.fogBlend.y, u.fogBlend.z);
    if (!mhDissolveEdge(vObjectPos, u.dissolve, u.dissolveStyle, u.sweepMinY, u.sweepHeight))
    {
        discard;
    }
    fragColor = vec4(u.color.rgb, 1.0);
}

void main()
{
    mhForwardMain();
    fragColor = mhFogForward(fragColor, vWorldPos, MH_FOG_BLEND);
}
