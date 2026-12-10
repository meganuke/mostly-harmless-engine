#pragma once

#include "MostlyHarmless/Behaviour.h"
#include "MostlyHarmless/Vector3.h"

#include <string>

namespace mh
{
class Scene;
}

// Game-only: keep this node at target+offset and look at the target (third-person follow).
class CameraFollow : public mh::Behaviour
{
public:
    explicit CameraFollow(mh::Scene& scene);

    // Pose runs in onLateUpdate (post-physics). onUpdate must not write pose.
    void onUpdate(float dt) override;
    void onLateUpdate(float dt) override;

    const std::string& targetName() const { return m_targetName; }
    void setTargetName(std::string name);

    const mh::vector3& offset() const { return m_offset; }
    void setOffset(const mh::vector3& offset);

    float smooth() const { return m_smooth; }
    void setSmooth(float smooth);

private:
    mh::Scene& m_scene;
    std::string m_targetName = "Player";
    mh::vector3 m_offset{0.f, 3.f, 6.f};
    float m_smooth = 0.f;
};
