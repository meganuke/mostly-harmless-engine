#pragma once

#include "MostlyHarmless/Behaviour.h"

namespace mh
{
class Scene;
struct Session;
}

// The sample scene VirtualGeometry.json: writes what the scene's virtual geometry came to
// (Scene::virtualGeometryStats) into the label "virtual_stats" of the scene's HUD, four
// times a second.
class VirtualShow final : public mh::Behaviour
{
public:
    VirtualShow(mh::Scene& scene, mh::Session* session);

    void onStart() override;
    void onUpdate(float dt) override;

private:
    void write();

    mh::Scene& m_scene;
    mh::Session* m_session = nullptr;
    float m_wait = 0.f;
    // Counted once: the scene does not change while it runs.
    unsigned m_nodes = 0;
    unsigned long long m_triangles = 0;
};
