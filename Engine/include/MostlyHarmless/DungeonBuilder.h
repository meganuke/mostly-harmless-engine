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
class Tilemap;

// The four sides of a cell, seen from above. A quarter turn takes each to the next.
enum class DungeonSide
{
    North = 0, // +Z
    East = 1,  // +X
    South = 2, // -Z
    West = 3   // -X
};

// A door of a room: the cell of the room it is on, counted from the room's corner with the
// least x and z, and the side of that cell it opens on.
struct DungeonDoor
{
    int x = 0;
    int z = 0;
    DungeonSide side = DungeonSide::North;
    // Which kind of door it is: a door only joins a door of its own kind. 0 is the plain one.
    int kind = 0;
};

// A room the generator may place: how many cells it takes and where its doors are, as the
// room is authored (before any turn).
struct DungeonRoomShape
{
    int width = 1; // cells along x
    int depth = 1; // cells along z
    float weight = 1.f;
    std::vector<DungeonDoor> doors;
};

enum class DungeonRole
{
    Room,
    Start,
    End
};

// A room of a generated level.
struct DungeonRoom
{
    // Which shape, an index into the list the plan was made from.
    int shape = 0;
    // The cell of its corner with the least x and z.
    int x = 0;
    int z = 0;
    // Quarter turns about +Y, 0 to 3. width and depth are the cells it takes once turned.
    int turns = 0;
    int width = 1;
    int depth = 1;
    DungeonRole role = DungeonRole::Room;
    // Rooms to cross from the start to get here; 0 for the start.
    int steps = 0;
    // With a mission (planDungeonMission): how many keys it takes to get here. 0 without.
    int zone = 0;
    // Which floor it is on, with more than one (DungeonBuilder::setFloors). 0 the lowest.
    int floor = 0;
    // The Free model only (planFreeDungeon), which keeps to no grid: where the room's origin
    // stands, in metres in the builder's space, its turn about +Y in degrees, and half its
    // footprint along its own x and z. x, z, turns, width and depth are then not used.
    bool free = false;
    float px = 0.f;
    float pz = 0.f;
    float yaw = 0.f;
    float halfX = 0.f;
    float halfZ = 0.f;
    // The rooms its doors lead to.
    std::vector<int> links;
};

// A door that leads nowhere and has to be closed: the cell it is on and its side.
struct DungeonCap
{
    int x = 0;
    int z = 0;
    DungeonSide side = DungeonSide::North;
    int kind = 0;
    int floor = 0;
    // The Free model only: where the door is and the way out of its room, in degrees.
    bool free = false;
    float px = 0.f;
    float pz = 0.f;
    float yaw = 0.f;
};

// A door two rooms share, where room prefabs are set door to door: the two rooms, and the
// cell of room `a` the door is on with its side. Two rooms may share more than one.
struct DungeonDoorway
{
    int a = 0;
    int b = 0;
    int x = 0;
    int z = 0;
    DungeonSide side = DungeonSide::North;
    int kind = 0;
    int floor = 0;
    // The Free model only: where the door is and the way out of room `a`, in degrees.
    bool free = false;
    float px = 0.f;
    float pz = 0.f;
    float yaw = 0.f;
};

// A way between two linked rooms that is shut until the player has a key: the two rooms and
// the number of the key, 1 for the first.
struct DungeonLock
{
    int a = 0;
    int b = 0;
    int key = 1;
};

// A level as the generator decided it, before anything is built: rooms on a grid of cells,
// which lead to which, and the doors left to close. Every room can be reached from room 0.
struct DungeonPlan
{
    std::vector<DungeonRoom> rooms;
    std::vector<DungeonCap> caps;
    // The doors rooms share (the Prefabs model; a level of tiles has none).
    std::vector<DungeonDoorway> doorways;
    // The mission, when there is one: the ways that are locked, and for each key the room
    // it is in (keyRooms[0] has key 1).
    std::vector<DungeonLock> locks;
    std::vector<int> keyRooms;
    // The seed that gave this plan: the one asked for, or a later one when that failed.
    std::uint32_t seed = 0;
    // False when no attempt reached the number of rooms asked for: the plan is then the
    // largest one found.
    bool complete = false;
};

struct DungeonPlanSettings
{
    std::uint32_t seed = 1;
    int roomCount = 8;
    // How many seeds to try, one after another, until a plan has every room.
    int attempts = 20;
    // Indices into the shapes, or -1: the room the level starts in, and the room placed
    // last, as far from the start as the plan allows.
    int startShape = -1;
    int endShape = -1;
};

// Rooms set side by side on a grid, door to door: from the start, a door is picked, a room
// that has a door facing it and fits in the free cells is put there, and so on until there
// are enough. Two rooms that end up with doors face to face are joined, which makes loops.
// A door no room fits behind is left to close. The same shapes, settings and seed give the
// same plan on every machine.
MH_API bool planDungeon(
    const std::vector<DungeonRoomShape>& shapes,
    const DungeonPlanSettings& settings,
    DungeonPlan& out);

// A piece of a level made of pieces that fit: what is on each of its four sides, as it is
// authored (before any turn), in the order of DungeonSide. Two pieces may stand side by side
// when the two sides that touch have the same name. An empty name is a blank side.
// A door of a room that keeps to no grid: where it is in the room's own space (metres, the
// origin in the middle of the floor) and the way out through it, degrees about +Y from +Z.
struct DungeonFreeDoor
{
    float x = 0.f;
    float z = 0.f;
    float yaw = 0.f;
    int kind = 0;
};

