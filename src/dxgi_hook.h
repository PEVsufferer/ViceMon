#pragma once

#include <Windows.h>

namespace fb::DxgiHook {

void Install(HMODULE hModule);
void ShutdownForProcessExit();

} // namespace fb::DxgiHook
