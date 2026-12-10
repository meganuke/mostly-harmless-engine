#pragma once

#include "MostlyHarmless/Api.h"
#include "MostlyHarmless/Matrix4.h"
#include "MostlyHarmless/NodeObject.h"
#include "MostlyHarmless/Vector3.h"

#include <cstdint>
#include <string>
#include <vector>

namespace mh
{

class Node;
class Scene;

// What a cell of a city holds.
enum class CityCell : std::uint8_t
{
    Empty = 0,
    Road,
    Building,
    Park
};

// A kind of building the planner may set down: its footprint in cells, as the prefab stands
// with its front along +Z, and where in the city it belongs.
struct CityBuildingShape
{
    int width = 1;
    int depth = 1;
    // How often it is picked next to the others that fit. 0 never.
    float weight = 1.f;
    // How far from the middle of the city it may stand: 0 the middle, 1 the rim. A tower
    // with 0 to 0.3 makes a downtown; a house with 0.5 to 1 the outskirts.
    float centerMin = 0.f;
    float centerMax = 1.f;
    // A park: it fills the blocks picked to be parks, and nothing else.
    bool park = false;
    // The district it belongs to (an index into the settings' districts): it stands only in
    // the blocks of that district. -1: in any block.
    int district = -1;
};

// A district: a spot in the city, in cells from the corner with the least x and z. A block
// belongs to the district whose spot is nearest its middle, of those that reach it: `radius`
// (in cells) is how far a district reaches, 0 for as far as the city goes. A block no district
// reaches belongs to none, and gets the shapes of no district only.
struct CityDistrictSpot
{
    float x = 0.f;
    float z = 0.f;
    float radius = 0.f;
};

struct CityPlanSettings
{
    std::uint32_t seed = 1;
    // The city, in cells.
    int width = 32;
    int depth = 32;
    // Avenues: roads right across the city, one every so many cells (0: none), and how many
    // cells wide each is. Wider than 1, the cells of an avenue have road on three or four
    // sides, so the road pieces they get are tees and crosses: give `road` alone then.
    int avenueEvery = 12;
    int avenueWidth = 1;
    // Streets, a cell wide, cut what is between the avenues into blocks: a piece is cut
    // again while it is longer than blockMax, and no block comes out shorter than blockMin.
    int blockMin = 2;
    int blockMax = 5;
    // A road all round the rim.
    bool ringRoad = true;
    // The share of the blocks that are parks (0 to 1), and of the lots left empty.
    float parkChance = 0.08f;
    float emptyChance = 0.f;
    // None: the whole city is one, and only `centerMin`/`centerMax` say what goes where.
    std::vector<CityDistrictSpot> districts;
};

// A cell of road: which of its four neighbours are road too (bit 0 the one at -z, 1 at +x,
// 2 at +z, 3 at -x), from which the piece and its turn follow.
struct CityRoad
{
    int x = 0;
    int z = 0;
    int links = 0;
    bool avenue = false;
};

// A building (or a park's piece) set down: which shape, the cell of its corner with the
// least x and z, the cells it takes once turned, and its quarter turns about +Y. Its front
// faces the nearest road of its block.
struct CityLot
{
    int shape = -1;
    int x = 0;
    int z = 0;
    int width = 1;
    int depth = 1;
    int turns = 0;
    int block = 0;
    // 0 at the middle of the city, 1 at its rim.
    float center = 0.f;
    bool park = false;
};

struct CityBlock
{
    int x = 0;
    int z = 0;
    int width = 1;
    int depth = 1;
    bool park = false;
    // Which of the settings' districts it belongs to, -1 for none.
    int district = -1;
};

struct CityPlan
{
    int width = 0;
    int depth = 0;
    // Row after row from z = 0.
    std::vector<CityCell> cells;
    std::vector<CityRoad> roads;
    std::vector<CityBlock> blocks;
    std::vector<CityLot> lots;
    std::uint32_t seed = 0;

