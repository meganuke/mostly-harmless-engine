#pragma once

#include "MostlyHarmless/Api.h"
#include "MostlyHarmless/AnimCurve.h"
#include "MostlyHarmless/Mesh.h"
#include "MostlyHarmless/NodeObject.h"
#include "MostlyHarmless/Quaternion.h"
#include "MostlyHarmless/RenderSystem.h"
#include "MostlyHarmless/Vector3.h"

#include <algorithm>
#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>

namespace mh
{

class Mesh;
class Node;
class PhysicsWorld;
class Scene;
class Texture;
struct Matrix4;

enum class ParticleShading
{
    Alpha = 0,
    Additive = 1,
    Opaque = 2,
    // Darkens the picture behind the particle. White leaves it unchanged.
    Multiply = 3,
    // Takes the particle's colour away from the picture behind it (never under black):
    // dark smoke, a shadow, the negative of a glow. Particles drawn with the particle
    // shader; a sprite draws it as Alpha. Always at full resolution.
    Subtract = 4
};

// Spawn volume for emitOne. Default Point spawns at the origin.
// Cone is a torch: spawn at tip; coneAngleDeg opens the velocity fan (not a fill volume).
// Velocity mode follows shape (see emitOne): Cone = aim+fan; Sphere/Box = radial
// from shape center along spawn offset; Point = aim + anisotropic spread.
enum class EmissionShape
{
    Point = 0,
    Sphere = 1,
    Box = 2,
    Cone = 3,
    // Ring or disc in the node-local XY plane. Velocity is radial from the center.
    Circle = 4,
    // A segment along node-local X. Velocity is the aim, as for Point.
    Line = 5
};

// Where on the circle arc each particle starts. Random draws an angle. Loop sweeps
// the arc arcSpeed times per second of emitter time. PingPong sweeps it back and forth.
enum class CircleArcMode
{
    Random = 0,
    Loop = 1,
    PingPong = 2,
    // Each particle takes the next of arcSteps equal steps of the arc, in the order they
    // are born (backwards with a negative arcSteps): a ring of evenly spaced particles.
    Step = 3
};

MH_API const char* circleArcModeName(CircleArcMode mode);
MH_API bool circleArcModeFromName(const std::string& name, CircleArcMode& mode);

// Mesh render mode orientation. Local follows the emitter rotation, parent included.
// World keeps the mesh on world axes. View turns it to the
// camera like a billboard. Velocity points the mesh +Z along the particle velocity.
enum class ParticleRenderAlignment
{
    Local = 0,
    World = 1,
    View = 2,
    Velocity = 3
};

MH_API const char* particleRenderAlignmentName(ParticleRenderAlignment alignment);
MH_API bool particleRenderAlignmentFromName(const std::string& name, ParticleRenderAlignment& alignment);

// Emitter clock play mode (emission window). Independent of per-particle lifetime.
enum class ParticlePlayMode
{
    Loop = 0,
    Once = 1
};

// How each particle is drawn. Billboard faces the camera. Horizontal lies on the
// ground and spins around Y. Vertical stands up and yaws toward the camera.
// Mesh uses the mesh id. An empty mesh draws the quad only when no material is
// set and a texture or a shader other than particle is saved. It follows the
// emitter world rotation, parent included. particle.angle spins around that
// mesh Z. A mesh collider other than None builds a runtime node instead of the
// card. None draws no card. Prefab instantiates prefabId. The card, the
// ribbon, color, shading, and the emitter collision module stay off.
// StretchedBillboard lays the quad's U axis along the velocity on screen and
// turns it to the camera around that axis. The head (u = 1) sits on the particle
// and the tail trails behind. Width is the size. Length is
// size * lengthScale + |velocity| * velocityScale. A still particle draws a billboard.
enum class ParticleRenderMode
{
    Billboard = 0,
    Mesh = 1,
    None = 2,
    HorizontalBillboard = 3,
    VerticalBillboard = 4,
    Prefab = 5,
    StretchedBillboard = 6
};

MH_API const char* particleRenderModeName(ParticleRenderMode mode);
MH_API bool particleRenderModeFromName(const std::string& name, ParticleRenderMode& mode);

// Mesh render mode only. None keeps the card. Sphere, Box, and Capsule are
// dynamic and take their size from the mesh box times the particle size.
// The capsule's longest box axis is its height. Mesh stays static.
// A new emitter starts on Sphere. A saved file with no key loads as None.
enum class ParticleMeshCollider
{
    None = 0,
    Sphere = 1,
    Box = 2,
    Capsule = 3,
    Mesh = 4
};

MH_API const char* particleMeshColliderName(ParticleMeshCollider collider);
MH_API bool particleMeshColliderFromName(const std::string& name, ParticleMeshCollider& collider);

// Noise sample dimensions. Low moves on X. Medium moves on X and Y. High moves on X, Y, and Z.
enum class ParticleNoiseQuality
{
    Low = 0,
    Medium = 1,
    High = 2
};

MH_API const char* particleNoiseQualityName(ParticleNoiseQuality quality);
MH_API bool particleNoiseQualityFromName(const std::string& name, ParticleNoiseQuality& quality);

// What a force field does to the particles it reaches.
//   Directional  pushes along `axis`: wind, or a gravity of its own. strength is m/s².
//   Radial       pushes away from `position` (m/s²); a negative strength pulls toward it,
//                which makes `position` a target the particles go to.
//   Vortex       turns the particles around the line through `position` along `axis`.
//                strength is degrees per second. They keep their distance to the line.
//   Turbulence   pushes along a noise field that changes with place and time (m/s²).
//   Drag         slows them: velocity loses `strength` of itself per second.
enum class ParticleForceType
{
    Directional = 0,
    Radial = 1,
    Vortex = 2,
    Turbulence = 3,
    Drag = 4
};

MH_API const char* particleForceTypeName(ParticleForceType type);
MH_API bool particleForceTypeFromName(const std::string& name, ParticleForceType& type);

// Where a force field reaches. None: everywhere. Sphere: within `radius` of `position`.
// Tube: within `radius` of the line through `position` along `axis`. Cone: within
// `coneAngle` degrees of `axis`, seen from `position`, and within `radius` along it.
enum class ParticleForceFalloff
{
    None = 0,
    Sphere = 1,
    Tube = 2,
    Cone = 3
};

MH_API const char* particleForceFalloffName(ParticleForceFalloff falloff);
MH_API bool particleForceFalloffFromName(const std::string& name, ParticleForceFalloff& falloff);

class MH_API ParticleEmitter : public NodeObject
{
public:
    ParticleEmitter();

    // Force fields: what moves the particles after they are born, besides gravity. Up to
    // kMaxForces, applied in order every step. Saved as "forces". None by default.
    // position and axis are in the node's space, so the fields move with the emitter;
    // worldSpace makes them fixed points of the scene instead (a target the game sets with
    // setForcePosition). Inside a falloff shape the strength fades from full at the centre
    // (or at minRadius) to nothing at radius, by (1 - d)^power; nearer than minRadius a
    // Radial field does nothing, so particles pulled to a point do not shake around it.
    // overLifetime multiplies the strength over each particle's life.
    // Fields do not move particles that are prefabs or physics bodies. With Velocity over
    // Lifetime on, what the fields add rides on top of that module's speed.
    struct ForceField
    {
        bool enabled = true;
        ParticleForceType type = ParticleForceType::Directional;
        float strength = 1.f;
        vector3 position{0.f, 0.f, 0.f};
        vector3 axis{0.f, 1.f, 0.f};
        bool worldSpace = false;
        ParticleForceFalloff falloff = ParticleForceFalloff::None;
        float radius = 5.f;
        float minRadius = 0.f;
        float power = 1.f;
        float coneAngle = 30.f;
        // Turbulence: how fine the field is (cycles per metre) and how fast it changes.
        float frequency = 0.5f;
        float scrollSpeed = 0.5f;
        FloatOverLifetimeModule overLifetime{};
    };
    static constexpr int kMaxForces = 8;
    void setForces(std::vector<ForceField> forces);
    const std::vector<ForceField>& forces() const { return m_forces; }
    // Moves one field: the target of an attraction that follows something in the game.
    void setForcePosition(int index, const vector3& position);

    // Levels of detail by distance from the camera to the emitter's node. Off by default.
    // Each level starts at its distance (metres) and holds until the next one; nearer than
    // the first the emitter is whole. rateScale multiplies the rate and the burst counts
    // (0 emits nothing: the particles alive finish and no more come). hidden draws nothing
    // and emits nothing. Up to kMaxLodLevels, kept sorted by distance. Saved as "lod".
    // The distance is the one of the last draw, so the level is a frame late.
    struct LodLevel
    {
        float distance = 30.f;
        float rateScale = 0.5f;
        bool hidden = false;
        // A hidden level that goes on emitting and simulating (at rateScale) without being
        // drawn, so the effect is whole the moment the camera comes back near. Off, hidden
        // emits nothing.
        bool emitWhileHidden = false;
    };
    struct LodSettings
    {
        bool enabled = false;
        std::vector<LodLevel> levels;
    };
    static constexpr int kMaxLodLevels = 4;
    void setLod(LodSettings lod);
    const LodSettings& lod() const { return m_lod; }
    // 0 is whole; 1.. is levels[level - 1]. Runtime.
    int lodLevel() const { return m_lodLevel; }
    // What update sets the level from; submit calls it with the camera's place.
    void setLodCameraDistance(float distance);

