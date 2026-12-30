#include "MostlyHarmless/Swarm.h"

#include "MostlyHarmless/AnimationClip.h"
#include "MostlyHarmless/Animator.h"
#include "MostlyHarmless/CharacterController.h"
#include "MostlyHarmless/Collider.h"
#include "MostlyHarmless/GpuCompute.h"
#include "MostlyHarmless/Lod.h"
#include "MostlyHarmless/Log.h"
#include "MostlyHarmless/Material.h"
#include "MostlyHarmless/Navigation.h"
#include "MostlyHarmless/Node.h"
#include "MostlyHarmless/ParticleEmitter.h"
#include "MostlyHarmless/Paths.h"
#include "MostlyHarmless/PhysicsWorld.h"
#include "MostlyHarmless/RenderSystem.h"
#include "SwarmRagdoll.h"
#include "Physics/GroundBake.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstring>
#include <functional>
#include <queue>

namespace mh
{

namespace
{

// The simulation runs at a fixed rate, whatever the frame rate.
constexpr float kStepDt = 1.f / 60.f;
constexpr int kMaxStepsPerFrame = 3;
constexpr int kMaxMapSide = 512;
// What a way worked out over several updates may take of each one, in milliseconds.
constexpr double kFlowSliceMs = 2.;
// The way that keeps off the held up (Swarm::setPatience): how often it is worked out
// again, how much the crowd has to have changed for that, the seconds a cell takes to
// count as packed and to count as empty again, and the seconds an agent walks its way,
// that being the cheapest one too, before it is back on level 0.
constexpr float kCrowdSeconds = 1.f;
constexpr float kCrowdChange = 0.1f;
constexpr float kCrowdFill = 0.5f;
constexpr float kCrowdEmpty = 4.f;
constexpr float kCalmSeconds = 2.f;
// An agent held up on level 2 goes back to the cheapest way when the way that keeps off the
// held up costs, from where it stands, no more than this share over the cheapest.
constexpr float kJamShare = 0.5f;
constexpr int kMaxMovers = 64;
constexpr float kGravity = -9.81f;
constexpr float kTurnRate = 8.f;
constexpr float kContactStiffness = 0.8f;

static_assert(sizeof(SwarmAgent) == 48, "an agent is three vec4 on the GPU (swarm_common.glsl)");

// SwarmParams of swarm_common.glsl.
struct Params
{
    float viewProj[16];
    float boxMin[4];
    float boxMax[4];
    std::int32_t sizes[4];
    float step[4];
    float tune[4];
    float game[4];
    float camera[4];
    float draw[4];
    std::int32_t bins[4];
    float anim[4];
    float levels[4];
    std::int32_t detail[4];
};
static_assert(sizeof(Params) == 256, "the swarm's parameter block");
static_assert(sizeof(Params) <= ComputeDispatch::kMaxParamBytes, "a parameter block is small");
// A distance no agent is at: the end of a level that is not there.
constexpr float kNoLevelEnd = 1.0e30f;

// swarm_common.glsl: what a round holds and where it reports it.
constexpr int kMaxEvents = 1024;
constexpr int kZoneCounts = 16;
constexpr int kDensityStart = 32;
// The held up come after the density map and the targets (swarm_common.glsl).
constexpr int kHeldStart = kDensityStart + Swarm::kDensitySide * Swarm::kDensitySide + 32;
constexpr int kMaxHeldSide = 256;
constexpr int kDeathRecords = Swarm::kMaxShapes * 2;
constexpr int kMaxNewPerFrame = 4096;
constexpr int kMaxRoundsInFlight = 8;
constexpr int kShotBase = 1000;
constexpr float kShapeCapsule = 0.f;
constexpr float kShapeCone = 1.f;
constexpr float kShapeProbe = 2.f;
constexpr float kShapeBlast = 3.f;
constexpr float kShapeStatus = 4.f;
// Seconds between two looks at who is in which state, and at the scene's zone nodes.
constexpr float kStatusLook = 0.1f;
constexpr float kZoneLook = 0.25f;
// Floats of the states' buffer before the agents' part (swarm_common.glsl).
constexpr std::size_t kStatusRow = 8;
// The table of the states and, after it, eight numbers for the whole swarm; then a slot of
// kStatusSlot floats an agent (swarm_common.glsl).
constexpr std::size_t kStatusGlobals = static_cast<std::size_t>(Swarm::kMaxStatusTypes) * kStatusRow;
constexpr std::size_t kStatusTable = kStatusGlobals + 8;
constexpr std::size_t kStatusSlot = 16;
// After a death is heard of, its agent lies corpseSeconds on the GPU; this much more and
// its slot is surely free.
constexpr double kFreeMargin = 0.5;

// SwarmDollParams of swarm_ragdoll.glsl.
struct DollParams
{
    float boxMin[4];
    float boxMax[4];
    std::int32_t sizes[4];
    float step[4];
    float draw[4];
    std::int32_t poses[4];
    float tune[4];
    float viewProj[16];
    float camera[4];
    float lod[4];
};
static_assert(sizeof(DollParams) <= ComputeDispatch::kMaxParamBytes, "a parameter block is small");
constexpr int kDollPoints = 16;   // 15 points and one to fill the row
// A model's rig: a header and up to 39 sticks, then its points at rest, then the frames of
// its pelvis and its torso in the bind pose.
constexpr int kDollRigWords = 64;
constexpr int kDollRigSticks = 39;
constexpr int kDollRigRest = 40;
constexpr int kDollRigFrames = 55;
constexpr int kDollSegments = Swarm::kRagdollSegments;
constexpr int kDollLevels = Swarm::kRagdollLevels;
constexpr int kDollRuns = kDollSegments * kDollLevels;
static_assert(SwarmRagdollRig::kParticles <= kDollPoints, "a pose's points fit their row");
static_assert(SwarmRagdollRig::kSegments == kDollSegments, "the pieces a doll is drawn in");
static_assert(kDollRigRest + SwarmRagdollRig::kParticles <= kDollRigFrames && kDollRigFrames + 6 <= kDollRigWords, "a rig's row");
// Of its speed, what a point keeps a step; of its speed along the ground, what it loses a
// second there; of the speed it hits with, what it bounces back with.
constexpr float kDollKeep = 0.995f;
constexpr float kDollFriction = 8.f;
constexpr float kDollBounce = 0.25f;
// How fast a doll starts turning for each metre a second it is thrown at, and at most.
constexpr float kDollSpin = 0.35f;
constexpr float kDollMaxSpin = 6.f;

std::uint32_t groupsFor(std::uint32_t count)
{
    return (count + 63u) / 64u;
}

} // namespace

Swarm::Swarm() : NodeObject(NodeObjectKind::Swarm) {}

Swarm::~Swarm()
{
    releaseGpu();
}

void Swarm::onDetached()
{
    releaseGpu();
    restart();
}

void Swarm::setExtents(const vector3& extents)
{
    m_extents = {std::max(1.f, extents.x), std::max(1.f, extents.y), std::max(1.f, extents.z)};
    restart();
}

void Swarm::setCellSize(float size)
{
    m_cellSize = std::clamp(size, 0.1f, 8.f);
    restart();
}

void Swarm::setCapacity(int capacity)
{
    m_capacity = std::clamp(capacity, 64, 262144);
    restart();
}

void Swarm::setAgentRadius(float radius)
{
    m_agentRadius = std::clamp(radius, 0.05f, 4.f);
    m_meshDirty = true;
}

void Swarm::setAgentHeight(float height)
{
    m_agentHeight = std::max(0.1f, height);
    m_meshDirty = true;
}

void Swarm::setModel(std::string meshId, std::string walkClip, std::string deathClip)
{
    m_meshId = std::move(meshId);
    m_walkClipId = std::move(walkClip);
    m_deathClipId = std::move(deathClip);
    m_clipsDirty = true;
    m_bakedValid = false;
    m_modelLogged = false;
}

void Swarm::setModelMesh(const Mesh* mesh)
{
    m_modelMesh = mesh;
    m_bakedValid = false;
    m_modelLogged = false;
}

void Swarm::setVariants(std::vector<SwarmVariant> variants)
{
    variants.erase(
        std::remove_if(variants.begin(), variants.end(), [](const SwarmVariant& variant) { return variant.meshId.empty(); }),
        variants.end());
    if (variants.size() > static_cast<std::size_t>(kMaxVariants))
    {
        variants.resize(static_cast<std::size_t>(kMaxVariants));
    }
    m_variants = std::move(variants);
    m_bakedValid = false;
    m_modelLogged = false;
}

void Swarm::setPoseCount(int count)
{
    m_poseCount = std::clamp(count, 1, 64);
    m_bakedValid = false;
}

void Swarm::setRagdolls(int count)
{
    count = std::clamp(count, 0, kMaxRagdolls);
    if (count == m_ragdolls)
    {
        return;
    }
    m_ragdolls = count;
    // The points of each pose are sampled with the poses.
    m_bakedValid = false;
    m_dollLogged = false;
}

bool Swarm::bakePoses(const Mesh* model, const Material& material, const std::vector<SwarmModel>& more)
{
    if (m_modelMesh)
    {
        model = m_modelMesh;
    }
    // The models asked for: meshId's, then the variants', each with its material.
    struct Wanted
    {
        const Mesh* mesh;
        const Material* material;
    };
    std::vector<Wanted> wanted;
    wanted.reserve(more.size() + 1);
    bool skinless = false;
    const auto want = [&](const Mesh* mesh, const Material* with) {
        if (!mesh)
        {
            return;
        }
        if (!mesh->hasSkin() || mesh->indexCount() == 0)
        {
            skinless = true;
            return;
        }
        wanted.push_back({mesh, with ? with : &material});
    };
    want(model, &material);
    for (std::size_t i = 0; i < more.size() && i < static_cast<std::size_t>(kMaxVariants); ++i)
    {
        want(more[i].mesh, more[i].material);
    }
    if (skinless && !m_modelLogged)
    {
        m_modelLogged = true;
        logError(
            wanted.empty() ? "Swarm: no mesh of '%s' and its variants has a skin, so the agents are drawn as capsules"
                           : "Swarm: a mesh of '%s' and its variants has no skin and is left out",
            m_meshId.c_str());
    }
    if (wanted.empty())
    {
        return false;
    }
    if (m_clipsDirty)
    {
        m_clipsDirty = false;
        m_bakedValid = false;
        const auto read = [](const std::string& id, std::shared_ptr<AnimationClip>& out) {
            out.reset();
            if (id.empty())
            {
                return;
            }
            auto clip = std::make_shared<AnimationClip>();
            std::string error;
            if (loadAnimationClip(resolveResourcePath(id), *clip, &error))
            {
                out = std::move(clip);
            }
            else
            {
                logError("Swarm: could not load clip '%s' (%s)", id.c_str(), error.empty() ? "unreadable" : error.c_str());
            }
        };
        read(m_walkClipId, m_walkClipData);
        read(m_deathClipId, m_deathClipData);
        read(m_attackClipId, m_attackClipData);
    }
    bool same = m_bakedValid && m_posed.size() == wanted.size();
    for (std::size_t i = 0; same && i < wanted.size(); ++i)
    {
        same = m_posed[i].mesh == wanted[i].mesh && m_posed[i].bakedMesh == wanted[i].mesh->gpuId() &&
               m_posed[i].bakedVersion == wanted[i].mesh->contentVersion();
    }
    if (same)
    {
        // The materials are whatever the library has now: nothing of them is baked.
        for (std::size_t i = 0; i < wanted.size(); ++i)
        {
            m_posed[i].material = wanted[i].material;
        }
        return true;
    }
    m_bakedValid = false;
    // One pose for each step of each clip. With no walk clip, the bind pose.
    const int poses = m_walkClipData ? m_poseCount : 1;
    m_walkSeconds = m_walkClipData && m_walkClipData->duration > 0.f ? m_walkClipData->duration : 1.f;
    const bool dies = m_deathClipData && m_deathClipData->duration > 0.f;
    m_deathSeconds = dies ? m_deathClipData->duration : 1.f;
    const int steps = dies ? std::max(2, m_poseCount) : 0;
    std::vector<Posed> posed;
    posed.reserve(wanted.size());
    bool allDie = dies;
    // The attack, one pose a step over the whole of its clip.
    const bool attacks = m_attackClipData && m_attackClipData->duration > 0.f;
    const int attackSteps = attacks ? std::max(2, m_poseCount) : 0;
    bool allAttack = attacks;
    for (const Wanted& one : wanted)
    {
        Posed made;
        made.mesh = one.mesh;
        made.material = one.material;
        made.bakedMesh = one.mesh->gpuId();
        made.bakedVersion = one.mesh->contentVersion();
        made.walkPoses.assign(static_cast<std::size_t>(poses), {});
        bool walked = true;
        for (int i = 0; walked && i < poses; ++i)
        {
            // A loop: the last pose is one step short of the first.
            const float time = m_walkSeconds * static_cast<float>(i) / static_cast<float>(poses);
            walked = poseSkin(*one.mesh, m_walkClipData.get(), time, made.walkPoses[static_cast<std::size_t>(i)]);
        }
        if (!walked)
        {
            continue;
        }
        if (m_ragdolls > 0)
        {
            auto rig = std::make_shared<SwarmRagdollRig>();
            std::string why;
            bool rigged = buildSwarmRagdollRig(*one.mesh, *rig, &why) &&
                          rig->sticks.size() + rig->spacers.size() <= static_cast<std::size_t>(kDollRigSticks);
            if (rigged)
            {
                // What it is drawn with: the pieces, and of each its coarse triangles when
                // it has them (a piece too small has none, and is drawn whole from afar too).
                auto dollMesh = std::make_shared<Mesh>();
                SwarmRagdollCut cut;
                rigged = buildSwarmRagdollMesh(*one.mesh, *rig, *dollMesh, cut);
                if (!rigged)
                {
                    why = "its skin does not cut into pieces";
                }
                for (int segment = 0; rigged && segment < kDollSegments; ++segment)
                {
                    MeshLodDraw far[2];
                    const bool coarse = cut.count[segment] > 0 &&
                                        dollMesh->lodDraws(cut.offset[segment], cut.count[segment], 0.f, true, far) == 1 &&
                                        far[0].indexOffset >= dollMesh->indexCount();
                    made.dollOffset[0][segment] = cut.offset[segment];
                    made.dollCount[0][segment] = cut.count[segment];
                    made.dollOffset[1][segment] = coarse ? far[0].indexOffset : cut.offset[segment];
                    made.dollCount[1][segment] = coarse ? far[0].indexCount : cut.count[segment];
                }
                made.dollMesh = std::move(dollMesh);
            }
            made.walkPoints.assign(static_cast<std::size_t>(poses) * kDollPoints * 4, 0.f);
            for (int i = 0; rigged && i < poses; ++i)
            {
                vector3 points[SwarmRagdollRig::kParticles];
                const float time = m_walkSeconds * static_cast<float>(i) / static_cast<float>(poses);
                rigged = swarmRagdollPose(*one.mesh, *rig, m_walkClipData.get(), time, points);
                for (int p = 0; rigged && p < SwarmRagdollRig::kParticles; ++p)
                {
                    float* row = &made.walkPoints[(static_cast<std::size_t>(i) * kDollPoints + static_cast<std::size_t>(p)) * 4];
                    row[0] = points[p].x;
                    row[1] = points[p].y;
                    row[2] = points[p].z;
                }
            }
            if (rigged)
            {
                made.rig = std::move(rig);
            }
            else
            {
                made.walkPoints.clear();
                made.dollMesh.reset();
                if (!m_dollLogged)
                {
                    m_dollLogged = true;
                    logError(
                        "Swarm: a model of '%s' cannot be a rag doll (%s), so the dead play the death clip",
                        m_meshId.c_str(),
                        why.empty() ? "its skeleton does not pose" : why.c_str());
                }
            }
        }
        if (allDie)
        {
            made.deathPoses.assign(static_cast<std::size_t>(steps), {});
            for (int i = 0; allDie && i < steps; ++i)
            {
                // Played once: the last pose is the clip's end.
                const float time = m_deathSeconds * static_cast<float>(i) / static_cast<float>(steps - 1);
                allDie = poseSkin(*one.mesh, m_deathClipData.get(), time, made.deathPoses[static_cast<std::size_t>(i)]);
            }
        }
        if (allAttack)
        {
            made.attackPoses.assign(static_cast<std::size_t>(attackSteps), {});
            for (int i = 0; allAttack && i < attackSteps; ++i)
            {
                const float time = m_attackClipData->duration * static_cast<float>(i) / static_cast<float>(attackSteps);
                allAttack = poseSkin(*one.mesh, m_attackClipData.get(), time, made.attackPoses[static_cast<std::size_t>(i)]);
            }
        }
        posed.push_back(std::move(made));
    }
    if (posed.empty())
    {
        return false;
    }
    // As with the death: where one model cannot attack by the clip, none does.
    if (!allAttack)
    {
        for (Posed& one : posed)
        {
            one.attackPoses.clear();
        }
    }
    // Every model has the same bins: where one cannot die by the clip, none does.
    if (!allDie)
    {
        for (Posed& one : posed)
        {
            one.deathPoses.clear();
        }
        m_deathSeconds = 1.f;
    }
    m_posed = std::move(posed);
    m_walkCount = poses;
    m_deathCount = allDie ? steps : 0;
    m_attackCount = allAttack ? attackSteps : 0;
    m_bakedValid = true;
    m_dollTablesDirty = true;
    return true;
}

int Swarm::buildLevels(bool posed, Level levels[kMaxLevels], float ends[kMaxLevels - 1]) const
{
    const float bias = lodSettings().bias;
    const float draw = m_drawDistance * bias;
    const float coarse = m_lodDistance * bias;
    const float shadow = (m_shadowDistance > 0.f ? m_shadowDistance : m_lodDistance) * bias;
    const bool stops = posed && m_animationDistance > 0.f;
    const float still = m_animationDistance * bias;
    // Where something changes, once each, and only where an agent can be.
    float cuts[kMaxLevels - 1];
    int count = 0;
    const auto cut = [&](float distance) {
        if (!(distance > 0.f) || !(distance < draw))
        {
            return;
        }
        for (int i = 0; i < count; ++i)
        {
            if (cuts[i] == distance)
            {
                return;
            }
        }
        cuts[count++] = distance;
    };
    cut(coarse);
    if (m_castShadows)
    {
        cut(shadow);
    }
    if (stops)
    {
        cut(still);
    }
    std::sort(cuts, cuts + count);
    for (int i = 0; i < kMaxLevels - 1; ++i)
    {
        ends[i] = i < count ? cuts[i] : kNoLevelEnd;
    }
    for (int i = 0; i <= count; ++i)
    {
        // An agent exactly at a distance is still on its near side.
        const float end = i < count ? cuts[i] : draw;
        levels[i].whole = end <= coarse;
        levels[i].shadowed = m_castShadows && end <= shadow;
        levels[i].walking = !stops || end <= still;
    }
    return count + 1;
}

bool Swarm::ensureDrawBuffers(int models, int groups, int walks, int deaths, int walkingLevels, int stillLevels, int stills)
{
    // The models are there once for the plain agents and once more for each tint.
    const int drawn = models * groups;
    if (m_instances != 0 && m_indirectBuffer != 0 && m_drawModels == drawn && m_drawGroups == groups && m_drawWalks == walks && m_drawDeaths == deaths &&
        m_drawWalkingLevels == walkingLevels && m_drawStillLevels == stillLevels && m_drawStills == stills)
    {
        return true;
    }
    if (m_instances != 0)
    {
        m_compute->destroyBuffer(m_instances);
    }
    if (m_indirectBuffer != 0)
    {
        m_compute->destroyBuffer(m_indirectBuffer);
    }
    // A bin for each model, pose and level of detail, each a run of its own
    // (swarm_draw.comp). A model has its share of the agents and no more.
    const std::size_t share =
        (static_cast<std::size_t>(m_gpuCapacity) + static_cast<std::size_t>(models) - 1) / static_cast<std::size_t>(models);
    const std::size_t small = (share + static_cast<std::size_t>(walks) - 1) / static_cast<std::size_t>(walks);
    // A level that walks has every pose; one that does not, its still poses and one more
    // bin for the dead.
    const std::size_t stillRoom = (share + static_cast<std::size_t>(stills) - 1) / static_cast<std::size_t>(stills);
    const std::size_t walkingRecords = static_cast<std::size_t>(walks + deaths - 1) * small + share;
    const std::size_t stillRecords = static_cast<std::size_t>(stills) * stillRoom + share;
    const std::size_t modelRecords =
        static_cast<std::size_t>(walkingLevels) * walkingRecords + static_cast<std::size_t>(stillLevels) * stillRecords;
    const std::size_t modelBins = static_cast<std::size_t>(walkingLevels * (walks + deaths) + stillLevels * (stills + 1));
    m_instances = m_compute->createBuffer((1 + static_cast<std::size_t>(drawn) * modelRecords) * sizeof(InstanceMatrices));
    m_indirectBuffer = m_compute->createBuffer(static_cast<std::size_t>(drawn) * modelBins * 20);
    m_drawModels = drawn;
    m_drawGroups = groups;
    m_drawWalks = walks;
    m_drawDeaths = deaths;
    m_drawWalkingLevels = walkingLevels;
    m_drawStillLevels = stillLevels;
    m_drawStills = stills;
    // A count asked of the buffer that went is lost.
    m_drawnTicket = 0;
    if (m_instances == 0 || m_indirectBuffer == 0)
    {
        logError("Swarm: no GPU memory to draw %d agents as %d models in %d poses", m_gpuCapacity, models, walks + deaths);
        return false;
    }
    return true;
}

void Swarm::setStepHeight(float height)
{
    m_stepHeight = std::max(0.f, height);
    m_flowNeeded = true;
}

void Swarm::setClimbCost(float cost)
{
    m_climbCost = std::max(0.f, cost);
    m_flowNeeded = true;
}

void Swarm::setPatience(float seconds)
{
    const float patience = seconds > 0.f ? std::min(seconds, 600.f) : 0.f;
    // With a patience the map holds three ways, without it one.
    m_flowNeeded = m_flowNeeded || (patience > 0.f) != (m_patience > 0.f);
    m_patience = patience;
    m_statusTypesDirty = true;
}

void Swarm::setCrowdCost(float cost)
{
    m_crowdCost = std::max(0.f, cost);
}

void Swarm::setOverClimbCost(float cost)
{
    m_overClimbCost = std::max(0.f, cost);
    m_flowNeeded = m_flowNeeded || m_patience > 0.f;
}

void Swarm::setPileSlope(float slope)
{
    m_pileSlope = std::clamp(slope, 0.25f, 3.f);
    m_flowNeeded = true;
}

void Swarm::setGoal(const vector3& goal)
{
    m_goal = goal;
    m_flowNeeded = true;
}

vector3 Swarm::boxMin() const
{
    return {m_center.x - m_extents.x, m_center.y - m_extents.y, m_center.z - m_extents.z};
}

vector3 Swarm::boxMax() const
{
    return {m_center.x + m_extents.x, m_center.y + m_extents.y, m_center.z + m_extents.z};
}

void Swarm::restart()
{
    releaseGpu();
    m_started = false;
    m_bakeNeeded = true;
    m_pendingAgents.clear();
    m_spawned = 0;
    m_highWater = 0;
    m_free.clear();
    m_freeing.clear();
    m_rounds.clear();
    m_oneShots.clear();
    m_events.clear();
    m_density.clear();
    m_heldUp.clear();
    m_onWay[0] = m_onWay[1] = 0;
    m_crowd.clear();
    m_crowdUsed.clear();
    m_crowdClock = 0.f;
    m_alive = 0;
    ++m_generation;
    m_maxRadius = 0.f;
    m_time = 0.f;
    m_clearNeeded = false;
}

void Swarm::clear()
{
    m_pendingAgents.clear();
    m_spawned = 0;
    m_highWater = 0;
    m_free.clear();
    m_freeing.clear();
    m_alive = 0;
    // Rounds on their way back speak of agents that are gone.
    ++m_generation;
    m_clearNeeded = true;
}

int Swarm::room() const
{
    const int slots = static_cast<int>(m_free.size()) + (m_capacity - m_highWater);
    // And what the total still allows, the dead counted.
    return m_totalLimit > 0 ? std::min(slots, std::max(0, m_totalLimit - m_spawned)) : slots;
}

void Swarm::damageCapsule(const vector3& a, const vector3& b, float radius, float amount)
{
    if (amount <= 0.f)
    {
        return;
    }
    OneShot shot;
    shot.shape = {{a.x, a.y, a.z, std::max(0.f, radius)}, {b.x, b.y, b.z, 0.f}, {amount, kShapeCapsule, 0.f, 0.f}};
    m_oneShots.push_back(shot);
}

void Swarm::setStatusTypes(std::vector<SwarmStatusType> types)
{
    if (types.size() > static_cast<std::size_t>(kMaxStatusTypes))
    {
        types.resize(static_cast<std::size_t>(kMaxStatusTypes));
    }
    for (SwarmStatusType& type : types)
    {
        type.speed = type.speed >= 0.f ? std::min(type.speed, 4.f) : 1.f;
        type.damage = type.damage > 0.f ? type.damage : 0.f;
        type.linger = type.linger > 0.05f ? std::min(type.linger, 60.f) : 0.05f;
        type.rate = type.rate > 0.f ? std::min(type.rate, 200.f) : 0.f;
        type.spread = type.spread > 0.f ? std::min(type.spread, 60.f) : 0.f;
        type.spreadSeconds = type.spreadSeconds > 0.05f ? std::min(type.spreadSeconds, 600.f) : 0.05f;
        type.tintAmount = std::clamp(type.tintAmount, 0.f, 1.f);
        type.attack = type.attack >= 0.f ? std::min(type.attack, 16.f) : 1.f;
    }
    m_statusTypes = std::move(types);
    m_statusTypesDirty = true;
    // The copies of the materials are made again with the new colours.
    m_tinted.clear();
}

int Swarm::statusIndex(const std::string& name) const
{
    for (std::size_t i = 0; i < m_statusTypes.size(); ++i)
    {
        if (m_statusTypes[i].name == name)
        {
            return static_cast<int>(i);
        }
    }
    return -1;
}

void Swarm::applyStatus(int type, const vector3& center, float radius, float seconds)
{
    applyStatusCapsule(type, center, center, radius, seconds);
}

void Swarm::applyStatusCapsule(int type, const vector3& a, const vector3& b, float radius, float seconds)
{
    if (type < 0 || type >= static_cast<int>(m_statusTypes.size()) || !(seconds > 0.f) || !(radius >= 0.f))
    {
        return;
    }
    OneShot shot;
    shot.shape = {{a.x, a.y, a.z, radius}, {b.x, b.y, b.z, 0.f}, {static_cast<float>(type), kShapeStatus, seconds, 0.f}};
    m_oneShots.push_back(shot);
    // Who is in a state is looked for until it and the corpses it leaves are gone.
    m_statusWatchUntil = std::max(m_statusWatchUntil, m_simTime + static_cast<double>(seconds + m_corpseSeconds) + 1.0);
}

int Swarm::addStatusZone(int type, const vector3& a, const vector3& b, float radius)
{
    if (type < 0 || type >= static_cast<int>(m_statusTypes.size()))
    {
        return -1;
    }
    for (int i = 0; i < kMaxStatusZones; ++i)
    {
        if (!m_statusZones[i].used)
        {
            m_statusZones[i] = {true, type, a, b, std::max(0.f, radius)};
            return i;
        }
    }
    return -1;
}

void Swarm::setStatusZone(int zone, const vector3& a, const vector3& b, float radius)
{
    if (zone >= 0 && zone < kMaxStatusZones && m_statusZones[zone].used)
    {
        m_statusZones[zone].a = a;
        m_statusZones[zone].b = b;
        m_statusZones[zone].radius = std::max(0.f, radius);
    }
}

void Swarm::removeStatusZone(int zone)
{
    if (zone >= 0 && zone < kMaxStatusZones)
    {
        m_statusZones[zone].used = false;
    }
}

const std::vector<vector3>& Swarm::inStatus(int type) const
{
    static const std::vector<vector3> nobody;
    return type >= 0 && type < kMaxStatusTypes ? m_inStatus[type] : nobody;
}

void Swarm::findSceneZones()
{
    // The nodes named "SwarmStatus <state> ...", wherever they are, each with the collider
    // that says where: what the scene makes a zone of with no code.
    m_sceneZones.clear();
    const Node* top = node();
    while (top && top->parent())
    {
        top = top->parent();
    }
    if (!top || m_statusTypes.empty())
    {
        return;
    }
    static const std::string kHead = "SwarmStatus";
    const std::function<void(const Node&)> visit = [&](const Node& at) {
        if (!at.activeInHierarchy())
        {
            return;
        }
        const std::string& name = at.name();
        if (name.size() > kHead.size() && name.compare(0, kHead.size(), kHead) == 0)
        {
            // The word after it, to the next blank, is the state.
            std::size_t from = kHead.size();
            while (from < name.size() && name[from] == ' ')
            {
                ++from;
            }
            std::size_t to = from;
            while (to < name.size() && name[to] != ' ')
            {
                ++to;
            }
            const int type = statusIndex(name.substr(from, to - from));
            const Collider* body = nullptr;
            for (const auto& object : at.objects())
            {
                body = body ? body : (object ? object->asCollider() : nullptr);
            }
            if (type >= 0 && body && m_sceneZones.size() < static_cast<std::size_t>(kMaxStatusZones))
            {
                const Matrix4& world = at.worldMatrix();
                const auto point = [&](const vector3& local) {
                    return vector3{
                        world.m[0] * local.x + world.m[4] * local.y + world.m[8] * local.z + world.m[12],
                        world.m[1] * local.x + world.m[5] * local.y + world.m[9] * local.z + world.m[13],
                        world.m[2] * local.x + world.m[6] * local.y + world.m[10] * local.z + world.m[14]};
                };
                const float scaleX = std::sqrt(world.m[0] * world.m[0] + world.m[1] * world.m[1] + world.m[2] * world.m[2]);
                const float scaleY = std::sqrt(world.m[4] * world.m[4] + world.m[5] * world.m[5] + world.m[6] * world.m[6]);
                const float scaleZ = std::sqrt(world.m[8] * world.m[8] + world.m[9] * world.m[9] + world.m[10] * world.m[10]);
                const vector3 middle = body->center();
                StatusZone zone;
                zone.used = true;
                zone.type = type;
                if (body->shape() == ColliderShape::Box)
                {
                    // The capsule along its longer side on the ground, as wide as the other.
                    const vector3 half = body->halfExtents();
                    const bool alongX = half.x * scaleX >= half.z * scaleZ;
                    const float wide = alongX ? half.z * scaleZ : half.x * scaleX;
                    const float reach = std::max(0.f, (alongX ? half.x : half.z) - (alongX ? half.z * scaleZ / std::max(scaleX, 1e-6f) : half.x * scaleX / std::max(scaleZ, 1e-6f)));
                    const vector3 off = alongX ? vector3{reach, 0.f, 0.f} : vector3{0.f, 0.f, reach};
                    zone.a = point(middle - off);
                    zone.b = point(middle + off);
                    zone.radius = std::max(wide, half.y * scaleY);
                }
                else if (body->shape() == ColliderShape::Capsule)
                {
                    const float half = std::max(0.f, body->height() * 0.5f - body->radius());
                    zone.a = point(middle - vector3{0.f, half, 0.f});
                    zone.b = point(middle + vector3{0.f, half, 0.f});
                    zone.radius = body->radius() * std::max(scaleX, scaleZ);
                }
                else
                {
                    zone.a = zone.b = point(middle);
                    zone.radius = body->radius() * std::max(scaleX, std::max(scaleY, scaleZ));
                }
                m_sceneZones.push_back(zone);
            }
        }
        for (const auto& child : at.children())
        {
            if (child)
            {
                visit(*child);
            }
        }
    };
    visit(*top);
}

vector3 Swarm::flowAt(const vector3& world) const
{
    const vector3 low = boxMin();
    const int x = static_cast<int>(std::floor((world.x - low.x) / m_mapCell));
    const int z = static_cast<int>(std::floor((world.z - low.z) / m_mapCell));
    const std::size_t cell = static_cast<std::size_t>(z) * static_cast<std::size_t>(std::max(m_mapWidth, 0)) + static_cast<std::size_t>(x);
    if (x < 0 || z < 0 || x >= m_mapWidth || z >= m_mapDepth || cell * 4 + 3 >= m_map.size())
    {
        return vector3{};
    }
    return vector3{m_map[cell * 4 + 1], 0.f, m_map[cell * 4 + 2]};
}

vector3 Swarm::flowAt(const vector3& world, int level) const
{
    const std::size_t cells = static_cast<std::size_t>(std::max(m_mapWidth, 0)) * static_cast<std::size_t>(std::max(m_mapDepth, 0));
    const vector3 low = boxMin();
    const int x = static_cast<int>(std::floor((world.x - low.x) / m_mapCell));
    const int z = static_cast<int>(std::floor((world.z - low.z) / m_mapCell));
    if (level <= 0 || level >= wayLevels() || m_map.size() != cells * 4 * static_cast<std::size_t>(wayLevels()) || x < 0 || z < 0 ||
        x >= m_mapWidth || z >= m_mapDepth)
    {
        return flowAt(world);
    }
    const std::size_t cell = cells * static_cast<std::size_t>(level) + static_cast<std::size_t>(z) * static_cast<std::size_t>(m_mapWidth) +
                             static_cast<std::size_t>(x);
    return vector3{m_map[cell * 4 + 1], 0.f, m_map[cell * 4 + 2]};
}

void Swarm::updateStatuses(float dt)
{
    // The scene's zone nodes, a few times a second: they may move, appear and go.
    m_sceneZoneSince += dt;
    if (m_sceneZoneSince >= kZoneLook)
    {
        m_sceneZoneSince = 0.f;
        findSceneZones();
    }
    bool zones = !m_sceneZones.empty();
    for (const StatusZone& zone : m_statusZones)
    {
        zones = zones || zone.used;
    }
    if (zones)
    {
        m_statusWatchUntil = std::max(m_statusWatchUntil, m_simTime + static_cast<double>(m_corpseSeconds) + 2.0);
    }
    if (!m_compute || m_gpuCapacity <= 0 || m_statusBuffer == 0)
    {
        for (std::vector<vector3>& list : m_inStatus)
        {
            list.clear();
        }
        return;
    }
    GpuCompute& compute = *m_compute;
    const std::size_t capacity = static_cast<std::size_t>(m_gpuCapacity);
    const std::size_t types = kStatusSlot;
    if (m_lookAgentsTicket != 0 || m_lookStatusTicket != 0)
    {
        // The two answers of one look, whichever comes first.
        if (m_lookAgentsTicket != 0 && !m_lookAgentsHere)
        {
            m_lookAgents.resize(capacity);
            m_lookAgentsHere = compute.takeReadback(m_lookAgentsTicket, m_lookAgents.data(), capacity * sizeof(SwarmAgent));
        }
        if (m_lookStatusTicket != 0 && !m_lookStatusHere)
        {
            m_lookStatus.resize(capacity * types);
            m_lookStatusHere = compute.takeReadback(m_lookStatusTicket, m_lookStatus.data(), capacity * types * sizeof(float));
        }
        if (m_lookAgentsHere && m_lookStatusHere)
        {
            m_lookAgentsTicket = m_lookStatusTicket = 0;
            m_lookAgentsHere = m_lookStatusHere = false;
            for (std::vector<vector3>& list : m_inStatus)
            {
                list.clear();
            }
            for (std::size_t i = 0; i < capacity && i < static_cast<std::size_t>(m_highWater); ++i)
            {
                if (m_lookAgents[i].alive < 0.5f)
                {
                    continue;
                }
                for (std::size_t t = 0; t < m_statusTypes.size(); ++t)
                {
                    if (m_lookStatus[i * types + t] > 0.f)
                    {
                        m_inStatus[t].push_back(m_lookAgents[i].position);
                    }
                }
            }
        }
    }
    else if (m_simTime < m_statusWatchUntil)
    {
        m_lookSince += dt;
        if (m_lookSince >= kStatusLook)
        {
            m_lookSince = 0.f;
            m_lookAgentsTicket = compute.requestReadback(m_agentBuffers[m_current], 0, capacity * sizeof(SwarmAgent));
            m_lookStatusTicket =
                compute.requestReadback(m_statusBuffer, kStatusTable * sizeof(float), capacity * types * sizeof(float));
            m_lookAgentsHere = m_lookStatusHere = false;
            if (m_lookAgentsTicket == 0 || m_lookStatusTicket == 0)
            {
                m_lookAgentsTicket = m_lookStatusTicket = 0;
            }
        }
    }
    else
    {
        for (std::vector<vector3>& list : m_inStatus)
        {
            list.clear();
        }
    }

    // What shows each state: the emitter of the child it names, at agents in the state
    // picked in turn.
    if (!node())
    {
        return;
    }
    for (std::size_t t = 0; t < m_statusTypes.size(); ++t)
    {
        const SwarmStatusType& type = m_statusTypes[t];
        const std::vector<vector3>& where = m_inStatus[t];
        if (where.empty() || type.emitter.empty() || type.rate <= 0.f)
        {
            m_statusCarry[t] = 0.f;
            continue;
        }
        ParticleEmitter* emitter = nullptr;
        const Node* holder = nullptr;
        for (const auto& child : node()->children())
        {
            if (!child || child->name() != type.emitter)
            {
                continue;
            }
            for (const auto& object : child->objects())
            {
                emitter = object && object->asParticleEmitter() ? object->asParticleEmitter() : emitter;
            }
            holder = child.get();
        }
        if (!emitter || !holder)
        {
            continue;
        }
        m_statusCarry[t] += type.rate * dt * static_cast<float>(where.size());
        const int count = std::min(static_cast<int>(m_statusCarry[t]), 512);
        m_statusCarry[t] -= static_cast<float>(static_cast<int>(m_statusCarry[t]));
        // Turned and scaled as the emitter's node is, standing where the agent is.
        Matrix4 at = holder->worldMatrix();
        for (int i = 0; i < count; ++i)
        {
            m_statusSeed = m_statusSeed * 1664525u + 1013904223u;
            const vector3& place = where[static_cast<std::size_t>((m_statusSeed >> 8) % static_cast<std::uint32_t>(where.size()))];
            at.m[12] = place.x;
            at.m[13] = place.y;
            at.m[14] = place.z;
            emitter->emitAt(at, 1);
        }
    }
}

void Swarm::damageSphere(const vector3& center, float radius, float amount)
{
    damageCapsule(center, center, radius, amount);
}

void Swarm::blast(const vector3& center, float radius, float amount, float push, float lift)
{
    if (radius <= 0.f || (amount <= 0.f && push <= 0.f))
    {
        return;
    }
    OneShot shot;
    shot.shape = {
        {center.x, center.y, center.z, radius},
        {center.x, center.y, center.z, 0.f},
        {std::max(0.f, amount), kShapeBlast, std::max(0.f, push), std::clamp(lift, 0.f, 4.f)}};
    m_oneShots.push_back(shot);
}

void Swarm::damageCone(const vector3& apex, const vector3& direction, float range, float angle, float amount)
{
    const float length = direction.length();
    if (amount <= 0.f || length < 1.0e-6f || range <= 0.f)
    {
        return;
    }
    const vector3 end = apex + direction * (range / length);
    const float cosine = std::cos(std::clamp(angle, 0.f, 89.f) * 0.01745329252f);
    OneShot shot;
    shot.shape = {{apex.x, apex.y, apex.z, 0.f}, {end.x, end.y, end.z, cosine}, {amount, kShapeCone, 0.f, 0.f}};
    m_oneShots.push_back(shot);
}

void Swarm::shoot(const vector3& from, const vector3& to, float radius, float amount, int tag)
{
    OneShot shot;
    shot.shape = {{from.x, from.y, from.z, std::max(0.f, radius)}, {to.x, to.y, to.z, 0.f}, {std::max(0.f, amount), kShapeProbe, 0.f, 0.f}};
    shot.shot = true;
    shot.tag = tag;
    m_oneShots.push_back(shot);
}

int Swarm::addQuery(const vector3& center, float radius)
{
    for (int i = 0; i < kMaxQueries; ++i)
    {
        if (!m_queries[i].used)
        {
            m_queries[i] = Query{};
            m_queries[i].used = true;
            m_queries[i].center = center;
            m_queries[i].radius = std::max(0.f, radius);
            return i;
        }
    }
    return -1;
}

void Swarm::setQuery(int query, const vector3& center, float radius)
{
    if (query >= 0 && query < kMaxQueries && m_queries[query].used)
    {
        m_queries[query].center = center;
        m_queries[query].radius = std::max(0.f, radius);
    }
}

void Swarm::removeQuery(int query)
{
    if (query >= 0 && query < kMaxQueries)
    {
        m_queries[query] = Query{};
    }
}

bool Swarm::queryResult(int query, SwarmFind& out) const
{
    if (query < 0 || query >= kMaxQueries || !m_queries[query].used)
    {
        out = SwarmFind{};
        return false;
    }
    out = m_queries[query].result;
    return true;
}

int Swarm::addZone(const vector3& low, const vector3& high)
{
    for (int i = 0; i < kMaxZones; ++i)
    {
        if (!m_zones[i].used)
        {
            m_zones[i] = Zone{};
            m_zones[i].used = true;
            setZone(i, low, high);
            return i;
        }
    }
    return -1;
}

void Swarm::setZone(int zone, const vector3& low, const vector3& high)
{
    if (zone >= 0 && zone < kMaxZones && m_zones[zone].used)
    {
        m_zones[zone].low = {std::min(low.x, high.x), std::min(low.y, high.y), std::min(low.z, high.z)};
        m_zones[zone].high = {std::max(low.x, high.x), std::max(low.y, high.y), std::max(low.z, high.z)};
    }
}

void Swarm::removeZone(int zone)
{
    if (zone >= 0 && zone < kMaxZones)
    {
        m_zones[zone] = Zone{};
    }
}

void Swarm::setAttackSeconds(float seconds)
{
    m_attackSeconds = seconds > 0.f ? std::min(seconds, 60.f) : 0.f;
    m_statusTypesDirty = true;
}

void Swarm::setAttackStrike(float share)
{
    m_attackStrike = std::clamp(share, 0.f, 1.f);
    m_statusTypesDirty = true;
}

void Swarm::setAttackClip(std::string clip)
{
    if (clip == m_attackClipId)
    {
        return;
    }
    m_attackClipId = std::move(clip);
    m_clipsDirty = true;
    m_bakedValid = false;
}

int Swarm::addTarget(const vector3& a, const vector3& b, float radius)
{
    for (int i = 0; i < kMaxTargets; ++i)
    {
        if (!m_targets[i].used)
        {
            m_targets[i] = Target{};
            m_targets[i].used = true;
            m_targets[i].a = a;
            m_targets[i].b = b;
            m_targets[i].radius = std::max(0.f, radius);
            return i;
        }
    }
    return -1;
}

void Swarm::setTarget(int target, const vector3& a, const vector3& b, float radius)
{
    if (target >= 0 && target < kMaxTargets && m_targets[target].used)
    {
        m_targets[target].a = a;
        m_targets[target].b = b;
        m_targets[target].radius = std::max(0.f, radius);
    }
}

void Swarm::removeTarget(int target)
{
    if (target >= 0 && target < kMaxTargets)
    {
        m_targets[target].used = false;
    }
}

int Swarm::targetAttackers(int target) const
{
    return target >= 0 && target < kMaxTargets && m_targets[target].used ? m_targets[target].attackers : 0;
}

float Swarm::takeTargetDamage(int target)
{
    if (target < 0 || target >= kMaxTargets || !m_targets[target].used)
    {
        return 0.f;
    }
    const float dealt = m_targets[target].damage;
    m_targets[target].damage = 0.f;
    return dealt;
}

int Swarm::zoneCount(int zone) const
{
    return zone >= 0 && zone < kMaxZones && m_zones[zone].used ? m_zones[zone].count : 0;
}

int Swarm::densityAt(float x, float z) const
{
    if (m_density.size() != static_cast<std::size_t>(kDensitySide * kDensitySide))
    {
        return 0;
    }
    const vector3 low = boxMin();
    const float fx = (x - low.x) / (2.f * m_extents.x);
    const float fz = (z - low.z) / (2.f * m_extents.z);
    if (fx < 0.f || fz < 0.f || fx >= 1.f || fz >= 1.f)
    {
        return 0;
    }
    const int cx = static_cast<int>(fx * static_cast<float>(kDensitySide));
    const int cz = static_cast<int>(fz * static_cast<float>(kDensitySide));
    return static_cast<int>(m_density[static_cast<std::size_t>(cz * kDensitySide + cx)]);
}

int Swarm::onWay(int level) const
{
    if (level == 1 || level == 2)
    {
        return m_onWay[level - 1];
    }
    return level == 0 ? std::max(0, m_alive - m_onWay[0] - m_onWay[1]) : 0;
}

int Swarm::heldSideWanted() const
{
    if (m_patience <= 0.f)
    {
        return 0;
    }
    int side = 64;
    while (side < kMaxHeldSide && 2.f * std::max(m_extents.x, m_extents.z) / static_cast<float>(side) > 1.2f)
    {
        side *= 2;
    }
    return side;
}

int Swarm::heldUpAt(float x, float z) const
{
    const int kDensitySide = m_heldSide;
    if (kDensitySide <= 0 || m_heldUp.size() != static_cast<std::size_t>(kDensitySide * kDensitySide))
    {
        return 0;
    }
    const vector3 low = boxMin();
    const float fx = (x - low.x) / (2.f * m_extents.x);
    const float fz = (z - low.z) / (2.f * m_extents.z);
    if (fx < 0.f || fz < 0.f || fx >= 1.f || fz >= 1.f)
    {
        return 0;
    }
    const int cx = static_cast<int>(fx * static_cast<float>(kDensitySide));
    const int cz = static_cast<int>(fz * static_cast<float>(kDensitySide));
    return static_cast<int>(m_heldUp[static_cast<std::size_t>(cz * kDensitySide + cx)]);
}

// How packed with held up agents the map is at one of its cells, 0 to 1: between the
// middles of the cells of the map the held up are counted in, which are larger.
float Swarm::crowdAt(int x, int z) const
{
    const int side = m_heldSide;
    if (side <= 0 || m_crowd.size() != static_cast<std::size_t>(side * side) || m_mapWidth <= 0 || m_mapDepth <= 0)
    {
        return 0.f;
    }
    const float fx = (static_cast<float>(x) + 0.5f) / static_cast<float>(m_mapWidth) * static_cast<float>(side) - 0.5f;
    const float fz = (static_cast<float>(z) + 0.5f) / static_cast<float>(m_mapDepth) * static_cast<float>(side) - 0.5f;
    const int x0 = std::clamp(static_cast<int>(std::floor(fx)), 0, side - 1);
    const int z0 = std::clamp(static_cast<int>(std::floor(fz)), 0, side - 1);
    const int x1 = std::min(x0 + 1, side - 1);
    const int z1 = std::min(z0 + 1, side - 1);
    const float tx = std::clamp(fx - static_cast<float>(x0), 0.f, 1.f);
    const float tz = std::clamp(fz - static_cast<float>(z0), 0.f, 1.f);
    auto at = [this, side](int cx, int cz) { return m_crowd[static_cast<std::size_t>(cz * side + cx)]; };
    const float near = at(x0, z0) + (at(x1, z0) - at(x0, z0)) * tx;
    const float far = at(x0, z1) + (at(x1, z1) - at(x0, z1)) * tx;
    return near + (far - near) * tz;
}

// Where the held up stand, smoothed, and the way of level 1 worked out again from it when
// it has changed enough.
void Swarm::updateCrowd(float dt)
{
    const int kDensitySide = m_heldSide;
    const std::size_t count = static_cast<std::size_t>(kDensitySide * kDensitySide);
    if (m_patience <= 0.f || count == 0)
    {
        m_crowd.clear();
        m_crowdUsed.clear();
        return;
    }
    if (m_crowd.size() != count)
    {
        m_crowd.assign(count, 0.f);
    }
    if (m_heldUp.size() == count && dt > 0.f)
    {
        // A cell is packed when as many stand held up in it as fit on its floor.
        const float cellArea = (2.f * m_extents.x / static_cast<float>(kDensitySide)) * (2.f * m_extents.z / static_cast<float>(kDensitySide));
        const float packed = std::max(1.f, 0.8f * cellArea / (4.f * m_agentRadius * m_agentRadius));
        const float fill = std::min(1.f, dt / kCrowdFill);
        const float empty = std::min(1.f, dt / kCrowdEmpty);
        for (std::size_t i = 0; i < count; ++i)
        {
            // More than packed where they stand on each other.
            const float target = std::min(4.f, static_cast<float>(m_heldUp[i]) / packed);
            m_crowd[i] += (target - m_crowd[i]) * (target > m_crowd[i] ? fill : empty);
        }
    }
    m_crowdClock += std::max(0.f, dt);
    const std::size_t cells = static_cast<std::size_t>(std::max(m_mapWidth, 0)) * static_cast<std::size_t>(std::max(m_mapDepth, 0));
    if (m_crowdClock < kCrowdSeconds || m_flowRunning || m_flowNeeded || m_bakeNeeded || m_patchNeeded || cells == 0 ||
        m_map.size() != cells * 12)
    {
        return;
    }
    m_crowdClock = 0.f;
    float change = 0.f;
    for (std::size_t i = 0; i < count; ++i)
    {
        change = std::max(change, std::fabs(m_crowd[i] - (i < m_crowdUsed.size() ? m_crowdUsed[i] : 0.f)));
    }
    if (change >= kCrowdChange)
    {
        // The two ways that count the queues.
        m_flow.after.assign(1, 2);
        startFlow(1);
        m_flowRunning = true;
        m_flowCrowdOnly = true;
    }
}

bool Swarm::densest(const vector3& center, float radius, vector3& out, int* count) const
{
    if (count)
    {
        *count = 0;
    }
    if (m_density.size() != static_cast<std::size_t>(kDensitySide * kDensitySide))
    {
        return false;
    }
    const vector3 low = boxMin();
    const float cellX = 2.f * m_extents.x / static_cast<float>(kDensitySide);
    const float cellZ = 2.f * m_extents.z / static_cast<float>(kDensitySide);
    std::uint32_t best = 0;
    for (int z = 0; z < kDensitySide; ++z)
    {
        for (int x = 0; x < kDensitySide; ++x)
        {
            const std::uint32_t here = m_density[static_cast<std::size_t>(z * kDensitySide + x)];
            if (here <= best)
            {
                continue;
            }
            const float px = low.x + (static_cast<float>(x) + 0.5f) * cellX;
            const float pz = low.z + (static_cast<float>(z) + 0.5f) * cellZ;
            const float dx = px - center.x;
            const float dz = pz - center.z;
            if (dx * dx + dz * dz > radius * radius)
            {
                continue;
            }
            best = here;
            out = {px, groundHeight(px, pz), pz};
        }
    }
    if (count)
    {
        *count = static_cast<int>(best);
    }
    return best > 0;
}

bool Swarm::requestDrawn()
{
    if (!m_compute || m_drawnTicket != 0 || m_indirectBuffer == 0)
    {
        return false;
    }
    if (m_levelCount <= 0)
    {
        return false;
    }
    // The levels as they are now: the answer is counted with them.
    m_drawnLevelCount = m_levelCount;
    int bins = 0;
    for (int level = 0; level < m_levelCount; ++level)
    {
        m_drawnLevels[level] = m_levels[level];
        bins += m_levels[level].walking ? m_drawWalks + m_drawDeaths : m_drawStills + 1;
    }
    m_drawnWalkingBins = m_drawWalks + m_drawDeaths;
    m_drawnStillBins = m_drawStills + 1;
    m_drawnModels = m_drawModels;
    m_drawnBaseModels = m_drawModels / std::max(m_drawGroups, 1);
    m_drawnStrikes = m_drawStrikes;
    m_drawnWalks = m_drawWalks;
    m_drawnTicket = m_compute->requestReadback(m_indirectBuffer, 0, static_cast<std::size_t>(m_drawnModels * bins) * 20);
    return m_drawnTicket != 0;
}

bool Swarm::takeDrawn(SwarmDrawn& drawn)
{
    if (!m_compute || m_drawnTicket == 0)
    {
        return false;
    }
    int bins = 0;
    for (int level = 0; level < m_drawnLevelCount; ++level)
    {
        bins += m_drawnLevels[level].walking ? m_drawnWalkingBins : m_drawnStillBins;
    }
    std::vector<std::uint32_t> words(static_cast<std::size_t>(m_drawnModels * bins) * 5, 0u);
    if (!m_compute->takeReadback(m_drawnTicket, words.data(), words.size() * sizeof(std::uint32_t)))
    {
        return false;
    }
    m_drawnTicket = 0;
    drawn = {};
    drawn.levels = m_drawnLevelCount;
    drawn.draws = m_drawnModels * bins;
    std::size_t at = 0;
    for (int model = 0; model < m_drawnModels; ++model)
    {
        for (int level = 0; level < m_drawnLevelCount; ++level)
        {
            const Level& one = m_drawnLevels[level];
            const int count = one.walking ? m_drawnWalkingBins : m_drawnStillBins;
            for (int bin = 0; bin < count; ++bin, ++at)
            {
                const int agents = static_cast<int>(words[at * 5 + 1]);
                drawn.total += agents;
                drawn.whole += one.whole ? agents : 0;
                drawn.walking += one.walking ? agents : 0;
                drawn.shadowed += one.shadowed ? agents : 0;
                drawn.tinted += model >= m_drawnBaseModels && m_drawnBaseModels > 0 ? agents : 0;
                drawn.striking += one.walking && bin >= m_drawnWalks && bin < m_drawnWalks + m_drawnStrikes ? agents : 0;
            }
        }
    }
    return true;
}

bool Swarm::takeDrawn(int& nearCount, int& farCount)
{
    SwarmDrawn drawn;
    if (!takeDrawn(drawn))
    {
        return false;
    }
    nearCount = drawn.whole;
    farCount = drawn.total - drawn.whole;
    return true;
}

bool Swarm::takeEvents(std::vector<SwarmEvent>& out)
{
    if (m_events.empty())
    {
        return false;
    }
    out.insert(out.end(), m_events.begin(), m_events.end());
    m_events.clear();
    return true;
}

void Swarm::pollRounds()
{
    if (!m_compute)
    {
        return;
    }
    // In the order they were asked: an answer is never told before an older one.
    while (!m_rounds.empty())
    {
        Round& round = m_rounds.front();
        if (round.countsTicket != 0 &&
            m_compute->takeReadback(round.countsTicket, round.counts.data(), round.counts.size() * sizeof(std::uint32_t)))
        {
            round.countsTicket = 0;
        }
        if (round.recordsTicket != 0 &&
            m_compute->takeReadback(round.recordsTicket, round.records.data(), round.records.size() * sizeof(float)))
        {
            round.recordsTicket = 0;
        }
        if (round.countsTicket != 0 || round.recordsTicket != 0)
        {
            break;
        }
        finishRound(round);
        m_rounds.pop_front();
    }
}

void Swarm::finishRound(Round& round)
{
    if (round.generation != m_generation)
    {
        return;
    }
    const std::vector<std::uint32_t>& counts = round.counts;
    const std::vector<float>& records = round.records;
    m_alive = static_cast<int>(counts[1]);
    m_onWay[0] = static_cast<int>(counts[3]);
    m_onWay[1] = static_cast<int>(counts[4]);
    for (std::size_t i = 0; i < round.zones.size(); ++i)
    {
        const int zone = round.zones[i];
        if (zone >= 0 && zone < kMaxZones && m_zones[zone].used)
        {
            m_zones[zone].count = static_cast<int>(counts[static_cast<std::size_t>(kZoneCounts) + i]);
        }
    }
    const std::size_t densityEnd = static_cast<std::size_t>(kDensityStart + kDensitySide * kDensitySide);
    m_density.assign(counts.begin() + kDensityStart, counts.begin() + static_cast<std::ptrdiff_t>(densityEnd));
    // The held up, when the round counted them in the map there is now.
    const std::size_t held = static_cast<std::size_t>(m_heldSide) * static_cast<std::size_t>(m_heldSide);
    if (held > 0 && counts.size() == static_cast<std::size_t>(kHeldStart) + held)
    {
        m_heldUp.assign(counts.begin() + kHeldStart, counts.end());
    }
    else
    {
        m_heldUp.clear();
    }
    // The targets: who was at each, and what they dealt in the time the round stands for.
    for (std::size_t i = 0; i < round.targets.size(); ++i)
    {
        const int target = round.targets[i];
        if (target >= 0 && target < kMaxTargets && m_targets[target].used)
        {
            m_targets[target].attackers = static_cast<int>(counts[densityEnd + i]);
            // A blow is worth what an agent deals in the time an attack takes; with attacks
            // that take none, what it deals in the time of the round.
            m_targets[target].damage += static_cast<float>(counts[densityEnd + static_cast<std::size_t>(kMaxTargets) + i]) / 256.f *
                                        m_agentDamage * (round.attackSeconds > 0.f ? round.attackSeconds : round.seconds);
        }
    }
    for (std::size_t s = 0; s < round.slots.size(); ++s)
    {
        const int what = round.slots[s];
        if (what < 0)
        {
            continue;
        }
        const float* record = records.data() + s * 8;
        SwarmFind find;
        find.found = record[3] > 0.5f;
        if (find.found)
        {
            find.position = {record[0], record[1], record[2]};
            find.velocity = {record[4], record[5], record[6]};
            find.health = record[7];
            find.agent = static_cast<int>(record[3]) - 1;
        }
        if (what < kMaxQueries)
        {
            if (m_queries[what].used)
            {
                m_queries[what].result = find;
            }
        }
        else
        {
            SwarmEvent event;
            event.kind = find.found ? SwarmEvent::Kind::Hit : SwarmEvent::Kind::Miss;
            event.position = find.position;
            event.agent = find.agent;
            event.tag = round.tags[s];
            m_events.push_back(event);
        }
    }
    const std::uint32_t deaths = std::min(counts[0], static_cast<std::uint32_t>(kMaxEvents));
    for (std::uint32_t i = 0; i < deaths; ++i)
    {
        const float* record = records.data() + (static_cast<std::size_t>(kDeathRecords) + i * 2) * 4;
        SwarmEvent event;
        event.kind = SwarmEvent::Kind::Death;
        event.position = {record[0], record[1], record[2]};
        event.agent = static_cast<int>(record[3]);
        m_events.push_back(event);
        if (event.agent >= 0 && event.agent < m_highWater)
        {
            m_freeing.push_back({event.agent, m_simTime + static_cast<double>(m_corpseSeconds) + kFreeMargin});
        }
    }
}

float Swarm::groundHeight(float x, float z) const
{
    const vector3 low = boxMin();
    if (m_heights.empty() || m_mapWidth <= 0 || m_mapDepth <= 0)
    {
        return low.y;
    }
    const int cx = static_cast<int>(std::floor((x - low.x) / m_mapCell));
    const int cz = static_cast<int>(std::floor((z - low.z) / m_mapCell));
    if (cx < 0 || cz < 0 || cx >= m_mapWidth || cz >= m_mapDepth)
    {
        return low.y;
    }
    return m_heights[static_cast<std::size_t>(cz) * static_cast<std::size_t>(m_mapWidth) + static_cast<std::size_t>(cx)];
}

bool Swarm::wayAt(float x, float z, vector3& direction, float& pile) const
{
    direction = {};
    pile = 0.f;
    const vector3 low = boxMin();
    const int cx = static_cast<int>(std::floor((x - low.x) / m_mapCell));
    const int cz = static_cast<int>(std::floor((z - low.z) / m_mapCell));
    const std::size_t cell = static_cast<std::size_t>(cz) * static_cast<std::size_t>(std::max(m_mapWidth, 1)) +
                             static_cast<std::size_t>(cx);
    if (cx < 0 || cz < 0 || cx >= m_mapWidth || cz >= m_mapDepth || cell * 4 + 3 >= m_map.size())
    {
        return false;
    }
    direction = {m_map[cell * 4 + 1], 0.f, m_map[cell * 4 + 2]};
    pile = m_map[cell * 4 + 3];
    return true;
}

int Swarm::spawn(const SwarmSpawn& batch)
{
    if (batch.count <= 0)
    {
        return 0;
    }
    const float r = m_agentRadius;
    const float spacing = r * 2.1f;
    const vector3 low = boxMin();
    const vector3 high = boxMax();
    const int across = std::max(1, static_cast<int>(std::floor(2.f * std::max(0.f, batch.halfSize.x) / spacing)) + 1);
    const int along = std::max(1, static_cast<int>(std::floor(2.f * std::max(0.f, batch.halfSize.z) / spacing)) + 1);
    const int layerSize = across * along;
    auto random = [this]() {
        m_seed = m_seed * 1664525u + 1013904223u;
        return static_cast<float>((m_seed >> 8) & 0xFFFFFFu) / 16777215.f;
    };
    int made = 0;
    for (int i = 0; i < batch.count && room() > 0; ++i)
    {
        const int layer = i / layerSize;
        // A batch that fills the box takes its cells in order; a few at a time (a spawner)
        // take any, or each would land on the last.
        const int inLayer = batch.count < layerSize
            ? std::min(static_cast<int>(random() * static_cast<float>(layerSize)), layerSize - 1)
            : i % layerSize;
        const int ix = inLayer % across;
        const int iz = inLayer / across;
        SwarmAgent agent;
        agent.position.x = batch.center.x + (static_cast<float>(ix) - static_cast<float>(across - 1) * 0.5f) * spacing +
                           (random() - 0.5f) * r * 0.2f;
        agent.position.z = batch.center.z + (static_cast<float>(iz) - static_cast<float>(along - 1) * 0.5f) * spacing +
                           (random() - 0.5f) * r * 0.2f;
        agent.position.x = std::clamp(agent.position.x, low.x + r, high.x - r);
        agent.position.z = std::clamp(agent.position.z, low.z + r, high.z - r);
        // On the ground, or at the bottom of the batch's box when that is higher; the
        // layers after the first start above and fall.
        const float floor = std::max(groundHeight(agent.position.x, agent.position.z), batch.center.y - batch.halfSize.y);
        agent.position.y = std::min(floor + r + static_cast<float>(layer) * spacing, high.y);
        agent.radius = r;
        agent.speed = m_agentSpeed * (1.f + m_speedVariation * (random() * 2.f - 1.f));
        agent.alive = 1.f;
        agent.health = m_agentHealth;
        agent.heading = random() * 6.2831853f;
        agent.walked = random() * 4.f;
        NewAgent fresh{};
        fresh.agent = agent;
        if (!m_free.empty())
        {
            fresh.slot[0] = static_cast<std::uint32_t>(m_free.back());
            m_free.pop_back();
        }
        else
        {
            fresh.slot[0] = static_cast<std::uint32_t>(m_highWater++);
        }
        m_pendingAgents.push_back(fresh);
        ++m_spawned;
        ++made;
    }
    m_maxRadius = std::max(m_maxRadius, r);
    return made;
}

void Swarm::setNavMesh(bool follow)
{
    if (follow == m_navMesh)
    {
        return;
    }
    m_navMesh = follow;
    // Read from the next update on, and the ways worked out with it or without.
    m_navFloor.clear();
    m_navSerial = 0;
    m_navSeen = 0;
    m_navLookIn = 0.f;
    m_navReading.clear();
    m_navReadingOn = false;
    m_navWaiting = false;
    m_navPatch = false;
    m_flowNeeded = true;
}

int Swarm::navFloorCells() const
{
    if (m_navFloor.empty())
    {
        return -1;
    }
    int count = 0;
    for (const std::uint8_t floor : m_navFloor)
    {
        count += (floor & kNavFloor) ? 1 : 0;
    }
    return count;
}

float Swarm::goalDistanceAt(const vector3& world) const
{
    const std::size_t cells = static_cast<std::size_t>(m_mapWidth) * static_cast<std::size_t>(m_mapDepth);
    const vector3 low = boxMin();
    const int x = static_cast<int>(std::floor((world.x - low.x) / m_mapCell));
    const int z = static_cast<int>(std::floor((world.z - low.z) / m_mapCell));
    if (cells == 0 || m_cheapestPlain.size() != cells || x < 0 || z < 0 || x >= m_mapWidth || z >= m_mapDepth)
    {
        return -1.f;
    }
    const float metres = m_cheapestPlain[static_cast<std::size_t>(z) * static_cast<std::size_t>(m_mapWidth) + static_cast<std::size_t>(x)];
    return metres < 1.0e29f ? metres : -1.f;
}

const Navigation* Swarm::findNavigation() const
{
    const Node* top = node();
    if (!top)
    {
        return nullptr;
    }
    while (top->parent())
    {
        top = top->parent();
    }
    // As Scene::navigationFor: the one made for the narrowest agents that are at least as
    // wide as these, else the widest there is.
    const Navigation* fits = nullptr;
    const Navigation* widest = nullptr;
    const std::function<void(const Node&)> look = [&](const Node& at) {
        if (!at.active())
        {
            return;
        }
        for (const auto& object : at.objects())
        {
            const Navigation* found = object ? object->asNavigation() : nullptr;
            if (!found || found->plane() != NavPlane::XZ)
            {
                continue;
            }
            if (found->agentRadius() >= m_agentRadius - 1e-3f && (!fits || found->agentRadius() < fits->agentRadius()))
            {
                fits = found;
            }
            if (!widest || found->agentRadius() > widest->agentRadius())
            {
                widest = found;
            }
        }
        for (const auto& child : at.children())
        {
            if (child)
            {
                look(*child);
            }
        }
    };
    look(*top);
    return fits ? fits : widest;
}

bool Swarm::navPointAt(const Navigation& navigation, std::size_t cell, int point, vector3& out) const
{
    const vector3 low = boxMin();
    const int x = static_cast<int>(cell % static_cast<std::size_t>(m_mapWidth));
    const int z = static_cast<int>(cell / static_cast<std::size_t>(m_mapWidth));
    const float ground = m_heights[cell];
    // The navigation's floor follows the ground within what its agents step up, a little
    // more for the boxes it was measured with, and what a hillside of fifty degrees rises
    // over half a cell: the ground is the map's at the middle of the cell, and the floor
    // may be asked for off it.
    const float within = std::max(navigation.stepHeight(), m_stepHeight) + 0.3f + 0.6f * m_mapCell;
    // Its middle, and then four points toward its corners: a way the navigation has that is
    // narrower than a cell, as through a door, does not always go over the middle of one.
    constexpr float kOff[5][2] = {{0.f, 0.f}, {-0.3f, -0.3f}, {0.3f, -0.3f}, {-0.3f, 0.3f}, {0.3f, 0.3f}};
    vector3 at{low.x + (static_cast<float>(x) + 0.5f + kOff[point][0]) * m_mapCell, ground,
               low.z + (static_cast<float>(z) + 0.5f + kOff[point][1]) * m_mapCell};
    float floor = 0.f;
    bool found = navigation.floorAt(at, floor) && std::fabs(floor - ground) <= within;
    // The navigation looks for its floor a metre and a half up and down from where it is
    // asked. What is further than that from the map's ground, and still within what is
    // taken for the same ground, is asked for from nearer to it.
    for (float off = 1.5f; !found && off < within + 1.5f; off += 1.5f)
    {
        for (const float way : {1.f, -1.f})
        {
            at.y = ground + way * std::min(off, within);
            if (navigation.floorAt(at, floor) && std::fabs(floor - ground) <= within)
            {
                found = true;
                break;
            }
        }
    }
    if (found)
    {
        out = vector3{at.x, floor, at.z};
    }
    return found;
}

std::uint8_t Swarm::navCellOf(const Navigation& navigation, std::size_t cell) const
{
    vector3 own[5];
    int count = 0;
    for (int point = 0; point < 5; ++point)
    {
        count += navPointAt(navigation, cell, point, own[count]) ? 1 : 0;
    }
    if (count == 0)
    {
        return 0;
    }
    std::uint8_t told = kNavFloor;
    // And whether it is walked to from the cell before it along x, and along z. A wall
    // thinner than a cell leaves floor in the cells either side of it, and nothing in the
    // map's own ground when no middle of a cell is under it: what tells it is that no point
    // of the one cell is reached in a straight line from a point of the other.
    const int x = static_cast<int>(cell % static_cast<std::size_t>(m_mapWidth));
    const int z = static_cast<int>(cell / static_cast<std::size_t>(m_mapWidth));
    for (int side = 0; side < 2; ++side)
    {
        const int nx = x - (side == 0 ? 1 : 0);
        const int nz = z - (side == 1 ? 1 : 0);
        if (nx < 0 || nz < 0)
        {
            continue;
        }
        const std::size_t other = static_cast<std::size_t>(nz) * static_cast<std::size_t>(m_mapWidth) + static_cast<std::size_t>(nx);
        // The two middles first: in the open that is all there is to ask.
        vector3 theirs[5];
        int had = navPointAt(navigation, other, 0, theirs[0]) ? 1 : 0;
        bool joined = false;
        for (int i = 0; i < count && had > 0 && !joined; ++i)
        {
            joined = navigation.lineClear(own[i], theirs[0]);
        }
        if (!joined)
        {
            for (int point = 1; point < 5; ++point)
            {
                had += navPointAt(navigation, other, point, theirs[had]) ? 1 : 0;
            }
            for (int j = 0; j < had && !joined; ++j)
            {
                for (int i = 0; i < count && !joined; ++i)
                {
                    joined = navigation.lineClear(own[i], theirs[j]);
                }
            }
        }
        // With no floor in the other there is nothing to walk to: its own cost says so.
        if (had > 0 && !joined)
        {
            told = static_cast<std::uint8_t>(told | (side == 0 ? kNavCutX : kNavCutZ));
        }
    }
    return told;
}

void Swarm::watchNavigation(float dt)
{
    // The scene's navigation, looked for about once a second, and at every update while it
    // has a bake to do or its floor is being read.
    m_navLookIn -= std::max(dt, 0.f);
    if (m_navLookIn > 0.f && !m_navWaiting)
    {
        return;
    }
    m_navLookIn = 1.f;
    const std::size_t cells = static_cast<std::size_t>(m_mapWidth) * static_cast<std::size_t>(m_mapDepth);
    const Navigation* navigation = findNavigation();
    const bool usable = navigation && navigation->baked() && cells > 0 && m_heights.size() == cells;
    bool again = false;
    // A bake the navigation has to do counts as on its way while it is being done, or for a
    // while when it has not begun: one that never begins (a navigation nobody updates) is
    // not waited for without end.
    constexpr float kPendingLimit = 3.f;
    const bool baking = navigation && navigation->baking();
    const bool pending = navigation && navigation->bakePending() && !baking;
    m_navPendingFor = pending ? m_navPendingFor + std::max(dt, 0.f) : 0.f;
    const bool changing = baking || (pending && m_navPendingFor <= kPendingLimit);
    if (!usable)
    {
        // It is gone, or was never there: the way is the swarm's own. One that is there
        // and about to be baked for the first time is waited for.
        m_navReading.clear();
        m_navReadingOn = false;
        m_navPatch = false;
        m_navPatchLate = false;
        m_navWaiting = navigation != nullptr && !navigation->baked() && changing;
        m_navFlowsWait = m_navWaiting;
        if (!m_navFloor.empty())
        {
            m_navFloor.clear();
            m_navSerial = 0;
            again = true;
        }
    }
    else
    {
        // (`changing`: its floor is about to change, and what is read now would be read again.)
        const std::uint64_t serial = navigation->serial();
        const std::uint64_t seen = navigation->revision();
        const bool current = m_navFloor.size() == cells && serial == m_navSerial && seen == m_navSeen;
        if (m_navReadingOn && (current || serial != m_navReadingSerial || m_navReading.size() != cells))
        {
            // Of another navigation, or of another map. A reading of this one as it was a
            // moment ago goes on to its end all the same: begun again at every change, it
            // would never be done on a map that takes longer to read than the navigation
            // takes to change, and then it is read once more.
            m_navReadingOn = false;
        }
        if (!current && !m_navReadingOn && (!changing || m_navFloor.empty()))
        {
            m_navReading.assign(cells, 0);
            m_navReadingOn = true;
            m_navNext = 0;
            m_navReadingSerial = serial;
            m_navReadingSeen = seen;
        }
        if (m_navReadingOn)
        {
            // A little each update: a large map is a quarter of a million cells, each asked
            // of the navigation up to five times.
            constexpr double kReadMs = 2.0;
            const auto started = std::chrono::steady_clock::now();
            while (m_navNext < cells)
            {
                m_navReading[m_navNext] = navCellOf(*navigation, m_navNext);
                ++m_navNext;
                if ((m_navNext & 63u) == 0 &&
                    std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - started).count() >= kReadMs)
                {
                    break;
                }
            }
            if (m_navNext >= cells)
            {
                m_navFloor.swap(m_navReading);
                m_navReading.clear();
                m_navReadingOn = false;
                // Read as the navigation was when the reading began: changed since, it is
                // not the one read, and is read again.
                m_navSerial = m_navReadingSerial;
                m_navSeen = m_navReadingSeen;
                // The whole was read on the ground as it is now, but for a part whose ground
                // changed while it was read: that part is read once more.
                m_navPatch = m_navPatchLate;
                m_navPatchLate = false;
                again = true;
            }
        }
        else if (current && m_navPatch && !changing)
        {
            // The ground of a part changed and the navigation is as it was read: its floor
            // is read again there, on the new ground.
            // And one cell further along x and z: what those tell of the cell before them is
            // of a cell of this part.
            for (int z = std::max(m_navPatchBox[1], 0); z <= std::min(m_navPatchBox[3] + 1, m_mapDepth - 1); ++z)
            {
                for (int x = std::max(m_navPatchBox[0], 0); x <= std::min(m_navPatchBox[2] + 1, m_mapWidth - 1); ++x)
                {
                    const std::size_t cell = static_cast<std::size_t>(z) * static_cast<std::size_t>(m_mapWidth) + static_cast<std::size_t>(x);
                    m_navFloor[cell] = navCellOf(*navigation, cell);
                }
            }
            m_navPatch = false;
            again = true;
        }
        m_navWaiting = changing || m_navReadingOn || m_navPatch;
        // With no floor read for this map yet, the way waits for the one being read.
        m_navFlowsWait = m_navReadingOn && m_navFloor.size() != cells;
    }
    if (again && !m_flowNeeded)
    {
        startFlows();
    }
}

