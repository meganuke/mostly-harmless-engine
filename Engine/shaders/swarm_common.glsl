// What the programs of a Swarm share (Swarm.h): the parameter block, an agent, and where
// an agent falls in the neighbour table. Each program declares the buffers it uses itself:
// a backend's bind group holds only what a program reads or writes.

layout(set = 0, binding = 0) uniform SwarmParams
{
    mat4 viewProj;
    // xyz: the lowest corner of the box, in the world. w: the side of a cell of the map.
    vec4 boxMin;
    // xyz: the highest corner. w: the side of a cell of the neighbour table.
    vec4 boxMax;
    // x, y: cells of the map along X and Z. z: the neighbour table's size minus one (a power
    // of two). w: how many agents the buffers hold.
    ivec4 sizes;
    // x: seconds of a step. y: gravity (negative). z: the tallest step an agent walks up.
    // w: how fast it climbs over the agents in its way.
    vec4 step;
    // x: acceleration. y: how fast it turns, radians a second. z: how many movers.
    // w: how much of an overlap a step undoes.
    vec4 tune;
    // x: seconds a dead agent lies before its slot is free. y: how many shapes of the
    // round. z: how many zones. w: cells a side of the density map.
    vec4 game;
    // xyz: the eye.
    vec4 camera;
    // x: beyond this far it is not drawn. y: the size the model is drawn at. z: how much
    // the agents differ in size. w: the model's own turn, radians.
    vec4 draw;
    // The bins the agents of one model are drawn from (swarm_draw.comp). x: walk poses.
    // y: death poses. z: records in a bin (the last holds all the model's). w: 1 when a
    // dead agent is laid down by its matrix, there being no death clip.
    ivec4 bins;
    // x: seconds of the death clip. y: how many agents a model can have, its share of
    // those the swarm holds. z: how many models the agents are drawn as.
    vec4 anim;
    // The levels of detail an agent is drawn in, by how far it is from the eye
    // (swarm_draw.comp): xyz are the distances a level ends and the next begins at, in
    // order, those not in use too large to reach.
    vec4 levels;
    // x: a bit for each level, set when its agents walk through the poses and clear when
    // they stand in a still one. y: how many still poses a level that does not walk has.
    // z: records in a bin of a still pose. w: how many levels.
    ivec4 detail;
} uSwarm;

struct SwarmAgent
{
    vec4 position; // xyz: the centre of its sphere. w: its radius
    vec4 velocity; // xyz. w: the speed it walks at
    // x: 0 a free slot, 1 alive, 2 dead and lying. y: health (dead: minus the seconds it has
    // lain). z: heading (radians, 0 is +Z). w: metres walked
    vec4 state;
};

// What the game asks of a round (Swarm.h): damage over a volume, the nearest agent to a
// point, and boxes to count agents in.
struct SwarmShape
{
    vec4 a; // xyz: one end, or a cone's apex, or a zone's lowest corner. w: radius
    vec4 b; // xyz: the other end, or the end of a cone's axis, or a zone's highest corner. w: a cone's cosine
    vec4 c; // x: damage. y: kind (below). z: a blast's push, metres a second at its centre. w: how much of it is upward
};

const float kSwarmCapsule = 0.0; // everyone inside is hurt
const float kSwarmCone = 1.0;    // the same, inside a cone
const float kSwarmProbe = 2.0;   // only the one nearest to a, inside the capsule a-b
const float kSwarmBlast = 3.0;   // a sphere around a: everyone inside is hurt and thrown away from a, the dead too
// Everyone alive inside the capsule a-b is put in a state for c.z seconds: c.x says which
// (a whole number, 0 to kSwarmStatusTypes - 1).
const float kSwarmStatus = 4.0;

