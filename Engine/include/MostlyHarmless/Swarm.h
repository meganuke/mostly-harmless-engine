#pragma once

#include "MostlyHarmless/Api.h"
#include "MostlyHarmless/Matrix4.h"
#include "MostlyHarmless/Mesh.h"
#include "MostlyHarmless/NodeObject.h"
#include "MostlyHarmless/Vector3.h"

#include <cstdint>
#include <deque>
#include <memory>
#include <string>
#include <utility>
#include <vector>

// Defined when a Swarm has states for its agents (ignite, slow, burning, the fire emitter):
// game code that must also build against an engine from before them can ask for it.
#define MH_SWARM_STATES 1

namespace mh
{

struct AnimationClip;
class GpuCompute;
class Material;
class Navigation;
class PhysicsWorld;
class RenderSystem;

// One agent as the GPU keeps it, and as takeAgents hands it back.
struct SwarmRagdollRig;

struct SwarmAgent
{
    vector3 position; // the centre of its sphere, in the world
    float radius = 0.f;
    vector3 velocity;
    float speed = 0.f;   // the speed it walks at; negative while a blast has it in the air
    float alive = 0.f;   // 0: a free slot, 1: alive, 2: dead and lying, 3: dead and a rag doll
    float health = 0.f;
    float heading = 0.f; // radians, 0 is +Z
    float walked = 0.f;  // metres, for its animation (a rag doll: which doll it has)
};

// A state some agents of a swarm can be in (Swarm::setStatusTypes): what it does to them and
// what shows it. The scene file's "statuses".
struct SwarmStatusType
{
    // What the game calls it: "fire", "ice", "tar", "poison".
    std::string name;
    // The share of its speed an agent in it walks at: 1 changes nothing, 0.25 a quarter,
    // 0 stands still, above 1 faster (up to 4).
    float speed = 1.f;
    // The health it loses each second. 0: none.
    float damage = 0.f;
    // How long it lasts on an agent after it leaves a zone that gave it (addStatusZone, a
    // "SwarmStatus" node).
    float linger = 0.5f;
    // What shows it: the name of a child of the swarm's node with a ParticleEmitter. The
    // swarm has that emitter put out `rate` particles a second at each agent in the state
    // (ParticleEmitter::emitAt), the emitter's own maxParticles being the most alive at once.
    // Give the emitter a rate of 0, so it emits nothing of its own, and world space. Empty:
    // nothing is shown.
    std::string emitter;
    float rate = 8.f;
    // Spreading, off by default: the chance each second that an agent touching one in this
    // state catches it (0: it does not spread; 1 is nearly sure within a second of touching),
    // and how long the caught state lasts. In a packed crowd a state that spreads and lasts
    // reaches everyone: keep spreadSeconds short, or the chance low, for one that dies out.
    float spread = 0.f;
    float spreadSeconds = 3.f;
    // A tint, off by default: with tintAmount above 0, an agent in this state is drawn with
    // its material's colour moved that much (0 to 1) towards `tint`. When an agent is in
    // several tinted states, the first of the list shows. Each tinted state makes the swarm
    // keep one more set of draws, used or not. A corpse that is a rag doll is drawn without
    // the tint.
    vector3 tint{1.f, 1.f, 1.f};
    float tintAmount = 0.f;
    // The share of its damage an agent in this state deals to what it attacks
    // (Swarm::addTarget): 1 changes nothing, 0 it deals none (frozen, stunned), 2 twice.
    float attack = 1.f;
};

// A batch of agents put in the swarm: count of them spread over a box, in the world.
struct SwarmSpawn
{
    vector3 center;
    vector3 halfSize{1.f, 0.f, 1.f};
    int count = 0;
};

// One more model the agents of a swarm are drawn as (Swarm::setVariants): a skinned mesh
// of the library and its material, the swarm's own when empty.
struct SwarmVariant
{
    std::string meshId;
    std::string materialId;
};

// What a SwarmVariant names, found by whoever draws the swarm (Swarm::submit).
struct SwarmModel
{
    const Mesh* mesh = nullptr;
    const Material* material = nullptr;
};

// What happened in the swarm, told some frames after it did.
struct SwarmEvent
{
    enum class Kind
    {
        Death, // an agent's health ran out: where it was, and which
        Hit,   // a shot (Swarm::shoot) found an agent: where, which, and the shot's tag
        Miss   // a shot found nobody: its tag
    };
    Kind kind = Kind::Death;
    vector3 position;
    int agent = -1;
    int tag = 0;
};

// How many agents a frame drew (Swarm::takeDrawn), counted each way.
struct SwarmDrawn
{
    int total = 0;
    int whole = 0;    // with the mesh as it was made; the rest with its coarse triangles
    int walking = 0;  // going through the poses; the rest in a still one
    int shadowed = 0; // in a level that casts shadows
    int levels = 0;   // how many levels of detail the frame had
    int draws = 0;    // how many draws those levels are, with agents in them or not
    int tinted = 0;   // drawn with the tint of a state they are in
    int striking = 0; // drawn in a pose of the attack clip
};

// The agent nearest to a query's centre (Swarm::addQuery), as it was some frames ago.
struct SwarmFind
{
    bool found = false;
    vector3 position;
    vector3 velocity;
    float health = 0.f;
    int agent = -1;
};

// A crowd simulated on the GPU (GpuCompute.h): tens of thousands of agents that walk to a
// goal, do not overlap, and pile up and climb over each other where they cannot pass, a
// wall included. Each is a sphere to the simulation. It needs a renderer that computes
// (RenderSystem::compute); on one that does not, it does nothing and says so once.
//
// The swarm lives in a box around its node (the node's position; its rotation and scale
// are not read). Inside it, two things are worked out on the CPU and given to the GPU:
// the ground, as a height for each cell of a map (what a ray from the top of the box
// finds first among the static colliders, so a wall is a tall cell and nothing is under a
// bridge), and the way, as a direction for each cell (the cheapest path to the goal, where
// a wall is not closed but dear: agents go round it when there is a way round and to its
// foot when there is none). Both are made again by rebake, after a wall is built or falls: whole, or only where it stands.
//
// Characters and moving bodies push the agents aside; agents push no body.
//
// The game talks to it in rounds, one for each frame that simulates: what it asks (damage
// over a sphere, a capsule or a cone; a shot that hurts only the first agent it meets; who
// is nearest to a point; how many are inside a box) goes to the GPU with the round, and
// what the round found (those answers, who died, how many are alive, how many in each
// cell of a coarse map) comes back some frames later. Nothing is exact to the frame from
// the CPU's side, and it is not deterministic.
class MH_API Swarm : public NodeObject
{
public:
    Swarm();
    ~Swarm() override;

