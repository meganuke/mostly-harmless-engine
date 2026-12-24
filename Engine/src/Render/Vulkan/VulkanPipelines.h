#pragma once

#include "MostlyHarmless/Matrix4.h"
#include "MostlyHarmless/Program.h"
#include "Render/Vulkan/VulkanDevice.h"

#include <string>
#include <unordered_map>
#include <memory>

namespace mh
{

class VulkanDescriptors;

// One instance of a batch, on vertex binding 2 (instance.inc.glsl). world is the object's
// matrix. mvp is its whole clip matrix for the camera passes, the same value a single draw
// sends in its push constants. The shader does not multiply the view-projection by world itself:
// that product differs from the CPU's in the last bit, and every pass that draws the
// mesh again over its own depth (highlight, dissolve edge, motion vectors, the outline
// mask) would miss pixels at random. A shadow pass leaves mvp unset and multiplies.
struct InstanceRecord
{
    Matrix4 world;
    Matrix4 mvp;
};

class VulkanPipelines
{
public:
    static constexpr uint32_t kPushConstantSize = static_cast<uint32_t>(sizeof(Matrix4) * 2);
    // Transparent: mvp + model + color + invResolution. The Fresnel camera is at byte 160.
    // Dissolve is one float at byte 176. Dissolve style is one float at byte 180.
    // Sweep min Y is one float at byte 184. Sweep height is one float at byte 188.
    // Sprite effects start at byte 192: one color, then three ops. The block ends at 256.
    // Shaders that ignore the tail still accept the prefix.
    static constexpr uint32_t kTransparentPushConstantSize = kPushConstantSize + 128u;
    // motion_hull.vert: two matrices, then the line's resolution, width and focal, and the
    // dissolve block the fragment reads.
    static constexpr uint32_t kMotionHullPushSize = static_cast<uint32_t>(sizeof(Matrix4) * 2) + 32u;
    // Geometry: mvp + model + albedoColor + terrain blend + style scalars + lodFade/lodInvert.
    // albedoColor.a at byte 140 is alphaCutoff. Shaders that read only rgb ignore it.
    // The lod floats sit at bytes 184 and 188. Dissolve is one float at byte 192.
    // Dissolve style is one float at byte 196. Sweep min Y is at byte 200 and sweep
    // height at byte 204. Terrain shaders stop at styleRoughness and ignore the tail.
    static constexpr uint32_t kGeometryPushConstantSize = kPushConstantSize + 16u + 32u + 8u + 8u + 8u + 8u;
    // Shadow: the two matrices stay kPushConstantSize. lodFade/lodInvert follow at bytes 128 and 132.
    // Dissolve is one float at byte 136. Dissolve style is one float at byte 140.
    // Sweep min Y is one float at byte 144. Sweep height is one float at byte 148.
    // shadow_cutout reads the model matrix w as alphaCutoff. Point lights store the
    // radial limit there and do not use that shader. A masked face's faceShade is one float
    // at byte 152, which only shadow_cutout reads.
    static constexpr uint32_t kShadowPushConstantSize = kPushConstantSize + 28u;
    // Outline mask: mvp + model + color + lod + dissolve + sweep. 168 bytes.
    static constexpr uint32_t kOutlinePushConstantSize = kPushConstantSize + 40u;

