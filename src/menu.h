// The mod's menu (Insert) and the small display with frames per second. Drawn with Dear ImGui.
#pragma once
#include "common.h"

void menu_frame(IDXGISwapChain* swap_chain, ID3D11DeviceContext* context);  // once per frame, before it is shown
void menu_show_message(const char* format, ...);                            // for two seconds, in the corner
