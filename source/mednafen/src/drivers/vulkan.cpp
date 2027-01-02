// Mednafen - Multi-system Emulator.  GPL-2.0-or-later.
// Vulkan 1.0 video driver for the SDL2 frontend.

#include "main.h"
#include "vulkan.h"

#define VK_NO_PROTOTYPES
#include <vulkan/vulkan.h>
#include <SDL_vulkan.h>
#ifdef MDFN_LIBRASHADER
#define LIBRA_RUNTIME_VULKAN
#include <librashader.h>
#endif

static const char* ResultName(int r)
{
 switch(r)
 {
  case VK_TIMEOUT: return "VK_TIMEOUT";
  case VK_NOT_READY: return "VK_NOT_READY";
  case VK_INCOMPLETE: return "VK_INCOMPLETE";
  case VK_ERROR_OUT_OF_HOST_MEMORY: return "VK_ERROR_OUT_OF_HOST_MEMORY";
  case VK_ERROR_OUT_OF_DEVICE_MEMORY: return "VK_ERROR_OUT_OF_DEVICE_MEMORY";
  case VK_ERROR_DEVICE_LOST: return "VK_ERROR_DEVICE_LOST";
  case VK_ERROR_INITIALIZATION_FAILED: return "VK_ERROR_INITIALIZATION_FAILED";
  case VK_ERROR_MEMORY_MAP_FAILED: return "VK_ERROR_MEMORY_MAP_FAILED";
  case VK_ERROR_INCOMPATIBLE_DRIVER: return "VK_ERROR_INCOMPATIBLE_DRIVER";
  case VK_ERROR_FEATURE_NOT_PRESENT: return "VK_ERROR_FEATURE_NOT_PRESENT";
  case VK_ERROR_EXTENSION_NOT_PRESENT: return "VK_ERROR_EXTENSION_NOT_PRESENT";
  case VK_ERROR_LAYER_NOT_PRESENT: return "VK_ERROR_LAYER_NOT_PRESENT";
  case VK_ERROR_FORMAT_NOT_SUPPORTED: return "VK_ERROR_FORMAT_NOT_SUPPORTED";
  case VK_ERROR_SURFACE_LOST_KHR: return "VK_ERROR_SURFACE_LOST_KHR";
  case VK_ERROR_NATIVE_WINDOW_IN_USE_KHR: return "VK_ERROR_NATIVE_WINDOW_IN_USE_KHR";
  case VK_ERROR_OUT_OF_DATE_KHR: return "VK_ERROR_OUT_OF_DATE_KHR";
  default: return "VkResult";
 }
}

VulkanError::VulkanError(int r, const char* name) :
 MDFN_Error(0, _("Vulkan: %s failed (%s, %d)."), name, ResultName(r), r), result(r) { }

bool VulkanError::DeviceLost() const noexcept
{
 return result == VK_ERROR_DEVICE_LOST;
}

bool VulkanError::CanRetry(bool recovering) const noexcept
{
 // Zero denotes a window-system error without a VkResult. A resetting GPU
 // can temporarily disappear from the list of available drivers.
 return !result || DeviceLost() || result == VK_TIMEOUT || result == VK_NOT_READY ||
        (recovering && result == VK_ERROR_INCOMPATIBLE_DRIVER) || result == VK_ERROR_INITIALIZATION_FAILED ||
        result == VK_ERROR_SURFACE_LOST_KHR || result == VK_ERROR_OUT_OF_DATE_KHR ||
        result == VK_ERROR_NATIVE_WINDOW_IN_USE_KHR || result == VK_ERROR_OUT_OF_DEVICE_MEMORY ||
        result == VK_ERROR_MEMORY_MAP_FAILED;
}

unsigned VulkanRecovery::RetryDelay(const VulkanError& error)
{
 static const unsigned delay_ms[max_attempts] = { 50, 250, 1500 };
 if(!error.CanRetry(attempts != 0) || attempts >= max_attempts)
  throw MDFN_Error(0, _("Vulkan video unavailable after %u recovery attempts: %s"), attempts, error.what());
 good_frames = 0;
 return delay_ms[attempts++];
}

bool VulkanRecovery::Presented() noexcept
{
 if(!attempts)
  return false;
 if(++good_frames >= 60)
  attempts = 0;
 return good_frames == 1;
}

bool VulkanConfig::operator==(const VulkanConfig& other) const noexcept
{
 const ShaderParams& a = shader_params;
 const ShaderParams& b = other.shader_params;
 return device_index == other.device_index && vsync == other.vsync && scanlines == other.scanlines &&
        shader == other.shader && preferred_format == other.preferred_format && slang_preset == other.slang_preset &&
        (shader != SHADER_GOAT || (a.goat_hdiv == b.goat_hdiv && a.goat_vdiv == b.goat_vdiv &&
         a.goat_tp == b.goat_tp && a.goat_pat == b.goat_pat && a.goat_slen == b.goat_slen && a.goat_fprog == b.goat_fprog));
}

namespace
{
#include "vulkan_shaders.inc"

// Keep the loader owned by SDL. In particular, starting another video driver
// must not depend on the presence of vulkan-1.dll or libvulkan.so.
#define INSTANCE_FUNCTIONS(X) \
 X(DestroyInstance) X(DestroySurfaceKHR) X(EnumeratePhysicalDevices) \
 X(GetPhysicalDeviceProperties) X(GetPhysicalDeviceMemoryProperties) \
 X(GetPhysicalDeviceQueueFamilyProperties) X(EnumerateDeviceExtensionProperties) \
 X(GetPhysicalDeviceSurfaceSupportKHR) X(GetPhysicalDeviceSurfaceFormatsKHR) \
 X(GetPhysicalDeviceSurfaceCapabilitiesKHR) X(GetPhysicalDeviceSurfacePresentModesKHR) \
 X(CreateDevice) X(GetDeviceProcAddr)

#define DEVICE_FUNCTIONS(X) \
 X(DestroyDevice) X(DeviceWaitIdle) X(GetDeviceQueue) X(QueueSubmit) X(QueuePresentKHR) \
 X(CreateSwapchainKHR) X(DestroySwapchainKHR) X(GetSwapchainImagesKHR) X(AcquireNextImageKHR) \
 X(CreateRenderPass) X(DestroyRenderPass) X(CreateFramebuffer) X(DestroyFramebuffer) \
 X(CreateImageView) X(DestroyImageView) X(CreateImage) X(DestroyImage) \
 X(GetImageMemoryRequirements) X(BindImageMemory) X(CreateBuffer) X(DestroyBuffer) \
 X(GetBufferMemoryRequirements) X(BindBufferMemory) X(AllocateMemory) X(FreeMemory) \
 X(MapMemory) X(UnmapMemory) X(FlushMappedMemoryRanges) X(InvalidateMappedMemoryRanges) \
 X(CreateShaderModule) X(DestroyShaderModule) X(CreateGraphicsPipelines) X(DestroyPipeline) \
 X(CreatePipelineLayout) X(DestroyPipelineLayout) X(CreateDescriptorPool) X(DestroyDescriptorPool) \
 X(CreateDescriptorSetLayout) X(DestroyDescriptorSetLayout) X(AllocateDescriptorSets) X(UpdateDescriptorSets) \
 X(CreateSemaphore) X(DestroySemaphore) X(CreateFence) X(DestroyFence) X(WaitForFences) X(ResetFences) \
 X(CreateCommandPool) X(DestroyCommandPool) X(AllocateCommandBuffers) X(ResetCommandBuffer) \
 X(BeginCommandBuffer) X(EndCommandBuffer) X(CmdPipelineBarrier) X(CmdCopyBuffer) X(CmdCopyImageToBuffer) \
 X(CmdBeginRenderPass) X(CmdEndRenderPass) X(CmdSetViewport) X(CmdSetScissor) \
 X(CmdBindDescriptorSets) X(CmdBindPipeline) X(CmdPushConstants) X(CmdDraw)

template<typename T>
static T Load(PFN_vkVoidFunction proc, const char* name)
{
 if(!proc)
  throw MDFN_Error(0, _("Missing Vulkan function: %s"), name);
 return reinterpret_cast<T>(proc);
}

static void Check(VkResult result, const char* name)
{
 if(result != VK_SUCCESS)
  throw VulkanError(result, name);
}

#define VK_CHECK(call) Check((call), #call)

// A failed creation may leave the output parameter undefined. Only commit
// successfully created handles to objects whose destructor will use them.
template<typename T, typename Func, typename... Args>
static void Create(T& out, Func func, const char* name, Args... args)
{
 T handle = VK_NULL_HANDLE;
 Check(func(args..., &handle), name);
 out = handle;
}
#define VK_CREATE(out, func, ...) Create(out, func, #func, __VA_ARGS__)

template<typename T, typename Func, typename... Args>
static std::vector<T> Enumerate(Func func, const char* name, Args... args)
{
 for(unsigned attempt = 0; attempt < 8; attempt++)
 {
  uint32 count = 0;
  Check(func(args..., &count, nullptr), name);
  std::vector<T> items(count);
  if(count)
  {
   VkResult r = func(args..., &count, items.data());
   if(r == VK_INCOMPLETE)
    continue;
   Check(r, name);
   items.resize(count);
  }
  return items;
 }
 throw VulkanError(VK_INCOMPLETE, name);
}
#define VK_ENUMERATE(type, func, ...) Enumerate<type>(func, #func, __VA_ARGS__)

static bool HasExtension(const std::vector<VkExtensionProperties>& extensions, const char* name)
{
 for(const auto& e : extensions)
  if(!strcmp(e.extensionName, name))
   return true;
 return false;
}

static VkSurfaceFormatKHR ChooseFormat(const std::vector<VkSurfaceFormatKHR>& formats)
{
 const VkFormat preferred[] = { VK_FORMAT_B8G8R8A8_UNORM, VK_FORMAT_R8G8B8A8_UNORM,
                                VK_FORMAT_B8G8R8A8_SRGB, VK_FORMAT_R8G8B8A8_SRGB };
 for(auto fmt : preferred)
  for(const auto& f : formats)
   if((f.format == fmt || f.format == VK_FORMAT_UNDEFINED) && f.colorSpace == VK_COLOR_SPACE_SRGB_NONLINEAR_KHR)
    return { fmt, f.colorSpace };
 return { VK_FORMAT_UNDEFINED, VK_COLOR_SPACE_SRGB_NONLINEAR_KHR };
}

// Matches the push constant block in vulkan.frag. Vulkan 1.0 guarantees 128 bytes.
struct BlitParams
{
 float dest[4];
 int32 width, height;
 uint32 start;
 int32 format;
 float sharp[2];
 int32 rotation, alpha;
 float scan[4];
 float goat[4];
 int32 pattern, screen_height, srgb, line_axis;
};
static_assert(sizeof(BlitParams) == 96, "Vulkan push constant layout");

struct Draw
{
 MDFN_Rect dest;
 bool osd;
 BlitParams params;
};

struct Buffer
{
 VkBuffer buffer = VK_NULL_HANDLE;
 VkDeviceMemory memory = VK_NULL_HANDLE;
 VkMemoryPropertyFlags flags = 0;
 VkDeviceSize capacity = 0;
 void* mapping = nullptr;
};

// Resources in a frame slot may be reused once its submit fence signals.
struct Frame
{
 VkCommandBuffer cmd = VK_NULL_HANDLE;
 VkFence fence = VK_NULL_HANDLE;
 bool submitted = false;
 VkSemaphore acquired = VK_NULL_HANDLE;
 VkDescriptorSet descriptor = VK_NULL_HANDLE;
 Buffer upload, local;
};

struct Target
{
 VkImage image = VK_NULL_HANDLE;
 VkImageView view = VK_NULL_HANDLE;
 VkFramebuffer fb = VK_NULL_HANDLE;
 // Presentation can outlive a submission fence. Reuse the signal semaphore
 // only after the corresponding swapchain image has been acquired again.
 VkSemaphore rendered = VK_NULL_HANDLE;
};

#ifdef MDFN_LIBRASHADER
static void SlangCheck(libra_error_t error)
{
 if(!error) return;
 char* message = nullptr;
 libra_error_write(error, &message);
 const std::string text = message ? message : "Unknown Slang error";
 libra_error_free_string(&message);
 libra_error_free(&error);
 throw MDFN_Error(0, "Slang: %s", text.c_str());
}
#endif

class VulkanBlitter final : public VideoBlitter
{
 public:
 VulkanBlitter(int w, int h, const VulkanConfig& config) :
  width(w), height(h), vsync(config.vsync), scanlines(config.slang_preset.empty() ? config.scanlines : 0), shader(config.slang_preset.empty() ? config.shader : SHADER_NONE), shader_params(config.shader_params), slang_preset(config.slang_preset) { }
 ~VulkanBlitter() override;
 void Init(SDL_Window* window, int device_index);

