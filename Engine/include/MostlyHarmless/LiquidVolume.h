#pragma once

#include "MostlyHarmless/Api.h"
#include "MostlyHarmless/Matrix4.h"
#include "MostlyHarmless/Mesh.h"
#include "MostlyHarmless/NodeObject.h"
#include "MostlyHarmless/Vector3.h"

#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>

// Defined when a LiquidVolume has rebake(boxMin, boxMax): game code that must also build
// against an engine from before it can ask for it.
#define MH_LIQUID_REBAKE_BOX 1

namespace mh
{

class Collider;
class GpuCompute;
class Material;
class Node;
class PhysicsWorld;
class RenderSystem;

// One particle of a liquid, in the world, as takeParticles hands it back.
struct LiquidParticle
{
    vector3 position;
    vector3 velocity; // metres a second
};

// A block of the world filled with liquid when the simulation starts.
struct LiquidFill
{
    vector3 center;
    vector3 halfSize{0.5f, 0.5f, 0.5f};
};

// A liquid simulated on the GPU (GpuCompute.h): it pours, splashes, runs downhill and
// fills what holds it. It is made of particles (MLS-MPM: they carry the mass, and push on
// each other through a grid over the box), so it needs a renderer that computes
// (RenderSystem::compute); on one that does not it does nothing and says so once.
//
// The liquid lives in a box around its node (the node's position; its rotation and scale
// are not read) and never leaves it: the sides of the box are walls to it, and it stays a
// few cells inside them. The ground is a height for each column of the box, what a ray
// from its top finds first among the static colliders: a floor, a slope, a basin, the rim
// of a pool. Nothing is under a bridge or inside a closed room, and rebake() makes the
// ground again after the colliders change. Characters and moving bodies push it aside
// and drag it along, and it lifts and carries the dynamic bodies in it (buoyancy).
//
// The game reads it through a report: a coarse grid of how full of liquid each block of
// the box is and how that liquid moves, read back from the GPU as often as it arrives,
// two or three frames late. fillAt, velocityAt, surfaceHeight, fillIn and volume answer
// from the last report, so they are for a level that rises, a current that carries, a
// basin that has filled: not for where a drop is this frame.
//
// A cell is cellSize metres; the box takes about two million cells at most, and a larger
// box takes larger cells. A cell at rest holds restDensity particles, so capacity
// particles are capacity / restDensity cells of liquid: 100 000 particles at 10 cm are
// 25 cubic metres. It is not deterministic.
class MH_API LiquidVolume : public NodeObject
{
public:
    LiquidVolume();
    ~LiquidVolume() override;

    // Half the size of the box. Changing it, the cell or the capacity starts over, empty.
    void setExtents(const vector3& extents);
    const vector3& extents() const { return m_extents; }
    void setCellSize(float size);
    float cellSize() const { return m_cellSize; }
    // The most particles at once, 1024 to 1048576.
    void setCapacity(int capacity);
    int capacity() const { return m_capacity; }

    // How hard it resists being squeezed (higher is harder and livelier; too high and it
    // shakes), how many particles a cell holds at rest, and how thick it flows (0 water,
    // 1 and more honey). These change while it runs.
    void setStiffness(float stiffness) { m_stiffness = stiffness < 0.1f ? 0.1f : (stiffness > 12.f ? 12.f : stiffness); }
    float stiffness() const { return m_stiffness; }
    void setRestDensity(float density);
    float restDensity() const { return m_restDensity; }
    void setViscosity(float viscosity) { m_viscosity = viscosity < 0.f ? 0.f : (viscosity > 4.f ? 4.f : viscosity); }
    float viscosity() const { return m_viscosity; }
    void setGravityScale(float scale) { m_gravityScale = scale; }
    float gravityScale() const { return m_gravityScale; }
    // How a thin layer behaves. Liquid less than about a cell deep cannot push itself
    // apart, so at 0, as it starts, what lands on a flat stone stays there in a heap a cell
    // high, as honey would. Above 0 such a layer runs as a sheet of water does: down the
    // slope of its own surface, toward where it is thinner, to the edge of the stone and
    // off it. 1 is water; less is slower. A layer that has spread thinner than the surface
    // is drawn at (surfaceLevel) is still there and still runs, and is not seen. It is not
    // read by a granular material. It changes while it runs.
    void setSpread(float spread) { m_spread = spread < 0.f ? 0.f : (spread > 2.f ? 2.f : spread); }
    float spread() const { return m_spread; }

