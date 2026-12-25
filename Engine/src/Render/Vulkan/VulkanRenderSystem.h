#pragma once

#include "MostlyHarmless/GpuBuffer.h"
#include "MostlyHarmless/GpuTexture.h"
#include "MostlyHarmless/Light.h"
#include "MostlyHarmless/LightClusters.h"
#include "MostlyHarmless/Matrix4.h"
#include "MostlyHarmless/Program.h"
#include "MostlyHarmless/DepthPrepass.h"
#include "MostlyHarmless/Occlusion.h"
#include "MostlyHarmless/Frustum.h"
#include "MostlyHarmless/RenderSystem.h"
#include "MostlyHarmless/SkinPalette.h"
#include "MostlyHarmless/Texture.h"
#include "MostlyHarmless/Vector3.h"
#include "Render/MeshDrawPlan.h"
#include "Render/MotionKey.h"
#include "Render/MotionPose.h"
#include "Render/SceneGrade.h"
#include "Render/Vulkan/VulkanDeferredTargets.h"
#include "Render/ShadowAtlas.h"
#include "Render/Vulkan/VulkanCompute.h"
#include "Render/Vulkan/VulkanDescriptors.h"
#include "Render/Vulkan/VulkanDevice.h"
#include "Render/Vulkan/VulkanGpuMeshCache.h"
#include "Render/Vulkan/VulkanPipelines.h"
#include "Render/Vulkan/VulkanLiquidSurface.h"
#include "Render/Vulkan/VulkanVirtualGeometry.h"
#include "Render/Vulkan/VulkanReactiveFog.h"
#include "Render/Vulkan/VulkanSwapchain.h"

#include <array>
#include <cstddef>
#include <cstdlib>
#include <cstring>
#include <type_traits>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <unordered_map>
#include <vector>

namespace mh
{

class Mesh;

class VulkanRenderSystem final : public RenderSystem
{
public:
    VulkanRenderSystem() = default;
    ~VulkanRenderSystem() override;

    bool init(Window& window) override;
    void resize(int width, int height) override;
    void beginFrame() override;
    void setViewProjection(const Matrix4& view, const Matrix4& projection) override;
    void setCameraPosition(const vector3& position) override;
    void setLights(const LightData* lights, std::uint32_t count) override;
    std::unique_ptr<Texture> createTexture(
        const Image& image,
        GpuSamplerMode sampler = GpuSamplerMode::RepeatMipLinear) override;
    bool supportsCompressedTextures() const override;
    bool supportsSkyOcclusion() const override { return true; }
    bool supportsSkyImage() const override { return true; }
    std::unique_ptr<Texture> createSkyCube(
        const SkyImageInfo& info,
        const std::uint8_t* pixels,
        std::size_t byteCount) override;
    std::unique_ptr<Texture> createCompressedTexture(const CompressedImage& image) override;
    std::unique_ptr<Texture> createCompressedTextureWith(const CompressedImage& image, GpuSamplerMode sampler) override;
    void waitIdle() override;
    void forgetTexture(Texture* texture) override;
    void forgetMesh(const Mesh& mesh) override;
    void drawMesh(
        const Mesh& mesh,
        const Material& material,
        const Matrix4& world,
        std::uint32_t indexOffset,
        std::uint32_t indexCount,
        const Matrix4* skinPalette = nullptr,
        std::uint32_t skinCount = 0,
        const void* motionObject = nullptr,
        std::uint32_t motionSlot = 0,
        float dissolve = 0.f,
        float dissolveStyle = 0.f,
        const vector3* dissolveEdge = nullptr,
        float highlight = 0.f,
        const vector3* highlightColor = nullptr,
        bool outline = false,
        const vector3* outlineColor = nullptr,
        bool water = false,
        const vector3* waterColor = nullptr) override;
    void beginMeshBatch() override;
    void endMeshBatch() override;
    void flushMeshBatch() override;
    GpuCompute* compute() override { return m_computeReady ? &m_compute : nullptr; }
    void drawLiquidSurface(const LiquidSurfaceDraw& draw) override;
    bool virtualGeometryTarget(VirtualGeometryTarget& out) const override;
    void drawShadowCaster(
        const Mesh& mesh, const Material& material, const Matrix4& world, std::uint32_t indexOffset, std::uint32_t indexCount,
        float push, float dissolve, float dissolveStyle) override;
    void setMeshShadowCasting(bool cast) override { m_noShadowNext = !cast; }
    void drawVirtualGeometry(const VirtualGeometryDraw& draw) override;
    Matrix4 instanceViewProjection() const override { return m_projection * m_view; }
    // Instance 0 is a single draw on the push constants (instance.inc.glsl).
    std::uint32_t indirectFirstInstance(std::uint32_t firstRecord = 1) const override { return firstRecord; }
    std::unique_ptr<Texture> createDynamicTexture(int width, int height) override;
    bool updateTexture(Texture* texture, const void* pixels) override;
    bool instancesCastShadows() const override { return true; }
    void drawMeshInstances(const Mesh& mesh, const Material& material, const InstancedMeshDraw& draw) override;
    void drawReactiveFog(const ReactiveFogDraw& fog) override;
    void drawTransparent(
        const Mesh& mesh,
        Texture* texture,
        const Matrix4& world,
        std::uint32_t indexOffset,
        std::uint32_t indexCount,
        TransparentBlend blend = TransparentBlend::Alpha,
        const float* color = nullptr,
        const char* shader = nullptr,
        const Matrix4* skinPalette = nullptr,
        std::uint32_t skinCount = 0,
        bool halfRes = false,
        float dissolve = 0.f,
        float dissolveStyle = 0.f) override;
    bool isLowFrequency(const Matrix4& world, const Aabb& local) const override;
    bool boxInView(const Aabb& worldBox) const override
    {
        return !m_hasFrustum || frustumContains(m_frustum, worldBox);
    }
    void drawForward(
        const Mesh& mesh,
        Texture* texture,
        const Matrix4& world,
        std::uint32_t indexOffset,
        std::uint32_t indexCount,
        const float* color = nullptr,
        const char* shader = nullptr,
        const Matrix4* skinPalette = nullptr,
        std::uint32_t skinCount = 0) override;
    void drawUi(const Mesh& mesh, Texture* texture, const Matrix4& canvasProj, const UiScissor* scissor = nullptr) override;
    void endFrame() override;
    void present() override;
    void shutdown() override;
    const char* name() const override { return "vulkan"; }
    void tagTransparentOrder(int order, float tie) override;
    void tagTransparentSorted() override;
    int framebufferWidth() const override { return static_cast<int>(m_swapchain.extent().width); }
    int framebufferHeight() const override { return static_cast<int>(m_swapchain.extent().height); }
    void tagSpriteFx(const SpriteFxBlock& fx) override;
    void tagSecondTexture(Texture* texture, const SpriteFxBlock& how) override;
    void tagUiFx(const SpriteFxBlock& fx) override;
    bool beginWorkerUploads() override;
    void endWorkerUploads() override;
    void setVsync(bool enabled) override;
    void noteScreenOcclusion(int aoMode, bool cavity, bool contact) override;
    bool requestPresentedCapture() override;
    bool requestHiddenCapture() override;
    bool presentedCaptureArmed() const override { return m_presentCaptureArmed; }
    bool requestHiddenFrameInto(Texture* target) override;
    bool takePresentedCapture(Image& out) override;

private:
    static constexpr uint32_t kMaxFrames = VulkanDeferredTargets::kMaxFrames;
    static_assert(
        VulkanDevice::kRetireFrames >= kMaxFrames,
        "a retired texture must outlive every frame in flight");

