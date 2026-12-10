// The face shade of the Toon materials (FaceShade.h). center and forward are the two vec4
// of its block: the centre and forward of the face in the mesh's bind pose, how much of
// the surface takes the shape (center.w, 0 off) and how flat that shape is (forward.w,
// 0 a sphere round the centre, 1 a plane facing forward).

// The shape's normal at a vertex, in the bind pose: the vertex shader turns it with the
// skin and the model, as it turns the normal.
vec3 mhFaceShapeNormal(vec3 bindPosition, vec4 center, vec4 forward)
{
    vec3 outward = bindPosition - center.xyz;
    float reach = length(outward);
    vec3 sphere = reach > 0.00001 ? outward / reach : forward.xyz;
    vec3 shape = mix(sphere, forward.xyz, clamp(forward.w, 0.0, 1.0));
    float length2 = dot(shape, shape);
    // Half way between a point straight behind the centre and the plane: no direction.
    return length2 > 0.0000001 ? shape * inversesqrt(length2) : forward.xyz;
}

// The surface's normal bent toward the shape's by amount, 0 to 1. Both are world normals;
// the shape's comes interpolated from the vertices.
vec3 mhFaceShadeNormal(vec3 N, vec3 shape, float amount)
{
    float shapeLength2 = dot(shape, shape);
    if (amount <= 0.0 || shapeLength2 < 0.0000001)
    {
        return N;
    }
    vec3 target = shape * inversesqrt(shapeLength2);
    vec3 bent = mix(N, target, clamp(amount, 0.0, 1.0));
    float bentLength2 = dot(bent, bent);
    return bentLength2 > 0.0000001 ? bent * inversesqrt(bentLength2) : target;
}