    // Half the size of the box. Changing it, the cell or the capacity starts over, empty.
    void setExtents(const vector3& extents);
    const vector3& extents() const { return m_extents; }
    // The side of a cell of the map, in metres. The map has 512 cells a side at most: a
    // larger box takes larger cells.
    void setCellSize(float size);
    float cellSize() const { return m_cellSize; }
    // The most agents alive at once, 64 to 262144.
    void setCapacity(int capacity);
    int capacity() const { return m_capacity; }
    // The most agents there will ever be, counting the ones that have died: "this level has
    // 1000 zombies". 0 is without end. Once that many have been put in (the initial
    // batches, every spawner and every spawn() together) no more come, until clear(). It
    // changes while it runs: raising it lets more in, and lowering it under what is
    // already in takes nobody away.
    void setTotalLimit(int limit) { m_totalLimit = limit < 0 ? 0 : limit; }
    int totalLimit() const { return m_totalLimit; }
    // How many of the total are still to come: -1 with no total. With aliveCount(), what a
    // level counts down: remaining() + aliveCount() is how many are left to kill.
    int remaining() const { return m_totalLimit > 0 ? (m_totalLimit > m_spawned ? m_totalLimit - m_spawned : 0) : -1; }

    // The agents: the sphere they are, how tall they are drawn, and how they move. These
    // apply to agents spawned after.
    void setAgentRadius(float radius);
    float agentRadius() const { return m_agentRadius; }
    void setAgentHeight(float height);
    float agentHeight() const { return m_agentHeight; }
    void setAgentSpeed(float speed) { m_agentSpeed = speed < 0.f ? 0.f : speed; }
    float agentSpeed() const { return m_agentSpeed; }
    // What an agent takes before it dies.
    void setAgentHealth(float health) { m_agentHealth = health < 0.01f ? 0.01f : health; }
    float agentHealth() const { return m_agentHealth; }
    // 0 to 1: how much each agent's speed differs from agentSpeed.
    void setSpeedVariation(float variation) { m_speedVariation = variation < 0.f ? 0.f : (variation > 0.9f ? 0.9f : variation); }
    float speedVariation() const { return m_speedVariation; }

    // These change while it runs.
    void setAcceleration(float acceleration) { m_acceleration = acceleration < 0.f ? 0.f : acceleration; }
    float acceleration() const { return m_acceleration; }
    // The tallest step an agent walks up by itself.
    void setStepHeight(float height);
    float stepHeight() const { return m_stepHeight; }
    // How fast an agent climbs over the ones that stop it. 0: they never pile up.
    void setClimbSpeed(float speed) { m_climbSpeed = speed < 0.f ? 0.f : speed; }
    float climbSpeed() const { return m_climbSpeed; }
    // The pile at the foot of a wall: metres of height for each metre from the wall. The
    // agents climb over each other only where the way goes up a wall, and no higher than
    // this slope lets them, so the crowd behind stays on the ground. 0.25 (a long ramp) to 3.
    void setPileSlope(float slope);
    float pileSlope() const { return m_pileSlope; }
    // What a metre of wall costs the way, in metres of walking: high and they look for a
    // gap, low and they go straight at it.
    void setClimbCost(float cost);
    float climbCost() const { return m_climbCost; }

    // Other ways when the way is jammed. With a patience above 0 the map holds three ways
    // and each agent follows one, by its level: 0, the cheapest way (all start on it); 1, the
    // cheapest way when a cell where agents stand held up costs more, worked out again about
    // once a second; 2, the same with climbing at overClimbCost, which goes over what
    // the others go round. No agent follows its way where it turns back against the
    // cheapest one. An agent is held up while it gets nearer the goal, by the cheapest way,
    // at under half its speed, looked at each second: one that only moves where it stands,
    // or goes back, is. Held up for its patience (seconds; each
    // agent's own is from half of this to half as much again) goes up a level, and never
    // down while it is held up: it is back on level 0 once its way and the cheapest are the
    // same again and it walks, which is past what jammed it, or once it is held up on level
    // 2 and the cheapest way from where it stands is no longer jammed. So where a gap jams,
    // those at its mouth keep going through it, those behind try the next gap, and those
    // held up there too go over the wall, walking over the ones that wait to reach it (an
    // agent on level 2 climbs one agent high anywhere, not only at the foot of a wall, and
    // at the foot of the wall its way goes up it pulls itself up, alone too).
    // 0 (the default): one way, as without this.
    void setPatience(float seconds);
    float patience() const { return m_patience; }
    // How many times more a cell packed with held up agents costs the ways of levels 1 and
    // 2, on top of what it costs the cheapest way.
    void setCrowdCost(float cost);
    float crowdCost() const { return m_crowdCost; }
    // What a metre of wall costs the way of level 2, as climbCost does the others'.
    void setOverClimbCost(float cost);
    float overClimbCost() const { return m_overClimbCost; }
    // How many ways the map holds: 3 with a patience, else 1.
    int wayLevels() const { return m_patience > 0.f ? 3 : 1; }
    // How many of the living follow the way of a level, as of the last round that arrived.
    int onWay(int level) const;

    // How long a dead agent lies where it fell before its slot is free for another.
    void setCorpseSeconds(float seconds) { m_corpseSeconds = seconds < 0.f ? 0.f : seconds; }
    float corpseSeconds() const { return m_corpseSeconds; }

    // Where they go, in the world.
    void setGoal(const vector3& goal);
    const vector3& goal() const { return m_goal; }

