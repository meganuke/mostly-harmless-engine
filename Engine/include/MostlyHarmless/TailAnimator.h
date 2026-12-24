#pragma once

#include "MostlyHarmless/AnimCurve.h"
#include "MostlyHarmless/Api.h"
#include "MostlyHarmless/NodeObject.h"
#include "MostlyHarmless/Quaternion.h"
#include "MostlyHarmless/Vector3.h"

#include <memory>
#include <string>
#include <vector>

#include <nlohmann/json.hpp>

namespace mh
{

// One line of bones: from `start` down to `end`.
struct TailChain
{
    // The first bone that moves: a node under the character.
    std::string start;
    // The last one, a node under `start`. Empty: the first child of each bone is followed, down
    // to a bone that has none.
    std::string end;
};

enum class TailColliderShape
{
    Sphere,
    // Two balls of `radius`, `height` apart along the node's Y, and what is between them.
    Capsule,
    Box,
    // The plane through the point, across the node's Y. The bones stay on the side Y points
    // to: a floor.
    Plane
};

// "sphere", "capsule", "box", "plane" as saved.
MH_API const char* tailColliderShapeName(TailColliderShape shape);
MH_API bool tailColliderShapeFromName(const std::string& name, TailColliderShape& shape);

// A shape the bones stay out of, carried by a node.
struct TailCollider
{
    // The node's name: looked for under the character, then in the whole scene.
    std::string node;
    TailColliderShape shape = TailColliderShape::Sphere;
    // From the node's origin, in metres, along the node's own axes (its scale is not applied).
    vector3 offset{};
    float radius = 0.1f;
    float height = 0.5f;
    vector3 halfSize{0.25f, 0.25f, 0.25f};
};

// How a point goes to where it is pulled when reactionSpeed is under 1, and a bone to where
// it is turned when rotationRelevancy is.
enum class TailSmoothing
{
    // A share of the way each tick.
    Quick,
    // Gathers speed and slows down on arriving.
    Accelerating,
    // At one speed.
    Linear
};

MH_API const char* tailSmoothingName(TailSmoothing smoothing);
MH_API bool tailSmoothingFromName(const std::string& name, TailSmoothing& smoothing);

enum class TailWave
{
    // A sine.
    Sine,
    // Smooth noise: it never repeats.
    Noise
};

MH_API const char* tailWaveName(TailWave wave);
MH_API bool tailWaveFromName(const std::string& name, TailWave& wave);

// Every setting of a TailAnimator. A value with a curve beside it is multiplied by the curve
// along the chain: the curve is read at 0 for the first bone and at 1 for the tip, and one
// with no keys is 1 everywhere.
struct TailAnimatorSettings
{
    // --- How it moves ---
    // 0: each bone holds to where the animation points it, like a branch. 1: each bone follows
    // the one before it, so a turn travels down the chain, like a tentacle or an animal's tail.
    // Over 1 (to 1.2) it follows it later still.
    float slithery = 1.f;
    AnimCurve slitheryCurve;
    // 0: the points hurry to where they are pulled. 1: they take their time, and the chain
    // curls more.
    float curling = 0.5f;
    AnimCurve curlingCurve;
    // How much of its speed a point keeps: 0 settles at once, 1 bounces.
    float springiness = 0.f;
    AnimCurve springinessCurve;
    // Under 1 the points go to their place more slowly, as under water.
    float reactionSpeed = 0.9f;
    AnimCurve reactionSpeedCurve;
    // Under 1 the turn the next bones follow comes more slowly: a lazier chain.
    float rotationRelevancy = 1.f;
    AnimCurve rotationRelevancyCurve;
    TailSmoothing smoothing = TailSmoothing::Accelerating;
    // Over 0 the start of the chain is kicked against the way its middle moves, so it goes on
    // swinging for a while after a move.
    float sustain = 0.f;
    // Over 0, chains of few long bones and of many short ones bend about the same.
    float unifyBendiness = 0.f;
    // 0 leaves the animation as it is, 1 is the whole motion.
    float weight = 1.f;
    AnimCurve weightCurve;

