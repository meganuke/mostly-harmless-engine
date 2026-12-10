#pragma once

#include "MostlyHarmless/Api.h"
#include "MostlyHarmless/Ui.h"

#include <filesystem>
#include <memory>
#include <string>

#include <nlohmann/json.hpp>

namespace mh
{

class RenderSystem;

// Owns a UI document/canvas slot for scene kind "ui". Not a second G-buffer/Jolt Scene.
class MH_API UiHost
{
public:
    UiHost() = default;
    ~UiHost();

    UiHost(const UiHost&) = delete;
    UiHost& operator=(const UiHost&) = delete;

    // Minimal manifest: { "name", "kind":"ui", "document":"ui/pause.json" }
    // Soft-fail: returns false on errors; preserves prior UI (stage-then-swap).
    bool loadFromManifest(
        const std::filesystem::path& path,
        RenderSystem& renderSystem,
        const ui::ActionMap* actions = nullptr);
    // Already-parsed JSON (no second disk read). sourcePath is the resolved manifest path.
    bool loadFromManifest(
        const nlohmann::json& json,
        const std::filesystem::path& sourcePath,
        RenderSystem& renderSystem,
        const ui::ActionMap* actions = nullptr);

    void clear();
    void setScreen(int width, int height);
    void update(float dt = 0.f);
    void submit(RenderSystem& renderSystem);

    bool ready() const { return m_ready; }
    ui::Canvas& canvas() { return m_canvas; }
    const ui::Canvas& canvas() const { return m_canvas; }
    const std::string& name() const { return m_name; }

private:
    void forgetGpu();

    std::string m_name;
    ui::Canvas m_canvas;
    ui::Document m_doc;
    RenderSystem* m_renderSystem = nullptr;
    bool m_ready = false;
};

} // namespace mh
