#pragma once

#include "MostlyHarmless/GpuCompute.h"
#include "MostlyHarmless/FaceShade.h"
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
#include "Render/MotionKey.h"
#include "Render/MotionPose.h"
#include "Render/SceneGrade.h"
#include "Render/LiquidSurfacePass.h"
#include "Render/OpenGL/OpenGLDeferredTargets.h"
#include "Render/ShadowAtlas.h"
#include "Render/OpenGL/OpenGLGpuMeshCache.h"
#include "Render/OpenGL/OpenGLProgram.h"
#include "Render/OpenGL/OpenGLCompute.h"
#include "Render/OpenGL/OpenGLProgramCache.h"

#include <SDL.h>
#include <glad/gl.h>

#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

namespace mh
{

class OpenGLRenderSystem final : public RenderSystem
{
public:
    OpenGLRenderSystem() = default;
    ~OpenGLRenderSystem() override;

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
    void drawReactiveFog(const ReactiveFogDraw& fog) override;
    GpuCompute* compute() override { return m_computeReady ? &m_compute : nullptr; }
    void drawLiquidSurface(const LiquidSurfaceDraw& draw) override;
    Matrix4 instanceViewProjection() const override { return m_rasterViewProj; }
    bool virtualGeometryTarget(VirtualGeometryTarget& out) const override;
    void drawVirtualGeometry(const VirtualGeometryDraw& draw) override;
    void drawShadowCaster(
        const Mesh& mesh, const Material& material, const Matrix4& world, std::uint32_t indexOffset, std::uint32_t indexCount,
        float push, float dissolve, float dissolveStyle) override;
    void setMeshShadowCasting(bool cast) override { m_noShadowNext = !cast; }
    void drawMeshInstances(const Mesh& mesh, const Material& material, const InstancedMeshDraw& draw) override;
    bool instancesCastShadows() const override { return m_computeReady; }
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
    const char* name() const override { return "opengl"; }
    void setCompositeToTexture(bool enabled) override;
    std::uint64_t compositeTextureHandle() const override;
    void setUiPassToTexture(bool enabled) override;
    void resizeUiPassTexture(int width, int height) override;
    std::uint64_t uiPassTextureHandle() const override;
    std::uint64_t ensureMeshPreviewTexture() override;
    void renderMeshPreview(
        const Mesh& mesh,
        const Matrix4& view,
        const Matrix4& projection,
        const Matrix4* skinPalette = nullptr,
        std::uint32_t skinCount = 0) override;
    bool readCompositeImage(Image& out) const override;
    void continueMeshPreview(
        const Mesh& mesh,
        const Matrix4& view,
        const Matrix4& projection,
        const Matrix4* skinPalette = nullptr,
        std::uint32_t skinCount = 0) override;
    void tagTransparentOrder(int order, float tie) override;
    void tagTransparentSorted() override;
    int framebufferWidth() const override { return m_outputWidth; }
    int framebufferHeight() const override { return m_outputHeight; }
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
    // For every matrix that feeds gl_Position. Identity without clip control.
    Matrix4 clipMatrix(const Matrix4& matrix) const;
    void drawMeshPreview(
        const Mesh& mesh,
        const Matrix4& view,
        const Matrix4& projection,
        const Matrix4* skinPalette,
        std::uint32_t skinCount,
        bool clear);
    GLuint textureId(Texture* texture) const;
    bool createGBuffer();
    void destroyGBuffer();
    void drawLightingPass();
    // Styles that opt in. Half-res trace, then a full-res add onto HDR.
    void drawIndirect();
    bool ensureIndirectTargets();
    // Disney only. Where a short screen trace hits, replaces the sky fallback with the lit color.
    void drawScreenReflection();
    // Disney only, and only when a gbuffer_skin mesh was queued. Blurs diffuse light.
    void drawSkinScatter();
    // After lighting. Disney meters diffuse luminance. Other styles write exposure 1.
    void drawExposureMeter();
    bool drawShadowMask();
    bool ensureScreenOcclusionDefaults();
    bool drawScreenOcclusion();
    bool drawContactShadow();
    GLuint screenOcclusionWhiteId();
    GLuint screenBentBlackId();
    // Reactive fog volumes: instanced ground-following layers, before the transparents.
    void drawReactiveFogPass();
    bool ensureFogGrid();
    void releaseFogResources();
    struct FogTexture;
    static bool ensureFogColumn(FogTexture& texture, int width, int height);
    static void releaseFogTexture(FogTexture& texture);
    void drawTransparentPass();
    // Large particle and sprite draws. Returns true when at least one was composited.
    bool drawHalfRes();
    // Copies the HDR target into a side texture before transparent draws sample it.
    bool copySceneForDistortion();
    void drawShadowPass();
    void drawTonemap();
    // Marks the queued meshes into the silhouette target. The camera depth is tested and not written.
    void drawOutlineMask();
    // Blends the two-pixel ring onto the LDR image. No-op when the mask pass did not run.
    void drawOutline();
    // Writes the half-res color average and depth min/max. Large particles sample the min/max.
    void downsampleHalf();
    void drawBloomPass();
    void drawDebugComposite();
    void drawOverdraw();
    void drawUiPass();
    void bindCompositeTarget();
    void destroyUiPassTarget();
    void destroyMeshPreview();
    bool createMeshPreviewProgram();
    void executePass(FramePassId pass);
    void destroyGpuTextures();
    bool ensureSkinRing();
    bool ensureShadowMatrixBuffer();
    // Uploads the frame lights when setLights changed them and binds the block on binding 2.
    bool bindLightBlock();
    // Builds the clustered light grid of the frame and binds it for a lighting program.
    bool bindLightClusters(const OpenGLLinkedProgram* program);
    std::uint32_t uploadSkin(const Matrix4* palette, std::uint32_t count);
    void bindSkin(std::uint32_t byteOffset);
    // The previous pose of the motion pass (SkinBonesPrev, binding 3).
    void bindPrevSkin(std::uint32_t byteOffset);

