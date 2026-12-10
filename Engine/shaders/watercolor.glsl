// Watercolor comic and Pencil comic: what the lighting shaders of the three backends share.
// No texture reads here, so the WGSL build can call any of it after a branch. The parent
// defines MH_STYLE(i), the scene's settings (Watercolor.h, Pencil.h): MH_STYLE(0).x is 0
// under Watercolor comic and the number of tones, 2 to 5, under Pencil comic (which keeps
// how much of its sky the clouds cover in MH_STYLE(0).w, and no pencil strokes),
// MH_STYLE(0).y the seconds between two drawings of the pencil strokes, MH_STYLE(0).z the
// distance at which a surface is half faded into the sheet, MH_STYLE(0).w the weight of the
// pencil strokes, MH_STYLE(1).rgb the colour of the shade, MH_STYLE(1).a the width of the
// ink line, MH_STYLE(2).rgb its colour and MH_STYLE(2).a the boil.

float hash21(vec2 p)
{
    return fract(sin(dot(p, vec2(127.1, 311.7))) * 43758.5453);
}

float valueNoise(vec2 p)
{
    vec2 i = floor(p);
    vec2 f = fract(p);
    float a = hash21(i);
    float b = hash21(i + vec2(1.0, 0.0));
    float c = hash21(i + vec2(0.0, 1.0));
    float d = hash21(i + vec2(1.0, 1.0));
    vec2 u = f * f * (3.0 - 2.0 * f);
    return mix(mix(a, b, u.x), mix(c, d, u.x), u.y);
}

float fbm(vec2 p)
{
    float v = 0.0;
    float a = 0.5;
    for (int i = 0; i < 4; ++i)
    {
        v += a * valueNoise(p);
        p *= 2.03;
        a *= 0.5;
    }
    return v;
}

// Pencil comic is the same drawing with opaque paint over it: flat tones up to the edge of
// the picture, a thin dark pencil line, no sheet showing through.
bool pencilComic()
{
    return MH_STYLE(0).x > 0.5;
}

// valueNoise in space: the same on a floor and on a wall.
float valueNoise3(vec3 p)
{
    vec3 i = floor(p);
    vec3 f = fract(p);
    vec3 u = f * f * (3.0 - 2.0 * f);
    vec2 low = i.xy + i.z * vec2(37.0, 17.0);
    vec2 high = low + vec2(37.0, 17.0);
    float a = mix(mix(hash21(low), hash21(low + vec2(1.0, 0.0)), u.x),
                  mix(hash21(low + vec2(0.0, 1.0)), hash21(low + vec2(1.0, 1.0)), u.x), u.y);
    float b = mix(mix(hash21(high), hash21(high + vec2(1.0, 0.0)), u.x),
                  mix(hash21(high + vec2(0.0, 1.0)), hash21(high + vec2(1.0, 1.0)), u.x), u.y);
    return mix(a, b, u.z);
}

// Where the brush went, for Pencil comic: a number around 0 that stays on the surface, so
// the border between two tones is a brushed one and keeps its place as the camera moves.
// Large touches of the brush, and small ones along their border.
float pencilBrush(vec3 worldPos)
{
    return valueNoise3(worldPos * 0.9) * 0.6 + valueNoise3(worldPos * 3.1 + 19.0) * 0.4 - 0.5;
}

// How much of a light a surface takes: 1 in the light, 0 in the shade. Watercolor comic has
// two tones with a soft border. Pencil comic has MH_STYLE(0).x flat ones, and brush (see
// pencilBrush) moves the border of a cast shadow only: on a face the light grazes it would
// otherwise leave stains of the next tone all over it.
float watercolorTone(float nDotL, float shadow, float brush)
{
    if (!pencilComic())
    {
        return smoothstep(-0.05, 0.28, nDotL) * smoothstep(0.2, 0.8, shadow);
    }
    float tones = MH_STYLE(0).x;
    float open = smoothstep(0.2, 0.8, shadow);
    float lit = smoothstep(-0.15, 0.75, nDotL) * open + brush * 0.55 * (1.0 - abs(2.0 * open - 1.0));
    float tone = 0.0;
    for (int k = 1; k < 5; ++k)
    {
        if (float(k) < tones - 0.5)
        {
            float at = float(k) / tones;
            tone += smoothstep(at - 0.025, at + 0.025, lit);
        }
    }
    return tone / max(tones - 1.0, 1.0);
}

