#pragma once

#include "MostlyHarmless/Log.h"
#include "Render/GpuLost.h"

#include <vulkan/vulkan.h>

namespace mh
{

inline bool vkCheck(VkResult result, const char* what)
{
    if (result == VK_SUCCESS)
    {
        return true;
    }
    // A lost device, or a wait that gave up, must not fall through into another wait.
    if (result == VK_ERROR_DEVICE_LOST || result == VK_TIMEOUT)
    {
        gpuLost(what, static_cast<int>(result));
    }
    logError("%s failed (VkResult %d)", what, static_cast<int>(result));
    return false;
}

inline void vkWaitDevice(VkDevice device, const char* what)
{
    const VkResult result = vkDeviceWaitIdle(device);
    if (result != VK_SUCCESS)
    {
        gpuLost(what, static_cast<int>(result));
    }
}

} // namespace mh
