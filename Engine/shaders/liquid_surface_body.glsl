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

// What the liquid's lamps give a place of it: the point and spot lights it takes one by one
// (liquid_surface.glsl). body is the light that falls there, for the liquid's colour to
// take; spark the highlight toward the eye. Each lamp is as bright as a surface there would
// find it (its fall with the distance, its cone) and is kept off by what casts its shadow,
// asked at `at` with the normal `shaped` (the surface before any grain). normal is the one
// that is lit, dir the ray from the eye. wrapped: a liquid, which a lamp behind its slope
// still lights a little, as the sun does; not wrapped, a solid. plain: the flat styles, in
// which a place is in the lamp's light or out of it, with a hard edge to its shadow.
void liquidLamps(vec3 at, vec3 shaped, vec3 normal, vec3 dir, bool wrapped, bool plain, out vec3 body, out vec3 spark)
{
    body = vec3(0.0);
    spark = vec3(0.0);
    int lamps = int(uSurface.shadowInfo.w + 0.5);
    for (int i = 0; i < 6; ++i)
    {
        if (i >= lamps)
        {
            break;
        }
        vec4 place = uSurface.lampPos[i];
        vec4 aim = uSurface.lampDir[i];
        vec4 cone = uSurface.lampCone[i];
        vec3 L;
        float atten;
        mhLightVector(int(uSurface.lampColor[i].a + 0.5), place.xyz, aim.xyz, place.w, cone.xy, at, L, atten);
        if (atten <= 0.0)
        {
            continue;
        }
        float reached = 1.0;
        int base = int(floor(cone.z + 0.5));
        if (aim.w > 0.0 && base >= 0)
        {
            float soft = cone.w > 0.5 ? 1.0 : 0.0;
            float quality = max(cone.w - 1.0, 0.0);
            float lit = uSurface.lampColor[i].a < 1.0
                ? mhCubeShadow(at, shaped, L, place.xyz, place.w, soft, quality, base)
                : spotProjectiveShadow(MH_SHADOW_MATRIX(base), MH_SHADOW_TILE(base), soft, quality, at, shaped, L, MH_LIQUID_VULKAN_DEPTH);
            reached = mix(1.0, lit, clamp(aim.w, 0.0, 1.0));
        }
        vec3 light = uSurface.lampColor[i].rgb * atten;
        float facing = dot(normal, L);
        vec3 halfway = normalize(L - dir);
        if (plain)
        {
            float on = facing > 0.1 && reached > 0.5 ? 1.0 : 0.0;
            body += light * (0.5 * on);
            spark += light * (step(0.985, dot(normal, halfway)) * 0.5 * on);
        }
        else
        {
            body += light * ((wrapped ? clamp(facing * 0.5 + 0.5, 0.0, 1.0) * 0.6 : max(facing, 0.0)) * reached);
            spark += light * (pow(clamp(dot(normal, halfway), 0.0, 1.0), 180.0) * reached);
        }
    }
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
    // Its lamps, each with its shadow maps; the heap does not shade itself from them.
    vec3 lampBody = vec3(0.0);
    vec3 lampSpark = vec3(0.0);
    if (uSurface.shadowInfo.w > 0.5)
    {
        liquidLamps(world, smooth_, normal, dir, false, plain, lampBody, lampSpark);
    }
    vec3 lit;
    if (plain)
    {
        // Three flat tones, so a heap shows its sides, and a darker one where the surface
        // turns away from the eye: the line the style draws round everything else.
        float lightness = facing * open;
        float tone = uSurface.sunDir.w > 0.5 ? (lightness > 0.62 ? 1.0 : (lightness > 0.12 ? 0.78 : 0.55)) : 1.0;
        float rim = dot(normal, -dir) < 0.2 ? 0.45 : 1.0;
        tone *= rim;
        lit = tint * tone * (uSurface.sky.rgb + uSurface.sunColor.rgb * 0.5) + tint * rim * lampBody;
    }
    else
    {
        lit = tint * (uSurface.sky.rgb + uSurface.sunColor.rgb * max(facing, 0.0) * open * uSurface.sunDir.w) + tint * lampBody;
    }
    return lit;
}

