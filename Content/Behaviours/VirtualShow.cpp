#include "Behaviours/VirtualShow.h"

#include "MostlyHarmless/Node.h"
#include "MostlyHarmless/RenderSystem.h"
#include "MostlyHarmless/Scene.h"
#include "MostlyHarmless/Session.h"
#include "MostlyHarmless/UiDocument.h"
#include "MostlyHarmless/UiLabel.h"
#include "MostlyHarmless/VirtualGeometry.h"

#include <cstdio>
#include <string>
#include <vector>

namespace
{

mh::ui::Label* statsLabel(mh::Scene& scene)
{
    mh::ui::Document& document = scene.uiDocument();
    for (std::size_t i = 0; i < document.widgets.size() && i < document.runtimeWidgets.size(); ++i)
    {
        if (document.widgets[i].id == "virtual_stats" && document.widgets[i].type == "label")
        {
            return static_cast<mh::ui::Label*>(document.runtimeWidgets[i].get());
        }
    }
    return nullptr;
}

// 21000000 as "21 000 000".
std::string spaced(unsigned long long value)
{
    std::string digits = std::to_string(value);
    for (int at = static_cast<int>(digits.size()) - 3; at > 0; at -= 3)
    {
        digits.insert(static_cast<std::size_t>(at), " ");
    }
    return digits;
}

} // namespace

VirtualShow::VirtualShow(mh::Scene& scene, mh::Session* session)
    : m_scene(scene)
    , m_session(session)
{
}

void VirtualShow::onStart()
{
    // How many nodes draw virtual geometry, and the triangles their meshes have between them.
    m_nodes = 0;
    m_triangles = 0;
    std::vector<mh::Node*> stack{&m_scene.root()};
    while (!stack.empty())
    {
        mh::Node* node = stack.back();
        stack.pop_back();
        for (const auto& object : node->objects())
        {
            mh::VirtualGeometry* drawn = object ? object->asVirtualGeometry() : nullptr;
            if (!drawn)
            {
                continue;
            }
            ++m_nodes;
            if (const auto data = m_scene.virtualMeshData(drawn->meshId()))
            {
                m_triangles += data->sourceTriangles;
            }
        }
        for (const auto& child : node->children())
        {
            if (child)
            {
                stack.push_back(child.get());
            }
        }
    }
    write();
}

void VirtualShow::onUpdate(float dt)
{
    m_wait -= dt;
    if (m_wait <= 0.f)
    {
        m_wait = 0.25f;
        write();
    }
}

void VirtualShow::write()
{
    mh::ui::Label* label = statsLabel(m_scene);
    if (!label)
    {
        return;
    }
    const mh::VirtualGeometryStats stats = m_scene.virtualGeometryStats();
    char text[640];
    int length = std::snprintf(
        text,
        sizeof(text),
        "VIRTUAL GEOMETRY\n%u nodes of one mesh: %s triangles in the scene\n",
        m_nodes,
        spaced(m_triangles).c_str());
    if (m_session && m_session->renderer && length > 0 && length < static_cast<int>(sizeof(text)))
    {
        const mh::FrameStats& frame = m_session->renderer->lastFrameStats();
        length += std::snprintf(
            text + length,
            sizeof(text) - static_cast<std::size_t>(length),
            "FPS: %.0f   draw calls: %u\n",
            static_cast<double>(frame.fpsSmoothed),
            static_cast<unsigned>(frame.drawCalls));
    }
    if (length > 0 && length < static_cast<int>(sizeof(text)))
    {
        if (stats.instances == 0)
        {
            std::snprintf(
                text + length,
                sizeof(text) - static_cast<std::size_t>(length),
                "This renderer draws the meshes whole.");
        }
        else
        {
            std::snprintf(
                text + length,
                sizeof(text) - static_cast<std::size_t>(length),
                "In view: %u nodes\n"
                "Clusters drawn: %s in compute, %s by the rasterizer\n"
                "Clusters hidden behind others: %s\n"
                "Pages on the GPU: %u of %u, %.1f of %.0f MB",
                stats.instances,
                spaced(stats.visibleClusters).c_str(),
                spaced(stats.hardwareClusters).c_str(),
                spaced(stats.hiddenClusters).c_str(),
                stats.pagesHere,
                stats.pages,
                static_cast<double>(stats.pageBytes) / (1024.0 * 1024.0),
                static_cast<double>(stats.memoryBytes) / (1024.0 * 1024.0));
        }
    }
    label->setText(text);
}
