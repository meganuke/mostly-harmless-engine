#pragma once

#include "MostlyHarmless/AnimCurve.h"
#include "MostlyHarmless/Api.h"
#include "MostlyHarmless/Layer.h"
#include "MostlyHarmless/NodeObject.h"
#include "MostlyHarmless/Quaternion.h"
#include "MostlyHarmless/Vector2.h"
#include "MostlyHarmless/Vector3.h"

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

#include <nlohmann/json.hpp>

namespace mh
{

struct TailFrame;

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

// What the first bone of a chain does.
enum class TailFirstBone
{
    // It turns, and its origin stays where the animation puts it.
    Turn,
    // It stays as the animation has it (rotationOffset and waving still turn it), and the
    // chain trails from its end.
    Anchor,
    // Its origin trails too, at the distance it has from its parent.
    Free
};

MH_API const char* tailFirstBoneName(TailFirstBone first);
MH_API bool tailFirstBoneFromName(const std::string& name, TailFirstBone& first);

// What of a chain is held out of the colliders.
enum class TailCollisionShape
{
    // A ball at each bone's origin.
    Points,
    // The bones as well: a capsule from each origin to the next, so nothing thin passes
    // between two of them.
    Chain
};

MH_API const char* tailCollisionShapeName(TailCollisionShape shape);
MH_API bool tailCollisionShapeFromName(const std::string& name, TailCollisionShape& shape);

// Every setting of a TailAnimator. A value with a curve beside it is multiplied by the curve
// along the chain: the curve is read at 0 for the first bone and at 1 for the tip, and one
// with no keys is 1 everywhere.
struct TailAnimatorSettings
{
    // --- How it moves ---
    TailFirstBone firstBone = TailFirstBone::Turn;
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
    // Over 0 each bone turns further than the one before asks of it, so a swing winds up
    // toward the tip and the chain knots; under 0 it turns less, and the swing dies out
    // along it. -1 to 1. It needs slithery.
    float tangle = 0.f;
    // Over 0 a roll of the first bone about the chain travels down it as a twist, the later
    // the higher; at 0 every bone rolls at once with the animation.
    float rollLag = 0.f;
    // 0 leaves the animation as it is, 1 is the whole motion.
    float weight = 1.f;
    AnimCurve weightCurve;
    // 0: the motion is on top of what the animation does with the bones. 1: the bones are
    // taken as they were when the scene started, whatever a clip does with them.
    float ignoreAnimation = 0.f;

    // --- Limits ---
    // How far a bone may get longer than it is: 0 not at all, 1 as far as it is pulled.
    float maxStretching = 0.375f;
    // The most a bone turns away from where the animation points it, in degrees. 180 and over:
    // no limit.
    float angleLimit = 181.f;
    // Not zero: only the turn about this axis of the bone is held to angleLimit.
    vector3 angleLimitAxis{};
    // With an axis: the least and the most it turns about it, in degrees, in place of the
    // same angleLimit both ways. Two equal numbers: not used.
    vector2 angleLimitRange{};
    // 0 stops at the limit at once, 1 is brought back softly.
    float limitSmoothing = 0.5f;
    // How much of the character's own movement the chain feels: 1 all of it, 0 none (the
    // chain goes with the character and only turns move it).
    float motionInfluence = 1.f;
    // The same for the movement up and down, used when motionInfluence is not 1: a jump.
    float motionInfluenceY = 1.f;
    // 0: free. 1, 2, 3: the bones do not move along the X, Y or Z of the bone before them.
    int axis2D = 0;
    // The bones only turn: they are never moved, so they keep the length the animation gives
    // them exactly. maxStretching then only says how loosely they follow.
    bool rotationOnly = false;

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
    // How much of the scene's wind it takes (Wind.h), on top of its own.
    float windInfluence = 1.f;