    struct DecalDraw
    {
        Matrix4 world = Matrix4::identity();
        Aabb local;
        Texture* albedo = nullptr;
        Texture* normal = nullptr;
        vector3 color{1.f, 1.f, 1.f};
    };

    struct OpaqueDraw
    {
        const Mesh* mesh = nullptr;
        const Material* material = nullptr;
        std::string shaderName;
        // Resolved once when queued: the sort key and the base pass both use it.
        const OpenGLLinkedProgram* program = nullptr;
        // gbuffer_skin writes the skin stencil bit.
        bool skinStencil = false;
        bool terrain = false;
        Matrix4 world = Matrix4::identity();
        Matrix4 mvp = Matrix4::identity();
        std::uint32_t indexOffset = 0;
        std::uint32_t indexCount = 0;
        std::uint32_t skinOffset = 0;
        float lodFade = 0.f;
        float lodInvert = 0.f;
        float dissolve = 0.f;
        float dissolveStyle = 0.f;
        OpaqueBucket bucket = OpaqueBucket::Small;
        const void* motionObject = nullptr;
        std::uint32_t motionSlot = 0;
        // The face shade of a Toon shader (FaceShade.h), from the draw plan.
        FaceShadeBlock faceShade;
        // This frame's skin palette, in m_framePoses, for the motion pass. 0 bones: none.
        std::uint32_t poseFirst = 0;
        std::uint32_t poseCount = 0;
        // Batches (flushOpaque): drawn through the "@batched" form of its program, its
        // matrices in the record of this number. The first draw of a run of equal
        // neighbours draws them all (instances); the others have 0 and draw nothing.
        bool batched = false;
        std::uint32_t record = 0;
        std::uint32_t instances = 0;
    };
    // Batches. Opaque draws that differ only in where they stand are one instanced draw, in
    // the depth pre-pass, the base pass and the shadow maps. Each pass writes one
    // InstanceMatrices a draw into a buffer texture, in the order it draws them, and the
    // "@batched" form of the shader reads its matrices from there. It is automatic: scenes
    // and drawMesh are unchanged. Skinned meshes, terrain, cutout and face shadows stay
    // single, and so does everything under a painted style (each object has its own key).
    unsigned int m_batchBuffer = 0;
    unsigned int m_batchTexture = 0;
    std::vector<InstanceMatrices> m_batchRecords;
    std::vector<std::uint32_t> m_batchOrder;
    // The batched form of a base-pass program, looked up once (null: it does not build).
    std::unordered_map<const OpenGLLinkedProgram*, const OpenGLLinkedProgram*> m_batchedPrograms;
    // Sends m_batchRecords up and leaves the buffer texture on kBatchUnit. False without one.
    bool uploadBatchRecords();
    static constexpr int kBatchUnit = 9;

