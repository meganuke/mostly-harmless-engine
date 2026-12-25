#pragma once

#include "MostlyHarmless/Api.h"
#include "MostlyHarmless/Fog.h"
#include "MostlyHarmless/FramePass.h"
#include "MostlyHarmless/FrameStats.h"
#include "MostlyHarmless/PostProcess.h"
#include "MostlyHarmless/Sky.h"
#include "MostlyHarmless/SoftToon.h"
#include "MostlyHarmless/Comic.h"
#include "MostlyHarmless/Toon.h"
#include "MostlyHarmless/Pencil.h"
#include "MostlyHarmless/Watercolor.h"
#include "MostlyHarmless/Image.h"
#include "MostlyHarmless/Light.h"
#include "MostlyHarmless/LightShafts.h"
#include "MostlyHarmless/Mesh.h"
#include "MostlyHarmless/Texture.h"
#include "MostlyHarmless/Types.h"
#include "MostlyHarmless/Vector3.h"
#include "MostlyHarmless/VisualStyle.h"

#include <cstdint>
#include <memory>
#include <unordered_map>

namespace mh
{

class Window;
struct CompressedImage;
class Material;
struct Matrix4;

// One shared color plus three sprite effects. color.a is how many ops are live.
struct SpriteFxBlock
{
    float color[4]{1.f, 1.f, 1.f, 0.f};
    float op[3][4]{};
};

enum class TransparentBlend
{
    Alpha = 0,
    Additive = 1,
    // ADD emissive overlay (LEQUAL + back-cull). Particles/sprites stay Additive.
    Emissive = 2,
    // dst.rgb *= factor. The shader writes that factor. HDR alpha stays untouched.
    Multiply = 3,
    // dst.rgb -= src.rgb, the premultiplied colour the shader writes. HDR alpha stays
    // untouched. The tonemap takes what went under black as black.
    Subtract = 4
};

// Optional UI hard-rect scissor in framebuffer pixels, OpenGL convention
// (origin bottom-left, Y-up). Vulkan drawUiPass flips Y for vkCmdSetScissor.
struct MH_API UiScissor
{
    int x = 0;
    int y = 0;
    int width = 0;
    int height = 0;
};

// One reactive fog volume for this frame (see ReactiveFog). Plain data only: renderers built in
// another module (WebGPU) read it, so no STL types here. The field is the fog's top-down grid as
// RGBA8 texels, row-major from local -x,-z: R density (0..2 mapped to 0..255), G ground height
// within the box (bottom..top), B obstacle, A unused. A renderer keeps its own texture per
// fogId and re-uploads only when fieldVersion changes.
struct ReactiveFogDraw
{
    std::uint64_t fogId = 0;
    const float* world = nullptr; // node world matrix, 16 floats column-major
    float extents[3]{1.f, 1.f, 1.f}; // box half extents in node space
    float fogHeight = 0.6f; // fog thickness above the ground, metres
    int layerCount = 24;
    float color[3]{0.9f, 0.92f, 0.95f};
    float density = 1.f;
    float noiseScale = 0.4f;
    float noiseSpeed = 0.25f;
    float edgeFade = 0.5f;
    float time = 0.f;
    int fieldWidth = 0;
    int fieldHeight = 0;
    const std::uint8_t* fieldTexels = nullptr;
    std::uint32_t fieldVersion = 0;
};
class GpuCompute;

// What RenderSystem::drawLiquidSurface draws: the surface of a liquid whose grid is in a
// compute buffer, over the lit picture. Of a LiquidVolume (kind 0), or of a LiquidSurface
// (kind 1): then the grid is one cell deep (grid[1] is 1), the w of each cell is its
// height over the level in metres, boxMin[1] is the level and waveReach how far from it
// the heights go.
struct LiquidSurfaceDraw
{
    int kind = 0;
    float waveReach = 0.5f;
    // The grid: a vec4 for each cell (x, then y, then z), its w the mass of liquid there.
    std::uint32_t cells = 0;
    // The lowest corner of the grid in the world, the side of a cell and how many.
    float boxMin[3]{0.f, 0.f, 0.f};
    float cell = 0.1f;
    int grid[3]{0, 0, 0};
    // The mass of a cell at rest, and the part of it where the surface is.
    float restDensity = 4.f;
    float surfaceLevel = 0.3f;
    float color[3]{0.1f, 0.35f, 0.5f};
    // How fast the liquid hides what is behind it, 1 / metres, and how far it bends it.
    float opacity = 1.5f;
    float refraction = 1.f;
    // Only the waves bend it: the bend less the one a level surface gives.
    bool waveRefraction = true;
    // How much it mirrors what the picture shows round it, 0 to 1: 0, the light from all
    // round and nothing else.
    float reflection = 0.f;
    // The point and spot lights light it one by one, each with its shadow; false, they are
    // taken together at the middle of its box.
    bool localLights = false;
    // A granular material: drawn as a solid, lit and with a grain, and not seen through.
    bool solid = false;
    // A solid one also casts shadows: it is drawn into the shadow maps of the sun and of the
    // spot lights (not of the point lights).
    bool castShadows = false;
};

// What RenderSystem::drawMeshInstances draws: a mesh once for each of a run of
// InstanceMatrices in a compute buffer (GpuCompute.h).
struct InstancedMeshDraw
{
    // The buffer, the first record of the run (1 or more: record 0 is never a copy) and
    // how many copies, or the most there can be when the GPU says how many.
    std::uint32_t instances = 0;
    std::uint32_t firstRecord = 1;
    std::uint32_t count = 0;
    // With a buffer here the GPU says how many, and of which indices: five 32-bit words at
    // indirectOffset (index count, instance count, first index, 0, first instance), where
    // first instance is what RenderSystem::indirectFirstInstance(firstRecord) answers.
    std::uint32_t indirect = 0;
    std::size_t indirectOffset = 0;
    // Without one: the indices drawn. A count of 0 is the mesh's authored indices.
    std::uint32_t indexOffset = 0;
    std::uint32_t indexCount = 0;
    // One pose for every copy of this draw: a palette as drawMesh takes it. Null draws
    // the mesh as it is.
    const Matrix4* skinPalette = nullptr;
    std::uint32_t skinCount = 0;
    // The copies are drawn into the shadow maps too, where the backend can
    // (RenderSystem::instancesCastShadows). While any run of the frame does, no shadow map
    // keeps what it held: the copies are taken to move.
    bool castShadows = false;
    // Not 0: the copies stand exactly where they stood the last time a run gave this
    // number, so a shadow map that holds them may keep them. Whoever fills the records from
    // the CPU knows that (MeshInstances); what the GPU moves leaves it 0.
    std::uint64_t stillKey = 0;
};

// The picture virtualized geometry is rasterized for (RenderSystem::virtualGeometryTarget),
// and how the renderer lays a picture out, which the compute programs have to match.
struct VirtualGeometryTarget
{
    // The G-buffer's size in pixels.
    int width = 0;
    int height = 0;
    // 1 when the top row of the picture is the top of the view, -1 when the bottom.
    float rowsUp = 1.f;
    // 1 or -1: the sign of the area, in pixels, of a triangle that faces the view.
    float frontSign = 1.f;
    // True when the nearest depth is the largest.
    bool nearestIsLargest = true;
    // The w, in clip space, of a point on the near side of the view. 0 for a view with no
    // perspective.
    float nearW = 0.f;
    // How many pixels a length of 1 covers at a distance of 1.
    float pixelScale = 1.f;
    // A cluster whose triangles' sides are longer than this many pixels is drawn by the
    // renderer's own rasterizer, which is faster at large triangles. 0: the renderer draws
    // none that way, and every cluster is drawn in compute.
    int hardwareSide = 0;
    // How many steps the rasterizer cuts a pixel into along each axis.
    int subpixelSteps = 256;
    // What takes the world to the clip space the picture is rasterized in: the renderer's
    // own matrix for the G-buffer, a column after another.
    float clip[16] = {1.f, 0.f, 0.f, 0.f, 0.f, 1.f, 0.f, 0.f, 0.f, 0.f, 1.f, 0.f, 0.f, 0.f, 0.f, 1.f};
    // Motion vectors, for an instance that moved. history: the renderer has a picture from an
    // earlier frame that this frame's is blended into, historyAge frames ago (1 to 3), and
    // historyClip takes the world to that frame's clip space, with this frame's jitter on it,
    // as the renderer's motion pass wants a previous position. shutter and shutterClip are
    // the same for the frame shown last, which the motion blur streaks from.
    bool history = false;
    int historyAge = 1;
    float historyClip[16] = {1.f, 0.f, 0.f, 0.f, 0.f, 1.f, 0.f, 0.f, 0.f, 0.f, 1.f, 0.f, 0.f, 0.f, 0.f, 1.f};
    bool shutter = false;
    float shutterClip[16] = {1.f, 0.f, 0.f, 0.f, 0.f, 1.f, 0.f, 0.f, 0.f, 0.f, 1.f, 0.f, 0.f, 0.f, 0.f, 1.f};
    // Appended. The renderer can hand the compute programs the depths of the frame's other
    // meshes: asked to (VirtualGeometryDraw::sceneDepth), it draws those meshes into the
    // G-buffer, copies their depths into the buffer, runs what the compute layer kept for
    // then (GpuCompute::beginAfterScene) and goes on with the same G-buffer.
    bool sceneDepth = false;
    // Appended. The frame is another camera's and is not shown (requestHiddenCapture,
    // requestHiddenFrameInto): it measures no motion, and is no frame to measure from for
    // the ones that are shown.
    bool side = false;
};

// A material of the frame's virtualized geometry and the number the instances know it by.
struct VirtualGeometryMaterial
{
    const Material* material = nullptr;
    std::uint32_t id = 0;
    // The material's shader name (Material::shader), as plain characters: a renderer may be
    // another module. Null for no material.
    const char* shader = nullptr;
    // Material::cutout, for the same reason.
    bool cutout = false;
    // Appended. Material::doubleSided: its triangles are drawn whichever way they face.
    bool doubleSided = false;
};

// What RenderSystem::drawVirtualGeometry reads: the compute buffers of the frame
// (VirtualGeometryPass.h, virtual_types.glsl) and the materials to make pixels of.
struct VirtualGeometryDraw
{
    std::uint32_t vertices = 0;
    std::uint32_t clusters = 0;
    std::uint32_t links = 0;
    std::uint32_t instances = 0;
    std::uint32_t visible = 0;
    std::uint32_t depth = 0;
    std::uint32_t ids = 0;
    int width = 0;
    int height = 0;
    // The clusters the rasterizer draws: the word of the visible list where they start, and
    // the byte where the four words of an indirect draw of them are (vertices, instances,
    // first vertex, first instance), the count of instances being the GPU's.
    std::uint32_t hardwareFirst = 0;
    std::size_t hardwareArgs = 0;
    const VirtualGeometryMaterial* materials = nullptr;
    std::uint32_t materialCount = 0;
    // Some instance moved since the history's frame or the one shown last: the renderer
    // draws their motion vectors (virtual_motion_body.glsl).
    bool motion = false;
    // Some instance has a highlight or a dissolve with an edge: the renderer draws them over
    // the lit picture, with its transparent draws (virtual_overlay_body.glsl). Some instance
    // has an outline: it draws them into its outline mask.
    bool overlays = false;
    bool outlines = false;
    // Appended. A buffer for the depths of the frame's other meshes, a float a pixel as the
    // G-buffer has it and sceneDepthPitch of them a row, in the picture's own rows; 0 when
    // they are not asked for. The renderer fills it after those meshes are drawn and before
    // it runs what the compute layer kept for then.
    std::uint32_t sceneDepth = 0;
    std::uint32_t sceneDepthPitch = 0;
};

class MH_API RenderSystem
{
public:
    RenderSystem(const RenderSystem&) = delete;
    RenderSystem& operator=(const RenderSystem&) = delete;
    virtual ~RenderSystem();

