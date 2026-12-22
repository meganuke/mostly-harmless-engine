#include "Behaviours/RegisterGameBehaviours.h"

#include "Behaviours/PlayerMotor.h"
#include "Behaviours/SelfRotate.h"
#include "Behaviours/CameraFollow.h"
#include "Behaviours/PauseMenu.h"
#include "Behaviours/DevCommands.h"
#include "Behaviours/CameraCycler.h"
#include "Behaviours/VirtualShow.h"
// <mh-behaviour-includes>
#include "MostlyHarmless/BehaviourRegistry.h"
#include "MostlyHarmless/InputMap.h"
#include "MostlyHarmless/Layer.h"
#include "MostlyHarmless/Scene.h"
#include "MostlyHarmless/SceneManager.h"
#include "MostlyHarmless/Session.h"
namespace
{

mh::Behaviour* createPlayerMotor(const mh::BehaviourCreateContext& ctx)
{
    if (!ctx.scene)
    {
        return nullptr;
    }
    return new PlayerMotor(ctx.actions, *ctx.scene);
}

mh::Behaviour* createPauseMenu(const mh::BehaviourCreateContext& ctx)
{
    if (!ctx.session)
    {
        return nullptr;
    }
    return new PauseMenu(*ctx.session);
}

mh::Behaviour* createDevCommands(const mh::BehaviourCreateContext& ctx)
{
    if (!ctx.session)
    {
        return nullptr;
    }
    return new DevCommands(*ctx.session);
}

float getWalkSpeed(const mh::Behaviour& behaviour)
{
    return static_cast<const PlayerMotor&>(behaviour).walkSpeed();
}

void setWalkSpeed(mh::Behaviour& behaviour, float value)
{
    static_cast<PlayerMotor&>(behaviour).setWalkSpeed(value);
}

const mh::FieldDesc kPlayerMotorFields[] = {
    {
        "walkSpeed",
        mh::FieldKind::Float,
        getWalkSpeed,
        setWalkSpeed,
        nullptr,
        nullptr,
        nullptr,
        nullptr,
        nullptr,
        nullptr,
        nullptr,
        nullptr,
        0.1f,
        50.f,
        true,
        nullptr,
        0,
    },
};

mh::Behaviour* createSelfRotate(const mh::BehaviourCreateContext& ctx)
{
    (void)ctx;
    return new SelfRotate();
}

float getDegreesPerSecond(const mh::Behaviour& behaviour)
{
    return static_cast<const SelfRotate&>(behaviour).degreesPerSecond();
}

void setDegreesPerSecond(mh::Behaviour& behaviour, float value)
{
    static_cast<SelfRotate&>(behaviour).setDegreesPerSecond(value);
}

const mh::FieldDesc kSelfRotateFields[] = {
    {
        "degreesPerSecond",
        mh::FieldKind::Float,
        getDegreesPerSecond,
        setDegreesPerSecond,
        nullptr,
        nullptr,
        nullptr,
        nullptr,
        nullptr,
        nullptr,
        nullptr,
        nullptr,
        0.f,
        0.f,
        false,
        nullptr,
        0,
    },
};

mh::Behaviour* createCameraFollow(const mh::BehaviourCreateContext& ctx)
{
    if (!ctx.scene)
    {
        return nullptr;
    }
    return new CameraFollow(*ctx.scene);
}

std::string getTargetName(const mh::Behaviour& behaviour)
{
    return static_cast<const CameraFollow&>(behaviour).targetName();
}

void setTargetName(mh::Behaviour& behaviour, const std::string& value)
{
    static_cast<CameraFollow&>(behaviour).setTargetName(value);
}

mh::vector3 getOffset(const mh::Behaviour& behaviour)
{
    return static_cast<const CameraFollow&>(behaviour).offset();
}

void setOffset(mh::Behaviour& behaviour, const mh::vector3& value)
{
    static_cast<CameraFollow&>(behaviour).setOffset(value);
}

float getSmooth(const mh::Behaviour& behaviour)
{
    return static_cast<const CameraFollow&>(behaviour).smooth();
}

void setSmooth(mh::Behaviour& behaviour, float value)
{
    static_cast<CameraFollow&>(behaviour).setSmooth(value);
}

const mh::FieldDesc kCameraFollowFields[] = {
    {
        "targetName",
        mh::FieldKind::String,
        nullptr,
        nullptr,
        nullptr,
        nullptr,
        nullptr,
        nullptr,
        getTargetName,
        setTargetName,
        nullptr,
        nullptr,
        0.f,
        0.f,
        false,
        nullptr,
        0,
    },
    {
        "offset",
        mh::FieldKind::Vec3,
        nullptr,
        nullptr,
        nullptr,
        nullptr,
        nullptr,
        nullptr,
        nullptr,
        nullptr,
        getOffset,
        setOffset,
        0.f,
        0.f,
        false,
        nullptr,
        0,
    },
    {
        "smooth",
        mh::FieldKind::Float,
        getSmooth,
        setSmooth,
        nullptr,
        nullptr,
        nullptr,
        nullptr,
        nullptr,
        nullptr,
        nullptr,
        nullptr,
        0.f,
        5.f,
        true,
        nullptr,
        0,
    },
};
mh::Behaviour* createCameraCycler(const mh::BehaviourCreateContext& ctx)
{
    if (!ctx.scene)
    {
        return nullptr;
    }
    return new CameraCycler(*ctx.scene);
}

std::string getCameraCyclerCameras(const mh::Behaviour& behaviour)
{
    return static_cast<const CameraCycler&>(behaviour).cameras();
}

void setCameraCyclerCameras(mh::Behaviour& behaviour, const std::string& value)
{
    static_cast<CameraCycler&>(behaviour).setCameras(value);
}

float getCameraCyclerInterval(const mh::Behaviour& behaviour)
{
    return static_cast<const CameraCycler&>(behaviour).interval();
}

void setCameraCyclerInterval(mh::Behaviour& behaviour, float value)
{
    static_cast<CameraCycler&>(behaviour).setInterval(value);
}

const mh::FieldDesc kCameraCyclerFields[] = {
    {"cameras", mh::FieldKind::String, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr,
     getCameraCyclerCameras, setCameraCyclerCameras, nullptr, nullptr, 0.f, 0.f, false, nullptr, 0},
    {"interval", mh::FieldKind::Float, getCameraCyclerInterval, setCameraCyclerInterval, nullptr, nullptr,
     nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, 0.1f, 600.f, true, nullptr, 0},
};
// <mh-behaviour-factories>
bool g_registered = false;

} // namespace

