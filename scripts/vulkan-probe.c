#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <string.h>
#include <vulkan/vulkan.h>

/* A broken guest driver can return VK_SUCCESS with an unmapped address.  Check
 * /proc before touching it, so this diagnostic still reports the real failure. */
static int writable_mapping(void *pointer, size_t size) {
    FILE *maps = fopen("/proc/self/maps", "r");
    char line[1024], permissions[5];
    uintptr_t cursor = (uintptr_t)pointer;
    uintptr_t end = cursor + size;
    unsigned long long begin, limit;
    if (!maps || end < cursor) {
        if (maps) fclose(maps);
        return 0;
    }
    while (fgets(line, sizeof(line), maps)) {
        if (sscanf(line, "%llx-%llx %4s", &begin, &limit, permissions) != 3)
            continue;
        if (begin <= cursor && cursor < limit && permissions[1] == 'w') {
            cursor = (uintptr_t)limit;
            if (cursor >= end) {
                fclose(maps);
                return 1;
            }
        }
    }
    fclose(maps);
    return 0;
}

static int probe_mapping(VkPhysicalDevice physical) {
    uint32_t family_count = 0;
    vkGetPhysicalDeviceQueueFamilyProperties(physical, &family_count, NULL);
    VkQueueFamilyProperties *families = calloc(family_count, sizeof(*families));
    vkGetPhysicalDeviceQueueFamilyProperties(physical, &family_count, families);
    uint32_t family;
    for (family = 0; family < family_count; ++family)
        if (families[family].queueCount) break;
    free(families);
    if (family == family_count) return 1;

    float priority = 1.0f;
    VkDeviceQueueCreateInfo queue = {0};
    queue.sType = VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO;
    queue.queueFamilyIndex = family;
    queue.queueCount = 1;
    queue.pQueuePriorities = &priority;
    VkDeviceCreateInfo create = {0};
    create.sType = VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO;
    create.queueCreateInfoCount = 1;
    create.pQueueCreateInfos = &queue;
    VkDevice device = VK_NULL_HANDLE;
    VkResult result = vkCreateDevice(physical, &create, NULL, &device);
    if (result != VK_SUCCESS) {
        printf("vkCreateDevice failed: %d\n", result);
        return 1;
    }

    VkBufferCreateInfo buffer_info = {0};
    buffer_info.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO;
    buffer_info.size = 256 * 1024;
    buffer_info.usage = VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_SRC_BIT;
    buffer_info.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
    VkBuffer buffer = VK_NULL_HANDLE;
    result = vkCreateBuffer(device, &buffer_info, NULL, &buffer);
    if (result != VK_SUCCESS) {
        printf("vkCreateBuffer failed: %d\n", result);
        vkDestroyDevice(device, NULL);
        return 1;
    }
    VkMemoryRequirements requirements;
    vkGetBufferMemoryRequirements(device, buffer, &requirements);
    printf("buffer size=%llu requirements size=%llu alignment=%llu types=0x%x\n",
        (unsigned long long)buffer_info.size, (unsigned long long)requirements.size,
        (unsigned long long)requirements.alignment, requirements.memoryTypeBits);
    VkPhysicalDeviceMemoryProperties properties;
    vkGetPhysicalDeviceMemoryProperties(physical, &properties);
    int successes = 0, failures = 0;
    for (uint32_t type = 0; type < properties.memoryTypeCount; ++type) {
        VkMemoryPropertyFlags flags = properties.memoryTypes[type].propertyFlags;
        printf("memory[%u] flags=0x%x heap=%u\n", type, flags,
            properties.memoryTypes[type].heapIndex);
        if (!(requirements.memoryTypeBits & (1U << type)) ||
            !(flags & VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT)) continue;
        VkMemoryAllocateInfo allocation = {0};
        allocation.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
        allocation.allocationSize = requirements.size;
        allocation.memoryTypeIndex = type;
        VkDeviceMemory memory = VK_NULL_HANDLE;
        result = vkAllocateMemory(device, &allocation, NULL, &memory);
        printf("memory[%u] allocate result=%d\n", type, result);
        if (result != VK_SUCCESS) { ++failures; continue; }
        void *mapping = NULL;
        result = vkMapMemory(device, memory, 0, VK_WHOLE_SIZE, 0, &mapping);
        int mapped = result == VK_SUCCESS;
        int valid = mapped && writable_mapping(mapping, buffer_info.size);
        printf("memory[%u] map result=%d address=%p writable=%d\n", type, result, mapping, valid);
        if (valid) {
            memset(mapping, 0xa5, buffer_info.size);
            if (!(flags & VK_MEMORY_PROPERTY_HOST_COHERENT_BIT)) {
                VkMappedMemoryRange range = {0};
                range.sType = VK_STRUCTURE_TYPE_MAPPED_MEMORY_RANGE;
                range.memory = memory;
                range.size = VK_WHOLE_SIZE;
                result = vkFlushMappedMemoryRanges(device, 1, &range);
                printf("memory[%u] flush result=%d\n", type, result);
            }
            int passed = result == VK_SUCCESS &&
                ((volatile unsigned char *)mapping)[buffer_info.size - 1] == 0xa5;
            printf("memory[%u] write/read=%s\n", type, passed ? "PASS" : "FAIL");
            if (passed) ++successes;
            else ++failures;
        } else ++failures;
        if (mapped) vkUnmapMemory(device, memory);
        vkFreeMemory(device, memory, NULL);
    }
    vkDestroyBuffer(device, buffer, NULL);
    vkDestroyDevice(device, NULL);
    printf("mapping summary: %d passed, %d failed\n", successes, failures);
    return failures || !successes;
}

int main(void) {
    setvbuf(stdout, NULL, _IONBF, 0);
    VkApplicationInfo app = {0};
    app.sType = VK_STRUCTURE_TYPE_APPLICATION_INFO;
    app.pApplicationName = "Mednafen Android Vulkan probe";
    app.apiVersion = VK_API_VERSION_1_0;
    VkInstanceCreateInfo info = {0};
    info.sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO;
    info.pApplicationInfo = &app;
    VkInstance instance;
    VkResult result = vkCreateInstance(&info, NULL, &instance);
    if (result != VK_SUCCESS) {
        fprintf(stderr, "vkCreateInstance failed: %d\n", result);
        return 1;
    }
    uint32_t count = 0;
    result = vkEnumeratePhysicalDevices(instance, &count, NULL);
    if (result != VK_SUCCESS || !count) {
        fprintf(stderr, "No Vulkan devices: %d count=%u\n", result, count);
        vkDestroyInstance(instance, NULL);
        return 2;
    }
    VkPhysicalDevice *devices = calloc(count, sizeof(*devices));
    result = vkEnumeratePhysicalDevices(instance, &count, devices);
    if (result != VK_SUCCESS) {
        free(devices);
        vkDestroyInstance(instance, NULL);
        return 3;
    }
    int failed = 0;
    for (uint32_t i = 0; i < count; ++i) {
        VkPhysicalDeviceProperties properties;
        vkGetPhysicalDeviceProperties(devices[i], &properties);
        printf("device[%u]=%s api=%u.%u.%u vendor=%04x type=%u\n", i,
               properties.deviceName, VK_VERSION_MAJOR(properties.apiVersion),
               VK_VERSION_MINOR(properties.apiVersion),
               VK_VERSION_PATCH(properties.apiVersion), properties.vendorID,
               properties.deviceType);
        failed |= probe_mapping(devices[i]);
    }
    free(devices);
    vkDestroyInstance(instance, NULL);
    return failed;
}
