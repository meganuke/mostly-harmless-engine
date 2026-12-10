#version 450
// The clear of one tile of WebGPU's shadow atlas (shadowPass): a triangle through the tile's
// viewport writes the far plane, since a render pass would clear the whole image and with it
// the tiles that keep what they hold.

void main()
{
    gl_FragDepth = 1.0;
}