// The states an agent can be in (Swarm.h, SwarmStatusType), which the game defines: fire,
// ice, tar, poison... They live beside the agents in a buffer of floats:
//   the first kSwarmStatusTypes * 8: for each state, [0] the share of its speed an agent in
//       it walks at, [1] the damage a second it takes, [2] the chance a second that one who
//       touches an agent in it catches it (0: it does not spread), [3] the seconds a caught
//       state lasts, [4] which tint the agent is drawn with while in it (0: its own colours;
//       swarm_draw.comp), [5] the share of its damage an agent in it deals to what it
//       attacks (swarm_report.comp). (Two more to spare.)
//   then kSwarmStatusGlobals for the whole swarm: [0] the seconds an attack takes (0: an
//       agent that reaches a target hurts it all the while and never stops to), [1] the
//       moment of an attack the blow lands, as a share of it, [2] the seconds an agent
//       stands held up before it takes another way (0: there is one way), [3] the seconds
//       it walks the cheapest way before it is back on it, [4] how jammed the cheapest way
//       may be for one held up on level 2 to go back to it, [5] the cells a side of the
//       map the held up are counted in (swarm_report.comp).
//   then kSwarmStatusSlot for each slot of the agents: the seconds it is still in each
//       state, and after them [8] how far into an attack it is, in seconds (0: it is not
//       attacking), [9] the blows it has landed that swarm_report.comp has not yet counted,
//       [10] the level of the way it follows (0 the cheapest, 1 the one that keeps off the
//       held up, 2 the one over the walls), [11] its clock for that: above zero the seconds
//       it has been held up, below zero those it has walked the cheapest way since, [12] how
//       far the goal was by the cheapest way when it last looked (0: it has not yet), [13]
//       the seconds since, [14] how much nearer it got between its last two looks, as a
//       share of what its speed would have made.
// swarm_hit.comp puts an agent in a state, swarm_step.comp counts it down and applies it,
// swarm_spawn.comp clears it for whoever takes the slot next.
const int kSwarmStatusTypes = 8;
const int kSwarmStatusRow = 8;
const int kSwarmStatusGlobals = kSwarmStatusTypes * kSwarmStatusRow;
const int kSwarmStatusAgents = kSwarmStatusGlobals + 8;
const int kSwarmStatusSlot = 16;

// What a blast adds to the velocity of an agent at position: away from its centre, and up,
// less the farther it stands. Each agent flies a little differently.
vec3 swarmBlastPush(SwarmShape shape, vec3 position, float radius, uint index)
{
    vec3 away = position - shape.a.xyz;
    float far = length(away.xz);
    float reach = shape.a.w + radius;
    float strength = shape.c.z * clamp(1.0 - length(away) / max(reach, 1.0e-3), 0.0, 1.0);
    float jitter = fract(float(index) * 0.61803398875);
    vec2 out2 = far > 1.0e-3
        ? away.xz / far
        : normalize(vec2(fract(float(index) * 0.381) - 0.5, jitter - 0.5) + vec2(1.0e-3, 0.0));
    float up = shape.c.w * (0.75 + 0.5 * jitter);
    return vec3(out2.x, up, out2.y) * strength;
}
const int kSwarmMaxShapes = 64;  // the zones come after them, in the same buffer
const int kSwarmMaxEvents = 1024;
// The whole numbers a round reports: [0] deaths written, [1] agents alive, [3] and [4] those
// alive on the ways of levels 1 and 2 (Swarm.h, setPatience), then the zones and the density
// map. After the targets, kSwarmHeldUp on: the held up in each cell of a finer map.
const int kSwarmZoneCounts = 16;
const int kSwarmDensity = 32;
// The records it reports: two for each shape (a probe's find), then two for each death.
const int kSwarmDeathRecords = kSwarmMaxShapes * 2;
// What the agents attack (Swarm.h, addTarget): capsules that come after the zones in the
// shapes' buffer, camera.w of them. For each, after the density map in the whole numbers:
// how many living agents reach it, then, kSwarmMaxTargets on, the sum of the shares of their
// damage those deal, in 256ths.
const int kSwarmMaxZones = 16;
const int kSwarmMaxTargets = 16;
const int kSwarmHeldUp = kSwarmDensity + 64 * 64 + kSwarmMaxTargets * 2;

// How far an agent is from a shape's first point when it is inside it; negative when not.
float swarmInside(SwarmShape shape, vec3 position, float radius)
{
    vec3 fromA = position - shape.a.xyz;
    vec3 axis = shape.b.xyz - shape.a.xyz;
    float far = length(fromA);
    if (shape.c.y == kSwarmCone)
    {
        float range = length(axis);
        bool inside = far <= range + radius && dot(fromA, axis) >= shape.b.w * far * range;
        return inside ? far : -1.0;
    }
    float along = clamp(dot(fromA, axis) / max(dot(axis, axis), 1.0e-6), 0.0, 1.0);
    vec3 off = fromA - axis * along;
    return dot(off, off) <= (shape.a.w + radius) * (shape.a.w + radius) ? far : -1.0;
}

const uint kSwarmNone = 0xFFFFFFFFu;

ivec3 swarmCell(vec3 position)
{
    return ivec3(floor((position - uSwarm.boxMin.xyz) / uSwarm.boxMax.w));
}

uint swarmBucket(ivec3 cell)
{
    uvec3 u = uvec3(cell);
    return ((u.x * 73856093u) ^ (u.y * 19349663u) ^ (u.z * 83492791u)) & uint(uSwarm.sizes.z);
}