 void SetViewport(int w, int h) override { width = w; height = h; }
 void BeginFrame(bool clear) override;
 void Blit(const MDFN_Surface*, const MDFN_Rect*, const MDFN_Rect*, const MDFN_Rect*, int, int, int) override;
 void BlitOSD(const MDFN_Surface*, const MDFN_Rect*, const MDFN_Rect*, bool) override;
 void ReadPixels(MDFN_Surface*, const MDFN_Rect*) override;
 bool Present(SDL_Window*) override;

 private:
 int width, height;
 const bool vsync;
 const int scanlines;
 const ShaderType shader;
 const ShaderParams shader_params;
 const std::string slang_preset;
#ifdef MDFN_LIBRASHADER
 libra_vk_filter_chain_t slang = nullptr;
 uint64 slang_frame = 0;
 struct SlangSource { Target target; VkDeviceMemory memory = VK_NULL_HANDLE; VkExtent2D size = {}; };
 SlangSource slang_sources[2];
 VkRenderPass load_pass = VK_NULL_HANDLE;
 void DestroySlangSources();
 void SlangSourceSize(VkExtent2D size);
#endif

#define DECLARE_PROC(name) PFN_vk##name vk##name = nullptr;
 INSTANCE_FUNCTIONS(DECLARE_PROC)
 DEVICE_FUNCTIONS(DECLARE_PROC)
#undef DECLARE_PROC

 VkInstance instance = VK_NULL_HANDLE;
 VkSurfaceKHR surface = VK_NULL_HANDLE;
 VkPhysicalDevice gpu = VK_NULL_HANDLE;
 VkPhysicalDeviceMemoryProperties memory_props = {};
 VkPhysicalDeviceLimits limits = {};
 uint32 graphics_family = 0, present_family = 0;
 VkDevice device = VK_NULL_HANDLE;
 VkQueue graphics_queue = VK_NULL_HANDLE, present_queue = VK_NULL_HANDLE;
 VkCommandPool commands = VK_NULL_HANDLE;
 VkDescriptorSetLayout set_layout = VK_NULL_HANDLE;
 VkPipelineLayout pipeline_layout = VK_NULL_HANDLE;
 VkDescriptorPool descriptors = VK_NULL_HANDLE;
 VkRenderPass pass = VK_NULL_HANDLE;
 VkPipeline game_pipeline = VK_NULL_HANDLE, osd_pipeline = VK_NULL_HANDLE;
 VkFormat format = VK_FORMAT_UNDEFINED;
 VkSwapchainKHR swapchain = VK_NULL_HANDLE;
 VkExtent2D extent = {};
 int drawable_w = 0, drawable_h = 0;
 bool dirty = true, surface_lost = false, suboptimal = false;
 unsigned surface_losses = 0, stale_frames = 0, acquire_timeouts = 0;
 std::vector<Target> targets;
 static const unsigned frame_count = 2;
 Frame frames[frame_count];
 unsigned current = 0;
 std::vector<Draw> draws;
 VkDeviceSize used = 0;

