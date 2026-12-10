#pragma once

#include "MostlyHarmless/Behaviour.h"
#include "MostlyHarmless/BehaviourRegistry.h"
#include "MostlyHarmless/Node.h"

#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace mh
{

class Node;

// Engine-owned behaviour list. Ticks onUpdate / lateUpdate / fixedUpdate;
// Game subclasses Behaviour (e.g. PlayerMotor) and registers them via add<T>
// or addFromRegistry.
class MH_API BehaviourSystem
{
public:
    BehaviourSystem() = default;
    ~BehaviourSystem();
    BehaviourSystem(const BehaviourSystem&) = delete;
    BehaviourSystem& operator=(const BehaviourSystem&) = delete;

    template <typename T, typename... Args>
    T* add(Node* node, Args&&... args)
    {
        auto behaviour = std::make_unique<T>(std::forward<Args>(args)...);
        T* raw = behaviour.get();
        behaviour->m_node = node;
        behaviour->m_scope = BehaviourScope::World;
        behaviour->m_alive = true;
        m_world.push_back(std::move(behaviour));
        indexAdd(raw);
        if (node && node->activeInHierarchy())
        {
            finishStart(raw);
        }
        return raw;
    }

    Behaviour* addFromRegistry(const char* typeId, Node* node, const BehaviourCreateContext& ctx);
    Behaviour* addFromRegistry(
        const char* typeId,
        Node* node,
        const BehaviourCreateContext& ctx,
        const nlohmann::json& fieldsJson);
    // Not attached to a scene node. Scene::load does not clear these.
    Behaviour* addSessionFromRegistry(const char* typeId, const BehaviourCreateContext& ctx);
    Behaviour* addSessionFromRegistry(
        const char* typeId,
        const BehaviourCreateContext& ctx,
        const nlohmann::json& fieldsJson);
    // Scene::markWorldReady sets this. Behaviours added afterwards get onWorldReady after onStart.
    void setWorldReady(bool ready);
    bool worldReady() const { return m_worldReady; }

    // The editor turns this on once, for the whole process: behaviours are made and keep
    // their fields, and none of their callbacks runs (onEnable, onStart, onWorldReady,
    // onDisable, onDestroy). Otherwise what a behaviour does when its game starts (spawning a
    // prefab, switching a node off) would be done to the scene being edited, and saved with it.
    // Off, the default, is the game.
    static void setEditOnly(bool editOnly);
    static bool editOnly();

    // Scene::load turns this on while the new tree is still pending. Node onStart
    // then runs from startLoadedWorld, after that tree is committed. Thread-local.
    static bool exchangeDeferNodeStarts(bool defer);
    // Starts world behaviours left unstarted by a deferred load. Inactive nodes wait.
    void startLoadedWorld();

    void clear();
    // Drops world behaviours only. Session behaviours stay across a scene load.
    void clearWorld();
    // Move world behaviours from another system (used when committing a pending scene load).
    void takeFrom(BehaviourSystem& other);
    // Move session behaviours (the level script started on the load thread).
    void takeSessionFrom(BehaviourSystem& other);
    // tickWorld false still runs session behaviours. It skips world onUpdate.
    void update(float dt, bool paused = false, bool tickWorld = true);
    // onStart for behaviours on this node that have not started and are active.
    void startNode(Node* node);
    // Rising edge calls onEnable. Falling edge calls onDisable. Already-matching nodes stay.
    void noteHierarchy(Node* node, bool inHierarchy);
    // Session scripts and the level script use the same index walk and pause rule as update.
    // tickWorld false still runs that list and skips world behaviours.
    void lateUpdate(float dt, bool paused = false, bool tickWorld = true);
    void fixedUpdate(float fixedDt, bool paused = false, bool tickWorld = true);
    void removeForNode(Node* node);
    // Children first, while parent links are still intact, so onDestroy sees world poses.
    void removeForSubtree(Node* node);
    bool remove(Behaviour* behaviour);

    std::vector<Behaviour*> behavioursForNode(Node* node) const;
    bool hasType(Node* node, const char* typeId) const;
    Behaviour* findByType(Node* node, const char* typeId) const;

    // Alive session behaviours first, then alive world behaviours.
    template <typename Fn>
    void forEach(Fn&& fn) const
    {
        for (const std::unique_ptr<Behaviour>& behaviour : m_session)
        {
            if (behaviour && behaviour->alive())
            {
                fn(*behaviour);
            }
        }
        for (const std::unique_ptr<Behaviour>& behaviour : m_world)
        {
            if (behaviour && behaviour->alive())
            {
                fn(*behaviour);
            }
        }
    }

    std::size_t size() const { return m_world.size() + m_session.size(); }
    bool owns(const Behaviour* behaviour) const;

private:
    void finishStart(Behaviour* behaviour);
    void deliverWorldReady();
    void eraseDead(std::vector<std::unique_ptr<Behaviour>>& list);
    // Side table, not a member: Game and the editor embed this object.
    void indexAdd(Behaviour* behaviour);
    void indexRemove(Behaviour* behaviour);

    std::vector<std::unique_ptr<Behaviour>> m_world;
    std::vector<std::unique_ptr<Behaviour>> m_session;
    bool m_worldReady = false;
};

} // namespace mh
