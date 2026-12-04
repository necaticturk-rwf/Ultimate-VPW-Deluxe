#ifndef VPW_RECOMP_GAME_API_H
#define VPW_RECOMP_GAME_API_H

#include "recomp.h"

#ifdef __cplusplus
extern "C" {
#endif

// The generated code calls this bridge for the ignored ROM implementation.
void osDriveRomInit(uint8_t* rdram, recomp_context* ctx);

#ifdef __cplusplus
}
#endif

#endif