    virtual bool init(Window& window) = 0;
    virtual void resize(int width, int height) = 0;
    virtual void beginFrame() = 0;
    virtual void setViewProjection(const Matrix4& view, const Matrix4& projection) = 0;
    virtual void setCameraPosition(const vector3& position) = 0;
    virtual void setLights(const LightData* lights, std::uint32_t count) = 0;
    void setAmbient(const vector3& ambient) { noteAmbient(ambient); }
    const vector3& ambient() const { return m_ambient; }
    virtual std::unique_ptr<Texture> createTexture(
        const Image& image,
        GpuSamplerMode sampler = GpuSamplerMode::RepeatMipLinear) = 0;
    virtual void waitIdle() = 0;
    virtual void forgetTexture(Texture* texture) = 0;
    // skinPalette is the poseSkin palette (one matrix per binding). Null or a count of 0
    // draws the bind mesh. The GPU path keeps at most 128 bones.
    virtual void drawMesh(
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
        const vector3* waterColor = nullptr) = 0;
    // Reactive fog volume. Renderers without fog support ignore it.
    virtual void drawReactiveFog(const ReactiveFogDraw& fog) { (void)fog; }
    virtual void drawTransparent(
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
        float dissolveStyle = 0.f) = 0;
    // Screen size of the transformed box. The base renderer returns false so a
    // backend that forgets the override keeps every draw at full resolution.
    virtual bool isLowFrequency(const Matrix4& world, const Aabb& local) const;
    virtual void drawForward(
        const Mesh& mesh,
        Texture* texture,
        const Matrix4& world,
        std::uint32_t indexOffset,
        std::uint32_t indexCount,
        const float* color = nullptr,
        const char* shader = nullptr,
        const Matrix4* skinPalette = nullptr,
        std::uint32_t skinCount = 0) = 0;
    // Screen-space UI: queued like drawTransparent, flushed after tonemap (and after F1 debug).
    // scissor: optional hard clip in FB pixels (GL bottom-left). nullptr = full extent.
    virtual void drawUi(
        const Mesh& mesh,
        Texture* texture,
        const Matrix4& canvasProj,
        const UiScissor* scissor = nullptr) = 0;
    virtual void endFrame() = 0;
    virtual void present() = 0;
    virtual void shutdown() = 0;
    virtual const char* name() const = 0;

