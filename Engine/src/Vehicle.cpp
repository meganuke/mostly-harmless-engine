#include "MostlyHarmless/Vehicle.h"

#include "MostlyHarmless/Matrix4.h"
#include "MostlyHarmless/Node.h"
#include "MostlyHarmless/PhysicsWorld.h"

#include <algorithm>
#include <cstring>
#include <utility>

namespace mh
{

namespace
{

Node* findNamed(Node& node, const std::string& name)
{
    if (node.name() == name)
    {
        return &node;
    }
    for (const auto& child : node.children())
    {
        if (Node* found = child ? findNamed(*child, name) : nullptr)
        {
            return found;
        }
    }
    return nullptr;
}

// Names joined by '/' from the top of the tree (the top's own name may lead).
Node* findPath(Node& top, const std::string& path)
{
    Node* current = &top;
    std::size_t begin = 0;
    bool first = true;
    while (begin <= path.size())
    {
        std::size_t slash = path.find('/', begin);
        if (slash == std::string::npos)
        {
            slash = path.size();
        }
        const std::string name = path.substr(begin, slash - begin);
        begin = slash + 1;
        if (name.empty())
        {
            continue;
        }
        if (first && name == current->name())
        {
            first = false;
            continue;
        }
        first = false;
        Node* next = nullptr;
        for (const auto& child : current->children())
        {
            if (child && child->name() == name)
            {
                next = child.get();
                break;
            }
        }
        if (!next)
        {
            return nullptr;
        }
        current = next;
    }
    return current == &top ? nullptr : current;
}

} // namespace

const char* Vehicle::wheelCastName(WheelCast cast)
{
    return cast == WheelCast::Ray ? "ray" : "cylinder";
}

bool Vehicle::wheelCastFromName(const char* name, WheelCast& out)
{
    if (name && std::strcmp(name, "ray") == 0)
    {
        out = WheelCast::Ray;
        return true;
    }
    if (name && std::strcmp(name, "cylinder") == 0)
    {
        out = WheelCast::Cylinder;
        return true;
    }
    return false;
}

Vehicle::Vehicle()
    : NodeObject(NodeObjectKind::Vehicle)
{
}

Vehicle::~Vehicle()
{
    if (m_world)
    {
        m_world->unbind(*this);
    }
}

void Vehicle::setWheels(std::vector<VehicleWheel> wheels)
{
    if (wheels.size() > static_cast<std::size_t>(kMaxWheels))
    {
        wheels.resize(static_cast<std::size_t>(kMaxWheels));
    }
    for (VehicleWheel& wheel : wheels)
    {
        wheel.radius = std::max(0.01f, wheel.radius);
        wheel.width = std::max(0.01f, wheel.width);
        wheel.suspensionUp = std::max(0.f, wheel.suspensionUp);
        wheel.suspensionDown = std::max(0.f, wheel.suspensionDown);
        if (wheel.suspensionUp + wheel.suspensionDown < 0.01f)
        {
            wheel.suspensionDown = 0.01f - wheel.suspensionUp;
        }
        wheel.springFrequency = std::max(0.1f, wheel.springFrequency);
        wheel.springDamping = std::max(0.f, wheel.springDamping);
        wheel.steer = std::clamp(wheel.steer, 0.f, 89.f);
        wheel.brakeTorque = std::max(0.f, wheel.brakeTorque);
        wheel.handBrakeTorque = std::max(0.f, wheel.handBrakeTorque);
        wheel.grip = std::max(0.f, wheel.grip);
    }
    m_wheels = std::move(wheels);
    changed();
}

void Vehicle::fillCar(const vector3& center, const vector3& halfExtents)
{
    const float x = std::max(0.1f, halfExtents.x);
    const float z = std::max(0.1f, halfExtents.z) * 0.65f;
    const float radius = std::clamp(halfExtents.y * 0.6f, 0.15f, 0.6f);
    const float y = center.y - halfExtents.y;
    std::vector<VehicleWheel> wheels(4);
    for (int i = 0; i < 4; ++i)
    {
        const bool front = i < 2;
        const bool left = (i % 2) == 0;
        VehicleWheel& wheel = wheels[static_cast<std::size_t>(i)];
        wheel.position = {center.x + (left ? -x : x), y, center.z + (front ? -z : z)};
        wheel.radius = radius;
        wheel.width = radius * 0.7f;
        wheel.steer = front ? 35.f : 0.f;
        wheel.driven = !front;
        wheel.handBrakeTorque = front ? 0.f : 4000.f;
    }
    setWheels(std::move(wheels));
}

Node* Vehicle::wheelNode(int index) const
{
    Node* own = node();
    if (!own || index < 0 || static_cast<std::size_t>(index) >= m_wheels.size())
    {
        return nullptr;
    }
    const std::string& path = m_wheels[static_cast<std::size_t>(index)].node;
    if (path.empty())
    {
        return nullptr;
    }
    Node* top = own;
    while (top->parent())
    {
        top = top->parent();
    }
    Node* found = nullptr;
    if (path.find('/') == std::string::npos)
    {
        // A lone name: under the vehicle first, so two cars may both call a wheel "FL".
        for (const auto& child : own->children())
        {
            found = child ? findNamed(*child, path) : nullptr;
            if (found)
            {
                break;
            }
        }
        if (!found)
        {
            found = findNamed(*top, path);
        }
    }
    else
    {
        found = findPath(*top, path);
    }
    // A wheel that is the vehicle, or holds it, would move the chassis.
    for (const Node* cursor = own; cursor && found; cursor = cursor->parent())
    {
        if (cursor == found)
        {
            found = nullptr;
        }
    }
    return found;
}

int Vehicle::wheelPositionsFromNodes()
{
    Node* own = node();
    if (!own)
    {
        return 0;
    }
    const Matrix4 inverse = own->worldMatrix().inverse();
    int moved = 0;
    for (std::size_t i = 0; i < m_wheels.size(); ++i)
    {
        const Node* wheel = wheelNode(static_cast<int>(i));
        if (!wheel)
        {
            continue;
        }
        const Matrix4 local = inverse * wheel->worldMatrix();
        m_wheels[i].position = {local.m[12], local.m[13], local.m[14]};
        ++moved;
    }
    if (moved > 0)
    {
        changed();
    }
    return moved;
}

void Vehicle::setMaxTorque(float torque)
{
    torque = std::max(0.f, torque);
    if (m_maxTorque != torque)
    {
        m_maxTorque = torque;
        changed();
    }
}

void Vehicle::setMinRpm(float rpm)
{
    rpm = std::max(1.f, rpm);
    if (m_minRpm != rpm)
    {
        m_minRpm = rpm;
        changed();
    }
}

void Vehicle::setMaxRpm(float rpm)
{
    rpm = std::max(2.f, rpm);
    if (m_maxRpm != rpm)
    {
        m_maxRpm = rpm;
        changed();
    }
}

void Vehicle::setAutomatic(bool automatic)
{
    if (m_automatic != automatic)
    {
        m_automatic = automatic;
        changed();
    }
}

void Vehicle::setGearRatios(std::vector<float> ratios)
{
    if (ratios.size() > static_cast<std::size_t>(kMaxGears))
    {
        ratios.resize(static_cast<std::size_t>(kMaxGears));
    }
    for (float& ratio : ratios)
    {
        ratio = std::max(0.01f, ratio);
    }
    if (ratios.empty())
    {
        ratios.push_back(1.f);
    }
    m_gearRatios = std::move(ratios);
    changed();
}

void Vehicle::setReverseRatio(float ratio)
{
    ratio = std::max(0.01f, ratio);
    if (m_reverseRatio != ratio)
    {
        m_reverseRatio = ratio;
        changed();
    }
}

void Vehicle::setShiftUpRpm(float rpm)
{
    rpm = std::max(1.f, rpm);
    if (m_shiftUpRpm != rpm)
    {
        m_shiftUpRpm = rpm;
        changed();
    }
}

void Vehicle::setShiftDownRpm(float rpm)
{
    rpm = std::max(1.f, rpm);
    if (m_shiftDownRpm != rpm)
    {
        m_shiftDownRpm = rpm;
        changed();
    }
}

void Vehicle::setDifferentialRatio(float ratio)
{
    ratio = std::max(0.01f, ratio);
    if (m_differentialRatio != ratio)
    {
        m_differentialRatio = ratio;
        changed();
    }
}

void Vehicle::setLimitedSlip(float ratio)
{
    ratio = std::max(1.f, ratio);
    if (m_limitedSlip != ratio)
    {
        m_limitedSlip = ratio;
        changed();
    }
}

void Vehicle::setAntiRoll(float stiffness)
{
    stiffness = std::max(0.f, stiffness);
    if (m_antiRoll != stiffness)
    {
        m_antiRoll = stiffness;
        changed();
    }
}

void Vehicle::setMaxTilt(float degrees)
{
    degrees = std::clamp(degrees, 1.f, 180.f);
    if (m_maxTilt != degrees)
    {
        m_maxTilt = degrees;
        changed();
    }
}

void Vehicle::setCenterOfMass(const vector3& offset)
{
    if (m_centerOfMass.x != offset.x || m_centerOfMass.y != offset.y || m_centerOfMass.z != offset.z)
    {
        m_centerOfMass = offset;
        changed();
    }
}

void Vehicle::setKeepInertia(bool keep)
{
    if (m_keepInertia != keep)
    {
        m_keepInertia = keep;
        changed();
    }
}

void Vehicle::setWheelCast(WheelCast cast)
{
    if (m_wheelCast != cast)
    {
        m_wheelCast = cast;
        changed();
    }
}

void Vehicle::setInput(float throttle, float steer, float brake, float handBrake)
{
    // Read by the world before every step: nothing to rebuild.
    m_throttle = std::clamp(throttle, -1.f, 1.f);
    m_steer = std::clamp(steer, -1.f, 1.f);
    m_brake = std::clamp(brake, 0.f, 1.f);
    m_handBrake = std::clamp(handBrake, 0.f, 1.f);
}

void Vehicle::setGear(int gear)
{
    m_gear = std::clamp(gear, -1, static_cast<int>(m_gearRatios.size()));
}

int Vehicle::gear() const
{
    return m_world ? m_world->vehicleGear(*this) : m_gear;
}

float Vehicle::rpm() const
{
    return m_world ? m_world->vehicleRpm(*this) : 0.f;
}

float Vehicle::speed() const
{
    return m_world ? m_world->vehicleSpeed(*this) : 0.f;
}

bool Vehicle::built() const
{
    return m_world && m_world->vehicleBuilt(*this);
}

bool Vehicle::wheelState(int index, VehicleWheelState& out) const
{
    return m_world && m_world->vehicleWheelState(*this, index, out);
}

void Vehicle::bindWorld(PhysicsWorld* world)
{
    if (world)
    {
        world->bind(*this);
    }
}

void Vehicle::onDetached()
{
    if (m_world)
    {
        m_world->unbind(*this);
    }
}

void Vehicle::changed()
{
    if (m_world)
    {
        m_world->vehicleChanged(*this);
    }
}

} // namespace mh
