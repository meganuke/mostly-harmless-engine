#version 450
#extension GL_EXT_samplerless_texture_functions : require
// Two screen pixels outside the mask. The object's own pixels stay untouched.
// The mask stores the color the user picked, a display value. The target holds what the
// shaders put out, which is encoded for the display when the frame is presented, as an sRGB
// swapchain does, so the color is decoded here (outline_ring.frag does the same).

layout(location = 0) in vec2 vUv;
layout(location = 0) out vec4 fragColor;

layout(set = 0, binding = 0) uniform texture2D uMask;

vec3 mhDisplayToLinear(vec3 value)
{
    vec3 low = value / 12.92;
    vec3 high = pow((value + 0.055) / 1.055, vec3(2.4));
    return mix(low, high, step(vec3(0.04045), value));
}

void main()
{
    // The mask lines up with the HDR picture, which the tonemap reads with Y flipped.
    ivec2 size = textureSize(uMask, 0);
    ivec2 pixel = ivec2(vec2(vUv.x, 1.0 - vUv.y) * vec2(size));
    if (pixel.x < 0 || pixel.y < 0 || pixel.x >= size.x || pixel.y >= size.y)
    {
        fragColor = vec4(0.0);
        return;
    }
    if (texelFetch(uMask, pixel, 0).a > 0.5)
    {
        fragColor = vec4(0.0);
        return;
    }

    vec3 found = vec3(0.0);
    int best = 99;
    for (int y = -2; y <= 2; ++y)
    {
        for (int x = -2; x <= 2; ++x)
        {
            int dist2 = x * x + y * y;
            if (dist2 == 0 || dist2 > 4 || dist2 >= best)
            {
                continue;
            }
            ivec2 samplePixel = pixel + ivec2(x, y);
            if (samplePixel.x < 0 || samplePixel.y < 0 || samplePixel.x >= size.x || samplePixel.y >= size.y)
            {
                continue;
            }
            vec4 sampleColor = texelFetch(uMask, samplePixel, 0);
            if (sampleColor.a > 0.5)
            {
                best = dist2;
                found = sampleColor.rgb;
            }
        }
    }
    float hit = best < 99 ? 1.0 : 0.0;
    fragColor = vec4(mhDisplayToLinear(found) * hit, hit);
}