    // The texture slides over the card: U and V per second of the particle's life. For a
    // texture that repeats; it makes no sense with a sheet of frames. Saved as "uvScroll".
    // On a mesh (Render Mode Mesh, drawn with the particle shader) it slides too, and so do
    // the sheet of frames and flipU work there: the mesh's own coordinate, 0 to 1, is laid
    // over the particle's cell. With any of the three the meshes of an emitter are built
    // each frame and drawn together, as the cards are; without, a mesh is drawn as it is.
    void setUvScroll(float u, float v)
    {
        m_uvScrollU = u;
        m_uvScrollV = v;
    }
    float uvScrollU() const { return m_uvScrollU; }
    float uvScrollV() const { return m_uvScrollV; }
    // The share of particles (0..1) born with the texture mirrored left to right, so a
    // crowd of cards does not show the same picture. Saved as "flipU".
    void setFlipU(float probability) { m_flipU = std::max(0.f, std::min(1.f, probability)); }
    float flipU() const { return m_flipU; }
    // A sheet of frames fades from each frame into the next instead of jumping. Saved as
    // "frameBlend". Cards drawn with the particle shader only.
    void setFrameBlend(bool enabled) { m_frameBlend = enabled; }
    bool frameBlend() const { return m_frameBlend; }
    // Multiplies the colour past 1 so the bloom takes it. 1 leaves it as it is. Saved as
    // "emission". Cards drawn with the particle shader only.
    void setEmission(float emission) { m_emission = std::max(0.f, std::min(15.9f, emission)); }
    float emission() const { return m_emission; }
    // The card's four corners, each with a place and a colour of its own: a card that is
    // not a rectangle (a blade, a wedge, a beam that widens) or that fades to one side.
    // Places are in card sizes from the card's centre, in the order lower left, lower right,
    // upper right, upper left; the plain card is (-0.5, -0.5), (0.5, -0.5), (0.5, 0.5),
    // (-0.5, 0.5). Colours multiply the particle's own, alpha included. Cards only, in
    // every billboard mode; a ring keeps its own shape. Off by default. Saved as "corners".
    struct CardCorners
    {
        bool enabled = false;
        float position[4][2]{{-0.5f, -0.5f}, {0.5f, -0.5f}, {0.5f, 0.5f}, {-0.5f, 0.5f}};
        float color[4][4]{{1.f, 1.f, 1.f, 1.f}, {1.f, 1.f, 1.f, 1.f}, {1.f, 1.f, 1.f, 1.f}, {1.f, 1.f, 1.f, 1.f}};
    };
    void setCorners(const CardCorners& corners) { m_corners = corners; }
    const CardCorners& corners() const { return m_corners; }

    // The part of the texture the emitter draws from: a place (its left and its top) and a
    // size, in shares of the texture; (0, 0, 1, 1) is all of it. The sheet of frames, the
    // ribbon and a mesh's own coordinates are laid inside that part. For one picture of an
    // atlas that is not a cell of a grid. Saved as "uvRect" [x, y, width, height].
    void setUvRect(float x, float y, float width, float height)
    {
        m_uvRect[0] = x;
        m_uvRect[1] = y;
        m_uvRect[2] = width;
        m_uvRect[3] = height;
    }
    const float* uvRect() const { return m_uvRect; }
    bool uvRectSet() const
    {
        return m_uvRect[0] != 0.f || m_uvRect[1] != 0.f || m_uvRect[2] != 1.f || m_uvRect[3] != 1.f;
    }

    // The card's pivot: where the particle is on its card, as an offset of the card's centre
    // from the particle in card sizes (x along its width, y along its height). (0, 0.5)
    // stands the card on the particle; (0.5, 0) hangs it to one side. Cards and rings, in
    // every billboard mode; it turns with the card. Off at zero. Saved as "pivot".
    void setPivot(float x, float y)
    {
        m_pivotX = x;
        m_pivotY = y;
    }
    float pivotX() const { return m_pivotX; }
    float pivotY() const { return m_pivotY; }
    // Soft particles: a card fades where it comes within this many metres of what is drawn
    // behind it, instead of ending in a line where it crosses the floor or a wall. 0 turns
    // it off. Saved as "softDistance". Cards drawn with the particle shader only.
    void setSoftDistance(float metres) { m_softDistance = std::max(0.f, metres); }
    float softDistance() const { return m_softDistance; }
    // Camera fade: a particle is gone at nearMetres in front of the camera and whole from
    // farMetres on, so a cloud the camera goes through does not fill the screen. Off while
    // far is not past near. Saved as "cameraFade" [near, far]. Whatever the shader.
    void setCameraFade(float nearMetres, float farMetres)
    {
        m_cameraFadeNear = std::max(0.f, nearMetres);
        m_cameraFadeFar = std::max(0.f, farMetres);
    }
    float cameraFadeNear() const { return m_cameraFadeNear; }
    float cameraFadeFar() const { return m_cameraFadeFar; }

    // Dissolve: the card is cut where the texture's alpha is under a threshold that moves
    // over the particle's life (0 cuts nothing, 1 everything), and what is left within
    // edgeWidth of the cut takes edgeColor times edgeIntensity: paper burning away, a
    // shield wearing out. Saved as "cutoff". Cards drawn with the particle shader only.
    struct CutoffSettings
    {
        bool enabled = false;
        FloatCurve threshold{};
        float edgeWidth = 0.05f;
        vector3 edgeColor{1.f, 0.5f, 0.1f};
        float edgeIntensity = 2.f;
    };
    void setCutoff(CutoffSettings cutoff);
    const CutoffSettings& cutoff() const { return m_cutoff; }

    // A second texture mixed into the first one: a mask that eats the card, a noise that
    // slides over a flame, a texture that bends the first one's coordinates. It has its own
    // scale and slides on its own (scroll: U and V per second of the emitter's clock), on
    // the card's coordinate; with a sheet of frames that coordinate is the sheet's, so one
    // turn of the second texture spans the whole sheet (scale it by the sheet's columns and
    // rows to have it once per frame). Off while file is empty. Saved as "secondTexture".
    // Whatever is drawn with the particle shader: cards, mesh particles, trails, the ribbon.
    enum class SecondTextureMode
    {
        Mask = 0,     // the card's alpha times the second's red times its alpha
        Multiply = 1, // colour and alpha times the second's
        Add = 2,      // the second's colour added
        Subtract = 3, // the second's colour taken away
        Blend = 4,    // the second's colour over the first's, by the second's alpha
        Distort = 5   // the second's red and green push the first texture's coordinate
    };
    struct SecondTexture
    {
        std::string file;
        SecondTextureMode mode = SecondTextureMode::Mask;
        // How much of it: 0 none, 1 whole. For Distort, the push in turns of the texture
        // at full red or green (0.1 is already a lot).
        float strength = 1.f;
        float scaleU = 1.f;
        float scaleV = 1.f;
        float scrollU = 0.f;
        float scrollV = 0.f;
    };
    void setSecondTexture(SecondTexture second);
    const SecondTexture& secondTexture() const { return m_second; }
    static const char* secondTextureModeName(SecondTextureMode mode);
    static bool secondTextureModeFromName(const std::string& name, SecondTextureMode& mode);
    // The loaded texture of secondTexture().file, which whoever draws the emitter sets
    // before submit (Scene::draw does). Null draws without it. Not owned, not saved.
    void setSecondTextureHandle(Texture* texture) { m_secondHandle = texture; }

    // A particle dies when it goes into, or out of, a box or a sphere, or crosses to the
    // far side of a plane (the side `normal` points away from). In the node's space, or
    // the scene's with worldSpace. size is the box's half extents; its x is the sphere's
    // radius. Dying this way is dying: the death sub-emitter fires. Saved as "killRule".
    enum class KillShape
    {
        None = 0,
        Box = 1,
        Sphere = 2,
        Plane = 3
    };
    struct KillRule
    {
        KillShape shape = KillShape::None;
        vector3 center{0.f, 0.f, 0.f};
        vector3 size{1.f, 1.f, 1.f};
        vector3 normal{0.f, 1.f, 0.f};
        // Box and sphere: true kills what is inside, false what leaves.
        bool killInside = false;
        bool worldSpace = false;
    };
    // "none", "box", "sphere", "plane" as saved.
    static const char* killShapeName(KillShape shape);
    static bool killShapeFromName(const std::string& name, KillShape& shape);
    void setKillRule(KillRule rule) { m_killRule = rule; }
    const KillRule& killRule() const { return m_killRule; }

    // Seconds between play and the first particle (and the first burst). Saved as
    // "startDelay". A loop that comes round again does not wait again.
    void setStartDelay(float seconds) { m_startDelay = std::max(0.f, seconds); }
    float startDelay() const { return m_startDelay; }

    // Line shape: where along node-local X particles are born, centred on the node.
    void setLineLength(float length) { m_lineLength = std::max(0.f, length); }
    float lineLength() const { return m_lineLength; }

    // How fast this emitter's time runs: 1 as it is, 0.5 half speed, 2 double. Saved as
    // "simulationSpeed".
    void setSimulationSpeed(float speed) { m_simulationSpeed = std::max(0.f, speed); }
    float simulationSpeed() const { return m_simulationSpeed; }

    // Holds the emitter as it is: nothing is born, moves or dies, and it is still drawn.
    // Not saved. stepPaused moves a paused emitter on by that many seconds on its next
    // update, to look at an effect a frame at a time.
    void setPaused(bool paused) { m_paused = paused; }
    bool paused() const { return m_paused; }
    void stepPaused(float seconds) { m_pausedStep += std::max(0.f, seconds); }

    void setRate(float rate) { m_rate = rate; }
    float rate() const { return m_rate; }

