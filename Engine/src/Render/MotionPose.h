#pragma once

#include "MostlyHarmless/Matrix4.h"
#include "Render/MotionKey.h"

#include <cstdint>
#include <cstring>
#include <iterator>
#include <unordered_map>
#include <vector>

namespace mh
{

// The skin palette each instance (MotionKey) had in an earlier frame, for the motion pass.
// A pose changes without the world matrix changing: the previous position of a skinned
// vertex is its bind position under the previous palette, so the motion pass needs that
// palette too, and a renderer keeps one of these per history it reads against.
class MotionPoses
{
public:
    // The palette kept for key, or null when none was kept or it had another bone count.
    const Matrix4* find(const MotionKey& key, std::uint32_t count) const
    {
        const auto found = m_entries.find(key);
        if (found == m_entries.end() || found->second.palette.size() != count)
        {
            return nullptr;
        }
        return found->second.palette.data();
    }

    // Keeps the palette for key, marked with stamp. The vector is reused from frame to
    // frame, so a character that stays does not allocate.
    void keep(const MotionKey& key, const Matrix4* palette, std::uint32_t count, std::uint64_t stamp)
    {
        Entry& entry = m_entries[key];
        entry.palette.assign(palette, palette + count);
        entry.stamp = stamp;
    }

    // Drops what was not kept with stamp: an instance that is gone, or not drawn this frame.
    void sweep(std::uint64_t stamp)
    {
        for (auto it = m_entries.begin(); it != m_entries.end();)
        {
            it = it->second.stamp == stamp ? std::next(it) : m_entries.erase(it);
        }
    }

    void clear() { m_entries.clear(); }
    std::size_t size() const { return m_entries.size(); }

private:
    struct Entry
    {
        std::vector<Matrix4> palette;
        std::uint64_t stamp = 0;
    };
    std::unordered_map<MotionKey, Entry, MotionKeyHash> m_entries;
};

// True when the two palettes hold the same matrices: the pose did not change.
inline bool samePose(const Matrix4* a, const Matrix4* b, std::uint32_t count)
{
    return std::memcmp(a, b, sizeof(Matrix4) * count) == 0;
}

} // namespace mh