int Swarm::bake(PhysicsWorld* physics)
{
    const float side = 2.f * std::max(m_extents.x, m_extents.z);
    m_mapCell = std::max(m_cellSize, side / static_cast<float>(kMaxMapSide));
    m_mapWidth = std::clamp(static_cast<int>(std::ceil(2.f * m_extents.x / m_mapCell)), 1, kMaxMapSide);
    m_mapDepth = std::clamp(static_cast<int>(std::ceil(2.f * m_extents.z / m_mapCell)), 1, kMaxMapSide);
    const vector3 low = boxMin();
    const vector3 high = boxMax();
    const std::size_t cells = static_cast<std::size_t>(m_mapWidth) * static_cast<std::size_t>(m_mapDepth);
    m_heights.assign(cells, low.y);
    if (!physics)
    {
        return 0;
    }
    return bakeGroundHeights(*physics, low, high, m_mapCell, m_mapWidth, m_mapDepth, m_heights);
}

void Swarm::buildFlow()
{
    m_flow.after.clear();
    for (int level = 0; level < wayLevels(); ++level)
    {
        startFlow(level);
        stepFlow(-1.);
    }
}

void Swarm::startFlows()
{
    m_flow.after.clear();
    for (int level = 1; level < wayLevels(); ++level)
    {
        m_flow.after.push_back(level);
    }
    startFlow(0);
    m_flowRunning = true;
    m_flowCrowdOnly = false;
}

