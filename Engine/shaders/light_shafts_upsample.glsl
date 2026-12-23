// The second half of the scene's light shafts (LightShafts.h, light_shafts.glsl): the
// full-size pass brings the half-size march up to the picture. It reads nothing else, so it
// stands alone; the march's parent includes it too, for kShaftOpenRay.

// The farthest the march goes into the background, where the ray meets nothing: the
// shafts' own distance caps it.
const float kShaftOpenRay = 10000.0;

// The parent defines MH_SHAFTS_TEXTURE, the half-size picture: a sampler2D, or on WebGPU a
// texture2D, which texelFetch reads with no sampler.
// The march's parent defines none and takes kShaftOpenRay alone.
#ifdef MH_SHAFTS_TEXTURE
// The shafts of a full-size pixel at uv in the half-size picture (rgb the light, a the length
// of the ray its texel walked, in metres), dist the length of this pixel's own ray. A tent
// over the 4 x 4 texels around it, each weighed by how near its ray's length is to this
// one's, so the light of the background does not run over the edge of what stands in front
// of it, nor that of a near wall over what is behind. Where no texel is near, the nearest.
vec3 mhShaftsUpsample(vec2 uv, float dist)
{
    ivec2 size = textureSize(MH_SHAFTS_TEXTURE, 0);
    vec2 pos = uv * vec2(size) - 0.5;
    ivec2 corner = ivec2(floor(pos)) - 1;
    vec3 sum = vec3(0.0);
    float weight = 0.0;
    vec3 nearest = vec3(0.0);
    float nearestGap = 1e30;
    for (int y = 0; y < 4; ++y)
    {
        for (int x = 0; x < 4; ++x)
        {
            ivec2 texel = clamp(corner + ivec2(x, y), ivec2(0), size - 1);
            vec4 s = texelFetch(MH_SHAFTS_TEXTURE, texel, 0);
            vec2 apart = abs(vec2(corner + ivec2(x, y)) - pos);
            float tent = max(2.0 - apart.x, 0.0) * max(2.0 - apart.y, 0.0);
            float gap = abs(s.a - dist) / max(dist, 0.001);
            float w = tent * exp(-gap * 20.0);
            sum += s.rgb * w;
            weight += w;
            if (gap < nearestGap)
            {
                nearestGap = gap;
                nearest = s.rgb;
            }
        }
    }
    return weight > 0.0001 ? sum / weight : nearest;
}

// What the pass adds to a pixel. Where the march took light from the fog, the amount is
// under 0, and at the edge of something near it may be the shade of the far side: it never
// takes more than the fog gave this pixel. The parent includes fog.glsl first. worldPos is
// the pixel's surface, or a point a metre along its ray when it is the background.
vec3 mhShaftsOverFog(vec3 added, vec3 worldPos, bool background)
{
    if (min(added.r, min(added.g, added.b)) >= 0.0)
    {
        return added;
    }
    vec4 fog = mhFog(worldPos, background);
    return max(added, -fog.rgb * fog.a);
}
#endif
