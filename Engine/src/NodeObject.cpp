#include "MostlyHarmless/NodeObject.h"

#include "MostlyHarmless/Animator.h"
#include "MostlyHarmless/Camera.h"
#include "MostlyHarmless/CameraScreen.h"
#include "MostlyHarmless/CharacterController.h"
#include "MostlyHarmless/Collider.h"
#include "MostlyHarmless/GameObject.h"
#include "MostlyHarmless/Light.h"
#include "MostlyHarmless/LineRenderer.h"
#include "MostlyHarmless/ParticleEmitter.h"
#include "MostlyHarmless/ReactiveFog.h"
#include "MostlyHarmless/Cloth.h"
#include "MostlyHarmless/ExpressionRig.h"
#include "MostlyHarmless/LiquidSurface.h"
#include "MostlyHarmless/Puppet.h"
#include "MostlyHarmless/VideoPlayer.h"
#include "MostlyHarmless/DungeonBuilder.h"
#include "MostlyHarmless/CityBuilder.h"
#include "MostlyHarmless/Joint.h"
#include "MostlyHarmless/Vehicle.h"
#include "MostlyHarmless/Ragdoll.h"
#include "MostlyHarmless/Destructible.h"
#include "MostlyHarmless/MeshInstances.h"
#include "MostlyHarmless/VirtualGeometry.h"
#include "MostlyHarmless/Navigation.h"
#include "MostlyHarmless/LiquidVolume.h"
#include "MostlyHarmless/Swarm.h"
#include "MostlyHarmless/Rope.h"
#include "MostlyHarmless/SpringBones.h"
#include "MostlyHarmless/TailAnimator.h"
#include "MostlyHarmless/Wind.h"
#include "MostlyHarmless/Sound.h"
#include "MostlyHarmless/Sprite.h"
#include "MostlyHarmless/Terrain.h"
#include "MostlyHarmless/Tilemap.h"