    struct OutlineDraw
    {
        const Mesh* mesh = nullptr;
        Matrix4 world = Matrix4::identity();
        Matrix4 mvp = Matrix4::identity();
        std::uint32_t indexOffset = 0;
        std::uint32_t indexCount = 0;
        std::uint32_t skinOffset = 0;
        float lodFade = 0.f;
        float lodInvert = 0.f;
        float dissolve = 0.f;
        float dissolveStyle = 0.f;
        float color[3]{1.f, 1.f, 1.f};
    };

    std::vector<DecalDraw> m_decalDraws;
    void flushOpaque();
    // drawMeshInstances of the frame, drawn into the G-buffer after the opaque meshes.
    struct InstancedDraw
    {
        const Mesh* mesh = nullptr;
        const Material* material = nullptr;
        const OpenGLLinkedProgram* program = nullptr;
        InstancedMeshDraw run;
        std::uint32_t skinOffset = 0;
    };
    std::vector<InstancedDraw> m_instancedDraws;
    // Those of them that cast, kept for the shadow pass, which comes after.
    std::vector<InstancedDraw> m_instancedCasters;
    void drawInstanced();
    // Liquid surfaces of this frame, drawn before the transparents.
    std::vector<LiquidSurfaceDraw> m_liquidDraws;
    unsigned int m_liquidBlock = 0;
    // The granular liquids cast into the shadow map being drawn (drawShadowPass).
    struct LiquidShadowCast
    {
        LiquidShadowBlock block;
        LiquidShadowRect rect;
        unsigned int cells = 0;
    };
    std::vector<LiquidShadowCast> m_liquidShadows;
    unsigned int m_liquidShadowBlock = 0;
    void drawLiquidPass();
    // Virtualized geometry of this frame, made into G-buffer pixels after the meshes.
    VirtualGeometryDraw m_virtualDraw;
    std::vector<VirtualGeometryMaterial> m_virtualMaterials;
    // Some material of the frame's virtual geometry has two sides (Material::doubleSided).
    bool m_virtualTwoSided = false;
    bool m_virtualPending = false;
    // A framebuffer with nothing attached, of the G-buffer's size: what the pass that copies
    // the meshes' depths to the virtual geometry's buffer is drawn into (copySceneDepth).
    GLuint m_sceneDepthFbo = 0;
    int m_sceneDepthFboWidth = 0;
    int m_sceneDepthFboHeight = 0;
    bool m_sceneDepthLogged = false;
    bool copySceneDepth(GLuint buffer, std::uint32_t pitch);
    void drawVirtualMotion();
    // The frame's virtual geometry has highlights or dissolve edges to add to the lit
    // picture, and outlines for the mask (virtual_overlay_body.glsl).
    bool m_virtualOverlay = false;
    bool m_virtualOutline = false;
    void drawVirtualOverlay(bool mask);

