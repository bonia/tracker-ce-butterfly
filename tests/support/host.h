// Included before every source of the PC tests
#pragma once

// The firmware checks the size of its structs, which differs with the 64-bit pointers of a PC
#ifdef __cplusplus
#include <cassert>
#include <cstdint>
#define static_assert(...) static_assert(true)
#endif

// The few ARM instructions that are written directly do nothing here
__asm__(".macro dsb x\n.endm\n.macro isb x\n.endm\n.macro cpsid x\n.endm\n.macro cpsie x\n.endm\n");
