// Temporal anti-aliasing: the resolve and the sharpen that follows it.
//
// The camera projection moves by a part of a pixel every frame (TemporalJitter.h), so
// over eight frames each pixel is sampled at eight places inside itself. The resolve
// blends this frame into a history that holds the frames before it: that is where
// the extra samples add up, on edges and inside shading alike.
//
// currentColor is this frame after the tonemap, display linear. historyColor is the
// last result, RGBA16F. Eight bits stall the blend, because a tenth of a small
// difference rounds to nothing and the picture stops converging.
//
// The history is read where this pixel's surface was one frame ago. Red and green of
// the velocity image are the previous uv of a mesh the motion pass drew, with this
// frame's jitter already on it, and red under -0.5 where it drew nothing. The pass draws
// the meshes whose world matrix or pose changed: a skinned vertex's previous position is
// its bind position under the previous frame's palette, so a limb that moves while its
// node stands still is placed exactly, like anything else that moves. Blue and alpha
// belong to motion blur and are not read here.
// Every other pixel is reprojected from depth with matrices that carry no jitter, so
// under a still camera a pixel reads its own history texel and the history is never
// resampled. The renderer says when the camera has not moved at all (historyValid 2):
// the pixel then takes its own place without the arithmetic, whose rounding would
// call it a hundredth of a pixel away. Depth and velocity come from
// the nearest of the pixel and its four neighbours, so the edge of a thing in front
// follows that thing and not what is behind it.
//
// There is no history depth. A history color outside the spread of the current 3x3
// block is pulled back to it (variance clip in YCoCg). That is what removes a ghost.
//
// Render scale. The current frame, its depth and its velocity may be smaller than the
// history, which is always the size of the picture. The resolve then also brings the
// frame up. A pixel of the picture finds the place the jitter moved its surface to in
// the frame (jitterUv) and takes the texel nearest to it: its colour, its depth, its
// velocity and its 3x3 block. The frame has a real sample only at its texel centres,
// and those land on a different part of the picture's pixel every frame. So the frame
// counts by how near that sample fell: in full when it fell on the pixel, hardly at all
// a pixel away. Over a cycle each pixel is built from the samples taken on it, which is
// what a frame drawn at the size of the picture would have had. A still pixel never
// reads the frame between its texels: that is a blur, and it would be blended in every
// frame. A pixel whose history moves does. Its history is resampled every frame and
// softens a little each time, and with only the samples that fall on it, it would be
// refreshed too seldom to stay sharp: fine detail on a thing that moves would melt. So
// under motion the pixel is refreshed as much as at a scale of 1, the part its own
// sample does not give coming from the frame read between texels. A pixel the motion
// pass drew is treated the same: its place is as exact as the camera's.
// At a scale of 1 none of this changes anything: the place is the texel centre.
//
// Include temporal_resolve.glsl first: uvDepthFromClip comes from there.

// Share of the current frame in a still pixel, and in one that moves fast.
const float kTaaBlend = 0.1;
const float kTaaBlendMoving = 0.2;
const float kTaaMovingPx = 16.0;
// Half-width of the clip box, in standard deviations of the 3x3 block.
const float kTaaClipSigma = 1.25;
// Under render scale: the least a frame counts on a pixel none of its samples fell near,
// so a pixel is never left on its history alone, and the most any frame counts.
const float kTaaUpscaleFloor = 0.05;
const float kTaaUpscaleBlendMax = 0.5;
// Under render scale: the motion, in pixels of the picture per frame, from which a
// pixel counts as moving in full. Small: what matters is that the history is resampled
// at all, and a still camera gives an exact zero.
const float kTaaUpscaleMovingPx = 0.02;
// How much of the detail the resolve softens the present pass puts back (taaSharpen).
const float kTaaSharpen = 0.5;

vec3 taaToYCoCg(vec3 c)
{
    return vec3(
        0.25 * c.r + 0.5 * c.g + 0.25 * c.b,
        0.5 * c.r - 0.5 * c.b,
        -0.25 * c.r + 0.5 * c.g - 0.25 * c.b);
}

vec3 taaFromYCoCg(vec3 c)
{
    return vec3(c.x + c.y - c.z, c.x + c.z, c.x - c.y - c.z);
}