void Swarm::bakePatch(PhysicsWorld& physics)
{
    const std::size_t cells = static_cast<std::size_t>(m_mapWidth) * static_cast<std::size_t>(m_mapDepth);
    if (cells == 0 || m_heights.size() != cells)
    {
        return;
    }
    const vector3 low = boxMin();
    // A cell more each side: the rays of a cell beside the box may have found what stood in it.
    const int x0 = std::max(0, static_cast<int>(std::floor((m_patch[0] - low.x) / m_mapCell)) - 1);
    const int z0 = std::max(0, static_cast<int>(std::floor((m_patch[1] - low.z) / m_mapCell)) - 1);
    const int x1 = std::min(m_mapWidth - 1, static_cast<int>(std::floor((m_patch[2] - low.x) / m_mapCell)) + 1);
    const int z1 = std::min(m_mapDepth - 1, static_cast<int>(std::floor((m_patch[3] - low.z) / m_mapCell)) + 1);
    if (x0 > x1 || z0 > z1)
    {
        return;
    }
    bakeGroundHeightsRegion(physics, low, boxMax(), m_mapCell, m_mapWidth, m_mapDepth, x0, z0, x1, z1, m_heights);
    // The agents stand on the new ground at once; its way comes when it is worked out.
    if (m_map.size() >= cells * 4 && m_map.size() % (cells * 4) == 0)
    {
        // Only the first block holds the ground (stepFlow).
        for (std::size_t block = 0; block < cells * 4; block += cells * 4)
        {
            for (int z = z0; z <= z1; ++z)
            {
                for (int x = x0; x <= x1; ++x)
                {
                    const std::size_t cell = static_cast<std::size_t>(z) * static_cast<std::size_t>(m_mapWidth) + static_cast<std::size_t>(x);
                    m_map[block + cell * 4] = m_heights[cell];
                }
            }
        }
        m_mapDirty = true;
    }
}

