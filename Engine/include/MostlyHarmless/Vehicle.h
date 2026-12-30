#pragma once

#include "MostlyHarmless/Api.h"
#include "MostlyHarmless/NodeObject.h"
#include "MostlyHarmless/Vector3.h"

#include <string>
#include <vector>

namespace mh
{

class Node;
class PhysicsWorld;

// One wheel of a Vehicle. Lengths are metres, whatever the scale of the nodes.
struct VehicleWheel
{
    // The node that shows the wheel: names joined by '/' from the scene root, or a lone name,
    // looked for under the vehicle's node first. Empty shows nothing. The vehicle moves and
    // turns this node; its scale is kept.
    std::string node;
    // The centre of the wheel as it is modelled, in the vehicle node's space.
    vector3 position{0.f, 0.f, 0.f};
    float radius = 0.35f;
    float width = 0.25f;
    // How far the wheel moves up and down from `position`.
    float suspensionUp = 0.1f;
    float suspensionDown = 0.2f;
    // The spring: cycles per second, and how fast it settles (0 rings, 1 does not overshoot).
    float springFrequency = 1.5f;
    float springDamping = 0.5f;
    // The most this wheel steers, in degrees. 0 does not steer.
    float steer = 0.f;
    // Whether the engine turns it.
    bool driven = false;
    // N·m of the brake pedal and of the hand brake on this wheel.
    float brakeTorque = 1500.f;
    float handBrakeTorque = 0.f;
    // Multiplies the tyre's friction. 1 is a road tyre on a road.
    float grip = 1.f;
};

// What a wheel is doing, after the last physics step.
struct VehicleWheelState
{
    bool contact = false;
    vector3 contactPoint{0.f, 0.f, 0.f};
    vector3 contactNormal{0.f, 1.f, 0.f};
    // The node of the body the wheel stands on; null for none.
    Node* contactNode = nullptr;
    // 0 with the suspension fully stretched, 1 fully pressed.
    float compression = 0.f;
    // Newtons the suspension pushes with: the weight this wheel carries.
    float load = 0.f;
    // Degrees, positive to the left.
    float steer = 0.f;
    // Degrees the wheel has turned around its axle, 0 to 360, and degrees per second;
    // positive rolls the vehicle forward.
    float spin = 0.f;
    float spinSpeed = 0.f;
    // How much faster (positive) or slower the tyre turns than the ground passes under it,
    // as a fraction of the ground's speed: 0 grips, 1 and more spins, -1 is locked.
    float slip = 0.f;
    // Degrees between where the wheel points and where it moves.
    float sideSlip = 0.f;
};

// A car, a truck, a three-wheeler: a body on wheels with suspension, an engine, a gear box
// and steering. It goes on the node that has a dynamic Collider, which is the chassis; the
// wheels are not bodies, each is a cast from the chassis down to the ground.
//
// The vehicle's forward is the node's -Z and its up is +Y. A wheel left of the middle
// (x below 0) and one right of it at the same place along Z make an axle: they share a
// differential when driven, and an anti-roll bar.
//
// A vehicle is made when its chassis body exists and the scene simulates, and made again
// when the body is rebuilt or a setting changes; nothing has to be called.
class MH_API Vehicle : public NodeObject
{
public:
    enum class WheelCast
    {
        Ray,     // one ray down the middle of the wheel: cheap, sinks into kerbs and steps
        Cylinder // the wheel's own shape: climbs kerbs and feels the tyre's width
    };

    static const char* wheelCastName(WheelCast cast);
    static bool wheelCastFromName(const char* name, WheelCast& out);

    static constexpr int kMaxWheels = 16;
    static constexpr int kMaxGears = 12;

    Vehicle();
    ~Vehicle() override;

    // At most kMaxWheels.
    void setWheels(std::vector<VehicleWheel> wheels);
    const std::vector<VehicleWheel>& wheels() const { return m_wheels; }
    // Four wheels at the corners of a box of these half sizes around `center`, in the node's
    // space: the front pair steers, the rear pair is driven and has the hand brake.
    void fillCar(const vector3& center, const vector3& halfExtents);
    // The node that shows a wheel, as VehicleWheel::node names it; null for none, for a name
    // the scene does not have, and for the vehicle's own node or one above it.
    Node* wheelNode(int index) const;
    // Puts every wheel that has a node where that node is. Returns how many it moved.
    int wheelPositionsFromNodes();

    // Engine: the most torque (N·m), and the revolutions per minute it idles and tops at.
    void setMaxTorque(float torque);
    float maxTorque() const { return m_maxTorque; }
    void setMinRpm(float rpm);
    float minRpm() const { return m_minRpm; }
    void setMaxRpm(float rpm);
    float maxRpm() const { return m_maxRpm; }

