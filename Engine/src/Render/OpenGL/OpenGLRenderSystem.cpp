#include "Render/OpenGL/OpenGLRenderSystem.h"
#include "Render/LiquidSurfacePass.h"
#include "VirtualGeometryPass.h"
#include "Render/MeshDrawPlan.h"
#include "Render/TransparentSort.h"
#include "Render/FogBlend.h"

#include "MostlyHarmless/FarDepth.h"
#include "MostlyHarmless/Image.h"
#include "MostlyHarmless/Log.h"
#include "MostlyHarmless/Material.h"
#include "MostlyHarmless/Mesh.h"
#include "MostlyHarmless/Decal.h"
#include "MostlyHarmless/GameObject.h"
#include "MostlyHarmless/HalfRes.h"
#include "MostlyHarmless/SkyImage.h"
#include "MostlyHarmless/StencilLight.h"
#include "MostlyHarmless/Texture.h"
#include "MostlyHarmless/TextureCodec.h"
#include "MostlyHarmless/VisualStyle.h"
#include "MostlyHarmless/Window.h"
#include "Platform.h"
#include "Render/GpuLost.h"
#include "Render/OpenGL/OpenGLGpuBuffer.h"
#include "Render/OpenGL/OpenGLGpuTexture.h"
#include "Render/OpenGL/OpenGLDeferredTargets.h"
#include "Render/GradeLut.h"
#include "Render/ShadowMaps.h"
#include "Render/DepthOfField.h"
#include "Render/ShadowAtlas.h"
#include "Render/TemporalJitter.h"

#include <algorithm>
#include <atomic>
#include <vector>
#include <cmath>
#include <cstddef>
#include <cstdlib>
#include <cstdint>
#include <cstring>
#include <string>

namespace mh
{
namespace
{

void waitGl(const char* what)
{
    const GLsync sync = glFenceSync(GL_SYNC_GPU_COMMANDS_COMPLETE, 0);
    if (!sync)
    {
        gpuLost(what, 0);
    }
    const GLenum result = glClientWaitSync(sync, GL_SYNC_FLUSH_COMMANDS_BIT, static_cast<GLuint64>(kGpuWaitNs));
    glDeleteSync(sync);
    if (result == GL_ALREADY_SIGNALED || result == GL_CONDITION_SATISFIED)
    {
        return;
    }
    gpuLost(what, static_cast<int>(result));
}

} // namespace

OpenGLRenderSystem::~OpenGLRenderSystem()
{
    shutdown();
}

namespace
{
// MH_GL_DEBUG: what OpenGL says of a call it does not take, in the log. The first of them
// is the one to read: after an invalid call the driver's state is no longer what the
// renderer takes it for, and a later call may be the one that fails.
void GLAD_API_PTR logGlMessage(GLenum, GLenum type, GLuint id, GLenum severity, GLsizei, const GLchar* message, const void*)
{
    static std::atomic<int> told{0};
    const bool serious = type == GL_DEBUG_TYPE_ERROR || type == GL_DEBUG_TYPE_UNDEFINED_BEHAVIOR || severity == GL_DEBUG_SEVERITY_HIGH;
    if (!serious || told.fetch_add(1) >= 200)
    {
        return;
    }
    logError("OpenGL (%u): %s", static_cast<unsigned>(id), message ? message : "");
}
} // namespace

bool OpenGLRenderSystem::init(Window& window)
{
    m_window = &window;
    // A context that checks its calls, when asked for: slower, and for looking into a fault.
    const char* debugAsked = std::getenv("MH_GL_DEBUG");
    const bool debugContext = debugAsked && debugAsked[0] != '\0' && debugAsked[0] != '0';
    if (debugContext)
    {
        SDL_GL_SetAttribute(SDL_GL_CONTEXT_FLAGS, SDL_GL_CONTEXT_DEBUG_FLAG);
    }

    // 3.3 is the floor; take the newest core context the driver will give us.
    constexpr int kVersions[][2] = {
        {4, 6}, {4, 5}, {4, 4}, {4, 3}, {4, 2}, {4, 1}, {4, 0}, {3, 3}};

    SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, SDL_GL_CONTEXT_PROFILE_CORE);
    SDL_GL_SetAttribute(SDL_GL_DOUBLEBUFFER, 1);
    SDL_GL_SetAttribute(SDL_GL_DEPTH_SIZE, 24);

    for (const auto& version : kVersions)
    {
        SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, version[0]);
        SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, version[1]);
        m_context = SDL_GL_CreateContext(window.native());
        if (m_context)
        {
            logInfo("Requested OpenGL %d.%d core", version[0], version[1]);
            break;
        }
    }

    if (!m_context)
    {
        logError("SDL_GL_CreateContext failed: need OpenGL 3.3+ (%s)", SDL_GetError());
        return false;
    }

    if (SDL_GL_MakeCurrent(window.native(), m_context) != 0)
    {
        logError("SDL_GL_MakeCurrent failed: %s", SDL_GetError());
        return false;
    }

    SDL_GL_SetSwapInterval(1);

    const int version = gladLoadGL([](const char* name) -> GLADapiproc {
        return reinterpret_cast<GLADapiproc>(SDL_GL_GetProcAddress(name));
    });
    if (version == 0)
    {
        logError("Failed to load OpenGL functions");
        return false;
    }

    logInfo("OpenGL %s", reinterpret_cast<const char*>(glGetString(GL_VERSION)));
    logInfo("Renderer %s", reinterpret_cast<const char*>(glGetString(GL_RENDERER)));
    if (debugContext && glDebugMessageCallback)
    {
        // Told in the call that is at fault, on the thread that made it.
        glEnable(GL_DEBUG_OUTPUT);
        glEnable(GL_DEBUG_OUTPUT_SYNCHRONOUS);
        glDebugMessageCallback(logGlMessage, nullptr);
        logInfo("OpenGL debug output is on (MH_GL_DEBUG)");
    }

    // Share names with the load thread. The new context becomes current; put the main one back.
    SDL_GL_SetAttribute(SDL_GL_SHARE_WITH_CURRENT_CONTEXT, 1);
    m_uploadContext = SDL_GL_CreateContext(window.native());
    SDL_GL_SetAttribute(SDL_GL_SHARE_WITH_CURRENT_CONTEXT, 0);
    if (!m_uploadContext)
    {
        logError("SDL_GL_CreateContext(upload) failed: %s", SDL_GetError());
    }
    else if (SDL_GL_MakeCurrent(window.native(), m_context) != 0)
    {
        logError("SDL_GL_MakeCurrent(main) failed after upload context: %s", SDL_GetError());
        SDL_GL_DeleteContext(m_uploadContext);
        m_uploadContext = nullptr;
        return false;
    }

    m_outputWidth = window.width();
    m_outputHeight = window.height();
    // The scene's size is the picture's until a project asks for a render scale
    // (applyRenderSize).
    m_width = m_outputWidth;
    m_height = m_outputHeight;
    // Reverse-Z needs clip z in [0, w]. With the default [-w, w] the window depth is
    // 0.5 * z + 0.5, and that sum rounds away the precision near the far plane.
    m_clipZeroToOne = GLAD_GL_VERSION_4_5 != 0;
    if (m_clipZeroToOne)
    {
        glClipControl(GL_LOWER_LEFT, GL_ZERO_TO_ONE);
    }
    else
    {
        logWarn("OpenGL: no clip control (needs 4.5); camera depth keeps standard precision");
    }
    glViewport(0, 0, m_width, m_height);
    glEnable(GL_DEPTH_TEST);
    glEnable(GL_CULL_FACE);
    glEnable(GL_TEXTURE_CUBE_MAP_SEAMLESS);
    glEnable(GL_FRAMEBUFFER_SRGB);
    glCullFace(GL_BACK);
    glFrontFace(GL_CCW);
    glClearColor(0.12f, 0.12f, 0.14f, 1.f);

    m_programFactory = std::make_unique<OpenGLProgramFactory>();
    m_bufferFactory = std::make_unique<OpenGLGpuBufferFactory>();
    m_textureFactory = std::make_unique<OpenGLGpuTextureFactory>();
    m_meshes = std::make_unique<OpenGLGpuMeshCache>(*m_bufferFactory);
    m_programs = std::make_unique<OpenGLProgramCache>(*m_programFactory);
    m_computeReady = m_compute.create();
    {
        GLint bits = 8;
        glGetIntegerv(GL_SUBPIXEL_BITS, &bits);
        m_subpixelSteps = 1 << std::clamp(static_cast<int>(bits), 0, 12);
    }
    if (!m_computeReady)
    {
        logInfo("OpenGL: this driver is below 4.3, so nothing is simulated on the GPU");
    }
    if (!createGBuffer())
    {
        return false;
    }

    Image white;
    white.width = 1;
    white.height = 1;
    white.format = PixelFormat::RGBA8Srgb;
    white.pixels = {255, 255, 255, 255};
    m_white = createTexture(white);

    Image flatNormal;
    flatNormal.width = 1;
    flatNormal.height = 1;
    flatNormal.format = PixelFormat::RGBA8Unorm;
    flatNormal.pixels = {128, 128, 255, 255};
    m_flatNormal = createTexture(flatNormal);

    m_transparentQuad = std::make_unique<Mesh>();
    makeUnitQuadMesh(*m_transparentQuad);
    Image sprite;
    makeSoftParticleImage(sprite);
    m_transparentSprite = createTexture(sprite);
    if (!m_white || !m_flatNormal || !m_transparentSprite)
    {
        return false;
    }
    m_gradeLut = createTexture(makeGradeLutImage(), GpuSamplerMode::ClampLinear);
    if (!m_gradeLut)
    {
        logError("Color LUT is missing; tonemap stays ungraded");
    }
    // The strip that changes nothing: the scene grade's first table when it has only a
    // second one to cross to (Render/SceneGrade.h).
    m_neutralGradeLut = createTexture(makeNeutralGradeLut(16), GpuSamplerMode::ClampLinear);
    return true;
}

GLuint OpenGLRenderSystem::textureId(Texture* texture) const
{
    if (!texture || !texture->gpu())
    {
        return 0;
    }
    return static_cast<const OpenGLGpuTexture*>(texture->gpu())->id();
}

bool OpenGLRenderSystem::createGBuffer()
{
    if (!m_textureFactory ||
        !m_targets.create(*m_textureFactory, m_width, m_height, m_outputWidth, m_outputHeight))
    {
        return false;
    }
    if (!m_fullscreenVao)
    {
        glGenVertexArrays(1, &m_fullscreenVao);
    }
    return true;
}

void OpenGLRenderSystem::destroyGBuffer()
{
    if (m_fullscreenVao)
    {
        glDeleteVertexArrays(1, &m_fullscreenVao);
        m_fullscreenVao = 0;
    }
    m_targets.destroy();
}

void OpenGLRenderSystem::resize(int width, int height)
{
    if (width <= 0 || height <= 0 || (width == m_outputWidth && height == m_outputHeight))
    {
        return;
    }

    m_outputWidth = width;
    m_outputHeight = height;
    // Makes applyRenderSize build the targets again, also if the scene's size comes out
    // the same: the picture's did not.
    m_width = 0;
    m_height = 0;
    applyRenderSize();
}

float OpenGLRenderSystem::activeRenderScale() const
{
    // Only temporal anti-aliasing can bring a smaller frame up to the picture.
    return antiAliasing() == AntiAliasing::Taa && !m_taaBroken ? renderScale() : 1.f;
}

void OpenGLRenderSystem::applyRenderSize()
{
    if (m_outputWidth <= 0 || m_outputHeight <= 0)
    {
        return;
    }
    int width = m_outputWidth;
    int height = m_outputHeight;
    scaledRenderSize(m_outputWidth, m_outputHeight, activeRenderScale(), width, height);
    if (width == m_width && height == m_height)
    {
        return;
    }

    m_width = width;
    m_height = height;
    m_temporalValid = false;
    m_temporalWrite = 0;
    m_temporalPrev = Matrix4::identity();
    m_taaValid = false;
    m_taaWrite = 0;
    m_motionWorld.clear();
    m_motionPoses.clear();
    if (!m_textureFactory ||
        !m_targets.resize(*m_textureFactory, m_width, m_height, m_outputWidth, m_outputHeight))
    {
        logError("Failed to recreate G-buffer after resize");
    }
    glViewport(0, 0, m_width, m_height);
}

void OpenGLRenderSystem::swapSideHistory()
{
    std::swap(m_indirectHistory, m_sideIndirectHistory);
    std::swap(m_indirectHistoryFbo, m_sideIndirectHistoryFbo);
    std::swap(m_indirectPrev, m_sideIndirectPrev);
    std::swap(m_indirectValid, m_sideIndirectValid);
    m_sideHistoryIn = !m_sideHistoryIn;
    if (m_sideHistoryIn)
    {
        // What the last frame of another camera left there is not this one's either.
        m_indirectValid = false;
    }
}

void OpenGLRenderSystem::beginFrame()
{
    if (m_sideHistoryIn != m_hiddenFrame)
    {
        swapSideHistory();
    }
    m_instancedDraws.clear();
    if (m_meshes)
    {
        m_meshes->beginFrame();
    }
    if (m_computeReady)
    {
        m_compute.poll();
    }
    resetFrameDrawStats();
    noteCpuRecordStart();
    tickTime();
    m_uiFxPending = false;
    // Slot 0 stays the empty palette. The Animator preview runs after endFrame and uses later slots.
    m_skinCursor = 1;
    // The render scale or the anti-aliasing mode may have changed since the last frame.
    applyRenderSize();
    // So may the global shadow quality: the atlas is made again at its size.
    if (m_shadowAtlas.quality() != shadowQuality())
    {
        m_shadowAtlas.setQuality(shadowQuality());
        m_targets.setShadowAtlasSize(m_shadowAtlas.layout().width, m_shadowAtlas.layout().height);
    }
    if (m_width <= 0 || m_height <= 0)
    {
        return;
    }

    m_opaqueDraws.clear();
    m_framePoses.clear();
    m_outlineDraws.clear();
    m_outlineMasked = false;
    m_overdrawDraws.clear();
    m_decalDraws.clear();
    m_skinQueued = false;
    m_occlusionRequests.clear();
    // Results finished since last frame become visible to this frame's draws.
    m_occlusion.beginFrame();
    ++m_occlusionFrame;
    pollOcclusionQueries();
    if ((m_occlusionFrame & 15u) == 0u)
    {
        releaseIdleOcclusionSlots();
    }
    m_shadowDraws.clear();
    m_transparentDraws.clear();
    m_uiDraws.clear();
    glBindFramebuffer(GL_FRAMEBUFFER, m_targets.geometryFbo());
    const GLenum buffers[] = {GL_COLOR_ATTACHMENT0, GL_COLOR_ATTACHMENT1};
    glDrawBuffers(2, buffers);
    glViewport(0, 0, m_width, m_height);
    glEnable(GL_DEPTH_TEST);
    glDepthFunc(GL_GEQUAL);
    // Reverse-Z. Clear depth and the model stencil. Sky pixels keep whatever
    // albedo and normal were left there; lighting returns before reading them.
    glStencilMask(0xFF);
    glClearStencil(0);
    // A camera that draws to its far plane leaves out what is past it by the depth test
    // (kDrawnClearDepth). The scene names this frame's camera after this, so the answer is
    // the last frame's: a camera that changes its mind is a frame late.
    glClearDepth(static_cast<double>(sceneClearDepth(drawToFarPlane())));
    glClear(GL_DEPTH_BUFFER_BIT | GL_STENCIL_BUFFER_BIT);
    glClearDepth(1.0);
}

void OpenGLRenderSystem::setViewProjection(const Matrix4& view, const Matrix4& projection)
{
    m_view = view;
    // A camera that draws to its far plane: the far plane takes a depth over the one the
    // passes take for nothing drawn. What is culled keeps the far plane where it is.
    const Matrix4 drawn = drawToFarPlane() ? drawnToFarPlane(projection) : projection;
    Matrix4 culled = projection;
    m_projection = drawn;
    m_viewProjPlain = drawn * view;
    m_invViewProjPlain = m_viewProjPlain.inverse();
    m_taaJitterNdc[0] = 0.f;
    m_taaJitterNdc[1] = 0.f;
    if (taaActive() && m_width > 0 && m_height > 0)
    {
        // The whole frame takes the shifted projection: the G-buffer, every pass that draws
        // over it, and every pass that rebuilds a position from its depth. Only the resolve
        // and the motion pass know the shift is there.
        float x = 0.f;
        float y = 0.f;
        // In pixels of the scene, which a render scale makes fewer than the picture's.
        taaJitterPixels(m_taaFrame, taaJitterCount(activeRenderScale()), x, y);
        m_taaJitterNdc[0] = 2.f * x / static_cast<float>(m_width);
        m_taaJitterNdc[1] = 2.f * y / static_cast<float>(m_height);
        m_projection = jitteredClip(drawn, m_taaJitterNdc[0], m_taaJitterNdc[1]);
        culled = jitteredClip(projection, m_taaJitterNdc[0], m_taaJitterNdc[1]);
    }
    m_invViewProj = (m_projection * m_view).inverse();
    // Remap the projection alone, before the view and world go in. Its z terms are then
    // small, which is where the float precision of reverse-Z comes from.
    m_rasterViewProj = clipMatrix(m_projection) * m_view;
    m_frustum = extractFrustum(culled * m_view);
    m_hasFrustum = true;
}

// Clip z from [-w, w] to [0, w]: row 2 becomes (row 2 + row 3) / 2. Under
// GL_ZERO_TO_ONE this gives the same window depth and the same clip volume the matrix
// gave before, so no depth test, clear value or shader that reads depth changes.
Matrix4 OpenGLRenderSystem::clipMatrix(const Matrix4& matrix) const
{
    if (!m_clipZeroToOne)
    {
        return matrix;
    }
    Matrix4 out = matrix;
    for (int column = 0; column < 4; ++column)
    {
        out.m[column * 4 + 2] = 0.5f * (matrix.m[column * 4 + 2] + matrix.m[column * 4 + 3]);
    }
    return out;
}

bool OpenGLRenderSystem::taaActive() const
{
    // The debug views skip the tonemap, and with it the resolve: a jittered frame would
    // only shake.
    // Nor does a frame that is not shown take part: the history is the shown camera's.
    return antiAliasing() == AntiAliasing::Taa && !m_taaBroken && !m_hiddenFrame && !debugGBuffer() && !debugOverdraw() &&
           m_targets.aaFbo() != 0 && m_targets.aaId() != 0;
}

void OpenGLRenderSystem::setCameraPosition(const vector3& position)
{
    m_cameraPos = position;
}

void OpenGLRenderSystem::setLights(const LightData* lights, std::uint32_t count)
{
    m_lightCount = static_cast<int>(std::min(count, static_cast<std::uint32_t>(kMaxLights)));
    recordLightCount(static_cast<std::uint32_t>(m_lightCount));
    std::memset(m_lightPosType, 0, sizeof(m_lightPosType));
    std::memset(m_lightColorIntensity, 0, sizeof(m_lightColorIntensity));
    std::memset(m_lightDirRange, 0, sizeof(m_lightDirRange));
    std::memset(m_lightSpot, 0, sizeof(m_lightSpot));
    std::memset(m_lightShadow, 0, sizeof(m_lightShadow));

    constexpr float kDegToRad = 3.14159265358979323846f / 180.f;
    for (int i = 0; i < m_lightCount; ++i)
    {
        const LightData& light = lights[i];
        m_lightPosType[i][0] = light.position.x;
        m_lightPosType[i][1] = light.position.y;
        m_lightPosType[i][2] = light.position.z;
        m_lightPosType[i][3] = static_cast<float>(static_cast<int>(light.type));
        m_lightColorIntensity[i][0] = light.color.x;
        m_lightColorIntensity[i][1] = light.color.y;
        m_lightColorIntensity[i][2] = light.color.z;
        m_lightColorIntensity[i][3] = light.intensity;
        m_lightDirRange[i][0] = light.direction.x;
        m_lightDirRange[i][1] = light.direction.y;
        m_lightDirRange[i][2] = light.direction.z;
        m_lightDirRange[i][3] = light.range;
        m_lightSpot[i][0] = std::cos(light.innerConeDegrees * kDegToRad);
        m_lightSpot[i][1] = std::cos(light.outerConeDegrees * kDegToRad);
        m_lightSpot[i][2] = light.castShadows ? 1.f : 0.f;
        m_lightSpot[i][3] = lightSunSpread(light);
        m_lightShadow[i][0] = light.shadowType == ShadowType::Soft ? 1.f : 0.f;
        m_lightShadow[i][1] = light.shadowStrength;
        m_lightShadow[i][2] = static_cast<float>(static_cast<int>(light.shadowQuality));
        m_lights[i] = light;
    }
    assignShadowCubeSlots(lights, m_lightCount, m_shadowSlot, kMaxLights);
    for (int i = 0; i < m_lightCount; ++i)
    {
        // The slot, or -1: the shaders find the light's maps at slot * 6 + face.
        m_lightShadow[i][3] = static_cast<float>(m_shadowSlot[i]);
    }
    m_shadowMaskIndex = firstDirectionalShadowIndex(m_lights, m_lightCount, m_shadowSlot, kMaxLights);
    m_lightBlockDirty = true;
}

bool OpenGLRenderSystem::beginWorkerUploads()
{
    if (!m_uploadContext || !m_window)
    {
        return false;
    }
    if (SDL_GL_MakeCurrent(m_window->native(), m_uploadContext) != 0)
    {
        logError("SDL_GL_MakeCurrent(upload) failed: %s", SDL_GetError());
        return false;
    }
    return true;
}

void OpenGLRenderSystem::endWorkerUploads()
{
    if (!m_uploadContext)
    {
        return;
    }
    waitGl("glClientWaitSync(upload)");
    if (m_window)
    {
        SDL_GL_MakeCurrent(m_window->native(), nullptr);
    }
}

std::unique_ptr<Texture> OpenGLRenderSystem::createTexture(const Image& image, GpuSamplerMode sampler)
{
    if (!m_textureFactory ||
        image.empty() ||
        static_cast<int>(image.pixels.size()) != image.width * image.height * Image::bytesPerPixel())
    {
        logError("createTexture: empty or malformed image");
        return nullptr;
    }

    std::unique_ptr<GpuTexture> gpu(m_textureFactory->create(GpuTextureUsage::Sampled, GpuTextureAccess::Immutable));
    if (!gpu ||
        !gpu->allocate(
            image.width, image.height, gpuTextureFormatFromPixel(image.format), image.pixels.data(), sampler))
    {
        return nullptr;
    }

    return std::make_unique<Texture>(std::move(gpu), image.format);
}

bool OpenGLRenderSystem::supportsCompressedTextures() const
{
    return OpenGLGpuTexture::compressedSupported();
}

std::unique_ptr<Texture> OpenGLRenderSystem::createCompressedTexture(const CompressedImage& image)
{
    return createCompressedTextureWith(image, GpuSamplerMode::RepeatMipLinear);
}

std::unique_ptr<Texture> OpenGLRenderSystem::createCompressedTextureWith(const CompressedImage& image, GpuSamplerMode sampler)
{
    if (!m_textureFactory || image.empty())
    {
        return nullptr;
    }
    std::unique_ptr<GpuTexture> gpu(m_textureFactory->create(GpuTextureUsage::Sampled, GpuTextureAccess::Immutable));
    if (!gpu || !gpu->allocateCompressed(image, sampler))
    {
        return nullptr;
    }
    return std::make_unique<Texture>(std::move(gpu), image.srgb ? PixelFormat::RGBA8Srgb : PixelFormat::RGBA8Unorm);
}

std::unique_ptr<Texture> OpenGLRenderSystem::createSkyCube(
    const SkyImageInfo& info,
    const std::uint8_t* pixels,
    std::size_t byteCount)
{
    if (!m_textureFactory || !pixels || info.size <= 0 || info.levels <= 0 ||
        byteCount < skyCubeBytes(info.size, info.levels))
    {
        return nullptr;
    }
    std::unique_ptr<GpuTexture> gpu(m_textureFactory->create(GpuTextureUsage::Sampled, GpuTextureAccess::Immutable));
    if (!gpu || !gpu->allocateCube(info.size, info.levels, pixels))
    {
        return nullptr;
    }
    return std::make_unique<Texture>(std::move(gpu), PixelFormat::RGBA8Srgb);
}

void OpenGLRenderSystem::waitIdle()
{
    if (m_context)
    {
        waitGl("glClientWaitSync");
    }
}

void OpenGLRenderSystem::forgetMesh(const Mesh& mesh)
{
    if (m_meshes)
    {
        m_meshes->forget(mesh.gpuId());
    }
}

void OpenGLRenderSystem::forgetTexture(Texture* texture)
{
    if (texture && texture == m_frameTarget)
    {
        // The frame that was to be put in it is no longer put anywhere.
        m_frameTarget = nullptr;
    }
    // The scene that owned the grade's table is letting it go.
    if (texture && texture == colorGradeLut())
    {
        setColorGrade(nullptr, 0.f);
    }
    if (texture && texture == colorGradeBlendLut())
    {
        setColorGradeBlend(nullptr, 0.f, 0.f);
    }
    // Or its sky's picture.
    if (texture && texture == skyCube())
    {
        setSkyImage(nullptr, SkyImageInfo{});
    }
}

void OpenGLRenderSystem::drawMesh(
    const Mesh& mesh,
    const Material& material,
    const Matrix4& world,
    std::uint32_t indexOffset,
    std::uint32_t indexCount,
    const Matrix4* skinPalette,
    std::uint32_t skinCount,
    const void* motionObject,
    std::uint32_t motionSlot,
    float dissolve,
    float dissolveStyle,
    const vector3* dissolveEdge,
    float highlight,
    const vector3* highlightColor,
    bool outline,
    const vector3* outlineColor,
    bool water,
    const vector3* waterColor)
{
    MeshDrawInput input;
    input.mesh = &mesh;
    input.material = &material;
    input.world = world;
    input.indexOffset = indexOffset;
    input.indexCount = indexCount;
    input.motionObject = motionObject;
    input.motionSlot = motionSlot;
    input.dissolve = dissolve;
    input.dissolveStyle = dissolveStyle;
    input.dissolveEdge = dissolveEdge;
    input.highlight = highlight;
    input.highlightColor = highlightColor;
    input.outline = outline;
    input.outlineColor = outlineColor;
    input.water = water;
    input.waterColor = waterColor;
    input.skinPalette = skinPalette;
    input.skinCount = skinCount;
    input.shadowOnly = m_shadowOnlyNext;
    input.shadowPush = m_shadowPushNext;
    MeshDrawView view;
    view.frustum = m_hasFrustum ? &m_frustum : nullptr;
    view.viewProj = m_projection * m_view;
    view.cameraPos = m_cameraPos;
    view.style = visualStyle();
    view.softToon = &softToon();
    const MeshDrawPlan plan = planMeshDraw(input, view);

    switch (plan.route)
    {
    case MeshRoute::Skip:
        return;
    case MeshRoute::Decal:
    {
        if (!plan.visible)
        {
            recordFrustumCull();
            return;
        }
        DecalDraw queued;
        queued.world = world;
        queued.local = plan.decalLocal;
        queued.albedo = material.albedo();
        queued.normal = material.normal();
        queued.color = material.albedoColor();
        m_decalDraws.push_back(queued);
        return;
    }
    case MeshRoute::Overlay:
        if (!plan.visible)
        {
            recordFrustumCull();
            return;
        }
        m_overlayMotionObject = motionObject;
        m_overlayMotionSlot = motionSlot;
        runMeshOverlayPasses(*this, plan, input, m_white.get(), skinPalette, skinCount);
        m_overlayMotionObject = nullptr;
        return;
    case MeshRoute::Surface:
        break;
    }

    const OpenGLLinkedProgram* program = m_programs ? m_programs->get(plan.shaderName) : nullptr;
    if (!program || !m_meshes)
    {
        return;
    }
    const OpenGLGpuMesh* gpu = m_meshes->get(mesh);
    if (!gpu || gpu->vao == 0)
    {
        return;
    }

    const Matrix4 mvp = m_rasterViewProj * world;
    const std::uint32_t skinOffset = uploadSkin(skinPalette, skinCount);
    // The pose, for the content key of the shadow tiles this mesh reaches.
    const std::uint64_t poseKey = shadowPoseKey(skinPalette, std::min(skinCount, kMaxSkinBones));
    bool hidden = false;
    if (!plan.visible)
    {
        if (!plan.shadowOnly)
        {
            recordFrustumCull();
        }
    }
    else
    {
        hidden = plan.cameraInside ? false : occlusionHides(plan.occlusionKey, plan.worldBounds);
        if (plan.requestOcclusion)
        {
            OcclusionRequest request;
            request.key = plan.occlusionKey;
            request.bounds = plan.worldBounds;
            m_occlusionRequests.push_back(request);
        }
        if (hidden)
        {
            recordOcclusionCull();
        }
        if (!hidden && !plan.solidGone)
        {
            if (plan.skinShader)
            {
                m_skinQueued = true;
            }
            // The pose, for the motion pass: its previous position is the bind vertex under
            // the palette this instance had a frame ago.
            std::uint32_t poseFirst = 0;
            std::uint32_t poseCount = 0;
            if (motionObject && skinPalette && skinCount > 0 && skinOffset != 0 && !plan.terrainShader)
            {
                poseCount = std::min(skinCount, kMaxSkinBones);
                poseFirst = static_cast<std::uint32_t>(m_framePoses.size());
                m_framePoses.insert(m_framePoses.end(), skinPalette, skinPalette + poseCount);
            }
            for (int span = 0; span < plan.spanCount; ++span)
            {
                const MeshLodDraw& lod = plan.spans[span];
                if (lod.indexCount == 0)
                {
                    continue;
                }
                OpaqueDraw queued;
                queued.poseFirst = poseFirst;
                queued.poseCount = poseCount;
                queued.mesh = &mesh;
                queued.material = &material;
                queued.shaderName = plan.shaderName;
                queued.program = program;
                queued.skinStencil = plan.skinShader;
                queued.terrain = plan.terrainShader;
                queued.world = world;
                queued.mvp = mvp;
                queued.indexOffset = lod.indexOffset;
                queued.indexCount = lod.indexCount;
                queued.skinOffset = skinOffset;
                queued.lodFade = lod.fade;
                queued.lodInvert = lod.invert;
                queued.dissolve = plan.solidAmount;
                queued.dissolveStyle = plan.solidStyle;
                queued.motionObject = motionObject;
                queued.motionSlot = motionSlot;
                queued.bucket = plan.bucket;
                queued.faceShade = plan.faceShade;
                m_opaqueDraws.push_back(queued);
            }
        }
    }

    // Shadows are cast from outside the camera too: queued whether or not the mesh is visible.
    // A face casts pushed back along the light (FaceShade.h): it does not shade itself.
    // A mesh told not to cast (setMeshShadowCasting) queues none.
    const int shadowSpans = m_noShadowNext ? 0 : plan.spanCount;
    for (int span = 0; span < shadowSpans; ++span)
    {
        const MeshLodDraw& lod = plan.spans[span];
        if (lod.indexCount == 0)
        {
            continue;
        }
        ShadowDraw draw;
        draw.mesh = &mesh;
        draw.world = world;
        draw.indexOffset = lod.indexOffset;
        draw.indexCount = lod.indexCount;
        draw.skinOffset = skinOffset;
        draw.poseKey = skinOffset != 0 ? poseKey : 0;
        draw.lodFade = lod.fade;
        draw.lodInvert = lod.invert;
        draw.dissolve = dissolve;
        draw.dissolveStyle = dissolveStyle;
        draw.bounds = plan.worldBounds;
        draw.cutout = plan.alphaTested;
        draw.alphaCutoff = material.alphaCutoff();
        draw.albedo = material.albedo() ? material.albedo() : m_white.get();
        draw.facePush = plan.faceShadow != FaceShadowCast::Full || input.shadowPush > 0.f;
        draw.push = input.shadowPush;
        if (plan.faceShadow == FaceShadowCast::Masked)
        {
            // The parts that are not the face, then the face (drawShadowPass).
            draw.faceShade = plan.faceShade.v[0][3];
            draw.faceMask = material.faceMaskMap();
            m_shadowDraws.push_back(draw);
            draw.faceShade = -draw.faceShade;
        }
        m_shadowDraws.push_back(draw);
    }

    if (!plan.visible || hidden)
    {
        return;
    }
    // The ink line among these passes moves with this object (drawHullMotion).
    m_overlayMotionObject = motionObject;
    m_overlayMotionSlot = motionSlot;
    runMeshOverlayPasses(*this, plan, input, m_white.get(), skinPalette, skinCount);
    m_overlayMotionObject = nullptr;
    if (plan.outline)
    {
        for (int span = 0; span < plan.spanCount; ++span)
        {
            const MeshLodDraw& lod = plan.spans[span];
            if (lod.indexCount == 0)
            {
                continue;
            }
            OutlineDraw queued;
            queued.mesh = &mesh;
            queued.world = world;
            queued.mvp = mvp;
            queued.indexOffset = lod.indexOffset;
            queued.indexCount = lod.indexCount;
            queued.skinOffset = skinOffset;
            queued.lodFade = lod.fade;
            queued.lodInvert = lod.invert;
            queued.dissolve = plan.solidAmount;
            queued.dissolveStyle = plan.solidStyle;
            queued.color[0] = plan.outlineColor.x;
            queued.color[1] = plan.outlineColor.y;
            queued.color[2] = plan.outlineColor.z;
            m_outlineDraws.push_back(queued);
        }
    }
}

void OpenGLRenderSystem::drawTransparent(
    const Mesh& mesh,
    Texture* texture,
    const Matrix4& world,
    std::uint32_t indexOffset,
    std::uint32_t indexCount,
    TransparentBlend blend,
    const float* color,
    const char* shader,
    const Matrix4* skinPalette,
    std::uint32_t skinCount,
    bool halfRes,
    float dissolve,
    float dissolveStyle)
{
    if (indexCount == 0)
    {
        m_transparentPending = false;
        return;
    }
    // Out of the camera's view: not queued, like an opaque mesh. A posed mesh is kept: its
    // box is the bind pose's.
    if (m_hasFrustum && !(skinPalette && skinCount > 0))
    {
        const Aabb& local = mesh.bounds();
        if (!local.empty && !frustumContains(m_frustum, transformAabb(world, local)))
        {
            m_transparentPending = false;
            recordFrustumCull();
            return;
        }
    }
    TransparentDraw draw;
    draw.mesh = &mesh;
    draw.texture = texture;
    draw.world = world;
    draw.indexOffset = indexOffset;
    draw.indexCount = indexCount;
    draw.blend = blend;
    draw.halfRes = halfRes;
    draw.shader = shader ? shader : "";
    draw.skinOffset = uploadSkin(skinPalette, skinCount);
    draw.dissolve = dissolve;
    draw.dissolveStyle = dissolveStyle;
    if (color)
    {
        draw.color[0] = color[0];
        draw.color[1] = color[1];
        draw.color[2] = color[2];
        draw.color[3] = color[3];
    }
    if (m_overlayMotionObject && draw.shader == "outline_hull")
    {
        draw.motionObject = m_overlayMotionObject;
        draw.motionSlot = m_overlayMotionSlot;
    }
    m_transparentDraws.push_back(draw);
    m_transparentPending = true;
}

void OpenGLRenderSystem::tagTransparentOrder(int order, float tie)
{
    if (!m_transparentPending || m_transparentDraws.empty())
    {
        return;
    }
    m_transparentPending = false;
    TransparentDraw& draw = m_transparentDraws.back();
    draw.manualOrder = true;
    draw.sortOrder = order;
    draw.sortTie = tie;
}

void OpenGLRenderSystem::tagTransparentSorted()
{
    if (!m_transparentPending || m_transparentDraws.empty())
    {
        return;
    }
    m_transparentDraws.back().sorted = true;
}

void OpenGLRenderSystem::tagSpriteFx(const SpriteFxBlock& fx)
{
    if (!m_transparentPending || m_transparentDraws.empty())
    {
        return;
    }
    m_transparentDraws.back().fx = fx;
}

void OpenGLRenderSystem::tagSecondTexture(Texture* texture, const SpriteFxBlock& how)
{
    if (!m_transparentPending || m_transparentDraws.empty() || !texture)
    {
        return;
    }
    m_transparentDraws.back().second = texture;
    m_transparentDraws.back().fx = how;
}

void OpenGLRenderSystem::tagUiFx(const SpriteFxBlock& fx)
{
    if (!m_uiFxPending || m_uiDraws.empty())
    {
        return;
    }
    m_uiDraws.back().fx = fx;
    m_uiFxPending = false;
}

void OpenGLRenderSystem::drawForward(
    const Mesh& mesh,
    Texture* texture,
    const Matrix4& world,
    std::uint32_t indexOffset,
    std::uint32_t indexCount,
    const float* color,
    const char* shader,
    const Matrix4* skinPalette,
    std::uint32_t skinCount)
{
    // drawTransparent may leave it out (out of view): then the last draw is another's.
    const std::size_t before = m_transparentDraws.size();
    drawTransparent(
        mesh, texture, world, indexOffset, indexCount, TransparentBlend::Alpha, color, shader, skinPalette, skinCount);
    if (m_transparentDraws.size() > before)
    {
        m_transparentDraws.back().opaque = true;
        m_transparentDraws.back().halfRes = false;
    }
}

bool OpenGLRenderSystem::isLowFrequency(const Matrix4& world, const Aabb& local) const
{
    const Aabb box = transformAabb(world, local);
    const float pixels = projectedMaxPixels(
        m_projection * m_view, box, static_cast<float>(m_width), static_cast<float>(m_height));
    return isLowFrequencyPixels(pixels);
}

void OpenGLRenderSystem::drawUi(
    const Mesh& mesh,
    Texture* texture,
    const Matrix4& canvasProj,
    const UiScissor* scissor)
{
    m_uiFxPending = false;
    if (mesh.indexCount() == 0)
    {
        return;
    }
    UiDraw draw;
    draw.mesh = &mesh;
    draw.texture = texture;
    draw.canvasProj = canvasProj;
    if (scissor && scissor->width > 0 && scissor->height > 0)
    {
        draw.scissor = true;
        draw.scissorX = scissor->x;
        draw.scissorY = scissor->y;
        draw.scissorW = scissor->width;
        draw.scissorH = scissor->height;
    }
    m_uiDraws.push_back(draw);
    m_uiFxPending = true;
}

void OpenGLRenderSystem::noteScreenOcclusion(int aoMode, bool cavity, bool contact)
{
    m_screenAoMode = aoMode;
    m_screenCavity = cavity;
    m_screenContact = contact;
}