 void CreateSurface(SDL_Window* window);
 void CreateDevice(int device_index);
 void CreateFrameResources();
 void CreatePipelines(VkFormat fmt);
 void DestroyPipelines();
 void CreateTarget(Target& t, VkExtent2D size);
 void DestroyTarget(Target& t);
 bool PrepareSwapchain(SDL_Window* window);
 void DestroySwapchain();
 VkMemoryPropertyFlags Allocate(const VkMemoryRequirements& req, VkMemoryPropertyFlags required, VkMemoryPropertyFlags preferred, VkDeviceMemory& memory, void** mapping = nullptr);
 void CreateBuffer(Buffer& b, VkDeviceSize size, VkBufferUsageFlags usage, VkMemoryPropertyFlags required, VkMemoryPropertyFlags preferred = 0);
 void DestroyBuffer(Buffer& b);
 void Reserve(Frame& frame, VkDeviceSize bytes);
 void Upload(Draw& d, const MDFN_Surface& src, MDFN_Rect rect, int step);
 void Wait(Frame& frame);
 void Record(const Target& t, VkExtent2D size, const MDFN_Rect* capture = nullptr, VkBuffer readback = VK_NULL_HANDLE);
 void Submit(VkSemaphore rendered);
};

void VulkanBlitter::Init(SDL_Window* window, int device_index)
{
 auto get_proc = reinterpret_cast<PFN_vkGetInstanceProcAddr>(SDL_Vulkan_GetVkGetInstanceProcAddr());
 if(!get_proc)
  throw MDFN_Error(0, "SDL_Vulkan_GetVkGetInstanceProcAddr: %s", SDL_GetError());

 unsigned count = 0;
 if(!SDL_Vulkan_GetInstanceExtensions(window, &count, nullptr))
  throw MDFN_Error(0, "SDL_Vulkan_GetInstanceExtensions: %s", SDL_GetError());
 std::vector<const char*> extensions(count);
 if(!SDL_Vulkan_GetInstanceExtensions(window, &count, extensions.data()))
  throw MDFN_Error(0, "SDL_Vulkan_GetInstanceExtensions: %s", SDL_GetError());
 extensions.resize(count);

 VkApplicationInfo app = { VK_STRUCTURE_TYPE_APPLICATION_INFO };
 app.pApplicationName = "Mednafen";
 app.apiVersion = VK_API_VERSION_1_0;
#ifdef MDFN_LIBRASHADER
 if(!slang_preset.empty()) app.apiVersion = VK_API_VERSION_1_1;
#endif
 VkInstanceCreateInfo ci = { VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO };
#ifdef VK_KHR_portability_enumeration
 // MoltenVK devices are normally hidden by the Vulkan loader.
 auto vkEnumerateInstanceExtensionProperties = Load<PFN_vkEnumerateInstanceExtensionProperties>(get_proc(nullptr, "vkEnumerateInstanceExtensionProperties"), "vkEnumerateInstanceExtensionProperties");
 const auto available = VK_ENUMERATE(VkExtensionProperties, vkEnumerateInstanceExtensionProperties, nullptr);
 if(HasExtension(available, VK_KHR_PORTABILITY_ENUMERATION_EXTENSION_NAME))
 {
  ci.flags |= VK_INSTANCE_CREATE_ENUMERATE_PORTABILITY_BIT_KHR;
  for(const char* name : { VK_KHR_PORTABILITY_ENUMERATION_EXTENSION_NAME, VK_KHR_GET_PHYSICAL_DEVICE_PROPERTIES_2_EXTENSION_NAME })
   if(HasExtension(available, name) && std::none_of(extensions.begin(), extensions.end(), [name](const char* e) { return !strcmp(name, e); }))
    extensions.push_back(name);
 }
#endif
 ci.pApplicationInfo = &app;
 ci.enabledExtensionCount = extensions.size();
 ci.ppEnabledExtensionNames = extensions.data();
 auto vkCreateInstance = Load<PFN_vkCreateInstance>(get_proc(nullptr, "vkCreateInstance"), "vkCreateInstance");
 VK_CREATE(instance, vkCreateInstance, &ci, nullptr);
#define LOAD_INSTANCE(name) vk##name = Load<PFN_vk##name>(get_proc(instance, "vk" #name), "vk" #name);
 INSTANCE_FUNCTIONS(LOAD_INSTANCE)
#undef LOAD_INSTANCE

 CreateSurface(window);
 CreateDevice(device_index);
 CreateFrameResources();
 // The first Present() will also handle an initially minimized window.
 PrepareSwapchain(window);
#ifdef MDFN_LIBRASHADER
 if(!slang_preset.empty())
 {
  libra_shader_preset_t preset = nullptr;
  SlangCheck(libra_preset_create(slang_preset.c_str(), &preset));
  libra_device_vk_t info = { gpu, instance, device, graphics_queue, get_proc };
  filter_chain_vk_opt_t options = {};
  options.version = libra_instance_api_version();
  options.frames_in_flight = frame_count;
  // Caching is disabled: shared storage has no reliable shader-cache location.
  options.disable_cache = true;
  libra_error_t error = libra_vk_filter_chain_create(&preset, info, &options, &slang);
  if(preset) libra_preset_free(&preset);
  SlangCheck(error);
  MDFN_printf("Vulkan Slang preset loaded: %s\n", slang_preset.c_str());
 }
#else
 if(!slang_preset.empty()) throw MDFN_Error(0, "This build does not support Slang presets.");
#endif
}

void VulkanBlitter::CreateSurface(SDL_Window* window)
{
 VkSurfaceKHR created = VK_NULL_HANDLE;
 if(!SDL_Vulkan_CreateSurface(window, instance, &created))
  throw VulkanError("SDL_Vulkan_CreateSurface: ", SDL_GetError());
 surface = created;
}

void VulkanBlitter::CreateDevice(int device_index)
{
 const auto devices = VK_ENUMERATE(VkPhysicalDevice, vkEnumeratePhysicalDevices, instance);
 int best = -1;
 unsigned selected = 0;
 bool portability = false;
 for(unsigned i = 0; i < devices.size(); i++)
 {
  const VkPhysicalDevice candidate = devices[i];
  VkPhysicalDeviceProperties props;
  vkGetPhysicalDeviceProperties(candidate, &props);
  MDFN_printf(_("Vulkan device %u: %s (API %u.%u.%u)\n"), i, props.deviceName,
   VK_VERSION_MAJOR(props.apiVersion), VK_VERSION_MINOR(props.apiVersion), VK_VERSION_PATCH(props.apiVersion));
  if(device_index >= 0 && (unsigned)device_index != i)
   continue;

  const auto extensions = VK_ENUMERATE(VkExtensionProperties, vkEnumerateDeviceExtensionProperties, candidate, nullptr);
  if(!HasExtension(extensions, VK_KHR_SWAPCHAIN_EXTENSION_NAME))
   continue;

  uint32 count = 0;
  vkGetPhysicalDeviceQueueFamilyProperties(candidate, &count, nullptr);
  std::vector<VkQueueFamilyProperties> families(count);
  vkGetPhysicalDeviceQueueFamilyProperties(candidate, &count, families.data());
  uint32 graphics = UINT32_MAX, present = UINT32_MAX;
  for(uint32 j = 0; j < count; j++)
  {
   VkBool32 supported = VK_FALSE;
   VK_CHECK(vkGetPhysicalDeviceSurfaceSupportKHR(candidate, j, surface, &supported));
   if(families[j].queueFlags & VK_QUEUE_GRAPHICS_BIT)
    graphics = j;
   if(supported)
    present = j;
   if(graphics == j && present == j)
    break;
  }
  if(graphics == UINT32_MAX || present == UINT32_MAX)
   continue;
  if(ChooseFormat(VK_ENUMERATE(VkSurfaceFormatKHR, vkGetPhysicalDeviceSurfaceFormatsKHR, candidate, surface)).format == VK_FORMAT_UNDEFINED)
   continue;

  int score = 2;
  if(props.deviceType == VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU) score = 6;
  if(props.deviceType == VK_PHYSICAL_DEVICE_TYPE_INTEGRATED_GPU) score = 4;
  if(props.deviceType == VK_PHYSICAL_DEVICE_TYPE_CPU) score = 0;
  score += (graphics == present);
  if(score > best)
  {
   gpu = candidate;
   limits = props.limits;
   best = score;
   selected = i;
   graphics_family = graphics;
   present_family = present;
   portability = HasExtension(extensions, "VK_KHR_portability_subset");
  }
 }
 if(!gpu)
  throw MDFN_Error(0, _("No suitable Vulkan device with graphics and presentation support (video.vkdevice=%d)."), device_index);

 MDFN_printf(_("Using Vulkan device %u.\n"), selected);
 vkGetPhysicalDeviceMemoryProperties(gpu, &memory_props);
 const float priority = 1.0f;
 VkDeviceQueueCreateInfo queues[2] = {};
 for(unsigned i = 0; i < 2; i++)
 {
  queues[i].sType = VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO;
  queues[i].queueFamilyIndex = i ? present_family : graphics_family;
  queues[i].queueCount = 1;
  queues[i].pQueuePriorities = &priority;
 }
 const char* extensions[] = { VK_KHR_SWAPCHAIN_EXTENSION_NAME, "VK_KHR_portability_subset" };
 VkDeviceCreateInfo ci = { VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO };
 ci.queueCreateInfoCount = graphics_family == present_family ? 1 : 2;
 ci.pQueueCreateInfos = queues;
 ci.enabledExtensionCount = portability ? 2 : 1;
 ci.ppEnabledExtensionNames = extensions;
 VK_CREATE(device, vkCreateDevice, gpu, &ci, nullptr);
#define LOAD_DEVICE(name) vk##name = Load<PFN_vk##name>(vkGetDeviceProcAddr(device, "vk" #name), "vk" #name);
 DEVICE_FUNCTIONS(LOAD_DEVICE)
#undef LOAD_DEVICE
 vkGetDeviceQueue(device, graphics_family, 0, &graphics_queue);
 vkGetDeviceQueue(device, present_family, 0, &present_queue);
}

void VulkanBlitter::CreateFrameResources()
{
 VkCommandPoolCreateInfo cp = { VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO };
 cp.flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;
 cp.queueFamilyIndex = graphics_family;
 VK_CREATE(commands, vkCreateCommandPool, device, &cp, nullptr);

 VkDescriptorSetLayoutBinding binding = { 0, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr };
 VkDescriptorSetLayoutCreateInfo sl = { VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO };
 sl.bindingCount = 1;
 sl.pBindings = &binding;
 VK_CREATE(set_layout, vkCreateDescriptorSetLayout, device, &sl, nullptr);
 VkPushConstantRange range = { VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(BlitParams) };
 VkPipelineLayoutCreateInfo pl = { VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO };
 pl.setLayoutCount = 1;
 pl.pSetLayouts = &set_layout;
 pl.pushConstantRangeCount = 1;
 pl.pPushConstantRanges = &range;
 VK_CREATE(pipeline_layout, vkCreatePipelineLayout, device, &pl, nullptr);
 VkDescriptorPoolSize size = { VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, frame_count };
 VkDescriptorPoolCreateInfo pool = { VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO };
 pool.maxSets = frame_count;
 pool.poolSizeCount = 1;
 pool.pPoolSizes = &size;
 VK_CREATE(descriptors, vkCreateDescriptorPool, device, &pool, nullptr);

 for(auto& f : frames)
 {
  VkCommandBufferAllocateInfo ca = { VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO };
  ca.commandPool = commands;
  ca.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
  ca.commandBufferCount = 1;
  VK_CHECK(vkAllocateCommandBuffers(device, &ca, &f.cmd));
  VkDescriptorSetAllocateInfo da = { VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO };
  da.descriptorPool = descriptors;
  da.descriptorSetCount = 1;
  da.pSetLayouts = &set_layout;
  VK_CHECK(vkAllocateDescriptorSets(device, &da, &f.descriptor));
  VkFenceCreateInfo fi = { VK_STRUCTURE_TYPE_FENCE_CREATE_INFO };
  VK_CREATE(f.fence, vkCreateFence, device, &fi, nullptr);
  VkSemaphoreCreateInfo si = { VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO };
  VK_CREATE(f.acquired, vkCreateSemaphore, device, &si, nullptr);
 }
}

void VulkanBlitter::CreatePipelines(VkFormat fmt)
{
 VkAttachmentDescription attachment = {};
 attachment.format = fmt;
 attachment.samples = VK_SAMPLE_COUNT_1_BIT;
 attachment.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
 attachment.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
 attachment.stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
 attachment.stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
 attachment.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
 attachment.finalLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
 VkAttachmentReference ref = { 0, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL };
 VkSubpassDescription sub = {};
 sub.pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS;
 sub.colorAttachmentCount = 1;
 sub.pColorAttachments = &ref;
 VkSubpassDependency dep = {};
 dep.srcSubpass = VK_SUBPASS_EXTERNAL;
 dep.dstSubpass = 0;
 dep.srcStageMask = dep.dstStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
 dep.srcAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
 dep.dstAccessMask = VK_ACCESS_COLOR_ATTACHMENT_READ_BIT | VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
 VkRenderPassCreateInfo rp = { VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO };
 rp.attachmentCount = 1;
 rp.pAttachments = &attachment;
 rp.subpassCount = 1;
 rp.pSubpasses = &sub;
 rp.dependencyCount = 1;
 rp.pDependencies = &dep;
 VK_CREATE(pass, vkCreateRenderPass, device, &rp, nullptr);
#ifdef MDFN_LIBRASHADER
 attachment.loadOp = VK_ATTACHMENT_LOAD_OP_LOAD;
 attachment.initialLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
 VK_CREATE(load_pass, vkCreateRenderPass, device, &rp, nullptr);
#endif

 VkPipelineShaderStageCreateInfo stages[2] = {};
 try
 {
  for(unsigned i = 0; i < 2; i++)
  {
   VkShaderModuleCreateInfo sm = { VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO };
   sm.pCode = i ? frag_spv : vert_spv;
   sm.codeSize = i ? sizeof(frag_spv) : sizeof(vert_spv);
   stages[i].sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
   stages[i].stage = i ? VK_SHADER_STAGE_FRAGMENT_BIT : VK_SHADER_STAGE_VERTEX_BIT;
   stages[i].pName = "main";
   VK_CREATE(stages[i].module, vkCreateShaderModule, device, &sm, nullptr);
  }
  VkPipelineVertexInputStateCreateInfo vi = { VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO };
  VkPipelineInputAssemblyStateCreateInfo ia = { VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO };
  ia.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
  VkPipelineViewportStateCreateInfo vp = { VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO };
  vp.viewportCount = vp.scissorCount = 1;
  VkPipelineRasterizationStateCreateInfo rs = { VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO };
  rs.polygonMode = VK_POLYGON_MODE_FILL;
  rs.cullMode = VK_CULL_MODE_NONE;
  rs.lineWidth = 1.0f;
  VkPipelineMultisampleStateCreateInfo ms = { VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO };
  ms.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;
  VkPipelineColorBlendAttachmentState blend = {};
  blend.srcColorBlendFactor = VK_BLEND_FACTOR_SRC_ALPHA;
  blend.dstColorBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
  blend.colorBlendOp = VK_BLEND_OP_ADD;
  blend.srcAlphaBlendFactor = VK_BLEND_FACTOR_ONE;
  blend.dstAlphaBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
  blend.alphaBlendOp = VK_BLEND_OP_ADD;
  blend.colorWriteMask = VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT | VK_COLOR_COMPONENT_B_BIT | VK_COLOR_COMPONENT_A_BIT;
  VkPipelineColorBlendStateCreateInfo cb = { VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO };
  cb.attachmentCount = 1;
  cb.pAttachments = &blend;
  VkDynamicState states[] = { VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR };
  VkPipelineDynamicStateCreateInfo dyn = { VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO };
  dyn.dynamicStateCount = 2;
  dyn.pDynamicStates = states;

  VkGraphicsPipelineCreateInfo pi = { VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO };
  pi.stageCount = 2;
  pi.pStages = stages;
  pi.pVertexInputState = &vi;
  pi.pInputAssemblyState = &ia;
  pi.pViewportState = &vp;
  pi.pRasterizationState = &rs;
  pi.pMultisampleState = &ms;
  pi.pColorBlendState = &cb;
  pi.pDynamicState = &dyn;
  pi.layout = pipeline_layout;
  pi.renderPass = pass;

  // Specialize once at initialization, so the usual nearest-neighbor and
  // interpolation paths don't also pay for the 21 samples used by SABR.
  int32 effect = 0;
  if(shader == SHADER_SCALE2X) effect = 1;
  if(shader == SHADER_SABR) effect = 2;
  if(shader == SHADER_GOAT) effect = 3;
  VkSpecializationMapEntry entry = { 0, 0, sizeof(effect) };
  VkSpecializationInfo spec = { 1, &entry, sizeof(effect), &effect };
  stages[1].pSpecializationInfo = &spec;
  VK_CREATE(game_pipeline, vkCreateGraphicsPipelines, device, VK_NULL_HANDLE, 1, &pi, nullptr);
  effect = 4;
  blend.blendEnable = VK_TRUE;
  VK_CREATE(osd_pipeline, vkCreateGraphicsPipelines, device, VK_NULL_HANDLE, 1, &pi, nullptr);
 }
 catch(...)
 {
  for(const auto& s : stages)
   if(s.module) vkDestroyShaderModule(device, s.module, nullptr);
  throw;
 }
 for(const auto& s : stages)
  vkDestroyShaderModule(device, s.module, nullptr);
 format = fmt;
}

void VulkanBlitter::DestroyPipelines()
{
#ifdef MDFN_LIBRASHADER
 DestroySlangSources();
 if(load_pass) vkDestroyRenderPass(device, load_pass, nullptr);
 load_pass = VK_NULL_HANDLE;
#endif
 if(game_pipeline) vkDestroyPipeline(device, game_pipeline, nullptr);
 if(osd_pipeline) vkDestroyPipeline(device, osd_pipeline, nullptr);
 if(pass) vkDestroyRenderPass(device, pass, nullptr);
 game_pipeline = osd_pipeline = VK_NULL_HANDLE;
 pass = VK_NULL_HANDLE;
 format = VK_FORMAT_UNDEFINED;
}

void VulkanBlitter::CreateTarget(Target& t, VkExtent2D size)
{
 VkImageViewCreateInfo vi = { VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO };
 vi.image = t.image;
 vi.viewType = VK_IMAGE_VIEW_TYPE_2D;
 vi.format = format;
 vi.subresourceRange = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1 };
 VK_CREATE(t.view, vkCreateImageView, device, &vi, nullptr);
 VkFramebufferCreateInfo fi = { VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO };
 fi.renderPass = pass;
 fi.attachmentCount = 1;
 fi.pAttachments = &t.view;
 fi.width = size.width;
 fi.height = size.height;
 fi.layers = 1;
 VK_CREATE(t.fb, vkCreateFramebuffer, device, &fi, nullptr);
}

