#pragma once

#include "MostlyHarmless/Api.h"
#include "MostlyHarmless/NodeObject.h"
#include "MostlyHarmless/Vector3.h"

#include <string>

namespace mh
{

class PhysicsWorld;

// Ties the body of this node (its Collider) to the body of another node, or to the world.
// It goes on the node that has the collider; one of the two bodies must be dynamic.
//
// The pose the two bodies have when play starts is the joint at rest: angle 0, travel 0.
// The anchor and the axis are in this node's space, so they follow the node while it is
// laid out in the editor.
//
// A joint is made when both bodies exist and is made again when either is rebuilt; nothing
// has to be called. While the scene is not simulating there is no joint, only its settings.
class MH_API Joint : public NodeObject
{
public:
    enum class Kind
    {
        Fixed,    // welded: no movement between the two
        Hinge,    // turns around the axis through the anchor (a door, a wheel)
        Ball,     // turns freely around the anchor (a chain link)
        Cone,     // a ball that swings inside a cone around the axis and twists within limits
                  // (a shoulder, a hip)
        Slider,   // moves along the axis without turning (a piston, a drawer)
        Distance  // keeps the two anchors within a distance (a rope that holds, a spring)
    };

    enum class Motor
    {
        Off,
        Velocity, // turns or slides at motorTarget (degrees per second, metres per second)
        Position  // goes to motorTarget (degrees, metres) and holds it
    };

    static const char* kindName(Kind kind);
    static bool kindFromName(const char* name, Kind& out);
    static const char* motorName(Motor motor);
    static bool motorFromName(const char* name, Motor& out);

    Joint();
    ~Joint() override;

    void setKind(Kind kind);
    Kind kind() const { return m_kind; }

    // The other node: names joined by '/' from the scene root, or a lone name, which is
    // looked for anywhere in the scene. Empty ties this body to the world.
    void setOther(const std::string& other);
    const std::string& other() const { return m_other; }

    // Where the joint is, in this node's space.
    void setAnchor(const vector3& anchor);
    const vector3& anchor() const { return m_anchor; }

    // Distance only: the point on the other node, in its space (in the world with no other).
    void setOtherAnchor(const vector3& anchor);
    const vector3& otherAnchor() const { return m_otherAnchor; }

    // Hinge: what it turns around. Slider: where it slides. Cone: the middle of the cone.
    // In this node's space; a zero axis is taken as Y.
    void setAxis(const vector3& axis);
    const vector3& axis() const { return m_axis; }

    // Hinge: degrees each way from the rest pose. Slider: metres. Cone: degrees of twist.
    // Distance: the shortest and the longest it may get; with limits off it keeps the
    // distance it starts with. min is at most 0 and max at least 0, except on Distance.
    void setLimits(bool limits);
    bool limits() const { return m_limits; }
    void setLimitMin(float value);
    float limitMin() const { return m_limitMin; }
    void setLimitMax(float value);
    float limitMax() const { return m_limitMax; }

    // Cone: how far it swings from the axis, in degrees (0 to 180).
    void setSwing(float degrees);
    float swing() const { return m_swing; }

    // Makes the limits soft (Hinge, Slider) or the whole joint a spring (Distance): cycles
    // per second and how fast it settles (0 rings, 1 does not overshoot). 0 Hz is rigid.
    void setSpringFrequency(float hertz);
    float springFrequency() const { return m_springFrequency; }
    void setSpringDamping(float damping);
    float springDamping() const { return m_springDamping; }

    // What resists the movement when no motor drives it: N·m on Hinge and Cone, N on Slider.
    void setFriction(float friction);
    float friction() const { return m_friction; }

    // Hinge and Slider. The target may change every frame without the joint being rebuilt.
    void setMotor(Motor motor);
    Motor motor() const { return m_motor; }
    void setMotorTarget(float target);
    float motorTarget() const { return m_motorTarget; }
    // The most the motor pushes: N·m on Hinge, N on Slider. 0 is as much as it takes.
    void setMotorForce(float force);
    float motorForce() const { return m_motorForce; }

    // Whether the two bodies still collide with each other. Off by default: jointed
    // bodies usually overlap at the joint.
    void setCollide(bool collide);
    bool collide() const { return m_collide; }

    // The joint breaks when the force that holds the two anchors together passes this many
    // newtons (a 10 kg body hanging still pulls with about 98). 0 never breaks. A broken joint
    // is gone until repair(), or until play starts again; its node's local bus gets
    // "jointBroken" (EventArgs: "joint" is the index of the joint among the node's joints).
    void setBreakForce(float newtons);
    float breakForce() const { return m_breakForce; }
    bool broken() const;
    void repair();

    // True while the joint exists in the physics world.
    bool built() const;
    // Hinge: the angle now, in degrees. Slider: the travel, in metres. 0 for the rest.
    float value() const;

    void bindWorld(PhysicsWorld* world);
    PhysicsWorld* world() const { return m_world; }

protected:
    void onDetached() override;

private:
    friend class PhysicsWorld;

    void changed(bool frame);

    PhysicsWorld* m_world = nullptr;
    Kind m_kind = Kind::Hinge;
    std::string m_other;
    vector3 m_anchor{0.f, 0.f, 0.f};
    vector3 m_otherAnchor{0.f, 0.f, 0.f};
    vector3 m_axis{0.f, 1.f, 0.f};
    bool m_limits = false;
    float m_limitMin = -45.f;
    float m_limitMax = 45.f;
    float m_swing = 45.f;
    float m_springFrequency = 0.f;
    float m_springDamping = 0.5f;
    float m_friction = 0.f;
    Motor m_motor = Motor::Off;
    float m_motorTarget = 0.f;
    float m_motorForce = 0.f;
    bool m_collide = false;
    float m_breakForce = 0.f;
};

} // namespace mh
