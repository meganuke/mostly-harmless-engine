#include "MostlyHarmless/EventBus.h"

#include <utility>

namespace mh
{

std::size_t EventBus::hashId(const std::string& id)
{
    return std::hash<std::string>{}(id);
}

EventBus::Subscription EventBus::subscribe(const std::string& id, Handler handler)
{
    if (!handler)
    {
        return 0;
    }
    return subscribe(id, ArgsHandler{[plain = std::move(handler)](const EventArgs&) { plain(); }});
}

EventBus::Subscription EventBus::subscribe(const std::string& id, ArgsHandler handler)
{
    if (!handler)
    {
        return 0;
    }

    const Subscription sub = m_next++;
    if (m_next == 0)
    {
        m_next = 1; // skip invalid
    }

    Entry entry;
    entry.id = sub;
    entry.handler = std::move(handler);
    m_channels[hashId(id)].push_back(std::move(entry));
    return sub;
}

void EventBus::unsubscribe(Subscription sub)
{
    if (sub == 0)
    {
        return;
    }

    for (auto channelIt = m_channels.begin(); channelIt != m_channels.end(); ++channelIt)
    {
        auto& entries = channelIt->second;
        for (auto it = entries.begin(); it != entries.end(); ++it)
        {
            if (it->id == sub)
            {
                entries.erase(it);
                if (entries.empty())
                {
                    m_channels.erase(channelIt);
                }
                return;
            }
        }
    }
}

void EventBus::publish(const std::string& id)
{
    publish(id, EventArgs{});
}

void EventBus::publish(const std::string& id, const EventArgs& args)
{
    const auto channelIt = m_channels.find(hashId(id));
    if (channelIt == m_channels.end())
    {
        return;
    }

    // Snapshot so subscribe/unsubscribe during invoke cannot invalidate iteration.
    const std::vector<Entry> snapshot = channelIt->second;
    for (const Entry& entry : snapshot)
    {
        if (entry.handler)
        {
            entry.handler(args);
        }
    }
}

void EventBus::clear()
{
    m_channels.clear();
}

} // namespace mh
