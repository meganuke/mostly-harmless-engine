#version 450
#extension GL_GOOGLE_include_directive : require
// WebGPU's indirect light, one bounce a pass at half size (indirectPass): indirect_gi.glsl as
// indirect_trace.frag. It writes its rows top first, as the G-buffer runs and as the previous
// bounce it reads (uHistory) was written. The lit picture (the HDR) runs the other way and is
// read through MH_LIT_UV; so does the bent normal, which the screen masks pass draws as the
// light pass draws (MH_BENT_UV).

layout(location = 0) in vec2 vUv;
layout(location = 0) out vec4 fragColor;

layout(std140, set = 0, binding = 0) uniform TraceBlock
{
    // The inverse of the vulkanClip view-projection, as the light pass has it.
    mat4 invViewProj;
    // x: 1 to add the previous bounce, y: 1 when the albedo alpha is metallic, z: the reach.
    vec4 params;
} u;

layout(set = 0, binding = 1) uniform sampler2D uAlbedo;
layout(set = 0, binding = 2) uniform sampler2D uNormal;
layout(set = 0, binding = 3) uniform sampler2D uDepth;
// The bent normal of the screen occlusion pass under GTAO (screen_masks_view.frag), else 0.
layout(set = 0, binding = 4) uniform sampler2D uBentNormal;
layout(set = 0, binding = 5) uniform sampler2D uLit;
layout(set = 0, binding = 6) uniform sampler2D uHistory;

#define MH_LIT_UV(uv) vec2((uv).x, 1.0 - (uv).y)
#define MH_BENT_UV(uv) vec2((uv).x, 1.0 - (uv).y)
#include "normal_pack.glsl"
#include "indirect_gi.glsl"

void main()
{
    float depth = textureLod(uDepth, vUv, 0.0).r;
    if (depth <= 0.0001)
    {
        fragColor = vec4(0.0);
        return;
    }
    vec3 gathered = indirectGather(vUv, u.invViewProj, u.params.x, u.params.y, u.params.z, 1);
    fragColor = vec4(gathered, depth);
}