    // lifetimeMin/Max: per-particle lifetime range. setLifetime / lifetime keep
    // single-value compat (sets/reads both ends as equal via max).
    void setLifetimeMin(float seconds) { m_lifetimeMin = seconds; }
    float lifetimeMin() const { return m_lifetimeMin; }
    void setLifetimeMax(float seconds) { m_lifetimeMax = seconds; }
    float lifetimeMax() const { return m_lifetimeMax; }
    void setLifetime(float seconds)
    {
        m_lifetimeMin = seconds;
        m_lifetimeMax = seconds;
    }
    float lifetime() const { return m_lifetimeMax; }

    // Immortal: a particle is not removed when its life ends. It stays, and everything
    // that goes by its life (the over-lifetime modules, the sheet) holds what it was at the
    // end; it still moves and turns. It goes when a kill rule takes it, when it dies with
    // its parent's particle (parentParticles), or when the particles are cleared. The
    // emitter stays full once it has its most, and never counts as done. Off by default.
    // Saved as "immortal".
    void setImmortal(bool enabled) { m_immortal = enabled; }
    bool immortal() const { return m_immortal; }

    void setSizeMin(float size) { m_sizeMin = size; }
    float sizeMin() const { return m_sizeMin; }
    void setSizeMax(float size) { m_sizeMax = size; }
    float sizeMax() const { return m_sizeMax; }
    void setSize(float size)
    {
        m_sizeMin = size;
        m_sizeMax = size;
    }
    float size() const { return m_sizeMax; }

    // 3D start size. Off, every axis is the scalar size above. On, each particle
    // draws one random t and takes min3 + (max3 - min3) * t per axis, so the
    // aspect holds. Billboards use X as width and Y as height. Mesh uses all three.
    // Saved as "size3D", "size3DMin", and "size3DMax".
    void setSize3D(bool enabled) { m_size3D = enabled; }
    bool size3D() const { return m_size3D; }
    void setSize3DMin(const vector3& size) { m_size3DMin = size; }
    const vector3& size3DMin() const { return m_size3DMin; }
    void setSize3DMax(const vector3& size) { m_size3DMax = size; }
    const vector3& size3DMax() const { return m_size3DMax; }

    // Start angle in degrees. Each particle picks once between the two values.
    // Equal ends skip the random draw. Rotation over lifetime spins from there.
    void setRotationMin(float degrees) { m_rotationMin = degrees; }
    float rotationMin() const { return m_rotationMin; }
    void setRotationMax(float degrees) { m_rotationMax = degrees; }
    float rotationMax() const { return m_rotationMax; }
    void setRotation(float degrees)
    {
        m_rotationMin = degrees;
        m_rotationMax = degrees;
    }

    // Point/Cone launch aim, in node-local m/s. Sphere/Box stay radial and ignore it.
    // When Speed min equals max and this vector is longer, the length is the launch
    // speed, so (0, 12, 0) leaves at 12 m/s and is not normalized away. Speed 0 stays 0.
    void setVelocity(const vector3& velocity) { m_velocity = velocity; }
    const vector3& velocity() const { return m_velocity; }

    // A launch velocity of its own, whatever the shape: each particle adds one drawn
    // between min and max, axis by axis, in the node's space (m/s). With Speed at 0 it is
    // the whole launch: a box of velocities, where Spread and the shapes give a fan or a
    // burst from the centre. Off while both are zero. Saved as "velocityRange".
    void setVelocityRange(const vector3& min, const vector3& max)
    {
        m_velocityRangeMin = min;
        m_velocityRangeMax = max;
    }
    const vector3& velocityRangeMin() const { return m_velocityRangeMin; }
    const vector3& velocityRangeMax() const { return m_velocityRangeMax; }

    // An acceleration of its own for each particle: one drawn between min and max, axis by
    // axis, in the node's space as it was when the particle was born (m/s²). A force field
    // pushes every particle alike; this one is each particle's. Off while both are zero.
    // Saved as "accelerationRange". It does not move prefabs or physics bodies.
    void setAccelerationRange(const vector3& min, const vector3& max)
    {
        m_accelerationRangeMin = min;
        m_accelerationRangeMax = max;
    }
    const vector3& accelerationRangeMin() const { return m_accelerationRangeMin; }
    const vector3& accelerationRangeMax() const { return m_accelerationRangeMax; }

    // Position over lifetime: a place of its own for each particle over its life, added to
    // where the simulation has it. Three curves over the life, in metres, in the node's
    // space as it was when the particle was born (a fed emitter: the frame it was born in).
    // With no launch speed and no gravity it is the whole path: from one point to another
    // with an easing, or along any curve. The random curve modes give each particle its own
    // path between two. The velocity a stretched billboard and the Velocity alignment read
    // includes it. Off by default. Saved as "positionOverLifetime".
    struct PositionOverLifetime
    {
        bool enabled = false;
        FloatCurve x{};
        FloatCurve y{};
        FloatCurve z{};
        PositionOverLifetime()
        {
            x.constant = x.constantMax = 0.f;
            y.constant = y.constantMax = 0.f;
            z.constant = z.constantMax = 0.f;
        }
    };
    void setPositionOverLifetime(PositionOverLifetime path);
    const PositionOverLifetime& positionOverLifetime() const { return m_path; }

    // Rotation in three axes. Off, a particle has the one angle above: a card turns in the
    // plane it is drawn in. On, each particle has an orientation of its own:
    //   start + velocity * age + acceleration * age² / 2 (+ the curves at its life),
    // in degrees about X, Y and Z, each drawn once between its two ends when the particle is
    // born; applied Z first, then X, then Y, as a node's rotation is. With aboutAxis the turn
    // is about one axis drawn between axisMin and axisMax instead, and its angle is the X of
    // all of the above. The single angle still spins the card about its own Z afterwards.
    // What it turns: a card in Render Mode Billboard stops facing the camera and stands in
    // space, in the frame Render Alignment names (Local: the node's, card on its XY plane);
    // a ring with it; a mesh in Render Mode Mesh. The other billboard modes ignore it.
    // An emitter fed by this one's particles (parentParticles with rotation other than
    // Never) is born in, and carried with, the whole orientation instead of the one angle,
    // and its own free cards and meshes stand in that frame.
    // Off by default. Saved as "rotation3D".
    struct Rotation3D
    {
        bool enabled = false;
        vector3 startMin{0.f, 0.f, 0.f};
        vector3 startMax{0.f, 0.f, 0.f};
        vector3 velocityMin{0.f, 0.f, 0.f};
        vector3 velocityMax{0.f, 0.f, 0.f};
        vector3 accelerationMin{0.f, 0.f, 0.f};
        vector3 accelerationMax{0.f, 0.f, 0.f};
        // Degrees over the life, added to the rest.
        bool curves = false;
        FloatCurve x{};
        FloatCurve y{};
        FloatCurve z{};
        bool aboutAxis = false;
        vector3 axisMin{0.f, 1.f, 0.f};
        vector3 axisMax{0.f, 1.f, 0.f};
        Rotation3D()
        {
            x.constant = x.constantMax = 0.f;
            y.constant = y.constantMax = 0.f;
            z.constant = z.constantMax = 0.f;
        }
    };
    void setRotation3D(Rotation3D rotation);
    const Rotation3D& rotation3D() const { return m_rotation3D; }
    // The orientation of one live particle in the node's space (identity with the module
    // off, but for the single angle about Z). Runtime.
    quaternion particleOrientation(int index) const;

    void setSpeedMin(float speed) { m_speedMin = speed; }
    float speedMin() const { return m_speedMin; }
    void setSpeedMax(float speed) { m_speedMax = speed; }
    float speedMax() const { return m_speedMax; }

    void setSpread(float spread) { m_spread = spread; }
    float spread() const { return m_spread; }

    void setColor(const vector3& color) { m_color = color; }
    const vector3& color() const { return m_color; }
    // Random start colour: each particle takes one between `color` and this one. Off by
    // default. Saved as "colorRandom" and "colorMax".
    void setColorRandom(bool enabled) { m_colorRandom = enabled; }
    bool colorRandom() const { return m_colorRandom; }
    void setColorMax(const vector3& color) { m_colorMax = color; }
    const vector3& colorMax() const { return m_colorMax; }

    void setAlphaStart(float alpha);
    float alphaStart() const { return m_alphaStart; }
    // Random start alpha: each particle takes one between alphaStart and this one, drawn
    // on its own (not with the colour's). Off by default. Saved as "alphaRandom" and
    // "alphaMax".
    void setAlphaRandom(bool enabled) { m_alphaRandom = enabled; }
    bool alphaRandom() const { return m_alphaRandom; }
    void setAlphaMax(float alpha) { m_alphaMax = std::max(0.f, std::min(1.f, alpha)); }
    float alphaMax() const { return m_alphaMax; }

    // Over-lifetime modules (multipliers on start values).
    FloatOverLifetimeModule& sizeOverLifetime() { return m_sizeOverLifetime; }
    const FloatOverLifetimeModule& sizeOverLifetime() const { return m_sizeOverLifetime; }
    void setSizeOverLifetime(FloatOverLifetimeModule module);
    // Separate axes: the module above is X, these curves are Y and Z. The enabled
    // flag of the X module turns all three on. Their own enabled flag is unused.
    void setSizeSeparateAxes(bool enabled) { m_sizeSeparateAxes = enabled; }
    bool sizeSeparateAxes() const { return m_sizeSeparateAxes; }
    FloatOverLifetimeModule& sizeOverLifetimeY() { return m_sizeOverLifetimeY; }
    const FloatOverLifetimeModule& sizeOverLifetimeY() const { return m_sizeOverLifetimeY; }
    void setSizeOverLifetimeY(FloatOverLifetimeModule module);
    FloatOverLifetimeModule& sizeOverLifetimeZ() { return m_sizeOverLifetimeZ; }
    const FloatOverLifetimeModule& sizeOverLifetimeZ() const { return m_sizeOverLifetimeZ; }
    void setSizeOverLifetimeZ(FloatOverLifetimeModule module);

