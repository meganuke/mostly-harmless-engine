#pragma once

#include "MostlyHarmless/Frustum.h"
#include "MostlyHarmless/Matrix4.h"
#include "MostlyHarmless/Vector3.h"

#include <cstdint>
#include <cstddef>
#include <cstring>
#include <unordered_map>

namespace mh
{

// One previous result can hide a mesh. The camera must still be close to the
// pose that issued the query, or a fast orbit would drop a mesh that is now visible.
inline constexpr float kOcclusionCameraMoveMeters = 0.5f;
inline constexpr float kOcclusionCameraAlign = 0.998f;
// One query per opaque mesh. A station of a few thousand pieces fits.
// Past this cap the farthest boxes are tested; a stored result is kept.
inline constexpr std::uint32_t kMaxOcclusionQueries = 4096;

// A stored result is ignored once it is this many frames old. Every visible draw is
// queried each frame (up to the cap), so a live result is never older than the GPU lag.
inline constexpr std::uint64_t kOcclusionMaxAgeFrames = 8;
// A mesh may drift this far outside the box that tested occluded and still be hidden.
inline constexpr float kOcclusionBoundsSlack = 1.0e-3f;

// Identity of one occlusion-tested draw. A draw submitted by a GameObject is keyed by that
// object and its material slot, so a moving object keeps its key and its slot. A draw with
// no owner falls back to the mesh and the exact world matrix.
struct OcclusionKey
{
    const void* owner = nullptr;
    std::uint64_t worldHash = 0;
    std::uint32_t slot = 0;
    std::uint32_t indexOffset = 0;
    std::uint32_t indexCount = 0;

    bool operator==(const OcclusionKey& other) const
    {
        return owner == other.owner && worldHash == other.worldHash && slot == other.slot &&
               indexOffset == other.indexOffset && indexCount == other.indexCount;
    }
};

struct OcclusionKeyHash
{
    std::size_t operator()(const OcclusionKey& key) const
    {
        std::uint64_t h = static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(key.owner));
        auto mix = [&h](std::uint64_t value) {
            h ^= value + 0x9e3779b97f4a7c15ull + (h << 6) + (h >> 2);
        };
        mix(key.worldHash);
        mix(key.slot);
        mix((static_cast<std::uint64_t>(key.indexOffset) << 32) | key.indexCount);
        return static_cast<std::size_t>(h);
    }
};

inline OcclusionKey makeOcclusionKey(
    const void* owner,
    std::uint32_t slot,
    const void* mesh,
    const Matrix4& world,
    std::uint32_t indexOffset,
    std::uint32_t indexCount)
{
    OcclusionKey key;
    key.indexOffset = indexOffset;
    key.indexCount = indexCount;
    if (owner)
    {
        key.owner = owner;
        key.slot = slot;
        return key;
    }
    key.owner = mesh;
    // FNV-1a over the matrix bytes. Same matrix, same key.
    std::uint64_t h = 1469598103934665603ull;
    const auto* bytes = reinterpret_cast<const unsigned char*>(world.m);
    for (std::size_t i = 0; i < sizeof(world.m); ++i)
    {
        h = (h ^ bytes[i]) * 1099511628211ull;
    }
    key.worldHash = h;
    return key;
}

inline bool aabbInsideWithSlack(const Aabb& inner, const Aabb& outer, float slack)
{
    if (inner.empty || outer.empty)
    {
        return false;
    }
    return inner.min.x >= outer.min.x - slack && inner.min.y >= outer.min.y - slack &&
           inner.min.z >= outer.min.z - slack && inner.max.x <= outer.max.x + slack &&
           inner.max.y <= outer.max.y + slack && inner.max.z <= outer.max.z + slack;
}

inline bool occlusionCameraClose(
    const vector3& thenPos,
    const vector3& thenAxis,
    const vector3& nowPos,
    const vector3& nowAxis)
{
    const vector3 delta = nowPos - thenPos;
    if (delta.lengthSquared() > kOcclusionCameraMoveMeters * kOcclusionCameraMoveMeters)
    {
        return false;
    }
    const float thenLen = thenAxis.length();
    const float nowLen = nowAxis.length();
    if (thenLen <= 1.0e-6f || nowLen <= 1.0e-6f)
    {
        return false;
    }
    return dot(thenAxis, nowAxis) / (thenLen * nowLen) >= kOcclusionCameraAlign;
}

// A stored occluded result keeps hiding the mesh while the next query is in flight.
// A missing result draws. The camera must still be near the pose that produced the result.
inline bool occlusionSkipsBaseDraw(bool hasResult, bool occluded, bool cameraClose)
{
    return hasResult && occluded && cameraClose;
}

inline float occlusionCenterDistanceSquared(const vector3& camera, const Aabb& box)
{
    const vector3 center = (box.min + box.max) * 0.5f;
    const vector3 delta = center - camera;
    return delta.x * delta.x + delta.y * delta.y + delta.z * delta.z;
}

// A flat box can miss the rasterizer. Padding only makes the test more conservative.
inline void padOcclusionAxis(float& lo, float& hi)
{
    constexpr float kMinExtent = 0.02f;
    if (hi - lo >= kMinExtent)
    {
        return;
    }
    const float mid = (lo + hi) * 0.5f;
    lo = mid - kMinExtent * 0.5f;
    hi = mid + kMinExtent * 0.5f;
}

