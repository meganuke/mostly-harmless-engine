#pragma once

#include "MostlyHarmless/Api.h"

#include <string>
#include <unordered_map>

namespace mh
{

// (state, event) -> state. A missing event leaves the current state.
// An edge with an empty "from" is not stored: use setAnyRelation for that.
// A per-state edge wins over the any-state edge for the same event.
// edgeValue is whatever the caller stored on the edge that last moved.
// setState clears it. The machine does not interpret that number.
class MH_API StateMachine
{
public:
    void setRelation(const std::string& from, const std::string& event, const std::string& to, float value = 0.f);
    void setAnyRelation(const std::string& event, const std::string& to, float value = 0.f);

    // Forced jump. Used when a character appears or a graph resets.
    void setState(const std::string& state);
    const std::string& state() const { return m_state; }
    float edgeValue() const { return m_edgeValue; }

    // False when the event has no edge, or the edge names the current state.
    bool onEvent(const std::string& event);

private:
    struct Edge
    {
        std::string to;
        float value = 0.f;
    };
    struct Key
    {
        std::string from;
        std::string event;
        bool operator==(const Key& other) const { return from == other.from && event == other.event; }
    };
    struct KeyHash
    {
        std::size_t operator()(const Key& key) const
        {
            const std::size_t from = std::hash<std::string>{}(key.from);
            const std::size_t event = std::hash<std::string>{}(key.event);
            return from ^ (event + 0x9e3779b9u + (from << 6) + (from >> 2));
        }
    };

    std::unordered_map<Key, Edge, KeyHash> m_edges;
    std::unordered_map<std::string, Edge> m_any;
    std::string m_state;
    float m_edgeValue = 0.f;
};

} // namespace mh