    ColorOverLifetimeModule& colorOverLifetime() { return m_colorOverLifetime; }
    const ColorOverLifetimeModule& colorOverLifetime() const { return m_colorOverLifetime; }
    void setColorOverLifetime(ColorOverLifetimeModule module);

    FloatOverLifetimeModule& alphaOverLifetime() { return m_alphaOverLifetime; }
    const FloatOverLifetimeModule& alphaOverLifetime() const { return m_alphaOverLifetime; }
    void setAlphaOverLifetime(FloatOverLifetimeModule module);

    // Speed Modifier: vel = spawnDir * spawnSpeed * mod(t) + gravity*age (sim -Y).
    // Not applied while collide() is on, or the bounce would be overwritten.
    // The launch velocity from emit still stands; scene gravity is added on top.
    FloatOverLifetimeModule& velocityOverLifetime() { return m_velocityOverLifetime; }
    const FloatOverLifetimeModule& velocityOverLifetime() const { return m_velocityOverLifetime; }
    void setVelocityOverLifetime(FloatOverLifetimeModule module);

    // Angular velocity deg/s around the facing axis. Billboard spins in the
    // view plane. Mesh spins around its own Z, after the emitter rotation.
    FloatOverLifetimeModule& rotationOverLifetime() { return m_rotationOverLifetime; }
    const FloatOverLifetimeModule& rotationOverLifetime() const { return m_rotationOverLifetime; }
    void setRotationOverLifetime(FloatOverLifetimeModule module);

    // Limit Velocity over Lifetime. Each step, past the speed limit(t), the velocity
    // moves toward the limit by dampen: v = lerp(v, v/|v| * limit, dampen).
    // Dampen is per 1/30 s and scaled to the step, so the frame rate does not change it.
    // drag then takes v *= max(0, 1 - drag * dt). Saved as "limitVelocity".
    // With Velocity over Lifetime on, that module rebuilds the speed every step,
    // so the dampen does not add up there. The scalar gravity path and Use physics keep it.
    struct LimitVelocitySettings
    {
        bool enabled = false;
        FloatCurve limit{CurveMode::Constant, 1.f, {}};
        float dampen = 1.f;
        float drag = 0.f;
    };
    void setLimitVelocity(LimitVelocitySettings settings);
    const LimitVelocitySettings& limitVelocity() const { return m_limitVelocity; }
    LimitVelocitySettings& limitVelocity() { return m_limitVelocity; }

    // Timed bursts. Each cycle draws a count between countMin and countMax (inclusive)
    // and fires it at time + k * interval, k = 0 .. cycles - 1. cycles 0 repeats while
    // playing. probability (0..1) skips a cycle when the draw misses.
    // Empty = no scheduled bursts (rate-only). Sorted by time on set; duplicate times OK.
    // setBursts while playing keeps elapsed and marks the cycles already due as fired
    // (avoids mid-play re-fire); while stopped, clears the fired mask (re-arm on play).
    struct Burst
    {
        float time = 0.f; // seconds from play/restart
        int countMin = 0;
        int countMax = 0;
        int cycles = 1;
        float interval = 0.01f;
        float probability = 1.f;
    };
    void setBursts(std::vector<Burst> bursts);
    const std::vector<Burst>& bursts() const { return m_bursts; }

    // When true, store/integrate in node local space and transform at submit.
    // Changing value clears live particles (keeps playing) to avoid space mismatch.
    void setLocalSpace(bool local);
    bool localSpace() const { return m_localSpace; }

    void setGravity(float gravity) { m_gravity = gravity; }
    float gravity() const { return m_gravity; }

    void setGravityEnabled(bool enabled) { m_gravityEnabled = enabled; }
    bool gravityEnabled() const { return m_gravityEnabled; }

    // Saved as "collide". Default off. The editor calls this Use physics.
    // While on, scene gravity is added to the launch velocity and particles collide
    // with the physics world. They stay alive. The hit supplies a normal only.
    // Dampen and bounce belong to the emitter, not the collider.
    // The scalar gravity above is not applied, and neither is velocity-over-lifetime.
    void setCollide(bool enabled) { m_collide = enabled; }
    bool collide() const { return m_collide; }

    // Fraction of speed lost on impact. 0 keeps it, 1 stops. Saved as "dampen".
    void setDampen(float dampen) { m_dampen = std::max(0.f, std::min(1.f, dampen)); }
    float dampen() const { return m_dampen; }

    // Fraction of the into-surface speed returned along the normal.
    // 0 slides, 1 reflects. Saved as "bounce". Default 1.
    void setBounce(float bounce) { m_bounce = std::max(0.f, std::min(1.f, bounce)); }
    float bounce() const { return m_bounce; }

    // A particle dies where it first touches something, instead of bouncing or sliding on:
    // a raindrop. It is a death like any other, at the place of the contact: the death
    // sub-emitter fires, and so does an emitter fed on death. Only with collide on. Off by
    // default. Saved as "dieOnCollision" when it is on.
    void setDieOnCollision(bool enabled) { m_dieOnCollision = enabled; }
    bool dieOnCollision() const { return m_dieOnCollision; }

    // Puts `count` new particles out now, as if the emitter stood at `world`: for an effect
    // on many things at once that are no nodes (a swarm's agents on fire). They live and
    // are drawn with the emitter's own, up to its most; the emitter's rate may be 0.
    void emitAt(const Matrix4& world, int count);
    int particleCount() const { return static_cast<int>(m_particles.size()); }
    vector3 particlePosition(int index) const
    {
        if (index < 0 || static_cast<std::size_t>(index) >= m_particles.size())
        {
            return {};
        }
        return m_particles[static_cast<std::size_t>(index)].position;
    }
    vector3 particleVelocity(int index) const
    {
        if (index < 0 || static_cast<std::size_t>(index) >= m_particles.size())
        {
            return {};
        }
        return m_particles[static_cast<std::size_t>(index)].velocity;
    }
    float particleAngle(int index) const
    {
        if (index < 0 || static_cast<std::size_t>(index) >= m_particles.size())
        {
            return 0.f;
        }
        return m_particles[static_cast<std::size_t>(index)].angle;
    }

    // Leaving Prefab clears prefabId, so a later load does not snap back.
    void setRenderMode(ParticleRenderMode mode);
    ParticleRenderMode renderMode() const { return m_renderMode; }
    // True keeps Billboard. False selects Mesh.
    // Either one leaves Prefab and clears prefabId.
    void setBillboard(bool enabled)
    {
        setRenderMode(enabled ? ParticleRenderMode::Billboard : ParticleRenderMode::Mesh);
    }
    bool billboard() const { return m_renderMode == ParticleRenderMode::Billboard; }

    // Stretched billboard. Length = size * lengthScale + |velocity| * velocityScale.
    // Saved as "lengthScale" (default 2) and "velocityScale" (default 0).
    void setLengthScale(float scale) { m_lengthScale = std::max(0.f, scale); }
    float lengthScale() const { return m_lengthScale; }
    void setVelocityScale(float scale) { m_velocityScale = std::max(0.f, scale); }
    float velocityScale() const { return m_velocityScale; }

    // Mesh render mode orientation. Saved as "renderAlignment". Default Local.
    void setRenderAlignment(ParticleRenderAlignment alignment) { m_renderAlignment = alignment; }
    ParticleRenderAlignment renderAlignment() const { return m_renderAlignment; }

    void setMeshId(std::string id) { m_meshId = std::move(id); }
    const std::string& meshId() const { return m_meshId; }

    // Render mode Prefab instantiates this id for each live particle.
    // A non-empty id selects that mode. Size multiplies the file scale.
    // A dynamic collider keeps the birth pose and the launch velocity, then Jolt moves it.
    // No collider, or a kinematic one, follows the particle until it dies.
    // Saved as "prefab". A file with this id and no render mode loads as Prefab.
    void setPrefabId(std::string id);
    const std::string& prefabId() const { return m_prefabId; }

    // Sub-emitters. On that event the game instantiates the prefab at the particle.
    // A spawned copy may spawn one further generation, then it stops.
    // A spawned hierarchy is removed once every emitter in it is idle.
    // Saved under "subEmitters" as "birth", "collision" and "death".
    // Birth spawns when the particle is emitted. With birthFollow on (default) the copy
    // rides on the particle until it dies, then its emitters stop and it fades out.
    // inheritVelocity (0..1, default 0) adds that share of the particle velocity to
    // every launch of the spawned emitters. inheritColor multiplies their start color
    // by the particle color at the event. Both apply to all three events.
    void setBirthPrefab(std::string id);
    const std::string& birthPrefab() const { return m_birthPrefab; }
    void setBirthFollow(bool follow) { m_birthFollow = follow; }
    bool birthFollow() const { return m_birthFollow; }
    void setCollisionPrefab(std::string id);
    const std::string& collisionPrefab() const { return m_collisionPrefab; }
    void setDeathPrefab(std::string id);
    const std::string& deathPrefab() const { return m_deathPrefab; }
    void setSubInheritVelocity(float share) { m_subInheritVelocity = std::max(0.f, std::min(1.f, share)); }
    float subInheritVelocity() const { return m_subInheritVelocity; }
    void setSubInheritColor(bool enabled) { m_subInheritColor = enabled; }
    bool subInheritColor() const { return m_subInheritColor; }
    // The most copies this emitter has out at once, of the three events together. Each is
    // a whole instance of the prefab, a node with its own emitters and its own draws: an
    // event that comes while that many are out makes none. 256 unless set, 1 to 4096.
    // Saved under "subEmitters" as "limit" when it is not 256. For one effect on each of
    // thousands of particles, an emitter fed by them does it in one emitter
    // (parentParticles with emitOn).
    void setSubEmitterLimit(int copies);
    int subEmitterLimit() const { return m_subEmitterLimit; }
    static constexpr int kDefaultSubEmitterLimit = 256;
    static constexpr int kMaxSubEmitterLimit = 4096;
    // Runtime, not saved. Set on the emitters of a spawned sub-emitter copy.
    void setInheritedLaunch(const vector3& worldVelocity, const vector3& colorScale)
    {
        m_inheritedVelocity = worldVelocity;
        m_inheritedColor = colorScale;
    }

