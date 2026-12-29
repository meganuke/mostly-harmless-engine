#include "MostlyHarmless/ParticleEmitter.h"

#include "MostlyHarmless/Collider.h"
#include "MostlyHarmless/Frustum.h"
#include "MostlyHarmless/GameObject.h"
#include "MostlyHarmless/Log.h"
#include "MostlyHarmless/Material.h"
#include "MostlyHarmless/Matrix4.h"
#include "MostlyHarmless/Mesh.h"
#include "MostlyHarmless/Node.h"
#include "MostlyHarmless/PhysicsWorld.h"
#include "MostlyHarmless/Scene.h"
#include "MostlyHarmless/Types.h"

#include "stb_perlin.h"

#include <algorithm>
#include <atomic>
#include <cctype>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <vector>

namespace mh
{
namespace
{
constexpr float kPi = 3.14159265358979323846f;
constexpr float kEpsilon = 1.0e-6f;

vector3 orthonormalPerpendicular(const vector3& axis)
{
    const vector3 a = axis.normalized();
    vector3 helper = (std::fabs(a.y) < 0.9f) ? vector3{0.f, 1.f, 0.f} : vector3{1.f, 0.f, 0.f};
    vector3 tangent = cross(a, helper);
    if (tangent.lengthSquared() < kEpsilon)
    {
        helper = {0.f, 0.f, 1.f};
        tangent = cross(a, helper);
    }
    return tangent.normalized();
}

constexpr int kMaxSubEmitterDepth = 2;

template <typename Fn>
void eachEmitter(Node& node, Fn&& fn)
{
    for (const auto& object : node.objects())
    {
        if (ParticleEmitter* emitter = object ? object->asParticleEmitter() : nullptr)
        {
            fn(*emitter);
        }
    }
    for (const auto& child : node.children())
    {
        if (child)
        {
            eachEmitter(*child, fn);
        }
    }
}

bool emittersIdle(Node& node)
{
    bool any = false;
    bool busy = false;
    eachEmitter(node, [&](ParticleEmitter& emitter) {
        any = true;
        if (emitter.busy())
        {
            busy = true;
        }
    });
    return any && !busy;
}

// Every node of a prefab's pool is out and the pool makes no more: what Scene::acquire
// says by giving none, as it does of a prefab it cannot make.
bool poolFull(const Scene& scene, const std::string& prefabId)
{
    const int limit = scene.poolLimit(prefabId);
    return limit > 0 && scene.poolLive(prefabId) + scene.poolFree(prefabId) >= limit;
}

// Distortion stems pick the blend themselves. The shading dropdown must not
// send them down the opaque forward path.
struct ParticleSubmit
{
    bool forward = false;
    TransparentBlend blend = TransparentBlend::Alpha;
};

ParticleSubmit particleSubmit(const std::string& shader, ParticleShading shading)
{
    ParticleSubmit submit;
    if (shader == "particle_distortion")
    {
        return submit;
    }
    if (shader == "particle_distortion_additive")
    {
        submit.blend = TransparentBlend::Additive;
        return submit;
    }
    if (shading == ParticleShading::Multiply)
    {
        submit.blend = TransparentBlend::Multiply;
        return submit;
    }
    if (shading == ParticleShading::Opaque)
    {
        submit.forward = true;
        return submit;
    }
    if (shading == ParticleShading::Subtract)
    {
        // Only the particle shader has the pipeline; another one blends as alpha.
        submit.blend = (shader.empty() || shader == "particle") ? TransparentBlend::Subtract : TransparentBlend::Alpha;
        return submit;
    }
    submit.blend = (shading == ParticleShading::Additive) ? TransparentBlend::Additive
                                                          : TransparentBlend::Alpha;
    return submit;
}

// Distortion stems keep their own shader. Multiply replaces the draw shader so
// the fragment is a darken factor instead of a premultiplied color.
std::string particleDrawShader(const std::string& shader, ParticleShading shading)
{
    if (shading == ParticleShading::Multiply && shader != "particle_distortion" &&
        shader != "particle_distortion_additive")
    {
        return "particle_multiply";
    }
    return shader;
}

vector3 transformPoint(const Matrix4& m, const vector3& p)
{
    return {
        m.m[0] * p.x + m.m[4] * p.y + m.m[8] * p.z + m.m[12],
        m.m[1] * p.x + m.m[5] * p.y + m.m[9] * p.z + m.m[13],
        m.m[2] * p.x + m.m[6] * p.y + m.m[10] * p.z + m.m[14]};
}

vector3 transformVector(const Matrix4& m, const vector3& v)
{
    return {
        m.m[0] * v.x + m.m[4] * v.y + m.m[8] * v.z,
        m.m[1] * v.x + m.m[5] * v.y + m.m[9] * v.z,
        m.m[2] * v.x + m.m[6] * v.y + m.m[10] * v.z};
}

// OpenGL RH view-space Z (column-major). In front of camera: negative; farther = more negative.
float viewSpaceZ(const Matrix4& view, const vector3& worldPos)
{
    return view.m[2] * worldPos.x + view.m[6] * worldPos.y + view.m[10] * worldPos.z + view.m[14];
}

float perlinOctave(const vector3& p, int octaves)
{
    const int count = std::max(1, std::min(octaves, 3));
    float sum = 0.f;
    float amplitude = 1.f;
    float frequency = 1.f;
    float norm = 0.f;
    for (int octave = 0; octave < count; ++octave)
    {
        sum += stb_perlin_noise3(
                   p.x * frequency, p.y * frequency, p.z * frequency, 0, 0, 0) *
               amplitude;
        norm += amplitude;
        amplitude *= 0.5f;
        frequency *= 2.f;
    }
    return norm > 0.f ? sum / norm : 0.f;
}

vector3 noiseVector(const vector3& p, int octaves, ParticleNoiseQuality quality)
{
    if (quality == ParticleNoiseQuality::Low)
    {
        // One coordinate: phase, scroll, and X share it. The offset stays on X.
        const float axis = p.x + p.y;
        return {perlinOctave({axis, 0.f, 0.f}, octaves), 0.f, 0.f};
    }
    if (quality == ParticleNoiseQuality::Medium)
    {
        const vector3 plane{p.x, p.y, 0.f};
        return {
            perlinOctave(plane, octaves),
            perlinOctave(plane + vector3{19.1f, 33.4f, 0.f}, octaves),
            0.f};
    }
    return {
        perlinOctave(p, octaves),
        perlinOctave(p + vector3{19.1f, 33.4f, 47.2f}, octaves),
        perlinOctave(p + vector3{71.3f, 11.7f, 23.9f}, octaves)};
}

const vector3 kUnitQuadCorners[4] = {
    {-0.5f, -0.5f, 0.f},
    {0.5f, -0.5f, 0.f},
    {0.5f, 0.5f, 0.f},
    {-0.5f, 0.5f, 0.f}};

vector3 unitAxis(const Matrix4& world, int column, const vector3& fallback)
{
    const vector3 axis{world.m[column], world.m[column + 1], world.m[column + 2]};
    const float lenSq = axis.lengthSquared();
    if (lenSq <= kEpsilon)
    {
        return fallback;
    }
    return axis * (1.f / std::sqrt(lenSq));
}
} // namespace

const char* particleRenderModeName(ParticleRenderMode mode)
{
    switch (mode)
    {
    case ParticleRenderMode::Mesh:
        return "mesh";
    case ParticleRenderMode::None:
        return "none";
    case ParticleRenderMode::HorizontalBillboard:
        return "horizontalBillboard";
    case ParticleRenderMode::VerticalBillboard:
        return "verticalBillboard";
    case ParticleRenderMode::Prefab:
        return "prefab";
    case ParticleRenderMode::StretchedBillboard:
        return "stretchedBillboard";
    case ParticleRenderMode::Billboard:
    default:
        return "billboard";
    }
}

bool particleRenderModeFromName(const std::string& name, ParticleRenderMode& mode)
{
    std::string key;
    key.reserve(name.size());
    for (unsigned char ch : name)
    {
        if (ch == ' ' || ch == '_' || ch == '-')
        {
            continue;
        }
        key.push_back(static_cast<char>(std::tolower(ch)));
    }
    if (key == "billboard")
    {
        mode = ParticleRenderMode::Billboard;
        return true;
    }
    if (key == "mesh")
    {
        mode = ParticleRenderMode::Mesh;
        return true;
    }
    if (key == "none")
    {
        mode = ParticleRenderMode::None;
        return true;
    }
    if (key == "horizontalbillboard" || key == "horizontal")
    {
        mode = ParticleRenderMode::HorizontalBillboard;
        return true;
    }
    if (key == "verticalbillboard" || key == "vertical")
    {
        mode = ParticleRenderMode::VerticalBillboard;
        return true;
    }
    if (key == "prefab")
    {
        mode = ParticleRenderMode::Prefab;
        return true;
    }
    if (key == "stretchedbillboard" || key == "stretched")
    {
        mode = ParticleRenderMode::StretchedBillboard;
        return true;
    }
    return false;
}

namespace
{
std::string foldName(const std::string& name)
{
    std::string key;
    key.reserve(name.size());
    for (unsigned char ch : name)
    {
        if (ch == ' ' || ch == '_' || ch == '-')
        {
            continue;
        }
        key.push_back(static_cast<char>(std::tolower(ch)));
    }
    return key;
}
} // namespace

const char* circleArcModeName(CircleArcMode mode)
{
    switch (mode)
    {
    case CircleArcMode::Loop:
        return "loop";
    case CircleArcMode::Step:
        return "step";
    case CircleArcMode::PingPong:
        return "pingPong";
    case CircleArcMode::Random:
    default:
        return "random";
    }
}

bool circleArcModeFromName(const std::string& name, CircleArcMode& mode)
{
    const std::string key = foldName(name);
    if (key == "random")
    {
        mode = CircleArcMode::Random;
        return true;
    }
    if (key == "loop")
    {
        mode = CircleArcMode::Loop;
        return true;
    }
    if (key == "pingpong")
    {
        mode = CircleArcMode::PingPong;
        return true;
    }
    if (key == "step")
    {
        mode = CircleArcMode::Step;
        return true;
    }
    return false;
}

const char* particleRenderAlignmentName(ParticleRenderAlignment alignment)
{
    switch (alignment)
    {
    case ParticleRenderAlignment::World:
        return "world";
    case ParticleRenderAlignment::View:
        return "view";
    case ParticleRenderAlignment::Velocity:
        return "velocity";
    case ParticleRenderAlignment::Local:
    default:
        return "local";
    }
}

bool particleRenderAlignmentFromName(const std::string& name, ParticleRenderAlignment& alignment)
{
    const std::string key = foldName(name);
    if (key == "local")
    {
        alignment = ParticleRenderAlignment::Local;
        return true;
    }
    if (key == "world")
    {
        alignment = ParticleRenderAlignment::World;
        return true;
    }
    if (key == "view")
    {
        alignment = ParticleRenderAlignment::View;
        return true;
    }
    if (key == "velocity")
    {
        alignment = ParticleRenderAlignment::Velocity;
        return true;
    }
    return false;
}

const char* particleMeshColliderName(ParticleMeshCollider collider)
{
    switch (collider)
    {
    case ParticleMeshCollider::Sphere:
        return "sphere";
    case ParticleMeshCollider::Box:
        return "box";
    case ParticleMeshCollider::Capsule:
        return "capsule";
    case ParticleMeshCollider::Mesh:
        return "mesh";
    case ParticleMeshCollider::None:
    default:
        return "none";
    }
}

bool particleMeshColliderFromName(const std::string& name, ParticleMeshCollider& collider)
{
    std::string key;
    key.reserve(name.size());
    for (unsigned char ch : name)
    {
        if (ch == ' ' || ch == '_' || ch == '-')
        {
            continue;
        }
        key.push_back(static_cast<char>(std::tolower(ch)));
    }
    if (key == "none")
    {
        collider = ParticleMeshCollider::None;
        return true;
    }
    if (key == "sphere")
    {
        collider = ParticleMeshCollider::Sphere;
        return true;
    }
    if (key == "box")
    {
        collider = ParticleMeshCollider::Box;
        return true;
    }
    if (key == "capsule")
    {
        collider = ParticleMeshCollider::Capsule;
        return true;
    }
    if (key == "mesh")
    {
        collider = ParticleMeshCollider::Mesh;
        return true;
    }
    return false;
}

const char* particleNoiseQualityName(ParticleNoiseQuality quality)
{
    switch (quality)
    {
    case ParticleNoiseQuality::Low:
        return "low";
    case ParticleNoiseQuality::Medium:
        return "medium";
    case ParticleNoiseQuality::High:
    default:
        return "high";
    }
}

bool particleNoiseQualityFromName(const std::string& name, ParticleNoiseQuality& quality)
{
    std::string key;
    key.reserve(name.size());
    for (unsigned char ch : name)
    {
        if (ch == ' ' || ch == '_' || ch == '-' || ch == '(' || ch == ')')
        {
            continue;
        }
        key.push_back(static_cast<char>(std::tolower(ch)));
    }
    if (key == "low" || key == "1d" || key == "low1d")
    {
        quality = ParticleNoiseQuality::Low;
        return true;
    }
    if (key == "medium" || key == "2d" || key == "medium2d")
    {
        quality = ParticleNoiseQuality::Medium;
        return true;
    }
    if (key == "high" || key == "3d" || key == "high3d")
    {
        quality = ParticleNoiseQuality::High;
        return true;
    }
    return false;
}

namespace
{

const char* const kForceTypeNames[] = {"directional", "radial", "vortex", "turbulence", "drag"};
const char* const kForceFalloffNames[] = {"none", "sphere", "tube", "cone"};

bool indexOfName(const std::string& name, const char* const* names, int count, int& index)
{
    std::string key;
    key.reserve(name.size());
    for (unsigned char ch : name)
    {
        key.push_back(static_cast<char>(std::tolower(ch)));
    }
    for (int i = 0; i < count; ++i)
    {
        if (key == names[i])
        {
            index = i;
            return true;
        }
    }
    return false;
}

} // namespace

const char* particleForceTypeName(ParticleForceType type)
{
    const int index = static_cast<int>(type);
    return kForceTypeNames[index >= 0 && index < 5 ? index : 0];
}

bool particleForceTypeFromName(const std::string& name, ParticleForceType& type)
{
    int index = 0;
    // The names of the tool this was matched to.
    if (name == "wind" || name == "gravity")
    {
        type = ParticleForceType::Directional;
        return true;
    }
    if (name == "force" || name == "attractor")
    {
        type = ParticleForceType::Radial;
        return true;
    }
    if (!indexOfName(name, kForceTypeNames, 5, index))
    {
        return false;
    }
    type = static_cast<ParticleForceType>(index);
    return true;
}

const char* particleForceFalloffName(ParticleForceFalloff falloff)
{
    const int index = static_cast<int>(falloff);
    return kForceFalloffNames[index >= 0 && index < 4 ? index : 0];
}

bool particleForceFalloffFromName(const std::string& name, ParticleForceFalloff& falloff)
{
    int index = 0;
    if (!indexOfName(name, kForceFalloffNames, 4, index))
    {
        return false;
    }
    falloff = static_cast<ParticleForceFalloff>(index);
    return true;
}

void ParticleEmitter::setForces(std::vector<ForceField> forces)
{
    if (forces.size() > static_cast<std::size_t>(kMaxForces))
    {
        forces.resize(static_cast<std::size_t>(kMaxForces));
    }
    for (ForceField& field : forces)
    {
        field.radius = std::max(0.f, field.radius);
        field.minRadius = std::max(0.f, std::min(field.minRadius, field.radius));
        field.power = std::max(0.01f, field.power);
        field.coneAngle = std::max(0.f, std::min(180.f, field.coneAngle));
        field.frequency = std::max(0.0001f, field.frequency);
        field.overLifetime.curve.curve.sortKeys();
        field.overLifetime.curve.curveMax.sortKeys();
    }
    m_forces = std::move(forces);
}

void ParticleEmitter::setForcePosition(int index, const vector3& position)
{
    if (index >= 0 && static_cast<std::size_t>(index) < m_forces.size())
    {
        m_forces[static_cast<std::size_t>(index)].position = position;
    }
}

void ParticleEmitter::setLod(LodSettings lod)
{
    if (lod.levels.size() > static_cast<std::size_t>(kMaxLodLevels))
    {
        lod.levels.resize(static_cast<std::size_t>(kMaxLodLevels));
    }
    for (LodLevel& level : lod.levels)
    {
        level.distance = std::max(0.f, level.distance);
        level.rateScale = std::max(0.f, level.rateScale);
    }
    std::stable_sort(lod.levels.begin(), lod.levels.end(), [](const LodLevel& a, const LodLevel& b) {
        return a.distance < b.distance;
    });
    m_lod = std::move(lod);
    setLodCameraDistance(m_lodDistance);
}

void ParticleEmitter::setLodCameraDistance(float distance)
{
    m_lodDistance = distance;
    m_lodLevel = 0;
    if (!m_lod.enabled)
    {
        return;
    }
    for (std::size_t i = 0; i < m_lod.levels.size(); ++i)
    {
        if (distance >= m_lod.levels[i].distance)
        {
            m_lodLevel = static_cast<int>(i) + 1;
        }
    }
}

float ParticleEmitter::lodRateScale() const
{
    if (m_lodLevel <= 0 || static_cast<std::size_t>(m_lodLevel) > m_lod.levels.size())
    {
        return 1.f;
    }
    const LodLevel& level = m_lod.levels[static_cast<std::size_t>(m_lodLevel) - 1];
    return level.hidden && !level.emitWhileHidden ? 0.f : level.rateScale;
}

bool ParticleEmitter::usesRandomCurves() const
{
    if ((m_sizeOverLifetime.enabled &&
         (m_sizeOverLifetime.curve.random() ||
          (m_sizeSeparateAxes && (m_sizeOverLifetimeY.curve.random() || m_sizeOverLifetimeZ.curve.random())))) ||
        (m_alphaOverLifetime.enabled && m_alphaOverLifetime.curve.random()) ||
        (m_velocityOverLifetime.enabled && m_velocityOverLifetime.curve.random()) ||
        (m_rotationOverLifetime.enabled && m_rotationOverLifetime.curve.random()) ||
        (m_limitVelocity.enabled && m_limitVelocity.limit.random()) ||
        (m_frameOverTime.enabled && m_frameOverTime.curve.random()) ||
        (m_colorOverLifetime.enabled && m_colorOverLifetime.random) ||
        (m_ring.enabled && m_ring.colorMode == RingColors::Random) ||
        (m_path.enabled && (m_path.x.random() || m_path.y.random() || m_path.z.random())) ||
        (m_rotation3D.enabled && m_rotation3D.curves &&
         (m_rotation3D.x.random() || m_rotation3D.y.random() || m_rotation3D.z.random())))
    {
        return true;
    }
    for (const ForceField& field : m_forces)
    {
        if (field.enabled && field.overLifetime.enabled && field.overLifetime.curve.random())
        {
            return true;
        }
    }
    return false;
}

float ParticleEmitter::modulePick(const Particle& particle, int module)
{
    const float spread = particle.pick * (1.f + 3.7f * static_cast<float>(module)) + 0.6180339f * static_cast<float>(module);
    return spread - std::floor(spread);
}

void ParticleEmitter::forcesInSim(const Matrix4& world, std::vector<ForceInSim>& out) const
{
    out.clear();
    if (m_forces.empty())
    {
        return;
    }
    Matrix4 inverse = Matrix4::identity();
    bool haveInverse = false;
    for (const ForceField& field : m_forces)
    {
        if (!field.enabled || field.strength == 0.f)
        {
            continue;
        }
        ForceInSim placed;
        placed.field = &field;
        placed.position = field.position;
        placed.axis = field.axis;
        // The particles are in the node's space (local) or the scene's; so is the field.
        if (field.worldSpace && m_localSpace)
        {
            if (!haveInverse)
            {
                inverse = world.inverse();
                haveInverse = true;
            }
            placed.position = transformPoint(inverse, field.position);
            placed.axis = transformVector(inverse, field.axis);
        }
        else if (!field.worldSpace && !m_localSpace)
        {
            placed.position = transformPoint(world, field.position);
            placed.axis = transformVector(world, field.axis);
        }
        placed.axis = placed.axis.lengthSquared() > kEpsilon ? placed.axis.normalized() : vector3{0.f, 1.f, 0.f};
        out.push_back(placed);
    }
}

void ParticleEmitter::applyForces(
    Particle& particle,
    const std::vector<ForceInSim>& forces,
    float t,
    float dt,
    bool rebuilt) const
{
    // With Velocity over Lifetime the velocity is rebuilt every step: what the fields give
    // is kept apart and added to it.
    vector3& moved = rebuilt ? particle.forceVelocity : particle.velocity;
    int module = 8;
    for (const ForceInSim& placed : forces)
    {
        const ForceField& field = *placed.field;
        const int pickModule = module++;
        float strength = field.strength;
        if (field.overLifetime.enabled)
        {
            strength *= field.overLifetime.curve.evaluate(t, modulePick(particle, pickModule));
        }
        const vector3 offset = particle.position - placed.position;
        const float along = dot(offset, placed.axis);
        const vector3 radial = offset - placed.axis * along;
        // How far out it is, 0 at the centre and 1 at the edge of the field's reach.
        float distance = 0.f;
        bool inside = true;
        switch (field.falloff)
        {
        case ParticleForceFalloff::None:
            break;
        case ParticleForceFalloff::Sphere:
            distance = offset.length();
            break;
        case ParticleForceFalloff::Tube:
            distance = radial.length();
            break;
        case ParticleForceFalloff::Cone:
        {
            distance = along;
            const float length = offset.length();
            const float cosLimit = std::cos(field.coneAngle * (kPi / 180.f));
            inside = along >= 0.f && (length <= kEpsilon || along / length >= cosLimit);
            break;
        }
        }
        if (field.falloff != ParticleForceFalloff::None)
        {
            if (!inside || distance >= field.radius)
            {
                continue;
            }
            const float span = field.radius - field.minRadius;
            const float d = span > kEpsilon ? std::max(0.f, (distance - field.minRadius) / span) : 0.f;
            strength *= std::pow(1.f - d, field.power);
        }
        switch (field.type)
        {
        case ParticleForceType::Directional:
            moved += placed.axis * (strength * dt);
            break;
        case ParticleForceType::Radial:
        {
            const float length = offset.length();
            if (length > std::max(kEpsilon, field.minRadius))
            {
                moved += offset * (strength * dt / length);
            }
            break;
        }
        case ParticleForceType::Vortex:
        {
            const float angle = strength * dt * (kPi / 180.f);
            const float c = std::cos(angle);
            const float s = std::sin(angle);
            const auto turned = [&](const vector3& v) {
                // Rodrigues, around the field's axis.
                return v * c + cross(placed.axis, v) * s + placed.axis * (dot(placed.axis, v) * (1.f - c));
            };
            particle.position = placed.position + turned(offset);
            particle.velocity = turned(particle.velocity);
            particle.forceVelocity = turned(particle.forceVelocity);
            particle.spawnDir = turned(particle.spawnDir);
            break;
        }
        case ParticleForceType::Turbulence:
        {
            const vector3 sample = particle.position * field.frequency +
                                   vector3{particle.noisePhase, field.scrollSpeed * particle.age, 0.f};
            moved += noiseVector(sample, 1, ParticleNoiseQuality::High) * (strength * dt);
            break;
        }
        case ParticleForceType::Drag:
            moved = moved * std::max(0.f, 1.f - strength * dt);
            break;
        }
    }
}

ParticleEmitter::ParticleEmitter()
    : NodeObject(NodeObjectKind::ParticleEmitter)
{
    m_particles.reserve(static_cast<std::size_t>(m_maxParticles));

    // Size OL: gentle fade (readable default; disabled => constant start size).
    m_sizeOverLifetime.enabled = true;
    m_sizeOverLifetime.curve.mode = CurveMode::Curve;
    m_sizeOverLifetime.curve.constant = 1.f;
    m_sizeOverLifetime.curve.curve.keys = {{0.f, 1.f}, {1.f, 0.f}};

    // Color OL: identity multiply, off by default.
    m_colorOverLifetime.enabled = false;
    m_colorOverLifetime.gradient.keys = {
        {0.f, {1.f, 1.f, 1.f}},
        {1.f, {1.f, 1.f, 1.f}},
    };

    // Alpha OL: fade out.
    m_alphaOverLifetime.enabled = true;
    m_alphaOverLifetime.curve.mode = CurveMode::Curve;
    m_alphaOverLifetime.curve.constant = 1.f;
    m_alphaOverLifetime.curve.curve.keys = {{0.f, 1.f}, {1.f, 0.f}};

    // Velocity OL: speed modifier Constant 1, off.
    m_velocityOverLifetime.enabled = false;
    m_velocityOverLifetime.curve.mode = CurveMode::Constant;
    m_velocityOverLifetime.curve.constant = 1.f;

    // Rotation OL: angular deg/s Constant 0, off.
    m_rotationOverLifetime.enabled = false;
    m_rotationOverLifetime.curve.mode = CurveMode::Constant;
    m_rotationOverLifetime.curve.constant = 0.f;

    // Separate-axis size curves start as copies of X.
    m_sizeOverLifetimeY = m_sizeOverLifetime;
    m_sizeOverLifetimeZ = m_sizeOverLifetime;

    // Frame over Time: 0..1 straight line, off (fps keeps driving the sheet).
    m_frameOverTime.enabled = false;
    m_frameOverTime.curve.mode = CurveMode::Curve;
    m_frameOverTime.curve.constant = 0.f;
    m_frameOverTime.curve.curve.keys = {{0.f, 0.f}, {1.f, 1.f}};
}

void ParticleEmitter::setMaxParticles(int count)
{
    m_maxParticles = std::max(1, std::min(count, kMaxParticles));
    if (static_cast<int>(m_particles.size()) > m_maxParticles)
    {
        m_particles.resize(static_cast<std::size_t>(m_maxParticles));
    }
    if (m_trails.size() > m_particles.size())
    {
        m_trails.resize(m_particles.size());
    }
}

void ParticleEmitter::setNoise(NoiseSettings noise)
{
    noise.frequency = std::max(0.0001f, noise.frequency);
    noise.octaves = std::max(1, std::min(noise.octaves, 3));
    m_noise = noise;
}

void ParticleEmitter::setRibbon(RibbonSettings ribbon)
{
    ribbon.width = std::max(0.f, ribbon.width);
    ribbon.widthHead = std::max(0.f, ribbon.widthHead);
    ribbon.widthMiddle = std::max(0.f, ribbon.widthMiddle);
    ribbon.widthTail = std::max(0.f, ribbon.widthTail);
    ribbon.tileLength = std::max(0.01f, ribbon.tileLength);
    ribbon.smooth = std::max(0, std::min(8, ribbon.smooth));
    ribbon.breakDistance = std::max(0.f, ribbon.breakDistance);
    m_ribbon = ribbon;
}

const char* ParticleEmitter::ribbonUvName(RibbonUv uv)
{
    return uv == RibbonUv::Tile ? "tile" : "stretch";
}

bool ParticleEmitter::ribbonUvFromName(const std::string& name, RibbonUv& uv)
{
    if (name == "stretch")
    {
        uv = RibbonUv::Stretch;
        return true;
    }
    if (name == "tile")
    {
        uv = RibbonUv::Tile;
        return true;
    }
    return false;
}

void ParticleEmitter::buildRibbon(
    const Matrix4& view,
    const Matrix4& nodeWorld,
    std::vector<Vertex>& vertices,
    std::vector<std::uint32_t>& indices) const
{
    vertices.clear();
    indices.clear();
    if (!m_ribbon.enabled || m_particles.size() < 2)
    {
        return;
    }
    // Oldest first. The count wraps, so the order is by how long ago each was born.
    std::vector<std::uint32_t> order(m_particles.size());
    for (std::size_t i = 0; i < order.size(); ++i)
    {
        order[i] = static_cast<std::uint32_t>(i);
    }
    // A fed emitter draws a strip for each source: its particles together, then the next's.
    std::sort(order.begin(), order.end(), [this](std::uint32_t a, std::uint32_t b) {
        if (m_particles[a].source != m_particles[b].source)
        {
            return m_particles[a].source < m_particles[b].source;
        }
        return static_cast<std::uint32_t>(m_nextSerial - m_particles[a].serial) >
               static_cast<std::uint32_t>(m_nextSerial - m_particles[b].serial);
    });

    struct Point
    {
        vector3 world;
        float width = 0.f;
        vector3 color{1.f, 1.f, 1.f};
        float alpha = 1.f;
        int source = -1;
    };
    std::vector<Point> knots;
    knots.reserve(order.size());
    for (std::uint32_t index : order)
    {
        const Particle& particle = m_particles[index];
        const float t = std::min(1.f, particle.age / std::max(particle.lifetime, 0.001f));
        Point point;
        point.world = toWorldPosition(nodeWorld, particle.position);
        point.source = particle.source;
        point.width = m_ribbon.sizeAffectsWidth ? sizeScale(particle).x * m_ribbon.width : m_ribbon.width;
        particleColor(particle, t, point.color, point.alpha);
        point.color = point.color * m_emission;
        point.alpha *= cameraFade(view, nodeWorld, particle);
        knots.push_back(point);
    }

    const Matrix4 camera = view.inverse();
    const vector3 cameraPos{camera.m[12], camera.m[13], camera.m[14]};
    const vector3 cameraRight{camera.m[0], camera.m[1], camera.m[2]};
    const vector3 origin{nodeWorld.m[12], nodeWorld.m[13], nodeWorld.m[14]};

    const auto appendRun = [&](std::size_t first, std::size_t last) {
        // The run's points: the particles, and with smooth the points of a curve through
        // them (Catmull-Rom) between each two.
        std::vector<Point> points;
        const int steps = m_ribbon.smooth + 1;
        points.reserve((last - first) * static_cast<std::size_t>(steps) + 1);
        for (std::size_t k = first; k < last; ++k)
        {
            const Point& p1 = knots[k];
            const Point& p2 = knots[k + 1];
            const vector3 p0 = k > first ? knots[k - 1].world : p1.world;
            const vector3 p3 = k + 2 <= last ? knots[k + 2].world : p2.world;
            for (int step = 0; step < steps; ++step)
            {
                const float u = static_cast<float>(step) / static_cast<float>(steps);
                Point point;
                point.world = (p1.world * 2.f + (p2.world - p0) * u +
                               (p0 * 2.f - p1.world * 5.f + p2.world * 4.f - p3) * (u * u) +
                               (p1.world * 3.f - p0 - p2.world * 3.f + p3) * (u * u * u)) *
                              0.5f;
                point.width = p1.width + (p2.width - p1.width) * u;
                point.color = p1.color + (p2.color - p1.color) * u;
                point.alpha = p1.alpha + (p2.alpha - p1.alpha) * u;
                points.push_back(point);
            }
        }
        points.push_back(knots[last]);
        const std::size_t count = points.size();
        if (count < 2)
        {
            return;
        }
        const std::uint32_t base = static_cast<std::uint32_t>(vertices.size());
        const int rows = m_ribbon.colors ? 3 : 2;
        vector3 previousSide = cameraRight;
        bool hasSide = false;
        float travelled = 0.f;
        for (std::size_t j = 0; j < count; ++j)
        {
            const Point& point = points[j];
            if (j > 0)
            {
                travelled += (point.world - points[j - 1].world).length();
            }
            const vector3 along = points[std::min(j + 1, count - 1)].world - points[j > 0 ? j - 1 : 0].world;
            vector3 side = cross(along, cameraPos - point.world);
            if (side.lengthSquared() < 1.0e-10f)
            {
                side = previousSide;
            }
            side = side.normalized();
            if (hasSide && dot(side, previousSide) < 0.f)
            {
                side = -side;
            }
            hasSide = true;
            previousSide = side;

            // 0 at the oldest particle, 1 at the newest.
            const float place = static_cast<float>(j) / static_cast<float>(count - 1);
            const float taper = place < 0.5f
                                    ? m_ribbon.widthTail + (m_ribbon.widthMiddle - m_ribbon.widthTail) * (place * 2.f)
                                    : m_ribbon.widthMiddle + (m_ribbon.widthHead - m_ribbon.widthMiddle) * (place * 2.f - 1.f);
            const float half = 0.5f * point.width * taper;
            const float u = m_ribbon.uv == RibbonUv::Tile ? travelled / m_ribbon.tileLength : place;
            // With colours: an edge, the middle line and the other edge, each its colour at
            // the ends of the strip going to its colour half way along.
            const float middleShare = 1.f - std::fabs(place * 2.f - 1.f);
            const float* ends[3] = {m_ribbon.leftColor, m_ribbon.centerColor, m_ribbon.rightColor};
            const float* middles[3] = {m_ribbon.leftMiddleColor, m_ribbon.centerMiddleColor, m_ribbon.rightMiddleColor};
            for (int row = 0; row < rows; ++row)
            {
                // 0 one edge, 1 the other; with colours 0.5 is the middle line.
                const float across = static_cast<float>(row) / static_cast<float>(rows - 1);
                Vertex vertex;
                vertex.position = point.world + side * (half * (across * 2.f - 1.f)) - origin;
                vertex.texCoord = {m_uvRect[0] + u * m_uvRect[2], m_uvRect[1] + across * m_uvRect[3]};
                // As a trail: no card data, which the particle shader reads as "nothing sent".
                vertex.normal = {0.f, 0.f, 1.f};
                vertex.tangent = {1.f, 0.f, 0.f};
                vertex.bitangentSign = 1.f;
                vertex.color = point.color;
                vertex.alpha = point.alpha;
                if (m_ribbon.colors)
                {
                    float tint[4];
                    for (int channel = 0; channel < 4; ++channel)
                    {
                        tint[channel] = ends[row][channel] + (middles[row][channel] - ends[row][channel]) * middleShare;
                    }
                    vertex.color = {point.color.x * tint[0], point.color.y * tint[1], point.color.z * tint[2]};
                    vertex.alpha = point.alpha * tint[3];
                }
                vertices.push_back(vertex);
            }
            if (j + 1 < count)
            {
                const std::uint32_t perPoint = static_cast<std::uint32_t>(rows);
                for (std::uint32_t row = 0; row + 1 < perPoint; ++row)
                {
                    const std::uint32_t at = base + static_cast<std::uint32_t>(j) * perPoint + row;
                    indices.push_back(at);
                    indices.push_back(at + 1);
                    indices.push_back(at + perPoint + 1);
                    indices.push_back(at);
                    indices.push_back(at + perPoint + 1);
                    indices.push_back(at + perPoint);
                }
            }
        }
    };

    // Runs of particles near enough to each other to be joined.
    std::size_t runStart = 0;
    for (std::size_t k = 0; k + 1 < knots.size(); ++k)
    {
        const bool apart = knots[k + 1].source != knots[k].source ||
                           (m_ribbon.breakDistance > 0.f &&
                            (knots[k + 1].world - knots[k].world).length() > m_ribbon.breakDistance);
        if (apart)
        {
            if (k > runStart)
            {
                appendRun(runStart, k);
            }
            runStart = k + 1;
        }
    }
    if (knots.size() - 1 > runStart)
    {
        appendRun(runStart, knots.size() - 1);
    }
}

void ParticleEmitter::submitRibbon(
    RenderSystem& renderSystem,
    Texture* texture,
    const Matrix4& view,
    const Matrix4& nodeWorld)
{
    if (!m_ribbon.enabled || m_particles.size() < 2)
    {
        return;
    }
    std::vector<Vertex> vertices;
    std::vector<std::uint32_t> indices;
    buildRibbon(view, nodeWorld, vertices, indices);
    if (indices.empty())
    {
        return;
    }
    m_ribbonMesh.setVertices(std::move(vertices));
    m_ribbonMesh.setIndices(std::move(indices));
    std::string shaderName;
    resolveDrawSurface(shaderName, texture);
    const ParticleSubmit shading = particleSubmit(shaderName, m_shading);
    const std::string drawShader = particleDrawShader(shaderName, m_shading);
    const float white[4] = {1.f, 1.f, 1.f, 1.f};
    const Matrix4 batchWorld = Matrix4::translation({nodeWorld.m[12], nodeWorld.m[13], nodeWorld.m[14]});
    if (shading.forward)
    {
        renderSystem.drawForward(
            m_ribbonMesh, texture, batchWorld, 0, m_ribbonMesh.indexCount(), white, drawShader.c_str());
        return;
    }
    renderSystem.drawTransparent(
        m_ribbonMesh,
        texture,
        batchWorld,
        0,
        m_ribbonMesh.indexCount(),
        shading.blend,
        white,
        drawShader.c_str(),
        nullptr,
        0,
        false,
        drawShader == "particle" ? m_softDistance : 0.f);
    tagSecond(renderSystem, drawShader);
}

void ParticleEmitter::setTrails(TrailSettings trails)
{
    trails.lifetime = std::max(0.01f, trails.lifetime);
    trails.minVertexDistance = std::max(0.f, trails.minVertexDistance);
    trails.width = std::max(0.f, trails.width);
    const bool was = m_trail.enabled;
    m_trail = trails;
    if (was && !m_trail.enabled)
    {
        m_trails.clear();
        m_orphanTrails.clear();
    }
}

void ParticleEmitter::setShader(std::string shader)
{
    if (shader.empty())
    {
        shader = "particle";
    }
    m_shader = std::move(shader);
}

void ParticleEmitter::setAlphaStart(float alpha)
{
    m_alphaStart = std::max(0.f, std::min(1.f, alpha));
}

void ParticleEmitter::setSizeOverLifetime(FloatOverLifetimeModule module)
{
    module.curve.curve.sortKeys();
    m_sizeOverLifetime = std::move(module);
}

void ParticleEmitter::setSizeOverLifetimeY(FloatOverLifetimeModule module)
{
    module.curve.curve.sortKeys();
    m_sizeOverLifetimeY = std::move(module);
}

void ParticleEmitter::setSizeOverLifetimeZ(FloatOverLifetimeModule module)
{
    module.curve.curve.sortKeys();
    m_sizeOverLifetimeZ = std::move(module);
}

void ParticleEmitter::setFrameOverTime(FloatOverLifetimeModule module)
{
    module.curve.curve.sortKeys();
    m_frameOverTime = std::move(module);
}

void ParticleEmitter::setLimitVelocity(LimitVelocitySettings settings)
{
    settings.limit.curve.sortKeys();
    settings.dampen = std::max(0.f, std::min(1.f, settings.dampen));
    settings.drag = std::max(0.f, settings.drag);
    m_limitVelocity = std::move(settings);
}

void ParticleEmitter::setColorOverLifetime(ColorOverLifetimeModule module)
{
    module.gradient.sortKeys();
    m_colorOverLifetime = std::move(module);
}

void ParticleEmitter::setAlphaOverLifetime(FloatOverLifetimeModule module)
{
    module.curve.curve.sortKeys();
    m_alphaOverLifetime = std::move(module);
}

void ParticleEmitter::setVelocityOverLifetime(FloatOverLifetimeModule module)
{
    module.curve.curve.sortKeys();
    m_velocityOverLifetime = std::move(module);
}

void ParticleEmitter::setRotationOverLifetime(FloatOverLifetimeModule module)
{
    module.curve.curve.sortKeys();
    m_rotationOverLifetime = std::move(module);
}

void ParticleEmitter::setBursts(std::vector<Burst> bursts)
{
    for (Burst& b : bursts)
    {
        b.time = std::max(0.f, b.time);
        b.countMin = std::max(0, b.countMin);
        b.countMax = std::max(b.countMin, b.countMax);
        b.cycles = std::max(0, b.cycles);
        b.interval = std::max(0.001f, b.interval);
        b.probability = std::max(0.f, std::min(1.f, b.probability));
    }
    std::stable_sort(bursts.begin(), bursts.end(), [](const Burst& a, const Burst& b) {
        return a.time < b.time;
    });
    m_bursts = std::move(bursts);
    m_burstFired.assign(m_bursts.size(), 0);
    // Mid-play Inspector edits: keep elapsed; mark already-due entries fired so they
    // do not re-fire. Not playing: clear fired (re-arm on next play).
    if (m_playing)
    {
        for (std::size_t i = 0; i < m_bursts.size(); ++i)
        {
            const Burst& b = m_bursts[i];
            if (m_burstElapsed + 1.0e-5f < b.time)
            {
                continue;
            }
            int due = static_cast<int>((m_burstElapsed + 1.0e-5f - b.time) / b.interval) + 1;
            if (b.cycles > 0)
            {
                due = std::min(due, b.cycles);
            }
            m_burstFired[i] = due;
        }
    }
}

void ParticleEmitter::setColumns(int columns)
{
    m_columns = std::max(1, columns);
}

void ParticleEmitter::setRows(int rows)
{
    m_rows = std::max(1, rows);
}

void ParticleEmitter::setFrameCount(int count)
{
    m_frameCount = std::max(1, count);
}

void ParticleEmitter::setLocalSpace(bool local)
{
    if (m_localSpace == local)
    {
        return;
    }
    m_localSpace = local;
    // Space mismatch if live particles kept; clear only — do not force playing.
    clearParticles();
}

void ParticleEmitter::resetBurstSchedule()
{
    m_burstElapsed = 0.f;
    m_burstFired.assign(m_bursts.size(), 0);
}

void ParticleEmitter::reseedFromPolicy()
{
    if (!m_autoRandomSeed)
    {
        m_rng = m_randomSeed != 0u ? m_randomSeed : 1u;
        m_rngSeeded = true;
        return;
    }

    // Process-wide so two emitters created in the same tick still differ.
    static std::atomic<std::uint32_t> s_reseedCounter{1};
    const std::uint32_t tick = s_reseedCounter.fetch_add(1, std::memory_order_relaxed);

    const auto steady = static_cast<std::uint64_t>(
        std::chrono::steady_clock::now().time_since_epoch().count());
    const auto hiRes = static_cast<std::uint64_t>(
        std::chrono::high_resolution_clock::now().time_since_epoch().count());
    std::uint64_t mixed = steady ^ (hiRes << 1) ^ (hiRes >> 7);
    mixed ^= static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(this));
    mixed *= 0x9E3779B97F4A7C15ull;
    mixed ^= (static_cast<std::uint64_t>(tick) + 1ull) * 0xBF58476D1CE4E5B9ull;
    mixed ^= mixed >> 30;
    mixed *= 0x94D049BB133111EBull;
    mixed ^= mixed >> 27;

