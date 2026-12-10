// WebGPU's shadow draw block (shadowPass): one caster into one tile of the shadow atlas.
//   mvp       the map's matrix times the caster's world (pushed back along the light for a
//             face, FaceShade.h)
//   model     that world
//   dissolve  amount, style, sweep min Y, sweep height (dissolve.glsl)
//   light     xyz the light's position and w its far plane for a point light, whose map
//             holds the distance over that far plane (shadow_point_view.frag); w 0 otherwise
//   lod       x the LOD fade, y its invert (lod_dither.glsl)
//   clip      for shadow_clip_view.frag: x the alpha cutoff (-1 keeps every texel), y the face
//             shade of a masked face (FaceShade.h), its sign which part of the face casts, 0 for
//             any other caster
layout(set = 0, binding = 0) uniform ShadowTransform
{
    mat4 mvp;
    mat4 model;
    vec4 dissolve;
    vec4 light;
    vec4 lod;
    vec4 clip;
} u;
