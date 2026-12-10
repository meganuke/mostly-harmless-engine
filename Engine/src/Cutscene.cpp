#include "MostlyHarmless/Cutscene.h"

#include "MostlyHarmless/Image.h"
#include "MostlyHarmless/Input.h"
#include "MostlyHarmless/InputMap.h"
#include "MostlyHarmless/Log.h"
#include "MostlyHarmless/Matrix4.h"
#include "MostlyHarmless/RenderSystem.h"
#include "MostlyHarmless/Texture.h"

#include <algorithm>
#include <utility>

namespace mh
{
namespace
{
// A Y-up quad in pixels. v = 0 is the picture's first row (drawUi samples the upload as is).
void placeQuad(Mesh& mesh, float x0, float y0, float x1, float y1, const vector3& color)
{
    std::vector<Vertex> vertices(4);
    const float corner[4][4] = {{x0, y0, 0.f, 1.f}, {x1, y0, 1.f, 1.f}, {x1, y1, 1.f, 0.f}, {x0, y1, 0.f, 0.f}};
    for (int i = 0; i < 4; ++i)
    {
        Vertex& vertex = vertices[static_cast<std::size_t>(i)];
        vertex.position = {corner[i][0], corner[i][1], 0.f};
        vertex.texCoord = {corner[i][2], corner[i][3]};
        vertex.normal = {0.f, 0.f, 1.f};
        vertex.color = color;
        vertex.alpha = 1.f;
    }
    mesh.setVertices(std::move(vertices));
    if (mesh.indexCount() != 6)
    {
        mesh.setIndices({0u, 1u, 2u, 0u, 2u, 3u});
    }
}
} // namespace

CutscenePlayer::CutscenePlayer() = default;

CutscenePlayer::~CutscenePlayer()
{
    releaseGpu();
}

bool CutscenePlayer::play(
    const std::string& clip,
    const CutsceneOptions& options,
    std::function<void(bool skipped)> onFinished)
{
    if (m_playing)
    {
        finish(true);
    }
    if (!m_stream.open(clip))
    {
        logError("Cutscene: %s cannot be played", clip.c_str());
        return false;
    }
    m_clip = clip;
    m_options = options;
    m_options.volume = std::clamp(m_options.volume, 0.f, 1.f);
    m_options.skipDelay = std::max(0.f, m_options.skipDelay);
    m_onFinished = std::move(onFinished);
    m_elapsed = 0.f;
    m_stream.setLoop(false);
    m_stream.setVolume(m_options.volume);
    m_stream.setBus(m_options.bus);
    m_stream.play();
    m_playing = true;
    logInfo("Cutscene: %s (%.1f s)", clip.c_str(), m_stream.duration());
    return true;
}

void CutscenePlayer::stop()
{
    if (m_playing)
    {
        finish(true);
    }
}

double CutscenePlayer::time() const
{
    return m_playing ? m_stream.time() : 0.0;
}

double CutscenePlayer::duration() const
{
    return m_playing ? m_stream.duration() : 0.0;
}

bool CutscenePlayer::skipPressed(const InputMap* actions, const Input* device) const
{
    if (actions && !m_options.skipAction.empty() && actions->pressed(m_options.skipAction.c_str()))
    {
        return true;
    }
    if (!device)
    {
        return false;
    }
    return device->wasPressed(Key::Escape) || device->wasPressed(Key::Return) || device->wasPressed(Key::Space) ||
           device->wasMousePressed(MouseButton::Left) || device->wasGamepadPressed(GamepadButton::A) ||
           device->wasGamepadPressed(GamepadButton::B) || device->wasGamepadPressed(GamepadButton::Start);
}

void CutscenePlayer::update(float dt, const InputMap* actions, const Input* device)
{
    if (!m_playing)
    {
        return;
    }
    m_elapsed += std::max(0.f, dt);
    if (m_options.skippable && m_elapsed >= m_options.skipDelay && skipPressed(actions, device))
    {
        finish(true);
        return;
    }
    m_stream.update(dt);
    if (m_stream.finished())
    {
        finish(false);
    }
}

void CutscenePlayer::prepare(RenderSystem& renderSystem)
{
    if (!m_playing)
    {
        return;
    }
    m_stream.texture(renderSystem);
    if (!m_white || m_whiteRenderer != &renderSystem)
    {
        if (m_white && m_whiteRenderer)
        {
            m_whiteRenderer->forgetTexture(m_white.get());
        }
        Image white;
        white.width = 1;
        white.height = 1;
        white.format = PixelFormat::RGBA8Srgb;
        white.pixels = {255, 255, 255, 255};
        m_white = renderSystem.createTexture(white, GpuSamplerMode::ClampLinear);
        m_whiteRenderer = m_white ? &renderSystem : nullptr;
    }
}

void CutscenePlayer::submit(RenderSystem& renderSystem, int width, int height)
{
    if (!m_playing || width <= 0 || height <= 0)
    {
        return;
    }
    Texture* texture = m_stream.currentTexture();
    if (!texture)
    {
        return;
    }
    const float frameW = static_cast<float>(width);
    const float frameH = static_cast<float>(height);
    const float videoW = static_cast<float>(std::max(m_stream.width(), 1));
    const float videoH = static_cast<float>(std::max(m_stream.height(), 1));
    const float scale = std::min(frameW / videoW, frameH / videoH);
    const float x0 = (frameW - videoW * scale) * 0.5f;
    const float y0 = (frameH - videoH * scale) * 0.5f;
    placeQuad(m_back, 0.f, 0.f, frameW, frameH, m_options.background);
    placeQuad(m_picture, x0, y0, x0 + videoW * scale, y0 + videoH * scale, {1.f, 1.f, 1.f});
    const Matrix4 projection = Matrix4::ortho(0.f, frameW, 0.f, frameH, -1.f, 1.f);
    if (m_white)
    {
        renderSystem.drawUi(m_back, m_white.get(), projection, nullptr);
    }
    renderSystem.drawUi(m_picture, texture, projection, nullptr);
}

void CutscenePlayer::releaseGpu()
{
    m_stream.releaseTexture();
    if (m_white && m_whiteRenderer)
    {
        m_whiteRenderer->forgetTexture(m_white.get());
    }
    m_white.reset();
    m_whiteRenderer = nullptr;
}

void CutscenePlayer::finish(bool skipped)
{
    m_playing = false;
    m_stream.close();
    std::function<void(bool)> callback = std::move(m_onFinished);
    m_onFinished = {};
    logInfo("Cutscene: %s %s", m_clip.c_str(), skipped ? "skipped" : "ended");
    if (callback)
    {
        callback(skipped);
    }
}

} // namespace mh
