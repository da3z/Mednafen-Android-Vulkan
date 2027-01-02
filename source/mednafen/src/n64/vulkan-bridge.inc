// Native N64 Vulkan readback bridge. GPL-2.0-or-later.
// The emulation thread owns this device; the existing video thread receives
// ordinary Mednafen surfaces, preserving screenshots, Slang and other cores.
#define VK_NO_PROTOTYPES
#include <vulkan/vulkan.h>
#ifdef _WIN32
#include <windows.h>
#else
#include <dlfcn.h>
#endif
#include <mutex>
#include "libretro_vulkan.h"

namespace N64Vulkan
{
static retro_hw_render_callback hw = {};
static const retro_hw_render_context_negotiation_interface_vulkan* negotiation;
static retro_hw_render_interface_vulkan iface = {};
static retro_vulkan_context context = {};
static retro_vulkan_image image = {};
static void* library;
static VkInstance instance;
static VkCommandPool pool;
static VkCommandBuffer command;
static VkFence fence;
static VkBuffer buffer;
static VkDeviceMemory memory;
static void* mapped;
static uint8_t cached_pixels[640 * 625 * 4];
static bool reset;
static std::mutex queue_mutex;
static VkSemaphore semaphores[16], signal;
static VkCommandBuffer core_commands[16];
static unsigned semaphore_count, command_count;
static PFN_vkGetInstanceProcAddr gipa;
static PFN_vkGetDeviceProcAddr gdpa;
#define N64_VK_FUNCTIONS(X) \
 X(vkCreateCommandPool) X(vkDestroyCommandPool) X(vkAllocateCommandBuffers) \
 X(vkBeginCommandBuffer) X(vkEndCommandBuffer) X(vkResetCommandBuffer) \
 X(vkCmdPipelineBarrier) X(vkCmdCopyImageToBuffer) X(vkQueueSubmit) \
 X(vkCreateFence) X(vkDestroyFence) X(vkWaitForFences) X(vkResetFences) \
 X(vkCreateBuffer) X(vkDestroyBuffer) X(vkGetBufferMemoryRequirements) \
 X(vkAllocateMemory) X(vkFreeMemory) X(vkBindBufferMemory) X(vkMapMemory) \
 X(vkUnmapMemory) X(vkQueueWaitIdle) X(vkDeviceWaitIdle) X(vkDestroyDevice)
#define DECLARE(name) static PFN_##name name;
N64_VK_FUNCTIONS(DECLARE)
#undef DECLARE
static PFN_vkDestroyInstance destroy_instance;

static void Check(VkResult result, const char* what)
{
 if(result != VK_SUCCESS) throw MDFN_Error(0, "N64 Vulkan %s failed (%d).", what, (int)result);
}
static uintptr_t Framebuffer() { return 0; }
static retro_proc_address_t Proc(const char* name)
{ return (retro_proc_address_t)gipa(instance, name); }
static void Lock(void*) { queue_mutex.lock(); }
static void Unlock(void*) { queue_mutex.unlock(); }
static uint32_t Index(void*) { return 0; }
static uint32_t Mask(void*) { return 1; }
static void Wait(void*)
{
 // The core is about to recycle its only frame slot; its preceding GPU
 // writes and our preceding readback must have finished before reuse.
 std::lock_guard<std::mutex> lock(queue_mutex);
 Check(vkQueueWaitIdle(context.queue), "wait sync index");
}
static void Image(void*, const retro_vulkan_image* value, uint32_t n,
                  const VkSemaphore* waits, uint32_t family)
{
 if(n > 16 || (family != VK_QUEUE_FAMILY_IGNORED && family != context.queue_family_index))
  throw MDFN_Error(0, "Unsupported N64 Vulkan image synchronization.");
 image = *value; semaphore_count = n;
 if(n) memcpy(semaphores, waits, n * sizeof(*waits));
}
static void Commands(void*, uint32_t n, const VkCommandBuffer* commands)
{
 if(n > 16) throw MDFN_Error(0, "Too many N64 Vulkan command buffers.");
 command_count = n;
 if(n) memcpy(core_commands, commands, n * sizeof(*commands));
}
static void Signal(void*, VkSemaphore value) { signal = value; }
static VkDevice CreateDevice(VkPhysicalDevice gpu, void*, const VkDeviceCreateInfo* info)
{
 auto create = (PFN_vkCreateDevice)gipa(instance, "vkCreateDevice");
 VkDevice result = VK_NULL_HANDLE;
 if(create) create(gpu, info, nullptr, &result);
 return result;
}
static bool Environment(unsigned cmd, void* data)
{
 switch(cmd)
 {
  case RETRO_ENVIRONMENT_GET_PREFERRED_HW_RENDER:
   *(retro_hw_context_type*)data = RETRO_HW_CONTEXT_VULKAN; return true;
  case RETRO_ENVIRONMENT_SET_HW_RENDER:
  {
   auto* callback = (retro_hw_render_callback*)data;
   if(callback->context_type != RETRO_HW_CONTEXT_VULKAN) return false;
   callback->get_current_framebuffer = Framebuffer; callback->get_proc_address = Proc;
   hw = *callback; return true;
  }
  case RETRO_ENVIRONMENT_GET_HW_RENDER_CONTEXT_NEGOTIATION_INTERFACE_SUPPORT:
  {
   auto* support = (retro_hw_render_context_negotiation_interface*)data;
   if(support->interface_type != RETRO_HW_RENDER_CONTEXT_NEGOTIATION_INTERFACE_VULKAN) return false;
   support->interface_version = 2; return true;
  }
  case RETRO_ENVIRONMENT_SET_HW_RENDER_CONTEXT_NEGOTIATION_INTERFACE:
  {
   auto* value = (retro_hw_render_context_negotiation_interface_vulkan*)data;
   if(value->interface_type != RETRO_HW_RENDER_CONTEXT_NEGOTIATION_INTERFACE_VULKAN ||
      value->interface_version > 2) return false;
   negotiation = value; return true;
  }
  case RETRO_ENVIRONMENT_GET_HW_RENDER_INTERFACE:
   if(!context.device) return false;
   *(const retro_hw_render_interface_vulkan**)data = &iface; return true;
  default: return false;
 }
}
static void Close()
{
 if(context.device)
 {
  { std::lock_guard<std::mutex> lock(queue_mutex); vkDeviceWaitIdle(context.device); }
  if(reset && hw.context_destroy) hw.context_destroy();
  reset = false;
  if(mapped) vkUnmapMemory(context.device, memory);
  if(buffer) vkDestroyBuffer(context.device, buffer, nullptr);
  if(memory) vkFreeMemory(context.device, memory, nullptr);
  if(fence) vkDestroyFence(context.device, fence, nullptr);
  if(pool) vkDestroyCommandPool(context.device, pool, nullptr);
  if(negotiation && negotiation->destroy_device) negotiation->destroy_device();
  vkDestroyDevice(context.device, nullptr);
 }
 if(instance && destroy_instance) destroy_instance(instance, nullptr);
#ifdef _WIN32
 if(library) FreeLibrary((HMODULE)library);
#else
 if(library) dlclose(library);
#endif
 context = {}; iface = {}; image = {}; hw = {}; negotiation = nullptr;
 library = nullptr; instance = VK_NULL_HANDLE; pool = VK_NULL_HANDLE;
 command = VK_NULL_HANDLE; fence = VK_NULL_HANDLE; buffer = VK_NULL_HANDLE;
 memory = VK_NULL_HANDLE; mapped = nullptr; signal = VK_NULL_HANDLE;
 semaphore_count = command_count = 0;
}
static void Init()
{
 if(!negotiation || !hw.context_reset) throw MDFN_Error(0, "N64 Vulkan negotiation is missing.");
#ifdef _WIN32
 library = (void*)LoadLibraryA("vulkan-1.dll");
 if(library) gipa = (PFN_vkGetInstanceProcAddr)GetProcAddress((HMODULE)library, "vkGetInstanceProcAddr");
#elif defined(__ANDROID__)
 library = dlopen("libvulkan.so", RTLD_NOW | RTLD_LOCAL);
 if(library) gipa = (PFN_vkGetInstanceProcAddr)dlsym(library, "vkGetInstanceProcAddr");
#else
 library = dlopen("libvulkan.so.1", RTLD_NOW | RTLD_LOCAL);
 if(library) gipa = (PFN_vkGetInstanceProcAddr)dlsym(library, "vkGetInstanceProcAddr");
#endif
 if(!library) throw MDFN_Error(0, "N64 Vulkan loader is unavailable.");
 if(!gipa) throw MDFN_Error(0, "N64 Vulkan loader has no vkGetInstanceProcAddr.");
 VkApplicationInfo app = {VK_STRUCTURE_TYPE_APPLICATION_INFO};
 app.pApplicationName = "Mednafen N64"; app.apiVersion = VK_API_VERSION_1_1;
 if(negotiation->get_application_info && negotiation->get_application_info())
  app = *negotiation->get_application_info();
 if(app.apiVersion < VK_API_VERSION_1_1) app.apiVersion = VK_API_VERSION_1_1;
 VkInstanceCreateInfo ici = {VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO}; ici.pApplicationInfo = &app;
 Check(((PFN_vkCreateInstance)gipa(nullptr, "vkCreateInstance"))(&ici, nullptr, &instance), "create instance");
 destroy_instance = (PFN_vkDestroyInstance)gipa(instance, "vkDestroyInstance");
 auto enumerate = (PFN_vkEnumeratePhysicalDevices)gipa(instance, "vkEnumeratePhysicalDevices");
 uint32_t count = 0; Check(enumerate(instance, &count, nullptr), "enumerate GPUs");
 if(!count) throw MDFN_Error(0, "N64 Vulkan: no GPU available.");
 std::vector<VkPhysicalDevice> gpus(count); Check(enumerate(instance, &count, gpus.data()), "enumerate GPUs");
 bool created = false;
 // Let the core negotiate the required compute/storage features on each GPU.
 for(auto gpu : gpus)
 {
  if(negotiation->interface_version >= 2 && negotiation->create_device2)
   created = negotiation->create_device2(&context, instance, gpu, VK_NULL_HANDLE, gipa, CreateDevice, nullptr);
  else if(negotiation->create_device)
  {
   VkPhysicalDeviceFeatures features = {};
   created = negotiation->create_device(&context, instance, gpu, VK_NULL_HANDLE, gipa, nullptr, 0, nullptr, 0, &features);
  }
  if(created) break;
 }
 if(!created) throw MDFN_Error(0, "N64 ParaLLEl-RDP requires a compatible Vulkan GPU.");
 gdpa = (PFN_vkGetDeviceProcAddr)gipa(instance, "vkGetDeviceProcAddr");
#define LOAD(name) name = (PFN_##name)gdpa(context.device, #name);
 N64_VK_FUNCTIONS(LOAD)
#undef LOAD
 VkCommandPoolCreateInfo pci = {VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO};
 pci.flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT; pci.queueFamilyIndex = context.queue_family_index;
 Check(vkCreateCommandPool(context.device, &pci, nullptr, &pool), "create command pool");
 VkCommandBufferAllocateInfo cai = {VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};
 cai.commandPool = pool; cai.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY; cai.commandBufferCount = 1;
 Check(vkAllocateCommandBuffers(context.device, &cai, &command), "allocate command buffer");
 VkFenceCreateInfo fci = {VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};
 Check(vkCreateFence(context.device, &fci, nullptr, &fence), "create fence");
 // Maximum native VI image; no allocation or resizing on the frame path.
 VkBufferCreateInfo bci = {VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
 bci.size = 640 * 625 * 4; bci.usage = VK_BUFFER_USAGE_TRANSFER_DST_BIT;
 Check(vkCreateBuffer(context.device, &bci, nullptr, &buffer), "create readback buffer");
 VkMemoryRequirements requirements; vkGetBufferMemoryRequirements(context.device, buffer, &requirements);
 VkPhysicalDeviceMemoryProperties properties;
 ((PFN_vkGetPhysicalDeviceMemoryProperties)gipa(instance, "vkGetPhysicalDeviceMemoryProperties"))(context.gpu, &properties);
 unsigned type = properties.memoryTypeCount;
 for(unsigned candidate = 0; candidate < properties.memoryTypeCount; candidate++)
  if((requirements.memoryTypeBits & (1U << candidate)) &&
     (properties.memoryTypes[candidate].propertyFlags & (VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT)) ==
     (VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT))
  {
   type = candidate;
   if(properties.memoryTypes[candidate].propertyFlags & VK_MEMORY_PROPERTY_HOST_CACHED_BIT) break;
  }
 if(type == properties.memoryTypeCount) throw MDFN_Error(0, "N64 Vulkan: no coherent readback memory.");
 VkMemoryAllocateInfo mai = {VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
 mai.allocationSize = requirements.size; mai.memoryTypeIndex = type;
 Check(vkAllocateMemory(context.device, &mai, nullptr, &memory), "allocate readback memory");
 Check(vkBindBufferMemory(context.device, buffer, memory, 0), "bind readback memory");
 Check(vkMapMemory(context.device, memory, 0, VK_WHOLE_SIZE, 0, &mapped), "map readback memory");
 iface.interface_type = RETRO_HW_RENDER_INTERFACE_VULKAN;
 iface.interface_version = RETRO_HW_RENDER_INTERFACE_VULKAN_VERSION;
 iface.instance = instance; iface.gpu = context.gpu; iface.device = context.device;
 iface.get_device_proc_addr = gdpa; iface.get_instance_proc_addr = gipa;
 iface.queue = context.queue; iface.queue_index = context.queue_family_index;
 iface.set_image = Image; iface.get_sync_index = Index; iface.get_sync_index_mask = Mask;
 iface.set_command_buffers = Commands; iface.wait_sync_index = Wait;
 iface.lock_queue = Lock; iface.unlock_queue = Unlock; iface.set_signal_semaphore = Signal;
 reset = true; hw.context_reset();
}
static const uint8_t* Read(unsigned width, unsigned height, bool& bgra)
{
 if(!image.create_info.image) return nullptr;
 if(!width || !height || width > 640 || height > 625) throw MDFN_Error(0, "Invalid native N64 Vulkan frame size.");
 auto format = image.create_info.format;
 bgra = format == VK_FORMAT_B8G8R8A8_UNORM || format == VK_FORMAT_B8G8R8A8_SRGB;
 if(!bgra && format != VK_FORMAT_R8G8B8A8_UNORM && format != VK_FORMAT_R8G8B8A8_SRGB)
  throw MDFN_Error(0, "Unsupported N64 Vulkan frame format.");
 Check(vkResetCommandBuffer(command, 0), "reset command buffer");
 VkCommandBufferBeginInfo begin = {VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
 begin.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
 Check(vkBeginCommandBuffer(command, &begin), "begin command buffer");
 VkImageMemoryBarrier barrier = {VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
 barrier.srcAccessMask = VK_ACCESS_MEMORY_WRITE_BIT; barrier.dstAccessMask = VK_ACCESS_TRANSFER_READ_BIT;
 barrier.oldLayout = image.image_layout; barrier.newLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
 barrier.srcQueueFamilyIndex = barrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
 barrier.image = image.create_info.image; barrier.subresourceRange = image.create_info.subresourceRange;
 barrier.subresourceRange.levelCount = barrier.subresourceRange.layerCount = 1;
 vkCmdPipelineBarrier(command, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, nullptr, 0, nullptr, 1, &barrier);
 VkBufferImageCopy region = {};
 region.imageSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
 region.imageSubresource.mipLevel = barrier.subresourceRange.baseMipLevel;
 region.imageSubresource.baseArrayLayer = barrier.subresourceRange.baseArrayLayer;
 region.imageSubresource.layerCount = 1; region.imageExtent = {width, height, 1};
 vkCmdCopyImageToBuffer(command, barrier.image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, buffer, 1, &region);
 barrier.srcAccessMask = VK_ACCESS_TRANSFER_READ_BIT; barrier.dstAccessMask = VK_ACCESS_MEMORY_READ_BIT;
 barrier.oldLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL; barrier.newLayout = image.image_layout;
 vkCmdPipelineBarrier(command, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, 0, 0, nullptr, 0, nullptr, 1, &barrier);
 VkBufferMemoryBarrier host = {VK_STRUCTURE_TYPE_BUFFER_MEMORY_BARRIER};
 host.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT; host.dstAccessMask = VK_ACCESS_HOST_READ_BIT;
 host.srcQueueFamilyIndex = host.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
 host.buffer = buffer; host.size = VK_WHOLE_SIZE;
 vkCmdPipelineBarrier(command, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_HOST_BIT, 0, 0, nullptr, 1, &host, 0, nullptr);
 Check(vkEndCommandBuffer(command), "end command buffer");
 VkCommandBuffer commands[17]; VkPipelineStageFlags stages[16];
 for(unsigned i = 0; i < command_count; i++) commands[i] = core_commands[i];
 commands[command_count] = command;
 for(unsigned i = 0; i < semaphore_count; i++) stages[i] = VK_PIPELINE_STAGE_ALL_COMMANDS_BIT;
 VkSubmitInfo submit = {VK_STRUCTURE_TYPE_SUBMIT_INFO};
 submit.commandBufferCount = command_count + 1; submit.pCommandBuffers = commands;
 submit.waitSemaphoreCount = semaphore_count; submit.pWaitSemaphores = semaphores; submit.pWaitDstStageMask = stages;
 if(signal) { submit.signalSemaphoreCount = 1; submit.pSignalSemaphores = &signal; }
 Check(vkResetFences(context.device, 1, &fence), "reset fence");
 { std::lock_guard<std::mutex> lock(queue_mutex); Check(vkQueueSubmit(context.queue, 1, &submit, fence), "submit readback"); }
 // Required consumer wait: Mednafen's CPU surface consumes these GPU pixels.
 Check(vkWaitForFences(context.device, 1, &fence, VK_TRUE, UINT64_MAX), "readback fence");
 command_count = semaphore_count = 0; signal = VK_NULL_HANDLE;
 // Mapped BAR memory can be uncached: bytewise channel conversion there
 // causes a PCIe read for every component. Copy once into ordinary RAM.
 memcpy(cached_pixels, mapped, (size_t)width * height * 4);
 return cached_pixels;
}
}
#undef N64_VK_FUNCTIONS
