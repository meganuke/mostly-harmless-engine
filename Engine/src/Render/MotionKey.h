#pragma once

#include <cstdint>
#include <functional>

namespace mh
{

// One opaque instance. The pointer is the GameObject, not the shared mesh.
struct MotionKey
{
    const void* object = nullptr;
    std::uint32_t slot = 0;

    bool operator==(const MotionKey& other) const
    {
        return object == other.object && slot == other.slot;
    }
};

struct MotionKeyHash
{
    std::size_t operator()(const MotionKey& key) const
    {
        return std::hash<const void*>{}(key.object) ^ (static_cast<std::size_t>(key.slot) << 1);
    }
};

} // namespace mh