    std::uint32_t seed = static_cast<std::uint32_t>(mixed) ^ static_cast<std::uint32_t>(mixed >> 32);
    if (seed == 0u)
    {
        seed = 1u;
    }
    m_rng = seed;
    m_rngSeeded = true;
}

void ParticleEmitter::spawn()
{
    // Rising edge inside setPlaying reseeds when coming from stopped.
    // If already playing, setPlaying is not a rising edge, so reseed here.
    const bool wasPlaying = m_playing;
    setPlaying(true);
    if (wasPlaying)
    {
        reseedFromPolicy();
    }
}

void ParticleEmitter::setPlaying(bool playing)
{
    if (playing && !m_playing)
    {
        resetBurstSchedule();
        m_playElapsed = 0.f;
        m_stepRemainder = 0.f;
        m_delayLeft = m_startDelay;
        reseedFromPolicy();
    }
    m_playing = playing;
}

void ParticleEmitter::setRenderMode(ParticleRenderMode mode)
{
    m_renderMode = mode;
    if (mode != ParticleRenderMode::Prefab && !m_prefabId.empty())
    {
        m_prefabId.clear();
        m_prefabMiss.clear();
    }
}

void ParticleEmitter::setPrefabId(std::string id)
{
    if (id != m_prefabId)
    {
        m_prefabMiss.clear();
    }
    m_prefabId = std::move(id);
    if (!m_prefabId.empty())
    {
        m_renderMode = ParticleRenderMode::Prefab;
    }
}

void ParticleEmitter::setCollisionPrefab(std::string id)
{
    if (id != m_collisionPrefab)
    {
        m_collisionMiss.clear();
    }
    m_collisionPrefab = std::move(id);
}

void ParticleEmitter::setBirthPrefab(std::string id)
{
    if (id != m_birthPrefab)
    {
        m_birthMiss.clear();
    }
    m_birthPrefab = std::move(id);
}

void ParticleEmitter::setDeathPrefab(std::string id)
{
    if (id != m_deathPrefab)
    {
        m_deathMiss.clear();
    }
    m_deathPrefab = std::move(id);
}

void ParticleEmitter::onAttached(Node* attached)
{
    m_boundScene = attached ? attached->scene() : nullptr;
}

void ParticleEmitter::onDetached()
{
    releaseRuntimeNodes();
    discardMeshPool();
    m_boundScene = nullptr;
}

void ParticleEmitter::clearParticles()
{
    for (Particle& particle : m_particles)
    {
        endBirthEffect(particle);
        releaseInstance(particle);
    }
    m_particles.clear();
    m_trails.clear();
    m_orphanTrails.clear();
    m_spawnAcc = 0.f;
}

