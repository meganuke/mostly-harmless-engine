#pragma once

#include "MostlyHarmless/RenderSystem.h"
#include "MostlyHarmless/Texture.h"

#include <cstdint>
#include <memory>

namespace bench
{

// A renderer that accepts every call and draws nothing. CPU cases time the scene's own
// per-frame work (tree, lists, submission) without a GPU in the way.
class NullRender : public mh::RenderSystem
{
public:
    int draws = 0;
    std::uint64_t meshDraws = 0;
    std::uint64_t skinMatrices = 0;

    bool init(mh::Window&) override { return false; }
    void resize(int, int) override {}
    void beginFrame() override {}
    void setViewProjection(const mh::Matrix4&, const mh::Matrix4&) override {}
    void setCameraPosition(const mh::vector3&) override {}
    void setLights(const mh::LightData*, std::uint32_t) override { ++draws; }
    std::unique_ptr<mh::Texture> createTexture(const mh::Image&, mh::GpuSamplerMode) override
    {
        // A real (empty) texture: a null one makes the scene retry its default textures every call.
        return std::make_unique<mh::Texture>();
    }
    void waitIdle() override {}
    void forgetTexture(mh::Texture*) override {}
    void drawMesh(
        const mh::Mesh&,
        const mh::Material&,
        const mh::Matrix4&,
        std::uint32_t,
        std::uint32_t,
        const mh::Matrix4* skinPalette,
        std::uint32_t skinCount,
        const void*,
        std::uint32_t,
        float,
        float,
        const mh::vector3*,
        float,
        const mh::vector3*,
        bool,
        const mh::vector3*,
        bool,
        const mh::vector3*) override
    {
        // Counted so a case can prove its meshes and palettes reached the renderer.
        ++meshDraws;
        if (skinPalette && skinCount > 0)
        {
            skinMatrices += skinCount;
        }
    }
    void drawTransparent(
        const mh::Mesh&,
        mh::Texture*,
        const mh::Matrix4&,
        std::uint32_t,
        std::uint32_t,
        mh::TransparentBlend,
        const float*,
        const char*,
        const mh::Matrix4*,
        std::uint32_t,
        bool,
        float,
        float) override
    {
    }
    void drawForward(
        const mh::Mesh&,
        mh::Texture*,
        const mh::Matrix4&,
        std::uint32_t,
        std::uint32_t,
        const float*,
        const char*,
        const mh::Matrix4*,
        std::uint32_t) override
    {
    }
    void drawUi(const mh::Mesh&, mh::Texture*, const mh::Matrix4&, const mh::UiScissor*) override {}
    void endFrame() override {}
    void present() override {}
    void shutdown() override {}
    bool allowWorkerUploads = false;
    bool beginWorkerUploads() override { return allowWorkerUploads; }
    const char* name() const override { return "null"; }
};

} // namespace bench