// What a light leaves on the surface. The shade is a cool wash over the base color,
// not a darker value of it.
vec3 watercolorWash(float tone)
{
    return mix(MH_STYLE(1).rgb, vec3(1.0), tone);
}

// One layer of pencil strokes. p is in pixels of a 1080-line screen.
float hatchStrokes(vec2 p, vec2 dir, float spacing, float seed)
{
    vec2 n = vec2(-dir.y, dir.x);
    // The hand drifts: each line wanders off its ruler.
    float across = dot(p, n) + (valueNoise(p * 0.012 + seed) - 0.5) * spacing * 1.6;
    float along = dot(p, dir);
    float lineId = floor(across / spacing);
    float f = abs(fract(across / spacing) - 0.5);
    // Each line is a run of strokes of its own length, some left out.
    float run = along / (spacing * 16.0) + hash21(vec2(lineId, seed)) * 9.0;
    float strokeId = floor(run);
    float t = fract(run);
    float key = hash21(vec2(lineId, strokeId) + seed);
    float present = step(0.18, key);
    float taper = smoothstep(0.0, 0.1, t) * (1.0 - smoothstep(0.7, 0.98, t));
    float width = mix(0.1, 0.2, fract(key * 7.3));
    float line = 1.0 - smoothstep(width * 0.55, width, f);
    float graphite = mix(0.5, 1.0, valueNoise(p * 0.7 + seed));
    return line * taper * present * graphite;
}

// Where the drawing sits at this time. The pencil strokes, the waver of the borders and the
// pressure of the line are drawn again together every MH_STYLE(0).y seconds,
// each time somewhere else, like a drawing redone by hand. 0 keeps them still.
float redrawPage(float time)
{
    float interval = MH_STYLE(0).y;
    return interval > 0.0 ? mod(floor(time / interval), 1024.0) : 0.0;
}

vec2 hatchRedraw(float time)
{
    float page = redrawPage(time);
    return vec2(hash21(vec2(page, 3.7)), hash21(vec2(page, 11.3))) * 613.0;
}

// The moment an object is at. key is the number that stays with the object under a pixel
// (albedo.a): each object is drawn again at a moment of its own, not all of them at once.
float watercolorMoment(float time, float key)
{
    return time + key * 37.0;
}

// Pencil over the shade. shade is 0 in the light and 1 where no light reaches;
// occlusion below 1 adds the second layer in the creases.
vec3 watercolorHatch(vec3 display, vec2 uv, vec2 size, float shade, float occlusion, float time)
{
    vec2 p = uv * size * (1080.0 / max(size.y, 1.0)) + hatchRedraw(time);
    float first = hatchStrokes(p, normalize(vec2(1.0, 1.25)), 7.0, 2.7) * smoothstep(0.2, 0.6, shade);
    float crease = clamp((1.0 - occlusion) * 2.5, 0.0, 1.0);
    float second = hatchStrokes(p, normalize(vec2(1.0, 0.4)), 8.0, 9.1) * shade * crease;
    float ink = clamp(first + second * 0.8, 0.0, 1.0);
    return mix(display, display * vec3(0.4, 0.43, 0.6), clamp(ink * 0.72 * MH_STYLE(0).w, 0.0, 1.0));
}

// Scene light to the display range. Each channel saturates by itself, so strong light
// loses its color and ends on the white of the sheet.
vec3 watercolorDisplay(vec3 color)
{
    vec3 display = vec3(1.0) - exp(-max(color, vec3(0.0)) * 1.05);
    float luma = dot(display, vec3(0.299, 0.587, 0.114));
    return mix(display, vec3(1.0), smoothstep(0.78, 1.0, luma) * 0.35);
}

// A little warmth and a little more pigment.
vec3 warmGrade(vec3 color)
{
    color *= vec3(1.03, 1.0, 0.96);
    float luma = dot(color, vec3(0.299, 0.587, 0.114));
    return max(mix(vec3(luma), color, 1.12), vec3(0.0));
}

// How far the line reaches, in pixels: the same share of the screen at any resolution.
float outlineWidth(vec2 size, float outline)
{
    return max(size.y / 1080.0, 1.0) * mix(0.8, 1.4, outline) * MH_STYLE(1).a;
}