// A room the Free model may place: half its footprint along x and z, and its doors.
struct DungeonFreeShape
{
    float halfX = 2.f;
    float halfZ = 2.f;
    float weight = 1.f;
    std::vector<DungeonFreeDoor> doors;
};

// Rooms set door to door with no grid under them: a room is put so one of its doors meets
// an open door of a room already there, face to face, wherever and at whatever angle that
// leaves it, if its footprint (a box) then overlaps no other room's. Doors may face any way,
// so rooms with slanted sides give levels that turn by other angles than a quarter. Doors of
// two rooms that end up face to face are joined too. The plan's rooms are `free`; the caps
// and the doorways carry where they are. settings as planDungeon. The same shapes, settings
// and seed give the same plan on every machine.
MH_API bool planFreeDungeon(
    const std::vector<DungeonFreeShape>& shapes,
    const DungeonPlanSettings& settings,
    DungeonPlan& out);

struct DungeonPiece
{
    std::string edges[4];
    // How often it is picked next to the others. 0 never.
    float weight = 1.f;
};

// True for a side one can walk through: any name but an empty one or one that starts with
// "wall" (which is there to make walls of one kind meet, not to be crossed).
MH_API bool dungeonEdgeOpen(const std::string& edge);

struct DungeonPieceSettings
{
    std::uint32_t seed = 1;
    // The grid, in cells: a piece a cell.
    int width = 12;
    int height = 12;
    // The least cells one can walk to that a level should have. A level with fewer is built
    // all the same (the plan's complete is false).
    int roomCount = 8;
    // How many seeds to try, one after another: a try that runs into a cell no piece fits is
    // given up, and one with too few cells to walk gives way to the next.
    int attempts = 20;
    // What the sides on the rim of the grid must be: blank by default, so the level is closed.
    std::string border;
    // How often a cell is left with no piece at all (blank on its four sides), next to the
    // pieces' weights. 0 never: every cell then has a piece.
    float emptyWeight = 1.f;
    // Indices into the pieces, or -1: the piece the level starts on and the one it ends on,
    // where the level has them.
    int startPiece = -1;
    int endPiece = -1;
};

// What a cell of such a level holds: the piece (-1 for none), its quarter turns, and the room
// of the plan it is (-1 for a cell one cannot walk to: a wall, or a pocket shut off).
struct DungeonPieceCell
{
    int piece = -1;
    int turns = 0;
    int room = -1;
};

// A level of pieces: `width` by `height` cells, row after row from z = 0.
struct DungeonPieces
{
    int width = 0;
    int height = 0;
    std::vector<DungeonPieceCell> cells;
};

// Wave function collapse over pieces with their sides: every cell starts able to be any piece
// at any turn; the cell with the fewest left is given one of them, by weight, and its
// neighbours lose the ones that no longer fit beside it, and theirs in turn, until every cell
// has one. The rooms of the plan are the cells one can walk to from the start through open
// sides, the largest such group of the level: one room a cell, linked through its open
// sides, each of which is also a doorway of the plan. The start is a cell at one end of that
// group (or a start piece), the end the cell most cells away (or the farthest end piece).
// False when no try came to a level with a cell to walk on. The same pieces, settings and
// seed give the same level on every machine.
MH_API bool planPieceDungeon(
    const std::vector<DungeonPiece>& pieces,
    const DungeonPieceSettings& settings,
    DungeonPlan& plan,
    DungeonPieces& out);

struct DungeonTiles;

struct DungeonLearnSettings
{
    std::uint32_t seed = 1;
    // The grid to fill, in tiles.
    int width = 48;
    int height = 32;
    // How many chambers to find, at most: the plan's rooms, as in a cave.
    int roomCount = 8;
    // How many seeds to try, one after another: a try that runs into a tile nothing fits is
    // given up.
    int attempts = 20;
    // The tiles of the sheet one can walk on. The rest that are not empty are walls. A cell
    // whose tile is laid another way (Tilemap::kFlipX and the others) counts as its tile,
    // and so does a number listed here with those bits.
    std::vector<int> walkable;
};

// Wave function collapse learned from an example: `sample` is a painted tilemap, `sampleWidth`
// by `sampleHeight` indices into its sheet (-1 for an empty tile), row after row from y = 0,
// three tiles a side at least. Every block of three by three tiles of the example is a
// pattern, and the level is made of those patterns laid one tile apart, each agreeing with
// its neighbours on the tiles they share: so every three by three of the level is one the
// example has, which is what keeps its walls closed and its corridors as wide as painted. A
// pattern is as likely as it is common in the example, and the ones against each side of the
// example are the ones allowed against that side of the level. `cells` is the level, in
// the example's indices. `tiles` says of each what it is (floor where it is walkable, a wall
// where it is another tile, empty where it is none), and the plan's rooms are the chambers of
// the largest piece of floor, as in planCaveDungeon; floor shut off from it is drawn and is
// in no room. False when the example is empty, or no try came to a level with floor in it.
MH_API bool planLearnedDungeon(
    const std::vector<int>& sample,
    int sampleWidth,
    int sampleHeight,
    const DungeonLearnSettings& settings,
    DungeonPlan& plan,
    DungeonTiles& tiles,
    std::vector<int>& cells);

