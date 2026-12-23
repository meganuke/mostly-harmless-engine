#include "MostlyHarmless/UiPuppet.h"

#include "MostlyHarmless/Image.h"
#include "MostlyHarmless/ImageImporter.h"
#include "MostlyHarmless/Log.h"
#include "MostlyHarmless/Paths.h"
#include "MostlyHarmless/PuppetAsset.h"
#include "MostlyHarmless/RenderSystem.h"
#include "MostlyHarmless/Texture.h"

#include <algorithm>

namespace mh::ui
{

PuppetWidget::PuppetWidget() = default;

PuppetWidget::~PuppetWidget()
{
    if (m_atlas && m_renderSystem)
    {
        m_renderSystem->forgetTexture(m_atlas.get());
    }
}

bool PuppetWidget::load(const std::string& file, RenderSystem& renderSystem)
{
    m_file = file;
    m_asset.reset();
    if (m_atlas && m_renderSystem)
    {
        m_renderSystem->forgetTexture(m_atlas.get());
    }
    m_atlas.reset();
    m_renderSystem = &renderSystem;
    setTexture(nullptr);
    m_filled = false;
    if (file.empty())
    {
        return false;
    }
    std::shared_ptr<const PuppetAsset> asset = PuppetAsset::shared(file);
    if (!asset)
    {
        return false;
    }
    Image image;
    if (asset->texture().empty() && asset->hasShapes())
    {
        // Shapes alone: no atlas, and white is all they need of one.
        image.width = 1;
        image.height = 1;
        image.pixels.assign(4, 255);
    }
    else
    {
        const std::filesystem::path atlasPath = resolveResourcePath(asset->texture());
        if (asset->texture().empty() || !loadImage(atlasPath, image, ColorSpace::sRGB) || image.empty())
        {
            logError("UI puppet %s: its atlas '%s' could not be read", file.c_str(), asset->texture().c_str());
            return false;
        }
    }
    m_atlas = renderSystem.createTexture(image, GpuSamplerMode::ClampLinear);
    if (!m_atlas)
    {
        logError("UI puppet %s: no texture for its atlas", file.c_str());
        return false;
    }
    m_asset = std::move(asset);
    // The widget has no atlas of sprites: its batch is its own picture.
    atlas = nullptr;
    setTexture(m_atlas.get());
    for (const ExpressionParameter& parameter : m_asset->parameters())
    {
        m_rig.addParameter(parameter.name, parameter.minimum, parameter.maximum, parameter.rest);
    }
    m_rig.setExpressions(m_asset->expressions());
    if (!m_asset->life().empty())
    {
        std::string lifeError;
        m_rig.setLifeJson(m_asset->life(), lifeError);
    }
    markContentDirty();
    return true;
}

void PuppetWidget::prepareGeometryUpdate()
{
    if (!m_asset)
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
    m_rig.advance(dt);
    const std::vector<ExpressionParameter>& parameters = m_asset->parameters();
    std::vector<float> values(parameters.size());
    for (std::size_t p = 0; p < parameters.size(); ++p)
    {
        values[p] = m_rig.value(parameters[p].name);
    }
    if (!m_filled || values != m_drawn)
    {
        m_drawn = values;
        markContentDirty();
    }
}

void PuppetWidget::setPieceColor(const std::string& piece, const vector3& pieceColor)
{
    if (m_pieceColors.set(piece, pieceColor))
    {
        markContentDirty();
    }
}

void PuppetWidget::clearPieceColors()
{
    if (m_pieceColors.clear())
    {
        markContentDirty();
    }
}

void PuppetWidget::onFill(Geometry& g)
{
    m_filled = true;
    if (!m_asset || w <= 0.f || h <= 0.f)
    {
        return;
    }
    PuppetPose pose;
    std::vector<float> pieceColors;
    m_pieceColors.resolve(*m_asset, pieceColors);
    m_asset->evaluate(m_drawn.data(), m_drawn.size(), pieceColors.empty() ? nullptr : pieceColors.data(), pieceColors.size() / 3, pose);
    // The canvas fitted into the widget, whole, in its middle. The UI's y goes up.
    const float fit = std::min(w / m_asset->width(), h / m_asset->height());
    const float left = (w - m_asset->width() * fit) * 0.5f;
    const float bottom = (h - m_asset->height() * fit) * 0.5f;
    // The panel draws quads: each triangle is one with its last corner twice. It cannot
    // multiply or add, so the pieces that shade by multiplying and the ones that add light
    // are left out.
    std::vector<bool> shown(pose.indices.size(), true);
    for (const PuppetRun& run : pose.runs)
    {
        for (std::uint32_t k = 0; run.blend != PuppetBlend::Normal && k < run.indexCount; ++k)
        {
            shown[run.indexOffset + k] = false;
        }
    }
    for (std::size_t i = 0; i + 2 < pose.indices.size(); i += 3)
    {
        if (!shown[i])
        {
            continue;
        }
        const std::uint32_t corners[4] = {pose.indices[i], pose.indices[i + 1], pose.indices[i + 2], pose.indices[i + 2]};
        for (std::uint32_t corner : corners)
        {
            const Vertex& vertex = pose.vertices[corner];
            g.verts.push_back({left + vertex.position.x * fit, bottom + (m_asset->height() - vertex.position.y) * fit, 0.f});
            g.uvs.push_back(vertex.texCoord);
            g.cols.push_back({color.x * vertex.color.x, color.y * vertex.color.y, color.z * vertex.color.z});
            g.alphas.push_back(alpha * vertex.alpha);
        }
    }
}

} // namespace mh::ui