void VulkanBlitter::DestroyTarget(Target& t)
{
 if(t.fb) vkDestroyFramebuffer(device, t.fb, nullptr);
 if(t.view) vkDestroyImageView(device, t.view, nullptr);
 if(t.rendered) vkDestroySemaphore(device, t.rendered, nullptr);
}

void VulkanBlitter::DestroySwapchain()
{
 for(auto& t : targets)
  DestroyTarget(t);
 targets.clear();
 if(swapchain) vkDestroySwapchainKHR(device, swapchain, nullptr);
 swapchain = VK_NULL_HANDLE;
}

bool VulkanBlitter::PrepareSwapchain(SDL_Window* window)
{
 int w = 0, h = 0;
 SDL_Vulkan_GetDrawableSize(window, &w, &h);
 if(w <= 0 || h <= 0)
  return false;
 if(!dirty && w == drawable_w && h == drawable_h)
  return true;
 if(w != drawable_w || h != drawable_h)
 {
  // Track the requested size even if recreation itself reports OUT_OF_DATE.
  // Otherwise a failed resize can reset the retry counter on every frame.
  drawable_w = w;
  drawable_h = h;
  stale_frames = acquire_timeouts = 0;
  suboptimal = false;
 }
 dirty = true;

 // This is not a per-frame wait. Both queues must stop using the old images
 // before we can release their framebuffers and presentation semaphores.
 if(swapchain || surface_lost)
 {
  VK_CHECK(vkDeviceWaitIdle(device));
  DestroySwapchain();
 }
 if(surface_lost)
 {
  vkDestroySurfaceKHR(instance, surface, nullptr);
  surface = VK_NULL_HANDLE;
  CreateSurface(window);
  VkBool32 supported = VK_FALSE;
  VK_CHECK(vkGetPhysicalDeviceSurfaceSupportKHR(gpu, present_family, surface, &supported));
  if(!supported)
   throw VulkanError(_("The Vulkan presentation queue cannot use the new window surface."));
  surface_lost = false;
 }
 VkSurfaceCapabilitiesKHR caps;
 VK_CHECK(vkGetPhysicalDeviceSurfaceCapabilitiesKHR(gpu, surface, &caps));
 extent = caps.currentExtent;
 if(extent.width == UINT32_MAX)
 {
  extent.width = std::max(caps.minImageExtent.width, std::min(caps.maxImageExtent.width, (uint32)w));
  extent.height = std::max(caps.minImageExtent.height, std::min(caps.maxImageExtent.height, (uint32)h));
 }
 if(!extent.width || !extent.height)
  return false;
 if(extent.width > limits.maxFramebufferWidth || extent.height > limits.maxFramebufferHeight ||
    extent.width > limits.maxViewportDimensions[0] || extent.height > limits.maxViewportDimensions[1])
  throw MDFN_Error(0, _("Vulkan window size exceeds the device's framebuffer or viewport limits."));

 const auto fmt = ChooseFormat(VK_ENUMERATE(VkSurfaceFormatKHR, vkGetPhysicalDeviceSurfaceFormatsKHR, gpu, surface));
 if(fmt.format == VK_FORMAT_UNDEFINED || !(caps.supportedUsageFlags & VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT))
  throw VulkanError(_("No supported Vulkan surface format."));
 if(format != fmt.format)
 {
  DestroyPipelines();
  CreatePipelines(fmt.format);
 }

 VkPresentModeKHR mode = VK_PRESENT_MODE_FIFO_KHR;
 if(!vsync)
 {
  const auto modes = VK_ENUMERATE(VkPresentModeKHR, vkGetPhysicalDeviceSurfacePresentModesKHR, gpu, surface);
  for(auto preferred : { VK_PRESENT_MODE_IMMEDIATE_KHR, VK_PRESENT_MODE_MAILBOX_KHR })
   if(std::find(modes.begin(), modes.end(), preferred) != modes.end())
   {
    mode = preferred;
    break;
   }
 }

 const uint32 queues[] = { graphics_family, present_family };
 VkSwapchainCreateInfoKHR ci = { VK_STRUCTURE_TYPE_SWAPCHAIN_CREATE_INFO_KHR };
 ci.surface = surface;
 ci.minImageCount = caps.minImageCount + 1;
 if(caps.maxImageCount && ci.minImageCount > caps.maxImageCount)
  ci.minImageCount = caps.maxImageCount;
 ci.imageFormat = format;
 ci.imageColorSpace = fmt.colorSpace;
 ci.imageExtent = extent;
 ci.imageArrayLayers = 1;
 ci.imageUsage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT;
 ci.imageSharingMode = VK_SHARING_MODE_EXCLUSIVE;
 if(graphics_family != present_family)
 {
  ci.imageSharingMode = VK_SHARING_MODE_CONCURRENT;
  ci.queueFamilyIndexCount = 2;
  ci.pQueueFamilyIndices = queues;
 }
 ci.preTransform = caps.currentTransform;
#ifdef __ANDROID__
 // We draw in the Activity's logical landscape coordinates, not in the
 // panel's native portrait coordinates. Ask Android's compositor to perform
 // its rotation instead of claiming that our pixels are already pre-rotated.
 if(!(caps.supportedTransforms & VK_SURFACE_TRANSFORM_IDENTITY_BIT_KHR))
  throw VulkanError(_("Android Vulkan surface does not support identity presentation."));
 ci.preTransform = VK_SURFACE_TRANSFORM_IDENTITY_BIT_KHR;
 MDFN_printf("Vulkan Android surface transform: current=0x%x, supported=0x%x, presentation=identity\n",
             (unsigned)caps.currentTransform, (unsigned)caps.supportedTransforms);
#endif
 for(auto alpha : { VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR, VK_COMPOSITE_ALPHA_PRE_MULTIPLIED_BIT_KHR,
                    VK_COMPOSITE_ALPHA_POST_MULTIPLIED_BIT_KHR, VK_COMPOSITE_ALPHA_INHERIT_BIT_KHR })
  if(caps.supportedCompositeAlpha & alpha)
  {
   ci.compositeAlpha = alpha;
   break;
  }
 ci.presentMode = mode;
 ci.clipped = VK_TRUE;
 VK_CREATE(swapchain, vkCreateSwapchainKHR, device, &ci, nullptr);

 const auto images = VK_ENUMERATE(VkImage, vkGetSwapchainImagesKHR, device, swapchain);
 targets.resize(images.size());
 for(size_t i = 0; i < images.size(); i++)
 {
  targets[i].image = images[i];
  CreateTarget(targets[i], extent);
  VkSemaphoreCreateInfo si = { VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO };
  VK_CREATE(targets[i].rendered, vkCreateSemaphore, device, &si, nullptr);
 }
 dirty = false;
 MDFN_printf(_("Vulkan swapchain: %ux%u, %u images, %s\n"), extent.width, extent.height, (unsigned)images.size(),
  mode == VK_PRESENT_MODE_FIFO_KHR ? "FIFO" : mode == VK_PRESENT_MODE_MAILBOX_KHR ? "Mailbox" : "Immediate");
 return true;
}

