#include "Rig.h"

#include "MostlyHarmless/Quaternion.h"

#include <cmath>
#include <fstream>
#include <string>

#include <nlohmann/json.hpp>

namespace bench
{

namespace
{

std::string boneName(int index)
{
    return "b" + std::to_string(index);
}

// Leaves the rig's clip in directory as clip.json (nowhere with no directory).
void writeClip(Rig& rig, const std::filesystem::path& directory)
{
    if (!directory.empty())
    {
        std::error_code ec;
        std::filesystem::create_directories(directory, ec);
        rig.clipFile = directory / "clip.json";
        nlohmann::json json;
        json["duration"] = rig.clip.duration;
        json["tracks"] = nlohmann::json::array();
        for (const mh::AnimTrack& item : rig.clip.tracks)
        {
            nlohmann::json entry;
            entry["path"] = item.path;
            entry["rotations"] = nlohmann::json::array();
            for (const mh::AnimQuatKey& key : item.rotations)
            {
                entry["rotations"].push_back({
                    {"t", key.time},
                    {"v", {key.value.x, key.value.y, key.value.z, key.value.w}},
                });
            }
            json["tracks"].push_back(std::move(entry));
        }
        std::ofstream out(rig.clipFile, std::ios::trunc);
        if (out)
        {
            out << json.dump(2) << "\n";
        }
    }
}

} // namespace

Rig makeCharacterRig(int quadCols, int quadRows, int bones, const std::filesystem::path& directory)
{
    if (quadCols < 1)
    {
        quadCols = 1;
    }
    if (quadRows < 1)
    {
        quadRows = 1;
    }
    if (bones < 1)
    {
        bones = 1;
    }
    if (bones > 128)
    {
        bones = 128;
    }

    const int xCount = quadCols + 1;
    const int yCount = quadRows + 1;
    const int gridCount = xCount * yCount;
    std::vector<mh::Vertex> vertices(static_cast<std::size_t>(gridCount) + 1u);
    for (int y = 0; y < yCount; ++y)
    {
        for (int x = 0; x < xCount; ++x)
        {
            mh::Vertex& vertex = vertices[static_cast<std::size_t>(y * xCount + x)];
            vertex.position = {
                -0.4f + 0.8f * (static_cast<float>(x) / static_cast<float>(quadCols)),
                1.6f * (static_cast<float>(y) / static_cast<float>(quadRows)),
                0.f};
            vertex.normal = {0.f, 0.f, 1.f};
            vertex.texCoord = {
                static_cast<float>(x) / static_cast<float>(quadCols),
                static_cast<float>(y) / static_cast<float>(quadRows)};
            vertex.tangent = {1.f, 0.f, 0.f};
            vertex.bitangentSign = 1.f;
            vertex.color = {1.f, 1.f, 1.f};
            vertex.alpha = 1.f;
        }
    }
    mh::Vertex& loose = vertices.back();
    loose.position = {3.f, 3.f, 3.f};
    loose.normal = {0.f, 1.f, 0.f};
    loose.tangent = {1.f, 0.f, 0.f};
    loose.color = {1.f, 1.f, 1.f};
    loose.alpha = 1.f;

    std::vector<std::uint32_t> indices;
    indices.reserve(static_cast<std::size_t>(quadCols * quadRows * 6));
    for (int y = 0; y < quadRows; ++y)
    {
        for (int x = 0; x < quadCols; ++x)
        {
            const std::uint32_t i0 = static_cast<std::uint32_t>(y * xCount + x);
            const std::uint32_t i1 = i0 + 1u;
            const std::uint32_t i2 = i0 + static_cast<std::uint32_t>(xCount);
            const std::uint32_t i3 = i2 + 1u;
            indices.push_back(i0);
            indices.push_back(i2);
            indices.push_back(i1);
            indices.push_back(i1);
            indices.push_back(i2);
            indices.push_back(i3);
        }
    }

    mh::MeshSkin skin;
    skin.nodes.resize(static_cast<std::size_t>(bones));
    skin.bindings.resize(static_cast<std::size_t>(bones));
    const float step = 1.6f / static_cast<float>(bones);
    for (int i = 0; i < bones; ++i)
    {
        mh::SkinNode& node = skin.nodes[static_cast<std::size_t>(i)];
        node.path = boneName(i);
        node.parent = i == 0 ? -1 : i - 1;
        node.position = i == 0 ? mh::vector3{0.f, 0.f, 0.f} : mh::vector3{0.f, step, 0.f};
        node.rotation = mh::quaternion::identity();
        node.scale = {1.f, 1.f, 1.f};
        skin.bindings[static_cast<std::size_t>(i)].node = i;
        skin.bindings[static_cast<std::size_t>(i)].offset = mh::Matrix4::identity();
    }

    const std::uint32_t vertexCount = static_cast<std::uint32_t>(vertices.size());
    skin.joints.assign(static_cast<std::size_t>(vertexCount) * 4u, 0xFFFFu);
    skin.weights.assign(static_cast<std::size_t>(vertexCount) * 4u, 0.f);
    for (int i = 0; i < gridCount; ++i)
    {
        const float y = vertices[static_cast<std::size_t>(i)].position.y;
        int bone = static_cast<int>((y / 1.6f) * static_cast<float>(bones - 1));
        if (bone < 0)
        {
            bone = 0;
        }
        if (bone >= bones)
        {
            bone = bones - 1;
        }
        const int next = bone + 1 < bones ? bone + 1 : bone;
        const int prev = bone > 0 ? bone - 1 : bone;
        const std::size_t base = static_cast<std::size_t>(i) * 4u;
        skin.joints[base + 0] = static_cast<std::uint16_t>(bone);
        skin.joints[base + 1] = static_cast<std::uint16_t>(next);
        skin.joints[base + 2] = static_cast<std::uint16_t>(prev);
        skin.weights[base + 0] = 0.6f;
        skin.weights[base + 1] = 0.25f;
        skin.weights[base + 2] = 0.15f;
    }

    Rig rig;
    rig.mesh = std::make_unique<mh::Mesh>();
    rig.mesh->setVertices(std::move(vertices));
    rig.mesh->setIndices(std::move(indices));
    rig.mesh->addSubMesh({"", 0, rig.mesh->indexCount()});
    rig.mesh->setSkin(std::move(skin));

    const mh::quaternion turned = mh::quaternion::fromAxisAngle({0.f, 0.f, 1.f}, 40.f);
    const mh::quaternion back = mh::quaternion::fromAxisAngle({0.f, 0.f, 1.f}, -25.f);
    auto track = [&](int bone, const mh::quaternion& atEnd) {
        mh::AnimTrack item;
        item.path = boneName(bone);
        item.rotations.push_back({0.f, turned});
        item.rotations.push_back({1.f, atEnd});
        return item;
    };
    rig.clip.duration = 1.f;
    rig.clip.tracks.push_back(track(0, mh::quaternion::identity()));
    rig.clip.tracks.push_back(track(bones / 2, back));

    writeClip(rig, directory);
    return rig;
}

Rig makeHumanoidRig(const std::filesystem::path& directory)
{
    struct Bone
    {
        const char* name;
        int parent;
        mh::vector3 at;
        float thick;
    };
    // Facing +Z, its left along +X, arms out. A bone's box goes to its first child, or a
    // little way on when it has none.
    const Bone bones[] = {
        {"Hips", -1, {0.f, 1.f, 0.f}, 0.11f},
        {"Spine", 0, {0.f, 1.15f, 0.f}, 0.1f},
        {"Spine2", 1, {0.f, 1.4f, 0.f}, 0.1f},
        {"Neck", 2, {0.f, 1.5f, 0.f}, 0.04f},
        {"Head", 3, {0.f, 1.6f, 0.f}, 0.09f},
        {"LeftShoulder", 2, {0.08f, 1.45f, 0.f}, 0.04f},
        {"LeftArm", 5, {0.2f, 1.45f, 0.f}, 0.045f},
        {"LeftForeArm", 6, {0.45f, 1.45f, 0.f}, 0.04f},
        {"LeftHand", 7, {0.7f, 1.45f, 0.f}, 0.035f},
        {"RightShoulder", 2, {-0.08f, 1.45f, 0.f}, 0.04f},
        {"RightArm", 9, {-0.2f, 1.45f, 0.f}, 0.045f},
        {"RightForeArm", 10, {-0.45f, 1.45f, 0.f}, 0.04f},
        {"RightHand", 11, {-0.7f, 1.45f, 0.f}, 0.035f},
        {"LeftUpLeg", 0, {0.1f, 0.95f, 0.f}, 0.07f},
        {"LeftLeg", 13, {0.1f, 0.5f, 0.f}, 0.055f},
        {"LeftFoot", 14, {0.1f, 0.08f, 0.f}, 0.045f},
        {"RightUpLeg", 0, {-0.1f, 0.95f, 0.f}, 0.07f},
        {"RightLeg", 16, {-0.1f, 0.5f, 0.f}, 0.055f},
        {"RightFoot", 17, {-0.1f, 0.08f, 0.f}, 0.045f},
    };
    const int count = static_cast<int>(sizeof(bones) / sizeof(bones[0]));
    const auto endOf = [&](int bone) {
        for (int i = 0; i < count; ++i)
        {
            if (bones[i].parent == bone && !(bone == 0 && i != 1) && !(bone == 2 && i != 3))
            {
                return bones[i].at;
            }
        }
        const std::string name = bones[bone].name;
        if (name == "Head")
        {
            return bones[bone].at + mh::vector3{0.f, 0.2f, 0.f};
        }
        if (name.find("Foot") != std::string::npos)
        {
            return bones[bone].at + mh::vector3{0.f, -0.04f, 0.16f};
        }
        return bones[bone].at + mh::vector3{name[0] == 'L' ? 0.1f : -0.1f, 0.f, 0.f};
    };

    std::vector<mh::Vertex> vertices;
    std::vector<std::uint32_t> indices;
    mh::MeshSkin skin;
    for (int b = 0; b < count; ++b)
    {
        mh::SkinNode node;
        node.parent = bones[b].parent;
        node.path = bones[b].parent >= 0 ? skin.nodes[static_cast<std::size_t>(bones[b].parent)].path + "/" + bones[b].name
                                         : std::string(bones[b].name);
        node.position = bones[b].parent >= 0 ? bones[b].at - bones[bones[b].parent].at : bones[b].at;
        node.rotation = mh::quaternion::identity();
        node.scale = {1.f, 1.f, 1.f};
        skin.nodes.push_back(node);
        mh::SkinBinding binding;
        binding.node = b;
        binding.offset = mh::Matrix4::translation(bones[b].at * -1.f);
        skin.bindings.push_back(binding);

        // A box round the bone, its eight corners all the bone's.
        const mh::vector3 from = bones[b].at;
        const mh::vector3 to = endOf(b);
        const mh::vector3 along = (to - from).normalized();
        const mh::vector3 side =
            (std::fabs(along.y) < 0.9f ? mh::cross(along, mh::vector3{0.f, 1.f, 0.f}) : mh::cross(along, mh::vector3{1.f, 0.f, 0.f}))
                .normalized();
        const mh::vector3 other = mh::cross(along, side);
        const std::uint32_t first = static_cast<std::uint32_t>(vertices.size());
        for (int corner = 0; corner < 8; ++corner)
        {
            const mh::vector3 out = side * ((corner & 1) ? 1.f : -1.f) + other * ((corner & 2) ? 1.f : -1.f);
            mh::Vertex vertex;
            vertex.position = ((corner & 4) ? to : from) + out * bones[b].thick;
            vertex.normal = (out + along * ((corner & 4) ? 0.5f : -0.5f)).normalized();
            vertex.tangent = along;
            vertex.bitangentSign = 1.f;
            vertex.texCoord = {(corner & 1) ? 1.f : 0.f, (corner & 4) ? 1.f : 0.f};
            vertex.color = {1.f, 1.f, 1.f};
            vertex.alpha = 1.f;
            vertices.push_back(vertex);
        }
        const int faces[6][4] = {{0, 1, 3, 2}, {4, 6, 7, 5}, {0, 4, 5, 1}, {2, 3, 7, 6}, {0, 2, 6, 4}, {1, 5, 7, 3}};
        for (const auto& face : faces)
        {
            // Both ways round: seen from either side, whichever way the renderer culls.
            for (int k : {0, 1, 2, 0, 2, 3, 0, 2, 1, 0, 3, 2})
            {
                indices.push_back(first + static_cast<std::uint32_t>(face[k]));
            }
        }
    }
    const std::uint32_t vertexCount = static_cast<std::uint32_t>(vertices.size());
    skin.joints.assign(static_cast<std::size_t>(vertexCount) * 4u, 0xFFFFu);
    skin.weights.assign(static_cast<std::size_t>(vertexCount) * 4u, 0.f);
    for (std::uint32_t v = 0; v < vertexCount; ++v)
    {
        skin.joints[static_cast<std::size_t>(v) * 4u] = static_cast<std::uint16_t>(v / 8u);
        skin.weights[static_cast<std::size_t>(v) * 4u] = 1.f;
    }

    Rig rig;
    rig.mesh = std::make_unique<mh::Mesh>();
    rig.mesh->setVertices(std::move(vertices));
    rig.mesh->setIndices(std::move(indices));
    rig.mesh->addSubMesh({"", 0, rig.mesh->indexCount()});
    rig.mesh->setSkin(std::move(skin));

    // A walk: legs and arms swing about X, opposite ones together, the arms let down first.
    const auto swing = [&](const char* tail, float degrees, const mh::quaternion& base) {
        mh::AnimTrack item;
        for (const mh::SkinNode& node : rig.mesh->skin()->nodes)
        {
            const std::string name(tail);
            if (node.path.size() >= name.size() && node.path.compare(node.path.size() - name.size(), name.size(), name) == 0)
            {
                item.path = node.path;
            }
        }
        const mh::vector3 axis{1.f, 0.f, 0.f};
        item.rotations.push_back({0.f, mh::quaternion::fromAxisAngle(axis, degrees) * base});
        item.rotations.push_back({0.5f, mh::quaternion::fromAxisAngle(axis, -degrees) * base});
        item.rotations.push_back({1.f, mh::quaternion::fromAxisAngle(axis, degrees) * base});
        rig.clip.tracks.push_back(item);
    };
    rig.clip.duration = 1.f;
    swing("/LeftUpLeg", 30.f, mh::quaternion::identity());
    swing("/RightUpLeg", -30.f, mh::quaternion::identity());
    swing("/LeftArm", -25.f, mh::quaternion::fromAxisAngle({0.f, 0.f, 1.f}, -70.f));
    swing("/RightArm", 25.f, mh::quaternion::fromAxisAngle({0.f, 0.f, 1.f}, 70.f));
    writeClip(rig, directory);
    return rig;
}

} // namespace bench
