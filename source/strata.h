#pragma once
/* Small, tileable pigment maps generated once. No image files or extra
 * vertex streams. RGB 128 is neutral in the double-modulate stage. */
static C3D_Tex grit, beds;

static void pigment(C3D_Tex *tex, bool bands) {
    enum { SIDE = 128 };
    if (!C3D_TexInitMipmap(tex, SIDE, SIDE, GPU_RGBA8)) svcBreak(USERBREAK_PANIC);
    C3D_TexSetFilter(tex, GPU_LINEAR, GPU_LINEAR);
    C3D_TexSetFilterMipmap(tex, GPU_LINEAR);
    C3D_TexSetWrap(tex, GPU_REPEAT, GPU_REPEAT);
    u32 state = 6283;
    u32 *pixels = tex->data;
    for (int x = 0; x < SIDE; ++x) {
        float a = x * .049087385f;
        int bend = (int)roundf(2.8f * sinf(a) + 1.4f * cosf(3 * a) + .55f * sinf(7 * a));
        for (int y = 0; y < SIDE; ++y) {
            state = 1664525u * state + 1013904223u;
            int u = x & 7, v = y & 7;
            int i = (x >> 3) * 64 + (y >> 3) * 8 * SIDE + (u & 1) + 2 * (v & 1) + 2 * (u & 2) +
                    4 * (v & 2) + 4 * (u & 4) + 8 * (v & 4);
            int p = 128 + (int)(state >> 28) - 8;
            int warm = 0;
            if (bands) {
                int j = (y + bend) & 127;
                p += j < 2     ? -30
                     : j < 7   ? -12
                     : j < 21  ? 4
                     : j < 23  ? 17
                     : j < 32  ? 9
                     : j < 56  ? -6
                     : j < 59  ? 5
                     : j < 75  ? -16
                     : j < 76  ? -32
                     : j < 80  ? 20
                     : j < 90  ? 33
                     : j < 101 ? 17
                     : j < 122 ? -2
                               : -14;
                warm = (p - 128) / 2;
            } else if (((state >> 19) & 31) == 1) {
                p -= 24;
            }
            pixels[i] = ((u32)p << 24) | ((p + warm) << 16) | ((p + 2 * warm) << 8) | 255;
        }
    }
    C3D_TexGenerateMipmap(tex, GPU_TEXFACE_2D);
    C3D_TexFlush(tex);
}

/* Alpha on opaque terrain is the material mix, never transparency.
 * Keep the normal combiner for sky, models, particles and HUD. */
static void surface_detail(bool on) {
    C3D_TexEnv *a = C3D_GetTexEnv(0), *b = C3D_GetTexEnv(1);
    C3D_TexEnvInit(a);
    C3D_TexEnvInit(b);
    C3D_TexEnvSrc(a, C3D_Both, GPU_PRIMARY_COLOR, 0, 0);
    if (!on) return;
    C3D_TexBind(0, &grit);
    C3D_TexBind(1, &beds);
    C3D_TexEnvSrc(a, C3D_RGB, GPU_TEXTURE0, GPU_TEXTURE1, GPU_PRIMARY_COLOR);
    C3D_TexEnvOpRgb(a, GPU_TEVOP_RGB_SRC_COLOR, GPU_TEVOP_RGB_SRC_COLOR, GPU_TEVOP_RGB_SRC_ALPHA);
    C3D_TexEnvFunc(a, C3D_RGB, GPU_INTERPOLATE);
    C3D_TexEnvSrc(a, C3D_Alpha, GPU_CONSTANT, 0, 0);
    C3D_TexEnvSrc(b, C3D_RGB, GPU_PREVIOUS, GPU_PRIMARY_COLOR, 0);
    C3D_TexEnvFunc(b, C3D_RGB, GPU_MODULATE);
    C3D_TexEnvScale(b, C3D_RGB, GPU_TEVSCALE_2);
}
