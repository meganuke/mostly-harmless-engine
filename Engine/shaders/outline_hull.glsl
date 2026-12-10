// The ink line of the Soft toon style, drawn as an inverted hull: the back faces of a
// mesh, each vertex pushed out along its normal, in the albedo darkened. What shows is
// what sticks out past the front faces: the silhouette, and where one part of the mesh
// passes in front of another.
//
// The push is sideways on screen, not in depth, so the line is as many pixels wide at an
// arm's length as across a room. Past kHullNear metres it thins as the mesh shrinks:
// a figure 70 pixels tall under a two-pixel line would be mostly line.
//
// A vertex has one normal. Where a mesh has a hard edge, its faces carry their own
// normals there, and pushed along those the hull opens along the edge and the corner
// shows a gap. So the hull is pushed along a normal of its own (computeHullNormals): at
// every place of the mesh the sum of the different normals there, which is the vertex's
// own on a smooth surface and the corner's mean on a hard edge.
const float kHullNear = 8.0;

// The normal to push along. hull is the vertex attribute that carries it (location 8:
// yzw, packHullNormals); zero there, for a mesh uploaded without it, leaves the vertex's
// own normal.
vec3 mhHullNormal(vec4 hull, vec3 normal)
{
    return dot(hull.yzw, hull.yzw) > 0.25 ? hull.yzw : normal;
}
// How far behind its own place the hull is drawn: 0.4 % of the distance to the camera.
const float kHullBehind = 0.996;
// The line writes its depth, and its motion pass (motion_hull.vert) draws the hull again
// over that depth, testing nearer-or-equal. Pushed this much nearer, half the step above,
// it passes on every pixel of the line whatever the last bit of either draw; what else it
// passes is the mesh's own surface within 0.2 %, which moves as the line does.
const float kHullMotionNearer = 1.002;

// clip is the vertex in clip space and clipNormal its normal taken through the same
// matrix, as a direction. width is in pixels of a picture 1080 lines high, so the line
// is the same share of the picture at any resolution. invResolution is one over the
// size of the target, for its shape. focal is the projection's vertical scale (its
// second diagonal term).
vec4 mhHullClip(vec4 clip, vec4 clipNormal, float width, vec2 invResolution, float focal)
{
    float aspect = invResolution.x > 0.0 ? invResolution.y / invResolution.x : 1.0;
    // The normal as the camera sees it: across the picture, and into it. A perspective
    // projection puts the depth of a direction in w. An orthographic one leaves 0 there,
    // and the push is then the full width whatever the normal.
    vec2 across = clipNormal.xy * vec2(aspect, 1.0) / max(abs(focal), 0.0001);
    float len = length(vec3(across, clipNormal.w));
    // A normal that points at the camera has no direction on screen: its vertex stays.
    // Pushed the full width one way or the other, the faces around it would turn over and
    // draw a line across the middle of a surface, along every seam of the mesh.
    vec2 dir = len > 0.000001 ? across / len : vec2(0.0);
    float thin = min(1.0, kHullNear / max(clip.w, 0.0001));
    vec2 offset = dir * vec2(1.0 / aspect, 1.0) * (width * 2.0 / 1080.0) * thin;
    clip.xy += offset * clip.w;
    // And a little away from the camera. Depth here runs from 1 at the camera down to 0,
    // so this is a share of the distance. A back face that the push left lying on the
    // surface, along a seam where the mesh doubles its vertices, would otherwise win the
    // depth test on some pixels and draw a broken line there.
    clip.z *= kHullBehind;
    return clip;
}