    // What the agents are drawn as: a skinned mesh of the scene's library and the clips
    // it walks and dies with (resource paths, as an Animator's clip). With no mesh, or
    // one with no skin, they are plain capsules. Without a death clip the dead are laid
    // down where they fall, in the pose they had.
    //
    // The clips are sampled once into poseCount poses each, and every draw has one pose
    // for all its copies: an agent walks through the poses in step with the clock, each
    // starting from a pose of its own, so a crowd is never in step, but an agent does not
    // slow its legs when it slows down. Death plays once from the moment it dies.
    void setModel(std::string meshId, std::string walkClip, std::string deathClip = {});
    const std::string& meshId() const { return m_meshId; }
    const std::string& walkClip() const { return m_walkClipId; }
    const std::string& deathClip() const { return m_deathClipId; }
    // A mesh that is in no library, for a caller that keeps it alive itself. It wins over
    // meshId and is not saved.
    void setModelMesh(const Mesh* mesh);
    // More models, for a crowd that is not one character: every agent is drawn as one of
    // the models, meshId (when there is one) and these, always the same one, in equal
    // shares. Each is a skinned mesh of the library with one material; an empty material
    // is the swarm's. They walk and die with the same clips, so their skeletons have to
    // carry the bone paths the clips name. Each model costs the draws of one (two a
    // pose), so lower poseCount as the list grows. Up to kMaxVariants; the rest is dropped.
    static constexpr int kMaxVariants = 32;
    void setVariants(std::vector<SwarmVariant> variants);
    const std::vector<SwarmVariant>& variants() const { return m_variants; }
    // 1 to 64. More is smoother and costs more draws: there are two draws a pose.
    void setPoseCount(int count);
    int poseCount() const { return m_poseCount; }
    // The size the model is drawn at, its own turn about Y in degrees (a model that
    // faces +Z needs none), and how much the agents differ in size, 0 to 0.5.
    void setModelScale(float scale) { m_modelScale = scale < 0.001f ? 0.001f : scale; }
    float modelScale() const { return m_modelScale; }
    void setModelYaw(float degrees) { m_modelYaw = degrees; }
    float modelYaw() const { return m_modelYaw; }
    void setSizeVariation(float variation) { m_sizeVariation = variation < 0.f ? 0.f : (variation > 0.5f ? 0.5f : variation); }
    float sizeVariation() const { return m_sizeVariation; }
    // How fast the walk clip plays, 1 as it was made.
    void setWalkRate(float rate) { m_walkRate = rate < 0.f ? 0.f : rate; }
    float walkRate() const { return m_walkRate; }
    // The detail an agent is drawn with goes by how far it is from the camera. Every one
    // of these distances is multiplied by the project's bias (Lod.h) before it is used.
    //
    // Farther than lodDistance an agent is drawn with the mesh's coarse triangles (the
    // same the engine draws a far mesh with), and farther than drawDistance it is not
    // drawn. Out of the camera's sight it never is.
    void setLodDistance(float distance) { m_lodDistance = distance < 0.f ? 0.f : distance; }
    float lodDistance() const { return m_lodDistance; }
    void setDrawDistance(float distance) { m_drawDistance = distance < 1.f ? 1.f : distance; }
    float drawDistance() const { return m_drawDistance; }
    // Farther than this an agent does not walk through the poses: it stands in a still
    // one, always the same, and a dead one lies as the death clip ends. It still moves,
    // is hurt and dies as any other. 0: every agent drawn walks. What this saves is draws,
    // not work for each agent: a level that walks costs a draw for each pose of the walk
    // and of the death, a still one farPoses + 1, for every model, with agents in it or not.
    void setAnimationDistance(float distance) { m_animationDistance = distance < 0.f ? 0.f : distance; }
    float animationDistance() const { return m_animationDistance; }
    // 1 to 4: how many poses of the walk the still agents are given, each agent always
    // the same one, so that they are not all one figure.
    void setFarPoses(int count) { m_farPoses = count < 1 ? 1 : (count > 4 ? 4 : count); }
    int farPoses() const { return m_farPoses; }
    // The agents nearer than shadowDistance cast shadows, on a renderer that can
    // (RenderSystem::instancesCastShadows). 0: those nearer than lodDistance, the ones
    // drawn whole. While any does, the shadow maps are drawn again every frame.
    void setCastShadows(bool cast) { m_castShadows = cast; }
    bool castShadows() const { return m_castShadows; }
    void setShadowDistance(float distance) { m_shadowDistance = distance < 0.f ? 0.f : distance; }
    float shadowDistance() const { return m_shadowDistance; }
    // Each distance at which something changes (triangles, shadow, walking) starts a
    // level of detail, and each level has its own draws: kMaxLevels at most.
    static constexpr int kMaxLevels = 4;

    // The library material the agents are drawn with. Empty: the untextured one.
    void setMaterialId(std::string id) { m_materialId = std::move(id); }
    const std::string& materialId() const { return m_materialId; }

    // The batches put in when the simulation starts (the scene file's "spawn").
    void setInitialSpawns(std::vector<SwarmSpawn> spawns) { m_initialSpawns = std::move(spawns); }
    const std::vector<SwarmSpawn>& initialSpawns() const { return m_initialSpawns; }

    // Puts agents in: they appear at the next frame drawn. Returns how many fitted.
    int spawn(const SwarmSpawn& batch);
    // Removes every agent.
    void clear();
    // How many agents have been put in since the last clear.
    int spawned() const { return m_spawned; }
    // How many more fit right now.
    int room() const;

