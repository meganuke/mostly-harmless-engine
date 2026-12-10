// One sprite texture, one pass, at most three effects. op.x is the id,
// op.y the amount (0..1), op.z the speed (0..8). Amount 0 does nothing.
// UV effects run before the sample. Color effects run after it.

float spriteHash(vec2 p)
{
    return fract(sin(dot(p, vec2(127.1, 311.7))) * 43758.5453);
}

vec2 spriteHash2(vec2 p)
{
    return vec2(spriteHash(p), spriteHash(p + vec2(19.19, 47.17)));
}

vec2 spriteTexel(sampler2D tex)
{
    vec2 size = vec2(textureSize(tex, 0));
    size = max(size, vec2(1.0));
    return 1.0 / size;
}

float spriteNeighborMax(sampler2D tex, vec2 uv, vec2 stepUv)
{
    float n = 0.0;
    n = max(n, texture(tex, uv + vec2(stepUv.x, 0.0)).a);
    n = max(n, texture(tex, uv - vec2(stepUv.x, 0.0)).a);
    n = max(n, texture(tex, uv + vec2(0.0, stepUv.y)).a);
    n = max(n, texture(tex, uv - vec2(0.0, stepUv.y)).a);
    n = max(n, texture(tex, uv + stepUv).a);
    n = max(n, texture(tex, uv - stepUv).a);
    n = max(n, texture(tex, uv + vec2(stepUv.x, -stepUv.y)).a);
    n = max(n, texture(tex, uv + vec2(-stepUv.x, stepUv.y)).a);
    return n;
}

float spriteNeighborMin(sampler2D tex, vec2 uv, vec2 stepUv)
{
    float n = 1.0;
    n = min(n, texture(tex, uv + vec2(stepUv.x, 0.0)).a);
    n = min(n, texture(tex, uv - vec2(stepUv.x, 0.0)).a);
    n = min(n, texture(tex, uv + vec2(0.0, stepUv.y)).a);
    n = min(n, texture(tex, uv - vec2(0.0, stepUv.y)).a);
    n = min(n, texture(tex, uv + stepUv).a);
    n = min(n, texture(tex, uv - stepUv).a);
    n = min(n, texture(tex, uv + vec2(stepUv.x, -stepUv.y)).a);
    n = min(n, texture(tex, uv + vec2(-stepUv.x, stepUv.y)).a);
    return n;
}

vec3 spriteHue(vec3 rgb, float angle)
{
    const vec3 axis = vec3(0.57735027);
    float c = cos(angle);
    float s = sin(angle);
    return rgb * c + cross(axis, rgb) * s + axis * dot(axis, rgb) * (1.0 - c);
}

bool spriteFxMovesUv(int id)
{
    return id == 9 || id == 25 || id == 26 || id == 27 || id == 30 || id == 31 || id == 32 || id == 33 ||
           id == 34 || id == 35 || id == 36 || id == 37 || id == 38 || id == 39 || id == 40 || id == 41;
}

vec2 spriteFxWarp(vec2 uv, vec4 op, float time)
{
    int id = int(op.x + 0.5);
    float amount = clamp(op.y, 0.0, 1.0);
    float speed = clamp(op.z, 0.0, 8.0);
    if (amount <= 0.0 || !spriteFxMovesUv(id))
    {
        return uv;
    }
    float phase = time * speed;
    if (id == 9)
    {
        float cells = mix(96.0, 6.0, amount);
        return (floor(uv * cells) + vec2(0.5)) / cells;
    }
    if (id == 25)
    {
        uv.x += sin(uv.y * 18.0 + phase * 3.0) * amount * 0.06;
        return uv;
    }
    if (id == 26)
    {
        vec2 d = uv - vec2(0.5);
        float r = length(d);
        float mag = sin(r * 28.0 - phase * 4.0) * amount * 0.045;
        uv += (r > 0.0001 ? d / r : vec2(0.0)) * mag;
        return uv;
    }
    if (id == 27)
    {
        float slide = speed <= 0.0 ? 1.0 : sin(phase);
        float rise = speed <= 0.0 ? 0.0 : cos(phase * 0.8);
        uv += vec2(amount * 0.2 * slide, amount * 0.2 * rise);
        return uv;
    }
    if (id == 30)
    {
        uv += vec2(phase * amount * 0.25, phase * amount * 0.05);
        return uv;
    }
    if (id == 31)
    {
        float pulse = speed <= 0.0 ? 1.0 : (0.5 + 0.5 * sin(phase));
        float scale = mix(1.0, 0.35, amount * pulse);
        return (uv - vec2(0.5)) * scale + vec2(0.5);
    }
    if (id == 32)
    {
        vec2 cell = floor(uv * mix(4.0, 16.0, amount));
        vec2 n = spriteHash2(cell + floor(phase * 3.0));
        uv += (n - vec2(0.5)) * amount * 0.08;
        return uv;
    }
    if (id == 33)
    {
        uv += vec2(sin(uv.y * 8.0 + phase), cos(uv.x * 8.0 - phase * 0.7)) * amount * 0.05;
        return uv;
    }
    if (id == 34)
    {
        vec2 d = uv - vec2(0.5);
        float spin = speed <= 0.0 ? 1.0 : sin(phase);
        float ang = amount * 2.2 * spin * (1.0 - clamp(length(d) * 2.0, 0.0, 1.0));
        float c = cos(ang);
        float s = sin(ang);
        return vec2(0.5) + vec2(c * d.x - s * d.y, s * d.x + c * d.y);
    }
    if (id == 35)
    {
        vec2 d = uv - vec2(0.5);
        float ang = amount * (speed <= 0.0 ? 1.5707963 : phase);
        float c = cos(ang);
        float s = sin(ang);
        return vec2(0.5) + vec2(c * d.x - s * d.y, s * d.x + c * d.y);
    }
    if (id == 36)
    {
        vec2 d = uv - vec2(0.5);
        return vec2(0.5) + d * (1.0 + amount * dot(d, d) * 2.5);
    }
    if (id == 37)
    {
        vec2 d = uv - vec2(0.5);
        float k = 1.0 - amount * 0.75 * clamp(1.0 - length(d) * 2.0, 0.0, 1.0);
        return vec2(0.5) + d * k;
    }
    if (id == 38)
    {
        vec2 n = spriteHash2(vec2(floor(phase * 18.0), 2.0));
        uv += (n - vec2(0.5)) * amount * 0.05;
        return uv;
    }
    if (id == 39)
    {
        vec2 d = uv - vec2(0.5);
        float ang = atan(d.y, d.x) / 6.2831853 + 0.5;
        vec2 polarUv = vec2(ang, length(d) * 2.0);
        return mix(uv, polarUv, amount);
    }
    if (id == 40)
    {
        uv.x += sin(phase + uv.y * 2.0) * amount * 0.18 * uv.y;
        return uv;
    }
    vec2 n = spriteHash2(uv * 48.0 + floor(max(phase, 0.0) * 8.0));
    uv += (n - vec2(0.5)) * amount * 0.025;
    return uv;
}

