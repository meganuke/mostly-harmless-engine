#version 330 core

uniform mat4 uViewProj;
uniform vec4 uCenterRange;
uniform vec4 uDirectionRadius;
uniform int uKind;

const int kStacks = 8;
const int kSlices = 16;

vec3 spherePoint(int stack, int slice)
{
    float phi = 3.14159265 * float(stack) / float(kStacks);
    float theta = 6.2831853 * float(slice) / float(kSlices);
    float sp = sin(phi);
    return vec3(sp * cos(theta), cos(phi), sp * sin(theta));
}

vec3 sphereCorner(int id)
{
    int tri = id / 6;
    int corner = id - tri * 6;
    int stack = tri / kSlices;
    int slice = tri - stack * kSlices;
    if (corner == 0 || corner == 3)
    {
        return spherePoint(stack, slice);
    }
    if (corner == 1)
    {
        return spherePoint(stack, slice + 1);
    }
    if (corner == 5)
    {
        return spherePoint(stack + 1, slice);
    }
    return spherePoint(stack + 1, slice + 1);
}

vec3 coneCorner(int id)
{
    int slice = id / 6;
    int corner = id - slice * 6;
    float t0 = 6.2831853 * float(slice) / float(kSlices);
    float t1 = 6.2831853 * float(slice + 1) / float(kSlices);
    vec3 r0 = vec3(cos(t0), sin(t0), 1.0);
    vec3 r1 = vec3(cos(t1), sin(t1), 1.0);
    vec3 apex = vec3(0.0);
    vec3 cap = vec3(0.0, 0.0, 1.0);
    if (corner == 0) return apex;
    if (corner == 1) return r0;
    if (corner == 2) return r1;
    if (corner == 3) return cap;
    if (corner == 4) return r1;
    return r0;
}

vec3 orientCone(vec3 local, vec3 dir)
{
    vec3 zAxis = normalize(dir);
    vec3 helper = abs(zAxis.y) > 0.99 ? vec3(1.0, 0.0, 0.0) : vec3(0.0, 1.0, 0.0);
    vec3 xAxis = normalize(cross(helper, zAxis));
    vec3 yAxis = cross(zAxis, xAxis);
    return xAxis * local.x + yAxis * local.y + zAxis * local.z;
}

void main()
{
    vec3 worldPos;
    if (uKind == 0 || length(uDirectionRadius.xyz) < 0.0001)
    {
        worldPos = uCenterRange.xyz + sphereCorner(gl_VertexID) * uCenterRange.w;
    }
    else
    {
        vec3 local = coneCorner(gl_VertexID);
        local.xy *= uDirectionRadius.w;
        local.z *= uCenterRange.w;
        worldPos = uCenterRange.xyz + orientCone(local, uDirectionRadius.xyz);
    }
    gl_Position = uViewProj * vec4(worldPos, 1.0);
}
