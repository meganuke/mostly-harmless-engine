#include "MostlyHarmless/SoftBody.h"

#include <algorithm>
#include <cmath>

namespace mh
{

namespace
{
constexpr float kTwoPi = 6.28318530717958647692f;
}

ClothShape buildClothShape(const ClothShapeDesc& desc)
{
    ClothShape shape;
    const int columns = std::clamp(desc.columns, desc.tube ? 3 : 1, 64);
    const int rows = std::clamp(desc.rows, 1, 64);
    const float height = std::max(desc.height, 0.01f);
    shape.rowPoints = desc.tube ? columns : columns + 1;
    shape.rowCount = rows + 1;
    shape.points.reserve(static_cast<std::size_t>(shape.rowPoints) * shape.rowCount);
    shape.uvs.reserve(shape.points.capacity());
    for (int row = 0; row <= rows; ++row)
    {
        const float v = static_cast<float>(row) / static_cast<float>(rows);
        for (int column = 0; column < shape.rowPoints; ++column)
        {
            const float u = static_cast<float>(column) / static_cast<float>(columns);
            if (desc.tube)
            {
                const float radius = std::max(desc.topRadius + (desc.bottomRadius - desc.topRadius) * v, 0.01f);
                const float angle = u * kTwoPi;
                shape.points.push_back({std::sin(angle) * radius, -v * height, std::cos(angle) * radius});
            }
            else
            {
                const float width = std::max(desc.width, 0.01f);
                shape.points.push_back({(u - 0.5f) * width, -v * height, 0.f});
            }
            shape.uvs.push_back({u, v});
        }
    }
    const auto at = [&](int column, int row) {
        return static_cast<std::uint32_t>(row * shape.rowPoints + (column % shape.rowPoints));
    };
    for (int row = 0; row < rows; ++row)
    {
        for (int column = 0; column < columns; ++column)
        {
            const std::uint32_t a = at(column, row);
            const std::uint32_t b = at(column + 1, row);
            const std::uint32_t c = at(column, row + 1);
            const std::uint32_t d = at(column + 1, row + 1);
            // Counter-clockwise seen from +Z (a sheet) or from outside (a tube). The
            // diagonal alternates, so the cloth is no stiffer one way than the other.
            if ((row + column) % 2 == 0)
            {
                shape.triangles.insert(shape.triangles.end(), {a, c, b, b, c, d});
            }
            else
            {
                shape.triangles.insert(shape.triangles.end(), {a, c, d, a, d, b});
            }
        }
    }
    return shape;
}

std::vector<bool> clothPinned(const ClothShape& shape, bool tube, ClothPin pin)
{
    std::vector<bool> pinned(shape.points.size(), false);
    if (pin == ClothPin::None || shape.rowPoints <= 0)
    {
        return pinned;
    }
    if (tube || pin == ClothPin::Top)
    {
        for (int column = 0; column < shape.rowPoints; ++column)
        {
            pinned[static_cast<std::size_t>(column)] = true;
        }
        return pinned;
    }
    if (pin == ClothPin::Corners)
    {
        pinned[0] = true;
        pinned[static_cast<std::size_t>(shape.rowPoints - 1)] = true;
        return pinned;
    }
    for (int row = 0; row < shape.rowCount; ++row)
    {
        pinned[static_cast<std::size_t>(row * shape.rowPoints)] = true;
    }
    return pinned;
}

void buildRopeTube(const std::vector<vector3>& line, float radius, int sides, float uvLength, RopeTube& out)
{
    out.positions.clear();
    out.normals.clear();
    out.uvs.clear();
    out.indices.clear();
    const int count = static_cast<int>(line.size());
    if (count < 2)
    {
        return;
    }
    sides = std::clamp(sides, 3, 16);
    radius = std::max(radius, 0.0005f);
    uvLength = std::max(uvLength, 0.001f);
    const int ring = sides + 1; // the seam is repeated for the texture
    out.positions.reserve(static_cast<std::size_t>(count) * ring);
    out.normals.reserve(out.positions.capacity());
    out.uvs.reserve(out.positions.capacity());

    // A frame carried along the line: each ring keeps the side vector of the ring before,
    // turned as little as the bend asks, so the tube does not twist where the rope swings.
    vector3 tangent = (line[1] - line[0]).normalized();
    if (tangent.lengthSquared() < 0.5f)
    {
        tangent = {0.f, -1.f, 0.f};
    }
    vector3 side = cross(tangent, std::fabs(tangent.y) < 0.9f ? vector3{0.f, 1.f, 0.f} : vector3{1.f, 0.f, 0.f});
    side = side.normalized();
    float along = 0.f;
    for (int i = 0; i < count; ++i)
    {
        vector3 next = tangent;
        if (i > 0 && i + 1 < count)
        {
            next = (line[i + 1] - line[i - 1]).normalized();
        }
        else if (i + 1 == count)
        {
            next = (line[i] - line[i - 1]).normalized();
        }
        if (next.lengthSquared() > 0.5f)
        {
            tangent = next;
        }
        // Back onto the plane across the new tangent.
        vector3 carried = side - tangent * dot(side, tangent);
        if (carried.lengthSquared() < 1.0e-8f)
        {
            carried = cross(tangent, std::fabs(tangent.y) < 0.9f ? vector3{0.f, 1.f, 0.f} : vector3{1.f, 0.f, 0.f});
        }
        side = carried.normalized();
        const vector3 up = cross(tangent, side);
        if (i > 0)
        {
            along += (line[i] - line[i - 1]).length();
        }
        for (int s = 0; s < ring; ++s)
        {
            const float u = static_cast<float>(s) / static_cast<float>(sides);
            const float angle = u * kTwoPi;
            const vector3 normal = side * std::cos(angle) + up * std::sin(angle);
            out.positions.push_back(line[i] + normal * radius);
            out.normals.push_back(normal);
            out.uvs.push_back({u, along / uvLength});
        }
    }
    for (int i = 0; i + 1 < count; ++i)
    {
        for (int s = 0; s < sides; ++s)
        {
            const std::uint32_t a = static_cast<std::uint32_t>(i * ring + s);
            const std::uint32_t b = a + 1;
            const std::uint32_t c = a + static_cast<std::uint32_t>(ring);
            const std::uint32_t d = c + 1;
            out.indices.insert(out.indices.end(), {a, b, c, b, d, c});
        }
    }
}

Matrix4 softBodyFrame(const Matrix4& world)
{
    Matrix4 frame = world;
    for (int column = 0; column < 3; ++column)
    {
        float* axis = frame.m + column * 4;
        const float length = std::sqrt(axis[0] * axis[0] + axis[1] * axis[1] + axis[2] * axis[2]);
        if (length > 1.0e-12f)
        {
            axis[0] /= length;
            axis[1] /= length;
            axis[2] /= length;
        }
    }
    return frame;
}

float softCompliance(float stiffness)
{
    stiffness = std::clamp(stiffness, 0.f, 1.f);
    if (stiffness >= 1.f)
    {
        return 0.f;
    }
    // 1e-6 just under 1, 1e-1 at 0.
    return std::pow(10.f, -6.f + 5.f * (1.f - stiffness)) ;
}

} // namespace mh