// A mission over a plan, of any model: keys to find and ways they open, in an order that can
// always be followed, with the end room behind the last. The rooms are cut into zones by how
// far they are from the start: zone 0 round the start, then one zone a key, and the end room
// in the last. Every link between rooms of two zones is locked by the key of the farther one
// (DungeonPlan::locks), whatever loops the level has, so no way round is left open. Key n is
// in a room of zone n - 1, which the keys before it reach: of those rooms, one far from the
// ways it opens, a dead end if there is one, and not the start room if another will do.
// `locks` is how many keys; a level takes no more than its farthest room is rooms away from
// the start. 0 clears the mission. The same plan, count and seed give the same mission.
MH_API void planDungeonMission(DungeonPlan& plan, int locks, std::uint32_t seed);

// What a tile of a level drawn onto a grid is.
enum class DungeonTile : std::uint8_t
{
    Empty,
    Floor,
    Wall
};

// Where a corridor of a level of tiles meets a room: the corridor tile just outside the room,
// in the middle of the corridor, the way the corridor runs there (along x, or along y) and
// how many tiles wide it is. The door is the strip of `width` tiles across the corridor,
// from the tile `width / 2` before (x, y).
struct DungeonTileDoor
{
    int x = 0;
    int y = 0;
    bool alongX = false;
    int width = 1;
};

// A level as tiles: `width` by `height` of them, row after row from y = 0.
struct DungeonTiles
{
    int width = 0;
    int height = 0;
    std::vector<DungeonTile> cells;
    // planTileDungeon only: a cave has none.
    std::vector<DungeonTileDoor> doors;

    // Empty outside the grid.
    DungeonTile at(int x, int y) const
    {
        return x >= 0 && y >= 0 && x < width && y < height
                   ? cells[static_cast<std::size_t>(y) * static_cast<std::size_t>(width) + static_cast<std::size_t>(x)]
                   : DungeonTile::Empty;
    }
};

struct DungeonTileSettings
{
    std::uint32_t seed = 1;
    // The grid, in tiles. Its outer ring is never floor, so the level is closed all round.
    int width = 48;
    int height = 32;
    int roomCount = 8;
    // The least and the most tiles a room is wide and deep, walls not counted.
    int roomMin = 4;
    int roomMax = 9;
    // Tiles a corridor is wide.
    int corridorWidth = 1;
    // 0 to 1: how likely a room gets a corridor more than it needs, to its nearest room it
    // is not joined to. 0 leaves one way between any two rooms.
    float loops = 0.15f;
    // How many seeds to try, one after another, until every room has a place.
    int attempts = 20;
};

// Rooms and corridors drawn by the algorithm: rectangles thrown onto the grid where they do
// not touch, joined by corridors with one bend so that every room is reached (the shortest
// set of joins, plus a few more for loops), and a wall on every empty tile beside a floor.
// The plan's rooms are in tiles (x and z are the tile of a room's corner, z counted along
// the grid's y); its links are the rooms a corridor leads to. The same settings and seed
// give the same level on every machine.
MH_API bool planTileDungeon(const DungeonTileSettings& settings, DungeonPlan& plan, DungeonTiles& tiles);

struct DungeonCaveSettings
{
    std::uint32_t seed = 1;
    // The grid, in tiles. Its outer ring is never floor, so the cave is closed all round.
    int width = 48;
    int height = 32;
    // How many chambers to find, at most: the widest open places, which are the plan's rooms.
    int roomCount = 8;
    // 0.3 to 0.6: how much of the grid starts as rock. More gives narrow, winding caves;
    // less gives wide halls.
    float fill = 0.45f;
    // 0 to 8: how many times the rock is smoothed. None leaves noise; four or five leave
    // round walls.
    int smooth = 4;
    // Tiles a tunnel is wide: the ones dug to join the parts of the cave that came out apart.
    int tunnelWidth = 1;
    // How many seeds to try, one after another, until the cave has every chamber.
    int attempts = 20;
};

// A cave: the grid is filled with rock at random and smoothed (a tile turns to rock with
// five or more of its eight neighbours rock, and stays rock with four), the parts that came
// out apart are joined by tunnels (those under nine tiles are filled in), and a wall goes on
// every empty tile beside a floor. A cave has no rooms, so the plan's rooms are its chambers:
// the widest open places, each the largest square of floor round its middle (x, z, width and
// depth, in tiles, as in planTileDungeon), far enough apart not to overlap. Every floor tile
// belongs to the chamber it is nearest by walking, and two chambers are linked when their
// tiles touch. The start is a chamber at one end of the cave and the end the one most
// chambers away. The same settings and seed give the same cave on every machine.
MH_API bool planCaveDungeon(const DungeonCaveSettings& settings, DungeonPlan& plan, DungeonTiles& tiles);

// Which rooms a spawn rule puts its prefab in.
enum class DungeonSpawnWhere
{
    Any,
    // The start room only, or the end room only.
    Start,
    End,
    // Every room but the start and the end.
    Between,
    // Every room but the start.
    NotStart
};