    // --- Colliders ---
    // How far a bone's origin stays from a collider, in metres.
    float radius = 0.05f;
    // Over 0: the radius is this share of the length of the bone before, in place of `radius`.
    float radiusFromLength = 0.f;
    AnimCurve radiusCurve;
    TailCollisionShape collisionShape = TailCollisionShape::Points;
    // How much of its speed a point that touches a collider keeps: 1 slides, 0 sticks.
    float slippery = 1.f;
    AnimCurve slipperyCurve;
    // The slithery a bone takes while it touches a collider: 0 lies along it, 1 bounces off.
    float reflect = 0.f;
    AnimCurve reflectCurve;
    // 0: a touch acts at once. Over 0 it comes and goes slowly and does not throw the point
    // off: a chain that shakes against a collider stops shaking.
    float collisionDamping = 0.f;
    AnimCurve collisionDampingCurve;
    // A point stops at the first collider that touches it. Cheaper; it shakes between two.
    bool cheapCollision = false;
    // Everything is taken by its outline on the world's XY plane, whatever its depth: a 2D game.
    bool collide2D = false;
    // The chains of this object stay out of one another.
    bool collideChains = false;
    // The bones stay out of the solid colliders of the scene's physics too (Collider.h, tile
    // maps, terrain, characters), of these layers. The character's own colliders are passed
    // through, and those of the nodes named and of the nodes under them.
    bool collideWorld = false;
    std::uint32_t worldLayers = kLayerAll;
    std::vector<std::string> worldIgnore;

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
    // With keys: in place of that falling off, ikWeight times this. 0 leaves a bone out.
    AnimCurve ikWeightCurve;
    // The most a bone turns from the animation to reach, in degrees; the first bones less.
    float ikAngleLimit = 40.f;
    // With keys: in place of the first bones turning less, ikAngleLimit times this.
    AnimCurve ikAngleLimitCurve;
    // The most a bone twists about itself to reach, in degrees. 180 and over: no limit.
    float ikTwistLimit = 181.f;
    // From the first bone to the last in place of from the last to the first: the chain
    // points at the target sooner and curls less.
    bool ikInvert = false;
    // It goes on from the bend it had the frame before in place of from the animation: with
    // few iterations it settles on a better one, and it does not come back by itself.
    bool ikContinuous = false;
    // Over 0 the point reached for is followed late, about this many half seconds.
    float ikSmoothing = 0.f;
    // Over 0 the bones get longer to reach a target out of reach, each by up to this share of
    // its length.
    float ikStretch = 0.f;
    AnimCurve ikStretchCurve;
    // 1: the last bone turns as the target node is turned, and its end touches it.
    float ikAlignEnd = 0.f;

    // --- Running ---
    // How fast time goes for the chain: 0.5 is slow motion, 0 holds it still.
    float timeScale = 1.f;
    // Ticks a second. The numbers above are tuned for 60.
    float updateRate = 60.f;
    // The most ticks in one frame. A longer frame drops the rest.
    int maxTicks = 4;
    // True: it starts settled, as if it had been running for a second.
    bool prewarm = false;
    // Over 0: further than this from the camera, in metres, it fades to the animation and
    // stops working.
    float maxDistance = 0.f;
    // Once near it stops only past maxDistance and this share of it, so it does not come and
    // go at the edge.
    float distanceMargin = 0.f;
    // The node the distance is measured from, in place of the camera: looked for in the scene.
    std::string distanceFrom;
    // The distance is measured on the ground, without the height.
    bool distanceFlat = false;
    // It does nothing while the chain is out of the camera's view, and goes on from the shape
    // it had when it comes back. A shadow that is in view stays still meanwhile.
    bool onlyWhenVisible = false;
    // The motion goes to the skin alone and the bones' nodes stay as the animation has them.
    // Cheaper, for a chain nothing hangs from. It needs an Animator.
    bool skinOnly = false;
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

    // Fades the motion out to the animation in fadeTime, and back in.
    void setFaded(bool faded);
    bool faded() const;

    // One update by itself, after the animation. The scene does the same for all of its tail
    // animators together with the calls below, the middle one on several threads.
    void update(float dt);
    // Finds the bones when the scene's tree changed. True when it looked for them.
    bool refresh();
    // On the frame's thread: reads the pose, and says whether there is something to work out.
    bool prepare(float dt, const TailFrame& frame);
    // On any thread: works the motion out. Reads and writes nothing but this object, and
    // reads the physics world when collideWorld is on.
    void simulate();
    // On the frame's thread: writes the bones.
    void apply();
    // The nodes it moves, and the ones it reads that another tail animator may move: the
    // first bones, the colliders and what is reached for.
    void movedNodes(std::vector<const Node*>& out) const;
    void watchedNodes(std::vector<const Node*>& out) const;

    // Every point back on its bone: the next update starts from the animated pose.
    void resetSimulation();
    // Gives the bones back to the animation: what it last wrote on the nodes is taken back
    // and the Animator is no longer told, until the next update. The scene calls it for one
    // whose node was made inactive.
    void rest();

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