void Swarm::rebake(const vector3& boxMin, const vector3& boxMax)
{
    const float box[4] = {std::min(boxMin.x, boxMax.x), std::min(boxMin.z, boxMax.z),
                          std::max(boxMin.x, boxMax.x), std::max(boxMin.z, boxMax.z)};
    if (!m_patchNeeded)
    {
        m_patchNeeded = true;
        std::copy(box, box + 4, m_patch);
        return;
    }
    m_patch[0] = std::min(m_patch[0], box[0]);
    m_patch[1] = std::min(m_patch[1], box[1]);
    m_patch[2] = std::max(m_patch[2], box[2]);
    m_patch[3] = std::max(m_patch[3], box[3]);
}

void Swarm::startFlow(int level)
{
    const int width = m_mapWidth;
    const int depth = m_mapDepth;
    const std::size_t cells = static_cast<std::size_t>(width) * static_cast<std::size_t>(depth);
    m_flow.level = level;
    m_flow.phase = 0;
    m_flow.pass = 0;
    m_flow.row = 0;
    if (cells == 0)
    {
        return;
    }
    const vector3 low = boxMin();
    const int goalX = std::clamp(static_cast<int>(std::floor((m_goal.x - low.x) / m_mapCell)), 0, width - 1);
    const int goalZ = std::clamp(static_cast<int>(std::floor((m_goal.z - low.z) / m_mapCell)), 0, depth - 1);
    auto at = [width](int x, int z) { return static_cast<std::size_t>(z) * static_cast<std::size_t>(width) + static_cast<std::size_t>(x); };

    // What a cell costs to cross, next to plain ground: the scene's "NavArea <cost> ..."
    // boxes (Navigation.h), read here each time. No floor at all (cost 0) is not closed, or
    // whoever stands in it would have no way out: it costs a thousand times more.
    std::vector<float>& areaCost = m_flow.areaCost;
    areaCost.assign(cells, 1.f);
    if (m_navAreas && node())
    {
        const Node* top = node();
        while (top->parent())
        {
            top = top->parent();
        }
        std::vector<NavMeshLink> links;
        std::vector<NavMeshArea> areas;
        navigationNodes(*top, 0.5f, links, areas);
        for (const NavMeshArea& area : areas)
        {
            const float factor = area.cost > 0.f ? area.cost : 1000.f;
            float lowX = area.corners[0].x;
            float highX = lowX;
            float lowZ = area.corners[0].z;
            float highZ = lowZ;
            for (const vector3& corner : area.corners)
            {
                lowX = std::min(lowX, corner.x);
                highX = std::max(highX, corner.x);
                lowZ = std::min(lowZ, corner.z);
                highZ = std::max(highZ, corner.z);
            }
            const int x0 = std::max(0, static_cast<int>(std::floor((lowX - low.x) / m_mapCell)));
            const int x1 = std::min(width - 1, static_cast<int>(std::floor((highX - low.x) / m_mapCell)));
            const int z0 = std::max(0, static_cast<int>(std::floor((lowZ - low.z) / m_mapCell)));
            const int z1 = std::min(depth - 1, static_cast<int>(std::floor((highZ - low.z) / m_mapCell)));
            for (int z = z0; z <= z1; ++z)
            {
                for (int x = x0; x <= x1; ++x)
                {
                    // The middle of the cell inside the box seen from above (its corners go
                    // round it one way), and its ground within the box's height.
                    const float px = low.x + (static_cast<float>(x) + 0.5f) * m_mapCell;
                    const float pz = low.z + (static_cast<float>(z) + 0.5f) * m_mapCell;
                    int left = 0;
                    int right = 0;
                    for (int k = 0; k < 4; ++k)
                    {
                        const vector3& a = area.corners[k];
                        const vector3& b = area.corners[(k + 1) & 3];
                        const float side = (b.x - a.x) * (pz - a.z) - (b.z - a.z) * (px - a.x);
                        left += side >= 0.f ? 1 : 0;
                        right += side <= 0.f ? 1 : 0;
                    }
                    const float ground = m_heights[at(x, z)];
                    if ((left == 4 || right == 4) && ground >= area.low - 0.5f && ground <= area.high)
                    {
                        areaCost[at(x, z)] = factor;
                    }
                }
            }
        }
    }
    // The cost of the ground alone, before what the held up add to it.
    const std::vector<float> plainCost = areaCost;
    if (level >= 1)
    {
        // The ways that keep off the held up: a cell packed with them costs crowdCost times
        // more on top.
        if (level == 1)
        {
            m_crowdUsed = m_crowd;
        }
        if (m_crowdCost > 0.f && !m_crowd.empty())
        {
            for (int z = 0; z < depth; ++z)
            {
                for (int x = 0; x < width; ++x)
                {
                    areaCost[at(x, z)] *= 1.f + m_crowdCost * std::min(1.f, crowdAt(x, z));
                }
            }
        }
    }
    // What the scene's navigation does not have as floor (setNavMesh): not closed either, and
    // as dear as an area with no floor, and no dearer for being both. Apart from the cost
    // the held up are measured by, which is of the ground alone.
    m_flow.stepCost.clear();
    if (m_navMesh && m_navFloor.size() == cells)
    {
        m_flow.stepCost = areaCost;
        for (std::size_t cell = 0; cell < cells; ++cell)
        {
            if (!(m_navFloor[cell] & kNavFloor))
            {
                // The cost of the ground alone is raised, and what the held up add on top
                // stays on top: a way that keeps off them does so here too.
                const float plain = plainCost[cell];
                const float held = plain > 0.f && areaCost[cell] > plain ? areaCost[cell] / plain : 1.f;
                m_flow.stepCost[cell] = std::max(plain, 1000.f) * held;
            }
        }
    }
    m_flow.plain.assign(cells, 1.0e30f);
    m_flow.plain[at(goalX, goalZ)] = 0.f;
    m_flow.cost.assign(cells, 1.0e30f);
    m_flow.toward.assign(cells, -1);
    m_flow.open.clear();
    m_flow.settled.clear();
    m_flow.settled.reserve(cells);
    m_flow.done.assign(cells, 0);
    m_flow.cost[at(goalX, goalZ)] = 0.f;
    m_flow.open.push_back({0.f, static_cast<std::uint32_t>(at(goalX, goalZ))});
}

