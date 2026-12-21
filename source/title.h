#pragma once
#include <3ds.h>
#include <citro2d.h>
#include "profiles.h"

/* Returns the chosen save index or -1 on exit. */
int choose_world(C3D_RenderTarget *top, C3D_RenderTarget *bottom, C2D_TextBuf text, int focus,
                 bool new_hw, SaveData *selected);
