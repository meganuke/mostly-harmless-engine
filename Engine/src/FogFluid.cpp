#include "MostlyHarmless/FogFluid.h"

#include <algorithm>
#include <cmath>

namespace mh
{

void FogFluid::resize(int width, int height)
{
    m_width = std::max(2, width);
    m_height = std::max(2, height);
    const std::size_t cells = static_cast<std::size_t>(m_width) * static_cast<std::size_t>(m_height);
    for (std::vector<float>* field :
         {&m_u, &m_v, &m_density, &m_scratchU, &m_scratchV, &m_scratchD, &m_pressure,
          &m_divergence, &m_curl})
    {
        field->assign(cells, 0.f);
    }
    m_solid.assign(cells, 0);
    m_open.assign(cells, 1.f);
}

void FogFluid::setSolid(int x, int z, bool solid)
{
    if (x < 0 || z < 0 || x >= m_width || z >= m_height)
    {
        return;
    }
    const int i = index(x, z);
    m_solid[i] = solid ? 1 : 0;
    m_open[i] = solid ? 0.f : 1.f;
    if (solid)
    {
        m_u[i] = 0.f;
        m_v[i] = 0.f;
        m_density[i] = 0.f;
    }
}

bool FogFluid::solid(int x, int z) const
{
    if (x < 0 || z < 0 || x >= m_width || z >= m_height)
    {
        return true; // the border is a wall
    }
    return m_solid[index(x, z)] != 0;
}

void FogFluid::reset(float density)
{
    std::fill(m_u.begin(), m_u.end(), 0.f);
    std::fill(m_v.begin(), m_v.end(), 0.f);
    std::fill(m_pressure.begin(), m_pressure.end(), 0.f);
    for (std::size_t i = 0; i < m_density.size(); ++i)
    {
        m_density[i] = m_solid[i] ? 0.f : density;
    }
}

void FogFluid::splat(float cx, float cz, float radius, float vx, float vz, float clear)
{
    if (m_width == 0 || !(radius > 0.f))
    {
        return;
    }
    clear = std::clamp(clear, 0.f, 1.f);
    const float reach = radius * 2.5f;
    const int x0 = std::max(0, static_cast<int>(std::floor(cx - reach)));
    const int x1 = std::min(m_width - 1, static_cast<int>(std::ceil(cx + reach)));
    const int z0 = std::max(0, static_cast<int>(std::floor(cz - reach)));
    const int z1 = std::min(m_height - 1, static_cast<int>(std::ceil(cz + reach)));
    const float inv = 1.f / (radius * radius);
    for (int z = z0; z <= z1; ++z)
    {
        for (int x = x0; x <= x1; ++x)
        {
            const int i = index(x, z);
            if (m_solid[i])
            {
                continue;
            }
            const float dx = static_cast<float>(x) + 0.5f - cx;
            const float dz = static_cast<float>(z) + 0.5f - cz;
            const float w = std::exp(-(dx * dx + dz * dz) * inv);
            m_u[i] += vx * w;
            m_v[i] += vz * w;
            m_density[i] *= 1.f - clear * w;
        }
    }
}

void FogFluid::drag(float cx, float cz, float radius, float vx, float vz, float pull, float clear)
{
    if (m_width == 0 || !(radius > 0.f))
    {
        return;
    }
    clear = std::clamp(clear, 0.f, 1.f);
    pull = std::clamp(pull, 0.f, 1.f);
    const float reach = radius * 2.f;
    const int x0 = std::max(0, static_cast<int>(std::floor(cx - reach)));
    const int x1 = std::min(m_width - 1, static_cast<int>(std::ceil(cx + reach)));
    const int z0 = std::max(0, static_cast<int>(std::floor(cz - reach)));
    const int z1 = std::min(m_height - 1, static_cast<int>(std::ceil(cz + reach)));
    const float inv = 1.f / (radius * radius);
    for (int z = z0; z <= z1; ++z)
    {
        for (int x = x0; x <= x1; ++x)
        {
            const int i = index(x, z);
            if (m_solid[i])
            {
                continue;
            }
            const float dx = static_cast<float>(x) + 0.5f - cx;
            const float dz = static_cast<float>(z) + 0.5f - cz;
            const float w = std::exp(-(dx * dx + dz * dz) * inv);
            m_u[i] += (vx - m_u[i]) * w * pull;
            m_v[i] += (vz - m_v[i]) * w * pull;
            m_density[i] *= 1.f - clear * w;
        }
    }
}

void FogFluid::pushAside(float cx, float cz, float radius, float dirX, float dirZ, float clear)
{
    if (m_width == 0 || !(radius > 0.f))
    {
        return;
    }
    clear = std::clamp(clear, 0.f, 1.f);
    const float dirLength = std::sqrt(dirX * dirX + dirZ * dirZ);
    if (dirLength > 1.0e-5f)
    {
        dirX /= dirLength;
        dirZ /= dirLength;
    }
    else
    {
        dirX = 0.f;
        dirZ = 0.f;
    }
    // The ring the fog is pushed into: centred at 1.7 radius, about 0.45 radius wide.
    const float ringCentre = radius * 1.7f;
    const float ringWidth = radius * 0.45f;
    const float reach = radius * 2.6f;
    const int x0 = std::max(0, static_cast<int>(std::floor(cx - reach)));
    const int x1 = std::min(m_width - 1, static_cast<int>(std::ceil(cx + reach)));
    const int z0 = std::max(0, static_cast<int>(std::floor(cz - reach)));
    const int z1 = std::min(m_height - 1, static_cast<int>(std::ceil(cz + reach)));
    const float inv = 1.f / (radius * radius);
    float removed = 0.f;
    float ringTotal = 0.f;
    for (int z = z0; z <= z1; ++z)
    {
        for (int x = x0; x <= x1; ++x)
        {
            const int i = index(x, z);
            if (m_solid[i])
            {
                continue;
            }
            const float dx = static_cast<float>(x) + 0.5f - cx;
            const float dz = static_cast<float>(z) + 0.5f - cz;
            const float r2 = dx * dx + dz * dz;
            const float w = std::exp(-r2 * inv);
            const float take = m_density[i] * clear * w;
            m_density[i] -= take;
            removed += take;
            const float r = std::sqrt(r2);
            const float ring = (r - ringCentre) / ringWidth;
            float wr = std::exp(-ring * ring);
            if (r > 1.0e-4f)
            {
                // Not behind the body: that is the trail it just opened.
                const float along = (dx * dirX + dz * dirZ) / r;
                wr *= 1.f - std::max(0.f, -along);
            }
            // Fog piles onto fog: a trail cleared a moment ago (here or by an earlier stretch of the
            // path) gets almost nothing, so it stays open.
            wr *= std::min(m_density[i], 1.f);
            m_scratchD[i] = wr;
            ringTotal += wr;
        }
    }
    if (ringTotal <= 1.0e-6f || removed <= 0.f)
    {
        return;
    }
    const float scale = removed / ringTotal;
    for (int z = z0; z <= z1; ++z)
    {
        for (int x = x0; x <= x1; ++x)
        {
            const int i = index(x, z);
            if (!m_solid[i])
            {
                m_density[i] = std::min(m_density[i] + m_scratchD[i] * scale, 2.f);
            }
        }
    }
}

void FogFluid::vortex(float cx, float cz, float radius, float spin)
{
    if (m_width == 0 || !(radius > 0.f) || spin == 0.f)
    {
        return;
    }
    const float reach = radius * 2.5f;
    const int x0 = std::max(0, static_cast<int>(std::floor(cx - reach)));
    const int x1 = std::min(m_width - 1, static_cast<int>(std::ceil(cx + reach)));
    const int z0 = std::max(0, static_cast<int>(std::floor(cz - reach)));
    const int z1 = std::min(m_height - 1, static_cast<int>(std::ceil(cz + reach)));
    const float inv = 1.f / (radius * radius);
    const float scale = spin / radius;
    for (int z = z0; z <= z1; ++z)
    {
        for (int x = x0; x <= x1; ++x)
        {
            const int i = index(x, z);
            if (m_solid[i])
            {
                continue;
            }
            const float dx = static_cast<float>(x) + 0.5f - cx;
            const float dz = static_cast<float>(z) + 0.5f - cz;
            const float w = std::exp(-(dx * dx + dz * dz) * inv) * scale;
            // Tangential: (-dz, dx) turns x toward z.
            m_u[i] += -dz * w;
            m_v[i] += dx * w;
        }
    }
}

float FogFluid::sample(const std::vector<float>& field, float x, float z) const
{
    // Cell centres sit at integer + 0.5. Solid cells do not contribute: the weights of the
    // open ones are renormalised, so fog next to a wall is not diluted by it.
    x = std::clamp(x - 0.5f, 0.f, static_cast<float>(m_width - 1));
    z = std::clamp(z - 0.5f, 0.f, static_cast<float>(m_height - 1));
    const int ix = std::min(static_cast<int>(x), m_width - 2);
    const int iz = std::min(static_cast<int>(z), m_height - 2);
    const float fx = x - static_cast<float>(ix);
    const float fz = z - static_cast<float>(iz);
    const float weights[4] = {(1.f - fx) * (1.f - fz), fx * (1.f - fz), (1.f - fx) * fz, fx * fz};
    const int cells[4] = {index(ix, iz), index(ix + 1, iz), index(ix, iz + 1), index(ix + 1, iz + 1)};
    float sum = 0.f;
    float weight = 0.f;
    for (int k = 0; k < 4; ++k)
    {
        if (!m_solid[cells[k]])
        {
            sum += field[cells[k]] * weights[k];
            weight += weights[k];
        }
    }
    return weight > 1.0e-6f ? sum / weight : 0.f;
}

float FogFluid::sampleDensity(float x, float z) const
{
    return m_width == 0 ? 0.f : sample(m_density, x, z);
}

void FogFluid::addVorticity(float dt, float swirl)
{
    if (!(swirl > 0.f))
    {
        return;
    }
    auto velU = [&](int x, int z) { return solid(x, z) ? 0.f : m_u[index(x, z)]; };
    auto velV = [&](int x, int z) { return solid(x, z) ? 0.f : m_v[index(x, z)]; };
    for (int z = 0; z < m_height; ++z)
    {
        for (int x = 0; x < m_width; ++x)
        {
            m_curl[index(x, z)] =
                0.5f * ((velV(x + 1, z) - velV(x - 1, z)) - (velU(x, z + 1) - velU(x, z - 1)));
        }
    }
    auto curlAbs = [&](int x, int z) {
        x = std::clamp(x, 0, m_width - 1);
        z = std::clamp(z, 0, m_height - 1);
        return std::fabs(m_curl[index(x, z)]);
    };
    for (int z = 0; z < m_height; ++z)
    {
        for (int x = 0; x < m_width; ++x)
        {
            const int i = index(x, z);
            if (m_solid[i])
            {
                continue;
            }
            float nx = 0.5f * (curlAbs(x + 1, z) - curlAbs(x - 1, z));
            float nz = 0.5f * (curlAbs(x, z + 1) - curlAbs(x, z - 1));
            const float length = std::sqrt(nx * nx + nz * nz) + 1.0e-5f;
            nx /= length;
            nz /= length;
            const float w = m_curl[i];
            m_u[i] += dt * swirl * nz * w;
            m_v[i] -= dt * swirl * nx * w;
        }
    }
}

void FogFluid::project(int iterations)
{
    const int w = m_width;
    const int h = m_height;
    float* const p = m_pressure.data();
    const float* const open = m_open.data();
    const float* const div = m_divergence.data();

    auto velU = [&](int x, int z) { return solid(x, z) ? 0.f : m_u[index(x, z)]; };
    auto velV = [&](int x, int z) { return solid(x, z) ? 0.f : m_v[index(x, z)]; };
    for (int z = 0; z < h; ++z)
    {
        for (int x = 0; x < w; ++x)
        {
            const int i = index(x, z);
            m_divergence[i] = m_solid[i] ? 0.f
                                         : -0.5f * ((velU(x + 1, z) - velU(x - 1, z)) +
                                                    (velV(x, z + 1) - velV(x, z - 1)));
            // The pressure is kept from the last solve (warm start): the flow changes little
            // between steps, so far fewer sweeps reach the same accuracy.
            if (m_solid[i])
            {
                p[i] = 0.f;
            }
        }
    }

    // Red-black Gauss-Seidel with over-relaxation. A wall neighbour (solid cell or the grid
    // border) mirrors the cell's own pressure, so no flow crosses it. Interior cells read their
    // neighbours straight from the arrays with the 0/1 open mask, no bounds tests.
    constexpr float kOverRelax = 1.7f;
    auto relaxEdge = [&](int x, int z) {
        const int i = index(x, z);
        if (m_solid[i])
        {
            return;
        }
        const float self = p[i];
        auto at = [&](int nx, int nz) { return solid(nx, nz) ? self : p[index(nx, nz)]; };
        const float target = (div[i] + at(x - 1, z) + at(x + 1, z) + at(x, z - 1) + at(x, z + 1)) * 0.25f;
        p[i] = self + kOverRelax * (target - self);
    };
    for (int it = 0; it < iterations; ++it)
    {
        for (int colour = 0; colour < 2; ++colour)
        {
            for (int z = 0; z < h; ++z)
            {
                const int first = (z + colour) & 1;
                if (z == 0 || z == h - 1)
                {
                    for (int x = first; x < w; x += 2)
                    {
                        relaxEdge(x, z);
                    }
                    continue;
                }
                int x = first;
                if (x == 0)
                {
                    relaxEdge(0, z);
                    x = 2;
                }
                const int row = z * w;
                for (; x < w - 1; x += 2)
                {
                    const int i = row + x;
                    const float o = open[i];
                    if (o == 0.f)
                    {
                        continue;
                    }
                    const float self = p[i];
                    const float l = open[i - 1] * (p[i - 1] - self);
                    const float r = open[i + 1] * (p[i + 1] - self);
                    const float d = open[i - w] * (p[i - w] - self);
                    const float u = open[i + w] * (p[i + w] - self);
                    // (div + 4 neighbours) / 4 with walls = self, written as an offset from self.
                    const float target = self + (div[i] + l + r + d + u) * 0.25f;
                    p[i] = self + kOverRelax * (target - self);
                }
                if (x == w - 1)
                {
                    relaxEdge(w - 1, z);
                }
            }
        }
    }

    for (int z = 0; z < h; ++z)
    {
        for (int x = 0; x < w; ++x)
        {
            const int i = index(x, z);
            if (m_solid[i])
            {
                m_u[i] = 0.f;
                m_v[i] = 0.f;
                continue;
            }
            const float self = p[i];
            auto at = [&](int nx, int nz) { return solid(nx, nz) ? self : p[index(nx, nz)]; };
            m_u[i] -= 0.5f * (at(x + 1, z) - at(x - 1, z));
            m_v[i] -= 0.5f * (at(x, z + 1) - at(x, z - 1));
        }
    }
}

void FogFluid::advect(std::vector<float>& out, const std::vector<float>& in, float dt, bool isVelocity) const
{
    (void)isVelocity;
    for (int z = 0; z < m_height; ++z)
    {
        for (int x = 0; x < m_width; ++x)
        {
            const int i = index(x, z);
            if (m_solid[i])
            {
                out[i] = 0.f;
                continue;
            }
            // Semi-Lagrangian: trace back along the velocity and sample there.
            const float px = static_cast<float>(x) + 0.5f - dt * m_u[i];
            const float pz = static_cast<float>(z) + 0.5f - dt * m_v[i];
            out[i] = sample(in, px, pz);
        }
    }
}

void FogFluid::step(float dt, const FogFluidParams& params)
{
    if (m_width == 0 || !(dt > 0.f))
    {
        return;
    }
    const float keep = std::exp(-std::max(0.f, params.damping) * dt);
    for (std::size_t i = 0; i < m_u.size(); ++i)
    {
        m_u[i] *= keep;
        m_v[i] *= keep;
    }
    addVorticity(dt, params.swirl);
    const int iterations = std::max(1, params.pressureIterations);
    // One projection per step, after advection: the velocity is advected through a field that
    // is only nearly divergence-free, which is invisible in fog and halves the cost.

    advect(m_scratchU, m_u, dt, true);
    advect(m_scratchV, m_v, dt, true);
    m_u.swap(m_scratchU);
    m_v.swap(m_scratchV);
    project(iterations);

    advect(m_scratchD, m_density, dt, false);
    m_density.swap(m_scratchD);
    const float refill = 1.f - std::exp(-std::max(0.f, params.refillRate) * dt);
    for (std::size_t i = 0; i < m_density.size(); ++i)
    {
        if (m_solid[i])
        {
            m_density[i] = 0.f;
            continue;
        }
        float d = m_density[i];
        d += (params.target - d) * refill;
        m_density[i] = std::clamp(d, 0.f, 2.f);
    }
}

float FogFluid::density(int x, int z) const
{
    if (x < 0 || z < 0 || x >= m_width || z >= m_height)
    {
        return 0.f;
    }
    return m_density[index(x, z)];
}

float FogFluid::velocityX(int x, int z) const
{
    return (x < 0 || z < 0 || x >= m_width || z >= m_height) ? 0.f : m_u[index(x, z)];
}

float FogFluid::velocityZ(int x, int z) const
{
    return (x < 0 || z < 0 || x >= m_width || z >= m_height) ? 0.f : m_v[index(x, z)];
}

float FogFluid::totalDensity() const
{
    float sum = 0.f;
    for (float d : m_density)
    {
        sum += d;
    }
    return sum;
}

float FogFluid::meanDivergence() const
{
    if (m_width == 0)
    {
        return 0.f;
    }
    auto velU = [&](int x, int z) { return solid(x, z) ? 0.f : m_u[index(x, z)]; };
    auto velV = [&](int x, int z) { return solid(x, z) ? 0.f : m_v[index(x, z)]; };
    float sum = 0.f;
    int open = 0;
    for (int z = 0; z < m_height; ++z)
    {
        for (int x = 0; x < m_width; ++x)
        {
            if (m_solid[index(x, z)])
            {
                continue;
            }
            sum += std::fabs(0.5f * ((velU(x + 1, z) - velU(x - 1, z)) + (velV(x, z + 1) - velV(x, z - 1))));
            ++open;
        }
    }
    return open ? sum / static_cast<float>(open) : 0.f;
}

} // namespace mh