    // A granular material instead of a liquid: sand, gravel, earth. It stands in a heap
    // where a liquid would spread flat, slides when the heap is steeper than frictionAngle
    // (degrees: dry sand 30 to 35, gravel 40), is pushed in a pile by what moves into it and
    // carried by what holds it from below. cohesion makes it hold together with no weight
    // on it, as wet sand does: 0 dry, 1 holds a wall some cells high. It is the same
    // simulation, so everything said of the liquid holds, with these differences: the box
    // colliders that move are met as the boxes they are, turned as they are turned (a
    // blade, the plates of a bucket, the bed of a truck), each at least a cell and a half
    // thick to the sand whatever its collider says; nothing floats in it; and it is drawn
    // opaque, lit by the sun and the sky, with a grain. These change while it runs.
    void setGranular(bool granular) { m_granular = granular; }
    bool granular() const { return m_granular; }
    void setFrictionAngle(float degrees) { m_frictionAngle = degrees < 5.f ? 5.f : (degrees > 60.f ? 60.f : degrees); }
    float frictionAngle() const { return m_frictionAngle; }
    void setCohesion(float cohesion) { m_cohesion = cohesion < 0.f ? 0.f : (cohesion > 4.f ? 4.f : cohesion); }
    float cohesion() const { return m_cohesion; }
    // A granular material casts shadows: its heap is drawn into the shadow maps of the sun
    // and of the spot lights, so it shades the ground, what stands by it and itself (not
    // those of the point lights). Off unless asked for: each map the box reaches is then
    // drawn again every frame, the heap once more in each. A liquid casts none.
    void setCastShadows(bool cast) { m_castShadows = cast; }
    bool castShadows() const { return m_castShadows; }

    // How it looks: its colour, how fast it hides what is behind it (1 / metres: at 1.5 a
    // metre of it lets a fifth through), how far it bends what is seen through it (0 not
    // at all), and where its surface is, as a part of the density at rest (lower is
    // fatter and keeps thin sheets, higher is leaner and sharper).
    void setColor(const vector3& color) { m_color = color; }
    const vector3& color() const { return m_color; }
    void setOpacity(float opacity) { m_opacity = opacity < 0.f ? 0.f : (opacity > 50.f ? 50.f : opacity); }
    float opacity() const { return m_opacity; }
    void setRefraction(float refraction) { m_refraction = refraction < 0.f ? 0.f : (refraction > 4.f ? 4.f : refraction); }
    float refraction() const { return m_refraction; }
    // On, as it starts: only the waves bend what is seen through it. The bend is measured
    // against the one a level surface gives, so still liquid shows what is under it where it
    // is. Off: the whole of what is seen through it is shifted as well.
    void setWaveRefraction(bool on) { m_waveRefraction = on; }
    bool waveRefraction() const { return m_waveRefraction; }
    // How much it mirrors what stands round it, 0 to 1: at 1 as water does, a mirror where it
    // is seen at a low angle and clear where it is looked into from above. What it mirrors
    // is the lit picture as it is before the transparent pass: the lit surfaces that are on
    // the screen (a wall, a window), the sky and the fog, and for what is not there the
    // light from all round. Not what is drawn after them: particles (a flame), the glow of
    // an emissive material, sprites, transparent materials. At 0, as it starts, it has a
    // sheen of that light and mirrors nothing.
    void setReflection(float reflection) { m_reflection = reflection < 0.f ? 0.f : (reflection > 1.f ? 1.f : reflection); }
    float reflection() const { return m_reflection; }
    // The point and spot lights light it one by one: each where it reaches the liquid, as
    // bright as it is there, with its cone, and kept off by what casts its shadow. The six
    // nearest that reach the liquid's box do. Off, as it starts, they are taken together at
    // the middle of the box, as light from all round and the same over the whole liquid.
    void setLocalLights(bool on) { m_localLights = on; }
    bool localLights() const { return m_localLights; }
    void setSurfaceLevel(float level) { m_surfaceLevel = level < 0.05f ? 0.05f : (level > 0.9f ? 0.9f : level); }
    float surfaceLevel() const { return m_surfaceLevel; }
    // Draws each particle as a small solid instead of the surface: to look at the simulation.
    void setDrawParticles(bool particles) { m_drawParticles = particles; }
    bool drawParticles() const { return m_drawParticles; }

