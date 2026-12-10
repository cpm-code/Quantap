#pragma once

#include <stdint.h>

struct LaneDither;

int applyDSPLane(
    int* lane,
    int* primed,
    LaneDither& dither,
    int want,
    uint8_t* live,
    const uint8_t* compare,
    const uint8_t* hold,
    int frames,
    int fadeFrames,
    int bits,
    int* action);
