#include "Behaviours/CameraCycler.h"

#include "MostlyHarmless/Camera.h"
#include "MostlyHarmless/Node.h"
#include "MostlyHarmless/Scene.h"

#include <algorithm>
#include <sstream>

namespace
{
mh::Camera* cameraOn(mh::Node* node)
{
    if (!node)
    {
        return nullptr;
    }
    for (const auto& object : node->objects())
    {
        if (mh::Camera* camera = object ? object->asCamera() : nullptr)
        {
            return camera;
        }
    }
    return nullptr;
}

std::string trim(const std::string& text)
{
    const auto first = text.find_first_not_of(" \t");
    if (first == std::string::npos)
    {
        return {};
    }
    const auto last = text.find_last_not_of(" \t");
    return text.substr(first, last - first + 1);
}
} // namespace

CameraCycler::CameraCycler(mh::Scene& scene) : m_scene(scene) {}

void CameraCycler::setCameras(std::string names)
{
    m_cameraNames = std::move(names);
    m_cameras.clear();
}

void CameraCycler::setInterval(float seconds) { m_interval = std::clamp(seconds, 0.1f, 600.f); }

void CameraCycler::resolve()
{
    m_cameras.clear();
    std::stringstream stream(m_cameraNames);
    std::string item;
    while (std::getline(stream, item, ','))
    {
        const std::string name = trim(item);
        if (name.empty())
        {
            continue;
        }
        if (mh::Camera* camera = cameraOn(m_scene.root().find(name)))
        {
            m_cameras.push_back(camera);
        }
    }
}

void CameraCycler::activate(std::size_t index)
{
    if (m_cameras.empty())
    {
        return;
    }
    m_current = index % m_cameras.size();
    m_scene.setMainCamera(m_cameras[m_current]);
}

void CameraCycler::onStart()
{
    resolve();
    m_elapsed = 0.f;
    activate(0);
}

void CameraCycler::onUpdate(float dt)
{
    if (m_cameras.empty())
    {
        resolve();
        if (m_cameras.empty())
        {
            return;
        }
        activate(0);
    }
    m_elapsed += std::max(dt, 0.f);
    while (m_elapsed >= m_interval)
    {
        m_elapsed -= m_interval;
        activate(m_current + 1);
    }
}