    // The drawMesh being made is drawShadowCaster's.
    bool m_shadowOnlyNext = false;
    // setMeshShadowCasting(false): the drawMesh being made is left out of the shadow maps.
    bool m_noShadowNext = false;
    float m_shadowPushNext = 0.f;    int m_subpixelSteps = 256;
    void drawVirtual();
    OpenGLCompute m_compute;
    bool m_computeReady = false;
    void drawMotionVectors();
    // The ink line's motion (motion_hull.vert), over the depth the transparent pass wrote.
    void drawHullMotion();
    void copyDepthForLighting();
    void drawDecals();
    // What the base pass last bound, so consecutive draws (sorted by program, material,
    // mesh) only touch the state that changes.
    struct OpaqueBindState
    {
        const OpenGLLinkedProgram* program = nullptr;
        const Material* material = nullptr;
        GLuint vao = 0;
        std::uint32_t skinOffset = ~0u;
        bool cullAllowed = true;
        int cullEnabled = -1;
    };
    void drawOpaqueBase(const OpaqueDraw& draw, OpaqueBindState& state);
    bool occlusionHides(const OcclusionKey& key, const Aabb& worldBounds) const;
    // Reads every finished query into m_occlusion. Once per frame, never per draw.
    void pollOcclusionQueries();
    // Returns slots nobody asked for in a while to the free list.
    void releaseIdleOcclusionSlots();
    void issueOcclusionQueries();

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
        // Non-empty: draw with this shader in the HDR pass. Empty uses "transparent".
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