// What to put in a level once it is planned, and where: enemies, loot, props. A rule takes
// some of the level's spawn points (DungeonPoint) and puts its prefab on each.
struct DungeonSpawnRule
{
    std::string prefab;
    // The points it may take: those whose name starts with this. Empty takes any.
    std::string point = "Spawn";
    DungeonSpawnWhere where = DungeonSpawnWhere::Any;
    // Rooms from the start a room must be, at least and at most. -1: no limit.
    int minSteps = 0;
    int maxSteps = -1;
    // 0 to 1: how likely a point it may take gets the prefab, in a room beside the start.
    float chance = 1.f;
    // The same in the room farthest from the start, with every room between the two in
    // proportion to its steps. Below 0: the same chance everywhere.
    float chanceFar = -1.f;
    // Next to the other rules that may take the same point. 0 never.
    float weight = 1.f;
    // The most in the whole level, and in one room. 0: no limit. A group counts as one.
    int maxCount = 0;
    int perRoom = 0;
    // The zones of a mission a room must be in, at least and at most. -1: no limit.
    int minZone = 0;
    int maxZone = -1;
    // A group: a point it takes gets from countMin to countMax of the prefab, in a ring
    // `spread` metres round the point (one stays on the point itself).
    int countMin = 1;
    int countMax = 1;
    float spread = 1.f;
    // Metres to keep from the others of the same rule. 0: none.
    float apart = 0.f;
    // What each one costs of its room's budget (DungeonPopulateOptions). 0: free, and the
    // rule goes by its chance alone.
    float cost = 0.f;
};

// The rest of what populateDungeon is told.
struct DungeonPopulateOptions
{
    // What a room has to spend on the rules that have a cost, in a room beside the start;
    // a rule takes no point of a room that cannot pay for one more. 0 or less: no budget,
    // and costs are not looked at.
    float budget = 0.f;
    // The same in the room farthest from the start, with every room between the two in
    // proportion to its steps. Below 0: the same budget everywhere.
    float budgetFar = -1.f;
    // Points that hold something already (indices into the points): no rule takes them.
    std::vector<int> taken;
};

// A place of a level where something may be put: which room it is in, its name (the name of
// the marker node in the room prefab; empty in a level of tiles), where it is in the
// builder's own space (the tilemap node's, in a level of tiles) and the way it faces, in
// degrees about +Y.
struct DungeonPoint
{
    int room = 0;
    std::string name;
    vector3 position;
    float yaw = 0.f;
};

// What a rule was given: indices into the rules and into the points, and how many of the
// prefab (more than one for a group).
struct DungeonSpawn
{
    int rule = 0;
    int point = 0;
    int count = 1;
};

// Shares the points out among the rules. The points are gone through in a random order, so
// a rule with a limit does not always land in the first rooms; each point goes to one of
// the rules that may take it (its name, the room's role and steps, the limits not yet
// reached), picked by weight, and then gets the prefab or stays empty by that rule's
// chance. A point holds one thing at most. The same plan, points, rules and seed give the
// same answer on every machine.
MH_API void populateDungeon(
    const DungeonPlan& plan,
    const std::vector<DungeonPoint>& points,
    const std::vector<DungeonSpawnRule>& rules,
    std::uint32_t seed,
    std::vector<DungeonSpawn>& out,
    const DungeonPopulateOptions& options = DungeonPopulateOptions{});

// The way a builder makes its level.
enum class DungeonModel
{
    // Rooms the user made as prefabs, set door to door.
    Prefabs,
    // Rooms and corridors drawn onto a Tilemap.
    Tiles,
    // A cave grown onto a Tilemap.
    Caves,
    // Pieces a cell each, set where their sides fit (wave function collapse).
    Pieces,
    // Tiles set as a painted example has them (wave function collapse), onto a Tilemap.
    Learned,
    // Room prefabs set door to door on no grid, at any angle their doors give.
    Free
};

// A room prefab the builder may place, as the scene file lists it.
struct DungeonRoomEntry
{
    std::string prefab;
    // Cells the room takes, along x and z. The prefab's origin is the middle of them, on
    // the floor.
    int width = 1;
    int depth = 1;
    // How often it is picked next to the others. 0 never.
    float weight = 1.f;
};

// A key of a level's mission and what it opens, as the scene file lists them: the first
// entry is key 1.
struct DungeonLockEntry
{
    // The prefab of the key, put in the room the mission picked as a node "Key n".
    std::string key;
    // The prefab that shuts a way this key opens, put on every door between the two zones as
    // a node "Lock n m" (like the door cap: its origin in the middle of the opening, on the
    // floor, its +Z out of the room). Empty puts nothing. With room prefabs and pieces it goes
    // on the doors between two zones; with the Tiles model, on every corridor door of the
    // rooms of the key's zone (a corridor may fork, so a way between two rooms cannot be shut
    // at one door: the rooms are). A cave and a learned level have no doors.
    std::string door;
    // The spawn point of its room the key goes on: one whose name starts with this, or any
    // point of the room when there is none, or the middle of the room when it has no points.
    std::string point = "Spawn Key";
};

