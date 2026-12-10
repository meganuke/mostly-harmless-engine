#pragma once

#include <Jolt/Jolt.h>

#include "MostlyHarmless/Layer.h"

#include <Jolt/Physics/Collision/BroadPhase/BroadPhaseLayer.h>
#include <Jolt/Physics/Collision/ObjectLayer.h>

#include <cstdint>

namespace mh::physics
{

constexpr JPH::ObjectLayer kObjectLayerCount = mh::kMaxCollisionLayers;
constexpr JPH::BroadPhaseLayer kBroadPhaseNonMoving{0};
constexpr JPH::BroadPhaseLayer kBroadPhaseMoving{1};
constexpr JPH::uint kBroadPhaseCount = 2;

JPH::ObjectLayer objectLayerFromMask(std::uint32_t mask);

// Jolt asks for a broadphase layer from the object layer alone, then caches it on the body.
// Default and Environment follow the motion flag set immediately before that body is created.
class BroadPhaseLayers final : public JPH::BroadPhaseLayerInterface
{
public:
    JPH::uint GetNumBroadPhaseLayers() const override;
    JPH::BroadPhaseLayer GetBroadPhaseLayer(JPH::ObjectLayer inLayer) const override;

    void setMotionMoving(bool moving) { m_motionMoving = moving; }

private:
    bool m_motionMoving = false;
};

class ObjectVsBroadPhaseFilter final : public JPH::ObjectVsBroadPhaseLayerFilter
{
public:
    bool ShouldCollide(JPH::ObjectLayer inLayer1, JPH::BroadPhaseLayer inLayer2) const override;
};

class ObjectPairFilter final : public JPH::ObjectLayerPairFilter
{
public:
    bool ShouldCollide(JPH::ObjectLayer inObject1, JPH::ObjectLayer inObject2) const override;
};

} // namespace mh::physics
