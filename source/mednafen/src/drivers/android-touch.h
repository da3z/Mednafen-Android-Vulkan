// Android local touch input, applied before the existing netplay input path.
#pragma once
#include <set>
#include <string>
#include <array>
struct AndroidTouchState
{
 std::set<std::string> buttons;
 std::array<int, 4> axes{};
};
AndroidTouchState AndroidBridge_ReadTouch(const char* core);
void AndroidBridge_ReportInput(const char* device, unsigned port, const unsigned char* data, unsigned size);
