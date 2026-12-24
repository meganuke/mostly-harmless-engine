#include "MostlyHarmless/TailSkin.h"

#include "MostlyHarmless/Mesh.h"
#include "MostlyHarmless/Node.h"
#include "TailMath.h"

#include <memory>
#include <utility>

namespace mh
{

namespace
{

using namespace tail;

constexpr std::size_t kMostBones = 128;

bool refuse(std::string* error, const char* why)
{
    if (error)
    {
        *error = why;
    }
    return false;
}

} // namespace

bool chainSkinLine(const Mesh& mesh, const std::string& axis, vector3& from, vector3& to)
{
    if (mesh.vertexCount() == 0)
    {
        return false;
    }
    const Aabb& box = mesh.bounds();
    const vector3 size = box.max - box.min;
    const vector3 middle = (box.min + box.max) * 0.5f;
    std::string which = axis;
    if (which == "auto")
    {
        which = size.x >= size.y && size.x >= size.z ? "x" : (size.y >= size.z ? "y" : "z");
    }
    const bool back = which.size() == 2 && which[0] == '-';
    if (which.size() != (back ? 2u : 1u))
    {
        return false;
    }
    vector3 low = middle;
    vector3 high = middle;
    switch (which.back())
    {
    case 'x':
        low.x = box.min.x;
        high.x = box.max.x;
        break;
    case 'y':
        low.y = box.min.y;
        high.y = box.max.y;
        break;
    case 'z':
        low.z = box.min.z;
        high.z = box.max.z;
        break;
    default:
        return false;
    }
    from = back ? high : low;
    to = back ? low : high;
    return true;
}

bool skinMeshToChain(const Mesh& source, const ChainSkinOptions& options, Mesh& out, std::string* error)
{
    if (source.hasSkin())
    {
        return refuse(error, "already_skinned");
    }
    const std::uint32_t count = source.vertexCount();
    if (count == 0)
    {
        return refuse(error, "empty_mesh");
    }
    std::vector<vector3> joints = options.points;
    if (joints.empty())
    {
        const int bones = options.bones < 1 ? 1 : (options.bones > static_cast<int>(kMostBones) ? static_cast<int>(kMostBones) : options.bones);
        for (int i = 0; i <= bones; ++i)
        {
            joints.push_back(mix(options.from, options.to, static_cast<float>(i) / static_cast<float>(bones)));
        }
    }
    if (joints.size() < 2 || joints.size() > kMostBones + 1)
    {
        return refuse(error, "bad_line");
    }
    for (std::size_t i = 1; i < joints.size(); ++i)
    {
        if ((joints[i] - joints[i - 1]).lengthSquared() < 1.0e-12f)
        {
            return refuse(error, "bad_line");
        }
    }

    const std::size_t bones = joints.size() - 1;
    MeshSkin skin;
    std::string path;
    for (std::size_t i = 0; i < bones; ++i)
    {
        path += (i > 0 ? "/" : "") + options.name + std::to_string(i);
        SkinNode node;
        node.path = path;
        node.parent = static_cast<std::int32_t>(i) - 1;
        node.position = i == 0 ? joints[0] : joints[i] - joints[i - 1];
        node.scale = {1.f, 1.f, 1.f};
        skin.nodes.push_back(std::move(node));
        SkinBinding binding;
        binding.node = static_cast<std::int32_t>(i);
        binding.offset = Matrix4::translation(-joints[i]);
        skin.bindings.push_back(binding);
    }
    // The last joint is where the last bone ends: a node with no vertex of its own, which is
    // the tip of the chain.
    SkinNode end;
    end.path = path + "/" + options.name + "End";
    end.parent = static_cast<std::int32_t>(bones) - 1;
    end.position = joints[bones] - joints[bones - 1];
    end.scale = {1.f, 1.f, 1.f};
    // Each bone's path holds those of the bones before it, and a mesh file keeps 1024 bytes
    // of one: past that the bones would not be found again.
    constexpr std::size_t kMostPath = 1024;
    if (end.path.size() > kMostPath)
    {
        return refuse(error, "bone_paths_too_long");
    }
    skin.nodes.push_back(std::move(end));

    const Vertex* vertices = source.vertices();
    skin.joints.assign(static_cast<std::size_t>(count) * 4, 0xFFFF);
    skin.weights.assign(static_cast<std::size_t>(count) * 4, 0.f);
    const float half = clamp01(options.smoothness) * 0.5f;
    for (std::uint32_t v = 0; v < count; ++v)
    {
        const vector3 at = vertices[v].position;
        // The nearest place of the line, as a bone and how far along it.
        std::size_t bone = 0;
        float along = 0.f;
        float nearest = 1.0e30f;
        for (std::size_t i = 0; i < bones; ++i)
        {
            const vector3 way = joints[i + 1] - joints[i];
            const float t = clamp01(dot(at - joints[i], way) / dot(way, way));
            const float distance = (at - (joints[i] + way * t)).lengthSquared();
            if (distance < nearest)
            {
                nearest = distance;
                bone = i;
                along = t;
            }
        }
        const auto rise = [](float x) { return x * x * (3.f - 2.f * x); };
        std::size_t other = bone;
        float share = 0.f;
        if (half > 0.f && along > 1.f - half && bone + 1 < bones)
        {
            other = bone + 1;
            share = rise((along - (1.f - half)) / (2.f * half));
        }
        else if (half > 0.f && along < half && bone > 0)
        {
            other = bone - 1;
            share = 1.f - rise(0.5f + along / (2.f * half));
        }
        const std::size_t slot = static_cast<std::size_t>(v) * 4;
        skin.joints[slot] = static_cast<std::uint16_t>(bone);
        skin.weights[slot] = 1.f - share;
        if (share > 0.f)
        {
            skin.joints[slot + 1] = static_cast<std::uint16_t>(other);
            skin.weights[slot + 1] = share;
        }
    }

    std::vector<Vertex> copied(vertices, vertices + count);
    std::vector<std::uint32_t> indices(source.indices(), source.indices() + source.indexCount());
    std::vector<SubMesh> parts = source.subMeshes();
    std::vector<MeshMorph> morphs;
    for (std::uint32_t i = 0; i < source.morphCount(); ++i)
    {
        morphs.push_back(*source.morph(i));
    }
    const bool coarse = source.coarseLod();
    out.clear();
    out.setCoarseLod(coarse);
    out.setVertices(std::move(copied));
    out.setIndices(std::move(indices));
    for (SubMesh& part : parts)
    {
        out.addSubMesh(std::move(part));
    }
    if (!morphs.empty())
    {
        out.setMorphs(std::move(morphs));
    }
    out.setSkin(std::move(skin));
    return true;
}

Node* addSkinNodes(Node& parent, const MeshSkin& skin)
{
    std::vector<Node*> made(skin.nodes.size(), nullptr);
    Node* first = nullptr;
    for (std::size_t i = 0; i < skin.nodes.size(); ++i)
    {
        const SkinNode& joint = skin.nodes[i];
        auto node = std::make_unique<Node>();
        const std::size_t slash = joint.path.find_last_of('/');
        node->setName(slash == std::string::npos ? joint.path : joint.path.substr(slash + 1));
        node->setPosition(joint.position);
        node->setRotation(joint.rotation);
        node->setScale(joint.scale);
        Node* above = joint.parent >= 0 && static_cast<std::size_t>(joint.parent) < i ? made[static_cast<std::size_t>(joint.parent)] : &parent;
        made[i] = (above ? above : &parent)->addChild(std::move(node));
        first = first ? first : made[i];
    }
    return first;
}

} // namespace mh