    // Last completed frame snapshot (stable after finishFrameStats).
    const FrameStats& lastFrameStats() const { return m_lastFrameStats; }
    // Call once per frame before beginFrame (BaseGame). Updates dt + smoothed FPS.
    void setFrameTiming(float dtSeconds);
    // Debug CPU split. Update is set before beginFrame. Record starts inside beginFrame
    // after the fence and, on Vulkan, after the swapchain acquire. finishFrameStats copies it.
    void noteCpuUpdateMs(float ms);
    void noteCpuRecordStart();
    // Copies the CPU split into the snapshot. Call after present.
    void finishFrameStats();

    // Editor: tonemap into an LDR texture instead of the swapchain.
    // Game leaves this off. Handle is a GL texture name (or 0).
    virtual void setCompositeToTexture(bool enabled) { (void)enabled; }
    virtual std::uint64_t compositeTextureHandle() const { return 0; }

    // Editor: divert drawUiPass into a dedicated RGBA8 texture for ImGui UI Preview.
    // Game leaves this off (UI composites into LDR/swapchain as usual).
    virtual void setUiPassToTexture(bool enabled) { (void)enabled; }
    virtual void resizeUiPassTexture(int width, int height) { (void)width; (void)height; }
    virtual std::uint64_t uiPassTextureHandle() const { return 0; }

    // Editor: offscreen draws for the Animator inspector. The handle is a GL
    // texture name. renderMeshPreview clears the target. continueMeshPreview
    // adds another mesh. Vulkan and the game leave these empty.
    virtual std::uint64_t ensureMeshPreviewTexture() { return 0; }
    virtual void renderMeshPreview(
        const Mesh& mesh,
        const Matrix4& view,
        const Matrix4& projection,
        const Matrix4* skinPalette = nullptr,
        std::uint32_t skinCount = 0)
    {
        (void)mesh;
        (void)view;
        (void)projection;
        (void)skinPalette;
        (void)skinCount;
    }

