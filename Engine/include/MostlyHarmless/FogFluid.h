#pragma once

#include "MostlyHarmless/Api.h"

#include <cstdint>
#include <vector>

namespace mh
{

// Tuning for one FogFluid step.
struct FogFluidParams
{
    // Density the fog settles back to.
    float target = 1.f;
    // How fast a cleared cell refills, per second (exponential approach to target).
    float refillRate = 0.35f;
    // Vorticity confinement: how strongly existing swirls are kept spinning.
    float swirl = 2.f;
    // Velocity loss per second (exponential).
    float damping = 0.8f;
    // Red-black SOR sweeps of the pressure solve. More keeps the flow closer to incompressible.
    int pressureIterations = 30;
};

// A 2D incompressible fluid on a regular grid (Stam's stable fluids): the reactive fog's
// top-down simulation. Velocity is in cells per second; density is unitless (target ~1).
// Solid cells (terrain and props poking through the fog) block the flow and hold no
// density, so fog piles up against them. The grid border is a wall as well.
class MH_API FogFluid
{
public:
    // Clears every field. The size is at least 2 x 2.
    void resize(int width, int height);
    int width() const { return m_width; }
    int height() const { return m_height; }

    void setSolid(int x, int z, bool solid);
    bool solid(int x, int z) const;

    // Fills every open cell with this density and stops all motion.
    void reset(float density);

    // Pushes the fog around (cx, cz) in cell coordinates: a Gaussian velocity kick of
    // (vx, vz) cells per second and an immediate density clear of `clear` (0..1) at the centre.
    void splat(float cx, float cz, float radius, float vx, float vz, float clear);
    // A body moving through the fog: within `radius` the velocity is pulled `pull` (0..1) of the
    // way toward (vx, vz) instead of being added to, so a mover never spins the fog up faster
    // than itself, and `clear` (0..1) of the fog is removed at the centre. A low pull lets the
    // body pass through the fog and leave a cleared wake; a high one carries the fog along.
    void drag(float cx, float cz, float radius, float vx, float vz, float pull, float clear);
    // A body pushing the fog aside: `clear` (0..1) of the fog within `radius` of (cx, cz) is moved
    // (not removed) to a ring just outside it, to the sides and ahead along (dirX, dirZ) but not
    // behind, so the fog piles up along the edges of the trail. A zero direction spreads it all
    // around. Total density is kept.
    void pushAside(float cx, float cz, float radius, float dirX, float dirZ, float clear);
    // A spinning eddy around (cx, cz): rotation only, no net push (divergence free, so it stirs
    // the fog without driving a current). Positive spin is counter-clockwise (x toward z), with
    // a peak speed of about 0.43 * spin cells per second at radius / sqrt(2).
    void vortex(float cx, float cz, float radius, float spin);

    void step(float dt, const FogFluidParams& params);

    float density(int x, int z) const;
    float velocityX(int x, int z) const;
    float velocityZ(int x, int z) const;
    // Bilinear density at a fractional cell position.
    float sampleDensity(float x, float z) const;
    const std::vector<float>& densities() const { return m_density; }
    float totalDensity() const;
    // Mean |divergence| of the velocity field: near 0 after a step.
    float meanDivergence() const;

private:
    int index(int x, int z) const { return z * m_width + x; }
    float sample(const std::vector<float>& field, float x, float z) const;
    void addVorticity(float dt, float swirl);
    void project(int iterations);
    void advect(std::vector<float>& out, const std::vector<float>& in, float dt, bool isVelocity) const;

    int m_width = 0;
    int m_height = 0;
    std::vector<float> m_u;
    std::vector<float> m_v;
    std::vector<float> m_density;
    std::vector<float> m_scratchU;
    std::vector<float> m_scratchV;
    std::vector<float> m_scratchD;
    std::vector<float> m_pressure;
    std::vector<float> m_divergence;
    std::vector<float> m_curl;
    std::vector<std::uint8_t> m_solid;
    // 1 for open cells, 0 for solid ones: lets the pressure solve skip branches.
    std::vector<float> m_open;
};

} // namespace mh
