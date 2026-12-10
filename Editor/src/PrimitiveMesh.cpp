#include "PrimitiveMesh.h"

#include "MostlyHarmless/Asset.h"
#include "MostlyHarmless/Mesh.h"
#include "MostlyHarmless/Types.h"
#include "MostlyHarmless/Vector2.h"
#include "MostlyHarmless/Vector3.h"

#include <cmath>
#include <vector>

namespace
{

constexpr float kPi = 3.14159265358979323846f;

void pushVertex(
    std::vector<mh::Vertex>& vertices,
    const mh::vector3& position,
    const mh::vector2& uv,
    const mh::vector3& normal,
    const mh::vector3& tangent)
{
    mh::Vertex vertex{};
    vertex.position = position;
    vertex.texCoord = uv;
    vertex.normal = normal;
    vertex.tangent = tangent.lengthSquared() > 0.0001f ? tangent.normalized() : mh::vector3{1.f, 0.f, 0.f};
    vertex.bitangentSign = 1.f;
    vertices.push_back(vertex);
}

void pushTriangle(
    std::vector<mh::Vertex>& vertices,
    std::vector<std::uint32_t>& indices,
    const mh::vector3& a,
    const mh::vector3& b,
    const mh::vector3& c,
    const mh::vector2& uvA,
    const mh::vector2& uvB,
    const mh::vector2& uvC)
{
    const mh::vector3 normal = mh::cross(b - a, c - a).normalized();
    const mh::vector3 edge1 = b - a;
    const mh::vector3 edge2 = c - a;
    const mh::vector2 duv1 = uvB - uvA;
    const mh::vector2 duv2 = uvC - uvA;
    const float denom = duv1.x * duv2.y - duv2.x * duv1.y;
    mh::vector3 tangent{1.f, 0.f, 0.f};
    if (std::fabs(denom) > 0.00001f)
    {
        tangent = (edge1 * duv2.y - edge2 * duv1.y) * (1.f / denom);
    }
    const std::uint32_t base = static_cast<std::uint32_t>(vertices.size());
    pushVertex(vertices, a, uvA, normal, tangent);
    pushVertex(vertices, b, uvB, normal, tangent);
    pushVertex(vertices, c, uvC, normal, tangent);
    indices.push_back(base);
    indices.push_back(base + 1);
    indices.push_back(base + 2);
}

void pushQuad(
    std::vector<mh::Vertex>& vertices,
    std::vector<std::uint32_t>& indices,
    const mh::vector3& a,
    const mh::vector3& b,
    const mh::vector3& c,
    const mh::vector3& d)
{
    pushTriangle(vertices, indices, a, b, c, {0.f, 0.f}, {1.f, 0.f}, {1.f, 1.f});
    pushTriangle(vertices, indices, a, c, d, {0.f, 0.f}, {1.f, 1.f}, {0.f, 1.f});
}

void makeCube(std::vector<mh::Vertex>& vertices, std::vector<std::uint32_t>& indices)
{
    const mh::vector3 p[] = {
        {-0.5f, -0.5f, 0.5f},
        {0.5f, -0.5f, 0.5f},
        {0.5f, 0.5f, 0.5f},
        {-0.5f, 0.5f, 0.5f},
        {0.5f, -0.5f, -0.5f},
        {-0.5f, -0.5f, -0.5f},
        {-0.5f, 0.5f, -0.5f},
        {0.5f, 0.5f, -0.5f}};
    pushQuad(vertices, indices, p[0], p[1], p[2], p[3]);
    pushQuad(vertices, indices, p[4], p[5], p[6], p[7]);
    pushQuad(vertices, indices, p[5], p[0], p[3], p[6]);
    pushQuad(vertices, indices, p[1], p[4], p[7], p[2]);
    pushQuad(vertices, indices, p[3], p[2], p[7], p[6]);
    pushQuad(vertices, indices, p[5], p[4], p[1], p[0]);
}

void makePyramid(std::vector<mh::Vertex>& vertices, std::vector<std::uint32_t>& indices)
{
    const mh::vector3 apex{0.f, 0.5f, 0.f};
    const mh::vector3 b0{-0.5f, -0.5f, 0.5f};
    const mh::vector3 b1{0.5f, -0.5f, 0.5f};
    const mh::vector3 b2{0.5f, -0.5f, -0.5f};
    const mh::vector3 b3{-0.5f, -0.5f, -0.5f};
    pushQuad(vertices, indices, b0, b3, b2, b1);
    pushTriangle(vertices, indices, apex, b0, b1, {0.5f, 1.f}, {0.f, 0.f}, {1.f, 0.f});
    pushTriangle(vertices, indices, apex, b1, b2, {0.5f, 1.f}, {0.f, 0.f}, {1.f, 0.f});
    pushTriangle(vertices, indices, apex, b2, b3, {0.5f, 1.f}, {0.f, 0.f}, {1.f, 0.f});
    pushTriangle(vertices, indices, apex, b3, b0, {0.5f, 1.f}, {0.f, 0.f}, {1.f, 0.f});
}

void makeCone(std::vector<mh::Vertex>& vertices, std::vector<std::uint32_t>& indices)
{
    constexpr int kSeg = 24;
    const mh::vector3 apex{0.f, 0.5f, 0.f};
    const mh::vector3 center{0.f, -0.5f, 0.f};
    std::vector<mh::vector3> ring;
    ring.reserve(static_cast<std::size_t>(kSeg));
    for (int i = 0; i < kSeg; ++i)
    {
        const float t = static_cast<float>(i) / static_cast<float>(kSeg);
        const float a = t * 2.f * kPi;
        ring.push_back({0.5f * std::cos(a), -0.5f, 0.5f * std::sin(a)});
    }
    for (int i = 0; i < kSeg; ++i)
    {
        const int next = (i + 1) % kSeg;
        const float u0 = static_cast<float>(i) / static_cast<float>(kSeg);
        const float u1 = static_cast<float>(next) / static_cast<float>(kSeg);
        pushTriangle(vertices, indices, apex, ring[static_cast<std::size_t>(i)], ring[static_cast<std::size_t>(next)], {0.5f, 1.f}, {u0, 0.f}, {u1, 0.f});
        pushTriangle(vertices, indices, center, ring[static_cast<std::size_t>(next)], ring[static_cast<std::size_t>(i)], {0.5f, 0.5f}, {u1, 0.f}, {u0, 0.f});
    }
}

void makeSphere(std::vector<mh::Vertex>& vertices, std::vector<std::uint32_t>& indices)
{
    constexpr int kSlices = 16;
    constexpr int kStacks = 12;
    constexpr float kRadius = 0.5f;
    for (int stack = 0; stack < kStacks; ++stack)
    {
        const float v0 = static_cast<float>(stack) / static_cast<float>(kStacks);
        const float v1 = static_cast<float>(stack + 1) / static_cast<float>(kStacks);
        const float phi0 = v0 * kPi;
        const float phi1 = v1 * kPi;
        for (int slice = 0; slice < kSlices; ++slice)
        {
            const float u0 = static_cast<float>(slice) / static_cast<float>(kSlices);
            const float u1 = static_cast<float>(slice + 1) / static_cast<float>(kSlices);
            const float th0 = u0 * 2.f * kPi;
            const float th1 = u1 * 2.f * kPi;
            const mh::vector3 n00{std::sin(phi0) * std::cos(th0), std::cos(phi0), std::sin(phi0) * std::sin(th0)};
            const mh::vector3 n10{std::sin(phi0) * std::cos(th1), std::cos(phi0), std::sin(phi0) * std::sin(th1)};
            const mh::vector3 n11{std::sin(phi1) * std::cos(th1), std::cos(phi1), std::sin(phi1) * std::sin(th1)};
            const mh::vector3 n01{std::sin(phi1) * std::cos(th0), std::cos(phi1), std::sin(phi1) * std::sin(th0)};
            const mh::vector3 p00 = n00 * kRadius;
            const mh::vector3 p10 = n10 * kRadius;
            const mh::vector3 p11 = n11 * kRadius;
            const mh::vector3 p01 = n01 * kRadius;
            if (stack != 0)
            {
                pushTriangle(vertices, indices, p00, p10, p11, {u0, 1.f - v0}, {u1, 1.f - v0}, {u1, 1.f - v1});
            }
            if (stack != kStacks - 1)
            {
                pushTriangle(vertices, indices, p00, p11, p01, {u0, 1.f - v0}, {u1, 1.f - v1}, {u0, 1.f - v1});
            }
        }
    }
}

bool writeMesh(
    const std::filesystem::path& path,
    const std::string& /*name*/,
    const std::vector<mh::Vertex>& vertices,
    const std::vector<std::uint32_t>& indices)
{
    mh::Mesh mesh;
    mesh.setVertices(std::vector<mh::Vertex>(vertices));
    mesh.setIndices(std::vector<std::uint32_t>(indices));
    mesh.addSubMesh({"", 0, static_cast<std::uint32_t>(indices.size())});
    return mh::writeMeshBinary(mesh, path);
}

} // namespace

