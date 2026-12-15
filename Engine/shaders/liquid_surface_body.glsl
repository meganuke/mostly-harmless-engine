// The functions of liquid_surface.glsl, which says what the parent declares first. The
// parent includes liquid_density.glsl before this file.

// A LiquidVolume: the ray through its grid. False where it meets no liquid before the
// scene. Out: where it meets it, the surface's normal there, the ray, how many metres of
// liquid are behind, and whether the eye is in the liquid.
bool liquidVolumeHit(vec2 uv, out vec3 world, out vec3 normal, out vec3 dir, out float thickness, out bool inside)
{
    float cell = uSurface.boxMin.w;
    float depth = liqSceneDepth(uv);
    // Reverse Z: nothing drawn is depth 0, and the ray then has no end.
    bool background = depth <= 0.0001;
    vec3 eye = uSurface.camera.xyz;
    vec3 toward = liqWorld(uv, background ? 0.5 : depth) - eye;
    float sceneDistance = background ? 1.0e9 : length(toward) / cell;
    dir = normalize(toward);
    vec3 origin = (eye - uSurface.boxMin.xyz) / cell;

    // The part of the ray inside the box.
    vec3 low = vec3(0.5);
    vec3 high = vec3(uSurface.grid.xyz) - vec3(0.5);
    vec3 inv = 1.0 / (abs(dir) + 1.0e-6) * mix(vec3(-1.0), vec3(1.0), greaterThanEqual(dir, vec3(0.0)));
    vec3 tA = (low - origin) * inv;
    vec3 tB = (high - origin) * inv;
    vec3 tNear = min(tA, tB);
    vec3 tFar = max(tA, tB);
    float t = max(max(max(tNear.x, tNear.y), tNear.z), 0.0);
    float tEnd = min(min(min(tFar.x, tFar.y), tFar.z), sceneDistance);
    if (t >= tEnd)
    {
        return false;
    }

    float iso = uSurface.shade.x * uSurface.shade.y;
    bool found = false;
    inside = liqDensity(origin + dir * t) > iso;
    float before = t;
    if (inside)
    {
        found = true;
    }
    for (int i = 0; i < 220 && !found && t < tEnd; ++i)
    {
        vec3 p = origin + dir * t;
        // A cell with no mass has no particle within a cell and a half of it.
        float nearest = liqMass(ivec3(floor(p)));
        if (nearest <= 0.0)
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
        for (int i = 0; i < 5; ++i)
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
        if (t >= tEnd)
        {
            return false;
        }
    }
    vec3 hit = origin + dir * t;

    // The surface faces where the liquid thins out.
    normal = -dir;
    if (!inside)
    {
        const float h = 0.75;
        vec3 slope = vec3(
            liqDensity(hit + vec3(h, 0.0, 0.0)) - liqDensity(hit - vec3(h, 0.0, 0.0)),
            liqDensity(hit + vec3(0.0, h, 0.0)) - liqDensity(hit - vec3(0.0, h, 0.0)),
            liqDensity(hit + vec3(0.0, 0.0, h)) - liqDensity(hit - vec3(0.0, 0.0, h)));
        float steep = length(slope);
        if (steep > 1.0e-5)
        {
            normal = -slope / steep;
        }
        if (dot(normal, dir) > 0.0)
        {
            normal = normalize(normal - dir * dot(normal, dir) * 1.05);
        }
    }

    // How much liquid the ray crosses from here to the scene.
    float crossed = 0.0;
    float s = t;
    for (int i = 0; i < 24 && s < tEnd; ++i)
    {
        float stride = min(1.5, tEnd - s);
        crossed += stride * smoothstep(iso * 0.25, iso, liqDensity(origin + dir * (s + 0.5 * stride)));
        s += stride;
    }
    thickness = crossed * cell;
    world = uSurface.boxMin.xyz + hit * cell;
    return true;
}