    struct FrameUBO
    {
        float viewPos[4]{0.f, 1.25f, 4.f, 0.f};
        float lightCount[4]{};
        float ambient[4]{0.08f, 0.08f, 0.08f, 0.f};
        float background[4]{0.12f, 0.12f, 0.14f, 0.f};
        float invViewProj[16]{1.f, 0, 0, 0, 0, 1.f, 0, 0, 0, 0, 1.f, 0, 0, 0, 0, 1.f};
        float lightPosType[kMaxLights][4]{};
        float lightColorIntensity[kMaxLights][4]{};
        float lightDirRange[kMaxLights][4]{};
        float lightSpot[kMaxLights][4]{};
        float lightShadow[kMaxLights][4]{};
        float shadowMatrix[kMaxShadowLights * 6][16]{};
        // The scene sky (Sky.h). The lighting and reflection shaders declare it last.
        float sky[kSkyBlockVectors][4]{};
        // The tile of each shadow map in the atlas, indexed like shadowMatrix. The shaders
        // that read shadows declare it after the sky.
        float shadowTile[kMaxShadowLights * 6][4]{};
        // x: shadowFilterPhase.
        float shadowParams[4]{};
        // The scene's settings for the style in use, Soft toon (SoftToon.h) or Watercolor
        // comic (Watercolor.h). Only their lighting shaders declare them.
        float style[kStyleBlockVectors][4]{};
        // The scene's fog (Fog.h): the fog pass and the transparent shaders declare it last
        // (fog_frame_vulkan.glsl).
        float fog[kFogBlockVectors][4]{};
    };
    // Above the Vulkan minimum range of 16384: init checks the device limit.
    static_assert(sizeof(FrameUBO) <= 65536, "FrameUBO exceeds the uniform buffer range desktop drivers give");

    struct PushConstants
    {
        Matrix4 mvp;
        Matrix4 model;
    };
    static_assert(sizeof(PushConstants) == VulkanPipelines::kPushConstantSize);

    struct GeometryPushConstants
    {
        Matrix4 mvp;
        Matrix4 model;
        // rgb is the albedo tint. a is alphaCutoff for the cutout shaders.
        float color[4]{1.f, 1.f, 1.f, 1.f};
        // terrain0: maxHeight, worldTiling, heightDirtStart, heightRockStart
        // terrain1: heightSnowStart, slopeStart, slopeFull, triplanarStrength
        float terrain0[4]{8.f, 0.2f, 0.30f, 0.55f};
        float terrain1[4]{0.80f, 0.35f, 0.70f, 0.85f};
        float styleMetallic = 0.f;
        float styleRoughness = 1.f;
        // Fragment only. Non-terrain shaders read these at bytes 184 and 188.
        float lodFade = 0.f;
        float lodInvert = 0.f;
        float dissolve = 0.f;
        float dissolveStyle = 0.f;
        float sweepMinY = 0.f;
        float sweepHeight = 1.f;
    };
    static_assert(sizeof(GeometryPushConstants) == VulkanPipelines::kGeometryPushConstantSize);
    static_assert(offsetof(GeometryPushConstants, lodFade) == 184);
    static_assert(offsetof(GeometryPushConstants, lodInvert) == 188);
    static_assert(offsetof(GeometryPushConstants, dissolve) == 192);
    static_assert(offsetof(GeometryPushConstants, dissolveStyle) == 196);
    static_assert(offsetof(GeometryPushConstants, sweepMinY) == 200);
    static_assert(offsetof(GeometryPushConstants, sweepHeight) == 204);

    struct ShadowPushConstants
    {
        Matrix4 mvp;
        Matrix4 model;
        float lodFade = 0.f;
        float lodInvert = 0.f;
        float dissolve = 0.f;
        float dissolveStyle = 0.f;
        float sweepMinY = 0.f;
        float sweepHeight = 1.f;
        // shadow_cutout: a masked face's faceShade (FaceShade.h), 0 for any other caster.
        float faceShade = 0.f;
    };
    static_assert(sizeof(ShadowPushConstants) == VulkanPipelines::kShadowPushConstantSize);
    static_assert(offsetof(ShadowPushConstants, faceShade) == VulkanPipelines::kPushConstantSize + 24u);
    static_assert(offsetof(ShadowPushConstants, lodFade) == VulkanPipelines::kPushConstantSize);
    static_assert(offsetof(ShadowPushConstants, lodInvert) == VulkanPipelines::kPushConstantSize + 4u);
    static_assert(offsetof(ShadowPushConstants, dissolve) == VulkanPipelines::kPushConstantSize + 8u);
    static_assert(offsetof(ShadowPushConstants, dissolveStyle) == VulkanPipelines::kPushConstantSize + 12u);
    static_assert(offsetof(ShadowPushConstants, sweepMinY) == VulkanPipelines::kPushConstantSize + 16u);
    static_assert(offsetof(ShadowPushConstants, sweepHeight) == VulkanPipelines::kPushConstantSize + 20u);

