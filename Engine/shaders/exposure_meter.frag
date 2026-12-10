#version 330 core

uniform sampler2D uHdr;
uniform sampler2D uDepth;
uniform sampler2D uPrevious;
uniform float uMeter;

out vec4 fragColor;

#include "exposure_meter.glsl"

void main()
{
    if (uMeter < 0.5)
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
