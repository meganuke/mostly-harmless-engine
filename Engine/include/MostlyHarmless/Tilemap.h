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

// A tile that is a slope: solid under a straight line from its left side to its right one,
// or over that line with `ceiling`. left and right are the line's heights at the two sides,
// 0 at the tile's bottom and 1 at its top, as the tile is on the sheet: a cell that lays the
// tile another way (Tilemap::kFlipX and the others) turns the slope with it. With left
// equal to right the tile is a slab of that height.
struct TilemapSlope
{
    int tile = 0;
    float left = 0.f;
    float right = 1.f;
    bool ceiling = false;
};

// The solid part of a slope's cell (Tilemap::slopeAt): three or four corners going round
// anticlockwise, each from 0 to 1 across the cell (x) and up it (y).
struct TilemapSlopeShape
{
    int count = 0;
    float x[4] = {};
    float y[4] = {};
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
    static constexpr int kMaxLayerName = 64;
    static constexpr int kMaxSlopes = 256;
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
    // A layer's name, for whoever edits the map: nothing in the engine goes by it. Empty as
    // a layer starts, kMaxLayerName bytes at most. findLayer gives the first layer of a
    // name, -1 for none.
    void setLayerName(int layer, std::string name);
    const std::string& layerName(int layer) const;
    int findLayer(const std::string& name) const;
    // A layer that is not visible is not drawn. Its tiles stop what they stop all the same:
    // a layer of solid tiles that is not seen is the collision drawn by hand. Visible as a
    // layer starts; true for a layer the map does not have.
    void setLayerVisible(int layer, bool visible);
    bool layerVisible(int layer) const;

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
    // The tiles that are slopes, at most kMaxSlopes: a tile has one slope, and a slope tile
    // is neither solid nor one-way. One with a tile under 0, or whose line leaves nothing
    // solid, is left out. The heights are held to 0..1.
    void setSlopes(std::vector<TilemapSlope> slopes);
    const std::vector<TilemapSlope>& slopes() const { return m_slopes; }
    // How thick the solid tiles are across the map's plane, along its z: what a body or a
    // character that is not exactly on the plane still meets. 0 (the default) is a tile's size.
    void setCollisionDepth(float depth);
    float collisionDepth() const { return m_collisionDepth; }
    // False with no collision, for an empty cell and outside the map. A cell's number may
    // be given whole: how the tile is laid does not count.
    bool solidTile(int tile) const;
    bool oneWayTile(int tile) const;
    bool slopeTile(int tile) const;
    // A cell is solid when the tile of any of its layers is. When none is, it is a slope
    // when the tile of one is a slope (the uppermost such layer's), and else one-way when
    // one is one-way.
    bool solidAt(int x, int y) const;
    bool oneWayAt(int x, int y) const;
    // The solid part of a slope's cell, as the cell lays its tile. False for a cell that
    // is no slope.
    bool slopeAt(int x, int y, TilemapSlopeShape& shape) const;

