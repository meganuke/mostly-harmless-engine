#pragma once

#include "MostlyHarmless/Program.h"
#include "Render/Vulkan/VulkanDevice.h"

#include <vulkan/vulkan.h>

namespace mh
{

class VulkanProgram final : public Program, public VulkanDeviceChild
{
public:
    VulkanProgram(std::string name, ProgramType type, VulkanDevice* device);
    ~VulkanProgram() override;

    bool load() override;
    void unload() override;
    void deviceDestroyed() override;
    const char* language() const override { return "glsl"; }

    VkShaderModule module() const { return m_module; }
    void fillPipelineStage(VkPipelineShaderStageCreateInfo& out) const;

private:
    VulkanDevice* m_device = nullptr;
    VkShaderModule m_module = VK_NULL_HANDLE;
};

class VulkanProgramFactory final : public ProgramFactory
{
public:
    explicit VulkanProgramFactory(VulkanDevice* device);

    const char* language() const override { return "glsl"; }
    Program* create(const std::string& name, ProgramType type) override;
    void destroy(Program* program) override;

private:
    VulkanDevice* m_device = nullptr;
};

} // namespace mh
