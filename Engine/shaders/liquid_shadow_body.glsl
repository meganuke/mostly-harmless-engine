// The function of liquid_shadow.glsl, which says what the parent declares first.

// False where the ray meets no heap. depth is what the map takes.
bool liquidShadowDepth(vec2 pixel, out float depth)
{
    vec2 ndc = ((pixel - uSurface.tile.xy) * uSurface.tile.zw * 2.0 - 1.0) * vec2(1.0, uSurface.shade.z);
    vec4 nearAt = uSurface.toWorld * vec4(ndc, 0.0, 1.0);
    vec4 farAt = uSurface.toWorld * vec4(ndc, 1.0, 1.0);
    float cell = uSurface.boxMin.w;
    vec3 origin = (nearAt.xyz / nearAt.w - uSurface.boxMin.xyz) / cell;
    vec3 span = (farAt.xyz / farAt.w - uSurface.boxMin.xyz) / cell - origin;
    float reach = length(span);
    if (reach < 1.0e-5)
    {
        return false;
    }
    vec3 dir = span / reach;

    // The part of the ray inside the box.
    vec3 low = vec3(0.5);
    vec3 high = vec3(uSurface.grid.xyz) - vec3(0.5);
    vec3 inv = 1.0 / (abs(dir) + 1.0e-6) * mix(vec3(-1.0), vec3(1.0), greaterThanEqual(dir, vec3(0.0)));
    vec3 tA = (low - origin) * inv;
    vec3 tB = (high - origin) * inv;
    vec3 tNear = min(tA, tB);
    vec3 tFar = max(tA, tB);
    float t = max(max(max(tNear.x, tNear.y), tNear.z), uSurface.shade.w > 0.5 ? -1.0e6 : 0.0);
    float tEnd = min(min(min(tFar.x, tFar.y), tFar.z), reach);
    if (t >= tEnd)
    {
        return false;
    }

    float iso = uSurface.shade.x;
    bool found = liqDensity(origin + dir * t) > iso;
    bool inside = found;
    float before = t;
    for (int i = 0; i < 220 && !found && t < tEnd; ++i)
    {
        vec3 p = origin + dir * t;
        // A cell with no mass has no particle within a cell and a half of it.
        if (liqMass(ivec3(floor(p))) <= 0.0)
        {
            before = t;
            t += 1.0;
            continue;
        }
        if (liqDensity(p) > iso)
        {
            found = true;
            break;
        }
        before = t;
        t += 0.5;
    }
    if (!found)
    {
        return false;
    }
    if (!inside)
    {
        // Between the last step outside and this one inside.
        float a = before;
        float b = t;
        for (int i = 0; i < 4; ++i)
        {
            float mid = 0.5 * (a + b);
            if (liqDensity(origin + dir * mid) > iso)
            {
                b = mid;
            }
            else
            {
                a = mid;
            }
        }
        t = b;
    }
    vec3 world = uSurface.boxMin.xyz + (origin + dir * (t + uSurface.shade.y)) * cell;
    vec4 clip = uSurface.toDepth * vec4(world, 1.0);
    depth = clamp(clip.z / clip.w, 0.0, 1.0);
    return true;
}
