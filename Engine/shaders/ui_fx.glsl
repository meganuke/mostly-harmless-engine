// Color-only UI effects. One sample already happened. No UV warp and no
// neighbor tap: those spill into the next atlas sprite or the next glyph.
// op.x is the id, op.y the amount (0..1), op.z the speed (0..8).
// Amount 0 does nothing. The caller clamps into 0..1 after the stack.
// This runs in screen color. Do not inverse-tonemap.

float uiFxHash(vec2 p)
{
    return fract(sin(dot(p, vec2(127.1, 311.7))) * 43758.5453);
}

vec3 uiFxHue(vec3 rgb, float angle)
{
    const vec3 axis = vec3(0.57735027);
    float c = cos(angle);
    float s = sin(angle);
    return rgb * c + cross(axis, rgb) * s + axis * dot(axis, rgb) * (1.0 - c);
}

bool uiFxColorOp(int id)
{
    return id == 2 || id == 6 || id == 7 || id == 8 || id == 10 || id == 11 || id == 18 || id == 21 ||
           id == 22 || id == 23 || id == 42;
}

vec4 uiFxShade(vec4 color, vec4 op, vec3 fxColor, float time)
{
    int id = int(op.x + 0.5);
    float amount = clamp(op.y, 0.0, 1.0);
    float speed = clamp(op.z, 0.0, 8.0);
    if (amount <= 0.0 || !uiFxColorOp(id))
    {
        return color;
    }
    float phase = time * speed;
    if (id == 2)
    {
        float dip = speed <= 0.0 ? 1.0 : (0.5 + 0.5 * sin(phase * 6.2831853));
        color.a *= 1.0 - amount * dip;
        return color;
    }
    if (id == 6)
    {
        color.rgb = uiFxHue(color.rgb, amount * 6.2831853 + phase);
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
    if (id == 18)
    {
        float gate = speed <= 0.0 ? 1.0 : step(0.35, uiFxHash(vec2(floor(phase * 12.0), 3.1)));
        color.a *= mix(1.0, gate, amount);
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
    color.rgb = mix(color.rgb, fxColor, amount);
    return color;
}

vec4 uiFxApply(vec4 color, vec4 fxColor, vec4 op0, vec4 op1, vec4 op2, float time)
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
        color = uiFxShade(color, op0, fxColor.rgb, time);
    }
    if (count > 1)
    {
        color = uiFxShade(color, op1, fxColor.rgb, time);
    }
    if (count > 2)
    {
        color = uiFxShade(color, op2, fxColor.rgb, time);
    }
    color.rgb = clamp(color.rgb, 0.0, 1.0);
    color.a = clamp(color.a, 0.0, 1.0);
    return color;
}