bool ParticleEmitter::runtimeInstancesAllowed() const
{
    const Node* owner = node();
    const Scene* scene = owner ? owner->scene() : m_boundScene;
    return scene != nullptr;
}

void ParticleEmitter::releaseInstance(Particle& particle)
{
    Node* instance = particle.instance;
    const std::uint32_t generation = particle.instanceGeneration;
    particle.instance = nullptr;
    particle.instanceGeneration = 0;
    particle.bodyDrives = false;
    if (!instance)
    {
        return;
    }
    Scene* scene = nullptr;
    if (Node* owner = node())
    {
        scene = owner->scene();
    }
    if (!scene)
    {
        scene = m_boundScene;
    }
    if (!scene || !scene->isLive(instance, generation))
    {
        return;
    }
    if (ownsMeshNode(instance))
    {
        parkMeshNode(*instance);
        return;
    }
    eachEmitter(*instance, [&](ParticleEmitter& emitter) { emitter.releaseRuntimeNodes(); });
    scene->release(instance);
}

bool ParticleEmitter::ownsMeshNode(const Node* instance) const
{
    return instance &&
           std::find(m_meshPool.begin(), m_meshPool.end(), instance) != m_meshPool.end();
}

void ParticleEmitter::parkMeshNode(Node& instance)
{
    instance.setActive(false);
    if (Scene* scene = instance.scene())
    {
        for (const auto& object : instance.objects())
        {
            Collider* collider = object ? object->asCollider() : nullptr;
            if (collider)
            {
                scene->physics().suspend(*collider);
            }
        }
    }
    if (std::find(m_meshFree.begin(), m_meshFree.end(), &instance) == m_meshFree.end())
    {
        m_meshFree.push_back(&instance);
    }
}

void ParticleEmitter::discardMeshPool()
{
    Scene* scene = nullptr;
    if (Node* owner = node())
    {
        scene = owner->scene();
    }
    if (!scene)
    {
        scene = m_boundScene;
    }
    std::vector<Node*> nodes;
    nodes.swap(m_meshPool);
    m_meshFree.clear();
    if (!scene)
    {
        return;
    }
    for (Node* pooled : nodes)
    {
        if (pooled && scene->isLive(pooled, pooled->generation()))
        {
            scene->destroyNode(pooled);
        }
    }
}

void ParticleEmitter::releaseRuntimeNodes()
{
    for (Particle& particle : m_particles)
    {
        releaseInstance(particle);
    }
    Scene* scene = nullptr;
    if (Node* owner = node())
    {
        scene = owner->scene();
    }
    if (!scene)
    {
        scene = m_boundScene;
    }
    std::vector<LiveEffect> effects;
    effects.swap(m_effects);
    if (!scene)
    {
        return;
    }
    for (const LiveEffect& effect : effects)
    {
        if (!effect.node || !scene->isLive(effect.node, effect.generation))
        {
            continue;
        }
        eachEmitter(*effect.node, [&](ParticleEmitter& emitter) { emitter.releaseRuntimeNodes(); });
        scene->release(effect.node);
    }
}

namespace
{

bool subtreeHasDynamicBody(const Node& node)
{
    for (const auto& object : node.objects())
    {
        const Collider* collider = object ? object->asCollider() : nullptr;
        if (collider && collider->motionType() == MotionType::Dynamic)
        {
            return true;
        }
    }
    for (const auto& child : node.children())
    {
        if (child && subtreeHasDynamicBody(*child))
        {
            return true;
        }
    }
    return false;
}

void writeLaunchVelocity(Node& node, PhysicsWorld& physics, const vector3& linear)
{
    for (const auto& object : node.objects())
    {
        Collider* collider = object ? object->asCollider() : nullptr;
        if (collider && collider->motionType() == MotionType::Dynamic)
        {
            physics.setBodyVelocity(*collider, linear, {});
        }
    }
    for (const auto& child : node.children())
    {
        if (child)
        {
            writeLaunchVelocity(*child, physics, linear);
        }
    }
}

} // namespace

void ParticleEmitter::placeInstance(Particle& particle, const Matrix4& world, bool writePose)
{
    Node* owner = node();
    if (!owner || !particle.instance)
    {
        return;
    }
    const vector3 size3 = sizeScale(particle);
    const vector3 size{std::max(0.f, size3.x), std::max(0.f, size3.y), std::max(0.f, size3.z)};
    if (writePose)
    {
        const vector3 worldPos = toWorldPosition(world, particle.position);
        const vector3 localPos = transformPoint(owner->worldMatrix().inverse(), worldPos);
        particle.instance->setPosition(localPos);
        const quaternion spin = quaternion::fromEulerYXZ({0.f, 0.f, particle.angle});
        particle.instance->setRotation(particle.instanceBaseRotation * spin);
    }
    const vector3& base = particle.instanceBaseScale;
    particle.instance->setScale({base.x * size.x, base.y * size.y, base.z * size.z});
}

void ParticleEmitter::applyLaunchVelocity(Node& instance, const vector3& worldVelocity)
{
    Node* owner = node();
    Scene* scene = owner ? owner->scene() : m_boundScene;
    if (!scene)
    {
        return;
    }
    writeLaunchVelocity(instance, scene->physics(), worldVelocity);
}

namespace
{

void fitParticleCollider(Collider& collider, ParticleMeshCollider kind, Mesh& mesh, const std::string& meshId)
{
    const Aabb& box = mesh.bounds();
    vector3 size{1.f, 1.f, 1.f};
    vector3 center{0.f, 0.f, 0.f};
    if (!box.empty)
    {
        size = {
            std::max(box.max.x - box.min.x, 1.0e-3f),
            std::max(box.max.y - box.min.y, 1.0e-3f),
            std::max(box.max.z - box.min.z, 1.0e-3f)};
        center = {
            (box.min.x + box.max.x) * 0.5f,
            (box.min.y + box.max.y) * 0.5f,
            (box.min.z + box.max.z) * 0.5f};
    }
    if (kind == ParticleMeshCollider::Mesh)
    {
        collider.setCenter({});
        collider.setEulerDegrees({});
        collider.setCollisionMesh(meshId, &mesh);
        return;
    }
    collider.setCenter(center);
    if (kind == ParticleMeshCollider::Box)
    {
        collider.setEulerDegrees({});
        collider.setShape(ColliderShape::Box);
        collider.setHalfExtents({size.x * 0.5f, size.y * 0.5f, size.z * 0.5f});
        collider.setMotionType(MotionType::Dynamic);
        return;
    }
    if (kind == ParticleMeshCollider::Capsule)
    {
        int axis = 1;
        if (size.x > size.y && size.x >= size.z)
        {
            axis = 0;
        }
        else if (size.z > size.y && size.z > size.x)
        {
            axis = 2;
        }
        float height = size.y;
        float radius = 0.5f * std::max(size.x, size.z);
        vector3 euler{0.f, 0.f, 0.f};
        if (axis == 0)
        {
            height = size.x;
            radius = 0.5f * std::max(size.y, size.z);
            euler = {0.f, 0.f, -90.f};
        }
        else if (axis == 2)
        {
            height = size.z;
            radius = 0.5f * std::max(size.x, size.y);
            euler = {90.f, 0.f, 0.f};
        }
        collider.setShape(ColliderShape::Capsule);
        collider.setRadius(radius);
        collider.setHeight(height);
        collider.setEulerDegrees(euler);
        collider.setMotionType(MotionType::Dynamic);
        return;
    }
    collider.setEulerDegrees({});
    collider.setShape(ColliderShape::Sphere);
    collider.setRadius(0.5f * size.length());
    collider.setMotionType(MotionType::Dynamic);
}

void wakeColliders(Node& instance)
{
    Scene* scene = instance.scene();
    if (!scene)
    {
        return;
    }
    for (const auto& object : instance.objects())
    {
        Collider* collider = object ? object->asCollider() : nullptr;
        if (collider)
        {
            scene->physics().bind(*collider);
        }
    }
}

} // namespace

Node* ParticleEmitter::acquireMeshNode(Scene& scene, Node& owner, Mesh& mesh)
{
    while (!m_meshFree.empty())
    {
        Node* pooled = m_meshFree.back();
        m_meshFree.pop_back();
        if (!pooled || !scene.isLive(pooled, pooled->generation()))
        {
            continue;
        }
        pooled->setActive(true);
        return pooled;
    }

    Node* created = scene.createEmptyNode(&owner, "ParticleMesh");
    if (!created)
    {
        return nullptr;
    }
    scene.noteRuntimeNode(created);
    auto gameObject = std::make_unique<GameObject>();
    gameObject->setMesh(&mesh);
    Material* material = m_materialId.empty() ? nullptr : scene.material(m_materialId);
    if (!material)
    {
        material = scene.untexturedMaterial();
    }
    if (material)
    {
        gameObject->addMaterial(material);
    }
    created->attach(std::move(gameObject));
    if (Collider* collider = scene.addCollider(created))
    {
        fitParticleCollider(*collider, m_meshCollider, mesh, m_meshId);
    }
    m_meshPool.push_back(created);
    return created;
}

void ParticleEmitter::syncMeshInstances(const Matrix4& world)
{
    const std::string stamp = m_meshId + "\n" + m_materialId + "\n" +
                              std::to_string(static_cast<int>(m_meshCollider));
    if (stamp != m_meshStamp)
    {
        for (Particle& particle : m_particles)
        {
            if (ownsMeshNode(particle.instance))
            {
                releaseInstance(particle);
            }
        }
        discardMeshPool();
        m_meshStamp = stamp;
        m_meshMiss.clear();
    }

    const bool want = m_renderMode == ParticleRenderMode::Mesh &&
                      m_meshCollider != ParticleMeshCollider::None && !m_meshId.empty() &&
                      runtimeInstancesAllowed();
    if (!want)
    {
        for (Particle& particle : m_particles)
        {
            if (ownsMeshNode(particle.instance))
            {
                releaseInstance(particle);
            }
        }
        return;
    }
    if (m_meshId == m_meshMiss)
    {
        return;
    }

    Node* owner = node();
    Scene* scene = owner ? owner->scene() : nullptr;
    if (!owner || !scene)
    {
        return;
    }
    m_boundScene = scene;
    Mesh* mesh = scene->mesh(m_meshId);
    if (!mesh)
    {
        m_meshMiss = m_meshId;
        return;
    }

    for (Particle& particle : m_particles)
    {
        if (particle.instance && !scene->isLive(particle.instance, particle.instanceGeneration))
        {
            particle.instance = nullptr;
            particle.instanceGeneration = 0;
            particle.bodyDrives = false;
        }
        if (particle.instance && !ownsMeshNode(particle.instance))
        {
            releaseInstance(particle);
        }
        if (!particle.instance)
        {
            Node* created = acquireMeshNode(*scene, *owner, *mesh);
            if (!created)
            {
                return;
            }
            particle.instance = created;
            particle.instanceGeneration = created->generation();
            particle.instanceBaseScale = {1.f, 1.f, 1.f};
            particle.instanceBaseRotation = quaternion::identity();
            particle.bodyDrives = subtreeHasDynamicBody(*created);
            placeInstance(particle, world, true);
            wakeColliders(*created);
            if (particle.bodyDrives)
            {
                const vector3 worldVel =
                    m_localSpace ? transformVector(world, particle.velocity) : particle.velocity;
                applyLaunchVelocity(*created, worldVel);
            }
        }
        else
        {
            placeInstance(particle, world, !particle.bodyDrives);
        }
    }
}

void ParticleEmitter::syncPrefabInstances(const Matrix4& world)
{
    if (m_renderMode != ParticleRenderMode::Prefab)
    {
        for (Particle& particle : m_particles)
        {
            if (particle.instance && !ownsMeshNode(particle.instance))
            {
                releaseInstance(particle);
            }
        }
        return;
    }
    const bool blocked = m_prefabId.empty() || m_prefabId == m_suppressedPrefab;
    if (blocked || !runtimeInstancesAllowed())
    {
        if (blocked)
        {
            for (Particle& particle : m_particles)
            {
                releaseInstance(particle);
            }
        }
        return;
    }
    if (m_prefabId == m_prefabMiss)
    {
        return;
    }
    Node* owner = node();
    Scene* scene = owner ? owner->scene() : nullptr;
    if (!owner || !scene)
    {
        return;
    }
    m_boundScene = scene;
    for (Particle& particle : m_particles)
    {
        if (particle.instance && !scene->isLive(particle.instance, particle.instanceGeneration))
        {
            particle.instance = nullptr;
            particle.instanceGeneration = 0;
            particle.bodyDrives = false;
        }
        if (!particle.instance)
        {
            const vector3 worldPos = toWorldPosition(world, particle.position);
            Node* created = scene->acquire(m_prefabId, owner, worldPos);
            if (!created)
            {
                // A pool with every node out gives one again later: only a prefab that
                // cannot be made is not asked for again.
                if (!poolFull(*scene, m_prefabId))
                {
                    m_prefabMiss = m_prefabId;
                }
                return;
            }
            scene->noteRuntimeNode(created);
            particle.instance = created;
            particle.instanceGeneration = created->generation();
            particle.instanceBaseScale = created->scale();
            particle.instanceBaseRotation = created->rotation();
            particle.bodyDrives = subtreeHasDynamicBody(*created);
            const std::string block = m_prefabId;
            const int depth = m_subEmitterDepth;
            eachEmitter(*created, [&](ParticleEmitter& emitter) {
                if (emitter.prefabId() == block)
                {
                    emitter.suppressPrefab(block);
                }
                emitter.setSubEmitterDepth(depth);
                emitter.restart();
            });
            placeInstance(particle, world, true);
            if (particle.bodyDrives)
            {
                const vector3 worldVel =
                    m_localSpace ? transformVector(world, particle.velocity) : particle.velocity;
                applyLaunchVelocity(*created, worldVel);
            }
        }
        else
        {
            placeInstance(particle, world, !particle.bodyDrives);
        }
    }
}

Node* ParticleEmitter::spawnSubEmitterAt(
    const std::string& prefabId,
    const vector3& worldPos,
    std::string& miss,
    const Particle* source,
    const Matrix4& world)
{
    if (prefabId.empty() || prefabId == miss || m_subEmitterDepth >= kMaxSubEmitterDepth)
    {
        return nullptr;
    }
    if (!runtimeInstancesAllowed() || m_effects.size() >= static_cast<std::size_t>(m_subEmitterLimit))
    {
        return nullptr;
    }
    Node* owner = node();
    Scene* scene = owner ? owner->scene() : nullptr;
    if (!owner || !scene)
    {
        return nullptr;
    }
    m_boundScene = scene;
    Node* created = scene->acquire(prefabId, owner, worldPos);
    if (!created)
    {
        // A pool with every node out gives one again later: only a prefab that cannot be
        // made is not asked for again.
        if (!poolFull(*scene, prefabId))
        {
            miss = prefabId;
        }
        return nullptr;
    }
    scene->noteRuntimeNode(created);
    vector3 inheritVel{};
    vector3 inheritColor{1.f, 1.f, 1.f};
    if (source)
    {
        if (m_subInheritVelocity > 0.f)
        {
            const vector3 v = m_localSpace ? transformVector(world, source->velocity) : source->velocity;
            inheritVel = v * m_subInheritVelocity;
        }
        if (m_subInheritColor)
        {
            inheritColor = source->color;
            if (m_colorOverLifetime.enabled)
            {
                const float t = std::min(1.f, source->age / std::max(source->lifetime, 0.001f));
                const vector3 g = m_colorOverLifetime.gradient.evaluate(t);
                inheritColor = {inheritColor.x * g.x, inheritColor.y * g.y, inheritColor.z * g.z};
            }
        }
    }
    const int depth = m_subEmitterDepth + 1;
    eachEmitter(*created, [&](ParticleEmitter& emitter) {
        emitter.setSubEmitterDepth(depth);
        emitter.setInheritedLaunch(inheritVel, inheritColor);
        emitter.restart();
    });
    m_effects.push_back(LiveEffect{created, created->generation()});
    return created;
}

void ParticleEmitter::followBirthEffect(Particle& particle, const Matrix4& world)
{
    if (!particle.birthEffect)
    {
        return;
    }
    Node* owner = node();
    Scene* scene = owner ? owner->scene() : m_boundScene;
    if (!owner || !scene || !scene->isLive(particle.birthEffect, particle.birthGeneration))
    {
        particle.birthEffect = nullptr;
        particle.birthGeneration = 0;
        return;
    }
    if (!m_birthFollow)
    {
        return;
    }
    const vector3 worldPos = toWorldPosition(world, particle.position);
    particle.birthEffect->setPosition(transformPoint(owner->worldMatrix().inverse(), worldPos));
}

void ParticleEmitter::endBirthEffect(Particle& particle)
{
    Node* effect = particle.birthEffect;
    const std::uint32_t generation = particle.birthGeneration;
    particle.birthEffect = nullptr;
    particle.birthGeneration = 0;
    if (!effect)
    {
        return;
    }
    Node* owner = node();
    Scene* scene = owner ? owner->scene() : m_boundScene;
    if (!scene || !scene->isLive(effect, generation))
    {
        return;
    }
    // Stop emitting; live particles fade out and reapSubEmitters removes the copy.
    eachEmitter(*effect, [](ParticleEmitter& emitter) { emitter.stop(); });
}

void ParticleEmitter::reapSubEmitters()
{
    Scene* scene = nullptr;
    if (Node* owner = node())
    {
        scene = owner->scene();
    }
    if (!scene)
    {
        scene = m_boundScene;
    }
    if (!scene)
    {
        m_effects.clear();
        return;
    }
    std::size_t index = 0;
    while (index < m_effects.size())
    {
        const LiveEffect& effect = m_effects[index];
        if (!scene->isLive(effect.node, effect.generation))
        {
            m_effects[index] = m_effects.back();
            m_effects.pop_back();
            continue;
        }
        if (emittersIdle(*effect.node))
        {
            const LiveEffect dying = effect;
            eachEmitter(*dying.node, [&](ParticleEmitter& emitter) { emitter.releaseRuntimeNodes(); });
            if (scene->isLive(dying.node, dying.generation))
            {
                scene->release(dying.node);
            }
            m_effects[index] = m_effects.back();
            m_effects.pop_back();
            continue;
        }
        ++index;
    }
}

void ParticleEmitter::restart()
{
    clearParticles();
    // Every source starts its emission again.
    m_sources.clear();
    m_sourceFree.clear();
    m_sourceOf.clear();
    // What the particles it had did is not for the emitters it feeds to begin from.
    m_treeEvents.clear();
    resetBurstSchedule();
    m_playElapsed = 0.f;
    m_stepRemainder = 0.f;
    m_delayLeft = m_startDelay;
    m_playing = true;
    reseedFromPolicy();
}

int ParticleEmitter::emitBurst(int count)
{
    if (count <= 0)
    {
        return 0;
    }
    // Once per session if play/restart/spawn has not seeded yet.
    // Timed bursts during a play already have a seed (one stream).
    if (!m_rngSeeded)
    {
        reseedFromPolicy();
    }
    Matrix4 world = Matrix4::identity();
    if (Node* owner = node())
    {
        world = owner->worldMatrix();
    }
    const int freeSlots = m_maxParticles - static_cast<int>(m_particles.size());
    const int toSpawn = std::min(count, std::max(0, freeSlots));
    for (int i = 0; i < toSpawn; ++i)
    {
        emitOne(world);
    }
    return toSpawn;
}

void ParticleEmitter::tickTimedBursts(float dt, const Matrix4& world)
{
    if (!m_playing || m_bursts.empty())
    {
        return;
    }
    if (m_burstFired.size() != m_bursts.size())
    {
        m_burstFired.assign(m_bursts.size(), 0);
    }
    m_burstElapsed += dt;
    for (std::size_t i = 0; i < m_bursts.size(); ++i)
    {
        const Burst& burst = m_bursts[i];
        if (m_burstElapsed + 1.0e-5f < burst.time)
        {
            // Sorted by time: later entries are not due yet.
            break;
        }
        int& fired = m_burstFired[i];
        while (burst.cycles <= 0 || fired < burst.cycles)
        {
            const float due = burst.time + static_cast<float>(fired) * burst.interval;
            if (m_burstElapsed + 1.0e-5f < due)
            {
                break;
            }
            // Equal ends and probability 1 do not consume the random stream.
            if (burst.probability < 1.f && rand01() >= burst.probability)
            {
                ++fired;
                continue;
            }
            int count = burst.countMin;
            if (burst.countMax > burst.countMin)
            {
                const int span = burst.countMax - burst.countMin + 1;
                count += std::min(span - 1, static_cast<int>(rand01() * static_cast<float>(span)));
            }
            const float lodScale = lodRateScale();
            if (lodScale != 1.f)
            {
                // A far level thins the burst as it thins the rate.
                count = static_cast<int>(std::ceil(static_cast<float>(count) * lodScale));
            }
            if (count <= 0)
            {
                ++fired;
                continue;
            }
            // Mark fired only on a real spawn. Pool full -> retry while due.
            if (m_emitSource >= 0)
            {
                // A source's burst is born where the source is, not at the node.
                const int before = static_cast<int>(m_particles.size());
                emitAt(world, count);
                if (static_cast<int>(m_particles.size()) == before)
                {
                    break;
                }
            }
            else if (emitBurst(count) <= 0)
            {
                break;
            }
            ++fired;
        }
    }
}

float ParticleEmitter::rand01()
{
    if (!m_rngSeeded)
    {
        reseedFromPolicy();
    }
    m_rng = m_rng * 1664525u + 1013904223u;
    return static_cast<float>((m_rng >> 8) & 0x00FFFFFFu) / 16777216.f;
}

float ParticleEmitter::randRange(float minValue, float maxValue)
{
    if (maxValue < minValue)
    {
        std::swap(minValue, maxValue);
    }
    return minValue + (maxValue - minValue) * rand01();
}

vector3 ParticleEmitter::localAimDirection() const
{
    const float lenSq = m_velocity.lengthSquared();
    if (lenSq > kEpsilon)
    {
        return m_velocity.normalized();
    }
    // Default aim matches the default velocity (0, 1.8, 0): local +Y.
    return {0.f, 1.f, 0.f};
}

