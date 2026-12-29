#pragma once

#include "MostlyHarmless/Api.h"
#include "MostlyHarmless/Matrix4.h"
#include "MostlyHarmless/NodeObject.h"
#include "MostlyHarmless/Vector3.h"

#include <cstdint>
#include <unordered_map>
#include <vector>

namespace mh
{

class GpuCompute;
class Node;
class PhysicsWorld;
class RenderSystem;

// A sheet of water with waves, simulated on the GPU (GpuCompute.h): a lake, a river's
// reach, a pond, a puddle. It is a rectangle of the world at the height of its node (the
// node's position; its rotation and scale are not read), and on it a field of heights
// where waves travel, meet the shore and come back. What moves through it makes them:
// characters and bodies leave a wake, and splash() throws a ring. Dynamic bodies float
// in it as in a LiquidVolume.
//
// It is not a LiquidVolume: the water does not pour, fill or leave its rectangle, and a
// wave is a height, so it does not break or throw drops. It is much cheaper, and as wide
// as wanted: a cell is cellSize metres, 512 cells a side at most, and a larger rectangle
// takes larger cells.
//
// The shore is where the ground comes over the level: the static colliders a ray finds
// from two metres over the water. Those cells are dry, and the picture shows the ground
// there by itself, since it stands in front of the water. With no collider under it the
// sheet is water all over. rebake() looks at the ground again.
//
// It needs a renderer that computes (RenderSystem::compute); on one that does not it is
// not drawn and says so once. It is not deterministic.
class MH_API LiquidSurface : public NodeObject
{
public:
    LiquidSurface();
    ~LiquidSurface() override;

    // Half the size of the rectangle, along X and Z. Changing it or the cell starts over, flat.
    void setExtents(float halfX, float halfZ);
    float halfX() const { return m_halfX; }
    float halfZ() const { return m_halfZ; }
    void setCellSize(float size);
    float cellSize() const { return m_cellSize; }

    // How fast a wave travels (metres a second; it is held to what the cell allows), how
    // fast the waves die (per second: 0 they go on for ever), how far from the level a wave
    // may reach (metres), and how hard what moves through the water pushes it.
    void setWaveSpeed(float speed) { m_waveSpeed = speed < 0.1f ? 0.1f : (speed > 50.f ? 50.f : speed); }
    float waveSpeed() const { return m_waveSpeed; }
    void setDamping(float damping) { m_damping = damping < 0.f ? 0.f : (damping > 20.f ? 20.f : damping); }
    float damping() const { return m_damping; }
    void setMaxWave(float height) { m_maxWave = height < 0.01f ? 0.01f : (height > 10.f ? 10.f : height); }
    float maxWave() const { return m_maxWave; }
    void setPush(float push) { m_push = push < 0.f ? 0.f : (push > 100.f ? 100.f : push); }
    float push() const { return m_push; }

    // How it looks, as a LiquidVolume: its colour, how fast it hides what is under it (1 /
    // metres: the shallows are clear and the deep takes the colour), how far it bends it.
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
    // is the lit picture as it is before anything transparent is drawn: a wall, a floor, a
    // window that are on the screen, the sky and the fog, and for what is not there the
    // light from all round. Not what is drawn after them: particles (a flame), the glow of
    // an emissive material, sprites and transparent materials. At 0, as it starts, it has a
    // sheen of that light and mirrors nothing.
    void setReflection(float reflection) { m_reflection = reflection < 0.f ? 0.f : (reflection > 1.f ? 1.f : reflection); }
    float reflection() const { return m_reflection; }
    // The point and spot lights light it one by one: each where it reaches the liquid, as
    // bright as it is there, with its cone, and kept off by what casts its shadow. The six
    // nearest that reach the liquid's box do. Off, as it starts, they are taken together at
    // the middle of the box, as light from all round and the same over the whole liquid.
    void setLocalLights(bool on) { m_localLights = on; }
    bool localLights() const { return m_localLights; }

    // Buoyancy, as a LiquidVolume's: see LiquidVolume::setBuoyancy.
    void setBuoyancy(bool buoyancy) { m_buoyancy = buoyancy; }
    bool buoyancy() const { return m_buoyancy; }
    void setDensity(float density) { m_density = density < 1.f ? 1.f : (density > 20000.f ? 20000.f : density); }
    float density() const { return m_density; }
    void setDrag(float drag) { m_drag = drag < 0.f ? 0.f : (drag > 60.f ? 60.f : drag); }
    float drag() const { return m_drag; }