    struct OpaqueDraw
    {
        const Mesh* mesh = nullptr;
        std::string shaderName;
        bool terrain = false;
        GeometryPushConstants push{};
        VkDescriptorSet textures = VK_NULL_HANDLE;
        std::uint32_t indexOffset = 0;
        std::uint32_t indexCount = 0;
        std::uint32_t skinOffset = 0;
        OpaqueBucket bucket = OpaqueBucket::Small;
        const void* motionObject = nullptr;
        uint32_t motionSlot = 0;
        bool doubleSided = false;
        // Base-pass pipeline (EQUAL for Prepassed), resolved when queued: sort key and bind.
        VkPipeline pipeline = VK_NULL_HANDLE;
        // This frame's skin palette, in m_framePoses, for the motion pass. 0 bones: none.
        std::uint32_t poseFirst = 0;
        std::uint32_t poseCount = 0;
    };

    struct MotionDraw
    {
        const Mesh* mesh = nullptr;
        uint32_t indexOffset = 0;
        uint32_t indexCount = 0;
        uint32_t skinOffset = 0;
        // The palette of the history's frame (set 1): skinOffset again when the pose did
        // not change, and 0, no skin, for a mesh without one.
        uint32_t prevSkinOffset = 0;
        Matrix4 mvp = Matrix4::identity();
        Matrix4 prevMvp = Matrix4::identity();
    };

    struct OutlineDraw
    {
        const Mesh* mesh = nullptr;
        uint32_t indexOffset = 0;
        uint32_t indexCount = 0;
        uint32_t skinOffset = 0;
        Matrix4 mvp = Matrix4::identity();
        Matrix4 model = Matrix4::identity();
        float lodFade = 0.f;
        float lodInvert = 0.f;
        float dissolve = 0.f;
        float dissolveStyle = 0.f;
        float color[4]{1.f, 1.f, 1.f, 1.f};
    };

    struct OcclusionRequest
    {
        OcclusionKey key;
        Aabb bounds;
    };

    struct OcclusionIssued
    {
        OcclusionKey key;
        // Padded box the query rasterized. A result only hides a draw still inside it.
        Aabb box;
    };

    struct WorkerCommands
    {
        VkCommandPool pool = VK_NULL_HANDLE;
        std::vector<VkCommandBuffer> buffers;
        std::uint32_t used = 0;
        // Scratch: the casters of one run that a shadow map keeps.
        std::vector<std::uint32_t> visible;
    };

    struct Frame
    {
        VkCommandBuffer commandBuffer = VK_NULL_HANDLE;
        VkSemaphore imageAvailable = VK_NULL_HANDLE;
        VkSemaphore renderFinished = VK_NULL_HANDLE;
        VkFence inFlight = VK_NULL_HANDLE;
        std::unique_ptr<GpuBuffer> ubo;
        // The clustered light grid of this frame.
        std::unique_ptr<GpuBuffer> clusters;
        std::unique_ptr<GpuBuffer> skin;
        std::uint32_t skinCursor = 1;
        // One world matrix per instanced draw of this frame, bound as vertex binding 2.
        // Slot 0 is the identity and belongs to single draws, so a batch never starts there.
        std::unique_ptr<GpuBuffer> instances;
        std::uint32_t instanceCursor = 1;
        // Where the pool threads record (parallelFor): one command pool a worker, reset when
        // the slot comes round again, and the secondary command buffers taken from it.
        std::vector<WorkerCommands> workers;
        VkQueryPool occlusion = VK_NULL_HANDLE;
        VkQueryPool gpuStamp = VK_NULL_HANDLE;
        std::uint32_t gpuStampMask = 0;
        std::uint32_t occlusionIssued = 0;
        vector3 occlusionCameraPos{};
        vector3 occlusionCameraAxis{};
        std::vector<OcclusionIssued> occlusionIssuedKeys;
    };

    struct ShadowDraw
    {
        const Mesh* mesh = nullptr;
        Matrix4 world = Matrix4::identity();
        std::uint32_t indexOffset = 0;
        std::uint32_t indexCount = 0;
        std::uint32_t skinOffset = 0;
        // The pose a skinned draw casts with (shadowPoseKey), for its content key.
        std::uint64_t poseKey = 0;
        float lodFade = 0.f;
        float lodInvert = 0.f;
        float dissolve = 0.f;
        float dissolveStyle = 0.f;
        Aabb bounds;
        bool cutout = false;
        float alphaCutoff = 0.5f;
        Texture* albedo = nullptr;
        // A masked face (FaceShadowCast::Masked), drawn twice: faceShade for the parts that
        // are not the face, minus faceShade for the face (shadow_cutout.frag), and its mask.
        // 0 for any other caster.
        float faceShade = 0.f;
        Texture* faceMask = nullptr;
        // A face (Pushed or Masked): the face casts pushed back along each light
        // (faceShadowWorld, Render/ShadowMaps.h).
        bool facePush = false;
        // Not 0: pushed back by this much instead (drawShadowCaster). facePush is set too.
        float push = 0.f;
    };