bool OpenGLRenderSystem::ensureScreenOcclusionDefaults()
{
    if (m_occlusionWhite && m_bentBlack)
    {
        return true;
    }
    if (!m_textureFactory)
    {
        return false;
    }
    if (!m_occlusionWhite)
    {
        m_occlusionWhite.reset(m_textureFactory->create(GpuTextureUsage::Sampled, GpuTextureAccess::Immutable));
        const std::uint8_t white = 255;
        if (!m_occlusionWhite ||
            !m_occlusionWhite->allocate(1, 1, GpuTextureFormat::R8Unorm, &white, GpuSamplerMode::ClampNearest))
        {
            m_occlusionWhite.reset();
            return false;
        }
    }
    if (!m_bentBlack)
    {
        m_bentBlack.reset(m_textureFactory->create(GpuTextureUsage::Sampled, GpuTextureAccess::Immutable));
        const std::uint8_t black[4] = {0, 0, 0, 0};
        if (!m_bentBlack ||
            !m_bentBlack->allocate(1, 1, GpuTextureFormat::RGBA8Unorm, black, GpuSamplerMode::ClampNearest))
        {
            m_bentBlack.reset();
            return false;
        }
    }
    return m_occlusionWhite && m_bentBlack;
}

GLuint OpenGLRenderSystem::screenOcclusionWhiteId()
{
    if (!ensureScreenOcclusionDefaults() || !m_occlusionWhite)
    {
        return 0;
    }
    return static_cast<OpenGLGpuTexture*>(m_occlusionWhite.get())->id();
}

GLuint OpenGLRenderSystem::screenBentBlackId()
{
    if (!ensureScreenOcclusionDefaults() || !m_bentBlack)
    {
        return 0;
    }
    return static_cast<OpenGLGpuTexture*>(m_bentBlack.get())->id();
}

bool OpenGLRenderSystem::drawScreenOcclusion()
{
    const OpenGLLinkedProgram* program = m_programs ? m_programs->get("screen_occlusion") : nullptr;
    if (!program || m_targets.occlusionFbo() == 0)
    {
        if (!m_screenOcclusionLogged)
        {
            m_screenOcclusionLogged = true;
            logError("Screen occlusion shader is missing; ambient stays undarkened");
        }
        return false;
    }

    glBindFramebuffer(GL_FRAMEBUFFER, m_targets.occlusionFbo());
    glViewport(0, 0, m_width, m_height);
    glDisable(GL_DEPTH_TEST);
    glDisable(GL_BLEND);
    glDisable(GL_STENCIL_TEST);
    glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
    program->bind();
    glActiveTexture(GL_TEXTURE2);
    glBindTexture(GL_TEXTURE_2D, m_targets.depthSampleId());
    program->setUniform("uDepth", 2);
    glActiveTexture(GL_TEXTURE1);
    glBindTexture(GL_TEXTURE_2D, m_targets.normalId());
    program->setUniform("uNormal", 1);
    program->setUniform("uInvViewProj", m_invViewProj);
    program->setUniform("uAoMode", m_screenAoMode);
    program->setUniform("uCavity", m_screenCavity ? 1 : 0);
    glBindVertexArray(m_fullscreenVao);
    glDrawArrays(GL_TRIANGLES, 0, 3);
    glBindVertexArray(0);
    recordPassDraw();
    return true;
}

bool OpenGLRenderSystem::drawContactShadow()
{
    const OpenGLLinkedProgram* program = m_programs ? m_programs->get("contact_shadow") : nullptr;
    if (!program || m_targets.contactMaskFbo() == 0 || m_shadowMaskIndex < 0 ||
        m_shadowMaskIndex >= kMaxLights)
    {
        if (!program && !m_screenOcclusionLogged)
        {
            m_screenOcclusionLogged = true;
            logError("Contact shadow shader is missing; the sun mask stays as the cascades wrote it");
        }
        return false;
    }

    glBindFramebuffer(GL_FRAMEBUFFER, m_targets.contactMaskFbo());
    glViewport(0, 0, m_width, m_height);
    glDisable(GL_DEPTH_TEST);
    glDisable(GL_BLEND);
    glDisable(GL_STENCIL_TEST);
    glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
    program->bind();
    glActiveTexture(GL_TEXTURE2);
    glBindTexture(GL_TEXTURE_2D, m_targets.depthSampleId());
    program->setUniform("uDepth", 2);
    glActiveTexture(GL_TEXTURE1);
    glBindTexture(GL_TEXTURE_2D, m_targets.normalId());
    program->setUniform("uNormal", 1);
    glActiveTexture(GL_TEXTURE4);
    glBindTexture(GL_TEXTURE_2D, m_targets.shadowMaskId());
    program->setUniform("uContactSrc", 4);
    program->setUniform("uInvViewProj", m_invViewProj);
    const float* direction = m_lightDirRange[m_shadowMaskIndex];
    program->setUniform("uLightTo", vector3(-direction[0], -direction[1], -direction[2]));
    glBindVertexArray(m_fullscreenVao);
    glDrawArrays(GL_TRIANGLES, 0, 3);
    glBindVertexArray(0);
    recordPassDraw();
    return true;
}

void OpenGLRenderSystem::drawLightingPass()
{
    m_screenOcclusionDrew = false;
    const char* lightingShader = visualStyleLightingShader(visualStyle());
    const OpenGLLinkedProgram* program = m_programs ? m_programs->get(lightingShader) : nullptr;
    if (!program)
    {
        return;
    }

    glBindFramebuffer(GL_FRAMEBUFFER, m_targets.hdrFbo());
    glDrawBuffer(GL_COLOR_ATTACHMENT0);
    glViewport(0, 0, m_width, m_height);
    glDisable(GL_DEPTH_TEST);

    program->bind();
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, m_targets.albedoId());
    program->setUniform("uAlbedo", 0);
    glActiveTexture(GL_TEXTURE1);
    glBindTexture(GL_TEXTURE_2D, m_targets.normalId());
    program->setUniform("uNormal", 1);
    glActiveTexture(GL_TEXTURE2);
    glBindTexture(GL_TEXTURE_2D, m_targets.depthSampleId());
    program->setUniform("uDepth", 2);
    program->setUniform("uInvViewProj", m_invViewProj);
    program->setUniform("uViewPos", m_cameraPos);
    program->setUniform("uAmbient", ambient());
    program->setUniform("uBackground", clearColor());
    {
        // The scene sky (sky.glsl). All zeros while it is off.
        const SkyBlock skyBlock = frameSkyBlock();
        program->setUniform4fv("uSky", &skyBlock.v[0][0], kSkyBlockVectors);
        bindSkyCube(program);
    }
    if (visualStyle() == VisualStyleId::SoftToon)
    {
        const StyleBlock styleBlock = buildStyleBlock(softToon());
        program->setUniform4fv("uStyle", &styleBlock.v[0][0], kStyleBlockVectors);
    }
    else if (visualStyleIsPainted(visualStyle()))
    {
        const StyleBlock styleBlock = paintedStyleBlock(visualStyle(), watercolor(), pencil());
        program->setUniform4fv("uStyle", &styleBlock.v[0][0], kStyleBlockVectors);
    }
    else if (visualStyleIsComic(visualStyle()))
    {
        const StyleBlock styleBlock = buildStyleBlock(comic());
        program->setUniform4fv("uStyle", &styleBlock.v[0][0], kStyleBlockVectors);
    }
    else if (visualStyle() == VisualStyleId::Toon)
    {
        const StyleBlock styleBlock = buildStyleBlock(toon());
        program->setUniform4fv("uStyle", &styleBlock.v[0][0], kStyleBlockVectors);
    }
    program->setUniform("uTime", time());
    program->setUniform("uLightCount", m_lightCount);
    bindLightBlock();
    glActiveTexture(GL_TEXTURE3);
    glBindTexture(GL_TEXTURE_2D, m_targets.shadowAtlasId());
    program->setUniform("uShadowAtlas", 3);
    if (ensureShadowMatrixBuffer())
    {
        // The block of shadow_atlas_gl.glsl: the matrices, the tiles, the filter's phase.
        m_shadowParams[0] = shadowFilterPhase(taaActive(), m_taaFrame);
        m_shadowMatrices->write(m_shadowMatrix, sizeof(m_shadowMatrix), 0);
        m_shadowMatrices->write(m_shadowTile, sizeof(m_shadowTile), sizeof(m_shadowMatrix));
        m_shadowMatrices->write(m_shadowParams, sizeof(m_shadowParams), sizeof(m_shadowMatrix) + sizeof(m_shadowTile));
        const auto* buffer = static_cast<const OpenGLGpuBuffer*>(m_shadowMatrices.get());
        glBindBufferBase(GL_UNIFORM_BUFFER, 1, buffer->id());
    }

    const bool shadowMaskReady = drawShadowMask();
    const bool contactDrew = m_screenContact && shadowMaskReady && drawContactShadow();
    const bool wantOcclusion = m_screenAoMode != 0 || m_screenCavity;
    if (wantOcclusion || !ensureScreenOcclusionDefaults())
    {
        m_screenOcclusionDrew = drawScreenOcclusion();
    }
    glActiveTexture(GL_TEXTURE2);
    glBindTexture(GL_TEXTURE_2D, 0);
    glBindFramebuffer(GL_FRAMEBUFFER, m_targets.hdrFbo());
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_TEXTURE_2D, 0, 0);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_DEPTH_STENCIL_ATTACHMENT, GL_TEXTURE_2D, m_targets.depthId(), 0);
    glDrawBuffer(GL_COLOR_ATTACHMENT0);
    glViewport(0, 0, m_width, m_height);
    glDisable(GL_DEPTH_TEST);
    glDisable(GL_BLEND);
    glDisable(GL_STENCIL_TEST);
    glDepthMask(GL_FALSE);
    glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
    program->bind();
    glActiveTexture(GL_TEXTURE2);
    glBindTexture(GL_TEXTURE_2D, m_targets.depthSampleId());
    program->setUniform("uDepth", 2);
    glActiveTexture(GL_TEXTURE4);
    glBindTexture(GL_TEXTURE_2D, contactDrew ? m_targets.contactMaskId() : m_targets.shadowMaskId());
    program->setUniform("uShadowMask", 4);
    program->setUniform("uShadowMaskIndex", shadowMaskReady ? m_shadowMaskIndex : -1);
    glActiveTexture(GL_TEXTURE5);
    GLuint occlusionTex = m_screenOcclusionDrew ? m_targets.occlusionId() : screenOcclusionWhiteId();
    if (occlusionTex == 0)
    {
        occlusionTex = m_targets.occlusionId();
    }
    glBindTexture(GL_TEXTURE_2D, occlusionTex);
    program->setUniform("uOcclusion", 5);

    glBindVertexArray(m_fullscreenVao);
    const bool watercolor = visualStyleIsPainted(visualStyle());
    // Every lighting shader reads the clustered grid. Watercolor always sums its lights in this
    // one pass. For the other styles -2 does the same: the shader adds the ambient term and
    // walks the lights of each pixel's cluster, in place of one volume per light.
    m_clustersBuilt = false;
    const bool gridBound = bindLightClusters(program);
    const bool clustered = !watercolor && gridBound && clusteredLightsEnabled();
    if (!watercolor)
    {
        program->setUniform("uLightIndex", clustered ? -2 : kStencilLightIndexAmbient);
    }
    glDrawArrays(GL_TRIANGLES, 0, 3);
    recordPassDraw();

    const OpenGLLinkedProgram* volumeProgram = watercolor ? nullptr : m_programs->get("light_volume");
    const OpenGLLinkedProgram* markProgram = m_programs->get("light_mark");
    const OpenGLLinkedProgram* restoreProgram = m_programs->get("light_restore");
    const bool volumes = volumeProgram && markProgram && restoreProgram;
    static bool stencilFallbackLogged = false;
    if (!watercolor && !volumes && !stencilFallbackLogged)
    {
        stencilFallbackLogged = true;
        logError("Stencil light shaders are missing; each light is a fullscreen add");
    }

    const GLboolean cullWas = glIsEnabled(GL_CULL_FACE);
    if (!watercolor && !clustered)
    {
    glDisable(GL_CULL_FACE);
    const Matrix4 lightViewProj = m_projection * m_view;
    for (int i = 0; i < m_lightCount; ++i)
    {
        const LightData& light = m_lights[i];
        if (light.skyOccluder)
        {
            continue;
        }
        const int kind = stencilVolumeKind(static_cast<int>(light.type), light.outerConeDegrees, light.range);
        if (kind < 0)
        {
            continue;
        }
        // A point or spot light only touches the pixels of its volume: scissor its passes to
        // that rectangle instead of shading and restoring the whole screen. A directional
        // light, or a camera inside the volume, keeps the full screen.
        StencilScreenRect rect;
        const bool scissored = kind != 2 &&
                               stencilLightScreenRect(
                                   light.position,
                                   stencilVolumeBoundingRadius(kind, light.range, light.outerConeDegrees),
                                   lightViewProj,
                                   m_width,
                                   m_height,
                                   rect);
        if (scissored && rect.empty())
        {
            continue;
        }
        if (scissored)
        {
            glEnable(GL_SCISSOR_TEST);
            glScissor(rect.x0, rect.y0, rect.x1 - rect.x0, rect.y1 - rect.y0);
        }
        else
        {
            glDisable(GL_SCISSOR_TEST);
        }
        if (!volumes)
        {
            glDisable(GL_DEPTH_TEST);
            glDisable(GL_STENCIL_TEST);
            glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
            glEnable(GL_BLEND);
            glBlendFunc(GL_ONE, GL_ONE);
            program->bind();
            program->setUniform("uLightIndex", i);
            glDrawArrays(GL_TRIANGLES, 0, 3);
            recordPassDraw();
            continue;
        }

        glDisable(GL_BLEND);
        glColorMask(GL_FALSE, GL_FALSE, GL_FALSE, GL_FALSE);
        glEnable(GL_DEPTH_TEST);
        glDepthFunc(GL_LESS);
        glDepthMask(GL_FALSE);
        glEnable(GL_STENCIL_TEST);
        glStencilMask(kStencilLightMark);
        glStencilFunc(GL_ALWAYS, 0, 0xFF);
        glStencilOp(GL_KEEP, GL_KEEP, GL_INVERT);
        if (kind == 2)
        {
            markProgram->bind();
            // Window depth 0.0002 in either clip range.
            markProgram->setUniform("uClipZ", m_clipZeroToOne ? 0.0002f : 0.0002f * 2.f - 1.f);
            glDrawArrays(GL_TRIANGLES, 0, 3);
        }
        else
        {
            volumeProgram->bind();
            volumeProgram->setUniform("uViewProj", m_rasterViewProj);
            const float center[4] = {
                light.position.x, light.position.y, light.position.z, stencilSphereRadius(light.range)};
            const float direction[4] = {
                light.direction.x,
                light.direction.y,
                light.direction.z,
                kind == 1 ? stencilConeRadius(light.range, light.outerConeDegrees) : 0.f};
            volumeProgram->setUniform4fv("uCenterRange", center, 1);
            volumeProgram->setUniform4fv("uDirectionRadius", direction, 1);
            volumeProgram->setUniform("uKind", kind == 1 ? 1 : 0);
            const int verts = kind == 1 ? stencilConeVertexCount() : stencilSphereVertexCount();
            glDrawArrays(GL_TRIANGLES, 0, verts);
        }
        recordPassDraw();

        glDisable(GL_DEPTH_TEST);
        glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
        glEnable(GL_BLEND);
        glBlendFunc(GL_ONE, GL_ONE);
        glStencilMask(0);
        glStencilFunc(GL_EQUAL, stencilShadeReference(kStencilModelLit), stencilShadeCompareMask());
        glStencilOp(GL_KEEP, GL_KEEP, GL_KEEP);
        program->bind();
        program->setUniform("uLightIndex", i);
        glDrawArrays(GL_TRIANGLES, 0, 3);
        recordPassDraw();

        glDisable(GL_BLEND);
        glColorMask(GL_FALSE, GL_FALSE, GL_FALSE, GL_FALSE);
        glStencilMask(kStencilLightMark);
        glStencilFunc(GL_ALWAYS, 0, 0xFF);
        glStencilOp(GL_KEEP, GL_KEEP, GL_REPLACE);
        restoreProgram->bind();
        glDrawArrays(GL_TRIANGLES, 0, 3);
        recordPassDraw();
    }
    glDisable(GL_SCISSOR_TEST);
    }

    glBindVertexArray(0);
    if (cullWas)
    {
        glEnable(GL_CULL_FACE);
    }
    glBindFramebuffer(GL_FRAMEBUFFER, m_targets.hdrFbo());
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_TEXTURE_2D, 0, 0);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_DEPTH_STENCIL_ATTACHMENT, GL_TEXTURE_2D, 0, 0);
    glDisable(GL_STENCIL_TEST);
    glDisable(GL_BLEND);
    glDisable(GL_DEPTH_TEST);
    glStencilMask(0xFF);
    glDepthFunc(GL_GEQUAL);
    glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
    glDepthMask(GL_TRUE);
}

void OpenGLRenderSystem::drawSkinScatter()
{
    if (!m_skinQueued)
    {
        return;
    }
    const OpenGLLinkedProgram* program = m_programs ? m_programs->get("skin_scatter") : nullptr;
    if (!program || m_targets.hdrFbo() == 0 || m_targets.depthId() == 0 || m_targets.depthSampleId() == 0)
    {
        return;
    }
    if (!copySceneForDistortion() || !m_sceneGrab)
    {
        return;
    }

    glBindFramebuffer(GL_FRAMEBUFFER, m_targets.hdrFbo());
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_TEXTURE_2D, 0, 0);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_DEPTH_STENCIL_ATTACHMENT, GL_TEXTURE_2D, m_targets.depthId(), 0);
    glDrawBuffer(GL_COLOR_ATTACHMENT0);
    glViewport(0, 0, m_width, m_height);
    glDisable(GL_DEPTH_TEST);
    glEnable(GL_STENCIL_TEST);
    glStencilMask(0);
    glStencilFunc(GL_EQUAL, kStencilSkinBit, kStencilSkinBit);
    glStencilOp(GL_KEEP, GL_KEEP, GL_KEEP);
    glDisable(GL_CULL_FACE);
    glDepthMask(GL_FALSE);
    glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
    glEnable(GL_BLEND);
    glBlendFunc(GL_ONE, GL_ONE);
    program->bind();
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, textureId(m_sceneGrab.get()));
    program->setUniform("uLit", 0);
    glActiveTexture(GL_TEXTURE1);
    glBindTexture(GL_TEXTURE_2D, m_targets.depthSampleId());
    program->setUniform("uDepth", 1);
    glBindVertexArray(m_fullscreenVao);
    glDrawArrays(GL_TRIANGLES, 0, 3);
    glBindVertexArray(0);
    recordPassDraw();
    glBindFramebuffer(GL_FRAMEBUFFER, m_targets.hdrFbo());
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_TEXTURE_2D, 0, 0);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_DEPTH_STENCIL_ATTACHMENT, GL_TEXTURE_2D, 0, 0);
    glDisable(GL_STENCIL_TEST);
    glDisable(GL_BLEND);
    glDepthMask(GL_TRUE);
}

bool OpenGLRenderSystem::ensureIndirectTargets()
{
    GpuTexture* hdr = m_targets.hdr();
    if (!hdr || hdr->width() <= 0 || hdr->height() <= 0 || !m_textureFactory)
    {
        return false;
    }
    const int width = halfExtent(hdr->width());
    const int height = halfExtent(hdr->height());
    // Both ways for both: the history of another camera's frames (swapSideHistory) is made
    // by itself, and may still be at the size the window had.
    const bool sizeMatches = m_indirect && m_indirect->width() == width && m_indirect->height() == height &&
                             m_indirectHistory && m_indirectHistory->width() == width &&
                             m_indirectHistory->height() == height && m_indirectFbo != 0 && m_indirectHistoryFbo != 0;
    if (sizeMatches)
    {
        return true;
    }

    if (m_indirectFbo != 0)
    {
        glDeleteFramebuffers(1, &m_indirectFbo);
        m_indirectFbo = 0;
    }
    if (m_indirectHistoryFbo != 0)
    {
        glDeleteFramebuffers(1, &m_indirectHistoryFbo);
        m_indirectHistoryFbo = 0;
    }
    m_indirect.reset();
    m_indirectHistory.reset();
    m_indirectValid = false;

    auto alloc = [&](std::unique_ptr<Texture>& slot) -> bool {
        std::unique_ptr<GpuTexture> gpu(
            m_textureFactory->create(GpuTextureUsage::Sampled, GpuTextureAccess::Dynamic));
        if (!gpu || !gpu->allocate(width, height, GpuTextureFormat::RGBA16F, nullptr, GpuSamplerMode::ClampLinear))
        {
            return false;
        }
        slot = std::make_unique<Texture>(std::move(gpu), PixelFormat::RGBA8Unorm);
        return textureId(slot.get()) != 0;
    };
    if (!alloc(m_indirect) || !alloc(m_indirectHistory))
    {
        m_indirect.reset();
        m_indirectHistory.reset();
        return false;
    }

    glBindTexture(GL_TEXTURE_2D, textureId(m_indirectHistory.get()));
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);

    auto makeFbo = [&](GLuint& fbo, Texture* texture) -> bool {
        glGenFramebuffers(1, &fbo);
        glBindFramebuffer(GL_FRAMEBUFFER, fbo);
        glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, textureId(texture), 0);
        glDrawBuffer(GL_COLOR_ATTACHMENT0);
        const GLenum status = glCheckFramebufferStatus(GL_FRAMEBUFFER);
        return status == GL_FRAMEBUFFER_COMPLETE && fbo != 0;
    };
    if (!makeFbo(m_indirectFbo, m_indirect.get()) || !makeFbo(m_indirectHistoryFbo, m_indirectHistory.get()))
    {
        if (m_indirectFbo != 0)
        {
            glDeleteFramebuffers(1, &m_indirectFbo);
            m_indirectFbo = 0;
        }
        if (m_indirectHistoryFbo != 0)
        {
            glDeleteFramebuffers(1, &m_indirectHistoryFbo);
            m_indirectHistoryFbo = 0;
        }
        m_indirect.reset();
        m_indirectHistory.reset();
        return false;
    }

    glBindFramebuffer(GL_FRAMEBUFFER, m_indirectHistoryFbo);
    glDrawBuffer(GL_COLOR_ATTACHMENT0);
    const float zero[4] = {0.f, 0.f, 0.f, 0.f};
    glClearBufferfv(GL_COLOR, 0, zero);
    glBindFramebuffer(GL_FRAMEBUFFER, m_targets.hdrFbo());
    return true;
}

void OpenGLRenderSystem::drawIndirect()
{
    if (!visualStyleHasIndirect(visualStyle()) || indirectBounces() <= 0)
    {
        return;
    }
    const OpenGLLinkedProgram* trace = m_programs ? m_programs->get("indirect_trace") : nullptr;
    const OpenGLLinkedProgram* apply = m_programs ? m_programs->get("indirect_apply") : nullptr;
    if (!trace || !apply || m_targets.hdrFbo() == 0 || m_targets.albedoId() == 0 || m_targets.normalId() == 0 ||
        m_targets.depthSampleId() == 0 || !copySceneForDistortion() || !m_sceneGrab || !ensureIndirectTargets())
    {
        if (!m_indirectLogged)
        {
            m_indirectLogged = true;
            logError("Indirect light is missing; Disney stays on the direct lights");
        }
        return;
    }

    const int width = m_indirect->width();
    const int height = m_indirect->height();
    const int bounces = indirectBounces();
    const float metallic = visualStyleIndirectUsesMetallic(visualStyle()) ? 1.f : 0.f;
    glDisable(GL_DEPTH_TEST);
    glDisable(GL_STENCIL_TEST);
    glDisable(GL_CULL_FACE);
    glDisable(GL_BLEND);
    glDepthMask(GL_FALSE);
    glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
    for (int pass = 0; pass < bounces; ++pass)
    {
        glBindFramebuffer(GL_FRAMEBUFFER, m_indirectFbo);
        glFramebufferTexture2D(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_TEXTURE_2D, 0, 0);
        glFramebufferTexture2D(GL_FRAMEBUFFER, GL_DEPTH_STENCIL_ATTACHMENT, GL_TEXTURE_2D, 0, 0);
        glDrawBuffer(GL_COLOR_ATTACHMENT0);
        glViewport(0, 0, width, height);
        trace->bind();
        glActiveTexture(GL_TEXTURE0);
        glBindTexture(GL_TEXTURE_2D, m_targets.normalId());
        trace->setUniform("uNormal", 0);
        glActiveTexture(GL_TEXTURE1);
        glBindTexture(GL_TEXTURE_2D, m_targets.depthSampleId());
        trace->setUniform("uDepth", 1);
        glActiveTexture(GL_TEXTURE2);
        glBindTexture(GL_TEXTURE_2D, textureId(m_sceneGrab.get()));
        trace->setUniform("uLit", 2);
        glActiveTexture(GL_TEXTURE3);
        glBindTexture(GL_TEXTURE_2D, textureId(m_indirectHistory.get()));
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
        trace->setUniform("uHistory", 3);
        glActiveTexture(GL_TEXTURE4);
        glBindTexture(GL_TEXTURE_2D, m_targets.albedoId());
        trace->setUniform("uAlbedo", 4);
        glActiveTexture(GL_TEXTURE5);
        GLuint bentTex = m_screenOcclusionDrew ? m_targets.bentId() : screenBentBlackId();
        if (bentTex == 0)
        {
            bentTex = m_targets.bentId();
        }
        glBindTexture(GL_TEXTURE_2D, bentTex);
        trace->setUniform("uBentNormal", 5);
        trace->setUniform("uInvViewProj", m_invViewProj);
        trace->setUniform("uAddPrevious", pass == 0 ? 0.f : 1.f);
        trace->setUniform("uMetallicInAlpha", metallic);
        trace->setUniform("uDistance", kIndirectDistance);
        glBindVertexArray(m_fullscreenVao);
        glDrawArrays(GL_TRIANGLES, 0, 3);
        glBindVertexArray(0);
        recordPassDraw();
        if (pass + 1 >= bounces)
        {
            break;
        }
        glBindFramebuffer(GL_READ_FRAMEBUFFER, m_indirectFbo);
        glReadBuffer(GL_COLOR_ATTACHMENT0);
        glBindFramebuffer(GL_DRAW_FRAMEBUFFER, m_indirectHistoryFbo);
        glDrawBuffer(GL_COLOR_ATTACHMENT0);
        glBlitFramebuffer(0, 0, width, height, 0, 0, width, height, GL_COLOR_BUFFER_BIT, GL_NEAREST);
    }

    glBindFramebuffer(GL_FRAMEBUFFER, m_targets.hdrFbo());
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_TEXTURE_2D, 0, 0);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_DEPTH_STENCIL_ATTACHMENT, GL_TEXTURE_2D, 0, 0);
    glDrawBuffer(GL_COLOR_ATTACHMENT0);
    glViewport(0, 0, m_width, m_height);
    glEnable(GL_BLEND);
    glBlendFunc(GL_ONE, GL_ONE);
    apply->bind();
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, m_targets.albedoId());
    apply->setUniform("uAlbedo", 0);
    glActiveTexture(GL_TEXTURE1);
    glBindTexture(GL_TEXTURE_2D, m_targets.depthSampleId());
    apply->setUniform("uDepth", 1);
    glActiveTexture(GL_TEXTURE2);
    glBindTexture(GL_TEXTURE_2D, textureId(m_indirect.get()));
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    apply->setUniform("uIrradiance", 2);
    apply->setUniform("uMetallicInAlpha", visualStyleIndirectUsesMetallic(visualStyle()) ? 1.f : 0.f);
    glBindVertexArray(m_fullscreenVao);
    glDrawArrays(GL_TRIANGLES, 0, 3);
    glBindVertexArray(0);
    recordPassDraw();
    glDisable(GL_BLEND);
    glDepthMask(GL_TRUE);

    m_indirectPrev = m_projection * m_view;
    m_indirectValid = true;
}

SkyBlock OpenGLRenderSystem::frameSkyBlock() const
{
    SkyBlock block = buildSkyBlock(sky(), m_lights, m_lightCount);
    const int occluder = skyOccluderIndex(m_lights, m_lightCount);
    const int slot = occluder >= 0 && occluder < kMaxShadowLights ? m_shadowSlot[occluder] : -1;
    const int layer = slot >= 0 ? shadowLayer(slot, kDirectionalCascades - 1) : -1;
    if (layer >= 0 && layer < kShadowAtlasMaps && m_shadowTile[layer][2] > 0.f)
    {
        setSkyOccluder(block, layer, m_shadowMatrix[layer].m);
    }
    const Texture* cube = skyCube();
    const bool picture = cube && cube->gpu() && cube->gpu()->isCube();
    fillSkyImage(
        block,
        sky(),
        picture ? &skyImage() : nullptr,
        picture ? skyViewLevel(skyImage().size, m_projection.m, m_height) : 0.f);
    return block;
}

FogBlock OpenGLRenderSystem::frameFogBlock() const
{
    return buildFogBlock(fog(), frameSkyBlock(), m_lights, m_lightCount, m_cameraPos, fogForwardFromView(m_view.m));
}

void OpenGLRenderSystem::drawDistanceFog()
{
    if (!fog().enabled)
    {
        return;
    }
    const OpenGLLinkedProgram* program = m_programs ? m_programs->get("distance_fog") : nullptr;
    if (!program || m_targets.hdrFbo() == 0 || m_targets.depthSampleId() == 0)
    {
        return;
    }
    const FogBlock block = frameFogBlock();
    glBindFramebuffer(GL_FRAMEBUFFER, m_targets.hdrFbo());
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_TEXTURE_2D, 0, 0);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_DEPTH_STENCIL_ATTACHMENT, GL_TEXTURE_2D, 0, 0);
    glDrawBuffer(GL_COLOR_ATTACHMENT0);
    glViewport(0, 0, m_width, m_height);
    glDisable(GL_DEPTH_TEST);
    glDisable(GL_STENCIL_TEST);
    glDisable(GL_CULL_FACE);
    glDepthMask(GL_FALSE);
    // The HDR alpha keeps what the lighting pass wrote there.
    glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_FALSE);
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    program->bind();
    program->setUniform4fv("uFog", &block.v[0][0], kFogBlockVectors);
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, m_targets.depthSampleId());
    program->setUniform("uDepth", 0);
    program->setUniform("uInvViewProj", m_invViewProj);
    glBindVertexArray(m_fullscreenVao);
    glDrawArrays(GL_TRIANGLES, 0, 3);
    glBindVertexArray(0);
    recordPassDraw();
    glDisable(GL_BLEND);
    glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
    glDepthMask(GL_TRUE);
}

bool OpenGLRenderSystem::ensureShaftTargets()
{
    GpuTexture* hdr = m_targets.hdr();
    if (!hdr || hdr->width() <= 0 || hdr->height() <= 0 || !m_textureFactory)
    {
        return false;
    }
    const int width = halfExtent(hdr->width());
    const int height = halfExtent(hdr->height());
    if (m_shafts && m_shaftsFog && m_shafts->width() == width && m_shafts->height() == height && m_shaftsFbo != 0)
    {
        return true;
    }
    if (m_shaftsFbo != 0)
    {
        glDeleteFramebuffers(1, &m_shaftsFbo);
        m_shaftsFbo = 0;
    }
    m_shaftsFog.reset();
    m_shafts.reset();
    // Two pictures: the light the pass adds, and the fog's own (light_shafts.glsl).
    for (std::unique_ptr<Texture>* picture : {&m_shafts, &m_shaftsFog})
    {
        std::unique_ptr<GpuTexture> gpu(m_textureFactory->create(GpuTextureUsage::Sampled, GpuTextureAccess::Dynamic));
        if (!gpu || !gpu->allocate(width, height, GpuTextureFormat::RGBA16F, nullptr, GpuSamplerMode::ClampNearest))
        {
            m_shaftsFog.reset();
            m_shafts.reset();
            return false;
        }
        *picture = std::make_unique<Texture>(std::move(gpu), PixelFormat::RGBA8Unorm);
    }
    glGenFramebuffers(1, &m_shaftsFbo);
    glBindFramebuffer(GL_FRAMEBUFFER, m_shaftsFbo);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, textureId(m_shafts.get()), 0);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT1, GL_TEXTURE_2D, textureId(m_shaftsFog.get()), 0);
    const GLenum both[2] = {GL_COLOR_ATTACHMENT0, GL_COLOR_ATTACHMENT1};
    glDrawBuffers(2, both);
    const bool complete = glCheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE;
    glBindFramebuffer(GL_FRAMEBUFFER, m_targets.hdrFbo());
    if (!complete)
    {
        glDeleteFramebuffers(1, &m_shaftsFbo);
        m_shaftsFbo = 0;
        m_shaftsFog.reset();
        m_shafts.reset();
        return false;
    }
    return true;
}

void OpenGLRenderSystem::drawLightShafts()
{
    // The fog's shade and the lamps' light in it are this march's too: off or not, the block
    // says whether there is anything to walk.
    m_fogPicture = false;
    if (!lightShaftsWanted(lightShafts(), fog()))
    {
        return;
    }
    const int sun = m_shadowMaskIndex;
    const int slot = sun >= 0 && sun < kMaxLights ? m_shadowSlot[sun] : -1;
    // The sky occluder's map, when the atlas gave it a tile (frameSkyBlock).
    int skyMap = -1;
    {
        const int occluder = skyOccluderIndex(m_lights, m_lightCount);
        const int occluderSlot = occluder >= 0 && occluder < kMaxShadowLights ? m_shadowSlot[occluder] : -1;
        const int layer = occluderSlot >= 0 ? shadowLayer(occluderSlot, kDirectionalCascades - 1) : -1;
        if (layer >= 0 && layer < kShadowAtlasMaps && m_shadowTile[layer][2] > 0.f)
        {
            skyMap = layer;
        }
    }
    const LightShaftBlock block = buildLightShaftBlock(
        lightShafts(),
        fog(),
        m_lights,
        m_lightCount,
        sun,
        slot,
        skyMap,
        m_cameraPos,
        shadowFilterPhase(taaActive(), m_taaFrame));
    if (!lightShaftsOn(block))
    {
        return;
    }
    const OpenGLLinkedProgram* march = m_programs ? m_programs->get("light_shafts") : nullptr;
    const OpenGLLinkedProgram* apply = m_programs ? m_programs->get("light_shafts_apply") : nullptr;
    if (!march || !apply || m_targets.hdrFbo() == 0 || m_targets.depthSampleId() == 0 ||
        m_targets.shadowAtlasId() == 0 || !ensureShaftTargets())
    {
        if (!m_shaftsLogged)
        {
            m_shaftsLogged = true;
            logError("Light shafts are missing; the scene draws without them");
        }
        return;
    }
    const FogBlock fogBlock = frameFogBlock();
    glDisable(GL_DEPTH_TEST);
    glDisable(GL_STENCIL_TEST);
    glDisable(GL_CULL_FACE);
    glDisable(GL_BLEND);
    glDepthMask(GL_FALSE);
    glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);

    // The march, at half size. The shadow block is still bound from the light pass; the
    // lights it reads for the point and spot lights are bound here.
    bindLightBlock();
    glBindFramebuffer(GL_FRAMEBUFFER, m_shaftsFbo);
    {
        const GLenum both[2] = {GL_COLOR_ATTACHMENT0, GL_COLOR_ATTACHMENT1};
        glDrawBuffers(2, both);
    }
    glViewport(0, 0, m_shafts->width(), m_shafts->height());
    march->bind();
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, m_targets.depthSampleId());
    march->setUniform("uDepth", 0);
    glActiveTexture(GL_TEXTURE3);
    glBindTexture(GL_TEXTURE_2D, m_targets.shadowAtlasId());
    // The texture's own compare: no sampler object on this unit.
    glBindSampler(3, 0);
    march->setUniform("uShadowAtlas", 3);
    march->setUniform("uInvViewProj", m_invViewProj);
    march->setUniform4fv("uFog", &fogBlock.v[0][0], kFogBlockVectors);
    march->setUniform4fv("uShafts", &block.v[0][0], kLightShaftBlockVectors);
    glBindVertexArray(m_fullscreenVao);
    glDrawArrays(GL_TRIANGLES, 0, 3);
    recordPassDraw();
    // The second picture is the fog's own, for what is drawn in front after this.
    m_fogPicture = lightShaftsFogPicture(block);

    // The upsample, added to the lit picture. Its alpha stays as the light pass left it.
    glBindFramebuffer(GL_FRAMEBUFFER, m_targets.hdrFbo());
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_TEXTURE_2D, 0, 0);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_DEPTH_STENCIL_ATTACHMENT, GL_TEXTURE_2D, 0, 0);
    glDrawBuffer(GL_COLOR_ATTACHMENT0);
    glViewport(0, 0, m_width, m_height);
    glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_FALSE);
    glEnable(GL_BLEND);
    glBlendFunc(GL_ONE, GL_ONE);
    apply->bind();
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, m_targets.depthSampleId());
    apply->setUniform("uDepth", 0);
    glActiveTexture(GL_TEXTURE1);
    glBindTexture(GL_TEXTURE_2D, textureId(m_shafts.get()));
    apply->setUniform("uShafts", 1);
    apply->setUniform("uInvViewProj", m_invViewProj);
    apply->setUniform("uCamera", m_cameraPos);
    apply->setUniform4fv("uFog", &fogBlock.v[0][0], kFogBlockVectors);
    glDrawArrays(GL_TRIANGLES, 0, 3);
    glBindVertexArray(0);
    recordPassDraw();
    glDisable(GL_BLEND);
    glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
    glDepthMask(GL_TRUE);
}

void OpenGLRenderSystem::bindSkyCube(const OpenGLLinkedProgram* program)
{
    if (!program)
    {
        return;
    }
    const Texture* cube = skyCube();
    GLuint id = 0;
    if (cube && cube->gpu() && cube->gpu()->isCube())
    {
        id = static_cast<const OpenGLGpuTexture*>(cube->gpu())->id();
    }
    if (id == 0)
    {
        if (!m_skyBlankCube && m_textureFactory)
        {
            m_skyBlankCube.reset(m_textureFactory->create(GpuTextureUsage::Sampled, GpuTextureAccess::Immutable));
            const std::uint8_t black[4 * 6] = {0, 0, 0, 255, 0, 0, 0, 255, 0, 0, 0, 255,
                                               0, 0, 0, 255, 0, 0, 0, 255, 0, 0, 0, 255};
            if (m_skyBlankCube && !m_skyBlankCube->allocateCube(1, 1, black))
            {
                m_skyBlankCube.reset();
            }
        }
        if (m_skyBlankCube)
        {
            id = static_cast<OpenGLGpuTexture*>(m_skyBlankCube.get())->id();
        }
    }
    glActiveTexture(GL_TEXTURE0 + kSkyCubeUnit);
    glBindTexture(GL_TEXTURE_CUBE_MAP, id);
    glActiveTexture(GL_TEXTURE0);
    program->setUniform("uSkyCube", kSkyCubeUnit);
}

