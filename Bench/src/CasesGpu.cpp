#include "Cases.h"

#include "Rig.h"
#include "Session.h"

#include "MostlyHarmless/Animator.h"
#include "MostlyHarmless/BehaviourSystem.h"
#include "MostlyHarmless/Camera.h"
#include "MostlyHarmless/Terrain.h"
#include "MostlyHarmless/CharacterController.h"
#include "MostlyHarmless/ColorGrade.h"
#include "MostlyHarmless/Collider.h"
#include "MostlyHarmless/ReactiveFog.h"
#include "MostlyHarmless/Asset.h"
#include "MostlyHarmless/Destructible.h"
#include "MostlyHarmless/Rubble.h"
#include "MostlyHarmless/DungeonBuilder.h"
#include "MostlyHarmless/GameObject.h"
#include "MostlyHarmless/Navigation.h"
#include "MostlyHarmless/GpuCompute.h"
#include "MostlyHarmless/Light.h"
#include "MostlyHarmless/LiquidSurface.h"
#include "MostlyHarmless/LiquidVolume.h"
#include "MostlyHarmless/Material.h"
#include "MostlyHarmless/MeshInstances.h"
#include "MostlyHarmless/VirtualGeometry.h"
#include "MostlyHarmless/ParticleEmitter.h"
#include "MostlyHarmless/Paths.h"
#include "MostlyHarmless/Scene.h"
#include "MostlyHarmless/SceneManager.h"
#include "MostlyHarmless/SkinPalette.h"
#include "MostlyHarmless/Sprite.h"
#include "MostlyHarmless/Swarm.h"
#include "MostlyHarmless/Tilemap.h"
#include "MostlyHarmless/Texture.h"
#include "MostlyHarmless/TextureCodec.h"
#include "MostlyHarmless/Video.h"
#include "MostlyHarmless/ImageImporter.h"
#include "MostlyHarmless/UiFont.h"
#include "MostlyHarmless/UiLabel.h"
#include "MostlyHarmless/UiWidget.h"
#include "Render/ShadowMaps.h"
#include "SwarmRagdoll.h"

#include <algorithm>
#include <chrono>
#include <fstream>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <memory>
#include <sstream>
#include <string>
#include <unordered_map>
#include <vector>

#ifndef MH_SOURCE_DIR
#define MH_SOURCE_DIR "."
#endif

namespace bench
{

namespace
{

class SolidWidget : public mh::ui::Widget
{
public:
    void onFill(mh::ui::Geometry&) override {}
};

struct SceneExit
{
    mh::Scene* scene = nullptr;
    mh::RenderSystem* renderer = nullptr;
    ~SceneExit()
    {
        if (scene && renderer)
        {
            scene->destroyGpu(*renderer);
        }
    }
};

std::string num(float value)
{
    std::ostringstream out;
    out.setf(std::ios::fixed);
    out.precision(2);
    out << value;
    return out.str();
}

void takeRun(CaseResult& result, const TimedRun& run)
{
    result.medianWallMs = run.medianWall;
    result.extra["p99WallMs"] = run.p99Wall;
    result.extra["medianGpuMs"] = run.medianGpu;
    result.extra["p99GpuMs"] = run.p99Gpu;
    result.extra["medianRecordMs"] = run.medianRecord;
    result.extra["medianUpdateMs"] = run.medianUpdate;
    result.extra["coldWallMs"] = run.coldWallMs;
    result.extra["medianDraws"] = run.medianDraws;
    result.extra["medianOpaque"] = run.medianOpaque;
    result.extra["maxSkinOverflows"] = run.maxOverflow;
    result.extra["gpuMeasured"] = run.gpuMeasured;
}

bool gpuOk(CaseResult& result, const Session& session, const TimedRun& run, float bar, const char* name)
{
    if (!run.gpuMeasured)
    {
        if (session.type() == mh::RendererType::OpenGL)
        {
            result.check(true, name, "OpenGL leaves gpu*Ms at 0");
            return true;
        }
        result.check(false, name, "Vulkan left the timestamps at 0");
        return false;
    }
    result.check(run.medianGpu < bar, name, num(run.medianGpu) + " ms, bar " + num(bar));
    return run.medianGpu < bar;
}

std::unique_ptr<mh::Mesh> makeBox(float salt)
{
    std::vector<mh::Vertex> vertices(8);
    const float corner[8][3] = {
        {-0.5f, -0.5f, -0.5f}, {0.5f, -0.5f, -0.5f}, {0.5f, 0.5f, -0.5f}, {-0.5f, 0.5f, -0.5f},
        {-0.5f, -0.5f, 0.5f},  {0.5f, -0.5f, 0.5f},  {0.5f, 0.5f, 0.5f},  {-0.5f, 0.5f, 0.5f}};
    for (int i = 0; i < 8; ++i)
    {
        vertices[static_cast<std::size_t>(i)].position = {
            corner[i][0] + salt, corner[i][1], corner[i][2]};
        vertices[static_cast<std::size_t>(i)].normal = {0.f, 1.f, 0.f};
        vertices[static_cast<std::size_t>(i)].tangent = {1.f, 0.f, 0.f};
        vertices[static_cast<std::size_t>(i)].bitangentSign = 1.f;
    }
    const std::uint32_t indices[] = {
        0, 1, 2, 0, 2, 3, 4, 6, 5, 4, 7, 6, 0, 4, 5, 0, 5, 1,
        3, 2, 6, 3, 6, 7, 0, 3, 7, 0, 7, 4, 1, 5, 6, 1, 6, 2};
    auto mesh = std::make_unique<mh::Mesh>();
    mesh->setVertices(std::move(vertices));
    mesh->setIndices(std::vector<std::uint32_t>(indices, indices + 36));
    mesh->addSubMesh({"", 0, mesh->indexCount()});
    return mesh;
}

void prepareLit(mh::Material& material)
{
    material.setShader("gbuffer");
    material.setAlbedoColor({1.f, 1.f, 1.f});
    material.setRoughness(0.6f);
    material.setMetallic(0.f);
}

mh::Camera* addCamera(mh::Scene& scene, const mh::vector3& position, float fov, float farPlane)
{
    mh::Node* node = scene.createCameraNode(&scene.root(), "Cam");
    mh::Camera* camera = nullptr;
    for (const auto& object : node->objects())
    {
        if (object)
        {
            camera = object->asCamera();
        }
    }
    if (!camera)
    {
        return nullptr;
    }
    camera->setPerspective(fov, 16.f / 9.f, 0.1f, farPlane);
    node->setPosition(position);
    scene.setMainCamera(camera);
    return camera;
}

void lookAtGrid(mh::Scene& scene, int count, float spacing)
{
    const int cols = static_cast<int>(std::ceil(std::sqrt(static_cast<float>(count))));
    const float half = spacing * static_cast<float>(cols) * 0.5f;
    const float distance = half / std::tan(30.f * 3.14159265f / 180.f) + spacing * 2.f;
    addCamera(scene, {0.f, 0.f, distance}, 60.f, distance + half + 50.f);
}

void addSun(mh::Scene& scene, bool shadows)
{
    mh::Node* node = scene.createLightNode(&scene.root(), "Sun");
    for (const auto& object : node->objects())
    {
        if (!object)
        {
            continue;
        }
        if (mh::Light* light = object->asLight())
        {
            light->setType(mh::LightType::Directional);
            light->setCastShadows(shadows);
            light->setIntensity(1.5f);
        }
    }
    node->setPosition({0.f, 8.f, 2.f});
}

void addMesh(mh::Scene& scene, mh::Mesh* mesh, mh::Material& material, const mh::vector3& position)
{
    mh::Node* node = scene.createEmptyNode(&scene.root(), "mesh");
    auto object = std::make_unique<mh::GameObject>();
    object->setMesh(mesh);
    object->addMaterial(&material);
    node->attach(std::move(object));
    node->setPosition(position);
}

void scatter(mh::Scene& scene, const std::vector<mh::Mesh*>& meshes, mh::Material& material, float spacing)
{
    const int count = static_cast<int>(meshes.size());
    const int cols = std::max(1, static_cast<int>(std::ceil(std::sqrt(static_cast<float>(count)))));
    for (int i = 0; i < count; ++i)
    {
        const int x = i % cols;
        const int y = i / cols;
        addMesh(
            scene,
            meshes[static_cast<std::size_t>(i)],
            material,
            {(static_cast<float>(x) - cols * 0.5f) * spacing,
             (static_cast<float>(y) - cols * 0.5f) * spacing,
             0.f});
    }
}

void placeCharacters(
    mh::Scene& scene,
    mh::Mesh* mesh,
    mh::Material& material,
    const std::filesystem::path& clip,
    int count,
    float spacingX,
    float spacingY)
{
    const int cols = 50;
    const std::string clipPath = clip.string();
    for (int i = 0; i < count; ++i)
    {
        const int x = i % cols;
        const int y = i / cols;
        mh::Node* node = scene.createEmptyNode(&scene.root(), "ch");
        node->setPosition({
            (static_cast<float>(x) - 25.f) * spacingX,
            (static_cast<float>(y) - 15.f) * spacingY,
            0.f});
        auto object = std::make_unique<mh::GameObject>();
        object->setMesh(mesh);
        object->addMaterial(&material);
        node->attach(std::move(object));
        auto animator = std::make_unique<mh::Animator>();
        animator->setClip(clipPath);
        animator->setTime(static_cast<float>(i) * 0.0007f);
        animator->setLoop(true);
        animator->setPlaying(true);
        node->attach(std::move(animator));
    }
}

bool needRenderer(Session* session, CaseResult& result)
{
    if (session && session->ready())
    {
        result.renderer = session->rendererName();
        return true;
    }
    result.check(false, "renderer", "no window");
    return false;
}

} // namespace

CaseResult runC1(Session* session)
{
    CaseResult result;
    result.id = "C1";
    if (!needRenderer(session, result))
    {
        return result;
    }
    result.check(
        false,
        "readback",
        "reading the albedo and the normal on both backends is missing. readCompositeImage does not cover Vulkan or the g-buffer");
    return result;
}

CaseResult runC4(Session* session)
{
    CaseResult result;
    result.id = "C4";
    if (!needRenderer(session, result))
    {
        return result;
    }
    result.check(mh::kMaxSkinDraws >= 1500u, "ring", "kMaxSkinDraws is " + std::to_string(mh::kMaxSkinDraws));

    const auto runCount = [&](int count) {
        const std::filesystem::path dir =
            std::filesystem::temp_directory_path() / "mh-bench" / ("c4-" + std::to_string(count));
        std::error_code ec;
        std::filesystem::remove_all(dir, ec);
        std::filesystem::create_directories(dir, ec);
        const Rig rig = makeCharacterRig(1, 1, 4, dir);
        mh::Scene scene;
        SceneExit guard{&scene, &session->renderer()};
        mh::Material material;
        prepareLit(material);
        placeCharacters(scene, rig.mesh.get(), material, rig.clipFile, count, 0.6f, 0.6f);
        addCamera(scene, {0.f, 0.f, 40.f}, 60.f, 200.f);
        addSun(scene, false);
        MeasureOptions options;
        options.warmup = 5;
        options.frames = 5;
        const TimedRun run = session->measure(scene, options);
        const bool drawn = run.medianOpaque >= static_cast<std::uint32_t>(count) && run.maxOverflow == 0;
        result.check(
            drawn,
            std::to_string(count),
            "opaque draws " + std::to_string(run.medianOpaque) + ", overflow " +
                std::to_string(run.maxOverflow) + ", frustum " +
                std::to_string(run.frames.empty() ? 0 : run.frames.back().culledFrustum));
    };
    runCount(256);
    runCount(1500);
    return result;
}

CaseResult runC6(Session* session)
{
    CaseResult result;
    result.id = "C6";
    if (!needRenderer(session, result))
    {
        return result;
    }
    const std::filesystem::path path =
        std::filesystem::temp_directory_path() / "mh-bench" / "c6" / "scene.json";
    std::error_code ec;
    std::filesystem::create_directories(path.parent_path(), ec);

    {
        mh::Scene scene;
        scene.setName("bench-roundtrip");
        scene.setKind(mh::SceneKind::World2d);
        scene.setPhysicsEnabled(false);
        scene.setUiFile("ui/bench-roundtrip.json");
        mh::Node* node = scene.createEmptyNode(&scene.root(), "Marked");
        nlohmann::json behaviour = {{"type", "BenchMarker"}, {"value", 7}};
        node->addUnknownBehaviour(behaviour);
        result.check(scene.save(path), "save", path.string());
    }

    mh::Scene loaded;
    SceneExit guard{&loaded, &session->renderer()};
    const bool ok = loaded.load(path, session->renderer(), 16.f / 9.f);
    result.check(ok, "load", "Scene::load without the editor");
    if (!ok)
    {
        return result;
    }
    result.check(loaded.kind() == mh::SceneKind::World2d, "kind", mh::sceneKindToString(loaded.kind()));
    result.check(!loaded.physicsEnabled(), "physics", loaded.physicsEnabled() ? "on" : "off");
    result.check(loaded.uiFile() == "ui/bench-roundtrip.json", "uiFile", loaded.uiFile());
    const mh::Node* marked = loaded.root().find("Marked");
    const bool behaviour = marked && !marked->unknownBehaviours().empty() &&
                           marked->unknownBehaviours().front().value("type", "") == "BenchMarker" &&
                           marked->unknownBehaviours().front().value("value", 0) == 7;
    result.check(behaviour, "behaviour", "BenchMarker value 7");
    return result;
}

CaseResult runT0(Session* session)
{
    CaseResult result;
    result.id = "T0";
    if (!needRenderer(session, result))
    {
        return result;
    }
    mh::Scene scene;
    SceneExit guard{&scene, &session->renderer()};
    addCamera(scene, {0.f, 0.f, 4.f}, 60.f, 100.f);
    addSun(scene, false);
    const TimedRun run = session->measure(scene, {});
    takeRun(result, run);
    gpuOk(result, *session, run, 3.f, "gpu");
    result.check(
        run.medianRecord > 0.f && run.medianRecord < 1.f,
        "submit",
        num(run.medianRecord) + " ms, bar 1 ms");
    result.extra["coldWallMs"] = run.coldWallMs;
    return result;
}

CaseResult runT1(Session* session)
{
    CaseResult result;
    result.id = "T1";
    static_assert(mh::kDirectionalCascades == 3, "the sun uses three cascades");
    if (!needRenderer(session, result))
    {
        return result;
    }
    mh::Scene scene;
    SceneExit guard{&scene, &session->renderer()};
    mh::Material material;
    prepareLit(material);
    std::vector<std::unique_ptr<mh::Mesh>> owned;
    std::vector<mh::Mesh*> view;
    owned.reserve(100);
    for (int i = 0; i < 100; ++i)
    {
        owned.push_back(makeBox(static_cast<float>(i) * 0.001f));
        view.push_back(owned.back().get());
    }
    scatter(scene, view, material, 2.f);
    lookAtGrid(scene, 100, 2.f);
    addSun(scene, true);
    const TimedRun run = session->measure(scene, {});
    takeRun(result, run);
    result.check(run.medianWall < 8.f, "frame", num(run.medianWall) + " ms, bar 8. p99 " + num(run.p99Wall));
    result.check(true, "VRAM", "not measured: the engine exposes no counter");
    noteBackendGap(result, session->executableDir(), "T1", session->rendererName(), run.medianWall);
    return result;
}

CaseResult runT2(Session* session)
{
    CaseResult result;
    result.id = "T2";
    if (!needRenderer(session, result))
    {
        return result;
    }
    mh::Scene scene;
    SceneExit guard{&scene, &session->renderer()};
    mh::Material material;
    prepareLit(material);
    auto shared = makeBox(0.f);
    std::vector<mh::Mesh*> view(500, shared.get());
    scatter(scene, view, material, 1.5f);
    lookAtGrid(scene, 500, 1.5f);

    for (int i = 0; i < 32; ++i)
    {
        mh::Node* node = scene.createLightNode(&scene.root(), "lamp");
        node->setPosition({
            static_cast<float>(i % 8) * 3.f - 12.f,
            4.f,
            static_cast<float>(i / 8) * 3.f - 6.f});
        for (const auto& object : node->objects())
        {
            if (!object)
            {
                continue;
            }
            if (mh::Light* light = object->asLight())
            {
                light->setType(i == 0 ? mh::LightType::Directional : mh::LightType::Point);
                light->setCastShadows(i < 17);
                light->setRange(30.f);
                light->setIntensity(1.f);
            }
        }
    }

    std::vector<mh::LightData> lights;
    scene.appendLights(lights);
    int slots[40];
    const int cubes = mh::assignShadowCubeSlots(
        lights.data(), static_cast<int>(lights.size()), slots, 40);
    const bool seventeenth = lights.size() >= 17 && slots[16] == -1;
    result.check(lights.size() == 32 && cubes == 16 && seventeenth, "cubes", "32 lights, 16 cubes, light 17 without a cube");

    const TimedRun run = session->measure(scene, {});
    takeRun(result, run);
    result.check(run.medianWall < 16.7f, "frame", num(run.medianWall) + " ms, bar 16.7. p99 " + num(run.p99Wall));
    noteBackendGap(result, session->executableDir(), "T2", session->rendererName(), run.medianWall);
    return result;
}

CaseResult runT16(Session* session)
{
    CaseResult result;
    result.id = "T16";
    if (!needRenderer(session, result))
    {
        return result;
    }
    mh::Scene scene;
    SceneExit guard{&scene, &session->renderer()};
    mh::Material material;
    prepareLit(material);
    auto shared = makeBox(0.f);
    std::vector<mh::Mesh*> view(500, shared.get());
    scatter(scene, view, material, 1.5f);
    lookAtGrid(scene, 500, 1.5f);
    addSun(scene, false);

    // 31 small point lights (range 2.5) spread over the grid: each lights a patch of the
    // screen, the case the per-light scissor is for. 31 + the sun fills the 32-light frame.
    for (int i = 0; i < 31; ++i)
    {
        mh::Node* node = scene.createLightNode(&scene.root(), "lamp");
        node->setPosition({
            static_cast<float>(i % 8) * 4.f - 14.f,
            static_cast<float>(i / 8) * 4.f - 6.f,
            1.f});
        for (const auto& object : node->objects())
        {
            if (mh::Light* light = object ? object->asLight() : nullptr)
            {
                light->setType(mh::LightType::Point);
                light->setCastShadows(false);
                light->setRange(2.5f);
                light->setIntensity(2.f);
            }
        }
    }

    const TimedRun run = session->measure(scene, {});
    takeRun(result, run);
    result.check(
        run.medianWall < 16.7f,
        "frame",
        num(run.medianWall) + " ms, GPU " + num(run.medianGpu) + " ms, bar 16.7. p99 " + num(run.p99Wall));
    return result;
}

CaseResult runT20(Session* session)
{
    CaseResult result;
    result.id = "T20";
    if (!needRenderer(session, result))
    {
        return result;
    }
    mh::Scene scene;
    SceneExit guard{&scene, &session->renderer()};
    mh::Material material;
    prepareLit(material);
    auto shared = makeBox(0.f);
    std::vector<mh::Mesh*> view(500, shared.get());
    scatter(scene, view, material, 1.5f);
    lookAtGrid(scene, 500, 1.5f);
    addSun(scene, false);

    // The sun plus kMaxLights - 1 small point lights (range 2.5) over the grid: a full frame.
    const int lamps = mh::kMaxLights - 1;
    for (int i = 0; i < lamps; ++i)
    {
        mh::Node* node = scene.createLightNode(&scene.root(), "lamp");
        node->setPosition({
            static_cast<float>(i % 32) * 1.1f - 17.f,
            static_cast<float>(i / 32) * 1.1f - 8.5f,
            1.f});
        for (const auto& object : node->objects())
        {
            if (mh::Light* light = object ? object->asLight() : nullptr)
            {
                light->setType(mh::LightType::Point);
                light->setCastShadows(false);
                light->setRange(2.5f);
                light->setIntensity(2.f);
            }
        }
    }
    std::vector<mh::LightData> lights;
    scene.appendLights(lights);
    result.check(
        static_cast<int>(lights.size()) == mh::kMaxLights, "lights", std::to_string(lights.size()) + " in the scene");

    const TimedRun run = session->measure(scene, {});
    takeRun(result, run);
    result.check(
        run.medianWall < 16.7f,
        "frame",
        num(run.medianWall) + " ms, GPU " + num(run.medianGpu) + " ms, bar 16.7. p99 " + num(run.p99Wall));
    return result;
}

CaseResult runT3(Session* session)
{
    CaseResult result;
    result.id = "T3";
    if (!needRenderer(session, result))
    {
        return result;
    }
    float gpu64 = 0.f;
    bool measured64 = false;
    const auto once = [&](int bones) {
        const std::filesystem::path dir =
            std::filesystem::temp_directory_path() / "mh-bench" / ("t3-" + std::to_string(bones));
        std::error_code ec;
        std::filesystem::remove_all(dir, ec);
        std::filesystem::create_directories(dir, ec);
        const Rig rig = makeCharacterRig(70, 35, bones, dir);
        mh::Scene scene;
        SceneExit guard{&scene, &session->renderer()};
        mh::Material material;
        prepareLit(material);
        placeCharacters(scene, rig.mesh.get(), material, rig.clipFile, 1, 2.f, 2.f);
        addCamera(scene, {0.f, 0.8f, 4.f}, 60.f, 50.f);
        addSun(scene, true);
        return session->measure(scene, {});
    };
    const TimedRun small = once(64);
    const TimedRun full = once(128);
    takeRun(result, full);
    gpu64 = small.medianGpu;
    measured64 = small.gpuMeasured;
    result.extra["gpu64Ms"] = gpu64;
    result.check(full.medianWall < 16.7f, "frame", num(full.medianWall) + " ms with 128 bones and shadows");
    if (full.gpuMeasured && measured64 && gpu64 > 0.05f)
    {
        result.check(full.medianGpu < gpu64 * 2.f, "bones", num(full.medianGpu) + " ms against 64 bones " + num(gpu64));
    }
    else
    {
        result.check(true, "bones", "the GPU of 64 against 128 could not be compared on this backend");
    }
    return result;
}

CaseResult runT4(Session* session)
{
    CaseResult result;
    result.id = "T4";
    if (!needRenderer(session, result))
    {
        return result;
    }
    mh::Scene scene;
    SceneExit guard{&scene, &session->renderer()};
    mh::Node* mapNode = scene.createTilemapNode(&scene.root(), "map");
    mh::Tilemap* map = nullptr;
    for (const auto& object : mapNode->objects())
    {
        if (object)
        {
            map = object->asTilemap();
        }
    }
    map->setMapSize(64, 64);
    map->setTileSize(1.f);
    map->setCells(std::vector<int>(4096, 0));
    for (int i = 0; i < 50; ++i)
    {
        mh::Node* node = scene.createSpriteNode(&scene.root(), "fx");
        node->setPosition({static_cast<float>(i % 10) * 2.f, static_cast<float>(i / 10) * 2.f, 0.1f});
        for (const auto& object : node->objects())
        {
            if (object)
            {
                if (mh::Sprite* sprite = object->asSprite())
                {
                    sprite->setSize(0.8f);
                    sprite->setFx(0, mh::SpriteFx::Glow, 0.5f, 1.f);
                }
            }
        }
    }
    mh::Node* cam = scene.createCameraNode(&scene.root(), "Cam");
    cam->setPosition({32.f, 32.f, 30.f});
    for (const auto& object : cam->objects())
    {
        if (!object)
        {
            continue;
        }
        if (mh::Camera* camera = object->asCamera())
        {
            camera->setOrthographic(true);
            camera->setOrthoSize(40.f);
            camera->setNearPlane(0.1f);
            camera->setFarPlane(100.f);
            scene.setMainCamera(camera);
        }
    }
    addSun(scene, false);
    const TimedRun run = session->measure(scene, {});
    takeRun(result, run);
    const bool oneMap = run.medianDraws < 200 && run.frames.back().triangles >= 8192;
    result.check(oneMap, "tilemap", "draws " + std::to_string(run.medianDraws) + ", triangles " + std::to_string(run.frames.back().triangles));
    gpuOk(result, *session, run, 3.f, "gpu 2d");
    return result;
}

CaseResult runT5(Session* session)
{
    CaseResult result;
    result.id = "T5";
    if (!needRenderer(session, result))
    {
        return result;
    }
    mh::Scene scene;
    SceneExit guard{&scene, &session->renderer()};
    addCamera(scene, {0.f, 0.f, 4.f}, 60.f, 20.f);
    addSun(scene, false);

    mh::ui::Font font;
    const std::filesystem::path face = session->executableDir() / "ui" / "fonts" / "DejaVuSans.ttf";
    const bool loaded = font.loadFace(session->renderer(), face.string(), 18);
    result.check(loaded, "font", face.string());
    if (!loaded)
    {
        return result;
    }

    mh::ui::Canvas& canvas = scene.uiCanvas();
    canvas.setScreen(1920, 1080);
    std::vector<std::unique_ptr<mh::ui::Widget>> widgets;
    std::vector<std::unique_ptr<mh::ui::Label>> labels;
    widgets.reserve(180);
    for (int i = 0; i < 180; ++i)
    {
        widgets.push_back(std::make_unique<SolidWidget>());
        widgets.back()->setPosition(static_cast<float>(i % 20) * 40.f, static_cast<float>(i / 20) * 24.f);
        widgets.back()->setSize(32.f, 16.f);
        canvas.panel().add(widgets.back().get());
    }
    for (int i = 0; i < 20; ++i)
    {
        labels.push_back(std::make_unique<mh::ui::Label>());
        labels.back()->setFont(&font);
        labels.back()->setText("The bench measures text " + std::to_string(i));
        labels.back()->setFontSize(18.f);
        labels.back()->setPosition(20.f, 400.f + static_cast<float>(i) * 12.f);
        labels.back()->setSize(400.f, 20.f);
        canvas.panel().add(labels.back().get());
    }

    MeasureOptions options;
    options.canvas = &canvas;
    const TimedRun run = session->measure(scene, options);
    takeRun(result, run);
    result.check(run.medianUpdate < 1.f, "ui", num(run.medianUpdate) + " ms of update, bar 1");
    return result;
}

CaseResult runT6(Session* session)
{
    CaseResult result;
    result.id = "T6";
    if (!needRenderer(session, result))
    {
        return result;
    }

    auto fill = [](mh::Scene& scene, bool collide, int emitters) {
        int cap = 0;
        for (int i = 0; i < emitters; ++i)
        {
            mh::Node* node = scene.createParticleNode(&scene.root(), "p");
            node->setPosition({static_cast<float>(i) * 0.4f, 2.f, 0.f});
            for (const auto& object : node->objects())
            {
                if (!object)
                {
                    continue;
                }
                if (mh::ParticleEmitter* emitter = object->asParticleEmitter())
                {
                    emitter->setMaxParticles(10000);
                    cap = emitter->maxParticles();
                    emitter->setRate(0.f);
                    emitter->setLifetime(30.f);
                    emitter->setSize(0.15f);
                    emitter->setCollide(collide);
                    emitter->setPlaying(true);
                    emitter->emitBurst(cap);
                }
            }
        }
        return cap;
    };

    mh::Scene calm;
    SceneExit calmGuard{&calm, &session->renderer()};
    const int cap = fill(calm, false, 10);
    addCamera(calm, {2.f, 1.f, 8.f}, 60.f, 40.f);
    addSun(calm, false);
    const TimedRun gpu = session->measure(calm, {});
    takeRun(result, gpu);
    result.extra["maxParticles"] = cap;
    result.check(true, "cap", "setMaxParticles stays at " + std::to_string(cap) + ". There are 10 emitters.");
    gpuOk(result, *session, gpu, 4.f, "gpu");

    mh::Scene hitting;
    SceneExit hitGuard{&hitting, &session->renderer()};
    mh::Node* floorNode = hitting.createEmptyNode(&hitting.root(), "floor");
    floorNode->setPosition({0.f, -0.2f, 0.f});
    mh::Collider* floor = hitting.addCollider(floorNode);
    floor->setHalfExtents({20.f, 0.2f, 20.f});
    fill(hitting, true, 5);
    fill(hitting, false, 5);
    addCamera(hitting, {2.f, 1.f, 8.f}, 60.f, 40.f);
    std::vector<float> samples;
    samples.reserve(300);
    for (int i = 0; i < 60; ++i)
    {
        hitting.update(1.f / 60.f);
    }
    for (int i = 0; i < 300; ++i)
    {
        const double start = seconds();
        hitting.update(1.f / 60.f);
        samples.push_back(static_cast<float>((seconds() - start) * 1000.0));
    }
    const float collision = medianOf(samples);
    result.extra["collisionUpdateMs"] = collision;
    result.check(collision < 2.f, "collision", num(collision) + " ms of update with half in collide, bar 2");
    return result;
}

CaseResult runT8(Session* session)
{
    CaseResult result;
    result.id = "T8";
    if (!needRenderer(session, result))
    {
        return result;
    }
    const std::filesystem::path content = std::filesystem::path(MH_SOURCE_DIR) / "Content";
    mh::setContentDir(content);
    mh::Scene warm;
    SceneExit warmGuard{&warm, &session->renderer()};
    addCamera(warm, {0.f, 0.f, 4.f}, 60.f, 20.f);
    addSun(warm, false);
    const FrameSample cold = session->frame(warm, 1.f / 60.f, true, nullptr);
    result.extra["coldShaderMs"] = cold.wallMs;
    result.check(true, "cold", num(cold.wallMs) + " ms for the first frame, report only");

    mh::BehaviourSystem behaviours;
    const std::filesystem::path scenePath = content / "scene.json";
    mh::Scene first;
    first.setBehaviourSystem(&behaviours);
    SceneExit firstGuard{&first, &session->renderer()};
    if (!first.load(scenePath, session->renderer(), 16.f / 9.f))
    {
        result.check(false, "load", scenePath.string());
        mh::clearContentDirOverride();
        return result;
    }
    first.destroyGpu(session->renderer());
    firstGuard.scene = nullptr;

    mh::Scene second;
    second.setBehaviourSystem(&behaviours);
    SceneExit secondGuard{&second, &session->renderer()};
    const double start = seconds();
    const bool loaded = second.load(scenePath, session->renderer(), 16.f / 9.f);
    const float ms = static_cast<float>((seconds() - start) * 1000.0);
    result.medianWallMs = ms;
    result.extra["secondLoadMs"] = ms;
    result.check(loaded, "second load", loaded ? "ok" : "failed");
    result.check(ms < 100.f, "main thread", num(ms) + " ms until onStart, bar 100");
    mh::clearContentDirOverride();
    return result;
}

CaseResult runT9(Session* session)
{
    CaseResult result;
    result.id = "T9";
    if (!needRenderer(session, result))
    {
        return result;
    }
    mh::Scene scene;
    SceneExit guard{&scene, &session->renderer()};
    mh::Material material;
    prepareLit(material);
    std::vector<std::unique_ptr<mh::Mesh>> owned;
    std::vector<mh::Mesh*> view;
    owned.reserve(1000);
    for (int i = 0; i < 1000; ++i)
    {
        owned.push_back(makeBox(static_cast<float>(i) * 0.01f));
        view.push_back(owned.back().get());
    }
    scatter(scene, view, material, 1.6f);
    lookAtGrid(scene, 1000, 1.6f);
    addSun(scene, false);
    const TimedRun run = session->measure(scene, {});
    takeRun(result, run);
    result.check(run.medianWall < 16.7f, "frame", num(run.medianWall) + " ms, 1000 different meshes");
    return result;
}

CaseResult runT10(Session* session)
{
    CaseResult result;
    result.id = "T10";
    if (!needRenderer(session, result))
    {
        return result;
    }
    mh::Scene scene;
    SceneExit guard{&scene, &session->renderer()};
    mh::Material material;
    prepareLit(material);
    auto shared = makeBox(0.f);
    std::vector<mh::Mesh*> view(10000, shared.get());
    scatter(scene, view, material, 1.4f);
    lookAtGrid(scene, 10000, 1.4f);
    addSun(scene, false);
    const TimedRun run = session->measure(scene, {});
    takeRun(result, run);
    result.check(true, "report", num(run.medianWall) + " ms, p99 " + num(run.p99Wall) + ". Does not fail.");
    return result;
}

CaseResult runT31(Session* session)
{
    CaseResult result;
    result.id = "T31";
    if (!needRenderer(session, result))
    {
        return result;
    }
    constexpr int kCopies = 10000;
    constexpr float kSpacing = 1.4f;
    mh::Scene scene;
    SceneExit guard{&scene, &session->renderer()};
    mh::Material material;
    prepareLit(material);
    auto box = makeBox(0.f);
    // Where scatter puts the nodes of T10.
    auto copies = std::make_unique<mh::MeshInstances>();
    std::vector<mh::MeshInstance> list(static_cast<std::size_t>(kCopies));
    const int cols = static_cast<int>(std::ceil(std::sqrt(static_cast<float>(kCopies))));
    for (int i = 0; i < kCopies; ++i)
    {
        list[static_cast<std::size_t>(i)].position = {
            (static_cast<float>(i % cols) - cols * 0.5f) * kSpacing,
            (static_cast<float>(i / cols) - cols * 0.5f) * kSpacing,
            0.f};
    }
    copies->setInstances(std::move(list));
    lookAtGrid(scene, kCopies, kSpacing);
    addSun(scene, false);
    const mh::MeshInstancesPart part{&material, 0, box->indexCount()};
    MeasureOptions options;
    options.onDraw = [&]() {
        copies->submit(session->renderer(), *box, &part, 1, mh::Matrix4::identity(), 1);
    };
    const TimedRun run = session->measure(scene, options);
    // The worst frame it has: the node moved, so every copy is placed and written again.
    // A camera that moves costs the writing alone.
    std::uint64_t revision = 1;
    options.onDraw = [&]() {
        copies->submit(session->renderer(), *box, &part, 1, mh::Matrix4::identity(), ++revision);
    };
    const TimedRun moving = session->measure(scene, options);
    // Before the renderer: its records live there.
    copies.reset();
    takeRun(result, run);
    const bool instanced = session->renderer().compute() != nullptr;
    result.extra["instanced"] = instanced;
    result.check(
        run.medianWall < 16.7f,
        "frame",
        num(run.medianWall) + " ms, bar 16.7. p99 " + num(run.p99Wall) + (instanced ? ". Instanced." : ". No compute: copy by copy."));
    result.check(
        moving.medianWall < 16.7f,
        "moved",
        num(moving.medianWall) + " ms with the node moving every frame, bar 16.7. p99 " + num(moving.p99Wall));
    return result;
}

CaseResult runT12(Session* session)
{
    CaseResult result;
    result.id = "T12";
    if (!needRenderer(session, result))
    {
        return result;
    }
    const std::filesystem::path dir = std::filesystem::temp_directory_path() / "mh-bench" / "t12";
    std::error_code ec;
    std::filesystem::remove_all(dir, ec);
    std::filesystem::create_directories(dir, ec);
    const Rig rig = makeCharacterRig(70, 35, 48, dir);
    const int triangles = static_cast<int>(rig.mesh->indexCount() / 3u);
    mh::Scene scene;
    SceneExit guard{&scene, &session->renderer()};
    mh::Material material;
    prepareLit(material);
    placeCharacters(scene, rig.mesh.get(), material, rig.clipFile, 1500, 2.4f, 2.8f);
    addCamera(scene, {0.f, 0.f, 160.f}, 60.f, 500.f);
    addSun(scene, false);
    const TimedRun run = session->measure(scene, {});
    takeRun(result, run);
    result.extra["trianglesEach"] = triangles;
    result.extra["trianglesFrame"] = triangles * 1500;
    const bool posed = run.maxOverflow == 0 && run.medianOpaque >= 1500;
    result.check(posed, "poses", "opaque draws " + std::to_string(run.medianOpaque) + ", overflow " + std::to_string(run.maxOverflow));
    result.check(
        run.medianWall < 16.7f,
        "frame",
        num(run.medianWall) + " ms without shadows, bar 16.7. p99 " + num(run.p99Wall));
    if (run.medianUpdate > 6.f)
    {
        result.check(true, "animators", num(run.medianUpdate) + " ms. Over 6. Still to decide whether to split them across threads.");
    }
    else
    {
        result.check(true, "animators", num(run.medianUpdate) + " ms of update, under 6");
    }
    return result;
}

CaseResult runT18(Session* session)
{
    CaseResult result;
    result.id = "T18";
    if (!needRenderer(session, result))
    {
        return result;
    }
    mh::Scene scene;
    SceneExit guard{&scene, &session->renderer()};
    mh::Material material;
    prepareLit(material);
    auto box = makeBox(0.f);

    // A 40 x 40 m floor and a few props, a 16 x 16 m fog box in front of a low camera so the
    // fog covers most of the screen, the sun with shadows and four point lights.
    mh::Node* floorNode = scene.createEmptyNode(&scene.root(), "floor");
    {
        auto object = std::make_unique<mh::GameObject>();
        object->setMesh(box.get());
        object->addMaterial(&material);
        floorNode->attach(std::move(object));
    }
    floorNode->setScale({40.f, 1.f, 40.f});
    floorNode->setPosition({0.f, -0.5f, 0.f});
    mh::Collider* floor = scene.addCollider(floorNode);
    floor->setHalfExtents({20.f, 0.5f, 20.f});
    floor->setMotionType(mh::MotionType::Static);
    for (int i = 0; i < 6; ++i)
    {
        addMesh(scene, box.get(), material, {static_cast<float>(i % 3) * 4.f - 4.f, 0.5f, static_cast<float>(i / 3) * -5.f});
    }
    mh::Node* fogNode = scene.createReactiveFogNode(&scene.root(), "fog");
    fogNode->setPosition({0.f, 0.5f, -2.f});
    if (mh::ReactiveFog* fog = fogNode->objects()[0]->asReactiveFog())
    {
        fog->setExtents({8.f, 1.5f, 8.f});
        fog->setFogHeight(0.6f);
    }
    addSun(scene, true);
    for (int i = 0; i < 4; ++i)
    {
        mh::Node* node = scene.createLightNode(&scene.root(), "lamp");
        node->setPosition({static_cast<float>(i) * 4.f - 6.f, 1.5f, -3.f});
        for (const auto& object : node->objects())
        {
            if (mh::Light* light = object ? object->asLight() : nullptr)
            {
                light->setType(mh::LightType::Point);
                light->setCastShadows(false);
                light->setRange(5.f);
                light->setIntensity(2.f);
            }
        }
    }
    if (mh::Camera* camera = addCamera(scene, {0.f, 2.2f, 7.f}, 60.f, 80.f))
    {
        camera->node()->setEulerDegrees({-18.f, 0.f, 0.f});
    }

    // Rendering only: the scene is not updated (the simulation is T17). The fog still draws:
    // it builds its grid and finds the ground when first drawn.
    MeasureOptions drawOnly;
    drawOnly.updateScene = false;
    const TimedRun withFog = session->measure(scene, drawOnly);
    fogNode->setActive(false);
    const TimedRun without = session->measure(scene, drawOnly);
    fogNode->setActive(true);
    takeRun(result, withFog);
    const float wallCost = withFog.medianWall - without.medianWall;
    const float gpuCost = withFog.medianGpu - without.medianGpu;
    result.extra["fogWallMs"] = wallCost;
    result.extra["fogGpuMs"] = gpuCost;
    std::string detail = "frame " + num(withFog.medianWall) + " ms with fog, " + num(without.medianWall) +
                         " without it: " + num(wallCost) + " ms";
    if (withFog.gpuMeasured && without.gpuMeasured)
    {
        detail += ", GPU " + num(gpuCost) + " ms";
    }
    result.check(wallCost < 1.f, "fog", detail + ", bar 1 ms");
    return result;
}

CaseResult runT21(Session* session)
{
    CaseResult result;
    result.id = "T21";
    if (!needRenderer(session, result))
    {
        return result;
    }
    mh::RenderSystem& renderer = session->renderer();
    if (session->type() != mh::RendererType::OpenGL && session->type() != mh::RendererType::Vulkan)
    {
        result.check(true, "zones", "this backend has no style shaders: test skipped");
        return result;
    }

    // A quad facing the camera, lit only by point lights.
    auto quad = std::make_unique<mh::Mesh>();
    {
        std::vector<mh::Vertex> vertices(4);
        const float corner[4][2] = {{-1.f, -1.f}, {1.f, -1.f}, {1.f, 1.f}, {-1.f, 1.f}};
        for (int i = 0; i < 4; ++i)
        {
            mh::Vertex& vertex = vertices[static_cast<std::size_t>(i)];
            vertex.position = {corner[i][0], corner[i][1], 0.f};
            vertex.texCoord = {corner[i][0] * 0.5f + 0.5f, corner[i][1] * 0.5f + 0.5f};
            vertex.normal = {0.f, 0.f, 1.f};
            vertex.tangent = {1.f, 0.f, 0.f};
        }
        quad->setVertices(std::move(vertices));
        quad->setIndices({0, 1, 2, 0, 2, 3});
        quad->addSubMesh({"", 0, quad->indexCount()});
    }
    auto addLamp = [](mh::Scene& scene, const mh::vector3& position, float range, float intensity) {
        mh::Node* node = scene.createLightNode(&scene.root(), "lamp");
        node->setPosition(position);
        for (const auto& object : node->objects())
        {
            if (mh::Light* light = object ? object->asLight() : nullptr)
            {
                light->setType(mh::LightType::Point);
                light->setCastShadows(false);
                light->setRange(range);
                light->setIntensity(intensity);
            }
        }
    };

    struct StyleCase
    {
        mh::VisualStyleId style;
        const char* name;
    };
    const StyleCase styles[] = {
        {mh::VisualStyleId::WatercolorComic, "watercolor"},
        {mh::VisualStyleId::Default, "default"},
    };
    for (const StyleCase& entry : styles)
    {
        int brightness[2] = {0, 0};
        bool captured = true;
        std::size_t lightTotal = 0;
        for (int pass = 0; pass < 2; ++pass)
        {
            mh::Scene scene;
            SceneExit guard{&scene, &renderer};
            scene.setVisualStyle(entry.style);
            mh::Material material;
            material.setShader(mh::visualStyleSurfaceShader(entry.style));
            material.setAlbedoColor({1.f, 1.f, 1.f});
            addMesh(scene, quad.get(), material, {0.f, 0.f, 0.f});
            addCamera(scene, {0.f, 0.f, 3.f}, 60.f, 50.f);
            // 39 small lamps close to the camera: they reach nothing and rank ahead of the last
            // lamp, which is the only one that lights the quad. It is light 40 of the frame.
            for (int i = 0; i < 39; ++i)
            {
                addLamp(
                    scene,
                    {static_cast<float>(i % 13) * 0.1f - 0.6f, static_cast<float>(i / 13) * 0.3f - 0.3f, 2.2f},
                    0.25f,
                    1.f);
            }
            if (pass == 1)
            {
                addLamp(scene, {0.5f, 0.7f, 0.5f}, 0.8f, 6.f);
            }
            std::vector<mh::LightData> lights;
            scene.appendLights(lights);
            lightTotal = lights.size();

            for (int i = 0; i < 4; ++i)
            {
                session->frame(scene, 1.f / 60.f, false, nullptr);
            }
            mh::Image shot;
            const bool asked = renderer.requestPresentedCapture();
            session->frame(scene, 1.f / 60.f, false, nullptr);
            if (!asked || !renderer.takePresentedCapture(shot) || shot.empty())
            {
                captured = false;
                continue;
            }
            // The lamp sits over the upper right of the quad and reaches only that part, so a
            // tile grid turned upside down would leave it dark. The capture row order is not
            // assumed: the brighter of the two mirrored rows is the lit one.
            const int x = std::min(shot.width - 1, static_cast<int>(0.58f * static_cast<float>(shot.width)));
            for (const float v : {0.30f, 0.70f})
            {
                const int y = std::min(shot.height - 1, static_cast<int>(v * static_cast<float>(shot.height)));
                const std::uint8_t* pixel = &shot.pixels[static_cast<std::size_t>((y * shot.width + x) * 4)];
                brightness[pass] = std::max(brightness[pass], int(pixel[0]) + int(pixel[1]) + int(pixel[2]));
            }
        }
        std::ostringstream detail;
        detail << lightTotal << " lights; brightness without light 40: " << brightness[0] << ", with it: " << brightness[1];
        result.check(captured && lightTotal == 40 && brightness[1] > brightness[0] + 30, entry.name, detail.str());
    }
    return result;
}

CaseResult runT22(Session* session)
{
    CaseResult result;
    result.id = "T22";
    if (!needRenderer(session, result))
    {
        return result;
    }
    // Content/LightTest.json of the repo: a hall with 508 lights and three cameras. The scene
    // names its assets from the repo root, so the case runs from there.
    std::filesystem::path root = session->executableDir();
    std::filesystem::path scenePath;
    for (int up = 0; up < 8 && scenePath.empty(); ++up)
    {
        std::error_code ec;
        if (std::filesystem::exists(root / "Content" / "LightTest.json", ec))
        {
            scenePath = root / "Content" / "LightTest.json";
            break;
        }
        root = root.parent_path();
    }
    if (scenePath.empty())
    {
        result.check(true, "scene", "Content/LightTest.json is missing: test skipped");
        return result;
    }
    std::error_code ec;
    const std::filesystem::path before = std::filesystem::current_path(ec);
    std::filesystem::current_path(root, ec);

    mh::Scene scene;
    SceneExit guard{&scene, &session->renderer()};
    const bool ok = scene.load(scenePath, session->renderer(), 16.f / 9.f);
    result.check(ok, "load", scenePath.string());
    if (ok)
    {
        std::vector<mh::LightData> lights;
        scene.appendLights(lights);
        result.check(!lights.empty(), "lights", std::to_string(lights.size()) + " in the scene");
        const std::vector<mh::Camera*> cameras = scene.cameras();
        float worst = 0.f;
        for (std::size_t active = 0; active < cameras.size(); ++active)
        {
            for (std::size_t i = 0; i < cameras.size(); ++i)
            {
                cameras[i]->setEnabled(i == active);
            }
            MeasureOptions options;
            options.updateScene = false;
            const TimedRun run = session->measure(scene, options);
            worst = std::max(worst, run.medianWall);
            const std::string name = "camera " + std::to_string(active);
            const mh::FrameStats& stats = session->renderer().lastFrameStats();
            result.check(
                run.medianWall < 16.7f,
                name.c_str(),
                num(run.medianWall) + " ms, GPU " + num(run.medianGpu) + " ms, submit " + num(run.medianRecord) +
                    " ms, p99 " + num(run.p99Wall) + ". GPU lights " + num(stats.gpuLightMs) + ", geometry " +
                    num(stats.gpuGeometryMs) + ", shadows " + num(stats.gpuShadowMs) + ", post " + num(stats.gpuPostMs));
            result.extra[name + " wallMs"] = run.medianWall;
            result.extra[name + " gpuMs"] = run.medianGpu;
            // MH_BENCH_DUMP names a folder: each camera leaves its frame there as raw RGBA.
            if (const char* dump = std::getenv("MH_BENCH_DUMP"))
            {
                mh::Image shot;
                const bool asked = session->renderer().requestPresentedCapture();
                session->frame(scene, 1.f / 60.f, false, nullptr);
                if (asked && session->renderer().takePresentedCapture(shot) && !shot.empty())
                {
                    const std::filesystem::path file = std::filesystem::path(dump) /
                        (std::string(session->rendererName()) + "-cam" + std::to_string(active) + "-" +
                         std::to_string(shot.width) + "x" + std::to_string(shot.height) + ".rgba");
                    if (std::FILE* out = std::fopen(file.string().c_str(), "wb"))
                    {
                        std::fwrite(shot.pixels.data(), 1, shot.pixels.size(), out);
                        std::fclose(out);
                    }
                }
            }
        }
        result.medianWallMs = worst;
    }
    std::filesystem::current_path(before, ec);
    return result;
}

// The compute layer of a backend (GpuCompute.h), end to end: buffers written from the CPU,
// a program that changes them every frame, a mesh drawn once for each record the program
// wrote, and bytes that come back. The same case has to pass on every backend that says it
// can compute.
CaseResult runT23(Session* session)
{
    CaseResult result;
    result.id = "T23";
    if (!needRenderer(session, result))
    {
        return result;
    }
    mh::RenderSystem& renderer = session->renderer();
    mh::GpuCompute* compute = renderer.compute();
    if (!compute)
    {
        result.check(true, "compute", "this backend does not compute on the GPU: nothing to measure");
        return result;
    }
    constexpr std::uint32_t kSide = 224;
    constexpr std::uint32_t kCount = kSide * kSide; // 50 176
    constexpr float kSpacing = 0.4f;
    constexpr float kGravity = -9.8f;
    constexpr float kFloor = 0.f;
    constexpr float kBounce = 0.5f;
    constexpr float kSize = 0.25f;
    constexpr float kDt = 1.f / 60.f;

    mh::Scene scene;
    SceneExit guard{&scene, &renderer};
    mh::Material material;
    prepareLit(material);
    auto box = makeBox(0.f);
    lookAtGrid(scene, kCount, kSpacing);
    addSun(scene, false);

    struct Point
    {
        float position[4];
        float velocity[4];
    };
    std::vector<Point> points(kCount);
    const float half = static_cast<float>(kSide) * kSpacing * 0.5f;
    for (std::uint32_t i = 0; i < kCount; ++i)
    {
        const std::uint32_t column = i % kSide;
        const std::uint32_t row = i / kSide;
        points[i] = {};
        points[i].position[0] = static_cast<float>(column) * kSpacing - half;
        // A wave of heights, so they do not land all at once.
        points[i].position[1] = 4.f + 3.f * std::sin(static_cast<float>(column) * 0.11f) *
                                          std::cos(static_cast<float>(row) * 0.07f);
        points[i].position[2] = static_cast<float>(row) * kSpacing - half;
    }
    const std::uint32_t pointBuffer = compute->createBuffer(points.size() * sizeof(Point));
    const std::uint32_t instanceBuffer = compute->createBuffer((kCount + 1) * sizeof(mh::InstanceMatrices));
    const std::uint32_t counterBuffer = compute->createBuffer(16);
    // The same draw with its count read by the GPU from a buffer, every other frame.
    const std::uint32_t indirectBuffer = compute->createBuffer(20);
    const std::uint32_t indirectWords[5] = {box->indexCount(), kCount, 0, 0, renderer.indirectFirstInstance()};
    if (indirectBuffer != 0)
    {
        compute->writeBuffer(indirectBuffer, 0, indirectWords, sizeof(indirectWords));
    }
    const std::uint32_t program = compute->program("compute_test");
    result.check(
        pointBuffer != 0 && instanceBuffer != 0 && counterBuffer != 0 && program != 0,
        "resources",
        "three buffers and the compute_test program");
    if (pointBuffer == 0 || instanceBuffer == 0 || counterBuffer == 0 || program == 0)
    {
        return result;
    }
    compute->writeBuffer(pointBuffer, 0, points.data(), points.size() * sizeof(Point));

    // The same steps on the CPU, for point 0: what the GPU has to agree with.
    float expectedY = points[0].position[1];
    float expectedVelocity = 0.f;
    std::uint32_t steps = 0;
    struct Asked
    {
        std::uint32_t pointTicket = 0;
        std::uint32_t counterTicket = 0;
        float expectedY = 0.f;
        std::uint32_t step = 0;
    };
    std::vector<Asked> asked;
    int arrived = 0;
    float worstError = 0.f;
    std::uint32_t lastResting = 0;
    std::uint32_t framesToArrive = 0;

    MeasureOptions options;
    options.warmup = 30;
    options.frames = 600;
    options.dt = kDt;
    options.onDraw = [&]() {
        struct Params
        {
            float viewProj[16];
            float step[4];
            float count[4];
        } params{};
        const mh::Matrix4 viewProj = renderer.instanceViewProjection();
        std::memcpy(params.viewProj, viewProj.m, sizeof(params.viewProj));
        params.step[0] = kDt;
        params.step[1] = kGravity;
        params.step[2] = kFloor;
        params.step[3] = kBounce;
        params.count[0] = static_cast<float>(kCount);
        params.count[1] = kSize;
        const std::uint32_t zero = 0;
        compute->writeBuffer(counterBuffer, 0, &zero, sizeof(zero));
        mh::ComputeDispatch dispatch;
        dispatch.program = program;
        dispatch.buffers[0] = pointBuffer;
        dispatch.buffers[1] = instanceBuffer;
        dispatch.buffers[2] = counterBuffer;
        dispatch.params = &params;
        dispatch.paramBytes = sizeof(params);
        dispatch.groupsX = (kCount + 63) / 64;
        compute->dispatch(dispatch);
        if (steps % 2 == 0)
        {
            mh::InstancedMeshDraw direct;
            direct.instances = instanceBuffer;
            direct.count = kCount;
            renderer.drawMeshInstances(*box, material, direct);
        }
        else
        {
            mh::InstancedMeshDraw counted;
            counted.instances = instanceBuffer;
            counted.count = kCount;
            counted.indirect = indirectBuffer;
            renderer.drawMeshInstances(*box, material, counted);
        }

        // compute_test.comp, by hand.
        expectedVelocity += kGravity * kDt;
        expectedY += expectedVelocity * kDt;
        if (expectedY < kFloor)
        {
            expectedY = kFloor;
            expectedVelocity = -expectedVelocity * kBounce;
            if (std::fabs(expectedVelocity) < 0.5f)
            {
                expectedVelocity = 0.f;
            }
        }
        ++steps;
        if (steps % 20 == 0)
        {
            Asked request;
            request.pointTicket = compute->requestReadback(pointBuffer, 0, sizeof(Point));
            request.counterTicket = compute->requestReadback(counterBuffer, 0, 4);
            request.expectedY = expectedY;
            request.step = steps;
            asked.push_back(request);
        }
        for (Asked& request : asked)
        {
            Point point;
            if (request.pointTicket != 0 && compute->takeReadback(request.pointTicket, &point, sizeof(point)))
            {
                worstError = std::max(worstError, std::fabs(point.position[1] - request.expectedY));
                framesToArrive = std::max(framesToArrive, steps - request.step);
                request.pointTicket = 0;
                ++arrived;
            }
            std::uint32_t resting = 0;
            if (request.counterTicket != 0 && compute->takeReadback(request.counterTicket, &resting, sizeof(resting)))
            {
                lastResting = resting;
                request.counterTicket = 0;
            }
        }
    };
    const TimedRun run = session->measure(scene, options);
    takeRun(result, run);

    result.check(arrived >= 20, "readback", std::to_string(arrived) + " readbacks arrived, the slowest " +
                                               std::to_string(framesToArrive) + " frames after asking for it");
    result.check(
        arrived > 0 && worstError < 0.01f,
        "simulation",
        "point 0 matches the same calculation on the CPU, largest error " + num(worstError) + " m");
    // Ten seconds of falling from 7 m at most: every point has come to rest.
    result.check(
        lastResting == kCount,
        "counter",
        std::to_string(lastResting) + " of " + std::to_string(kCount) + " points at rest (atomic sum)");
    // WebGPU keeps no count of what it draws: there the picture below is the check.
    const mh::FrameStats stats = renderer.lastFrameStats();
    if (session->type() != mh::RendererType::WebGPU)
    {
        result.check(
            stats.triangles >= kCount * 12u,
            "draw",
            std::to_string(stats.triangles) + " triangles in " + std::to_string(stats.drawsOpaque) + " opaque draws");
    }
    result.check(
        run.medianWall < 16.7f,
        "frame",
        num(run.medianWall) + " ms, GPU " + num(run.medianGpu) + " ms, submit " + num(run.medianRecord) + " ms, p99 " +
            num(run.p99Wall));
    result.extra["gpuMs"] = run.medianGpu;

    {
        const char* dump = std::getenv("MH_BENCH_DUMP");
        // Dropped again from the start, and caught in the air.
        compute->writeBuffer(pointBuffer, 0, points.data(), points.size() * sizeof(Point));
        session->onDraw = options.onDraw;
        for (int i = 0; i < 45; ++i)
        {
            session->frame(scene, kDt, false, nullptr);
        }
        mh::Image shot;
        const bool wanted = renderer.requestPresentedCapture();
        session->frame(scene, kDt, false, nullptr);
        session->onDraw = nullptr;
        const bool taken = wanted && renderer.takePresentedCapture(shot) && !shot.empty();
        // The boxes are the only thing in the scene: every pixel that is not the corner's.
        std::size_t covered = 0;
        if (taken)
        {
            const std::uint8_t* corner = shot.pixels.data();
            for (std::size_t at = 0; at + 4 <= shot.pixels.size(); at += 4)
            {
                const std::uint8_t* pixel = shot.pixels.data() + at;
                if (std::abs(pixel[0] - corner[0]) + std::abs(pixel[1] - corner[1]) + std::abs(pixel[2] - corner[2]) > 24)
                {
                    ++covered;
                }
            }
        }
        result.check(
            taken && covered > 20000,
            "image",
            taken ? std::to_string(covered) + " pixels covered by the boxes in the air" : std::string("no capture"));
        if (taken && dump)
        {
            const std::filesystem::path file = std::filesystem::path(dump) /
                (std::string(session->rendererName()) + "-t23-" + std::to_string(shot.width) + "x" +
                 std::to_string(shot.height) + ".rgba");
            if (std::FILE* out = std::fopen(file.string().c_str(), "wb"))
            {
                std::fwrite(shot.pixels.data(), 1, shot.pixels.size(), out);
                std::fclose(out);
            }
        }
    }
    compute->destroyBuffer(pointBuffer);
    compute->destroyBuffer(instanceBuffer);
    compute->destroyBuffer(counterBuffer);
    compute->destroyBuffer(indirectBuffer);
    return result;
}

CaseResult runT24(Session* session)
{
    CaseResult result;
    result.id = "T24";
    if (!needRenderer(session, result))
    {
        return result;
    }
    mh::RenderSystem& renderer = session->renderer();
    if (!renderer.compute())
    {
        result.check(true, "compute", "this backend does not compute on the GPU: nothing to measure");
        return result;
    }
    constexpr int kCount = 50000;
    constexpr float kDt = 1.f / 60.f;
    constexpr float kWallX = 20.f;
    constexpr float kWallHeight = 4.f;
    constexpr float kWallHalfThick = 0.5f;
    int seconds = 60;
    if (const char* asked = std::getenv("MH_BENCH_SWARM_SECONDS"))
    {
        seconds = std::max(1, std::atoi(asked));
    }

    mh::Scene scene;
    SceneExit guard{&scene, &renderer};
    scene.setPhysicsEnabled(true);
    mh::Material material;
    prepareLit(material);
    mh::Material wallMaterial;
    prepareLit(wallMaterial);
    wallMaterial.setAlbedoColor({0.55f, 0.35f, 0.25f});
    mh::Material groundMaterial;
    prepareLit(groundMaterial);
    groundMaterial.setAlbedoColor({0.25f, 0.3f, 0.25f});
    auto box = makeBox(0.f);
    addSun(scene, false);
    // From the side of the wall and above: the crowd comes from the left.
    mh::vector3 eye{kWallX - 5.f, 26.f, 150.f};
    mh::vector3 pitchYaw{-12.f, 0.f, 0.f};
    if (const char* view = std::getenv("MH_BENCH_SWARM_VIEW"))
    {
        float values[5] = {eye.x, eye.y, eye.z, pitchYaw.x, pitchYaw.y};
        std::sscanf(view, "%f,%f,%f,%f,%f", &values[0], &values[1], &values[2], &values[3], &values[4]);
        eye = {values[0], values[1], values[2]};
        pitchYaw = {values[3], values[4], 0.f};
    }
    if (mh::Camera* camera = addCamera(scene, eye, 60.f, 600.f))
    {
        camera->node()->setEulerDegrees(pitchYaw);
    }

    // The ground, its top at 0, and a wall across the whole map: there is no way round.
    mh::Node* groundNode = scene.createEmptyNode(&scene.root(), "ground");
    groundNode->setPosition({0.f, -0.5f, 0.f});
    mh::Collider* ground = scene.addCollider(groundNode);
    ground->setShape(mh::ColliderShape::Box);
    ground->setHalfExtents({140.f, 0.5f, 110.f});
    mh::Node* wallNode = scene.createEmptyNode(&scene.root(), "wall");
    wallNode->setPosition({kWallX, kWallHeight * 0.5f, 0.f});
    mh::Collider* wall = scene.addCollider(wallNode);
    wall->setShape(mh::ColliderShape::Box);
    wall->setHalfExtents({kWallHalfThick, kWallHeight * 0.5f, 110.f});

    // Something that moves, standing in the way: the agents go round it.
    constexpr float kMoverX = -5.f;
    constexpr float kMoverRadius = 3.f;
    mh::Node* moverNode = scene.createEmptyNode(&scene.root(), "mover");
    moverNode->setPosition({kMoverX, 2.f, 0.f});
    mh::Collider* mover = scene.addCollider(moverNode);
    mover->setHeight(12.f);
    mover->setRadius(kMoverRadius);
    mover->setShape(mh::ColliderShape::Capsule);
    mover->setMotionType(mh::MotionType::Kinematic);

    mh::Node* swarmNode = scene.createSwarmNode(&scene.root(), "swarm");
    swarmNode->setPosition({0.f, 8.f, 0.f});
    mh::Swarm* swarm = nullptr;
    for (const auto& object : swarmNode->objects())
    {
        if (object && object->asSwarm())
        {
            swarm = object->asSwarm();
        }
    }
    if (!swarm)
    {
        result.check(false, "swarm", "could not create the node");
        return result;
    }
    swarm->setExtents({128.f, 10.f, 100.f});
    swarm->setCapacity(kCount);
    swarm->setGoal({100.f, 0.f, 0.f});
    mh::SwarmSpawn batch;
    batch.center = {-73.f, 0.f, 0.f};
    batch.halfSize = {53.f, 0.f, 98.f};
    batch.count = kCount;
    swarm->setInitialSpawns({batch});

    const mh::Matrix4 groundWorld = mh::Matrix4::translation({0.f, -0.5f, 0.f}) * mh::Matrix4::scale({280.f, 1.f, 220.f});
    const mh::Matrix4 wallWorld = mh::Matrix4::translation({kWallX, kWallHeight * 0.5f, 0.f}) *
                                  mh::Matrix4::scale({kWallHalfThick * 2.f, kWallHeight, 220.f});
    MeasureOptions options;
    options.warmup = 120;
    options.frames = 300;
    options.dt = kDt;
    options.onDraw = [&]() {
        renderer.drawMesh(*box, groundMaterial, groundWorld, 0, box->indexCount());
        renderer.drawMesh(*box, wallMaterial, wallWorld, 0, box->indexCount());
    };
    const TimedRun run = session->measure(scene, options);
    takeRun(result, run);

    // The rest of the time, then the agents as they are.
    session->onDraw = options.onDraw;
    const int frames = seconds * 60 - options.warmup - options.frames;
    for (int i = 0; i < frames; ++i)
    {
        session->frame(scene, kDt, true, nullptr);
    }
    std::vector<mh::SwarmAgent> agents;
    bool arrived = false;
    swarm->requestAgents();
    for (int i = 0; i < 200 && !arrived; ++i)
    {
        session->frame(scene, kDt, true, nullptr);
        arrived = swarm->takeAgents(agents);
    }
    result.check(arrived, "readback", arrived ? "the agents came back from the GPU" : "the agents did not come back");
    if (arrived)
    {
        int alive = 0;
        int broken = 0;
        int under = 0;
        int outside = 0;
        int crossed = 0;
        int onWall = 0;
        int inMover = 0;
        float highest = 0.f;
        for (const mh::SwarmAgent& agent : agents)
        {
            if (agent.alive < 0.5f)
            {
                continue;
            }
            ++alive;
            const mh::vector3& p = agent.position;
            if (!(p.x == p.x) || !(p.y == p.y) || !(p.z == p.z))
            {
                ++broken;
                continue;
            }
            if (std::fabs(p.x) > 128.f || std::fabs(p.z) > 100.f || p.y > 18.01f)
            {
                ++outside;
            }
            // The wall is ground too: its cells stand 4 m tall.
            if (p.y - agent.radius < swarm->groundHeight(p.x, p.z) - 0.05f)
            {
                ++under;
            }
            if (p.x > kWallX + kWallHalfThick + 0.5f)
            {
                ++crossed;
            }
            else if (p.x > kWallX - kWallHalfThick - 0.5f)
            {
                ++onWall;
            }
            highest = std::max(highest, p.y - agent.radius);
            const float fromMover = std::sqrt((p.x - kMoverX) * (p.x - kMoverX) + p.z * p.z);
            if (p.y < 5.f && fromMover < kMoverRadius + agent.radius - 0.1f)
            {
                ++inMover;
            }
        }
        result.check(alive == kCount, "alive", std::to_string(alive) + " of " + std::to_string(kCount));
        result.check(
            broken == 0 && outside == 0 && under == 0,
            "solids",
            std::to_string(broken) + " broken, " + std::to_string(outside) + " outside the box, " + std::to_string(under) +
                " under the floor or inside the wall");
        result.check(
            swarm->moverCount() == 1 && inMover == 0,
            "mover",
            std::to_string(inMover) + " agents inside the 3 m capsule that crosses them (" +
                std::to_string(swarm->moverCount()) + " mover seen)");
        result.check(
            crossed >= kCount / 20,
            "wall",
            std::to_string(crossed) + " crossed the wall of " + num(kWallHeight) + " m in " + std::to_string(seconds) +
                " s, " + std::to_string(onWall) + " are on top of it, highest feet at " + num(highest) + " m");
    }
    result.check(
        run.medianWall < 16.7f,
        "frame",
        num(run.medianWall) + " ms, GPU " + num(run.medianGpu) + " ms, submit " + num(run.medianRecord) + " ms, p99 " +
            num(run.p99Wall));
    result.extra["gpuMs"] = run.medianGpu;

    // Two blasts in the crowd, short of the wall, where it stands thickest on the ground:
    // the first only throws, the second kills too. They throw those around them, alive
    // and dead, into the air and away; they land, slide, stay in the box and on the
    // ground, and the living walk on. Some frames after, then three seconds after.
    if (arrived && !agents.empty())
    {
        const auto readAgents = [&](std::vector<mh::SwarmAgent>& out) {
            out.clear();
            bool back = false;
            swarm->requestAgents();
            for (int i = 0; i < 200 && !back; ++i)
            {
                session->frame(scene, kDt, true, nullptr);
                back = swarm->takeAgents(out);
            }
            return back;
        };
        constexpr float kBlastRadius = 6.f;
        constexpr float kCell = 4.f;
        constexpr int kSide = 64;
        std::vector<int> crowd(static_cast<std::size_t>(kSide * kSide), 0);
        for (const mh::SwarmAgent& agent : agents)
        {
            const mh::vector3& p = agent.position;
            if (agent.alive < 0.5f || agent.alive > 1.5f || p.x > kWallX - 8.f ||
                p.y - agent.radius - swarm->groundHeight(p.x, p.z) > 0.3f)
            {
                continue;
            }
            const int cx = static_cast<int>((p.x + 128.f) / kCell);
            const int cz = static_cast<int>((p.z + 128.f) / kCell);
            if (cx >= 0 && cz >= 0 && cx < kSide && cz < kSide)
            {
                ++crowd[static_cast<std::size_t>(cz * kSide + cx)];
            }
        }
        const auto thickest = [&](const mh::vector3* awayFrom) {
            int best = -1;
            int most = 0;
            for (int i = 0; i < kSide * kSide; ++i)
            {
                const mh::vector3 at{(static_cast<float>(i % kSide) + 0.5f) * kCell - 128.f, 0.f,
                                     (static_cast<float>(i / kSide) + 0.5f) * kCell - 128.f};
                if (awayFrom && (at - *awayFrom).length() < 30.f)
                {
                    continue;
                }
                if (crowd[static_cast<std::size_t>(i)] > most)
                {
                    most = crowd[static_cast<std::size_t>(i)];
                    best = i;
                }
            }
            return mh::vector3{(static_cast<float>(best % kSide) + 0.5f) * kCell - 128.f, 0.3f,
                               (static_cast<float>(best / kSide) + 0.5f) * kCell - 128.f};
        };
        // Standing high off the piles at the wall before any blast (on others' heads).
        int highBefore = 0;
        for (const mh::SwarmAgent& agent : agents)
        {
            const mh::vector3& p = agent.position;
            if (agent.alive > 0.5f && p.x < kWallX - 6.f && p.y - agent.radius - swarm->groundHeight(p.x, p.z) > 3.f)
            {
                ++highBefore;
            }
        }
        const mh::vector3 pushed = thickest(nullptr);
        const mh::vector3 killed = thickest(&pushed);
        swarm->blast(pushed, kBlastRadius, 0.f, 12.f, 0.8f);
        swarm->blast(killed, kBlastRadius, 1000.f, 12.f, 0.8f);
        for (int i = 0; i < 12; ++i)
        {
            session->frame(scene, kDt, true, nullptr);
        }
        const auto flat = [](const mh::vector3& a, const mh::vector3& b) {
            return std::sqrt((a.x - b.x) * (a.x - b.x) + (a.z - b.z) * (a.z - b.z));
        };
        std::vector<mh::SwarmAgent> flying;
        const bool readFlying = readAgents(flying);
        int thrown = 0;
        int outward = 0;
        int deadFlying = 0;
        int badFlying = 0;
        for (const mh::SwarmAgent& agent : flying)
        {
            if (agent.alive < 0.5f)
            {
                continue;
            }
            const mh::vector3& p = agent.position;
            if (!(p.x == p.x) || !(p.y == p.y) || !(p.z == p.z) || std::fabs(p.x) > 128.f || std::fabs(p.z) > 100.f ||
                p.y > 18.01f)
            {
                ++badFlying;
                continue;
            }
            if (agent.alive < 1.5f && flat(p, pushed) < kBlastRadius * 2.f)
            {
                thrown += agent.speed < 0.f ? 1 : 0;
                outward += agent.velocity.x * (p.x - pushed.x) + agent.velocity.z * (p.z - pushed.z) > 0.f ? 1 : 0;
            }
            if (agent.alive > 1.5f && flat(p, killed) < kBlastRadius * 3.f &&
                (agent.velocity.length() > 3.f || p.y - agent.radius - swarm->groundHeight(p.x, p.z) > 0.5f))
            {
                ++deadFlying;
            }
        }
        result.check(
            readFlying && badFlying == 0 && thrown > 20 && outward > thrown / 2 && deadFlying > 20,
            "explosion",
            std::to_string(thrown) + " alive thrown (" + std::to_string(outward) + " moving away from the centre) and " +
                std::to_string(deadFlying) + " dead flying, " + std::to_string(badFlying) +
                " broken or outside the box");

        for (int i = 0; i < 180; ++i)
        {
            session->frame(scene, kDt, true, nullptr);
        }
        std::vector<mh::SwarmAgent> landed;
        const bool readLanded = readAgents(landed);
        int still = 0;
        int stillThrown = 0;
        int under = 0;
        int badLanded = 0;
        for (const mh::SwarmAgent& agent : landed)
        {
            if (agent.alive < 0.5f)
            {
                continue;
            }
            const mh::vector3& p = agent.position;
            if (!(p.x == p.x) || !(p.y == p.y) || !(p.z == p.z) || std::fabs(p.x) > 128.f || std::fabs(p.z) > 100.f)
            {
                ++badLanded;
                continue;
            }
            const float ground = swarm->groundHeight(p.x, p.z);
            if (p.y - agent.radius < ground - 0.05f)
            {
                ++under;
            }
            // Off the piles at the wall: high in the air three seconds on is still flying.
            if (p.x < kWallX - 6.f && p.y - agent.radius - ground > 3.f)
            {
                ++still;
            }
            if (agent.alive < 1.5f && agent.speed < 0.f)
            {
                ++stillThrown;
            }
        }
        result.check(
            readLanded && badLanded == 0 && under == 0 && still <= highBefore + 5 && stillThrown < thrown / 4 + 5,
            "landing",
            std::to_string(still) + " more than 3 m above the floor 3 s later (" + std::to_string(highBefore) +
                " before, on top of others), " + std::to_string(stillThrown) +
                " still not walking, " + std::to_string(under) + " under the floor, " + std::to_string(badLanded) + " broken");
    }

    if (const char* dump = std::getenv("MH_BENCH_DUMP"))
    {
        mh::Image shot;
        const bool wanted = renderer.requestPresentedCapture();
        session->frame(scene, kDt, true, nullptr);
        if (wanted && renderer.takePresentedCapture(shot) && !shot.empty())
        {
            const std::filesystem::path file = std::filesystem::path(dump) /
                (std::string(session->rendererName()) + "-t24-" + std::to_string(shot.width) + "x" +
                 std::to_string(shot.height) + ".rgba");
            if (std::FILE* out = std::fopen(file.string().c_str(), "wb"))
            {
                std::fwrite(shot.pixels.data(), 1, shot.pixels.size(), out);
                std::fclose(out);
            }
        }
    }
    session->onDraw = nullptr;
    return result;
}

CaseResult runT25(Session* session)
{
    CaseResult result;
    result.id = "T25";
    if (!needRenderer(session, result))
    {
        return result;
    }
    mh::RenderSystem& renderer = session->renderer();
    if (!renderer.compute())
    {
        result.check(true, "compute", "this backend does not compute on the GPU: nothing to measure");
        return result;
    }
    constexpr int kCount = 50000;
    constexpr float kDt = 1.f / 60.f;

    mh::Scene scene;
    SceneExit guard{&scene, &renderer};
    // No colliders: the ground is the bottom of the box, at 0.
    scene.setPhysicsEnabled(false);
    addSun(scene, false);
    if (mh::Camera* camera = addCamera(scene, {-60.f, 40.f, 150.f}, 60.f, 600.f))
    {
        camera->node()->setEulerDegrees({-18.f, 0.f, 0.f});
    }
    mh::Node* swarmNode = scene.createSwarmNode(&scene.root(), "swarm");
    swarmNode->setPosition({0.f, 5.f, 0.f});
    mh::Swarm* swarm = nullptr;
    for (const auto& object : swarmNode->objects())
    {
        swarm = object && object->asSwarm() ? object->asSwarm() : swarm;
    }
    if (!swarm)
    {
        result.check(false, "swarm", "could not create the node");
        return result;
    }
    swarm->setExtents({128.f, 5.f, 100.f});
    swarm->setCapacity(kCount);
    swarm->setGoal({120.f, 0.f, 0.f});
    swarm->setAgentHealth(100.f);
    swarm->setCorpseSeconds(1.f);
    mh::SwarmSpawn batch;
    batch.center = {-73.f, 0.f, 0.f};
    batch.halfSize = {53.f, 0.f, 98.f};
    batch.count = kCount;
    swarm->setInitialSpawns({batch});

    // Everything a game would have running: every query and every zone.
    int queries[mh::Swarm::kMaxQueries];
    for (int i = 0; i < mh::Swarm::kMaxQueries; ++i)
    {
        queries[i] = swarm->addQuery({-100.f + static_cast<float>(i) * 3.f, 0.3f, -60.f + static_cast<float>(i) * 4.f}, 8.f);
    }
    int zones[mh::Swarm::kMaxZones];
    zones[0] = swarm->addZone({-128.f, -1.f, -100.f}, {128.f, 11.f, 100.f});
    zones[1] = swarm->addZone({-128.f, -1.f, -100.f}, {128.f, 11.f, 0.f});
    for (int i = 2; i < mh::Swarm::kMaxZones; ++i)
    {
        zones[i] = swarm->addZone({-10.f, -1.f, -10.f}, {10.f, 2.f, 10.f});
    }

    MeasureOptions options;
    options.warmup = 60;
    options.frames = 240;
    options.dt = kDt;
    const TimedRun run = session->measure(scene, options);
    takeRun(result, run);
    std::vector<mh::SwarmEvent> events;
    auto frames = [&](int count) {
        for (int i = 0; i < count; ++i)
        {
            session->frame(scene, kDt, true, nullptr);
            swarm->takeEvents(events);
        }
    };
    auto countOf = [&events](mh::SwarmEvent::Kind kind) {
        return static_cast<int>(std::count_if(
            events.begin(), events.end(), [kind](const mh::SwarmEvent& event) { return event.kind == kind; }));
    };
    frames(40);

    // The counts.
    const int half = swarm->zoneCount(zones[1]);
    result.check(
        swarm->aliveCount() == kCount && swarm->zoneCount(zones[0]) == kCount && half > kCount * 4 / 10 &&
            half < kCount * 6 / 10 && events.empty(),
        "counts",
        std::to_string(swarm->aliveCount()) + " alive, " + std::to_string(swarm->zoneCount(zones[0])) +
            " in the zone that covers the map, " + std::to_string(half) + " in its half, " + std::to_string(events.size()) +
            " events before doing anything");

    // Who is nearest: every query inside the crowd finds someone within its radius.
    int found = 0;
    int wrong = 0;
    for (int i = 0; i < mh::Swarm::kMaxQueries; ++i)
    {
        mh::SwarmFind find;
        swarm->queryResult(queries[i], find);
        if (!find.found)
        {
            continue;
        }
        ++found;
        const mh::vector3 center{-100.f + static_cast<float>(i) * 3.f, 0.3f, -60.f + static_cast<float>(i) * 4.f};
        if ((find.position - center).length() > 8.f + 0.31f || find.agent < 0 || find.agent >= kCount)
        {
            ++wrong;
        }
    }
    mh::vector3 thick;
    int thickest = 0;
    const bool anyThick = swarm->densest({-60.f, 0.f, 0.f}, 30.f, thick, &thickest);
    result.check(
        found >= 20 && wrong == 0 && anyThick && thickest > 0 && swarm->densityAt(thick.x, thick.z) == thickest,
        "queries",
        std::to_string(found) + " of " + std::to_string(mh::Swarm::kMaxQueries) + " queries found someone, " +
            std::to_string(wrong) + " outside their radius; the fullest cell near (-60, 0) has " +
            std::to_string(thickest));

    // A blast: everyone within 6 m dies, nobody else.
    const mh::vector3 blast{-60.f, 0.3f, 0.f};
    swarm->damageSphere(blast, 6.f, 1000.f);
    frames(50);
    const int blastDeaths = countOf(mh::SwarmEvent::Kind::Death);
    int far = 0;
    for (const mh::SwarmEvent& event : events)
    {
        far += (event.position - blast).length() > 6.f + 0.35f ? 1 : 0;
    }
    result.check(
        blastDeaths > 100 && far == 0 && swarm->aliveCount() == kCount - blastDeaths,
        "explosion",
        std::to_string(blastDeaths) + " dead in a 6 m sphere, " + std::to_string(far) + " outside it, remaining " +
            std::to_string(swarm->aliveCount()));

    // A shot through the crowd kills the first it meets and only it; one in the air misses.
    events.clear();
    swarm->shoot({-40.f, 0.3f, -99.f}, {-40.f, 0.3f, 99.f}, 0.2f, 1000.f, 7);
    swarm->shoot({0.f, 6.f, 0.f}, {0.f, 9.f, 50.f}, 0.2f, 1000.f, 8);
    frames(50);
    int hitAgent = -1;
    int misses = 0;
    for (const mh::SwarmEvent& event : events)
    {
        if (event.kind == mh::SwarmEvent::Kind::Hit && event.tag == 7)
        {
            hitAgent = event.agent;
        }
        misses += event.kind == mh::SwarmEvent::Kind::Miss && event.tag == 8 ? 1 : 0;
    }
    const int shotDeaths = countOf(mh::SwarmEvent::Kind::Death);
    const bool sameAgent = shotDeaths == 1 && std::any_of(events.begin(), events.end(), [hitAgent](const mh::SwarmEvent& event) {
        return event.kind == mh::SwarmEvent::Kind::Death && event.agent == hitAgent;
    });
    result.check(
        hitAgent >= 0 && sameAgent && misses == 1,
        "shot",
        std::string(hitAgent >= 0 ? "hit" : "missed") + ", " + std::to_string(shotDeaths) +
            " dead (the same agent: " + (sameAgent ? "yes" : "no") + "), and the shot in the air missed " +
            std::to_string(misses) + " time");

    // A cone of fire.
    events.clear();
    const mh::vector3 apex{-90.f, 0.3f, 30.f};
    swarm->damageCone(apex, {1.f, 0.f, 0.f}, 12.f, 25.f, 1000.f);
    frames(50);
    const int coneDeaths = countOf(mh::SwarmEvent::Kind::Death);
    int outside = 0;
    for (const mh::SwarmEvent& event : events)
    {
        const mh::vector3 to = event.position - apex;
        // 25 degrees, and the agent's own radius near the apex.
        outside += to.length() > 12.35f || (to.length() > 2.f && to.x < to.length() * 0.85f) ? 1 : 0;
    }
    result.check(
        coneDeaths > 20 && outside == 0,
        "cone",
        std::to_string(coneDeaths) + " dead in a cone of 12 m and 25 degrees, " + std::to_string(outside) + " outside it");

    // The dead give their slots back, and a spawner fills them again.
    const int dead = blastDeaths + shotDeaths + coneDeaths;
    frames(150);
    const int roomAfter = swarm->room();
    mh::Node* spawnerNode = scene.createSwarmSpawnerNode(swarmNode, "spawner");
    spawnerNode->setPosition({-110.f, -5.f, -80.f});
    mh::SwarmSpawner* spawner = nullptr;
    for (const auto& object : spawnerNode->objects())
    {
        spawner = object && object->asSwarmSpawner() ? object->asSwarmSpawner() : spawner;
    }
    if (spawner)
    {
        spawner->setRate(3000.f);
        spawner->setHalfSize({8.f, 0.f, 8.f});
        spawner->setLimit(dead + 500);
    }
    frames(120);
    result.check(
        roomAfter == dead && spawner && spawner->spawned() == dead && swarm->room() == 0 && swarm->aliveCount() == kCount,
        "respawn",
        std::to_string(roomAfter) + " free slots after " + std::to_string(dead) + " deaths; the spawner added " +
            std::to_string(spawner ? spawner->spawned() : -1) + " (asked for " + std::to_string(dead + 500) + ") and there are " +
            std::to_string(swarm->aliveCount()) + " alive");

    if (spawner)
    {
        spawner->setActive(false);
    }
    // Everyone at once: a round holds 1024 deaths, so it takes many, and none is lost.
    events.clear();
    swarm->damageSphere({0.f, 0.f, 0.f}, 500.f, 1000.f);
    int rounds = 0;
    while (rounds < 400 && (swarm->aliveCount() > 0 || countOf(mh::SwarmEvent::Kind::Death) < kCount))
    {
        frames(1);
        ++rounds;
    }
    result.check(
        swarm->aliveCount() == 0 && countOf(mh::SwarmEvent::Kind::Death) == kCount,
        "all",
        std::to_string(countOf(mh::SwarmEvent::Kind::Death)) + " deaths counted of " + std::to_string(kCount) + " in " +
            std::to_string(rounds) + " frames, remaining " + std::to_string(swarm->aliveCount()));

    result.check(
        run.medianWall < 16.7f,
        "frame",
        num(run.medianWall) + " ms with 32 queries and 16 zones, GPU " + num(run.medianGpu) + " ms, submit " +
            num(run.medianRecord) + " ms, p99 " + num(run.p99Wall));
    result.extra["gpuMs"] = run.medianGpu;
    return result;
}

CaseResult runT26(Session* session)
{
    CaseResult result;
    result.id = "T26";
    if (!needRenderer(session, result))
    {
        return result;
    }
    mh::RenderSystem& renderer = session->renderer();
    if (!renderer.compute())
    {
        result.check(true, "compute", "this backend does not compute on the GPU: nothing to measure");
        return result;
    }
    // MH_BENCH_SWARM_COUNT: fewer, to look at them one by one.
    const int kCount = std::getenv("MH_BENCH_SWARM_COUNT") ? std::max(64, std::atoi(std::getenv("MH_BENCH_SWARM_COUNT"))) : 50000;
    constexpr float kDt = 1.f / 60.f;
    constexpr int kPoses = 16;
    const std::filesystem::path dir = std::filesystem::temp_directory_path() / "mh-bench" / "t26";
    std::error_code ec;
    std::filesystem::remove_all(dir, ec);
    std::filesystem::create_directories(dir, ec);
    // A sheet 0.8 x 1.6 m with twelve bones that bends over a second: 144 triangles.
    const Rig rig = makeCharacterRig(6, 12, 12, dir);

    mh::Scene scene;
    SceneExit guard{&scene, &renderer};
    scene.setPhysicsEnabled(false);
    // MH_BENCH_SWARM_SHADOW: a sun that casts and a floor to cast on, to look at the shadows.
    const bool shadows = std::getenv("MH_BENCH_SWARM_SHADOW") != nullptr;
    addSun(scene, shadows);
    if (mh::Node* sun = scene.root().find("Sun"))
    {
        // From above and to one side, so the floor is lit and a shadow falls beside its caster.
        sun->setEulerDegrees({std::getenv("MH_BENCH_SUN_PITCH") ? static_cast<float>(std::atof(std::getenv("MH_BENCH_SUN_PITCH"))) : 50.f, 35.f, 0.f});
    }
    mh::Material floorMaterial;
    prepareLit(floorMaterial);
    floorMaterial.setAlbedoColor({0.5f, 0.55f, 0.5f});
    auto floorBox = makeBox(0.f);
    const mh::Matrix4 floorWorld = mh::Matrix4::translation({0.f, -0.5f, 0.f}) * mh::Matrix4::scale({280.f, 1.f, 220.f});
    if (shadows)
    {
        session->onDraw = [&]() { renderer.drawMesh(*floorBox, floorMaterial, floorWorld, 0, floorBox->indexCount()); };
    }
    mh::Camera* camera = addCamera(scene, {-60.f, 70.f, 190.f}, 60.f, 2000.f);
    if (!camera)
    {
        result.check(false, "camera", "could not create it");
        return result;
    }
    mh::vector3 eye{-60.f, 70.f, 190.f};
    mh::vector3 pitchYaw{-25.f, 0.f, 0.f};
    if (const char* view = std::getenv("MH_BENCH_SWARM_VIEW"))
    {
        float values[5] = {eye.x, eye.y, eye.z, pitchYaw.x, pitchYaw.y};
        std::sscanf(view, "%f,%f,%f,%f,%f", &values[0], &values[1], &values[2], &values[3], &values[4]);
        eye = {values[0], values[1], values[2]};
        pitchYaw = {values[3], values[4], 0.f};
    }
    camera->node()->setPosition(eye);
    camera->node()->setEulerDegrees(pitchYaw);

    mh::Node* swarmNode = scene.createSwarmNode(&scene.root(), "swarm");
    swarmNode->setPosition({0.f, 5.f, 0.f});
    mh::Swarm* swarm = nullptr;
    for (const auto& object : swarmNode->objects())
    {
        swarm = object && object->asSwarm() ? object->asSwarm() : swarm;
    }
    if (!swarm)
    {
        result.check(false, "swarm", "could not create the node");
        return result;
    }
    swarm->setExtents({128.f, 5.f, 100.f});
    swarm->setCapacity(kCount);
    swarm->setGoal({120.f, 0.f, 0.f});
    swarm->setCorpseSeconds(4.f);
    // The same clip to walk and to die: both ways of posing are drawn.
    swarm->setModelMesh(rig.mesh.get());
    swarm->setModel("", rig.clipFile.string(), rig.clipFile.string());
    swarm->setPoseCount(kPoses);
    // The rig is a sheet facing +Z: turned, it is seen from the side the camera is on.
    swarm->setModelYaw(std::getenv("MH_BENCH_SWARM_YAW") ? static_cast<float>(std::atof(std::getenv("MH_BENCH_SWARM_YAW"))) : 90.f);
    swarm->setLodDistance(170.f);
    swarm->setDrawDistance(1500.f);
    swarm->setCastShadows(std::getenv("MH_BENCH_SWARM_NOCAST") == nullptr);
    // MH_BENCH_SWARM_STILL: beyond this far they do not walk, to look at the still ones and
    // to time the frame with fewer draws.
    const float stillFrom = std::getenv("MH_BENCH_SWARM_STILL") ? static_cast<float>(std::atof(std::getenv("MH_BENCH_SWARM_STILL"))) : 0.f;
    swarm->setAnimationDistance(stillFrom);
    mh::SwarmSpawn batch;
    batch.center = {-73.f, 0.f, 0.f};
    batch.halfSize = {53.f, 0.f, 98.f};
    batch.count = kCount;
    swarm->setInitialSpawns({batch});

    MeasureOptions options;
    options.warmup = 60;
    options.frames = 240;
    options.dt = kDt;
    options.onDraw = session->onDraw;
    const TimedRun run = session->measure(scene, options);
    takeRun(result, run);
    session->onDraw = options.onDraw;
    const mh::FrameStats stats = renderer.lastFrameStats();
    auto drawn = [&](int& nearCount, int& farCount) {
        nearCount = farCount = -1;
        // What is asked for is the frame before: one with things as they are now, first.
        session->frame(scene, kDt, true, nullptr);
        bool asked = false;
        for (int i = 0; i < 300; ++i)
        {
            asked = asked || swarm->requestDrawn();
            session->frame(scene, kDt, true, nullptr);
            if (asked && swarm->takeDrawn(nearCount, farCount))
            {
                return true;
            }
        }
        return false;
    };
    auto drawnEveryWay = [&](mh::SwarmDrawn& counts) {
        counts = {};
        session->frame(scene, kDt, true, nullptr);
        bool asked = false;
        for (int i = 0; i < 300; ++i)
        {
            asked = asked || swarm->requestDrawn();
            session->frame(scene, kDt, true, nullptr);
            if (asked && swarm->takeDrawn(counts))
            {
                return true;
            }
        }
        return false;
    };

    if (shadows)
    {
        result.check(true, "shadows", std::to_string(stats.drawsShadow) + " shadow draws in the frame");
    }
    // The camera sees the whole map: every agent is drawn once, some near and some far.
    int nearAll = 0;
    int farAll = 0;
    const bool counted = drawn(nearAll, farAll);
    // Two draws a pose, walking and dying; where they do not walk, a draw for each still
    // pose and one for the dead. (A still distance is taken to be nearer than the coarse
    // one: a level that walks, and two that do not.)
    const int draws =
        (stillFrom > 0.f ? kPoses + kPoses + 2 * (swarm->farPoses() + 1) : 2 * (kPoses + kPoses)) + (shadows ? 1 : 0);
    result.check(
        counted && nearAll + farAll == kCount && nearAll > 0 && farAll > 0 &&
            (session->type() == mh::RendererType::WebGPU || static_cast<int>(stats.drawsOpaque) == draws),
        "drawn",
        std::to_string(nearAll) + " near and " + std::to_string(farAll) + " far of " + std::to_string(kCount) + ", in " +
            std::to_string(stats.drawsOpaque) + " draws (expected " + std::to_string(draws) + ")");

    if (std::getenv("MH_BENCH_SWARM_LOOK"))
    {
        // To look at them closely: the camera a few metres in front of one of them.
        std::vector<mh::SwarmAgent> agents;
        swarm->requestAgents();
        for (int i = 0; i < 200 && agents.empty(); ++i)
        {
            session->frame(scene, kDt, true, nullptr);
            swarm->takeAgents(agents);
        }
        if (!agents.empty())
        {
            const mh::vector3 focus = agents[agents.size() / 2].position;
            const float back = static_cast<float>(std::atof(std::getenv("MH_BENCH_SWARM_LOOK")));
            camera->node()->setPosition({focus.x + 1.8f, focus.y + 0.75f * back, focus.z + back});
            camera->node()->setEulerDegrees({-35.f, 0.f, 0.f});
            session->frame(scene, kDt, true, nullptr);
        }
    }
    if (const char* dump = std::getenv("MH_BENCH_DUMP"))
    {
        mh::Image shot;
        const bool wanted = renderer.requestPresentedCapture();
        session->frame(scene, kDt, true, nullptr);
        if (wanted && renderer.takePresentedCapture(shot) && !shot.empty())
        {
            const std::filesystem::path file = std::filesystem::path(dump) /
                (std::string(session->rendererName()) + "-t26-" + std::to_string(shot.width) + "x" +
                 std::to_string(shot.height) + ".rgba");
            if (std::FILE* out = std::fopen(file.string().c_str(), "wb"))
            {
                std::fwrite(shot.pixels.data(), 1, shot.pixels.size(), out);
                std::fclose(out);
            }
        }
    }

    // Four levels of detail: near ones cast a shadow, farther ones are whole, farther still
    // coarse, and the farthest do not walk. Every agent is still drawn once, each count is
    // inside the one before, and the draws are those of three levels that walk and one
    // that does not.
    {
        const float keptStill = swarm->animationDistance();
        swarm->setShadowDistance(150.f);
        swarm->setAnimationDistance(230.f);
        swarm->setFarPoses(3);
        mh::SwarmDrawn levels;
        const bool countedLevels = drawnEveryWay(levels);
        const mh::FrameStats levelStats = renderer.lastFrameStats();
        // With no shadows asked for, the shadow distance starts no level.
        const bool castsThere = swarm->castShadows();
        const int walkingLevels = castsThere ? 3 : 2;
        const int levelDraws = walkingLevels * (kPoses + kPoses) + 3 + 1;
        result.check(
            countedLevels && levels.levels == walkingLevels + 1 && levels.draws == levelDraws && levels.total == kCount &&
                levels.walking > levels.whole && levels.walking < kCount && levels.whole > 0 && std::abs(levels.whole - nearAll) < kCount / 50 &&
                (castsThere ? levels.shadowed > 0 && levels.shadowed < levels.whole : levels.shadowed == 0) &&
                (session->type() == mh::RendererType::WebGPU ||
                 static_cast<int>(levelStats.drawsOpaque) == levelDraws + (shadows ? 1 : 0)),
            "levels",
            std::to_string(levels.levels) + " levels in " + std::to_string(levels.draws) + " draws (" +
                std::to_string(levelStats.drawsOpaque) + " in the frame): " + std::to_string(levels.shadowed) + " with shadow, " +
                std::to_string(levels.whole) + " whole, " + std::to_string(levels.walking) + " walking, " +
                std::to_string(levels.total - levels.walking) + " still of " + std::to_string(levels.total));
        swarm->setShadowDistance(0.f);
        swarm->setAnimationDistance(keptStill);
        swarm->setFarPoses(2);
    }

    // The dead are drawn too, while they lie: a blast changes who is alive, not how many are drawn.
    swarm->damageSphere({-60.f, 0.3f, 0.f}, 30.f, 1000.f);
    std::vector<mh::SwarmEvent> events;
    // Until no death has been heard of for a while: they arrive some frames late, a round at a time.
    for (int i = 0, quiet = 0; i < 3000 && quiet < 150; ++i)
    {
        session->frame(scene, kDt, true, nullptr);
        quiet = swarm->takeEvents(events) ? 0 : quiet + 1;
    }
    int nearDead = 0;
    int farDead = 0;
    const bool countedDead = drawn(nearDead, farDead);
    result.check(
        countedDead && !events.empty() && nearDead + farDead == kCount && swarm->aliveCount() == kCount - static_cast<int>(events.size()),
        "dead",
        std::to_string(events.size()) + " dead and " + std::to_string(nearDead + farDead) + " drawn while they lie");

    // Looking the other way nothing is drawn; a short draw distance draws only the near.
    camera->node()->setEulerDegrees({-25.f, 180.f, 0.f});
    int nearNone = 0;
    int farNone = 0;
    const bool countedNone = drawn(nearNone, farNone);
    camera->node()->setEulerDegrees(pitchYaw);
    swarm->setDrawDistance(170.f);
    int nearShort = 0;
    int farShort = 0;
    const bool countedShort = drawn(nearShort, farShort);
    result.check(
        countedNone && nearNone + farNone == 0 && countedShort && farShort == 0 && nearShort > 0 && nearShort < kCount,
        "clip",
        std::to_string(nearNone + farNone) + " drawn facing away; with a short draw distance, " +
            std::to_string(nearShort) + " near and " + std::to_string(farShort) + " far");

    result.check(
        run.medianWall < 16.7f,
        "frame",
        num(run.medianWall) + " ms, GPU " + num(run.medianGpu) + " ms, submit " + num(run.medianRecord) + " ms, p99 " +
            num(run.p99Wall) + " (" + std::to_string(rig.mesh->indexCount() / 3) + " triangles per character)");
    result.extra["gpuMs"] = run.medianGpu;
    session->onDraw = nullptr;
    return result;
}

CaseResult runT19(Session* session)
{
    CaseResult result;
    result.id = "T19";
    if (!needRenderer(session, result))
    {
        return result;
    }
    mh::RenderSystem& renderer = session->renderer();
    if (session->type() != mh::RendererType::OpenGL && session->type() != mh::RendererType::Vulkan)
    {
        result.check(true, "cutout", "this backend has no style shaders: test skipped");
        return result;
    }

    // An 8 x 8 texture: the left half is transparent, the right half opaque.
    mh::Image image;
    image.width = 8;
    image.height = 8;
    image.format = mh::PixelFormat::RGBA8Srgb;
    image.pixels.resize(8 * 8 * 4);
    for (int y = 0; y < 8; ++y)
    {
        for (int x = 0; x < 8; ++x)
        {
            std::uint8_t* pixel = &image.pixels[static_cast<std::size_t>((y * 8 + x) * 4)];
            pixel[0] = 255;
            pixel[1] = 255;
            pixel[2] = 255;
            pixel[3] = x < 4 ? 0 : 255;
        }
    }
    std::unique_ptr<mh::Texture> texture = renderer.createTexture(image, mh::GpuSamplerMode::ClampNearest);
    result.check(texture != nullptr, "texture", texture ? "created" : "createTexture failed");
    if (!texture)
    {
        return result;
    }

    // A quad facing the camera. u runs left to right.
    auto quad = std::make_unique<mh::Mesh>();
    {
        std::vector<mh::Vertex> vertices(4);
        const float corner[4][2] = {{-1.f, -1.f}, {1.f, -1.f}, {1.f, 1.f}, {-1.f, 1.f}};
        for (int i = 0; i < 4; ++i)
        {
            mh::Vertex& vertex = vertices[static_cast<std::size_t>(i)];
            vertex.position = {corner[i][0], corner[i][1], 0.f};
            vertex.texCoord = {corner[i][0] * 0.5f + 0.5f, corner[i][1] * 0.5f + 0.5f};
            vertex.normal = {0.f, 0.f, 1.f};
            vertex.tangent = {1.f, 0.f, 0.f};
        }
        quad->setVertices(std::move(vertices));
        quad->setIndices({0, 1, 2, 0, 2, 3});
        quad->addSubMesh({"", 0, quad->indexCount()});
    }

    struct StyleCase
    {
        mh::VisualStyleId style;
        const char* name;
    };
    const StyleCase styles[] = {
        {mh::VisualStyleId::Default, "default"},
        {mh::VisualStyleId::Toon, "toon"},
        {mh::VisualStyleId::Comic, "comic"},
        {mh::VisualStyleId::ComicNoNormal, "comic_no_normal"},
    };
    for (const StyleCase& entry : styles)
    {
        mh::Scene scene;
        SceneExit guard{&scene, &renderer};
        scene.setVisualStyle(entry.style);
        mh::Material material;
        material.setShader(mh::visualStyleSurfaceShader(entry.style));
        material.setAlbedoColor({1.f, 1.f, 1.f});
        material.setAlbedo(texture.get());
        material.setCutout(true);
        addMesh(scene, quad.get(), material, {0.f, 0.f, 0.f});
        addSun(scene, false);
        const mh::vector3 background{1.f, 0.f, 1.f};
        if (mh::Camera* camera = addCamera(scene, {0.f, 0.f, 3.f}, 60.f, 50.f))
        {
            camera->setBackground(background);
        }

        for (int i = 0; i < 4; ++i)
        {
            session->frame(scene, 1.f / 60.f, false, nullptr);
        }
        mh::Image shot;
        const bool asked = renderer.requestPresentedCapture();
        session->frame(scene, 1.f / 60.f, false, nullptr);
        const bool taken = asked && renderer.takePresentedCapture(shot) && !shot.empty();
        if (!taken)
        {
            result.check(false, entry.name, "no capture");
            continue;
        }
        auto pixel = [&](float u, float v) {
            const int x = std::min(shot.width - 1, static_cast<int>(u * static_cast<float>(shot.width)));
            const int y = std::min(shot.height - 1, static_cast<int>(v * static_cast<float>(shot.height)));
            return &shot.pixels[static_cast<std::size_t>((y * shot.width + x) * 4)];
        };
        auto distance = [](const std::uint8_t* a, const std::uint8_t* b) {
            return std::abs(int(a[0]) - int(b[0])) + std::abs(int(a[1]) - int(b[1])) + std::abs(int(a[2]) - int(b[2]));
        };
        // The quad spans the middle of the frame: its left half sits near u 0.42, its right near 0.58.
        const std::uint8_t* sky = pixel(0.05f, 0.05f);
        const std::uint8_t* cut = pixel(0.42f, 0.5f);
        const std::uint8_t* kept = pixel(0.58f, 0.5f);
        const bool discarded = distance(cut, sky) <= 6;
        const bool drawn = distance(kept, sky) > 40;
        std::ostringstream detail;
        detail << mh::surfaceCutoutShader(entry.style) << ": background " << int(sky[0]) << " " << int(sky[1]) << " "
               << int(sky[2]) << ", transparent half " << int(cut[0]) << " " << int(cut[1]) << " " << int(cut[2])
               << ", opaque half " << int(kept[0]) << " " << int(kept[1]) << " " << int(kept[2]);
        result.check(discarded && drawn, entry.name, detail.str());
    }
    return result;
}

CaseResult runT27(Session* session)
{
    CaseResult result;
    result.id = "T27";
    if (!needRenderer(session, result))
    {
        return result;
    }
    mh::RenderSystem& renderer = session->renderer();
    if (!renderer.compute())
    {
        result.check(true, "compute", "this backend does not compute on the GPU: nothing to measure");
        return result;
    }
    constexpr float kDt = 1.f / 60.f;
    constexpr float kWallX = 1.f;
    constexpr float kWallHalfThick = 0.15f;
    constexpr float kWallHeight = 0.5f;
    constexpr float kMoverX = -2.5f;
    constexpr float kMoverZ = 1.f;
    constexpr float kMoverRadius = 0.5f;
    int seconds = 20;
    if (const char* asked = std::getenv("MH_BENCH_LIQUID_SECONDS"))
    {
        seconds = std::max(8, std::atoi(asked));
    }

    mh::Scene scene;
    SceneExit guard{&scene, &renderer};
    scene.setPhysicsEnabled(true);
    // MH_BENCH_LIQUID_STYLE=toon: the flat look the styles of flat tones get.
    if (const char* style = std::getenv("MH_BENCH_LIQUID_STYLE"))
    {
        if (std::string(style) == "toon")
        {
            scene.setVisualStyle(mh::VisualStyleId::Toon);
        }
    }
    mh::Material material;
    prepareLit(material);
    mh::Material wallMaterial;
    prepareLit(wallMaterial);
    wallMaterial.setAlbedoColor({0.55f, 0.35f, 0.25f});
    mh::Material groundMaterial;
    prepareLit(groundMaterial);
    groundMaterial.setAlbedoColor({0.3f, 0.3f, 0.3f});
    mh::Material moverMaterial;
    prepareLit(moverMaterial);
    moverMaterial.setAlbedoColor({0.7f, 0.2f, 0.15f});
    auto box = makeBox(0.f);
    addSun(scene, false);
    mh::vector3 eye{0.f, 5.f, 10.f};
    mh::vector3 pitchYaw{-24.f, 0.f, 0.f};
    if (const char* view = std::getenv("MH_BENCH_SWARM_VIEW"))
    {
        float values[5] = {eye.x, eye.y, eye.z, pitchYaw.x, pitchYaw.y};
        std::sscanf(view, "%f,%f,%f,%f,%f", &values[0], &values[1], &values[2], &values[3], &values[4]);
        eye = {values[0], values[1], values[2]};
        pitchYaw = {values[3], values[4], 0.f};
    }
    if (mh::Camera* camera = addCamera(scene, eye, 60.f, 200.f))
    {
        camera->node()->setEulerDegrees(pitchYaw);
    }

    // The floor, its top at 0, and a low wall across the box: the pool behind it holds
    // less than is poured, so part of it goes over.
    mh::Node* groundNode = scene.createEmptyNode(&scene.root(), "ground");
    groundNode->setPosition({0.f, -0.5f, 0.f});
    mh::Collider* ground = scene.addCollider(groundNode);
    ground->setShape(mh::ColliderShape::Box);
    ground->setHalfExtents({10.f, 0.5f, 10.f});
    mh::Node* wallNode = scene.createEmptyNode(&scene.root(), "wall");
    wallNode->setPosition({kWallX, kWallHeight * 0.5f, 0.f});
    mh::Collider* wall = scene.addCollider(wallNode);
    wall->setShape(mh::ColliderShape::Box);
    wall->setHalfExtents({kWallHalfThick, kWallHeight * 0.5f, 10.f});

    // Something that moves, standing in the pool.
    mh::Node* moverNode = scene.createEmptyNode(&scene.root(), "mover");
    moverNode->setPosition({kMoverX, 1.f, kMoverZ});
    mh::Collider* mover = scene.addCollider(moverNode);
    mover->setHeight(3.f);
    mover->setRadius(kMoverRadius);
    mover->setShape(mh::ColliderShape::Capsule);
    mover->setMotionType(mh::MotionType::Kinematic);

    // The box from -0.5 to 5.5 m: the floor is five cells above its bottom.
    mh::Node* liquidNode = scene.createLiquidVolumeNode(&scene.root(), "liquid");
    liquidNode->setPosition({0.f, 2.5f, 0.f});
    mh::LiquidVolume* liquid = nullptr;
    for (const auto& object : liquidNode->objects())
    {
        if (object && object->asLiquidVolume())
        {
            liquid = object->asLiquidVolume();
        }
    }
    mh::Node* emitterNode = scene.createLiquidEmitterNode(liquidNode, "tap");
    mh::LiquidEmitter* emitter = nullptr;
    if (emitterNode)
    {
        emitterNode->setPosition({3.f, 0.f, 0.f});
        for (const auto& object : emitterNode->objects())
        {
            if (object && object->asLiquidEmitter())
            {
                emitter = object->asLiquidEmitter();
            }
        }
    }
    if (!liquid || !emitter)
    {
        result.check(false, "liquid", "could not create the node");
        return result;
    }
    liquid->setExtents({4.f, 3.f, 4.f});
    liquid->setCellSize(0.1f);
    liquid->setCapacity(100000);
    mh::LiquidFill dam;
    dam.center = {-2.4f, 0.6f, 0.f};
    dam.halfSize = {1.4f, 0.6f, 3.7f};
    liquid->setInitialFills({dam});
    emitter->setRate(600.f);
    emitter->setActive(false);

    const mh::Matrix4 groundWorld = mh::Matrix4::translation({0.f, -0.5f, 0.f}) * mh::Matrix4::scale({20.f, 1.f, 20.f});
    const mh::Matrix4 wallWorld = mh::Matrix4::translation({kWallX, kWallHeight * 0.5f, 0.f}) *
                                  mh::Matrix4::scale({kWallHalfThick * 2.f, kWallHeight, 8.f});
    // The mover, as a post: the liquid is in front of its foot and behind its top.
    const mh::Matrix4 moverWorld = mh::Matrix4::translation({kMoverX, 1.f, kMoverZ}) * mh::Matrix4::scale({0.7f, 2.f, 0.7f});
    session->onDraw = [&]() {
        renderer.drawMesh(*box, groundMaterial, groundWorld, 0, box->indexCount());
        renderer.drawMesh(*box, moverMaterial, moverWorld, 0, box->indexCount());
        renderer.drawMesh(*box, wallMaterial, wallWorld, 0, box->indexCount());
    };
    std::vector<mh::LiquidParticle> particles;
    const auto read = [&]() {
        // A request made before the first frame simulated has nothing to read.
        for (int i = 0; i < 20 && !liquid->requestParticles(); ++i)
        {
            session->frame(scene, kDt, true, nullptr);
        }
        for (int i = 0; i < 200; ++i)
        {
            session->frame(scene, kDt, true, nullptr);
            if (liquid->takeParticles(particles))
            {
                return true;
            }
        }
        return false;
    };

    // A few frames in: what the fill put there.
    for (int i = 0; i < 10; ++i)
    {
        session->frame(scene, kDt, true, nullptr);
    }
    const bool first = read();
    const int poured = static_cast<int>(particles.size());
    result.check(first && poured > 90000, "fill", std::to_string(poured) + " particles in the block of 2.8 x 1.2 x 7.4 m");

    MeasureOptions options;
    options.warmup = 60;
    options.frames = 300;
    options.dt = kDt;
    options.onDraw = session->onDraw;
    const TimedRun run = session->measure(scene, options);
    takeRun(result, run);
    session->onDraw = options.onDraw;

    // The picture, six seconds in: the surface is drawn, in the liquid's colour.
    {
        mh::Image shot;
        const bool wanted = renderer.requestPresentedCapture();
        session->frame(scene, kDt, true, nullptr);
        const bool taken = wanted && renderer.takePresentedCapture(shot) && !shot.empty();
        int blue = 0;
        if (taken)
        {
            for (std::size_t i = 0; i + 3 < shot.pixels.size(); i += 4)
            {
                // Nothing else in this scene is bluer than it is red.
                if (shot.pixels[i + 2] > shot.pixels[i] + 30)
                {
                    ++blue;
                }
            }
        }
        const int pixels = taken ? shot.width * shot.height : 0;
        result.check(
            taken && blue > pixels / 25,
            "surface",
            std::to_string(blue) + " pixels of the liquid's colour of " + std::to_string(pixels));
        const char* dump = std::getenv("MH_BENCH_DUMP");
        if (dump && taken)
        {
            const std::filesystem::path file = std::filesystem::path(dump) /
                (std::string(session->rendererName()) + "-t27-" + std::to_string(shot.width) + "x" +
                 std::to_string(shot.height) + ".rgba");
            if (std::FILE* out = std::fopen(file.string().c_str(), "wb"))
            {
                std::fwrite(shot.pixels.data(), 1, shot.pixels.size(), out);
                std::fclose(out);
            }
        }
    }

    for (int i = 0; i < seconds * 60 - 400; ++i)
    {
        session->frame(scene, kDt, true, nullptr);
    }
    const bool settled = read();
    result.check(settled, "readback", settled ? "the particles came back from the GPU" : "the particles did not come back");
    if (settled)
    {
        int broken = 0;
        int outside = 0;
        int under = 0;
        int inWall = 0;
        int inMover = 0;
        int left = 0;
        int right = 0;
        double speed = 0.0;
        double leftTop = 0.0;
        double rightTop = 0.0;
        for (const mh::LiquidParticle& particle : particles)
        {
            const mh::vector3& p = particle.position;
            if (!(p.x == p.x) || !(p.y == p.y) || !(p.z == p.z))
            {
                ++broken;
                continue;
            }
            if (std::fabs(p.x) > 4.f || std::fabs(p.z) > 4.f || p.y > 5.5f)
            {
                ++outside;
            }
            if (p.y < -0.001f)
            {
                ++under;
            }
            // A cell of margin: the wall is the cells whose rays found it.
            if (std::fabs(p.x - kWallX) < kWallHalfThick - 0.1f && p.y < kWallHeight - 0.1f)
            {
                ++inWall;
            }
            const float fromMover = std::sqrt((p.x - kMoverX) * (p.x - kMoverX) + (p.z - kMoverZ) * (p.z - kMoverZ));
            if (p.y < 2.f && fromMover < kMoverRadius - 0.05f)
            {
                ++inMover;
            }
            if (p.x < kWallX)
            {
                ++left;
                leftTop = std::max(leftTop, static_cast<double>(p.y));
            }
            else
            {
                ++right;
                rightTop = std::max(rightTop, static_cast<double>(p.y));
            }
            speed += particle.velocity.length();
        }
        const int count = static_cast<int>(particles.size());
        speed /= std::max(1, count);
        result.check(count == poured, "is kept", std::to_string(count) + " of " + std::to_string(poured));
        result.check(
            broken == 0 && outside == 0 && under == 0 && inWall == 0,
            "solids",
            std::to_string(broken) + " broken, " + std::to_string(outside) + " outside the box, " + std::to_string(under) +
                " under the floor, " + std::to_string(inWall) + " inside the wall");
        result.check(inMover == 0, "mover", std::to_string(inMover) + " particles inside the 0.5 m capsule");
        result.check(
            right > poured / 20 && left > poured / 2,
            "dam",
            std::to_string(right) + " crossed the wall of " + num(kWallHeight) + " m, " + std::to_string(left) +
                " stay behind; surface at " + num(static_cast<float>(leftTop)) + " m behind and " +
                num(static_cast<float>(rightTop)) + " m in front");
        result.check(
            speed < 0.5 && leftTop < 1.2,
            "settles",
            "mean speed " + num(static_cast<float>(speed)) + " m/s at " + std::to_string(seconds) + " s");

        // A drain open for two seconds in the pool, then a tap for one.
        for (int i = 0; i < 120; ++i)
        {
            liquid->drain({-2.5f, 0.3f, -2.f}, 0.6f);
            session->frame(scene, kDt, true, nullptr);
        }
        const bool afterDrain = read();
        const int drained = count - static_cast<int>(particles.size());
        result.check(afterDrain && drained > 500, "drain", std::to_string(drained) + " particles left in 2 s");
        const int before = static_cast<int>(particles.size());
        emitter->setActive(true);
        for (int i = 0; i < 60; ++i)
        {
            session->frame(scene, kDt, true, nullptr);
        }
        emitter->setActive(false);
        const bool afterTap = read();
        const int added = static_cast<int>(particles.size()) - before;
        result.check(
            afterTap && added >= 580 && added <= 620,
            "emitter",
            std::to_string(added) + " particles came in over 1 s at 600 per second");
    }
    result.check(
        run.medianWall < 16.7f,
        "frame",
        num(run.medianWall) + " ms, GPU " + num(run.medianGpu) + " ms, submit " + num(run.medianRecord) + " ms, p99 " +
            num(run.p99Wall));
    result.extra["gpuMs"] = run.medianGpu;
    session->onDraw = nullptr;
    return result;
}

CaseResult runT28(Session* session)
{
    CaseResult result;
    result.id = "T28";
    if (!needRenderer(session, result))
    {
        return result;
    }
    mh::RenderSystem& renderer = session->renderer();
    if (!renderer.compute())
    {
        result.check(true, "compute", "this backend does not compute on the GPU: nothing to measure");
        return result;
    }
    constexpr float kDt = 1.f / 60.f;
    constexpr float kHalf = 0.2f;

    mh::Scene scene;
    SceneExit guard{&scene, &renderer};
    scene.setPhysicsEnabled(true);
    mh::Material groundMaterial;
    prepareLit(groundMaterial);
    groundMaterial.setAlbedoColor({0.3f, 0.3f, 0.3f});
    mh::Material lightMaterial;
    prepareLit(lightMaterial);
    lightMaterial.setAlbedoColor({0.8f, 0.6f, 0.2f});
    mh::Material heavyMaterial;
    prepareLit(heavyMaterial);
    heavyMaterial.setAlbedoColor({0.6f, 0.15f, 0.1f});
    auto box = makeBox(0.f);
    addSun(scene, false);
    if (mh::Camera* camera = addCamera(scene, {0.f, 3.f, 6.5f}, 60.f, 200.f))
    {
        camera->node()->setEulerDegrees({-24.f, 0.f, 0.f});
    }

    mh::Node* groundNode = scene.createEmptyNode(&scene.root(), "ground");
    groundNode->setPosition({0.f, -0.5f, 0.f});
    mh::Collider* ground = scene.addCollider(groundNode);
    ground->setShape(mh::ColliderShape::Box);
    ground->setHalfExtents({10.f, 0.5f, 10.f});

    // The pool has sides: the water rocks after it is filled, and a box afloat would drift
    // out of it over the edge of the liquid.
    const float sides[4][2] = {{2.4f, 0.f}, {-2.4f, 0.f}, {0.f, 2.4f}, {0.f, -2.4f}};
    for (const auto& side : sides)
    {
        mh::Node* wallNode = scene.createEmptyNode(&scene.root(), "side");
        wallNode->setPosition({side[0], 1.f, side[1]});
        mh::Collider* wall = scene.addCollider(wallNode);
        wall->setShape(mh::ColliderShape::Box);
        wall->setHalfExtents(side[0] != 0.f ? mh::vector3{0.1f, 1.f, 2.5f} : mh::vector3{2.5f, 1.f, 0.1f});
    }

    // Two boxes of 40 cm dropped into the pool: one a third as dense as water, one three times.
    const float boxVolume = 8.f * kHalf * kHalf * kHalf;
    auto addBody = [&](const char* name, const mh::vector3& at, float density) {
        mh::Node* node = scene.createEmptyNode(&scene.root(), name);
        node->setPosition(at);
        mh::Collider* collider = scene.addCollider(node);
        collider->setShape(mh::ColliderShape::Box);
        collider->setHalfExtents({kHalf, kHalf, kHalf});
        collider->setMotionType(mh::MotionType::Dynamic);
        collider->setMassOverride(density * boxVolume);
        return node;
    };
    mh::Node* lightNode = addBody("light", {-0.8f, 2.2f, 0.f}, 300.f);
    mh::Node* heavyNode = addBody("heavy", {0.8f, 2.2f, 0.f}, 3000.f);

    // The box from -0.5 to 5.5 m, 5 m wide: the liquid keeps to the 4.4 m in the middle.
    mh::Node* liquidNode = scene.createLiquidVolumeNode(&scene.root(), "liquid");
    liquidNode->setPosition({0.f, 2.5f, 0.f});
    mh::LiquidVolume* liquid = nullptr;
    for (const auto& object : liquidNode->objects())
    {
        if (object && object->asLiquidVolume())
        {
            liquid = object->asLiquidVolume();
        }
    }
    if (!liquid)
    {
        result.check(false, "liquid", "could not create the node");
        return result;
    }
    liquid->setExtents({2.5f, 3.f, 2.5f});
    liquid->setCellSize(0.1f);
    liquid->setCapacity(100000);
    mh::LiquidFill pool;
    pool.center = {0.f, 0.65f, 0.f};
    pool.halfSize = {2.f, 0.6f, 2.f};
    liquid->setInitialFills({pool});
    if (std::getenv("MH_BENCH_LIQUID_NOBUOY"))
    {
        liquid->setBuoyancy(false);
    }

    const mh::Matrix4 groundWorld = mh::Matrix4::translation({0.f, -0.5f, 0.f}) * mh::Matrix4::scale({20.f, 1.f, 20.f});
    session->onDraw = [&]() {
        renderer.drawMesh(*box, groundMaterial, groundWorld, 0, box->indexCount());
        const mh::Matrix4 size = mh::Matrix4::scale({2.f * kHalf, 2.f * kHalf, 2.f * kHalf});
        renderer.drawMesh(*box, lightMaterial, lightNode->worldMatrix() * size, 0, box->indexCount());
        renderer.drawMesh(*box, heavyMaterial, heavyNode->worldMatrix() * size, 0, box->indexCount());
    };

    MeasureOptions options;
    options.warmup = 60;
    options.frames = 300;
    options.dt = kDt;
    options.onDraw = session->onDraw;
    const TimedRun run = session->measure(scene, options);
    takeRun(result, run);
    session->onDraw = options.onDraw;
    // Fifteen seconds in all: the pool is still and the boxes are where they stay.
    int mostFloating = 0;
    for (int i = 0; i < 15 * 60 - 360; ++i)
    {
        session->frame(scene, kDt, true, nullptr);
        mostFloating = std::max(mostFloating, liquid->floatingCount());
    }

    std::vector<mh::LiquidParticle> particles;
    bool counted = false;
    for (int i = 0; i < 20 && !liquid->requestParticles(); ++i)
    {
        session->frame(scene, kDt, true, nullptr);
    }
    for (int i = 0; i < 200 && !counted; ++i)
    {
        session->frame(scene, kDt, true, nullptr);
        counted = liquid->takeParticles(particles);
    }
    result.check(liquid->reportReady() && counted, "report", liquid->reportReady() ? "the report came back from the GPU" : "the report did not come back");
    if (liquid->reportReady() && counted)
    {
        // What the liquid is, from its particles: four of them fill a cell of 10 cm.
        const float expectedVolume = static_cast<float>(particles.size()) / 4.f * 0.001f;
        double top = 0.0;
        int near = 0;
        for (const mh::LiquidParticle& particle : particles)
        {
            // Away from the boxes and the sides.
            if (std::fabs(particle.position.x) < 1.8f && particle.position.z > 0.8f && particle.position.z < 1.8f)
            {
                top = std::max(top, static_cast<double>(particle.position.y));
                ++near;
            }
        }
        const float volume = liquid->volume();
        result.check(
            std::fabs(volume - expectedVolume) < 0.12f * expectedVolume,
            "volume",
            num(volume) + " m3 by the report, " + num(expectedVolume) + " by " + std::to_string(particles.size()) +
                " particles");
        float level = 0.f;
        const bool hasLevel = liquid->surfaceHeight(0.f, 1.3f, level);
        result.check(
            hasLevel && near > 0 && std::fabs(level - static_cast<float>(top)) < 0.15f,
            "level",
            "surface at " + num(level) + " m by the report, highest particle at " + num(static_cast<float>(top)) + " m");
        float outside = 0.f;
        const bool dry = !liquid->surfaceHeight(8.f, 0.f, outside);
        const float deep = liquid->fillAt({0.f, 0.3f, 1.3f});
        const float air = liquid->fillAt({0.f, level + 1.f, 1.3f});
        result.check(
            dry && deep > 0.8f && deep < 1.4f && air < 0.05f,
            "fill",
            num(deep) + " at 30 cm from the bottom, " + num(air) + " one metre above the surface, " +
                (dry ? "nothing" : "liquid") + " outside the box");
        // A box over the whole pool, twice as tall as the liquid is deep: half full.
        const float basin = liquid->fillIn({0.f, level, 1.3f}, {1.5f, level, 0.4f});
        result.check(
            basin > 0.4f && basin < 0.6f,
            "bowl",
            num(basin) + " for a box twice as tall as the liquid (expected 0.5)");
        const mh::vector3 still = liquid->velocityAt({0.f, 0.3f, 1.3f});
        result.check(still.length() < 0.3f, "current", num(still.length()) + " m/s at the bottom of the still pool");

        const float lightY = lightNode->worldMatrix().m[13];
        // The pool still rocks from its filling, so the level is read beside the box.
        float beside = level;
        liquid->surfaceHeight(lightNode->worldMatrix().m[12], lightNode->worldMatrix().m[14] + 0.7f, beside);
        const float heavyY = heavyNode->worldMatrix().m[13];
        // A third as dense as water: a third of it under. Its middle is 7 cm over the surface.
        result.check(
            mostFloating >= 2 && lightY > beside - 0.15f && lightY < beside + 0.3f,
            "floats",
            "the light box is at " + num(lightY) + " m with the surface beside it at " + num(beside) + " (expected " +
                num(beside + 0.07f) + "), " + std::to_string(mostFloating) + " bodies pushed");
        result.check(
            heavyY < kHalf + 0.08f && heavyY > kHalf - 0.08f,
            "sinks",
            "the heavy box is at " + num(heavyY) + " m, on the bottom (expected " + num(kHalf) + ")");
    }
    result.check(
        run.medianWall < 16.7f,
        "frame",
        num(run.medianWall) + " ms, GPU " + num(run.medianGpu) + " ms, submit " + num(run.medianRecord) + " ms, p99 " +
            num(run.p99Wall));
    result.extra["gpuMs"] = run.medianGpu;

    if (const char* dump = std::getenv("MH_BENCH_DUMP"))
    {
        mh::Image shot;
        const bool wanted = renderer.requestPresentedCapture();
        session->frame(scene, kDt, true, nullptr);
        if (wanted && renderer.takePresentedCapture(shot) && !shot.empty())
        {
            const std::filesystem::path file = std::filesystem::path(dump) /
                (std::string(session->rendererName()) + "-t28-" + std::to_string(shot.width) + "x" +
                 std::to_string(shot.height) + ".rgba");
            if (std::FILE* out = std::fopen(file.string().c_str(), "wb"))
            {
                std::fwrite(shot.pixels.data(), 1, shot.pixels.size(), out);
                std::fclose(out);
            }
        }
    }
    session->onDraw = nullptr;
    return result;
}

CaseResult runT29(Session* session)
{
    CaseResult result;
    result.id = "T29";
    if (!needRenderer(session, result))
    {
        return result;
    }
    mh::RenderSystem& renderer = session->renderer();
    if (!renderer.compute())
    {
        result.check(true, "compute", "this backend does not compute on the GPU: nothing to measure");
        return result;
    }
    constexpr float kDt = 1.f / 60.f;
    constexpr float kHalf = 0.2f;
    constexpr float kFloor = -1.5f;

    mh::Scene scene;
    SceneExit guard{&scene, &renderer};
    scene.setPhysicsEnabled(true);
    if (const char* style = std::getenv("MH_BENCH_LIQUID_STYLE"))
    {
        if (std::string(style) == "toon")
        {
            scene.setVisualStyle(mh::VisualStyleId::Toon);
        }
    }
    mh::Material groundMaterial;
    prepareLit(groundMaterial);
    groundMaterial.setAlbedoColor({0.45f, 0.4f, 0.3f});
    mh::Material islandMaterial;
    prepareLit(islandMaterial);
    islandMaterial.setAlbedoColor({0.5f, 0.45f, 0.3f});
    mh::Material bodyMaterial;
    prepareLit(bodyMaterial);
    bodyMaterial.setAlbedoColor({0.7f, 0.2f, 0.15f});
    auto box = makeBox(0.f);
    addSun(scene, false);
    mh::vector3 eye{0.f, 7.f, 15.f};
    mh::vector3 pitchYaw{-28.f, 0.f, 0.f};
    if (const char* view = std::getenv("MH_BENCH_SWARM_VIEW"))
    {
        float values[5] = {eye.x, eye.y, eye.z, pitchYaw.x, pitchYaw.y};
        std::sscanf(view, "%f,%f,%f,%f,%f", &values[0], &values[1], &values[2], &values[3], &values[4]);
        eye = {values[0], values[1], values[2]};
        pitchYaw = {values[3], values[4], 0.f};
    }
    if (mh::Camera* camera = addCamera(scene, eye, 60.f, 300.f))
    {
        camera->node()->setEulerDegrees(pitchYaw);
    }

    // The bed of the lake, a metre and a half under the level, and an island that stands
    // half a metre out of the water.
    auto addStatic = [&](const char* name, const mh::vector3& at, const mh::vector3& half) {
        mh::Node* node = scene.createEmptyNode(&scene.root(), name);
        node->setPosition(at);
        mh::Collider* collider = scene.addCollider(node);
        collider->setShape(mh::ColliderShape::Box);
        collider->setHalfExtents(half);
    };
    addStatic("bed", {0.f, kFloor - 0.5f, 0.f}, {30.f, 0.5f, 30.f});
    addStatic("island", {4.f, -0.5f, 4.f}, {1.5f, 1.f, 1.5f});

    // Something wading through the water, and a light box dropped in it.
    mh::Node* waderNode = scene.createEmptyNode(&scene.root(), "wader");
    waderNode->setPosition({-6.f, 0.f, -3.f});
    mh::Collider* wader = scene.addCollider(waderNode);
    wader->setHeight(2.f);
    wader->setRadius(0.4f);
    wader->setShape(mh::ColliderShape::Capsule);
    wader->setMotionType(mh::MotionType::Kinematic);
    mh::Node* boxNode = scene.createEmptyNode(&scene.root(), "box");
    boxNode->setPosition({-5.f, 1.f, 5.f});
    mh::Collider* floating = scene.addCollider(boxNode);
    floating->setShape(mh::ColliderShape::Box);
    floating->setHalfExtents({kHalf, kHalf, kHalf});
    floating->setMotionType(mh::MotionType::Dynamic);
    floating->setMassOverride(300.f * 8.f * kHalf * kHalf * kHalf);

    mh::Node* waterNode = scene.createLiquidSurfaceNode(&scene.root(), "lake");
    mh::LiquidSurface* water = nullptr;
    for (const auto& object : waterNode->objects())
    {
        if (object && object->asLiquidSurface())
        {
            water = object->asLiquidSurface();
        }
    }
    if (!water)
    {
        result.check(false, "surface", "could not create the node");
        return result;
    }
    water->setExtents(10.f, 10.f);
    water->setCellSize(0.2f);

    const mh::Matrix4 bedWorld = mh::Matrix4::translation({0.f, kFloor - 0.5f, 0.f}) * mh::Matrix4::scale({60.f, 1.f, 60.f});
    const mh::Matrix4 islandWorld = mh::Matrix4::translation({4.f, -0.5f, 4.f}) * mh::Matrix4::scale({3.f, 2.f, 3.f});
    bool wading = false;
    float waded = 0.f;
    session->onDraw = [&]() {
        // Every frame: this is where the wader is moved.
        if (wading)
        {
            waded += 2.f * kDt;
            waderNode->setPosition({-6.f + waded, 0.f, -3.f});
        }
        renderer.drawMesh(*box, groundMaterial, bedWorld, 0, box->indexCount());
        renderer.drawMesh(*box, islandMaterial, islandWorld, 0, box->indexCount());
        renderer.drawMesh(
            *box, bodyMaterial, waderNode->worldMatrix() * mh::Matrix4::scale({0.8f, 2.f, 0.8f}), 0, box->indexCount());
        renderer.drawMesh(
            *box,
            bodyMaterial,
            boxNode->worldMatrix() * mh::Matrix4::scale({2.f * kHalf, 2.f * kHalf, 2.f * kHalf}),
            0,
            box->indexCount());
    };

    int gridX = 0;
    int gridZ = 0;
    std::vector<float> heights;
    const auto read = [&]() {
        for (int i = 0; i < 20 && !water->requestHeights(); ++i)
        {
            session->frame(scene, kDt, true, nullptr);
        }
        for (int i = 0; i < 200; ++i)
        {
            session->frame(scene, kDt, true, nullptr);
            if (water->takeHeights(heights))
            {
                water->gridSize(gridX, gridZ);
                return true;
            }
        }
        return false;
    };
    // The largest wave within a radius of a point of the map (anywhere with a radius under 0).
    const auto largest = [&](float x, float z, float radius) {
        float most = 0.f;
        for (int cz = 0; cz < gridZ; ++cz)
        {
            for (int cx = 0; cx < gridX; ++cx)
            {
                const float wx = -10.f + (static_cast<float>(cx) + 0.5f) * 0.2f;
                const float wz = -10.f + (static_cast<float>(cz) + 0.5f) * 0.2f;
                if (radius >= 0.f && (wx - x) * (wx - x) + (wz - z) * (wz - z) > radius * radius)
                {
                    continue;
                }
                const float h = heights[static_cast<std::size_t>(cz) * gridX + cx];
                most = std::max(most, h == h ? std::fabs(h) : 1.0e9f);
            }
        }
        return most;
    };

    // The wader stands still far from the box: the water round it is flat.
    for (int i = 0; i < 30; ++i)
    {
        session->frame(scene, kDt, true, nullptr);
    }
    const bool first = read();
    const float flat = first ? largest(-6.f, -3.f, 3.f) : 0.f;
    result.check(first && gridX == 100 && gridZ == 100 && flat < 0.005f, "calm", "largest wave " + num(flat * 100.f) + " cm beside the still body, grid of " + std::to_string(gridX) + " x " + std::to_string(gridZ));

    // It wades 8 m at 2 m/s. The frame is measured meanwhile.
    MeasureOptions options;
    options.warmup = 0;
    options.frames = 240;
    options.dt = kDt;
    options.onDraw = session->onDraw;
    wading = true;
    const TimedRun run = session->measure(scene, options);
    takeRun(result, run);
    wading = false;
    session->onDraw = options.onDraw;
    const bool wake = read();
    result.check(wake, "readback", wake ? "the heights came back from the GPU" : "the heights did not come back");
    if (wake)
    {
        const float behind = largest(-2.f, -3.f, 4.5f);
        const float everywhere = largest(0.f, 0.f, -1.f);
        const float island = largest(4.f, 4.f, 1.2f);
        result.check(
            behind > 0.02f && everywhere <= water->maxWave() + 0.001f,
            "wake",
            "wave of " + num(behind * 100.f) + " cm behind the body that wades 8 m; the largest in the lake, " +
                num(everywhere * 100.f) + " cm");
        float height = 0.f;
        const bool dryIsland = !water->surfaceHeight(4.f, 4.f, height);
        const bool outside = !water->surfaceHeight(12.f, 0.f, height);
        const bool wet = water->surfaceHeight(-8.f, 8.f, height);
        result.check(
            island == 0.f && dryIsland && outside && wet && std::fabs(height) < 0.3f &&
                std::fabs(water->depthAt(-8.f, 8.f) + kFloor) < 0.05f && water->depthAt(4.f, 4.f) == 0.f,
            "shore",
            std::string("the island ") + (dryIsland && island == 0.f ? "is dry" : "has water") + ", outside the rectangle " +
                (outside ? "there is no water" : "there is water") + ", depth of " + num(water->depthAt(-8.f, 8.f)) + " m in the lake");

        // The picture, with the wake on it.
        mh::Image shot;
        const bool wanted = renderer.requestPresentedCapture();
        session->frame(scene, kDt, true, nullptr);
        const bool taken = wanted && renderer.takePresentedCapture(shot) && !shot.empty();
        int blue = 0;
        if (taken)
        {
            for (std::size_t i = 0; i + 3 < shot.pixels.size(); i += 4)
            {
                if (shot.pixels[i + 2] > shot.pixels[i] + 30)
                {
                    ++blue;
                }
            }
        }
        const int pixels = taken ? shot.width * shot.height : 0;
        result.check(taken && blue > pixels / 10, "image", std::to_string(blue) + " pixels of the water's colour of " + std::to_string(pixels));
        const char* dump = std::getenv("MH_BENCH_DUMP");
        if (dump && taken)
        {
            const std::filesystem::path file = std::filesystem::path(dump) /
                (std::string(session->rendererName()) + "-t29-" + std::to_string(shot.width) + "x" +
                 std::to_string(shot.height) + ".rgba");
            if (std::FILE* out = std::fopen(file.string().c_str(), "wb"))
            {
                std::fwrite(shot.pixels.data(), 1, shot.pixels.size(), out);
                std::fclose(out);
            }
        }

        // Left alone, the lake calms down. The box is afloat by now.
        int mostFloating = 0;
        for (int i = 0; i < 20 * 60; ++i)
        {
            session->frame(scene, kDt, true, nullptr);
            mostFloating = std::max(mostFloating, water->floatingCount());
        }
        const bool calm = read();
        const float later = calm ? largest(-2.f, -3.f, 4.5f) : 1.f;
        result.check(calm && later < 0.25f * behind, "calms down", "wave of " + num(later * 100.f) + " cm 20 s later (it was " + num(behind * 100.f) + ")");
        const float boxY = boxNode->worldMatrix().m[13];
        // A third as dense as water: its middle is 7 cm over the level.
        result.check(
            mostFloating >= 1 && boxY > -0.1f && boxY < 0.25f,
            "floats",
            "the light box is at " + num(boxY) + " m with the level at 0 (expected 0.07), " + std::to_string(mostFloating) +
                " bodies pushed");

        // A splash far from everything: a ring leaves from it.
        water->splash({6.f, 0.f, -6.f}, 0.8f, 3.f);
        for (int i = 0; i < 30; ++i)
        {
            session->frame(scene, kDt, true, nullptr);
        }
        const bool ring = read();
        const float thrown = ring ? largest(6.f, -6.f, 3.f) : 0.f;
        result.check(ring && thrown > 0.01f, "splash", "wave of " + num(thrown * 100.f) + " cm half a second later");
    }
    result.check(
        run.medianWall < 16.7f,
        "frame",
        num(run.medianWall) + " ms, GPU " + num(run.medianGpu) + " ms, submit " + num(run.medianRecord) + " ms, p99 " +
            num(run.p99Wall));
    result.extra["gpuMs"] = run.medianGpu;
    session->onDraw = nullptr;
    return result;
}

CaseResult runT30(Session* session)
{
    CaseResult result;
    result.id = "T30";
    if (!needRenderer(session, result))
    {
        return result;
    }
    mh::RenderSystem& renderer = session->renderer();
    constexpr float kDt = 1.f / 60.f;

    // Black with a white flash for the first eighth of each second (Engine/tests/data).
    mh::VideoStream video;
    if (!video.open(std::string(MH_SOURCE_DIR) + "/Engine/tests/data/flash.mpg"))
    {
        result.check(false, "open", "flash.mpg does not open");
        return result;
    }
    video.setMuted(true);
    mh::Texture* texture = video.texture(renderer);
    result.check(
        texture && texture->width() == 64 && texture->height() == 48,
        "texture",
        texture ? std::to_string(texture->width()) + "x" + std::to_string(texture->height()) : std::string("no texture"));
    if (!texture)
    {
        return result;
    }

    mh::Scene scene;
    SceneExit guard{&scene, &renderer};
    addSun(scene, false);
    addCamera(scene, {0.f, 0.f, 2.5f}, 60.f, 50.f);

    // A lit square facing the camera with the video on it, and the right fifth of the
    // screen as a UI quad with it too.
    mh::Mesh screen;
    {
        std::vector<mh::Vertex> vertices(4);
        const float corner[4][2] = {{-1.f, -1.f}, {1.f, -1.f}, {1.f, 1.f}, {-1.f, 1.f}};
        const float uv[4][2] = {{0.f, 1.f}, {1.f, 1.f}, {1.f, 0.f}, {0.f, 0.f}};
        for (int i = 0; i < 4; ++i)
        {
            mh::Vertex& v = vertices[static_cast<std::size_t>(i)];
            v.position = {corner[i][0], corner[i][1], 0.f};
            v.normal = {0.f, 0.f, 1.f};
            v.tangent = {1.f, 0.f, 0.f};
            v.bitangentSign = 1.f;
            v.texCoord = {uv[i][0], uv[i][1]};
        }
        screen.setVertices(std::move(vertices));
        screen.setIndices({0u, 1u, 2u, 0u, 2u, 3u});
        screen.addSubMesh({"", 0, screen.indexCount()});
    }
    mh::Material material;
    prepareLit(material);
    material.setAlbedo(texture);
    mh::Mesh panel;
    {
        std::vector<mh::Vertex> vertices(4);
        const float corner[4][2] = {{0.8f, 0.f}, {1.f, 0.f}, {1.f, 1.f}, {0.8f, 1.f}};
        for (int i = 0; i < 4; ++i)
        {
            mh::Vertex& v = vertices[static_cast<std::size_t>(i)];
            v.position = {corner[i][0], corner[i][1], 0.f};
            v.texCoord = {i == 1 || i == 2 ? 1.f : 0.f, i >= 2 ? 0.f : 1.f};
            v.color = {1.f, 1.f, 1.f};
        }
        panel.setVertices(std::move(vertices));
        panel.setIndices({0u, 1u, 2u, 0u, 2u, 3u});
    }
    const mh::Matrix4 uiProjection = mh::Matrix4::ortho(0.f, 1.f, 0.f, 1.f, -1.f, 1.f);
    session->onDraw = [&]() {
        renderer.drawMesh(screen, material, mh::Matrix4::identity(), 0, screen.indexCount());
        renderer.drawUi(panel, texture, uiProjection, nullptr);
    };

    // Brightness of the square's middle and of the UI strip, from a frame drawn after the
    // texture was brought up to date.
    struct Shot
    {
        bool taken = false;
        int square = 0;
        int strip = 0;
    };
    const auto shoot = [&]() {
        Shot shot;
        for (int i = 0; i < 3; ++i)
        {
            session->frame(scene, kDt, true, nullptr);
        }
        mh::Image image;
        const bool asked = renderer.requestPresentedCapture();
        session->frame(scene, kDt, true, nullptr);
        if (!asked || !renderer.takePresentedCapture(image) || image.empty())
        {
            return shot;
        }
        const auto at = [&](float fx, float fy) {
            const int x = std::clamp(static_cast<int>(fx * image.width), 0, image.width - 1);
            const int y = std::clamp(static_cast<int>(fy * image.height), 0, image.height - 1);
            const std::uint8_t* p = image.pixels.data() + (static_cast<std::size_t>(y) * image.width + x) * 4u;
            return (p[0] + p[1] + p[2]) / 3;
        };
        if (const char* dump = std::getenv("MH_BENCH_DUMP"))
        {
            static int index = 0;
            mh::saveImage(
                std::filesystem::path(dump) /
                    (session->rendererName() + "-t30-" + std::to_string(index++) + ".png"),
                image);
        }
        shot.taken = true;
        shot.square = at(0.45f, 0.5f);
        shot.strip = at(0.9f, 0.5f);
        return shot;
    };
    const auto describe = [](const Shot& shot) {
        return shot.taken ? "square " + std::to_string(shot.square) + ", UI " + std::to_string(shot.strip)
                          : std::string("no capture");
    };

    const Shot white = shoot();
    video.play();
    video.update(0.5f);
    video.texture(renderer);
    const Shot black = shoot();
    video.seek(1.0);
    video.texture(renderer);
    const Shot again = shoot();
    session->onDraw = nullptr;

    result.check(white.taken && white.square > black.square + 60 && white.strip > 200, "first frame", describe(white));
    result.check(black.taken && black.strip < 40, "half a second", describe(black));
    result.check(again.taken && again.square > black.square + 60 && again.strip > 200, "jump to 1 s", describe(again));
    result.extra["frameSerial"] = static_cast<double>(video.frameSerial());
    video.releaseTexture();
    return result;
}

// Rag dolls of a swarm: a blast kills a crowd beside a wall, and the dead fly, tumble, land
// and are gone, all on the GPU.
CaseResult runT32(Session* session)
{
    CaseResult result;
    result.id = "T32";
    if (!needRenderer(session, result))
    {
        return result;
    }
    mh::RenderSystem& renderer = session->renderer();
    if (!renderer.compute())
    {
        result.check(true, "compute", "this backend does not compute on the GPU: nothing to measure");
        return result;
    }
    using DollRig = mh::SwarmRagdollRig;
    // MH_BENCH_DOLL_COUNT: fewer, to look at them one by one (the checks expect the 3000).
    const int kCount = std::getenv("MH_BENCH_DOLL_COUNT") ? std::max(64, std::atoi(std::getenv("MH_BENCH_DOLL_COUNT"))) : 3000;
    constexpr int kDolls = 2048;
    constexpr float kDt = 1.f / 60.f;
    constexpr float kWallX = 8.f;
    constexpr float kWallHeight = 3.f;
    constexpr float kWallHalfThick = 0.5f;
    constexpr float kCorpse = 6.f;
    const mh::vector3 kBlast{-2.f, 0.3f, 0.f};
    const std::filesystem::path dir = std::filesystem::temp_directory_path() / "mh-bench" / "t32";
    std::error_code ec;
    std::filesystem::remove_all(dir, ec);
    std::filesystem::create_directories(dir, ec);
    const Rig rig = makeHumanoidRig(dir);
    DollRig doll;
    std::string why;
    if (!mh::buildSwarmRagdollRig(*rig.mesh, doll, &why))
    {
        result.check(false, "skeleton", "the test humanoid gives no doll: " + why);
        return result;
    }

    mh::Scene scene;
    SceneExit guard{&scene, &renderer};
    scene.setPhysicsEnabled(true);
    mh::Material wallMaterial;
    prepareLit(wallMaterial);
    wallMaterial.setAlbedoColor({0.55f, 0.35f, 0.25f});
    mh::Material groundMaterial;
    prepareLit(groundMaterial);
    groundMaterial.setAlbedoColor({0.3f, 0.34f, 0.3f});
    auto box = makeBox(0.f);
    addSun(scene, false);
    mh::vector3 eye{-2.f, 9.f, 22.f};
    mh::vector3 pitchYaw{-22.f, 0.f, 0.f};
    if (const char* view = std::getenv("MH_BENCH_SWARM_VIEW"))
    {
        float values[5] = {eye.x, eye.y, eye.z, pitchYaw.x, pitchYaw.y};
        std::sscanf(view, "%f,%f,%f,%f,%f", &values[0], &values[1], &values[2], &values[3], &values[4]);
        eye = {values[0], values[1], values[2]};
        pitchYaw = {values[3], values[4], 0.f};
    }
    if (mh::Camera* camera = addCamera(scene, eye, 60.f, 600.f))
    {
        camera->node()->setEulerDegrees(pitchYaw);
    }
    // The ground, its top at 0, and a wall across the map on the side the crowd walks to.
    mh::Node* groundNode = scene.createEmptyNode(&scene.root(), "ground");
    groundNode->setPosition({0.f, -0.5f, 0.f});
    mh::Collider* ground = scene.addCollider(groundNode);
    ground->setShape(mh::ColliderShape::Box);
    ground->setHalfExtents({60.f, 0.5f, 50.f});
    mh::Node* wallNode = scene.createEmptyNode(&scene.root(), "wall");
    wallNode->setPosition({kWallX, kWallHeight * 0.5f, 0.f});
    mh::Collider* wall = scene.addCollider(wallNode);
    wall->setShape(mh::ColliderShape::Box);
    wall->setHalfExtents({kWallHalfThick, kWallHeight * 0.5f, 50.f});

    mh::Node* swarmNode = scene.createSwarmNode(&scene.root(), "swarm");
    swarmNode->setPosition({0.f, 10.f, 0.f});
    mh::Swarm* swarm = nullptr;
    for (const auto& object : swarmNode->objects())
    {
        swarm = object && object->asSwarm() ? object->asSwarm() : swarm;
    }
    if (!swarm)
    {
        result.check(false, "swarm", "could not create the node");
        return result;
    }
    swarm->setExtents({40.f, 12.f, 30.f});
    swarm->setCapacity(kCount);
    swarm->setAgentRadius(0.3f);
    swarm->setGoal({30.f, 0.f, 0.f});
    swarm->setCorpseSeconds(kCorpse);
    swarm->setModelMesh(rig.mesh.get());
    swarm->setModel("", rig.clipFile.string(), "");
    swarm->setPoseCount(8);
    swarm->setModelYaw(90.f);
    swarm->setSizeVariation(0.1f);
    swarm->setDrawDistance(500.f);
    swarm->setRagdolls(kDolls);
    mh::SwarmSpawn batch;
    batch.center = {-6.f, 0.f, 0.f};
    batch.halfSize = {10.f, 0.f, 12.f};
    batch.count = kCount;
    swarm->setInitialSpawns({batch});

    const mh::Matrix4 groundWorld = mh::Matrix4::translation({0.f, -0.5f, 0.f}) * mh::Matrix4::scale({120.f, 1.f, 100.f});
    const mh::Matrix4 wallWorld = mh::Matrix4::translation({kWallX, kWallHeight * 0.5f, 0.f}) *
                                  mh::Matrix4::scale({kWallHalfThick * 2.f, kWallHeight, 100.f});
    session->onDraw = [&]() {
        renderer.drawMesh(*box, groundMaterial, groundWorld, 0, box->indexCount());
        renderer.drawMesh(*box, wallMaterial, wallWorld, 0, box->indexCount());
    };
    for (int i = 0; i < 90; ++i)
    {
        session->frame(scene, kDt, true, nullptr);
    }

    // What the GPU has: the agents and the dolls, some frames after they are asked for.
    struct Seen
    {
        bool arrived = false;
        int dollAgents = 0;   // agents that are a rag doll
        int deadPlain = 0;    // dead and not one
        int active = 0;       // dolls in use
        int mismatched = 0;   // a doll whose agent does not point back at it
        int broken = 0;       // a point that is no number or is out of the box
        int stretched = 0;    // dolls with a stick more than a fifth off its length
        int torn = 0;         // dolls with a stick more than three fifths off
        int under = 0;        // points under the ground
        int inWall = 0;       // points inside the wall
        float worstStick = 0.f;
        float meanHips = 0.f;
        float highest = 0.f;
        float meanFar = 0.f;  // of the hips from the blast, on the ground
        float meanSpeed = 0.f;
        int beyondWall = 0;   // dolls whose hips are past the wall
        int moving = 0;       // dolls whose points go faster than half a metre a second
        int drawn = 0;        // dolls with a copy of their pelvis to draw
        int pieces = 0;       // copies of a piece, all pieces and levels
        int unmatched = 0;    // copies whose matrix is no doll's for that piece
        int far = 0;          // dolls drawn with their coarse triangles
    };
    const auto look = [&]() {
        Seen seen;
        std::vector<mh::SwarmAgent> agents;
        std::vector<float> dolls;
        bool gotAgents = false;
        bool gotDolls = false;
        bool askedAgents = false;
        bool askedDolls = false;
        bool gotDraws = false;
        bool askedDraws = false;
        std::vector<float> copies;
        std::vector<std::uint32_t> runs;
        // All of the same frame: asked together, before anything else moves.
        for (int i = 0; i < 300 && !(gotAgents && gotDolls && gotDraws); ++i)
        {
            askedAgents = askedAgents || swarm->requestAgents();
            askedDolls = askedDolls || swarm->requestRagdolls();
            askedDraws = askedDraws || swarm->requestRagdollDraws();
            session->frame(scene, kDt, true, nullptr);
            gotAgents = gotAgents || (askedAgents && swarm->takeAgents(agents));
            gotDolls = gotDolls || (askedDolls && swarm->takeRagdolls(dolls));
            gotDraws = gotDraws || (askedDraws && swarm->takeRagdollDraws(copies, runs));
        }
        seen.arrived = gotAgents && gotDolls && gotDraws;
        if (!seen.arrived)
        {
            return seen;
        }
        for (const mh::SwarmAgent& agent : agents)
        {
            seen.dollAgents += agent.alive > 2.5f ? 1 : 0;
            seen.deadPlain += agent.alive > 1.5f && agent.alive < 2.5f ? 1 : 0;
        }
        const int words = mh::Swarm::kRagdollWords;
        const std::size_t count = dolls.size() / static_cast<std::size_t>(words * 4);
        // What each doll in use should be drawn as, piece by piece.
        std::vector<mh::Matrix4> expected;
        for (std::size_t d = 0; d < count; ++d)
        {
            const float* at = &dolls[d * static_cast<std::size_t>(words) * 4];
            if (at[0] < 0.5f)
            {
                continue;
            }
            ++seen.active;
            const std::size_t owner = static_cast<std::size_t>(at[0]) - 1;
            // (The agents were read a frame apart from the dolls at most: who owns what does
            // not change that fast, only while they die.)
            if (owner >= agents.size() || agents[owner].alive < 2.5f || static_cast<std::size_t>(agents[owner].walked) != d)
            {
                ++seen.mismatched;
            }
            const float size = at[2];
            mh::vector3 points[DollRig::kParticles];
            float speed = 0.f;
            for (int p = 0; p < DollRig::kParticles; ++p)
            {
                const float* now = at + (1 + p) * 4;
                const float* was = at + (16 + p) * 4;
                points[p] = {now[0], now[1], now[2]};
                const mh::vector3 moved{now[0] - was[0], now[1] - was[1], now[2] - was[2]};
                speed += moved.length() / (kDt * 0.5f);
                const bool number = std::isfinite(now[0]) && std::isfinite(now[1]) && std::isfinite(now[2]);
                if (!number || std::fabs(now[0]) > 40.5f || std::fabs(now[2]) > 30.5f || now[1] > 22.5f)
                {
                    ++seen.broken;
                    continue;
                }
                if (now[1] < doll.radius * size - 0.06f)
                {
                    ++seen.under;
                }
                if (std::fabs(now[0] - kWallX) < kWallHalfThick - 0.1f && now[1] < kWallHeight - 0.4f)
                {
                    ++seen.inWall;
                }
            }
            seen.meanSpeed += speed / static_cast<float>(DollRig::kParticles);
            seen.moving += speed / static_cast<float>(DollRig::kParticles) > 0.5f ? 1 : 0;
            if (std::getenv("MH_BENCH_DOLL_LOOK") && speed / static_cast<float>(DollRig::kParticles) > 0.5f && seen.moving <= 12)
            {
                float vy = 0.f;
                float vx = 0.f;
                for (int p = 0; p < DollRig::kParticles; ++p)
                {
                    vy += std::fabs(at[(1 + p) * 4 + 1] - at[(16 + p) * 4 + 1]) / (kDt * 0.5f);
                    vx += std::fabs(at[(1 + p) * 4] - at[(16 + p) * 4]) / (kDt * 0.5f);
                }
                std::printf("doll %d: hips %.2f %.2f %.2f, head y %.2f, speed %.2f (x %.2f, y %.2f)\n", static_cast<int>(d), points[0].x, points[0].y, points[0].z, points[2].y, speed / 15.f, vx / 15.f, vy / 15.f);
            }
            float worst = 0.f;
            for (const DollRig::Stick& stick : doll.sticks)
            {
                const float have = (points[stick.a] - points[stick.b]).length();
                worst = std::max(worst, std::fabs(have - stick.length * size) / (stick.length * size));
            }
            seen.worstStick = std::max(seen.worstStick, worst);
            seen.stretched += worst > 0.2f ? 1 : 0;
            seen.torn += worst > 0.6f ? 1 : 0;
            expected.resize(expected.size() + DollRig::kSegments);
            mh::swarmRagdollSegments(doll, points, size, &expected[expected.size() - DollRig::kSegments]);
            const mh::vector3 hips = points[DollRig::Hips];
            seen.meanHips += hips.y;
            seen.highest = std::max(seen.highest, hips.y);
            if (std::getenv("MH_BENCH_DOLL_HIGH") && hips.y > 3.4f)
            {
                // The dolls that are high up: where, how spread, and how fast each way.
                float lo = 1e9f, hi = -1e9f, mx = -1e9f, vy = 0.f, vx = 0.f;
                for (int p = 0; p < DollRig::kParticles; ++p)
                {
                    lo = std::min(lo, points[p].y);
                    hi = std::max(hi, points[p].y);
                    mx = std::max(mx, points[p].x);
                    vy += (at[(1 + p) * 4 + 1] - at[(16 + p) * 4 + 1]) / (kDt * 0.5f) / 15.f;
                    vx += (at[(1 + p) * 4] - at[(16 + p) * 4]) / (kDt * 0.5f) / 15.f;
                }
                std::printf("HIGH doll %d hips %.2f %.2f %.2f pts y %.2f..%.2f maxx %.2f vx %.2f vy %.2f\n", static_cast<int>(d), hips.x, hips.y, hips.z, lo, hi, mx, vx, vy);
            }
            seen.meanFar += std::sqrt((hips.x - kBlast.x) * (hips.x - kBlast.x) + (hips.z - kBlast.z) * (hips.z - kBlast.z));
            seen.beyondWall += hips.x > kWallX + kWallHalfThick ? 1 : 0;
        }
        // What the GPU made of them to draw: every copy of a piece is some doll's, as the
        // CPU works it out from that doll's points.
        const std::size_t per = static_cast<std::size_t>(swarm->ragdollRun());
        for (std::size_t r = 0; r < runs.size() && per > 0; ++r)
        {
            const std::size_t piece = r % DollRig::kSegments;
            const std::size_t level = (r / DollRig::kSegments) % 2;
            const std::size_t have = std::min<std::size_t>(runs[r], per);
            seen.pieces += static_cast<int>(have);
            seen.drawn += piece == 0 ? static_cast<int>(have) : 0;
            seen.far += piece == 0 && level == 1 ? static_cast<int>(have) : 0;
            for (std::size_t i = 0; i < have; ++i)
            {
                const float* copy = &copies[(r * per + i) * 16];
                bool matched = false;
                for (std::size_t d = 0; !matched && d * DollRig::kSegments < expected.size(); ++d)
                {
                    const mh::Matrix4& want = expected[d * DollRig::kSegments + piece];
                    if (std::fabs(want.m[12] - copy[12]) > 0.02f || std::fabs(want.m[13] - copy[13]) > 0.02f ||
                        std::fabs(want.m[14] - copy[14]) > 0.02f)
                    {
                        continue;
                    }
                    matched = true;
                    for (int k = 0; k < 12; ++k)
                    {
                        matched = matched && std::fabs(want.m[k] - copy[k]) < 0.02f;
                    }
                }
                seen.unmatched += matched ? 0 : 1;
            }
        }
        if (seen.active > 0)
        {
            const float n = static_cast<float>(seen.active);
            seen.meanHips /= n;
            seen.meanFar /= n;
            seen.meanSpeed /= n;
        }
        return seen;
    };
    const auto text = [](float value) {
        char buffer[32];
        std::snprintf(buffer, sizeof(buffer), "%.2f", static_cast<double>(value));
        return std::string(buffer);
    };

    // MH_BENCH_DUMP names a folder: the frame is left there as raw RGBA.
    const auto dumpShot = [&](const char* tag) {
        const char* dump = std::getenv("MH_BENCH_DUMP");
        if (!dump)
        {
            return;
        }
        mh::Image shot;
        const bool wanted = renderer.requestPresentedCapture();
        session->frame(scene, kDt, true, nullptr);
        if (wanted && renderer.takePresentedCapture(shot) && !shot.empty())
        {
            const std::filesystem::path file = std::filesystem::path(dump) /
                (std::string(session->rendererName()) + "-" + tag + std::to_string(shot.width) + "x" +
                 std::to_string(shot.height) + ".rgba");
            if (std::FILE* out = std::fopen(file.string().c_str(), "wb"))
            {
                std::fwrite(shot.pixels.data(), 1, shot.pixels.size(), out);
                std::fclose(out);
            }
        }
    };

    // Nobody has died: no doll is in use.
    const Seen before = look();
    result.check(
        before.arrived && before.active == 0 && before.dollAgents == 0,
        "before",
        std::to_string(before.active) + " dolls in use with nobody dead");

    // The blast, and the frames while they fly, timed.
    swarm->blast(kBlast, 7.f, 1000.f, 14.f, 0.9f);
    MeasureOptions options;
    options.warmup = 6;
    options.frames = 30;
    options.dt = kDt;
    options.onDraw = session->onDraw;
    const TimedRun run = session->measure(scene, options);
    takeRun(result, run);
    session->onDraw = options.onDraw;
    std::vector<mh::SwarmEvent> events;
    swarm->takeEvents(events);

    const Seen flying = look();
    dumpShot("t32-air-");
    for (int i = 0; i < 30; ++i)
    {
        session->frame(scene, kDt, true, nullptr);
        swarm->takeEvents(events);
    }
    int deaths = 0;
    float diedFar = 0.f;
    for (const mh::SwarmEvent& event : events)
    {
        if (event.kind == mh::SwarmEvent::Kind::Death)
        {
            ++deaths;
            diedFar += std::sqrt((event.position.x - kBlast.x) * (event.position.x - kBlast.x) +
                                 (event.position.z - kBlast.z) * (event.position.z - kBlast.z));
        }
    }
    diedFar = deaths > 0 ? diedFar / static_cast<float>(deaths) : 0.f;
    result.check(
        flying.arrived && deaths > 200 && deaths <= kDolls && flying.active == deaths && flying.dollAgents == deaths &&
            flying.deadPlain == 0 && flying.mismatched == 0,
        "dolls",
        std::to_string(deaths) + " dead, " + std::to_string(flying.active) + " dolls in use, " +
            std::to_string(flying.dollAgents) + " agents with a doll, " + std::to_string(flying.deadPlain) +
            " dead without one, " + std::to_string(flying.mismatched) + " mismatched");
    result.check(
        // A doll that meets the wall at speed stretches for a moment while the point that hit
        // holds the rest back: a few, and not by much.
        flying.arrived && flying.broken == 0 && flying.torn == 0 && flying.stretched * 100 <= flying.active && flying.under == 0 &&
            flying.inWall == 0,
        "en el aire",
        std::to_string(flying.broken) + " broken points, " + std::to_string(flying.stretched) +
            " stretched dolls (the worst stick, " + text(flying.worstStick * 100.f) + "% off), " +
            std::to_string(flying.under) + " points under the floor, " + std::to_string(flying.inWall) + " inside the wall");
    // Drawn: every doll in sight in its eleven pieces, each piece where its points say.
    result.check(
        flying.arrived && flying.drawn > deaths / 2 && flying.drawn <= flying.active &&
            flying.pieces == flying.drawn * DollRig::kSegments && flying.unmatched == 0,
        "drawn in the air",
        std::to_string(flying.drawn) + " dolls of " + std::to_string(flying.active) + " in view (" +
            std::to_string(flying.far) + " from afar), " + std::to_string(flying.pieces) + " pieces, " +
            std::to_string(flying.unmatched) + " that belong to no doll");
    // Thrown: up, above where hips stand (about a metre), and away from the blast.
    result.check(
        flying.arrived && flying.highest > 3.f && flying.meanFar > diedFar + 1.f,
        "thrown",
        "hips at " + text(flying.meanHips) + " m on average and " + text(flying.highest) + " m the highest; at " +
            text(flying.meanFar) + " m from the blast, they died at " + text(diedFar));

    // Four and a half seconds after the blast (the highest fly two and a half): down, still,
    // whole, none inside the wall.
    for (int i = 0; i < 195; ++i)
    {
        session->frame(scene, kDt, true, nullptr);
    }
    const Seen lying = look();
    result.check(
        lying.arrived && lying.active == deaths && lying.broken == 0 && lying.stretched == 0 && lying.under == 0 &&
            lying.inWall == 0 && lying.meanHips < 0.6f && lying.meanSpeed < 0.6f,
        "on the ground",
        std::to_string(lying.active) + " dolls, hips at " + text(lying.meanHips) + " m, " + text(lying.meanSpeed) +
            " m/s on average and " + std::to_string(lying.moving) + " moving; " + std::to_string(lying.stretched) + " stretched (the worst stick, " +
            text(lying.worstStick * 100.f) + "% off), " + std::to_string(lying.under) + " points under the floor, " +
            std::to_string(lying.inWall) + " inside the wall, " + std::to_string(lying.beyondWall) + " went over the wall");
    result.check(
        lying.arrived && lying.drawn > deaths / 2 && lying.pieces == lying.drawn * DollRig::kSegments && lying.unmatched == 0,
        "drawn on the ground",
        std::to_string(lying.drawn) + " dolls of " + std::to_string(lying.active) + " in view, " +
            std::to_string(lying.pieces) + " pieces, " + std::to_string(lying.unmatched) + " that belong to no doll");

    dumpShot("t32-");

    // After the seconds a corpse lies: every doll is free and its agent's slot too.
    for (int i = 0; i < static_cast<int>(kCorpse * 60.f); ++i)
    {
        session->frame(scene, kDt, true, nullptr);
    }
    const Seen after = look();
    result.check(
        after.arrived && after.active == 0 && after.dollAgents == 0 && after.deadPlain == 0,
        "after",
        std::to_string(after.active) + " dolls in use and " + std::to_string(after.dollAgents + after.deadPlain) +
            " dead, after " + text(kCorpse) + " s");

    // Killed where they stand against the wall, with nothing that throws them: they drop
    // there. None goes up the wall: a point that starts inside it, an arm of one that died
    // leaning on it, is put out to the side and not on top.
    for (int i = 0; i < 300; ++i)
    {
        session->frame(scene, kDt, true, nullptr);
    }
    swarm->takeEvents(events);
    events.clear();
    swarm->damageCapsule({kWallX - 1.f, 1.f, -14.f}, {kWallX - 1.f, 1.f, 14.f}, 1.2f, 1000.f);
    float wallHighest = 0.f;
    int wallDolls = 0;
    int wallInside = 0;
    for (int round = 0; round < 6; ++round)
    {
        for (int i = 0; i < 6; ++i)
        {
            session->frame(scene, kDt, true, nullptr);
            swarm->takeEvents(events);
        }
        const Seen leaning = look();
        swarm->takeEvents(events);
        if (std::getenv("MH_BENCH_DOLL_HIGH"))
        {
            std::printf("WALL round %d: highest hips %.2f, %d dolls\n", round, leaning.highest, leaning.active);
        }
        wallHighest = std::max(wallHighest, leaning.highest);
        wallDolls = std::max(wallDolls, leaning.active);
        wallInside = std::max(wallInside, leaning.inWall);
    }
    // The crowd pressed on the wall stands on its own heads: how high the highest died.
    float diedTop = 0.f;
    for (const mh::SwarmEvent& event : events)
    {
        diedTop = event.kind == mh::SwarmEvent::Kind::Death ? std::max(diedTop, event.position.y) : diedTop;
    }
    result.check(
        wallDolls > 20 && wallHighest < diedTop + 1.5f && wallInside == 0,
        "dead by the wall",
        std::to_string(wallDolls) + " dolls; the highest hips at " + text(wallHighest) +
            " m, and the one that died highest was at " + text(diedTop) + " m; " +
            std::to_string(wallInside) + " points inside the wall");
    for (int i = 0; i < static_cast<int>(kCorpse * 60.f); ++i)
    {
        session->frame(scene, kDt, true, nullptr);
    }

    // Fewer dolls than dead: the ring gives each to the last that asked, and no doll is
    // shared; those that lost theirs are dead with none.
    swarm->setRagdolls(64);
    swarm->blast({kWallX - 3.f, 0.3f, 0.f}, 7.f, 1000.f, 10.f, 0.8f);
    for (int i = 0; i < 40; ++i)
    {
        session->frame(scene, kDt, true, nullptr);
    }
    const Seen few = look();
    result.check(
        few.arrived && few.active > 0 && few.active <= 64 && few.dollAgents >= few.active && few.broken == 0 &&
            few.stretched == 0 && few.mismatched == 0,
        "few dolls",
        std::to_string(few.active) + " dolls in use of 64 for " + std::to_string(few.dollAgents) + " dead, " +
            std::to_string(few.mismatched) + " mismatched");

    // An attack with its clip, on the real model: those that reach a target at the wall are
    // drawn in the attack's poses, in bins of their own, and the rest as before.
    for (int i = 0; i < static_cast<int>(kCorpse * 60.f); ++i)
    {
        session->frame(scene, kDt, true, nullptr);
    }
    const auto drawnNow = [&](mh::SwarmDrawn& drawn) {
        bool asked = false;
        for (int i = 0; i < 300; ++i)
        {
            asked = asked || swarm->requestDrawn();
            session->frame(scene, kDt, true, nullptr);
            if (asked && swarm->takeDrawn(drawn))
            {
                return true;
            }
        }
        return false;
    };
    mh::SwarmDrawn walkingOnly;
    const bool gotWalking = drawnNow(walkingOnly);
    swarm->setAgentDamage(10.f);
    swarm->setAttackSeconds(0.6f);
    swarm->setAttackClip(rig.clipFile.string());
    const int gate = swarm->addTarget({kWallX - 1.5f, 1.f, -14.f}, {kWallX - 1.5f, 1.f, 14.f}, 1.5f);
    for (int i = 0; i < 240; ++i)
    {
        session->frame(scene, kDt, true, nullptr);
    }
    mh::SwarmDrawn attacking;
    const bool gotAttacking = drawnNow(attacking);
    const int atGate = swarm->targetAttackers(gate);
    const float gateDamage = swarm->takeTargetDamage(gate);
    dumpShot("t32-attack-");
    swarm->removeTarget(gate);
    result.check(
        gotWalking && gotAttacking && gate >= 0 && walkingOnly.striking == 0 && attacking.draws > walkingOnly.draws &&
            atGate > 5 && attacking.striking > 5 && attacking.striking <= attacking.total && gateDamage > 0.f,
        "attack with their clip",
        std::to_string(atGate) + " at the target, " + std::to_string(attacking.striking) + " of " + std::to_string(attacking.total) +
            " drawn in the attack pose (before " + std::to_string(walkingOnly.striking) + "), " + std::to_string(attacking.draws) +
            " drawn against " + std::to_string(walkingOnly.draws) + ", " + text(gateDamage) + " damage");
    session->onDraw = nullptr;
    return result;
}

// The dungeon builder with real meshes: what a level repeats drawn as copies, a level of
// tiles on the floor with no node a tile, and how long the navigation mesh of a large level
// takes to bake.
CaseResult runT34(Session* session)
{
    CaseResult result;
    result.id = "T34";
    if (!needRenderer(session, result))
    {
        return result;
    }
    mh::RenderSystem& renderer = session->renderer();
    namespace fs = std::filesystem;
    const fs::path dir = fs::temp_directory_path() / "mh-bench" / "t34";
    std::error_code ec;
    fs::remove_all(dir, ec);
    fs::create_directories(dir / "Content", ec);
    fs::create_directories(dir / "prefabs", ec);
    const auto write = [&](const char* relative, const std::string& text) {
        std::ofstream out(dir / relative, std::ios::binary | std::ios::trunc);
        out << text;
    };
    auto box = makeBox(0.f);
    const bool wroteMesh = mh::writeMeshBinary(*box, dir / "Content" / "box.mhmesh");
    write("project.json", R"({"scenes":["scene.json"],"startupScene":"scene.json","assets":[
        {"id":"BoxMesh","type":"mesh","file":"Content/box.mhmesh"},
        {"id":"Room","type":"prefab","file":"prefabs/Room.json"},
        {"id":"TileWall","type":"prefab","file":"prefabs/TileWall.json"},
        {"id":"TileLamp","type":"prefab","file":"prefabs/TileLamp.json"}]})");
    // A room a cell of 4 m: a slab for a floor, a pillar, and a door on each side.
    write("prefabs/Room.json", R"({"name":"Room","children":[
        {"name":"Door N","position":[0,0,2]},{"name":"Door E","position":[2,0,0]},
        {"name":"Door S","position":[0,0,-2]},{"name":"Door W","position":[-2,0,0]},
        {"name":"Slab","position":[0,-0.1,0],"scale":[3.8,0.2,3.8],"objects":[{"type":"mesh","id":"BoxMesh"}]},
        {"name":"Pillar","position":[1.4,1,1.4],"scale":[0.4,2,0.4],"objects":[{"type":"mesh","id":"BoxMesh"}]}]})");
    // A wall tile that is nothing but a mesh, and one with a light in it.
    write("prefabs/TileWall.json", R"({"name":"TileWall","children":[
        {"name":"Block","position":[0,1,0],"scale":[1,2,1],"objects":[{"type":"mesh","id":"BoxMesh"}]}]})");
    write("prefabs/TileLamp.json", R"({"name":"TileLamp","children":[
        {"name":"Block","position":[0,1,0],"scale":[1,2,1],"objects":[{"type":"mesh","id":"BoxMesh"}]},
        {"name":"Lamp","position":[0,2.5,0],"objects":[{"type":"light","kind":"point"}]}]})");
    write("scene.json", R"({"nodes":[
        {"name":"Rooms","objects":[{"type":"dungeonBuilder","rooms":[{"prefab":"Room","width":1,"depth":1}],
            "cellSize":4,"roomCount":14,"seed":3,"instanced":true}]},
        {"name":"Flat","position":[100,0,0],"objects":[{"type":"dungeonBuilder","model":"tiles","tiles3d":true,
            "grid":[90,70],"roomCount":10,"seed":5,"wallPrefab":"TileWall","instanced":true,"wallThickness":2}]}]})");
    const bool hadContent = mh::contentDirOverridden();
    const fs::path previousContent = mh::contentDir();
    mh::setContentDir(dir);
    const auto restore = [&]() {
        if (hadContent)
        {
            mh::setContentDir(previousContent);
        }
        else
        {
            mh::clearContentDirOverride();
        }
    };
    const auto text = [](float value) {
        char buffer[32];
        std::snprintf(buffer, sizeof(buffer), "%.1f", static_cast<double>(value));
        return std::string(buffer);
    };
    {
        mh::Scene scene;
        SceneExit guard{&scene, &renderer};
        // The mesh joins the scene's library by hand: a scene file read on its own does not
        // bring the project's meshes in.
        const bool loaded = wroteMesh && scene.load(dir / "scene.json", renderer, 16.f / 9.f) &&
                            (scene.mesh("BoxMesh") != nullptr || scene.addMeshAsset("BoxMesh", dir / "Content" / "box.mhmesh"));
        result.check(loaded, "load", "the scene with its mesh and its prefabs");
        if (!loaded)
        {
            restore();
            return result;
        }
        scene.setPhysicsEnabled(true);
        addSun(scene, false);
        addCamera(scene, {0.f, 30.f, 40.f}, 60.f, 600.f)->node()->setEulerDegrees({-35.f, 0.f, 0.f});
        const std::function<int(const mh::Node&, const std::function<bool(const mh::Node&)>&)> count =
            [&](const mh::Node& node, const std::function<bool(const mh::Node&)>& wanted) {
                int found = wanted(node) ? 1 : 0;
                for (const auto& child : node.children())
                {
                    found += child ? count(*child, wanted) : 0;
                }
                return found;
            };
        const auto drawsMesh = [](const mh::Node& node) {
            for (const auto& object : node.objects())
            {
                if (object && object->asGameObject())
                {
                    return true;
                }
            }
            return false;
        };
        const auto copiesOf = [](const mh::Node& under) {
            int copies = 0;
            const std::function<void(const mh::Node&)> visit = [&](const mh::Node& node) {
                for (const auto& object : node.objects())
                {
                    copies += object && object->asMeshInstances() ? object->asMeshInstances()->count() : 0;
                }
                for (const auto& child : node.children())
                {
                    if (child)
                    {
                        visit(*child);
                    }
                }
            };
            visit(under);
            return copies;
        };
        const auto builderOf = [&](const char* name) -> mh::DungeonBuilder* {
            for (const auto& child : scene.root().children())
            {
                if (child && child->name() == name)
                {
                    for (const auto& object : child->objects())
                    {
                        if (object && object->asDungeonBuilder())
                        {
                            return object->asDungeonBuilder();
                        }
                    }
                }
            }
            return nullptr;
        };

        // Room prefabs: two meshes a room, all of them the same mesh. Drawn as copies, no
        // room's node draws a mesh any more, and the copies stand where the meshes stood.
        mh::DungeonBuilder* rooms = builderOf("Rooms");
        bool roomsOk = rooms != nullptr;
        int roomCount = 0;
        int meshNodes = 0;
        int copies = 0;
        int plainMeshNodes = 0;
        bool placed = false;
        if (rooms)
        {
            rooms->setInstanced(false);
            roomsOk = rooms->generate(scene);
            roomCount = static_cast<int>(rooms->plan().rooms.size());
            plainMeshNodes = count(*rooms->node(), drawsMesh);
            rooms->setInstanced(true);
            roomsOk = roomsOk && rooms->generate(scene);
            meshNodes = count(*rooms->node(), drawsMesh);
            copies = copiesOf(*rooms->node());
            // A copy where room 0's slab is: its middle, 10 cm under the floor, 3.8 m wide.
            const mh::vector3 centre = rooms->roomCenter(0);
            const std::function<void(const mh::Node&)> visit = [&](const mh::Node& node) {
                for (const auto& object : node.objects())
                {
                    const mh::MeshInstances* list = object ? object->asMeshInstances() : nullptr;
                    for (int i = 0; list && i < list->count(); ++i)
                    {
                        const mh::MeshInstance copy = list->instance(i);
                        const mh::Matrix4& world = node.worldMatrix();
                        const mh::vector3 at{
                            world.m[0] * copy.position.x + world.m[4] * copy.position.y + world.m[8] * copy.position.z + world.m[12],
                            world.m[1] * copy.position.x + world.m[5] * copy.position.y + world.m[9] * copy.position.z + world.m[13],
                            world.m[2] * copy.position.x + world.m[6] * copy.position.y + world.m[10] * copy.position.z + world.m[14]};
                        placed = placed || (std::fabs(at.x - centre.x) < 0.01f && std::fabs(at.y - (centre.y - 0.1f)) < 0.01f &&
                                            std::fabs(at.z - centre.z) < 0.01f && std::fabs(copy.scale.x - 3.8f) < 0.01f &&
                                            std::fabs(copy.scale.y - 0.2f) < 0.01f);
                    }
                }
                for (const auto& child : node.children())
                {
                    if (child)
                    {
                        visit(*child);
                    }
                }
            };
            visit(*rooms->node());
        }
        result.check(
            roomsOk && roomCount == 14 && plainMeshNodes == roomCount * 2 && meshNodes == 0 && copies == roomCount * 2 &&
                rooms->instancedCount() == roomCount * 2 && placed,
            "rooms as copies",
            std::to_string(roomCount) + " rooms: " + std::to_string(plainMeshNodes) + " nodes with a mesh without the option, " +
                std::to_string(meshNodes) + " with it and " + std::to_string(copies) + " copies");
        const FrameSample drawn = session->frame(scene, 1.f / 60.f, true, nullptr);

        // Tiles on the floor, 90 x 70: a wall tile that is only a mesh makes no node a tile.
        mh::DungeonBuilder* flat = builderOf("Flat");
        bool flatOk = flat != nullptr;
        int walls = 0;
        int flatCopies = 0;
        int tileNodes = 0;
        int lampNodes = 0;
        int lampCopies = 0;
        if (flat)
        {
            flatOk = flat->generate(scene);
            for (const mh::DungeonTile kind : flat->tiles().cells)
            {
                walls += kind == mh::DungeonTile::Wall ? 1 : 0;
            }
            const auto isTile = [](const mh::Node& node) { return node.name().compare(0, 5, "Tile ") == 0; };
            tileNodes = count(*flat->node(), isTile);
            flatCopies = copiesOf(*flat->node());
            // One with a light in it stays a node a tile, its mesh drawn as copies all the same.
            flat->setWallPrefab("TileLamp");
            flat->setGridSize(24, 16);
            flatOk = flatOk && flat->generate(scene);
            int lampWalls = 0;
            for (const mh::DungeonTile kind : flat->tiles().cells)
            {
                lampWalls += kind == mh::DungeonTile::Wall ? 1 : 0;
            }
            lampNodes = count(*flat->node(), isTile);
            lampCopies = copiesOf(*flat->node());
            flatOk = flatOk && lampNodes == lampWalls && lampCopies == lampWalls && count(*flat->node(), drawsMesh) == 0;
        }
        result.check(
            flatOk && walls > 500 && tileNodes == 0 && flatCopies == walls,
            "tiles without nodes",
            std::to_string(walls) + " wall tiles: " + std::to_string(tileNodes) + " nodes and " + std::to_string(flatCopies) +
                " copies; with a light inside, " + std::to_string(lampNodes) + " nodes and " + std::to_string(lampCopies) + " copies");
        session->frame(scene, 1.f / 60.f, true, nullptr);
        result.extra["frameMs"] = drawn.wallMs;
    }

    // The navigation mesh of a large level: tiles on the floor, 200 x 200 m, walls as boxes.
    {
        mh::Scene scene;
        SceneExit guard{&scene, &renderer};
        scene.setPhysicsEnabled(true);
        scene.physics().setGravity({0.f, 0.f, 0.f});
        addCamera(scene, {100.f, 60.f, 100.f}, 60.f, 600.f);
        mh::Node* ground = scene.createEmptyNode(&scene.root(), "ground");
        ground->setPosition({100.f, -0.5f, 100.f});
        scene.addCollider(ground)->setHalfExtents({110.f, 0.5f, 110.f});
        mh::Node* level = scene.createDungeonBuilderNode(&scene.root(), "Level");
        mh::DungeonBuilder* builder = level->objects().front()->asDungeonBuilder();
        builder->setModel(mh::DungeonModel::Tiles);
        builder->setTiles3d(true);
        builder->setGridSize(200, 200);
        builder->setRoomCount(60);
        builder->setRoomSize(6, 14);
        builder->setCorridorWidth(3);
        builder->setSeed(8);
        builder->setWallThickness(3.f);
        const bool made = builder->generate(scene);
        mh::Node* navNode = scene.createNavigationNode(&scene.root(), "Navigation");
        navNode->setPosition({100.f, 0.f, 100.f});
        mh::Navigation* navigation = navNode->objects().front()->asNavigation();
        navigation->setSize({204.f, 204.f});
        navigation->setProbeUp(1.f);
        for (int i = 0; i < 4; ++i)
        {
            scene.update(1.f / 60.f);
        }
        const bool baked = navigation->baked() && !navigation->mesh().empty();
        const float bakeMs = navigation->bakeMs();
        const int rooms = static_cast<int>(builder->plan().rooms.size());
        std::vector<mh::vector3> path;
        const bool way = rooms > 1 && scene.findPath(builder->roomCenter(0), builder->roomCenter(rooms - 1), path);
        // A part of it again: a box of 6 m round the first room.
        const mh::vector3 first = builder->roomCenter(0);
        navigation->requestBake({first.x - 3.f, 0.f, first.z - 3.f}, {first.x + 3.f, 2.f, first.z + 3.f});
        for (int i = 0; i < 4; ++i)
        {
            scene.update(1.f / 60.f);
        }
        const float partMs = navigation->bakeMs();
        result.extra["navBakeMs"] = bakeMs;
        result.extra["navPartMs"] = partMs;
        result.check(
            made && baked && way && bakeMs < 4000.f && partMs < bakeMs * 0.25f,
            "mesh of a large level",
            "200 x 200 m, " + std::to_string(rooms) + " rooms: " + std::to_string(navigation->mesh().polygonCount()) +
                " polygons in " + std::to_string(navigation->mesh().tileCount()) + " tiles, " + text(bakeMs) +
                " ms; a part of 6 m, " + text(partMs) + " ms; path from the first room to the last: " + (way ? "yes" : "no"));
    }
    restore();
    fs::remove_all(dir, ec);
    return result;
}

// The states of a swarm's agents: some slowed, some set on fire.
CaseResult runT33(Session* session)
{
    CaseResult result;
    result.id = "T33";
    if (!needRenderer(session, result))
    {
        return result;
    }
    mh::RenderSystem& renderer = session->renderer();
    if (!renderer.compute())
    {
        result.check(true, "compute", "this backend does not compute on the GPU: nothing to measure");
        return result;
    }
    constexpr float kDt = 1.f / 60.f;
    constexpr int kCount = 600;
    mh::Scene scene;
    SceneExit guard{&scene, &renderer};
    scene.setPhysicsEnabled(true);
    addSun(scene, false);
    mh::Camera* camera = addCamera(scene, {0.f, 14.f, 26.f}, 60.f, 600.f);
    camera->node()->setEulerDegrees({-28.f, 0.f, 0.f});
    mh::Node* groundNode = scene.createEmptyNode(&scene.root(), "ground");
    groundNode->setPosition({0.f, -0.5f, 0.f});
    mh::Collider* ground = scene.addCollider(groundNode);
    ground->setShape(mh::ColliderShape::Box);
    ground->setHalfExtents({80.f, 0.5f, 60.f});
    mh::Node* swarmNode = scene.createSwarmNode(&scene.root(), "swarm");
    swarmNode->setPosition({0.f, 10.f, 0.f});
    mh::Swarm* swarm = nullptr;
    for (const auto& object : swarmNode->objects())
    {
        swarm = object && object->asSwarm() ? object->asSwarm() : swarm;
    }
    if (!swarm)
    {
        result.check(false, "swarm", "could not create the node");
        return result;
    }
    swarm->setExtents({60.f, 12.f, 30.f});
    swarm->setCapacity(kCount + 200);
    swarm->setAgentRadius(0.3f);
    swarm->setGoal({55.f, 0.f, 0.f});
    swarm->setCorpseSeconds(1.5f);
    mh::SwarmSpawn batch;
    batch.center = {-40.f, 0.f, 0.f};
    batch.halfSize = {8.f, 0.f, 14.f};
    batch.count = kCount;
    swarm->setInitialSpawns({batch});
    // The fire that is shown: an emitter on a child, which emits nothing of its own.
    mh::Node* fireNode = scene.createParticleNode(swarmNode, "Fire");
    mh::ParticleEmitter* fire = nullptr;
    for (const auto& object : fireNode->objects())
    {
        fire = object && object->asParticleEmitter() ? object->asParticleEmitter() : fire;
    }
    if (!fire)
    {
        result.check(false, "particles", "could not create the emitter");
        return result;
    }
    fire->setRate(0.f);
    fire->setLifetimeMin(0.4f);
    fire->setLifetimeMax(0.6f);
    fire->setMaxParticles(4000);
    // The states of this game: cold slows to a quarter, fire takes a new agent's health in a
    // second and a half and is shown by the emitter, tar slows to a third while in a zone.
    mh::SwarmStatusType cold;
    cold.name = "cold";
    cold.speed = 0.25f;
    mh::SwarmStatusType burn;
    burn.name = "fire";
    burn.damage = swarm->agentHealth() / 1.5f;
    burn.emitter = "Fire";
    burn.rate = 10.f;
    mh::SwarmStatusType tar;
    tar.name = "tar";
    tar.speed = 0.33f;
    tar.linger = 0.4f;
    // One stuck in tar deals nothing to what it attacks.
    tar.attack = 0.f;
    // And one with the two options: it spreads to whoever touches one that has it, and
    // those that have it are drawn green.
    mh::SwarmStatusType plague;
    plague.name = "plague";
    plague.spread = 6.f;
    plague.spreadSeconds = 5.f;
    plague.tint = {0.2f, 1.f, 0.2f};
    plague.tintAmount = 0.8f;
    swarm->setStatusTypes({cold, burn, tar, plague});
    const int kPlague = swarm->statusIndex("plague");
    const int kCold = swarm->statusIndex("cold");
    const int kFire = swarm->statusIndex("fire");
    const int kTar = swarm->statusIndex("tar");

    const auto frames = [&](int count, std::vector<mh::SwarmEvent>* events) {
        for (int i = 0; i < count; ++i)
        {
            session->frame(scene, kDt, true, nullptr);
            std::vector<mh::SwarmEvent> some;
            if (swarm->takeEvents(some) && events)
            {
                events->insert(events->end(), some.begin(), some.end());
            }
        }
    };
    const auto read = [&](std::vector<mh::SwarmAgent>& agents) {
        bool asked = false;
        for (int i = 0; i < 300; ++i)
        {
            asked = asked || swarm->requestAgents();
            session->frame(scene, kDt, true, nullptr);
            if (asked && swarm->takeAgents(agents))
            {
                return true;
            }
        }
        return false;
    };
    const auto text = [](float value) {
        char buffer[32];
        std::snprintf(buffer, sizeof(buffer), "%.2f", static_cast<double>(value));
        return std::string(buffer);
    };
    // How fast those alive on each side of the middle go along the ground, on average.
    struct Sides
    {
        float near = 0.f; // z below -3
        float far = 0.f;  // z above 3
        int nearAlive = 0;
        int farAlive = 0;
        int alive = 0; // everywhere
    };
    const auto sides = [&](const std::vector<mh::SwarmAgent>& agents) {
        Sides seen;
        for (const mh::SwarmAgent& agent : agents)
        {
            if (agent.alive < 0.5f || agent.alive > 1.5f)
            {
                continue;
            }
            seen.alive += 1;
            if (std::fabs(agent.position.z) < 3.f)
            {
                continue;
            }
            const float pace = std::sqrt(agent.velocity.x * agent.velocity.x + agent.velocity.z * agent.velocity.z);
            (agent.position.z < 0.f ? seen.near : seen.far) += pace;
            (agent.position.z < 0.f ? seen.nearAlive : seen.farAlive) += 1;
        }
        seen.near /= static_cast<float>(std::max(seen.nearAlive, 1));
        seen.far /= static_cast<float>(std::max(seen.farAlive, 1));
        return seen;
    };

    frames(120, nullptr);
    std::vector<mh::SwarmAgent> agents;
    const bool gotFirst = read(agents);
    const Sides before = sides(agents);
    result.check(
        gotFirst && before.nearAlive > 100 && before.farAlive > 100 && before.near > 0.5f && before.far > 0.5f &&
            kCold == 0 && kFire == 1 && kTar == 2 && swarm->inStatus(kFire).empty() && fire->particleCount() == 0,
        "before",
        std::to_string(before.nearAlive) + " and " + std::to_string(before.farAlive) + " agents on each side, at " +
            text(before.near) + " and " + text(before.far) + " m/s; nobody burns");

    // Slowed, those on the near side: a quarter of their speed, and the others as before.
    swarm->applyStatusCapsule(kCold, {-70.f, 0.5f, -16.f}, {70.f, 0.5f, -16.f}, 13.f, 4.f);
    frames(90, nullptr);
    const bool gotSlow = read(agents);
    const Sides slowed = sides(agents);
    result.check(
        gotSlow && slowed.near < before.near * 0.4f && slowed.near > before.near * 0.1f && slowed.far > before.far * 0.8f,
        "slowed",
        "the slowed ones at " + text(slowed.near) + " m/s (they went at " + text(before.near) + "), the rest at " + text(slowed.far));
    // And it wears off.
    frames(240, nullptr);
    const bool gotAfter = read(agents);
    const Sides after = sides(agents);
    result.check(
        gotAfter && after.near > before.near * 0.8f,
        "wears off",
        "after the 4 s they go at " + text(after.near) + " m/s");

    // On fire, those on the far side: a fire that takes all their health in a second and
    // a half. Nobody dies at once; they burn, the fire is seen, and then they die of it.
    std::vector<mh::SwarmEvent> events;
    frames(1, &events);
    events.clear();
    const int aliveBefore = after.alive;
    swarm->applyStatusCapsule(kFire, {-70.f, 0.5f, 16.f}, {70.f, 0.5f, 16.f}, 13.f, 3.f);
    frames(45, &events);
    int early = 0;
    for (const mh::SwarmEvent& event : events)
    {
        early += event.kind == mh::SwarmEvent::Kind::Death ? 1 : 0;
    }
    // Who is in a state is an answer of the GPU, some frames old: on a backend that
    // answers slowly it may not be back yet.
    for (int i = 0; i < 40 && swarm->inStatus(kFire).empty(); ++i)
    {
        frames(1, &events);
    }
    // And a moment for the fire to show on those it found.
    frames(12, &events);
    const int burningNow = static_cast<int>(swarm->inStatus(kFire).size());
    const int coldNow = static_cast<int>(swarm->inStatus(kCold).size());
    const int sparks = fire->particleCount();
    bool onFarSide = true;
    for (const mh::vector3& where : swarm->inStatus(kFire))
    {
        onFarSide = onFarSide && where.z > 0.f;
    }
    result.check(
        early == 0 && burningNow > 20 && burningNow < aliveBefore && onFarSide && sparks > 50 && coldNow == 0,
        "burning",
        std::to_string(burningNow) + " burning of " + std::to_string(aliveBefore) + " alive, " + std::to_string(early) +
            " dead at 0.75 s, " + std::to_string(sparks) + " fire particles");
    frames(120, &events);
    int deaths = 0;
    bool diedFar = true;
    for (const mh::SwarmEvent& event : events)
    {
        if (event.kind == mh::SwarmEvent::Kind::Death)
        {
            ++deaths;
            diedFar = diedFar && event.position.z > 0.f;
        }
    }
    const bool gotBurnt = read(agents);
    const Sides burnt = sides(agents);
    result.check(
        // Those that burned die, each of them and nobody else.
        gotBurnt && deaths >= burningNow * 9 / 10 && deaths <= burningNow + 5 && diedFar && burnt.alive == aliveBefore - deaths,
        "mueren del fuego",
        std::to_string(deaths) + " dead of " + std::to_string(burningNow) + " that were burning; left alive " +
            std::to_string(burnt.alive) + " of " + std::to_string(aliveBefore));

    // The fire and the corpses gone: nothing burns, and those put in the slots of the burnt
    // are in no state: none of them dies.
    frames(360, &events);
    events.clear();
    mh::SwarmSpawn more;
    more.center = {-40.f, 0.f, 10.f};
    more.halfSize = {5.f, 0.f, 5.f};
    more.count = 150;
    const int fitted = swarm->spawn(more);
    frames(180, &events);
    int late = 0;
    for (const mh::SwarmEvent& event : events)
    {
        late += event.kind == mh::SwarmEvent::Kind::Death ? 1 : 0;
    }
    result.check(
        fitted == 150 && late == 0 && swarm->inStatus(kFire).empty(),
        "after",
        std::to_string(fitted) + " new ones in the slots of the burnt, " + std::to_string(late) + " dead, " +
            std::to_string(swarm->inStatus(kFire).size()) + " burning");

    // A zone: tar where the crowd now is. Those in it walk at a third while they are in it,
    // those far from it as before; the zone gone, they all walk as before.
    const bool gotPlace = read(agents);
    mh::vector3 middle{};
    int alive = 0;
    for (const mh::SwarmAgent& agent : agents)
    {
        if (agent.alive > 0.5f && agent.alive < 1.5f)
        {
            middle = middle + agent.position;
            ++alive;
        }
    }
    middle = middle * (1.f / static_cast<float>(std::max(alive, 1)));
    const int zone = swarm->addStatusZone(kTar, middle, middle, 5.f);
    frames(60, nullptr);
    const bool gotTar = read(agents);
    float inside = 0.f;
    float outside = 0.f;
    int insideCount = 0;
    int outsideCount = 0;
    for (const mh::SwarmAgent& agent : agents)
    {
        if (agent.alive < 0.5f || agent.alive > 1.5f)
        {
            continue;
        }
        const float far = std::sqrt((agent.position.x - middle.x) * (agent.position.x - middle.x) + (agent.position.z - middle.z) * (agent.position.z - middle.z));
        const float pace = std::sqrt(agent.velocity.x * agent.velocity.x + agent.velocity.z * agent.velocity.z);
        if (far < 3.5f)
        {
            inside += pace;
            ++insideCount;
        }
        else if (far > 9.f)
        {
            outside += pace;
            ++outsideCount;
        }
    }
    inside /= static_cast<float>(std::max(insideCount, 1));
    outside /= static_cast<float>(std::max(outsideCount, 1));
    const int tarred = static_cast<int>(swarm->inStatus(kTar).size());
    swarm->removeStatusZone(zone);
    frames(90, nullptr);
    const int stillTarred = static_cast<int>(swarm->inStatus(kTar).size());
    result.check(
        gotPlace && gotTar && zone >= 0 && insideCount > 5 && outsideCount > 20 && inside < outside * 0.55f &&
            inside > outside * 0.2f && tarred >= insideCount / 2 && stillTarred == 0,
        "tar zone",
        std::to_string(insideCount) + " inside at " + text(inside) + " m/s and " + std::to_string(outsideCount) + " outside at " +
            text(outside) + "; " + std::to_string(tarred) + " in the status; with the zone removed, remaining " +
            std::to_string(stillTarred));

    // The options. A state that does not spread stays on those it was put on; one that does
    // goes through the crowd. And those in a tinted state are drawn in its set, nobody before.
    const auto drawnNow = [&](mh::SwarmDrawn& drawn) {
        bool asked = false;
        for (int i = 0; i < 300; ++i)
        {
            asked = asked || swarm->requestDrawn();
            session->frame(scene, kDt, true, nullptr);
            if (asked && swarm->takeDrawn(drawn))
            {
                return true;
            }
        }
        return false;
    };
    const bool gotCrowd = read(agents);
    mh::vector3 heart{};
    alive = 0;
    for (const mh::SwarmAgent& agent : agents)
    {
        if (agent.alive > 0.5f && agent.alive < 1.5f)
        {
            heart = heart + agent.position;
            ++alive;
        }
    }
    heart = heart * (1.f / static_cast<float>(std::max(alive, 1)));
    camera->node()->setPosition({heart.x, 16.f, heart.z + 28.f});
    mh::SwarmDrawn plain;
    const bool gotPlain = drawnNow(plain);
    swarm->applyStatus(kCold, heart, 2.f, 6.f);
    swarm->applyStatus(kPlague, heart, 2.f, 6.f);
    frames(30, nullptr);
    for (int i = 0; i < 120 && (swarm->inStatus(kCold).empty() || swarm->inStatus(kPlague).empty()); ++i)
    {
        frames(1, nullptr);
    }
    const int coldFirst = static_cast<int>(swarm->inStatus(kCold).size());
    const int plagueFirst = static_cast<int>(swarm->inStatus(kPlague).size());
    frames(150, nullptr);
    const int coldLater = static_cast<int>(swarm->inStatus(kCold).size());
    const int plagueLater = static_cast<int>(swarm->inStatus(kPlague).size());
    mh::SwarmDrawn sick;
    const bool gotSick = drawnNow(sick);
    result.check(
        gotCrowd && coldFirst > 0 && plagueFirst > 0 && coldLater <= coldFirst && plagueLater > plagueFirst * 2 &&
            plagueLater > coldFirst + 10,
        "contagion",
        "without contagion " + std::to_string(coldFirst) + " and then " + std::to_string(coldLater) + "; with contagion " +
            std::to_string(plagueFirst) + " and then " + std::to_string(plagueLater) + " of " + std::to_string(alive));
    result.check(
        gotPlain && gotSick && plain.total > 50 && plain.tinted == 0 && sick.tinted > 10 && sick.tinted <= sick.total,
        "tint",
        std::to_string(plain.tinted) + " tinted of " + std::to_string(plain.total) + " drawn before, " +
            std::to_string(sick.tinted) + " of " + std::to_string(sick.total) + " with the plague");

    // The agents hurt what they reach. A target in the middle of the crowd: those at it
    // deal it their damage a second each, and stuck in tar they are still at it and deal none.
    const bool gotPack = read(agents);
    mh::vector3 pack{};
    alive = 0;
    for (const mh::SwarmAgent& agent : agents)
    {
        if (agent.alive > 0.5f && agent.alive < 1.5f)
        {
            pack = pack + agent.position;
            ++alive;
        }
    }
    pack = pack * (1.f / static_cast<float>(std::max(alive, 1)));
    swarm->setAgentDamage(10.f);
    swarm->setAttackReach(0.5f);
    const int prey = swarm->addTarget(pack, pack, 2.f);
    frames(40, nullptr);
    for (int i = 0; i < 200 && swarm->targetAttackers(prey) == 0; ++i)
    {
        frames(1, nullptr);
    }
    frames(10, nullptr);
    swarm->takeTargetDamage(prey);
    int most = 0;
    int least = 100000;
    for (int i = 0; i < 60; ++i)
    {
        frames(1, nullptr);
        most = std::max(most, swarm->targetAttackers(prey));
        least = std::min(least, swarm->targetAttackers(prey));
    }
    const float dealt = swarm->takeTargetDamage(prey);
    swarm->applyStatus(kTar, pack, 12.f, 4.f);
    frames(60, nullptr);
    swarm->takeTargetDamage(prey);
    frames(60, nullptr);
    const int stuck = swarm->targetAttackers(prey);
    const float dealtStuck = swarm->takeTargetDamage(prey);
    swarm->removeTarget(prey);
    // A second of the game went by in the 60 frames: between the fewest and the most that
    // were at it, ten each.
    result.check(
        gotPack && prey >= 0 && least > 0 && dealt > static_cast<float>(least) * 10.f * 0.7f &&
            dealt < static_cast<float>(most) * 10.f * 1.3f && stuck > 0 && dealtStuck < dealt * 0.05f,
        "attack",
        "between " + std::to_string(least) + " and " + std::to_string(most) + " agents at the target deal it " + text(dealt) +
            " damage in 1 s (10 each); with " + std::to_string(stuck) + " stuck in tar, " + text(dealtStuck));

    // An attack that takes time: those that reach the target stop at it, and what they
    // deal comes in blows, half a second apart, five each.
    frames(260, nullptr);
    const bool gotHerd = read(agents);
    mh::vector3 herd{};
    alive = 0;
    for (const mh::SwarmAgent& agent : agents)
    {
        if (agent.alive > 0.5f && agent.alive < 1.5f)
        {
            herd = herd + agent.position;
            ++alive;
        }
    }
    herd = herd * (1.f / static_cast<float>(std::max(alive, 1)));
    swarm->setAttackSeconds(0.5f);
    swarm->setAttackStrike(0.5f);
    const int foe = swarm->addTarget(herd, herd, 2.f);
    frames(120, nullptr);
    for (int i = 0; i < 200 && swarm->targetAttackers(foe) == 0; ++i)
    {
        frames(1, nullptr);
    }
    frames(10, nullptr);
    swarm->takeTargetDamage(foe);
    int mostAt = 0;
    int leastAt = 100000;
    for (int i = 0; i < 60; ++i)
    {
        frames(1, nullptr);
        mostAt = std::max(mostAt, swarm->targetAttackers(foe));
        leastAt = std::min(leastAt, swarm->targetAttackers(foe));
    }
    const float blows = swarm->takeTargetDamage(foe);
    const bool gotStill = read(agents);
    float standing = 0.f;
    float walkingOn = 0.f;
    float facing = 0.f;
    int atIt = 0;
    int away = 0;
    for (const mh::SwarmAgent& agent : agents)
    {
        if (agent.alive < 0.5f || agent.alive > 1.5f)
        {
            continue;
        }
        const float far = (agent.position - herd).length();
        const float pace = std::sqrt(agent.velocity.x * agent.velocity.x + agent.velocity.z * agent.velocity.z);
        const float toX = herd.x - agent.position.x;
        const float toZ = herd.z - agent.position.z;
        const float flat = std::sqrt(toX * toX + toZ * toZ);
        if (far < 2.5f && flat > 0.4f)
        {
            standing += pace;
            // Its heading (0 is +Z) against the way to the target: 1 looking straight at it.
            facing += (std::sin(agent.heading) * toX + std::cos(agent.heading) * toZ) / flat;
            ++atIt;
        }
        else if (far > 9.f)
        {
            walkingOn += pace;
            ++away;
        }
    }
    standing /= static_cast<float>(std::max(atIt, 1));
    facing /= static_cast<float>(std::max(atIt, 1));
    walkingOn /= static_cast<float>(std::max(away, 1));
    swarm->removeTarget(foe);
    swarm->setAttackSeconds(0.f);
    const float each = blows / 5.f;
    result.check(
        gotHerd && gotStill && foe >= 0 && leastAt > 0 && atIt > 2 && facing > 0.6f && std::fabs(each - std::round(each)) < 0.02f &&
            blows > static_cast<float>(leastAt) * 10.f * 0.6f && blows < static_cast<float>(mostAt) * 10.f * 1.4f,
        "stop to attack",
        "between " + std::to_string(leastAt) + " and " + std::to_string(mostAt) + " at the target: " + text(blows) + " damage in 1 s, in " +
            text(each) + " blows of 5; the " + std::to_string(atIt) + " that are at it face it (" + text(facing) +
            " of 1) and the crowd moves them at " + text(standing) + " m/s; the far ones go at " + text(walkingOn));
    return result;
}

// Vertex colours in every style: a box painted red at its vertices is drawn red, and the
// same box unpainted beside it is not, under each visual style.
CaseResult runT35(Session* session)
{
    const float kDt = 1.f / 60.f;
    CaseResult result;
    result.id = "T35";
    if (!needRenderer(session, result))
    {
        return result;
    }
    mh::RenderSystem& renderer = session->renderer();
    namespace fs = std::filesystem;
    const fs::path dir = fs::temp_directory_path() / "mh-bench" / "t35";
    std::error_code ec;
    fs::remove_all(dir, ec);
    fs::create_directories(dir / "Content", ec);
    auto plain = makeBox(0.f);
    auto painted = makeBox(0.f);
    {
        std::vector<mh::Vertex> vertices(painted->vertices(), painted->vertices() + painted->vertexCount());
        for (mh::Vertex& vertex : vertices)
        {
            vertex.color = {1.f, 0.05f, 0.05f};
        }
        painted->setVertices(std::move(vertices));
    }
    const bool wrote = mh::writeMeshBinary(*plain, dir / "Content" / "plain.mhmesh") &&
                       mh::writeMeshBinary(*painted, dir / "Content" / "painted.mhmesh");
    {
        std::ofstream out(dir / "scene.json", std::ios::binary | std::ios::trunc);
        out << R"({"nodes":[]})";
    }
    const bool hadContent = mh::contentDirOverridden();
    const fs::path previousContent = mh::contentDir();
    mh::setContentDir(dir);
    {
        mh::Scene scene;
        SceneExit guard{&scene, &renderer};
        const bool loaded = wrote && scene.load(dir / "scene.json", renderer, 16.f / 9.f) &&
                            (scene.mesh("PlainMesh") != nullptr || scene.addMeshAsset("PlainMesh", dir / "Content" / "plain.mhmesh")) &&
                            (scene.mesh("PaintedMesh") != nullptr ||
                             scene.addMeshAsset("PaintedMesh", dir / "Content" / "painted.mhmesh"));
        if (loaded)
        {
            if (mh::Node* node = scene.createMeshNode(&scene.root(), "Painted", "PaintedMesh", ""))
            {
                node->setPosition({-1.5f, 0.f, 0.f});
            }
            if (mh::Node* node = scene.createMeshNode(&scene.root(), "Plain", "PlainMesh", ""))
            {
                node->setPosition({1.5f, 0.f, 0.f});
            }
        }
        result.check(loaded, "load", "two boxes, one painted red on its vertices");
        if (loaded)
        {
            addSun(scene, false);
            addCamera(scene, {0.f, 0.f, 6.f}, 60.f, 100.f);
            const struct
            {
                mh::VisualStyleId id;
                const char* name;
            } styles[] = {
                {mh::VisualStyleId::Default, "default"},
                {mh::VisualStyleId::Disney, "disney"},
                {mh::VisualStyleId::Toon, "toon"},
                {mh::VisualStyleId::Comic, "comic"},
                {mh::VisualStyleId::ComicNoNormal, "comic_no_normal"},
                {mh::VisualStyleId::WatercolorComic, "watercolor_comic"},
                {mh::VisualStyleId::SoftToon, "soft_toon"},
                {mh::VisualStyleId::PencilComic, "pencil_comic"}};
            for (const auto& style : styles)
            {
                scene.setVisualStyle(style.id);
                for (int i = 0; i < 6; ++i)
                {
                    session->frame(scene, kDt, true, nullptr);
                }
                mh::Image shot;
                bool got = false;
                for (int attempt = 0; attempt < 120 && !got; ++attempt)
                {
                    const bool wanted = renderer.requestPresentedCapture();
                    session->frame(scene, kDt, true, nullptr);
                    got = wanted && renderer.takePresentedCapture(shot) && !shot.empty();
                }
                // The middle of each box on the screen: 1.5 m to a side, 6 m away, 60 degrees.
                const auto average = [&](float side, float& red, float& green) {
                    red = 0.f;
                    green = 0.f;
                    if (!got)
                    {
                        return;
                    }
                    const float aspect = static_cast<float>(shot.width) / static_cast<float>(shot.height);
                    const float ndc = side * 1.5f / (6.f * 0.57735f * aspect);
                    const int cx = static_cast<int>((0.5f + 0.5f * ndc) * static_cast<float>(shot.width));
                    const int cy = shot.height / 2;
                    int count = 0;
                    for (int y = cy - 4; y <= cy + 4; ++y)
                    {
                        for (int x = cx - 4; x <= cx + 4; ++x)
                        {
                            if (x < 0 || y < 0 || x >= shot.width || y >= shot.height)
                            {
                                continue;
                            }
                            const std::size_t at = (static_cast<std::size_t>(y) * static_cast<std::size_t>(shot.width) +
                                                    static_cast<std::size_t>(x)) * 4u;
                            red += static_cast<float>(shot.pixels[at]);
                            green += static_cast<float>(shot.pixels[at + 1]);
                            ++count;
                        }
                    }
                    red /= static_cast<float>(std::max(count, 1));
                    green /= static_cast<float>(std::max(count, 1));
                };
                float paintedRed = 0.f;
                float paintedGreen = 0.f;
                float plainRed = 0.f;
                float plainGreen = 0.f;
                average(-1.f, paintedRed, paintedGreen);
                average(1.f, plainRed, plainGreen);
                if (const char* dump = std::getenv("MH_BENCH_DUMP"))
                {
                    const fs::path file = fs::path(dump) / (std::string(session->rendererName()) + "-t35-" + style.name + "-" +
                                                           std::to_string(shot.width) + "x" + std::to_string(shot.height) + ".rgba");
                    if (std::FILE* out = got ? std::fopen(file.string().c_str(), "wb") : nullptr)
                    {
                        std::fwrite(shot.pixels.data(), 1, shot.pixels.size(), out);
                        std::fclose(out);
                    }
                }
                char line[160];
                std::snprintf(line, sizeof(line), "painted red %.0f green %.0f; unpainted red %.0f green %.0f",
                              static_cast<double>(paintedRed), static_cast<double>(paintedGreen), static_cast<double>(plainRed),
                              static_cast<double>(plainGreen));
                result.check(got && paintedRed > 40.f && paintedRed > paintedGreen * 2.5f && plainRed > 40.f &&
                                 std::fabs(plainRed - plainGreen) < plainRed * 0.25f,
                             style.name, line);
            }
        }
    }
    if (hadContent)
    {
        mh::setContentDir(previousContent);
    }
    else
    {
        mh::clearContentDirOverride();
    }
    return result;
}

// Sand: a LiquidVolume as a granular material. A column of it falls into a heap and stays
// one; a blade pushes the heap along the ground; a bucket of five plates scoops part of
// it, lifts it, carries it over a truck's bed and tips it in.
CaseResult runT36(Session* session)
{
    CaseResult result;
    result.id = "T36";
    if (!needRenderer(session, result))
    {
        return result;
    }
    mh::RenderSystem& renderer = session->renderer();
    if (!renderer.compute())
    {
        result.check(true, "compute", "this backend does not compute on the GPU: nothing to measure");
        return result;
    }
    constexpr float kDt = 1.f / 60.f;
    // MH_BENCH_SAND=liquid runs the same scene as a liquid: what the sand is told from.
    bool granular = true;
    if (const char* kind = std::getenv("MH_BENCH_SAND"))
    {
        granular = std::string(kind) != "liquid";
    }

    mh::Scene scene;
    SceneExit guard{&scene, &renderer};
    scene.setPhysicsEnabled(true);
    mh::Material groundMaterial;
    prepareLit(groundMaterial);
    groundMaterial.setAlbedoColor({0.32f, 0.3f, 0.28f});
    mh::Material steel;
    prepareLit(steel);
    steel.setAlbedoColor({0.85f, 0.6f, 0.1f});
    mh::Material truckMaterial;
    prepareLit(truckMaterial);
    truckMaterial.setAlbedoColor({0.25f, 0.35f, 0.55f});
    // makeBox winds its faces inward, which is nothing to a case that only times it. Here
    // the plates are looked at and cast shadows, so theirs face out.
    auto box = makeBox(0.f);
    {
        std::vector<std::uint32_t> outward(box->indices(), box->indices() + box->indexCount());
        for (std::size_t at = 0; at + 2 < outward.size(); at += 3)
        {
            std::swap(outward[at + 1], outward[at + 2]);
        }
        box->setIndices(std::move(outward));
    }
    addSun(scene, false);
    mh::vector3 eye{0.5f, 4.5f, 8.f};
    mh::vector3 pitchYaw{-28.f, 0.f, 0.f};
    if (const char* view = std::getenv("MH_BENCH_SWARM_VIEW"))
    {
        float values[5] = {eye.x, eye.y, eye.z, pitchYaw.x, pitchYaw.y};
        std::sscanf(view, "%f,%f,%f,%f,%f", &values[0], &values[1], &values[2], &values[3], &values[4]);
        eye = {values[0], values[1], values[2]};
        pitchYaw = {values[3], values[4], 0.f};
    }
    if (mh::Camera* camera = addCamera(scene, eye, 60.f, 200.f))
    {
        camera->node()->setEulerDegrees(pitchYaw);
    }

    struct Plate
    {
        mh::Node* node = nullptr;
        mh::vector3 half;
        const mh::Material* material = nullptr;
    };
    std::vector<Plate> plates;
    const auto addPlate = [&](mh::Node* parent, const char* name, const mh::vector3& at, const mh::vector3& half,
                              mh::MotionType motion, const mh::Material& material) {
        mh::Node* node = scene.createEmptyNode(parent, name);
        node->setPosition(at);
        mh::Collider* collider = scene.addCollider(node);
        collider->setShape(mh::ColliderShape::Box);
        collider->setHalfExtents(half);
        collider->setMotionType(motion);
        plates.push_back({node, half, &material});
        return node;
    };

    // The floor, its top at 0.
    addPlate(&scene.root(), "ground", {0.f, -0.5f, 0.f}, {10.f, 0.5f, 10.f}, mh::MotionType::Static, groundMaterial);
    // The truck's bed, standing still: a floor 0.5 m up and four sides to 1 m.
    constexpr float kBedX = 2.6f;
    constexpr float kBedFloor = 0.5f;
    constexpr float kBedRim = 1.f;
    constexpr float kBedHalf = 0.8f;
    addPlate(&scene.root(), "bed", {kBedX, kBedFloor * 0.5f, 0.f}, {kBedHalf, kBedFloor * 0.5f, kBedHalf}, mh::MotionType::Static, truckMaterial);
    addPlate(&scene.root(), "bedLeft", {kBedX - kBedHalf - 0.1f, kBedRim * 0.5f, 0.f}, {0.1f, kBedRim * 0.5f, kBedHalf + 0.2f}, mh::MotionType::Static, truckMaterial);
    addPlate(&scene.root(), "bedRight", {kBedX + kBedHalf + 0.1f, kBedRim * 0.5f, 0.f}, {0.1f, kBedRim * 0.5f, kBedHalf + 0.2f}, mh::MotionType::Static, truckMaterial);
    addPlate(&scene.root(), "bedBack", {kBedX, kBedRim * 0.5f, -kBedHalf - 0.1f}, {kBedHalf, kBedRim * 0.5f, 0.1f}, mh::MotionType::Static, truckMaterial);
    addPlate(&scene.root(), "bedFront", {kBedX, kBedRim * 0.5f, kBedHalf + 0.1f}, {kBedHalf, kBedRim * 0.5f, 0.1f}, mh::MotionType::Static, truckMaterial);

    // The blade: a plate standing across the way, behind the column.
    mh::Node* blade = addPlate(&scene.root(), "blade", {-3.4f, 0.5f, 0.f}, {0.08f, 0.5f, 1.3f}, mh::MotionType::Kinematic, steel);
    // The bucket: a floor, a back and two sides, open to +x and above. It waits out of the way.
    mh::Node* bucket = scene.createEmptyNode(&scene.root(), "bucket");
    bucket->setPosition({-3.2f, 2.6f, 0.f});
    constexpr float kBucketHalf = 0.45f;
    constexpr float kBucketSide = 0.3f;
    addPlate(bucket, "bucketFloor", {0.f, 0.f, 0.f}, {kBucketHalf, 0.04f, kBucketHalf}, mh::MotionType::Kinematic, steel);
    addPlate(bucket, "bucketBack", {-kBucketHalf, kBucketSide, 0.f}, {0.04f, kBucketSide, kBucketHalf}, mh::MotionType::Kinematic, steel);
    addPlate(bucket, "bucketLeft", {0.f, kBucketSide, -kBucketHalf}, {kBucketHalf, kBucketSide, 0.04f}, mh::MotionType::Kinematic, steel);
    addPlate(bucket, "bucketRight", {0.f, kBucketSide, kBucketHalf}, {kBucketHalf, kBucketSide, 0.04f}, mh::MotionType::Kinematic, steel);

    // A cart that drives: a floor and four sides, all of them moving. It waits in a corner.
    mh::Node* cart = scene.createEmptyNode(&scene.root(), "cart");
    cart->setPosition({-2.6f, 0.1f, 2.8f});
    constexpr float kCartHalf = 0.5f;
    constexpr float kCartSide = 0.3f;
    addPlate(cart, "cartFloor", {0.f, 0.f, 0.f}, {kCartHalf, 0.04f, kCartHalf}, mh::MotionType::Kinematic, truckMaterial);
    addPlate(cart, "cartBack", {-kCartHalf, kCartSide, 0.f}, {0.04f, kCartSide, kCartHalf}, mh::MotionType::Kinematic, truckMaterial);
    addPlate(cart, "cartFront", {kCartHalf, kCartSide, 0.f}, {0.04f, kCartSide, kCartHalf}, mh::MotionType::Kinematic, truckMaterial);
    addPlate(cart, "cartLeft", {0.f, kCartSide, -kCartHalf}, {kCartHalf, kCartSide, 0.04f}, mh::MotionType::Kinematic, truckMaterial);
    addPlate(cart, "cartRight", {0.f, kCartSide, kCartHalf}, {kCartHalf, kCartSide, 0.04f}, mh::MotionType::Kinematic, truckMaterial);

    // The box from -0.5 to 3.5 m: the floor is five cells above its bottom.
    mh::Node* sandNode = scene.createLiquidVolumeNode(&scene.root(), "sand");
    sandNode->setPosition({0.f, 1.5f, 0.f});
    mh::LiquidVolume* sand = nullptr;
    for (const auto& object : sandNode->objects())
    {
        if (object && object->asLiquidVolume())
        {
            sand = object->asLiquidVolume();
        }
    }
    if (!sand)
    {
        result.check(false, "sand", "could not create the node");
        return result;
    }
    sand->setExtents({4.f, 2.f, 4.f});
    sand->setCellSize(0.1f);
    sand->setCapacity(60000);
    sand->setGranular(granular);
    sand->setColor({0.76f, 0.62f, 0.38f});
    if (const char* angle = std::getenv("MH_BENCH_SAND_ANGLE"))
    {
        sand->setFrictionAngle(static_cast<float>(std::atof(angle)));
    }
    if (const char* cohesion = std::getenv("MH_BENCH_SAND_COHESION"))
    {
        sand->setCohesion(static_cast<float>(std::atof(cohesion)));
    }
    mh::LiquidFill column;
    column.center = {-1.6f, 0.9f, 0.f};
    column.halfSize = {0.6f, 0.9f, 0.6f};
    sand->setInitialFills({column});

    session->onDraw = [&]() {
        for (const Plate& plate : plates)
        {
            const mh::Matrix4 world =
                plate.node->worldMatrix() * mh::Matrix4::scale({plate.half.x * 2.f, plate.half.y * 2.f, plate.half.z * 2.f});
            renderer.drawMesh(*box, *plate.material, world, 0, box->indexCount());
        }
    };
    int shotNumber = 0;
    const auto shoot = [&](const char* name) {
        const char* dump = std::getenv("MH_BENCH_DUMP");
        if (!dump)
        {
            return;
        }
        mh::Image shot;
        const bool wanted = renderer.requestPresentedCapture();
        session->frame(scene, kDt, true, nullptr);
        if (wanted && renderer.takePresentedCapture(shot) && !shot.empty())
        {
            const std::filesystem::path file = std::filesystem::path(dump) /
                (std::string(session->rendererName()) + "-t36-" + std::to_string(shotNumber++) + "-" + name + "-" +
                 std::to_string(shot.width) + "x" + std::to_string(shot.height) + ".rgba");
            if (std::FILE* out = std::fopen(file.string().c_str(), "wb"))
            {
                std::fwrite(shot.pixels.data(), 1, shot.pixels.size(), out);
                std::fclose(out);
            }
        }
    };
    std::vector<mh::LiquidParticle> particles;
    const auto read = [&]() {
        for (int i = 0; i < 20 && !sand->requestParticles(); ++i)
        {
            session->frame(scene, kDt, true, nullptr);
        }
        for (int i = 0; i < 200; ++i)
        {
            session->frame(scene, kDt, true, nullptr);
            if (sand->takeParticles(particles))
            {
                return true;
            }
        }
        return false;
    };
    struct Heap
    {
        int count = 0;
        int broken = 0;
        float top = 0.f;
        float centreX = 0.f;
        float reach = 0.f; // the distance from its middle that holds nine tenths of it
        float speed = 0.f;
    };
    const auto measure = [&](float lowX, float highX) {
        Heap heap;
        double sumX = 0.0;
        double sumZ = 0.0;
        double speed = 0.0;
        std::vector<float> heights;
        for (const mh::LiquidParticle& particle : particles)
        {
            const mh::vector3& p = particle.position;
            if (!(p.x == p.x) || !(p.y == p.y) || !(p.z == p.z))
            {
                ++heap.broken;
                continue;
            }
            if (p.x < lowX || p.x > highX)
            {
                continue;
            }
            ++heap.count;
            sumX += p.x;
            sumZ += p.z;
            speed += particle.velocity.length();
            heights.push_back(p.y);
        }
        if (heap.count == 0)
        {
            return heap;
        }
        heap.centreX = static_cast<float>(sumX / heap.count);
        const float centreZ = static_cast<float>(sumZ / heap.count);
        heap.speed = static_cast<float>(speed / heap.count);
        // The top: under the highest hundredth, so one grain thrown up does not count.
        std::sort(heights.begin(), heights.end());
        heap.top = heights[static_cast<std::size_t>(static_cast<double>(heights.size() - 1) * 0.99)];
        std::vector<float> far;
        for (const mh::LiquidParticle& particle : particles)
        {
            const mh::vector3& p = particle.position;
            if (p.x == p.x && p.x >= lowX && p.x <= highX)
            {
                far.push_back(std::sqrt((p.x - heap.centreX) * (p.x - heap.centreX) + (p.z - centreZ) * (p.z - centreZ)));
            }
        }
        std::sort(far.begin(), far.end());
        heap.reach = far[static_cast<std::size_t>(static_cast<double>(far.size() - 1) * 0.9)];
        return heap;
    };

    for (int i = 0; i < 10; ++i)
    {
        session->frame(scene, kDt, true, nullptr);
    }
    const bool first = read();
    const int poured = static_cast<int>(particles.size());
    result.check(first && poured > 7000, "fill", std::to_string(poured) + " particles in the column of 1.2 x 1.8 x 1.2 m");
    shoot("column");

    // The column falls: timed while it does.
    MeasureOptions options;
    options.warmup = 30;
    options.frames = 240;
    options.dt = kDt;
    options.onDraw = session->onDraw;
    const TimedRun run = session->measure(scene, options);
    takeRun(result, run);
    session->onDraw = options.onDraw;
    for (int i = 0; i < 120; ++i)
    {
        session->frame(scene, kDt, true, nullptr);
    }
    shoot("heap");
    Heap heap;
    if (read())
    {
        heap = measure(-10.f, 10.f);
        result.check(heap.count == poured && heap.broken == 0, "is kept", std::to_string(heap.count) + " of " + std::to_string(poured));
        // A liquid of this much is a sheet 3 cm deep over the floor.
        result.check(
            heap.top > 0.35f && heap.reach < 1.9f,
            "pile",
            "top at " + num(heap.top) + " m, nine tenths of the sand within " + num(heap.reach) + " m of the centre");
        result.check(heap.speed < 0.05f, "at rest", "mean speed " + num(heap.speed) + " m/s at 6.5 s");
    }
    else
    {
        result.check(false, "readback", "the particles did not come back");
    }
    // Its shadow: the heap under a low sun that casts, first as the sand is by default (it
    // casts none) and then casting. The ground beside it goes dark, and nothing else changes.
    if (granular)
    {
        mh::Node* sunNode = scene.root().find("Sun");
        mh::Light* sun = nullptr;
        if (sunNode)
        {
            for (const auto& object : sunNode->objects())
            {
                sun = object && object->asLight() ? object->asLight() : sun;
            }
        }
        if (sun)
        {
            const mh::quaternion was = sunNode->rotation();
            sunNode->setEulerDegrees({-32.f, 180.f, 0.f});
            sun->setCastShadows(true);
            const auto picture = [&](mh::Image& shot) {
                // The far map of the sun is drawn again every fourth frame.
                for (int i = 0; i < 6; ++i)
                {
                    session->frame(scene, kDt, true, nullptr);
                }
                const bool wanted = renderer.requestPresentedCapture();
                session->frame(scene, kDt, true, nullptr);
                return wanted && renderer.takePresentedCapture(shot) && !shot.empty();
            };
            mh::Image plain;
            mh::Image shaded;
            const bool first = picture(plain);
            shoot("unshaded");
            sand->setCastShadows(true);
            const bool second = picture(shaded);
            shoot("shaded");
            sand->setCastShadows(false);
            sun->setCastShadows(false);
            sunNode->setRotation(was);
            int darker = 0;
            int brighter = 0;
            if (first && second && plain.pixels.size() == shaded.pixels.size())
            {
                for (std::size_t at = 0; at + 3 < plain.pixels.size(); at += 4)
                {
                    const int before = int(plain.pixels[at]) + int(plain.pixels[at + 1]) + int(plain.pixels[at + 2]);
                    const int after = int(shaded.pixels[at]) + int(shaded.pixels[at + 1]) + int(shaded.pixels[at + 2]);
                    darker += after < before - 45 ? 1 : 0;
                    brighter += after > before + 45 ? 1 : 0;
                }
            }
            const int pixels = static_cast<int>(plain.pixels.size() / 4);
            result.check(
                first && second && darker > pixels / 1000 && brighter < darker / 8,
                "shadow",
                std::to_string(darker) + " pixels darker when casting a shadow, " + std::to_string(brighter) +
                    " brighter, of " + std::to_string(pixels));
        }
        else
        {
            result.check(false, "shadow", "the scene has no sun");
        }
    }
    // It is still a heap a while later: it does not creep flat.
    for (int i = 0; i < 300; ++i)
    {
        session->frame(scene, kDt, true, nullptr);
    }
    if (read())
    {
        const Heap later = measure(-10.f, 10.f);
        result.check(
            later.top > heap.top * 0.9f,
            "holds",
            "top at " + num(later.top) + " m five seconds later (before " + num(heap.top) + ")");
        heap = later;
    }

    // The blade goes 2.6 m at 1 m/s and stops.
    for (int i = 0; i < 156; ++i)
    {
        blade->setPosition({-3.4f + static_cast<float>(i + 1) * kDt, 0.5f, 0.f});
        session->frame(scene, kDt, true, nullptr);
    }
    for (int i = 0; i < 90; ++i)
    {
        session->frame(scene, kDt, true, nullptr);
    }
    shoot("pushed");
    if (read())
    {
        const Heap pushed = measure(-10.f, 10.f);
        int behind = 0;
        for (const mh::LiquidParticle& particle : particles)
        {
            behind += particle.position.x < -1.f && std::fabs(particle.position.z) < 1.1f ? 1 : 0;
        }
        result.check(
            pushed.centreX > heap.centreX + 1.f && behind < poured / 50,
            "push",
            "the centre of the heap went from x " + num(heap.centreX) + " to " + num(pushed.centreX) + " m; " +
                std::to_string(behind) + " particles stayed behind the blade");
        result.check(pushed.top > 0.35f, "push, pile", "top at " + num(pushed.top) + " m after the push");
        heap = pushed;
    }

    // The bucket comes down behind the heap, goes into it along the ground, lifts, carries
    // over the bed and tips.
    const auto moveBucket = [&](const mh::vector3& from, const mh::vector3& to, float tiltFrom, float tiltTo, int frames) {
        for (int i = 0; i < frames; ++i)
        {
            const float t = static_cast<float>(i + 1) / static_cast<float>(frames);
            bucket->setPosition(from + (to - from) * t);
            bucket->setEulerDegrees({0.f, 0.f, tiltFrom + (tiltTo - tiltFrom) * t});
            session->frame(scene, kDt, true, nullptr);
        }
    };
    blade->setPosition({-3.4f, 3.f, 0.f});
    const float startX = heap.centreX - 1.9f;
    const mh::vector3 above{startX, 2.6f, 0.f};
    const mh::vector3 down{startX, 0.1f, 0.f};
    const mh::vector3 in{heap.centreX + 0.1f, 0.1f, 0.f};
    const mh::vector3 up{heap.centreX + 0.1f, 1.9f, 0.f};
    const mh::vector3 over{kBedX - 0.55f, 1.9f, 0.f};
    moveBucket({-3.2f, 2.6f, 0.f}, above, 0.f, 0.f, 30);
    moveBucket(above, down, 0.f, 0.f, 90);
    moveBucket(down, in, 0.f, 0.f, 150);
    shoot("scoop");
    moveBucket(in, up, 0.f, 0.f, 120);
    shoot("lifted");
    int carried = 0;
    if (read())
    {
        for (const mh::LiquidParticle& particle : particles)
        {
            carried += particle.position.y > 1.6f ? 1 : 0;
        }
        result.check(carried > 300, "bucket", std::to_string(carried) + " particles lifted to 1.9 m");
    }
    moveBucket(up, over, 0.f, 0.f, 150);
    shoot("over");
    moveBucket(over, over, 0.f, -75.f, 90);
    for (int i = 0; i < 150; ++i)
    {
        session->frame(scene, kDt, true, nullptr);
    }
    shoot("tipped");
    if (read())
    {
        int inBed = 0;
        int through = 0;
        double bedSpeed = 0.0;
        for (const mh::LiquidParticle& particle : particles)
        {
            const mh::vector3& p = particle.position;
            const bool overBed = std::fabs(p.x - kBedX) < kBedHalf && std::fabs(p.z) < kBedHalf;
            if (overBed && p.y > kBedFloor - 0.02f && p.y < kBedRim + 0.6f)
            {
                ++inBed;
                bedSpeed += particle.velocity.length();
            }
            if (overBed && p.y < kBedFloor - 0.12f)
            {
                ++through;
            }
        }
        bedSpeed /= std::max(1, inBed);
        result.check(
            carried > 0 && inBed > carried / 2 && through == 0,
            "tip over",
            std::to_string(inBed) + " particles in the tipper bed of " + std::to_string(carried) + " lifted; " +
                std::to_string(through) + " under its floor; mean speed " + num(static_cast<float>(bedSpeed)) + " m/s");
        result.check(
            static_cast<int>(particles.size()) == poured,
            "is kept, at the end",
            std::to_string(particles.size()) + " of " + std::to_string(poured));
    }

    // The angle it rests at: everything away, then a thin stream poured on one spot for
    // six seconds makes a cone, and the slope of its side is measured.
    bucket->setPosition({-3.2f, 3.f, 3.f});
    bucket->setEulerDegrees({0.f, 0.f, 0.f});
    sand->clear();
    for (int i = 0; i < 5; ++i)
    {
        session->frame(scene, kDt, true, nullptr);
    }
    constexpr float kPourX = -1.2f;
    for (int i = 0; i < 360; ++i)
    {
        // As much as the mouth lets through at this speed: 0.16 m2 at 3 m/s.
        sand->emit({kPourX, 1.3f, 0.f}, {0.2f, 0.05f, 0.2f}, {0.f, -3.f, 0.f}, 30);
        session->frame(scene, kDt, true, nullptr);
    }
    for (int i = 0; i < 180; ++i)
    {
        session->frame(scene, kDt, true, nullptr);
    }
    shoot("cone");
    if (read())
    {
        // The top of the cone in rings 10 cm wide round the stream, and the line through
        // the rings of its side.
        constexpr int kRings = 24;
        float tops[kRings];
        std::fill(tops, tops + kRings, -1.f);
        for (const mh::LiquidParticle& particle : particles)
        {
            const mh::vector3& p = particle.position;
            const float away = std::sqrt((p.x - kPourX) * (p.x - kPourX) + p.z * p.z);
            const int ring = static_cast<int>(away / 0.1f);
            if (ring < kRings)
            {
                tops[ring] = std::max(tops[ring], p.y);
            }
        }
        const float peak = std::max(tops[0], tops[1]);
        double sumR = 0.0;
        double sumH = 0.0;
        double sumRR = 0.0;
        double sumRH = 0.0;
        int used = 0;
        for (int ring = 0; ring < kRings; ++ring)
        {
            // The side: under the rounded top, above the thin foot.
            if (tops[ring] < peak * 0.2f || tops[ring] > peak * 0.85f)
            {
                continue;
            }
            const double r = (static_cast<double>(ring) + 0.5) * 0.1;
            sumR += r;
            sumH += tops[ring];
            sumRR += r * r;
            sumRH += r * tops[ring];
            ++used;
        }
        float slope = 0.f;
        if (used >= 3)
        {
            const double fall = (used * sumRH - sumR * sumH) / std::max(1.0e-9, used * sumRR - sumR * sumR);
            slope = static_cast<float>(std::atan(-fall) * 180.0 / 3.14159265);
        }
        const float asked = sand->frictionAngle();
        result.check(
            !granular || (used >= 3 && slope > asked - 12.f && slope < asked + 8.f),
            "angle of repose",
            "a cone " + num(peak) + " m tall with the slope at " + num(slope) + " degrees (asked " + num(asked) + ", " +
                std::to_string(used) + " rings)");
    }

    // A load that is driven away: sand is poured into the cart, the cart goes 2.5 m at
    // 1.25 m/s and stops, and the sand is still in it.
    sand->clear();
    for (int i = 0; i < 5; ++i)
    {
        session->frame(scene, kDt, true, nullptr);
    }
    const mh::vector3 cartStart{-2.6f, 0.1f, 2.8f};
    for (int i = 0; i < 80; ++i)
    {
        sand->emit({cartStart.x, 1.f, cartStart.z}, {0.25f, 0.05f, 0.25f}, {0.f, -2.f, 0.f}, 12);
        session->frame(scene, kDt, true, nullptr);
    }
    for (int i = 0; i < 120; ++i)
    {
        session->frame(scene, kDt, true, nullptr);
    }
    const auto inCart = [&](const mh::vector3& at) {
        int count = 0;
        for (const mh::LiquidParticle& particle : particles)
        {
            const mh::vector3& p = particle.position;
            count += std::fabs(p.x - at.x) < kCartHalf && std::fabs(p.z - at.z) < kCartHalf && p.y > at.y - 0.05f && p.y < at.y + 1.2f ? 1 : 0;
        }
        return count;
    };
    int loaded = 0;
    if (read())
    {
        loaded = inCart(cartStart);
    }
    shoot("loaded");
    mh::vector3 cartAt = cartStart;
    for (int i = 0; i < 120; ++i)
    {
        cartAt.x = cartStart.x + 2.5f * static_cast<float>(i + 1) / 120.f;
        cart->setPosition(cartAt);
        session->frame(scene, kDt, true, nullptr);
    }
    for (int i = 0; i < 90; ++i)
    {
        session->frame(scene, kDt, true, nullptr);
    }
    shoot("driven");
    if (read())
    {
        const int kept = inCart(cartAt);
        result.check(
            !granular || (loaded > 500 && kept > loaded * 9 / 10),
            "travelling load",
            std::to_string(kept) + " particles still in the cart after 2.5 m, of " + std::to_string(loaded) + " loaded");
    }
    result.check(
        run.medianWall < 16.7f,
        "frame",
        num(run.medianWall) + " ms, GPU " + num(run.medianGpu) + " ms, submit " + num(run.medianRecord) + " ms, p99 " +
            num(run.p99Wall));
    result.extra["gpuMs"] = run.medianGpu;
    session->onDraw = nullptr;
    return result;
}

// One still card in front of the camera, drawn plain and then with each option of the
// particle shader, and the pictures told apart: emission (brighter), dissolve
// (less of the card, and an edge of its own colour), and the blend between two frames of a
// sheet (the two halves of the texture laid over each other, so the picture is the same on
// both sides, where one frame alone is not).
CaseResult runT37(Session* session)
{
    CaseResult result;
    result.id = "T37";
    if (!needRenderer(session, result))
    {
        return result;
    }
    mh::RenderSystem& renderer = session->renderer();
    constexpr float kDt = 1.f / 60.f;

    mh::Scene scene;
    SceneExit guard{&scene, &renderer};
    addCamera(scene, {0.f, 0.f, 5.f}, 60.f, 200.f);
    mh::Node* node = scene.createParticleNode(&scene.root(), "Card");
    mh::ParticleEmitter* emitter = nullptr;
    for (const auto& object : node->objects())
    {
        emitter = object && object->asParticleEmitter() ? object->asParticleEmitter() : emitter;
    }
    if (!emitter)
    {
        result.check(false, "emitter", "not created");
        return result;
    }
    emitter->setPlaying(false);
    emitter->setRate(0.f);
    emitter->setLifetime(1000.f);
    emitter->setSize(2.5f);
    emitter->setVelocity({0.f, 0.f, 0.f});
    emitter->setSpeedMin(0.f);
    emitter->setSpeedMax(0.f);
    emitter->setSpread(0.f);
    emitter->setGravityEnabled(false);
    emitter->setColor({0.2f, 0.35f, 0.7f});
    {
        mh::FloatOverLifetimeModule flat;
        flat.enabled = false;
        emitter->setSizeOverLifetime(flat);
        emitter->setAlphaOverLifetime(flat);
    }
    emitter->emitBurst(1);

    struct Picture
    {
        bool taken = false;
        int width = 0;
        int height = 0;
        std::size_t covered = 0;   // pixels that are not the background's
        double light = 0.0;        // sum of the three channels over those
        std::size_t green = 0;     // pixels where green leads red and blue by far
        double lopsided = 0.0;     // how unlike its own mirror image the picture is
    };
    const auto shoot = [&](const char* name) {
        Picture picture;
        for (int i = 0; i < 4; ++i)
        {
            session->frame(scene, kDt, false, nullptr);
        }
        mh::Image shot;
        const bool wanted = renderer.requestPresentedCapture();
        session->frame(scene, kDt, false, nullptr);
        picture.taken = wanted && renderer.takePresentedCapture(shot) && !shot.empty();
        if (!picture.taken)
        {
            return picture;
        }
        picture.width = shot.width;
        picture.height = shot.height;
        const std::uint8_t* corner = shot.pixels.data();
        const auto at = [&](int x, int y) { return shot.pixels.data() + (static_cast<std::size_t>(y) * shot.width + x) * 4; };
        for (int y = 0; y < shot.height; ++y)
        {
            for (int x = 0; x < shot.width; ++x)
            {
                const std::uint8_t* pixel = at(x, y);
                if (std::abs(pixel[0] - corner[0]) + std::abs(pixel[1] - corner[1]) + std::abs(pixel[2] - corner[2]) > 24)
                {
                    ++picture.covered;
                    picture.light += pixel[0] + pixel[1] + pixel[2];
                    if (pixel[1] > pixel[0] + 40 && pixel[1] > pixel[2] + 40)
                    {
                        ++picture.green;
                    }
                }
                if (x < shot.width / 2)
                {
                    const std::uint8_t* mirror = at(shot.width - 1 - x, y);
                    picture.lopsided += std::abs(pixel[0] - mirror[0]) + std::abs(pixel[1] - mirror[1]) +
                                        std::abs(pixel[2] - mirror[2]);
                }
            }
        }
        if (const char* dump = std::getenv("MH_BENCH_DUMP"))
        {
            const std::filesystem::path file = std::filesystem::path(dump) /
                (std::string(session->rendererName()) + "-t37-" + name + "-" + std::to_string(shot.width) + "x" +
                 std::to_string(shot.height) + ".rgba");
            if (std::FILE* out = std::fopen(file.string().c_str(), "wb"))
            {
                std::fwrite(shot.pixels.data(), 1, shot.pixels.size(), out);
                std::fclose(out);
            }
        }
        return picture;
    };

    const Picture plain = shoot("plain");
    result.check(plain.taken && plain.covered > 2000, "card",
                 std::to_string(plain.covered) + " pixels covered, light " + num(static_cast<float>(plain.light / 1000.0)) + "k");
    if (!plain.taken || plain.covered == 0)
    {
        return result;
    }
    const double plainMean = plain.light / static_cast<double>(plain.covered);

    // Emission 1 written out is the picture it was.
    emitter->setEmission(4.f);
    const Picture bright = shoot("emission");
    const double brightMean = bright.covered ? bright.light / static_cast<double>(bright.covered) : 0.0;
    result.check(bright.taken && brightMean > plainMean * 1.15, "emission",
                 "mean per pixel " + num(static_cast<float>(plainMean)) + " -> " + num(static_cast<float>(brightMean)) + " with emission 4");
    emitter->setEmission(1.f);

    // Dissolve half way: less card, and an edge of its own green.
    mh::ParticleEmitter::CutoffSettings cutoff;
    cutoff.enabled = true;
    cutoff.threshold.mode = mh::CurveMode::Constant;
    cutoff.threshold.constant = 0.5f;
    cutoff.edgeWidth = 0.25f;
    cutoff.edgeColor = {0.f, 1.f, 0.f};
    cutoff.edgeIntensity = 3.f;
    emitter->setCutoff(cutoff);
    const Picture cut = shoot("cutoff");
    result.check(cut.taken && cut.covered < plain.covered * 9 / 10 && cut.covered > plain.covered / 20, "dissolve",
                 std::to_string(plain.covered) + " -> " + std::to_string(cut.covered) + " pixels with threshold 0.5");
    result.check(cut.green > 200 && plain.green == 0, "edge",
                 std::to_string(cut.green) + " pixels of the edge colour (undissolved, " + std::to_string(plain.green) + ")");
    cutoff.threshold.constant = 1.f;
    emitter->setCutoff(cutoff);
    const Picture gone = shoot("cutoff-all");
    result.check(gone.taken && gone.covered < plain.covered / 100, "dissolved",
                 std::to_string(gone.covered) + " pixels with threshold 1");
    cutoff.enabled = false;
    emitter->setCutoff(cutoff);
    const Picture back = shoot("back");
    result.check(back.taken && back.covered == plain.covered && std::fabs(back.light - plain.light) < plain.light * 0.001,
                 "with nothing", "everything off, the picture from the start: " + std::to_string(back.covered) + " pixels");

    // A sheet of two frames side by side: each frame is half of the texture, so a card of
    // one frame is not its own mirror image. Half way between the two, with the blend, both
    // halves lie over each other and it is.
    emitter->setColumns(2);
    emitter->setRows(1);
    emitter->setFrameCount(2);
    {
        mh::FloatOverLifetimeModule frame;
        frame.enabled = true;
        frame.curve.mode = mh::CurveMode::Constant;
        frame.curve.constant = 0.25f; // a quarter of two frames: half way from the first to the second
        emitter->setFrameOverTime(frame);
    }
    const Picture jump = shoot("sheet");
    emitter->setFrameBlend(true);
    const Picture blended = shoot("sheet-blend");
    result.check(jump.taken && blended.taken && jump.lopsided > 1000.0 && blended.lopsided < jump.lopsided * 0.25,
                 "frame blend",
                 "difference from its mirror " + num(static_cast<float>(jump.lopsided / 1000.0)) + "k -> " +
                     num(static_cast<float>(blended.lopsided / 1000.0)) + "k");
    return result;
}

// A still card 0.2 m in front of a wall, and how much of it is left as the fade distance of
// the soft particles grows past that: the card's part of the picture is told from the wall
// alone (the particles hidden). Then the wall far away, where no distance fades anything,
// and the camera fade, which is the emitter's own. Twice: a card under the 16 pixels from
// which a card goes to the half-resolution pass (HalfRes.h), drawn at full resolution, and
// a large one, drawn in that pass.
CaseResult runT38(Session* session)
{
    CaseResult result;
    result.id = "T38";
    if (!needRenderer(session, result))
    {
        return result;
    }
    mh::RenderSystem& renderer = session->renderer();
    constexpr float kDt = 1.f / 60.f;

    mh::Scene scene;
    SceneExit guard{&scene, &renderer};
    addCamera(scene, {0.f, 0.f, 5.f}, 60.f, 200.f);
    addSun(scene, false);
    mh::Material material;
    prepareLit(material);
    auto box = makeBox(0.f);
    mh::Node* wall = scene.createEmptyNode(&scene.root(), "wall");
    {
        auto object = std::make_unique<mh::GameObject>();
        object->setMesh(box.get());
        object->addMaterial(&material);
        wall->attach(std::move(object));
    }
    // Thin, so that whichever of its two faces a backend draws (the box is wound inside
    // out) is 0.2 m behind the card, within a centimetre.
    wall->setScale({40.f, 40.f, 0.02f});
    const mh::vector3 wallNear{0.f, 0.f, -0.2f};
    wall->setPosition(wallNear);

    mh::Node* node = scene.createParticleNode(&scene.root(), "Card");
    // Off the middle of the picture: a backend that read the depth of a mirrored row or
    // column would find the wall somewhere else and fade nothing.
    node->setPosition({0.9f, 0.7f, 0.f});
    mh::ParticleEmitter* emitter = nullptr;
    for (const auto& object : node->objects())
    {
        emitter = object && object->asParticleEmitter() ? object->asParticleEmitter() : emitter;
    }
    if (!emitter)
    {
        result.check(false, "emitter", "not created");
        return result;
    }
    emitter->setPlaying(false);
    emitter->setRate(0.f);
    emitter->setLifetime(1000.f);
    emitter->setVelocity({0.f, 0.f, 0.f});
    emitter->setSpeedMin(0.f);
    emitter->setSpeedMax(0.f);
    emitter->setSpread(0.f);
    emitter->setGravityEnabled(false);
    emitter->setColor({0.1f, 0.2f, 0.9f});
    {
        mh::FloatOverLifetimeModule flat;
        flat.enabled = false;
        emitter->setSizeOverLifetime(flat);
        emitter->setAlphaOverLifetime(flat);
    }

    const auto shoot = [&](const std::string& name, mh::Image& shot) {
        for (int i = 0; i < 4; ++i)
        {
            session->frame(scene, kDt, false, nullptr);
        }
        const bool wanted = renderer.requestPresentedCapture();
        session->frame(scene, kDt, false, nullptr);
        const bool taken = wanted && renderer.takePresentedCapture(shot) && !shot.empty();
        if (const char* dump = taken ? std::getenv("MH_BENCH_DUMP") : nullptr)
        {
            const std::filesystem::path file = std::filesystem::path(dump) /
                (std::string(session->rendererName()) + "-t38-" + name + "-" + std::to_string(shot.width) + "x" +
                 std::to_string(shot.height) + ".rgba");
            if (std::FILE* out = std::fopen(file.string().c_str(), "wb"))
            {
                std::fwrite(shot.pixels.data(), 1, shot.pixels.size(), out);
                std::fclose(out);
            }
        }
        return taken;
    };
    // How unlike the picture of the wall alone a picture is: the card's part of it.
    const auto apart = [](const mh::Image& a, const mh::Image& b) {
        double sum = 0.0;
        if (a.width != b.width || a.height != b.height)
        {
            return sum;
        }
        for (std::size_t i = 0; i + 3 < a.pixels.size() && i + 3 < b.pixels.size(); i += 4)
        {
            sum += std::abs(a.pixels[i] - b.pixels[i]) + std::abs(a.pixels[i + 1] - b.pixels[i + 1]) +
                   std::abs(a.pixels[i + 2] - b.pixels[i + 2]);
        }
        return sum;
    };

    const float sizes[2] = {0.05f, 4.f};
    const char* labels[2] = {"full", "half"};
    for (int s = 0; s < 2; ++s)
    {
        const std::string tag = labels[s];
        emitter->restart();
        emitter->setPlaying(false);
        emitter->setSize(sizes[s]);
        emitter->setSoftDistance(0.f);
        emitter->setCameraFade(0.f, 0.f);
        emitter->emitBurst(1);
        wall->setPosition(wallNear);

        mh::Image empty;
        scene.setParticlesHidden(true);
        const bool emptyTaken = shoot(tag + "-wall", empty);
        scene.setParticlesHidden(false);
        const auto card = [&](const std::string& name) {
            mh::Image shot;
            return shoot(tag + "-" + name, shot) ? apart(shot, empty) : -1.0;
        };
        const double plain = card("plain");
        result.check(emptyTaken && plain > 500.0, "card " + tag, "differs from the wall alone by " + num(static_cast<float>(plain / 1000.0)) + "k");
        if (!emptyTaken || plain <= 0.0)
        {
            continue;
        }
        // The wall is 0.2 m behind: a distance under that leaves the card whole, 0.4 m
        // half of it, 4 m a twentieth.
        emitter->setSoftDistance(0.1f);
        const double whole = card("soft-01");
        emitter->setSoftDistance(0.4f);
        const double half = card("soft-04");
        emitter->setSoftDistance(4.f);
        const double faint = card("soft-4");
        result.check(std::fabs(whole - plain) < plain * 0.04, "soft 0.1 " + tag,
                     "wall at 0.2 m, distance 0.1: " + num(static_cast<float>(whole / plain * 100.0)) + " % of the card");
        result.check(half > plain * 0.25 && half < plain * 0.8, "soft 0.4 " + tag,
                     "distance 0.4: " + num(static_cast<float>(half / plain * 100.0)) + " %");
        result.check(faint >= 0.0 && faint < plain * 0.2 && faint < half, "soft 4 " + tag,
                     "distance 4: " + num(static_cast<float>(faint / plain * 100.0)) + " %");

        // The wall 60 m back: the same distances fade nothing.
        wall->setPosition({0.f, 0.f, -60.f});
        emitter->setSoftDistance(0.f);
        scene.setParticlesHidden(true);
        shoot(tag + "-far-wall", empty);
        scene.setParticlesHidden(false);
        const double farPlain = card("far-plain");
        emitter->setSoftDistance(4.f);
        const double farSoft = card("far-soft-4");
        result.check(farPlain > 0.0 && std::fabs(farSoft - farPlain) < farPlain * 0.04, "far wall " + tag,
                     "distance 4 with the wall at 60 m: " + num(static_cast<float>(farSoft / std::max(1.0, farPlain) * 100.0)) + " %");
        emitter->setSoftDistance(0.f);

        // The camera is 5 m from the card: half of it between 4 and 6, all of it past 2.
        emitter->setCameraFade(4.f, 6.f);
        const double faded = card("camera-4-6");
        emitter->setCameraFade(1.f, 2.f);
        const double clear = card("camera-1-2");
        result.check(faded > farPlain * 0.25 && faded < farPlain * 0.8, "camera 4-6 " + tag,
                     num(static_cast<float>(faded / std::max(1.0, farPlain) * 100.0)) + " %");
        result.check(std::fabs(clear - farPlain) < farPlain * 0.04, "camera 1-2 " + tag,
                     num(static_cast<float>(clear / std::max(1.0, farPlain) * 100.0)) + " %");
    }
    return result;
}

// A ribbon through three still particles, with their cards off: nothing is drawn without it,
// a strip is with it, and a wider one covers more. Where the strip is tells that it joins
// the particles in the order they were born: the middle one is high, so the strip's top is
// near the top of the picture only over the middle of it.
CaseResult runT39(Session* session)
{
    CaseResult result;
    result.id = "T39";
    if (!needRenderer(session, result))
    {
        return result;
    }
    mh::RenderSystem& renderer = session->renderer();
    constexpr float kDt = 1.f / 60.f;

    mh::Scene scene;
    SceneExit guard{&scene, &renderer};
    addCamera(scene, {0.f, 0.f, 5.f}, 60.f, 200.f);
    // A wall far behind, so that a picture without the ribbon is a picture of something:
    // WebGPU draws a red triangle of its own in a frame with no draw at all.
    addSun(scene, false);
    mh::Material material;
    prepareLit(material);
    auto box = makeBox(0.f);
    {
        mh::Node* wall = scene.createEmptyNode(&scene.root(), "wall");
        auto object = std::make_unique<mh::GameObject>();
        object->setMesh(box.get());
        object->addMaterial(&material);
        wall->attach(std::move(object));
        wall->setScale({200.f, 200.f, 0.1f});
        wall->setPosition({0.f, 0.f, -30.f});
    }
    mh::Node* node = scene.createParticleNode(&scene.root(), "Ribbon");
    mh::ParticleEmitter* emitter = nullptr;
    for (const auto& object : node->objects())
    {
        emitter = object && object->asParticleEmitter() ? object->asParticleEmitter() : emitter;
    }
    if (!emitter)
    {
        result.check(false, "emitter", "not created");
        return result;
    }
    emitter->setPlaying(false);
    emitter->setRate(0.f);
    emitter->setLifetime(1000.f);
    emitter->setSize(0.5f);
    emitter->setVelocity({0.f, 0.f, 0.f});
    emitter->setSpeedMin(0.f);
    emitter->setSpeedMax(0.f);
    emitter->setSpread(0.f);
    emitter->setGravityEnabled(false);
    emitter->setColor({0.2f, 0.9f, 0.3f});
    emitter->setRenderMode(mh::ParticleRenderMode::None);
    {
        mh::FloatOverLifetimeModule flat;
        flat.enabled = false;
        emitter->setSizeOverLifetime(flat);
        emitter->setAlphaOverLifetime(flat);
    }
    const mh::vector3 places[3] = {{-2.f, -0.5f, 0.f}, {0.f, 1.f, 0.f}, {2.f, -0.5f, 0.f}};
    for (const mh::vector3& place : places)
    {
        node->setPosition(place);
        // The node's place reaches the emitter with the frame.
        session->frame(scene, kDt, false, nullptr);
        emitter->emitBurst(1);
    }

    struct Picture
    {
        bool taken = false;
        std::size_t covered = 0;
        int width = 0;
        int height = 0;
        // The first covered row over the middle of the picture and a tenth of it to the left.
        int topMiddle = -1;
        int topLeft = -1;
    };
    // The picture without the ribbon: what a pixel of the ribbon is told from.
    mh::Image bare;
    const auto shoot = [&](const char* name) {
        Picture picture;
        for (int i = 0; i < 4; ++i)
        {
            session->frame(scene, kDt, false, nullptr);
        }
        mh::Image shot;
        const bool wanted = renderer.requestPresentedCapture();
        session->frame(scene, kDt, false, nullptr);
        picture.taken = wanted && renderer.takePresentedCapture(shot) && !shot.empty();
        if (!picture.taken)
        {
            return picture;
        }
        picture.width = shot.width;
        picture.height = shot.height;
        if (bare.empty())
        {
            bare = shot;
        }
        for (int y = 0; y < shot.height && bare.pixels.size() == shot.pixels.size(); ++y)
        {
            for (int x = 0; x < shot.width; ++x)
            {
                const std::size_t at = (static_cast<std::size_t>(y) * shot.width + x) * 4;
                const std::uint8_t* pixel = shot.pixels.data() + at;
                const std::uint8_t* corner = bare.pixels.data() + at;
                if (std::abs(pixel[0] - corner[0]) + std::abs(pixel[1] - corner[1]) + std::abs(pixel[2] - corner[2]) > 24)
                {
                    ++picture.covered;
                    if (std::abs(x - shot.width / 2) < shot.width / 40 && picture.topMiddle < 0)
                    {
                        picture.topMiddle = y;
                    }
                    if (std::abs(x - shot.width * 2 / 5) < shot.width / 40 && picture.topLeft < 0)
                    {
                        picture.topLeft = y;
                    }
                }
            }
        }
        if (const char* dump = std::getenv("MH_BENCH_DUMP"))
        {
            const std::filesystem::path file = std::filesystem::path(dump) /
                (std::string(session->rendererName()) + "-t39-" + name + "-" + std::to_string(shot.width) + "x" +
                 std::to_string(shot.height) + ".rgba");
            if (std::FILE* out = std::fopen(file.string().c_str(), "wb"))
            {
                std::fwrite(shot.pixels.data(), 1, shot.pixels.size(), out);
                std::fclose(out);
            }
        }
        return picture;
    };

    const Picture none = shoot("none");
    result.check(none.taken, "no belt", "the picture of the wall alone, with the cards off");
    mh::ParticleEmitter::RibbonSettings ribbon;
    ribbon.enabled = true;
    ribbon.width = 0.3f;
    emitter->setRibbon(ribbon);
    const Picture thin = shoot("thin");
    result.check(thin.taken && thin.covered > 3000, "belt", std::to_string(thin.covered) + " pixels with width 0.3");
    // The strip climbs to the middle particle: over the middle of the picture its top is
    // well above its top a tenth of the picture to the left. Rows count down or up with the
    // backend's capture, so only how far apart they are is asked.
    result.check(
        thin.topMiddle >= 0 && thin.topLeft >= 0 && std::abs(thin.topMiddle - thin.topLeft) > thin.height / 12,
        "by all three",
        "highest row at the centre " + std::to_string(thin.topMiddle) + ", on the left " + std::to_string(thin.topLeft));
    ribbon.width = 0.9f;
    emitter->setRibbon(ribbon);
    const Picture wide = shoot("wide");
    result.check(wide.taken && wide.covered > thin.covered * 2, "width",
                 std::to_string(thin.covered) + " -> " + std::to_string(wide.covered) + " pixels with width 0.9");
    ribbon.widthTail = 0.f;
    ribbon.widthHead = 0.f;
    emitter->setRibbon(ribbon);
    const Picture tapered = shoot("tapered");
    result.check(tapered.taken && tapered.covered < wide.covered * 3 / 4 && tapered.covered > wide.covered / 4, "tips",
                 std::to_string(wide.covered) + " -> " + std::to_string(tapered.covered) + " pixels with the tips at zero");
    return result;
}

// One still card and a second texture over it, each way of mixing told apart in the
// picture: a mask that leaves one half of the card, the same turned round by a negative
// scale and slid by the scroll, a colour laid over, added and taken away, and a texture
// that pushes the first one's coordinate. Twice: a large card, which is drawn in the
// half-resolution pass (HalfRes.h), and one under its 16 pixels, drawn at full resolution.
CaseResult runT40(Session* session)
{
    CaseResult result;
    result.id = "T40";
    if (!needRenderer(session, result))
    {
        return result;
    }
    mh::RenderSystem& renderer = session->renderer();
    constexpr float kDt = 1.f / 60.f;

    // The three second textures, as files: the scene loads a second texture by its path.
    std::error_code ec;
    const std::filesystem::path folder = std::filesystem::temp_directory_path(ec) / "mh-bench-t40";
    std::filesystem::create_directories(folder, ec);
    const auto writeTexture = [&](const char* name, const std::uint8_t left[4], const std::uint8_t right[4]) {
        mh::Image image;
        image.width = 64;
        image.height = 64;
        image.format = mh::PixelFormat::RGBA8Unorm;
        image.pixels.resize(64 * 64 * 4);
        for (int y = 0; y < 64; ++y)
        {
            for (int x = 0; x < 64; ++x)
            {
                const std::uint8_t* from = x < 32 ? left : right;
                std::copy(from, from + 4, image.pixels.begin() + (y * 64 + x) * 4);
            }
        }
        const std::filesystem::path file = folder / name;
        return mh::saveImage(file, image) ? file.generic_string() : std::string();
    };
    const std::uint8_t black[4] = {0, 0, 0, 255};
    const std::uint8_t white[4] = {255, 255, 255, 255};
    const std::uint8_t clear[4] = {0, 0, 0, 0};
    const std::uint8_t green[4] = {0, 255, 0, 255};
    // Full red and a middle green: a push along U alone.
    const std::uint8_t push[4] = {255, 128, 0, 255};
    const std::string maskFile = writeTexture("mask.png", black, white);
    const std::string greenFile = writeTexture("green.png", clear, green);
    const std::string pushFile = writeTexture("push.png", push, push);
    if (maskFile.empty() || greenFile.empty() || pushFile.empty())
    {
        result.check(false, "textures", "could not write them to " + folder.string());
        return result;
    }

    mh::Scene scene;
    SceneExit guard{&scene, &renderer};
    addCamera(scene, {0.f, 0.f, 5.f}, 60.f, 200.f);
    mh::Node* node = scene.createParticleNode(&scene.root(), "Card");
    mh::ParticleEmitter* emitter = nullptr;
    for (const auto& object : node->objects())
    {
        emitter = object && object->asParticleEmitter() ? object->asParticleEmitter() : emitter;
    }
    if (!emitter)
    {
        result.check(false, "emitter", "not created");
        return result;
    }
    emitter->setPlaying(false);
    emitter->setRate(0.f);
    emitter->setLifetime(1000.f);
    emitter->setVelocity({0.f, 0.f, 0.f});
    emitter->setSpeedMin(0.f);
    emitter->setSpeedMax(0.f);
    emitter->setSpread(0.f);
    emitter->setGravityEnabled(false);
    emitter->setColor({0.2f, 0.35f, 0.7f});
    {
        mh::FloatOverLifetimeModule flat;
        flat.enabled = false;
        emitter->setSizeOverLifetime(flat);
        emitter->setAlphaOverLifetime(flat);
    }

    struct Picture
    {
        bool taken = false;
        std::size_t covered = 0; // pixels that are not the background's
        std::size_t left = 0;    // of those, the ones in the left half of the picture
        double light = 0.0;      // sum of the three channels over the covered ones
        std::size_t green = 0;   // pixels where green leads red and blue by far
        double centre = 0.0;     // mean column of the covered ones, from the middle, in pixels
        double middleRow = 0.0;  // and their mean row
    };
    const auto shoot = [&](const std::string& name) {
        Picture picture;
        mh::Image shot;
        const bool wanted = renderer.requestPresentedCapture();
        session->frame(scene, kDt, false, nullptr);
        picture.taken = wanted && renderer.takePresentedCapture(shot) && !shot.empty();
        if (!picture.taken)
        {
            return picture;
        }
        const std::uint8_t* corner = shot.pixels.data();
        double columns = 0.0;
        double rows = 0.0;
        for (int y = 0; y < shot.height; ++y)
        {
            for (int x = 0; x < shot.width; ++x)
            {
                const std::uint8_t* pixel = shot.pixels.data() + (static_cast<std::size_t>(y) * shot.width + x) * 4;
                if (std::abs(pixel[0] - corner[0]) + std::abs(pixel[1] - corner[1]) + std::abs(pixel[2] - corner[2]) > 24)
                {
                    ++picture.covered;
                    picture.left += x < shot.width / 2 ? 1 : 0;
                    picture.light += pixel[0] + pixel[1] + pixel[2];
                    columns += x - shot.width * 0.5;
                    rows += y - shot.height * 0.5;
                    if (pixel[1] > pixel[0] + 40 && pixel[1] > pixel[2] + 40)
                    {
                        ++picture.green;
                    }
                }
            }
        }
        picture.centre = picture.covered ? columns / static_cast<double>(picture.covered) : 0.0;
        picture.middleRow = picture.covered ? rows / static_cast<double>(picture.covered) : 0.0;
        if (const char* dump = std::getenv("MH_BENCH_DUMP"))
        {
            const std::filesystem::path file = std::filesystem::path(dump) /
                (std::string(session->rendererName()) + "-t40-" + name + "-" + std::to_string(shot.width) + "x" +
                 std::to_string(shot.height) + ".rgba");
            if (std::FILE* out = std::fopen(file.string().c_str(), "wb"))
            {
                std::fwrite(shot.pixels.data(), 1, shot.pixels.size(), out);
                std::fclose(out);
            }
        }
        return picture;
    };
    const auto settle = [&](int frames) {
        for (int i = 0; i < frames; ++i)
        {
            session->frame(scene, kDt, false, nullptr);
        }
    };
    const auto with = [&](const std::string& file, mh::ParticleEmitter::SecondTextureMode mode, float strength,
                          float scaleU = 1.f, float scrollU = 0.f) {
        mh::ParticleEmitter::SecondTexture second;
        second.file = file;
        second.mode = mode;
        second.strength = strength;
        second.scaleU = scaleU;
        second.scrollU = scrollU;
        emitter->setSecondTexture(second);
    };
    using Mode = mh::ParticleEmitter::SecondTextureMode;

    for (int pass = 0; pass < 2; ++pass)
    {
        const bool large = pass == 0;
        const std::string tag = large ? "large" : "small";
        emitter->clearParticles();
        emitter->setSize(large ? 2.5f : 0.1f);
        emitter->emitBurst(1);
        with(std::string(), Mode::Mask, 1.f);
        settle(4);
        const Picture plain = shoot(tag + "-plain");
        result.check(plain.taken && plain.covered > (large ? 2000u : 20u), "card " + tag,
                     std::to_string(plain.covered) + " pixels covered");
        if (!plain.taken || plain.covered == 0)
        {
            return result;
        }
        const double plainMean = plain.light / static_cast<double>(plain.covered);
        const double share = static_cast<double>(plain.left) / static_cast<double>(plain.covered);
        result.check(share > 0.4 && share < 0.6, "centred " + tag, num(static_cast<float>(share * 100.0)) + " % on the left");

        // The mask's left half is black: that half of the card goes.
        with(maskFile, Mode::Mask, 1.f);
        settle(4);
        const Picture masked = shoot(tag + "-mask");
        result.check(masked.taken && masked.covered > plain.covered / 4 && masked.covered < plain.covered * 3 / 4 &&
                         // A card of a few pixels reads the mask's small copies, where its two halves run
                         // into each other: less of a clean cut there.
                         masked.left < masked.covered / (large ? 5 : 3),
                     "mask " + tag,
                     std::to_string(plain.covered) + " -> " + std::to_string(masked.covered) + " pixels, " +
                         std::to_string(masked.left) + " on the left");
        // Half strength leaves that half at half.
        with(maskFile, Mode::Mask, 0.5f);
        settle(4);
        const Picture halfMasked = shoot(tag + "-mask-half");
        result.check(halfMasked.taken && halfMasked.light > masked.light * 1.1 && halfMasked.light < plain.light * 0.95,
                     "half mask " + tag,
                     "light " + num(static_cast<float>(masked.light / 1000.0)) + "k < " +
                         num(static_cast<float>(halfMasked.light / 1000.0)) + "k < " +
                         num(static_cast<float>(plain.light / 1000.0)) + "k");
        // Turned round by its scale: the other half goes.
        with(maskFile, Mode::Mask, 1.f, -1.f);
        settle(4);
        const Picture turned = shoot(tag + "-mask-turned");
        result.check(turned.taken && turned.covered > plain.covered / 4 && turned.left > turned.covered * (large ? 4 : 2) / (large ? 5 : 3),
                     "scale " + tag,
                     std::to_string(turned.left) + " of " + std::to_string(turned.covered) + " pixels on the left");
        // Sliding: a quarter of a turn a second moves the edge across the card.
        with(maskFile, Mode::Mask, 1.f, 1.f, 0.25f);
        settle(4);
        const Picture slideA = shoot(tag + "-slide-a");
        // With the scene's update: the slide runs on the emitter's clock.
        for (int i = 0; i < 59; ++i)
        {
            session->frame(scene, kDt, true, nullptr);
        }
        const Picture slideB = shoot(tag + "-slide-b");
        result.check(slideA.taken && slideB.taken && std::fabs(slideA.centre - slideB.centre) > (large ? 20.0 : 1.0),
                     "slide " + tag,
                     "centre of the covered area " + num(static_cast<float>(slideA.centre)) + " -> " +
                         num(static_cast<float>(slideB.centre)) + " px in one second");

        // A colour over it, by its alpha: green on the right half, the card on the left.
        with(greenFile, Mode::Blend, 1.f);
        settle(4);
        const Picture blended = shoot(tag + "-blend");
        result.check(blended.taken && blended.green > plain.covered / 6 && plain.green == 0 &&
                         blended.covered > plain.covered * 3 / 4,
                     "blend " + tag,
                     std::to_string(blended.green) + " green pixels of " + std::to_string(blended.covered));
        // Added: lighter, and nothing of the card lost.
        with(greenFile, Mode::Add, 1.f);
        settle(4);
        const Picture added = shoot(tag + "-add");
        const double addedMean = added.covered ? added.light / static_cast<double>(added.covered) : 0.0;
        result.check(added.taken && addedMean > plainMean * 1.03 && added.covered > plain.covered * 9 / 10,
                     "add " + tag,
                     "mean per pixel " + num(static_cast<float>(plainMean)) + " -> " + num(static_cast<float>(addedMean)));
        // Taken away: the white half of the mask leaves that half of the card black.
        with(maskFile, Mode::Subtract, 1.f);
        settle(4);
        const Picture taken = shoot(tag + "-subtract");
        result.check(taken.taken && taken.light < plain.light * 0.8, "subtract " + tag,
                     "light " + num(static_cast<float>(plain.light / 1000.0)) + "k -> " +
                         num(static_cast<float>(taken.light / 1000.0)) + "k");
        // Multiplied by the mask: as the mask, and its colour.
        with(maskFile, Mode::Multiply, 1.f);
        settle(4);
        const Picture multiplied = shoot(tag + "-multiply");
        result.check(multiplied.taken && multiplied.covered < plain.covered * 3 / 4 && multiplied.left < multiplied.covered / 5,
                     "multiply " + tag,
                     std::to_string(multiplied.covered) + " pixels, " + std::to_string(multiplied.left) + " on the left");
        // Pushed: full red moves the first texture's coordinate a quarter of the card.
        with(pushFile, Mode::Distort, 0.25f);
        settle(4);
        const Picture pushed = shoot(tag + "-distort");
        result.check(pushed.taken && std::fabs(pushed.centre - plain.centre) > (large ? 20.0 : 1.0) &&
                         std::fabs(pushed.middleRow - plain.middleRow) < (large ? 4.0 : 1.0),
                     "distortion " + tag,
                     "centre of the covered area " + num(static_cast<float>(plain.centre)) + " -> " +
                         num(static_cast<float>(pushed.centre)) + " px horizontally, " +
                         num(static_cast<float>(plain.middleRow)) + " -> " + num(static_cast<float>(pushed.middleRow)) +
                         " vertically");
        // And without it, the picture it was.
        with(std::string(), Mode::Mask, 1.f);
        settle(4);
        const Picture back = shoot(tag + "-back");
        result.check(back.taken && back.covered == plain.covered && std::fabs(back.light - plain.light) < plain.light * 0.001,
                     "with nothing " + tag, "off, the picture from the start: " + std::to_string(back.covered) + " pixels");
    }
    return result;
}

// A ring in a card's place: the hole in its middle, a narrower ring covering less, a
// crescent that is half of it and all on one side, an edge made clear, a colour of its
// own on one edge, and the ring laid flat, which the camera sees edge on. Twice: large
// (the half-resolution pass) and under 16 pixels (full resolution).
CaseResult runT41(Session* session)
{
    CaseResult result;
    result.id = "T41";
    if (!needRenderer(session, result))
    {
        return result;
    }
    mh::RenderSystem& renderer = session->renderer();
    constexpr float kDt = 1.f / 60.f;

    mh::Scene scene;
    SceneExit guard{&scene, &renderer};
    addCamera(scene, {0.f, 0.f, 5.f}, 60.f, 200.f);
    mh::Node* node = scene.createParticleNode(&scene.root(), "Ring");
    mh::ParticleEmitter* emitter = nullptr;
    for (const auto& object : node->objects())
    {
        emitter = object && object->asParticleEmitter() ? object->asParticleEmitter() : emitter;
    }
    if (!emitter)
    {
        result.check(false, "emitter", "not created");
        return result;
    }
    emitter->setPlaying(false);
    emitter->setRate(0.f);
    emitter->setLifetime(1000.f);
    emitter->setVelocity({0.f, 0.f, 0.f});
    emitter->setSpeedMin(0.f);
    emitter->setSpeedMax(0.f);
    emitter->setSpread(0.f);
    emitter->setGravityEnabled(false);
    emitter->setColor({1.f, 1.f, 1.f});
    {
        mh::FloatOverLifetimeModule flat;
        flat.enabled = false;
        emitter->setSizeOverLifetime(flat);
        emitter->setAlphaOverLifetime(flat);
    }

    struct Picture
    {
        bool taken = false;
        std::size_t covered = 0; // pixels that are not the background's
        std::size_t upper = 0;   // of those, the ones in the upper half of the picture
        std::size_t green = 0;   // pixels where green leads red and blue by far
        bool middle = false;     // the pixel in the middle of the picture is covered
    };
    const auto shoot = [&](const std::string& name) {
        Picture picture;
        for (int i = 0; i < 4; ++i)
        {
            session->frame(scene, kDt, false, nullptr);
        }
        mh::Image shot;
        const bool wanted = renderer.requestPresentedCapture();
        session->frame(scene, kDt, false, nullptr);
        picture.taken = wanted && renderer.takePresentedCapture(shot) && !shot.empty();
        if (!picture.taken)
        {
            return picture;
        }
        const std::uint8_t* corner = shot.pixels.data();
        for (int y = 0; y < shot.height; ++y)
        {
            for (int x = 0; x < shot.width; ++x)
            {
                const std::uint8_t* pixel = shot.pixels.data() + (static_cast<std::size_t>(y) * shot.width + x) * 4;
                if (std::abs(pixel[0] - corner[0]) + std::abs(pixel[1] - corner[1]) + std::abs(pixel[2] - corner[2]) > 24)
                {
                    ++picture.covered;
                    picture.upper += y < shot.height / 2 ? 1 : 0;
                    picture.middle = picture.middle || (x == shot.width / 2 && y == shot.height / 2);
                    if (pixel[1] > pixel[0] + 40 && pixel[1] > pixel[2] + 40)
                    {
                        ++picture.green;
                    }
                }
            }
        }
        if (const char* dump = std::getenv("MH_BENCH_DUMP"))
        {
            const std::filesystem::path file = std::filesystem::path(dump) /
                (std::string(session->rendererName()) + "-t41-" + name + "-" + std::to_string(shot.width) + "x" +
                 std::to_string(shot.height) + ".rgba");
            if (std::FILE* out = std::fopen(file.string().c_str(), "wb"))
            {
                std::fwrite(shot.pixels.data(), 1, shot.pixels.size(), out);
                std::fclose(out);
            }
        }
        return picture;
    };

    for (int pass = 0; pass < 2; ++pass)
    {
        const bool large = pass == 0;
        const std::string tag = large ? "large" : "small";
        emitter->clearParticles();
        emitter->setRenderMode(mh::ParticleRenderMode::Billboard);
        emitter->setSize(large ? 2.5f : 0.1f);
        emitter->emitBurst(1);
        mh::ParticleEmitter::RingSettings ring;
        emitter->setRing(ring);
        const Picture card = shoot(tag + "-card");
        result.check(card.taken && card.covered > (large ? 2000u : 20u) && card.middle, "card " + tag,
                     std::to_string(card.covered) + " pixels, the middle one covered");
        if (!card.taken || card.covered == 0)
        {
            return result;
        }

        ring.enabled = true;
        ring.inner.constant = 0.6f;
        emitter->setRing(ring);
        const Picture whole = shoot(tag + "-ring");
        const double upperShare = whole.covered ? static_cast<double>(whole.upper) / static_cast<double>(whole.covered) : 0.0;
        result.check(whole.taken && whole.covered > (large ? 2000u : 20u) && !whole.middle, "ring " + tag,
                     std::to_string(whole.covered) + " pixels and the middle one free");
        result.check(upperShare > 0.4 && upperShare < 0.6, "whole " + tag,
                     num(static_cast<float>(upperShare * 100.0)) + " % in the upper half");
        if (!whole.taken || whole.covered == 0)
        {
            return result;
        }

        ring.inner.constant = 0.9f;
        emitter->setRing(ring);
        const Picture thin = shoot(tag + "-thin");
        result.check(// A ring of a few pixels loses few of them: there it only has to lose some.
                     thin.taken && thin.covered < whole.covered * (large ? 3 : 9) / (large ? 4 : 10) && thin.covered > 0, "inner radius " + tag,
                     std::to_string(whole.covered) + " -> " + std::to_string(thin.covered) + " pixels with the inner radius at 0.9");
        ring.inner.constant = 0.6f;

        ring.arc = 180.f;
        emitter->setRing(ring);
        const Picture crescent = shoot(tag + "-arc");
        const std::size_t oneSide = std::max(crescent.upper, crescent.covered - crescent.upper);
        result.check(crescent.taken && crescent.covered > whole.covered * 35 / 100 && crescent.covered < whole.covered * 65 / 100 &&
                         oneSide > crescent.covered * (large ? 90 : 80) / 100,
                     "arc " + tag,
                     std::to_string(crescent.covered) + " pixels of " + std::to_string(whole.covered) + ", " +
                         std::to_string(oneSide) + " on one side");
        ring.arc = 360.f;

        // The outer edge clear: the ring fades to nothing there, and covers less.
        ring.outerColor[3] = 0.f;
        ring.uv = mh::ParticleEmitter::RingUv::Planar;
        emitter->setRing(ring);
        const Picture planar = shoot(tag + "-planar");
        ring.outerColor[3] = 1.f;
        ring.innerColor[0] = 0.f;
        ring.innerColor[2] = 0.f;
        ring.middleColor[0] = 0.f;
        ring.middleColor[2] = 0.f;
        ring.uv = mh::ParticleEmitter::RingUv::Across;
        emitter->setRing(ring);
        const Picture tinted = shoot(tag + "-green");
        result.check(planar.taken && !planar.middle, "flat " + tag,
                     std::to_string(planar.covered) + " pixels with the flat texture and the outer edge at zero");
        result.check(tinted.taken && tinted.green > whole.covered / 10 && whole.green == 0, "colours " + tag,
                     std::to_string(tinted.green) + " green pixels with the inner and the middle in green");

        // Laid flat: the camera is level with it and sees its edge.
        emitter->setRenderMode(mh::ParticleRenderMode::HorizontalBillboard);
        const Picture flat = shoot(tag + "-flat");
        result.check(flat.taken && flat.covered < whole.covered / 10, "lying down " + tag,
                     std::to_string(flat.covered) + " pixels edge-on");
    }
    emitter->setRing(mh::ParticleEmitter::RingSettings{});
    return result;
}

// The emitter tree in the picture: an emitter that draws nothing holds two particles, one
// to each side, and the emitter under it, fed by them, draws a card on each: the sides are
// covered and the middle is free. With the link off the card is born at the node, in the
// middle.
CaseResult runT42(Session* session)
{
    CaseResult result;
    result.id = "T42";
    if (!needRenderer(session, result))
    {
        return result;
    }
    mh::RenderSystem& renderer = session->renderer();
    constexpr float kDt = 1.f / 60.f;

    mh::Scene scene;
    SceneExit guard{&scene, &renderer};
    addCamera(scene, {0.f, 0.f, 5.f}, 60.f, 200.f);
    const auto emitterOf = [](mh::Node* node) {
        mh::ParticleEmitter* emitter = nullptr;
        for (const auto& object : node->objects())
        {
            emitter = object && object->asParticleEmitter() ? object->asParticleEmitter() : emitter;
        }
        return emitter;
    };
    mh::Node* carrierNode = scene.createParticleNode(&scene.root(), "Carrier");
    mh::Node* cardNode = scene.createParticleNode(carrierNode, "Cards");
    mh::ParticleEmitter* carrier = emitterOf(carrierNode);
    mh::ParticleEmitter* cards = emitterOf(cardNode);
    if (!carrier || !cards)
    {
        result.check(false, "emitters", "not created");
        return result;
    }
    for (mh::ParticleEmitter* emitter : {carrier, cards})
    {
        emitter->setPlaying(false);
        emitter->setRate(0.f);
        emitter->setLifetime(1000.f);
        emitter->setVelocity({0.f, 0.f, 0.f});
        emitter->setSpeedMin(0.f);
        emitter->setSpeedMax(0.f);
        emitter->setSpread(0.f);
        emitter->setGravityEnabled(false);
        emitter->setColor({1.f, 1.f, 1.f});
        mh::FloatOverLifetimeModule flat;
        flat.enabled = false;
        emitter->setSizeOverLifetime(flat);
        emitter->setAlphaOverLifetime(flat);
    }
    carrier->setRenderMode(mh::ParticleRenderMode::None);
    cards->setSize(0.8f);
    mh::ParticleEmitter::Burst one;
    one.countMin = 1;
    one.countMax = 1;
    cards->setBursts({one});

    struct Picture
    {
        bool taken = false;
        std::size_t left = 0;
        std::size_t middle = 0;
        std::size_t right = 0;
    };
    const auto shoot = [&](const std::string& name) {
        Picture picture;
        for (int i = 0; i < 6; ++i)
        {
            session->frame(scene, kDt, true, nullptr);
        }
        mh::Image shot;
        const bool wanted = renderer.requestPresentedCapture();
        session->frame(scene, kDt, true, nullptr);
        picture.taken = wanted && renderer.takePresentedCapture(shot) && !shot.empty();
        if (!picture.taken)
        {
            return picture;
        }
        const std::uint8_t* corner = shot.pixels.data();
        for (int y = 0; y < shot.height; ++y)
        {
            for (int x = 0; x < shot.width; ++x)
            {
                const std::uint8_t* pixel = shot.pixels.data() + (static_cast<std::size_t>(y) * shot.width + x) * 4;
                if (std::abs(pixel[0] - corner[0]) + std::abs(pixel[1] - corner[1]) + std::abs(pixel[2] - corner[2]) > 24)
                {
                    const int third = x * 5 / shot.width;
                    picture.left += third <= 1 ? 1 : 0;
                    picture.middle += third == 2 ? 1 : 0;
                    picture.right += third >= 3 ? 1 : 0;
                }
            }
        }
        if (const char* dump = std::getenv("MH_BENCH_DUMP"))
        {
            const std::filesystem::path file = std::filesystem::path(dump) /
                (std::string(session->rendererName()) + "-t42-" + name + "-" + std::to_string(shot.width) + "x" +
                 std::to_string(shot.height) + ".rgba");
            if (std::FILE* out = std::fopen(file.string().c_str(), "wb"))
            {
                std::fwrite(shot.pixels.data(), 1, shot.pixels.size(), out);
                std::fclose(out);
            }
        }
        return picture;
    };

    // Off: one card at the node, in the middle.
    cards->restart();
    const Picture alone = shoot("alone");
    result.check(alone.taken && alone.middle > 200 && alone.left == 0 && alone.right == 0, "no link",
                 std::to_string(alone.left) + " / " + std::to_string(alone.middle) + " / " + std::to_string(alone.right) +
                     " pixels on the left, in the middle and on the right");
    if (!alone.taken)
    {
        return result;
    }

    // On: a card on each of the carrier's particles.
    mh::ParticleEmitter::ParentParticles link;
    link.enabled = true;
    cards->setParentParticles(link);
    cards->restart();
    carrierNode->setPosition({-1.5f, 0.f, 0.f});
    carrier->emitBurst(1);
    carrierNode->setPosition({1.5f, 0.f, 0.f});
    carrier->emitBurst(1);
    carrierNode->setPosition({0.f, 0.f, 0.f});
    const Picture fed = shoot("fed");
    result.check(fed.taken && fed.left > 200 && fed.right > 200 && fed.middle == 0, "linked",
                 std::to_string(fed.left) + " / " + std::to_string(fed.middle) + " / " + std::to_string(fed.right) +
                     " pixels on the left, in the middle and on the right");
    result.check(cards->sourceCount() == 2 && cards->particleCount() == 2, "fonts",
                 std::to_string(cards->sourceCount()) + " sources, " + std::to_string(cards->particleCount()) + " particles");

    // The colour of the source, as it is now: the carrier's green on white cards.
    link.color = mh::ParticleEmitter::Inherit::Always;
    cards->setParentParticles(link);
    carrier->setColor({0.f, 1.f, 0.f});
    carrier->clearParticles();
    cards->restart();
    carrierNode->setPosition({-1.5f, 0.f, 0.f});
    carrier->emitBurst(1);
    carrierNode->setPosition({0.f, 0.f, 0.f});
    for (int i = 0; i < 6; ++i)
    {
        session->frame(scene, kDt, true, nullptr);
    }
    mh::Image shot;
    const bool wanted = renderer.requestPresentedCapture();
    session->frame(scene, kDt, true, nullptr);
    std::size_t green = 0;
    std::size_t other = 0;
    if (wanted && renderer.takePresentedCapture(shot) && !shot.empty())
    {
        const std::uint8_t* corner = shot.pixels.data();
        for (std::size_t at = 0; at + 3 < shot.pixels.size(); at += 4)
        {
            const std::uint8_t* pixel = shot.pixels.data() + at;
            if (std::abs(pixel[0] - corner[0]) + std::abs(pixel[1] - corner[1]) + std::abs(pixel[2] - corner[2]) > 24)
            {
                (pixel[1] > pixel[0] + 40 && pixel[1] > pixel[2] + 40 ? green : other) += 1;
            }
        }
    }
    result.check(green > 200 && other < green / 4, "inherited colour",
                 std::to_string(green) + " green pixels, " + std::to_string(other) + " of another colour");
    return result;
}

// A jam (Swarm::setPatience): a crowd, a wall with two gaps, one of them on its way. What
// one run finds.
namespace
{

struct JamRun
{
    bool ran = false;
    int count = 0;
    int nearGap = 0;
    int farGap = 0;
    int over = 0;
    int unseen = 0;
    int left = 0;
    // Sightings of an agent short of the wall, and those of them walking away from it.
    long long sightings = 0;
    long long away = 0;
    int broken = 0;
    // Those that went each way in each ten seconds: the near gap, the far one, over.
    std::vector<int> windows;
    // Those on the ways of levels 1 and 2 at the end of each ten seconds.
    std::vector<int> levels;
};

JamRun runJam(Session* session, float patience, int seconds, const char* tag)
{
    JamRun out;
    mh::RenderSystem& renderer = session->renderer();
    constexpr int kCount = 3000;
    constexpr float kDt = 1.f / 60.f;
    constexpr float kWallHeight = 1.5f;
    constexpr float kWallHalfThick = 0.5f;
    constexpr float kGapHalf = 0.5f;
    constexpr float kNearZ = -8.f;
    constexpr float kFarZ = 16.f;
    constexpr float kHalfDepth = 30.f;
    out.count = kCount;

    mh::Scene scene;
    SceneExit guard{&scene, &renderer};
    scene.setPhysicsEnabled(true);
    mh::Material wallMaterial;
    prepareLit(wallMaterial);
    wallMaterial.setAlbedoColor({0.55f, 0.35f, 0.25f});
    mh::Material groundMaterial;
    prepareLit(groundMaterial);
    groundMaterial.setAlbedoColor({0.25f, 0.3f, 0.25f});
    auto box = makeBox(0.f);
    addSun(scene, false);
    if (mh::Camera* camera = addCamera(scene, {-6.f, 46.f, 30.f}, 60.f, 400.f))
    {
        camera->node()->setEulerDegrees({-62.f, 0.f, 0.f});
    }

    mh::Node* groundNode = scene.createEmptyNode(&scene.root(), "ground");
    groundNode->setPosition({0.f, -0.5f, 0.f});
    mh::Collider* ground = scene.addCollider(groundNode);
    ground->setShape(mh::ColliderShape::Box);
    ground->setHalfExtents({60.f, 0.5f, 40.f});
    // The wall along Z at x = 0, in three pieces: the gaps are between them.
    const float ends[4] = {-kHalfDepth - 4.f, kNearZ, kFarZ, kHalfDepth + 4.f};
    std::vector<mh::Matrix4> wallWorlds;
    for (int i = 0; i < 3; ++i)
    {
        const float low = ends[i] + (i > 0 ? kGapHalf : 0.f);
        const float high = ends[i + 1] - (i < 2 ? kGapHalf : 0.f);
        mh::Node* wallNode = scene.createEmptyNode(&scene.root(), "wall");
        wallNode->setPosition({0.f, kWallHeight * 0.5f, (low + high) * 0.5f});
        mh::Collider* wall = scene.addCollider(wallNode);
        wall->setShape(mh::ColliderShape::Box);
        wall->setHalfExtents({kWallHalfThick, kWallHeight * 0.5f, (high - low) * 0.5f});
        wallWorlds.push_back(mh::Matrix4::translation({0.f, kWallHeight * 0.5f, (low + high) * 0.5f}) *
                             mh::Matrix4::scale({kWallHalfThick * 2.f, kWallHeight, high - low}));
    }

    mh::Node* swarmNode = scene.createSwarmNode(&scene.root(), "swarm");
    swarmNode->setPosition({0.f, 5.f, 0.f});
    mh::Swarm* swarm = nullptr;
    for (const auto& object : swarmNode->objects())
    {
        if (object && object->asSwarm())
        {
            swarm = object->asSwarm();
        }
    }
    if (!swarm)
    {
        return out;
    }
    swarm->setExtents({48.f, 6.f, kHalfDepth});
    swarm->setCapacity(kCount);
    swarm->setGoal({44.f, 0.f, 4.f});
    // Dear enough that the cheapest way never goes over the wall.
    swarm->setClimbCost(40.f);
    swarm->setPatience(patience);
    swarm->setCorpseSeconds(0.f);
    // They come a few at a time, more than the two gaps let through.
    mh::SwarmSpawn batch;
    batch.center = {-40.f, 0.f, kNearZ};
    batch.halfSize = {4.f, 0.f, 5.f};
    batch.count = 8;

    const mh::Matrix4 groundWorld = mh::Matrix4::translation({0.f, -0.5f, 0.f}) * mh::Matrix4::scale({120.f, 1.f, 80.f});
    session->onDraw = [&]() {
        renderer.drawMesh(*box, groundMaterial, groundWorld, 0, box->indexCount());
        for (const mh::Matrix4& world : wallWorlds)
        {
            renderer.drawMesh(*box, wallMaterial, world, 0, box->indexCount());
        }
    };

    // Each agent: which way it was last seen walking along the wall, how many times that
    // turned round, and where it was seen in the wall's strip (1 the near gap, 2 the far
    // one, 3 over it).
    std::vector<int> seen(static_cast<std::size_t>(kCount), 0);
    std::vector<int> crossed(static_cast<std::size_t>(kCount), 0);
    const int windowCount = (seconds + 9) / 10;
    out.windows.assign(static_cast<std::size_t>(windowCount * 3), 0);
    std::vector<mh::SwarmAgent> agents;
    const char* dump = std::getenv("MH_BENCH_DUMP");
    const int samples = seconds * 6;
    for (int sample = 0; sample < samples; ++sample)
    {
        for (int i = 0; i < 9; ++i)
        {
            session->frame(scene, kDt, true, nullptr);
        }
        if (swarm->spawned() + batch.count <= kCount)
        {
            swarm->spawn(batch);
        }
        // Those that reach the goal are done with: they would stand there held up.
        swarm->damageSphere({44.f, 0.f, 4.f}, 8.f, 1.0e6f);
        bool back = false;
        swarm->requestAgents();
        for (int i = 0; i < 200 && !back; ++i)
        {
            session->frame(scene, kDt, true, nullptr);
            back = swarm->takeAgents(agents);
        }
        if (!back)
        {
            continue;
        }
        out.ran = true;
        const int window = std::min(windowCount - 1, sample / 60);
        if (sample % 60 == 59)
        {
            out.levels.push_back(swarm->onWay(1));
            out.levels.push_back(swarm->onWay(2));
        }
        for (std::size_t i = 0; i < agents.size() && i < static_cast<std::size_t>(kCount); ++i)
        {
            const mh::SwarmAgent& agent = agents[i];
            if (agent.alive < 0.5f || crossed[i])
            {
                continue;
            }
            const mh::vector3& p = agent.position;
            if (!(p.x == p.x) || !(p.y == p.y) || !(p.z == p.z))
            {
                ++out.broken;
                crossed[i] = 1;
                continue;
            }
            if (p.x > kWallHalfThick + 0.6f)
            {
                crossed[i] = 1;
                const int way = seen[i];
                (way == 1 ? out.nearGap : way == 2 ? out.farGap : way == 3 ? out.over : out.unseen) += 1;
                if (way >= 1)
                {
                    out.windows[static_cast<std::size_t>(window * 3 + way - 1)] += 1;
                }
                continue;
            }
            if (p.x > -kWallHalfThick - 0.3f)
            {
                if (std::fabs(p.z - kNearZ) < kGapHalf + 0.5f)
                {
                    seen[i] = 1;
                }
                else if (std::fabs(p.z - kFarZ) < kGapHalf + 0.5f)
                {
                    seen[i] = 2;
                }
                else if (p.y - agent.radius > kWallHeight * 0.6f)
                {
                    seen[i] = 3;
                }
            }
            else if (p.x > -30.f)
            {
                ++out.sightings;
                out.away += agent.velocity.x < -1.f ? 1 : 0;
            }
        }
        if (dump && (sample == samples / 6 || sample == samples / 3 || sample == samples * 2 / 3))
        {
            mh::Image shot;
            const bool wanted = renderer.requestPresentedCapture();
            session->frame(scene, kDt, true, nullptr);
            if (wanted && renderer.takePresentedCapture(shot) && !shot.empty())
            {
                const std::filesystem::path file = std::filesystem::path(dump) /
                    (std::string(session->rendererName()) + "-t43-" + tag + "-" + std::to_string(sample / 6) + "s-" + std::to_string(shot.width) + "x" +
                     std::to_string(shot.height) + ".rgba");
                if (std::FILE* file2 = std::fopen(file.string().c_str(), "wb"))
                {
                    std::fwrite(shot.pixels.data(), 1, shot.pixels.size(), file2);
                    std::fclose(file2);
                }
            }
        }
    }
    session->onDraw = nullptr;
    for (std::size_t i = 0; i < static_cast<std::size_t>(kCount); ++i)
    {
        out.left += crossed[i] ? 0 : 1;
    }
    return out;
}

std::string jamText(const JamRun& run)
{
    std::string text = std::to_string(run.nearGap) + " through the near gap, " + std::to_string(run.farGap) + " through the far one, " +
                       std::to_string(run.over) + " over the wall, " + std::to_string(run.unseen) + " not seen crossing, " +
                       std::to_string(run.left) + " still behind it, " +
                       num(run.sightings > 0 ? 100.f * static_cast<float>(run.away) / static_cast<float>(run.sightings) : 0.f) +
                       "% of the sightings short of the wall walking away from it; each 10 s:";
    for (std::size_t i = 0; i + 2 < run.windows.size(); i += 3)
    {
        text += " " + std::to_string(run.windows[i]) + "/" + std::to_string(run.windows[i + 1]) + "/" + std::to_string(run.windows[i + 2]);
    }
    text += "; on levels 1/2:";
    for (std::size_t i = 0; i + 1 < run.levels.size(); i += 2)
    {
        text += " " + std::to_string(run.levels[i]) + "/" + std::to_string(run.levels[i + 1]);
    }
    return text;
}

} // namespace

CaseResult runT43(Session* session)
{
    CaseResult result;
    result.id = "T43";
    if (!needRenderer(session, result))
    {
        return result;
    }
    if (!session->renderer().compute())
    {
        result.check(true, "compute", "this backend does not compute on the GPU: nothing to measure");
        return result;
    }
    int seconds = 90;
    if (const char* asked = std::getenv("MH_BENCH_SWARM_SECONDS"))
    {
        seconds = std::max(10, std::atoi(asked));
    }
    const JamRun plain = runJam(session, 0.f, seconds, "plain");
    const JamRun patient = runJam(session, 3.f, seconds, "patience");
    result.check(plain.ran && patient.ran, "readback", plain.ran && patient.ran ? "the agents came back from the GPU" : "the agents did not come back");
    // Without a patience nobody goes over the wall: the crowd only spreads along it.
    result.check(plain.broken == 0 && plain.over == 0 && plain.nearGap > 0, "one way", jamText(plain));
    // With it some take the far gap, some go over, and more get past in the same time.
    const int plainPast = plain.nearGap + plain.farGap + plain.over + plain.unseen;
    const int patientPast = patient.nearGap + patient.farGap + patient.over + patient.unseen;
    result.check(
        patient.broken == 0 && patient.nearGap > 0 && patient.farGap > 0 && patient.over >= 50 && patientPast > plainPast,
        "three ways",
        jamText(patient));
    // While the crowd keeps coming, each ten seconds see the three ways in use, and few walk
    // back from the wall.
    bool steady = patient.windows.size() >= 21;
    for (std::size_t window = 3; steady && window < 7; ++window)
    {
        steady = patient.windows[window * 3] > 0 && patient.windows[window * 3 + 1] > 0 && patient.windows[window * 3 + 2] > 0;
    }
    const float away = patient.sightings > 0 ? static_cast<float>(patient.away) / static_cast<float>(patient.sightings) : 1.f;
    result.check(steady && away < 0.1f, "steady", "the three ways in use from 30 s to 70 s, " + num(away * 100.f) + "% walking away from the wall");
    return result;
}

// A bumpy ball of 20 * 4^passes triangles, closed, its upper half one sub-mesh and its
// lower half another.
std::unique_ptr<mh::Mesh> makeBumpyBall(int passes)
{
    const float t = (1.f + std::sqrt(5.f)) * 0.5f;
    const float corners[12][3] = {{-1, t, 0}, {1, t, 0}, {-1, -t, 0}, {1, -t, 0}, {0, -1, t}, {0, 1, t},
                                  {0, -1, -t}, {0, 1, -t}, {t, 0, -1}, {t, 0, 1}, {-t, 0, -1}, {-t, 0, 1}};
    std::vector<mh::vector3> points;
    for (const auto& corner : corners)
    {
        points.push_back(mh::vector3{corner[0], corner[1], corner[2]}.normalized());
    }
    std::vector<std::uint32_t> indices = {0, 11, 5, 0, 5, 1, 0, 1, 7, 0, 7, 10, 0, 10, 11, 1, 5, 9, 5, 11, 4, 11, 10, 2, 10, 7, 6, 7, 1, 8,
                                          3, 9, 4, 3, 4, 2, 3, 2, 6, 3, 6, 8, 3, 8, 9, 4, 9, 5, 2, 4, 11, 6, 2, 10, 8, 6, 7, 9, 8, 1};
    for (int pass = 0; pass < passes; ++pass)
    {
        std::unordered_map<std::uint64_t, std::uint32_t> middles;
        const auto middle = [&](std::uint32_t a, std::uint32_t b) {
            const std::uint64_t key = (static_cast<std::uint64_t>(std::min(a, b)) << 32) | std::max(a, b);
            const auto found = middles.emplace(key, static_cast<std::uint32_t>(points.size()));
            if (found.second)
            {
                points.push_back(((points[a] + points[b]) * 0.5f).normalized());
            }
            return found.first->second;
        };
        std::vector<std::uint32_t> finer;
        finer.reserve(indices.size() * 4);
        for (std::size_t i = 0; i < indices.size(); i += 3)
        {
            const std::uint32_t a = indices[i];
            const std::uint32_t b = indices[i + 1];
            const std::uint32_t c = indices[i + 2];
            const std::uint32_t ab = middle(a, b);
            const std::uint32_t bc = middle(b, c);
            const std::uint32_t ca = middle(c, a);
            finer.insert(finer.end(), {a, ab, ca, b, bc, ab, c, ca, bc, ab, bc, ca});
        }
        indices.swap(finer);
    }
    std::vector<mh::Vertex> vertices;
    vertices.reserve(points.size());
    for (const mh::vector3& point : points)
    {
        const float bump = 1.f + 0.05f * std::sin(9.f * point.x) * std::sin(11.f * point.y + 1.f) * std::sin(7.f * point.z + 2.f) +
                           0.01f * std::sin(41.f * point.x + 37.f * point.y) * std::sin(43.f * point.z);
        mh::Vertex vertex;
        vertex.position = point * bump;
        vertex.normal = point;
        vertex.texCoord = {point.x * 0.5f + 0.5f, point.y * 0.5f + 0.5f};
        vertex.tangent = {1.f, 0.f, 0.f};
        vertices.push_back(vertex);
    }
    std::vector<std::uint32_t> upper;
    std::vector<std::uint32_t> lower;
    for (std::size_t i = 0; i < indices.size(); i += 3)
    {
        const float height = vertices[indices[i]].position.y + vertices[indices[i + 1]].position.y + vertices[indices[i + 2]].position.y;
        std::vector<std::uint32_t>& half = height > 0.f ? upper : lower;
        half.insert(half.end(), indices.begin() + static_cast<std::ptrdiff_t>(i), indices.begin() + static_cast<std::ptrdiff_t>(i) + 3);
    }
    auto mesh = std::make_unique<mh::Mesh>();
    const std::uint32_t upperCount = static_cast<std::uint32_t>(upper.size());
    const std::uint32_t lowerCount = static_cast<std::uint32_t>(lower.size());
    upper.insert(upper.end(), lower.begin(), lower.end());
    mesh->setVertices(std::move(vertices));
    mesh->setIndices(std::move(upper));
    mesh->addSubMesh({"upper", 0, upperCount});
    mesh->addSubMesh({"lower", upperCount, lowerCount});
    mesh->recalculateNormalsAndTangents();
    return mesh;
}

CaseResult runT44(Session* session)
{
    CaseResult result;
    result.id = "T44";
    if (!needRenderer(session, result))
    {
        return result;
    }
    mh::RenderSystem& renderer = session->renderer();
    constexpr float kDt = 1.f / 60.f;
    // MH_BENCH_VIRTUAL_PASSES: 7 is 327 680 triangles a ball, 8 is 1 310 720.
    int passes = 7;
    if (const char* asked = std::getenv("MH_BENCH_VIRTUAL_PASSES"))
    {
        passes = std::clamp(std::atoi(asked), 4, 9);
    }

    mh::Scene scene;
    SceneExit guard{&scene, &renderer};
    mh::Material upperMaterial;
    prepareLit(upperMaterial);
    upperMaterial.setAlbedoColor({0.8f, 0.35f, 0.2f});
    mh::Material lowerMaterial;
    prepareLit(lowerMaterial);
    lowerMaterial.setAlbedoColor({0.2f, 0.45f, 0.8f});
    mh::Material groundMaterial;
    prepareLit(groundMaterial);
    groundMaterial.setAlbedoColor({0.35f, 0.35f, 0.35f});
    mh::Material postMaterial;
    prepareLit(postMaterial);
    postMaterial.setAlbedoColor({0.2f, 0.7f, 0.25f});
    auto box = makeBox(0.f);
    addSun(scene, false);
    mh::vector3 eye{0.f, 1.6f, 6.5f};
    mh::vector3 pitchYaw{-8.f, 0.f, 0.f};
    if (const char* view = std::getenv("MH_BENCH_SWARM_VIEW"))
    {
        float values[5] = {eye.x, eye.y, eye.z, pitchYaw.x, pitchYaw.y};
        std::sscanf(view, "%f,%f,%f,%f,%f", &values[0], &values[1], &values[2], &values[3], &values[4]);
        eye = {values[0], values[1], values[2]};
        pitchYaw = {values[3], values[4], 0.f};
    }
    if (mh::Camera* camera = addCamera(scene, eye, 60.f, 300.f))
    {
        camera->node()->setEulerDegrees(pitchYaw);
    }

    const std::unique_ptr<mh::Mesh> ball = makeBumpyBall(passes);
    const std::uint32_t ballTriangles = ball->indexCount() / 3;
    auto data = std::make_shared<mh::VirtualMeshData>();
    const auto cookStart = std::chrono::steady_clock::now();
    const bool cooked = mh::buildVirtualMesh(*ball, {}, *data);
    const float cookSeconds = std::chrono::duration<float>(std::chrono::steady_clock::now() - cookStart).count();
    result.check(cooked, "cook", std::to_string(ballTriangles) + " triangles into " + std::to_string(data->clusters.size()) +
                                     " clusters in " + num(cookSeconds) + " s");
    if (!cooked)
    {
        return result;
    }
    result.extra["sourceTriangles"] = ballTriangles;
    result.extra["clusters"] = static_cast<std::uint32_t>(data->clusters.size());

    // A near ball, one further off half behind a post, and a row far away.
    std::vector<mh::Matrix4> places;
    places.push_back(mh::Matrix4::translation({-1.2f, 1.2f, 2.5f}));
    places.push_back(mh::Matrix4::translation({1.8f, 1.2f, -1.f}));
    for (int i = 0; i < 6; ++i)
    {
        places.push_back(mh::Matrix4::translation({-10.f + 4.f * static_cast<float>(i), 1.2f, -30.f}) * mh::Matrix4::scale({1.5f, 1.5f, 1.5f}));
    }
    std::vector<mh::Node*> nodes;
    for (std::size_t i = 0; i < places.size(); ++i)
    {
        mh::Node* node = scene.createVirtualGeometryNode(&scene.root(), "ball");
        const mh::MeshInstance placed = mh::meshInstanceFrom(places[i]);
        node->setPosition(placed.position);
        node->setScale(placed.scale);
        for (const auto& object : node->objects())
        {
            if (mh::VirtualGeometry* virtualGeometry = object ? object->asVirtualGeometry() : nullptr)
            {
                virtualGeometry->setData(data);
                virtualGeometry->setMaterials({&upperMaterial, &lowerMaterial});
            }
        }
        nodes.push_back(node);
    }

    const mh::Matrix4 groundWorld = mh::Matrix4::translation({0.f, -0.5f, -10.f}) * mh::Matrix4::scale({60.f, 1.f, 80.f});
    const mh::Matrix4 postWorld = mh::Matrix4::translation({1.3f, 1.5f, 1.f}) * mh::Matrix4::scale({0.5f, 3.f, 0.5f});
    bool whole = false;
    session->onDraw = [&]() {
        renderer.drawMesh(*box, groundMaterial, groundWorld, 0, box->indexCount());
        renderer.drawMesh(*box, postMaterial, postWorld, 0, box->indexCount());
        if (whole)
        {
            // The same balls as meshes, every triangle of them.
            for (const mh::Matrix4& place : places)
            {
                renderer.drawMesh(*ball, upperMaterial, place, ball->subMeshes()[0].indexOffset, ball->subMeshes()[0].indexCount);
                renderer.drawMesh(*ball, lowerMaterial, place, ball->subMeshes()[1].indexOffset, ball->subMeshes()[1].indexCount);
            }
        }
    };
    // The scene has no library: the materials are given to the pass by hand, through the
    // scene's own (a VirtualGeometry with no material ids draws the untextured one).
    const auto setWhole = [&](bool on) {
        whole = on;
        for (mh::Node* node : nodes)
        {
            node->setActive(!on);
        }
    };
    const auto shoot = [&](mh::Image& shot, const char* name) {
        const bool wanted = renderer.requestPresentedCapture();
        session->frame(scene, kDt, true, nullptr);
        const bool taken = wanted && renderer.takePresentedCapture(shot) && !shot.empty();
        const char* dump = std::getenv("MH_BENCH_DUMP");
        if (dump && taken)
        {
            const std::filesystem::path file = std::filesystem::path(dump) /
                (std::string(session->rendererName()) + "-t44-" + name + "-" + std::to_string(shot.width) + "x" + std::to_string(shot.height) + ".rgba");
            if (std::FILE* out = std::fopen(file.string().c_str(), "wb"))
            {
                std::fwrite(shot.pixels.data(), 1, shot.pixels.size(), out);
                std::fclose(out);
            }
        }
        return taken;
    };

    mh::VirtualGeometryTarget target;
    const bool drawsVirtual = [&]() {
        session->frame(scene, kDt, true, nullptr);
        return renderer.virtualGeometryTarget(target);
    }();
    if (!drawsVirtual)
    {
        result.check(true, "virtual", "this backend does not draw virtualized geometry: the meshes are drawn whole");
        return result;
    }

    // The whole meshes first: what the picture should be, and what it costs.
    setWhole(true);
    MeasureOptions options;
    options.warmup = 30;
    options.frames = 200;
    options.dt = kDt;
    options.onDraw = session->onDraw;
    const TimedRun wholeRun = session->measure(scene, options);
    session->onDraw = options.onDraw;
    mh::Image wholeShot;
    const bool wholeTaken = shoot(wholeShot, "whole");

    setWhole(false);
    const TimedRun run = session->measure(scene, options);
    takeRun(result, run);
    session->onDraw = options.onDraw;
    mh::Image shot;
    const bool taken = shoot(shot, "virtual");
    result.extra["wholeMedianWallMs"] = wholeRun.medianWall;
    result.extra["wholeMedianGpuMs"] = wholeRun.medianGpu;

    // How much was drawn: the count comes back from the GPU some frames later.
    mh::VirtualGeometryStats stats;
    for (int i = 0; i < 200; ++i)
    {
        session->frame(scene, kDt, true, nullptr);
        stats = scene.virtualGeometryStats();
        if (stats.visibleClusters + stats.hardwareClusters > 0)
        {
            break;
        }
    }
    result.extra["instances"] = stats.instances;
    result.extra["candidates"] = stats.candidates;
    result.extra["visibleClusters"] = stats.visibleClusters;
    result.extra["hardwareClusters"] = stats.hardwareClusters;
    result.check(
        stats.instances == places.size() && stats.visibleClusters + stats.hardwareClusters > 0 &&
            stats.visibleClusters + stats.hardwareClusters < stats.candidates / 4 &&
            stats.visibleClusters < stats.visibleCapacity,
        "clusters",
        std::to_string(stats.visibleClusters) + " clusters drawn in compute and " + std::to_string(stats.hardwareClusters) +
            " by the rasterizer, of " + std::to_string(stats.candidates) + " in " +
            std::to_string(stats.instances) + " balls of " + std::to_string(ballTriangles) + " triangles");

    // The two pictures: the same but for the last pixel of an outline and of a level's error.
    int ballPixels = 0;
    int apart = 0;
    double difference = 0.0;
    const bool comparable = taken && wholeTaken && shot.width == wholeShot.width && shot.height == wholeShot.height;
    if (comparable)
    {
        for (std::size_t i = 0; i + 3 < shot.pixels.size(); i += 4)
        {
            const int dr = std::abs(static_cast<int>(shot.pixels[i]) - static_cast<int>(wholeShot.pixels[i]));
            const int dg = std::abs(static_cast<int>(shot.pixels[i + 1]) - static_cast<int>(wholeShot.pixels[i + 1]));
            const int db = std::abs(static_cast<int>(shot.pixels[i + 2]) - static_cast<int>(wholeShot.pixels[i + 2]));
            difference += dr + dg + db;
            apart += dr + dg + db > 90 ? 1 : 0;
            // The balls' two colours: redder than blue by far, or bluer than red.
            const int red = wholeShot.pixels[i];
            const int blue = wholeShot.pixels[i + 2];
            ballPixels += std::abs(red - blue) > 40 && wholeShot.pixels[i + 1] < std::max(red, blue) ? 1 : 0;
        }
    }
    const int pixels = comparable ? shot.width * shot.height : 0;
    const double mean = pixels > 0 ? difference / (3.0 * pixels) : 255.0;
    result.extra["meanDifference"] = static_cast<float>(mean);
    result.extra["pixelsApart"] = apart;
    result.check(comparable && ballPixels > pixels / 20, "balls", std::to_string(ballPixels) + " pixels of the balls of " + std::to_string(pixels));
    result.check(
        comparable && mean < 1.5 && apart < ballPixels / 50,
        "picture",
        "mean difference " + num(static_cast<float>(mean)) + " of 255 from the meshes drawn whole, " + std::to_string(apart) +
            " pixels far apart");
    result.check(
        true, "cost",
        "virtual " + num(run.medianWall) + " ms a frame (GPU " + num(run.medianGpu) + "), whole " + num(wholeRun.medianWall) + " ms (GPU " +
            num(wholeRun.medianGpu) + ")");
    return result;
}

// Virtualized geometry that casts a shadow and moves: two balls over a floor under a sun.
// The shadow of the coarse form against the shadow the whole mesh casts, and a ball that
// slides sideways under temporal anti-aliasing against the same ball standing where it ends.
CaseResult runT45(Session* session)
{
    CaseResult result;
    result.id = "T45";
    if (!needRenderer(session, result))
    {
        return result;
    }
    mh::RenderSystem& renderer = session->renderer();
    constexpr float kDt = 1.f / 60.f;
    // MH_BENCH_VIRTUAL_PASSES: 6 is 81 920 triangles a ball, 7 is 327 680.
    int passes = 6;
    if (const char* asked = std::getenv("MH_BENCH_VIRTUAL_PASSES"))
    {
        passes = std::clamp(std::atoi(asked), 4, 9);
    }

    mh::Scene scene;
    SceneExit guard{&scene, &renderer};
    mh::Material upperMaterial;
    prepareLit(upperMaterial);
    upperMaterial.setAlbedoColor({0.8f, 0.35f, 0.2f});
    mh::Material lowerMaterial;
    prepareLit(lowerMaterial);
    lowerMaterial.setAlbedoColor({0.2f, 0.45f, 0.8f});
    // MH_BENCH_T45_TWO_SIDED gives the balls' materials two sides: the same pictures, through
    // the draws a material with two sides has of its own (its motion vectors among them).
    if (std::getenv("MH_BENCH_T45_TWO_SIDED"))
    {
        upperMaterial.setDoubleSided(true);
        lowerMaterial.setDoubleSided(true);
    }
    mh::Material groundMaterial;
    prepareLit(groundMaterial);
    groundMaterial.setAlbedoColor({0.6f, 0.6f, 0.6f});
    // makeBox winds its faces inward: the floor is looked at and shadows fall on it, so its
    // faces are turned out.
    auto box = makeBox(0.f);
    {
        std::vector<std::uint32_t> outward(box->indices(), box->indices() + box->indexCount());
        for (std::size_t at = 0; at + 2 < outward.size(); at += 3)
        {
            std::swap(outward[at + 1], outward[at + 2]);
        }
        box->setIndices(std::move(outward));
    }
    if (mh::Node* sun = scene.createLightNode(&scene.root(), "Sun"))
    {
        for (const auto& object : sun->objects())
        {
            if (mh::Light* light = object ? object->asLight() : nullptr)
            {
                light->setType(mh::LightType::Directional);
                light->setCastShadows(true);
                light->setIntensity(1.5f);
            }
        }
        // From above, the left and the camera's side: the lit side of each ball is the one seen,
        // where a coarse form that shaded its own mesh would show, and its shadow falls on the
        // floor beside it.
        sun->setPosition({0.f, 8.f, 2.f});
        sun->setEulerDegrees({-50.f, -40.f, 0.f});
    }
    if (mh::Camera* camera = addCamera(scene, {0.f, 2.6f, 7.f}, 60.f, 200.f))
    {
        camera->node()->setEulerDegrees({-14.f, 0.f, 0.f});
    }

    const std::unique_ptr<mh::Mesh> ball = makeBumpyBall(passes);
    auto data = std::make_shared<mh::VirtualMeshData>();
    if (!mh::buildVirtualMesh(*ball, {}, *data))
    {
        result.check(false, "cook", "the ball could not be cooked");
        return result;
    }
    result.check(
        !data->proxyIndices.empty(), "coarse",
        std::to_string(data->proxyIndices.size() / 3) + " triangles in the coarse form of " + std::to_string(ball->indexCount() / 3));

    // Each ball twice: as virtual geometry, and as a mesh for the picture to compare with.
    const mh::vector3 stillPlace{-1.7f, 1.35f, 1.5f};
    const mh::vector3 moverStart{0.4f, 1.35f, 0.f};
    const mh::vector3 moverEnd{1.9f, 1.35f, 0.f};
    std::vector<mh::Node*> virtualNodes;
    std::vector<mh::Node*> meshNodes;
    std::vector<mh::VirtualGeometry*> virtualObjects;
    for (const mh::vector3& place : {stillPlace, moverEnd})
    {
        mh::Node* node = scene.createVirtualGeometryNode(&scene.root(), "ball");
        node->setPosition(place);
        for (const auto& object : node->objects())
        {
            if (mh::VirtualGeometry* virtualGeometry = object ? object->asVirtualGeometry() : nullptr)
            {
                virtualGeometry->setData(data);
                virtualGeometry->setMaterials({&upperMaterial, &lowerMaterial});
                virtualObjects.push_back(virtualGeometry);
            }
        }
        virtualNodes.push_back(node);
        mh::Node* meshNode = scene.createEmptyNode(&scene.root(), "ball mesh");
        auto object = std::make_unique<mh::GameObject>();
        object->setMesh(ball.get());
        object->addMaterial(&upperMaterial);
        object->addMaterial(&lowerMaterial);
        meshNode->attach(std::move(object));
        meshNode->setPosition(place);
        meshNode->setActive(false);
        meshNodes.push_back(meshNode);
    }
    const mh::Matrix4 groundWorld = mh::Matrix4::translation({0.f, -0.5f, -10.f}) * mh::Matrix4::scale({60.f, 1.f, 80.f});
    session->onDraw = [&]() { renderer.drawMesh(*box, groundMaterial, groundWorld, 0, box->indexCount()); };
    const auto setWhole = [&](bool on) {
        for (mh::Node* node : virtualNodes)
        {
            node->setActive(!on);
        }
        for (mh::Node* node : meshNodes)
        {
            node->setActive(on);
        }
    };
    const auto placeMover = [&](const mh::vector3& place) {
        virtualNodes[1]->setPosition(place);
        meshNodes[1]->setPosition(place);
    };
    const auto settle = [&](int frames) {
        for (int i = 0; i < frames; ++i)
        {
            session->frame(scene, kDt, true, nullptr);
        }
    };
    const auto shoot = [&](mh::Image& shot, const char* name) {
        const bool wanted = renderer.requestPresentedCapture();
        session->frame(scene, kDt, true, nullptr);
        const bool taken = wanted && renderer.takePresentedCapture(shot) && !shot.empty();
        const char* dump = std::getenv("MH_BENCH_DUMP");
        if (dump && taken)
        {
            const std::filesystem::path file = std::filesystem::path(dump) /
                (std::string(session->rendererName()) + "-t45-" + name + "-" + std::to_string(shot.width) + "x" + std::to_string(shot.height) + ".rgba");
            if (std::FILE* out = std::fopen(file.string().c_str(), "wb"))
            {
                std::fwrite(shot.pixels.data(), 1, shot.pixels.size(), out);
                std::fclose(out);
            }
        }
        return taken;
    };
    struct Compared
    {
        bool ok = false;
        double mean = 255.0;
        int apart = 0;
        // Pixels a good deal darker in the first picture than in the second.
        int darker = 0;
        int pixels = 0;
    };
    const auto compare = [](const mh::Image& a, const mh::Image& b) {
        Compared out;
        if (a.empty() || b.empty() || a.width != b.width || a.height != b.height)
        {
            return out;
        }
        double difference = 0.0;
        for (std::size_t i = 0; i + 3 < a.pixels.size(); i += 4)
        {
            const int dr = static_cast<int>(a.pixels[i]) - static_cast<int>(b.pixels[i]);
            const int dg = static_cast<int>(a.pixels[i + 1]) - static_cast<int>(b.pixels[i + 1]);
            const int db = static_cast<int>(a.pixels[i + 2]) - static_cast<int>(b.pixels[i + 2]);
            const int sum = std::abs(dr) + std::abs(dg) + std::abs(db);
            difference += sum;
            out.apart += sum > 90 ? 1 : 0;
            out.darker += dr + dg + db < -45 ? 1 : 0;
        }
        out.pixels = a.width * a.height;
        out.mean = difference / (3.0 * out.pixels);
        out.ok = true;
        return out;
    };

    mh::VirtualGeometryTarget target;
    settle(2);
    if (!renderer.virtualGeometryTarget(target))
    {
        result.check(true, "virtual", "this backend does not draw virtualized geometry: the meshes are drawn whole");
        return result;
    }

    // Shadows: the coarse form's, none, and the whole mesh's.
    mh::Image castShot;
    mh::Image bareShot;
    mh::Image wholeShot;
    settle(30);
    const bool castTaken = shoot(castShot, "cast");
    for (mh::VirtualGeometry* object : virtualObjects)
    {
        object->setCastShadows(false);
    }
    settle(30);
    const bool bareTaken = shoot(bareShot, "bare");
    for (mh::VirtualGeometry* object : virtualObjects)
    {
        object->setCastShadows(true);
    }
    setWhole(true);
    settle(30);
    const bool wholeTaken = shoot(wholeShot, "whole");
    setWhole(false);
    const Compared shadow = compare(castShot, bareShot);
    const Compared wholeShadow = compare(wholeShot, bareShot);
    const Compared castPicture = compare(castShot, wholeShot);
    result.extra["shadowPixels"] = shadow.darker;
    result.extra["wholeShadowPixels"] = wholeShadow.darker;
    result.extra["shadowMeanDifference"] = static_cast<float>(castPicture.mean);
    result.extra["shadowPixelsApart"] = castPicture.apart;
    result.check(
        castTaken && bareTaken && wholeTaken && shadow.ok && shadow.darker > shadow.pixels / 400 &&
            std::abs(shadow.darker - wholeShadow.darker) < wholeShadow.darker / 10,
        "shadow",
        std::to_string(shadow.darker) + " pixels in the shadow of the coarse form, " + std::to_string(wholeShadow.darker) +
            " in the whole mesh's");
    result.check(
        castPicture.ok && castPicture.mean < 1.5 && castPicture.apart < castPicture.pixels / 500,
        "shadowed picture",
        "mean difference " + num(static_cast<float>(castPicture.mean)) + " of 255 from the meshes drawn whole, " +
            std::to_string(castPicture.apart) + " pixels far apart");

    // Motion: a ball that slides, shot as it arrives, as virtual geometry and as a mesh. A
    // mesh that moves has motion vectors: the anti-aliasing follows it and the motion blur
    // streaks it. The virtual ball has to come out the same, as near as the two are when
    // both stand still.
    const mh::AntiAliasing before = renderer.antiAliasing();
    // MH_BENCH_T45_SMAA keeps the anti-aliasing the session has, to try the other history.
    if (!std::getenv("MH_BENCH_T45_SMAA"))
    {
        renderer.setAntiAliasing(mh::AntiAliasing::Taa);
    }
    constexpr int kSteps = 30;
    const auto slide = [&](mh::Image& standing, mh::Image& arriving, const char* name) {
        placeMover(moverEnd);
        settle(60);
        const bool stood = shoot(standing, (std::string(name) + "-standing").c_str());
        placeMover(moverStart);
        settle(40);
        for (int step = 1; step < kSteps; ++step)
        {
            placeMover(moverStart + (moverEnd - moverStart) * (static_cast<float>(step) / static_cast<float>(kSteps)));
            session->frame(scene, kDt, true, nullptr);
        }
        placeMover(moverEnd);
        return shoot(arriving, (std::string(name) + "-arriving").c_str()) && stood;
    };
    mh::Image standing;
    mh::Image arriving;
    const bool virtualSlid = slide(standing, arriving, "virtual");
    setWhole(true);
    mh::Image wholeStanding;
    mh::Image wholeArriving;
    const bool wholeSlid = slide(wholeStanding, wholeArriving, "mesh");
    setWhole(false);
    renderer.setAntiAliasing(before);
    const Compared still = compare(standing, wholeStanding);
    const Compared moving = compare(arriving, wholeArriving);
    // The mesh did change as it moved: otherwise the comparison says nothing.
    const Compared streak = compare(wholeArriving, wholeStanding);
    result.extra["stillMeanDifference"] = static_cast<float>(still.mean);
    result.extra["stillPixelsApart"] = still.apart;
    result.extra["movingMeanDifference"] = static_cast<float>(moving.mean);
    result.extra["movingPixelsApart"] = moving.apart;
    // Without its motion vectors the virtual ball is 2.6 times as far from the mesh as this.
    result.check(
        virtualSlid && wholeSlid && still.ok && moving.ok && streak.apart > still.pixels / 2000 &&
            moving.apart <= still.apart * 3 / 2 + still.pixels / 5000 && moving.mean <= still.mean * 1.4 + 0.03,
        "motion",
        "sliding, the virtual ball against the mesh: mean " + num(static_cast<float>(moving.mean)) + " of 255 and " +
            std::to_string(moving.apart) + " pixels far apart; standing, " + num(static_cast<float>(still.mean)) + " and " +
            std::to_string(still.apart));

    // The same slide with a camera's screen in the picture: a monitor over the balls that
    // shows what a second camera sees, which looks at the place the ball arrives at. Each
    // of its pictures is a frame more, drawn from that camera and not shown. Those frames
    // are no part of what the shown ones measure their motion from, and nothing in them is
    // streaked against the frame the window last showed.
    {
        mh::Node* spyNode = scene.createCameraNode(&scene.root(), "Spy");
        mh::Camera* spy = nullptr;
        for (const auto& object : spyNode ? spyNode->objects() : scene.root().objects())
        {
            spy = object && object->asCamera() ? object->asCamera() : spy;
        }
        mh::Mesh quad;
        constexpr float kHalfWide = 0.8f;
        constexpr float kHalfTall = 0.45f;
        const mh::vector3 monitorAt{0.f, 3.7f, -1.f};
        {
            std::vector<mh::Vertex> corners(4);
            const mh::vector3 places[4] = {{-kHalfWide, kHalfTall, 0.f}, {-kHalfWide, -kHalfTall, 0.f}, {kHalfWide, -kHalfTall, 0.f}, {kHalfWide, kHalfTall, 0.f}};
            const mh::vector2 coords[4] = {{0.f, 0.f}, {0.f, 1.f}, {1.f, 1.f}, {1.f, 0.f}};
            for (int i = 0; i < 4; ++i)
            {
                corners[static_cast<std::size_t>(i)].position = places[i];
                corners[static_cast<std::size_t>(i)].texCoord = coords[i];
                corners[static_cast<std::size_t>(i)].normal = {0.f, 0.f, 1.f};
                corners[static_cast<std::size_t>(i)].tangent = {1.f, 0.f, 0.f};
            }
            quad.setVertices(std::move(corners));
            quad.setIndices({0, 1, 2, 0, 2, 3});
            quad.addSubMesh({"", 0, 6});
        }
        mh::Material glass;
        prepareLit(glass);
        glass.setRoughness(1.f);
        mh::Node* monitor = scene.createEmptyNode(&scene.root(), "Monitor");
        mh::CameraScreen* screen = nullptr;
        if (monitor && spy)
        {
            spyNode->setPosition({moverEnd.x, moverEnd.y, 4.5f});
            spy->setPerspective(60.f, 16.f / 9.f, 0.1f, 200.f);
            spy->setEnabled(false);
            monitor->setPosition(monitorAt);
            auto drawn = std::make_unique<mh::GameObject>();
            drawn->setMesh(&quad);
            drawn->addMaterial(&glass);
            monitor->attach(std::move(drawn));
            screen = scene.addCameraScreen(monitor);
            screen->setCamera("Spy");
            screen->setSize(480, 270);
        }
        // The pixels of the monitor's middle in a shot: the main camera is at (0, 2.6, 7),
        // turned 14 degrees down, 60 degrees tall.
        const auto monitorPixel = [&](const mh::Image& shot, float sx, float sy, int& px, int& py) {
            const mh::vector3 from{0.f, 2.6f, 7.f};
            const float turn = 14.f * 3.14159265f / 180.f;
            const mh::vector3 point{monitorAt.x + sx * kHalfWide, monitorAt.y + sy * kHalfTall, monitorAt.z};
            const mh::vector3 d = point - from;
            const float depth = d.y * -std::sin(turn) + d.z * -std::cos(turn);
            const float up = d.y * std::cos(turn) + d.z * -std::sin(turn);
            const float tall = std::tan(30.f * 3.14159265f / 180.f);
            const float aspect = static_cast<float>(shot.width) / static_cast<float>(shot.height);
            px = static_cast<int>((d.x / (depth * tall * aspect) * 0.5f + 0.5f) * static_cast<float>(shot.width));
            py = static_cast<int>((0.5f - up / (depth * tall) * 0.5f) * static_cast<float>(shot.height));
        };
        // How far two shots are from each other on the monitor, its rim left out.
        const auto onMonitor = [&](const mh::Image& a, const mh::Image& b) {
            if (a.empty() || b.empty() || a.width != b.width || a.height != b.height)
            {
                return 255.0;
            }
            int x0 = 0;
            int y0 = 0;
            int x1 = 0;
            int y1 = 0;
            monitorPixel(a, -0.8f, 0.8f, x0, y0);
            monitorPixel(a, 0.8f, -0.8f, x1, y1);
            x0 = std::clamp(x0, 0, a.width - 1);
            x1 = std::clamp(x1, 0, a.width - 1);
            y0 = std::clamp(y0, 0, a.height - 1);
            y1 = std::clamp(y1, 0, a.height - 1);
            double sum = 0.0;
            int count = 0;
            for (int y = y0; y <= y1; ++y)
            {
                for (int x = x0; x <= x1; ++x)
                {
                    const std::size_t i = (static_cast<std::size_t>(y) * static_cast<std::size_t>(a.width) + static_cast<std::size_t>(x)) * 4u;
                    sum += std::abs(static_cast<int>(a.pixels[i]) - static_cast<int>(b.pixels[i])) +
                           std::abs(static_cast<int>(a.pixels[i + 1]) - static_cast<int>(b.pixels[i + 1])) +
                           std::abs(static_cast<int>(a.pixels[i + 2]) - static_cast<int>(b.pixels[i + 2]));
                    ++count;
                }
            }
            return count > 0 ? sum / (3.0 * count) : 255.0;
        };
        // streaks: the mesh has to change as it moves for the comparison to say anything,
        // which it does under temporal anti-aliasing.
        const auto slidCheck = [&](const char* name, const std::string& told, bool streaks) {
            mh::Image stand;
            mh::Image arrive;
            mh::Image wholeStand;
            mh::Image wholeArrive;
            const std::uint32_t picturesBefore = screen ? screen->pictureCount() : 0u;
            const bool slidVirtual = slide(stand, arrive, (std::string(name) + "-virtual").c_str());
            const std::uint32_t pictures = screen ? screen->pictureCount() - picturesBefore : 0u;
            setWhole(true);
            const bool slidWhole = slide(wholeStand, wholeArrive, (std::string(name) + "-mesh").c_str());
            setWhole(false);
            const Compared stillBeside = compare(stand, wholeStand);
            const Compared movingBeside = compare(arrive, wholeArrive);
            const Compared streaked = compare(wholeArrive, wholeStand);
            result.extra[std::string(name) + "MovingMean"] = static_cast<float>(movingBeside.mean);
            result.extra[std::string(name) + "MovingApart"] = movingBeside.apart;
            result.extra[std::string(name) + "Pictures"] = static_cast<float>(pictures);
            result.check(
                screen && slidVirtual && slidWhole && stillBeside.ok && movingBeside.ok && (!streaks || streaked.apart > stillBeside.pixels / 2000) &&
                    movingBeside.apart <= stillBeside.apart * 3 / 2 + stillBeside.pixels / 5000 && movingBeside.mean <= stillBeside.mean * 1.4 + 0.03,
                name,
                told + ", the virtual ball against the mesh: mean " + num(static_cast<float>(movingBeside.mean)) + " of 255 and " +
                    std::to_string(movingBeside.apart) + " pixels far apart; standing, " + num(static_cast<float>(stillBeside.mean)) + " and " +
                    std::to_string(stillBeside.apart) + " (" + std::to_string(pictures) + " pictures drawn for the screen meanwhile)");
            return std::make_pair(stand, arrive);
        };
        // A picture every frame, under temporal anti-aliasing.
        if (!std::getenv("MH_BENCH_T45_SMAA"))
        {
            renderer.setAntiAliasing(mh::AntiAliasing::Taa);
        }
        settle(8);
        slidCheck("motion beside a screen", "sliding with a screen drawn every frame", true);
        renderer.setAntiAliasing(before);
        // With the session's own anti-aliasing, whose history is the frame before: the
        // monitor shows the ball as it arrives as it shows it standing there. The ball was
        // one step back a frame ago, and nothing else is between the two.
        settle(8);
        const std::pair<mh::Image, mh::Image> plain = slidCheck("motion beside a screen, plain", "the same with the session's anti-aliasing", false);
        const double shown = onMonitor(plain.first, plain.second);
        result.extra["screenArrivingDifference"] = static_cast<float>(shown);
        // 2.5 of 255 is the step back alone. A ball streaked in the screen's frame against
        // the frame the window last showed is 3.6 from it.
        result.check(
            screen && shown < 3.0,
            "screen sharp",
            "on the monitor the ball as it arrives is " + num(static_cast<float>(shown)) + " of 255 from the ball standing there");
    }
    return result;
}

// Virtualized geometry behind other virtualized geometry: a large ball with sixteen balls
// behind it. Their clusters are left out while they are hidden, and all of them are in the
// picture in the frame the camera steps aside.
CaseResult runT46(Session* session)
{
    CaseResult result;
    result.id = "T46";
    if (!needRenderer(session, result))
    {
        return result;
    }
    mh::RenderSystem& renderer = session->renderer();
    constexpr float kDt = 1.f / 60.f;
    // MH_BENCH_VIRTUAL_PASSES: 7 is 327 680 triangles a ball, 8 is 1 310 720.
    int passes = 7;
    if (const char* asked = std::getenv("MH_BENCH_VIRTUAL_PASSES"))
    {
        passes = std::clamp(std::atoi(asked), 4, 9);
    }

    mh::Scene scene;
    SceneExit guard{&scene, &renderer};
    mh::Material upperMaterial;
    prepareLit(upperMaterial);
    upperMaterial.setAlbedoColor({0.8f, 0.35f, 0.2f});
    mh::Material lowerMaterial;
    prepareLit(lowerMaterial);
    lowerMaterial.setAlbedoColor({0.2f, 0.45f, 0.8f});
    mh::Material groundMaterial;
    prepareLit(groundMaterial);
    groundMaterial.setAlbedoColor({0.35f, 0.35f, 0.35f});
    auto box = makeBox(0.f);
    addSun(scene, false);
    const mh::vector3 behind{0.f, 2.f, 14.f};
    const mh::vector3 aside{12.f, 2.f, 14.f};
    mh::Camera* camera = addCamera(scene, behind, 60.f, 300.f);
    if (!camera)
    {
        result.check(false, "camera", "no camera");
        return result;
    }

    const std::unique_ptr<mh::Mesh> ball = makeBumpyBall(passes);
    auto data = std::make_shared<mh::VirtualMeshData>();
    if (!mh::buildVirtualMesh(*ball, {}, *data))
    {
        result.check(false, "cook", "the ball could not be cooked");
        return result;
    }

    // The large ball, and behind it rows of balls it covers from where the camera starts.
    // MH_BENCH_T46_ROWS: how many rows of eight, 2 by default.
    int rows = 2;
    if (const char* asked = std::getenv("MH_BENCH_T46_ROWS"))
    {
        rows = std::clamp(std::atoi(asked), 1, 200);
    }
    std::vector<mh::Matrix4> places;
    places.push_back(mh::Matrix4::translation({0.f, 2.f, 0.f}) * mh::Matrix4::scale({3.5f, 3.5f, 3.5f}));
    for (int row = 0; row < rows; ++row)
    {
        for (int column = 0; column < 4; ++column)
        {
            for (int floor = 0; floor < 2; ++floor)
            {
                places.push_back(mh::Matrix4::translation(
                    {-2.4f + 1.6f * static_cast<float>(column), 1.2f + 1.6f * static_cast<float>(floor), -10.f - (rows > 2 ? 1.5f : 4.f) * static_cast<float>(row)}) *
                                 mh::Matrix4::scale({0.7f, 0.7f, 0.7f}));
            }
        }
    }
    std::vector<mh::Node*> nodes;
    for (const mh::Matrix4& place : places)
    {
        mh::Node* node = scene.createVirtualGeometryNode(&scene.root(), "ball");
        const mh::MeshInstance placed = mh::meshInstanceFrom(place);
        node->setPosition(placed.position);
        node->setScale(placed.scale);
        for (const auto& object : node->objects())
        {
            if (mh::VirtualGeometry* virtualGeometry = object ? object->asVirtualGeometry() : nullptr)
            {
                virtualGeometry->setData(data);
                virtualGeometry->setMaterials({&upperMaterial, &lowerMaterial});
            }
        }
        nodes.push_back(node);
    }
    const mh::Matrix4 groundWorld = mh::Matrix4::translation({0.f, -2.f, -10.f}) * mh::Matrix4::scale({80.f, 1.f, 80.f});
    bool whole = false;
    session->onDraw = [&]() {
        renderer.drawMesh(*box, groundMaterial, groundWorld, 0, box->indexCount());
        if (whole)
        {
            for (const mh::Matrix4& place : places)
            {
                renderer.drawMesh(*ball, upperMaterial, place, ball->subMeshes()[0].indexOffset, ball->subMeshes()[0].indexCount);
                renderer.drawMesh(*ball, lowerMaterial, place, ball->subMeshes()[1].indexOffset, ball->subMeshes()[1].indexCount);
            }
        }
    };
    const auto setWhole = [&](bool on) {
        whole = on;
        for (mh::Node* node : nodes)
        {
            node->setActive(!on);
        }
    };
    const auto settle = [&](int frames) {
        for (int i = 0; i < frames; ++i)
        {
            session->frame(scene, kDt, true, nullptr);
        }
    };
    const auto shoot = [&](mh::Image& shot, const char* name) {
        const bool wanted = renderer.requestPresentedCapture();
        session->frame(scene, kDt, true, nullptr);
        const bool taken = wanted && renderer.takePresentedCapture(shot) && !shot.empty();
        const char* dump = std::getenv("MH_BENCH_DUMP");
        if (dump && taken)
        {
            const std::filesystem::path file = std::filesystem::path(dump) /
                (std::string(session->rendererName()) + "-t46-" + name + "-" + std::to_string(shot.width) + "x" + std::to_string(shot.height) + ".rgba");
            if (std::FILE* out = std::fopen(file.string().c_str(), "wb"))
            {
                std::fwrite(shot.pixels.data(), 1, shot.pixels.size(), out);
                std::fclose(out);
            }
        }
        return taken;
    };
    struct Compared
    {
        bool ok = false;
        double mean = 255.0;
        int apart = 0;
        // Pixels of the second picture in the balls' two colours.
        int balls = 0;
        int pixels = 0;
    };
    const auto compare = [](const mh::Image& a, const mh::Image& b) {
        Compared out;
        if (a.empty() || b.empty() || a.width != b.width || a.height != b.height)
        {
            return out;
        }
        double difference = 0.0;
        for (std::size_t i = 0; i + 3 < a.pixels.size(); i += 4)
        {
            const int sum = std::abs(static_cast<int>(a.pixels[i]) - static_cast<int>(b.pixels[i])) +
                            std::abs(static_cast<int>(a.pixels[i + 1]) - static_cast<int>(b.pixels[i + 1])) +
                            std::abs(static_cast<int>(a.pixels[i + 2]) - static_cast<int>(b.pixels[i + 2]));
            difference += sum;
            out.apart += sum > 90 ? 1 : 0;
            const int red = b.pixels[i];
            const int blue = b.pixels[i + 2];
            out.balls += std::abs(red - blue) > 40 && b.pixels[i + 1] < std::max(red, blue) ? 1 : 0;
        }
        out.pixels = a.width * a.height;
        out.mean = difference / (3.0 * out.pixels);
        out.ok = true;
        return out;
    };

    mh::VirtualGeometryTarget target;
    settle(2);
    if (!renderer.virtualGeometryTarget(target))
    {
        result.check(true, "virtual", "this backend does not draw virtualized geometry: the meshes are drawn whole");
        return result;
    }

    // The whole meshes from both places: what each picture should be.
    setWhole(true);
    mh::Image wholeBehind;
    mh::Image wholeAside;
    camera->node()->setPosition(aside);
    settle(10);
    const bool wholeAsideTaken = shoot(wholeAside, "whole-aside");
    camera->node()->setPosition(behind);
    MeasureOptions options;
    options.warmup = 30;
    options.frames = 200;
    options.dt = kDt;
    options.onDraw = session->onDraw;
    const TimedRun wholeRun = session->measure(scene, options);
    session->onDraw = options.onDraw;
    const bool wholeBehindTaken = shoot(wholeBehind, "whole-behind");

    // From behind the large ball: the balls it covers are left out.
    setWhole(false);
    const TimedRun run = session->measure(scene, options);
    takeRun(result, run);
    session->onDraw = options.onDraw;
    mh::Image shotBehind;
    const bool behindTaken = shoot(shotBehind, "behind");
    mh::VirtualGeometryStats stats;
    for (int i = 0; i < 200; ++i)
    {
        session->frame(scene, kDt, true, nullptr);
        stats = scene.virtualGeometryStats();
        if (stats.visibleClusters + stats.hardwareClusters > 0)
        {
            break;
        }
    }
    result.extra["visibleClusters"] = stats.visibleClusters;
    result.extra["hardwareClusters"] = stats.hardwareClusters;
    result.extra["hiddenClusters"] = stats.hiddenClusters;
    result.extra["wholeMedianWallMs"] = wholeRun.medianWall;
    result.extra["wholeMedianGpuMs"] = wholeRun.medianGpu;
    result.check(
        stats.hiddenClusters > stats.visibleClusters + stats.hardwareClusters, "hidden",
        std::to_string(stats.hiddenClusters) + " clusters left out behind others, " + std::to_string(stats.visibleClusters) +
            " drawn in compute and " + std::to_string(stats.hardwareClusters) + " by the rasterizer");
    const Compared fromBehind = compare(shotBehind, wholeBehind);
    result.check(
        behindTaken && wholeBehindTaken && fromBehind.ok && fromBehind.mean < 1.5 && fromBehind.apart < fromBehind.balls / 50 + 50,
        "picture",
        "mean difference " + num(static_cast<float>(fromBehind.mean)) + " of 255 from the meshes drawn whole, " +
            std::to_string(fromBehind.apart) + " pixels far apart");

    // The camera steps aside between one frame and the next: the balls that were hidden are
    // in the first picture from there.
    camera->node()->setPosition(aside);
    mh::Image shotAside;
    const bool asideTaken = shoot(shotAside, "aside");
    const Compared fromAside = compare(shotAside, wholeAside);
    result.extra["asideMeanDifference"] = static_cast<float>(fromAside.mean);
    result.extra["asidePixelsApart"] = fromAside.apart;
    result.check(
        asideTaken && wholeAsideTaken && fromAside.ok && fromAside.balls > fromAside.pixels / 100 && fromAside.mean < 1.5 &&
            fromAside.apart < fromAside.balls / 50 + 50,
        "into sight",
        "the frame the camera steps aside: mean difference " + num(static_cast<float>(fromAside.mean)) + " of 255 from the meshes drawn whole, " +
            std::to_string(fromAside.apart) + " pixels far apart, " + std::to_string(fromAside.balls) + " pixels of balls");
    result.check(
        true, "cost",
        "virtual " + num(run.medianWall) + " ms a frame (GPU " + num(run.medianGpu) + "), whole " + num(wholeRun.medianWall) + " ms (GPU " +
            num(wholeRun.medianGpu) + ")");
    return result;
}

// Virtualized geometry with the effects of a mesh. Four balls in a row: one whose material
// cuts pixels out, one half dissolved with a coloured edge, one with a highlight and one
// with an outline. Shot as virtual geometry and as meshes with the same settings, and as
// meshes with none of them, so each quarter of the picture says whether its effect is there
// and whether it is the mesh's. Then the same balls plain under the Soft toon style, for the
// ink line.
CaseResult runT47(Session* session)
{
    CaseResult result;
    result.id = "T47";
    if (!needRenderer(session, result))
    {
        return result;
    }
    mh::RenderSystem& renderer = session->renderer();
    constexpr float kDt = 1.f / 60.f;
    int passes = 6;
    if (const char* asked = std::getenv("MH_BENCH_VIRTUAL_PASSES"))
    {
        passes = std::clamp(std::atoi(asked), 4, 9);
    }

    mh::Scene scene;
    SceneExit guard{&scene, &renderer};
    // A texture of squares, every other one with no alpha.
    mh::Image squares;
    squares.width = 64;
    squares.height = 64;
    squares.pixels.resize(64 * 64 * 4);
    for (int y = 0; y < 64; ++y)
    {
        for (int x = 0; x < 64; ++x)
        {
            const bool solid = ((x / 8) + (y / 8)) % 2 == 0;
            std::uint8_t* pixel = &squares.pixels[static_cast<std::size_t>(y * 64 + x) * 4];
            pixel[0] = pixel[1] = pixel[2] = 255;
            pixel[3] = solid ? 255 : 0;
        }
    }
    const std::unique_ptr<mh::Texture> squaresTexture = renderer.createTexture(squares, mh::GpuSamplerMode::ClampNearest);
    mh::Material cutMaterial;
    prepareLit(cutMaterial);
    cutMaterial.setAlbedoColor({0.85f, 0.75f, 0.2f});
    cutMaterial.setAlbedo(squaresTexture.get());
    cutMaterial.setCutout(true);
    mh::Material upperMaterial;
    prepareLit(upperMaterial);
    upperMaterial.setAlbedoColor({0.8f, 0.35f, 0.2f});
    mh::Material lowerMaterial;
    prepareLit(lowerMaterial);
    lowerMaterial.setAlbedoColor({0.2f, 0.45f, 0.8f});
    mh::Material groundMaterial;
    prepareLit(groundMaterial);
    groundMaterial.setAlbedoColor({0.3f, 0.3f, 0.3f});
    auto box = makeBox(0.f);
    addSun(scene, false);
    if (mh::Camera* camera = addCamera(scene, {0.f, 1.4f, 8.f}, 60.f, 200.f))
    {
        camera->node()->setEulerDegrees({-4.f, 0.f, 0.f});
    }

    const std::unique_ptr<mh::Mesh> ball = makeBumpyBall(passes);
    auto data = std::make_shared<mh::VirtualMeshData>();
    if (!mh::buildVirtualMesh(*ball, {}, *data))
    {
        result.check(false, "cook", "the ball could not be cooked");
        return result;
    }

    constexpr int kBalls = 4;
    static const char* const kNames[kBalls] = {"cutout", "dissolve", "highlight", "outline"};
    std::vector<mh::VirtualGeometry*> virtualObjects;
    std::vector<mh::GameObject*> meshObjects;
    std::vector<mh::Node*> virtualNodes;
    std::vector<mh::Node*> meshNodes;
    for (int i = 0; i < kBalls; ++i)
    {
        const mh::vector3 place{-4.2f + 2.8f * static_cast<float>(i), 1.2f, 0.f};
        mh::Material* upper = i == 0 ? &cutMaterial : &upperMaterial;
        mh::Material* lower = i == 0 ? &cutMaterial : &lowerMaterial;
        mh::Node* node = scene.createVirtualGeometryNode(&scene.root(), "ball");
        node->setPosition(place);
        for (const auto& object : node->objects())
        {
            if (mh::VirtualGeometry* virtualGeometry = object ? object->asVirtualGeometry() : nullptr)
            {
                virtualGeometry->setData(data);
                virtualGeometry->setMaterials({upper, lower});
                virtualObjects.push_back(virtualGeometry);
            }
        }
        virtualNodes.push_back(node);
        mh::Node* meshNode = scene.createEmptyNode(&scene.root(), "ball mesh");
        auto object = std::make_unique<mh::GameObject>();
        object->setMesh(ball.get());
        object->addMaterial(upper);
        object->addMaterial(lower);
        meshObjects.push_back(object.get());
        meshNode->attach(std::move(object));
        meshNode->setPosition(place);
        meshNode->setActive(false);
        meshNodes.push_back(meshNode);
    }
    if (virtualObjects.size() != kBalls)
    {
        result.check(false, "nodes", "the virtual geometry nodes were not made");
        return result;
    }
    const mh::vector3 edgeColour{1.f, 0.5f, 0.1f};
    const mh::vector3 highlightColour{0.2f, 1.f, 0.4f};
    const mh::vector3 outlineColour{1.f, 0.2f, 0.9f};
    const auto setEffects = [&](bool on) {
        cutMaterial.setCutout(on);
        for (int which = 0; which < 2; ++which)
        {
            // The same calls on the virtual geometry and on the mesh.
            const auto apply = [&](auto* dissolving, auto* highlighted, auto* outlined) {
                dissolving->setDissolve(on ? 0.45f : 0.f);
                dissolving->setDissolveStyle(mh::DissolveStyle::Edge);
                dissolving->setDissolveEdgeColor(edgeColour);
                highlighted->setHighlight(on ? 1.f : 0.f);
                highlighted->setHighlightColor(highlightColour);
                outlined->setOutline(on);
                outlined->setOutlineColor(outlineColour);
            };
            if (which == 0)
            {
                apply(virtualObjects[1], virtualObjects[2], virtualObjects[3]);
            }
            else
            {
                apply(meshObjects[1], meshObjects[2], meshObjects[3]);
            }
        }
    };
    const mh::Matrix4 groundWorld = mh::Matrix4::translation({0.f, -0.5f, -10.f}) * mh::Matrix4::scale({60.f, 1.f, 80.f});
    session->onDraw = [&]() { renderer.drawMesh(*box, groundMaterial, groundWorld, 0, box->indexCount()); };
    const auto setWhole = [&](bool on) {
        for (mh::Node* node : virtualNodes)
        {
            node->setActive(!on);
        }
        for (mh::Node* node : meshNodes)
        {
            node->setActive(on);
        }
    };
    const auto shoot = [&](mh::Image& shot, const char* name) {
        for (int i = 0; i < 20; ++i)
        {
            session->frame(scene, kDt, true, nullptr);
        }
        const bool wanted = renderer.requestPresentedCapture();
        session->frame(scene, kDt, true, nullptr);
        const bool taken = wanted && renderer.takePresentedCapture(shot) && !shot.empty();
        const char* dump = std::getenv("MH_BENCH_DUMP");
        if (dump && taken)
        {
            const std::filesystem::path file = std::filesystem::path(dump) /
                (std::string(session->rendererName()) + "-t47-" + name + "-" + std::to_string(shot.width) + "x" + std::to_string(shot.height) + ".rgba");
            if (std::FILE* out = std::fopen(file.string().c_str(), "wb"))
            {
                std::fwrite(shot.pixels.data(), 1, shot.pixels.size(), out);
                std::fclose(out);
            }
        }
        return taken;
    };
    // The pixels far apart between two pictures, in the columns from first to last of count.
    const auto apart = [](const mh::Image& a, const mh::Image& b, int first, int last, int count) {
        if (a.empty() || b.empty() || a.width != b.width || a.height != b.height)
        {
            return -1;
        }
        int far = 0;
        const int from = a.width * first / count;
        const int to = a.width * last / count;
        for (int y = 0; y < a.height; ++y)
        {
            for (int x = from; x < to; ++x)
            {
                const std::size_t i = (static_cast<std::size_t>(y) * static_cast<std::size_t>(a.width) + static_cast<std::size_t>(x)) * 4;
                const int sum = std::abs(static_cast<int>(a.pixels[i]) - static_cast<int>(b.pixels[i])) +
                                std::abs(static_cast<int>(a.pixels[i + 1]) - static_cast<int>(b.pixels[i + 1])) +
                                std::abs(static_cast<int>(a.pixels[i + 2]) - static_cast<int>(b.pixels[i + 2]));
                far += sum > 90 ? 1 : 0;
            }
        }
        return far;
    };

    mh::VirtualGeometryTarget target;
    session->frame(scene, kDt, true, nullptr);
    session->frame(scene, kDt, true, nullptr);
    if (!renderer.virtualGeometryTarget(target))
    {
        result.check(true, "virtual", "this backend does not draw virtualized geometry: the meshes are drawn whole");
        return result;
    }

    mh::Image plain;
    mh::Image meshes;
    mh::Image virtuals;
    mh::Image virtualPlain;
    setWhole(true);
    setEffects(false);
    bool taken = shoot(plain, "meshes-plain");
    setEffects(true);
    taken = shoot(meshes, "meshes") && taken;
    setWhole(false);
    taken = shoot(virtuals, "virtual") && taken;
    setEffects(false);
    taken = shoot(virtualPlain, "virtual-plain") && taken;
    result.check(taken, "shots", taken ? "the four pictures were taken" : "a picture was not taken");
    const int base = apart(virtualPlain, plain, 0, 1, 1);
    result.check(base >= 0 && base < 4000, "plain", std::to_string(base) + " pixels far apart between the virtual balls and the meshes, with no effect");
    for (int i = 0; i < kBalls; ++i)
    {
        // What the effect changes on the mesh, and how far the virtual ball with it is from
        // the mesh with it.
        const int effect = apart(meshes, plain, i, i + 1, kBalls);
        const int difference = apart(virtuals, meshes, i, i + 1, kBalls);
        result.extra[std::string(kNames[i]) + "Pixels"] = effect;
        result.extra[std::string(kNames[i]) + "PixelsApart"] = difference;
        // WebGPU draws a mesh's two sides and the virtual ball's one, so through the holes of
        // the first two the mesh shows its inside: there the two are further apart.
        const bool holes = i < 2 && std::string(session->rendererName()) == "webgpu";
        result.check(
            effect > 500 && difference >= 0 && difference < effect / (holes ? 2 : 4) + 300, kNames[i],
            "it changes " + std::to_string(effect) + " pixels of the mesh; the virtual ball with it is " + std::to_string(difference) +
                " pixels far apart from the mesh with it");
    }

    // The ink line: plain balls under the Soft toon style, their materials cels, and under
    // it with no line.
    const mh::VisualStyleId styleBefore = scene.visualStyle();
    scene.setVisualStyle(mh::VisualStyleId::SoftToon);
    for (mh::Material* material : {&cutMaterial, &upperMaterial, &lowerMaterial})
    {
        material->setShader("gbuffer_toon");
        material->setRoughness(1.f);
    }
    mh::Image inkMeshes;
    mh::Image inkVirtual;
    mh::Image inkNone;
    setWhole(true);
    bool inkTaken = shoot(inkMeshes, "ink-meshes");
    setWhole(false);
    inkTaken = shoot(inkVirtual, "ink-virtual") && inkTaken;
    for (mh::Material* material : {&cutMaterial, &upperMaterial, &lowerMaterial})
    {
        material->setLineWidth(0.f);
    }
    inkTaken = shoot(inkNone, "ink-none") && inkTaken;
    scene.setVisualStyle(styleBefore);
    const int line = apart(inkVirtual, inkNone, 0, 1, 1);
    const int lineApart = apart(inkVirtual, inkMeshes, 0, 1, 1);
    result.extra["inkLinePixels"] = line;
    result.extra["inkLinePixelsApart"] = lineApart;
    result.check(
        inkTaken && line > 1500 && lineApart >= 0 && lineApart < line / 2 + 4000, "ink line",
        "the line changes " + std::to_string(line) + " pixels of the virtual balls; with it they are " + std::to_string(lineApart) +
            " pixels far apart from the meshes with theirs");
    return result;
}

// Virtualized geometry by the page. A ball is cooked, written to a file and opened from it
// twice, as two meshes 60 m apart, so their pages are read from the disk as the view asks for
// them, into a memory smaller than one ball takes whole. Seen from afar they have few pages;
// from near, the first has the pages of what is seen of it; then the second has, with the
// first's let go to make room. Each time the picture is the whole meshes' once the pages
// have come.
CaseResult runT48(Session* session)
{
    CaseResult result;
    result.id = "T48";
    if (!needRenderer(session, result))
    {
        return result;
    }
    mh::RenderSystem& renderer = session->renderer();
    constexpr float kDt = 1.f / 60.f;
    // MH_BENCH_VIRTUAL_PASSES: 7 is 327 680 triangles, 8 is 1 310 720.
    int passes = 7;
    if (const char* asked = std::getenv("MH_BENCH_VIRTUAL_PASSES"))
    {
        passes = std::clamp(std::atoi(asked), 4, 9);
    }
    // MH_BENCH_T48_MEMORY: the megabytes the pages may take.
    std::size_t memory = 8;
    if (const char* asked = std::getenv("MH_BENCH_T48_MEMORY"))
    {
        memory = static_cast<std::size_t>(std::max(std::atoi(asked), 1));
    }

    // The meshes keep the file open for as long as the scene has them: it is removed once
    // the scene is gone (what is declared first goes last).
    const auto file = std::filesystem::temp_directory_path() / "mh-bench-t48.mhvmesh";
    struct RemoveFile
    {
        std::filesystem::path path;
        ~RemoveFile()
        {
            std::error_code ignored;
            std::filesystem::remove(path, ignored);
        }
    } removeFile{file};

    mh::Scene scene;
    SceneExit guard{&scene, &renderer};
    scene.setVirtualGeometryMemory(memory);
    mh::Material upperMaterial;
    prepareLit(upperMaterial);
    upperMaterial.setAlbedoColor({0.8f, 0.35f, 0.2f});
    mh::Material lowerMaterial;
    prepareLit(lowerMaterial);
    lowerMaterial.setAlbedoColor({0.2f, 0.45f, 0.8f});
    mh::Material groundMaterial;
    prepareLit(groundMaterial);
    groundMaterial.setAlbedoColor({0.35f, 0.35f, 0.35f});
    auto box = makeBox(0.f);
    addSun(scene, false);
    mh::Camera* camera = addCamera(scene, {0.f, 1.2f, 70.f}, 60.f, 300.f);
    if (!camera)
    {
        result.check(false, "camera", "no camera");
        return result;
    }

    const std::unique_ptr<mh::Mesh> ball = makeBumpyBall(passes);
    auto data = std::make_shared<mh::VirtualMeshData>();
    auto second = std::make_shared<mh::VirtualMeshData>();
    std::uint64_t wholeBytes = 0;
    std::size_t pageCount = 0;
    std::size_t pageVertices = 0;
    {
        mh::VirtualMeshData cooked;
        if (!mh::buildVirtualMesh(*ball, {}, cooked) || !mh::writeVirtualMesh(cooked, file) || !mh::openVirtualMesh(file, *data) ||
            !mh::openVirtualMesh(file, *second))
        {
            result.check(false, "cook", "the ball could not be cooked, written and opened");
            return result;
        }
        wholeBytes = cooked.vertices.size() * sizeof(mh::VirtualVertex) + (cooked.clusterVertices.size() + cooked.triangles.size()) * sizeof(std::uint32_t);
        pageCount = cooked.pages.size();
        pageVertices = cooked.vertices.size();
    }
    result.extra["pageVertices"] = static_cast<std::uint32_t>(pageVertices);
    result.extra["meshVertices"] = ball->vertexCount();
    result.extra["pages"] = static_cast<std::uint32_t>(pageCount);
    result.extra["wholeMegabytes"] = static_cast<float>(wholeBytes) / (1024.f * 1024.f);
    result.check(
        data->file != nullptr && second->file != nullptr && data->vertices.empty() && wholeBytes > memory * 1024u * 1024u, "file",
        "two meshes of " + std::to_string(pageCount) + " pages and " + num(static_cast<float>(wholeBytes) / (1024.f * 1024.f)) +
            " MB each (" + std::to_string(pageVertices) + " vertices in the pages for " + std::to_string(ball->vertexCount()) +
            " of the mesh), left in the file; " + std::to_string(memory) + " MB for them on the GPU");

    std::vector<mh::Node*> nodes;
    std::vector<mh::Node*> meshNodes;
    for (int i = 0; i < 2; ++i)
    {
        const mh::vector3 place{i == 0 ? -30.f : 30.f, 1.2f, 0.f};
        mh::Node* node = scene.createVirtualGeometryNode(&scene.root(), "ball");
        node->setPosition(place);
        for (const auto& object : node->objects())
        {
            if (mh::VirtualGeometry* virtualGeometry = object ? object->asVirtualGeometry() : nullptr)
            {
                virtualGeometry->setData(i == 0 ? data : second);
                virtualGeometry->setMaterials({&upperMaterial, &lowerMaterial});
            }
        }
        nodes.push_back(node);
        mh::Node* meshNode = scene.createEmptyNode(&scene.root(), "ball mesh");
        auto object = std::make_unique<mh::GameObject>();
        object->setMesh(ball.get());
        object->addMaterial(&upperMaterial);
        object->addMaterial(&lowerMaterial);
        meshNode->attach(std::move(object));
        meshNode->setPosition(place);
        meshNode->setActive(false);
        meshNodes.push_back(meshNode);
    }
    const mh::Matrix4 groundWorld = mh::Matrix4::translation({0.f, -1.5f, -10.f}) * mh::Matrix4::scale({120.f, 1.f, 120.f});
    session->onDraw = [&]() { renderer.drawMesh(*box, groundMaterial, groundWorld, 0, box->indexCount()); };
    const auto setWhole = [&](bool on) {
        for (mh::Node* node : nodes)
        {
            node->setActive(!on);
        }
        for (mh::Node* meshNode : meshNodes)
        {
            meshNode->setActive(on);
        }
    };
    const auto shoot = [&](mh::Image& shot, const char* name) {
        const bool wanted = renderer.requestPresentedCapture();
        session->frame(scene, kDt, true, nullptr);
        const bool taken = wanted && renderer.takePresentedCapture(shot) && !shot.empty();
        const char* dump = std::getenv("MH_BENCH_DUMP");
        if (dump && taken)
        {
            const std::filesystem::path out = std::filesystem::path(dump) /
                (std::string(session->rendererName()) + "-t48-" + name + "-" + std::to_string(shot.width) + "x" + std::to_string(shot.height) + ".rgba");
            if (std::FILE* to = std::fopen(out.string().c_str(), "wb"))
            {
                std::fwrite(shot.pixels.data(), 1, shot.pixels.size(), to);
                std::fclose(to);
            }
        }
        return taken;
    };
    struct Compared
    {
        bool ok = false;
        double mean = 255.0;
        int apart = 0;
        int balls = 0;
    };
    const auto compare = [](const mh::Image& a, const mh::Image& b) {
        Compared out;
        if (a.empty() || b.empty() || a.width != b.width || a.height != b.height)
        {
            return out;
        }
        double difference = 0.0;
        for (std::size_t i = 0; i + 3 < a.pixels.size(); i += 4)
        {
            const int sum = std::abs(static_cast<int>(a.pixels[i]) - static_cast<int>(b.pixels[i])) +
                            std::abs(static_cast<int>(a.pixels[i + 1]) - static_cast<int>(b.pixels[i + 1])) +
                            std::abs(static_cast<int>(a.pixels[i + 2]) - static_cast<int>(b.pixels[i + 2]));
            difference += sum;
            out.apart += sum > 90 ? 1 : 0;
            const int red = b.pixels[i];
            const int blue = b.pixels[i + 2];
            out.balls += std::abs(red - blue) > 40 && b.pixels[i + 1] < std::max(red, blue) ? 1 : 0;
        }
        out.mean = difference / (3.0 * a.width * a.height);
        out.ok = true;
        return out;
    };

    mh::VirtualGeometryTarget target;
    session->frame(scene, kDt, true, nullptr);
    session->frame(scene, kDt, true, nullptr);
    if (!renderer.virtualGeometryTarget(target))
    {
        result.check(true, "virtual", "this backend does not draw virtualized geometry: the meshes are drawn whole");
        return result;
    }

    // A view: where the camera is, looking down -z. The pages come over some frames; it has
    // settled when nothing was read for longer than a page is kept that nothing asks for,
    // since a page waits for room until then.
    struct View
    {
        const char* name;
        mh::vector3 eye;
    };
    const View views[3] = {{"far", {0.f, 1.2f, 70.f}}, {"first", {-30.f, 1.2f, 3.2f}}, {"second", {30.f, 1.2f, 3.2f}}};
    constexpr int kQuiet = 40;
    mh::VirtualGeometryStats stats;
    std::uint64_t bytesFar = 0;
    std::uint64_t most = 0;
    for (const View& view : views)
    {
        camera->node()->setPosition(view.eye);
        setWhole(true);
        mh::Image wholeShot;
        for (int i = 0; i < 4; ++i)
        {
            session->frame(scene, kDt, true, nullptr);
        }
        const bool wholeTaken = shoot(wholeShot, (std::string(view.name) + "-whole").c_str());
        setWhole(false);
        // The first frame from here, before any page it asks for has come: coarser, and whole.
        mh::Image firstShot;
        const bool firstTaken = shoot(firstShot, (std::string(view.name) + "-first").c_str());
        const std::uint64_t loadedBefore = scene.virtualGeometryStats().pagesLoaded;
        const std::uint64_t droppedBefore = scene.virtualGeometryStats().pagesDropped;
        int frames = 0;
        int quiet = 0;
        std::uint64_t loaded = loadedBefore;
        for (; frames < 900 && quiet < kQuiet; ++frames)
        {
            session->frame(scene, kDt, true, nullptr);
            stats = scene.virtualGeometryStats();
            quiet = stats.pagesLoaded == loaded ? quiet + 1 : 0;
            loaded = stats.pagesLoaded;
            most = std::max(most, stats.pageBytes);
        }
        mh::Image shot;
        const bool taken = shoot(shot, view.name);
        const Compared settled = compare(shot, wholeShot);
        const Compared first = compare(firstShot, wholeShot);
        const std::string name = view.name;
        result.extra[name + "PagesHere"] = stats.pagesHere;
        result.extra[name + "Megabytes"] = static_cast<float>(stats.pageBytes) / (1024.f * 1024.f);
        result.extra[name + "PagesLoaded"] = static_cast<std::uint32_t>(stats.pagesLoaded - loadedBefore);
        result.extra[name + "PagesDropped"] = static_cast<std::uint32_t>(stats.pagesDropped - droppedBefore);
        result.extra[name + "Frames"] = frames - quiet;
        result.extra[name + "MeanDifference"] = static_cast<float>(settled.mean);
        result.extra[name + "PixelsApart"] = settled.apart;
        result.extra[name + "FirstPixelsApart"] = first.apart;
        if (name == "far")
        {
            bytesFar = stats.pageBytes;
        }
        result.check(
            taken && wholeTaken && firstTaken && settled.ok && quiet >= kQuiet && settled.mean < 1.5 && settled.apart < settled.balls / 50 + 600 &&
                first.ok && first.apart < first.balls / 4 + 2000,
            view.name,
            std::to_string(stats.pagesHere) + " pages on the GPU, " + num(static_cast<float>(stats.pageBytes) / (1024.f * 1024.f)) + " MB; " +
                std::to_string(stats.pagesLoaded - loadedBefore) + " read in " + std::to_string(frames - quiet) + " frames, " +
                std::to_string(stats.pagesDropped - droppedBefore) + " let go; mean difference " + num(static_cast<float>(settled.mean)) +
                " of 255 from the mesh, " + std::to_string(settled.apart) + " pixels far apart (" + std::to_string(first.apart) +
                " in the first frame)");
    }
    result.extra["mostMegabytes"] = static_cast<float>(most) / (1024.f * 1024.f);
    // From afar a small part of the meshes is on the GPU; never more than the memory given;
    // and going to the second ball let go of pages of the first to make room.
    result.check(
        bytesFar > 0 && bytesFar < wholeBytes / 8 && most <= stats.memoryBytes && stats.memoryBytes == memory * 1024u * 1024u &&
            stats.pagesDropped > 0 && stats.pages == pageCount * 2,
        "memory",
        "from afar " + num(static_cast<float>(bytesFar) / (1024.f * 1024.f)) + " MB of " + num(static_cast<float>(wholeBytes) / (1024.f * 1024.f)) +
            "; " + num(static_cast<float>(most) / (1024.f * 1024.f)) + " MB at most of " + std::to_string(memory) + "; " +
            std::to_string(stats.pagesLoaded) + " pages read and " + std::to_string(stats.pagesDropped) + " let go in all");
    return result;
}

// T49: a mesh's virtualized file cooked again, and then removed, under a scene that draws
// it and another mesh: what a tool does while the scene is open (Scene::forgetVirtualMesh).
CaseResult runT49(Session* session)
{
    CaseResult result;
    result.id = "T49";
    if (!needRenderer(session, result))
    {
        return result;
    }
    mh::RenderSystem& renderer = session->renderer();
    constexpr float kDt = 1.f / 60.f;

    // The scene holds the files open while it draws them: the folder goes once the scene is
    // gone (what is declared first goes last).
    const auto folder = std::filesystem::temp_directory_path() / "mh-bench-t49";
    struct RemoveFolder
    {
        std::filesystem::path path;
        ~RemoveFolder()
        {
            std::error_code ignored;
            std::filesystem::remove_all(path, ignored);
        }
    } removeFolder{folder};
    std::error_code ignored;
    std::filesystem::remove_all(folder, ignored);
    std::filesystem::create_directories(folder, ignored);

    mh::Scene scene;
    SceneExit guard{&scene, &renderer};
    mh::Material upperMaterial;
    prepareLit(upperMaterial);
    upperMaterial.setAlbedoColor({0.8f, 0.35f, 0.2f});
    mh::Material lowerMaterial;
    prepareLit(lowerMaterial);
    lowerMaterial.setAlbedoColor({0.2f, 0.45f, 0.8f});
    mh::Material groundMaterial;
    prepareLit(groundMaterial);
    groundMaterial.setAlbedoColor({0.35f, 0.35f, 0.35f});
    auto box = makeBox(0.f);
    addSun(scene, false);
    mh::Camera* camera = addCamera(scene, {0.f, 1.2f, 6.5f}, 60.f, 300.f);
    if (!camera)
    {
        result.check(false, "camera", "no camera");
        return result;
    }

    const std::unique_ptr<mh::Mesh> ball = makeBumpyBall(6);
    mh::VirtualMeshData cooked;
    const char* const ids[2] = {"left", "right"};
    bool written = mh::buildVirtualMesh(*ball, {}, cooked);
    for (const char* id : ids)
    {
        const auto meshFile = folder / (std::string(id) + ".mhmesh");
        written = written && mh::writeMeshBinary(*ball, meshFile) && mh::writeVirtualMesh(cooked, scene.virtualMeshFileOf(meshFile)) &&
                  scene.addMeshAsset(id, meshFile);
    }
    if (!written)
    {
        result.check(false, "cook", "the ball could not be cooked, written and added to the scene");
        return result;
    }
    for (int i = 0; i < 2; ++i)
    {
        mh::Node* node = scene.createVirtualGeometryNode(&scene.root(), ids[i]);
        node->setPosition({i == 0 ? -1.6f : 1.6f, 1.2f, 0.f});
        for (const auto& object : node->objects())
        {
            if (mh::VirtualGeometry* virtualGeometry = object ? object->asVirtualGeometry() : nullptr)
            {
                virtualGeometry->setMeshId(ids[i]);
                virtualGeometry->setMaterials({&upperMaterial, &lowerMaterial});
            }
        }
    }
    const mh::Matrix4 groundWorld = mh::Matrix4::translation({0.f, -1.5f, -10.f}) * mh::Matrix4::scale({120.f, 1.f, 120.f});
    session->onDraw = [&]() { renderer.drawMesh(*box, groundMaterial, groundWorld, 0, box->indexCount()); };

    mh::VirtualGeometryTarget target;
    session->frame(scene, kDt, true, nullptr);
    session->frame(scene, kDt, true, nullptr);
    if (!renderer.virtualGeometryTarget(target))
    {
        result.check(true, "virtual", "this backend does not draw virtualized geometry: the meshes are drawn whole");
        return result;
    }

    // Frames until no page was read for a while, then a picture and the counts.
    struct Seen
    {
        bool taken = false;
        mh::Image shot;
        mh::VirtualGeometryStats stats;
        int balls = 0;
    };
    const auto settle = [&](const char* name) {
        Seen seen;
        std::uint64_t loaded = scene.virtualGeometryStats().pagesLoaded;
        int quiet = 0;
        for (int frames = 0; frames < 900 && quiet < 40; ++frames)
        {
            session->frame(scene, kDt, true, nullptr);
            seen.stats = scene.virtualGeometryStats();
            quiet = seen.stats.pagesLoaded == loaded ? quiet + 1 : 0;
            loaded = seen.stats.pagesLoaded;
        }
        const bool wanted = renderer.requestPresentedCapture();
        session->frame(scene, kDt, true, nullptr);
        seen.taken = wanted && renderer.takePresentedCapture(seen.shot) && !seen.shot.empty();
        seen.stats = scene.virtualGeometryStats();
        for (std::size_t i = 0; seen.taken && i + 3 < seen.shot.pixels.size(); i += 4)
        {
            const int red = seen.shot.pixels[i];
            const int blue = seen.shot.pixels[i + 2];
            seen.balls += std::abs(red - blue) > 40 && seen.shot.pixels[i + 1] < std::max(red, blue) ? 1 : 0;
        }
        const char* dump = std::getenv("MH_BENCH_DUMP");
        if (dump && seen.taken)
        {
            const std::filesystem::path out = std::filesystem::path(dump) /
                (std::string(session->rendererName()) + "-t49-" + name + "-" + std::to_string(seen.shot.width) + "x" +
                 std::to_string(seen.shot.height) + ".rgba");
            if (std::FILE* to = std::fopen(out.string().c_str(), "wb"))
            {
                std::fwrite(seen.shot.pixels.data(), 1, seen.shot.pixels.size(), to);
                std::fclose(to);
            }
        }
        return seen;
    };
    const auto apart = [](const mh::Image& a, const mh::Image& b) {
        if (a.empty() || b.empty() || a.width != b.width || a.height != b.height)
        {
            return -1;
        }
        int count = 0;
        for (std::size_t i = 0; i + 3 < a.pixels.size(); i += 4)
        {
            const int sum = std::abs(static_cast<int>(a.pixels[i]) - static_cast<int>(b.pixels[i])) +
                            std::abs(static_cast<int>(a.pixels[i + 1]) - static_cast<int>(b.pixels[i + 1])) +
                            std::abs(static_cast<int>(a.pixels[i + 2]) - static_cast<int>(b.pixels[i + 2]));
            count += sum > 90 ? 1 : 0;
        }
        return count;
    };
    const auto drawn = [](const mh::VirtualGeometryStats& stats) { return stats.visibleClusters + stats.hardwareClusters; };

    const Seen before = settle("before");
    result.extra["ballPixels"] = before.balls;
    result.extra["clusters"] = drawn(before.stats);
    result.check(
        before.taken && before.stats.instances == 2 && drawn(before.stats) > 0 && before.stats.pagesHere > 0 && before.balls > 20000, "drawn",
        "two meshes from their files: " + std::to_string(drawn(before.stats)) + " clusters, " + std::to_string(before.stats.pagesHere) +
            " pages on the GPU, " + std::to_string(before.balls) + " pixels of them");

    // Cooked again: the scene lets go of the mesh, the file is written, and both meshes are
    // drawn as before, the one that was not touched too.
    scene.forgetVirtualMesh("left");
    const bool rewritten = mh::writeVirtualMesh(cooked, scene.virtualMeshFile("left"));
    const Seen again = settle("again");
    const int againApart = apart(before.shot, again.shot);
    result.extra["againPixelsApart"] = againApart;
    result.extra["againClusters"] = drawn(again.stats);
    result.check(
        rewritten && again.taken && again.stats.instances == 2 && drawn(again.stats) > 0 && again.stats.pagesHere > 0 && againApart >= 0 &&
            againApart < before.balls / 50 + 600,
        "cooked again",
        std::to_string(drawn(again.stats)) + " clusters and " + std::to_string(again.stats.pagesHere) + " pages after; " +
            std::to_string(againApart) + " pixels far apart from before");

    // Removed: the file is closed, so it can be; its node is drawn whole and the other mesh
    // still by its clusters.
    scene.forgetVirtualMesh("left");
    std::error_code gone;
    const bool removed = std::filesystem::remove(scene.virtualMeshFile("left"), gone) && !gone;
    const Seen after = settle("removed");
    const int afterApart = apart(before.shot, after.shot);
    result.extra["removedPixelsApart"] = afterApart;
    result.check(
        removed && after.taken && after.stats.instances == 1 && drawn(after.stats) > 0 && afterApart >= 0 &&
            afterApart < before.balls / 50 + 600,
        "removed",
        "the file removed under the open scene; one mesh drawn whole and one by " + std::to_string(drawn(after.stats)) + " clusters; " +
            std::to_string(afterApart) + " pixels far apart from before");
    return result;
}

// T50: the tree of pages. A field of balls of 327 680 triangles each, a thousand of them: the
// instances in view have millions of clusters between them, and the walk of their trees
// hands the cull the few a view needs. The picture against the same balls as meshes.
CaseResult runT50(Session* session)
{
    CaseResult result;
    result.id = "T50";
    if (!needRenderer(session, result))
    {
        return result;
    }
    mh::RenderSystem& renderer = session->renderer();
    constexpr float kDt = 1.f / 60.f;
    // MH_BENCH_VIRTUAL_PASSES: 7 is 327 680 triangles a ball, 8 is 1 310 720.
    int passes = 7;
    if (const char* asked = std::getenv("MH_BENCH_VIRTUAL_PASSES"))
    {
        passes = std::clamp(std::atoi(asked), 4, 9);
    }
    // MH_BENCH_T50_SIDE: how many balls along each side of the field, 32 by default.
    int side = 32;
    if (const char* asked = std::getenv("MH_BENCH_T50_SIDE"))
    {
        side = std::clamp(std::atoi(asked), 2, 128);
    }

    mh::Scene scene;
    SceneExit guard{&scene, &renderer};
    mh::Material upperMaterial;
    prepareLit(upperMaterial);
    upperMaterial.setAlbedoColor({0.8f, 0.35f, 0.2f});
    mh::Material lowerMaterial;
    prepareLit(lowerMaterial);
    lowerMaterial.setAlbedoColor({0.2f, 0.45f, 0.8f});
    mh::Material groundMaterial;
    prepareLit(groundMaterial);
    groundMaterial.setAlbedoColor({0.35f, 0.35f, 0.35f});
    auto box = makeBox(0.f);
    addSun(scene, false);
    const float depth = 3.f * static_cast<float>(side);
    if (mh::Camera* camera = addCamera(scene, {0.f, 3.f, 1.f}, 60.f, depth + 100.f))
    {
        camera->node()->setEulerDegrees({-12.f, 0.f, 0.f});
    }

    const std::unique_ptr<mh::Mesh> ball = makeBumpyBall(passes);
    const std::uint32_t ballTriangles = ball->indexCount() / 3;
    auto data = std::make_shared<mh::VirtualMeshData>();
    if (!mh::buildVirtualMesh(*ball, {}, *data))
    {
        result.check(false, "cook", "the ball could not be cooked");
        return result;
    }

    std::vector<mh::Matrix4> places;
    for (int row = 0; row < side; ++row)
    {
        for (int column = 0; column < side; ++column)
        {
            places.push_back(mh::Matrix4::translation(
                {3.f * (static_cast<float>(column) - 0.5f * static_cast<float>(side - 1)), 1.2f, -4.f - 3.f * static_cast<float>(row)}));
        }
    }
    std::vector<mh::Node*> nodes;
    for (const mh::Matrix4& place : places)
    {
        mh::Node* node = scene.createVirtualGeometryNode(&scene.root(), "ball");
        node->setPosition(mh::meshInstanceFrom(place).position);
        for (const auto& object : node->objects())
        {
            if (mh::VirtualGeometry* virtualGeometry = object ? object->asVirtualGeometry() : nullptr)
            {
                virtualGeometry->setData(data);
                virtualGeometry->setMaterials({&upperMaterial, &lowerMaterial});
            }
        }
        nodes.push_back(node);
    }
    const mh::Matrix4 groundWorld =
        mh::Matrix4::translation({0.f, -0.5f, -0.5f * depth}) * mh::Matrix4::scale({2.f * depth + 40.f, 1.f, 2.f * depth + 40.f});
    bool whole = false;
    session->onDraw = [&]() {
        renderer.drawMesh(*box, groundMaterial, groundWorld, 0, box->indexCount());
        if (whole)
        {
            for (const mh::Matrix4& place : places)
            {
                renderer.drawMesh(*ball, upperMaterial, place, ball->subMeshes()[0].indexOffset, ball->subMeshes()[0].indexCount);
                renderer.drawMesh(*ball, lowerMaterial, place, ball->subMeshes()[1].indexOffset, ball->subMeshes()[1].indexCount);
            }
        }
    };
    const auto setWhole = [&](bool on) {
        whole = on;
        for (mh::Node* node : nodes)
        {
            node->setActive(!on);
        }
    };
    const auto shoot = [&](mh::Image& shot, const char* name) {
        const bool wanted = renderer.requestPresentedCapture();
        session->frame(scene, kDt, true, nullptr);
        const bool taken = wanted && renderer.takePresentedCapture(shot) && !shot.empty();
        const char* dump = std::getenv("MH_BENCH_DUMP");
        if (dump && taken)
        {
            const std::filesystem::path file = std::filesystem::path(dump) /
                (std::string(session->rendererName()) + "-t50-" + name + "-" + std::to_string(shot.width) + "x" + std::to_string(shot.height) + ".rgba");
            if (std::FILE* out = std::fopen(file.string().c_str(), "wb"))
            {
                std::fwrite(shot.pixels.data(), 1, shot.pixels.size(), out);
                std::fclose(out);
            }
        }
        return taken;
    };

    mh::VirtualGeometryTarget target;
    session->frame(scene, kDt, true, nullptr);
    if (!renderer.virtualGeometryTarget(target))
    {
        result.check(true, "virtual", "this backend does not draw virtualized geometry: the meshes are drawn whole");
        return result;
    }

    // The whole meshes, a few frames of them: every triangle of every ball is a long frame.
    setWhole(true);
    for (int i = 0; i < 3; ++i)
    {
        session->frame(scene, kDt, true, nullptr);
    }
    mh::Image wholeShot;
    const bool wholeTaken = shoot(wholeShot, "whole");

    setWhole(false);
    MeasureOptions options;
    options.warmup = 30;
    options.frames = 200;
    options.dt = kDt;
    options.onDraw = session->onDraw;
    const TimedRun run = session->measure(scene, options);
    takeRun(result, run);
    session->onDraw = options.onDraw;
    mh::Image shot;
    const bool taken = shoot(shot, "virtual");

    // What was looked at and what was drawn: the counts come back from the GPU some frames later.
    mh::VirtualGeometryStats stats;
    for (int i = 0; i < 200; ++i)
    {
        session->frame(scene, kDt, true, nullptr);
        stats = scene.virtualGeometryStats();
        if (stats.visibleClusters + stats.hardwareClusters > 0 && stats.consideredClusters > 0)
        {
            break;
        }
    }
    result.extra["instances"] = stats.instances;
    result.extra["candidates"] = stats.candidates;
    result.extra["consideredClusters"] = stats.consideredClusters;
    result.extra["visibleClusters"] = stats.visibleClusters;
    result.extra["hardwareClusters"] = stats.hardwareClusters;
    result.extra["hiddenClusters"] = stats.hiddenClusters;
    const std::uint32_t drawn = stats.visibleClusters + stats.hardwareClusters;
    result.check(
        stats.instances > places.size() / 4 && drawn > 0 && stats.visibleClusters < stats.visibleCapacity, "clusters",
        std::to_string(stats.visibleClusters) + " clusters drawn in compute, " + std::to_string(stats.hardwareClusters) +
            " by the rasterizer and " + std::to_string(stats.hiddenClusters) + " left out behind others, of " +
            std::to_string(stats.candidates) + " in " + std::to_string(stats.instances) + " balls of " + std::to_string(ballTriangles) +
            " triangles in view");
    if (stats.consideredClusters >= stats.candidates)
    {
        // MH_VIRTUAL_HIERARCHY=0, to time the same field with every cluster looked at.
        result.check(true, "walk", "no walk of the trees: the cull looked at every one of the " + std::to_string(stats.candidates) + " clusters");
    }
    else
    {
        // Everything drawn or hidden was listed, and it is a small part of what the balls
        // have. The field is several parts of the walk: the balls' spans are more than one
        // part holds.
        result.check(
            stats.consideredClusters >= drawn + stats.hiddenClusters && stats.consideredClusters < stats.candidates / 8,
            "walk",
            "the walk of the trees handed the cull " + std::to_string(stats.consideredClusters) + " clusters of " +
                std::to_string(stats.candidates));
    }

    int ballPixels = 0;
    int apart = 0;
    double difference = 0.0;
    const bool comparable = taken && wholeTaken && shot.width == wholeShot.width && shot.height == wholeShot.height;
    if (comparable)
    {
        for (std::size_t i = 0; i + 3 < shot.pixels.size(); i += 4)
        {
            const int dr = std::abs(static_cast<int>(shot.pixels[i]) - static_cast<int>(wholeShot.pixels[i]));
            const int dg = std::abs(static_cast<int>(shot.pixels[i + 1]) - static_cast<int>(wholeShot.pixels[i + 1]));
            const int db = std::abs(static_cast<int>(shot.pixels[i + 2]) - static_cast<int>(wholeShot.pixels[i + 2]));
            difference += dr + dg + db;
            apart += dr + dg + db > 90 ? 1 : 0;
            const int red = wholeShot.pixels[i];
            const int blue = wholeShot.pixels[i + 2];
            ballPixels += std::abs(red - blue) > 40 && wholeShot.pixels[i + 1] < std::max(red, blue) ? 1 : 0;
        }
    }
    const int pixels = comparable ? shot.width * shot.height : 0;
    const double mean = pixels > 0 ? difference / (3.0 * pixels) : 255.0;
    result.extra["meanDifference"] = static_cast<float>(mean);
    result.extra["pixelsApart"] = apart;
    // The balls take a third of the picture and most of them are a few pixels wide, where a
    // mesh of that many triangles and its coarse clusters shade differently: the bar is the
    // other cases' for the pixels far apart, and twice theirs for the mean.
    result.check(
        comparable && ballPixels > pixels / 20 && mean < 3.0 && apart < ballPixels / 50 + 50,
        "picture",
        "mean difference " + num(static_cast<float>(mean)) + " of 255 from the meshes drawn whole, " + std::to_string(apart) +
            " pixels far apart of " + std::to_string(ballPixels) + " of the balls");
    result.check(true, "cost", "virtual " + num(run.medianWall) + " ms a frame (GPU " + num(run.medianGpu) + ")");
    return result;
}

// T51: the shadows of many nodes of one virtual mesh. A grid of balls over a floor, lit in
// turn by a sun, a spot light and a point light that cast: how many draws the shadow maps
// take, against the same balls as meshes, and the picture, shadows and all, against theirs.
CaseResult runT51(Session* session)
{
    CaseResult result;
    result.id = "T51";
    if (!needRenderer(session, result))
    {
        return result;
    }
    mh::RenderSystem& renderer = session->renderer();
    constexpr float kDt = 1.f / 60.f;
    // MH_BENCH_VIRTUAL_PASSES: 6 is 81 920 triangles a ball, 7 is 327 680.
    int passes = 6;
    if (const char* asked = std::getenv("MH_BENCH_VIRTUAL_PASSES"))
    {
        passes = std::clamp(std::atoi(asked), 4, 9);
    }
    // MH_BENCH_T51_SIDE: how many balls along each side of the grid, 16 by default.
    int side = 16;
    if (const char* asked = std::getenv("MH_BENCH_T51_SIDE"))
    {
        side = std::clamp(std::atoi(asked), 2, 128);
    }

    mh::Scene scene;
    SceneExit guard{&scene, &renderer};
    mh::Material upperMaterial;
    prepareLit(upperMaterial);
    upperMaterial.setAlbedoColor({0.8f, 0.35f, 0.2f});
    mh::Material lowerMaterial;
    prepareLit(lowerMaterial);
    lowerMaterial.setAlbedoColor({0.2f, 0.45f, 0.8f});
    mh::Material groundMaterial;
    prepareLit(groundMaterial);
    groundMaterial.setAlbedoColor({0.6f, 0.6f, 0.6f});
    // makeBox winds its faces inward: the floor is looked at and shadows fall on it, so its
    // faces are turned out.
    auto box = makeBox(0.f);
    {
        std::vector<std::uint32_t> outward(box->indices(), box->indices() + box->indexCount());
        for (std::size_t at = 0; at + 2 < outward.size(); at += 3)
        {
            std::swap(outward[at + 1], outward[at + 2]);
        }
        box->setIndices(std::move(outward));
    }
    const float spacing = 3.5f;
    const float depth = spacing * static_cast<float>(side);
    // The three lights, one on at a time.
    const auto addLight = [&](const char* name, mh::LightType type, const mh::vector3& at, const mh::vector3& turned, float intensity) {
        mh::Node* node = scene.createLightNode(&scene.root(), name);
        for (const auto& object : node->objects())
        {
            if (mh::Light* light = object ? object->asLight() : nullptr)
            {
                light->setType(type);
                light->setCastShadows(true);
                light->setIntensity(intensity);
                light->setRange(60.f);
                light->setInnerCone(40.f);
                light->setOuterCone(55.f);
            }
        }
        node->setPosition(at);
        node->setEulerDegrees(turned);
        node->setActive(false);
        return node;
    };
    mh::Node* sun = addLight("Sun", mh::LightType::Directional, {0.f, 8.f, 2.f}, {-50.f, -40.f, 0.f}, 1.5f);
    mh::Node* spot = addLight("Spot", mh::LightType::Spot, {0.f, 16.f, -14.f}, {-90.f, 0.f, 0.f}, 8.f);
    mh::Node* lamp = addLight("Lamp", mh::LightType::Point, {0.9f, 4.5f, -10.f}, {0.f, 0.f, 0.f}, 8.f);
    mh::Camera* camera = addCamera(scene, {0.f, 9.f, 8.f}, 60.f, depth + 100.f);
    if (!camera)
    {
        result.check(false, "camera", "no camera");
        return result;
    }
    camera->node()->setEulerDegrees({-28.f, 0.f, 0.f});

    const std::unique_ptr<mh::Mesh> ball = makeBumpyBall(passes);
    auto data = std::make_shared<mh::VirtualMeshData>();
    if (!mh::buildVirtualMesh(*ball, {}, *data))
    {
        result.check(false, "cook", "the ball could not be cooked");
        return result;
    }

    // Balls of three sizes, so what each is pushed back from a light by is not one number.
    std::vector<mh::Matrix4> places;
    for (int row = 0; row < side; ++row)
    {
        for (int column = 0; column < side; ++column)
        {
            const float size = 0.8f + 0.2f * static_cast<float>((row + column) % 3);
            places.push_back(
                mh::Matrix4::translation(
                    {spacing * (static_cast<float>(column) - 0.5f * static_cast<float>(side - 1)), 1.35f * size,
                     -2.f - spacing * static_cast<float>(row)}) *
                mh::Matrix4::scale({size, size, size}));
        }
    }
    std::vector<mh::Node*> nodes;
    for (const mh::Matrix4& place : places)
    {
        mh::Node* node = scene.createVirtualGeometryNode(&scene.root(), "ball");
        const mh::MeshInstance placed = mh::meshInstanceFrom(place);
        node->setPosition(placed.position);
        node->setScale(placed.scale);
        for (const auto& object : node->objects())
        {
            if (mh::VirtualGeometry* virtualGeometry = object ? object->asVirtualGeometry() : nullptr)
            {
                virtualGeometry->setData(data);
                virtualGeometry->setMaterials({&upperMaterial, &lowerMaterial});
            }
        }
        nodes.push_back(node);
    }
    const mh::Matrix4 groundWorld =
        mh::Matrix4::translation({0.f, -0.5f, -0.5f * depth}) * mh::Matrix4::scale({depth + 40.f, 1.f, depth + 40.f});
    bool whole = false;
    session->onDraw = [&]() {
        renderer.drawMesh(*box, groundMaterial, groundWorld, 0, box->indexCount());
        if (whole)
        {
            for (const mh::Matrix4& place : places)
            {
                renderer.drawMesh(*ball, upperMaterial, place, ball->subMeshes()[0].indexOffset, ball->subMeshes()[0].indexCount);
                renderer.drawMesh(*ball, lowerMaterial, place, ball->subMeshes()[1].indexOffset, ball->subMeshes()[1].indexCount);
            }
        }
    };
    const auto setWhole = [&](bool on) {
        whole = on;
        for (mh::Node* node : nodes)
        {
            node->setActive(!on);
        }
    };
    const auto shoot = [&](mh::Image& shot, const std::string& name) {
        const bool wanted = renderer.requestPresentedCapture();
        session->frame(scene, kDt, true, nullptr);
        const bool taken = wanted && renderer.takePresentedCapture(shot) && !shot.empty();
        const char* dump = std::getenv("MH_BENCH_DUMP");
        if (dump && taken)
        {
            const std::filesystem::path file = std::filesystem::path(dump) /
                (std::string(session->rendererName()) + "-t51-" + name + "-" + std::to_string(shot.width) + "x" + std::to_string(shot.height) + ".rgba");
            if (std::FILE* out = std::fopen(file.string().c_str(), "wb"))
            {
                std::fwrite(shot.pixels.data(), 1, shot.pixels.size(), out);
                std::fclose(out);
            }
        }
        return taken;
    };

    mh::VirtualGeometryTarget target;
    sun->setActive(true);
    session->frame(scene, kDt, true, nullptr);
    if (!renderer.virtualGeometryTarget(target))
    {
        result.check(true, "virtual", "this backend does not draw virtualized geometry: the meshes are drawn whole");
        return result;
    }
    sun->setActive(false);

    // Under one light: the balls as meshes and as virtual geometry. The most draws a frame's
    // shadow maps took of each (the first frames draw every map; a map that holds what it
    // needs is then left alone), and the two pictures.
    const auto under = [&](mh::Node* light, const char* name, double bar) {
        light->setActive(true);
        std::uint32_t draws[2] = {};
        mh::Image shots[2];
        bool taken[2] = {};
        for (int pass = 0; pass < 2; ++pass)
        {
            setWhole(pass == 0);
            for (int i = 0; i < 8; ++i)
            {
                session->frame(scene, kDt, true, nullptr);
                draws[pass] = std::max(draws[pass], renderer.lastFrameStats().drawsShadow);
            }
            taken[pass] = shoot(shots[pass], std::string(name) + (pass == 0 ? "-whole" : "-virtual"));
        }
        light->setActive(false);
        result.extra[std::string(name) + "ShadowDraws"] = draws[1];
        result.extra[std::string(name) + "WholeShadowDraws"] = draws[0];
        // A light has six maps at most, and a map takes the floor and, of the coarse form,
        // a draw for each of its two parts at each of its two levels of detail: every ball
        // of a part and a level goes in together, whatever it is pushed back by. A mesh that
        // is seen takes more, since each ball that is fading between its levels is a draw.
        result.check(
            draws[1] > 0 && draws[1] <= 6u * (2u * 2u + 1u) && draws[1] <= draws[0],
            std::string(name) + " draws",
            std::to_string(draws[1]) + " draws into the shadow maps for " + std::to_string(places.size()) + " balls, " +
                std::to_string(draws[0]) + " for the same balls as meshes");
        int apart = 0;
        double difference = 0.0;
        const bool comparable = taken[0] && taken[1] && shots[0].width == shots[1].width && shots[0].height == shots[1].height;
        if (comparable)
        {
            for (std::size_t i = 0; i + 3 < shots[0].pixels.size(); i += 4)
            {
                const int sum = std::abs(static_cast<int>(shots[1].pixels[i]) - static_cast<int>(shots[0].pixels[i])) +
                                std::abs(static_cast<int>(shots[1].pixels[i + 1]) - static_cast<int>(shots[0].pixels[i + 1])) +
                                std::abs(static_cast<int>(shots[1].pixels[i + 2]) - static_cast<int>(shots[0].pixels[i + 2]));
                difference += sum;
                apart += sum > 90 ? 1 : 0;
            }
        }
        const int pixels = comparable ? shots[0].width * shots[0].height : 0;
        const double mean = pixels > 0 ? difference / (3.0 * pixels) : 255.0;
        result.extra[std::string(name) + "MeanDifference"] = static_cast<float>(mean);
        result.check(
            comparable && mean < bar, std::string(name) + " picture",
            "mean difference " + num(static_cast<float>(mean)) + " of 255 from the meshes drawn whole, " + std::to_string(apart) +
                " pixels far apart");
    };
    under(sun, "sun", 3.0);
    under(spot, "spot", 3.0);
    under(lamp, "point", 3.0);
    return result;
}

// T52: vertex colours and a material with two sides. A ball painted in stripes at its
// vertices, and four open bowls (the lower part of the same ball) turned to show their
// inside to the camera: one near, one far, one with a highlight and an outline, which a
// mesh has on the side that faces the view alone, and one of a material that cuts squares
// out, whose inside is lit as what faces the view is. Shot as virtual geometry and as meshes;
// then the bowls' material is given one side, which leaves nothing of a bowl seen from
// inside but its rim.
CaseResult runT52(Session* session)
{
    CaseResult result;
    result.id = "T52";
    if (!needRenderer(session, result))
    {
        return result;
    }
    mh::RenderSystem& renderer = session->renderer();
    constexpr float kDt = 1.f / 60.f;
    int passes = 6;
    if (const char* asked = std::getenv("MH_BENCH_VIRTUAL_PASSES"))
    {
        passes = std::clamp(std::atoi(asked), 4, 9);
    }

    mh::Scene scene;
    SceneExit guard{&scene, &renderer};
    // White, so the paint is the colour of the ball.
    mh::Material paintMaterial;
    prepareLit(paintMaterial);
    paintMaterial.setAlbedoColor({1.f, 1.f, 1.f});
    mh::Material bowlMaterial;
    prepareLit(bowlMaterial);
    bowlMaterial.setAlbedoColor({0.85f, 0.15f, 0.8f});
    bowlMaterial.setDoubleSided(true);
    // A texture of squares, every other one with no alpha, for a material that cuts pixels
    // out and has two sides: what faces away of it is lit as if it faced the view.
    mh::Image squares;
    squares.width = 64;
    squares.height = 64;
    squares.pixels.resize(64 * 64 * 4);
    for (int y = 0; y < 64; ++y)
    {
        for (int x = 0; x < 64; ++x)
        {
            const bool solid = ((x / 8) + (y / 8)) % 2 == 0;
            std::uint8_t* pixel = &squares.pixels[static_cast<std::size_t>(y * 64 + x) * 4];
            pixel[0] = pixel[1] = pixel[2] = 255;
            pixel[3] = solid ? 255 : 0;
        }
    }
    const std::unique_ptr<mh::Texture> squaresTexture = renderer.createTexture(squares, mh::GpuSamplerMode::ClampNearest);
    mh::Material cutMaterial;
    prepareLit(cutMaterial);
    cutMaterial.setAlbedoColor({0.9f, 0.8f, 0.1f});
    cutMaterial.setAlbedo(squaresTexture.get());
    cutMaterial.setCutout(true);
    cutMaterial.setDoubleSided(true);
    mh::Material groundMaterial;
    prepareLit(groundMaterial);
    groundMaterial.setAlbedoColor({0.3f, 0.3f, 0.3f});
    auto box = makeBox(0.f);
    addSun(scene, false);
    if (mh::Camera* camera = addCamera(scene, {0.f, 1.4f, 8.f}, 60.f, 200.f))
    {
        camera->node()->setEulerDegrees({-4.f, 0.f, 0.f});
    }

    // The ball, painted by where each vertex is: stripes of red and green across it.
    const std::unique_ptr<mh::Mesh> ball = makeBumpyBall(passes);
    {
        std::vector<mh::Vertex> vertices(ball->vertices(), ball->vertices() + ball->vertexCount());
        for (mh::Vertex& vertex : vertices)
        {
            const float stripe = 0.5f + 0.5f * std::sin(7.f * vertex.position.x + 3.f * vertex.position.y);
            vertex.color = {stripe, 1.f - stripe, 0.1f};
        }
        ball->setVertices(std::move(vertices));
    }
    // The bowl: the ball's triangles under a height, as one part, open at the top.
    auto bowl = std::make_unique<mh::Mesh>();
    {
        std::vector<mh::Vertex> vertices(ball->vertices(), ball->vertices() + ball->vertexCount());
        for (mh::Vertex& vertex : vertices)
        {
            vertex.color = {1.f, 1.f, 1.f};
        }
        std::vector<std::uint32_t> indices;
        for (std::uint32_t i = 0; i + 2 < ball->indexCount(); i += 3)
        {
            const std::uint32_t* corner = ball->indices() + i;
            if (vertices[corner[0]].position.y < 0.15f && vertices[corner[1]].position.y < 0.15f && vertices[corner[2]].position.y < 0.15f)
            {
                indices.insert(indices.end(), corner, corner + 3);
            }
        }
        const std::uint32_t count = static_cast<std::uint32_t>(indices.size());
        bowl->setVertices(std::move(vertices));
        bowl->setIndices(std::move(indices));
        bowl->addSubMesh({"bowl", 0, count});
    }
    auto ballData = std::make_shared<mh::VirtualMeshData>();
    auto bowlData = std::make_shared<mh::VirtualMeshData>();
    if (!mh::buildVirtualMesh(*ball, {}, *ballData) || !mh::buildVirtualMesh(*bowl, {}, *bowlData))
    {
        result.check(false, "cook", "the ball or the bowl could not be cooked");
        return result;
    }

    // Each thing twice: as virtual geometry, and as a mesh for the picture to compare with.
    struct Thing
    {
        mh::VirtualGeometry* virtualObject = nullptr;
        mh::GameObject* meshObject = nullptr;
        mh::Node* virtualNode = nullptr;
        mh::Node* meshNode = nullptr;
    };
    const auto add = [&](mh::Mesh* mesh, const std::shared_ptr<mh::VirtualMeshData>& data, std::vector<mh::Material*> materials,
                         const mh::vector3& place, const mh::vector3& turned, float size) {
        Thing thing;
        thing.virtualNode = scene.createVirtualGeometryNode(&scene.root(), "thing");
        for (const auto& object : thing.virtualNode->objects())
        {
            if (mh::VirtualGeometry* virtualGeometry = object ? object->asVirtualGeometry() : nullptr)
            {
                virtualGeometry->setData(data);
                virtualGeometry->setMaterials(std::vector<const mh::Material*>(materials.begin(), materials.end()));
                thing.virtualObject = virtualGeometry;
            }
        }
        thing.meshNode = scene.createEmptyNode(&scene.root(), "thing mesh");
        auto object = std::make_unique<mh::GameObject>();
        object->setMesh(mesh);
        for (mh::Material* material : materials)
        {
            object->addMaterial(material);
        }
        thing.meshObject = object.get();
        thing.meshNode->attach(std::move(object));
        for (mh::Node* node : {thing.virtualNode, thing.meshNode})
        {
            node->setPosition(place);
            node->setEulerDegrees(turned);
            node->setScale({size, size, size});
        }
        thing.meshNode->setActive(false);
        return thing;
    };
    // A bowl turned a quarter about x opens toward the camera: every triangle of it seen
    // from there is seen from inside.
    std::vector<Thing> things;
    things.push_back(add(ball.get(), ballData, {&paintMaterial, &paintMaterial}, {-4.f, 1.3f, 0.f}, {0.f, 0.f, 0.f}, 1.f));
    things.push_back(add(bowl.get(), bowlData, {&bowlMaterial}, {-0.9f, 1.3f, 3.2f}, {90.f, 0.f, 0.f}, 1.f));
    things.push_back(add(bowl.get(), bowlData, {&bowlMaterial}, {1.5f, 1.6f, -14.f}, {90.f, 0.f, 0.f}, 2.2f));
    things.push_back(add(bowl.get(), bowlData, {&bowlMaterial}, {3.6f, 1.3f, 0.f}, {90.f, 0.f, 0.f}, 1.f));
    // And a bowl of the material that cuts squares out, seen from inside as well.
    things.push_back(add(bowl.get(), bowlData, {&cutMaterial}, {1.2f, 3.5f, -1.f}, {90.f, 0.f, 0.f}, 1.2f));
    for (const Thing& thing : things)
    {
        if (!thing.virtualObject)
        {
            result.check(false, "nodes", "the virtual geometry nodes were not made");
            return result;
        }
    }
    const auto setEffects = [&](bool on) {
        const auto apply = [&](auto* object) {
            object->setHighlight(on ? 1.f : 0.f);
            object->setHighlightColor({0.2f, 1.f, 0.4f});
            object->setOutline(on);
            object->setOutlineColor({1.f, 0.9f, 0.1f});
        };
        apply(things[3].virtualObject);
        apply(things[3].meshObject);
    };
    const mh::Matrix4 groundWorld = mh::Matrix4::translation({0.f, -0.5f, -10.f}) * mh::Matrix4::scale({60.f, 1.f, 80.f});
    session->onDraw = [&]() { renderer.drawMesh(*box, groundMaterial, groundWorld, 0, box->indexCount()); };
    // The bowl cut in squares, the last thing, is shown for its own two pictures only.
    bool cutShown = false;
    const auto setWhole = [&](bool on) {
        for (std::size_t i = 0; i < things.size(); ++i)
        {
            const bool shown = i + 1 < things.size() || cutShown;
            things[i].virtualNode->setActive(shown && !on);
            things[i].meshNode->setActive(shown && on);
        }
    };
    const auto shoot = [&](mh::Image& shot, const char* name) {
        for (int i = 0; i < 6; ++i)
        {
            session->frame(scene, kDt, true, nullptr);
        }
        const bool wanted = renderer.requestPresentedCapture();
        session->frame(scene, kDt, true, nullptr);
        const bool taken = wanted && renderer.takePresentedCapture(shot) && !shot.empty();
        const char* dump = std::getenv("MH_BENCH_DUMP");
        if (dump && taken)
        {
            const std::filesystem::path file = std::filesystem::path(dump) /
                (std::string(session->rendererName()) + "-t52-" + name + "-" + std::to_string(shot.width) + "x" + std::to_string(shot.height) + ".rgba");
            if (std::FILE* out = std::fopen(file.string().c_str(), "wb"))
            {
                std::fwrite(shot.pixels.data(), 1, shot.pixels.size(), out);
                std::fclose(out);
            }
        }
        return taken;
    };

    mh::VirtualGeometryTarget target;
    session->frame(scene, kDt, true, nullptr);
    if (!renderer.virtualGeometryTarget(target))
    {
        result.check(true, "virtual", "this backend does not draw virtualized geometry: the meshes are drawn whole");
        return result;
    }

    // What a picture has of each thing: the bowls' own colour, and the ball's two stripes.
    struct Counted
    {
        int bowl = 0;
        int red = 0;
        int green = 0;
        // The cut bowl's yellow, and of it the pixels that are lit.
        int cut = 0;
        int cutLit = 0;
    };
    const auto count = [](const mh::Image& shot) {
        Counted out;
        for (std::size_t i = 0; i + 3 < shot.pixels.size(); i += 4)
        {
            const int r = shot.pixels[i];
            const int g = shot.pixels[i + 1];
            const int b = shot.pixels[i + 2];
            // Lit or in its own shade: red and blue well over green.
            out.bowl += r > 25 && r * 5 > g * 9 && b * 5 > g * 9 ? 1 : 0;
            out.red += r > g + 50 && r > b + 50 ? 1 : 0;
            out.green += g > r + 50 && g > b + 50 ? 1 : 0;
            const bool yellow = r > 25 && g > 20 && r > b * 3 && g > b * 3 && std::abs(r - g) < r / 2;
            out.cut += yellow ? 1 : 0;
            out.cutLit += yellow && r > 120 ? 1 : 0;
        }
        return out;
    };
    struct Compared
    {
        bool ok = false;
        double mean = 255.0;
        int apart = 0;
    };
    const auto compare = [](const mh::Image& a, const mh::Image& b) {
        Compared out;
        if (a.empty() || b.empty() || a.width != b.width || a.height != b.height)
        {
            return out;
        }
        double difference = 0.0;
        for (std::size_t i = 0; i + 3 < a.pixels.size(); i += 4)
        {
            const int sum = std::abs(static_cast<int>(a.pixels[i]) - static_cast<int>(b.pixels[i])) +
                            std::abs(static_cast<int>(a.pixels[i + 1]) - static_cast<int>(b.pixels[i + 1])) +
                            std::abs(static_cast<int>(a.pixels[i + 2]) - static_cast<int>(b.pixels[i + 2]));
            difference += sum;
            out.apart += sum > 90 ? 1 : 0;
        }
        out.mean = difference / (3.0 * a.width * a.height);
        out.ok = true;
        return out;
    };

    // The meshes, then the virtual geometry: plain, and with the last bowl's two effects.
    mh::Image wholeShot;
    mh::Image wholeEffects;
    mh::Image shot;
    mh::Image effects;
    mh::Image oneSided;
    setWhole(true);
    const bool wholeTaken = shoot(wholeShot, "whole");
    setEffects(true);
    const bool wholeEffectsTaken = shoot(wholeEffects, "whole-effects");
    setEffects(false);
    setWhole(false);
    const bool taken = shoot(shot, "virtual");
    mh::VirtualGeometryStats stats;
    for (int i = 0; i < 200; ++i)
    {
        session->frame(scene, kDt, true, nullptr);
        stats = scene.virtualGeometryStats();
        if (stats.visibleClusters + stats.hardwareClusters > 0)
        {
            break;
        }
    }
    setEffects(true);
    const bool effectsTaken = shoot(effects, "virtual-effects");
    setEffects(false);
    bowlMaterial.setDoubleSided(false);
    const bool oneSidedTaken = shoot(oneSided, "virtual-one-side");
    bowlMaterial.setDoubleSided(true);
    // With the bowl cut in squares: as meshes, and as virtual geometry.
    mh::Image wholeCut;
    mh::Image cut;
    cutShown = true;
    setWhole(true);
    const bool wholeCutTaken = shoot(wholeCut, "whole-cut");
    setWhole(false);
    const bool cutTaken = shoot(cut, "virtual-cut");
    cutShown = false;
    setWhole(false);

    result.extra["visibleClusters"] = stats.visibleClusters;
    result.extra["hardwareClusters"] = stats.hardwareClusters;
    result.check(
        stats.visibleClusters + stats.hardwareClusters > 0, "clusters",
        std::to_string(stats.visibleClusters) + " clusters drawn in compute and " + std::to_string(stats.hardwareClusters) + " by the rasterizer");

    const Counted wholeCount = wholeTaken ? count(wholeShot) : Counted{};
    const Counted virtualCount = taken ? count(shot) : Counted{};
    const Counted oneSidedCount = oneSidedTaken ? count(oneSided) : Counted{};
    const int pixels = taken ? shot.width * shot.height : 0;
    // The stripes are there, in the meshes' picture and in the virtual geometry's alike.
    result.check(
        taken && wholeTaken && wholeCount.red > pixels / 400 && wholeCount.green > pixels / 400 &&
            std::abs(virtualCount.red - wholeCount.red) < wholeCount.red / 10 + 50 &&
            std::abs(virtualCount.green - wholeCount.green) < wholeCount.green / 10 + 50,
        "paint",
        std::to_string(virtualCount.red) + " red and " + std::to_string(virtualCount.green) + " green pixels of the painted ball, " +
            std::to_string(wholeCount.red) + " and " + std::to_string(wholeCount.green) + " as a mesh");
    // The insides of the bowls are, with two sides, and are not with one.
    result.check(
        taken && wholeTaken && wholeCount.bowl > pixels / 50 && std::abs(virtualCount.bowl - wholeCount.bowl) < wholeCount.bowl / 10 + 50,
        "two sides",
        std::to_string(virtualCount.bowl) + " pixels of the bowls seen from inside, " + std::to_string(wholeCount.bowl) + " as meshes");
    // What is left is the rim, whose outer side faces the camera.
    result.check(
        oneSidedTaken && oneSidedCount.bowl < virtualCount.bowl / 8,
        "one side",
        std::to_string(oneSidedCount.bowl) + " pixels of the bowls when their material has one side");
    // The bowl that is cut in squares shows its inside lit: a material that cuts pixels out
    // turns the normal of what faces away to the view. As the mesh's, where this renderer
    // turns a mesh's (Vulkan and OpenGL do; WebGPU's mesh shaders do not, so its mesh's
    // inside is in shade and only the virtual bowl's is asked for).
    {
        const Counted wholeCutCount = wholeCutTaken ? count(wholeCut) : Counted{};
        const Counted cutCount = cutTaken ? count(cut) : Counted{};
        const bool meshTurns = wholeCutCount.cutLit > wholeCutCount.cut / 4;
        const Compared against = compare(cut, wholeCut);
        const bool lit = cutTaken && cutCount.cut > pixels / 400 && cutCount.cutLit > cutCount.cut / 4;
        const bool same = std::abs(cutCount.cut - wholeCutCount.cut) < wholeCutCount.cut / 10 + 50 &&
                          std::abs(cutCount.cutLit - wholeCutCount.cutLit) < wholeCutCount.cutLit / 10 + 50 && against.ok &&
                          against.mean < 1.5;
        result.extra["cutLitPixels"] = cutCount.cutLit;
        result.check(
            lit && wholeCutTaken && (!meshTurns || same),
            "cut, two sides",
            std::to_string(cutCount.cut) + " pixels of the bowl cut in squares, " + std::to_string(cutCount.cutLit) + " of them lit; " +
                std::to_string(wholeCutCount.cut) + " and " + std::to_string(wholeCutCount.cutLit) + " as a mesh" +
                (meshTurns ? ", and the picture " + num(static_cast<float>(against.mean)) + " of 255 from the meshes'"
                           : ": this renderer does not turn a mesh's normal there"));
    }
    const Compared plain = compare(shot, wholeShot);
    result.extra["meanDifference"] = static_cast<float>(plain.mean);
    result.extra["pixelsApart"] = plain.apart;
    result.check(
        plain.ok && plain.mean < 1.5 && plain.apart < (wholeCount.bowl + wholeCount.red + wholeCount.green) / 25 + 50,
        "picture",
        "mean difference " + num(static_cast<float>(plain.mean)) + " of 255 from the meshes, " + std::to_string(plain.apart) + " pixels far apart");
    // The highlight and the outline of the last bowl: there as a mesh's are, on the side that
    // faces the view. (WebGPU draws the two sides of a mesh, its mask among them: the ring
    // goes all round the mesh's bowl there, and round the part of the virtual bowl's rim that
    // faces the camera, so the bar leaves room for a mesh's whole ring.)
    const Compared changed = wholeEffectsTaken && wholeTaken ? compare(wholeEffects, wholeShot) : Compared{};
    const Compared withEffects = effectsTaken && wholeEffectsTaken ? compare(effects, wholeEffects) : Compared{};
    const Compared virtualChanged = effectsTaken && taken ? compare(effects, shot) : Compared{};
    result.extra["effectsMeanDifference"] = static_cast<float>(withEffects.mean);
    result.check(
        changed.ok && withEffects.ok && virtualChanged.ok && changed.apart > 200 && virtualChanged.apart > changed.apart / 2 &&
            withEffects.mean < 1.5 && withEffects.apart < plain.apart + changed.apart + 50,
        "effects",
        "a highlight and an outline on a bowl change " + std::to_string(virtualChanged.apart) + " pixels, " + std::to_string(changed.apart) +
            " as a mesh; with them the picture is " + num(static_cast<float>(withEffects.mean)) + " of 255 from the meshes', " +
            std::to_string(withEffects.apart) + " pixels far apart");
    return result;
}

// T53: the copies of a MeshInstances under the styles whose shaders take something more with
// each draw. Under Toon, a floor and a wall of boxes of a Toon material with no face shade,
// under a lamp, shot as loose meshes and then as the copies of one MeshInstances: the two
// pictures are the same. A renderer that leaves a face shade on for the copies bends their
// normals, and the lamp's pool of light is somewhere else. Then under Watercolor comic, with
// the surface that passes every texture through its filter, tiles with a texture of fine
// noise: the filter is asked for draw by draw, so copies drawn without it keep the noise the
// loose meshes lose.
CaseResult runT53(Session* session)
{
    CaseResult result;
    result.id = "T53";
    if (!needRenderer(session, result))
    {
        return result;
    }
    mh::RenderSystem& renderer = session->renderer();
    constexpr float kDt = 1.f / 60.f;

    mh::Scene scene;
    SceneExit guard{&scene, &renderer};
    scene.setVisualStyle(mh::VisualStyleId::Toon);
    mh::Material material;
    prepareLit(material);
    material.setShader("gbuffer_toon");
    material.setAlbedoColor({0.8f, 0.8f, 0.8f});
    auto box = makeBox(0.f);
    if (mh::Camera* camera = addCamera(scene, {0.f, 6.5f, 6.f}, 60.f, 100.f))
    {
        camera->node()->setEulerDegrees({-50.f, 0.f, 0.f});
    }
    {
        mh::Node* lamp = scene.createLightNode(&scene.root(), "lamp");
        lamp->setPosition({0.f, 1.6f, 0.5f});
        for (const auto& object : lamp->objects())
        {
            if (mh::Light* light = object ? object->asLight() : nullptr)
            {
                light->setType(mh::LightType::Point);
                light->setCastShadows(false);
                light->setRange(9.f);
                light->setIntensity(3.f);
            }
        }
    }

    // Ten columns of five floor tiles and a piece of wall behind each.
    std::vector<mh::MeshInstance> places;
    std::vector<mh::MeshInstance> floorPlaces;
    for (int column = 0; column < 10; ++column)
    {
        const float x = static_cast<float>(column) - 4.5f;
        for (int row = 0; row < 5; ++row)
        {
            mh::MeshInstance tile;
            tile.position = {x, 0.f, static_cast<float>(row) - 2.f};
            tile.scale = {1.f, 0.2f, 1.f};
            places.push_back(tile);
            floorPlaces.push_back(tile);
        }
        mh::MeshInstance wall;
        wall.position = {x, 1.1f, -2.6f};
        wall.scale = {1.f, 2.f, 0.2f};
        places.push_back(wall);
    }
    // The same places as loose meshes, under one node to show and hide them by.
    const auto addLoose = [&scene](const char* name, mh::Mesh* mesh, mh::Material* with, const std::vector<mh::MeshInstance>& where) {
        mh::Node* group = scene.createEmptyNode(&scene.root(), name);
        for (const mh::MeshInstance& place : where)
        {
            mh::Node* node = scene.createEmptyNode(group, "piece");
            node->setPosition(place.position);
            node->setScale(place.scale);
            auto object = std::make_unique<mh::GameObject>();
            object->setMesh(mesh);
            object->addMaterial(with);
            node->attach(std::move(object));
        }
        return group;
    };
    mh::Node* loose = addLoose("loose", box.get(), &material, places);
    auto copies = std::make_unique<mh::MeshInstances>();
    copies->setInstances(places);
    const mh::MeshInstancesPart part{&material, 0, box->indexCount()};

    // For the painted style: a square that faces up with the whole of a texture on it, and
    // a texture of fine noise.
    auto tile = std::make_unique<mh::Mesh>();
    {
        std::vector<mh::Vertex> vertices(4);
        const float corner[4][2] = {{-0.5f, -0.5f}, {0.5f, -0.5f}, {0.5f, 0.5f}, {-0.5f, 0.5f}};
        for (int i = 0; i < 4; ++i)
        {
            mh::Vertex& vertex = vertices[static_cast<std::size_t>(i)];
            vertex.position = {corner[i][0], 0.5f, corner[i][1]};
            vertex.texCoord = {corner[i][0] + 0.5f, corner[i][1] + 0.5f};
            vertex.normal = {0.f, 1.f, 0.f};
            vertex.tangent = {1.f, 0.f, 0.f};
            vertex.bitangentSign = 1.f;
        }
        tile->setVertices(std::move(vertices));
        tile->setIndices({0, 1, 2, 0, 2, 3});
        tile->addSubMesh({"", 0, tile->indexCount()});
    }
    mh::Image noise;
    noise.width = 64;
    noise.height = 64;
    noise.pixels.resize(64 * 64 * 4);
    {
        std::uint32_t state = 2463534242u;
        for (std::size_t i = 0; i < noise.pixels.size(); ++i)
        {
            state = state * 1664525u + 1013904223u;
            noise.pixels[i] = i % 4 == 3 ? 255 : static_cast<std::uint8_t>(state >> 24);
        }
    }
    const std::unique_ptr<mh::Texture> noiseTexture = renderer.createTexture(noise, mh::GpuSamplerMode::ClampNearest);
    mh::Material painted;
    prepareLit(painted);
    painted.setAlbedo(noiseTexture.get());
    painted.setDoubleSided(true);
    mh::Node* looseTiles = addLoose("loose tiles", tile.get(), &painted, floorPlaces);
    looseTiles->setActive(false);
    auto tileCopies = std::make_unique<mh::MeshInstances>();
    tileCopies->setInstances(floorPlaces);
    const mh::MeshInstancesPart tilePart{&painted, 0, tile->indexCount()};

    // The copies drawn this frame, if any.
    mh::MeshInstances* drawnCopies = nullptr;
    const mh::Mesh* drawnMesh = nullptr;
    const mh::MeshInstancesPart* drawnPart = nullptr;
    session->onDraw = [&]() {
        if (drawnCopies && drawnMesh && drawnPart)
        {
            drawnCopies->submit(renderer, *drawnMesh, drawnPart, 1, mh::Matrix4::identity(), 1);
        }
    };
    const auto shoot = [&](mh::Image& shot, const char* name) {
        for (int i = 0; i < 6; ++i)
        {
            session->frame(scene, kDt, true, nullptr);
        }
        const bool wanted = renderer.requestPresentedCapture();
        session->frame(scene, kDt, true, nullptr);
        const bool taken = wanted && renderer.takePresentedCapture(shot) && !shot.empty();
        const char* dump = std::getenv("MH_BENCH_DUMP");
        if (dump && taken)
        {
            const std::filesystem::path file = std::filesystem::path(dump) /
                (std::string(session->rendererName()) + "-t53-" + name + "-" + std::to_string(shot.width) + "x" + std::to_string(shot.height) + ".rgba");
            if (std::FILE* out = std::fopen(file.string().c_str(), "wb"))
            {
                std::fwrite(shot.pixels.data(), 1, shot.pixels.size(), out);
                std::fclose(out);
            }
        }
        return taken;
    };

    // Toon: the boxes loose, then as copies.
    mh::Image looseShot;
    mh::Image copiesShot;
    const bool looseTaken = shoot(looseShot, "loose");
    loose->setActive(false);
    drawnCopies = copies.get();
    drawnMesh = box.get();
    drawnPart = &part;
    const bool copiesTaken = shoot(copiesShot, "copies");
    drawnCopies = nullptr;

    // Watercolor comic: the tiles loose with the texture as it is, loose with the surface's
    // filter, and as copies with it.
    scene.setVisualStyle(mh::VisualStyleId::WatercolorComic);
    scene.lighting().watercolor.surface = mh::WatercolorSurface::None;
    looseTiles->setActive(true);
    mh::Image plainShot;
    mh::Image washedShot;
    mh::Image washedCopiesShot;
    const bool plainTaken = shoot(plainShot, "plain");
    scene.lighting().watercolor.surface = mh::WatercolorSurface::Wash;
    const bool washedTaken = shoot(washedShot, "washed");
    looseTiles->setActive(false);
    drawnCopies = tileCopies.get();
    drawnMesh = tile.get();
    drawnPart = &tilePart;
    const bool washedCopiesTaken = shoot(washedCopiesShot, "washed-copies");
    drawnCopies = nullptr;
    session->onDraw = nullptr;
    const bool instanced = renderer.compute() != nullptr;
    // Before the renderer: the records of the copies live there.
    copies.reset();
    tileCopies.reset();

    result.extra["instanced"] = instanced;
    if (!looseTaken || !copiesTaken || looseShot.width != copiesShot.width || looseShot.height != copiesShot.height)
    {
        result.check(false, "pictures", "the two pictures were not taken");
        return result;
    }
    // The lamp lights the boxes: the picture is not an empty one.
    std::size_t lit = 0;
    double difference = 0.0;
    std::size_t apart = 0;
    for (std::size_t i = 0; i + 3 < looseShot.pixels.size(); i += 4)
    {
        lit += looseShot.pixels[i] > 60 ? 1 : 0;
        const int sum = std::abs(static_cast<int>(looseShot.pixels[i]) - static_cast<int>(copiesShot.pixels[i])) +
                        std::abs(static_cast<int>(looseShot.pixels[i + 1]) - static_cast<int>(copiesShot.pixels[i + 1])) +
                        std::abs(static_cast<int>(looseShot.pixels[i + 2]) - static_cast<int>(copiesShot.pixels[i + 2]));
        difference += sum;
        apart += sum > 24 ? 1 : 0;
    }
    const std::size_t pixels = static_cast<std::size_t>(looseShot.width) * static_cast<std::size_t>(looseShot.height);
    const double mean = difference / (3.0 * static_cast<double>(pixels));
    result.extra["meanDifference"] = static_cast<float>(mean);
    result.extra["pixelsApart"] = static_cast<int>(apart);
    result.check(lit > pixels / 20, "lit", std::to_string(lit) + " of " + std::to_string(pixels) + " pixels lit by the lamp");
    result.check(
        mean < 0.25 && apart < pixels / 200,
        "copies",
        "the copies' picture is " + num(static_cast<float>(mean)) + " of 255 from the loose meshes', " + std::to_string(apart) +
            " pixels apart" + (instanced ? ". Instanced." : ". No compute: copy by copy."));

    // How fine what a picture shows of the floor is: what a pixel differs from the next one
    // by, over the middle of the picture, which the floor fills.
    const auto fineDetail = [](const mh::Image& shot) {
        double sum = 0.0;
        std::size_t count = 0;
        for (int y = shot.height * 37 / 100; y < shot.height * 63 / 100; ++y)
        {
            for (int x = shot.width * 27 / 100; x + 1 < shot.width * 73 / 100; ++x)
            {
                const std::uint8_t* pixel = &shot.pixels[(static_cast<std::size_t>(y) * shot.width + x) * 4];
                sum += std::abs(static_cast<int>(pixel[0]) - static_cast<int>(pixel[4])) +
                       std::abs(static_cast<int>(pixel[1]) - static_cast<int>(pixel[5])) +
                       std::abs(static_cast<int>(pixel[2]) - static_cast<int>(pixel[6]));
                ++count;
            }
        }
        return count > 0 ? sum / (3.0 * static_cast<double>(count)) : 0.0;
    };
    if (!plainTaken || !washedTaken || !washedCopiesTaken)
    {
        result.check(false, "painted pictures", "the pictures under the painted style were not taken");
        return result;
    }
    const double plain = fineDetail(plainShot);
    const double washed = fineDetail(washedShot);
    const double washedCopies = fineDetail(washedCopiesShot);
    result.extra["plainDetail"] = static_cast<float>(plain);
    result.extra["washedDetail"] = static_cast<float>(washed);
    result.extra["washedCopiesDetail"] = static_cast<float>(washedCopies);
    const std::string measured = "a pixel of the floor is " + num(static_cast<float>(washedCopies)) + " of 255 from the next on the copies, " +
                                 num(static_cast<float>(washed)) + " on the loose meshes, and " + num(static_cast<float>(plain)) +
                                 " with the texture as it is";
    if (plain < washed * 2.0)
    {
        // Nothing to tell the copies by where the filter leaves the noise as it was.
        result.check(true, "painted", "the surface's filter does not flatten the noise on this backend, so the copies are not compared: " + measured);
        return result;
    }
    result.check(washedCopies < washed * 1.5 + 0.2, "painted", measured);
    return result;
}

// T54: water that mirrors, keeps its level and runs. A lake before a red wall, shot with
// its mirror off and on: on, the lake shows the wall's red. The same lake under a rain of
// splashes for three seconds: each only throws water down, and the lake as a whole is still
// at its level afterwards. Then a slab of liquid a cell and a half deep laid on a stone in a
// LiquidVolume, with thin layers left as they land and then made to run: left, a layer stays
// on the stone; made to run, most of it leaves by the edges.
CaseResult runT54(Session* session)
{
    CaseResult result;
    result.id = "T54";
    if (!needRenderer(session, result))
    {
        return result;
    }
    mh::RenderSystem& renderer = session->renderer();
    if (!renderer.compute())
    {
        result.check(true, "compute", "this backend does not compute on the GPU: nothing to measure");
        return result;
    }
    constexpr float kDt = 1.f / 60.f;
    auto box = makeBox(0.f);
    const auto addStatic = [](mh::Scene& scene, const char* name, const mh::vector3& at, const mh::vector3& half) {
        mh::Node* node = scene.createEmptyNode(&scene.root(), name);
        node->setPosition(at);
        mh::Collider* collider = scene.addCollider(node);
        collider->setShape(mh::ColliderShape::Box);
        collider->setHalfExtents(half);
    };

    // The mirror.
    {
        mh::Scene scene;
        SceneExit guard{&scene, &renderer};
        scene.setPhysicsEnabled(true);
        mh::Material bedMaterial;
        prepareLit(bedMaterial);
        bedMaterial.setAlbedoColor({0.25f, 0.25f, 0.25f});
        bedMaterial.setDoubleSided(true);
        // Lit by itself, so the wall is as red whatever way the sun is.
        mh::Material wallMaterial;
        prepareLit(wallMaterial);
        wallMaterial.setAlbedoColor({0.9f, 0.05f, 0.05f});
        wallMaterial.setEmissiveColor({1.f, 0.05f, 0.05f});
        wallMaterial.setEmissiveIntensity(4.f);
        wallMaterial.setDoubleSided(true);
        addSun(scene, false);
        mh::Camera* camera = addCamera(scene, {0.f, 2.f, 9.f}, 60.f, 200.f);
        if (camera)
        {
            camera->node()->setEulerDegrees({-10.f, 0.f, 0.f});
        }
        addStatic(scene, "bed", {0.f, -2.f, 0.f}, {30.f, 0.5f, 30.f});
        mh::Node* waterNode = scene.createLiquidSurfaceNode(&scene.root(), "lake");
        mh::LiquidSurface* water = nullptr;
        for (const auto& object : waterNode->objects())
        {
            water = object && object->asLiquidSurface() ? object->asLiquidSurface() : water;
        }
        if (!water)
        {
            result.check(false, "surface", "could not create the node");
            return result;
        }
        water->setExtents(8.f, 8.f);
        water->setCellSize(0.25f);
        water->setColor({0.02f, 0.05f, 0.06f});
        const mh::Matrix4 bedWorld = mh::Matrix4::translation({0.f, -2.f, 0.f}) * mh::Matrix4::scale({60.f, 1.f, 60.f});
        const mh::Matrix4 wallWorld = mh::Matrix4::translation({0.f, 3.f, -9.f}) * mh::Matrix4::scale({16.f, 6.f, 0.5f});
        // Walls as wide in the picture far from the camera, tall enough for their image to
        // cover the same part of the lake, each where a depth is under 0.0001 with its far
        // plane. 98.5 m away, between 91.6 and 97.9 m deep in the view, for planes of 0.1 and
        // 100 m; and 900 m away, over 830 m deep, for a far plane of 1000 m.
        const mh::Matrix4 farWalls[2] = {
            mh::Matrix4::translation({0.f, 16.5f, -89.75f}) * mh::Matrix4::scale({88.f, 33.f, 0.5f}),
            mh::Matrix4::translation({0.f, 160.f, -891.f}) * mh::Matrix4::scale({800.f, 320.f, 5.f})};
        const float farPlanes[2] = {100.f, 1000.f};
        int farWall = -1;
        // A green pane drawn with the transparent draws, square to the view and wide enough
        // to fill it, this far from the camera: 0 for none. Only the depth test hides a
        // transparent draw, so one past the far plane shows what is left out there.
        mh::Image paneWhite;
        paneWhite.width = 1;
        paneWhite.height = 1;
        paneWhite.format = mh::PixelFormat::RGBA8Unorm;
        paneWhite.pixels = {255, 255, 255, 255};
        const std::unique_ptr<mh::Texture> paneTexture = renderer.createTexture(paneWhite, mh::GpuSamplerMode::ClampNearest);
        const float paneColor[4] = {0.f, 1.f, 0.f, 1.f};
        float paneAway = 0.f;
        const mh::Matrix4 viewTurn = mh::quaternion::fromEulerYXZ({-10.f, 0.f, 0.f}).toMatrix();
        const mh::vector3 viewForward{-viewTurn.m[8], -viewTurn.m[9], -viewTurn.m[10]};
        // A roof over the whole lake, put up for the last pictures.
        const mh::Matrix4 roofWorld = mh::Matrix4::translation({0.f, 7.f, 0.f}) * mh::Matrix4::scale({40.f, 0.5f, 40.f});
        bool roofed = false;
        session->onDraw = [&]() {
            renderer.drawMesh(*box, bedMaterial, bedWorld, 0, box->indexCount());
            renderer.drawMesh(*box, wallMaterial, farWall >= 0 ? farWalls[farWall] : wallWorld, 0, box->indexCount());
            if (roofed)
            {
                renderer.drawMesh(*box, bedMaterial, roofWorld, 0, box->indexCount());
            }
            if (paneAway > 0.f && paneTexture)
            {
                const mh::Matrix4 paneWorld = mh::Matrix4::translation(mh::vector3{0.f, 2.f, 9.f} + viewForward * paneAway) * viewTurn *
                                              mh::Matrix4::scale({4.f * paneAway, 4.f * paneAway, 0.01f * paneAway});
                renderer.drawTransparent(*box, paneTexture.get(), paneWorld, 0, box->indexCount(), mh::TransparentBlend::Alpha, paneColor);
            }
        };
        const auto shoot = [&](mh::Image& shot, const char* name) {
            for (int i = 0; i < 30; ++i)
            {
                session->frame(scene, kDt, true, nullptr);
            }
            const bool wanted = renderer.requestPresentedCapture();
            session->frame(scene, kDt, true, nullptr);
            const bool taken = wanted && renderer.takePresentedCapture(shot) && !shot.empty();
            const char* dump = std::getenv("MH_BENCH_DUMP");
            if (dump && taken)
            {
                const std::filesystem::path file = std::filesystem::path(dump) /
                    (std::string(session->rendererName()) + "-t54-" + name + "-" + std::to_string(shot.width) + "x" + std::to_string(shot.height) + ".rgba");
                if (std::FILE* out = std::fopen(file.string().c_str(), "wb"))
                {
                    std::fwrite(shot.pixels.data(), 1, shot.pixels.size(), out);
                    std::fclose(out);
                }
            }
            return taken;
        };
        // How much redder than green or blue the lake is, over the part of the picture where
        // the wall's mirror image falls: the middle, from a little under the far shore down.
        const auto redness = [](const mh::Image& shot) {
            double sum = 0.0;
            std::size_t count = 0;
            for (int y = shot.height * 48 / 100; y < shot.height * 64 / 100; ++y)
            {
                for (int x = shot.width * 35 / 100; x < shot.width * 65 / 100; ++x)
                {
                    const std::uint8_t* pixel = &shot.pixels[(static_cast<std::size_t>(y) * shot.width + x) * 4];
                    sum += static_cast<int>(pixel[0]) - std::max(static_cast<int>(pixel[1]), static_cast<int>(pixel[2]));
                    ++count;
                }
            }
            return count > 0 ? sum / static_cast<double>(count) : 0.0;
        };
        mh::Image plainShot;
        mh::Image mirrorShot;
        const bool plainTaken = shoot(plainShot, "plain");
        water->setReflection(1.f);
        const bool mirrorTaken = shoot(mirrorShot, "mirror");
        // A rain of splashes over the middle of the lake, eight a frame for three seconds,
        // then two seconds for the rings to die: the height far from them is the level's.
        std::uint32_t seed = 12345u;
        const auto random = [&seed]() {
            seed = seed * 1664525u + 1013904223u;
            return static_cast<float>(seed >> 8) / 16777216.f;
        };
        for (int frame = 0; frame < 180; ++frame)
        {
            for (int drop = 0; drop < 8; ++drop)
            {
                water->splash({(random() * 2.f - 1.f) * 3.f, water->level(), (random() * 2.f - 1.f) * 3.f}, 0.25f, 1.5f);
            }
            session->frame(scene, kDt, true, nullptr);
        }
        float lowest = 0.f;
        for (int frame = 0; frame < 120; ++frame)
        {
            session->frame(scene, kDt, true, nullptr);
        }
        float corner = 0.f;
        float side = 0.f;
        const bool levelRead = water->surfaceHeight(6.5f, 6.5f, corner) && water->surfaceHeight(-6.5f, 0.f, side);
        lowest = std::min(corner, side) - water->level();

        // A splash smaller than a cell, four seconds after the rain: the water of the cell
        // it falls in goes down. Read three frames after it is thrown, before its ring
        // comes back, and strong enough to stand clear of what is left of the rain's rings.
        float sunk = 0.f;
        bool smallRead = false;
        {
            std::vector<float> before;
            std::vector<float> after;
            const auto heights = [&](std::vector<float>& out) {
                bool got = false;
                for (int i = 0; i < 30 && !water->requestHeights(); ++i)
                {
                    session->frame(scene, kDt, true, nullptr);
                }
                for (int i = 0; i < 200 && !got; ++i)
                {
                    session->frame(scene, kDt, true, nullptr);
                    got = water->takeHeights(out);
                }
                return got;
            };
            for (int frame = 0; frame < 240; ++frame)
            {
                session->frame(scene, kDt, true, nullptr);
            }
            const bool first = heights(before);
            water->splash({5.1f, water->level(), -5.1f}, 0.05f, 30.f);
            for (int frame = 0; frame < 3; ++frame)
            {
                session->frame(scene, kDt, true, nullptr);
            }
            const bool second = heights(after);
            int gx = 0;
            int gz = 0;
            water->gridSize(gx, gz);
            const int cx = static_cast<int>(std::floor((5.1f + 8.f) / water->gridCell()));
            const int cz = static_cast<int>(std::floor((-5.1f + 8.f) / water->gridCell()));
            const std::size_t cell = static_cast<std::size_t>(cz) * static_cast<std::size_t>(gx > 0 ? gx : 0) + static_cast<std::size_t>(cx);
            smallRead = first && second && before.size() == after.size() && cx < gx && cz < gz && cell < after.size();
            if (smallRead)
            {
                sunk = after[cell] - before[cell];
            }
        }

        // The sky in the mirror: behind a camera whose background is blue, the lake beside
        // the wall's image shows that blue, and without its mirror it does not.
        const auto meanOver = [](const mh::Image& shot, int x0, int x1, int y0, int y1, double& red, double& green, double& blue) {
            red = green = blue = 0.0;
            std::size_t count = 0;
            for (int y = shot.height * y0 / 100; y < shot.height * y1 / 100; ++y)
            {
                for (int x = shot.width * x0 / 100; x < shot.width * x1 / 100; ++x)
                {
                    const std::uint8_t* pixel = &shot.pixels[(static_cast<std::size_t>(y) * shot.width + x) * 4];
                    red += pixel[0];
                    green += pixel[1];
                    blue += pixel[2];
                    ++count;
                }
            }
            if (count > 0)
            {
                red /= static_cast<double>(count);
                green /= static_cast<double>(count);
                blue /= static_cast<double>(count);
            }
        };
        mh::Image skyPlain;
        mh::Image skyMirror;
        bool skyTaken = false;
        if (camera)
        {
            camera->setBackground({0.15f, 0.35f, 1.f});
            water->setReflection(0.f);
            skyTaken = shoot(skyPlain, "sky-plain");
            water->setReflection(1.f);
            skyTaken = shoot(skyMirror, "sky-mirror") && skyTaken;
            camera->setBackground({0.f, 0.f, 0.f});
        }
        // What is far: a wall before the far plane, with the planes a camera starts with
        // and then with a far plane of 1000 m. As a camera starts the wall gets the
        // background; asked to draw to its far plane the camera shows it, and the lake
        // mirrors it.
        mh::Image farOff[2];
        mh::Image farOn[2];
        mh::Image farMirror[2];
        // With the camera drawing to its far plane: a transparent pane just before that
        // plane, and one past it (6 % past the near one, twice as far as the other).
        mh::Image paneBefore[2];
        mh::Image panePast[2];
        const float panePastAway[2] = {106.f, 2000.f};
        bool farTaken = camera != nullptr;
        for (int i = 0; camera && i < 2; ++i)
        {
            farWall = i;
            camera->setPerspective(60.f, 16.f / 9.f, 0.1f, farPlanes[i]);
            water->setReflection(0.f);
            farTaken = shoot(farOff[i], i == 0 ? "far-off" : "farther-off") && farTaken;
            camera->setDrawToFarPlane(true);
            farTaken = shoot(farOn[i], i == 0 ? "far-on" : "farther-on") && farTaken;
            paneAway = 0.99f * farPlanes[i];
            farTaken = shoot(paneBefore[i], i == 0 ? "far-pane-before" : "farther-pane-before") && farTaken;
            paneAway = panePastAway[i];
            farTaken = shoot(panePast[i], i == 0 ? "far-pane-past" : "farther-pane-past") && farTaken;
            paneAway = 0.f;
            water->setReflection(1.f);
            farTaken = shoot(farMirror[i], i == 0 ? "far-mirror" : "farther-mirror") && farTaken;
            camera->setDrawToFarPlane(false);
            camera->setPerspective(60.f, 16.f / 9.f, 0.1f, 200.f);
            farWall = -1;
        }
        // The sun kept off: a liquid of a light colour that hides what is under it, under a
        // sun that casts, in the open, then under a roof, then under the roof with shadows
        // of half strength.
        mh::Image openShot;
        mh::Image roofShot;
        mh::Image halfShot;
        bool shadeTaken = false;
        if (mh::Node* sunNode = scene.root().find("Sun"))
        {
            mh::Light* sun = nullptr;
            for (const auto& object : sunNode->objects())
            {
                sun = object && object->asLight() ? object->asLight() : sun;
            }
            if (sun)
            {
                sunNode->setEulerDegrees({-60.f, 180.f, 0.f});
                sun->setCastShadows(true);
                water->setReflection(0.f);
                water->setColor({0.2f, 0.5f, 0.6f});
                water->setOpacity(20.f);
                shadeTaken = shoot(openShot, "open");
                roofed = true;
                shadeTaken = shoot(roofShot, "roofed") && shadeTaken;
                const float strength = sun->shadowStrength();
                sun->setShadowStrength(0.5f);
                shadeTaken = shoot(halfShot, "roofed-half") && shadeTaken;
                sun->setShadowStrength(strength);
                roofed = false;
                sun->setCastShadows(false);
            }
        }
        session->onDraw = nullptr;
        if (!plainTaken || !mirrorTaken)
        {
            result.check(false, "pictures", "the lake's pictures were not taken");
            return result;
        }
        if (skyTaken)
        {
            double r = 0.0;
            double g = 0.0;
            double b = 0.0;
            // Beside the wall's image, a little under the far shore; and at the near edge of
            // the picture, where what is mirrored is the sky over the top of it.
            meanOver(skyPlain, 15, 25, 55, 61, r, g, b);
            const double plainBlue = b - r;
            meanOver(skyMirror, 15, 25, 55, 61, r, g, b);
            const double mirrorBlue = b - r;
            meanOver(skyMirror, 8, 20, 80, 90, r, g, b);
            const double nearBlue = b - r;
            result.extra["nearSkyBlueness"] = static_cast<float>(nearBlue);
            result.check(
                nearBlue > plainBlue + 8.0,
                "sky overhead",
                "nearer the camera the lake is " + num(static_cast<float>(nearBlue)) + " of 255 bluer than red with its mirror");
            result.extra["skyBlueness"] = static_cast<float>(mirrorBlue);
            result.check(
                mirrorBlue > plainBlue + 15.0,
                "sky",
                "beside the wall's image the lake is " + num(static_cast<float>(mirrorBlue)) + " of 255 bluer than red with its mirror, " +
                    num(static_cast<float>(plainBlue)) + " without");
        }
        else
        {
            result.check(false, "sky", "the pictures under a blue sky were not taken");
        }
        if (shadeTaken)
        {
            double r = 0.0;
            double g = 0.0;
            double b = 0.0;
            meanOver(openShot, 30, 70, 72, 92, r, g, b);
            const double open = (r + g + b) / 3.0;
            meanOver(roofShot, 30, 70, 72, 92, r, g, b);
            const double under = (r + g + b) / 3.0;
            result.extra["openBrightness"] = static_cast<float>(open);
            meanOver(halfShot, 30, 70, 72, 92, r, g, b);
            const double half = (r + g + b) / 3.0;
            result.extra["roofedBrightness"] = static_cast<float>(under);
            result.extra["halfShadeBrightness"] = static_cast<float>(half);
            result.check(
                open > 10.0 && under < open * 0.85,
                "shade",
                "the lake is " + num(static_cast<float>(open)) + " of 255 bright under the sun and " + num(static_cast<float>(under)) +
                    " under a roof");
            result.check(
                half > under + (open - under) * 0.15 && half < open - (open - under) * 0.15,
                "shade strength",
                "under the roof with shadows of half strength the lake is " + num(static_cast<float>(half)) + " of 255 bright");
        }
        else
        {
            result.check(false, "shade", "the pictures under the sun and under a roof were not taken");
        }
        result.extra["smallSplashUnder"] = sunk;
        result.check(
            smallRead && sunk < -0.004f,
            "small splash",
            "a splash a fifth of a cell wide moves the water of the cell it falls in " + num(sunk * 1000.f) + " mm (down is under 0)");
        result.extra["levelAfterSplashes"] = lowest;
        result.check(
            levelRead && std::fabs(lowest) < 0.02f && std::fabs(std::max(corner, side) - water->level()) < 0.02f,
            "level",
            "after 1440 splashes the water far from them stands " + num(lowest * 100.f) + " cm from its level");
        for (int i = 0; farTaken && i < 2; ++i)
        {
            double r = 0.0;
            double g = 0.0;
            double b = 0.0;
            // Where the far wall is in the picture, over the far shore; and the part of the
            // lake its image covers.
            meanOver(farOff[i], 36, 64, 12, 30, r, g, b);
            const double wallOff = (r + g + b) / 3.0;
            meanOver(farOn[i], 36, 64, 12, 30, r, g, b);
            const double wallOn = r - std::max(g, b);
            // How even the wall is from top to bottom: a depth kept too coarsely shows in bands.
            double top[3];
            double low[3];
            meanOver(farOn[i], 36, 64, 12, 16, top[0], top[1], top[2]);
            meanOver(farOn[i], 36, 64, 26, 30, low[0], low[1], low[2]);
            const double uneven = std::fabs(top[0] - low[0]);
            meanOver(farOn[i], 35, 65, 48, 60, r, g, b);
            const double lakeOn = r - std::max(g, b);
            meanOver(farMirror[i], 35, 65, 48, 60, r, g, b);
            const double lakeMirror = r - std::max(g, b);
            const std::string planes = i == 0 ? "a red wall 98 m away, with planes of 0.1 and 100 m," : "a red wall 900 m away, with planes of 0.1 and 1000 m,";
            result.extra[i == 0 ? "farWallOn" : "fartherWallOn"] = static_cast<float>(wallOn);
            result.extra[i == 0 ? "farMirrorRedness" : "fartherMirrorRedness"] = static_cast<float>(lakeMirror);
            result.check(
                wallOff < 3.0 && wallOn > 20.0 && uneven < 4.0,
                i == 0 ? "far plane" : "far plane at 1000 m",
                planes + " is " + num(static_cast<float>(wallOff)) + " of 255 bright as a camera starts (the background is black) and " +
                    num(static_cast<float>(wallOn)) + " redder than green or blue when the camera draws to its far plane, the same within " +
                    num(static_cast<float>(uneven)) + " from its top to its foot");
            // The sky beside the wall, over the horizon: green where the pane is drawn.
            meanOver(paneBefore[i], 5, 20, 5, 25, r, g, b);
            const double paneIn = g - std::max(r, b);
            meanOver(panePast[i], 5, 20, 5, 25, r, g, b);
            const double paneOut = g - std::max(r, b);
            result.extra[i == 0 ? "farPanePast" : "fartherPanePast"] = static_cast<float>(paneOut);
            result.check(
                paneIn > 20.0 && paneOut < 2.0,
                i == 0 ? "transparent past the far plane" : "transparent past the far plane at 1000 m",
                std::string("with the camera drawing to its far plane a green transparent pane ") +
                    (i == 0 ? "99 m away leaves the sky " : "990 m away leaves the sky ") + num(static_cast<float>(paneIn)) +
                    " of 255 greener than red or blue, and one " + (i == 0 ? "106 m away, 6 m past the far plane, " : "2000 m away, 1000 m past the far plane, ") +
                    num(static_cast<float>(paneOut)));
            result.check(
                lakeMirror > lakeOn + 12.0 && lakeMirror > 4.0,
                i == 0 ? "mirror of what is far" : "mirror of what is far at 1000 m",
                "with the camera drawing to its far plane the lake before " + planes + " is " + num(static_cast<float>(lakeMirror)) +
                    " of 255 redder than green or blue with its mirror, " + num(static_cast<float>(lakeOn)) + " without");
        }
        if (!farTaken)
        {
            result.check(false, "far plane", "the pictures of the far walls were not taken");
        }
        const double plain = redness(plainShot);
        const double mirror = redness(mirrorShot);
        result.extra["plainRedness"] = static_cast<float>(plain);
        result.extra["mirrorRedness"] = static_cast<float>(mirror);
        result.check(
            mirror > plain + 12.0 && mirror > 4.0,
            "mirror",
            "the lake before the red wall is " + num(static_cast<float>(mirror)) + " of 255 redder than green or blue with its mirror, " +
                num(static_cast<float>(plain)) + " without");
    }

    // The lamps: a lake at night, a point light over its middle and a slab that stands in the
    // water on one side of it. With the lake's lamps taken together the water is as bright
    // on both sides of the slab; taken one by one, the water behind the slab is in its
    // shadow while the water on the open side is lit. Then the same under a spot.
    {
        mh::Scene scene;
        SceneExit guard{&scene, &renderer};
        scene.setPhysicsEnabled(true);
        scene.lighting().ambient = {0.02f, 0.02f, 0.02f};
        mh::Material slabMaterial;
        prepareLit(slabMaterial);
        slabMaterial.setAlbedoColor({0.25f, 0.25f, 0.25f});
        slabMaterial.setDoubleSided(true);
        mh::Camera* camera = addCamera(scene, {0.f, 6.f, 9.f}, 60.f, 200.f);
        if (camera)
        {
            camera->node()->setEulerDegrees({-35.f, 0.f, 0.f});
            camera->setBackground({0.f, 0.f, 0.f});
        }
        addStatic(scene, "bed", {0.f, -2.f, 0.f}, {30.f, 0.5f, 30.f});
        mh::Node* waterNode = scene.createLiquidSurfaceNode(&scene.root(), "lake");
        mh::LiquidSurface* water = nullptr;
        for (const auto& object : waterNode->objects())
        {
            water = object && object->asLiquidSurface() ? object->asLiquidSurface() : water;
        }
        mh::Node* lampNode = scene.createLightNode(&scene.root(), "lamp");
        mh::Light* lamp = nullptr;
        for (const auto& object : lampNode->objects())
        {
            lamp = object && object->asLight() ? object->asLight() : lamp;
        }
        if (!water || !lamp || !camera)
        {
            result.check(false, "lamp shadow", "could not create the lake, the lamp or the camera");
            return result;
        }
        water->setExtents(8.f, 8.f);
        water->setCellSize(0.25f);
        water->setColor({0.2f, 0.5f, 0.6f});
        water->setOpacity(20.f);
        lampNode->setPosition({0.f, 1.5f, 0.f});
        lamp->setType(mh::LightType::Point);
        lamp->setColor({1.f, 1.f, 1.f});
        lamp->setIntensity(6.f);
        lamp->setRange(7.f);
        lamp->setCastShadows(true);
        const mh::Matrix4 bedWorld = mh::Matrix4::translation({0.f, -2.f, 0.f}) * mh::Matrix4::scale({60.f, 1.f, 60.f});
        const mh::Matrix4 slabWorld = mh::Matrix4::translation({1.5f, 1.5f, 0.f}) * mh::Matrix4::scale({0.2f, 4.f, 4.f});
        session->onDraw = [&]() {
            renderer.drawMesh(*box, slabMaterial, bedWorld, 0, box->indexCount());
            renderer.drawMesh(*box, slabMaterial, slabWorld, 0, box->indexCount());
        };
        const auto shoot = [&](mh::Image& shot, const char* name) {
            for (int i = 0; i < 30; ++i)
            {
                session->frame(scene, kDt, true, nullptr);
            }
            const bool wanted = renderer.requestPresentedCapture();
            session->frame(scene, kDt, true, nullptr);
            const bool taken = wanted && renderer.takePresentedCapture(shot) && !shot.empty();
            const char* dump = std::getenv("MH_BENCH_DUMP");
            if (dump && taken)
            {
                const std::filesystem::path file = std::filesystem::path(dump) /
                    (std::string(session->rendererName()) + "-t54-" + name + "-" + std::to_string(shot.width) + "x" + std::to_string(shot.height) + ".rgba");
                if (std::FILE* out = std::fopen(file.string().c_str(), "wb"))
                {
                    std::fwrite(shot.pixels.data(), 1, shot.pixels.size(), out);
                    std::fclose(out);
                }
            }
            return taken;
        };
        // The mean brightness, 0 to 255, of a rectangle given in hundredths of the picture.
        const auto bright = [](const mh::Image& shot, int x0, int x1, int y0, int y1) {
            double sum = 0.0;
            std::size_t count = 0;
            for (int y = shot.height * y0 / 100; y < shot.height * y1 / 100; ++y)
            {
                for (int x = shot.width * x0 / 100; x < shot.width * x1 / 100; ++x)
                {
                    const std::uint8_t* pixel = &shot.pixels[(static_cast<std::size_t>(y) * shot.width + x) * 4];
                    sum += (static_cast<int>(pixel[0]) + static_cast<int>(pixel[1]) + static_cast<int>(pixel[2])) / 3.0;
                    ++count;
                }
            }
            return count > 0 ? sum / static_cast<double>(count) : 0.0;
        };
        mh::Image together;
        mh::Image each;
        mh::Image eachNoShadow;
        mh::Image spot;
        bool taken = shoot(together, "lamps-together");
        water->setLocalLights(true);
        taken = shoot(each, "lamps-each") && taken;
        lamp->setCastShadows(false);
        taken = shoot(eachNoShadow, "lamps-each-no-shadow") && taken;
        // A spot 4 m over the middle that points straight down, wide enough to light both sides.
        lamp->setCastShadows(true);
        lampNode->setPosition({0.f, 4.f, 0.f});
        lampNode->setEulerDegrees({-90.f, 0.f, 0.f});
        lamp->setType(mh::LightType::Spot);
        lamp->setRange(10.f);
        lamp->setInnerCone(45.f);
        lamp->setOuterCone(55.f);
        taken = shoot(spot, "lamps-spot") && taken;
        session->onDraw = nullptr;
        if (taken)
        {
            // The water 3 m from the lamp on the open side, and 3 m from it behind the slab.
            const double openTogether = bright(together, 33, 39, 45, 51);
            const double behindTogether = bright(together, 61, 67, 45, 51);
            const double openEach = bright(each, 33, 39, 45, 51);
            const double behindEach = bright(each, 61, 67, 45, 51);
            const double openBare = bright(eachNoShadow, 33, 39, 45, 51);
            const double behindBare = bright(eachNoShadow, 61, 67, 45, 51);
            const double openSpot = bright(spot, 33, 39, 45, 51);
            const double behindSpot = bright(spot, 61, 67, 45, 51);
            result.extra["lampOpenTogether"] = static_cast<float>(openTogether);
            result.extra["lampBehindTogether"] = static_cast<float>(behindTogether);
            result.extra["lampOpenEach"] = static_cast<float>(openEach);
            result.extra["lampBehindEach"] = static_cast<float>(behindEach);
            result.extra["lampOpenSpot"] = static_cast<float>(openSpot);
            result.extra["lampBehindSpot"] = static_cast<float>(behindSpot);
            result.check(
                openTogether > 10.0 && std::fabs(openTogether - behindTogether) < 6.0,
                "lamps together",
                "with its lamps taken together the lake is " + num(static_cast<float>(openTogether)) + " of 255 bright on the open side of a slab and " +
                    num(static_cast<float>(behindTogether)) + " behind it");
            result.check(
                openEach > behindEach + 15.0 && std::fabs(openBare - behindBare) < 6.0,
                "lamp shadow",
                "with its lamps taken one by one it is " + num(static_cast<float>(openEach)) + " on the open side and " +
                    num(static_cast<float>(behindEach)) + " behind the slab; " + num(static_cast<float>(openBare)) + " and " +
                    num(static_cast<float>(behindBare)) + " when the lamp casts no shadow");
            result.check(
                openSpot > behindSpot + 15.0,
                "spot shadow",
                "under a spot it is " + num(static_cast<float>(openSpot)) + " on the open side and " + num(static_cast<float>(behindSpot)) +
                    " behind the slab");
        }
        else
        {
            result.check(false, "lamp shadow", "the pictures of the lake under a lamp were not taken");
        }
    }

    // Thin layers.
    {
        mh::Scene scene;
        SceneExit guard{&scene, &renderer};
        scene.setPhysicsEnabled(true);
        addSun(scene, false);
        addCamera(scene, {0.f, 3.f, 6.f}, 60.f, 100.f);
        addStatic(scene, "ground", {0.f, -0.5f, 0.f}, {10.f, 0.5f, 10.f});
        // A stone 1.2 m square whose top is a metre up.
        addStatic(scene, "stone", {0.f, 0.5f, 0.f}, {0.6f, 0.5f, 0.6f});
        mh::Node* liquidNode = scene.createLiquidVolumeNode(&scene.root(), "liquid");
        liquidNode->setPosition({0.f, 1.5f, 0.f});
        mh::LiquidVolume* liquid = nullptr;
        for (const auto& object : liquidNode->objects())
        {
            liquid = object && object->asLiquidVolume() ? object->asLiquidVolume() : liquid;
        }
        if (!liquid)
        {
            result.check(false, "liquid", "could not create the node");
            return result;
        }
        liquid->setExtents({2.f, 1.5f, 2.f});
        liquid->setCellSize(0.1f);
        liquid->setCapacity(30000);
        liquid->setBuoyancy(false);
        // A slab a cell and a half deep on the stone, well inside its edges.
        mh::LiquidFill slab;
        slab.center = {0.f, 1.08f, 0.f};
        slab.halfSize = {0.4f, 0.075f, 0.4f};
        // What is over the stone's top, up to three cells.
        const mh::vector3 overCenter{0.f, 1.15f, 0.f};
        const mh::vector3 overHalf{0.6f, 0.15f, 0.6f};
        const auto settle = [&](float spread, float& kept) {
            liquid->setSpread(spread);
            liquid->clear();
            for (int i = 0; i < 20; ++i)
            {
                session->frame(scene, kDt, true, nullptr);
            }
            liquid->fill(slab);
            // Six seconds: what leaves has left.
            for (int i = 0; i < 360; ++i)
            {
                session->frame(scene, kDt, true, nullptr);
            }
            // And a report from after them.
            for (int i = 0; i < 40; ++i)
            {
                session->frame(scene, kDt, true, nullptr);
            }
            kept = liquid->fillIn(overCenter, overHalf);
            return liquid->reportReady();
        };
        float left = 0.f;
        float ran = 0.f;
        const bool leftRead = settle(0.f, left);
        const bool ranRead = settle(1.f, ran);
        result.extra["keptAsItLands"] = left;
        result.extra["keptWhenItRuns"] = ran;
        result.check(leftRead && ranRead, "report", leftRead && ranRead ? "the reports came back from the GPU" : "a report did not come back");
        result.check(
            left > 0.03f && ran < left * 0.4f,
            "thin layer",
            num(left * 100.f) + " % of the space over the stone holds liquid when a thin layer is left as it lands, " + num(ran * 100.f) +
                " % when it runs");
    }

    // A thin layer beside a deep pool: a tank 11 cells deep, and beside it a shelf a cell
    // under the tank's surface, with the same water over it. The water is level, so made
    // to run the layer on the shelf is not drawn off into the tank or driven away from it.
    {
        mh::Scene scene;
        SceneExit guard{&scene, &renderer};
        scene.setPhysicsEnabled(true);
        addSun(scene, false);
        addCamera(scene, {0.f, 3.f, 6.f}, 60.f, 100.f);
        addStatic(scene, "ground", {0.f, -0.5f, 0.f}, {10.f, 0.5f, 10.f});
        // The shelf: the right half of the box, its top a metre up.
        addStatic(scene, "shelf", {0.9f, 0.5f, 0.f}, {0.9f, 0.5f, 2.f});
        mh::Node* liquidNode = scene.createLiquidVolumeNode(&scene.root(), "tank");
        liquidNode->setPosition({0.f, 1.5f, 0.f});
        mh::LiquidVolume* liquid = nullptr;
        for (const auto& object : liquidNode->objects())
        {
            liquid = object && object->asLiquidVolume() ? object->asLiquidVolume() : liquid;
        }
        if (!liquid)
        {
            result.check(false, "tank", "could not create the node");
            return result;
        }
        liquid->setExtents({1.2f, 1.5f, 0.6f});
        liquid->setCellSize(0.1f);
        liquid->setCapacity(60000);
        liquid->setBuoyancy(false);
        // The tank, from the ground to 1.1 m, and a cell of water over the shelf.
        mh::LiquidFill deep;
        deep.center = {-0.5f, 0.55f, 0.f};
        deep.halfSize = {0.5f, 0.55f, 0.4f};
        mh::LiquidFill layer;
        layer.center = {0.5f, 1.05f, 0.f};
        layer.halfSize = {0.5f, 0.05f, 0.4f};
        // What is over the shelf, away from the tank's edge and the box's sides, up to two cells.
        const mh::vector3 overCenter{0.55f, 1.1f, 0.f};
        const mh::vector3 overHalf{0.3f, 0.1f, 0.3f};
        const auto settle = [&](float spread, float& kept) {
            liquid->setSpread(spread);
            liquid->clear();
            for (int i = 0; i < 20; ++i)
            {
                session->frame(scene, kDt, true, nullptr);
            }
            liquid->fill(deep);
            liquid->fill(layer);
            for (int i = 0; i < 400; ++i)
            {
                session->frame(scene, kDt, true, nullptr);
            }
            kept = liquid->fillIn(overCenter, overHalf);
            return liquid->reportReady();
        };
        float left = 0.f;
        float ran = 0.f;
        const bool leftRead = settle(0.f, left);
        const bool ranRead = settle(1.f, ran);
        result.extra["shelfAsItLands"] = left;
        result.extra["shelfWhenItRuns"] = ran;
        result.check(
            leftRead && ranRead && left > 0.03f && ran > left * 0.4f,
            "thin layer beside a deep pool",
            num(left * 100.f) + " % of the space over a shelf level with a tank's water holds liquid when thin layers are left as they land, " +
                num(ran * 100.f) + " % when they run");
    }
    return result;
}

// T55: the air a lamp lights, and the fog's shade. A spot that points down in the dark, with
// its own shafts off and on: on, the air in its cone is lit and the air beside it is not.
// A box in the cone: under it the air is darker when the spot casts a shadow than when it
// does not. The same with a point light and a slab beside it. Then a fog with the light
// shafts off, half the scene under a roof: with the fog's shadow on, the fog under the roof
// loses the sky's colour (the sky occluder's map) and the sun's glow (the sun's maps), and
// the fog in the open keeps both.
CaseResult runT55(Session* session)
{
    CaseResult result;
    result.id = "T55";
    if (!needRenderer(session, result))
    {
        return result;
    }
    mh::RenderSystem& renderer = session->renderer();
    constexpr float kDt = 1.f / 60.f;
    auto box = makeBox(0.f);
    const auto lightOf = [](mh::Node* node) {
        mh::Light* light = nullptr;
        for (const auto& object : node->objects())
        {
            light = object && object->asLight() ? object->asLight() : light;
        }
        return light;
    };
    // The mean brightness, 0 to 255, of a rectangle given in hundredths of the picture.
    const auto bright = [](const mh::Image& shot, int x0, int x1, int y0, int y1) {
        double sum = 0.0;
        std::size_t count = 0;
        for (int y = shot.height * y0 / 100; y < shot.height * y1 / 100; ++y)
        {
            for (int x = shot.width * x0 / 100; x < shot.width * x1 / 100; ++x)
            {
                const std::uint8_t* pixel = &shot.pixels[(static_cast<std::size_t>(y) * shot.width + x) * 4];
                sum += (static_cast<int>(pixel[0]) + static_cast<int>(pixel[1]) + static_cast<int>(pixel[2])) / 3.0;
                ++count;
            }
        }
        return count > 0 ? sum / static_cast<double>(count) : 0.0;
    };
    const auto shootScene = [&](mh::Scene& scene, mh::Image& shot, const char* name) {
        for (int i = 0; i < 30; ++i)
        {
            session->frame(scene, kDt, true, nullptr);
        }
        const bool wanted = renderer.requestPresentedCapture();
        session->frame(scene, kDt, true, nullptr);
        const bool taken = wanted && renderer.takePresentedCapture(shot) && !shot.empty();
        const char* dump = std::getenv("MH_BENCH_DUMP");
        if (dump && taken)
        {
            const std::filesystem::path file = std::filesystem::path(dump) /
                (std::string(session->rendererName()) + "-t55-" + name + "-" + std::to_string(shot.width) + "x" + std::to_string(shot.height) + ".rgba");
            if (std::FILE* out = std::fopen(file.string().c_str(), "wb"))
            {
                std::fwrite(shot.pixels.data(), 1, shot.pixels.size(), out);
                std::fclose(out);
            }
        }
        return taken;
    };
    mh::Material floorMaterial;
    prepareLit(floorMaterial);
    floorMaterial.setAlbedoColor({0.2f, 0.2f, 0.2f});
    floorMaterial.setDoubleSided(true);
    // A pane drawn with the transparent draws, black and whole: what shows on it is the fog
    // in front of it, which it puts there itself (fog.glsl), and nothing of what is behind.
    mh::Image whitePixel;
    whitePixel.width = 1;
    whitePixel.height = 1;
    whitePixel.format = mh::PixelFormat::RGBA8Unorm;
    whitePixel.pixels = {255, 255, 255, 255};
    const std::unique_ptr<mh::Texture> paneTexture = renderer.createTexture(whitePixel, mh::GpuSamplerMode::ClampNearest);
    const float paneColor[4] = {0.f, 0.f, 0.f, 1.f};
    if (!paneTexture)
    {
        result.check(false, "pane", "could not create the pane's texture");
        return result;
    }

    // The lamps: a camera at 12 m, level with the middle of the picture, a black background,
    // a floor that ends before the horizon so the air is seen against black.
    {
        mh::Scene scene;
        SceneExit guard{&scene, &renderer};
        scene.lighting().ambient = {0.f, 0.f, 0.f};
        scene.lighting().lightShafts.enabled = true;
        scene.lighting().lightShafts.density = 0.06f;
        scene.lighting().lightShafts.intensity = 1.f;
        scene.lighting().lightShafts.distance = 60.f;
        scene.lighting().lightShafts.anisotropy = 0.f;
        mh::Camera* camera = addCamera(scene, {0.f, 3.f, 12.f}, 60.f, 200.f);
        if (camera)
        {
            camera->setBackground({0.f, 0.f, 0.f});
        }
        mh::Node* lampNode = scene.createLightNode(&scene.root(), "lamp");
        mh::Light* lamp = lightOf(lampNode);
        if (!lamp || !camera)
        {
            result.check(false, "lamp", "could not create the light or the camera");
            return result;
        }
        // A spot 6 m up that points straight down.
        lampNode->setPosition({0.f, 6.f, 0.f});
        lampNode->setEulerDegrees({-90.f, 0.f, 0.f});
        lamp->setType(mh::LightType::Spot);
        lamp->setColor({1.f, 1.f, 1.f});
        lamp->setIntensity(6.f);
        lamp->setRange(14.f);
        lamp->setInnerCone(18.f);
        lamp->setOuterCone(24.f);
        lamp->setCastShadows(true);
        const mh::Matrix4 floorWorld = mh::Matrix4::translation({0.f, -0.5f, 0.f}) * mh::Matrix4::scale({24.f, 1.f, 24.f});
        // In the spot's cone, 2 m under it; and beside the point light, a metre from it.
        const mh::Matrix4 underWorld = mh::Matrix4::translation({0.f, 4.f, 0.f}) * mh::Matrix4::scale({1.f, 0.2f, 1.f});
        const mh::Matrix4 besideWorld = mh::Matrix4::translation({1.f, 3.f, 0.f}) * mh::Matrix4::scale({0.1f, 2.f, 2.f});
        // Behind the point light, 2 m past it, across the middle of the view.
        const mh::Matrix4 paneWorld = mh::Matrix4::translation({0.f, 3.f, -2.f}) * mh::Matrix4::scale({8.f, 5.f, 0.1f});
        int blocker = 0;
        bool pane = false;
        session->onDraw = [&]() {
            renderer.drawMesh(*box, floorMaterial, floorWorld, 0, box->indexCount());
            if (blocker == 1)
            {
                renderer.drawMesh(*box, floorMaterial, underWorld, 0, box->indexCount());
            }
            if (blocker == 2)
            {
                renderer.drawMesh(*box, floorMaterial, besideWorld, 0, box->indexCount());
            }
            if (pane)
            {
                renderer.drawTransparent(
                    *box, paneTexture.get(), paneWorld, 0, box->indexCount(), mh::TransparentBlend::Alpha, paneColor);
            }
        };
        mh::Image dark;
        mh::Image beam;
        mh::Image cut;
        mh::Image uncut;
        bool taken = shootScene(scene, dark, "spot-off");
        lamp->setShafts(1.f);
        taken = shootScene(scene, beam, "spot-on") && taken;
        blocker = 1;
        taken = shootScene(scene, cut, "spot-shadow") && taken;
        lamp->setCastShadows(false);
        taken = shootScene(scene, uncut, "spot-no-shadow") && taken;
        if (taken)
        {
            // The cone between the lamp and where the box goes; the air well to one side;
            // the air under the box.
            const double coneOff = bright(dark, 47, 53, 32, 38);
            const double coneOn = bright(beam, 47, 53, 32, 38);
            const double asideOff = bright(dark, 72, 82, 32, 38);
            const double asideOn = bright(beam, 72, 82, 32, 38);
            const double underCut = bright(cut, 49, 51, 47, 54);
            const double underUncut = bright(uncut, 49, 51, 47, 54);
            result.extra["spotConeOff"] = static_cast<float>(coneOff);
            result.extra["spotConeOn"] = static_cast<float>(coneOn);
            result.extra["spotUnderShadow"] = static_cast<float>(underCut);
            result.extra["spotUnderNoShadow"] = static_cast<float>(underUncut);
            result.check(
                coneOn > coneOff + 6.0 && std::fabs(asideOn - asideOff) < 2.0,
                "spot beam",
                "the air in the spot's cone is " + num(static_cast<float>(coneOff)) + " of 255 bright with its shafts at 0 and " +
                    num(static_cast<float>(coneOn)) + " at 1; the air beside the cone " + num(static_cast<float>(asideOff)) + " and " +
                    num(static_cast<float>(asideOn)));
            result.check(
                underUncut > 4.0 && underCut < underUncut * 0.7,
                "spot shadow",
                "under a box in the cone the air is " + num(static_cast<float>(underCut)) + " of 255 bright when the spot casts a shadow and " +
                    num(static_cast<float>(underUncut)) + " when it does not");
        }
        else
        {
            result.check(false, "spot beam", "the pictures of the spot were not taken");
        }

        // The point light, 3 m up, level with the camera.
        blocker = 0;
        lampNode->setPosition({0.f, 3.f, 0.f});
        lamp->setType(mh::LightType::Point);
        lamp->setRange(6.f);
        lamp->setCastShadows(true);
        lamp->setShafts(0.f);
        mh::Image pointDark;
        mh::Image pointGlow;
        mh::Image pointCut;
        mh::Image pointUncut;
        taken = shootScene(scene, pointDark, "point-off");
        lamp->setShafts(1.f);
        taken = shootScene(scene, pointGlow, "point-on") && taken;
        blocker = 2;
        taken = shootScene(scene, pointCut, "point-shadow") && taken;
        lamp->setCastShadows(false);
        taken = shootScene(scene, pointUncut, "point-no-shadow") && taken;
        if (taken)
        {
            // Round the light; out of its reach; and past the slab, on the side away from the light.
            const double nearOff = bright(pointDark, 47, 53, 44, 52);
            const double nearOn = bright(pointGlow, 47, 53, 44, 52);
            const double farOn = bright(pointGlow, 88, 96, 20, 30);
            const double farOff = bright(pointDark, 88, 96, 20, 30);
            const double pastCut = bright(pointCut, 57, 60, 46, 54);
            const double pastUncut = bright(pointUncut, 57, 60, 46, 54);
            result.extra["pointNearOff"] = static_cast<float>(nearOff);
            result.extra["pointNearOn"] = static_cast<float>(nearOn);
            result.extra["pointPastShadow"] = static_cast<float>(pastCut);
            result.extra["pointPastNoShadow"] = static_cast<float>(pastUncut);
            result.check(
                nearOn > nearOff + 6.0 && std::fabs(farOn - farOff) < 2.0,
                "point glow",
                "the air round the point light is " + num(static_cast<float>(nearOff)) + " of 255 bright with its shafts at 0 and " +
                    num(static_cast<float>(nearOn)) + " at 1; the air out of its reach " + num(static_cast<float>(farOff)) + " and " +
                    num(static_cast<float>(farOn)));
            result.check(
                pastUncut > 4.0 && pastCut < pastUncut * 0.7,
                "point shadow",
                "past a slab beside the light the air is " + num(static_cast<float>(pastCut)) + " of 255 bright when the light casts a shadow and " +
                    num(static_cast<float>(pastUncut)) + " when it does not");
        }
        else
        {
            result.check(false, "point glow", "the pictures of the point light were not taken");
        }

        // The fog lit by the same point light, with the light shafts off and the light's own
        // shafts at 0: a fog of no colour of its own, so all it shows is the lamp's light.
        blocker = 0;
        scene.lighting().lightShafts.enabled = false;
        lamp->setShafts(0.f);
        lamp->setCastShadows(true);
        mh::FogSettings& mist = scene.lighting().fog;
        mist.enabled = true;
        mist.mode = mh::FogMode::Height;
        mist.density = 0.05f;
        mist.heightFalloff = 0.f;
        mist.maxOpacity = 1.f;
        mist.skyColor = false;
        mist.color = {0.f, 0.f, 0.f};
        mist.sunGlow = 0.f;
        mist.shadow = 0.f;
        mist.lightGlow = 0.f;
        mh::Image fogDark;
        mh::Image fogLit;
        mh::Image fogCut;
        mh::Image fogUncut;
        mh::Image paneDark;
        mh::Image paneLit;
        taken = shootScene(scene, fogDark, "fog-lamp-off");
        mist.lightGlow = 1.f;
        taken = shootScene(scene, fogLit, "fog-lamp-on") && taken;
        blocker = 2;
        taken = shootScene(scene, fogCut, "fog-lamp-shadow") && taken;
        lamp->setCastShadows(false);
        taken = shootScene(scene, fogUncut, "fog-lamp-no-shadow") && taken;
        // And over the pane behind the lamp: the fog in front of it is the pane's own to draw.
        blocker = 0;
        pane = true;
        lamp->setCastShadows(true);
        taken = shootScene(scene, paneLit, "fog-lamp-pane") && taken;
        mist.lightGlow = 0.f;
        taken = shootScene(scene, paneDark, "fog-lamp-pane-off") && taken;
        pane = false;
        // And with a fog that leaves the background clear of its own colour (Exponential):
        // the lamp is seen against the background, and its light in the fog is there all
        // the same.
        mh::Image clearDark;
        mh::Image clearLit;
        mist.mode = mh::FogMode::Exponential;
        taken = shootScene(scene, clearDark, "fog-lamp-clear-off") && taken;
        mist.lightGlow = 1.f;
        taken = shootScene(scene, clearLit, "fog-lamp-clear-on") && taken;
        mist.lightGlow = 0.f;
        mist.mode = mh::FogMode::Height;
        if (taken)
        {
            const double clearOff = bright(clearDark, 47, 53, 44, 52);
            const double clearOn = bright(clearLit, 47, 53, 44, 52);
            result.extra["fogLampClearOff"] = static_cast<float>(clearOff);
            result.extra["fogLampClearOn"] = static_cast<float>(clearOn);
            result.check(
                clearOn > clearOff + 6.0,
                "fog lamp glow before a clear background",
                "with an Exponential fog, which leaves the background clear, the fog round the point light seen against the background is " +
                    num(static_cast<float>(clearOff)) + " of 255 bright with lightGlow at 0 and " + num(static_cast<float>(clearOn)) + " at 1");
            const double nearOff = bright(fogDark, 47, 53, 44, 52);
            const double nearOn = bright(fogLit, 47, 53, 44, 52);
            const double farOff = bright(fogDark, 88, 96, 20, 30);
            const double farOn = bright(fogLit, 88, 96, 20, 30);
            const double pastCut = bright(fogCut, 57, 60, 46, 54);
            const double pastUncut = bright(fogUncut, 57, 60, 46, 54);
            const double paneOff = bright(paneDark, 47, 53, 44, 52);
            const double paneOn = bright(paneLit, 47, 53, 44, 52);
            result.extra["fogLampOff"] = static_cast<float>(nearOff);
            result.extra["fogLampOn"] = static_cast<float>(nearOn);
            result.extra["fogLampPastShadow"] = static_cast<float>(pastCut);
            result.extra["fogLampPastNoShadow"] = static_cast<float>(pastUncut);
            result.extra["fogLampPaneOff"] = static_cast<float>(paneOff);
            result.extra["fogLampPaneOn"] = static_cast<float>(paneOn);
            result.check(
                nearOn > nearOff + 6.0 && std::fabs(farOn - farOff) < 2.0,
                "fog lamp glow",
                "the fog round the point light is " + num(static_cast<float>(nearOff)) + " of 255 bright with the fog's lightGlow at 0 and " +
                    num(static_cast<float>(nearOn)) + " at 1; the fog out of the light's reach " + num(static_cast<float>(farOff)) + " and " +
                    num(static_cast<float>(farOn)));
            result.check(
                pastUncut > 4.0 && pastCut < pastUncut * 0.7,
                "fog lamp shadow",
                "past a slab beside the light the fog is " + num(static_cast<float>(pastCut)) + " of 255 bright when the light casts a shadow and " +
                    num(static_cast<float>(pastUncut)) + " when it does not");
            result.check(
                paneOn > paneOff + 6.0,
                "fog lamp over a pane",
                "over a black pane drawn with the transparent draws behind the light, the fog in front of it is " +
                    num(static_cast<float>(paneOff)) + " of 255 bright with lightGlow at 0 and " + num(static_cast<float>(paneOn)) + " at 1");
        }
        else
        {
            result.check(false, "fog lamp glow", "the pictures of the fog round the lamp were not taken");
        }
        session->onDraw = nullptr;
    }

    // The fog's shade, with the light shafts off: a roof over the left half of the view, a
    // wall 42 m ahead, a sun nearly overhead and a little ahead.
    {
        mh::Scene scene;
        SceneExit guard{&scene, &renderer};
        scene.lighting().sky.enabled = true;
        addSun(scene, true);
        if (mh::Node* sunNode = scene.root().find("Sun"))
        {
            sunNode->setEulerDegrees({-73.f, 180.f, 0.f});
        }
        mh::Camera* camera = addCamera(scene, {0.f, 2.f, 12.f}, 60.f, 300.f);
        if (!camera)
        {
            result.check(false, "fog shade", "could not create the camera");
            return result;
        }
        const mh::Matrix4 floorWorld = mh::Matrix4::translation({0.f, -0.5f, -10.f}) * mh::Matrix4::scale({80.f, 1.f, 80.f});
        const mh::Matrix4 wallWorld = mh::Matrix4::translation({0.f, 8.f, -30.5f}) * mh::Matrix4::scale({80.f, 16.f, 1.f});
        const mh::Matrix4 roofWorld = mh::Matrix4::translation({-20.f, 5.f, -10.f}) * mh::Matrix4::scale({40.f, 0.4f, 60.f});
        // Panes 12 m from the camera, at the sides of the view: two under the roof, one over
        // the other, the lower one asked to be drawn at half size as large soft draws are;
        // and one in the open. Clear of the stretches of wall the checks above them read,
        // and off the middle row of the picture, so one read upside down would show.
        const mh::Matrix4 paneUnderWorld = mh::Matrix4::translation({-9.5f, 2.9f, 0.f}) * mh::Matrix4::scale({3.f, 1.6f, 0.1f});
        const mh::Matrix4 paneHalfWorld = mh::Matrix4::translation({-9.5f, 0.9f, 0.f}) * mh::Matrix4::scale({3.f, 1.4f, 0.1f});
        const mh::Matrix4 paneOpenWorld = mh::Matrix4::translation({9.5f, 2.9f, 0.f}) * mh::Matrix4::scale({3.f, 1.6f, 0.1f});
        session->onDraw = [&]() {
            renderer.drawMesh(*box, floorMaterial, floorWorld, 0, box->indexCount());
            renderer.drawMesh(*box, floorMaterial, wallWorld, 0, box->indexCount());
            renderer.drawMesh(*box, floorMaterial, roofWorld, 0, box->indexCount());
            renderer.drawTransparent(
                *box, paneTexture.get(), paneUnderWorld, 0, box->indexCount(), mh::TransparentBlend::Alpha, paneColor);
            renderer.drawTransparent(
                *box, paneTexture.get(), paneHalfWorld, 0, box->indexCount(), mh::TransparentBlend::Alpha, paneColor, nullptr, nullptr, 0, true);
            renderer.drawTransparent(
                *box, paneTexture.get(), paneOpenWorld, 0, box->indexCount(), mh::TransparentBlend::Alpha, paneColor);
        };
        mh::FogSettings& fog = scene.lighting().fog;
        fog.enabled = true;
        fog.mode = mh::FogMode::Height;
        fog.density = 0.04f;
        fog.heightFalloff = 0.f;
        fog.maxOpacity = 1.f;
        // The sky's colour alone.
        fog.skyColor = true;
        fog.color = {1.f, 1.f, 1.f};
        fog.sunGlow = 0.f;
        fog.shadow = 0.f;
        mh::Image skyPlain;
        mh::Image skyShaded;
        mh::Image glowPlain;
        mh::Image glowShaded;
        bool taken = shootScene(scene, skyPlain, "fog-sky");
        fog.shadow = 1.f;
        taken = shootScene(scene, skyShaded, "fog-sky-shadow") && taken;
        // The sun's glow alone, wide enough to show level with the camera.
        fog.skyColor = false;
        fog.color = {0.f, 0.f, 0.f};
        fog.sunGlow = 4.f;
        fog.sunGlowFocus = 1.f;
        fog.shadow = 0.f;
        taken = shootScene(scene, glowPlain, "fog-glow") && taken;
        fog.shadow = 1.f;
        taken = shootScene(scene, glowShaded, "fog-glow-shadow") && taken;
        session->onDraw = nullptr;
        if (taken)
        {
            // The wall through the air under the roof, and through the open air.
            const double skyUnder = bright(skyPlain, 30, 42, 46, 52);
            const double skyUnderShaded = bright(skyShaded, 30, 42, 46, 52);
            const double skyOpen = bright(skyPlain, 58, 70, 46, 52);
            const double skyOpenShaded = bright(skyShaded, 58, 70, 46, 52);
            const double glowUnder = bright(glowPlain, 30, 42, 46, 52);
            const double glowUnderShaded = bright(glowShaded, 30, 42, 46, 52);
            const double glowOpen = bright(glowPlain, 58, 70, 46, 52);
            const double glowOpenShaded = bright(glowShaded, 58, 70, 46, 52);
            result.extra["fogSkyUnder"] = static_cast<float>(skyUnder);
            result.extra["fogSkyUnderShaded"] = static_cast<float>(skyUnderShaded);
            result.extra["fogGlowUnder"] = static_cast<float>(glowUnder);
            result.extra["fogGlowUnderShaded"] = static_cast<float>(glowUnderShaded);
            result.check(
                skyUnderShaded < skyUnder - 8.0 && std::fabs(skyOpenShaded - skyOpen) < 3.0,
                "fog sky shade",
                "under the roof the fog of the sky's colour is " + num(static_cast<float>(skyUnder)) + " of 255 bright, and " +
                    num(static_cast<float>(skyUnderShaded)) + " with its shadow; in the open " + num(static_cast<float>(skyOpen)) + " and " +
                    num(static_cast<float>(skyOpenShaded)));
            result.check(
                glowUnderShaded < glowUnder - 8.0 && std::fabs(glowOpenShaded - glowOpen) < 3.0,
                "fog glow shade",
                "under the roof the fog's sun glow is " + num(static_cast<float>(glowUnder)) + " of 255 bright, and " +
                    num(static_cast<float>(glowUnderShaded)) + " with its shadow; in the open " + num(static_cast<float>(glowOpen)) + " and " +
                    num(static_cast<float>(glowOpenShaded)));
            // The fog in front of the panes, which is theirs to draw: it takes the shade too.
            // The upper pane under the roof is over the middle row of the picture and the
            // lower one under it.
            const double paneUnder = bright(skyPlain, 8, 15, 38, 46);
            const double paneUnderShaded = bright(skyShaded, 8, 15, 38, 46);
            const double paneOpen = bright(skyPlain, 85, 92, 38, 46);
            const double paneOpenShaded = bright(skyShaded, 85, 92, 38, 46);
            const double paneGlowUnder = bright(glowPlain, 8, 15, 38, 46);
            const double paneGlowUnderShaded = bright(glowShaded, 8, 15, 38, 46);
            const double paneHalf = bright(skyPlain, 8, 15, 55, 61);
            const double paneHalfShaded = bright(skyShaded, 8, 15, 55, 61);
            const double paneGlowHalf = bright(glowPlain, 8, 15, 55, 61);
            const double paneGlowHalfShaded = bright(glowShaded, 8, 15, 55, 61);
            result.extra["fogPaneUnder"] = static_cast<float>(paneUnder);
            result.extra["fogPaneUnderShaded"] = static_cast<float>(paneUnderShaded);
            result.extra["fogPaneOpen"] = static_cast<float>(paneOpen);
            result.extra["fogPaneOpenShaded"] = static_cast<float>(paneOpenShaded);
            result.extra["fogPaneHalf"] = static_cast<float>(paneHalf);
            result.extra["fogPaneHalfShaded"] = static_cast<float>(paneHalfShaded);
            result.check(
                paneUnder > 12.0 && paneUnderShaded < paneUnder * 0.2 && std::fabs(paneOpenShaded - paneOpen) < 3.0 &&
                    paneGlowUnderShaded < paneGlowUnder * 0.2,
                "fog shade over a pane",
                "over a black pane drawn with the transparent draws under the roof, the fog of the sky's colour is " +
                    num(static_cast<float>(paneUnder)) + " of 255 bright, and " + num(static_cast<float>(paneUnderShaded)) +
                    " with its shadow; over one in the open " + num(static_cast<float>(paneOpen)) + " and " +
                    num(static_cast<float>(paneOpenShaded)) + "; the sun's glow over the first " +
                    num(static_cast<float>(paneGlowUnder)) + " and " + num(static_cast<float>(paneGlowUnderShaded)));
            result.check(
                paneHalf > 12.0 && paneHalfShaded < paneHalf * 0.2 && paneGlowHalfShaded < paneGlowHalf * 0.2,
                "fog shade over a half-size pane",
                "over a pane under the roof asked to be drawn at half size, the fog of the sky's colour is " +
                    num(static_cast<float>(paneHalf)) + " of 255 bright, and " + num(static_cast<float>(paneHalfShaded)) +
                    " with its shadow; the sun's glow " + num(static_cast<float>(paneGlowHalf)) + " and " +
                    num(static_cast<float>(paneGlowHalfShaded)));
        }
        else
        {
            result.check(false, "fog sky shade", "the pictures of the fog were not taken");
        }
    }

    // The fog's shade over a liquid, which draws its own haze: a lake under the same roof
    // and out from under it, of a colour that hides its bed.
    if (renderer.compute())
    {
        mh::Scene scene;
        SceneExit guard{&scene, &renderer};
        scene.setPhysicsEnabled(true);
        scene.lighting().sky.enabled = true;
        addSun(scene, true);
        if (mh::Node* sunNode = scene.root().find("Sun"))
        {
            sunNode->setEulerDegrees({-73.f, 180.f, 0.f});
        }
        mh::Camera* camera = addCamera(scene, {0.f, 3.f, 14.f}, 60.f, 300.f);
        if (camera)
        {
            camera->node()->setEulerDegrees({-12.f, 0.f, 0.f});
        }
        {
            mh::Node* bed = scene.createEmptyNode(&scene.root(), "bed");
            bed->setPosition({0.f, -2.f, 0.f});
            mh::Collider* collider = scene.addCollider(bed);
            collider->setShape(mh::ColliderShape::Box);
            collider->setHalfExtents({30.f, 0.5f, 30.f});
        }
        mh::Node* waterNode = scene.createLiquidSurfaceNode(&scene.root(), "lake");
        mh::LiquidSurface* water = nullptr;
        if (waterNode)
        {
            for (const auto& object : waterNode->objects())
            {
                water = object && object->asLiquidSurface() ? object->asLiquidSurface() : water;
            }
        }
        if (!water || !camera)
        {
            result.check(false, "fog shade over a lake", "could not create the lake or the camera");
            return result;
        }
        water->setExtents(12.f, 8.f);
        water->setCellSize(0.25f);
        water->setReflection(0.f);
        water->setColor({0.2f, 0.5f, 0.6f});
        water->setOpacity(20.f);
        const mh::Matrix4 bedWorld = mh::Matrix4::translation({0.f, -2.f, 0.f}) * mh::Matrix4::scale({60.f, 1.f, 60.f});
        const mh::Matrix4 roofWorld = mh::Matrix4::translation({-20.f, 6.f, 0.f}) * mh::Matrix4::scale({40.f, 0.4f, 60.f});
        session->onDraw = [&]() {
            renderer.drawMesh(*box, floorMaterial, bedWorld, 0, box->indexCount());
            renderer.drawMesh(*box, floorMaterial, roofWorld, 0, box->indexCount());
        };
        mh::FogSettings& fog = scene.lighting().fog;
        fog.enabled = true;
        fog.mode = mh::FogMode::Height;
        fog.density = 0.05f;
        fog.heightFalloff = 0.f;
        fog.maxOpacity = 1.f;
        fog.skyColor = true;
        fog.color = {1.f, 1.f, 1.f};
        fog.sunGlow = 0.f;
        fog.shadow = 0.f;
        mh::Image lakePlain;
        mh::Image lakeShaded;
        // The lake fills first.
        for (int i = 0; i < 60; ++i)
        {
            session->frame(scene, kDt, true, nullptr);
        }
        bool taken = shootScene(scene, lakePlain, "fog-lake");
        fog.shadow = 1.f;
        taken = shootScene(scene, lakeShaded, "fog-lake-shadow") && taken;
        session->onDraw = nullptr;
        if (taken)
        {
            // The lake's far half, under the roof and in the open.
            const double under = bright(lakePlain, 30, 42, 60, 66);
            const double underShaded = bright(lakeShaded, 30, 42, 60, 66);
            const double open = bright(lakePlain, 58, 70, 60, 66);
            const double openShaded = bright(lakeShaded, 58, 70, 60, 66);
            result.extra["fogLakeUnder"] = static_cast<float>(under);
            result.extra["fogLakeUnderShaded"] = static_cast<float>(underShaded);
            result.extra["fogLakeOpen"] = static_cast<float>(open);
            result.extra["fogLakeOpenShaded"] = static_cast<float>(openShaded);
            result.check(
                underShaded < under - 8.0 && std::fabs(openShaded - open) < 3.0,
                "fog shade over a lake",
                "under the roof the lake is " + num(static_cast<float>(under)) + " of 255 bright through the fog of the sky's colour, and " +
                    num(static_cast<float>(underShaded)) + " with the fog's shadow; in the open " + num(static_cast<float>(open)) + " and " +
                    num(static_cast<float>(openShaded)));
        }
        else
        {
            result.check(false, "fog shade over a lake", "the pictures of the lake were not taken");
        }
    }
    return result;
}

// T56: virtualized geometry behind a mesh. Sixteen balls behind a wall that is a mesh drawn
// the usual way. With the scene's other meshes left out of the occlusion, as it starts, their
// clusters are drawn behind the wall; with them in it (Scene::setVirtualGeometryMeshOcclusion)
// they are left out, the picture is the same, and the balls are whole in the first frame the
// camera steps aside and in the first frame the wall is gone.
CaseResult runT56(Session* session)
{
    CaseResult result;
    result.id = "T56";
    if (!needRenderer(session, result))
    {
        return result;
    }
    mh::RenderSystem& renderer = session->renderer();
    constexpr float kDt = 1.f / 60.f;
    int passes = 7;
    if (const char* asked = std::getenv("MH_BENCH_VIRTUAL_PASSES"))
    {
        passes = std::clamp(std::atoi(asked), 4, 9);
    }

    mh::Scene scene;
    SceneExit guard{&scene, &renderer};
    mh::Material upperMaterial;
    prepareLit(upperMaterial);
    upperMaterial.setAlbedoColor({0.8f, 0.35f, 0.2f});
    mh::Material lowerMaterial;
    prepareLit(lowerMaterial);
    lowerMaterial.setAlbedoColor({0.2f, 0.45f, 0.8f});
    mh::Material groundMaterial;
    prepareLit(groundMaterial);
    groundMaterial.setAlbedoColor({0.35f, 0.35f, 0.35f});
    auto box = makeBox(0.f);
    addSun(scene, false);
    const mh::vector3 behind{0.f, 2.f, 14.f};
    const mh::vector3 aside{12.f, 2.f, 14.f};
    mh::Camera* camera = addCamera(scene, behind, 60.f, 300.f);
    if (!camera)
    {
        result.check(false, "camera", "no camera");
        return result;
    }
    const std::unique_ptr<mh::Mesh> ball = makeBumpyBall(passes);
    auto data = std::make_shared<mh::VirtualMeshData>();
    if (!mh::buildVirtualMesh(*ball, {}, *data))
    {
        result.check(false, "cook", "the ball could not be cooked");
        return result;
    }
    // Two rows of eight balls, and a wall between them and where the camera starts.
    std::vector<mh::Matrix4> places;
    for (int row = 0; row < 2; ++row)
    {
        for (int column = 0; column < 4; ++column)
        {
            for (int floor = 0; floor < 2; ++floor)
            {
                places.push_back(mh::Matrix4::translation(
                    {-2.4f + 1.6f * static_cast<float>(column), 1.2f + 1.6f * static_cast<float>(floor), -10.f - 4.f * static_cast<float>(row)}) *
                                 mh::Matrix4::scale({0.7f, 0.7f, 0.7f}));
            }
        }
    }
    std::vector<mh::Node*> nodes;
    for (const mh::Matrix4& place : places)
    {
        mh::Node* node = scene.createVirtualGeometryNode(&scene.root(), "ball");
        const mh::MeshInstance placed = mh::meshInstanceFrom(place);
        node->setPosition(placed.position);
        node->setScale(placed.scale);
        for (const auto& object : node->objects())
        {
            if (mh::VirtualGeometry* virtualGeometry = object ? object->asVirtualGeometry() : nullptr)
            {
                virtualGeometry->setData(data);
                virtualGeometry->setMaterials({&upperMaterial, &lowerMaterial});
            }
        }
        nodes.push_back(node);
    }
    const mh::Matrix4 groundWorld = mh::Matrix4::translation({0.f, -2.f, -10.f}) * mh::Matrix4::scale({80.f, 1.f, 80.f});
    const mh::Matrix4 wallWorld = mh::Matrix4::translation({0.f, 3.f, 0.f}) * mh::Matrix4::scale({9.f, 9.f, 0.5f});
    bool whole = false;
    bool wall = true;
    session->onDraw = [&]() {
        renderer.drawMesh(*box, groundMaterial, groundWorld, 0, box->indexCount());
        if (wall)
        {
            renderer.drawMesh(*box, groundMaterial, wallWorld, 0, box->indexCount());
        }
        if (whole)
        {
            for (const mh::Matrix4& place : places)
            {
                renderer.drawMesh(*ball, upperMaterial, place, ball->subMeshes()[0].indexOffset, ball->subMeshes()[0].indexCount);
                renderer.drawMesh(*ball, lowerMaterial, place, ball->subMeshes()[1].indexOffset, ball->subMeshes()[1].indexCount);
            }
        }
    };
    const auto setWhole = [&](bool on) {
        whole = on;
        for (mh::Node* node : nodes)
        {
            node->setActive(!on);
        }
    };
    const auto settle = [&](int frames) {
        for (int i = 0; i < frames; ++i)
        {
            session->frame(scene, kDt, true, nullptr);
        }
    };
    const auto shoot = [&](mh::Image& shot, const char* name) {
        const bool wanted = renderer.requestPresentedCapture();
        session->frame(scene, kDt, true, nullptr);
        const bool taken = wanted && renderer.takePresentedCapture(shot) && !shot.empty();
        const char* dump = std::getenv("MH_BENCH_DUMP");
        if (dump && taken)
        {
            const std::filesystem::path file = std::filesystem::path(dump) /
                (std::string(session->rendererName()) + "-t56-" + name + "-" + std::to_string(shot.width) + "x" + std::to_string(shot.height) + ".rgba");
            if (std::FILE* out = std::fopen(file.string().c_str(), "wb"))
            {
                std::fwrite(shot.pixels.data(), 1, shot.pixels.size(), out);
                std::fclose(out);
            }
        }
        return taken;
    };
    struct Compared
    {
        bool ok = false;
        double mean = 255.0;
        int apart = 0;
        // Pixels of the second picture in the balls' two colours.
        int balls = 0;
        int pixels = 0;
    };
    const auto compare = [](const mh::Image& a, const mh::Image& b) {
        Compared out;
        if (a.empty() || b.empty() || a.width != b.width || a.height != b.height)
        {
            return out;
        }
        double difference = 0.0;
        for (std::size_t i = 0; i + 3 < a.pixels.size(); i += 4)
        {
            const int sum = std::abs(static_cast<int>(a.pixels[i]) - static_cast<int>(b.pixels[i])) +
                            std::abs(static_cast<int>(a.pixels[i + 1]) - static_cast<int>(b.pixels[i + 1])) +
                            std::abs(static_cast<int>(a.pixels[i + 2]) - static_cast<int>(b.pixels[i + 2]));
            difference += sum;
            out.apart += sum > 90 ? 1 : 0;
            const int red = b.pixels[i];
            const int blue = b.pixels[i + 2];
            out.balls += std::abs(red - blue) > 40 && b.pixels[i + 1] < std::max(red, blue) ? 1 : 0;
        }
        out.pixels = a.width * a.height;
        out.mean = difference / (3.0 * out.pixels);
        out.ok = true;
        return out;
    };
    // The counts come back from the GPU some frames late: a second of frames, then the last.
    const auto counts = [&]() {
        mh::VirtualGeometryStats stats;
        for (int i = 0; i < 60; ++i)
        {
            session->frame(scene, kDt, true, nullptr);
            stats = scene.virtualGeometryStats();
        }
        return stats;
    };

    mh::VirtualGeometryTarget target;
    settle(2);
    if (!renderer.virtualGeometryTarget(target))
    {
        result.check(true, "virtual", "this backend does not draw virtualized geometry: the meshes are drawn whole");
        return result;
    }
    if (!target.sceneDepth)
    {
        result.check(true, "scene depth", "this backend does not hand the virtual geometry the depths of its other meshes");
        return result;
    }

    // The whole meshes: what each picture should be. From aside with the wall, and from
    // behind with the wall gone.
    setWhole(true);
    mh::Image wholeAside;
    mh::Image wholeOpen;
    camera->node()->setPosition(aside);
    settle(10);
    const bool wholeAsideTaken = shoot(wholeAside, "whole-aside");
    camera->node()->setPosition(behind);
    wall = false;
    settle(10);
    const bool wholeOpenTaken = shoot(wholeOpen, "whole-open");
    wall = true;
    setWhole(false);

    // The frame the wall goes, the picture is not yet the one of half a second later even
    // with every ball drawn behind it: the anti-aliasing still has the wall in what it keeps
    // of the frame before. How far apart the two are then, with the scene's other meshes
    // left out of the occlusion, is what they are held to with them in.
    settle(30);
    wall = false;
    mh::Image plainOpenFirst;
    mh::Image plainOpen;
    bool plainOpenTaken = shoot(plainOpenFirst, "plain-open-first");
    settle(30);
    plainOpenTaken = shoot(plainOpen, "plain-open") && plainOpenTaken;
    const Compared plainLater = compare(plainOpenFirst, plainOpen);
    wall = true;

    // Behind the wall, the scene's other meshes left out: every ball is drawn.
    settle(30);
    const mh::VirtualGeometryStats plain = counts();
    MeasureOptions timed;
    timed.warmup = 20;
    timed.frames = 120;
    timed.dt = kDt;
    timed.onDraw = session->onDraw;
    const TimedRun plainRun = session->measure(scene, timed);
    session->onDraw = timed.onDraw;
    mh::Image shotPlain;
    const bool plainTaken = shoot(shotPlain, "behind-plain");
    // And with them in: the balls' clusters are left out.
    scene.setVirtualGeometryMeshOcclusion(true);
    settle(10);
    const mh::VirtualGeometryStats hidden = counts();
    const TimedRun hiddenRun = session->measure(scene, timed);
    session->onDraw = timed.onDraw;
    result.extra["plainMedianGpuMs"] = plainRun.medianGpu;
    result.extra["meshOcclusionMedianGpuMs"] = hiddenRun.medianGpu;
    result.check(
        true, "cost",
        "behind the wall " + num(plainRun.medianWall) + " ms a frame (GPU " + num(plainRun.medianGpu) +
            "); with the scene's meshes in the occlusion " + num(hiddenRun.medianWall) + " ms (GPU " + num(hiddenRun.medianGpu) + ")");
    mh::Image shotHidden;
    const bool hiddenTaken = shoot(shotHidden, "behind-hidden");
    const std::uint32_t drawnPlain = plain.visibleClusters + plain.hardwareClusters;
    const std::uint32_t drawnHidden = hidden.visibleClusters + hidden.hardwareClusters;
    result.extra["drawnClusters"] = drawnPlain;
    result.extra["drawnClustersWithMeshes"] = drawnHidden;
    result.extra["hiddenClusters"] = plain.hiddenClusters;
    result.extra["hiddenClustersWithMeshes"] = hidden.hiddenClusters;
    result.check(
        drawnPlain > 200 && drawnHidden < drawnPlain / 10 && hidden.hiddenClusters > plain.hiddenClusters + drawnPlain / 2,
        "hidden",
        "behind a wall that is a mesh " + std::to_string(drawnPlain) + " clusters are drawn and " + std::to_string(plain.hiddenClusters) +
            " left out; with the scene's meshes in the occlusion, " + std::to_string(drawnHidden) + " drawn and " +
            std::to_string(hidden.hiddenClusters) + " left out");
    const Compared same = compare(shotHidden, shotPlain);
    result.check(
        plainTaken && hiddenTaken && same.ok && same.mean < 0.5 && same.apart < 50,
        "picture",
        "the two pictures from behind the wall: mean difference " + num(static_cast<float>(same.mean)) + " of 255, " +
            std::to_string(same.apart) + " pixels far apart");

    // The camera steps aside between one frame and the next: the balls that were hidden are
    // in the first picture from there, as they are half a second later, and as the meshes
    // drawn whole are but for the detail the virtual mesh leaves out at that distance.
    camera->node()->setPosition(aside);
    mh::Image shotAside;
    mh::Image settledAside;
    const bool asideTaken = shoot(shotAside, "aside");
    settle(30);
    const bool settledAsideTaken = shoot(settledAside, "aside-settled");
    const Compared fromAside = compare(shotAside, wholeAside);
    const Compared asideLater = compare(shotAside, settledAside);
    result.extra["asideMeanDifference"] = static_cast<float>(fromAside.mean);
    result.extra["asidePixelsApart"] = fromAside.apart;
    result.extra["asidePixelsFromSettled"] = asideLater.apart;
    result.check(
        asideTaken && wholeAsideTaken && settledAsideTaken && fromAside.ok && asideLater.ok && fromAside.balls > fromAside.pixels / 200 &&
            fromAside.mean < 1.5 && asideLater.apart < asideLater.balls / 200 + 50,
        "into sight",
        "the frame the camera steps aside: " + std::to_string(asideLater.apart) + " pixels far from the picture half a second later, of " +
            std::to_string(asideLater.balls) + " of balls; mean difference " + num(static_cast<float>(fromAside.mean)) +
            " of 255 from the meshes drawn whole, " + std::to_string(fromAside.apart) + " pixels far apart");

    // Back behind the wall, and the wall goes between one frame and the next: the balls are
    // in the first picture without it.
    camera->node()->setPosition(behind);
    settle(30);
    wall = false;
    mh::Image shotOpen;
    mh::Image settledOpen;
    const bool openTaken = shoot(shotOpen, "open");
    settle(30);
    const bool settledOpenTaken = shoot(settledOpen, "open-settled");
    const Compared fromOpen = compare(shotOpen, wholeOpen);
    const Compared openLater = compare(shotOpen, settledOpen);
    result.extra["openMeanDifference"] = static_cast<float>(fromOpen.mean);
    result.extra["openPixelsApart"] = fromOpen.apart;
    result.extra["openPixelsFromSettled"] = openLater.apart;
    result.extra["plainOpenPixelsFromSettled"] = plainLater.apart;
    result.check(
        openTaken && wholeOpenTaken && settledOpenTaken && plainOpenTaken && fromOpen.ok && openLater.ok && plainLater.ok &&
            fromOpen.balls > fromOpen.pixels / 200 && fromOpen.mean < 1.5 && openLater.apart < plainLater.apart * 3 / 2 + 50,
        "uncovered",
        "the frame the wall goes: " + std::to_string(openLater.apart) + " pixels far from the picture half a second later, of " +
            std::to_string(openLater.balls) + " of balls (" + std::to_string(plainLater.apart) +
            " with every ball drawn behind the wall); mean difference " + num(static_cast<float>(fromOpen.mean)) +
            " of 255 from the meshes drawn whole, " + std::to_string(fromOpen.apart) + " pixels far apart");
    session->onDraw = nullptr;
    return result;
}

// T57: a street of destructibles. 200 buildings in 20 rows of 10, each put together from 168
// pieces of three kinds (columns, slabs, wall panels) on eight storeys, read from a scene
// file as a game's would be. What they cost while they stand (the frame, the draws, the
// bodies), what a blast costs, and one building brought down by its four columns: the
// warning, the chunks within their limit, and the picture before and after.
CaseResult runT57(Session* session)
{
    CaseResult result;
    result.id = "T57";
    if (!needRenderer(session, result))
    {
        return result;
    }
    mh::RenderSystem& renderer = session->renderer();
    constexpr float kDt = 1.f / 60.f;
    namespace fs = std::filesystem;
    const fs::path dir = fs::temp_directory_path() / "mh-bench-t57";
    std::error_code ec;
    fs::remove_all(dir, ec);
    fs::create_directories(dir, ec);
    // A box with a normal for each face.
    const auto boxFile = [&dir](const char* name, const mh::vector3& half) {
        std::vector<mh::Vertex> corners;
        std::vector<std::uint32_t> triangles;
        const auto face = [&](const mh::vector3& a, const mh::vector3& b, const mh::vector3& c, const mh::vector3& d) {
            const std::uint32_t first = static_cast<std::uint32_t>(corners.size());
            const mh::vector3 normal = mh::cross(b - a, c - a).normalized();
            for (const mh::vector3& at : {a, b, c, d})
            {
                mh::Vertex vertex;
                vertex.position = at;
                vertex.normal = normal;
                vertex.tangent = (b - a).normalized();
                vertex.bitangentSign = 1.f;
                corners.push_back(vertex);
            }
            for (const std::uint32_t index : {0u, 1u, 2u, 0u, 2u, 3u})
            {
                triangles.push_back(first + index);
            }
        };
        const float x = half.x;
        const float y = half.y;
        const float z = half.z;
        face({-x, -y, z}, {x, -y, z}, {x, y, z}, {-x, y, z});
        face({x, -y, -z}, {-x, -y, -z}, {-x, y, -z}, {x, y, -z});
        face({x, -y, z}, {x, -y, -z}, {x, y, -z}, {x, y, z});
        face({-x, -y, -z}, {-x, -y, z}, {-x, y, z}, {-x, y, -z});
        face({-x, -y, -z}, {x, -y, -z}, {x, -y, z}, {-x, -y, z});
        face({-x, y, z}, {x, y, z}, {x, y, -z}, {-x, y, -z});
        mh::Mesh mesh;
        mesh.setVertices(corners);
        mesh.setIndices(triangles);
        return mh::writeMeshBinary(mesh, dir / name);
    };
    if (!boxFile("column.mhmesh", {0.25f, 1.5f, 0.25f}) || !boxFile("slab.mhmesh", {1.f, 0.1f, 1.f}) || !boxFile("panel.mhmesh", {1.25f, 1.5f, 0.1f}))
    {
        result.check(false, "files", "could not write the pieces' meshes");
        return result;
    }
    constexpr int kRows = 20;
    constexpr int kAcross = 10;
    constexpr int kStoreys = 8;
    constexpr float kPitch = 3.2f;
    constexpr float kSpacing = 12.f;
    const fs::path scenePath = dir / "street.json";
    {
        std::ofstream out(scenePath, std::ios::binary | std::ios::trunc);
        out << R"({"name": "street", "kind": "world3d", "assets": [
            {"id": "Column", "type": "mesh", "file": "column.mhmesh"}, {"id": "Slab", "type": "mesh", "file": "slab.mhmesh"},
            {"id": "Panel", "type": "mesh", "file": "panel.mhmesh"},
            {"id": "Concrete", "type": "material", "shader": "gbuffer", "albedoColor": [0.62, 0.6, 0.56], "roughness": 0.9}], "nodes": [)";
        const auto piece = [&out](const char* mesh, float x, float y, float z, float yaw) {
            out << "{\"position\": [" << x << ", " << y << ", " << z << "]";
            if (yaw != 0.f)
            {
                out << ", \"rotation\": [0, " << yaw << ", 0]";
            }
            out << ", \"objects\": [{\"type\": \"mesh\", \"id\": \"" << mesh << "\", \"materials\": [\"Concrete\"]}]}";
        };
        for (int row = 0; row < kRows; ++row)
        {
            for (int across = 0; across < kAcross; ++across)
            {
                if (row + across > 0)
                {
                    out << ",\n";
                }
                const float bx = (static_cast<float>(across) - 0.5f * static_cast<float>(kAcross - 1)) * kSpacing;
                const float bz = -static_cast<float>(row) * kSpacing;
                out << "{\"name\": \"Building " << row << "-" << across << "\", \"position\": [" << bx << ", 0, " << bz
                    << "], \"objects\": [{\"type\": \"destructible\", \"floorHeight\": 3.2}], \"children\": [";
                bool first = true;
                const auto next = [&]() {
                    if (!first)
                    {
                        out << ", ";
                    }
                    first = false;
                };
                for (int storey = 0; storey < kStoreys; ++storey)
                {
                    const float base = kPitch * static_cast<float>(storey);
                    for (const float x : {-3.f, 3.f})
                    {
                        for (const float z : {-3.f, 3.f})
                        {
                            next();
                            piece("Column", x, base + 1.5f, z, 0.f);
                        }
                    }
                    for (int sx = -1; sx <= 1; ++sx)
                    {
                        for (int sz = -1; sz <= 1; ++sz)
                        {
                            next();
                            piece("Slab", 2.f * static_cast<float>(sx), base + 3.1f, 2.f * static_cast<float>(sz), 0.f);
                        }
                    }
                    for (const float along : {-1.375f, 1.375f})
                    {
                        next();
                        piece("Panel", along, base + 1.5f, 3.f, 0.f);
                        next();
                        piece("Panel", along, base + 1.5f, -3.f, 0.f);
                        next();
                        piece("Panel", 3.f, base + 1.5f, along, 90.f);
                        next();
                        piece("Panel", -3.f, base + 1.5f, along, 90.f);
                    }
                }
                out << "]}";
            }
        }
        out << "]}";
    }
    constexpr int kBuildings = kRows * kAcross;
    constexpr int kPieces = kStoreys * (4 + 9 + 8);

    mh::Scene scene;
    SceneExit guard{&scene, &renderer};
    const double loadStart = seconds();
    if (!scene.load(scenePath, renderer, 16.f / 9.f))
    {
        result.check(false, "scene", "the street's scene did not load");
        return result;
    }
    const double loadMs = (seconds() - loadStart) * 1000.0;
    scene.setPhysicsEnabled(true);
    addSun(scene, true);
    if (mh::Node* sunNode = scene.root().find("Sun"))
    {
        // From above, one side and the camera's.
        sunNode->setEulerDegrees({-50.f, 30.f, 0.f});
    }
    // From the street, at the height of a first floor, in front of the building that will be
    // brought down: over its roof there is only sky, the rows behind being as tall and farther.
    constexpr float kTargetX = 0.5f * kSpacing;
    mh::Camera* camera = addCamera(scene, {kTargetX, 4.f, 46.f}, 60.f, 600.f);
    if (camera)
    {
        camera->node()->setEulerDegrees({13.f, 0.f, 0.f});
        camera->setBackground({0.45f, 0.6f, 0.85f});
    }
    mh::Node* ground = scene.createEmptyNode(&scene.root(), "Ground");
    ground->setPosition({0.f, -0.5f, -110.f});
    scene.addCollider(ground)->setHalfExtents({200.f, 0.5f, 200.f});
    mh::Material groundMaterial;
    prepareLit(groundMaterial);
    groundMaterial.setAlbedoColor({0.25f, 0.27f, 0.25f});
    // makeBox winds its faces inward: shadows fall on this one, so its faces are turned out.
    auto box = makeBox(0.f);
    {
        std::vector<std::uint32_t> outward(box->indices(), box->indices() + box->indexCount());
        for (std::size_t at = 0; at + 2 < outward.size(); at += 3)
        {
            std::swap(outward[at + 1], outward[at + 2]);
        }
        box->setIndices(std::move(outward));
    }
    const mh::Matrix4 groundWorld = mh::Matrix4::translation({0.f, -0.5f, -110.f}) * mh::Matrix4::scale({400.f, 1.f, 400.f});
    session->onDraw = [&]() { renderer.drawMesh(*box, groundMaterial, groundWorld, 0, box->indexCount()); };

    std::vector<mh::Destructible*> buildings;
    mh::Destructible* target = nullptr;
    mh::Node* targetNode = nullptr;
    for (const auto& child : scene.root().children())
    {
        for (const auto& object : child->objects())
        {
            if (mh::Destructible* found = object ? object->asDestructible() : nullptr)
            {
                buildings.push_back(found);
                // The one in the first row nearest the middle of the picture.
                if (child->name() == "Building 0-5")
                {
                    target = found;
                    targetNode = child.get();
                }
            }
        }
    }
    // The first frame builds them: every piece becomes a block and its node goes to sleep.
    const double buildStart = seconds();
    session->frame(scene, kDt, true, nullptr);
    const double buildMs = (seconds() - buildStart) * 1000.0;
    int built = 0;
    int blocks = 0;
    int kinds = 0;
    for (mh::Destructible* each : buildings)
    {
        built += each->built() ? 1 : 0;
        blocks += each->blockCount();
        kinds += each->drawKindCount();
    }
    result.extra["loadMs"] = static_cast<float>(loadMs);
    result.extra["buildMs"] = static_cast<float>(buildMs);
    result.check(
        static_cast<int>(buildings.size()) == kBuildings && built == kBuildings && blocks == kBuildings * kPieces && target && kinds == kBuildings * 3,
        "built",
        std::to_string(built) + " of " + std::to_string(kBuildings) + " buildings built, " + std::to_string(blocks) + " blocks of " +
            std::to_string(kBuildings * kPieces) + ", three kinds of piece each; the scene read in " + num(static_cast<float>(loadMs)) +
            " ms and the blocks made in " + num(static_cast<float>(buildMs)) + " ms");
    result.check(
        scene.physics().compoundCount() == kBuildings && scene.physics().bodyCount() == 1,
        "bodies",
        std::to_string(scene.physics().compoundCount()) + " bodies for the buildings and " + std::to_string(scene.physics().bodyCount()) +
            " of colliders (the ground)");
    if (!target || !targetNode)
    {
        session->onDraw = nullptr;
        fs::remove_all(dir, ec);
        return result;
    }

    // What they cost while they stand: with nothing moving, when the renderer keeps what it
    // drew (the shadow maps), and with the camera moving every frame as a game's does, when
    // it keeps nothing. The same walk through a scene with no building says what of that
    // frame is the buildings'.
    MeasureOptions standing;
    standing.warmup = 30;
    standing.frames = 120;
    standing.onDraw = session->onDraw;
    const TimedRun still = session->measure(scene, standing);
    session->onDraw = standing.onDraw;
    struct Walk
    {
        float wall = 0.f;
        float update = 0.f;
        float record = 0.f;
        float gpu = 0.f;
        std::uint32_t draws = 0;
        std::uint32_t shadowDraws = 0;
    };
    const auto walk = [&](mh::Scene& walked, mh::Camera* eye) {
        std::vector<float> wall;
        std::vector<float> update;
        std::vector<float> record;
        std::vector<float> gpu;
        Walk out;
        for (int i = 0; i < 150; ++i)
        {
            if (eye)
            {
                eye->node()->setPosition({kTargetX + 0.5f * std::sin(static_cast<float>(i) * 0.2f), 4.f, 46.f});
            }
            const FrameSample sample = session->frame(walked, kDt, true, nullptr);
            if (i < 30)
            {
                continue;
            }
            wall.push_back(sample.wallMs);
            update.push_back(sample.cpuUpdateMs);
            record.push_back(sample.cpuRecordMs);
            gpu.push_back(sample.gpuMs);
            out.draws = std::max(out.draws, sample.drawCalls);
            out.shadowDraws = std::max(out.shadowDraws, sample.drawsShadow);
        }
        if (eye)
        {
            eye->node()->setPosition({kTargetX, 4.f, 46.f});
        }
        out.wall = medianOf(wall);
        out.update = medianOf(update);
        out.record = medianOf(record);
        out.gpu = medianOf(gpu);
        return out;
    };
    const Walk moving = walk(scene, camera);
    Walk bare;
    {
        mh::Scene empty;
        SceneExit emptyGuard{&empty, &renderer};
        addSun(empty, true);
        if (mh::Node* sunNode = empty.root().find("Sun"))
        {
            sunNode->setEulerDegrees({-50.f, 30.f, 0.f});
        }
        mh::Camera* eye = addCamera(empty, {kTargetX, 4.f, 46.f}, 60.f, 600.f);
        if (eye)
        {
            eye->node()->setEulerDegrees({13.f, 0.f, 0.f});
            eye->setBackground({0.45f, 0.6f, 0.85f});
        }
        bare = walk(empty, eye);
    }
    result.extra["movingWallMs"] = moving.wall;
    result.extra["movingUpdateMs"] = moving.update;
    result.extra["movingRecordMs"] = moving.record;
    result.extra["movingGpuMs"] = moving.gpu;
    result.extra["movingDraws"] = static_cast<float>(moving.draws);
    result.extra["bareWallMs"] = bare.wall;
    result.extra["bareRecordMs"] = bare.record;
    result.extra["bareGpuMs"] = bare.gpu;
    // The pieces of every building go to the renderer as a list for each kind of piece, not
    // as a list for each kind in each building, and the GPU works out where each is on the
    // screen: a renderer that computes has the program for it.
    mh::GpuCompute* compute = renderer.compute();
    const bool clipOnGpu = compute && compute->program("instance_clip") != 0;
    result.check(
        moving.draws > 0 && moving.draws < static_cast<std::uint32_t>(kBuildings) && moving.update < 1.f && (!compute || clipOnGpu),
        "standing",
        std::string(clipOnGpu ? "the GPU places the pieces on the screen; " : (compute ? "NO instance_clip program; " : "no compute on this renderer; ")) +
        "with the camera moving a frame of the " + std::to_string(kBuildings) + " buildings is " + num(moving.wall) + " ms (" + num(moving.update) +
            " ms of update, " + num(moving.record) + " ms of drawing calls" + (still.gpuMeasured ? ", " + num(moving.gpu) + " ms of the GPU" : std::string()) +
            ") in " + std::to_string(moving.draws) + " draws, " + std::to_string(moving.shadowDraws) + " of them into shadow maps; the same walk with no building is " +
            num(bare.wall) + " ms (" + num(bare.record) + " ms of drawing calls" + (still.gpuMeasured ? ", " + num(bare.gpu) + " ms of the GPU" : std::string()) + ")");
    result.extra["standingWallMs"] = still.medianWall;
    result.extra["standingUpdateMs"] = still.medianUpdate;
    result.extra["standingRecordMs"] = still.medianRecord;
    result.extra["standingGpuMs"] = still.medianGpu;
    result.extra["standingDraws"] = static_cast<float>(still.medianDraws);
    const auto shootNow = [&](mh::Image& shot, const char* name) {
        const bool wanted = renderer.requestPresentedCapture();
        session->frame(scene, kDt, true, nullptr);
        const bool taken = wanted && renderer.takePresentedCapture(shot) && !shot.empty();
        const char* dump = std::getenv("MH_BENCH_DUMP");
        if (dump && taken)
        {
            const fs::path file = fs::path(dump) /
                (std::string(session->rendererName()) + "-t57-" + name + "-" + std::to_string(shot.width) + "x" + std::to_string(shot.height) + ".rgba");
            if (std::FILE* out = std::fopen(file.string().c_str(), "wb"))
            {
                std::fwrite(shot.pixels.data(), 1, shot.pixels.size(), out);
                std::fclose(out);
            }
        }
        return taken;
    };
    // How unlike the sky a part of the picture is, in hundredths of it: the sky is blue.
    const auto builtOver = [](const mh::Image& shot, int x0, int x1, int y0, int y1) {
        int notSky = 0;
        int count = 0;
        for (int y = shot.height * y0 / 100; y < shot.height * y1 / 100; ++y)
        {
            for (int x = shot.width * x0 / 100; x < shot.width * x1 / 100; ++x)
            {
                const std::uint8_t* pixel = &shot.pixels[(static_cast<std::size_t>(y) * shot.width + x) * 4];
                notSky += static_cast<int>(pixel[2]) - static_cast<int>(pixel[0]) < 25 ? 1 : 0;
                ++count;
            }
        }
        return count > 0 ? static_cast<float>(notSky) / static_cast<float>(count) : 0.f;
    };
    // How bright a part of the picture is, 0 to 255.
    const auto lightOver = [](const mh::Image& shot, int x0, int x1, int y0, int y1) {
        double sum = 0.0;
        int count = 0;
        for (int y = shot.height * y0 / 100; y < shot.height * y1 / 100; ++y)
        {
            for (int x = shot.width * x0 / 100; x < shot.width * x1 / 100; ++x)
            {
                const std::uint8_t* pixel = &shot.pixels[(static_cast<std::size_t>(y) * shot.width + x) * 4];
                sum += (static_cast<double>(pixel[0]) + pixel[1] + pixel[2]) / 3.0;
                ++count;
            }
        }
        return count > 0 ? static_cast<float>(sum / count) : 0.f;
    };
    mh::Image before;
    const bool beforeTaken = shootNow(before, "standing");
    // The building in front of the camera fills the middle of the picture up to its roof,
    // and its front, which the sun is on, is lit; to its sides there is the street, and sky.
    const float standingShare = beforeTaken ? builtOver(before, 47, 49, 30, 60) : 0.f;
    const float streetShare = beforeTaken ? builtOver(before, 43, 45, 30, 36) : 1.f;
    const float skyShare = beforeTaken ? builtOver(before, 0, 100, 5, 25) : 1.f;
    const float frontLight = beforeTaken ? lightOver(before, 47, 49, 40, 60) : 0.f;
    result.extra["frontLight"] = frontLight;
    result.check(
        beforeTaken && standingShare > 0.95f && streetShare < 0.05f && skyShare < 0.01f && frontLight > 90.f,
        "drawn",
        "the buildings are drawn: " + num(standingShare * 100.f) + " % of the part of the picture the nearest one stands in is no sky, " +
            num(streetShare * 100.f) + " % of the street beside it and " + num(skyShare * 100.f) + " % of what is over the roofs, its lit front at " +
            num(frontLight) + " of 255; with nothing moving a frame is " + num(still.medianWall) + " ms (" + num(still.medianUpdate) + " ms of update, " +
            num(still.medianRecord) + " ms of drawing calls" + (still.gpuMeasured ? ", " + num(still.medianGpu) + " ms of the GPU" : std::string()) +
            ") in " + std::to_string(still.medianDraws) + " draws");

    // A blast: a thousand of them where there is nothing, and one in a wall.
    const double emptyStart = seconds();
    int hurt = 0;
    for (int i = 0; i < 1000; ++i)
    {
        hurt += scene.damage({300.f + static_cast<float>(i % 10), 5.f, 300.f}, 3.f, 50.f);
    }
    const double emptyMs = (seconds() - emptyStart) * 1000.0 / 1000.0;
    const mh::vector3 at = targetNode->position();
    const double hitStart = seconds();
    const int brokenByBlast = scene.damage({at.x + 3.f, 1.5f, at.z + 1.4f}, 1.f, 20.f);
    const double hitMs = (seconds() - hitStart) * 1000.0;
    result.extra["blastMissMs"] = static_cast<float>(emptyMs);
    result.extra["blastHitMs"] = static_cast<float>(hitMs);
    result.check(
        hurt == 0 && brokenByBlast == 0 && target->standingCount() == kPieces,
        "blast",
        "a blast that reaches nothing costs " + num(static_cast<float>(emptyMs * 1000.0)) + " microseconds over " + std::to_string(kBuildings) +
            " buildings, and one that hurts a wall and breaks nothing " + num(static_cast<float>(hitMs * 1000.0)));

    // The four columns of the ground storey go: all of it loses its supports.
    int broken = 0;
    for (const float x : {-3.f, 3.f})
    {
        for (const float z : {-3.f, 3.f})
        {
            broken += scene.damage({at.x + x, 1.5f, at.z + z}, 0.3f, 1000.f);
        }
    }
    // The panels of the ground storey stand on the ground too: they go with a blast each.
    for (const float along : {-1.375f, 1.375f})
    {
        broken += scene.damage({at.x + along, 1.5f, at.z + 3.f}, 0.3f, 1000.f);
        broken += scene.damage({at.x + along, 1.5f, at.z - 3.f}, 0.3f, 1000.f);
        broken += scene.damage({at.x + 3.f, 1.5f, at.z + along}, 0.3f, 1000.f);
        broken += scene.damage({at.x - 3.f, 1.5f, at.z + along}, 0.3f, 1000.f);
    }
    bool warned = false;
    bool cameOff = false;
    int chunks = 0;
    int impacts = 0;
    int mostMoving = 0;
    float worstWall = 0.f;
    // Until nothing of it moves: it drops a storey, stands a while and topples.
    int lasted = 0;
    for (int frameIndex = 0; frameIndex < 1800 && (!cameOff || mh::Destructible::movingChunks() > 0); ++frameIndex)
    {
        const FrameSample sample = session->frame(scene, kDt, true, nullptr);
        ++lasted;
        worstWall = std::max(worstWall, sample.wallMs);
        mostMoving = std::max(mostMoving, mh::Destructible::movingChunks());
        for (const mh::DestructibleEvent& event : target->events())
        {
            warned = warned || event.type == mh::DestructibleEventType::CollapseWarning;
            if (event.type == mh::DestructibleEventType::Collapse)
            {
                cameOff = true;
                chunks += event.chunks;
            }
            impacts += event.type == mh::DestructibleEventType::Impact && event.other == ground ? 1 : 0;
        }
    }
    mh::Image after;
    const bool afterTaken = shootNow(after, "fallen");
    // Over the roofs of the rows behind, where its upper storeys were.
    const float fallenShare = afterTaken ? builtOver(after, 47, 49, 30, 36) : 1.f;
    const float standingTop = beforeTaken ? builtOver(before, 47, 49, 30, 36) : 0.f;
    result.extra["collapseSeconds"] = static_cast<float>(lasted) * kDt;
    result.extra["collapseWorstMs"] = worstWall;
    result.extra["collapseChunks"] = static_cast<float>(chunks);
    result.extra["collapseMostMoving"] = static_cast<float>(mostMoving);
    result.check(
        broken == 12 && warned && cameOff && chunks >= 1 && mostMoving <= mh::Destructible::maxMovingChunks() && impacts >= 1 &&
            target->standingCount() == 0 && mh::Destructible::movingChunks() == 0,
        "collapse",
        "with its " + std::to_string(broken) + " lowest pieces broken the building was warned of and came off in " + std::to_string(chunks) +
            " chunks, " + std::to_string(mostMoving) + " moving at most, which hit the ground " + std::to_string(impacts) +
            " times and lie after " + num(static_cast<float>(lasted) * kDt) + " s (" + std::to_string(target->standingCount()) + " blocks stand, " +
            std::to_string(mh::Destructible::movingChunks()) + " chunks move); the slowest frame of it was " + num(worstWall) + " ms");
    result.check(
        afterTaken && standingTop > 0.95f && fallenShare < 0.05f,
        "fallen",
        "where the top of the building was, " + num(standingTop * 100.f) + " % of the picture was no sky before and " + num(fallenShare * 100.f) +
            " % after");
    // The others stand as they did.
    int others = 0;
    for (mh::Destructible* each : buildings)
    {
        others += each != target && each->standingCount() == kPieces ? 1 : 0;
    }
    result.check(others == kBuildings - 1, "others", std::to_string(others) + " of the other " + std::to_string(kBuildings - 1) + " buildings stand whole");
    session->onDraw = nullptr;
    fs::remove_all(dir, ec);
    return result;
}

// T58: the inside of what breaks. A wall 4 by 3 and 0.8 thick, one solid mesh, cut into
// twelve blocks. Whole, nothing of its inside shows. A block out of its middle leaves a
// hole whose sides are the faces on the cuts, drawn with the inside material. The pieces
// that block breaks into, drawn where the block was, are the block again; pulled apart
// they show their own faces inside. The block leaves no rubble here: the pieces are drawn by
// the case, where it wants them.
CaseResult runT58(Session* session)
{
    CaseResult result;
    result.id = "T58";
    if (!needRenderer(session, result))
    {
        return result;
    }
    mh::RenderSystem& renderer = session->renderer();
    constexpr float kDt = 1.f / 60.f;
    namespace fs = std::filesystem;
    const fs::path dir = fs::temp_directory_path() / "mh-bench-t58";
    std::error_code ec;
    fs::remove_all(dir, ec);
    fs::create_directories(dir, ec);
    {
        // The wall: a box with a normal for each face, its foot on the ground.
        std::vector<mh::Vertex> corners;
        std::vector<std::uint32_t> triangles;
        const auto face = [&](const mh::vector3& a, const mh::vector3& b, const mh::vector3& c, const mh::vector3& d) {
            const std::uint32_t first = static_cast<std::uint32_t>(corners.size());
            const mh::vector3 normal = mh::cross(b - a, c - a).normalized();
            for (const mh::vector3& at : {a, b, c, d})
            {
                mh::Vertex vertex;
                vertex.position = at;
                vertex.normal = normal;
                vertex.tangent = (b - a).normalized();
                vertex.bitangentSign = 1.f;
                corners.push_back(vertex);
            }
            for (const std::uint32_t index : {0u, 1u, 2u, 0u, 2u, 3u})
            {
                triangles.push_back(first + index);
            }
        };
        const float x = 2.f;
        const float y = 3.f;
        const float z = 0.4f;
        face({-x, 0.f, z}, {x, 0.f, z}, {x, y, z}, {-x, y, z});
        face({x, 0.f, -z}, {-x, 0.f, -z}, {-x, y, -z}, {x, y, -z});
        face({x, 0.f, z}, {x, 0.f, -z}, {x, y, -z}, {x, y, z});
        face({-x, 0.f, -z}, {-x, 0.f, z}, {-x, y, z}, {-x, y, -z});
        face({-x, 0.f, -z}, {x, 0.f, -z}, {x, 0.f, z}, {-x, 0.f, z});
        face({-x, y, z}, {x, y, z}, {x, y, -z}, {-x, y, -z});
        mh::Mesh mesh;
        mesh.setVertices(corners);
        mesh.setIndices(triangles);
        if (!mh::writeMeshBinary(mesh, dir / "wall.mhmesh"))
        {
            result.check(false, "files", "could not write the wall's mesh");
            return result;
        }
    }
    const fs::path scenePath = dir / "wall.json";
    {
        // Turned on its foot, so the sides of a hole in it are seen from the front.
        std::ofstream out(scenePath, std::ios::binary | std::ios::trunc);
        out << R"({"name": "wall", "kind": "world3d", "assets": [
            {"id": "Wall", "type": "mesh", "file": "wall.mhmesh"},
            {"id": "Face", "type": "material", "shader": "gbuffer", "albedoColor": [0.6, 0.6, 0.6], "roughness": 0.6},
            {"id": "Inside", "type": "material", "shader": "gbuffer", "albedoColor": [0.85, 0.12, 0.08], "roughness": 0.6}],
            "nodes": [{"name": "Wall", "rotation": [0, 35, 0], "objects": [{"type": "destructible", "source": "cut", "mesh": "Wall",
                "materials": ["Face"], "cell": [1, 1, 1], "insideMaterial": "Inside", "fragments": 8, "maxSpan": 0, "warning": 0, "rubble": false}]}]})";
    }
    mh::Scene scene;
    SceneExit guard{&scene, &renderer};
    if (!scene.load(scenePath, renderer, 16.f / 9.f))
    {
        result.check(false, "scene", "the wall's scene did not load");
        return result;
    }
    scene.setPhysicsEnabled(true);
    scene.lighting().ambient = {0.45f, 0.45f, 0.45f};
    addSun(scene, false);
    if (mh::Node* sunNode = scene.root().find("Sun"))
    {
        sunNode->setEulerDegrees({-40.f, 20.f, 0.f});
    }
    mh::Camera* camera = addCamera(scene, {0.f, 1.6f, 6.5f}, 50.f, 100.f);
    if (camera)
    {
        camera->setBackground({0.1f, 0.2f, 0.6f});
    }
    mh::Node* wallNode = scene.root().find("Wall");
    mh::Destructible* wall = nullptr;
    if (wallNode)
    {
        for (const auto& object : wallNode->objects())
        {
            wall = object && object->asDestructible() ? object->asDestructible() : wall;
        }
    }
    if (!wall || !camera)
    {
        result.check(false, "scene", "the scene has no destructible or no camera");
        return result;
    }
    mh::Material faceMaterial;
    prepareLit(faceMaterial);
    faceMaterial.setAlbedoColor({0.6f, 0.6f, 0.6f});
    mh::Material insideMaterial;
    prepareLit(insideMaterial);
    insideMaterial.setAlbedoColor({0.85f, 0.12f, 0.08f});
    // The pieces of the block that went, drawn by the case itself: 0 not at all, 1 where the
    // block was, 2 each moved away from the block's middle.
    mh::Mesh pieceMesh;
    const mh::Fractured* pieces = nullptr;
    mh::Matrix4 blockPlace = mh::Matrix4::identity();
    mh::vector3 blockMiddle;
    int shown = 0;
    session->onDraw = [&]() {
        if (shown == 0 || !pieces)
        {
            return;
        }
        for (const mh::FracturePiece& piece : pieces->pieces)
        {
            const mh::vector3 away = shown == 2 ? (piece.centre - blockMiddle) * 2.5f : mh::vector3{};
            const mh::Matrix4 world = blockPlace * mh::Matrix4::translation(away);
            for (std::size_t part = 0; part < piece.ranges.size(); ++part)
            {
                if (piece.ranges[part].count > 0)
                {
                    renderer.drawMesh(
                        pieceMesh, part + 1 == piece.ranges.size() ? insideMaterial : faceMaterial, world, piece.ranges[part].offset, piece.ranges[part].count);
                }
            }
        }
    };
    const auto shoot = [&](mh::Image& shot, const char* name) {
        for (int i = 0; i < 20; ++i)
        {
            session->frame(scene, kDt, true, nullptr);
        }
        const bool wanted = renderer.requestPresentedCapture();
        session->frame(scene, kDt, true, nullptr);
        const bool taken = wanted && renderer.takePresentedCapture(shot) && !shot.empty();
        const char* dump = std::getenv("MH_BENCH_DUMP");
        if (dump && taken)
        {
            const fs::path file = fs::path(dump) /
                (std::string(session->rendererName()) + "-t58-" + name + "-" + std::to_string(shot.width) + "x" + std::to_string(shot.height) + ".rgba");
            if (std::FILE* out = std::fopen(file.string().c_str(), "wb"))
            {
                std::fwrite(shot.pixels.data(), 1, shot.pixels.size(), out);
                std::fclose(out);
            }
        }
        return taken;
    };
    // The share of the picture that is of the inside's red, and of the wall's grey.
    const auto shares = [](const mh::Image& shot, float& red, float& grey) {
        std::size_t reds = 0;
        std::size_t greys = 0;
        const std::size_t count = static_cast<std::size_t>(shot.width) * static_cast<std::size_t>(shot.height);
        for (std::size_t i = 0; i < count; ++i)
        {
            const std::uint8_t* pixel = &shot.pixels[i * 4];
            const int r = pixel[0];
            const int g = pixel[1];
            const int b = pixel[2];
            reds += r - std::max(g, b) > 40 ? 1 : 0;
            greys += std::abs(r - g) < 12 && std::abs(g - b) < 12 && r > 60 ? 1 : 0;
        }
        red = count > 0 ? static_cast<float>(reds) / static_cast<float>(count) : 0.f;
        grey = count > 0 ? static_cast<float>(greys) / static_cast<float>(count) : 0.f;
    };
    const auto apart = [](const mh::Image& a, const mh::Image& b) {
        if (a.width != b.width || a.height != b.height || a.pixels.size() != b.pixels.size() || a.pixels.empty())
        {
            return 255.f;
        }
        double sum = 0.0;
        for (std::size_t i = 0; i < a.pixels.size(); ++i)
        {
            sum += (i % 4) == 3 ? 0.0 : std::abs(static_cast<int>(a.pixels[i]) - static_cast<int>(b.pixels[i]));
        }
        return static_cast<float>(sum / (static_cast<double>(a.pixels.size()) * 0.75));
    };

    mh::Image whole;
    bool taken = shoot(whole, "whole");
    float wholeRed = 0.f;
    float wholeGrey = 0.f;
    if (taken)
    {
        shares(whole, wholeRed, wholeGrey);
    }
    result.check(
        taken && wall->built() && wall->blockCount() == 12 && wall->cutPartCount() == 2 && wall->cutInsidePart() == 1 && wholeRed < 0.0005f && wholeGrey > 0.05f,
        "whole",
        std::to_string(wall->blockCount()) + " blocks; the wall whole is " + num(wholeGrey * 100.f) + " % of the picture and the red of its inside " +
            num(wholeRed * 100.f) + " %");
    // The block in the middle of the wall, a little to one side.
    int middle = -1;
    for (int i = 0; i < wall->blockCount(); ++i)
    {
        const mh::vector3 at = wall->block(i).position;
        if (std::fabs(at.x - 0.5f) < 0.1f && std::fabs(at.y - 1.5f) < 0.1f)
        {
            middle = i;
        }
    }
    if (middle < 0 || !wall->breakBlock(middle))
    {
        result.check(false, "hole", "the wall has no block in its middle to break");
        session->onDraw = nullptr;
        fs::remove_all(dir, ec);
        return result;
    }
    mh::Image hole;
    taken = shoot(hole, "hole");
    float holeRed = 0.f;
    float holeGrey = 0.f;
    if (taken)
    {
        shares(hole, holeRed, holeGrey);
    }
    result.extra["holeRed"] = holeRed;
    result.check(
        taken && wall->standingCount() == 11 && holeRed > 0.002f && holeGrey < wholeGrey - 0.005f,
        "hole",
        "with a block out of its middle the other " + std::to_string(wall->standingCount()) + " stand; the sides of the hole are " + num(holeRed * 100.f) +
            " % of the picture in the inside's red, and the wall " + num(holeGrey * 100.f) + " %");

    // The pieces the block breaks into.
    pieces = wall->fractured(scene, middle);
    float volume = 0.f;
    if (pieces)
    {
        pieceMesh.setVertices(pieces->vertices);
        pieceMesh.setIndices(pieces->indices);
        for (const mh::FracturePiece& piece : pieces->pieces)
        {
            volume += piece.volume;
        }
        wall->blockWorld(middle, blockPlace);
        blockMiddle = wall->block(middle).position;
    }
    result.check(
        pieces && pieces->solid && pieces->pieces.size() == 8 && std::fabs(volume - 0.8f) < 0.01f,
        "pieces",
        pieces ? "the block breaks into " + std::to_string(pieces->pieces.size()) + " pieces that hold " + num(volume) + " cubic metres of its 0.8"
               : std::string("the block has no pieces"));
    mh::Image filled;
    mh::Image pulled;
    shown = 1;
    taken = shoot(filled, "pieces-in-place");
    shown = 2;
    taken = shoot(pulled, "pieces-apart") && taken;
    shown = 0;
    float filledRed = 0.f;
    float filledGrey = 0.f;
    float pulledRed = 0.f;
    float pulledGrey = 0.f;
    if (taken)
    {
        shares(filled, filledRed, filledGrey);
        shares(pulled, pulledRed, pulledGrey);
    }
    const float unlike = taken ? apart(filled, whole) : 255.f;
    result.extra["piecesUnlikeWhole"] = unlike;
    result.extra["piecesApartRed"] = pulledRed;
    result.check(
        taken && unlike < 1.f && filledRed < 0.001f,
        "pieces in place",
        "with its pieces drawn where the block was the picture is " + num(unlike) + " of 255 from the wall whole, " + num(filledRed * 100.f) +
            " % of it red");
    result.check(
        taken && pulledRed > holeRed * 1.2f && pulledRed > 0.004f,
        "pieces apart",
        "pulled apart the pieces show their faces inside: " + num(pulledRed * 100.f) + " % of the picture is red, " + num(holeRed * 100.f) +
            " % with the hole alone");
    session->onDraw = nullptr;
    fs::remove_all(dir, ec);
    return result;
}

// T59: a field of walls blown to rubble. 96 walls, each twelve panels of one kind that
// break into sixteen pieces: 18 432 pieces that the GPU throws, drops on the ground and
// leaves lying. The pictures before, while they fly and after they have come to rest; how
// many pieces, in how many draws, and what a frame of it costs.
CaseResult runT59(Session* session)
{
    CaseResult result;
    result.id = "T59";
    if (!needRenderer(session, result))
    {
        return result;
    }
    mh::RenderSystem& renderer = session->renderer();
    constexpr float kDt = 1.f / 60.f;
    namespace fs = std::filesystem;
    const fs::path dir = fs::temp_directory_path() / "mh-bench-t59";
    std::error_code ec;
    fs::remove_all(dir, ec);
    fs::create_directories(dir, ec);
    {
        // A panel: a box 1 by 1 and 0.25 thick, a solid, about its middle.
        std::vector<mh::Vertex> corners;
        std::vector<std::uint32_t> triangles;
        const auto face = [&](const mh::vector3& a, const mh::vector3& b, const mh::vector3& c, const mh::vector3& d) {
            const std::uint32_t first = static_cast<std::uint32_t>(corners.size());
            const mh::vector3 normal = mh::cross(b - a, c - a).normalized();
            for (const mh::vector3& at : {a, b, c, d})
            {
                mh::Vertex vertex;
                vertex.position = at;
                vertex.normal = normal;
                vertex.tangent = (b - a).normalized();
                vertex.bitangentSign = 1.f;
                corners.push_back(vertex);
            }
            for (const std::uint32_t index : {0u, 1u, 2u, 0u, 2u, 3u})
            {
                triangles.push_back(first + index);
            }
        };
        const float x = 0.5f;
        const float y = 0.5f;
        const float z = 0.125f;
        face({-x, -y, z}, {x, -y, z}, {x, y, z}, {-x, y, z});
        face({x, -y, -z}, {-x, -y, -z}, {-x, y, -z}, {x, y, -z});
        face({x, -y, z}, {x, -y, -z}, {x, y, -z}, {x, y, z});
        face({-x, -y, -z}, {-x, -y, z}, {-x, y, z}, {-x, y, -z});
        face({-x, -y, -z}, {x, -y, -z}, {x, -y, z}, {-x, -y, z});
        face({-x, y, z}, {x, y, z}, {x, y, -z}, {-x, y, -z});
        mh::Mesh mesh;
        mesh.setVertices(corners);
        mesh.setIndices(triangles);
        if (!mh::writeMeshBinary(mesh, dir / "panel.mhmesh"))
        {
            result.check(false, "files", "could not write the panel's mesh");
            return result;
        }
    }
    constexpr int kAcross = 12;
    constexpr int kRows = 8;
    constexpr int kWide = 4;
    constexpr int kTall = 3;
    constexpr int kPieces = 16;
    constexpr float kApart = 5.f;
    constexpr float kBetween = 6.f;
    const fs::path scenePath = dir / "field.json";
    {
        std::ofstream out(scenePath, std::ios::binary | std::ios::trunc);
        out << R"({"name": "field", "kind": "world3d", "assets": [
            {"id": "Panel", "type": "mesh", "file": "panel.mhmesh"},
            {"id": "Concrete", "type": "material", "shader": "gbuffer", "albedoColor": [0.62, 0.6, 0.56], "roughness": 0.9},
            {"id": "Inside", "type": "material", "shader": "gbuffer", "albedoColor": [0.75, 0.2, 0.1], "roughness": 0.9}], "nodes": [)";
        for (int row = 0; row < kRows; ++row)
        {
            for (int across = 0; across < kAcross; ++across)
            {
                out << (row + across > 0 ? ",\n" : "") << "{\"name\": \"Wall " << row << "-" << across << "\", \"position\": ["
                    << (static_cast<float>(across) - 0.5f * static_cast<float>(kAcross - 1)) * kApart << ", 0, " << -static_cast<float>(row) * kBetween
                    << "], \"objects\": [{\"type\": \"destructible\", \"fragments\": " << kPieces
                    << ", \"insideMaterial\": \"Inside\", \"rubbleSpeed\": 5, \"warning\": 0, \"maxSpan\": 0}], \"children\": [";
                for (int tall = 0; tall < kTall; ++tall)
                {
                    for (int wide = 0; wide < kWide; ++wide)
                    {
                        out << (tall + wide > 0 ? ", " : "") << "{\"position\": [" << static_cast<float>(wide) - 0.5f * static_cast<float>(kWide - 1) << ", "
                            << static_cast<float>(tall) + 0.5f << ", 0], \"objects\": [{\"type\": \"mesh\", \"id\": \"Panel\", \"materials\": [\"Concrete\"]}]}";
                    }
                }
                out << "]}";
            }
        }
        out << "]}";
    }
    mh::Scene scene;
    SceneExit guard{&scene, &renderer};
    if (!scene.load(scenePath, renderer, 16.f / 9.f))
    {
        result.check(false, "scene", "the field's scene did not load");
        return result;
    }
    scene.setPhysicsEnabled(true);
    scene.lighting().ambient = {0.25f, 0.25f, 0.25f};
    addSun(scene, true);
    if (mh::Node* sunNode = scene.root().find("Sun"))
    {
        sunNode->setEulerDegrees({-55.f, 25.f, 0.f});
    }
    mh::Camera* camera = addCamera(scene, {0.f, 15.f, 19.f}, 60.f, 300.f);
    if (camera)
    {
        camera->node()->setEulerDegrees({-30.f, 0.f, 0.f});
        camera->setBackground({0.45f, 0.6f, 0.85f});
    }
    mh::Node* ground = scene.createEmptyNode(&scene.root(), "Ground");
    ground->setPosition({0.f, -0.5f, -20.f});
    scene.addCollider(ground)->setHalfExtents({100.f, 0.5f, 100.f});
    mh::Material groundMaterial;
    prepareLit(groundMaterial);
    groundMaterial.setAlbedoColor({0.2f, 0.3f, 0.2f});
    auto box = makeBox(0.f);
    {
        std::vector<std::uint32_t> outward(box->indices(), box->indices() + box->indexCount());
        for (std::size_t at = 0; at + 2 < outward.size(); at += 3)
        {
            std::swap(outward[at + 1], outward[at + 2]);
        }
        box->setIndices(std::move(outward));
    }
    const mh::Matrix4 groundWorld = mh::Matrix4::translation({0.f, -0.5f, -20.f}) * mh::Matrix4::scale({200.f, 1.f, 200.f});
    session->onDraw = [&]() { renderer.drawMesh(*box, groundMaterial, groundWorld, 0, box->indexCount()); };
    std::vector<mh::Destructible*> walls;
    for (const auto& child : scene.root().children())
    {
        for (const auto& object : child->objects())
        {
            if (mh::Destructible* found = object ? object->asDestructible() : nullptr)
            {
                walls.push_back(found);
            }
        }
    }
    const auto shoot = [&](mh::Image& shot, const char* name) {
        const bool wanted = renderer.requestPresentedCapture();
        session->frame(scene, kDt, true, nullptr);
        const bool taken = wanted && renderer.takePresentedCapture(shot) && !shot.empty();
        const char* dump = std::getenv("MH_BENCH_DUMP");
        if (dump && taken)
        {
            const fs::path file = fs::path(dump) /
                (std::string(session->rendererName()) + "-t59-" + name + "-" + std::to_string(shot.width) + "x" + std::to_string(shot.height) + ".rgba");
            if (std::FILE* out = std::fopen(file.string().c_str(), "wb"))
            {
                std::fwrite(shot.pixels.data(), 1, shot.pixels.size(), out);
                std::fclose(out);
            }
        }
        return taken;
    };
    // The share of a band of the picture (rows in hundredths) that is of the inside's red.
    const auto redIn = [](const mh::Image& shot, int y0, int y1) {
        std::size_t reds = 0;
        std::size_t count = 0;
        for (int y = shot.height * y0 / 100; y < shot.height * y1 / 100; ++y)
        {
            for (int x = 0; x < shot.width; ++x)
            {
                const std::uint8_t* pixel = &shot.pixels[(static_cast<std::size_t>(y) * shot.width + x) * 4];
                reds += static_cast<int>(pixel[0]) - std::max(static_cast<int>(pixel[1]), static_cast<int>(pixel[2])) > 35 ? 1 : 0;
                ++count;
            }
        }
        return count > 0 ? static_cast<float>(reds) / static_cast<float>(count) : 0.f;
    };
    const auto apart = [](const mh::Image& a, const mh::Image& b) {
        if (a.width != b.width || a.height != b.height || a.pixels.size() != b.pixels.size() || a.pixels.empty())
        {
            return 255.f;
        }
        double sum = 0.0;
        for (std::size_t i = 0; i < a.pixels.size(); ++i)
        {
            sum += (i % 4) == 3 ? 0.0 : std::abs(static_cast<int>(a.pixels[i]) - static_cast<int>(b.pixels[i]));
        }
        return static_cast<float>(sum / (static_cast<double>(a.pixels.size()) * 0.75));
    };

    for (int i = 0; i < 20; ++i)
    {
        session->frame(scene, kDt, true, nullptr);
    }
    int blocks = 0;
    for (mh::Destructible* wall : walls)
    {
        blocks += wall->built() ? wall->blockCount() : 0;
    }
    mh::Image standing;
    bool taken = shoot(standing, "standing");
    const float standingRed = taken ? redIn(standing, 0, 100) : 1.f;
    result.check(
        taken && static_cast<int>(walls.size()) == kAcross * kRows && blocks == kAcross * kRows * kWide * kTall && standingRed < 0.0005f,
        "standing",
        std::to_string(walls.size()) + " walls of " + std::to_string(blocks) + " panels stand; none of the picture is of their inside's red (" +
            num(standingRed * 100.f) + " %)");
    mh::Rubble& rubble = scene.rubble();
    mh::GpuCompute* compute = renderer.compute();
    const bool programs = compute && compute->program("rubble_spawn") != 0 && compute->program("rubble_step") != 0;
    // Every wall is blown from before it, a row every four frames.
    int broken = 0;
    float worstBlast = 0.f;
    for (int row = 0; row < kRows; ++row)
    {
        for (int across = 0; across < kAcross; ++across)
        {
            const float x = (static_cast<float>(across) - 0.5f * static_cast<float>(kAcross - 1)) * kApart;
            broken += scene.damage({x, 1.4f, -static_cast<float>(row) * kBetween + 0.7f}, 4.f, 1000.f);
        }
        for (int i = 0; i < 4; ++i)
        {
            worstBlast = std::max(worstBlast, session->frame(scene, kDt, true, nullptr).wallMs);
        }
    }
    // A third of a second after the last row went: its pieces are in the air.
    std::vector<float> walls3;
    std::uint32_t flyingDraws = 0;
    for (int i = 0; i < 20; ++i)
    {
        const FrameSample sample = session->frame(scene, kDt, true, nullptr);
        walls3.push_back(sample.wallMs);
        flyingDraws = std::max(flyingDraws, sample.drawCalls);
    }
    mh::Image flying;
    taken = shoot(flying, "flying");
    const float flyingMs = medianOf(walls3);
    result.extra["flyingMs"] = flyingMs;
    result.extra["flyingDraws"] = static_cast<float>(flyingDraws);
    const std::uint64_t begun = rubble.spawned();
    result.check(
        (!compute || programs) && broken == blocks && begun == static_cast<std::uint64_t>(blocks) * kPieces && rubble.shapeCount() == kPieces &&
            rubble.placesTaken() <= rubble.capacity() && rubble.waiting() == 0 && flyingDraws < 400u,
        "blown",
        std::to_string(broken) + " panels broke into " + std::to_string(begun) + " pieces of " + std::to_string(rubble.shapeCount()) +
            " shapes, in " + std::to_string(rubble.placesTaken()) + " places of " + std::to_string(rubble.capacity()) + "; a frame with them in the air is " +
            num(flyingMs) + " ms in " + std::to_string(flyingDraws) + " draws, the worst of the blast " + num(worstBlast) + " ms");
    // Twelve seconds more and every piece lies.
    for (int i = 0; i < 780; ++i)
    {
        session->frame(scene, kDt, true, nullptr);
    }
    mh::Image settled;
    mh::Image later;
    taken = taken && shoot(settled, "settled");
    std::vector<float> rest;
    std::uint32_t restDraws = 0;
    for (int i = 0; i < 40; ++i)
    {
        const FrameSample sample = session->frame(scene, kDt, true, nullptr);
        rest.push_back(sample.wallMs);
        restDraws = std::max(restDraws, sample.drawCalls);
    }
    taken = taken && shoot(later, "later");
    const float restMs = medianOf(rest);
    result.extra["restMs"] = restMs;
    // Over the horizon, the far half of the field and the near half.
    const float flyingRed = taken ? redIn(flying, 20, 100) : 0.f;
    const float settledRed = taken ? redIn(settled, 20, 100) : 0.f;
    const float settledSky = taken ? redIn(settled, 0, 8) : 1.f;
    const float moved = taken ? apart(flying, settled) : 0.f;
    const float still = taken ? apart(settled, later) : 255.f;
    result.extra["settledRed"] = settledRed;
    result.extra["flyingRed"] = flyingRed;
    if (!compute)
    {
        result.check(taken && settledRed < 0.0005f, "rubble", "this renderer does not compute: what broke left nothing");
    }
    else
    {
        result.check(
            taken && flyingRed > 0.01f && settledRed > 0.01f && settledSky < 0.0005f && moved > 0.5f,
            "rubble",
            "the pieces show their inside: " + num(flyingRed * 100.f) + " % of the picture under the sky is red with them in the air and " +
                num(settledRed * 100.f) + " % once they lie, none of the sky (" + num(settledSky * 100.f) + " %); the two pictures are " + num(moved) +
                " of 255 apart");
        result.check(
            taken && still < 0.05f,
            "at rest",
            "forty frames later the picture is " + num(still) + " of 255 from what it was: a frame of rubble at rest is " + num(restMs) + " ms in " +
                std::to_string(restDraws) + " draws");
    }
    session->onDraw = nullptr;
    fs::remove_all(dir, ec);
    return result;
}

// T60: a post broken over one spot. Twenty-four blocks stood one on another, 0.4 m wide, in
// the middle of one cell of the rubble's map of the ground (the map's cells are half a metre
// and begin on a grid of 16 m, so a quarter of a metre from a whole one is the middle of a
// cell), and all of them break at once with nothing to throw their pieces: 384 pieces fall
// on one cell. Rubble does not stand steeper than it heaps at,
// so they have to end as a mound some metres wide and about one high. A heap that looks only
// at the cells round a piece, and not at the piece's own, leaves a tower of fifteen metres.
CaseResult runT60(Session* session)
{
    CaseResult result;
    result.id = "T60";
    if (!needRenderer(session, result))
    {
        return result;
    }
    mh::RenderSystem& renderer = session->renderer();
    if (!renderer.compute())
    {
        result.check(true, "heap", "this renderer does not compute: there is no rubble to heap");
        return result;
    }
    constexpr float kDt = 1.f / 60.f;
    namespace fs = std::filesystem;
    const fs::path dir = fs::temp_directory_path() / "mh-bench-t60";
    std::error_code ec;
    fs::remove_all(dir, ec);
    fs::create_directories(dir, ec);
    constexpr int kBlocks = 24;
    constexpr int kPieces = 16;
    constexpr float kHalf = 0.2f;
    {
        // A block of the post: 0.4 by 1 by 0.4, a solid, about its middle.
        std::vector<mh::Vertex> corners;
        std::vector<std::uint32_t> triangles;
        const auto face = [&](const mh::vector3& a, const mh::vector3& b, const mh::vector3& c, const mh::vector3& d) {
            const std::uint32_t first = static_cast<std::uint32_t>(corners.size());
            const mh::vector3 normal = mh::cross(b - a, c - a).normalized();
            for (const mh::vector3& at : {a, b, c, d})
            {
                mh::Vertex vertex;
                vertex.position = at;
                vertex.normal = normal;
                vertex.tangent = (b - a).normalized();
                vertex.bitangentSign = 1.f;
                corners.push_back(vertex);
            }
            for (const std::uint32_t index : {0u, 1u, 2u, 0u, 2u, 3u})
            {
                triangles.push_back(first + index);
            }
        };
        const float x = kHalf;
        const float y = 0.5f;
        const float z = kHalf;
        face({-x, -y, z}, {x, -y, z}, {x, y, z}, {-x, y, z});
        face({x, -y, -z}, {-x, -y, -z}, {-x, y, -z}, {x, y, -z});
        face({x, -y, z}, {x, -y, -z}, {x, y, -z}, {x, y, z});
        face({-x, -y, -z}, {-x, -y, z}, {-x, y, z}, {-x, y, -z});
        face({-x, -y, -z}, {x, -y, -z}, {x, -y, z}, {-x, -y, z});
        face({-x, y, z}, {x, y, z}, {x, y, -z}, {-x, y, -z});
        mh::Mesh mesh;
        mesh.setVertices(corners);
        mesh.setIndices(triangles);
        mesh.addSubMesh({"", 0, static_cast<std::uint32_t>(triangles.size())});
        if (!mh::writeMeshBinary(mesh, dir / "block.mhmesh"))
        {
            result.check(false, "files", "could not write the block's mesh");
            return result;
        }
    }
    constexpr float kCell = 0.5f;
    constexpr float kAt = 0.25f;
    const fs::path scenePath = dir / "post.json";
    {
        std::ofstream out(scenePath, std::ios::binary | std::ios::trunc);
        out << R"({"name": "post", "kind": "world3d", "assets": [
            {"id": "Block", "type": "mesh", "file": "block.mhmesh"},
            {"id": "Concrete", "type": "material", "shader": "gbuffer", "albedoColor": [0.62, 0.6, 0.56], "roughness": 0.9},
            {"id": "Red", "type": "material", "shader": "gbuffer", "albedoColor": [0.8, 0.15, 0.1], "roughness": 0.9}], "nodes": [)";
        const auto post = [&](const char* name, float x, float z, const char* material) {
            out << "{\"name\": \"" << name << "\", \"position\": [" << x << ", 0, " << z
                << "], \"objects\": [{\"type\": \"destructible\", \"fragments\": " << kPieces
                << ", \"insideMaterial\": \"Red\", \"rubbleSpeed\": 0, \"warning\": 0, \"maxSpan\": 0}], \"children\": [";
            for (int i = 0; i < kBlocks; ++i)
            {
                out << (i > 0 ? ", " : "") << "{\"position\": [0, " << static_cast<float>(i) + 0.5f
                    << ", 0], \"objects\": [{\"type\": \"mesh\", \"id\": \"Block\", \"materials\": [\"" << material << "\"]}]}";
            }
            out << "]}";
        };
        post("Post", kAt, kAt, "Red");
        out << "]}";
    }
    mh::Scene scene;
    SceneExit guard{&scene, &renderer};
    if (!scene.load(scenePath, renderer, 16.f / 9.f))
    {
        result.check(false, "scene", "the post's scene did not load");
        return result;
    }
    scene.setPhysicsEnabled(true);
    scene.lighting().ambient = {0.3f, 0.3f, 0.3f};
    addSun(scene, true);
    if (mh::Node* sunNode = scene.root().find("Sun"))
    {
        sunNode->setEulerDegrees({-55.f, 25.f, 0.f});
    }
    // Level with the ground two metres up and fourteen away: a metre is a known share of
    // the picture where the post stood.
    constexpr float kEye = 2.f;
    constexpr float kAway = 14.f;
    constexpr float kFov = 60.f;
    mh::Camera* camera = addCamera(scene, {kAt, kEye, kAt + kAway}, kFov, 300.f);
    if (camera)
    {
        camera->setBackground({0.45f, 0.6f, 0.85f});
    }
    mh::Node* ground = scene.createEmptyNode(&scene.root(), "Ground");
    ground->setPosition({0.f, -0.5f, 0.f});
    scene.addCollider(ground)->setHalfExtents({100.f, 0.5f, 100.f});
    mh::Material groundMaterial;
    prepareLit(groundMaterial);
    groundMaterial.setAlbedoColor({0.2f, 0.3f, 0.2f});
    auto box = makeBox(0.f);
    {
        std::vector<std::uint32_t> outward(box->indices(), box->indices() + box->indexCount());
        for (std::size_t at = 0; at + 2 < outward.size(); at += 3)
        {
            std::swap(outward[at + 1], outward[at + 2]);
        }
        box->setIndices(std::move(outward));
    }
    const mh::Matrix4 groundWorld = mh::Matrix4::translation({0.f, -0.5f, 0.f}) * mh::Matrix4::scale({200.f, 1.f, 200.f});
    session->onDraw = [&]() { renderer.drawMesh(*box, groundMaterial, groundWorld, 0, box->indexCount()); };
    mh::Destructible* post = nullptr;
    for (const auto& child : scene.root().children())
    {
        for (const auto& object : child->objects())
        {
            post = object && object->asDestructible() ? object->asDestructible() : post;
        }
    }
    for (int i = 0; i < 20; ++i)
    {
        session->frame(scene, kDt, true, nullptr);
    }
    // Where the post is in its cell, from what it says it reaches.
    mh::vector3 postMiddle;
    float postReach = 0.f;
    const bool built = post && post->worldBounds(postMiddle, postReach);
    const float low = built ? std::floor((postMiddle.x - postReach - 20.f) / 16.f) * 16.f : 0.f;
    const float inCell = built ? (postMiddle.x - low) / kCell - std::floor((postMiddle.x - low) / kCell) : 0.f;
    result.check(
        built && post->blockCount() == kBlocks && std::fabs(inCell - 0.5f) < 0.08f,
        "standing",
        "a post of " + std::to_string(built ? post->blockCount() : 0) + " blocks stands " + num(inCell) + " of the way across a cell of the map");
    const int broken = post ? post->damage({kAt, 0.5f * static_cast<float>(kBlocks), kAt}, 3.f * static_cast<float>(kBlocks), 1.0e6f) : 0;
    // The top falls 24 m; twelve seconds after the last piece began, every one lies.
    for (int i = 0; i < 900; ++i)
    {
        session->frame(scene, kDt, true, nullptr);
    }
    mh::Rubble& rubble = scene.rubble();
    mh::Image shot;
    const bool wanted = renderer.requestPresentedCapture();
    session->frame(scene, kDt, true, nullptr);
    const bool taken = wanted && renderer.takePresentedCapture(shot) && !shot.empty();
    if (const char* dump = std::getenv("MH_BENCH_DUMP"); dump && taken)
    {
        const fs::path file = fs::path(dump) /
            (std::string(session->rendererName()) + "-t60-heap-" + std::to_string(shot.width) + "x" + std::to_string(shot.height) + ".rgba");
        if (std::FILE* out = std::fopen(file.string().c_str(), "wb"))
        {
            std::fwrite(shot.pixels.data(), 1, shot.pixels.size(), out);
            std::fclose(out);
        }
    }
    // The heap is what is red in the picture: its highest row and its widest reach.
    int top = -1;
    int left = taken ? shot.width : 0;
    int right = -1;
    std::size_t reds = 0;
    for (int y = 0; taken && y < shot.height; ++y)
    {
        int inRow = 0;
        for (int x = 0; x < shot.width; ++x)
        {
            const std::uint8_t* pixel = &shot.pixels[(static_cast<std::size_t>(y) * shot.width + x) * 4];
            if (static_cast<int>(pixel[0]) - std::max(static_cast<int>(pixel[1]), static_cast<int>(pixel[2])) > 35)
            {
                ++inRow;
                left = std::min(left, x);
                right = std::max(right, x);
            }
        }
        reds += static_cast<std::size_t>(inRow);
        if (top < 0 && inRow >= 3)
        {
            top = y;
        }
    }
    const float metresTall = 2.f * std::tan(kFov * 0.5f * 3.14159265f / 180.f) * kAway;
    const float height = taken && top >= 0 ? kEye - (static_cast<float>(top) / static_cast<float>(shot.height) - 0.5f) * metresTall : 0.f;
    const float width = taken && right >= left ? static_cast<float>(right - left + 1) / static_cast<float>(shot.height) * metresTall : 0.f;
    result.extra["heapHeight"] = height;
    result.extra["heapWidth"] = width;
    result.check(
        taken && broken == kBlocks && rubble.spawned() == static_cast<std::uint64_t>(kBlocks) * kPieces && reds > 200 && height < 3.f && width > 2.f,
        "heap",
        std::to_string(broken) + " blocks broke into " + std::to_string(rubble.spawned()) + " pieces over one cell: they lie " + num(height) +
            " m high and " + num(width) + " m wide");
    session->onDraw = nullptr;
    fs::remove_all(dir, ec);
    return result;
}

// T61: a camera on a screen. The camera the picture is taken through looks at a monitor,
// a quad of 4 m by 2.25 m six metres away, against a green background. The monitor carries a
// CameraScreen of a second camera a kilometre away, which sees a red box up and to the left
// of the middle of its view against a blue background. So the monitor, which is the middle
// third of the picture, has to be blue with a red patch in its upper left quarter, and what
// is round it green. Then the cost: the same frame with the screen drawing and with it off.
CaseResult runT61(Session* session)
{
    CaseResult result;
    result.id = "T61";
    if (!needRenderer(session, result))
    {
        return result;
    }
    mh::RenderSystem& renderer = session->renderer();
    constexpr float kDt = 1.f / 60.f;
    mh::Scene scene;
    SceneExit guard{&scene, &renderer};
    scene.lighting().ambient = {1.f, 1.f, 1.f};
    const auto cameraOf = [](mh::Node* node) {
        mh::Camera* camera = nullptr;
        for (const auto& object : node->objects())
        {
            camera = object && object->asCamera() ? object->asCamera() : camera;
        }
        return camera;
    };
    constexpr float kFov = 60.f;
    constexpr float kAway = 6.f;
    mh::Camera* eye = addCamera(scene, {0.f, 0.f, kAway}, kFov, 100.f);
    mh::Node* spyNode = scene.createCameraNode(&scene.root(), "Spy");
    spyNode->setPosition({1000.f, 0.f, kAway});
    mh::Camera* spy = cameraOf(spyNode);
    if (!eye || !spy)
    {
        result.check(false, "scene", "the cameras could not be made");
        return result;
    }
    eye->setBackground({0.1f, 0.6f, 0.1f});
    spy->setPerspective(kFov, 16.f / 9.f, 0.1f, 100.f);
    spy->setBackground({0.1f, 0.1f, 0.8f});
    // Never the one the game is seen through.
    spy->setEnabled(false);

    // The monitor: a quad facing the camera, its picture's first row along its top edge.
    mh::Mesh quad;
    {
        std::vector<mh::Vertex> corners(4);
        const float x = 2.f;
        const float y = 1.125f;
        const mh::vector3 places[4] = {{-x, y, 0.f}, {-x, -y, 0.f}, {x, -y, 0.f}, {x, y, 0.f}};
        const mh::vector2 coords[4] = {{0.f, 0.f}, {0.f, 1.f}, {1.f, 1.f}, {1.f, 0.f}};
        for (int i = 0; i < 4; ++i)
        {
            corners[static_cast<std::size_t>(i)].position = places[i];
            corners[static_cast<std::size_t>(i)].texCoord = coords[i];
            corners[static_cast<std::size_t>(i)].normal = {0.f, 0.f, 1.f};
            corners[static_cast<std::size_t>(i)].tangent = {1.f, 0.f, 0.f};
        }
        quad.setVertices(std::move(corners));
        quad.setIndices({0, 1, 2, 0, 2, 3});
        quad.addSubMesh({"", 0, 6});
    }
    mh::Material glass;
    prepareLit(glass);
    glass.setRoughness(1.f);
    mh::Node* monitor = scene.createEmptyNode(&scene.root(), "Monitor");
    {
        auto drawn = std::make_unique<mh::GameObject>();
        drawn->setMesh(&quad);
        drawn->addMaterial(&glass);
        monitor->attach(std::move(drawn));
    }
    mh::CameraScreen* screen = scene.addCameraScreen(monitor);
    screen->setCamera("Spy");
    screen->setSize(480, 270);

    // What the second camera sees: a red box, up and to the left of the middle.
    mh::Material red;
    prepareLit(red);
    red.setAlbedoColor({0.9f, 0.05f, 0.05f});
    red.setRoughness(1.f);
    auto box = makeBox(0.f);
    {
        std::vector<std::uint32_t> outward(box->indices(), box->indices() + box->indexCount());
        for (std::size_t at = 0; at + 2 < outward.size(); at += 3)
        {
            std::swap(outward[at + 1], outward[at + 2]);
        }
        box->setIndices(std::move(outward));
    }
    const mh::Matrix4 boxWorld = mh::Matrix4::translation({1000.f - 2.f, 1.2f, 0.f}) * mh::Matrix4::scale({1.5f, 1.5f, 1.5f});
    session->onDraw = [&]() { renderer.drawMesh(*box, red, boxWorld, 0, box->indexCount()); };

    for (int i = 0; i < 12; ++i)
    {
        session->frame(scene, kDt, true, nullptr);
    }
    result.check(
        screen->pictureCount() >= 8 && screen->texture() != nullptr && glass.albedo() == screen->texture(),
        "pictures",
        "the screen was given " + std::to_string(screen->pictureCount()) + " pictures in 12 frames and its material shows them");

    mh::Image shot;
    bool taken = false;
    const auto shoot = [&]() {
        const bool wanted = renderer.requestPresentedCapture();
        session->frame(scene, kDt, true, nullptr);
        taken = wanted && renderer.takePresentedCapture(shot) && !shot.empty();
    };
    shoot();
    if (const char* dump = std::getenv("MH_BENCH_DUMP"); dump && taken)
    {
        const std::filesystem::path file = std::filesystem::path(dump) /
            (std::string(session->rendererName()) + "-t61-screen-" + std::to_string(shot.width) + "x" + std::to_string(shot.height) + ".rgba");
        if (std::FILE* out = std::fopen(file.string().c_str(), "wb"))
        {
            std::fwrite(shot.pixels.data(), 1, shot.pixels.size(), out);
            std::fclose(out);
        }
    }
    // Where the monitor is in the picture, and which of the three colours leads at a place
    // of it given from its top left corner (0 to 1 each way). 'r', 'g', 'b', or '?'.
    const float tall = 2.f * std::tan(kFov * 0.5f * 3.14159265f / 180.f) * kAway;
    const float shareY = 2.25f / tall;
    const float shareX = 4.f / (tall * (taken ? static_cast<float>(shot.width) / static_cast<float>(shot.height) : 16.f / 9.f));
    const auto leads = [&](float u, float v, bool onMonitor) -> char {
        if (!taken)
        {
            return '?';
        }
        const float x = onMonitor ? 0.5f + (u - 0.5f) * shareX : u;
        const float y = onMonitor ? 0.5f + (v - 0.5f) * shareY : v;
        const int px = std::clamp(static_cast<int>(x * static_cast<float>(shot.width)), 0, shot.width - 1);
        const int py = std::clamp(static_cast<int>(y * static_cast<float>(shot.height)), 0, shot.height - 1);
        int sum[3] = {0, 0, 0};
        for (int dy = -2; dy <= 2; ++dy)
        {
            for (int dx = -2; dx <= 2; ++dx)
            {
                const int sx = std::clamp(px + dx, 0, shot.width - 1);
                const int sy = std::clamp(py + dy, 0, shot.height - 1);
                const std::uint8_t* pixel = &shot.pixels[(static_cast<std::size_t>(sy) * static_cast<std::size_t>(shot.width) + static_cast<std::size_t>(sx)) * 4u];
                sum[0] += pixel[0];
                sum[1] += pixel[1];
                sum[2] += pixel[2];
            }
        }
        const int most = std::max({sum[0], sum[1], sum[2]});
        const int next = sum[0] + sum[1] + sum[2] - most - std::min({sum[0], sum[1], sum[2]});
        if (most < 25 * 40 || most - next < 25 * 25)
        {
            return '?';
        }
        return most == sum[0] ? 'r' : (most == sum[1] ? 'g' : 'b');
    };
    // The box: 2 m left and 1.2 m up of the middle of a view 12.3 m by 6.9 m, 1.5 m across.
    std::string seen;
    seen += leads(0.34f, 0.33f, true);
    seen += leads(0.85f, 0.2f, true);
    seen += leads(0.85f, 0.85f, true);
    seen += leads(0.2f, 0.85f, true);
    seen += leads(0.66f, 0.67f, true);
    seen += leads(0.34f, 0.67f, true);
    seen += leads(0.66f, 0.33f, true);
    std::string round;
    round += leads(0.1f, 0.1f, false);
    round += leads(0.9f, 0.1f, false);
    round += leads(0.1f, 0.9f, false);
    round += leads(0.9f, 0.9f, false);
    round += leads(0.5f, 0.08f, false);
    result.check(
        taken && seen == "rbbbbbb" && round == "ggggg",
        "picture",
        "on the monitor, at the box and at six places off it: " + seen + " (rbbbbbb); round the monitor: " + round + " (ggggg)");

    // The same with temporal anti-aliasing on, whose jitter and resolve the frames drawn for
    // the screen take no part in.
    {
        const mh::AntiAliasing before = renderer.antiAliasing();
        renderer.setAntiAliasing(mh::AntiAliasing::Taa);
        for (int i = 0; i < 16; ++i)
        {
            session->frame(scene, kDt, true, nullptr);
        }
        shoot();
        std::string held;
        held += leads(0.34f, 0.33f, true);
        held += leads(0.85f, 0.2f, true);
        held += leads(0.2f, 0.85f, true);
        held += leads(0.1f, 0.1f, false);
        held += leads(0.9f, 0.1f, false);
        held += leads(0.1f, 0.9f, false);
        held += leads(0.9f, 0.9f, false);
        result.check(
            taken && held == "rbbgggg",
            "history",
            "with temporal anti-aliasing on, at the box, at two places of the monitor and at the picture's four corners: " + held +
                " (rbbgggg)");
        renderer.setAntiAliasing(before);
        for (int i = 0; i < 4; ++i)
        {
            session->frame(scene, kDt, true, nullptr);
        }
    }

    // The camera that draws for the screen takes the screen's shape, and the one the
    // picture is taken through keeps the window's.
    {
        const mh::Matrix4 spyShape = spy->projectionMatrix();
        const mh::Matrix4 eyeShape = eye->projectionMatrix();
        const float window = taken ? static_cast<float>(shot.width) / static_cast<float>(shot.height) : 0.f;
        result.check(
            std::fabs(spyShape.m[5] / spyShape.m[0] - 16.f / 9.f) < 0.01f && std::fabs(eyeShape.m[5] / eyeShape.m[0] - window) < 0.01f,
            "shapes",
            "the screen's camera draws " + num(spyShape.m[5] / spyShape.m[0]) + " wide for one high, the window's " + num(eyeShape.m[5] / eyeShape.m[0]));
    }

    // What it costs: a frame of the scene more for each picture.
    const auto median = [&](int frames) {
        std::vector<float> times;
        for (int i = 0; i < frames; ++i)
        {
            times.push_back(session->frame(scene, kDt, true, nullptr).wallMs);
        }
        return medianOf(times);
    };
    const float with = median(60);
    monitor->setActive(false);
    session->frame(scene, kDt, true, nullptr);
    const float without = median(60);
    monitor->setActive(true);
    screen->setEvery(4);
    session->frame(scene, kDt, true, nullptr);
    const float everyFourth = median(60);
    result.extra["frameMsWithScreen"] = with;
    result.extra["frameMsWithout"] = without;
    result.extra["frameMsEveryFourth"] = everyFourth;
    result.check(
        with > 0.f && without > 0.f,
        "cost",
        "a frame takes " + num(with) + " ms with the screen drawing every frame, " + num(everyFourth) + " ms (median) drawing every fourth, and " +
            num(without) + " ms with it off");

    // What the GPU reads back for the game (the round of a swarm, the level of a liquid, the
    // pages of virtual geometry) arrives though a frame is drawn for a screen now and then.
    // Asked for just before a frame that draws one picture and then none for a long while,
    // it is recorded in the screen's frame, and is there some frames later: as many as a
    // readback takes on this renderer with no screen at all (one or two, or some thirty
    // where the copy is mapped when the device gets round to it), not hundreds.
    if (mh::GpuCompute* compute = renderer.compute())
    {
        const std::uint32_t buffer = compute->createBuffer(64);
        const std::uint32_t words[4] = {0x1234u, 0xbeefu, 7u, 42u};
        compute->writeBuffer(buffer, 0, words, sizeof(words));
        screen->setEvery(1);
        session->frame(scene, kDt, true, nullptr);
        session->frame(scene, kDt, true, nullptr);
        screen->setEvery(600);
        const std::uint32_t pictures = screen->pictureCount();
        const std::uint32_t ticket = compute->requestReadback(buffer, 0, sizeof(words));
        std::uint32_t back[4] = {0u, 0u, 0u, 0u};
        int arrived = -1;
        for (int i = 0; i < 120 && arrived < 0; ++i)
        {
            session->frame(scene, kDt, true, nullptr);
            if (compute->takeReadback(ticket, back, sizeof(back)))
            {
                arrived = i + 1;
            }
        }
        result.extra["readbackFrames"] = static_cast<float>(arrived);
        result.check(
            buffer != 0 && ticket != 0 && screen->pictureCount() == pictures + 1 && arrived > 0 && back[1] == 0xbeefu && back[3] == 42u,
            "readback",
            arrived > 0 ? "what was asked of the GPU before a frame drawn for the screen came back " + std::to_string(arrived) + " frames later"
                        : std::string("what was asked of the GPU before a frame drawn for the screen had not come back 120 frames later"));
        compute->destroyBuffer(buffer);
        screen->setEvery(1);
    }
    session->onDraw = nullptr;
    return result;
}

// T62: a terrain painted and sculpted, seen from straight above. The ground is flat, 64 m
// across, and its four layers are plain colours: grass green, dirt red, rock blue, snow
// white. A disc of rock, one of dirt and one of snow are painted on three quarters of it,
// half a coat of dirt on a fourth place, and a steep mound is raised in the middle. So the
// picture has to be blue, red and white where the discs are, green where nothing was done,
// part red and part green under the half coat, and the mound green on top (a flat terrain
// has no height to blend by, so no snow) with blue flanks (rock by their slope). Across the
// hard rim of a disc of snow the ground goes from green to white and through no other
// layer. Under a material that is not a terrain's the paint tints nothing. With the edits
// cleared it is all green.
CaseResult runT62(Session* session)
{
    CaseResult result;
    result.id = "T62";
    if (!needRenderer(session, result))
    {
        return result;
    }
    mh::RenderSystem& renderer = session->renderer();
    constexpr float kDt = 1.f / 60.f;
    // A scene file with a terrain in it, and beside it the pictures a terrain's layers are by
    // default: each one plain colour.
    namespace fs = std::filesystem;
    const fs::path dir = fs::temp_directory_path() / "mh-bench-t62";
    std::error_code ec;
    fs::remove_all(dir, ec);
    fs::create_directories(dir / "terrain", ec);
    const auto solid = [&](const char* file, std::uint8_t r, std::uint8_t g, std::uint8_t b) {
        mh::Image image;
        image.width = 4;
        image.height = 4;
        image.format = mh::PixelFormat::RGBA8Srgb;
        for (int i = 0; i < 16; ++i)
        {
            image.pixels.insert(image.pixels.end(), {r, g, b, 255});
        }
        return mh::saveImage(dir / "terrain" / file, image);
    };
    const bool written = solid("grass_albedo.png", 30, 200, 30) && solid("dirt_albedo.png", 210, 30, 30) &&
                         solid("rock_albedo.png", 30, 30, 220) && solid("snow_albedo.png", 235, 235, 235);
    const fs::path scenePath = dir / "ground.json";
    {
        std::ofstream out(scenePath, std::ios::binary | std::ios::trunc);
        out << R"({"name": "ground", "kind": "world3d", "assets": [
            {"id": "terrain_layered", "type": "material", "shader": "gbuffer_terrain", "albedoColor": [1, 1, 1], "roughness": 1},
            {"id": "Plain", "type": "material", "shader": "gbuffer", "albedoColor": [0.8, 0.7, 0.2], "roughness": 1}],
            "nodes": [{"name": "Terrain", "position": [-32, 0, -32], "objects": [
                {"type": "terrain", "resolution": 129, "mapSize": 64, "maxHeight": 0, "seed": 3, "material": "terrain_layered"}]}]})";
    }
    // A slab ten metres across that is not the terrain's: grey in its vertices, whole in alpha.
    mh::Mesh slab;
    {
        std::vector<mh::Vertex> corners(4);
        const float places[4][2] = {{-5.f, -5.f}, {5.f, -5.f}, {5.f, 5.f}, {-5.f, 5.f}};
        for (int i = 0; i < 4; ++i)
        {
            corners[static_cast<std::size_t>(i)].position = {places[i][0], 0.f, places[i][1]};
            corners[static_cast<std::size_t>(i)].texCoord = {places[i][0] * 0.1f + 0.5f, places[i][1] * 0.1f + 0.5f};
            corners[static_cast<std::size_t>(i)].normal = {0.f, 1.f, 0.f};
            corners[static_cast<std::size_t>(i)].tangent = {1.f, 0.f, 0.f};
            corners[static_cast<std::size_t>(i)].color = {0.3f, 0.3f, 0.3f};
        }
        slab.setVertices(corners);
        // Both ways round: whichever the renderer takes for its front.
        slab.setIndices({0, 1, 2, 0, 2, 3, 0, 2, 1, 0, 3, 2});
    }
    mh::Scene scene;
    SceneExit guard{&scene, &renderer};
    if (!written || !scene.load(scenePath, renderer, 16.f / 9.f))
    {
        result.check(false, "scene", "the terrain's scene did not load");
        return result;
    }
    scene.lighting().ambient = {1.f, 1.f, 1.f};
    mh::Node* ground = scene.root().find("Terrain");
    mh::Terrain* terrain = nullptr;
    for (const auto& object : ground ? ground->objects() : scene.root().objects())
    {
        terrain = object && object->asTerrain() ? object->asTerrain() : terrain;
    }
    if (!terrain)
    {
        result.check(false, "scene", "the scene has no terrain");
        return result;
    }

    // Straight down from 60 m: the world's +X is to the right of the picture and its -Z up.
    constexpr float kFov = 60.f;
    constexpr float kHigh = 60.f;
    mh::Camera* eye = addCamera(scene, {0.f, kHigh, 0.f}, kFov, 200.f);
    if (!eye || !eye->node())
    {
        result.check(false, "scene", "the camera could not be made");
        return result;
    }
    eye->node()->setEulerDegrees({-90.f, 0.f, 0.f});
    eye->setBackground({0.f, 0.f, 0.f});

    mh::Image shot;
    bool taken = false;
    const auto shoot = [&](const char* name) {
        for (int i = 0; i < 6; ++i)
        {
            session->frame(scene, kDt, true, nullptr);
        }
        const bool wanted = renderer.requestPresentedCapture();
        session->frame(scene, kDt, true, nullptr);
        taken = wanted && renderer.takePresentedCapture(shot) && !shot.empty();
        if (const char* dump = std::getenv("MH_BENCH_DUMP"); dump && taken)
        {
            const std::filesystem::path file = std::filesystem::path(dump) /
                (std::string(session->rendererName()) + "-t62-" + name + "-" + std::to_string(shot.width) + "x" + std::to_string(shot.height) + ".rgba");
            if (std::FILE* out = std::fopen(file.string().c_str(), "wb"))
            {
                std::fwrite(shot.pixels.data(), 1, shot.pixels.size(), out);
                std::fclose(out);
            }
        }
    };
    // The colour of the picture where a place of the terrain's own space is seen (the ground
    // there being `up` metres high): the mean of a few pixels.
    const float tall = 2.f * std::tan(kFov * 0.5f * 3.14159265f / 180.f);
    const auto colourAt = [&](float x, float z, float up, int rgb[3]) {
        rgb[0] = rgb[1] = rgb[2] = 0;
        if (!taken)
        {
            return;
        }
        const float away = kHigh - up;
        const float u = 0.5f + (x - 32.f) / (tall * away) * static_cast<float>(shot.height) / static_cast<float>(shot.width);
        const float v = 0.5f + (z - 32.f) / (tall * away);
        const int px = std::clamp(static_cast<int>(u * static_cast<float>(shot.width)), 2, shot.width - 3);
        const int py = std::clamp(static_cast<int>(v * static_cast<float>(shot.height)), 2, shot.height - 3);
        for (int dy = -2; dy <= 2; ++dy)
        {
            for (int dx = -2; dx <= 2; ++dx)
            {
                const std::uint8_t* pixel = &shot.pixels[(static_cast<std::size_t>(py + dy) * static_cast<std::size_t>(shot.width) + static_cast<std::size_t>(px + dx)) * 4u];
                rgb[0] += pixel[0];
                rgb[1] += pixel[1];
                rgb[2] += pixel[2];
            }
        }
        rgb[0] /= 25;
        rgb[1] /= 25;
        rgb[2] /= 25;
    };
    // 'g', 'r', 'b' for the layer that shows, 'w' for snow, 'm' for red and green together.
    const auto shows = [&](float x, float z, float up) -> char {
        int c[3];
        colourAt(x, z, up, c);
        const int most = std::max({c[0], c[1], c[2]});
        const int least = std::min({c[0], c[1], c[2]});
        if (most < 40)
        {
            return '?';
        }
        if (least > 150 && most - least < 40)
        {
            return 'w';
        }
        if (c[0] > 70 && c[1] > 70 && c[2] < c[0] - 30 && c[2] < c[1] - 30)
        {
            return 'm';
        }
        if (most - (c[0] + c[1] + c[2] - most - least) < 40)
        {
            return '?';
        }
        return most == c[0] ? 'r' : (most == c[1] ? 'g' : 'b');
    };

    shoot("plain");
    std::string plain;
    plain += shows(16.f, 16.f, 0.f);
    plain += shows(48.f, 16.f, 0.f);
    plain += shows(16.f, 48.f, 0.f);
    plain += shows(48.f, 48.f, 0.f);
    plain += shows(32.f, 32.f, 0.f);
    result.check(taken && plain == "ggggg", "plain", "before any edit, at five places of the ground: " + plain + " (ggggg)");

    // The last one a disc of snow with a hard rim, 5 m round (54, 54).
    const bool painted = terrain->paint(2, 16.f, 16.f, 8.f, 1.f, 0.3f) && terrain->paint(1, 48.f, 16.f, 8.f, 1.f, 0.3f) &&
                         terrain->paint(3, 16.f, 48.f, 8.f, 1.f, 0.3f) && terrain->paint(1, 32.f, 10.f, 4.f, 0.5f, 0.f) &&
                         terrain->paint(3, 54.f, 54.f, 5.f, 1.f, 0.f);
    // Twelve metres up over four across: its flanks are far steeper than rock begins at.
    const bool raised = terrain->sculpt(mh::TerrainSculpt::Raise, 32.f, 32.f, 6.f, 12.f, 0.7f);
    terrain->rebuildCollider();
    shoot("edited");
    std::string edited;
    edited += shows(16.f, 16.f, 0.f);
    edited += shows(48.f, 16.f, 0.f);
    edited += shows(16.f, 48.f, 0.f);
    edited += shows(48.f, 48.f, 0.f);
    edited += shows(32.f, 10.f, 0.f);
    edited += shows(32.f, 32.f, 12.f);
    // Past a disc's rim, and between two discs: the ground as it was.
    edited += shows(16.f, 27.f, 0.f);
    edited += shows(32.f, 20.f, 0.f);
    // The mound's flank: how much of a ring half way down it is rock.
    int flank = 0;
    for (int i = 0; i < 16; ++i)
    {
        const float angle = static_cast<float>(i) * 6.2831853f / 16.f;
        float height = 0.f;
        const float x = 32.f + std::cos(angle) * 3.9f;
        const float z = 32.f + std::sin(angle) * 3.9f;
        terrain->heightAt(x, z, height);
        flank += shows(x, z, height) == 'b' ? 1 : 0;
    }
    result.extra["flankRock"] = static_cast<float>(flank);
    result.check(
        taken && painted && raised && edited == "brwgmggg" && flank >= 12,
        "edited",
        "painted rock, dirt, snow, nothing, half a coat of dirt, the mound's top, and two places past the discs: " + edited +
            " (brwgmggg); " + std::to_string(flank) + " of 16 places round the mound's flank are rock");

    // Across the hard rim of the disc of snow, from grass to snow: every colour on the way
    // is between the two, as much red as blue. Another layer on the way would show as less
    // green than either has, or as one of red and blue over the other.
    {
        int outside[3];
        int inside[3];
        colourAt(45.f, 54.f, 0.f, outside);
        colourAt(53.f, 54.f, 0.f, inside);
        int leastGreen = 255;
        int skew = 0;
        for (float x = 47.5f; x <= 50.5f; x += 0.05f)
        {
            int c[3];
            colourAt(x, 54.f, 0.f, c);
            leastGreen = std::min(leastGreen, c[1]);
            skew = std::max(skew, std::abs(c[0] - c[2]));
        }
        result.extra["rimLeastGreen"] = static_cast<float>(leastGreen);
        result.extra["rimSkew"] = static_cast<float>(skew);
        result.check(
            taken && shows(45.f, 54.f, 0.f) == 'g' && shows(53.f, 54.f, 0.f) == 'w' && leastGreen >= std::min(outside[1], inside[1]) - 12 && skew < 25,
            "rim",
            "across the hard rim of a disc of snow the green is never under " + std::to_string(leastGreen) + " (grass " + std::to_string(outside[1]) +
                ", snow " + std::to_string(inside[1]) + ") and red and blue differ by " + std::to_string(skew) + " at most");
    }

    // Under a material that is not a terrain's, the paint is kept and tints nothing: the
    // painted places are of the colour of the place nobody painted.
    {
        terrain->setMaterialId("Plain");
        terrain->setMaterial(scene.material("Plain"));
        terrain->regenerate();
        shoot("plain-material");
        int base[3];
        colourAt(48.f, 48.f, 0.f, base);
        int worst = 0;
        const float places[5][2] = {{16.f, 16.f}, {48.f, 16.f}, {16.f, 48.f}, {54.f, 54.f}, {32.f, 10.f}};
        for (const auto& place : places)
        {
            int c[3];
            colourAt(place[0], place[1], 0.f, c);
            worst = std::max({worst, std::abs(c[0] - base[0]), std::abs(c[1] - base[1]), std::abs(c[2] - base[2])});
        }
        result.extra["plainWorst"] = static_cast<float>(worst);
        result.check(
            taken && terrain->painted() && base[0] + base[1] + base[2] > 120 && worst < 20,
            "plain material",
            "under a material that is not a terrain's the five painted places differ from an unpainted one by " + std::to_string(worst) +
                " of 255 at most (it is " + std::to_string(base[0]) + ", " + std::to_string(base[1]) + ", " + std::to_string(base[2]) + ")");
        terrain->setMaterialId("terrain_layered");
        terrain->setMaterial(scene.material("terrain_layered"));
        terrain->regenerate();
        shoot("layered-again");
        result.check(
            taken && shows(16.f, 16.f, 0.f) == 'b' && shows(16.f, 48.f, 0.f) == 'w' && shows(48.f, 48.f, 0.f) == 'g',
            "layered again",
            std::string("with the terrain's material back the paint shows again: ") + shows(16.f, 16.f, 0.f) + shows(16.f, 48.f, 0.f) + shows(48.f, 48.f, 0.f) + " (bwg)");
    }

    terrain->clearPaint();
    terrain->clearSculpt();
    shoot("cleared");
    std::string cleared;
    cleared += shows(16.f, 16.f, 0.f);
    cleared += shows(48.f, 16.f, 0.f);
    cleared += shows(16.f, 48.f, 0.f);
    cleared += shows(32.f, 10.f, 0.f);
    cleared += shows(32.f, 32.f, 0.f);
    result.check(taken && cleared == "ggggg", "cleared", "with the edits cleared, at five places: " + cleared + " (ggggg)");

    // A mesh that is not a terrain's, with a colour of its own in its vertices and whole in
    // alpha, under the terrain's material: its colour is no paint, and it is drawn by its
    // height and its slope as the ground is. It lies flat a metre over a disc of snow: grass.
    {
        const bool snowed = terrain->paint(3, 48.f, 48.f, 8.f, 1.f, 0.f);
        mh::GameObject* drawn = nullptr;
        for (const auto& object : ground->objects())
        {
            drawn = object && object->asGameObject() ? object->asGameObject() : drawn;
        }
        mh::Material* layered = drawn && !drawn->materials().empty() ? drawn->material(0) : nullptr;
        mh::Node* holder = nullptr;
        if (layered)
        {
            addMesh(scene, &slab, *layered, {16.f, 1.f, 16.f});
            holder = scene.root().children().back().get();
        }
        shoot("coloured-mesh");
        const char over = shows(48.f, 48.f, 1.f);
        const char beside = shows(54.5f, 48.f, 0.f);
        result.check(
            taken && snowed && holder && over == 'g' && beside == 'w',
            "coloured mesh",
            std::string("a slab that is grey in its vertices, under the terrain's material over a disc of snow, shows ") + over +
                " (g), and the snow beside it " + beside + " (w)");
        if (holder)
        {
            scene.destroyNode(holder);
        }
        terrain->clearPaint();
    }

    // What a touch costs on a grid of 257 samples a side: the vertices made again and sent.
    {
        terrain->setResolution(257);
        terrain->regenerate();
        const double start = seconds();
        constexpr int kTouches = 40;
        for (int i = 0; i < kTouches; ++i)
        {
            terrain->sculpt(mh::TerrainSculpt::Raise, 20.f + static_cast<float>(i) * 0.5f, 32.f, 4.f, 0.05f, 0.5f);
        }
        const float touchMs = static_cast<float>((seconds() - start) * 1000.0) / static_cast<float>(kTouches);
        const double colliderStart = seconds();
        terrain->rebuildCollider();
        const float colliderMs = static_cast<float>((seconds() - colliderStart) * 1000.0);
        std::vector<float> frames;
        for (int i = 0; i < 20; ++i)
        {
            terrain->paint(2, 20.f + static_cast<float>(i), 20.f, 3.f, 0.5f, 0.5f);
            frames.push_back(session->frame(scene, kDt, true, nullptr).wallMs);
        }
        result.extra["touchMs"] = touchMs;
        result.extra["colliderMs"] = colliderMs;
        result.extra["frameMsWhilePainting"] = medianOf(frames);
        result.check(
            touchMs > 0.f,
            "cost",
            "on 257 samples a side a touch of the brush takes " + num(touchMs) + " ms, the collider after a stroke " + num(colliderMs) +
                " ms, and a frame while painting " + num(medianOf(frames)) + " ms");
    }
    fs::remove_all(dir, ec);
    return result;
}

// T63: rubble and the ground it is given. Three things a piece must not do, each with pieces
// put where the fault would show. Thrown at the ground at 60 m/s in a frame of a tenth of a
// second, a piece ends a metre under it: it is put back on it, not let fall out of the
// world. Dropped against a wall, pieces come to rest and heap: the wall's cell has no heap,
// and is nowhere to slide to, and pieces that went on sliding toward it would never raise
// the heap, and lie inside one another in a clump a third the size. And on a hillside of
// twenty degrees, with a map whose cells are 2.5 m because the place is 640 m long, pieces
// lie on the slope, not on a stair of level cells half a metre over it and under it.
CaseResult runT63(Session* session)
{
    CaseResult result;
    result.id = "T63";
    if (!needRenderer(session, result))
    {
        return result;
    }
    mh::RenderSystem& renderer = session->renderer();
    if (!renderer.compute())
    {
        result.check(true, "rubble", "this renderer does not compute: there is no rubble");
        return result;
    }
    constexpr float kDt = 1.f / 60.f;
    namespace fs = std::filesystem;
    const fs::path dir = fs::temp_directory_path() / "mh-bench-t63";
    std::error_code ec;
    fs::remove_all(dir, ec);
    fs::create_directories(dir, ec);
    const fs::path scenePath = dir / "ground.json";
    {
        std::ofstream out(scenePath, std::ios::binary | std::ios::trunc);
        out << R"({"name": "ground", "kind": "world3d", "assets": [
            {"id": "Red", "type": "material", "shader": "gbuffer", "albedoColor": [0.8, 0.15, 0.1], "roughness": 0.9}], "nodes": []})";
    }
    mh::Scene scene;
    SceneExit guard{&scene, &renderer};
    if (!scene.load(scenePath, renderer, 16.f / 9.f))
    {
        result.check(false, "scene", "the scene did not load");
        return result;
    }
    scene.setPhysicsEnabled(true);
    scene.lighting().ambient = {0.5f, 0.5f, 0.5f};
    addSun(scene, false);
    constexpr float kFov = 60.f;
    mh::Camera* camera = addCamera(scene, {-30.f, 3.f, 14.f}, kFov, 400.f);
    mh::Node* eye = scene.root().find("Cam");
    if (!camera || !eye)
    {
        result.check(false, "scene", "the camera could not be made");
        return result;
    }
    camera->setBackground({0.45f, 0.6f, 0.85f});
    // Level ground, a wall on it one cell of the map thick, and a hillside far from both.
    mh::Node* ground = scene.createEmptyNode(&scene.root(), "Ground");
    ground->setPosition({0.f, -0.5f, 0.f});
    scene.addCollider(ground)->setHalfExtents({100.f, 0.5f, 100.f});
    mh::Node* wall = scene.createEmptyNode(&scene.root(), "Wall");
    wall->setPosition({1.25f, 1.5f, 0.f});
    scene.addCollider(wall)->setHalfExtents({0.25f, 1.5f, 4.f});
    constexpr float kHillAt = 130.f;
    constexpr float kHillSlope = 20.f;
    mh::Node* hill = scene.createEmptyNode(&scene.root(), "Hill");
    hill->setPosition({kHillAt, 10.f, 0.f});
    hill->setEulerDegrees({0.f, 0.f, kHillSlope});
    scene.addCollider(hill)->setHalfExtents({30.f, 0.5f, 8.f});
    mh::Material groundMaterial;
    prepareLit(groundMaterial);
    groundMaterial.setAlbedoColor({0.2f, 0.3f, 0.2f});
    auto box = makeBox(0.f);
    const mh::Matrix4 groundWorld = mh::Matrix4::translation({0.f, -0.5f, 0.f}) * mh::Matrix4::scale({200.f, 1.f, 200.f});
    session->onDraw = [&]() { renderer.drawMesh(*box, groundMaterial, groundWorld, 0, box->indexCount()); };
    // A piece: a cube of 0.3 m, of the scene's red.
    constexpr float kPiece = 0.3f;
    mh::Rubble& rubble = scene.rubble();
    mh::RubbleShape cube;
    cube.mesh = std::shared_ptr<mh::Mesh>(makeBox(0.f).release());
    cube.ranges = {{0, cube.mesh->indexCount()}};
    cube.materialIds = {"Red"};
    cube.halfExtents = {0.5f, 0.5f, 0.5f};
    const int shape = rubble.addShape(cube);
    const auto drop = [&](const mh::vector3& at, const mh::vector3& velocity) {
        rubble.spawn(shape, mh::Matrix4::translation(at) * mh::Matrix4::scale({kPiece, kPiece, kPiece}), velocity, {});
    };
    // Half a metre a cell: the place is 96 m across.
    rubble.setRegion({-48.f, -16.f, -48.f}, {48.f, 16.f, 48.f});
    for (int i = 0; i < 10; ++i)
    {
        session->frame(scene, kDt, true, nullptr);
    }
    const auto shoot = [&](mh::Image& shot, const char* name) {
        const bool wanted = renderer.requestPresentedCapture();
        session->frame(scene, kDt, true, nullptr);
        const bool taken = wanted && renderer.takePresentedCapture(shot) && !shot.empty();
        const char* dump = std::getenv("MH_BENCH_DUMP");
        if (dump && taken)
        {
            const fs::path file = fs::path(dump) /
                (std::string(session->rendererName()) + "-t63-" + name + "-" + std::to_string(shot.width) + "x" + std::to_string(shot.height) + ".rgba");
            if (std::FILE* out = std::fopen(file.string().c_str(), "wb"))
            {
                std::fwrite(shot.pixels.data(), 1, shot.pixels.size(), out);
                std::fclose(out);
            }
        }
        return taken;
    };
    const auto red = [](const mh::Image& shot, int x, int y) {
        const std::uint8_t* pixel = &shot.pixels[(static_cast<std::size_t>(y) * shot.width + x) * 4];
        return static_cast<int>(pixel[0]) - std::max(static_cast<int>(pixel[1]), static_cast<int>(pixel[2])) > 35;
    };
    // The share of a picture that is of the pieces' red.
    const auto reds = [&](const mh::Image& shot) {
        std::size_t count = 0;
        for (int y = 0; y < shot.height; ++y)
        {
            for (int x = 0; x < shot.width; ++x)
            {
                count += red(shot, x, y) ? 1 : 0;
            }
        }
        return shot.width > 0 && shot.height > 0 ? static_cast<float>(count) / static_cast<float>(shot.width * shot.height) : 0.f;
    };

    // ---- Thrown at the ground: a hundred pieces five metres up, going down at 60 m/s, and
    // a frame of a tenth of a second. Each ends that frame a metre under the ground.
    for (int i = 0; i < 100; ++i)
    {
        drop({-34.5f + static_cast<float>(i % 10), 5.f, -4.5f + static_cast<float>(i / 10)}, {0.f, -60.f, 0.f});
    }
    session->frame(scene, 0.1f, true, nullptr);
    // They bounce eleven metres up and come down again: six seconds and they lie.
    for (int i = 0; i < 400; ++i)
    {
        session->frame(scene, kDt, true, nullptr);
    }
    mh::Image fast;
    const bool fastTaken = shoot(fast, "fast");
    const float fastReds = fastTaken ? reds(fast) : 0.f;
    result.extra["fastRed"] = fastReds;
    result.check(
        fastTaken && rubble.spawned() == 100 && fastReds > 0.01f,
        "through the ground",
        "100 pieces thrown at the ground at 60 m/s in a frame of 0.1 s lie on it: " + num(fastReds * 100.f) + " % of the picture is theirs");

    // ---- Against a wall: three hundred pieces dropped on the two cells beside it, many
    // more than lie there level, so that they heap.
    eye->setPosition({0.5f, 1.5f, 9.f});
    for (int i = 0; i < 300; ++i)
    {
        drop(
            {0.62f + 0.13f * static_cast<float>(i % 3), 1.5f + 0.12f * static_cast<float>(i / 12), -0.3f + 0.2f * static_cast<float>((i / 3) % 4)},
            {});
    }
    // Eight seconds: every piece has landed and gone where the heap sends it, and none has
    // moved so long that it is laid down for that alone (twelve seconds).
    for (int i = 0; i < 480; ++i)
    {
        session->frame(scene, kDt, true, nullptr);
    }
    mh::Image heapA;
    mh::Image heapB;
    bool heapTaken = shoot(heapA, "wall-a");
    for (int i = 0; i < 8; ++i)
    {
        session->frame(scene, kDt, true, nullptr);
    }
    heapTaken = shoot(heapB, "wall-b") && heapTaken;
    std::size_t changed = 0;
    for (std::size_t i = 0; heapTaken && heapA.pixels.size() == heapB.pixels.size() && i + 3 < heapA.pixels.size(); i += 4)
    {
        int most = 0;
        for (std::size_t c = 0; c < 3; ++c)
        {
            most = std::max(most, std::abs(static_cast<int>(heapA.pixels[i + c]) - static_cast<int>(heapB.pixels[i + c])));
        }
        changed += most > 24 ? 1 : 0;
    }
    const float heapReds = heapTaken ? reds(heapA) : 0.f;
    result.extra["wallRed"] = heapReds;
    result.extra["wallChanged"] = static_cast<float>(changed);
    // A mound some metres wide is near 3 % of the picture; a clump of pieces inside one
    // another under 1 %.
    result.check(
        heapTaken && heapReds > 0.018f && changed < 40,
        "beside a wall",
        "eight seconds after 300 pieces fell against a wall they are a heap that is " + num(heapReds * 100.f) + " % of the picture, and nine frames later " +
            std::to_string(changed) + " pixels of it have changed");

    // ---- On a hillside under a coarse map: the place grows to 640 m, so a cell is 2.5 m
    // and the ground rises 0.9 m from one to the next. A row of pieces a metre over the
    // slope, in the middle of a row of cells.
    rubble.clear();
    rubble.setRegion({-320.f, -16.f, -16.f}, {320.f, 48.f, 16.f});
    constexpr float kRowZ = 0.75f;
    constexpr float kRowFrom = kHillAt - 12.f;
    constexpr float kRowTo = kHillAt + 12.f;
    mh::PhysicsHit hit;
    const auto surface = [&](float x) {
        return scene.physics().raycast({x, 60.f, kRowZ}, {0.f, -1.f, 0.f}, 100.f, hit) ? 60.f - hit.t : -1000.f;
    };
    const float lowEnd = surface(kRowFrom);
    const float highEnd = surface(kRowTo);
    const auto slopeAt = [&](float x) { return lowEnd + (highEnd - lowEnd) * (x - kRowFrom) / (kRowTo - kRowFrom); };
    constexpr float kEyeY = 10.5f;
    constexpr float kAway = 30.f;
    eye->setPosition({kHillAt, kEyeY, kRowZ + kAway});
    int row = 0;
    for (float x = kRowFrom; x <= kRowTo + 0.001f; x += 0.25f)
    {
        drop({x, slopeAt(x) + 1.f + 0.5f * kPiece, kRowZ}, {});
        ++row;
    }
    for (int i = 0; i < 300; ++i)
    {
        session->frame(scene, kDt, true, nullptr);
    }
    mh::Image slope;
    const bool slopeTaken = shoot(slope, "hill");
    // Each red pixel is a point of the plane the row is in: how far over the slope it is.
    const float metresTall = 2.f * std::tan(kFov * 0.5f * 3.14159265f / 180.f) * kAway;
    float lowest = 1000.f;
    float highest = -1000.f;
    std::size_t slopeReds = 0;
    for (int y = 0; slopeTaken && y < slope.height; ++y)
    {
        for (int x = 0; x < slope.width; ++x)
        {
            if (!red(slope, x, y))
            {
                continue;
            }
            const float worldX = kHillAt + ((static_cast<float>(x) + 0.5f - 0.5f * static_cast<float>(slope.width)) / static_cast<float>(slope.height)) * metresTall;
            const float worldY = kEyeY - ((static_cast<float>(y) + 0.5f) / static_cast<float>(slope.height) - 0.5f) * metresTall;
            const float over = worldY - slopeAt(worldX);
            lowest = std::min(lowest, over);
            highest = std::max(highest, over);
            ++slopeReds;
        }
    }
    result.extra["hillLowest"] = lowest;
    result.extra["hillHighest"] = highest;
    // A piece is 0.3 m tall and lies level on ground that rises 0.05 m under it.
    result.check(
        slopeTaken && highEnd - lowEnd > 8.f && slopeReds > 500 && lowest > -0.2f && highest < 0.5f,
        "hillside",
        std::to_string(row) + " pieces dropped on a slope that rises " + num(highEnd - lowEnd) + " m in 24, under a map of 2.5 m cells, lie from " +
            num(lowest) + " m to " + num(highest) + " m over it (" + std::to_string(slopeReds) + " pixels)");

    // ---- Under a roof, against a block that has nothing under it: a floor, a roof 3.3 m
    // over it, and beside them a block as high as the roof that stands on nothing, so that
    // the map has a floor under the roof's cells and nothing under the block's. Pieces thrown
    // along the floor at the block stay under the roof: they do not come out on top of it.
    {
        constexpr float kRoomAt = 300.f;
        constexpr float kRoofTop = 3.3f;
        mh::Node* floor = scene.createEmptyNode(&scene.root(), "RoomFloor");
        floor->setPosition({kRoomAt - 5.f, -0.5f, 0.f});
        scene.addCollider(floor)->setHalfExtents({5.f, 0.5f, 5.f});
        mh::Node* roof = scene.createEmptyNode(&scene.root(), "RoomRoof");
        roof->setPosition({kRoomAt - 5.f, kRoofTop - 0.15f, 0.f});
        scene.addCollider(roof)->setHalfExtents({5.f, 0.15f, 5.f});
        mh::Node* block = scene.createEmptyNode(&scene.root(), "RoomBlock");
        block->setPosition({kRoomAt + 2.f, kRoofTop * 0.5f - 0.5f, 0.f});
        scene.addCollider(block)->setHalfExtents({2.f, kRoofTop * 0.5f + 0.5f, 5.f});
        rubble.clear();
        rubble.setRegion({kRoomAt - 48.f, -16.f, -48.f}, {kRoomAt + 48.f, 16.f, 48.f});
        constexpr float kRoomEyeY = 2.f;
        constexpr float kRoomAway = 16.f;
        eye->setPosition({kRoomAt, kRoomEyeY, kRoomAway});
        for (int i = 0; i < 6; ++i)
        {
            session->frame(scene, kDt, true, nullptr);
        }
        int thrown = 0;
        for (int i = 0; i < 40; ++i)
        {
            drop(
                {kRoomAt - 2.5f + 0.35f * static_cast<float>(i % 5), 0.4f + 0.12f * static_cast<float>(i / 20), -0.45f + 0.3f * static_cast<float>((i / 5) % 4)},
                {6.f, 0.f, 0.f});
            ++thrown;
        }
        for (int i = 0; i < 300; ++i)
        {
            session->frame(scene, kDt, true, nullptr);
        }
        mh::Image room;
        const bool roomTaken = shoot(room, "room");
        // Each red pixel is a point of the plane the pieces were thrown in: how high it is.
        const float roomTall = 2.f * std::tan(kFov * 0.5f * 3.14159265f / 180.f) * kRoomAway;
        float top = -1000.f;
        std::size_t roomReds = 0;
        for (int y = 0; roomTaken && y < room.height; ++y)
        {
            for (int x = 0; x < room.width; ++x)
            {
                if (!red(room, x, y))
                {
                    continue;
                }
                top = std::max(top, kRoomEyeY - ((static_cast<float>(y) + 0.5f) / static_cast<float>(room.height) - 0.5f) * roomTall);
                ++roomReds;
            }
        }
        result.extra["roomTop"] = top;
        result.check(
            roomTaken && roomReds > 200 && top < 1.5f,
            "under a roof",
            std::to_string(thrown) + " pieces thrown under a roof at a block with nothing under it lie no higher than " + num(top) +
                " m, the roof being at " + num(kRoofTop) + " m (" + std::to_string(roomReds) + " pixels)");
    }
    session->onDraw = nullptr;
    fs::remove_all(dir, ec);
    return result;
}

// T64: a scene loaded on demand, on a renderer. Two boxes, each with a picture of its own.
// The one under the node the load was given has no mesh and no texture until it is asked
// for: the frame shows the other alone, then both, then the other alone again once the piece
// is let go of (its mesh and its texture out of memory, and the renderer's buffers for the
// mesh with them), then both again, read from the disk once more, several times over.
CaseResult runT64(Session* session)
{
    CaseResult result;
    result.id = "T64";
    if (!needRenderer(session, result))
    {
        return result;
    }
    mh::RenderSystem& renderer = session->renderer();
    constexpr float kDt = 1.f / 60.f;
    namespace fs = std::filesystem;
    const fs::path dir = fs::temp_directory_path() / "mh-bench-t64";
    std::error_code ec;
    fs::remove_all(dir, ec);
    fs::create_directories(dir, ec);
    const auto solid = [&](const char* file, std::uint8_t r, std::uint8_t g, std::uint8_t b) {
        mh::Image image;
        image.width = 4;
        image.height = 4;
        image.format = mh::PixelFormat::RGBA8Srgb;
        for (int i = 0; i < 16; ++i)
        {
            image.pixels.insert(image.pixels.end(), {r, g, b, 255});
        }
        return mh::saveImage(dir / file, image);
    };
    const std::unique_ptr<mh::Mesh> box = makeBox(0.f);
    const bool written = solid("green.png", 30, 200, 30) && solid("red.png", 210, 30, 30) &&
                         mh::writeMeshBinary(*box, dir / "kept.mhmesh") && mh::writeMeshBinary(*box, dir / "piece.mhmesh");
    const fs::path scenePath = dir / "pieces.json";
    {
        std::ofstream out(scenePath, std::ios::binary | std::ios::trunc);
        out << R"({"name": "pieces", "kind": "world3d", "assets": [
            {"id": "Kept", "type": "mesh", "file": "kept.mhmesh"}, {"id": "Piece", "type": "mesh", "file": "piece.mhmesh"},
            {"id": "Green", "type": "material", "shader": "gbuffer", "albedoColor": [1, 1, 1], "roughness": 1, "textures": {"albedo": "green.png"}},
            {"id": "Red", "type": "material", "shader": "gbuffer", "albedoColor": [1, 1, 1], "roughness": 1, "textures": {"albedo": "red.png"}}],
            "nodes": [{"name": "Kept", "position": [-4, 0, 0], "scale": [3, 3, 3], "objects": [{"type": "mesh", "id": "Kept", "material": "Green"}]},
                      {"name": "Hero", "children": [
                          {"name": "Piece", "position": [4, 0, 0], "scale": [3, 3, 3], "objects": [{"type": "mesh", "id": "Piece", "material": "Red"}]}]}]})";
    }
    mh::Scene scene;
    SceneExit guard{&scene, &renderer};
    scene.setOnDemandNodes({"Hero"});
    if (!written || !scene.load(scenePath, renderer, 16.f / 9.f))
    {
        result.check(false, "scene", "the scene did not load");
        return result;
    }
    scene.lighting().ambient = {1.f, 1.f, 1.f};
    mh::Camera* eye = addCamera(scene, {0.f, 0.f, 10.f}, 60.f, 100.f);
    mh::Node* holder = scene.root().find("Piece");
    mh::GameObject* piece = nullptr;
    for (const auto& object : holder ? holder->objects() : scene.root().objects())
    {
        piece = object && object->asGameObject() ? object->asGameObject() : piece;
    }
    if (!eye || !holder || !piece)
    {
        result.check(false, "scene", "the camera or the piece is missing");
        return result;
    }
    eye->setBackground({0.f, 0.f, 0.f});

    // What the frame shows where each box is: 'g', 'r', or 'k' for nothing drawn.
    const auto shows = [&](const char* name) {
        for (int i = 0; i < 4; ++i)
        {
            session->frame(scene, kDt, true, nullptr);
        }
        mh::Image shot;
        const bool wanted = renderer.requestPresentedCapture();
        session->frame(scene, kDt, true, nullptr);
        std::string seen = "??";
        if (!wanted || !renderer.takePresentedCapture(shot) || shot.empty())
        {
            return seen;
        }
        if (const char* dump = std::getenv("MH_BENCH_DUMP"))
        {
            const std::filesystem::path file = std::filesystem::path(dump) /
                (std::string(session->rendererName()) + "-t64-" + name + "-" + std::to_string(shot.width) + "x" + std::to_string(shot.height) + ".rgba");
            if (std::FILE* out = std::fopen(file.string().c_str(), "wb"))
            {
                std::fwrite(shot.pixels.data(), 1, shot.pixels.size(), out);
                std::fclose(out);
            }
        }
        // Ten metres away with a view of sixty degrees, the boxes are 0.195 of the width
        // either side of the middle.
        const float places[2] = {0.305f, 0.695f};
        for (int side = 0; side < 2; ++side)
        {
            const int px = std::clamp(static_cast<int>(places[side] * static_cast<float>(shot.width)), 2, shot.width - 3);
            const int py = shot.height / 2;
            int c[3] = {0, 0, 0};
            for (int dy = -2; dy <= 2; ++dy)
            {
                for (int dx = -2; dx <= 2; ++dx)
                {
                    const std::uint8_t* pixel = &shot.pixels[(static_cast<std::size_t>(py + dy) * static_cast<std::size_t>(shot.width) + static_cast<std::size_t>(px + dx)) * 4u];
                    c[0] += pixel[0];
                    c[1] += pixel[1];
                    c[2] += pixel[2];
                }
            }
            c[0] /= 25;
            c[1] /= 25;
            c[2] /= 25;
            seen[static_cast<std::size_t>(side)] = c[0] < 40 && c[1] < 40 && c[2] < 40 ? 'k'
                : (c[1] > 90 && c[1] > c[0] + 50 ? 'g' : (c[0] > 90 && c[0] > c[1] + 50 ? 'r' : '?'));
        }
        return seen;
    };

    const std::string waiting = shows("waiting");
    result.check(
        waiting == "gk" && !piece->mesh() && scene.meshOnDemand(piece),
        "waiting",
        "loaded on demand, the frame shows the box that is kept and nothing where the piece is: " + waiting + " (gk)");

    const double start = seconds();
    const std::size_t read = scene.bringMeshes({piece}, renderer);
    const float bringMs = static_cast<float>((seconds() - start) * 1000.0);
    const std::string brought = shows("brought");
    result.extra["bringMs"] = bringMs;
    result.check(
        read == 2 && brought == "gr" && piece->mesh() != nullptr,
        "brought",
        "bringMeshes read " + std::to_string(read) + " files (2) in " + num(bringMs) + " ms and the frame shows both: " + brought + " (gr)");

    const std::size_t gone = scene.releaseMeshes({piece}, renderer);
    const std::string released = shows("released");
    result.check(
        gone == 2 && released == "gk" && !piece->mesh(),
        "released",
        "releaseMeshes let go of " + std::to_string(gone) + " (2) and the frame shows the kept box alone: " + released + " (gk)");

    // Again and again, with frames in between and with none: the renderer's buffers for a
    // mesh that went are gone before the mesh that takes its place is drawn.
    bool steady = true;
    std::string last;
    for (int round = 0; round < 6 && steady; ++round)
    {
        steady = scene.bringMeshes({piece}, renderer) == 2;
        if (round % 2 == 0)
        {
            last = shows("again");
            steady = steady && last == "gr";
        }
        steady = scene.releaseMeshes({piece}, renderer) == 2 && steady;
        if (round % 3 == 0)
        {
            last = shows("gone-again");
            steady = steady && last == "gk";
        }
    }
    const std::size_t lastRead = scene.bringMeshes({piece}, renderer);
    const std::string again = shows("final");
    result.check(
        steady && lastRead == 2 && again == "gr",
        "again",
        "brought and let go of six times more, then brought: " + again + " (gr)" + (steady ? "" : ", and a round on the way went wrong: " + last));
    fs::remove_all(dir, ec);
    return result;
}

// T65: the heap as ground. The post of T60, in a scene whose file says `rubbleSolid`: its
// 384 pieces come to rest as a mound, the GPU's heap is read back, and the mound stands in
// the physics world. What was at the post's foot is on the mound, a ray stops at it, a box
// dropped on it rests on it, a character walks over it, and away from it nothing was added.
// The mound's ground is no higher than the mound that is seen: the pieces of a block come
// to rest in one frame, and the heap's count of their cell stands over them.
// With the rubble cleared the ground is the ground again.
CaseResult runT65(Session* session)
{
    CaseResult result;
    result.id = "T65";
    if (!needRenderer(session, result))
    {
        return result;
    }
    mh::RenderSystem& renderer = session->renderer();
    if (!renderer.compute())
    {
        result.check(true, "heap", "this renderer does not compute: there is no rubble to stand on");
        return result;
    }
    constexpr float kDt = 1.f / 60.f;
    namespace fs = std::filesystem;
    const fs::path dir = fs::temp_directory_path() / "mh-bench-t65";
    std::error_code ec;
    fs::remove_all(dir, ec);
    fs::create_directories(dir, ec);
    constexpr int kBlocks = 24;
    constexpr int kPieces = 16;
    constexpr float kHalf = 0.2f;
    {
        // A block of the post: 0.4 by 1 by 0.4, a solid, about its middle.
        std::vector<mh::Vertex> corners;
        std::vector<std::uint32_t> triangles;
        const auto face = [&](const mh::vector3& a, const mh::vector3& b, const mh::vector3& c, const mh::vector3& d) {
            const std::uint32_t first = static_cast<std::uint32_t>(corners.size());
            const mh::vector3 normal = mh::cross(b - a, c - a).normalized();
            for (const mh::vector3& at : {a, b, c, d})
            {
                mh::Vertex vertex;
                vertex.position = at;
                vertex.normal = normal;
                vertex.tangent = (b - a).normalized();
                vertex.bitangentSign = 1.f;
                corners.push_back(vertex);
            }
            for (const std::uint32_t index : {0u, 1u, 2u, 0u, 2u, 3u})
            {
                triangles.push_back(first + index);
            }
        };
        const float x = kHalf;
        const float y = 0.5f;
        const float z = kHalf;
        face({-x, -y, z}, {x, -y, z}, {x, y, z}, {-x, y, z});
        face({x, -y, -z}, {-x, -y, -z}, {-x, y, -z}, {x, y, -z});
        face({x, -y, z}, {x, -y, -z}, {x, y, -z}, {x, y, z});
        face({-x, -y, -z}, {-x, -y, z}, {-x, y, z}, {-x, y, -z});
        face({-x, -y, -z}, {x, -y, -z}, {x, -y, z}, {-x, -y, z});
        face({-x, y, z}, {x, y, z}, {x, y, -z}, {-x, y, -z});
        mh::Mesh mesh;
        mesh.setVertices(corners);
        mesh.setIndices(triangles);
        mesh.addSubMesh({"", 0, static_cast<std::uint32_t>(triangles.size())});
        if (!mh::writeMeshBinary(mesh, dir / "block.mhmesh"))
        {
            result.check(false, "files", "could not write the block's mesh");
            return result;
        }
    }
    constexpr float kAt = 0.25f;
    const fs::path scenePath = dir / "post.json";
    {
        std::ofstream out(scenePath, std::ios::binary | std::ios::trunc);
        out << R"({"name": "post", "kind": "world3d", "rubbleSolid": true, "assets": [
            {"id": "Block", "type": "mesh", "file": "block.mhmesh"},
            {"id": "Concrete", "type": "material", "shader": "gbuffer", "albedoColor": [0.62, 0.6, 0.56], "roughness": 0.9},
            {"id": "Red", "type": "material", "shader": "gbuffer", "albedoColor": [0.8, 0.15, 0.1], "roughness": 0.9}], "nodes": [)";
        out << "{\"name\": \"Post\", \"position\": [" << kAt << ", 0, " << kAt << "], \"objects\": [{\"type\": \"destructible\", \"fragments\": " << kPieces
            << ", \"insideMaterial\": \"Red\", \"rubbleSpeed\": 0, \"warning\": 0, \"maxSpan\": 0}], \"children\": [";
        for (int i = 0; i < kBlocks; ++i)
        {
            out << (i > 0 ? ", " : "") << "{\"position\": [0, " << static_cast<float>(i) + 0.5f
                << ", 0], \"objects\": [{\"type\": \"mesh\", \"id\": \"Block\", \"materials\": [\"Red\"]}]}";
        }
        out << "]}]}";
    }
    mh::Scene scene;
    SceneExit guard{&scene, &renderer};
    if (!scene.load(scenePath, renderer, 16.f / 9.f))
    {
        result.check(false, "scene", "the post's scene did not load");
        return result;
    }
    scene.setPhysicsEnabled(true);
    scene.lighting().ambient = {0.3f, 0.3f, 0.3f};
    addSun(scene, true);
    if (mh::Node* sunNode = scene.root().find("Sun"))
    {
        sunNode->setEulerDegrees({-55.f, 25.f, 0.f});
    }
    // Level with the ground two metres up and fourteen away, as in T60: a metre is a known
    // share of the picture where the post stood.
    constexpr float kEye = 2.f;
    constexpr float kAway = 14.f;
    constexpr float kFov = 60.f;
    mh::Camera* camera = addCamera(scene, {kAt, kEye, kAt + kAway}, kFov, 300.f);
    if (camera)
    {
        camera->setBackground({0.45f, 0.6f, 0.85f});
    }
    mh::Node* ground = scene.createEmptyNode(&scene.root(), "Ground");
    ground->setPosition({0.f, -0.5f, 0.f});
    scene.addCollider(ground)->setHalfExtents({100.f, 0.5f, 100.f});
    mh::Material groundMaterial;
    prepareLit(groundMaterial);
    groundMaterial.setAlbedoColor({0.2f, 0.3f, 0.2f});
    mh::Material crateMaterial;
    prepareLit(crateMaterial);
    crateMaterial.setAlbedoColor({0.15f, 0.3f, 0.8f});
    auto box = makeBox(0.f);
    {
        std::vector<std::uint32_t> outward(box->indices(), box->indices() + box->indexCount());
        for (std::size_t at = 0; at + 2 < outward.size(); at += 3)
        {
            std::swap(outward[at + 1], outward[at + 2]);
        }
        box->setIndices(std::move(outward));
    }
    const mh::Matrix4 groundWorld = mh::Matrix4::translation({0.f, -0.5f, 0.f}) * mh::Matrix4::scale({200.f, 1.f, 200.f});
    // The boxes and the characters of the case are drawn as blue boxes, for whoever looks
    // at the picture.
    std::vector<std::pair<mh::Node*, mh::vector3>> shown;
    session->onDraw = [&]() {
        renderer.drawMesh(*box, groundMaterial, groundWorld, 0, box->indexCount());
        for (const auto& thing : shown)
        {
            renderer.drawMesh(*box, crateMaterial, thing.first->worldMatrix() * mh::Matrix4::scale(thing.second), 0, box->indexCount());
        }
    };
    mh::PhysicsWorld& world = scene.physics();
    const mh::vector3 down{0.f, -1.f, 0.f};
    const auto frames = [&](int count) {
        float worst = 0.f;
        for (int i = 0; i < count; ++i)
        {
            worst = std::max(worst, session->frame(scene, kDt, true, nullptr).wallMs);
        }
        return worst;
    };
    const auto crate = [&](const char* name, const mh::vector3& middle) {
        mh::Node* node = scene.createEmptyNode(&scene.root(), name);
        node->setPosition(middle);
        mh::Collider* collider = scene.addCollider(node);
        collider->setHalfExtents({0.25f, 0.25f, 0.25f});
        collider->setMotionType(mh::MotionType::Dynamic);
        shown.push_back({node, mh::vector3{0.5f, 0.5f, 0.5f}});
        return node;
    };
    // What does not move under a point, from above: the heap's ground where there is one,
    // the ground where there is none. Boxes and characters are passed through.
    const auto groundAt = [&](float x, float z, std::uint32_t* compound = nullptr) {
        mh::PhysicsHit hit;
        const bool found = world.raycastStatic({x, 40.f, z}, down, 80.f, hit);
        if (compound)
        {
            *compound = found ? hit.compound : 0u;
        }
        return found ? hit.point.y : -100.f;
    };
    mh::Destructible* post = nullptr;
    for (const auto& child : scene.root().children())
    {
        for (const auto& object : child->objects())
        {
            post = object && object->asDestructible() ? object->asDestructible() : post;
        }
    }
    mh::Rubble& rubble = scene.rubble();
    // At the post's foot before it breaks: a box, and a character that touches the post.
    mh::Node* sunk = crate("Sunk", {kAt + 0.75f, 0.25f, kAt});
    mh::Node* buried = scene.createEmptyNode(&scene.root(), "Buried");
    buried->setPosition({kAt - 0.55f, 0.f, kAt});
    scene.addCharacter(buried);
    shown.push_back({buried, mh::vector3{0.3f, 0.3f, 0.3f}});
    frames(20);
    result.check(
        post && post->built() && post->blockCount() == kBlocks && scene.rubbleSolid() && rubble.heapSolid() && rubble.heapSheets() == 0 &&
            std::fabs(groundAt(kAt + 3.f, kAt)) < 0.02f,
        "standing",
        "a post of " + std::to_string(post ? post->blockCount() : 0) + " blocks stands in a scene that says its rubble is ground; no rubble, no sheet");
    const int broken = post ? post->damage({kAt, 0.5f * static_cast<float>(kBlocks), kAt}, 3.f * static_cast<float>(kBlocks), 1.0e6f) : 0;
    // The top falls 24 m; twelve seconds after the last piece began, every one lies.
    // What the scene's update costs in a frame that makes sheets, against one that makes none.
    float worstFrame = 0.f;
    float worstMaking = 0.f;
    std::vector<float> making;
    std::vector<float> plain;
    int firstSheet = -1;
    // How high the character at the post's foot stood while the mound rose round it, and
    // how far under the mound's ground its feet ever were at the end of a frame.
    float buriedHighest = 0.f;
    for (int i = 0; i < 900; ++i)
    {
        const std::uint64_t madeBefore = rubble.heapSheetsMade();
        const FrameSample sample = session->frame(scene, kDt, true, nullptr);
        buriedHighest = std::max(buriedHighest, buried->position().y);
        worstFrame = std::max(worstFrame, sample.wallMs);
        if (rubble.heapSheetsMade() != madeBefore)
        {
            making.push_back(sample.cpuUpdateMs);
            worstMaking = std::max(worstMaking, sample.cpuUpdateMs);
        }
        else
        {
            plain.push_back(sample.cpuUpdateMs);
        }
        firstSheet = firstSheet < 0 && rubble.heapSheets() > 0 ? i : firstSheet;
    }
    const float makingMs = making.empty() ? 0.f : medianOf(making);
    const float plainMs = plain.empty() ? 0.f : medianOf(plain);
    result.extra["updateMakingMs"] = makingMs;
    result.extra["updateWorstMakingMs"] = worstMaking;
    result.extra["updatePlainMs"] = plainMs;
    const std::uint64_t madeAtRest = rubble.heapSheetsMade();
    frames(60);
    const bool quiet = rubble.heapSheetsMade() == madeAtRest;
    // The mound: its highest ground, and how wide it is, on a grid of a quarter of a metre.
    float highest = 0.f;
    mh::vector3 summit{kAt, 0.f, kAt};
    std::uint32_t summitCompound = 0;
    int cellsOfHeap = 0;
    for (float z = kAt - 6.f; z <= kAt + 6.f; z += 0.25f)
    {
        for (float x = kAt - 6.f; x <= kAt + 6.f; x += 0.25f)
        {
            std::uint32_t compound = 0;
            const float here = groundAt(x, z, &compound);
            cellsOfHeap += rubble.isHeap(compound) ? 1 : 0;
            if (rubble.isHeap(compound) && here > highest)
            {
                highest = here;
                summit = {x, here, z};
                summitCompound = compound;
            }
        }
    }
    // How high the mound is in the picture: the highest row with the red of its pieces.
    float seen = -1.f;
    {
        mh::Image shot;
        const bool wanted = renderer.requestPresentedCapture();
        session->frame(scene, kDt, true, nullptr);
        if (wanted && renderer.takePresentedCapture(shot) && !shot.empty())
        {
            int top = -1;
            for (int y = 0; y < shot.height && top < 0; ++y)
            {
                int inRow = 0;
                for (int x = 0; x < shot.width; ++x)
                {
                    const std::uint8_t* pixel = &shot.pixels[(static_cast<std::size_t>(y) * shot.width + x) * 4];
                    inRow += static_cast<int>(pixel[0]) - std::max(static_cast<int>(pixel[1]), static_cast<int>(pixel[2])) > 35 ? 1 : 0;
                }
                top = inRow >= 3 ? y : top;
            }
            const float metresTall = 2.f * std::tan(kFov * 0.5f * 3.14159265f / 180.f) * kAway;
            seen = top >= 0 ? kEye - (static_cast<float>(top) / static_cast<float>(shot.height) - 0.5f) * metresTall : -1.f;
        }
    }
    result.extra["heapSeen"] = seen;
    result.check(
        seen > 0.3f && highest < seen + 0.3f && highest > seen - 0.6f,
        "as it is seen",
        "the mound's ground is " + num(highest) + " m up at its highest, and in the picture its pieces reach " + num(seen) + " m");
    result.extra["heapHeight"] = highest;
    result.extra["heapSheets"] = static_cast<float>(rubble.heapSheets());
    result.extra["heapSheetsMade"] = static_cast<float>(madeAtRest);
    result.extra["worstFrameMs"] = worstFrame;
    mh::PhysicsHit hit;
    const bool groundRay = world.raycastGround({summit.x, 40.f, summit.z}, down, 80.f, hit) && std::fabs(hit.point.y) < 0.02f;
    std::uint32_t awayCompound = 1;
    const float away = groundAt(kAt + 14.f, kAt + 14.f, &awayCompound);
    result.check(
        broken == kBlocks && rubble.heapSheets() >= 1 && firstSheet >= 0 && highest > 0.4f && highest < 3.f && world.isHeightSheet(summitCompound) &&
            groundRay && std::fabs(away) < 0.02f && awayCompound == 0 && quiet,
        "heap",
        std::to_string(broken) + " blocks broke; the mound stands in the world in " + std::to_string(rubble.heapSheets()) + " sheets, made " +
            std::to_string(madeAtRest) + " times, the first " + std::to_string(firstSheet) + " frames after the blast: a ray from above stops " +
            num(highest) + " m up, over " + std::to_string(cellsOfHeap) + " places of the grid; the ray for the map of the ground passes to the ground; " +
            "fourteen metres away there is the ground alone; at rest no sheet is made again; the worst frame was " + num(worstFrame) +
            " ms, and the scene's update is " + num(makingMs) + " ms in the " + std::to_string(making.size()) + " frames that made sheets (" +
            num(worstMaking) + " at worst) against " + num(plainMs) + " ms in the others");
    // What stood at the post's foot is not in the mound: each is on whatever is under it,
    // the mound or, when the mound's side pushed it off, the ground at its foot.
    const float underSunk = groundAt(sunk->position().x, sunk->position().z);
    const float underBuried = groundAt(buried->position().x, buried->position().z);
    result.extra["buriedHighest"] = buriedHighest;
    result.check(
        sunk->position().y - 0.25f > underSunk - 0.12f && buried->position().y > underBuried - 0.1f,
        "on top",
        "the box that stood at the foot of the post is " + num(sunk->position().y - 0.25f) + " m up, on ground that is " + num(underSunk) +
            " m up there; the character's feet are " + num(buried->position().y) + " m up, on ground " + num(underBuried) +
            " m up, and stood " + num(buriedHighest) + " m up at most while the mound rose");
    // A box dropped over the top is stopped by the mound there, and comes to rest on
    // whatever is under it, the mound or the ground at its foot: on the mound's side it
    // may slide for some seconds first.
    mh::Node* dropped = crate("Dropped", {summit.x, summit.y + 2.f, summit.z});
    float stoppedAt = -1.f;
    {
        mh::vector3 before = dropped->position();
        bool falling = false;
        int still = 0;
        for (int i = 0; i < 1200 && still < 30; ++i)
        {
            frames(1);
            const mh::vector3 now = dropped->position();
            const float speed = (now.y - before.y) / kDt;
            still = (now - before).length() / kDt < 0.05f ? still + 1 : 0;
            before = now;
            falling = falling || speed < -2.f;
            if (falling && stoppedAt < 0.f && speed > -0.5f)
            {
                stoppedAt = now.y;
            }
        }
    }
    const mh::vector3 droppedAt = dropped->position();
    const float underDropped = groundAt(droppedAt.x, droppedAt.z);
    mh::vector3 droppedSpeed;
    mh::vector3 droppedSpin;
    mh::Collider* droppedBody = nullptr;
    for (const auto& object : dropped->objects())
    {
        droppedBody = object && object->asCollider() ? object->asCollider() : droppedBody;
    }
    const bool resting = droppedBody && world.tryGetBodyVelocity(*droppedBody, droppedSpeed, droppedSpin) && droppedSpeed.length() < 0.2f;
    result.check(
        resting && stoppedAt > summit.y - 0.15f && stoppedAt < summit.y + 0.6f && droppedAt.y - 0.36f < underDropped + 0.25f &&
            droppedAt.y > underDropped,
        "a box on it",
        "a box dropped over the top, which is " + num(summit.y) + " m up, is stopped with its middle " + num(stoppedAt) + " m up; it lies " +
            num(droppedAt.y - 0.25f) + " m up, " + num(std::sqrt((droppedAt.x - summit.x) * (droppedAt.x - summit.x) +
            (droppedAt.z - summit.z) * (droppedAt.z - summit.z))) + " m from where it fell, on ground " + num(underDropped) + " m up, moving at " +
            num(droppedSpeed.length()) + " m/s");
    // A character walks over the mound, a metre and a quarter from its top: up one side
    // and down the other, on the ground all the way. On the side of the top that the boxes
    // and the other character are farther from, so that it walks on the mound and not on
    // them; and the mound is as high there as the highest ground its feet reach across.
    float pathZ = summit.z - 1.25f;
    {
        float clear[2] = {100.f, 100.f};
        for (const mh::Node* other : {dropped, sunk, buried})
        {
            clear[0] = std::min(clear[0], std::fabs(other->position().z - (summit.z - 1.25f)));
            clear[1] = std::min(clear[1], std::fabs(other->position().z - (summit.z + 1.25f)));
        }
        pathZ = clear[1] > clear[0] ? summit.z + 1.25f : summit.z - 1.25f;
    }
    float pathTop = 0.f;
    for (float x = summit.x - 6.f; x <= summit.x + 6.f; x += 0.1f)
    {
        for (const float aside : {-0.3f, 0.f, 0.3f})
        {
            pathTop = std::max(pathTop, groundAt(x, pathZ + aside));
        }
    }
    mh::Node* climber = scene.createEmptyNode(&scene.root(), "Climber");
    climber->setPosition({summit.x - 6.f, 0.f, pathZ});
    mh::CharacterController* walking = scene.addCharacter(climber);
    shown.push_back({climber, mh::vector3{0.3f, 0.3f, 0.3f}});
    frames(20);
    float climbed = 0.f;
    float deepest = 1.f;
    int walked = 0;
    int offGround = 0;
    if (walking)
    {
        walking->setDesiredVelocity({2.f, 0.f, 0.f});
        while (climber->position().x < summit.x + 6.f && walked < 900)
        {
            frames(1);
            ++walked;
            const mh::vector3 feet = climber->position();
            climbed = std::max(climbed, feet.y);
            deepest = std::min(deepest, feet.y - groundAt(feet.x, feet.z));
            offGround += walking->onGround() ? 0 : 1;
        }
        walking->setDesiredVelocity({});
    }
    frames(30);
    result.extra["climbed"] = climbed;
    result.check(
        walking && walked < 900 && pathTop > 0.2f && climbed > pathTop - 0.35f && climbed < pathTop + 0.15f && deepest > -0.12f &&
            std::fabs(climber->position().y) < 0.06f && offGround < walked / 10,
        "a character over it",
        "the mound is " + num(pathTop) + " m high where a character walks across it: its feet went " + num(climbed) + " m up and never more than " +
            num(-std::min(deepest, 0.f)) + " m into the mound, in " + std::to_string(walked) + " frames, " + std::to_string(offGround) +
            " of them off the ground; on the far side its feet are " + num(climber->position().y) + " m up");
    if (const char* dump = std::getenv("MH_BENCH_DUMP"))
    {
        mh::Image shot;
        const bool wanted = renderer.requestPresentedCapture();
        session->frame(scene, kDt, true, nullptr);
        if (wanted && renderer.takePresentedCapture(shot) && !shot.empty())
        {
            const fs::path file = fs::path(dump) /
                (std::string(session->rendererName()) + "-t65-heap-" + std::to_string(shot.width) + "x" + std::to_string(shot.height) + ".rgba");
            if (std::FILE* out = std::fopen(file.string().c_str(), "wb"))
            {
                std::fwrite(shot.pixels.data(), 1, shot.pixels.size(), out);
                std::fclose(out);
            }
        }
    }
    // The rubble cleared: the sheets go at once, and what was on the mound comes down.
    const int compoundsBefore = world.compoundCount();
    const int sheetsBefore = rubble.heapSheets();
    rubble.clear();
    const bool gone = rubble.heapSheets() == 0 && world.compoundCount() == compoundsBefore - sheetsBefore;
    frames(120);
    result.check(
        gone && rubble.heapSheets() == 0 && std::fabs(groundAt(summit.x, summit.z)) < 0.02f && dropped->position().y < 0.3f &&
            sunk->position().y < 0.3f && std::fabs(buried->position().y) < 0.06f,
        "cleared",
        "with the rubble cleared no sheet is left and the ground under the top is the ground: the boxes lie " + num(dropped->position().y - 0.25f) +
            " and " + num(sunk->position().y - 0.25f) + " m up, the character's feet " + num(buried->position().y) + " m");
    session->onDraw = nullptr;
    fs::remove_all(dir, ec);
    return result;
}

// T66: a scene read on the load thread while the frames go on. A level of twelve boxes, each
// with a picture of its own, is asked for twelve times (SceneManager::loadSceneAsync), each
// as the one before it is handed over. Meanwhile the frame thread draws a wall whose picture
// is a new texture in every frame: the one of the frame before is let go of while that
// frame may still be in flight, every fourth time after waiting for the GPU as the engine's
// own code does, and the scene that was handed over is destroyed there too. What the load
// thread asks of the renderer must hurt none of that: it may neither wait for the frames
// nor free what they read. The first level handed over is drawn, to see its pictures.
// The scene on screen has a colour grade: the renderer holds its table from one frame to
// the next, and a level read meanwhile, which has none, must not take it away. Then a level
// that cannot be read is asked for six times: its file has its pictures and no nodes, so
// the load thread makes the textures, fails, and lets go of them there.
CaseResult runT66(Session* session)
{
    CaseResult result;
    result.id = "T66";
    if (!needRenderer(session, result))
    {
        return result;
    }
    mh::RenderSystem& renderer = session->renderer();
    constexpr float kDt = 1.f / 60.f;
    constexpr int kPictures = 12;
    constexpr int kLoads = 12;
    constexpr int kBroken = 6;
    namespace fs = std::filesystem;
    const fs::path dir = fs::temp_directory_path() / "mh-bench-t66";
    std::error_code ec;
    fs::remove_all(dir, ec);
    fs::create_directories(dir, ec);
    const auto solid = [](int size, std::uint8_t r, std::uint8_t g, std::uint8_t b) {
        mh::Image image;
        image.width = size;
        image.height = size;
        image.format = mh::PixelFormat::RGBA8Srgb;
        image.pixels.resize(static_cast<std::size_t>(size) * static_cast<std::size_t>(size) * 4u);
        for (std::size_t at = 0; at < image.pixels.size(); at += 4)
        {
            image.pixels[at] = r;
            image.pixels[at + 1] = g;
            image.pixels[at + 2] = b;
            image.pixels[at + 3] = 255;
        }
        return image;
    };
    const std::unique_ptr<mh::Mesh> box = makeBox(0.f);
    bool written = mh::writeMeshBinary(*box, dir / "box.mhmesh");
    std::string assets = R"({"id": "Box", "type": "mesh", "file": "box.mhmesh"})";
    std::string nodes;
    for (int i = 0; i < kPictures; ++i)
    {
        // The first is red and before the camera; the others stand behind it.
        const std::string n = std::to_string(i);
        written = written && mh::saveImage(
                                 dir / ("p" + n + ".png"),
                                 i == 0 ? solid(512, 210, 30, 30) : solid(512, static_cast<std::uint8_t>(40 + i * 10), 40, 200));
        assets += R"(, {"id": "M)" + n + R"(", "type": "material", "shader": "gbuffer", "albedoColor": [1, 1, 1], "roughness": 1, "textures": {"albedo": "p)" + n + R"(.png"}})";
        nodes += std::string(i > 0 ? ", " : "") + R"({"name": "B)" + n + R"(", "position": [)" +
                 (i == 0 ? std::string("0, 0, 0") : std::to_string(i * 3) + ", 0, 40") + R"(], "scale": [)" +
                 (i == 0 ? "6, 6, 6" : "1, 1, 1") + R"(], "objects": [{"type": "mesh", "id": "Box", "material": "M)" + n + R"("}]})";
    }
    const fs::path levelPath = dir / "level.json";
    {
        std::ofstream out(levelPath, std::ios::binary | std::ios::trunc);
        out << R"({"name": "level", "kind": "world3d", "assets": [)" << assets << R"(], "nodes": [)" << nodes << "]}";
    }
    // The same pictures and no nodes: read as far as its textures, then refused.
    const fs::path brokenPath = dir / "broken.json";
    {
        std::ofstream out(brokenPath, std::ios::binary | std::ios::trunc);
        out << R"({"name": "broken", "kind": "world3d", "assets": [)" << assets << "]}";
    }
    // A table that changes no colour.
    const fs::path tablePath = dir / "table.png";
    written = written && mh::saveImage(tablePath, mh::makeNeutralGradeLut(16));

    mh::Scene primary;
    SceneExit guard{&primary, &renderer};
    primary.lighting().ambient = {1.f, 1.f, 1.f};
    primary.lighting().grade.lut = mh::pathToUtf8(tablePath);
    primary.lighting().grade.strength = 1.f;
    mh::Camera* eye = addCamera(primary, {0.f, 0.f, 10.f}, 60.f, 100.f);
    if (!written || !eye)
    {
        result.check(false, "scene", "the level's files or the camera could not be made");
        return result;
    }
    eye->setBackground({0.f, 0.f, 0.f});
    mh::Material paint;
    prepareLit(paint);
    paint.setRoughness(1.f);
    mh::Node* wall = primary.createEmptyNode(&primary.root(), "Wall");
    wall->setScale({6.f, 6.f, 6.f});
    {
        auto drawn = std::make_unique<mh::GameObject>();
        drawn->setMesh(box.get());
        drawn->addMaterial(&paint);
        wall->attach(std::move(drawn));
    }

    // The colour that leads in the middle of a frame of `scene`: 'r', 'g', 'b', 'k' or '?'.
    const auto middle = [&](mh::Scene& scene) {
        mh::Image shot;
        const bool wanted = renderer.requestPresentedCapture();
        session->frame(scene, kDt, true, nullptr);
        if (!wanted || !renderer.takePresentedCapture(shot) || shot.empty())
        {
            return '?';
        }
        int c[3] = {0, 0, 0};
        for (int dy = -2; dy <= 2; ++dy)
        {
            for (int dx = -2; dx <= 2; ++dx)
            {
                const std::uint8_t* pixel = &shot.pixels[(static_cast<std::size_t>(shot.height / 2 + dy) * static_cast<std::size_t>(shot.width) +
                                                          static_cast<std::size_t>(shot.width / 2 + dx)) * 4u];
                c[0] += pixel[0];
                c[1] += pixel[1];
                c[2] += pixel[2];
            }
        }
        c[0] /= 25;
        c[1] /= 25;
        c[2] /= 25;
        if (c[0] < 40 && c[1] < 40 && c[2] < 40)
        {
            return 'k';
        }
        return c[1] > 90 && c[1] > c[0] + 50 && c[1] > c[2] + 50 ? 'g'
            : (c[0] > 90 && c[0] > c[1] + 50 && c[0] > c[2] + 50 ? 'r' : (c[2] > 90 && c[2] > c[0] + 50 && c[2] > c[1] + 50 ? 'b' : '?'));
    };

    mh::SceneManager scenes(primary, renderer, []() { return 16.f / 9.f; });
    int asked = 0;
    int came = 0;
    int whole = 0;
    bool refused = false;
    std::string said;
    std::unique_ptr<mh::Scene> kept;
    std::unique_ptr<mh::BehaviourSystem> keptBehaviours;
    std::function<void(mh::AsyncSceneLoad&)> handed;
    const auto ask = [&]() {
        ++asked;
        return scenes.loadSceneAsync(mh::pathToUtf8(levelPath), handed);
    };
    handed = [&](mh::AsyncSceneLoad& load) {
        ++came;
        if (!load.ok || !load.scene)
        {
            refused = true;
            said = load.error;
            return;
        }
        int pictures = 0;
        for (int i = 0; i < kPictures; ++i)
        {
            const mh::Material* material = load.scene->material("M" + std::to_string(i));
            pictures += material && material->albedo() ? 1 : 0;
        }
        whole += pictures == kPictures ? 1 : 0;
        // The next is asked for at once: it is being read while this one is destroyed, on
        // this thread, when the call returns with the scene still in `load`.
        if (asked < kLoads)
        {
            ask();
        }
        if (!kept)
        {
            kept = std::move(load.scene);
            keptBehaviours = std::move(load.behaviours);
            load.levelScript = nullptr;
        }
    };

    // The wall's picture: a new texture every frame, green on the even ones.
    std::unique_ptr<mh::Texture> shown;
    int frames = 0;
    int dropped = 0;
    int waits = 0;
    bool pictures = true;
    // Frames after which the renderer held the scene's table, and frames after which it
    // did not: the frame gives it the table, and nothing on this thread takes it back.
    int graded = 0;
    int ungraded = 0;
    const auto paintedFrame = [&]() {
        std::unique_ptr<mh::Texture> fresh = renderer.createTexture(frames % 2 == 0 ? solid(64, 30, 200, 30) : solid(64, 30, 30, 210));
        pictures = pictures && fresh != nullptr;
        paint.setAlbedo(fresh.get());
        if (shown)
        {
            // The frame before this one read it and may not have finished.
            if (frames % 4 == 0)
            {
                renderer.waitIdle();
                ++waits;
            }
            renderer.forgetTexture(shown.get());
            shown.reset();
            ++dropped;
        }
        shown = std::move(fresh);
        session->frame(primary, kDt, true, nullptr);
        ++frames;
        (renderer.colorGradeLut() != nullptr ? graded : ungraded) += 1;
    };

    const double start = seconds();
    const bool queued = ask();
    while (queued && !refused && came < kLoads && seconds() - start < 60.0)
    {
        paintedFrame();
        scenes.dispatchAsyncCallbacks();
    }
    const float tookMs = static_cast<float>((seconds() - start) * 1000.0);
    result.extra["loadsMs"] = tookMs;
    result.extra["frames"] = static_cast<float>(frames);

    // The level that cannot be read, each time as the one before is handed over.
    int brokenAsked = 0;
    int brokenCame = 0;
    int brokenRefused = 0;
    std::string brokenSaid;
    std::function<void(mh::AsyncSceneLoad&)> handedBroken;
    const auto askBroken = [&]() {
        ++brokenAsked;
        return scenes.loadSceneAsync(mh::pathToUtf8(brokenPath), handedBroken);
    };
    handedBroken = [&](mh::AsyncSceneLoad& load) {
        ++brokenCame;
        if (!load.ok && !load.scene && !load.error.empty())
        {
            ++brokenRefused;
            brokenSaid = load.error;
        }
        if (brokenAsked < kBroken)
        {
            askBroken();
        }
    };
    const int framesBeforeBroken = frames;
    // Only a renderer that uploads on the frame thread alone refuses to read a scene on
    // another, and it says that and nothing else. A load that fails for any other reason,
    // or on a renderer that does read on another thread, is a load that failed.
    const bool frameThreadOnly = session->type() == mh::RendererType::WebGPU && refused && whole == 0 && came == 1 &&
                                 said == "this renderer cannot upload off the main thread";
    if (!frameThreadOnly)
    {
        const double brokenStart = seconds();
        const bool brokenQueued = askBroken();
        while (brokenQueued && brokenCame < kBroken && seconds() - brokenStart < 60.0)
        {
            paintedFrame();
            scenes.dispatchAsyncCallbacks();
        }
    }

    if (frameThreadOnly)
    {
        // A renderer that uploads on the frame thread only says so, and reads nothing here.
        result.check(
            !kept,
            "load thread",
            "this renderer does not read a scene on another thread, and says so: " + said);
    }
    else
    {
        result.check(
            queued && came == kLoads && whole == kLoads && !refused,
            "loads",
            std::to_string(came) + " of " + std::to_string(kLoads) + " levels were handed over, " + std::to_string(whole) +
                " of them with their " + std::to_string(kPictures) + " pictures, in " + num(tookMs) + " ms" +
                (refused ? "; one was handed over as failed: " + (said.empty() ? std::string("with no reason given") : said) : std::string()));
        result.check(
            pictures && frames >= kLoads && dropped >= frames - 1,
            "frames",
            std::to_string(frames) + " frames were drawn meanwhile, each with a texture of its own; " + std::to_string(dropped) +
                " were let go of with the frame that read them maybe in flight, " + std::to_string(waits) + " of them after a wait for the GPU");
        result.check(
            brokenCame == kBroken && brokenRefused == kBroken,
            "a level that cannot be read",
            std::to_string(brokenCame) + " of " + std::to_string(kBroken) + " loads of a level with its pictures and no nodes were handed over, " +
                std::to_string(brokenRefused) + " of them as failed and with no scene (" + brokenSaid + "), in " +
                std::to_string(frames - framesBeforeBroken) + " frames");
        result.check(
            graded > 0 && ungraded == 0,
            "the frame's grade",
            "the renderer held the table of the scene on screen after " + std::to_string(graded) + " of " + std::to_string(frames) +
                " frames, and had lost it after " + std::to_string(ungraded));
        // Still drawing right: the wall with the last picture, then the level that was kept.
        paintedFrame();
        const char wallSeen = middle(primary);
        const char wallWant = (frames - 1) % 2 == 0 ? 'g' : 'b';
        char levelSeen = '?';
        if (kept)
        {
            kept->lighting().ambient = {1.f, 1.f, 1.f};
            if (mh::Camera* levelEye = addCamera(*kept, {0.f, 0.f, 10.f}, 60.f, 100.f))
            {
                levelEye->setBackground({0.f, 0.f, 0.f});
                for (int i = 0; i < 3; ++i)
                {
                    session->frame(*kept, kDt, true, nullptr);
                }
                levelSeen = middle(*kept);
            }
        }
        result.check(
            wallSeen == wallWant && levelSeen == 'r',
            "pictures",
            std::string("the wall shows its last picture: ") + wallSeen + " (" + wallWant + "); the first level handed over, drawn, shows its own: " +
                levelSeen + " (r)");
    }

    paint.setAlbedo(nullptr);
    if (shown)
    {
        renderer.waitIdle();
        renderer.forgetTexture(shown.get());
        shown.reset();
    }
    if (kept)
    {
        kept->destroyGpu(renderer);
        kept.reset();
    }
    keptBehaviours.reset();
    fs::remove_all(dir, ec);
    return result;
}

// T68: rubble on the floors of what still stands. A slab on four columns, blocks of a
// destructible. Pieces dropped on it from above have to come to rest on the slab and not on
// the ground under it; pieces that begin under it stay on the ground; and when the slab is
// broken, what lay on it falls to the ground. Seen from the side, level with the slab's top.
CaseResult runT68(Session* session)
{
    CaseResult result;
    result.id = "T68";
    if (!needRenderer(session, result))
    {
        return result;
    }
    mh::RenderSystem& renderer = session->renderer();
    if (!renderer.compute())
    {
        result.check(true, "floors", "this renderer does not compute: there is no rubble");
        return result;
    }
    constexpr float kDt = 1.f / 60.f;
    namespace fs = std::filesystem;
    const fs::path dir = fs::temp_directory_path() / "mh-bench-t68";
    std::error_code ec;
    fs::remove_all(dir, ec);
    fs::create_directories(dir, ec);
    const fs::path scenePath = dir / "floors.json";
    {
        std::ofstream out(scenePath, std::ios::binary | std::ios::trunc);
        out << R"({"name": "floors", "kind": "world3d", "rubbleFloors": true, "assets": [
            {"id": "Red", "type": "material", "shader": "gbuffer", "albedoColor": [0.8, 0.15, 0.1], "roughness": 0.9}], "nodes": []})";
    }
    mh::Scene scene;
    SceneExit guard{&scene, &renderer};
    if (!scene.load(scenePath, renderer, 16.f / 9.f))
    {
        result.check(false, "scene", "the scene did not load");
        return result;
    }
    scene.setPhysicsEnabled(true);
    scene.lighting().ambient = {0.5f, 0.5f, 0.5f};
    addSun(scene, false);
    // Level with the slab's top, twenty metres away: a metre is a known share of the picture.
    constexpr float kTop = 3.2f;
    constexpr float kAway = 20.f;
    constexpr float kFov = 60.f;
    mh::Camera* camera = addCamera(scene, {0.f, kTop, kAway}, kFov, 300.f);
    if (!camera)
    {
        result.check(false, "scene", "the camera could not be made");
        return result;
    }
    camera->setBackground({0.45f, 0.6f, 0.85f});
    mh::Node* ground = scene.createEmptyNode(&scene.root(), "Ground");
    ground->setPosition({0.f, -0.5f, 0.f});
    scene.addCollider(ground)->setHalfExtents({100.f, 0.5f, 100.f});
    // The table: four columns and a slab of 6 m by 6 m on them, whose top is 3.2 up.
    mh::Node* tableNode = scene.createDestructibleNode(&scene.root(), "Table");
    mh::Destructible* table = nullptr;
    for (const auto& object : tableNode->objects())
    {
        table = object && object->asDestructible() ? object->asDestructible() : table;
    }
    if (!table)
    {
        result.check(false, "scene", "the destructible could not be made");
        return result;
    }
    constexpr int kSlab = 4;
    {
        std::vector<mh::DestructibleBlock> blocks;
        for (int corner = 0; corner < 4; ++corner)
        {
            mh::DestructibleBlock column;
            column.position = {(corner & 1) ? 2.75f : -2.75f, 1.5f, (corner & 2) ? 2.75f : -2.75f};
            column.halfExtents = {0.25f, 1.5f, 0.25f};
            blocks.push_back(column);
        }
        mh::DestructibleBlock slab;
        slab.position = {0.f, 3.1f, 0.f};
        slab.halfExtents = {3.f, 0.1f, 3.f};
        blocks.push_back(slab);
        table->setBlocks(std::move(blocks));
        table->setWarning(0.f);
    }
    mh::Material groundMaterial;
    prepareLit(groundMaterial);
    groundMaterial.setAlbedoColor({0.2f, 0.3f, 0.2f});
    mh::Material slabMaterial;
    prepareLit(slabMaterial);
    slabMaterial.setAlbedoColor({0.5f, 0.5f, 0.55f});
    auto box = makeBox(0.f);
    const mh::Matrix4 groundWorld = mh::Matrix4::translation({0.f, -0.5f, 0.f}) * mh::Matrix4::scale({200.f, 1.f, 200.f});
    const mh::Matrix4 slabWorld = mh::Matrix4::translation({0.f, 3.1f, 0.f}) * mh::Matrix4::scale({6.f, 0.2f, 6.f});
    session->onDraw = [&]() {
        renderer.drawMesh(*box, groundMaterial, groundWorld, 0, box->indexCount());
        // The slab, for as long as it stands: the blocks given by hand have no mesh of their own.
        if (table->block(kSlab).standing)
        {
            renderer.drawMesh(*box, slabMaterial, slabWorld, 0, box->indexCount());
        }
    };
    // A piece: a cube of 0.3 m, of the scene's red.
    constexpr float kPiece = 0.3f;
    mh::Rubble& rubble = scene.rubble();
    mh::RubbleShape cube;
    cube.mesh = std::shared_ptr<mh::Mesh>(makeBox(0.f).release());
    cube.ranges = {{0, cube.mesh->indexCount()}};
    cube.materialIds = {"Red"};
    cube.halfExtents = {0.5f, 0.5f, 0.5f};
    const int shape = rubble.addShape(cube);
    const auto drop = [&](const mh::vector3& at) {
        rubble.spawn(shape, mh::Matrix4::translation(at) * mh::Matrix4::scale({kPiece, kPiece, kPiece}), {}, {});
    };
    // The scene finds the place and the floors by itself, from its destructible.
    for (int i = 0; i < 10; ++i)
    {
        session->frame(scene, kDt, true, nullptr);
    }
    const bool stands = table->standingCount() == 5 && rubble.floorCount() == 5;
    const auto shoot = [&](mh::Image& shot, const char* name) {
        const bool wanted = renderer.requestPresentedCapture();
        session->frame(scene, kDt, true, nullptr);
        const bool taken = wanted && renderer.takePresentedCapture(shot) && !shot.empty();
        const char* dump = std::getenv("MH_BENCH_DUMP");
        if (dump && taken)
        {
            const fs::path file = fs::path(dump) /
                (std::string(session->rendererName()) + "-t68-" + name + "-" + std::to_string(shot.width) + "x" + std::to_string(shot.height) + ".rgba");
            if (std::FILE* out = std::fopen(file.string().c_str(), "wb"))
            {
                std::fwrite(shot.pixels.data(), 1, shot.pixels.size(), out);
                std::fclose(out);
            }
        }
        return taken;
    };
    // How many pixels of the pieces' red a part of the picture has: from x0 to x1 metres to
    // the right of the middle, and from y0 to y1 metres over the slab's top, as they are seen
    // at the table's distance.
    const auto reds = [&](const mh::Image& shot, float x0, float x1, float y0, float y1) {
        const float scale = static_cast<float>(shot.height) * 0.5f / (kAway * std::tan(kFov * 0.5f * 3.14159265f / 180.f));
        const int left = std::clamp(static_cast<int>(static_cast<float>(shot.width) * 0.5f + x0 * scale), 0, shot.width - 1);
        const int right = std::clamp(static_cast<int>(static_cast<float>(shot.width) * 0.5f + x1 * scale), 0, shot.width - 1);
        const int top = std::clamp(static_cast<int>(static_cast<float>(shot.height) * 0.5f - y1 * scale), 0, shot.height - 1);
        const int bottom = std::clamp(static_cast<int>(static_cast<float>(shot.height) * 0.5f - y0 * scale), 0, shot.height - 1);
        int count = 0;
        for (int y = top; y <= bottom; ++y)
        {
            for (int x = left; x <= right; ++x)
            {
                const std::uint8_t* pixel = &shot.pixels[(static_cast<std::size_t>(y) * shot.width + x) * 4];
                count += static_cast<int>(pixel[0]) - std::max(static_cast<int>(pixel[1]), static_cast<int>(pixel[2])) > 35 ? 1 : 0;
            }
        }
        return count;
    };
    // Just over the slab's top, and at the ground: the pieces are two metres nearer or
    // farther than the table's middle, so a tenth more or less of these heights.
    const auto onSlab = [&](const mh::Image& shot, float x0, float x1) { return reds(shot, x0, x1, 0.04f, 0.75f); };
    const auto onGround = [&](const mh::Image& shot, float x0, float x1) { return reds(shot, x0, x1, -3.65f, -2.5f); };

    // ---- A hundred pieces dropped on the left half of the slab from three metres over it,
    // and forty that begin under its right half, half way up to it.
    for (int i = 0; i < 100; ++i)
    {
        drop({-2.5f + 0.2f * static_cast<float>(i % 10), 6.f + 0.05f * static_cast<float>(i / 10), -1.8f + 0.4f * static_cast<float>(i / 10)});
    }
    for (int i = 0; i < 40; ++i)
    {
        drop({0.7f + 0.2f * static_cast<float>(i % 10), 1.5f, -0.6f + 0.4f * static_cast<float>(i / 10)});
    }
    for (int i = 0; i < 360; ++i)
    {
        session->frame(scene, kDt, true, nullptr);
    }
    mh::Image lying;
    const bool lyingTaken = shoot(lying, "on-the-slab");
    const int leftOnSlab = lyingTaken ? onSlab(lying, -3.4f, -0.2f) : 0;
    const int leftOnGround = lyingTaken ? onGround(lying, -3.4f, -0.2f) : 0;
    const int rightOnSlab = lyingTaken ? onSlab(lying, 0.2f, 3.4f) : 0;
    const int rightOnGround = lyingTaken ? onGround(lying, 0.2f, 3.4f) : 0;
    result.extra["leftOnSlab"] = static_cast<float>(leftOnSlab);
    result.extra["leftOnGround"] = static_cast<float>(leftOnGround);
    result.extra["rightOnSlab"] = static_cast<float>(rightOnSlab);
    result.extra["rightOnGround"] = static_cast<float>(rightOnGround);
    result.check(
        stands && lyingTaken && rubble.spawned() == 140 && leftOnSlab > 150 && leftOnGround * 20 < leftOnSlab,
        "on the floor",
        "100 pieces dropped on a slab that stands on four columns lie on it: " + std::to_string(leftOnSlab) + " pixels of them just over its top, and " +
            std::to_string(leftOnGround) + " on the ground under it (" + std::to_string(rubble.floorCount()) + " floors given)");
    result.check(
        lyingTaken && rightOnGround > 60 && rightOnSlab * 20 < rightOnGround,
        "under the floor",
        "40 pieces that began under the slab lie on the ground: " + std::to_string(rightOnGround) + " pixels of them there, and " +
            std::to_string(rightOnSlab) + " over the slab's top");

    // ---- The slab is broken: what lay on it falls to the ground.
    const bool broke = table->breakBlock(kSlab);
    for (int i = 0; i < 300; ++i)
    {
        session->frame(scene, kDt, true, nullptr);
    }
    mh::Image fallen;
    const bool fallenTaken = shoot(fallen, "fallen");
    const int stillOnSlab = fallenTaken ? onSlab(fallen, -3.4f, -0.2f) : 0;
    const int nowOnGround = fallenTaken ? onGround(fallen, -3.4f, -0.2f) : 0;
    result.extra["stillOnSlab"] = static_cast<float>(stillOnSlab);
    result.extra["nowOnGround"] = static_cast<float>(nowOnGround);
    result.check(
        broke && fallenTaken && rubble.floorCount() == 4 && nowOnGround > 150 && stillOnSlab * 20 < nowOnGround,
        "the floor gone",
        "five seconds after the slab was broken, what lay on it is on the ground: " + std::to_string(nowOnGround) + " pixels of the pieces there, and " +
            std::to_string(stillOnSlab) + " where the slab's top was");
    session->onDraw = nullptr;
    return result;
}

// T67: a normal map in two channels on the GPU (BC5, TextureCodec.h). A wall lit from one
// side is drawn with a normal map that leans every normal one way, then the other, each as
// an image, as BC7 blocks and as BC5 blocks. The two leans must light the wall differently,
// or the map did nothing; and each kind of copy must light it as the image does: the BC5
// copy has no blue, and the shader works the normal's z out.
CaseResult runT67(Session* session)
{
    CaseResult result;
    result.id = "T67";
    if (!needRenderer(session, result))
    {
        return result;
    }
    mh::RenderSystem& renderer = session->renderer();
    constexpr float kDt = 1.f / 60.f;
    // A map of one normal, leaning 37 degrees along the surface's tangent.
    const auto leaning = [](float x) {
        mh::Image map;
        map.width = 64;
        map.height = 64;
        map.format = mh::PixelFormat::RGBA8Unorm;
        map.pixels.resize(64u * 64u * 4u);
        const float z = std::sqrt(std::max(1.f - x * x, 0.f));
        for (std::size_t at = 0; at < map.pixels.size(); at += 4)
        {
            map.pixels[at] = static_cast<std::uint8_t>(std::lround((x * 0.5f + 0.5f) * 255.f));
            map.pixels[at + 1] = 128;
            map.pixels[at + 2] = static_cast<std::uint8_t>(std::lround((z * 0.5f + 0.5f) * 255.f));
            map.pixels[at + 3] = 255;
        }
        return map;
    };
    const mh::Image maps[2] = {leaning(-0.6f), leaning(0.6f)};
    mh::CompressedImage two[2];
    mh::CompressedImage one[2];
    bool made = true;
    for (int lean = 0; lean < 2; ++lean)
    {
        made = made && mh::compressImageBc5(maps[lean], two[lean], 1) && mh::compressImageBc7(maps[lean], one[lean], 1);
    }
    if (!made)
    {
        result.check(false, "maps", "the maps could not be compressed");
        return result;
    }
    if (!renderer.supportsCompressedTextures())
    {
        // It is given the image, which the engine reads from the copy with its blue worked out.
        mh::Image read;
        const bool decoded = mh::decodeCompressedImage(two[0], read) && read.pixels.size() == maps[0].pixels.size();
        const int blue = decoded ? read.pixels[2] : 0;
        result.check(
            decoded && std::abs(blue - static_cast<int>(maps[0].pixels[2])) <= 3 && renderer.createCompressedTexture(two[0]) == nullptr,
            "compressed textures",
            "this renderer samples no compressed texture and is given the image: read from the two-channel copy, its blue is " +
                std::to_string(blue) + " where the image has " + std::to_string(static_cast<int>(maps[0].pixels[2])));
        return result;
    }

    mh::Scene scene;
    SceneExit guard{&scene, &renderer};
    scene.lighting().ambient = {0.02f, 0.02f, 0.02f};
    mh::Camera* eye = addCamera(scene, {0.f, 0.f, 5.f}, 60.f, 50.f);
    if (!eye)
    {
        result.check(false, "scene", "the camera could not be made");
        return result;
    }
    eye->setBackground({0.f, 0.f, 0.f});
    mh::Node* sunNode = scene.createLightNode(&scene.root(), "Sun");
    for (const auto& object : sunNode->objects())
    {
        if (mh::Light* light = object ? object->asLight() : nullptr)
        {
            light->setType(mh::LightType::Directional);
            light->setCastShadows(false);
            light->setIntensity(2.f);
        }
    }
    // The box is shaded as if every face looked up, with its tangent along x: the light
    // comes down from one side of x.
    sunNode->setEulerDegrees({-45.f, 90.f, 0.f});
    const std::unique_ptr<mh::Mesh> box = makeBox(0.f);
    mh::Material paint;
    prepareLit(paint);
    paint.setRoughness(1.f);
    mh::Node* wall = scene.createEmptyNode(&scene.root(), "Wall");
    wall->setScale({4.f, 4.f, 0.5f});
    {
        auto drawn = std::make_unique<mh::GameObject>();
        drawn->setMesh(box.get());
        drawn->addMaterial(&paint);
        wall->attach(std::move(drawn));
    }
    // How bright the middle of the picture is with a map on the wall, 0 to 255. -1: no picture.
    const auto shade = [&](mh::Texture* map) {
        paint.setNormal(map);
        for (int i = 0; i < 4; ++i)
        {
            session->frame(scene, kDt, true, nullptr);
        }
        mh::Image shot;
        const bool wanted = renderer.requestPresentedCapture();
        session->frame(scene, kDt, true, nullptr);
        if (!wanted || !renderer.takePresentedCapture(shot) || shot.empty())
        {
            return -1.f;
        }
        int sum = 0;
        for (int dy = -3; dy <= 3; ++dy)
        {
            for (int dx = -3; dx <= 3; ++dx)
            {
                const std::uint8_t* pixel = &shot.pixels[(static_cast<std::size_t>(shot.height / 2 + dy) * static_cast<std::size_t>(shot.width) +
                                                          static_cast<std::size_t>(shot.width / 2 + dx)) * 4u];
                sum += pixel[0] + pixel[1] + pixel[2];
            }
        }
        return static_cast<float>(sum) / (49.f * 3.f);
    };
    float image[2] = {-1.f, -1.f};
    float bc7[2] = {-1.f, -1.f};
    float bc5[2] = {-1.f, -1.f};
    bool textures = true;
    for (int lean = 0; lean < 2; ++lean)
    {
        std::unique_ptr<mh::Texture> plain = renderer.createTexture(maps[lean]);
        std::unique_ptr<mh::Texture> blocks = renderer.createCompressedTexture(one[lean]);
        std::unique_ptr<mh::Texture> channels = renderer.createCompressedTexture(two[lean]);
        textures = textures && plain && blocks && channels;
        if (plain && blocks && channels)
        {
            image[lean] = shade(plain.get());
            bc7[lean] = shade(blocks.get());
            bc5[lean] = shade(channels.get());
        }
        paint.setNormal(nullptr);
        session->frame(scene, kDt, true, nullptr);
        renderer.waitIdle();
        for (mh::Texture* texture : {plain.get(), blocks.get(), channels.get()})
        {
            if (texture)
            {
                renderer.forgetTexture(texture);
            }
        }
    }
    result.extra["imageLeft"] = image[0];
    result.extra["imageRight"] = image[1];
    result.extra["bc5Left"] = bc5[0];
    result.extra["bc5Right"] = bc5[1];
    result.check(textures && image[0] >= 0.f && image[1] >= 0.f, "textures", "the six textures were made and the wall was drawn with each");
    result.check(
        std::fabs(image[0] - image[1]) > 40.f,
        "the map matters",
        "the wall is " + num(image[0]) + " bright with the map leaning one way and " + num(image[1]) + " with it leaning the other");
    result.check(
        std::fabs(bc5[0] - image[0]) < 6.f && std::fabs(bc5[1] - image[1]) < 6.f,
        "two channels",
        "as BC5 blocks it is " + num(bc5[0]) + " and " + num(bc5[1]) + " bright, as the image " + num(image[0]) + " and " + num(image[1]));
    result.check(
        std::fabs(bc7[0] - image[0]) < 6.f && std::fabs(bc7[1] - image[1]) < 6.f,
        "four channels",
        "as BC7 blocks it is " + num(bc7[0]) + " and " + num(bc7[1]) + " bright");
    return result;
}

} // namespace bench
