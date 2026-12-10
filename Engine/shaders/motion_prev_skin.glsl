// The palette a skinned mesh had a frame ago, for a motion pass: the shader that includes
// this declares the SkinBonesPrev block (uPrevSkinCount, uPrevBones) and the skin
// attributes (skinning.inc.glsl) first. A mesh without a skeleton, or one whose pose did
// not change, has the same bones there as in this frame's block, or none, and stays put.

// The bind vertex under the previous palette, as mhApplySkin does with this frame's.
vec3 mhPrevSkinPosition(vec3 position)
{
    if (uPrevSkinCount <= 0)
    {
        return position;
    }
    vec3 skinned = vec3(0.0);
    float weightSum = 0.0;
    for (int i = 0; i < 4; ++i)
    {
        float weight = aWeights[i];
        int joint = int(aJoints[i]);
        if (weight <= 0.0 || joint >= uPrevSkinCount)
        {
            continue;
        }
        skinned += (uPrevBones[joint] * vec4(position, 1.0)).xyz * weight;
        weightSum += weight;
    }
    return weightSum > 0.00000001 ? skinned / weightSum : position;
}

// A direction under the previous palette, as mhApplySkin turns the normal: the ink line's
// motion pushes the vertex of a frame ago along the normal it had then.
vec3 mhPrevSkinDirection(vec3 direction)
{
    if (uPrevSkinCount <= 0)
    {
        return direction;
    }
    vec3 skinned = vec3(0.0);
    float weightSum = 0.0;
    for (int i = 0; i < 4; ++i)
    {
        float weight = aWeights[i];
        int joint = int(aJoints[i]);
        if (weight <= 0.0 || joint >= uPrevSkinCount)
        {
            continue;
        }
        skinned += mat3(uPrevBones[joint]) * direction * weight;
        weightSum += weight;
    }
    return weightSum > 0.00000001 ? skinned / weightSum : direction;
}