    // Editor screenshot of the LDR composite already drawn. Appended so an old
    // game.exe keeps the vtable slots it was built against. Vulkan returns false.
    virtual bool readCompositeImage(Image& out) const
    {
        (void)out;
        return false;
    }

    // Appended. Draws one more mesh into the inspector preview without clearing,
    // so a character made of several pieces keeps its head. Call renderMeshPreview first.
    virtual void continueMeshPreview(
        const Mesh& mesh,
        const Matrix4& view,
        const Matrix4& projection,
        const Matrix4* skinPalette = nullptr,
        std::uint32_t skinCount = 0)
    {
        (void)mesh;
        (void)view;
        (void)projection;
        (void)skinPalette;
        (void)skinCount;
    }

    // Appended. Tags the transparent draw just queued. Sprites with an order or Y sort
    // use this so they sort among themselves. No-op when that call did not queue a draw.
    virtual void tagTransparentOrder(int order, float tie)
    {
        (void)order;
        (void)tie;
    }

    // Appended. Drawable size of the framebuffer. 0 until the backend has resized.
    // Pixel snap uses this, not the window's logical size.
    virtual int framebufferWidth() const { return 0; }
    virtual int framebufferHeight() const { return 0; }

    // Appended. Tags the transparent draw just queued with up to three sprite effects.
    // color.a is the active count. Each op is (id, amount, speed, 0). Leaves the pending flag.
    virtual void tagSpriteFx(const SpriteFxBlock& fx)
    {
        (void)fx;
    }

    // Appended. Tags the UI draw just queued. Same block as a sprite. Does not touch
    // the transparent pending flag. A draw that was not queued ignores the tag.
    virtual void tagUiFx(const SpriteFxBlock& fx)
    {
        (void)fx;
    }

    // Appended. Called on the worker that loads a scene. Vulkan records uploads on a
    // second graphics queue (or the same queue, fenced). OpenGL binds a shared context.
    // False: the caller keeps the blocking load. Do not call from the frame thread.
    virtual bool beginWorkerUploads() { return false; }
    virtual void endWorkerUploads() {}

    // Appended. The game leaves vsync on. The bench turns it off before init
    // and again after, so a backend that needs the device can apply it either time.
    virtual void setVsync(bool enabled) { (void)enabled; }

    // Appended. One shot of the image about to be presented, UI included.
    // OpenGL reads the back buffer before the swap. Vulkan copies the swapchain
    // image after the UI pass. WebGPU reads its final target back after the frame.
    // Other backends return false.
    virtual bool requestPresentedCapture() { return false; }
    // Not inline: the default runs in the engine DLL and copies readPresentedCapture into the
    // Image there, so a renderer built in another module (WebGPU, different STL debug level)
    // never writes the engine's std::vector itself.
    virtual bool takePresentedCapture(Image& out);
    // Plain-data side of the capture for renderers built outside the engine: tightly packed
    // RGBA8 rows, top row first, valid until the next frame. Returns false when none is ready.
    virtual bool readPresentedCapture(int& width, int& height, const std::uint8_t*& rgba)
    {
        (void)width;
        (void)height;
        (void)rgba;
        return false;
    }

    void setDebugGBuffer(bool enabled);
    bool debugGBuffer() const { return m_debugGBuffer; }
    void setDebugOverdraw(bool enabled);
    bool debugOverdraw() const { return m_debugOverdraw; }
    const FramePassList& framePasses() const;
    // sizeof(RenderSystem) as the engine DLL compiled it. A renderer built in another module
    // compares it with its own sizeof(RenderSystem): a mismatch means the base layout differs.
    static std::size_t engineLayoutSize();

    // Camera PostProcessStack "bloom" enable (scene-gated). A backend without bloom ignores it.
    void setBloomEnabled(bool enabled);
    bool bloomEnabled() const { return m_bloomEnabled; }

    // The camera's BloomSettings, pushed each frame alongside enable.
    void setBloomSettings(const BloomSettings& settings);
    const BloomSettings& bloomSettings() const { return m_bloomSettings; }

    // Virtual so a backend built with another CRT writes this member itself.
    // The WebGPU DLL uses Dawn's release runtime. An inline write from the
    // debug executable would land on m_ambient.
    virtual void setClearColor(const vector3& color) { m_clearColor = color; }
    // Appended. setAmbient and setVisualStyle call these so a backend built
    // with another CRT stores the value itself. OpenGL and Vulkan keep this write.
    virtual void noteAmbient(const vector3& ambient) { m_ambient = ambient; }
    virtual void noteVisualStyle(VisualStyleId style) { m_visualStyle = style; }

    // Appended. How many lights the scene may submit this frame. A backend that cannot take
    // the full frame returns less.
    virtual int maxFrameLights() const { return kMaxLights; }

    // Appended. Camera screen occlusion for this frame. aoMode 0 is off, 1 SSAO,
    // 2 HBAO, 3 GTAO. Cavity and contact are independent. Off skips the mask.
    // All three backends draw them; this base is a no-op for a renderer that does not.
    virtual void noteScreenOcclusion(int aoMode, bool cavity, bool contact)
    {
        (void)aoMode;
        (void)cavity;
        (void)contact;
    }

    // Appended. The scene sky for this frame (Sky.h). Off keeps the flat background and
    // ambient. Virtual so a backend built with another CRT stores the value itself.
    virtual void noteSky(const SkySettings& sky) { m_sky = sky; }
    void setSky(const SkySettings& sky) { noteSky(sky); }
    const SkySettings& sky() const { return m_sky; }

