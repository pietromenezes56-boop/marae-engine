#define VK_NO_PROTOTYPES
#include <vulkan/vulkan.h>

#define WIN32_LEAN_AND_MEAN
#ifdef _WIN32
#include <windows.h>
#else
#include <dlfcn.h>
#endif

#include "VulkanRuntimeProbe.h"

#include <algorithm>
#include <iomanip>
#include <iterator>
#include <ostream>
#include <string>
#include <vector>
#include <cstring>

namespace
{
    std::string ApiVersionString(uint32_t version)
    {
        return std::to_string(VK_API_VERSION_MAJOR(version)) + "." +
            std::to_string(VK_API_VERSION_MINOR(version)) + "." +
            std::to_string(VK_API_VERSION_PATCH(version));
    }

    const char* DeviceTypeName(VkPhysicalDeviceType type)
    {
        switch (type)
        {
        case VK_PHYSICAL_DEVICE_TYPE_INTEGRATED_GPU: return "integrated GPU";
        case VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU:   return "discrete GPU";
        case VK_PHYSICAL_DEVICE_TYPE_VIRTUAL_GPU:    return "virtual GPU";
        case VK_PHYSICAL_DEVICE_TYPE_CPU:            return "CPU Vulkan device";
        default:                                     return "other Vulkan device";
        }
    }

    template<typename Function>
    Function LoadInstanceFunction(PFN_vkGetInstanceProcAddr getProcAddr,
        VkInstance instance, const char* name)
    {
        return reinterpret_cast<Function>(getProcAddr(instance, name));
    }
}