    // Buoyancy: dynamic bodies in the liquid are pushed up by the weight of the liquid they
    // displace and slowed toward the liquid's own velocity. density is the liquid's, in
    // kilograms a cubic metre (water 1000); a body's is its mass over its collider's
    // volume, and a collider with no mass set is as dense as water, so it neither floats
    // nor sinks: give what should float a mass (Collider::setMassOverride). drag is how
    // fast a body in it takes the liquid's velocity, per second. It is approximate: the
    // body is its upright capsule, and nothing rights a boat that leans.
    void setBuoyancy(bool buoyancy) { m_buoyancy = buoyancy; }
    bool buoyancy() const { return m_buoyancy; }
    void setDensity(float density) { m_density = density < 1.f ? 1.f : (density > 20000.f ? 20000.f : density); }
    float density() const { return m_density; }
    void setDrag(float drag) { m_drag = drag < 0.f ? 0.f : (drag > 60.f ? 60.f : drag); }
    float drag() const { return m_drag; }

    // From the last report (see above). False until the first one has arrived.
    bool reportReady() const { return !m_report.empty(); }
    // How full of liquid the place is: 0 none, 1 liquid at rest (a little more under pressure).
    float fillAt(const vector3& point) const;
    // How the liquid there moves, metres a second. Zero where there is none.
    vector3 velocityAt(const vector3& point) const;
    // The height of the liquid's surface over a point of the map: the highest. False where
    // the column has no liquid.
    bool surfaceHeight(float x, float z, float& height) const;
    // The part of a box of the world that is liquid, 0 to 1: how far a basin has filled.
    float fillIn(const vector3& center, const vector3& halfSize) const;
    // All the liquid there is, in cubic metres.
    float volume() const { return m_reportVolume; }
    // How many dynamic bodies the liquid pushed at the last update.
    int floatingCount() const { return m_floating; }
    // The moving bodies the liquid met at the last update, and those that touched its box and
    // did not fit in the list.
    int moverCount() const { return static_cast<int>(m_shapes.size()); }
    int moversLeftOut() const { return m_moversLeftOut; }

    // The library material its particles are drawn with (drawParticles). Empty: the untextured one.
    void setMaterialId(std::string id) { m_materialId = std::move(id); }
    const std::string& materialId() const { return m_materialId; }

    // The blocks of liquid there when the simulation starts (the scene file's "fill").
    void setInitialFills(std::vector<LiquidFill> fills) { m_initialFills = std::move(fills); }
    const std::vector<LiquidFill>& initialFills() const { return m_initialFills; }

    // Puts liquid in at the next frame drawn: a block at rest, or count particles scattered
    // over a box with a velocity (metres a second). What does not fit is not put in. A
    // frame takes kMaxEmits of these.
    void fill(const LiquidFill& block);
    void emit(const vector3& center, const vector3& halfSize, const vector3& velocity, int count);
    // Takes the liquid inside a sphere away, for the next frame drawn only: call it every
    // frame the drain is open.
    void drain(const vector3& center, float radius);
    // Removes all of it.
    void clear();