vector3 ParticleEmitter::sampleLocalSpawn(const vector3& aimLocal)
{
    switch (m_shape)
    {
    case EmissionShape::Line:
        return {(rand01() - 0.5f) * m_lineLength, 0.f, 0.f};
    case EmissionShape::Sphere:
    {
        const float radius = std::max(0.f, m_sphereRadius);
        if (radius <= kEpsilon)
        {
            return {};
        }
        // Uniform in the ball: a cube sample longer than 1 is outside the
        // sphere, so it is drawn again. Radius is then u^(1/3).
        vector3 dir{0.f, 1.f, 0.f};
        float dirLenSq = 1.f;
        for (int attempt = 0; attempt < 64; ++attempt)
        {
            const vector3 sample{
                rand01() * 2.f - 1.f, rand01() * 2.f - 1.f, rand01() * 2.f - 1.f};
            const float lenSq = sample.lengthSquared();
            if (lenSq > 1.f)
            {
                continue;
            }
            dir = sample;
            dirLenSq = lenSq;
            break;
        }
        if (dirLenSq <= kEpsilon)
        {
            dir = {0.f, 1.f, 0.f};
        }
        else
        {
            dir = dir.normalized();
        }
        const float u = rand01();
        return dir * (radius * std::cbrt(u));
    }
    case EmissionShape::Box:
    {
        return {
            (rand01() * 2.f - 1.f) * std::max(0.f, m_boxExtents.x),
            (rand01() * 2.f - 1.f) * std::max(0.f, m_boxExtents.y),
            (rand01() * 2.f - 1.f) * std::max(0.f, m_boxExtents.z)};
    }
    case EmissionShape::Cone:
    {
        // Torch model: spawn at tip only. coneAngleDeg opens the velocity fan in emitOne;
        // coneLength / coneRadius are gizmo / authoring extent for that fan.
        (void)aimLocal;
        return {};
    }
    case EmissionShape::Circle:
    {
        const float arc = std::max(0.f, std::min(360.f, m_arcDeg)) * (kPi / 180.f);
        float along = 0.f;
        if (m_arcMode == CircleArcMode::Random)
        {
            along = rand01();
        }
        else if (m_arcMode == CircleArcMode::Step)
        {
            const std::uint32_t count = static_cast<std::uint32_t>(std::abs(m_arcSteps == 0 ? 1 : m_arcSteps));
            const std::uint32_t step = m_arcStep++ % count;
            along = static_cast<float>(m_arcSteps < 0 ? (count - step) % count : step) / static_cast<float>(count);
        }
        else
        {
            const float phase = m_playElapsed * m_arcSpeed;
            if (m_arcMode == CircleArcMode::Loop)
            {
                along = phase - std::floor(phase);
            }
            else
            {
                const float wave = std::fmod(std::fabs(phase), 2.f);
                along = wave <= 1.f ? wave : 2.f - wave;
            }
        }
        const float angle = along * arc;
        m_circleDir = {std::cos(angle), std::sin(angle), 0.f};
        // Even area between the inner rim (1 - thickness) and the outer one.
        const float inner = 1.f - std::max(0.f, std::min(1.f, m_radiusThickness));
        const float innerSq = inner * inner;
        const float r = std::max(0.f, m_circleRadius) * std::sqrt(innerSq + (1.f - innerSq) * rand01());
        return m_circleDir * r;
    }
    case EmissionShape::Point:
    default:
        return {};
    }
}

void ParticleEmitter::emitAt(const Matrix4& world, int count)
{
    for (int i = 0; i < count && static_cast<int>(m_particles.size()) < m_maxParticles; ++i)
    {
        emitOne(world);
    }
}

void ParticleEmitter::emitOne(const Matrix4& world)
{
    if (static_cast<int>(m_particles.size()) >= m_maxParticles)
    {
        return;
    }

    const vector3 origin{world.m[12], world.m[13], world.m[14]};
    const vector3 axisX{world.m[0], world.m[1], world.m[2]};
    const vector3 axisY{world.m[4], world.m[5], world.m[6]};
    const vector3 axisZ{world.m[8], world.m[9], world.m[10]};

    const vector3 aimLocal = localAimDirection();
    // Spawn first: Sphere/Box velocity is radial along the spawn offset.
    const vector3 localPos = sampleLocalSpawn(aimLocal);
    float speed = randRange(m_speedMin, m_speedMax);
    // Point/Cone: a single Speed is the launch, unless the velocity vector is longer.
    // (0, 12, 0) with Speed still at 1.8 must leave at 12, then scene gravity can arc it.
    // Speed 0 stays stopped so a cleared range is not revived by the default aim.
    const bool aimedShape =
        m_shape == EmissionShape::Point || m_shape == EmissionShape::Cone;
    if (aimedShape && speed > kEpsilon && std::fabs(m_speedMin - m_speedMax) <= 1.0e-4f)
    {
        const float aimLen = m_velocity.length();
        if (aimLen > speed)
        {
            speed = aimLen;
        }
    }

    // Shape implies velocity mode (no separate velocityMode JSON):
    // Cone: aim + coneAngleDeg fan. Sphere/Box: outward along spawn offset.
    // Point: aim * speed + anisotropic spread (Y * 0.35).
    vector3 localVel;
    if (m_shape == EmissionShape::Cone)
    {
        vector3 dir = aimLocal;
        const float halfAngle = std::max(0.f, m_coneAngleDeg) * (kPi / 180.f);
        if (halfAngle > kEpsilon)
        {
            const vector3 tangent = orthonormalPerpendicular(aimLocal);
            const vector3 bitangent = cross(aimLocal, tangent);
            const float cosMax = std::cos(halfAngle);
            const float cosTheta = 1.f - rand01() * (1.f - cosMax);
            const float sinTheta = std::sqrt(std::max(0.f, 1.f - cosTheta * cosTheta));
            const float phi = rand01() * (2.f * kPi);
            dir = aimLocal * cosTheta + tangent * (std::cos(phi) * sinTheta) +
                  bitangent * (std::sin(phi) * sinTheta);
            if (dir.lengthSquared() > kEpsilon)
            {
                dir = dir.normalized();
            }
        }
        localVel = dir * speed;
    }
    else if (m_shape == EmissionShape::Circle)
    {
        localVel = m_circleDir * speed;
    }
    else if (m_shape == EmissionShape::Sphere || m_shape == EmissionShape::Box)
    {
        vector3 dir = localPos;
        if (dir.lengthSquared() > kEpsilon)
        {
            dir = dir.normalized();
        }
        else
        {
            // Center sample (zero radius / origin): pick a random unit direction.
            dir = {rand01() * 2.f - 1.f, rand01() * 2.f - 1.f, rand01() * 2.f - 1.f};
            if (dir.lengthSquared() <= kEpsilon)
            {
                dir = {0.f, 1.f, 0.f};
            }
            else
            {
                dir = dir.normalized();
            }
        }
        localVel = dir * speed;
    }
    else
    {
        // Point (default): a fountain — aim + anisotropic spread.
        const vector3 aimed = aimLocal * speed;
        localVel = {
            aimed.x + (rand01() * 2.f - 1.f) * m_spread,
            aimed.y + (rand01() * 2.f - 1.f) * m_spread * 0.35f,
            aimed.z + (rand01() * 2.f - 1.f) * m_spread};
    }

    if (m_velocityRangeMin.lengthSquared() > 0.f || m_velocityRangeMax.lengthSquared() > 0.f)
    {
        localVel += vector3{
            randRange(m_velocityRangeMin.x, m_velocityRangeMax.x),
            randRange(m_velocityRangeMin.y, m_velocityRangeMax.y),
            randRange(m_velocityRangeMin.z, m_velocityRangeMax.z)};
    }

    Particle particle;
    if (m_localSpace)
    {
        // Store in simulation (local) space; submit transforms by current world.
        particle.position = localPos;
        particle.velocity = localVel;
    }
    else
    {
        particle.position = origin + axisX * localPos.x + axisY * localPos.y + axisZ * localPos.z;
        particle.velocity = axisX * localVel.x + axisY * localVel.y + axisZ * localVel.z;
    }
    const Source* source = m_emitSource >= 0 && static_cast<std::size_t>(m_emitSource) < m_sources.size()
                               ? &m_sources[static_cast<std::size_t>(m_emitSource)]
                               : nullptr;
    if (source)
    {
        particle.source = m_emitSource;
        particle.velocity += source->velocity * m_link.inheritVelocity;
    }
    if (m_inheritedVelocity.lengthSquared() > 0.f)
    {
        // A sub-emitter copy adds a share of its parent particle velocity (world).
        particle.velocity += m_localSpace ? transformVector(world.inverse(), m_inheritedVelocity)
                                          : m_inheritedVelocity;
    }
    particle.lifetime = std::max(0.05f, randRange(m_lifetimeMin, m_lifetimeMax));
    if (m_size3D)
    {
        const float pick = rand01();
        const vector3 span = m_size3DMax - m_size3DMin;
        particle.size3 = {
            std::max(0.f, m_size3DMin.x + span.x * pick),
            std::max(0.f, m_size3DMin.y + span.y * pick),
            std::max(0.f, m_size3DMin.z + span.z * pick)};
        particle.size = std::max(particle.size3.x, particle.size3.y);
    }
    else
    {
        particle.size = std::max(0.f, randRange(m_sizeMin, m_sizeMax));
        particle.size3 = {particle.size, particle.size, particle.size};
    }
    particle.frameStart = m_startFrame;
    if (m_startFrameMax > m_startFrame)
    {
        const int span = m_startFrameMax - m_startFrame + 1;
        particle.frameStart += std::min(span - 1, static_cast<int>(rand01() * static_cast<float>(span)));
    }
    vector3 startColor = m_color;
    if (m_colorRandom)
    {
        const float mix = rand01();
        startColor = m_color + (m_colorMax - m_color) * mix;
    }
    particle.color = {
        startColor.x * m_inheritedColor.x, startColor.y * m_inheritedColor.y, startColor.z * m_inheritedColor.z};
    if (m_flipU > 0.f)
    {
        particle.flipped = rand01() < m_flipU;
    }
    // Drawn only when a module asks: an emitter with none does not consume the random stream.
    if (usesRandomCurves())
    {
        particle.pick = rand01();
    }
    particle.alphaStart = m_alphaStart;
    if (m_alphaRandom)
    {
        particle.alphaStart = m_alphaStart + (m_alphaMax - m_alphaStart) * rand01();
    }
    if (source)
    {
        // Birth: what the source is now stays with the particle. Always is read as drawn.
        if (m_link.scale == Inherit::Birth)
        {
            particle.size *= source->scale;
            particle.size3 = particle.size3 * source->scale;
        }
        if (m_link.color == Inherit::Birth)
        {
            particle.color = {
                particle.color.x * source->color.x,
                particle.color.y * source->color.y,
                particle.color.z * source->color.z};
            particle.alphaStart *= source->alpha;
        }
    }
    // Post aim+spread |vel| in sim space (world when !localSpace so node scale is in).
    // spawnDir from same vector so Constant 1 velocity OL == off under non-1 scale.
    particle.spawnSpeed = particle.velocity.length();
    if (particle.velocity.lengthSquared() > kEpsilon)
    {
        particle.spawnDir = particle.velocity.normalized();
    }
    else
    {
        particle.spawnDir = {0.f, 1.f, 0.f};
    }
    // Equal ends stay put and do not consume the emitter random stream.
    if (m_rotationMin == m_rotationMax)
    {
        particle.angle = m_rotationMin;
    }
    else
    {
        particle.angle = randRange(m_rotationMin, m_rotationMax);
    }
    particle.noisePhase = randRange(0.f, 64.f);
    // These modules draw only when they are on: an emitter without them does not consume the
    // random stream.
    if (m_accelerationRangeMin.lengthSquared() > 0.f || m_accelerationRangeMax.lengthSquared() > 0.f)
    {
        const vector3 local{
            randRange(m_accelerationRangeMin.x, m_accelerationRangeMax.x),
            randRange(m_accelerationRangeMin.y, m_accelerationRangeMax.y),
            randRange(m_accelerationRangeMin.z, m_accelerationRangeMax.z)};
        particle.acceleration = m_localSpace ? local : axisX * local.x + axisY * local.y + axisZ * local.z;
    }
    if (!m_localSpace)
    {
        particle.frameX = axisX;
        particle.frameY = axisY;
        particle.frameZ = axisZ;
        particle.framed = source && source->spatial && m_link.rotation != Inherit::Never;
    }
    if (m_rotation3D.enabled)
    {
        const auto drawn = [&](const vector3& low, const vector3& high) {
            return vector3{
                low.x == high.x ? low.x : randRange(low.x, high.x),
                low.y == high.y ? low.y : randRange(low.y, high.y),
                low.z == high.z ? low.z : randRange(low.z, high.z)};
        };
        particle.turnStart = drawn(m_rotation3D.startMin, m_rotation3D.startMax);
        particle.turnVelocity = drawn(m_rotation3D.velocityMin, m_rotation3D.velocityMax);
        particle.turnAcceleration = drawn(m_rotation3D.accelerationMin, m_rotation3D.accelerationMax);
        if (m_rotation3D.aboutAxis)
        {
            const vector3 axis = drawn(m_rotation3D.axisMin, m_rotation3D.axisMax);
            particle.turnAxis = axis.lengthSquared() > kEpsilon ? axis.normalized() : vector3{0.f, 1.f, 0.f};
        }
    }
    particle.serial = m_nextSerial++;
    m_particles.push_back(particle);
    if (m_trail.enabled)
    {
        m_trails.push_back(seedTrail(m_particles.back()));
    }
    if (!m_birthPrefab.empty())
    {
        Particle& born = m_particles.back();
        const vector3 worldPos = toWorldPosition(world, born.position);
        if (Node* effect = spawnSubEmitterAt(m_birthPrefab, worldPos, m_birthMiss, &born, world))
        {
            born.birthEffect = effect;
            born.birthGeneration = effect->generation();
        }
    }
}

void ParticleEmitter::update(float dt, const Matrix4& world)
{
    if (Node* owner = node())
    {
        if (Scene* scene = owner->scene())
        {
            m_boundScene = scene;
        }
    }
    if (runtimeInstancesAllowed())
    {
        reapSubEmitters();
    }
    // Nobody sees it, nothing depends on it, and in two lifetimes none of its particles came
    // near the view: it waits as it is (submit says when it is seen again, so it starts one
    // frame after it comes into view).
    const bool unseen = m_unseen && holdsUnseen();
    if (unseen && m_reachUnseen && m_unseenTime >= std::max(0.5f, 2.f * std::max(m_lifetimeMin, m_lifetimeMax)))
    {
        return;
    }
    if (m_paused)
    {
        // Held as it is, but for the steps asked for one at a time.
        if (m_pausedStep <= 0.f)
        {
            return;
        }
        dt = m_pausedStep;
        m_pausedStep = 0.f;
    }
    else
    {
        m_pausedStep = 0.f;
        dt *= m_simulationSpeed;
    }
    if (dt < 0.f)
    {
        dt = 0.f;
    }
    if (unseen)
    {
        m_unseenTime += dt;
    }
    m_secondClock = std::fmod(m_secondClock + dt, 3600.f);
    // Same incoming cap as PhysicsWorld::step. One slice of 0.1 s runs now.
    // The rest stays on the emitter and the next update calls finish it.
    if (dt > 0.25f)
    {
        dt = 0.25f;
    }
    m_stepRemainder += dt;
    dt = m_stepRemainder;
    if (dt > 0.1f)
    {
        dt = 0.1f;
    }
    m_stepRemainder -= dt;

    if (ParticleEmitter* feeder = parentEmitter())
    {
        if (m_localSpace)
        {
            setLocalSpace(false);
        }
        emitFromSources(dt, *feeder, world);
    }
    else
    {
        if (!m_sources.empty())
        {
            dropSources();
        }
        emitStep(dt, world);
    }
    simulate(dt, world);
}

void ParticleEmitter::emitStep(float dt, const Matrix4& world)
{
    // Waiting for the start delay: the emitter's clock has not begun, so nothing is born
    // and no burst is due. The part of the step left when the wait ends is emitted from.
    bool emitting = m_playing;
    float emitDt = dt;
    if (emitting && m_delayLeft > 0.f)
    {
        m_delayLeft -= dt;
        emitting = m_delayLeft <= 0.f;
        emitDt = emitting ? -m_delayLeft : 0.f;
        m_delayLeft = std::max(0.f, m_delayLeft);
    }
    bool stopAfterEmit = false;
    if (emitting)
    {
        m_playElapsed += emitDt;
        if (m_playMode == ParticlePlayMode::Once)
        {
            const float onceDur = (m_duration < 0.01f) ? 0.01f : m_duration;
            if (m_playElapsed >= onceDur)
            {
                // Stop after this frame's spawn so Once still emits on the ending frame
                // (onceDur floor 0.01 can be < one dt).
                stopAfterEmit = true;
            }
        }
        else if (m_duration > 0.f)
        {
            // Loop with finite duration: wrap emitter clock and re-arm bursts each cycle.
            // After wrap, only the post-wrap remainder drives emit/bursts so the burst
            // clock stays aligned with playElapsed (full dt after reset would run ahead).
            if (m_playElapsed >= m_duration)
            {
                // One reset matches a wrap loop: resetBurstSchedule only clears the
                // burst clock. A loop hangs when duration is tiny and elapsed is large.
                m_playElapsed = std::fmod(m_playElapsed, m_duration);
                resetBurstSchedule();
                emitDt = m_playElapsed;
            }
        }
        // Loop + duration<=0: infinite emit.
    }

    if (emitting)
    {
        m_spawnAcc += m_rate * lodRateScale() * emitDt;
        while (m_spawnAcc >= 1.f && static_cast<int>(m_particles.size()) < m_maxParticles)
        {
            emitOne(world);
            m_spawnAcc -= 1.f;
        }
        if (static_cast<int>(m_particles.size()) >= m_maxParticles)
        {
            m_spawnAcc = 0.f;
        }
        tickTimedBursts(emitDt, world);
        if (stopAfterEmit)
        {
            stop();
        }
    }
}

void ParticleEmitter::simulate(float dt, const Matrix4& world)
{
    const bool prefabMotion = m_renderMode == ParticleRenderMode::Prefab;
    // Sphere, box, and capsule are dynamic. Jolt has the scene gravity.
    // The emitter gravity and the raycast collide stay on None and on a static mesh.
    const bool joltDrives = m_renderMode == ParticleRenderMode::Mesh && !m_meshId.empty() &&
                            (m_meshCollider == ParticleMeshCollider::Sphere ||
                             m_meshCollider == ParticleMeshCollider::Box ||
                             m_meshCollider == ParticleMeshCollider::Capsule);

    PhysicsWorld* physics = nullptr;
    vector3 sceneGravity{};
    if (m_collide && !prefabMotion)
    {
        if (Node* owner = node())
        {
            if (Scene* scene = owner->scene())
            {
                physics = &scene->physics();
                sceneGravity = physics->gravity();
                if (m_localSpace)
                {
                    // Direction only. Translating the gravity vector would add the node origin.
                    sceneGravity = transformVector(world.inverse(), sceneGravity);
                }
            }
        }
    }

    if (prefabMotion)
    {
        m_trails.clear();
        m_orphanTrails.clear();
    }
    else
    {
        ensureTrailSlots();
    }

    // The kill rule is in the space of the node while the particles are in the scene's.
    const bool killNeedsInverse =
        m_killRule.shape != KillShape::None && !m_killRule.worldSpace && !m_localSpace;
    const Matrix4 killInverse = killNeedsInverse ? world.inverse() : Matrix4::identity();
    forcesInSim(world, m_forcesInSim);
    // The collisions and deaths of this step, for the emitters fed by them.
    const unsigned eventsWanted = eventsFedOn();
    if (eventsWanted != 0 || !m_treeEvents.empty())
    {
        m_treeEvents.clear();
        ++m_treeEventStamp;
    }
    const bool forced = !m_forcesInSim.empty() && !prefabMotion && !joltDrives;
    const bool ownAcceleration =
        !prefabMotion && !joltDrives &&
        (m_accelerationRangeMin.lengthSquared() > 0.f || m_accelerationRangeMax.lengthSquared() > 0.f);

    for (std::size_t i = 0; i < m_particles.size();)
    {
        Particle& particle = m_particles[i];
        particle.age += dt;
        // Drop last frame's offset so the ballistic step sees the clean position.
        particle.position -= particle.noiseOffset;
        particle.noiseOffset = {};
        particle.noiseSize = 1.f;
        const vector3 pathBefore = particle.pathOffset;
        particle.position -= particle.pathOffset;
        particle.pathOffset = {};
        particle.pathVelocity = {};
        if (particle.source >= 0)
        {
            carryWithSource(particle);
        }
        const float t = std::min(1.f, particle.age / std::max(particle.lifetime, 0.001f));

        if (!prefabMotion && !joltDrives && physics)
        {
            // Keep the launch (and any bounce). Scene gravity is added; it does not replace
            // velocity. Velocity-over-lifetime would overwrite the bounce on the next frame.
            particle.velocity += sceneGravity * dt;
        }
        else if (!prefabMotion && !joltDrives && m_velocityOverLifetime.enabled)
        {
            // Speed mod: vel = spawnDir * spawnSpeed * mod(t) + gravity*age so Constant 1 matches off.
            const float mod = m_velocityOverLifetime.curve.evaluate(t, modulePick(particle, 4));
            particle.velocity = particle.spawnDir * (particle.spawnSpeed * mod);
            if (m_gravityEnabled)
            {
                particle.velocity.y -= m_gravity * particle.age;
            }
            if (ownAcceleration)
            {
                particle.forceVelocity += particle.acceleration * dt;
            }
            if (forced)
            {
                applyForces(particle, m_forcesInSim, t, dt, true);
            }
            if (forced || ownAcceleration)
            {
                particle.velocity += particle.forceVelocity;
            }
        }
        else if (!prefabMotion && !joltDrives && m_gravityEnabled)
        {
            // Gravity in simulation space (local -Y when localSpace).
            particle.velocity.y -= m_gravity * dt;
        }

        if (ownAcceleration && (physics || !m_velocityOverLifetime.enabled))
        {
            particle.velocity += particle.acceleration * dt;
        }
        if (forced && (physics || !m_velocityOverLifetime.enabled))
        {
            applyForces(particle, m_forcesInSim, t, dt, false);
        }

        if (!prefabMotion && !joltDrives)
        {
            limitParticleVelocity(particle, t, dt);
        }

        if (!prefabMotion && m_rotationOverLifetime.enabled)
        {
            particle.angle += m_rotationOverLifetime.curve.evaluate(t, modulePick(particle, 5)) * dt;
        }

        bool hit = false;
        // Where it touched, which is not where the step leaves it: it bounces or slides on
        // for what is left of the step.
        vector3 touchedAt;
        if (!prefabMotion && !joltDrives && physics)
        {
            hit = integrateCollision(particle, dt, *physics, world, &touchedAt);
        }
        else
        {
            particle.position += particle.velocity * dt;
        }
        if (!prefabMotion && m_path.enabled)
        {
            const vector3 along{
                m_path.x.evaluate(t, modulePick(particle, 33)), m_path.y.evaluate(t, modulePick(particle, 34)),
                m_path.z.evaluate(t, modulePick(particle, 35))};
            particle.pathOffset = m_localSpace ? along
                                               : particle.frameX * along.x + particle.frameY * along.y +
                                                     particle.frameZ * along.z;
            // A particle born in this step has no place before to measure a speed from.
            if (dt > 1.0e-6f && particle.age > dt)
            {
                particle.pathVelocity = (particle.pathOffset - pathBefore) * (1.f / dt);
            }
            particle.position += particle.pathOffset;
        }
        if (!prefabMotion && m_noise.enabled && m_noise.strength != 0.f)
        {
            const float freq = std::max(m_noise.frequency, 0.0001f);
            float amp = m_noise.strength;
            if (m_noise.damping)
            {
                amp /= freq;
            }
            const vector3 sample = particle.position * freq +
                                   vector3{particle.noisePhase, m_noise.scrollSpeed * particle.age, 0.f};
            const vector3 n = noiseVector(sample, m_noise.octaves, m_noise.quality);
            if (m_noise.positionAmount != 0.f)
            {
                particle.noiseOffset = n * (amp * m_noise.positionAmount);
                particle.position += particle.noiseOffset;
            }
            if (m_noise.rotationAmount != 0.f)
            {
                particle.angle += n.x * amp * m_noise.rotationAmount * dt;
            }
            if (m_noise.sizeAmount != 0.f)
            {
                particle.noiseSize = std::max(0.f, 1.f + n.x * amp * m_noise.sizeAmount);
            }
        }
        if (!prefabMotion && m_trail.enabled && i < m_trails.size())
        {
            noteTrail(particle, m_trails[i], dt);
        }
        vector3 effectPos = toWorldPosition(world, particle.position);
        if (particle.instance)
        {
            const Matrix4& placed = particle.instance->worldMatrix();
            effectPos = {placed.m[12], placed.m[13], placed.m[14]};
        }
        if (hit && !particle.contact)
        {
            spawnSubEmitterAt(m_collisionPrefab, effectPos, m_collisionMiss, &particle, world);
            if ((eventsWanted & (1u << static_cast<unsigned>(Feed::Collision))) != 0)
            {
                noteTreeEvent(Feed::Collision, particle, touchedAt, world, t);
            }
        }
        particle.contact = hit;
        if (hit && m_dieOnCollision)
        {
            // Where it touched is where it dies, as old as it is: what begins at its
            // death takes its colour and size of now, not those of the end of its life.
            particle.killed = true;
            effectPos = touchedAt;
        }
        if (m_killRule.shape != KillShape::None && killedByRule(particle, world, killInverse))
        {
            particle.age = particle.lifetime;
            particle.killed = true;
        }
        if (particle.killed || (particle.age >= particle.lifetime && !m_immortal))
        {
            if ((eventsWanted & (1u << static_cast<unsigned>(Feed::Death))) != 0)
            {
                // How far through its life it was in this step: a kill rule above set
                // its age to the end.
                noteTreeEvent(Feed::Death, m_particles[i], effectPos, world, t);
            }
            endBirthEffect(m_particles[i]);
            spawnSubEmitterAt(m_deathPrefab, effectPos, m_deathMiss, &m_particles[i], world);
            retireParticle(i);
            continue;
        }
        followBirthEffect(m_particles[i], world);
        ++i;
    }
    if (!prefabMotion && m_trail.enabled)
    {
        for (ParticleTrail& trail : m_orphanTrails)
        {
            ageTrail(trail, dt);
        }
        m_orphanTrails.erase(
            std::remove_if(
                m_orphanTrails.begin(),
                m_orphanTrails.end(),
                [](const ParticleTrail& trail) { return trail.count <= 0; }),
            m_orphanTrails.end());
    }
    syncMeshInstances(world);
    syncPrefabInstances(world);
}