// The height of a LiquidSurface over its level at a point of its rectangle, in metres:
// the four cells round it, blended. The grid is one cell deep and holds heights.
float liqFieldHeight(vec2 xz)
{
    vec2 q = (xz - uSurface.boxMin.xz) / uSurface.boxMin.w - 0.5;
    vec2 low = floor(q);
    vec2 f = q - low;
    ivec2 size = uSurface.grid.xz;
    ivec2 a = clamp(ivec2(low), ivec2(0), size - ivec2(1));
    ivec2 b = clamp(ivec2(low) + ivec2(1), ivec2(0), size - ivec2(1));
    float h00 = liqCell(a.y * size.x + a.x);
    float h10 = liqCell(a.y * size.x + b.x);
    float h01 = liqCell(b.y * size.x + a.x);
    float h11 = liqCell(b.y * size.x + b.x);
    return mix(mix(h00, h10, f.x), mix(h01, h11, f.x), f.y);
}

// A LiquidSurface: the ray against its field of heights. As liquidVolumeHit.
bool liquidFieldHit(vec2 uv, out vec3 world, out vec3 normal, out vec3 dir, out float thickness, out bool inside)
{
    float depth = liqSceneDepth(uv);
    bool background = depth <= 0.0001;
    vec3 eye = uSurface.camera.xyz;
    vec3 toward = liqWorld(uv, background ? 0.5 : depth) - eye;
    float sceneDistance = background ? 1.0e9 : length(toward);
    dir = normalize(toward);
    float level = uSurface.boxMin.y;
    // The waves stay within this of the level.
    float reach = uSurface.shade.x;
    vec2 lowXz = uSurface.boxMin.xz;
    vec2 highXz = lowXz + vec2(uSurface.grid.xz) * uSurface.boxMin.w;
    bool overRect = all(greaterThan(eye.xz, lowXz)) && all(lessThan(eye.xz, highXz));
    inside = overRect && eye.y < level + liqFieldHeight(eye.xz);
    normal = vec3(0.0, 1.0, 0.0);
    if (inside)
    {
        // Under the surface: everything is seen through the water up to the scene, or up to
        // the surface when the ray leaves by it.
        float out_ = dir.y > 1.0e-4 ? (level - eye.y) / dir.y : 1.0e9;
        thickness = min(min(sceneDistance, out_), 1.0e3);
        world = eye + dir * min(thickness, 1.0);
        normal = -dir;
        return true;
    }
    if (dir.y >= -1.0e-5 || eye.y <= level - reach)
    {
        return false;
    }
    // From where the ray comes under the top of the waves to where it is under their bottom.
    float t0 = max((level + reach - eye.y) / dir.y, 0.0);
    float t1 = (level - reach - eye.y) / dir.y;
    float a = t0;
    float b = t1;
    float before = t0;
    bool found = false;
    for (int i = 1; i <= 12; ++i)
    {
        float t = mix(t0, t1, float(i) / 12.0);
        vec3 p = eye + dir * t;
        if (p.y < level + liqFieldHeight(p.xz))
        {
            a = before;
            b = t;
            found = true;
            break;
        }
        before = t;
    }
    if (!found)
    {
        return false;
    }
    for (int i = 0; i < 5; ++i)
    {
        float mid = 0.5 * (a + b);
        vec3 p = eye + dir * mid;
        if (p.y < level + liqFieldHeight(p.xz))
        {
            b = mid;
        }
        else
        {
            a = mid;
        }
    }
    world = eye + dir * b;
    if (b >= sceneDistance || any(lessThan(world.xz, lowXz)) || any(greaterThan(world.xz, highXz)))
    {
        return false;
    }
    float e = uSurface.boxMin.w;
    float dx = liqFieldHeight(world.xz + vec2(e, 0.0)) - liqFieldHeight(world.xz - vec2(e, 0.0));
    float dz = liqFieldHeight(world.xz + vec2(0.0, e)) - liqFieldHeight(world.xz - vec2(0.0, e));
    normal = normalize(vec3(-dx, 2.0 * e, -dz));
    // All the water between the surface and what is under it.
    thickness = min(sceneDistance - b, 1.0e3);
    return true;
}

float liqHash(vec3 p)
{
    p = fract(p * vec3(0.1031, 0.1030, 0.0973));
    p += dot(p, p.yxz + 33.33);
    return fract((p.x + p.y) * p.z);
}

