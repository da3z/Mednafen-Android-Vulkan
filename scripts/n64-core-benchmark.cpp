// Local diagnostic harness for the pinned ParaLLEl core. GPL-2.0-or-later.
// No SDL, frame pacing or audio device: measures core execution only.
#include "libretro.h"
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <string>
#include <vector>
#include <sched.h>

static std::map<std::string, std::string> options;
static unsigned frame;
static uint64_t video_hash = 14695981039346656037ULL;
static uint64_t audio_hash = 14695981039346656037ULL;
static void hash(uint64_t& h, const void* data, size_t size) {
 const auto* b = static_cast<const unsigned char*>(data);
 for(size_t i = 0; i < size; i++) h = (h ^ b[i]) * 1099511628211ULL;
}
static bool start_time(retro_calendar_time* t) {
 t->sec = 946684800; t->nsec = 0; t->utc_offset = 0; return true;
}
static bool current_time(retro_calendar_time*) { return false; }
static bool environment(unsigned cmd, void* data) {
 switch(cmd) {
 case RETRO_ENVIRONMENT_GET_CORE_OPTIONS_VERSION: *(unsigned*)data = 2; return true;
 case RETRO_ENVIRONMENT_SET_CORE_OPTIONS_V2:
  for(auto* d = ((retro_core_options_v2*)data)->definitions; d && d->key; d++)
   if(!options.count(d->key) && d->default_value) options[d->key] = d->default_value;
  return true;
 case RETRO_ENVIRONMENT_GET_VARIABLE: {
  auto* v = (retro_variable*)data;
  if(!strncmp(v->key, "parallel-n64-patch-", 19)) { v->value = "disabled"; return true; }
  auto i = options.find(v->key);
  v->value = i == options.end() ? nullptr : i->second.c_str(); return v->value != nullptr;
 }
 case RETRO_ENVIRONMENT_GET_VARIABLE_UPDATE: *(bool*)data = false; return true;
 case RETRO_ENVIRONMENT_GET_SYSTEM_DIRECTORY:
 case RETRO_ENVIRONMENT_GET_SAVE_DIRECTORY: *(const char**)data = "/data/local/tmp"; return true;
 case RETRO_ENVIRONMENT_SET_PIXEL_FORMAT: return *(retro_pixel_format*)data == RETRO_PIXEL_FORMAT_XRGB8888;
 case RETRO_ENVIRONMENT_GET_CAN_DUPE: *(bool*)data = true; return true;
 case RETRO_ENVIRONMENT_GET_INPUT_BITMASKS: return true;
 case RETRO_ENVIRONMENT_GET_LANGUAGE: *(unsigned*)data = RETRO_LANGUAGE_ENGLISH; return true;
 case RETRO_ENVIRONMENT_GET_AUDIO_VIDEO_ENABLE: *(int*)data = 3; return true;
 case RETRO_ENVIRONMENT_GET_FASTFORWARDING: *(bool*)data = false; return true;
 case RETRO_ENVIRONMENT_GET_INPUT_MAX_USERS: *(unsigned*)data = 4; return true;
 case RETRO_ENVIRONMENT_GET_CALENDAR_TIME_INTERFACE: {
  auto* c = (retro_calendar_time_interface*)data;
  c->interface_version = 1; c->get_start_time = start_time;
  c->get_current_time = current_time; c->get_zone = nullptr; return true;
 }
 case RETRO_ENVIRONMENT_SET_SYSTEM_AV_INFO:
 case RETRO_ENVIRONMENT_SET_GEOMETRY:
 case RETRO_ENVIRONMENT_SET_INPUT_DESCRIPTORS:
 case RETRO_ENVIRONMENT_SET_CONTROLLER_INFO:
 case RETRO_ENVIRONMENT_SET_SUPPORT_NO_GAME:
 case RETRO_ENVIRONMENT_SET_SERIALIZATION_QUIRKS:
 case RETRO_ENVIRONMENT_SET_CORE_OPTIONS_DISPLAY:
 case RETRO_ENVIRONMENT_SET_CORE_OPTIONS_UPDATE_DISPLAY_CALLBACK:
 case RETRO_ENVIRONMENT_SET_PERFORMANCE_LEVEL: return true;
 default: return false;
 }
}
static void video(const void* data, unsigned w, unsigned h, size_t pitch) {
 if(data && data != RETRO_HW_FRAME_BUFFER_VALID)
  for(unsigned y = 0; y < h; y++) hash(video_hash, (const char*)data + y * pitch, w * 4);
}
static size_t audio(const int16_t* data, size_t n) { hash(audio_hash, data, n * 4); return n; }
static void sample(int16_t l, int16_t r) { int16_t s[] = {l,r}; audio(s,1); }
static void poll() {}
static int16_t input(unsigned port, unsigned device, unsigned index, unsigned id) {
 if(port || device != RETRO_DEVICE_JOYPAD) return 0;
 // Deterministic Ollie + right/flip sequence from an in-game state.
 unsigned phase = frame % 120;
 unsigned bits = phase < 30 ? 1U << RETRO_DEVICE_ID_JOYPAD_B :
  phase < 36 ? (1U << RETRO_DEVICE_ID_JOYPAD_RIGHT) | (1U << RETRO_DEVICE_ID_JOYPAD_Y) : 0;
 return id == RETRO_DEVICE_ID_JOYPAD_MASK ? bits : (bits >> id) & 1;
}
static std::vector<unsigned char> read(const char* path) {
 FILE* f = fopen(path,"rb"); if(!f) { perror(path); exit(2); }
 fseek(f,0,SEEK_END); long n = ftell(f); rewind(f);
 std::vector<unsigned char> b(n);
 if(fread(b.data(),1,b.size(),f) != b.size()) exit(2);
 fclose(f); return b;
}
int main(int argc, char** argv) {
 if(argc != 6) { fprintf(stderr,"ROM RAW_STATE FRAMES CPU_MASK FINAL_STATE\n"); return 2; }
 unsigned mask = strtoul(argv[4],nullptr,16); cpu_set_t cpus; CPU_ZERO(&cpus);
 for(unsigned i = 0; i < 32; i++) if(mask & (1U << i)) CPU_SET(i,&cpus);
 if(sched_setaffinity(0,sizeof(cpus),&cpus)) { perror("affinity"); return 2; }
 options = {{"parallel-n64-cpucore","pure_interpreter"},{"parallel-n64-gfxplugin","angrylion"},
  {"parallel-n64-rspplugin","cxd4"},{"parallel-n64-angrylion-vioverlay","Filtered"},
  {"parallel-n64-angrylion-multithread","4"},{"parallel-n64-dithering","enabled"},
  {"parallel-n64-disable_expmem","enabled"},{"parallel-n64-alt-map","enabled"},
  {"parallel-n64-astick-deadzone","5"},{"parallel-n64-astick-sensitivity","100"},
  {"parallel-n64-angrylion-deinterlace","weave"},{"parallel-n64-angrylion-overscan","disabled"}};
 for(unsigned p = 1; p <= 4; p++) options["parallel-n64-pak" + std::to_string(p)] = "memory";
 retro_set_environment(environment); retro_set_video_refresh(video);
 retro_set_audio_sample(sample); retro_set_audio_sample_batch(audio);
 retro_set_input_poll(poll); retro_set_input_state(input); retro_init();
 auto rom = read(argv[1]); retro_game_info game = {argv[1],rom.data(),rom.size(),nullptr};
 if(!retro_load_game(&game)) { fprintf(stderr,"load failed\n"); return 3; }
 for(unsigned i = 0; i < 4; i++) retro_set_controller_port_device(i,RETRO_DEVICE_JOYPAD);
 // Core initialization finishes at the first VI, as in the Mednafen wrapper.
 retro_run();
 auto state = read(argv[2]);
 if(!retro_unserialize(state.data(),state.size())) { fprintf(stderr,"state failed\n"); return 4; }
 video_hash = audio_hash = 14695981039346656037ULL;
 retro_system_av_info av; retro_get_system_av_info(&av);
 unsigned frames = atoi(argv[3]); std::vector<double> times;
 for(frame = 0; frame < frames; frame++) {
  auto t = std::chrono::steady_clock::now(); retro_run();
  times.push_back(std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-t).count());
 }
 state.resize(retro_serialize_size()); if(!retro_serialize(state.data(),state.size())) return 5;
 FILE* f = fopen(argv[5],"wb"); if(!f) return 6;
 fwrite(state.data(),1,state.size(),f); fclose(f);
 double total = 0; for(double t : times) total += t;
 std::sort(times.begin(),times.end());
 printf("BENCH {\"frames\":%u,\"seconds\":%.6f,\"fps\":%.3f,\"nominal_fps\":%.6f,\"p50_ms\":%.3f,\"p95_ms\":%.3f,\"p99_ms\":%.3f,\"video_hash\":\"%016llx\",\"audio_hash\":\"%016llx\"}\n",
  frames,total/1000,frames*1000/total,av.timing.fps,times[frames/2],times[frames*95/100],times[frames*99/100],
  (unsigned long long)video_hash,(unsigned long long)audio_hash);
 retro_unload_game(); retro_deinit(); return 0;
}
