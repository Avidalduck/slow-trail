#pragma once
#include <3ds.h>
#include <citro3d.h>

bool album_active(void);
bool album_open(const char *directory, int latest);
void album_input(u32 down, float dt);
void album_draw(C3D_RenderTarget *top, C3D_RenderTarget *bottom);
void album_close(void);
