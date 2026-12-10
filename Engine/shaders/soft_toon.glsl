// The Soft toon style (SoftToon.h). The parent defines MH_STYLE(i), the two vec4 of the
// scene's settings: MH_STYLE(0) is the shade colour and the rim, MH_STYLE(1).x where the
// two tones meet and MH_STYLE(1).y half the width of the edge between them.
//
// cel is the material's, 0 to 1. At 0 a surface is lit like any matte surface, by the
// angle it meets the light at. At 1 it has two flat tones, in the light and out of it.

// The weight of a lit surface: that of the brightest band of the Toon style, so a scene
// is as bright in one style as in the other.
const float kSoftToonDiffuse = 0.45;

// How much of a light a surface takes, 0..1. shadow is what the shadow map lets through,
// so a cast shadow and the side that faces away from the light end in the same tone.
float softToonLit(float nDotL, float shadow, float cel)
{
    float matte = max(nDotL, 0.0);
    float facing = nDotL * 0.5 + 0.5;
    float edge = max(MH_STYLE(1).y, 0.001);
    float tone = smoothstep(MH_STYLE(1).x - edge, MH_STYLE(1).x + edge, facing);
    return mix(matte, tone, cel) * shadow;
}

// One light on a surface, before the light's colour and its falloff. Out of a
// directional light the surface keeps the scene's shade colour, so shade is the albedo
// tinted and never black. A point light or a spot leaves nothing where it does not reach:
// it would otherwise light the far side of a wall.
vec3 softToonLight(vec3 albedo, float specular, float cel, vec3 N, vec3 V, vec3 L, float shadow, bool directional)
{
    float lit = softToonLit(dot(N, L), shadow, cel);
    vec3 tone = directional ? mix(MH_STYLE(0).rgb, vec3(1.0), lit) : vec3(lit);
    // The light straight behind the camera's view of the surface leaves no halfway
    // vector to normalise.
    vec3 halfway = L + V;
    float reach = length(halfway);
    vec3 H = reach > 0.0001 ? halfway / reach : N;
    // A drawn highlight on a cel surface: a shape with an edge. On a matte one the plain
    // lobe, which a normal map would otherwise break into white specks.
    float shine = pow(clamp(dot(N, H), 0.0, 1.0), 48.0);
    float glint = mix(shine, smoothstep(0.45, 0.55, shine), cel) * specular * lit;
    return albedo * tone * kSoftToonDiffuse + vec3(glint);
}

// Light where a cel surface turns away from the camera, as a share of its albedo.
float softToonRim(vec3 N, vec3 V, float cel)
{
    return pow(1.0 - clamp(dot(N, V), 0.0, 1.0), 3.5) * MH_STYLE(0).a * cel;
}
