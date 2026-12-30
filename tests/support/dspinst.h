// Takes the place of core/libs/Audio/utility/dspinst.h, which is written in ARM instructions.
// Only what the tested sources use.
#pragma once

#include <stdint.h>

static inline int32_t signed_halving_add_16_and_16(int32_t a, int32_t b)
{
    const int32_t high = ((a >> 16) + (b >> 16)) >> 1;
    const int32_t low = ((int16_t)a + (int16_t)b) >> 1;
    return (int32_t)(((uint32_t)high << 16) | (uint16_t)low);
}
