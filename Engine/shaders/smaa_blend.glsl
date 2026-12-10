// One spatial pass. Luma edges, then a short search. A corner blends a little.
// A long edge and a flat area stay as they were. This is not a temporal resolve.

float smaaLuma(sampler2D colorTex, vec2 uv)
{
    vec3 perceptual = sqrt(max(textureLod(colorTex, uv, 0.0).rgb, vec3(0.0)));
    return dot(perceptual, vec3(0.2126, 0.7152, 0.0722));
}

// dist is how many pixels the edge continued. turned is 1 when that side turns.
void smaaSearch(sampler2D colorTex, vec2 uv, vec2 stepUv, vec2 ortho, float threshold, out float dist, out float turned)
{
    dist = 0.0;
    turned = 0.0;
    for (int i = 1; i <= 8; ++i)
    {
        vec2 at = uv + stepUv * float(i);
        if (abs(smaaLuma(colorTex, at) - smaaLuma(colorTex, at + ortho)) < threshold)
        {
            vec2 end = uv + stepUv * float(i - 1);
            float turn = abs(smaaLuma(colorTex, end) - smaaLuma(colorTex, end + stepUv));
            float turnAcross = abs(smaaLuma(colorTex, end + ortho) - smaaLuma(colorTex, end + ortho + stepUv));
            turned = (turn >= threshold || turnAcross >= threshold) ? 1.0 : 0.0;
            return;
        }
        dist = float(i);
    }
}

float smaaCornerWeight(float distNeg, float crossNeg, float distPos, float crossPos)
{
    float span = distNeg + distPos;
    float nearTurn = 0.0;
    if (crossNeg > 0.0 && distNeg <= 1.0)
    {
        nearTurn = 1.0;
    }
    if (crossPos > 0.0 && distPos <= 1.0)
    {
        nearTurn = 1.0;
    }
    if (nearTurn > 0.0)
    {
        return 0.25;
    }
    if (max(crossNeg, crossPos) > 0.0 && span <= 3.0)
    {
        return 0.15;
    }
    return 0.0;
}

// upSign is the direction of the picture's up in the texture's v: 1 where row 0 is the
// bottom (OpenGL, and Vulkan's targets drawn with a negative viewport), -1 where it is the
// top (WebGPU). The edges looked for are the left and the upper one, so the same picture
// blends the same pixels on every backend.
vec3 smaaBlendDir(sampler2D colorTex, vec2 uv, float upSign)
{
    vec2 texel = vec2(1.0, upSign) / vec2(textureSize(colorTex, 0));
    vec3 center = textureLod(colorTex, uv, 0.0).rgb;
    const float threshold = 0.10;

    float lumaC = smaaLuma(colorTex, uv);
    float dLeft = abs(lumaC - smaaLuma(colorTex, uv + vec2(-texel.x, 0.0)));
    float dRight = abs(lumaC - smaaLuma(colorTex, uv + vec2(texel.x, 0.0)));
    float dUp = abs(lumaC - smaaLuma(colorTex, uv + vec2(0.0, texel.y)));
    float dDown = abs(lumaC - smaaLuma(colorTex, uv + vec2(0.0, -texel.y)));
    float dLeft2 = abs(smaaLuma(colorTex, uv + vec2(-texel.x, 0.0)) - smaaLuma(colorTex, uv + vec2(-2.0 * texel.x, 0.0)));
    float dUp2 = abs(smaaLuma(colorTex, uv + vec2(0.0, texel.y)) - smaaLuma(colorTex, uv + vec2(0.0, 2.0 * texel.y)));
    float localMax = max(max(max(dLeft, dRight), max(dUp, dDown)), max(dLeft2, dUp2));

    // Keep an edge only when it is at least half the strongest nearby delta.
    bool edgeLeft = dLeft > threshold && dLeft * 2.0 >= localMax;
    bool edgeUp = dUp > threshold && dUp * 2.0 >= localMax;
    if (!edgeLeft && !edgeUp)
    {
        return center;
    }

    float best = 0.0;
    vec3 toward = center;
    if (edgeUp)
    {
        float distNeg = 0.0;
        float crossNeg = 0.0;
        float distPos = 0.0;
        float crossPos = 0.0;
        smaaSearch(colorTex, uv, vec2(-texel.x, 0.0), vec2(0.0, texel.y), threshold, distNeg, crossNeg);
        smaaSearch(colorTex, uv, vec2(texel.x, 0.0), vec2(0.0, texel.y), threshold, distPos, crossPos);
        float weight = smaaCornerWeight(distNeg, crossNeg, distPos, crossPos);
        if (weight > best)
        {
            best = weight;
            toward = textureLod(colorTex, uv + vec2(0.0, texel.y), 0.0).rgb;
        }
    }
    if (edgeLeft)
    {
        float distNeg = 0.0;
        float crossNeg = 0.0;
        float distPos = 0.0;
        float crossPos = 0.0;
        smaaSearch(colorTex, uv, vec2(0.0, -texel.y), vec2(-texel.x, 0.0), threshold, distNeg, crossNeg);
        smaaSearch(colorTex, uv, vec2(0.0, texel.y), vec2(-texel.x, 0.0), threshold, distPos, crossPos);
        float weight = smaaCornerWeight(distNeg, crossNeg, distPos, crossPos);
        if (weight > best)
        {
            best = weight;
            toward = textureLod(colorTex, uv + vec2(-texel.x, 0.0), 0.0).rgb;
        }
    }
    return mix(center, toward, best);
}

vec3 smaaBlend(sampler2D colorTex, vec2 uv)
{
    return smaaBlendDir(colorTex, uv, 1.0);
}