    Window* m_window = nullptr;
    SDL_GLContext m_context = nullptr;
    SDL_GLContext m_uploadContext = nullptr;
    // The size the scene is drawn at: the G-buffer and every pass up to the tonemap.
    int m_width = 0;
    int m_height = 0;
    // The size of the picture: the composite, the UI, the history of temporal
    // anti-aliasing, a capture. The same as the scene's unless a render scale is in force.
    int m_outputWidth = 0;
    int m_outputHeight = 0;
    bool m_compositeToTexture = false;
    bool m_uiPassToTexture = false;
    GLuint m_uiPassFbo = 0;
    GLuint m_uiPassTexture = 0;
    int m_uiPassWidth = 0;
    int m_uiPassHeight = 0;
    GLuint m_previewFbo = 0;
    GLuint m_previewColor = 0;
    GLuint m_previewDepth = 0;
    GLuint m_previewProgram = 0;
    GLint m_previewMvp = -1;
    GLint m_previewModel = -1;
    OpenGLDeferredTargets m_targets;
    GLuint m_fullscreenVao = 0;
    GLuint m_tonemapExposureId = 0;
    std::unique_ptr<ProgramFactory> m_programFactory;
    std::unique_ptr<GpuBufferFactory> m_bufferFactory;
    std::unique_ptr<GpuTextureFactory> m_textureFactory;
    std::unique_ptr<OpenGLGpuMeshCache> m_meshes;
    std::unique_ptr<OpenGLProgramCache> m_programs;
    std::unique_ptr<Texture> m_white;
    std::unique_ptr<Texture> m_gradeLut;
    // The neutral strip (makeNeutralGradeLut): the scene grade's first table when it has only a second.
    std::unique_ptr<Texture> m_neutralGradeLut;
    std::unique_ptr<Texture> m_flatNormal;
    std::unique_ptr<Mesh> m_transparentQuad;
    std::unique_ptr<Texture> m_transparentSprite;
    std::unique_ptr<Texture> m_sceneGrab;
    GLuint m_sceneGrabFbo = 0;
    bool m_sceneGrabLogged = false;
    std::unique_ptr<Texture> m_indirect;
    std::unique_ptr<Texture> m_indirectHistory;
    GLuint m_indirectFbo = 0;
    GLuint m_indirectHistoryFbo = 0;
    Matrix4 m_indirectPrev = Matrix4::identity();
    bool m_indirectValid = false;
    bool m_indirectLogged = false;
    // A frame that is not shown (requestHiddenCapture, requestHiddenFrameInto) is another
    // camera's: it leaves the histories of the frames that are shown alone. The temporal
    // resolve and the worlds the motion is measured from it does not touch; the indirect
    // light's history, which its own indirect light writes, is put aside meanwhile, and one
    // of its own stands in (swapSideHistory).
    void swapSideHistory();
    bool m_sideHistoryIn = false;
    std::unique_ptr<Texture> m_sideIndirectHistory;
    GLuint m_sideIndirectHistoryFbo = 0;
    Matrix4 m_sideIndirectPrev = Matrix4::identity();
    bool m_sideIndirectValid = false;
    // The light shafts' half-size picture: rgb the light, a the length of each ray.
    std::unique_ptr<Texture> m_shafts;
    GLuint m_shaftsFbo = 0;
    // The fog's own picture, the march's second (light_shafts.glsl): what the transparent
    // draws and the liquids read for their share of the fog's shade and of the lamps' light
    // in it. m_fogPicture: this frame's march wrote it.
    std::unique_ptr<Texture> m_shaftsFog;
    bool m_fogPicture = false;
    static constexpr int kFogShadeUnit = 14;
    bool m_shaftsLogged = false;
    bool m_halfLogged = false;
    Matrix4 m_view = Matrix4::identity();
    Matrix4 m_projection = Matrix4::identity();
    Matrix4 m_invViewProj = Matrix4::identity();
    // m_projection with clip z remapped for glClipControl. Only for gl_Position: the
    // lighting and reconstruction uniforms stay on m_projection.
    Matrix4 m_rasterViewProj = Matrix4::identity();
    bool m_clipZeroToOne = false;
    // Previous SMAA frame for this immediate context. Resize clears it.
    Matrix4 m_temporalPrev = Matrix4::identity();
    bool m_temporalValid = false;
    int m_temporalWrite = 0;
    // Temporal anti-aliasing (AntiAliasing::Taa). setViewProjection moves m_projection by
    // m_taaJitterNdc, in clip units, so every pass of the frame draws and rebuilds positions
    // with the same shifted picture. m_viewProjPlain and its inverse are the matrices
    // without that shift: the resolve and the motion pass place the history with them.
    // m_taaJitterNdc is 0 on a frame that is not jittered.
    Matrix4 m_viewProjPlain = Matrix4::identity();
    Matrix4 m_invViewProjPlain = Matrix4::identity();
    float m_taaJitterNdc[2]{};
    std::uint32_t m_taaFrame = 0;
    int m_taaWrite = 0;
    bool m_taaValid = false;
    // The resolve could not run once (a shader or a target is missing): SMAA from then on.
    bool m_taaBroken = false;
    // Which resolve drew the last frame, to drop both histories when the mode changes.
    bool m_taaDrewLast = false;
    bool taaActive() const;
    bool drawTaa();
    // The render scale in force: the project's under temporal anti-aliasing, else 1.
    float activeRenderScale() const;
    // Sets the scene's size from the picture's size and that scale, and makes the targets
    // again when it changed. Called every frame: the scale and the mode can change.
    void applyRenderSize();
    // Previous node worlds for this immediate context. Resize clears it.
    std::unordered_map<MotionKey, Matrix4, MotionKeyHash> m_motionWorld;
    // The skin palettes of this frame's opaque draws (OpaqueDraw::poseFirst), and the ones
    // of the frame before, per instance: a pose changes without the world changing.
    std::vector<Matrix4> m_framePoses;
    MotionPoses m_motionPoses;
    std::uint64_t m_motionStamp = 0;
    // The ink line of a mesh that moved or changed its pose this frame, by its object's
    // key: what drawMotionVectors worked out for the mesh, for drawHullMotion to draw the
    // line's motion with after the transparent pass wrote the line's depth.
    struct HullMotion
    {
        Matrix4 prevMvp = Matrix4::identity();
        std::uint32_t prevSkinOffset = 0;
        // The world matrix changed: blue and alpha too, for the motion blur.
        bool moved = false;
    };
    std::unordered_map<MotionKey, HullMotion, MotionKeyHash> m_hullMotion;
    // The object whose overlay passes runMeshOverlayPasses is queueing, so the ink line's
    // TransparentDraw carries its motion key. Null outside drawMesh.
    const void* m_overlayMotionObject = nullptr;
    std::uint32_t m_overlayMotionSlot = 0;
    Frustum m_frustum{};
    bool m_hasFrustum = false;
    int m_shadowSlot[kMaxLights]{};
    vector3 m_cameraPos{0.f, 1.25f, 4.f};
    int m_lightCount = 0;
    int m_shadowMaskIndex = -1;
    float m_lightPosType[kMaxLights][4]{};
    float m_lightColorIntensity[kMaxLights][4]{};
    float m_lightDirRange[kMaxLights][4]{};
    float m_lightSpot[kMaxLights][4]{};
    float m_lightShadow[kMaxLights][4]{};
    LightData m_lights[kMaxLights]{};
    struct OcclusionRequest
    {
        OcclusionKey key;
        Aabb bounds;
    };

