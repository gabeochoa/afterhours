// Prints what the Vulkan loader here can actually offer, and answers the
// one question CI needs: is there a device afterhours' headless backend
// would accept? The requirements mirror vulkan_device.h exactly -- 1.3,
// VK_EXT_descriptor_buffer, a graphics/compute/transfer queue and the
// features device creation enables unconditionally -- so a probe that
// says yes and a backend that then fails is a real bug rather than a
// machine that never qualified.
//
// Exit 0: a suitable device exists. Exit 2: the loader works and no
// device qualifies. Exit 1: no loader or no devices at all.

#include <vulkan/vulkan.h>

#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

static bool has_extension(VkPhysicalDevice device, const char *name) {
  uint32_t count = 0;
  if (vkEnumerateDeviceExtensionProperties(device, nullptr, &count, nullptr) !=
          VK_SUCCESS ||
      count == 0)
    return false;
  std::vector<VkExtensionProperties> exts(count);
  if (vkEnumerateDeviceExtensionProperties(device, nullptr, &count,
                                           exts.data()) != VK_SUCCESS)
    return false;
  for (const auto &ext : exts)
    if (std::strcmp(name, ext.extensionName) == 0)
      return true;
  return false;
}

int main() {
  VkApplicationInfo app{};
  app.sType = VK_STRUCTURE_TYPE_APPLICATION_INFO;
  app.pApplicationName = "afterhours-vulkan-probe";
  app.apiVersion = VK_API_VERSION_1_3;
  VkInstanceCreateInfo info{};
  info.sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO;
  info.pApplicationInfo = &app;
  VkInstance instance = VK_NULL_HANDLE;
  const VkResult created = vkCreateInstance(&info, nullptr, &instance);
  if (created != VK_SUCCESS) {
    std::printf("vulkan-probe: vkCreateInstance failed (%d); no loader or "
                "no ICD\n",
                static_cast<int>(created));
    return 1;
  }

  uint32_t count = 0;
  vkEnumeratePhysicalDevices(instance, &count, nullptr);
  if (count == 0) {
    std::printf("vulkan-probe: loader works, zero physical devices\n");
    vkDestroyInstance(instance, nullptr);
    return 1;
  }
  std::vector<VkPhysicalDevice> devices(count);
  vkEnumeratePhysicalDevices(instance, &count, devices.data());

  bool any_suitable = false;
  for (VkPhysicalDevice device : devices) {
    VkPhysicalDeviceProperties props{};
    vkGetPhysicalDeviceProperties(device, &props);
    std::string missing;
    const auto lack = [&](bool ok, const char *what) {
      if (!ok)
        missing += (missing.empty() ? "" : ", ") + std::string(what);
    };

    lack(props.apiVersion >= VK_API_VERSION_1_3, "Vulkan 1.3");
    const bool descriptor_buffer =
        has_extension(device, VK_EXT_DESCRIPTOR_BUFFER_EXTENSION_NAME);
    lack(descriptor_buffer, "VK_EXT_descriptor_buffer");

    uint32_t queues = 0;
    vkGetPhysicalDeviceQueueFamilyProperties(device, &queues, nullptr);
    std::vector<VkQueueFamilyProperties> families(queues);
    vkGetPhysicalDeviceQueueFamilyProperties(device, &queues, families.data());
    const VkQueueFlags required =
        VK_QUEUE_GRAPHICS_BIT | VK_QUEUE_COMPUTE_BIT | VK_QUEUE_TRANSFER_BIT;
    bool queue = false;
    for (const auto &family : families)
      queue = queue || (family.queueFlags & required) == required;
    lack(queue, "graphics/compute/transfer queue");

    VkPhysicalDeviceDescriptorBufferFeaturesEXT db{};
    db.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DESCRIPTOR_BUFFER_FEATURES_EXT;
    VkPhysicalDeviceExtendedDynamicStateFeaturesEXT xds{};
    xds.sType =
        VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_EXTENDED_DYNAMIC_STATE_FEATURES_EXT;
    xds.pNext = descriptor_buffer ? &db : nullptr;
    VkPhysicalDeviceVulkan12Features vk12{};
    vk12.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES;
    vk12.pNext = &xds;
    VkPhysicalDeviceVulkan13Features vk13{};
    vk13.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES;
    vk13.pNext = &vk12;
    VkPhysicalDeviceFeatures2 features{};
    features.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2;
    features.pNext = &vk13;
    vkGetPhysicalDeviceFeatures2(device, &features);
    lack(features.features.samplerAnisotropy, "samplerAnisotropy");
    lack(features.features.dualSrcBlend, "dualSrcBlend");
    lack(vk12.bufferDeviceAddress, "bufferDeviceAddress");
    lack(vk13.dynamicRendering, "dynamicRendering");
    lack(vk13.synchronization2, "synchronization2");
    lack(xds.extendedDynamicState, "extendedDynamicState");
    if (descriptor_buffer)
      lack(db.descriptorBuffer, "descriptorBuffer feature");

    std::printf("vulkan-probe: %s | api %u.%u.%u | driver %u.%u.%u | %s\n",
                props.deviceName, VK_API_VERSION_MAJOR(props.apiVersion),
                VK_API_VERSION_MINOR(props.apiVersion),
                VK_API_VERSION_PATCH(props.apiVersion),
                VK_API_VERSION_MAJOR(props.driverVersion),
                VK_API_VERSION_MINOR(props.driverVersion),
                VK_API_VERSION_PATCH(props.driverVersion),
                missing.empty() ? "suitable" : ("missing " + missing).c_str());
    any_suitable = any_suitable || missing.empty();
  }
  vkDestroyInstance(instance, nullptr);
  return any_suitable ? 0 : 2;
}