    bool create(
        VulkanDevice& device,
        ProgramFactory& programs,
        const VulkanDescriptors& descriptors,
        VkRenderPass geometryPass,
        VkRenderPass lightingPass,
        VkRenderPass transparentPass,
        VkRenderPass swapchainPass,
        VkRenderPass bloomClearPass = VK_NULL_HANDLE,
        VkRenderPass bloomLoadPass = VK_NULL_HANDLE,
        VkRenderPass shadowMaskPass = VK_NULL_HANDLE,
        VkRenderPass depthResolvePass = VK_NULL_HANDLE,
        VkRenderPass decalPass = VK_NULL_HANDLE,
        VkRenderPass decalNormalPass = VK_NULL_HANDLE,
        VkRenderPass halfParticlePass = VK_NULL_HANDLE,
        VkRenderPass skinPass = VK_NULL_HANDLE,
        VkRenderPass exposurePass = VK_NULL_HANDLE,
        VkRenderPass screenOcclusionPass = VK_NULL_HANDLE);
    bool createShadow(VkRenderPass shadowPass);
    bool createBloom(VkRenderPass bloomClearPass, VkRenderPass bloomLoadPass);
    // Half-res trace plus the full-res add. Failure leaves Disney on direct light.
    bool createIndirect(const VulkanDescriptors& descriptors, VkRenderPass halfPass, VkRenderPass loadPass);
    // The light shafts (LightShafts.h): the march at half size into halfPass, the upsample
    // added to the HDR through loadPass.
    // halfPairPass: the half-size pass of two colours, the light and the fog's own picture.
    bool createLightShafts(const VulkanDescriptors& descriptors, VkRenderPass halfPairPass, VkRenderPass loadPass);
    bool createHalf(VkRenderPass halfPass);
    bool recreatePresent(VkRenderPass swapchainPass);
    // Tonemap into the sRGB edge target. Failure leaves tonemap on the swapchain.
    bool createAa(VkRenderPass aaPass);
    // The resolve of temporal anti-aliasing, on the pass of its history (bloomClearPass).
    // Failure leaves the frame on SMAA.
    bool createTaa(VkRenderPass historyPass);
    // Mesh pass. Failure leaves moving edges on the camera resolve.
    bool createMotion(VkRenderPass motionPass);
    // The ink line's motion (motion_hull.vert), on a pass compatible with the motion pass
    // that loads it. Failure leaves a moving line on its mesh's background motion.
    bool createMotionHull(VkRenderPass motionPass);
    // Silhouette mask. Failure leaves the selection outline off.
    bool createOutline(VkRenderPass outlinePass);
    // Fullscreen HDR streaks. Failure leaves the tonemap on the unblurred HDR.
    bool createMotionBlur(VkRenderPass pass);
    bool createDepthOfField(VkRenderPass pass);
    // Shade-count meshes. Failure leaves F2 on the normal frame.
    bool createOverdraw(VkRenderPass pass);
    void destroy();