    // The ground is worked out again at the next update: after the colliders changed.
    void rebake() { m_bakeNeeded = true; }
    // The same for the ground under a box of the world only, which costs as much less as the
    // box is smaller than the volume: after the colliders in it changed. Boxes asked for
    // before the next update are worked out as the one box that holds them all.
    void rebake(const vector3& boxMin, const vector3& boxMax);
    // The ground under a point of the world as the liquid has it.
    float groundHeight(float x, float z) const;
    // The cell it really uses and how many of them, after the two million limit.
    float gridCell() const { return m_gridCell; }
    void gridSize(int& x, int& y, int& z) const;

    // Asks for the particles as they are now; they arrive some frames later. False when
    // the last request has not arrived yet or nothing is simulated.
    bool requestParticles();
    // True once for each request, when it has arrived: out takes the particles there are.
    bool takeParticles(std::vector<LiquidParticle>& out);

    // Scene::update, while the scene runs: bakes the ground when it is needed, gathers
    // what moves and counts the time to simulate. physics may be null: the ground is
    // then the bottom of the box.
    void update(float dt, const Matrix4& world, PhysicsWorld* physics);
    // Scene::draw: sends the GPU what changed, runs the steps the time asks for and draws
    // the surface (or the particles, with material, which is what materialId names).
    void submit(RenderSystem& renderSystem, const Material& material);
    // Before the renderer goes: gives its buffers back.
    void releaseGpu();
    bool simulating() const { return m_compute != nullptr; }
    bool started() const { return m_started; }

    static constexpr int kMaxEmits = 16;
    static constexpr int kMaxShapes = 128;

protected:
    void onDetached() override;

private:
    struct Shape
    {
        float a[4];
        float b[4];
        float velocity[4];
        float turn[4];
        float spin[4];
    };
    // Where a mover was at the last update, and how it was turned.
    struct Seen
    {
        vector3 center;
        float turn[4]{0.f, 0.f, 0.f, 1.f};
    };
    struct Emit
    {
        float centre[4];
        float halfSize[4];
        float velocity[4];
    };

    void restart();
    void layout();
    int bake(PhysicsWorld* physics);
    void bakePatch(PhysicsWorld& physics);
    void gatherMovers(PhysicsWorld& physics, float dt);
    // The box colliders of a node that move, as the boxes they are. False when it has none.
    bool gatherBoxes(const Node& node, float dt, std::unordered_map<const Collider*, Seen>& seen);
    void takeReport();
    // The report's block at a point of the world, blended from the eight round it.
    void sampleReport(const vector3& point, float out[4]) const;
    bool ensureGpu(RenderSystem& renderSystem);
    void rebuildMesh();
    vector3 boxMin() const;
    vector3 boxMax() const;
    vector3 toCells(const vector3& world) const;
    // Metres a second into cells a unit of the simulation's time, and back.
    float speedToCells() const;

    vector3 m_extents{4.f, 3.f, 4.f};
    float m_cellSize = 0.1f;
    int m_capacity = 100000;
    float m_stiffness = 3.f;
    float m_restDensity = 4.f;
    float m_viscosity = 0.1f;
    float m_gravityScale = 1.f;
    float m_spread = 0.f;
    bool m_granular = false;
    bool m_castShadows = false;
    float m_frictionAngle = 35.f;
    float m_cohesion = 0.f;
    std::string m_materialId;
    vector3 m_color{0.1f, 0.35f, 0.5f};
    float m_opacity = 1.5f;
    float m_refraction = 1.f;
    bool m_waveRefraction = true;
    float m_reflection = 0.f;
    bool m_localLights = false;
    float m_surfaceLevel = 0.3f;
    bool m_drawParticles = false;
    bool m_buoyancy = true;
    float m_density = 1000.f;
    float m_drag = 4.f;
    std::vector<LiquidFill> m_initialFills;