// Catmull-Rom over 4x4 texels in nine bilinear taps. Bilinear alone blurs the history
// a little more on every frame of motion. The sampler has to be linear.
vec3 taaHistory(sampler2D historyColor, vec2 uv)
{
    vec2 size = vec2(textureSize(historyColor, 0));
    vec2 position = uv * size;
    vec2 centre = floor(position - 0.5) + 0.5;
    vec2 f = position - centre;
    vec2 w0 = f * (-0.5 + f * (1.0 - 0.5 * f));
    vec2 w1 = 1.0 + f * f * (-2.5 + 1.5 * f);
    vec2 w2 = f * (0.5 + f * (2.0 - 1.5 * f));
    vec2 w3 = f * f * (-0.5 + 0.5 * f);
    vec2 w12 = w1 + w2;
    vec2 uv0 = (centre - 1.0) / size;
    vec2 uv12 = (centre + w2 / w12) / size;
    vec2 uv3 = (centre + 2.0) / size;
    vec3 sum = vec3(0.0);
    sum += textureLod(historyColor, vec2(uv0.x, uv0.y), 0.0).rgb * (w0.x * w0.y);
    sum += textureLod(historyColor, vec2(uv12.x, uv0.y), 0.0).rgb * (w12.x * w0.y);
    sum += textureLod(historyColor, vec2(uv3.x, uv0.y), 0.0).rgb * (w3.x * w0.y);
    sum += textureLod(historyColor, vec2(uv0.x, uv12.y), 0.0).rgb * (w0.x * w12.y);
    sum += textureLod(historyColor, vec2(uv12.x, uv12.y), 0.0).rgb * (w12.x * w12.y);
    sum += textureLod(historyColor, vec2(uv3.x, uv12.y), 0.0).rgb * (w3.x * w12.y);
    sum += textureLod(historyColor, vec2(uv0.x, uv3.y), 0.0).rgb * (w0.x * w3.y);
    sum += textureLod(historyColor, vec2(uv12.x, uv3.y), 0.0).rgb * (w12.x * w3.y);
    sum += textureLod(historyColor, vec2(uv3.x, uv3.y), 0.0).rgb * (w3.x * w3.y);
    // The negative lobes can undershoot next to a bright texel.
    return max(sum, vec3(0.0));
}

// Where the surface under uv was one frame ago, from its depth. False when it was
// behind the previous camera.
bool taaCameraPrevUv(vec2 uv, float depth, mat4 invViewProj, mat4 prevViewProj, int vulkanClip, out vec2 prevUv)
{
    vec4 clip;
    if (vulkanClip != 0)
    {
        clip = vec4(uv.x * 2.0 - 1.0, 1.0 - uv.y * 2.0, depth, 1.0);
    }
    else
    {
        clip = vec4(uv * 2.0 - 1.0, depth * 2.0 - 1.0, 1.0);
    }
    // Kept homogeneous. A sky pixel under a projection with no far plane has w = 0: it
    // is a direction, and the previous matrix still places it.
    vec4 world = invViewProj * clip;
    if (world.w < 0.0)
    {
        world = -world;
    }
    vec4 prevClip = prevViewProj * world;
    prevUv = uv;
    if (prevClip.w <= 0.000001)
    {
        return false;
    }
    prevUv = uvDepthFromClip(prevClip, vulkanClip).xy;
    return true;
}

