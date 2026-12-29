// Rubble (Rubble.h): what the programs that move it share.

// One piece. 96 bytes.
struct RubblePiece
{
    // xyz: where its middle is, in the world. w: 0 no piece, 1 moving, 2 at rest.
    vec4 position;
    // How it is turned, a quaternion.
    vec4 rotation;
    // xyz: metres a second. w: the radius it meets the ground with.
    vec4 velocity;
    // xyz: radians a second about each axis. w: seconds since it broke off.
    vec4 spin;
    // xyz: the middle of its shape in its mesh. w: how many times the mesh's size it is.
    vec4 centre;
    // x: what it holds, cubic metres. y: what it added to the heap of its cell when it came
    // to rest, in counts. z: the height of the floor it lies on, when w is 1; w is 0 for a
    // piece that lies on the ground or does not lie.
    vec4 extra;
};

layout(set = 0, binding = 0) uniform Params
{
    // RenderSystem::instanceViewProjection.
    mat4 viewProj;
    // x: seconds of this step. y: gravity, down negative. z: how much of its speed a
    // bounce keeps. w: how much of its speed along the ground a touch takes.
    vec4 step;
    // x: how many pieces there is room for. y: how many are new this frame. z: the speed
    // under which a piece on the ground comes to rest. w: how long a piece may move.
    vec4 counts;
    // xyz: the low corner of the map of the ground. w: metres a cell.
    vec4 mapLow;
    // x, y: the map's cells across and deep. z: metres a count of the heap. w: where the
    // pass of rubble_spawn begins in the list of new pieces.
    vec4 mapSize;
    // x: how many floor heights a cell has (Rubble::setFloors), 0 when there are no floors.
    // y: 1 when the floors changed since the last step. zw: unused.
    vec4 floors;
} uRubble;