// A number that changes smoothly from place to place, 0 to 1: the eight corners round a
// point, blended.
float liqNoise(vec3 p)
{
    vec3 low = floor(p);
    vec3 f = p - low;
    f = f * f * (3.0 - 2.0 * f);
    float x00 = mix(liqHash(low), liqHash(low + vec3(1.0, 0.0, 0.0)), f.x);
    float x10 = mix(liqHash(low + vec3(0.0, 1.0, 0.0)), liqHash(low + vec3(1.0, 1.0, 0.0)), f.x);
    float x01 = mix(liqHash(low + vec3(0.0, 0.0, 1.0)), liqHash(low + vec3(1.0, 0.0, 1.0)), f.x);
    float x11 = mix(liqHash(low + vec3(0.0, 1.0, 1.0)), liqHash(low + vec3(1.0, 1.0, 1.0)), f.x);
    return mix(mix(x00, x10, f.y), mix(x01, x11, f.y), f.z);
}

// A granular material (sand): nothing is seen through it. It is lit by the sun and the
// sky as a rough solid, its own heap shades it, and a grain breaks its colour up.
vec3 liquidSolid(vec3 world, vec3 normal, vec3 dir)
{
    float cell = uSurface.boxMin.w;
    bool plain = uSurface.shade.z > 0.5;
    vec3 toSun = uSurface.sunDir.xyz;
    vec3 tint = uSurface.color.rgb;
    // The heap's own shape, before the grain roughens it: what the shadow maps are read with.
    vec3 smooth_ = normal;
    if (!plain)
    {
        // Patches some cells wide, and a speckle a grain wide over them.
        vec3 at = world / cell;
        float patch_ = liqNoise(at * 0.9) * 0.6 + liqNoise(at * 2.7) * 0.4;
        float speck = liqHash(floor(at * 14.0));
        tint *= 0.82 + 0.22 * patch_ + 0.14 * (speck - 0.5);
        vec3 rough = vec3(liqNoise(at * 5.0), liqNoise(at * 5.0 + 17.0), liqNoise(at * 5.0 + 41.0)) - 0.5;
        normal = normalize(normal + rough * 0.35);
    }
    float facing = dot(normal, toSun);
    // Its own shade: the way to the sun through the grid, until it leaves the heap's reach.
    float open = 1.0;
    if (uSurface.sunDir.w > 0.5 && facing > 0.0)
    {
        float iso = uSurface.shade.x * uSurface.shade.y;
        vec3 from = (world - uSurface.boxMin.xyz) / cell + normal * 1.2;
        for (int i = 1; i <= 14; ++i)
        {
            vec3 p = from + toSun * (float(i) * 1.1);
            if (any(lessThan(p, vec3(0.5))) || any(greaterThan(p, vec3(uSurface.grid.xyz) - vec3(0.5))))
            {
                break;
            }
            if (liqDensity(p) > iso)
            {
                open = 0.0;
                break;
            }
        }
    }
    // And the shade of everything else: the sun's shadow maps, the finest that holds the place.
    if (uSurface.shadowInfo.x > 0.5 && facing > 0.0 && open > 0.0)
    {
        float turn = shadowPixelTurn();
        for (int c = 0; c < 3; ++c)
        {
            float reached = sampleShadowCascadeDisk(
                MH_SHADOW_MATRIX(c), MH_SHADOW_TILE(c), world, smooth_, toSun, 8, 2.0, turn, MH_LIQUID_VULKAN_DEPTH);
            if (reached >= 0.0)
            {
                open *= reached;
                break;
            }
        }
    }
    vec3 lit;
    if (plain)
    {
        // Three flat tones, so a heap shows its sides, and a darker one where the surface
        // turns away from the eye: the line the style draws round everything else.
        float lightness = facing * open;
        float tone = uSurface.sunDir.w > 0.5 ? (lightness > 0.62 ? 1.0 : (lightness > 0.12 ? 0.78 : 0.55)) : 1.0;
        tone *= dot(normal, -dir) < 0.2 ? 0.45 : 1.0;
        lit = tint * tone * (uSurface.sky.rgb + uSurface.sunColor.rgb * 0.5);
    }
    else
    {
        lit = tint * (uSurface.sky.rgb + uSurface.sunColor.rgb * max(facing, 0.0) * open * uSurface.sunDir.w);
    }
    return lit;
}

