#pragma once
// Which of a machine's Vulkan devices draws, for blit's window
// (gpu_vulkan.cpp) and for a shader being tried (shader_vulkan.cpp).
#include <vulkan/vulkan.h>

#include <cstdint>

// The device first in gpu_pick.hpp's order that can draw (and show on
// `surface`, if there is one), and the family of the queue it does so with;
// null: none. prefer: window.gpu ("" or null: automatic).
VkPhysicalDevice vulkan_pick(VkInstance instance, VkSurfaceKHR surface, const char* prefer, uint32_t* family);
