// Android command-line host diagnostics and test input. GPL-2.0-or-later.
#include "drivers/main.h"
#include "netplay-driver.h"
#include "drivers/android-touch.h"
#include <jni.h>
#include <cstdio>
#include <cstdlib>
#include <deque>
#include <mutex>
#include <sstream>
#include <string>

static std::mutex command_mutex;
static std::deque<std::string> net_commands;
static AndroidTouchState touch_state;
static std::string touch_core, touch_device, touch_input;
static unsigned touch_port;

AndroidTouchState AndroidBridge_ReadTouch(const char* core)
{
 std::lock_guard<std::mutex> lock(command_mutex);
 touch_core = core;
 return touch_state;
}

void AndroidBridge_ReportInput(const char* device, unsigned port, const unsigned char* data, unsigned size)
{
 std::lock_guard<std::mutex> lock(command_mutex);
 touch_device = device;
 touch_port = port;
 touch_input.clear();
 for(unsigned i = 0; i < size; i++)
 {
  char byte[3];
  snprintf(byte, sizeof(byte), "%02x", data[i]);
  touch_input += byte;
 }
}

extern "C" JNIEXPORT jstring JNICALL
Java_org_mednafen_vulkan_MednafenActivity_nativeGamepadInfo(JNIEnv* env, jclass)
{
 std::lock_guard<std::mutex> lock(command_mutex);
 std::string info = touch_core + ";" + touch_device + ";" + std::to_string(touch_port) + ";" + touch_input;
 return env->NewStringUTF(info.c_str());
}

extern "C" JNIEXPORT void JNICALL
Java_org_mednafen_vulkan_MednafenActivity_nativeTouch(JNIEnv* env, jclass, jstring names,
 jint lx, jint ly, jint rx, jint ry)
{
 const char* utf = env->GetStringUTFChars(names, nullptr);
 if(!utf) return;
 std::istringstream stream(utf);
 AndroidTouchState state;
 std::string name;
 while(stream >> name)
  if(name.size() < 48 && state.buttons.size() < 48) state.buttons.insert(name);
 env->ReleaseStringUTFChars(names, utf);
 state.axes = {{ std::max(-32767, std::min(32767, (int)lx)), std::max(-32767, std::min(32767, (int)ly)),
                 std::max(-32767, std::min(32767, (int)rx)), std::max(-32767, std::min(32767, (int)ry)) }};
 std::lock_guard<std::mutex> lock(command_mutex);
 touch_state = std::move(state);
}

void AndroidBridge_Init()
{
 const char* home = getenv("MEDNAFEN_HOME");
 if(home && *home)
 {
  const std::string path(home);
  freopen((path + "/stdout.txt").c_str(), "w", stdout);
  freopen((path + "/stderr.txt").c_str(), "w", stderr);
  setvbuf(stdout, nullptr, _IOLBF, 0);
  setvbuf(stderr, nullptr, _IOLBF, 0);
 }
 SDL_SetHint(SDL_HINT_ORIENTATIONS, "LandscapeLeft");
}

void AndroidBridge_PollGameThread()
{
 std::deque<std::string> pending;
 {
  std::lock_guard<std::mutex> lock(command_mutex);
  pending.swap(net_commands);
 }
 for(const auto& text : pending)
 {
  bool inputable = false, viewable = false;
  MDFNI_NetplayLine(text.c_str(), inputable, viewable);
 }
}

extern "C" JNIEXPORT jboolean JNICALL
Java_org_mednafen_vulkan_MednafenActivity_nativeCommand(JNIEnv* env, jclass, jstring value)
{
 const char* utf = env->GetStringUTFChars(value, nullptr);
 if(!utf) return JNI_FALSE;
 const std::string command(utf);
 env->ReleaseStringUTFChars(value, utf);
 if(!SDL_WasInit(SDL_INIT_VIDEO)) return JNI_FALSE;
 if(command.compare(0, 4, "net ") == 0)
 {
  std::lock_guard<std::mutex> lock(command_mutex);
  if(net_commands.size() >= 128) return JNI_FALSE;
  net_commands.emplace_back(command.substr(4));
  return JNI_TRUE;
 }
 SDL_Event event = {};
 if(command == "quit") event.type = SDL_QUIT;
 else
 {
  std::istringstream input(command);
  std::string type, trailing;
  int scancode, down;
  if(!(input >> type >> scancode >> down) || type != "key" ||
     scancode <= SDL_SCANCODE_UNKNOWN || scancode >= SDL_NUM_SCANCODES ||
     (down != 0 && down != 1) || (input >> trailing)) return JNI_FALSE;
  event.type = down ? SDL_KEYDOWN : SDL_KEYUP;
  event.key.state = down ? SDL_PRESSED : SDL_RELEASED;
  event.key.keysym.scancode = static_cast<SDL_Scancode>(scancode);
  event.key.keysym.sym = SDL_GetKeyFromScancode(event.key.keysym.scancode);
 }
 return SDL_PushEvent(&event) == 1 ? JNI_TRUE : JNI_FALSE;
}
