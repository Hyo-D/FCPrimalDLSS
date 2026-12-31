// The pause menu shows a photo of the last frame. The game builds it from its 3D picture in a texture as large as the
// screen. When the 3D picture is smaller, the photo is small too and sits in the upper left corner. This puts the
// last large picture of DLSS there instead.
#pragma once
#include "common.h"

void still_picture_before_draw(ID3D11DeviceContext* context);  // swaps the photo for ours, if this draw uses it
void still_picture_after_draw(ID3D11DeviceContext* context);   // and back
void still_picture_forget();                                   // the 3D picture is moving again