void OpenGLRenderSystem::drawScreenReflection()
{
    const OpenGLLinkedProgram* program = m_programs ? m_programs->get("reflection_screen") : nullptr;
    if (!program || m_targets.hdrFbo() == 0 || m_targets.albedoId() == 0 || m_targets.normalId() == 0 ||
        m_targets.depthSampleId() == 0)
    {
        return;
    }
    if (!copySceneForDistortion() || !m_sceneGrab)
    {
        return;
    }

    glBindFramebuffer(GL_FRAMEBUFFER, m_targets.hdrFbo());
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_TEXTURE_2D, 0, 0);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_DEPTH_STENCIL_ATTACHMENT, GL_TEXTURE_2D, 0, 0);
    glDrawBuffer(GL_COLOR_ATTACHMENT0);
    glViewport(0, 0, m_width, m_height);
    glDisable(GL_DEPTH_TEST);
    glDisable(GL_STENCIL_TEST);
    glDisable(GL_CULL_FACE);
    glDepthMask(GL_FALSE);
    glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
    glEnable(GL_BLEND);
    glBlendFunc(GL_ONE, GL_ONE);
    program->bind();
    {
        // Same block as the lighting pass, so both compute the same reflection fallback.
        const SkyBlock skyBlock = frameSkyBlock();
        program->setUniform4fv("uSky", &skyBlock.v[0][0], kSkyBlockVectors);
        bindSkyCube(program);
    }
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, m_targets.albedoId());
    program->setUniform("uAlbedo", 0);
    glActiveTexture(GL_TEXTURE1);
    glBindTexture(GL_TEXTURE_2D, m_targets.normalId());
    program->setUniform("uNormal", 1);
    glActiveTexture(GL_TEXTURE2);
    glBindTexture(GL_TEXTURE_2D, textureId(m_sceneGrab.get()));
    program->setUniform("uLit", 2);
    glActiveTexture(GL_TEXTURE3);
    glBindTexture(GL_TEXTURE_2D, m_targets.depthSampleId());
    program->setUniform("uDepth", 3);
    // The sky occluder's shadow, for the fallback this pass replaces (sky_visibility.glsl).
    glActiveTexture(GL_TEXTURE4);
    glBindTexture(GL_TEXTURE_2D, m_targets.shadowAtlasId());
    program->setUniform("uShadowAtlas", 4);
    program->setUniform("uInvViewProj", m_invViewProj);
    program->setUniform("uViewProj", m_projection * m_view);
    program->setUniform("uViewPos", m_cameraPos);
    glBindVertexArray(m_fullscreenVao);
    glDrawArrays(GL_TRIANGLES, 0, 3);
    glBindVertexArray(0);
    recordPassDraw();
    glDisable(GL_BLEND);
    glDepthMask(GL_TRUE);
}

bool OpenGLRenderSystem::copySceneForDistortion()
{
    GpuTexture* hdr = m_targets.hdr();
    if (!hdr || hdr->width() <= 0 || hdr->height() <= 0 || !m_textureFactory || m_targets.hdrFbo() == 0)
    {
        if (!m_sceneGrabLogged)
        {
            m_sceneGrabLogged = true;
            logError("Particle distortion: HDR target is not ready, scene copy skipped");
        }
        return false;
    }

    const int width = hdr->width();
    const int height = hdr->height();
    const bool sizeMatches = m_sceneGrab && m_sceneGrab->width() == width && m_sceneGrab->height() == height &&
                             m_sceneGrabFbo != 0;
    if (!sizeMatches)
    {
        if (m_sceneGrabFbo != 0)
        {
            glDeleteFramebuffers(1, &m_sceneGrabFbo);
            m_sceneGrabFbo = 0;
        }
        m_sceneGrab.reset();

        std::unique_ptr<GpuTexture> gpu(
            m_textureFactory->create(GpuTextureUsage::Sampled, GpuTextureAccess::Dynamic));
        if (!gpu ||
            !gpu->allocate(width, height, GpuTextureFormat::RGBA16F, nullptr, GpuSamplerMode::ClampLinear))
        {
            if (!m_sceneGrabLogged)
            {
                m_sceneGrabLogged = true;
                logError("Particle distortion: failed to allocate the scene copy");
            }
            return false;
        }
        m_sceneGrab = std::make_unique<Texture>(std::move(gpu), PixelFormat::RGBA8Unorm);
        glGenFramebuffers(1, &m_sceneGrabFbo);
        glBindFramebuffer(GL_FRAMEBUFFER, m_sceneGrabFbo);
        glFramebufferTexture2D(
            GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, textureId(m_sceneGrab.get()), 0);
        glDrawBuffer(GL_COLOR_ATTACHMENT0);
        const GLenum status = glCheckFramebufferStatus(GL_FRAMEBUFFER);
        glBindFramebuffer(GL_FRAMEBUFFER, m_targets.hdrFbo());
        if (status != GL_FRAMEBUFFER_COMPLETE || m_sceneGrabFbo == 0)
        {
            if (m_sceneGrabFbo != 0)
            {
                glDeleteFramebuffers(1, &m_sceneGrabFbo);
                m_sceneGrabFbo = 0;
            }
            m_sceneGrab.reset();
            if (!m_sceneGrabLogged)
            {
                m_sceneGrabLogged = true;
                logError("Particle distortion: scene copy framebuffer is incomplete");
            }
            return false;
        }
    }

    // glBlitFramebuffer is GL 3.0. The HDR attachment cannot be sampled while it is bound.
    glBindFramebuffer(GL_READ_FRAMEBUFFER, m_targets.hdrFbo());
    glReadBuffer(GL_COLOR_ATTACHMENT0);
    glBindFramebuffer(GL_DRAW_FRAMEBUFFER, m_sceneGrabFbo);
    glDrawBuffer(GL_COLOR_ATTACHMENT0);
    glBlitFramebuffer(0, 0, width, height, 0, 0, width, height, GL_COLOR_BUFFER_BIT, GL_NEAREST);
    glBindFramebuffer(GL_FRAMEBUFFER, m_targets.hdrFbo());
    glDrawBuffer(GL_COLOR_ATTACHMENT0);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_TEXTURE_2D, 0, 0);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_DEPTH_STENCIL_ATTACHMENT, GL_TEXTURE_2D, m_targets.depthId(), 0);
    return textureId(m_sceneGrab.get()) != 0;
}

bool OpenGLRenderSystem::drawHalfRes()
{
    if (!m_programs)
    {
        return false;
    }
    auto shipped = [](const char* name) {
        return name &&
               (std::strcmp(name, "particle_half") == 0 || std::strcmp(name, "transparent_half") == 0 ||
                std::strcmp(name, "particle_distortion_half") == 0 ||
                std::strcmp(name, "particle_distortion_additive_half") == 0);
    };
    auto distortion = [](const char* name) {
        return name &&
               (std::strcmp(name, "particle_distortion_half") == 0 ||
                std::strcmp(name, "particle_distortion_additive_half") == 0);
    };
    bool wanted = false;
    for (const TransparentDraw& draw : m_transparentDraws)
    {
        if (!draw.halfRes || draw.opaque || !draw.mesh)
        {
            continue;
        }
        const char* halfName = halfResShaderName(draw.shader.c_str());
        if (shipped(halfName) && m_programs->get(halfName))
        {
            wanted = true;
            break;
        }
    }
    if (!wanted)
    {
        return false;
    }
    if (!m_programs->get("half_composite") || m_targets.halfColorFbo() == 0 || m_targets.halfMinMaxId() == 0 ||
        m_targets.halfMinMaxFbo() == 0 || !m_programs->get("half_minmax") || !m_programs->get("half_scene") ||
        m_targets.depthSampleId() == 0 || m_targets.hdrId() == 0)
    {
        if (!m_halfLogged)
        {
            m_halfLogged = true;
            logError("Half-res color target is missing; large particles stay full resolution");
        }
        return false;
    }

    downsampleHalf();

    const int halfW = m_targets.halfWidth();
    const int halfH = m_targets.halfHeight();
    GLfloat previousClear[4] = {0.f, 0.f, 0.f, 0.f};
    glGetFloatv(GL_COLOR_CLEAR_VALUE, previousClear);
    const GLboolean stencilWas = glIsEnabled(GL_STENCIL_TEST);
    glDisable(GL_STENCIL_TEST);
    glDisable(GL_DEPTH_TEST);
    glDisable(GL_CULL_FACE);
    glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
    glEnable(GL_BLEND);
    glClearColor(0.f, 0.f, 0.f, 0.f);
    glBindFramebuffer(GL_FRAMEBUFFER, m_targets.halfColorFbo());
    glDrawBuffer(GL_COLOR_ATTACHMENT0);
    glViewport(0, 0, halfW, halfH);
    glClear(GL_COLOR_BUFFER_BIT);

    int consumed = 0;
    for (TransparentDraw& draw : m_transparentDraws)
    {
        if (!draw.halfRes || draw.opaque || !draw.mesh)
        {
            continue;
        }
        const char* halfName = halfResShaderName(draw.shader.c_str());
        if (!shipped(halfName))
        {
            continue;
        }
        const bool distort = distortion(halfName);
        if (distort && m_targets.halfSceneId() == 0)
        {
            continue;
        }
        const OpenGLLinkedProgram* program = m_programs->get(halfName);
        const OpenGLGpuMesh* gpu = m_meshes ? m_meshes->get(*draw.mesh) : nullptr;
        if (!program || !gpu || gpu->vao == 0)
        {
            continue;
        }
        Texture* sprite = draw.texture ? draw.texture : m_transparentSprite.get();
        if (!sprite)
        {
            sprite = m_white.get();
        }
        if (draw.blend == TransparentBlend::Additive || draw.blend == TransparentBlend::Emissive)
        {
            glBlendFunc(GL_ONE, GL_ONE);
            // Cleared alpha stays 0 so the premultiplied composite adds, matching full-res ONE, ONE.
            glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_FALSE);
        }
        else
        {
            glBlendFunc(GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
            glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
        }
        program->bind();
        bindSkin(draw.skinOffset);
        program->setUniform("uMVP", m_rasterViewProj * draw.world);
        program->setUniform4fv("uColor", draw.color, 1);
        // The scene's fog (fog.glsl): where the draw is, the frame's block, and how it blends.
        program->setUniform("uModel", draw.world);
        program->setUniform4fv("uFog", &m_transparentFog.v[0][0], kFogBlockVectors);
        program->setUniform("uFogBlend", fogBlendCode(draw.opaque, draw.blend, draw.shader.c_str()));
        program->setUniform("uFogShade", kFogShadeUnit);
        glActiveTexture(GL_TEXTURE0);
        glBindTexture(GL_TEXTURE_2D, textureId(sprite));
        program->setUniform("uAlbedo", 0);
        glActiveTexture(GL_TEXTURE2);
        glBindTexture(GL_TEXTURE_2D, m_targets.halfMinMaxId());
        program->setUniform("uMinMax", 2);
        // Soft particles (particle_half.frag): the fade distance and the way back from
        // the half target's depth to the world.
        program->setUniform("uDissolve", draw.dissolve);
        program->setUniform("uInvViewProj", m_invViewProj);
        // The second texture of a card (particle_half.frag). Set for every card: a program
        // keeps the last draw's uniforms.
        {
            const float none[4] = {0.f, 0.f, 0.f, 0.f};
            program->setUniform4fv("uFx0", draw.second ? draw.fx.op[0] : none, 1);
            program->setUniform4fv("uFx1", draw.fx.op[1], 1);
            if (draw.second)
            {
                glActiveTexture(GL_TEXTURE3);
                glBindTexture(GL_TEXTURE_2D, textureId(draw.second));
                program->setUniform("uSecond", 3);
            }
        }
        if (distort)
        {
            glActiveTexture(GL_TEXTURE1);
            glBindTexture(GL_TEXTURE_2D, m_targets.halfSceneId());
            program->setUniform("uScene", 1);
            program->setUniform2f(
                "uInvResolution",
                1.f / static_cast<float>(halfW),
                1.f / static_cast<float>(halfH));
        }
        glBindVertexArray(gpu->vao);
        glDrawElements(
            GL_TRIANGLES,
            static_cast<GLsizei>(draw.indexCount),
            GL_UNSIGNED_INT,
            reinterpret_cast<const void*>(static_cast<std::uintptr_t>(draw.indexOffset) * sizeof(std::uint32_t)));
        glBindVertexArray(0);
        recordIndexedDraw(m_frameStats.drawsTransparent, draw.indexCount);
        draw.halfConsumed = true;
        ++consumed;
    }

    glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
    glClearColor(previousClear[0], previousClear[1], previousClear[2], previousClear[3]);
    if (stencilWas)
    {
        glEnable(GL_STENCIL_TEST);
    }
    return consumed > 0;
}

void OpenGLRenderSystem::drawReactiveFog(const ReactiveFogDraw& fog)
{
    if (!fog.world || !fog.fieldTexels || fog.fieldWidth < 2 || fog.fieldHeight < 2 || fog.layerCount < 1)
    {
        return;
    }
    FogDraw draw;
    draw.params = fog;
    std::copy(fog.world, fog.world + 16, draw.world.m);
    draw.params.world = nullptr;
    draw.params.fieldTexels = nullptr;

    // Cull the box before touching its texture.
    if (m_hasFrustum)
    {
        Aabb local;
        local.min = {-fog.extents[0], -fog.extents[1], -fog.extents[2]};
        local.max = {fog.extents[0], fog.extents[1] + fog.fogHeight, fog.extents[2]};
        local.empty = false;
        if (!frustumContains(m_frustum, transformAabb(draw.world, local)))
        {
            recordFrustumCull();
            return;
        }
    }

    // The field changes at the simulation rate; upload only new versions.
    FogTexture& texture = m_fogTextures[fog.fogId];
    if (texture.id == 0)
    {
        glGenTextures(1, &texture.id);
        glBindTexture(GL_TEXTURE_2D, texture.id);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        texture.version = fog.fieldVersion - 1;
    }
    if (texture.version != fog.fieldVersion || texture.width != fog.fieldWidth || texture.height != fog.fieldHeight)
    {
        glBindTexture(GL_TEXTURE_2D, texture.id);
        glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
        if (texture.width != fog.fieldWidth || texture.height != fog.fieldHeight)
        {
            glTexImage2D(
                GL_TEXTURE_2D, 0, GL_RGBA8, fog.fieldWidth, fog.fieldHeight, 0, GL_RGBA, GL_UNSIGNED_BYTE,
                fog.fieldTexels);
            texture.width = fog.fieldWidth;
            texture.height = fog.fieldHeight;
        }
        else
        {
            glTexSubImage2D(
                GL_TEXTURE_2D, 0, 0, 0, fog.fieldWidth, fog.fieldHeight, GL_RGBA, GL_UNSIGNED_BYTE, fog.fieldTexels);
        }
        glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
        glBindTexture(GL_TEXTURE_2D, 0);
        texture.version = fog.fieldVersion;
    }
    // Column targets at twice the field resolution: the noise and shadows are finer than the
    // simulation.
    const int columnW = std::clamp(fog.fieldWidth * 2, 32, 512);
    const int columnH = std::clamp(fog.fieldHeight * 2, 32, 512);
    if (!ensureFogColumn(texture, columnW, columnH))
    {
        return;
    }
    texture.lastFrame = m_fogFrame;
    draw.texture = texture.id;
    draw.targets = &texture;
    m_fogDraws.push_back(draw);
}

bool OpenGLRenderSystem::ensureFogGrid()
{
    if (m_fogGridVao != 0)
    {
        return true;
    }
    // One flat grid over the unit square; the vertex shader lifts it onto the ground and
    // stacks it once per layer (instancing).
    constexpr int kCells = 64;
    std::vector<float> positions;
    positions.reserve(static_cast<std::size_t>((kCells + 1) * (kCells + 1) * 2));
    for (int z = 0; z <= kCells; ++z)
    {
        for (int x = 0; x <= kCells; ++x)
        {
            positions.push_back(static_cast<float>(x) / kCells);
            positions.push_back(static_cast<float>(z) / kCells);
        }
    }
    std::vector<std::uint32_t> indices;
    indices.reserve(static_cast<std::size_t>(kCells * kCells * 6));
    for (int z = 0; z < kCells; ++z)
    {
        for (int x = 0; x < kCells; ++x)
        {
            const std::uint32_t a = static_cast<std::uint32_t>(z * (kCells + 1) + x);
            const std::uint32_t b = a + 1;
            const std::uint32_t c = a + static_cast<std::uint32_t>(kCells + 1);
            const std::uint32_t d = c + 1;
            indices.insert(indices.end(), {a, c, b, b, c, d});
        }
    }
    glGenVertexArrays(1, &m_fogGridVao);
    glGenBuffers(1, &m_fogGridVbo);
    glGenBuffers(1, &m_fogGridIbo);
    glBindVertexArray(m_fogGridVao);
    glBindBuffer(GL_ARRAY_BUFFER, m_fogGridVbo);
    glBufferData(
        GL_ARRAY_BUFFER, static_cast<GLsizeiptr>(positions.size() * sizeof(float)), positions.data(), GL_STATIC_DRAW);
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 2 * sizeof(float), nullptr);
    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, m_fogGridIbo);
    glBufferData(
        GL_ELEMENT_ARRAY_BUFFER,
        static_cast<GLsizeiptr>(indices.size() * sizeof(std::uint32_t)),
        indices.data(),
        GL_STATIC_DRAW);
    glBindVertexArray(0);
    glBindBuffer(GL_ARRAY_BUFFER, 0);
    m_fogGridIndexCount = static_cast<GLsizei>(indices.size());
    return true;
}

void OpenGLRenderSystem::releaseFogResources()
{
    for (auto& entry : m_fogTextures)
    {
        releaseFogTexture(entry.second);
    }
    m_fogTextures.clear();
    m_fogDraws.clear();
    if (m_fogGridVao != 0)
    {
        glDeleteVertexArrays(1, &m_fogGridVao);
        glDeleteBuffers(1, &m_fogGridVbo);
        glDeleteBuffers(1, &m_fogGridIbo);
    }
    m_fogGridVao = 0;
    m_fogGridVbo = 0;
    m_fogGridIbo = 0;
    m_fogGridIndexCount = 0;
}

bool OpenGLRenderSystem::ensureFogColumn(FogTexture& texture, int width, int height)
{
    if (texture.columnFbo != 0 && texture.columnWidth == width && texture.columnHeight == height)
    {
        return true;
    }
    if (texture.columnFbo == 0)
    {
        glGenFramebuffers(1, &texture.columnFbo);
        glGenTextures(1, &texture.columnLight);
        glGenTextures(1, &texture.columnOpacity);
    }
    auto setup = [&](GLuint id, GLint internalFormat, GLenum format, GLenum type) {
        glBindTexture(GL_TEXTURE_2D, id);
        glTexImage2D(GL_TEXTURE_2D, 0, internalFormat, width, height, 0, format, type, nullptr);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    };
    setup(texture.columnLight, GL_RGBA16F, GL_RGBA, GL_HALF_FLOAT);
    setup(texture.columnOpacity, GL_R8, GL_RED, GL_UNSIGNED_BYTE);
    glBindTexture(GL_TEXTURE_2D, 0);
    GLint previous = 0;
    glGetIntegerv(GL_FRAMEBUFFER_BINDING, &previous);
    glBindFramebuffer(GL_FRAMEBUFFER, texture.columnFbo);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, texture.columnLight, 0);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT1, GL_TEXTURE_2D, texture.columnOpacity, 0);
    const bool complete = glCheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE;
    glBindFramebuffer(GL_FRAMEBUFFER, static_cast<GLuint>(previous));
    texture.columnWidth = width;
    texture.columnHeight = height;
    if (!complete)
    {
        releaseFogTexture(texture);
        return false;
    }
    return true;
}

void OpenGLRenderSystem::releaseFogTexture(FogTexture& texture)
{
    if (texture.id != 0)
    {
        glDeleteTextures(1, &texture.id);
    }
    if (texture.columnFbo != 0)
    {
        glDeleteFramebuffers(1, &texture.columnFbo);
        glDeleteTextures(1, &texture.columnLight);
        glDeleteTextures(1, &texture.columnOpacity);
    }
    texture = FogTexture{};
}

void OpenGLRenderSystem::drawLiquidSurface(const LiquidSurfaceDraw& draw)
{
    if (m_computeReady && draw.cells != 0 && draw.grid[0] > 0 && draw.grid[1] > 0 && draw.grid[2] > 0)
    {
        m_liquidDraws.push_back(draw);
    }
}

void OpenGLRenderSystem::drawLiquidPass()
{
    if (m_liquidDraws.empty())
    {
        return;
    }
    std::vector<LiquidSurfaceDraw> draws;
    draws.swap(m_liquidDraws);
    const OpenGLLinkedProgram* program = m_programs ? m_programs->get("liquid_surface") : nullptr;
    // The liquid reads the picture as it is behind it, so the picture is copied first.
    if (!program || m_targets.hdrFbo() == 0 || m_targets.depthSampleId() == 0 || !copySceneForDistortion() || !m_sceneGrab)
    {
        return;
    }
    if (m_liquidBlock == 0)
    {
        glGenBuffers(1, &m_liquidBlock);
        glBindBuffer(GL_UNIFORM_BUFFER, m_liquidBlock);
        glBufferData(GL_UNIFORM_BUFFER, sizeof(LiquidSurfaceBlock), nullptr, GL_DYNAMIC_DRAW);
    }
    FogBlock fogBlock = frameFogBlock();
    // The fog's own picture: the liquid's haze takes its share of the fog's shade (fog.glsl).
    setFogPicture(fogBlock, m_fogPicture && m_shaftsFog);
    glBindFramebuffer(GL_FRAMEBUFFER, m_targets.hdrFbo());
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_TEXTURE_2D, 0, 0);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_DEPTH_STENCIL_ATTACHMENT, GL_TEXTURE_2D, 0, 0);
    glDrawBuffer(GL_COLOR_ATTACHMENT0);
    glViewport(0, 0, m_width, m_height);
    glDisable(GL_DEPTH_TEST);
    glDisable(GL_STENCIL_TEST);
    glDisable(GL_CULL_FACE);
    glDisable(GL_BLEND);
    glDepthMask(GL_FALSE);
    // The HDR alpha keeps what the lighting pass wrote there.
    glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_FALSE);
    program->bind();
    glActiveTexture(GL_TEXTURE0 + kFogShadeUnit);
    glBindTexture(GL_TEXTURE_2D, m_fogPicture && m_shaftsFog ? textureId(m_shaftsFog.get()) : 0);
    glBindSampler(kFogShadeUnit, 0);
    program->setUniform("uFogShade", kFogShadeUnit);
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, textureId(m_sceneGrab.get()));
    program->setUniform("uScene", 0);
    glActiveTexture(GL_TEXTURE1);
    glBindTexture(GL_TEXTURE_2D, m_targets.depthSampleId());
    program->setUniform("uDepth", 1);
    // The shadow maps: the sun's, and every light's for a liquid that takes its point and
    // spot lights one by one.
    LiquidSunShadow sunShadow;
    if (m_targets.shadowAtlasId() != 0)
    {
        static_assert(sizeof(Matrix4) == 64, "the matrices one after the other");
        const int sun = m_shadowMaskIndex;
        const int slot = sun >= 0 && sun < kMaxLights ? m_shadowSlot[sun] : -1;
        sunShadow.phase = shadowFilterPhase(taaActive(), m_taaFrame);
        if (slot >= 0)
        {
            sunShadow.matrices = m_shadowMatrix[slot * 6].m;
            sunShadow.tiles = m_shadowTile[slot * 6];
            sunShadow.light = sun;
        }
        sunShadow.allMatrices = m_shadowMatrix[0].m;
        sunShadow.allTiles = m_shadowTile[0];
        sunShadow.slots = m_shadowSlot;
        sunShadow.slotCount = m_lightCount;
        glActiveTexture(GL_TEXTURE3);
        glBindTexture(GL_TEXTURE_2D, m_targets.shadowAtlasId());
        // The texture's own compare: no sampler object on this unit.
        glBindSampler(3, 0);
    }
    program->setUniform("uShadowAtlas", 3);
    glBindVertexArray(m_fullscreenVao);
    const Matrix4 viewProj = m_projection * m_view;
    for (const LiquidSurfaceDraw& draw : draws)
    {
        const GLuint cells = m_compute.buffer(draw.cells);
        if (cells == 0)
        {
            continue;
        }
        const LiquidSurfaceBlock block = fillLiquidSurfaceBlock(
            draw, m_invViewProj, viewProj, m_cameraPos, m_lights, m_lightCount, ambient(), visualStyle(), fogBlock, sunShadow);
        glBindBuffer(GL_UNIFORM_BUFFER, m_liquidBlock);
        glBufferSubData(GL_UNIFORM_BUFFER, 0, sizeof(block), &block);
        glBindBufferBase(GL_UNIFORM_BUFFER, 0, m_liquidBlock);
        glBindBufferBase(GL_SHADER_STORAGE_BUFFER, 1, cells);
        glDrawArrays(GL_TRIANGLES, 0, 3);
        recordPassDraw();
    }
    glBindBufferBase(GL_SHADER_STORAGE_BUFFER, 1, 0);
    glBindBuffer(GL_UNIFORM_BUFFER, 0);
    glBindVertexArray(0);
    glActiveTexture(GL_TEXTURE0);
    glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
    glDepthMask(GL_TRUE);
}

void OpenGLRenderSystem::drawReactiveFogPass()
{
    ++m_fogFrame;
    // Textures of fogs that stopped drawing (removed, or off screen for a while) go away.
    if ((m_fogFrame & 63u) == 0u)
    {
        for (auto it = m_fogTextures.begin(); it != m_fogTextures.end();)
        {
            if (m_fogFrame - it->second.lastFrame > 120u)
            {
                releaseFogTexture(it->second);
                it = m_fogTextures.erase(it);
            }
            else
            {
                ++it;
            }
        }
    }
    const OpenGLLinkedProgram* program = m_programs ? m_programs->get("reactive_fog") : nullptr;
    const OpenGLLinkedProgram* columnProgram = m_programs ? m_programs->get("reactive_fog_column") : nullptr;
    if (m_fogDraws.empty() || !program || !columnProgram || !ensureFogGrid())
    {
        m_fogDraws.clear();
        return;
    }

    glDisable(GL_DEPTH_TEST);
    glDisable(GL_STENCIL_TEST);
    glDisable(GL_CULL_FACE);
    glDepthMask(GL_FALSE);
    if (m_shadowMatrices)
    {
        const auto* buffer = static_cast<const OpenGLGpuBuffer*>(m_shadowMatrices.get());
        glBindBufferBase(GL_UNIFORM_BUFFER, 1, buffer->id());
    }

    // Column pass: everything that does not change with height, once per texel of the fog
    // floor (noise, fog height, normal, lights and shadows).
    glDisable(GL_BLEND);
    glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
    columnProgram->bind();
    columnProgram->setUniform("uViewPos", m_cameraPos);
    columnProgram->setUniform("uLightCount", m_lightCount);
    // The column shader takes one shadow tap (MH_SHADOW_SOFT in reactive_fog_column.frag).
    bindLightBlock();
    // The screen shadow mask is for opaque pixels; the fog samples the cascades itself.
    columnProgram->setUniform("uShadowMaskIndex", -1);
    glActiveTexture(GL_TEXTURE3);
    glBindTexture(GL_TEXTURE_2D, m_targets.shadowAtlasId());
    columnProgram->setUniform("uShadowAtlas", 3);
    glActiveTexture(GL_TEXTURE4);
    glBindTexture(GL_TEXTURE_2D, m_targets.shadowMaskId());
    columnProgram->setUniform("uShadowMask", 4);
    const GLenum columnBuffers[] = {GL_COLOR_ATTACHMENT0, GL_COLOR_ATTACHMENT1};
    glBindVertexArray(m_fullscreenVao);
    for (const FogDraw& draw : m_fogDraws)
    {
        const ReactiveFogDraw& fog = draw.params;
        glBindFramebuffer(GL_FRAMEBUFFER, draw.targets->columnFbo);
        glDrawBuffers(2, columnBuffers);
        glViewport(0, 0, draw.targets->columnWidth, draw.targets->columnHeight);
        columnProgram->setUniform("uModel", draw.world);
        columnProgram->setUniform("uExtents", vector3(fog.extents[0], fog.extents[1], fog.extents[2]));
        columnProgram->setUniform("uFogHeight", fog.fogHeight);
        columnProgram->setUniform("uNoiseScale", fog.noiseScale);
        columnProgram->setUniform("uNoiseSpeed", fog.noiseSpeed);
        columnProgram->setUniform("uEdgeFade", fog.edgeFade);
        columnProgram->setUniform("uTime", fog.time);
        columnProgram->setUniform2f(
            "uFieldTexel", 1.f / static_cast<float>(fog.fieldWidth), 1.f / static_cast<float>(fog.fieldHeight));
        glActiveTexture(GL_TEXTURE0);
        glBindTexture(GL_TEXTURE_2D, draw.texture);
        columnProgram->setUniform("uField", 0);
        glDrawArrays(GL_TRIANGLES, 0, 3);
        recordPassDraw();
    }
    glBindVertexArray(0);

    // The fog reads scene depth for its soft contact with the ground, so the depth texture is
    // not attached: the shader does the depth test itself.
    glBindFramebuffer(GL_FRAMEBUFFER, m_targets.hdrFbo());
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_TEXTURE_2D, 0, 0);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_DEPTH_STENCIL_ATTACHMENT, GL_TEXTURE_2D, 0, 0);
    // Soft fog loses nothing at half resolution and costs a quarter of the fill: draw it into
    // the half-res buffer (the particle pass clears and reuses it afterwards), then composite.
    const OpenGLLinkedProgram* composite = m_programs->get("half_composite");
    const bool half =
        composite && m_targets.halfColorFbo() != 0 && m_targets.halfWidth() > 0 && m_targets.halfHeight() > 0;
    const int targetW = half ? m_targets.halfWidth() : m_width;
    const int targetH = half ? m_targets.halfHeight() : m_height;
    GLfloat previousClear[4] = {0.f, 0.f, 0.f, 0.f};
    if (half)
    {
        glGetFloatv(GL_COLOR_CLEAR_VALUE, previousClear);
        glBindFramebuffer(GL_FRAMEBUFFER, m_targets.halfColorFbo());
        glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
        glClearColor(0.f, 0.f, 0.f, 0.f);
        glClear(GL_COLOR_BUFFER_BIT);
    }
    glDrawBuffer(GL_COLOR_ATTACHMENT0);
    glViewport(0, 0, targetW, targetH);
    glEnable(GL_BLEND);
    glBlendFunc(GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
    // HDR alpha carries the lighting luminance; the fog leaves it alone, like water. The half
    // buffer keeps its alpha: the composite needs the coverage.
    glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, half ? GL_TRUE : GL_FALSE);

    program->bind();
    program->setUniform("uViewProj", m_rasterViewProj);
    program->setUniform("uInvViewProj", m_invViewProj);
    program->setUniform("uViewPos", m_cameraPos);
    program->setUniform2f(
        "uInvResolution", 1.f / static_cast<float>(std::max(1, targetW)), 1.f / static_cast<float>(std::max(1, targetH)));
    program->setUniform("uAmbient", ambient());
    glActiveTexture(GL_TEXTURE1);
    glBindTexture(GL_TEXTURE_2D, m_targets.depthSampleId());
    program->setUniform("uDepth", 1);

    glBindVertexArray(m_fogGridVao);
    for (const FogDraw& draw : m_fogDraws)
    {
        const ReactiveFogDraw& fog = draw.params;
        // Layers draw back to front: bottom first when the camera looks down on the fog.
        const Matrix4 toLocal = draw.world.inverse();
        const float camLocalY = toLocal.m[1] * m_cameraPos.x + toLocal.m[5] * m_cameraPos.y +
                                toLocal.m[9] * m_cameraPos.z + toLocal.m[13];
        const bool reverse = camLocalY < -fog.extents[1];
        // Opacity per layer, so a full column looks the same whatever the layer count.
        const float layerAlpha =
            1.f - std::exp(-3.5f * std::max(0.f, fog.density) / static_cast<float>(fog.layerCount));
        program->setUniform("uModel", draw.world);
        program->setUniform("uExtents", vector3(fog.extents[0], fog.extents[1], fog.extents[2]));
        program->setUniform("uFogHeight", fog.fogHeight);
        program->setUniform("uLayerCount", fog.layerCount);
        program->setUniform("uReverse", reverse ? 1 : 0);
        program->setUniform("uLayerAlpha", layerAlpha);
        program->setUniform("uColor", vector3(fog.color[0], fog.color[1], fog.color[2]));
        glActiveTexture(GL_TEXTURE0);
        glBindTexture(GL_TEXTURE_2D, draw.texture);
        program->setUniform("uField", 0);
        glActiveTexture(GL_TEXTURE2);
        glBindTexture(GL_TEXTURE_2D, draw.targets->columnLight);
        program->setUniform("uColumnLight", 2);
        glActiveTexture(GL_TEXTURE3);
        glBindTexture(GL_TEXTURE_2D, draw.targets->columnOpacity);
        program->setUniform("uColumnOpacity", 3);
        glDrawElementsInstanced(GL_TRIANGLES, m_fogGridIndexCount, GL_UNSIGNED_INT, nullptr, fog.layerCount);
        recordIndexedDraw(
            m_frameStats.drawsTransparent,
            static_cast<std::uint32_t>(m_fogGridIndexCount) * static_cast<std::uint32_t>(fog.layerCount));
    }
    glBindVertexArray(0);
    m_fogDraws.clear();
    if (half)
    {
        glClearColor(previousClear[0], previousClear[1], previousClear[2], previousClear[3]);
        glBindFramebuffer(GL_FRAMEBUFFER, m_targets.hdrFbo());
        glDrawBuffer(GL_COLOR_ATTACHMENT0);
        glViewport(0, 0, m_width, m_height);
        glBlendFunc(GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
        glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_FALSE);
        composite->bind();
        glActiveTexture(GL_TEXTURE0);
        glBindTexture(GL_TEXTURE_2D, m_targets.halfColorId());
        composite->setUniform("uHalf", 0);
        glBindVertexArray(m_fullscreenVao);
        glDrawArrays(GL_TRIANGLES, 0, 3);
        glBindVertexArray(0);
        recordPassDraw();
    }

    for (GLenum unit : {GL_TEXTURE0, GL_TEXTURE1, GL_TEXTURE2, GL_TEXTURE4})
    {
        glActiveTexture(unit);
        glBindTexture(GL_TEXTURE_2D, 0);
    }
    glActiveTexture(GL_TEXTURE3);
    glBindTexture(GL_TEXTURE_2D, 0);
    glActiveTexture(GL_TEXTURE0);
    glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
    glDisable(GL_BLEND);
    glEnable(GL_CULL_FACE);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_DEPTH_STENCIL_ATTACHMENT, GL_TEXTURE_2D, m_targets.depthId(), 0);
}

