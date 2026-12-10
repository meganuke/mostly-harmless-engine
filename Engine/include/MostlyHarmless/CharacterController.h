#pragma once

#include "MostlyHarmless/Api.h"
#include "MostlyHarmless/Layer.h"
#include "MostlyHarmless/NodeObject.h"
#include "MostlyHarmless/Vector3.h"

#include <cstdint>
#include <vector>

namespace mh
{

class Node;
class PhysicsWorld;

class MH_API CharacterController : public NodeObject
{
public:
    CharacterController();
    ~CharacterController() override;

    void setRadius(float radius);
    float radius() const { return m_radius; }

    void setHeight(float height);
    float height() const { return m_height; }

    void setMaxSlopeDegrees(float degrees);
    float maxSlopeDegrees() const { return m_maxSlope; }

    void setLayer(std::uint32_t layer);
    std::uint32_t layer() const { return m_layer; }

    /// Moves in X and Y. Z stays on the node for the step. Gravity still pulls down.
    void setPlanar(bool planar) { m_planar = planar; }
    bool planar() const { return m_planar; }

    // How it wants to move, metres a second. X and Z are its walk. Y is read only when it
    // is positive: the character then leaves the floor at that speed, which is a jump. Set
    // it for one update and back to 0, or it goes on rising; a negative Y does nothing,
    // since gravity makes it fall. The wish stays until it is set again.
    void setDesiredVelocity(const vector3& velocityMetersPerSec);
    const vector3& desiredVelocity() const { return m_desiredVelocity; }

    bool onGround() const { return m_onGround; }
    vector3 velocity() const { return m_simVelocity; }
    vector3 groundNormal() const { return m_groundNormal; }

    // Sensors this character overlapped on the last physics step.
    const std::vector<Node*>& triggerOverlaps() const { return m_triggerOverlaps; }

    void bindWorld(PhysicsWorld* world);
    PhysicsWorld* world() const { return m_world; }

protected:
    void onDetached() override;

private:
    friend class PhysicsWorld;

    void rebuildBody();

    PhysicsWorld* m_world = nullptr;
    float m_radius = 0.3f;
    float m_height = 1.8f;
    float m_maxSlope = 50.f;
    std::uint32_t m_layer = kLayerCharacters;
    bool m_planar = false;
    vector3 m_desiredVelocity;
    bool m_onGround = false;
    vector3 m_simVelocity;
    vector3 m_groundNormal{0.f, 1.f, 0.f};
    std::vector<Node*> m_triggerOverlaps;
};

} // namespace mh