// The depth part of the ink line, from the taps right, left, up and down. Depth is reversed,
// close to near / distance: it runs straight across a flat face, so its second difference is
// zero there at any slope, and dividing by the depth makes a step weigh the same near and far.
float outlineDepthLine(float depth, vec4 taps)
{
    float bend = abs(taps.x + taps.y - 2.0 * depth) + abs(taps.z + taps.w - 2.0 * depth);
    return smoothstep(0.05, 0.14, bend / max(depth, 0.000001));
}

// How hard the pencil presses: it lifts along the line and catches the grain of the sheet.
// Where it lifts stays; only the grain it catches changes with each new drawing
// (hatchRedraw), so a line does not flash.
float outlinePressure(vec2 uv, vec2 size, float time)
{
    vec2 p = uv * size * (1080.0 / max(size.y, 1.0));
    return mix(0.55, 1.0, fbm(p * 0.02)) * mix(0.8, 1.0, valueNoise((p + hatchRedraw(time)) * 0.8));
}

// The line over the paint: a dark ink that keeps some of the color under it. The pencil of
// Pencil comic keeps less of it.
vec3 watercolorInk(vec3 display, float edge)
{
    vec3 ink = mix(display * 0.3, MH_STYLE(2).rgb, pencilComic() ? 0.93 : 0.55);
    return mix(display, ink, clamp(edge, 0.0, 1.0) * 0.9);
}

// The material's outline value: 0 draws no line, 0.4 and up a full one. Above that the
// line only gets wider (outlineWidth).
float outlineStrength(float outline)
{
    return smoothstep(0.0, 0.4, outline) * smoothstep(0.0, 0.5, MH_STYLE(1).a);
}

// The sky as a thin wash of its own colour: uneven, with much of the sheet showing through.
// A camera background close to black is no sky to paint, and stays the bare sheet.
vec3 watercolorSky(vec2 uv, vec2 size, vec3 behind)
{
    vec2 q = uv * vec2(size.x / max(size.y, 1.0), 1.0);
    float thin = 0.3 + 0.35 * fbm(q * 2.3 + 7.0);
    float painted = smoothstep(0.04, 0.3, dot(max(behind, vec3(0.0)), vec3(0.299, 0.587, 0.114)));
    return mix(vec3(1.0), mix(watercolorDisplay(behind), vec3(1.0), thin), painted);
}

// The hand is not a ruler: where the picture is read from wanders a pixel or two, so the
// border of every wash and every line wavers. Each object wavers its own way: key, the
// number that stays with the object under the pixel, picks its stretch of the noise, so
// two objects side by side do not move as one sheet. That waver stays where it is. On top
// of it each new drawing of the object (time is its watercolorMoment) lands a little off
// the last one, the whole object as one: the boil, about half a pixel either way at
// MH_STYLE(2).a 1 and none at 0. The offset is in uv.
vec2 watercolorWobble(vec2 uv, vec2 size, float time, float key)
{
    vec2 p = uv * size * (1080.0 / max(size.y, 1.0));
    vec2 own = vec2(key * 977.0, key * 613.0);
    vec2 slow = vec2(valueNoise(p * 0.011 + own + 3.0), valueNoise(p * 0.011 + own + 41.0)) - 0.5;
    vec2 quick = vec2(valueNoise(p * 0.06 + own + 17.0), valueNoise(p * 0.06 + own + 73.0)) - 0.5;
    float page = redrawPage(time);
    vec2 boil = vec2(hash21(vec2(page, key * 255.0 + 1.0)), hash21(vec2(key * 255.0 + 9.0, page))) - 0.5;
    // A pencil line is drawn with a steadier hand than the border of a wash.
    float hand = pencilComic() ? 0.35 : 1.0;
    return ((slow * 4.0 + quick * 1.4) * hand + boil * 1.2 * MH_STYLE(2).a) / 1080.0 *
        vec2(size.y / max(size.x, 1.0), 1.0);
}

// Pigment gathers where a wash stops. This is the border of a cast shadow on a surface
// the light reaches: 1 on the border, 0 on either side of it.
float watercolorCastEdge(float nDotL, float shadow)
{
    float lit = smoothstep(0.2, 0.8, shadow);
    return (1.0 - abs(2.0 * lit - 1.0)) * smoothstep(0.0, 0.3, nDotL);
}