    VkPipeline geometry(const std::string& shaderName, bool doubleSided = false);
    // Same shaders as geometry(), depth compare equal. Used after the depth pre-pass.
    VkPipeline geometryEqual(const std::string& shaderName, bool doubleSided = false);
    // Color writes off, greater-or-equal. No material samples.
    VkPipeline depthPrepass();
    // Bounding box, depth test only. Used for occlusion queries inside the geometry pass.
    VkPipeline occlusionBox();
    VkPipelineLayout occlusionLayout() const { return m_occlusionLayout; }
    VkPipelineLayout geometryLayout() const { return m_geometryLayout; }
    VkPipeline lighting() const { return m_lighting; }
    VkPipeline lightingDisney() const { return m_lightingDisney; }
    VkPipeline lightingToon() const { return m_lightingToon; }
    VkPipeline lightingComic() const { return m_lightingComic; }
    VkPipeline lightingWatercolor() const { return m_lightingWatercolor; }
    VkPipeline lightingSoftToon() const { return m_lightingSoftToon; }
    VkPipeline lightingAdd() const { return m_lightingAdd; }
    VkPipeline lightingDisneyAdd() const { return m_lightingDisneyAdd; }
    VkPipeline lightingToonAdd() const { return m_lightingToonAdd; }
    VkPipeline lightingComicAdd() const { return m_lightingComicAdd; }
    VkPipeline lightingWatercolorAdd() const { return m_lightingWatercolorAdd; }
    VkPipeline lightingSoftToonAdd() const { return m_lightingSoftToonAdd; }
    VkPipeline lightingAddWide() const { return m_lightingAddWide; }
    VkPipeline lightingDisneyAddWide() const { return m_lightingDisneyAddWide; }
    VkPipeline lightingToonAddWide() const { return m_lightingToonAddWide; }
    VkPipeline lightingComicAddWide() const { return m_lightingComicAddWide; }
    VkPipeline lightingWatercolorAddWide() const { return m_lightingWatercolorAddWide; }
    VkPipeline lightingSoftToonAddWide() const { return m_lightingSoftToonAddWide; }
    VkPipeline lightVolume() const { return m_lightVolume; }
    VkPipeline lightMark() const { return m_lightMark; }
    VkPipeline lightRestore() const { return m_lightRestore; }
    VkPipeline depthResolve() const { return m_depthResolve; }
    VkPipeline decal() const { return m_decal; }
    VkPipeline decalNormal() const { return m_decalNormal; }
    VkPipelineLayout decalLayout() const { return m_decalLayout; }
    VkPipelineLayout volumeLayout() const { return m_volumeLayout; }
    VkPipeline shadowMask() const { return m_shadowMask; }
    VkPipeline screenOcclusion() const { return m_screenOcclusion; }
    VkPipeline contactShadow() const { return m_contactShadow; }
    VkPipeline transparent() const { return m_transparent; }
    VkPipeline transparentAdditive() const { return m_transparentAdditive; }
    VkPipeline transparentEmissive() const { return m_transparentEmissive; }
    VkPipeline transparentOpaque() const { return m_transparentOpaque; }
    // blendMode: 0 alpha, 1 additive, 2 opaque, 3 emissive, 4 multiply, 5 subtract. Cached by shader+blend.
    // Missing SPIR-V returns null so the caller can fall back to the sprite pipeline.
    VkPipeline namedTransparent(const std::string& shaderName, int blendMode);
    // Half-res particle/sprite pipelines. Depth test stays off: the half pass has no depth.
    VkPipeline namedHalf(const std::string& shaderName, int blendMode);
    VkPipeline halfComposite() const { return m_halfComposite; }
    VkPipelineLayout transparentLayout() const { return m_transparentLayout; }
    VkPipelineLayout lightingLayout() const { return m_lightingLayout; }
    VkPipeline shadow() const { return m_shadow; }
    // Albedo clip for cutout materials. Null when the shader failed to load.
    VkPipeline shadowCutout() const { return m_shadowCutout; }
    // Point lights. This pipeline's shader writes gl_FragDepth. shadow() must not.
    VkPipeline shadowPoint() const { return m_shadowPoint; }
    VkPipelineLayout shadowLayout() const { return m_shadowLayout; }
    VkPipeline tonemap() const { return m_tonemap; }
    VkPipeline tonemapAa() const { return m_tonemapAa; }
    VkPipeline smaa() const { return m_smaa; }
    // SMAA into the history image. Same shaders as smaa(), on the sRGB pass.
    VkPipeline smaaTarget() const { return m_smaaTarget; }
    VkPipeline temporal() const { return m_temporal; }
    // Temporal anti-aliasing. The resolve draws into its RGBA16F history with the layout
    // of temporal(); the present pass sharpens that history onto the swapchain with the
    // layout of smaa(). Either one missing leaves the frame on SMAA.
    VkPipeline taaResolve() const { return m_taaResolve; }
    VkPipeline taaPresent() const { return m_taaPresent; }
    VkPipelineLayout tonemapLayout() const { return m_tonemapLayout; }
    VkPipelineLayout tonemapDrawLayout() const { return m_tonemapDrawLayout; }
    VkPipelineLayout temporalLayout() const { return m_temporalLayout; }
    VkPipeline motion() const { return m_motion; }
    // Same shaders as motion(). Writes the last presented uv into BA.
    VkPipeline motionShutter() const { return m_motionShutter; }
    VkPipelineLayout motionLayout() const { return m_motionLayout; }
    // The ink line's motion: red and green against the history, and blue and alpha
    // against the last presented frame, as motion() and motionShutter().
    VkPipeline motionHull() const { return m_motionHull; }
    VkPipeline motionHullShutter() const { return m_motionHullShutter; }
    VkPipelineLayout motionHullLayout() const { return m_motionHullLayout; }
    VkPipeline outline() const { return m_outline; }
    VkPipelineLayout outlineLayout() const { return m_outlineLayout; }
    VkPipeline outlineRing() const { return m_outlineRing; }
    VkPipeline motionBlur() const { return m_motionBlur; }
    // The camera's depth of field: the picture and the depth, and two vec4 of what the
    // camera focuses on (depth_of_field.frag).
    static constexpr uint32_t kDepthOfFieldPushSize = 48;
    VkPipeline depthOfField() const { return m_depthOfField; }
    VkPipelineLayout depthOfFieldLayout() const { return m_depthOfFieldLayout; }
    VkPipelineLayout motionBlurLayout() const { return m_motionBlurLayout; }
    VkPipeline overdrawGequal() const { return m_overdrawGequal; }
    VkPipeline overdrawEqual() const { return m_overdrawEqual; }
    VkPipeline overdrawView() const { return m_overdrawView; }
    VkPipelineLayout overdrawLayout() const { return m_overdrawLayout; }
    VkPipeline exposureMeter() const { return m_exposureMeter; }
    VkPipelineLayout exposureLayout() const { return m_exposureLayout; }
    VkPipeline bloomPrefilter() const { return m_bloomPrefilter; }
    VkPipeline bloomDownsample() const { return m_bloomDownsample; }
    VkPipeline bloomUpsampleAdd() const { return m_bloomUpsampleAdd; }
    VkPipeline bloomCombine() const { return m_bloomCombine; }
    VkPipeline screenBounce() const { return m_screenBounce; }
    VkPipeline screenReflect() const { return m_screenReflect; }
    // The scene's fog over the lit picture (distance_fog.frag), on the lighting layout.
    VkPipeline distanceFog() const { return m_distanceFog; }
    VkPipeline indirectTrace() const { return m_indirectTrace; }
    VkPipeline indirectApply() const { return m_indirectApply; }
    VkPipelineLayout indirectTraceLayout() const { return m_indirectTraceLayout; }
    VkPipelineLayout indirectApplyLayout() const { return m_indirectApplyLayout; }
    VkPipeline shaftsMarch() const { return m_shaftsMarch; }
    VkPipeline shaftsApply() const { return m_shaftsApply; }
    VkPipelineLayout shaftsMarchLayout() const { return m_shaftsMarchLayout; }
    VkPipelineLayout shaftsApplyLayout() const { return m_shaftsApplyLayout; }
    VkPipeline skinScatter() const { return m_skinScatter; }
    VkPipeline halfMinMax() const { return m_halfMinMax; }
    VkPipeline halfScene() const { return m_halfScene; }
    VkPipelineLayout bloomLayout() const { return m_bloomLayout; }
    VkPipeline debug() const { return m_debug; }
    VkPipelineLayout debugLayout() const { return m_debugLayout; }
    VkPipelineLayout screenBounceLayout() const { return m_screenBounceLayout; }
    VkPipelineLayout screenReflectLayout() const { return m_screenReflectLayout; }
    VkPipeline ui() const { return m_ui; }
    VkPipelineLayout uiLayout() const { return m_uiLayout; }

private:
    struct CachedGeometry
    {
        std::unique_ptr<Program> vertex;
        std::unique_ptr<Program> fragment;
        VkPipeline pipeline = VK_NULL_HANDLE;
        VkPipeline equalPipeline = VK_NULL_HANDLE;
    };

