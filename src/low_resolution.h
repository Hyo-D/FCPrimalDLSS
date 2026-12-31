// Makes the game draw its 3D picture at a lower resolution, so that DLSS can enlarge it.
//
// The game has a hidden setting for it, SubResolution, which it reads from GamerProfile.xml only while starting, and
// forgets when it saves that file. So the mod writes it there at every start, and takes it out again as soon as
// the first frame is shown. That way the file is always normal when the game (or the mod) is gone.
#pragma once
#include "common.h"

constexpr int QUALITIES = 4;  // 0 DLAA, 1 quality, 2 balanced, 3 performance
Size low_resolution_for(int quality, Size screen);

void low_resolution_prepare();             // before the game reads its settings
void low_resolution_frame();               // at every frame
Size low_resolution_asked();               // what the game was told at the start; 0x0 = nothing

// Without DLSS the game leaves the small picture in the corner of the screen. This enlarges it in a simple way.
// "part" is the upper left part of the picture that is used, 0x0 = all of it.
bool low_resolution_stretch(ID3D11DeviceContext* context, ID3D11Texture2D* small_picture, ID3D11Texture2D* screen, Size part = {});
// The same for the middle of our own work, when the game's state is saved already. Can also make a picture smaller.
bool low_resolution_resize(ID3D11DeviceContext* context, ID3D11Texture2D* from, ID3D11Texture2D* to, Size part = {});
