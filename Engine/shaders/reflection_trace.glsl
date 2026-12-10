// Screen reflection. Twelve steps along the reflected view, up to 12 m, closer together
// near the surface. A hit replaces the sky fallback already in HDR. A miss adds nothing.
// No noise. Depth is the buffer value, sampled with textureLod.
//
// A hit is a crossing: one ray point is in front of what the camera sees at its pixel and
// the next is behind it. The crossing is then halved a few times, and the point it ends
// on has to be within kReflectThickness of the surface, in metres. A ray that goes
// behind a thing without touching its face ends far behind it and is not a hit.
// The thickness is in metres and not in depth-buffer values: past two metres every value
// in a reverse-Z buffer is under 0.05.

// Where the lit picture is read for a G-buffer uv. WebGPU's lit picture runs its rows the
// other way from its G-buffer and defines this before the include.
#ifndef MH_LIT_UV
#define MH_LIT_UV(uv) (uv)
#endif

const int kReflectSteps = 12;
const int kReflectRefine = 5;
const float kReflectDistance = 12.0;
const float kReflectThickness = 0.25;
// The least a ray rises off its own face per metre travelled: about three degrees.
const float kReflectHorizon = 0.05;
// How far under that a ray may start and still reflect the screen, fading to nothing.
const float kReflectLift = 0.2;

vec3 reflectionSpecularWeight(vec3 baseColor, float metallic, float roughness, vec3 N, vec3 V)
{
    float gloss = 1.0 - clamp(roughness, 0.0, 1.0);
    vec3 f0 = mix(vec3(0.04), baseColor, clamp(metallic, 0.0, 1.0));
    float facing = clamp(dot(N, V), 0.0, 1.0);
    float fresnel = pow(1.0 - facing, 5.0);
    return (f0 + (1.0 - f0) * fresnel) * gloss;
}

vec3 uvDepthFromClip(vec4 clip, int vulkanClip)
{
    vec3 ndc = clip.xyz / clip.w;
    if (vulkanClip != 0)
    {
        return vec3(ndc.x * 0.5 + 0.5, (1.0 - ndc.y) * 0.5, ndc.z);
    }
    return vec3(ndc.xy * 0.5 + 0.5, ndc.z * 0.5 + 0.5);
}

vec3 unprojectUv(vec2 uv, float depth, mat4 invViewProj, int vulkanClip)
{
    vec4 clip;
    if (vulkanClip != 0)
    {
        clip = vec4(uv.x * 2.0 - 1.0, 1.0 - uv.y * 2.0, depth, 1.0);
    }
    else
    {
        clip = vec4(uv * 2.0 - 1.0, depth * 2.0 - 1.0, 1.0);
    }
    vec4 world = invViewProj * clip;
    return world.xyz / world.w;
}

// Where a ray point lands on the screen, and how far it is behind the surface the camera
// sees there, in metres: negative when it is in front. False off the screen.
bool reflectionProbe(vec3 point, mat4 invViewProj, mat4 viewProj, int vulkanClip, out vec2 uv, out float behind)
{
    uv = vec2(0.0);
    behind = -1.0;
    vec4 clip = viewProj * vec4(point, 1.0);
    if (clip.w <= 0.05)
    {
        return false;
    }
    vec3 uvd = uvDepthFromClip(clip, vulkanClip);
    if (uvd.x <= 0.001 || uvd.y <= 0.001 || uvd.x >= 0.999 || uvd.y >= 0.999)
    {
        return false;
    }
    uv = uvd.xy;
    float sceneDepth = textureLod(uDepth, uvd.xy, 0.0).r;
    if (sceneDepth <= 0.0001)
    {
        // Sky: nothing is in front of the ray here.
        behind = -1000000.0;
        return true;
    }
    // Both points are on the camera ray of this pixel, so their distance is the gap along
    // it. Reverse-Z: the larger depth is the nearer one.
    vec3 scene = unprojectUv(uvd.xy, sceneDepth, invViewProj, vulkanClip);
    behind = distance(point, scene) * (sceneDepth >= uvd.z ? 1.0 : -1.0);
    return true;
}

// The normal of the face a pixel is on, from the depth buffer, turned toward the camera.
// The G-buffer holds the shading normal, which a normal map bends away from the face.
// On each axis it takes the neighbour nearer in depth: the other may be across an edge.
vec3 reflectionFaceNormal(vec2 uv, float depth, vec3 worldPos, vec3 V, vec3 shadingNormal, mat4 invViewProj, int vulkanClip)
{
    vec2 texel = 1.0 / vec2(textureSize(uDepth, 0));
    vec2 stepX = vec2(texel.x, 0.0);
    vec2 stepY = vec2(0.0, texel.y);
    float left = textureLod(uDepth, uv - stepX, 0.0).r;
    float right = textureLod(uDepth, uv + stepX, 0.0).r;
    float below = textureLod(uDepth, uv - stepY, 0.0).r;
    float above = textureLod(uDepth, uv + stepY, 0.0).r;
    vec3 alongX = abs(left - depth) < abs(right - depth)
        ? worldPos - unprojectUv(uv - stepX, left, invViewProj, vulkanClip)
        : unprojectUv(uv + stepX, right, invViewProj, vulkanClip) - worldPos;
    vec3 alongY = abs(below - depth) < abs(above - depth)
        ? worldPos - unprojectUv(uv - stepY, below, invViewProj, vulkanClip)
        : unprojectUv(uv + stepY, above, invViewProj, vulkanClip) - worldPos;
    vec3 face = cross(alongX, alongY);
    float lengthSq = dot(face, face);
    if (lengthSq <= 0.0)
    {
        return shadingNormal;
    }
    face *= inversesqrt(lengthSq);
    return dot(face, V) < 0.0 ? -face : face;
}