VkMemoryPropertyFlags VulkanBlitter::Allocate(const VkMemoryRequirements& req, VkMemoryPropertyFlags required,
                                              VkMemoryPropertyFlags preferred, VkDeviceMemory& memory, void** mapping)
{
 VkMemoryAllocateInfo info = { VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO };
 info.allocationSize = req.size;
 VkResult result = VK_ERROR_FEATURE_NOT_PRESENT;
 const char* operation = "vkAllocateMemory";
 // Try preferred memory first, but a small host-visible BAR may already be full.
 for(int prefer = 1; prefer >= 0; prefer--)
 {
  for(uint32 i = 0; i < memory_props.memoryTypeCount; i++)
  {
   const auto flags = memory_props.memoryTypes[i].propertyFlags;
   if(!(req.memoryTypeBits & (1U << i)) || (flags & required) != required || ((flags & preferred) == preferred) != (bool)prefer)
    continue;
   info.memoryTypeIndex = i;
   VkDeviceMemory allocation;
   operation = "vkAllocateMemory";
   result = vkAllocateMemory(device, &info, nullptr, &allocation);
   if(result == VK_ERROR_OUT_OF_DEVICE_MEMORY)
    continue;
   Check(result, operation);
   if(mapping)
   {
    // Map before binding so that a failed mapping can use another heap.
    void* data;
    operation = "vkMapMemory";
    result = vkMapMemory(device, allocation, 0, VK_WHOLE_SIZE, 0, &data);
    if(result != VK_SUCCESS)
    {
     vkFreeMemory(device, allocation, nullptr);
     if(result == VK_ERROR_MEMORY_MAP_FAILED || result == VK_ERROR_OUT_OF_DEVICE_MEMORY)
      continue;
     throw VulkanError(result, operation);
    }
    *mapping = data;
    #ifdef __ANDROID__
    MDFN_printf("Vulkan map: %llu bytes, type %u, flags 0x%x, address %p\n",
                (unsigned long long)req.size, i, flags, data);
    #endif
   }
   memory = allocation;
   return flags;
  }
 }
 throw VulkanError(result, operation);
}

void VulkanBlitter::CreateBuffer(Buffer& b, VkDeviceSize size, VkBufferUsageFlags usage,
                                  VkMemoryPropertyFlags required, VkMemoryPropertyFlags preferred)
{
 VkBufferCreateInfo ci = { VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO };
 ci.size = size;
 ci.usage = usage;
 ci.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
 VK_CREATE(b.buffer, vkCreateBuffer, device, &ci, nullptr);
 VkMemoryRequirements req;
 vkGetBufferMemoryRequirements(device, b.buffer, &req);
 b.flags = Allocate(req, required, preferred, b.memory, (required & VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT) ? &b.mapping : nullptr);
 VK_CHECK(vkBindBufferMemory(device, b.buffer, b.memory, 0));
 b.capacity = size;
}

void VulkanBlitter::DestroyBuffer(Buffer& b)
{
 if(b.mapping) vkUnmapMemory(device, b.memory);
 if(b.buffer) vkDestroyBuffer(device, b.buffer, nullptr);
 if(b.memory) vkFreeMemory(device, b.memory, nullptr);
 b = Buffer();
}