// Builds a level, by the model chosen (setModel). Every model gives the same plan: rooms,
// which lead to which, how far each is from the start, which is the start and the end.
//
// Prefabs: the rooms are prefabs the user made, each a whole number
// of cells wide and deep with its origin in the middle of its floor. A door is a node
// inside the prefab whose name starts with the door prefix ("Door"), placed on the edge of
// the room where the opening is: the builder reads which cell and side from where it is.
//
// generate plans the level (planDungeon) and puts the rooms under a child node called
// "Generated", which it replaces every time. Each room is a prefab instance, turned by
// quarter turns; a door that leads nowhere gets the cap prefab, a piece of wall, if one is
// set. In the editor the result is ordinary nodes that are saved with the scene; with
// generateOnStart the game builds it again when the scene starts, with a new seed each
// time if randomSeed is set.
//
// Tiles: rooms and corridors drawn by the algorithm (planTileDungeon) onto a Tilemap, which
// is the one on the builder's node or on a child of it; without one, a child called "Tiles"
// is made. The map takes the grid's size, floor tiles and wall tiles get the two tile
// indices set here, and the rest is left empty. The tilemap lies on its node's XY plane, so
// this is the model for 2D; a room's cell is a tile, and the tile size is the Tilemap's.
// With wallColliders, the walls get static box colliders under a "Generated" child of the
// tilemap's node, as few as cover them. The builder draws 4096 tiles at most, which is the
// largest grid (64 x 64, 128 x 32...).
//
// Caves: a cave grown by the algorithm (planCaveDungeon) onto a Tilemap, with everything the
// Tiles model says of the map, the tile indices, the wall colliders and the grid. The rooms
// of the plan are the cave's chambers; roomCount is how many to find, caveFill and caveSmooth
// shape the rock, and corridorWidth is how wide the tunnels that join its parts are.
//
// Learned: the level is drawn onto a Tilemap, like Tiles, with the tiles of an example the
// user painted: another Tilemap, on a child of the builder's node called by sampleName
// ("Sample"), with the same sheet. planLearnedDungeon learns from it which tile may stand
// beside which. walkableTiles are the sheet indices one can walk on (floorTile when the list
// is empty); the rest are walls, which get the wall colliders. The plan's rooms are chambers,
// as in a cave. The example is a node of the scene like any other: turn it off (its node's
// active flag) so the game does not draw it.
//
// Pieces: the prefabs of the list (setRooms) are pieces a cell each, and the level is a grid
// of them (setPieceGrid) filled where their sides fit (planPieceDungeon). A side is named by
// a node inside the prefab whose name starts with the edge prefix ("Edge"), placed towards
// that side: "Edge road", "Edge wall brick". A side with no such node is blank. A cell one
// can walk to is a room of the plan ("Room n"), the rest are "Piece n"; roomCount is the
// least rooms wanted. Doorways, the mission's locks and spawn points work as with room
// prefabs: a spawn point is a node inside a piece.
//
// Free: room prefabs set door to door like Prefabs, but on no grid (planFreeDungeon). A room's
// width and depth, in cells, are only its footprint, a box round its origin that no other
// room may overlap. A door is a node whose name starts with the door prefix, anywhere on the
// room's outline, with its +Z out of the room; a door node that is not turned that way is
// taken to open straight out of the side of the footprint it is nearest. Door caps,
// doorways, the mission's locks and spawn points work as with Prefabs. Floors and shared
// walls, which need the grid, do not apply.
//
// The mission, with any model: setLocks lists keys, and generate then cuts the plan into
// zones (planDungeonMission), puts each key in its room and, with room prefabs, a locked door
// on every door between two zones. What a key or a locked door does is the game's: they are
// prefabs, told apart by the number in their node's name ("Key 2" opens every "Lock 2 ...").
// The Tiles model locks rooms and not ways: every corridor door of a room of zone n is a
// "Lock n m" (in place of the corridor door prefab), so no room of the zone is entered
// without key n. A cave or a learned level has no doors to lock: it gets the zones and the
// keys, and its spawn rules can ask for a zone.
//
// More than one floor, with room prefabs (setFloors): each floor is planned on its own and
// set floorHeight above the one before, its start room right over the end room of the floor
// below. The two are linked in the plan, and the stairs prefab, if set, is put in the middle
// of the lower one as a node "Stairs n": a staircase, a lift, a ladder, with the two rooms
// made to let it through. The level's start is the lowest floor's and its end the highest's.
//
// Walls two rooms would both put on the cells' edge they share (setShareWalls), with room
// prefabs and pieces: a node inside a prefab whose name starts with the wall prefix ("Wall")
// is a wall on the edge of the cell it is nearest to, and where two rooms have one on the
// same edge, only the first room's is kept.
//
// Populating, with any model: after the rooms are built, the spawn rules (setSpawns) put
// prefabs on the level's spawn points (populateDungeon), each a node "Spawn n <prefab>"
// under "Generated". With room prefabs, a point is a node inside a room prefab, named as a rule
// asks ("Spawn Enemy", "Spawn Chest"...): the prefab goes where it is, facing its +Z. With
// tiles or caves there is nothing to mark, so every room gets points of its own, one for every
// `spawnEvery` tiles of its floor, on tiles picked at random (never the middle one, where a
// game puts the player or the way out), and the rules' point names are not looked at.
class MH_API DungeonBuilder : public NodeObject
{
public:
    DungeonBuilder();

