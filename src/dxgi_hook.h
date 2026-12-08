#pragma once

#include <Windows.h>

namespace fb::DxgiHook {

void Install(HMODULE hModule);
void Shutdown();

} // namespace fb::DxgiHook