    struct TransparentDraw
    {
        const Mesh* mesh = nullptr;
        Texture* texture = nullptr;
        Matrix4 world = Matrix4::identity();
        std::uint32_t indexOffset = 0;
        std::uint32_t indexCount = 0;
        TransparentBlend blend = TransparentBlend::Alpha;
        float color[4]{1.f, 1.f, 1.f, 1.f};
        bool opaque = false;
        // Non-empty: pipeline from shaders/vulkan/<name>. Empty uses the sprite pipelines.
        std::string shader;
        std::uint32_t skinOffset = 0;
        bool halfRes = false;
        bool halfConsumed = false;
        float dissolve = 0.f;
        float dissolveStyle = 0.f;
        bool manualOrder = false;
        int sortOrder = 0;
        float sortTie = 0.f;
        // A draw that adds, sorted by distance with those that blend (tagTransparentSorted).
        bool sorted = false;
        SpriteFxBlock fx{};
        // A particle card's second texture (tagSecondTexture). Null for every other draw.
        Texture* second = nullptr;
        // The ink line's object (drawMesh's motionObject and slot), for its motion. Null
        // for every other draw.
        const void* motionObject = nullptr;
        std::uint32_t motionSlot = 0;
    };

    struct UiDraw
    {
        const Mesh* mesh = nullptr;
        Texture* texture = nullptr;
        Matrix4 canvasProj = Matrix4::identity();
        bool scissor = false;
        int scissorX = 0;
        int scissorY = 0;
        int scissorW = 0;
        int scissorH = 0;
        SpriteFxBlock fx{};
    };

    bool createFrames();
    std::uint32_t uploadSkin(const Matrix4* palette, std::uint32_t count);
    // drawMesh's palette: its place in the ring is taken now and the palette is copied to
    // m_framePoses (poseFirst). Writing it to the ring and hashing it for the shadow tiles
    // wait for runSkinJobs, which does every palette of the frame on the pool. Returns the
    // ring offset, 0 for no palette or a full ring; job is then kNoSkinJob.
    // lasting: the palette stays where it is until the jobs run (a mesh batch), so it is
    // not copied here: the job copies it, on its worker.
    static constexpr std::uint32_t kNoSkinJob = ~0u;
    std::uint32_t queueSkin(const Matrix4* palette, std::uint32_t count, std::uint32_t& job, bool lasting);
    // What drawMesh does with a mesh once its plan is made (planMeshDraw): queues its opaque
    // and shadow draws and runs its overlay passes. Frame thread, in the order of the calls.
    void commitMesh(
        const MeshDrawInput& input,
        const MeshDrawPlan& plan,
        const Matrix4& viewProj,
        const Matrix4* skinPalette,
        std::uint32_t skinCount,
        bool lastingPalette);
    MeshDrawView meshDrawView() const;
    // endFrame, before anything reads a pose key.
    void runSkinJobs();
    // One command pool a worker for this frame slot. False when one could not be created:
    // the caller then records on the frame's own command buffer.
    bool ensureWorkerCommands();
    // Any worker, for itself: a secondary command buffer of this frame, null on failure.
    VkCommandBuffer workerCommandBuffer(unsigned worker);
    void destroyWorkerCommands();
    bool recreateSwapchain(int width, int height);
    void executePass(FramePassId pass);
    void resolveDepthForLighting(VkCommandBuffer commandBuffer);
    bool copyNormalForDecals(VkCommandBuffer commandBuffer);
    void drawDecals(VkCommandBuffer commandBuffer);
    void drawLightingPass(VkCommandBuffer commandBuffer);
    bool ensureScreenOcclusionDefaults();
    void recordScreenOcclusion(VkCommandBuffer commandBuffer);
    // What recordScreenOcclusion draws. prepareScreenOcclusion fills it at the start of
    // endFrame, with the descriptor write those passes and the lighting pass read.
    struct ScreenOcclusionPlan
    {
        bool drawContact = false;
        bool drawOcclusion = false;
    };
    ScreenOcclusionPlan m_occlusionPlan;
    void prepareScreenOcclusion();
    void flushOpaque();
    void drawOverdraw(VkCommandBuffer commandBuffer);
    bool drawOverdrawCommand(VkCommandBuffer commandBuffer, const OpaqueDraw& draw, VkPipeline pipeline);
    void collectMotion();
    // Temporal anti-aliasing is on for this frame: the project asks for it and nothing it
    // needs is missing. Decided in setViewProjection, which applies the jitter.
    bool taaActive() const;
    // The resolve into history image `write`. False when its descriptors are missing.
    bool drawTaaResolve(VkCommandBuffer commandBuffer, int write);
    // The render scale in force: the project's under temporal anti-aliasing, else 1.
    float activeRenderScale() const;
    // The size the scene should be drawn at: the swapchain's size times that scale.
    VkExtent2D wantedRenderExtent() const;
    // Viewport and scissor of a pass that draws the scene, at m_renderExtent.
    // setSwapchainViewport is for the passes that draw the picture.
    void setRenderViewport(VkCommandBuffer commandBuffer);
    void drawMotion(VkCommandBuffer commandBuffer);
    // The ink line's motion (motion_hull.vert), over the depth the transparent pass wrote.
    void drawHullMotion(VkCommandBuffer commandBuffer);
    void drawOutlineMask(VkCommandBuffer commandBuffer);
    bool drawMotionBlur(VkCommandBuffer commandBuffer);
    // The camera's depth of field, over the picture so far: the motion blur's when
    // blurred, the lit picture otherwise. True when the tonemap is to read its result.
    bool drawDepthOfField(VkCommandBuffer commandBuffer, bool blurred);
    bool ensureOcclusionPools();
    void collectOcclusionResults();
    bool ensureGpuStampPools();
    void collectGpuStampResults();
    void writeGpuStamp(std::uint32_t index);
    bool occlusionHides(const OcclusionKey& key, const Aabb& worldBounds) const;
    void issueOcclusionQueries();
    // What a geometry loop last bound. Draws sorted by pipeline, textures and mesh then only
    // rebind what changes. Every geometry pipeline shares geometryLayout, so a pipeline
    // switch keeps the bound sets.
    struct OpaqueBindState
    {
        VkPipeline pipeline = VK_NULL_HANDLE;
        VkDescriptorSet textures = VK_NULL_HANDLE;
        std::uint32_t skinOffset = ~0u;
        bool frameSetBound = false;
        VkBuffer vertex = VK_NULL_HANDLE;
        VkBuffer skin = VK_NULL_HANDLE;
        VkBuffer index = VK_NULL_HANDLE;
        bool instancesBound = false;
    };
    // A run of sorted opaque draws that differ only in their world matrix. count 1 is a
    // single draw on the push constants. A longer run is one instanced draw whose matrices
    // start at firstInstance in the frame instance buffer.
    struct OpaqueBatch
    {
        std::uint32_t first = 0;
        std::uint32_t count = 1;
        std::uint32_t firstInstance = 0;
    };
    // Room for count world matrices in this frame. Returns the first slot and points out at
    // it, or 0 when the buffer is full: the caller then draws those meshes one by one.
    std::uint32_t reserveInstances(std::uint32_t count, InstanceRecord*& out);
    void buildOpaqueBatches();
    VkBuffer instanceBuffer() const;
    bool drawOpaqueCommand(
        VkCommandBuffer commandBuffer,
        const OpaqueDraw& draw,
        VkPipeline pipeline,
        std::uint32_t skinOffset,
        OpaqueBindState& state,
        const OpaqueBatch& batch);
    void drawShadowPass();
    void drawBloomPass();
    // Styles that opt in. Half-res trace, then a full-res add onto HDR.
    void drawIndirect(VkCommandBuffer commandBuffer);
    bool ensureIndirectTargets();
    // Disney only. Where a short screen trace hits, replaces the sky fallback with the lit color.
    void drawScreenReflection(VkCommandBuffer commandBuffer);
    // The scene's fog over the lit picture and the background (distance_fog.frag), after the
    // light and its reflections.
    void drawDistanceFog(VkCommandBuffer commandBuffer);
    // The sun's light shafts (LightShafts.h): the half-size march, then the upsample added to
    // the HDR. After the fog, before the transparent draws.
    void drawLightShafts(VkCommandBuffer commandBuffer);
    bool ensureShaftTargets();
    // What the march of this frame is to walk, and whether it can (its pipelines, its
    // targets); and in the frame block, whether the frame has the fog's own picture.
    void prepareLightShafts();
    LightShaftBlock m_shaftsBlock{};
    bool m_shaftsReady = false;
    // Disney only, and only when a gbuffer_skin mesh was queued. Blurs diffuse light.
    void drawSkinScatter(VkCommandBuffer commandBuffer);
    // After lighting. Disney meters diffuse luminance. Other styles write exposure 1.
    void drawExposureMeter(VkCommandBuffer commandBuffer);
    // Writes the half-res color average and depth min/max. Large particles sample the min/max.
    void downsampleHalf(VkCommandBuffer commandBuffer);
    // Large particle and sprite draws into the half-res color target. Runs before the
    // transparent render pass so HDR is still only a sampled image.
    bool drawHalfRes(VkCommandBuffer commandBuffer);
    void drawTransparentPass();
    // Copies this frame's HDR target into a sampled image before transparent draws.
    bool copySceneForDistortion();
    void drawUiPass(VkCommandBuffer commandBuffer);
    void setSwapchainViewport(VkCommandBuffer commandBuffer);
    void destroyGpuTextures();

