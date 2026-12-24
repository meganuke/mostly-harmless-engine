#pragma once

// The small vector and rotation helpers the tail animator, the scene's wind and the chain
// skinning share. Internal to the engine.

#include "MostlyHarmless/Matrix4.h"
#include "MostlyHarmless/Node.h"
#include "MostlyHarmless/Quaternion.h"
#include "MostlyHarmless/SoftBody.h"
#include "MostlyHarmless/Vector3.h"

#include <algorithm>
#include <cmath>
#include <cstdint>

namespace mh::tail
{

constexpr float kPi = 3.14159265358979f;
constexpr float kDegrees = 180.f / kPi;
constexpr float kTiny = 1.0e-9f;

inline float clampTo(float value, float low, float high)
{
    return value < low ? low : (value > high ? high : value);
}

inline float clamp01(float value)
{
    return clampTo(value, 0.f, 1.f);
}

inline float mix(float a, float b, float t)
{
    return a + (b - a) * t;
}

inline vector3 mix(const vector3& a, const vector3& b, float t)
{
    return a + (b - a) * t;
}

inline bool isZero(const vector3& v)
{
    return v.x == 0.f && v.y == 0.f && v.z == 0.f;
}

inline vector3 scaled(const vector3& v, const vector3& by)
{
    return {v.x * by.x, v.y * by.y, v.z * by.z};
}

inline vector3 unscaled(const vector3& v, const vector3& by)
{
    const auto part = [](float value, float scale) { return std::fabs(scale) > 1.0e-8f ? value / scale : 0.f; };
    return {part(v.x, by.x), part(v.y, by.y), part(v.z, by.z)};
}

inline vector3 originOf(const Matrix4& world)
{
    return {world.m[12], world.m[13], world.m[14]};
}

inline vector3 transformPoint(const Matrix4& m, const vector3& p)
{
    return {
        m.m[0] * p.x + m.m[4] * p.y + m.m[8] * p.z + m.m[12],
        m.m[1] * p.x + m.m[5] * p.y + m.m[9] * p.z + m.m[13],
        m.m[2] * p.x + m.m[6] * p.y + m.m[10] * p.z + m.m[14]};
}

// Whether a matrix mirrors: a scale below zero on one axis, or on all three.
inline bool mirrors(const Matrix4& world)
{
    const vector3 x{world.m[0], world.m[1], world.m[2]};
    const vector3 y{world.m[4], world.m[5], world.m[6]};
    const vector3 z{world.m[8], world.m[9], world.m[10]};
    return dot(cross(x, y), z) < 0.f;
}

// How long each axis of a node is in the world. Of a matrix that mirrors the first is below
// zero: with rotationOf, which leaves the mirror out, it makes the matrix again.
inline vector3 worldScaleOf(const Matrix4& world)
{
    const float x = vector3{world.m[0], world.m[1], world.m[2]}.length();
    return {
        mirrors(world) ? -x : x,
        vector3{world.m[4], world.m[5], world.m[6]}.length(),
        vector3{world.m[8], world.m[9], world.m[10]}.length()};
}

// How a matrix turns, without its scale. Of one that mirrors, with its first axis the other
// way round, which is the sign worldScaleOf gives it.
inline quaternion rotationOf(const Matrix4& world)
{
    Matrix4 frame = softBodyFrame(world);
    if (mirrors(world))
    {
        frame.m[0] = -frame.m[0];
        frame.m[1] = -frame.m[1];
        frame.m[2] = -frame.m[2];
    }
    frame.m[12] = 0.f;
    frame.m[13] = 0.f;
    frame.m[14] = 0.f;
    return quaternion::fromMatrix(frame).normalized();
}

// How a node is turned in the world, without its scale.
inline quaternion worldRotation(const Node& node)
{
    return rotationOf(node.worldMatrix());
}

// A turn as it is seen under a parent whose first axis is mirrored, and back.
inline quaternion mirroredTurn(const quaternion& turn)
{
    return {turn.x, -turn.y, -turn.z, turn.w};
}

inline Matrix4 matrixOf(const vector3& position, const quaternion& rotation, const vector3& scale)
{
    return Matrix4::translation(position) * Matrix4::rotation(rotation) * Matrix4::scale(scale);
}

inline float quatDot(const quaternion& a, const quaternion& b)
{
    return a.x * b.x + a.y * b.y + a.z * b.z + a.w * b.w;
}

inline bool sameRotation(const quaternion& a, const quaternion& b)
{
    return a.x == b.x && a.y == b.y && a.z == b.z && a.w == b.w;
}

inline bool samePosition(const vector3& a, const vector3& b)
{
    return a.x == b.x && a.y == b.y && a.z == b.z;
}

// The shortest turn that takes the direction from to the direction to. Both of length one.
inline quaternion turnFromTo(const vector3& from, const vector3& to)
{
    const float cosine = dot(from, to);
    if (cosine < -0.9999f)
    {
        // Opposite: half a turn about any axis across from.
        vector3 axis = cross(from, std::fabs(from.x) < 0.9f ? vector3{1.f, 0.f, 0.f} : vector3{0.f, 1.f, 0.f});
        axis = axis.normalized();
        return quaternion{axis.x, axis.y, axis.z, 0.f};
    }
    const vector3 axis = cross(from, to);
    return quaternion{axis.x, axis.y, axis.z, 1.f + cosine}.normalized();
}

// The same for two vectors of any length; no turn when one of them has none.
inline quaternion turnBetween(const vector3& from, const vector3& to)
{
    const float a = from.length();
    const float b = to.length();
    if (a < kTiny || b < kTiny)
    {
        return quaternion::identity();
    }
    return turnFromTo(from / a, to / b);
}

// From a to b the short way round; t may leave 0..1.
inline quaternion blend(const quaternion& a, const quaternion& b, float t)
{
    const float sign = quatDot(a, b) < 0.f ? -1.f : 1.f;
    const float keep = 1.f - t;
    const quaternion mixed{
        a.x * keep + b.x * sign * t, a.y * keep + b.y * sign * t, a.z * keep + b.z * sign * t, a.w * keep + b.w * sign * t};
    const float size = quatDot(mixed, mixed);
    return size > kTiny ? mixed.normalized() : a;
}

// The angle between two rotations, in degrees.
inline float angleBetween(const quaternion& a, const quaternion& b)
{
    const float cosine = std::min(std::fabs(quatDot(a, b)), 1.f);
    return 2.f * std::acos(cosine) * kDegrees;
}

// From a toward b at an even pace, t of the way.
inline quaternion arc(const quaternion& a, const quaternion& b, float t)
{
    float cosine = quatDot(a, b);
    const float sign = cosine < 0.f ? -1.f : 1.f;
    cosine = std::min(cosine * sign, 1.f);
    if (cosine > 0.9995f)
    {
        return blend(a, b, t);
    }
    const float angle = std::acos(cosine);
    const float sine = std::sin(angle);
    const float keep = std::sin((1.f - t) * angle) / sine;
    const float take = std::sin(t * angle) / sine * sign;
    return quaternion{a.x * keep + b.x * take, a.y * keep + b.y * take, a.z * keep + b.z * take, a.w * keep + b.w * take}
        .normalized();
}

// From a toward b, by no more than so many degrees.
inline quaternion turnToward(const quaternion& a, const quaternion& b, float degrees)
{
    const float angle = angleBetween(a, b);
    if (angle <= degrees || angle < 1.0e-4f)
    {
        return b;
    }
    return arc(a, b, degrees / angle);
}

// A value that goes to its target like a spring that never passes it: it gathers speed and
// slows down on arriving, in about `time` seconds.
inline float ease(float current, float target, float& velocity, float time, float dt)
{
    time = std::max(time, 1.0e-4f);
    const float omega = 2.f / time;
    const float x = omega * dt;
    const float decay = 1.f / (1.f + x + 0.48f * x * x + 0.235f * x * x * x);
    const float away = current - target;
    const float step = (velocity + omega * away) * dt;
    velocity = (velocity - omega * step) * decay;
    float out = target + (away + step) * decay;
    if ((target - current > 0.f) == (out > target))
    {
        out = target;
        velocity = 0.f;
    }
    return out;
}

inline vector3 ease(const vector3& current, const vector3& target, vector3& velocity, float time, float dt)
{
    time = std::max(time, 1.0e-4f);
    const float omega = 2.f / time;
    const float x = omega * dt;
    const float decay = 1.f / (1.f + x + 0.48f * x * x + 0.235f * x * x * x);
    const vector3 away = current - target;
    const vector3 step = (velocity + away * omega) * dt;
    velocity = (velocity - step * omega) * decay;
    vector3 out = target + (away + step) * decay;
    if (dot(target - current, out - target) > 0.f)
    {
        out = target;
        velocity = {};
    }
    return out;
}

// The same for a rotation. velocity holds the speed of the four numbers.
inline quaternion ease(const quaternion& current, quaternion target, quaternion& velocity, float time, float dt)
{
    if (quatDot(current, target) < 0.f)
    {
        target = {-target.x, -target.y, -target.z, -target.w};
    }
    quaternion out{
        ease(current.x, target.x, velocity.x, time, dt),
        ease(current.y, target.y, velocity.y, time, dt),
        ease(current.z, target.z, velocity.z, time, dt),
        ease(current.w, target.w, velocity.w, time, dt)};
    const float size = std::sqrt(quatDot(out, out));
    if (size < 1.0e-6f)
    {
        velocity = {0.f, 0.f, 0.f, 0.f};
        return target;
    }
    out = {out.x / size, out.y / size, out.z / size, out.w / size};
    // The speed along the rotation itself only changes its length, which is put back to one.
    const float along = quatDot(velocity, out);
    velocity = {velocity.x - out.x * along, velocity.y - out.y * along, velocity.z - out.z * along, velocity.w - out.w * along};
    return out;
}

inline std::uint32_t lattice(int x, int y)
{
    std::uint32_t h = static_cast<std::uint32_t>(x) * 0x8da6b343u ^ static_cast<std::uint32_t>(y) * 0xd8163841u;
    h ^= h >> 13;
    h *= 0x85ebca6bu;
    h ^= h >> 16;
    return h;
}

inline float corner(int x, int y, float dx, float dy)
{
    static const float kWays[8][2] = {{1.f, 0.f},       {-1.f, 0.f},       {0.f, 1.f},         {0.f, -1.f},
                                      {0.7071f, 0.7071f}, {-0.7071f, 0.7071f}, {0.7071f, -0.7071f}, {-0.7071f, -0.7071f}};
    const float* way = kWays[lattice(x, y) & 7u];
    return way[0] * dx + way[1] * dy;
}

// Smooth noise over a plane: about -1 to 1, and 0 at whole numbers.
inline float noise2(float x, float y)
{
    const float fx = std::floor(x);
    const float fy = std::floor(y);
    const int ix = static_cast<int>(fx);
    const int iy = static_cast<int>(fy);
    const float dx = x - fx;
    const float dy = y - fy;
    const auto curve = [](float t) { return t * t * t * (t * (t * 6.f - 15.f) + 10.f); };
    const float u = curve(dx);
    const float v = curve(dy);
    const float low = mix(corner(ix, iy, dx, dy), corner(ix + 1, iy, dx - 1.f, dy), u);
    const float high = mix(corner(ix, iy + 1, dx, dy - 1.f), corner(ix + 1, iy + 1, dx - 1.f, dy - 1.f), u);
    return mix(low, high, v) * 1.4142f;
}

// The turn from a to b made t times as large, about the same axis, up to half a turn.
inline quaternion scaleTurn(const quaternion& a, const quaternion& b, float t)
{
    quaternion turn = (b * a.conjugated()).normalized();
    if (turn.w < 0.f)
    {
        turn = {-turn.x, -turn.y, -turn.z, -turn.w};
    }
    const vector3 axis{turn.x, turn.y, turn.z};
    const float sine = axis.length();
    if (sine < 1.0e-6f)
    {
        return b;
    }
    const float angle = 2.f * std::atan2(sine, turn.w) * kDegrees;
    return (quaternion::fromAxisAngle(axis / sine, clampTo(angle * t, -180.f, 180.f)) * a).normalized();
}

// How far a rotation turns about an axis of length one, in degrees, -180 to 180.
inline float turnAbout(const quaternion& turn, const vector3& axis)
{
    const float along = turn.x * axis.x + turn.y * axis.y + turn.z * axis.z;
    if (along * along + turn.w * turn.w < 1.0e-12f)
    {
        return 0.f;
    }
    const float angle = 2.f * std::atan2(along, turn.w) * kDegrees;
    return angle > 180.f ? angle - 360.f : (angle < -180.f ? angle + 360.f : angle);
}

} // namespace mh::tail