    bool createLayouts(const VulkanDescriptors& descriptors);
    bool createLighting(
        VkRenderPass lightingPass,
        VkRenderPass shadowMaskPass,
        VkRenderPass depthResolvePass,
        VkRenderPass screenOcclusionPass);
    bool createDecals(VkRenderPass decalPass, VkRenderPass decalNormalPass);
    bool createTransparent(VkRenderPass transparentPass);
    bool createPresent(VkRenderPass swapchainPass);
    void destroyPresent();
    void destroyBloom();
    void destroyHalf();
    bool createUi(VkRenderPass swapchainPass);
    bool createFullscreen(
        const char* vertFile,
        const char* fragFile,
        VkRenderPass renderPass,
        VkPipelineLayout layout,
        uint32_t colorAttachmentCount,
        VkPipeline* outPipeline,
        uint32_t flags = 0);
    VkPipeline createGeometryPipeline(
        CachedGeometry& cached,
        const std::string& shaderName,
        VkCompareOp compare,
        VkColorComponentFlags colorMask,
        bool reuseModules,
        bool writeModelStencil,
        VkCullModeFlags cullMode = VK_CULL_MODE_BACK_BIT);
    VkPipeline createUnlitMeshPipeline(
        Program& vertex,
        Program& fragment,
        VkRenderPass renderPass,
        VkBool32 blendEnable,
        VkBlendFactor dstBlendFactor,
        VkBool32 depthWrite,
        VkCompareOp depthCompare = VK_COMPARE_OP_LESS,
        VkCullModeFlags cullMode = VK_CULL_MODE_NONE,
        VkBool32 depthTest = VK_TRUE,
        VkColorComponentFlags colorWriteMask = VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT |
                                                VK_COLOR_COMPONENT_B_BIT | VK_COLOR_COMPONENT_A_BIT,
        VkBlendFactor srcBlendFactor = VK_BLEND_FACTOR_ONE,
        // The ink line's normal on location 8 (outline_hull.vert).
        bool hullNormals = false,
        // How source and destination colour are combined (reverse subtract takes away).
        VkBlendOp colorBlendOp = VK_BLEND_OP_ADD);
    bool createShadowPipeline(
        VkRenderPass shadowPass,
        Program& vertex,
        Program& fragment,
        VkBool32 depthBiasEnable,
        VkPipeline* outPipeline,
        bool sampleAlbedo = false);