    // Appended. Whether this device samples BC7. The scene loader asks before it skips
    // decoding an image in favour of its compressed copy.
    virtual bool supportsCompressedTextures() const { return false; }
    // Appended. A world material texture from BC7 blocks and their mip chain
    // (TextureCodec.h). Null when the backend cannot: the caller uses createTexture.
    virtual std::unique_ptr<Texture> createCompressedTexture(const CompressedImage& image);

    // Appended. Whether this renderer draws the sky occluder's shadow and reads it
    // (Sky.h). The scene adds that light to the frame only when this is true.
    virtual bool supportsSkyOcclusion() const { return false; }

    // Appended. Whether this renderer draws a picture for the sky (SkyImage.h). The scene
    // reads the picture's files only when it does.
    virtual bool supportsSkyImage() const { return false; }
    // Appended. A cube texture from SkyCube::pixels (byteCount bytes, laid out as
    // skyCubeBytes(info.size, info.levels)). Null when this renderer draws no sky picture.
    // Plain data, so a renderer built in another module can take it.
    virtual std::unique_ptr<Texture> createSkyCube(
        const SkyImageInfo& info,
        const std::uint8_t* pixels,
        std::size_t byteCount);
    // A run of drawMesh calls that a renderer may keep and work out together, on several
    // threads (Jobs.h), instead of one by one as they come. The caller promises two things
    // from beginMeshBatch to endMeshBatch: it calls nothing of the renderer but drawMesh and
    // flushMeshBatch, and every mesh, material, palette and colour it passes stays alive and
    // unchanged. The draws come out as if each call had been worked out when it was made, in
    // the same order. Scene::draw submits its meshes this way. A renderer that keeps nothing
    // ignores the three calls, and drawMesh outside a batch is worked out at once, as ever.
    // Declared after every other virtual, so a game built against an older header still
    // finds the earlier ones where they were.
    virtual void beginMeshBatch() {}
    virtual void endMeshBatch() {}
    // Works out the calls made so far. After it their arguments may change or go away: for
    // a caller that passed something of its own that will not last to endMeshBatch, or is
    // about to change something it passed (an Animator that has to pose another skin over
    // the palette a pending draw points at).
    virtual void flushMeshBatch() {}
    // Simulation on the GPU (GpuCompute.h). Null when this renderer, or this machine's
    // driver, cannot: whoever simulates there shows nothing, and says so once.
    virtual GpuCompute* compute() { return nullptr; }
    // What takes an instance's world matrix to the clip space this frame is drawn in, for
    // whoever fills InstanceMatrices::clip. Valid once the frame's camera is set.
    virtual Matrix4 instanceViewProjection() const { return Matrix4::identity(); }
    // The mesh once for each record of the run (InstancedMeshDraw), lit and styled as
    // drawMesh would, all in the one pose the draw gives.
    virtual void drawMeshInstances(const Mesh& mesh, const Material& material, const InstancedMeshDraw& draw)
    {
        (void)mesh;
        (void)material;
        (void)draw;
    }
    // True when a run that asks to (InstancedMeshDraw::castShadows) casts shadows here.
    virtual bool instancesCastShadows() const { return false; }
    // The surface of a liquid, over the lit picture and under the transparent draws.
    // Renderers that do not compute ignore it.
    virtual void drawLiquidSurface(const LiquidSurfaceDraw& draw) { (void)draw; }
    // What the fifth word of an indirect record has to be for a run that starts at
    // firstRecord: the backends differ in how they reach the run.
    virtual std::uint32_t indirectFirstInstance(std::uint32_t firstRecord = 1) const
    {
        (void)firstRecord;
        return 0;
    }
    // A picture that changes every frame, such as a video's (Video.h): RGBA8 sRGB, one level,
    // clamped and filtered linearly, black until the first updateTexture. Materials and UI
    // widgets take it as any other texture; forgetTexture before it goes.
    virtual std::unique_ptr<Texture> createDynamicTexture(int width, int height);
    // Replaces every pixel of a texture from createDynamicTexture: width * height * 4 bytes,
    // the top row first. Call it between frames or before Scene::draw, never inside a mesh
    // batch; the frame drawn next shows it. False for any other texture.
    virtual bool updateTexture(Texture* texture, const void* pixels);
    // False when a box in world space is certainly outside what this frame's camera sees,
    // for whoever would build something only to have it left out (ParticleEmitter). True
    // when it may be seen, and always from a renderer that does not say. Valid once the
    // frame's camera is set.
    virtual bool boxInView(const Aabb& worldBox) const
    {
        (void)worldBox;
        return true;
    }
    // Appended. Tags the particle card just queued (shader "particle") with a second
    // texture and how it is mixed in: how.op[0] is (how, strength, 0, 0) and how.op[1] is
    // (scale u, scale v, offset u, offset v), as particle_surface.glsl reads them. Leaves
    // the pending flag. A draw that was not queued ignores the tag.
    virtual void tagSecondTexture(Texture* texture, const SpriteFxBlock& how)
    {
        (void)texture;
        (void)how;
    }
    // Appended. The frame begun next is drawn whole but not shown: the window keeps the
    // picture it has, and what would have been presented is kept for takePresentedCapture,
    // as after requestPresentedCapture. The caller still ends that frame with endFrame and
    // present. False when the renderer cannot: nothing is armed and the frame would show.
    virtual bool requestHiddenCapture() { return false; }
    // Appended. Virtualized geometry (VirtualGeometry.h): the picture its clusters are
    // rasterized for in this frame. False from a renderer that does not draw it: the
    // meshes are then drawn the usual way. Valid once the frame's camera is set.
    virtual bool virtualGeometryTarget(VirtualGeometryTarget& out) const
    {
        (void)out;
        return false;
    }
    // Appended. Makes the G-buffer of what the compute programs rasterized this frame.
    virtual void drawVirtualGeometry(const VirtualGeometryDraw& draw) { (void)draw; }
    // Appended. A mesh that only casts shadows: it goes into the shadow maps as drawMesh
    // would put it, and into nothing else. For what is drawn some other way than as this
    // mesh (VirtualGeometry casts the coarse form of its mesh). push moves it that far away
    // from each light, in the world's units, along the light: its shadow falls where it
    // would, and what lies within that of it on the light's side is not shaded by it.
    // dissolve and dissolveStyle are drawMesh's.
    virtual void drawShadowCaster(
        const Mesh& mesh, const Material& material, const Matrix4& world, std::uint32_t indexOffset, std::uint32_t indexCount,
        float push = 0.f, float dissolve = 0.f, float dissolveStyle = 0.f)
    {
        (void)dissolve;
        (void)dissolveStyle;
        (void)mesh;
        (void)material;
        (void)world;
        (void)indexOffset;
        (void)indexCount;
        (void)push;
    }
    // Appended. Whether the meshes handed to drawMesh from here on cast shadows: they do
    // unless told otherwise. Whoever turns it off turns it on again after its draws (a
    // VirtualGeometry drawn whole that is not to cast). A renderer that does not have it
    // casts every mesh's.
    virtual void setMeshShadowCasting(bool cast) { (void)cast; }
    // Appended. Tags the transparent draw just queued, one that adds, as sorted: it takes
    // its place by distance with the draws that blend and multiply, where a draw that adds
    // otherwise keeps the slot it was queued in. For light laid between two draws of one
    // thing, which has to stay between them whatever else is in the scene (a puppet's
    // glint between its iris and its lid). No-op when that call did not queue a draw.
    // Leaves the pending flag, so tagTransparentOrder may follow.
    virtual void tagTransparentSorted() {}
    // Appended. Whether requestPresentedCapture has been called and the frame it is for is
    // still to be drawn: whoever would draw a frame of its own first (drawCameraScreens)
    // waits, since that frame would be the one captured.
    virtual bool presentedCaptureArmed() const { return false; }
    // Appended. As requestHiddenCapture, with the picture kept on the GPU: the frame begun
    // next is drawn whole and not shown, and what would have been presented is put in
    // `target`, a texture from createDynamicTexture, brought to its size. Nothing is read
    // back. False when the renderer cannot, or not into that texture: nothing is armed, and
    // the caller has requestHiddenCapture and updateTexture left.
    virtual bool requestHiddenFrameInto(Texture* target)
    {
        (void)target;
        return false;
    }
    // Appended. Whether the picture of a captured frame is still on its way: a renderer that
    // reads it back some frames later (a browser) says so until takePresentedCapture gives
    // it. False from one that has the picture when the frame ends, or never.
    virtual bool presentedCapturePending() const { return false; }
    // Appended. createCompressedTexture with another way to sample it: a sheet of the UI is
    // clamped, and carries its first level alone. Null when the backend cannot.
    virtual std::unique_ptr<Texture> createCompressedTextureWith(const CompressedImage& image, GpuSamplerMode sampler);
    // Appended. The mesh is going away: the buffers the renderer keeps for it go now, and not
    // when it next clears out the ones nothing has drawn in a long while.
    virtual void forgetMesh(const Mesh& mesh) { (void)mesh; }
    const vector3& clearColor() const { return m_clearColor; }
    void setCullingMask(std::uint32_t mask) { m_cullingMask = mask; }
    std::uint32_t cullingMask() const { return m_cullingMask; }
    void setVisualStyle(VisualStyleId style) { noteVisualStyle(style); }
    VisualStyleId visualStyle() const { return m_visualStyle; }
    // Disney screen-space gathers in one frame. Clamped to 0..4; 0 draws no indirect light. This is the project's
    // value (graphics.indirectBounces): the drawn scene's own wins over it.
    void setIndirectBounces(int bounces) { m_indirectBounces = clampIndirectBounces(bounces); }
    // The drawn scene's own (Scene::indirectBounces), set every frame. Negative: the scene names
    // none, and the project's value applies.
    void setSceneIndirectBounces(int bounces)
    {
        m_sceneIndirectBounces = bounces >= 0 ? clampIndirectBounces(bounces) : -1;
    }
    int indirectBounces() const { return m_sceneIndirectBounces >= 0 ? m_sceneIndirectBounces : m_indirectBounces; }
    // Smaa or Taa (Types.h). A renderer with no temporal resolve ignores Taa. It can change
    // between frames: the renderer drops its history.
    void setAntiAliasing(AntiAliasing mode) { m_antiAliasing = static_cast<int>(mode); }
    AntiAliasing antiAliasing() const { return static_cast<AntiAliasing>(m_antiAliasing); }
    // The share of the picture's size the scene is drawn at (Types.h), clamped to 0.5..1.
    // Only a renderer running Taa uses it. It can change between frames: the renderer
    // makes its targets again.
    void setRenderScale(float scale) { m_renderScale = clampRenderScale(scale); }
    float renderScale() const { return m_renderScale; }
    // The camera of the frame draws to its far plane (Camera::setDrawToFarPlane). Set before
    // setViewProjection, which then gives the far plane a depth that the passes take for a
    // surface (FarDepth.h, drawnToFarPlane). Off until set.
    void setDrawToFarPlane(bool on) { m_drawToFarPlane = on; }
    bool drawToFarPlane() const { return m_drawToFarPlane; }
    // The global shadow quality (graphics.shadowQuality, Render/ShadowAtlas.h): Low, Medium or
    // High, the size of the shadow atlas and the number of cascades. It can change between
    // frames: the renderer makes its atlas again and draws every map anew. High until set.
    void setShadowQuality(ShadowQuality quality) { m_shadowQuality = static_cast<int>(quality); }
    ShadowQuality shadowQuality() const { return static_cast<ShadowQuality>(m_shadowQuality); }
    // The scene's settings for the Soft toon style (SoftToon.h). Other styles do not
    // read them.
    void setSoftToon(const SoftToonSettings& settings) { m_softToon = sanitizeSoftToon(settings); }
    const SoftToonSettings& softToon() const { return m_softToon; }
    // The scene's settings for the Watercolor comic style (Watercolor.h). Other styles do
    // not read them.
    void setWatercolor(const WatercolorSettings& settings) { m_watercolor = sanitizeWatercolor(settings); }
    const WatercolorSettings& watercolor() const { return m_watercolor; }
    // The scene's settings for the Pencil comic style (Pencil.h). Other styles do not read
    // them.
    void setPencil(const PencilSettings& settings) { m_pencil = sanitizePencil(settings); }
    const PencilSettings& pencil() const { return m_pencil; }
    // The scene's settings for the Comic and Comic (no normal) styles (Comic.h). Other
    // styles do not read them.
    void setComic(const ComicSettings& settings) { m_comic = sanitizeComic(settings); }
    const ComicSettings& comic() const { return m_comic; }
    // The scene's settings for the Toon style (Toon.h). Other styles do not read them.
    void setToon(const ToonSettings& settings) { m_toon = sanitizeToon(settings); }
    const ToonSettings& toon() const { return m_toon; }
    // The scene's colour grade for this frame (ColorGrade.h): its lookup table and how
    // much of it shows, 0 to 1. Null or 0 is no grade. The texture is the caller's and
    // has to live until the frame is drawn. A renderer with no scene grade ignores it.
    void setColorGrade(Texture* lut, float strength)
    {
        m_colorGradeLut = lut;
        m_colorGradeStrength = lut ? (strength > 0.f ? (strength > 1.f ? 1.f : strength) : 0.f) : 0.f;
    }
    Texture* colorGradeLut() const { return m_colorGradeLut; }
    float colorGradeStrength() const { return m_colorGradeStrength; }
    // The second table the grade crosses to (ColorGrade.h, Scene::gradeBlend), how far
    // toward it, 0 to 1, and the scene grade's strength, which the crossed colour shows
    // with even when there is no first table. Null or 0: the first table alone. The
    // texture is the caller's, as setColorGrade's. sceneGradeBind (Render/SceneGrade.h)
    // turns the two into what a tonemap binds.
    void setColorGradeBlend(Texture* lut, float amount, float strength)
    {
        m_colorGradeBlendLut = lut;
        m_colorGradeBlend = lut ? (amount > 0.f ? (amount > 1.f ? 1.f : amount) : 0.f) : 0.f;
        m_colorGradeBlendStrength = strength > 0.f ? (strength > 1.f ? 1.f : strength) : 0.f;
    }
    Texture* colorGradeBlendLut() const { return m_colorGradeBlendLut; }
    float colorGradeBlend() const { return m_colorGradeBlend; }
    float colorGradeBlendStrength() const { return m_colorGradeBlendStrength; }
    // The camera's depth of field for this frame (PostProcess.h). A renderer with no such
    // pass ignores it, and so does one drawing through an orthographic camera.
    void setDepthOfField(bool enabled, const DepthOfFieldSettings& settings)
    {
        m_depthOfFieldEnabled = enabled;
        m_depthOfField = sanitizeDepthOfField(settings);
    }
    bool depthOfFieldEnabled() const { return m_depthOfFieldEnabled; }
    const DepthOfFieldSettings& depthOfField() const { return m_depthOfField; }
    // The camera's vignette for this frame: the share of the light lost in a corner of
    // the picture, 0 to 1. 0 is none.
    void setVignette(float strength) { m_vignette = clampVignette(strength); }
    float vignette() const { return m_vignette; }
    // The scene sky's picture for this frame (SkyImage.h): a cube from createSkyCube and
    // what the shaders need of it, its rotation included. Null keeps the sky's three
    // colours, and so does a sky that is off. The texture is the caller's and has to live
    // until the frame is drawn.
    void setSkyImage(Texture* cube, const SkyImageInfo& info)
    {
        m_skyCube = cube;
        m_skyImage = cube ? info : SkyImageInfo{};
    }
    Texture* skyCube() const { return m_skyCube; }
    const SkyImageInfo& skyImage() const { return m_skyImage; }
    // The scene's fog for this frame (Fog.h). The renderer turns it into a FogBlock once it
    // has the frame's sky, lights and camera.
    void setFog(const FogSettings& settings) { m_sceneFog = sanitizeFog(settings); }
    const FogSettings& fog() const { return m_sceneFog; }
    // The scene's light shafts for this frame (LightShafts.h). The renderer builds their block
    // with the frame's sun, its shadow slot and the camera.
    void setLightShafts(const LightShaftSettings& settings) { m_lightShafts = sanitizeLightShafts(settings); }
    const LightShaftSettings& lightShafts() const { return m_lightShafts; }

