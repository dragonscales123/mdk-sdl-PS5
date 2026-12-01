// MDK PS5 step E3: what the linked Vulkan driver (RADV) reports, in the terms
// SDL's GPU backend checks a physical device by (SDL_gpu_vulkan.c,
// VULKAN_INTERNAL_IsDeviceSuitable): seven 1.0 features, the device
// extensions VK_KHR_swapchain and VK_KHR_maintenance1, a graphics queue.
// Called from Program.cs (mdk_vk_report) after SDL_Init; writes text into buf.

#include <vulkan/vulkan.h>
#include <SDL3/SDL.h>
#include <SDL3/SDL_vulkan.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>

static char *out;
static size_t out_size, out_used;

static void put(const char *format, ...)
{
    if (out_used + 1 >= out_size) {
        return;
    }
    va_list args;
    va_start(args, format);
    int n = vsnprintf(out + out_used, out_size - out_used, format, args);
    va_end(args);
    if (n > 0) {
        out_used += (size_t)n < out_size - out_used ? (size_t)n : out_size - out_used - 1;
    }
}

int mdk_vk_report(char *buf, int size)
{
    out = buf;
    out_size = (size_t)size;
    out_used = 0;
    buf[0] = 0;

    if (!SDL_Vulkan_LoadLibrary(NULL)) {
        put("SDL_Vulkan_LoadLibrary failed: %s\n", SDL_GetError());
        return -1;
    }
    PFN_vkGetInstanceProcAddr gipa = (PFN_vkGetInstanceProcAddr)SDL_Vulkan_GetVkGetInstanceProcAddr();
    if (!gipa) {
        put("no vkGetInstanceProcAddr\n");
        return -1;
    }
    PFN_vkCreateInstance createInstance = (PFN_vkCreateInstance)gipa(VK_NULL_HANDLE, "vkCreateInstance");
    PFN_vkEnumerateInstanceExtensionProperties instanceExtensions =
        (PFN_vkEnumerateInstanceExtensionProperties)gipa(VK_NULL_HANDLE, "vkEnumerateInstanceExtensionProperties");
    PFN_vkEnumerateInstanceVersion instanceVersion =
        (PFN_vkEnumerateInstanceVersion)gipa(VK_NULL_HANDLE, "vkEnumerateInstanceVersion");
    if (instanceVersion) {
        uint32_t v = 0;
        instanceVersion(&v);
        put("instance version %u.%u.%u\n", VK_API_VERSION_MAJOR(v), VK_API_VERSION_MINOR(v), VK_API_VERSION_PATCH(v));
    } else {
        put("instance version: no vkEnumerateInstanceVersion (1.0)\n");
    }
    if (instanceExtensions) {
        VkExtensionProperties ext[64];
        uint32_t count = 64;
        instanceExtensions(NULL, &count, ext);
        put("instance extensions (%u):", count);
        for (uint32_t i = 0; i < count; i++) {
            put(" %s", ext[i].extensionName);
        }
        put("\n");
    }

    const char *names[] = { VK_KHR_SURFACE_EXTENSION_NAME, VK_KHR_DISPLAY_EXTENSION_NAME };
    VkApplicationInfo app = { .sType = VK_STRUCTURE_TYPE_APPLICATION_INFO, .apiVersion = VK_API_VERSION_1_0 };
    VkInstanceCreateInfo info = {
        .sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO,
        .pApplicationInfo = &app,
        .enabledExtensionCount = 2,
        .ppEnabledExtensionNames = names,
    };
    VkInstance instance = VK_NULL_HANDLE;
    VkResult r = createInstance(&info, NULL, &instance);
    if (r != VK_SUCCESS) {
        put("vkCreateInstance failed: %d\n", (int)r);
        return -1;
    }
#define LOAD(name) PFN_##name name = (PFN_##name)gipa(instance, #name)
    LOAD(vkEnumeratePhysicalDevices);
    LOAD(vkGetPhysicalDeviceProperties);
    LOAD(vkGetPhysicalDeviceFeatures);
    LOAD(vkGetPhysicalDeviceQueueFamilyProperties);
    LOAD(vkEnumerateDeviceExtensionProperties);
    LOAD(vkDestroyInstance);
    if (!vkEnumeratePhysicalDevices || !vkGetPhysicalDeviceProperties || !vkGetPhysicalDeviceFeatures ||
        !vkGetPhysicalDeviceQueueFamilyProperties || !vkEnumerateDeviceExtensionProperties) {
        put("instance functions missing\n");
        return -1;
    }

    VkPhysicalDevice devices[8];
    uint32_t deviceCount = 8;
    r = vkEnumeratePhysicalDevices(instance, &deviceCount, devices);
    put("physical devices: %u (result %d)\n", deviceCount, (int)r);
    for (uint32_t d = 0; d < deviceCount; d++) {
        VkPhysicalDeviceProperties p;
        vkGetPhysicalDeviceProperties(devices[d], &p);
        put("[%u] %s, api %u.%u.%u, driver %#x, type %d\n", d, p.deviceName, VK_API_VERSION_MAJOR(p.apiVersion),
            VK_API_VERSION_MINOR(p.apiVersion), VK_API_VERSION_PATCH(p.apiVersion), p.driverVersion, (int)p.deviceType);
        PFN_vkGetPhysicalDeviceProperties2 props2 =
            (PFN_vkGetPhysicalDeviceProperties2)gipa(instance, "vkGetPhysicalDeviceProperties2");
        if (props2) {
            VkPhysicalDeviceDriverProperties driver = { .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DRIVER_PROPERTIES };
            VkPhysicalDeviceProperties2 p2 = { .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2, .pNext = &driver };
            props2(devices[d], &p2);
            put("    driver %s (%s), conformance %u.%u.%u.%u%s\n", driver.driverName, driver.driverInfo,
                driver.conformanceVersion.major, driver.conformanceVersion.minor, driver.conformanceVersion.subminor,
                driver.conformanceVersion.patch,
                driver.conformanceVersion.major >= 1 ? "" : " (SDL ranks a device below 1.0 out unless patched)");
        }
        VkPhysicalDeviceFeatures f;
        vkGetPhysicalDeviceFeatures(devices[d], &f);
        put("    features SDL checks: independentBlend=%u imageCubeArray=%u sampleRateShading=%u | optional: "
            "depthClamp=%u shaderClipDistance=%u drawIndirectFirstInstance=%u samplerAnisotropy=%u\n",
            f.independentBlend, f.imageCubeArray, f.sampleRateShading, f.depthClamp, f.shaderClipDistance,
            f.drawIndirectFirstInstance, f.samplerAnisotropy);
        VkQueueFamilyProperties q[16];
        uint32_t queueCount = 16;
        vkGetPhysicalDeviceQueueFamilyProperties(devices[d], &queueCount, q);
        for (uint32_t i = 0; i < queueCount; i++) {
            put("    queue family %u: flags %#x, %u queues\n", i, q[i].queueFlags, q[i].queueCount);
        }
        static VkExtensionProperties ext[512];
        uint32_t extCount = 512;
        vkEnumerateDeviceExtensionProperties(devices[d], NULL, &extCount, ext);
        int swapchain = 0, maintenance1 = 0;
        put("    device extensions (%u):", extCount);
        for (uint32_t i = 0; i < extCount; i++) {
            put(" %s", ext[i].extensionName);
            swapchain |= strcmp(ext[i].extensionName, "VK_KHR_swapchain") == 0;
            maintenance1 |= strcmp(ext[i].extensionName, "VK_KHR_maintenance1") == 0;
        }
        put("\n    SDL needs: VK_KHR_swapchain=%d VK_KHR_maintenance1=%d\n", swapchain, maintenance1);
    }
    if (vkDestroyInstance) {
        vkDestroyInstance(instance, NULL);
    }
    return 0;
}
