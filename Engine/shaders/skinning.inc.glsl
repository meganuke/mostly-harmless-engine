// Shared skinning. OpenGLProgram pastes this into a #version 330 shader.
// Vulkan compiles it with GL_GOOGLE_include_directive.
// MH_SKIN_GLSL330: uniform block, bound to UBO point 0 from C++.
// Otherwise: layout(set = MH_SKIN_SET, binding = MH_SKIN_BINDING).

#ifndef MH_SKIN_SET
#define MH_SKIN_SET 0
#endif
#ifndef MH_SKIN_BINDING
#define MH_SKIN_BINDING 0
#endif

#ifdef MH_SKIN_GLSL330
layout(std140) uniform SkinBones
#else
layout(std140, set = MH_SKIN_SET, binding = MH_SKIN_BINDING) uniform SkinBones
#endif
{
    int uSkinCount;
    int uSkinPad0;
    int uSkinPad1;
    int uSkinPad2;
    mat4 uBones[128];
};

layout(location = 6) in uvec4 aJoints;
layout(location = 7) in vec4 aWeights;

// Matches deformSkinnedMesh: palette[joint] * bind vertex, skip 0xFFFF and weight <= 0.
void mhApplySkin(inout vec3 position, inout vec3 normal, inout vec3 tangent)
{
    if (uSkinCount <= 0)
    {
        return;
    }
    vec3 skinnedPos = vec3(0.0);
    vec3 skinnedNrm = vec3(0.0);
    vec3 skinnedTan = vec3(0.0);
    float weightSum = 0.0;
    for (int i = 0; i < 4; ++i)
    {
        float weight = aWeights[i];
        int joint = int(aJoints[i]);
        if (weight <= 0.0 || joint >= uSkinCount)
        {
            continue;
        }
        mat4 bone = uBones[joint];
        skinnedPos += (bone * vec4(position, 1.0)).xyz * weight;
        skinnedNrm += mat3(bone) * normal * weight;
        skinnedTan += mat3(bone) * tangent * weight;
        weightSum += weight;
    }
    if (weightSum <= 0.00000001)
    {
        return;
    }
    float inv = 1.0 / weightSum;
    position = skinnedPos * inv;
    normal = skinnedNrm * inv;
    tangent = skinnedTan * inv;
}


// A direction in the bind pose, turned as the normal is: the face shade's shape
// (face_shade.glsl), so a face's shape turns with the head.
vec3 mhSkinDirection(vec3 direction)
{
    if (uSkinCount <= 0)
    {
        return direction;
    }
    vec3 skinned = vec3(0.0);
    for (int i = 0; i < 4; ++i)
    {
        float weight = aWeights[i];
        int joint = int(aJoints[i]);
        if (weight <= 0.0 || joint >= uSkinCount)
        {
            continue;
        }
        skinned += mat3(uBones[joint]) * direction * weight;
    }
    return dot(skinned, skinned) > 0.0 ? skinned : direction;
}
