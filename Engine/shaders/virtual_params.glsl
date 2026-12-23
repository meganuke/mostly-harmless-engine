// Virtualized geometry: the parameters of its compute programs (VirtualGeometryPass.cpp).

layout(set = 0, binding = 0) uniform VirtualParams
{
    // The sides of the view and its near side, in the world: a point is in when
    // dot(plane.xyz, point) + plane.w is not negative.
    vec4 planes[5];
    // x, y: the picture's size in pixels. z: the least w a corner is drawn with (the near
    // side). w: 1 when the top row of the picture is the top of the view, -1 when the bottom.
    vec4 view;
    // x: instances. y: the threads before this dispatch's first, when the work is made in
    // several (the cull's candidates, the clear's and the pyramid's pixels). z: the most clusters
    // the visible list holds. w: what the rasterizer writes: 0 depths, 1 identifiers, 2 the
    // depths of the clusters the second phase of the cull took, 3 the depths of the
    // rasterizer's clusters, into the buffer of identifiers.
    ivec4 counts;
    // x: candidates in all. y: 1 or -1, the sign of the area of a triangle that faces the
    // view. z: 1 when the nearest depth is the largest. w: the most clusters the second part
    // of the visible list holds.
    ivec4 more;
    // x: a cluster whose triangles' sides are longer than this many pixels goes to the
    // rasterizer; 0 sends none. y: how many steps the rasterizer cuts a pixel into along
    // each axis (256), which the triangles drawn in compute are snapped to as well, so both
    // agree on which pixels a triangle has. z: the most pixels the box of a triangle of the
    // rasterizer's clusters has for it to be drawn in compute too, for what it hides.
    // w: how many places at the end of the visible list's first part are kept for the
    // clusters the second phase of the cull takes.
    ivec4 split;
    // What took the world to clip space in the frame the pyramid of depths was made in: the
    // first phase of the cull looks for a cluster where it was then.
    mat4 last;
    // x: what the cull does about hidden clusters: 0 nothing, 1 it is the first phase, which
    // sets aside those behind the last frame's depths, 2 it is the second, which takes those
    // set aside that this frame's depths do not hide. y: the most clusters set aside.
    // z: the levels of the pyramid. w: the level virtual_pyramid.comp makes.
    ivec4 occlusion;
    // x: how many pages the buffer of wanted pages has. y: how many candidates the walk's
    // list holds; 0 when there was no walk, and every cluster of every instance is one.
    // z: which word of the list counts the candidates of the part being walked or culled.
    // w: how many floats a row of the buffer of the other meshes' depths has, which the
    // pyramid of depths takes in; 0 when there is none.
    ivec4 stream;
} uVirtual;
