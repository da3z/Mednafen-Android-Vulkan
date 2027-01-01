// Mednafen - Multi-system Emulator.  GPL-2.0-or-later.
// Opt-in GPU tests for the SDL Vulkan driver. No ROM or firmware required.

#include "main.h"
#include "vulkan.h"

#define VK_NO_PROTOTYPES
#include <vulkan/vulkan.h>

void Mednafen::MDFN_printf(const char* fmt, ...) noexcept
{
 va_list args;
 va_start(args, fmt);
 vprintf(fmt, args);
 va_end(args);
}

namespace
{
constexpr int width = 320, height = 240;
const MDFN_Rect viewport = { 0, 0, width, height };

void Require(bool value, const char* message)
{
 if(!value)
  throw MDFN_Error(0, "%s", message);
}

void CheckPixel(const MDFN_Surface& image, int x, int y, uint32 expected, int tolerance = 0)
{
 const uint32 pixel = image.pixels[y * image.pitchinpix + x] & 0xFFFFFF;
 for(unsigned shift = 0; shift < 24; shift += 8)
  if(abs((int)((pixel >> shift) & 255) - (int)((expected >> shift) & 255)) > tolerance)
   throw MDFN_Error(0, "At (%d,%d): expected #%06x, got #%06x.", x, y, expected, pixel);
}

struct Fixture
{
 SDL_Window* window;
 MDFN_PixelFormat game, osd;
 std::unique_ptr<VideoBlitter> driver;

 Fixture(SDL_Window* win, unsigned preferred, int lines = 0, ShaderType effect = SHADER_NONE) : window(win)
 {
  ShaderParams params = {};
  params.goat_tp = 1.0f;
  const VulkanConfig config = { -1, false, lines, effect, params, preferred };
  driver = CreateVulkanBlitter(win, width, height, config, &game, &osd);
  Require(osd == MDFN_PixelFormat::ARGB32_8888, "Unexpected OSD format");
 }