    // --- Limits ---
    // How far a bone may get longer than it is: 0 not at all, 1 as far as it is pulled.
    float maxStretching = 0.375f;
    // The most a bone turns away from where the animation points it, in degrees. 180 and over:
    // no limit.
    float angleLimit = 181.f;
    // Not zero: only the turn about this axis of the bone is held to angleLimit.
    vector3 angleLimitAxis{};
    // 0 stops at the limit at once, 1 is brought back softly.
    float limitSmoothing = 0.5f;
    // How much of the character's own movement the chain feels: 1 all of it, 0 none (the
    // chain goes with the character and only turns move it).
    float motionInfluence = 1.f;
    // The same for the movement up and down, used when motionInfluence is not 1: a jump.
    float motionInfluenceY = 1.f;
    // 0: free. 1, 2, 3: the bones do not move along the X, Y or Z of the bone before them.
    int axis2D = 0;

    // --- Shape ---
    // Turns the first bone, in degrees about its own axes.
    vector3 rotationOffset{};
    // Turns each bone a little more than the one before, in degrees: a curl.
    vector3 curving{};
    AnimCurve curvingCurve;
    // A pull in the world. (0, -1, 0) bends a slack tail a little, (0, -10, 0) lets it hang.
    vector3 gravity{};
    AnimCurve gravityCurve;
    // 1 is the length the bones have.
    float lengthMultiplier = 1.f;
    AnimCurve lengthCurve;
    // Where the last bone ends, from its origin and along its own axes. Zero: where its
    // first child is, or as far as the bone before is long.
    vector3 endOffset{};

    // --- Waving: the first bone swings by itself ---
    bool waving = true;
    TailWave wave = TailWave::Noise;
    float wavingSpeed = 3.f;
    float wavingRange = 0.8f;
    // How much of the swing goes about each axis of the first bone.
    vector3 wavingAxis{1.f, 1.f, 1.f};
    // Sine only: a second, slower wave on top.
    bool wavingCosine = false;
    // 0: each chain starts somewhere of its own. Another value: where the wave starts, so
    // chains given the same number wave together.
    float wavingCycle = 0.f;
    // Noise only: another number, another wave.
    float wavingAlternate = 1.f;

    // --- Wind ---
    // A push in the world, in the units of gravity.
    vector3 wind{};
    // How much its strength comes and goes: 0 steady, 1 from none to twice.
    float windGusts = 0.5f;
    // A push that keeps changing its way, as a share of the wind's strength.
    float windTurbulence = 0.f;
    // How fast the gusts and the turbulence change.
    float windSpeed = 1.f;

    // --- Colliders ---
    // How far a bone's origin stays from a collider, in metres.
    float radius = 0.05f;
    AnimCurve radiusCurve;
    // How much of its speed a point that touches a collider keeps: 1 slides, 0 sticks.
    float slippery = 1.f;
    // The slithery a bone takes while it touches a collider: 0 lies along it, 1 bounces off.
    float reflect = 0.f;

    // --- Deflection: a chain bent by a collider straightens toward the bend ---
    float deflection = 0.f;
    // The bend, in degrees, it starts at.
    float deflectionAngle = 10.f;
    // 0 at once, 1 comes and goes slowly.
    float deflectionSmooth = 0.f;
    // How much of it each bone before the bend takes: read from 0 at the first bone to 1 at
    // the bend.
    AnimCurve deflectionFalloff;
    // False: any bend counts, not only one against a collider.
    bool deflectOnlyCollisions = true;

    // --- Reaching: the chain bends for its tip to touch a point ---
    bool ik = false;
    // The node it reaches for: looked for under the character, then in the whole scene.
    std::string ikTarget;
    float ikBlend = 1.f;
    int ikIterations = 2;
    // How much of each turn a bone takes: the first bone this much, the last about a
    // quarter of it.
    float ikWeight = 0.65f;
    // The most a bone turns from the animation to reach, in degrees; the first bones less.
    float ikAngleLimit = 40.f;