int ParticleEmitter::trailPointCount(int index) const
{
    if (index < 0 || static_cast<std::size_t>(index) >= m_trails.size())
    {
        return 0;
    }
    return m_trails[static_cast<std::size_t>(index)].count;
}

int ParticleEmitter::orphanTrailCount() const
{
    return static_cast<int>(m_orphanTrails.size());
}

void ParticleEmitter::resolveDrawSurface(std::string& shader, Texture*& texture) const
{
    shader = m_shader.empty() ? std::string("particle") : m_shader;
    if (m_materialId.empty())
    {
        return;
    }
    const Node* owner = node();
    const Scene* scene = owner ? owner->scene() : m_boundScene;
    if (!scene)
    {
        return;
    }
    const Material* material = scene->material(m_materialId);
    if (!material)
    {
        return;
    }
    if (!material->shader().empty())
    {
        shader = material->shader();
    }
    if (material->albedo())
    {
        texture = material->albedo();
    }
}

// The colour and alpha a particle is drawn with at t of its life: every way of drawing it
// (cards, meshes, trails) asks here.
void ParticleEmitter::particleColor(const Particle& particle, float t, vector3& rgb, float& alpha) const
{
    rgb = particle.color;
    float alphaMul =
        m_alphaOverLifetime.enabled ? m_alphaOverLifetime.curve.evaluate(t, modulePick(particle, 3)) : 1.f;
    if (m_colorOverLifetime.enabled)
    {
        vector3 graded = m_colorOverLifetime.gradient.evaluate(t);
        float gradedAlpha = m_colorOverLifetime.gradient.evaluateAlpha(t);
        if (m_colorOverLifetime.random)
        {
            const float pick = modulePick(particle, 22);
            graded = graded + (m_colorOverLifetime.gradientMax.evaluate(t) - graded) * pick;
            gradedAlpha += (m_colorOverLifetime.gradientMax.evaluateAlpha(t) - gradedAlpha) * pick;
        }
        rgb = {rgb.x * graded.x, rgb.y * graded.y, rgb.z * graded.z};
        alphaMul *= gradedAlpha;
    }
    alpha = particle.alphaStart * alphaMul;
    if (particle.source >= 0 && m_link.color == Inherit::Always &&
        static_cast<std::size_t>(particle.source) < m_sources.size())
    {
        const Source& source = m_sources[static_cast<std::size_t>(particle.source)];
        rgb = {rgb.x * source.color.x, rgb.y * source.color.y, rgb.z * source.color.z};
        alpha *= source.alpha;
    }
}

float ParticleEmitter::cameraFade(const Matrix4& view, const Matrix4& nodeWorld, const Particle& particle) const
{
    if (m_cameraFadeFar <= m_cameraFadeNear)
    {
        return 1.f;
    }
    const float ahead = std::fabs(viewSpaceZ(view, toWorldPosition(nodeWorld, particle.position)));
    return std::max(0.f, std::min(1.f, (ahead - m_cameraFadeNear) / (m_cameraFadeFar - m_cameraFadeNear)));
}

void ParticleEmitter::particleAppearance(const Particle& particle, float& size, vector3& rgb, float& alpha) const
{
    const float t = std::min(1.f, particle.age / std::max(particle.lifetime, 0.001f));
    const float sizeMul =
        m_sizeOverLifetime.enabled ? m_sizeOverLifetime.curve.evaluate(t, modulePick(particle, 0)) : 1.f;
    size = particle.size * sizeMul * particle.noiseSize * sourceGrowth(particle);
    particleColor(particle, t, rgb, alpha);
    if (!m_trail.inheritParticleColor)
    {
        rgb = m_color;
        alpha = m_alphaStart;
    }
}

ParticleEmitter::ParticleTrail ParticleEmitter::seedTrail(const Particle& particle) const
{
    ParticleTrail trail;
    float size = particle.size;
    vector3 rgb = particle.color;
    float alpha = particle.alphaStart;
    particleAppearance(particle, size, rgb, alpha);
    trail.points[0] = TrailPoint{particle.position, 0.f, size, rgb, alpha};
    trail.count = 1;
    trail.lastDrop = particle.position;
    trail.hasDrop = true;
    return trail;
}

void ParticleEmitter::ensureTrailSlots()
{
    if (!m_trail.enabled)
    {
        m_trails.clear();
        m_orphanTrails.clear();
        return;
    }
    if (m_trails.size() > m_particles.size())
    {
        m_trails.resize(m_particles.size());
    }
    while (m_trails.size() < m_particles.size())
    {
        m_trails.push_back(seedTrail(m_particles[m_trails.size()]));
    }
}

void ParticleEmitter::ageTrail(ParticleTrail& trail, float dt)
{
    int kept = 0;
    for (int i = 0; i < trail.count; ++i)
    {
        trail.points[i].age += dt;
        if (trail.points[i].age <= m_trail.lifetime)
        {
            trail.points[kept++] = trail.points[i];
        }
    }
    trail.count = kept;
}

void ParticleEmitter::noteTrail(const Particle& particle, ParticleTrail& trail, float dt)
{
    ageTrail(trail, dt);
    const float minDistance = m_trail.minVertexDistance;
    const vector3 delta = particle.position - trail.lastDrop;
    if (trail.hasDrop && delta.lengthSquared() < minDistance * minDistance)
    {
        return;
    }
    if (trail.count >= kMaxTrailPoints)
    {
        for (int i = 1; i < trail.count; ++i)
        {
            trail.points[i - 1] = trail.points[i];
        }
        --trail.count;
    }
    float size = particle.size;
    vector3 rgb = particle.color;
    float alpha = particle.alphaStart;
    particleAppearance(particle, size, rgb, alpha);
    trail.points[trail.count++] = TrailPoint{particle.position, 0.f, size, rgb, alpha};
    trail.lastDrop = particle.position;
    trail.hasDrop = true;
}

void ParticleEmitter::retireParticle(std::size_t index)
{
    if (index >= m_particles.size())
    {
        return;
    }
    if (m_trail.enabled && m_trails.size() == m_particles.size())
    {
        if (!m_trail.dieWithParticles && m_trails[index].count > 0)
        {
            m_orphanTrails.push_back(m_trails[index]);
        }
        const std::size_t last = m_trails.size() - 1;
        if (index != last)
        {
            m_trails[index] = std::move(m_trails[last]);
        }
        m_trails.pop_back();
    }
    releaseInstance(m_particles[index]);
    const std::size_t last = m_particles.size() - 1;
    if (index != last)
    {
        m_particles[index] = std::move(m_particles[last]);
    }
    m_particles.pop_back();
}

bool ParticleEmitter::integrateCollision(
    Particle& particle, float dt, PhysicsWorld& physics, const Matrix4& world, vector3* touched)
{
    // Radius keeps the billboard center off the surface. Head-on, contact is hit.t - radius.
    // On a diagonal the same gap is measured along the normal so the sphere does not sink.
    constexpr float kSkin = 0.001f;
    constexpr int kMaxSubsteps = 4;
    bool contact = false;
    float radius = std::max(0.01f, particle.size * 0.5f);

    vector3 pos = particle.position;
    vector3 vel = particle.velocity;
    if (m_localSpace)
    {
        const float sx = vector3{world.m[0], world.m[1], world.m[2]}.length();
        const float sy = vector3{world.m[4], world.m[5], world.m[6]}.length();
        const float sz = vector3{world.m[8], world.m[9], world.m[10]}.length();
        radius = std::max(0.01f, radius * std::max(sx, std::max(sy, sz)));
        pos = toWorldPosition(world, particle.position);
        vel = transformVector(world, particle.velocity);
    }

    float timeLeft = dt;
    for (int step = 0; step < kMaxSubsteps && timeLeft > kEpsilon; ++step)
    {
        const vector3 delta = vel * timeLeft;
        const float dist = delta.length();
        if (dist <= kEpsilon)
        {
            break;
        }
        const vector3 dir = delta / dist;
        PhysicsHit hit;
        // The extra radius catches a surface the center has not reached yet.
        const bool cast = physics.raycast(pos, dir, dist + radius, hit, kLayerAll, nullptr, true);
        if (!cast || !hit.hit)
        {
            pos += delta;
            break;
        }

        vector3 normal = hit.normal;
        if (normal.lengthSquared() <= kEpsilon)
        {
            normal = -dir;
        }
        else
        {
            normal = normal.normalized();
        }
        const float into = -dot(dir, normal);
        if (into < 1.0e-4f)
        {
            // Backface. Do not stop the center on the far side of a volume.
            pos += delta;
            break;
        }

        const float centerTravel = hit.t - radius / into;
        if (centerTravel >= dist)
        {
            pos += delta;
            break;
        }

        const bool first = !contact;
        contact = true;
        if (centerTravel > 0.f)
        {
            pos += dir * centerTravel;
            pos += normal * kSkin;
        }
        else
        {
            const float currentDist = hit.t * into;
            const float overlap = radius - currentDist;
            pos += normal * ((overlap > 0.f ? overlap : 0.f) + kSkin);
        }
        if (first && touched)
        {
            *touched = pos;
        }

        // Collision: the surface normal is the only collider input.
        // Bounce scales the reflected normal speed. Dampen scales what remains.
        const float vn = dot(vel, normal);
        if (vn < 0.f)
        {
            const vector3 normalVelocity = normal * vn;
            const vector3 tangent = vel - normalVelocity;
            const vector3 bouncedNormal = -normalVelocity * m_bounce;
            vel = (tangent + bouncedNormal) * (1.f - m_dampen);
        }

        const float consumed = centerTravel > 0.f ? centerTravel / dist : 0.f;
        timeLeft *= (1.f - std::min(1.f, consumed));
    }

    if (m_localSpace)
    {
        const Matrix4 toSim = world.inverse();
        particle.position = transformPoint(toSim, pos);
        particle.velocity = transformVector(toSim, vel);
    }
    else
    {
        particle.position = pos;
        particle.velocity = vel;
    }
    return contact;
}

vector3 ParticleEmitter::sizeScale(const Particle& particle) const
{
    vector3 mul{1.f, 1.f, 1.f};
    if (m_sizeOverLifetime.enabled)
    {
        const float t = std::min(1.f, particle.age / std::max(particle.lifetime, 0.001f));
        const float x = m_sizeOverLifetime.curve.evaluate(t, modulePick(particle, 0));
        mul = {x, x, x};
        if (m_sizeSeparateAxes)
        {
            mul.y = m_sizeOverLifetimeY.curve.evaluate(t, modulePick(particle, 1));
            mul.z = m_sizeOverLifetimeZ.curve.evaluate(t, modulePick(particle, 2));
        }
    }
    const float n = particle.noiseSize * sourceGrowth(particle);
    return {particle.size3.x * mul.x * n, particle.size3.y * mul.y * n, particle.size3.z * mul.z * n};
}

void ParticleEmitter::limitParticleVelocity(Particle& particle, float t, float dt) const
{
    if (!m_limitVelocity.enabled || dt <= 0.f)
    {
        return;
    }
    const float limit = std::max(0.f, m_limitVelocity.limit.evaluate(t, modulePick(particle, 6)));
    const float speed = particle.velocity.length();
    if (speed > limit && speed > kEpsilon)
    {
        // Dampen is the share removed per 1/30 s, scaled to this step.
        const float dampen = std::max(0.f, std::min(1.f, m_limitVelocity.dampen));
        const float k = dampen >= 1.f ? 1.f : 1.f - std::pow(1.f - dampen, dt * 30.f);
        const vector3 target = particle.velocity * (limit / speed);
        particle.velocity = particle.velocity + (target - particle.velocity) * k;
    }
    if (m_limitVelocity.drag > 0.f)
    {
        particle.velocity = particle.velocity * std::max(0.f, 1.f - m_limitVelocity.drag * dt);
    }
}

void ParticleEmitter::setParentParticles(ParentParticles link)
{
    link.inheritVelocity = std::max(0.f, std::min(1.f, link.inheritVelocity));
    const bool was = m_link.enabled;
    m_link = link;
    if (was && !m_link.enabled)
    {
        dropSources();
    }
}

const char* ParticleEmitter::inheritName(Inherit inherit)
{
    switch (inherit)
    {
    case Inherit::Birth:
        return "birth";
    case Inherit::Always:
        return "always";
    case Inherit::Never:
    default:
        return "never";
    }
}

bool ParticleEmitter::inheritFromName(const std::string& name, Inherit& inherit)
{
    if (name == "never")
    {
        inherit = Inherit::Never;
        return true;
    }
    if (name == "birth")
    {
        inherit = Inherit::Birth;
        return true;
    }
    if (name == "always")
    {
        inherit = Inherit::Always;
        return true;
    }
    return false;
}

const char* ParticleEmitter::feedName(Feed feed)
{
    switch (feed)
    {
    case Feed::Collision:
        return "collision";
    case Feed::Death:
        return "death";
    case Feed::Life:
    default:
        return "life";
    }
}

bool ParticleEmitter::feedFromName(const std::string& name, Feed& feed)
{
    if (name == "life")
    {
        feed = Feed::Life;
        return true;
    }
    if (name == "collision")
    {
        feed = Feed::Collision;
        return true;
    }
    if (name == "death")
    {
        feed = Feed::Death;
        return true;
    }
    return false;
}

void ParticleEmitter::setSubEmitterLimit(int copies)
{
    m_subEmitterLimit = std::max(1, std::min(copies, kMaxSubEmitterLimit));
}

void ParticleEmitter::noteTreeEvent(Feed kind, const Particle& from, const vector3& worldPos, const Matrix4& world, float lived)
{
    // The particle as a fed emitter reads a live one (emitFromSources).
    TreeEvent event;
    event.kind = kind;
    event.position = worldPos;
    event.velocity = m_localSpace ? transformVector(world, from.velocity) : from.velocity;
    const float t = std::clamp(lived, 0.f, 1.f);
    particleColor(from, t, event.color, event.alpha);
    const float sizeMul = m_sizeOverLifetime.enabled ? m_sizeOverLifetime.curve.evaluate(t, modulePick(from, 0)) : 1.f;
    event.scale = sizeMul * from.noiseSize * sourceGrowth(from);
    event.angle = from.angle;
    event.spatial = m_rotation3D.enabled;
    if (event.spatial)
    {
        vector3 fx;
        vector3 fy;
        vector3 fz;
        particleFrame(from, world, fx, fy, fz);
        Matrix4 stands = Matrix4::identity();
        stands.m[0] = fx.x;
        stands.m[1] = fx.y;
        stands.m[2] = fx.z;
        stands.m[4] = fy.x;
        stands.m[5] = fy.y;
        stands.m[6] = fy.z;
        stands.m[8] = fz.x;
        stands.m[9] = fz.y;
        stands.m[10] = fz.z;
        event.rotation = (quaternion::fromMatrix(stands) * particleTurn(from)).normalized();
    }
    m_treeEvents.push_back(event);
}

ParticleEmitter* ParticleEmitter::parentEmitter() const
{
    if (!m_link.enabled)
    {
        return nullptr;
    }
    const Node* owner = node();
    const Node* above = owner ? owner->parent() : nullptr;
    if (!above)
    {
        return nullptr;
    }
    for (const auto& object : above->objects())
    {
        if (ParticleEmitter* emitter = object ? object->asParticleEmitter() : nullptr)
        {
            return emitter;
        }
    }
    return nullptr;
}

unsigned ParticleEmitter::eventsFedOn() const
{
    // The emitters on the nodes right under this one's that begin a source at a collision
    // or a death of a particle of this one. Looked for at each step: what a particle does
    // in the first step of a tree counts like any other.
    const Node* owner = node();
    if (!owner)
    {
        return 0;
    }
    unsigned fed = 0;
    for (const auto& child : owner->children())
    {
        if (!child || !child->activeInHierarchy())
        {
            continue;
        }
        for (const auto& object : child->objects())
        {
            const ParticleEmitter* emitter = object ? object->asParticleEmitter() : nullptr;
            if (emitter && emitter->m_link.enabled && emitter->m_link.emitOn != Feed::Life && emitter->parentEmitter() == this)
            {
                fed |= 1u << static_cast<unsigned>(emitter->m_link.emitOn);
            }
        }
    }
    return fed;
}

int ParticleEmitter::sourceCount() const
{
    return static_cast<int>(m_sources.size() - m_sourceFree.size());
}

bool ParticleEmitter::busy() const
{
    if (!m_particles.empty())
    {
        return true;
    }
    if (!m_playing)
    {
        return false;
    }
    if (const ParticleEmitter* feeder = parentEmitter())
    {
        if (m_link.emitOn != Feed::Life)
        {
            // What follows is still to come only when this emitter is updated at all: on
            // a node that is off its sources never end and it reads no event.
            const Node* owner = node();
            const bool updated = owner && owner->activeInHierarchy();
            // A source of an event emits by itself, after the particle it began at is
            // gone: one that waits for its start delay or has not emitted for its duration.
            for (const Source& source : m_sources)
            {
                if (updated && source.used && source.event && source.alive && source.playing)
                {
                    return true;
                }
            }
            // And what the feeder's last step left that this one has still to read.
            if (feeder->m_treeEventStamp != m_treeEventSeen && updated)
            {
                for (const TreeEvent& event : feeder->m_treeEvents)
                {
                    if (event.kind == m_link.emitOn)
                    {
                        return true;
                    }
                }
            }
        }
        // A fed emitter gives nothing more once the one that feeds it is done.
        return feeder->busy();
    }
    return true;
}

void ParticleEmitter::dropSources()
{
    for (Particle& particle : m_particles)
    {
        particle.source = -1;
    }
    m_sources.clear();
    m_sourceFree.clear();
    m_sourceOf.clear();
    m_emitSource = -1;
}

float ParticleEmitter::sourceGrowth(const Particle& particle) const
{
    if (particle.source < 0 || m_link.scale != Inherit::Always ||
        static_cast<std::size_t>(particle.source) >= m_sources.size())
    {
        return 1.f;
    }
    return m_sources[static_cast<std::size_t>(particle.source)].scale;
}