 bool Present()
 {
  const bool presented = driver->Present(window);
  SDL_PumpEvents();
  return presented;
 }
};

void TestRecovery(SDL_Window* window)
{
 const VulkanError lost(VK_ERROR_DEVICE_LOST, "vkQueueSubmit");
 const VulkanError absent(VK_ERROR_INCOMPATIBLE_DRIVER, "vkCreateInstance");
 Require(lost.DeviceLost() && lost.CanRetry(false), "Device loss must allow a fresh Vulkan device");
 Require(!absent.CanRetry(false) && absent.CanRetry(true), "Unexpected driver reset policy");
 Require(!VulkanError(VK_ERROR_FEATURE_NOT_PRESENT, "vkCreateDevice").CanRetry(true), "A missing feature is permanent");

 const VulkanConfig original = { -1, true, 0, SHADER_GOAT, {}, EVFSUPPORT_NONE };
 auto changed = original;
 Require(changed == original, "Identical renderer settings must allow reuse");
 changed.shader_params.goat_slen = true;
 Require(!(changed == original), "Changed mask settings must be applied");
 changed = original;
 changed.vsync = false;
 Require(!(changed == original), "Changed presentation settings must be applied");

 VulkanRecovery recovery;
 for(unsigned i = 0; i < VulkanRecovery::max_attempts; i++)
 {
  Require(recovery.RetryDelay(lost) > 0 && recovery.Attempts() == i + 1, "Retry budget was reset too soon");
  for(int j = 0; j < 59; j++)
   Require(recovery.Presented() == (j == 0), "Unexpected recovery status");
 }
 bool stopped = false;
 try { recovery.RetryDelay(lost); }
 catch(const MDFN_Error& e) { stopped = strstr(e.what(), "VK_ERROR_DEVICE_LOST") != nullptr; }
 Require(stopped, "Repeated failures should stop and report the original Vulkan result");

 // Replace all GPU resources while retaining the previous emulated frame
 // and SDL window. Also exercise the FIFO path, including two-image WSI.
 recovery = VulkanRecovery();
 const MDFN_Rect area = { 0, 0, 1, 1 };
 MDFN_Surface src(nullptr, 1, 1, 1, MDFN_PixelFormat::ARGB32_8888);
 MDFN_Surface out(nullptr, 1, 1, 1, MDFN_PixelFormat::ARGB32_8888);
 src.pixels[0] = 0x2468AC;
 for(unsigned i = 0; i < 2; i++)
 {
  if(i) recovery.RetryDelay(lost);
  ShaderParams params = {};
  MDFN_PixelFormat game, osd;
  const VulkanConfig config = { -1, true, 0, SHADER_NONE, params, EVFSUPPORT_NONE };
  auto driver = CreateVulkanBlitter(window, width, height, config, &game, &osd);
  unsigned presented = 0;
  for(unsigned j = 0; j < 90 && presented < 60; j++)
  {
   SDL_PumpEvents();
   driver->BeginFrame(false);
   driver->Blit(&src, &area, &viewport, &area, -1, VIDEOIP_OFF, MDFN_ROTATE0);
   if(!presented)
   {
    driver->ReadPixels(&out, &area);
    CheckPixel(out, 0, 0, 0x2468AC, 1);
   }
   if(driver->Present(window))
   {
    Require(recovery.Presented() == (i && !presented), "Unexpected first presentation status");
    presented++;
   }
  }
  Require(presented == 60 && !recovery.Attempts(), "Vulkan presentation did not stabilize");
 }
}

void TestFormats(SDL_Window* window, unsigned preferred, uint64 expected)
{
 Fixture f(window, preferred);
 Require(f.game == expected, "Unexpected game format");
 // A 3x3 crop at an odd offset with row padding. For 16-bit uploads,
 // adjacent rows share a word and the last word has an unused half.
 const uint32 pattern[] = { 0xFF0000, 0x00FF00, 0x0000FF, 0xFFFF00, 0xFFFFFF, 0x00FFFF, 0, 0xFF00FF, 0x7B8C94 };
 const MDFN_Rect crop = { 1, 1, 3, 3 }, dest = { 10, 11, 9, 9 };
 MDFN_Surface image(nullptr, 9, 9, 13, f.osd);
 for(int rotation = 0; rotation < 4; rotation++)
 {
  f.driver->BeginFrame(false);
  {
   MDFN_Surface src(nullptr, 5, 5, 7, f.game);
   for(int i = 0; i < 9; i++)
   {
    const uint32 c = pattern[i];
    const uint32 pixel = src.MakeColor(c >> 16, c >> 8, c, 0);
    const int offset = (1 + i / 3) * src.pitchinpix + 1 + i % 3;
    if(src.pixels16) src.pixels16[offset] = pixel;
    else src.pixels[offset] = pixel;
   }
   f.driver->Blit(&src, &crop, &dest, &crop, -1, VIDEOIP_OFF, rotation);
  } // Release the scaler's temporary surface before the GPU reads the frame.
  f.driver->ReadPixels(&image, &dest);
  for(int y = 0; y < image.h; y++)
   for(int x = 0; x < image.w; x++)
   {
    int u = x / 3, v = y / 3;
    for(int n = 0; n < rotation; n++)
    {
     std::swap(u, v);
     u = 2 - u;
    }
    CheckPixel(image, x, y, pattern[v * 3 + u], f.game.opp == 2 ? 4 : 0);
   }
  f.Present();
 }
}

void TestStripsAndOSD(SDL_Window* window)
{
 Fixture f(window, EVFSUPPORT_RGB565);
 MDFN_Surface image(nullptr, width, height, width, f.osd);
 MDFN_Surface src(nullptr, 769, 1, 769, f.game);
 const MDFN_Rect area = { 0, 0, 3, 1 }, at = { 11, 9, 3, 1 };
 MDFN_Surface overlay(nullptr, 3, 1, 3, f.osd);
 overlay.pixels[0] = 0x0000FF00;
 overlay.pixels[1] = 0x8000FF00;
 overlay.pixels[2] = 0xFF00FF00;
 for(int frame = 0; frame < 5; frame++)
 {
  f.driver->BeginFrame(false);
  // Force buffer growth part way through each frame slot's first upload.
  for(int y = 0; y < height; y++)
  {
   const MDFN_Rect in = { 0, 0, 769 - (y % 7), 1 }, out = { 0, y, width, 1 };
   src.Fill((y & 1) ? 255 : 0, 0, (y & 1) ? 0 : 255, 0);
   f.driver->Blit(&src, &in, &out, &in, -1, VIDEOIP_BILINEAR, MDFN_ROTATE0);
  }
  f.driver->ReadPixels(&image, &viewport);
  for(int y = 0; y < height; y++)
   for(int x = 0; x < width; x++)
    CheckPixel(image, x, y, (y & 1) ? 0xFF0000 : 0x0000FF);
  f.driver->BlitOSD(&overlay, &area, &at, true);
  f.driver->ReadPixels(&image, &viewport);
  CheckPixel(image, 11, 9, 0xFF0000);
  CheckPixel(image, 13, 9, 0x00FF00);
  const uint32 middle = image.pixels[9 * image.pitchinpix + 12] & 0xFFFFFF;
  // UNORM surfaces blend display values, sRGB attachments blend in linear light.
  CheckPixel(image, 12, 9, (middle >> 16) < 160 ? 0x7F8000 : 0xBBBC00, 1);
  f.driver->BlitOSD(&overlay, &area, &at, false);
  f.driver->ReadPixels(&image, &viewport);
  CheckPixel(image, 11, 9, 0x00FF00);
  f.Present();
 }

 // Exercise the existing device after switching to a different viewport.
 // A snapshot at the right edge of the larger viewport must be in bounds.
 const MDFN_Rect wider = { 0, 0, width + 64, height };
 const MDFN_Rect edge = { wider.w - 1, wider.h - 1, 1, 1 };
 src.Fill(0, 255, 0, 0);
 unsigned presented = 0;
 for(int i = 0; i < 8; i++)
 {
  const MDFN_Rect& output = i < 4 ? wider : viewport;
  if(i % 4 == 0)
  {
   SDL_SetWindowSize(window, output.w, output.h);
   f.driver->SetViewport(output.w, output.h);
  }
  f.driver->BeginFrame(true);
  f.driver->Blit(&src, &area, &output, &area, -1, VIDEOIP_OFF, MDFN_ROTATE0);
  if(i == 1)
  {
   f.driver->ReadPixels(&image, &edge);
   CheckPixel(image, 0, 0, 0x00FF00);
  }
  presented += f.Present();
 }
 Require(presented > 0, "No frame reached the resized window");
}

void TestFiltering(SDL_Window* window)
{
 Fixture f(window, EVFSUPPORT_NONE);
 const MDFN_Rect in = { 0, 0, 2, 2 }, out = { 0, 0, 4, 4 };
 MDFN_Surface src(nullptr, 2, 2, 2, f.game);
 MDFN_Surface image(nullptr, 4, 4, 4, f.osd);
 src.pixels[0] = 0;
 src.pixels[1] = 0xFF0000;
 src.pixels[2] = 0x00FF00;
 src.pixels[3] = 0xFFFF00;
 for(int ip : { VIDEOIP_OFF, VIDEOIP_LINEAR_X, VIDEOIP_LINEAR_Y, VIDEOIP_BILINEAR })
 {
  f.driver->BeginFrame(false);
  f.driver->Blit(&src, &in, &out, &in, -1, ip, MDFN_ROTATE0);
  f.driver->ReadPixels(&image, &out);
  const int r = ip == VIDEOIP_LINEAR_X || ip == VIDEOIP_BILINEAR ? 64 : 0;
  const int g = ip == VIDEOIP_LINEAR_Y || ip == VIDEOIP_BILINEAR ? 64 : 0;
  CheckPixel(image, 1, 1, (r << 16) | (g << 8), 1);
  CheckPixel(image, 3, 3, 0xFFFF00);
  f.Present();
 }

 const MDFN_Rect clipped = { -2, -2, 4, 4 };
 f.driver->BeginFrame(false);
 f.driver->Blit(&src, &in, &clipped, &in, -1, VIDEOIP_OFF, MDFN_ROTATE0);
 f.driver->ReadPixels(&image, &out);
 CheckPixel(image, 0, 0, 0xFFFF00);
 CheckPixel(image, 2, 2, 0);
 f.Present();

 // Single-axis videoip replicates whole lines from their leading edge.
 const MDFN_Rect fractional = { 0, 0, 3, 3 };
 for(int ip : { VIDEOIP_LINEAR_X, VIDEOIP_LINEAR_Y })
 {
  f.driver->BeginFrame(true);
  f.driver->Blit(&src, &in, &fractional, &in, -1, ip, MDFN_ROTATE0);
  f.driver->ReadPixels(&image, &out);
  CheckPixel(image, 1, 1, ip == VIDEOIP_LINEAR_X ? 0x800000 : 0x008000, 1);
  f.Present();
 }
}

void TestFields(SDL_Window* window, ShaderType effect)
{
 Fixture f(window, EVFSUPPORT_NONE, effect == SHADER_GOAT ? 0 : -100, effect);
 MDFN_Surface src(nullptr, 1, 4, 1, f.game);
 const MDFN_Rect in = { 0, 0, 1, 4 }, out = { 0, 0, 4, 8 };
 MDFN_Surface image(nullptr, 4, 8, 4, f.osd);
 src.pixels[0] = src.pixels[2] = 0xFF0000;
 src.pixels[1] = src.pixels[3] = 0x0000FF;
 for(int field = 0; field < 2; field++)
 {
  f.driver->BeginFrame(true);
  f.driver->Blit(&src, &in, &out, &in, field, VIDEOIP_OFF, MDFN_ROTATE0);
  f.driver->ReadPixels(&image, &out);
  for(int y = 0; y < image.h; y++)
  {
   const bool hidden = effect != SHADER_GOAT && (y / 2) % 2 != field;
   CheckPixel(image, 1, y, hidden ? 0 : field ? 0x0000FF : 0xFF0000);
  }
  f.Present();
 }
}

void TestEdges(SDL_Window* window, ShaderType effect)
{
 Fixture f(window, EVFSUPPORT_NONE, 0, effect);
 const MDFN_Rect in = { 0, 0, 5, 5 }, out = { 0, 0, 20, 20 };
 MDFN_Surface src(nullptr, 5, 5, 5, f.game);
 MDFN_Surface image(nullptr, 20, 20, 20, f.osd);
 for(int y = 0; y < 5; y++)
  for(int x = 0; x < 5; x++)
   src.pixels[y * 5 + x] = x + y < 4 ? 0xFFFFFF : 0;
 f.driver->BeginFrame(true);
 f.driver->Blit(&src, &in, &out, &in, -1, VIDEOIP_OFF, MDFN_ROTATE0);
 f.driver->ReadPixels(&image, &out);
 CheckPixel(image, 0, 0, 0xFFFFFF);
 CheckPixel(image, 18, 18, 0);
 if(effect == SHADER_SCALE2X)
  CheckPixel(image, 8, 8, 0xFFFFFF);
 else
 {
  bool mixed = false;
  for(int i = 0; i < 400; i++)
   mixed |= (image.pixels[i] & 255) > 0 && (image.pixels[i] & 255) < 255;
  Require(mixed, "SABR did not smooth the diagonal");
 }
 f.Present();
}
}

