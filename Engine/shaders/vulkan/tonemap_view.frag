#version 450
#extension GL_GOOGLE_include_directive : require
#include "gt_tonemap.glsl"
#include "grade_lut.glsl"
#include "vignette.glsl"
#include "watercolor_paper.glsl"

// Exposure stays 1. The grade is the same 16^3 lattice as tonemap.frag, and the scene's
// own table goes over it as there.
// vUv.y = 0 is the top of the attachment. The HDR texel from the same triangle
// sits at uv.y = 1, so that sample flips Y. The LUT load uses lattice
// coordinates: texel y is green, and row 0 of the image is green 0.
// Bindings 2, 4 and 6 are the samplers tint splits off the three textures.

layout(location = 0) in vec2 vUv;
layout(location = 0) out vec4 fragColor;

// x: the engine's table is on. y: how much of the scene's table shows, 0 to 1.
// z: the camera's vignette, the share of the light lost in a corner, 0 for none.
// w: the sheet of the Watercolor comic style, 0 under another style, else 1 plus its vignette.
// more.x: how far the scene's grade goes toward its second table, 0 to 1.
layout(std140, set = 0, binding = 0) uniform GradeBlock
{
    vec4 flags;
    vec4 more;
} uGrade;

layout(set = 0, binding = 1) uniform sampler2D uHdr;
layout(set = 0, binding = 3) uniform sampler2D uLut;
// The scene's colour grade (ColorGrade.h). Without one the engine's table is bound here
// and flags.y is 0.
layout(set = 0, binding = 5) uniform sampler2D uSceneLut;
// The second table the scene's grade crosses to (Render/SceneGrade.h); tint splits its
// sampler off to binding 8.
layout(set = 0, binding = 7) uniform sampler2D uSceneBlendLut;

void main()
{
    vec3 hdr = texture(uHdr, vec2(vUv.x, 1.0 - vUv.y)).rgb * mhVignette(vUv, uGrade.flags.z);
    vec3 display = gtTonemap(hdr);
    vec3 graded = applyGradeLut(uLut, display, uGrade.flags.x);
    vec3 picture = applySceneGradeBlend(uSceneLut, uSceneBlendLut, graded, uGrade.flags.y, uGrade.more.x);
    fragColor = vec4(watercolorSheet(picture, vUv, vec2(textureSize(uHdr, 0)), uGrade.flags.w), 1.0);
}