    CityCell at(int x, int z) const
    {
        if (x < 0 || z < 0 || x >= width || z >= depth)
        {
            return CityCell::Empty;
        }
        return cells[static_cast<std::size_t>(z) * static_cast<std::size_t>(width) + static_cast<std::size_t>(x)];
    }
};

// Plans a city seen from above: avenues right across it, streets that cut what is between
// them into blocks (so every road leads to another: there are no dead ends), and each block
// filled with the buildings that fit, each facing the nearest road. Some blocks are parks.
// The same shapes, settings and seed give the same plan on every machine. False when the
// settings leave no room for a city (a grid under 3 cells a side).
MH_API bool planCity(const std::vector<CityBuildingShape>& shapes, const CityPlanSettings& settings, CityPlan& out);

// Which piece a cell of road is, and its quarter turns about +Y, from its links.
enum class CityRoadPiece
{
    Alone = 0, // no neighbour
    End,       // one: open towards +z before it is turned
    Straight,  // two opposite: along z before it is turned
    Corner,    // two beside each other: +z and +x before it is turned
    Tee,       // three: all but -z before it is turned
    Cross
};
MH_API CityRoadPiece cityRoadPiece(int links, int& turns);

struct CityBuildingEntry
{
    std::string prefab;
    int width = 1;
    int depth = 1;
    float weight = 1.f;
    float centerMin = 0.f;
    float centerMax = 1.f;
    bool park = false;
    // The building's height: each one is scaled in Y by a number drawn between the two.
    float heightMin = 1.f;
    float heightMax = 1.f;
    // The name of the district it belongs to; empty: it may stand in any block.
    std::string district;
};

// A district of the builder: a spot in the builder's own space, in metres from its node (the
// middle of the city), and how far it reaches (0: as far as the city goes). Each block goes
// to the nearest district that reaches it; a building with that district's name stands only
// in those blocks. The spots are drawn in the viewport with the builder selected.
struct CityDistrictEntry
{
    std::string name;
    float x = 0.f;
    float z = 0.f;
    float radius = 0.f;
};

// Builds a city out of prefabs, a whole building each, for a game seen from above.
//
// The city is a grid of cells (setGrid) of cellSize metres, centred on the builder's node
// and lying on its XZ plane. generate plans it (planCity) and sets down a prefab for each
// building, its origin in the middle of its footprint on the ground and its front (+Z)
// turned to the nearest road, and a road piece for each cell of road when road prefabs are
// given (a straight one along Z, a corner joining +Z and +X, a tee open to all but -Z, a
// cross, an end open to +Z; `road` alone is used for any piece that has none of its own).
// Without road prefabs the roads are the gaps between the buildings.
//
// The result is ordinary nodes, saved with the scene: "Building n", "Park n", "Road n".
// Where they go is what makes the builder a stamp:
//   stamp on (the default): under a node beside the builder, "<builder's node> Map". Only
//     what stands inside the builder's rectangle is removed before the new city is set
//     down; everything else under that node stays, so the builder can be moved and used
//     again to add to the map, or used again in place to redo just that part. Nodes moved
//     or changed by hand outside the rectangle are never touched.
//   stamp off: under a child of the builder called "Generated", replaced whole each time.
// With generateOnStart the game builds it when the scene starts.
class MH_API CityBuilder : public NodeObject
{
public:
    CityBuilder();

    void setSeed(std::uint32_t seed) { m_seed = seed; }
    std::uint32_t seed() const { return m_seed; }
    // A seed from the clock at every generate, instead of the one set.
    void setRandomSeed(bool random) { m_randomSeed = random; }
    bool randomSeed() const { return m_randomSeed; }
    void setCellSize(float metres);
    float cellSize() const { return m_cellSize; }
    void setGrid(int width, int depth);
    int gridWidth() const { return m_settings.width; }
    int gridDepth() const { return m_settings.depth; }
    void setAvenues(int every, int width);
    int avenueEvery() const { return m_settings.avenueEvery; }
    int avenueWidth() const { return m_settings.avenueWidth; }
    void setBlockSize(int least, int most);
    int blockMin() const { return m_settings.blockMin; }
    int blockMax() const { return m_settings.blockMax; }
    void setRingRoad(bool ring) { m_settings.ringRoad = ring; }
    bool ringRoad() const { return m_settings.ringRoad; }
    void setParkChance(float chance);
    float parkChance() const { return m_settings.parkChance; }
    void setEmptyChance(float chance);
    float emptyChance() const { return m_settings.emptyChance; }
    void setGenerateOnStart(bool generate) { m_generateOnStart = generate; }
    bool generateOnStart() const { return m_generateOnStart; }
    void setStamp(bool stamp) { m_stamp = stamp; }
    bool stamp() const { return m_stamp; }