    // Damage, applied once at the next round to every agent inside: a sphere, a capsule
    // between two points, or a cone from its apex along a direction (angle is from the
    // axis to the edge, in degrees). A round takes kMaxShapes of these, shots and queries
    // together; more wait for the next.
    void damageSphere(const vector3& center, float radius, float amount);
    // An explosion: everyone within radius of center takes amount of damage and, alive or
    // dead, is thrown away from it and up, push metres a second at the centre and less
    // farther out (none at the edge), lift the share of it that goes up (0 flat along the
    // ground, 1 as much up as out). They fly until they land, slide a little, and the
    // living walk on. Pushes add up and an agent never goes faster than 40 m/s.
    void blast(const vector3& center, float radius, float amount, float push, float lift = 0.8f);
    void damageCapsule(const vector3& a, const vector3& b, float radius, float amount);
    void damageCone(const vector3& apex, const vector3& direction, float range, float angle, float amount);
    // The states its agents can be put in, which the game defines (SwarmStatusType): fire,
    // ice, tar, poison, whatever a state that changes the speed, hurts over time and shows
    // an effect can stand for. kMaxStatusTypes at most; a state is known by its place in
    // the list, or by its name through statusIndex (-1: none of that name). Changing the
    // list keeps the agents in the states they were in, by place.
    static constexpr int kMaxStatusTypes = 8;
    void setStatusTypes(std::vector<SwarmStatusType> types);
    const std::vector<SwarmStatusType>& statusTypes() const { return m_statusTypes; }
    int statusIndex(const std::string& name) const;
    // Puts every living agent inside a sphere, or a capsule between two points, in a state
    // for `seconds`, at the next round (a shape of the round, like damage). One already in it
    // keeps the longer time. While in it, it walks at the state's share of its speed, loses
    // the state's damage each second, and dies of that as of any damage (a Death event, a rag
    // doll). In several states at once the shares multiply and the damages add. A state stays
    // on a corpse until its time is up, so what it shows stays too.
    void applyStatus(int type, const vector3& center, float radius, float seconds);
    void applyStatusCapsule(int type, const vector3& a, const vector3& b, float radius, float seconds);
    // A place that keeps putting whoever is inside in a state, every round, until it is
    // removed: tar on the ground, a cloud of poison. An agent that leaves it stays in the
    // state for the state's `linger` seconds more. kMaxStatusZones at most; -1 when all are
    // in use. The scene has its own way to make one, with no code: a node named
    // "SwarmStatus <state's name> ..." with a collider (a trigger, so nothing bumps into
    // it): a sphere as it is, a capsule along its axis, a box as the capsule along its longer
    // side on the ground. Such nodes are looked for a few times a second, wherever they are
    // in the scene, and may move.
    static constexpr int kMaxStatusZones = 24;
    int addStatusZone(int type, const vector3& a, const vector3& b, float radius);
    void setStatusZone(int zone, const vector3& a, const vector3& b, float radius);
    void removeStatusZone(int zone);
    // How many zones the scene's nodes make, as of the last look.
    int sceneStatusZones() const { return static_cast<int>(m_sceneZones.size()); }
    // Where the agents in a state are, alive or dead: the middle of each, as of the last
    // look (the GPU is asked ten times a second while any state may be on, and answers a few
    // frames later). What a state's emitter is fed from, and there for a game that shows a
    // state its own way. Empty for a state nobody is in.
    const std::vector<vector3>& inStatus(int type) const;
    // Reads the scene's "NavArea <cost> ..." nodes (Navigation.h) when it works out the way
    // to the goal: a cell inside such a box costs that many times more to cross, so the crowd
    // goes round mud and keeps to a road, and one with cost 0 is avoided as far as there is
    // another way. On by default. The areas are read again whenever the way is worked out
    // (the goal moved, the map was baked). Links are not read: an agent already walks off
    // any drop, and climbs what is in its way by piling, so a link would tell it nothing new.
    void setNavAreas(bool read)
    {
        m_flowNeeded = m_flowNeeded || read != m_navAreas;
        m_navAreas = read;
    }
    bool navAreas() const { return m_navAreas; }
    // The way to the goal keeps to the floor of the scene's Navigation: off unless set. On,
    // ground that the navigation does not have as floor costs a thousand times more to
    // cross, as inside a "NavArea 0": the strip beside every wall that is narrower than the
    // agents the navigation was baked for, a gap they do not fit through, what lies under a
    // low ceiling, a slope too steep. So the crowd goes where a NavAgent would while there is
    // such a way, and crosses the rest only where there is none: no ground is closed, or
    // whoever is shoved off the floor would have no way back.
    //
    // The navigation is the one of the scene made for the narrowest agents at least as wide
    // as agentRadius (else the widest), a mesh or a grid, on the XZ plane. It is looked for
    // when the map is made and about once a second after; the floor is read from it once it
    // is baked, and again whenever it changes (Navigation::revision), a little each update,
    // and the ways are then worked out again a little each frame. A cell is floor where
    // the navigation has floor under its middle or under one of four points toward its
    // corners, at the height of the map's ground there. While the navigation has a bake to
    // do (Navigation::bakePending, baking) its floor is not read: once it has. With no
    // navigation, or one not baked yet, the way is as with this off. Its links are not read.
    void setNavMesh(bool follow);
    bool navMesh() const { return m_navMesh; }
    // How many cells of the map are on the navigation's floor, as it was last read. -1
    // while none has been read.
    int navFloorCells() const;
    // How far the goal is from a place by the cheapest way, in metres of walking: what an
    // agent's getting on is measured by (setPatience). Ground that costs more to cross (a
    // navigation area) counts for more; being off the navigation's floor does not. -1
    // outside the box, where no way leads to the goal and before the first update.
    float goalDistanceAt(const vector3& world) const;
    // The way an agent standing at a place is told to walk to reach the goal: a unit vector
    // on XZ, zero at the goal, outside the box and before the first update.
    vector3 flowAt(const vector3& world) const;
    // The same for the way of a level (setPatience); the cheapest way when the map does not
    // hold that level.
    vector3 flowAt(const vector3& world, int level) const;

    // A shot from a point to another, radius thick: only the first agent it meets is
    // hurt. What it met comes back as an event (Hit or Miss) carrying tag.
    void shoot(const vector3& from, const vector3& to, float radius, float amount, int tag = 0);

    // Who is nearest to a point, within a radius: asked again every round until removed.
    // addQuery returns its handle, or -1 when kMaxQueries are in use.
    int addQuery(const vector3& center, float radius);
    void setQuery(int query, const vector3& center, float radius);
    void removeQuery(int query);
    // The last answer that arrived. False for a handle not in use.
    bool queryResult(int query, SwarmFind& out) const;

    // What the agents hurt. A target is something of the game's the swarm can reach (the
    // player, a tower, a barricade), told as a sphere or a capsule between two points, in
    // the world; move it with setTarget as the thing moves. Every living agent that touches
    // it, or comes within attackReach of touching, deals it agentDamage a second (times the
    // `attack` share of the states the agent is in). The swarm only adds up: what a target's
    // health is and what happens when it runs out is the game's. takeTargetDamage gives what
    // was dealt since it was last taken, and targetAttackers how many were at it, as of the
    // last round that arrived (a few frames old). -1 from addTarget when kMaxTargets are in
    // use. A target is not an obstacle: give the thing a collider, or the agents walk
    // through where it is.
    static constexpr int kMaxTargets = 16;
    int addTarget(const vector3& a, const vector3& b, float radius);
    void setTarget(int target, const vector3& a, const vector3& b, float radius);
    void removeTarget(int target);
    int targetAttackers(int target) const;
    float takeTargetDamage(int target);
    // Damage a second an agent deals to a target it reaches. 0: the agents hurt nothing.
    void setAgentDamage(float perSecond) { m_agentDamage = perSecond < 0.f ? 0.f : perSecond; }
    float agentDamage() const { return m_agentDamage; }
    // An attack that takes time. With attackSeconds at 0 (as it starts) an agent hurts a
    // target all the while it reaches it and walks on as if it were not there. Above 0, an
    // agent that reaches a target stops, turns to it and attacks, once every attackSeconds,
    // for as long as the target is in reach: each attack lands one blow, at the moment
    // attackStrike says (a share of the attack: 0.5 is the middle), worth agentDamage times
    // attackSeconds, so the damage a second is the same and comes in blows. While it attacks
    // it is drawn in the poses of the attack clip (setAttackClip), stretched over
    // attackSeconds; with no attack clip it stands in its walk. A slowed agent attacks as
    // much slower. The target gone or out of reach, it walks again.
    void setAttackSeconds(float seconds);
    float attackSeconds() const { return m_attackSeconds; }
    void setAttackStrike(float share);
    float attackStrike() const { return m_attackStrike; }
    // A clip file, as the walk and the death clips (setModel).
    void setAttackClip(std::string clip);
    const std::string& attackClip() const { return m_attackClipId; }
    // How far beyond touching an agent still reaches a target, in metres.
    void setAttackReach(float metres) { m_attackReach = metres < 0.f ? 0.f : (metres > 10.f ? 10.f : metres); }
    float attackReach() const { return m_attackReach; }

