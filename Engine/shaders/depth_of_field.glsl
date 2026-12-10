// Depth of field in one pass over the lit picture, before the tonemap. What lies at the
// camera's focus distance is sharp, and so is a band of metres either side of it. Past
// the band a pixel is blurred over a disc that grows with the distance, up to the
// camera's widest blur.
//
// The parent defines mhDofDistance(uv): the metres along the view to what the pixel at
// uv shows. focus is the camera's settings: x the focus distance, y the metres either
// side that stay sharp, z the metres past those over which the blur grows to its widest,
// w the radius of the widest blur in pixels of this target. nearRange is z for what is
// nearer than the focus (DepthOfFieldSettings::nearBlurRange), 0 for the same.
//
// Each pixel looks at a fixed spiral of taps over the widest disc and takes a tap only
// if that tap's own blur reaches it: a blurred thing spreads over what is next to it,
// and a sharp thing does not. A tap behind the pixel is held to twice the pixel's own
// blur, so a soft background does not leak over the edge of a sharp figure in front.
//
// The taps are what the pass costs: each is a read of the picture and a read of the
// depth. A wider disc needs more of them to stay covered, about one for each pixel and a
// bit of its area, so a camera pays for the blur it asks for: 16 at the least, 32 for a
// radius of 6 pixels, and kDofTaps at the most, from a radius of 8.5 on.
const int kDofTaps = 64;

// How a tap of the picture is read. The parent may define it: WebGPU names the level,
// because its shading language takes no implicit one inside a loop.
#ifndef MH_DOF_COLOR
#define MH_DOF_COLOR(tex, uv) texture(tex, uv)
#endif

// The radius of the blur of something that far away, in pixels.
float mhDofRadius(float distance, vec4 focus, float nearRange)
{
    float away = abs(distance - focus.x) - focus.y;
    float range = (distance < focus.x && nearRange > 0.0) ? nearRange : focus.z;
    return clamp(away / max(range, 0.001), 0.0, 1.0) * focus.w;
}

vec3 mhDepthOfField(sampler2D color, vec2 uv, vec2 invResolution, vec4 focus, float nearRange)
{
    vec3 sum = MH_DOF_COLOR(color, uv).rgb;
    if (focus.w < 0.5)
    {
        return sum;
    }
    float centreDistance = mhDofDistance(uv);
    float centreRadius = mhDofRadius(centreDistance, focus, nearRange);
    int taps = clamp(int(focus.w * focus.w * 0.9 + 0.5), 16, kDofTaps);
    float total = 1.0;
    for (int i = 0; i < kDofTaps; ++i)
    {
        if (i >= taps)
        {
            break;
        }
        // A golden-angle spiral: the taps cover the disc evenly.
        float reach = sqrt((float(i) + 0.5) / float(taps)) * focus.w;
        float angle = float(i) * 2.39996323;
        vec2 tapUv = uv + vec2(cos(angle), sin(angle)) * reach * invResolution;
        float tapDistance = mhDofDistance(tapUv);
        float tapRadius = mhDofRadius(tapDistance, focus, nearRange);
        if (tapDistance > centreDistance)
        {
            tapRadius = min(tapRadius, centreRadius * 2.0);
        }
        // A tap that does not reach this pixel counts as the average so far.
        float covers = smoothstep(reach - 0.5, reach + 0.5, tapRadius);
        sum += mix(sum / total, MH_DOF_COLOR(color, tapUv).rgb, covers);
        total += 1.0;
    }
    return sum / total;
}
