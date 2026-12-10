#include <Jolt/Jolt.h>

#include "Physics/JoltLayers.h"

#include "MostlyHarmless/Layer.h"

namespace mh::physics
{

JPH::ObjectLayer objectLayerFromMask(std::uint32_t mask)
{
    for (std::uint32_t bit = 0; bit < kObjectLayerCount; ++bit)
    {
        if ((mask & (1u << bit)) != 0)
        {
            return static_cast<JPH::ObjectLayer>(bit);
        }
    }
    return 0;
}

JPH::uint BroadPhaseLayers::GetNumBroadPhaseLayers() const
{
    return kBroadPhaseCount;
}

JPH::BroadPhaseLayer BroadPhaseLayers::GetBroadPhaseLayer(JPH::ObjectLayer inLayer) const
{
    // Characters stay in the moving tree. UI and Hidden stay in the resting tree.
    // Every other layer, including ones added in Project Settings, follows the body motion.
    if (inLayer == 2)
    {
        return kBroadPhaseMoving;
    }
    if (inLayer >= 3 && inLayer < mh::kBuiltinLayerCount)
    {
        return kBroadPhaseNonMoving;
    }
    if (m_motionMoving)
    {
        return kBroadPhaseMoving;
    }
    return kBroadPhaseNonMoving;
}

bool ObjectVsBroadPhaseFilter::ShouldCollide(JPH::ObjectLayer inLayer1, JPH::BroadPhaseLayer inLayer2) const
{
    (void)inLayer2;
    return mh::collisionLayerCollidesWithAny(static_cast<int>(inLayer1));
}

bool ObjectPairFilter::ShouldCollide(JPH::ObjectLayer inObject1, JPH::ObjectLayer inObject2) const
{
    return mh::collisionLayersCollide(static_cast<int>(inObject1), static_cast<int>(inObject2));
}

} // namespace mh::physics