vec3 screenReflection(vec2 uv, mat4 invViewProj, mat4 viewProj, vec3 viewPos, int vulkanClip)
{
    float depth = textureLod(uDepth, uv, 0.0).r;
    if (depth <= 0.0001)
    {
        return vec3(0.0);
    }

    vec4 albedoTex = textureLod(uAlbedo, uv, 0.0);
    vec4 normalTex = textureLod(uNormal, uv, 0.0);
    vec3 N = unpackNormal(normalTex);
    float metallic = clamp(albedoTex.a, 0.0, 1.0);
    float roughness = clamp(unpackNormalExtra(normalTex), 0.04, 1.0);
    vec3 worldPos = unprojectUv(uv, depth, invViewProj, vulkanClip);
    vec3 V = normalize(viewPos - worldPos);
    vec3 weight = reflectionSpecularWeight(albedoTex.rgb, metallic, roughness, N, V);
    if (weight.x + weight.y + weight.z <= 0.0)
    {
        return vec3(0.0);
    }

    vec3 R = reflect(-V, N);
    // A normal map can bend the ray into the face it starts on, and a bumpy floor would
    // reflect itself in patches. The ray is lifted until it leaves the face
    // at kReflectHorizon, and it counts for less the more it had to be lifted: lifted
    // by kReflectLift or more, it would only skim the floor to whatever rises far off,
    // so it reflects nothing from the screen and the fallback stays. Both change
    // without a jump as the normal tilts past the face.
    vec3 face = reflectionFaceNormal(uv, depth, worldPos, V, N, invViewProj, vulkanClip);
    float lift = kReflectHorizon - dot(R, face);
    float lifted = 1.0;
    if (lift > 0.0)
    {
        lifted = 1.0 - smoothstep(0.0, kReflectLift, lift);
        if (lifted <= 0.0)
        {
            return vec3(0.0);
        }
        R = normalize(R + face * lift);
    }
    // Lifted off the face a little, so the first point of a ray that leaves it at a
    // shallow angle is not already under it.
    vec3 origin = worldPos + face * 0.03;

    // The same value the lighting pass added, visibility included, so a hit replaces it exactly.
    // WebGPU names its own visibility (the sky occluder's layer of its cascade array).
#if defined(MH_REFLECT_SKY_VISIBILITY)
    vec3 fallback = reflectionFallback(N, V, albedoTex.rgb, metallic, roughness, MH_REFLECT_SKY_VISIBILITY(worldPos, N));
#elif defined(MH_SKY_VULKAN_DEPTH)
    vec3 fallback = reflectionFallback(N, V, albedoTex.rgb, metallic, roughness, mhSkyVisibility(worldPos, N));
#else
    vec3 fallback = reflectionFallback(N, V, albedoTex.rgb, metallic, roughness);
#endif
    float previous = 0.0;
    bool wasInFront = true;
    for (int i = 1; i <= kReflectSteps; ++i)
    {
        // Squared: 8 cm, 33 cm, 75 cm, then wider, where a miss by a step matters less.
        float fraction = float(i) / float(kReflectSteps);
        float t = fraction * fraction * kReflectDistance;
        vec2 hitUv;
        float behind;
        if (!reflectionProbe(origin + R * t, invViewProj, viewProj, vulkanClip, hitUv, behind))
        {
            break;
        }
        if (behind < 0.0)
        {
            previous = t;
            wasInFront = true;
            continue;
        }
        if (!wasInFront)
        {
            // Still hidden behind the same thing: no crossing in this step.
            previous = t;
            continue;
        }
        // In front at `previous`, behind at t. Halve toward the surface.
        float lo = previous;
        float hi = t;
        for (int r = 0; r < kReflectRefine; ++r)
        {
            float mid = 0.5 * (lo + hi);
            vec2 midUv;
            float midBehind;
            if (!reflectionProbe(origin + R * mid, invViewProj, viewProj, vulkanClip, midUv, midBehind))
            {
                break;
            }
            if (midBehind >= 0.0)
            {
                hi = mid;
                hitUv = midUv;
                behind = midBehind;
            }
            else
            {
                lo = mid;
            }
        }
        previous = t;
        wasInFront = false;
        if (behind > kReflectThickness)
        {
            // The ray passed behind the edge of something. It may still come out and hit.
            continue;
        }
        // Fades toward the border of the screen, where the next frame has nothing to read.
        vec2 border = smoothstep(vec2(0.0), vec2(0.06), hitUv) * (vec2(1.0) - smoothstep(vec2(0.94), vec2(1.0), hitUv));
        float confidence = (1.0 - behind / kReflectThickness) * border.x * border.y * lifted;
        vec3 hit = textureLod(uLit, MH_LIT_UV(hitUv), 0.0).rgb;
        return (hit * weight - fallback) * confidence;
    }
    return vec3(0.0);
}
