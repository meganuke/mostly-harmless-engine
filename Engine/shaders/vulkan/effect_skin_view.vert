#version 450
#extension GL_GOOGLE_include_directive : require
#define MH_SKIN_SET 0
#define MH_SKIN_BINDING 1
#include "skinning.inc.glsl"

layout(location = 0) in vec3 aPosition;
layout(location = 1) in vec2 aTexCoord;
layout(location = 2) in vec3 aNormal;
layout(location = 3) in vec3 aTangent;
layout(location = 4) in float aBitangentSign;
layout(location = 5) in vec4 aColor;

layout(location = 0) out vec2 vTexCoord;
layout(location = 1) out vec3 vNormal;
layout(location = 2) out vec3 vWorldPos;
layout(location = 3) out vec3 vObjectPos;

#include "transparent_block.glsl"

// effect_view.vert for a skinned mesh. The palette is the one the G-buffer draw used, so
// the pass lands on the posed surface. The dissolve reads the skinned position, as there.
void main()
{
    vec3 position = aPosition;
    vec3 normal = aNormal;
    vec3 tangent = vec3(0.0);
    mhApplySkin(position, normal, tangent);
    vObjectPos = position;
    vTexCoord = aTexCoord;
    mat3 normalMatrix = transpose(inverse(mat3(u.model)));
    vec3 worldNormal = normalMatrix * normal;
    float normalLen2 = dot(worldNormal, worldNormal);
    vNormal = normalLen2 > 1.0e-8 ? worldNormal * inversesqrt(normalLen2) : vec3(0.0, 1.0, 0.0);
    vWorldPos = (u.model * vec4(position, 1.0)).xyz;
    gl_Position = u.mvp * vec4(position, 1.0);
}
