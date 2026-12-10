#pragma once

#include "MostlyHarmless/Api.h"
#include "MostlyHarmless/Vector3.h"

#include <cstdint>
#include <functional>
#include <string>
#include <unordered_map>
#include <utility>
#include <variant>
#include <vector>

namespace mh
{

class Node;

// What an event carries: a few values by name. Built where the event is published and read
// by the handlers during that publish; a handler that wants a value later copies it.
//   node->local().publish("hit", EventArgs().set("damage", 12).set("from", attacker));
//   node->local().subscribe("hit", [](const EventArgs& args) { int d = args.getInt("damage"); });
// A getter gives its fallback when the name is missing or holds another kind of value.
// A number converts: getFloat reads an int, getInt truncates a float.
class EventArgs
{
public:
    using Value = std::variant<bool, int, float, std::string, vector3, Node*>;

    EventArgs& set(const std::string& name, bool value) { return put(name, Value{value}); }
    EventArgs& set(const std::string& name, int value) { return put(name, Value{value}); }
    EventArgs& set(const std::string& name, float value) { return put(name, Value{value}); }
    EventArgs& set(const std::string& name, double value) { return put(name, Value{static_cast<float>(value)}); }
    EventArgs& set(const std::string& name, const std::string& value) { return put(name, Value{value}); }
    // Without it a string literal would be taken as a bool.
    EventArgs& set(const std::string& name, const char* value)
    {
        return put(name, Value{std::string(value ? value : "")});
    }
    EventArgs& set(const std::string& name, const vector3& value) { return put(name, Value{value}); }
    // The node must outlive the publish: handlers run before publish returns.
    EventArgs& set(const std::string& name, Node* value) { return put(name, Value{value}); }

    bool has(const std::string& name) const { return find(name) != nullptr; }
    bool empty() const { return m_values.empty(); }
    std::size_t size() const { return m_values.size(); }
    // Names in the order they were set, for a handler that lists them.
    const std::string& nameAt(std::size_t index) const { return m_values[index].first; }
    const Value& valueAt(std::size_t index) const { return m_values[index].second; }

    bool getBool(const std::string& name, bool fallback = false) const
    {
        const Value* value = find(name);
        if (!value)
        {
            return fallback;
        }
        if (const bool* flag = std::get_if<bool>(value))
        {
            return *flag;
        }
        if (const int* whole = std::get_if<int>(value))
        {
            return *whole != 0;
        }
        return fallback;
    }

    int getInt(const std::string& name, int fallback = 0) const
    {
        const Value* value = find(name);
        if (!value)
        {
            return fallback;
        }
        if (const int* whole = std::get_if<int>(value))
        {
            return *whole;
        }
        if (const float* number = std::get_if<float>(value))
        {
            return static_cast<int>(*number);
        }
        if (const bool* flag = std::get_if<bool>(value))
        {
            return *flag ? 1 : 0;
        }
        return fallback;
    }

    float getFloat(const std::string& name, float fallback = 0.f) const
    {
        const Value* value = find(name);
        if (!value)
        {
            return fallback;
        }
        if (const float* number = std::get_if<float>(value))
        {
            return *number;
        }
        if (const int* whole = std::get_if<int>(value))
        {
            return static_cast<float>(*whole);
        }
        return fallback;
    }

    std::string getString(const std::string& name, const std::string& fallback = {}) const
    {
        const Value* value = find(name);
        const std::string* text = value ? std::get_if<std::string>(value) : nullptr;
        return text ? *text : fallback;
    }

    vector3 getVector3(const std::string& name, const vector3& fallback = {}) const
    {
        const Value* value = find(name);
        const vector3* vector = value ? std::get_if<vector3>(value) : nullptr;
        return vector ? *vector : fallback;
    }

    Node* getNode(const std::string& name) const
    {
        const Value* value = find(name);
        Node* const* node = value ? std::get_if<Node*>(value) : nullptr;
        return node ? *node : nullptr;
    }

private:
    EventArgs& put(const std::string& name, Value value)
    {
        for (auto& entry : m_values)
        {
            if (entry.first == name)
            {
                entry.second = std::move(value);
                return *this;
            }
        }
        m_values.emplace_back(name, std::move(value));
        return *this;
    }

    const Value* find(const std::string& name) const
    {
        for (const auto& entry : m_values)
        {
            if (entry.first == name)
            {
                return &entry.second;
            }
        }
        return nullptr;
    }

    // A handful at most: a list is searched faster than a map is built.
    std::vector<std::pair<std::string, Value>> m_values;
};

// String-id event bus (local Node mailbox or Scene global).
// Handlers are invoked synchronously during publish(), in subscribe order.
// Re-entrancy: publish snapshots the matching handler list before invoke, so
// subscribe/unsubscribe/publish from a handler is safe against iterator invalidation
// of the *current* publish (new subscribers do not run until a later publish).
// Hash collisions: ids are compared by std::hash<std::string> only; distinct strings
// that collide share a channel (documented risk; rare for FNV/std::hash in practice).
//
// An event may carry values (EventArgs). The two kinds of handler mix freely on one id: a
// handler that takes no arguments also runs when the event carries some, and one that takes
// them gets an empty EventArgs from a publish without.
class MH_API EventBus
{
public:
    using Handler = std::function<void()>;
    using ArgsHandler = std::function<void(const EventArgs&)>;
    using Subscription = std::uint64_t; // 0 = invalid

    Subscription subscribe(const std::string& id, Handler handler);
    Subscription subscribe(const std::string& id, ArgsHandler handler);
    // Safe if already gone / double-unsubscribe.
    void unsubscribe(Subscription sub);
    void publish(const std::string& id);
    void publish(const std::string& id, const EventArgs& args);
    void clear(); // drop all

private:
    struct Entry
    {
        Subscription id = 0;
        ArgsHandler handler;
    };

    static std::size_t hashId(const std::string& id);

    std::unordered_map<std::size_t, std::vector<Entry>> m_channels;
    Subscription m_next = 1;
};

} // namespace mh