vec4 spriteFxShade(sampler2D tex, vec2 uv, vec4 color, vec4 tint, vec4 op, vec3 fxColor, float time)
{
    int id = int(op.x + 0.5);
    float amount = clamp(op.y, 0.0, 1.0);
    float speed = clamp(op.z, 0.0, 8.0);
    if (amount <= 0.0 || id == 0 || spriteFxMovesUv(id))
    {
        return color;
    }
    float phase = time * speed;
    vec2 texel = spriteTexel(tex);
    if (id == 1)
    {
        float nmin = spriteNeighborMin(tex, uv, texel * (1.0 + amount * 2.0));
        float edge = clamp(color.a - nmin, 0.0, 1.0);
        float partial = smoothstep(0.02, 0.35, color.a) * (1.0 - smoothstep(0.55, 0.95, color.a));
        float glow = max(edge, partial);
        color.rgb += fxColor * glow * amount;
        color.a = max(color.a, glow * amount * 0.45);
        return color;
    }
    if (id == 2)
    {
        float dip = speed <= 0.0 ? 1.0 : (0.5 + 0.5 * sin(phase * 6.2831853));
        color.a *= 1.0 - amount * dip;
        return color;
    }
    if (id == 3)
    {
        float n = spriteNeighborMax(tex, uv, texel * (amount * 3.0));
        if (color.a < 0.05 && n > 0.15)
        {
            color = vec4(fxColor, 1.0);
        }
        return color;
    }
    if (id == 4)
    {
        float n = spriteNeighborMax(tex, uv, texel * (amount * 2.0));
        if (color.a < 0.05)
        {
            color = vec4(fxColor, n * amount);
        }
        return color;
    }
    if (id == 5)
    {
        float nmin = spriteNeighborMin(tex, uv, texel * (1.0 + amount * 2.0));
        float edge = clamp(color.a - nmin, 0.0, 1.0);
        color.rgb = mix(color.rgb, fxColor, edge * amount);
        return color;
    }
    if (id == 6)
    {
        float angle = amount * 6.2831853 + phase;
        color.rgb = spriteHue(color.rgb, angle);
        return color;
    }
    if (id == 7)
    {
        float pulse = speed <= 0.0 ? 1.0 : abs(sin(phase * 6.2831853));
        color.rgb = mix(color.rgb, fxColor, amount * pulse);
        return color;
    }
    if (id == 8)
    {
        color.rgb = mix(color.rgb, vec3(1.0) - color.rgb, amount);
        return color;
    }
    if (id == 10)
    {
        float y = dot(color.rgb, vec3(0.299, 0.587, 0.114));
        color.rgb = mix(color.rgb, vec3(y), amount);
        return color;
    }
    if (id == 11)
    {
        float levels = mix(12.0, 2.0, amount);
        color.rgb = clamp(floor(color.rgb * levels) / levels, 0.0, 1.0);
        return color;
    }
    if (id == 12)
    {
        vec2 o = texel * (1.0 + amount * 2.0);
        vec4 sum = texture(tex, uv);
        sum += texture(tex, uv + vec2(o.x, 0.0));
        sum += texture(tex, uv - vec2(o.x, 0.0));
        sum += texture(tex, uv + vec2(0.0, o.y));
        sum += texture(tex, uv - vec2(0.0, o.y));
        sum = (sum * 0.2) * tint;
        return mix(color, sum, amount);
    }
    if (id == 13)
    {
        vec2 o = vec2(texel.x * amount * 4.0, 0.0);
        vec4 sum = texture(tex, uv) * tint;
        sum += texture(tex, uv + o) * tint;
        sum += texture(tex, uv + o * 2.0) * tint;
        sum += texture(tex, uv - o) * tint;
        return mix(color, sum * 0.25, amount);
    }
    if (id == 14)
    {
        vec4 ghost = texture(tex, uv + vec2(0.035 * amount, -0.01 * amount)) * tint;
        color.rgb = mix(color.rgb, ghost.rgb, amount * 0.55);
        color.a = max(color.a, ghost.a * amount * 0.65);
        return color;
    }
    if (id == 15)
    {
        float scan = 0.55 + 0.45 * sin(uv.y * 80.0 + phase * 10.0);
        color.rgb = mix(color.rgb, fxColor * scan, amount * 0.85);
        color.a *= mix(1.0, 0.55 + 0.45 * scan, amount);
        return color;
    }
    if (id == 16)
    {
        vec2 off = texel * (amount * 3.0);
        float r = texture(tex, uv + off).r * tint.r;
        float b = texture(tex, uv - off).b * tint.b;
        color.r = mix(color.r, r, amount);
        color.b = mix(color.b, b, amount);
        return color;
    }
    if (id == 17)
    {
        float slice = floor(uv.y * mix(8.0, 24.0, amount));
        float tick = floor(phase * 8.0);
        float gate = step(0.72, spriteHash(vec2(slice, tick)));
        vec2 shifted = uv;
        shifted.x += (spriteHash(vec2(slice, tick + 4.0)) - 0.5) * amount * 0.2 * gate;
        vec4 glitched = texture(tex, shifted) * tint;
        return mix(color, glitched, gate * amount);
    }
    if (id == 18)
    {
        float gate = speed <= 0.0 ? 1.0 : step(0.35, spriteHash(vec2(floor(phase * 12.0), 3.1)));
        color.a *= mix(1.0, gate, amount);
        return color;
    }
    if (id == 19)
    {
        vec4 shadow = texture(tex, uv + vec2(-0.06, -0.05) * amount);
        if (color.a < 0.08 && shadow.a > 0.15)
        {
            color = vec4(fxColor * 0.25, shadow.a * amount);
        }
        return color;
    }
    if (id == 20)
    {
        float d = abs(fract(uv.x + uv.y + phase * 0.25) - 0.15);
        float band = 1.0 - smoothstep(0.0, 0.04, d);
        color.rgb += fxColor * band * amount;
        return color;
    }
    if (id == 21)
    {
        float contrast = 1.0 + amount * 1.5;
        color.rgb = clamp((color.rgb - vec3(0.5)) * contrast + vec3(0.5), 0.0, 1.0);
        return color;
    }
    if (id == 22)
    {
        if (color.a < amount)
        {
            color.a = 0.0;
        }
        return color;
    }
    if (id == 23)
    {
        float steps = mix(8.0, 2.0, amount);
        color.a = floor(color.a * steps + 0.5) / steps;
        return color;
    }
    if (id == 24)
    {
        color.rgb = mix(color.rgb, fxColor, clamp(uv.y, 0.0, 1.0) * amount);
        return color;
    }
    if (id == 28)
    {
        if (amount >= 1.0 || uv.x > 1.0 - amount)
        {
            color.a = 0.0;
        }
        return color;
    }
    if (id == 29)
    {
        vec2 d = uv - vec2(0.5);
        float ang = atan(d.y, d.x) / 6.2831853 + 0.5;
        if (fract(ang) > amount)
        {
            color.a = 0.0;
        }
        return color;
    }
    color.rgb = mix(color.rgb, fxColor, amount);
    return color;
}

vec4 spriteFxApply(sampler2D tex, vec2 uv, vec4 tint, vec4 fxColor, vec4 op0, vec4 op1, vec4 op2, float time)
{
    int count = int(fxColor.a + 0.5);
    if (count < 0)
    {
        count = 0;
    }
    if (count > 3)
    {
        count = 3;
    }
    if (count > 0)
    {
        uv = spriteFxWarp(uv, op0, time);
    }
    if (count > 1)
    {
        uv = spriteFxWarp(uv, op1, time);
    }
    if (count > 2)
    {
        uv = spriteFxWarp(uv, op2, time);
    }
    vec4 color = texture(tex, uv) * tint;
    if (count > 0)
    {
        color = spriteFxShade(tex, uv, color, tint, op0, fxColor.rgb, time);
    }
    if (count > 1)
    {
        color = spriteFxShade(tex, uv, color, tint, op1, fxColor.rgb, time);
    }
    if (count > 2)
    {
        color = spriteFxShade(tex, uv, color, tint, op2, fxColor.rgb, time);
    }
    return color;
}