void OpenGLRenderSystem::drawTransparentPass()
{
    if (!m_programs || m_transparentDraws.empty())
    {
        return;
    }
    m_transparentFog = frameFogBlock();
    // The fog's own picture, for the share each draw takes of the fog's shade (fog.glsl).
    setFogPicture(m_transparentFog, m_fogPicture && m_shaftsFog);
    glActiveTexture(GL_TEXTURE0 + kFogShadeUnit);
    glBindTexture(GL_TEXTURE_2D, m_fogPicture && m_shaftsFog ? textureId(m_shaftsFog.get()) : 0);
    glBindSampler(kFogShadeUnit, 0);
    glActiveTexture(GL_TEXTURE0);

    glBindFramebuffer(GL_FRAMEBUFFER, m_targets.hdrFbo());
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_TEXTURE_2D, 0, 0);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_DEPTH_STENCIL_ATTACHMENT, GL_TEXTURE_2D, m_targets.depthId(), 0);
    glDrawBuffer(GL_COLOR_ATTACHMENT0);
    glViewport(0, 0, m_width, m_height);
    glEnable(GL_DEPTH_TEST);
    glDepthFunc(GL_GREATER);
    glDepthMask(GL_FALSE);
    glEnable(GL_BLEND);
    glDisable(GL_CULL_FACE);
    // Lighting left the scene depth bound on a sampler. Sampling a texture that
    // is also the depth attachment makes the draw undefined.
    for (int unit = 0; unit < 4; ++unit)
    {
        glActiveTexture(GL_TEXTURE0 + unit);
        glBindTexture(GL_TEXTURE_2D, 0);
    }

    // Emissive overlays draw first. Alpha and Multiply then sort far to near
    // inside the slots they already occupy. Additive and opaque keep their slots, but
    // for an additive draw tagged sorted, which sorts with them (TransparentSort.h).
    partitionEmissiveFirst(m_transparentDraws);
    sortTransparentByDistance(m_transparentDraws, [this](const TransparentDraw& draw) {
        const vector3 from = vector3{draw.world.m[12], draw.world.m[13], draw.world.m[14]} - m_cameraPos;
        return from.lengthSquared();
    });
    sortSpriteOrder(m_transparentDraws);

    auto isDistortion = [](const std::string& shader) {
        return shader == "particle_distortion" || shader == "particle_distortion_additive";
    };
    auto samplesScene = [](const std::string& shader) {
        return shader == "particle_distortion" || shader == "particle_distortion_additive" || shader == "water";
    };
    bool sceneReady = false;
    for (const TransparentDraw& draw : m_transparentDraws)
    {
        if (samplesScene(draw.shader))
        {
            sceneReady = copySceneForDistortion();
            break;
        }
    }

    const bool halfReady = drawHalfRes();
    glBindFramebuffer(GL_FRAMEBUFFER, m_targets.hdrFbo());
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_TEXTURE_2D, 0, 0);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_DEPTH_STENCIL_ATTACHMENT, GL_TEXTURE_2D, m_targets.depthId(), 0);
    glDrawBuffer(GL_COLOR_ATTACHMENT0);
    glViewport(0, 0, m_width, m_height);
    glEnable(GL_DEPTH_TEST);
    glDepthFunc(GL_GREATER);
    glDepthMask(GL_FALSE);
    glEnable(GL_BLEND);
    glDisable(GL_CULL_FACE);
    glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
    if (halfReady)
    {
        const OpenGLLinkedProgram* composite = m_programs->get("half_composite");
        if (composite)
        {
            glDisable(GL_DEPTH_TEST);
            glBlendFunc(GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
            composite->bind();
            glActiveTexture(GL_TEXTURE0);
            glBindTexture(GL_TEXTURE_2D, m_targets.halfColorId());
            composite->setUniform("uHalf", 0);
            glBindVertexArray(m_fullscreenVao);
            glDrawArrays(GL_TRIANGLES, 0, 3);
            glBindVertexArray(0);
            recordPassDraw();
        }
    }
    // The composite turns the test off. Full-res particles still depth-test.
    glEnable(GL_DEPTH_TEST);

    auto drawOne = [&](const TransparentDraw& draw) {
        if (!draw.mesh)
        {
            return;
        }
        const char* shaderName = draw.shader.empty() ? "transparent" : draw.shader.c_str();
        const OpenGLLinkedProgram* program = m_programs->get(shaderName);
        if (!program && !draw.shader.empty())
        {
            if (draw.shader == "dissolve_edge" || draw.shader == "highlight" || draw.shader == "particle_multiply" ||
                draw.shader == "water" || draw.shader == "sprite_fx" || draw.shader == "ghost" ||
                draw.shader == "outline_hull")
            {
                return;
            }
            program = m_programs->get("transparent");
        }
        if (!program)
        {
            return;
        }
        const OpenGLGpuMesh* gpu = m_meshes ? m_meshes->get(*draw.mesh) : nullptr;
        if (!gpu || gpu->vao == 0)
        {
            return;
        }
        Texture* sprite = draw.texture ? draw.texture : m_transparentSprite.get();
        if (!sprite)
        {
            sprite = m_white.get();
        }
        glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
        // A draw that takes away leaves the equation changed for the one after it.
        glBlendEquation(GL_FUNC_ADD);
        if (draw.opaque)
        {
            glDisable(GL_BLEND);
            glDepthMask(GL_TRUE);
        }
        else
        {
            glEnable(GL_BLEND);
            glDepthMask(GL_FALSE);
            if (draw.blend == TransparentBlend::Emissive)
            {
                // Same-surface overlay: LEQUAL + back-cull (emissive only).
                glEnable(GL_CULL_FACE);
                glDepthFunc(GL_GEQUAL);
                glBlendFunc(GL_ONE, GL_ONE);
            }
            else if (draw.blend == TransparentBlend::Additive)
            {
                // Master particle/sprite Additive: NONE cull + LESS.
                glDisable(GL_CULL_FACE);
                glDepthFunc(GL_GREATER);
                glBlendFunc(GL_ONE, GL_ONE);
            }
            else if (draw.shader == "water")
            {
                glEnable(GL_CULL_FACE);
                glCullFace(GL_BACK);
                glDepthFunc(GL_GREATER);
                glBlendFunc(GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
                glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_FALSE);
            }
            else if (draw.shader == "outline_hull")
            {
                // The ink line: the back faces of the mesh, pushed out past its silhouette.
                // Where they are behind its front faces the depth test drops them. It is
                // opaque, and writes its depth: the depth of field and the temporal
                // resolve then find it at its mesh's distance, not at what is behind it.
                glEnable(GL_CULL_FACE);
                glCullFace(GL_FRONT);
                glDepthFunc(GL_GREATER);
                glDepthMask(GL_TRUE);
                glBlendFunc(GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
            }
            else if (draw.blend == TransparentBlend::Multiply)
            {
                // dst.rgb *= factor. HDR alpha stays the lighting luminance.
                glDisable(GL_CULL_FACE);
                glDepthFunc(GL_GREATER);
                glBlendFunc(GL_ZERO, GL_SRC_COLOR);
                glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_FALSE);
            }
            else if (draw.blend == TransparentBlend::Subtract)
            {
                // dst.rgb -= src.rgb. HDR alpha stays the lighting luminance.
                glDisable(GL_CULL_FACE);
                glDepthFunc(GL_GREATER);
                glBlendEquation(GL_FUNC_REVERSE_SUBTRACT);
                glBlendFunc(GL_ONE, GL_ONE);
                glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_FALSE);
            }
            else
            {
                glDisable(GL_CULL_FACE);
                glDepthFunc(GL_GREATER);
                glBlendFunc(GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
            }
        }
        program->bind();
        bindSkin(draw.skinOffset);
        program->setUniform("uMVP", m_rasterViewProj * draw.world);
        program->setUniform4fv("uColor", draw.color, 1);
        // The scene's fog (fog.glsl): where the draw is, the frame's block, and how it blends.
        program->setUniform("uModel", draw.world);
        program->setUniform4fv("uFog", &m_transparentFog.v[0][0], kFogBlockVectors);
        program->setUniform("uFogBlend", fogBlendCode(draw.opaque, draw.blend, draw.shader.c_str()));
        program->setUniform("uFogShade", kFogShadeUnit);
        program->setUniform("uDissolve", draw.dissolve);
        program->setUniform("uDissolveStyle", draw.dissolveStyle);
        {
            float sweepMinY = 0.f;
            float sweepHeight = 1.f;
            if (draw.mesh)
            {
                dissolveSweepBounds(draw.mesh->bounds(), sweepMinY, sweepHeight);
            }
            program->setUniform("uSweepMinY", sweepMinY);
            program->setUniform("uSweepHeight", sweepHeight);
        }
        if (draw.shader == "fresnel" || draw.shader == "highlight" || draw.shader == "water" ||
            draw.shader == "ghost")
        {
            program->setUniform("uModel", draw.world);
            program->setUniform("uCamera", m_cameraPos);
        }
        if (draw.shader == "water")
        {
            program->setUniform("uTime", time());
        }
        if (draw.shader == "outline_hull")
        {
            // The shape of the target: the line is as wide across as it is up and down.
            program->setUniform2f(
                "uInvResolution",
                m_width > 0 ? 1.f / static_cast<float>(m_width) : 0.f,
                m_height > 0 ? 1.f / static_cast<float>(m_height) : 0.f);
            program->setUniform("uFocal", m_projection.m[5]);
        }
        if (draw.shader == "sprite_fx")
        {
            program->setUniform4fv("uFxColor", draw.fx.color, 1);
            program->setUniform4fv("uFx0", draw.fx.op[0], 1);
            program->setUniform4fv("uFx1", draw.fx.op[1], 1);
            program->setUniform4fv("uFx2", draw.fx.op[2], 1);
            program->setUniform("uTime", time());
            const float multiply =
                (!draw.opaque && draw.blend == TransparentBlend::Multiply) ? 1.f : 0.f;
            program->setUniform("uFxMultiply", multiply);
        }
        glActiveTexture(GL_TEXTURE0);
        glBindTexture(GL_TEXTURE_2D, textureId(sprite));
        program->setUniform("uAlbedo", 0);
        if (draw.shader == "particle")
        {
            // The second texture of a card (particle.frag). Set for every card: a program
            // keeps the last draw's uniforms.
            const float none[4] = {0.f, 0.f, 0.f, 0.f};
            program->setUniform4fv("uFx0", draw.second ? draw.fx.op[0] : none, 1);
            program->setUniform4fv("uFx1", draw.fx.op[1], 1);
            if (draw.second)
            {
                glActiveTexture(GL_TEXTURE3);
                glBindTexture(GL_TEXTURE_2D, textureId(draw.second));
                program->setUniform("uSecond", 3);
            }
        }
        if (draw.dissolve > 0.f && draw.shader == "particle")
        {
            // Soft particles (particle.frag): a card's dissolve amount is its fade
            // distance, and it reads the scene's depth to know how near the scene is.
            glActiveTexture(GL_TEXTURE2);
            glBindTexture(GL_TEXTURE_2D, m_targets.depthSampleId());
            program->setUniform("uSceneDepth", 2);
            program->setUniform("uInvViewProj", m_invViewProj);
        }
        if (samplesScene(draw.shader))
        {
            glActiveTexture(GL_TEXTURE1);
            glBindTexture(GL_TEXTURE_2D, sceneReady ? textureId(m_sceneGrab.get()) : 0);
            program->setUniform("uScene", 1);
            float invX = 0.f;
            float invY = 0.f;
            if (sceneReady && m_sceneGrab && m_sceneGrab->width() > 0 && m_sceneGrab->height() > 0)
            {
                invX = 1.f / static_cast<float>(m_sceneGrab->width());
                invY = 1.f / static_cast<float>(m_sceneGrab->height());
            }
            program->setUniform2f("uInvResolution", invX, invY);
        }
        glBindVertexArray(gpu->vao);
        glDrawElements(
            GL_TRIANGLES,
            static_cast<GLsizei>(draw.indexCount),
            GL_UNSIGNED_INT,
            reinterpret_cast<const void*>(static_cast<std::uintptr_t>(draw.indexOffset) * sizeof(std::uint32_t)));
        glBindVertexArray(0);
        if (draw.shader == "outline_hull")
        {
            // The other passes that cull expect back faces to be the ones dropped.
            glCullFace(GL_BACK);
        }
        recordIndexedDraw(
            draw.opaque ? m_frameStats.drawsOpaque : m_frameStats.drawsTransparent,
            draw.indexCount);
    };

    for (const TransparentDraw& draw : m_transparentDraws)
    {
        if (draw.halfConsumed)
        {
            continue;
        }
        drawOne(draw);
    }

    glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
    glBlendEquation(GL_FUNC_ADD);
    glDepthMask(GL_TRUE);
    glDepthFunc(GL_GEQUAL);
    glDisable(GL_BLEND);
    glEnable(GL_CULL_FACE);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_DEPTH_STENCIL_ATTACHMENT, GL_TEXTURE_2D, 0, 0);
    // The passes after this one (the depth of field, the temporal resolve) sample the copy
    // copyDepthForLighting made before the lighting. The ink line wrote its depth since:
    // copy again, so they find the line at its mesh's distance.
    const bool inkLine = std::any_of(m_transparentDraws.begin(), m_transparentDraws.end(), [](const TransparentDraw& draw) {
        return !draw.halfConsumed && draw.shader == "outline_hull";
    });
    if (inkLine)
    {
        GLint drawFbo = 0;
        glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING, &drawFbo);
        copyDepthForLighting();
        glBindFramebuffer(GL_FRAMEBUFFER, static_cast<GLuint>(drawFbo));
    }
    // Over the line's depth, now written.
    drawHullMotion();
}

void OpenGLRenderSystem::drawHullMotion()
{
    if (m_hullMotion.empty())
    {
        return;
    }
    const OpenGLLinkedProgram* program = m_programs ? m_programs->get("motion_hull") : nullptr;
    if (!program || !m_meshes || !m_targets.motionReady() || m_targets.motionFbo() == 0)
    {
        static bool logged = false;
        if (!logged && !program)
        {
            logged = true;
            logError("Ink line motion is missing; a moving line stays on the current frame under TAA");
        }
        m_hullMotion.clear();
        return;
    }

    GLint drawFbo = 0;
    glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING, &drawFbo);
    glBindFramebuffer(GL_FRAMEBUFFER, m_targets.motionFbo());
    glDrawBuffer(GL_COLOR_ATTACHMENT0);
    glViewport(0, 0, m_width, m_height);
    glDisable(GL_BLEND);
    glEnable(GL_DEPTH_TEST);
    // Nearer or equal: motion_hull.vert pulls the hull a little nearer than the line drew.
    glDepthFunc(GL_GEQUAL);
    glDepthMask(GL_FALSE);
    glEnable(GL_CULL_FACE);
    glCullFace(GL_FRONT);
    program->bind();
    program->setUniform2f(
        "uInvResolution",
        m_width > 0 ? 1.f / static_cast<float>(m_width) : 0.f,
        m_height > 0 ? 1.f / static_cast<float>(m_height) : 0.f);
    program->setUniform("uFocal", m_projection.m[5]);
    for (const TransparentDraw& draw : m_transparentDraws)
    {
        if (!draw.motionObject || !draw.mesh || draw.shader != "outline_hull")
        {
            continue;
        }
        const auto found = m_hullMotion.find(MotionKey{draw.motionObject, draw.motionSlot});
        const OpenGLGpuMesh* gpu = found != m_hullMotion.end() ? m_meshes->get(*draw.mesh) : nullptr;
        if (!gpu || gpu->vao == 0)
        {
            continue;
        }
        const HullMotion& motion = found->second;
        const GLboolean blur = motion.moved ? GL_TRUE : GL_FALSE;
        glColorMask(GL_TRUE, GL_TRUE, blur, blur);
        program->setUniform("uMVP", m_rasterViewProj * draw.world);
        program->setUniform("uPrevMVP", motion.prevMvp);
        program->setUniform("uWidth", draw.color[3]);
        program->setUniform("uDissolve", draw.dissolve);
        program->setUniform("uDissolveStyle", draw.dissolveStyle);
        float sweepMinY = 0.f;
        float sweepHeight = 1.f;
        dissolveSweepBounds(draw.mesh->bounds(), sweepMinY, sweepHeight);
        program->setUniform("uSweepMinY", sweepMinY);
        program->setUniform("uSweepHeight", sweepHeight);
        bindSkin(draw.skinOffset);
        bindPrevSkin(motion.prevSkinOffset);
        glBindVertexArray(gpu->vao);
        glDrawElements(
            GL_TRIANGLES,
            static_cast<GLsizei>(draw.indexCount),
            GL_UNSIGNED_INT,
            reinterpret_cast<const void*>(static_cast<std::uintptr_t>(draw.indexOffset) * sizeof(std::uint32_t)));
    }
    glBindVertexArray(0);
    m_hullMotion.clear();
    glCullFace(GL_BACK);
    glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
    glDepthMask(GL_TRUE);
    glBindFramebuffer(GL_FRAMEBUFFER, static_cast<GLuint>(drawFbo));
}

bool OpenGLRenderSystem::drawShadowMask()
{
    const OpenGLLinkedProgram* program = m_programs ? m_programs->get("shadow_mask") : nullptr;
    if (!program || m_targets.shadowMaskFbo() == 0 || m_shadowMaskIndex < 0)
    {
        return false;
    }

    glBindFramebuffer(GL_FRAMEBUFFER, m_targets.shadowMaskFbo());
    glDrawBuffer(GL_COLOR_ATTACHMENT0);
    glViewport(0, 0, m_width, m_height);
    glDisable(GL_DEPTH_TEST);
    glDisable(GL_BLEND);
    program->bind();
    glActiveTexture(GL_TEXTURE2);
    glBindTexture(GL_TEXTURE_2D, m_targets.depthSampleId());
    program->setUniform("uDepth", 2);
    glActiveTexture(GL_TEXTURE1);
    glBindTexture(GL_TEXTURE_2D, m_targets.normalId());
    program->setUniform("uNormal", 1);
    glActiveTexture(GL_TEXTURE3);
    glBindTexture(GL_TEXTURE_2D, m_targets.shadowAtlasId());
    program->setUniform("uShadowAtlas", 3);
    // The atlas once more, as plain depth, for the search of the sun's occluders. The
    // sampler object is what turns the compare off on this unit.
    glActiveTexture(GL_TEXTURE4);
    glBindTexture(GL_TEXTURE_2D, m_targets.shadowAtlasId());
    glBindSampler(4, m_targets.shadowDepthSamplerId());
    program->setUniform("uShadowAtlasDepth", 4);
    program->setUniform("uInvViewProj", m_invViewProj);
    program->setUniform("uShadowMaskIndex", m_shadowMaskIndex);
    bindLightBlock();
    glBindVertexArray(m_fullscreenVao);
    glDrawArrays(GL_TRIANGLES, 0, 3);
    glBindVertexArray(0);
    glBindSampler(4, 0);
    glBindTexture(GL_TEXTURE_2D, 0);
    recordPassDraw();
    return true;
}

void OpenGLRenderSystem::drawShadowPass()
{
    const OpenGLLinkedProgram* projected = m_programs ? m_programs->get("shadow") : nullptr;
    const OpenGLLinkedProgram* pointProgram = m_programs ? m_programs->get("shadow_point") : nullptr;
    const OpenGLLinkedProgram* cutoutProgram = m_programs ? m_programs->get("shadow_cutout") : nullptr;
    if (!projected || !m_meshes || m_targets.shadowFbo() == 0)
    {
        return;
    }

    for (int i = 0; i < kShadowAtlasMaps; ++i)
    {
        m_shadowMatrix[i] = Matrix4::identity();
        m_shadowTile[i][0] = m_shadowTile[i][1] = m_shadowTile[i][2] = m_shadowTile[i][3] = 0.f;
    }
    // Every map of the frame gets its tile of the atlas. A map that keeps the tile it had
    // may also keep what is drawn in it, unless the image was made again.
    m_shadowAtlas.assign(m_lights, m_shadowSlot, m_lightCount);
    if (m_targets.shadowAtlasGeneration() != m_shadowAtlasGeneration)
    {
        m_shadowAtlasGeneration = m_targets.shadowAtlasGeneration();
        m_shadowAtlas.invalidate();
    }

    ++m_shadowFrame;
    shadowCasterKeys(m_shadowDraws, m_shadowCasterKeys);
    // The state of the pass is set when the first map is drawn. A frame whose maps all
    // hold what they had touches none of it, and asks the driver nothing.
    bool passBegun = false;
    GLboolean shadowScissorWas = GL_FALSE;
    GLboolean shadowCullWas = GL_FALSE;
    const auto beginPass = [&]() {
        passBegun = true;
        glBindFramebuffer(GL_FRAMEBUFFER, m_targets.shadowFbo());
        glDrawBuffer(GL_NONE);
        glReadBuffer(GL_NONE);
        shadowScissorWas = glIsEnabled(GL_SCISSOR_TEST);
        glEnable(GL_SCISSOR_TEST);
        glEnable(GL_DEPTH_TEST);
        // Shadow maps stay standard Z. The camera pass left greater-or-equal and a
        // clear value of 1, but set both again so a skipped camera clear cannot leak.
        glDepthFunc(GL_LESS);
        glClearDepth(1.0);
        // Same bias and no face cull as the Vulkan shadow pipelines.
        shadowCullWas = glIsEnabled(GL_CULL_FACE);
        glDisable(GL_CULL_FACE);
        glEnable(GL_POLYGON_OFFSET_FILL);
        glPolygonOffset(kShadowBiasSlope, kShadowBiasConstant);
        glEnable(GL_DEPTH_CLAMP);
    };

    for (int lightIndex = 0; lightIndex < m_lightCount && lightIndex < kMaxShadowLights; ++lightIndex)
    {
        const LightData& light = m_lights[lightIndex];
        if (!light.castShadows || light.shadowStrength <= 0.f)
        {
            continue;
        }
        const int slot = lightIndex < kMaxLights ? m_shadowSlot[lightIndex] : -1;
        if (slot < 0)
        {
            continue;
        }
        const int faces = shadowFaceCount(light.type);
        const bool point = light.type == LightType::Point;
        const OpenGLLinkedProgram* program = point ? pointProgram : projected;
        if (!program)
        {
            continue;
        }
        // Set with the first map of this light that is drawn.
        bool lightBound = false;
        for (int face = 0; face < faces; ++face)
        {
            // The sky occluder is read through its 256 m cascade only.
            if (light.skyOccluder && face != kDirectionalCascades - 1)
            {
                continue;
            }
            const int layer = shadowLayer(slot, face);
            const ShadowTile& tile = m_shadowAtlas.tile(slot, face);
            if (layer >= kShadowAtlasMaps || !tile.valid())
            {
                // The atlas had no room for this map: the shaders leave the light unshadowed.
                continue;
            }
            const Matrix4 viewProj = shadowViewProjection(
                light, face, shadowFocus(light, face, m_cameraPos, m_view), tile.size, kShadowAtlasCubeFovDegrees);
            const Frustum faceFrustum = extractFrustum(viewProj);
            m_shadowMatrix[layer] = viewProj;
            shadowTileRect(tile, m_shadowAtlas.layout(), m_shadowTile[layer]);

            // What this map is drawn from: its matrix, and every caster that reaches it.
            // A tile that already holds exactly that is left as it is.
            std::uint64_t viewKey = shadowHash(kShadowHashSeed, viewProj.m, sizeof(viewProj.m));
            if (point)
            {
                const float farPlane = shadowFarPlane(light);
                viewKey = shadowHash(viewKey, &farPlane, sizeof(farPlane));
            }
            std::uint64_t contentKey = shadowContentKey(viewKey, faceFrustum, m_shadowDraws, m_shadowCasterKeys);
            for (const InstancedDraw& caster : m_instancedCasters)
            {
                // Instanced runs that cast: where each copy is only the GPU knows, so they
                // are taken to reach every map and to have moved since the last frame,
                // unless the run says it stands still (InstancedMeshDraw::stillKey).
                const std::uint64_t moved = caster.run.stillKey != 0 ? caster.run.stillKey : m_shadowFrame;
                contentKey = shadowHash(contentKey, &moved, sizeof(moved));
            }
            // The granular liquids that cast into this map (liquid_shadow.glsl): a heap is
            // never taken to stand still, so a map one reaches is drawn again.
            m_liquidShadows.clear();
            const OpenGLLinkedProgram* heapProgram =
                point || !m_computeReady ? nullptr : m_programs->get("liquid_shadow");
            for (const LiquidSurfaceDraw& liquid : m_liquidDraws)
            {
                LiquidShadowCast cast;
                cast.cells = heapProgram && liquidCastsShadow(liquid) ? m_compute.buffer(liquid.cells) : 0;
                if (cast.cells != 0 &&
                    fillLiquidShadowBlock(
                        liquid, viewProj, light.type == LightType::Directional, tile.x, tile.y, tile.size, 1.f, cast.block, cast.rect))
                {
                    m_liquidShadows.push_back(cast);
                }
            }
            if (!m_liquidShadows.empty())
            {
                contentKey = shadowHash(contentKey, &m_shadowFrame, sizeof(m_shadowFrame));
            }
            if (m_shadowAtlas.holds(slot, face, contentKey))
            {
                continue;
            }
            // The 256 m cascade lets casters that moved wait: it is drawn again when its
            // texel snap moves, and otherwise every fourth frame.
            if (light.type == LightType::Directional && face == kDirectionalCascades - 1 &&
                !redrawFarCascade(true, m_shadowAtlas.holdsView(slot, face, viewKey), m_shadowFrame))
            {
                continue;
            }
            m_shadowAtlas.drawn(slot, face, contentKey, viewKey);

            if (!passBegun)
            {
                beginPass();
            }
            if (!lightBound)
            {
                lightBound = true;
                program->bind();
                if (point)
                {
                    program->setUniform("uLightPos", light.position);
                    program->setUniform("uFar", shadowFarPlane(light));
                }
            }
            glViewport(tile.x, tile.y, tile.size, tile.size);
            glScissor(tile.x, tile.y, tile.size, tile.size);
            glClear(GL_DEPTH_BUFFER_BIT);

            const OpenGLLinkedProgram* bound = nullptr;
            // Where a caster that is pushed back from this light casts from: a face by a few
            // millimetres, a caster with a push of its own by that much, whatever its size
            // (casterShadowWorld).
            const auto pushedWorld = [&light](const ShadowDraw& draw) {
                const vector3 casterCenter = (draw.bounds.min + draw.bounds.max) * 0.5f;
                return draw.push > 0.f
                           ? casterShadowWorld(
                                 light, draw.world, casterCenter, (draw.bounds.max - draw.bounds.min).length() * 0.5f, draw.push)
                           : faceShadowWorld(light, draw.world, casterCenter, kFaceShadowPush);
            };
            // The casters that go in together, through the batched form of the shader. A pushed
            // one too, with the world it casts with: the coarse form of every node of a
            // virtual mesh is then one draw a map, as the copies of a mesh are.
            const OpenGLLinkedProgram* batchProgram = m_programs->get(point ? "shadow_point@batched" : "shadow@batched");
            m_batchOrder.clear();
            for (std::size_t shadowIndex = 0; shadowIndex < m_shadowDraws.size(); ++shadowIndex)
            {
                const ShadowDraw& draw = m_shadowDraws[shadowIndex];
                if (!draw.mesh || !frustumContains(faceFrustum, draw.bounds))
                {
                    continue;
                }
                const OpenGLGpuMesh* gpu = m_meshes->get(*draw.mesh);
                if (!gpu || gpu->vao == 0)
                {
                    continue;
                }
                if (batchProgram && draw.skinOffset == 0 && draw.faceShade == 0.f &&
                    !(draw.cutout && !point && cutoutProgram != nullptr))
                {
                    m_batchOrder.push_back(static_cast<std::uint32_t>(shadowIndex));
                    continue;
                }
                // A masked face splits into its two draws through the clipped shader. A point
                // light has none: the first draw casts the whole range pushed, the second none.
                const bool faceClip = draw.faceShade != 0.f && !point && cutoutProgram != nullptr;
                if (draw.faceShade < 0.f && !faceClip)
                {
                    continue;
                }
                const bool pushed = draw.facePush && !(draw.faceShade > 0.f && faceClip);
                const Matrix4 world = pushed ? pushedWorld(draw) : draw.world;
                // The clipped shader: an alpha cutout, a masked face (FaceShade.h), or both.
                const bool clip = (draw.cutout || faceClip) && !point && cutoutProgram != nullptr;
                const OpenGLLinkedProgram* use = clip ? cutoutProgram : program;
                if (use != bound)
                {
                    use->bind();
                    bound = use;
                }
                if (clip)
                {
                    Texture* albedo = draw.albedo ? draw.albedo : m_white.get();
                    glActiveTexture(GL_TEXTURE0);
                    glBindTexture(GL_TEXTURE_2D, textureId(albedo));
                    use->setUniform("uAlbedo", 0);
                    // A face that is not a cutout keeps every texel: no alpha is below -1.
                    use->setUniform("uAlphaCutoff", draw.cutout ? draw.alphaCutoff : -1.f);
                    Texture* faceMask = draw.faceMask ? draw.faceMask : m_white.get();
                    glActiveTexture(GL_TEXTURE1);
                    glBindTexture(GL_TEXTURE_2D, textureId(faceMask));
                    glActiveTexture(GL_TEXTURE0);
                    use->setUniform("uFaceMask", 1);
                    use->setUniform("uFaceShade", faceClip ? draw.faceShade : 0.f);
                }
                use->setUniform("uMVP", clipMatrix(viewProj) * world);
                use->setUniform("uWorld", world);
                use->setUniform("uLodFade", draw.lodFade);
                use->setUniform("uLodInvert", draw.lodInvert);
                use->setUniform("uDissolve", draw.dissolve);
                use->setUniform("uDissolveStyle", draw.dissolveStyle);
                {
                    float sweepMinY = 0.f;
                    float sweepHeight = 1.f;
                    if (draw.mesh)
                    {
                        dissolveSweepBounds(draw.mesh->bounds(), sweepMinY, sweepHeight);
                    }
                    use->setUniform("uSweepMinY", sweepMinY);
                    use->setUniform("uSweepHeight", sweepHeight);
                }
                bindSkin(draw.skinOffset);
                glBindVertexArray(gpu->vao);
                glDrawElements(
                    GL_TRIANGLES,
                    static_cast<GLsizei>(draw.indexCount),
                    GL_UNSIGNED_INT,
                    reinterpret_cast<const void*>(
                        static_cast<std::uintptr_t>(draw.indexOffset) * sizeof(std::uint32_t)));
                recordIndexedDraw(m_frameStats.drawsShadow, draw.indexCount);
            }

            if (!m_batchOrder.empty())
            {
                const auto restOrder = [](const ShadowDraw& a, const ShadowDraw& b) {
                    if (a.indexOffset != b.indexOffset)
                    {
                        return a.indexOffset < b.indexOffset ? -1 : 1;
                    }
                    if (a.indexCount != b.indexCount)
                    {
                        return a.indexCount < b.indexCount ? -1 : 1;
                    }
                    const float left[4] = {a.lodFade, a.lodInvert, a.dissolve, a.dissolveStyle};
                    const float right[4] = {b.lodFade, b.lodInvert, b.dissolve, b.dissolveStyle};
                    return std::memcmp(left, right, sizeof(left));
                };
                std::sort(m_batchOrder.begin(), m_batchOrder.end(), [&](std::uint32_t ia, std::uint32_t ib) {
                    const ShadowDraw& a = m_shadowDraws[ia];
                    const ShadowDraw& b = m_shadowDraws[ib];
                    if (a.mesh != b.mesh)
                    {
                        return std::less<const Mesh*>()(a.mesh, b.mesh);
                    }
                    if (const int rest = restOrder(a, b))
                    {
                        return rest < 0;
                    }
                    return ia < ib;
                });
                const Matrix4 faceClip = clipMatrix(viewProj);
                m_batchRecords.resize(m_batchOrder.size());
                for (std::size_t i = 0; i < m_batchOrder.size(); ++i)
                {
                    const ShadowDraw& draw = m_shadowDraws[m_batchOrder[i]];
                    // None of these is a masked face, so one that is pushed is pushed whole.
                    const Matrix4 world = draw.facePush ? pushedWorld(draw) : draw.world;
                    const Matrix4 clip = faceClip * world;
                    std::memcpy(m_batchRecords[i].world, world.m, sizeof(m_batchRecords[i].world));
                    std::memcpy(m_batchRecords[i].clip, clip.m, sizeof(m_batchRecords[i].clip));
                }
                if (uploadBatchRecords())
                {
                    batchProgram->bind();
                    bound = nullptr;
                    if (point)
                    {
                        batchProgram->setUniform("uLightPos", light.position);
                        batchProgram->setUniform("uFar", shadowFarPlane(light));
                    }
                    batchProgram->setUniform("uBatchRecords", kBatchUnit);
                    bindSkin(0);
                    for (std::size_t i = 0; i < m_batchOrder.size();)
                    {
                        const ShadowDraw& draw = m_shadowDraws[m_batchOrder[i]];
                        std::size_t end = i + 1;
                        while (end < m_batchOrder.size())
                        {
                            const ShadowDraw& next = m_shadowDraws[m_batchOrder[end]];
                            if (next.mesh != draw.mesh || restOrder(draw, next) != 0)
                            {
                                break;
                            }
                            ++end;
                        }
                        const OpenGLGpuMesh* gpu = m_meshes->get(*draw.mesh);
                        if (gpu && gpu->vao != 0)
                        {
                            batchProgram->setUniform("uBatchBase", static_cast<int>(i));
                            batchProgram->setUniform("uLodFade", draw.lodFade);
                            batchProgram->setUniform("uLodInvert", draw.lodInvert);
                            batchProgram->setUniform("uDissolve", draw.dissolve);
                            batchProgram->setUniform("uDissolveStyle", draw.dissolveStyle);
                            float sweepMinY = 0.f;
                            float sweepHeight = 1.f;
                            dissolveSweepBounds(draw.mesh->bounds(), sweepMinY, sweepHeight);
                            batchProgram->setUniform("uSweepMinY", sweepMinY);
                            batchProgram->setUniform("uSweepHeight", sweepHeight);
                            glBindVertexArray(gpu->vao);
                            const GLsizei count = static_cast<GLsizei>(end - i);
                            glDrawElementsInstanced(
                                GL_TRIANGLES,
                                static_cast<GLsizei>(draw.indexCount),
                                GL_UNSIGNED_INT,
                                reinterpret_cast<const void*>(
                                    static_cast<std::uintptr_t>(draw.indexOffset) * sizeof(std::uint32_t)),
                                count);
                            recordIndexedDraw(m_frameStats.drawsShadow, draw.indexCount * static_cast<std::uint32_t>(count));
                        }
                        i = end;
                    }
                }
            }

            // The instanced runs, each in its one pose: the light's matrix here, the world
            // of each copy from its record. Solid, whatever the material.
            const OpenGLLinkedProgram* copies =
                m_instancedCasters.empty() ? nullptr : m_programs->get(point ? "shadow_point@instanced" : "shadow@instanced");
            if (copies)
            {
                copies->bind();
                bound = nullptr;
                if (point)
                {
                    copies->setUniform("uLightPos", light.position);
                    copies->setUniform("uFar", shadowFarPlane(light));
                }
                copies->setUniform("uInstanceViewProj", clipMatrix(viewProj));
                copies->setUniform("uLodFade", 0.f);
                copies->setUniform("uLodInvert", 0.f);
                copies->setUniform("uDissolve", 0.f);
                copies->setUniform("uDissolveStyle", 0.f);
                copies->setUniform("uSweepMinY", 0.f);
                copies->setUniform("uSweepHeight", 1.f);
                constexpr GLuint kWorld = static_cast<GLuint>(OpenGLProgram::kInstanceWorldLocation);
                for (const InstancedDraw& caster : m_instancedCasters)
                {
                    const OpenGLGpuMesh* gpu = m_meshes->get(*caster.mesh);
                    const GLuint instances = m_compute.buffer(caster.run.instances);
                    if (!gpu || gpu->vao == 0 || !instances)
                    {
                        continue;
                    }
                    bindSkin(caster.skinOffset);
                    glBindVertexArray(gpu->vao);
                    glBindBuffer(GL_ARRAY_BUFFER, instances);
                    const std::size_t first = static_cast<std::size_t>(caster.run.firstRecord) * sizeof(InstanceMatrices);
                    for (GLuint column = 0; column < 4; ++column)
                    {
                        glEnableVertexAttribArray(kWorld + column);
                        glVertexAttribPointer(
                            kWorld + column,
                            4,
                            GL_FLOAT,
                            GL_FALSE,
                            static_cast<GLsizei>(sizeof(InstanceMatrices)),
                            reinterpret_cast<const void*>(first + offsetof(InstanceMatrices, world) + column * 4 * sizeof(float)));
                        glVertexAttribDivisor(kWorld + column, 1);
                    }
                    if (caster.run.indirect != 0)
                    {
                        glBindBuffer(GL_DRAW_INDIRECT_BUFFER, m_compute.buffer(caster.run.indirect));
                        glDrawElementsIndirect(
                            GL_TRIANGLES, GL_UNSIGNED_INT, reinterpret_cast<const void*>(caster.run.indirectOffset));
                        glBindBuffer(GL_DRAW_INDIRECT_BUFFER, 0);
                    }
                    else
                    {
                        glDrawElementsInstanced(
                            GL_TRIANGLES,
                            static_cast<GLsizei>(caster.run.indexCount),
                            GL_UNSIGNED_INT,
                            reinterpret_cast<const void*>(static_cast<std::size_t>(caster.run.indexOffset) * sizeof(std::uint32_t)),
                            static_cast<GLsizei>(caster.run.count));
                    }
                    for (GLuint column = 0; column < 4; ++column)
                    {
                        glVertexAttribDivisor(kWorld + column, 0);
                        glDisableVertexAttribArray(kWorld + column);
                    }
                    glBindBuffer(GL_ARRAY_BUFFER, 0);
                    recordIndexedDraw(m_frameStats.drawsShadow, caster.run.indexCount);
                }
                bindSkin(0);
                // The next map's first caster binds its own program again; a point light's
                // values are still in it.
                lightBound = false;
            }

            // The heaps of sand, each through the pixels its box covers.
            if (!m_liquidShadows.empty())
            {
                if (m_liquidShadowBlock == 0)
                {
                    glGenBuffers(1, &m_liquidShadowBlock);
                    glBindBuffer(GL_UNIFORM_BUFFER, m_liquidShadowBlock);
                    glBufferData(GL_UNIFORM_BUFFER, sizeof(LiquidShadowBlock), nullptr, GL_DYNAMIC_DRAW);
                }
                heapProgram->bind();
                glBindVertexArray(m_fullscreenVao);
                for (const LiquidShadowCast& cast : m_liquidShadows)
                {
                    glBindBuffer(GL_UNIFORM_BUFFER, m_liquidShadowBlock);
                    glBufferSubData(GL_UNIFORM_BUFFER, 0, sizeof(cast.block), &cast.block);
                    glBindBufferBase(GL_UNIFORM_BUFFER, 0, m_liquidShadowBlock);
                    glBindBufferBase(GL_SHADER_STORAGE_BUFFER, 1, cast.cells);
                    glScissor(cast.rect.x, cast.rect.y, cast.rect.width, cast.rect.height);
                    glDrawArrays(GL_TRIANGLES, 0, 3);
                    recordPassDraw();
                }
                glBindBufferBase(GL_SHADER_STORAGE_BUFFER, 1, 0);
                glBindBuffer(GL_UNIFORM_BUFFER, 0);
                lightBound = false;
            }
        }
    }

    if (!passBegun)
    {
        return;
    }
    glBindVertexArray(0);
    glCullFace(GL_BACK);
    if (shadowCullWas)
    {
        glEnable(GL_CULL_FACE);
    }
    glDisable(GL_POLYGON_OFFSET_FILL);
    glDisable(GL_DEPTH_CLAMP);
    glDepthFunc(GL_GEQUAL);
    if (!shadowScissorWas)
    {
        glDisable(GL_SCISSOR_TEST);
    }
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    glDrawBuffer(GL_BACK);
}

void OpenGLRenderSystem::bindCompositeTarget()
{
    if (m_compositeToTexture)
    {
        glBindFramebuffer(GL_FRAMEBUFFER, m_targets.ldrFbo());
        glDrawBuffer(GL_COLOR_ATTACHMENT0);
    }
    else
    {
        glBindFramebuffer(GL_FRAMEBUFFER, 0);
        glDrawBuffer(GL_BACK);
    }
    glViewport(0, 0, m_outputWidth, m_outputHeight);
}

void OpenGLRenderSystem::setCompositeToTexture(bool enabled)
{
    m_compositeToTexture = enabled;
}

std::uint64_t OpenGLRenderSystem::compositeTextureHandle() const
{
    return m_compositeToTexture ? static_cast<std::uint64_t>(m_targets.ldrId()) : 0;
}

bool OpenGLRenderSystem::readCompositeImage(Image& out) const
{
    out = Image{};
    const GLuint texture = m_compositeToTexture ? m_targets.ldrId() : 0;
    if (texture == 0 || m_outputWidth <= 0 || m_outputHeight <= 0 || m_outputWidth > 8192 || m_outputHeight > 8192)
    {
        return false;
    }

    const int width = m_outputWidth;
    const int height = m_outputHeight;
    const std::size_t stride = static_cast<std::size_t>(width) * 4u;
    std::vector<std::uint8_t> stored(stride * static_cast<std::size_t>(height));

    GLint activeUnit = GL_TEXTURE0;
    glGetIntegerv(GL_ACTIVE_TEXTURE, &activeUnit);
    glActiveTexture(GL_TEXTURE0);
    GLint previous = 0;
    glGetIntegerv(GL_TEXTURE_BINDING_2D, &previous);
    GLint packAlignment = 4;
    glGetIntegerv(GL_PACK_ALIGNMENT, &packAlignment);
    for (int i = 0; i < 8; ++i)
    {
        if (glGetError() == GL_NO_ERROR)
        {
            break;
        }
    }
    glBindTexture(GL_TEXTURE_2D, texture);
    glPixelStorei(GL_PACK_ALIGNMENT, 1);
    // UNSIGNED_BYTE from GL_SRGB8_ALPHA8 is the stored encoding. The PNG is that
    // picture. Do not encode it again.
    glGetTexImage(GL_TEXTURE_2D, 0, GL_RGBA, GL_UNSIGNED_BYTE, stored.data());
    const GLenum readError = glGetError();
    glPixelStorei(GL_PACK_ALIGNMENT, packAlignment);
    glBindTexture(GL_TEXTURE_2D, static_cast<GLuint>(previous));
    glActiveTexture(static_cast<GLenum>(activeUnit));
    if (readError != GL_NO_ERROR)
    {
        return false;
    }

    out.width = width;
    out.height = height;
    out.format = PixelFormat::RGBA8Srgb;
    out.pixels.resize(stored.size());
    for (int y = 0; y < height; ++y)
    {
        const std::uint8_t* src = stored.data() + static_cast<std::size_t>(height - 1 - y) * stride;
        std::uint8_t* dst = out.pixels.data() + static_cast<std::size_t>(y) * stride;
        std::memcpy(dst, src, stride);
    }
    return true;
}

