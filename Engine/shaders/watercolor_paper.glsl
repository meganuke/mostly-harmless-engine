// The sheet of the Watercolor comic style (Watercolor.h), for the last pass of the frame:
// everything drawn, the transparent surfaces and the particles too, sits on the same paper
// and stops at the same border. No texture reads and no settings block here.

float paperHash(vec2 p)
{
    return fract(sin(dot(p, vec2(127.1, 311.7))) * 43758.5453);
}

float paperNoise(vec2 p)
{
    vec2 i = floor(p);
    vec2 f = fract(p);
    float a = paperHash(i);
    float b = paperHash(i + vec2(1.0, 0.0));
    float c = paperHash(i + vec2(0.0, 1.0));
    float d = paperHash(i + vec2(1.0, 1.0));
    vec2 u = f * f * (3.0 - 2.0 * f);
    return mix(mix(a, b, u.x), mix(c, d, u.x), u.y);
}

float paperFbm(vec2 p)
{
    float v = 0.0;
    float a = 0.5;
    for (int i = 0; i < 4; ++i)
    {
        v += a * paperNoise(p);
        p *= 2.03;
        a *= 0.5;
    }
    return v;
}

// Where a sheet's marks sit: the grain, the fibres and the brush of the border are another
// set on each sheet. sheetPage is the number of the sheet.
vec2 paperShift(float sheetPage)
{
    return vec2(paperHash(vec2(sheetPage, 5.3)), paperHash(vec2(sheetPage, 17.9))) * 41.0;
}

// The sheet: close to white, so a lit wash can reach it.
vec3 canvasColor(vec2 uv, float sheetPage)
{
    vec2 at = uv + paperShift(sheetPage);
    float n = paperFbm(at * vec2(22.0, 28.0));
    float fiber = paperFbm(at * vec2(110.0, 9.0) + 3.1);
    float paper = mix(0.9, 1.0, n) * mix(0.96, 1.0, fiber);
    return vec3(paper, paper * 0.985, paper * 0.95);
}

// The sheet left unpainted around the picture: 0 inside, 1 at the border of the screen.
// The wash stops on an uneven line, dragged by the brush. amount is how wide the border
// is: 1 about 7 % of the height of the screen, 0 none at all.
float paperBorder(vec2 uv, vec2 size, float amount, float sheetPage)
{
    float aspect = size.x / max(size.y, 1.0);
    vec2 q = uv * vec2(aspect, 1.0) + paperShift(sheetPage);
    vec2 d = min(uv, vec2(1.0) - uv) * vec2(aspect, 1.0);
    const float corner = 0.22;
    float dist = corner - length(max(vec2(corner) - d, vec2(0.0)));
    float blot = paperFbm(q * 3.2) - 0.5;
    vec2 drag = vec2(q.x + q.y, q.x - q.y);
    float brush = paperFbm(drag * vec2(2.5, 36.0)) - 0.5;
    float wide = max(amount, 0.0001);
    dist += (blot * 0.06 + brush * 0.045) * wide;
    return (1.0 - smoothstep(0.01 * wide, 0.07 * wide, dist)) * step(0.001, amount);
}

// Loose pencil strokes, for the band where the wash stops: 1 on a stroke. p runs in pixels
// of a picture 1080 lines high.
float borderPencil(vec2 uv, vec2 size, float sheetPage)
{
    vec2 p = uv * size * (1080.0 / max(size.y, 1.0)) + paperShift(sheetPage) * 23.0;
    vec2 dir = normalize(vec2(1.0, 1.25));
    vec2 n = vec2(-dir.y, dir.x);
    const float spacing = 9.0;
    float across = dot(p, n) + (paperNoise(p * 0.012 + 5.0) - 0.5) * spacing * 1.6;
    float lineId = floor(across / spacing);
    float f = abs(fract(across / spacing) - 0.5);
    float run = dot(p, dir) / (spacing * 12.0) + paperHash(vec2(lineId, 2.0)) * 9.0;
    float t = fract(run);
    float present = step(0.4, paperHash(vec2(lineId, floor(run))));
    float taper = smoothstep(0.0, 0.1, t) * (1.0 - smoothstep(0.7, 0.98, t));
    float line = 1.0 - smoothstep(0.06, 0.15, f);
    return line * taper * present * mix(0.5, 1.0, paperNoise(p * 0.7));
}

// The picture on one sheet. The wash thins out to the bare sheet at the border, and the
// grain of the paper shows through the paint.
vec3 paintedSheet(vec3 display, vec2 uv, vec2 size, float amount, float sheetPage)
{
    float border = paperBorder(uv, size, amount, sheetPage);
    vec3 painted = mix(clamp(display, 0.0, 1.0), vec3(1.0), border);
    // Where the wash gives out the pencil of the sketch under it shows.
    float sketch = borderPencil(uv, size, sheetPage) * border * (1.0 - border) * 4.0;
    painted = mix(painted, painted * vec3(0.5, 0.5, 0.57), sketch * 0.55);
    // Pigment settles in the grain of the sheet, and a dark wash carries more of it: the
    // grain shows three times as much under a dark colour as under a pale one.
    float dark = 1.0 - dot(painted, vec3(0.299, 0.587, 0.114));
    return painted * pow(canvasColor(uv, sheetPage), vec3(1.0 + 2.0 * dark));
}

// The finished picture on its sheet. sheet is 0 under another style, which leaves the
// picture as it is. Otherwise it is the one number watercolorSheet (Watercolor.h) packs:
// 4 * (32 * the number of the sheet + how far the picture has come onto it, 0 to 31) plus
// 1 plus the scene's vignette. The picture is taken to a new sheet every few seconds, and
// for a moment it shows on both.
vec3 watercolorSheet(vec3 display, vec2 uv, vec2 size, float sheet)
{
    if (sheet < 0.5)
    {
        return display;
    }
    float code = floor(sheet / 4.0);
    float amount = sheet - 4.0 * code - 1.0;
    float sheetPage = floor(code / 32.0);
    float arrived = smoothstep(0.0, 1.0, (code - 32.0 * sheetPage) / 31.0);
    vec3 now = paintedSheet(display, uv, size, amount, sheetPage);
    if (arrived >= 0.999)
    {
        return now;
    }
    vec3 before = paintedSheet(display, uv, size, amount, mod(sheetPage + 63.0, 64.0));
    return mix(before, now, arrived);
}
