#include "Render/Vulkan/VulkanProgram.h"

#include "MostlyHarmless/Log.h"
#include "Platform.h"
#include "Render/Vulkan/VulkanCommon.h"

namespace mh
{

VulkanProgram::VulkanProgram(std::string name, ProgramType type, VulkanDevice* device)
    : Program(std::move(name), type)
    , m_device(device)
{
    if (m_device)
    {
        m_device->track(this);
    }
}

VulkanProgram::~VulkanProgram()
{
    unload();
    if (m_device)
    {
        m_device->untrack(this);
    }
}

void VulkanProgram::deviceDestroyed()
{
    unload();
    m_module = VK_NULL_HANDLE;
    m_device = nullptr;
}

bool VulkanProgram::load()
{
    unload();

    if (!m_device || !m_device->device())
    {
        logError("VulkanProgram '%s' has no device", name().c_str());
        return false;
    }

    std::vector<std::uint32_t> spirv;
    if (!readBinaryFile(sourceFile(), spirv))
    {
        return false;
    }

    VkShaderModuleCreateInfo info{};
    info.sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO;
    info.codeSize = spirv.size() * sizeof(std::uint32_t);
    info.pCode = spirv.data();
    if (!vkCheck(vkCreateShaderModule(m_device->device(), &info, nullptr, &m_module), name().c_str()))
    {
        return false;
    }

    setLoaded(true);
    return true;
}

void VulkanProgram::unload()
{
    if (m_module && m_device && m_device->device())
    {
        vkDestroyShaderModule(m_device->device(), m_module, nullptr);
        m_module = VK_NULL_HANDLE;
    }
    setLoaded(false);
}

void VulkanProgram::fillPipelineStage(VkPipelineShaderStageCreateInfo& out) const
{
    out = {};
    out.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
    out.stage = (type() == ProgramType::Vertex) ? VK_SHADER_STAGE_VERTEX_BIT : VK_SHADER_STAGE_FRAGMENT_BIT;
    out.module = m_module;
    out.pName = "main";
}

VulkanProgramFactory::VulkanProgramFactory(VulkanDevice* device)
    : m_device(device)
{
}

Program* VulkanProgramFactory::create(const std::string& name, ProgramType type)
{
    return new VulkanProgram(name, type, m_device);
}

void VulkanProgramFactory::destroy(Program* program)
{
    delete program;
}

} // namespace mh
