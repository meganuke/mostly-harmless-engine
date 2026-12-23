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

void refinePuppetPose(PuppetPose& pose, float maxSide)
{
    if (!(maxSide > 0.f) || pose.indices.size() < 3)
    {
        return;
    }
    const float limit = maxSide * maxSide;
    const auto tooLong = [&pose, limit](std::uint32_t a, std::uint32_t b) {
        const float dx = pose.vertices[a].position.x - pose.vertices[b].position.x;
        const float dy = pose.vertices[a].position.y - pose.vertices[b].position.y;
        return dx * dx + dy * dy > limit;
    };
    // The middle of a side. A sum does not depend on which end comes first, so the two
    // triangles on a side get the same point, to the last bit, and no gap opens.
    const auto middle = [&pose](std::uint32_t a, std::uint32_t b) {
        Vertex made = pose.vertices[a];
        const Vertex other = pose.vertices[b];
        made.position = (made.position + other.position) * 0.5f;
        made.texCoord = {(made.texCoord.x + other.texCoord.x) * 0.5f, (made.texCoord.y + other.texCoord.y) * 0.5f};
        made.color = (made.color + other.color) * 0.5f;
        made.alpha = (made.alpha + other.alpha) * 0.5f;
        pose.vertices.push_back(made);
        return static_cast<std::uint32_t>(pose.vertices.size() - 1);
    };
    // With no runs given, all of it is one.
    std::vector<PuppetRun> whole{{0, static_cast<std::uint32_t>(pose.indices.size()), PuppetBlend::Normal, 1.f}};
    std::vector<PuppetRun>& runs = pose.runs.empty() ? whole : pose.runs;
    // Each pass halves the sides that are too long. Ten of them is a side a thousand times
    // the limit; the count is held too, against a limit that is next to nothing.
    constexpr int kPasses = 10;
    constexpr std::size_t kMostIndices = 3u * 1000u * 1000u;
    for (int pass = 0; pass < kPasses; ++pass)
    {
        bool cut = false;
        std::vector<std::uint32_t> made;
        made.reserve(pose.indices.size() * 2);
        for (PuppetRun& run : runs)
        {
            const std::uint32_t start = static_cast<std::uint32_t>(made.size());
            const std::size_t end = std::min<std::size_t>(static_cast<std::size_t>(run.indexOffset) + run.indexCount, pose.indices.size());
            for (std::size_t i = run.indexOffset; i + 2 < end; i += 3)
            {
                std::uint32_t corner[3] = {pose.indices[i], pose.indices[i + 1], pose.indices[i + 2]};
                bool marked[3] = {tooLong(corner[0], corner[1]), tooLong(corner[1], corner[2]), tooLong(corner[2], corner[0])};
                const int count = (marked[0] ? 1 : 0) + (marked[1] ? 1 : 0) + (marked[2] ? 1 : 0);
                if (count == 0)
                {
                    made.insert(made.end(), {corner[0], corner[1], corner[2]});
                    continue;
                }
                cut = true;
                if (count == 3)
                {
                    const std::uint32_t ab = middle(corner[0], corner[1]);
                    const std::uint32_t bc = middle(corner[1], corner[2]);
                    const std::uint32_t ca = middle(corner[2], corner[0]);
                    made.insert(made.end(), {corner[0], ab, ca, ab, corner[1], bc, ca, bc, corner[2], ab, bc, ca});
                    continue;
                }
                // Turned so that, with one side to cut, it is the first, and with two, the
                // side left whole is the last.
                const int first = count == 1 ? (marked[0] ? 0 : (marked[1] ? 1 : 2)) : (!marked[2] ? 0 : (!marked[0] ? 1 : 2));
                const std::uint32_t a = corner[first];
                const std::uint32_t b = corner[(first + 1) % 3];
                const std::uint32_t c = corner[(first + 2) % 3];
                const std::uint32_t ab = middle(a, b);
                if (count == 1)
                {
                    made.insert(made.end(), {a, ab, c, ab, b, c});
                    continue;
                }
                const std::uint32_t bc = middle(b, c);
                made.insert(made.end(), {ab, b, bc, a, ab, bc, a, bc, c});
            }
            run.indexOffset = start;
            run.indexCount = static_cast<std::uint32_t>(made.size()) - start;
        }
        pose.indices = std::move(made);
        if (!cut || pose.indices.size() > kMostIndices)
        {
            break;
        }
    }
}