namespace mh
{

NodeObject::NodeObject(NodeObjectKind kind)
    : m_kind(kind)
{
}

NodeObject::~NodeObject() = default;

void NodeObject::onAttached(Node*)
{
}

void NodeObject::onDetached()
{
}

void NodeObject::setNode(Node* node)
{
    if (m_node == node)
    {
        return;
    }
    m_node = node;
    if (m_node)
    {
        onAttached(m_node);
    }
    else
    {
        onDetached();
    }
}

GameObject* NodeObject::asGameObject()
{
    return (m_kind == NodeObjectKind::GameObject) ? static_cast<GameObject*>(this) : nullptr;
}

const GameObject* NodeObject::asGameObject() const
{
    return (m_kind == NodeObjectKind::GameObject) ? static_cast<const GameObject*>(this) : nullptr;
}

Light* NodeObject::asLight()
{
    return (m_kind == NodeObjectKind::Light) ? static_cast<Light*>(this) : nullptr;
}

const Light* NodeObject::asLight() const
{
    return (m_kind == NodeObjectKind::Light) ? static_cast<const Light*>(this) : nullptr;
}

Camera* NodeObject::asCamera()
{
    return (m_kind == NodeObjectKind::Camera) ? static_cast<Camera*>(this) : nullptr;
}

const Camera* NodeObject::asCamera() const
{
    return (m_kind == NodeObjectKind::Camera) ? static_cast<const Camera*>(this) : nullptr;
}

ParticleEmitter* NodeObject::asParticleEmitter()
{
    return (m_kind == NodeObjectKind::ParticleEmitter) ? static_cast<ParticleEmitter*>(this) : nullptr;
}

const ParticleEmitter* NodeObject::asParticleEmitter() const
{
    return (m_kind == NodeObjectKind::ParticleEmitter) ? static_cast<const ParticleEmitter*>(this)
                                                       : nullptr;
}

Sprite* NodeObject::asSprite()
{
    return (m_kind == NodeObjectKind::Sprite) ? static_cast<Sprite*>(this) : nullptr;
}

const Sprite* NodeObject::asSprite() const
{
    return (m_kind == NodeObjectKind::Sprite) ? static_cast<const Sprite*>(this) : nullptr;
}

Collider* NodeObject::asCollider()
{
    return (m_kind == NodeObjectKind::Collider) ? static_cast<Collider*>(this) : nullptr;
}

const Collider* NodeObject::asCollider() const
{
    return (m_kind == NodeObjectKind::Collider) ? static_cast<const Collider*>(this) : nullptr;
}

CharacterController* NodeObject::asCharacterController()
{
    return (m_kind == NodeObjectKind::CharacterController) ? static_cast<CharacterController*>(this)
                                                           : nullptr;
}

const CharacterController* NodeObject::asCharacterController() const
{
    return (m_kind == NodeObjectKind::CharacterController) ? static_cast<const CharacterController*>(this)
                                                           : nullptr;
}

Sound* NodeObject::asSound()
{
    return (m_kind == NodeObjectKind::Sound) ? static_cast<Sound*>(this) : nullptr;
}

const Sound* NodeObject::asSound() const
{
    return (m_kind == NodeObjectKind::Sound) ? static_cast<const Sound*>(this) : nullptr;
}

Terrain* NodeObject::asTerrain()
{
    return (m_kind == NodeObjectKind::Terrain) ? static_cast<Terrain*>(this) : nullptr;
}

const Terrain* NodeObject::asTerrain() const
{
    return (m_kind == NodeObjectKind::Terrain) ? static_cast<const Terrain*>(this) : nullptr;
}

LineRenderer* NodeObject::asLineRenderer()
{
    return (m_kind == NodeObjectKind::LineRenderer) ? static_cast<LineRenderer*>(this) : nullptr;
}

const LineRenderer* NodeObject::asLineRenderer() const
{
    return (m_kind == NodeObjectKind::LineRenderer) ? static_cast<const LineRenderer*>(this) : nullptr;
}

Animator* NodeObject::asAnimator()
{
    return (m_kind == NodeObjectKind::Animator) ? static_cast<Animator*>(this) : nullptr;
}

const Animator* NodeObject::asAnimator() const
{
    return (m_kind == NodeObjectKind::Animator) ? static_cast<const Animator*>(this) : nullptr;
}

Tilemap* NodeObject::asTilemap()
{
    return (m_kind == NodeObjectKind::Tilemap) ? static_cast<Tilemap*>(this) : nullptr;
}

const Tilemap* NodeObject::asTilemap() const
{
    return (m_kind == NodeObjectKind::Tilemap) ? static_cast<const Tilemap*>(this) : nullptr;
}

ReactiveFog* NodeObject::asReactiveFog()
{
    return m_kind == NodeObjectKind::ReactiveFog ? static_cast<ReactiveFog*>(this) : nullptr;
}

const ReactiveFog* NodeObject::asReactiveFog() const
{
    return m_kind == NodeObjectKind::ReactiveFog ? static_cast<const ReactiveFog*>(this) : nullptr;
}

Cloth* NodeObject::asCloth()
{
    return m_kind == NodeObjectKind::Cloth ? static_cast<Cloth*>(this) : nullptr;
}

const Cloth* NodeObject::asCloth() const
{
    return m_kind == NodeObjectKind::Cloth ? static_cast<const Cloth*>(this) : nullptr;
}

Rope* NodeObject::asRope()
{
    return m_kind == NodeObjectKind::Rope ? static_cast<Rope*>(this) : nullptr;
}

const Rope* NodeObject::asRope() const
{
    return m_kind == NodeObjectKind::Rope ? static_cast<const Rope*>(this) : nullptr;
}

Puppet* NodeObject::asPuppet()
{
    return m_kind == NodeObjectKind::Puppet ? static_cast<Puppet*>(this) : nullptr;
}

const Puppet* NodeObject::asPuppet() const
{
    return m_kind == NodeObjectKind::Puppet ? static_cast<const Puppet*>(this) : nullptr;
}

ExpressionRig* NodeObject::asExpressionRig()
{
    return m_kind == NodeObjectKind::ExpressionRig ? static_cast<ExpressionRig*>(this) : nullptr;
}

const ExpressionRig* NodeObject::asExpressionRig() const
{
    return m_kind == NodeObjectKind::ExpressionRig ? static_cast<const ExpressionRig*>(this) : nullptr;
}

LiquidSurface* NodeObject::asLiquidSurface()
{
    return m_kind == NodeObjectKind::LiquidSurface ? static_cast<LiquidSurface*>(this) : nullptr;
}

const LiquidSurface* NodeObject::asLiquidSurface() const
{
    return m_kind == NodeObjectKind::LiquidSurface ? static_cast<const LiquidSurface*>(this) : nullptr;
}

LiquidVolume* NodeObject::asLiquidVolume()
{
    return m_kind == NodeObjectKind::LiquidVolume ? static_cast<LiquidVolume*>(this) : nullptr;
}

const LiquidVolume* NodeObject::asLiquidVolume() const
{
    return m_kind == NodeObjectKind::LiquidVolume ? static_cast<const LiquidVolume*>(this) : nullptr;
}

LiquidEmitter* NodeObject::asLiquidEmitter()
{
    return m_kind == NodeObjectKind::LiquidEmitter ? static_cast<LiquidEmitter*>(this) : nullptr;
}

const LiquidEmitter* NodeObject::asLiquidEmitter() const
{
    return m_kind == NodeObjectKind::LiquidEmitter ? static_cast<const LiquidEmitter*>(this) : nullptr;
}

SwarmSpawner* NodeObject::asSwarmSpawner()
{
    return m_kind == NodeObjectKind::SwarmSpawner ? static_cast<SwarmSpawner*>(this) : nullptr;
}

const SwarmSpawner* NodeObject::asSwarmSpawner() const
{
    return m_kind == NodeObjectKind::SwarmSpawner ? static_cast<const SwarmSpawner*>(this) : nullptr;
}

Swarm* NodeObject::asSwarm()
{
    return m_kind == NodeObjectKind::Swarm ? static_cast<Swarm*>(this) : nullptr;
}

const Swarm* NodeObject::asSwarm() const
{
    return m_kind == NodeObjectKind::Swarm ? static_cast<const Swarm*>(this) : nullptr;
}

SpringBones* NodeObject::asSpringBones()
{
    return m_kind == NodeObjectKind::SpringBones ? static_cast<SpringBones*>(this) : nullptr;
}

const SpringBones* NodeObject::asSpringBones() const
{
    return m_kind == NodeObjectKind::SpringBones ? static_cast<const SpringBones*>(this) : nullptr;
}

TailAnimator* NodeObject::asTailAnimator()
{
    return m_kind == NodeObjectKind::TailAnimator ? static_cast<TailAnimator*>(this) : nullptr;
}

const TailAnimator* NodeObject::asTailAnimator() const
{
    return m_kind == NodeObjectKind::TailAnimator ? static_cast<const TailAnimator*>(this) : nullptr;
}

Wind* NodeObject::asWind()
{
    return m_kind == NodeObjectKind::Wind ? static_cast<Wind*>(this) : nullptr;
}

const Wind* NodeObject::asWind() const
{
    return m_kind == NodeObjectKind::Wind ? static_cast<const Wind*>(this) : nullptr;
}

CameraScreen* NodeObject::asCameraScreen()
{
    return m_kind == NodeObjectKind::CameraScreen ? static_cast<CameraScreen*>(this) : nullptr;
}

const CameraScreen* NodeObject::asCameraScreen() const
{
    return m_kind == NodeObjectKind::CameraScreen ? static_cast<const CameraScreen*>(this) : nullptr;
}

VideoPlayer* NodeObject::asVideoPlayer()
{
    return m_kind == NodeObjectKind::VideoPlayer ? static_cast<VideoPlayer*>(this) : nullptr;
}

const VideoPlayer* NodeObject::asVideoPlayer() const
{
    return m_kind == NodeObjectKind::VideoPlayer ? static_cast<const VideoPlayer*>(this) : nullptr;
}

MeshInstances* NodeObject::asMeshInstances()
{
    return m_kind == NodeObjectKind::MeshInstances ? static_cast<MeshInstances*>(this) : nullptr;
}

const MeshInstances* NodeObject::asMeshInstances() const
{
    return m_kind == NodeObjectKind::MeshInstances ? static_cast<const MeshInstances*>(this) : nullptr;
}

Navigation* NodeObject::asNavigation()
{
    return m_kind == NodeObjectKind::Navigation ? static_cast<Navigation*>(this) : nullptr;
}

const Navigation* NodeObject::asNavigation() const
{
    return m_kind == NodeObjectKind::Navigation ? static_cast<const Navigation*>(this) : nullptr;
}

NavAgent* NodeObject::asNavAgent()
{
    return m_kind == NodeObjectKind::NavAgent ? static_cast<NavAgent*>(this) : nullptr;
}

const NavAgent* NodeObject::asNavAgent() const
{
    return m_kind == NodeObjectKind::NavAgent ? static_cast<const NavAgent*>(this) : nullptr;
}

DungeonBuilder* NodeObject::asDungeonBuilder()
{
    return m_kind == NodeObjectKind::DungeonBuilder ? static_cast<DungeonBuilder*>(this) : nullptr;
}

const DungeonBuilder* NodeObject::asDungeonBuilder() const
{
    return m_kind == NodeObjectKind::DungeonBuilder ? static_cast<const DungeonBuilder*>(this) : nullptr;
}

CityBuilder* NodeObject::asCityBuilder()
{
    return m_kind == NodeObjectKind::CityBuilder ? static_cast<CityBuilder*>(this) : nullptr;
}

const CityBuilder* NodeObject::asCityBuilder() const
{
    return m_kind == NodeObjectKind::CityBuilder ? static_cast<const CityBuilder*>(this) : nullptr;
}

Destructible* NodeObject::asDestructible()
{
    return m_kind == NodeObjectKind::Destructible ? static_cast<Destructible*>(this) : nullptr;
}

const Destructible* NodeObject::asDestructible() const
{
    return m_kind == NodeObjectKind::Destructible ? static_cast<const Destructible*>(this) : nullptr;
}

Joint* NodeObject::asJoint()
{
    return m_kind == NodeObjectKind::Joint ? static_cast<Joint*>(this) : nullptr;
}

const Joint* NodeObject::asJoint() const
{
    return m_kind == NodeObjectKind::Joint ? static_cast<const Joint*>(this) : nullptr;
}

Vehicle* NodeObject::asVehicle()
{
    return m_kind == NodeObjectKind::Vehicle ? static_cast<Vehicle*>(this) : nullptr;
}

const Vehicle* NodeObject::asVehicle() const
{
    return m_kind == NodeObjectKind::Vehicle ? static_cast<const Vehicle*>(this) : nullptr;
}

VirtualGeometry* NodeObject::asVirtualGeometry()
{
    return m_kind == NodeObjectKind::VirtualGeometry ? static_cast<VirtualGeometry*>(this) : nullptr;
}

const VirtualGeometry* NodeObject::asVirtualGeometry() const
{
    return m_kind == NodeObjectKind::VirtualGeometry ? static_cast<const VirtualGeometry*>(this) : nullptr;
}

SoftBody* NodeObject::asSoftBody()
{
    return m_kind == NodeObjectKind::SoftBody ? static_cast<SoftBody*>(this) : nullptr;
}

const SoftBody* NodeObject::asSoftBody() const
{
    return m_kind == NodeObjectKind::SoftBody ? static_cast<const SoftBody*>(this) : nullptr;
}

Ragdoll* NodeObject::asRagdoll()
{
    return m_kind == NodeObjectKind::Ragdoll ? static_cast<Ragdoll*>(this) : nullptr;
}

const Ragdoll* NodeObject::asRagdoll() const
{
    return m_kind == NodeObjectKind::Ragdoll ? static_cast<const Ragdoll*>(this) : nullptr;
}

} // namespace mh