    void makeUnitQuadMesh(Mesh& mesh) const;
    void makeSoftParticleImage(Image& image) const;
    Matrix4 billboardInFrontOfCamera(
        const Matrix4& view,
        const vector3& cameraPos,
        float distance,
        float size) const;

protected:
    RenderSystem();
    Texture* scalarTexture(float value);
    void clearScalarTextures();
    void tickTime();
    float time() const { return m_time; }
    bool m_debugGBuffer = false;
    bool m_bloomEnabled = false;
    BloomSettings m_bloomSettings;
    vector3 m_ambient{0.08f, 0.08f, 0.08f};
    vector3 m_clearColor{0.12f, 0.12f, 0.14f};
    std::uint32_t m_cullingMask = 0xFFFFFFFFu;
    VisualStyleId m_visualStyle = VisualStyleId::Default;
    std::uint64_t m_timeOriginMs = 0;
    float m_time = 0.f;
    // Container state lives behind this pointer. The WebGPU DLL always builds with
    // _ITERATOR_DEBUG_LEVEL=0 (Dawn is a release library) while a Debug engine uses 2, and STL
    // containers change size with it. A container member here would shift every later base
    // member between the two DLLs. A pointer is the same size in both. Keep STL types out of
    // this class.
    struct Internals;
    std::unique_ptr<Internals> m_internals;
    FramePassList& framePassList();

