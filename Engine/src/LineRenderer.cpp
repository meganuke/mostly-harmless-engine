#include "MostlyHarmless/LineRenderer.h"

#include "MostlyHarmless/Matrix4.h"
#include "MostlyHarmless/RenderSystem.h"

#include <algorithm>
#include <cmath>
#include <vector>

namespace mh
{
namespace
{

constexpr int kMaxLinePoints = 256;

float clamp01(float value)
{
    if (value < 0.f)
    {
        return 0.f;
    }
    if (value > 1.f)
    {
        return 1.f;
    }
    return value;
}

float clampWidth(float width)
{
    return width < 0.f ? 0.f : width;
}

vector3 transformPoint(const Matrix4& m, const vector3& p)
{
    return {
        m.m[0] * p.x + m.m[4] * p.y + m.m[8] * p.z + m.m[12],
        m.m[1] * p.x + m.m[5] * p.y + m.m[9] * p.z + m.m[13],
        m.m[2] * p.x + m.m[6] * p.y + m.m[10] * p.z + m.m[14]};
}

vector3 safeNormalize(const vector3& v)
{
    const float len2 = v.lengthSquared();
    if (len2 < 1e-12f)
    {
        return {};
    }
    return v / std::sqrt(len2);
}

float axisLength(const Matrix4& m, int column)
{
    const int o = column * 4;
    const vector3 axis{m.m[o], m.m[o + 1], m.m[o + 2]};
    return axis.length();
}

vector3 cameraSide(const vector3& tangent, const vector3& worldPoint, const vector3& cameraPosition)
{
    vector3 toCamera = cameraPosition - worldPoint;
    if (toCamera.lengthSquared() < 1e-8f)
    {
        toCamera = {0.f, 0.f, 1.f};
    }
    vector3 side = cross(tangent, toCamera);
    if (side.lengthSquared() < 1e-10f)
    {
        side = cross(tangent, vector3{0.f, 1.f, 0.f});
    }
    if (side.lengthSquared() < 1e-10f)
    {
        side = cross(tangent, vector3{1.f, 0.f, 0.f});
    }
    return safeNormalize(side);
}

} // namespace

LineRenderer::LineRenderer()
    : NodeObject(NodeObjectKind::LineRenderer)
{
    m_positions.push_back({0.f, 0.f, 0.f});
    m_positions.push_back({0.f, 0.f, 1.f});
}

void LineRenderer::setPositionCount(int count)
{
    if (count < 0)
    {
        count = 0;
    }
    if (count > kMaxLinePoints)
    {
        count = kMaxLinePoints;
    }
    const int current = positionCount();
    if (count == current)
    {
        return;
    }
    if (count < current)
    {
        m_positions.resize(static_cast<std::size_t>(count));
        return;
    }
    vector3 step{0.f, 0.f, 1.f};
    vector3 cursor = m_positions.empty() ? vector3{} : m_positions.back();
    if (m_positions.size() >= 2)
    {
        const vector3 delta = m_positions.back() - m_positions[m_positions.size() - 2];
        if (delta.lengthSquared() > 1e-8f)
        {
            step = delta;
        }
    }
    while (positionCount() < count)
    {
        cursor += step;
        m_positions.push_back(cursor);
    }
}

void LineRenderer::setPosition(int index, const vector3& position)
{
    if (index < 0 || index >= positionCount())
    {
        return;
    }
    m_positions[static_cast<std::size_t>(index)] = position;
}

vector3 LineRenderer::position(int index) const
{
    if (index < 0 || index >= positionCount())
    {
        return {};
    }
    return m_positions[static_cast<std::size_t>(index)];
}

void LineRenderer::setPositions(std::vector<vector3> positions)
{
    if (static_cast<int>(positions.size()) > kMaxLinePoints)
    {
        positions.resize(static_cast<std::size_t>(kMaxLinePoints));
    }
    m_positions = std::move(positions);
}

void LineRenderer::setStartWidth(float width)
{
    m_startWidth = clampWidth(width);
}

void LineRenderer::setEndWidth(float width)
{
    m_endWidth = clampWidth(width);
}

void LineRenderer::setStartColor(const vector3& rgb, float alpha)
{
    m_startColor = rgb;
    m_startAlpha = clamp01(alpha);
}

void LineRenderer::setEndColor(const vector3& rgb, float alpha)
{
    m_endColor = rgb;
    m_endAlpha = clamp01(alpha);
}

void LineRenderer::submit(
    RenderSystem& renderSystem,
    Texture* texture,
    const Matrix4& view,
    const vector3& cameraPosition,
    const Matrix4& nodeWorld)
{
    (void)view;
    const int count = positionCount();
    const bool closed = m_loop && count >= 3;
    if (count < 2 || !texture)
    {
        return;
    }

    std::vector<vector3> world(static_cast<std::size_t>(count));
    for (int i = 0; i < count; ++i)
    {
        const vector3& local = m_positions[static_cast<std::size_t>(i)];
        world[static_cast<std::size_t>(i)] =
            m_useWorldSpace ? local : transformPoint(nodeWorld, local);
    }

    std::vector<float> distance(static_cast<std::size_t>(count), 0.f);
    float length = 0.f;
    for (int i = 1; i < count; ++i)
    {
        length += (world[static_cast<std::size_t>(i)] - world[static_cast<std::size_t>(i - 1)]).length();
        distance[static_cast<std::size_t>(i)] = length;
    }
    const float chain = length;
    if (closed)
    {
        length += (world.front() - world.back()).length();
    }
    if (length < 1e-5f)
    {
        return;
    }
    // Open chain maps to 0..1 so the last point is the end color. A loop's
    // closing edge then blends from that end color back to the start.

    float widthScale = 1.f;
    if (!m_useWorldSpace)
    {
        widthScale = std::max(axisLength(nodeWorld, 0), std::max(axisLength(nodeWorld, 1), axisLength(nodeWorld, 2)));
        if (widthScale < 1e-5f)
        {
            widthScale = 1.f;
        }
    }

    vector3 origin{};
    for (const vector3& point : world)
    {
        origin += point;
    }
    origin = origin / static_cast<float>(count);

    std::vector<Vertex> vertices(static_cast<std::size_t>(count) * 2);
    for (int i = 0; i < count; ++i)
    {
        const int prev = closed ? (i + count - 1) % count : std::max(0, i - 1);
        const int next = closed ? (i + 1) % count : std::min(count - 1, i + 1);
        vector3 tangent = safeNormalize(world[static_cast<std::size_t>(next)] - world[static_cast<std::size_t>(prev)]);
        if (tangent.lengthSquared() < 1e-8f)
        {
            tangent = {0.f, 0.f, 1.f};
        }
        const vector3 side = cameraSide(tangent, world[static_cast<std::size_t>(i)], cameraPosition);
        const float span = chain > 1e-5f ? chain : length;
        const float t = distance[static_cast<std::size_t>(i)] / span;
        const float half = (m_startWidth + (m_endWidth - m_startWidth) * t) * widthScale * 0.5f;
        const vector3 rgb = m_startColor + (m_endColor - m_startColor) * t;
        const float alpha = m_startAlpha + (m_endAlpha - m_startAlpha) * t;
        const vector3 center = world[static_cast<std::size_t>(i)];
        const vector3 left = center + side * half;
        const vector3 right = center - side * half;
        const std::size_t base = static_cast<std::size_t>(i) * 2;
        Vertex& a = vertices[base];
        Vertex& b = vertices[base + 1];
        a.position = left - origin;
        b.position = right - origin;
        a.texCoord = {t, 0.f};
        b.texCoord = {t, 1.f};
        a.normal = b.normal = safeNormalize(cameraPosition - center);
        a.tangent = b.tangent = tangent;
        a.color = b.color = rgb;
        a.alpha = b.alpha = alpha;
    }

    const int segments = closed ? count : count - 1;
    std::vector<std::uint32_t> indices(static_cast<std::size_t>(segments) * 6);
    for (int s = 0; s < segments; ++s)
    {
        const int i0 = s;
        const int i1 = (s + 1) % count;
        const std::uint32_t l0 = static_cast<std::uint32_t>(i0 * 2);
        const std::uint32_t r0 = l0 + 1;
        const std::uint32_t l1 = static_cast<std::uint32_t>(i1 * 2);
        const std::uint32_t r1 = l1 + 1;
        const std::size_t o = static_cast<std::size_t>(s) * 6;
        indices[o + 0] = l0;
        indices[o + 1] = r0;
        indices[o + 2] = r1;
        indices[o + 3] = l0;
        indices[o + 4] = r1;
        indices[o + 5] = l1;
    }

    m_mesh.setVertices(std::move(vertices));
    m_mesh.setIndices(std::move(indices));
    const float white[4] = {1.f, 1.f, 1.f, 1.f};
    renderSystem.drawTransparent(
        m_mesh,
        texture,
        Matrix4::translation(origin),
        0,
        m_mesh.indexCount(),
        TransparentBlend::Alpha,
        white,
        "particle");
}

} // namespace mh