const char* primitiveId(PrimitiveKind kind)
{
    switch (kind)
    {
    case PrimitiveKind::Cube:
        return "cube";
    case PrimitiveKind::Pyramid:
        return "pyramid";
    case PrimitiveKind::Sphere:
        return "sphere";
    case PrimitiveKind::Cone:
        return "cone";
    }
    return "cube";
}

const char* primitiveFileName(PrimitiveKind kind)
{
    switch (kind)
    {
    case PrimitiveKind::Cube:
        return "cube.mhmesh";
    case PrimitiveKind::Pyramid:
        return "pyramid.mhmesh";
    case PrimitiveKind::Sphere:
        return "sphere.mhmesh";
    case PrimitiveKind::Cone:
        return "cone.mhmesh";
    }
    return "cube.mhmesh";
}

bool writePrimitiveMesh(const std::filesystem::path& path, PrimitiveKind kind)
{
    std::vector<mh::Vertex> vertices;
    std::vector<std::uint32_t> indices;
    switch (kind)
    {
    case PrimitiveKind::Cube:
        makeCube(vertices, indices);
        break;
    case PrimitiveKind::Pyramid:
        makePyramid(vertices, indices);
        break;
    case PrimitiveKind::Sphere:
        makeSphere(vertices, indices);
        break;
    case PrimitiveKind::Cone:
        makeCone(vertices, indices);
        break;
    }
    if (vertices.empty() || indices.empty())
    {
        return false;
    }
    mh::recalculateMeshBasis(vertices, indices);
    return writeMesh(path, primitiveId(kind), vertices, indices);
}
