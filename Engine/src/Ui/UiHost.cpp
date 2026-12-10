#include "MostlyHarmless/UiHost.h"
#include "FilesJson.h"

#include "MostlyHarmless/Log.h"
#include "MostlyHarmless/RenderSystem.h"
#include "MostlyHarmless/Texture.h"
#include "Platform.h"

#include <nlohmann/json.hpp>

#include <fstream>

namespace mh
{

namespace
{

void forgetDocumentGpu(RenderSystem* renderSystem, ui::Document& doc)
{
    if (!renderSystem)
    {
        doc.clearRuntime();
        return;
    }
    renderSystem->waitIdle();
    for (auto& entry : doc.runtimeAtlases)
    {
        if (entry.second)
        {
            if (Texture* tex = entry.second->texture())
            {
                renderSystem->forgetTexture(tex);
            }
        }
    }
    for (auto& entry : doc.runtimeFonts)
    {
        if (entry.second)
        {
            if (Texture* tex = entry.second->texture())
            {
                renderSystem->forgetTexture(tex);
            }
        }
    }
    doc.clearRuntime();
}

} // namespace

UiHost::~UiHost()
{
    clear();
}

void UiHost::forgetGpu()
{
    forgetDocumentGpu(m_renderSystem, m_doc);
}

void UiHost::clear()
{
    forgetGpu();
    m_name.clear();
    m_canvas.modal = false;
    m_canvas.referenceHeight = 720;
    m_ready = false;
    m_renderSystem = nullptr;
}

bool UiHost::loadFromManifest(
    const std::filesystem::path& path,
    RenderSystem& renderSystem,
    const ui::ActionMap* actions)
{
    const auto resolved = resolveResourcePath(path);
    mh::JsonFile file(resolved);
    if (!file)
    {
        logError("UiHost: failed to open manifest %s", resolved.string().c_str());
        return false;
    }

    nlohmann::json json;
    try
    {
        file >> json;
    }
    catch (const std::exception& ex)
    {
        logError("UiHost: failed to parse %s: %s", resolved.string().c_str(), ex.what());
        return false;
    }

    return loadFromManifest(json, resolved, renderSystem, actions);
}

bool UiHost::loadFromManifest(
    const nlohmann::json& json,
    const std::filesystem::path& sourcePath,
    RenderSystem& renderSystem,
    const ui::ActionMap* actions)
{
    const std::string kind = json.value("kind", std::string{"ui"});
    if (kind != "ui")
    {
        logError(
            "UiHost: manifest %s kind is '%s' (expected ui)",
            sourcePath.string().c_str(),
            kind.c_str());
        return false;
    }

    const std::string stagedName = json.value("name", sourcePath.stem().string());
    const std::string documentPath = json.value("document", std::string{});
    if (documentPath.empty())
    {
        logError("UiHost: manifest %s missing document", sourcePath.string().c_str());
        return false;
    }

    ui::Document stagedDoc;
    std::string error;
    if (!ui::loadDocument(documentPath, stagedDoc, error))
    {
        logError("UiHost: loadDocument(%s) failed: %s", documentPath.c_str(), error.c_str());
        return false;
    }

    ui::Canvas stagedCanvas;
    stagedCanvas.referenceHeight = stagedDoc.referenceHeight > 0 ? stagedDoc.referenceHeight : 720;
    stagedCanvas.modal = stagedDoc.modal;
    stagedCanvas.dragThreshold = stagedDoc.dragThreshold;
    stagedCanvas.tooltipDelay = stagedDoc.tooltipDelay;

    ui::ActionMap empty;
    const ui::ActionMap& map = actions ? *actions : empty;
    if (!ui::instantiate(stagedDoc, stagedCanvas, map, renderSystem))
    {
        logError("UiHost: instantiate failed for %s", documentPath.c_str());
        // instantiate may have created GPU textures that did not commit to stagedDoc;
        // clear any runtime that did commit, then leave live host untouched.
        forgetDocumentGpu(&renderSystem, stagedDoc);
        return false;
    }

    forgetGpu();
    m_doc = std::move(stagedDoc);
    m_canvas = std::move(stagedCanvas);
    m_name = stagedName;
    m_renderSystem = &renderSystem;
    m_ready = true;
    logInfo(
        "UiHost: loaded '%s' from %s (document %s)",
        m_name.c_str(),
        sourcePath.string().c_str(),
        documentPath.c_str());
    return true;
}

void UiHost::setScreen(int width, int height)
{
    if (m_ready)
    {
        m_canvas.setScreen(width, height);
    }
}

void UiHost::update(float dt)
{
    if (m_ready)
    {
        m_canvas.update(dt);
    }
}

void UiHost::submit(RenderSystem& renderSystem)
{
    if (m_ready)
    {
        m_canvas.submit(renderSystem);
    }
}

} // namespace mh