    void setModel(DungeonModel model) { m_model = model; }
    DungeonModel model() const { return m_model; }
    // True for the models that draw onto a Tilemap (Tiles and Caves).
    bool onTilemap() const
    {
        return m_model == DungeonModel::Tiles || m_model == DungeonModel::Caves || m_model == DungeonModel::Learned;
    }

    void setSeed(std::uint32_t seed) { m_seed = seed; }
    std::uint32_t seed() const { return m_seed; }
    // A seed from the clock at every generate, instead of the one set.
    void setRandomSeed(bool random) { m_randomSeed = random; }
    bool randomSeed() const { return m_randomSeed; }
    // The side of a cell, in metres.
    void setCellSize(float metres);
    float cellSize() const { return m_cellSize; }
    void setRoomCount(int count);
    int roomCount() const { return m_roomCount; }
    void setAttempts(int attempts);
    int attempts() const { return m_attempts; }
    void setGenerateOnStart(bool generate) { m_generateOnStart = generate; }
    bool generateOnStart() const { return m_generateOnStart; }
    // The builder as a stamp, for making a map by hand in the editor (off by default). With
    // it, what generate builds does not stay under the builder's "Generated" child: it is
    // moved, as it stands, under a node beside the builder, "<builder's node> Map", after
    // removing from that node only what stood in the rectangle the new level takes.
    // Everything else there stays, so the builder can be moved and used again to add to the
    // map, and what was changed by hand elsewhere is never touched. The models that make
    // nodes only (Prefabs, Pieces, Free): a level on a Tilemap stays on its Tilemap. What
    // asks the builder for its rooms afterwards (roomNode, the spawns' nodes) finds none
    // under it: a stamp is for building the map, not for a level the game reads the plan of.
    void setStamp(bool stamp) { m_stamp = stamp; }
    bool stamp() const { return m_stamp; }

    void setRooms(std::vector<DungeonRoomEntry> rooms);
    const std::vector<DungeonRoomEntry>& rooms() const { return m_rooms; }
    // Prefab ids of the list above, or empty: the room to start in and the room to end in.
    void setStartRoom(std::string prefab) { m_startRoom = std::move(prefab); }
    const std::string& startRoom() const { return m_startRoom; }
    void setEndRoom(std::string prefab) { m_endRoom = std::move(prefab); }
    const std::string& endRoom() const { return m_endRoom; }
    // The prefab that closes a door: its origin goes in the middle of the opening, on the
    // floor, and its +Z points out of the room. Empty leaves the doors open.
    void setDoorCap(std::string prefab) { m_doorCap = std::move(prefab); }
    const std::string& doorCap() const { return m_doorCap; }
    // What the name of a door node starts with. "Door" by default. A kind may follow it in
    // square brackets ("Door[wide] N", "Door[secret]"): a door only joins a door of the same
    // kind, and one with no brackets only another with none.
    void setDoorPrefix(std::string prefix);
    const std::string& doorPrefix() const { return m_doorPrefix; }
    // Floors one above another (1 to 16), how far apart, and the prefab put where one leads
    // to the next. Room prefabs only.
    void setFloors(int floors);
    int floors() const { return m_floors; }
    void setFloorHeight(float metres);
    float floorHeight() const { return m_floorHeight; }
    void setStairs(std::string prefab) { m_stairs = std::move(prefab); }
    const std::string& stairs() const { return m_stairs; }
    // A level of tiles, a cave or a learned level laid on the floor of a 3D world: the
    // Tilemap is not drawn (no tile is set on it); it only gives the level its place and its
    // tile size, and the builder turns the "Tiles" child it makes so the map's plane is the
    // floor (its x is the world's x, its y the world's z). Each floor tile gets the floor
    // prefab and each wall tile the wall prefab, standing upright, as nodes "Tile n" under
    // "Generated"; the wall colliders rise from the floor by the wall thickness; keys, locks,
    // corridor doors and spawns stand upright too. The grid may then be as large as 256 a
    // side, not held to the 4096 tiles the builder draws. Thousands of tiles are thousands of
    // nodes: set instanced, and a tile prefab that is only meshes (no collider, no light,
    // nothing but what is drawn; the walls have their own colliders) makes no node a tile at
    // all: each of its meshes is one "Instances" node with a copy for every tile. A tile
    // prefab with anything else in it is still a node a tile, its repeated meshes drawn as
    // copies afterwards.
    void setTiles3d(bool flat) { m_tiles3d = flat; }
    bool tiles3d() const { return m_tiles3d; }
    void setFloorPrefab(std::string prefab) { m_floorPrefab = std::move(prefab); }
    const std::string& floorPrefab() const { return m_floorPrefab; }
    void setWallPrefab(std::string prefab) { m_wallPrefab = std::move(prefab); }
    const std::string& wallPrefab() const { return m_wallPrefab; }
    // Draws what the level repeats as copies (MeshInstances): after a level of room prefabs
    // or pieces is built, every mesh that two or more of its nodes draw with the same
    // materials is taken off those nodes and drawn once, as copies, by a node "Instances
    // <mesh>" under "Generated". The nodes stay, with their colliders and their children.
    // A mesh with a skin, a blended material, a material of its own or an effect (outline,
    // dissolve, highlight, ghost, decal, water) is left as it is. The copies are not culled
    // one by one and have no level of detail, which is what MeshInstances gives up.
    void setInstanced(bool instanced) { m_instanced = instanced; }
    bool instanced() const { return m_instanced; }
    // How many meshes the last generate turned into copies.
    int instancedCount() const { return m_instancedCount; }
    // Keeps one wall where two rooms have one on the same edge, and what names a wall.
    void setShareWalls(bool share) { m_shareWalls = share; }
    bool shareWalls() const { return m_shareWalls; }
    void setWallPrefix(std::string prefix);
    const std::string& wallPrefix() const { return m_wallPrefix; }
    // The prefab put on every door two rooms share that the mission did not lock: an arch, a
    // frame, a door that opens. Placed like the door cap. Empty puts nothing.
    void setDoorway(std::string prefab) { m_doorway = std::move(prefab); }
    const std::string& doorway() const { return m_doorway; }
    // The kinds of door the room prefabs of the last generate had, in the order they were
    // met: kind n of the plan is doorKinds()[n - 1]. For a door of a kind, the door cap, the
    // doorway and a lock's door are first looked for as "<prefab> <kind>" ("Arch wide"), and
    // the plain prefab is used when there is no such one.
    const std::vector<std::string>& doorKinds() const { return m_doorKinds; }