vec4 taaResolve(
    sampler2D currentColor,
    sampler2D historyColor,
    sampler2D depthTex,
    sampler2D velocityTex,
    vec2 uv,
    mat4 invViewProj,
    mat4 prevViewProj,
    float historyValid,
    float velocityValid,
    vec2 jitterUv,
    int vulkanClip)
{
    vec2 frameSize = vec2(textureSize(currentColor, 0));
    vec2 texel = 1.0 / frameSize;
    if (historyValid <= 0.5)
    {
        return vec4(textureLod(currentColor, uv, 0.0).rgb, 1.0);
    }
    // Without a history the caller binds the frame in its place, so this is read after
    // that return.
    vec2 pictureSize = vec2(textureSize(historyColor, 0));
    bool upscaled = pictureSize.x > frameSize.x + 0.5 || pictureSize.y > frameSize.y + 0.5;

    // Where this pixel's surface is in the frame, and the texel nearest to it.
    vec2 frameUv = upscaled ? uv + jitterUv : uv;
    vec2 texelUv = (floor(frameUv * frameSize) + 0.5) * texel;
    vec3 current = textureLod(currentColor, texelUv, 0.0).rgb;

    // The nearest of that texel and its four neighbours. Reverse-Z: nearest is largest.
    vec2 nearUv = texelUv;
    float nearDepth = textureLod(depthTex, texelUv, 0.0).r;
    for (int i = 0; i < 4; ++i)
    {
        vec2 offset = i == 0 ? vec2(texel.x, 0.0)
            : (i == 1 ? vec2(-texel.x, 0.0) : (i == 2 ? vec2(0.0, texel.y) : vec2(0.0, -texel.y)));
        float depth = textureLod(depthTex, texelUv + offset, 0.0).r;
        if (depth > nearDepth)
        {
            nearDepth = depth;
            nearUv = texelUv + offset;
        }
    }

    vec2 nearPrev = nearUv;
    bool placed = false;
    if (velocityValid > 0.5)
    {
        vec4 velocity = textureLod(velocityTex, nearUv, 0.0);
        if (velocity.r > -0.5)
        {
            nearPrev = velocity.rg;
            placed = true;
        }
    }
    // historyValid 2: the camera is where it was a frame ago, so the surface is too.
    if (!placed && historyValid < 1.5 &&
        !taaCameraPrevUv(nearUv, nearDepth, invViewProj, prevViewProj, vulkanClip, nearPrev))
    {
        return vec4(current, 1.0);
    }
    vec2 prevUv = uv + (nearPrev - nearUv);
    if (prevUv.x < 0.0 || prevUv.y < 0.0 || prevUv.x > 1.0 || prevUv.y > 1.0)
    {
        return vec4(current, 1.0);
    }

    // Mean, spread, and range of the 3x3 block of the frame around that texel.
    vec3 centre = taaToYCoCg(current);
    vec3 sum = vec3(0.0);
    vec3 sumSquares = vec3(0.0);
    vec3 lo = centre;
    vec3 hi = centre;
    for (int y = -1; y <= 1; ++y)
    {
        for (int x = -1; x <= 1; ++x)
        {
            vec3 c = taaToYCoCg(textureLod(currentColor, texelUv + vec2(float(x), float(y)) * texel, 0.0).rgb);
            sum += c;
            sumSquares += c * c;
            lo = min(lo, c);
            hi = max(hi, c);
        }
    }
    vec3 mean = sum / 9.0;
    vec3 sigma = sqrt(max(sumSquares / 9.0 - mean * mean, vec3(0.0)));

    vec2 motionPx = (prevUv - uv) * pictureSize;
    float speed = length(motionPx);
    // Under render scale the box stays the whole range of the block, for a still pixel
    // and for one that moves. The history holds detail finer than the frame's texels, and
    // the tighter box, which is measured on those texels, cuts it back to what one small
    // frame can show.
    if (!upscaled)
    {
        lo = max(lo, mean - kTaaClipSigma * sigma);
        hi = min(hi, mean + kTaaClipSigma * sigma);
    }
    float moving = upscaled ? clamp(speed / kTaaUpscaleMovingPx, 0.0, 1.0) : 1.0;

    // Clip toward the middle of the box, along the line to it: a clamp per channel
    // would change the hue.
    vec3 history = taaToYCoCg(taaHistory(historyColor, prevUv));
    vec3 boxCentre = 0.5 * (hi + lo);
    vec3 boxExtent = 0.5 * (hi - lo) + vec3(0.00001);
    vec3 offset = history - boxCentre;
    vec3 scaled = abs(offset / boxExtent);
    float outside = max(scaled.x, max(scaled.y, scaled.z));
    if (outside > 1.0)
    {
        history = boxCentre + offset / outside;
    }

    float blend = mix(kTaaBlend, kTaaBlendMoving, clamp(speed / kTaaMovingPx, 0.0, 1.0));
    vec3 result = mix(history, centre, blend);
    if (upscaled)
    {
        // How far the sample fell from this pixel, in pixels of the picture: it counts in
        // full within a quarter of a pixel and not at all past three quarters. A wider
        // reach, a whole pixel, settles on a picture as soft as the frame stretched up.
        // A frame has fewer samples than the picture has pixels, by the square of the
        // scale. Counting each one for that much more would settle as fast as a full
        // frame does and flicker, and not at all would take that many times longer. The
        // square root of it, which is the scale, is between the two.
        vec2 away = abs(frameUv - texelUv) * pictureSize;
        float near = (1.0 - smoothstep(0.25, 0.75, away.x)) * (1.0 - smoothstep(0.25, 0.75, away.y));
        float scale = sqrt((frameSize.x * frameSize.y) / (pictureSize.x * pictureSize.y));
        float own = min(blend * max(near, kTaaUpscaleFloor) / scale, kTaaUpscaleBlendMax);
        // What a moving pixel still lacks of a full frame's refresh, from the frame read
        // between its texels.
        float fill = max(blend - own, 0.0) * moving;
        vec3 between = taaToYCoCg(textureLod(currentColor, frameUv, 0.0).rgb);
        result = history + (centre - history) * own + (between - history) * fill;
    }
    vec3 resolved = taaFromYCoCg(result);
    return vec4(max(resolved, vec3(0.0)), 1.0);
}

// The resolved picture is a little soft. This adds back kTaaSharpen of what the four
// neighbours take away, held inside their range so that an edge does not ring.
vec3 taaSharpen(sampler2D color, vec2 uv)
{
    vec2 texel = 1.0 / vec2(textureSize(color, 0));
    vec3 c = textureLod(color, uv, 0.0).rgb;
    vec3 n = textureLod(color, uv + vec2(0.0, texel.y), 0.0).rgb;
    vec3 s = textureLod(color, uv - vec2(0.0, texel.y), 0.0).rgb;
    vec3 e = textureLod(color, uv + vec2(texel.x, 0.0), 0.0).rgb;
    vec3 w = textureLod(color, uv - vec2(texel.x, 0.0), 0.0).rgb;
    vec3 lo = min(c, min(min(n, s), min(e, w)));
    vec3 hi = max(c, max(max(n, s), max(e, w)));
    vec3 sharp = c + (c - 0.25 * (n + s + e + w)) * kTaaSharpen;
    return clamp(sharp, lo, hi);
}