bool Swarm::stepFlow(double budgetMs)
{
    const int width = m_mapWidth;
    const int depth = m_mapDepth;
    const std::size_t cells = static_cast<std::size_t>(width) * static_cast<std::size_t>(depth);
    if (cells == 0)
    {
        m_map.clear();
        return true;
    }
    const auto started = std::chrono::steady_clock::now();
    auto spent = [&started, budgetMs]() {
        return budgetMs >= 0. &&
               std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - started).count() >= budgetMs;
    };
    auto at = [width](int x, int z) { return static_cast<std::size_t>(z) * static_cast<std::size_t>(width) + static_cast<std::size_t>(x); };
    using Entry = std::pair<float, std::uint32_t>;
    std::vector<float>& areaCost = m_flow.areaCost;
    std::vector<float>& stepCost = m_flow.stepCost;
    std::vector<float>& plain = m_flow.plain;
    std::vector<float>& cost = m_flow.cost;
    std::vector<std::int32_t>& toward = m_flow.toward;
    std::vector<Entry>& open = m_flow.open;
    std::vector<std::uint32_t>& settled = m_flow.settled;
    std::vector<std::uint8_t>& done = m_flow.done;
    std::vector<float>& pile = m_flow.pile;
    std::vector<float>& way = m_flow.way;
    std::vector<float>& smooth = m_flow.smooth;

    if (m_flow.phase == 0)
    {
        // The cheapest way from every cell to the goal, spreading out from the goal. A step up
        // taller than the agents walk is not closed: each metre of it costs climbCost metres.
        const float climbCost = m_flow.level == 2 ? m_overClimbCost : m_climbCost;
        const int stepX[8] = {1, -1, 0, 0, 1, 1, -1, -1};
        const int stepZ[8] = {0, 0, 1, -1, 1, -1, 1, -1};
        int sinceClock = 0;
        while (!open.empty())
        {
            if (++sinceClock >= 2048)
            {
                sinceClock = 0;
                if (spent())
                {
                    return false;
                }
            }
            std::pop_heap(open.begin(), open.end(), std::greater<Entry>());
            const Entry entry = open.back();
            open.pop_back();
            const std::size_t cell = entry.second;
            if (entry.first > cost[cell] || done[cell])
            {
                continue;
            }
            done[cell] = 1;
            // The cells in the order they were settled.
            settled.push_back(static_cast<std::uint32_t>(cell));
            const int x = static_cast<int>(cell % static_cast<std::size_t>(width));
            const int z = static_cast<int>(cell / static_cast<std::size_t>(width));
            const float here = m_heights[cell];
            for (int k = 0; k < 8; ++k)
            {
                const int nx = x + stepX[k];
                const int nz = z + stepZ[k];
                if (nx < 0 || nz < 0 || nx >= width || nz >= depth)
                {
                    continue;
                }
                const std::size_t from = at(nx, nz);
                const float there = m_heights[from];
                if (k >= 4)
                {
                    // No cutting the corner of a wall.
                    const float sideA = m_heights[at(nx, z)];
                    const float sideB = m_heights[at(x, nz)];
                    if (std::fabs(sideA - there) > m_stepHeight || std::fabs(sideB - there) > m_stepHeight)
                    {
                        continue;
                    }
                }
                // An agent walks from the neighbour to here.
                const float up = here - there;
                float length = (k >= 4 ? 1.41421356f : 1.f) * m_mapCell;
                if (up > m_stepHeight)
                {
                    length += (up - m_stepHeight) * climbCost;
                }
                // The two cells it crosses half of each. With the navigation's floor in the
                // cost, what is off it is dear to cross; what the way then is in metres of
                // walking is kept beside it.
                const float walked = length * 0.5f * (areaCost[from] + areaCost[cell]);
                if (stepCost.size() == cells)
                {
                    float dear = 0.5f * (stepCost[from] + stepCost[cell]);
                    // Through what the navigation does not walk through between the two
                    // cells (a step straight on crosses one side, one to a corner may cross
                    // any of the four round it): as dear as where it has no floor.
                    if (m_navFloor.size() == cells && navCutStep(x, z, nx, nz))
                    {
                        dear = std::max(dear, 1000.f);
                    }
                    length *= dear;
                }
                else
                {
                    length = walked;
                }
                const float total = entry.first + length;
                if (total < cost[from])
                {
                    cost[from] = total;
                    plain[from] = plain[cell] + walked;
                    toward[from] = static_cast<std::int32_t>(cell);
                    open.push_back({total, static_cast<std::uint32_t>(from)});
                    std::push_heap(open.begin(), open.end(), std::greater<Entry>());
                }
            }
        }

        // How high the pile may stand on each cell: the wall its way goes up, less the slope
        // of the pile for every metre back from it.
        pile.assign(cells, 0.f);
        for (const std::uint32_t cell : settled)
        {
            if (toward[cell] < 0)
            {
                continue;
            }
            // Settled before this one, so its own pile is known.
            const std::size_t to = static_cast<std::size_t>(toward[cell]);
            const float dx = static_cast<float>(static_cast<int>(to % static_cast<std::size_t>(width)) -
                                                static_cast<int>(cell % static_cast<std::size_t>(width)));
            const float dz = static_cast<float>(static_cast<int>(to / static_cast<std::size_t>(width)) -
                                                static_cast<int>(cell / static_cast<std::size_t>(width)));
            const float length = std::sqrt(dx * dx + dz * dz) * m_mapCell;
            const float up = m_heights[to] - m_heights[cell];
            const float wall = up > m_stepHeight ? up : 0.f;
            pile[cell] = wall > 0.f ? std::max(wall, pile[to] + wall) : std::max(0.f, pile[to] - m_pileSlope * length);
        }

        // The way of a cell points at the one it came from; then twice the mean of the ways
        // around it at the same level, so the crowd does not walk in eight directions only.
        way.assign(cells * 2, 0.f);
        for (std::size_t cell = 0; cell < cells; ++cell)
        {
            if (toward[cell] < 0)
            {
                continue;
            }
            const std::size_t to = static_cast<std::size_t>(toward[cell]);
            const float dx = static_cast<float>(static_cast<int>(to % static_cast<std::size_t>(width)) -
                                                static_cast<int>(cell % static_cast<std::size_t>(width)));
            const float dz = static_cast<float>(static_cast<int>(to / static_cast<std::size_t>(width)) -
                                                static_cast<int>(cell / static_cast<std::size_t>(width)));
            const float length = std::sqrt(dx * dx + dz * dz);
            way[cell * 2] = dx / length;
            way[cell * 2 + 1] = dz / length;
        }
        smooth.assign(cells * 2, 0.f);
        m_flow.phase = 1;
        m_flow.pass = 0;
        m_flow.row = 0;
    }

    for (; m_flow.pass < 2; ++m_flow.pass)
    {
        for (; m_flow.row < depth; ++m_flow.row)
        {
            if ((m_flow.row & 15) == 15 && spent())
            {
                return false;
            }
            const int z = m_flow.row;
            for (int x = 0; x < width; ++x)
            {
                const std::size_t cell = at(x, z);
                if (toward[cell] < 0)
                {
                    smooth[cell * 2] = 0.f;
                    smooth[cell * 2 + 1] = 0.f;
                    continue;
                }
                float sumX = 0.f;
                float sumZ = 0.f;
                for (int oz = -1; oz <= 1; ++oz)
                {
                    for (int ox = -1; ox <= 1; ++ox)
                    {
                        const int nx = x + ox;
                        const int nz = z + oz;
                        if (nx < 0 || nz < 0 || nx >= width || nz >= depth)
                        {
                            continue;
                        }
                        const std::size_t other = at(nx, nz);
                        if (std::fabs(m_heights[other] - m_heights[cell]) > m_stepHeight)
                        {
                            continue;
                        }
                        // Nor with one the navigation is not walked to from here: its way
                        // is that of the other side of what stands between the two.
                        if (m_flow.stepCost.size() == cells && m_navFloor.size() == cells && navCutStep(x, z, nx, nz))
                        {
                            continue;
                        }
                        sumX += way[other * 2];
                        sumZ += way[other * 2 + 1];
                    }
                }
                const float length = std::sqrt(sumX * sumX + sumZ * sumZ);
                if (length > 1.0e-4f)
                {
                    smooth[cell * 2] = sumX / length;
                    smooth[cell * 2 + 1] = sumZ / length;
                }
                else
                {
                    smooth[cell * 2] = way[cell * 2];
                    smooth[cell * 2 + 1] = way[cell * 2 + 1];
                }
                // Beside what the navigation does not walk through, the way has no part
                // toward it: the map's own ground has nothing there to stop who is sent at
                // it, and the mean of the ways round a cell would send them a little that way.
                if (m_flow.stepCost.size() == cells && m_navFloor.size() == cells)
                {
                    float wayX = smooth[cell * 2];
                    float wayZ = smooth[cell * 2 + 1];
                    if ((wayZ > 0.f && z + 1 < depth && navCut(x, z, x, z + 1)) || (wayZ < 0.f && z > 0 && navCut(x, z, x, z - 1)))
                    {
                        wayZ = 0.f;
                    }
                    if ((wayX > 0.f && x + 1 < width && navCut(x, z, x + 1, z)) || (wayX < 0.f && x > 0 && navCut(x, z, x - 1, z)))
                    {
                        wayX = 0.f;
                    }
                    const float left = std::sqrt(wayX * wayX + wayZ * wayZ);
                    if (left > 1.0e-4f)
                    {
                        smooth[cell * 2] = wayX / left;
                        smooth[cell * 2 + 1] = wayZ / left;
                    }
                }
            }
        }
        m_flow.row = 0;
        way.swap(smooth);
    }
    // The map: a block of cells for each level, one after the other.
    const std::size_t levels = static_cast<std::size_t>(wayLevels());
    if (m_map.size() != cells * 4 * levels)
    {
        m_map.assign(cells * 4 * levels, 0.f);
        for (std::size_t block = 0; block < 1; ++block)
        {
            for (std::size_t cell = 0; cell < cells; ++cell)
            {
                m_map[(block * cells + cell) * 4] = m_heights[cell];
            }
        }
    }
    const std::size_t level = std::min(static_cast<std::size_t>(std::max(m_flow.level, 0)), levels - 1);
    const std::size_t first = level * cells;
    if (level == 0)
    {
        m_cheapestCost = cost;
        m_cheapestPlain = plain;
    }
    for (std::size_t cell = 0; cell < cells; ++cell)
    {
        // The ground; in the block of level 1, in its place, how jammed the cheapest way from
        // here is: what this way costs over what that one does, as a share of it.
        // In the block of level 2: how far the goal is by the cheapest way, in metres of
        // walking (an agent that does not get nearer by that is held up).
        float ground = m_heights[cell];
        const float cheapest = cell < m_cheapestCost.size() ? m_cheapestCost[cell] : 1.0e30f;
        if (level == 1)
        {
            ground = cheapest < 1.0e29f && cost[cell] < 1.0e29f ? std::clamp(cost[cell] / std::max(cheapest, 1.f) - 1.f, 0.f, 100.f) : 0.f;
        }
        else if (level == 2)
        {
            // Without what the navigation's floor adds to the cost: an agent the crowd
            // pushed off that floor is no nearer or farther for it than where it stands.
            const float metres = cell < m_cheapestPlain.size() ? m_cheapestPlain[cell] : 1.0e30f;
            ground = metres < 1.0e29f ? metres : -1.f;
        }
        m_map[(first + cell) * 4] = ground;
        m_map[(first + cell) * 4 + 1] = way[cell * 2];
        m_map[(first + cell) * 4 + 2] = way[cell * 2 + 1];
        m_map[(first + cell) * 4 + 3] = pile[cell];
    }
    return true;
}

