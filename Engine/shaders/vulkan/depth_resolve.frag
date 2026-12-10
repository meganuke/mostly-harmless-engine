#version 450

layout(location = 0) in vec2 vUv;
layout(set = 1, binding = 5) uniform sampler2D uCameraDepth;

void main()
{
    // Same flip the lighting shaders use, so this texel is the fragment's depth.
    vec2 gUv = vec2(vUv.x, 1.0 - vUv.y);
    gl_FragDepth = texture(uCameraDepth, gUv).r;
}