    Window* m_window = nullptr;
    VulkanDevice m_device;
    VulkanSwapchain m_swapchain;
    VulkanDeferredTargets m_targets;
    VulkanDescriptors m_descriptors;
    VulkanPipelines m_pipelines;
    VulkanReactiveFog m_fog;
    VulkanLiquidSurface m_liquid;
    // Liquid surfaces of this frame, drawn first inside the transparent pass.
    std::vector<LiquidSurfaceDraw> m_liquidDraws;
    VulkanCompute m_compute;
    bool m_computeReady = false;
    // Virtualized geometry of this frame, made into G-buffer pixels after the meshes.
    VulkanVirtualGeometry m_virtual;
    VirtualGeometryDraw m_virtualDraw;
    std::vector<VirtualGeometryMaterial> m_virtualMaterials;
    bool m_virtualPending = false;
    // The buffers of this frame's virtual geometry are bound to the slot's set and some
    // instance moved: drawMotion draws their motion vectors.
    bool m_virtualMotionReady = false;
    // The frame's virtual geometry has highlights or dissolve edges for the transparent
    // pass, and outlines for the mask.
    bool m_virtualOverlay = false;
    bool m_virtualOutline = false;
    // Some material of the frame's virtual geometry has two sides.
    bool m_virtualTwoSided = false;
    void pushVirtualOverlay(VkCommandBuffer commandBuffer, float what);
    // The drawMesh being made is drawShadowCaster's.
    bool m_shadowOnlyNext = false;
    // setMeshShadowCasting(false): the drawMesh being made is left out of the shadow maps.
    bool m_noShadowNext = false;
    float m_shadowPushNext = 0.f;
    void drawVirtual(VkCommandBuffer commandBuffer);
    // drawMeshInstances of the frame, drawn into the G-buffer after the opaque meshes.
    struct InstancedDraw
    {
        const Mesh* mesh = nullptr;
        VkPipeline pipeline = VK_NULL_HANDLE;
        VkDescriptorSet textures = VK_NULL_HANDLE;
        GeometryPushConstants push{};
        InstancedMeshDraw run;
        std::uint32_t skinOffset = 0;
    };
    std::vector<InstancedDraw> m_instancedDraws;
    // The runs of the frame that cast shadows, with what a worker cannot look up itself.
    struct InstancedCaster
    {
        const VulkanGpuMesh* gpu = nullptr;
        VkBuffer instances = VK_NULL_HANDLE;
        VkBuffer indirect = VK_NULL_HANDLE;
        InstancedMeshDraw run;
        std::uint32_t skinOffset = 0;
    };
    std::vector<InstancedCaster> m_instancedCasters;
    void drawInstanced(VkCommandBuffer commandBuffer);
    // Opens the G-buffer pass. In endFrame, after the compute work of the frame, which
    // cannot be recorded inside a render pass: nothing is drawn before endFrame anyway.
    void beginGeometryPass();
    void splitGeometryPass(VkCommandBuffer commandBuffer);
    std::array<Frame, kMaxFrames> m_frames{};
    uint32_t m_frameIndex = 0;
    // A frame that is not shown (requestHiddenCapture, requestHiddenFrameInto) is another
    // camera's: it is drawn in the last slot, and for kSideFrames frames after one the
    // frames that are shown keep to the first, so that what each slot holds from the frame
    // before (the histories of the temporal resolve and of the indirect light, the worlds
    // the motion is measured from) stays one camera's. m_lastSlot: the slot of the frame
    // submitted last.
    static constexpr int kSideFrames = 240;
    int m_sideFrames = 0;
    uint32_t m_lastSlot = 0;
    // The frames shown so far, and the count at the last one drawn in each slot (0: none
    // since a frame that was not shown): how far back a slot's own history is.
    std::uint64_t m_shownFrames = 0;
    std::array<std::uint64_t, kMaxFrames> m_slotShown{};
    static constexpr std::uint32_t kGpuStampCount = 7;
    float m_timestampPeriod = 0.f;
    std::uint32_t m_timestampValidBits = 0;
    bool m_gpuStampsUnsupported = false;
    uint32_t m_imageIndex = 0;
    bool m_frameOpen = false;