    vector3 m_center;
    bool m_centerKnown = false;
    bool m_started = false;
    bool m_bakeNeeded = true;
    int m_emptyBakes = 0;
    // The part of the world rebake(boxMin, boxMax) asked for: low x, low z, high x, high z.
    bool m_patchNeeded = false;
    float m_patch[4] = {0.f, 0.f, 0.f, 0.f};
    bool m_groundDirty = false;
    float m_gridCell = 0.1f;
    int m_grid[3] = {0, 0, 0};
    std::vector<float> m_heights;
    std::vector<Shape> m_shapes;
    std::vector<Shape> m_drains;
    std::vector<Emit> m_emits;
    std::unordered_map<const Node*, vector3> m_moverSeen;
    std::unordered_map<const Collider*, Seen> m_boxSeen;
    float m_time = 0.f;
    bool m_clearNeeded = false;
    std::uint32_t m_frame = 0;

    GpuCompute* m_compute = nullptr;
    bool m_unsupportedLogged = false;
    bool m_shapesLogged = false;
    int m_moversLeftOut = 0;
    int m_gpuCapacity = 0;
    int m_gpuCells = 0;
    int m_gpuColumns = 0;
    std::uint32_t m_particles = 0;
    std::uint32_t m_cells = 0;
    std::uint32_t m_moved = 0;
    std::uint32_t m_ground = 0;
    std::uint32_t m_shapeBuffer = 0;
    std::uint32_t m_emitBuffer = 0;
    std::uint32_t m_tickets = 0;
    std::uint32_t m_instances = 0;
    // How deep the layer on the ground is in each column (setSpread).
    std::uint32_t m_columns = 0;
    std::uint32_t m_programs[9] = {0, 0, 0, 0, 0, 0, 0, 0, 0};
    std::uint32_t m_readTicket = 0;
    // The report: blocks of m_reportSide cells a side, four floats each (velocity, fill).
    std::uint32_t m_reportBuffer = 0;
    std::uint32_t m_reportTicket = 0;
    int m_reportSide = 1;
    int m_reportGrid[3] = {0, 0, 0};
    std::vector<float> m_report;
    float m_reportVolume = 0.f;
    int m_floating = 0;

    Mesh m_mesh;
    bool m_meshMade = false;
};

// Where liquid comes into a LiquidVolume, or leaves it: a node under the volume's node (at
// any depth). As a source it puts rate particles a second into the box of halfSize around
// its node, moving at velocity (metres a second, along the node's own axes: turn the node
// to aim the stream). As a drain it takes away the liquid within radius of its node.
class MH_API LiquidEmitter : public NodeObject
{
public:
    LiquidEmitter();

    void setRate(float perSecond) { m_rate = perSecond < 0.f ? 0.f : perSecond; }
    float rate() const { return m_rate; }
    void setHalfSize(const vector3& halfSize);
    const vector3& halfSize() const { return m_halfSize; }
    void setVelocity(const vector3& velocity) { m_velocity = velocity; }
    const vector3& velocity() const { return m_velocity; }
    void setDrain(bool drain) { m_drain = drain; }
    bool drain() const { return m_drain; }
    void setRadius(float radius) { m_radius = radius < 0.01f ? 0.01f : radius; }
    float radius() const { return m_radius; }
    void setActive(bool active) { m_active = active; }
    bool active() const { return m_active; }

    // Scene::update. world is its node's.
    void update(float dt, const Matrix4& world, LiquidVolume& volume);

private:
    float m_rate = 2000.f;
    vector3 m_halfSize{0.15f, 0.05f, 0.15f};
    vector3 m_velocity{0.f, -1.f, 0.f};
    bool m_drain = false;
    float m_radius = 0.5f;
    bool m_active = true;
    float m_owed = 0.f;
};

} // namespace mh
