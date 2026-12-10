#include "Cases.h"

#include "Rig.h"
#include "NullRender.h"
#include "Session.h"

#include "MostlyHarmless/Animator.h"
#include "MostlyHarmless/Camera.h"
#include "MostlyHarmless/GameObject.h"
#include "MostlyHarmless/Material.h"
#include "MostlyHarmless/Asset.h"
#include "MostlyHarmless/Collider.h"
#include "MostlyHarmless/Light.h"
#include "MostlyHarmless/Log.h"
#include "MostlyHarmless/Mesh.h"
#include "MostlyHarmless/PhysicsWorld.h"
#include "MostlyHarmless/ReactiveFog.h"
#include "MostlyHarmless/Scene.h"
#include "MostlyHarmless/SkinPalette.h"

#include <atomic>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

namespace bench
{

namespace
{

std::filesystem::path scratch(const char* name)
{
    std::filesystem::path dir = std::filesystem::temp_directory_path() / "mh-bench" / name;
    std::error_code ec;
    std::filesystem::remove_all(dir, ec);
    std::filesystem::create_directories(dir, ec);
    return dir;
}

std::unique_ptr<mh::Mesh> makeGrid(int quads, float salt)
{
    const int edge = quads + 1;
    std::vector<mh::Vertex> vertices(static_cast<std::size_t>(edge * edge));
    for (int y = 0; y < edge; ++y)
    {
        for (int x = 0; x < edge; ++x)
        {
            mh::Vertex& vertex = vertices[static_cast<std::size_t>(y * edge + x)];
            vertex.position = {
                salt + static_cast<float>(x),
                static_cast<float>(y),
                (x == 0 && y == 0) ? salt * 0.001f : 0.f};
            vertex.normal = {0.f, 0.f, 1.f};
            vertex.texCoord = {
                static_cast<float>(x) / static_cast<float>(quads),
                static_cast<float>(y) / static_cast<float>(quads)};
            vertex.tangent = {1.f, 0.f, 0.f};
            vertex.bitangentSign = 1.f;
        }
    }
    std::vector<std::uint32_t> indices;
    indices.reserve(static_cast<std::size_t>(quads * quads * 6));
    for (int y = 0; y < quads; ++y)
    {
        for (int x = 0; x < quads; ++x)
        {
            const std::uint32_t i0 = static_cast<std::uint32_t>(y * edge + x);
            const std::uint32_t i1 = i0 + 1u;
            const std::uint32_t i2 = i0 + static_cast<std::uint32_t>(edge);
            const std::uint32_t i3 = i2 + 1u;
            indices.push_back(i0);
            indices.push_back(i2);
            indices.push_back(i1);
            indices.push_back(i1);
            indices.push_back(i2);
            indices.push_back(i3);
        }
    }
    auto mesh = std::make_unique<mh::Mesh>();
    mesh->setVertices(std::move(vertices));
    mesh->setIndices(std::move(indices));
    mesh->addSubMesh({"", 0, mesh->indexCount()});
    return mesh;
}

struct LoadBatch
{
    double seconds = 0.0;
    std::vector<std::uint64_t> hashes;
    int failed = 0;
};

LoadBatch loadAll(const std::vector<std::filesystem::path>& files, int threads)
{
    LoadBatch batch;
    batch.hashes.assign(files.size(), 0);
    std::atomic<int> failed{0};
    std::atomic<std::size_t> next{0};
    auto worker = [&]() {
        for (;;)
        {
            const std::size_t index = next.fetch_add(1);
            if (index >= files.size())
            {
                return;
            }
            const std::unique_ptr<mh::Asset> asset = mh::Asset::load(files[index]);
            if (!asset || !asset->mesh())
            {
                failed.fetch_add(1);
                continue;
            }
            batch.hashes[index] = hashMeshPositions(*asset->mesh());
        }
    };

    mh::setLogQuiet(true);
    const double start = seconds();
    if (threads <= 1)
    {
        worker();
    }
    else
    {
        std::vector<std::thread> pool;
        pool.reserve(static_cast<std::size_t>(threads));
        for (int i = 0; i < threads; ++i)
        {
            pool.emplace_back(worker);
        }
        for (std::thread& thread : pool)
        {
            thread.join();
        }
    }
    batch.seconds = seconds() - start;
    mh::setLogQuiet(false);
    batch.failed = failed.load();
    return batch;
}

std::uintmax_t bytesOf(const std::vector<std::filesystem::path>& files)
{
    std::uintmax_t total = 0;
    for (const std::filesystem::path& path : files)
    {
        std::error_code ec;
        total += std::filesystem::file_size(path, ec);
    }
    return total;
}

bool sameHashes(const std::vector<std::uint64_t>& a, const std::vector<std::uint64_t>& b)
{
    return a.size() == b.size() && a == b;
}

std::string msText(double seconds)
{
    std::ostringstream out;
    out.setf(std::ios::fixed);
    out.precision(1);
    out << (seconds * 1000.0) << " ms";
    return out.str();
}

void addDynamicBoxes(mh::Scene& scene, int count, float y)
{
    const int side = count > 1 ? static_cast<int>(std::sqrt(static_cast<float>(count))) + 1 : 1;
    int made = 0;
    for (int z = 0; z < side && made < count; ++z)
    {
        for (int x = 0; x < side && made < count; ++x)
        {
            mh::Node* node = scene.createEmptyNode(&scene.root(), "box");
            node->setPosition({
                (static_cast<float>(x) - static_cast<float>(side) * 0.5f) * 1.2f,
                y,
                (static_cast<float>(z) - static_cast<float>(side) * 0.5f) * 1.2f});
            mh::Collider* collider = scene.addCollider(node);
            collider->setShape(mh::ColliderShape::Box);
            collider->setHalfExtents({0.4f, 0.4f, 0.4f});
            collider->setMotionType(mh::MotionType::Dynamic);
            ++made;
        }
    }
}

double timeSteps(mh::Scene& scene, int warmup, int frames)
{
    const float dt = 1.f / 60.f;
    for (int i = 0; i < warmup; ++i)
    {
        scene.physics().step(dt, scene.root(), true);
    }
    std::vector<float> samples;
    samples.reserve(static_cast<std::size_t>(frames));
    for (int i = 0; i < frames; ++i)
    {
        const double start = seconds();
        scene.physics().step(dt, scene.root(), true);
        samples.push_back(static_cast<float>((seconds() - start) * 1000.0));
    }
    return medianOf(samples);
}

} // namespace

CaseResult runC2(Session*)
{
    CaseResult result;
    result.id = "C2";
    const std::filesystem::path dir = scratch("c2");
    const std::unique_ptr<mh::Mesh> mesh = makeGrid(4, 1.f);
    const std::filesystem::path format1 = dir / "a.mhmesh";
    const std::filesystem::path format2 = dir / "b.mhmesh";
    const bool wrote1 = mh::writeMeshBinary(*mesh, format1, 1u);
    const bool wrote2 = mh::writeMeshBinary(*mesh, format2, 2u);
    result.check(wrote1 && wrote2, "write", "format 1 and format 2");
    if (!wrote1 || !wrote2)
    {
        return result;
    }

    mh::setLogQuiet(true);
    const std::unique_ptr<mh::Asset> loaded1 = mh::Asset::load(format1);
    const std::unique_ptr<mh::Asset> loaded2 = mh::Asset::load(format2);
    mh::setLogQuiet(false);
    const bool both = loaded1 && loaded1->mesh() && loaded2 && loaded2->mesh();
    result.check(both, "read", "both files load");
    if (both)
    {
        const std::uint64_t hash1 = hashMeshPositions(*loaded1->mesh());
        const std::uint64_t hash2 = hashMeshPositions(*loaded2->mesh());
        result.check(hash1 == hash2 && hash1 != 0, "hash", "position, normal and UV match");
    }

    std::fstream file(format1, std::ios::in | std::ios::out | std::ios::binary);
    std::uint32_t vertexCount = 0;
    std::uint32_t indicesOffset = 0;
    file.seekg(20);
    file.read(reinterpret_cast<char*>(&vertexCount), 4);
    file.seekg(40);
    file.read(reinterpret_cast<char*>(&indicesOffset), 4);
    const std::uint32_t bad = vertexCount;
    file.seekp(indicesOffset);
    file.write(reinterpret_cast<const char*>(&bad), 4);
    file.close();
    mh::setLogQuiet(true);
    const std::unique_ptr<mh::Asset> rejected = mh::Asset::load(format1);
    mh::setLogQuiet(false);
    result.check(rejected == nullptr, "index", "an index out of range rejects the file");
    return result;
}

CaseResult runC3(Session*)
{
    CaseResult result;
    result.id = "C3";
    const std::filesystem::path dir = scratch("c3");
    constexpr int kCount = 32;
    std::vector<std::filesystem::path> files;
    files.reserve(kCount);
    for (int i = 0; i < kCount; ++i)
    {
        const std::unique_ptr<mh::Mesh> mesh = makeGrid(4, static_cast<float>(i + 1));
        std::filesystem::path path = dir / (std::to_string(i) + ".mhmesh");
        if (!mh::writeMeshBinary(*mesh, path, 2u))
        {
            result.check(false, "write", path.string());
            return result;
        }
        files.push_back(std::move(path));
    }
    const LoadBatch serial = loadAll(files, 1);
    const LoadBatch parallel = loadAll(files, 8);
    result.check(serial.failed == 0 && parallel.failed == 0, "load", "the 32 meshes load");
    result.check(sameHashes(serial.hashes, parallel.hashes), "hash", "eight threads same as one, mesh by mesh");
    return result;
}

CaseResult runC5(Session*)
{
    CaseResult result;
    result.id = "C5";
    const Rig rig = makeCharacterRig(4, 2, 8, scratch("c5"));
    result.check(rig.mesh && rig.mesh->hasSkin(), "mesh", "the test character has a skin");
    if (!rig.mesh)
    {
        return result;
    }

    std::vector<mh::Matrix4> bind;
    std::vector<mh::Matrix4> posed;
    const bool bindOk = mh::poseSkin(*rig.mesh, nullptr, 0.f, bind);
    const bool poseOk = mh::poseSkin(*rig.mesh, &rig.clip, 0.f, posed);
    result.check(bindOk && poseOk, "palette", "poseSkin builds the bind pose and the pose of the clip");
    if (!bindOk || !poseOk)
    {
        return result;
    }

    std::vector<mh::Vertex> bindVerts;
    std::vector<mh::Vertex> posedVerts;
    mh::deformSkinnedMesh(*rig.mesh, bind, bindVerts);
    mh::deformSkinnedMesh(*rig.mesh, posed, posedVerts);
    const mh::vector3 bindPos = bindVerts.front().position;
    const mh::vector3 posedPos = posedVerts.front().position;
    const mh::vector3 delta = posedPos - bindPos;
    const bool moved = delta.lengthSquared() > 1.0e-4f;
    const mh::vector3 loose = posedVerts.back().position;
    const bool stayed = std::fabs(loose.x - 3.f) < 1.0e-4f && std::fabs(loose.y - 3.f) < 1.0e-4f &&
                        std::fabs(loose.z - 3.f) < 1.0e-4f;
    result.check(moved, "deform", "a vertex with weight moves");
    result.check(stayed, "zero weight", "the vertex with no weight stays");
    result.check(
        true,
        "GPU",
        "the palette cannot be read back on the GPU; this test compares poseSkin with deformSkinnedMesh");
    return result;
}

CaseResult runC7(Session*)
{
    CaseResult result;
    result.id = "C7";
    mh::LightData lights[18]{};
    for (mh::LightData& light : lights)
    {
        light.type = mh::LightType::Point;
        light.castShadows = true;
        light.shadowStrength = 1.f;
    }
    lights[0].type = mh::LightType::Directional;

    int slots[18];
    const int oneSun = mh::assignShadowCubeSlots(lights, 1, slots, 18);
    result.check(oneSun == 1 && slots[0] == 0, "one sun", "a directional light that casts takes 1 cube, not 16");

    lights[0].castShadows = false;
    const int noShadow = mh::assignShadowCubeSlots(lights, 1, slots, 18);
    result.check(noShadow == 0, "no shadow", "a sun that does not cast reserves no cubes");
    lights[0].castShadows = true;

    const int packed = mh::assignShadowCubeSlots(lights, 17, slots, 18);
    result.check(packed == 16 && slots[16] == -1, "light 17", "light 17 with shadow gets no cube");
    result.check(true, "VRAM", "not measured: the engine exposes no VRAM counter");
    return result;
}

CaseResult runT7(Session*)
{
    CaseResult result;
    result.id = "T7";
    mh::Scene scene;
    scene.physics().setGravity({0.f, -9.8f, 0.f});
    mh::Node* floorNode = scene.createEmptyNode(&scene.root(), "floor");
    floorNode->setPosition({0.f, -0.5f, 0.f});
    mh::Collider* floor = scene.addCollider(floorNode);
    floor->setShape(mh::ColliderShape::Box);
    floor->setHalfExtents({40.f, 0.5f, 40.f});
    floor->setMotionType(mh::MotionType::Static);

    mh::Node* body = scene.createEmptyNode(&scene.root(), "character");
    body->setPosition({0.f, 2.f, 0.f});
    mh::Collider* capsule = scene.addCollider(body);
    capsule->setShape(mh::ColliderShape::Capsule);
    capsule->setRadius(0.3f);
    capsule->setHeight(1.2f);
    capsule->setMotionType(mh::MotionType::Dynamic);

    addDynamicBoxes(scene, 500, 4.f);
    const float median500 = static_cast<float>(timeSteps(scene, 60, 300));
    result.medianWallMs = median500;
    result.check(median500 < 2.f, "500 boxes", msText(median500 / 1000.0) + " median, bar 2 ms");

    mh::Scene heavy;
    heavy.physics().setGravity({0.f, -9.8f, 0.f});
    mh::Node* floor2 = heavy.createEmptyNode(&heavy.root(), "floor");
    floor2->setPosition({0.f, -0.5f, 0.f});
    mh::Collider* floorBody = heavy.addCollider(floor2);
    floorBody->setHalfExtents({80.f, 0.5f, 80.f});
    addDynamicBoxes(heavy, 2000, 6.f);
    const float median2000 = static_cast<float>(timeSteps(heavy, 30, 60));
    result.extra["median2000Ms"] = median2000;
    result.check(true, "2000 boxes", msText(median2000 / 1000.0) + " in 60 steps, report only");
    return result;
}

CaseResult runT13(Session*)
{
    CaseResult result;
    result.id = "T13";
    // Declared before the scene so they outlive it.
    const std::unique_ptr<mh::Mesh> mesh = makeGrid(2, 1.f);
    mh::Material material;
    mh::Scene scene;

    // 200 groups of 100 props (20 000 mesh nodes), 32 lights, 1000 sprites, one camera.
    constexpr int kGroups = 200;
    constexpr int kPerGroup = 100;
    for (int g = 0; g < kGroups; ++g)
    {
        mh::Node* group = scene.createEmptyNode(&scene.root(), "group");
        group->setPosition({static_cast<float>(g % 20) * 10.f, 0.f, static_cast<float>(g / 20) * 10.f});
        for (int i = 0; i < kPerGroup; ++i)
        {
            mh::Node* prop = scene.createEmptyNode(group, "prop");
            prop->setPosition({static_cast<float>(i % 10), 0.f, static_cast<float>(i / 10)});
            auto gameObject = std::make_unique<mh::GameObject>();
            gameObject->setMesh(mesh.get());
            gameObject->addMaterial(&material);
            prop->attach(std::move(gameObject));
        }
        if (g < 32)
        {
            scene.createLightNode(group, "light");
        }
        for (int s = 0; s < 5; ++s)
        {
            scene.createSpriteNode(group, "sprite");
        }
    }
    mh::Node* cameraNode = scene.createCameraNode(&scene.root(), "cam");
    cameraNode->setPosition({100.f, 30.f, 150.f});
    for (const auto& object : cameraNode->objects())
    {
        if (mh::Camera* camera = object ? object->asCamera() : nullptr)
        {
            scene.setMainCamera(camera);
        }
    }

    NullRender renderer;
    const float dt = 1.f / 60.f;
    for (int i = 0; i < 30; ++i)
    {
        scene.update(dt);
        scene.draw(renderer);
    }
    std::vector<float> samples;
    samples.reserve(300);
    for (int i = 0; i < 300; ++i)
    {
        const double start = seconds();
        scene.update(dt);
        scene.draw(renderer);
        samples.push_back(static_cast<float>((seconds() - start) * 1000.0));
    }
    const float median = medianOf(samples);
    result.medianWallMs = median;
    std::ostringstream text;
    text.setf(std::ios::fixed);
    text.precision(2);
    text << median << " ms median per frame (update + draw, no GPU), report only";
    result.check(true, "20 000 nodes", text.str());
    return result;
}

CaseResult runT14(Session*)
{
    CaseResult result;
    result.id = "T14";
    mh::Scene scene;
    scene.physics().setGravity({0.f, -9.8f, 0.f});
    mh::Node* floorNode = scene.createEmptyNode(&scene.root(), "floor");
    floorNode->setPosition({0.f, -0.5f, 0.f});
    mh::Collider* floor = scene.addCollider(floorNode);
    floor->setHalfExtents({200.f, 0.5f, 200.f});
    floor->setMotionType(mh::MotionType::Static);

    // 5000 static props (level geometry that never moves) and 200 falling boxes.
    for (int g = 0; g < 50; ++g)
    {
        mh::Node* group = scene.createEmptyNode(&scene.root(), "group");
        group->setPosition({static_cast<float>(g % 10) * 30.f - 150.f, 0.f, static_cast<float>(g / 10) * 30.f - 75.f});
        for (int i = 0; i < 100; ++i)
        {
            mh::Node* prop = scene.createEmptyNode(group, "prop");
            prop->setPosition({static_cast<float>(i % 10) * 2.f, 0.5f, static_cast<float>(i / 10) * 2.f});
            mh::Collider* collider = scene.addCollider(prop);
            collider->setHalfExtents({0.5f, 0.5f, 0.5f});
            collider->setMotionType(mh::MotionType::Static);
        }
    }
    addDynamicBoxes(scene, 200, 6.f);

    const float dt = 1.f / 60.f;
    for (int i = 0; i < 60; ++i)
    {
        scene.update(dt);
    }
    std::vector<float> samples;
    samples.reserve(300);
    for (int i = 0; i < 300; ++i)
    {
        const double start = seconds();
        scene.update(dt);
        samples.push_back(static_cast<float>((seconds() - start) * 1000.0));
    }
    const float median = medianOf(samples);
    result.medianWallMs = median;
    std::ostringstream text;
    text.setf(std::ios::fixed);
    text.precision(2);
    text << median << " ms median per Scene::update, report only";
    result.check(true, "5000 static + 200 dynamic", text.str());
    return result;
}

CaseResult runT15(Session*)
{
    CaseResult result;
    result.id = "T15";
    // One 64-joint skinned mesh shared by 1500 characters. Each character is an Animator
    // node with the mesh on a child, the layout Create > Animator builds.
    mh::Mesh mesh;
    {
        std::vector<mh::Vertex> vertices(3);
        vertices[1].position = {1.f, 0.f, 0.f};
        vertices[2].position = {0.f, 1.f, 0.f};
        mesh.setVertices(std::move(vertices));
        mesh.setIndices({0, 1, 2});
        mh::MeshSkin skin;
        for (int j = 0; j < 64; ++j)
        {
            mh::SkinNode joint;
            joint.path = "joint" + std::to_string(j);
            joint.parent = j - 1;
            joint.position = {0.f, 0.1f, 0.f};
            skin.nodes.push_back(joint);
            mh::SkinBinding binding;
            binding.node = j;
            binding.offset = mh::Matrix4::identity();
            skin.bindings.push_back(binding);
        }
        // Each vertex follows the last joint with full weight.
        skin.joints.assign(3u * 4u, 0xFFFFu);
        skin.weights.assign(3u * 4u, 0.f);
        for (std::size_t v = 0; v < 3; ++v)
        {
            skin.joints[v * 4] = 63;
            skin.weights[v * 4] = 1.f;
        }
        mesh.setSkin(std::move(skin));
    }
    mh::Material material;
    mh::Scene scene;
    for (int i = 0; i < 1500; ++i)
    {
        mh::Node* character = scene.createAnimatorNode(&scene.root(), "character");
        character->setPosition({static_cast<float>(i % 40) * 2.f, 0.f, static_cast<float>(i / 40) * 2.f});
        mh::Node* body = scene.createEmptyNode(character, "body");
        auto gameObject = std::make_unique<mh::GameObject>();
        gameObject->setMesh(&mesh);
        gameObject->addMaterial(&material);
        body->attach(std::move(gameObject));
    }
    mh::Node* cameraNode = scene.createCameraNode(&scene.root(), "cam");
    cameraNode->setPosition({40.f, 20.f, 80.f});

    NullRender renderer;
    const float dt = 1.f / 60.f;
    for (int i = 0; i < 30; ++i)
    {
        scene.update(dt);
        scene.draw(renderer);
    }
    std::vector<float> samples;
    samples.reserve(300);
    for (int i = 0; i < 300; ++i)
    {
        const double start = seconds();
        scene.update(dt);
        scene.draw(renderer);
        samples.push_back(static_cast<float>((seconds() - start) * 1000.0));
    }
    const float median = medianOf(samples);
    result.medianWallMs = median;
    std::ostringstream text;
    text.setf(std::ios::fixed);
    text.precision(2);
    const std::uint64_t drawsBefore = renderer.meshDraws;
    const std::uint64_t matricesBefore = renderer.skinMatrices;
    scene.draw(renderer);
    const std::uint64_t frameDraws = renderer.meshDraws - drawsBefore;
    const std::uint64_t frameMatrices = renderer.skinMatrices - matricesBefore;
    result.extra["drawsPerFrame"] = frameDraws;
    result.extra["skinMatricesPerFrame"] = frameMatrices;
    result.check(
        frameDraws == 1500 && frameMatrices == 1500ull * 64ull,
        "palettes",
        std::to_string(frameDraws) + " draws and " + std::to_string(frameMatrices) + " matrices per frame");
    text << median << " ms median per frame (update + draw, no GPU), report only";
    result.check(true, "1500 skinned meshes", text.str());
    return result;
}

CaseResult runT11(Session*)
{
    CaseResult result;
    result.id = "T11";
    constexpr int kCount = 3777;
    constexpr int kQuads = 20;
    const std::filesystem::path dir = scratch("t11");
    std::vector<std::filesystem::path> format1;
    std::vector<std::filesystem::path> format2;
    format1.reserve(kCount);
    format2.reserve(kCount);
    for (int i = 0; i < kCount; ++i)
    {
        const std::unique_ptr<mh::Mesh> mesh = makeGrid(kQuads, static_cast<float>(i));
        std::filesystem::path path1 = dir / ("f1_" + std::to_string(i) + ".mhmesh");
        std::filesystem::path path2 = dir / ("f2_" + std::to_string(i) + ".mhmesh");
        if (!mh::writeMeshBinary(*mesh, path1, 1u) || !mh::writeMeshBinary(*mesh, path2, 2u))
        {
            result.check(false, "write", "could not write the corpus");
            return result;
        }
        format1.push_back(std::move(path1));
        format2.push_back(std::move(path2));
    }

    const LoadBatch cold = loadAll(format2, 1);
    const double coldMb = cold.seconds > 0.0
                              ? (static_cast<double>(bytesOf(format2)) / (1024.0 * 1024.0)) / cold.seconds
                              : 0.0;
    result.extra["coldMbPerSec"] = coldMb;
    result.check(
        true,
        "disk",
        std::to_string(coldMb) + " MB/s on the first read. Does not fail. The system may still have the files in cache.");

    (void)loadAll(format1, 1);
    (void)loadAll(format2, 1);
    const LoadBatch warm1 = loadAll(format1, 1);
    const LoadBatch warm2 = loadAll(format2, 1);
    const LoadBatch parallel = loadAll(format2, 8);

    result.extra["format1Ms"] = warm1.seconds * 1000.0;
    result.extra["format2Ms"] = warm2.seconds * 1000.0;
    result.extra["format2ThreadsMs"] = parallel.seconds * 1000.0;
    result.check(warm1.failed == 0 && warm2.failed == 0 && parallel.failed == 0, "load", "3777 meshes in the three runs");
    result.check(
        warm2.seconds < warm1.seconds * 0.5,
        "format 2",
        msText(warm2.seconds) + " against format 1 " + msText(warm1.seconds));
    result.check(sameHashes(warm1.hashes, warm2.hashes), "hash format", "format 2 matches format 1");
    result.check(
        parallel.seconds < warm2.seconds * 0.5,
        "8 threads",
        msText(parallel.seconds) + " against one thread " + msText(warm2.seconds));
    result.check(sameHashes(parallel.hashes, warm2.hashes), "hash threads", "eight threads match the serial run");
    result.check(true, "GPU", "the upload stays on the thread of the backend and is not part of this comparison");
    return result;
}


CaseResult runT17(Session*)
{
    CaseResult result;
    result.id = "T17";
    // One reactive fog box (12 x 12 m) over a floor with a pillar, four bodies moving through
    // it. Each Scene::update of 1/30 s runs exactly one fluid step plus the movers.
    auto measure = [](int resolution) {
        mh::Scene scene;
        scene.physics().setGravity({0.f, 0.f, 0.f});
        mh::Node* floorNode = scene.createEmptyNode(&scene.root(), "floor");
        floorNode->setPosition({0.f, -0.5f, 0.f});
        mh::Collider* floor = scene.addCollider(floorNode);
        floor->setHalfExtents({20.f, 0.5f, 20.f});
        floor->setMotionType(mh::MotionType::Static);
        mh::Node* pillarNode = scene.createEmptyNode(&scene.root(), "pillar");
        pillarNode->setPosition({1.f, 1.f, 1.f});
        mh::Collider* pillar = scene.addCollider(pillarNode);
        pillar->setHalfExtents({0.4f, 1.f, 0.4f});
        pillar->setMotionType(mh::MotionType::Static);
        mh::Node* fogNode = scene.createReactiveFogNode(&scene.root(), "fog");
        fogNode->setPosition({0.f, 1.f, 0.f});
        mh::ReactiveFog* fog = fogNode->objects()[0]->asReactiveFog();
        fog->setExtents({6.f, 1.5f, 6.f});
        fog->setResolution(resolution);
        std::vector<mh::Node*> movers;
        for (int i = 0; i < 4; ++i)
        {
            mh::Node* node = scene.createEmptyNode(&scene.root(), "mover");
            mh::Collider* body = scene.addCollider(node);
            body->setShape(mh::ColliderShape::Sphere);
            body->setRadius(0.4f);
            body->setMotionType(mh::MotionType::Kinematic);
            movers.push_back(node);
        }
        const float dt = 1.f / 30.f;
        float t = 0.f;
        auto moveAll = [&]() {
            t += dt;
            for (std::size_t i = 0; i < movers.size(); ++i)
            {
                const float a = t * 0.8f + static_cast<float>(i) * 1.57f;
                movers[i]->setPosition({std::cos(a) * 4.f, 0.4f, std::sin(a * 1.3f) * 4.f});
            }
        };
        for (int i = 0; i < 30; ++i)
        {
            moveAll();
            scene.update(dt);
        }
        std::vector<float> samples;
        samples.reserve(200);
        for (int i = 0; i < 200; ++i)
        {
            moveAll();
            const double start = seconds();
            scene.update(dt);
            samples.push_back(static_cast<float>((seconds() - start) * 1000.0));
        }
        return medianOf(samples);
    };
    const float at96 = measure(96);
    const float at256 = measure(256);
    result.medianWallMs = at96;
    std::ostringstream text;
    text.setf(std::ios::fixed);
    text.precision(2);
    text << at96 << " ms per step at 96 cells, " << at256 << " ms at 256 (30 steps per second), report only";
    result.check(true, "reactive fog 12 x 12 m, 4 bodies", text.str());
    return result;
}

} // namespace bench