bool VulkanRuntimeProbe::RunDiagnostics(std::ostream& output)
{
#ifdef _WIN32
    wchar_t systemDirectory[MAX_PATH + 1]{};
    const UINT systemDirectoryLength = GetSystemDirectoryW(
        systemDirectory, static_cast<UINT>(std::size(systemDirectory)));
    if (systemDirectoryLength == 0 || systemDirectoryLength >= std::size(systemDirectory))
    {
        output << "[Vulkan] Could not resolve the Windows system directory.\n";
        return false;
    }

    std::wstring loaderPath(systemDirectory, systemDirectoryLength);
    loaderPath += L"\\vulkan-1.dll";
    HMODULE loader = LoadLibraryW(loaderPath.c_str());
    if (!loader)
    {
        output << "[Vulkan] System Vulkan loader vulkan-1.dll was not found.\n";
        return false;
    }

    auto getProcAddr = reinterpret_cast<PFN_vkGetInstanceProcAddr>(
        GetProcAddress(loader, "vkGetInstanceProcAddr"));
    if (!getProcAddr)
    {
        output << "[Vulkan] Loader is present but vkGetInstanceProcAddr is missing.\n";
        FreeLibrary(loader);
        return false;
    }

    uint32_t loaderVersion = VK_API_VERSION_1_0;
    const auto enumerateInstanceVersion = LoadInstanceFunction<PFN_vkEnumerateInstanceVersion>(
        getProcAddr, VK_NULL_HANDLE, "vkEnumerateInstanceVersion");
    if (enumerateInstanceVersion)
    {
        const VkResult versionResult = enumerateInstanceVersion(&loaderVersion);
        if (versionResult != VK_SUCCESS)
        {
            output << "[Vulkan] Could not query loader API version (VkResult "
                << static_cast<int>(versionResult) << ").\n";
            FreeLibrary(loader);
            return false;
        }
    }

    const auto createInstance = LoadInstanceFunction<PFN_vkCreateInstance>(
        getProcAddr, VK_NULL_HANDLE, "vkCreateInstance");
    if (!createInstance)
    {
        output << "[Vulkan] Loader does not expose vkCreateInstance.\n";
        FreeLibrary(loader);
        return false;
    }

    const auto enumerateInstanceLayerProperties = LoadInstanceFunction<PFN_vkEnumerateInstanceLayerProperties>(
        getProcAddr, VK_NULL_HANDLE, "vkEnumerateInstanceLayerProperties");

    // Check for validation layers (may help with Intel UHD driver bug)
    std::vector<const char*> validationLayers;
    bool hasValidationLayers = false;
    if (enumerateInstanceLayerProperties)
    {
        uint32_t layerCount = 0;
        enumerateInstanceLayerProperties(&layerCount, nullptr);
        if (layerCount > 0)
        {
            std::vector<VkLayerProperties> availableLayers(layerCount);
            enumerateInstanceLayerProperties(&layerCount, availableLayers.data());

            output << "[Vulkan] Available validation layers:\n";
            for (const auto& layer : availableLayers)
            {
                output << "  - " << layer.layerName << "\n";
            }

            // Try to enable standard validation layers
            const char* standardLayers[] = {
                "VK_LAYER_KHRONOS_validation",
                "VK_LAYER_LUNARG_standard_validation"
            };

            for (const char* layerName : standardLayers)
            {
                bool found = false;
                for (const auto& layer : availableLayers)
                {
                    if (strcmp(layer.layerName, layerName) == 0)
                    {
                        validationLayers.push_back(layerName);
                        found = true;
                        break;
                    }
                }
                if (found)
                {
                    hasValidationLayers = true;
                    output << "[Vulkan] Enabling validation layer: " << layerName << "\n";
                }
            }
        }
    }

    VkApplicationInfo applicationInfo{};
    applicationInfo.sType = VK_STRUCTURE_TYPE_APPLICATION_INFO;
    applicationInfo.pApplicationName = "Marae Engine Vulkan Probe";
    applicationInfo.applicationVersion = VK_MAKE_API_VERSION(0, 0, 1, 0);
    applicationInfo.pEngineName = "Marae Engine";
    applicationInfo.engineVersion = VK_MAKE_API_VERSION(0, 0, 1, 0);
    // Request the baseline API so the probe can run on older Vulkan drivers too.
    applicationInfo.apiVersion = VK_API_VERSION_1_0;

    VkInstanceCreateInfo instanceInfo{};
    instanceInfo.sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO;
    instanceInfo.pApplicationInfo = &applicationInfo;
    instanceInfo.enabledLayerCount = static_cast<uint32_t>(validationLayers.size());
    instanceInfo.ppEnabledLayerNames = validationLayers.data();

    VkInstance instance = VK_NULL_HANDLE;
    const VkResult createResult = createInstance(&instanceInfo, nullptr, &instance);
    if (createResult != VK_SUCCESS || instance == VK_NULL_HANDLE)
    {
        output << "[Vulkan] Instance creation failed (VkResult "
            << static_cast<int>(createResult) << ").\n";
        FreeLibrary(loader);
        return false;
    }

    const auto destroyInstance = LoadInstanceFunction<PFN_vkDestroyInstance>(
        getProcAddr, instance, "vkDestroyInstance");
    const auto enumeratePhysicalDevices = LoadInstanceFunction<PFN_vkEnumeratePhysicalDevices>(
        getProcAddr, instance, "vkEnumeratePhysicalDevices");
    const auto getPhysicalDeviceProperties = LoadInstanceFunction<PFN_vkGetPhysicalDeviceProperties>(
        getProcAddr, instance, "vkGetPhysicalDeviceProperties");
    const auto getQueueFamilyProperties = LoadInstanceFunction<PFN_vkGetPhysicalDeviceQueueFamilyProperties>(
        getProcAddr, instance, "vkGetPhysicalDeviceQueueFamilyProperties");
    const auto enumerateDeviceExtensions = LoadInstanceFunction<PFN_vkEnumerateDeviceExtensionProperties>(
        getProcAddr, instance, "vkEnumerateDeviceExtensionProperties");

    bool succeeded = false;
    bool hasIntelUHD = false;
    if (!destroyInstance || !enumeratePhysicalDevices || !getPhysicalDeviceProperties ||
        !getQueueFamilyProperties || !enumerateDeviceExtensions)
    {
        output << "[Vulkan] Required capability-query functions are unavailable; device is not approved.\n";
    }
    else
    {
        uint32_t deviceCount = 0;
        VkResult result = enumeratePhysicalDevices(instance, &deviceCount, nullptr);
        if (result == VK_SUCCESS && deviceCount > 0)
        {
            std::vector<VkPhysicalDevice> devices(deviceCount, VK_NULL_HANDLE);
            result = enumeratePhysicalDevices(instance, &deviceCount, devices.data());
            if (result == VK_SUCCESS)
            {
                output << "[Vulkan] Loader API " << ApiVersionString(loaderVersion)
                    << "; found " << deviceCount << " device(s):\n";
                for (uint32_t i = 0; i < deviceCount; ++i)
                {
                    VkPhysicalDeviceProperties properties{};
                    getPhysicalDeviceProperties(devices[i], &properties);
                    std::string deviceName(properties.deviceName);

                    bool hasGraphicsQueue = false;
                    uint32_t familyCount = 0;
                    getQueueFamilyProperties(devices[i], &familyCount, nullptr);
                    std::vector<VkQueueFamilyProperties> queueFamilies(familyCount);
                    if (familyCount > 0)
                    {
                        getQueueFamilyProperties(devices[i], &familyCount, queueFamilies.data());
                        for (const VkQueueFamilyProperties& family : queueFamilies)
                        {
                            if (family.queueCount > 0 && (family.queueFlags & VK_QUEUE_GRAPHICS_BIT))
                            {
                                hasGraphicsQueue = true;
                                break;
                            }
                        }
                    }

                    uint32_t extensionCount = 0;
                    VkResult extensionResult = enumerateDeviceExtensions(
                        devices[i], nullptr, &extensionCount, nullptr);
                    std::vector<VkExtensionProperties> extensions;
                    if (extensionResult == VK_SUCCESS && extensionCount > 0)
                    {
                        extensions.resize(extensionCount);
                        extensionResult = enumerateDeviceExtensions(
                            devices[i], nullptr, &extensionCount, extensions.data());
                    }
                    const bool hasSwapchain = extensionResult == VK_SUCCESS &&
                        std::any_of(extensions.begin(), extensions.end(), [](const VkExtensionProperties& extension)
                        {
                            return std::strcmp(extension.extensionName, VK_KHR_SWAPCHAIN_EXTENSION_NAME) == 0;
                        });

                    // The installed UI backend requests Vulkan 1.0 and needs a
                    // graphics queue plus VK_KHR_swapchain. Surface/present
                    // support is checked again against the real window by the
                    // backend before the editor switches away from OpenGL.
                    const bool apiSupported = VK_API_VERSION_MAJOR(properties.apiVersion) >= 1;
                    const bool baselineSupported = apiSupported && hasGraphicsQueue && hasSwapchain;

                    // Detect legacy Intel integrated adapters with a recorded
                    // driver crash in this engine. Keep this risk check
                    // independent of generic Vulkan feature reporting.
                    bool isIntelUHD = (deviceName.find("Intel(R) UHD") != std::string::npos) ||
                                     (deviceName.find("Intel HD Graphics") != std::string::npos);
                    output << "  - " << deviceName << " [vendor 0x" << std::hex << properties.vendorID
                        << ", device 0x" << properties.deviceID << std::dec << "] ("
                        << DeviceTypeName(properties.deviceType) << ", API "
                        << ApiVersionString(properties.apiVersion) << ", driver "
                        << properties.driverVersion << "): ";
                    if (isIntelUHD)
                    {
                        hasIntelUHD = true;
                        output << "BLOCKED by Marae legacy Intel safety policy";
                    }
                    else if (!apiSupported)
                        output << "BLOCKED: Vulkan API 1.0 is required";
                    else if (!hasGraphicsQueue)
                        output << "BLOCKED: no graphics queue";
                    else if (!hasSwapchain)
                        output << "BLOCKED: VK_KHR_swapchain unavailable";
                    else
                        output << "passes Vulkan UI baseline (window presentation still pending)";
                    output << "\n";
                    succeeded = succeeded || (baselineSupported && !isIntelUHD);
                }

                if (hasIntelUHD)
                {
                    output << "[Vulkan] Legacy Intel UHD/HD adapters are individually blocked by the Marae safety policy.\n";
                }
                if (!succeeded)
                    output << "[Vulkan] No device passes the Marae Vulkan UI baseline.\n";
            }
            else
            {
                output << "[Vulkan] Device enumeration failed (VkResult "
                    << static_cast<int>(result) << ").\n";
            }
        }
        else if (result == VK_SUCCESS)
        {
            output << "[Vulkan] Loader works, but no Vulkan physical device was found.\n";
        }
        else
        {
            output << "[Vulkan] Could not query physical devices (VkResult "
                << static_cast<int>(result) << ").\n";
        }
    }

    if (destroyInstance)
        destroyInstance(instance, nullptr);
    FreeLibrary(loader);
    return succeeded;
#else
    void* loader = dlopen("libvulkan.so.1", RTLD_NOW | RTLD_LOCAL);
    if (!loader)
    {
        output << "[Vulkan] System loader libvulkan.so.1 was not found: " << dlerror() << "\n";
        return false;
    }
    auto getProcAddr = reinterpret_cast<PFN_vkGetInstanceProcAddr>(
        dlsym(loader, "vkGetInstanceProcAddr"));
    if (!getProcAddr)
    {
        output << "[Vulkan] Loader does not expose vkGetInstanceProcAddr.\n";
        dlclose(loader);
        return false;
    }

    const auto createInstance = LoadInstanceFunction<PFN_vkCreateInstance>(
        getProcAddr, VK_NULL_HANDLE, "vkCreateInstance");
    if (!createInstance)
    {
        output << "[Vulkan] Loader does not expose vkCreateInstance.\n";
        dlclose(loader);
        return false;
    }
    VkApplicationInfo app{};
    app.sType = VK_STRUCTURE_TYPE_APPLICATION_INFO;
    app.pApplicationName = "Marae Engine Vulkan Probe";
    app.apiVersion = VK_API_VERSION_1_0;
    VkInstanceCreateInfo createInfo{};
    createInfo.sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO;
    createInfo.pApplicationInfo = &app;
    VkInstance instance = VK_NULL_HANDLE;
    const VkResult createResult = createInstance(&createInfo, nullptr, &instance);
    if (createResult != VK_SUCCESS || !instance)
    {
        output << "[Vulkan] Instance creation failed (VkResult "
               << static_cast<int>(createResult) << ").\n";
        dlclose(loader);
        return false;
    }

    const auto destroyInstance = LoadInstanceFunction<PFN_vkDestroyInstance>(
        getProcAddr, instance, "vkDestroyInstance");
    const auto enumerateDevices = LoadInstanceFunction<PFN_vkEnumeratePhysicalDevices>(
        getProcAddr, instance, "vkEnumeratePhysicalDevices");
    const auto getProperties = LoadInstanceFunction<PFN_vkGetPhysicalDeviceProperties>(
        getProcAddr, instance, "vkGetPhysicalDeviceProperties");
    const auto getQueueFamilyProperties = LoadInstanceFunction<PFN_vkGetPhysicalDeviceQueueFamilyProperties>(
        getProcAddr, instance, "vkGetPhysicalDeviceQueueFamilyProperties");
    const auto enumerateDeviceExtensions = LoadInstanceFunction<PFN_vkEnumerateDeviceExtensionProperties>(
        getProcAddr, instance, "vkEnumerateDeviceExtensionProperties");
    bool succeeded = false;
    uint32_t count = 0;
    if (enumerateDevices && getProperties && getQueueFamilyProperties && enumerateDeviceExtensions &&
        enumerateDevices(instance, &count, nullptr) == VK_SUCCESS)
    {
        std::vector<VkPhysicalDevice> devices(count, VK_NULL_HANDLE);
        if (count == 0 || enumerateDevices(instance, &count, devices.data()) == VK_SUCCESS)
        {
            output << "[Vulkan] Found " << count << " physical device(s):\n";
            for (VkPhysicalDevice device : devices)
            {
                VkPhysicalDeviceProperties properties{};
                getProperties(device, &properties);
                uint32_t familyCount = 0;
                getQueueFamilyProperties(device, &familyCount, nullptr);
                std::vector<VkQueueFamilyProperties> families(familyCount);
                if (familyCount > 0)
                    getQueueFamilyProperties(device, &familyCount, families.data());
                const bool hasGraphicsQueue = std::any_of(families.begin(), families.end(),
                    [](const VkQueueFamilyProperties& family)
                    {
                        return family.queueCount > 0 && (family.queueFlags & VK_QUEUE_GRAPHICS_BIT);
                    });

                uint32_t extensionCount = 0;
                VkResult extensionResult = enumerateDeviceExtensions(device, nullptr, &extensionCount, nullptr);
                std::vector<VkExtensionProperties> extensions(extensionCount);
                if (extensionResult == VK_SUCCESS && extensionCount > 0)
                    extensionResult = enumerateDeviceExtensions(device, nullptr, &extensionCount, extensions.data());
                const bool hasSwapchain = extensionResult == VK_SUCCESS &&
                    std::any_of(extensions.begin(), extensions.end(), [](const VkExtensionProperties& extension)
                    {
                        return std::strcmp(extension.extensionName, VK_KHR_SWAPCHAIN_EXTENSION_NAME) == 0;
                    });
                const bool baselineSupported = VK_API_VERSION_MAJOR(properties.apiVersion) >= 1 &&
                    hasGraphicsQueue && hasSwapchain;
                output << "  - " << properties.deviceName << " [vendor 0x" << std::hex << properties.vendorID
                    << ", device 0x" << properties.deviceID << std::dec << "] ("
                    << DeviceTypeName(properties.deviceType) << ", API "
                    << ApiVersionString(properties.apiVersion) << "): ";
                if (!hasGraphicsQueue) output << "BLOCKED: no graphics queue";
                else if (VK_API_VERSION_MAJOR(properties.apiVersion) < 1)
                    output << "BLOCKED: Vulkan API 1.0 is required";
                else if (!hasSwapchain) output << "BLOCKED: VK_KHR_swapchain unavailable";
                else output << "passes Vulkan UI baseline (window presentation still pending)";
                output << "\n";
                succeeded = succeeded || baselineSupported;
            }
        }
    }
    else output << "[Vulkan] Could not enumerate physical devices.\n";
    if (!succeeded)
        output << "[Vulkan] No device passes the Marae Vulkan UI baseline.\n";
    if (destroyInstance) destroyInstance(instance, nullptr);
    dlclose(loader);
    return succeeded;
#endif
}