// The same at the border between two colours: albedoStep is how far the albedo around this
// pixel is from its own (0 inside a wash), castEdge the sum of watercolorCastEdge.
vec3 watercolorPool(vec3 display, float albedoStep, float castEdge)
{
    float pool = max(smoothstep(0.06, 0.3, albedoStep) * 0.16, clamp(castEdge, 0.0, 1.0) * 0.14);
    return display * (1.0 - pool);
}

// How much of a surface this far away is left to the sheet. MH_STYLE(0).z is the distance
// at which about half of it is; 0 fades nothing.
float watercolorFade(float dist)
{
    float reach = MH_STYLE(0).z;
    return reach > 0.0 ? 1.0 - exp(-max(dist - reach * 0.15, 0.0) / (reach * 1.25)) : 0.0;
}

// A far surface loses its colour and goes to a pale, cool sheet, as the air does it.
vec3 watercolorDistance(vec3 display, float fade)
{
    float luma = dot(display, vec3(0.299, 0.587, 0.114));
    return mix(display, mix(vec3(luma), vec3(0.95, 0.97, 1.0), 0.6), fade * 0.75);
}

// How many rings of taps cover the widest line of this scene, one every pixel and a half.
// It depends on the scene's setting and the size of the picture only, never on the pixel.
int outlineRings(vec2 size)
{
    float widest = max(size.y / 1080.0, 1.0) * 1.4 * MH_STYLE(1).a;
    return clamp(int(ceil(widest / 1.5)), 1, 6);
}

// The brightest of a lit surface is left unpainted: the bare sheet, with a ragged border
// where the brush stopped. display is the picture in the display range.
vec3 watercolorBare(vec3 display, vec2 uv, vec2 size)
{
    vec2 p = uv * size * (1080.0 / max(size.y, 1.0));
    float luma = dot(display, vec3(0.299, 0.587, 0.114));
    float ragged = luma + (fbm(p * 0.013 + 23.0) - 0.5) * 0.22;
    return mix(display, vec3(1.0), smoothstep(0.8, 0.93, ragged) * 0.75);
}

// Opaque paint keeps its colour in strong light: no pull to the white of the sheet.
vec3 pencilDisplay(vec3 color)
{
    return vec3(1.0) - exp(-max(color, vec3(0.0)) * 1.05);
}

// More pigment than the watercolour, and the same little warmth.
vec3 pencilGrade(vec3 color)
{
    color *= vec3(1.03, 1.0, 0.96);
    float luma = dot(color, vec3(0.299, 0.587, 0.114));
    return max(mix(vec3(luma), color, 1.3), vec3(0.0));
}

