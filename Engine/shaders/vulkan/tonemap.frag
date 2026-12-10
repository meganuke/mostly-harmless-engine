#version 450
#extension GL_GOOGLE_include_directive : require

layout(location = 0) in vec2 vUv;
layout(location = 0) out vec4 fragColor;

layout(set = 0, binding = 0) uniform sampler2D uHdr;
layout(set = 1, binding = 0) uniform sampler2D uExposure;
layout(set = 2, binding = 0) uniform sampler2D uLut;
// The scene's colour grade. The set is a material set: binding 0 is the table (the neutral
// strip when the scene has only a second one), binding 1 the second table it crosses to
// (Render/SceneGrade.h), and its other bindings are not read.
layout(set = 3, binding = 0) uniform sampler2D uSceneLut;
layout(set = 3, binding = 1) uniform sampler2D uSceneBlendLut;

// x: the engine's table is on. y: how much of the scene's table shows, 0 to 1.
// z: the camera's vignette, the share of the light lost in a corner, 0 for none.
// w: the sheet of the Watercolor comic style, 0 under another style, else 1 plus its vignette.
// more.x: how far the scene's grade goes toward its second table, 0 to 1.
layout(push_constant) uniform GradeFlags
{
    vec4 flags;
    vec4 more;
} uGrade;

#include "gt_tonemap.glsl"
#include "exposure_meter.glsl"
#include "grade_lut.glsl"
#include "vignette.glsl"
#include "watercolor_paper.glsl"

void main()
{
    vec3 hdr = texture(uHdr, vec2(vUv.x, 1.0 - vUv.y)).rgb * mhVignette(vUv, uGrade.flags.z);
    vec3 display = gtTonemap(exposedHdr(hdr, uExposure));
    vec3 graded = applyGradeLut(uLut, display, uGrade.flags.x);
    vec3 picture = applySceneGradeBlend(uSceneLut, uSceneBlendLut, graded, uGrade.flags.y, uGrade.more.x);
    fragColor = vec4(watercolorSheet(picture, vUv, vec2(textureSize(uHdr, 0)), uGrade.flags.w), 1.0);
}
