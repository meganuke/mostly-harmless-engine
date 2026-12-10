#include "BlendFile.h"

#include "MostlyHarmless/AnimationClip.h"
#include "MostlyHarmless/Animator.h"
#include "MostlyHarmless/Asset.h"
#include "MostlyHarmless/Mesh.h"

#include <algorithm>
#include <cmath>
#include <iostream>
#include <string>

namespace
{

float maxAbsPosition(const mh::Mesh& mesh)
{
    float maxAbs = 0.f;
    const mh::Vertex* vertices = mesh.vertices();
    for (std::uint32_t i = 0; i < mesh.vertexCount(); ++i)
    {
        const mh::vector3& p = vertices[i].position;
        maxAbs = std::max(maxAbs, std::fabs(p.x));
        maxAbs = std::max(maxAbs, std::fabs(p.y));
        maxAbs = std::max(maxAbs, std::fabs(p.z));
    }
    return maxAbs;
}

float positionError(const mh::Mesh& mesh, const std::vector<mh::Vertex>& posed, float& meanOut)
{
    const mh::Vertex* bind = mesh.vertices();
    const std::uint32_t count = mesh.vertexCount();
    double sum = 0.0;
    float maxDelta = 0.f;
    for (std::uint32_t i = 0; i < count; ++i)
    {
        const mh::vector3 d = posed[i].position - bind[i].position;
        const float len = d.length();
        sum += len;
        maxDelta = std::max(maxDelta, len);
    }
    meanOut = count > 0 ? static_cast<float>(sum / count) : 0.f;
    return maxDelta;
}

const std::string* findWalk(const std::vector<std::string>& clips)
{
    for (const std::string& clip : clips)
    {
        if (clip.find("Walk") != std::string::npos)
        {
            return &clip;
        }
    }
    return nullptr;
}

}

int main(int argc, char** argv)
{
    if (argc < 3)
    {
        std::cerr << "usage: BlendCook <file.blend> <output-dir> [--no-constraints]\n";
        return 1;
    }
    const bool constraints = argc < 4 || std::string(argv[3]) != "--no-constraints";
    setBlendConstraintSolve(constraints);

    ModelImportRequest request;
    request.modelPath = argv[1];
    request.contentDir = argv[2];
    request.meshId = "cooked";
    request.axis = ModelAxis::BlenderZUp;
    request.archiveSource = false;
    request.scale = 1.f;
    request.fitOversized = false;

    const ModelImportResult cooked = importBlendFile(request);
    if (!cooked.warning.empty())
    {
        std::cout << "warning: " << cooked.warning << "\n";
    }
    if (!cooked.ok)
    {
        std::cerr << "cook failed: " << cooked.error << "\n";
        return 1;
    }

    const std::filesystem::path meshPath = request.contentDir / cooked.meshFile;
    std::unique_ptr<mh::Asset> asset = mh::Asset::load(meshPath);
    const mh::Mesh* mesh = asset ? asset->mesh() : nullptr;
    if (!mesh || !mesh->hasSkin())
    {
        std::cerr << "cooked mesh has no skin: " << meshPath.string() << "\n";
        return 1;
    }

    std::cout << "vertices " << mesh->vertexCount() << " bones " << mesh->skin()->nodes.size()
              << " bindings " << mesh->skin()->bindings.size() << " clips " << cooked.clipFiles.size()
              << " scale " << cooked.importScale << " maxAbs " << maxAbsPosition(*mesh)
              << " constraints " << (constraints ? "on" : "off") << "\n";
    const std::size_t shown = std::min<std::size_t>(8, mesh->skin()->nodes.size());
    for (std::size_t i = 0; i < shown; ++i)
    {
        const mh::SkinNode& node = mesh->skin()->nodes[i];
        std::cout << "bone " << node.path << " p " << node.position.x << " " << node.position.y << " "
                  << node.position.z << "\n";
    }

    std::vector<mh::Matrix4> palette;
    std::vector<mh::Vertex> posed;
    if (!mh::poseSkin(*mesh, nullptr, 0.f, palette))
    {
        std::cerr << "bind pose failed\n";
        return 2;
    }
    mh::deformSkinnedMesh(*mesh, palette, posed);
    float mean = 0.f;
    const float maxBind = positionError(*mesh, posed, mean);
    std::cout << "bind mean " << mean << " max " << maxBind << "\n";
    if (!(mean < 1.0e-3f && maxBind < 1.0e-2f))
    {
        std::cerr << "bind pose is not identity\n";
        return 2;
    }

    const std::string* walkRel = findWalk(cooked.clipFiles);
    if (!walkRel)
    {
        std::cerr << "no Walk clip\n";
        return 2;
    }
    const std::filesystem::path walkPath = request.contentDir / *walkRel;
    mh::AnimationClip walk;
    std::string clipError;
    if (!mh::loadAnimationClip(walkPath, walk, &clipError))
    {
        std::cerr << "walk load: " << clipError << "\n";
        return 2;
    }
    const float mid = walk.duration * 0.5f;
    if (!mh::poseSkin(*mesh, &walk, mid, palette))
    {
        std::cerr << "walk pose failed\n";
        return 2;
    }
    mh::deformSkinnedMesh(*mesh, palette, posed);
    const float maxWalk = positionError(*mesh, posed, mean);
    std::cout << "walk t " << mid << " duration " << walk.duration << " tracks " << walk.tracks.size()
              << " mean " << mean << " max " << maxWalk << "\n";
    if (!(maxWalk > 0.01f && maxWalk < 5.f))
    {
        std::cerr << "walk motion is not in range\n";
        return 2;
    }
    if (mesh->vertexCount() < 20000 || mesh->vertexCount() > 40000 || mesh->skin()->nodes.size() != 44 ||
        cooked.clipFiles.size() < 20)
    {
        std::cerr << "unexpected mesh counts\n";
        return 2;
    }
    std::cout << "ok\n";
    return 0;
}