    // Perlin field. Strength scales it. Damping divides strength by frequency.
    // positionAmount (default 1) multiplies the noise into a position offset.
    // rotationAmount (default 0) multiplies it into degrees per second.
    // sizeAmount (default 0) multiplies the size by (1 + noise * amount).
    // An amount of 0 leaves that property alone. Octaves are 1, 2, or 3.
    // Quality defaults to High (3D). Low is 1D. Medium is 2D.
    // Saved as "noise".
    struct NoiseSettings
    {
        bool enabled = false;
        float strength = 1.f;
        float frequency = 0.5f;
        float scrollSpeed = 0.f;
        int octaves = 1;
        bool damping = true;
        float positionAmount = 1.f;
        float rotationAmount = 0.f;
        float sizeAmount = 0.f;
        ParticleNoiseQuality quality = ParticleNoiseQuality::High;
    };
    void setNoise(NoiseSettings noise);
    const NoiseSettings& noise() const { return m_noise; }

    // A camera-facing ribbon behind each particle. At most 16 points.
    // dieWithParticles false keeps the ribbon until its points expire.
    // Saved as "trails".
    struct TrailSettings
    {
        bool enabled = false;
        float lifetime = 0.5f;
        float minVertexDistance = 0.1f;
        float width = 1.f;
        bool dieWithParticles = true;
        bool sizeAffectsWidth = true;
        bool inheritParticleColor = true;
    };
    void setTrails(TrailSettings trails);
    const TrailSettings& trails() const { return m_trail; }
    int trailPointCount(int index) const;
    int orphanTrailCount() const;

    // A ribbon: one strip through the emitter's live particles in the order they were born
    // (lightning, a whip, the wake of a sword). It faces the camera and is drawn with the
    // emitter's texture and shader. The cards still draw; Render Mode None leaves the ribbon
    // alone. Saved as "ribbon".
    enum class RibbonUv
    {
        Stretch = 0, // the texture once, from the oldest particle to the newest
        Tile = 1     // the texture once every tileLength metres
    };
    struct RibbonSettings
    {
        bool enabled = false;
        // Metres across; times the particle's size with sizeAffectsWidth.
        float width = 0.5f;
        bool sizeAffectsWidth = false;
        // What the width is multiplied by at the newest particle, half way, and the oldest.
        float widthHead = 1.f;
        float widthMiddle = 1.f;
        float widthTail = 1.f;
        RibbonUv uv = RibbonUv::Stretch;
        float tileLength = 1.f;
        // Points added between each two particles, on a curve through them (0..8).
        int smooth = 0;
        // Two particles farther apart than this are not joined. 0 joins them all.
        float breakDistance = 0.f;
        // Colours across and along the strip, each times the particle's own, alpha included:
        // one edge, the middle line and the other edge, at the two ends of the strip and
        // half way along it. On, the strip has a middle line of points. Off by default.
        bool colors = false;
        float leftColor[4]{1.f, 1.f, 1.f, 1.f};
        float centerColor[4]{1.f, 1.f, 1.f, 1.f};
        float rightColor[4]{1.f, 1.f, 1.f, 1.f};
        float leftMiddleColor[4]{1.f, 1.f, 1.f, 1.f};
        float centerMiddleColor[4]{1.f, 1.f, 1.f, 1.f};
        float rightMiddleColor[4]{1.f, 1.f, 1.f, 1.f};
    };
    void setRibbon(RibbonSettings ribbon);
    const RibbonSettings& ribbon() const { return m_ribbon; }
    static const char* ribbonUvName(RibbonUv uv);
    static bool ribbonUvFromName(const std::string& name, RibbonUv& uv);
    // The ribbon's mesh as this view sees it: two vertices a point, oldest first, placed
    // from the node's position. Empty with the ribbon off or under two particles.
    void buildRibbon(
        const Matrix4& view,
        const Matrix4& nodeWorld,
        std::vector<Vertex>& vertices,
        std::vector<std::uint32_t>& indices) const;

    // A ring in place of the card: a doughnut, or part of one (a crescent), for shock
    // waves and auras. It stands where the card would, so the billboard modes turn it
    // (Horizontal Billboard lays it on the ground) and the particle's size is its outer
    // diameter: size over lifetime makes the wave grow. Three colours across it, each times
    // the particle's own, alpha included: a wave is usually clear, whole, clear. Saved as
    // "ring". Billboard render modes only.
    enum class RingUv
    {
        Planar = 0, // the texture laid flat over the ring's disc, as on the card
        Strip = 1,  // u round the arc (uvRepeat times), v from the inner edge to the outer
        // The texture's middle column from the inner edge to the outer, the same all the
        // way round: with the default soft dot it is a band that fades to both edges.
        Across = 2
    };
    enum class RingColors
    {
        Fixed = 0,
        OverLife = 1,
        Random = 2
    };
    static const char* ringColorsName(RingColors mode);
    static bool ringColorsFromName(const std::string& name, RingColors& mode);
    struct RingSettings
    {
        bool enabled = false;
        // Sides of the full circle; an arc takes its share of them. 3 to 128.
        int segments = 32;
        // Degrees drawn, centred on the card's up. 360 is the whole ring.
        float arc = 360.f;
        // The inner radius as a share of the outer (0 a disc, 1 nothing), over the life.
        FloatCurve inner{};
        // Where the middle colour sits between the inner edge (0) and the outer (1).
        float middle = 0.5f;
        // The edges pushed along the ring's axis, in outer radii: a cone, a crown.
        float innerHeight = 0.f;
        float outerHeight = 0.f;
        float innerColor[4]{1.f, 1.f, 1.f, 1.f};
        float middleColor[4]{1.f, 1.f, 1.f, 1.f};
        float outerColor[4]{1.f, 1.f, 1.f, 1.f};
        RingUv uv = RingUv::Across;
        float uvRepeat = 1.f;
        // The three colours can change: over the particle's life, from the colours above
        // to the three below; or each particle between the two sets, at a place drawn when
        // it is born. Fixed, the three below are not used.
        RingColors colorMode = RingColors::Fixed;
        float innerColorEnd[4]{1.f, 1.f, 1.f, 1.f};
        float middleColorEnd[4]{1.f, 1.f, 1.f, 1.f};
        float outerColorEnd[4]{1.f, 1.f, 1.f, 1.f};
        RingSettings() { inner.constant = 0.6f; }
    };
    void setRing(RingSettings ring);
    const RingSettings& ring() const { return m_ring; }
    static const char* ringUvName(RingUv uv);
    static bool ringUvFromName(const std::string& name, RingUv& uv);
    // One ring in the card's own space (the card is the square from -0.5 to 0.5, facing
    // +Z): three rows of points, inner, middle and outer, a column per side and one more.
    // u and v are 0 to 1 within the card's part of the texture.
    struct RingVertex
    {
        vector3 position{0.f, 0.f, 0.f};
        float u = 0.f;
        float v = 0.f;
        float color[4]{1.f, 1.f, 1.f, 1.f};
    };
    static void ringShape(
        const RingSettings& ring,
        float inner,
        std::vector<RingVertex>& vertices,
        std::vector<std::uint32_t>& indices);