    void setBuildings(std::vector<CityBuildingEntry> buildings);
    const std::vector<CityBuildingEntry>& buildings() const { return m_buildings; }

    // Districts: none by default. generate fails when a building names one that is not listed.
    void setDistricts(std::vector<CityDistrictEntry> districts);
    const std::vector<CityDistrictEntry>& districts() const { return m_districts; }

    // Off by default. On: each building and road piece is set down at the height of the
    // terrain under its origin (the scene's Terrain nodes; the highest when several lie
    // under it), instead of on the builder's plane. They stay upright; where there is no
    // terrain under one it stays on the plane.
    void setFollowTerrain(bool follow) { m_followTerrain = follow; }
    bool followTerrain() const { return m_followTerrain; }

    // The road pieces, each a cell; empty leaves that piece out (or uses `road`).
    void setRoad(std::string prefab) { m_road = std::move(prefab); }
    const std::string& road() const { return m_road; }
    void setRoadStraight(std::string prefab) { m_roadStraight = std::move(prefab); }
    const std::string& roadStraight() const { return m_roadStraight; }
    void setRoadCorner(std::string prefab) { m_roadCorner = std::move(prefab); }
    const std::string& roadCorner() const { return m_roadCorner; }
    void setRoadTee(std::string prefab) { m_roadTee = std::move(prefab); }
    const std::string& roadTee() const { return m_roadTee; }
    void setRoadCross(std::string prefab) { m_roadCross = std::move(prefab); }
    const std::string& roadCross() const { return m_roadCross; }
    void setRoadEnd(std::string prefab) { m_roadEnd = std::move(prefab); }
    const std::string& roadEnd() const { return m_roadEnd; }

    // Plans and builds. False with error() set when it cannot (no buildings listed, a
    // prefab that is not there). The plan stays for the editor to draw.
    bool generate(Scene& scene);
    // Removes what the builder would replace: with stamp, what stands in its rectangle
    // under the map node; without, its "Generated" child.
    void clear(Scene& scene);
    const std::string& error() const { return m_error; }
    const CityPlan& plan() const { return m_plan; }
    // How many nodes the last generate set down, and how many it removed first.
    int placedCount() const { return m_placed; }
    int removedCount() const { return m_removed; }

    // The middle of a cell's footprint in the builder's own space (its node's XZ plane).
    vector3 cellPlace(float x, float z) const;
    // The node the nodes go under, or null when there is none yet.
    Node* mapNode() const;
    // True once, when the scene starts, for a builder with generateOnStart.
    bool takeStart();

private:
    std::uint32_t pickSeed() const;
    Node* outputNode(Scene& scene, bool make);
    int clearInside(Scene& scene, Node& under);

    CityPlanSettings m_settings;
    std::uint32_t m_seed = 1;
    bool m_randomSeed = false;
    float m_cellSize = 10.f;
    bool m_generateOnStart = false;
    bool m_started = false;
    bool m_stamp = true;
    std::vector<CityBuildingEntry> m_buildings;
    std::vector<CityDistrictEntry> m_districts;
    bool m_followTerrain = false;
    std::string m_road;
    std::string m_roadStraight;
    std::string m_roadCorner;
    std::string m_roadTee;
    std::string m_roadCross;
    std::string m_roadEnd;
    CityPlan m_plan;
    std::string m_error;
    int m_placed = 0;
    int m_removed = 0;
};

// Puts what a builder made, the children of `built`, under `map`, each where it stands in
// the scene, after removing from `map` the nodes whose origin is inside the rectangle given
// in `frame`'s own space (its XZ plane, from (minX, minZ) to (maxX, maxZ)). `built` is left
// empty. Returns how many nodes were removed. It is what makes a builder a stamp: the
// DungeonBuilder uses it too.
MH_API int stampBuilt(
    Scene& scene, Node& built, Node& map, const Matrix4& frame, float minX, float minZ, float maxX, float maxZ);

// The node "<owner's name> Map" beside `owner` (under its parent, or the scene's root), made
// when `make` is set and there is none.
MH_API Node* stampMapNode(Scene& scene, const Node& owner, bool make);

} // namespace mh