    // The Learned model: the name of the child node with the example Tilemap, and the sheet
    // indices one can walk on.
    void setSampleName(std::string name);
    const std::string& sampleName() const { return m_sampleName; }
    void setWalkableTiles(std::vector<int> tiles);
    const std::vector<int>& walkableTiles() const { return m_walkable; }
    // The example Tilemap, or null when the builder's node has no such child.
    Tilemap* sampleTilemap() const;

    // The Pieces model. The grid in cells, each side 2 to 64.
    void setPieceGrid(int width, int height);
    int pieceWidth() const { return m_pieceWidth; }
    int pieceHeight() const { return m_pieceHeight; }
    // What the name of a node that names a side starts with. "Edge" by default.
    void setEdgePrefix(std::string prefix);
    const std::string& edgePrefix() const { return m_edgePrefix; }
    // What the sides on the rim of the grid must be. Empty (blank) by default.
    void setBorderEdge(std::string edge) { m_borderEdge = std::move(edge); }
    const std::string& borderEdge() const { return m_borderEdge; }
    // How often a cell is left with no piece, next to the pieces' weights. 0 never.
    void setEmptyWeight(float weight);
    float emptyWeight() const { return m_emptyWeight; }
    // The cells of the last generate. Empty after a scene is loaded.
    const DungeonPieces& pieces() const { return m_pieces; }

    // The Tiles model. The grid in tiles: each side 8 to 256, and no more than 4096 in all
    // (the height gives way).
    void setGridSize(int width, int height);
    int gridWidth() const { return m_gridWidth; }
    int gridHeight() const { return m_gridHeight; }
    // The least and the most tiles a room is wide and deep.
    void setRoomSize(int least, int most);
    int roomMin() const { return m_roomMin; }
    int roomMax() const { return m_roomMax; }
    void setCorridorWidth(int tiles);
    int corridorWidth() const { return m_corridorWidth; }
    void setLoops(float chance);
    float loops() const { return m_loops; }
    // The Caves model: how much of the grid starts as rock (0.3 to 0.6) and how many times
    // it is smoothed (0 to 8).
    void setCaveFill(float fill);
    float caveFill() const { return m_caveFill; }
    void setCaveSmooth(int passes);
    int caveSmooth() const { return m_caveSmooth; }
    // Indices into the Tilemap's sheet. -1 leaves that kind of tile empty.
    void setFloorTile(int tile) { m_floorTile = tile < -1 ? -1 : tile; }
    int floorTile() const { return m_floorTile; }
    void setWallTile(int tile) { m_wallTile = tile < -1 ? -1 : tile; }
    int wallTile() const { return m_wallTile; }
    // Walls picked by their neighbours: a wall tile is drawn with wallTile plus a number from
    // 0 to 15, the sum of 1 if the tile above it (+y) is a wall too, 2 for the one to its
    // right (+x), 4 for the one below and 8 for the one to its left. The sheet then has the
    // sixteen wall tiles one after another from wallTile.
    void setWallAuto(bool automatic) { m_wallAuto = automatic; }
    bool wallAuto() const { return m_wallAuto; }
    // The Tiles model: the tile drawn where a corridor meets a room, across the corridor.
    // -1 draws the floor there, as everywhere else.
    void setDoorTile(int tile) { m_doorTile = tile < -1 ? -1 : tile; }
    int doorTile() const { return m_doorTile; }
    // The Tiles model: the prefab put where a corridor meets a room, as a node "Door n" under
    // "Generated": its origin in the middle of the corridor, made to shut a corridor that
    // runs along the tilemap's y (it is turned a quarter about z where one runs along x).
    void setCorridorDoor(std::string prefab) { m_corridorDoor = std::move(prefab); }
    const std::string& corridorDoor() const { return m_corridorDoor; }
    void setWallColliders(bool colliders) { m_wallColliders = colliders; }
    bool wallColliders() const { return m_wallColliders; }
    // How thick the wall colliders are across the tilemap's plane, in metres.
    void setWallThickness(float metres);
    float wallThickness() const { return m_wallThickness; }
    // The tiles of the last generate. Empty after a scene is loaded: the Tilemap has them.
    const DungeonTiles& tiles() const { return m_tiles; }
    // The Tilemap the Tiles model draws on, or null when there is none yet.
    Tilemap* tilemap() const;

