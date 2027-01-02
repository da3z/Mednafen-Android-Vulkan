// Native Mednafen Nintendo 64 module. GPL-2.0-or-later.
#include <mednafen/mednafen.h>
#include <mednafen/general.h>
#include <mednafen/state.h>
#include <mednafen/hash/md5.h>
#include <mednafen/resampler/resampler.h>
#include <mednafen/FileStream.h>
#include <mednafen/MemoryStream.h>
#include "netplay.h"
#include "libretro.h"
#include <map>
#include <cstdarg>
#include <cmath>
#ifdef __ANDROID__
#include <sched.h>
#include <algorithm>
#endif

using namespace Mednafen;
extern "C" void mednafen_n64_audio_state(void*, int);

// Vulkan state is private to N64 and independent of the video driver.
#include "vulkan-bridge.inc"
namespace MDFN_IEN_N64
{
static constexpr unsigned FBWidth = 640, FBHeight = 625;
static uint32 picture[FBWidth * FBHeight];
static unsigned width = 320, height = 240;
static uint8* ports[4] = {};
static std::vector<uint8> state_buffer;
static std::vector<uint8> initial_state;
static std::vector<uint8> nvram_scratch;
// Never serialize these: each participant owns its private offline game.
static std::unique_ptr<MemoryStream> local_session_state;
static std::vector<uint8> local_session_ram, persisted_ram;
static bool session_restore_failed;
static uint8 audio_state[16 + 8192 * 4], initial_audio_state[sizeof(audio_state)];
static std::map<std::string, std::string> options;
static std::string system_dir, save_dir;
static bool initialized, loaded, callback_error;
static double input_rate = 33600, frame_rate = 60;
static double initial_input_rate, initial_frame_rate;
static SpeexResamplerState* resampler;
static unsigned resample_in, resample_out;
static int16 audio[16384 * 2];
static unsigned audio_frames;
static uint64 cycles_remainder;
static constexpr uint64 Clock = 93750000;

#ifdef __ANDROID__
// Local scheduling policy only: never enter the option hash or saved state.
static cpu_set_t android_cpus;
static unsigned android_lanes;
static void SelectAndroidCPUs()
{
 android_lanes = 0;
 CPU_ZERO(&android_cpus);
 cpu_set_t allowed;
 if(sched_getaffinity(0, sizeof(allowed), &allowed)) return;
 struct CPU { unsigned id, capacity, frequency; };
 std::vector<CPU> cpus;
 unsigned best = 0;
 for(unsigned i = 0; i < CPU_SETSIZE; i++)
  if(CPU_ISSET(i, &allowed))
  {
   auto read = [i](const char* leaf) {
    char path[160]; unsigned value = 0;
    snprintf(path, sizeof(path), "/sys/devices/system/cpu/cpu%u/%s", i, leaf);
    if(FILE* f = fopen(path, "r")) { if(fscanf(f, "%u", &value) != 1) value = 0; fclose(f); }
    return value;
   };
   CPU c = {i, read("cpu_capacity"), read("cpufreq/cpuinfo_max_freq")};
   best = std::max(best, c.capacity);
   cpus.push_back(c);
  }
 std::sort(cpus.begin(), cpus.end(), [](const CPU& a, const CPU& b) {
  if(a.capacity != b.capacity) return a.capacity > b.capacity;
  if(a.frequency != b.frequency) return a.frequency > b.frequency;
  return a.id < b.id;
 });
 // Keep all available performance cores, including a faster prime core;
 // avoid little cores when the OS exposes a capacity gap.
 for(const auto& c : cpus)
 {
  if(best && c.capacity * 4 < best * 3) continue;
  CPU_SET(c.id, &android_cpus); android_lanes++;
 }
 MDFN_printf("N64 Android CPU policy: %u performance cores; CPU IDs:", android_lanes);
 for(unsigned i = 0; i < CPU_SETSIZE; i++) if(CPU_ISSET(i, &android_cpus)) MDFN_printf(" %u", i);
 MDFN_printf("\n");
}
// Restore the caller's affinity even on errors and when switching systems.
// Workers created inside a core call inherit the restricted mask.
struct AndroidCPUScope
{
 cpu_set_t previous;
 bool changed = false;
 AndroidCPUScope()
 {
  if(android_lanes && !sched_getaffinity(0, sizeof(previous), &previous)
     && !CPU_EQUAL(&previous, &android_cpus))
   changed = !sched_setaffinity(0, sizeof(android_cpus), &android_cpus);
 }
 ~AndroidCPUScope() { if(changed) sched_setaffinity(0, sizeof(previous), &previous); }
};
#endif

static const MDFNSetting_EnumList CPUList[] = {
 {"pure_interpreter", 0, "Pure interpreter"},
 {"cached_interpreter", 1, "Cached interpreter (default)"}, {nullptr}
};
static const MDFNSetting_EnumList RDPList[] = {{"parallel", 1, "ParaLLEl-RDP Vulkan, native 1x"}, {"angrylion", 0, "Angrylion RDP, full software accuracy"}, {nullptr}};
static const MDFNSetting_EnumList RSPList[] = {{"parallel", 1, "ParaLLEl low-level RSP"}, {"cxd4", 0, "Cxd4 low-level RSP interpreter"}, {nullptr}};
static const MDFNSetting_EnumList VIList[] = {
 {"Filtered", 0, "Full hardware VI filters"}, {"Unfiltered", 1, "Unfiltered"}, {nullptr}
};
static const MDFNSetting_EnumList ThreadList[] = {
 {"auto", -1, "Automatic physical core count (up to eight workers)"},
 {"off", 0, "Synchronous"}, {"1", 1, "One worker"}, {"2", 2, "Two workers"},
 {"4", 4, "Four workers"}, {"8", 8, "Eight workers"}, {nullptr}
};
static const MDFNSetting_EnumList PakList[] = {
 {"memory", 0, "Controller Pak"}, {"none", 1, "No Pak"}, {nullptr}
};
static constexpr unsigned EF = MDFNSF_EMU_STATE | MDFNSF_UNTRUSTED_SAFE | MDFNSF_REQUIRES_RELOAD;
static const MDFNSetting Settings[] = {
 {"n64.cpu", EF, "Nintendo 64 CPU implementation.", nullptr, MDFNST_ENUM, "cached_interpreter", nullptr, nullptr, nullptr, nullptr, CPUList},
 {"n64.rdp", EF, "Nintendo 64 Reality Display Processor.", nullptr, MDFNST_ENUM, "parallel", nullptr, nullptr, nullptr, nullptr, RDPList},
 {"n64.rsp", EF, "Nintendo 64 Reality Signal Processor.", nullptr, MDFNST_ENUM, "parallel", nullptr, nullptr, nullptr, nullptr, RSPList},
 {"n64.vi", EF | MDFNSF_CAT_VIDEO, "Nintendo 64 VI filter emulation.", nullptr, MDFNST_ENUM, "Filtered", nullptr, nullptr, nullptr, nullptr, VIList},
 {"n64.dithering", EF | MDFNSF_CAT_VIDEO, "Emulate hardware dithering.", nullptr, MDFNST_BOOL, "1"},
 {"n64.rdp.threads", EF, "Angrylion worker threads.", "Auto selects available physical cores, capped at eight; the actual count is local to each device.", MDFNST_ENUM, "auto", nullptr, nullptr, nullptr, nullptr, ThreadList},
 {"n64.expansionpak", EF, "Enable 8 MiB Expansion Pak RAM.", nullptr, MDFNST_BOOL, "1"},
 {"n64.pak1", EF, "Controller Pak in N64 port 1.", nullptr, MDFNST_ENUM, "memory", nullptr, nullptr, nullptr, nullptr, PakList},
 {"n64.pak2", EF, "Controller Pak in N64 port 2.", nullptr, MDFNST_ENUM, "memory", nullptr, nullptr, nullptr, nullptr, PakList},
 {"n64.pak3", EF, "Controller Pak in N64 port 3.", nullptr, MDFNST_ENUM, "memory", nullptr, nullptr, nullptr, nullptr, PakList},
 {"n64.pak4", EF, "Controller Pak in N64 port 4.", nullptr, MDFNST_ENUM, "memory", nullptr, nullptr, nullptr, nullptr, PakList},
 {nullptr}
};

static void Configure()
{
 options.clear();
 const char* keys[][2] = {
  {"cpucore", "n64.cpu"}, {"gfxplugin", "n64.rdp"}, {"rspplugin", "n64.rsp"},
  {"angrylion-vioverlay", "n64.vi"}, {"angrylion-multithread", "n64.rdp.threads"},
  {"pak1", "n64.pak1"}, {"pak2", "n64.pak2"}, {"pak3", "n64.pak3"}, {"pak4", "n64.pak4"}
 };
 for(const auto& k : keys)
  options[std::string("parallel-n64-") + k[0]] = MDFN_GetSettingS(k[1]);
 // Keep the same option/room identity across hosts with different CPU counts.
 // ParaLLEl resolves this token locally and caps its worker pool at eight.
 if(options["parallel-n64-angrylion-multithread"] == "auto")
  options["parallel-n64-angrylion-multithread"] = "all threads";
 options["parallel-n64-dithering"] = MDFN_GetSettingB("n64.dithering") ? "enabled" : "disabled";
 options["parallel-n64-disable_expmem"] = MDFN_GetSettingB("n64.expansionpak") ? "enabled" : "disabled";
 options["parallel-n64-alt-map"] = "enabled";
 options["parallel-n64-astick-deadzone"] = "5";
 options["parallel-n64-astick-sensitivity"] = "100";
 options["parallel-n64-angrylion-deinterlace"] = "weave";
 options["parallel-n64-angrylion-overscan"] = "disabled";
 // Native-resolution hardware behavior; no enhancement or timing shortcuts.
 options["parallel-n64-upscaling"] = "1x";
 options["parallel-n64-parallel-rdp-downscaling"] = "disable";
 for(const char* key : {"vi-aa", "vi-bilinear", "gamma-dither", "dither-filter", "divot-filter",
                        "native-texture-lod", "native-tex-rect", "synchronous"})
  options[std::string("parallel-n64-parallel-rdp-") + key] = "enabled";
 options["parallel-n64-parallel-rdp-super-sampled-read-back"] = "disabled";
 options["parallel-n64-parallel-rdp-super-sampled-read-back-dither"] = "enabled";
 options["parallel-n64-parallel-rdp-overscan"] = "0";
 options["parallel-n64-send_allist_to_hle_rsp"] = "disabled";
 options["parallel-n64-enhanced-hle-audio"] = "disabled";

}

static bool StartTime(retro_calendar_time* t)
{
 // A reproducible RTC epoch; the core advances and serializes emulated time.
 t->sec = 946684800; t->nsec = 0; t->utc_offset = 0;
 return true;
}
static bool CurrentTime(retro_calendar_time*) { return false; }
static void Log(enum retro_log_level level, const char* fmt, ...)
{
 if(level < RETRO_LOG_WARN) return;
 char text[2048];
 va_list ap; va_start(ap, fmt); vsnprintf(text, sizeof(text), fmt, ap); va_end(ap);
 MDFN_printf("N64: %s", text);
}
static void SetAV(const retro_system_av_info& av)
{
 if(av.timing.sample_rate >= 1000 && av.timing.sample_rate <= 384000)
  input_rate = av.timing.sample_rate;
 if(av.timing.fps >= 20 && av.timing.fps <= 120)
  frame_rate = av.timing.fps;
}
static bool Environment(unsigned cmd, void* data)
{
 switch(cmd)
 {
  case RETRO_ENVIRONMENT_GET_CORE_OPTIONS_VERSION: *(unsigned*)data = 2; return true;
  case RETRO_ENVIRONMENT_SET_CORE_OPTIONS_V2:
  {
   const auto* defs = ((retro_core_options_v2*)data)->definitions;
   for(; defs && defs->key; defs++)
    if(!options.count(defs->key) && defs->default_value)
     options.emplace(defs->key, defs->default_value);
   return true;
  }
  case RETRO_ENVIRONMENT_GET_VARIABLE:
  {
   auto* var = (retro_variable*)data;
   // Enhancement patches change guest code, and are disabled in this profile.
   if(!strncmp(var->key, "parallel-n64-patch-", 19))
   { var->value = "disabled"; return true; }
   const auto it = options.find(var->key);
   var->value = it == options.end() ? nullptr : it->second.c_str();
   return var->value != nullptr;
  }
  case RETRO_ENVIRONMENT_GET_VARIABLE_UPDATE: *(bool*)data = false; return true;
  case RETRO_ENVIRONMENT_GET_SYSTEM_DIRECTORY: *(const char**)data = system_dir.c_str(); return true;
  case RETRO_ENVIRONMENT_GET_SAVE_DIRECTORY: *(const char**)data = save_dir.c_str(); return true;
  case RETRO_ENVIRONMENT_GET_LOG_INTERFACE: ((retro_log_callback*)data)->log = Log; return true;
  case RETRO_ENVIRONMENT_SET_PIXEL_FORMAT: return *(retro_pixel_format*)data == RETRO_PIXEL_FORMAT_XRGB8888;
  case RETRO_ENVIRONMENT_GET_CAN_DUPE: *(bool*)data = true; return true;
  case RETRO_ENVIRONMENT_GET_INPUT_BITMASKS: return true;
  case RETRO_ENVIRONMENT_GET_LANGUAGE: *(unsigned*)data = RETRO_LANGUAGE_ENGLISH; return true;
  case RETRO_ENVIRONMENT_GET_AUDIO_VIDEO_ENABLE: *(int*)data = 3; return true;
  case RETRO_ENVIRONMENT_GET_FASTFORWARDING: *(bool*)data = false; return true;
  case RETRO_ENVIRONMENT_GET_INPUT_MAX_USERS: *(unsigned*)data = 4; return true;
  case RETRO_ENVIRONMENT_GET_CALENDAR_TIME_INTERFACE:
  {
   auto* cal = (retro_calendar_time_interface*)data;
   cal->interface_version = 1; cal->get_start_time = StartTime;
   cal->get_current_time = CurrentTime; cal->get_zone = nullptr;
   return true;
  }
  case RETRO_ENVIRONMENT_SET_SYSTEM_AV_INFO: SetAV(*(retro_system_av_info*)data); return true;
  case RETRO_ENVIRONMENT_SET_GEOMETRY:
   return ((retro_game_geometry*)data)->max_width <= FBWidth && ((retro_game_geometry*)data)->max_height <= FBHeight;
  case RETRO_ENVIRONMENT_SET_INPUT_DESCRIPTORS:
  case RETRO_ENVIRONMENT_SET_CONTROLLER_INFO:
  case RETRO_ENVIRONMENT_SET_SUPPORT_NO_GAME:
  case RETRO_ENVIRONMENT_SET_SERIALIZATION_QUIRKS:
  case RETRO_ENVIRONMENT_SET_CORE_OPTIONS_DISPLAY:
  case RETRO_ENVIRONMENT_SET_CORE_OPTIONS_UPDATE_DISPLAY_CALLBACK:
  case RETRO_ENVIRONMENT_SET_PERFORMANCE_LEVEL: return true;
  default: return N64Vulkan::Environment(cmd, data);
 }
}

static void Video(const void* data, unsigned w, unsigned h, size_t pitch)
{
 if(!data) return;
 if(data == RETRO_HW_FRAME_BUFFER_VALID)
 {
  bool bgra = false;
  const uint8* pixels = N64Vulkan::Read(w, h, bgra);
  if(!pixels) return;
  // ParaLLEl emits a 1x1 black placeholder while the VI is blank.
  // Preserve console geometry so post-processing gets a valid video frame.
  if(w == 1 && h == 1) { memset(picture, 0, sizeof(picture)); return; }
  width = w; height = h;
  for(unsigned y = 0; y < h; y++)
   for(unsigned x = 0; x < w; x++)
   {
    const auto* p = pixels + (y * w + x) * 4;
    picture[y * FBWidth + x] = bgra ? ((uint32)p[2] << 16 | (uint32)p[1] << 8 | p[0])
                                           : ((uint32)p[0] << 16 | (uint32)p[1] << 8 | p[2]);
   }
  return;
 }
 if(!w || !h || w > FBWidth || h > FBHeight || pitch < w * 4)
 { callback_error = true; return; }
 width = w; height = h;
 for(unsigned y = 0; y < h; y++)
  memcpy(picture + y * FBWidth, (const uint8*)data + y * pitch, w * 4);
}
static size_t Audio(const int16_t* data, size_t frames)
{
 if(frames > 16384 - audio_frames) { callback_error = true; return frames; }
 memcpy(audio + audio_frames * 2, data, frames * 4);
 audio_frames += frames;
 return frames;
}
static void AudioSample(int16_t l, int16_t r) { int16_t s[] = {l, r}; Audio(s, 1); }
static void Poll() {}
static int16_t Input(unsigned port, unsigned device, unsigned index, unsigned id)
{
 if(port >= 4 || !ports[port]) return 0;
 const uint8* p = ports[port];
 if(device == RETRO_DEVICE_ANALOG && index == RETRO_DEVICE_INDEX_ANALOG_LEFT && id < 2)
  return (int32)MDFN_de16lsb(p + 2 + id * 2) - 32768;
 if(device != RETRO_DEVICE_JOYPAD) return 0;
 // A, B, Z, Start, D-pad, L/R, C-buttons in the module's packed input.
 static const unsigned map[] = {RETRO_DEVICE_ID_JOYPAD_B, RETRO_DEVICE_ID_JOYPAD_Y,
  RETRO_DEVICE_ID_JOYPAD_L2, RETRO_DEVICE_ID_JOYPAD_START,
  RETRO_DEVICE_ID_JOYPAD_UP, RETRO_DEVICE_ID_JOYPAD_DOWN, RETRO_DEVICE_ID_JOYPAD_LEFT, RETRO_DEVICE_ID_JOYPAD_RIGHT,
  RETRO_DEVICE_ID_JOYPAD_SELECT, RETRO_DEVICE_ID_JOYPAD_R2,
  RETRO_DEVICE_ID_JOYPAD_X, RETRO_DEVICE_ID_JOYPAD_A, RETRO_DEVICE_ID_JOYPAD_L, RETRO_DEVICE_ID_JOYPAD_R};
 uint16 bits = 0;
 for(unsigned i = 0; i < 14; i++)
  if(p[i >> 3] & (1 << (i & 7))) bits |= 1U << map[i];
 return id == RETRO_DEVICE_ID_JOYPAD_MASK ? (int16)bits : id < 16 ? ((bits >> id) & 1) : 0;
}
static void SetInput(unsigned port, const char*, uint8* data) { if(port < 4) ports[port] = data; }
static void DestroyResampler()
{
 if(resampler) speex_resampler_destroy(resampler);
 resampler = nullptr; resample_in = resample_out = 0;
}
static void Emulate(EmulateSpecStruct* espec)
{
#ifdef __ANDROID__
 AndroidCPUScope cpu_scope;
#endif
 audio_frames = 0; callback_error = false;
 retro_run();
 if(callback_error) throw MDFN_Error(0, "N64 audio/video exceeded the native module buffer limits.");
 espec->DisplayRect = {0, 0, (int32)width, (int32)height};
 espec->LineWidths[0] = ~0;
 if(!espec->skip)
  for(unsigned y = 0; y < height; y++)
   for(unsigned x = 0; x < width; x++)
   {
    const uint32 c = picture[y * FBWidth + x];
    espec->surface->pix<uint32>()[y * espec->surface->pitchinpix + x] = espec->surface->MakeColor(c >> 16 & 255, c >> 8 & 255, c & 255);
   }
 // Fixed-point accumulation avoids truncating each VI's nominal cycle count.
 const uint64 increment = (uint64)(Clock * 4294967296.0 / frame_rate + 0.5);
 cycles_remainder += increment;
 espec->MasterCycles = cycles_remainder >> 32;
 cycles_remainder &= 0xFFFFFFFF;
 espec->SoundBufSize = 0;
 if(espec->SoundRate > 0 && espec->SoundBuf)
 {
  const unsigned in = (unsigned)(input_rate + 0.5), out = (unsigned)(espec->SoundRate + 0.5);
  if(!resampler || in != resample_in || out != resample_out)
  {
   DestroyResampler();
   int err;
   resampler = speex_resampler_init(2, in, out, SPEEX_RESAMPLER_QUALITY_MAX, &err);
   if(!resampler || err) throw MDFN_Error(0, "Unable to initialize N64 audio resampler.");
   resample_in = in; resample_out = out;
  }
  spx_uint32_t in_count = audio_frames, out_count = espec->SoundBufMaxSize;
  int err = speex_resampler_process_interleaved_int(resampler, audio, &in_count, espec->SoundBuf, &out_count);
  if(err || in_count != audio_frames) throw MDFN_Error(0, "N64 audio resampling failed.");
  espec->SoundBufSize = out_count;
 }
}

static void StateAction(StateMem* sm, const unsigned load, const bool data_only)
{
#ifdef __ANDROID__
 AndroidCPUScope cpu_scope;
#endif
 if(!load && !retro_serialize(state_buffer.data(), state_buffer.size()))
  throw MDFN_Error(0, "Unable to serialize N64 state.");
 if(!load) mednafen_n64_audio_state(audio_state, 0);
 uint32 abi = 2;
 SFORMAT regs[] = {
  SFVAR(abi), SFPTR8(state_buffer.data(), state_buffer.size()),
  SFPTR8N((uint8*)retro_get_memory_data(RETRO_MEMORY_SAVE_RAM), retro_get_memory_size(RETRO_MEMORY_SAVE_RAM), SFORMAT::FORM::NVMEM, "SAVE_RAM"),
  SFVAR(cycles_remainder), SFVAR(input_rate), SFVAR(frame_rate),
  SFPTR8(audio_state, sizeof(audio_state)),
  SFVAR(width), SFVAR(height), SFPTR32(picture, FBWidth * FBHeight),
  SFEND
 };
 MDFNSS_StateAction(sm, load, data_only, regs, "N64");
 if(load)
 {
  // The core renegotiates AV timing while rebuilding its audio backend.
  // That callback can describe an intermediate rate, not the saved frame.
  const double saved_input_rate = input_rate, saved_frame_rate = frame_rate;
  if(abi != 2 || !retro_unserialize(state_buffer.data(), state_buffer.size()))
   throw MDFN_Error(0, "Invalid or incompatible N64 state.");
  mednafen_n64_audio_state(audio_state, 1);
  input_rate = saved_input_rate; frame_rate = saved_frame_rate;
  cycles_remainder &= 0xFFFFFFFF;
  if(!std::isfinite(input_rate) || input_rate < 1000 || input_rate > 384000 ||
     !std::isfinite(frame_rate) || frame_rate < 20 || frame_rate > 120)
   throw MDFN_Error(0, "Invalid N64 state timing.");
  if(!width || width > FBWidth || !height || height > FBHeight)
   throw MDFN_Error(0, "Invalid N64 state video size.");
  audio_frames = 0;
  if(resampler) speex_resampler_reset_mem(resampler);
 }
}
static void CloseCore()
{
 if(loaded) retro_unload_game();
 N64Vulkan::Close();
 if(initialized) retro_deinit();
 loaded = initialized = false;
 DestroyResampler();
 state_buffer.clear(); initial_state.clear(); nvram_scratch.clear();
 local_session_state.reset(); local_session_ram.clear(); persisted_ram.clear();
 session_restore_failed = false;
 memset(ports, 0, sizeof(ports));
}
static void CloseGame()
{
 NetplayEnd();
 try
 {
  const auto* ram = (const uint8*)retro_get_memory_data(RETRO_MEMORY_SAVE_RAM);
  const size_t size = retro_get_memory_size(RETRO_MEMORY_SAVE_RAM);
  // A session followed directly by closing must not even open the local file
  // for writing. Offline saves made after a successful restore still persist.
  if(!session_restore_failed && (persisted_ram.size() != size ||
                                  memcmp(ram, persisted_ram.data(), size)))
  {
   FileStream f(MDFN_MakeFName(MDFNMKF_SAV, 0, "n64ram"), FileStream::MODE_WRITE);
   f.write(ram, size);
   f.close();
  }
 }
 catch(...) { CloseCore(); throw; }
 CloseCore();
}
void NetplayBegin()
{
 if(local_session_state) return;
 auto snapshot = std::unique_ptr<MemoryStream>(new MemoryStream());
 MDFNSS_SaveSM(snapshot.get(), false);
 const auto* ram = (const uint8*)retro_get_memory_data(RETRO_MEMORY_SAVE_RAM);
 std::vector<uint8> local(ram, ram + retro_get_memory_size(RETRO_MEMORY_SAVE_RAM));
 local_session_state = std::move(snapshot);
 local_session_ram = std::move(local);
 MDFN_printf("N64 netplay: local save protected; session memory is temporary.\n");
}
void NetplayEnd() noexcept
{
 if(!local_session_state) return;
 auto snapshot = std::move(local_session_state);
 try
 {
  snapshot->seek(0, SEEK_SET);
  MDFNSS_LoadSM(snapshot.get(), false);
  MDFN_printf("N64 netplay: restored local offline game and save RAM.\n");
 }
 catch(const std::exception& e)
 {
  // Fail closed: preserve the original disk file even if restoring the CPU
  // fails. The session can never authorize overwriting a participant's save.
  session_restore_failed = true;
  MDFN_Notify(MDFN_NOTICE_ERROR, "N64 local session restore failed; disk save protected: %s", e.what());
 }
 if(local_session_ram.size() == retro_get_memory_size(RETRO_MEMORY_SAVE_RAM))
  memcpy(retro_get_memory_data(RETRO_MEMORY_SAVE_RAM), local_session_ram.data(), local_session_ram.size());
}
static bool TestMagic(GameFile* gf)
{
 uint8 h[4];
 if(gf->stream->read(h, 4, false) != 4) return false;
 return !memcmp(h, "\x80\x37\x12\x40", 4) || !memcmp(h, "\x37\x80\x40\x12", 4) || !memcmp(h, "\x40\x12\x37\x80", 4);
}
static void Load(GameFile* gf)
{
#ifdef __ANDROID__
 SelectAndroidCPUs();
 AndroidCPUScope cpu_scope;
#endif
 try
 {
  const uint64 size = gf->stream->size();
  if(size < 4096 || size > 64 * 1024 * 1024 || size % 4)
   throw MDFN_Error(0, "Invalid N64 cartridge size.");
  std::vector<uint8> rom(size);
  gf->stream->read(rom.data(), rom.size());
  if(rom[0] == 0x37)
   for(size_t i = 0; i < rom.size(); i += 2) std::swap(rom[i], rom[i + 1]);
  else if(rom[0] == 0x40)
   for(size_t i = 0; i < rom.size(); i += 4) { std::swap(rom[i], rom[i + 3]); std::swap(rom[i + 1], rom[i + 2]); }
  if(memcmp(rom.data(), "\x80\x37\x12\x40", 4)) throw MDFN_Error(0, "Invalid N64 cartridge header.");
  Configure();
  md5_context md5; md5.starts(); md5.update(rom.data(), rom.size());
  // Scope room/state identity to this N64 ABI and emulation configuration.
  // No changes to any other system's MD5 or wire protocol.
  const char abi[] = "Mednafen-N64-8fde4dac-abi3";
  md5.update((const uint8*)abi, sizeof(abi));
  for(const auto& kv : options)
  {
   md5.update((const uint8*)kv.first.c_str(), kv.first.size() + 1);
   md5.update((const uint8*)kv.second.c_str(), kv.second.size() + 1);
  }
  md5.finish(MDFNGameInfo->MD5);
  // Preserve access to battery saves from the previous software profile.
  // State/room identity remains abi3; only absent battery files fall back.
  std::vector<std::string> legacy_saves;
  auto legacy_options = options;
  for(auto it = legacy_options.begin(); it != legacy_options.end(); )
   if(it->first.find("parallel-n64-parallel-rdp-") == 0 || it->first == "parallel-n64-upscaling" ||
      it->first == "parallel-n64-send_allist_to_hle_rsp" || it->first == "parallel-n64-enhanced-hle-audio")
    it = legacy_options.erase(it);
   else ++it;
  legacy_options["parallel-n64-cpucore"] = "pure_interpreter";
  legacy_options["parallel-n64-gfxplugin"] = "angrylion";
  legacy_options["parallel-n64-rspplugin"] = "cxd4";
  uint8 current_md5[16]; memcpy(current_md5, MDFNGameInfo->MD5, 16);
  for(const char* threads : {"auto", "all threads", "off"})
  {
   legacy_options["parallel-n64-angrylion-multithread"] = threads;
   md5.starts(); md5.update(rom.data(), rom.size());
   const char legacy_abi[] = "Mednafen-N64-8fde4dac-abi2";
   md5.update((const uint8*)legacy_abi, sizeof(legacy_abi));
   for(const auto& kv : legacy_options)
   {
    md5.update((const uint8*)kv.first.c_str(), kv.first.size() + 1);
    md5.update((const uint8*)kv.second.c_str(), kv.second.size() + 1);
   }
   md5.finish(MDFNGameInfo->MD5);
   legacy_saves.push_back(MDFN_MakeFName(MDFNMKF_SAV, 0, "n64ram"));
  }
  memcpy(MDFNGameInfo->MD5, current_md5, 16);
  system_dir = MDFN_GetSettingS("filesys.path_firmware");
  if(!NVFS.is_absolute_path(system_dir)) system_dir = MDFN_GetBaseDirectory() + MDFN_PSS + system_dir;
  save_dir = MDFN_GetBaseDirectory();
  memset(picture, 0, sizeof(picture)); width = 320; height = 240;
  cycles_remainder = 0; audio_frames = 0;
  retro_set_environment(Environment);
  retro_set_video_refresh(Video); retro_set_audio_sample(AudioSample); retro_set_audio_sample_batch(Audio);
  retro_set_input_poll(Poll); retro_set_input_state(Input);
  initialized = true; retro_init();
  retro_game_info game = {}; game.path = "cartridge.z64"; game.data = rom.data(); game.size = rom.size();
  if(!retro_load_game(&game)) throw MDFN_Error(0, "ParaLLEl-N64 could not load the cartridge.");
  loaded = true;
  if(MDFN_GetSettingS("n64.rdp") == "parallel") N64Vulkan::Init();
  for(unsigned p = 0; p < 4; p++) retro_set_controller_port_device(p, RETRO_DEVICE_JOYPAD);
  // The libretro core requires one initial VI before it can serialize.
  callback_error = false; retro_run(); audio_frames = 0;
  if(callback_error) throw MDFN_Error(0, "Invalid N64 initial frame.");
  retro_system_av_info av = {}; retro_get_system_av_info(&av); SetAV(av);
  initial_input_rate = input_rate; initial_frame_rate = frame_rate;
  MDFNGameInfo->fps = (uint32)(frame_rate * 65536 * 256);
  MDFNGameInfo->VideoSystem = retro_get_region() == RETRO_REGION_PAL ? VIDSYS_PAL : VIDSYS_NTSC;
  state_buffer.resize(retro_serialize_size());
  if(state_buffer.empty() || state_buffer.size() > 64 * 1024 * 1024 || !retro_serialize(state_buffer.data(), state_buffer.size()))
   throw MDFN_Error(0, "Unable to initialize N64 save states.");
  initial_state = state_buffer;
  mednafen_n64_audio_state(initial_audio_state, 0);
  nvram_scratch.resize(retro_get_memory_size(RETRO_MEMORY_SAVE_RAM));
  std::unique_ptr<Stream> f(NVFS.open(MDFN_MakeFName(MDFNMKF_SAV, 0, "n64ram"), FileStream::MODE_READ, false, false));
  if(!f)
   for(const auto& path : legacy_saves)
    if((f.reset(NVFS.open(path, FileStream::MODE_READ, false, false)), f))
    { MDFN_printf("N64: loaded legacy battery save; original file preserved.\n"); break; }
  if(f)
  {
   const size_t n = retro_get_memory_size(RETRO_MEMORY_SAVE_RAM);
   if(f->size() != n) throw MDFN_Error(0, "N64 save RAM file has an invalid size.");
   f->read(retro_get_memory_data(RETRO_MEMORY_SAVE_RAM), n);
  }
  const auto* disk_ram = (const uint8*)retro_get_memory_data(RETRO_MEMORY_SAVE_RAM);
  persisted_ram.assign(disk_ram, disk_ram + retro_get_memory_size(RETRO_MEMORY_SAVE_RAM));
  MDFN_printf("ParaLLEl N64 8fde4dac, %s / %s RSP / %s RDP; native 1x, VI filters, synchronous RDP\n",
              MDFN_GetSettingS("n64.cpu").c_str(), MDFN_GetSettingS("n64.rsp").c_str(), MDFN_GetSettingS("n64.rdp").c_str());
  MDFN_printf("N64 state: %u bytes; video %.6f Hz; native audio %.2f Hz\n", (unsigned)state_buffer.size(), frame_rate, input_rate);
 }
 catch(...) { CloseCore(); throw; }
}
static void DoSimpleCommand(int cmd)
{
#ifdef __ANDROID__
 AndroidCPUScope cpu_scope;
#endif
 if(cmd == MDFN_MSC_RESET) retro_reset();
 else if(cmd == MDFN_MSC_POWER)
 {
  // Power cycle restores the deterministic boot state while retaining NVRAM.
  memcpy(nvram_scratch.data(), retro_get_memory_data(RETRO_MEMORY_SAVE_RAM), nvram_scratch.size());
  if(!retro_unserialize(initial_state.data(), initial_state.size())) throw MDFN_Error(0, "N64 power cycle failed.");
  mednafen_n64_audio_state(initial_audio_state, 1);
  input_rate = initial_input_rate; frame_rate = initial_frame_rate;
  memcpy(retro_get_memory_data(RETRO_MEMORY_SAVE_RAM), nvram_scratch.data(), nvram_scratch.size());
  cycles_remainder = 0;
 }
 audio_frames = 0;
 memset(picture, 0, sizeof(picture));
 if(resampler) speex_resampler_reset_mem(resampler);
}
static const IDIISG Pad = {
 IDIIS_Button("a", "A", 0), IDIIS_Button("b", "B", 1), IDIIS_Button("z", "Z trigger", 2),
 IDIIS_Button("start", "Start", 3),
 IDIIS_Button("up", "D-pad Up", 4, "down"), IDIIS_Button("down", "D-pad Down", 5, "up"),
 IDIIS_Button("left", "D-pad Left", 6, "right"), IDIIS_Button("right", "D-pad Right", 7, "left"),
 IDIIS_Button("l", "L shoulder", 8), IDIIS_Button("r", "R shoulder", 9),
 IDIIS_Button("c_up", "C Up", 10), IDIIS_Button("c_down", "C Down", 11),
 IDIIS_Button("c_left", "C Left", 12), IDIIS_Button("c_right", "C Right", 13),
 IDIIS_Padding<2>(),
 IDIIS_Axis("stick_x", "Analog stick", "left", "Left", "right", "Right", 14),
 IDIIS_Axis("stick_y", "Analog stick", "up", "Up", "down", "Down", 16)
};
static const std::vector<InputDeviceInfoStruct> Devices = {
 {"gamepad", "Nintendo 64 Controller", "N64 controller with analog stick and independent C buttons.", Pad}
};
static const std::vector<InputPortInfoStruct> PortInfo = {
 {"port1", "N64 Port 1", Devices, "gamepad"}, {"port2", "N64 Port 2", Devices, "gamepad"},
 {"port3", "N64 Port 3", Devices, "gamepad"}, {"port4", "N64 Port 4", Devices, "gamepad"}
};
static const FileExtensionSpecStruct Extensions[] = {
 {".z64", 0, "Nintendo 64 ROM (big endian)"}, {".v64", 0, "Nintendo 64 ROM (byte swapped)"},
 {".n64", 0, "Nintendo 64 ROM (little endian)"}, {nullptr}
};
}
using namespace MDFN_IEN_N64;
MDFN_HIDE extern const MDFNGI EmulatedN64 = {
 "n64", "Nintendo 64 (ParaLLEl N64)", Extensions, MODPRIO_INTERNAL_HIGH,
 nullptr, PortInfo, nullptr, Load, TestMagic, nullptr, nullptr, CloseGame,
 nullptr, nullptr, nullptr, nullptr, nullptr, 0, CheatInfo_Empty,
 false, StateAction, Emulate, nullptr, SetInput, nullptr, DoSimpleCommand, nullptr, Settings,
 MDFN_MASTERCLOCK_FIXED(93750000), (uint32)(60.0 * 65536 * 256),
 0, false, 320, 240, nullptr, 320, 240, FBWidth, FBHeight, 2
};
