#include "MostlyHarmless/Puppet.h"

#include "MostlyHarmless/ExpressionRig.h"
#include "MostlyHarmless/Node.h"
#include "MostlyHarmless/PuppetAsset.h"
#include "MostlyHarmless/RenderSystem.h"

#include <algorithm>
#include <cmath>

namespace mh
{

void wrapPuppetPoint(const vector3& radii, float x, float y, float lift, vector3& position, vector3& normal)
{
    if (!(radii.x > 0.f) || !(radii.y > 0.f) || !(radii.z > 0.f))
    {
        position = {x, y, lift};
        normal = {0.f, 0.f, 1.f};
        return;
    }
    // Round the ellipsoid by as much as the point is along the sheet, and no further than
    // a quarter of the way: past that the sheet would fold behind the head.
    constexpr float kMost = 1.5533f;
    const float across = std::clamp(x / radii.x, -kMost, kMost);
    const float along = std::clamp(y / radii.y, -kMost, kMost);
    const vector3 unit{std::sin(across) * std::cos(along), std::sin(along), std::cos(across) * std::cos(along)};
    normal = vector3{unit.x / radii.x, unit.y / radii.y, unit.z / radii.z}.normalized();
    position = vector3{radii.x * unit.x, radii.y * unit.y, radii.z * (unit.z - 1.f)} + normal * lift;
}

Puppet::Puppet() : NodeObject(NodeObjectKind::Puppet) {}

Puppet::~Puppet() = default;

void Puppet::setFile(std::string file)
{
    if (file != m_file)
    {
        m_file = std::move(file);
        m_asset.reset();
        m_assetTried = false;
        m_built = false;
        m_seeded = nullptr;
        m_mesh.clear();
        m_runs.clear();
    }
}

void Puppet::setLit(bool lit)
{
    if (lit != m_lit)
    {
        m_lit = lit;
        // The mesh is made again: lit, its pieces stand apart.
        m_built = false;
    }
}

void Puppet::setWrap(const vector3& radii)
{
    const vector3 held{std::max(radii.x, 0.f), std::max(radii.y, 0.f), std::max(radii.z, 0.f)};
    if (held.x != m_wrap.x || held.y != m_wrap.y || held.z != m_wrap.z)
    {
        m_wrap = held;
        m_built = false;
    }
}

void Puppet::setPieceColor(const std::string& piece, const vector3& color)
{
    if (m_pieceColors.set(piece, color))
    {
        m_built = false;
    }
}

void Puppet::clearPieceColors()
{
    if (m_pieceColors.clear())
    {
        m_built = false;
    }
}

const std::string& Puppet::textureFile() const
{
    static const std::string none;
    return m_asset ? m_asset->texture() : none;
}

float Puppet::worldWidth() const
{
    const float scale = m_pixelsPerUnit > 0.f ? m_pixelsPerUnit : (m_asset ? m_asset->pixelsPerUnit() : 100.f);
    return m_asset ? m_asset->width() / scale : 0.f;
}

float Puppet::worldHeight() const
{
    const float scale = m_pixelsPerUnit > 0.f ? m_pixelsPerUnit : (m_asset ? m_asset->pixelsPerUnit() : 100.f);
    return m_asset ? m_asset->height() / scale : 0.f;
}

void Puppet::update(float /*dt*/, Node& node)
{
    if (!m_assetTried && !m_file.empty())
    {
        m_assetTried = true;
        m_asset = PuppetAsset::shared(m_file);
    }
    if (!m_asset)
    {
        return;
    }
    // The rig on its node, or the nearest on a node over it: a face on a character's head
    // follows the character's rig.
    ExpressionRig* rig = nullptr;
    for (Node* at = &node; at && !rig; at = at->parent())
    {
        for (const auto& object : at->objects())
        {
            rig = object && object->asExpressionRig() ? object->asExpressionRig() : rig;
        }
    }
    m_rig = rig;
    const std::vector<ExpressionParameter>& parameters = m_asset->parameters();
    // The rig takes the file's parameters, and its expressions when it has none of its own.
    if (rig && rig != m_seeded)
    {
        m_seeded = rig;
        for (const ExpressionParameter& parameter : parameters)
        {
            if (rig->findParameter(parameter.name) < 0)
            {
                rig->addParameter(parameter.name, parameter.minimum, parameter.maximum, parameter.rest);
            }
        }
        if (rig->expressions().empty() && !m_asset->expressions().empty())
        {
            rig->setExpressions(m_asset->expressions());
        }
        // And what the file says it does by itself, unless the scene said otherwise.
        if (!rig->alive() && !m_asset->life().empty())
        {
            std::string lifeError;
            rig->setLifeJson(m_asset->life(), lifeError);
        }
    }
    std::vector<float> values(parameters.size());
    for (std::size_t p = 0; p < parameters.size(); ++p)
    {
        const int index = rig ? rig->findParameter(parameters[p].name) : -1;
        values[p] = index >= 0 ? rig->valueAt(index) : parameters[p].rest;
    }
    if (m_built && values == m_drawn)
    {
        return;
    }
    m_drawn = values;
    m_built = true;

    PuppetPose pose;
    std::vector<float> pieceColors;
    m_pieceColors.resolve(*m_asset, pieceColors);
    m_asset->evaluate(values.data(), values.size(), pieceColors.empty() ? nullptr : pieceColors.data(), pieceColors.size() / 3, pose);
    // From the canvas (pixels, y down, its origin where the file says) to the node's plane
    // (metres, y up).
    const float scale = 1.f / (m_pixelsPerUnit > 0.f ? m_pixelsPerUnit : m_asset->pixelsPerUnit());
    // Lit, each piece is 0.3 mm in front of the one drawn before it: enough for the depth
    // buffer to keep their order, too little to see from the side.
    const float apart = m_lit ? 0.0003f : 0.f;
    const bool round = wrapped();
    for (Vertex& vertex : pose.vertices)
    {
        vertex.position.x = (vertex.position.x - m_asset->originX()) * scale;
        vertex.position.y = (m_asset->originY() - vertex.position.y) * scale;
        vertex.position.z *= apart;
        if (round)
        {
            // Over the ellipsoid, each piece that far off its surface, with its normal.
            wrapPuppetPoint(m_wrap, vertex.position.x, vertex.position.y, vertex.position.z, vertex.position, vertex.normal);
        }
    }
    // The canvas has y down and the node's plane y up: turned over, the triangles would
    // face away from +Z, and what is lit by its normal would be lit from behind.
    for (std::size_t i = 0; i + 2 < pose.indices.size(); i += 3)
    {
        std::swap(pose.indices[i + 1], pose.indices[i + 2]);
    }
    m_runs.clear();
    for (const PuppetRun& run : pose.runs)
    {
        if (run.indexCount > 0)
        {
            m_runs.push_back({run.indexOffset, run.indexCount, run.blend == PuppetBlend::Multiply});
        }
    }
    m_mesh.clear();
    m_mesh.setVertices(std::move(pose.vertices));
    m_mesh.setIndices(std::move(pose.indices));
    m_mesh.addSubMesh({"", 0, m_mesh.indexCount()});
}

void Puppet::submit(RenderSystem& renderSystem, Texture* texture, const Matrix4& world)
{
    if (!texture || m_mesh.indexCount() == 0 || m_opacity <= 0.f)
    {
        return;
    }
    const float color[4] = {m_color.x, m_color.y, m_color.z, m_opacity};
    const Matrix4 placed = m_flipX ? world * Matrix4::scale({-1.f, 1.f, 1.f}) : world;
    if (m_lit)
    {
        // The cutout shader of the scene's style.
        const char* shader = "gbuffer_cutout";
        switch (renderSystem.visualStyle())
        {
        case VisualStyleId::Disney:
            shader = "gbuffer_disney_cutout";
            break;
        case VisualStyleId::Toon:
        case VisualStyleId::SoftToon:
            shader = "gbuffer_toon_cutout";
            break;
        case VisualStyleId::Comic:
            shader = "gbuffer_comic_cutout";
            break;
        case VisualStyleId::ComicNoNormal:
            shader = "gbuffer_comic_nonormal_cutout";
            break;
        case VisualStyleId::WatercolorComic:
        case VisualStyleId::PencilComic:
            shader = "gbuffer_watercolor_cutout";
            break;
        default:
            break;
        }
        m_material.setShader(shader);
        m_material.setAlbedo(texture);
        m_material.setAlbedoColor(m_color);
        m_material.setCutout(true);
        m_material.setDoubleSided(true);
        m_material.setRoughness(0.9f);
        m_material.setMetallic(0.f);
        // The pieces that multiply go over the lit picture, each behind what is drawn after
        // it by the depth the pieces are spread by.
        for (const Run& run : m_runs)
        {
            if (run.multiply)
            {
                renderSystem.drawTransparent(
                    m_mesh, texture, placed, run.indexOffset, run.indexCount, TransparentBlend::Multiply, color, "particle_multiply");
            }
            else
            {
                renderSystem.drawMesh(m_mesh, m_material, placed, run.indexOffset, run.indexCount);
            }
        }
        return;
    }
    // A run at a time, in order: those that multiply darken what was drawn before them.
    for (const Run& run : m_runs)
    {
        renderSystem.drawTransparent(
            m_mesh, texture, placed, run.indexOffset, run.indexCount,
            run.multiply ? TransparentBlend::Multiply : TransparentBlend::Alpha, color, run.multiply ? "particle_multiply" : nullptr);
        if (m_sortingOrder != 0)
        {
            renderSystem.tagTransparentOrder(m_sortingOrder, 0.f);
        }
    }
}

} // namespace mh