void VulkanBlitter::Reserve(Frame& frame, VkDeviceSize bytes)
{
 if(bytes <= frame.upload.capacity)
  return;
 if(bytes > limits.maxStorageBufferRange)
  throw MDFN_Error(0, _("Vulkan video data exceeds the device's storage buffer limit (%u bytes)."), limits.maxStorageBufferRange);

 VkDeviceSize capacity = 256 * 1024;
 while(capacity < bytes)
  capacity *= 2;
 capacity = std::min<VkDeviceSize>(capacity, limits.maxStorageBufferRange);
 Buffer upload, local;
 try
 {
  CreateBuffer(upload, capacity, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_SRC_BIT,
               VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
  if(!(upload.flags & VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT))
  {
   try
   {
    CreateBuffer(local, capacity, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
   }
   catch(const VulkanError& e)
   {
    // The additional local copy is an optimization. On low-memory devices
    // the fragment shader can read the host-visible storage buffer directly.
    if(e.result != VK_ERROR_OUT_OF_DEVICE_MEMORY && e.result != VK_ERROR_FEATURE_NOT_PRESENT)
     throw;
    DestroyBuffer(local);
    MDFN_printf(_("%s Using the Vulkan upload buffer directly.\n"), e.what());
   }
  }
 }
 catch(...)
 {
  DestroyBuffer(upload);
  DestroyBuffer(local);
  throw;
 }

 if(used)
  memcpy(upload.mapping, frame.upload.mapping, used);
 DestroyBuffer(frame.upload);
 DestroyBuffer(frame.local);
 frame.upload = upload;
 frame.local = local;
 VkDescriptorBufferInfo info = { local.buffer ? local.buffer : upload.buffer, 0, capacity };
 VkWriteDescriptorSet write = { VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET };
 write.dstSet = frame.descriptor;
 write.descriptorCount = 1;
 write.descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
 write.pBufferInfo = &info;
 vkUpdateDescriptorSets(device, 1, &write, 0, nullptr);
}

void VulkanBlitter::Wait(Frame& frame)
{
 if(frame.submitted)
 {
  VK_CHECK(vkWaitForFences(device, 1, &frame.fence, VK_TRUE, UINT64_MAX));
  frame.submitted = false;
 }
}

void VulkanBlitter::BeginFrame(bool)
{
 // The render pass always clears the entire attachment. An acquired image
 // need not contain the previous frame, including its letterbox borders.
 Wait(frames[current]);
 used = 0;
 draws.clear();
}

void VulkanBlitter::Upload(Draw& d, const MDFN_Surface& src, MDFN_Rect rect, int step)
{
 if(rect.w <= 0 || rect.h <= 0 || d.dest.w <= 0 || d.dest.h <= 0)
  return;
 if(rect.x < 0 || rect.y < 0 || rect.x > std::min(src.w, src.pitchinpix) - rect.w ||
    rect.y >= src.h || rect.h - 1 > (src.h - rect.y - 1) / step)
  throw MDFN_Error(0, _("Invalid Vulkan source rectangle (%d,%d %dx%d) for a %dx%d surface."), rect.x, rect.y, rect.w, rect.h, src.w, src.h);

 BlitParams& p = d.params;
 p.width = rect.w;
 p.height = rect.h;
 p.start = used / 4;
 switch(src.format.tag)
 {
  case MDFN_PixelFormat::ARGB32_8888: p.format = 0; break;
  case MDFN_PixelFormat::RGB16_565: p.format = MDFN_IS_BIGENDIAN ? 5 : 1; break;
  case MDFN_PixelFormat::IRGB16_1555: p.format = MDFN_IS_BIGENDIAN ? 6 : 2; break;
  default: throw MDFN_Error(0, _("Unsupported Vulkan source pixel format."));
 }

 const size_t row_size = (size_t)rect.w * src.format.opp;
 const VkDeviceSize bytes = (VkDeviceSize)row_size * rect.h;
 const VkDeviceSize aligned = (bytes + 3) & ~VkDeviceSize(3);
 Frame& f = frames[current];
 Reserve(f, used + aligned);
 uint8* dst = static_cast<uint8*>(f.upload.mapping) + used;
 const uint8* base = src.format.opp == 4 ? (const uint8*)src.pixels : (const uint8*)src.pixels16;
 const size_t pitch = (size_t)src.pitchinpix * src.format.opp;
 const uint8* start = base + rect.y * pitch + rect.x * src.format.opp;
 if(row_size == pitch && step == 1)
  memcpy(dst, start, bytes);
 else
  for(int y = 0; y < rect.h; y++)
   memcpy(dst + y * row_size, start + y * pitch * step, row_size);
 if(bytes != aligned)
  memset(dst + bytes, 0, aligned - bytes);
 used += aligned;
 draws.push_back(d);
}

void VulkanBlitter::BlitOSD(const MDFN_Surface* src, const MDFN_Rect* rect, const MDFN_Rect* dest, bool alpha)
{
 Draw d = {};
 d.dest = *dest;
 d.osd = true;
 d.params.alpha = alpha;
 Upload(d, *src, *rect, 1);
}

void VulkanBlitter::Blit(const MDFN_Surface* src, const MDFN_Rect* rect, const MDFN_Rect* dest,
                         const MDFN_Rect* original, int field, int ip, int rotation)
{
 Draw d = {};
 d.dest = *dest;
 BlitParams& p = d.params;
 p.rotation = rotation;
 const bool sideways = rotation == MDFN_ROTATE90 || rotation == MDFN_ROTATE270;
 const int dw = sideways ? dest->h : dest->w;
 const int dh = sideways ? dest->w : dest->h;
 if(!dw || !dh || !rect->w || !rect->h)
  return;

 bool x = true, y = true;
 float sharp = 0.0f;
 switch(shader)
 {
  case SHADER_NONE:
   x = ip == VIDEOIP_BILINEAR || ip == VIDEOIP_LINEAR_X;
   y = ip == VIDEOIP_BILINEAR || ip == VIDEOIP_LINEAR_Y;
   p.line_axis = ip == VIDEOIP_LINEAR_X ? 2 : ip == VIDEOIP_LINEAR_Y ? 1 : 0;
   break;
  case SHADER_AUTOIP:
  case SHADER_AUTOIPSHARPER:
   x = dw % rect->w;
   y = dh % rect->h;
   if(shader == SHADER_AUTOIPSHARPER) sharp = 0.5f;
   break;
  case SHADER_IPXNOTY:
  case SHADER_IPXNOTYSHARPER:
   y = false;
   if(shader == SHADER_IPXNOTYSHARPER) sharp = 0.5f;
   break;
  case SHADER_IPYNOTX:
  case SHADER_IPYNOTXSHARPER:
   x = false;
   if(shader == SHADER_IPYNOTXSHARPER) sharp = 0.5f;
   break;
  case SHADER_IPSHARPER: sharp = 0.5f; break;
  case SHADER_GOAT: sharp = 0.25f; break;
  case SHADER_SCALE2X:
  case SHADER_SABR: break;
 }
 p.sharp[0] = x ? std::max(1.0f, sharp * dw / rect->w) : 0;
 p.sharp[1] = y ? std::max(1.0f, sharp * dh / rect->h) : 0;
 if(!slang_preset.empty()) p.sharp[0] = p.sharp[1] = 0;

 // Scanlines are relative to the unscaled source, even with a CPU scaler.
 if(scanlines && !(shader == SHADER_GOAT && shader_params.goat_slen) && dh + (field >= 0) > original->h)
 {
  const bool hide_field = field >= 0 && (scanlines < 0 || dh == original->h);
  p.scan[0] = original->h * (hide_field ? 1 : 2);
  p.scan[1] = hide_field ? field : 0;
  p.scan[2] = (255 * std::abs(scanlines) / 100) / 255.0f;
 }

 MDFN_Rect source = *rect;
 int step = 1;
 if(shader == SHADER_GOAT)
 {
  if(!shader_params.goat_fprog && field >= 0 && source.h >= 2)
  {
   source.y += field;
   source.h = (source.h + 1 - field) / 2;
   step = 2;
   p.scan[3] = -0.5f * field;
  }
  // GOAT's divergence was defined against OpenGL's padded texture size.
  // Keep the same displacement for existing per-game configurations.
  p.goat[0] = shader_params.goat_hdiv * round_up_pow2(source.w) / dest->w;
  p.goat[1] = shader_params.goat_vdiv * round_up_pow2(source.h) / dest->h;
  p.goat[2] = shader_params.goat_tp;
  p.goat[3] = shader_params.goat_slen;
  p.pattern = shader_params.goat_pat;
 }
 Upload(d, *src, source, step);
}

#ifdef MDFN_LIBRASHADER
void VulkanBlitter::DestroySlangSources()
{
 for(auto& s : slang_sources)
 {
  DestroyTarget(s.target);
  if(s.target.image) vkDestroyImage(device, s.target.image, nullptr);
  if(s.memory) vkFreeMemory(device, s.memory, nullptr);
  s = SlangSource();
 }
}

void VulkanBlitter::SlangSourceSize(VkExtent2D size)
{
 auto& s = slang_sources[current];
 if(s.size.width == size.width && s.size.height == size.height) return;
 // Only this frame slot is in use here; BeginFrame waited its submit fence.
 DestroyTarget(s.target);
 if(s.target.image) vkDestroyImage(device, s.target.image, nullptr);
 if(s.memory) vkFreeMemory(device, s.memory, nullptr);
 s = SlangSource();
 VkImageCreateInfo ci = { VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO };
 ci.imageType = VK_IMAGE_TYPE_2D;
 ci.format = format;
 ci.extent = { size.width, size.height, 1 };
 ci.mipLevels = ci.arrayLayers = 1;
 ci.samples = VK_SAMPLE_COUNT_1_BIT;
 ci.tiling = VK_IMAGE_TILING_OPTIMAL;
 ci.usage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT;
 VK_CREATE(s.target.image, vkCreateImage, device, &ci, nullptr);
 VkMemoryRequirements req;
 vkGetImageMemoryRequirements(device, s.target.image, &req);
 Allocate(req, 0, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT, s.memory);
 VK_CHECK(vkBindImageMemory(device, s.target.image, s.memory, 0));
 CreateTarget(s.target, size);
 s.size = size;
}
#endif

void VulkanBlitter::Record(const Target& t, VkExtent2D size, const MDFN_Rect* capture, VkBuffer readback)
{
 Frame& f = frames[current];
 VkCommandBuffer cmd = f.cmd;
 VK_CHECK(vkResetCommandBuffer(cmd, 0));
 VkCommandBufferBeginInfo begin = { VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO };
 begin.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
 VK_CHECK(vkBeginCommandBuffer(cmd, &begin));

 if(used)
 {
  if(!(f.upload.flags & VK_MEMORY_PROPERTY_HOST_COHERENT_BIT))
  {
   VkMappedMemoryRange range = { VK_STRUCTURE_TYPE_MAPPED_MEMORY_RANGE };
   range.memory = f.upload.memory;
   range.size = VK_WHOLE_SIZE;
   VK_CHECK(vkFlushMappedMemoryRanges(device, 1, &range));
  }
  if(f.local.buffer)
  {
   VkBufferCopy copy = { 0, 0, used };
   vkCmdCopyBuffer(cmd, f.upload.buffer, f.local.buffer, 1, &copy);
   VkMemoryBarrier barrier = { VK_STRUCTURE_TYPE_MEMORY_BARRIER };
   barrier.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
   barrier.dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
   vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT, 0, 1, &barrier, 0, nullptr, 0, nullptr);
  }
  vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline_layout, 0, 1, &f.descriptor, 0, nullptr);
 }

 VkClearValue black = {};
 black.color.float32[3] = 1;
 VkRenderPassBeginInfo rp = { VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO };
 rp.renderPass = pass;
 rp.framebuffer = t.fb;
 rp.renderArea.extent = size;
 rp.clearValueCount = 1;
 rp.pClearValues = &black;
#ifdef MDFN_LIBRASHADER
 // Assemble all variable-width strips into one image at source resolution.
 // Never feed a window-sized, pre-scaled picture into CRT shaders.
 MDFN_Rect game = {};
 bool have_game = false;
 for(const auto& d : draws) if(!d.osd)
 {
  if(!have_game) { game = d.dest; have_game = true; }
  else {
   const int right = std::max(game.x + game.w, d.dest.x + d.dest.w);
   const int bottom = std::max(game.y + game.h, d.dest.y + d.dest.h);
   game.x = std::min(game.x, d.dest.x); game.y = std::min(game.y, d.dest.y);
   game.w = right - game.x; game.h = bottom - game.y;
  }
 }
 const bool filtered = slang && have_game && game.w > 0 && game.h > 0;
 if(filtered)
 {
  double scale_x = 0, scale_y = 0;
  for(const auto& d : draws) if(!d.osd && d.dest.w > 0 && d.dest.h > 0)
  {
   const bool sideways = d.params.rotation == MDFN_ROTATE90 || d.params.rotation == MDFN_ROTATE270;
   scale_x = std::max(scale_x, (double)(sideways ? d.params.height : d.params.width) / d.dest.w);
   scale_y = std::max(scale_y, (double)(sideways ? d.params.width : d.params.height) / d.dest.h);
  }
  VkExtent2D native = { (uint32)std::max(1L, std::lround(game.w * scale_x)), (uint32)std::max(1L, std::lround(game.h * scale_y)) };
  if(native.width > limits.maxImageDimension2D || native.height > limits.maxImageDimension2D)
   throw MDFN_Error(0, "Slang source exceeds Vulkan image limits");
  SlangSourceSize(native);
  const auto& source = slang_sources[current];
  VkRenderPassBeginInfo input = rp;
  input.framebuffer = source.target.fb;
  input.renderArea.extent = native;
  vkCmdBeginRenderPass(cmd, &input, VK_SUBPASS_CONTENTS_INLINE);
  VkViewport vp = { 0, 0, (float)native.width, (float)native.height, 0, 1 };
  vkCmdSetViewport(cmd, 0, 1, &vp);
  vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, game_pipeline);
  for(const auto& d : draws) if(!d.osd)
  {
   BlitParams p = d.params;
   const int x0 = std::lround((double)(d.dest.x - game.x) * native.width / game.w);
   const int y0 = std::lround((double)(d.dest.y - game.y) * native.height / game.h);
   const int x1 = std::lround((double)(d.dest.x + d.dest.w - game.x) * native.width / game.w);
   const int y1 = std::lround((double)(d.dest.y + d.dest.h - game.y) * native.height / game.h);
   if(x1 <= x0 || y1 <= y0) continue;
   p.dest[0] = x0; p.dest[1] = y0; p.dest[2] = x1-x0; p.dest[3] = y1-y0;
   p.screen_height = native.height;
   p.srgb = format == VK_FORMAT_B8G8R8A8_SRGB || format == VK_FORMAT_R8G8B8A8_SRGB;
   VkRect2D scissor = {{x0,y0},{(uint32)(x1-x0),(uint32)(y1-y0)}};
   vkCmdSetScissor(cmd, 0, 1, &scissor);
   vkCmdPushConstants(cmd, pipeline_layout, VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(p), &p);
   vkCmdDraw(cmd, 3, 1, 0, 0);
  }
  vkCmdEndRenderPass(cmd);
  VkImageMemoryBarrier image = { VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER };
  image.srcAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
  image.dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
  image.oldLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
  image.newLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
  image.srcQueueFamilyIndex = image.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
  image.image = source.target.image;
  image.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT,0,1,0,1};
  vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,0,0,nullptr,0,nullptr,1,&image);
 }