    // One GL query object. A slot belongs to one draw key while that draw keeps asking.
    struct OcclusionSlot
    {
        bool active = false;
        bool pending = false;
        OcclusionKey key;
        GLuint query = 0;
        // Pose and padded box of the query in flight.
        vector3 cameraPos{};
        vector3 cameraAxis{};
        Aabb box;
        std::uint64_t lastUsed = 0;
    };

    std::vector<OpaqueDraw> m_opaqueDraws;
    std::vector<OutlineDraw> m_outlineDraws;
    bool m_outlineMasked = false;
    std::vector<OpaqueDraw> m_overdrawDraws;
    std::vector<OcclusionRequest> m_occlusionRequests;
    std::vector<OcclusionSlot> m_occlusionSlots;
    bool m_occlusionQueriesReady = false;
    OcclusionResults m_occlusion;
    std::unordered_map<OcclusionKey, std::uint32_t, OcclusionKeyHash> m_occlusionSlotOf;
    std::vector<std::uint32_t> m_occlusionFree;
    std::vector<std::uint32_t> m_occlusionPending;
    std::uint64_t m_occlusionFrame = 0;
    std::vector<ShadowDraw> m_shadowDraws;
    // The content key of each of them, for the shadow atlas (shadowCasterKeys).
    std::vector<std::uint64_t> m_shadowCasterKeys;
    bool m_depthPrepassFallback = false;
    bool m_skinQueued = false;
    std::vector<TransparentDraw> m_transparentDraws;
    struct FogDraw
    {
        ReactiveFogDraw params;
        Matrix4 world;
        GLuint texture = 0;
        const FogTexture* targets = nullptr;
    };
    struct FogTexture
    {
        GLuint id = 0;
        int width = 0;
        int height = 0;
        std::uint32_t version = 0;
        std::uint64_t lastFrame = 0;
        // Column pass targets: light + fog height, and opacity, over the fog floor.
        GLuint columnFbo = 0;
        GLuint columnLight = 0;
        GLuint columnOpacity = 0;
        int columnWidth = 0;
        int columnHeight = 0;
    };
    std::vector<FogDraw> m_fogDraws;
    std::unordered_map<std::uint64_t, FogTexture> m_fogTextures;
    std::uint64_t m_fogFrame = 0;
    GLuint m_fogGridVao = 0;
    GLuint m_fogGridVbo = 0;
    GLuint m_fogGridIbo = 0;
    GLsizei m_fogGridIndexCount = 0;
    // True only after the latest drawTransparent queued a draw. A tag clears it.
    bool m_transparentPending = false;
    bool m_uiFxPending = false;
    std::vector<UiDraw> m_uiDraws;
    // The shadow maps of the frame, by slot * 6 + face: where each is in the atlas, the
    // matrix it was drawn through, and its tile as the shaders take it.
    ShadowAtlas m_shadowAtlas;
    // The generation of the atlas image the tiles were drawn into (shadowAtlasGeneration).
    unsigned m_shadowAtlasGeneration = 0;
    Matrix4 m_shadowMatrix[kShadowAtlasMaps]{};
    float m_shadowTile[kShadowAtlasMaps][4]{};
    // x: shadowFilterPhase. The last vec4 of the block the shaders read all three from.
    float m_shadowParams[4]{};
    // The sky block of this frame, with the sky occluder's slot and matrix once the shadow
    // pass has drawn them, and the sky's picture.
    SkyBlock frameSkyBlock() const;
    // Binds the sky's picture, or a blank cube when there is none, to the unit every shader
    // that reads the sky declares uSkyCube on. A samplerCube left on unit 0 next to a
    // sampler2D there would make the draw invalid.
    void bindSkyCube(const OpenGLLinkedProgram* program);
    static constexpr int kSkyCubeUnit = 12;
    // The scene's fog for this frame (Fog.h), made once its sky, lights and camera are set.
    FogBlock frameFogBlock() const;
    // The fog over the lit picture and the background (distance_fog.frag), after the light
    // and its reflections.
    void drawDistanceFog();
    // The sun's light shafts (LightShafts.h): the half-size march, then the upsample added to
    // the lit picture. After the fog, before the transparent draws.
    void drawLightShafts();
    bool ensureShaftTargets();
    // The fog block of the frame, made when the transparent pass starts.
    FogBlock m_transparentFog{};
    unsigned m_shadowFrame = 0;
    std::unique_ptr<GpuBuffer> m_skinRing;
    std::unique_ptr<GpuBuffer> m_shadowMatrices;
    std::unique_ptr<GpuBuffer> m_lightBlock;
    // The clustered light grid, read through a buffer texture on unit 6.
    unsigned int m_clusterBuffer = 0;
    unsigned int m_clusterTexture = 0;
    bool m_clustersBuilt = false;
    std::vector<std::uint32_t> m_clusterWords;
    LightClusterScratch m_clusterScratch;
    bool m_lightBlockDirty = true;
    std::uint32_t m_skinStride = 0;
    std::uint32_t m_skinCursor = 1;
    bool m_skinDrawOverflow = false;
    bool m_skinBoneOverflow = false;
    bool readPresentedImage(Image& out);
    // The back buffer scaled into a dynamic texture (requestHiddenFrameInto): the texture,
    // the framebuffer it is attached to for the copy, and whether the copy once failed.
    void blitBackBufferInto(Texture& target);
    Texture* m_frameTarget = nullptr;
    GLuint m_frameTargetFbo = 0;
    bool m_frameTargetBroken = false;
    // A window with several samples a pixel is brought to one here first, at its own size.
    GLuint m_frameResolveFbo = 0;
    GLuint m_frameResolveColor = 0;
    int m_frameResolveWidth = 0;
    int m_frameResolveHeight = 0;
    bool m_presentCaptureArmed = false;
    // The frame being drawn is captured and not swapped in (requestHiddenCapture).
    bool m_hiddenFrame = false;
    bool m_presentCaptureReady = false;
    Image m_presentCapture;
    int m_screenAoMode = 0;
    bool m_screenCavity = false;
    bool m_screenContact = false;
    bool m_screenOcclusionLogged = false;
    bool m_screenOcclusionDrew = false;
    std::unique_ptr<GpuTexture> m_occlusionWhite;
    std::unique_ptr<GpuTexture> m_bentBlack;
    // 1 x 1 black, bound where the sky has no picture.
    std::unique_ptr<GpuTexture> m_skyBlankCube;
};

} // namespace mh