// False where the ray meets no liquid before the scene. color is what the pixel becomes.
bool liquidSurface(vec2 uv, out vec3 color)
{
    vec3 world;
    vec3 normal;
    vec3 dir;
    float thickness;
    bool inside;
    bool met = uSurface.grid.w == 1 ? liquidFieldHit(uv, world, normal, dir, thickness, inside)
                                    : liquidVolumeHit(uv, world, normal, dir, thickness, inside);
    if (!met)
    {
        return false;
    }
    if (uSurface.camera.w > 0.5)
    {
        vec4 dust = mhFog(world, false);
        color = mix(liquidSolid(world, normal, dir), dust.rgb, dust.a);
        return true;
    }
    vec3 eye = uSurface.camera.xyz;
    bool plain = uSurface.shade.z > 0.5;
    // What is behind, seen through the surface: the ray bends into the liquid, and the
    // picture is read where it would come out. A pixel in front of the surface is not
    // behind it: then the picture is read straight. With sky.w, the bend is less the one a
    // level surface gives: only the waves bend, and still liquid reads the picture straight.
    vec2 behindUv = uv;
    if (!plain && !inside)
    {
        vec3 bent = refract(dir, normal, 0.75);
        vec3 through = world + bent * min(thickness, 0.5) * uSurface.shade.w;
        vec2 bentUv = liqUv(uSurface.viewProj * vec4(through, 1.0));
        if (uSurface.sky.w > 0.5)
        {
            vec3 level = refract(dir, vec3(0.0, dir.y < 0.0 ? 1.0 : -1.0, 0.0), 0.75);
            vec3 still = world + level * min(thickness, 0.5) * uSurface.shade.w;
            bentUv += uv - liqUv(uSurface.viewProj * vec4(still, 1.0));
        }
        if (all(greaterThan(bentUv, vec2(0.001))) && all(lessThan(bentUv, vec2(0.999))))
        {
            float there = liqSceneDepth(bentUv);
            vec3 behind = liqWorld(bentUv, there <= 0.0001 ? 0.5 : there);
            if (there <= 0.0001 || distance(behind, eye) > distance(world, eye))
            {
                behindUv = bentUv;
            }
        }
    }
    vec3 behind = liqScene(behindUv);

    vec3 toSun = uSurface.sunDir.xyz;
    float facing = dot(normal, toSun);
    vec3 tint = uSurface.color.rgb;
    float hidden = 1.0 - exp(-thickness * uSurface.color.w);
    vec3 lit;
    if (plain)
    {
        // Two flat tones and a hard highlight.
        float tone = uSurface.sunDir.w > 0.5 ? (facing > 0.1 ? 1.0 : 0.6) : 1.0;
        vec3 body = tint * tone * (uSurface.sky.rgb + uSurface.sunColor.rgb * 0.5);
        lit = mix(behind, body, max(hidden, 0.55));
        vec3 halfway = normalize(toSun - dir);
        lit += uSurface.sunColor.rgb * step(0.985, dot(normal, halfway)) * uSurface.sunDir.w * 0.5;
    }
    else
    {
        vec3 body = tint * (uSurface.sky.rgb + uSurface.sunColor.rgb * clamp(facing * 0.5 + 0.5, 0.0, 1.0) * 0.6);
        // A thin layer already takes some of the liquid's colour.
        vec3 through = behind * mix(vec3(1.0), tint, clamp(thickness * uSurface.color.w * 2.0, 0.0, 0.6));
        lit = mix(through, body, hidden);
        float glance = 1.0 - clamp(dot(normal, -dir), 0.0, 1.0);
        float mirror = inside ? 0.0 : 0.02 + 0.98 * glance * glance * glance * glance * glance;
        // What it mirrors is brighter toward the horizon, so a slope shows.
        vec3 mirrored = reflect(dir, normal);
        lit = mix(lit, uSurface.sky.rgb * 3.0 * mix(1.7, 0.5, clamp(mirrored.y, 0.0, 1.0)), mirror * 0.6);
        vec3 halfway = normalize(toSun - dir);
        float spark = pow(clamp(dot(normal, halfway), 0.0, 1.0), 180.0);
        lit += uSurface.sunColor.rgb * spark * uSurface.sunDir.w * (inside ? 0.0 : 1.0);
    }
    vec4 haze = mhFog(world, false);
    color = mix(lit, haze.rgb, haze.a);
    return true;
}