#endif
 vkCmdBeginRenderPass(cmd, &rp, VK_SUBPASS_CONTENTS_INLINE);
 VkViewport viewport = { 0, 0, (float)size.width, (float)size.height, 0, 1 };
 vkCmdSetViewport(cmd, 0, 1, &viewport);
 VkPipeline bound = VK_NULL_HANDLE;
 // SDL window coordinates can differ from the drawable's physical pixels.
 // Clip the scissor only; using the clipped rectangle as the texture mapping
 // would squash the picture when xscalefs/yscalefs exceed the display size.
#ifdef __ANDROID__
 // Android's native surface need not match SDL's requested window dimensions.
 // Fit the logical canvas uniformly, including during surface/inset changes.
 const double fit = std::min((double)size.width / width, (double)size.height / height);
 const double left_pad = (size.width - width * fit) / 2;
 const double top_pad = (size.height - height * fit) / 2;
 const auto sx = [&](int x) { return (int)std::lround(left_pad + x * fit); };
 const auto sy = [&](int y) { return (int)std::lround(top_pad + y * fit); };
#else
 const auto sx = [&](int x) { return (int)std::lround((double)x * size.width / width); };
 const auto sy = [&](int y) { return (int)std::lround((double)y * size.height / height); };
#endif
#ifdef MDFN_LIBRASHADER
 if(filtered)
 {
  // Clear letterboxing, run the complete preset outside a render pass, then
  // reopen the compatible LOAD pass for unfiltered Mednafen OSD.
  vkCmdEndRenderPass(cmd);
  const auto& source = slang_sources[current];
  libra_image_vk_t input = {source.target.image, format, source.size.width, source.size.height};
  libra_image_vk_t output = {t.image, format, size.width, size.height};
  libra_viewport_t view = {(float)sx(game.x), (float)sy(game.y), (uint32)(sx(game.x+game.w)-sx(game.x)), (uint32)(sy(game.y+game.h)-sy(game.y))};
  frame_vk_opt_t opt = {};
  opt.version = libra_instance_api_version();
  opt.clear_history = slang_frame == 0;
  opt.frame_direction = 1;
  opt.total_subframes = opt.current_subframe = 1;
  opt.aspect_ratio = (float)game.w / game.h;
  opt.frames_per_second = CurGame ? (double)CurGame->fps / 65536 / 256 : 60;
  opt.frametime_delta = std::lround(1000.0 / opt.frames_per_second);
  SlangCheck(libra_vk_filter_chain_frame(&slang, cmd, slang_frame++, input, output, &view, nullptr, &opt));
  if(slang_frame == 1) MDFN_printf("Vulkan Slang frame: source=%ux%u viewport=%ux%u passes=complete\n", source.size.width, source.size.height, view.width, view.height);
  rp.renderPass = load_pass;
  vkCmdBeginRenderPass(cmd, &rp, VK_SUBPASS_CONTENTS_INLINE);
  vkCmdSetViewport(cmd, 0, 1, &viewport);
  vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline_layout, 0, 1, &f.descriptor, 0, nullptr);
 }
#endif
 for(const auto& d : draws)
 {
#ifdef MDFN_LIBRASHADER
  if(filtered && !d.osd) continue;
#endif
  const int x0 = sx(d.dest.x), x1 = sx(d.dest.x + d.dest.w);
  const int y0 = sy(d.dest.y), y1 = sy(d.dest.y + d.dest.h);
  const int left = std::max(0, x0), right = std::min((int)size.width, x1);
  const int top = std::max(0, y0), bottom = std::min((int)size.height, y1);
  if(left >= right || top >= bottom)
   continue;

  const VkPipeline pipeline = d.osd ? osd_pipeline : game_pipeline;
  if(pipeline != bound)
  {
   vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline);
   bound = pipeline;
  }
  VkRect2D scissor = { { left, top }, { (uint32)(right - left), (uint32)(bottom - top) } };
  vkCmdSetScissor(cmd, 0, 1, &scissor);
  BlitParams p = d.params;
  p.dest[0] = x0;
  p.dest[1] = y0;
  p.dest[2] = x1 - x0;
  p.dest[3] = y1 - y0;
  p.screen_height = size.height;
  p.srgb = format == VK_FORMAT_B8G8R8A8_SRGB || format == VK_FORMAT_R8G8B8A8_SRGB;
  vkCmdPushConstants(cmd, pipeline_layout, VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(p), &p);
  vkCmdDraw(cmd, 3, 1, 0, 0);
 }
 vkCmdEndRenderPass(cmd);

 VkImageMemoryBarrier image = { VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER };
 image.srcAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
 image.dstAccessMask = capture ? VK_ACCESS_TRANSFER_READ_BIT : 0;
 image.oldLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
 image.newLayout = capture ? VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL : VK_IMAGE_LAYOUT_PRESENT_SRC_KHR;
 image.srcQueueFamilyIndex = image.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
 image.image = t.image;
 image.subresourceRange = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1 };
 vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,
  capture ? VK_PIPELINE_STAGE_TRANSFER_BIT : VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, 0, 0, nullptr, 0, nullptr, 1, &image);
 if(capture)
 {
  VkBufferImageCopy copy = {};
  copy.imageSubresource = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1 };
  copy.imageOffset = { capture->x, capture->y, 0 };
  copy.imageExtent = { (uint32)capture->w, (uint32)capture->h, 1 };
  vkCmdCopyImageToBuffer(cmd, t.image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, readback, 1, &copy);
  VkMemoryBarrier host = { VK_STRUCTURE_TYPE_MEMORY_BARRIER };
  host.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
  host.dstAccessMask = VK_ACCESS_HOST_READ_BIT;
  vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_HOST_BIT, 0, 1, &host, 0, nullptr, 0, nullptr);
 }
 VK_CHECK(vkEndCommandBuffer(cmd));
}