int main(int, char**)
{
 if(SDL_Init(SDL_INIT_VIDEO) < 0)
 {
  fprintf(stderr, "SDL_Init: %s\n", SDL_GetError());
  return 1;
 }
 int status = 0;
 try
 {
  std::unique_ptr<SDL_Window, decltype(&SDL_DestroyWindow)> window(
   SDL_CreateWindow("Mednafen Vulkan tests", SDL_WINDOWPOS_UNDEFINED, SDL_WINDOWPOS_UNDEFINED,
    width, height, SDL_WINDOW_VULKAN), SDL_DestroyWindow);
  if(!window) throw MDFN_Error(0, "SDL_CreateWindow: %s", SDL_GetError());
  TestFormats(window.get(), EVFSUPPORT_NONE, MDFN_PixelFormat::ARGB32_8888);
  TestFormats(window.get(), EVFSUPPORT_RGB565, MDFN_PixelFormat::RGB16_565);
  TestFormats(window.get(), EVFSUPPORT_RGB555, MDFN_PixelFormat::IRGB16_1555);
  TestStripsAndOSD(window.get());
  TestFiltering(window.get());
  TestFields(window.get(), SHADER_NONE);
  TestFields(window.get(), SHADER_GOAT);
  TestEdges(window.get(), SHADER_SCALE2X);
  TestEdges(window.get(), SHADER_SABR);
  TestRecovery(window.get());
  puts("Vulkan blitter tests passed.");
 }
 catch(const std::exception& e)
 {
  fprintf(stderr, "Vulkan test failed: %s\n", e.what());
  status = 1;
 }
 SDL_Quit();
 return status;
}