Matrix4 ParticleEmitter::sourceFrame(
    const Source& source,
    const Matrix4& parentWorld,
    const Matrix4& local,
    const Matrix4& world) const
{
    // The parent node's frame moved onto its particle, then this node's own place in it.
    Matrix4 frame = parentWorld;
    if (m_link.rotation != Inherit::Never && source.spatial)
    {
        // The parent node's axes, each as long as it was, turned as the particle is.
        const vector3 unit[3] = {{1.f, 0.f, 0.f}, {0.f, 1.f, 0.f}, {0.f, 0.f, 1.f}};
        for (int column = 0; column < 3; ++column)
        {
            const vector3 was{parentWorld.m[column * 4], parentWorld.m[column * 4 + 1], parentWorld.m[column * 4 + 2]};
            const vector3 turned = source.rotation.rotate(unit[column]) * was.length();
            frame.m[column * 4] = turned.x;
            frame.m[column * 4 + 1] = turned.y;
            frame.m[column * 4 + 2] = turned.z;
        }
    }
    else if (m_link.rotation != Inherit::Never && source.angle != 0.f)
    {
        frame = frame * Matrix4::rotationZ(source.angle);
    }
    if (m_link.scale != Inherit::Never)
    {
        for (int i = 0; i < 12; ++i)
        {
            if (i % 4 != 3)
            {
                frame.m[i] *= source.scale;
            }
        }
    }
    frame.m[12] = source.position.x;
    frame.m[13] = source.position.y;
    frame.m[14] = source.position.z;
    frame = frame * local;
    if (m_link.position == Inherit::Never)
    {
        frame.m[12] = world.m[12];
        frame.m[13] = world.m[13];
        frame.m[14] = world.m[14];
    }
    return frame;
}

void ParticleEmitter::emitFromSources(float dt, ParticleEmitter& parent, const Matrix4& world)
{
    parent.m_feedsChildren = true;
    const Node* above = parent.node();
    const Matrix4 parentWorld = above ? above->worldMatrix() : Matrix4::identity();
    const Node* owner = node();
    const Matrix4 local = owner ? owner->localMatrix() : Matrix4::identity();
    const vector3 axis{parentWorld.m[8], parentWorld.m[9], parentWorld.m[10]};
    m_sourceAxis = axis.lengthSquared() > kEpsilon ? axis.normalized() : vector3{0.f, 0.f, 1.f};

    for (Source& source : m_sources)
    {
        source.children = 0;
        source.seen = false;
    }
    for (const Particle& particle : m_particles)
    {
        if (particle.source >= 0 && static_cast<std::size_t>(particle.source) < m_sources.size())
        {
            ++m_sources[static_cast<std::size_t>(particle.source)].children;
        }
    }

    // Sources of events: one for each collision or death of the parent's last step. A
    // step's list is read once.
    const bool byEvent = m_link.emitOn != Feed::Life;
    if (byEvent)
    {
        if (parent.m_treeEventStamp != m_treeEventSeen)
        {
            m_treeEventSeen = parent.m_treeEventStamp;
            for (const TreeEvent& event : parent.m_treeEvents)
            {
                if (event.kind != m_link.emitOn)
                {
                    continue;
                }
                int slot = -1;
                if (!m_sourceFree.empty())
                {
                    slot = m_sourceFree.back();
                    m_sourceFree.pop_back();
                }
                else
                {
                    slot = static_cast<int>(m_sources.size());
                    m_sources.emplace_back();
                }
                Source& born = m_sources[static_cast<std::size_t>(slot)];
                born = Source{};
                born.used = true;
                born.event = true;
                born.alive = true;
                born.delayLeft = m_startDelay;
                born.position = event.position;
                born.velocity = event.velocity;
                born.angle = event.angle;
                born.scale = event.scale;
                born.color = event.color;
                born.alpha = event.alpha;
                born.spatial = event.spatial;
                born.rotation = event.rotation;
                born.turnedBy = quaternion::identity();
            }
        }
    }

    // The parent's particles as they are now, each matched to its source by its serial.
    for (const Particle& from : parent.m_particles)
    {
        if (byEvent)
        {
            break;
        }
        int slot = -1;
        bool fresh = false;
        const auto found = m_sourceOf.find(from.serial);
        if (found != m_sourceOf.end())
        {
            slot = found->second;
        }
        else
        {
            fresh = true;
            if (!m_sourceFree.empty())
            {
                slot = m_sourceFree.back();
                m_sourceFree.pop_back();
            }
            else
            {
                slot = static_cast<int>(m_sources.size());
                m_sources.emplace_back();
            }
            Source& born = m_sources[static_cast<std::size_t>(slot)];
            born = Source{};
            born.used = true;
            born.serial = from.serial;
            born.delayLeft = m_startDelay;
            m_sourceOf[from.serial] = slot;
        }
        Source& source = m_sources[static_cast<std::size_t>(slot)];
        const float t = std::min(1.f, from.age / std::max(from.lifetime, 0.001f));
        const vector3 at = parent.toWorldPosition(parentWorld, from.position);
        vector3 rgb{1.f, 1.f, 1.f};
        float alpha = 1.f;
        parent.particleColor(from, t, rgb, alpha);
        const float sizeMul = parent.m_sizeOverLifetime.enabled
                                  ? parent.m_sizeOverLifetime.curve.evaluate(t, modulePick(from, 0))
                                  : 1.f;
        const float scale = sizeMul * from.noiseSize * parent.sourceGrowth(from);
        if (fresh)
        {
            source.moved = {};
            source.turned = 0.f;
            source.grown = 1.f;
        }
        else
        {
            source.moved = at - source.position;
            source.turned = from.angle - source.angle;
            source.grown = source.scale > 1.0e-6f ? scale / source.scale : 1.f;
        }
        source.spatial = parent.m_rotation3D.enabled;
        if (source.spatial)
        {
            vector3 fx;
            vector3 fy;
            vector3 fz;
            parent.particleFrame(from, parentWorld, fx, fy, fz);
            Matrix4 stands = Matrix4::identity();
            stands.m[0] = fx.x;
            stands.m[1] = fx.y;
            stands.m[2] = fx.z;
            stands.m[4] = fy.x;
            stands.m[5] = fy.y;
            stands.m[6] = fy.z;
            stands.m[8] = fz.x;
            stands.m[9] = fz.y;
            stands.m[10] = fz.z;
            const quaternion now = (quaternion::fromMatrix(stands) * parent.particleTurn(from)).normalized();
            source.turnedBy = fresh ? quaternion::identity() : (now * source.rotation.conjugated()).normalized();
            source.rotation = now;
        }
        source.position = at;
        source.velocity = parent.m_localSpace ? transformVector(parentWorld, from.velocity) : from.velocity;
        source.angle = from.angle;
        source.scale = scale;
        source.color = rgb;
        source.alpha = alpha;
        source.alive = true;
        source.seen = true;
    }

    // A source whose particle is gone stays as it was left while particles of ours hang
    // on it, then its slot is free.
    for (std::size_t slot = 0; slot < m_sources.size(); ++slot)
    {
        Source& source = m_sources[slot];
        if (!source.used || source.seen)
        {
            continue;
        }
        // One of an event lasts while it emits.
        if (source.event && source.alive && source.playing && m_playing)
        {
            continue;
        }
        if (source.alive)
        {
            source.alive = false;
            source.moved = {};
            source.turned = 0.f;
            source.turnedBy = quaternion::identity();
            source.grown = 1.f;
            if (!source.event)
            {
                m_sourceOf.erase(source.serial);
            }
        }
        if (source.children <= 0)
        {
            source.used = false;
            source.burstFired.clear();
            m_sourceFree.push_back(static_cast<int>(slot));
        }
    }

    if (!m_playing)
    {
        return;
    }
    // Each source runs the emission with its own clock in the emitter's place.
    const float keptElapsed = m_playElapsed;
    const float keptAcc = m_spawnAcc;
    const float keptDelay = m_delayLeft;
    const float keptBurst = m_burstElapsed;
    std::vector<int> keptFired;
    keptFired.swap(m_burstFired);
    for (std::size_t slot = 0; slot < m_sources.size(); ++slot)
    {
        {
            Source& source = m_sources[slot];
            if (!source.used || !source.alive || !source.playing)
            {
                continue;
            }
            m_playElapsed = source.elapsed;
            m_spawnAcc = source.spawnAcc;
            m_delayLeft = source.delayLeft;
            m_burstElapsed = source.burstElapsed;
            m_burstFired.swap(source.burstFired);
        }
        m_playing = true;
        m_emitSource = static_cast<int>(slot);
        const Matrix4 frame = sourceFrame(m_sources[slot], parentWorld, local, world);
        // A source of an event emits once, for the duration, whatever the play mode: there
        // is no particle whose death would end a loop.
        const ParticlePlayMode keptMode = m_playMode;
        if (m_sources[slot].event)
        {
            m_playMode = ParticlePlayMode::Once;
        }
        emitStep(dt, frame);
        m_playMode = keptMode;
        Source& source = m_sources[slot];
        source.playing = m_playing;
        source.elapsed = m_playElapsed;
        source.spawnAcc = m_spawnAcc;
        source.delayLeft = m_delayLeft;
        source.burstElapsed = m_burstElapsed;
        m_burstFired.swap(source.burstFired);
    }
    m_emitSource = -1;
    m_playing = true;
    m_playElapsed = keptElapsed;
    m_spawnAcc = keptAcc;
    m_delayLeft = keptDelay;
    m_burstElapsed = keptBurst;
    m_burstFired.swap(keptFired);
}

void ParticleEmitter::carryWithSource(Particle& particle)
{
    if (static_cast<std::size_t>(particle.source) >= m_sources.size())
    {
        particle.source = -1;
        return;
    }
    const Source& source = m_sources[static_cast<std::size_t>(particle.source)];
    if (source.event)
    {
        // It stands where the event was: nothing to carry, and no particle to die with.
        return;
    }
    if (!source.alive)
    {
        if (m_link.dieWithParent)
        {
            particle.age = particle.lifetime;
            particle.killed = true;
        }
        return;
    }
    const bool spatialTurn = m_link.rotation == Inherit::Always && source.spatial;
    if (spatialTurn)
    {
        // What it stands in turns with the source, wherever its place comes from.
        particle.frameX = source.turnedBy.rotate(particle.frameX);
        particle.frameY = source.turnedBy.rotate(particle.frameY);
        particle.frameZ = source.turnedBy.rotate(particle.frameZ);
    }
    if (m_link.position != Inherit::Always)
    {
        return;
    }
    // Where the particle was from the source's last place, turned and grown as the source
    // was, and put at the source's place now.
    vector3 offset = particle.position - (source.position - source.moved);
    if (m_link.scale == Inherit::Always && source.grown != 1.f)
    {
        offset = offset * source.grown;
    }
    if (spatialTurn)
    {
        offset = source.turnedBy.rotate(offset);
        particle.velocity = source.turnedBy.rotate(particle.velocity);
        particle.spawnDir = source.turnedBy.rotate(particle.spawnDir);
        particle.forceVelocity = source.turnedBy.rotate(particle.forceVelocity);
        particle.acceleration = source.turnedBy.rotate(particle.acceleration);
    }
    else if (m_link.rotation == Inherit::Always && source.turned != 0.f)
    {
        const float radians = source.turned * (kPi / 180.f);
        const float c = std::cos(radians);
        const float s = std::sin(radians);
        const vector3 axis = m_sourceAxis;
        const auto turn = [&](const vector3& v) {
            return v * c + cross(axis, v) * s + axis * (dot(axis, v) * (1.f - c));
        };
        offset = turn(offset);
        particle.velocity = turn(particle.velocity);
        particle.spawnDir = turn(particle.spawnDir);
        particle.forceVelocity = turn(particle.forceVelocity);
    }
    particle.position = source.position + offset;
}

void ParticleEmitter::setRotation3D(Rotation3D rotation)
{
    m_rotation3D = std::move(rotation);
    m_rotation3D.x.curve.sortKeys();
    m_rotation3D.x.curveMax.sortKeys();
    m_rotation3D.y.curve.sortKeys();
    m_rotation3D.y.curveMax.sortKeys();
    m_rotation3D.z.curve.sortKeys();
    m_rotation3D.z.curveMax.sortKeys();
}

void ParticleEmitter::setPositionOverLifetime(PositionOverLifetime path)
{
    m_path = std::move(path);
    m_path.x.curve.sortKeys();
    m_path.x.curveMax.sortKeys();
    m_path.y.curve.sortKeys();
    m_path.y.curveMax.sortKeys();
    m_path.z.curve.sortKeys();
    m_path.z.curveMax.sortKeys();
}

quaternion ParticleEmitter::particleTurn(const Particle& particle) const
{
    quaternion turn = quaternion::identity();
    if (m_rotation3D.enabled)
    {
        const float age = particle.age;
        vector3 degrees =
            particle.turnStart + particle.turnVelocity * age + particle.turnAcceleration * (0.5f * age * age);
        if (m_rotation3D.curves)
        {
            const float t = std::min(1.f, age / std::max(particle.lifetime, 0.001f));
            degrees += vector3{
                m_rotation3D.x.evaluate(t, modulePick(particle, 30)), m_rotation3D.y.evaluate(t, modulePick(particle, 31)),
                m_rotation3D.z.evaluate(t, modulePick(particle, 32))};
        }
        turn = m_rotation3D.aboutAxis ? quaternion::fromAxisAngle(particle.turnAxis, degrees.x)
                                      : quaternion::fromEulerYXZ(degrees);
    }
    if (particle.angle != 0.f)
    {
        turn = turn * quaternion::fromAxisAngle({0.f, 0.f, 1.f}, particle.angle);
    }
    return turn;
}

quaternion ParticleEmitter::particleOrientation(int index) const
{
    if (index < 0 || static_cast<std::size_t>(index) >= m_particles.size())
    {
        return quaternion::identity();
    }
    return particleTurn(m_particles[static_cast<std::size_t>(index)]);
}

void ParticleEmitter::particleFrame(
    const Particle& particle, const Matrix4& nodeWorld, vector3& x, vector3& y, vector3& z) const
{
    if (particle.framed && !m_localSpace)
    {
        x = particle.frameX.lengthSquared() > kEpsilon ? particle.frameX.normalized() : vector3{1.f, 0.f, 0.f};
        y = particle.frameY.lengthSquared() > kEpsilon ? particle.frameY.normalized() : vector3{0.f, 1.f, 0.f};
        z = particle.frameZ.lengthSquared() > kEpsilon ? particle.frameZ.normalized() : vector3{0.f, 0.f, 1.f};
        return;
    }
    x = unitAxis(nodeWorld, 0, {1.f, 0.f, 0.f});
    y = unitAxis(nodeWorld, 4, {0.f, 1.f, 0.f});
    z = unitAxis(nodeWorld, 8, {0.f, 0.f, 1.f});
}

const char* ParticleEmitter::killShapeName(KillShape shape)
{
    switch (shape)
    {
    case KillShape::Box:
        return "box";
    case KillShape::Sphere:
        return "sphere";
    case KillShape::Plane:
        return "plane";
    case KillShape::None:
        break;
    }
    return "none";
}

bool ParticleEmitter::killShapeFromName(const std::string& name, KillShape& shape)
{
    for (const KillShape candidate : {KillShape::None, KillShape::Box, KillShape::Sphere, KillShape::Plane})
    {
        if (name == killShapeName(candidate))
        {
            shape = candidate;
            return true;
        }
    }
    return false;
}

void ParticleEmitter::setSecondTexture(SecondTexture second)
{
    second.strength = std::max(0.f, std::min(4.f, second.strength));
    if (second.file != m_second.file)
    {
        // The handle is the old file's.
        m_secondHandle = nullptr;
    }
    m_second = std::move(second);
}

const char* ParticleEmitter::secondTextureModeName(SecondTextureMode mode)
{
    switch (mode)
    {
    case SecondTextureMode::Multiply:
        return "multiply";
    case SecondTextureMode::Add:
        return "add";
    case SecondTextureMode::Subtract:
        return "subtract";
    case SecondTextureMode::Blend:
        return "blend";
    case SecondTextureMode::Distort:
        return "distort";
    case SecondTextureMode::Mask:
    default:
        return "mask";
    }
}

bool ParticleEmitter::secondTextureModeFromName(const std::string& name, SecondTextureMode& mode)
{
    for (int i = 0; i <= static_cast<int>(SecondTextureMode::Distort); ++i)
    {
        const SecondTextureMode candidate = static_cast<SecondTextureMode>(i);
        if (name == secondTextureModeName(candidate))
        {
            mode = candidate;
            return true;
        }
    }
    return false;
}

void ParticleEmitter::tagSecond(RenderSystem& renderSystem, const std::string& drawShader) const
{
    if (!m_secondHandle || m_second.file.empty() || drawShader != "particle")
    {
        return;
    }
    // particle_surface.glsl: op 0 is (how, strength), how counted from 1; op 1 is the
    // scale and the offset, the offset within one turn.
    SpriteFxBlock how;
    how.op[0][0] = static_cast<float>(static_cast<int>(m_second.mode) + 1);
    how.op[0][1] = m_second.strength;
    how.op[1][0] = m_second.scaleU;
    how.op[1][1] = m_second.scaleV;
    const float offsetU = m_second.scrollU * m_secondClock;
    const float offsetV = m_second.scrollV * m_secondClock;
    how.op[1][2] = offsetU - std::floor(offsetU);
    how.op[1][3] = offsetV - std::floor(offsetV);
    renderSystem.tagSecondTexture(m_secondHandle, how);
}

const char* ParticleEmitter::ringColorsName(RingColors mode)
{
    switch (mode)
    {
    case RingColors::OverLife:
        return "overLife";
    case RingColors::Random:
        return "random";
    case RingColors::Fixed:
    default:
        return "fixed";
    }
}

bool ParticleEmitter::ringColorsFromName(const std::string& name, RingColors& mode)
{
    if (name == "fixed")
    {
        mode = RingColors::Fixed;
        return true;
    }
    if (name == "overLife")
    {
        mode = RingColors::OverLife;
        return true;
    }
    if (name == "random")
    {
        mode = RingColors::Random;
        return true;
    }
    return false;
}

void ParticleEmitter::setRing(RingSettings ring)
{
    ring.segments = std::max(3, std::min(128, ring.segments));
    ring.arc = std::max(1.f, std::min(360.f, ring.arc));
    ring.middle = std::max(0.f, std::min(1.f, ring.middle));
    ring.inner.curve.sortKeys();
    ring.inner.curveMax.sortKeys();
    m_ring = std::move(ring);
}

const char* ParticleEmitter::ringUvName(RingUv uv)
{
    return uv == RingUv::Strip ? "strip" : (uv == RingUv::Planar ? "planar" : "across");
}

bool ParticleEmitter::ringUvFromName(const std::string& name, RingUv& uv)
{
    if (name == "planar")
    {
        uv = RingUv::Planar;
        return true;
    }
    if (name == "strip")
    {
        uv = RingUv::Strip;
        return true;
    }
    if (name == "across")
    {
        uv = RingUv::Across;
        return true;
    }
    return false;
}

void ParticleEmitter::ringShape(
    const RingSettings& ring,
    float inner,
    std::vector<RingVertex>& vertices,
    std::vector<std::uint32_t>& indices)
{
    vertices.clear();
    indices.clear();
    const float arc = std::max(1.f, std::min(360.f, ring.arc));
    const int sides = std::max(3, std::min(128, ring.segments));
    // An arc keeps the full circle's fineness, and has two sides at least.
    const int columns = std::max(2, static_cast<int>(std::ceil(static_cast<float>(sides) * arc / 360.f)));
    const float middle = std::max(0.f, std::min(1.f, ring.middle));
    const float outerRadius = 0.5f;
    const float innerRadius = outerRadius * std::max(0.f, std::min(1.f, inner));
    // Row by row: how far from the inner edge to the outer, and the row's colour.
    const float across[3] = {0.f, middle, 1.f};
    const float* colors[3] = {ring.innerColor, ring.middleColor, ring.outerColor};
    const float kPi = 3.14159265358979f;
    const float start = (90.f - arc * 0.5f) * kPi / 180.f;
    const float step = arc * kPi / 180.f / static_cast<float>(columns);
    vertices.reserve(static_cast<std::size_t>(columns + 1) * 3);
    indices.reserve(static_cast<std::size_t>(columns) * 12);
    for (int column = 0; column <= columns; ++column)
    {
        const float angle = start + step * static_cast<float>(column);
        const float cosine = std::cos(angle);
        const float sine = std::sin(angle);
        for (int row = 0; row < 3; ++row)
        {
            const float radius = innerRadius + (outerRadius - innerRadius) * across[row];
            const float height = ring.innerHeight + (ring.outerHeight - ring.innerHeight) * across[row];
            RingVertex vertex;
            vertex.position = {cosine * radius, sine * radius, height * outerRadius};
            if (ring.uv == RingUv::Strip)
            {
                vertex.u = ring.uvRepeat * static_cast<float>(column) / static_cast<float>(columns);
                vertex.v = across[row];
            }
            else if (ring.uv == RingUv::Across)
            {
                vertex.u = 0.5f;
                vertex.v = across[row];
            }
            else
            {
                vertex.u = vertex.position.x + 0.5f;
                vertex.v = vertex.position.y + 0.5f;
            }
            for (int channel = 0; channel < 4; ++channel)
            {
                vertex.color[channel] = colors[row][channel];
            }
            vertices.push_back(vertex);
        }
    }
    for (int column = 0; column < columns; ++column)
    {
        for (int row = 0; row < 2; ++row)
        {
            const std::uint32_t a = static_cast<std::uint32_t>(column * 3 + row);
            const std::uint32_t b = a + 3;
            indices.push_back(a);
            indices.push_back(b);
            indices.push_back(b + 1);
            indices.push_back(a);
            indices.push_back(b + 1);
            indices.push_back(a + 1);
        }
    }
}

void ParticleEmitter::setCutoff(CutoffSettings cutoff)
{
    cutoff.edgeWidth = std::max(0.f, std::min(0.5f, cutoff.edgeWidth));
    cutoff.edgeIntensity = std::max(0.f, cutoff.edgeIntensity);
    cutoff.threshold.curve.sortKeys();
    cutoff.threshold.curveMax.sortKeys();
    m_cutoff = std::move(cutoff);
}

bool ParticleEmitter::killedByRule(const Particle& particle, const Matrix4& world, const Matrix4& inverse) const
{
    // Into the space of the rule: the node, or the scene.
    vector3 at = particle.position;
    if (m_killRule.worldSpace && m_localSpace)
    {
        at = transformPoint(world, at);
    }
    else if (!m_killRule.worldSpace && !m_localSpace)
    {
        at = transformPoint(inverse, at);
    }
    const vector3 offset = at - m_killRule.center;
    switch (m_killRule.shape)
    {
    case KillShape::Box:
    {
        const bool inside = std::fabs(offset.x) <= m_killRule.size.x && std::fabs(offset.y) <= m_killRule.size.y &&
                            std::fabs(offset.z) <= m_killRule.size.z;
        return inside == m_killRule.killInside;
    }
    case KillShape::Sphere:
        return (offset.lengthSquared() <= m_killRule.size.x * m_killRule.size.x) == m_killRule.killInside;
    case KillShape::Plane:
        return dot(offset, m_killRule.normal) < 0.f;
    case KillShape::None:
        break;
    }
    return false;
}

