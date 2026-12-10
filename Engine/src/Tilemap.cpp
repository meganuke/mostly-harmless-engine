#include "MostlyHarmless/Tilemap.h"

#include "MostlyHarmless/Node.h"
#include "MostlyHarmless/RenderSystem.h"

#include <algorithm>
#include <cstdint>

namespace mh
{

Tilemap::Tilemap()
    : NodeObject(NodeObjectKind::Tilemap)
    , m_cells(static_cast<std::size_t>(m_width * m_height), -1)
{
}

void Tilemap::setColumns(int columns)
{
    m_columns = std::max(1, columns);
    m_meshDirty = true;
}

void Tilemap::setRows(int rows)
{
    m_rows = std::max(1, rows);
    m_meshDirty = true;
}

void Tilemap::setTileSize(float size)
{
    if (size < 0.01f)
    {
        size = 0.01f;
    }
    if (size == m_tileSize)
    {
        return;
    }
    m_tileSize = size;
    m_meshDirty = true;
}

void Tilemap::setMapSize(int width, int height)
{
    if (width < 1)
    {
        width = 1;
    }
    if (height < 1)
    {
        height = 1;
    }
    if (width > kMaxEdge)
    {
        width = kMaxEdge;
    }
    if (height > kMaxEdge)
    {
        height = kMaxEdge;
    }
    while (width * height > kMaxCells && height > 1)
    {
        --height;
    }
    while (width * height > kMaxCells && width > 1)
    {
        --width;
    }
    if (width == m_width && height == m_height)
    {
        return;
    }
    std::vector<int> next(static_cast<std::size_t>(width * height), -1);
    const int copyW = std::min(width, m_width);
    const int copyH = std::min(height, m_height);
    for (int y = 0; y < copyH; ++y)
    {
        for (int x = 0; x < copyW; ++x)
        {
            next[static_cast<std::size_t>(y * width + x)] = m_cells[static_cast<std::size_t>(y * m_width + x)];
        }
    }
    m_width = width;
    m_height = height;
    m_cells = std::move(next);
    m_meshDirty = true;
}

bool Tilemap::setTile(int x, int y, int tile)
{
    if (x < 0 || y < 0 || x >= m_width || y >= m_height)
    {
        return false;
    }
    if (tile < -1)
    {
        tile = -1;
    }
    int& cell = m_cells[static_cast<std::size_t>(y * m_width + x)];
    if (cell == tile)
    {
        return true;
    }
    cell = tile;
    m_meshDirty = true;
    return true;
}

int Tilemap::tileAt(int x, int y) const
{
    if (x < 0 || y < 0 || x >= m_width || y >= m_height)
    {
        return -1;
    }
    return m_cells[static_cast<std::size_t>(y * m_width + x)];
}

bool Tilemap::setCells(const std::vector<int>& cells)
{
    if (static_cast<int>(cells.size()) != m_width * m_height)
    {
        return false;
    }
    m_cells = cells;
    for (int& cell : m_cells)
    {
        if (cell < -1)
        {
            cell = -1;
        }
    }
    m_meshDirty = true;
    return true;
}

void Tilemap::setSortingOrder(int order)
{
    if (order < -100000)
    {
        order = -100000;
    }
    if (order > 100000)
    {
        order = 100000;
    }
    m_sortingOrder = order;
}

void Tilemap::rebuildMesh()
{
    const int cols = std::max(1, m_columns);
    const int rows = std::max(1, m_rows);
    const int sheet = cols * rows;
    const float size = m_tileSize;
    const float tw = 1.f / static_cast<float>(cols);
    const float th = 1.f / static_cast<float>(rows);

    std::vector<Vertex> vertices;
    std::vector<std::uint32_t> indices;
    vertices.reserve(static_cast<std::size_t>(m_width * m_height * 4));
    indices.reserve(static_cast<std::size_t>(m_width * m_height * 6));

    for (int y = 0; y < m_height; ++y)
    {
        for (int x = 0; x < m_width; ++x)
        {
            const int tile = m_cells[static_cast<std::size_t>(y * m_width + x)];
            if (tile < 0 || tile >= sheet)
            {
                continue;
            }
            const int col = tile % cols;
            const int row = tile / cols;
            const float u0 = static_cast<float>(col) * tw;
            const float u1 = u0 + tw;
            // v=0 is the top row of the PNG. The cell's top edge carries the smaller v.
            const float v1 = static_cast<float>(row) * th;
            const float v0 = v1 + th;
            const float x0 = static_cast<float>(x) * size;
            const float x1 = x0 + size;
            const float y0 = static_cast<float>(y) * size;
            const float y1 = y0 + size;
            const auto base = static_cast<std::uint32_t>(vertices.size());

            Vertex vertex;
            vertex.normal = {0.f, 0.f, 1.f};
            vertex.position = {x0, y0, 0.f};
            vertex.texCoord = {u0, v0};
            vertices.push_back(vertex);
            vertex.position = {x1, y0, 0.f};
            vertex.texCoord = {u1, v0};
            vertices.push_back(vertex);
            vertex.position = {x1, y1, 0.f};
            vertex.texCoord = {u1, v1};
            vertices.push_back(vertex);
            vertex.position = {x0, y1, 0.f};
            vertex.texCoord = {u0, v1};
            vertices.push_back(vertex);
            indices.push_back(base);
            indices.push_back(base + 1);
            indices.push_back(base + 2);
            indices.push_back(base);
            indices.push_back(base + 2);
            indices.push_back(base + 3);
        }
    }

    m_mesh.setVertices(std::move(vertices));
    m_mesh.setIndices(std::move(indices));
    m_meshDirty = false;
}

void Tilemap::submit(RenderSystem& renderSystem, Texture* texture)
{
    if (m_meshDirty)
    {
        rebuildMesh();
    }
    if (m_mesh.indexCount() == 0)
    {
        return;
    }
    const Node* owner = node();
    const Matrix4 world = owner ? owner->worldMatrix() : Matrix4::identity();
    const float color[4] = {1.f, 1.f, 1.f, 1.f};
    renderSystem.drawTransparent(
        m_mesh, texture, world, 0, m_mesh.indexCount(), TransparentBlend::Alpha, color);
    if (m_sortingOrder != 0)
    {
        renderSystem.tagTransparentOrder(m_sortingOrder, 0.f);
    }
}

} // namespace mh
