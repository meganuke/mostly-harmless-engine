#include "MostlyHarmless/StateMachine.h"

namespace mh
{
namespace
{

float edgeNumber(float value)
{
    if (!(value >= 0.f))
    {
        return 0.f;
    }
    return value;
}

} // namespace

void StateMachine::setRelation(const std::string& from, const std::string& event, const std::string& to, float value)
{
    if (from.empty() || event.empty() || to.empty())
    {
        return;
    }
    m_edges[Key{from, event}] = Edge{to, edgeNumber(value)};
}

void StateMachine::setAnyRelation(const std::string& event, const std::string& to, float value)
{
    if (event.empty() || to.empty())
    {
        return;
    }
    m_any[event] = Edge{to, edgeNumber(value)};
}

void StateMachine::setState(const std::string& state)
{
    if (state.empty())
    {
        return;
    }
    m_state = state;
    m_edgeValue = 0.f;
}

bool StateMachine::onEvent(const std::string& event)
{
    if (event.empty())
    {
        return false;
    }
    const Edge* edge = nullptr;
    const auto specific = m_edges.find(Key{m_state, event});
    if (specific != m_edges.end())
    {
        edge = &specific->second;
    }
    else
    {
        const auto any = m_any.find(event);
        if (any != m_any.end())
        {
            edge = &any->second;
        }
    }
    if (!edge || edge->to == m_state)
    {
        return false;
    }
    m_state = edge->to;
    m_edgeValue = edge->value;
    return true;
}

} // namespace mh
