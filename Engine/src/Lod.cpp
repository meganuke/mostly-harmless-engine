#include "MostlyHarmless/Lod.h"

#include "MostlyHarmless/DepthPrepass.h"

#include <algorithm>
#include <cmath>

namespace mh
{

namespace
{

LodSettings& current()
{
    static LodSettings settings;
    return settings;
}

float clampOr(float value, float low, float high, float fallback)
{
    if (!std::isfinite(value))
    {
        return fallback;
    }
    return std::min(std::max(value, low), high);
}

} // namespace

LodSettings sanitizeLod(const LodSettings& settings)
{
    const LodSettings defaults;
    LodSettings out = settings;
    out.bias = clampOr(settings.bias, kLodBiasMin, kLodBiasMax, defaults.bias);
    out.animationDistance = clampOr(settings.animationDistance, 0.f, 100000.f, defaults.animationDistance);
    out.animationStopDistance =
        clampOr(settings.animationStopDistance, out.animationDistance, 100000.f, defaults.animationStopDistance);
    out.animationStopDistance = std::max(out.animationStopDistance, out.animationDistance);
    return out;
}

void setLodSettings(const LodSettings& settings)
{
    current() = sanitizeLod(settings);
}

const LodSettings& lodSettings()
{
    return current();
}

float lodBiasedExtent(float ndcExtent, float bias)
{
    if (!(bias > 0.f) || bias == 1.f)
    {
        return ndcExtent;
    }
    const float full = std::min(kMeshLodFullExtent, kMeshLodFullExtent / bias);
    const float coarse = std::min(kMeshLodCoarseExtent / bias, full * 0.75f);
    if (ndcExtent >= full)
    {
        return std::max(ndcExtent, kMeshLodFullExtent);
    }
    if (ndcExtent <= coarse)
    {
        return kMeshLodCoarseExtent * (ndcExtent / coarse);
    }
    const float along = (ndcExtent - coarse) / (full - coarse);
    return kMeshLodCoarseExtent + along * (kMeshLodFullExtent - kMeshLodCoarseExtent);
}

} // namespace mh
