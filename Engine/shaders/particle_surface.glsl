// What a particle card adds to "texture times colour". Needs gt_tonemap.glsl before it.
//
// The emitter sends three things per card in vertex fields a card has no use for
// (ParticleEmitter::shaderExtras). They are written to survive the packed vertex of OpenGL
// and Vulkan (GpuVertex.h: 10 bits a channel for the normal and the tangent, 8 for the
// sign), and the vertex shader hands them on flat.
//   frameStep  the normal. xy: from this frame's cell of the sheet to the next one's.
//              z * 511 is a whole number: 32 * (edge width in 30ths, 0..15) + (how far
//              between the two frames the card is, in 31sts, 0..31).
//   edge       the tangent: the colour of the dissolve's edge times its intensity, over 8.
//   cardSign   the bitangent sign. Times 127 it is a whole number from -120 to 120: the
//              dissolve threshold in 240ths, less 120. A mesh drawn with this shader has
//              its own sign there, 127 or -127, which is outside that and reads as
//              "nothing sent".
// Emission is not here: the emitter multiplies the colour, which may go past 1.
//
// texel is the texture at the card's coordinate; next is the texture at the next frame's
// (the same texel when the card is not between two). Returns the premultiplied colour for
// the HDR buffer: the authored colour goes through the inverse of the tonemap so that a
// fully covered particle comes back out as it was authored; a colour past 1 keeps what it
// has over 1 as light.

// The whole number a packed channel holds. A quarter is added before the floor because
// OpenGL before 4.2 decodes a code c as (2c + 1) / (2^b - 1), half a step above c.
float mhParticleCode(float value, float scale)
{
    return floor(value * scale + 0.25);
}

bool mhParticleSent(float cardSign)
{
    return abs(mhParticleCode(cardSign + 1.0, 127.0) - 127.0) <= 120.0;
}

// How far between its two frames the card is, 0 when it shows one alone.
float mhParticleFrameBlend(vec3 frameStep, float cardSign)
{
    if (!mhParticleSent(cardSign))
    {
        return 0.0;
    }
    float code = mhParticleCode(frameStep.z, 511.0);
    return (code - floor(code / 32.0) * 32.0) / 31.0;
}

vec4 mhParticleSurface(vec4 texel, vec4 next, vec4 colour, vec3 frameStep, vec3 edge, float cardSign)
{
    float width = 0.0;
    float threshold = 0.0;
    float blend = 0.0;
    if (mhParticleSent(cardSign))
    {
        float code = mhParticleCode(frameStep.z, 511.0);
        float widthCode = floor(code / 32.0);
        blend = (code - widthCode * 32.0) / 31.0;
        width = widthCode / 30.0;
        threshold = (mhParticleCode(cardSign + 1.0, 127.0) - 127.0 + 120.0) / 240.0;
    }
    vec4 surface = mix(texel, next, blend);
    vec4 albedo = surface * colour;
    float peak = max(1.0, max(albedo.r, max(albedo.g, albedo.b)));
    vec3 rgb = gtTonemapInverse(albedo.rgb / peak) * peak;
    float alpha = clamp(albedo.a, 0.0, 1.0);
    if (threshold > 0.0)
    {
        // Cut where the texture's own alpha is under the threshold. What is left just
        // above the cut takes the edge colour; the edge grows in with the threshold, so a
        // card that has not begun to dissolve has none on its soft rim.
        alpha *= smoothstep(threshold, threshold + 0.02, surface.a);
        if (width > 0.0)
        {
            float rim = 1.0 - smoothstep(threshold, threshold + width, surface.a);
            rgb = mix(rgb, edge * 8.0, rim * min(1.0, threshold / width));
        }
    }
    return vec4(rgb * alpha, alpha);
}

// Soft particles: how much of a card is left where it nears what is drawn behind it.
// softDistance is the emitter's, in metres (0: off; it comes in the draw's dissolve
// amount, which a card has no other use for). sceneDepth is the depth buffer under this
// pixel (reverse Z: 0 is the sky, which fades nothing); sceneWorld is where that depth is
// and fragWorld where the card is, both on the pixel's view ray.
float mhParticleSoft(float softDistance, float sceneDepth, vec3 sceneWorld, vec3 fragWorld)
{
    if (softDistance <= 0.0 || sceneDepth <= 0.000001)
    {
        return 1.0;
    }
    return clamp(length(sceneWorld - fragWorld) / softDistance, 0.0, 1.0);
}

// The second texture (ParticleEmitter::SecondTexture). op is (how, strength, 0, 0), how
// being 0 for none; place is (scale u, scale v, offset u, offset v) on the card's own
// coordinate. Both come in the draw's sprite effect block, which a card has no other use
// for (RenderSystem::tagSecondTexture).
//   1 mask      the card's alpha times the second's red times its alpha
//   2 multiply  the colour and alpha times the second's
//   3 add       the second's colour added
//   4 subtract  the second's colour taken away
//   5 blend     the second's colour over the card's, by the second's alpha
//   6 distort   the second's red and green push the first texture's coordinate
// A texture from a file is read as sRGB. Where the second texture is data and not a colour
// (a mask's red, the push of a distortion) it is wanted as it was painted: a middle grey
// is a half.
vec3 mhParticleAsPainted(vec3 linear)
{
    vec3 value = max(linear, vec3(0.0));
    return mix(value * 12.92, 1.055 * pow(value, vec3(1.0 / 2.4)) - 0.055, step(vec3(0.0031308), value));
}

vec2 mhParticleSecondUv(vec2 uv, vec4 place)
{
    return uv * place.xy + place.zw;
}

// How far the first texture's coordinate is pushed (how 6), zero for any other.
vec2 mhParticleDistort(vec4 second, vec4 op)
{
    if (abs(op.x - 6.0) > 0.5)
    {
        return vec2(0.0);
    }
    return (mhParticleAsPainted(second.rgb).rg - vec2(0.5)) * (2.0 * op.y);
}

vec4 mhParticleSecond(vec4 texel, vec4 second, vec4 op)
{
    float how = floor(op.x + 0.5);
    float strength = clamp(op.y, 0.0, 1.0);
    if (how == 1.0)
    {
        texel.a *= mix(1.0, mhParticleAsPainted(second.rgb).r * second.a, strength);
    }
    else if (how == 2.0)
    {
        texel *= mix(vec4(1.0), second, strength);
    }
    else if (how == 3.0)
    {
        texel.rgb += second.rgb * (second.a * op.y);
    }
    else if (how == 4.0)
    {
        texel.rgb = max(texel.rgb - second.rgb * (second.a * op.y), vec3(0.0));
    }
    else if (how == 5.0)
    {
        texel.rgb = mix(texel.rgb, second.rgb, second.a * strength);
    }
    return texel;
}
