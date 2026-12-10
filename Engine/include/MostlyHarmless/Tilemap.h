#pragma once

#include "MostlyHarmless/Api.h"
#include "MostlyHarmless/Mesh.h"
#include "MostlyHarmless/NodeObject.h"

#include <string>
#include <vector>

namespace mh
{

class RenderSystem;
class Texture;
struct Matrix4;

// A grid of tileset indices on the local XY plane. Cell (0, 0) is the bottom-left
// corner of the node. -1 is empty. Tile 0 is the top-left cell of the sheet.
class MH_API Tilemap : public NodeObject
{
public:
    static constexpr int kMaxEdge = 256;
    static constexpr int kMaxCells = 4096;

    Tilemap();

    void setTextureFile(std::string file) { m_textureFile = std::move(file); }
    const std::string& textureFile() const { return m_textureFile; }

    void setColumns(int columns);
    int columns() const { return m_columns; }
    void setRows(int rows);
    int rows() const { return m_rows; }

    void setTileSize(float size);
    float tileSize() const { return m_tileSize; }
    void setCrisp(bool enabled) { m_crisp = enabled; }
    bool crisp() const { return m_crisp; }

    // Keeps the overlapping corner. New cells are empty. Edges clamp to 1..256,
    // and the cell count clamps to kMaxCells.
    void setMapSize(int width, int height);
    int width() const { return m_width; }
    int height() const { return m_height; }

    // False when the cell is outside the map. tile < -1 becomes empty.
    bool setTile(int x, int y, int tile);
    int tileAt(int x, int y) const;

    // Row-major, y = 0 is the bottom row. False when the length is not width * height.
    bool setCells(const std::vector<int>& cells);
    const std::vector<int>& cells() const { return m_cells; }

    void setSortingOrder(int order);
    int sortingOrder() const { return m_sortingOrder; }

    void rebuildMesh();
    const Mesh& mesh() const { return m_mesh; }

    void submit(RenderSystem& renderSystem, Texture* texture);

private:
    std::string m_textureFile;
    int m_columns = 1;
    int m_rows = 1;
    float m_tileSize = 1.f;
    bool m_crisp = false;
    int m_width = 8;
    int m_height = 8;
    int m_sortingOrder = 0;
    std::vector<int> m_cells;
    Mesh m_mesh;
    bool m_meshDirty = true;
};

} // namespace mh