    // A box of the world to count agents in, every round. -1 when kMaxZones are in use.
    int addZone(const vector3& low, const vector3& high);
    void setZone(int zone, const vector3& low, const vector3& high);
    void removeZone(int zone);
    // The last count that arrived.
    int zoneCount(int zone) const;

    // As of the last round that arrived: how many are alive, how many in the cell of the
    // density map over a point (kDensitySide cells a side over the box), and the centre of
    // the fullest cell within a radius of a point (false when none has anyone).
    int aliveCount() const { return m_alive; }
    int densityAt(float x, float z) const;
    // With a patience (setPatience), how many are held up (getting nearer the goal at under
    // half their speed for half a second and more) in the cell over a point of a finer map of
    // the box: about 1.2 m a cell, 256 a side at most.
    int heldUpAt(float x, float z) const;
    bool densest(const vector3& center, float radius, vector3& out, int* count = nullptr) const;

    // How many agents the last frame drew, near (the whole mesh) and far (its coarse
    // triangles): asked for now, answered some frames later. requestDrawn is false while
    // an answer is on its way; takeDrawn is true once, when it has arrived.
    bool requestDrawn();
    bool takeDrawn(int& nearCount, int& farCount);
    // The same answer, counted every way. One of the two takes it.
    bool takeDrawn(SwarmDrawn& drawn);

    // Appends what happened since the last call. True when it added anything.
    bool takeEvents(std::vector<SwarmEvent>& out);

    static constexpr int kMaxShapes = 64;
    static constexpr int kMaxQueries = 32;
    static constexpr int kMaxZones = 16;
    static constexpr int kDensitySide = 64;

    // The ground and the way are worked out again at the next update: after the colliders
    // of the scene changed.
    void rebake() { m_bakeNeeded = true; }
    // The same for what stands between boxMin and boxMax of the world only (their heights
    // are not read), as a barrier put up or taken away: the ground is looked at again there
    // at the next update, and the way is then worked out a little each frame, the agents
    // following the one they had until it is ready. Boxes asked for before an update are
    // done as one.
    void rebake(const vector3& boxMin, const vector3& boxMax);
    // Whether a way asked for with rebake(boxMin, boxMax) is still being worked out. With
    // setNavMesh, also while the scene's navigation bakes or has a bake to do (its first
    // among them), and while its floor is being read: the way is not the last one until
    // then. A bake the navigation has to do and does not begin is waited for three seconds
    // and no more, so this does not stay true for a navigation nobody updates.
    bool rebaking() const { return m_patchNeeded || (m_flowRunning && !m_flowCrowdOnly) || m_navWaiting; }
    // The ground under a point of the world as the swarm has it (the bottom of the box
    // before the first bake and outside it).
    float groundHeight(float x, float z) const;
    // Where an agent at a point of the world is told to walk (a unit vector on XZ, zero at
    // the goal and before the first bake), and how high above the ground the pile may
    // stand there. False outside the map.
    bool wayAt(float x, float z, vector3& direction, float& pile) const;
    // How many movers the last update gathered.
    int moverCount() const { return static_cast<int>(m_movers.size()); }

    // Asks for the agents as they are now; they arrive some frames later. False when the
    // last request has not arrived yet or nothing is simulated.
    bool requestAgents();
    // True once for each request, when it has arrived: out takes capacity() agents, the
    // free slots among them.
    bool takeAgents(std::vector<SwarmAgent>& out);

    // Rag dolls for the dead: how many of them can be one at a time, 0 for none. An agent
    // that dies takes a doll, a few points held together by sticks that fall, tumble and
    // stop at the ground and the walls of the map (the same map the agents walk on, so
    // nothing passes under a bridge), thrown as a blast threw it; it lies its corpseSeconds
    // and is gone. The GPU moves them all, so hundreds cost little. They touch neither each
    // other nor the bodies of the physics world, and nobody gets up from one. Dolls are handed
    // out in a ring: with fewer than die in corpseSeconds, or in one frame, the dead that find
    // none free fall as corpses with no doll; a doll is never taken from a corpse still lying. With several
    // models each has its equal share of the dolls, as it has of the agents. Only for
    // models that are humanoids by the names of their bones (SwarmRagdoll.h); with any other
    // the dead play the death clip, as with 0.
    //
    // A doll is drawn in pieces, the model cut where its joints are and each piece rigid:
    // a joint that folds shows it. Each model costs 22 more draws while there are dolls. Nearer
    // than lodDistance a doll has all its triangles and casts a shadow when the swarm does.
    static constexpr int kMaxRagdolls = 4096;
    void setRagdolls(int count);
    int ragdolls() const { return m_ragdolls; }
    // The dolls as they are now, asked for and arriving some frames later, as the agents
    // above: ragdolls() of them, kRagdollWords * 4 floats each (swarm_ragdoll.glsl says
    // what is where: the agent plus one, then the 15 points).
    static constexpr int kRagdollWords = 32;
    bool requestRagdolls();
    bool takeRagdolls(std::vector<float>& out);
    // What the dolls were last drawn as, asked for and arriving the same way. records: 16
    // floats a copy, the matrix of a piece of a doll, in runs of ragdollRun() copies, a run
    // for each model, each of the 2 levels of detail and each of the kRagdollSegments
    // pieces, in that order. counts: how many copies each run has.
    static constexpr int kRagdollSegments = 11;
    static constexpr int kRagdollLevels = 2;
    int ragdollRun() const { return m_dollPer; }
    bool requestRagdollDraws();
    bool takeRagdollDraws(std::vector<float>& records, std::vector<std::uint32_t>& counts);

    // Scene::update: counts the time to simulate and, with a physics world, bakes the map
    // when it is needed and gathers the movers. physics may be null: the ground is then
    // the bottom of the box.
    void update(float dt, const Matrix4& world, PhysicsWorld* physics);
    // Scene::draw: sends the GPU what changed, runs the steps the time asks for and draws
    // the agents. material is what materialId names, model what meshId names (null when
    // none), eye where the camera is. more is what variants() names, one for each and in
    // its order (a null mesh is one the library does not have; a null material is material).
    void submit(
        RenderSystem& renderSystem,
        const Material& material,
        const Mesh* model,
        const vector3& eye,
        const std::vector<SwarmModel>& more = {});
    // Before the renderer goes: gives its buffers back.
    void releaseGpu();
    bool simulating() const { return m_compute != nullptr; }
    // True once the first update has found where the box is and what its ground is.
    bool started() const { return m_started; }

protected:
    void onDetached() override;

private:
    struct Mover
    {
        float a[4];
        float b[4];
    };