    std::unique_ptr<ProgramFactory> m_programFactory;
    std::unique_ptr<GpuBufferFactory> m_bufferFactory;
    std::unique_ptr<GpuTextureFactory> m_textureFactory;
    std::unique_ptr<VulkanGpuMeshCache> m_meshes;
    std::unique_ptr<Texture> m_white;
    std::unique_ptr<Texture> m_gradeLut;
    // The neutral strip (makeNeutralGradeLut): the scene grade's first table when it has only a second.
    std::unique_ptr<Texture> m_neutralGradeLut;
    // 1 x 1 black, in the debug set's sky binding while the sky has no picture.
    std::unique_ptr<Texture> m_skyBlankCube;
    // The cube view each frame's debug set holds, so the set is written only on a change.
    // Null after the picture is let go: a new view may come back with the old handle.
    VkImageView m_skyCubeWritten[VulkanDeferredTargets::kMaxFrames]{};
    // Writes this frame's sky binding when its picture changed. Only with the frame open.
    void syncSkyCube();
    // A texture from createDynamicTexture: its latest pixels, kept until a frame records the
    // copy, and a mapped staging buffer for each frame in flight, so a copy never waits on
    // the GPU and never overwrites what an earlier frame still reads.
    struct DynamicUpload
    {
        std::vector<std::uint8_t> pixels;
        bool pending = false;
        VkBuffer staging[VulkanDeferredTargets::kMaxFrames]{};
        VmaAllocation allocation[VulkanDeferredTargets::kMaxFrames]{};
        void* mapped[VulkanDeferredTargets::kMaxFrames]{};
    };
    std::unordered_map<Texture*, DynamicUpload> m_dynamicUploads;
    // Staging buffers of a forgotten dynamic texture, freed once no frame can read them.
    struct RetiredStaging
    {
        VkBuffer buffer = VK_NULL_HANDLE;
        VmaAllocation allocation = VK_NULL_HANDLE;
        std::uint32_t framesLeft = 0;
    };
    std::vector<RetiredStaging> m_retiredStaging;
    // Into the open frame's command buffer, before any pass: every pending dynamic upload.
    void recordDynamicUploads(VkCommandBuffer commandBuffer);
    void retireDynamicUpload(DynamicUpload& upload, bool now);
    std::unique_ptr<Texture> m_flatNormal;
    std::unique_ptr<Mesh> m_transparentQuad;
    std::unique_ptr<Texture> m_transparentSprite;
    std::array<std::unique_ptr<Texture>, kMaxFrames> m_sceneGrab{};
    std::array<bool, kMaxFrames> m_sceneGrabReadable{};
    bool m_sceneGrabLogged = false;
    std::array<std::unique_ptr<Texture>, kMaxFrames> m_indirect{};
    std::array<std::unique_ptr<Texture>, kMaxFrames> m_indirectHistory{};
    std::array<VkFramebuffer, kMaxFrames> m_indirectFb{};
    std::array<bool, kMaxFrames> m_indirectHistReadable{};
    std::array<Matrix4, kMaxFrames> m_indirectPrev{};
    std::array<bool, kMaxFrames> m_indirectValid{};
    bool m_indirectLogged = false;
    // The light shafts' half-size picture, one a frame in flight: rgb the light, a the
    // length of each ray.
    std::array<std::unique_ptr<Texture>, kMaxFrames> m_shafts{};
    std::array<VkFramebuffer, kMaxFrames> m_shaftsFb{};
    // The fog's own picture, the march's second (light_shafts.glsl), one for each frame in
    // flight: binding 2 of that frame's set, which every transparent shader declares, so it
    // is made with the targets and not with the first march. Readable: it has been brought
    // to the layout a shader reads it in.
    std::array<std::unique_ptr<Texture>, kMaxFrames> m_shaftsFog{};
    std::array<bool, kMaxFrames> m_shaftsFogReadable{};
    // Stale: the frame's picture is of another size than the targets, because one of their
    // size could not be made. While any frame's is, the march is left out of every frame:
    // done in the frames that have their picture and not in the others, the shafts and the
    // fog's shade would come and go from one frame to the next. beginFrame asks for a stale
    // frame's picture again every kFogPictureRetryFrames frames, counted for each frame by
    // itself, so that each of them is asked for.
    std::array<bool, kMaxFrames> m_shaftsFogStale{};
    static constexpr std::uint32_t kFogPictureRetryFrames = 64;
    std::array<std::uint32_t, kMaxFrames> m_shaftsFogRetry{};
    bool m_shaftsFogLogged = false;
    // False when a frame is left with no picture at all, which only the first call can do.
    bool ensureFogPictures();
    // A picture of the targets' size for one frame, in place of the one it has. False, with
    // nothing changed, when it cannot be made.
    bool makeFogPicture(uint32_t frame);
    bool m_shaftsLogged = false;
    // Image last copied into the normal sample. A new image starts UNDEFINED.
    std::array<VkImage, kMaxFrames> m_normalCopyImage{};
    FrameUBO m_frameUbo{};