void OpenGLRenderSystem::setUiPassToTexture(bool enabled)
{
    m_uiPassToTexture = enabled;
}

void OpenGLRenderSystem::destroyUiPassTarget()
{
    if (m_uiPassFbo)
    {
        glDeleteFramebuffers(1, &m_uiPassFbo);
        m_uiPassFbo = 0;
    }
    if (m_uiPassTexture)
    {
        glDeleteTextures(1, &m_uiPassTexture);
        m_uiPassTexture = 0;
    }
    m_uiPassWidth = 0;
    m_uiPassHeight = 0;
}

void OpenGLRenderSystem::resizeUiPassTexture(int width, int height)
{
    if (width < 1)
    {
        width = 1;
    }
    if (height < 1)
    {
        height = 1;
    }
    if (m_uiPassFbo && m_uiPassTexture && m_uiPassWidth == width && m_uiPassHeight == height)
    {
        return;
    }

    destroyUiPassTarget();

    glGenTextures(1, &m_uiPassTexture);
    glBindTexture(GL_TEXTURE_2D, m_uiPassTexture);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, width, height, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glBindTexture(GL_TEXTURE_2D, 0);

    glGenFramebuffers(1, &m_uiPassFbo);
    glBindFramebuffer(GL_FRAMEBUFFER, m_uiPassFbo);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, m_uiPassTexture, 0);
    glDrawBuffer(GL_COLOR_ATTACHMENT0);
    const GLenum status = glCheckFramebufferStatus(GL_FRAMEBUFFER);
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    if (status != GL_FRAMEBUFFER_COMPLETE)
    {
        logError("UI pass FBO incomplete (0x%x)", status);
        destroyUiPassTarget();
        return;
    }

    m_uiPassWidth = width;
    m_uiPassHeight = height;
}

std::uint64_t OpenGLRenderSystem::uiPassTextureHandle() const
{
    return (m_uiPassToTexture && m_uiPassTexture != 0) ? static_cast<std::uint64_t>(m_uiPassTexture) : 0;
}

void OpenGLRenderSystem::destroyMeshPreview()
{
    if (m_previewProgram)
    {
        glDeleteProgram(m_previewProgram);
        m_previewProgram = 0;
    }
    m_previewMvp = -1;
    m_previewModel = -1;
    if (m_frameTargetFbo)
    {
        glDeleteFramebuffers(1, &m_frameTargetFbo);
        m_frameTargetFbo = 0;
    }
    if (m_frameResolveFbo)
    {
        glDeleteFramebuffers(1, &m_frameResolveFbo);
        glDeleteRenderbuffers(1, &m_frameResolveColor);
        m_frameResolveFbo = 0;
        m_frameResolveColor = 0;
        m_frameResolveWidth = 0;
        m_frameResolveHeight = 0;
    }
    if (m_previewFbo)
    {
        glDeleteFramebuffers(1, &m_previewFbo);
        m_previewFbo = 0;
    }
    if (m_previewColor)
    {
        glDeleteTextures(1, &m_previewColor);
        m_previewColor = 0;
    }
    if (m_previewDepth)
    {
        glDeleteRenderbuffers(1, &m_previewDepth);
        m_previewDepth = 0;
    }
}

bool OpenGLRenderSystem::createMeshPreviewProgram()
{
    if (m_previewProgram)
    {
        return true;
    }
    std::string skinning;
    const auto skinPath = executableDir() / "shaders" / "skinning.inc.glsl";
    if (!readTextFile(skinPath, skinning))
    {
        logError("Mesh preview shader missing %s", skinPath.string().c_str());
        return false;
    }
    const std::string vertexSource =
        "#version 330 core\n"
        "#define MH_SKIN_GLSL330 1\n" +
        skinning +
        "\nlayout(location = 0) in vec3 aPosition;\n"
        "layout(location = 2) in vec3 aNormal;\n"
        "uniform mat4 uMVP;\n"
        "uniform mat4 uModel;\n"
        "out vec3 vNormal;\n"
        "void main()\n"
        "{\n"
        "    vec3 position = aPosition;\n"
        "    vec3 normal = aNormal;\n"
        "    vec3 tangent = vec3(0.0);\n"
        "    mhApplySkin(position, normal, tangent);\n"
        "    vNormal = mat3(uModel) * normal;\n"
        "    gl_Position = uMVP * vec4(position, 1.0);\n"
        "}\n";
    const char* fragmentSrc = R"glsl(
        #version 330 core
        in vec3 vNormal;
        out vec4 outColor;
        void main()
        {
            vec3 n = normalize(vNormal);
            float key = max(dot(n, normalize(vec3(0.30, 0.85, 0.40))), 0.0);
            float fill = max(dot(n, normalize(vec3(-0.55, 0.15, -0.35))), 0.0);
            float shade = 0.22 + key * 0.70 + fill * 0.16;
            outColor = vec4(vec3(0.78, 0.66, 0.50) * shade, 1.0);
        }
    )glsl";

    const GLuint vertex = glCreateShader(GL_VERTEX_SHADER);
    const GLuint fragment = glCreateShader(GL_FRAGMENT_SHADER);
    const char* vertexSrc = vertexSource.c_str();
    glShaderSource(vertex, 1, &vertexSrc, nullptr);
    glShaderSource(fragment, 1, &fragmentSrc, nullptr);
    glCompileShader(vertex);
    glCompileShader(fragment);
    auto stageOk = [](GLuint shader, const char* stage) {
        GLint compiled = 0;
        glGetShaderiv(shader, GL_COMPILE_STATUS, &compiled);
        if (compiled)
        {
            return true;
        }
        char log[1024]{};
        glGetShaderInfoLog(shader, static_cast<GLsizei>(sizeof(log)), nullptr, log);
        logError("Mesh preview %s shader failed: %s", stage, log);
        return false;
    };
    const bool compiled = stageOk(vertex, "vertex") && stageOk(fragment, "fragment");
    const GLuint program = glCreateProgram();
    glAttachShader(program, vertex);
    glAttachShader(program, fragment);
    if (compiled)
    {
        glLinkProgram(program);
    }
    glDeleteShader(vertex);
    glDeleteShader(fragment);
    if (!compiled)
    {
        glDeleteProgram(program);
        return false;
    }

    GLint linked = 0;
    glGetProgramiv(program, GL_LINK_STATUS, &linked);
    if (!linked)
    {
        char log[512]{};
        glGetProgramInfoLog(program, static_cast<GLsizei>(sizeof(log)), nullptr, log);
        logError("Mesh preview shader failed: %s", log);
        glDeleteProgram(program);
        return false;
    }
    const GLuint skinBlock = glGetUniformBlockIndex(program, "SkinBones");
    if (skinBlock != GL_INVALID_INDEX)
    {
        glUniformBlockBinding(program, skinBlock, 0);
    }
    m_previewProgram = program;
    m_previewMvp = glGetUniformLocation(program, "uMVP");
    m_previewModel = glGetUniformLocation(program, "uModel");
    return true;
}

std::uint64_t OpenGLRenderSystem::ensureMeshPreviewTexture()
{
    constexpr int kSize = 320;
    if (m_previewFbo && m_previewColor && m_previewDepth)
    {
        return static_cast<std::uint64_t>(m_previewColor);
    }
    destroyMeshPreview();

    glGenTextures(1, &m_previewColor);
    glBindTexture(GL_TEXTURE_2D, m_previewColor);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, kSize, kSize, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glBindTexture(GL_TEXTURE_2D, 0);

    glGenRenderbuffers(1, &m_previewDepth);
    glBindRenderbuffer(GL_RENDERBUFFER, m_previewDepth);
    glRenderbufferStorage(GL_RENDERBUFFER, GL_DEPTH_COMPONENT24, kSize, kSize);
    glBindRenderbuffer(GL_RENDERBUFFER, 0);

    glGenFramebuffers(1, &m_previewFbo);
    const GLint previous = 0;
    GLint bound = 0;
    glGetIntegerv(GL_FRAMEBUFFER_BINDING, &bound);
    glBindFramebuffer(GL_FRAMEBUFFER, m_previewFbo);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, m_previewColor, 0);
    glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_RENDERBUFFER, m_previewDepth);
    glDrawBuffer(GL_COLOR_ATTACHMENT0);
    const GLenum status = glCheckFramebufferStatus(GL_FRAMEBUFFER);
    glBindFramebuffer(GL_FRAMEBUFFER, static_cast<GLuint>(bound));
    (void)previous;
    if (status != GL_FRAMEBUFFER_COMPLETE)
    {
        logError("Mesh preview FBO incomplete (0x%x)", status);
        destroyMeshPreview();
        return 0;
    }
    return static_cast<std::uint64_t>(m_previewColor);
}

void OpenGLRenderSystem::renderMeshPreview(
    const Mesh& mesh,
    const Matrix4& view,
    const Matrix4& projection,
    const Matrix4* skinPalette,
    std::uint32_t skinCount)
{
    drawMeshPreview(mesh, view, projection, skinPalette, skinCount, true);
}

void OpenGLRenderSystem::continueMeshPreview(
    const Mesh& mesh,
    const Matrix4& view,
    const Matrix4& projection,
    const Matrix4* skinPalette,
    std::uint32_t skinCount)
{
    drawMeshPreview(mesh, view, projection, skinPalette, skinCount, false);
}

void OpenGLRenderSystem::drawMeshPreview(
    const Mesh& mesh,
    const Matrix4& view,
    const Matrix4& projection,
    const Matrix4* skinPalette,
    std::uint32_t skinCount,
    bool clear)
{
    if (!ensureMeshPreviewTexture() || !createMeshPreviewProgram() || !m_meshes)
    {
        return;
    }

    GLint boundFbo = 0;
    GLint drawBuffer = 0;
    GLint program = 0;
    GLint vao = 0;
    GLint viewport[4] = {};
    GLfloat clearColor[4] = {};
    GLboolean depthMask = GL_TRUE;
    GLint depthFunc = GL_LESS;
    GLfloat depthClear = 1.f;
    const GLboolean depthTest = glIsEnabled(GL_DEPTH_TEST);
    const GLboolean cullFace = glIsEnabled(GL_CULL_FACE);
    const GLboolean blend = glIsEnabled(GL_BLEND);
    const GLboolean srgb = glIsEnabled(GL_FRAMEBUFFER_SRGB);
    glGetIntegerv(GL_FRAMEBUFFER_BINDING, &boundFbo);
    glGetIntegerv(GL_DRAW_BUFFER, &drawBuffer);
    glGetIntegerv(GL_CURRENT_PROGRAM, &program);
    glGetIntegerv(GL_VERTEX_ARRAY_BINDING, &vao);
    glGetIntegerv(GL_VIEWPORT, viewport);
    glGetFloatv(GL_COLOR_CLEAR_VALUE, clearColor);
    glGetBooleanv(GL_DEPTH_WRITEMASK, &depthMask);
    glGetIntegerv(GL_DEPTH_FUNC, &depthFunc);
    glGetFloatv(GL_DEPTH_CLEAR_VALUE, &depthClear);

    glBindFramebuffer(GL_FRAMEBUFFER, m_previewFbo);
    glDrawBuffer(GL_COLOR_ATTACHMENT0);
    glViewport(0, 0, 320, 320);
    glDisable(GL_BLEND);
    glDisable(GL_FRAMEBUFFER_SRGB);
    glEnable(GL_DEPTH_TEST);
    glDepthMask(GL_TRUE);
    // The preview projection is standard Z. The camera pass uses reverse-Z.
    glDepthFunc(GL_LESS);
    glClearDepth(1.0);
    glEnable(GL_CULL_FACE);
    glCullFace(GL_BACK);
    glClearColor(0.17f, 0.17f, 0.19f, 1.f);
    if (clear)
    {
        glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
    }

    const OpenGLGpuMesh* gpu = mesh.indexCount() > 0 ? m_meshes->get(mesh) : nullptr;
    if (gpu && gpu->vao)
    {
        const Matrix4 model = Matrix4::identity();
        const Matrix4 mvp = clipMatrix(projection) * view * model;
        glUseProgram(m_previewProgram);
        glUniformMatrix4fv(m_previewMvp, 1, GL_FALSE, mvp.m);
        glUniformMatrix4fv(m_previewModel, 1, GL_FALSE, model.m);
        bindSkin(uploadSkin(skinPalette, skinCount));
        glBindVertexArray(gpu->vao);
        glDrawElements(GL_TRIANGLES, gpu->indexCount, GL_UNSIGNED_INT, nullptr);
    }

    glBindVertexArray(static_cast<GLuint>(vao));
    glUseProgram(static_cast<GLuint>(program));
    glBindFramebuffer(GL_FRAMEBUFFER, static_cast<GLuint>(boundFbo));
    glDrawBuffer(static_cast<GLenum>(drawBuffer));
    glViewport(viewport[0], viewport[1], viewport[2], viewport[3]);
    glClearColor(clearColor[0], clearColor[1], clearColor[2], clearColor[3]);
    glDepthFunc(static_cast<GLenum>(depthFunc));
    glClearDepth(static_cast<double>(depthClear));
    glDepthMask(depthMask);
    if (depthTest)
    {
        glEnable(GL_DEPTH_TEST);
    }
    else
    {
        glDisable(GL_DEPTH_TEST);
    }
    if (cullFace)
    {
        glEnable(GL_CULL_FACE);
    }
    else
    {
        glDisable(GL_CULL_FACE);
    }
    if (blend)
    {
        glEnable(GL_BLEND);
    }
    else
    {
        glDisable(GL_BLEND);
    }
    if (srgb)
    {
        glEnable(GL_FRAMEBUFFER_SRGB);
    }
    else
    {
        glDisable(GL_FRAMEBUFFER_SRGB);
    }
}

void OpenGLRenderSystem::drawUiPass()
{
    // F1 policy: UI still composites after tonemap OR debug G-buffer fullscreen
    // unless Editor diverted the pass into the UI Preview texture.
    const OpenGLLinkedProgram* program = m_programs ? m_programs->get("ui") : nullptr;

    auto applyUiScissor = [](const UiDraw& draw) {
        if (draw.scissor && draw.scissorW > 0 && draw.scissorH > 0)
        {
            glEnable(GL_SCISSOR_TEST);
            glScissor(draw.scissorX, draw.scissorY, draw.scissorW, draw.scissorH);
        }
        else
        {
            glDisable(GL_SCISSOR_TEST);
        }
    };
    auto restoreUiScissor = []() {
        // Always restore full extent after UI DCs (scissor off == full viewport).
        glDisable(GL_SCISSOR_TEST);
    };

    if (m_uiPassToTexture)
    {
        if (!m_uiPassFbo || !m_uiPassTexture || m_uiPassWidth <= 0 || m_uiPassHeight <= 0)
        {
            m_uiDraws.clear();
            return;
        }

        glBindFramebuffer(GL_FRAMEBUFFER, m_uiPassFbo);
        glDrawBuffer(GL_COLOR_ATTACHMENT0);
        glViewport(0, 0, m_uiPassWidth, m_uiPassHeight);
        glDisable(GL_DEPTH_TEST);
        glDepthMask(GL_FALSE);
        glClearColor(0.08f, 0.08f, 0.1f, 1.f);
        glClear(GL_COLOR_BUFFER_BIT);
        glClearColor(0.12f, 0.12f, 0.14f, 1.f);

        if (program && !m_uiDraws.empty())
        {
            glEnable(GL_BLEND);
            glBlendFunc(GL_ONE, GL_ONE_MINUS_SRC_ALPHA); // Premultiplied: frag outputs rgb*a
            glDisable(GL_CULL_FACE);

            const float white[4]{1.f, 1.f, 1.f, 1.f};
            for (const UiDraw& draw : m_uiDraws)
            {
                if (!draw.mesh)
                {
                    continue;
                }
                const OpenGLGpuMesh* gpu = m_meshes ? m_meshes->get(*draw.mesh) : nullptr;
                if (!gpu || gpu->vao == 0)
                {
                    continue;
                }
                applyUiScissor(draw);
                Texture* sprite = draw.texture ? draw.texture : m_white.get();
                program->bind();
                program->setUniform("uMVP", clipMatrix(draw.canvasProj));
                program->setUniform4fv("uColor", white, 1);
                program->setUniform("uTime", time());
                program->setUniform4fv("uFxColor", draw.fx.color, 1);
                program->setUniform4fv("uFx0", draw.fx.op[0], 1);
                program->setUniform4fv("uFx1", draw.fx.op[1], 1);
                program->setUniform4fv("uFx2", draw.fx.op[2], 1);
                glActiveTexture(GL_TEXTURE0);
                glBindTexture(GL_TEXTURE_2D, textureId(sprite));
                program->setUniform("uAlbedo", 0);
                glBindVertexArray(gpu->vao);
                glDrawElements(
                    GL_TRIANGLES,
                    static_cast<GLsizei>(draw.mesh->indexCount()),
                    GL_UNSIGNED_INT,
                    nullptr);
                glBindVertexArray(0);
            recordIndexedDraw(m_frameStats.drawsUi, draw.mesh->indexCount());
            }
            restoreUiScissor();

            glDisable(GL_BLEND);
            glEnable(GL_CULL_FACE);
        }

        m_uiDraws.clear();
        glDepthMask(GL_TRUE);
        glEnable(GL_DEPTH_TEST);
        return;
    }

    if (m_uiDraws.empty())
    {
        return;
    }
    if (!program)
    {
        return;
    }

    bindCompositeTarget();
    glDisable(GL_DEPTH_TEST);
    glDepthMask(GL_FALSE);
    glEnable(GL_BLEND);
    glBlendFunc(GL_ONE, GL_ONE_MINUS_SRC_ALPHA); // Premultiplied: frag outputs rgb*a
    glDisable(GL_CULL_FACE);

    const float white[4]{1.f, 1.f, 1.f, 1.f};
    for (const UiDraw& draw : m_uiDraws)
    {
        if (!draw.mesh)
        {
            continue;
        }
        const OpenGLGpuMesh* gpu = m_meshes ? m_meshes->get(*draw.mesh) : nullptr;
        if (!gpu || gpu->vao == 0)
        {
            continue;
        }
        applyUiScissor(draw);
        Texture* sprite = draw.texture ? draw.texture : m_white.get();
        program->bind();
        program->setUniform("uMVP", clipMatrix(draw.canvasProj));
        program->setUniform4fv("uColor", white, 1);
        program->setUniform("uTime", time());
        program->setUniform4fv("uFxColor", draw.fx.color, 1);
        program->setUniform4fv("uFx0", draw.fx.op[0], 1);
        program->setUniform4fv("uFx1", draw.fx.op[1], 1);
        program->setUniform4fv("uFx2", draw.fx.op[2], 1);
        glActiveTexture(GL_TEXTURE0);
        glBindTexture(GL_TEXTURE_2D, textureId(sprite));
        program->setUniform("uAlbedo", 0);
        glBindVertexArray(gpu->vao);
        glDrawElements(
            GL_TRIANGLES,
            static_cast<GLsizei>(draw.mesh->indexCount()),
            GL_UNSIGNED_INT,
            nullptr);
        glBindVertexArray(0);
            recordIndexedDraw(m_frameStats.drawsUi, draw.mesh->indexCount());
    }
    restoreUiScissor();

    glDepthMask(GL_TRUE);
    glDisable(GL_BLEND);
    glEnable(GL_CULL_FACE);
    glEnable(GL_DEPTH_TEST);
}
void OpenGLRenderSystem::drawBloomPass()
{
    if (!m_targets.bloomReady() || !m_programs)
    {
        return;
    }

    const OpenGLLinkedProgram* prefilter = m_programs->get("bloom_prefilter");
    const OpenGLLinkedProgram* downsample = m_programs->get("bloom_downsample");
    const OpenGLLinkedProgram* upsample = m_programs->get("bloom_upsample");
    const OpenGLLinkedProgram* combine = m_programs->get("bloom_combine");
    if (!prefilter || !downsample || !upsample || !combine)
    {
        return;
    }

    glDisable(GL_DEPTH_TEST);
    glDisable(GL_BLEND);
    glDisable(GL_CULL_FACE);

    // Linear sample HDR for threshold (tonemap also benefits).
    glBindTexture(GL_TEXTURE_2D, m_targets.hdrId());
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glBindTexture(GL_TEXTURE_2D, 0);

    const int levels = m_targets.bloomLevels();
    const int hdrW = m_width > 0 ? m_width : 1;
    const int hdrH = m_height > 0 ? m_height : 1;

    // 1) Soft-threshold HDR -> mip0 (half-res).
    glBindFramebuffer(GL_FRAMEBUFFER, m_targets.bloomFbo(0));
    glViewport(0, 0, m_targets.bloomWidth(0), m_targets.bloomHeight(0));
    prefilter->bind();
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, m_targets.hdrId());
    prefilter->setUniform("uSource", 0);
    prefilter->setUniform("uTexelSize", vector3{1.f / static_cast<float>(hdrW), 1.f / static_cast<float>(hdrH), 0.f});
    const BloomSettings& bloomOpt = bloomSettings();
    prefilter->setUniform("uThreshold", bloomOpt.threshold);
    prefilter->setUniform("uKnee", bloomOpt.knee);
    prefilter->setUniform("uClamp", bloomOpt.clamp);
    glBindVertexArray(m_fullscreenVao);
    glDrawArrays(GL_TRIANGLES, 0, 3);
    recordPassDraw();

    // 2) Downsample mip0 -> mip4.
    for (int i = 1; i < levels; ++i)
    {
        const int src = i - 1;
        glBindFramebuffer(GL_FRAMEBUFFER, m_targets.bloomFbo(i));
        glViewport(0, 0, m_targets.bloomWidth(i), m_targets.bloomHeight(i));
        downsample->bind();
        glActiveTexture(GL_TEXTURE0);
        glBindTexture(GL_TEXTURE_2D, m_targets.bloomId(src));
        downsample->setUniform("uSource", 0);
        downsample->setUniform(
            "uTexelSize",
            vector3{
                1.f / static_cast<float>(m_targets.bloomWidth(src)),
                1.f / static_cast<float>(m_targets.bloomHeight(src)),
                0.f});
        glDrawArrays(GL_TRIANGLES, 0, 3);
    recordPassDraw();
    }

    // 3) Progressive tent upsample with additive blend into higher mips.
    glEnable(GL_BLEND);
    glBlendFunc(GL_ONE, GL_ONE);
    for (int i = levels - 2; i >= 0; --i)
    {
        const int src = i + 1;
        glBindFramebuffer(GL_FRAMEBUFFER, m_targets.bloomFbo(i));
        glViewport(0, 0, m_targets.bloomWidth(i), m_targets.bloomHeight(i));
        // Do not clear — keep downsample content; add upsampled lower level.
        upsample->bind();
        glActiveTexture(GL_TEXTURE0);
        glBindTexture(GL_TEXTURE_2D, m_targets.bloomId(src));
        upsample->setUniform("uSource", 0);
        upsample->setUniform(
            "uTexelSize",
            vector3{
                1.f / static_cast<float>(m_targets.bloomWidth(src)),
                1.f / static_cast<float>(m_targets.bloomHeight(src)),
                0.f});
        glDrawArrays(GL_TRIANGLES, 0, 3);
    recordPassDraw();
    }

    // 4) hdr += bloom * strength
    glBindFramebuffer(GL_FRAMEBUFFER, m_targets.hdrFbo());
    glViewport(0, 0, hdrW, hdrH);
    combine->bind();
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, m_targets.bloomId(0));
    combine->setUniform("uBloom", 0);
    combine->setUniform("uStrength", bloomOpt.strength);
    glDrawArrays(GL_TRIANGLES, 0, 3);
    recordPassDraw();

    glBindVertexArray(0);
    glBindTexture(GL_TEXTURE_2D, 0);
    glDisable(GL_BLEND);
    glEnable(GL_CULL_FACE);
    glEnable(GL_DEPTH_TEST);
    glClearColor(0.12f, 0.12f, 0.14f, 1.f);
}

void OpenGLRenderSystem::downsampleHalf()
{
    if (!m_programs || m_targets.halfSceneFbo() == 0 || m_targets.halfMinMaxFbo() == 0 ||
        m_targets.depthSampleId() == 0 || m_targets.hdrId() == 0)
    {
        return;
    }
    const OpenGLLinkedProgram* minmax = m_programs->get("half_minmax");
    const OpenGLLinkedProgram* scene = m_programs->get("half_scene");
    if (!minmax || !scene)
    {
        if (!m_halfLogged)
        {
            m_halfLogged = true;
            logError("Half-res downsample shaders are missing; the frame is unchanged");
        }
        return;
    }
    const int halfW = m_targets.halfWidth();
    const int halfH = m_targets.halfHeight();
    if (halfW <= 0 || halfH <= 0)
    {
        return;
    }

    const GLboolean blendWas = glIsEnabled(GL_BLEND);
    const GLboolean depthWas = glIsEnabled(GL_DEPTH_TEST);
    const GLboolean cullWas = glIsEnabled(GL_CULL_FACE);
    const GLboolean stencilWas = glIsEnabled(GL_STENCIL_TEST);
    GLboolean colorMask[4] = {GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE};
    glGetBooleanv(GL_COLOR_WRITEMASK, colorMask);

    glDisable(GL_STENCIL_TEST);
    glDisable(GL_DEPTH_TEST);
    glDisable(GL_BLEND);
    glDisable(GL_CULL_FACE);
    glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);

    auto downsample = [&](GLuint fbo, const OpenGLLinkedProgram* program, GLuint source, const char* samplerName) {
        glBindFramebuffer(GL_FRAMEBUFFER, fbo);
        glDrawBuffer(GL_COLOR_ATTACHMENT0);
        glViewport(0, 0, halfW, halfH);
        program->bind();
        glActiveTexture(GL_TEXTURE0);
        glBindTexture(GL_TEXTURE_2D, source);
        program->setUniform(samplerName, 0);
        glBindVertexArray(m_fullscreenVao);
        glDrawArrays(GL_TRIANGLES, 0, 3);
        recordPassDraw();
    };
    downsample(m_targets.halfMinMaxFbo(), minmax, m_targets.depthSampleId(), "uDepth");
    downsample(m_targets.halfSceneFbo(), scene, m_targets.hdrId(), "uHdr");
    glBindVertexArray(0);
    glBindTexture(GL_TEXTURE_2D, 0);

    glColorMask(colorMask[0], colorMask[1], colorMask[2], colorMask[3]);
    if (blendWas)
    {
        glEnable(GL_BLEND);
    }
    if (depthWas)
    {
        glEnable(GL_DEPTH_TEST);
    }
    if (cullWas)
    {
        glEnable(GL_CULL_FACE);
    }
    if (stencilWas)
    {
        glEnable(GL_STENCIL_TEST);
    }
}

void OpenGLRenderSystem::drawTonemap()
{
    downsampleHalf();
    const OpenGLLinkedProgram* program = m_programs ? m_programs->get("tonemap") : nullptr;
    if (!program)
    {
        return;
    }

    // Off: the tonemap writes the picture itself, the same way as when SMAA cannot run.
    const bool aaOff = antiAliasing() == AntiAliasing::Off;
    if (aaOff)
    {
        // The frame kept from before is not the one before the next anti-aliased frame.
        m_temporalValid = false;
    }
    const bool aaTarget = !aaOff && m_targets.aaFbo() != 0 && m_targets.aaId() != 0;
    const OpenGLLinkedProgram* smaa = (aaTarget && m_programs) ? m_programs->get("smaa") : nullptr;
    if (aaTarget && !smaa)
    {
        static bool logged = false;
        if (!logged)
        {
            logged = true;
            logError("SMAA shader is missing; edges stay aliased");
        }
    }
    const bool aa = aaTarget && smaa != nullptr;

    const GLboolean blendWas = glIsEnabled(GL_BLEND);
    glDisable(GL_BLEND);
    glDisable(GL_DEPTH_TEST);

    GLuint hdrSource = m_targets.hdrId();
    if (m_targets.motionReady())
    {
        const OpenGLLinkedProgram* blur = m_programs ? m_programs->get("motion_blur") : nullptr;
        if (blur && m_targets.blurReady())
        {
            const GLboolean stencilWas = glIsEnabled(GL_STENCIL_TEST);
            GLboolean colorMask[4] = {GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE};
            glGetBooleanv(GL_COLOR_WRITEMASK, colorMask);
            glDisable(GL_STENCIL_TEST);
            glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
            glBindFramebuffer(GL_FRAMEBUFFER, m_targets.blurFbo());
            glDrawBuffer(GL_COLOR_ATTACHMENT0);
            glViewport(0, 0, m_width, m_height);
            blur->bind();
            glActiveTexture(GL_TEXTURE0);
            glBindTexture(GL_TEXTURE_2D, m_targets.hdrId());
            blur->setUniform("uHdr", 0);
            glActiveTexture(GL_TEXTURE1);
            glBindTexture(GL_TEXTURE_2D, m_targets.motionId());
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
            blur->setUniform("uVelocity", 1);
            glBindVertexArray(m_fullscreenVao);
            glDrawArrays(GL_TRIANGLES, 0, 3);
            glBindVertexArray(0);
            recordPassDraw();
            glColorMask(colorMask[0], colorMask[1], colorMask[2], colorMask[3]);
            if (stencilWas)
            {
                glEnable(GL_STENCIL_TEST);
            }
            hdrSource = m_targets.blurId();
        }
        else
        {
            static bool logged = false;
            if (!logged)
            {
                logged = true;
                logError("Motion blur is missing; moving meshes stay sharp");
            }
        }
    }

    // The camera's depth of field, over the picture so far. A perspective camera only:
    // through an orthographic one everything is as far along the view as it looks.
    if (depthOfFieldEnabled() && depthOfField().maxBlur >= 0.5f && m_projection.m[11] != 0.f)
    {
        const OpenGLLinkedProgram* focus = m_programs ? m_programs->get("depth_of_field") : nullptr;
        if (focus && m_targets.dofReady() && m_height > 0 && m_width > 0)
        {
            const GLboolean stencilWas = glIsEnabled(GL_STENCIL_TEST);
            GLboolean colorMask[4] = {GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE};
            glGetBooleanv(GL_COLOR_WRITEMASK, colorMask);
            glDisable(GL_STENCIL_TEST);
            glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
            glBindFramebuffer(GL_FRAMEBUFFER, m_targets.dofFbo());
            glDrawBuffer(GL_COLOR_ATTACHMENT0);
            glViewport(0, 0, m_width, m_height);
            focus->bind();
            glActiveTexture(GL_TEXTURE0);
            glBindTexture(GL_TEXTURE_2D, hdrSource);
            focus->setUniform("uHdr", 0);
            glActiveTexture(GL_TEXTURE1);
            glBindTexture(GL_TEXTURE_2D, m_targets.depthSampleId());
            focus->setUniform("uDepth", 1);
            // The third row of a view matrix is the camera's backward axis in world space.
            vector3 forward{-m_view.m[2], -m_view.m[6], -m_view.m[10]};
            if (forward.lengthSquared() > 0.f)
            {
                forward = forward.normalized();
            }
            const DepthToDistance metres = depthToDistance(m_invViewProj, m_cameraPos, forward, false);
            focus->setUniform2f("uDepthToDistance", metres.scale, metres.offset);
            const DepthOfFieldSettings& lens = depthOfField();
            // The widest blur is given for a picture 1080 lines high.
            const float focusValues[4] = {
                lens.focusDistance,
                lens.focusRange,
                lens.blurRange,
                lens.maxBlur * static_cast<float>(m_height) / 1080.f};
            focus->setUniform4fv("uFocus", focusValues, 1);
            focus->setUniform("uFocusNear", lens.nearBlurRange);
            focus->setUniform2f("uInvResolution", 1.f / static_cast<float>(m_width), 1.f / static_cast<float>(m_height));
            glBindVertexArray(m_fullscreenVao);
            glDrawArrays(GL_TRIANGLES, 0, 3);
            glBindVertexArray(0);
            recordPassDraw();
            glColorMask(colorMask[0], colorMask[1], colorMask[2], colorMask[3]);
            if (stencilWas)
            {
                glEnable(GL_STENCIL_TEST);
            }
            hdrSource = m_targets.dofId();
        }
        else
        {
            static bool logged = false;
            if (!logged)
            {
                logged = true;
                logError("Depth of field is missing; the picture stays sharp");
            }
        }
    }

    if (aa)
    {
        glBindFramebuffer(GL_FRAMEBUFFER, m_targets.aaFbo());
        glDrawBuffer(GL_COLOR_ATTACHMENT0);
        glViewport(0, 0, m_width, m_height);
    }
    else
    {
        bindCompositeTarget();
    }

    program->bind();
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, hdrSource);
    program->setUniform("uHdr", 0);
    program->setUniform("uVignette", vignette());
    program->setUniform("uSheet", watercolorSheet(visualStyle() == VisualStyleId::WatercolorComic, watercolor(), time()));
    const GLuint exposure = m_tonemapExposureId != 0 ? m_tonemapExposureId : m_targets.exposureReadId();
    glActiveTexture(GL_TEXTURE1);
    glBindTexture(GL_TEXTURE_2D, exposure);
    program->setUniform("uExposure", 1);
    const bool graded = m_gradeLut && m_gradeLut->gpu();
    glActiveTexture(GL_TEXTURE2);
    glBindTexture(GL_TEXTURE_2D, graded ? textureId(m_gradeLut.get()) : textureId(m_white.get()));
    program->setUniform("uLut", 2);
    program->setUniform("uGrade", graded ? 1.f : 0.f);
    {
        // The scene's own table, over the engine's, crossed to its second one
        // (Render/SceneGrade.h). With only a second table the neutral strip is the first.
        const SceneGradeBind sceneGrade = sceneGradeBind(*this);
        Texture* first = sceneGrade.lut ? sceneGrade.lut : m_neutralGradeLut.get();
        glActiveTexture(GL_TEXTURE3);
        glBindTexture(GL_TEXTURE_2D, textureId(first ? first : m_white.get()));
        program->setUniform("uSceneLut", 3);
        program->setUniform("uSceneGrade", first ? sceneGrade.strength : 0.f);
        glActiveTexture(GL_TEXTURE4);
        glBindTexture(GL_TEXTURE_2D, textureId(sceneGrade.blendLut ? sceneGrade.blendLut : m_white.get()));
        program->setUniform("uSceneBlendLut", 4);
        program->setUniform("uSceneBlend", sceneGrade.blend);
        glActiveTexture(GL_TEXTURE0);
    }

    glBindVertexArray(m_fullscreenVao);
    glDrawArrays(GL_TRIANGLES, 0, 3);
    glBindVertexArray(0);
    recordPassDraw();

    // The jitter was decided in setViewProjection. A frame drawn with it has to be resolved
    // by drawTaa: SMAA would show the shake.
    const bool jittered = m_taaJitterNdc[0] != 0.f || m_taaJitterNdc[1] != 0.f;
    const bool taa = aa && taaActive() && drawTaa();
    if (taa != m_taaDrewLast && !m_hiddenFrame)
    {
        // The other resolve's history is a frame of a different kind.
        m_taaDrewLast = taa;
        if (!taa)
        {
            m_taaValid = false;
            m_temporalValid = false;
        }
    }
    if (aa && !taa && jittered)
    {
        m_temporalValid = false;
    }
    if (aa && !taa)
    {
        // UI draws next, on the composite, and must not go through SMAA or the resolve.
        const OpenGLLinkedProgram* temporal = m_programs ? m_programs->get("temporal") : nullptr;
        const int write = m_temporalWrite == 0 ? 0 : 1;
        // A frame that is not shown stays spatial: the history is the shown camera's.
        const bool useTemporal = temporal && m_targets.temporalReady() && m_targets.depthSampleId() != 0 &&
                                 m_targets.temporalFbo(write) != 0 && !m_hiddenFrame;
        if (!useTemporal && !m_hiddenFrame)
        {
            static bool logged = false;
            if (!logged)
            {
                logged = true;
                logError("Temporal resolve is missing; the frame stays spatial");
            }
        }
        if (useTemporal)
        {
            glBindFramebuffer(GL_FRAMEBUFFER, m_targets.temporalFbo(write));
            glDrawBuffer(GL_COLOR_ATTACHMENT0);
            glViewport(0, 0, m_width, m_height);
            glDisable(GL_BLEND);
            glDisable(GL_DEPTH_TEST);
            smaa->bind();
            glActiveTexture(GL_TEXTURE0);
            glBindTexture(GL_TEXTURE_2D, m_targets.aaId());
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
            smaa->setUniform("uColor", 0);
            glBindVertexArray(m_fullscreenVao);
            glDrawArrays(GL_TRIANGLES, 0, 3);
            glBindVertexArray(0);
            recordPassDraw();

            bindCompositeTarget();
            glDisable(GL_BLEND);
            glDisable(GL_DEPTH_TEST);
            temporal->bind();
            const GLuint currentId = m_targets.temporalId(write);
            const GLuint historyId = m_temporalValid ? m_targets.temporalId(1 - write) : currentId;
            glActiveTexture(GL_TEXTURE0);
            glBindTexture(GL_TEXTURE_2D, currentId);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
            temporal->setUniform("uCurrent", 0);
            glActiveTexture(GL_TEXTURE1);
            glBindTexture(GL_TEXTURE_2D, historyId);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
            temporal->setUniform("uHistory", 1);
            glActiveTexture(GL_TEXTURE2);
            glBindTexture(GL_TEXTURE_2D, m_targets.depthSampleId());
            temporal->setUniform("uDepth", 2);
            const bool velocity = m_targets.motionReady();
            glActiveTexture(GL_TEXTURE3);
            glBindTexture(GL_TEXTURE_2D, velocity ? m_targets.motionId() : currentId);
            if (velocity)
            {
                glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
                glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
            }
            temporal->setUniform("uVelocity", 3);
            temporal->setUniform("uInvViewProj", m_invViewProjPlain);
            temporal->setUniform("uPrevViewProj", m_temporalValid ? m_temporalPrev : Matrix4::identity());
            temporal->setUniform("uHistoryValid", m_temporalValid ? 1.f : 0.f);
            temporal->setUniform("uVelocityValid", velocity ? 1.f : 0.f);
            if (!velocity)
            {
                static bool logged = false;
                if (!logged)
                {
                    logged = true;
                    logError("Motion vectors are missing; moving edges stay on the current frame");
                }
            }
            glBindVertexArray(m_fullscreenVao);
            glDrawArrays(GL_TRIANGLES, 0, 3);
            glBindVertexArray(0);
            recordPassDraw();
            m_temporalPrev = m_viewProjPlain;
            m_temporalValid = true;
            m_temporalWrite = 1 - write;
        }
        else
        {
            bindCompositeTarget();
            glDisable(GL_BLEND);
            glDisable(GL_DEPTH_TEST);
            smaa->bind();
            glActiveTexture(GL_TEXTURE0);
            glBindTexture(GL_TEXTURE_2D, m_targets.aaId());
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
            smaa->setUniform("uColor", 0);
            glBindVertexArray(m_fullscreenVao);
            glDrawArrays(GL_TRIANGLES, 0, 3);
            glBindVertexArray(0);
            recordPassDraw();
        }
    }

    if (blendWas)
    {
        glEnable(GL_BLEND);
    }
    glEnable(GL_DEPTH_TEST);
}