    // --- Running ---
    // Ticks a second. The numbers above are tuned for 60.
    float updateRate = 60.f;
    // True: it starts settled, as if it had been running for a second.
    bool prewarm = false;
    // Over 0: further than this from the camera, in metres, it fades to the animation and
    // stops working.
    float maxDistance = 0.f;
    // Seconds that fade takes.
    float fadeTime = 0.75f;
};

// The settings as a scene file has them (docs/physics.md), one key a setting. Reading takes
// the keys that are there and leaves the other settings as they are; it returns the first key
// whose value is not of the kind it should be, or "" when every one is, and sets the others
// all the same. A curve is a list of keys, each {"t", "v"} with "interp" and "in"/"out" as a
// particle's curve has them, or a list of numbers spread evenly from the first bone to the tip.
// Writing leaves out the curves with no keys and the names that are empty.
MH_API std::string readTailAnimatorSettings(const nlohmann::json& json, TailAnimatorSettings& settings);
MH_API nlohmann::json writeTailAnimatorSettings(const TailAnimatorSettings& settings);
// A list of chains: each a bone's name, or {"start", "end"}. False when the list is not one or
// an item is not well made; the items that are stay in `out`.
MH_API bool readTailChains(const nlohmann::json& list, std::vector<TailChain>& out);
MH_API nlohmann::json writeTailChains(const std::vector<TailChain>& chains);
// A list of colliders: each {"node", "shape", "offset", "radius", "height", "halfSize"}.
MH_API bool readTailColliders(const nlohmann::json& list, std::vector<TailCollider>& out);
MH_API nlohmann::json writeTailColliders(const std::vector<TailCollider>& colliders);

// Procedural motion for chains of bones a character already has: tails, tentacles, ears,
// hair, antennae, a spine. After the animation has posed a chain, each bone's origin is
// carried by a point that keeps some of its speed and is pulled to where the bone before
// puts it; the bones are then turned, and moved, onto the points. A turn of the first bone
// travels down the chain, so it trails and whips behind the character, and the first bone
// can swing by itself. The mesh is the character's own: nothing new is drawn.
//
// It differs from SpringBones in what a bone follows: there each bone is a pendulum of its
// own, here it follows the bone before it, which is what makes a tail of it.
//
// It goes on a node of the character: the node that has the Animator, or a child of the
// character beside it. The bones are found by name under the character; a chain of plain
// nodes with no Animator works the same. It writes the bones' rotations and positions to
// their nodes and hands them to the Animator, which poses the skin. It needs no physics
// world. It runs while the scene runs; in the editor nothing moves.
class MH_API TailAnimator : public NodeObject
{
public:
    TailAnimator();
    ~TailAnimator() override;

    // Values out of range are brought into it.
    void setSettings(const TailAnimatorSettings& settings);
    const TailAnimatorSettings& settings() const;

    void setChains(std::vector<TailChain> chains);
    const std::vector<TailChain>& chains() const;
    void setColliders(std::vector<TailCollider> colliders);
    const std::vector<TailCollider>& colliders() const;

    // The settings' weight alone: what a game changes most.
    void setWeight(float weight);
    float weight() const;
    // A point in the world to reach for, in place of the node the settings name; reaching
    // has to be on (ik).
    void setIkTargetPosition(const vector3& position);
    void clearIkTargetPosition();

    // Scene::update, after the animation, while the scene runs. Finds the bones when the
    // scene's tree changed.
    void update(float dt);
    // Every point back on its bone: the next update starts from the animated pose.
    void resetSimulation();

    // After the last update: the chains whose bones were found, the bones of all of them,
    // and the colliders whose node was found.
    int resolvedChainCount() const;
    int simulatedBoneCount() const;
    int resolvedColliderCount() const;
    // Where the point that carries the bone called name is, in the world. False when no
    // chain has that bone.
    bool pointPosition(const std::string& name, vector3& out) const;
    // Where the chain that starts at that bone ends.
    bool tipPosition(const std::string& start, vector3& out) const;

protected:
    void onDetached() override;

private:
    struct Impl;
    std::unique_ptr<Impl> m_impl;
};

} // namespace mh
