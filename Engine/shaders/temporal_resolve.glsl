// One stored SMAA frame. Red above -0.5 is the previous uv of a mesh whose
// world matrix changed against this slot's history. Blue and alpha are the
// previous uv of the last presented frame and belong to motion blur. Every
// other pixel keeps the camera reprojection. The blend is 0, or 0.5 when the
// history color sits inside the current cross. There is no history depth.

const float kTemporalStep = 0.5;
const float kTemporalRejectPx = 32.0;
const float kObjectRejectPx = 128.0;
const float kTemporalColorPad = 0.04;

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

vec3 temporalResolve(
    sampler2D currentColor,
    sampler2D historyColor,
    sampler2D depthTex,
    sampler2D velocityTex,
    vec2 uv,
    mat4 invViewProj,
    mat4 prevViewProj,
    float historyValid,
    float velocityValid,
    int vulkanClip)
{
    vec3 current = textureLod(currentColor, uv, 0.0).rgb;
    if (historyValid <= 0.5)
    {
        return current;
    }

    float depth = textureLod(depthTex, uv, 0.0).r;
    if (depth <= 0.0001)
    {
        return current;
    }

    vec2 prevUv = uv;
    float rejectPx = kTemporalRejectPx;
    bool objectMotion = false;
    if (velocityValid > 0.5)
    {
        vec4 velocity = textureLod(velocityTex, uv, 0.0);
        if (velocity.r > -0.5)
        {
            prevUv = velocity.rg;
            rejectPx = kObjectRejectPx;
            objectMotion = true;
        }
    }
    if (!objectMotion)
    {
        vec3 world = unprojectUv(uv, depth, invViewProj, vulkanClip);
        vec4 prevClip = prevViewProj * vec4(world, 1.0);
        if (prevClip.w <= 0.0001)
        {
            return current;
        }
        prevUv = uvDepthFromClip(prevClip, vulkanClip).xy;
    }

    if (prevUv.x < 0.0 || prevUv.y < 0.0 || prevUv.x > 1.0 || prevUv.y > 1.0)
    {
        return current;
    }

    vec2 texel = 1.0 / vec2(textureSize(currentColor, 0));
    vec2 deltaPx = (prevUv - uv) / texel;
    if (dot(deltaPx, deltaPx) > rejectPx * rejectPx)
    {
        return current;
    }

    vec3 history = textureLod(historyColor, prevUv, 0.0).rgb;
    vec3 lo = current;
    vec3 hi = current;
    vec3 left = textureLod(currentColor, uv + vec2(-texel.x, 0.0), 0.0).rgb;
    vec3 right = textureLod(currentColor, uv + vec2(texel.x, 0.0), 0.0).rgb;
    vec3 down = textureLod(currentColor, uv + vec2(0.0, -texel.y), 0.0).rgb;
    vec3 up = textureLod(currentColor, uv + vec2(0.0, texel.y), 0.0).rgb;
    lo = min(lo, min(min(left, right), min(down, up)));
    hi = max(hi, max(max(left, right), max(down, up)));
    vec3 pad = vec3(kTemporalColorPad);
    if (any(lessThan(history, lo - pad)) || any(greaterThan(history, hi + pad)))
    {
        return current;
    }
    return mix(current, history, kTemporalStep);
}