// Temporal anti-aliasing: the tonemapped frame in the AA target and the history of the frames
// before it become the next history, and that is sharpened onto the composite. See
// taa_resolve.glsl. False when it could not run: the caller falls back to SMAA.
bool OpenGLRenderSystem::drawTaa()
{
    const OpenGLLinkedProgram* resolve = m_programs ? m_programs->get("taa_resolve") : nullptr;
    const OpenGLLinkedProgram* presentProgram = m_programs ? m_programs->get("taa_present") : nullptr;
    const bool targets = m_textureFactory && m_targets.depthSampleId() != 0 &&
                         m_targets.ensureTaaHistory(*m_textureFactory, m_outputWidth, m_outputHeight);
    if (!resolve || !presentProgram || !targets)
    {
        if (!m_taaBroken)
        {
            m_taaBroken = true;
            logError("Temporal anti-aliasing is missing; the frame stays on SMAA");
        }
        return false;
    }

    const int write = m_taaWrite == 0 ? 0 : 1;
    const GLuint historyId = m_targets.taaHistoryId(1 - write);
    const bool velocity = m_targets.motionReady();

    glDisable(GL_BLEND);
    glDisable(GL_DEPTH_TEST);
    glBindFramebuffer(GL_FRAMEBUFFER, m_targets.taaHistoryFbo(write));
    glDrawBuffer(GL_COLOR_ATTACHMENT0);
    glViewport(0, 0, m_outputWidth, m_outputHeight);
    resolve->bind();
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, m_targets.aaId());
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    resolve->setUniform("uCurrent", 0);
    glActiveTexture(GL_TEXTURE1);
    glBindTexture(GL_TEXTURE_2D, historyId);
    resolve->setUniform("uHistory", 1);
    glActiveTexture(GL_TEXTURE2);
    glBindTexture(GL_TEXTURE_2D, m_targets.depthSampleId());
    resolve->setUniform("uDepth", 2);
    glActiveTexture(GL_TEXTURE3);
    glBindTexture(GL_TEXTURE_2D, velocity ? m_targets.motionId() : m_targets.aaId());
    if (velocity)
    {
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    }
    resolve->setUniform("uVelocity", 3);
    // No jitter in either matrix: a still camera then reads each history texel in place.
    resolve->setUniform("uInvViewProj", m_invViewProjPlain);
    resolve->setUniform("uPrevViewProj", m_taaValid ? m_temporalPrev : m_viewProjPlain);
    // 2: the camera has not moved since the history was written. The resolve then reads
    // every pixel that has no motion of its own exactly in place.
    const bool cameraStill =
        m_taaValid && std::memcmp(m_temporalPrev.m, m_viewProjPlain.m, sizeof(m_viewProjPlain.m)) == 0;
    resolve->setUniform("uHistoryValid", m_taaValid ? (cameraStill ? 2.f : 1.f) : 0.f);
    resolve->setUniform("uVelocityValid", velocity ? 1.f : 0.f);
    // uv is half of normalised device space on both axes here.
    resolve->setUniform2f("uJitterUv", 0.5f * m_taaJitterNdc[0], 0.5f * m_taaJitterNdc[1]);
    glBindVertexArray(m_fullscreenVao);
    glDrawArrays(GL_TRIANGLES, 0, 3);
    glBindVertexArray(0);
    recordPassDraw();

    // UI draws next, on the composite, and never enters the history.
    bindCompositeTarget();
    glDisable(GL_BLEND);
    glDisable(GL_DEPTH_TEST);
    presentProgram->bind();
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, m_targets.taaHistoryId(write));
    presentProgram->setUniform("uColor", 0);
    glBindVertexArray(m_fullscreenVao);
    glDrawArrays(GL_TRIANGLES, 0, 3);
    glBindVertexArray(0);
    recordPassDraw();

    // m_temporalPrev and m_temporalValid also feed the motion pass of the next frame.
    m_temporalPrev = m_viewProjPlain;
    m_temporalValid = true;
    m_taaValid = true;
    m_taaWrite = 1 - write;
    return true;
}

void OpenGLRenderSystem::drawExposureMeter()
{
    m_tonemapExposureId = m_targets.exposureReadId();
    if (!m_targets.exposureReady() || m_targets.hdrId() == 0 || m_targets.depthSampleId() == 0)
    {
        return;
    }
    const OpenGLLinkedProgram* program = m_programs ? m_programs->get("exposure_meter") : nullptr;
    if (!program)
    {
        static bool logged = false;
        if (!logged)
        {
            logged = true;
            logError("Exposure meter shader is missing; exposure stays 1");
        }
        return;
    }

    const GLboolean scissor = glIsEnabled(GL_SCISSOR_TEST);
    if (scissor)
    {
        glDisable(GL_SCISSOR_TEST);
    }
    glBindFramebuffer(GL_FRAMEBUFFER, m_targets.exposureWriteFbo());
    glDrawBuffer(GL_COLOR_ATTACHMENT0);
    glViewport(0, 0, 3, 1);
    glDisable(GL_DEPTH_TEST);
    glDisable(GL_STENCIL_TEST);
    glDisable(GL_BLEND);
    glDisable(GL_CULL_FACE);
    glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
    glDepthMask(GL_FALSE);
    program->bind();
    program->setUniform("uMeter", visualStyle() == VisualStyleId::Disney ? 1.f : 0.f);
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, m_targets.hdrId());
    program->setUniform("uHdr", 0);
    glActiveTexture(GL_TEXTURE1);
    glBindTexture(GL_TEXTURE_2D, m_targets.depthSampleId());
    program->setUniform("uDepth", 1);
    glActiveTexture(GL_TEXTURE2);
    glBindTexture(GL_TEXTURE_2D, m_targets.exposureReadId());
    program->setUniform("uPrevious", 2);
    glBindVertexArray(m_fullscreenVao);
    glDrawArrays(GL_TRIANGLES, 0, 3);
    glBindVertexArray(0);
    recordPassDraw();
    m_tonemapExposureId = m_targets.flipExposure();
    glViewport(0, 0, m_width, m_height);
    glDepthMask(GL_TRUE);
    if (scissor)
    {
        glEnable(GL_SCISSOR_TEST);
    }
}

void OpenGLRenderSystem::drawDebugComposite()
{
    const OpenGLLinkedProgram* program = m_programs ? m_programs->get("gbuffer_debug") : nullptr;
    if (!program)
    {
        return;
    }

    bindCompositeTarget();
    glDisable(GL_DEPTH_TEST);

    program->bind();
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, m_targets.albedoId());
    program->setUniform("uAlbedo", 0);
    glActiveTexture(GL_TEXTURE1);
    glBindTexture(GL_TEXTURE_2D, m_targets.normalId());
    program->setUniform("uNormal", 1);
    glActiveTexture(GL_TEXTURE2);
    glBindTexture(GL_TEXTURE_2D, m_targets.depthSampleId());
    program->setUniform("uDepth", 2);

    glBindVertexArray(m_fullscreenVao);
    glDrawArrays(GL_TRIANGLES, 0, 3);
    glBindVertexArray(0);
    recordPassDraw();
    glEnable(GL_DEPTH_TEST);
}

void OpenGLRenderSystem::drawOutlineMask()
{
    m_outlineMasked = false;
    if (m_outlineDraws.empty() || m_width <= 0 || m_height <= 0 || !m_targets.outlineReady())
    {
        m_outlineDraws.clear();
        return;
    }
    const OpenGLLinkedProgram* mask = m_programs ? m_programs->get("outline_mask") : nullptr;
    if (!mask || !m_meshes)
    {
        static bool logged = false;
        if (!logged)
        {
            logged = true;
            logError("Selection outline is missing");
        }
        m_outlineDraws.clear();
        return;
    }

    const GLboolean scissor = glIsEnabled(GL_SCISSOR_TEST);
    const GLboolean blend = glIsEnabled(GL_BLEND);
    const GLboolean stencil = glIsEnabled(GL_STENCIL_TEST);
    const GLboolean depthTest = glIsEnabled(GL_DEPTH_TEST);
    const GLboolean cull = glIsEnabled(GL_CULL_FACE);
    GLint cullFace = GL_BACK;
    glGetIntegerv(GL_CULL_FACE_MODE, &cullFace);
    GLint depthFunc = GL_GEQUAL;
    glGetIntegerv(GL_DEPTH_FUNC, &depthFunc);
    GLboolean depthMask = GL_TRUE;
    glGetBooleanv(GL_DEPTH_WRITEMASK, &depthMask);
    GLfloat clearColor[4] = {0.f, 0.f, 0.f, 0.f};
    glGetFloatv(GL_COLOR_CLEAR_VALUE, clearColor);
    GLint drawFbo = 0;
    glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING, &drawFbo);
    GLint viewport[4] = {0, 0, m_width, m_height};
    glGetIntegerv(GL_VIEWPORT, viewport);
    if (scissor)
    {
        glDisable(GL_SCISSOR_TEST);
    }

    glBindFramebuffer(GL_FRAMEBUFFER, m_targets.outlineFbo());
    glDrawBuffer(GL_COLOR_ATTACHMENT0);
    glViewport(0, 0, m_width, m_height);
    glDisable(GL_STENCIL_TEST);
    glDisable(GL_BLEND);
    glEnable(GL_DEPTH_TEST);
    // The mask is drawn without the TAA jitter over a depth that has it, so no fragment
    // lands on the depth its mesh wrote: it is brought a little nearer (depth is reversed)
    // and passes where it is at least as near as what is there.
    glDepthFunc(GL_GEQUAL);
    glEnable(GL_POLYGON_OFFSET_FILL);
    glPolygonOffset(2.f, 16.f);
    glDepthMask(GL_FALSE);
    glEnable(GL_CULL_FACE);
    glCullFace(GL_BACK);
    glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
    glClearColor(0.f, 0.f, 0.f, 0.f);
    glClear(GL_COLOR_BUFFER_BIT);
    glClearColor(clearColor[0], clearColor[1], clearColor[2], clearColor[3]);

    mask->bind();
    for (const OutlineDraw& draw : m_outlineDraws)
    {
        if (!draw.mesh || draw.indexCount == 0)
        {
            continue;
        }
        const OpenGLGpuMesh* gpu = m_meshes->get(*draw.mesh);
        if (!gpu || gpu->vao == 0)
        {
            continue;
        }
        float sweepMinY = 0.f;
        float sweepHeight = 1.f;
        dissolveSweepBounds(draw.mesh->bounds(), sweepMinY, sweepHeight);
        const float color[4] = {draw.color[0], draw.color[1], draw.color[2], 1.f};
        // The ring is drawn on the resolved picture, where the jitter has averaged out. A
        // mask that kept it would make the ring shake by a pixel.
        mask->setUniform("uMVP", jitteredClip(draw.mvp, -m_taaJitterNdc[0], -m_taaJitterNdc[1]));
        mask->setUniform4fv("uColor", color, 1);
        mask->setUniform("uLodFade", draw.lodFade);
        mask->setUniform("uLodInvert", draw.lodInvert);
        mask->setUniform("uDissolve", draw.dissolve);
        mask->setUniform("uDissolveStyle", draw.dissolveStyle);
        mask->setUniform("uSweepMinY", sweepMinY);
        mask->setUniform("uSweepHeight", sweepHeight);
        bindSkin(draw.skinOffset);
        glBindVertexArray(gpu->vao);
        glDrawElements(
            GL_TRIANGLES,
            static_cast<GLsizei>(draw.indexCount),
            GL_UNSIGNED_INT,
            reinterpret_cast<const void*>(static_cast<std::uintptr_t>(draw.indexOffset) * sizeof(std::uint32_t)));
        recordIndexedDraw(m_frameStats.drawsTransparent, draw.indexCount);
    }
    glBindVertexArray(0);
    m_outlineDraws.clear();
    m_outlineMasked = true;

    glDisable(GL_POLYGON_OFFSET_FILL);
    glPolygonOffset(0.f, 0.f);
    glDepthFunc(depthFunc);
    glDepthMask(depthMask);
    if (depthTest)
    {
        glEnable(GL_DEPTH_TEST);
    }
    else
    {
        glDisable(GL_DEPTH_TEST);
    }
    if (blend)
    {
        glEnable(GL_BLEND);
    }
    else
    {
        glDisable(GL_BLEND);
    }
    if (stencil)
    {
        glEnable(GL_STENCIL_TEST);
    }
    glCullFace(static_cast<GLenum>(cullFace));
    if (cull)
    {
        glEnable(GL_CULL_FACE);
    }
    else
    {
        glDisable(GL_CULL_FACE);
    }
    if (scissor)
    {
        glEnable(GL_SCISSOR_TEST);
    }
    glBindFramebuffer(GL_FRAMEBUFFER, static_cast<GLuint>(drawFbo));
    glViewport(viewport[0], viewport[1], viewport[2], viewport[3]);
}

void OpenGLRenderSystem::drawOutline()
{
    if (!m_outlineMasked || !m_targets.outlineReady())
    {
        m_outlineMasked = false;
        return;
    }
    const OpenGLLinkedProgram* ring = m_programs ? m_programs->get("outline_ring") : nullptr;
    if (!ring)
    {
        static bool logged = false;
        if (!logged)
        {
            logged = true;
            logError("Selection outline is missing");
        }
        m_outlineMasked = false;
        return;
    }
    m_outlineMasked = false;

    const GLboolean scissor = glIsEnabled(GL_SCISSOR_TEST);
    const GLboolean blend = glIsEnabled(GL_BLEND);
    const GLboolean depthTest = glIsEnabled(GL_DEPTH_TEST);
    if (scissor)
    {
        glDisable(GL_SCISSOR_TEST);
    }

    bindCompositeTarget();
    glDisable(GL_DEPTH_TEST);
    glEnable(GL_BLEND);
    glBlendFunc(GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
    glBlendEquation(GL_FUNC_ADD);
    ring->bind();
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, m_targets.outlineId());
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    ring->setUniform("uMask", 0);
    glBindVertexArray(m_fullscreenVao);
    glDrawArrays(GL_TRIANGLES, 0, 3);
    glBindVertexArray(0);
    recordPassDraw();

    if (depthTest)
    {
        glEnable(GL_DEPTH_TEST);
    }
    else
    {
        glDisable(GL_DEPTH_TEST);
    }
    if (blend)
    {
        glEnable(GL_BLEND);
    }
    else
    {
        glDisable(GL_BLEND);
    }
    if (scissor)
    {
        glEnable(GL_SCISSOR_TEST);
    }
}

void OpenGLRenderSystem::executePass(FramePassId pass)
{
    switch (pass)
    {
    case FramePassId::Geometry:
        break;
    case FramePassId::Shadows:
        drawShadowPass();
        break;
    case FramePassId::Lighting:
        drawLightingPass();
        drawExposureMeter();
        if (visualStyle() == VisualStyleId::Disney)
        {
            drawSkinScatter();
            drawIndirect();
            drawScreenReflection();
        }
        // After everything that lights the opaque surfaces.
        drawDistanceFog();
        // The shafts hide behind that fog by themselves (light_shafts.glsl).
        drawLightShafts();
        break;
    case FramePassId::Transparent:
        drawReactiveFogPass();
        drawLiquidPass();
        if (m_virtualOverlay)
        {
            m_virtualOverlay = false;
            drawVirtualOverlay(false);
        }
        drawTransparentPass();
        break;
    case FramePassId::Bloom:
        drawBloomPass();
        break;
    case FramePassId::Tonemap:
        drawTonemap();
        drawOutline();
        drawUiPass();
        break;
    case FramePassId::DebugGBuffer:
        drawDebugComposite();
        drawUiPass(); // F1: still composite UI after debug fullscreen
        break;
    case FramePassId::DebugOverdraw:
        drawOverdraw();
        drawUiPass();
        break;
    }
}

void OpenGLRenderSystem::drawOverdraw()
{
    if (!m_targets.overdrawReady() || m_width <= 0 || m_height <= 0)
    {
        return;
    }
    const OpenGLLinkedProgram* program = m_programs ? m_programs->get("overdraw") : nullptr;
    const OpenGLLinkedProgram* view = m_programs ? m_programs->get("overdraw_view") : nullptr;
    if (!program || !view)
    {
        return;
    }

    const GLboolean scissor = glIsEnabled(GL_SCISSOR_TEST);
    const GLboolean blend = glIsEnabled(GL_BLEND);
    const GLboolean stencil = glIsEnabled(GL_STENCIL_TEST);
    const GLboolean depthTest = glIsEnabled(GL_DEPTH_TEST);
    GLint depthFunc = GL_GEQUAL;
    glGetIntegerv(GL_DEPTH_FUNC, &depthFunc);
    GLboolean depthMask = GL_TRUE;
    glGetBooleanv(GL_DEPTH_WRITEMASK, &depthMask);
    GLfloat clearColor[4] = {0.f, 0.f, 0.f, 0.f};
    glGetFloatv(GL_COLOR_CLEAR_VALUE, clearColor);
    if (scissor)
    {
        glDisable(GL_SCISSOR_TEST);
    }

    glBindFramebuffer(GL_FRAMEBUFFER, m_targets.overdrawFbo());
    glDrawBuffer(GL_COLOR_ATTACHMENT0);
    glViewport(0, 0, m_width, m_height);
    glDisable(GL_STENCIL_TEST);
    glEnable(GL_DEPTH_TEST);
    glEnable(GL_CULL_FACE);
    glCullFace(GL_BACK);
    glEnable(GL_BLEND);
    glBlendFunc(GL_ONE, GL_ONE);
    glBlendEquation(GL_FUNC_ADD);
    glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
    glDepthMask(GL_TRUE);
    glClearColor(0.f, 0.f, 0.f, 0.f);
    glClearDepth(static_cast<double>(sceneClearDepth(drawToFarPlane())));
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
    glClearDepth(1.0);
    glClearColor(clearColor[0], clearColor[1], clearColor[2], clearColor[3]);

    program->bind();
    auto drawOne = [&](const OpaqueDraw& draw) {
        if (!draw.mesh || !m_meshes || draw.indexCount == 0)
        {
            return;
        }
        const OpenGLGpuMesh* gpu = m_meshes->get(*draw.mesh);
        if (!gpu || gpu->vao == 0)
        {
            return;
        }
        program->setUniform("uMVP", draw.mvp);
        program->setUniform("uLodFade", draw.lodFade);
        program->setUniform("uLodInvert", draw.lodInvert);
        program->setUniform("uDissolve", draw.dissolve);
        program->setUniform("uDissolveStyle", draw.dissolveStyle);
        {
            float sweepMinY = 0.f;
            float sweepHeight = 1.f;
            if (draw.mesh)
            {
                dissolveSweepBounds(draw.mesh->bounds(), sweepMinY, sweepHeight);
            }
            program->setUniform("uSweepMinY", sweepMinY);
            program->setUniform("uSweepHeight", sweepHeight);
        }
        bindSkin(draw.terrain ? 0u : draw.skinOffset);
        glBindVertexArray(gpu->vao);
        glDrawElements(
            GL_TRIANGLES,
            static_cast<GLsizei>(draw.indexCount),
            GL_UNSIGNED_INT,
            reinterpret_cast<const void*>(static_cast<std::uintptr_t>(draw.indexOffset) * sizeof(std::uint32_t)));
        recordIndexedDraw(m_frameStats.drawsOpaque, draw.indexCount);
    };

    glDepthFunc(GL_GEQUAL);
    for (const OpaqueDraw& draw : m_overdrawDraws)
    {
        if (draw.bucket == OpaqueBucket::Prepassed)
        {
            drawOne(draw);
        }
    }
    for (const OpaqueDraw& draw : m_overdrawDraws)
    {
        glDepthFunc(draw.bucket == OpaqueBucket::Prepassed ? GL_EQUAL : GL_GEQUAL);
        drawOne(draw);
    }
    glBindVertexArray(0);

    bindCompositeTarget();
    glDisable(GL_BLEND);
    glDisable(GL_DEPTH_TEST);
    glDisable(GL_STENCIL_TEST);
    view->bind();
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, m_targets.overdrawColorId());
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    view->setUniform("uOverdraw", 0);
    glBindVertexArray(m_fullscreenVao);
    glDrawArrays(GL_TRIANGLES, 0, 3);
    glBindVertexArray(0);
    recordPassDraw();

    glDepthFunc(static_cast<GLenum>(depthFunc));
    glDepthMask(depthMask);
    glEnable(GL_CULL_FACE);
    glCullFace(GL_BACK);
    if (depthTest)
    {
        glEnable(GL_DEPTH_TEST);
    }
    if (blend)
    {
        glEnable(GL_BLEND);
    }
    if (stencil)
    {
        glEnable(GL_STENCIL_TEST);
    }
    if (scissor)
    {
        glEnable(GL_SCISSOR_TEST);
    }
}

void OpenGLRenderSystem::drawOpaqueBase(const OpaqueDraw& draw, OpaqueBindState& state)
{
    if (!draw.material || !draw.mesh || !m_meshes)
    {
        return;
    }
    const OpenGLLinkedProgram* program =
        draw.program ? draw.program : (m_programs ? m_programs->get(draw.shaderName) : nullptr);
    const OpenGLGpuMesh* gpu = m_meshes->get(*draw.mesh);
    if (!program || !gpu || gpu->vao == 0)
    {
        return;
    }

    const Material& material = *draw.material;
    const bool newProgram = program != state.program;
    if (newProgram)
    {
        program->bind();
        // Sampler units are program state: set once per program.
        program->setUniform("uAlbedo", 0);
        program->setUniform("uNormal", 1);
        program->setUniform("uMetallic", 2);
        program->setUniform("uRoughness", 3);
        program->setUniform("uFaceMask", 4);
        if (draw.batched)
        {
            program->setUniform("uBatchRecords", kBatchUnit);
        }
        state.program = program;
        state.material = nullptr;
    }
    // Material uniforms live in the program, textures in the units: both only change with
    // the material (or after a program switch, which reset state.material above).
    if (&material != state.material)
    {
        program->setUniform("uColor", material.albedoColor());
        program->setUniform("uAlphaCutoff", material.alphaCutoff());
        if (draw.terrain)
        {
            program->setUniform("uMaxHeight", material.terrainMaxHeight());
            program->setUniform("uWorldTiling", material.terrainWorldTiling());
            program->setUniform("uHeightDirtStart", material.terrainHeightDirtStart());
            program->setUniform("uHeightRockStart", material.terrainHeightRockStart());
            program->setUniform("uHeightSnowStart", material.terrainHeightSnowStart());
            program->setUniform("uSlopeStart", material.terrainSlopeStart());
            program->setUniform("uSlopeFull", material.terrainSlopeFull());
            program->setUniform("uTriplanarStrength", material.terrainTriplanarStrength());
            program->setUniform("uStyleMetallic", material.metallic());
            program->setUniform("uStyleRoughness", material.roughness());
        }
        Texture* albedo = material.albedo() ? material.albedo() : m_white.get();
        Texture* normal = material.normal() ? material.normal() : m_flatNormal.get();
        Texture* metallic = material.metallicMap() ? material.metallicMap() : scalarTexture(material.metallic());
        Texture* roughness = material.roughnessMap() ? material.roughnessMap() : scalarTexture(material.roughness());
        glActiveTexture(GL_TEXTURE0);
        glBindTexture(GL_TEXTURE_2D, textureId(albedo));
        glActiveTexture(GL_TEXTURE1);
        glBindTexture(GL_TEXTURE_2D, textureId(normal));
        glActiveTexture(GL_TEXTURE2);
        glBindTexture(GL_TEXTURE_2D, textureId(metallic));
        glActiveTexture(GL_TEXTURE3);
        glBindTexture(GL_TEXTURE_2D, textureId(roughness));
        // The face mask (FaceShade.h), white when there is none. Only the Toon shaders read it.
        Texture* faceMask = material.faceMaskMap() ? material.faceMaskMap() : m_white.get();
        glActiveTexture(GL_TEXTURE4);
        glBindTexture(GL_TEXTURE_2D, textureId(faceMask));
        glActiveTexture(GL_TEXTURE0);
        state.material = &material;
    }

    // Per draw, or per batch: there the two matrices are each instance's record.
    if (draw.batched)
    {
        program->setUniform("uBatchBase", static_cast<int>(draw.record));
    }
    else
    {
        program->setUniform("uMVP", draw.mvp);
        program->setUniform("uModel", draw.world);
    }
    program->setUniform4fv("uFaceShade", &draw.faceShade.v[0][0], 2);
    if (visualStyleIsPainted(visualStyle()))
    {
        // Each object wavers by itself (watercolor.glsl).
        program->setUniform(
            "uObjectKey",
            paintedSurfaceCode(
                visualStyle(), watercolorObjectKey(draw.motionObject, draw.world), watercolor(), pencil()));
    }
    program->setUniform("uLodFade", draw.lodFade);
    program->setUniform("uLodInvert", draw.lodInvert);
    program->setUniform("uDissolve", draw.dissolve);
    program->setUniform("uDissolveStyle", draw.dissolveStyle);
    {
        float sweepMinY = 0.f;
        float sweepHeight = 1.f;
        dissolveSweepBounds(draw.mesh->bounds(), sweepMinY, sweepHeight);
        program->setUniform("uSweepMinY", sweepMinY);
        program->setUniform("uSweepHeight", sweepHeight);
    }

    // A double-sided material draws both faces; the caller restores the pass's cull state.
    const int wantCull = (state.cullAllowed && !material.doubleSided()) ? 1 : 0;
    if (wantCull != state.cullEnabled)
    {
        if (wantCull)
        {
            glEnable(GL_CULL_FACE);
        }
        else
        {
            glDisable(GL_CULL_FACE);
        }
        state.cullEnabled = wantCull;
    }
    if (draw.skinOffset != state.skinOffset)
    {
        bindSkin(draw.skinOffset);
        state.skinOffset = draw.skinOffset;
    }
    if (gpu->vao != state.vao)
    {
        glBindVertexArray(gpu->vao);
        state.vao = gpu->vao;
    }
    const void* firstIndex =
        reinterpret_cast<const void*>(static_cast<std::uintptr_t>(draw.indexOffset) * sizeof(std::uint32_t));
    if (draw.batched)
    {
        glDrawElementsInstanced(
            GL_TRIANGLES, static_cast<GLsizei>(draw.indexCount), GL_UNSIGNED_INT, firstIndex, static_cast<GLsizei>(draw.instances));
        recordIndexedDraw(m_frameStats.drawsOpaque, draw.indexCount * draw.instances);
        return;
    }
    glDrawElements(GL_TRIANGLES, static_cast<GLsizei>(draw.indexCount), GL_UNSIGNED_INT, firstIndex);
    recordIndexedDraw(m_frameStats.drawsOpaque, draw.indexCount);
}

void OpenGLRenderSystem::drawMotionVectors()
{
    struct Mover
    {
        const Mesh* mesh = nullptr;
        std::uint32_t indexOffset = 0;
        std::uint32_t indexCount = 0;
        std::uint32_t skinOffset = 0;
        // The palette of the frame before (SkinBonesPrev): skinOffset again when the pose
        // did not change, and 0, no skin, for a mesh without one.
        std::uint32_t prevSkinOffset = 0;
        Matrix4 mvp = Matrix4::identity();
        Matrix4 prevMvp = Matrix4::identity();
        // The world matrix changed. False for a mesh drawn only because its pose changed:
        // a limb does not streak under motion blur, so it leaves blue and alpha clear. The
        // blur gathers along each pixel's own motion and so stops at the silhouette in a
        // hard edge, which shows where a limb crosses the body.
        bool moved = true;
    };

    // A mesh is drawn here when its world matrix or its pose changed since the frame
    // before. Its previous position is its bind vertex under the palette and the world it
    // had then, so a limb that moves while the node stands still has its own motion for
    // the resolve. Everything else is placed by the camera.
    std::vector<Mover> movers;
    m_hullMotion.clear();
    // A frame that is not shown measures no motion and leaves the worlds of the last shown
    // one as they are.
    if (m_temporalValid && !m_hiddenFrame)
    {
        // A pose drawn in several spans goes up once.
        std::unordered_map<MotionKey, std::uint32_t, MotionKeyHash> prevOffsets;
        for (const OpaqueDraw& draw : m_opaqueDraws)
        {
            if (!draw.motionObject || !draw.mesh)
            {
                continue;
            }
            const MotionKey key{draw.motionObject, draw.motionSlot};
            const auto found = m_motionWorld.find(key);
            const bool known = found != m_motionWorld.end();
            const bool moved = known && std::memcmp(found->second.m, draw.world.m, sizeof(draw.world.m)) != 0;
            const Matrix4* pose = draw.poseCount > 0 ? &m_framePoses[draw.poseFirst] : nullptr;
            const Matrix4* prevPose = pose ? m_motionPoses.find(key, draw.poseCount) : nullptr;
            const bool posed = prevPose && !samePose(prevPose, pose, draw.poseCount);
            if (!moved && !posed)
            {
                continue;
            }
            const Matrix4& previousWorld = known ? found->second : draw.world;
            Mover mover;
            mover.moved = moved;
            mover.mesh = draw.mesh;
            mover.indexOffset = draw.indexOffset;
            mover.indexCount = draw.indexCount;
            mover.skinOffset = draw.terrain ? 0u : draw.skinOffset;
            mover.prevSkinOffset = mover.skinOffset;
            if (posed)
            {
                const auto uploaded = prevOffsets.find(key);
                const std::uint32_t offset = uploaded != prevOffsets.end()
                    ? uploaded->second
                    : (prevOffsets[key] = uploadSkin(prevPose, draw.poseCount));
                // A full ring keeps the current pose: no motion of its own, as before.
                if (offset != 0)
                {
                    mover.prevSkinOffset = offset;
                }
            }
            mover.mvp = draw.mvp;
            // This frame's jitter goes on the previous position too. The stored uv is then
            // off by the same shift as the pixel it is written at, and the difference of the
            // two is the motion alone. With no jitter this is the matrix as it was.
            mover.prevMvp = jitteredClip(m_temporalPrev * previousWorld, m_taaJitterNdc[0], m_taaJitterNdc[1]);
            movers.push_back(mover);
            // Its ink line moves with it (drawHullMotion).
            HullMotion& hull = m_hullMotion[key];
            hull.prevMvp = mover.prevMvp;
            hull.prevSkinOffset = mover.prevSkinOffset;
            hull.moved = moved;
        }
    }

    if (!m_hiddenFrame)
    {
        m_motionWorld.clear();
        ++m_motionStamp;
        for (const OpaqueDraw& draw : m_opaqueDraws)
        {
            if (!draw.motionObject)
            {
                continue;
            }
            const MotionKey key{draw.motionObject, draw.motionSlot};
            m_motionWorld[key] = draw.world;
            if (draw.poseCount > 0)
            {
                m_motionPoses.keep(key, &m_framePoses[draw.poseFirst], draw.poseCount, m_motionStamp);
            }
        }
        m_motionPoses.sweep(m_motionStamp);
    }

    if (!m_targets.motionReady() || m_targets.motionFbo() == 0 || m_targets.depthId() == 0)
    {
        static bool logged = false;
        if (!logged)
        {
            logged = true;
            logError("Motion vectors are missing; moving edges stay on the current frame");
        }
        m_hullMotion.clear();
        return;
    }

    const GLboolean depthTest = glIsEnabled(GL_DEPTH_TEST);
    const GLboolean stencil = glIsEnabled(GL_STENCIL_TEST);
    const GLboolean blend = glIsEnabled(GL_BLEND);
    const GLboolean scissor = glIsEnabled(GL_SCISSOR_TEST);
    const GLboolean cull = glIsEnabled(GL_CULL_FACE);
    GLboolean depthMask = GL_TRUE;
    glGetBooleanv(GL_DEPTH_WRITEMASK, &depthMask);
    GLboolean colorMask[4] = {GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE};
    glGetBooleanv(GL_COLOR_WRITEMASK, colorMask);
    GLint depthFunc = GL_GEQUAL;
    glGetIntegerv(GL_DEPTH_FUNC, &depthFunc);
    GLint stencilMask = 0xFF;
    glGetIntegerv(GL_STENCIL_WRITEMASK, &stencilMask);
    GLint cullFace = GL_BACK;
    glGetIntegerv(GL_CULL_FACE_MODE, &cullFace);
    GLint drawFbo = 0;
    glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING, &drawFbo);
    GLint viewport[4] = {0, 0, m_width, m_height};
    glGetIntegerv(GL_VIEWPORT, viewport);
    GLfloat clearColor[4] = {0.f, 0.f, 0.f, 0.f};
    glGetFloatv(GL_COLOR_CLEAR_VALUE, clearColor);

    glBindFramebuffer(GL_FRAMEBUFFER, m_targets.motionFbo());
    glDrawBuffer(GL_COLOR_ATTACHMENT0);
    glViewport(0, 0, m_width, m_height);
    if (scissor)
    {
        glDisable(GL_SCISSOR_TEST);
    }
    glDisable(GL_BLEND);
    glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
    // Clear is -1. RG is this frame's previous uv. BA is the same uv: one frame is already the last presented one.
    glClearColor(-1.f, -1.f, -1.f, -1.f);
    glClear(GL_COLOR_BUFFER_BIT);

    const OpenGLLinkedProgram* program = m_programs ? m_programs->get("motion") : nullptr;
    if (!program)
    {
        static bool logged = false;
        if (!logged)
        {
            logged = true;
            logError("Motion vectors are missing; moving edges stay on the current frame");
        }
    }
    else if (!movers.empty() && m_meshes)
    {
        glEnable(GL_DEPTH_TEST);
        glDepthFunc(GL_EQUAL);
        glDepthMask(GL_FALSE);
        glDisable(GL_STENCIL_TEST);
        glStencilMask(0);
        glEnable(GL_CULL_FACE);
        glCullFace(GL_BACK);
        program->bind();
        for (const Mover& mover : movers)
        {
            const OpenGLGpuMesh* gpu = m_meshes->get(*mover.mesh);
            if (!gpu || gpu->vao == 0)
            {
                continue;
            }
            const GLboolean blur = mover.moved ? GL_TRUE : GL_FALSE;
            glColorMask(GL_TRUE, GL_TRUE, blur, blur);
            program->setUniform("uMVP", mover.mvp);
            program->setUniform("uPrevMVP", mover.prevMvp);
            bindSkin(mover.skinOffset);
            bindPrevSkin(mover.prevSkinOffset);
            glBindVertexArray(gpu->vao);
            glDrawElements(
                GL_TRIANGLES,
                static_cast<GLsizei>(mover.indexCount),
                GL_UNSIGNED_INT,
                reinterpret_cast<const void*>(static_cast<std::uintptr_t>(mover.indexOffset) * sizeof(std::uint32_t)));
        }
        glBindVertexArray(0);
    }


    glBindFramebuffer(GL_FRAMEBUFFER, static_cast<GLuint>(drawFbo));
    glViewport(viewport[0], viewport[1], viewport[2], viewport[3]);
    glClearColor(clearColor[0], clearColor[1], clearColor[2], clearColor[3]);
    glColorMask(colorMask[0], colorMask[1], colorMask[2], colorMask[3]);
    glDepthFunc(static_cast<GLenum>(depthFunc));
    glDepthMask(depthMask);
    glStencilMask(static_cast<GLuint>(stencilMask));
    glCullFace(static_cast<GLenum>(cullFace));
    if (depthTest)
    {
        glEnable(GL_DEPTH_TEST);
    }
    else
    {
        glDisable(GL_DEPTH_TEST);
    }
    if (stencil)
    {
        glEnable(GL_STENCIL_TEST);
    }
    else
    {
        glDisable(GL_STENCIL_TEST);
    }
    if (blend)
    {
        glEnable(GL_BLEND);
    }
    else
    {
        glDisable(GL_BLEND);
    }
    if (scissor)
    {
        glEnable(GL_SCISSOR_TEST);
    }
    if (cull)
    {
        glEnable(GL_CULL_FACE);
    }
    else
    {
        glDisable(GL_CULL_FACE);
    }
}

bool OpenGLRenderSystem::uploadBatchRecords()
{
    if (m_batchRecords.empty())
    {
        return false;
    }
    if (!m_batchBuffer)
    {
        glGenBuffers(1, &m_batchBuffer);
        glGenTextures(1, &m_batchTexture);
        if (!m_batchBuffer || !m_batchTexture)
        {
            return false;
        }
        glBindBuffer(GL_TEXTURE_BUFFER, m_batchBuffer);
        glBufferData(GL_TEXTURE_BUFFER, sizeof(InstanceMatrices), nullptr, GL_STREAM_DRAW);
        glActiveTexture(GL_TEXTURE0 + kBatchUnit);
        glBindTexture(GL_TEXTURE_BUFFER, m_batchTexture);
        glTexBuffer(GL_TEXTURE_BUFFER, GL_RGBA32F, m_batchBuffer);
    }
    // A new store each time: the draws of the pass before may still be reading the last.
    glBindBuffer(GL_TEXTURE_BUFFER, m_batchBuffer);
    glBufferData(
        GL_TEXTURE_BUFFER,
        static_cast<GLsizeiptr>(m_batchRecords.size() * sizeof(InstanceMatrices)),
        m_batchRecords.data(),
        GL_STREAM_DRAW);
    glBindBuffer(GL_TEXTURE_BUFFER, 0);
    glActiveTexture(GL_TEXTURE0 + kBatchUnit);
    glBindTexture(GL_TEXTURE_BUFFER, m_batchTexture);
    glActiveTexture(GL_TEXTURE0);
    return true;
}