    void resetFrameDrawStats();
    void snapshotFrameStats();
    void recordIndexedDraw(std::uint32_t& bucket, std::uint32_t indexCount);
    void recordPassDraw();
    // recordIndexedDraw for a backend in a module of its own (WebGPU): the bucket is named,
    // not referenced, so that only the engine reads this class's members. indexCount is the
    // draw's indices times its instances.
    enum class DrawBucket
    {
        Opaque,
        Transparent,
        Shadow,
        Ui,
        Pass,
    };
    void recordDraw(DrawBucket bucket, std::uint32_t indexCount);
    void recordLightCount(std::uint32_t count);
    void recordFrustumCull();
    void recordOcclusionCull();
    void noteCpuFenceBegin();
    void noteCpuFenceEnd();
    void noteCpuRecordEnd();
    void noteCpuPresentBegin();
    void noteCpuPresentEnd();
    void noteSkinDrawOverflow();
    // GPU milliseconds of a frame the GPU has finished, by bucket (FrameStats), for a backend
    // that cannot write m_frameStats itself: WebGPU is another DLL. After resetFrameDrawStats.
    void noteGpuMs(float geometry, float shadow, float light, float bloom, float post);

    FrameStats m_frameStats{};
    FrameStats m_lastFrameStats{};
    // Appended so existing inline accessors keep their offsets.
    bool m_debugOverdraw = false;
    double m_cpuRecordStartSec = 0.0;
    double m_cpuFenceStartSec = 0.0;
    double m_cpuPresentStartSec = 0.0;
    float m_cpuUpdateMs = 0.f;
    float m_cpuRecordMs = 0.f;
    float m_cpuFenceMs = 0.f;
    float m_cpuPresentMs = 0.f;
    // Appended. Default matches indirectBounceCount when the project has no key.
    int m_indirectBounces = 2;
    // Appended. Plain data: see Internals above.
    SkySettings m_sky{};
    // Appended. An AntiAliasing, kept as an int so the layout does not follow the enum.
    int m_antiAliasing = 0;
    // Appended.
    float m_renderScale = 1.f;
    // Appended. Plain data: see Internals above.
    SoftToonSettings m_softToon{};
    // Appended. Not owned.
    Texture* m_colorGradeLut = nullptr;
    float m_colorGradeStrength = 0.f;
    // Appended. Plain data: see Internals above.
    bool m_depthOfFieldEnabled = false;
    DepthOfFieldSettings m_depthOfField{};
    float m_vignette = 0.f;
    // Appended. Plain data: see Internals above.
    WatercolorSettings m_watercolor{};
    PencilSettings m_pencil{};
    // Appended. Not owned. Plain data: see Internals above.
    Texture* m_skyCube = nullptr;
    SkyImageInfo m_skyImage{};
    // Appended. Plain data: see Internals above.
    FogSettings m_sceneFog{};
    // Appended. -1: the drawn scene names no indirect bounces.
    int m_sceneIndirectBounces = -1;
    // Appended. The grade's second table (setColorGradeBlend). Not owned.
    Texture* m_colorGradeBlendLut = nullptr;
    float m_colorGradeBlend = 0.f;
    float m_colorGradeBlendStrength = 0.f;
    // Appended. A ShadowQuality, kept as an int so the layout does not follow the enum.
    int m_shadowQuality = 2;
    // Appended. Plain data: see Internals above.
    LightShaftSettings m_lightShafts{};
    // Appended. Plain data: see Internals above.
    ComicSettings m_comic{};
    // Appended. Plain data: see Internals above.
    ToonSettings m_toon{};
    // Appended.
    bool m_drawToFarPlane = false;
};

MH_API std::unique_ptr<RenderSystem> createRenderSystem(RendererType type);

} // namespace mh