Puppet::Puppet() : NodeObject(NodeObjectKind::Puppet)
{
    // Lit, it is drawn as a mesh, and a face on a head is small on screen. The coarse form
    // of a mesh joins vertices that are near, so a line or a thin piece would be gone, and
    // the pieces left would be drawn over each other.
    m_mesh.setCoarseLod(false);
}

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
    // Lit, it is cut out by the picture's alpha, which a shape's fading edge is not in.
    m_asset->evaluate(
        values.data(), values.size(), pieceColors.empty() ? nullptr : pieceColors.data(), pieceColors.size() / 3, !m_lit, pose);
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
    }
    if (round)
    {
        // A triangle is flat between corners that are on the ellipsoid, so a wide one would
        // sink under it, behind the pieces drawn before it and into the head. They are cut
        // until none sinks more than a third of what the pieces stand apart by, where the
        // ellipsoid curves the most (its smallest half size squared over its largest). No
        // point of a triangle of sides s is further than s / sqrt(3) from a corner, and at
        // that distance d a surface of radius r is d * d / (2 r) under the corners' plane.
        constexpr float kSink = 0.0001f;
        const float least = std::min(m_wrap.x, std::min(m_wrap.y, m_wrap.z));
        const float most = std::max(m_wrap.x, std::max(m_wrap.y, m_wrap.z));
        refinePuppetPose(pose, std::max(std::sqrt(6.f * kSink * least * least / most), 0.0005f));
    }
    // Every triangle is turned to face +Z: what is lit by its normal would be lit from
    // behind otherwise, since a renderer turns the normal of a back face. Which way one
    // goes round depends on what it is of: the canvas has y down and the node's plane y
    // up, a shape follows the way its outline was drawn, and a deformer may turn a piece over.
    for (std::size_t i = 0; i + 2 < pose.indices.size(); i += 3)
    {
        const vector3& a = pose.vertices[pose.indices[i]].position;
        const vector3& b = pose.vertices[pose.indices[i + 1]].position;
        const vector3& c = pose.vertices[pose.indices[i + 2]].position;
        if ((b.x - a.x) * (c.y - a.y) - (b.y - a.y) * (c.x - a.x) < 0.f)
        {
            std::swap(pose.indices[i + 1], pose.indices[i + 2]);
        }
    }
    if (round)
    {
        for (Vertex& vertex : pose.vertices)
        {
            // Over the ellipsoid, each piece that far off its surface, with its normal.
            wrapPuppetPoint(m_wrap, vertex.position.x, vertex.position.y, vertex.position.z, vertex.position, vertex.normal);
        }
    }
    m_runs.clear();
    for (const PuppetRun& run : pose.runs)
    {
        if (run.indexCount > 0)
        {
            m_runs.push_back({run.indexOffset, run.indexCount, run.blend, run.glow});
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
    // A run drawn by its alpha: over what is there, multiplying it, or adding to it. What
    // adds is light, as many times its colour as its glow says: over 1 it is past white in
    // the scene's picture, where a camera's bloom finds it.
    const auto blended = [&](const Run& run) {
        if (run.blend == PuppetBlend::Multiply)
        {
            renderSystem.drawTransparent(
                m_mesh, texture, placed, run.indexOffset, run.indexCount, TransparentBlend::Multiply, color, "particle_multiply");
            return;
        }
        if (run.blend == PuppetBlend::Add)
        {
            const float light[4] = {color[0] * run.glow, color[1] * run.glow, color[2] * run.glow, color[3]};
            renderSystem.drawTransparent(m_mesh, texture, placed, run.indexOffset, run.indexCount, TransparentBlend::Additive, light);
            // It stays between the runs it was laid between: a renderer sorts those that
            // blend and multiply by distance and would leave this one where it was queued.
            renderSystem.tagTransparentSorted();
            return;
        }
        renderSystem.drawTransparent(m_mesh, texture, placed, run.indexOffset, run.indexCount, TransparentBlend::Alpha, color);
    };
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
        // The pieces that multiply or add go over the lit picture, each behind what is drawn
        // after it by the depth the pieces are spread by.
        for (const Run& run : m_runs)
        {
            if (run.blend != PuppetBlend::Normal)
            {
                blended(run);
            }
            else
            {
                renderSystem.drawMesh(m_mesh, m_material, placed, run.indexOffset, run.indexCount);
            }
        }
        return;
    }
    // A run at a time, in order: those that multiply darken what was drawn before them, and
    // those that add light it.
    for (const Run& run : m_runs)
    {
        blended(run);
        if (m_sortingOrder != 0)
        {
            renderSystem.tagTransparentOrder(m_sortingOrder, 0.f);
        }
    }
}

} // namespace mh
