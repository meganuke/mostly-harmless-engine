#include "MostlyHarmless/Joint.h"

#include "MostlyHarmless/PhysicsWorld.h"

#include <algorithm>
#include <cstring>

namespace mh
{

namespace
{

struct KindName
{
    Joint::Kind kind;
    const char* name;
};

constexpr KindName kKinds[] = {
    {Joint::Kind::Fixed, "fixed"},
    {Joint::Kind::Hinge, "hinge"},
    {Joint::Kind::Ball, "ball"},
    {Joint::Kind::Cone, "cone"},
    {Joint::Kind::Slider, "slider"},
    {Joint::Kind::Distance, "distance"},
};

struct MotorName
{
    Joint::Motor motor;
    const char* name;
};

constexpr MotorName kMotors[] = {
    {Joint::Motor::Off, "off"},
    {Joint::Motor::Velocity, "velocity"},
    {Joint::Motor::Position, "position"},
};

} // namespace

const char* Joint::kindName(Kind kind)
{
    for (const KindName& entry : kKinds)
    {
        if (entry.kind == kind)
        {
            return entry.name;
        }
    }
    return "hinge";
}

bool Joint::kindFromName(const char* name, Kind& out)
{
    for (const KindName& entry : kKinds)
    {
        if (name && std::strcmp(entry.name, name) == 0)
        {
            out = entry.kind;
            return true;
        }
    }
    return false;
}

const char* Joint::motorName(Motor motor)
{
    for (const MotorName& entry : kMotors)
    {
        if (entry.motor == motor)
        {
            return entry.name;
        }
    }
    return "off";
}

bool Joint::motorFromName(const char* name, Motor& out)
{
    for (const MotorName& entry : kMotors)
    {
        if (name && std::strcmp(entry.name, name) == 0)
        {
            out = entry.motor;
            return true;
        }
    }
    return false;
}

Joint::Joint()
    : NodeObject(NodeObjectKind::Joint)
{
}

Joint::~Joint()
{
    if (m_world)
    {
        m_world->unbind(*this);
    }
}

void Joint::setKind(Kind kind)
{
    if (m_kind != kind)
    {
        m_kind = kind;
        changed(true);
    }
}

void Joint::setOther(const std::string& other)
{
    if (m_other != other)
    {
        m_other = other;
        changed(true);
    }
}

void Joint::setAnchor(const vector3& anchor)
{
    m_anchor = anchor;
    changed(true);
}

void Joint::setOtherAnchor(const vector3& anchor)
{
    m_otherAnchor = anchor;
    changed(true);
}

void Joint::setAxis(const vector3& axis)
{
    m_axis = axis;
    changed(true);
}

void Joint::setLimits(bool limits)
{
    if (m_limits != limits)
    {
        m_limits = limits;
        changed(false);
    }
}

void Joint::setLimitMin(float value)
{
    if (m_limitMin != value)
    {
        m_limitMin = value;
        changed(false);
    }
}

void Joint::setLimitMax(float value)
{
    if (m_limitMax != value)
    {
        m_limitMax = value;
        changed(false);
    }
}

void Joint::setSwing(float degrees)
{
    degrees = std::clamp(degrees, 0.f, 180.f);
    if (m_swing != degrees)
    {
        m_swing = degrees;
        changed(false);
    }
}

void Joint::setSpringFrequency(float hertz)
{
    hertz = std::max(0.f, hertz);
    if (m_springFrequency != hertz)
    {
        m_springFrequency = hertz;
        changed(false);
    }
}

void Joint::setSpringDamping(float damping)
{
    damping = std::max(0.f, damping);
    if (m_springDamping != damping)
    {
        m_springDamping = damping;
        changed(false);
    }
}

void Joint::setFriction(float friction)
{
    friction = std::max(0.f, friction);
    if (m_friction != friction)
    {
        m_friction = friction;
        changed(false);
    }
}

void Joint::setMotor(Motor motor)
{
    if (m_motor != motor)
    {
        m_motor = motor;
        if (m_world)
        {
            m_world->jointMotorChanged(*this);
        }
    }
}

void Joint::setMotorTarget(float target)
{
    if (m_motorTarget != target)
    {
        m_motorTarget = target;
        if (m_world)
        {
            m_world->jointMotorChanged(*this);
        }
    }
}

void Joint::setMotorForce(float force)
{
    force = std::max(0.f, force);
    if (m_motorForce != force)
    {
        m_motorForce = force;
        changed(false);
    }
}

void Joint::setCollide(bool collide)
{
    if (m_collide != collide)
    {
        m_collide = collide;
        changed(false);
    }
}

void Joint::setBreakForce(float newtons)
{
    // Read every tick: nothing to rebuild.
    m_breakForce = std::max(0.f, newtons);
}

bool Joint::broken() const
{
    return m_world && m_world->jointBroken(*this);
}

void Joint::repair()
{
    if (m_world)
    {
        m_world->repairJoint(*this);
    }
}

bool Joint::built() const
{
    return m_world && m_world->jointBuilt(*this);
}

float Joint::value() const
{
    return m_world ? m_world->jointValue(*this) : 0.f;
}

void Joint::bindWorld(PhysicsWorld* world)
{
    if (world)
    {
        world->bind(*this);
    }
}

void Joint::onDetached()
{
    if (m_world)
    {
        m_world->unbind(*this);
    }
}

void Joint::changed(bool frame)
{
    if (m_world)
    {
        m_world->jointChanged(*this, frame);
    }
}

} // namespace mh
