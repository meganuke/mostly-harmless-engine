#version 450
#extension GL_GOOGLE_include_directive : require

layout(set = 0, binding = 0) uniform sampler2D uHdr;
layout(set = 1, binding = 2) uniform sampler2D uDepth;
layout(set = 2, binding = 0) uniform sampler2D uPrevious;

layout(push_constant) uniform ExposureFlags
{
    vec4 flags;
} uFlags;

layout(location = 0) out vec4 fragColor;

#include "exposure_meter.glsl"

void main()
{
    if (uFlags.flags.x < 0.5)
    {
        fragColor = vec4(1.0, 0.0, 0.0, 1.0);
        return;
    }
    vec2 metered = diffuseExposure(uHdr, uDepth, taggedHistory(uPrevious, 0.25));
    DiffuseBalance balance = diffuseBalance(uHdr, uDepth, taggedHistory(uPrevious, 0.5).rgb, taggedHistory(uPrevious, 0.75).rgb);
    int slot = int(gl_FragCoord.x);
    if (slot <= 0)
    {
        fragColor = vec4(metered, 0.0, 0.25);
    }
    else if (slot == 1)
    {
        fragColor = vec4(balance.gains, 0.5);
    }
    else
    {
        fragColor = vec4(balance.colorBaseline, 0.75);
    }
}