    // The solid tiles as boxes joined into as few as cover them, as one mesh in the map's
    // own space, for a Collider (the scene gives the node one: Scene::update). The second
    // is the one-way tiles'. collisionVersion grows whenever either would change.
    // A map with slopes listed gives the first as the outline of what is solid, tiles and
    // slopes together: a wall for each stretch of its edge, as long as the edge runs
    // straight, and no face between two solid cells, so what moves along a ramp or onto the
    // ground beside it meets one face.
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
    // width and height, along the map's own x and y. Against a slope the box counts by its
    // middle line, from its foot to its head, as moveBox takes it.
    bool boxOverlapsSolid(const vector3& center, float halfWidth, float halfHeight) const;
    // Moves a box by `move` (along the map's x and y), stopping at the solid tiles: first
    // along x, then along y, so it slides along a wall. A one-way tile stops it only when
    // it comes down onto it from above. Returns the box's new middle; hitX and hitY say
    // whether it was stopped along each.
    // On a map with slopes the box meets a slope by its middle line: the middle of its
    // foot rides the slope up and down, its sides hanging over the ground beside. Going
    // across, it is lifted by the slope under its foot, and stopped (hitX) by a slope's
    // upright side and where a slope leaves it no room under a ceiling. Coming down, it
    // lands on the slope under the middle of its foot (hitY); going up, the middle of its
    // head stops at a slope over it. A box that stood on the ground and is not going up
    // keeps to a slope that falls away under it, as steep as that slope is (hitY).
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
    // A stretch of the edge of what is solid, from a to b in cells, the solid on its left.
    struct CollisionWall
    {
        float ax = 0.f;
        float ay = 0.f;
        float bx = 0.f;
        float by = 0.f;
        bool operator==(const CollisionWall& other) const
        {
            return ax == other.ax && ay == other.ay && bx == other.bx && by == other.by;
        }
    };
    // A slope's cell and its solid part.
    struct CollisionSlope
    {
        int x = 0;
        int y = 0;
        TilemapSlopeShape shape;
        bool operator==(const CollisionSlope& other) const;
    };
    // What a collision mesh is made of. As boxes: each box whole, six faces. As an outline:
    // the walls stand along the edge, and the boxes and the slopes are only the two faces
    // across the map's plane.
    struct CollisionShapes
    {
        bool outline = false;
        std::vector<CollisionBox> boxes;
        std::vector<CollisionWall> walls;
        std::vector<CollisionSlope> slopes;
        bool operator==(const CollisionShapes& other) const
        {
            return outline == other.outline && boxes == other.boxes && walls == other.walls && slopes == other.slopes;
        }
        bool empty() const { return boxes.empty() && walls.empty() && slopes.empty(); }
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
        // What begins in it, of the solid tiles and of the one-way ones (collisionPartMesh),
        // and what each mesh was made of.
        Mesh solid;
        Mesh oneWay;
        CollisionShapes solidShapes;
        CollisionShapes oneWayShapes;
        // Made again whatever it holds: the tiles' size or the boxes' depth changed.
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
    // The edge of what is solid, tiles and slopes, as walls each as long as it runs
    // straight, and the slopes' cells.
    void collectOutline(std::vector<CollisionWall>& walls, std::vector<CollisionSlope>& slopes) const;
    // All the map's solid tiles (and slopes), or its one-way ones, as what a mesh is made of.
    void collectShapes(bool oneWay, CollisionShapes& out) const;
    void buildCollisionMesh(const CollisionShapes& shapes, Mesh& out) const;
    // Shares the map's boxes, walls and slopes out among the parts and makes again the
    // meshes of those that are not made of what they now hold.
    void refreshPartBoxes(bool oneWay);
    // The slope of a tile, null for none, and the solid part it leaves a cell laid `flips`.
    const TilemapSlope* slopeOf(int tile) const;
    static bool slopeShape(const TilemapSlope& slope, int flips, TilemapSlopeShape& out);
    vector3 moveBoxOnSlopes(vector3 at, float moveX, float moveY, float halfWidth, float halfHeight, bool* hitX, bool* hitY) const;
    std::vector<int>& grid(int layer) { return layer <= 0 ? m_cells : m_upper[static_cast<std::size_t>(layer - 1)]; }
    const std::vector<int>& grid(int layer) const { return layer <= 0 ? m_cells : m_upper[static_cast<std::size_t>(layer - 1)]; }
    // What each cell stops, a byte a cell, as solidAt, oneWayAt and slopeAt tell it. The
    // passes that collect the map's shapes read it in place of every layer's tile of every
    // cell, which is most of what one changed tile costs on a large map. Made whole the
    // first time it is asked for after the lists, the size or the layers change
    // (noteCollisionChanged), and kept a cell at a time by setTile from then on.
    enum CellKind : std::uint8_t
    {
        kCellNothing = 0,
        kCellSolid = 1,
        kCellOneWay = 2,
        kCellSlope = 3,
    };
    std::uint8_t cellKindOf(int x, int y) const;
    const std::vector<std::uint8_t>& cellKinds() const;
    mutable std::vector<std::uint8_t> m_cellKinds;
    mutable bool m_cellKindsValid = false;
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
    // For each layer, the first too: its name and whether it is left undrawn.
    std::vector<std::string> m_layerNames{std::string()};
    std::vector<char> m_layerHidden{0};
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
    // In order of tile.
    std::vector<TilemapSlope> m_slopes;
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