    struct Shape
    {
        float a[4];
        float b[4];
        float c[4];
    };
    struct NewAgent
    {
        SwarmAgent agent;
        std::uint32_t slot[4];
    };
    struct Query
    {
        bool used = false;
        vector3 center;
        float radius = 0.f;
        SwarmFind result;
    };
    struct Zone
    {
        bool used = false;
        vector3 low;
        vector3 high;
        int count = 0;
    };
    struct OneShot
    {
        Shape shape;
        bool shot = false;
        int tag = 0;
    };
    // A round on its way back from the GPU.
    struct Round
    {
        std::uint32_t countsTicket = 0;
        std::uint32_t recordsTicket = 0;
        std::vector<std::uint32_t> counts;
        std::vector<float> records;
        // What each shape of the round was: -1 nothing to tell, 0..kMaxQueries-1 a query,
        // kShotBase + n the n-th shot (its tag in tags).
        std::vector<int> slots;
        std::vector<int> tags;
        std::vector<int> zones;
        // The targets of the round, in the order they were given, and the seconds of the
        // game the round stands for.
        std::vector<int> targets;
        float seconds = 0.f;
        // What an attack took when the round was asked for (0: no time).
        float attackSeconds = 0.f;
        std::uint32_t generation = 0;
        double time = 0.0;
    };
    struct Freeing
    {
        int slot = 0;
        double when = 0.0;
    };

    void restart();
    void pollRounds();
    void finishRound(Round& round);
    void queueRound(const void* params, std::size_t paramBytes, std::uint32_t agentGroups);
    // How many rays found ground.
    int bake(PhysicsWorld* physics);
    void bakePatch(PhysicsWorld& physics);
    void buildFlow();
    // Starts the way of a level of the map.
    void startFlow(int level);
    // The ways a part of the map that changed needs, one after the other.
    void startFlows();
    void updateCrowd(float dt);
    float crowdAt(int x, int z) const;
    // Goes on with the way for budgetMs milliseconds (to its end when negative). True
    // once the map holds it.
    bool stepFlow(double budgetMs);
    void gatherMovers(PhysicsWorld& physics);
    bool ensureGpu(RenderSystem& renderSystem);
    void rebuildMesh();
    // The poses of the model in use, sampled again when it or its clips changed. False
    // when the agents are capsules.
    bool bakePoses(const Mesh* model, const Material& material, const std::vector<SwarmModel>& more);
    // A level of detail of this frame: what its agents are drawn with.
    struct Level
    {
        bool whole = true;
        bool walking = true;
        bool shadowed = false;
    };
    // The levels the distances make, nearest first, and where each ends (ends[i] is where
    // level i gives way to i + 1). posed is false for capsules: they have no poses to stop.
    int buildLevels(bool posed, Level levels[kMaxLevels], float ends[kMaxLevels - 1]) const;
    bool ensureDrawBuffers(int models, int groups, int walks, int deaths, int walkingLevels, int stillLevels, int stills);
    // The materials the tinted are drawn with: a copy of a model's own for each tint.
    struct TintedMaterial
    {
        const Material* source = nullptr;
        int group = 0;
        std::unique_ptr<Material> material;
    };
    std::vector<TintedMaterial> m_tinted;
    int m_drawGroups = 1;
    int m_drawnBaseModels = 0;
    vector3 boxMin() const;
    vector3 boxMax() const;

    vector3 m_extents{50.f, 10.f, 50.f};
    float m_cellSize = 0.5f;
    int m_capacity = 16384;
    int m_totalLimit = 0;
    float m_agentRadius = 0.3f;
    float m_agentHeight = 1.7f;
    float m_agentSpeed = 3.f;
    float m_agentHealth = 100.f;
    float m_corpseSeconds = 2.f;
    float m_speedVariation = 0.25f;
    float m_acceleration = 12.f;
    float m_stepHeight = 0.4f;
    float m_climbSpeed = 2.5f;
    float m_climbCost = 6.f;
    float m_patience = 0.f;
    float m_crowdCost = 8.f;
    float m_overClimbCost = 1.f;
    float m_pileSlope = 0.7f;
    vector3 m_goal;
    std::string m_materialId;
    std::vector<SwarmSpawn> m_initialSpawns;

    vector3 m_center;
    bool m_centerKnown = false;
    bool m_started = false;
    bool m_bakeNeeded = true;
    int m_emptyBakes = 0;
    bool m_flowNeeded = true;
    // The part of the world rebake(boxMin, boxMax) asked for: low x, low z, high x, high z.
    bool m_patchNeeded = false;
    float m_patch[4] = {0.f, 0.f, 0.f, 0.f};
    // The way being worked out over several updates.
    struct FlowJob
    {
        // The level of the map it is for, and those that come after it.
        int level = 0;
        std::vector<int> after;
        int phase = 0;
        int pass = 0;
        int row = 0;
        std::vector<float> areaCost;
        // With setNavMesh: areaCost with what is off the navigation's floor made dear. Empty
        // when the navigation's floor is not in it.
        std::vector<float> stepCost;
        // What the way to the goal is from each cell, as `cost`, with the navigation's floor
        // left out of it: the metres of walking the held up are measured by.
        std::vector<float> plain;
        std::vector<float> cost;
        std::vector<std::int32_t> toward;
        std::vector<std::pair<float, std::uint32_t>> open;
        std::vector<std::uint32_t> settled;
        std::vector<std::uint8_t> done;
        std::vector<float> pile;
        std::vector<float> way;
        std::vector<float> smooth;
    };
    FlowJob m_flow;
    bool m_flowRunning = false;
    // The ways being worked out are only those of levels 1 and 2, for where the crowd stands now.
    bool m_flowCrowdOnly = false;
    bool m_mapDirty = false;
    // Only the ways of levels 1 and 2 changed in the map.
    bool m_crowdWayDirty = false;
    // How packed with held up agents each cell of their map is (1: its floor is full), smoothed over
    // time (it fills fast and empties slowly); what the way of level 1 was last worked out
    // from; and the seconds since.
    std::vector<float> m_crowd;
    std::vector<float> m_crowdUsed;
    // What the cheapest way costs from each cell of the map, in metres of walking.
    std::vector<float> m_cheapestCost;
    // The same with the navigation's floor left out of the cost (FlowJob::plain).
    std::vector<float> m_cheapestPlain;
    float m_crowdClock = 0.f;
    int m_mapWidth = 0;
    int m_mapDepth = 0;
    float m_mapCell = 0.5f;
    std::vector<float> m_heights;
    // What the GPU reads for each cell: height, way x, way z, and how high above the
    // ground the pile may stand there.
    std::vector<float> m_map;
    std::vector<Mover> m_movers;

