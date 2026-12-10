#pragma once

#include "MostlyHarmless/Api.h"
#include "MostlyHarmless/FogFluid.h"
#include "MostlyHarmless/Matrix4.h"
#include "MostlyHarmless/NodeObject.h"
#include "MostlyHarmless/Vector3.h"

#include <cstdint>
#include <unordered_map>
#include <vector>

namespace mh
{

class Node;
class PhysicsWorld;
class RenderSystem;

// Low ground fog inside a box that parts around whatever moves through it and slowly closes
// back in. A 2D fluid simulation runs over the box floor (top-down); it is drawn as stacked
// horizontal layers that follow the ground, with scrolling noise for detail.
//
// The box is centred on the node: extents are half sizes in node space. The ground under the
// fog is found with physics raycasts down through the box; props that rise above the fog
// become obstacles the fog flows around and piles up against.
class MH_API ReactiveFog : public NodeObject
{
public:
    ReactiveFog();

    // Box half extents in node space (x, y, z). y bounds the ground search.
    void setExtents(const vector3& extents);
    const vector3& extents() const { return m_extents; }
    // Fog thickness above the ground, in node-space units.
    void setFogHeight(float height);
    float fogHeight() const { return m_fogHeight; }
    // Simulation cells along the longer horizontal side (16..256).
    void setResolution(int cells);
    int resolution() const { return m_resolution; }
    // Stacked layers used to draw the fog (4..64).
    void setLayerCount(int layers);
    int layerCount() const { return m_layerCount; }

    void setColor(const vector3& color) { m_color = color; }
    const vector3& color() const { return m_color; }
    // Opacity multiplier (0..4).
    void setDensity(float density);
    float density() const { return m_density; }

    // How fast cleared fog fills back in, per second.
    void setRefillRate(float rate);
    float refillRate() const { return m_refillRate; }
    // How strongly movers push the fog.
    void setPushStrength(float strength);
    float pushStrength() const { return m_pushStrength; }
    // How much the swirls keep spinning (vorticity).
    void setSwirl(float swirl);
    float swirl() const { return m_swirl; }
    // How fast the fog's motion dies out, per second.
    void setDamping(float damping);
    float damping() const { return m_damping; }
    // Detail noise: world frequency and drift speed.
    void setNoiseScale(float scale);
    float noiseScale() const { return m_noiseScale; }
    void setNoiseSpeed(float speed);
    float noiseSpeed() const { return m_noiseSpeed; }
    // Distance over which the fog fades out at the box sides.
    void setEdgeFade(float distance);
    float edgeFade() const { return m_edgeFade; }
    // Characters and dynamic bodies inside the box push the fog on their own.
    void setAutoPushers(bool enabled) { m_autoPushers = enabled; }
    bool autoPushers() const { return m_autoPushers; }

    // Stirs the fog: a push of `velocity` (world units per second) within `radius` of `position`,
    // clearing `clear` (0..1) of the fog at the centre. For spells, explosions, wind gusts.
    void stir(const vector3& position, float radius, const vector3& velocity, float clear = 0.5f);
    // Fills the box with fog again and stops all motion.
    void resetFog();
    // Finds the ground again on the next update (call after moving props under the fog).
    void requestGroundBake()
    {
        m_groundDirty = true;
        m_emptyBakes = 0;
    }

    // Builds the grid and finds the ground when they are out of date (settings changed, node
    // moved), without advancing the simulation. update calls it; the scene also calls it before
    // drawing so the fog shows in the editor, which draws without updating.
    void prepare(const Matrix4& nodeWorld, PhysicsWorld* physics);
    // Advances the simulation. physics finds the ground and the movers; it may be null.
    void update(float dt, const Matrix4& nodeWorld, PhysicsWorld* physics);
    void submit(RenderSystem& renderSystem, const Matrix4& nodeWorld) const;

    const FogFluid& fluid() const { return m_fluid; }
    int fieldWidth() const { return m_fluid.width(); }
    int fieldHeight() const { return m_fluid.height(); }
    // Ground (floor) height under the fog for a cell, in node space.
    float floorHeight(int x, int z) const;
    bool groundBaked() const { return !m_groundDirty && !m_floor.empty(); }
    std::uint32_t fieldVersion() const { return m_fieldVersion; }
    const std::vector<std::uint8_t>& fieldTexels() const { return m_texels; }

private:
    struct Pusher
    {
        std::uint32_t generation = 0;
        vector3 localPosition{};
        std::uint64_t seenTick = 0;
        // Wake eddies: cells travelled since the last one, and the side the next one comes off.
        float shedDistance = 0.f;
        float shedSide = 1.f;
    };

    void rebuildGrid();
    void bakeGround(const Matrix4& nodeWorld, PhysicsWorld& physics);
    void pushFromMovers(const Matrix4& nodeWorld, PhysicsWorld& physics, float dt);
    void packTexels();
    bool localToCell(const vector3& local, float& cx, float& cz) const;
    float cellSize() const;

    vector3 m_extents{4.f, 1.f, 4.f};
    float m_fogHeight = 0.6f;
    int m_resolution = 96;
    int m_layerCount = 24;
    vector3 m_color{0.9f, 0.92f, 0.95f};
    float m_density = 1.f;
    float m_refillRate = 0.15f;
    float m_pushStrength = 1.f;
    float m_swirl = 1.f;
    float m_damping = 0.8f;
    float m_noiseScale = 0.4f;
    float m_noiseSpeed = 0.25f;
    float m_edgeFade = 0.5f;
    bool m_autoPushers = true;

    std::uint64_t m_id = 0;
    FogFluid m_fluid;
    bool m_gridDirty = true;
    bool m_groundDirty = true;
    Matrix4 m_bakedWorld = Matrix4::identity();
    std::vector<float> m_floor;
    // Bakes that hit nothing (physics bodies not bound yet on the first frames) are retried.
    int m_emptyBakes = 0;
    std::vector<std::uint8_t> m_texels;
    std::uint32_t m_fieldVersion = 0;
    float m_stepRemainder = 0.f;
    float m_time = 0.f;
    std::uint64_t m_tick = 0;
    std::unordered_map<const Node*, Pusher> m_pushers;
};

} // namespace mh