namespace
{
mh::Behaviour* createVirtualShow(const mh::BehaviourCreateContext& ctx)
{
    return ctx.scene ? new VirtualShow(*ctx.scene, ctx.session) : nullptr;
}
} // namespace

extern "C" void registerGameBehaviours()
{
    if (g_registered)
    {
        return;
    }
    g_registered = true;

    {
        mh::BehaviourDesc desc;
        desc.typeId = "PlayerMotor";
        desc.displayName = "Player Motor";
        desc.create = createPlayerMotor;
        desc.fields = kPlayerMotorFields;
        desc.fieldCount = sizeof(kPlayerMotorFields) / sizeof(kPlayerMotorFields[0]);
        mh::BehaviourRegistry::instance().registerType(desc);
    }
    {
        mh::BehaviourDesc desc;
        desc.typeId = "SelfRotate";
        desc.displayName = "Self Rotate";
        desc.create = createSelfRotate;
        desc.fields = kSelfRotateFields;
        desc.fieldCount = sizeof(kSelfRotateFields) / sizeof(kSelfRotateFields[0]);
        mh::BehaviourRegistry::instance().registerType(desc);
    }
    {
        mh::BehaviourDesc desc;
        desc.typeId = "CameraFollow";
        desc.displayName = "Camera Follow";
        desc.create = createCameraFollow;
        desc.fields = kCameraFollowFields;
        desc.fieldCount = sizeof(kCameraFollowFields) / sizeof(kCameraFollowFields[0]);
        mh::BehaviourRegistry::instance().registerType(desc);
    }
    {
        mh::BehaviourDesc desc;
        desc.typeId = "PauseMenu";
        desc.displayName = "Pause Menu";
        desc.create = createPauseMenu;
        desc.fields = nullptr;
        desc.fieldCount = 0;
        desc.sessionOnly = true;
        mh::BehaviourRegistry::instance().registerType(desc);
    }
    {
        mh::BehaviourDesc desc;
        desc.typeId = "DevCommands";
        desc.displayName = "Dev Commands";
        desc.create = createDevCommands;
        desc.fields = nullptr;
        desc.fieldCount = 0;
        desc.sessionOnly = true;
        mh::BehaviourRegistry::instance().registerType(desc);
    }
    {
        mh::BehaviourDesc desc;
        desc.typeId = "CameraCycler";
        desc.displayName = "Camera Cycler";
        desc.create = createCameraCycler;
        desc.fields = kCameraCyclerFields;
        desc.fieldCount = sizeof(kCameraCyclerFields) / sizeof(kCameraCyclerFields[0]);
        mh::BehaviourRegistry::instance().registerType(desc);
    }
    {
        mh::BehaviourDesc desc;
        desc.typeId = "VirtualShow";
        desc.displayName = "Virtual Show";
        desc.create = createVirtualShow;
        desc.fields = nullptr;
        desc.fieldCount = 0;
        mh::BehaviourRegistry::instance().registerType(desc);
    }
    // <mh-behaviour-register>
}