    Matrix4 m_view = Matrix4::identity();
    Matrix4 m_projection = Matrix4::identity();
    // Per in-flight slot. The stored frame is the previous submission of that slot.
    struct TemporalHistory
    {
        Matrix4 prevViewProj = Matrix4::identity();
        bool valid = false;
        int write = 0;
    };
    std::array<TemporalHistory, kMaxFrames> m_temporal{};
    // Temporal anti-aliasing (graphics.antiAliasing "taa"). One history for all the frames
    // in flight, unlike m_temporal: VulkanDeferredTargets::ensureTaaHistory says why.
    // The plain matrices are this frame's without the jitter; m_projection carries it.
    // The size the scene is drawn at: the targets, and every pass up to the tonemap. The
    // swapchain's extent is the size of the picture: the history of temporal
    // anti-aliasing, the present pass, the UI, a capture. They are the same unless a
    // render scale is in force.
    VkExtent2D m_renderExtent{};
    Matrix4 m_viewProjPlain = Matrix4::identity();
    Matrix4 m_invViewProjPlain = Matrix4::identity();
    Matrix4 m_taaPrevViewProj = Matrix4::identity();
    float m_taaJitterNdc[2] = {0.f, 0.f};
    std::uint32_t m_taaFrame = 0;
    int m_taaWrite = 0;
    bool m_taaValid = false;
    bool m_taaBroken = false;
    bool m_taaDrewLast = false;
    // Previous node worlds for each in-flight slot, matching that slot's prevViewProj.
    std::array<std::unordered_map<MotionKey, Matrix4, MotionKeyHash>, kMaxFrames> m_motionWorld{};
    // Last submitted frame. Motion blur reads this. The slot map stays with its history image.
    std::unordered_map<MotionKey, Matrix4, MotionKeyHash> m_presentedWorld;
    // The skin palettes of this frame's opaque draws (OpaqueDraw::poseFirst), and the ones
    // each history saw: per in-flight slot beside m_motionWorld, and of the last submitted
    // frame beside m_presentedWorld. A pose changes without the world changing.
    // The palettes of the frame, one after another. Not a vector: a place is taken on the
    // frame thread and may be filled later by a worker, and a vector would write zeros over
    // it first.
    struct PoseArena
    {
        PoseArena() = default;
        PoseArena(const PoseArena&) = delete;
        PoseArena& operator=(const PoseArena&) = delete;
        ~PoseArena() { std::free(data); }
        void clear() { size = 0; }
        // The index of count matrices, not yet written.
        std::size_t take(std::size_t count)
        {
            if (size + count > capacity)
            {
                std::size_t wanted = capacity * 2 > size + count ? capacity * 2 : size + count;
                if (wanted < 1024)
                {
                    wanted = 1024;
                }
                Matrix4* grown = static_cast<Matrix4*>(std::malloc(wanted * sizeof(Matrix4)));
                if (data && size > 0)
                {
                    std::memcpy(static_cast<void*>(grown), data, size * sizeof(Matrix4));
                }
                std::free(data);
                data = grown;
                capacity = wanted;
            }
            const std::size_t first = size;
            size += count;
            return first;
        }
        Matrix4& operator[](std::size_t index) { return data[index]; }
        const Matrix4& operator[](std::size_t index) const { return data[index]; }

        Matrix4* data = nullptr;
        std::size_t size = 0;
        std::size_t capacity = 0;
    };
    PoseArena m_framePoses;
    // The drawMesh calls of an open batch (beginMeshBatch), and the plan of each.
    struct PendingMesh
    {
        MeshDrawInput input;
        const Matrix4* skinPalette = nullptr;
        std::uint32_t skinCount = 0;
    };
    std::vector<PendingMesh> m_pendingMeshes;
    std::vector<MeshDrawPlan> m_pendingPlans;
    bool m_meshBatchOpen = false;
    // True while flushMeshBatch commits: the overlay passes it runs call back into the renderer.
    bool m_meshCommit = false;
    std::array<MotionPoses, kMaxFrames> m_motionPoses{};
    MotionPoses m_presentedPoses;
    std::uint64_t m_motionStamp = 0;
    Matrix4 m_presentedViewProj = Matrix4::identity();
    bool m_presentedValid = false;
    std::vector<MotionDraw> m_motionDraws;
    std::vector<MotionDraw> m_shutterDraws;
    // The ink line of a mesh in those lists, by its object's key: the previous matrix and
    // palette collectMotion found for the mesh, against the history (red and green) and
    // against the last presented frame (blue and alpha). drawHullMotion draws the line's
    // motion with them after the transparent pass wrote the line's depth.
    struct HullMotion
    {
        Matrix4 prevMvp = Matrix4::identity();
        std::uint32_t prevSkinOffset = 0;
    };
    std::unordered_map<MotionKey, HullMotion, MotionKeyHash> m_hullMotion;
    std::unordered_map<MotionKey, HullMotion, MotionKeyHash> m_hullShutter;
    // drawMotion began its pass this frame, so the motion image holds this frame's motion
    // in the layout the line's pass loads it from.
    bool m_motionDrawn = false;
    // The object whose overlay passes runMeshOverlayPasses is queueing, so the ink line's
    // TransparentDraw carries its motion key. Null outside drawMesh.
    const void* m_overlayMotionObject = nullptr;
    std::uint32_t m_overlayMotionSlot = 0;
    std::vector<OutlineDraw> m_outlineDraws;
    bool m_outlineMasked = false;
    bool m_halfLogged = false;
    Frustum m_frustum{};
    bool m_hasFrustum = false;
    int m_shadowSlot[kMaxLights]{};
    // drawMesh writes the frame block once per frame, not once per draw.
    bool m_frameUboWritten = false;
    static constexpr int kClusteredLightIndex = -2;
    std::vector<std::uint32_t> m_clusterWords;
    LightClusterScratch m_clusterScratch;
    // Where each shadow map of the frame is in the atlas, and what each tile holds.
    ShadowAtlas m_shadowAtlas;
    bool m_shadowHistoryValid = false;
    unsigned m_shadowFrame = 0;
    vector3 m_cameraPos{0.f, 1.25f, 4.f};