// How far the sheet is between the frame this particle shows and the next (0..1), and
// where the cell of the next frame is from this one. 0 when the sheet does not move or
// has ended.
float ParticleEmitter::sheetBlend(const Particle& particle, float& du, float& dv) const
{
    du = 0.f;
    dv = 0.f;
    const int cols = std::max(1, m_columns);
    const int rows = std::max(1, m_rows);
    const int frames = std::max(1, m_frameCount);
    if (frames <= 1)
    {
        return 0.f;
    }
    float place = 0.f;
    bool wraps = false;
    if (m_frameOverTime.enabled)
    {
        const float t = std::min(1.f, particle.age / std::max(particle.lifetime, 0.001f));
        const float swept = t * std::max(0.f, m_sheetCycles);
        const float phase = (t >= 1.f && swept > 0.f) ? 1.f : swept - std::floor(swept);
        place = std::max(0.f, std::min(1.f, m_frameOverTime.curve.evaluate(phase, modulePick(particle, 7)))) *
                static_cast<float>(frames);
    }
    else if (m_fps > 0.f)
    {
        place = particle.age * m_fps;
        wraps = m_sheetLoop;
    }
    else
    {
        return 0.f;
    }
    int local = static_cast<int>(place);
    const float blend = place - static_cast<float>(local);
    int next = local + 1;
    if (wraps)
    {
        local %= frames;
        next %= frames;
    }
    else if (next >= frames)
    {
        // On the last frame, which stays.
        return 0.f;
    }
    const auto cell = [&](int frame, int& col, int& row) {
        const int index = particle.frameStart + frame;
        col = index % cols;
        row = std::min(rows - 1, index / cols);
    };
    int col = 0;
    int row = 0;
    int nextCol = 0;
    int nextRow = 0;
    cell(local, col, row);
    cell(next, nextCol, nextRow);
    du = static_cast<float>(nextCol - col) / static_cast<float>(cols);
    dv = static_cast<float>(nextRow - row) / static_cast<float>(rows);
    return blend;
}

// What the particle shader reads per card, in vertex fields a card does not need: frameStep
// goes in the normal, edge in the tangent and cardSign in the bitangent sign. OpenGL and
// Vulkan keep those in 10, 10 and 8 bits (GpuVertex.h), so each is a whole number of steps
// of its channel; particle_surface.glsl is the other end and says what each one is.
void ParticleEmitter::shaderExtras(
    const Particle& particle,
    float t,
    vector3& frameStep,
    vector3& edge,
    float& cardSign) const
{
    float du = 0.f;
    float dv = 0.f;
    float blend = 0.f;
    if (m_frameBlend)
    {
        blend = sheetBlend(particle, du, dv);
        if (particle.flipped)
        {
            du = -du;
        }
    }
    float threshold = 0.f;
    float width = 0.f;
    edge = {0.f, 0.f, 0.f};
    if (m_cutoff.enabled)
    {
        threshold = std::max(0.f, std::min(1.f, m_cutoff.threshold.evaluate(t, modulePick(particle, 20))));
        width = m_cutoff.edgeWidth;
        const vector3 lit = m_cutoff.edgeColor * (m_cutoff.edgeIntensity / 8.f);
        edge = {std::max(0.f, std::min(1.f, lit.x)), std::max(0.f, std::min(1.f, lit.y)),
                std::max(0.f, std::min(1.f, lit.z))};
    }
    const float blendCode = std::floor(std::max(0.f, std::min(31.f, blend * 31.f + 0.5f)));
    const float widthCode = std::floor(std::max(0.f, std::min(15.f, width * 30.f + 0.5f)));
    frameStep = {du * m_uvRect[2], dv * m_uvRect[3], (widthCode * 32.f + blendCode) / 511.f};
    const float thresholdCode = std::floor(std::max(0.f, std::min(240.f, threshold * 240.f + 0.5f)));
    cardSign = (thresholdCode - 120.f) / 127.f;
}

void ParticleEmitter::sheetUvs(const Particle& particle, float& u0, float& v0, float& u1, float& v1) const
{
    const float age = particle.age;
    const int cols = std::max(1, m_columns);
    const int rows = std::max(1, m_rows);
    const int frames = std::max(1, m_frameCount);
    int local = 0;
    if (frames > 1 && m_frameOverTime.enabled)
    {
        const float t = std::min(1.f, age / std::max(particle.lifetime, 0.001f));
        const float cycles = std::max(0.f, m_sheetCycles);
        const float swept = t * cycles;
        float phase = swept - std::floor(swept);
        if (t >= 1.f && swept > 0.f)
        {
            // The last instant stays on the last frame instead of wrapping to 0.
            phase = 1.f;
        }
        const float value = std::max(0.f, std::min(1.f, m_frameOverTime.curve.evaluate(phase, modulePick(particle, 7))));
        local = std::min(frames - 1, static_cast<int>(value * static_cast<float>(frames)));
    }
    else if (frames > 1 && m_fps > 0.f)
    {
        local = static_cast<int>(age * m_fps);
        if (m_sheetLoop)
        {
            local %= frames;
            if (local < 0)
            {
                local += frames;
            }
        }
        else if (local >= frames)
        {
            local = frames - 1;
        }
    }
    const int index = particle.frameStart + local;
    const int col = index % cols;
    int row = index / cols;
    if (row >= rows)
    {
        row = rows - 1;
    }
    const float tw = 1.f / static_cast<float>(cols);
    const float th = 1.f / static_cast<float>(rows);
    u0 = static_cast<float>(col) * tw;
    u1 = u0 + tw;
    // v=0 is the top row of the PNG. The quad's top edge carries the smaller v.
    v1 = static_cast<float>(row) * th;
    v0 = v1 + th;
    // Inside the part of the texture the emitter draws from.
    u0 = m_uvRect[0] + u0 * m_uvRect[2];
    u1 = m_uvRect[0] + u1 * m_uvRect[2];
    v0 = m_uvRect[1] + v0 * m_uvRect[3];
    v1 = m_uvRect[1] + v1 * m_uvRect[3];
}

vector3 ParticleEmitter::toWorldPosition(const Matrix4& nodeWorld, const vector3& simPos) const
{
    if (!m_localSpace)
    {
        return simPos;
    }
    const vector3 origin{nodeWorld.m[12], nodeWorld.m[13], nodeWorld.m[14]};
    const vector3 axisX{nodeWorld.m[0], nodeWorld.m[1], nodeWorld.m[2]};
    const vector3 axisY{nodeWorld.m[4], nodeWorld.m[5], nodeWorld.m[6]};
    const vector3 axisZ{nodeWorld.m[8], nodeWorld.m[9], nodeWorld.m[10]};
    return origin + axisX * simPos.x + axisY * simPos.y + axisZ * simPos.z;
}

Matrix4 ParticleEmitter::instanceWorld(
    const Matrix4& view,
    const Matrix4& nodeWorld,
    const vector3& worldPos,
    const vector3& size,
    float angleDeg,
    const vector3& worldVelocity,
    const Particle* particle) const
{
    Matrix4 world = Matrix4::identity();
    // A card with Rotation 3D stands in space as a mesh does.
    const bool freeCard = m_rotation3D.enabled && particle && m_renderMode == ParticleRenderMode::Billboard;
    const float rad = angleDeg * (kPi / 180.f);
    const float c = std::cos(rad);
    const float s = std::sin(rad);
    if (m_renderMode == ParticleRenderMode::StretchedBillboard)
    {
        // U runs along the velocity (head at u = 1 on the particle, tail behind it).
        // V runs across, perpendicular to the velocity and the view ray.
        const Matrix4 camera = view.inverse();
        const vector3 cameraPos{camera.m[12], camera.m[13], camera.m[14]};
        const float speed = worldVelocity.length();
        vector3 toCamera = cameraPos - worldPos;
        if (toCamera.lengthSquared() <= kEpsilon)
        {
            toCamera = {camera.m[8], camera.m[9], camera.m[10]};
        }
        toCamera = toCamera.normalized();
        if (speed > 1.0e-4f)
        {
            const vector3 axis = worldVelocity * (1.f / speed);
            vector3 side = cross(toCamera, axis);
            if (side.lengthSquared() > 1.0e-8f)
            {
                side = side.normalized();
                const vector3 normal = cross(axis, side);
                const float width = size.x;
                const float length = size.y * m_lengthScale + speed * m_velocityScale;
                world.m[0] = axis.x * length;
                world.m[1] = axis.y * length;
                world.m[2] = axis.z * length;
                world.m[4] = side.x * width;
                world.m[5] = side.y * width;
                world.m[6] = side.z * width;
                world.m[8] = normal.x * width;
                world.m[9] = normal.y * width;
                world.m[10] = normal.z * width;
                const vector3 center = worldPos - axis * (length * 0.5f);
                world.m[12] = center.x;
                world.m[13] = center.y;
                world.m[14] = center.z;
                return world;
            }
        }
        // Still, or moving straight at the camera: a plain billboard of the width.
        world.m[0] = camera.m[0] * size.x;
        world.m[1] = camera.m[1] * size.x;
        world.m[2] = camera.m[2] * size.x;
        world.m[4] = camera.m[4] * size.x;
        world.m[5] = camera.m[5] * size.x;
        world.m[6] = camera.m[6] * size.x;
        world.m[8] = camera.m[8] * size.x;
        world.m[9] = camera.m[9] * size.x;
        world.m[10] = camera.m[10] * size.x;
    }
    else if (m_renderMode == ParticleRenderMode::Billboard && !freeCard)
    {
        const Matrix4 camera = view.inverse();
        // Rotate camera right/up in the view plane (Z = camera forward).
        const float rx = camera.m[0];
        const float ry = camera.m[1];
        const float rz = camera.m[2];
        const float ux = camera.m[4];
        const float uy = camera.m[5];
        const float uz = camera.m[6];
        const float nrx = rx * c + ux * s;
        const float nry = ry * c + uy * s;
        const float nrz = rz * c + uz * s;
        const float nux = -rx * s + ux * c;
        const float nuy = -ry * s + uy * c;
        const float nuz = -rz * s + uz * c;
        world.m[0] = nrx * size.x;
        world.m[1] = nry * size.x;
        world.m[2] = nrz * size.x;
        world.m[4] = nux * size.y;
        world.m[5] = nuy * size.y;
        world.m[6] = nuz * size.y;
        world.m[8] = camera.m[8] * size.z;
        world.m[9] = camera.m[9] * size.z;
        world.m[10] = camera.m[10] * size.z;
    }
    else if (m_renderMode == ParticleRenderMode::HorizontalBillboard)
    {
        // Quad on XZ, normal +Y. Angle 0 maps local X to world X and local Y to world Z.
        world.m[0] = c * size.x;
        world.m[1] = 0.f;
        world.m[2] = -s * size.x;
        world.m[4] = s * size.y;
        world.m[5] = 0.f;
        world.m[6] = c * size.y;
        world.m[8] = 0.f;
        world.m[9] = size.z;
        world.m[10] = 0.f;
    }
    else if (m_renderMode == ParticleRenderMode::VerticalBillboard)
    {
        // Local Y is world up. Local Z yaws toward the camera on the horizontal plane.
        const Matrix4 camera = view.inverse();
        const vector3 cameraPos{camera.m[12], camera.m[13], camera.m[14]};
        vector3 face = cameraPos - worldPos;
        face.y = 0.f;
        if (face.lengthSquared() <= kEpsilon)
        {
            face = {camera.m[8], 0.f, camera.m[10]};
            if (face.lengthSquared() <= kEpsilon)
            {
                face = {0.f, 0.f, 1.f};
            }
        }
        face = face.normalized();
        const vector3 up{0.f, 1.f, 0.f};
        const vector3 right = cross(up, face).normalized();
        const vector3 spunRight = right * c + face * s;
        const vector3 spunFace = right * (-s) + face * c;
        world.m[0] = spunRight.x * size.x;
        world.m[1] = spunRight.y * size.x;
        world.m[2] = spunRight.z * size.x;
        world.m[4] = up.x * size.y;
        world.m[5] = up.y * size.y;
        world.m[6] = up.z * size.y;
        world.m[8] = spunFace.x * size.z;
        world.m[9] = spunFace.y * size.z;
        world.m[10] = spunFace.z * size.z;
    }
    else
    {
        // Mesh: spin about local Z, scale, then the alignment frame. Local is the
        // emitter rotation, parent included. Scale on the node does not stretch the
        // mesh; particle size does.
        vector3 axisX = unitAxis(nodeWorld, 0, {1.f, 0.f, 0.f});
        vector3 axisY = unitAxis(nodeWorld, 4, {0.f, 1.f, 0.f});
        vector3 axisZ = unitAxis(nodeWorld, 8, {0.f, 0.f, 1.f});
        if (particle)
        {
            particleFrame(*particle, nodeWorld, axisX, axisY, axisZ);
        }
        if (m_renderAlignment == ParticleRenderAlignment::World)
        {
            axisX = {1.f, 0.f, 0.f};
            axisY = {0.f, 1.f, 0.f};
            axisZ = {0.f, 0.f, 1.f};
        }
        else if (m_renderAlignment == ParticleRenderAlignment::View)
        {
            const Matrix4 camera = view.inverse();
            axisX = unitAxis(camera, 0, {1.f, 0.f, 0.f});
            axisY = unitAxis(camera, 4, {0.f, 1.f, 0.f});
            axisZ = unitAxis(camera, 8, {0.f, 0.f, 1.f});
        }
        else if (m_renderAlignment == ParticleRenderAlignment::Velocity &&
                 worldVelocity.lengthSquared() > 1.0e-8f)
        {
            // Mesh +Z along the travel. Local Y stays as close to world up as it can.
            axisZ = worldVelocity.normalized();
            const vector3 up = std::fabs(axisZ.y) < 0.99f ? vector3{0.f, 1.f, 0.f} : vector3{1.f, 0.f, 0.f};
            axisX = cross(up, axisZ).normalized();
            axisY = cross(axisZ, axisX);
        }
        vector3 spunX = axisX * (c * size.x) + axisY * (s * size.x);
        vector3 spunY = axisX * (-s * size.y) + axisY * (c * size.y);
        vector3 spunZ = axisZ * size.z;
        if (m_rotation3D.enabled && particle)
        {
            // The whole orientation, the single angle included, in the frame chosen.
            const quaternion turn = particleTurn(*particle);
            const auto placed = [&](const vector3& local) {
                const vector3 turned = turn.rotate(local);
                return axisX * turned.x + axisY * turned.y + axisZ * turned.z;
            };
            spunX = placed({1.f, 0.f, 0.f}) * size.x;
            spunY = placed({0.f, 1.f, 0.f}) * size.y;
            spunZ = placed({0.f, 0.f, 1.f}) * size.z;
        }
        world.m[0] = spunX.x;
        world.m[1] = spunX.y;
        world.m[2] = spunX.z;
        world.m[4] = spunY.x;
        world.m[5] = spunY.y;
        world.m[6] = spunY.z;
        world.m[8] = spunZ.x;
        world.m[9] = spunZ.y;
        world.m[10] = spunZ.z;
    }
    world.m[12] = worldPos.x;
    world.m[13] = worldPos.y;
    world.m[14] = worldPos.z;
    return world;
}

void ParticleEmitter::submitBatched(
    RenderSystem& renderSystem,
    Texture* texture,
    const Matrix4& view,
    const Matrix4& nodeWorld)
{
    const std::size_t n = m_particles.size();
    if (n == 0)
    {
        return;
    }

    // Draw order: Alpha and Multiply far→near (view Z). Additive stays FIFO.
    std::vector<std::uint32_t> order(n);
    for (std::size_t i = 0; i < n; ++i)
    {
        order[i] = static_cast<std::uint32_t>(i);
    }
    if (m_shading == ParticleShading::Alpha || m_shading == ParticleShading::Multiply)
    {
        // Far → near: more negative view-Z first (OpenGL RH). One depth per particle,
        // computed before the sort.
        std::vector<float> depth(n);
        for (std::size_t i = 0; i < n; ++i)
        {
            depth[i] = viewSpaceZ(view, toWorldPosition(nodeWorld, m_particles[i].position));
        }
        std::stable_sort(order.begin(), order.end(), [&](std::uint32_t a, std::uint32_t b) {
            return depth[a] < depth[b];
        });
    }

    // Batch mesh local space: emitter node origin so secondary transparent sort uses emitter pos.
    // Each quad is classified on its own. Opaque particles stay one full-resolution draw.
    const vector3 origin{nodeWorld.m[12], nodeWorld.m[13], nodeWorld.m[14]};
    std::string shaderName;
    resolveDrawSurface(shaderName, texture);
    const ParticleSubmit submit = particleSubmit(shaderName, m_shading);
    const std::string drawShader = particleDrawShader(shaderName, m_shading);
    Aabb unitQuad;
    unitQuad.empty = false;
    unitQuad.min = {-0.5f, -0.5f, 0.f};
    unitQuad.max = {0.5f, 0.5f, 0.f};

    struct QuadBatch
    {
        std::vector<Vertex> vertices;
        std::vector<std::uint32_t> indices;
    };
    QuadBatch fullBatch;
    QuadBatch halfBatch;
    fullBatch.vertices.reserve(n * 4);
    fullBatch.indices.reserve(n * 6);

    auto appendQuad = [&](QuadBatch& batch, const Matrix4& iw, const vector3& rgb, float alpha, float u0, float v0,
                           float u1, float v1, const vector3& frameStep, const vector3& edge, float packed) {
        const float uvs[4][2] = {{u0, v0}, {u1, v0}, {u1, v1}, {u0, v1}};
        const std::uint32_t base = static_cast<std::uint32_t>(batch.vertices.size());
        for (int c = 0; c < 4; ++c)
        {
            const vector3 corner = m_corners.enabled ? vector3{m_corners.position[c][0], m_corners.position[c][1], 0.f}
                                                     : kUnitQuadCorners[c];
            const vector3 worldCorner = transformPoint(iw, corner);
            Vertex vertex;
            vertex.position = worldCorner - origin;
            vertex.texCoord = {uvs[c][0], uvs[c][1]};
            // Not a normal and a tangent here: what the particle shader reads per card.
            vertex.normal = frameStep;
            vertex.tangent = edge;
            vertex.bitangentSign = packed;
            vertex.color = rgb;
            vertex.alpha = alpha;
            if (m_corners.enabled)
            {
                vertex.color = {rgb.x * m_corners.color[c][0], rgb.y * m_corners.color[c][1], rgb.z * m_corners.color[c][2]};
                vertex.alpha = alpha * m_corners.color[c][3];
            }
            batch.vertices.push_back(vertex);
        }
        batch.indices.push_back(base + 0);
        batch.indices.push_back(base + 1);
        batch.indices.push_back(base + 2);
        batch.indices.push_back(base + 0);
        batch.indices.push_back(base + 2);
        batch.indices.push_back(base + 3);
    };

    // A ring in the card's place (setRing): its points go through the card's matrix, and
    // its part of the texture is the card's.
    std::vector<RingVertex> ringVertices;
    std::vector<std::uint32_t> ringIndices;
    auto appendRing = [&](QuadBatch& batch, const Matrix4& iw, const vector3& rgb, float alpha, float u0, float v0,
                           float u1, float v1, const vector3& frameStep, const vector3& edge, float packed) {
        const std::uint32_t base = static_cast<std::uint32_t>(batch.vertices.size());
        for (const RingVertex& point : ringVertices)
        {
            Vertex vertex;
            vertex.position = transformPoint(iw, point.position) - origin;
            vertex.texCoord = {u0 + (u1 - u0) * point.u, v0 + (v1 - v0) * point.v};
            vertex.normal = frameStep;
            vertex.tangent = edge;
            vertex.bitangentSign = packed;
            vertex.color = {rgb.x * point.color[0], rgb.y * point.color[1], rgb.z * point.color[2]};
            vertex.alpha = alpha * point.color[3];
            batch.vertices.push_back(vertex);
        }
        for (const std::uint32_t index : ringIndices)
        {
            batch.indices.push_back(base + index);
        }
    };

    for (std::size_t qi = 0; qi < n; ++qi)
    {
        const Particle& particle = m_particles[order[qi]];
        const float t = std::min(1.f, particle.age / std::max(particle.lifetime, 0.001f));
        const vector3 size = sizeScale(particle);
        vector3 rgb;
        float alpha = 1.f;
        particleColor(particle, t, rgb, alpha);
        rgb = rgb * m_emission;
        alpha *= cameraFade(view, nodeWorld, particle);
        float u0 = 0.f;
        float v0 = 0.f;
        float u1 = 1.f;
        float v1 = 1.f;
        sheetUvs(particle, u0, v0, u1, v1);
        if (particle.flipped)
        {
            std::swap(u0, u1);
        }
        if (m_uvScrollU != 0.f || m_uvScrollV != 0.f)
        {
            // Kept within one turn: far from 0 the texture coordinates lose their precision.
            const float su = m_uvScrollU * particle.age;
            const float sv = m_uvScrollV * particle.age;
            const float du = su - std::floor(su);
            const float dv = sv - std::floor(sv);
            u0 += du;
            u1 += du;
            v0 += dv;
            v1 += dv;
        }
        vector3 frameStep{0.f, 0.f, 0.f};
        vector3 edge{0.f, 0.f, 0.f};
        float packed = 1.f;
        shaderExtras(particle, t, frameStep, edge, packed);
        const vector3 worldPos = toWorldPosition(nodeWorld, particle.position);
        const vector3 simVel = particle.velocity + particle.pathVelocity;
        const vector3 worldVel = m_localSpace ? transformVector(nodeWorld, simVel) : simVel;
        Matrix4 iw = instanceWorld(view, nodeWorld, worldPos, size, particle.angle, worldVel, &particle);
        if (m_pivotX != 0.f || m_pivotY != 0.f)
        {
            // Along the card's own width and height, which the matrix has at their size.
            iw.m[12] += iw.m[0] * m_pivotX + iw.m[4] * m_pivotY;
            iw.m[13] += iw.m[1] * m_pivotX + iw.m[5] * m_pivotY;
            iw.m[14] += iw.m[2] * m_pivotX + iw.m[6] * m_pivotY;
        }
        // The half resolution buffer blends and adds; what is taken away goes in whole.
        const bool half = !submit.forward && submit.blend != TransparentBlend::Subtract &&
                          renderSystem.isLowFrequency(iw, unitQuad);
        if (m_ring.enabled)
        {
            ringShape(m_ring, m_ring.inner.evaluate(t, modulePick(particle, 21)), ringVertices, ringIndices);
            if (m_ring.colorMode != RingColors::Fixed)
            {
                // The points come a row at a time: inner, middle, outer.
                const float share = m_ring.colorMode == RingColors::OverLife ? t : modulePick(particle, 23);
                const float* from[3] = {m_ring.innerColor, m_ring.middleColor, m_ring.outerColor};
                const float* to[3] = {m_ring.innerColorEnd, m_ring.middleColorEnd, m_ring.outerColorEnd};
                for (std::size_t point = 0; point < ringVertices.size(); ++point)
                {
                    const std::size_t row = point % 3;
                    for (int channel = 0; channel < 4; ++channel)
                    {
                        ringVertices[point].color[channel] = from[row][channel] + (to[row][channel] - from[row][channel]) * share;
                    }
                }
            }
            appendRing(half ? halfBatch : fullBatch, iw, rgb, alpha, u0, v0, u1, v1, frameStep, edge, packed);
        }
        else
        {
            appendQuad(half ? halfBatch : fullBatch, iw, rgb, alpha, u0, v0, u1, v1, frameStep, edge, packed);
        }
    }

    const float white[4] = {1.f, 1.f, 1.f, 1.f};
    const Matrix4 batchWorld = Matrix4::translation(origin);
    auto submitBatch = [&](Mesh& mesh, QuadBatch& batch, bool half) {
        if (batch.indices.empty())
        {
            return;
        }
        mesh.setVertices(std::move(batch.vertices));
        mesh.setIndices(std::move(batch.indices));
        if (submit.forward)
        {
            renderSystem.drawForward(
                mesh, texture, batchWorld, 0, mesh.indexCount(), white, drawShader.c_str());
            return;
        }
        renderSystem.drawTransparent(
            mesh,
            texture,
            batchWorld,
            0,
            mesh.indexCount(),
            submit.blend,
            white,
            drawShader.c_str(),
            nullptr,
            0,
            half,
            // A card has no use for the draw's dissolve amount: its fade distance rides
            // there (particle.frag, mhParticleSoft).
            drawShader == "particle" ? m_softDistance : 0.f);
        tagSecond(renderSystem, drawShader);
    };
    submitBatch(m_batchMesh, fullBatch, false);
    submitBatch(m_batchHalf, halfBatch, true);
}

