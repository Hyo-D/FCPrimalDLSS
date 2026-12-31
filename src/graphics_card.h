// What the graphics card can do, judged by its name. NVIDIA's library knows it exactly, but only after frame
// generation has started, and the menu should offer the right choices before that.
#pragma once
#include "common.h"

void graphics_card_detect(IDXGISwapChain* swap_chain);  // only the first call does something
const char* graphics_card_name();                       // may be empty
int graphics_card_most_generated();                     // pictures per real one; 0 = no frame generation, -1 = not known
int graphics_card_most_generated(UINT vendor, const char* name);
