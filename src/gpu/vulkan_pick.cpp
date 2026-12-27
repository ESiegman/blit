// The Vulkan device picked (vulkan_pick.hpp), in gpu_pick.hpp's order.
#include "vulkan_pick.hpp"

#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

#include "gpu_pick.hpp"

namespace gpupick = blit::gpupick;

namespace {

// A battery that powers the machine (a laptop's; not a mouse's, whose scope
// is "Device").
bool on_battery_machine() {
#if defined(__linux__)
    std::error_code ec;
    for (const auto& e : std::filesystem::directory_iterator("/sys/class/power_supply", ec)) {
        auto read = [&](const char* name) {
            std::ifstream f(e.path() / name);
            std::string v;
            std::getline(f, v);
            return v;
        };
        if (read("type") == "Battery" && read("scope") != "Device") return true;
    }
#endif
    return false;
}

}  // namespace

VkPhysicalDevice vulkan_pick(VkInstance instance, VkSurfaceKHR surface, const char* prefer_said, uint32_t* family_out) {
    uint32_t n = 0;
    vkEnumeratePhysicalDevices(instance, &n, nullptr);
    std::vector<VkPhysicalDevice> all(n);
    vkEnumeratePhysicalDevices(instance, &n, all.data());
    auto set = [](const char* name) {
        const char* v = std::getenv(name);
        return v && *v;
    };
    // (BLIT_GPU_NONE=1, the tests': none of them can draw.)
    if (const char* none = std::getenv("BLIT_GPU_NONE"); none && std::strcmp(none, "1") == 0) return VK_NULL_HANDLE;
    const gpupick::Prefer prefer = gpupick::resolve(prefer_said, std::getenv("BLIT_GPU_PREFER"));
    gpupick::Situation sit;
    sit.outside = set("DRI_PRIME") || set("MESA_VK_DEVICE_SELECT");
    sit.battery = prefer == gpupick::Prefer::automatic && !sit.outside && on_battery_machine();
    // (Drawing with the CPU asked for, BLIT_SOFTWARE: a CPU's first.)
    const char* soft = std::getenv("BLIT_SOFTWARE");
    sit.cpu_first = soft && *soft && std::strcmp(soft, "0") != 0;
    int best = -1;
    VkPhysicalDevice chosen = VK_NULL_HANDLE;
    for (VkPhysicalDevice pd : all) {
        VkPhysicalDeviceProperties props;
        vkGetPhysicalDeviceProperties(pd, &props);
        if (props.apiVersion < VK_API_VERSION_1_1) continue;
        uint32_t qn = 0;
        vkGetPhysicalDeviceQueueFamilyProperties(pd, &qn, nullptr);
        std::vector<VkQueueFamilyProperties> qs(qn);
        vkGetPhysicalDeviceQueueFamilyProperties(pd, &qn, qs.data());
        int family = -1;
        for (uint32_t i = 0; i < qn && family < 0; ++i) {
            if (!(qs[i].queueFlags & VK_QUEUE_GRAPHICS_BIT)) continue;
            VkBool32 shows = VK_TRUE;
            if (surface) vkGetPhysicalDeviceSurfaceSupportKHR(pd, i, surface, &shows);
            if (shows) family = static_cast<int>(i);
        }
        if (family < 0) continue;
        const gpupick::Kind kind = props.deviceType == VK_PHYSICAL_DEVICE_TYPE_CPU              ? gpupick::Kind::cpu
                                   : props.deviceType == VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU   ? gpupick::Kind::discrete
                                   : props.deviceType == VK_PHYSICAL_DEVICE_TYPE_INTEGRATED_GPU ? gpupick::Kind::integrated
                                                                                                : gpupick::Kind::other;
        const int rank = gpupick::rank(kind, prefer, sit);
        if (rank > best) {
            best = rank;
            chosen = pd;
            *family_out = static_cast<uint32_t>(family);
        }
    }
    return chosen;
}

