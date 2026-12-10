#version 400 core
#include "world_from_depth.glsl"

// Reactive fog layer. The column pass already worked out, for each spot of the fog floor, how
// high the fog stands, the light reaching it and an opacity factor. A layer is covered where
// it lies below that height; lower layers sit in the fog's own shade. It fades softly where it
// meets the ground, props and characters.

in vec3 vWorld;
in vec2 vField;
in float vLayer;

uniform sampler2D uColumnLight;
uniform sampler2D uColumnOpacity;
uniform sampler2D uDepth;
uniform mat4 uInvViewProj;
uniform vec3 uViewPos;
uniform vec2 uInvResolution;
uniform float uFogHeight;
uniform float uLayerAlpha;
uniform vec3 uColor;
uniform vec3 uAmbient;

out vec4 fragColor;

void main()
{
    float opacity = texture(uColumnOpacity, vField).r;
    vec4 column = texture(uColumnLight, vField);
    float fill = column.a;
    // Covered below the fog top, with a soft rolling edge.
    float cover = 1.0 - smoothstep(fill - 0.35, fill + 0.05, vLayer);
    // Denser low down, thinner near the top.
    float profile = mix(1.2, 0.5, vLayer);
    float alpha = uLayerAlpha * cover * profile * opacity;
    if (alpha <= 0.002)
    {
        discard;
    }

    // Soft contact with whatever is behind. The depth texture is full resolution even when the
    // fog draws at half. Reverse-Z: 0 is the cleared sky.
    vec2 uv = gl_FragCoord.xy * uInvResolution;
    float fragDist = length(vWorld - uViewPos);
    float depth = texture(uDepth, uv).r;
    if (depth > 0.0001)
    {
        vec3 scenePos = mhWorldFromDepthGl(uv, depth, uInvViewProj);
        float gap = length(scenePos - uViewPos) - fragDist;
        if (gap <= 0.0)
        {
            discard;
        }
        alpha *= clamp(gap / max(uFogHeight * 0.6, 0.05), 0.0, 1.0);
    }
    // No hard layer lines right in front of the camera.
    alpha *= clamp((fragDist - 0.15) / 0.6, 0.0, 1.0);
    if (alpha <= 0.002)
    {
        discard;
    }

    // Deep inside the column the fog sits in its own shade; its top is lit.
    float selfShade = mix(0.35, 1.0, clamp(vLayer / max(fill, 0.05), 0.0, 1.0));
    vec3 color = uColor * (uAmbient + column.rgb) * selfShade;
    fragColor = vec4(color * alpha, alpha);
}
