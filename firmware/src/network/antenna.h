#pragma once

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Sets the board's antenna switch to the saved choice. Call after nvs_flash_init and before Wi-Fi
 * starts. */
void antenna_start(void);

/* Saves ANTENNA_ONBOARD or ANTENNA_EXTERNAL (common/wire_limits.h) and restarts the bridge to use it.
 * Does nothing if that antenna is in use, or on a board without a switch. */
void antenna_select(uint32_t antenna);

/* The antenna in use, or ANTENNA_FIXED on a board without a switch. */
uint8_t antenna_current(void);

#ifdef __cplusplus
}
#endif
