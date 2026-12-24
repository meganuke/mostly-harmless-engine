#pragma once

#include "MostlyHarmless/Api.h"
#include "MostlyHarmless/Mesh.h"
#include "MostlyHarmless/NodeObject.h"
#include "MostlyHarmless/Vector3.h"

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace mh
{

class RenderSystem;
class Texture;
struct Matrix4;

// A set of tiles that join by themselves (Tilemap::paintTerrain): which of them a cell
// shows is worked out from its neighbours of the same set. The set's tiles follow each
// other on the sheet from firstTile.
struct TilemapTerrain
{
    std::string name;
    int firstTile = 0;
    // 16: a tile for each combination of the four neighbours, firstTile + mask, the mask
    // having 1 for the cell above, 2 for the one to the right, 4 below and 8 to the left.
    // 47: the corners count too (Tilemap::blobIndex says which tile a neighbourhood takes).
    int tiles = 16;
};

// A tile that changes by itself: every cell that has `tile` shows the tiles of `frames`
// one after another, `fps` of them a second, and starts over.
struct TilemapAnimation
{
    int tile = 0;
    std::vector<int> frames;
    float fps = 6.f;
};

enum class TilemapCollision
{
    // The map is only drawn.
    None = 0,
    // Its solid tiles stop what moves (Tilemap::setSolidTiles).
    Solid = 1
};

// A grid of tileset indices on the local XY plane. Cell (0, 0) is the bottom-left
// corner of the node. -1 is empty. Tile 0 is the top-left cell of the sheet.
//
// A cell's number is its tile and, over it, how the tile is laid (kFlipX, kFlipY,
// kFlipDiagonal): tileOf gives the tile alone, which is what the sets, the animations and
// the lists of solid tiles know a tile by.
//
// A map has one layer or several, each a grid of its own drawn over the one before, all
// of the same sheet. The calls that name no layer are the first one's.
class MH_API Tilemap : public NodeObject
{
public:
    static constexpr int kMaxEdge = 1024;
    static constexpr int kMaxCells = 262144;
    // A map of this many cells or fewer is one mesh. A larger one is drawn in square parts
    // of kPartEdge cells a side: a part is made again only when one of its cells changes,
    // and only the parts in view are drawn.
    static constexpr int kWholeCells = 4096;
    static constexpr int kPartEdge = 64;
    static constexpr int kMaxTerrains = 32;
    static constexpr int kMaxAnimations = 64;
    static constexpr int kMaxAnimationFrames = 32;
    static constexpr int kMaxListedTiles = 4096;
    static constexpr int kMaxLayers = 8;
    // How a cell's tile is laid, added to the tile's number: turned over from left to
    // right, from top to bottom, and across its diagonal (the corner at the top right and
    // the one at the bottom left change places), the diagonal first, as Tiled has them. A
    // quarter turn clockwise is kFlipDiagonal | kFlipX, a half turn kFlipX | kFlipY, and a
    // quarter turn the other way kFlipDiagonal | kFlipY.
    static constexpr int kFlipX = 1 << 28;
    static constexpr int kFlipY = 1 << 29;
    static constexpr int kFlipDiagonal = 1 << 30;
    static constexpr int kTileMask = kFlipX - 1;
    // The tile of a cell's number, -1 for an empty one, and how it is laid.
    static int tileOf(int cell) { return cell < 0 ? -1 : (cell & kTileMask); }
    static int flipsOf(int cell) { return cell < 0 ? 0 : (cell & ~kTileMask); }
    // The same cell turned a quarter clockwise from how it is laid now: four of them
    // bring it back. An empty cell stays empty.
    static int turnedClockwise(int cell);

    Tilemap();
    ~Tilemap() override;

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

    // Keeps the overlapping corner. New cells are empty. Edges clamp to 1..kMaxEdge,
    // and the cell count clamps to kMaxCells.
    void setMapSize(int width, int height);
    int width() const { return m_width; }
    int height() const { return m_height; }

    // False when the cell is outside the map. tile < -1 becomes empty.
    bool setTile(int x, int y, int tile);
    int tileAt(int x, int y) const;
    // Every cell of the rectangle that is inside the map. How many it changed.
    int fillTiles(int x, int y, int width, int height, int tile);

    // Row-major, y = 0 is the bottom row. False when the length is not width * height.
    bool setCells(const std::vector<int>& cells);
    const std::vector<int>& cells() const { return m_cells; }

    // ---- Layers.
    // How many layers the map has, 1 to kMaxLayers: one as it starts. More adds empty ones
    // over those there are; fewer drops the upper ones.
    void setLayerCount(int count);
    int layerCount() const { return 1 + static_cast<int>(m_upper.size()); }
    // The same as above for one layer, 0 the bottom one. False, -1 and 0 for a layer the
    // map does not have.
    bool setTile(int layer, int x, int y, int tile);
    int tileAt(int layer, int x, int y) const;
    int fillTiles(int layer, int x, int y, int width, int height, int tile);
    bool setLayerCells(int layer, const std::vector<int>& cells);
    // The cells of a layer. Those of the first for a layer the map does not have.
    const std::vector<int>& layerCells(int layer) const;

    void setSortingOrder(int order);
    int sortingOrder() const { return m_sortingOrder; }

    // ---- Tiles that join by themselves.
    // The sets, at most kMaxTerrains. One with no name, a firstTile under 0 or a count
    // that is not 16 or 47 is left out, and so is a second one of a name.
    void setTerrains(std::vector<TilemapTerrain> terrains);
    const std::vector<TilemapTerrain>& terrains() const { return m_terrains; }
    // The set a tile belongs to, -1 for none; and the set of that name.
    int terrainOf(int tile) const;
    int findTerrain(const std::string& name) const;
    // Makes the cell of a set (-1 empties it) and gives it and the eight cells round it
    // the tile their neighbours call for. A cell past the edge of the map counts as one of
    // the set, so a terrain runs off the map with no border. False for a cell outside the
    // map or a set that is not there.
    bool paintTerrain(int x, int y, int terrain);
    // The same for a rectangle. How many cells it painted.
    int fillTerrain(int x, int y, int width, int height, int terrain);
    // Both on one layer: a set joins with the cells of its own layer alone.
    bool paintTerrain(int layer, int x, int y, int terrain);
    int fillTerrain(int layer, int x, int y, int width, int height, int terrain);
    // Works out again the tile of every cell that is of a set: after cells were set whole.
    void retile();
    // Which of a 47-tile set's tiles a neighbourhood takes, 0 to 46. The mask has 1 for the
    // cell above, 2 above right, 4 right, 8 below right, 16 below, 32 below left, 64 left
    // and 128 above left; a corner counts only when both cells beside it do. The tiles are
    // in the order of those masks, the smallest first (blobMask gives the mask of each).
    static int blobIndex(int mask);
    static int blobMask(int index);

    // ---- Tiles that change by themselves.
    // At most kMaxAnimations, each of at most kMaxAnimationFrames. One with no frames, an
    // fps of 0 or under, or a tile another already has, is left out.
    void setAnimations(std::vector<TilemapAnimation> animations);
    const std::vector<TilemapAnimation>& animations() const { return m_animations; }
    // Scene::update. Moves the animated tiles on.
    void update(float dt);

    // ---- Collision.
    void setCollision(TilemapCollision collision);
    TilemapCollision collision() const { return m_collision; }
    // The tiles that are solid. With none listed every tile is, but the one-way ones.
    void setSolidTiles(std::vector<int> tiles);
    const std::vector<int>& solidTiles() const { return m_solidTiles; }
    // The tiles that are solid from above only: a platform that is jumped up through.
    void setOneWayTiles(std::vector<int> tiles);
    const std::vector<int>& oneWayTiles() const { return m_oneWayTiles; }
    // How thick the solid tiles are across the map's plane, along its z: what a body or a
    // character that is not exactly on the plane still meets. 0 (the default) is a tile's size.
    void setCollisionDepth(float depth);
    float collisionDepth() const { return m_collisionDepth; }
    // False with no collision, for an empty cell and outside the map. A cell's number may
    // be given whole: how the tile is laid does not count.
    bool solidTile(int tile) const;
    bool oneWayTile(int tile) const;
    // A cell is solid when the tile of any of its layers is, and one-way when none is
    // solid and one is one-way.
    bool solidAt(int x, int y) const;
    bool oneWayAt(int x, int y) const;

    // The solid tiles as boxes joined into as few as cover them, as one mesh in the map's
    // own space, for a Collider (the scene gives the node one: Scene::update). The second
    // is the one-way tiles'. collisionVersion grows whenever either would change.
    const Mesh& collisionMesh();
    const Mesh& oneWayMesh();
    // The same boxes shared out among the parts the map is drawn in, for a Collider that
    // takes its mesh in pieces (Collider::setCollisionMeshParts): a map of kWholeCells cells
    // or fewer is one piece, a larger one has a piece for each square of kPartEdge cells.
    // A box is whole in the piece its bottom left cell is in, however far it goes on, so a
    // floor is one box across the pieces. A tile that changes makes again only the pieces
    // whose boxes changed. A piece where no box begins is an empty mesh.
    int collisionPartCount() const { return static_cast<int>(m_parts.size()); }
    const Mesh& collisionPartMesh(int part);
    const Mesh& oneWayPartMesh(int part);
    std::uint32_t collisionVersion() const { return m_collisionVersion; }
    // What the scene last gave a Collider, so it gives it again only when it changed.
    std::uint32_t boundCollisionVersion() const { return m_boundVersion; }
    void setBoundCollisionVersion(std::uint32_t version) { m_boundVersion = version; }
    // The cells whose solid tiles changed since this was last asked, as the rectangle that
    // holds them (x1 and y1 are its last cells), and forgets them. False when none did. The
    // scene wakes the bodies resting there (Scene::update).
    bool takeCollisionChange(int& x0, int& y0, int& x1, int& y1);

    // ---- Where things are on the map, with no physics. Points are in the world; the map
    // is taken as it lies on its node's XY plane.
    // The cell a point is in. False outside the map (x and y are still given).
    bool worldToCell(const vector3& world, int& x, int& y) const;
    // The middle of a cell.
    vector3 cellToWorld(int x, int y) const;
    // Whether a box touches a solid tile. The box is given by its middle and half its
    // width and height, along the map's own x and y.
    bool boxOverlapsSolid(const vector3& center, float halfWidth, float halfHeight) const;
    // Moves a box by `move` (along the map's x and y), stopping at the solid tiles: first
    // along x, then along y, so it slides along a wall. A one-way tile stops it only when
    // it comes down onto it from above. Returns the box's new middle; hitX and hitY say
    // whether it was stopped along each.
    vector3 moveBox(
        const vector3& center, float halfWidth, float halfHeight, const vector3& move, bool* hitX = nullptr, bool* hitY = nullptr) const;

    // The first part's mesh: the whole map's when it has kWholeCells cells or fewer.
    void rebuildMesh();
    const Mesh& mesh() const { return m_parts.front()->mesh; }
    int partCount() const { return static_cast<int>(m_parts.size()); }

    void submit(RenderSystem& renderSystem, Texture* texture);

protected:
    void onAttached(Node* node) override;
    void onDetached() override;

private:
    // A run of tiles, and the rows over it that repeat it, as one box: in cells.
    struct CollisionBox
    {
        int x = 0;
        int y = 0;
        int width = 0;
        int height = 0;
        bool operator==(const CollisionBox& other) const
        {
            return x == other.x && y == other.y && width == other.width && height == other.height;
        }
    };
    struct Part
    {
        Mesh mesh;
        int x = 0;
        int y = 0;
        int width = 0;
        int height = 0;
        bool dirty = true;
        // One of its cells shows a tile that changes by itself.
        bool animated = false;
        // The boxes that begin in it, of the solid tiles and of the one-way ones
        // (collisionPartMesh), and the boxes each mesh was made of.
        Mesh solid;
        Mesh oneWay;
        std::vector<CollisionBox> solidBoxes;
        std::vector<CollisionBox> oneWayBoxes;
        // Made again whatever its boxes are: the tiles' size or the boxes' depth changed.
        bool solidDirty = true;
        bool oneWayDirty = true;
    };

    void layoutParts();
    void rebuildPart(Part& part);
    void markCell(int x, int y);
    void markAll();
    void noteCollisionChanged();
    void noteCollisionChanged(int x, int y);
    void rebuildShown();
    int terrainTile(int layer, int x, int y, int terrain) const;
    bool sameTerrain(int layer, int x, int y, int terrain) const;
    void fixTerrainAt(int layer, int x, int y);
    // The boxes of the map's solid tiles, or of its one-way ones, from the bottom row up.
    void collectBoxes(bool oneWay, std::vector<CollisionBox>& out) const;
    void buildBoxMesh(const std::vector<CollisionBox>& boxes, Mesh& out) const;
    // Shares the map's boxes out among the parts and makes again the meshes of those whose
    // boxes are not the ones they were made of.
    void refreshPartBoxes(bool oneWay);
    std::vector<int>& grid(int layer) { return layer <= 0 ? m_cells : m_upper[static_cast<std::size_t>(layer - 1)]; }
    const std::vector<int>& grid(int layer) const { return layer <= 0 ? m_cells : m_upper[static_cast<std::size_t>(layer - 1)]; }
    // The colliders the scene gave this map's boxes let go of them. Gone: the map is taken
    // off its node, and every one lets go. Pieces: the parts are laid out again, the
    // pieces' let go, and the whole map's too when the map is to give pieces from now on.
    enum class Release
    {
        Gone,
        Pieces,
        ToPieces,
    };
    void releaseColliders(Node* owner, Release release);
    vector3 toLocal(const vector3& world) const;
    vector3 toWorld(const vector3& local) const;

    std::string m_textureFile;
    int m_columns = 1;
    int m_rows = 1;
    float m_tileSize = 1.f;
    bool m_crisp = false;
    int m_width = 8;
    int m_height = 8;
    int m_sortingOrder = 0;
    std::vector<int> m_cells;
    // The layers over the first, each as m_cells is.
    std::vector<std::vector<int>> m_upper;
    std::vector<std::unique_ptr<Part>> m_parts;

    std::vector<TilemapTerrain> m_terrains;
    std::vector<TilemapAnimation> m_animations;
    // For each animation, the frame it is on and the tile that frame shows.
    std::vector<int> m_animationFrame;
    std::vector<int> m_shown;
    double m_time = 0.0;

    TilemapCollision m_collision = TilemapCollision::None;
    std::vector<int> m_solidTiles;
    std::vector<int> m_oneWayTiles;
    float m_collisionDepth = 0.f;
    Mesh m_solidMesh;
    Mesh m_oneWayMesh;
    bool m_solidMeshDirty = true;
    bool m_oneWayMeshDirty = true;
    // The parts' boxes are to be shared out again (refreshPartBoxes).
    bool m_solidPartsStale = true;
    bool m_oneWayPartsStale = true;
    std::uint32_t m_collisionVersion = 1;
    std::uint32_t m_boundVersion = 0;
    // The cells whose solid tiles changed (takeCollisionChange). None when x1 < x0.
    int m_changeX0 = 0;
    int m_changeY0 = 0;
    int m_changeX1 = -1;
    int m_changeY1 = -1;
    // The node it is on, kept for when it is taken off it: node() is null by then.
    Node* m_owner = nullptr;
};

} // namespace mh