    // What to put in the level after it is built.
    void setSpawns(std::vector<DungeonSpawnRule> rules);
    const std::vector<DungeonSpawnRule>& spawns() const { return m_spawns; }
    // The Tiles model: a spawn point for every so many tiles of a room's floor.
    void setSpawnEvery(int tiles);
    int spawnEvery() const { return m_spawnEvery; }
    // What each room has to spend on the spawn rules that have a cost, beside the start and
    // in the farthest room (below 0: the same everywhere). 0: no budget.
    void setSpawnBudget(float near, float far);
    float spawnBudget() const { return m_spawnBudget; }
    float spawnBudgetFar() const { return m_spawnBudgetFar; }
    // The keys of the mission and what they open. Empty: no mission.
    void setLocks(std::vector<DungeonLockEntry> locks);
    const std::vector<DungeonLockEntry>& locks() const { return m_locks; }
    // The points of the last generate and what was put on them. Empty after a scene is
    // loaded: what was put is nodes of the scene by then.
    const std::vector<DungeonPoint>& points() const { return m_points; }
    const std::vector<DungeonSpawn>& spawned() const { return m_spawned; }

    // Plans and builds. False, with error() saying why, when nothing could be built; a
    // plan with fewer rooms than asked is built and answers true (plan().complete is
    // false). The scene's Navigation, if it has one, is asked to bake again.
    bool generate(Scene& scene);
    // Removes what was built and forgets the plan.
    void clear(Scene& scene);
    const std::string& error() const { return m_error; }

    // The last plan: built by generate, or read from the scene file.
    const DungeonPlan& plan() const { return m_plan; }
    void setPlan(DungeonPlan plan) { m_plan = std::move(plan); }
    // The node of a room of the plan, or null.
    Node* roomNode(int room) const;
    // The room a point in the world is in, or -1.
    int roomAt(const vector3& world) const;
    // The middle of a room's floor, in the world.
    vector3 roomCenter(int room) const;

    // True once after a scene starts when generateOnStart is set (Scene::update asks).
    bool takeStart();

private:
    Node* container() const;
    bool generatePrefabs(Scene& scene);
    bool generateTiles(Scene& scene);
    bool generatePieces(Scene& scene);
    bool generateFree(Scene& scene);
    // Where a room's prefab stands, in the space of the "Generated" node.
    Matrix4 roomPlace(const DungeonRoom& room) const;
    std::uint32_t pickSeed() const;
    void populate(Scene& scene, Node* parent);
    void placeLocks(Scene& scene);
    void placeTileLocks(Scene& scene);
    void removeDoubleWalls(Scene& scene, Node* built);
    void instanceRepeats(Scene& scene, Node* built);
    void standUp(Node& made, float yawDegrees) const;
    bool tileCopies(Scene& scene, Node* built, const std::string& prefab, const std::vector<Matrix4>& places);

    std::vector<DungeonSpawnRule> m_spawns;
    int m_spawnEvery = 12;
    float m_spawnBudget = 0.f;
    float m_spawnBudgetFar = -1.f;
    std::vector<DungeonLockEntry> m_locks;
    std::vector<DungeonPoint> m_points;
    std::vector<DungeonSpawn> m_spawned;

    DungeonModel m_model = DungeonModel::Prefabs;
    int m_gridWidth = 48;
    int m_gridHeight = 32;
    int m_roomMin = 4;
    int m_roomMax = 9;
    int m_corridorWidth = 1;
    float m_loops = 0.15f;
    float m_caveFill = 0.45f;
    int m_caveSmooth = 4;
    int m_floorTile = 0;
    int m_wallTile = 1;
    bool m_wallColliders = true;
    bool m_wallAuto = false;
    int m_doorTile = -1;
    std::string m_corridorDoor;
    float m_wallThickness = 1.f;
    DungeonTiles m_tiles;
    int m_pieceWidth = 12;
    int m_pieceHeight = 12;
    std::string m_edgePrefix = "Edge";
    std::string m_borderEdge;
    float m_emptyWeight = 1.f;
    DungeonPieces m_pieces;
    std::string m_sampleName = "Sample";
    std::vector<int> m_walkable;

    std::uint32_t m_seed = 1;
    bool m_randomSeed = false;
    float m_cellSize = 4.f;
    int m_roomCount = 8;
    int m_attempts = 20;
    bool m_generateOnStart = false;
    bool m_stamp = false;
    std::vector<DungeonRoomEntry> m_rooms;
    std::string m_startRoom;
    std::string m_endRoom;
    std::string m_doorCap;
    std::string m_doorway;
    std::vector<std::string> m_doorKinds;
    std::string m_doorPrefix = "Door";
    int m_floors = 1;
    float m_floorHeight = 4.f;
    std::string m_stairs;
    bool m_shareWalls = false;
    bool m_instanced = false;
    bool m_tiles3d = false;
    std::string m_floorPrefab;
    std::string m_wallPrefab;
    int m_instancedCount = 0;
    std::string m_wallPrefix = "Wall";

    DungeonPlan m_plan;
    std::string m_error;
    bool m_started = false;
};

} // namespace mh