    bool m_needsResize = false;
    std::uint32_t m_skinStride = 0;
    bool m_skinDrawOverflow = false;
    bool m_skinBoneOverflow = false;
    LightData m_lights[kMaxLights]{};
    struct DecalDraw
    {
        Matrix4 world = Matrix4::identity();
        Aabb local;
        Texture* albedo = nullptr;
        Texture* normal = nullptr;
        vector3 color{1.f, 1.f, 1.f};
    };

    std::vector<OpaqueDraw> m_opaqueDraws;
    // The second buffers of the two sorts of a frame (parallelStableSort).
    std::vector<OpaqueDraw> m_opaqueSortScratch;
    std::vector<ShadowDraw> m_shadowSortScratch;
    std::vector<OpaqueBatch> m_opaqueBatches;
    // Scratch for the shadow pass, on the frame thread: the casters of one run a map keeps.
    std::vector<std::uint32_t> m_shadowVisible;
    struct SkinJob
    {
        std::uint32_t poseFirst = 0;
        std::uint32_t count = 0;
        std::uint32_t offset = 0;
        // Where the palette still is, when the job has to copy it to poseFirst. Null: copied.
        const Matrix4* source = nullptr;
        // The shadow draws of that mesh, which take the pose key.
        std::uint32_t shadowFirst = 0;
        std::uint32_t shadowCount = 0;
    };
    std::vector<SkinJob> m_skinJobs;
    // What collectMotion found of one opaque draw in the two histories it reads.
    struct MotionProbe
    {
        // Moved or changed pose against the history the resolve reads: a motion draw.
        bool inHistory = false;
        // Its world then, null when the history did not have it.
        const Matrix4* prevWorld = nullptr;
        // Its pose then, when it changed.
        const Matrix4* prevPose = nullptr;
        // Moved against the last frame presented: a motion blur draw.
        bool shifted = false;
        const Matrix4* presentedWorld = nullptr;
        const Matrix4* presentedPose = nullptr;
    };
    std::vector<MotionProbe> m_motionProbes;
    // The casters that differ only in their world matrix (drawShadowPass), with what every
    // map needs of them looked up once, on the frame thread.
    struct ShadowRun
    {
        std::uint32_t first = 0;
        std::uint32_t end = 0;
        const VulkanGpuMesh* gpu = nullptr;
        VkDescriptorSet clipSet = VK_NULL_HANDLE;
    };
    std::vector<ShadowRun> m_shadowRuns;
    // A granular liquid cast into a map: which of the frame's, where its block is, and
    // the pixels of the atlas its box covers.
    struct ShadowHeap
    {
        std::uint32_t liquid = 0;
        std::uint32_t blockOffset = 0;
        LiquidShadowRect rect;
    };
    // One map of the frame: a cascade, a cube face, a spot.
    struct ShadowMapJob
    {
        std::vector<ShadowHeap> heaps;
        int lightIndex = 0;
        int slot = 0;
        int face = 0;
        bool point = false;
        VkPipeline pipeline = VK_NULL_HANDLE;
        ShadowTile tile;
        Matrix4 view = Matrix4::identity();
        Matrix4 viewProj = Matrix4::identity();
        Frustum frustum;
        std::uint64_t viewKey = 0;
        std::uint64_t contentKey = 0;
        bool draw = false;
        VkCommandBuffer commands = VK_NULL_HANDLE;
        // Index count of each draw call recorded, for the frame's counters.
        std::vector<std::uint32_t> drawn;
    };
    std::vector<ShadowMapJob> m_shadowMaps;
    // reserveInstances is called by the workers that record shadow maps.
    std::mutex m_instanceMutex;
    std::vector<OpaqueDraw> m_overdrawDraws;
    std::vector<DecalDraw> m_decalDraws;
    std::vector<OcclusionRequest> m_occlusionRequests;
    OcclusionResults m_occlusion;
    bool m_occlusionLogged = false;
    std::vector<ShadowDraw> m_shadowDraws;
    // The content key of each of them, for the shadow atlas (shadowCasterKeys).
    std::vector<std::uint64_t> m_shadowCasterKeys;
    bool m_depthPrepassFallback = false;
    bool m_skinQueued = false;
    std::vector<TransparentDraw> m_transparentDraws;
    // True only after the latest drawTransparent queued a draw. A tag clears it.
    bool m_transparentPending = false;
    bool m_uiFxPending = false;
    std::vector<UiDraw> m_uiDraws;

    bool copyPresentedColor(VkCommandBuffer commandBuffer);
    // The swapchain image of this frame scaled into a dynamic texture (requestHiddenFrameInto).
    void blitPresentedInto(VkCommandBuffer commandBuffer, Texture* target);
    Texture* m_frameTarget = nullptr;
    bool ensurePresentReadback(VkDeviceSize bytes);
    void publishPresentReadback();
    void destroyPresentReadback();

    bool m_presentCaptureArmed = false;
    // The frame being drawn is captured and not presented (requestHiddenCapture), and the
    // swapchain image it was drawn into is kept for the frame after it, which acquires none.
    bool m_hiddenFrame = false;
    bool m_imageHeld = false;
    bool m_imageWasHeld = false;
    bool m_presentCaptureReady = false;
    bool m_presentCopyRecorded = false;
    bool m_swapchainColorReady = false;
    Image m_presentCapture;
    VkBuffer m_presentReadback = VK_NULL_HANDLE;
    VmaAllocation m_presentReadbackAlloc = VK_NULL_HANDLE;
    void* m_presentReadbackMap = nullptr;
    VkDeviceSize m_presentReadbackSize = 0;
    uint32_t m_presentReadbackWidth = 0;
    uint32_t m_presentReadbackHeight = 0;
    int m_screenAoMode = 0;
    bool m_screenCavity = false;
    bool m_screenContact = false;
    bool m_screenOcclusionLogged = false;
    std::unique_ptr<GpuTexture> m_occlusionWhite;
    std::unique_ptr<GpuTexture> m_bentBlack;
};

} // namespace mh
