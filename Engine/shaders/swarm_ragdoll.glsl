// What the rag doll programs of a Swarm share (Swarm.h, SwarmRagdoll.h). A dead agent that
// is given a doll is no longer moved by swarm_step.comp: its state.x is 3, state.w is the
// doll it has, and where it is drawn comes from the doll's points.
//
// A doll is kSwarmDollWords vec4 of the doll buffer:
//   [0]       x: the agent it belongs to, plus one (0: free). y: its model. z: the size the
//             agent is drawn at.
//   [1..15]   where each point is (SwarmRagdollRig::Particle), in the world
//   [16..30]  where it was a part of a step ago
// Dolls are handed out in a ring, so a new dead agent is offered the one used longest ago.
// With as many dolls as agents die in the seconds a corpse lies, that one's agent is gone
// already and the doll is free; with fewer, it is still in use and the new dead agent goes
// without a doll (swarm_step.comp drops it as a corpse with none): a doll is never taken
// from a corpse that still has its time to lie.
// Each model has its own run of the dolls and its own ring in it (poses.w dolls each), as
// each has its share of the agents: the dolls of a model are then one run of copies to draw.

layout(set = 0, binding = 0) uniform SwarmDollParams
{
    // xyz: the lowest corner of the box, in the world. w: the side of a cell of the map.
    vec4 boxMin;
    // xyz: the highest corner.
    vec4 boxMax;
    // x, y: cells of the map along X and Z. z: how many dolls. w: how many agents.
    ivec4 sizes;
    // x: seconds of a step. y: gravity (negative). z: how tall a rise a point takes for
    // ground it lands on; taller is a wall. w: how much of its speed a point keeps a step.
    vec4 step;
    // y: the size the model is drawn at. z: how much the agents differ in size. w: the
    // model's own turn, radians. (As SwarmParams.draw.)
    vec4 draw;
    // x: poses of the walk. y: the pose the first walk bin is in now. z: how many models.
    // w: how many dolls each model has.
    ivec4 poses;
    // x: how much of its speed along the ground a point on it loses a second. y: how much of
    // the speed it hits with it bounces back with. z: how fast a doll starts turning, for
    // each metre a second it is thrown at. w: the fastest it starts turning, radians a second.
    vec4 tune;
    // What swarm_doll_draw.comp draws them with. camera: xyz the eye, w how far a doll is
    // drawn. lod: x how far it is drawn with all its triangles.
    mat4 viewProj;
    vec4 camera;
    vec4 lod;
} uDoll;

// SwarmAgent of swarm_common.glsl, which cannot be included beside this block.
struct SwarmDollAgent
{
    vec4 position;
    vec4 velocity;
    vec4 state;
};

const int kSwarmDollPoints = 15;
const int kSwarmDollWords = 32;
const int kSwarmDollWas = 16;
// A model's rig: a header (x: a point's radius, y: how many sticks, z: how many spacers) and
// then each stick (x, y: its two points, z: its length, w: 1 for a spacer, which only keeps
// them from coming nearer), up to 39 of them. Then, for drawing: where each point is in the
// bind pose (kSwarmDollRest), and the frames of the pelvis and of the torso in the bind
// pose, turned back, three columns each (kSwarmDollFrames). All for a model drawn at size 1.
const int kSwarmDollRigWords = 64;
const int kSwarmDollRest = 40;
const int kSwarmDollFrames = 55;
// The pieces a doll is drawn in (SwarmRagdollRig::Segment), and the levels of detail of each.
const int kSwarmDollSegments = 11;
const int kSwarmDollLevels = 2;
// The parts of a step a doll is moved in.
const int kSwarmDollParts = 2;