void Swarm::gatherMovers(PhysicsWorld& physics)
{
    m_movers.clear();
    std::vector<Node*> nodes;
    // The bounds of what moves: the ground of the map is not looked at.
    physics.overlapMovers(m_center, m_extents.length() + 1.f, nodes);
    for (Node* node : nodes)
    {
        if (!node || static_cast<int>(m_movers.size()) >= kMaxMovers)
        {
            continue;
        }
        float radius = 0.f;
        float halfHeight = 0.f;
        vector3 offset;
        if (!moverCapsule(*node, radius, halfHeight, offset))
        {
            continue;
        }
        const Matrix4& world = node->worldMatrix();
        const vector3 center{
            world.m[0] * offset.x + world.m[4] * offset.y + world.m[8] * offset.z + world.m[12],
            world.m[1] * offset.x + world.m[5] * offset.y + world.m[9] * offset.z + world.m[13],
            world.m[2] * offset.x + world.m[6] * offset.y + world.m[10] * offset.z + world.m[14]};
        const float half = std::max(0.f, halfHeight - radius);
        Mover mover{};
        mover.a[0] = center.x;
        mover.a[1] = center.y - half;
        mover.a[2] = center.z;
        mover.a[3] = radius;
        mover.b[0] = center.x;
        mover.b[1] = center.y + half;
        mover.b[2] = center.z;
        m_movers.push_back(mover);
    }
}

void Swarm::update(float dt, const Matrix4& world, PhysicsWorld* physics)
{
    const vector3 center{world.m[12], world.m[13], world.m[14]};
    if (!m_centerKnown || center.x != m_center.x || center.y != m_center.y || center.z != m_center.z)
    {
        m_center = center;
        m_centerKnown = true;
        m_bakeNeeded = true;
    }
    if (m_bakeNeeded)
    {
        // The whole map covers what a part asked for, and a way half worked out is of the old map.
        m_patchNeeded = false;
        m_flowRunning = false;
        m_flowCrowdOnly = false;
        // The colliders reach the physics world at its first step, which may come after
        // this: a bake that finds nothing is tried again for a while before it is believed.
        const int hits = bake(physics);
        if (physics && hits == 0 && m_emptyBakes < 20)
        {
            ++m_emptyBakes;
            return;
        }
        m_emptyBakes = 0;
        m_bakeNeeded = false;
        m_flowNeeded = true;
        // The navigation's floor is read again on the new map. Until it is, the one read
        // before is gone by when the map has the cells it had; with none, the way waits for
        // the reading (watchNavigation), so that the crowd does not walk for a while as if
        // there were no navigation.
        if (m_navFloor.size() != static_cast<std::size_t>(m_mapWidth) * static_cast<std::size_t>(m_mapDepth))
        {
            m_navFloor.clear();
        }
        m_navSerial = 0;
        m_navReading.clear();
        m_navReadingOn = false;
        m_navPatch = false;
        m_navPatchLate = false;
        m_navLookIn = 0.f;
    }
    else if (m_patchNeeded && physics)
    {
        m_patchNeeded = false;
        const vector3 low = boxMin();
        const int x0 = static_cast<int>(std::floor((m_patch[0] - low.x) / m_mapCell)) - 1;
        const int z0 = static_cast<int>(std::floor((m_patch[1] - low.z) / m_mapCell)) - 1;
        const int x1 = static_cast<int>(std::floor((m_patch[2] - low.x) / m_mapCell)) + 1;
        const int z1 = static_cast<int>(std::floor((m_patch[3] - low.z) / m_mapCell)) + 1;
        bakePatch(*physics);
        // The ground of that part changed: so may what of it is the navigation's floor.
        // Looked at now: read there when the navigation is as it was read, and when it has
        // that part to bake again itself, all of it once it has.
        if (m_navMesh)
        {
            if (m_navPatch)
            {
                m_navPatchBox[0] = std::min(m_navPatchBox[0], x0);
                m_navPatchBox[1] = std::min(m_navPatchBox[1], z0);
                m_navPatchBox[2] = std::max(m_navPatchBox[2], x1);
                m_navPatchBox[3] = std::max(m_navPatchBox[3], z1);
            }
            else
            {
                m_navPatch = true;
                m_navPatchBox[0] = x0;
                m_navPatchBox[1] = z0;
                m_navPatchBox[2] = x1;
                m_navPatchBox[3] = z1;
            }
            // While the whole floor is being read, some of this part was read already, on
            // the ground as it was: the part is read again when the reading is done.
            m_navPatchLate = m_navPatchLate || m_navReadingOn;
            m_navLookIn = 0.f;
        }
        if (!m_flowNeeded)
        {
            startFlows();
        }
    }
    if (m_navMesh)
    {
        watchNavigation(dt);
    }
    else
    {
        m_navFlowsWait = false;
    }
    if (m_flowNeeded && !m_navFlowsWait)
    {
        buildFlow();
        m_flowNeeded = false;
        m_flowRunning = false;
        m_flowCrowdOnly = false;
        m_mapDirty = true;
    }
    else if (m_flowRunning && stepFlow(kFlowSliceMs))
    {
        if (m_flowCrowdOnly)
        {
            m_crowdWayDirty = true;
        }
        else
        {
            m_mapDirty = true;
        }
        if (m_flow.after.empty())
        {
            m_flowRunning = false;
            m_flowCrowdOnly = false;
        }
        else
        {
            const int next = m_flow.after.front();
            m_flow.after.erase(m_flow.after.begin());
            startFlow(next);
        }
    }
    if (!m_started)
    {
        m_started = true;
        for (const SwarmSpawn& batch : m_initialSpawns)
        {
            spawn(batch);
        }
    }
    pollRounds();
    updateCrowd(dt);
    updateStatuses(dt);
    // The dead whose time has passed give their slots back.
    while (!m_freeing.empty() && m_freeing.front().when <= m_simTime)
    {
        m_free.push_back(m_freeing.front().slot);
        m_freeing.pop_front();
    }
    if (physics)
    {
        gatherMovers(*physics);
    }
    else
    {
        m_movers.clear();
    }
    m_time = std::min(m_time + std::max(0.f, dt), kStepDt * static_cast<float>(kMaxStepsPerFrame));
    m_walkClock += static_cast<double>(std::max(0.f, dt) * m_walkRate);
}

void Swarm::rebuildMesh()
{
    // A capsule standing on the origin: six sides, a ring at each end of its straight part
    // and one more on each cap.
    const float r = m_agentRadius;
    const float h = std::max(m_agentHeight, 2.f * r);
    const int sides = 6;
    const float lean = 0.70710678f;
    const float ringY[4] = {r - r * lean, r, h - r, h - r + r * lean};
    const float ringRadius[4] = {r * lean, r, r, r * lean};
    const float ringNormalY[4] = {-lean, 0.f, 0.f, lean};
    std::vector<Vertex> vertices;
    auto add = [&vertices](const vector3& position, const vector3& normal) {
        Vertex vertex;
        vertex.position = position;
        vertex.normal = normal;
        vertex.tangent = {1.f, 0.f, 0.f};
        vertices.push_back(vertex);
    };
    add({0.f, 0.f, 0.f}, {0.f, -1.f, 0.f});
    for (int ring = 0; ring < 4; ++ring)
    {
        const float flat = std::sqrt(1.f - ringNormalY[ring] * ringNormalY[ring]);
        for (int side = 0; side < sides; ++side)
        {
            const float angle = static_cast<float>(side) / static_cast<float>(sides) * 6.2831853f;
            const float c = std::cos(angle);
            const float s = std::sin(angle);
            add({c * ringRadius[ring], ringY[ring], s * ringRadius[ring]}, {c * flat, ringNormalY[ring], s * flat});
        }
    }
    add({0.f, h, 0.f}, {0.f, 1.f, 0.f});
    const std::uint32_t top = static_cast<std::uint32_t>(vertices.size() - 1);
    std::vector<std::uint32_t> indices;
    for (std::uint32_t side = 0; side < static_cast<std::uint32_t>(sides); ++side)
    {
        const std::uint32_t next = (side + 1) % static_cast<std::uint32_t>(sides);
        indices.insert(indices.end(), {0u, 1u + side, 1u + next});
        for (std::uint32_t ring = 0; ring < 3; ++ring)
        {
            const std::uint32_t a = 1u + ring * static_cast<std::uint32_t>(sides);
            const std::uint32_t b = a + static_cast<std::uint32_t>(sides);
            indices.insert(indices.end(), {a + side, b + side, a + next, a + next, b + side, b + next});
        }
        const std::uint32_t last = 1u + 3u * static_cast<std::uint32_t>(sides);
        indices.insert(indices.end(), {top, last + next, last + side});
    }
    m_mesh.setVertices(std::move(vertices));
    m_mesh.setIndices(std::move(indices));
    if (!m_meshMade)
    {
        m_mesh.addSubMesh({"", 0, m_mesh.indexCount()});
        m_meshMade = true;
    }
    m_meshDirty = false;
}

bool Swarm::ensureGpu(RenderSystem& renderSystem)
{
    GpuCompute* compute = renderSystem.compute();
    if (!compute)
    {
        if (!m_unsupportedLogged)
        {
            m_unsupportedLogged = true;
            logError("Swarm: this renderer does not compute on the GPU, so the swarm is not simulated");
        }
        return false;
    }
    // A block of cells for each way the map holds.
    const int cells = m_mapWidth * m_mapDepth * wayLevels();
    if (m_compute == compute && m_gpuCapacity == m_capacity && m_gpuCells == cells)
    {
        return true;
    }
    if (m_compute && m_gpuCapacity == m_capacity)
    {
        // Only the map changed its size.
        m_compute->destroyBuffer(m_mapBuffer);
        m_mapBuffer = m_compute->createBuffer(static_cast<std::size_t>(cells) * 16);
        m_gpuCells = cells;
        m_mapDirty = true;
        return m_mapBuffer != 0;
    }
    releaseGpu();
    const char* names[8] = {"swarm_clear", "swarm_grid", "swarm_step", "swarm_draw",
                            "swarm_spawn", "swarm_probe", "swarm_hit", "swarm_report"};
    for (int i = 0; i < 8; ++i)
    {
        m_programs[i] = compute->program(names[i]);
        if (m_programs[i] == 0)
        {
            if (!m_unsupportedLogged)
            {
                m_unsupportedLogged = true;
                logError("Swarm: the program %s is missing, so the swarm is not simulated", names[i]);
            }
            return false;
        }
    }
    const std::size_t capacity = static_cast<std::size_t>(m_capacity);
    m_tableSize = 1024;
    while (m_tableSize < capacity * 2)
    {
        m_tableSize *= 2;
    }
    m_compute = compute;
    m_agentBuffers[0] = compute->createBuffer(capacity * sizeof(SwarmAgent));
    m_agentBuffers[1] = compute->createBuffer(capacity * sizeof(SwarmAgent));
    m_heads = compute->createBuffer(static_cast<std::size_t>(m_tableSize) * 4);
    m_next = compute->createBuffer(capacity * 4);
    m_mapBuffer = compute->createBuffer(static_cast<std::size_t>(cells) * 16);
    m_moverBuffer = compute->createBuffer(static_cast<std::size_t>(kMaxMovers) * sizeof(Mover));
    m_newBuffer = compute->createBuffer(static_cast<std::size_t>(kMaxNewPerFrame) * sizeof(NewAgent));
    m_shapeBuffer = compute->createBuffer(static_cast<std::size_t>(kMaxShapes + kMaxZones + kMaxTargets) * sizeof(Shape));
    m_winnerBuffer = compute->createBuffer(static_cast<std::size_t>(kMaxShapes) * 4);
    m_countBuffer = compute->createBuffer(static_cast<std::size_t>(kHeldStart + kMaxHeldSide * kMaxHeldSide) * 4);
    m_recordBuffer = compute->createBuffer(static_cast<std::size_t>(kDeathRecords + kMaxEvents * 2) * 16);
    m_statusBuffer = compute->createBuffer((kStatusTable + capacity * kStatusSlot) * sizeof(float));
    if (m_statusBuffer != 0)
    {
        const std::vector<float> none(kStatusTable + capacity * kStatusSlot, 0.f);
        compute->writeBuffer(m_statusBuffer, 0, none.data(), none.size() * sizeof(float));
    }
    m_statusTypesDirty = true;
    if (!m_statusBuffer || !m_agentBuffers[0] || !m_agentBuffers[1] || !m_heads || !m_next || !m_mapBuffer || !m_moverBuffer ||
        !m_newBuffer || !m_shapeBuffer || !m_winnerBuffer || !m_countBuffer || !m_recordBuffer)
    {
        logError("Swarm: no GPU memory for %d agents", m_capacity);
        releaseGpu();
        return false;
    }
    m_current = 0;
    m_gpuCapacity = m_capacity;
    m_gpuCells = cells;
    m_mapDirty = true;
    return true;
}

void Swarm::releaseGpu()
{
    releaseRagdolls();
    if (m_compute)
    {
        const std::uint32_t buffers[] = {
            m_agentBuffers[0], m_agentBuffers[1], m_heads, m_next,         m_mapBuffer,   m_moverBuffer,
            m_instances,       m_newBuffer,       m_shapeBuffer, m_winnerBuffer, m_countBuffer, m_recordBuffer,
            m_indirectBuffer,  m_statusBuffer};
        for (std::uint32_t buffer : buffers)
        {
            if (buffer != 0)
            {
                m_compute->destroyBuffer(buffer);
            }
        }
    }
    m_compute = nullptr;
    m_agentBuffers[0] = m_agentBuffers[1] = 0;
    m_heads = m_next = m_mapBuffer = m_moverBuffer = m_instances = 0;
    m_newBuffer = m_shapeBuffer = m_winnerBuffer = m_countBuffer = m_recordBuffer = m_indirectBuffer = 0;
    m_statusBuffer = 0;
    m_lookAgentsTicket = m_lookStatusTicket = 0;
    m_lookAgentsHere = m_lookStatusHere = false;
    for (std::vector<vector3>& list : m_inStatus)
    {
        list.clear();
    }
    m_drawModels = m_drawWalks = m_drawDeaths = 0;
    m_drawWalkingLevels = m_drawStillLevels = m_drawStills = 0;
    m_levelCount = 0;
    m_drawnTicket = 0;
    m_rounds.clear();
    m_gpuCapacity = 0;
    m_gpuCells = 0;
    m_readTicket = 0;
}

void Swarm::releaseRagdolls()
{
    if (m_compute)
    {
        for (std::uint32_t buffer : {m_dollBuffer, m_dollRigBuffer, m_dollPoseBuffer, m_dollCounter, m_dollInstances, m_dollIndirect})
        {
            if (buffer != 0)
            {
                m_compute->destroyBuffer(buffer);
            }
        }
    }
    m_dollBuffer = m_dollRigBuffer = m_dollPoseBuffer = m_dollCounter = m_dollInstances = m_dollIndirect = 0;
    m_dollPrograms[0] = m_dollPrograms[1] = m_dollPrograms[2] = 0;
    m_gpuDolls = 0;
    m_dollPer = 0;
    m_dollModels = 0;
    m_dollPoseWords = 0;
    m_dollTicket = 0;
    m_dollDrawTickets[0] = m_dollDrawTickets[1] = 0;
    m_dollTablesDirty = true;
}

