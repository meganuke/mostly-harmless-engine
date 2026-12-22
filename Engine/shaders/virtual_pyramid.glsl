// Virtualized geometry: the pyramid of depths (virtual_pyramid.comp), which virtual_cull.comp
// hides clusters behind, made of what compute drew and of the smaller triangles of the
// clusters the rasterizer draws. Every level is in one buffer, one after another. Level 0 has a value
// for each block of 2 x 2 pixels of the buffer of depths, and each level after it one for
// each 2 x 2 of the level before: the farthest depth in the block, as the buffer of depths
// keeps a depth (a larger number is nearer), and 0 where some pixel of it has nothing.
// Included after virtual_params.glsl.

ivec2 virtualPyramidSize(ivec2 picture, int level)
{
    int side = 2 << level;
    return max((picture + (side - 1)) / side, ivec2(1));
}

// Where a level starts in the buffer.
int virtualPyramidOffset(ivec2 picture, int level)
{
    int at = 0;
    for (int below = 0; below < level; ++below)
    {
        ivec2 size = virtualPyramidSize(picture, below);
        at += size.x * size.y;
    }
    return at;
}