void OpenGLRenderSystem::flushOpaque()
{
    if (m_width <= 0 || m_height <= 0)
    {
        m_opaqueDraws.clear();
        m_framePoses.clear();
        m_overdrawDraws.clear();
        return;
    }
    if (m_opaqueDraws.empty() || !debugOverdraw())
    {
        m_overdrawDraws.clear();
    }
    if (!m_opaqueDraws.empty())
    {

    glBindFramebuffer(GL_FRAMEBUFFER, m_targets.geometryFbo());
    const GLenum buffers[] = {GL_COLOR_ATTACHMENT0, GL_COLOR_ATTACHMENT1};
    glDrawBuffers(2, buffers);
    glViewport(0, 0, m_width, m_height);
    glEnable(GL_DEPTH_TEST);
    glDepthMask(GL_TRUE);
    glDisable(GL_STENCIL_TEST);

    const OpenGLLinkedProgram* depthProgram = m_programs ? m_programs->get("depth_prepass") : nullptr;
    if (!depthProgram)
    {
        if (!m_depthPrepassFallback)
        {
            logError("Depth pre-pass shader failed; drawing the base pass with greater-or-equal");
            m_depthPrepassFallback = true;
        }
        for (OpaqueDraw& draw : m_opaqueDraws)
        {
            if (draw.bucket == OpaqueBucket::Prepassed)
            {
                draw.bucket = OpaqueBucket::Small;
            }
        }
    }

    // What goes through the batches: an unskinned mesh whose program has a batched form.
    // Under a painted style each object has its own key (uObjectKey): nothing would group.
    const OpenGLLinkedProgram* depthBatched =
        depthProgram && m_programs && !visualStyleIsPainted(visualStyle()) ? m_programs->get("depth_prepass@batched") : nullptr;
    for (OpaqueDraw& draw : m_opaqueDraws)
    {
        draw.batched = false;
        draw.instances = 0;
        if (!depthBatched || !draw.program || !draw.mesh || !draw.material || draw.skinOffset != 0 || draw.terrain)
        {
            continue;
        }
        auto found = m_batchedPrograms.find(draw.program);
        if (found == m_batchedPrograms.end())
        {
            found = m_batchedPrograms.emplace(draw.program, m_programs->get(draw.shaderName + "@batched")).first;
        }
        if (found->second)
        {
            draw.program = found->second;
            draw.batched = true;
        }
    }

    // Bucket first: it fixes the depth test (Prepassed is last and switches to EQUAL). Inside a
    // bucket, group by program, then material, then mesh so the base pass rebinds as little as
    // possible, and then by the rest of what a batch shares, so that draws equal in all of it
    // are neighbours. Submission order inside a bucket was tree order, never front-to-back.
    const auto batchOrder = [](const OpaqueDraw& a, const OpaqueDraw& b) {
        if (a.indexOffset != b.indexOffset)
        {
            return a.indexOffset < b.indexOffset ? -1 : 1;
        }
        if (a.indexCount != b.indexCount)
        {
            return a.indexCount < b.indexCount ? -1 : 1;
        }
        if (a.skinStencil != b.skinStencil)
        {
            return a.skinStencil ? 1 : -1;
        }
        const float left[4] = {a.lodFade, a.lodInvert, a.dissolve, a.dissolveStyle};
        const float right[4] = {b.lodFade, b.lodInvert, b.dissolve, b.dissolveStyle};
        if (const int rest = std::memcmp(left, right, sizeof(left)))
        {
            return rest;
        }
        return std::memcmp(&a.faceShade, &b.faceShade, sizeof(a.faceShade));
    };
    std::stable_sort(m_opaqueDraws.begin(), m_opaqueDraws.end(), [&](const OpaqueDraw& a, const OpaqueDraw& b) {
        if (a.bucket != b.bucket)
        {
            return static_cast<int>(a.bucket) < static_cast<int>(b.bucket);
        }
        if (a.program != b.program)
        {
            return std::less<const OpenGLLinkedProgram*>()(a.program, b.program);
        }
        if (a.material != b.material)
        {
            return std::less<const Material*>()(a.material, b.material);
        }
        if (a.mesh != b.mesh)
        {
            return std::less<const Mesh*>()(a.mesh, b.mesh);
        }
        return a.batched && b.batched && batchOrder(a, b) < 0;
    });
    // One record a batched draw, in this order; the first of each run of equal neighbours
    // draws the run.
    m_batchRecords.clear();
    for (std::size_t i = 0; i < m_opaqueDraws.size();)
    {
        OpaqueDraw& head = m_opaqueDraws[i];
        if (!head.batched)
        {
            ++i;
            continue;
        }
        std::size_t end = i;
        while (end < m_opaqueDraws.size())
        {
            OpaqueDraw& next = m_opaqueDraws[end];
            if (!next.batched || next.bucket != head.bucket || next.program != head.program ||
                next.material != head.material || next.mesh != head.mesh || batchOrder(head, next) != 0)
            {
                break;
            }
            next.record = static_cast<std::uint32_t>(m_batchRecords.size());
            InstanceMatrices record;
            std::memcpy(record.world, next.world.m, sizeof(record.world));
            std::memcpy(record.clip, next.mvp.m, sizeof(record.clip));
            m_batchRecords.push_back(record);
            ++end;
        }
        head.instances = static_cast<std::uint32_t>(end - i);
        i = end;
    }
    if (!m_batchRecords.empty() && !uploadBatchRecords())
    {
        // No buffer for the records: nothing of them draws this frame.
        logError("OpenGL batches: no buffer for the instance records");
    }
    if (debugOverdraw())
    {
        m_overdrawDraws = m_opaqueDraws;
    }

    if (depthProgram)
    {
        glColorMask(GL_FALSE, GL_FALSE, GL_FALSE, GL_FALSE);
        glDepthFunc(GL_GEQUAL);
        const OpenGLLinkedProgram* depthBound = nullptr;
        for (const OpaqueDraw& draw : m_opaqueDraws)
        {
            if (draw.bucket != OpaqueBucket::Prepassed || !draw.mesh || !m_meshes)
            {
                continue;
            }
            // The others of a batch were drawn by its first.
            if (draw.batched && draw.instances == 0)
            {
                continue;
            }
            const OpenGLGpuMesh* gpu = m_meshes->get(*draw.mesh);
            if (!gpu || gpu->vao == 0)
            {
                continue;
            }
            const OpenGLLinkedProgram* depthUse = draw.batched ? depthBatched : depthProgram;
            if (depthUse != depthBound)
            {
                depthUse->bind();
                if (draw.batched)
                {
                    depthUse->setUniform("uBatchRecords", kBatchUnit);
                }
                depthBound = depthUse;
            }
            // Terrain vertices are not skinned. Slot 0 is the empty palette.
            bindSkin(draw.terrain ? 0u : draw.skinOffset);
            glBindVertexArray(gpu->vao);
            const void* firstIndex =
                reinterpret_cast<const void*>(static_cast<std::uintptr_t>(draw.indexOffset) * sizeof(std::uint32_t));
            if (draw.batched)
            {
                depthUse->setUniform("uBatchBase", static_cast<int>(draw.record));
                glDrawElementsInstanced(
                    GL_TRIANGLES,
                    static_cast<GLsizei>(draw.indexCount),
                    GL_UNSIGNED_INT,
                    firstIndex,
                    static_cast<GLsizei>(draw.instances));
                continue;
            }
            depthUse->setUniform("uMVP", draw.mvp);
            glDrawElements(GL_TRIANGLES, static_cast<GLsizei>(draw.indexCount), GL_UNSIGNED_INT, firstIndex);
        }
        glBindVertexArray(0);
        glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
    }

    glEnable(GL_STENCIL_TEST);
    // Bit 4 is written on every opaque draw so a closer mesh clears a skin flag
    // left by a mesh drawn earlier in the frame. The clear starts the bit at 0.
    glStencilMask(kStencilModelBits | kStencilSkinBit);
    glStencilOp(GL_KEEP, GL_KEEP, GL_REPLACE);
    glDepthFunc(GL_GEQUAL);
    OpaqueBindState bindState;
    bindState.cullAllowed = glIsEnabled(GL_CULL_FACE) == GL_TRUE;
    int stencilReference = -1;
    bool depthEqual = false;
    for (const OpaqueDraw& draw : m_opaqueDraws)
    {
        // The others of a batch are drawn by its first.
        if (draw.batched && draw.instances == 0)
        {
            continue;
        }
        const int reference = draw.skinStencil ? (kStencilModelLit | kStencilSkinBit) : kStencilModelLit;
        if (reference != stencilReference)
        {
            glStencilFunc(GL_ALWAYS, reference, 0xFF);
            stencilReference = reference;
        }
        if (draw.bucket == OpaqueBucket::Prepassed && !depthEqual)
        {
            glDepthFunc(GL_EQUAL);
            depthEqual = true;
        }
        drawOpaqueBase(draw, bindState);
    }
    if (bindState.cullEnabled >= 0 && (bindState.cullEnabled == 1) != bindState.cullAllowed)
    {
        if (bindState.cullAllowed)
        {
            glEnable(GL_CULL_FACE);
        }
        else
        {
            glDisable(GL_CULL_FACE);
        }
    }
    glBindVertexArray(0);
    glDepthFunc(GL_GEQUAL);
    glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
    glDepthMask(GL_TRUE);
    glDisable(GL_STENCIL_TEST);
    glStencilMask(0xFF);
    }
    drawMotionVectors();
    m_opaqueDraws.clear();
    m_framePoses.clear();
}

void OpenGLRenderSystem::drawMeshInstances(const Mesh& mesh, const Material& material, const InstancedMeshDraw& run)
{
    if (!m_computeReady || !m_programs || run.count == 0 || run.firstRecord == 0 || mesh.indexCount() == 0 ||
        !m_compute.buffer(run.instances))
    {
        return;
    }
    // The shader drawMesh would pick for this material under this style.
    MeshDrawInput input;
    input.mesh = &mesh;
    input.material = &material;
    input.indexCount = mesh.indexCount();
    MeshDrawView view;
    view.viewProj = m_rasterViewProj;
    view.cameraPos = m_cameraPos;
    view.style = visualStyle();
    view.softToon = &softToon();
    const MeshDrawPlan plan = planMeshDraw(input, view);
    if (plan.route != MeshRoute::Surface || !plan.shaderName)
    {
        return;
    }
    InstancedDraw draw;
    draw.mesh = &mesh;
    draw.material = &material;
    draw.program = m_programs->get(std::string(plan.shaderName) + "@instanced");
    if (!draw.program)
    {
        return;
    }
    draw.run = run;
    draw.run.indirect = m_compute.buffer(run.indirect) ? run.indirect : 0;
    if (draw.run.indexCount == 0)
    {
        draw.run.indexOffset = 0;
        draw.run.indexCount = mesh.indexCount();
    }
    draw.skinOffset = run.skinPalette && run.skinCount > 0 && mesh.hasSkin() ? uploadSkin(run.skinPalette, run.skinCount) : 0;
    draw.run.skinPalette = nullptr;
    m_instancedDraws.push_back(draw);
}

void OpenGLRenderSystem::drawInstanced()
{
    m_instancedCasters.clear();
    for (const InstancedDraw& draw : m_instancedDraws)
    {
        if (draw.run.castShadows)
        {
            m_instancedCasters.push_back(draw);
        }
    }
    if (m_instancedDraws.empty() || !m_meshes || m_width <= 0 || m_height <= 0)
    {
        m_instancedDraws.clear();
        return;
    }
    // The state of the base pass (flushOpaque), which may not have run: no opaque mesh.
    glBindFramebuffer(GL_FRAMEBUFFER, m_targets.geometryFbo());
    const GLenum buffers[] = {GL_COLOR_ATTACHMENT0, GL_COLOR_ATTACHMENT1};
    glDrawBuffers(2, buffers);
    glViewport(0, 0, m_width, m_height);
    glEnable(GL_DEPTH_TEST);
    glDepthMask(GL_TRUE);
    glDepthFunc(GL_GEQUAL);
    glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
    glEnable(GL_STENCIL_TEST);
    glStencilMask(kStencilModelBits | kStencilSkinBit);
    glStencilOp(GL_KEEP, GL_KEEP, GL_REPLACE);
    glStencilFunc(GL_ALWAYS, kStencilModelLit, 0xFF);
    const bool cullWasOn = glIsEnabled(GL_CULL_FACE) == GL_TRUE;
    constexpr GLuint kWorld = static_cast<GLuint>(OpenGLProgram::kInstanceWorldLocation);
    constexpr GLsizei kStride = static_cast<GLsizei>(sizeof(InstanceMatrices));
    for (const InstancedDraw& draw : m_instancedDraws)
    {
        const OpenGLGpuMesh* gpu = m_meshes->get(*draw.mesh);
        const GLuint instances = m_compute.buffer(draw.run.instances);
        if (!gpu || gpu->vao == 0 || !instances)
        {
            continue;
        }
        bindSkin(draw.skinOffset);
        const Material& material = *draw.material;
        const OpenGLLinkedProgram* program = draw.program;
        program->bind();
        program->setUniform("uAlbedo", 0);
        program->setUniform("uNormal", 1);
        program->setUniform("uMetallic", 2);
        program->setUniform("uRoughness", 3);
        program->setUniform("uFaceMask", 4);
        program->setUniform("uColor", material.albedoColor());
        program->setUniform("uAlphaCutoff", material.alphaCutoff());
        program->setUniform("uInstanceViewProj", m_rasterViewProj);
        const float noFaceShade[8] = {};
        program->setUniform4fv("uFaceShade", noFaceShade, 2);
        if (visualStyleIsPainted(visualStyle()))
        {
            program->setUniform(
                "uObjectKey",
                paintedSurfaceCode(visualStyle(), watercolorObjectKey(draw.mesh, Matrix4::identity()), watercolor(), pencil()));
        }
        program->setUniform("uLodFade", 0.f);
        program->setUniform("uLodInvert", 0.f);
        program->setUniform("uDissolve", 0.f);
        program->setUniform("uDissolveStyle", 0.f);
        Texture* albedo = material.albedo() ? material.albedo() : m_white.get();
        Texture* normal = material.normal() ? material.normal() : m_flatNormal.get();
        Texture* metallic = material.metallicMap() ? material.metallicMap() : scalarTexture(material.metallic());
        Texture* roughness = material.roughnessMap() ? material.roughnessMap() : scalarTexture(material.roughness());
        Texture* faceMask = material.faceMaskMap() ? material.faceMaskMap() : m_white.get();
        glActiveTexture(GL_TEXTURE0);
        glBindTexture(GL_TEXTURE_2D, textureId(albedo));
        glActiveTexture(GL_TEXTURE1);
        glBindTexture(GL_TEXTURE_2D, textureId(normal));
        glActiveTexture(GL_TEXTURE2);
        glBindTexture(GL_TEXTURE_2D, textureId(metallic));
        glActiveTexture(GL_TEXTURE3);
        glBindTexture(GL_TEXTURE_2D, textureId(roughness));
        glActiveTexture(GL_TEXTURE4);
        glBindTexture(GL_TEXTURE_2D, textureId(faceMask));
        glActiveTexture(GL_TEXTURE0);
        if (material.doubleSided())
        {
            glDisable(GL_CULL_FACE);
        }
        else if (cullWasOn)
        {
            glEnable(GL_CULL_FACE);
        }

        // The world matrix of each copy, four columns, from the simulation's buffer. Put on
        // the mesh's own vertex array for this draw and taken off after it. The attribute
        // starts at the run's first record.
        glBindVertexArray(gpu->vao);
        glBindBuffer(GL_ARRAY_BUFFER, instances);
        const std::size_t first = static_cast<std::size_t>(draw.run.firstRecord) * sizeof(InstanceMatrices);
        for (GLuint column = 0; column < 4; ++column)
        {
            glEnableVertexAttribArray(kWorld + column);
            glVertexAttribPointer(
                kWorld + column,
                4,
                GL_FLOAT,
                GL_FALSE,
                kStride,
                reinterpret_cast<const void*>(first + offsetof(InstanceMatrices, world) + column * 4 * sizeof(float)));
            glVertexAttribDivisor(kWorld + column, 1);
        }
        if (draw.run.indirect != 0)
        {
            glBindBuffer(GL_DRAW_INDIRECT_BUFFER, m_compute.buffer(draw.run.indirect));
            glDrawElementsIndirect(GL_TRIANGLES, GL_UNSIGNED_INT, reinterpret_cast<const void*>(draw.run.indirectOffset));
            glBindBuffer(GL_DRAW_INDIRECT_BUFFER, 0);
        }
        else
        {
            glDrawElementsInstanced(
                GL_TRIANGLES,
                static_cast<GLsizei>(draw.run.indexCount),
                GL_UNSIGNED_INT,
                reinterpret_cast<const void*>(static_cast<std::size_t>(draw.run.indexOffset) * sizeof(std::uint32_t)),
                static_cast<GLsizei>(draw.run.count));
        }
        for (GLuint column = 0; column < 4; ++column)
        {
            glVertexAttribDivisor(kWorld + column, 0);
            glDisableVertexAttribArray(kWorld + column);
        }
        glBindBuffer(GL_ARRAY_BUFFER, 0);
        recordIndexedDraw(m_frameStats.drawsOpaque, draw.run.indexCount * draw.run.count);
    }
    bindSkin(0);
    glBindVertexArray(0);
    if (cullWasOn)
    {
        glEnable(GL_CULL_FACE);
    }
    else
    {
        glDisable(GL_CULL_FACE);
    }
    glDisable(GL_STENCIL_TEST);
    glStencilMask(0xFF);
    m_instancedDraws.clear();
}

bool OpenGLRenderSystem::virtualGeometryTarget(VirtualGeometryTarget& out) const
{
    // The depth its shaders write is the one a clip space from 0 to 1 gives.
    if (!m_computeReady || !m_clipZeroToOne || !m_programs || m_width <= 0 || m_height <= 0)
    {
        return false;
    }
    out.width = m_width;
    out.height = m_height;
    // Row 0 is the bottom of the view, and a triangle that faces it winds counter-clockwise
    // there: a positive area.
    out.rowsUp = -1.f;
    out.frontSign = 1.f;
    out.nearestIsLargest = true;
    out.nearW = virtualGeometryNearW(m_rasterViewProj, 1.f);
    out.pixelScale = 0.5f * static_cast<float>(m_height) * std::fabs(m_projection.m[5]);
    static const int split = []() {
        const char* asked = std::getenv("MH_VIRTUAL_SPLIT");
        return asked ? std::clamp(std::atoi(asked), 0, 4096) : 12;
    }();
    out.hardwareSide = split;
    out.subpixelSteps = m_subpixelSteps;
    // The frame can stop after its meshes and hand their depths over (endFrame).
    out.sceneDepth = true;
    std::memcpy(out.clip, m_rasterViewProj.m, sizeof(out.clip));
    // One history, the frame before, which the motion blur streaks from too
    // (drawMotionVectors). None for a frame that is not shown: it is another camera's.
    out.side = m_hiddenFrame;
    if (m_temporalValid && m_targets.motionReady() && !m_hiddenFrame)
    {
        const Matrix4 previous = jitteredClip(m_temporalPrev, m_taaJitterNdc[0], m_taaJitterNdc[1]);
        out.history = true;
        out.historyAge = 1;
        std::memcpy(out.historyClip, previous.m, sizeof(out.historyClip));
        out.shutter = true;
        std::memcpy(out.shutterClip, previous.m, sizeof(out.shutterClip));
    }
    return true;
}

void OpenGLRenderSystem::drawShadowCaster(
    const Mesh& mesh, const Material& material, const Matrix4& world, std::uint32_t indexOffset, std::uint32_t indexCount, float push,
    float dissolve, float dissolveStyle)
{
    m_shadowOnlyNext = true;
    m_shadowPushNext = std::max(push, 0.f);
    drawMesh(mesh, material, world, indexOffset, indexCount, nullptr, 0, nullptr, 0, dissolve, dissolveStyle);
    m_shadowOnlyNext = false;
    m_shadowPushNext = 0.f;
}

// The virtual geometry that moved, into the motion target over the depth the G-buffer kept
// (virtual_motion_body.glsl). drawMotionVectors cleared the target and drew the meshes
// before the virtual geometry was in the G-buffer, so this comes after it, from drawVirtual,
// which puts the state back.
void OpenGLRenderSystem::drawVirtualMotion()
{
    if (!m_targets.motionReady() || m_targets.motionFbo() == 0)
    {
        return;
    }
    const OpenGLLinkedProgram* pixels = m_programs ? m_programs->get("virtual_motion") : nullptr;
    const OpenGLLinkedProgram* hardware = m_programs ? m_programs->get("virtual_hw_motion") : nullptr;
    const GLuint buffers[7] = {
        m_compute.buffer(m_virtualDraw.vertices), m_compute.buffer(m_virtualDraw.clusters), m_compute.buffer(m_virtualDraw.links),
        m_compute.buffer(m_virtualDraw.instances), m_compute.buffer(m_virtualDraw.visible), m_compute.buffer(m_virtualDraw.depth),
        m_compute.buffer(m_virtualDraw.ids)};
    bool ready = pixels && hardware;
    for (const GLuint buffer : buffers)
    {
        ready = ready && buffer != 0;
    }
    if (!ready)
    {
        return;
    }
    glBindFramebuffer(GL_FRAMEBUFFER, m_targets.motionFbo());
    glDrawBuffer(GL_COLOR_ATTACHMENT0);
    glViewport(0, 0, m_width, m_height);
    glDisable(GL_BLEND);
    glEnable(GL_DEPTH_TEST);
    glDepthFunc(GL_EQUAL);
    glDepthMask(GL_FALSE);
    glDisable(GL_STENCIL_TEST);
    glStencilMask(0);
    glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
    for (GLuint i = 0; i < 7; ++i)
    {
        glBindBufferBase(GL_SHADER_STORAGE_BUFFER, i, buffers[i]);
    }
    glBindVertexArray(m_fullscreenVao);
    glBindBuffer(GL_DRAW_INDIRECT_BUFFER, buffers[4]);
    const float params[4] = {0.f, 0.f, 0.f, -1.f};
    const float size[4] = {
        static_cast<float>(m_virtualDraw.width), static_cast<float>(m_virtualDraw.height), 1.f,
        static_cast<float>(m_virtualDraw.hardwareFirst)};
    hardware->bind();
    hardware->setUniform4fv("uVirtualSize", size, 1);
    // Every material's clusters at once, the far side left out. In a frame with a material
    // of two sides, those of the materials with one side that way, and then those of the
    // materials with two with no side left out (kVirtualDrawOneSided and kVirtualDrawTwoSided
    // of virtual_types.glsl).
    glCullFace(GL_BACK);
    for (const bool twoSided : {false, true})
    {
        if (twoSided && !m_virtualTwoSided)
        {
            break;
        }
        const float kind[4] = {!m_virtualTwoSided ? 0.f : (twoSided ? 32.f : 16.f), 0.f, 0.f, -1.f};
        hardware->setUniform4fv("uVirtualParams", kind, 1);
        if (twoSided)
        {
            glDisable(GL_CULL_FACE);
        }
        else
        {
            glEnable(GL_CULL_FACE);
        }
        glDrawArraysIndirect(GL_TRIANGLES, reinterpret_cast<const void*>(m_virtualDraw.hardwareArgs));
        recordPassDraw();
    }
    pixels->bind();
    pixels->setUniform4fv("uVirtualParams", params, 1);
    pixels->setUniform4fv("uVirtualSize", size, 1);
    glDisable(GL_CULL_FACE);
    glDrawArrays(GL_TRIANGLES, 0, 3);
    recordPassDraw();
    glBindBuffer(GL_DRAW_INDIRECT_BUFFER, 0);
    for (GLuint i = 0; i < 7; ++i)
    {
        glBindBufferBase(GL_SHADER_STORAGE_BUFFER, i, 0);
    }
    glBindVertexArray(0);
}

// The clusters of the virtual geometry with a highlight or a dissolve's edge, added to the lit
// picture, or of that with an outline, into the outline's mask: the rasterizer's clusters
// again over the depth they wrote (virtual_overlay_body.glsl).
void OpenGLRenderSystem::drawVirtualOverlay(bool mask)
{
    const OpenGLLinkedProgram* program = m_programs ? m_programs->get("virtual_overlay") : nullptr;
    const GLuint buffers[5] = {
        m_compute.buffer(m_virtualDraw.vertices), m_compute.buffer(m_virtualDraw.clusters), m_compute.buffer(m_virtualDraw.links),
        m_compute.buffer(m_virtualDraw.instances), m_compute.buffer(m_virtualDraw.visible)};
    bool ready = program && m_width > 0 && m_height > 0 && (!mask || m_targets.outlineReady());
    for (const GLuint buffer : buffers)
    {
        ready = ready && buffer != 0;
    }
    if (!ready)
    {
        return;
    }
    const GLboolean scissor = glIsEnabled(GL_SCISSOR_TEST);
    const GLboolean blend = glIsEnabled(GL_BLEND);
    const GLboolean stencil = glIsEnabled(GL_STENCIL_TEST);
    const GLboolean depthTest = glIsEnabled(GL_DEPTH_TEST);
    const GLboolean cull = glIsEnabled(GL_CULL_FACE);
    GLint cullFace = GL_BACK;
    glGetIntegerv(GL_CULL_FACE_MODE, &cullFace);
    GLint depthFunc = GL_GEQUAL;
    glGetIntegerv(GL_DEPTH_FUNC, &depthFunc);
    GLboolean depthMask = GL_TRUE;
    glGetBooleanv(GL_DEPTH_WRITEMASK, &depthMask);
    GLint drawFbo = 0;
    glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING, &drawFbo);
    GLint viewport[4] = {0, 0, m_width, m_height};
    glGetIntegerv(GL_VIEWPORT, viewport);
    glDisable(GL_SCISSOR_TEST);
    glDisable(GL_STENCIL_TEST);
    if (mask)
    {
        glBindFramebuffer(GL_FRAMEBUFFER, m_targets.outlineFbo());
        glDrawBuffer(GL_COLOR_ATTACHMENT0);
        if (!m_outlineMasked)
        {
            // No mesh has an outline this frame: the mask still holds the last one's.
            GLfloat clearColor[4] = {0.f, 0.f, 0.f, 0.f};
            glGetFloatv(GL_COLOR_CLEAR_VALUE, clearColor);
            glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
            glClearColor(0.f, 0.f, 0.f, 0.f);
            glClear(GL_COLOR_BUFFER_BIT);
            glClearColor(clearColor[0], clearColor[1], clearColor[2], clearColor[3]);
        }
        glDisable(GL_BLEND);
    }
    else
    {
        // As the transparent pass binds it: the lit picture over the scene's depth.
        glBindFramebuffer(GL_FRAMEBUFFER, m_targets.hdrFbo());
        glFramebufferTexture2D(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_TEXTURE_2D, 0, 0);
        glFramebufferTexture2D(GL_FRAMEBUFFER, GL_DEPTH_STENCIL_ATTACHMENT, GL_TEXTURE_2D, m_targets.depthId(), 0);
        glDrawBuffer(GL_COLOR_ATTACHMENT0);
        for (int unit = 0; unit < 4; ++unit)
        {
            glActiveTexture(GL_TEXTURE0 + unit);
            glBindTexture(GL_TEXTURE_2D, 0);
        }
        glActiveTexture(GL_TEXTURE0);
        glEnable(GL_BLEND);
        glBlendEquation(GL_FUNC_ADD);
        glBlendFunc(GL_ONE, GL_ONE);
    }
    glViewport(0, 0, m_width, m_height);
    glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
    glEnable(GL_DEPTH_TEST);
    const GLboolean polygonOffset = glIsEnabled(GL_POLYGON_OFFSET_FILL);
    if (mask)
    {
        // The mask is drawn without the frame's jitter (the ring is drawn on the resolved
        // picture) over a depth that has it, so it is brought a little nearer and passes
        // where it is at least as near, as a mesh's mask (drawOutlineMask).
        glDepthFunc(GL_GEQUAL);
        glEnable(GL_POLYGON_OFFSET_FILL);
        glPolygonOffset(2.f, 16.f);
    }
    else
    {
        glDepthFunc(GL_EQUAL);
    }
    glDepthMask(GL_FALSE);
    // The side that faces the view, whatever the material: as a mesh's highlight and mask.
    glEnable(GL_CULL_FACE);
    glCullFace(GL_BACK);
    for (GLuint i = 0; i < 5; ++i)
    {
        glBindBufferBase(GL_SHADER_STORAGE_BUFFER, i, buffers[i]);
    }
    glBindVertexArray(m_fullscreenVao);
    glBindBuffer(GL_DRAW_INDIRECT_BUFFER, buffers[4]);
    const float params[4] = {mask ? 4.f : 10.f, mask ? m_taaJitterNdc[0] : 0.f, mask ? m_taaJitterNdc[1] : 0.f, -1.f};
    const float size[4] = {
        static_cast<float>(m_virtualDraw.width), static_cast<float>(m_virtualDraw.height), 1.f,
        static_cast<float>(m_virtualDraw.hardwareFirst)};
    program->bind();
    program->setUniform4fv("uVirtualParams", params, 1);
    program->setUniform4fv("uVirtualSize", size, 1);
    glDrawArraysIndirect(GL_TRIANGLES, reinterpret_cast<const void*>(m_virtualDraw.hardwareArgs));
    recordPassDraw();
    glBindBuffer(GL_DRAW_INDIRECT_BUFFER, 0);
    for (GLuint i = 0; i < 5; ++i)
    {
        glBindBufferBase(GL_SHADER_STORAGE_BUFFER, i, 0);
    }
    glBindVertexArray(0);
    if (mask)
    {
        m_outlineMasked = true;
        if (!polygonOffset)
        {
            glDisable(GL_POLYGON_OFFSET_FILL);
        }
    }
    else
    {
        glFramebufferTexture2D(GL_FRAMEBUFFER, GL_DEPTH_STENCIL_ATTACHMENT, GL_TEXTURE_2D, 0, 0);
    }
    glDepthMask(depthMask);
    glDepthFunc(static_cast<GLenum>(depthFunc));
    glCullFace(static_cast<GLenum>(cullFace));
    const auto put = [](GLenum what, GLboolean on) {
        if (on)
        {
            glEnable(what);
        }
        else
        {
            glDisable(what);
        }
    };
    put(GL_BLEND, blend);
    put(GL_STENCIL_TEST, stencil);
    put(GL_DEPTH_TEST, depthTest);
    put(GL_CULL_FACE, cull);
    put(GL_SCISSOR_TEST, scissor);
    glBindFramebuffer(GL_FRAMEBUFFER, static_cast<GLuint>(drawFbo));
    glViewport(viewport[0], viewport[1], viewport[2], viewport[3]);
}

void OpenGLRenderSystem::drawVirtualGeometry(const VirtualGeometryDraw& draw)
{
    if (!m_computeReady || draw.materialCount == 0 || !draw.materials || draw.width != m_width || draw.height != m_height)
    {
        return;
    }
    m_virtualDraw = draw;
    m_virtualMaterials.assign(draw.materials, draw.materials + draw.materialCount);
    m_virtualDraw.materials = nullptr;
    m_virtualTwoSided = false;
    for (const VirtualGeometryMaterial& entry : m_virtualMaterials)
    {
        m_virtualTwoSided = m_virtualTwoSided || entry.doubleSided;
    }
    m_virtualPending = true;
}

// The G-buffer's depths into a compute buffer, a float a pixel and pitch of them a row. A
// read of the framebuffer into the buffer stalls the frame, so a fragment shader does it: a
// triangle over the picture, drawn into a framebuffer with nothing attached, each fragment
// writing its pixel's depth (virtual_scene_depth.frag).
bool OpenGLRenderSystem::copySceneDepth(GLuint buffer, std::uint32_t pitch)
{
    const OpenGLLinkedProgram* program = m_programs ? m_programs->get("virtual_scene_depth") : nullptr;
    if (!program || m_targets.depthId() == 0 || m_width <= 0 || m_height <= 0)
    {
        if (!m_sceneDepthLogged)
        {
            m_sceneDepthLogged = true;
            logError("The meshes' depths cannot be handed to the virtual geometry; its clusters are hidden by each other alone");
        }
        return false;
    }
    if (m_sceneDepthFbo == 0)
    {
        glGenFramebuffers(1, &m_sceneDepthFbo);
        m_sceneDepthFboWidth = m_sceneDepthFboHeight = 0;
    }
    glBindFramebuffer(GL_FRAMEBUFFER, m_sceneDepthFbo);
    if (m_sceneDepthFboWidth != m_width || m_sceneDepthFboHeight != m_height)
    {
        glFramebufferParameteri(GL_FRAMEBUFFER, GL_FRAMEBUFFER_DEFAULT_WIDTH, m_width);
        glFramebufferParameteri(GL_FRAMEBUFFER, GL_FRAMEBUFFER_DEFAULT_HEIGHT, m_height);
        glFramebufferParameteri(GL_FRAMEBUFFER, GL_FRAMEBUFFER_DEFAULT_SAMPLES, 0);
        m_sceneDepthFboWidth = m_width;
        m_sceneDepthFboHeight = m_height;
    }
    if (glCheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE)
    {
        glBindFramebuffer(GL_FRAMEBUFFER, m_targets.geometryFbo());
        if (!m_sceneDepthLogged)
        {
            m_sceneDepthLogged = true;
            logError("The meshes' depths cannot be handed to the virtual geometry; its clusters are hidden by each other alone");
        }
        return false;
    }
    glViewport(0, 0, m_width, m_height);
    glDisable(GL_DEPTH_TEST);
    glDisable(GL_STENCIL_TEST);
    glDisable(GL_CULL_FACE);
    glDisable(GL_BLEND);
    glDepthMask(GL_FALSE);
    program->bind();
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, m_targets.depthId());
    glBindSampler(0, 0);
    program->setUniform("uDepth", 0);
    program->setUniform("uPitch", static_cast<int>(pitch));
    glBindBufferBase(GL_SHADER_STORAGE_BUFFER, 1, buffer);
    glBindVertexArray(m_fullscreenVao);
    glDrawArrays(GL_TRIANGLES, 0, 3);
    glBindVertexArray(0);
    glBindBufferBase(GL_SHADER_STORAGE_BUFFER, 1, 0);
    // What the fragments wrote is there for the compute programs.
    glMemoryBarrier(GL_SHADER_STORAGE_BARRIER_BIT);
    glDepthMask(GL_TRUE);
    glBindFramebuffer(GL_FRAMEBUFFER, m_targets.geometryFbo());
    recordPassDraw();
    return true;
}

void OpenGLRenderSystem::drawVirtual()
{
    m_virtualOverlay = false;
    m_virtualOutline = false;
    if (!m_virtualPending)
    {
        return;
    }
    m_virtualPending = false;
    const OpenGLLinkedProgram* resolve = m_programs ? m_programs->get("virtual_resolve") : nullptr;
    const OpenGLLinkedProgram* hardware = m_programs ? m_programs->get("virtual_hw") : nullptr;
    const GLuint buffers[7] = {
        m_compute.buffer(m_virtualDraw.vertices), m_compute.buffer(m_virtualDraw.clusters), m_compute.buffer(m_virtualDraw.links),
        m_compute.buffer(m_virtualDraw.instances), m_compute.buffer(m_virtualDraw.visible), m_compute.buffer(m_virtualDraw.depth),
        m_compute.buffer(m_virtualDraw.ids)};
    bool ready = resolve && hardware && m_width > 0 && m_height > 0;
    for (const GLuint buffer : buffers)
    {
        ready = ready && buffer != 0;
    }
    if (!ready)
    {
        m_virtualMaterials.clear();
        return;
    }
    m_virtualOverlay = m_virtualDraw.overlays;
    m_virtualOutline = m_virtualDraw.outlines;
    // The state of the base pass, as the instanced draws set it.
    glBindFramebuffer(GL_FRAMEBUFFER, m_targets.geometryFbo());
    const GLenum targets[] = {GL_COLOR_ATTACHMENT0, GL_COLOR_ATTACHMENT1};
    glDrawBuffers(2, targets);
    glViewport(0, 0, m_width, m_height);
    glEnable(GL_DEPTH_TEST);
    glDepthMask(GL_TRUE);
    glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
    glDisable(GL_BLEND);
    glEnable(GL_STENCIL_TEST);
    glStencilMask(kStencilModelBits | kStencilSkinBit);
    glStencilOp(GL_KEEP, GL_KEEP, GL_REPLACE);
    glStencilFunc(GL_ALWAYS, kStencilModelLit, 0xFF);
    const bool cullWasOn = glIsEnabled(GL_CULL_FACE) == GL_TRUE;
    for (GLuint i = 0; i < 7; ++i)
    {
        glBindBufferBase(GL_SHADER_STORAGE_BUFFER, i, buffers[i]);
    }
    glBindVertexArray(m_fullscreenVao);
    glBindBuffer(GL_DRAW_INDIRECT_BUFFER, buffers[4]);
    for (const VirtualGeometryMaterial& entry : m_virtualMaterials)
    {
        if (!entry.material)
        {
            continue;
        }
        const Material& material = *entry.material;
        // What the G-buffer shader of this material under this style puts beside the
        // albedo and the normal.
        // One rule for every renderer (visualStyleSurfaceMode). The skin's mark is a stencil
        // bit here, which a virtual mesh does not set: its skin is packed as Disney's.
        const char* styled = visualStyleGeometryShader(visualStyle());
        bool readNormal = true;
        const int surfaceMode = visualStyleSurfaceMode(styled ? styled : material.shader().c_str(), &readNormal);
        const float mode = static_cast<float>(surfaceMode == 3 ? 1 : surfaceMode);
        // The alpha is the one under which a pixel is cut out, for the rasterizer's clusters;
        // under 0 for a material that cuts nothing out (virtual_surface_body.glsl).
        const float color[4] = {material.albedoColor().x, material.albedoColor().y, material.albedoColor().z,
                                material.cutout() ? std::max(material.alphaCutoff(), 0.f) : -1.f};
        const float params[4] = {mode, readNormal && material.normal() ? 1.f : 0.f, static_cast<float>(entry.id), -1.f};
        const float size[4] = {
            static_cast<float>(m_virtualDraw.width), static_cast<float>(m_virtualDraw.height), 1.f,
            static_cast<float>(m_virtualDraw.hardwareFirst)};
        Texture* albedo = material.albedo() ? material.albedo() : m_white.get();
        Texture* normal = material.normal() ? material.normal() : m_flatNormal.get();
        Texture* metallic = material.metallicMap() ? material.metallicMap() : scalarTexture(material.metallic());
        Texture* roughness = material.roughnessMap() ? material.roughnessMap() : scalarTexture(material.roughness());
        glActiveTexture(GL_TEXTURE0);
        glBindTexture(GL_TEXTURE_2D, textureId(albedo));
        glActiveTexture(GL_TEXTURE1);
        glBindTexture(GL_TEXTURE_2D, textureId(normal));
        glActiveTexture(GL_TEXTURE2);
        glBindTexture(GL_TEXTURE_2D, textureId(metallic));
        glActiveTexture(GL_TEXTURE3);
        glBindTexture(GL_TEXTURE_2D, textureId(roughness));
        glActiveTexture(GL_TEXTURE0);
        for (const OpenGLLinkedProgram* program : {hardware, resolve})
        {
            program->bind();
            program->setUniform("uAlbedo", 0);
            program->setUniform("uNormal", 1);
            program->setUniform("uMetallic", 2);
            program->setUniform("uRoughness", 3);
            program->setUniform4fv("uVirtualColor", color, 1);
            program->setUniform4fv("uVirtualParams", params, 1);
            program->setUniform4fv("uVirtualSize", size, 1);
            if (program == hardware)
            {
                // The clusters with large triangles, as any mesh of this pass: the side that
                // faces the view, or both of a material that has two.
                if (entry.doubleSided)
                {
                    glDisable(GL_CULL_FACE);
                }
                else
                {
                    glEnable(GL_CULL_FACE);
                }
                glDepthFunc(GL_GEQUAL);
                glDrawArraysIndirect(GL_TRIANGLES, reinterpret_cast<const void*>(m_virtualDraw.hardwareArgs));
            }
            else
            {
                // The pixels of the others, with the depth the compute programs kept.
                glDisable(GL_CULL_FACE);
                glDepthFunc(GL_GREATER);
                glDrawArrays(GL_TRIANGLES, 0, 3);
            }
            recordIndexedDraw(m_frameStats.drawsOpaque, 3);
        }
    }
    glBindBuffer(GL_DRAW_INDIRECT_BUFFER, 0);
    for (GLuint i = 0; i < 7; ++i)
    {
        glBindBufferBase(GL_SHADER_STORAGE_BUFFER, i, 0);
    }
    glBindVertexArray(0);
    if (m_virtualDraw.motion)
    {
        drawVirtualMotion();
        glBindFramebuffer(GL_FRAMEBUFFER, m_targets.geometryFbo());
        glDrawBuffers(2, targets);
        glDepthMask(GL_TRUE);
    }
    glDepthFunc(GL_GEQUAL);
    if (cullWasOn)
    {
        glEnable(GL_CULL_FACE);
    }
    else
    {
        glDisable(GL_CULL_FACE);
    }
    glDisable(GL_STENCIL_TEST);
    glStencilMask(0xFF);
    m_virtualMaterials.clear();
}

