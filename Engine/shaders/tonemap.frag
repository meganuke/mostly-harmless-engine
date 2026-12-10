#version 330 core

in vec2 vUv;
uniform sampler2D uHdr;
uniform sampler2D uExposure;
uniform sampler2D uLut;
uniform float uGrade;
// The scene's colour grade: its table (the neutral strip when it has only a second one),
// how much of it shows, the second table and how far toward it (Render/SceneGrade.h).
uniform sampler2D uSceneLut;
uniform float uSceneGrade;
uniform sampler2D uSceneBlendLut;
uniform float uSceneBlend;
// The camera's vignette: the share of the light lost in a corner, 0 for none.
uniform float uVignette;
// The sheet of the Watercolor comic style: 0 under another style, else 1 plus its vignette.
uniform float uSheet;

out vec4 fragColor;

#include "gt_tonemap.glsl"
#include "exposure_meter.glsl"
#include "grade_lut.glsl"
#include "vignette.glsl"
#include "watercolor_paper.glsl"

void main()
{
    vec3 hdr = texture(uHdr, vUv).rgb * mhVignette(vUv, uVignette);
    vec3 display = gtTonemap(exposedHdr(hdr, uExposure));
    vec3 graded = applyGradeLut(uLut, display, uGrade);
    vec3 picture = applySceneGradeBlend(uSceneLut, uSceneBlendLut, graded, uSceneGrade, uSceneBlend);
    fragColor = vec4(watercolorSheet(picture, vUv, vec2(textureSize(uHdr, 0)), uSheet), 1.0);
}
