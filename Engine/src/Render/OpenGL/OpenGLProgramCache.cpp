#include "Render/OpenGL/OpenGLProgramCache.h"

#include "MostlyHarmless/Log.h"
#include "MostlyHarmless/VisualStyle.h"
#include "Platform.h"

namespace mh
{

OpenGLProgramCache::OpenGLProgramCache(ProgramFactory& programs)
    : m_programs(&programs)
{
}

OpenGLProgramCache::~OpenGLProgramCache()
{
    clear();
}

const OpenGLLinkedProgram* OpenGLProgramCache::get(const std::string& shaderName)
{
    if (shaderName.empty() || !m_programs)
    {
        logError("Material is missing a shader name");
        return nullptr;
    }

    auto it = m_entries.find(shaderName);
    if (it != m_entries.end())
    {
        return it->second.linked.valid() ? &it->second.linked : nullptr;
    }

    Entry entry;
    const auto shaderDir = executableDir() / "shaders";
    // "<name>" is <name> with its vertex shader read one instance a record
    // (OpenGLProgram::setInstanced).
    const std::string instancedSuffix = "@instanced";
    const bool instanced = shaderName.size() > instancedSuffix.size() &&
                           shaderName.compare(shaderName.size() - instancedSuffix.size(), instancedSuffix.size(), instancedSuffix) == 0;
    // "<name>@batched" is <name> with its matrices read from the batch records
    // (OpenGLProgram::setBatched).
    const std::string batchedSuffix = "@batched";
    const bool batched = shaderName.size() > batchedSuffix.size() &&
                         shaderName.compare(shaderName.size() - batchedSuffix.size(), batchedSuffix.size(), batchedSuffix) == 0;
    const std::string plainName = instanced ? shaderName.substr(0, shaderName.size() - instancedSuffix.size())
                                  : batched ? shaderName.substr(0, shaderName.size() - batchedSuffix.size())
                                            : shaderName;
    // Skin and Fresnel reuse the style's G-buffer files. Skin's stencil bit stays on the name.
    const char* source = opaqueShaderSource(plainName.c_str());
    std::string vertName = source ? source : plainName;
    std::string fragName = vertName;
    // Point shadows reuse shadow.vert. Their fragment writes radial depth.
    // The sun stays on shadow.frag, which must not write gl_FragDepth.
    if (plainName == "shadow_point")
    {
        vertName = "shadow";
        fragName = "shadow_point";
    }
    else if (shaderName == "screen_occlusion" || shaderName == "contact_shadow")
    {
        vertName = "shadow_mask";
        fragName = shaderName;
    }
    // The scene's fog is a full-screen triangle like the screen reflection.
    else if (shaderName == "distance_fog" || shaderName == "light_shafts" || shaderName == "light_shafts_apply" ||
             shaderName == "liquid_surface" || shaderName == "liquid_shadow" || shaderName == "virtual_resolve" || shaderName == "virtual_motion" ||
             shaderName == "virtual_scene_depth")
    {
        vertName = "reflection_screen";
        fragName = shaderName;
    }
    entry.vertex.reset(m_programs->create(shaderName + "_vs", ProgramType::Vertex));
    entry.vertex->setSourceFile(shaderDir / (vertName + ".vert"));
    static_cast<OpenGLProgram&>(*entry.vertex).setInstanced(instanced);
    static_cast<OpenGLProgram&>(*entry.vertex).setBatched(batched);
    entry.fragment.reset(m_programs->create(shaderName + "_fs", ProgramType::Fragment));
    entry.fragment->setSourceFile(shaderDir / (fragName + ".frag"));

    if (!entry.vertex->load() || !entry.fragment->load() ||
        !entry.linked.link(
            static_cast<OpenGLProgram&>(*entry.vertex),
            static_cast<OpenGLProgram&>(*entry.fragment)))
    {
        m_entries.emplace(shaderName, Entry{});
        return nullptr;
    }

    auto [inserted, _] = m_entries.emplace(shaderName, std::move(entry));
    return &inserted->second.linked;
}

void OpenGLProgramCache::clear()
{
    for (auto& [_, entry] : m_entries)
    {
        entry.linked.destroy();
        entry.vertex.reset();
        entry.fragment.reset();
    }
    m_entries.clear();
}

} // namespace mh
