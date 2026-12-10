#pragma once

#include "MostlyHarmless/Behaviour.h"

#include <string>
#include <vector>

namespace mh
{
class Camera;
class Scene;
}

// Game-only: every `interval` seconds makes the next camera in `cameras` the scene's main camera.
// `cameras` is a comma-separated list of node names (each node holds a Camera). Order loops.
class CameraCycler final : public mh::Behaviour
{
public:
    explicit CameraCycler(mh::Scene& scene);

    void onStart() override;
    void onUpdate(float dt) override;

    const std::string& cameras() const { return m_cameraNames; }
    void setCameras(std::string names);
    float interval() const { return m_interval; }
    void setInterval(float seconds);

private:
    void resolve();
    void activate(std::size_t index);

    mh::Scene& m_scene;
    std::string m_cameraNames = "CamEyeLevel,CamElevated,CamWall";
    float m_interval = 5.f;
    float m_elapsed = 0.f;
    std::size_t m_current = 0;
    std::vector<mh::Camera*> m_cameras;
};
