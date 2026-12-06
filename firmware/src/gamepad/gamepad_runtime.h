#pragma once

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

void runtime_start(void);
void runtime_set_gamepad_brightness(uint32_t level);

#ifdef __cplusplus
}
#endif