    // Emitter tree: this emitter is fed by the particles of the emitter on its parent node.
    // Each live particle of that one is a source: it runs this emitter's whole emission of
    // its own (rate, bursts, start delay, duration and play mode, counted from the source's
    // birth), as if the node stood on the parent's particle with the node's own place as an
    // offset from it. So a spark that drops smoke, a rocket that throws a ring when it is
    // born, a firework of three generations: emitters under emitters, as deep as wanted.
    // For each of position, rotation, scale and colour the particles take the source's
    //   Never   not at all (position: they are born from the node itself);
    //   Birth   as it was when each particle was born;
    //   Always  as it is now: they are carried along with it.
    // Rotation is the source's angle about the parent node's Z; scale is how much the
    // source has grown since it was born (its Size over Lifetime), on the offsets and on
    // the size; colour is the source's colour and alpha as drawn. Rotation and scale carry
    // the particles round the source only with position on Always; with another position
    // they act as Birth (scale still follows on the size). When the source dies its
    // particles stay where it left them, or die with it (dieWithParent).
    // emitOn says what makes a source. Life, as above: each of the parent's particles, for
    // as long as it lives. Collision and Death: a source begins where a particle of the
    // parent's touches something (each time it does, after it came off; the parent needs
    // Use physics) or where one dies, with what that particle was then, and stays there. It
    // runs this emitter's emission once (start delay, rate and bursts for the duration,
    // whatever the play mode) and is done: rain whose drops splash where they land, with
    // one emitter for every splash. For such a source Always is as Birth, since nothing
    // moves it, and dieWithParent does nothing.
    // The particles are simulated in the scene's space: Local Space is switched off.
    // Off by default, and off while the parent node has no emitter. Saved as
    // "parentParticles". The prefab sub-emitters below are a different thing and stay.
    enum class Inherit
    {
        Never = 0,
        Birth = 1,
        Always = 2
    };
    enum class Feed
    {
        Life = 0,
        Collision = 1,
        Death = 2
    };
    struct ParentParticles
    {
        bool enabled = false;
        Inherit position = Inherit::Always;
        Inherit rotation = Inherit::Never;
        Inherit scale = Inherit::Never;
        Inherit color = Inherit::Never;
        // The share (0..1) of the source's velocity added to each launch.
        float inheritVelocity = 0.f;
        bool dieWithParent = false;
        // Appended. Saved as "emitOn" ("life", "collision", "death") when it is not Life.
        Feed emitOn = Feed::Life;
    };
    void setParentParticles(ParentParticles link);
    const ParentParticles& parentParticles() const { return m_link; }
    static const char* inheritName(Inherit inherit);
    static bool inheritFromName(const std::string& name, Inherit& inherit);
    static const char* feedName(Feed feed);
    static bool feedFromName(const std::string& name, Feed& feed);
    // The emitter that feeds this one: the one on the parent node, while the link is on.
    ParticleEmitter* parentEmitter() const;
    // Sources this emitter keeps: the parent's live particles, and the dead ones that
    // still have particles of ours. Runtime.
    int sourceCount() const;
    // False once it will draw nothing more: no particle alive, and stopped (a fed emitter:
    // the one that feeds it has nothing more to give, and no source of an event of its
    // own waits for its start delay or is still emitting).
    bool busy() const;

    void setTextureFile(std::string file) { m_textureFile = std::move(file); }
    const std::string& textureFile() const { return m_textureFile; }

    // One emitter. setMaxParticles clamps to this. The default stays 128.
    static constexpr int kMaxParticles = 100000;

    void setMaxParticles(int count);
    int maxParticles() const { return m_maxParticles; }

    void setShading(ParticleShading shading) { m_shading = shading; }
    ParticleShading shading() const { return m_shading; }

    // Shader file stem (shaders/<name>.vert and .frag). Empty means "particle".
    // Shading stays the blend mode; it does not pick the program.
    // A material id replaces this stem and the texture while it is set.
    void setShader(std::string shader);
    const std::string& shader() const { return m_shader; }

    // Library material. Its shader and albedo draw the card.
    // Empty keeps the saved texture and shader. Mesh with neither this id,
    // nor a saved texture, nor a shader other than particle, skips the quad.
    void setMaterialId(std::string id) { m_materialId = std::move(id); }
    const std::string& materialId() const { return m_materialId; }

    // Used when Render Mode is Mesh. None keeps the card draw.
    void setMeshCollider(ParticleMeshCollider collider) { m_meshCollider = collider; }
    ParticleMeshCollider meshCollider() const { return m_meshCollider; }

    // Texture sheet (mirror Sprite). Defaults 1x1 / frameCount 1 = full UV.
    void setColumns(int columns);
    int columns() const { return m_columns; }
    void setRows(int rows);
    int rows() const { return m_rows; }
    // Start frame range. Each particle draws an integer in startFrame..startFrameMax.
    // setStartFrame sets both ends. Saved as "startFrame" and "startFrameMax".
    void setStartFrame(int frame)
    {
        m_startFrame = (std::max)(0, frame);
        m_startFrameMax = m_startFrame;
    }
    int startFrame() const { return m_startFrame; }
    void setStartFrameMin(int frame) { m_startFrame = (std::max)(0, frame); }
    void setStartFrameMax(int frame) { m_startFrameMax = (std::max)(0, frame); }
    int startFrameMax() const { return m_startFrameMax; }
    // Frame over Time: a 0..1 curve over life picks the frame (curve * frameCount),
    // instead of fps. sheetCycles repeats it that many times over the particle life.
    // Saved as "frameOverTime" and "sheetCycles".
    FloatOverLifetimeModule& frameOverTime() { return m_frameOverTime; }
    const FloatOverLifetimeModule& frameOverTime() const { return m_frameOverTime; }
    void setFrameOverTime(FloatOverLifetimeModule module);
    void setSheetCycles(float cycles) { m_sheetCycles = std::max(0.f, cycles); }
    float sheetCycles() const { return m_sheetCycles; }
    void setFrameCount(int count);
    int frameCount() const { return m_frameCount; }
    void setFps(float fps) { m_fps = fps; }
    float fps() const { return m_fps; }
    void setSheetLoop(bool loop) { m_sheetLoop = loop; }
    bool sheetLoop() const { return m_sheetLoop; }

    void setEmissionShape(EmissionShape shape) { m_shape = shape; }
    EmissionShape emissionShape() const { return m_shape; }

    void setSphereRadius(float radius) { m_sphereRadius = radius; }
    float sphereRadius() const { return m_sphereRadius; }

    void setBoxExtents(const vector3& extents) { m_boxExtents = extents; }
    const vector3& boxExtents() const { return m_boxExtents; }

    void setConeAngleDeg(float degrees) { m_coneAngleDeg = degrees; }
    float coneAngleDeg() const { return m_coneAngleDeg; }

    void setConeRadius(float radius) { m_coneRadius = radius; }
    float coneRadius() const { return m_coneRadius; }

    void setConeLength(float length) { m_coneLength = length; }
    float coneLength() const { return m_coneLength; }

    // Circle shape, node-local XY plane. radiusThickness 0 spawns on the rim only,
    // 1 fills the disc. arc is degrees from local +X toward +Y. Saved as
    // "circleRadius", "radiusThickness", "arc", "arcMode", and "arcSpeed".
    void setCircleRadius(float radius) { m_circleRadius = std::max(0.f, radius); }
    float circleRadius() const { return m_circleRadius; }
    void setRadiusThickness(float thickness) { m_radiusThickness = std::max(0.f, std::min(1.f, thickness)); }
    float radiusThickness() const { return m_radiusThickness; }
    void setArcDeg(float degrees) { m_arcDeg = std::max(0.f, std::min(360.f, degrees)); }
    float arcDeg() const { return m_arcDeg; }
    void setArcMode(CircleArcMode mode) { m_arcMode = mode; }
    CircleArcMode arcMode() const { return m_arcMode; }
    // Step: how many equal steps the arc has; negative walks it backwards. Saved as
    // "arcSteps".
    void setArcSteps(int steps) { m_arcSteps = steps == 0 ? 1 : std::max(-4096, std::min(4096, steps)); }
    int arcSteps() const { return m_arcSteps; }
    // Loop and PingPong: arc sweeps per second of emitter time.
    void setArcSpeed(float speed) { m_arcSpeed = speed; }
    float arcSpeed() const { return m_arcSpeed; }

    void setPlayMode(ParticlePlayMode mode) { m_playMode = mode; }
    ParticlePlayMode playMode() const { return m_playMode; }

    // Emission window seconds. Loop + duration<=0 = infinite.
    // Default 0 matches missing JSON. Once clamps duration to >= 0.01 at runtime.
    void setDuration(float seconds) { m_duration = seconds; }
    float duration() const { return m_duration; }

    // The random stream. autoRandomSeed (default true) reseeds on play/restart/spawn
    // from clock + this + a monotonic counter (never 0). Off: m_rng = randomSeed, or 1
    // when randomSeed is 0. Timed bursts do not reseed (one stream per play).
    void setRandomSeed(std::uint32_t seed) { m_randomSeed = seed; }
    std::uint32_t randomSeed() const { return m_randomSeed; }
    void setAutoRandomSeed(bool enabled)
    {
        if (m_autoRandomSeed && !enabled)
        {
            // The current auto-seeded stream must not survive the false edge.
            m_rngSeeded = false;
        }
        m_autoRandomSeed = enabled;
    }
    bool autoRandomSeed() const { return m_autoRandomSeed; }
    void reseedFromPolicy();

    void spawn();
    void stop() { m_playing = false; } // does not clear live particles
    bool playing() const { return m_playing; }
    void setPlaying(bool playing);

    // Clear particles and zero spawn accumulator; does not change playing.
    void clearParticles();
    // clearParticles() + reset burst schedule + set playing true.
    void restart();
    // Spawn min(count, freeSlots) immediately (does not require playing).
    // Returns particles actually spawned (0 if count<=0 or pool full).
    // Does not reseed on every call. If this play session has not been seeded yet,
    // seeds once so the first Emit-once is not hard-wired to LCG seed 1.
    int emitBurst(int count);

