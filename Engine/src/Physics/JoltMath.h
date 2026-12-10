#pragma once

#include <Jolt/Jolt.h>

#include <Jolt/Math/Quat.h>
#include <Jolt/Math/Vec3.h>

#include "MostlyHarmless/Quaternion.h"
#include "MostlyHarmless/Vector3.h"

namespace mh::physics
{

inline JPH::Vec3 toJolt(const mh::vector3& v)
{
    return JPH::Vec3(v.x, v.y, v.z);
}

inline mh::vector3 fromJolt(JPH::Vec3Arg v)
{
    return {v.GetX(), v.GetY(), v.GetZ()};
}

inline JPH::Quat toJolt(const mh::quaternion& q)
{
    return JPH::Quat(q.x, q.y, q.z, q.w);
}

inline mh::quaternion fromJolt(JPH::QuatArg q)
{
    return {q.GetX(), q.GetY(), q.GetZ(), q.GetW()};
}

inline JPH::RVec3 toJoltR(const mh::vector3& v)
{
    return JPH::RVec3(v.x, v.y, v.z);
}

} // namespace mh::physics