void Swarm::stepRagdolls(
    RenderSystem& renderSystem,
    const Material& material,
    const vector3& eye,
    bool posed,
    int walks,
    int walkStep,
    int steps)
{
    // Every model has to be one: an agent's model is its index, not a choice. And each has
    // its share of the dolls.
    const int models = static_cast<int>(m_posed.size());
    const int per = models > 0 ? m_ragdolls / models : 0;
    bool can = posed && per > 0;
    for (const Posed& one : m_posed)
    {
        can = can && one.rig && one.dollMesh && one.walkPoints.size() == static_cast<std::size_t>(walks) * kDollPoints * 4;
    }
    if (!can)
    {
        if (posed && m_ragdolls > 0 && per == 0 && !m_dollLogged)
        {
            m_dollLogged = true;
            logError("Swarm: %d rag dolls are not one for each of its %d models, so the dead play the death clip", m_ragdolls, models);
        }
        return;
    }
    GpuCompute& compute = *m_compute;
    if (m_dollPrograms[0] == 0 || m_dollPrograms[1] == 0 || m_dollPrograms[2] == 0)
    {
        m_dollPrograms[0] = compute.program("swarm_doll_start");
        m_dollPrograms[1] = compute.program("swarm_doll_step");
        m_dollPrograms[2] = compute.program("swarm_doll_draw");
        if (m_dollPrograms[0] == 0 || m_dollPrograms[1] == 0 || m_dollPrograms[2] == 0)
        {
            if (!m_dollLogged)
            {
                m_dollLogged = true;
                logError("Swarm: the rag doll programs are missing, so the dead play the death clip");
            }
            return;
        }
    }
    const int dolls = per * models;
    const std::size_t poseWords = static_cast<std::size_t>(models) * static_cast<std::size_t>(walks) * kDollPoints;
    const std::size_t runs = static_cast<std::size_t>(models) * kDollRuns;
    if (m_gpuDolls != dolls || m_dollModels != models || m_dollPoseWords != poseWords)
    {
        const std::uint32_t programs[3] = {m_dollPrograms[0], m_dollPrograms[1], m_dollPrograms[2]};
        releaseRagdolls();
        std::copy(programs, programs + 3, m_dollPrograms);
        // New dolls are free ones: an agent that had one of the old lies out its time unseen.
        m_dollBuffer = compute.createBuffer(static_cast<std::size_t>(dolls) * kRagdollWords * 16);
        m_dollRigBuffer = compute.createBuffer(static_cast<std::size_t>(models) * kDollRigWords * 16);
        m_dollPoseBuffer = compute.createBuffer(poseWords * 16);
        m_dollCounter = compute.createBuffer(std::max<std::size_t>(16, static_cast<std::size_t>(models) * 8));
        // A run of copies for each model, level of detail and piece, each as long as the
        // model has dolls (swarm_doll_draw.comp). Record 0 is never a copy.
        m_dollInstances = compute.createBuffer((1 + runs * static_cast<std::size_t>(per)) * sizeof(InstanceMatrices));
        m_dollIndirect = compute.createBuffer(runs * 20);
        if (!m_dollBuffer || !m_dollRigBuffer || !m_dollPoseBuffer || !m_dollCounter || !m_dollInstances || !m_dollIndirect)
        {
            releaseRagdolls();
            if (!m_dollLogged)
            {
                m_dollLogged = true;
                logError("Swarm: no GPU memory for %d rag dolls", m_ragdolls);
            }
            return;
        }
        m_gpuDolls = dolls;
        m_dollPer = per;
        m_dollModels = models;
        m_dollPoseWords = poseWords;
        m_dollTablesDirty = true;
    }
    if (m_dollTablesDirty)
    {
        std::vector<float> rigs(static_cast<std::size_t>(models) * kDollRigWords * 4, 0.f);
        std::vector<float> poses;
        poses.reserve(poseWords * 4);
        for (int m = 0; m < models; ++m)
        {
            const Posed& one = m_posed[static_cast<std::size_t>(m)];
            float* const rig = &rigs[static_cast<std::size_t>(m) * kDollRigWords * 4];
            float* row = rig;
            row[0] = one.rig->radius;
            row[1] = static_cast<float>(one.rig->sticks.size());
            row[2] = static_cast<float>(one.rig->spacers.size());
            row += 4;
            for (int spacer = 0; spacer < 2; ++spacer)
            {
                for (const SwarmRagdollRig::Stick& stick : spacer ? one.rig->spacers : one.rig->sticks)
                {
                    row[0] = static_cast<float>(stick.a);
                    row[1] = static_cast<float>(stick.b);
                    row[2] = stick.length;
                    row[3] = static_cast<float>(spacer);
                    row += 4;
                }
            }
            for (int p = 0; p < SwarmRagdollRig::kParticles; ++p)
            {
                row = rig + (kDollRigRest + p) * 4;
                row[0] = one.rig->rest[p].x;
                row[1] = one.rig->rest[p].y;
                row[2] = one.rig->rest[p].z;
            }
            float frames[18];
            swarmRagdollBindFrames(*one.rig, frames);
            for (int column = 0; column < 6; ++column)
            {
                std::copy(frames + column * 3, frames + column * 3 + 3, rig + (kDollRigFrames + column) * 4);
            }
            poses.insert(poses.end(), one.walkPoints.begin(), one.walkPoints.end());
        }
        compute.writeBuffer(m_dollRigBuffer, 0, rigs.data(), rigs.size() * sizeof(float));
        compute.writeBuffer(m_dollPoseBuffer, 0, poses.data(), poses.size() * sizeof(float));
        m_dollTablesDirty = false;
    }

    const vector3 low = boxMin();
    const vector3 high = boxMax();
    const Matrix4 viewProj = renderSystem.instanceViewProjection();
    const float bias = lodSettings().bias;
    DollParams params{};
    params.boxMin[0] = low.x;
    params.boxMin[1] = low.y;
    params.boxMin[2] = low.z;
    params.boxMin[3] = m_mapCell;
    params.boxMax[0] = high.x;
    params.boxMax[1] = high.y;
    params.boxMax[2] = high.z;
    params.sizes[0] = m_mapWidth;
    params.sizes[1] = m_mapDepth;
    params.sizes[2] = m_gpuDolls;
    params.sizes[3] = m_highWater;
    params.step[0] = kStepDt;
    params.step[1] = kGravity;
    params.step[2] = std::max(0.2f, m_stepHeight);
    params.step[3] = kDollKeep;
    params.draw[1] = m_modelScale;
    params.draw[2] = m_sizeVariation;
    params.draw[3] = m_modelYaw * 0.01745329252f;
    params.poses[0] = walks;
    params.poses[1] = walkStep;
    params.poses[2] = models;
    params.poses[3] = per;
    params.tune[0] = kDollFriction;
    params.tune[1] = kDollBounce;
    params.tune[2] = kDollSpin;
    params.tune[3] = kDollMaxSpin;
    std::memcpy(params.viewProj, viewProj.m, sizeof(params.viewProj));
    params.camera[0] = eye.x;
    params.camera[1] = eye.y;
    params.camera[2] = eye.z;
    params.camera[3] = m_drawDistance * bias;
    params.lod[0] = m_lodDistance * bias;

    // Those that have just died take a doll; then the dolls move, once for each step the
    // agents took.
    ComputeDispatch start;
    start.program = m_dollPrograms[0];
    start.buffers[0] = m_agentBuffers[m_current];
    start.buffers[1] = m_dollBuffer;
    start.buffers[2] = m_dollPoseBuffer;
    start.buffers[3] = m_dollCounter;
    start.params = &params;
    start.paramBytes = sizeof(params);
    start.groupsX = groupsFor(static_cast<std::uint32_t>(m_highWater));
    compute.dispatch(start);
    for (int i = 0; i < steps; ++i)
    {
        ComputeDispatch move;
        move.program = m_dollPrograms[1];
        move.buffers[0] = m_agentBuffers[m_current];
        move.buffers[1] = m_dollBuffer;
        move.buffers[2] = m_mapBuffer;
        move.buffers[3] = m_dollRigBuffer;
        move.buffers[4] = m_dollCounter;
        move.params = &params;
        move.paramBytes = sizeof(params);
        move.groupsX = groupsFor(static_cast<std::uint32_t>(m_gpuDolls));
        compute.dispatch(move);
    }

    // Drawn: where each run starts is known here; how many copies are in it the GPU counts,
    // from none, in the second word of its record.
    std::vector<std::uint32_t> records(runs * 5, 0u);
    for (int m = 0; m < models; ++m)
    {
        const Posed& one = m_posed[static_cast<std::size_t>(m)];
        for (int level = 0; level < kDollLevels; ++level)
        {
            for (int segment = 0; segment < kDollSegments; ++segment)
            {
                const std::size_t at = (static_cast<std::size_t>(m) * kDollLevels + level) * kDollSegments + segment;
                const std::uint32_t first = 1 + static_cast<std::uint32_t>(at) * static_cast<std::uint32_t>(per);
                records[at * 5] = one.dollCount[level][segment];
                records[at * 5 + 2] = one.dollOffset[level][segment];
                records[at * 5 + 4] = renderSystem.indirectFirstInstance(first);
            }
        }
    }
    compute.writeBuffer(m_dollIndirect, 0, records.data(), records.size() * sizeof(std::uint32_t));
    ComputeDispatch present;
    present.program = m_dollPrograms[2];
    present.buffers[0] = m_agentBuffers[m_current];
    present.buffers[1] = m_dollBuffer;
    present.buffers[2] = m_dollRigBuffer;
    present.buffers[3] = m_dollInstances;
    present.buffers[4] = m_dollIndirect;
    present.params = &params;
    present.paramBytes = sizeof(params);
    present.groupsX = groupsFor(static_cast<std::uint32_t>(m_gpuDolls));
    compute.dispatch(present);
    for (int m = 0; m < models; ++m)
    {
        const Posed& one = m_posed[static_cast<std::size_t>(m)];
        const Material& with = one.material ? *one.material : material;
        for (int level = 0; level < kDollLevels; ++level)
        {
            for (int segment = 0; segment < kDollSegments; ++segment)
            {
                if (one.dollCount[level][segment] == 0)
                {
                    continue;
                }
                const std::size_t at = (static_cast<std::size_t>(m) * kDollLevels + level) * kDollSegments + segment;
                InstancedMeshDraw run;
                run.instances = m_dollInstances;
                run.firstRecord = 1 + static_cast<std::uint32_t>(at) * static_cast<std::uint32_t>(per);
                run.count = static_cast<std::uint32_t>(per);
                run.indirect = m_dollIndirect;
                run.indirectOffset = at * 20;
                run.indexOffset = one.dollOffset[level][segment];
                run.indexCount = one.dollCount[level][segment];
                // The near ones, as the agents drawn whole do by default.
                run.castShadows = m_castShadows && level == 0;
                renderSystem.drawMeshInstances(*one.dollMesh, with, run);
            }
        }
    }
}

bool Swarm::requestRagdolls()
{
    if (!m_compute || m_dollBuffer == 0 || m_dollTicket != 0)
    {
        return false;
    }
    m_dollTicket = m_compute->requestReadback(m_dollBuffer, 0, static_cast<std::size_t>(m_gpuDolls) * kRagdollWords * 16);
    return m_dollTicket != 0;
}

bool Swarm::takeRagdolls(std::vector<float>& out)
{
    if (!m_compute || m_dollTicket == 0)
    {
        return false;
    }
    std::vector<float> dolls(static_cast<std::size_t>(m_gpuDolls) * kRagdollWords * 4);
    if (!m_compute->takeReadback(m_dollTicket, dolls.data(), dolls.size() * sizeof(float)))
    {
        return false;
    }
    m_dollTicket = 0;
    out.swap(dolls);
    return true;
}

bool Swarm::requestRagdollDraws()
{
    if (!m_compute || m_dollInstances == 0 || m_dollIndirect == 0 || m_dollDrawTickets[0] != 0 || m_dollDrawTickets[1] != 0)
    {
        return false;
    }
    const std::size_t runs = static_cast<std::size_t>(m_dollModels) * kDollRuns;
    m_dollDrawTickets[0] = m_compute->requestReadback(
        m_dollInstances, sizeof(InstanceMatrices), runs * static_cast<std::size_t>(m_dollPer) * sizeof(InstanceMatrices));
    m_dollDrawTickets[1] = m_compute->requestReadback(m_dollIndirect, 0, runs * 20);
    return m_dollDrawTickets[0] != 0 && m_dollDrawTickets[1] != 0;
}

bool Swarm::takeRagdollDraws(std::vector<float>& records, std::vector<std::uint32_t>& counts)
{
    if (!m_compute || m_dollDrawTickets[0] == 0 || m_dollDrawTickets[1] == 0)
    {
        return false;
    }
    const std::size_t runs = static_cast<std::size_t>(m_dollModels) * kDollRuns;
    // The runs first: they were asked for last, so when they are here both are.
    std::vector<std::uint32_t> words(runs * 5);
    if (!m_compute->takeReadback(m_dollDrawTickets[1], words.data(), words.size() * sizeof(std::uint32_t)))
    {
        return false;
    }
    std::vector<InstanceMatrices> copies(runs * static_cast<std::size_t>(m_dollPer));
    if (!m_compute->takeReadback(m_dollDrawTickets[0], copies.data(), copies.size() * sizeof(InstanceMatrices)))
    {
        // Lost with its buffer: nothing to give.
        m_dollDrawTickets[0] = m_dollDrawTickets[1] = 0;
        return false;
    }
    m_dollDrawTickets[0] = m_dollDrawTickets[1] = 0;
    records.resize(copies.size() * 16);
    for (std::size_t i = 0; i < copies.size(); ++i)
    {
        std::copy(copies[i].world, copies[i].world + 16, &records[i * 16]);
    }
    counts.resize(runs);
    for (std::size_t i = 0; i < runs; ++i)
    {
        counts[i] = words[i * 5 + 1];
    }
    return true;
}

bool Swarm::requestAgents()
{
    if (!m_compute || m_readTicket != 0)
    {
        return false;
    }
    m_readTicket = m_compute->requestReadback(
        m_agentBuffers[m_current], 0, static_cast<std::size_t>(m_gpuCapacity) * sizeof(SwarmAgent));
    return m_readTicket != 0;
}

bool Swarm::takeAgents(std::vector<SwarmAgent>& out)
{
    if (!m_compute || m_readTicket == 0)
    {
        return false;
    }
    std::vector<SwarmAgent> agents(static_cast<std::size_t>(m_gpuCapacity));
    if (!m_compute->takeReadback(m_readTicket, agents.data(), agents.size() * sizeof(SwarmAgent)))
    {
        return false;
    }
    m_readTicket = 0;
    out.swap(agents);
    return true;
}

