#include "MostlyHarmless/Cloth.h"

#include "MostlyHarmless/Material.h"
#include "MostlyHarmless/PhysicsWorld.h"
#include "MostlyHarmless/RenderSystem.h"
#include "MostlyHarmless/Rope.h"

#include <algorithm>
#include <cmath>

namespace mh
{

namespace
{

vector3 transformPoint(const Matrix4& m, const vector3& p)
{
    return {
        m.m[0] * p.x + m.m[4] * p.y + m.m[8] * p.z + m.m[12],
        m.m[1] * p.x + m.m[5] * p.y + m.m[9] * p.z + m.m[13],
        m.m[2] * p.x + m.m[6] * p.y + m.m[10] * p.z + m.m[14]};
}

// The air of this moment: the wind, stronger and weaker as it gusts.
vector3 gusting(const vector3& wind, float gust, float time)
{
    const float wave = 0.6f * std::sin(time * 1.7f) + 0.4f * std::sin(time * 3.1f + 1.3f);
    return wind * (1.f + gust * wave);
}

float clamp01(float value)
{
    return value < 0.f ? 0.f : (value > 1.f ? 1.f : value);
}

} // namespace

const char* clothPinName(ClothPin pin)
{
    switch (pin)
    {
    case ClothPin::None:
        return "none";
    case ClothPin::Corners:
        return "corners";
    case ClothPin::Left:
        return "left";
    case ClothPin::Top:
        break;
    }
    return "top";
}

bool clothPinFromName(const char* name, ClothPin& out)
{
    const std::string text = name ? name : "";
    for (const ClothPin pin : {ClothPin::None, ClothPin::Top, ClothPin::Corners, ClothPin::Left})
    {
        if (text == clothPinName(pin))
        {
            out = pin;
            return true;
        }
    }
    return false;
}

const char* Rope::endName(End end)
{
    switch (end)
    {
    case End::Point:
        return "point";
    case End::Node:
        return "node";
    case End::Free:
        break;
    }
    return "free";
}

bool Rope::endFromName(const char* name, End& out)
{
    const std::string text = name ? name : "";
    for (const End end : {End::Free, End::Point, End::Node})
    {
        if (text == endName(end))
        {
            out = end;
            return true;
        }
    }
    return false;
}

// ---- Cloth ----

Cloth::Cloth() : NodeObject(NodeObjectKind::Cloth) {}

Cloth::~Cloth()
{
    releaseBody();
}

void Cloth::onDetached()
{
    releaseBody();
}

void Cloth::releaseBody()
{
    // The world may be gone before the cloth (a scene taken down): then so is the body.
    if (m_body != 0 && m_world && !m_worldAlive.expired())
    {
        m_world->destroySoftBody(m_body);
    }
    m_body = 0;
}

void Cloth::resetSimulation()
{
    releaseBody();
}

bool Cloth::simulating() const
{
    return m_body != 0 && m_world && !m_worldAlive.expired() && m_world->softBodyAlive(m_body);
}

void Cloth::setTube(bool tube)
{
    m_shape.tube = tube;
    m_shapeDirty = true;
    releaseBody();
}

void Cloth::setWidth(float width)
{
    m_shape.width = std::max(width, 0.01f);
    m_shapeDirty = true;
    releaseBody();
}

void Cloth::setHeight(float height)
{
    m_shape.height = std::max(height, 0.01f);
    m_shapeDirty = true;
    releaseBody();
}

void Cloth::setTopRadius(float radius)
{
    m_shape.topRadius = std::max(radius, 0.01f);
    m_shapeDirty = true;
    releaseBody();
}

void Cloth::setBottomRadius(float radius)
{
    m_shape.bottomRadius = std::max(radius, 0.01f);
    m_shapeDirty = true;
    releaseBody();
}

void Cloth::setColumns(int columns)
{
    m_shape.columns = std::clamp(columns, 1, 64);
    m_shapeDirty = true;
    releaseBody();
}

void Cloth::setRows(int rows)
{
    m_shape.rows = std::clamp(rows, 1, 64);
    m_shapeDirty = true;
    releaseBody();
}

void Cloth::setPin(ClothPin pin)
{
    m_pin = pin;
    m_shapeDirty = true;
    releaseBody();
}

void Cloth::setStiffness(float stiffness)
{
    m_stiffness = clamp01(stiffness);
    releaseBody();
}

void Cloth::setBendStiffness(float stiffness)
{
    m_bendStiffness = clamp01(stiffness);
    releaseBody();
}

void Cloth::setDamping(float damping)
{
    m_damping = std::max(damping, 0.f);
    releaseBody();
}

void Cloth::setGravityScale(float scale)
{
    m_gravityScale = scale;
    releaseBody();
}

void Cloth::setFriction(float friction)
{
    m_friction = std::max(friction, 0.f);
    releaseBody();
}

void Cloth::setThickness(float thickness)
{
    m_thickness = std::clamp(thickness, 0.f, 1.f);
    releaseBody();
}

void Cloth::setIterations(int iterations)
{
    m_iterations = std::clamp(iterations, 1, 32);
    releaseBody();
}

void Cloth::setLayer(std::uint32_t layer)
{
    m_layer = layer;
    releaseBody();
}

void Cloth::rebuildShape()
{
    m_rest = buildClothShape(m_shape);
    m_pinned = clothPinned(m_rest, m_shape.tube, m_pin);
    m_pinIndices.clear();
    for (std::size_t i = 0; i < m_pinned.size(); ++i)
    {
        if (m_pinned[i])
        {
            m_pinIndices.push_back(static_cast<std::uint32_t>(i));
        }
    }
    m_shapeDirty = false;
    m_indicesDirty = true;
    releaseBody();
}

void Cloth::update(float dt, const Matrix4& nodeWorld, PhysicsWorld& physics)
{
    const Matrix4 world = softBodyFrame(nodeWorld);
    if (m_world != &physics || m_worldAlive.expired())
    {
        releaseBody();
        m_world = &physics;
        m_worldAlive = physics.softBodyOwner();
    }
    if (m_shapeDirty)
    {
        rebuildShape();
    }
    if (m_rest.points.empty())
    {
        return;
    }
    if (m_body == 0 || !physics.softBodyAlive(m_body))
    {
        SoftBodyDesc desc;
        desc.points.reserve(m_rest.points.size());
        desc.inverseMass.reserve(m_rest.points.size());
        for (std::size_t i = 0; i < m_rest.points.size(); ++i)
        {
            desc.points.push_back(transformPoint(world, m_rest.points[i]));
            desc.inverseMass.push_back(m_pinned[i] ? 0.f : 1.f);
        }
        desc.triangles = m_rest.triangles;
        desc.stretchCompliance = softCompliance(m_stiffness);
        desc.shearCompliance = softCompliance(m_stiffness);
        desc.bendCompliance = softCompliance(m_bendStiffness);
        desc.limitStretch = !m_pinIndices.empty();
        desc.damping = m_damping;
        desc.gravityScale = m_gravityScale;
        desc.friction = m_friction;
        desc.pointRadius = m_thickness;
        desc.iterations = m_iterations;
        desc.layer = m_layer;
        m_body = physics.createSoftBody(desc);
        if (m_body == 0)
        {
            return;
        }
    }
    m_pinPositions.resize(m_pinIndices.size());
    for (std::size_t i = 0; i < m_pinIndices.size(); ++i)
    {
        m_pinPositions[i] = transformPoint(world, m_rest.points[m_pinIndices[i]]);
    }
    physics.setSoftBodyPins(
        m_body, m_pinIndices.data(), m_pinPositions.data(), static_cast<std::uint32_t>(m_pinIndices.size()));
    m_time += dt;
    physics.setSoftBodyWind(m_body, gusting(m_wind, m_gust, m_time), m_windDrag);
}

void Cloth::currentPoints(const Matrix4& nodeWorld, std::vector<vector3>& out) const
{
    const Matrix4 world = softBodyFrame(nodeWorld);
    if (m_shapeDirty)
    {
        // The rest shape is made when first asked for.
        const_cast<Cloth*>(this)->rebuildShape();
    }
    const bool live = simulating() && m_world->softBodyPoints(m_body, out) && out.size() == m_rest.points.size();
    if (!live)
    {
        out.resize(m_rest.points.size());
        for (std::size_t i = 0; i < m_rest.points.size(); ++i)
        {
            out[i] = transformPoint(world, m_rest.points[i]);
        }
        return;
    }
    // The pinned points are drawn where the node is this frame, not where the last physics
    // tick left them: the cloth does not come off a character that moves between ticks.
    for (const std::uint32_t index : m_pinIndices)
    {
        out[index] = transformPoint(world, m_rest.points[index]);
    }
}

void Cloth::submit(RenderSystem& renderSystem, const Material& material, const Matrix4& world)
{
    if (m_shapeDirty)
    {
        rebuildShape();
    }
    if (m_rest.points.empty() || m_rest.triangles.empty())
    {
        return;
    }
    currentPoints(world, m_points);
    const std::size_t pointCount = m_points.size();

    // A normal a point: the sum of the triangles around it, so the cloth shades smooth.
    std::vector<vector3> normals(pointCount, vector3{});
    for (std::size_t t = 0; t + 2 < m_rest.triangles.size(); t += 3)
    {
        const std::uint32_t a = m_rest.triangles[t];
        const std::uint32_t b = m_rest.triangles[t + 1];
        const std::uint32_t c = m_rest.triangles[t + 2];
        const vector3 face = cross(m_points[b] - m_points[a], m_points[c] - m_points[a]);
        normals[a] += face;
        normals[b] += face;
        normals[c] += face;
    }

    // The mesh has one more column than a tube has points: the seam, for the texture.
    const int meshRow = m_shape.tube ? m_rest.rowPoints + 1 : m_rest.rowPoints;
    const int rows = m_rest.rowCount;
    std::vector<Vertex> vertices(static_cast<std::size_t>(meshRow) * rows);
    for (int row = 0; row < rows; ++row)
    {
        for (int column = 0; column < meshRow; ++column)
        {
            const int pointColumn = column % m_rest.rowPoints;
            const std::size_t point = static_cast<std::size_t>(row) * m_rest.rowPoints + pointColumn;
            Vertex& vertex = vertices[static_cast<std::size_t>(row) * meshRow + column];
            vertex.position = m_points[point];
            vertex.texCoord = {
                static_cast<float>(column) / static_cast<float>(meshRow - 1),
                static_cast<float>(row) / static_cast<float>(rows - 1)};
            const vector3 normal = normals[point].normalized();
            vertex.normal = normal.lengthSquared() > 0.5f ? normal : vector3{0.f, 0.f, 1.f};
            // Along the row, for normal maps.
            const int before = m_shape.tube ? (pointColumn + m_rest.rowPoints - 1) % m_rest.rowPoints
                                            : std::max(pointColumn - 1, 0);
            const int after = m_shape.tube ? (pointColumn + 1) % m_rest.rowPoints
                                           : std::min(pointColumn + 1, m_rest.rowPoints - 1);
            const std::size_t rowStart = static_cast<std::size_t>(row) * m_rest.rowPoints;
            vector3 tangent = m_points[rowStart + after] - m_points[rowStart + before];
            tangent = (tangent - vertex.normal * dot(tangent, vertex.normal)).normalized();
            vertex.tangent = tangent.lengthSquared() > 0.5f ? tangent : vector3{1.f, 0.f, 0.f};
            vertex.bitangentSign = 1.f;
        }
    }
    m_mesh.setVertices(std::move(vertices));
    if (m_indicesDirty)
    {
        std::vector<std::uint32_t> indices;
        indices.reserve(m_rest.triangles.size());
        const auto at = [&](int column, int row) { return static_cast<std::uint32_t>(row * meshRow + column); };
        for (int row = 0; row + 1 < rows; ++row)
        {
            for (int column = 0; column + 1 < meshRow; ++column)
            {
                const std::uint32_t a = at(column, row);
                const std::uint32_t b = at(column + 1, row);
                const std::uint32_t c = at(column, row + 1);
                const std::uint32_t d = at(column + 1, row + 1);
                if ((row + column) % 2 == 0)
                {
                    indices.insert(indices.end(), {a, c, b, b, c, d});
                }
                else
                {
                    indices.insert(indices.end(), {a, c, d, a, d, b});
                }
            }
        }
        m_mesh.setIndices(std::move(indices));
        m_indicesDirty = false;
    }
    renderSystem.drawMesh(m_mesh, material, Matrix4::identity(), 0, m_mesh.indexCount(), nullptr, 0, &m_drawObject, 0);
}

// ---- Rope ----

Rope::Rope() : NodeObject(NodeObjectKind::Rope) {}

Rope::~Rope()
{
    releaseBody();
}

void Rope::onDetached()
{
    releaseBody();
}

void Rope::releaseBody()
{
    if (m_body != 0 && m_world && !m_worldAlive.expired())
    {
        m_world->destroySoftBody(m_body);
    }
    m_body = 0;
}

void Rope::resetSimulation()
{
    releaseBody();
}

bool Rope::simulating() const
{
    return m_body != 0 && m_world && !m_worldAlive.expired() && m_world->softBodyAlive(m_body);
}

void Rope::setLength(float length)
{
    m_length = std::max(length, 0.05f);
    releaseBody();
}

void Rope::setSegments(int segments)
{
    m_segments = std::clamp(segments, 2, 128);
    releaseBody();
}

void Rope::setEnd(End end)
{
    m_end = end;
    releaseBody();
}

void Rope::setEndPoint(const vector3& point)
{
    m_endPoint = point;
}

void Rope::setEndNode(std::string path)
{
    m_endNode = std::move(path);
}

void Rope::setStiffness(float stiffness)
{
    m_stiffness = clamp01(stiffness);
    releaseBody();
}

void Rope::setDamping(float damping)
{
    m_damping = std::max(damping, 0.f);
    releaseBody();
}

void Rope::setGravityScale(float scale)
{
    m_gravityScale = scale;
    releaseBody();
}

void Rope::setFriction(float friction)
{
    m_friction = std::max(friction, 0.f);
    releaseBody();
}

void Rope::setIterations(int iterations)
{
    m_iterations = std::clamp(iterations, 1, 32);
    releaseBody();
}

void Rope::setLayer(std::uint32_t layer)
{
    m_layer = layer;
    releaseBody();
}

void Rope::setRadius(float radius)
{
    m_radius = std::clamp(radius, 0.001f, 1.f);
    releaseBody();
}

void Rope::restLine(const Matrix4& world, const vector3* endWorld, std::vector<vector3>& out) const
{
    const vector3 start = transformPoint(world, vector3{});
    // Straight to where the end is pinned (the rope then sags to its length), or straight down.
    const vector3 finish = endWorld ? *endWorld : start + vector3{0.f, -m_length, 0.f};
    out.resize(static_cast<std::size_t>(m_segments) + 1);
    for (int i = 0; i <= m_segments; ++i)
    {
        const float along = static_cast<float>(i) / static_cast<float>(m_segments);
        out[static_cast<std::size_t>(i)] = start + (finish - start) * along;
    }
}

void Rope::update(float dt, const Matrix4& world, const vector3* endWorld, PhysicsWorld& physics)
{
    if (m_world != &physics || m_worldAlive.expired())
    {
        releaseBody();
        m_world = &physics;
        m_worldAlive = physics.softBodyOwner();
    }
    const bool endPinned = endWorld != nullptr;
    if (m_body != 0 && endPinned != m_bodyEndPinned)
    {
        releaseBody();
    }
    const std::uint32_t last = static_cast<std::uint32_t>(m_segments);
    if (m_body == 0 || !physics.softBodyAlive(m_body))
    {
        SoftBodyDesc desc;
        restLine(world, endWorld, desc.points);
        desc.inverseMass.assign(desc.points.size(), 1.f);
        desc.inverseMass[0] = 0.f;
        if (endPinned)
        {
            desc.inverseMass[last] = 0.f;
        }
        const float piece = m_length / static_cast<float>(m_segments);
        for (std::uint32_t i = 0; i < last; ++i)
        {
            desc.edges.insert(desc.edges.end(), {i, i + 1});
            desc.edgeRestLength.push_back(piece);
            desc.edgeCompliance.push_back(0.f);
        }
        if (m_stiffness > 0.01f)
        {
            // A length across every two pieces: it resists a bend.
            const float bend = softCompliance(m_stiffness);
            for (std::uint32_t i = 0; i + 2 <= last; ++i)
            {
                desc.edges.insert(desc.edges.end(), {i, i + 2});
                desc.edgeRestLength.push_back(piece * 2.f);
                desc.edgeCompliance.push_back(bend);
            }
        }
        desc.damping = m_damping;
        desc.gravityScale = m_gravityScale;
        desc.friction = m_friction;
        desc.pointRadius = m_radius;
        desc.iterations = m_iterations;
        desc.layer = m_layer;
        m_body = physics.createSoftBody(desc);
        m_bodyEndPinned = endPinned;
        if (m_body == 0)
        {
            return;
        }
    }
    std::uint32_t indices[2] = {0, last};
    vector3 positions[2] = {transformPoint(world, vector3{}), endWorld ? *endWorld : vector3{}};
    physics.setSoftBodyPins(m_body, indices, positions, endPinned ? 2u : 1u);
    m_time += dt;
    physics.setSoftBodyWind(m_body, gusting(m_wind, m_gust, m_time), m_windDrag);
}

void Rope::currentPoints(const Matrix4& world, const vector3* endWorld, std::vector<vector3>& out) const
{
    const bool live = simulating() && m_world->softBodyPoints(m_body, out) &&
                      out.size() == static_cast<std::size_t>(m_segments) + 1;
    if (!live)
    {
        restLine(world, endWorld, out);
        return;
    }
    // The ends are drawn where their nodes are this frame.
    out.front() = transformPoint(world, vector3{});
    if (endWorld && m_bodyEndPinned)
    {
        out.back() = *endWorld;
    }
}

void Rope::submit(RenderSystem& renderSystem, const Material& material, const Matrix4& world, const vector3* endWorld)
{
    currentPoints(world, endWorld, m_points);
    // The texture is square on the rope: once around is as long as it is along.
    buildRopeTube(m_points, m_radius, m_sides, m_radius * 6.2831853f, m_tube);
    if (m_tube.indices.empty())
    {
        return;
    }
    const int ring = m_sides + 1;
    std::vector<Vertex> vertices(m_tube.positions.size());
    for (std::size_t i = 0; i < vertices.size(); ++i)
    {
        Vertex& vertex = vertices[i];
        vertex.position = m_tube.positions[i];
        vertex.normal = m_tube.normals[i];
        vertex.texCoord = m_tube.uvs[i];
        // Around the rope, for normal maps.
        const std::size_t line = i / static_cast<std::size_t>(ring);
        const std::size_t next = std::min(line + 1, m_points.size() - 1);
        const std::size_t previous = line > 0 ? line - 1 : 0;
        const vector3 along = (m_points[next] - m_points[previous]).normalized();
        const vector3 tangent = cross(along, vertex.normal).normalized();
        vertex.tangent = tangent.lengthSquared() > 0.5f ? tangent : vector3{1.f, 0.f, 0.f};
        vertex.bitangentSign = 1.f;
    }
    m_mesh.setVertices(std::move(vertices));
    if (m_meshSegments != m_segments || m_meshSides != m_sides)
    {
        m_mesh.setIndices(m_tube.indices);
        m_meshSegments = m_segments;
        m_meshSides = m_sides;
    }
    renderSystem.drawMesh(m_mesh, material, Matrix4::identity(), 0, m_mesh.indexCount(), nullptr, 0, &m_drawObject, 0);
}

} // namespace mh