void OpenGLRenderSystem::copyDepthForLighting()
{
    if (m_width <= 0 || m_height <= 0 || m_targets.geometryFbo() == 0 || m_targets.depthSampleFbo() == 0)
    {
        return;
    }
    glBindFramebuffer(GL_READ_FRAMEBUFFER, m_targets.geometryFbo());
    glBindFramebuffer(GL_DRAW_FRAMEBUFFER, m_targets.depthSampleFbo());
    glBlitFramebuffer(
        0,
        0,
        m_width,
        m_height,
        0,
        0,
        m_width,
        m_height,
        GL_DEPTH_BUFFER_BIT | GL_STENCIL_BUFFER_BIT,
        GL_NEAREST);
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
}

bool OpenGLRenderSystem::occlusionHides(const OcclusionKey& key, const Aabb& worldBounds) const
{
    const vector3 axis{m_view.m[2], m_view.m[6], m_view.m[10]};
    return m_occlusion.hides(key, worldBounds, m_cameraPos, axis);
}

void OpenGLRenderSystem::pollOcclusionQueries()
{
    for (std::size_t i = 0; i < m_occlusionPending.size();)
    {
        OcclusionSlot& slot = m_occlusionSlots[m_occlusionPending[i]];
        GLuint available = 0;
        glGetQueryObjectuiv(slot.query, GL_QUERY_RESULT_AVAILABLE, &available);
        if (!available)
        {
            ++i;
            continue;
        }
        GLuint passed = 0;
        glGetQueryObjectuiv(slot.query, GL_QUERY_RESULT, &passed);
        slot.pending = false;
        m_occlusion.store(slot.key, passed == 0, slot.box, slot.cameraPos, slot.cameraAxis);
        m_occlusionPending[i] = m_occlusionPending.back();
        m_occlusionPending.pop_back();
    }
}

void OpenGLRenderSystem::releaseIdleOcclusionSlots()
{
    // A draw that stopped asking (destroyed, culled, out of view) gives its query back.
    constexpr std::uint64_t kIdleFrames = 8;
    for (std::uint32_t i = 0; i < m_occlusionSlots.size(); ++i)
    {
        OcclusionSlot& slot = m_occlusionSlots[i];
        if (!slot.active || slot.pending || m_occlusionFrame - slot.lastUsed <= kIdleFrames)
        {
            continue;
        }
        m_occlusionSlotOf.erase(slot.key);
        slot.active = false;
        m_occlusionFree.push_back(i);
    }
}

void OpenGLRenderSystem::issueOcclusionQueries()
{
    if (m_width <= 0 || m_height <= 0 || m_occlusionRequests.empty())
    {
        m_occlusionRequests.clear();
        return;
    }
    const OpenGLLinkedProgram* program = m_programs ? m_programs->get("occlusion_box") : nullptr;
    if (!program)
    {
        m_occlusionRequests.clear();
        return;
    }
    if (!m_occlusionQueriesReady)
    {
        m_occlusionSlots.resize(kMaxOcclusionQueries);
        std::vector<GLuint> ids(kMaxOcclusionQueries);
        glGenQueries(static_cast<GLsizei>(ids.size()), ids.data());
        m_occlusionFree.clear();
        m_occlusionFree.reserve(ids.size());
        for (std::size_t i = 0; i < ids.size(); ++i)
        {
            m_occlusionSlots[i].query = ids[i];
            // Popped from the back: slot 0 goes first.
            m_occlusionFree.push_back(static_cast<std::uint32_t>(ids.size() - 1 - i));
        }
        m_occlusionSlotOf.clear();
        m_occlusionSlotOf.reserve(ids.size());
        m_occlusionPending.clear();
        m_occlusionQueriesReady = true;
    }

    glBindFramebuffer(GL_FRAMEBUFFER, m_targets.geometryFbo());
    const GLenum buffers[] = {GL_COLOR_ATTACHMENT0, GL_COLOR_ATTACHMENT1};
    glDrawBuffers(2, buffers);
    glViewport(0, 0, m_width, m_height);
    glEnable(GL_DEPTH_TEST);
    glDepthFunc(GL_GEQUAL);
    glDepthMask(GL_FALSE);
    glColorMask(GL_FALSE, GL_FALSE, GL_FALSE, GL_FALSE);
    glDisable(GL_STENCIL_TEST);
    const GLboolean cullWas = glIsEnabled(GL_CULL_FACE);
    glDisable(GL_CULL_FACE);
    program->bind();
    program->setUniform("uViewProj", m_rasterViewProj);
    glBindVertexArray(m_fullscreenVao);

    const vector3 axis{m_view.m[2], m_view.m[6], m_view.m[10]};
    const std::size_t tested = std::min(m_occlusionRequests.size(), static_cast<std::size_t>(kMaxOcclusionQueries));
    if (m_occlusionRequests.size() > tested)
    {
        const vector3 camera = m_cameraPos;
        std::nth_element(
            m_occlusionRequests.begin(),
            m_occlusionRequests.begin() + static_cast<std::ptrdiff_t>(tested),
            m_occlusionRequests.end(),
            [&](const OcclusionRequest& a, const OcclusionRequest& b) {
                return occlusionCenterDistanceSquared(camera, a.bounds) >
                       occlusionCenterDistanceSquared(camera, b.bounds);
            });
    }

    for (std::size_t index = 0; index < tested; ++index)
    {
        const OcclusionRequest& request = m_occlusionRequests[index];
        std::uint32_t slotIndex = 0;
        const auto owned = m_occlusionSlotOf.find(request.key);
        if (owned != m_occlusionSlotOf.end())
        {
            slotIndex = owned->second;
        }
        else
        {
            if (m_occlusionFree.empty())
            {
                // Every query is busy with another draw. This one draws untested this frame.
                continue;
            }
            slotIndex = m_occlusionFree.back();
            m_occlusionFree.pop_back();
            m_occlusionSlotOf.emplace(request.key, slotIndex);
        }
        OcclusionSlot& slot = m_occlusionSlots[slotIndex];
        slot.active = true;
        slot.key = request.key;
        slot.lastUsed = m_occlusionFrame;
        if (slot.pending || slot.query == 0)
        {
            // The previous query is still in flight. Its result keeps serving this draw.
            continue;
        }

        Aabb box = request.bounds;
        padOcclusionAabb(box, m_cameraPos);
        program->setUniform("uMin", box.min);
        program->setUniform("uMax", box.max);
        glBeginQuery(GL_ANY_SAMPLES_PASSED, slot.query);
        glDrawArrays(GL_TRIANGLES, 0, 36);
        glEndQuery(GL_ANY_SAMPLES_PASSED);

        slot.pending = true;
        slot.box = box;
        slot.cameraPos = m_cameraPos;
        slot.cameraAxis = axis;
        m_occlusionPending.push_back(slotIndex);
    }

    glBindVertexArray(0);
    if (cullWas)
    {
        glEnable(GL_CULL_FACE);
    }
    glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
    glDepthMask(GL_TRUE);
    glDepthFunc(GL_GEQUAL);
    m_occlusionRequests.clear();
}

void OpenGLRenderSystem::drawDecals()
{
    if (m_decalDraws.empty() || m_width <= 0 || m_height <= 0)
    {
        m_decalDraws.clear();
        return;
    }
    const OpenGLLinkedProgram* program = m_programs ? m_programs->get("decal") : nullptr;
    static bool decalLogged = false;
    if (!program || m_targets.geometryFbo() == 0 || m_targets.depthSampleId() == 0 || m_targets.normalId() == 0)
    {
        if (!decalLogged)
        {
            decalLogged = true;
            logError("Decal shader is missing; decals will not draw");
        }
        m_decalDraws.clear();
        return;
    }

    bool anyNormal = false;
    for (const DecalDraw& draw : m_decalDraws)
    {
        if (draw.normal)
        {
            anyNormal = true;
            break;
        }
    }
    const OpenGLLinkedProgram* normalProgram = m_programs ? m_programs->get("decal_normal") : nullptr;
    const bool drawNormals = anyNormal && normalProgram && m_targets.normalSampleFbo() != 0 &&
                             m_targets.normalSampleId() != 0;
    static bool normalLogged = false;
    if (anyNormal && !drawNormals && !normalLogged)
    {
        normalLogged = true;
        logError("Decal normal shader is missing; normal decals will not draw");
    }
    if (drawNormals)
    {
        // Same format as the g-buffer normal. The normal pass samples this copy
        // while COLOR_ATTACHMENT1 is the draw target.
        glBindFramebuffer(GL_READ_FRAMEBUFFER, m_targets.geometryFbo());
        glReadBuffer(GL_COLOR_ATTACHMENT1);
        glBindFramebuffer(GL_DRAW_FRAMEBUFFER, m_targets.normalSampleFbo());
        glDrawBuffer(GL_COLOR_ATTACHMENT0);
        glBlitFramebuffer(0, 0, m_width, m_height, 0, 0, m_width, m_height, GL_COLOR_BUFFER_BIT, GL_NEAREST);
    }

    glBindFramebuffer(GL_FRAMEBUFFER, m_targets.geometryFbo());
    glDrawBuffer(GL_COLOR_ATTACHMENT0);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT1, GL_TEXTURE_2D, 0, 0);
    glViewport(0, 0, m_width, m_height);
    glEnable(GL_DEPTH_TEST);
    glDepthFunc(GL_LESS);
    glDepthMask(GL_FALSE);
    glDisable(GL_STENCIL_TEST);
    glStencilMask(0);
    const GLboolean cullWas = glIsEnabled(GL_CULL_FACE);
    GLint cullFace = GL_BACK;
    glGetIntegerv(GL_CULL_FACE_MODE, &cullFace);
    glEnable(GL_CULL_FACE);
    glCullFace(GL_FRONT);
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_FALSE);
    glBindVertexArray(m_fullscreenVao);

    for (const DecalDraw& draw : m_decalDraws)
    {
        DecalPush push{};
        if (!fillDecalPush(push, m_rasterViewProj, draw.world, draw.local, draw.color))
        {
            continue;
        }
        program->bind();
        Matrix4 clip;
        std::memcpy(clip.m, push.clipFromUnit, sizeof(clip.m));
        program->setUniform("uClipFromUnit", clip);
        program->setUniform("uInvViewProj", m_invViewProj);
        program->setUniform4fv("uInvX", push.invX, 1);
        program->setUniform4fv("uInvY", push.invY, 1);
        program->setUniform4fv("uInvZ", push.invZ, 1);
        program->setUniform4fv("uColorOpacity", push.colorOpacity, 1);
        program->setUniform("uDepth", 2);
        program->setUniform("uSceneNormal", 3);
        program->setUniform("uAlbedo", 0);
        glActiveTexture(GL_TEXTURE0);
        glBindTexture(GL_TEXTURE_2D, textureId(draw.albedo ? draw.albedo : m_white.get()));
        glActiveTexture(GL_TEXTURE2);
        glBindTexture(GL_TEXTURE_2D, m_targets.depthSampleId());
        glActiveTexture(GL_TEXTURE3);
        glBindTexture(GL_TEXTURE_2D, m_targets.normalId());
        glDrawArrays(GL_TRIANGLES, 0, kDecalBoxVertexCount);
        recordPassDraw();
    }

    glActiveTexture(GL_TEXTURE3);
    glBindTexture(GL_TEXTURE_2D, 0);
    glBindFramebuffer(GL_FRAMEBUFFER, m_targets.geometryFbo());
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT1, GL_TEXTURE_2D, m_targets.normalId(), 0);
    if (drawNormals)
    {
        glDrawBuffer(GL_COLOR_ATTACHMENT1);
        glDisable(GL_BLEND);
        glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
        for (const DecalDraw& draw : m_decalDraws)
        {
            if (!draw.normal)
            {
                continue;
            }
            DecalPush push{};
            if (!fillDecalPush(push, m_rasterViewProj, draw.world, draw.local, draw.color))
            {
                continue;
            }
            normalProgram->bind();
            Matrix4 clip;
            std::memcpy(clip.m, push.clipFromUnit, sizeof(clip.m));
            normalProgram->setUniform("uClipFromUnit", clip);
            normalProgram->setUniform("uInvViewProj", m_invViewProj);
            normalProgram->setUniform4fv("uInvX", push.invX, 1);
            normalProgram->setUniform4fv("uInvY", push.invY, 1);
            normalProgram->setUniform4fv("uInvZ", push.invZ, 1);
            normalProgram->setUniform4fv("uColorOpacity", push.colorOpacity, 1);
            normalProgram->setUniform("uDepth", 2);
            normalProgram->setUniform("uSceneNormal", 3);
            normalProgram->setUniform("uAlbedo", 0);
            normalProgram->setUniform("uNormal", 1);
            glActiveTexture(GL_TEXTURE0);
            glBindTexture(GL_TEXTURE_2D, textureId(draw.albedo ? draw.albedo : m_white.get()));
            glActiveTexture(GL_TEXTURE1);
            glBindTexture(GL_TEXTURE_2D, textureId(draw.normal));
            glActiveTexture(GL_TEXTURE2);
            glBindTexture(GL_TEXTURE_2D, m_targets.depthSampleId());
            glActiveTexture(GL_TEXTURE3);
            glBindTexture(GL_TEXTURE_2D, m_targets.normalSampleId());
            glDrawArrays(GL_TRIANGLES, 0, kDecalBoxVertexCount);
            recordPassDraw();
        }
        glActiveTexture(GL_TEXTURE3);
        glBindTexture(GL_TEXTURE_2D, 0);
        glActiveTexture(GL_TEXTURE1);
        glBindTexture(GL_TEXTURE_2D, 0);
    }
    const GLenum buffers[] = {GL_COLOR_ATTACHMENT0, GL_COLOR_ATTACHMENT1};
    glDrawBuffers(2, buffers);
    glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
    glDisable(GL_BLEND);
    glDepthMask(GL_TRUE);
    glDepthFunc(GL_GEQUAL);
    glStencilMask(0xFF);
    glCullFace(static_cast<GLenum>(cullFace));
    if (!cullWas)
    {
        glDisable(GL_CULL_FACE);
    }
    glBindVertexArray(0);
    m_decalDraws.clear();
}

void OpenGLRenderSystem::endFrame()
{
    if (debugOverdraw())
    {
        const bool shaders = m_programs && m_programs->get("overdraw") && m_programs->get("overdraw_view");
        const bool images = m_textureFactory &&
                            (m_targets.overdrawReady() || m_targets.ensureOverdraw(*m_textureFactory, m_width, m_height));
        if (!shaders || !images)
        {
            static bool logged = false;
            if (!logged)
            {
                logged = true;
                logError("Quad overdraw view is missing");
            }
            setDebugOverdraw(false);
        }
    }
    // The simulation of the frame, before anything reads what it wrote. What the virtual
    // geometry kept for after the frame's meshes runs there when it asked for their depths,
    // and here, after the rest, when it did not.
    const GLuint sceneDepth =
        m_virtualPending && m_virtualDraw.sceneDepth != 0 && m_virtualDraw.sceneDepthPitch >= static_cast<std::uint32_t>(m_width) &&
                m_compute.hasAfterScene()
            ? m_compute.buffer(m_virtualDraw.sceneDepth)
            : 0;
    m_compute.execute();
    if (sceneDepth == 0)
    {
        m_compute.executeAfterScene();
    }
    flushOpaque();
    drawInstanced();
    if (sceneDepth != 0)
    {
        // The meshes are in the G-buffer: their depths go to the buffer and the virtual
        // geometry's programs run. Where the copy cannot be made the buffer keeps nothing,
        // which hides nothing.
        if (!copySceneDepth(sceneDepth, m_virtualDraw.sceneDepthPitch))
        {
            const std::vector<std::uint8_t> nothing(m_compute.bufferBytes(m_virtualDraw.sceneDepth), 0);
            glBindBuffer(GL_SHADER_STORAGE_BUFFER, sceneDepth);
            glBufferSubData(GL_SHADER_STORAGE_BUFFER, 0, static_cast<GLsizeiptr>(nothing.size()), nothing.data());
            glBindBuffer(GL_SHADER_STORAGE_BUFFER, 0);
        }
        m_compute.executeAfterScene();
    }
    drawVirtual();
    if (!debugGBuffer() && !debugOverdraw())
    {
        drawOutlineMask();
        if (m_virtualOutline)
        {
            m_virtualOutline = false;
            drawVirtualOverlay(true);
        }
    }
    else
    {
        m_outlineDraws.clear();
        m_outlineMasked = false;
    }
    issueOcclusionQueries();
    copyDepthForLighting();
    drawDecals();
    for (FramePassId pass : framePasses().passes())
    {
        executePass(pass);
    }
    if (!m_hiddenFrame)
    {
        // The jitter's turn is the shown frames'.
        ++m_taaFrame;
    }

    if (m_compositeToTexture)
    {
        glBindFramebuffer(GL_FRAMEBUFFER, 0);
        glDrawBuffer(GL_BACK);
        glViewport(
            0, 0, m_window ? m_window->width() : m_outputWidth, m_window ? m_window->height() : m_outputHeight);
        glDisable(GL_DEPTH_TEST);
        glClearColor(0.08f, 0.08f, 0.09f, 1.f);
        glClear(GL_COLOR_BUFFER_BIT);
        glClearColor(0.12f, 0.12f, 0.14f, 1.f);
    }
    noteCpuRecordEnd();
}

bool OpenGLRenderSystem::requestPresentedCapture()
{
    m_presentCaptureReady = false;
    m_presentCapture = Image{};
    if (m_outputWidth <= 0 || m_outputHeight <= 0 || m_outputWidth > 8192 || m_outputHeight > 8192)
    {
        m_presentCaptureArmed = false;
        return false;
    }
    m_presentCaptureArmed = true;
    return true;
}

bool OpenGLRenderSystem::requestHiddenCapture()
{
    // With the picture going to a texture (the editor) the back buffer does not hold it.
    if (m_compositeToTexture || !requestPresentedCapture())
    {
        return false;
    }
    m_hiddenFrame = true;
    return true;
}

bool OpenGLRenderSystem::requestHiddenFrameInto(Texture* target)
{
    auto* gpu = target ? static_cast<OpenGLGpuTexture*>(target->gpu()) : nullptr;
    // With the picture going to a texture (the editor) the back buffer does not hold it.
    if (m_compositeToTexture || m_presentCaptureArmed || m_frameTargetBroken || !gpu || gpu->id() == 0 ||
        gpu->sampler() != GpuSamplerMode::ClampLinear || gpu->format() != GpuTextureFormat::RGBA8Srgb || m_outputWidth <= 0 ||
        m_outputHeight <= 0)
    {
        return false;
    }
    m_frameTarget = target;
    m_hiddenFrame = true;
    return true;
}

void OpenGLRenderSystem::blitBackBufferInto(Texture& target)
{
    auto* gpu = static_cast<OpenGLGpuTexture*>(target.gpu());
    if (!gpu || gpu->id() == 0)
    {
        return;
    }
    GLint previousRead = 0;
    GLint previousDraw = 0;
    glGetIntegerv(GL_READ_FRAMEBUFFER_BINDING, &previousRead);
    glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING, &previousDraw);
    const GLboolean srgb = glIsEnabled(GL_FRAMEBUFFER_SRGB);
    const GLboolean scissor = glIsEnabled(GL_SCISSOR_TEST);
    for (int i = 0; i < 8 && glGetError() != GL_NO_ERROR; ++i)
    {
    }
    // The stored values go across as they are: the back buffer holds the encoded picture,
    // and so does the texture.
    if (srgb)
    {
        glDisable(GL_FRAMEBUFFER_SRGB);
    }
    if (scissor)
    {
        glDisable(GL_SCISSOR_TEST);
    }
    // A window with several samples a pixel is brought to one first, at its own size: a
    // copy out of it may neither change the size nor turn the picture over.
    glBindFramebuffer(GL_DRAW_FRAMEBUFFER, 0);
    GLint sampled = 0;
    glGetIntegerv(GL_SAMPLE_BUFFERS, &sampled);
    GLuint source = 0;
    bool copied = true;
    if (sampled > 0)
    {
        if (m_frameResolveFbo == 0)
        {
            glGenFramebuffers(1, &m_frameResolveFbo);
            glGenRenderbuffers(1, &m_frameResolveColor);
        }
        glBindFramebuffer(GL_DRAW_FRAMEBUFFER, m_frameResolveFbo);
        if (m_frameResolveWidth != m_outputWidth || m_frameResolveHeight != m_outputHeight)
        {
            glBindRenderbuffer(GL_RENDERBUFFER, m_frameResolveColor);
            glRenderbufferStorage(GL_RENDERBUFFER, GL_RGBA8, m_outputWidth, m_outputHeight);
            glBindRenderbuffer(GL_RENDERBUFFER, 0);
            glFramebufferRenderbuffer(GL_DRAW_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_RENDERBUFFER, m_frameResolveColor);
            m_frameResolveWidth = m_outputWidth;
            m_frameResolveHeight = m_outputHeight;
        }
        copied = glCheckFramebufferStatus(GL_DRAW_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE;
        if (copied)
        {
            glBindFramebuffer(GL_READ_FRAMEBUFFER, 0);
            glReadBuffer(GL_BACK);
            glBlitFramebuffer(
                0, 0, m_outputWidth, m_outputHeight, 0, 0, m_outputWidth, m_outputHeight, GL_COLOR_BUFFER_BIT, GL_NEAREST);
            copied = glGetError() == GL_NO_ERROR;
            source = m_frameResolveFbo;
        }
    }
    if (copied)
    {
        if (m_frameTargetFbo == 0)
        {
            glGenFramebuffers(1, &m_frameTargetFbo);
        }
        glBindFramebuffer(GL_DRAW_FRAMEBUFFER, m_frameTargetFbo);
        glFramebufferTexture2D(GL_DRAW_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, gpu->id(), 0);
        copied = glCheckFramebufferStatus(GL_DRAW_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE;
        if (copied)
        {
            glBindFramebuffer(GL_READ_FRAMEBUFFER, source);
            glReadBuffer(source == 0 ? GL_BACK : GL_COLOR_ATTACHMENT0);
            // The back buffer's first row is the bottom one, the texture's the top one.
            glBlitFramebuffer(
                0, m_outputHeight, m_outputWidth, 0, 0, 0, target.width(), target.height(), GL_COLOR_BUFFER_BIT, GL_LINEAR);
            copied = glGetError() == GL_NO_ERROR;
        }
        glFramebufferTexture2D(GL_DRAW_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, 0, 0);
    }
    if (scissor)
    {
        glEnable(GL_SCISSOR_TEST);
    }
    if (srgb)
    {
        glEnable(GL_FRAMEBUFFER_SRGB);
    }
    glBindFramebuffer(GL_READ_FRAMEBUFFER, static_cast<GLuint>(previousRead));
    glBindFramebuffer(GL_DRAW_FRAMEBUFFER, static_cast<GLuint>(previousDraw));
    if (!copied)
    {
        // Said once; from now on the picture is read back instead.
        m_frameTargetBroken = true;
        logError("OpenGL: the back buffer could not be copied into a texture; camera screens read their picture back");
    }
}

bool OpenGLRenderSystem::takePresentedCapture(Image& out)
{
    out = Image{};
    m_presentCaptureArmed = false;
    if (!m_presentCaptureReady)
    {
        return false;
    }
    out = std::move(m_presentCapture);
    m_presentCaptureReady = false;
    return !out.empty();
}

bool OpenGLRenderSystem::readPresentedImage(Image& out)
{
    out = Image{};
    const int width = m_outputWidth;
    const int height = m_outputHeight;
    if (width <= 0 || height <= 0 || width > 8192 || height > 8192)
    {
        return false;
    }

    const std::size_t stride = static_cast<std::size_t>(width) * 4u;
    std::vector<std::uint8_t> stored(stride * static_cast<std::size_t>(height));

    GLint previousRead = 0;
    GLint previousBuffer = 0;
    GLint packAlignment = 4;
    glGetIntegerv(GL_READ_FRAMEBUFFER_BINDING, &previousRead);
    glGetIntegerv(GL_READ_BUFFER, &previousBuffer);
    glGetIntegerv(GL_PACK_ALIGNMENT, &packAlignment);
    const GLboolean srgb = glIsEnabled(GL_FRAMEBUFFER_SRGB);
    for (int i = 0; i < 8; ++i)
    {
        if (glGetError() == GL_NO_ERROR)
        {
            break;
        }
    }

    glBindFramebuffer(GL_READ_FRAMEBUFFER, 0);
    glReadBuffer(GL_BACK);
    // An sRGB framebuffer converts to linear while this is on. The PNG keeps
    // the stored encoding, the same bytes the window presents.
    if (srgb)
    {
        glDisable(GL_FRAMEBUFFER_SRGB);
    }
    glPixelStorei(GL_PACK_ALIGNMENT, 1);
    glReadPixels(0, 0, width, height, GL_RGBA, GL_UNSIGNED_BYTE, stored.data());
    const GLenum readError = glGetError();
    glPixelStorei(GL_PACK_ALIGNMENT, packAlignment);
    if (srgb)
    {
        glEnable(GL_FRAMEBUFFER_SRGB);
    }
    glBindFramebuffer(GL_READ_FRAMEBUFFER, static_cast<GLuint>(previousRead));
    glReadBuffer(static_cast<GLenum>(previousBuffer));
    if (readError != GL_NO_ERROR)
    {
        return false;
    }

    out.width = width;
    out.height = height;
    out.format = PixelFormat::RGBA8Srgb;
    out.pixels.resize(stored.size());
    for (int y = 0; y < height; ++y)
    {
        const std::uint8_t* src = stored.data() + static_cast<std::size_t>(height - 1 - y) * stride;
        std::uint8_t* dst = out.pixels.data() + static_cast<std::size_t>(y) * stride;
        std::memcpy(dst, src, stride);
    }
    return true;
}

void OpenGLRenderSystem::present()
{
    if (m_presentCaptureArmed)
    {
        m_presentCaptureArmed = false;
        m_presentCaptureReady = readPresentedImage(m_presentCapture);
        if (!m_presentCaptureReady)
        {
            m_presentCapture = Image{};
        }
    }
    if (m_frameTarget)
    {
        blitBackBufferInto(*m_frameTarget);
        m_frameTarget = nullptr;
    }
    if (m_hiddenFrame)
    {
        // Read from the back buffer and left there: the next frame is drawn over it.
        m_hiddenFrame = false;
        return;
    }
    if (m_window && m_window->native())
    {
        noteCpuPresentBegin();
        SDL_GL_SwapWindow(m_window->native());
        noteCpuPresentEnd();
    }
}

void OpenGLRenderSystem::setVsync(bool enabled)
{
    if (!m_context)
    {
        return;
    }
    SDL_GL_SetSwapInterval(enabled ? 1 : 0);
}

void OpenGLRenderSystem::destroyGpuTextures()
{
    if (m_sceneGrabFbo != 0)
    {
        glDeleteFramebuffers(1, &m_sceneGrabFbo);
        m_sceneGrabFbo = 0;
    }
    m_sceneGrab.reset();
    if (m_indirectFbo != 0)
    {
        glDeleteFramebuffers(1, &m_indirectFbo);
        m_indirectFbo = 0;
    }
    if (m_indirectHistoryFbo != 0)
    {
        glDeleteFramebuffers(1, &m_indirectHistoryFbo);
        m_indirectHistoryFbo = 0;
    }
    m_indirect.reset();
    m_indirectHistory.reset();
    m_indirectValid = false;
    if (m_sideIndirectHistoryFbo != 0)
    {
        glDeleteFramebuffers(1, &m_sideIndirectHistoryFbo);
        m_sideIndirectHistoryFbo = 0;
    }
    m_sideIndirectHistory.reset();
    m_sideIndirectValid = false;
    if (m_sceneDepthFbo != 0)
    {
        glDeleteFramebuffers(1, &m_sceneDepthFbo);
        m_sceneDepthFbo = 0;
    }
    if (m_shaftsFbo != 0)
    {
        glDeleteFramebuffers(1, &m_shaftsFbo);
        m_shaftsFbo = 0;
    }
    m_shafts.reset();
    m_shaftsFog.reset();
    clearScalarTextures();
    m_white.reset();
    m_occlusionWhite.reset();
    m_bentBlack.reset();
    m_skyBlankCube.reset();
    m_flatNormal.reset();
    releaseFogResources();
    m_transparentSprite.reset();
    m_gradeLut.reset();
    m_neutralGradeLut.reset();
    m_transparentQuad.reset();
}

bool OpenGLRenderSystem::ensureShadowMatrixBuffer()
{
    if (m_shadowMatrices)
    {
        return true;
    }
    if (!m_bufferFactory)
    {
        return false;
    }
    static_assert(sizeof(Matrix4) == 64, "ShadowMatrices std140 expects a tightly packed mat4");
    m_shadowMatrices.reset(m_bufferFactory->create(GpuBufferUsage::Uniform, GpuBufferAccess::Dynamic));
    static_assert(sizeof(m_shadowTile) == sizeof(float) * 4u * kShadowAtlasMaps, "one vec4 a tile");
    const std::size_t bytes = sizeof(m_shadowMatrix) + sizeof(m_shadowTile) + sizeof(m_shadowParams);
    if (!m_shadowMatrices || !m_shadowMatrices->allocate(bytes))
    {
        m_shadowMatrices.reset();
        logError("Failed to allocate the shadow matrices and tiles");
        return false;
    }
    return true;
}

bool OpenGLRenderSystem::bindLightBlock()
{
    // Five vec4 arrays of kMaxLights, in the order of light_block.glsl.
    constexpr std::size_t kArrayBytes = sizeof(float) * 4u * static_cast<std::size_t>(kMaxLights);
    if (!m_lightBlock)
    {
        if (!m_bufferFactory)
        {
            return false;
        }
        GLint maxBlock = 0;
        glGetIntegerv(GL_MAX_UNIFORM_BLOCK_SIZE, &maxBlock);
        if (static_cast<std::size_t>(maxBlock) < kArrayBytes * 5u)
        {
            logError("OpenGL uniform block limit is below the light block size");
            return false;
        }
        m_lightBlock.reset(m_bufferFactory->create(GpuBufferUsage::Uniform, GpuBufferAccess::Dynamic));
        if (!m_lightBlock || !m_lightBlock->allocate(kArrayBytes * 5u))
        {
            m_lightBlock.reset();
            logError("Failed to allocate the light block");
            return false;
        }
        m_lightBlockDirty = true;
    }
    if (m_lightBlockDirty)
    {
        m_lightBlockDirty = false;
        const float* arrays[5] = {
            &m_lightPosType[0][0], &m_lightColorIntensity[0][0], &m_lightDirRange[0][0], &m_lightSpot[0][0],
            &m_lightShadow[0][0]};
        const std::size_t used = sizeof(float) * 4u * static_cast<std::size_t>(m_lightCount);
        for (int i = 0; used > 0 && i < 5; ++i)
        {
            m_lightBlock->write(arrays[i], used, kArrayBytes * static_cast<std::size_t>(i));
        }
    }
    const auto* buffer = static_cast<const OpenGLGpuBuffer*>(m_lightBlock.get());
    glBindBufferBase(GL_UNIFORM_BUFFER, 2, buffer->id());
    return true;
}

bool OpenGLRenderSystem::bindLightClusters(const OpenGLLinkedProgram* program)
{
    if (!program)
    {
        return false;
    }
    if (!m_clusterBuffer)
    {
        glGenBuffers(1, &m_clusterBuffer);
        glGenTextures(1, &m_clusterTexture);
        if (!m_clusterBuffer || !m_clusterTexture)
        {
            logError("Failed to create the light cluster buffer");
            return false;
        }
        glBindBuffer(GL_TEXTURE_BUFFER, m_clusterBuffer);
        glBufferData(GL_TEXTURE_BUFFER, sizeof(std::uint32_t) * kClusterHeaderWords, nullptr, GL_STREAM_DRAW);
        glBindTexture(GL_TEXTURE_BUFFER, m_clusterTexture);
        glTexBuffer(GL_TEXTURE_BUFFER, GL_R32UI, m_clusterBuffer);
    }
    if (!m_clustersBuilt)
    {
        // Once per lighting pass. The shader rebuilds the world position with the inverse of
        // m_projection * m_view, which is what the grid is laid over.
        m_clustersBuilt = true;
        buildLightClusters(m_lights, m_lightCount, m_view, m_projection, m_clusterWords, m_clusterScratch);
        glBindBuffer(GL_TEXTURE_BUFFER, m_clusterBuffer);
        glBufferData(
            GL_TEXTURE_BUFFER,
            static_cast<GLsizeiptr>(m_clusterWords.size() * sizeof(std::uint32_t)),
            m_clusterWords.data(),
            GL_STREAM_DRAW);
        glBindBuffer(GL_TEXTURE_BUFFER, 0);
    }
    glActiveTexture(GL_TEXTURE6);
    glBindTexture(GL_TEXTURE_BUFFER, m_clusterTexture);
    program->setUniform("uLightClusters", 6);
    glActiveTexture(GL_TEXTURE0);
    return true;
}

bool OpenGLRenderSystem::ensureSkinRing()
{
    if (m_skinRing && m_skinStride > 0)
    {
        return true;
    }
    if (!m_bufferFactory || !m_context)
    {
        return false;
    }

    GLint alignment = 1;
    glGetIntegerv(GL_UNIFORM_BUFFER_OFFSET_ALIGNMENT, &alignment);
    if (alignment < 1)
    {
        alignment = 1;
    }
    m_skinStride = skinPaletteStride(static_cast<std::uint32_t>(alignment));
    const std::size_t bytes = static_cast<std::size_t>(kMaxSkinDraws) * m_skinStride;
    m_skinRing.reset(m_bufferFactory->create(GpuBufferUsage::Uniform, GpuBufferAccess::Dynamic));
    if (!m_skinRing || !m_skinRing->allocate(bytes))
    {
        m_skinRing.reset();
        m_skinStride = 0;
        logError("Failed to allocate the skin palette ring");
        return false;
    }
    const SkinPaletteBlock empty{};
    m_skinRing->write(&empty, sizeof(empty), 0);
    m_skinCursor = 1;
    return true;
}

std::uint32_t OpenGLRenderSystem::uploadSkin(const Matrix4* palette, std::uint32_t count)
{
    if (!palette || count == 0)
    {
        return 0;
    }
    if (!ensureSkinRing())
    {
        return 0;
    }
    if (count > kMaxSkinBones)
    {
        if (!m_skinBoneOverflow)
        {
            logError("Skin palette exceeds %u bones; extra bones are dropped", kMaxSkinBones);
            m_skinBoneOverflow = true;
        }
        count = kMaxSkinBones;
    }
    if (m_skinCursor >= kMaxSkinDraws)
    {
        if (!m_skinDrawOverflow)
        {
            logError("Skin palette ring is full (%u draws); later skinned draws use bind pose", kMaxSkinDraws - 1);
            m_skinDrawOverflow = true;
        }
        noteSkinDrawOverflow();
        return 0;
    }

    SkinPaletteBlock block;
    fillSkinPaletteBlock(block, palette, count);
    const std::uint32_t offset = m_skinCursor * m_skinStride;
    m_skinRing->write(&block, sizeof(block), offset);
    ++m_skinCursor;
    return offset;
}

void OpenGLRenderSystem::bindSkin(std::uint32_t byteOffset)
{
    if (!ensureSkinRing())
    {
        return;
    }
    const auto* buffer = static_cast<const OpenGLGpuBuffer*>(m_skinRing.get());
    glBindBufferRange(GL_UNIFORM_BUFFER, 0, buffer->id(), byteOffset, m_skinStride);
}

void OpenGLRenderSystem::bindPrevSkin(std::uint32_t byteOffset)
{
    if (!ensureSkinRing())
    {
        return;
    }
    const auto* buffer = static_cast<const OpenGLGpuBuffer*>(m_skinRing.get());
    glBindBufferRange(GL_UNIFORM_BUFFER, 3, buffer->id(), byteOffset, m_skinStride);
}

void OpenGLRenderSystem::shutdown()
{
    if (m_context)
    {
        if (m_occlusionQueriesReady)
        {
            std::vector<GLuint> ids;
            ids.reserve(m_occlusionSlots.size());
            for (const OcclusionSlot& slot : m_occlusionSlots)
            {
                if (slot.query != 0)
                {
                    ids.push_back(slot.query);
                }
            }
            if (!ids.empty())
            {
                glDeleteQueries(static_cast<GLsizei>(ids.size()), ids.data());
            }
            m_occlusionSlots.clear();
            m_occlusionQueriesReady = false;
            m_occlusionSlotOf.clear();
            m_occlusionFree.clear();
            m_occlusionPending.clear();
            m_occlusion.clear();
        }
        m_meshes.reset();
        m_skinRing.reset();
        m_shadowMatrices.reset();
        m_lightBlock.reset();
        destroyGpuTextures();
        m_compute.destroy();
        m_computeReady = false;
        m_batchedPrograms.clear();
        m_programs.reset();
        destroyUiPassTarget();
        destroyMeshPreview();
        destroyGBuffer();
        m_programFactory.reset();
        m_bufferFactory.reset();
        m_textureFactory.reset();

        if (m_uploadContext)
        {
            SDL_GL_DeleteContext(m_uploadContext);
            m_uploadContext = nullptr;
        }
        SDL_GL_DeleteContext(m_context);
        m_context = nullptr;
    }

    m_window = nullptr;
}

} // namespace mh