    // Gear box. Automatic changes gear by itself and reverses when the throttle is negative;
    // otherwise the game calls setGear. A ratio is engine turns per turn of the gear box's
    // output: first gear first. At most kMaxGears.
    void setAutomatic(bool automatic);
    bool automatic() const { return m_automatic; }
    void setGearRatios(std::vector<float> ratios);
    const std::vector<float>& gearRatios() const { return m_gearRatios; }
    void setReverseRatio(float ratio);
    float reverseRatio() const { return m_reverseRatio; }
    void setShiftUpRpm(float rpm);
    float shiftUpRpm() const { return m_shiftUpRpm; }
    void setShiftDownRpm(float rpm);
    float shiftDownRpm() const { return m_shiftDownRpm; }
    // Turns of the gear box's output per turn of the wheels.
    void setDifferentialRatio(float ratio);
    float differentialRatio() const { return m_differentialRatio; }
    // How much faster one wheel of an axle may turn than the other before all the torque
    // goes to the slower one. 1 locks the two together; a large number is an open differential.
    void setLimitedSlip(float ratio);
    float limitedSlip() const { return m_limitedSlip; }

    // N/m of the bar that ties the two suspensions of an axle. 0 is none.
    void setAntiRoll(float stiffness);
    float antiRoll() const { return m_antiRoll; }
    // The most the vehicle may lean from upright, in degrees. 180 lets it roll over.
    void setMaxTilt(float degrees);
    float maxTilt() const { return m_maxTilt; }
    // Moves the centre of mass from the middle of the collider, in metres along the node's
    // axes. A car that rolls over in corners wants it lower: (0, -0.3, 0).
    void setCenterOfMass(const vector3& offset);
    const vector3& centerOfMass() const { return m_centerOfMass; }
    // With the centre of mass moved, the body is harder to turn the farther it goes: its
    // inertia is the collider's, counted from the new centre. That makes the springs a
    // little stiffer, and the vehicle rests a few centimetres higher. With this on, the
    // inertia stays the collider's own, so the vehicle rests where it does with the centre
    // in the middle, and two vehicles tied by a joint stand level whatever centre each
    // has. Off by default.
    void setKeepInertia(bool keep);
    bool keepInertia() const { return m_keepInertia; }
    void setWheelCast(WheelCast cast);
    WheelCast wheelCast() const { return m_wheelCast; }

    // What the driver does; it may change every frame. Throttle is -1 to 1 (negative is
    // reverse on an automatic), steer is -1 (left) to 1 (right), the brakes are 0 to 1.
    void setInput(float throttle, float steer, float brake, float handBrake);
    float throttle() const { return m_throttle; }
    float steer() const { return m_steer; }
    float brake() const { return m_brake; }
    float handBrake() const { return m_handBrake; }

    // -1 reverse, 0 neutral, 1 first. On an automatic it reads the gear the box chose.
    void setGear(int gear);
    int gear() const;
    float rpm() const;
    // Metres per second along the vehicle's forward; negative going backwards.
    float speed() const;
    // True while the vehicle exists in the physics world.
    bool built() const;
    // False for an index out of range and while not built.
    bool wheelState(int index, VehicleWheelState& out) const;

    void bindWorld(PhysicsWorld* world);
    PhysicsWorld* world() const { return m_world; }

protected:
    void onDetached() override;

private:
    friend class PhysicsWorld;

    void changed();

    PhysicsWorld* m_world = nullptr;
    std::vector<VehicleWheel> m_wheels;
    float m_maxTorque = 500.f;
    float m_minRpm = 1000.f;
    float m_maxRpm = 6000.f;
    bool m_automatic = true;
    std::vector<float> m_gearRatios{2.66f, 1.78f, 1.3f, 1.f, 0.74f};
    float m_reverseRatio = 2.9f;
    float m_shiftUpRpm = 4000.f;
    float m_shiftDownRpm = 2000.f;
    float m_differentialRatio = 3.42f;
    float m_limitedSlip = 1.4f;
    float m_antiRoll = 1000.f;
    float m_maxTilt = 180.f;
    vector3 m_centerOfMass{0.f, 0.f, 0.f};
    WheelCast m_wheelCast = WheelCast::Cylinder;
    float m_throttle = 0.f;
    float m_steer = 0.f;
    float m_brake = 0.f;
    float m_handBrake = 0.f;
    int m_gear = 1;
    // Appended.
    bool m_keepInertia = false;
};

} // namespace mh
