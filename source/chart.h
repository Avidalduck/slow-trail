#pragma once
#include "atlas.h"
#include "drive.h"
#include "net.h"
#include <citro2d.h>

typedef struct {
    const Truck *car;
    const NetPose *const *peers;
    int self;
    const float *path_x, *path_z;
    int points;
    const CabinRow *cabin;
    Site target;
    bool pinned, locate;
    int pump;
} Bearing;

bool chart_init(void);
void chart_free(void);
void chart_draw(AtlasView view, bool big, const Bearing *driver);
void chart_menu(const Truck *truck, int selection, Trailhead pin, bool job, const CabinMap *cabins);
