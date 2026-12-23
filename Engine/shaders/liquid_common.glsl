// What the programs of a LiquidVolume share (LiquidVolume.h). The liquid is MLS-MPM:
// particles carry the mass and the velocity, a grid over the box is where they push on
// each other. Each step the particles give the grid their mass and momentum, then the
// force their pressure makes, the grid moves by it and by gravity and meets the walls, and
// the particles take their new velocity from it and move.
//
// Everything here is in cells: a position is counted in cells from the lowest corner of
// the box, a velocity in cells a unit of the simulation's own time (step.x of it pass
// each step). The CPU turns metres and seconds into those.

layout(set = 0, binding = 0) uniform LiquidParams
{
    mat4 viewProj;
    // xyz: the lowest corner of the box, in the world. w: the side of a cell, in metres.
    vec4 boxMin;
    // x, y, z: cells along each axis. w: how many particles the buffers hold.
    ivec4 grid;
    // x: the time of a step. y: gravity (negative). z: how stiff the liquid is. w: its
    // density at rest, in particles a cell.
    vec4 step;
    // x: viscosity. y: the fastest a particle goes. z: how many shapes (movers and drains).
    // w: the distance between new particles.
    vec4 fluid;
    // x: how many commands put particles in this frame. y: how many particles they ask for
    // in all. z: a number that changes every frame.
    ivec4 emit;
    // x: the radius a particle is drawn with, in metres. y: the side of a block of the
    // report, in cells. z: how hard a thin layer is made to run (0: it is not).
    vec4 draw;
    // A granular material (sand) instead of a liquid. x: how stiffly it resists a change of
    // shape before it yields (0: a liquid, and none of this is read). y: how much shear it
    // holds for each unit of pressure (its angle of repose). z: the shear it holds under no
    // pressure at all (cohesion). w: how much it rubs on the ground and on what moves.
    vec4 grain;
} uLiquid;

struct LiquidParticle
{
    vec4 position; // xyz: in cells. w: 1 alive, 0 a free slot
    vec4 velocity; // xyz
    // How the velocity changes around the particle (the affine matrix of APIC), a column each.
    // The w of each and shear hold the stress a grain keeps while its shape is held (the
    // part with no pressure in it, symmetric): c0.w, c1.w, c2.w its xx, yy, zz, and shear
    // its xy, xz, yz. A liquid keeps none.
    vec4 c0;
    vec4 c1;
    vec4 c2;
    vec4 shear;
};

// The grid, as the particles add to it: whole numbers, because the sums are atomic.
struct LiquidCell
{
    int vx;
    int vy;
    int vz;
    int mass;
};

// Something the liquid meets that is not the scenery: a capsule, or a box turned any way.
struct LiquidShape
{
    vec4 a;        // xyz: one end of its capsule, in cells; a box's centre. w: radius
    vec4 b;        // xyz: the other end; a box's half sizes. w: 0 a body that pushes the liquid, 1 a drain that takes it, 2 a box that pushes
    vec4 velocity; // xyz: how it moves, as a particle's
    vec4 turn;     // a box: the rotation that takes its own axes to the world's (a quaternion)
    vec4 spin;     // a box: how it turns about its centre, radians a unit of the simulation's time
};

const float kLiquidFixed = 1.0e7;

int liquidEncode(float value)
{
    return int(clamp(value, -200.0, 200.0) * kLiquidFixed);
}

float liquidDecode(int value)
{
    return float(value) / kLiquidFixed;
}

int liquidCellIndex(ivec3 cell)
{
    return (cell.z * uLiquid.grid.y + cell.y) * uLiquid.grid.x + cell.x;
}

// The 27 cells around a particle and how much of it each takes (a quadratic B-spline):
// base is the cell it is in, and weights[i] the share of the cell i - 1 from it on each axis.
void liquidWeights(vec3 position, out ivec3 base, out vec3 weights[3])
{
    base = ivec3(floor(position));
    vec3 offset = (position - vec3(base)) - 0.5;
    weights[0] = 0.5 * (0.5 - offset) * (0.5 - offset);
    weights[1] = 0.75 - offset * offset;
    weights[2] = 0.5 * (0.5 + offset) * (0.5 + offset);
}

vec3 liquidTurn(vec4 q, vec3 v)
{
    return v + 2.0 * cross(q.xyz, cross(q.xyz, v) + q.w * v);
}

// How a shape moves at a point of it.
vec3 liquidShapeVelocity(LiquidShape shape, vec3 point)
{
    if (shape.b.w > 1.5)
    {
        return shape.velocity.xyz + cross(shape.spin.xyz, point - shape.a.xyz);
    }
    return shape.velocity.xyz;
}

// How far a point is inside a shape (negative outside), and which way is out.
float liquidInside(LiquidShape shape, vec3 point, out vec3 outward)
{
    if (shape.b.w > 1.5)
    {
        // In the box's own axes: out is through the nearest face.
        vec4 back = vec4(-shape.turn.xyz, shape.turn.w);
        vec3 local = liquidTurn(back, point - shape.a.xyz);
        vec3 depth = shape.b.xyz - abs(local);
        vec3 face = vec3(0.0, 1.0, 0.0);
        float least = depth.y;
        if (depth.x < least)
        {
            least = depth.x;
            face = vec3(1.0, 0.0, 0.0);
        }
        if (depth.z < least)
        {
            least = depth.z;
            face = vec3(0.0, 0.0, 1.0);
        }
        face *= dot(face, local) < 0.0 ? -1.0 : 1.0;
        outward = liquidTurn(shape.turn, face);
        return least;
    }
    vec3 axis = shape.b.xyz - shape.a.xyz;
    float along = clamp(dot(point - shape.a.xyz, axis) / max(dot(axis, axis), 1.0e-6), 0.0, 1.0);
    vec3 from = point - (shape.a.xyz + axis * along);
    float far = length(from);
    outward = far > 1.0e-5 ? from / far : vec3(0.0, 1.0, 0.0);
    return shape.a.w - far;
}