    void update(float dt, const Matrix4& world);
    void submit(
        RenderSystem& renderSystem,
        const Mesh& mesh,
        Texture* texture,
        const Matrix4& view,
        const Matrix4& nodeWorld);

private:
    struct Particle
    {
        vector3 position;
        vector3 velocity;
        float age = 0.f;
        float lifetime = 1.f;
        float size = 0.2f;
        vector3 color{1.f, 1.f, 1.f};
        float alphaStart = 1.f;
        vector3 spawnDir{0.f, 1.f, 0.f}; // unit emit direction in sim space
        float spawnSpeed = 0.f;          // |vel| at emit in sim space (post aim+spread)
        float angle = 0.f; // degrees. Billboard and Mesh spin around local Z. Horizontal and Vertical spin around Y.
        bool contact = false;
        Node* instance = nullptr;
        std::uint32_t instanceGeneration = 0;
        vector3 instanceBaseScale{1.f, 1.f, 1.f};
        quaternion instanceBaseRotation;
        // Dynamic collider on the instance. Position and rotation stay with that body.
        bool bodyDrives = false;
        float noisePhase = 0.f;
        vector3 noiseOffset;
        float noiseSize = 1.f;
        // Start size per axis. size above is the largest of X and Y (collision, trails).
        vector3 size3{0.2f, 0.2f, 0.2f};
        int frameStart = 0;
        // Birth sub-emitter copy that rides on this particle.
        Node* birthEffect = nullptr;
        std::uint32_t birthGeneration = 0;
        bool flipped = false;
        // Taken by a kill rule or with its parent's particle: removed even when immortal.
        bool killed = false;
        // Counts up with each particle born: the order of a ribbon.
        std::uint32_t serial = 0;
        // Where this particle is between the two ends of the random curve modes (0..1).
        float pick = 0.f;
        // What the force fields have added, while Velocity over Lifetime rebuilds the rest.
        vector3 forceVelocity;
        // The parent's particle this one was born from (m_sources), or -1.
        int source = -1;
        // Rotation in three axes: what this particle drew (degrees, per second, per second²).
        vector3 turnStart;
        vector3 turnVelocity;
        vector3 turnAcceleration;
        vector3 turnAxis{0.f, 1.f, 0.f};
        // Its own acceleration, in the space it is simulated in.
        vector3 acceleration;
        // The axes of the frame it was born in, in the space it is simulated in: what
        // Position over Lifetime moves along. framed: free cards and meshes stand in it
        // (born from a particle that has an orientation).
        vector3 frameX{1.f, 0.f, 0.f};
        vector3 frameY{0.f, 1.f, 0.f};
        vector3 frameZ{0.f, 0.f, 1.f};
        bool framed = false;
        // What Position over Lifetime adds now, and how fast that moves.
        vector3 pathOffset;
        vector3 pathVelocity;
    };

    // A particle of the parent emitter, as this fed emitter sees it.
    struct Source
    {
        bool used = false;
        bool alive = false; // the parent's particle still lives; of an event: still emitting
        bool seen = false;
        // Begun at a collision or a death of a parent's particle (Feed): matched to no
        // particle, standing where that happened.
        bool event = false;
        std::uint32_t serial = 0;
        int children = 0; // particles of ours born from it, counted every step
        vector3 position; // world
        vector3 velocity; // world
        float angle = 0.f;
        float scale = 1.f;
        vector3 color{1.f, 1.f, 1.f};
        float alpha = 1.f;
        // What changed in the last step.
        vector3 moved;
        float turned = 0.f;
        float grown = 1.f;
        // The parent has Rotation 3D: its particle's orientation in the scene, and the
        // turn of the last step.
        bool spatial = false;
        quaternion rotation;
        quaternion turnedBy;
        // Its own emission clock.
        bool playing = true;
        float elapsed = 0.f;
        float spawnAcc = 0.f;
        float delayLeft = 0.f;
        float burstElapsed = 0.f;
        std::vector<int> burstFired;
    };
    void emitStep(float dt, const Matrix4& world);
    void simulate(float dt, const Matrix4& world);
    void emitFromSources(float dt, ParticleEmitter& parent, const Matrix4& world);
    // What a particle of this emitter did in the step that an emitter it feeds begins a
    // source at: where, and what the particle was then.
    struct TreeEvent
    {
        Feed kind = Feed::Collision;
        vector3 position; // world
        vector3 velocity; // world
        float angle = 0.f;
        float scale = 1.f;
        vector3 color{1.f, 1.f, 1.f};
        float alpha = 1.f;
        bool spatial = false;
        quaternion rotation;
    };
    // lived: how far through its life the particle was, 0 to 1.
    void noteTreeEvent(Feed kind, const Particle& particle, const vector3& worldPos, const Matrix4& world, float lived);
    // A bit for each Feed that an emitter fed by this one begins its sources at.
    unsigned eventsFedOn() const;
    void dropSources();
    void carryWithSource(Particle& particle);
    Matrix4 sourceFrame(const Source& source, const Matrix4& parentWorld, const Matrix4& local, const Matrix4& world) const;
    // A particle's orientation in the node's space, and the unit axes it stands in.
    quaternion particleTurn(const Particle& particle) const;
    void particleFrame(const Particle& particle, const Matrix4& nodeWorld, vector3& x, vector3& y, vector3& z) const;
    // What an Always scale multiplies the particle's size by now.
    float sourceGrowth(const Particle& particle) const;

    // A force field in the space the particles are simulated in, worked out once a step.
    struct ForceInSim
    {
        const ForceField* field = nullptr;
        vector3 position;
        vector3 axis{0.f, 1.f, 0.f};
    };
    void forcesInSim(const Matrix4& world, std::vector<ForceInSim>& out) const;
    void applyForces(Particle& particle, const std::vector<ForceInSim>& forces, float t, float dt, bool rebuilt) const;
    bool usesRandomCurves() const;
    // The pick of one module: the modules must not all move together.
    static float modulePick(const Particle& particle, int module);
    float lodRateScale() const;
    bool killedByRule(const Particle& particle, const Matrix4& world, const Matrix4& inverse) const;
    // What the particle shader reads from the vertex's spare fields (see particle.vert).
    void shaderExtras(const Particle& particle, float t, vector3& frameStep, vector3& edge, float& cardSign) const;
    float sheetBlend(const Particle& particle, float& du, float& dv) const;

    static constexpr int kMaxTrailPoints = 16;
    struct TrailPoint
    {
        vector3 position;
        float age = 0.f;
        float size = 0.2f;
        vector3 color{1.f, 1.f, 1.f};
        float alpha = 1.f;
    };
    struct ParticleTrail
    {
        TrailPoint points[kMaxTrailPoints]{};
        int count = 0;
        vector3 lastDrop;
        bool hasDrop = false;
    };

    float rand01();
    float randRange(float minValue, float maxValue);
    vector3 localAimDirection() const;
    vector3 sampleLocalSpawn(const vector3& aimLocal);
    void emitOne(const Matrix4& world);
    void resetBurstSchedule();
    void tickTimedBursts(float dt, const Matrix4& world);
    void onAttached(Node* attached) override;
    void onDetached() override;
    void sheetUvs(const Particle& particle, float& u0, float& v0, float& u1, float& v1) const;
    vector3 sizeScale(const Particle& particle) const;
    void limitParticleVelocity(Particle& particle, float t, float dt) const;
    void followBirthEffect(Particle& particle, const Matrix4& world);
    void endBirthEffect(Particle& particle);
    Node* spawnSubEmitterAt(
        const std::string& prefabId,
        const vector3& worldPos,
        std::string& miss,
        const Particle* source,
        const Matrix4& world);
    bool runtimeInstancesAllowed() const;
    void releaseInstance(Particle& particle);
    void releaseRuntimeNodes();
    void syncPrefabInstances(const Matrix4& world);
    void syncMeshInstances(const Matrix4& world);
    void parkMeshNode(Node& instance);
    void discardMeshPool();
    Node* acquireMeshNode(Scene& scene, Node& owner, Mesh& mesh);
    bool ownsMeshNode(const Node* instance) const;
    void placeInstance(Particle& particle, const Matrix4& world, bool writePose);
    void applyLaunchVelocity(Node& instance, const vector3& worldVelocity);
    void reapSubEmitters();
    void suppressPrefab(std::string id) { m_suppressedPrefab = std::move(id); }
    void setSubEmitterDepth(int depth) { m_subEmitterDepth = depth; }
    vector3 toWorldPosition(const Matrix4& nodeWorld, const vector3& simPos) const;
    // touched, when given and the particle touched something in the step: where its middle
    // was at the first contact, in the scene.
    bool integrateCollision(Particle& particle, float dt, PhysicsWorld& physics, const Matrix4& world, vector3* touched = nullptr);
    void particleAppearance(const Particle& particle, float& size, vector3& rgb, float& alpha) const;
    void particleColor(const Particle& particle, float t, vector3& rgb, float& alpha) const;
    void resolveDrawSurface(std::string& shader, Texture*& texture) const;
    ParticleTrail seedTrail(const Particle& particle) const;
    void ensureTrailSlots();
    void ageTrail(ParticleTrail& trail, float dt);
    void noteTrail(const Particle& particle, ParticleTrail& trail, float dt);
    void retireParticle(std::size_t index);
    // True when nothing this emitter would draw can be in the camera's view: the box of its
    // particles and trails, grown by the largest thing drawn at one of them. farthest is how
    // far from the node the farthest of them reaches.
    bool outOfView(
        const RenderSystem& renderSystem, const Mesh& mesh, const Matrix4& nodeWorld, float& farthest) const;
    // True when holding this emitter still changes nothing but its own picture: it loops,
    // and no prefab, sub-emitter, collision or body hangs on its particles.
    bool holdsUnseen() const;
    void submitTrails(
        RenderSystem& renderSystem,
        Texture* texture,
        const Matrix4& view,
        const Matrix4& nodeWorld);
    Matrix4 instanceWorld(
        const Matrix4& view,
        const Matrix4& nodeWorld,
        const vector3& worldPos,
        const vector3& size,
        float angleDeg,
        const vector3& worldVelocity,
        const Particle* particle = nullptr) const;
    void submitRibbon(RenderSystem& renderSystem, Texture* texture, const Matrix4& view, const Matrix4& nodeWorld);
    // Tags the draw just queued with the second texture, when there is one and the draw's
    // shader is the particle one.
    void tagSecond(RenderSystem& renderSystem, const std::string& drawShader) const;
    // 0 to 1: how much of a particle the camera fade leaves (setCameraFade).
    float cameraFade(const Matrix4& view, const Matrix4& nodeWorld, const Particle& particle) const;
    void submitBatched(
        RenderSystem& renderSystem,
        Texture* texture,
        const Matrix4& view,
        const Matrix4& nodeWorld);
    void submitUnbatched(
        RenderSystem& renderSystem,
        const Mesh& mesh,
        Texture* texture,
        const Matrix4& view,
        const Matrix4& nodeWorld);