void ParticleEmitter::submitUnbatched(
    RenderSystem& renderSystem,
    const Mesh& mesh,
    Texture* texture,
    const Matrix4& view,
    const Matrix4& nodeWorld)
{
    // Custom meshId: keep N draws (non-quad meshes are not batched).
    // Additive/Opaque: FIFO. Alpha: stable far→near by view Z.
    // particle_distortion is alpha even when the shading dropdown says otherwise.
    std::string shaderName;
    resolveDrawSurface(shaderName, texture);
    const ParticleSubmit submit = particleSubmit(shaderName, m_shading);
    const std::string drawShader = particleDrawShader(shaderName, m_shading);
    std::vector<std::uint32_t> order(m_particles.size());
    for (std::size_t i = 0; i < m_particles.size(); ++i)
    {
        order[i] = static_cast<std::uint32_t>(i);
    }
    if (!submit.forward &&
        (submit.blend == TransparentBlend::Alpha || submit.blend == TransparentBlend::Multiply))
    {
        std::vector<float> depth(m_particles.size());
        for (std::size_t i = 0; i < m_particles.size(); ++i)
        {
            depth[i] = viewSpaceZ(view, toWorldPosition(nodeWorld, m_particles[i].position));
        }
        std::stable_sort(order.begin(), order.end(), [&](std::uint32_t a, std::uint32_t b) {
            return depth[a] < depth[b];
        });
    }

    // A texture that slides, a sheet of frames or a mirrored texture: the mesh's own
    // coordinates are not enough, each particle needs its own. The meshes are then built
    // here, placed and with their coordinates moved, as the cards are, and drawn together.
    // The mesh's coordinate, 0 to 1, is laid over the particle's cell of the sheet.
    const bool ownCoordinates = drawShader == "particle" && mesh.vertexCount() != 0 &&
                                (m_uvScrollU != 0.f || m_uvScrollV != 0.f || m_flipU > 0.f || uvRectSet() ||
                                 std::max(1, m_columns) * std::max(1, m_rows) > 1);
    if (ownCoordinates)
    {
        const vector3 origin{nodeWorld.m[12], nodeWorld.m[13], nodeWorld.m[14]};
        std::vector<Vertex> fullVertices;
        std::vector<std::uint32_t> fullIndices;
        std::vector<Vertex> halfVertices;
        std::vector<std::uint32_t> halfIndices;
        const Vertex* source = mesh.vertices();
        const std::uint32_t* sourceIndices = mesh.indices();
        for (std::uint32_t idx : order)
        {
            const Particle& particle = m_particles[idx];
            const float t = std::min(1.f, particle.age / std::max(particle.lifetime, 0.001f));
            const vector3 size = sizeScale(particle);
            vector3 rgb;
            float alpha = 1.f;
            particleColor(particle, t, rgb, alpha);
            rgb = rgb * m_emission;
            alpha *= cameraFade(view, nodeWorld, particle);
            float u0 = 0.f;
            float v0 = 0.f;
            float u1 = 1.f;
            float v1 = 1.f;
            sheetUvs(particle, u0, v0, u1, v1);
            if (particle.flipped)
            {
                std::swap(u0, u1);
            }
            const float su = m_uvScrollU * particle.age;
            const float sv = m_uvScrollV * particle.age;
            const float du = su - std::floor(su);
            const float dv = sv - std::floor(sv);
            const vector3 worldPos = toWorldPosition(nodeWorld, particle.position);
            const vector3 simVel = particle.velocity + particle.pathVelocity;
            const vector3 worldVel = m_localSpace ? transformVector(nodeWorld, simVel) : simVel;
            const Matrix4 world = instanceWorld(view, nodeWorld, worldPos, size, particle.angle, worldVel, &particle);
            const bool half = !submit.forward && submit.blend != TransparentBlend::Subtract &&
                              renderSystem.isLowFrequency(world, mesh.bounds());
            std::vector<Vertex>& vertices = half ? halfVertices : fullVertices;
            std::vector<std::uint32_t>& indices = half ? halfIndices : fullIndices;
            const std::uint32_t base = static_cast<std::uint32_t>(vertices.size());
            for (std::uint32_t i = 0; i < mesh.vertexCount(); ++i)
            {
                Vertex vertex = source[i];
                vertex.position = transformPoint(world, vertex.position) - origin;
                // The sheet's v0 is the bottom of the cell and v1 its top; the mesh's v is 0 at the top.
                vertex.texCoord = {u0 + (u1 - u0) * vertex.texCoord.x + du, v1 + (v0 - v1) * vertex.texCoord.y + dv};
                vertex.color = {vertex.color.x * rgb.x, vertex.color.y * rgb.y, vertex.color.z * rgb.z};
                vertex.alpha *= alpha;
                vertices.push_back(vertex);
            }
            for (std::uint32_t i = 0; i < mesh.indexCount(); ++i)
            {
                indices.push_back(base + sourceIndices[i]);
            }
        }
        const float white[4] = {1.f, 1.f, 1.f, 1.f};
        const Matrix4 batchWorld = Matrix4::translation(origin);
        const auto send = [&](Mesh& batch, std::vector<Vertex>& vertices, std::vector<std::uint32_t>& indices, bool half) {
            if (indices.empty())
            {
                return;
            }
            batch.setVertices(std::move(vertices));
            batch.setIndices(std::move(indices));
            if (submit.forward)
            {
                renderSystem.drawForward(batch, texture, batchWorld, 0, batch.indexCount(), white, drawShader.c_str());
                return;
            }
            renderSystem.drawTransparent(
                batch, texture, batchWorld, 0, batch.indexCount(), submit.blend, white, drawShader.c_str(), nullptr, 0,
                half, m_softDistance);
            tagSecond(renderSystem, drawShader);
        };
        // The cards' two meshes: an emitter draws cards or meshes, never both.
        send(m_batchMesh, fullVertices, fullIndices, false);
        send(m_batchHalf, halfVertices, halfIndices, true);
        return;
    }

    for (std::uint32_t idx : order)
    {
        const Particle& particle = m_particles[idx];
        const float t = std::min(1.f, particle.age / std::max(particle.lifetime, 0.001f));
        const vector3 size = sizeScale(particle);
        vector3 rgb;
        float alpha = 1.f;
        particleColor(particle, t, rgb, alpha);
        rgb = rgb * m_emission;
        alpha *= cameraFade(view, nodeWorld, particle);
        const float color[4] = {rgb.x, rgb.y, rgb.z, alpha};
        const vector3 worldPos = toWorldPosition(nodeWorld, particle.position);
        const vector3 simVel = particle.velocity + particle.pathVelocity;
        const vector3 worldVel = m_localSpace ? transformVector(nodeWorld, simVel) : simVel;
        const Matrix4 world = instanceWorld(view, nodeWorld, worldPos, size, particle.angle, worldVel, &particle);
        if (submit.forward)
        {
            renderSystem.drawForward(mesh, texture, world, 0, mesh.indexCount(), color, drawShader.c_str());
        }
        else
        {
            renderSystem.drawTransparent(
                mesh,
                texture,
                world,
                0,
                mesh.indexCount(),
                submit.blend,
                color,
                drawShader.c_str(),
                nullptr,
                0,
                submit.blend != TransparentBlend::Subtract && renderSystem.isLowFrequency(world, mesh.bounds()),
                drawShader == "particle" ? m_softDistance : 0.f);
            tagSecond(renderSystem, drawShader);
        }
    }
}

void ParticleEmitter::submitTrails(
    RenderSystem& renderSystem,
    Texture* texture,
    const Matrix4& view,
    const Matrix4& nodeWorld)
{
    if (!m_trail.enabled || (m_trails.empty() && m_orphanTrails.empty()))
    {
        return;
    }

    const Matrix4 camera = view.inverse();
    const vector3 cameraForward{camera.m[8], camera.m[9], camera.m[10]};
    const vector3 cameraRight{camera.m[0], camera.m[1], camera.m[2]};
    const vector3 origin{nodeWorld.m[12], nodeWorld.m[13], nodeWorld.m[14]};

    struct Sample
    {
        vector3 world;
        float size = 0.f;
        vector3 color{1.f, 1.f, 1.f};
        float alpha = 1.f;
    };
    std::vector<Vertex> vertices;
    std::vector<std::uint32_t> indices;

    auto appendRibbon = [&](const std::vector<Sample>& samples) {
        const int count = static_cast<int>(samples.size());
        if (count < 2)
        {
            return;
        }
        vector3 previousSide = cameraRight;
        bool hasSide = false;
        for (int i = 0; i < count - 1; ++i)
        {
            const Sample& a = samples[static_cast<std::size_t>(i)];
            const Sample& b = samples[static_cast<std::size_t>(i + 1)];
            const vector3 delta = b.world - a.world;
            if (delta.lengthSquared() < 1.0e-8f)
            {
                continue;
            }
            vector3 side = cross(delta, cameraForward);
            if (side.lengthSquared() < 1.0e-8f)
            {
                side = cameraRight;
            }
            side = side.normalized();
            if (hasSide && dot(side, previousSide) < 0.f)
            {
                side = -side;
            }
            hasSide = true;
            previousSide = side;

            const float alongA = static_cast<float>(i) / static_cast<float>(count - 1);
            const float alongB = static_cast<float>(i + 1) / static_cast<float>(count - 1);
            auto halfWidth = [&](const Sample& sample, float along) {
                const float base =
                    m_trail.sizeAffectsWidth ? sample.size * m_trail.width : m_trail.width;
                return 0.5f * base * along;
            };
            const float halfA = halfWidth(a, alongA);
            const float halfB = halfWidth(b, alongB);
            if (halfA <= 1.0e-5f && halfB <= 1.0e-5f)
            {
                continue;
            }
            const vector3 corners[4] = {
                a.world - side * halfA,
                a.world + side * halfA,
                b.world + side * halfB,
                b.world - side * halfB,
            };
            const float alongs[4] = {alongA, alongA, alongB, alongB};
            const Sample* sources[4] = {&a, &a, &b, &b};
            const float vs[4] = {0.f, 1.f, 1.f, 0.f};
            const std::uint32_t base = static_cast<std::uint32_t>(vertices.size());
            for (int c = 0; c < 4; ++c)
            {
                Vertex vertex;
                vertex.position = corners[c] - origin;
                vertex.texCoord = {alongs[c], vs[c]};
                vertex.normal = {0.f, 0.f, 1.f};
                vertex.tangent = {1.f, 0.f, 0.f};
                vertex.bitangentSign = 1.f;
                vertex.color = sources[c]->color;
                vertex.alpha = sources[c]->alpha * alongs[c];
                vertices.push_back(vertex);
            }
            indices.push_back(base + 0);
            indices.push_back(base + 1);
            indices.push_back(base + 2);
            indices.push_back(base + 0);
            indices.push_back(base + 2);
            indices.push_back(base + 3);
        }
    };

    auto pushStored = [&](std::vector<Sample>& samples, const ParticleTrail& trail) {
        for (int i = 0; i < trail.count; ++i)
        {
            const TrailPoint& point = trail.points[i];
            samples.push_back(Sample{
                toWorldPosition(nodeWorld, point.position),
                point.size,
                point.color,
                point.alpha,
            });
        }
    };

    for (std::size_t i = 0; i < m_particles.size() && i < m_trails.size(); ++i)
    {
        const Particle& particle = m_particles[i];
        std::vector<Sample> samples;
        samples.reserve(static_cast<std::size_t>(m_trails[i].count) + 1);
        pushStored(samples, m_trails[i]);
        float size = particle.size;
        vector3 rgb = particle.color;
        float alpha = particle.alphaStart;
        particleAppearance(particle, size, rgb, alpha);
        const vector3 head = toWorldPosition(nodeWorld, particle.position);
        if (samples.empty() || (samples.back().world - head).lengthSquared() > 1.0e-8f)
        {
            samples.push_back(Sample{head, size, rgb, alpha});
        }
        appendRibbon(samples);
    }
    for (const ParticleTrail& trail : m_orphanTrails)
    {
        std::vector<Sample> samples;
        samples.reserve(static_cast<std::size_t>(trail.count));
        pushStored(samples, trail);
        appendRibbon(samples);
    }
    if (indices.empty())
    {
        return;
    }

    m_trailMesh.setVertices(std::move(vertices));
    m_trailMesh.setIndices(std::move(indices));
    std::string shaderName;
    resolveDrawSurface(shaderName, texture);
    const ParticleSubmit shading = particleSubmit(shaderName, m_shading);
    const std::string drawShader = particleDrawShader(shaderName, m_shading);
    const float white[4] = {1.f, 1.f, 1.f, 1.f};
    const Matrix4 batchWorld = Matrix4::translation(origin);
    if (shading.forward)
    {
        renderSystem.drawForward(
            m_trailMesh, texture, batchWorld, 0, m_trailMesh.indexCount(), white, drawShader.c_str());
        return;
    }
    renderSystem.drawTransparent(
        m_trailMesh,
        texture,
        batchWorld,
        0,
        m_trailMesh.indexCount(),
        shading.blend,
        white,
        drawShader.c_str(),
        nullptr,
        0,
        false);
    tagSecond(renderSystem, drawShader);
}

bool ParticleEmitter::holdsUnseen() const
{
    if (m_playMode != ParticlePlayMode::Loop || !m_playing)
    {
        return false;
    }
    // An emitter tree goes on as one: the fed one needs its sources moving, and the one
    // that feeds it may be out of view while its children are not.
    if (m_link.enabled || m_feedsChildren)
    {
        return false;
    }
    if (m_renderMode == ParticleRenderMode::Prefab || !m_prefabId.empty() || !m_birthPrefab.empty() ||
        !m_collisionPrefab.empty() || !m_deathPrefab.empty() || m_collide)
    {
        return false;
    }
    // Particles that are bodies in the physics world.
    if (m_renderMode == ParticleRenderMode::Mesh && !m_meshId.empty() && m_meshCollider != ParticleMeshCollider::None)
    {
        return false;
    }
    return true;
}

bool ParticleEmitter::outOfView(
    const RenderSystem& renderSystem, const Mesh& mesh, const Matrix4& nodeWorld, float& farthest) const
{
    farthest = 0.f;
    const vector3 origin{nodeWorld.m[12], nodeWorld.m[13], nodeWorld.m[14]};
    // How far from its particle a drawn thing reaches, for a size of 1: a card's corner is
    // 0.71 away, a mesh's as far as the corner of its box.
    float reach = 1.f;
    if (m_renderMode == ParticleRenderMode::Mesh && !m_meshId.empty() && !mesh.bounds().empty)
    {
        const Aabb& local = mesh.bounds();
        const vector3 corner{
            std::max(std::fabs(local.min.x), std::fabs(local.max.x)),
            std::max(std::fabs(local.min.y), std::fabs(local.max.y)),
            std::max(std::fabs(local.min.z), std::fabs(local.max.z))};
        reach = std::max(1.f, corner.length());
    }
    // A scaled node scales what a local emitter draws.
    float nodeScale = 1.f;
    for (int column = 0; column < 3; ++column)
    {
        const vector3 axis{nodeWorld.m[column * 4], nodeWorld.m[column * 4 + 1], nodeWorld.m[column * 4 + 2]};
        nodeScale = std::max(nodeScale, axis.length());
    }
    const bool stretched = m_renderMode == ParticleRenderMode::StretchedBillboard;
    Aabb box;
    float pad = 0.f;
    for (const Particle& particle : m_particles)
    {
        const vector3 at = toWorldPosition(nodeWorld, particle.position);
        expandAabb(box, at);
        farthest = std::max(farthest, (at - origin).length());
        const vector3 size = sizeScale(particle);
        float around = std::max(std::fabs(size.x), std::max(std::fabs(size.y), std::fabs(size.z))) * reach;
        if (stretched)
        {
            around += std::fabs(size.y * m_lengthScale) + particle.velocity.length() * std::fabs(m_velocityScale);
        }
        pad = std::max(pad, around);
    }
    const auto addTrail = [&](const ParticleTrail& trail) {
        for (int i = 0; i < trail.count && i < kMaxTrailPoints; ++i)
        {
            const vector3 at = toWorldPosition(nodeWorld, trail.points[i].position);
            expandAabb(box, at);
            farthest = std::max(farthest, (at - origin).length());
            pad = std::max(pad, std::fabs(trail.points[i].size));
        }
    };
    for (const ParticleTrail& trail : m_trails)
    {
        addTrail(trail);
    }
    for (const ParticleTrail& trail : m_orphanTrails)
    {
        addTrail(trail);
    }
    if (box.empty)
    {
        // Nothing to draw: nothing to say about it.
        return false;
    }
    // Where it emits from as well: an emitter that was held far away and whose node has
    // since come into view has to be seen, or it would wait for ever beside its old particles.
    expandAabb(box, origin);
    pad = pad * nodeScale + 0.05f;
    farthest += pad;
    box.min = box.min - vector3{pad, pad, pad};
    box.max = box.max + vector3{pad, pad, pad};
    return !renderSystem.boxInView(box);
}

void ParticleEmitter::submit(
    RenderSystem& renderSystem,
    const Mesh& mesh,
    Texture* texture,
    const Matrix4& view,
    const Matrix4& nodeWorld)
{
    // Prefab draws the instance. The card and the ribbon stay off, including when the id is empty.
    if (m_renderMode == ParticleRenderMode::Prefab)
    {
        return;
    }
    // A level of detail that hides it. Not "unseen": that would hold the simulation, and
    // here the particles alive have to finish.
    if (m_lodLevel > 0 && static_cast<std::size_t>(m_lodLevel) <= m_lod.levels.size() &&
        m_lod.levels[static_cast<std::size_t>(m_lodLevel) - 1].hidden)
    {
        m_unseen = false;
        m_reachUnseen = false;
        m_unseenTime = 0.f;
        m_unseenReach = 0.f;
        return;
    }
    // Before any card is built: an emitter the camera does not see builds none.
    float farthest = 0.f;
    m_unseen = outOfView(renderSystem, mesh, nodeWorld, farthest);
    if (m_unseen)
    {
        // How far its particles have reached since it went unseen, with a quarter to spare
        // for the ones that go faster than those seen so far: while that ball about the node
        // is in view, particles may be on their way into it, and the emitter goes on.
        m_unseenReach = std::max(m_unseenReach, farthest * 1.25f);
        const vector3 origin{nodeWorld.m[12], nodeWorld.m[13], nodeWorld.m[14]};
        const vector3 reach{m_unseenReach, m_unseenReach, m_unseenReach};
        Aabb ball;
        expandAabb(ball, origin - reach);
        expandAabb(ball, origin + reach);
        m_reachUnseen = !renderSystem.boxInView(ball);
        return;
    }
    m_reachUnseen = false;
    m_unseenTime = 0.f;
    m_unseenReach = 0.f;
    // None skips the card. Billboard modes use the quad. Mesh draws meshId.
    // An empty mesh draws the quad only for a saved texture or a custom shader, and only
    // while no material is set. A material draws the mesh and leaves the quad to billboards.
    const bool quadMode = m_renderMode == ParticleRenderMode::Billboard ||
                          m_renderMode == ParticleRenderMode::HorizontalBillboard ||
                          m_renderMode == ParticleRenderMode::VerticalBillboard ||
                          m_renderMode == ParticleRenderMode::StretchedBillboard;
    const bool meshMode = m_renderMode == ParticleRenderMode::Mesh;
    const bool legacyQuad =
        !m_textureFile.empty() || (!m_shader.empty() && m_shader != "particle");
    const bool drawQuad = quadMode || (meshMode && m_meshId.empty() && m_materialId.empty() && legacyQuad);
    const bool drawMesh = meshMode && !m_meshId.empty();
    // Sphere, box, capsule, and mesh colliders draw the runtime node. None keeps this card.
    const bool bodyDraw = meshMode && m_meshCollider != ParticleMeshCollider::None && !m_meshId.empty();
    if (!bodyDraw && (drawQuad || drawMesh) && !m_particles.empty())
    {
        if (drawMesh && mesh.indexCount() != 0)
        {
            submitUnbatched(renderSystem, mesh, texture, view, nodeWorld);
        }
        else if (drawQuad)
        {
            submitBatched(renderSystem, texture, view, nodeWorld);
        }
    }
    submitTrails(renderSystem, texture, view, nodeWorld);
    submitRibbon(renderSystem, texture, view, nodeWorld);
}

} // namespace mh