    std::vector<NewAgent> m_pendingAgents;
    // The top of the slots ever given out, and those given back by the dead.
    int m_highWater = 0;
    std::vector<int> m_free;
    std::deque<Freeing> m_freeing;
    double m_simTime = 0.0;
    std::uint32_t m_generation = 0;
    Query m_queries[kMaxQueries];
    Zone m_zones[kMaxZones];
    std::deque<OneShot> m_oneShots;
    std::deque<Round> m_rounds;
    std::vector<SwarmEvent> m_events;
    std::vector<std::uint32_t> m_density;
    std::vector<std::uint32_t> m_heldUp;
    int m_onWay[2] = {0, 0};
    // The cells a side of the map the held up are counted in: 0 without a patience.
    int m_heldSide = 0;
    int heldSideWanted() const;
    int m_alive = 0;
    int m_spawned = 0;
    float m_maxRadius = 0.f;
    std::uint32_t m_seed = 0x9E3779B9u;
    float m_time = 0.f;
    bool m_clearNeeded = false;

    GpuCompute* m_compute = nullptr;
    bool m_unsupportedLogged = false;
    int m_gpuCapacity = 0;
    int m_gpuCells = 0;
    std::uint32_t m_tableSize = 0;
    std::uint32_t m_agentBuffers[2] = {0, 0};
    int m_current = 0;
    std::uint32_t m_heads = 0;
    std::uint32_t m_next = 0;
    std::uint32_t m_mapBuffer = 0;
    std::uint32_t m_moverBuffer = 0;
    std::uint32_t m_instances = 0;
    std::uint32_t m_programs[8] = {0, 0, 0, 0, 0, 0, 0, 0};
    std::uint32_t m_newBuffer = 0;
    std::uint32_t m_shapeBuffer = 0;
    std::uint32_t m_winnerBuffer = 0;
    std::uint32_t m_countBuffer = 0;
    std::uint32_t m_recordBuffer = 0;
    std::uint32_t m_readTicket = 0;
    // What the agents attack.
    struct Target
    {
        bool used = false;
        vector3 a;
        vector3 b;
        float radius = 0.f;
        int attackers = 0;
        float damage = 0.f;
    };
    Target m_targets[kMaxTargets];
    float m_agentDamage = 5.f;
    float m_attackReach = 0.3f;
    float m_attackSeconds = 0.f;
    float m_attackStrike = 0.5f;
    // How many targets the shapes' buffer has, from the last round: what a step reads.
    int m_gpuTargets = 0;
    double m_lastRoundSim = 0.0;
    // The states (swarm_common.glsl): their buffer, the zones, and the look at who is in
    // which.
    std::uint32_t m_statusBuffer = 0;
    std::vector<SwarmStatusType> m_statusTypes;
    bool m_statusTypesDirty = true;
    struct StatusZone
    {
        bool used = false;
        int type = 0;
        vector3 a;
        vector3 b;
        float radius = 0.f;
    };
    StatusZone m_statusZones[kMaxStatusZones];
    std::vector<StatusZone> m_sceneZones;
    float m_sceneZoneSince = 1.f;
    std::uint32_t m_lookAgentsTicket = 0;
    std::uint32_t m_lookStatusTicket = 0;
    std::vector<SwarmAgent> m_lookAgents;
    std::vector<float> m_lookStatus;
    bool m_lookAgentsHere = false;
    bool m_lookStatusHere = false;
    double m_statusWatchUntil = -1.0;
    float m_lookSince = 0.f;
    std::vector<vector3> m_inStatus[kMaxStatusTypes];
    float m_statusCarry[kMaxStatusTypes] = {};
    std::uint32_t m_statusSeed = 12345u;
    bool m_navAreas = true;
    void updateStatuses(float dt);
    void findSceneZones();
    // Rag dolls (swarm_ragdoll.glsl): the dolls, each model's sticks, where each pose of the
    // walk has the points, and the counter that hands the dolls out.
    int m_ragdolls = 0;
    int m_gpuDolls = 0;
    int m_dollModels = 0;
    std::size_t m_dollPoseWords = 0;
    // How many dolls each model has.
    int m_dollPer = 0;
    std::uint32_t m_dollPrograms[3] = {0, 0, 0};
    std::uint32_t m_dollBuffer = 0;
    std::uint32_t m_dollRigBuffer = 0;
    std::uint32_t m_dollPoseBuffer = 0;
    std::uint32_t m_dollCounter = 0;
    std::uint32_t m_dollTicket = 0;
    // What the dolls are drawn from: a matrix for each piece of each, and the runs.
    std::uint32_t m_dollInstances = 0;
    std::uint32_t m_dollIndirect = 0;
    std::uint32_t m_dollDrawTickets[2] = {0, 0};
    bool m_dollTablesDirty = true;
    bool m_dollLogged = false;
    // Gives dolls to those that have just died, moves them and draws them.
    void stepRagdolls(
        RenderSystem& renderSystem,
        const Material& material,
        const vector3& eye,
        bool posed,
        int walks,
        int walkStep,
        int steps);
    void releaseRagdolls();