    VulkanDevice* m_device = nullptr;
    ProgramFactory* m_programs = nullptr;
    VkRenderPass m_geometryPass = VK_NULL_HANDLE;
    VkRenderPass m_transparentPass = VK_NULL_HANDLE;
    VkRenderPass m_halfParticlePass = VK_NULL_HANDLE;

    VkPipelineLayout m_geometryLayout = VK_NULL_HANDLE;
    VkPipelineLayout m_transparentLayout = VK_NULL_HANDLE;
    VkPipelineLayout m_shadowLayout = VK_NULL_HANDLE;
    VkPipelineLayout m_lightingLayout = VK_NULL_HANDLE;
    VkPipelineLayout m_volumeLayout = VK_NULL_HANDLE;
    VkPipelineLayout m_decalLayout = VK_NULL_HANDLE;
    VkPipelineLayout m_tonemapLayout = VK_NULL_HANDLE;
    VkPipelineLayout m_tonemapDrawLayout = VK_NULL_HANDLE;
    VkPipelineLayout m_temporalLayout = VK_NULL_HANDLE;
    VkPipelineLayout m_motionLayout = VK_NULL_HANDLE;
    VkPipelineLayout m_motionBlurLayout = VK_NULL_HANDLE;
    VkPipelineLayout m_depthOfFieldLayout = VK_NULL_HANDLE;
    VkPipelineLayout m_exposureLayout = VK_NULL_HANDLE;
    VkPipelineLayout m_debugLayout = VK_NULL_HANDLE;
    VkPipelineLayout m_screenBounceLayout = VK_NULL_HANDLE;
    VkPipelineLayout m_screenReflectLayout = VK_NULL_HANDLE;
    VkPipelineLayout m_indirectTraceLayout = VK_NULL_HANDLE;
    VkPipelineLayout m_indirectApplyLayout = VK_NULL_HANDLE;
    VkPipelineLayout m_shaftsMarchLayout = VK_NULL_HANDLE;
    VkPipelineLayout m_shaftsApplyLayout = VK_NULL_HANDLE;
    VkPipelineLayout m_bloomLayout = VK_NULL_HANDLE;
    VkPipeline m_shadow = VK_NULL_HANDLE;
    VkPipeline m_shadowCutout = VK_NULL_HANDLE;
    VkPipeline m_shadowPoint = VK_NULL_HANDLE;
    VkPipeline m_lighting = VK_NULL_HANDLE;
    VkPipeline m_lightingDisney = VK_NULL_HANDLE;
    VkPipeline m_lightingToon = VK_NULL_HANDLE;
    VkPipeline m_lightingComic = VK_NULL_HANDLE;
    VkPipeline m_lightingWatercolor = VK_NULL_HANDLE;
    VkPipeline m_lightingAdd = VK_NULL_HANDLE;
    VkPipeline m_lightingDisneyAdd = VK_NULL_HANDLE;
    VkPipeline m_lightingToonAdd = VK_NULL_HANDLE;
    VkPipeline m_lightingComicAdd = VK_NULL_HANDLE;
    VkPipeline m_lightingWatercolorAdd = VK_NULL_HANDLE;
    VkPipeline m_lightingAddWide = VK_NULL_HANDLE;
    VkPipeline m_lightingDisneyAddWide = VK_NULL_HANDLE;
    VkPipeline m_lightingToonAddWide = VK_NULL_HANDLE;
    VkPipeline m_lightingComicAddWide = VK_NULL_HANDLE;
    VkPipeline m_lightingWatercolorAddWide = VK_NULL_HANDLE;
    VkPipeline m_lightingSoftToon = VK_NULL_HANDLE;
    VkPipeline m_lightingSoftToonAdd = VK_NULL_HANDLE;
    VkPipeline m_lightingSoftToonAddWide = VK_NULL_HANDLE;
    VkPipeline m_lightVolume = VK_NULL_HANDLE;
    VkPipeline m_lightMark = VK_NULL_HANDLE;
    VkPipeline m_lightRestore = VK_NULL_HANDLE;
    VkPipeline m_depthResolve = VK_NULL_HANDLE;
    VkPipeline m_decal = VK_NULL_HANDLE;
    VkPipeline m_decalNormal = VK_NULL_HANDLE;
    VkPipeline m_shadowMask = VK_NULL_HANDLE;
    VkPipeline m_screenOcclusion = VK_NULL_HANDLE;
    VkPipeline m_contactShadow = VK_NULL_HANDLE;
    VkPipeline m_transparent = VK_NULL_HANDLE;
    VkPipeline m_transparentAdditive = VK_NULL_HANDLE;
    VkPipeline m_transparentEmissive = VK_NULL_HANDLE;
    VkPipeline m_transparentOpaque = VK_NULL_HANDLE;
    std::unordered_map<std::string, VkPipeline> m_namedTransparent;
    std::unordered_map<std::string, VkPipeline> m_namedHalf;
    VkPipeline m_halfComposite = VK_NULL_HANDLE;
    VkPipeline m_tonemap = VK_NULL_HANDLE;
    VkPipeline m_tonemapAa = VK_NULL_HANDLE;
    VkPipeline m_smaa = VK_NULL_HANDLE;
    VkPipeline m_smaaTarget = VK_NULL_HANDLE;
    VkPipeline m_temporal = VK_NULL_HANDLE;
    VkPipeline m_taaResolve = VK_NULL_HANDLE;
    VkPipeline m_taaPresent = VK_NULL_HANDLE;
    VkPipeline m_motion = VK_NULL_HANDLE;
    VkPipeline m_motionShutter = VK_NULL_HANDLE;
    VkPipeline m_motionHull = VK_NULL_HANDLE;
    VkPipeline m_motionHullShutter = VK_NULL_HANDLE;
    VkPipelineLayout m_motionHullLayout = VK_NULL_HANDLE;
    std::unique_ptr<Program> m_motionHullVert;
    std::unique_ptr<Program> m_motionHullFrag;
    VkPipeline m_outline = VK_NULL_HANDLE;
    VkPipeline m_outlineRing = VK_NULL_HANDLE;
    VkPipelineLayout m_outlineLayout = VK_NULL_HANDLE;
    std::unique_ptr<Program> m_outlineVert;
    std::unique_ptr<Program> m_outlineFrag;
    VkPipeline m_motionBlur = VK_NULL_HANDLE;
    VkPipeline m_depthOfField = VK_NULL_HANDLE;
    VkPipeline m_overdrawGequal = VK_NULL_HANDLE;
    VkPipeline m_overdrawEqual = VK_NULL_HANDLE;
    VkPipeline m_overdrawView = VK_NULL_HANDLE;
    VkPipelineLayout m_overdrawLayout = VK_NULL_HANDLE;
    std::unique_ptr<Program> m_overdrawVert;
    std::unique_ptr<Program> m_overdrawFrag;
    std::unique_ptr<Program> m_motionVert;
    std::unique_ptr<Program> m_motionFrag;
    VkPipeline m_exposureMeter = VK_NULL_HANDLE;
    VkPipeline m_debug = VK_NULL_HANDLE;
    VkPipeline m_bloomPrefilter = VK_NULL_HANDLE;
    VkPipeline m_bloomDownsample = VK_NULL_HANDLE;
    VkPipeline m_bloomUpsampleAdd = VK_NULL_HANDLE;
    VkPipeline m_bloomCombine = VK_NULL_HANDLE;
    VkPipeline m_screenBounce = VK_NULL_HANDLE;
    VkPipeline m_screenReflect = VK_NULL_HANDLE;
    VkPipeline m_distanceFog = VK_NULL_HANDLE;
    VkPipeline m_indirectTrace = VK_NULL_HANDLE;
    VkPipeline m_indirectApply = VK_NULL_HANDLE;
    VkPipeline m_shaftsMarch = VK_NULL_HANDLE;
    VkPipeline m_shaftsApply = VK_NULL_HANDLE;
    VkPipeline m_skinScatter = VK_NULL_HANDLE;
    VkPipeline m_halfMinMax = VK_NULL_HANDLE;
    VkPipeline m_halfScene = VK_NULL_HANDLE;
    VkPipeline m_ui = VK_NULL_HANDLE;
    VkPipelineLayout m_uiLayout = VK_NULL_HANDLE;
    std::unordered_map<std::string, CachedGeometry> m_geometry;
    CachedGeometry m_depthPrepass;
    bool m_depthPrepassTried = false;
    VkPipeline m_occlusionBox = VK_NULL_HANDLE;
    VkPipelineLayout m_occlusionLayout = VK_NULL_HANDLE;
    std::unique_ptr<Program> m_occlusionVert;
    std::unique_ptr<Program> m_occlusionFrag;
    bool m_occlusionTried = false;
};

} // namespace mh