// The sky of Pencil comic: painted full in its own colour, with clouds in two flat tones
// and a pencil line around them. dir is the direction of the pixel, upward positive. The
// clouds are drawn on the dome of the sky, so they keep their place as the camera turns,
// and drift slowly round it. Each is a row of round heaps on a flat base, as a painter
// puts them, one to a cell of a grid that goes round the horizon; MH_STYLE(0).w is the
// share of the cells that hold one. 0 paints none, and a background close to black is no
// sky to paint clouds on.
vec3 pencilSky(vec3 behind, vec3 dir, float time)
{
    vec3 sky = pencilGrade(pencilDisplay(behind));
    float cover = MH_STYLE(0).w * smoothstep(0.04, 0.3, dot(max(behind, vec3(0.0)), vec3(0.299, 0.587, 0.114)));
    if (cover <= 0.0 || dir.y <= 0.0)
    {
        return sky;
    }
    // Cells round the horizon, and rows of them going up, flatter than wide.
    float around = 22.0;
    vec2 q = vec2(
        atan(dir.x, dir.z) / 6.2831853 * around + time * 0.003,
        asin(clamp(dir.y, 0.0, 1.0)) / 6.2831853 * around / 0.8);
    // The hand is not a compass.
    q += (vec2(valueNoise(q * 7.0), valueNoise(q * 7.0 + 31.0)) - 0.5) * 0.04;
    vec2 cell = floor(q);
    float dist = 1.0;
    float lift = 0.0;
    float tall = 1.0;
    for (int j = -1; j <= 1; ++j)
    {
        for (int i = -1; i <= 1; ++i)
        {
            vec2 id = cell + vec2(float(i), float(j));
            // Nothing below the horizon, and nothing near the top, where the cells pinch.
            if (id.y < 0.0 || id.y > 3.0)
            {
                continue;
            }
            vec2 key = vec2(mod(id.x, around), id.y);
            if (hash21(key + 3.1) >= cover)
            {
                continue;
            }
            // The low ones are far away, and smaller.
            float size = mix(0.24, 0.42, hash21(key + 7.7)) * mix(0.65, 1.0, id.y / 3.0);
            vec2 at = q - id - vec2(mix(0.3, 0.7, hash21(key + 1.3)), mix(0.2, 0.5, hash21(key + 5.9)));
            float d = 1.0;
            for (int k = 0; k < 4; ++k)
            {
                float side = float(k) - 1.5;
                float r = size * mix(0.36, 0.62, hash21(key + float(k) * 13.7)) * (1.0 - 0.22 * abs(side));
                d = min(d, length(at - vec2(side * size * 0.62, r * 0.7)) - r);
            }
            // The flat base.
            d = max(d, -at.y);
            if (d < dist)
            {
                dist = d;
                lift = at.y;
                tall = size;
            }
        }
    }
    float body = (1.0 - smoothstep(-0.004, 0.004, dist)) * smoothstep(0.02, 0.1, dir.y);
    // The lower part of a cloud is in its own shade, with a brushed border.
    float under = 1.0 - smoothstep(0.3, 0.33, lift / tall + (valueNoise(q * 3.5 + 3.0) - 0.5) * 0.45);
    vec3 cloud = vec3(1.0, 0.985, 0.95) * mix(vec3(1.0), mix(vec3(1.0), MH_STYLE(1).rgb, 0.6), under);
    vec3 painted = mix(sky, cloud, body);
    // The pencil goes round each cloud.
    float rim = body * smoothstep(-0.007, -0.002, dist);
    return watercolorInk(painted, rim * 0.6 * outlineStrength(1.0));
}

// What is behind everything, in the display range and with the line over it. behind is the
// sky or the camera's background, dir the direction of the pixel, time the renderer's
// clock and edge the ink line at this pixel.
vec3 watercolorBackdrop(vec2 uv, vec2 size, vec3 behind, vec3 dir, float time, float edge)
{
    if (pencilComic())
    {
        return watercolorInk(pencilSky(behind, dir, time), edge * 0.6);
    }
    return watercolorInk(warmGrade(watercolorSky(uv, size, behind)), edge * 0.6);
}

// A lit surface, in the display range and with everything the style draws over it. color is
// the sum of the lights; shade and castEdge come from that sum (see the lighting shader),
// washEdge is how far the albedo around the pixel is from its own, fade is watercolorFade,
// moment is watercolorMoment and edge the ink line at this pixel.
vec3 watercolorPicture(
    vec3 color,
    vec2 uv,
    vec2 size,
    float shade,
    float castEdge,
    float washEdge,
    float fade,
    float occlusion,
    float moment,
    float edge)
{
    if (pencilComic())
    {
        vec3 paint = pencilDisplay(color);
        // The shade is painted over the picture too, tone by tone: under a strong ambient
        // light the lights add little, and the shade would not show.
        paint *= mix(vec3(1.0), mix(vec3(1.0), MH_STYLE(1).rgb, 0.7), shade);
        paint = watercolorDistance(paint, fade);
        paint = pencilGrade(paint);
        // The pencil also runs where one colour meets another: the joints of a wall drawn
        // in its texture, the cells of a palette.
        float line = max(edge, smoothstep(0.25, 0.55, washEdge) * 0.55 * outlineStrength(1.0));
        return watercolorInk(paint, line * (1.0 - fade * 0.6));
    }
    // Display range first, then the pencil and the grade. The sheet and its border come in
    // the last pass of the frame (watercolor_paper.glsl).
    vec3 display = watercolorDisplay(color);
    display = watercolorBare(display, uv, size);
    display = watercolorHatch(display, uv, size, shade * (1.0 - fade), occlusion, moment);
    display = watercolorPool(display, washEdge, castEdge);
    display = watercolorDistance(display, fade);
    display = warmGrade(display);
    return watercolorInk(display, edge * (1.0 - fade * 0.6));
}
