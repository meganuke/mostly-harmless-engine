#pragma once

#include "MostlyHarmless/Api.h"

#include <string>

#include <nlohmann/json.hpp>

namespace mh
{

class Node;
class BehaviourSystem;

enum class BehaviourScope
{
    World,
    Session
};

// Abstract title/gameplay behaviour. Subclass in game code;
// Engine owns only the base + BehaviourSystem registry.
class MH_API Behaviour
{
public:
    virtual ~Behaviour() = default;
    virtual void onStart() {}
    virtual void onUpdate(float dt) = 0;
    // After scene/physics this frame (Game wires via BaseGame::onAfterSceneUpdate).
    // Node behaviours, the level script, and session scripts all receive it.
    virtual void onLateUpdate(float dt) { (void)dt; }
    // Fixed 1/60 s ticks exposed by BaseGame. Same recipients as onLateUpdate.
    // In the game each tick runs after the scene update and right before exactly one
    // physics integration step, so forces and velocities set here apply once per step.
    virtual void onFixedUpdate(float fixedDt) { (void)fixedDt; }
    virtual void onDestroy() {}
    // Once per scene, after Scene::markWorldReady. Listeners spawn or snap here.
    // The behaviour that marks ready should leave this empty so it does not re-enter itself.
    virtual void onWorldReady() {}
    // Session behaviours that must run while simulationPaused (pause, dev keys).
    virtual bool tickWhilePaused() const { return false; }
    // Each time this node enters the active hierarchy. The first call is before onStart.
    virtual void onEnable() {}
    // Each time this node leaves the active hierarchy. It does not release the node.
    virtual void onDisable() {}

    Node* node() const { return m_node; }
    BehaviourScope scope() const { return m_scope; }
    bool alive() const { return m_alive; }
    bool started() const { return m_started; }
    void markDead() { m_alive = false; }

    // Stable type id assigned by BehaviourSystem when created via registry (or set by host).
    const std::string& typeId() const { return m_typeId; }

    // Original JSON entry (type + fields + unknown keys) for round-trip save.
    const nlohmann::json& sourceJson() const { return m_sourceJson; }
    void setSourceJson(nlohmann::json json) { m_sourceJson = std::move(json); }

protected:
    friend class BehaviourSystem;
    Node* m_node = nullptr;
    BehaviourScope m_scope = BehaviourScope::World;
    bool m_alive = true;
    bool m_started = false;
    bool m_worldReadyDelivered = false;
    std::string m_typeId;
    nlohmann::json m_sourceJson = nlohmann::json::object();
    // True after onEnable, until onDisable. Scene load sets it from finishStart.
    bool m_inHierarchy = false;
};

} // namespace mh
