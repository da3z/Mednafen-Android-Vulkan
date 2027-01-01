// Mednafen - Multi-system Emulator.  GPL-2.0-or-later.
#ifndef MDFN_DRIVERS_VULKAN_H
#define MDFN_DRIVERS_VULKAN_H

#include "blitter.h"

// Keep Vulkan headers private to the implementation. Distinguish failures of
// the GPU or window system from ordinary errors like a bad snapshot path.
struct VulkanError : MDFN_Error
{
 const int result;
 VulkanError(int r, const char* name);
 explicit VulkanError(const char* message, const char* detail = "") : MDFN_Error(0, "%s%s", message, detail), result(0) { }
 bool DeviceLost() const noexcept;
 bool CanRetry(bool recovering) const noexcept;
};

// Outlives the Vulkan objects it helps to replace. A successful creation
// alone is insufficient: the first submission may still lose the device.
class VulkanRecovery
{
 public:
 static constexpr unsigned max_attempts = 3;
 unsigned Attempts() const noexcept { return attempts; }
 unsigned RetryDelay(const VulkanError& error);
 bool Presented() noexcept;

 private:
 unsigned attempts = 0, good_frames = 0;
};

// Window dimensions and rotation can change without replacing the device.
struct VulkanConfig
{
 int device_index;
 bool vsync;
 int scanlines;
 ShaderType shader;
 ShaderParams shader_params;
 uint32 preferred_format;
 std::string slang_preset;

 bool operator==(const VulkanConfig& other) const noexcept;
};

std::unique_ptr<VideoBlitter> CreateVulkanBlitter(SDL_Window* window, int width, int height,
 const VulkanConfig& config, MDFN_PixelFormat* game_pf, MDFN_PixelFormat* osd_pf);

#endif
