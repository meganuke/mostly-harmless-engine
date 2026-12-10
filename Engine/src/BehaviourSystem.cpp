#include "MostlyHarmless/BehaviourSystem.h"

#include "MostlyHarmless/Log.h"
#include "MostlyHarmless/Node.h"

#include <algorithm>
#include <atomic>
#include <cstring>
#include <unordered_map>
#include <vector>

namespace mh
{
namespace
{

struct BehaviourIndex
{
    std::unordered_map<Node*, std::vector<Behaviour*>> byNode;
};

std::unordered_map<const BehaviourSystem*, BehaviourIndex>& behaviourIndexes()
{
    static std::unordered_map<const BehaviourSystem*, BehaviourIndex> indexes;
    return indexes;
}

} // namespace

BehaviourSystem::~BehaviourSystem()
{
    behaviourIndexes().erase(this);
}

void BehaviourSystem::indexAdd(Behaviour* behaviour)
{
    if (!behaviour || !behaviour->m_node)
    {
        return;
    }
    behaviourIndexes()[this].byNode[behaviour->m_node].push_back(behaviour);
}

void BehaviourSystem::indexRemove(Behaviour* behaviour)
{
    if (!behaviour || !behaviour->m_node)
    {
        return;
    }
    const auto system = behaviourIndexes().find(this);
    if (system == behaviourIndexes().end())
    {
        return;
    }
    const auto list = system->second.byNode.find(behaviour->m_node);
    if (list == system->second.byNode.end())
    {
        return;
    }
    std::vector<Behaviour*>& behaviours = list->second;
    behaviours.erase(std::remove(behaviours.begin(), behaviours.end(), behaviour), behaviours.end());
    if (!behaviours.empty())
    {
        return;
    }
    system->second.byNode.erase(list);
    if (system->second.byNode.empty())
    {
        behaviourIndexes().erase(system);
    }
}

namespace
{

// Tick callbacks run on the calling thread. clearWorld / eraseDead can drop the
// behaviour that is still on that stack (a reload from onUpdate, onLateUpdate, or
// onFixedUpdate). The unique_ptr stays here until the outermost tick of that system
// returns, so the callback can finish on a live object. No BehaviourSystem member:
// Game and the editor embed the system by value.
struct TickFrame
{
    BehaviourSystem* system = nullptr;
    Behaviour* behaviour = nullptr;
};

struct HeldBehaviour
{
    BehaviourSystem* system = nullptr;
    std::unique_ptr<Behaviour> behaviour;
};

thread_local std::vector<TickFrame> g_tickStack;
thread_local std::vector<HeldBehaviour> g_heldBehaviours;
thread_local bool g_deferNodeStarts = false;
// The editor's process: no behaviour callback runs. Not per system, because a scene load
// builds its behaviours in a system of its own, on another thread.
std::atomic<bool> g_editOnly{false};

bool tickOwns(const BehaviourSystem* system, const Behaviour* behaviour)
{
    for (const TickFrame& frame : g_tickStack)
    {
        if (frame.system == system && frame.behaviour == behaviour)
        {
            return true;
        }
    }
    return false;
}

void deferIfBusy(BehaviourSystem* system, std::unique_ptr<Behaviour>& slot)
{
    if (!slot || !tickOwns(system, slot.get()))
    {
        return;
    }
    g_heldBehaviours.push_back(HeldBehaviour{system, std::move(slot)});
}

void flushHeld(BehaviourSystem* system)
{
    for (const TickFrame& frame : g_tickStack)
    {
        if (frame.system == system)
        {
            return;
        }
    }
    for (auto it = g_heldBehaviours.begin(); it != g_heldBehaviours.end();)
    {
        if (it->system == system)
        {
            it = g_heldBehaviours.erase(it);
        }
        else
        {
            ++it;
        }
    }
}

void callTick(BehaviourSystem* system, Behaviour* behaviour, void (Behaviour::*method)(float), float dt)
{
    g_tickStack.push_back(TickFrame{system, behaviour});
    struct Guard
    {
        BehaviourSystem* system = nullptr;
        ~Guard()
        {
            if (!g_tickStack.empty())
            {
                g_tickStack.pop_back();
            }
            flushHeld(system);
        }
    } guard{system};
    (behaviour->*method)(dt);
}

} // namespace

Behaviour* BehaviourSystem::addFromRegistry(const char* typeId, Node* node, const BehaviourCreateContext& ctx)
{
    return addFromRegistry(typeId, node, ctx, nlohmann::json::object());
}

Behaviour* BehaviourSystem::addFromRegistry(
    const char* typeId,
    Node* node,
    const BehaviourCreateContext& ctx,
    const nlohmann::json& fieldsJson)
{
    if (!typeId || !typeId[0])
    {
        return nullptr;
    }
    const BehaviourDesc* desc = BehaviourRegistry::instance().find(typeId);
    if (!desc)
    {
        return nullptr;
    }
    if (desc->sessionOnly)
    {
        logInfo("Behaviour '%s' is session-only and was not attached to a node", typeId);
        return nullptr;
    }
    Behaviour* created = BehaviourRegistry::instance().create(typeId, ctx);
    if (!created)
    {
        return nullptr;
    }
    auto behaviour = std::unique_ptr<Behaviour>(created);
    Behaviour* raw = behaviour.get();
    raw->m_node = node;
    raw->m_scope = BehaviourScope::World;
    raw->m_alive = true;
    raw->m_typeId = typeId;
    if (fieldsJson.is_object())
    {
        raw->m_sourceJson = fieldsJson;
    }
    BehaviourRegistry::applyFields(*raw, *desc, fieldsJson);
    m_world.push_back(std::move(behaviour));
    indexAdd(raw);
    if (!g_deferNodeStarts && node && node->activeInHierarchy())
    {
        finishStart(raw);
    }
    return raw;
}

void BehaviourSystem::setEditOnly(bool editOnly)
{
    g_editOnly.store(editOnly);
}

bool BehaviourSystem::editOnly()
{
    return g_editOnly.load();
}

bool BehaviourSystem::exchangeDeferNodeStarts(bool defer)
{
    const bool previous = g_deferNodeStarts;
    g_deferNodeStarts = defer;
    return previous;
}

void BehaviourSystem::startLoadedWorld()
{
    for (std::size_t i = 0; i < m_world.size(); ++i)
    {
        Behaviour* behaviour = m_world[i].get();
        if (!behaviour || !behaviour->alive() || behaviour->m_started)
        {
            continue;
        }
        if (!behaviour->m_node || !behaviour->m_node->activeInHierarchy())
        {
            continue;
        }
        finishStart(behaviour);
    }
}

void BehaviourSystem::startNode(Node* node)
{
    if (!node || !node->activeInHierarchy())
    {
        return;
    }
    const auto system = behaviourIndexes().find(this);
    if (system == behaviourIndexes().end())
    {
        return;
    }
    const auto list = system->second.byNode.find(node);
    if (list == system->second.byNode.end())
    {
        return;
    }
    const std::vector<Behaviour*> pending = list->second;
    for (Behaviour* behaviour : pending)
    {
        if (!behaviour || !behaviour->alive() || behaviour->m_started || behaviour->m_node != node)
        {
            continue;
        }
        finishStart(behaviour);
    }
}

void BehaviourSystem::noteHierarchy(Node* node, bool inHierarchy)
{
    if (!node)
    {
        return;
    }
    const auto system = behaviourIndexes().find(this);
    if (system == behaviourIndexes().end())
    {
        return;
    }
    const auto list = system->second.byNode.find(node);
    if (list == system->second.byNode.end())
    {
        return;
    }
    const std::vector<Behaviour*> pending = list->second;
    for (Behaviour* behaviour : pending)
    {
        if (!behaviour || !behaviour->alive() || behaviour->m_node != node)
        {
            continue;
        }
        if (inHierarchy)
        {
            if (behaviour->m_inHierarchy)
            {
                continue;
            }
            behaviour->m_inHierarchy = true;
            if (!g_editOnly.load())
            {
                behaviour->onEnable();
            }
        }
        else if (behaviour->m_inHierarchy)
        {
            behaviour->m_inHierarchy = false;
            if (!g_editOnly.load())
            {
                behaviour->onDisable();
            }
        }
    }
}

void BehaviourSystem::finishStart(Behaviour* behaviour)
{
    // In the editor a behaviour is never started: it holds its fields and nothing else.
    if (!behaviour || behaviour->m_started || g_editOnly.load())
    {
        return;
    }
    if (behaviour->m_node && behaviour->m_node->activeInHierarchy() && !behaviour->m_inHierarchy)
    {
        behaviour->m_inHierarchy = true;
        behaviour->onEnable();
        if (!behaviour->alive())
        {
            return;
        }
    }
    behaviour->m_started = true;
    behaviour->onStart();
    if (!behaviour->alive() || !m_worldReady || behaviour->m_worldReadyDelivered)
    {
        return;
    }
    behaviour->m_worldReadyDelivered = true;
    behaviour->onWorldReady();
}

void BehaviourSystem::setWorldReady(bool ready)
{
    if (!ready)
    {
        m_worldReady = false;
        for (auto& behaviour : m_session)
        {
            if (behaviour)
            {
                behaviour->m_worldReadyDelivered = false;
            }
        }
        for (auto& behaviour : m_world)
        {
            if (behaviour)
            {
                behaviour->m_worldReadyDelivered = false;
            }
        }
        return;
    }
    if (m_worldReady)
    {
        return;
    }
    m_worldReady = true;
    deliverWorldReady();
}

void BehaviourSystem::deliverWorldReady()
{
    std::vector<Behaviour*> pending;
    auto collect = [&pending](std::vector<std::unique_ptr<Behaviour>>& list) {
        for (auto& behaviour : list)
        {
            if (behaviour && behaviour->alive() && behaviour->m_started && !behaviour->m_worldReadyDelivered)
            {
                pending.push_back(behaviour.get());
            }
        }
    };
    collect(m_session);
    collect(m_world);
    for (Behaviour* behaviour : pending)
    {
        if (!behaviour->alive() || behaviour->m_worldReadyDelivered)
        {
            continue;
        }
        behaviour->m_worldReadyDelivered = true;
        behaviour->onWorldReady();
    }
}

Behaviour* BehaviourSystem::addSessionFromRegistry(const char* typeId, const BehaviourCreateContext& ctx)
{
    return addSessionFromRegistry(typeId, ctx, nlohmann::json::object());
}

Behaviour* BehaviourSystem::addSessionFromRegistry(
    const char* typeId,
    const BehaviourCreateContext& ctx,
    const nlohmann::json& fieldsJson)
{
    if (!typeId || !typeId[0])
    {
        return nullptr;
    }
    const BehaviourDesc* desc = BehaviourRegistry::instance().find(typeId);
    if (!desc)
    {
        return nullptr;
    }
    Behaviour* created = BehaviourRegistry::instance().create(typeId, ctx);
    if (!created)
    {
        return nullptr;
    }
    auto behaviour = std::unique_ptr<Behaviour>(created);
    Behaviour* raw = behaviour.get();
    raw->m_node = nullptr;
    raw->m_scope = BehaviourScope::Session;
    raw->m_alive = true;
    raw->m_typeId = typeId;
    if (fieldsJson.is_object())
    {
        raw->m_sourceJson = fieldsJson;
    }
    BehaviourRegistry::applyFields(*raw, *desc, fieldsJson);
    m_session.push_back(std::move(behaviour));
    finishStart(raw);
    return raw;
}

void BehaviourSystem::takeFrom(BehaviourSystem& other)
{
    if (this == &other)
    {
        return;
    }
    m_world.reserve(m_world.size() + other.m_world.size());
    for (auto& behaviour : other.m_world)
    {
        if (behaviour)
        {
            Behaviour* raw = behaviour.get();
            other.indexRemove(raw);
            m_world.push_back(std::move(behaviour));
            indexAdd(raw);
        }
    }
    other.m_world.clear();
    behaviourIndexes().erase(&other);
}

void BehaviourSystem::takeSessionFrom(BehaviourSystem& other)
{
    if (this == &other)
    {
        return;
    }
    m_session.reserve(m_session.size() + other.m_session.size());
    for (auto& behaviour : other.m_session)
    {
        if (behaviour)
        {
            m_session.push_back(std::move(behaviour));
        }
    }
    other.m_session.clear();
}

void BehaviourSystem::clearWorld()
{
    // Swap first. onDestroy may destroy nodes, and that re-enters eraseDead.
    // Walking m_world directly would delete the unique_ptr the loop still holds.
    // A behaviour whose tick is on this stack stays alive until that tick returns.
    std::vector<std::unique_ptr<Behaviour>> dying;
    dying.swap(m_world);
    behaviourIndexes().erase(this);
    for (auto& behaviour : dying)
    {
        if (behaviour)
        {
            behaviour->markDead();
            if (!g_editOnly.load())
            {
                behaviour->onDestroy();
            }
        }
    }
    for (auto& behaviour : dying)
    {
        deferIfBusy(this, behaviour);
    }
}

void BehaviourSystem::clear()
{
    clearWorld();
    std::vector<std::unique_ptr<Behaviour>> dying;
    dying.swap(m_session);
    for (auto& behaviour : dying)
    {
        if (behaviour)
        {
            behaviour->markDead();
            if (!g_editOnly.load())
            {
                behaviour->onDestroy();
            }
        }
    }
    for (auto& behaviour : dying)
    {
        deferIfBusy(this, behaviour);
    }
}

void BehaviourSystem::update(float dt, bool paused, bool tickWorld)
{
    // Session first so a reload inside a session behaviour can replace m_world
    // before that list is walked. Index the count captured up front: afterSceneLoad
    // may remove and add the level script while this loop is on the stack.
    const std::size_t sessionCount = m_session.size();
    for (std::size_t i = 0; i < sessionCount; ++i)
    {
        if (i >= m_session.size())
        {
            break;
        }
        Behaviour* behaviour = m_session[i].get();
        if (!behaviour || !behaviour->alive())
        {
            continue;
        }
        if (paused && !behaviour->tickWhilePaused())
        {
            continue;
        }
        callTick(this, behaviour, &Behaviour::onUpdate, dt);
    }
    // Re-check size. A world behaviour can load a scene and replace m_world
    // while this loop is on the stack. A cached count walks off the new vector.
    if (tickWorld)
    {
        for (std::size_t i = 0; i < m_world.size(); ++i)
        {
            Behaviour* behaviour = m_world[i].get();
            if (!behaviour || !behaviour->alive())
            {
                continue;
            }
            if (!behaviour->m_node)
            {
                behaviour->markDead();
                continue;
            }
            if (paused || !behaviour->m_node->activeInHierarchy())
            {
                continue;
            }
            callTick(this, behaviour, &Behaviour::onUpdate, dt);
        }
    }
    eraseDead(m_session);
    eraseDead(m_world);
}

void BehaviourSystem::lateUpdate(float dt, bool paused, bool tickWorld)
{
    // Session first, same index walk as update. A reload can shrink m_session.
    const std::size_t sessionCount = m_session.size();
    for (std::size_t i = 0; i < sessionCount; ++i)
    {
        if (i >= m_session.size())
        {
            break;
        }
        Behaviour* behaviour = m_session[i].get();
        if (!behaviour || !behaviour->alive())
        {
            continue;
        }
        if (paused && !behaviour->tickWhilePaused())
        {
            continue;
        }
        callTick(this, behaviour, &Behaviour::onLateUpdate, dt);
    }
    // Same index walk as update. A reload from onLateUpdate swaps m_world.
    if (tickWorld)
    {
        for (std::size_t i = 0; i < m_world.size(); ++i)
        {
            Behaviour* behaviour = m_world[i].get();
            if (!behaviour || !behaviour->alive())
            {
                continue;
            }
            if (!behaviour->m_node)
            {
                behaviour->markDead();
                continue;
            }
            if (paused || !behaviour->m_node->activeInHierarchy())
            {
                continue;
            }
            callTick(this, behaviour, &Behaviour::onLateUpdate, dt);
        }
    }
    eraseDead(m_session);
    eraseDead(m_world);
}

void BehaviourSystem::fixedUpdate(float fixedDt, bool paused, bool tickWorld)
{
    const std::size_t sessionCount = m_session.size();
    for (std::size_t i = 0; i < sessionCount; ++i)
    {
        if (i >= m_session.size())
        {
            break;
        }
        Behaviour* behaviour = m_session[i].get();
        if (!behaviour || !behaviour->alive())
        {
            continue;
        }
        if (paused && !behaviour->tickWhilePaused())
        {
            continue;
        }
        callTick(this, behaviour, &Behaviour::onFixedUpdate, fixedDt);
    }
    if (tickWorld)
    {
        for (std::size_t i = 0; i < m_world.size(); ++i)
        {
            Behaviour* behaviour = m_world[i].get();
            if (!behaviour || !behaviour->alive())
            {
                continue;
            }
            if (!behaviour->m_node)
            {
                behaviour->markDead();
                continue;
            }
            if (paused || !behaviour->m_node->activeInHierarchy())
            {
                continue;
            }
            callTick(this, behaviour, &Behaviour::onFixedUpdate, fixedDt);
        }
    }
    eraseDead(m_session);
    eraseDead(m_world);
}

void BehaviourSystem::removeForSubtree(Node* node)
{
    if (!node)
    {
        return;
    }
    for (const auto& child : node->children())
    {
        if (child)
        {
            removeForSubtree(child.get());
        }
    }
    removeForNode(node);
}

void BehaviourSystem::removeForNode(Node* node)
{
    if (!node)
    {
        return;
    }
    const auto system = behaviourIndexes().find(this);
    if (system != behaviourIndexes().end())
    {
        const auto list = system->second.byNode.find(node);
        if (list != system->second.byNode.end())
        {
            const std::vector<Behaviour*> pending = list->second;
            for (Behaviour* behaviour : pending)
            {
                if (behaviour)
                {
                    behaviour->markDead();
                }
            }
        }
    }
    eraseDead(m_world);
}

bool BehaviourSystem::remove(Behaviour* behaviour)
{
    if (!behaviour)
    {
        return false;
    }
    auto drop = [&](std::vector<std::unique_ptr<Behaviour>>& list) {
        for (auto& entry : list)
        {
            if (entry.get() == behaviour)
            {
                entry->markDead();
                eraseDead(list);
                return true;
            }
        }
        return false;
    };
    return drop(m_world) || drop(m_session);
}

std::vector<Behaviour*> BehaviourSystem::behavioursForNode(Node* node) const
{
    std::vector<Behaviour*> out;
    if (!node)
    {
        return out;
    }
    const auto system = behaviourIndexes().find(this);
    if (system == behaviourIndexes().end())
    {
        return out;
    }
    const auto list = system->second.byNode.find(node);
    if (list == system->second.byNode.end())
    {
        return out;
    }
    out.reserve(list->second.size());
    for (Behaviour* behaviour : list->second)
    {
        if (behaviour && behaviour->alive() && behaviour->m_node == node)
        {
            out.push_back(behaviour);
        }
    }
    return out;
}

bool BehaviourSystem::hasType(Node* node, const char* typeId) const
{
    return findByType(node, typeId) != nullptr;
}

Behaviour* BehaviourSystem::findByType(Node* node, const char* typeId) const
{
    if (!node || !typeId)
    {
        return nullptr;
    }
    const auto system = behaviourIndexes().find(this);
    if (system == behaviourIndexes().end())
    {
        return nullptr;
    }
    const auto list = system->second.byNode.find(node);
    if (list == system->second.byNode.end())
    {
        return nullptr;
    }
    for (Behaviour* behaviour : list->second)
    {
        if (behaviour && behaviour->alive() && behaviour->m_node == node && behaviour->typeId() == typeId)
        {
            return behaviour;
        }
    }
    return nullptr;
}

void BehaviourSystem::eraseDead(std::vector<std::unique_ptr<Behaviour>>& list)
{
    // Take the dead out in one pass, then call onDestroy. A callback that destroys
    // a node re-enters here, and by then this list no longer holds what is dying.
    // Repeat, because onDestroy can kill behaviours that were alive in the last pass.
    for (;;)
    {
        std::vector<std::unique_ptr<Behaviour>> dying;
        std::size_t keep = 0;
        for (std::size_t i = 0; i < list.size(); ++i)
        {
            std::unique_ptr<Behaviour>& slot = list[i];
            if (slot && slot->alive())
            {
                if (keep != i)
                {
                    list[keep] = std::move(slot);
                }
                ++keep;
            }
            else if (slot)
            {
                dying.push_back(std::move(slot));
            }
        }
        list.resize(keep);
        if (dying.empty())
        {
            return;
        }
        for (auto& behaviour : dying)
        {
            indexRemove(behaviour.get());
            if (!g_editOnly.load())
            {
                behaviour->onDestroy();
            }
        }
        // A behaviour whose tick is on this stack stays alive until that tick returns.
        for (auto& behaviour : dying)
        {
            deferIfBusy(this, behaviour);
        }
    }
}

bool BehaviourSystem::owns(const Behaviour* behaviour) const
{
    if (!behaviour)
    {
        return false;
    }
    for (const auto& entry : m_world)
    {
        if (entry.get() == behaviour)
        {
            return true;
        }
    }
    for (const auto& entry : m_session)
    {
        if (entry.get() == behaviour)
        {
            return true;
        }
    }
    return false;
}

} // namespace mh
