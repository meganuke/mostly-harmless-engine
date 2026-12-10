#include "MostlyHarmless/UiVideo.h"

#include "MostlyHarmless/Log.h"
#include "MostlyHarmless/RenderSystem.h"
#include "MostlyHarmless/Texture.h"
#include "MostlyHarmless/UiGeometry.h"

#include <algorithm>

namespace mh::ui
{

const char* videoFitName(VideoFit fit)
{
    switch (fit)
    {
    case VideoFit::Stretch:
        return "stretch";
    case VideoFit::Cover:
        return "cover";
    case VideoFit::Contain:
    default:
        return "contain";
    }
}

bool parseVideoFit(const std::string& name, VideoFit& fit)
{
    if (name == "stretch")
    {
        fit = VideoFit::Stretch;
        return true;
    }
    if (name == "contain")
    {
        fit = VideoFit::Contain;
        return true;
    }
    if (name == "cover")
    {
        fit = VideoFit::Cover;
        return true;
    }
    return false;
}

VideoWidget::VideoWidget() = default;

VideoWidget::~VideoWidget()
{
    m_stream.releaseTexture();
}

bool VideoWidget::load(const std::string& file, RenderSystem& renderSystem)
{
    m_file = file;
    m_renderSystem = &renderSystem;
    m_started = false;
    m_timed = false;
    setTexture(nullptr);
    m_stream.releaseTexture();
    m_stream.close();
    if (file.empty() || !m_stream.open(file))
    {
        markContentDirty();
        return false;
    }
    // The widget has no atlas of sprites: its batch is the video's picture, made on the first
    // update (the main thread: a document may be read on the scene loader's).
    atlas = nullptr;
    markContentDirty();
    return true;
}

void VideoWidget::setFit(VideoFit fit)
{
    if (fit != m_fit)
    {
        m_fit = fit;
        markContentDirty();
    }
}

void VideoWidget::prepareGeometryUpdate()
{
    if (!m_stream.isOpen() || !m_renderSystem)
    {
        return;
    }
    const auto now = std::chrono::steady_clock::now();
    float dt = 0.f;
    if (m_timed)
    {
        dt = std::min(std::chrono::duration<float>(now - m_last).count(), 0.25f);
    }
    m_last = now;
    m_timed = true;
    if (!m_started && m_autoplay)
    {
        m_started = true;
        m_stream.play();
    }
    m_stream.update(dt);
    // The same texture with a new picture: the geometry stays.
    Texture* picture = m_stream.texture(*m_renderSystem);
    if (picture != texture)
    {
        setTexture(picture);
    }
    if (!picture)
    {
        logError("UI video %s: no texture for it", m_file.c_str());
        m_stream.close();
    }
}

void VideoWidget::onFill(Geometry& g)
{
    if (!m_stream.isOpen() || !texture || w <= 0.f || h <= 0.f || m_stream.width() <= 0 || m_stream.height() <= 0)
    {
        return;
    }
    const float videoW = static_cast<float>(m_stream.width());
    const float videoH = static_cast<float>(m_stream.height());
    float x0 = 0.f;
    float y0 = 0.f;
    float x1 = w;
    float y1 = h;
    // The texture's first row is its top; the UI's y goes up.
    float u0 = 0.f;
    float v0 = 1.f;
    float u1 = 1.f;
    float v1 = 0.f;
    if (m_fit == VideoFit::Contain)
    {
        const float scale = std::min(w / videoW, h / videoH);
        const float drawnW = videoW * scale;
        const float drawnH = videoH * scale;
        x0 = (w - drawnW) * 0.5f;
        y0 = (h - drawnH) * 0.5f;
        x1 = x0 + drawnW;
        y1 = y0 + drawnH;
    }
    else if (m_fit == VideoFit::Cover)
    {
        const float scale = std::max(w / videoW, h / videoH);
        const float cutU = (1.f - w / (videoW * scale)) * 0.5f;
        const float cutV = (1.f - h / (videoH * scale)) * 0.5f;
        u0 = cutU;
        u1 = 1.f - cutU;
        v0 = 1.f - cutV;
        v1 = cutV;
    }
    g.verts.push_back({x0, y0, 0.f});
    g.verts.push_back({x1, y0, 0.f});
    g.verts.push_back({x1, y1, 0.f});
    g.verts.push_back({x0, y1, 0.f});
    g.uvs.push_back({u0, v0});
    g.uvs.push_back({u1, v0});
    g.uvs.push_back({u1, v1});
    g.uvs.push_back({u0, v1});
    for (int i = 0; i < 4; ++i)
    {
        g.cols.push_back(color);
        g.alphas.push_back(alpha);
    }
}

} // namespace mh::ui