    std::string m_meshId;
    std::string m_walkClipId;
    std::string m_deathClipId;
    std::string m_attackClipId;
    const Mesh* m_modelMesh = nullptr;
    int m_poseCount = 24;
    float m_modelScale = 1.f;
    float m_modelYaw = 0.f;
    float m_sizeVariation = 0.1f;
    float m_walkRate = 1.f;
    float m_lodDistance = 40.f;
    float m_drawDistance = 400.f;
    float m_animationDistance = 0.f;
    float m_shadowDistance = 0.f;
    int m_farPoses = 2;
    bool m_castShadows = true;
    double m_walkClock = 0.0;
    // What the poses were sampled from, to know when to do it again.
    bool m_bakedValid = false;
    bool m_clipsDirty = true;
    bool m_modelLogged = false;
    std::shared_ptr<AnimationClip> m_walkClipData;
    std::shared_ptr<AnimationClip> m_deathClipData;
    std::shared_ptr<AnimationClip> m_attackClipData;
    // A model the agents are drawn as, in its poses: meshId's, then each variant's that
    // has a skin.
    struct Posed
    {
        const Mesh* mesh = nullptr;
        const Material* material = nullptr;
        std::uint64_t bakedMesh = 0;
        std::uint32_t bakedVersion = 0;
        std::vector<std::vector<Matrix4>> walkPoses;
        std::vector<std::vector<Matrix4>> deathPoses;
        std::vector<std::vector<Matrix4>> attackPoses;
        // With rag dolls asked for and a humanoid: its rig, and for each walk pose the 16
        // vec4 of its points.
        std::shared_ptr<SwarmRagdollRig> rig;
        std::vector<float> walkPoints;
        // And what a doll of it is drawn with: the model in its bind pose, cut into its
        // pieces, and where each piece's triangles are at each level of detail.
        std::shared_ptr<Mesh> dollMesh;
        std::uint32_t dollOffset[kRagdollLevels][kRagdollSegments] = {};
        std::uint32_t dollCount[kRagdollLevels][kRagdollSegments] = {};
    };
    std::vector<SwarmVariant> m_variants;
    std::vector<Posed> m_posed;
    int m_walkCount = 1;
    int m_deathCount = 0;
    int m_attackCount = 0;
    float m_walkSeconds = 1.f;
    float m_deathSeconds = 1.f;
    // The layout the instance and indirect buffers were made for.
    int m_drawModels = 0;
    int m_drawWalks = 0;
    // How many of a walking level's bins are the attack's, now and in the count asked for.
    int m_drawStrikes = 0;
    int m_drawnStrikes = 0;
    int m_drawnWalks = 0;
    int m_drawDeaths = 0;
    int m_drawWalkingLevels = 0;
    int m_drawStillLevels = 0;
    int m_drawStills = 0;
    std::uint32_t m_indirectBuffer = 0;
    std::uint32_t m_drawnTicket = 0;
    // The levels of the last frame drawn, and of the frame a count was asked of.
    Level m_levels[kMaxLevels];
    int m_levelCount = 0;
    Level m_drawnLevels[kMaxLevels];
    int m_drawnLevelCount = 0;
    int m_drawnWalkingBins = 0;
    int m_drawnStillBins = 0;
    int m_drawnModels = 0;

    Mesh m_mesh;
    bool m_meshDirty = true;
    bool m_meshMade = false;

    // Appended. setNavMesh: for each cell of the map, 1 when its ground is floor of the
    // navigation that was read; which navigation that was (Navigation::serial) and its
    // revision then; and how long until it is looked for again.
    bool m_navMesh = false;
    std::vector<std::uint8_t> m_navFloor;
    std::uint64_t m_navSerial = 0;
    std::uint64_t m_navSeen = 0;
    float m_navLookIn = 0.f;
    // A reading that goes on, a little each update: the floor as far as it is read, the
    // cell it goes on from, and the navigation and revision it is of.
    std::vector<std::uint8_t> m_navReading;
    bool m_navReadingOn = false;
    std::size_t m_navNext = 0;
    std::uint64_t m_navReadingSerial = 0;
    std::uint64_t m_navReadingSeen = 0;
    // The navigation has a bake to do, or its floor is being read (rebaking).
    bool m_navWaiting = false;
    // A part of the map whose ground was looked at again (rebake with a box), in cells:
    // the navigation's floor is to be read again there.
    bool m_navPatch = false;
    int m_navPatchBox[4] = {0, 0, 0, 0};
    // The ground of a part changed while the floor was being read: that part is read again
    // once the reading is done, some of it having been read on the ground as it was.
    bool m_navPatchLate = false;
    // For how long the navigation has had a bake to do that it has not begun.
    float m_navPendingFor = 0.f;
    // The way waits for the navigation's floor: there is none read for this map yet, and
    // one is on its way.
    bool m_navFlowsWait = false;
    const Navigation* findNavigation() const;
    // Whether the navigation has floor in a cell of the map, at its ground.
    // What m_navFloor has of a cell: whether the navigation has floor in it, and whether
    // the cell before it along x, and along z, is not walked to from it in a straight line
    // (something the navigation does not walk through stands between the two).
    static constexpr std::uint8_t kNavFloor = 1;
    static constexpr std::uint8_t kNavCutX = 2;
    static constexpr std::uint8_t kNavCutZ = 4;
    // One of the five points of a cell the navigation is asked at, when it has floor there:
    // the point on that floor.
    bool navPointAt(const Navigation& navigation, std::size_t cell, int point, vector3& out) const;
    std::uint8_t navCellOf(const Navigation& navigation, std::size_t cell) const;
    // Whether the navigation has something it does not walk through between two cells that
    // are side by side.
    bool navCut(int ax, int az, int bx, int bz) const
    {
        const std::size_t width = static_cast<std::size_t>(m_mapWidth);
        if (ax != bx)
        {
            return (m_navFloor[static_cast<std::size_t>(az) * width + static_cast<std::size_t>(ax > bx ? ax : bx)] & kNavCutX) != 0;
        }
        return (m_navFloor[static_cast<std::size_t>(az > bz ? az : bz) * width + static_cast<std::size_t>(ax)] & kNavCutZ) != 0;
    }
    // The same for a step from a cell to one of the eight round it: one straight on crosses
    // one side, one to a corner may cross any of the four sides that meet there.
    bool navCutStep(int x, int z, int nx, int nz) const
    {
        if (x == nx || z == nz)
        {
            return (x != nx || z != nz) && navCut(x, z, nx, nz);
        }
        return navCut(x, z, nx, z) || navCut(x, z, x, nz) || navCut(nx, z, nx, nz) || navCut(x, nz, nx, nz);
    }
    void watchNavigation(float dt);
};

// Where agents come into a swarm, a few at a time: a node under the swarm's node (at any
// depth). While it is active it puts rate agents a second into the box of halfSize around
// its node, until it has put in limit of them (0: without end) or the swarm is full.
class MH_API SwarmSpawner : public NodeObject
{
public:
    SwarmSpawner();

    void setRate(float perSecond) { m_rate = perSecond < 0.f ? 0.f : perSecond; }
    float rate() const { return m_rate; }
    void setHalfSize(const vector3& halfSize);
    const vector3& halfSize() const { return m_halfSize; }
    void setLimit(int limit) { m_limit = limit < 0 ? 0 : limit; }
    int limit() const { return m_limit; }
    void setActive(bool active) { m_active = active; }
    bool active() const { return m_active; }
    // How many it has put in. restart() counts again from none.
    int spawned() const { return m_spawned; }
    void restart();

    // Scene::update. world is its node's.
    void update(float dt, const Matrix4& world, Swarm& swarm);

private:
    float m_rate = 50.f;
    vector3 m_halfSize{2.f, 0.f, 2.f};
    int m_limit = 0;
    bool m_active = true;
    int m_spawned = 0;
    float m_owed = 0.f;
};

} // namespace mh