void Swarm::submit(
    RenderSystem& renderSystem,
    const Material& material,
    const Mesh* model,
    const vector3& eye,
    const std::vector<SwarmModel>& more)
{
    // Nothing before the first update: the editor shows no agents.
    if (!m_started || m_mapWidth <= 0 || !ensureGpu(renderSystem))
    {
        return;
    }
    GpuCompute& compute = *m_compute;
    if (m_heldSide != heldSideWanted())
    {
        m_heldSide = heldSideWanted();
        m_heldUp.clear();
        m_crowd.clear();
        m_crowdUsed.clear();
        m_statusTypesDirty = true;
    }
    const std::size_t mapFloats = static_cast<std::size_t>(m_gpuCells) * 4;
    if (m_mapDirty && m_map.size() <= mapFloats)
    {
        compute.writeBuffer(m_mapBuffer, 0, m_map.data(), m_map.size() * sizeof(float));
        m_mapDirty = false;
        m_crowdWayDirty = false;
    }
    else if (m_crowdWayDirty && m_map.size() == mapFloats && wayLevels() == 3)
    {
        // Only the second and third blocks of the three.
        const std::size_t block = mapFloats / 3;
        compute.writeBuffer(m_mapBuffer, block * sizeof(float), m_map.data() + block, 2 * block * sizeof(float));
        m_crowdWayDirty = false;
    }
    if (m_statusTypesDirty)
    {
        // What each state does, for swarm_step.comp: the share of the speed, the damage.
        float table[kStatusTable] = {};
        int tint = 0;
        for (std::size_t t = 0; t < static_cast<std::size_t>(kMaxStatusTypes); ++t)
        {
            const bool there = t < m_statusTypes.size();
            table[t * kStatusRow] = there ? m_statusTypes[t].speed : 1.f;
            table[t * kStatusRow + 1] = there ? m_statusTypes[t].damage : 0.f;
            table[t * kStatusRow + 2] = there ? m_statusTypes[t].spread : 0.f;
            table[t * kStatusRow + 3] = there ? m_statusTypes[t].spreadSeconds : 0.f;
            // The tints are numbered from 1 in the order of the states that have one.
            table[t * kStatusRow + 4] = there && m_statusTypes[t].tintAmount > 0.f ? static_cast<float>(++tint) : 0.f;
            table[t * kStatusRow + 5] = there ? m_statusTypes[t].attack : 1.f;
        }
        table[kStatusGlobals] = m_attackSeconds;
        table[kStatusGlobals + 1] = m_attackStrike;
        table[kStatusGlobals + 2] = m_patience;
        table[kStatusGlobals + 3] = kCalmSeconds;
        table[kStatusGlobals + 4] = kJamShare;
        table[kStatusGlobals + 5] = static_cast<float>(m_heldSide);
        compute.writeBuffer(m_statusBuffer, 0, table, sizeof(table));
        m_statusTypesDirty = false;
    }
    if (m_clearNeeded)
    {
        const std::vector<SwarmAgent> none(static_cast<std::size_t>(m_gpuCapacity));
        compute.writeBuffer(m_agentBuffers[m_current], 0, none.data(), none.size() * sizeof(SwarmAgent));
        const std::vector<float> calm(static_cast<std::size_t>(m_gpuCapacity) * kStatusSlot, 0.f);
        compute.writeBuffer(m_statusBuffer, kStatusTable * sizeof(float), calm.data(), calm.size() * sizeof(float));
        m_clearNeeded = false;
    }
    if (m_highWater <= 0)
    {
        m_time = 0.f;
        return;
    }
    if (!m_movers.empty())
    {
        compute.writeBuffer(m_moverBuffer, 0, m_movers.data(), m_movers.size() * sizeof(Mover));
    }
    if (m_meshDirty)
    {
        rebuildMesh();
    }

    const vector3 low = boxMin();
    const vector3 high = boxMax();
    const Matrix4 viewProj = renderSystem.instanceViewProjection();
    Params params{};
    std::memcpy(params.viewProj, viewProj.m, sizeof(params.viewProj));
    params.boxMin[0] = low.x;
    params.boxMin[1] = low.y;
    params.boxMin[2] = low.z;
    params.boxMin[3] = m_mapCell;
    params.boxMax[0] = high.x;
    params.boxMax[1] = high.y;
    params.boxMax[2] = high.z;
    params.boxMax[3] = std::max(m_maxRadius, m_agentRadius) * 2.f;
    params.sizes[0] = m_mapWidth;
    params.sizes[1] = m_mapDepth;
    params.sizes[2] = static_cast<std::int32_t>(m_tableSize - 1);
    params.sizes[3] = m_highWater;
    params.step[0] = kStepDt;
    params.step[1] = kGravity;
    params.step[2] = m_stepHeight;
    params.step[3] = m_climbSpeed;
    params.tune[0] = m_acceleration;
    params.tune[1] = kTurnRate;
    params.tune[2] = static_cast<float>(m_movers.size());
    params.tune[3] = kContactStiffness;
    params.game[0] = m_corpseSeconds;
    params.game[3] = static_cast<float>(kDensitySide);
    // The targets of the last round, which the shapes' buffer still holds, for a step.
    params.camera[3] = static_cast<float>(m_gpuTargets);

    if (!m_pendingAgents.empty())
    {
        // The new ones, to the slots they were given: one write and one pass. More than a
        // frame takes wait for the next.
        const std::size_t count = std::min(m_pendingAgents.size(), static_cast<std::size_t>(kMaxNewPerFrame));
        compute.writeBuffer(m_newBuffer, 0, m_pendingAgents.data(), count * sizeof(NewAgent));
        Params spawnParams = params;
        spawnParams.sizes[3] = static_cast<std::int32_t>(count);
        ComputeDispatch spawn;
        spawn.program = m_programs[4];
        spawn.buffers[0] = m_newBuffer;
        spawn.buffers[1] = m_agentBuffers[m_current];
        spawn.buffers[2] = m_statusBuffer;
        spawn.params = &spawnParams;
        spawn.paramBytes = sizeof(spawnParams);
        spawn.groupsX = groupsFor(static_cast<std::uint32_t>(count));
        compute.dispatch(spawn);
        m_pendingAgents.erase(m_pendingAgents.begin(), m_pendingAgents.begin() + static_cast<std::ptrdiff_t>(count));
    }

    const std::uint32_t agentGroups = groupsFor(static_cast<std::uint32_t>(m_highWater));
    int steps = 0;
    while (m_time >= kStepDt && steps < kMaxStepsPerFrame)
    {
        m_time -= kStepDt;
        ++steps;
        ComputeDispatch clear;
        clear.program = m_programs[0];
        clear.buffers[2] = m_heads;
        clear.params = &params;
        clear.paramBytes = sizeof(params);
        clear.groupsX = groupsFor(m_tableSize);
        compute.dispatch(clear);

        ComputeDispatch grid;
        grid.program = m_programs[1];
        grid.buffers[0] = m_agentBuffers[m_current];
        grid.buffers[2] = m_heads;
        grid.buffers[3] = m_next;
        grid.params = &params;
        grid.paramBytes = sizeof(params);
        grid.groupsX = agentGroups;
        compute.dispatch(grid);

        ComputeDispatch step;
        step.program = m_programs[2];
        step.buffers[0] = m_agentBuffers[m_current];
        step.buffers[1] = m_agentBuffers[1 - m_current];
        step.buffers[2] = m_heads;
        step.buffers[3] = m_next;
        step.buffers[4] = m_mapBuffer;
        step.buffers[5] = m_moverBuffer;
        step.buffers[6] = m_statusBuffer;
        step.buffers[7] = m_shapeBuffer;
        step.params = &params;
        step.paramBytes = sizeof(params);
        step.groupsX = agentGroups;
        compute.dispatch(step);
        m_current = 1 - m_current;
        m_simTime += static_cast<double>(kStepDt);
    }
    // A frame that simulated is a round of the game.
    if (steps > 0 && static_cast<int>(m_rounds.size()) < kMaxRoundsInFlight)
    {
        queueRound(&params, sizeof(params), agentGroups);
    }

    // What they are drawn as: the models in their poses, or a capsule in none.
    const bool posed = bakePoses(model, material, more);
    const int models = posed ? static_cast<int>(m_posed.size()) : 1;
    const int walks = posed ? m_walkCount : 1;
    const int deaths = posed && m_deathCount > 0 ? m_deathCount : 1;
    // The poses of an attack, when attacks take time and there is a clip for them.
    const int strikes = posed && m_attackCount > 0 && m_attackSeconds > 0.f ? m_attackCount : 0;
    // The clock turns the pose of each walk bin.
    const int walkStep = posed
        ? static_cast<int>(std::fmod(m_walkClock / static_cast<double>(m_walkSeconds), 1.0) * static_cast<double>(walks)) % walks
        : 0;
    stepRagdolls(renderSystem, material, eye, posed, walks, walkStep, steps);
    // The levels of detail: what changes with the distance, and where.
    float ends[kMaxLevels - 1];
    m_levelCount = buildLevels(posed, m_levels, ends);
    const int stills = std::max(1, std::min(m_farPoses, walks));
    int walkingLevels = 0;
    std::int32_t walkingMask = 0;
    for (int level = 0; level < m_levelCount; ++level)
    {
        if (m_levels[level].walking)
        {
            ++walkingLevels;
            walkingMask |= 1 << level;
        }
    }
    // The states that tint, in their order: a set of the models for each, after the plain.
    std::vector<const SwarmStatusType*> tints;
    for (const SwarmStatusType& type : m_statusTypes)
    {
        if (type.tintAmount > 0.f)
        {
            tints.push_back(&type);
        }
    }
    const int groups = 1 + static_cast<int>(tints.size());
    const int drawnModels = models * groups;
    m_drawStrikes = strikes;
    if (!ensureDrawBuffers(models, groups, walks, deaths + strikes, walkingLevels, m_levelCount - walkingLevels, stills))
    {
        return;
    }
    // Agent i is drawn as model i mod models, so a model has its share of them and no more.
    const std::uint32_t share =
        (static_cast<std::uint32_t>(m_gpuCapacity) + static_cast<std::uint32_t>(models) - 1) / static_cast<std::uint32_t>(models);
    const std::uint32_t small = (share + static_cast<std::uint32_t>(walks) - 1) / static_cast<std::uint32_t>(walks);
    const std::uint32_t stillRoom = (share + static_cast<std::uint32_t>(stills) - 1) / static_cast<std::uint32_t>(stills);
    // The bins of each level of a model, one after the other (swarm_draw.comp): a level
    // that walks has a bin for each pose, one that does not a bin for each still pose and
    // one for the dead. The last bin of a level holds everyone.
    struct LevelRuns
    {
        std::uint32_t bins = 0;
        std::uint32_t room = 0;
        std::uint32_t firstBin = 0;
        std::uint32_t firstRecord = 0;
    };
    LevelRuns runsOf[kMaxLevels];
    std::uint32_t modelBins = 0;
    std::uint32_t modelRecords = 0;
    for (int level = 0; level < m_levelCount; ++level)
    {
        LevelRuns& runs = runsOf[level];
        runs.bins = static_cast<std::uint32_t>(m_levels[level].walking ? walks + strikes + deaths : stills + 1);
        runs.room = m_levels[level].walking ? small : stillRoom;
        runs.firstBin = modelBins;
        runs.firstRecord = modelRecords;
        modelBins += runs.bins;
        modelRecords += (runs.bins - 1) * runs.room + share;
    }
    params.camera[0] = eye.x;
    params.camera[1] = eye.y;
    params.camera[2] = eye.z;
    params.draw[0] = m_drawDistance * lodSettings().bias;
    params.draw[1] = posed ? m_modelScale : 1.f;
    params.draw[2] = m_sizeVariation;
    params.draw[3] = posed ? m_modelYaw * 0.01745329252f : 0.f;
    params.bins[0] = walks;
    params.bins[1] = deaths;
    params.bins[2] = static_cast<std::int32_t>(small);
    params.bins[3] = posed && m_deathCount > 0 ? 0 : 1;
    params.anim[0] = m_deathSeconds;
    params.anim[1] = static_cast<float>(share);
    params.anim[2] = static_cast<float>(models);
    params.anim[3] = static_cast<float>(groups);
    params.levels[0] = ends[0];
    params.levels[1] = ends[1];
    params.levels[2] = ends[2];
    params.levels[3] = static_cast<float>(strikes);
    params.detail[0] = walkingMask;
    params.detail[1] = stills;
    params.detail[2] = static_cast<std::int32_t>(stillRoom);
    params.detail[3] = m_levelCount;

    // Whole: the mesh as it was made. Coarse: its coarse triangles, when every part has them.
    struct MeshRuns
    {
        std::uint32_t offset[2];
        std::uint32_t count[2];
    };
    const auto meshRunsOf = [](const Mesh& mesh) {
        MeshRuns runs{{0, 0}, {mesh.indexCount(), mesh.indexCount()}};
        bool coarse = mesh.coarseIndexCount() >= 12 && !mesh.subMeshes().empty();
        for (const SubMesh& part : mesh.subMeshes())
        {
            MeshLodDraw far[2];
            coarse = coarse && mesh.lodDraws(part.indexOffset, part.indexCount, 0.f, true, far) == 1 &&
                     far[0].indexOffset >= mesh.indexCount();
        }
        if (coarse)
        {
            runs.offset[1] = mesh.indexCount();
            runs.count[1] = mesh.coarseIndexCount();
        }
        return runs;
    };
    std::vector<MeshRuns> meshRuns(static_cast<std::size_t>(models));
    for (int m = 0; m < models; ++m)
    {
        meshRuns[static_cast<std::size_t>(m)] = meshRunsOf(posed ? *m_posed[static_cast<std::size_t>(m)].mesh : m_mesh);
    }

    // The bins: where each run starts is known here; how many are in it the GPU counts,
    // from none, in the second word of its record.
    const std::size_t runCount = static_cast<std::size_t>(drawnModels) * modelBins;
    std::vector<std::uint32_t> records(runCount * 5, 0u);
    std::vector<std::uint32_t> firsts(runCount, 0u);
    for (int m = 0; m < drawnModels; ++m)
    {
        const MeshRuns& indices = meshRuns[static_cast<std::size_t>(m % models)];
        for (int level = 0; level < m_levelCount; ++level)
        {
            const LevelRuns& runs = runsOf[level];
            const int detail = m_levels[level].whole ? 0 : 1;
            for (std::uint32_t bin = 0; bin < runs.bins; ++bin)
            {
                const std::size_t at = static_cast<std::size_t>(m) * modelBins + runs.firstBin + bin;
                const std::uint32_t first = 1 + static_cast<std::uint32_t>(m) * modelRecords + runs.firstRecord + bin * runs.room;
                firsts[at] = first;
                records[at * 5] = indices.count[detail];
                records[at * 5 + 2] = indices.offset[detail];
                records[at * 5 + 4] = renderSystem.indirectFirstInstance(first);
            }
        }
    }
    compute.writeBuffer(m_indirectBuffer, 0, records.data(), records.size() * sizeof(std::uint32_t));

    ComputeDispatch present;
    present.program = m_programs[3];
    present.buffers[0] = m_agentBuffers[m_current];
    present.buffers[1] = m_instances;
    present.buffers[2] = m_indirectBuffer;
    present.buffers[3] = m_statusBuffer;
    present.params = &params;
    present.paramBytes = sizeof(params);
    present.groupsX = agentGroups;
    compute.dispatch(present);

    // A walk bin's pose turns with the clock (walkStep); a death bin is always the same
    // step, and so is a still one.
    for (int m = 0; m < drawnModels; ++m)
    {
        const Posed* one = posed ? &m_posed[static_cast<std::size_t>(m % models)] : nullptr;
        const Mesh& mesh = one ? *one->mesh : m_mesh;
        const Material& plain = one && one->material ? *one->material : material;
        // A set of the models after the first is a tint's: drawn with a copy of the model's
        // material, its colour moved towards the tint. The copy is kept, so the renderer
        // meets the same material every frame.
        const int group = m / models;
        const Material* shown = &plain;
        if (group > 0)
        {
            const SwarmStatusType& tint = *tints[static_cast<std::size_t>(group - 1)];
            TintedMaterial* kept = nullptr;
            for (TintedMaterial& have : m_tinted)
            {
                kept = have.source == &plain && have.group == group ? &have : kept;
            }
            if (!kept)
            {
                m_tinted.push_back({&plain, group, std::make_unique<Material>(plain)});
                kept = &m_tinted.back();
            }
            const vector3 base = plain.albedoColor();
            kept->material->setAlbedoColor(base + (tint.tint - base) * tint.tintAmount);
            shown = kept->material.get();
        }
        const Material& with = *shown;
        const MeshRuns& indices = meshRuns[static_cast<std::size_t>(m % models)];
        for (int level = 0; level < m_levelCount; ++level)
        {
            const LevelRuns& runs = runsOf[level];
            const Level& what = m_levels[level];
            const int detail = what.whole ? 0 : 1;
            for (std::uint32_t bin = 0; bin < runs.bins; ++bin)
            {
                const std::size_t at = static_cast<std::size_t>(m) * modelBins + runs.firstBin + bin;
                InstancedMeshDraw run;
                run.instances = m_instances;
                run.firstRecord = firsts[at];
                run.count = bin + 1 == runs.bins ? share : runs.room;
                run.indirect = m_indirectBuffer;
                run.indirectOffset = at * 20;
                run.indexOffset = indices.offset[detail];
                run.indexCount = indices.count[detail];
                run.castShadows = what.shadowed;
                if (one)
                {
                    const std::vector<Matrix4>* pose = nullptr;
                    const int step = static_cast<int>(bin);
                    if (what.walking)
                    {
                        pose = step < walks
                            ? &one->walkPoses[static_cast<std::size_t>((walkStep + step) % walks)]
                            : (step < walks + strikes
                                   ? &one->attackPoses[static_cast<std::size_t>(step - walks)]
                                   : (one->deathPoses.empty() ? &one->walkPoses[0] : &one->deathPoses[static_cast<std::size_t>(step - walks - strikes)]));
                    }
                    else if (step < stills)
                    {
                        // The still poses are spread over the walk.
                        pose = &one->walkPoses[static_cast<std::size_t>(step * walks / stills)];
                    }
                    else
                    {
                        // The dead: as the death clip leaves them.
                        pose = one->deathPoses.empty() ? &one->walkPoses[0] : &one->deathPoses.back();
                    }
                    run.skinPalette = pose->data();
                    run.skinCount = static_cast<std::uint32_t>(pose->size());
                }
                renderSystem.drawMeshInstances(mesh, with, run);
            }
        }
    }
}

void Swarm::queueRound(const void* paramBlock, std::size_t paramBytes, std::uint32_t agentGroups)
{
    GpuCompute& compute = *m_compute;
    Params params;
    std::memcpy(&params, paramBlock, std::min(paramBytes, sizeof(params)));

    // The shapes of this round: the queries, then as many of the waiting one-shots as fit.
    std::vector<Shape> shapes(static_cast<std::size_t>(kMaxShapes + kMaxZones + kMaxTargets), Shape{});
    Round round;
    round.generation = m_generation;
    int used = 0;
    bool probes = false;
    for (int q = 0; q < kMaxQueries; ++q)
    {
        const Query& query = m_queries[q];
        if (!query.used)
        {
            continue;
        }
        shapes[static_cast<std::size_t>(used)] = {
            {query.center.x, query.center.y, query.center.z, query.radius},
            {query.center.x, query.center.y, query.center.z, 0.f},
            {0.f, kShapeProbe, 0.f, 0.f}};
        round.slots.push_back(q);
        round.tags.push_back(0);
        probes = true;
        ++used;
    }
    const auto addZone = [&](const StatusZone& zone) {
        if (!zone.used || zone.type < 0 || zone.type >= static_cast<int>(m_statusTypes.size()) || used >= kMaxShapes - 8)
        {
            return;
        }
        shapes[static_cast<std::size_t>(used)] = {
            {zone.a.x, zone.a.y, zone.a.z, zone.radius},
            {zone.b.x, zone.b.y, zone.b.z, 0.f},
            {static_cast<float>(zone.type), kShapeStatus, m_statusTypes[static_cast<std::size_t>(zone.type)].linger, 0.f}};
        round.slots.push_back(-1);
        round.tags.push_back(0);
        ++used;
    };
    for (const StatusZone& zone : m_statusZones)
    {
        addZone(zone);
    }
    for (const StatusZone& zone : m_sceneZones)
    {
        addZone(zone);
    }
    while (!m_oneShots.empty() && used < kMaxShapes)
    {
        const OneShot& shot = m_oneShots.front();
        shapes[static_cast<std::size_t>(used)] = shot.shape;
        round.slots.push_back(shot.shot ? kShotBase : -1);
        round.tags.push_back(shot.tag);
        probes = probes || shot.shot;
        m_oneShots.pop_front();
        ++used;
    }
    int zones = 0;
    for (int z = 0; z < kMaxZones; ++z)
    {
        const Zone& zone = m_zones[z];
        if (!zone.used)
        {
            continue;
        }
        shapes[static_cast<std::size_t>(kMaxShapes + zones)] = {
            {zone.low.x, zone.low.y, zone.low.z, 0.f}, {zone.high.x, zone.high.y, zone.high.z, 0.f}, {0.f, 3.f, 0.f, 0.f}};
        round.zones.push_back(z);
        ++zones;
    }
    // What the agents attack, after the zones: each a capsule as wide as the thing and the
    // reach of an attack.
    int targets = 0;
    for (int t = 0; t < kMaxTargets && m_agentDamage > 0.f; ++t)
    {
        const Target& target = m_targets[t];
        if (!target.used)
        {
            continue;
        }
        shapes[static_cast<std::size_t>(kMaxShapes + kMaxZones + targets)] = {
            {target.a.x, target.a.y, target.a.z, target.radius + m_attackReach},
            {target.b.x, target.b.y, target.b.z, 0.f},
            {0.f, kShapeCapsule, 0.f, 0.f}};
        round.targets.push_back(t);
        ++targets;
    }
    // The seconds of the game since the round before: what the damage of this one is for.
    round.seconds = static_cast<float>(std::clamp(m_simTime - m_lastRoundSim, 0.0, 0.5));
    round.attackSeconds = m_attackSeconds;
    m_gpuTargets = targets;
    m_lastRoundSim = m_simTime;
    params.game[1] = static_cast<float>(used);
    params.game[2] = static_cast<float>(zones);
    params.camera[3] = static_cast<float>(targets);

    round.counts.assign(static_cast<std::size_t>(kHeldStart + m_heldSide * m_heldSide), 0u);
    round.records.assign(static_cast<std::size_t>(kDeathRecords + kMaxEvents * 2) * 4, 0.f);
    compute.writeBuffer(m_shapeBuffer, 0, shapes.data(), shapes.size() * sizeof(Shape));
    // Nobody has won a probe, nothing is counted, no probe has found anyone.
    const std::vector<std::uint32_t> nobody(static_cast<std::size_t>(kMaxShapes), 0xFFFFFFFFu);
    compute.writeBuffer(m_winnerBuffer, 0, nobody.data(), nobody.size() * 4);
    compute.writeBuffer(m_countBuffer, 0, round.counts.data(), round.counts.size() * 4);
    compute.writeBuffer(m_recordBuffer, 0, round.records.data(), static_cast<std::size_t>(kDeathRecords) * 16);

    if (probes)
    {
        ComputeDispatch probe;
        probe.program = m_programs[5];
        probe.buffers[0] = m_agentBuffers[m_current];
        probe.buffers[1] = m_shapeBuffer;
        probe.buffers[2] = m_winnerBuffer;
        probe.params = &params;
        probe.paramBytes = sizeof(params);
        probe.groupsX = agentGroups;
        compute.dispatch(probe);
    }
    ComputeDispatch hit;
    hit.program = m_programs[6];
    hit.buffers[0] = m_agentBuffers[m_current];
    hit.buffers[1] = m_shapeBuffer;
    hit.buffers[2] = m_winnerBuffer;
    hit.buffers[3] = m_countBuffer;
    hit.buffers[4] = m_recordBuffer;
    hit.buffers[5] = m_statusBuffer;
    hit.params = &params;
    hit.paramBytes = sizeof(params);
    hit.groupsX = agentGroups;
    compute.dispatch(hit);

    ComputeDispatch report;
    report.program = m_programs[7];
    report.buffers[0] = m_agentBuffers[m_current];
    report.buffers[1] = m_shapeBuffer;
    report.buffers[2] = m_countBuffer;
    report.buffers[3] = m_statusBuffer;
    report.params = &params;
    report.paramBytes = sizeof(params);
    report.groupsX = agentGroups;
    compute.dispatch(report);

    round.countsTicket = compute.requestReadback(m_countBuffer, 0, round.counts.size() * 4);
    round.recordsTicket = compute.requestReadback(m_recordBuffer, 0, round.records.size() * sizeof(float));
    if (round.countsTicket == 0 || round.recordsTicket == 0)
    {
        return;
    }
    m_rounds.push_back(std::move(round));
}

SwarmSpawner::SwarmSpawner() : NodeObject(NodeObjectKind::SwarmSpawner) {}

void SwarmSpawner::setHalfSize(const vector3& halfSize)
{
    m_halfSize = {std::max(0.f, halfSize.x), std::max(0.f, halfSize.y), std::max(0.f, halfSize.z)};
}

void SwarmSpawner::restart()
{
    m_spawned = 0;
    m_owed = 0.f;
}

void SwarmSpawner::update(float dt, const Matrix4& world, Swarm& swarm)
{
    if (!m_active || m_rate <= 0.f || !swarm.started() || (m_limit > 0 && m_spawned >= m_limit))
    {
        return;
    }
    // What a frame did not fit is not owed for ever: a second's worth at most.
    m_owed = std::min(m_owed + m_rate * std::max(0.f, dt), std::max(1.f, m_rate));
    int count = static_cast<int>(m_owed);
    if (m_limit > 0)
    {
        count = std::min(count, m_limit - m_spawned);
    }
    if (count <= 0)
    {
        return;
    }
    SwarmSpawn batch;
    batch.center = {world.m[12], world.m[13], world.m[14]};
    batch.halfSize = m_halfSize;
    batch.count = count;
    const int made = swarm.spawn(batch);
    m_spawned += made;
    m_owed -= static_cast<float>(count);
}

} // namespace mh
