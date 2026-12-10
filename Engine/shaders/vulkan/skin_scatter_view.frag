#version 450
#extension GL_GOOGLE_include_directive : require
// WebGPU's skin scatter (skinScatterPass): skin_scatter.glsl as skin_scatter.frag, added onto
// the lit picture right after the Disney light. The desktop keeps it to the skin with a stencil
// bit; WebGPU's G-buffer has no stencil, so a skin mesh writes 1 into the green of the depth
// colour (gbuffer_cube.frag, style mode 3) and every other pixel is discarded here. The depth
// colour runs its rows top first, as the G-buffer does; the lit picture (the HDR) the other way,
// read through MH_LIT_UV.

layout(location = 0) in vec2 vUv;
layout(location = 0) out vec4 fragColor;

layout(set = 0, binding = 0) uniform sampler2D uDepth;
layout(set = 0, binding = 1) uniform sampler2D uLit;

#define MH_LIT_UV(uv) vec2((uv).x, 1.0 - (uv).y)
#include "skin_scatter.glsl"

void main()
{
    // The G-buffer pixel of this lit pixel, as the light pass reads it.
    vec2 gUv = vec2(vUv.x, 1.0 - vUv.y);
    if (textureLod(uDepth, gUv, 0.0).g < 0.5)
    {
        discard;
    }
    fragColor = vec4(skinScatter(gUv), 0.0);
}
