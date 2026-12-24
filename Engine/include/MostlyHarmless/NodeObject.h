#pragma once

#include "MostlyHarmless/Api.h"

namespace mh
{

class Camera;
class CharacterController;
class Cloth;
class Rope;
class SpringBones;
class TailAnimator;
class Wind;
class ExpressionRig;
class Puppet;
class VideoPlayer;
class CameraScreen;
class LiquidEmitter;
class LiquidSurface;
class LiquidVolume;
class Swarm;
class SwarmSpawner;
class Collider;
class GameObject;
class Light;
class Node;
class LineRenderer;
class MeshInstances;
class Navigation;
class NavAgent;
class DungeonBuilder;
class CityBuilder;
class Destructible;
class Joint;
class Vehicle;
class SoftBody;
class VirtualGeometry;
class Ragdoll;
class ParticleEmitter;
class ReactiveFog;
class Animator;
class Sound;
class Sprite;
class Terrain;
class Tilemap;

enum class NodeObjectKind
{
    GameObject,
    Light,
    Camera,
    ParticleEmitter,
    Sprite,
    Collider,
    CharacterController,
    Sound,
    Terrain,
    LineRenderer,
    Animator,
    Tilemap,
    ReactiveFog,
    Cloth,
    Rope,
    SpringBones,
    Swarm,
    SwarmSpawner,
    LiquidVolume,
    LiquidEmitter,
    LiquidSurface,
    ExpressionRig,
    Puppet,
    VideoPlayer,
    MeshInstances,
    Navigation,
    NavAgent,
    DungeonBuilder,
    Joint,
    Ragdoll,
    CityBuilder,
    Vehicle,
    SoftBody,
    VirtualGeometry,
    Destructible,
    TailAnimator,
    Wind,
    CameraScreen
};

class MH_API NodeObject
{
public:
    virtual ~NodeObject();

    NodeObjectKind kind() const { return m_kind; }
    Node* node() const { return m_node; }

    GameObject* asGameObject();
    const GameObject* asGameObject() const;
    Light* asLight();
    const Light* asLight() const;
    Camera* asCamera();
    const Camera* asCamera() const;
    ParticleEmitter* asParticleEmitter();
    const ParticleEmitter* asParticleEmitter() const;
    Sprite* asSprite();
    const Sprite* asSprite() const;
    Collider* asCollider();
    const Collider* asCollider() const;
    CharacterController* asCharacterController();
    const CharacterController* asCharacterController() const;
    Sound* asSound();
    const Sound* asSound() const;
    Terrain* asTerrain();
    const Terrain* asTerrain() const;
    LineRenderer* asLineRenderer();
    const LineRenderer* asLineRenderer() const;
    Animator* asAnimator();
    const Animator* asAnimator() const;
    Tilemap* asTilemap();
    const Tilemap* asTilemap() const;
    ReactiveFog* asReactiveFog();
    const ReactiveFog* asReactiveFog() const;
    Cloth* asCloth();
    const Cloth* asCloth() const;
    Rope* asRope();
    const Rope* asRope() const;
    SpringBones* asSpringBones();
    const SpringBones* asSpringBones() const;
    Swarm* asSwarm();
    const Swarm* asSwarm() const;
    SwarmSpawner* asSwarmSpawner();
    const SwarmSpawner* asSwarmSpawner() const;
    LiquidVolume* asLiquidVolume();
    const LiquidVolume* asLiquidVolume() const;
    LiquidEmitter* asLiquidEmitter();
    const LiquidEmitter* asLiquidEmitter() const;
    Puppet* asPuppet();
    const Puppet* asPuppet() const;
    ExpressionRig* asExpressionRig();
    const ExpressionRig* asExpressionRig() const;
    LiquidSurface* asLiquidSurface();
    const LiquidSurface* asLiquidSurface() const;
    VideoPlayer* asVideoPlayer();
    const VideoPlayer* asVideoPlayer() const;
    MeshInstances* asMeshInstances();
    const MeshInstances* asMeshInstances() const;
    Navigation* asNavigation();
    const Navigation* asNavigation() const;
    NavAgent* asNavAgent();
    const NavAgent* asNavAgent() const;
    DungeonBuilder* asDungeonBuilder();
    const DungeonBuilder* asDungeonBuilder() const;
    CityBuilder* asCityBuilder();
    const CityBuilder* asCityBuilder() const;
    Destructible* asDestructible();
    const Destructible* asDestructible() const;
    Joint* asJoint();
    const Joint* asJoint() const;
    Vehicle* asVehicle();
    const Vehicle* asVehicle() const;
    SoftBody* asSoftBody();
    const SoftBody* asSoftBody() const;
    Ragdoll* asRagdoll();
    const Ragdoll* asRagdoll() const;
    VirtualGeometry* asVirtualGeometry();
    const VirtualGeometry* asVirtualGeometry() const;
    TailAnimator* asTailAnimator();
    const TailAnimator* asTailAnimator() const;
    Wind* asWind();
    const Wind* asWind() const;
    CameraScreen* asCameraScreen();
    const CameraScreen* asCameraScreen() const;

protected:
    explicit NodeObject(NodeObjectKind kind);
    virtual void onAttached(Node* node);
    virtual void onDetached();

private:
    friend class Node;
    void setNode(Node* node);

    NodeObjectKind m_kind;
    Node* m_node = nullptr;
};

} // namespace mh
