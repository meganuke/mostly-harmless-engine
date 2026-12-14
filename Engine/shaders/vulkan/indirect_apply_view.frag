#version 450
#extension GL_GOOGLE_include_directive : require
// WebGPU's indirect light onto the lit picture (indirectPass), as indirect_apply.frag: the last
// bounce's irradiance times the albedo and the diffuse weight, added. The irradiance and the
// G-buffer run their rows top first; the lit picture the other way, as the light pass writes it.

layout(location = 0) in vec2 vUv;
layout(location = 0) out vec4 fragColor;

// The trace's block (indirect_trace_view.frag): params.y is 1 when the albedo alpha is metallic.
layout(std140, set = 0, binding = 0) uniform TraceBlock
{
    mat4 invViewProj;
    vec4 params;
} u;

layout(set = 0, binding = 1) uniform sampler2D uAlbedo;
layout(set = 0, binding = 2) uniform sampler2D uDepth;
layout(set = 0, binding = 3) uniform sampler2D uIrradiance;

#include "indirect_filter.glsl"

void main()
{
    vec2 gUv = vec2(vUv.x, 1.0 - vUv.y);
    float depth = textureLod(uDepth, gUv, 0.0).r;
    if (depth <= 0.0001)
    {
        fragColor = vec4(0.0);
        return;
    }
    vec4 albedo = textureLod(uAlbedo, gUv, 0.0);
    vec3 irradiance = indirectFiltered(gUv, depth);
    float weight = 1.0;
    if (u.params.y > 0.5)
    {
        weight = 1.0 - clamp(albedo.a, 0.0, 1.0);
    }
    fragColor = vec4(albedo.rgb * weight * irradiance, 0.0);
}