void VulkanBlitter::Submit(VkSemaphore rendered)
{
 Frame& f = frames[current];
 const VkPipelineStageFlags wait_stage = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
 VkSubmitInfo submit = { VK_STRUCTURE_TYPE_SUBMIT_INFO };
 if(rendered)
 {
  submit.waitSemaphoreCount = 1;
  submit.pWaitSemaphores = &f.acquired;
  submit.pWaitDstStageMask = &wait_stage;
  submit.signalSemaphoreCount = 1;
  submit.pSignalSemaphores = &rendered;
 }
 submit.commandBufferCount = 1;
 submit.pCommandBuffers = &f.cmd;
 VK_CHECK(vkResetFences(device, 1, &f.fence));
 VK_CHECK(vkQueueSubmit(graphics_queue, 1, &submit, f.fence));
 f.submitted = true;
}

bool VulkanBlitter::Present(SDL_Window* window)
{
 try
 {
  if(!PrepareSwapchain(window))
   return false;
  Frame& f = frames[current];
  uint32 index;
  // Keep the event loop responsive if the window is obscured mid-frame.
  VkResult r = vkAcquireNextImageKHR(device, swapchain, 100000000, f.acquired, VK_NULL_HANDLE, &index);
  if(r == VK_TIMEOUT || r == VK_NOT_READY)
  {
   // A compositor can stop handing out images to an obscured window. Give
   // it time, then replace a stalled swapchain before retrying the device.
   if(++acquire_timeouts == 10)
    dirty = true;
   if(acquire_timeouts >= 20 && (SDL_GetWindowFlags(window) & SDL_WINDOW_INPUT_FOCUS))
    throw VulkanError(r, "vkAcquireNextImageKHR");
   return false;
  }
  acquire_timeouts = 0;
  const bool acquired_suboptimal = r == VK_SUBOPTIMAL_KHR;
  if(!acquired_suboptimal)
   Check(r, "vkAcquireNextImageKHR");

  const auto& target = targets[index];
  Record(target, extent);
  Submit(target.rendered);
  current = (current + 1) % frame_count;
  VkPresentInfoKHR info = { VK_STRUCTURE_TYPE_PRESENT_INFO_KHR };
  info.waitSemaphoreCount = 1;
  info.pWaitSemaphores = &target.rendered;
  info.swapchainCount = 1;
  info.pSwapchains = &swapchain;
  info.pImageIndices = &index;
  r = vkQueuePresentKHR(present_queue, &info);
  if(r != VK_SUBOPTIMAL_KHR)
   Check(r, "vkQueuePresentKHR");
  // Some compositors keep returning SUBOPTIMAL for a usable window. Rebuild
  // on the transition, without waiting for the device to idle every frame.
  const bool now_suboptimal = acquired_suboptimal || r == VK_SUBOPTIMAL_KHR;
  dirty = now_suboptimal && !suboptimal;
  suboptimal = now_suboptimal;
  surface_losses = stale_frames = 0;
  return true;
 }
 catch(const VulkanError& e)
 {
  if(e.result != VK_ERROR_OUT_OF_DATE_KHR && e.result != VK_ERROR_SURFACE_LOST_KHR)
   throw;
  // Rebuild only the affected objects first. Escalate to a fresh Vulkan
  // device if the surface keeps failing at an unchanged window size.
  if(e.result == VK_ERROR_SURFACE_LOST_KHR)
  {
   if(++surface_losses > 2)
    throw;
   MDFN_printf(_("%s Recreating Vulkan surface.\n"), e.what());
  }
  else if(++stale_frames > 16)
   throw;
  dirty = true;
  surface_lost = e.result == VK_ERROR_SURFACE_LOST_KHR;
  return false;
 }
}

void VulkanBlitter::ReadPixels(MDFN_Surface* dest, const MDFN_Rect* rect)
{
 // Shift+F9 captures after filtering but before any OSD. Render the recorded
 // strips to a temporary attachment: no need for TRANSFER_SRC support on the
 // swapchain, and no extra render, copy or GPU wait during normal playback.
 if(!pass || rect->w <= 0 || rect->h <= 0 || rect->x < 0 || rect->y < 0 ||
    rect->x > width - rect->w || rect->y > height - rect->h || rect->w > dest->w || rect->h > dest->h ||
    !dest->pixels || rect->w > dest->pitchinpix ||
    (uint32)width > limits.maxImageDimension2D || (uint32)height > limits.maxImageDimension2D ||
    (uint32)width > limits.maxFramebufferWidth || (uint32)height > limits.maxFramebufferHeight ||
    (uint32)width > limits.maxViewportDimensions[0] || (uint32)height > limits.maxViewportDimensions[1])
  throw MDFN_Error(0, _("Invalid Vulkan snapshot size."));

 Target t;
 Buffer readback;
 VkDeviceMemory memory = VK_NULL_HANDLE;
 auto cleanup = [&]()
 {
  DestroyTarget(t);
  if(t.image) vkDestroyImage(device, t.image, nullptr);
  if(memory) vkFreeMemory(device, memory, nullptr);
  DestroyBuffer(readback);
 };
 try
 {
  VkImageCreateInfo ci = { VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO };
  ci.imageType = VK_IMAGE_TYPE_2D;
  ci.format = format;
  ci.extent = { (uint32)width, (uint32)height, 1 };
  ci.mipLevels = ci.arrayLayers = 1;
  ci.samples = VK_SAMPLE_COUNT_1_BIT;
  ci.tiling = VK_IMAGE_TILING_OPTIMAL;
  ci.usage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT;
  ci.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
  VK_CREATE(t.image, vkCreateImage, device, &ci, nullptr);
  VkMemoryRequirements req;
  vkGetImageMemoryRequirements(device, t.image, &req);
  Allocate(req, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT, 0, memory);
  VK_CHECK(vkBindImageMemory(device, t.image, memory, 0));
  const VkExtent2D size = { (uint32)width, (uint32)height };
  CreateTarget(t, size);
  CreateBuffer(readback, (VkDeviceSize)rect->w * rect->h * 4, VK_BUFFER_USAGE_TRANSFER_DST_BIT,
               VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT, VK_MEMORY_PROPERTY_HOST_CACHED_BIT);
  Record(t, size, rect, readback.buffer);
  Submit(VK_NULL_HANDLE);
  Wait(frames[current]);
  if(!(readback.flags & VK_MEMORY_PROPERTY_HOST_COHERENT_BIT))
  {
   VkMappedMemoryRange range = { VK_STRUCTURE_TYPE_MAPPED_MEMORY_RANGE };
   range.memory = readback.memory;
   range.size = VK_WHOLE_SIZE;
   VK_CHECK(vkInvalidateMappedMemoryRanges(device, 1, &range));
  }

  const bool bgra = format == VK_FORMAT_B8G8R8A8_UNORM || format == VK_FORMAT_B8G8R8A8_SRGB;
  const uint8* data = static_cast<const uint8*>(readback.mapping);
  for(int y = 0; y < rect->h; y++)
  {
   uint32* line = dest->pixels + y * dest->pitchinpix;
   for(int x = 0; x < rect->w; x++, data += 4)
    line[x] = dest->MakeColor(data[bgra ? 2 : 0], data[1], data[bgra ? 0 : 2], 255);
  }
 }
 catch(...)
 {
  // A failed fence wait must not release resources still used by the GPU.
  if(frames[current].submitted)
   vkDeviceWaitIdle(device);
  cleanup();
  throw;
 }
 cleanup();
}

VulkanBlitter::~VulkanBlitter()
{
 if(device && vkDestroyDevice)
 {
  if(vkDeviceWaitIdle) vkDeviceWaitIdle(device);
#ifdef MDFN_LIBRASHADER
  if(slang) libra_vk_filter_chain_free(&slang);
#endif
  DestroySwapchain();
  DestroyPipelines();
  if(commands) vkDestroyCommandPool(device, commands, nullptr);
  if(descriptors) vkDestroyDescriptorPool(device, descriptors, nullptr);
  if(pipeline_layout) vkDestroyPipelineLayout(device, pipeline_layout, nullptr);
  if(set_layout) vkDestroyDescriptorSetLayout(device, set_layout, nullptr);
  for(auto& f : frames)
  {
   DestroyBuffer(f.upload);
   DestroyBuffer(f.local);
   if(f.acquired) vkDestroySemaphore(device, f.acquired, nullptr);
   if(f.fence) vkDestroyFence(device, f.fence, nullptr);
  }
  vkDestroyDevice(device, nullptr);
 }
 if(surface) vkDestroySurfaceKHR(instance, surface, nullptr);
 if(instance && vkDestroyInstance) vkDestroyInstance(instance, nullptr);
}
}

std::unique_ptr<VideoBlitter> CreateVulkanBlitter(SDL_Window* window, int width, int height,
 const VulkanConfig& config, MDFN_PixelFormat* game_pf, MDFN_PixelFormat* osd_pf)
{
 std::unique_ptr<VulkanBlitter> ret(new VulkanBlitter(width, height, config));
 ret->Init(window, config.device_index);
 *osd_pf = *game_pf = MDFN_PixelFormat::ARGB32_8888;
 if(config.preferred_format & EVFSUPPORT_RGB565)
  *game_pf = MDFN_PixelFormat::RGB16_565;
 else if(config.preferred_format & EVFSUPPORT_RGB555)
  *game_pf = MDFN_PixelFormat::IRGB16_1555;
 MDFN_printf(_("Vulkan source format: %s\n"), game_pf->opp == 4 ? "ARGB8888" : game_pf->Gprec == 6 ? "RGB565" : "RGB555");
 return std::unique_ptr<VideoBlitter>(std::move(ret));
}