    ParentParticles m_link;
    Rotation3D m_rotation3D;
    PositionOverLifetime m_path;
    vector3 m_accelerationRangeMin{};
    vector3 m_accelerationRangeMax{};
    vector3 m_velocityRangeMin{};
    vector3 m_velocityRangeMax{};
    std::vector<Source> m_sources;
    std::vector<int> m_sourceFree;
    std::unordered_map<std::uint32_t, int> m_sourceOf;
    // The source being emitted from, inside emitFromSources; -1 otherwise.
    int m_emitSource = -1;
    // The parent node's Z in the scene, which an inherited rotation turns about.
    vector3 m_sourceAxis{0.f, 0.f, 1.f};
    // Set by an emitter this one feeds: it must go on while nobody sees it.
    bool m_feedsChildren = false;
    std::vector<ForceField> m_forces;
    std::vector<ForceInSim> m_forcesInSim;
    LodSettings m_lod;
    int m_lodLevel = 0;
    float m_lodDistance = 0.f;
    float m_simulationSpeed = 1.f;
    bool m_paused = false;
    float m_pausedStep = 0.f;
    bool m_colorRandom = false;
    float m_uvScrollU = 0.f;
    float m_uvScrollV = 0.f;
    float m_flipU = 0.f;
    bool m_frameBlend = false;
    float m_emission = 1.f;
    float m_softDistance = 0.f;
    float m_cameraFadeNear = 0.f;
    float m_cameraFadeFar = 0.f;
    CutoffSettings m_cutoff;
    SecondTexture m_second;
    RingSettings m_ring;
    Texture* m_secondHandle = nullptr;
    // Seconds the emitter has run, for the second texture's slide. Kept under an hour so
    // the offset keeps its precision.
    float m_secondClock = 0.f;
    KillRule m_killRule;
    float m_startDelay = 0.f;
    float m_delayLeft = 0.f;
    float m_lineLength = 1.f;
    vector3 m_colorMax{1.f, 1.f, 1.f};
    float m_rate = 25.f;
    float m_lifetimeMin = 1.2f;
    float m_lifetimeMax = 1.2f;
    float m_sizeMin = 0.35f;
    float m_sizeMax = 0.35f;
    bool m_size3D = false;
    vector3 m_size3DMin{0.35f, 0.35f, 0.35f};
    vector3 m_size3DMax{0.35f, 0.35f, 0.35f};
    bool m_sizeSeparateAxes = false;
    FloatOverLifetimeModule m_sizeOverLifetimeY;
    FloatOverLifetimeModule m_sizeOverLifetimeZ;
    LimitVelocitySettings m_limitVelocity;
    float m_lengthScale = 2.f;
    float m_velocityScale = 0.f;
    ParticleRenderAlignment m_renderAlignment = ParticleRenderAlignment::Local;
    std::string m_birthPrefab;
    std::string m_birthMiss;
    bool m_birthFollow = true;
    float m_subInheritVelocity = 0.f;
    bool m_subInheritColor = false;
    vector3 m_inheritedVelocity{};
    vector3 m_inheritedColor{1.f, 1.f, 1.f};
    int m_startFrameMax = 0;
    FloatOverLifetimeModule m_frameOverTime;
    float m_sheetCycles = 1.f;
    float m_circleRadius = 1.f;
    float m_radiusThickness = 1.f;
    float m_arcDeg = 360.f;
    CircleArcMode m_arcMode = CircleArcMode::Random;
    float m_arcSpeed = 1.f;
    int m_arcSteps = 8;
    // Runtime. The step the next particle takes.
    std::uint32_t m_arcStep = 0;
    CardCorners m_corners;
    float m_uvRect[4]{0.f, 0.f, 1.f, 1.f};
    float m_pivotX = 0.f;
    float m_pivotY = 0.f;
    // Runtime. Radial direction of the last circle sample (radius 0 keeps it).
    vector3 m_circleDir{1.f, 0.f, 0.f};
    float m_rotationMin = 0.f;
    float m_rotationMax = 0.f;
    vector3 m_velocity{0.f, 1.8f, 0.f};
    float m_speedMin = 1.8f;
    float m_speedMax = 1.8f;
    float m_spread = 0.6f;
    vector3 m_color{0.35f, 0.85f, 1.f};
    float m_alphaStart = 1.f;
    bool m_alphaRandom = false;
    bool m_immortal = false;
    float m_alphaMax = 1.f;
    FloatOverLifetimeModule m_sizeOverLifetime;
    ColorOverLifetimeModule m_colorOverLifetime;
    FloatOverLifetimeModule m_alphaOverLifetime;
    FloatOverLifetimeModule m_velocityOverLifetime;
    FloatOverLifetimeModule m_rotationOverLifetime;
    std::vector<Burst> m_bursts;
    std::vector<int> m_burstFired; // parallel to m_bursts: cycles already fired
    float m_burstElapsed = 0.f;
    bool m_localSpace = false;
    float m_gravity = 0.8f;
    bool m_gravityEnabled = true;
    bool m_collide = false;
    float m_dampen = 0.f;
    float m_bounce = 1.f;
    ParticleRenderMode m_renderMode = ParticleRenderMode::Billboard;
    std::string m_meshId;
    std::string m_prefabId;
    std::string m_collisionPrefab;
    std::string m_deathPrefab;
    std::string m_textureFile;
    int m_maxParticles = 128;
    ParticleShading m_shading = ParticleShading::Alpha;
    std::string m_shader = "particle";
    std::string m_materialId;
    ParticleMeshCollider m_meshCollider = ParticleMeshCollider::Sphere;
    // Runtime nodes for Mesh + collider. Not saved. Free entries are inactive children.
    std::vector<Node*> m_meshPool;
    std::vector<Node*> m_meshFree;
    std::string m_meshStamp;
    std::string m_meshMiss;
    int m_columns = 1;
    int m_rows = 1;
    int m_startFrame = 0;
    int m_frameCount = 1;
    float m_fps = 0.f;
    bool m_sheetLoop = true;
    EmissionShape m_shape = EmissionShape::Point;
    float m_sphereRadius = 0.f;
    vector3 m_boxExtents{0.5f, 0.5f, 0.5f};
    float m_coneAngleDeg = 25.f;
    float m_coneRadius = 0.f;
    float m_coneLength = 1.f;
    ParticlePlayMode m_playMode = ParticlePlayMode::Loop;
    float m_duration = 0.f;
    float m_playElapsed = 0.f;
    // Time past the 0.1 s slice. update integrates one slice and keeps the rest.
    float m_stepRemainder = 0.f;
    bool m_playing = true;
    // Out of the camera's view the last time it was asked to draw (submit). An emitter that
    // holdsUnseen stops being simulated once it has gone unseen for two lifetimes of a
    // particle (m_unseenTime) and the ball its particles reached in that time
    // (m_unseenReach, about the node) is out of view as well (m_reachUnseen): particles that
    // leave an emitter out of view and come into it are never held. It goes on from where it
    // was when the camera comes back. One that is never drawn is never held.
    bool m_unseen = false;
    bool m_reachUnseen = false;
    float m_unseenTime = 0.f;
    float m_unseenReach = 0.f;
    float m_spawnAcc = 0.f;
    std::uint32_t m_rng = 1;
    // False until reseedFromPolicy. First rand01/emitBurst seeds once per session.
    bool m_rngSeeded = false;
    std::uint32_t m_randomSeed = 0;
    bool m_autoRandomSeed = true;
    std::vector<Particle> m_particles;
    // Emitter-owned batch meshes (default-quad path). Never mutates Scene::defaultParticleQuad.
    // Large quads go to m_batchHalf. Thin ones stay on m_batchMesh.
    Mesh m_batchMesh;
    Mesh m_batchHalf;
    // Runtime. Not saved. The scene that owned this emitter at detach time.
    class Scene* m_boundScene = nullptr;
    std::string m_suppressedPrefab;
    std::string m_prefabMiss;
    std::string m_collisionMiss;
    std::string m_deathMiss;
    int m_subEmitterDepth = 0;
    struct LiveEffect
    {
        Node* node = nullptr;
        std::uint32_t generation = 0;
    };
    std::vector<LiveEffect> m_effects;
    NoiseSettings m_noise;
    TrailSettings m_trail;
    std::vector<ParticleTrail> m_trails;
    std::vector<ParticleTrail> m_orphanTrails;
    Mesh m_trailMesh;
    RibbonSettings m_ribbon;
    Mesh m_ribbonMesh;
    std::uint32_t m_nextSerial = 0;
    // Appended. setSubEmitterLimit's, and setDieOnCollision's.
    int m_subEmitterLimit = kDefaultSubEmitterLimit;
    bool m_dieOnCollision = false;
    // The collisions and deaths of the last step, kept only while an emitter this one
    // feeds begins its sources at them (eventsFedOn). The stamp counts the steps that
    // wrote the list; a fed emitter keeps the stamp of the list it last read, so the list
    // of one step is read once whichever of the two updates first.
    std::vector<TreeEvent> m_treeEvents;
    std::uint32_t m_treeEventStamp = 0;
    std::uint32_t m_treeEventSeen = 0;
};

} // namespace mh