inline void padOcclusionAabb(Aabb& box)
{
    if (box.empty)
    {
        return;
    }
    padOcclusionAxis(box.min.x, box.max.x);
    padOcclusionAxis(box.min.y, box.max.y);
    padOcclusionAxis(box.min.z, box.max.z);
}

// How far the tested box stands out from the mesh's own box, on every side. The box of a
// slab, a wall or a crate lies on the faces of the mesh itself: tested at the same depth,
// the mesh hides its own box, is skipped, uncovers the box, and is drawn again, every few
// frames. The margin grows with the distance, as the depth of one pixel does.
inline constexpr float kOcclusionMarginMeters = 0.02f;
inline constexpr float kOcclusionMarginPerMeter = 0.001f;

inline float occlusionMargin(const vector3& camera, const Aabb& box)
{
    if (box.empty)
    {
        return 0.f;
    }
    const float dx = camera.x < box.min.x ? box.min.x - camera.x : (camera.x > box.max.x ? camera.x - box.max.x : 0.f);
    const float dy = camera.y < box.min.y ? box.min.y - camera.y : (camera.y > box.max.y ? camera.y - box.max.y : 0.f);
    const float dz = camera.z < box.min.z ? box.min.z - camera.z : (camera.z > box.max.z ? camera.z - box.max.z : 0.f);
    const float away = kOcclusionMarginPerMeter * (dx + dy + dz);
    return away > kOcclusionMarginMeters ? away : kOcclusionMarginMeters;
}

// The box a query rasterizes: never flat, and clear of the mesh's own faces.
inline void padOcclusionAabb(Aabb& box, const vector3& camera)
{
    if (box.empty)
    {
        return;
    }
    padOcclusionAabb(box);
    const float margin = occlusionMargin(camera, box);
    box.min.x -= margin;
    box.min.y -= margin;
    box.min.z -= margin;
    box.max.x += margin;
    box.max.y += margin;
    box.max.z += margin;
}

// A camera inside the tested box, or this close to it, does not test the mesh and always
// draws it. Inside, every face of the box is behind the mesh's own depth. Just outside, the
// face of the box next to the camera is cut away by the near plane and only the faces behind
// the mesh are left.
inline constexpr float kOcclusionCameraNearMeters = 1.f;

inline bool occlusionCameraTooClose(const vector3& camera, const Aabb& box)
{
    if (box.empty)
    {
        return false;
    }
    const float dx = camera.x < box.min.x ? box.min.x - camera.x : (camera.x > box.max.x ? camera.x - box.max.x : 0.f);
    const float dy = camera.y < box.min.y ? box.min.y - camera.y : (camera.y > box.max.y ? camera.y - box.max.y : 0.f);
    const float dz = camera.z < box.min.z ? box.min.z - camera.z : (camera.z > box.max.z ? camera.z - box.max.z : 0.f);
    const float reach = occlusionMargin(camera, box) + kOcclusionCameraNearMeters;
    return dx * dx + dy * dy + dz * dz <= reach * reach;
}

// Occluded results by draw identity. Only occluded results are kept: a visible result
// erases its entry, and a missing entry always draws. O(1) per draw lookup.
class OcclusionResults
{
public:
    // Once per frame, before draws ask hides().
    void beginFrame()
    {
        ++m_frame;
        if ((m_frame & 63u) == 0u)
        {
            prune();
        }
    }

    // A finished query. queryBox is the padded box that was rasterized; the camera pose is
    // the one that issued the query.
    void store(
        const OcclusionKey& key,
        bool occluded,
        const Aabb& queryBox,
        const vector3& cameraPos,
        const vector3& cameraAxis)
    {
        if (!occluded)
        {
            m_entries.erase(key);
            return;
        }
        Entry& entry = m_entries[key];
        entry.box = queryBox;
        entry.cameraPos = cameraPos;
        entry.cameraAxis = cameraAxis;
        entry.frame = m_frame;
    }

    // True when a recent query found this draw occluded, the camera is still near the pose
    // that issued it, and the draw has not left the tested box (a moving object).
    bool hides(const OcclusionKey& key, const Aabb& worldBounds, const vector3& cameraPos, const vector3& cameraAxis)
        const
    {
        const auto found = m_entries.find(key);
        if (found == m_entries.end())
        {
            return false;
        }
        const Entry& entry = found->second;
        if (m_frame - entry.frame > kOcclusionMaxAgeFrames)
        {
            return false;
        }
        if (!aabbInsideWithSlack(worldBounds, entry.box, kOcclusionBoundsSlack))
        {
            return false;
        }
        return occlusionSkipsBaseDraw(
            true, true, occlusionCameraClose(entry.cameraPos, entry.cameraAxis, cameraPos, cameraAxis));
    }

    void clear() { m_entries.clear(); }
    std::size_t size() const { return m_entries.size(); }

private:
    struct Entry
    {
        Aabb box;
        vector3 cameraPos{};
        vector3 cameraAxis{};
        std::uint64_t frame = 0;
    };

    // Drops results nobody refreshed: destroyed objects, objects out of view.
    void prune()
    {
        for (auto it = m_entries.begin(); it != m_entries.end();)
        {
            if (m_frame - it->second.frame > kOcclusionMaxAgeFrames)
            {
                it = m_entries.erase(it);
            }
            else
            {
                ++it;
            }
        }
    }

    std::unordered_map<OcclusionKey, Entry, OcclusionKeyHash> m_entries;
    std::uint64_t m_frame = 0;
};

} // namespace mh