// How far the sky drawn at a place by the edge of the picture can be taken to go on past
// that edge, 0 to 1, for a ray that left the picture there. Not at all where the eye looks
// down at that place: a sea with nothing under it is drawn as the lower half of the sky
// there, which no ray that goes up comes to. And only as far as the sky is the whole of
// that edge and not a patch of it: a window that reaches the top of the picture has a
// ceiling over it, not more sky. Four places along the same edge say which.
float liquidOpenSky(vec2 at, vec3 eye)
{
    if (normalize(liqWorld(at, 0.5) - eye).y <= 0.0)
    {
        return 0.0;
    }
    vec2 edge = min(at, vec2(1.0) - at);
    vec2 along = edge.y < edge.x ? vec2(1.0, 0.0) : vec2(0.0, 1.0);
    float open = 0.0;
    for (int i = 0; i < 4; ++i)
    {
        float aside = i == 0 ? -0.3 : (i == 1 ? -0.12 : (i == 2 ? 0.12 : 0.3));
        vec2 beside = clamp(at + along * aside, vec2(0.005), vec2(0.995));
        open += liqSceneDepth(beside) <= 0.0001 ? 0.25 : 0.0;
    }
    return open * open;
}

// What a ray that leaves the surface sees of the lit picture. It is followed through the
// world by steps that are so many pixels of the picture, two for the first steps and a
// little more each time after them. Each time it passes behind what the picture shows, the
// place it passed is found between the last two steps, and what is drawn there is what the
// ray sees, the more the nearer the ray is to it: one that passes well behind something (a
// pillar that stands in front) sees little of it and goes on to what is past it. How much
// falls off slowly with that distance, since the edge of a thing is a stair of pixels in
// the picture and a sharp limit would show every stair as a tooth in the mirror. What the
// ray is behind for three pixels or fewer is not taken: a board seen edge on is a broken
// line in the picture. Each pixel starts a part of a step further than its neighbours, so
// that what some rays step over has a grainy edge and not a banded one.
// A ray that met nothing sees the sky, or what is farther than it was followed, where the
// picture has it: at the place a ray that goes on for ever comes to.
// found is how much of the mirror all that gave, 0 to 1: nothing where the ray leaves the
// picture, and less toward the edges of the picture and for a ray that comes back at the
// eye, which would show the side of things the picture does not have.
vec3 liquidMirrored(vec3 from, vec3 mirrored, vec3 dir, out float found)
{
    found = 0.0;
    vec3 eye = uSurface.camera.xyz;
    vec2 half_ = 0.5 * liqPictureSize();
    vec4 c0 = uSurface.viewProj * vec4(from, 1.0);
    vec4 cd = uSurface.viewProj * vec4(mirrored, 0.0);
    float pixels = 2.0;
    float t = 0.0;
    // A number for the pixel, 0 to 1, that differs evenly from one pixel to the next.
    vec2 pixel = (c0.xy / c0.w * 0.5 + 0.5) * 2.0 * half_;
    float offset = fract(52.9829189 * fract(dot(pixel, vec2(0.06711056, 0.00583715))));
    vec3 seen = vec3(0.0);
    // The part of the mirror nothing has been seen in yet.
    float left = 1.0;
    bool behind = false;
    // The last place of the picture the ray was over, and whether the sky is drawn there.
    vec2 lastUv = vec2(0.5);
    bool lastSky = false;
    for (int i = 0; i < 112; ++i)
    {
        vec4 c = c0 + cd * t;
        if (c.w <= 0.001)
        {
            break;
        }
        // How far the ray's place in the picture moves for a metre of the ray, in pixels.
        vec2 move = (cd.xy * c.w - c.xy * cd.w) / (c.w * c.w) * half_;
        float perPixel = 1.0 / max(length(move), 1.0e-4);
        float stride = clamp(pixels * perPixel, 0.01, 4.0);
        float before = t;
        t += i == 0 ? stride * (0.35 + offset) : stride;
        pixels *= i < 48 ? 1.0 : 1.05;
        vec3 p = from + mirrored * t;
        vec4 clip = c0 + cd * t;
        if (clip.w <= 0.001)
        {
            break;
        }
        vec2 uv = liqUv(clip);
        if (any(lessThan(uv, vec2(0.0))) || any(greaterThan(uv, vec2(1.0))))
        {
            break;
        }
        float depth = liqSceneDepth(uv);
        lastUv = uv;
        lastSky = depth <= 0.0001;
        bool now = depth > 0.0001 && distance(p, eye) > distance(liqWorld(uv, depth), eye);
        if (now && !behind)
        {
            // Behind what is drawn there: where it went behind it.
            float a = before;
            float b = t;
            for (int k = 0; k < 6; ++k)
            {
                float mid = 0.5 * (a + b);
                vec3 q = from + mirrored * mid;
                vec2 at = liqUv(c0 + cd * mid);
                float there = liqSceneDepth(at);
                if (there > 0.0001 && distance(q, eye) > distance(liqWorld(at, there), eye))
                {
                    b = mid;
                }
                else
                {
                    a = mid;
                }
            }
            vec3 q = from + mirrored * b;
            vec2 at = liqUv(c0 + cd * b);
            float there = liqSceneDepth(at);
            float gap = there > 0.0001 ? distance(q, eye) - distance(liqWorld(at, there), eye) : 1.0e9;
            float share = 1.0 - smoothstep(0.0, 0.4 + 0.06 * b, gap);
            if (share > 0.0)
            {
                // Three pixels on: still behind it, or it was too thin to mirror.
                float on = b + 3.0 * perPixel;
                vec4 onClip = c0 + cd * on;
                vec2 onUv = liqUv(onClip);
                if (onClip.w > 0.001 && all(greaterThanEqual(onUv, vec2(0.0))) && all(lessThanEqual(onUv, vec2(1.0))))
                {
                    float onDepth = liqSceneDepth(onUv);
                    if (!(onDepth > 0.0001 && distance(from + mirrored * on, eye) > distance(liqWorld(onUv, onDepth), eye)))
                    {
                        share = 0.0;
                    }
                }
            }
            if (share > 0.0)
            {
                vec2 edge = min(at, vec2(1.0) - at);
                share *= smoothstep(0.0, 0.08, min(edge.x, edge.y));
                seen += left * share * liqScene(at);
                left *= 1.0 - share;
                if (left < 0.03)
                {
                    break;
                }
            }
        }
        behind = now;
    }
    // What the ray met nothing in sees what is at the end of it: the place in the picture a
    // ray that goes on for ever comes to, which is where the eye sees the same far thing.
    // The sky is that (a window is the sky seen through a wall), and so is anything farther
    // than the ray was followed. A ray that leaves the picture over open sky sees the sky
    // too (liquidOpenSky): it goes on past the edge, and the water at one's feet mirrors the
    // sky overhead.
    if (left > 0.03)
    {
        vec2 far = cd.w > 0.001 ? liqUv(cd) : vec2(-1.0);
        if (all(greaterThanEqual(far, vec2(0.0))) && all(lessThanEqual(far, vec2(1.0))))
        {
            float depth = liqSceneDepth(far);
            if (depth <= 0.0001)
            {
                seen += left * liqScene(far);
                left = 0.0;
            }
            else if (distance(liqWorld(far, depth), eye) > t)
            {
                vec2 edge = min(far, vec2(1.0) - far);
                float share = smoothstep(0.0, 0.08, min(edge.x, edge.y));
                seen += left * share * liqScene(far);
                left *= 1.0 - share;
            }
        }
        else if (lastSky)
        {
            float open = liquidOpenSky(lastUv, eye);
            seen += left * open * liqScene(lastUv);
            left *= 1.0 - open;
        }
    }
    if (left > 0.999)
    {
        return vec3(0.0);
    }
    found = (1.0 - left) * (1.0 - smoothstep(0.3, 0.8, dot(mirrored, -dir)));
    return seen / (1.0 - left);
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
        vec4 dust = mhFogLit(world, gl_FragCoord.xy);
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
    // How much of the sun reaches the surface there: its shadow maps, read as the scene's
    // light reads them (each map blends into the next, and the shadow fades where there is
    // no farther one), and as dark as the light says its shadow is. The walls of a room keep
    // the sun off the water in it, its colour and its highlight alike. Past the last map,
    // and under a sun that casts none, all of it reaches. With the eye under the water the
    // ray has no surface to ask at: what counts then is whether the eye itself is in the sun.
    float sunlit = 1.0;
    if (uSurface.sunDir.w > 0.5 && uSurface.shadowInfo.x > 0.5)
    {
        float reached = directionalCascadeShadow(
            0, 1.0, 1.0, inside ? eye : world, inside ? vec3(0.0, 1.0, 0.0) : normal, toSun, MH_LIQUID_VULKAN_DEPTH);
        sunlit = mix(1.0, reached, clamp(uSurface.shadowInfo.z, 0.0, 1.0));
    }
    // Its lamps, each with its own shadow, asked where the sun's is.
    vec3 lampBody = vec3(0.0);
    vec3 lampSpark = vec3(0.0);
    if (uSurface.shadowInfo.w > 0.5)
    {
        vec3 over = inside ? vec3(0.0, 1.0, 0.0) : normal;
        liquidLamps(inside ? eye : world, over, normal, dir, true, plain, lampBody, lampSpark);
        lampSpark *= inside ? 0.0 : 1.0;
    }
    vec3 lit;
    if (plain)
    {
        // Two flat tones and a hard highlight: what the sun does not reach is in the darker one.
        float tone = uSurface.sunDir.w > 0.5 ? (facing > 0.1 && sunlit > 0.5 ? 1.0 : 0.6) : 1.0;
        vec3 body = tint * tone * (uSurface.sky.rgb + uSurface.sunColor.rgb * 0.5) + tint * lampBody;
        lit = mix(behind, body, max(hidden, 0.55));
        vec3 halfway = normalize(toSun - dir);
        lit += uSurface.sunColor.rgb * step(0.985, dot(normal, halfway)) * uSurface.sunDir.w * 0.5 * step(0.5, sunlit);
        lit += lampSpark;
    }
    else
    {
        vec3 body = tint * (uSurface.sky.rgb + uSurface.sunColor.rgb * clamp(facing * 0.5 + 0.5, 0.0, 1.0) * 0.6 * sunlit) + tint * lampBody;
        // A thin layer already takes some of the liquid's colour.
        vec3 through = behind * mix(vec3(1.0), tint, clamp(thickness * uSurface.color.w * 2.0, 0.0, 0.6));
        lit = mix(through, body, hidden);
        float glance = 1.0 - clamp(dot(normal, -dir), 0.0, 1.0);
        float mirror = inside ? 0.0 : 0.02 + 0.98 * glance * glance * glance * glance * glance;
        // What it mirrors is brighter toward the horizon, so a slope shows.
        vec3 mirrored = reflect(dir, normal);
        float skyward = mix(1.7, 0.5, clamp(mirrored.y, 0.0, 1.0));
        vec3 sheen = uSurface.sky.rgb * 3.0 * skyward;
        float asked = uSurface.sunColor.w;
        if (asked > 0.0 && mirror > 0.0)
        {
            // A liquid that mirrors: what the picture shows where the mirrored ray goes, and
            // where it shows nothing, the light from all round as dim as it is. Looked into
            // from above it mirrors two parts in a hundred, which is enough for a flame or
            // the sun to show in it: the ray is followed for every pixel.
            float found = 0.0;
            vec3 seen = liquidMirrored(world + normal * 0.03, mirrored, dir, found);
            vec3 around = mix(uSurface.sky.rgb * skyward, seen, found);
            lit = mix(lit, mix(sheen, around, asked), mirror * mix(0.6, 1.0, asked));
        }
        else
        {
            lit = mix(lit, sheen, mirror * 0.6);
        }
        vec3 halfway = normalize(toSun - dir);
        float spark = pow(clamp(dot(normal, halfway), 0.0, 1.0), 180.0);
        lit += uSurface.sunColor.rgb * spark * uSurface.sunDir.w * sunlit * (inside ? 0.0 : 1.0);
        lit += lampSpark;
    }
    vec4 haze = mhFogLit(world, gl_FragCoord.xy);
    color = mix(lit, haze.rgb, haze.a);
    return true;
}