    // Throws the water down within radius of a point, at strength metres a second: a ring
    // of waves leaves from there. At the next frame drawn; 16 a frame.
    void splash(const vector3& point, float radius, float strength);

    // The ground is looked at again at the next update: after the colliders changed.
    void rebake() { m_bakeNeeded = true; }
    // The level: the height of the node.
    float level() const { return m_center.y; }
    // True where a point of the map is water, and then how high its surface is: the level
    // and the wave there, as the last report from the GPU has it (two or three frames
    // old, and coarse: the mean of a block of cells). Before the first report, the level.
    bool surfaceHeight(float x, float z, float& height) const;
    // How deep the water is at a point of the map: 0 where it is dry or outside.
    float depthAt(float x, float z) const;
    // The cell it really uses and how many of them.
    float gridCell() const { return m_gridCell; }
    void gridSize(int& x, int& z) const;
    // How many dynamic bodies the water pushed at the last update.
    int floatingCount() const { return m_floating; }
    // How many characters and moving bodies it met at the last update.
    int moverCount() const { return static_cast<int>(m_shapes.size()); }

    // Asks for every cell's height as it is now; they arrive some frames later. False when
    // the last request has not arrived yet or nothing is simulated.
    bool requestHeights();
    // True once for each request, when it has arrived: a height over the level for each
    // cell, rows along Z. A dry cell is 0.
    bool takeHeights(std::vector<float>& out);

    // Scene::update, while the scene runs. physics may be null: no shore, nothing moves in it.
    void update(float dt, const Matrix4& world, PhysicsWorld* physics);
    // Scene::draw: sends the GPU what changed, runs the steps the time asks for and draws it.
    void submit(RenderSystem& renderSystem);
    // Before the renderer goes: gives its buffers back.
    void releaseGpu();
    bool simulating() const { return m_compute != nullptr; }
    bool started() const { return m_started; }

    static constexpr int kMaxShapes = 32;
    static constexpr int kMaxSplashes = 16;

protected:
    void onDetached() override;

private:
    struct Shape
    {
        float a[4];
        float b[4];
        float velocity[4];
    };

    void restart();
    void layout();
    void gatherMovers(PhysicsWorld& physics, float dt);
    bool ensureGpu(RenderSystem& renderSystem);
    void takeReport();
    // The cell of a point of the map. False outside the rectangle.
    bool cellAt(float x, float z, int& cx, int& cz) const;

    float m_halfX = 10.f;
    float m_halfZ = 10.f;
    float m_cellSize = 0.25f;
    float m_waveSpeed = 3.f;
    float m_damping = 0.5f;
    float m_maxWave = 0.5f;
    float m_push = 8.f;
    vector3 m_color{0.08f, 0.3f, 0.42f};
    float m_opacity = 0.8f;
    float m_refraction = 1.f;
    bool m_waveRefraction = true;
    float m_reflection = 0.f;
    bool m_localLights = false;
    bool m_buoyancy = true;
    float m_density = 1000.f;
    float m_drag = 4.f;

    vector3 m_center;
    bool m_centerKnown = false;
    bool m_started = false;
    bool m_bakeNeeded = true;
    int m_emptyBakes = 0;
    bool m_groundDirty = false;
    float m_gridCell = 0.25f;
    int m_grid[2] = {0, 0};
    // The ground's height under each cell, in the world.
    std::vector<float> m_heights;
    std::vector<Shape> m_shapes;
    std::vector<Shape> m_splashes;
    std::unordered_map<const Node*, vector3> m_moverSeen;
    float m_time = 0.f;
    int m_floating = 0;

    GpuCompute* m_compute = nullptr;
    bool m_unsupportedLogged = false;
    int m_gpuCells = 0;
    // The field is two buffers: a step reads one and writes the other.
    std::uint32_t m_field[2] = {0, 0};
    int m_current = 0;
    std::uint32_t m_ground = 0;
    std::uint32_t m_shapeBuffer = 0;
    std::uint32_t m_reportBuffer = 0;
    std::uint32_t m_programs[2] = {0, 0};
    std::uint32_t m_reportTicket = 0;
    std::uint32_t m_readTicket = 0;
    int m_reportSide = 1;
    int m_reportGrid[2] = {0, 0};
    std::vector<float> m_report;
};

} // namespace mh
